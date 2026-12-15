#pragma once
#include <QQuickItem>
#include <QImage>
#include <QUrl>
#include <functional>
#include <memory>

namespace scalar {
// Native system web view: WebView2 on Windows, shared WebKitGTK on Linux.
// Native packages use the system engine; AppImage supplies a private WebKit runtime.
class SystemBrowser : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(QUrl url READ url NOTIFY changed)
    Q_PROPERTY(QString title READ title NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(bool canGoBack READ canGoBack NOTIFY changed)
    Q_PROPERTY(bool canGoForward READ canGoForward NOTIFY changed)
    Q_PROPERTY(bool browserFocused READ browserFocused NOTIFY changed)
    Q_PROPERTY(bool suspended READ suspended WRITE setSuspended NOTIFY suspendedChanged)
    Q_PROPERTY(bool resizing READ resizing WRITE setResizing NOTIFY resizingChanged)
    Q_PROPERTY(QUrl resizePreview READ resizePreview NOTIFY resizePreviewChanged)
    Q_PROPERTY(bool resizePreviewPresented READ resizePreviewPresented NOTIFY resizePreviewPresentedChanged)
public:
    explicit SystemBrowser(QQuickItem* parent=nullptr);
    ~SystemBrowser() override;
    QUrl url() const {return url_;}
    QString title() const {return title_;}
    QString error() const {return error_;}
    bool loading() const {return loading_;}
    bool ready() const {return ready_;}
    bool canGoBack() const {return back_;}
    bool canGoForward() const {return forward_;}
    bool browserFocused() const {return focused_;}
    bool suspended() const {return suspended_;}
    void setSuspended(bool value);
    bool resizing() const {return resizing_;}
    void setResizing(bool value);
    QUrl resizePreview() const {return resizePreview_;}
    bool resizePreviewPresented() const {return previewPresented_;}
    Q_INVOKABLE void presentResizePreview();
    static constexpr int ResizePreviewExtent=160;
    Q_INVOKABLE void navigate(const QString& address);
    Q_INVOKABLE void goBack();
    Q_INVOKABLE void goForward();
    Q_INVOKABLE void reload();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void openExternal();
    static QUrl addressUrl(const QString& address);
signals:
    void changed();
    void suspendedChanged();
    void resizingChanged();
    void resizePreviewChanged();
    void resizePreviewPresentedChanged();
    void focusAddressRequested();
protected:
    using ResizeCapture = std::function<QImage()>;
    virtual ResizeCapture prepareResizeCapture() const;
    void geometryChange(const QRectF& next,const QRectF& previous) override;
    void itemChange(ItemChange change,const ItemChangeData& data) override;
    bool eventFilter(QObject* object,QEvent* event) override;
private:
    void initialize();
    void startResizeCapture();
    void syncGeometry();
    void updateState();
    void fail(const QString& message);
    struct Native;
    std::unique_ptr<Native> native_;
    QUrl url_{QStringLiteral("https://www.google.com")};
    QString title_,error_;
    bool loading_=false,ready_=false,back_=false,forward_=false,focused_=false,suspended_=false;
    bool resizing_=false;
    bool previewPresented_=false,previewMouseGrabbed_=false,previewCaptureRunning_=false;
    int previewFramesLeft_=0;
    QMetaObject::Connection previewFrameConnection_;
    quint64 previewGeneration_=0;
    ResizeCapture pendingResizeCapture_;
    QUrl resizePreview_;
};
}
