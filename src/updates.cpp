#include "updates.hpp"

#include <obs-frontend-api.h>
#include <obs-module.h>
#include <util/config-file.h>

#include <QAction>
#include <QDesktopServices>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QVersionNumber>

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <memory>
#include <utility>

namespace sceneroute {
namespace {

constexpr char configSection[] = "SceneRoute";
constexpr char startupSetting[] = "CheckForUpdatesOnStartup";

bool installerSupportsObs(const QString &name, const QString &pluginVersion, const QVersionNumber &obsVersion)
{
    // Releases can specify an exact OBS version, a tested range, or a minimum.
    static const QRegularExpression pattern(QStringLiteral(
        R"(\ASceneRoute-([0-9]+\.[0-9]+\.[0-9]+)-OBS([0-9]+\.[0-9]+\.[0-9]+)(?:-(plus|[0-9]+\.[0-9]+\.[0-9]+))?-Windows-x64-Setup\.exe\z)"));
    const auto match = pattern.match(name);
    if (!match.hasMatch() || match.captured(1) != pluginVersion)
        return false;
    const auto minVersion = QVersionNumber::fromString(match.captured(2));
    if (minVersion.segmentCount() != 3 || obsVersion < minVersion)
        return false;
    const auto upperBound = match.captured(3);
    if (upperBound == QStringLiteral("plus"))
        return true;
    const auto maxVersion = upperBound.isEmpty() ? minVersion : QVersionNumber::fromString(upperBound);
    return maxVersion.segmentCount() == 3 && obsVersion <= maxVersion;
}

QByteArray fetchLatestRelease(std::stop_token stop)
{
    using Handle = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
    const Handle session(WinHttpOpen(L"SceneRoute", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0), WinHttpCloseHandle);
    if (!session || !WinHttpSetTimeouts(session.get(), 3000, 3000, 3000, 3000))
        return {};
    const Handle server(WinHttpConnect(session.get(), L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0),
                        WinHttpCloseHandle);
    if (!server)
        return {};
    const Handle request(WinHttpOpenRequest(server.get(), L"GET", L"/repos/ImMesya/obs-sceneroute/releases/latest",
                                            nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                            WINHTTP_FLAG_SECURE), WinHttpCloseHandle);
    if (!request)
        return {};
    DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    if (!WinHttpSetOption(request.get(), WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy)) ||
        !WinHttpSendRequest(request.get(), L"Accept: application/vnd.github+json\r\n", DWORD(-1),
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        stop.stop_requested() || !WinHttpReceiveResponse(request.get(), nullptr))
        return {};

    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    if (!WinHttpQueryHeaders(request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX) ||
        status != HTTP_STATUS_OK)
        return {};

    constexpr qsizetype maxBytes = 1024 * 1024;
    QByteArray body;
    char buffer[8192];
    while (!stop.stop_requested()) {
        DWORD bytes = 0;
        if (!WinHttpReadData(request.get(), buffer, sizeof(buffer), &bytes) || body.size() + bytes > maxBytes)
            return {};
        if (!bytes)
            return body;
        body.append(buffer, bytes);
    }
    return {};
}

} // namespace

void Updates::attach(QWidget *window)
{
    window_ = window;
    if (!window_)
        return;

    auto *manual = static_cast<QAction *>(obs_frontend_add_tools_menu_qaction(obs_module_text("Updates.Check")));
    if (manual)
        connect(manual, &QAction::triggered, this, [this] { check(true); });

    auto *config = obs_frontend_get_user_config();
    if (!config)
        return;
    auto *startup = static_cast<QAction *>(obs_frontend_add_tools_menu_qaction(obs_module_text("Updates.CheckOnStartup")));
    if (!startup)
        return;

    startup->setCheckable(true);
    startup->setChecked(config_get_bool(config, configSection, startupSetting));
    connect(startup, &QAction::toggled, this, [this](bool enabled) {
        if (auto *userConfig = obs_frontend_get_user_config()) {
            config_set_bool(userConfig, configSection, startupSetting, enabled);
            config_save_safe(userConfig, "tmp", nullptr);
        }
        if (enabled)
            check(false);
    });
    if (startup->isChecked())
        check(false);
}

void Updates::check(bool manual)
{
    if (!window_)
        return;
    manual_ = manual_ || manual;
    if (worker_.joinable())
        return;

    worker_ = std::jthread([this](std::stop_token stop) {
        auto body = fetchLatestRelease(stop);
        if (!stop.stop_requested()) {
            QMetaObject::invokeMethod(this, [this, body = std::move(body)] { finished(body); }, Qt::QueuedConnection);
        }
    });
}

void Updates::finished(const QByteArray &body)
{
    worker_.join();
    const bool manual = std::exchange(manual_, false);

    const auto release = QJsonDocument::fromJson(body).object();
    const auto tag = release.value("tag_name").toString();
    static const QRegularExpression versionTag(QStringLiteral(R"(\Av([0-9]+\.[0-9]+\.[0-9]+)\z)"));
    const auto match = versionTag.match(tag);
    const auto remote = QVersionNumber::fromString(match.captured(1));
    if (!match.hasMatch() || remote.segmentCount() != 3 || !release.value("assets").isArray()) {
        if (manual)
            show("Updates.Failed");
        return;
    }
    const auto local = QVersionNumber::fromString(QStringLiteral(SCENEROUTE_VERSION));
    if (remote <= local) {
        if (manual)
            show("Updates.UpToDate");
        return;
    }

    const auto assets = release.value("assets").toArray();
    const auto pluginVersion = match.captured(1);
    const auto obsVersion = QVersionNumber::fromString(QString::fromUtf8(obs_get_version_string()));
    const bool compatible = std::any_of(assets.begin(), assets.end(), [&](const QJsonValue &asset) {
        return installerSupportsObs(asset.toObject().value("name").toString(), pluginVersion, obsVersion);
    });
    if (compatible)
        show("Updates.Available", tag);
    else if (manual)
        show("Updates.NoCompatible");
}

void Updates::show(const char *key, const QString &tag)
{
    if (!window_)
        return;
    auto *box = new QMessageBox(QMessageBox::Information, QStringLiteral("SceneRoute"), {}, QMessageBox::Ok, window_);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setTextFormat(Qt::PlainText);
    const auto text = QString::fromUtf8(obs_module_text(key));
    box->setText(tag.isEmpty() ? text : text.arg(tag.mid(1)));
    if (!tag.isEmpty()) {
        auto *open = box->addButton(QString::fromUtf8(obs_module_text("Updates.OpenRelease")), QMessageBox::ActionRole);
        connect(open, &QPushButton::clicked, box, [box, tag] {
            QDesktopServices::openUrl(QUrl(QStringLiteral("https://github.com/ImMesya/obs-sceneroute/releases/tag/") + tag));
            box->accept();
        });
    }
    box->open();
}

void Updates::stop()
{
    window_.clear();
    worker_.request_stop();
}

} // namespace sceneroute
