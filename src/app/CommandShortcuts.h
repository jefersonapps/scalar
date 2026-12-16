#pragma once
#include <QObject>
#include <QVariantList>
#include <QVariantMap>
#include <QStringList>
namespace scalar {
class Library;
class CommandShortcuts : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList entries READ entries NOTIFY changed)
    Q_PROPERTY(QVariantMap bindings READ bindings NOTIFY changed)
    Q_PROPERTY(QVariantMap labels READ labels NOTIFY changed)
public:
    explicit CommandShortcuts(QObject* parent=nullptr);
    void load(Library* library);
    QVariantList entries() const;
    QVariantMap bindings() const { return bindings_; }
    QVariantMap labels() const;
    Q_INVOKABLE QString describe(const QString& id) const;
    Q_INVOKABLE QString capture(int key,int modifiers) const;
    Q_INVOKABLE QString conflict(const QString& id,const QString& sequence) const;
    Q_INVOKABLE QString setShortcut(const QString& id,const QString& sequence);
    Q_INVOKABLE void resetDefaults();
    Q_INVOKABLE bool matches(const QString& id,int key,int modifiers) const;
signals:
    void changed();
private:
    struct Definition { QString id,label,category; QStringList keys; QString displayLabel() const; };
    QList<Definition> definitions_;
    QVariantMap bindings_;
    Library* library_=nullptr;
    void persist();
    QString normalized(const QString& sequence) const;
    QString validation(const QString& sequence) const;
};
}
