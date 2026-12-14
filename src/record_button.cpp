#include "record_button.hpp"

#include <obs-frontend-api.h>
#include <util/base.h>

#include <QAction>
#include <QDockWidget>
#include <QMenu>
#include <QMetaMethod>
#include <QPushButton>
#include <QSystemTrayIcon>

#include <utility>

namespace sceneroute {
namespace {

QString label(const char *key, const char *fallback)
{
    const char *translation = obs_frontend_get_locale_string(key);
    return QString::fromUtf8(translation ? translation : fallback);
}

QString startLabel()
{
    return label("Basic.Main.StartRecording", "Start Recording");
}

QString stopLabel()
{
    return label("Basic.Main.StopRecording", "Stop Recording");
}

QString stoppingLabel()
{
    return label("Basic.Main.StoppingRecording", "Stopping Recording...");
}

QMetaMethod nativeRecordSlot(const QWidget *window)
{
    const auto *meta = window->metaObject();
    return meta->method(meta->indexOfSlot("RecordActionTriggered()"));
}

QMetaMethod controlsRecordSignal(const QWidget *controls)
{
    const auto *meta = controls->metaObject();
    return meta->method(meta->indexOfSignal("RecordButtonClicked()"));
}

void setButtonClass(QPushButton *button, const QVariant &classes)
{
    if (button->property("class") != classes) {
        button->setProperty("class", classes);
        // Refresh stylesheet selectors that depend on the OBS theme's class property.
        const QString style = button->styleSheet();
        button->setStyleSheet(QStringLiteral("/* */"));
        button->setStyleSheet(style);
    }
}

} // namespace

RecordButton::RecordButton(std::function<void()> toggle) : toggle_(std::move(toggle)) {}

RecordButton::~RecordButton()
{
    if (buttonConnection_ && button_ && controls_ && window_) {
        QObject::disconnect(buttonConnection_);
        QObject::connect(controls_, controlsRecordSignal(controls_), window_, nativeRecordSlot(window_));
        button_->setText(originalButtonText_);
        setButtonClass(button_, originalButtonClass_);
        button_->setEnabled(originalButtonEnabled_);
    }
    if (trayConnection_ && trayAction_ && window_) {
        QObject::disconnect(trayConnection_);
        QObject::connect(trayAction_, QMetaMethod::fromSignal(&QAction::triggered), window_,
                         nativeRecordSlot(window_));
        trayAction_->setText(originalTrayText_);
        trayAction_->setEnabled(originalTrayEnabled_);
    }
}

bool RecordButton::attach(QWidget *mainWindow)
{
    if (buttonConnection_ && button_) {
        return window_ == mainWindow;
    }
    if (!mainWindow) {
        return false;
    }

    // OBS 33.0.3: OBSBasicControls.ui names the stock button, OBSBasicControls.cpp
    // forwards clicked() to RecordButtonClicked(), and OBSBasic.cpp connects that
    // signal to RecordActionTriggered(). Qt does not identify typed receiver
    // methods through the meta-object, so scope disconnection to this signal
    // and the OBS main window receiver.
    const auto *dock = mainWindow->findChild<QDockWidget *>(QStringLiteral("controlsDock"));
    auto *controls = dock ? dock->widget() : nullptr;
    auto *button = controls ? controls->findChild<QPushButton *>(QStringLiteral("recordButton")) : nullptr;
    const auto signal = controls ? controlsRecordSignal(controls) : QMetaMethod();
    const auto slot = nativeRecordSlot(mainWindow);
    if (!button || !controls->inherits("OBSBasicControls") || !signal.isValid() || !slot.isValid() || !toggle_ ||
        !QObject::disconnect(controls, signal, mainWindow, QMetaMethod())) {
        if (!button) {
            button = mainWindow->findChild<QPushButton *>(QStringLiteral("recordButton"));
        }
        if (button) {
            button->setEnabled(false);
        }
        blog(LOG_ERROR, "[SceneRoute] Could not replace the OBS 33.0.3 recording button connection");
        return false;
    }

    window_ = mainWindow;
    controls_ = controls;
    button_ = button;
    originalButtonText_ = button_->text();
    originalButtonClass_ = button_->property("class");
    originalButtonEnabled_ = button_->isEnabledTo(button_->parentWidget());
    buttonConnection_ = QObject::connect(button, &QPushButton::clicked, this, [this] { toggle_(); });

    attachTrayAction();
    setState(State::Idle);
    return true;
}

void RecordButton::attachTrayAction()
{
    const auto *tray = window_->findChild<QSystemTrayIcon *>(QString(), Qt::FindDirectChildrenOnly);
    const QMenu *menu = tray ? tray->contextMenu() : nullptr;
    if (!menu) {
        return;
    }

    // OBSBasic_SysTray.cpp gives this action no object name. Match the OBS text
    // within the tray menu and verify the action is connected to the record slot.
    const auto signal = QMetaMethod::fromSignal(&QAction::triggered);
    for (auto *action : menu->actions()) {
        if (action->text() != startLabel() && action->text() != stopLabel() && action->text() != stoppingLabel()) {
            continue;
        }
        if (!QObject::disconnect(action, signal, window_, QMetaMethod())) {
            action->setEnabled(false);
            blog(LOG_WARNING, "[SceneRoute] Could not replace the OBS tray recording action; disabled the action");
            return;
        }
        trayAction_ = action;
        originalTrayText_ = action->text();
        originalTrayEnabled_ = action->isEnabled();
        trayConnection_ = QObject::connect(action, &QAction::triggered, this, [this] { toggle_(); });
        return;
    }
}

void RecordButton::setState(State state)
{
    QString text;
    switch (state) {
    case State::Idle:
        text = startLabel();
        break;
    case State::Starting:
        text = label("Basic.Main.PreparingStream", "Preparing...");
        break;
    case State::Recording:
        text = stopLabel();
        break;
    case State::Stopping:
        text = stoppingLabel();
        break;
    }

    const bool enabled = state == State::Idle || state == State::Recording;
    if (button_) {
        const bool active = state == State::Recording || state == State::Stopping;
        button_->setText(text);
        setButtonClass(button_, active ? QVariant(QStringLiteral("state-active")) : originalButtonClass_);
        button_->setEnabled(enabled && originalButtonEnabled_);
    }
    if (trayAction_) {
        trayAction_->setText(text);
        trayAction_->setEnabled(enabled && originalTrayEnabled_);
    }
}

} // namespace sceneroute
