#include <QCoreApplication>
#include "SystemBrowser.h"
#include "BrowserContent.h"
#include <QDesktopServices>
#include <QDir>
#include <QPointer>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTimer>
#include <QGuiApplication>
#include <cmath>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <objbase.h>
#include <wrl.h>
#include <WebView2.h>
using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;
#endif

namespace scalar {
struct SystemBrowser::Native {
#ifdef Q_OS_WIN
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> view;
    bool ole=false,starting=false;
    QRect bounds;
    bool visible=false;
    UINT64 navigationId=0;
    quint64 generation=0;
    QUrl navigationUrl,retryUrl,commandTarget;
    QString method;
    bool retryUsed=false,retrying=false,stopped=false;
    void beginNavigation(const QUrl& target={}){++generation;navigationId=0;commandTarget=target;method.clear();retryUsed=false;retrying=false;stopped=false;}
    static bool sameTarget(QUrl first,QUrl second){
        if(first.path().isEmpty())first.setPath("/");if(second.path().isEmpty())second.setPath("/");
        return first.adjusted(QUrl::RemoveFragment|QUrl::NormalizePathSegments)==second.adjusted(QUrl::RemoveFragment|QUrl::NormalizePathSegments);
    }
    ~Native(){if(controller)controller->Close();view.Reset();controller.Reset();if(ole)OleUninitialize();}
#endif
    QPointer<QQuickWindow> window;
};
SystemBrowser::SystemBrowser(QQuickItem* parent):QQuickItem(parent),native_(std::make_unique<Native>()){
    const auto attachWindow=[this](QQuickWindow* next){
        if(native_->window==next)return;
        if(native_->window){native_->window->removeEventFilter(this);disconnect(native_->window,nullptr,this,nullptr);}
#ifdef Q_OS_WIN
        if(native_->controller)native_->controller->Close();
        native_->view.Reset();native_->controller.Reset();native_->starting=false;native_->bounds={};native_->visible=false;native_->beginNavigation();
#endif
        native_->window=next;ready_=false;
        if(next){
            next->installEventFilter(this);
            connect(next,&QWindow::widthChanged,this,&SystemBrowser::syncGeometry);
            connect(next,&QWindow::heightChanged,this,&SystemBrowser::syncGeometry);
            connect(next,&QWindow::visibleChanged,this,&SystemBrowser::syncGeometry);
            connect(next,&QWindow::screenChanged,this,&SystemBrowser::syncGeometry);
            connect(next,&QQuickWindow::afterAnimating,this,&SystemBrowser::syncGeometry);
#ifdef Q_OS_WIN
            const auto moved=[this]{if(native_->controller)native_->controller->NotifyParentWindowPositionChanged();};
            connect(next,&QWindow::xChanged,this,moved);
            connect(next,&QWindow::yChanged,this,moved);
#endif
            // Native child views must release focus when the board/address bar
            // becomes active again. Their keyboard input never enters Qt shortcuts.
            connect(next,&QQuickWindow::activeFocusItemChanged,this,[this]{
#ifdef Q_OS_WIN
                // Losing Qt window focus to the native child can clear the
                // active item. Only an explicit focus change to another Qt item
                // should take keyboard focus back from WebView2.
                auto* item=native_->window?native_->window->activeFocusItem():nullptr;
                if(focused_&&item&&item!=this){SetFocus(reinterpret_cast<HWND>(native_->window->winId()));focused_=false;emit changed();}
#endif
            });
        }
        QTimer::singleShot(0,this,&SystemBrowser::initialize);
    };
    connect(this,&QQuickItem::windowChanged,this,attachWindow);
    if(window())attachWindow(window());
    connect(this,&QQuickItem::visibleChanged,this,&SystemBrowser::syncGeometry);
    connect(this,&QQuickItem::enabledChanged,this,&SystemBrowser::syncGeometry);
}
SystemBrowser::~SystemBrowser(){
    if(previewMouseGrabbed_&&window())window()->setMouseGrabEnabled(false);
    for(auto* child:children())disconnect(child,nullptr,this,nullptr);
    // QQuickItem can emit windowChanged while its base destructor detaches it.
    // Disconnect before Native is destroyed, so that slot cannot access freed state.
    disconnect(this,nullptr,this,nullptr);
    if(native_->window){native_->window->removeEventFilter(this);disconnect(native_->window,nullptr,this,nullptr);}
}
bool SystemBrowser::eventFilter(QObject* object,QEvent* event){
#ifdef Q_OS_WIN
    if(object==native_->window&&focused_&&(event->type()==QEvent::MouseButtonPress||event->type()==QEvent::TabletPress||event->type()==QEvent::TouchBegin)){
        SetFocus(reinterpret_cast<HWND>(native_->window->winId()));focused_=false;emit changed();
    }
#endif
    return QQuickItem::eventFilter(object,event);
}
void SystemBrowser::fail(const QString& message){error_=message;loading_=false;emit changed();}
QUrl SystemBrowser::addressUrl(const QString& address){
    const auto text=address.trimmed();if(text.isEmpty())return {};
    // Text without a host is a search. Do not let typed javascript/file URLs
    // execute in a page or expose local files to it.
    if(!text.contains(' ')&&(text.contains('.')||text.startsWith("localhost")||text.contains("://"))){
        const auto url=QUrl::fromUserInput(text);
        if(url.isValid()&&(url.scheme()=="https"||url.scheme()=="http"))return url;
    }
    return QUrl("https://www.google.com/search?q="+QString::fromLatin1(QUrl::toPercentEncoding(text)));
}
void SystemBrowser::navigate(const QString& address){
    const auto target=addressUrl(address);if(target.isEmpty())return;
    url_=target;error_.clear();
#ifdef Q_OS_WIN
    if(native_->view&&ready_){native_->beginNavigation(target);loading_=true;const auto value=url_.toString(QUrl::FullyEncoded).toStdWString();if(FAILED(native_->view->Navigate(value.c_str())))fail(QCoreApplication::translate("Scalar", "Não foi possível abrir esse endereço."));}
    else initialize();
#else
    initialize();
#endif
    emit changed();
}
void SystemBrowser::initialize(){
    if(!window()||!isVisible())return;
#ifdef Q_OS_WIN
    if(native_->controller||native_->starting)return;
    if(QGuiApplication::platformName()!=QStringLiteral("windows")){fail(QCoreApplication::translate("Scalar", "A visualização web requer uma sessão gráfica do Windows."));return;}
    if(!native_->ole){const auto hr=OleInitialize(nullptr);if(FAILED(hr)){fail(QCoreApplication::translate("Scalar", "Não foi possível iniciar o navegador do sistema."));return;}native_->ole=true;}
    native_->starting=true;loading_=true;emit changed();
    const auto directory=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/web-profile";
    QDir().mkpath(directory);const auto profile=QDir::toNativeSeparators(directory).toStdWString();
    QPointer<SystemBrowser> guard(this);const auto host=reinterpret_cast<HWND>(window()->winId());
    const auto result=CreateCoreWebView2EnvironmentWithOptions(nullptr,profile.c_str(),nullptr,
        Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([guard,host](HRESULT result,ICoreWebView2Environment* environment)->HRESULT{
            if(!guard||!guard->window()||reinterpret_cast<HWND>(guard->window()->winId())!=host)return S_OK;
            if(FAILED(result)||!environment){guard->native_->starting=false;guard->fail(QCoreApplication::translate("Scalar", "O Microsoft Edge WebView2 Runtime não está disponível. Use o navegador externo ou instale o runtime da Microsoft."));return S_OK;}
            const auto status=environment->CreateCoreWebView2Controller(host,
                Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>([guard,host](HRESULT status,ICoreWebView2Controller* controller)->HRESULT{
                    if(!guard||!guard->window()||reinterpret_cast<HWND>(guard->window()->winId())!=host){if(controller)controller->Close();return S_OK;}
                    auto& browser=*guard;browser.native_->starting=false;
                    if(FAILED(status)||!controller){browser.fail(QCoreApplication::translate("Scalar", "Não foi possível criar o painel do navegador."));return S_OK;}
                    browser.native_->controller=controller;controller->get_CoreWebView2(&browser.native_->view);
                    controller->put_IsVisible(FALSE);browser.native_->visible=false;
                    auto* view=browser.native_->view.Get();if(!view){browser.fail(QCoreApplication::translate("Scalar", "O navegador do sistema não respondeu."));return S_OK;}
                    EventRegistrationToken token{};
                    view->add_SourceChanged(Callback<ICoreWebView2SourceChangedEventHandler>([guard](ICoreWebView2*,ICoreWebView2SourceChangedEventArgs*)->HRESULT{if(guard)guard->updateState();return S_OK;}).Get(),&token);
                    view->add_HistoryChanged(Callback<ICoreWebView2HistoryChangedEventHandler>([guard](ICoreWebView2*,IUnknown*)->HRESULT{if(guard)guard->updateState();return S_OK;}).Get(),&token);
                    view->add_DocumentTitleChanged(Callback<ICoreWebView2DocumentTitleChangedEventHandler>([guard](ICoreWebView2*,IUnknown*)->HRESULT{if(guard)guard->updateState();return S_OK;}).Get(),&token);
                    view->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>([guard](ICoreWebView2*,ICoreWebView2NavigationStartingEventArgs* args)->HRESULT{
                        if(!guard)return S_OK;
                        auto& native=*guard->native_;UINT64 id=0;args->get_NavigationId(&id);
                        LPWSTR uri=nullptr;args->get_Uri(&uri);const QUrl target(QString::fromWCharArray(uri));CoTaskMemFree(uri);
                        if(!native.commandTarget.isEmpty()&&!Native::sameTarget(target,native.commandTarget)){args->put_Cancel(TRUE);return S_OK;}
                        native.commandTarget={};
                        if(id!=native.navigationId){
                            ++native.generation;
                            if(!native.retrying||target!=native.retryUrl)native.retryUsed=false;
                            native.retrying=false;native.navigationId=id;
                        }
                        native.navigationUrl=target;native.method.clear();native.stopped=false;
                        guard->loading_=true;guard->error_.clear();emit guard->changed();return S_OK;
                    }).Get(),&token);
                    // Only confirmed GET documents may be retried. Never replay
                    // a POST submission from the host application.
                    view->AddWebResourceRequestedFilter(L"*",COREWEBVIEW2_WEB_RESOURCE_CONTEXT_DOCUMENT);
                    view->add_WebResourceRequested(Callback<ICoreWebView2WebResourceRequestedEventHandler>([guard](ICoreWebView2*,ICoreWebView2WebResourceRequestedEventArgs* args)->HRESULT{
                        if(!guard)return S_OK;ComPtr<ICoreWebView2WebResourceRequest> request;args->get_Request(&request);if(!request)return S_OK;
                        LPWSTR uri=nullptr,method=nullptr;request->get_Uri(&uri);request->get_Method(&method);
                        if(guard->native_->method.isEmpty()&&QUrl(QString::fromWCharArray(uri)).adjusted(QUrl::RemoveFragment)==guard->native_->navigationUrl.adjusted(QUrl::RemoveFragment))guard->native_->method=QString::fromWCharArray(method);
                        CoTaskMemFree(uri);CoTaskMemFree(method);return S_OK;
                    }).Get(),&token);
                    view->add_NavigationCompleted(Callback<ICoreWebView2NavigationCompletedEventHandler>([guard](ICoreWebView2*,ICoreWebView2NavigationCompletedEventArgs* args)->HRESULT{
                        if(!guard)return S_OK;auto& native=*guard->native_;UINT64 id=0;args->get_NavigationId(&id);
                        if(id!=native.navigationId||native.stopped)return S_OK;
                        BOOL success=FALSE;args->get_IsSuccess(&success);
                        COREWEBVIEW2_WEB_ERROR_STATUS error=COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;args->get_WebErrorStatus(&error);
                        int httpStatus=0;ComPtr<ICoreWebView2NavigationCompletedEventArgs2> response;
                        if(SUCCEEDED(args->QueryInterface(IID_PPV_ARGS(&response))))response->get_HttpStatusCode(&httpStatus);
                        const bool transient=error==COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN||error==COREWEBVIEW2_WEB_ERROR_STATUS_TIMEOUT||error==COREWEBVIEW2_WEB_ERROR_STATUS_CONNECTION_ABORTED
                            ||error==COREWEBVIEW2_WEB_ERROR_STATUS_CONNECTION_RESET||error==COREWEBVIEW2_WEB_ERROR_STATUS_DISCONNECTED
                            ||error==COREWEBVIEW2_WEB_ERROR_STATUS_SERVER_UNREACHABLE||error==COREWEBVIEW2_WEB_ERROR_STATUS_CANNOT_CONNECT
                            ||error==COREWEBVIEW2_WEB_ERROR_STATUS_HOST_NAME_NOT_RESOLVED;
                        // An HTTP error/challenge still has web content. Hiding
                        // it prevents verification pages from completing.
                        if(success||(httpStatus>0&&(!transient||error==COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN||error==COREWEBVIEW2_WEB_ERROR_STATUS_CONNECTION_ABORTED))||error==COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED){
                            guard->loading_=false;guard->error_.clear();guard->updateState();return S_OK;
                        }
                        if(transient&&native.method=="GET"&&!native.retryUsed){
                            native.retryUsed=true;const auto generation=native.generation;
                            QTimer::singleShot(300,guard.data(),[guard,id,generation]{
                                if(!guard||!guard->native_->view)return;auto& native=*guard->native_;
                                if(native.navigationId!=id||native.generation!=generation||native.stopped)return;
                                native.retrying=true;native.retryUrl=native.navigationUrl;native.commandTarget=native.retryUrl;
                                // Explicit navigation guarantees a GET for the
                                // retry even when the previous document was a form.
                                const auto target=native.retryUrl.toString(QUrl::FullyEncoded).toStdWString();
                                if(FAILED(native.view->Navigate(target.c_str())))guard->fail(QCoreApplication::translate("Scalar", "Não foi possível recarregar o site. Verifique a conexão."));
                            });return S_OK;
                        }
                        guard->fail(QCoreApplication::translate("Scalar", "Não foi possível carregar o site. Verifique o endereço e a conexão."));return S_OK;
                    }).Get(),&token);
                    // Keep target=_blank links in the research pane.
                    view->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>([guard](ICoreWebView2*,ICoreWebView2NewWindowRequestedEventArgs* args)->HRESULT{
                        args->put_Handled(TRUE);if(!guard)return S_OK;
                        LPWSTR uri=nullptr;args->get_Uri(&uri);const QUrl target(QString::fromWCharArray(uri));CoTaskMemFree(uri);
                        if(target.scheme()!="http"&&target.scheme()!="https")return S_OK;
                        const auto generation=guard->native_->generation;
                        QTimer::singleShot(0,guard.data(),[guard,target,generation]{if(guard&&guard->native_->generation==generation)guard->navigate(target.toString());});return S_OK;
                    }).Get(),&token);
                    view->add_ProcessFailed(Callback<ICoreWebView2ProcessFailedEventHandler>([guard](ICoreWebView2*,ICoreWebView2ProcessFailedEventArgs* args)->HRESULT{
                        if(!guard)return S_OK;COREWEBVIEW2_PROCESS_FAILED_KIND kind;args->get_ProcessFailedKind(&kind);
                        QTimer::singleShot(0,guard.data(),[guard,kind]{if(!guard)return;
                            if(kind==COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED){
                                if(guard->native_->controller)guard->native_->controller->Close();guard->native_->view.Reset();guard->native_->controller.Reset();guard->native_->bounds={};guard->native_->visible=false;guard->native_->beginNavigation();guard->ready_=false;guard->focused_=false;
                            }
                            guard->fail(QCoreApplication::translate("Scalar", "O processo do navegador foi interrompido. Tente recarregar a página."));
                        });return S_OK;
                    }).Get(),&token);
                    controller->add_AcceleratorKeyPressed(Callback<ICoreWebView2AcceleratorKeyPressedEventHandler>([guard](ICoreWebView2Controller*,ICoreWebView2AcceleratorKeyPressedEventArgs* args)->HRESULT{
                        UINT key=0;COREWEBVIEW2_KEY_EVENT_KIND kind;args->get_VirtualKey(&key);args->get_KeyEventKind(&kind);
                        if(guard&&key=='L'&&(GetKeyState(VK_CONTROL)&0x8000)&&(kind==COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN||kind==COREWEBVIEW2_KEY_EVENT_KIND_SYSTEM_KEY_DOWN)){
                            args->put_Handled(TRUE);QTimer::singleShot(0,guard.data(),[guard]{if(guard)emit guard->focusAddressRequested();});
                        }return S_OK;
                    }).Get(),&token);
                    controller->add_GotFocus(Callback<ICoreWebView2FocusChangedEventHandler>([guard](ICoreWebView2Controller*,IUnknown*)->HRESULT{
                        if(guard&&!guard->resizing_&&!guard->suspended_){
                            // Keep the QML focus scope in sync with the native
                            // child, so the address field and board relinquish
                            // focus without immediately stealing it back.
                            guard->forceActiveFocus(Qt::MouseFocusReason);
                            guard->focused_=true;emit guard->changed();
                        }return S_OK;
                    }).Get(),&token);
                    controller->add_LostFocus(Callback<ICoreWebView2FocusChangedEventHandler>([guard](ICoreWebView2Controller*,IUnknown*)->HRESULT{if(guard){guard->focused_=false;emit guard->changed();}return S_OK;}).Get(),&token);
                    const auto script=QString::fromUtf8(browserContentFilter).toStdWString();
                    const auto registered=view->AddScriptToExecuteOnDocumentCreated(script.c_str(),
                        Callback<ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler>([guard,host,registeredView=browser.native_->view](HRESULT,LPCWSTR)->HRESULT{
                            if(!guard||!guard->window()||reinterpret_cast<HWND>(guard->window()->winId())!=host||guard->native_->view.Get()!=registeredView.Get())return S_OK;
                            guard->ready_=true;guard->syncGeometry();guard->navigate(guard->url_.toString());return S_OK;
                        }).Get());
                    if(FAILED(registered)){browser.ready_=true;browser.syncGeometry();browser.navigate(browser.url_.toString());}
                    return S_OK;
                }).Get());
            if(FAILED(status)){guard->native_->starting=false;guard->fail(QCoreApplication::translate("Scalar", "Não foi possível criar o navegador do sistema."));}
            return S_OK;
        }).Get());
    if(FAILED(result)){native_->starting=false;fail(QCoreApplication::translate("Scalar", "Microsoft Edge WebView2 indisponível. Abra o navegador externo ou instale o WebView2 Runtime."));}
