#include <obs-module.h>
#include <obs-frontend-api.h>
#include <util/config-file.h>

#include "record_button.hpp"
#include "recording.hpp"
#include "updates.hpp"
#ifndef SCENEROUTE_PROTOTYPE
#include "routes.hpp"
#include "routed_audio.hpp"
#include "routed_video.hpp"
#endif

#include <QCloseEvent>
#include <QAction>
#include <QMessageBox>
#include <QPointer>
#include <QTimer>
#include <QVersionNumber>
#include <QWidget>

#include <cstring>
#include <memory>

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE("sceneroute", "en-US")
MODULE_EXPORT const char *obs_module_name() { return "SceneRoute"; }
MODULE_EXPORT const char *obs_module_description() { return "Independent OBS recording and source routing"; }

namespace sceneroute {
namespace {

QString message(const char *key)
{
    return QString::fromUtf8(obs_module_text(key));
}

#ifndef SCENEROUTE_PROTOTYPE
void selectStreamScene(obs_source_t *scene)
{
    OBSSourceAutoRelease program = obs_frontend_get_current_scene();
    if (program.Get() != scene)
        obs_frontend_set_current_scene(scene);

    OBSSourceAutoRelease transition = obs_get_output_source(0);
    if (!transition || obs_source_get_type(transition) != OBS_SOURCE_TYPE_TRANSITION)
        return;

    // Complete the start-time switch before the native encoder sees a frame.
    // Preserve the scene copy OBS prepared when Studio Mode duplicates scenes.
    const auto matches = [scene](obs_source_t *source) {
        return source && std::strcmp(obs_source_get_name(source), obs_source_get_name(scene)) == 0;
    };
    OBSSourceAutoRelease next = obs_transition_get_source(transition, OBS_TRANSITION_SOURCE_B);
    if (matches(next)) {
        obs_transition_set(transition, next);
        return;
    }
    OBSSourceAutoRelease active = obs_transition_get_source(transition, OBS_TRANSITION_SOURCE_A);
    if (!matches(active) || next)
        obs_transition_set(transition, scene);
}
#endif

class Plugin final : public QObject {
public:
    Plugin()
        : button_([this] { toggle(); }),
          recording_([this](Recording::State state, const QString &error) { changed(state, error); })
#ifndef SCENEROUTE_PROTOTYPE
          , routes_([this] { refresh(); }), video_(routes_), audio_(routes_)
#endif
    {
#ifndef SCENEROUTE_PROTOTYPE
        routes_.attach();
        refreshTimer_.setInterval(180);
        connect(&refreshTimer_, &QTimer::timeout, this, [this] {
            if (ready_ && recording_.state() != Recording::State::Idle)
                refresh();
        });
        refreshTimer_.start();
#endif
        obs_frontend_add_event_callback(event, this);
    }

    ~Plugin() override
    {
        stopAll();
        if (!exiting_)
            obs_frontend_remove_event_callback(event, this);
    }

protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (object == main_ && event->type() == QEvent::Close &&
            recording_.state() != Recording::State::Idle) {
            static_cast<QCloseEvent *>(event)->ignore();
            closePending_ = true;
            recording_.stop();
            return true;
        }
        return QObject::eventFilter(object, event);
    }

private:
    static void event(enum obs_frontend_event type, void *context)
    {
        static_cast<Plugin *>(context)->onEvent(type);
    }

