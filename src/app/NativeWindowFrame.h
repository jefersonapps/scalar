#pragma once
#include <QAbstractNativeEventFilter>
#include <QObject>
#include <QPointer>
#include <QQuickItem>
#include <QWindow>
#include <QColor>
namespace scalar {
// Integrate the title bar with the native frame on Windows and use a
// client-side frame on Linux.
class NativeWindowFrame : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT
    Q_PROPERTY(QWindow* window READ window WRITE setWindow NOTIFY changed)
    Q_PROPERTY(QQuickItem* titleBar READ titleBar WRITE setTitleBar NOTIFY changed)
    Q_PROPERTY(bool integrated READ integrated NOTIFY changed)
    Q_PROPERTY(bool clientDecorated READ clientDecorated NOTIFY changed)
    Q_PROPERTY(int cornerRadius READ cornerRadius CONSTANT)
    Q_PROPERTY(int captionHeight READ captionHeight NOTIFY changed)
    Q_PROPERTY(int captionButtonsWidth READ captionButtonsWidth NOTIFY changed)
    Q_PROPERTY(int hoveredButton READ hoveredButton NOTIFY hoverChanged)
    Q_PROPERTY(QColor backgroundColor READ backgroundColor WRITE setBackgroundColor NOTIFY appearanceChanged)
    Q_PROPERTY(QColor surfaceColor READ surfaceColor WRITE setSurfaceColor NOTIFY appearanceChanged)
    Q_PROPERTY(QColor borderColor READ borderColor WRITE setBorderColor NOTIFY appearanceChanged)
    Q_PROPERTY(int sidebarWidth MEMBER sidebarWidth_ NOTIFY appearanceChanged)
public:
    explicit NativeWindowFrame(QObject* parent=nullptr);
    ~NativeWindowFrame() override;
    QWindow* window() const { return window_; }
    QQuickItem* titleBar() const { return titleBar_; }
    void setWindow(QWindow* window);
    void setTitleBar(QQuickItem* item);
    bool integrated() const;
    bool clientDecorated() const;
    int cornerRadius() const;
    int captionHeight() const { return captionHeight_; }
    int captionButtonsWidth() const { return captionButtonsWidth_; }
    int hoveredButton() const { return hoveredButton_; }
    QColor backgroundColor() const { return backgroundColor_; }
    QColor surfaceColor() const { return surfaceColor_; }
    QColor borderColor() const { return borderColor_; }
    void setBackgroundColor(const QColor& color);
    void setSurfaceColor(const QColor& color);
    void setBorderColor(const QColor& color);
    Q_INVOKABLE void minimize();
    Q_INVOKABLE void toggleMaximize();
    Q_INVOKABLE void close();
    Q_INVOKABLE void prepareFullScreen();
    Q_INVOKABLE void useThemedMenu(QObject* menu);
    bool nativeEventFilter(const QByteArray&,void*,qintptr*) override;
signals:
    void changed();
    void hoverChanged();
    void appearanceChanged();
protected:
    bool eventFilter(QObject*,QEvent*) override;
private:
    QPointer<QWindow> window_;
    QPointer<QQuickItem> titleBar_;
    int captionHeight_=32,captionButtonsWidth_=138;
    int hoveredButton_=0;
    QColor backgroundColor_,surfaceColor_,borderColor_;
    int sidebarWidth_=0;
    bool refreshPending_=false;
    void scheduleRefresh();
    void refresh();
    void updateNativeColors();
};
}
