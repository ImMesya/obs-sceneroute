#pragma once

#include <QObject>
#include <QString>
#include <cstdint>
#include <functional>
#include <obs.h>

namespace sceneroute {

class Recording final : public QObject {
public:
	enum class State { Idle, Starting, Active, Stopping };
	using Changed = std::function<void(State, const QString &)>;

	explicit Recording(Changed changed, QObject *parent = nullptr);
	~Recording() override;

	State state() const { return state_; }
	// The caller owns video and audio until Idle or until shutdown() returns.
	// If audio is null, the selected tracks use the main OBS audio mixers.
	void start(video_t *video, uint32_t tracks, audio_t *audio = nullptr);
	void stop();
	void shutdown();

private:
	QString configure(video_t *video, uint32_t tracks, audio_t *audio);
	void setState(State state, const QString &error = {});
	void releaseOutput();
	static void outputStarted(void *data, calldata_t *params);
	static void outputStopped(void *data, calldata_t *params);

	Changed changed_;
	State state_ = State::Idle;
	obs_output_t *output_ = nullptr;
	// Set before registering callbacks, changed only after disconnecting them.
	uint64_t generation_ = 0;
};

} // namespace sceneroute
