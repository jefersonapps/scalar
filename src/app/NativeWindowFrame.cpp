#include "NativeWindowFrame.h"
#include <QGuiApplication>
#include <QPalette>
#include <QPlatformSurfaceEvent>
#include <QRegion>
#include <QTimer>
#include <QQuickWindow>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <qpa/qplatformwindow_p.h>
#endif
namespace scalar {
NativeWindowFrame::NativeWindowFrame(QObject* parent):QObject(parent){
    // Use the platform palette until QML supplies the application's theme.
    // Never assume that an exposed native surface belongs to the dark theme.
    const auto palette=QGuiApplication::palette();
    backgroundColor_=palette.color(QPalette::Window);
    surfaceColor_=palette.color(QPalette::Base);
    borderColor_=palette.color(QPalette::Mid);
    qGuiApp->installNativeEventFilter(this);
}
NativeWindowFrame::~NativeWindowFrame(){if(qGuiApp)qGuiApp->removeNativeEventFilter(this);}
bool NativeWindowFrame::integrated() const {
#ifdef Q_OS_WIN
    return window_ && QGuiApplication::platformName()=="windows";
#else
    return clientDecorated();
#endif
}
bool NativeWindowFrame::clientDecorated() const {
#ifdef Q_OS_LINUX
    return !window_.isNull();
#else
    return false;
#endif
}
int NativeWindowFrame::cornerRadius() const {
#ifdef Q_OS_LINUX
    // X11 clips the visible window to its mask. Wayland only masks input.
    const auto platform=QGuiApplication::platformName();
    return platform=="xcb" || platform=="offscreen" ? 8 : 0;
#else
    return 0;
#endif
}
void NativeWindowFrame::setWindow(QWindow* window){
    if(window_==window)return;
    if(window_){window_->removeEventFilter(this);disconnect(window_,nullptr,this,nullptr);}
    window_=window;
    if(window_){
        window_->installEventFilter(this);
        connect(window_,&QWindow::windowStateChanged,this,[this]{scheduleRefresh();});
        connect(window_,&QWindow::screenChanged,this,[this]{scheduleRefresh();});
    }
    emit changed();scheduleRefresh();
}
void NativeWindowFrame::setTitleBar(QQuickItem* item){titleBar_=item;emit changed();scheduleRefresh();}
void NativeWindowFrame::setBackgroundColor(const QColor& color){if(color.isValid()&&backgroundColor_!=color){backgroundColor_=color;updateNativeColors();emit appearanceChanged();}}
void NativeWindowFrame::setSurfaceColor(const QColor& color){if(color.isValid()&&surfaceColor_!=color){surfaceColor_=color;updateNativeColors();emit appearanceChanged();}}
void NativeWindowFrame::setBorderColor(const QColor& color){if(color.isValid()&&borderColor_!=color){borderColor_=color;updateNativeColors();emit appearanceChanged();}}
void NativeWindowFrame::updateNativeColors(){
#ifdef Q_OS_WIN
    if(!integrated()||!window_->handle())return;
    const auto hwnd=reinterpret_cast<HWND>(window_->winId());
    const COLORREF border=RGB(borderColor_.red(),borderColor_.green(),borderColor_.blue());
    const COLORREF caption=RGB(surfaceColor_.red(),surfaceColor_.green(),surfaceColor_.blue());
    DwmSetWindowAttribute(hwnd,DWMWA_BORDER_COLOR,&border,sizeof(border));
    DwmSetWindowAttribute(hwnd,DWMWA_CAPTION_COLOR,&caption,sizeof(caption));
    // A theme change must also invalidate exposed GDI/frame pixels. Updating
    // only the scene graph can leave the previous theme visible during resize.
    RedrawWindow(hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_FRAME|RDW_NOCHILDREN);
    if(auto* quick=qobject_cast<QQuickWindow*>(window_.data()))quick->update();
#endif
}
void NativeWindowFrame::minimize(){if(window_)window_->showMinimized();}
void NativeWindowFrame::toggleMaximize(){if(window_){if(window_->windowState()==Qt::WindowMaximized)window_->showNormal();else window_->showMaximized();}}
void NativeWindowFrame::close(){if(window_)window_->close();}
void NativeWindowFrame::prepareFullScreen(){
#ifdef Q_OS_WIN
    if(integrated()&&window_->handle())if(auto* native=window_->nativeInterface<QNativeInterface::Private::QWindowsWindow>())native->setCustomMargins({});
#endif
}
void NativeWindowFrame::useThemedMenu(QObject* menu){
    // Keep themed menus inside the window instead of mixing Win32's popup
    // colors with the application's theme. Compatible with Qt before 6.8.
    if(menu&&menu->metaObject()->indexOfProperty("popupType")>=0)menu->setProperty("popupType",0);
}
void NativeWindowFrame::scheduleRefresh(){
    if(refreshPending_)return;refreshPending_=true;
    QTimer::singleShot(0,this,[this]{refreshPending_=false;refresh();});
}
void NativeWindowFrame::refresh(){
#ifdef Q_OS_WIN
    if(!integrated()||!window_->handle()||window_->windowState()==Qt::WindowMinimized)return;
    const auto hwnd=reinterpret_cast<HWND>(window_->winId());
    const auto dpi=GetDpiForWindow(hwnd);const auto scale=dpi/96.;
    const auto border=GetSystemMetricsForDpi(SM_CYSIZEFRAME,dpi)+GetSystemMetricsForDpi(SM_CXPADDEDBORDER,dpi);
    const int height=qRound((GetSystemMetricsForDpi(SM_CYCAPTION,dpi)+border)/scale);
    RECT buttons{};const auto found=SUCCEEDED(DwmGetWindowAttribute(hwnd,DWMWA_CAPTION_BUTTON_BOUNDS,&buttons,sizeof(buttons)));
    const int width=found&&buttons.right>buttons.left?qRound((buttons.right-buttons.left)/scale):138;
    if(captionHeight_!=height||captionButtonsWidth_!=width){captionHeight_=height;captionButtonsWidth_=width;emit changed();}
    const bool fullscreen=window_->windowState()==Qt::WindowFullScreen;
    const bool maximized=window_->windowState()==Qt::WindowMaximized;
    // Let Qt's Windows platform plugin own the frame calculation. Intercepting
    // NCCALCSIZE directly leaves Qt's cached frame margins/swapchain dimensions
    // out of sync with GetClientRect, producing an unpainted strip on resize.
    if(auto* native=window_->nativeInterface<QNativeInterface::Private::QWindowsWindow>()){
        const auto caption=GetSystemMetricsForDpi(SM_CYCAPTION,dpi);
        native->setCustomMargins(QMargins(0,fullscreen?0:-caption-(maximized?0:border),0,0));
    }
    if(fullscreen||maximized){
        MONITORINFO monitor{sizeof(MONITORINFO)};
        if(GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor)){
            auto target=fullscreen?monitor.rcMonitor:monitor.rcWork;
            if(maximized){const auto horizontal=GetSystemMetricsForDpi(SM_CXSIZEFRAME,dpi)+GetSystemMetricsForDpi(SM_CXPADDEDBORDER,dpi);InflateRect(&target,horizontal,border);}
            RECT current{};GetWindowRect(hwnd,&current);
            if(!EqualRect(&target,&current))SetWindowPos(hwnd,nullptr,target.left,target.top,target.right-target.left,target.bottom-target.top,SWP_NOZORDER|SWP_NOACTIVATE);
        }
    }
    const MARGINS margins{0,0,fullscreen?0:qRound(captionHeight_*scale),0};
    DwmExtendFrameIntoClientArea(hwnd,&margins);
    updateNativeColors();
    // Keep QWindow's title for taskbar previews and Alt+Tab. The integrated
    // client caption already controls which content is visible in the title bar.
#elif defined(Q_OS_LINUX)
    const int radius=cornerRadius();
    if(!window_ || radius==0)return;

