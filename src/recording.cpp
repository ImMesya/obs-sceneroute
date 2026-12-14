#include "recording.hpp"

#include <QByteArray>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QMetaObject>
#include <memory>
#include <utility>
#include <obs-frontend-api.h>
#include <obs-module.h>
#include <obs.hpp>
#include <util/config-file.h>
#include <util/platform.h>

namespace sceneroute {
namespace {

constexpr const char *VideoEncoders[] = {"obs_nvenc_h264_tex",  "obs_nvenc_h264_soft", "obs_nvenc_h264_cuda",
					 "obs_nvenc_hevc_tex", "obs_nvenc_hevc_soft", "obs_nvenc_hevc_cuda",
					 "jim_nvenc",           "jim_hevc_nvenc",      "ffmpeg_nvenc",
					 "ffmpeg_hevc_nvenc"};
constexpr uint32_t AllTracks = (1u << MAX_AUDIO_MIXES) - 1;

QString message(const char *key)
{
	return QString::fromUtf8(obs_module_text(key));
}

QByteArray setting(config_t *config, const char *section, const char *key)
{
	return QByteArray(config_get_string(config, section, key));
}

QString recordingFilename(config_t *config, const char *extension)
{
	const auto directory = QString::fromUtf8(setting(config, "AdvOut", "RecFilePath"));
	if (directory.isEmpty())
		return {};

	auto format = setting(config, "Output", "FilenameFormatting");
	if (format.isEmpty())
		format = "%CCYY-%MM-%DD %hh-%mm-%ss";
	const bool spaces = !config_get_bool(config, "AdvOut", "RecFileNameWithoutSpace");
	const std::unique_ptr<char, decltype(&bfree)> filename(os_generate_formatted_filename(extension, spaces,
									      format.constData()),
								 &bfree);
	if (!filename || !filename.get()[0])
		return {};

	const QString initial = QDir(directory).absoluteFilePath(QString::fromUtf8(filename.get()));
	const QFileInfo original(initial);
	const QDir parent = original.absoluteDir();
	if (!QDir().mkpath(parent.absolutePath()))
		return {};

	QString path = initial;
	for (int suffix = 2; QFileInfo::exists(path); ++suffix) {
		path = parent.filePath(original.completeBaseName() + (spaces ? QStringLiteral(" (") : QStringLiteral("_")) +
				       QString::number(suffix) + (spaces ? QStringLiteral(").") : QStringLiteral(".")) +
				       QString::fromLatin1(extension));
	}
	return path;
}

void configureRescale(obs_encoder_t *encoder, config_t *config)
{
	const auto filter = static_cast<obs_scale_type>(config_get_int(config, "AdvOut", "RecRescaleFilter"));
	if (filter == OBS_SCALE_DISABLE)
		return;
	const auto resolution = setting(config, "AdvOut", "RecRescaleRes").split('x');
	if (resolution.size() != 2)
		return;
	const unsigned width = resolution[0].toUInt();
	const unsigned height = resolution[1].toUInt();
	if (width && height) {
		obs_encoder_set_scaled_size(encoder, width, height);
		obs_encoder_set_gpu_scale_type(encoder, filter);
	}
}

QString recordingError(int code, const char *lastError)
{
	if (lastError && *lastError)
		return QString::fromUtf8(lastError);
	switch (code) {
	case OBS_OUTPUT_BAD_PATH:
		return message("Recording.BadPath");
	case OBS_OUTPUT_NO_SPACE:
		return message("Recording.NoSpace");
	case OBS_OUTPUT_ENCODE_ERROR:
		return message("Recording.EncodeError");
	default:
		return message("Recording.StoppedError").arg(code);
	}
}

} // namespace

Recording::Recording(Changed changed, QObject *parent) : QObject(parent), changed_(std::move(changed)) {}

Recording::~Recording()
{
	releaseOutput();
}

QString Recording::configure(video_t *video, uint32_t tracks, audio_t *audio)
{
	if (!video)
		return message("Recording.NoVideo");
	if (!tracks || (tracks & ~AllTracks) || !audio)
		return message("Recording.NoTracks");
	config_t *config = obs_frontend_get_profile_config();
	if (!config)
		return message("Recording.NoProfile");
	if (setting(config, "Output", "Mode").compare("Advanced", Qt::CaseInsensitive) != 0 ||
	    setting(config, "AdvOut", "RecType").compare("Standard", Qt::CaseInsensitive) != 0)
		return message("Recording.AdvancedStandard");

	const auto format = setting(config, "AdvOut", "RecFormat2");
	const bool hybrid = format == "hybrid_mp4";
	if (!hybrid && format != "mkv")
		return message("Recording.Format");
	const auto videoId = setting(config, "AdvOut", "RecEncoder");
	bool supported = false;
	for (const char *id : VideoEncoders) {
		if (videoId == id) {
			supported = true;
			break;
		}
	}
	if (!supported)
		return message("Recording.VideoEncoder");

	const std::unique_ptr<char, decltype(&bfree)> profile(obs_frontend_get_current_profile_path(), &bfree);
	if (!profile)
		return message("Recording.NoProfile");
	const auto settingsPath = QDir(QString::fromUtf8(profile.get())).filePath(QStringLiteral("recordEncoder.json"));
	OBSDataAutoRelease videoSettings;
	if (QFileInfo::exists(settingsPath)) {
		videoSettings = obs_data_create_from_json_file(settingsPath.toUtf8().constData());
		if (!videoSettings)
			return message("Recording.ReadEncoderSettings").arg(settingsPath);
	} else {
		videoSettings = obs_data_create();
	}

	OBSEncoderAutoRelease videoEncoder =
		obs_video_encoder_create(videoId.constData(), "SceneRoute Video", videoSettings, nullptr);
	if (!videoEncoder || !obs_encoder_get_display_name(videoId.constData()))
		return message("Recording.EncoderUnavailable").arg(QString::fromUtf8(videoId));
	obs_encoder_set_video(videoEncoder, video);
	configureRescale(videoEncoder, config);

	const auto path = recordingFilename(config, hybrid ? "mp4" : "mkv");
	if (path.isEmpty())
		return message("Recording.BadPath");

	OBSDataAutoRelease outputSettings = obs_data_create();
	obs_data_set_string(outputSettings, "path", path.toUtf8().constData());
	obs_data_set_string(outputSettings, "muxer_settings",
			    setting(config, "AdvOut", "RecMuxerCustom").constData());
	obs_data_set_bool(outputSettings, "split_file", false);
	const char *id = hybrid ? "mp4_output" : "ffmpeg_muxer";
	if (!obs_output_get_display_name(id))
		return message("Recording.MuxerUnavailable").arg(QString::fromLatin1(id));
	output_ = obs_output_create(id, "SceneRoute Recording", outputSettings, nullptr);
	if (!output_)
		return message("Recording.MuxerUnavailable").arg(QString::fromLatin1(id));
	obs_output_set_video_encoder(output_, videoEncoder);

	auto audioId = setting(config, "AdvOut", "RecAudioEncoder");
	if (audioId == "none")
		audioId = setting(config, "AdvOut", "AudioEncoder");
	size_t outputTrack = 0;
	for (size_t track = 0; track < MAX_AUDIO_MIXES; ++track) {
		if (!(tracks & (1u << track)))
			continue;
		const QByteArray trackName = "Track" + QByteArray::number(static_cast<int>(track + 1));
		const auto name = setting(config, "AdvOut", (trackName + "Name").constData());
		const auto bitrate = config_get_uint(config, "AdvOut", (trackName + "Bitrate").constData());
		OBSDataAutoRelease settings = obs_data_create();
		if (bitrate)
			obs_data_set_int(settings, "bitrate", bitrate);
		OBSEncoderAutoRelease encoder = obs_audio_encoder_create(audioId.constData(),
								       name.isEmpty() ? trackName.constData() : name.constData(),
								       settings, track, nullptr);
		if (!encoder || !obs_encoder_get_display_name(audioId.constData()))
			return message("Recording.EncoderUnavailable").arg(QString::fromUtf8(audioId));
		obs_encoder_set_audio(encoder, audio);
		obs_output_set_audio_encoder(output_, encoder, outputTrack++);
	}
	return {};
}

void Recording::setState(State state, const QString &error)
{
	state_ = state;
	if (changed_)
		changed_(state, error);
}

void Recording::start(video_t *video, uint32_t tracks, audio_t *audio)
{
	if (state_ != State::Idle)
		return;
	setState(State::Starting);
	const QString error = configure(video, tracks, audio ? audio : obs_get_audio());
	if (!error.isEmpty()) {
		releaseOutput();
		setState(State::Idle, error);
		return;
	}

	auto *handler = obs_output_get_signal_handler(output_);
	signal_handler_connect(handler, "start", outputStarted, this);
	signal_handler_connect(handler, "stop", outputStopped, this);
	if (!obs_output_start(output_)) {
		const char *lastError = obs_output_get_last_error(output_);
		const QString reason = lastError && *lastError ? QString::fromUtf8(lastError) : message("Recording.StartError");
		releaseOutput();
		setState(State::Idle, reason);
	}
}

void Recording::stop()
{
	if (state_ != State::Active)
		return;
	setState(State::Stopping);
	obs_output_stop(output_);
}

void Recording::shutdown()
{
	if (state_ == State::Idle)
		return;
	if (obs_output_active(output_)) {
		obs_output_stop(output_);
		// Drain while OBS still owns the render and audio threads. Keep profile
		// or application shutdown synchronous without processing another Qt event.
		QElapsedTimer gracePeriod;
		gracePeriod.start();
		while (obs_output_active(output_) && gracePeriod.elapsed() < 3000)
			os_sleep_ms(10);
		if (obs_output_active(output_))
			blog(LOG_WARNING, "[SceneRoute] Graceful recording stop timed out; finalizing through libobs");
	}
	releaseOutput();
	setState(State::Idle);
}

void Recording::releaseOutput()
{
	if (!output_)
		return;

	auto *handler = obs_output_get_signal_handler(output_);
	signal_handler_disconnect(handler, "start", outputStarted, this);
	signal_handler_disconnect(handler, "stop", outputStopped, this);
	++generation_;
	// libobs stops active outputs and waits for the encoder callbacks before destroying them.
	obs_output_release(std::exchange(output_, nullptr));
}

void Recording::outputStarted(void *data, calldata_t *)
{
	auto *recording = static_cast<Recording *>(data);
	const auto generation = recording->generation_;
	QMetaObject::invokeMethod(recording, [recording, generation] {
		if (generation == recording->generation_ && recording->state_ == State::Starting &&
		    obs_output_active(recording->output_))
			recording->setState(State::Active);
	}, Qt::QueuedConnection);
}

void Recording::outputStopped(void *data, calldata_t *params)
{
	auto *recording = static_cast<Recording *>(data);
	const auto generation = recording->generation_;
	const int code = static_cast<int>(calldata_int(params, "code"));
	const QByteArray lastError = calldata_string(params, "last_error");
	QMetaObject::invokeMethod(recording, [recording, generation, code, lastError] {
		if (generation == recording->generation_) {
			recording->releaseOutput();
			const QString error = code == OBS_OUTPUT_SUCCESS ? QString{} : recordingError(code, lastError.constData());
			recording->setState(State::Idle, error);
		}
	}, Qt::QueuedConnection);
}

} // namespace sceneroute
