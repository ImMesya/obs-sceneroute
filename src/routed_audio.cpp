#include "routed_audio.hpp"
#include "routes.hpp"

#include <util/config-file.h>
#include <util/platform.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <deque>
#include <mutex>
#include <set>
#include <vector>

namespace sceneroute {
namespace {

constexpr int64_t Nanos = 1'000'000'000;
constexpr int64_t LeadTime = 160'000'000;
constexpr int64_t MaxTimestampDistance = 3 * Nanos;
constexpr uint32_t MixMask = (1u << MAX_AUDIO_MIXES) - 1;

std::vector<OBSSource> audioSources()
{
    std::vector<OBSSource> result;
    obs_enum_all_sources([](void *data, obs_source_t *source) {
        if (obs_source_get_type(source) == OBS_SOURCE_TYPE_INPUT &&
            (obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO) && !obs_source_removed(source))
            static_cast<std::vector<OBSSource> *>(data)->emplace_back(source);
        return true;
    }, &result);
    return result;
}

void collectSceneAudio(obs_source_t *source, std::set<obs_source_t *> &inputs, unsigned depth = 0)
{
    if (!source || obs_source_removed(source) || depth >= 64)
        return;
    if (obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO)
        inputs.insert(source);
    auto *scene = obs_source_is_group(source) ? obs_group_from_source(source) : obs_scene_from_source(source);
    if (!scene)
        return;
    std::pair context{&inputs, depth};
    obs_scene_enum_items(scene, [](obs_scene_t *, obs_sceneitem_t *item, void *opaque) {
        auto &ctx = *static_cast<decltype(context) *>(opaque);
        if (obs_sceneitem_visible(item))
            collectSceneAudio(obs_sceneitem_get_source(item), *ctx.first, ctx.second + 1);
        return true;
    }, &context);
}

std::set<obs_source_t *> recordingInputs(obs_source_t *scene)
{
    std::set<obs_source_t *> inputs;
    if (!scene)
        return inputs;
    collectSceneAudio(scene, inputs);
    for (uint32_t channel = 1; channel < MAX_CHANNELS; ++channel) {
        OBSSourceAutoRelease source = obs_get_output_source(channel);
        if (source && (obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO))
            inputs.insert(source.Get());
    }
    return inputs;
}

uint32_t currentStreamMix(config_t *config)
{
    if (!config)
        return 1;
    const auto index = config_get_uint(config, "AdvOut", "TrackIndex");
    uint32_t mask = index && index <= MAX_AUDIO_MIXES ? 1u << (index - 1) : 1;
    if (config_get_bool(config, "AdvOut", "VodTrackEnabled")) {
        const auto vod = config_get_uint(config, "AdvOut", "VodTrackIndex");
        if (vod && vod <= MAX_AUDIO_MIXES)
            mask |= 1u << (vod - 1);
    }
    return mask;
}

struct NativeAudioState {
    static constexpr char BackupKey[] = "SceneRouteAudioOriginal";
    OBSSource source;
    uint32_t changedMixes = 0;
    uint32_t originalMixes = 0;
    bool changedMonitor = false;
    bool originalMonitor = false;

    explicit NativeAudioState(obs_source_t *input) : source(input)
    {
        OBSDataAutoRelease settings = obs_source_get_private_settings(source);
        OBSDataAutoRelease backup = obs_data_get_obj(settings, BackupKey);
        if (backup) {
            changedMixes = static_cast<uint32_t>(obs_data_get_int(backup, "mask")) & MixMask;
            originalMixes = static_cast<uint32_t>(obs_data_get_int(backup, "mixers"));
            changedMonitor = obs_data_get_bool(backup, "monitor_changed");
            originalMonitor = obs_data_get_bool(backup, "monitor");
        }
    }

    void save()
    {
        OBSDataAutoRelease settings = obs_source_get_private_settings(source);
        OBSDataAutoRelease backup = obs_data_create();
        obs_data_set_int(backup, "mask", changedMixes);
        obs_data_set_int(backup, "mixers", originalMixes);
        obs_data_set_bool(backup, "monitor_changed", changedMonitor);
        obs_data_set_bool(backup, "monitor", originalMonitor);
        obs_data_set_obj(settings, BackupKey, backup);
    }

    void restore()
    {
        if (changedMixes) {
            const auto current = obs_source_get_audio_mixers(source);
            obs_source_set_audio_mixers(source, (current & ~changedMixes) | (originalMixes & changedMixes));
            changedMixes = 0;
        }
        if (changedMonitor) {
            obs_source_set_monitoring_enabled(source, originalMonitor);
            changedMonitor = false;
        }
        OBSDataAutoRelease settings = obs_source_get_private_settings(source);
        obs_data_erase(settings, BackupKey);
    }
};

} // namespace

struct RoutedAudio::Mixer {
    struct Chunk {
        int64_t firstFrame = 0;
        unsigned frames = 0;
        std::vector<float> planar;
    };
    struct Capture {
        Mixer &owner;
        OBSSource source;
        std::atomic_uint32_t tracks;
        std::atomic_uint64_t generation = 0;
        int64_t lastRawEnd = 0;
        std::deque<Chunk> queue;
        bool activated = false;