    QRegion mask;
    if(window_->windowState()==Qt::WindowNoState){
        const int width=window_->width(),height=window_->height();
        const int diameter=2*radius;
        if(width>=diameter && height>=diameter){
            mask=QRegion(radius,0,width-diameter,height)
                | QRegion(0,radius,width,height-diameter);
            const QRegion corner(0,0,diameter,diameter,QRegion::Ellipse);
            mask|=corner;
            mask|=corner.translated(width-diameter,0);
            mask|=corner.translated(0,height-diameter);
            mask|=corner.translated(width-diameter,height-diameter);
        }
    }
    window_->setMask(mask);
#endif
}
bool NativeWindowFrame::eventFilter(QObject* object,QEvent* event){
    if(object==window_ && event->type()==QEvent::Resize){
        if(auto* quick=qobject_cast<QQuickWindow*>(window_.data()))quick->update();
#ifdef Q_OS_LINUX
        scheduleRefresh();
#endif
    }
    if(object==window_ && (event->type()==QEvent::WinIdChange || event->type()==QEvent::Show || (event->type()==QEvent::PlatformSurface && static_cast<QPlatformSurfaceEvent*>(event)->surfaceEventType()==QPlatformSurfaceEvent::SurfaceCreated)))scheduleRefresh();
    return QObject::eventFilter(object,event);
}
bool NativeWindowFrame::nativeEventFilter(const QByteArray&,void* message,qintptr* result){
#ifdef Q_OS_WIN
    if(!integrated()||!window_->handle())return false;
    const auto* msg=static_cast<MSG*>(message);const auto hwnd=reinterpret_cast<HWND>(window_->winId());
    if(msg->hwnd!=hwnd)return false;
    if(msg->message==WM_ERASEBKGND && msg->wParam){
        // Paint only the DC's exposed region while the GPU prepares its resized
        // swapchain. Do not let the default white Win32 brush flash at the edges.
        const auto dc=reinterpret_cast<HDC>(msg->wParam);
        const int saved=SaveDC(dc);const auto oldColor=GetDCBrushColor(dc);
        const auto brush=static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
        RECT client{};GetClientRect(hwnd,&client);
        SetDCBrushColor(dc,RGB(backgroundColor_.red(),backgroundColor_.green(),backgroundColor_.blue()));FillRect(dc,&client,brush);
        const auto scale=GetDpiForWindow(hwnd)/96.;
        const auto top=titleBar_&&titleBar_->isVisible()?qRound(titleBar_->height()*scale):0;
        SetDCBrushColor(dc,RGB(surfaceColor_.red(),surfaceColor_.green(),surfaceColor_.blue()));
        if(sidebarWidth_>0){RECT sidebar{0,top,qMin(client.right,LONG(qRound(sidebarWidth_*scale))),client.bottom};FillRect(dc,&sidebar,brush);}
        if(top>0){RECT caption{0,0,client.right,LONG(top)};FillRect(dc,&caption,brush);}
        if(saved)RestoreDC(dc,saved);else SetDCBrushColor(dc,oldColor);
        *result=1;return true;
    }
    if(msg->message==WM_EXITSIZEMOVE)if(auto* quick=qobject_cast<QQuickWindow*>(window_.data()))quick->update();
    if(msg->message==WM_DPICHANGED)scheduleRefresh();
    if(window_->windowState()==Qt::WindowFullScreen)return false;
    if(msg->message==WM_NCMOUSEMOVE||msg->message==WM_NCMOUSELEAVE){
        const int hovered=msg->message==WM_NCMOUSELEAVE?0:msg->wParam==HTMINBUTTON?1:msg->wParam==HTMAXBUTTON?2:msg->wParam==HTCLOSE?3:0;
        if(hoveredButton_!=hovered){hoveredButton_=hovered;emit hoverChanged();}
        if(msg->message==WM_NCMOUSEMOVE){TRACKMOUSEEVENT tracking{sizeof(TRACKMOUSEEVENT),TME_NONCLIENT|TME_LEAVE,hwnd,0};TrackMouseEvent(&tracking);}
    }
    if(msg->message==WM_NCHITTEST && titleBar_ && titleBar_->isVisible()){
        POINT point{GET_X_LPARAM(msg->lParam),GET_Y_LPARAM(msg->lParam)};
        RECT rect{};GetWindowRect(hwnd,&rect);
        const auto dpi=GetDpiForWindow(hwnd);const auto scale=dpi/96.;
        const auto border=GetSystemMetricsForDpi(SM_CYSIZEFRAME,dpi)+GetSystemMetricsForDpi(SM_CXPADDEDBORDER,dpi);
        if(!IsZoomed(hwnd) && point.y<rect.top+border){
            *result=point.x<rect.left+border?HTTOPLEFT:point.x>=rect.right-border?HTTOPRIGHT:HTTOP;return true;
        }
        ScreenToClient(hwnd,&point);
        const QPointF scene(point.x/scale,point.y/scale);
        if(titleBar_->contains(titleBar_->mapFromScene(scene))){
            const auto local=titleBar_->mapFromScene(scene);
            if(local.x()<titleBar_->property("leftPadding").toReal()){*result=HTSYSMENU;return true;}
            if(local.x()>=titleBar_->width()-captionButtonsWidth_){
                const int button=qBound(0,int((local.x()-titleBar_->width()+captionButtonsWidth_)/(captionButtonsWidth_/3.)),2);
                *result=button==0?HTMINBUTTON:button==1?HTMAXBUTTON:HTCLOSE;return true;
            }
            auto* content=qvariant_cast<QQuickItem*>(titleBar_->property("contentItem"));
            const auto overMenu=[&](auto&& self,QQuickItem* item)->bool {
                if(!item->isVisible()||!item->isEnabled())return false;
                if(item->inherits("QQuickMenuBarItem")&&item->contains(item->mapFromScene(scene)))return true;
                for(auto* child:item->childItems())if(self(self,child))return true;
                return false;
            };
            if(content&&overMenu(overMenu,content)){*result=HTCLIENT;return true;}
            *result=HTCAPTION;return true;
        }
    }
    LRESULT nativeResult=0;
    if(DwmDefWindowProc(hwnd,msg->message,msg->wParam,msg->lParam,&nativeResult)){*result=nativeResult;return true;}
#else
    Q_UNUSED(message);Q_UNUSED(result);
#endif
    return false;
}
}