    void onEvent(enum obs_frontend_event type)
    {
        switch (type) {
        case OBS_FRONTEND_EVENT_FINISHED_LOADING:
            main_ = static_cast<QWidget *>(obs_frontend_get_main_window());
            if (main_)
                main_->installEventFilter(this);
            if (!button_.attach(main_))
                showError(message("ControlsNotFound"));
            updates_.attach(main_);
#ifndef SCENEROUTE_PROTOTYPE
            if (auto *restore = static_cast<QAction *>(
                    obs_frontend_add_tools_menu_qaction(message("RestoreRouting").toUtf8().constData()))) {
                restore->setCheckable(true);
                restoreAction_ = restore;
                connect(restore, &QAction::triggered, this, [this](bool restoreNative) {
                    if (recording_.state() != Recording::State::Idle || obs_frontend_streaming_active()) {
                        restoreAction_->setChecked(bypassRouting_);
                        showError(message("StopOutputs"));
                        return;
                    }
                    bypassRouting_ = restoreNative;
                    if (bypassRouting_)
                        stopAll();
                    else
                        refresh();
                    obs_frontend_save();
                });
            }
#endif
            if (obs_frontend_recording_active()) {
                obs_frontend_recording_stop();
                showError(message("NativeRecordingStarted"));
            }
            ready_ = true;
            refresh();
            blog(LOG_INFO, "[SceneRoute] %s initialized for OBS %s", SCENEROUTE_VERSION, obs_get_version_string());
            break;
        case OBS_FRONTEND_EVENT_PROFILE_CHANGING:
        case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGING:
            ready_ = false;
            stopAll();
            break;
        case OBS_FRONTEND_EVENT_PROFILE_CHANGED:
        case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED:
            bypassRouting_ = false;
#ifndef SCENEROUTE_PROTOTYPE
            if (restoreAction_)
                restoreAction_->setChecked(false);
#endif
            ready_ = true;
            refresh();
            break;
        case OBS_FRONTEND_EVENT_SCENE_CHANGED:
        case OBS_FRONTEND_EVENT_SCENE_LIST_CHANGED:
            refresh();
            break;
        case OBS_FRONTEND_EVENT_STREAMING_STARTING:
            suppressNativeAutoRecord();
#ifndef SCENEROUTE_PROTOTYPE
            if (ready_ && !bypassRouting_) {
                if (auto scene = routes_.selectedScene(false))
                    selectStreamScene(scene);
            }
#endif
            refresh();
            break;
        case OBS_FRONTEND_EVENT_SCRIPTING_SHUTDOWN:
            ready_ = false;
            shuttingDown_ = true;
            updates_.stop();
            stopAll();
            break;
        case OBS_FRONTEND_EVENT_EXIT:
            exiting_ = true;
            break;
        default:
            break;
        }
    }

    void suppressNativeAutoRecord()
    {
        // OBSBasic_Streaming.cpp reads this flag later in the same StartStreaming call.
        auto *config = obs_frontend_get_user_config();
        if (!config || !config_get_bool(config, "BasicWindow", "RecordWhenStreaming"))
            return;
        config_set_bool(config, "BasicWindow", "RecordWhenStreaming", false);
        QTimer::singleShot(0, this, [] {
            if (auto *current = obs_frontend_get_user_config())
                config_set_bool(current, "BasicWindow", "RecordWhenStreaming", true);
        });
        blog(LOG_INFO, "[SceneRoute] Skipped OBS auto-record on stream start");
    }

    void refresh()
    {
#ifndef SCENEROUTE_PROTOTYPE
        if (ready_ && !bypassRouting_) {
            video_.refresh();
            audio_.refresh();
        }
#endif
    }

    void toggle()
    {
        if (recording_.state() == Recording::State::Active) {
            recording_.stop();
            return;
        }
        if (recording_.state() != Recording::State::Idle || !ready_)
            return;
        if (bypassRouting_) {
            showError(message("RoutingPaused"));
            return;
        }
        if (obs_frontend_recording_active()) {
            showError(message("NativeRecordingActive"));
            return;
        }
#ifdef SCENEROUTE_PROTOTYPE
        obs_source_t *game = obs_get_source_by_name("SceneRoute Game");
        if (!game) {
            showError(QStringLiteral("Prototype requires a source named SceneRoute Game."));
            return;
        }
        view_ = obs_view_create();
        obs_view_set_source(view_, 0, game);
        obs_source_release(game);
        video_t *video = obs_view_add(view_);
        if (!video) {
            dropMedia();
            showError(message("VideoFailed"));
            return;
        }
        recording_.start(video, 1);
#else
        auto scene = routes_.selectedScene(true);
        video_t *video = video_.start(scene);
        if (!video) {
            showError(message("VideoFailed"));
            return;
        }
        audio_t *audio = audio_.start(scene);
        if (!audio) {
            dropMedia();
            showError(message("AudioFailed"));
            return;
        }
        const uint32_t tracks = audio_.tracks();
        recording_.start(video, tracks ? tracks : 1u, audio);
#endif
        if (recording_.state() == Recording::State::Idle)
            dropMedia();
    }

