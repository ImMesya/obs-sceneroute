#include "routed_video.hpp"
#include "routes.hpp"

#include <graphics/vec2.h>

#include <algorithm>
#include <cstring>
#include <mutex>
#include <tuple>

namespace sceneroute {
namespace {

constexpr char FilterId[] = "sceneroute_stream_visibility";
constexpr char FilterName[] = "SceneRoute (stream video)";
constexpr char CleanId[] = "sceneroute_clean_view";
thread_local bool renderingCleanView = false;

struct CleanView {
    std::mutex mutex;
    OBSSource scene;

    void set(obs_source_t *source)
    {
        OBSSource previous;
        {
            std::lock_guard lock(mutex);
            previous = scene;
            scene = source;
        }
        if (source)
            obs_source_inc_showing(source);
        if (previous)
            obs_source_dec_showing(previous);
    }

    ~CleanView() { set(nullptr); }
};

struct Node {
    OBSSource source;
    bool container = false;
    uint32_t width = 0;
    uint32_t height = 0;
    obs_transform_info transform{};
    obs_sceneitem_crop crop{};
    obs_scale_type scaleFilter = OBS_SCALE_DISABLE;
    obs_blending_method blendMethod = OBS_BLEND_METHOD_DEFAULT;
    obs_blending_type blendMode = OBS_BLEND_NORMAL;
    std::vector<Node> children;

    auto geometry() const
    {
        return std::tie(transform.pos.x, transform.pos.y, transform.rot, transform.scale.x,
                        transform.scale.y, transform.alignment, transform.bounds_type,
                        transform.bounds_alignment, transform.bounds.x, transform.bounds.y,
                        transform.crop_to_bounds, crop.left, crop.top, crop.right, crop.bottom);
    }

