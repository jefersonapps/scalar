#include "NumericFieldCursor.h"
#include <QAbstractNativeEventFilter>
#include <QCursor>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTabletEvent>
#include <QTimer>
#include <optional>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace scalar {
namespace {
QQuickItem* numericAt(QQuickWindow* window,QPointF position){
    const auto windowPosition=position;
    auto* item=window->contentItem();
    while(auto* child=item->childAt(position.x(),position.y())){
        position=child->mapFromItem(item,position);item=child;
    }
    for(;item;item=item->parentItem()){
        if(item->isVisible()&&item->isEnabled()&&item->property("numericCursorArea").toBool())return item;
        // TextField backgrounds can be the childAt result even though the
        // numeric pointer area is a sibling above the background.
        for(auto* child:item->childItems())
            if(child->isVisible()&&child->isEnabled()&&child->property("numericCursorArea").toBool()
               &&child->contains(child->mapFromItem(window->contentItem(),windowPosition)))return child;
    }
    return nullptr;
}
class NumericFieldCursor final:public QObject,public QAbstractNativeEventFilter {
public:
    explicit NumericFieldCursor(QObject* parent):QObject(parent){
        qGuiApp->installEventFilter(this);
        qGuiApp->installNativeEventFilter(this);
    }
    ~NumericFieldCursor() override {
        clearDrag();
        clear();
        if(qGuiApp)qGuiApp->removeNativeEventFilter(this);
    }
    void setDrag(QQuickItem* item,bool active){
        if(!item)return;
        if(active && !dragOwner_ && !QGuiApplication::overrideCursor()){
            dragOwner_=item;
            QGuiApplication::setOverrideCursor(QCursor(Qt::SizeHorCursor));
            dragDestroyed_=connect(item,&QObject::destroyed,this,[this]{clearDrag();});
        }else if(!active && dragOwner_==item){
            clearDrag();
        }
    }
private:
    QPointer<QQuickWindow> window_;
    QPointer<QQuickItem> owner_;
    QPointer<QQuickItem> dragOwner_;
    QMetaObject::Connection dragDestroyed_;
    std::optional<QCursor> previous_;
    quint64 revision_=0;
    void clearDrag(){
        if(!dragDestroyed_)return;
        disconnect(dragDestroyed_);
        dragDestroyed_={};
        dragOwner_.clear();
        QGuiApplication::restoreOverrideCursor();
    }
    void clear(){
        if(window_&&previous_&&window_->cursor().shape()==Qt::SizeHorCursor)window_->setCursor(*previous_);
        owner_.clear();window_.clear();previous_.reset();
    }
    void update(QQuickWindow* window,QPointF position){
        if(QGuiApplication::overrideCursor())return;
        auto* item=numericAt(window,position);
        if(!item&&window==window_&&owner_&&owner_->isEnabled()&&owner_->isVisible()
           &&owner_->contains(owner_->mapFromScene(position)))item=owner_;
        if(!item){clear();return;}
        if(window_!=window){clear();window_=window;previous_=window->cursor();}
        owner_=item;
        window->setCursor(QCursor(Qt::SizeHorCursor));
#ifdef Q_OS_WIN
        if(QGuiApplication::platformName()=="windows"&&window->isActive()&&!QGuiApplication::overrideCursor()){
            static const auto cursor=LoadCursorW(nullptr,IDC_SIZEWE);if(cursor)SetCursor(cursor);
        }
#endif
    }
    bool eventFilter(QObject* object,QEvent* event) override {
        auto* window=qobject_cast<QQuickWindow*>(object);if(!window)return false;
        if(event->type()==QEvent::WindowDeactivate||event->type()==QEvent::Hide){
            if(dragOwner_&&dragOwner_->window()==window)setDrag(dragOwner_,false);
        }
        if(event->type()==QEvent::WindowDeactivate||event->type()==QEvent::Hide||event->type()==QEvent::Leave){
            if(window==window_){++revision_;clear();}return false;
        }
        QPointF position;
        switch(event->type()){
        case QEvent::MouseMove:case QEvent::MouseButtonPress:case QEvent::MouseButtonRelease:
            position=static_cast<QMouseEvent*>(event)->position();break;
        case QEvent::TabletMove:case QEvent::TabletPress:case QEvent::TabletRelease:
            position=static_cast<QTabletEvent*>(event)->position();break;
        default:return false;
        }
        if(QGuiApplication::overrideCursor()&&!dragOwner_)return false;
        update(window,position);
        // Qt Quick can replace the native pen cursor during pointer delivery.
        // Reapply after delivery, using the latest pointer position only.
        const auto revision=++revision_;QPointer<QQuickWindow> guarded=window;
        QTimer::singleShot(0,this,[this,guarded,position,revision]{if(guarded&&revision==revision_)update(guarded,position);});
        return false;
    }
    bool nativeEventFilter(const QByteArray&,void* message,qintptr* result) override {
#ifdef Q_OS_WIN
        if(!window_||!window_->isActive()||QGuiApplication::platformName()!="windows"||QGuiApplication::overrideCursor())return false;
        const auto* event=static_cast<MSG*>(message);
        if(event->message!=WM_SETCURSOR||event->hwnd!=reinterpret_cast<HWND>(window_->winId())||LOWORD(event->lParam)!=HTCLIENT)return false;
        update(window_,window_->mapFromGlobal(QCursor::pos()));
        if(owner_){*result=TRUE;return true;}
#else
        Q_UNUSED(message);Q_UNUSED(result);
#endif
        return false;
    }
};
QPointer<NumericFieldCursor> instance;
}
void installNumericFieldCursor(){
    if(!instance&&qGuiApp)instance=new NumericFieldCursor(qGuiApp);
}
void setNumericFieldDragCursor(QObject* field,bool active){
    if(instance)instance->setDrag(qobject_cast<QQuickItem*>(field),active);
}
}
