#include "AppUpdates.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QVersionNumber>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <appmodel.h>
#endif

namespace scalar {
namespace {
bool fromMicrosoftStore()
{
#ifdef Q_OS_WIN
    wchar_t packageName[PACKAGE_FULL_NAME_MAX_LENGTH + 1];
    UINT32 length = sizeof(packageName) / sizeof(packageName[0]);
    PackageOrigin origin = PackageOrigin_Unknown;
    return GetCurrentPackageFullName(&length, packageName) == ERROR_SUCCESS
        && GetStagedPackageOrigin(packageName, &origin) == ERROR_SUCCESS
        && origin == PackageOrigin_Store;
#else
    return false;
#endif
}

QVersionNumber releaseVersion(QString tag)
{
    if (tag.startsWith(u'v'))
        tag.remove(0, 1);
    qsizetype suffix = 0;
    const auto version = QVersionNumber::fromString(tag, &suffix);
    return suffix == tag.size() ? version : QVersionNumber{};
}
}

AppUpdates::AppUpdates(QObject* parent, const QUrl& releaseEndpoint)
    : QObject(parent), releaseEndpoint_(releaseEndpoint), storeInstallation_(fromMicrosoftStore())
{
}

void AppUpdates::check()
{
    if (storeInstallation_ || checking_)
        return;

    checking_ = true;
    checkFailed_ = false;
    availableVersion_.clear();
    emit changed();

    QNetworkRequest request(releaseEndpoint_);
    request.setTransferTimeout(8000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Scalar"));
    auto* reply = network_.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        const auto release = QJsonDocument::fromJson(reply->readAll()).object();
        const auto tag = release.value(QStringLiteral("tag_name")).toString();
        const auto latest = releaseVersion(tag);
        const auto installed = releaseVersion(QCoreApplication::applicationVersion());
        checkFailed_ = reply->error() != QNetworkReply::NoError || latest.isNull() || installed.isNull();
        if (!checkFailed_ && latest.normalized() > installed.normalized())
            availableVersion_ = tag.startsWith(u'v') ? tag.mid(1) : tag;
        checking_ = false;
        reply->deleteLater();
        emit changed();
    });
}
}
