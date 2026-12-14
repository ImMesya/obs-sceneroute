#pragma once

#include <obs.hpp>

#include <memory>

namespace sceneroute {

class Routes;

class RoutedAudio {
public:
    explicit RoutedAudio(const Routes &routes);
    ~RoutedAudio();

    uint32_t tracks() const;
    audio_t *start(obs_source_t *recordingScene);
    void refresh();
    void stop();
    void clear();

private:
    struct Mixer;
    std::unique_ptr<Mixer> mixer_;
};

} // namespace sceneroute
