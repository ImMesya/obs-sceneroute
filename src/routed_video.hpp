#pragma once

#include <obs.hpp>

#include <memory>
#include <vector>

namespace sceneroute {

class Routes;

class RoutedVideo {
public:
    explicit RoutedVideo(const Routes &routes);
    ~RoutedVideo();

    static void registerSources();
    video_t *start(obs_source_t *recordingScene);
    void refresh();
    void stop();
    void clear();

private:
    struct Frame;
    const Routes &routes_;
    obs_view_t *view_ = nullptr;
    OBSSource wrapper_;
    OBSSource recordingScene_;
    std::unique_ptr<Frame> frame_;
    std::vector<OBSWeakSource> filtered_;
};

} // namespace sceneroute