    bool operator==(const Node &other) const
    {
        return source.Get() == other.source.Get() && container == other.container &&
               width == other.width && height == other.height && geometry() == other.geometry() &&
               scaleFilter == other.scaleFilter && blendMode == other.blendMode &&
               blendMethod == other.blendMethod && children == other.children;
    }
};

obs_scene_t *toScene(obs_source_t *source)
{
    if (obs_source_is_group(source))
        return obs_group_from_source(source);
    return obs_scene_from_source(source);
}

void collect(Node &parent, const Routes &routes, size_t depth, bool inherited)
{
    if (depth >= 64)
        return;
    auto *scene = toScene(parent.source);
    if (!scene)
        return;
    struct Context {
        Node &parent;
        const Routes &routes;
        size_t depth;
        bool inherited;
    } context{parent, routes, depth, inherited};
    obs_scene_enum_items(scene, [](obs_scene_t *, obs_sceneitem_t *item, void *opaque) {
        auto &ctx = *static_cast<Context *>(opaque);
        auto *source = obs_sceneitem_get_source(item);
        if (!source || obs_source_removed(source) || !obs_sceneitem_visible(item) ||
            !(obs_source_get_output_flags(source) & OBS_SOURCE_VIDEO))
            return true;
        const auto route = ctx.routes.get(source);
        if (!route.recordsVideo(ctx.inherited))
            return true;

        Node node;
        node.source = source;
        node.container = toScene(source) != nullptr;
        if (node.container) {
            node.width = obs_source_get_width(source);
            node.height = obs_source_get_height(source);
            collect(node, ctx.routes, ctx.depth + 1, ctx.inherited || route.recordWhole);
            if (node.children.empty())
                return true;
        }
        obs_sceneitem_get_info2(item, &node.transform);
        obs_sceneitem_get_crop(item, &node.crop);
        node.scaleFilter = obs_sceneitem_get_scale_filter(item);
        node.blendMethod = obs_sceneitem_get_blending_method(item);
        node.blendMode = obs_sceneitem_get_blending_mode(item);
        ctx.parent.children.push_back(std::move(node));
        return true;
    }, &context);
}

OBSSource build(const Node &node)
{
    if (!node.container)
        return node.source;

    OBSDataAutoRelease size = obs_data_create();
    obs_data_set_bool(size, "custom_size", node.width != 0 && node.height != 0);
    obs_data_set_int(size, "cx", node.width);
    obs_data_set_int(size, "cy", node.height);
    OBSSourceAutoRelease copy = obs_source_create_private("scene", "SceneRoute Canvas", size);
    if (!copy)
        return {};
    obs_source_load(copy);
    auto *scene = obs_scene_from_source(copy);
    if (!scene)
        return {};

    for (const auto &entry : node.children) {
        const OBSSource child = build(entry);
        if (!child)
            return {};
        auto *item = obs_scene_add(scene, child);
        if (!item)
            return {};
        obs_sceneitem_set_info2(item, &entry.transform);
        obs_sceneitem_set_crop(item, &entry.crop);
        obs_sceneitem_set_scale_filter(item, entry.scaleFilter);
        obs_sceneitem_set_blending_method(item, entry.blendMethod);
        obs_sceneitem_set_blending_mode(item, entry.blendMode);
    }
    return OBSSource(copy.Get());
}

std::vector<OBSSource> publicSources()
{
    std::vector<OBSSource> sources;
    obs_enum_all_sources([](void *data, obs_source_t *source) {
        if (obs_source_get_name(source) && !obs_source_removed(source)) {
            const auto type = obs_source_get_type(source);
            if (type == OBS_SOURCE_TYPE_INPUT || type == OBS_SOURCE_TYPE_SCENE)
                static_cast<std::vector<OBSSource> *>(data)->emplace_back(source);
        }
        return true;
    }, &sources);
    return sources;
}

OBSSource filterFor(obs_source_t *source)
{
    OBSSource match;
    obs_source_enum_filters(source, [](obs_source_t *, obs_source_t *filter, void *context) {
        if (std::strcmp(obs_source_get_id(filter), FilterId) == 0)
            *static_cast<OBSSource *>(context) = filter;
    }, &match);
    return match;
}

void removeStreamFilter(obs_source_t *source, obs_source_t *filter)
{
    obs_enter_graphics();
    obs_source_filter_remove(source, filter);
    obs_leave_graphics();
}

} // namespace

struct RoutedVideo::Frame {
    Node root;
    bool rendered = false;
};

RoutedVideo::RoutedVideo(const Routes &routes) : routes_(routes) {}
RoutedVideo::~RoutedVideo() { clear(); }

void RoutedVideo::registerSources()
{
    obs_source_info filter{};
    filter.id = FilterId;
    filter.type = OBS_SOURCE_TYPE_FILTER;
    filter.output_flags = OBS_SOURCE_VIDEO;
    filter.get_name = [](void *) { return FilterName; };
    filter.create = [](obs_data_t *, obs_source_t *source) -> void * { return source; };
    filter.destroy = [](void *) {};
    filter.video_render = [](void *source, gs_effect_t *) {
        auto *filterSource = static_cast<obs_source_t *>(source);
        if (renderingCleanView && obs_filter_get_parent(filterSource) && obs_filter_get_target(filterSource))
            obs_source_skip_video_filter(filterSource);
    };
    obs_register_source(&filter);

    obs_source_info wrapper{};
    wrapper.id = CleanId;
    wrapper.type = OBS_SOURCE_TYPE_INPUT;
    wrapper.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_CAP_DISABLED;
    wrapper.get_name = [](void *) { return "SceneRoute Clean View"; };
    wrapper.create = [](obs_data_t *, obs_source_t *) -> void * { return new CleanView; };
    wrapper.destroy = [](void *data) { delete static_cast<CleanView *>(data); };
    wrapper.get_width = [](void *) {
        obs_video_info info{};
        return obs_get_video_info(&info) ? info.base_width : 0u;
    };
    wrapper.get_height = [](void *) {
        obs_video_info info{};
        return obs_get_video_info(&info) ? info.base_height : 0u;
    };
    wrapper.video_render = [](void *data, gs_effect_t *) {
        auto &view = *static_cast<CleanView *>(data);
        OBSSource scene;
        {
            std::lock_guard lock(view.mutex);
            scene = view.scene;
        }
        if (!scene)
            return;
        const bool previous = renderingCleanView;
        renderingCleanView = true;
        obs_source_video_render(scene);
        renderingCleanView = previous;
    };
    obs_register_source(&wrapper);
}

video_t *RoutedVideo::start(obs_source_t *recordingScene)
{
    recordingScene_ = recordingScene;
    OBSSourceAutoRelease source = obs_source_create_private(CleanId, "SceneRoute Clean View", nullptr);
    wrapper_ = source.Get();
    if (!wrapper_)
        return nullptr;
    refresh();
    if (!frame_ || !frame_->rendered) {
        stop();
        return nullptr;
    }
    view_ = obs_view_create();
    if (view_) {
        obs_view_set_source(view_, 0, wrapper_);
        if (auto *video = obs_view_add(view_))
            return video;
    }
    stop();
    return nullptr;
}

void RoutedVideo::refresh()
{
    filtered_.clear();
    for (const auto &source : publicSources()) {
        if (!(obs_source_get_output_flags(source) & OBS_SOURCE_VIDEO))
            continue;
        const bool show = routes_.get(source).streamVideo;
        OBSSource filter = filterFor(source);
        if (show && filter) {
            removeStreamFilter(source, filter);
        } else if (!show) {
            if (!filter) {
                OBSSourceAutoRelease created = obs_source_create_private(FilterId, FilterName, nullptr);
                if (created) {
                    obs_enter_graphics();
                    obs_source_filter_add(source, created);
                    obs_leave_graphics();
                }
            }
            OBSWeakSourceAutoRelease weak = obs_source_get_weak_source(source);
            filtered_.emplace_back(weak.Get());
        }
    }
    if (!wrapper_)
        return;

    auto next = std::make_unique<Frame>();
    OBSSourceAutoRelease program = recordingScene_ ? obs_source_get_ref(recordingScene_)
                                                    : obs_frontend_get_current_scene();
    if (program && !obs_source_removed(program)) {
        auto &root = next->root;
        root.source = program.Get();
        root.container = true;
        root.width = obs_source_get_width(program);
        root.height = obs_source_get_height(program);
        const auto route = routes_.get(program);
        if (route.recordsVideo())
            collect(root, routes_, 0, route.recordWhole);
    }
    if (frame_ && frame_->root == next->root)
        return;

    auto *view = static_cast<CleanView *>(obs_obj_get_data(wrapper_));
    if (!view)
        return;
    OBSSource clean = next->root.children.empty() ? OBSSource{} : build(next->root);
    next->rendered = clean.Get() != nullptr;
    view->set(clean);
    frame_ = std::move(next);
}

void RoutedVideo::stop()
{
    if (view_) {
        obs_view_remove(view_);
        obs_view_destroy(view_);
        view_ = nullptr;
    }
    if (wrapper_) {
        auto *view = static_cast<CleanView *>(obs_obj_get_data(wrapper_));
        if (view)
            view->set(nullptr);
    }
    wrapper_ = nullptr;
    recordingScene_ = nullptr;
    frame_.reset();
}

void RoutedVideo::clear()
{
    stop();
    for (const auto &weak : filtered_) {
        OBSSourceAutoRelease source = obs_weak_source_get_source(weak);
        if (source) {
            const auto filter = filterFor(source);
            if (filter)
                removeStreamFilter(source, filter);
        }
    }
    filtered_.clear();
}

} // namespace sceneroute