    void changed(Recording::State state, const QString &error)
    {
        switch (state) {
        case Recording::State::Idle:
            button_.setState(RecordButton::State::Idle);
            dropMedia();
            if (closePending_ && main_) {
                closePending_ = false;
                QTimer::singleShot(0, main_, [window = main_] { if (window) window->close(); });
            }
            break;
        case Recording::State::Starting:
            button_.setState(RecordButton::State::Starting);
            break;
        case Recording::State::Active:
            button_.setState(RecordButton::State::Recording);
            if (closePending_)
                recording_.stop();
            break;
        case Recording::State::Stopping:
            button_.setState(RecordButton::State::Stopping);
            break;
        }
        if (!error.isEmpty() && !shuttingDown_)
            showError(error);
    }

    void dropMedia()
    {
#ifdef SCENEROUTE_PROTOTYPE
        if (view_) {
            obs_view_remove(view_);
            obs_view_destroy(view_);
            view_ = nullptr;
        }
#else
        audio_.stop();
        video_.stop();
#endif
    }

    void stopAll()
    {
        recording_.shutdown();
        dropMedia();
#ifndef SCENEROUTE_PROTOTYPE
        audio_.clear();
        video_.clear();
#endif
    }

    void showError(const QString &error)
    {
        blog(LOG_ERROR, "[SceneRoute] %s", error.toUtf8().constData());
        if (main_) {
            auto *message = new QMessageBox(QMessageBox::Warning, QStringLiteral("SceneRoute"), error,
                                           QMessageBox::Ok, main_);
            message->setAttribute(Qt::WA_DeleteOnClose);
            message->open();
        }
    }

    QPointer<QWidget> main_;
    RecordButton button_;
    Recording recording_;
    Updates updates_;
#ifdef SCENEROUTE_PROTOTYPE
    obs_view_t *view_ = nullptr;
#else
    Routes routes_;
    RoutedVideo video_;
    RoutedAudio audio_;
    QTimer refreshTimer_;
    QPointer<QAction> restoreAction_;
#endif
    bool ready_ = false;
    bool closePending_ = false;
    bool shuttingDown_ = false;
    bool exiting_ = false;
    bool bypassRouting_ = false;
};

std::unique_ptr<Plugin> plugin;

} // namespace
} // namespace sceneroute

bool obs_module_load()
{
    const auto versionText = QString::fromUtf8(obs_get_version_string());
    const auto version = QVersionNumber::fromString(versionText);
    const auto minVersion = QVersionNumber::fromString(QStringLiteral(SCENEROUTE_OBS_MIN_VERSION));
    if (version.segmentCount() != 3 || version.toString() != versionText || version < minVersion) {
        blog(LOG_ERROR, "[SceneRoute] Requires OBS Studio %s or later. Found %s.",
             SCENEROUTE_OBS_MIN_VERSION, obs_get_version_string());
        return false;
    }
#ifndef SCENEROUTE_PROTOTYPE
    sceneroute::RoutedVideo::registerSources();
#endif
    sceneroute::plugin = std::make_unique<sceneroute::Plugin>();
    return true;
}

void obs_module_unload()
{
    sceneroute::plugin.reset();
}