        Capture(Mixer &owner, obs_source_t *source, uint32_t tracks)
            : owner(owner), source(source), tracks(tracks)
        {
        }

        ~Capture() { setActive(false); }

        void setActive(bool active)
        {
            if (activated == active)
                return;
            activated = active;
            if (active)
                obs_source_inc_active(source);
            else
                obs_source_dec_active(source);
        }
    };

    explicit Mixer(const Routes &routes) : routes(routes) {}
    const Routes &routes;
    audio_t *output = nullptr;
    OBSSource recordingScene;
    unsigned rate = 0;
    unsigned channels = 0;
    int64_t origin = 0;
    std::mutex mutex;
    std::vector<std::unique_ptr<Capture>> captures;
    std::vector<NativeAudioState> native;

    int64_t frameAt(int64_t time) const
    {
        return static_cast<int64_t>(std::llround(static_cast<double>(time - origin) * rate / Nanos));
    }

    static void capture(void *context, obs_source_t *source, const audio_data *data, bool muted)
    {
        auto &entry = *static_cast<Capture *>(context);
        auto &mixer = entry.owner;
        const auto generation = entry.generation.load();
        if (muted || !entry.tracks.load(std::memory_order_relaxed) || !obs_source_active(source) ||
            !data->frames || !data->data[0])
            return;
        const auto now = static_cast<int64_t>(os_gettime_ns());
        int64_t timestamp = static_cast<int64_t>(data->timestamp);
        if (std::abs(now - timestamp) > MaxTimestampDistance)
            timestamp = now;
        const int64_t duration = static_cast<int64_t>(data->frames) * Nanos / mixer.rate;
        if (entry.lastRawEnd && std::abs(timestamp - entry.lastRawEnd) < 20'000'000)
            timestamp = entry.lastRawEnd;
        entry.lastRawEnd = timestamp + duration;
        Chunk chunk;
        chunk.firstFrame = mixer.frameAt(timestamp + obs_source_get_sync_offset(source));
        chunk.frames = data->frames;
        chunk.planar.resize(static_cast<size_t>(chunk.frames) * mixer.channels);
        const float volume = obs_source_get_volume(source);
        for (unsigned channel = 0; channel < mixer.channels; ++channel) {
            const auto *input = reinterpret_cast<const float *>(data->data[channel]);
            if (!input)
                continue;
            auto *target = chunk.planar.data() + static_cast<size_t>(channel) * chunk.frames;
            // The capture callback gets OBS's filtered, balanced signal before the fader.
            for (unsigned i = 0; i < chunk.frames; ++i)
                target[i] = input[i] * volume;
        }
        std::lock_guard lock(mixer.mutex);
        if (generation != entry.generation.load())
            return;
        if (entry.queue.size() >= 256)
            entry.queue.pop_front();
        entry.queue.push_back(std::move(chunk));
    }

