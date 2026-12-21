#include "CanvasCursor.h"
#include "canvas/CanvasItem.h"
#include <QGuiApplication>
#include <QQuickWindow>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace scalar {
CanvasCursor::CanvasCursor(CanvasItem* canvas):QObject(canvas),canvas_(canvas){
    connect(canvas,&QQuickItem::windowChanged,this,&CanvasCursor::attachWindow);
    attachWindow(canvas->window());
#ifdef Q_OS_WIN
    qGuiApp->installNativeEventFilter(this);
#endif
}
CanvasCursor::~CanvasCursor(){
    clearTablet();
#ifdef Q_OS_WIN
    if(qGuiApp)qGuiApp->removeNativeEventFilter(this);
#endif
}
void CanvasCursor::attachWindow(QQuickWindow* window){
    mouseLeft();clearTablet();window_=window;
}
void CanvasCursor::tabletTarget(bool ownsPointer){
    mouseLeft();
    if(!ownsPointer){clearTablet();return;}
    tabletOwnsPointer_=true;
}
void CanvasCursor::mouseTarget(QPointF position){
    mousePosition_=position;
    refreshMouse();
}
void CanvasCursor::refreshMouse(){
    if(!window_||!mousePosition_||canvas_->tabletInProximity_||!canvas_->canvasOwnsPointer(*mousePosition_))return;
    // A tablet session may have changed the window cursor without changing
    // Qt Quick's cached mouse cursor item. Repair that handoff on real hover.
    window_->setCursor(canvas_->cursor());
}
void CanvasCursor::clearTablet(){
    tabletOwnsPointer_=false;
    // Another control may already have set a new cursor; never undo its work.
    if(window_&&previousCursor_&&appliedCursor_&&window_->cursor()==*appliedCursor_)
        window_->setCursor(*previousCursor_);
    previousCursor_.reset();appliedCursor_.reset();
}
void CanvasCursor::refresh(){
    if(!tabletOwnsPointer_||!window_)return;
    if(!canvas_->isVisible()||!canvas_->isEnabled()){clearTablet();return;}
    if(!previousCursor_)previousCursor_=window_->cursor();
    appliedCursor_=canvas_->cursor();
    // Reapply even when the item cursor has not changed: Qt Quick may still
    // remember the last mouse position over a toolbar or another control.
    window_->setCursor(*appliedCursor_);
#ifdef Q_OS_WIN
    if(QGuiApplication::platformName()=="windows"&&window_->isActive()
       &&!QGuiApplication::overrideCursor()&&(appliedCursor_->shape()==Qt::CrossCursor||appliedCursor_->shape()==Qt::PointingHandCursor)){
        static const auto cross=LoadCursorW(nullptr,IDC_CROSS);
        static const auto pointer=LoadCursorW(nullptr,IDC_HAND);
        const auto cursor=appliedCursor_->shape()==Qt::PointingHandCursor?pointer:cross;if(cursor)SetCursor(cursor);
    }
#endif
}
bool CanvasCursor::nativeEventFilter(const QByteArray&,void* message,qintptr* result){
#ifdef Q_OS_WIN
    if(!tabletOwnsPointer_||!window_||!window_->isActive()||!canvas_->isVisible()||!canvas_->isEnabled()
       ||QGuiApplication::platformName()!="windows"||QGuiApplication::overrideCursor()
       ||(canvas_->cursor().shape()!=Qt::CrossCursor&&canvas_->cursor().shape()!=Qt::PointingHandCursor))return false;
    const auto* event=static_cast<MSG*>(message);
    if(event->message!=WM_SETCURSOR||event->hwnd!=reinterpret_cast<HWND>(window_->winId())
       ||LOWORD(event->lParam)!=HTCLIENT)return false;
    // Do not impose an ink cursor on controls, native children, window borders,
    // other windows, or a mouse that moved away from the tablet's last position.
    const auto local=canvas_->mapFromScene(window_->mapFromGlobal(QCursor::pos()));
    if(!canvas_->canvasOwnsPointer(local))return false;
    refresh();*result=TRUE;return true;
#else
    Q_UNUSED(message);Q_UNUSED(result);
#endif
    return false;
}
}
