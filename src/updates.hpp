#pragma once

#include <QObject>
#include <QPointer>

#include <thread>

class QWidget;

namespace sceneroute {

class Updates final : public QObject {
public:
    void attach(QWidget *window);
    void stop();

private:
    void check(bool manual);
    void finished(const QByteArray &body);
    void show(const char *key, const QString &tag = {});

    QPointer<QWidget> window_;
    bool manual_ = false;
    std::jthread worker_;
};

} // namespace sceneroute
