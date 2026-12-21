#pragma once

#include <QNetworkAccessManager>
#include <QObject>
#include <QUrl>

namespace scalar {
class AppUpdates : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool storeInstallation READ storeInstallation CONSTANT)
    Q_PROPERTY(bool checking READ checking NOTIFY changed)
    Q_PROPERTY(bool checkFailed READ checkFailed NOTIFY changed)
    Q_PROPERTY(QString availableVersion READ availableVersion NOTIFY changed)

public:
    explicit AppUpdates(QObject* parent, const QUrl& releaseEndpoint =
        QUrl(QStringLiteral("https://api.github.com/repos/jefersonapps/scalar/releases/latest")));

    bool storeInstallation() const { return storeInstallation_; }
    bool checking() const { return checking_; }
    bool checkFailed() const { return checkFailed_; }
    QString availableVersion() const { return availableVersion_; }

    Q_INVOKABLE void check();

signals:
    void changed();

private:
    QNetworkAccessManager network_;
    const QUrl releaseEndpoint_;
    const bool storeInstallation_;
    bool checking_ = false;
    bool checkFailed_ = false;
    QString availableVersion_;
};
}