#else
    fail(QCoreApplication::translate("Scalar", "Nesta plataforma, use o navegador padrão pelo botão Abrir externamente e arraste as imagens para o quadro."));
#endif
}
void SystemBrowser::syncGeometry(){
#ifdef Q_OS_WIN
    auto* host=window();
    if(native_->controller&&host){
        const bool available=isVisible()&&isEnabled()&&!suspended_&&host->isVisible();
        if(available&&resizing_&&!previewPresented_)return;
        if(!available||resizing_){
            if(native_->visible){native_->controller->put_IsVisible(FALSE);native_->visible=false;}
            return;
        }
        const auto topLeft=mapToScene(QPointF(0,0));const auto dpr=host->devicePixelRatio();
        const auto rect=QRectF(topLeft,QSizeF(width(),height()));
        const auto clipped=rect.intersected(QRectF(0,0,host->width(),host->height()));
        if(clipped.isEmpty()){if(native_->visible){native_->controller->put_IsVisible(FALSE);native_->visible=false;}return;}
        const RECT bounds{LONG(std::lround(clipped.left()*dpr)),LONG(std::lround(clipped.top()*dpr)),LONG(std::lround(clipped.right()*dpr)),LONG(std::lround(clipped.bottom()*dpr))};
        const QRect nextBounds(bounds.left,bounds.top,bounds.right-bounds.left,bounds.bottom-bounds.top);
        if(nextBounds!=native_->bounds){native_->controller->put_Bounds(bounds);native_->bounds=nextBounds;}
        if(!native_->visible){native_->controller->put_IsVisible(TRUE);native_->visible=true;}
    }else if(isVisible()&&error_.isEmpty())QTimer::singleShot(0,this,&SystemBrowser::initialize);
#endif
}
void SystemBrowser::geometryChange(const QRectF& next,const QRectF& previous){QQuickItem::geometryChange(next,previous);syncGeometry();}
void SystemBrowser::itemChange(ItemChange change,const ItemChangeData& data){QQuickItem::itemChange(change,data);if(change==ItemVisibleHasChanged||change==ItemEnabledHasChanged||change==ItemDevicePixelRatioHasChanged)syncGeometry();}
void SystemBrowser::setSuspended(bool value){if(value==suspended_)return;suspended_=value;syncGeometry();emit suspendedChanged();}
SystemBrowser::ResizeCapture SystemBrowser::prepareResizeCapture() const {
#ifdef Q_OS_WIN
    if(!native_->visible||native_->bounds.isEmpty()||!window())return {};
    POINT origin{};if(!ClientToScreen(reinterpret_cast<HWND>(window()->winId()),&origin))return {};
    const auto bounds=native_->bounds.translated(origin.x,origin.y);
    // The worker owns its GDI resources and never accesses Qt items or WebView2.
    return [bounds]() -> QImage {
        const auto size=bounds.size().scaled(ResizePreviewExtent,ResizePreviewExtent,Qt::KeepAspectRatio).expandedTo({1,1});
        const auto screen=GetDC(nullptr);if(!screen)return {};
        const auto dc=CreateCompatibleDC(screen);if(!dc){ReleaseDC(nullptr,screen);return {};}
        BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth=size.width();info.bmiHeader.biHeight=-size.height();
        info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
        void* pixels=nullptr;
        const auto bitmap=CreateDIBSection(screen,&info,DIB_RGB_COLORS,&pixels,nullptr,0);
        QImage result;
        if(bitmap){
            if(const auto previous=SelectObject(dc,bitmap);previous&&previous!=HGDI_ERROR){
                SetStretchBltMode(dc,COLORONCOLOR);
                if(StretchBlt(dc,0,0,size.width(),size.height(),screen,bounds.x(),bounds.y(),bounds.width(),bounds.height(),SRCCOPY|CAPTUREBLT)){
                    GdiFlush();
                    result=QImage(static_cast<const uchar*>(pixels),size.width(),size.height(),size.width()*4,QImage::Format_RGB32).copy();
                }
                SelectObject(dc,previous);
            }
            DeleteObject(bitmap);
        }
        DeleteDC(dc);ReleaseDC(nullptr,screen);
        return result;
    };
#else
    return {};
#endif
}
void SystemBrowser::updateState(){
#ifdef Q_OS_WIN
    if(!native_->view||!ready_)return;
    LPWSTR source=nullptr,title=nullptr;BOOL back=FALSE,forward=FALSE;
    native_->view->get_Source(&source);native_->view->get_DocumentTitle(&title);
    if(source)url_=QUrl(QString::fromWCharArray(source));if(title)title_=QString::fromWCharArray(title);
    CoTaskMemFree(source);CoTaskMemFree(title);native_->view->get_CanGoBack(&back);native_->view->get_CanGoForward(&forward);back_=back;forward_=forward;
#endif
    emit changed();
}
void SystemBrowser::goBack(){
#ifdef Q_OS_WIN
    if(native_->view&&back_){native_->beginNavigation();loading_=true;error_.clear();if(FAILED(native_->view->GoBack()))fail(QCoreApplication::translate("Scalar", "Não foi possível voltar à página anterior."));emit changed();}
#endif
}
void SystemBrowser::goForward(){
#ifdef Q_OS_WIN
    if(native_->view&&forward_){native_->beginNavigation();loading_=true;error_.clear();if(FAILED(native_->view->GoForward()))fail(QCoreApplication::translate("Scalar", "Não foi possível avançar à próxima página."));emit changed();}
#endif
}
void SystemBrowser::reload(){
#ifdef Q_OS_WIN
    if(native_->view){native_->beginNavigation();loading_=true;error_.clear();if(FAILED(native_->view->Reload()))fail(QCoreApplication::translate("Scalar", "Não foi possível recarregar a página."));emit changed();}else {error_.clear();initialize();}
#endif
}
void SystemBrowser::stop(){
#ifdef Q_OS_WIN
    if(native_->view){native_->beginNavigation();native_->stopped=true;native_->view->Stop();loading_=false;emit changed();}
#endif
}
void SystemBrowser::openExternal(){QDesktopServices::openUrl(url_);}
}
