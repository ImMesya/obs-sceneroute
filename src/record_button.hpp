#pragma once

#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVariant>

#include <functional>

class QAction;
class QPushButton;
class QWidget;

namespace sceneroute {

class RecordButton final : public QObject {
public:
    enum class State { Idle, Starting, Recording, Stopping };

    explicit RecordButton(std::function<void()> toggle);
    ~RecordButton() override;

    bool attach(QWidget *mainWindow);
    void setState(State state);

private:
    void attachTrayAction();

    const std::function<void()> toggle_;
    QPointer<QWidget> window_;
    QPointer<QWidget> controls_;
    QPointer<QPushButton> button_;
    QPointer<QAction> trayAction_;
    QMetaObject::Connection buttonConnection_;
    QMetaObject::Connection trayConnection_;
    QString originalButtonText_;
    QVariant originalButtonClass_;
    bool originalButtonEnabled_ = true;
    QString originalTrayText_;
    bool originalTrayEnabled_ = true;
};

} // namespace sceneroute