    static bool mix(void *context, uint64_t start, uint64_t, uint64_t *timestamp, uint32_t mask,
                    audio_output_data *buffers)
    {
        auto &mixer = *static_cast<Mixer *>(context);
        *timestamp = start - LeadTime;
        const int64_t begin = mixer.frameAt(static_cast<int64_t>(*timestamp));
        const int64_t end = begin + AUDIO_OUTPUT_FRAMES;
        std::lock_guard lock(mixer.mutex);
        for (const auto &entry : mixer.captures) {
            const uint32_t tracks = entry->tracks.load(std::memory_order_relaxed) & mask;
            auto &chunks = entry->queue;
            for (auto it = chunks.begin(); it != chunks.end();) {
                const int64_t chunkEnd = it->firstFrame + it->frames;
                if (chunkEnd <= begin) {
                    it = chunks.erase(it);
                    continue;
                }
                if (tracks && it->firstFrame < end) {
                    const int64_t first = std::max(it->firstFrame, begin);
                    const int64_t last = std::min(chunkEnd, end);
                    for (unsigned track = 0; track < MAX_AUDIO_MIXES; ++track) {
                        if (!(tracks & (1u << track)))
                            continue;
                        for (unsigned ch = 0; ch < mixer.channels; ++ch) {
                            float *out = buffers[track].data[ch] + (first - begin);
                            const float *in = it->planar.data() + static_cast<size_t>(ch) * it->frames
                                            + (first - it->firstFrame);
                            for (int64_t frame = first; frame < last; ++frame)
                                *out++ += *in++;
                        }
                    }
                }
                if (chunkEnd <= end)
                    it = chunks.erase(it);
                else
                    ++it;
            }
        }
        return true;
    }
};

RoutedAudio::RoutedAudio(const Routes &routes) : mixer_(std::make_unique<Mixer>(routes)) {}
RoutedAudio::~RoutedAudio() { clear(); }

uint32_t RoutedAudio::tracks() const
{
    uint32_t tracks = 0;
    std::lock_guard lock(mixer_->mutex);
    for (const auto &source : mixer_->captures)
        tracks |= source->tracks.load(std::memory_order_relaxed);
    return tracks & MixMask;
}

audio_t *RoutedAudio::start(obs_source_t *recordingScene)
{
    auto &mixer = *mixer_;
    obs_audio_info settings{};
    if (!obs_get_audio_info(&settings))
        return nullptr;
    mixer.origin = static_cast<int64_t>(os_gettime_ns());
    mixer.rate = settings.samples_per_sec;
    mixer.channels = get_audio_channels(settings.speakers);
    if (!mixer.rate || !mixer.channels)
        return nullptr;
    audio_output_info outputInfo{"SceneRoute", mixer.rate, AUDIO_FORMAT_FLOAT_PLANAR, settings.speakers,
                                 &Mixer::mix, &mixer};
    if (audio_output_open(&mixer.output, &outputInfo) != AUDIO_OUTPUT_SUCCESS)
        return nullptr;
    mixer.recordingScene = recordingScene;
    refresh();
    return mixer.output;
}

void RoutedAudio::refresh()
{
    auto &mixer = *mixer_;
    const auto streamMix = currentStreamMix(obs_frontend_get_profile_config());
    const auto sources = audioSources();
    const auto scope = recordingInputs(mixer.recordingScene);
    std::erase_if(mixer.native, [&](NativeAudioState &state) {
        if (std::ranges::any_of(sources, [&](const OBSSource &source) { return source.Get() == state.source.Get(); }))
            return false;
        state.restore();
        return true;
    });
    for (const auto &source : sources) {
        const Route route = mixer.routes.get(source);
        if (route.streamAudioConfigured || route.monitorConfigured) {
            auto native = std::ranges::find_if(mixer.native, [&](const NativeAudioState &item) {
                return item.source.Get() == source.Get();
            });
            if (native == mixer.native.end()) {
                mixer.native.emplace_back(source);
                native = std::prev(mixer.native.end());
            }
            if (route.streamAudioConfigured) {
                uint32_t current = obs_source_get_audio_mixers(source);
                const uint32_t removed = native->changedMixes & ~streamMix;
                current = (current & ~removed) | (native->originalMixes & removed);
                const uint32_t added = streamMix & ~native->changedMixes;
                native->originalMixes = (native->originalMixes & ~added) | (current & added);
                const auto desired = route.streamAudio ? current | streamMix : current & ~streamMix;
                obs_source_set_audio_mixers(source, desired);
                native->changedMixes = streamMix;
            }
            if (route.monitorConfigured) {
                if (!native->changedMonitor)
                    native->originalMonitor = obs_source_get_monitoring_enabled(source);
                obs_source_set_monitoring_enabled(source, route.monitor);
                native->changedMonitor = true;
            }
            native->save();
        }

        if (!mixer.output)
            continue;
        const bool scoped = mixer.recordingScene && scope.contains(source.Get());
        const uint32_t tracks = !mixer.recordingScene || scoped ? route.recordingTracks : 0;
        auto *existing = static_cast<Mixer::Capture *>(nullptr);
        {
            std::lock_guard lock(mixer.mutex);
            for (const auto &entry : mixer.captures)
                if (entry->source.Get() == source.Get())
                    existing = entry.get();
            if (existing) {
                if (existing->tracks.exchange(tracks, std::memory_order_relaxed) != tracks) {
                    ++existing->generation;
                    existing->queue.clear();
                }
            }
        }
        if (existing)
            existing->setActive(scoped && tracks);
        else if (tracks) {
            auto entry = std::make_unique<Mixer::Capture>(mixer, source, tracks);
            obs_source_add_audio_capture_callback(source, Mixer::capture, entry.get());
            entry->setActive(scoped);
            std::lock_guard lock(mixer.mutex);
            mixer.captures.push_back(std::move(entry));
        }
    }
}

void RoutedAudio::stop()
{
    auto &mixer = *mixer_;
    if (!mixer.output)
        return;
    for (const auto &entry : mixer.captures)
        obs_source_remove_audio_capture_callback(entry->source, Mixer::capture, entry.get());
    audio_output_close(mixer.output);
    mixer.output = nullptr;
    mixer.captures.clear();
    mixer.recordingScene = nullptr;
}

void RoutedAudio::clear()
{
    stop();
    for (auto &state : mixer_->native)
        state.restore();
    mixer_->native.clear();
}

} // namespace sceneroute
