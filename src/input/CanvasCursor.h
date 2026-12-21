#pragma once
#include <QAbstractNativeEventFilter>
#include <QCursor>
#include <QObject>
#include <QPointer>
#include <QPointF>
#include <optional>

class QQuickWindow;
namespace scalar {
class CanvasItem;
// Tablet events bypass Qt Quick's mouse cursor owner. Keep the item, window
// and native cursor in agreement only while the tablet belongs to the canvas.
class CanvasCursor final : public QObject, public QAbstractNativeEventFilter {
public:
    explicit CanvasCursor(CanvasItem* canvas);
    ~CanvasCursor() override;
    void tabletTarget(bool ownsPointer);
    void mouseTarget(QPointF position);
    void mouseLeft(){mousePosition_.reset();}
    void refreshMouse();
    void clearTablet();
    void refresh();
    bool nativeEventFilter(const QByteArray&,void* message,qintptr* result) override;
private:
    CanvasItem* canvas_;
    QPointer<QQuickWindow> window_;
    std::optional<QCursor> previousCursor_,appliedCursor_;
    std::optional<QPointF> mousePosition_;
    bool tabletOwnsPointer_=false;
    void attachWindow(QQuickWindow* window);
};
}
