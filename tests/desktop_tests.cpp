#include <QSqlDatabase>
#include <QSqlQuery>
#include <QtTest>
#include "app/Branding.h"
#include "app/AppUpdates.h"
#include "app/NativeWindowFrame.h"
#include "persistence/Thumbnail.h"
#include "persistence/ZipArchive.h"
#include "rendering/EraseMask.h"
#include <QQuickImageProvider>
#include "browser/SystemBrowser.h"
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlComponent>
#include <QQmlExpression>
#include <QQuickTextDocument>
#include <QTextDocument>
#include <QTextBlock>
#include <QTextLayout>
#include <QFontDatabase>
#include <QSyntaxHighlighter>
#include <QQuickWindow>
#include <QScreen>
#include <QQuickStyle>
#include <QImage>
#include <QImageReader>
#include <QFutureWatcher>
#include <QTemporaryDir>
#include <QSignalSpy>
#include <QDir>
#include <QClipboard>
#include <QMimeData>
#include <QCoreApplication>
#include <QScopeGuard>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDragLeaveEvent>
#include <QDropEvent>
#include <QTabletEvent>
#include <QWheelEvent>
#include <QHoverEvent>
#include <QPointingDevice>
#include <QPdfWriter>
#ifdef SCALAR_HAVE_QT_PDF
#include <QPdfDocument>
#include <QPdfSelection>
#endif
#include <QPainter>
#include <QPainterPath>
#include <QPageSize>
#include <QSGTransformNode>
#include <QSGGeometryNode>
#include <QSGSimpleTextureNode>
#include <QSGTexture>
#include <QtConcurrent>
#include <QSemaphore>
#include <QThreadPool>
#include <QTcpServer>
#include <QTcpSocket>
#include <QBuffer>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <ole2.h>
#include <dwmapi.h>
#endif
#include <memory>
#include <functional>
#include <array>
#include <atomic>
#include <cmath>
#include <numbers>
#include "app/AppController.h"
#include "canvas/CanvasItem.h"
#include "clipboard/ImageImporter.h"
#include "clipboard/SelectionClipboard.h"
#include "tools/RegionFill.h"
#include "rendering/TextRenderer.h"
#include "rendering/PageRenderer.h"
#include "rendering/ShapeRasterCache.h"
#include "rendering/StrokeMesh.h"
#include "rendering/TextFormatting.h"
using namespace scalar;
class SaveWorkerBlock {
    QSemaphore entered_,release_;
    QFuture<void> worker_;
    int previousThreads_=QThreadPool::globalInstance()->maxThreadCount();
    bool released_=false;
public:
    SaveWorkerBlock(){
        QThreadPool::globalInstance()->setMaxThreadCount(1);
        worker_=QtConcurrent::run([this]{entered_.release();release_.tryAcquire(1,10000);});entered_.acquire();
    }
    void unblock(){if(released_)return;released_=true;release_.release();worker_.waitForFinished();QThreadPool::globalInstance()->setMaxThreadCount(previousThreads_);}
    ~SaveWorkerBlock(){unblock();}
};
QQuickItem* findVisualItem(QQuickItem* parent,const QString& name){
    if(parent->objectName()==name)return parent;
    for(auto* child:parent->childItems())if(auto* found=findVisualItem(child,name))return found;
    return nullptr;
}
class InspectableCanvas : public CanvasItem {
public:
    using CanvasItem::CanvasItem;
    using CanvasItem::updatePaintNode;
    using CanvasItem::mousePressEvent;
    using CanvasItem::mouseMoveEvent;
    using CanvasItem::mouseReleaseEvent;
    using CanvasItem::mouseDoubleClickEvent;
    using CanvasItem::mouseUngrabEvent;
    using CanvasItem::hoverMoveEvent;
    using CanvasItem::hoverEnterEvent;
    using CanvasItem::keyPressEvent;
    using CanvasItem::keyReleaseEvent;
};
class ZoomInspectableCanvas : public CanvasItem {
public:
    using CanvasItem::CanvasItem;
    using CanvasItem::mousePressEvent;
    using CanvasItem::mouseMoveEvent;
    using CanvasItem::mouseReleaseEvent;
    double tileWidth=0;
    int renderedFrames=0;
    std::vector<std::pair<QSGTexture*,QRectF>> textures;
    qint64 maxSyncNs=0;
protected:
    QSGNode* updatePaintNode(QSGNode* old,UpdatePaintNodeData* data) override {
        QElapsedTimer timer;timer.start();auto* root=CanvasItem::updatePaintNode(old,data);maxSyncNs=std::max(maxSyncNs,timer.nsecsElapsed());++renderedFrames;
        auto* clip=root->firstChild()->nextSibling();
        textures.clear();for(auto* item=clip->firstChild();item;item=item->nextSibling())for(auto* child=item->firstChild();child;child=child->nextSibling())if(auto* tile=dynamic_cast<QSGSimpleTextureNode*>(child))textures.emplace_back(tile->texture(),tile->rect());
        auto* object=clip->lastChild();
        if(object&&object->firstChild())if(auto* texture=dynamic_cast<QSGSimpleTextureNode*>(object->firstChild()))tileWidth=texture->rect().width();
        return root;
    }
};
class MarkerInspectableCanvas : public CanvasItem {
public:
    using CanvasItem::CanvasItem;
    std::atomic<int> reusedTiles=0,tileCount=0;
    std::atomic<int> renderedFrames=0;
    std::atomic<qint64> maxSyncNs=0;
protected:
    QSGNode* updatePaintNode(QSGNode* old,UpdatePaintNodeData* data) override {
        QElapsedTimer timer;timer.start();
        auto* root=CanvasItem::updatePaintNode(old,data);
        std::map<std::pair<double,double>,QSGTexture*> textures;
        auto* live=root->firstChild()->nextSibling()->lastChild();
        if((drawing()||tool()=="eraser")&&live)for(auto* child=live->firstChild();child;child=child->nextSibling())if(auto* tile=dynamic_cast<QSGSimpleTextureNode*>(child))textures[{tile->rect().x(),tile->rect().y()}]=tile->texture();
        int reused=0;for(const auto& [key,texture]:textures)if(previous_.contains(key)&&previous_[key]==texture)++reused;
        reusedTiles=reused;tileCount=int(textures.size());previous_=std::move(textures);maxSyncNs=std::max(maxSyncNs.load(),timer.nsecsElapsed());++renderedFrames;return root;
    }
private:
    std::map<std::pair<double,double>,QSGTexture*> previous_;
};
class BrowserTestServer : public QTcpServer {
public:
    std::function<void(QTcpSocket*,const QByteArray&)> handle;
    BrowserTestServer(){
        connect(this,&QTcpServer::newConnection,this,[this]{while(hasPendingConnections()){
            auto* socket=nextPendingConnection();connect(socket,&QTcpSocket::disconnected,socket,&QObject::deleteLater);
            connect(socket,&QTcpSocket::readyRead,socket,[this,socket]{
                if(socket->property("handled").toBool())return;
                const auto request=socket->property("request").toByteArray()+socket->readAll();socket->setProperty("request",request);
                if(!request.contains("\r\n\r\n"))return;socket->setProperty("handled",true);if(handle)handle(socket,request);
            });
        }});
    }
    QString url(const QString& path) const {return QString("http://127.0.0.1:%1%2").arg(serverPort()).arg(path);}
    static void reply(QTcpSocket* socket,const QByteArray& body,const QByteArray& status="200 OK",const QByteArray& headers={}){
        socket->write("HTTP/1.1 "+status+"\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: "+QByteArray::number(body.size())+"\r\nConnection: close\r\n"+headers+"\r\n"+body);socket->disconnectFromHost();
    }
};
class DesktopTests : public QObject {
    Q_OBJECT
private slots:
    void legacyLanguage(){
        QTemporaryDir profile;
        {
            auto db=QSqlDatabase::addDatabase("QSQLITE","legacyLanguage");
            db.setDatabaseName(profile.filePath("library.sqlite"));
            QVERIFY(db.open());
            QVERIFY(QSqlQuery(db).exec("CREATE TABLE settings(key TEXT PRIMARY KEY,value TEXT)"));
        }
        QSqlDatabase::removeDatabase("legacyLanguage");
        AppController app(nullptr,profile.path());
        QCOMPARE(app.language(),"pt-BR");
        QCOMPARE(app.localeName(),"pt_BR");
    }
    void languagePreferences(){
        QCOMPARE(AppController::resolveLocale("system","pt-PT"),"pt_BR");
        QCOMPARE(AppController::resolveLocale("system","zh-CN"),"en_US");
        QCOMPARE(AppController::resolveLocale("system","en-GB"),"en_US");
        QCOMPARE(AppController::resolveLocale("pt-BR","zh-CN"),"pt_BR");
        QCOMPARE(AppController::resolveLocale("en","pt-BR"),"en_US");
        QTemporaryDir profile;
        {
            AppController app(nullptr,profile.path());
            QCOMPARE(app.language(),"system");
            app.setLanguage("en");
            QCOMPARE(QCoreApplication::translate("Scalar","Idioma"),"Language");
            app.setLanguage("invalid");
            QCOMPARE(app.language(),"en");
        }
        AppController reopened(nullptr,profile.path());
        QCOMPARE(reopened.language(),"en");
        reopened.setLanguage("pt-BR");
        QCOMPARE(QCoreApplication::translate("Scalar","Idioma"),"Idioma");
    }
    void autosaveWaitsForPenUp(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();controller.setRecognitionEnabled(false);QTRY_VERIFY(!controller.busy());
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();
        SaveWorkerBlock blocked;StrokeObject previous;previous.id=newId();previous.samples={{{10,10},1},{{20,20},1}};controller.addStroke(previous);
        const auto point=canvas.screenPoint({50,80});QMouseEvent press(QEvent::MouseButtonPress,point,point,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);canvas.mousePressEvent(&press);QVERIFY(canvas.drawing());
        QTest::qWait(1850);QVERIFY(controller.dirty());QVERIFY(!controller.busy());
        QMouseEvent release(QEvent::MouseButtonRelease,point,point,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);canvas.mouseReleaseEvent(&release);blocked.unblock();
        QTRY_VERIFY_WITH_TIMEOUT(!controller.dirty(),5000);QCOMPARE(controller.page()->strokes.size(),std::size_t(2));QVERIFY(controller.shutdown());
    }
    void browserResizePreviewIsSmallBlurredAndDiscarded(){
        class PreviewBrowser final:public SystemBrowser {
        public:
            using SystemBrowser::SystemBrowser;
            QImage sample;
            mutable int captures=0;
            std::shared_ptr<QSemaphore> captureGate;
            std::shared_ptr<std::atomic<int>> started=std::make_shared<std::atomic<int>>(0);
        protected:
            ResizeCapture prepareResizeCapture() const override {
                ++captures;
                return [image=sample,gate=captureGate,count=started]{
                    ++*count;
                    if(gate)gate->tryAcquire(1,5000);
                    return image;
                };
            }
        };
        PreviewBrowser browser;
        browser.sample=QImage(1280,640,QImage::Format_RGB32);browser.sample.fill(Qt::black);
        {QPainter painter(&browser.sample);painter.fillRect(640,0,640,640,Qt::white);}
        QVERIFY(browser.resizePreview().isEmpty());browser.setResizing(true);QCOMPARE(browser.captures,1);
        QTRY_VERIFY_WITH_TIMEOUT(!browser.resizePreview().isEmpty(),5000);
        const auto decode=[](const QUrl& url){const auto encoded=url.toEncoded();return QImage::fromData(QByteArray::fromBase64(QByteArray::fromPercentEncoding(encoded.mid(encoded.indexOf(',')+1))));};
        QCOMPARE(browser.resizePreview().scheme(),QString("data"));
        browser.presentResizePreview();QVERIFY(browser.resizePreviewPresented());
        const auto image=decode(browser.resizePreview());QVERIFY(!image.isNull());QCOMPARE(image.size(),QSize(160,80));
        const auto edge=image.pixelColor(80,40);QVERIFY(edge.red()>0 && edge.red()<255);QCOMPARE(edge.red(),edge.green());QCOMPARE(edge.green(),edge.blue());
        QCOMPARE(image.pixelColor(0,40),QColor(Qt::black));QCOMPARE(image.pixelColor(159,40),QColor(Qt::white));
        const auto cached=browser.resizePreview();
        for(int i=0;i<40;++i){browser.setWidth(320+i*12);browser.setHeight(500+i);browser.setResizing(true);}
        QCOMPARE(browser.captures,1);QCOMPARE(browser.resizePreview(),cached);
        browser.setResizing(false);QVERIFY(browser.resizePreview().isEmpty());QVERIFY(!browser.resizePreviewPresented());
        browser.setResizing(true);browser.setResizing(false);QVERIFY(browser.resizePreview().isEmpty());QVERIFY(!browser.resizePreviewPresented());
        QTRY_VERIFY(browser.findChildren<QFutureWatcherBase*>().isEmpty());QVERIFY(browser.resizePreview().isEmpty());
        browser.sample.fill(Qt::red);browser.setResizing(true);QCOMPARE(browser.captures,3);
        QTRY_VERIFY_WITH_TIMEOUT(!browser.resizePreview().isEmpty(),5000);QCOMPARE(decode(browser.resizePreview()).pixelColor(80,40),QColor(Qt::red));
        browser.setResizing(false);QVERIFY(browser.resizePreview().isEmpty());QVERIFY(!browser.resizePreviewPresented());

        const int alreadyStarted=browser.started->load();
        const auto gate=std::make_shared<QSemaphore>();
        browser.captureGate=gate;
        browser.setResizing(true);
        QTRY_COMPARE(browser.started->load(),alreadyStarted+1);
        browser.captureGate.reset();
        for(int i=0;i<8;++i){browser.setResizing(false);browser.setResizing(true);}
        browser.setResizing(false);
        browser.sample.fill(Qt::blue);
        browser.setResizing(true);
        QCOMPARE(browser.started->load(),alreadyStarted+1);
        QVERIFY(browser.resizePreview().isEmpty());
        gate->release();
        QTRY_VERIFY(!browser.resizePreview().isEmpty());
        QCOMPARE(browser.started->load(),alreadyStarted+2);
        QCOMPARE(decode(browser.resizePreview()).pixelColor(80,40),QColor(Qt::blue));
        browser.setResizing(false);
        QQuickWindow surface;surface.resize(320,240);surface.show();QVERIFY(QTest::qWaitForWindowExposed(&surface));
        PreviewBrowser attached(surface.contentItem());attached.sample=browser.sample;attached.setResizing(true);
        QTRY_VERIFY_WITH_TIMEOUT(!attached.resizePreview().isEmpty(),5000);QVERIFY(!attached.resizePreviewPresented());
        QSignalSpy frames(&surface,&QQuickWindow::frameSwapped);attached.presentResizePreview();
        QTRY_VERIFY_WITH_TIMEOUT(attached.resizePreviewPresented(),5000);QVERIFY(frames.count()>=2);
        attached.setResizing(false);QVERIFY(attached.resizePreview().isEmpty());
        attached.setResizing(true);QTRY_VERIFY_WITH_TIMEOUT(!attached.resizePreview().isEmpty(),5000);
        attached.presentResizePreview();attached.setResizing(false);QTest::qWait(60);
        QVERIFY(!attached.resizePreviewPresented());QVERIFY(attached.resizePreview().isEmpty());
        auto closing=std::make_unique<PreviewBrowser>();closing->sample=browser.sample;closing->setResizing(true);closing.reset();QCoreApplication::processEvents();
    }
    void browserPanelResizesAndDoesNotStealBoardShortcuts(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);
        engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(window);window->resize(1600,900);QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);const auto initialWidth=canvas->width();
        auto* toggle=findVisualItem(window->contentItem(),"openBrowserButton");QVERIFY(toggle);QVERIFY(QMetaObject::invokeMethod(toggle,"clicked"));
        auto* loader=findVisualItem(window->contentItem(),"browserPanelLoader");QVERIFY(loader);QTRY_VERIFY(loader->isVisible());
        auto* browser=window->findChild<SystemBrowser*>("systemBrowser");QVERIFY(browser);
        BrowserTestServer server;QVERIFY(server.listen(QHostAddress::LocalHost));
        server.handle=[](QTcpSocket* socket,const QByteArray&){BrowserTestServer::reply(socket,"<!doctype html><title>Resize test</title><p>Local browser content</p>");};
        browser->navigate(server.url("/resize"));
        auto* panel=loader->property("item").value<QQuickItem*>();QVERIFY(panel);
        const auto resizeSuspended=[&]{return panel->property("suspended").toBool() || panel->property("resizing").toBool();};
        QTRY_VERIFY(!resizeSuspended());
        QTRY_VERIFY(canvas->width()<initialWidth-300);QCOMPARE(qRound(canvas->width()+loader->width()+6),qRound(initialWidth));
        QTRY_COMPARE(qRound(loader->width()),qRound(std::clamp(initialWidth/3.,300.,std::max(300.,initialWidth-320.))));
        auto* divider=findVisualItem(window->contentItem(),"browserDivider");QVERIFY(divider);const auto previous=loader->width();
        const auto start=divider->mapToScene({3,divider->height()/2}).toPoint();
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start);
        QTRY_VERIFY(resizeSuspended());QVERIFY(browser->resizing());
        // A burst of moves must track the pointer before the next animation tick.
        const auto initialX=divider->x();
        for(int delta:{-150,80,-210,90,-35}){
            const auto point=start+QPoint(delta,0);
            QMouseEvent move(QEvent::MouseMove,point,point,window->mapToGlobal(point),
                             Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
            QCoreApplication::sendEvent(window,&move);
            QCOMPARE(divider->x(),initialX+delta);
        }
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,start-QPoint(70,0));
        QCOMPARE(divider->x(),initialX-70);
        QTRY_VERIFY(!resizeSuspended());if(browser->error().isEmpty())QTRY_VERIFY(!browser->suspended());
        QTRY_VERIFY(loader->width()>previous+40);QCOMPARE(qRound(canvas->width()+loader->width()+6),qRound(initialWidth));
        auto* handle=findVisualItem(window->contentItem(),"sidePanelResizeHandle");QVERIFY(handle);QVERIFY(handle->property("preventStealing").toBool());
        QPointingDevice pen("Browser resize stylus",983,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,1);
        const auto send=[&](QEvent::Type type,QPointF position,double pressure){
            QTabletEvent event(type,&pen,position,window->mapToGlobal(position.toPoint()),pressure,0,0,0,0,0,Qt::NoModifier,type==QEvent::TabletMove?Qt::NoButton:Qt::LeftButton,type==QEvent::TabletRelease?Qt::NoButton:Qt::LeftButton);
            event.setAccepted(false);QCoreApplication::sendEvent(window,&event);
            if(!event.isAccepted()){
                const auto mouseType=type==QEvent::TabletPress?QEvent::MouseButtonPress:type==QEvent::TabletRelease?QEvent::MouseButtonRelease:QEvent::MouseMove;
                QMouseEvent mouse(mouseType,position,position,window->mapToGlobal(position.toPoint()),event.button(),event.buttons(),event.modifiers(),Qt::MouseEventSynthesizedByQt);QCoreApplication::sendEvent(window,&mouse);
            }
            QCoreApplication::processEvents();
        };
        const auto pageUrl=browser->url();const auto inkCount=controller.page()->strokes.size();
        for(double pressure:{0.,.5}){
            const auto position=handle->mapToScene({2,handle->height()/2});const auto widthBefore=loader->width();
            send(QEvent::TabletPress,position,pressure);QTRY_VERIFY(resizeSuspended());QVERIFY(browser->resizing());
            for(int offset:{20,80,140,180,120,60,0,-40,-100,-60,0}){
                send(QEvent::TabletMove,position+QPointF(offset,0),.5);
                QVERIFY(resizeSuspended());QVERIFY(browser->resizing());QVERIFY(handle->property("pressed").toBool());QTRY_COMPARE(qRound(loader->width()),qRound(widthBefore-offset));
            }
            send(QEvent::TabletRelease,position,0);QTRY_VERIFY(!resizeSuspended());if(browser->error().isEmpty())QTRY_VERIFY(!browser->suspended());QCOMPARE(browser->url(),pageUrl);QCOMPARE(controller.page()->strokes.size(),inkCount);QVERIFY(!canvas->drawing());
        }
        const auto narrowStart=handle->mapToScene({2,handle->height()/2}).toPoint();
        const auto narrowEnd=narrowStart+QPoint(480-qRound(canvas->width()),0);
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,narrowStart);
        QTest::mouseMove(window,narrowEnd);
        auto* toolbar=findVisualItem(window->contentItem(),"floatingToolbar");
        auto* scroll=findVisualItem(toolbar,"floatingToolbarScroll");
        QVERIFY(scroll);QVERIFY(scroll->property("interactive").toBool());
        QVERIFY(!toolbar->property("shadowEnabled").toBool());
        QVERIFY(toolbar->property("plainAppearance").toBool());
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,narrowEnd);
        QVERIFY(toolbar->property("shadowEnabled").toBool());
        const auto offset=[&]{return scroll->property("contentX").toDouble();};
        const auto tool=canvas->tool();
        const auto point=scroll->mapToScene({scroll->width()/2,scroll->height()/2}).toPoint();
        const auto wheel=[&](int angle){
            QWheelEvent event(point,window->mapToGlobal(point),{},QPoint(0,angle),
                              Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
            QCoreApplication::sendEvent(window,&event);
        };
        wheel(-120);QVERIFY(offset()>0);
        wheel(120);QCOMPARE(offset(),0.);
        send(QEvent::TabletPress,point,.5);
        for(int distance:{16,40,80,120})send(QEvent::TabletMove,point-QPoint(distance,0),.5);
        send(QEvent::TabletRelease,point-QPoint(120,0),0);
        QVERIFY(offset()>60);
        QCOMPARE(canvas->tool(),tool);QCOMPARE(controller.page()->strokes.size(),inkCount);
        const auto cancelPoint=handle->mapToScene({2,handle->height()/2}).toPoint();
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,cancelPoint);QTRY_VERIFY(resizeSuspended());QVERIFY(browser->resizing());handle->ungrabMouse();QTRY_VERIFY(!resizeSuspended());if(browser->error().isEmpty())QTRY_VERIFY(!browser->suspended());
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,cancelPoint);
        auto* address=findVisualItem(window->contentItem(),"browserAddressField");QVERIFY(address);address->forceActiveFocus();canvas->setTool("select");
        QTest::keyClick(window,Qt::Key_P);QTest::keyClick(window,Qt::Key_E);QCOMPARE(canvas->tool(),QString("select"));
        auto* close=findVisualItem(window->contentItem(),"closeBrowserButton");QVERIFY(close);QVERIFY(QMetaObject::invokeMethod(close,"clicked"));QTRY_COMPARE(canvas->width(),initialWidth);
        QCOMPARE(offset(),0.);
        canvas->forceActiveFocus();window->requestActivate();QTRY_VERIFY(window->isActive());QTest::keyClick(window,Qt::Key_P);QTRY_COMPARE(canvas->tool(),QString("pen"));
        QVERIFY(QMetaObject::invokeMethod(toggle,"clicked"));QTRY_VERIFY(loader->isVisible());QCOMPARE(window->findChild<SystemBrowser*>("systemBrowser"),browser);
        QTest::qWait(50);QCOMPARE(warnings.size(),0);QVERIFY(controller.shutdown());
    }
    void browserOnlyHidesForOverlappingPanels(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);
        engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(window);window->resize(1600,1000);QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* toggle=findVisualItem(window->contentItem(),"openBrowserButton");QVERIFY(toggle);QVERIFY(QMetaObject::invokeMethod(toggle,"clicked"));
        auto* loader=findVisualItem(window->contentItem(),"browserPanelLoader");QVERIFY(loader);
        auto* browserPanel=loader->property("item").value<QQuickItem*>();QVERIFY(browserPanel);
        const auto suspended=[&]{return browserPanel->property("suspended").toBool();};
        QTRY_VERIFY(!suspended());
        for(const auto* name:{"fileMenuButton"}){
            auto* button=findVisualItem(window->contentItem(),name);QVERIFY(button);QVERIFY(QMetaObject::invokeMethod(button,"clicked"));
            auto* menu=window->findChild<QObject*>("fileOptions");QVERIFY(menu);QTRY_VERIFY(menu->property("opened").toBool());QTRY_VERIFY(suspended());
            QVERIFY(QMetaObject::invokeMethod(menu,"close"));QTRY_VERIFY(!menu->property("visible").toBool());QTRY_VERIFY(!suspended());
        }
        auto* pages=window->findChild<QObject*>("pagesPanel");QVERIFY(pages);QVERIFY(QMetaObject::invokeMethod(pages,"open"));
        QTRY_VERIFY(pages->property("opened").toBool());QVERIFY(pages->property("x").toDouble()+pages->property("width").toDouble()<loader->x());QVERIFY(!suspended());
        QVERIFY(QMetaObject::invokeMethod(pages,"close"));QTRY_VERIFY(!pages->property("visible").toBool());QTRY_VERIFY(!suspended());
        QCOMPARE(warnings.size(),0);QVERIFY(controller.shutdown());
    }
    void systemBrowserUsesInstalledRuntimeForLocalNavigation(){
        if(QGuiApplication::platformName()!="windows" && QGuiApplication::platformName()!="xcb")QSKIP("Native browser requires Windows or X11/XWayland.");
        int requests=0;
        QTcpServer server;QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server,&QTcpServer::newConnection,&server,[&]{while(server.hasPendingConnections()){
            auto* socket=server.nextPendingConnection();connect(socket,&QTcpSocket::disconnected,socket,&QObject::deleteLater);
            connect(socket,&QTcpSocket::readyRead,socket,[socket,&requests]{const auto request=socket->readAll();if(request.isEmpty()||socket->property("sent").toBool())return;socket->setProperty("sent",true);++requests;
                const auto title=request.startsWith("GET /second")?QByteArray("Second local page"):QByteArray("First local page");
                const auto html="<html><head><title>"+title+"</title></head><body>Scalar system browser test</body></html>";
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: "+QByteArray::number(html.size())+"\r\nConnection: close\r\n\r\n"+html);socket->disconnectFromHost();
            });
        }});
        QQuickWindow window;window.resize(900,600);auto* browser=new SystemBrowser(window.contentItem());browser->setX(450);browser->setY(80);browser->setWidth(440);browser->setHeight(500);
        const auto first=QString("http://127.0.0.1:%1/first").arg(server.serverPort());browser->navigate(first);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTRY_VERIFY_WITH_TIMEOUT(browser->ready()||!browser->error().isEmpty(),15000);QVERIFY2(browser->ready(),qPrintable(browser->error()));
        QTRY_COMPARE_WITH_TIMEOUT(browser->title(),QString("First local page"),10000);QTRY_VERIFY(!browser->loading());QVERIFY(browser->error().isEmpty());
        browser->navigate(QString("http://127.0.0.1:%1/second").arg(server.serverPort()));QTRY_COMPARE_WITH_TIMEOUT(browser->title(),QString("Second local page"),10000);QTRY_VERIFY(browser->canGoBack());
        browser->goBack();QTRY_COMPARE_WITH_TIMEOUT(browser->title(),QString("First local page"),10000);QTRY_VERIFY(browser->canGoForward());
        browser->setSuspended(true);browser->setX(300);browser->setWidth(590);QTest::qWait(30);browser->setSuspended(false);browser->goForward();QTRY_COMPARE_WITH_TIMEOUT(browser->title(),QString("Second local page"),10000);
        const int beforeReload=requests;browser->reload();
        QTRY_VERIFY(requests>beforeReload);QTRY_VERIFY(!browser->loading());QVERIFY(browser->error().isEmpty());
        QTcpServer unused;QVERIFY(unused.listen(QHostAddress::LocalHost));const auto unusedPort=unused.serverPort();unused.close();
        browser->navigate(QString("http://127.0.0.1:%1/").arg(unusedPort));
        QTRY_VERIFY_WITH_TIMEOUT(!browser->error().isEmpty(),10000);QVERIFY(!browser->loading());
        browser->navigate(first);QTRY_COMPARE_WITH_TIMEOUT(browser->title(),QString("First local page"),10000);
        QTRY_VERIFY(!browser->loading());QVERIFY(browser->error().isEmpty());
        delete browser;
    }
    void systemBrowserHandlesSearchRedirectsAndHttpPages(){
#ifndef Q_OS_WIN
        QSKIP("Windows WebView2 navigation regression.");
#else
        if(QGuiApplication::platformName()!="windows")QSKIP("Requires Windows.");
        BrowserTestServer server;QVERIFY(server.listen(QHostAddress::LocalHost));int popups=0,challenges=0;
        server.handle=[&](QTcpSocket* socket,const QByteArray& request){
            if(request.startsWith("GET /search "))BrowserTestServer::reply(socket,R"(<title>Search</title><a id="result" href="/redirect" target="_blank">Compiler</a><script>setTimeout(()=>document.getElementById('result').click(),100)</script>)");
            else if(request.startsWith("GET /redirect ")){++popups;BrowserTestServer::reply(socket,{},"302 Found","Location: /challenge\r\n");}
            else if(request.startsWith("GET /challenge ")){++challenges;BrowserTestServer::reply(socket,"<title>Verification</title><script>setTimeout(()=>location.replace('/done'),250)</script>","403 Forbidden");}
            else if(request.startsWith("GET /notfound "))BrowserTestServer::reply(socket,"<title>Site not found page</title><body>Site content</body>","404 Not Found");
            else if(request.startsWith("GET /interrupt "))BrowserTestServer::reply(socket,"<title>Interrupted by site</title><img src='/slow'><script>setTimeout(()=>window.stop(),100)</script>");
            else if(request.startsWith("GET /slow ")||request.startsWith("GET /hang "))return;
            else BrowserTestServer::reply(socket,"<title>Destination</title><input placeholder='Ready'>");
        };
        QQuickWindow window;window.resize(900,600);auto* browser=new SystemBrowser(window.contentItem());browser->setWidth(900);browser->setHeight(600);
        bool sawError=false;connect(browser,&SystemBrowser::changed,browser,[&]{sawError|=!browser->error().isEmpty();});
        browser->navigate(server.url("/search"));window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTRY_COMPARE_WITH_TIMEOUT(browser->title(),QString("Destination"),20000);QTRY_VERIFY(!browser->loading());QVERIFY(!sawError);QCOMPARE(popups,1);QCOMPARE(challenges,1);
        browser->navigate(server.url("/notfound"));QTRY_COMPARE(browser->title(),QString("Site not found page"));QTRY_VERIFY(!browser->loading());QVERIFY(!sawError);
        browser->navigate(server.url("/interrupt"));QTRY_COMPARE(browser->title(),QString("Interrupted by site"));QTRY_VERIFY(!browser->loading());QVERIFY(!sawError);
        browser->navigate(server.url("/hang"));QTRY_VERIFY(browser->loading());browser->navigate(server.url("/done"));
        QTRY_COMPARE(browser->title(),QString("Destination"));QTRY_VERIFY(!browser->loading());QTest::qWait(500);QVERIFY(!sawError);
#endif
    }
    void systemBrowserRetriesGetButNotPostAndHonorsStop(){
#ifndef Q_OS_WIN
        QSKIP("Windows WebView2 navigation regression.");
#else
        if(QGuiApplication::platformName()!="windows")QSKIP("Requires Windows.");
        BrowserTestServer server;QVERIFY(server.listen(QHostAddress::LocalHost));const auto port=server.serverPort();const auto target=server.url("/done");server.close();
        int completed=0,posts=0;bool listenSucceeded=false;
        server.handle=[&](QTcpSocket* socket,const QByteArray& request){
            if(request.startsWith("GET /submit "))BrowserTestServer::reply(socket,"<title>Form</title><form method='POST' action='/post'><input name='x' value='1'></form><script>setTimeout(()=>document.forms[0].submit(),100)</script>");
            else if(request.startsWith("POST /post ")){++posts;socket->abort();}
            else {++completed;BrowserTestServer::reply(socket,"<title>Recovered</title>");}
        };
        QQuickWindow window;window.resize(900,600);auto* browser=new SystemBrowser(window.contentItem());browser->setWidth(900);browser->setHeight(600);
        // Initialize the engine on a working local document first.
        QVERIFY(server.listen(QHostAddress::LocalHost,port));browser->navigate(target);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTRY_COMPARE_WITH_TIMEOUT(browser->title(),QString("Recovered"),15000);QTRY_VERIFY(!browser->loading());server.close();
        bool sawError=false;connect(browser,&SystemBrowser::changed,browser,[&]{sawError|=!browser->error().isEmpty();});
        browser->navigate(target+"?retry=1");QTimer::singleShot(150,&server,[&]{listenSucceeded=server.listen(QHostAddress::LocalHost,port);});
        QTRY_VERIFY_WITH_TIMEOUT(browser->url().query()=="retry=1"&&!browser->loading(),10000);QVERIFY(listenSucceeded);QVERIFY(!sawError);QVERIFY(browser->error().isEmpty());QVERIFY(completed>=2);
        browser->navigate(server.url("/submit"));QTRY_VERIFY_WITH_TIMEOUT(!browser->error().isEmpty(),10000);QVERIFY(posts>=1);
        const auto posted=posts;QTest::qWait(700);QCOMPARE(posts,posted); // Chromium can retry internally; the host must not add a new navigation.
        browser->navigate(target);QTRY_COMPARE(browser->title(),QString("Recovered"));QTRY_VERIFY(!browser->loading());QVERIFY(browser->error().isEmpty());
        server.close();browser->navigate(target+"?stop=1");QTest::qWait(100);browser->stop();QVERIFY(!browser->loading());
        const auto before=completed;QVERIFY(server.listen(QHostAddress::LocalHost,port));QTest::qWait(800);QCOMPARE(completed,before);QVERIFY(!browser->loading());
#endif
    }
    void systemBrowserAcceptsNativeKeyboardInput(){
#ifndef Q_OS_WIN
        QSKIP("Windows native WebView2 focus regression.");
#else
        if(QGuiApplication::platformName()!="windows")QSKIP("Requires the Windows platform.");
        QTcpServer server;QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server,&QTcpServer::newConnection,&server,[&]{while(server.hasPendingConnections()){
            auto* socket=server.nextPendingConnection();connect(socket,&QTcpSocket::disconnected,socket,&QObject::deleteLater);
            connect(socket,&QTcpSocket::readyRead,socket,[socket]{
                if(socket->readAll().isEmpty()||socket->property("sent").toBool())return;
                socket->setProperty("sent",true);
                const QByteArray html=R"(<html><head><title>Loading</title></head><body style="margin:0">
<input id="input" style="display:block;width:300px;height:60px">
<textarea id="textarea" style="display:block;width:300px;height:60px"></textarea>
<div id="editor" contenteditable="true" style="width:300px;height:60px"></div>
<script>document.addEventListener('input',e=>document.title=e.target.id+':'+(e.target.value??e.target.textContent));</script>
<script>requestAnimationFrame(()=>requestAnimationFrame(()=>document.title='Ready'));</script>
</body></html>)";
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: "+QByteArray::number(html.size())+"\r\nConnection: close\r\n\r\n"+html);socket->disconnectFromHost();
            });
        }});
        QQuickWindow window;window.resize(900,600);
        QQuickItem address(window.contentItem());address.setWidth(300);address.setHeight(50);
        auto* browser=new SystemBrowser(window.contentItem());browser->setX(400);browser->setY(80);browser->setWidth(480);browser->setHeight(500);
        browser->navigate(QString("http://127.0.0.1:%1/").arg(server.serverPort()));
        window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));window.requestActivate();
        QTRY_VERIFY(window.isActive());
        QTRY_VERIFY_WITH_TIMEOUT(browser->ready()||!browser->error().isEmpty(),15000);QVERIFY2(browser->ready(),qPrintable(browser->error()));
        QTRY_COMPARE_WITH_TIMEOUT(browser->title(),QString("Ready"),10000);
        const auto host=reinterpret_cast<HWND>(window.winId());
        SetForegroundWindow(host);
        QTRY_COMPARE(GetForegroundWindow(),host);
        struct RestoreCursor {
            POINT position{};
            RestoreCursor(){GetCursorPos(&position);}
            ~RestoreCursor(){SetCursorPos(position.x,position.y);}
        } restoreCursor;
        const auto click=[&](int y){
            const auto dpr=window.devicePixelRatio();
            POINT point{LONG(std::lround(430*dpr)),LONG(std::lround((80+y)*dpr))};
            if(!ClientToScreen(reinterpret_cast<HWND>(window.winId()),&point)||!SetCursorPos(point.x,point.y))return false;
            // Let Windows deliver the native mouse move before injecting the
            // button events into the out-of-process renderer.
            QTest::qWait(50);
            if(!IsChild(host,WindowFromPoint(point)))return false;
            INPUT events[2]{};events[0].type=events[1].type=INPUT_MOUSE;
            events[0].mi.dwFlags=MOUSEEVENTF_LEFTDOWN;events[1].mi.dwFlags=MOUSEEVENTF_LEFTUP;
            return SendInput(2,events,sizeof(INPUT))==2;
        };
        const auto type=[](const QString& text){
            for(const auto character:text){
                INPUT events[2]{};events[0].type=events[1].type=INPUT_KEYBOARD;
                events[0].ki.wScan=events[1].ki.wScan=character.unicode();
                events[0].ki.dwFlags=KEYEVENTF_UNICODE;events[1].ki.dwFlags=KEYEVENTF_UNICODE|KEYEVENTF_KEYUP;
                if(SendInput(2,events,sizeof(INPUT))!=2)return false;
            }return true;
        };
        for(const auto& field:std::array<std::pair<QString,int>,3>{{{"input",30},{"textarea",95},{"editor",155}}}){
            address.forceActiveFocus();QTest::qWait(50);
            QVERIFY(click(field.second));QTest::qWait(500);QTRY_VERIFY2(browser->browserFocused(),qPrintable(field.first));
            QVERIFY(type("scalar"));QTRY_COMPARE(browser->title(),field.first+":scalar");
            address.forceActiveFocus();QTRY_VERIFY(!browser->browserFocused());
        }
        QVERIFY(click(155));QTRY_VERIFY(browser->browserFocused());
        browser->setSuspended(true);QTRY_VERIFY(!browser->browserFocused());
#endif
    }
    void browserAddressesAndImageDragSources(){
        QCOMPARE(SystemBrowser::addressUrl("example.com/path"),QUrl("http://example.com/path"));
        QCOMPARE(SystemBrowser::addressUrl("https://example.com/a?q=1"),QUrl("https://example.com/a?q=1"));
        QVERIFY(SystemBrowser::addressUrl("estudo de geometria").toString().startsWith("https://www.google.com/search?q="));
        QVERIFY(SystemBrowser::addressUrl("javascript:alert(1)").host()=="www.google.com");
        QVERIFY(SystemBrowser::addressUrl("  ").isEmpty());
        const QVariantList link{QUrl("https://example.com/page")};
        const auto sources=imageDropSources(link,"<a href='page'><img data-src='wrong' src=\"https://example.com/picture?a=1&amp;b=2\"></a>");
        QCOMPARE(sources.size(),1);QCOMPARE(sources.front().toUrl(),QUrl("https://example.com/picture?a=1&b=2"));
        QCOMPARE(imageDropSources(link,"<span>plain link</span>"),link);
        QVERIFY(!importImageUrl(QUrl("ftp://example.com/picture.png"),{},PageSize{}).error.isEmpty());
    }
    void nativeBrowserBitmapDropAvoidsDownloadingTheLink(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QQuickWindow window;window.resize(1000,700);auto* canvas=new CanvasItem(window.contentItem());canvas->setWidth(600);canvas->setHeight(700);canvas->setController(&controller);canvas->restorePageView();
        QImage bitmap(24,18,QImage::Format_ARGB32);bitmap.fill(Qt::cyan);QMimeData mime;mime.setImageData(bitmap);mime.setUrls({QUrl("https://invalid.example/protected-image")});
        const auto position=canvas->screenPoint({50,120});
        QDragEnterEvent enter(position.toPoint(),Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QCoreApplication::sendEvent(&window,&enter);QVERIFY(enter.isAccepted());
        QDropEvent drop(position,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QCoreApplication::sendEvent(&window,&drop);QVERIFY(drop.isAccepted());
        QTRY_COMPARE(controller.page()->images.size(),std::size_t(1));QCOMPARE(controller.page()->images.front().pixelWidth,24);
        QCOMPARE(canvas->tool(),QString("select"));QCOMPARE(canvas->selectedCount(),1);QCOMPARE(canvas->selectionName(),QString("Imagem"));QCOMPARE(canvas->selectionHandles().size(),9);
        const auto& corners=controller.page()->images.front().corners;QVERIFY(length((corners[0]+corners[2])*.5-Point{50,120})<1e-8);
        // A drop in the browser's area must never be imported by the canvas.
        QDropEvent outside(QPointF(800,300),Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QCoreApplication::sendEvent(&window,&outside);QTest::qWait(30);QCOMPARE(controller.page()->images.size(),std::size_t(1));
        delete canvas;QVERIFY(controller.shutdown());
    }
    void webImageImportRunsWithoutBlockingInputAndPreservesDropPosition(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QImage bitmap(16,12,QImage::Format_ARGB32);bitmap.fill(Qt::magenta);QByteArray png;QBuffer buffer(&png);buffer.open(QIODevice::WriteOnly);QVERIFY(bitmap.save(&buffer,"PNG"));
        QTcpServer server;QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server,&QTcpServer::newConnection,&server,[&]{while(server.hasPendingConnections()){
            auto* socket=server.nextPendingConnection();connect(socket,&QTcpSocket::disconnected,socket,&QObject::deleteLater);
            connect(socket,&QTcpSocket::readyRead,socket,[&,socket]{
                const auto request=socket->readAll();if(request.isEmpty()||socket->property("sent").toBool())return;socket->setProperty("sent",true);
                QTimer::singleShot(120,socket,[socket,png]{socket->write("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: "+QByteArray::number(png.size())+"\r\nConnection: close\r\n\r\n"+png);socket->disconnectFromHost();});
            });
        }});
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();
        const auto point=canvas.screenPoint({70,90});
        canvas.importImagesAt({QUrl(QString("http://127.0.0.1:%1/image").arg(server.serverPort()))},point);
        // Ink remains usable while the network response is outstanding.
        StrokeObject ink;ink.id=newId();ink.samples={{{10,10},1},{{20,20},1}};controller.addStroke(ink);
        QCOMPARE(controller.page()->strokes.size(),std::size_t(1));QVERIFY(controller.page()->images.empty());
        QTRY_COMPARE_WITH_TIMEOUT(controller.page()->images.size(),std::size_t(1),5000);
        const auto& image=controller.page()->images.front();QCOMPARE(image.pixelWidth,16);QCOMPARE(image.pixelHeight,12);
        QCOMPARE(canvas.tool(),QString("select"));QCOMPARE(canvas.selectedCount(),1);QCOMPARE(canvas.selectionHandles().size(),9);
        const auto center=(image.corners[0]+image.corners[2])*.5;QVERIFY(length(center-Point{70,90})<1e-8);
        const auto imported=importImageUrl(QUrl("data:image/png;base64,"+QString::fromLatin1(png.toBase64())),{},PageSize{});QVERIFY2(imported.error.isEmpty(),qPrintable(imported.error));QCOMPARE(imported.image.size(),bitmap.size());
        controller.undo();QVERIFY(controller.page()->images.empty());QCOMPARE(controller.page()->strokes.size(),std::size_t(1));QVERIFY(controller.shutdown());
    }
    void longLivePenKeepsSealedGeometryAndExactFinalSmoothing_data(){
        QTest::addColumn<QString>("pattern");
        QTest::addColumn<bool>("crowded");
        QTest::newRow("solid")<<QString("solid")<<false;
        QTest::newRow("dashed")<<QString("dashed")<<false;
        QTest::newRow("dotted")<<QString("dotted")<<false;
        QTest::newRow("dashed-crowded")<<QString("dashed")<<true;
        QTest::newRow("dotted-crowded")<<QString("dotted")<<true;
    }
    void longLivePenKeepsSealedGeometryAndExactFinalSmoothing(){
        QFETCH(QString,pattern);
        QFETCH(bool,crowded);
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();controller.setRecognitionEnabled(false);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();
        canvas.setPenLineStyle(pattern);
        if(crowded){
            std::vector<ObjectChange> changes;
            for(int i=0;i<2000;++i){
                StrokeObject stroke;stroke.id=newId();stroke.style.pattern=LinePattern::Dashed;stroke.properties.zIndex=i;
                for(int j=0;j<20;++j)stroke.samples.push_back({{10+(i%20)*8+j*.2,20+(i/20)*2.},.7});
                changes.push_back({{},CanvasObject(std::move(stroke))});
            }
            for(int i=0;i<60;++i){
                TextObject text;text.id=newId();text.source="Aula "+std::to_string(i);text.latexEnabled=false;text.properties.zIndex=2000+i;
                text.corners={{10,10},{50,10},{50,20},{10,20}};
                changes.push_back({{},CanvasObject(std::move(text))});
            }
            controller.changeObjects(std::move(changes),CommandKind::AddObject);
            QTRY_VERIFY_WITH_TIMEOUT(controller.page()->texts.back().properties.revision>0,10000);
        }
        InputManager input;std::vector<PointerSample> filtered;std::unique_ptr<QSGNode> scene;
        QSGNode* sealed=nullptr;int retained=0;
        scene.reset(canvas.updatePaintNode(nullptr,nullptr));
        QElapsedTimer timer;timer.start();
        for(int i=0;i<1600;++i){
            const Point world{20+double(i)*.1,80+5*std::sin(i*.035)};const auto position=canvas.screenPoint({world.x,world.y});
            QMouseEvent event(i?QEvent::MouseMove:QEvent::MouseButtonPress,position,position,i?Qt::NoButton:Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);event.setTimestamp(8*i);
            filtered.push_back(input.filter(InputManager::mouse(event,world),true));
            if(i)canvas.mouseMoveEvent(&event);else canvas.mousePressEvent(&event);
            scene.reset(canvas.updatePaintNode(scene.release(),nullptr));
            auto* live=scene->firstChild()->nextSibling()->lastChild();
            if(live&&live->childCount()>1){if(!sealed)sealed=live->firstChild();else {QCOMPARE(live->firstChild(),sealed);++retained;}}
        }
        QVERIFY(retained>1000);qInfo()<<pattern<<"1600 live pen samples and scene synchronizations:"<<timer.elapsed()<<"ms; sealed geometry reused:"<<retained;
        const auto endpoint=Point{179.91,80+5*std::sin(1599*.035)};const auto position=canvas.screenPoint({endpoint.x,endpoint.y});
        QMouseEvent release(QEvent::MouseButtonRelease,position,position,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);release.setTimestamp(1600*8);
        const auto last=input.filter(InputManager::mouse(release,endpoint),true);if(length(last.position-filtered.back().position)>.005)filtered.push_back(last);filtered.back().position=endpoint;
        canvas.mouseReleaseEvent(&release);scene.reset(canvas.updatePaintNode(scene.release(),nullptr));
        QCOMPARE(controller.page()->strokes.size(),std::size_t(crowded?2001:1));const auto expected=smoothStrokeSamples(filtered);const auto& actual=controller.page()->strokes.back().samples;
        QCOMPARE(actual.size(),expected.size());for(std::size_t i=0;i<actual.size();++i)QVERIFY(length(actual[i].position-expected[i].position)<1e-8);
        QVERIFY(!canvas.drawing());QVERIFY(controller.shutdown());
    }
    void inkCommitsKeepUnchangedTextTextures(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        std::vector<ObjectChange> changes;
        for(int i=0;i<60;++i){
            TextObject text;text.id=newId();text.source="Texto da aula "+std::to_string(i);text.latexEnabled=false;
            text.corners={{10,10},{70,10},{70,20},{10,20}};
            changes.push_back({{},CanvasObject(text)});
        }
        controller.changeObjects(std::move(changes),CommandKind::AddObject);
        const auto originalTexts=controller.page()->texts;
        const auto firstId=controller.page()->texts.front().id;
        QTRY_VERIFY_WITH_TIMEOUT(controller.page()->texts.back().properties.revision>0,10000);
        std::vector<qint64> imageKeys;std::vector<std::uint64_t> revisions;
        for(const auto& text:controller.page()->texts){imageKeys.push_back(controller.image(text.id).cacheKey());revisions.push_back(text.properties.revision);}
        QElapsedTimer timer;timer.start();
        for(int i=0;i<300;++i){StrokeObject stroke;stroke.id=newId();stroke.samples={{{10.,double(i)},1},{{100.,double(i)},1}};stroke.style.pattern=LinePattern::Dashed;controller.addStroke(std::move(stroke));}
        qInfo()<<"300 stroke commits with 60 cached text boxes:"<<timer.elapsed()<<"ms";
        QTest::qWait(200);
        for(std::size_t i=0;i<controller.page()->texts.size();++i){const auto& text=controller.page()->texts[i];QCOMPARE(controller.image(text.id).cacheKey(),imageKeys[i]);QCOMPARE(text.properties.revision,revisions[i]);}
        const auto before=controller.page()->texts.front();auto edited=before;edited.source="Texto editado";++edited.properties.revision;
        controller.changeObjects({{CanvasObject(before),CanvasObject(edited)}},CommandKind::ChangeStyle);
        QTRY_VERIFY(controller.image(firstId).cacheKey()!=imageKeys.front());
        for(std::size_t i=1;i<originalTexts.size();++i)QCOMPARE(controller.image(originalTexts[i].id).cacheKey(),imageKeys[i]);
        const auto changedKey=controller.image(firstId).cacheKey();controller.undo();QTRY_VERIFY(controller.image(firstId).cacheKey()!=changedKey);
        const auto undoKey=controller.image(firstId).cacheKey();controller.redo();QTRY_VERIFY(controller.image(firstId).cacheKey()!=undoKey);
        // Drawing changes the document revision while the zoom worker is running.
        const auto previousKey=controller.image(firstId).cacheKey();controller.refreshTextTextures(24);
        StrokeObject stroke;stroke.id=newId();stroke.samples={{{10,10},1},{{20,20},1}};controller.addStroke(stroke);
        QTRY_VERIFY_WITH_TIMEOUT(controller.image(firstId).cacheKey()!=previousKey,10000);
        controller.refreshTextTextures(40);controller.addPage();
        TextObject other;other.id=newId();other.source="Outra página";other.latexEnabled=false;
        other.corners={{10,10},{50,10},{50,20},{10,20}};
        controller.changeObjects({{{},CanvasObject(other)}},CommandKind::AddObject);
        QTRY_VERIFY_WITH_TIMEOUT(!controller.image(other.id).isNull(),10000);
        QCOMPARE(controller.page()->texts.size(),std::size_t(1));QCOMPARE(controller.page()->texts.front().id,other.id);
        controller.selectPage(0);QCOMPARE(controller.page()->texts.size(),std::size_t(60));
        const auto highResolutionKey=controller.image(firstId).cacheKey();controller.refreshTextTextures(3);
        QTRY_VERIFY_WITH_TIMEOUT(controller.image(firstId).cacheKey()!=highResolutionKey,10000);
        const auto stableKey=controller.image(firstId).cacheKey();
        controller.selectPage(1);controller.selectPage(0);QTest::qWait(200);
        QCOMPARE(controller.image(firstId).cacheKey(),stableKey);
        QVERIFY(controller.shutdown());
    }
    void patternedDisplayChunksKeepDashPhase(){
        const auto raster=[](const std::vector<Point>& vertices){
            QImage image(1280,480,QImage::Format_RGB32);image.fill(Qt::white);QPainter painter(&image);painter.scale(8,8);
            QPainterPath path;path.setFillRule(Qt::WindingFill);
            for(std::size_t i=0;i+2<vertices.size();i+=3){auto a=vertices[i],b=vertices[i+1],c=vertices[i+2];if((b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x)<0)std::swap(b,c);path.moveTo(a.x,a.y);path.lineTo(b.x,b.y);path.lineTo(c.x,c.y);path.closeSubpath();}
            painter.fillPath(path,Qt::black);return image;
        };
        for(auto pattern:{LinePattern::Dashed,LinePattern::Dotted}){
            StrokeObject stroke;stroke.style.pattern=pattern;stroke.style.minWidthMm=stroke.style.maxWidthMm=.5;
            for(int i=0;i<1400;++i)stroke.samples.push_back({{5+i*.1,30+5*std::sin(i*.015)},.7});
            const auto reference=raster(strokeDisplayMesh(stroke));std::vector<Point> chunks;double distance=0;
            for(std::size_t begin=0;begin+1<stroke.samples.size();begin+=128){
                const auto end=std::min(begin+128,stroke.samples.size()-1);StrokeObject chunk;chunk.style=stroke.style;
                chunk.samples.assign(stroke.samples.begin()+begin,stroke.samples.begin()+end+1);
                const auto mesh=strokeDisplayMesh(chunk,distance);chunks.insert(chunks.end(),mesh.begin(),mesh.end());
                for(auto i=begin;i<end;++i)distance+=length(stroke.samples[i+1].position-stroke.samples[i].position);
            }
            const auto actual=raster(chunks);int different=0,ink=0;
            for(int y=0;y<actual.height();++y)for(int x=0;x<actual.width();++x){if(reference.pixel(x,y)!=qRgb(255,255,255))++ink;if(actual.pixel(x,y)!=reference.pixel(x,y))++different;}
            QVERIFY(ink>0);QVERIFY2(different<ink*.02,qPrintable(QString("Dash phase differs at %1 of %2 pixels").arg(different).arg(ink)));
            if(pattern==LinePattern::Dashed)QVERIFY(strokeDisplayMesh(stroke).size()<strokeMesh(stroke).size()/2);
        }
    }
    void erasureRecoveryEndsWhenBoardCloses(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        StrokeObject marker;marker.id=newId();marker.marker=true;marker.style.minWidthMm=marker.style.maxWidthMm=6;marker.samples={{{40,60},1},{{100,60},1}};controller.addStroke(marker);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("eraser");canvas.setEraserRadius(2);
        const auto erase=[&](Qt::KeyboardModifiers modifiers){const auto p=canvas.screenPoint({70,60});QMouseEvent press(QEvent::MouseButtonPress,p,p,Qt::LeftButton,Qt::LeftButton,modifiers),release(QEvent::MouseButtonRelease,p,p,Qt::LeftButton,Qt::NoButton,modifiers);canvas.mousePressEvent(&press);canvas.mouseReleaseEvent(&release);};
        erase(Qt::NoModifier);QVERIFY(!hitTest(controller.page()->strokes.front(),{70,60},0));erase(Qt::ShiftModifier);QVERIFY(hitTest(controller.page()->strokes.front(),{70,60},0));erase(Qt::NoModifier);
        const auto path=directory.filePath("session-erase.board");controller.saveAs(QUrl::fromLocalFile(path));QTRY_VERIFY(!controller.busy());QVERIFY(!controller.page()->strokes.front().erasedRegions.empty());controller.undo();QVERIFY(hitTest(controller.page()->strokes.front(),{70,60},0));controller.redo();QVERIFY(!hitTest(controller.page()->strokes.front(),{70,60},0));
        controller.home();controller.openPath(path);QTRY_VERIFY(!controller.loading());QVERIFY(controller.page()->strokes.front().erasedRegions.empty());QVERIFY(controller.page()->erasedInk.empty());QVERIFY(controller.page()->strokes.front().eraseMask);QVERIFY(!controller.canUndo());erase(Qt::ShiftModifier);QVERIFY(!hitTest(controller.page()->strokes.front(),{70,60},0));QVERIFY(controller.page()->strokes.front().erasedRegions.empty());QVERIFY(controller.shutdown());
    }
    void deletingPagesKeepsCurrentPageAndLastBlankPage(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));controller.newDefault();controller.addPage();controller.addPage();const auto currentId=controller.page()->id;
        auto* popup=window->findChild<QObject*>("pagesPanel");QVERIFY(popup);QVERIFY(QMetaObject::invokeMethod(popup,"open"));QTest::qWait(100);auto* button=findVisualItem(window->contentItem(),"deletePageButton_1");QVERIFY(button);QVERIFY(button->isVisible());QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,button->mapToScene({button->width()/2,button->height()/2}).toPoint());QCOMPARE(controller.pageCount(),2);QCOMPARE(controller.currentPage(),1);QCOMPARE(controller.page()->id,currentId);
        controller.deletePage(1);QCOMPARE(controller.pageCount(),1);QCOMPARE(controller.currentPage(),0);StrokeObject pen;pen.id=newId();pen.samples={{{10,10},1},{{20,20},1}};controller.addStroke(pen);controller.deletePage(0);QCOMPARE(controller.pageCount(),1);QVERIFY(controller.page()->strokes.empty());controller.deletePage(-1);controller.deletePage(10);QCOMPARE(controller.pageCount(),1);
        const auto path=directory.filePath("deleted-pages.board");controller.saveAs(QUrl::fromLocalFile(path));QTRY_VERIFY(!controller.busy());const auto loaded=ProjectStore::load(path);QVERIFY(loaded);QCOMPARE(loaded.project.pages.size(),std::size_t(1));QVERIFY(loaded.project.pages.front().strokes.empty());QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
    }
    void erasedGeometryCannotBeSelectedAndAnglesHide(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        ShapeObject sector;sector.id=newId();sector.kind=ShapeKind::CircularSector;sector.center={80,80};sector.radiusX=sector.radiusY=12;sector.showAngle=true;sector.vertices={sector.center};for(int i=0;i<=32;++i){const double a=i*std::numbers::pi/64;sector.vertices.push_back(sector.center+Point{12*std::cos(a),12*std::sin(a)});}controller.addShape(sector);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("select");QCOMPARE(canvas.sectorAngles().size(),1);
        const auto send=[&](QEvent::Type type,QPointF world){const auto p=canvas.screenPoint(world);QMouseEvent event(type,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseMove)canvas.mouseMoveEvent(&event);else canvas.mouseReleaseEvent(&event);};
        send(QEvent::MouseButtonPress,{84,84});send(QEvent::MouseButtonRelease,{84,84});QCOMPARE(canvas.selectedCount(),1);
        auto hidden=sector;hidden.erasedRegions.push_back({{80,80},{80,80},30});++hidden.properties.revision;controller.changeObjects({{CanvasObject(sector),CanvasObject(hidden)}},CommandKind::ChangeStyle);QCOMPARE(canvas.selectedCount(),0);QVERIFY(canvas.sectorAngles().isEmpty());
        // A click outside the eraser disk but within selection tolerance of the
        // original contour must not select invisible geometry.
        send(QEvent::MouseButtonPress,{92,80});send(QEvent::MouseButtonRelease,{92,80});QCOMPARE(canvas.selectedCount(),0);
        send(QEvent::MouseButtonPress,{40,40});send(QEvent::MouseMove,{120,120});send(QEvent::MouseButtonRelease,{120,120});QCOMPARE(canvas.selectedCount(),0);
        controller.undo();QCOMPARE(canvas.sectorAngles().size(),1);send(QEvent::MouseButtonPress,{84,84});send(QEvent::MouseButtonRelease,{84,84});QCOMPARE(canvas.selectedCount(),1);controller.redo();QCOMPARE(canvas.selectedCount(),0);QVERIFY(canvas.sectorAngles().isEmpty());
        ShapeObject line;line.id=newId();line.kind=ShapeKind::Line;line.vertices={{40,140},{100,140}};line.erasedRegions={{{40,140},{70,140},2}};controller.addShape(line);
        send(QEvent::MouseButtonPress,{50,142.2});send(QEvent::MouseButtonRelease,{50,142.2});QCOMPARE(canvas.selectedCount(),0);
        send(QEvent::MouseButtonPress,{90,140});send(QEvent::MouseButtonRelease,{90,140});QCOMPARE(canvas.selectedCount(),1);QVERIFY(controller.shutdown());
    }
    void sectorAngleTogglePersistsAndFollowsView(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));controller.newDefault();QTRY_VERIFY(!controller.busy());auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);
        ShapeObject sector;sector.id=newId();sector.kind=ShapeKind::CircularSector;sector.center={100,100};sector.radiusX=sector.radiusY=20;sector.vertices={sector.center};for(int i=0;i<=32;++i){const double a=i*std::numbers::pi/64;sector.vertices.push_back(sector.center+Point{20*std::cos(a),20*std::sin(a)});}controller.addShape(sector);canvas->setTool("select");
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,canvas->mapToScene(canvas->screenPoint({107,107})).toPoint());QCOMPARE(canvas->selectionName(),QString::fromUtf8("Setor circular"));
        auto* more=findVisualItem(window->contentItem(),"selectionMoreOptionsButton");QVERIFY(more);
        QVERIFY(QMetaObject::invokeMethod(more,"clicked"));
        auto* toggle=findVisualItem(window->contentItem(),"showSectorAngleToggle");QVERIFY(toggle);QTRY_VERIFY(toggle->isVisible());QVERIFY(!canvas->selectedShowAngle());QVERIFY(QMetaObject::invokeMethod(toggle,"toggle"));QVERIFY(QMetaObject::invokeMethod(toggle,"toggled"));QVERIFY(canvas->selectedShowAngle());QCOMPARE(canvas->sectorAngles().size(),1);QVERIFY(std::abs(canvas->sectorAngles().front().toMap()["angle"].toDouble()-90)<1e-8);
        QTRY_VERIFY(findVisualItem(window->contentItem(),"sectorAngleLabel"));const auto position=canvas->sectorAngles().front().toMap();canvas->zoomBy(1.5);QVERIFY(canvas->sectorAngles().front().toMap()!=position);controller.undo();QVERIFY(canvas->sectorAngles().isEmpty());controller.redo();QCOMPARE(canvas->sectorAngles().size(),1);
        const auto path=directory.filePath("angle.board");controller.saveAs(QUrl::fromLocalFile(path));QTRY_VERIFY(!controller.busy());controller.home();controller.openPath(path);QTRY_VERIFY(!controller.loading());
        // Returning home destroys the editor. Reopening creates a new canvas.
        canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);
        QVERIFY(controller.page()->shapes.front().showAngle);QCOMPARE(canvas->sectorAngles().size(),1);QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
    }
    void tabletEraserIgnoresStaleX11CorePointerHover(){
#ifndef Q_OS_LINUX
        QSKIP("Linux stylus side-button mapping");
#endif
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();controller.setRecognitionEnabled(false);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();
        QPointingDevice pen("Wacom Intuos S Pen stylus",1,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,3);
        QPointingDevice mouse("Virtual core pointer",2,QInputDevice::DeviceType::Mouse,QPointingDevice::PointerType::Generic,QInputDevice::Capability::Position,1,3);
        // Positions and interleaving captured on the user's X11/Wacom session:
        // the core pointer stays at the old pen position, almost 200 px away.
        const QPointF stale(589.5789473683916,291.3178947368421),tip(408.31578947365483,327.5831578947368);
        const auto send=[&](QEvent::Type type,QPointF local,double pressure,Qt::MouseButton button,Qt::MouseButtons buttons){
            QTabletEvent event(type,&pen,local,local,pressure,0,0,0,0,0,Qt::NoModifier,button,buttons);QCoreApplication::sendEvent(&canvas,&event);
        };
        const auto hover=[&]{QHoverEvent event(QEvent::HoverMove,stale,stale,stale,Qt::NoModifier,&mouse);canvas.hoverMoveEvent(&event);};
        send(QEvent::TabletPress,stale,0,Qt::RightButton,Qt::RightButton);
        send(QEvent::TabletMove,tip,0,Qt::NoButton,Qt::RightButton);QVERIFY(canvas.eraserVisible());
        const auto cursor=canvas.eraserPosition();QSignalSpy updates(&canvas,&CanvasItem::selectionChanged);
        for(int i=0;i<300;++i)hover();
        QCOMPARE(canvas.eraserPosition(),cursor);QCOMPARE(updates.size(),0);
        send(QEvent::TabletPress,tip,.5,Qt::LeftButton,Qt::LeftButton|Qt::RightButton);
        send(QEvent::TabletRelease,tip,0,Qt::LeftButton,Qt::RightButton);QVERIFY(!canvas.eraserVisible());
        hover();QVERIFY(!canvas.eraserVisible());QCOMPARE(canvas.eraserPosition(),cursor);
        // A queued mouse ungrab must not reset the tablet gesture either.
        send(QEvent::TabletMove,tip,0,Qt::NoButton,Qt::RightButton);QVERIFY(canvas.eraserVisible());
        canvas.mouseUngrabEvent();QVERIFY(canvas.eraserVisible());
        send(QEvent::TabletRelease,tip,0,Qt::RightButton,Qt::NoButton);QCOMPARE(canvas.tool(),QString("pen"));
        hover();QVERIFY(!canvas.eraserVisible());QCOMPARE(canvas.eraserPosition(),cursor);
        // The real mouse takes over when the stylus leaves proximity.
        QTabletEvent leave(QEvent::TabletLeaveProximity,&pen,tip,tip,0,0,0,0,0,0,Qt::NoModifier,Qt::NoButton,Qt::NoButton);QCoreApplication::sendEvent(QGuiApplication::instance(),&leave);
        canvas.setTool("eraser");hover();QVERIFY(canvas.eraserVisible());QVERIFY(QLineF(canvas.eraserPosition(),stale).length()<1e-8);
        QVERIFY(controller.shutdown());
    }
    void tabletEraserReleaseKeepsLastPositionAndDistantInk(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();controller.setRecognitionEnabled(false);
        StrokeObject nearbyStroke;nearbyStroke.id=newId();nearbyStroke.samples={{{50,50},1},{{55,50},1}};controller.addStroke(nearbyStroke);
        StrokeObject distant;distant.id=newId();distant.samples={{{80,80},1},{{85,80},1}};controller.addStroke(distant);
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");auto* indicator=findVisualItem(window->contentItem(),"eraserIndicator");QVERIFY(canvas);QVERIFY(indicator);canvas->setTool("marker");
        QPointingDevice eraser("Wacom eraser",2,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Eraser,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,3);
        const auto send=[&](QEvent::Type type,Point point,double pressure,Qt::MouseButton button,Qt::MouseButtons buttons){
            const auto local=canvas->screenPoint({point.x,point.y});QTabletEvent event(type,&eraser,local,local,pressure,0,0,0,0,0,Qt::NoModifier,button,buttons);QCoreApplication::sendEvent(canvas,&event);
        };
        send(QEvent::TabletMove,{50,50},0,Qt::NoButton,Qt::NoButton);QVERIFY(indicator->isVisible());
        send(QEvent::TabletPress,{50,50},.6,Qt::LeftButton,Qt::LeftButton);
        send(QEvent::TabletMove,{55,50},.6,Qt::NoButton,Qt::LeftButton);
        const auto position=indicator->position(),worldPosition=canvas->eraserPosition();
        send(QEvent::TabletRelease,{90,90},0,Qt::LeftButton,Qt::NoButton);
        QVERIFY(!indicator->isVisible());QCOMPARE(indicator->position(),position);QCOMPARE(canvas->eraserPosition(),worldPosition);
        const auto untouched=findObject(*controller.page(),distant.id);QVERIFY(untouched);QVERIFY(hitTest(*untouched,{82,80},0));
        QTabletEvent leave(QEvent::TabletLeaveProximity,&eraser,{0,0},{0,0},0,0,0,0,0,0,Qt::NoModifier,Qt::NoButton,Qt::NoButton);QCoreApplication::sendEvent(QGuiApplication::instance(),&leave);
        QCOMPARE(canvas->tool(),QString("marker"));QVERIFY(!indicator->isVisible());QCOMPARE(indicator->position(),position);
        QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
    }
    void eraserReleaseHidesBeforePositionChanges(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("eraser");
        const auto send=[&](QEvent::Type type,QPointF world){const auto p=canvas.screenPoint(world);QMouseEvent event(type,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseMove)canvas.mouseMoveEvent(&event);else canvas.mouseReleaseEvent(&event);};
        send(QEvent::MouseButtonPress,{50,50});for(int i=0;i<100;++i)send(QEvent::MouseMove,{50+i*.1,50});QVERIFY(canvas.eraserVisible());
        bool visibleDuringRelease=false;connect(&canvas,&CanvasItem::selectionChanged,&canvas,[&]{visibleDuringRelease|=canvas.eraserVisible();});
        send(QEvent::MouseButtonRelease,{0,0});QVERIFY(!visibleDuringRelease);QVERIFY(!canvas.eraserVisible());QVERIFY(controller.shutdown());
    }
    void segmentAnglesSnapAndPatternSettingsUndo(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        ShapeObject line;line.id=newId();line.kind=ShapeKind::Line;line.vertices={{50,100},{100,100}};controller.addShape(line);
        InspectableCanvas canvas;canvas.setWidth(1200);canvas.setHeight(1000);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("select");
        const auto send=[&](QEvent::Type type,QPointF world,Qt::KeyboardModifiers modifiers=Qt::NoModifier){const auto p=canvas.screenPoint(world);QMouseEvent event(type,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,modifiers);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseMove)canvas.mouseMoveEvent(&event);else canvas.mouseReleaseEvent(&event);};
        send(QEvent::MouseButtonPress,{75,100});QCOMPARE(canvas.segmentGuide()["angle"].toDouble(),0.);send(QEvent::MouseButtonRelease,{75,100});QVERIFY(canvas.segmentGuide().isEmpty());
        const double radians=22*std::numbers::pi/180;const QPointF target(50+50*std::cos(radians),100-50*std::sin(radians));
        send(QEvent::MouseButtonPress,{100,100});send(QEvent::MouseMove,target,Qt::ControlModifier);QVERIFY(std::abs(canvas.segmentGuide()["angle"].toDouble()-15)<1e-8);send(QEvent::MouseButtonRelease,target,Qt::ControlModifier);QVERIFY(canvas.segmentGuide().isEmpty());
        const auto angle=[&]{const auto delta=controller.page()->shapes.front().vertices[1]-controller.page()->shapes.front().vertices[0];return std::atan2(-delta.y,delta.x)*180/std::numbers::pi;};
        QVERIFY(std::abs(angle()-15)<1e-8);controller.undo();QVERIFY(std::abs(angle())<1e-8);controller.redo();QVERIFY(std::abs(angle()-15)<1e-8);
        auto rotateHandle=QVariantMap{};for(const auto& handle:canvas.selectionHandles())if(handle.toMap()["type"].toString()=="rotate")rotateHandle=handle.toMap();QVERIFY(!rotateHandle.isEmpty());
        const auto shape=controller.page()->shapes.front();const auto center=bounds(CanvasObject(shape)).center();const QPointF pivot(center.x,center.y);const auto screenOrigin=canvas.screenPoint({0,0});const double scale=canvas.screenPoint({1,0}).x()-screenOrigin.x();const auto pointer=(QPointF(rotateHandle["x"].toDouble(),rotateHandle["y"].toDouble())-screenOrigin)/scale;
        const double turn=-17*std::numbers::pi/180;const auto offset=pointer-pivot;const QPointF rotated=pivot+QPointF(offset.x()*std::cos(turn)-offset.y()*std::sin(turn),offset.x()*std::sin(turn)+offset.y()*std::cos(turn));
        send(QEvent::MouseButtonPress,pointer);send(QEvent::MouseMove,rotated,Qt::ControlModifier);QVERIFY(std::abs(canvas.segmentGuide()["angle"].toDouble()-30)<1e-8);send(QEvent::MouseButtonRelease,rotated,Qt::ControlModifier);QVERIFY(std::abs(angle()-30)<1e-8);
        canvas.setSelectedPattern(1);canvas.setSelectedDashLength(2.25);canvas.setSelectedGapLength(.45);QCOMPARE(controller.page()->shapes.front().style.dashLengthMm,2.25);QCOMPARE(controller.page()->shapes.front().style.gapLengthMm,.45);controller.undo();QCOMPARE(controller.page()->shapes.front().style.gapLengthMm,PenStyle{}.gapLengthMm);controller.redo();QCOMPARE(canvas.selectedGapLength(),.45);
        canvas.setSelectedPattern(2);canvas.setSelectedDotSpacing(.6);QCOMPARE(controller.page()->shapes.front().style.dotSpacingMm,.6);QVERIFY(PenStyle{}.dashLengthMm<3);QVERIFY(PenStyle{}.dotSpacingMm<2.5);QVERIFY(controller.shutdown());
    }
    void penShortcutPreservesActiveInk(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();controller.setRecognitionEnabled(false);
        QQmlApplicationEngine engine;engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);
        const auto screen=[&](QPointF p){return canvas->mapToScene(canvas->screenPoint(p)).toPoint();};
        const std::vector<std::pair<int,QString>> shortcuts{{Qt::Key_P,"pen"},{Qt::Key_M,"marker"},{Qt::Key_E,"eraser"},{Qt::Key_V,"select"},{Qt::Key_T,"text"},{Qt::Key_H,"hand"}};
        for(const auto& tool:{QString("pen"),QString("marker")})for(const auto& [key,target]:shortcuts){
            canvas->setTool(tool);canvas->forceActiveFocus();const auto count=controller.page()->strokes.size();
            QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,screen({30,40}));QTest::mouseMove(window,screen({50,50}),0);QVERIFY(canvas->drawing());QTest::keyPress(window,Qt::Key(key));
            QCOMPARE(canvas->tool(),target);if(tool==target)QVERIFY(canvas->drawing());else{QVERIFY(!canvas->drawing());QCOMPARE(controller.page()->strokes.size(),count+1);QCOMPARE(controller.page()->strokes.back().marker,tool=="marker");}
            QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,screen({70,40}),0);QCOMPARE(controller.page()->strokes.size(),count+1);QCOMPARE(controller.page()->strokes.back().marker,tool=="marker");QVERIFY(controller.page()->strokes.back().samples.size()>=2);
            QTest::keyRelease(window,Qt::Key(key));
            controller.undo();QCOMPARE(controller.page()->strokes.size(),count);controller.redo();QCOMPARE(controller.page()->strokes.size(),count+1);
        }
        QVERIFY(controller.shutdown());
    }
    void manyMarkersRefineAsynchronouslyAndIgnoreStaleResults(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();auto background=controller.background();background["gridType"]=int(GridType::None);controller.setBackground(background);
        std::vector<std::string> ids;
        for(int n=0;n<32;++n){StrokeObject marker;marker.id=newId();marker.marker=true;marker.style.rgba=0xff000059;marker.style.minWidthMm=marker.style.maxWidthMm=4;for(int i=0;i<4000;++i)marker.samples.push_back({{30+140.*i/3999,40+n*6.+std::sin(i*.008)},1});ids.push_back(marker.id);controller.addStroke(marker);}
        QQuickWindow window;window.resize(1000,700);auto* canvas=new ZoomInspectableCanvas(window.contentItem());canvas->setWidth(1000);canvas->setHeight(700);canvas->setController(&controller);canvas->fitPage();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));QVERIFY(!window.grabWindow().isNull());const auto before=canvas->textures;QVERIFY(before.size()>32);canvas->maxSyncNs=0;
        for(int i=0;i<4;++i){canvas->zoomBy(1.4);QVERIFY(!window.grabWindow().isNull());}
        QTest::qWait(180);QVERIFY(!window.grabWindow().isNull());
        // Undo while refinement may still be running. A worker owns its data;
        // its eventual result must never resurrect the removed marker.
        controller.undo();QCOMPARE(controller.page()->strokes.size(),std::size_t(31));
        QTRY_VERIFY_WITH_TIMEOUT((window.grabWindow(),canvas->textures!=before),5000);
        QTest::qWait(200);QVERIFY(!window.grabWindow().isNull());QVERIFY(!findObject(*controller.page(),ids.back()));
        qInfo()<<"32 markers / 128,000 samples; maximum refinement CPU scene synchronization:"<<canvas->maxSyncNs/1000000.<<"ms";
        controller.redo();QCOMPARE(controller.page()->strokes.size(),std::size_t(32));canvas->fitPage();QVERIFY(!window.grabWindow().isNull());QVERIFY(findObject(*controller.page(),ids.back()));window.hide();delete canvas;QVERIFY(controller.shutdown());
    }
    void largeMixedSelectionReusesGeometryDuringResizeAndCancel(){
        QTemporaryDir directory;Project project{newId(),"Large selection","created","updated",{}};Page page;page.id=newId();page.size=PageSize::a4();
        for(int i=0;i<250;++i){
            StrokeObject stroke;stroke.id=newId();stroke.style.minWidthMm=.15;stroke.style.maxWidthMm=.4;
            for(int j=0;j<512;++j){const double x=10+(i%10)*18+j*.025,y=10+(i/10)*9+std::sin(j*.08)*1.5;stroke.samples.push_back({{x,y},.4+.2*std::sin(j*.03)});}
            page.strokes.push_back(std::move(stroke));
        }
        for(int i=0;i<40;++i){ShapeObject shape;shape.id=newId();shape.kind=ShapeKind::Circle;shape.center={15+(i%10)*18.,245+(i/10)*10.};shape.radiusX=shape.radiusY=2;page.shapes.push_back(shape);}
        project.pages.push_back(page);const auto path=directory.filePath("selection.scalar");QVERIFY(ProjectStore::save(path,project).isEmpty());
        AppController controller(nullptr,directory.filePath("library"));controller.openPath(path);QTRY_VERIFY(!controller.loading());
        InspectableCanvas canvas;canvas.setWidth(1200);canvas.setHeight(1000);canvas.setController(&controller);canvas.fitPage();canvas.setTool("select");
        const auto send=[&](QEvent::Type type,QPointF point){QMouseEvent event(type,point,point,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseMove)canvas.mouseMoveEvent(&event);else canvas.mouseReleaseEvent(&event);};
        send(QEvent::MouseButtonPress,canvas.screenPoint({1,1}));send(QEvent::MouseMove,canvas.screenPoint({209,296}));send(QEvent::MouseButtonRelease,canvas.screenPoint({209,296}));QCOMPARE(canvas.selectedCount(),290);
        std::unique_ptr<QSGNode> scene(canvas.updatePaintNode(nullptr,nullptr));auto* clip=scene->firstChild()->nextSibling();std::vector<QSGNode*> originalNodes;for(auto* node=clip->firstChild();node;node=node->nextSibling())originalNodes.push_back(node);QCOMPARE(originalNodes.size(),std::size_t(290));
        const auto frame=canvas.selectionFrame();const QPointF anchor=frame.topLeft();const auto diagonal=frame.bottomRight()-anchor;
        QElapsedTimer reference;reference.start();std::size_t referenceVertices=0;
        for(const auto& stroke:page.strokes){const auto resized=transformed(CanvasObject(stroke),{10,10},{},1.2,1.2);referenceVertices+=strokeDisplayMesh(std::get<StrokeObject>(resized)).size();}
        const auto referenceMs=reference.nsecsElapsed()/1000000.;QVERIFY(referenceVertices>0);
        send(QEvent::MouseButtonPress,frame.bottomRight());QElapsedTimer timer;qint64 worst=0;
        for(int step=1;step<=24;++step){
            timer.start();send(QEvent::MouseMove,anchor+diagonal*(1+step*.015));
            QCOMPARE(canvas.selectionName(),QString("290 objetos"));QCOMPARE(canvas.selectionHandles().size(),5);QVERIFY(canvas.selectionRect().isValid());canvas.selectedWidth();canvas.selectedPattern();canvas.selectedFill();canvas.segmentGuide();
            scene.reset(canvas.updatePaintNode(scene.release(),nullptr));worst=std::max(worst,timer.nsecsElapsed());
            std::size_t index=0;for(auto* node=clip->firstChild();node;node=node->nextSibling()){
                auto* transform=dynamic_cast<QSGTransformNode*>(node);QVERIFY(transform);QCOMPARE(transform->firstChild(),originalNodes[index++]);
            }QCOMPARE(index,originalNodes.size());
            QCOMPARE(controller.page()->strokes.front().samples[100].position,page.strokes.front().samples[100].position);
        }
        send(QEvent::MouseButtonRelease,anchor+diagonal*1.36);scene.reset(canvas.updatePaintNode(scene.release(),nullptr));
        const auto originalLength=length(page.strokes.front().samples.back().position-page.strokes.front().samples.front().position),resizedLength=length(controller.page()->strokes.front().samples.back().position-controller.page()->strokes.front().samples.front().position);
        QVERIFY(std::abs(resizedLength/originalLength-1.36)<1e-8);QCOMPARE(controller.page()->strokes.front().style.maxWidthMm,page.strokes.front().style.maxWidthMm);
        const auto resizedPosition=controller.page()->strokes.front().samples[100].position;
        const auto currentFrame=canvas.selectionFrame();send(QEvent::MouseButtonPress,currentFrame.bottomRight());send(QEvent::MouseMove,currentFrame.center());scene.reset(canvas.updatePaintNode(scene.release(),nullptr));
        QKeyEvent cancel(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);canvas.keyPressEvent(&cancel);scene.reset(canvas.updatePaintNode(scene.release(),nullptr));
        QCOMPARE(controller.page()->strokes.front().samples[100].position,resizedPosition);
        controller.undo();const auto undone=findObject(*controller.page(),page.strokes.front().id);QVERIFY(undone);QCOMPARE(std::get<StrokeObject>(*undone).samples[100].position,page.strokes.front().samples[100].position);QCOMPARE(controller.page()->shapes.front().radiusX,page.shapes.front().radiusX);
        controller.redo();const auto redone=findObject(*controller.page(),page.strokes.front().id);QVERIFY(redone);QCOMPARE(std::get<StrokeObject>(*redone).samples[100].position,resizedPosition);
        qInfo("290 objects / 128000 samples: reference stroke mesh rebuild %.2f ms; worst cached drag and scene sync %.2f ms",referenceMs,worst/1000000.);
        QVERIFY(controller.shutdown());
    }
    void rotationControlSnapsEveryObjectType_data(){
        QTest::addColumn<QString>("kind");
        for(const auto* kind:{"rectangle","ellipse","line","stroke","image","text"})QTest::newRow(kind)<<QString(kind);
    }
    void rotationControlSnapsEveryObjectType(){
        QFETCH(QString,kind);QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        CanvasObject object;const std::vector<Point> corners{{50,80},{90,80},{90,100},{50,100}};
        if(kind=="image"){QImage bitmap(40,20,QImage::Format_ARGB32);bitmap.fill(Qt::blue);auto image=encodeImage(bitmap,{70,90},PageSize{});QVERIFY(image.error.isEmpty());image.object.corners=corners;object=image.object;controller.cacheImage(image.object.id,bitmap);}
        else if(kind=="text"){TextObject text;text.id=newId();text.source="Rotation";text.fontFamily="Lobster Two";text.corners=corners;object=text;}
        else if(kind=="stroke"){StrokeObject stroke;stroke.id=newId();stroke.samples={{{50,80},1},{{90,100},1}};object=stroke;}
        else {ShapeObject shape;shape.id=newId();shape.fillOpacity=1;
            if(kind=="ellipse"){shape.kind=ShapeKind::Ellipse;shape.center={70,90};shape.radiusX=20;shape.radiusY=10;}
            else if(kind=="line"){shape.kind=ShapeKind::Line;shape.vertices={{50,90},{90,90}};}
            else {shape.kind=ShapeKind::Rectangle;shape.vertices=corners;}object=shape;}
        object=transformed(object,{70,90},{},1,1,7*std::numbers::pi/180);
        controller.changeObjects({{{},object}},CommandKind::AddObject);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(800);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("select");
        const auto send=[&](QEvent::Type type,QPointF p,Qt::KeyboardModifiers mods=Qt::NoModifier){QMouseEvent event(type,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,mods);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseMove)canvas.mouseMoveEvent(&event);else canvas.mouseReleaseEvent(&event);};
        const auto pivot=canvas.screenPoint({70,90});send(QEvent::MouseButtonPress,pivot);send(QEvent::MouseButtonRelease,pivot);QCOMPARE(canvas.selectedCount(),1);
        const auto rotateHandle=[&]{for(const auto& value:canvas.selectionHandles()){const auto h=value.toMap();if(h["type"].toString()=="rotate")return QPointF(h["x"].toDouble(),h["y"].toDouble());}return QPointF{};};
        const auto initial=canvas.selectionRotation();const auto start=rotateHandle();QVERIFY(!start.isNull());const auto d=start-pivot;const double angle=17*std::numbers::pi/180;
        const auto target=pivot+QPointF(d.x()*std::cos(angle)-d.y()*std::sin(angle),d.x()*std::sin(angle)+d.y()*std::cos(angle));
        send(QEvent::MouseButtonPress,start);send(QEvent::MouseMove,target);QVERIFY(std::abs(canvas.selectionRotation()-initial-17)<1e-6);
        const auto snapped=std::round((initial+17)/15)*15;
        QKeyEvent controlDown(QEvent::KeyPress,Qt::Key_Control,Qt::ControlModifier);canvas.keyPressEvent(&controlDown);QVERIFY(std::abs(canvas.selectionRotation()-snapped)<1e-6);
        QKeyEvent controlUp(QEvent::KeyRelease,Qt::Key_Control,Qt::NoModifier);canvas.keyReleaseEvent(&controlUp);QVERIFY(std::abs(canvas.selectionRotation()-initial-17)<1e-6);
        canvas.keyPressEvent(&controlDown);send(QEvent::MouseButtonRelease,target,Qt::ControlModifier);QVERIFY(std::abs(canvas.selectionRotation()-snapped)<1e-6);
        controller.undo();QVERIFY(std::abs(canvas.selectionRotation()-initial)<1e-6);controller.redo();QVERIFY(std::abs(canvas.selectionRotation()-snapped)<1e-6);controller.undo();
        // Ctrl may change an already rotated object even without a pointer move.
        const auto stationary=rotateHandle();send(QEvent::MouseButtonPress,stationary);canvas.keyPressEvent(&controlDown);send(QEvent::MouseButtonRelease,stationary,Qt::ControlModifier);
        QVERIFY(std::abs(canvas.selectionRotation()-std::round(initial/15)*15)<1e-6);
        if(std::abs(initial)>1e-6){controller.undo();QVERIFY(std::abs(canvas.selectionRotation()-initial)<1e-6);}
        QVERIFY(controller.shutdown());
    }
    void groupRotationControlPreservesRelativeGeometry(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        ShapeObject first;first.id=newId();first.kind=ShapeKind::Line;first.vertices={{40,80},{80,90}};auto second=first;second.id=newId();second.vertices={{40,130},{80,150}};controller.addShape(first);controller.addShape(second);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(800);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("select");
        const auto send=[&](QEvent::Type type,QPointF p,Qt::KeyboardModifiers mods=Qt::NoModifier){QMouseEvent event(type,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,mods);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseMove)canvas.mouseMoveEvent(&event);else canvas.mouseReleaseEvent(&event);};
        for(const auto& [point,mods]:std::vector<std::pair<QPointF,Qt::KeyboardModifiers>>{{{60,85},Qt::NoModifier},{{60,140},Qt::ShiftModifier}}){const auto p=canvas.screenPoint(point);send(QEvent::MouseButtonPress,p,mods);send(QEvent::MouseButtonRelease,p,mods);}QCOMPARE(canvas.selectedCount(),2);
        QPointF handle;for(const auto& value:canvas.selectionHandles()){const auto h=value.toMap();if(h["type"].toString()=="rotate")handle={h["x"].toDouble(),h["y"].toDouble()};}QVERIFY(!handle.isNull());
        const auto pivot=canvas.selectionFrame().center(),delta=handle-pivot;const double turn=22*std::numbers::pi/180;
        const auto target=pivot+QPointF(delta.x()*std::cos(turn)-delta.y()*std::sin(turn),delta.x()*std::sin(turn)+delta.y()*std::cos(turn));
        send(QEvent::MouseButtonPress,handle);send(QEvent::MouseMove,target,Qt::ControlModifier);QVERIFY(std::abs(canvas.selectionRotation()-15)<1e-6);send(QEvent::MouseButtonRelease,target,Qt::ControlModifier);
        const auto rotation=[](const ShapeObject& shape){const auto d=shape.vertices[1]-shape.vertices[0];return std::atan2(d.y,d.x);};
        const auto& a=controller.page()->shapes[0];const auto& b=controller.page()->shapes[1];
        QVERIFY(std::abs(rotation(a)-rotation(first)-std::numbers::pi/12)<1e-8);QVERIFY(std::abs(rotation(b)-rotation(second)-std::numbers::pi/12)<1e-8);
        QVERIFY(std::abs(length(a.vertices[0]-b.vertices[0])-length(first.vertices[0]-second.vertices[0]))<1e-8);
        controller.undo();const auto restored=findObject(*controller.page(),first.id);QVERIFY(restored);QVERIFY(std::get<ShapeObject>(*restored).vertices==first.vertices);controller.redo();QVERIFY(std::abs(canvas.selectionRotation()-15)<1e-6);QVERIFY(controller.shutdown());
    }
    void selectionFramesRotateAndTextResizeReflows(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        TextObject text;text.id=newId();text.source="A sentence with enough words to wrap onto several lines when the text box becomes narrow.";text.fontFamily="Lobster Two";text.boxWidthMm=80;text.corners={{50,80},{130,80},{130,100},{50,100}};
        const auto prepared=prepareText(text);QVERIFY(prepared.error.isEmpty());text=prepared.object;controller.cacheTextVisual(text.id,{prepared.image,prepared.geometry,prepared.error,prepared.naturalSize});controller.changeObjects({{{},CanvasObject(text)}},CommandKind::AddObject);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(800);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("select");
        const auto send=[&](QEvent::Type type,QPointF screen,Qt::KeyboardModifiers modifiers=Qt::NoModifier){QMouseEvent event(type,screen,screen,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,modifiers);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseMove)canvas.mouseMoveEvent(&event);else canvas.mouseReleaseEvent(&event);};
        const auto click=[&](Point p,Qt::KeyboardModifiers modifiers=Qt::NoModifier){const auto s=canvas.screenPoint({p.x,p.y});send(QEvent::MouseButtonPress,s,modifiers);send(QEvent::MouseButtonRelease,s,modifiers);};
        const auto handle=[&](const QString& type){for(const auto& value:canvas.selectionHandles()){const auto h=value.toMap();if(h["type"].toString()==type)return QPointF(h["x"].toDouble(),h["y"].toDouble());}return QPointF{};};
        click(text.corners[0]+Point{5,5});QCOMPARE(canvas.selectedCount(),1);
        const auto frame=canvas.selectionFrame();const auto center=frame.center(),rotate=handle("rotate");const auto delta=rotate-center;const QPointF rotated=center+QPointF(-delta.y(),delta.x());
        send(QEvent::MouseButtonPress,rotate);send(QEvent::MouseMove,rotated);QVERIFY(std::abs(canvas.selectionRotation()-90)<1e-6);send(QEvent::MouseButtonRelease,rotated);
        const auto rotatedText=controller.page()->texts[0];QVERIFY(std::abs(canvas.selectionRotation()-90)<1e-6);
        const auto frameOrigin=canvas.selectionFrame().topLeft();const auto resize=handle("resize");
        const auto bottomRight=frameOrigin+QPointF(-canvas.selectionFrame().height(),canvas.selectionFrame().width());QVERIFY(QLineF(resize,bottomRight).length()<1e-6);
        QHoverEvent hover(QEvent::HoverMove,resize,resize,resize,Qt::NoModifier);canvas.hoverMoveEvent(&hover);QCOMPARE(canvas.cursor().shape(),Qt::SizeBDiagCursor);
        const auto target=frameOrigin+(resize-frameOrigin)/2;
        send(QEvent::MouseButtonPress,resize);QCOMPARE(canvas.cursor().shape(),Qt::SizeBDiagCursor);send(QEvent::MouseMove,target);QCOMPARE(canvas.cursor().shape(),Qt::SizeBDiagCursor);send(QEvent::MouseButtonRelease,target);QCOMPARE(canvas.cursor().shape(),Qt::ArrowCursor);
        const auto resized=controller.page()->texts[0];QCOMPARE(resized.fontSizePt,text.fontSizePt);QVERIFY(resized.boxWidthMm<text.boxWidthMm*.6);
        QVERIFY(length(resized.corners[3]-resized.corners[0])>length(rotatedText.corners[3]-rotatedText.corners[0]));
        const auto natural=textNaturalSize(resized);QVERIFY(std::abs(length(resized.corners[1]-resized.corners[0])/natural.width()-1)<1e-6);
        QVERIFY(length(resized.corners[0]-rotatedText.corners[0])<1e-6);
        QVERIFY(resized.boxHeightMm>=5);
        const auto heightResize=handle("resize");const auto taller=heightResize+QPointF(-canvas.selectionFrame().height(),0);
        send(QEvent::MouseButtonPress,heightResize);send(QEvent::MouseMove,taller);send(QEvent::MouseButtonRelease,taller);
        const auto expanded=controller.page()->texts[0];QCOMPARE(expanded.fontSizePt,text.fontSizePt);QVERIFY(std::abs(expanded.boxWidthMm-resized.boxWidthMm)<1e-6);QVERIFY(expanded.boxHeightMm>resized.boxHeightMm);
        controller.undo();
        controller.undo();QCOMPARE(controller.page()->texts[0].boxWidthMm,text.boxWidthMm);QVERIFY(std::abs(canvas.selectionRotation()-90)<1e-6);
        controller.undo();QVERIFY(std::abs(canvas.selectionRotation())<1e-6);controller.redo();QVERIFY(std::abs(canvas.selectionRotation()-90)<1e-6);
        canvas.setTool("pen");canvas.setTool("select");
        StrokeObject first;first.id=newId();first.samples={{{40,180},1},{{70,180},1}};auto second=first;second.id=newId();second.samples={{{40,210},1},{{70,210},1}};controller.addStroke(first);controller.addStroke(second);
        click({50,180});click({50,210},Qt::ShiftModifier);QCOMPARE(canvas.selectedCount(),2);
        const auto group=canvas.selectionFrame();const auto groupRotate=handle("rotate"),groupDelta=groupRotate-group.center();const auto groupTarget=group.center()+QPointF(-groupDelta.y(),groupDelta.x());
        send(QEvent::MouseButtonPress,groupRotate);send(QEvent::MouseMove,groupTarget);send(QEvent::MouseButtonRelease,groupTarget);QVERIFY(std::abs(canvas.selectionRotation()-90)<1e-6);
        const auto groupResize=handle("resize");const auto doubleSize=canvas.selectionFrame().topLeft()+(groupResize-canvas.selectionFrame().topLeft())*2;
        send(QEvent::MouseButtonPress,groupResize);send(QEvent::MouseMove,doubleSize);send(QEvent::MouseButtonRelease,doubleSize);
        const auto& stroke=controller.page()->strokes[0];QVERIFY(std::abs(length(stroke.samples.back().position-stroke.samples.front().position)-60)<1e-6);
        controller.undo();controller.undo();QVERIFY(std::abs(canvas.selectionRotation())<1e-6);controller.redo();QVERIFY(std::abs(canvas.selectionRotation()-90)<1e-6);QVERIFY(controller.shutdown());
    }
    void constructionRecordingReplaysCanvasAndExports(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();QTRY_VERIFY(!controller.busy());
        auto* recorder=qobject_cast<ConstructionRecorder*>(controller.constructionRecorder());QVERIFY(recorder);
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* button=findVisualItem(window->contentItem(),"recordConstructionButton");QVERIFY(button);QVERIFY(QMetaObject::invokeMethod(button,"clicked"));QVERIFY(recorder->recording());
        auto* timeline=findVisualItem(window->contentItem(),"constructionTimeline");QVERIFY(timeline);QVERIFY(timeline->isVisible());
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);
        StrokeObject stroke;stroke.id=newId();stroke.samples={{{20,20},1},{{80,60},1}};controller.addStroke(stroke);
        ShapeObject circle;circle.id=newId();circle.kind=ShapeKind::Circle;circle.center={70,90};circle.radiusX=circle.radiusY=20;controller.addShape(circle);
        auto* stopButton=findVisualItem(timeline,"stopConstructionButton");QVERIFY(stopButton&&stopButton->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(stopButton,"clicked"));QVERIFY(!recorder->recording());QTRY_VERIFY_WITH_TIMEOUT(!recorder->pending(),30000);QVERIFY2(recorder->error().isEmpty(),qPrintable(recorder->error()));QCOMPARE(recorder->count(),3);
        controller.save();QTRY_VERIFY(!controller.busy());QTRY_VERIFY(!controller.dirty());
        recorder->seek(0);QVERIFY(controller.constructionPlayback());QVERIFY(!canvas->isEnabled());QVERIFY(controller.page()->strokes.empty());QVERIFY(controller.page()->shapes.empty());QVERIFY(!controller.dirty());
        recorder->seek(1);QCOMPARE(controller.page()->strokes.size(),std::size_t(1));QVERIFY(controller.page()->shapes.empty());
        recorder->seek(2);QCOMPARE(controller.page()->shapes.size(),std::size_t(1));controller.undo();QCOMPARE(controller.page()->shapes.size(),std::size_t(1));
        recorder->seek(1);QCoreApplication::processEvents();
        auto* slider=findVisualItem(window->contentItem(),"constructionTimelineSlider");QVERIFY(slider);
        const auto point=[slider](double f){return slider->mapToScene({slider->width()*f,slider->height()/2}).toPoint();};
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,point(.5));
        QTest::mouseMove(window,point(.75));
        QTRY_VERIFY(recorder->playhead()>1.4&&recorder->playhead()<1.6);
        QCOMPARE(controller.page()->strokes.size(),std::size_t(2));
        const auto longer=controller.page()->strokes.back().samples.size();
        QTest::mouseMove(window,point(.63));
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,point(.63));
        QCOMPARE(controller.page()->strokes.size(),std::size_t(2));
        QVERIFY(controller.page()->strokes.back().samples.size()<longer);
        const double released=recorder->playhead();
        QVERIFY(released>1&&released<1.4);
        recorder->togglePlayback();QVERIFY(recorder->playing());
        QTRY_VERIFY(recorder->playhead()>released);
        QTRY_VERIFY_WITH_TIMEOUT(controller.page()->strokes.size()==2 && controller.page()->shapes.empty(),550);
        const auto& outline=controller.page()->strokes.back();
        QVERIFY(outline.samples.size()>1);
        QVERIFY(length(outline.samples.back().position-outline.samples.front().position)>0.01);
        QTRY_COMPARE_WITH_TIMEOUT(recorder->position(),2,3000);QTRY_VERIFY(!recorder->playing());
        recorder->closePreview();QVERIFY(!controller.constructionPlayback());QVERIFY(canvas->isEnabled());QCOMPARE(controller.page()->shapes.size(),std::size_t(1));QVERIFY(!controller.dirty());
        controller.undo();QVERIFY(controller.page()->shapes.empty());controller.redo();QCOMPARE(controller.page()->shapes.size(),std::size_t(1));QCOMPARE(recorder->count(),3);
        recorder->seek(1);QCoreApplication::processEvents();
        auto* playhead=findVisualItem(window->contentItem(),"constructionPlayhead");QVERIFY(playhead);QVERIFY(playhead->width()<16);
        QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,playhead->mapToScene({playhead->width()/2,playhead->height()/2}).toPoint());
        auto* menu=window->findChild<QObject*>("constructionStepMenu");QVERIFY(menu);QTRY_VERIFY(menu->property("opened").toBool());
        auto* remove=findVisualItem(window->contentItem(),"deleteConstructionStep");QVERIFY(remove);QVERIFY(QMetaObject::invokeMethod(remove,"clicked"));
        QCOMPARE(recorder->count(),2);QCOMPARE(controller.page()->shapes.size(),std::size_t(1));
        recorder->seek(0);QVERIFY(controller.page()->strokes.empty());recorder->seek(1);QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        if(!recorder->encoderAvailable()){
            recorder->exportAnimation(QUrl::fromLocalFile(directory.filePath("construction.gif")),"gif");
            auto* installer=window->findChild<QObject*>("constructionEncoderDialog");QVERIFY(installer);
            QTRY_VERIFY(installer->property("opened").toBool());
            auto* install=findVisualItem(window->contentItem(),"installConstructionEncoderButton");QVERIFY(install&&install->isEnabled());
            QVERIFY(recorder->error().isEmpty());
            recorder->cancelEncoderInstall();QVERIFY(QMetaObject::invokeMethod(installer,"close"));
        }
        if(recorder->encoderAvailable())for(const QString format:{QString("gif"),QString("mp4")}){
            auto* exportButton=findVisualItem(timeline,"constructionExportButton");QVERIFY(exportButton&&exportButton->isEnabled());
            const auto width=exportButton->width();
            const auto path=directory.filePath("construction."+format);recorder->exportAnimation(QUrl::fromLocalFile(path),format);
            QVERIFY(!exportButton->isEnabled());QVERIFY(exportButton->property("busy").toBool());
            QTRY_VERIFY_WITH_TIMEOUT(!recorder->exporting(),60000);QVERIFY2(recorder->error().isEmpty(),qPrintable(recorder->error()));QVERIFY(QFileInfo(path).size()>100);
            QTRY_VERIFY(exportButton->property("success").toBool());QVERIFY(exportButton->isEnabled());
            QCOMPARE(exportButton->width(),width);
            QTRY_VERIFY_WITH_TIMEOUT(!exportButton->property("success").toBool(),2000);
            if(format=="gif"){
                QImageReader reader(path);QVERIFY(reader.supportsAnimation());QVERIFY(reader.imageCount()>2);
                const auto first=reader.read();
                const auto intermediate=reader.read();
                QImage last=intermediate;
                while(reader.canRead())last=reader.read();
                QVERIFY(!first.isNull()&&!intermediate.isNull()&&!last.isNull());
                QVERIFY(intermediate!=first&&intermediate!=last);
            }
        }
        recorder->clear();QCOMPARE(recorder->count(),0);QVERIFY(!controller.constructionPlayback());QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
    }
    void compassLiveMeshAfterLongFreehandStaysOnArc(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();controller.setRecognitionEnabled(false);controller.setSessionCompassMarkCenter(false);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(800);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("pen");
        const auto send=[&](QEvent::Type type,QPointF p){QMouseEvent event(type,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseMove)canvas.mouseMoveEvent(&event);else canvas.mouseReleaseEvent(&event);};
        const auto start=canvas.screenPoint({20,20});send(QEvent::MouseButtonPress,start);
        for(int i=1;i<=600;++i)send(QEvent::MouseMove,canvas.screenPoint({20+i*.2,20+5*std::sin(i*.1)}));
        send(QEvent::MouseButtonRelease,canvas.screenPoint({140,20}));QCOMPARE(controller.page()->strokes.size(),std::size_t(1));QVERIFY(controller.page()->strokes[0].samples.size()>128);
        QSGNode* scene=canvas.updatePaintNode(nullptr,nullptr);
        canvas.setTool("compass");canvas.setCompassRadius(25);const auto g=canvas.compassGeometry();
        const QPointF center(g["cx"].toDouble(),g["cy"].toDouble()),handle(g["dx"].toDouble(),g["dy"].toDouble());
        const auto zero=canvas.screenPoint({0,0});const double scale=canvas.screenPoint({1,0}).x()-zero.x();const Point pivot{(center.x()-zero.x())/scale,(center.y()-zero.y())/scale};
        send(QEvent::MouseButtonPress,handle);QVERIFY(canvas.drawing());
        for(int step=0;step<=15;++step){
            const double angle=step*.025;const auto d=handle-center;const auto point=center+QPointF(d.x()*std::cos(angle)-d.y()*std::sin(angle),d.x()*std::sin(angle)+d.y()*std::cos(angle));
            if(step)send(QEvent::MouseMove,point);scene=canvas.updatePaintNode(scene,nullptr);
            auto* live=scene->firstChild()->nextSibling()->lastChild();QVERIFY(live);int vertices=0;
            std::vector<QSGNode*> nodes{live};bool onArc=true;
            while(!nodes.empty()){
                auto* child=nodes.back();nodes.pop_back();for(auto* next=child->firstChild();next;next=next->nextSibling())nodes.push_back(next);
                if(auto* node=dynamic_cast<QSGGeometryNode*>(child)){
                    const auto* mesh=node->geometry();const auto* points=mesh->vertexDataAsPoint2D();vertices+=mesh->vertexCount();
                    for(int i=0;i<mesh->vertexCount();++i){const double radius=length(Point{points[i].x,points[i].y}-pivot);onArc&=std::isfinite(radius)&&std::abs(radius-25)<1;}
                }
            }
            QVERIFY(onArc);
            QVERIFY(vertices>0);QVERIFY(vertices<10000);
            if(step==15)send(QEvent::MouseButtonRelease,point);
        }
        delete scene;QCOMPARE(controller.page()->strokes.size(),std::size_t(2));QVERIFY(controller.shutdown());
    }
    void predefinedShapesRequireDragging(){
        for(const auto tool:{QString("rectangle"),QString("circle"),QString("ellipse"),QString("triangle"),QString("line")})for(const bool tablet:{false,true})for(const double zoom:{.25,1.,4.}){
            QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
            InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(800);canvas.setController(&controller);canvas.restorePageView();canvas.setZoom(zoom);canvas.setTool(tool);
            QPointingDevice pen("Shape test pen",1,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,1);
            const auto send=[&](QEvent::Type type,QPointF position){
                if(tablet){
                    const auto tabletType=type==QEvent::MouseButtonPress?QEvent::TabletPress:type==QEvent::MouseMove?QEvent::TabletMove:QEvent::TabletRelease;
                    QTabletEvent event(tabletType,&pen,position,position,type==QEvent::MouseButtonRelease?0.:.7,0,0,0,0,0,Qt::NoModifier,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton);QCoreApplication::sendEvent(&canvas,&event);
                }else{
                    QMouseEvent event(type,position,position,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
                    if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseMove)canvas.mouseMoveEvent(&event);else canvas.mouseReleaseEvent(&event);
                }
            };
            const auto start=canvas.screenPoint({100,140});
            for(const auto delta:{QPointF(),QPointF(1,1)}){
                send(QEvent::MouseButtonPress,start);send(QEvent::MouseMove,start+delta);send(QEvent::MouseButtonRelease,start+delta);
                QVERIFY(controller.page()->shapes.empty());QVERIFY(controller.page()->strokes.empty());QVERIFY(!controller.canUndo());QVERIFY(!canvas.drawing());QCOMPARE(canvas.tool(),tool);
            }
            // A small intentional drag remains valid even when zoomed out.
            const auto end=start+QPointF(4,4);send(QEvent::MouseButtonPress,start);send(QEvent::MouseMove,end);send(QEvent::MouseButtonRelease,end);
            QCOMPARE(controller.page()->shapes.size(),std::size_t(1));QVERIFY(controller.page()->strokes.empty());QVERIFY(controller.canUndo());
            controller.undo();QVERIFY(controller.page()->shapes.empty());QVERIFY(!controller.canUndo());controller.redo();QCOMPARE(controller.page()->shapes.size(),std::size_t(1));QVERIFY(controller.shutdown());
        }
    }
    void predefinedShapesKeepInitialAnchor(){
        for(const auto tool:{QString("circle"),QString("ellipse"),QString("triangle"),QString("rectangle"),QString("line")})for(const auto delta:{Point{20,15},Point{-20,15},Point{20,-15},Point{-20,-15}}){
            QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(800);canvas.setController(&controller);canvas.restorePageView();canvas.setTool(tool);
            const Point start{100,140},end=start+delta;
            const auto send=[&](QEvent::Type type,Point p){const auto screen=canvas.screenPoint({p.x,p.y});QMouseEvent event(type,screen,screen,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseMove)canvas.mouseMoveEvent(&event);else canvas.mouseReleaseEvent(&event);};
            send(QEvent::MouseButtonPress,start);send(QEvent::MouseMove,start-delta);send(QEvent::MouseMove,end);send(QEvent::MouseButtonRelease,end);
            QCOMPARE(controller.page()->shapes.size(),std::size_t(1));const auto& shape=controller.page()->shapes.front();
            if(tool=="circle"||tool=="ellipse"){
                QVERIFY(length(shape.center-start)<1e-8);
                if(tool=="circle")QVERIFY(std::abs(shape.radiusX-length(delta))<1e-8);
                else {QVERIFY(std::abs(shape.radiusX-20)<1e-8);QVERIFY(std::abs(shape.radiusY-15)<1e-8);}
            }else QVERIFY(std::any_of(shape.vertices.begin(),shape.vertices.end(),[&](Point p){return length(p-start)<1e-8;}));
            QVERIFY(controller.shutdown());
        }
    }
    void contextualTextFormattingAndFourCornerResize(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();controller.setSessionLatexEnabled(false);
        controller.upsertText({},QPointF(80,100),{{"source","Example olá!"},{"fontSizePt",16},{"boxWidthMm",60},{"boxHeightMm",30},{"latexEnabled",false}});QTRY_VERIFY(!controller.textBusy());
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());window->resize(1800,1000);QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);canvas->setTool("select");canvas->selectText(QString::fromStdString(controller.page()->texts[0].id));QTest::mouseDClick(window,Qt::LeftButton,Qt::NoModifier,canvas->mapToScene(canvas->screenPoint({90,105})).toPoint());
        auto* editor=window->findChild<QObject*>("inlineTextEditor");QTRY_VERIFY(editor->property("active").toBool());QCOMPARE(canvas->tool(),QString("text"));QCoreApplication::processEvents();
        auto* controls=findVisualItem(window->contentItem(),"inlineTextControls");QVERIFY(controls);QVERIFY(controls->isVisible());QVERIFY(controls->mapToScene({0,0}).y()<80);
        auto* box=findVisualItem(window->contentItem(),"inlineTextBox");QVERIFY(box);
        const std::vector<std::pair<const char*,QPointF>> corners={{"inlineTextResizeTopLeft",{-20,-15}},{"inlineTextResizeTopRight",{20,-15}},{"inlineTextResizeBottomLeft",{-20,15}},{"inlineTextResizeHandle",{20,15}}};
        for(const auto& [name,delta]:corners){
            auto* handle=findVisualItem(window->contentItem(),name);QVERIFY(handle);const auto start=handle->mapToScene({handle->width()/2,handle->height()/2});
            const double w=editor->property("boxWidth").toDouble(),h=editor->property("boxHeight").toDouble();
            QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start.toPoint());QTest::mouseMove(window,(start+delta).toPoint());QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,(start+delta).toPoint());
            QVERIFY(editor->property("boxWidth").toDouble()>w);QVERIFY(editor->property("boxHeight").toDouble()>h);
        }
        auto* size=findVisualItem(window->contentItem(),"toolbarTextSize");QVERIFY(size);
        auto* indicator=size->property("indicator").value<QQuickItem*>();QVERIFY(indicator);
        auto* sizePopup=size->property("popup").value<QObject*>();QVERIFY(sizePopup);
        const auto sizeArrow=indicator->mapToScene({indicator->width()/2,indicator->height()/2}).toPoint();
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,sizeArrow);
        QTRY_VERIFY(sizePopup->property("opened").toBool());
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,sizeArrow);
        QTRY_VERIFY(!sizePopup->property("visible").toBool());
        size->setProperty("editText","24");QVERIFY(QMetaObject::invokeMethod(size,"accepted"));QCOMPARE(editor->property("draft").toMap()["fontSizePt"].toInt(),24);
        auto* spacing=findVisualItem(window->contentItem(),"toolbarTextLineSpacing");QVERIFY(spacing);QVERIFY(QMetaObject::invokeMethod(spacing,"activated",Q_ARG(int,3)));
        QCOMPARE(editor->property("draft").toMap()["lineSpacing"].toDouble(),2.);
        QVERIFY(spacing->property("editable").toBool());auto* spacingInput=findVisualItem(window->contentItem(),"toolbarTextLineSpacingInput");QVERIFY(spacingInput);spacingInput->forceActiveFocus();QTRY_VERIFY(spacingInput->hasActiveFocus());QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);for(const auto key:{Qt::Key_1,Qt::Key_Comma,Qt::Key_3,Qt::Key_5})QTest::keyClick(window,key);QTest::keyClick(window,Qt::Key_Return);QCOMPARE(editor->property("draft").toMap()["lineSpacing"].toDouble(),1.35);
        spacing->setProperty("editText","2.25");QVERIFY(QMetaObject::invokeMethod(spacing,"accepted"));QCOMPARE(editor->property("draft").toMap()["lineSpacing"].toDouble(),2.25);
        spacing->setProperty("editText","4");QVERIFY(QMetaObject::invokeMethod(spacing,"accepted"));QCOMPARE(editor->property("draft").toMap()["lineSpacing"].toDouble(),2.25);
        auto* source=findVisualItem(window->contentItem(),"textSource");QVERIFY(source);
        QPointingDevice pen("Text selection pen",982,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,
                           QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,1);
        const auto sendPen=[&](QEvent::Type type,QPointF position,double pressure=.7){
            QTabletEvent event(type,&pen,position,window->mapToGlobal(position.toPoint()),type==QEvent::TabletRelease?0.:pressure,
                               0,0,0,0,0,Qt::NoModifier,type==QEvent::TabletMove?Qt::NoButton:Qt::LeftButton,
                               type==QEvent::TabletRelease?Qt::NoButton:Qt::LeftButton);
            QCoreApplication::sendEvent(window,&event);
        };
        const auto tap=[&](QPointF point){
            sendPen(QEvent::TabletPress,point);
            sendPen(QEvent::TabletRelease,point);
        };
        const auto textPoint=canvas->mapToScene(canvas->screenPoint({90,105}));
        QVERIFY(QMetaObject::invokeMethod(editor,"cancel"));
        tap(textPoint);
        QVERIFY(!editor->property("active").toBool());
        tap(textPoint);
        QTRY_VERIFY(editor->property("active").toBool());
        QTRY_VERIFY(source->hasActiveFocus());
        QVERIFY(source->property("selectedText").toString().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(editor,"cancel"));
        canvas->setTool("text");
        tap(textPoint);
        QTRY_VERIFY(editor->property("active").toBool());
        QTRY_VERIFY(source->hasActiveFocus());
        QVERIFY(source->property("selectedText").toString().isEmpty());
        // Check a stationary pen contact inside the editor after opening it.
        tap(textPoint);
        QVERIFY(source->property("selectedText").toString().isEmpty());
        QRectF wordCharacter;
        QVERIFY(QMetaObject::invokeMethod(source,"positionToRectangle",Q_RETURN_ARG(QRectF,wordCharacter),Q_ARG(int,9)));
        const auto wordPoint=source->mapToScene(wordCharacter.center()).toPoint();
        QTest::mouseDClick(window,Qt::LeftButton,Qt::NoModifier,wordPoint);
        const auto mouseWord=source->property("selectedText").toString();
        QCOMPARE(mouseWord,QString::fromUtf8("olá"));
        tap(wordPoint);
        QVERIFY(source->property("selectedText").toString().isEmpty());
        tap(wordPoint+QPoint(1,0));
        QCOMPARE(source->property("selectedText").toString(),mouseWord);
        tap(wordPoint);
        QVERIFY(source->property("selectedText").toString().isEmpty());
        size=findVisualItem(window->contentItem(),"toolbarTextSize");QVERIFY(size);
        spacing=findVisualItem(window->contentItem(),"toolbarTextLineSpacing");QVERIFY(spacing);
        size->setProperty("editText","24");QVERIFY(QMetaObject::invokeMethod(size,"accepted"));
        spacing->setProperty("editText","2.25");QVERIFY(QMetaObject::invokeMethod(spacing,"accepted"));
        QRectF firstCharacter,lastCharacter;
        QVERIFY(QMetaObject::invokeMethod(source,"positionToRectangle",Q_RETURN_ARG(QRectF,firstCharacter),Q_ARG(int,1)));
        QVERIFY(QMetaObject::invokeMethod(source,"positionToRectangle",Q_RETURN_ARG(QRectF,lastCharacter),Q_ARG(int,7)));
        const auto start=source->mapToScene(firstCharacter.center());
        const auto end=source->mapToScene(lastCharacter.center());
        for(bool reverse : {false,true}){
            sendPen(QEvent::TabletPress,reverse ? end : start);
            const auto stale=source->mapToScene({2,2});
            QMouseEvent duplicatePress(QEvent::MouseButtonPress,stale,stale,window->mapToGlobal(stale.toPoint()),
                                       Qt::LeftButton,Qt::LeftButton,Qt::NoModifier,Qt::MouseEventSynthesizedBySystem);
            QCoreApplication::sendEvent(window,&duplicatePress);
            sendPen(QEvent::TabletMove,(start+end)/2);
            sendPen(QEvent::TabletMove,reverse ? start : end);
            QCOMPARE(source->property("selectedText").toString(),QString("xample"));
            // A driver may report a stale pointer location when the tip lifts.
            sendPen(QEvent::TabletMove,source->mapToScene({0,0}),0.);
            sendPen(QEvent::TabletRelease,source->mapToScene({0,0}));
            QMouseEvent duplicateRelease(QEvent::MouseButtonRelease,stale,stale,window->mapToGlobal(stale.toPoint()),
                                         Qt::LeftButton,Qt::NoButton,Qt::NoModifier,Qt::MouseEventSynthesizedBySystem);
            QCoreApplication::sendEvent(window,&duplicateRelease);
            QCoreApplication::processEvents();
            QCOMPARE(source->property("selectedText").toString(),QString("xample"));
            QCOMPARE(source->property("cursorPosition").toInt(),reverse ? 1 : 7);
        }
        QVERIFY(QMetaObject::invokeMethod(source,"select",Q_ARG(int,0),Q_ARG(int,7)));
        auto* bold=findVisualItem(window->contentItem(),"inlineBoldButton");QVERIFY(bold);QVERIFY(QMetaObject::invokeMethod(bold,"clicked"));
        QVERIFY(controller.textEmphasis(source->property("textDocument").value<QObject*>(),0,7)["bold"].toBool());
        QVERIFY(QMetaObject::invokeMethod(editor,"finish"));QTRY_VERIFY(!editor->property("active").toBool());QCOMPARE(controller.page()->texts[0].fontSizePt,24.);QCOMPARE(controller.page()->texts[0].lineSpacing,2.25);
        auto* alignment=findVisualItem(window->contentItem(),"toolbarTextAlignment");QVERIFY(alignment);
        qreal previousRight=-1;
        for(const auto key:{"left","center","right","justify"}){
            auto* button=findVisualItem(window->contentItem(),"toolbarTextAlignment_"+QString(key));QVERIFY(button);
            QVERIFY(button->x()>=previousRight);previousRight=button->x()+button->width();
        }
        auto* font=findVisualItem(window->contentItem(),"toolbarTextFont");QVERIFY(font);
        const auto fontTrigger=font->mapToScene({font->width()/2,font->height()/2}).toPoint();
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,fontTrigger);QTRY_VERIFY(font->property("expanded").toBool());
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,fontTrigger);QTRY_VERIFY(!font->property("expanded").toBool());
        for(const auto blank:{QString(),QString("   ")}){
            canvas->setTool("text");
            QVERIFY(QMetaObject::invokeMethod(editor,"begin",Q_ARG(QVariant,QVariant(QRectF(20,20,60,18))),Q_ARG(QVariant,QVariant(QString()))));QTRY_VERIFY(editor->property("active").toBool());
            source->setProperty("text",blank);
            QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,canvas->mapToScene({300,200}).toPoint());
            QTRY_VERIFY(!editor->property("active").toBool());QCOMPARE(canvas->tool(),QString("select"));QCOMPARE(controller.page()->texts.size(),std::size_t(1));
        }
        QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
    }
    void justifiedTextCanBeSelectedEditedAndCommitted(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        controller.upsertText({},QPointF(80,100),{{"source","One two three four five six seven eight nine ten"},{"boxWidthMm",60},{"latexEnabled",false}});
        QTRY_VERIFY(!controller.textBusy());QCOMPARE(controller.page()->texts.size(),std::size_t(1));
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);canvas->setTool("select");canvas->selectText(QString::fromStdString(controller.page()->texts[0].id));canvas->editSelectedText();
        auto* editor=window->findChild<QObject*>("inlineTextEditor");QVERIFY(editor);QTRY_VERIFY(editor->property("active").toBool());
        QCoreApplication::processEvents();
        auto* alignment=findVisualItem(window->contentItem(),"toolbarTextAlignment_justify");QVERIFY(alignment);
        QVERIFY(QMetaObject::invokeMethod(alignment,"clicked"));QCOMPARE(editor->property("draft").toMap()["alignment"].toInt(),3);QVERIFY(alignment->property("selected").toBool());
        auto* source=findVisualItem(window->contentItem(),"textSource");QVERIFY(source);QCOMPARE(controller.textAlignment(source->property("textDocument").value<QObject*>(),0),3);
        QVERIFY(QMetaObject::invokeMethod(editor,"finish"));QTRY_VERIFY(!editor->property("active").toBool());QTRY_VERIFY(!controller.textBusy());QCOMPARE(controller.page()->texts[0].alignment,3);
        controller.undo();QCOMPARE(controller.page()->texts[0].alignment,0);controller.redo();QCOMPARE(controller.page()->texts[0].alignment,3);
        canvas->selectText(QString::fromStdString(controller.page()->texts[0].id));canvas->editSelectedText();QTRY_VERIFY(editor->property("active").toBool());QCOMPARE(editor->property("draft").toMap()["alignment"].toInt(),3);
        QVERIFY(QMetaObject::invokeMethod(editor,"cancel"));QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
    }
    void alignmentAppliesOnlyToSelectedParagraphsAndSurvivesReopen(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        const QString text=QString::fromUtf8("Primeiro parágrafo à esquerda.\nCentralizar apenas este trecho.\nÚltimo parágrafo à esquerda.");
        controller.upsertText({},QPointF(40,80),{{"source",text},{"boxWidthMm",80},{"latexEnabled",false}});QTRY_VERIFY(!controller.textBusy());QCOMPARE(controller.page()->texts.size(),std::size_t(1));
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);canvas->setTool("select");canvas->selectText(QString::fromStdString(controller.page()->texts[0].id));canvas->editSelectedText();
        auto* editor=window->findChild<QObject*>("inlineTextEditor");QVERIFY(editor);QTRY_VERIFY(editor->property("active").toBool());QCoreApplication::processEvents();
        auto* source=findVisualItem(window->contentItem(),"textSource");QVERIFY(source);auto* doc=source->property("textDocument").value<QObject*>();QVERIFY(doc);
        const int second=text.indexOf('\n')+1,third=text.lastIndexOf('\n')+1;
        // Select part of the middle paragraph, ending at the next paragraph's start.
        QVERIFY(QMetaObject::invokeMethod(source,"select",Q_ARG(int,second+2),Q_ARG(int,third)));
        auto* alignment=findVisualItem(window->contentItem(),"toolbarTextAlignment_center");QVERIFY(alignment);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,alignment->mapToScene({alignment->width()/2,alignment->height()/2}).toPoint());
        QVERIFY(alignment->property("selected").toBool());
        QCOMPARE(controller.textAlignment(doc,0),0);QCOMPARE(controller.textAlignment(doc,second),1);QCOMPARE(controller.textAlignment(doc,third),0);
        QCOMPARE(source->property("selectionStart").toInt(),second+2);QCOMPARE(source->property("selectionEnd").toInt(),third);
        auto* size=findVisualItem(window->contentItem(),"toolbarTextSize");QVERIFY(size);
        size->setProperty("editText","23");
        QVERIFY(QMetaObject::invokeMethod(size,"accepted"));
        auto* spacing=findVisualItem(window->contentItem(),"toolbarTextLineSpacing");QVERIFY(spacing);
        QVERIFY(QMetaObject::invokeMethod(spacing,"activated",Q_ARG(int,2)));
        const auto checkMetrics=[&]{
            QCOMPARE(controller.textEmphasis(doc,second,second+1)["fontSizePt"].toDouble(),0.);
            QCOMPARE(controller.textEmphasis(doc,second+2,third)["fontSizePt"].toDouble(),23.);
            QCOMPARE(controller.textEmphasis(doc,third,third+1)["fontSizePt"].toDouble(),0.);
            QCOMPARE(controller.textEmphasis(doc,0,1)["lineSpacing"].toDouble(),1.);
            QCOMPARE(controller.textEmphasis(doc,second,second+1)["lineSpacing"].toDouble(),1.5);
            QCOMPARE(controller.textEmphasis(doc,third,third+1)["lineSpacing"].toDouble(),1.);
        };
        checkMetrics();
        QCOMPARE(source->property("selectionStart").toInt(),second+2);
        QCOMPARE(source->property("selectionEnd").toInt(),third);
        QVERIFY(QMetaObject::invokeMethod(editor,"finish"));QTRY_VERIFY(!editor->property("active").toBool());QTRY_VERIFY(!controller.textBusy());
        const auto paragraphs=controller.page()->texts[0].paragraphs;QCOMPARE(paragraphs.size(),std::size_t(3));QCOMPARE(paragraphs[0].alignment,0);QCOMPARE(paragraphs[1].alignment,1);QCOMPARE(paragraphs[2].alignment,0);
        const auto path=directory.filePath("paragraphs.scalar");controller.saveAs(QUrl::fromLocalFile(path));QTRY_VERIFY(!controller.dirty());controller.openPath(path);QTRY_VERIFY(!controller.loading());QCOMPARE(controller.page()->texts[0].paragraphs,paragraphs);
        canvas->selectText(QString::fromStdString(controller.page()->texts[0].id));canvas->editSelectedText();QTRY_VERIFY(editor->property("active").toBool());QCoreApplication::processEvents();
        QCOMPARE(controller.textAlignment(doc,0),0);QCOMPARE(controller.textAlignment(doc,second),1);QCOMPARE(controller.textAlignment(doc,third),0);
        // With only a cursor, align the current paragraph.
        checkMetrics();
        source->setProperty("cursorPosition",third+2);
        // Reopening the document recreates the contextual toolbar.
        alignment=findVisualItem(window->contentItem(),"toolbarTextAlignment_center");QVERIFY(alignment);
        auto* right=findVisualItem(window->contentItem(),"toolbarTextAlignment_right");QVERIFY(right);QVERIFY(QMetaObject::invokeMethod(right,"clicked"));
        QCOMPARE(controller.textAlignment(doc,0),0);QCOMPARE(controller.textAlignment(doc,second),1);QCOMPARE(controller.textAlignment(doc,third),2);
        QVERIFY(right->property("selected").toBool());QVERIFY(!alignment->property("selected").toBool());
        source->setProperty("cursorPosition",0);auto* left=findVisualItem(window->contentItem(),"toolbarTextAlignment_left");QVERIFY(left);QVERIFY(left->property("selected").toBool());QVERIFY(!right->property("selected").toBool());
        QVERIFY(QMetaObject::invokeMethod(editor,"cancel"));QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
    }
    void openedBoardHasTextVisualsBeforePageIsShown(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        for(int i=0;i<20;++i){
            TextObject text;text.id=newId();text.source="Saved text "+std::to_string(i);text.fontFamily=latexTextFont().toStdString();text.corners={{20.,20.+i*10}};text=prepareText(text).object;
            controller.changeObjects({{{},CanvasObject(text)}},CommandKind::AddObject);
        }
        const auto path=directory.filePath("ready-texts.scalar");controller.saveAs(QUrl::fromLocalFile(path));QTRY_VERIFY(!controller.dirty());controller.home();
        bool shown=false,ready=false;
        const auto connection=connect(&controller,&AppController::pageChanged,&controller,[&]{
            if(!controller.page())return;shown=true;ready=true;
            for(const auto& text:controller.page()->texts)ready&=!controller.image(text.id).isNull();
        });
        controller.openPath(path);QTRY_VERIFY(!controller.loading());QVERIFY(shown);QVERIFY(ready);QCOMPARE(controller.page()->texts.size(),std::size_t(20));disconnect(connection);QVERIFY(controller.shutdown());
    }
    void rotatedTextControlsAndInlineCornerResize(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        controller.upsertText({},QPointF(90,100),{{"source","Short text"},{"fontSizePt",16},{"boxWidthMm",60},{"boxHeightMm",30}});QTRY_VERIFY(!controller.textBusy());QCOMPARE(controller.page()->texts.size(),std::size_t(1));
        const auto original=controller.page()->texts[0];const auto rotated=transformed(CanvasObject(original),original.corners[0],{},1,1,std::numbers::pi/4);controller.changeObjects({{CanvasObject(original),rotated}},CommandKind::TransformObject);
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);canvas->setTool("select");canvas->selectText(QString::fromStdString(original.id));
        QVERIFY(!findVisualItem(window->contentItem(),"selectedTextControls"));
        canvas->editSelectedText();auto* inlineEditor=window->findChild<QObject*>("inlineTextEditor");QVERIFY(inlineEditor);QTRY_VERIFY(inlineEditor->property("active").toBool());QCoreApplication::processEvents();
        auto* selectionFrame=findVisualItem(window->contentItem(),"selectionFrame");auto* handles=window->findChild<QObject*>("selectionHandleRepeater");QVERIFY(selectionFrame);QVERIFY(handles);QVERIFY(!selectionFrame->isVisible());QCOMPARE(handles->property("count").toInt(),0);
        auto* box=findVisualItem(window->contentItem(),"inlineTextBox");auto* inlineControls=findVisualItem(window->contentItem(),"inlineTextControls");auto* resize=findVisualItem(window->contentItem(),"inlineTextResizeHandle");QVERIFY(box);QVERIFY(inlineControls);QVERIFY(resize);QVERIFY(inlineControls->parentItem()!=box);QVERIFY(inlineControls->mapToScene({0,0}).y()<80);QVERIFY(std::abs(box->rotation()-45)<1e-6);
        const double width=inlineEditor->property("boxWidth").toDouble(),height=inlineEditor->property("boxHeight").toDouble();
        const auto start=resize->mapToScene({resize->width()/2,resize->height()/2});const auto end=box->mapToScene({box->width()+40,box->height()+30});
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start.toPoint());QTest::mouseMove(window,end.toPoint());QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,end.toPoint());
        QVERIFY(inlineEditor->property("boxWidth").toDouble()>width);QVERIFY(inlineEditor->property("boxHeight").toDouble()>height);QCOMPARE(inlineEditor->property("draft").toMap()["fontSizePt"].toDouble(),16.);
        QVERIFY(!selectionFrame->isVisible());QCOMPARE(handles->property("count").toInt(),0);
        QTest::keyClick(window,Qt::Key_Return,Qt::ControlModifier);QTRY_VERIFY(!inlineEditor->property("active").toBool());const auto updated=controller.page()->texts[0];QCOMPARE(updated.fontSizePt,16.);QVERIFY(updated.boxWidthMm>width);QVERIFY(updated.boxHeightMm>height);const auto edge=updated.corners[1]-updated.corners[0];QVERIFY(std::abs(std::atan2(edge.y,edge.x)-std::numbers::pi/4)<1e-6);
        QTRY_VERIFY(selectionFrame->isVisible());QTRY_VERIFY(handles->property("count").toInt()>0);
        QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
    }
    void newBoardKeepsCurrentFolderAndSavesBeforeSwitching(){
        QTemporaryDir directory;AppController controller(nullptr,directory.filePath("library"));const auto folder=controller.saveFolder({},"Aulas","#268fb5");
        controller.newDefaultInFolder(folder);QTRY_VERIFY(!controller.busy());
        for(bool external:{false,true}){
            if(external){QVERIFY(QDir().mkpath(directory.filePath("external")));controller.saveAs(QUrl::fromLocalFile(directory.filePath("external/current.board")));QTRY_VERIFY(!controller.busy());}
            const auto before=controller.recentProjects().front().toMap();const auto oldId=controller.page()->id;
            StrokeObject stroke{newId(),{},{{{20,20},1},{{50,50},1}}};controller.addStroke(stroke);
            controller.requestNewInCurrentFolder();QTRY_VERIFY(!controller.leaving());QVERIFY(controller.page()->id!=oldId);QTRY_VERIFY(!controller.busy());
            const auto after=controller.recentProjects().front().toMap();QCOMPARE(after["folderId"].toString(),folder);QCOMPARE(QFileInfo(after["path"].toString()).absolutePath(),QFileInfo(before["path"].toString()).absolutePath());
            const auto saved=ProjectStore::load(before["path"].toString());QVERIFY(saved);QCOMPARE(saved.project.pages[0].strokes.size(),std::size_t(1));QVERIFY(controller.page()->strokes.empty());
        }
        const auto path=controller.recentProjects().front().toMap()["path"].toString();const auto id=controller.page()->id;QVERIFY(QFile::remove(path));QVERIFY(QDir().mkdir(path));
        StrokeObject stroke{newId(),{},{{{20,20},1},{{50,50},1}}};controller.addStroke(stroke);controller.requestNewInCurrentFolder();QTRY_VERIFY(!controller.leaveError().isEmpty());QCOMPARE(controller.page()->id,id);QVERIFY(controller.dirty());
        QVERIFY(QDir().rmdir(path));controller.retryLeaving();QTRY_VERIFY(!controller.leaving());QVERIFY(controller.page()->id!=id);QTRY_VERIFY(!controller.busy());QVERIFY(controller.shutdown());
    }
    void rulerRotatesAroundSingleGraduatedSideAnchor(){
        for(bool flipped:{false,true}){
            QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(800);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("ruler");canvas.setGeometryMagnet(true);if(flipped)canvas.flipRuler();
            auto g=canvas.rulerGeometry();const auto zero=canvas.screenPoint({0,0});const double scale=g["scale"].toDouble(),edge=flipped?12:0;const Point anchor{(g["x"].toDouble()-zero.x())/scale+25,(g["y"].toDouble()-zero.y())/scale+edge+(flipped?-1:1)};
            StrokeObject dot;dot.id=newId();dot.samples={{anchor,1}};controller.addStroke(dot);
            const auto send=[&](QEvent::Type type,QPointF p){QMouseEvent event(type,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseMove)canvas.mouseMoveEvent(&event);else canvas.mouseReleaseEvent(&event);};
            const QPointF grab(g["x"].toDouble()+35*scale,g["y"].toDouble()+6*scale);send(QEvent::MouseButtonPress,grab);send(QEvent::MouseButtonRelease,grab);QCOMPARE(canvas.magneticAnchors().size(),1);canvas.setTool("pen");canvas.setTool("ruler");
            g=canvas.rulerGeometry();const QPointF handle(g["x"].toDouble()+10*scale,g["y"].toDouble()+6*scale),pivot=canvas.screenPoint({anchor.x,anchor.y});const auto d=handle-pivot;const double angle=.5;const auto target=pivot+QPointF(d.x()*std::cos(angle)-d.y()*std::sin(angle),d.x()*std::sin(angle)+d.y()*std::cos(angle));
            send(QEvent::MouseButtonPress,handle);send(QEvent::MouseMove,target);QVERIFY(std::abs(canvas.rulerAngle()-angle*180/std::numbers::pi)<1e-7);
            const auto check=[&]{const auto current=canvas.rulerGeometry();const auto v=pivot-QPointF(current["x"].toDouble(),current["y"].toDouble());const double a=current["angle"].toDouble()*std::numbers::pi/180;return QLineF(QPointF(v.x()*std::cos(a)+v.y()*std::sin(a),-v.x()*std::sin(a)+v.y()*std::cos(a)),QPointF(25*scale,edge*scale)).length()<1e-7;};
            QVERIFY(check());send(QEvent::MouseButtonRelease,target);QVERIFY(check());QCOMPARE(canvas.magneticAnchors().size(),1);canvas.flipRuler();
            g=canvas.rulerGeometry();const double a=g["angle"].toDouble()*std::numbers::pi/180;const auto body=QPointF(g["x"].toDouble(),g["y"].toDouble())+QPointF(35*std::cos(a)-6*std::sin(a),35*std::sin(a)+6*std::cos(a))*scale;
            send(QEvent::MouseButtonPress,body);send(QEvent::MouseButtonRelease,body);QVERIFY(canvas.magneticAnchors().empty());QVERIFY(controller.shutdown());
        }
    }
    void rulerMagnetAlignsTwoEndpointsAndReleases(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(800);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("ruler");canvas.setGeometryMagnet(true);
        const auto g=canvas.rulerGeometry();const auto zero=canvas.screenPoint({0,0});const auto scale=g["scale"].toDouble();
        const Point first{(g["x"].toDouble()-zero.x())/scale+25,(g["y"].toDouble()-zero.y())/scale+1},second{first.x+70,first.y-.5};
        StrokeObject stroke;stroke.id=newId();stroke.samples={{first,1},{second,1}};controller.addStroke(stroke);
        const auto send=[&](QEvent::Type type,QPointF p){QMouseEvent event(type,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseMove)canvas.mouseMoveEvent(&event);else canvas.mouseReleaseEvent(&event);};
        const QPointF start(g["x"].toDouble()+35*scale,g["y"].toDouble()+6*scale);
        send(QEvent::MouseButtonPress,start);send(QEvent::MouseMove,start+QPointF(0,1));QVERIFY(canvas.magneticAnchors().empty());QVERIFY(std::abs(canvas.rulerAngle())<1e-8);QVERIFY(std::abs(canvas.rulerGeometry()["y"].toDouble()-g["y"].toDouble()-1)<1e-7);send(QEvent::MouseButtonRelease,start+QPointF(0,1));QCOMPARE(canvas.magneticAnchors().size(),2);
        auto aligned=canvas.rulerGeometry();const double angle=aligned["angle"].toDouble()*std::numbers::pi/180;
        for(auto p:{first,second}){const auto q=canvas.screenPoint({p.x,p.y})-QPointF(aligned["x"].toDouble(),aligned["y"].toDouble());QVERIFY(std::abs(-q.x()*std::sin(angle)+q.y()*std::cos(angle))<1e-7);}
        const QPointF handleCenter(aligned["x"].toDouble()+scale*(60*std::cos(angle)-6*std::sin(angle)),aligned["y"].toDouble()+scale*(60*std::sin(angle)+6*std::cos(angle)));
        const auto handle=handleCenter-QPointF(std::cos(angle),std::sin(angle))*50*scale;const double rawAngle=angle+2*std::numbers::pi/180;
        const auto pivot=canvas.screenPoint({second.x,second.y});const auto v=handle-pivot;const auto rotated=pivot+QPointF(v.x()*std::cos(rawAngle-angle)-v.y()*std::sin(rawAngle-angle),v.x()*std::sin(rawAngle-angle)+v.y()*std::cos(rawAngle-angle));
        send(QEvent::MouseButtonPress,handle);send(QEvent::MouseMove,rotated);QVERIFY(std::abs(canvas.rulerAngle()-rawAngle*180/std::numbers::pi)<1e-7);QCOMPARE(canvas.magneticAnchors().size(),1);const auto shownPivot=canvas.magneticAnchors().front().toMap();QVERIFY(QLineF(pivot,QPointF(shownPivot["x"].toDouble(),shownPivot["y"].toDouble())).length()<1e-7);
        const auto moving=canvas.rulerGeometry();const auto offset=pivot-QPointF(moving["x"].toDouble(),moving["y"].toDouble());QVERIFY(std::abs(-offset.x()*std::sin(rawAngle)+offset.y()*std::cos(rawAngle))<1e-7);
        send(QEvent::MouseButtonRelease,rotated);QCOMPARE(canvas.magneticAnchors().size(),2);QVERIFY(std::abs(canvas.rulerAngle()-angle*180/std::numbers::pi)<1e-7);aligned=canvas.rulerGeometry();
        const QPointF grab(aligned["x"].toDouble()+scale*(35*std::cos(angle)-6*std::sin(angle)),aligned["y"].toDouble()+scale*(35*std::sin(angle)+6*std::cos(angle)));
        send(QEvent::MouseButtonPress,grab);send(QEvent::MouseMove,grab+QPointF(0,60));QVERIFY(canvas.magneticAnchors().empty());QVERIFY(std::abs(canvas.rulerAngle()-aligned["angle"].toDouble())<1e-8);
        send(QEvent::MouseButtonRelease,grab+QPointF(0,60));QVERIFY(std::abs(canvas.rulerGeometry()["y"].toDouble()-aligned["y"].toDouble()-60)<1e-7);
        QCOMPARE(controller.page()->strokes.size(),std::size_t(1));QVERIFY(canvas.magneticAnchors().empty());QVERIFY(controller.shutdown());
    }
    void geometryMagnetCapturesAndReleasesWithoutChangingInk(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(800);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("compass");
        const auto origin=canvas.screenPoint({0,0});const double scale=canvas.screenPoint({1,0}).x()-origin.x();const auto initial=canvas.compassGeometry();
        const Point target{(initial["cx"].toDouble()-origin.x())/scale+15,(initial["cy"].toDouble()-origin.y())/scale+20};
        StrokeObject a;a.id=newId();a.samples={{{target.x-10,target.y},1},{{target.x+10,target.y},1}};controller.addStroke(a);a.id=newId();a.samples={{{target.x,target.y-10},1},{{target.x,target.y+10},1}};controller.addStroke(a);
        const auto send=[&](QEvent::Type type,QPointF p){QMouseEvent event(type,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseMove)canvas.mouseMoveEvent(&event);else canvas.mouseReleaseEvent(&event);};
        const auto center=[&]{const auto g=canvas.compassGeometry();return QPointF(g["cx"].toDouble(),g["cy"].toDouble());};
        auto point=canvas.screenPoint({target.x,target.y});const auto raw=point+QPointF(4,3);
        send(QEvent::MouseButtonPress,center());send(QEvent::MouseMove,raw);QVERIFY(QLineF(center(),raw).length()<1e-7);send(QEvent::MouseButtonRelease,raw);
        canvas.setGeometryMagnet(true);
        for(double zoom:{.5,1.,2.}){
            canvas.setZoom(zoom);point=canvas.screenPoint({target.x,target.y});send(QEvent::MouseButtonPress,center());send(QEvent::MouseMove,point+QPointF(4,3));QVERIFY(QLineF(center(),point).length()<1e-7);QCOMPARE(canvas.magneticAnchors().size(),1);
            send(QEvent::MouseMove,point+QPointF(6,3));QVERIFY(QLineF(center(),point).length()<1e-7);
            const auto distantPoint=point+QPointF(80,80);send(QEvent::MouseMove,distantPoint);QVERIFY(QLineF(center(),distantPoint).length()<1e-7);QVERIFY(canvas.magneticAnchors().empty());send(QEvent::MouseButtonRelease,distantPoint);
        }
        controller.undo();point=canvas.screenPoint({target.x,target.y});send(QEvent::MouseButtonPress,center());send(QEvent::MouseMove,point+QPointF(4,3));QVERIFY(QLineF(center(),point+QPointF(4,3)).length()<1e-7);send(QEvent::MouseButtonRelease,center());
        QCOMPARE(controller.page()->strokes.size(),std::size_t(1));QVERIFY(controller.shutdown());
    }
    void toolbarCustomColorWorksWithoutOptionsPanel(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);
        auto* panel=window->findChild<QObject*>("penOptions");auto* dialog=window->findChild<QObject*>("penColorDialog");QVERIFY(panel);QVERIFY(dialog);
        auto* trigger=findVisualItem(window->contentItem(),"toolbarCustomColor");QVERIFY(trigger);
        const QColor custom("#db7b28");
        for(const auto& tool:{"pen","marker","pen"}){
            canvas->setTool(tool);QCoreApplication::processEvents();const bool marker=canvas->tool()=="marker";const auto before=marker?canvas->markerColor():canvas->penColor();
            QVERIFY(!panel->property("visible").toBool());QVERIFY(QMetaObject::invokeMethod(trigger,"clicked"));QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(!canvas->isEnabled());
            QVERIFY(QMetaObject::invokeMethod(dialog,"load",Q_ARG(QVariant,custom.name())));QCOMPARE((marker?canvas->markerColor():canvas->penColor()).name(),custom.name());
            QVERIFY(QMetaObject::invokeMethod(dialog,"close"));QTRY_VERIFY(!dialog->property("visible").toBool());QCOMPARE((marker?canvas->markerColor():canvas->penColor()).name(),before.name());QVERIFY(canvas->isEnabled());
        }
        QVERIFY(QMetaObject::invokeMethod(trigger,"clicked"));QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(QMetaObject::invokeMethod(dialog,"load",Q_ARG(QVariant,custom.name())));
        auto* confirm=findVisualItem(window->contentItem(),"confirmCustomColor");QVERIFY(confirm);QVERIFY(QMetaObject::invokeMethod(confirm,"clicked"));QTRY_VERIFY(!dialog->property("visible").toBool());QCOMPARE(controller.customPenColor().name(),custom.name());QCOMPARE(canvas->penColor().name(),custom.name());
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void contextualToolbarExposesInkControls(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));window->resize(1280,800);
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);
        auto* magnet=findVisualItem(window->contentItem(),"geometryMagnetButton");QVERIFY(magnet);QVERIFY(QMetaObject::invokeMethod(magnet,"clicked"));QVERIFY(canvas->geometryMagnet());QVERIFY(QMetaObject::invokeMethod(magnet,"clicked"));QVERIFY(!canvas->geometryMagnet());
        auto* bar=findVisualItem(window->contentItem(),"toolOptionsBar");QVERIFY(bar);QVERIFY(bar->mapToScene({0,0}).y()<canvas->mapToScene({0,0}).y());
        const auto click=[&](const QString& name){auto* button=findVisualItem(bar,name);if(!button)return false;QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,button->mapToScene({button->width()/2,button->height()/2}).toPoint());return true;};
        canvas->setTool("pen");QCoreApplication::processEvents();QCOMPARE(canvas->penWidth(),.4);QVERIFY(findVisualItem(bar,"thicknessPreset_1")->property("selected").toBool());QVERIFY(click("thicknessPreset_0"));QCOMPARE(canvas->penWidth(),.1);QVERIFY(click("thicknessPreset_1"));QCOMPARE(canvas->penWidth(),.4);QVERIFY(click("thicknessPreset_4"));QCOMPARE(canvas->penWidth(),3.);
        auto* color=findVisualItem(bar,"toolbarInkColor_2");QVERIFY(color);const auto swatch=color->property("swatch").value<QColor>();QVERIFY(QMetaObject::invokeMethod(color,"clicked"));QCOMPARE(canvas->penColor(),swatch);
        canvas->setTool("marker");QCoreApplication::processEvents();QVERIFY(click("thicknessPreset_2"));QCOMPARE(canvas->markerWidth(),10.5);QCOMPARE(canvas->penWidth(),3.);
        canvas->setTool("eraser");QCoreApplication::processEvents();QVERIFY(findVisualItem(bar,"toolbarEraserRadius")->isVisible());QVERIFY(!findVisualItem(bar,"toolbarThicknessPresets")->isVisible());
        for(const auto& tool:{"ruler","compass","rectangle","select","hand","text","pen"}){canvas->setTool(tool);QCoreApplication::processEvents();}
        QTest::qWait(80);QDir().mkpath("build/screenshots");QVERIFY(window->grabWindow().save("build/screenshots/contextual-toolbar.png"));
        window->resize(520,720);QCoreApplication::processEvents();QVERIFY(bar->width()<=window->width());
        auto* scroll=findVisualItem(bar,"toolOptionsRowScroll");QVERIFY(scroll);
        auto* firstColor=findVisualItem(bar,"toolbarInkColor_0");QVERIFY(firstColor);
        auto* thirdColor=findVisualItem(bar,"toolbarInkColor_2");QVERIFY(thirdColor);
        auto* customColor=findVisualItem(bar,"toolbarCustomColor");QVERIFY(customColor);
        QVERIFY(firstColor->isVisible());
        QVERIFY(thirdColor->isVisible());
        QVERIFY(customColor->isVisible());
        QCOMPARE(firstColor->parentItem(),thirdColor->parentItem());
        QCOMPARE(firstColor->y(),thirdColor->y());
        QVERIFY(firstColor->x()<thirdColor->x() && thirdColor->x()<customColor->x());
        QTRY_VERIFY(scroll->property("contentWidth").toReal()>scroll->width());
        auto* next=findVisualItem(bar,"toolOptionsRowNext");QVERIFY(next);
        QTRY_VERIFY(next->isVisible() && next->isEnabled());
        const auto startX=scroll->property("contentX").toReal();
        QVERIFY(click("toolOptionsRowNext"));
        QTRY_VERIFY(scroll->property("contentX").toReal()>startX);
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void rapidUndoRedoOnDensePage(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(800);canvas.setController(&controller);
        for(int n=0;n<3000;++n){StrokeObject stroke;stroke.id=newId();for(int j=0;j<200;++j)stroke.samples.push_back({{double(j),double(n%100)},1});controller.addStroke(std::move(stroke));}
        const auto last=controller.page()->strokes.back().id;
        QElapsedTimer timer;timer.start();for(int n=0;n<1000;++n)controller.undo();
        qInfo()<<"1000 undo operations on 3000 strokes:"<<timer.elapsed()<<"ms";
        QCOMPARE(controller.page()->strokes.size(),std::size_t(2000));QVERIFY(controller.canRedo());
        timer.restart();for(int n=0;n<1000;++n)controller.redo();qInfo()<<"1000 redo operations:"<<timer.elapsed()<<"ms";
        QCOMPARE(controller.page()->strokes.size(),std::size_t(3000));QCOMPARE(controller.page()->strokes.back().id,last);QVERIFY(!controller.canRedo());
        controller.undo();StrokeObject replacement;replacement.id=newId();replacement.samples={{{1,2},1},{{3,4},1}};const auto id=replacement.id;controller.addStroke(replacement);
        QVERIFY(!controller.canRedo());controller.undo();QCOMPARE(controller.page()->strokes.size(),std::size_t(2999));controller.redo();QCOMPARE(controller.page()->strokes.back().id,id);
        QVERIFY(controller.shutdown());
    }
    void inlineTextLayoutMatchesCommittedText(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QQmlApplicationEngine engine;engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);
        const QString source=QString::fromUtf8("Deseja-se interpolar 5 meios aritméticos entre cada termo da PA (1, 3, 5).\n\na) Determine a razão da PA obtida.\n\nb) Qual é a quantidade de termos dessa nova PA?\n\nTexto longo sem espaços: abcdefghijklmnopqrstuvwxyzabcdefghijklmnopqrstuvwxyz");
        controller.upsertText({},QPointF(20,30),{{"source",source},{"fontFamily",latexTextFont()},{"fontSizePt",16},{"boxWidthMm",160},{"boxHeightMm",5},{"lineSpacing",1.5},{"latexEnabled",false},{"color","#ffffff"}});
        QTRY_VERIFY(!controller.textBusy());QCOMPARE(controller.page()->texts.size(),std::size_t(1));
        const auto text=controller.page()->texts.front();canvas->selectText(QString::fromStdString(text.id));canvas->editSelectedText();
        auto* inlineEditor=window->findChild<QObject*>("inlineTextEditor");QTRY_VERIFY(inlineEditor->property("active").toBool());
        auto* editor=findVisualItem(window->contentItem(),"textSource");QVERIFY(editor);
        auto* wrapper=qobject_cast<QQuickTextDocument*>(editor->property("textDocument").value<QObject*>());QVERIFY(wrapper);
        for(const double zoom:{.65,1.037,1.75,2.5}){
            canvas->setZoom(zoom);QCoreApplication::processEvents();
            auto* doc=wrapper->textDocument();
            const auto size=textNaturalSize(text)*(96./25.4);
            QVERIFY2(std::abs(size.height()-editor->property("contentHeight").toDouble()-4)<1.,qPrintable(QString("final %1 editor %2").arg(size.height()).arg(editor->property("contentHeight").toDouble())));
            QImage preview(int(std::ceil(size.width())),int(std::ceil(size.height())),QImage::Format_ARGB32_Premultiplied);preview.fill(Qt::transparent);
            {QPainter painter(&preview);painter.translate(2,2);doc->drawContents(&painter);}
            const auto final=textBitmap(text,96./25.4);QCOMPARE(final.size(),preview.size());
            int different=0,ink=0;
            for(int y=0;y<final.height();++y)for(int x=0;x<final.width();++x){const int a=qAlpha(final.pixel(x,y)),b=qAlpha(preview.pixel(x,y));if(a||b)++ink;if(std::abs(a-b)>20)++different;}
            QVERIFY2(different<ink*.02,qPrintable(QString("%1 different of %2 ink pixels at zoom %3").arg(different).arg(ink).arg(zoom)));
        }
        QVERIFY(QMetaObject::invokeMethod(inlineEditor,"cancel"));QVERIFY(controller.shutdown());
    }
    void activeTextStaysInsideBoardAndBelowControls(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(window);window->resize(1300,850);QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* toggle=findVisualItem(window->contentItem(),"openBrowserButton");QVERIFY(toggle);QVERIFY(QMetaObject::invokeMethod(toggle,"clicked"));
        auto* browser=window->findChild<SystemBrowser*>("systemBrowser");QVERIFY(browser);browser->navigate("http://127.0.0.1:1");
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);canvas->setTool("text");
        auto* editor=window->findChild<QQuickItem*>("inlineTextEditor");QVERIFY(editor);
        const auto center=canvas->viewportCenter();const auto scale=canvas->zoom()*96/25.4;
        const QPointF origin(center.x()-canvas->width()/(2*scale),center.y()-canvas->height()/(2*scale)-60);
        controller.upsertText({},origin,{{"source",QString("OVERFLOW OVERFLOW OVERFLOW OVERFLOW\n").repeated(35)},{"color","#ff0000"},{"fontSizePt",36},{"boxWidthMm",500},{"latexEnabled",false}});
        QTRY_VERIFY(!controller.textBusy());QCOMPARE(controller.page()->texts.size(),std::size_t(1));
        canvas->selectText(QString::fromStdString(controller.page()->texts.front().id));canvas->editSelectedText();QTRY_VERIFY(editor->property("active").toBool());
        auto* source=findVisualItem(window->contentItem(),"textSource");QVERIFY(source);QTRY_VERIFY(source->hasActiveFocus());
        QVERIFY(QMetaObject::invokeMethod(source,"deselect"));
        QTest::qWait(100);const auto image=window->grabWindow();QVERIFY(!image.isNull());
        const auto redPixels=[&](QRectF rect){
            const auto physical=QRectF(rect.topLeft()*image.devicePixelRatio(),rect.size()*image.devicePixelRatio()).toAlignedRect().intersected(image.rect());int count=0;
            for(int y=physical.top();y<=physical.bottom();++y)for(int x=physical.left();x<=physical.right();++x){const auto c=image.pixelColor(x,y);if(c.red()>180&&c.green()<60&&c.blue()<60)++count;}return count;
        };
        const auto boardTop=canvas->mapToScene({0,0}).y();
        QCOMPARE(redPixels(QRectF(0,0,window->width(),boardTop-1)),0);
        QCOMPARE(redPixels({canvas->width()+10,boardTop,window->width()-canvas->width()-10,canvas->height()}),0);
        QVERIFY(redPixels({5,boardTop+5,canvas->width()-10,canvas->height()/2})>50);
        auto* toolbar=findVisualItem(window->contentItem(),"floatingToolbar");auto* navigator=findVisualItem(window->contentItem(),"pageNavigator");QVERIFY(toolbar);QVERIFY(navigator);
        QVERIFY(toolbar->z()>editor->z());QVERIFY(navigator->z()>editor->z());
        QDir().mkpath("screenshots");QVERIFY(image.save("screenshots/inline-text-clipped.png"));
        QVERIFY(QMetaObject::invokeMethod(editor,"cancel"));QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
    }
    void fencedCodeHighlightsWhileEditing(){
        QQmlEngine engine;QQmlComponent component(&engine);
        component.setData("import QtQuick\nTextEdit { property bool latexEnabled: false; property color syntaxBackground: 'black'; font.family: 'Lobster Two'; font.pixelSize: 24; textFormat: TextEdit.PlainText }",QUrl());
        std::unique_ptr<QObject> editor(component.create());QVERIFY2(editor,qPrintable(component.errorString()));
        const auto source=QString::fromUtf8("Prólogo normal\n```python\ndef area(x):\n    return 42 # return is a comment\n    message = \"$literal$\"\n    multi = '''first\nsecond'''\n```\n```js\nconst total = 12; // let comment\nconst value = `first\nsecond`;\n```\n```java\npublic class Main {\n  /* first\n     return comment */\n  String word = \"return\";\n}\n```\n```ts\ninterface Point { x: number; }\n```\nOutside return 42");
        editor->setProperty("text",source);auto* wrapper=qobject_cast<QQuickTextDocument*>(editor->property("textDocument").value<QObject*>());QVERIFY(wrapper);restoreTextFormats(wrapper,{});
        auto* doc=wrapper->textDocument();
        const auto formatAt=[&](int position){const auto block=doc->findBlock(position);for(const auto& span:block.layout()->formats())if(position-block.position()>=span.start&&position-block.position()<span.start+span.length)return span.format;return QTextCharFormat{};};
        QCOMPARE(formatAt(source.indexOf("def area")).foreground().color(),QColor("#c4b5fd"));
        QCOMPARE(formatAt(source.indexOf("42 #")).foreground().color(),QColor("#fcd34d"));
        QCOMPARE(formatAt(source.indexOf("return is")).foreground().color(),QColor("#94a3b8"));
        QCOMPARE(formatAt(source.indexOf("$literal$")).foreground().color(),QColor("#86efac"));
        QCOMPARE(formatAt(source.indexOf("second'''")).foreground().color(),QColor("#86efac"));
        QCOMPARE(formatAt(source.indexOf("const total")).foreground().color(),QColor("#c4b5fd"));
        QCOMPARE(formatAt(source.indexOf("second`;")).foreground().color(),QColor("#86efac"));
        QCOMPARE(formatAt(source.indexOf("public class")).foreground().color(),QColor("#c4b5fd"));
        QCOMPARE(formatAt(source.indexOf("return comment")).foreground().color(),QColor("#94a3b8"));
        QCOMPARE(formatAt(source.indexOf("interface Point")).foreground().color(),QColor("#c4b5fd"));
        QVERIFY(!formatAt(source.indexOf("Outside")).hasProperty(QTextFormat::FontFamilies));
        QCOMPARE(formatAt(source.indexOf("def area")).font().families().value(0),QFontDatabase::systemFont(QFontDatabase::FixedFont).family());
        editor->setProperty("syntaxBackground",QColor("white"));QCoreApplication::processEvents();
        QCOMPARE(formatAt(source.indexOf("def area")).foreground().color(),QColor("#6d28d9"));
        QCOMPARE(doc->toPlainText(),source);QVERIFY(textFormats(wrapper,false,false).isEmpty());
        editor->setProperty("text","```py\nreturn True\n```\nreturn plain");QCoreApplication::processEvents();
        QCOMPARE(formatAt(6).foreground().color(),QColor("#6d28d9"));QVERIFY(!formatAt(doc->toPlainText().lastIndexOf("return")).hasProperty(QTextFormat::FontFamilies));
    }
    void fencedCodeSurvivesCommitAndVectorRendering(){
        TextObject text;text.source="```java\npublic class Main {\n  String message = \"$literal$\"; // comentário\n  return 42;\n}\n```";text.fontFamily=latexTextFont().toStdString();text.style.rgba=0xffffffff;text.boxWidthMm=170;text.latexEnabled=true;
        const auto prepared=prepareText(text);QVERIFY2(prepared.error.isEmpty(),qPrintable(prepared.error));QVERIFY(prepared.object.math.empty());QCOMPARE(prepared.object.source,text.source);QVERIFY(prepared.object.formats.empty());
        const auto bitmap=textBitmap(prepared.object,8);QVERIFY(!bitmap.isNull());
        const auto containsColor=[](const QImage& image,const QColor& expected){for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)if(image.pixelColor(x,y)==expected)return true;return false;};
        QVERIFY(containsColor(textBitmap(prepared.object,8,QColor("black")),QColor("#c4b5fd")));
        QVERIFY(containsColor(textBitmap(prepared.object,8,QColor("white")),QColor("#6d28d9")));
        const auto hasColors=[](const QImage& image){bool purple=false,green=false;for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x){const auto c=image.pixelColor(x,y);if(c.alpha()<220)continue;purple|=c.blue()>c.green()+10&&c.red()>c.green();green|=c.green()>c.red()+30&&c.green()>c.blue();}return purple&&green;};
        QVERIFY(hasColors(bitmap));QImage vector(bitmap.size(),QImage::Format_ARGB32_Premultiplied);vector.fill(Qt::transparent);
        {QPainter painter(&vector);painter.scale(8,8);QVERIFY(paintVectorText(painter,prepared.object).isEmpty());}QVERIFY(hasColors(vector));
        auto mixed=text;mixed.source+="\nOutside $x^2$";const auto combined=prepareText(mixed);
        QVERIFY2(combined.error.isEmpty(),qPrintable(combined.error));QCOMPARE(combined.object.math.size(),std::size_t(1));QCOMPARE(combined.object.math.front().latex,std::string("x^2"));
        QVERIFY(hasColors(textBitmap(combined.object,8)));QVERIFY(!combined.geometry.empty());
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        controller.upsertText({},QPointF(20,20),{{"source",QString::fromStdString(text.source)},{"latexEnabled",true},{"color","#ffffff"}});QTRY_VERIFY(!controller.textBusy());QCOMPARE(controller.page()->texts.size(),std::size_t(1));
        const auto path=directory.filePath("code.board");controller.saveAs(QUrl::fromLocalFile(path));QTRY_VERIFY(!controller.dirty());
        const auto loaded=ProjectStore::load(path);QVERIFY(loaded);QCOMPARE(loaded.project.pages.front().texts.front().source,text.source);QVERIFY(hasColors(textBitmap(loaded.project.pages.front().texts.front(),8)));QVERIFY(controller.shutdown());
    }
    void fencedCodeDelimitersAreHiddenAfterEditing(){
        TextObject text;text.source="```java\nreturn 42;\n```";text.fontFamily=latexTextFont().toStdString();text.style.rgba=0xffffffff;text.boxWidthMm=100;text.latexEnabled=true;
        const auto rendered=textBitmap(text,8);const auto natural=textNaturalSize(text);
        auto formatted=text;
        formatted.formats.push_back({8,6,false,false,std::nullopt,30.});
        QVERIFY(textNaturalSize(formatted).height()>natural.height());
        const auto largeHeight=textNaturalSize(formatted).height();
        formatted.paragraphs.push_back({8,0,2.});
        QVERIFY(textNaturalSize(formatted).height()>largeHeight);
        auto alternate=text;alternate.source="````JAVA\nreturn 42;\n````\n";
        QCOMPARE(textBitmap(alternate,8),rendered);QCOMPARE(textNaturalSize(alternate),natural);
        QTextDocument singleLine;singleLine.setDocumentMargin(2);singleLine.setDefaultFont(documentFont(QFontDatabase::systemFont(QFontDatabase::FixedFont).family(),std::lround(text.fontSizePt*96/72)));
        singleLine.setPlainText("return 42;");singleLine.setTextWidth(text.boxWidthMm*96/25.4);
        QVERIFY(std::abs(natural.height()*96/25.4-singleLine.size().height())<1.);
        QImage vector(rendered.size(),QImage::Format_ARGB32_Premultiplied);vector.fill(Qt::transparent);
        QImage alternateVector(vector.size(),vector.format());alternateVector.fill(Qt::transparent);
        {QPainter painter(&vector);painter.scale(8,8);QVERIFY(paintVectorText(painter,text).isEmpty());}
        {QPainter painter(&alternateVector);painter.scale(8,8);QVERIFY(paintVectorText(painter,alternate).isEmpty());}QCOMPARE(vector,alternateVector);
        // Original UTF-8/UTF-16 positions still address formulas and formatting.
        text.source="Olá\n```java\nreturn 42;\n```\nFim $x^2$";
        const auto source=QString::fromStdString(text.source);text.formats={{std::size_t(source.indexOf("Fim")),3,true,false,0xff0000ff}};
        const auto mixed=prepareText(text);QVERIFY2(mixed.error.isEmpty(),qPrintable(mixed.error));QCOMPARE(mixed.object.math.size(),std::size_t(1));
        alternate=text;alternate.source="Olá\n````JAVA\nreturn 42;\n````\nFim $x^2$";
        alternate.formats[0].start=QString::fromStdString(alternate.source).indexOf("Fim");
        const auto alternateMixed=prepareText(alternate);QVERIFY2(alternateMixed.error.isEmpty(),qPrintable(alternateMixed.error));
        QCOMPARE(textBitmap(mixed.object,8),textBitmap(alternateMixed.object,8));QCOMPARE(mixed.geometry.size(),alternateMixed.geometry.size());
        for(std::size_t i=0;i<mixed.geometry.size();++i){QCOMPARE(mixed.geometry[i].x,alternateMixed.geometry[i].x);QCOMPARE(mixed.geometry[i].y,alternateMixed.geometry[i].y);}
        QCOMPARE(mixed.object.source,text.source);QCOMPARE(mixed.object.formats,text.formats);
        // The editor always loads the original fences, including the language.
        QQmlEngine engine;QQmlComponent component(&engine);component.setData("import QtQuick\nTextEdit { property bool latexEnabled: false }",QUrl());
        std::unique_ptr<QObject> editor(component.create());QVERIFY(editor);editor->setProperty("text",source);
        auto* wrapper=qobject_cast<QQuickTextDocument*>(editor->property("textDocument").value<QObject*>());QVERIFY(wrapper);restoreTextFormats(wrapper,{});
        QCOMPARE(wrapper->textDocument()->toPlainText(),source);QVERIFY(wrapper->textDocument()->toPlainText().contains("```java"));
        auto empty=text;empty.source="```java\n```\nFim";empty.formats.clear();auto plain=empty;plain.source="Fim";QCOMPARE(textBitmap(empty,8),textBitmap(plain,8));
    }
    void inlineMathUsesTextBaseline(){
        TextObject text;text.source="N $\\mathbb{N}$?";text.fontFamily=latexTextFont().toStdString();text.fontSizePt=18;text.boxWidthMm=100;text.style.rgba=0xffffffff;
        const auto prepared=prepareText(text);QVERIFY2(prepared.error.isEmpty(),qPrintable(prepared.error));QVERIFY(!prepared.geometry.empty());
        const double scale=96./25.4;const auto font=documentFont(latexTextFont(),24);const QFontMetricsF metrics(font);
        double bottom=0;for(const auto& point:prepared.geometry)bottom=std::max(bottom,point.y*scale);
        QVERIFY2(std::abs(bottom-(2+metrics.ascent()))<1.5,qPrintable(QString("math bottom %1 text baseline %2").arg(bottom).arg(2+metrics.ascent())));
        const auto bitmap=textBitmap(prepared.object,scale);QVERIFY(!bitmap.isNull());
        // The SVG mesh and raster/export paths must share their baseline.
        QImage vector(bitmap.size(),QImage::Format_ARGB32_Premultiplied);vector.fill(Qt::transparent);
        {QPainter painter(&vector);painter.scale(scale,scale);QVERIFY(paintVectorText(painter,prepared.object).isEmpty());}
        QVERIFY(!vector.isNull());
    }
    void mathSourceUsesMonospaceOnlyWhileEditing(){
        QQmlEngine engine;QQmlComponent component(&engine);
        component.setData("import QtQuick\nTextEdit { property bool latexEnabled: true; font.family: \"Lobster Two\"; font.pixelSize: 24; textFormat: TextEdit.PlainText }",QUrl());
        std::unique_ptr<QObject> editor(component.create());QVERIFY2(editor,qPrintable(component.errorString()));
        const auto source=QStringLiteral("Área \\$20 $x^2$ fim\n$$a+b\n=c$$ final");editor->setProperty("text",source);
        auto* wrapper=qobject_cast<QQuickTextDocument*>(editor->property("textDocument").value<QObject*>());QVERIFY(wrapper);
        restoreTextFormats(wrapper,{});auto* document=wrapper->textDocument();QCOMPARE(document->toPlainText(),source);
        const auto familyAt=[&](int position){const auto block=document->findBlock(position);for(const auto& format:block.layout()->formats())
            if(position-block.position()>=format.start&&position-block.position()<format.start+format.length)return format.format.font().families().value(0);return QString{};};
        const auto mono=QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
        QCOMPARE(familyAt(source.indexOf("x^2")),mono);QVERIFY(familyAt(0).isEmpty());QVERIFY(familyAt(source.indexOf("20")).isEmpty());
        QCOMPARE(familyAt(source.indexOf("a+b")),mono);QCOMPARE(familyAt(source.indexOf("=c")),mono);QVERIFY(familyAt(source.indexOf("final")).isEmpty());
        editor->setProperty("latexEnabled",false);QCoreApplication::processEvents();
        QVERIFY(familyAt(source.indexOf("x^2")).isEmpty());QVERIFY(familyAt(source.indexOf("a+b")).isEmpty());QCOMPARE(document->toPlainText(),source);
        editor->setProperty("latexEnabled",true);QCoreApplication::processEvents();QCOMPARE(familyAt(source.indexOf("x^2")),mono);
        QVERIFY(textFormats(wrapper,false,false).isEmpty());
        const auto updated=source+" $\\int_a^b";editor->setProperty("text",updated);QCoreApplication::processEvents();
        QCOMPARE(familyAt(updated.indexOf("\\int")),mono);QCOMPARE(document->toPlainText(),updated);
        restoreTextFormats(wrapper,{});QCOMPARE(document->findChildren<QSyntaxHighlighter*>().size(),1);
        const auto colored=QStringLiteral("normal $\\frac{12.5}{x_2} \\% % ignored $\n+y$ end");
        editor->setProperty("text",colored);QCoreApplication::processEvents();
        const auto colorAt=[&](int position){const auto block=document->findBlock(position);for(const auto& span:block.layout()->formats())
            if(position-block.position()>=span.start&&position-block.position()<span.start+span.length)return span.format.foreground().color();return QColor{};};
        QCOMPARE(colorAt(colored.indexOf("\\frac")),QColor("#93c5fd"));
        QCOMPARE(colorAt(colored.indexOf("12.5")),QColor("#fcd34d"));
        QCOMPARE(colorAt(colored.indexOf('{')),QColor("#c4b5fd"));
        QCOMPARE(colorAt(colored.indexOf("ignored")),QColor("#94a3b8"));
        QCOMPARE(colorAt(colored.indexOf("\\%")),QColor("#93c5fd"));
        QCOMPARE(familyAt(colored.indexOf("+y")),mono);QVERIFY(familyAt(colored.indexOf("end")).isEmpty());
        editor->setProperty("syntaxBackground",QColor("white"));restoreTextFormats(wrapper,{});
        QCOMPARE(colorAt(colored.indexOf("\\frac")),QColor("#1d4ed8"));
        QVERIFY(textFormats(wrapper,false,false).isEmpty());QCOMPARE(document->toPlainText(),colored);
        editor->setProperty("text","Alpha Beta");restoreTextFormats(wrapper,{{QVariantMap{{"start",0},{"length",5},{"bold",true},{"italic",false}}}});
        colorTextSelection(wrapper,6,10,QColor("#cc5364"));const auto spans=textFormats(wrapper,false,false);QCOMPARE(spans.size(),2);QVERIFY(!spans[0].toMap().contains("color"));QCOMPARE(spans[1].toMap()["start"].toInt(),6);QCOMPARE(spans[1].toMap()["length"].toInt(),4);
        restoreTextFormats(wrapper,spans);QCOMPARE(textFormats(wrapper,false,false),spans);
        TextObject t;t.source="Alpha Beta";t.fontFamily="Lobster Two";t.style.rgba=0x397ce0ff;t.formats={{6,4,false,false,0xcc5364ff}};
        const auto bitmap=textBitmap(t,8);QVERIFY(!bitmap.isNull());bool red=false,blue=false;for(int y=0;y<bitmap.height();++y)for(int x=0;x<bitmap.width();++x){const auto color=bitmap.pixelColor(x,y);if(color.alpha()>220){red|=color.red()>color.blue()*1.5;blue|=color.blue()>color.red()*1.5;}}QVERIFY(red);QVERIFY(blue);
        QImage vector(bitmap.size(),QImage::Format_ARGB32_Premultiplied);vector.fill(Qt::transparent);QPainter painter(&vector);painter.scale(8,8);QVERIFY(paintVectorText(painter,t).isEmpty());painter.end();red=false;blue=false;for(int y=0;y<vector.height();++y)for(int x=0;x<vector.width();++x){const auto color=vector.pixelColor(x,y);if(color.alpha()>220){red|=color.red()>color.blue()*1.5;blue|=color.blue()>color.red()*1.5;}}QVERIFY(red);QVERIFY(blue);
        t.source="$x$";t.formats={{1,1,false,false,0xcc5364ff}};t.math={{"x","<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 1000 1000\"><path d=\"M0 0L1000 0L0 1000Z\"/></svg>",false,0,3,1,1}};
        const auto mathVisual=textVisual(t,8);QVERIFY(mathVisual.error.isEmpty());QVERIFY(!mathVisual.math.empty());QCOMPARE(mathVisual.mathColors.size(),std::size_t(1));QCOMPARE(mathVisual.mathColors[0].rgba,std::uint32_t(0xcc5364ff));QCOMPARE(mathVisual.mathColors[0].count,mathVisual.math.size());
    }
    void selectionMovesFromEmptyInteriorAndOffersExports(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        StrokeObject first;first.id=newId();first.samples={{{85,135},1},{{105,135},1}};auto second=first;second.id=newId();second.samples={{{85,165},1},{{105,165},1}};
        controller.addStroke(first);controller.addStroke(second);
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);QTest::qWait(50);canvas->setTool("select");canvas->setZoom(1);QTest::qWait(50);
        const auto point=[&](Point p){return canvas->mapToScene(canvas->screenPoint({p.x,p.y})).toPoint();};
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,point({95,135}));QCOMPARE(canvas->selectedCount(),1);QTest::mouseClick(window,Qt::LeftButton,Qt::ShiftModifier,point({95,165}));QCOMPARE(canvas->selectedCount(),2);
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,point({95,150}));QTest::mouseMove(window,point({100,155}));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,point({100,155}));
        QCOMPARE(canvas->selectedCount(),2);QVERIFY(std::abs(controller.page()->strokes[0].samples[0].position.x-90)<.3);
        controller.undo();QCOMPARE(controller.page()->strokes[0].samples[0].position.x,85.);
        QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,point({95,150}));
        auto* menu=window->findChild<QObject*>("selectionContextMenu");QVERIFY(menu);QTRY_VERIFY(menu->property("opened").toBool());QCOMPARE(canvas->selectedCount(),2);
        QVERIFY(findVisualItem(window->contentItem(),"contextExportSelectionPdfButton"));QVERIFY(findVisualItem(window->contentItem(),"contextExportSelectionSvgButton"));
        QVERIFY(QMetaObject::invokeMethod(menu,"close"));
        QVERIFY(findVisualItem(window->contentItem(),"exportSelectionPdfButton"));QVERIFY(findVisualItem(window->contentItem(),"exportSelectionSvgButton"));
        canvas->exportSelection(QUrl::fromLocalFile(directory.filePath("selected.svg")),true);QTRY_VERIFY(!controller.exporting());QVERIFY(QFileInfo::exists(directory.filePath("selected.svg")));
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void freehandSmoothingRemovesJitterAndKeepsLivePathStable(){
        std::vector<PointerSample> raw;for(int i=0;i<100;++i)raw.push_back({{i*.2,std::sin(i*.07)+(i%2?.08:-.08)},.7});
        const auto smooth=smoothStrokeSamples(raw);QVERIFY(smooth.front().position==raw.front().position);QVERIFY(smooth.back().position==raw.back().position);
        double before=0,after=0;for(int i=3;i<97;++i){before+=std::abs(raw[i].position.y-std::sin(i*.07));
            double nearest=1e9;Point point{};for(const auto& sample:smooth){const double distance=std::abs(sample.position.x-raw[i].position.x);if(distance<nearest){nearest=distance;point=sample.position;}}
            after+=std::abs(point.y-std::sin(point.x*.35));}QVERIFY(after<before*.5);
        std::vector<PointerSample> input,live{raw.front()};std::size_t stable=1;
        for(const auto& sample:raw){input.push_back(sample);live.resize(stable);
            if(input.size()>=5){appendSmoothStrokeSegment(input,input.size()-5,live);stable=live.size();}
            for(std::size_t segment=input.size()>4?input.size()-4:0;segment+1<input.size();++segment)appendSmoothStrokeSegment(input,segment,live);}
        QCOMPARE(live.size(),smooth.size());for(std::size_t i=0;i<live.size();++i)QVERIFY(length(live[i].position-smooth[i].position)<1e-9);
        const std::vector<PointerSample> corner{{{0,0},1},{{2,0},1},{{2,2},1}};const auto result=smoothStrokeSamples(corner);
        QVERIFY(std::any_of(result.begin(),result.end(),[](const auto& sample){return length(sample.position-Point{2,0})<1e-9;}));
    }
    void compactPenMeshPreservesPressureCurvesAndRoundEnds(){
        std::vector<StrokeObject> cases;
        StrokeObject curve;curve.style.minWidthMm=.15;curve.style.maxWidthMm=1.2;
        for(int i=0;i<1200;++i)curve.samples.push_back({{2+36.*i/1199,10+3*std::sin(i*.01)},.5+.4*std::sin(i*.02)});cases.push_back(curve);
        auto straight=curve;for(auto& sample:straight.samples)sample.position.y=6;cases.push_back(straight);
        auto corners=curve;corners.samples={{{5,5},1},{{15,15},1},{{15,5},1},{{25,5},1},{{5,5},1}};cases.push_back(corners);
        auto reversed=corners;reversed.samples={{{5,5},1},{{30,5},1},{{5,5},1},{{5,5},.3},{{30,8},1}};cases.push_back(reversed);
        auto tap=corners;tap.samples={{{20,10},1},{{20,10},.3},{{20,10},1}};cases.push_back(tap);
        const auto image=[](const std::vector<Point>& mesh){QImage bitmap(1344,704,QImage::Format_RGB32);bitmap.fill(Qt::white);QPainter painter(&bitmap);painter.scale(32,32);QPainterPath path;path.setFillRule(Qt::WindingFill);
            for(std::size_t i=0;i+2<mesh.size();i+=3){auto a=mesh[i],b=mesh[i+1],c=mesh[i+2];if((b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x)<0)std::swap(b,c);path.moveTo(a.x,a.y);path.lineTo(b.x,b.y);path.lineTo(c.x,c.y);path.closeSubpath();}painter.fillPath(path,Qt::black);return bitmap;};
        for(const auto& stroke:cases){const auto original=stroke.samples;const auto compact=strokeDisplayMesh(stroke);QVERIFY(!compact.empty());QCOMPARE(compact.size()%3,std::size_t(0));for(auto p:compact)QVERIFY(std::isfinite(p.x)&&std::isfinite(p.y));
            const auto reference=image(strokeMesh(stroke)),actual=image(compact);int missing=0,extra=0,ink=0;
            const auto nearby=[](const QImage& bitmap,int x,int y){for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx)if(qRed(bitmap.pixel(x+dx,y+dy))<128)return true;return false;};
            for(int y=1;y+1<actual.height();++y)for(int x=1;x+1<actual.width();++x){if(qRed(reference.pixel(x,y))<128){++ink;if(!nearby(actual,x,y))++missing;}if(qRed(actual.pixel(x,y))<128&&!nearby(reference,x,y))++extra;}
            qInfo()<<"Compact pen coverage: missing/extra/reference pixels"<<missing<<extra<<ink;
            QVERIFY(missing<ink*.015+10);QVERIFY(extra<ink*.015+10);QCOMPARE(stroke.samples.size(),original.size());
            for(std::size_t i=0;i<original.size();++i){QVERIFY(stroke.samples[i].position==original[i].position);QCOMPARE(stroke.samples[i].pressure,original[i].pressure);}
        }
        QVERIFY(strokeDisplayMesh(curve).size()<strokeMesh(curve).size()/3);
    }
    void densePenZoomRetainsMeshesAndCullsInvisibleInk(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();auto background=controller.background();background["gridType"]=int(GridType::None);controller.setBackground(background);
        std::size_t legacy=0,compact=0;
        for(int n=0;n<120;++n){StrokeObject pen;pen.id=newId();for(int i=0;i<1200;++i)pen.samples.push_back({{20+160.*i/1199,20+n*2.+std::sin(i*.015)},.5+.3*std::sin(i*.008)});legacy+=strokeMesh(pen).size();compact+=strokeDisplayMesh(pen).size();controller.addStroke(pen);}
        StrokeObject distant;distant.id=newId();distant.samples={{{1000,1000},1},{{1100,1000},1}};controller.addStroke(distant);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.fitPage();std::unique_ptr<QSGNode> scene(canvas.updatePaintNode(nullptr,nullptr));auto* clip=scene->firstChild()->nextSibling();
        QVERIFY(clip->lastChild()->firstChild()->isSubtreeBlocked());std::vector<QSGNode*> nodes;for(auto* child=clip->firstChild();child;child=child->nextSibling())nodes.push_back(child);
        QElapsedTimer timer;timer.start();for(int step=0;step<160;++step){canvas.zoomBy(step<80?1.03:1/1.03);scene.reset(canvas.updatePaintNode(scene.release(),nullptr));std::size_t index=0;for(auto* child=clip->firstChild();child;child=child->nextSibling())QCOMPARE(child,nodes[index++]);QCOMPARE(index,nodes.size());}
        qInfo()<<"Dense pen: original/display vertices"<<legacy<<compact<<"; 160 CPU scene updates"<<timer.elapsed()<<"ms";QVERIFY(compact<legacy/3);QCOMPARE(controller.page()->strokes.front().samples.size(),std::size_t(1200));QVERIFY(controller.shutdown());
    }
    void densePenOnlyZoomRendersOnGpu(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();auto background=controller.background();background["gridType"]=int(GridType::None);background["color"]="#ffffff";controller.setBackground(background);
        for(int n=0;n<120;++n){StrokeObject pen;pen.id=newId();pen.style.rgba=0x202020ff;for(int i=0;i<1200;++i)pen.samples.push_back({{20+160.*i/1199,20+n*2.+std::sin(i*.015)},.5+.3*std::sin(i*.008)});controller.addStroke(pen);}
        QQuickWindow window;window.resize(1000,700);auto* canvas=new ZoomInspectableCanvas(window.contentItem());canvas->setWidth(1000);canvas->setHeight(700);canvas->setController(&controller);canvas->fitPage();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        if(window.rendererInterface()->graphicsApi()==QSGRendererInterface::Software)QSKIP("Custom pen meshes require the RHI backend.");
        const auto countInk=[](const QImage& image){int count=0;for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)if(image.pixelColor(x,y).lightness()<100)++count;return count;};
        const auto before=window.grabWindow();QVERIFY(!before.isNull());const int initialInk=countInk(before);QVERIFY(initialInk>1000);canvas->maxSyncNs=0;
        for(int direction:{1,-1})for(int frame=0;frame<4;++frame){for(int step=0;step<5;++step)canvas->zoomBy(direction>0?1.05:1/1.05);const auto rendered=window.grabWindow();QVERIFY(!rendered.isNull());QVERIFY(countInk(rendered)>1000);}
        const auto after=window.grabWindow();QVERIFY(std::abs(countInk(after)-initialInk)<initialInk*.02+20);
        qInfo()<<"Pen-only GPU zoom, 144,000 samples; maximum CPU scene synchronization:"<<canvas->maxSyncNs/1000000.<<"ms";
        QCOMPARE(controller.page()->strokes.size(),std::size_t(120));QCOMPARE(controller.page()->strokes[0].samples.size(),std::size_t(1200));window.hide();delete canvas;QVERIFY(controller.shutdown());
    }
    void denseInkZoomReusesTexturesInBothDirections(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        auto background=controller.background();background["gridType"]=int(GridType::None);controller.setBackground(background);
        for(int n=0;n<24;++n){StrokeObject marker;marker.id=newId();marker.marker=true;marker.style.rgba=0xff000059;marker.style.minWidthMm=marker.style.maxWidthMm=3;
            for(int i=0;i<1000;++i)marker.samples.push_back({{40+100.*i/999,50+n*5.+std::sin(i*.03)},1});controller.addStroke(marker);}
        StrokeObject pen;pen.id=newId();for(int i=0;i<3000;++i)pen.samples.push_back({{40+100.*i/2999,190+std::sin(i*.03)},.5});controller.addStroke(pen);
        QQuickWindow window;window.resize(1000,700);auto* canvas=new ZoomInspectableCanvas(window.contentItem());canvas->setWidth(1000);canvas->setHeight(700);canvas->setController(&controller);canvas->fitPage();
        window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));QVERIFY(!window.grabWindow().isNull());
        const auto initial=canvas->textures;QVERIFY(initial.size()>24);canvas->maxSyncNs=0;
        // Cross several resolution bands; zooming out reveals more paper but
        // none of these fully cached objects requires new pixels.
        for(int i=0;i<8;++i){for(int step=0;step<4;++step)canvas->zoomBy(1/1.05);QVERIFY(!window.grabWindow().isNull());QCOMPARE(canvas->textures,initial);}
        for(int i=0;i<8;++i){for(int step=0;step<6;++step)canvas->zoomBy(1.05);QVERIFY(!window.grabWindow().isNull());QCOMPARE(canvas->textures,initial);}
        qInfo()<<"80 zoom steps with 24,000 marker samples and 3,000 pen samples; maximum CPU scene synchronization:"<<canvas->maxSyncNs/1000000.<<"ms";
        QTest::qWait(200);QTRY_VERIFY_WITH_TIMEOUT((window.grabWindow(),canvas->textures!=initial),5000);
        window.hide();delete canvas;
        QVERIFY(controller.shutdown());
    }
    void externalEditsInvalidateEraserSnapshot(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        StrokeObject stroke;stroke.id=newId();stroke.samples={{{20,50},1},{{80,50},1}};controller.addStroke(stroke);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("eraser");
        const auto press=[&](QPointF point){const auto p=canvas.screenPoint(point);QMouseEvent event(QEvent::MouseButtonPress,p,p,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);canvas.mousePressEvent(&event);};
        const auto release=[&](QPointF point){const auto p=canvas.screenPoint(point);QMouseEvent event(QEvent::MouseButtonRelease,p,p,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);canvas.mouseReleaseEvent(&event);};
        press({50,50});const auto moved=transformed(stroke,{},{0,100});controller.changeObjects({{CanvasObject(stroke),moved}},CommandKind::TransformObject);release({50,50});
        QCOMPARE(controller.page()->strokes.size(),std::size_t(1));QVERIFY(controller.page()->erasedInk.empty());QVERIFY(hitTest(controller.page()->strokes[0],{50,150},0));
        press({50,150});release({50,150});QCOMPARE(controller.page()->strokes.size(),std::size_t(2));QVERIFY(!controller.page()->erasedInk.empty());
        QVERIFY(controller.shutdown());
    }
    void fastMarkerErasingReusesRenderedTiles(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();controller.setRecognitionEnabled(false);
        StrokeObject marker;marker.id=newId();marker.marker=true;marker.style.rgba=0xff000059;marker.style.minWidthMm=marker.style.maxWidthMm=8;
        for(int i=0;i<10000;++i)marker.samples.push_back({{20+160.*i/9999,60+std::sin(i*.005)},1});controller.addStroke(marker);
        QQuickWindow window;window.resize(1000,700);auto* canvas=new MarkerInspectableCanvas(window.contentItem());canvas->setWidth(1000);canvas->setHeight(700);canvas->setController(&controller);canvas->restorePageView();canvas->setTool("eraser");canvas->setEraserRadius(1.5);
        window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));const auto before=window.grabWindow();QVERIFY(!before.isNull());const auto allocated=canvas->tileCount.load();QVERIFY(allocated>1);canvas->maxSyncNs=0;
        const auto screen=[&](QPointF p){return canvas->screenPoint(p).toPoint();};
        const auto sample=[&](const QImage& image,QPointF p){const auto logical=canvas->screenPoint(p);return image.pixelColor(int(logical.x()*image.width()/window.width()),int(logical.y()*image.height()/window.height()));};
        const auto untouched=sample(before,{50,60}),paper=sample(before,{125,30});
        QTest::mousePress(&window,Qt::LeftButton,Qt::NoModifier,screen({125,60}));
        for(int i=0;i<300;++i){QTest::mouseMove(&window,screen({125+std::sin(i*.05)*.3,60+std::cos(i*.05)*.3}),0);if(i%20==0){
            const auto frames=canvas->renderedFrames.load();canvas->update();QTRY_VERIFY_WITH_TIMEOUT(canvas->renderedFrames.load()>frames,2500);
            QVERIFY(!window.grabWindow().isNull());QCOMPARE(canvas->tileCount.load(),allocated);QVERIFY(canvas->reusedTiles.load()>0);
        }}
        QTest::mouseRelease(&window,Qt::LeftButton,Qt::NoModifier,screen({125,60}),0);const auto erased=window.grabWindow();QCOMPARE(sample(erased,{125,60}),paper);QCOMPARE(sample(erased,{50,60}),untouched);
        qInfo()<<"300 fast marker eraser moves; maximum CPU scene synchronization:"<<canvas->maxSyncNs.load()/1000000.<<"ms";
        controller.undo();const auto restored=window.grabWindow();QCOMPARE(sample(restored,{125,60}),sample(before,{125,60}));controller.redo();QCOMPARE(sample(window.grabWindow(),{125,60}),paper);
        QVERIFY(controller.shutdown());
    }
    void mixedEraserFastSweepsPreserveRecoveryAndUnrelatedObjects(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();controller.setRecognitionEnabled(false);
        StrokeObject pen;pen.id=newId();for(int i=0;i<5000;++i)pen.samples.push_back({{20+60.*i/4999,40},.2+.8*(i%10)/9});controller.addStroke(pen);
        auto marker=pen;marker.id=newId();marker.marker=true;marker.style.minWidthMm=marker.style.maxWidthMm=8;marker.style.rgba=0xff000059;for(auto& sample:marker.samples)sample.position.y=60;controller.addStroke(marker);
        ShapeObject shape;shape.id=newId();shape.kind=ShapeKind::Rectangle;shape.vertices={{35,45},{65,45},{65,70},{35,70}};controller.addShape(shape);
        std::vector<std::string> untouched;
        for(int object=0;object<300;++object){StrokeObject distant;distant.id=newId();for(int i=0;i<100;++i)distant.samples.push_back({{1000+object*10.+i*.05,1000+std::sin(i*.05)},1});untouched.push_back(distant.id);controller.addStroke(distant);}
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("eraser");canvas.setEraserRadius(3);canvas.setEraserShapes(true);
        const auto send=[&](QEvent::Type type,QPointF point,Qt::KeyboardModifiers modifiers=Qt::NoModifier){const auto p=canvas.screenPoint(point);QMouseEvent event(type,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,modifiers);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseButtonRelease)canvas.mouseReleaseEvent(&event);else canvas.mouseMoveEvent(&event);};
        QElapsedTimer timer;timer.start();send(QEvent::MouseButtonPress,{50,25});send(QEvent::MouseMove,{50,75});
        for(int i=0;i<500;++i)send(QEvent::MouseMove,{50+std::sin(i*.1),60+std::cos(i*.1)});
        send(QEvent::MouseButtonRelease,{50,75});qInfo()<<"Fast mixed erase: 500 moves, 300 unrelated objects:"<<timer.elapsed()<<"ms";
        QVERIFY(!hitTest(controller.page()->shapes.front(),{50,60},0));
        QVERIFY(std::none_of(controller.page()->strokes.begin(),controller.page()->strokes.end(),[&](const auto& stroke){return !stroke.marker&&hitTest(stroke,{50,40},0);}));
        for(const auto& id:untouched){const auto object=findObject(*controller.page(),id);QVERIFY(object);QCOMPARE(properties(*object).revision,std::uint64_t(0));QCOMPARE(std::get<StrokeObject>(*object).samples.size(),std::size_t(100));}
        controller.undo();QCOMPARE(controller.page()->strokes.size(),std::size_t(302));QVERIFY(controller.page()->shapes.front().erasedRegions.empty());controller.redo();QVERIFY(!controller.page()->erasedInk.empty());
        send(QEvent::MouseButtonPress,{50,25},Qt::ShiftModifier);send(QEvent::MouseMove,{50,75},Qt::ShiftModifier);send(QEvent::MouseButtonRelease,{50,75},Qt::ShiftModifier);
        QVERIFY(hitTest(controller.page()->shapes.front(),{50,60},0));QVERIFY(std::any_of(controller.page()->strokes.begin(),controller.page()->strokes.end(),[](const auto& stroke){return !stroke.marker&&hitTest(stroke,{50,40},0);}));
        const auto filename=directory.filePath("mixed-eraser.board");controller.saveAs(QUrl::fromLocalFile(filename));QTRY_VERIFY(!controller.busy());const auto saved=ProjectStore::load(filename);QVERIFY(saved);QCOMPARE(saved.project.pages[0].strokes.size(),controller.page()->strokes.size());QVERIFY(saved.project.pages[0].shapes.front().erasedRegions.empty());QVERIFY(saved.project.pages[0].shapes.front().eraseMask);QVERIFY(hitTest(saved.project.pages[0].shapes.front(),{50,60},0));
        QVERIFY(controller.shutdown());
    }
    void longMarkerErasureStaysIncrementalAndReversible(){
        StrokeObject marker;marker.id=newId();marker.marker=true;marker.style.rgba=0xff000059;marker.style.minWidthMm=marker.style.maxWidthMm=10;
        for(int i=0;i<5000;++i)marker.samples.push_back({{20+60.*i/4999,40+4*std::sin(i*.01)},1});
        // Retracing must retain a single marker opacity.
        for(int i=4999;i>=0;--i)marker.samples.push_back(marker.samples[std::size_t(i)]);
        ShapeRasterCache raster;const QRectF visible(0,20,100,40);QElapsedTimer timer;timer.start();raster.update(marker,8,visible);const auto initialMs=timer.elapsed();
        const auto alphaAt=[&](Point point){for(const auto& [key,tile]:raster.tiles())if(tile.worldRect.contains(QPointF(point.x,point.y)))return tile.image.pixelColor(int((point.x-tile.worldRect.left())*8)+1,int((point.y-tile.worldRect.top())*8)+1).alpha();return -1;};
        QCOMPARE(alphaAt({50,40}),89);const auto allocated=raster.tiles().size();std::map<ShapeRasterCache::Key,qint64> originals;for(const auto& [key,tile]:raster.tiles())originals[key]=tile.original.cacheKey();timer.restart();
        Page exported;exported.id=newId();exported.size=PageSize{100,80};exported.background=0x00000000;exported.backgroundStyle.gridType=GridType::None;exported.strokes={marker};
        QImage bitmap(800,640,QImage::Format_ARGB32_Premultiplied);bitmap.fill(Qt::transparent);QPainter painter(&bitmap);painter.scale(8,8);QVERIFY(paintPage(painter,exported,8).isEmpty());painter.end();QCOMPARE(bitmap.pixelColor(400,320).alpha(),89);
        timer.restart();
        for(int i=0;i<200;++i){const Point a{45+(i%20)*.5,37},b{a.x+.5,43};marker.erasedRegions.push_back({a,b,1.5,i>=100});raster.update(marker,8,visible);QVERIFY(raster.updatedTiles()<=4);QCOMPARE(raster.tiles().size(),allocated);}
        qInfo()<<"10,000-point marker: initial raster"<<initialMs<<"ms; 200 erase/restore updates"<<timer.elapsed()<<"ms";
        QCOMPARE(alphaAt({50,40}),89);
        ShapeRasterCache reloaded;reloaded.update(marker,8,visible);for(const auto& [key,tile]:raster.tiles())QCOMPARE(tile.image,reloaded.tiles().at(key).image);
        marker.erasedRegions.push_back({{20,40},{80,40},20});raster.update(marker,8,visible);QCOMPARE(alphaAt({50,40}),0);
        marker.erasedRegions.pop_back();raster.update(marker,8,visible);QCOMPARE(alphaAt({50,40}),89);
        for(const auto& [key,tile]:raster.tiles())QCOMPARE(tile.original.cacheKey(),originals.at(key));
    }
    void largePenMeshesKeepEveryTriangleAndPersist(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();controller.setRecognitionEnabled(false);
        auto background=controller.background();background["gridType"]=int(GridType::None);controller.setBackground(background);
        StrokeObject stroke;stroke.id=newId();
        for(int i=0;i<25000;++i)stroke.samples.push_back({{20+170.*i/24999,60+10*std::sin(i*.03)},.2+.8*(i%10)/9});
        controller.addStroke(stroke);
        const auto expected=strokeDisplayMesh(stroke);QVERIFY(expected.size()>65535);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();
        std::unique_ptr<QSGNode> scene(canvas.updatePaintNode(nullptr,nullptr));auto* object=scene->firstChild()->nextSibling()->firstChild();QVERIFY(object);QVERIFY(object->childCount()>1);
        std::size_t offset=0;
        for(auto* child=object->firstChild();child;child=child->nextSibling()){
            auto* node=dynamic_cast<QSGGeometryNode*>(child);QVERIFY(node);const auto* geometry=node->geometry();QVERIFY(geometry->vertexCount()<=60000);QCOMPARE(geometry->vertexCount()%3,0);
            const auto* points=geometry->vertexDataAsPoint2D();
            for(int i=0;i<geometry->vertexCount();++i){QCOMPARE(points[i].x,float(expected[offset].x));QCOMPARE(points[i].y,float(expected[offset].y));++offset;}
        }
        QCOMPARE(offset,expected.size());
        controller.undo();QVERIFY(controller.page()->strokes.empty());controller.redo();QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        const auto filename=directory.filePath("large-fast-pen.board");controller.saveAs(QUrl::fromLocalFile(filename));QTRY_VERIFY(!controller.busy());const auto saved=ProjectStore::load(filename);QVERIFY(saved);
        QCOMPARE(saved.project.pages[0].strokes[0].samples.size(),stroke.samples.size());QVERIFY(saved.project.pages[0].strokes[0].samples.back().position==stroke.samples.back().position);
        QVERIFY(controller.shutdown());
    }
    void fastPenRemainsVisibleAfterRelease(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();controller.setRecognitionEnabled(false);
        auto background=controller.background();background["gridType"]=int(GridType::None);controller.setBackground(background);
        QQuickWindow window;window.resize(1000,700);
        auto* canvas=new CanvasItem(window.contentItem());canvas->setWidth(1000);canvas->setHeight(700);canvas->setController(&controller);canvas->restorePageView();canvas->setPenColor(Qt::red);canvas->setPenWidth(2);
        window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        if(window.rendererInterface()->graphicsApi()==QSGRendererInterface::Software)QSKIP("Run with the RHI backend to verify GPU geometry; software rendering does not support this custom mesh.");
        const auto screen=[&](QPointF point){return canvas->screenPoint(point).toPoint();};
        QTest::mousePress(&window,Qt::LeftButton,Qt::NoModifier,screen({20,60}));
        for(int i=1;i<=40;++i)QTest::mouseMove(&window,screen({i%2?190.:20.,60+i*.7}),0);
        const auto countInk=[&](const QImage& image){int count=0;for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x){const auto c=image.pixelColor(x,y);if(c.red()>200&&c.green()<150&&c.blue()<150)++count;}return count;};
        const auto preview=window.grabWindow();QVERIFY(!preview.isNull());const int before=countInk(preview);QVERIFY(before>1000);
        QTest::mouseRelease(&window,Qt::LeftButton,Qt::NoModifier,screen({20,88}),0);
        QCOMPARE(controller.page()->strokes.size(),std::size_t(1));QVERIFY(!canvas->drawing());
        const auto vertices=strokeDisplayMesh(controller.page()->strokes.back()).size();QVERIFY(vertices>0);qInfo()<<"Fast pen completed compact mesh vertices:"<<vertices;
        const auto finished=window.grabWindow();QVERIFY(!finished.isNull());const int after=countInk(finished);qInfo()<<"Ink pixels before/after release:"<<before<<after;QVERIFY(after>before*.9);
        QVERIFY(controller.shutdown());
    }
    void markerPreviewReusesUntouchedTiles(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();controller.setRecognitionEnabled(false);
        QQuickWindow window;window.resize(1000,700);
        auto* canvas=new MarkerInspectableCanvas(window.contentItem());canvas->setWidth(1000);canvas->setHeight(700);canvas->setController(&controller);canvas->restorePageView();canvas->setTool("marker");canvas->setMarkerColor(Qt::red);canvas->setMarkerOpacity(.35);
        window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto screen=[&](QPointF point){return canvas->screenPoint(point).toPoint();};
        const auto colorAt=[&](const QImage& image,QPointF point){const auto logical=canvas->screenPoint(point);return image.pixelColor(int(logical.x()*image.width()/window.width()),int(logical.y()*image.height()/window.height()));};
        const auto background=colorAt(window.grabWindow(),{50,40});
        QTest::mousePress(&window,Qt::LeftButton,Qt::NoModifier,screen({20,40}));
        QTest::mouseMove(&window,screen({160,40}));QVERIFY(!window.grabWindow().isNull());QVERIFY(canvas->tileCount.load()>1);
        QTest::mouseMove(&window,screen({180,40}));const auto preview=window.grabWindow();QVERIFY(!preview.isNull());QVERIFY(canvas->reusedTiles.load()>0);
        const auto ink=colorAt(preview,{50,40});qInfo()<<"Marker background/preview:"<<background<<ink;
        const double opacity=canvas->markerOpacity();
        QVERIFY(std::abs(ink.red()-(255*opacity+background.red()*(1-opacity)))<5);
        QVERIFY(std::abs(ink.green()-background.green()*(1-opacity))<5);QVERIFY(std::abs(ink.blue()-background.blue()*(1-opacity))<5);
        QTest::mouseRelease(&window,Qt::LeftButton,Qt::NoModifier,screen({180,40}));QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        const auto finished=colorAt(window.grabWindow(),{50,40});QVERIFY(std::abs(ink.green()-finished.green())<5);
        QVERIFY(controller.shutdown());
    }
    void rapidMouseStrokesAndLostGrabKeepInk(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();controller.setRecognitionEnabled(false);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();
        const auto start=canvas.screenPoint({30,40}),end=canvas.screenPoint({130,40});
        for(int i=0;i<20;++i){
            QMouseEvent press(i%2?QEvent::MouseButtonDblClick:QEvent::MouseButtonPress,start,start,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
            if(i%2)canvas.mouseDoubleClickEvent(&press);else canvas.mousePressEvent(&press);
            QVERIFY(canvas.drawing());
            QMouseEvent release(QEvent::MouseButtonRelease,end,end,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);canvas.mouseReleaseEvent(&release);
            QCOMPARE(controller.page()->strokes.size(),std::size_t(i+1));QVERIFY(!canvas.drawing());
            QVERIFY(length(controller.page()->strokes.back().samples.back().position-Point{130,40})<1e-6);
        }
        QMouseEvent press(QEvent::MouseButtonPress,start,start,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);canvas.mousePressEvent(&press);
        QMouseEvent move(QEvent::MouseMove,end,end,Qt::NoButton,Qt::LeftButton,Qt::NoModifier);canvas.mouseMoveEvent(&move);
        canvas.mouseUngrabEvent();QCOMPARE(controller.page()->strokes.size(),std::size_t(21));QVERIFY(!canvas.drawing());
        QVERIFY(controller.shutdown());
    }
    void mouseWheelZoomsAndModifiersPan(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QQmlApplicationEngine engine;engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);QVERIFY(canvas->setZoom(1.5));
        const auto position=canvas->mapToScene({canvas->width()/2+80,canvas->height()/2+35});
        const auto wheel=[&](int angle,Qt::KeyboardModifiers modifiers=Qt::ControlModifier,QPoint pixels={},bool horizontal=false){
            QWheelEvent event(position,window->mapToGlobal(position.toPoint()),pixels,horizontal?QPoint(angle,0):QPoint(0,angle),Qt::NoButton,modifiers,Qt::NoScrollPhase,false);QCoreApplication::sendEvent(window,&event);
        };
        const auto initial=canvas->viewportCenter();const double scale=canvas->zoom()*96/25.4;
        wheel(-120);QCOMPARE(canvas->zoom(),1.5);QCOMPARE(canvas->viewportCenter().x(),initial.x());QVERIFY(std::abs(canvas->viewportCenter().y()-initial.y()-60/scale)<1e-8);
        wheel(120);QVERIFY(QLineF(canvas->viewportCenter(),initial).length()<1e-8);
        wheel(-60);QVERIFY(std::abs(canvas->viewportCenter().y()-initial.y()-30/scale)<1e-8);
        const auto beforePixels=canvas->viewportCenter();wheel(0,Qt::ControlModifier,{10,-20});QCOMPARE(canvas->zoom(),1.5);QCOMPARE(canvas->viewportCenter().x(),beforePixels.x());QVERIFY(std::abs(canvas->viewportCenter().y()-beforePixels.y()-20/scale)<1e-8);
        const auto beforeHorizontal=canvas->viewportCenter();
        wheel(-120,Qt::AltModifier);QCOMPARE(canvas->zoom(),1.5);QCOMPARE(canvas->viewportCenter().y(),beforeHorizontal.y());QVERIFY(std::abs(canvas->viewportCenter().x()-beforeHorizontal.x()-60/scale)<1e-8);
        wheel(120,Qt::AltModifier);QVERIFY(QLineF(canvas->viewportCenter(),beforeHorizontal).length()<1e-8);
        wheel(0,Qt::AltModifier,{0,-20});QCOMPARE(canvas->viewportCenter().y(),beforeHorizontal.y());QVERIFY(std::abs(canvas->viewportCenter().x()-beforeHorizontal.x()-20/scale)<1e-8);
        const auto beforeNative=canvas->viewportCenter();wheel(-120,Qt::AltModifier,{},true);QCOMPARE(canvas->viewportCenter().y(),beforeNative.y());QVERIFY(std::abs(canvas->viewportCenter().x()-beforeNative.x()-60/scale)<1e-8);
        wheel(120,Qt::NoModifier,{},true);QVERIFY(QLineF(canvas->viewportCenter(),beforeNative).length()<1e-8);
        const auto anchor=[&]{return canvas->viewportCenter()+QPointF(80,35)/(canvas->zoom()*96/25.4);};const auto beforeZoom=anchor();
        wheel(120,Qt::NoModifier);QVERIFY(std::abs(canvas->zoom()-1.575)<1e-8);QVERIFY(QLineF(anchor(),beforeZoom).length()<1e-8);
        canvas->setProperty("wheelZoomEnabled",false);const auto disabledCenter=canvas->viewportCenter();wheel(120,Qt::NoModifier);QVERIFY(std::abs(canvas->zoom()-1.575)<1e-8);QCOMPARE(canvas->viewportCenter(),disabledCenter);
        QVERIFY(controller.shutdown());
    }
    void handCursorAndHoldShortcutRestorePreviousTool(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QQuickWindow window;window.resize(1000,700);
        InspectableCanvas canvas(window.contentItem());canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("marker");
        const auto key=[&](QEvent::Type type,bool repeat=false){QKeyEvent event(type,Qt::Key_H,Qt::NoModifier,"h",repeat);QCoreApplication::sendEvent(&canvas,&event);};
        key(QEvent::KeyPress);QCOMPARE(canvas.tool(),QString("hand"));QCOMPARE(canvas.cursor().shape(),Qt::OpenHandCursor);
        key(QEvent::KeyRelease,true);key(QEvent::KeyPress,true);QCOMPARE(canvas.tool(),QString("hand"));
        const auto before=canvas.viewportCenter();
        QMouseEvent press(QEvent::MouseButtonPress,{400,300},{400,300},Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);canvas.mousePressEvent(&press);QCOMPARE(canvas.cursor().shape(),Qt::ClosedHandCursor);
        QMouseEvent move(QEvent::MouseMove,{450,350},{450,350},Qt::NoButton,Qt::LeftButton,Qt::NoModifier);canvas.mouseMoveEvent(&move);QVERIFY(canvas.viewportCenter()!=before);
        QMouseEvent release(QEvent::MouseButtonRelease,{450,350},{450,350},Qt::LeftButton,Qt::NoButton,Qt::NoModifier);canvas.mouseReleaseEvent(&release);QCOMPARE(canvas.cursor().shape(),Qt::OpenHandCursor);
        key(QEvent::KeyRelease);QCOMPARE(canvas.tool(),QString("marker"));QCOMPARE(canvas.cursor().shape(),Qt::CrossCursor);QVERIFY(controller.page()->strokes.empty());
        QCOMPARE(window.cursor().shape(),Qt::CrossCursor);
        key(QEvent::KeyPress);QCOMPARE(window.cursor().shape(),Qt::OpenHandCursor);
        canvas.mousePressEvent(&press);QCOMPARE(window.cursor().shape(),Qt::ClosedHandCursor);
        key(QEvent::KeyRelease);QCOMPARE(window.cursor().shape(),Qt::CrossCursor);
        canvas.mouseReleaseEvent(&release);QVERIFY(controller.page()->strokes.empty());
        canvas.setTool("hand");key(QEvent::KeyPress);key(QEvent::KeyRelease);QCOMPARE(canvas.tool(),QString("hand"));QCOMPARE(canvas.cursor().shape(),Qt::OpenHandCursor);
        canvas.mousePressEvent(&press);QCOMPARE(canvas.cursor().shape(),Qt::ClosedHandCursor);canvas.cancelStroke();QCOMPARE(canvas.cursor().shape(),Qt::OpenHandCursor);
        canvas.setTool("eraser");QCOMPARE(canvas.cursor().shape(),Qt::PointingHandCursor);key(QEvent::KeyPress);QCOMPARE(canvas.cursor().shape(),Qt::OpenHandCursor);key(QEvent::KeyRelease);QCOMPARE(canvas.cursor().shape(),Qt::PointingHandCursor);
        canvas.setTool("pen");key(QEvent::KeyPress);canvas.setEnabled(false);QCOMPARE(canvas.tool(),QString("pen"));QCOMPARE(canvas.cursor().shape(),Qt::CrossCursor);
        QVERIFY(controller.shutdown());
    }
    void holdHandDoesNotInterceptTextFields(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QQmlApplicationEngine engine;engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);canvas->setTool("pen");canvas->forceActiveFocus();
        QTest::keyPress(window,Qt::Key_H);QCOMPARE(canvas->tool(),QString("hand"));
        auto* title=findVisualItem(window->contentItem(),"projectTitleArea");QVERIFY(title);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,title->mapToScene({10,10}).toPoint());
        auto* input=findVisualItem(window->contentItem(),"projectTitleInput");QVERIFY(input);QTRY_VERIFY(input->hasActiveFocus());QCOMPARE(canvas->tool(),QString("pen"));
        QTest::keyRelease(window,Qt::Key_H);input->setProperty("text","");QTest::keyClick(window,Qt::Key_H);QCOMPARE(input->property("text").toString().toLower(),QString("h"));QCOMPARE(canvas->tool(),QString("pen"));
        QTest::keyClick(window,Qt::Key_Escape);canvas->forceActiveFocus();QTest::keyPress(window,Qt::Key_H);QCOMPARE(canvas->tool(),QString("hand"));
        QEvent deactivate(QEvent::WindowDeactivate);QCoreApplication::sendEvent(window,&deactivate);QCOMPARE(canvas->tool(),QString("pen"));QTest::keyRelease(window,Qt::Key_H);
        QVERIFY(controller.shutdown());
    }
    void linuxTabletSideButtonsEraseTemporarilyAndSelectPen(){
#ifndef Q_OS_LINUX
        QSKIP("Linux stylus side-button defaults");
#endif
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();controller.setRecognitionEnabled(false);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("marker");
        QPointingDevice pen("Wacom pen",1,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,3);
        const auto position=canvas.screenPoint({50,50});
        const auto send=[&](QEvent::Type type,double pressure,Qt::MouseButton button,Qt::MouseButtons buttons,QPointF local){
            QTabletEvent event(type,&pen,local,local,pressure,0,0,0,0,0,Qt::NoModifier,button,buttons);QCoreApplication::sendEvent(&canvas,&event);
        };
        StrokeObject ink;ink.id=newId();ink.samples={{{50,50},1}};controller.addStroke(ink);
        send(QEvent::TabletPress,0,Qt::RightButton,Qt::RightButton,position);QCOMPARE(canvas.tool(),QString("eraser"));QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        send(QEvent::TabletMove,0,Qt::NoButton,Qt::RightButton,position);QVERIFY(!canvas.drawing());QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        send(QEvent::TabletPress,.5,Qt::LeftButton,Qt::LeftButton|Qt::RightButton,position);
        send(QEvent::TabletRelease,0,Qt::LeftButton,Qt::RightButton,position);QVERIFY(controller.page()->strokes.empty());QCOMPARE(canvas.tool(),QString("eraser"));
        // Some drivers include the released button in buttons(); button() is authoritative.
        send(QEvent::TabletRelease,0,Qt::RightButton,Qt::RightButton,{-10,-10});QCOMPARE(canvas.tool(),QString("marker"));
        send(QEvent::TabletPress,0,Qt::MiddleButton,Qt::MiddleButton,position);QCOMPARE(canvas.tool(),QString("pen"));
        send(QEvent::TabletRelease,0,Qt::MiddleButton,Qt::NoButton,position);QCOMPARE(canvas.tool(),QString("pen"));QVERIFY(controller.page()->strokes.empty());
        canvas.setTool("marker");send(QEvent::TabletPress,0,Qt::RightButton,Qt::RightButton,position);
        QTabletEvent leave(QEvent::TabletLeaveProximity,&pen,position,position,0,0,0,0,0,0,Qt::NoModifier,Qt::NoButton,Qt::NoButton);QCoreApplication::sendEvent(QGuiApplication::instance(),&leave);QCOMPARE(canvas.tool(),QString("marker"));
        send(QEvent::TabletPress,0,Qt::RightButton,Qt::RightButton,position);canvas.setEnabled(false);QCOMPARE(canvas.tool(),QString("marker"));canvas.setEnabled(true);
        // Mouse buttons keep their existing behavior.
        QMouseEvent mouse(QEvent::MouseButtonPress,position,position,Qt::RightButton,Qt::RightButton,Qt::NoModifier);canvas.mousePressEvent(&mouse);QCOMPARE(canvas.tool(),QString("marker"));
        QVERIFY(controller.shutdown());
    }
    void linuxTabletSideButtonsSwitchDuringContact(){
#ifndef Q_OS_LINUX
        QSKIP("Linux stylus side-button defaults");
#endif
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();controller.setRecognitionEnabled(false);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("marker");
        QPointingDevice pen("Wacom pen",1,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,3);
        const auto position=canvas.screenPoint({50,50});
        const auto send=[&](QEvent::Type type,double pressure,Qt::MouseButton button,Qt::MouseButtons buttons){
            QTabletEvent event(type,&pen,position,position,pressure,0,0,0,0,0,Qt::NoModifier,button,buttons);QCoreApplication::sendEvent(&canvas,&event);
        };
        send(QEvent::TabletPress,.5,Qt::LeftButton,Qt::LeftButton);QVERIFY(canvas.drawing());
        send(QEvent::TabletPress,.5,Qt::RightButton,Qt::LeftButton|Qt::RightButton);QCOMPARE(canvas.tool(),QString("eraser"));
        send(QEvent::TabletRelease,.5,Qt::RightButton,Qt::LeftButton);QCOMPARE(canvas.tool(),QString("marker"));QVERIFY(canvas.drawing());
        send(QEvent::TabletRelease,0,Qt::LeftButton,Qt::NoButton);QVERIFY(!canvas.drawing());QVERIFY(controller.page()->strokes.back().marker);
        send(QEvent::TabletPress,.5,Qt::LeftButton,Qt::LeftButton);
        send(QEvent::TabletPress,.5,Qt::MiddleButton,Qt::LeftButton|Qt::MiddleButton);QCOMPARE(canvas.tool(),QString("pen"));QVERIFY(canvas.drawing());
        send(QEvent::TabletRelease,.5,Qt::MiddleButton,Qt::LeftButton);QCOMPARE(canvas.tool(),QString("pen"));QVERIFY(canvas.drawing());
        send(QEvent::TabletRelease,0,Qt::LeftButton,Qt::NoButton);QVERIFY(!canvas.drawing());QVERIFY(!controller.page()->strokes.back().marker);
        QVERIFY(controller.shutdown());
    }
    void nativeTabletEraserRestoresToolAndDoesNotEraseInHover(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();controller.setRecognitionEnabled(false);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("marker");
        QPointingDevice pen("Wacom pen",1,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,3);
        QPointingDevice eraser("Wacom eraser",2,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Eraser,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,3);
        StrokeObject ink;ink.id=newId();ink.samples={{{50,50},1}};controller.addStroke(ink);
        const auto position=canvas.screenPoint({50,50});
        const auto send=[&](QEvent::Type type,const QPointingDevice& device,double pressure,Qt::MouseButton button,Qt::MouseButtons buttons){
            QTabletEvent event(type,&device,position,position,pressure,0,0,0,0,0,Qt::NoModifier,button,buttons);QCoreApplication::sendEvent(&canvas,&event);
        };
        send(QEvent::TabletPress,eraser,0,Qt::RightButton,Qt::RightButton);QCOMPARE(canvas.tool(),QString("eraser"));QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        send(QEvent::TabletMove,eraser,0,Qt::NoButton,Qt::RightButton);QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        send(QEvent::TabletPress,eraser,.5,Qt::LeftButton,Qt::LeftButton|Qt::RightButton);
        send(QEvent::TabletRelease,eraser,0,Qt::LeftButton,Qt::NoButton);QVERIFY(controller.page()->strokes.empty());
        send(QEvent::TabletMove,pen,0,Qt::NoButton,Qt::NoButton);QCOMPARE(canvas.tool(),QString("marker"));
        controller.undo();QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        send(QEvent::TabletMove,eraser,0,Qt::NoButton,Qt::NoButton);QCOMPARE(canvas.tool(),QString("eraser"));
        QTabletEvent leave(QEvent::TabletLeaveProximity,&eraser,position,position,0,0,0,0,0,0,Qt::NoModifier,Qt::NoButton,Qt::NoButton);QCoreApplication::sendEvent(QGuiApplication::instance(),&leave);QCOMPARE(canvas.tool(),QString("marker"));
        canvas.setTool("eraser");send(QEvent::TabletMove,pen,0,Qt::NoButton,Qt::NoButton);QCOMPARE(canvas.tool(),QString("eraser"));
        QVERIFY(controller.shutdown());
    }
    void fastTabletContactRecoversAfterZeroPressurePress(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();controller.setRecognitionEnabled(false);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();
        QPointingDevice pen("Pen",1,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,3);
        const auto send=[&](QEvent::Type type,Point point,double pressure,Qt::MouseButtons buttons){
            const auto position=canvas.screenPoint({point.x,point.y});
            QTabletEvent event(type,&pen,position,position,pressure,0,0,0,0,0,Qt::NoModifier,type==QEvent::TabletMove?Qt::NoButton:Qt::LeftButton,buttons);QCoreApplication::sendEvent(&canvas,&event);
        };
        for(const QString tool:{QString("pen"),QString("marker")}){
            canvas.setTool(tool);
            send(QEvent::TabletPress,{20,30},0,Qt::LeftButton);
            send(QEvent::TabletMove,{25,30},.7,Qt::LeftButton);
            QVERIFY(canvas.drawing());
            for(int i=0;i<1000;++i)send(QEvent::TabletMove,{25+i*.1,30+std::sin(i*.05)},.7,Qt::LeftButton);
            send(QEvent::TabletRelease,{130,30},0,Qt::NoButton);
            QVERIFY(!canvas.drawing());QVERIFY(!controller.page()->strokes.empty());
            const auto& stroke=controller.page()->strokes.back();QVERIFY(stroke.samples.size()>1000);QVERIFY(length(stroke.samples.back().position-Point{130,30})<1e-6);
        }
        QCOMPARE(controller.page()->strokes.size(),std::size_t(2));
        // A stream whose initial press was omitted must recover as well.
        send(QEvent::TabletMove,{40,40},.7,Qt::LeftButton);send(QEvent::TabletRelease,{100,40},0,Qt::NoButton);
        QCOMPARE(controller.page()->strokes.size(),std::size_t(3));
        QVERIFY(controller.shutdown());
    }
    void tabletEraserCanSwitchDuringContact(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();controller.setRecognitionEnabled(false);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();
        QPointingDevice pen("Pen",1,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,3);
        QPointingDevice eraser("Eraser",2,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Eraser,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,3);
        const auto position=canvas.screenPoint({50,50});
        const auto send=[&](QEvent::Type type,const QPointingDevice& device,double pressure){
            QTabletEvent event(type,&device,position,position,pressure,0,0,0,0,0,Qt::NoModifier,type==QEvent::TabletMove?Qt::NoButton:Qt::LeftButton,type==QEvent::TabletRelease?Qt::NoButton:Qt::LeftButton);QCoreApplication::sendEvent(&canvas,&event);
        };
        send(QEvent::TabletPress,pen,.5);send(QEvent::TabletMove,eraser,.5);QCOMPARE(canvas.tool(),QString("eraser"));
        send(QEvent::TabletMove,pen,.5);QCOMPARE(canvas.tool(),QString("pen"));QVERIFY(controller.page()->strokes.empty());
        send(QEvent::TabletRelease,pen,0);QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        controller.undo();QVERIFY(controller.page()->strokes.empty());controller.undo();QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        QVERIFY(controller.shutdown());
    }
    void pageViewsAreIndependentAndSessionOnly(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();
        const double initialZoom=canvas.zoom();QVERIFY(canvas.setZoom(1.7));canvas.setTool("hand");
        QMouseEvent press(QEvent::MouseButtonPress,{400,300},{400,300},Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);canvas.mousePressEvent(&press);
        QMouseEvent move(QEvent::MouseMove,{470,110},{470,110},Qt::NoButton,Qt::LeftButton,Qt::NoModifier);canvas.mouseMoveEvent(&move);
        QMouseEvent release(QEvent::MouseButtonRelease,{470,110},{470,110},Qt::LeftButton,Qt::NoButton,Qt::NoModifier);canvas.mouseReleaseEvent(&release);
        const auto firstCenter=canvas.viewportCenter();controller.addPage();QCOMPARE(controller.currentPage(),1);QCOMPARE(canvas.zoom(),1.7);
        QVERIFY(std::abs(canvas.screenPoint({0,0}).y()-40)<1e-8);
        QVERIFY(canvas.setZoom(2.4));const auto secondCenter=canvas.viewportCenter();
        controller.selectPage(0);QCOMPARE(canvas.zoom(),1.7);QVERIFY(QLineF(firstCenter,canvas.viewportCenter()).length()<1e-8);
        controller.selectPage(1);QCOMPARE(canvas.zoom(),2.4);QVERIFY(QLineF(secondCenter,canvas.viewportCenter()).length()<1e-8);
        const auto filename=directory.filePath("views.board");controller.saveAs(QUrl::fromLocalFile(filename));QTRY_VERIFY(!controller.busy());
        QTemporaryDir freshDirectory;AppController fresh(nullptr,freshDirectory.path());fresh.openPath(filename);QTRY_VERIFY(fresh.active());QTRY_VERIFY(!fresh.busy());
        InspectableCanvas reopened;reopened.setWidth(1000);reopened.setHeight(700);reopened.setController(&fresh);reopened.restorePageView();QCOMPARE(reopened.zoom(),initialZoom);
        QVERIFY(fresh.shutdown());QVERIFY(controller.shutdown());
    }
    void handwritingFilterReducesJitterWithoutFilteringGuides(){
        InputManager filter;double error=0;
        for(int i=0;i<100;++i){PointerSample sample{{i*.04,(i%2?.15:-.15)},.7};sample.timestamp=100+i*8;
            const auto filtered=filter.filter(sample,true);if(i>20)error+=std::abs(filtered.position.y);}
        QVERIFY(error/79<.08);
        filter.reset();PointerSample start{{0,0},.2};start.timestamp=100;filter.filter(start,true);
        PointerSample fast{{10,0},.8};fast.timestamp=110;const auto moved=filter.filter(fast,true);QVERIFY(moved.position.x>7.5);QVERIFY(moved.position.x<=10);
        filter.reset();QCOMPARE(filter.filter(fast,true).position.x,10.);
        PointerSample guide{{3,4},.5};QCOMPARE(filter.filter(guide).position.x,3.);QCOMPARE(filter.filter(guide).position.y,4.);
        QTemporaryDir directory;AppController controller(nullptr,directory.path());QCOMPARE(controller.holdDelay(),1000);QVERIFY(controller.shutdown());
    }
    void highZoomRetainsVectorGeometryAndLayerOrder(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();QTRY_VERIFY(!controller.busy());
        auto background=controller.background();background["gridType"]=int(GridType::None);controller.setBackground(background);
        ShapeObject circle;circle.id=newId();circle.kind=ShapeKind::Circle;circle.center={105,148.5};circle.radiusX=circle.radiusY=20;circle.properties.zIndex=1;
        controller.addShape(circle);auto second=circle;second.id=newId();second.radiusX=second.radiusY=40;second.properties.zIndex=2;controller.addShape(second);
        InspectableCanvas canvas;canvas.setWidth(800);canvas.setHeight(600);canvas.setController(&controller);canvas.fitPage();
        std::unique_ptr<QSGNode> scene(canvas.updatePaintNode(nullptr,nullptr));auto* clip=scene->firstChild()->nextSibling();
        auto* first=clip->firstChild();auto* last=clip->lastChild();QVERIFY(first!=last);QCOMPARE(clip->childCount(),2);
        auto* border=static_cast<QSGGeometryNode*>(first->lastChild());auto* geometry=border->geometry();QCOMPARE(geometry->vertexCount(),128*6);
        QElapsedTimer timer;timer.start();
        for(int i=0;i<300;++i){QVERIFY(canvas.setZoom(2+(i%61)*.1));scene.reset(canvas.updatePaintNode(scene.release(),nullptr));
            QCOMPARE(clip->firstChild(),first);QCOMPARE(clip->lastChild(),last);QCOMPARE(border->geometry(),geometry);}
        qInfo()<<"300 vector scene updates at 200–800% zoom:"<<timer.nsecsElapsed()/1000000.<<"ms (CPU scene synchronization)";
        second=controller.page()->shapes.back();auto moved=second;moved.properties.zIndex=-1;++moved.properties.revision;
        controller.changeObjects({{CanvasObject(second),CanvasObject(moved)}},CommandKind::ChangeStyle);
        scene.reset(canvas.updatePaintNode(scene.release(),nullptr));QCOMPARE(clip->lastChild(),first);QCOMPARE(clip->childCount(),2);
        controller.undo();scene.reset(canvas.updatePaintNode(scene.release(),nullptr));QCOMPARE(clip->firstChild(),first);QCOMPARE(clip->childCount(),2);
        QVERIFY(controller.shutdown());
    }
    void zoomReusesErasedShapeTexturesUntilSettled(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();QTRY_VERIFY(!controller.busy());
        QQuickWindow window;window.resize(800,700);auto* canvas=new ZoomInspectableCanvas(window.contentItem());canvas->setWidth(800);canvas->setHeight(700);canvas->setController(&controller);
        ShapeObject circle;circle.id=newId();circle.kind=ShapeKind::Circle;circle.center={105,148.5};circle.radiusX=circle.radiusY=20;
        for(int i=0;i<400;++i){Point p{105+(i%20)*.5,148.5+(i/20)*.5};circle.erasedRegions.push_back({p,p,.5,i%3==0});}
        controller.addShape(circle);canvas->fitPage();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));QVERIFY(canvas->setZoom(2));QTest::qWait(220);QVERIFY(canvas->tileWidth>0);
        const auto initialWidth=canvas->tileWidth;const int frames=canvas->renderedFrames;QElapsedTimer timer;timer.start();
        for(int i=0;i<10;++i){canvas->zoomBy(1.05);QTest::qWait(12);QCOMPARE(canvas->tileWidth,initialWidth);}
        QVERIFY(canvas->renderedFrames>frames);qInfo()<<"10 zoom steps with cached mask textures:"<<timer.elapsed()<<"ms (includes 120 ms of event waits)";
        QTRY_VERIFY(canvas->tileWidth<initialWidth);QCOMPARE(controller.page()->shapes[0].erasedRegions.size(),circle.erasedRegions.size());
        // Zooming back out also updates the viewport and remains bounded.
        for(int i=0;i<10;++i){canvas->zoomBy(1/1.05);QTest::qWait(12);}QTRY_COMPARE(canvas->tileWidth,initialWidth);
        window.hide();delete canvas;QVERIFY(controller.shutdown());
    }
    void selectedMarkerStyleAndOpacity(){
        QTemporaryDir dir;AppController controller(nullptr,dir.path());QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());window->resize(1450,850);
        QVERIFY(QTest::qWaitForWindowExposed(window));controller.newDefault();QTRY_VERIFY(!controller.busy());
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);
        StrokeObject marker;marker.id=newId();marker.marker=true;marker.style.rgba=0x12345633;
        marker.style.minWidthMm=marker.style.maxWidthMm=4;marker.samples={{{60,110},1},{{150,110},1}};
        controller.addStroke(marker);
        ShapeObject highlight;highlight.id=newId();highlight.kind=ShapeKind::Rectangle;
        highlight.vertices={{60,140},{150,140},{150,145},{60,145}};highlight.style.rgba=0;highlight.fillOpacity=.3;highlight.fillRgba=0x123456ff;
        controller.addShape(highlight);
        canvas->setTool("select");
        auto selectAt=[&](double y){QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,canvas->mapToScene(canvas->screenPoint({105,y})).toPoint());};
        selectAt(110);
        auto* style=findVisualItem(window->contentItem(),"selectedLineStyle");QVERIFY(style);
        auto* slider=findVisualItem(window->contentItem(),"selectedMarkerOpacity");QVERIFY(slider);
        QTRY_VERIFY(slider->isVisible());QCOMPARE(slider->property("value").toDouble(),.2);
        QCOMPARE(style->property("displayText").toString(),QString("Contínuo"));
        const auto toolOpacity=canvas->markerOpacity();
        QVERIFY(QTest::qWaitFor([&]{return slider->width()>100 && slider->mapToScene({0,0}).x()>300;}));
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,slider->mapToScene({slider->width()-1,slider->height()/2}).toPoint());
        QTRY_COMPARE(controller.page()->strokes.front().style.rgba,0x123456ffu);
        QCOMPARE(canvas->markerOpacity(),toolOpacity);
        controller.undo();QTRY_COMPARE(slider->property("value").toDouble(),.2);
        canvas->setSelectedColor(QColor("#abcdef"));QCOMPARE(controller.page()->strokes.front().style.rgba,0xabcdef33u);
        canvas->setSelectedPattern(2);QCOMPARE(style->property("displayText").toString(),QString("Pontilhado"));
        selectAt(142);QTRY_COMPARE(canvas->selectedFill(),.3);
        QVERIFY(!slider->isVisible());QCOMPARE(style->property("displayText").toString(),QString("Contínuo"));
        QVERIFY(controller.shutdown());
    }
    void selectedContourPatternsAndIncircle(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);
        engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        controller.newDefault();QTRY_VERIFY(!controller.busy());auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);
        ShapeObject triangle;triangle.id=newId();triangle.kind=ShapeKind::Triangle;triangle.vertices={{70,100},{140,100},{105,160}};triangle.style.pattern=LinePattern::Dashed;controller.addShape(triangle);
        canvas->setTool("select");QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,canvas->mapToScene(canvas->screenPoint({105,120})).toPoint());QCOMPARE(canvas->selectedCount(),1);QCOMPARE(canvas->selectedPattern(),1);
        window->resize(1600,950);
        auto* contour=findVisualItem(window->contentItem(),"selectedLineStyle");QVERIFY(contour);
        auto* menu=contour->property("popup").value<QObject*>();QVERIFY(menu);
        QVERIFY(QMetaObject::invokeMethod(menu,"open"));QTRY_VERIFY(menu->property("opened").toBool());QVERIFY(!canvas->isEnabled());
        auto* list=menu->property("contentItem").value<QQuickItem*>();QVERIFY(list);
        const auto option=list->mapToScene({list->width()/2,list->height()/6}).toPoint();
        QPointingDevice pen("Dropdown pen",853,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,1);
        auto sendPen=[&](QEvent::Type type,QPoint position){
            const bool release=type==QEvent::TabletRelease;
            const auto button=type==QEvent::TabletMove?Qt::NoButton:Qt::LeftButton;
            QTabletEvent event(type,&pen,position,window->mapToGlobal(position),release?0.:.5,0,0,0,0,0,Qt::NoModifier,button,release?Qt::NoButton:Qt::LeftButton);
            QCoreApplication::sendEvent(window,&event);
        };
        sendPen(QEvent::TabletPress,option);sendPen(QEvent::TabletRelease,option);
        QCOMPARE(canvas->selectedCount(),1);
        if(menu->property("visible").toBool())QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,option);
        QTRY_VERIFY(!menu->property("visible").toBool());QTRY_VERIFY(canvas->isEnabled());
        QCOMPARE(canvas->selectedCount(),1);QCOMPARE(canvas->selectedPattern(),0);
        QVERIFY(QMetaObject::invokeMethod(menu,"open"));QTRY_VERIFY(menu->property("opened").toBool());
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,QPoint(30,window->height()-100));
        QTRY_VERIFY(!menu->property("visible").toBool());QCOMPARE(canvas->selectedCount(),1);
        auto* widthField=findVisualItem(window->contentItem(),"selectedWidthField");QVERIFY(widthField);
        const auto start=widthField->mapToScene({widthField->width()/2,widthField->height()/2}).toPoint();
        const auto overBoard=start+QPoint(80,130);
        QVERIFY(canvas->contains(canvas->mapFromScene(overBoard)));
        const auto initialWidth=canvas->selectedWidth();
        sendPen(QEvent::TabletPress,start);
        sendPen(QEvent::TabletMove,start+QPoint(24,0));
        sendPen(QEvent::TabletMove,overBoard);
        QCOMPARE(canvas->selectedCount(),1);QVERIFY(canvas->selectedWidth()>initialWidth);
        QTRY_VERIFY(QGuiApplication::overrideCursor());
        QCOMPARE(QGuiApplication::overrideCursor()->shape(),Qt::SizeHorCursor);
        const auto intermediateWidth=canvas->selectedWidth();
        window->setCursor(QCursor(Qt::ArrowCursor));
        QCOMPARE(QGuiApplication::overrideCursor()->shape(),Qt::SizeHorCursor);
        sendPen(QEvent::TabletMove,overBoard+QPoint(40,0));
        QVERIFY(canvas->selectedWidth()>intermediateWidth);
        sendPen(QEvent::TabletRelease,overBoard+QPoint(40,0));
        QTRY_VERIFY(!QGuiApplication::overrideCursor());
        QCOMPARE(canvas->selectedCount(),1);
        auto* selectionBar=findVisualItem(window->contentItem(),"selectionOptionsBar");QVERIFY(selectionBar);QVERIFY(QMetaObject::invokeMethod(findVisualItem(selectionBar,"selectionMoreOptionsButton"),"clicked"));QCoreApplication::processEvents();
        for(int pattern:{0,2,1}){
            auto* style=findVisualItem(window->contentItem(),"selectedLineStyle");QVERIFY(style);QVERIFY(style->isVisible());
            QVERIFY(QMetaObject::invokeMethod(style,"activated",Q_ARG(int,pattern)));
            QCOMPARE(canvas->selectedPattern(),pattern);QCOMPARE(int(controller.page()->shapes[0].style.pattern),pattern);
        }
        controller.undo();QCOMPARE(canvas->selectedPattern(),2);controller.redo();QCOMPARE(canvas->selectedPattern(),1);canvas->setSelectedPattern(99);QCOMPARE(canvas->selectedPattern(),1);
        auto* dashField=findVisualItem(window->contentItem(),"selecteddashLengthField");QVERIFY(dashField);QVERIFY(dashField->isVisible());dashField->setProperty("text","2.75");QVERIFY(QMetaObject::invokeMethod(dashField,"editingFinished"));QCOMPARE(canvas->selectedDashLength(),2.75);
        canvas->setSelectedDashLength(1.75);QCOMPARE(dashField->property("text").toString(),QLocale().toString(1.75,'f',2));
        for(const auto& input:std::vector<std::pair<QString,double>>{{"2.2",2.2},{"2,2",2.2},{"0.5",.5},{"0,5",.5}}){
            dashField->forceActiveFocus();QTest::keyClick(window,Qt::Key_A,Qt::ControlModifier);for(const auto character:input.first)QTest::keyClick(window,character.toLatin1());QTest::keyClick(window,Qt::Key_Return);
            QCOMPARE(canvas->selectedDashLength(),input.second);QCOMPARE(dashField->property("text").toString(),QLocale().toString(input.second,'f',2));
        }
        canvas->setSelectedPattern(2);auto* dotField=findVisualItem(window->contentItem(),"selecteddotSpacingField");QVERIFY(dotField);QVERIFY(dotField->isVisible());QVERIFY(!dashField->isVisible());dotField->setProperty("text","0.65");QVERIFY(QMetaObject::invokeMethod(dotField,"editingFinished"));QCOMPARE(canvas->selectedDotSpacing(),.65);
        canvas->setSelectedPattern(1);
        QCoreApplication::processEvents();
        auto* inscribed=findVisualItem(window->contentItem(),"construct_incircle");QVERIFY(inscribed);QVERIFY(QMetaObject::invokeMethod(inscribed,"clicked"));
        QCOMPARE(controller.page()->shapes.size(),std::size_t(2));const auto circle=controller.page()->shapes.back();QCOMPARE(circle.kind,ShapeKind::Circle);
        for(int i=0;i<3;++i)QVERIFY(std::abs(distanceToSegment(circle.center,triangle.vertices[i],triangle.vertices[(i+1)%3])-circle.radiusX)<1e-8);
        controller.undo();QCOMPARE(controller.page()->shapes.size(),std::size_t(1));controller.redo();QCOMPARE(controller.page()->shapes.size(),std::size_t(2));
        controller.setTheme("Dark");window->resize(760,600);QTest::qWait(100);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,canvas->mapToScene(canvas->screenPoint({105,120})).toPoint());QTest::qWait(50);auto* panel=findVisualItem(window->contentItem(),"selectionOptionsBar");QVERIFY(panel);QVERIFY(panel->isVisible());QVERIFY(panel->mapToScene({0,panel->height()}).y()<=canvas->mapToScene({0,0}).y());
        auto* duplicate=findVisualItem(window->contentItem(),"duplicateSelectionButton");QVERIFY(duplicate);QVERIFY(duplicate->mapToScene({0,duplicate->height()}).y()<=window->height());
        QDir().mkpath("screenshots");QVERIFY(window->grabWindow().save("screenshots/object-properties-organized.png"));QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
    }
    void bucketFillErasesLocallyAndRestores(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);
        engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));controller.newDefault();QTRY_VERIFY(!controller.busy());
        auto background=controller.background();background["color"]="#000000";background["gridType"]=int(GridType::None);controller.setBackground(background);
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);QVERIFY(canvas->setZoom(3));
        StrokeObject boundary;boundary.id=newId();boundary.samples={{{90,135}},{{120,135}},{{120,165}},{{90,165}},{{90,135}}};controller.addStroke(boundary);
        controller.fillRegion({105,150},Qt::white,.25);QTRY_VERIFY(!controller.documentBusy());QCOMPARE(controller.page()->images.size(),std::size_t(1));const auto original=controller.page()->images.front();QVERIFY(original.inkFill);
        const auto screen=[&](QPointF p){return canvas->mapToScene(canvas->screenPoint(p)).toPoint();};
        const auto sample=[&](QPointF p){QTest::qWait(50);const auto image=window->grabWindow();const auto point=screen(p);return image.pixelColor(int(point.x()*image.width()/double(window->width())),int(point.y()*image.height()/double(window->height()))).red();};
        canvas->setTool("hand");QCOMPARE(sample({105,150}),64);
        canvas->setTool("eraser");canvas->setEraserRadius(1);
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,screen({102,150}));
        for(int i=0;i<=10;++i)QTest::mouseMove(window,screen({102+i*.6,150}));
        QCOMPARE(sample({105,150}),0);QCOMPARE(sample({105,152}),64); // live preview before release
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,screen({108,150}));canvas->setTool("hand");
        QCOMPARE(controller.page()->images.size(),std::size_t(1));QCOMPARE(controller.page()->images.front().id,original.id);QVERIFY(controller.page()->images.front().png==original.png);QVERIFY(!controller.page()->images.front().erasedRegions.empty());
        controller.undo();QCOMPARE(sample({105,150}),64);controller.redo();QCOMPARE(sample({105,150}),0);
        canvas->setTool("eraser");QTest::mouseClick(window,Qt::LeftButton,Qt::ShiftModifier,screen({105,150}));canvas->setTool("hand");QCOMPARE(sample({105,150}),64);QCOMPARE(sample({102,150}),0);
        for(int i=0;i<3;++i){canvas->setTool("eraser");QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,screen({105,150}));canvas->setTool("hand");QCOMPARE(sample({105,150}),0);QCOMPARE(sample({105,152}),64);}
        const auto filename=directory.filePath("erased-fill.board");controller.saveAs(QUrl::fromLocalFile(filename));QTRY_VERIFY(!controller.busy());const auto loaded=ProjectStore::load(filename);QVERIFY2(bool(loaded),qPrintable(loaded.error));const auto& imageObject=loaded.project.pages[0].images.front();QVERIFY(imageObject.erasedRegions.empty());QVERIFY(imageObject.eraseMask);
        QImage exported(840,1188,QImage::Format_ARGB32_Premultiplied);exported.fill(Qt::transparent);QPainter painter(&exported);painter.scale(4,4);QVERIFY(paintPage(painter,loaded.project.pages[0],4).isEmpty());painter.end();QCOMPARE(exported.pixelColor(420,600).red(),0);QCOMPARE(exported.pixelColor(420,608).red(),64);
        const auto moved=std::get<ImageObject>(transformed(CanvasObject(imageObject),{0,0},{5,0},1,1,.3));QVERIFY(length(moved.eraseMask->corners.front()-rotatePoint(imageObject.eraseMask->corners.front(),{0,0},.3)-Point{5,0})<1e-8);
        // Only tiles touched by the brush are recomposed, including rotated fills.
        ShapeRasterCache cache;auto fill=imageObject;const auto bitmap=controller.image(fill.id);cache.update(fill,bitmap,16,QRectF(80,120,60,60));const auto allocated=cache.tiles().size();
        for(int i=0;i<100;++i){fill.erasedRegions.push_back({{105,150},{105.2,150},.5,bool(i%2)});cache.update(fill,bitmap,16,QRectF(80,120,60,60));QVERIFY(cache.updatedTiles()<=4);QCOMPARE(cache.tiles().size(),allocated);}
        QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
    }
    void markerErasingPreservesOpacityAndRestoresLocally(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));controller.newDefault();QTRY_VERIFY(!controller.busy());
        auto background=controller.background();background["color"]="#000000";background["gridType"]=int(GridType::None);controller.setBackground(background);
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);QVERIFY(canvas->setZoom(3));
        StrokeObject marker;marker.id=newId();marker.marker=true;marker.style.rgba=0xffffff1a;marker.style.minWidthMm=marker.style.maxWidthMm=10;
        // Retraced segments share one opacity, including after a partial cut.
        marker.samples={{{85,148.5}},{{125,148.5}},{{85,148.5}}};controller.addStroke(marker);
        const auto screen=[&](QPointF p){return canvas->mapToScene(canvas->screenPoint(p)).toPoint();};
        const auto sample=[&](QPointF p){QTest::qWait(50);const auto image=window->grabWindow();if(image.isNull())return -1;const auto point=screen(p);return image.pixelColor(int(point.x()*image.width()/double(window->width())),int(point.y()*image.height()/double(window->height()))).red();};
        canvas->setTool("hand");QCOMPARE(sample({105,148.5}),26);
        const auto gesture=[&](Qt::KeyboardModifiers modifiers){canvas->setTool("eraser");canvas->setEraserRadius(1);QTest::mouseClick(window,Qt::LeftButton,modifiers,screen({105,148.5}));canvas->setTool("hand");};
        for(int pass=0;pass<3;++pass){gesture(Qt::NoModifier);QCOMPARE(sample({105,148.5}),0);QCOMPARE(sample({105,151}),26);QCOMPARE(sample({112,148.5}),26);}
        QCOMPARE(controller.page()->strokes.size(),std::size_t(1));QCOMPARE(controller.page()->strokes[0].id,marker.id);QCOMPARE(controller.page()->strokes[0].samples.size(),marker.samples.size());QVERIFY(controller.page()->erasedInk.empty());
        gesture(Qt::ShiftModifier);QCOMPARE(sample({105,148.5}),26);QCOMPARE(sample({105,151}),26);
        controller.undo();QCOMPARE(sample({105,148.5}),0);controller.redo();QCOMPARE(sample({105,148.5}),26);
        gesture(Qt::ControlModifier);QCOMPARE(sample({105,148.5}),0);
        const auto filename=directory.filePath("masked-marker.board");controller.saveAs(QUrl::fromLocalFile(filename));QTRY_VERIFY(!controller.busy());
        const auto loaded=ProjectStore::load(filename);QVERIFY2(bool(loaded),qPrintable(loaded.error));
        const auto& saved=loaded.project.pages[0].strokes[0];QVERIFY(saved.marker);QVERIFY(saved.erasedRegions.empty());QVERIFY(saved.eraseMask);QVERIFY(!controller.page()->strokes[0].erasedRegions.empty());
        const auto& page=loaded.project.pages[0];QImage image(840,1188,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);QPainter painter(&image);painter.scale(4,4);QVERIFY(paintPage(painter,page,4).isEmpty());painter.end();
        QCOMPARE(image.pixelColor(420,594).red(),0);QCOMPARE(image.pixelColor(420,604).red(),26);
        auto moved=std::get<StrokeObject>(transformed(CanvasObject(saved),{0,0},{5,0},1,1,0));QCOMPARE(moved.eraseMask->corners.front().x,saved.eraseMask->corners.front().x+5);
        QVERIFY(controller.shutdown());
    }
    void nativeShapeMaskSceneGraph(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());QQmlApplicationEngine engine;
        QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));controller.newDefault();QTRY_VERIFY(!controller.busy());
        auto background=controller.background();background["color"]="#000000";background["gridType"]=int(GridType::None);controller.setBackground(background);
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);QVERIFY(canvas->setZoom(3));
        ShapeObject shape;shape.id=newId();shape.kind=ShapeKind::Circle;shape.center={105,148.5};shape.radiusX=shape.radiusY=20;shape.fillOpacity=.25;shape.style.rgba=0xffffffff;
        // A distant cut selects the texture path without touching this circle.
        // Qt's software backend does not render the app's custom triangle nodes.
        shape.erasedRegions.push_back({{1,1},{1,1},.5});controller.addShape(shape);
        auto screen=[&](QPointF p){return canvas->mapToScene(canvas->screenPoint(p)).toPoint();};
        const auto sample=[&](QPointF p){QTest::qWait(50);const auto image=window->grabWindow();if(image.isNull())return -1;const auto point=screen(p);return image.pixelColor(int(point.x()*image.width()/double(window->width())),int(point.y()*image.height()/double(window->height()))).red();};
        canvas->setTool("hand");const auto original=sample({105,148.5});QVERIFY(original>=60&&original<=66);
        const auto gesture=[&](Qt::KeyboardModifiers modifier){canvas->setTool("eraser");canvas->setEraserRadius(3);QTest::mouseClick(window,Qt::LeftButton,modifier,screen({105,148.5}));canvas->setTool("hand");};
        gesture(Qt::ControlModifier);QCOMPARE(sample({105,148.5}),0);QVERIFY(std::abs(sample({115,148.5})-original)<=2);
        gesture(Qt::ShiftModifier);QVERIFY(std::abs(sample({105,148.5})-original)<=2);
        gesture(Qt::ControlModifier);QCOMPARE(sample({105,148.5}),0);
        controller.undo();QVERIFY(std::abs(sample({105,148.5})-original)<=2);
        controller.redo();QCOMPARE(sample({105,148.5}),0);
        QVERIFY(canvas->setZoom(4));QCOMPARE(sample({105,148.5}),0);gesture(Qt::ShiftModifier);QVERIFY(std::abs(sample({105,148.5})-original)<=2);
        QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
    }
    void tiledShapeErasureIsBoundedAndReversible(){
        ShapeObject shape;shape.id=newId();shape.kind=ShapeKind::Circle;shape.center={60,60};shape.radiusX=shape.radiusY=20;
        ShapeRasterCache raster;const QRectF visible(0,0,120,120);raster.update(shape,16,visible);
        const auto alphaAt=[&](Point point){for(const auto& [key,tile]:raster.tiles())if(tile.worldRect.contains(QPointF(point.x,point.y)))return tile.image.pixelColor(int((point.x-tile.worldRect.left())*16)+1,int((point.y-tile.worldRect.top())*16)+1).alpha();return -1;};
        const int opacity=alphaAt({60,60});QVERIFY(opacity>0);
        shape.erasedRegions.push_back({{60,60},{60,60},2});raster.update(shape,16,visible);QCOMPARE(alphaAt({60,60}),0);QCOMPARE(alphaAt({64,60}),opacity);
        shape.erasedRegions.push_back({{60,60},{60,60},1,true});raster.update(shape,16,visible);QCOMPARE(alphaAt({60,60}),opacity);QCOMPARE(alphaAt({61.5,60}),0);
        shape.erasedRegions.push_back({{60,60},{60,60},.5});raster.update(shape,16,visible);QCOMPARE(alphaAt({60,60}),0);
        shape.erasedRegions.pop_back();raster.update(shape,16,visible);QCOMPARE(alphaAt({60,60}),opacity);
        raster.update(shape,16,visible);QCOMPARE(raster.updatedTiles(),std::size_t(0));
        const auto tileCount=raster.tiles().size();std::size_t maxUpdated=0;QElapsedTimer timer;timer.start();
        for(int i=0;i<600;++i){const double angle=(i%100)*.062;const Point p{60+20*std::sin(angle),60-20*std::cos(angle)};
            shape.erasedRegions.push_back({p,p,3,(i/100)%2!=0});raster.update(shape,16,visible);maxUpdated=std::max(maxUpdated,raster.updatedTiles());
            QCOMPARE(raster.tiles().size(),tileCount);QVERIFY(raster.updatedTiles()<=4);
        }
        qInfo()<<"600 native mask updates:"<<timer.elapsed()<<"ms; maximum touched tiles:"<<maxUpdated<<"; allocated tiles:"<<tileCount;
        // Reloading a long operation history has the same final image. No mesh
        // generated during the brush gesture is needed to save or display it.
        ShapeRasterCache reloaded;reloaded.update(shape,16,visible);
        for(const auto& [key,tile]:raster.tiles()){
            const auto& saved=reloaded.tiles().at(key);
            QCOMPARE(tile.image,saved.image);
        }
    }
    void tiledEraserLongGesturesStayIncremental(){
        ShapeObject shape;shape.id=newId();shape.kind=ShapeKind::Rectangle;
        shape.vertices={{0,0},{120,0},{120,30},{0,30}};
        ShapeRasterCache raster;const QRectF visible(0,0,120,30);
        raster.update(shape,16,visible);const auto allocated=raster.tiles().size();
        for(int gesture=0;gesture<3;++gesture){
            shape.erasedRegions.push_back({{5,15},{5,15},2,gesture==1});
            raster.update(shape,16,visible);
            for(int step=1;step<=200;++step){
                shape.erasedRegions.back().to={5+step*.5,15};
                raster.update(shape,16,visible);
                QVERIFY(raster.updatedTiles()<=4);QCOMPARE(raster.tiles().size(),allocated);
            }
            ShapeRasterCache reloaded;reloaded.update(shape,16,visible);
            for(const auto& [key,tile]:raster.tiles())QCOMPARE(tile.image,reloaded.tiles().at(key).image);
            // Repeated identical passes must not darken edges or upload textures.
            shape.erasedRegions.push_back(shape.erasedRegions.back());
            raster.update(shape,16,visible);QCOMPARE(raster.updatedTiles(),std::size_t(0));
        }
    }
    void shapeEraseRestorePreviewCycles(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();QTRY_VERIFY(!controller.busy());
        ShapeObject circle;circle.id=newId();circle.kind=ShapeKind::Circle;circle.center={60,60};circle.radiusX=circle.radiusY=12;controller.addShape(circle);
        InspectableCanvas canvas;canvas.setWidth(800);canvas.setHeight(600);canvas.setController(&controller);canvas.fitPage();canvas.setTool("eraser");canvas.setEraserRadius(3);
        std::unique_ptr<QSGNode> scene(canvas.updatePaintNode(nullptr,nullptr));
        const auto visibleAt=[&](Point p){
            auto* shape=scene->firstChild()->nextSibling()->lastChild();
            auto* fill=static_cast<QSGGeometryNode*>(shape->firstChild());const auto* vertices=fill->geometry()->vertexDataAsPoint2D();
            const auto cross=[](Point a,Point b){return a.x*b.y-a.y*b.x;};
            for(int i=0;i+2<fill->geometry()->vertexCount();i+=3){Point a{vertices[i].x,vertices[i].y},b{vertices[i+1].x,vertices[i+1].y},c{vertices[i+2].x,vertices[i+2].y};
                auto x=cross(b-a,p-a),y=cross(c-b,p-b),z=cross(a-c,p-c);if((x>=-1e-5&&y>=-1e-5&&z>=-1e-5)||(x<=1e-5&&y<=1e-5&&z<=1e-5))return true;}
            return false;
        };
        const auto gesture=[&](Qt::KeyboardModifiers modifiers){
            const auto point=canvas.screenPoint({60,48});QMouseEvent press(QEvent::MouseButtonPress,point,point,Qt::LeftButton,Qt::LeftButton,modifiers);canvas.mousePressEvent(&press);
            scene.reset(canvas.updatePaintNode(scene.release(),nullptr));
            QMouseEvent release(QEvent::MouseButtonRelease,point,point,Qt::LeftButton,Qt::NoButton,modifiers);canvas.mouseReleaseEvent(&release);
            scene.reset(canvas.updatePaintNode(scene.release(),nullptr));
        };
        for(int i=0;i<5;++i){
            gesture(Qt::ControlModifier);QVERIFY(!visibleAt({60,49}));QVERIFY(visibleAt({60,60}));
            gesture(Qt::ShiftModifier);QVERIFY(visibleAt({60,49}));
            gesture(Qt::ShiftModifier);QVERIFY(visibleAt({60,49}));
            gesture(Qt::ControlModifier);QVERIFY(!visibleAt({60,49}));
        }
        controller.undo();scene.reset(canvas.updatePaintNode(scene.release(),nullptr));QVERIFY(visibleAt({60,49}));
        controller.redo();scene.reset(canvas.updatePaintNode(scene.release(),nullptr));QVERIFY(!visibleAt({60,49}));
        gesture(Qt::ShiftModifier);QVERIFY(visibleAt({60,49}));QVERIFY(controller.shutdown());
    }
    void shiftRestoresErasedInkAndShapes(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());QQmlApplicationEngine engine;
        QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));controller.newDefault();QTRY_VERIFY(!controller.busy());
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);canvas->setTool("eraser");canvas->setEraserRadius(3);
        auto screen=[&](QPointF point){return canvas->mapToScene(canvas->screenPoint(point)).toPoint();};
        ShapeObject shape;shape.id=newId();shape.kind=ShapeKind::Rectangle;shape.vertices={{30,30},{70,30},{70,70},{30,70}};controller.addShape(shape);
        QTest::mousePress(window,Qt::LeftButton,Qt::ControlModifier,screen({50,40}));QTest::mouseRelease(window,Qt::LeftButton,Qt::ControlModifier,screen({50,60}));
        QVERIFY(!hitTest(controller.page()->shapes.front(),{50,50},0));
        canvas->setEraserRadius(1);QTest::mouseClick(window,Qt::LeftButton,Qt::ShiftModifier,screen({50,50}));
        QVERIFY(hitTest(controller.page()->shapes.front(),{50,50},0));QVERIFY(!hitTest(controller.page()->shapes.front(),{50,55},0));
        controller.undo();QVERIFY(!hitTest(controller.page()->shapes.front(),{50,50},0));controller.redo();QVERIFY(hitTest(controller.page()->shapes.front(),{50,50},0));
        StrokeObject stroke;stroke.id=newId();stroke.samples={{{20,80}},{{80,80}}};controller.addStroke(stroke);
        canvas->setEraserRadius(3);QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,screen({50,80}));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,screen({60,80}));
        QVERIFY(!controller.page()->erasedInk.empty());
        auto inkAt=[&](Point p){for(const auto& ink:controller.page()->strokes)if(hitTest(ink,p,.01))return true;return false;};
        QVERIFY(!inkAt({50,80}));QVERIFY(!inkAt({60,80}));
        canvas->setEraserRadius(1);QTest::mouseClick(window,Qt::LeftButton,Qt::ShiftModifier,screen({50,80}));
        QVERIFY(inkAt({50,80}));QVERIFY(!inkAt({60,80}));QVERIFY(inkAt({30,80}));
        controller.undo();QVERIFY(!inkAt({50,80}));controller.redo();QVERIFY(inkAt({50,80}));
        const auto count=controller.page()->strokes.size();QTest::mouseClick(window,Qt::LeftButton,Qt::ShiftModifier,screen({50,80}));QCOMPARE(controller.page()->strokes.size(),count);
        const auto project=directory.filePath("restore.board");controller.saveAs(QUrl::fromLocalFile(project));QTRY_VERIFY(!controller.busy());controller.openPath(project);QTRY_VERIFY(!controller.loading());
        QVERIFY(hitTest(controller.page()->shapes.front(),{50,50},0));QVERIFY(!hitTest(controller.page()->shapes.front(),{50,55},0));
        // Only erasures from the current session are recoverable.
        QVERIFY(controller.page()->erasedInk.empty());
        QVERIFY(inkAt({50,80}));QVERIFY(!inkAt({60,80}));
        canvas->setTool("eraser");
        QTest::mouseClick(window,Qt::LeftButton,Qt::ShiftModifier,screen({60,80}));
        QVERIFY(!inkAt({60,80}));
        QVERIFY(warnings.isEmpty());controller.shutdown();
    }
    void eraserSizeKeyboardShortcuts(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());QQmlApplicationEngine engine;
        QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));controller.newDefault();QTRY_VERIFY(!controller.busy());
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);canvas->setTool("eraser");canvas->forceActiveFocus();canvas->setEraserRadius(3);
        QTest::keyClick(window,Qt::Key_Plus);QCOMPARE(canvas->eraserRadius(),3*1.05);
        QTest::keyClick(window,Qt::Key_Minus);QVERIFY(std::abs(canvas->eraserRadius()-3)<1e-10);
        QTest::keyClick(window,Qt::Key_BracketRight);QCOMPARE(canvas->eraserRadius(),3*1.05);
        QTest::keyClick(window,Qt::Key_BracketLeft);QVERIFY(std::abs(canvas->eraserRadius()-3)<1e-10);
        QTest::keyClick(window,Qt::Key_Plus,Qt::KeypadModifier);QVERIFY(canvas->eraserRadius()>3);
        canvas->setEraserRadius(3);
        for(int i=0;i<20;++i){QKeyEvent repeat(QEvent::KeyPress,Qt::Key_BracketRight,Qt::NoModifier,QStringLiteral("]"),true);QCoreApplication::sendEvent(window,&repeat);}
        QVERIFY(std::abs(canvas->eraserRadius()-3*std::pow(1.05,20))<1e-10);
        for(int i=0;i<100;++i)QTest::keyClick(window,Qt::Key_Plus);QCOMPARE(canvas->eraserRadius(),12.);
        for(int i=0;i<100;++i)QTest::keyClick(window,Qt::Key_Minus);QCOMPARE(canvas->eraserRadius(),.5);
        canvas->setEraserRadius(std::numeric_limits<double>::quiet_NaN());QCOMPARE(canvas->eraserRadius(),.5);
        canvas->setTool("pen");QTest::keyClick(window,Qt::Key_BracketRight);QCOMPARE(canvas->eraserRadius(),.5);
        QVERIFY(warnings.isEmpty());controller.shutdown();
    }
    void boundedInkRegionFill(){
        Page page;page.size={100,100};
        auto ink=[&](std::vector<Point> points){StrokeObject stroke;stroke.id=newId();for(auto p:points)stroke.samples.push_back({p});page.strokes.push_back(stroke);};
        ink({{20,21},{20,60},{60,60},{60,20},{21,20}});
        auto result=fillInkRegion(page,{40,40},Qt::blue);QVERIFY2(result.error.isEmpty(),qPrintable(result.error));
        QCOMPARE(result.image.pixelColor(result.image.width()/2,result.image.height()/2).alpha(),26);
        const auto stronger=fillInkRegion(page,{40,40},Qt::blue,2.,.35);QVERIFY(stronger.error.isEmpty());
        QCOMPARE(stronger.image.pixelColor(stronger.image.width()/2,stronger.image.height()/2).alpha(),89);
        QVERIFY(result.object.corners.front().x>=19&&result.object.corners[2].x<=61);
        QVERIFY(!fillInkRegion(page,{80,80},Qt::blue).error.isEmpty());
        QVERIFY(!fillInkRegion(Page{}, {40,40},Qt::blue).error.isEmpty());
        page.strokes.clear();ink({{20,20},{20,60},{60,60},{60,20}});
        QVERIFY(!fillInkRegion(page,{40,40},Qt::blue).error.isEmpty()); // large gap
        page.strokes.clear();ink({{20,20},{80,20}});ink({{20,20},{20,80}});
        StrokeObject arc;arc.id=newId();for(int i=0;i<=90;++i){const double a=std::numbers::pi*i/180.;arc.samples.push_back({{20+30*std::cos(a),20+30*std::sin(a)}});}page.strokes.push_back(arc);
        result=fillInkRegion(page,{30,30},Qt::red);QVERIFY2(result.error.isEmpty(),qPrintable(result.error));
        QVERIFY(result.object.corners[2].x<=51&&result.object.corners[2].y<=51);
        QVERIFY(!fillInkRegion(page,{65,65},Qt::red).error.isEmpty());
        // Inner contours remain holes; the grid never contributes a barrier.
        page.strokes.clear();ink({{10,10},{90,10},{90,90},{10,90},{10,10}});ink({{40,40},{60,40},{60,60},{40,60},{40,40}});
        result=fillInkRegion(page,{20,20},Qt::green);QVERIFY(result.error.isEmpty());
        const auto origin=result.object.corners[0];const double scale=result.image.width()/(result.object.corners[1].x-origin.x);
        QCOMPARE(result.image.pixelColor(int((50-origin.x)*scale),int((50-origin.y)*scale)).alpha(),0);
        page.strokes.clear();page.backgroundStyle.gridType=GridType::Square;
        QVERIFY(!fillInkRegion(page,{20,20},Qt::green).error.isEmpty());
    }
    void markerDrawingAndCtrlFill(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));controller.newDefault();QTRY_VERIFY(!controller.busy());
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);canvas->setTool("marker");QCOMPARE(canvas->tool(),QString("marker"));canvas->setMarkerColor(Qt::red);
        auto screen=[&](QPointF p){return canvas->mapToScene(canvas->screenPoint(p)).toPoint();};
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,screen({30,30}));QTest::mouseMove(window,screen({60,30}));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,screen({60,30}));
        QCOMPARE(controller.page()->strokes.size(),std::size_t(1));QCOMPARE(controller.page()->strokes[0].style.rgba&255,std::uint32_t(26));QCOMPARE(controller.page()->strokes[0].style.maxWidthMm,4.);
        QCOMPARE(canvas->markerOpacity(),.10);QVERIFY(controller.page()->strokes[0].marker);QCOMPARE(controller.page()->strokes[0].style.rgba>>8,std::uint32_t(0xff0000));QVERIFY(canvas->penColor()!=canvas->markerColor());
        canvas->setMarkerOpacity(.35);
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,screen({30,35}));QTest::mouseMove(window,screen({60,35}));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,screen({60,35}));
        QCOMPARE(controller.page()->strokes.back().style.rgba&255,std::uint32_t(89));
        StrokeObject boundary;boundary.id=newId();for(auto p:std::vector<Point>{{40,51},{40,80},{70,80},{70,50},{41,50}})boundary.samples.push_back({p});controller.addStroke(boundary);
        QTest::mouseClick(window,Qt::LeftButton,Qt::ControlModifier,screen({55,65}));QTRY_VERIFY(!controller.documentBusy());QCOMPARE(controller.page()->images.size(),std::size_t(1));
        const auto fillBitmap=controller.image(controller.page()->images[0].id);const auto fillColor=fillBitmap.pixelColor(fillBitmap.width()/2,fillBitmap.height()/2);QCOMPARE(fillColor.alpha(),89);QCOMPARE(fillColor.red(),255);QCOMPARE(fillColor.green(),0);
        controller.undo();QVERIFY(controller.page()->images.empty());controller.redo();QCOMPARE(controller.page()->images.size(),std::size_t(1));
        QTest::mouseClick(window,Qt::LeftButton,Qt::ControlModifier,screen({90,65}));QTRY_VERIFY(!controller.documentBusy());QCOMPARE(controller.page()->images.size(),std::size_t(1));
        canvas->setTool("pen");const Point sectorCenter{120,100};
        const auto first=screen({140,100});QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,first);
        for(int i=1;i<=90;++i){const double a=1.4*i/90.;QTest::mouseMove(window,screen({sectorCenter.x+20*std::cos(a),sectorCenter.y+20*std::sin(a)}));}
        QTRY_VERIFY_WITH_TIMEOUT(canvas->interactionHint().contains("reconhecid"),2000);
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,screen({sectorCenter.x+20*std::cos(1.4),sectorCenter.y+20*std::sin(1.4)}));
        QCOMPARE(controller.page()->shapes.size(),std::size_t(1));
        const auto straightened=controller.page()->shapes.back();QCOMPARE(straightened.kind,ShapeKind::Line);QCOMPARE(straightened.vertices.size(),std::size_t(2));
        QVERIFY(length(straightened.vertices.front()-Point{140,100})<.5);
        QVERIFY(length(straightened.vertices.back()-Point{sectorCenter.x+20*std::cos(1.4),sectorCenter.y+20*std::sin(1.4)})<.5);
        controller.undo();QVERIFY(controller.page()->shapes.empty());QVERIFY(controller.page()->strokes.back().samples.size()>20);
        controller.redo();QCOMPARE(controller.page()->shapes.back().kind,ShapeKind::Line);
        const Point corner{120,100},endA{150,100},endB{120+30*std::cos(1.4),100+30*std::sin(1.4)};
        for(const auto end:{endA,endB}){ShapeObject edge;edge.id=newId();edge.kind=ShapeKind::Line;edge.vertices={corner,end};controller.addShape(edge);}
        const Point shifted{121,99.3};
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,screen({shifted.x+20,shifted.y}));
        for(int i=1;i<=90;++i){const double a=1.4*i/90.;QTest::mouseMove(window,screen({shifted.x+20*std::cos(a),shifted.y+20*std::sin(a)}));}
        QTRY_VERIFY_WITH_TIMEOUT(canvas->interactionHint().contains("reconhecid"),2000);
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,screen({shifted.x+20*std::cos(1.4),shifted.y+20*std::sin(1.4)}));
        const auto& snapped=controller.page()->shapes.back();QCOMPARE(snapped.kind,ShapeKind::CircularSector);
        QVERIFY(length(snapped.center-corner)<1e-8);QVERIFY(distanceToSegment(snapped.vertices[1],corner,endA)<1e-8);QVERIFY(distanceToSegment(snapped.vertices.back(),corner,endB)<1e-8);QCOMPARE(snapped.fillOpacity,.10);
        const Point squareCorner{160,140};
        for(const auto end:{Point{180,140},Point{160,160}}){ShapeObject edge;edge.id=newId();edge.kind=ShapeKind::Line;edge.vertices={squareCorner,end};controller.addShape(edge);}
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,screen({160,144}));
        for(int i=1;i<=20;++i)QTest::mouseMove(window,screen({160+i*.2,144}));
        for(int i=1;i<=20;++i)QTest::mouseMove(window,screen({164,144-i*.2}));
        QTRY_VERIFY_WITH_TIMEOUT(canvas->interactionHint().contains("reconhecid"),2000);
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,screen({164,140}));
        QCOMPARE(controller.page()->shapes.back().kind,ShapeKind::RightAngle);QVERIFY(length(controller.page()->shapes.back().vertices[0]-squareCorner)<1e-8);
        const auto filename=directory.filePath("marker.board");controller.saveAs(QUrl::fromLocalFile(filename));QTRY_VERIFY(!controller.busy());
        const auto saved=ProjectStore::load(filename);QVERIFY(saved);QCOMPARE(saved.project.pages[0].images.size(),std::size_t(1));QVERIFY(saved.project.pages[0].images[0].inkFill);QCOMPARE(saved.project.pages[0].strokes[0].style.rgba&255,std::uint32_t(26));
        QCOMPARE(saved.project.pages[0].shapes.back().kind,ShapeKind::RightAngle);QVERIFY(length(saved.project.pages[0].shapes.back().vertices[0]-squareCorner)<1e-8);
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void partialShapeEraserAndTextResolution(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());QQmlApplicationEngine engine;
        QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));controller.newDefault();QTRY_VERIFY(!controller.busy());
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);canvas->setTool("eraser");canvas->setEraserRadius(2);
        ShapeObject shape;shape.id=newId();shape.kind=ShapeKind::Rectangle;shape.vertices={{30,30},{70,30},{70,70},{30,70}};controller.addShape(shape);
        auto screen=[&](QPointF p){return canvas->mapToScene(canvas->screenPoint(p)).toPoint();};
        QVERIFY(canvas->eraserShapes());canvas->setEraserShapes(false);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,screen({50,30}));QVERIFY(controller.page()->shapes[0].erasedRegions.empty());
        QTest::mouseClick(window,Qt::LeftButton,Qt::ControlModifier,screen({50,30}));
        QCOMPARE(controller.page()->shapes.size(),std::size_t(1));QVERIFY(!controller.page()->shapes[0].erasedRegions.empty());QVERIFY(!canvas->eraserShapes());
        QVERIFY(!hitTest(controller.page()->shapes[0],{50,30},0));QVERIFY(hitTest(controller.page()->shapes[0],{35,30},0));
        controller.undo();QVERIFY(controller.page()->shapes[0].erasedRegions.empty());controller.redo();QVERIFY(!controller.page()->shapes[0].erasedRegions.empty());
        canvas->setEraserShapes(true);QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,screen({50,40}));QTest::mouseMove(window,screen({50,60}));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,screen({50,60}));
        QVERIFY(!hitTest(controller.page()->shapes[0],{50,50},0));QVERIFY(hitTest(controller.page()->shapes[0],{35,50},0));
        // Small moves remain inside the first erased disk while its rim reaches
        // new ink. They must erase continuously, not wait for the center to exit.
        canvas->setEraserShapes(false);QTest::mousePress(window,Qt::LeftButton,Qt::ControlModifier,screen({35,50}));
        for(int i=1;i<=12;++i){const auto pos=screen({35+i*.125,50});QMouseEvent move(QEvent::MouseMove,pos,pos,window->mapToGlobal(pos),Qt::NoButton,Qt::LeftButton,Qt::ControlModifier);QCoreApplication::sendEvent(window,&move);}
        QTest::mouseRelease(window,Qt::LeftButton,Qt::ControlModifier,screen({36.5,50}));QVERIFY(!canvas->eraserShapes());
        QVERIFY(!hitTest(controller.page()->shapes[0],{38,50},0));QVERIFY(hitTest(controller.page()->shapes[0],{39,50},0));
        Page rendered;rendered.id=newId();rendered.size=PageSize{100,100};rendered.background=0x000000ff;
        shape.style.rgba=0xffffffff;rendered.shapes={shape};
        const auto render=[&]{QImage image(1000,1000,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);QPainter painter(&image);const auto error=paintPage(painter,rendered,10);painter.end();return image;};
        const auto before=render();rendered.shapes[0].erasedRegions={{{50,50},{50,50},2}};const auto after=render();
        QCOMPARE(after.pixelColor(350,500),before.pixelColor(350,500));QCOMPARE(after.pixelColor(500,500).alpha(),0);
        controller.upsertText({},QPointF(90,100),{{"source","Teste"},{"fontSizePt",18},{"fontFamily","Lobster Two"},{"color","#ffffff"}});QTRY_VERIFY(!controller.textBusy());
        QCOMPARE(controller.page()->texts.size(),std::size_t(1));const auto text=controller.page()->texts[0];const auto natural=textNaturalSize(text);
        controller.refreshTextTextures(3);QTRY_VERIFY(controller.image(text.id).width()<=std::ceil(natural.width()*8));
        controller.refreshTextTextures(16);controller.refreshTextTextures(30);
        QTRY_VERIFY_WITH_TIMEOUT(controller.image(text.id).width()>=std::floor(natural.width()*64),4000);
        const auto filename=directory.filePath("erased.board");controller.saveAs(QUrl::fromLocalFile(filename));QTRY_VERIFY(!controller.busy());
        const auto saved=ProjectStore::load(filename);QVERIFY(saved);QVERIFY(saved.project.pages[0].shapes[0].erasedRegions.empty());QVERIFY(saved.project.pages[0].shapes[0].eraseMask);QVERIFY(!hitTest(saved.project.pages[0].shapes[0],{50,50},0));
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void contextualControlsStayInOneRowAndShareInkPalette(){
        QTemporaryDir dir;AppController controller(nullptr,dir.path());controller.newDefault();QTRY_VERIFY(!controller.busy());
        ShapeObject shape;shape.id=newId();shape.kind=ShapeKind::Rectangle;shape.vertices={{80,120},{120,120},{120,160},{80,160}};controller.addShape(shape);
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);
        auto* selection=findVisualItem(window->contentItem(),"selectionOptionsBar");QVERIFY(selection);
        auto* strip=findVisualItem(window->contentItem(),"editorContextStrip");QVERIFY(strip);
        auto* tool=findVisualItem(window->contentItem(),"toolOptionsBar");QVERIFY(tool);
        auto* palette=window->findChild<QObject*>("penOptions");QVERIFY(palette);
        QDir().mkpath("build/screenshots");
        auto* dock=findVisualItem(window->contentItem(),"editorDetailsDock");QVERIFY(dock);
        auto* divider=findVisualItem(window->contentItem(),"browserDivider");QVERIFY(divider);
        for(const auto& theme:QStringList{"Light","Dark"})for(int width:{1920,1280,760,520}){
            controller.setTheme(theme);window->resize(width,800);canvas->setTool("select");canvas->clearSelection();canvas->setRulerVisible(false);canvas->setCompassVisible(false);canvas->setProtractorVisible(false);QTest::qWait(60);
            QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,canvas->mapToScene(canvas->screenPoint({100,120})).toPoint());QTRY_COMPARE(canvas->selectedCount(),1);QTRY_VERIFY(selection->isVisible());
            QVERIFY(!findVisualItem(window->contentItem(),"selectionSectionSelector"));
            QVERIFY(findVisualItem(selection,"selectionBorderPalette")->isVisible());QVERIFY(findVisualItem(selection,"selectedLineStyle")->isVisible());
            const auto center=canvas->viewportCenter();
            QVERIFY(QMetaObject::invokeMethod(findVisualItem(selection,"selectionMoreOptionsButton"),"clicked"));QTRY_VERIFY(dock->isVisible());
            QCOMPARE(canvas->width()+dock->width()+divider->width(),window->width());
            QCOMPARE(dock->mapToScene({0,0}).x(),canvas->mapToScene({canvas->width(),0}).x()+6);
            QCOMPARE(dock->mapToScene({0,0}).y(),canvas->mapToScene({0,0}).y());QVERIFY(canvas->isEnabled());QCOMPARE(canvas->viewportCenter(),center);
            auto* more=findVisualItem(selection,"selectionMoreOptionsButton");QVERIFY(more);QVERIFY(more->property("neutralChecked").toBool());
            auto* buttonBackground=more->property("background").value<QQuickItem*>();QVERIFY(buttonBackground);
            QTRY_COMPARE(buttonBackground->property("color").value<QColor>(),QColor(theme=="Dark" ? "#303034" : "#e0e6eb"));
            auto* footer=findVisualItem(dock,"selectionExportFooter");QVERIFY(footer);QCOMPARE(footer->mapToScene({0,footer->height()}).y(),dock->mapToScene({0,dock->height()}).y()-12);
            auto* align=findVisualItem(dock,"alignSelection_left");QVERIFY(align);QVERIFY(align->width()>32);QCOMPARE(align->height(),44.);
            QCOMPARE(selection->height(),32.);QVERIFY(strip->mapToScene({0,strip->height()}).y()<=canvas->mapToScene({0,0}).y());
            if(width==1280){
                const auto oldWidth=dock->width();const auto point=divider->mapToScene({3,100}).toPoint();
                QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,point);QTest::mouseMove(window,point-QPoint(80,0));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,point-QPoint(80,0));
                QVERIFY(dock->width()>oldWidth+60);QCOMPARE(canvas->width()+dock->width()+6,window->width());
                auto* hit=findVisualItem(window->contentItem(),"sidePanelResizeHandle");QVERIFY(hit);QCOMPARE(hit->width(),30.);
                QPointingDevice pen("Resize stylus",982,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,1);
                const auto send=[&](QEvent::Type type,QPointF position){
                    QTabletEvent event(type,&pen,position,window->mapToGlobal(position.toPoint()),type==QEvent::TabletRelease?0:.5,0,0,0,0,0,Qt::NoModifier,type==QEvent::TabletMove?Qt::NoButton:Qt::LeftButton,type==QEvent::TabletRelease?Qt::NoButton:Qt::LeftButton);
                    event.setAccepted(false);QCoreApplication::sendEvent(window,&event);
                    if(!event.isAccepted()){
                        const auto mouseType=type==QEvent::TabletPress?QEvent::MouseButtonPress:type==QEvent::TabletRelease?QEvent::MouseButtonRelease:QEvent::MouseMove;
                        QMouseEvent mouse(mouseType,position,position,window->mapToGlobal(position.toPoint()),event.button(),event.buttons(),event.modifiers(),Qt::MouseEventSynthesizedByQt);QCoreApplication::sendEvent(window,&mouse);
                    }
                };
                const auto inkCount=controller.page()->strokes.size();const auto widthBeforePen=dock->width();
                const auto penPoint=hit->mapToScene({2,150});QVERIFY(penPoint.x()<canvas->mapToScene({canvas->width(),0}).x()-16);
                send(QEvent::TabletPress,penPoint);send(QEvent::TabletMove,penPoint-QPointF(40,0));send(QEvent::TabletRelease,penPoint-QPointF(40,0));
                QVERIFY(dock->width()>widthBeforePen+30);QCOMPARE(controller.page()->strokes.size(),inkCount);QVERIFY(!canvas->drawing());
            }
            QVERIFY(window->grabWindow().save(QString("build/screenshots/docked-selection-%1-%2.png").arg(theme).arg(width)));
            QVERIFY(QMetaObject::invokeMethod(findVisualItem(dock,"closeDetailsButton"),"clicked"));QTRY_VERIFY(!dock->isVisible());QCOMPARE(canvas->width(),window->width());
        }
        window->resize(1280,800);QCoreApplication::processEvents();
        auto* browser=findVisualItem(window->contentItem(),"openBrowserButton");QVERIFY(browser);QVERIFY(QMetaObject::invokeMethod(browser,"clicked"));
        auto* browserLoader=findVisualItem(window->contentItem(),"browserPanelLoader");QVERIFY(browserLoader);QTRY_VERIFY(browserLoader->isVisible());
        QVERIFY(QMetaObject::invokeMethod(findVisualItem(selection,"selectionMoreOptionsButton"),"clicked"));QTRY_VERIFY(dock->isVisible());QVERIFY(!browserLoader->isVisible());
        QVERIFY(QMetaObject::invokeMethod(browser,"clicked"));QTRY_VERIFY(browserLoader->isVisible());QVERIFY(!dock->isVisible());QVERIFY(QMetaObject::invokeMethod(browser,"clicked"));
        window->resize(1280,800);canvas->setTool("select");canvas->setRulerVisible(false);canvas->setCompassVisible(false);canvas->setProtractorVisible(false);QTest::qWait(80);canvas->clearSelection();
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,canvas->mapToScene(canvas->screenPoint({100,120})).toPoint());QTRY_COMPARE(canvas->selectedCount(),1);
        QVERIFY(!findVisualItem(selection,"selectionBorderColor"));
        auto* colors=findVisualItem(selection,"selectionCustomBorderColor");QVERIFY(colors);
        auto* picker=findVisualItem(selection,"selectionBorderPalette");QVERIFY(picker);
        auto* blue=findVisualItem(picker,"selectionBorderColor_2");QVERIFY(blue);const auto ink=findVisualItem(tool,"toolbarInkColor_2")->property("swatch").value<QColor>();
        QCOMPARE(blue->property("swatch").value<QColor>(),ink);QVERIFY(QMetaObject::invokeMethod(blue,"clicked"));QCOMPARE(canvas->selectedBorderColor().rgba(),ink.rgba());QVERIFY(blue->property("selected").toBool());
        controller.undo();QVERIFY(canvas->selectedBorderColor()!=ink);controller.redo();QCOMPARE(canvas->selectedBorderColor().rgba(),ink.rgba());
        QVERIFY(QMetaObject::invokeMethod(colors,"clicked"));auto* dialog=window->findChild<QObject*>("selectionColorDialog");QVERIFY(dialog);QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(!canvas->isEnabled());
        const auto original=canvas->selectedBorderColor();QVERIFY(QMetaObject::invokeMethod(dialog,"load",Q_ARG(QVariant,QString("#c97b22"))));QVERIFY(QMetaObject::invokeMethod(dialog,"close"));QTRY_VERIFY(!dialog->property("visible").toBool());QCOMPARE(canvas->selectedBorderColor(),original);
        QVERIFY(QMetaObject::invokeMethod(colors,"clicked"));QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(QMetaObject::invokeMethod(dialog,"load",Q_ARG(QVariant,QString("#c97b22"))));
        auto* confirm=findVisualItem(window->contentItem(),"confirmCustomColor");QVERIFY(confirm);QVERIFY(QMetaObject::invokeMethod(confirm,"clicked"));QTRY_VERIFY(!dialog->property("visible").toBool());QCOMPARE(canvas->selectedBorderColor(),QColor("#c97b22"));QCOMPARE(controller.customPenColor(),QColor("#c97b22"));
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void libraryContextMenuDuplicatesExportsAndDeletes(){
        QTemporaryDir dir;AppController controller(nullptr,dir.path());
        const auto folder=controller.saveFolder({},"Matemática","#4488aa");
        controller.newDefaultInFolder(folder);controller.renameCurrentProject("Conjuntos");
        StrokeObject stroke;stroke.id=newId();stroke.samples={{{10,10},1},{{30,30},1}};controller.addStroke(stroke);
        controller.addPage();controller.home();QTRY_VERIFY(!controller.busy());
        const auto original=controller.recentProjects().first().toMap();const auto id=original["id"].toString();
        const auto before=ProjectStore::serialize(ProjectStore::load(original["path"].toString()).project);
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        const auto click=[&](const QString& name,Qt::MouseButton button=Qt::LeftButton){auto* item=findVisualItem(window->contentItem(),name);QVERIFY(item);QTest::mouseClick(window,button,Qt::NoModifier,item->mapToScene({item->width()/2,item->height()/2}).toPoint());};
        // Search includes projects inside folders, so the card is visible without navigating.
        auto* search=findVisualItem(window->contentItem(),"boardSearchField");QVERIFY(search);search->setProperty("text","Conjuntos");
        QTRY_VERIFY(findVisualItem(window->contentItem(),"projectCard_"+id));
        click("projectCard_"+id,Qt::RightButton);
        auto* menu=window->findChild<QObject*>("projectContextMenu");QVERIFY(menu);QTRY_VERIFY(menu->property("opened").toBool());QVERIFY(!controller.active());
        QVERIFY(findVisualItem(window->contentItem(),"contextExportProjectPdfButton"));QVERIFY(findVisualItem(window->contentItem(),"contextExportProjectScalarButton"));
        click("contextDuplicateProjectButton");QTRY_VERIFY(!controller.busy());QTRY_COMPARE(controller.recentProjects().size(),2);
        QVariantMap copy;for(const auto& value:controller.recentProjects())if(value.toMap()["id"].toString()!=id)copy=value.toMap();
        QCOMPARE(copy["name"].toString(),QString("(Cópia) Conjuntos"));QCOMPARE(copy["folderId"].toString(),folder);QVERIFY(copy["path"]!=original["path"]);
        const auto loadedCopy=ProjectStore::load(copy["path"].toString());QVERIFY(loadedCopy);QCOMPARE(loadedCopy.project.pages.size(),std::size_t(2));QCOMPARE(loadedCopy.project.pages[0].strokes.size(),std::size_t(1));QVERIFY(QFile::exists(copy["path"].toString()+".png"));
        QCOMPARE(ProjectStore::serialize(ProjectStore::load(original["path"].toString()).project),before);
        controller.exportLibraryProject(id,QUrl::fromLocalFile(dir.filePath("exported")),false);QTRY_VERIFY(!controller.exporting());
        const auto exported=ProjectStore::load(dir.filePath("exported.scalar"));QVERIFY2(exported,qPrintable(exported.error));QCOMPARE(ProjectStore::serialize(exported.project),before);QVERIFY(!controller.active());
        controller.exportLibraryProject(id,QUrl::fromLocalFile(dir.filePath("exported")),true);QTRY_VERIFY(!controller.exporting());
        auto* progress=window->findChild<QObject*>("projectOperationDialog");QVERIFY(progress);QTRY_VERIFY(!progress->property("visible").toBool());
        QFile pdf(dir.filePath("exported.pdf"));QVERIFY(pdf.open(QIODevice::ReadOnly));QCOMPARE(pdf.read(5),QByteArray("%PDF-"));
        click("projectCard_"+copy["id"].toString(),Qt::RightButton);QTRY_VERIFY(menu->property("opened").toBool());click("contextDeleteProjectButton");
        auto* deletion=window->findChild<QObject*>("deleteProjectDialog");QVERIFY(deletion);QTRY_VERIFY(deletion->property("opened").toBool());click("confirmProjectDeletion");QTRY_VERIFY(!controller.busy());QCOMPARE(controller.recentProjects().size(),1);QCOMPARE(controller.trashedProjects().size(),1);
        controller.openPath(original["path"].toString());QTRY_VERIFY(controller.active());QTRY_VERIFY(!controller.busy());window->resize(1200,800);
        auto* pages=findVisualItem(window->contentItem(),"pageCounterButton");QVERIFY(pages);QTRY_VERIFY(pages->isVisible());QVERIFY(!pages->property("text").toString().isEmpty());
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void projectNamesAndLibrarySearch(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());
        controller.newProject("Área de matemática","A4",210,297,false,"Sem grade");
        QTRY_VERIFY(!controller.busy());controller.home();
        const auto entry=controller.recentProjects().first().toMap();const auto id=entry["id"].toString(),path=entry["path"].toString();
        const auto folder=controller.saveFolder({},"Aulas","#268fb5");QVERIFY(controller.moveProjectToFolder(id,folder));
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto click=[&](QQuickItem* item){QVERIFY(item);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,item->mapToScene({item->width()/2,item->height()/2}).toPoint());};
        auto* search=findVisualItem(window->contentItem(),"boardSearchField");QVERIFY(search);search->setProperty("text","AREA");
        QTRY_VERIFY(findVisualItem(window->contentItem(),"projectCard_"+id));QCOMPARE(controller.searchProjects("area",{},"all").size(),1);
        search->setProperty("text","inexistente");QTRY_VERIFY(!findVisualItem(window->contentItem(),"projectCard_"+id));search->setProperty("text","area");
        QTRY_VERIFY(findVisualItem(window->contentItem(),"editProjectButton_"+id));click(findVisualItem(window->contentItem(),"editProjectButton_"+id));
        auto* dialog=window->findChild<QObject*>("editProjectDialog");QVERIFY(dialog);QTRY_VERIFY(dialog->property("opened").toBool());
        const QString longName="Geometria avançada e construções para todas as turmas do segundo semestre";
        auto* field=findVisualItem(window->contentItem(),"editProjectNameField");QVERIFY(field);field->setProperty("text",longName);click(findVisualItem(window->contentItem(),"saveProjectNameButton"));QTRY_VERIFY(!controller.busy());
        QCOMPARE(controller.recentProjects().first().toMap()["name"].toString(),longName);QCOMPARE(controller.recentProjects().first().toMap()["folderId"].toString(),folder);
        QCOMPARE(QString::fromStdString(ProjectStore::load(path).project.name),longName);
        QPointingDevice pen("Title hover pen",983,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,
                           QInputDevice::Capability::Position|QInputDevice::Capability::Hover,1,1);
        const auto verifyTitle=[&](QQuickItem* titleLabel){
            QVERIFY(titleLabel);
            QCOMPARE(titleLabel->property("text").toString(),longName);
            QTRY_VERIFY(titleLabel->property("truncated").toBool());
            auto* hover=titleLabel->findChild<QObject*>("projectTitleHover");
            QVERIFY(hover);
            const auto center=titleLabel->mapToScene({titleLabel->width()/2,titleLabel->height()/2}).toPoint();
            QTest::mouseMove(window,center);
            QTRY_VERIFY(hover->property("hovered").toBool());
            QTest::mouseMove(window,{1,1});
            QTRY_VERIFY(!hover->property("hovered").toBool());
            QTabletEvent event(QEvent::TabletMove,&pen,center,window->mapToGlobal(center),
                               0,0,0,0,0,0,Qt::NoModifier,Qt::NoButton,Qt::NoButton);
            QCoreApplication::sendEvent(window,&event);
            QTRY_VERIFY(hover->property("hovered").toBool());
        };
        QTRY_VERIFY(!dialog->property("visible").toBool());
        search->setProperty("text","geometria");
        QTRY_VERIFY(findVisualItem(window->contentItem(),"projectCard_"+id));
        verifyTitle(findVisualItem(findVisualItem(window->contentItem(),"projectCard_"+id),"projectCardTitle"));
        click(findVisualItem(window->contentItem(),"projectCard_"+id));
        QTRY_VERIFY(controller.active());
        verifyTitle(findVisualItem(window->contentItem(),"editorProjectTitle"));
        const auto priorUpdate=controller.recentProjects().first().toMap()["updated"];
        auto* titleArea=findVisualItem(window->contentItem(),"projectTitleArea");QVERIFY(titleArea);
        QTest::mouseDClick(window,Qt::LeftButton,Qt::NoModifier,titleArea->mapToScene({10,10}).toPoint());
        QTest::keyClick(window,Qt::Key_Return);
        QCOMPARE(controller.projectName(),longName);
        QVERIFY(!controller.dirty());
        QCOMPARE(controller.recentProjects().first().toMap()["updated"],priorUpdate);
        click(findVisualItem(window->contentItem(),"projectTitleArea"));auto* title=findVisualItem(window->contentItem(),"projectTitleInput");QVERIFY(title);QTRY_VERIFY(title->hasActiveFocus());title->setProperty("text","Geometria da turma");QTest::keyClick(window,Qt::Key_Return);QCOMPARE(controller.projectName(),QString("Geometria da turma"));
        click(findVisualItem(window->contentItem(),"projectTitleArea"));title->setProperty("text","Geometria final");
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);canvas->setTool("hand");click(canvas);QTRY_COMPARE(controller.projectName(),QString("Geometria final"));
        click(findVisualItem(window->contentItem(),"editorBackButton"));QTRY_VERIFY(!controller.active());QCOMPARE(QString::fromStdString(ProjectStore::load(path).project.name),QString("Geometria final"));
        QVERIFY(!controller.renameProject(id," "));QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void openingLegacyBoardKeepsLibraryOrder(){
        QTemporaryDir directory;
        AppController controller(nullptr,directory.path());
        const auto folder=controller.saveFolder({},"Projetos","#268fb5");
        controller.newDefaultInFolder(folder);
        QTRY_VERIFY(!controller.busy());
        controller.home();
        const auto original=controller.recentProjects().first().toMap();
        const auto oldId=original["id"].toString();
        const auto path=original["path"].toString();
        const auto originalUpdate=original["updated"].toString();
        const auto loaded=ProjectStore::load(path);
        QVERIFY(loaded);
        const auto json=ProjectStore::serialize(loaded.project);
        const auto legacy=packBoard(std::span(reinterpret_cast<const std::uint8_t*>(json.constData()),std::size_t(json.size())));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly|QIODevice::Truncate));
        QCOMPARE(file.write(reinterpret_cast<const char*>(legacy.data()),legacy.size()),qint64(legacy.size()));
        file.close();
        QVERIFY(ProjectStore::load(path).legacyStorage);

        controller.newDefaultInFolder(folder);
        QTRY_VERIFY(!controller.busy());
        controller.home();
        const auto newest=controller.recentProjects().first().toMap()["id"].toString();
        QVERIFY(newest!=oldId);

        for(int attempt=0;attempt<2;++attempt){
            controller.openPath(path);
            QTRY_VERIFY(controller.active()&&!controller.busy());
            QVERIFY(controller.renameCurrentProject(controller.projectName()));
            controller.home();
            const auto records=controller.searchProjects({},folder,"folder");
            QCOMPARE(records.size(),2);
            QCOMPARE(records.first().toMap()["id"].toString(),newest);
            QCOMPARE(records.last().toMap()["updated"].toString(),originalUpdate);
            const auto migrated=ProjectStore::load(path);
            QVERIFY(migrated&&!migrated.legacyStorage);
            QCOMPARE(QString::fromStdString(migrated.project.updatedAt),originalUpdate);
        }

        controller.openPath(path);
        QTRY_VERIFY(controller.active()&&!controller.busy());
        QVERIFY(controller.renameCurrentProject("Nome alterado"));
        controller.home();
        QCOMPARE(controller.recentProjects().first().toMap()["id"].toString(),oldId);
        QVERIFY(controller.shutdown());
    }
    void libraryScrollKeepsCardsAlignedAndStopsAtBounds(){
        QTemporaryDir dir;
        { Library library(dir.filePath("library.sqlite"));for(int i=0;i<24;++i)library.remember("scroll-"+QString::number(i),"Quadro "+QString::number(i),dir.filePath(QString::number(i)+".board"),"2026-12-07T12:00:00Z"); }
        AppController controller(nullptr,dir.path());
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* all=findVisualItem(window->contentItem(),"sidebarSection_all");QVERIFY(all);QVERIFY(QMetaObject::invokeMethod(all,"clicked"));
        auto* grid=findVisualItem(window->contentItem(),"libraryProjectGrid");auto* bar=findVisualItem(window->contentItem(),"libraryProjectScrollBar");auto* header=findVisualItem(window->contentItem(),"newFolderButton");QVERIFY(grid);QVERIFY(bar);QVERIFY(header);
        for(const auto& size:QList<QSize>{{1422,900},{1100,720}}){
            window->resize(size);QTest::qWait(80);grid->setProperty("contentY",0.);
            qreal right=0;
            for(int i=0;i<24;++i){auto* card=findVisualItem(window->contentItem(),"projectCard_scroll-"+QString::number(i));if(card && std::abs(card->mapToScene({0,0}).y()-grid->mapToScene({0,0}).y())<1)right=std::max(right,card->mapToScene({card->width(),0}).x());}
            QVERIFY(right>0);QVERIFY(std::abs(right-header->mapToScene({header->width(),0}).x())<1);
        }
        const auto position=grid->mapToScene({grid->width()/2,grid->height()/2});
        const auto wheel=[&](int delta,QPoint pixels=QPoint{}){QWheelEvent event(position,window->mapToGlobal(position.toPoint()),pixels,QPoint(0,delta),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QCoreApplication::sendEvent(window,&event);};
        wheel(-120);QTRY_VERIFY(grid->property("contentY").toReal()>0);QVERIFY(bar->property("active").toBool());
        const auto before=grid->property("contentY").toReal();wheel(0,{0,-24});QTRY_VERIFY(grid->property("contentY").toReal()>before);
        grid->setProperty("contentY",0.);wheel(1200);QTest::qWait(150);QVERIFY(grid->property("contentY").toReal()>=0);
        QVERIFY(QMetaObject::invokeMethod(grid,"positionViewAtEnd"));QTest::qWait(50);const auto end=grid->property("contentY").toReal();wheel(-1200);QTest::qWait(150);QVERIFY(grid->property("contentY").toReal()<=end+.1);
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void homeFoldersAndDrag(){
        QTemporaryDir dir;AppController controller(nullptr,dir.path());controller.setTheme("Dark");controller.newDefault();controller.home();QTRY_VERIFY(!controller.busy());QTRY_COMPARE(controller.recentProjects().size(),1);const auto projectId=controller.recentProjects()[0].toMap()["id"].toString();
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* newFolder=findVisualItem(window->contentItem(),"newFolderButton");QVERIFY(newFolder);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,newFolder->mapToScene({newFolder->width()/2,newFolder->height()/2}).toPoint());auto* dialog=window->findChild<QObject*>("folderDialog");QVERIFY(dialog);QTRY_VERIFY(dialog->property("opened").toBool());auto* name=window->findChild<QObject*>("folderNameField");QVERIFY(name);name->setProperty("text","Geometria");auto* save=findVisualItem(window->contentItem(),"saveFolderButton");QVERIFY(save);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,save->mapToScene({save->width()/2,save->height()/2}).toPoint());QTRY_COMPARE(controller.folders().size(),1);QTRY_VERIFY(!dialog->property("visible").toBool());const auto folderId=controller.folders()[0].toMap()["id"].toString();
        auto* folder=findVisualItem(window->contentItem(),"folderCard_"+folderId);QVERIFY(folder);auto* project=findVisualItem(window->contentItem(),"projectCard_"+projectId);QVERIFY(project);const auto from=project->mapToScene({project->width()/2,project->height()/3}).toPoint(),to=folder->mapToScene({folder->width()/2,folder->height()/2}).toPoint();QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,from);for(int i=1;i<=12;++i)QTest::mouseMove(window,from+(to-from)*i/12,20);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,to);QTRY_COMPARE(controller.recentProjects()[0].toMap()["folderId"].toString(),folderId);QVERIFY(!controller.active());
        auto* edit=findVisualItem(window->contentItem(),"editFolder_"+folderId);QVERIFY(edit);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,edit->mapToScene({edit->width()/2,edit->height()/2}).toPoint());QTRY_VERIFY(dialog->property("opened").toBool());name->setProperty("text","Aulas");auto* content=dialog->property("contentItem").value<QQuickItem*>();QVERIFY(content);auto* purple=findVisualItem(content,"paletteColor_3");QVERIFY(purple);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,purple->mapToScene({purple->width()/2,purple->height()/2}).toPoint());save=findVisualItem(window->contentItem(),"saveFolderButton");QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,save->mapToScene({save->width()/2,save->height()/2}).toPoint());QTRY_VERIFY(!dialog->property("visible").toBool());QCOMPARE(controller.folders()[0].toMap()["name"].toString(),QString("Aulas"));QCOMPARE(controller.folders()[0].toMap()["color"].toString(),QString("#9765c5"));
        folder=findVisualItem(window->contentItem(),"folderCard_"+folderId);QVERIFY(folder);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,folder->mapToScene({folder->width()/3,folder->height()/2}).toPoint());project=findVisualItem(window->contentItem(),"projectCard_"+projectId);QTRY_VERIFY(project);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,project->mapToScene({project->width()/2,project->height()/2}).toPoint());QTRY_VERIFY(controller.active());auto* editorBack=findVisualItem(window->contentItem(),"editorBackButton");QVERIFY(editorBack);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,editorBack->mapToScene({editorBack->width()/2,editorBack->height()/2}).toPoint());QTRY_VERIFY(!controller.active());QTRY_VERIFY((project=findVisualItem(window->contentItem(),"projectCard_"+projectId)));QVERIFY(findVisualItem(window->contentItem(),"newProjectInFolderButton")->isVisible());QDir().mkpath("screenshots");QVERIFY(window->grabWindow().save("screenshots/home-folders-dark.png"));controller.setTheme("Light");QTest::qWait(100);QVERIFY(window->grabWindow().save("screenshots/home-folders-light.png"));window->resize(520,640);QTest::qWait(100);QVERIFY(window->grabWindow().save("screenshots/home-folders-small.png"));
        project=findVisualItem(window->contentItem(),"projectCard_"+projectId);auto* unfiled=findVisualItem(window->contentItem(),"backToProjectsButton");QVERIFY(project&&unfiled);const auto moveFrom=project->mapToScene({project->width()/2,project->height()/3}).toPoint(),moveTo=unfiled->mapToScene({unfiled->width()/2,unfiled->height()/2}).toPoint();QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,moveFrom);for(int i=1;i<=12;++i)QTest::mouseMove(window,moveFrom+(moveTo-moveFrom)*i/12,20);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,moveTo);QTRY_VERIFY(controller.recentProjects()[0].toMap()["folderId"].toString().isEmpty());QCOMPARE(controller.folders()[0].toMap()["count"].toInt(),0);QCOMPARE(warnings.size(),0);QVERIFY(controller.shutdown());
    }
    void selectedCompassDrawsAndRulerKeepsSnap(){
        QTemporaryDir dir;AppController controller(nullptr,dir.path());controller.newDefault();controller.setRecognitionEnabled(false);
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);QTRY_VERIFY(!controller.busy());
        canvas->setTool("compass");canvas->setCompassRadius(25);canvas->setTool("select");const auto m=canvas->compassGeometry();
        const auto circlePoint=[&](double angle){return canvas->mapToScene({m["cx"].toDouble()+m["radius"].toDouble()*std::cos(angle),m["cy"].toDouble()+m["radius"].toDouble()*std::sin(angle)}).toPoint();};
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,circlePoint(0));QVERIFY(canvas->drawing());for(int i=1;i<=180;++i)QTest::mouseMove(window,circlePoint(i*std::numbers::pi/90));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,circlePoint(2*std::numbers::pi));QCOMPARE(controller.page()->shapes.size(),std::size_t(1));QCOMPARE(controller.page()->shapes[0].radiusX,25.);QCOMPARE(canvas->tool(),QString("select"));controller.undo();QVERIFY(controller.page()->shapes.empty());controller.redo();
        const auto strokesBeforeRuler=controller.page()->strokes.size();
        canvas->setCompassVisible(false);canvas->setTool("ruler");canvas->setRulerAngle(0);const auto r=canvas->rulerGeometry();const double scale=r["scale"].toDouble();
        const auto edgePoint=[&](double x,double y){return canvas->mapToScene({r["x"].toDouble()+x*scale,r["y"].toDouble()+y*scale}).toPoint();};
        canvas->setTool("pen");QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,edgePoint(20,-1));QTest::mouseMove(window,edgePoint(40,-1));QTest::mouseMove(window,edgePoint(60,-15));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,edgePoint(70,-15));QCOMPARE(controller.page()->strokes.size(),strokesBeforeRuler+1);const auto& samples=controller.page()->strokes.back().samples;QVERIFY(samples.size()>=3);const double initialY=samples.front().position.y;QVERIFY(std::abs(samples[1].position.y-initialY)<1e-8);QVERIFY(std::abs(samples.back().position.y-initialY)<1e-8);QCOMPARE(warnings.size(),0);QVERIFY(controller.shutdown());
    }
    void rulerFlipButtonKeepsPositionAndAngle(){
        QTemporaryDir dir;AppController controller(nullptr,dir.path());controller.newDefault();
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);QTRY_VERIFY(!controller.busy());
        canvas->setTool("ruler");auto* button=findVisualItem(window->contentItem(),"rulerFlipButton");QVERIFY(button);
        canvas->setRulerAngle(-33.6);
        auto* measurement=findVisualItem(window->contentItem(),"rulerMeasurementLabel");QVERIFY(measurement);
        QTRY_VERIFY(measurement->property("text").toString().endsWith(QLocale().toString(33.6,'f',1)+"°"));
        auto* angleField=window->findChild<QObject*>("rulerAngleField");QVERIFY(angleField);
        QTRY_COMPARE(angleField->property("text").toString(),QLocale().toString(33.6,'f',1));
        angleField->setProperty("text",QLocale().toString(60.,'f',1));QVERIFY(QMetaObject::invokeMethod(angleField,"editingFinished"));
        QVERIFY(std::abs(canvas->rulerAngle()+60)<1e-8);
        QTRY_VERIFY(measurement->property("text").toString().endsWith("60°"));
        for(double rotation:{0.,37.})for(double zoom:{1.,2.}){
            canvas->setRulerAngle(rotation);canvas->setZoom(zoom);
            const auto before=canvas->rulerGeometry();
            QVERIFY(std::abs(button->x()+button->width()/2-before["length"].toDouble()/2)<1e-8);
            const auto center=button->mapToScene({button->width()/2,button->height()/2}).toPoint();
            QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,center);
            QTest::mouseMove(window,center+QPoint(20,10));
            QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,center+QPoint(20,10));
            auto after=canvas->rulerGeometry();QCOMPARE(after["flipped"].toBool(),!before["flipped"].toBool());
            for(const auto& key:{"x","y","angle","length","width","scale"})QCOMPARE(after[key],before[key]);
            QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,center);QCOMPARE(canvas->rulerGeometry()["flipped"],before["flipped"]);
        }
        QVERIFY(controller.page()->strokes.empty());QCOMPARE(warnings.size(),0);QVERIFY(controller.shutdown());
    }
    void nativeTitleBarKeepsSystemButtonsAndRemovesSeparateCaption(){
#ifdef Q_OS_WIN
        if(QGuiApplication::platformName()!="windows")QSKIP("Requires the native Windows platform.");
        QTemporaryDir dir;AppController controller(nullptr,dir.path());controller.setTheme("Dark");
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));QTest::qWait(250);
        auto* frame=window->findChild<scalar::NativeWindowFrame*>("nativeWindowFrame");QVERIFY(frame);QVERIFY(frame->integrated());
        const auto hwnd=reinterpret_cast<HWND>(window->winId());
        const auto checkResizeBackdrop=[&]{
            RECT client{};QVERIFY(GetClientRect(hwnd,&client));
            const auto screen=GetDC(hwnd);QVERIFY(screen);const auto dc=CreateCompatibleDC(screen);const auto bitmap=CreateCompatibleBitmap(screen,client.right,client.bottom);ReleaseDC(hwnd,screen);QVERIFY(dc);QVERIFY(bitmap);
            const auto previous=SelectObject(dc,bitmap);FillRect(dc,&client,static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
            const auto clip=CreateRectRgn(0,0,16,client.bottom);SelectClipRgn(dc,clip);
            const auto handled=SendMessageW(hwnd,WM_ERASEBKGND,reinterpret_cast<WPARAM>(dc),0);
            const auto left=GetPixel(dc,2,client.bottom-2);SelectClipRgn(dc,nullptr);
            const auto untouched=GetPixel(dc,40,client.bottom-2);SendMessageW(hwnd,WM_ERASEBKGND,reinterpret_cast<WPARAM>(dc),0);
            const auto right=GetPixel(dc,client.right-2,client.bottom-2),caption=GetPixel(dc,2,2);
            SelectObject(dc,previous);DeleteObject(clip);DeleteObject(bitmap);DeleteDC(dc);
            const auto color=[](const QColor& value){return RGB(value.red(),value.green(),value.blue());};
            QCOMPARE(handled,LRESULT(1));QCOMPARE(left,color(frame->surfaceColor()));QCOMPARE(untouched,RGB(255,255,255));QCOMPARE(right,color(frame->backgroundColor()));QCOMPARE(caption,color(frame->surfaceColor()));
            COLORREF border=0;if(SUCCEEDED(DwmGetWindowAttribute(hwnd,DWMWA_BORDER_COLOR,&border,sizeof(border))))QCOMPARE(border,color(frame->borderColor()));
        };
        for(const auto& theme:QStringList{"Dark","Light"}){
            controller.setTheme(theme);QTest::qWait(40);
            QCOMPARE(frame->surfaceColor(),QColor(theme=="Light"?"#ffffff":"#18181b"));
            QCOMPARE(frame->backgroundColor(),QColor(theme=="Light"?"#f3f5f7":"#09090b"));
            checkResizeBackdrop();
            for(const QSize size:{QSize(961,713),QSize(1200,800)}){
                window->resize(size);QTest::qWait(80);checkResizeBackdrop();
                const auto image=window->grabWindow();QVERIFY(!image.isNull());
                QCOMPARE(image.pixelColor(30,image.height()-3),QColor(theme=="Light"?"#ffffff":"#18181b"));
                QCOMPARE(image.pixelColor(image.width()-3,image.height()-3),QColor(theme=="Light"?"#f3f5f7":"#09090b"));
            }
        }controller.setTheme("Dark");QTest::qWait(40);
        const auto checkClientCoverage=[&]{
            RECT client{};QVERIFY(GetClientRect(hwnd,&client));
            const auto ratio=window->devicePixelRatio();
            QCOMPARE(qRound(window->width()*ratio),int(client.right-client.left));
            QCOMPARE(qRound(window->height()*ratio),int(client.bottom-client.top));
            const auto image=window->grabWindow();QVERIFY(!image.isNull());
            QCOMPARE(image.width(),int(client.right-client.left));QCOMPARE(image.height(),int(client.bottom-client.top));
            QCOMPARE(image.pixelColor(qRound(30*ratio),image.height()-2),QColor("#18181b"));
        };
        for(const auto& size:QList<QSize>{{1200,800},{961,713},{1281,845},{1000,690}}){window->resize(size);QTest::qWait(80);checkClientCoverage();}
        QDir().mkpath("build/screenshots");QVERIFY(window->grabWindow().save("build/screenshots/native-frame-resize-coverage.png"));
        const auto style=GetWindowLongPtrW(hwnd,GWL_STYLE);QVERIFY(style&WS_CAPTION);QVERIFY(style&WS_THICKFRAME);QVERIFY(style&WS_SYSMENU);QVERIFY(style&WS_MAXIMIZEBOX);QVERIFY(style&WS_MINIMIZEBOX);
        RECT bounds{};QVERIFY(GetWindowRect(hwnd,&bounds));POINT origin{};QVERIFY(ClientToScreen(hwnd,&origin));QVERIFY(origin.y-bounds.top<=2);
        auto* bar=window->findChild<QQuickItem*>("applicationMenuBar");QVERIFY(bar);QCOMPARE(bar->height(),qreal(frame->captionHeight()));
        const auto captionButton=[&](const QString& name){return findVisualItem(bar->property("background").value<QQuickItem*>(),name);};
        const auto scale=window->devicePixelRatio();
        const auto hit=[&](int x,int y){const auto point=window->mapToGlobal(QPoint(x,y));return SendMessageW(hwnd,WM_NCHITTEST,0,MAKELPARAM(qRound(point.x()*scale),qRound(point.y()*scale)));};
        QCOMPARE(hit(window->width()/2,frame->captionHeight()/2),LRESULT(HTCAPTION));QCOMPARE(hit(50,frame->captionHeight()/2),LRESULT(HTCLIENT));
        QDir().mkpath("build/screenshots");QVERIFY(window->grabWindow().save("build/screenshots/native-titlebar-quick.png"));
        window->requestActivate();QTest::qWait(250);const auto frameRect=window->frameGeometry();QVERIFY(window->screen()->grabWindow(0,frameRect.x(),frameRect.y(),frameRect.width(),frameRect.height()).save("build/screenshots/native-titlebar-windows.png"));
        for(const auto& name:QStringList{"captionMinimizeButton","captionMaximizeButton","captionCloseButton"}){auto* button=captionButton(name);QVERIFY2(button,qPrintable(name));QVERIFY(button->isVisible());QVERIFY(button->width()>30);QVERIFY(button->height()>=28);}
        const auto buttonWidth=frame->captionButtonsWidth()/3.;QCOMPARE(hit(qRound(window->width()-buttonWidth*.5),frame->captionHeight()/2),LRESULT(HTCLOSE));QCOMPARE(hit(qRound(window->width()-buttonWidth*1.5),frame->captionHeight()/2),LRESULT(HTMAXBUTTON));QCOMPARE(hit(qRound(window->width()-buttonWidth*2.5),frame->captionHeight()/2),LRESULT(HTMINBUTTON));
        auto* about=window->findChild<QObject*>("aboutTitleBarMenu");QVERIFY(about);QQuickItem* aboutItem=nullptr;QVERIFY(QMetaObject::invokeMethod(bar,"itemAt",Q_RETURN_ARG(QQuickItem*,aboutItem),Q_ARG(int,1)));QVERIFY(aboutItem);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,aboutItem->mapToScene({aboutItem->width()/2,aboutItem->height()/2}).toPoint());QTRY_VERIFY(about->property("opened").toBool());
        auto* menuBackground=about->property("background").value<QQuickItem*>();QVERIFY(menuBackground);QCOMPARE(menuBackground->property("color").value<QColor>(),QColor("#18181b"));QVERIFY(menuBackground->property("radius").toReal()>0);QVERIFY(window->grabWindow().save("build/screenshots/native-titlebar-about-menu.png"));QVERIFY(QMetaObject::invokeMethod(about,"close"));QTRY_VERIFY(!about->property("visible").toBool());
        window->showMaximized();QTRY_COMPARE(window->visibility(),QWindow::Maximized);QTest::qWait(100);QVERIFY(bar->isVisible());checkClientCoverage();
        QVERIFY(QMetaObject::invokeMethod(window,"toggleFullScreen"));QTRY_COMPARE(window->visibility(),QWindow::FullScreen);QTRY_VERIFY(!bar->isVisible());QTest::qWait(80);checkClientCoverage();
        window->showNormal();QTRY_COMPARE(window->visibility(),QWindow::Windowed);QTRY_VERIFY(bar->isVisible());QTest::qWait(100);QVERIFY(GetWindowRect(hwnd,&bounds));origin={};QVERIFY(ClientToScreen(hwnd,&origin));QVERIFY(origin.y-bounds.top<=2);
        auto* minimize=captionButton("captionMinimizeButton");QVERIFY(QMetaObject::invokeMethod(minimize,"clicked"));QTRY_COMPARE(window->visibility(),QWindow::Minimized);window->showNormal();QTRY_COMPARE(window->visibility(),QWindow::Windowed);
        auto* maximize=captionButton("captionMaximizeButton");QVERIFY(QMetaObject::invokeMethod(maximize,"clicked"));QTRY_COMPARE(window->visibility(),QWindow::Maximized);QVERIFY(QMetaObject::invokeMethod(maximize,"clicked"));QTRY_COMPARE(window->visibility(),QWindow::Windowed);
        auto* close=captionButton("captionCloseButton");QVERIFY(QMetaObject::invokeMethod(close,"clicked"));QTRY_VERIFY(!window->isVisible());
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
#else
        QSKIP("Requires Windows.");
#endif
    }
#ifdef Q_OS_LINUX
    void linuxTitleBarIntegratesMenusAndWindowControls(){
        QTemporaryDir dir;
        AppController controller(nullptr,dir.path());
        QQmlApplicationEngine engine;
        QSignalSpy warnings(&engine,&QQmlEngine::warnings);
        engine.rootContext()->setContextProperty("App",&controller);
        engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        QVERIFY(window->flags().testFlag(Qt::FramelessWindowHint));
        const auto platform=QGuiApplication::platformName();
        const bool roundsCorners=platform=="xcb" || platform=="offscreen";
        const auto checkCorners=[&]{
            const auto bounds=QRect(QPoint(0,0),window->size());
            QTRY_COMPARE(window->mask().boundingRect(),bounds);
            const auto mask=window->mask();
            QVERIFY(!mask.contains(bounds.topLeft()));
            QVERIFY(!mask.contains(bounds.topRight()));
            QVERIFY(!mask.contains(bounds.bottomLeft()));
            QVERIFY(!mask.contains(bounds.bottomRight()));
            QVERIFY(mask.contains(QPoint(bounds.center().x(),0)));
            QVERIFY(mask.contains(QPoint(0,bounds.center().y())));
        };
        if(roundsCorners){
            checkCorners();
            window->resize(window->size()-QSize(100,80));
            checkCorners();
        }

        auto* bar=window->findChild<QQuickItem*>("applicationMenuBar");
        auto* logo=window->findChild<QQuickItem*>("captionLogo");
        auto* dragArea=window->findChild<QQuickItem*>("captionDragArea");
        QVERIFY(bar && logo && dragArea);
        QCOMPARE(bar->mapToScene({0,0}).y(),0.);
        QVERIFY(logo->isVisible());
        QVERIFY(dragArea->width()>0);
        const auto center=[](QQuickItem* item){return item->mapToScene({item->width()/2,item->height()/2}).toPoint();};
        auto* minimize=findVisualItem(bar,"captionMinimizeButton");
        auto* maximize=findVisualItem(bar,"captionMaximizeButton");
        auto* close=findVisualItem(bar,"captionCloseButton");
        QVERIFY(minimize && maximize && close);
        QCOMPARE(center(logo).y(),center(maximize).y());

        const QStringList menus{"viewTitleBarMenu","aboutTitleBarMenu"};
        for(int i=0;i<menus.size();++i){
            auto* menu=window->findChild<QObject*>(menus[i]);
            QQuickItem* item=nullptr;
            QVERIFY(QMetaObject::invokeMethod(bar,"itemAt",Q_RETURN_ARG(QQuickItem*,item),Q_ARG(int,i)));
            QVERIFY(menu && item);
            QCOMPARE(center(item).y(),center(logo).y());
            QVERIFY(center(item).x()<dragArea->x());
            QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,center(item));
            QTRY_VERIFY(menu->property("opened").toBool());
            QVERIFY(QMetaObject::invokeMethod(menu,"close"));
            QTRY_VERIFY(!menu->property("visible").toBool());
        }
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,center(maximize));
        QTRY_COMPARE(window->visibility(),QWindow::Maximized);
        QTRY_VERIFY(window->mask().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(window,"toggleFullScreen"));
        QTRY_COMPARE(window->visibility(),QWindow::FullScreen);
        QTRY_VERIFY(!bar->isVisible());
        QTRY_VERIFY(window->mask().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(window,"toggleFullScreen"));
        QTRY_COMPARE(window->visibility(),QWindow::Maximized);
        QTRY_VERIFY(bar->isVisible());
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,center(maximize));
        QTRY_COMPARE(window->visibility(),QWindow::Windowed);
        if(roundsCorners)checkCorners();
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,center(minimize));
        QTRY_COMPARE(window->visibility(),QWindow::Minimized);
        window->showNormal();
        QTRY_COMPARE(window->visibility(),QWindow::Windowed);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,center(close));
        QTRY_VERIFY(!window->isVisible());
        QCOMPARE(warnings.count(),0);
    }
#endif
    void titleBarMenusAlignAndShowVersionUpdates(){
        const auto previousVersion=QCoreApplication::applicationVersion();
        const auto restoreVersion=qScopeGuard([&]{ QCoreApplication::setApplicationVersion(previousVersion); });
        QCoreApplication::setApplicationVersion("1.9.0");
        BrowserTestServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QByteArray response=R"({"tag_name":"v1.10.0"})";
        QByteArray status="200 OK";
        server.handle=[&](QTcpSocket* socket,const QByteArray& request){
            QVERIFY(request.startsWith("GET /latest "));
            BrowserTestServer::reply(socket,response,status);
        };
        AppUpdates updates(nullptr,QUrl(server.url("/latest")));

        QTemporaryDir dir;
        AppController controller(nullptr,dir.path());
        controller.setLanguage("pt-BR");
        QQmlApplicationEngine engine;
        QSignalSpy warnings(&engine,&QQmlEngine::warnings);
        engine.rootContext()->setContextProperty("App",&controller);
        engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* view=window->findChild<QObject*>("viewTitleBarMenu");
        auto* about=window->findChild<QObject*>("aboutTitleBarMenu");
        QVERIFY(view && about);
        QQuickItem* fullScreenEntry=nullptr;
        QQuickItem* updatesEntry=nullptr;
        QVERIFY(QMetaObject::invokeMethod(view,"itemAt",Q_RETURN_ARG(QQuickItem*,fullScreenEntry),Q_ARG(int,0)));
        QVERIFY(QMetaObject::invokeMethod(about,"itemAt",Q_RETURN_ARG(QQuickItem*,updatesEntry),Q_ARG(int,0)));
        QVERIFY(fullScreenEntry && updatesEntry);
        QVERIFY(fullScreenEntry->property("checkable").toBool());
        QCOMPARE(fullScreenEntry->property("leftPadding"),updatesEntry->property("leftPadding"));

        auto* action=window->findChild<QObject*>("versionUpdatesAction");
        auto* dialog=window->findChild<QObject*>("updateDialog");
        QVERIFY(action && dialog);
        QVERIFY(dialog->setProperty("updates",QVariant::fromValue(static_cast<QObject*>(&updates))));
        QVERIFY(QMetaObject::invokeMethod(action,"trigger"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        auto* installed=findVisualItem(window->contentItem(),"installedVersionLabel");
        auto* result=findVisualItem(window->contentItem(),"updateStatusLabel");
        auto* download=findVisualItem(window->contentItem(),"openUpdateDestinationButton");
        QVERIFY(installed && result && download);
        QCOMPARE(installed->property("text").toString(),QString("Versão instalada: 1.9.0"));
        QTRY_COMPARE(result->property("text").toString(),QString("Versão 1.10.0 disponível."));
        QCOMPARE(download->property("text").toString(),QString("Baixar atualização"));
        QCOMPARE(dialog->property("downloadUrl").toUrl(),QUrl("https://appscalar.vercel.app/#download"));

        response=R"({"tag_name":"v1.9.0"})";
        updates.check();
        QTRY_COMPARE(result->property("text").toString(),QString("O Scalar está atualizado."));
        status="503 Service Unavailable";
        updates.check();
        QTRY_VERIFY(updates.checkFailed());
        QVERIFY(download->isVisible());

        QVERIFY(QMetaObject::invokeMethod(dialog,"close"));
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QQmlComponent storeInstallation(&engine);
        storeInstallation.setData("import QtQml\nQtObject { readonly property bool storeInstallation: true }",{});
        std::unique_ptr<QObject> storeUpdates(storeInstallation.create());
        QVERIFY(storeUpdates);
        QVERIFY(dialog->setProperty("updates",QVariant::fromValue(storeUpdates.get())));
        QVERIFY(QMetaObject::invokeMethod(action,"trigger"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QCOMPARE(download->property("text").toString(),QString("Atualizar na Microsoft Store"));
        QCOMPARE(dialog->property("downloadUrl").toUrl(),QUrl("ms-windows-store://downloadsandupdates"));
        QVERIFY(dialog->setProperty("updates",QVariant::fromValue(static_cast<QObject*>(&updates))));
        QCOMPARE(warnings.count(),0);
        QVERIFY(controller.shutdown());
    }
    void contributionDialogCopiesValidPixAndAdaptsToThemes(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* action=window->findChild<QObject*>("contributeAction");auto* dialog=window->findChild<QObject*>("contributionDialog");QVERIFY(action);QVERIFY(dialog);
        QVERIFY(QMetaObject::invokeMethod(action,"trigger"));QTRY_VERIFY(dialog->property("opened").toBool());
        auto* key=findVisualItem(window->contentItem(),"contributionPixKey");QVERIFY(key);QCOMPARE(key->property("text").toString(),QString("6616c0e2-79f6-44c5-b067-0b8003f44aa6"));QVERIFY(key->property("readOnly").toBool());
        auto* copy=findVisualItem(window->contentItem(),"copyPixKeyButton");QVERIFY(copy);QVERIFY(QMetaObject::invokeMethod(copy,"clicked"));QCOMPARE(QGuiApplication::clipboard()->text(),key->property("text").toString());
        auto* payloadButton=findVisualItem(window->contentItem(),"copyPixPayloadButton");QVERIFY(payloadButton);QVERIFY(QMetaObject::invokeMethod(payloadButton,"clicked"));
        const auto payload=QGuiApplication::clipboard()->text().toUtf8();QVERIFY(payload.startsWith("000201"));QVERIFY(payload.contains(key->property("text").toString().toUtf8()));
        unsigned crc=0xffff;for(const auto byte:payload.first(payload.size()-4)){crc^=unsigned(uchar(byte))<<8;for(int bit=0;bit<8;++bit)crc=(crc&0x8000)?((crc<<1)^0x1021)&0xffff:(crc<<1)&0xffff;}
        QCOMPARE(payload.last(4),QByteArray::number(crc,16).rightJustified(4,'0').toUpper());
        QMap<QByteArray,QByteArray> fields;int offset=0;
        while(offset<payload.size()){const auto tag=payload.mid(offset,2);bool ok=false;const int length=payload.mid(offset+2,2).toInt(&ok);QVERIFY(ok);QVERIFY(offset+4+length<=payload.size());fields[tag]=payload.mid(offset+4,length);offset+=4+length;}
        QCOMPARE(fields["53"],QByteArray("986"));QCOMPARE(fields["58"],QByteArray("BR"));QCOMPARE(fields["60"],QByteArray("SUME"));QVERIFY(!fields.contains("54"));QCOMPARE(fields["62"],QByteArray("0503***"));
        auto* qr=findVisualItem(window->contentItem(),"contributionQrCode");QVERIFY(qr);QTRY_COMPARE(qr->property("status").toInt(),1);
        const QImage bitmap(":/assets/donations/pix.png");QVERIFY(!bitmap.isNull());QCOMPARE(bitmap.width(),bitmap.height());QCOMPARE(bitmap.pixelColor(0,0),QColor(Qt::white));
        QDir().mkpath("build/screenshots");
        for(const auto& theme:QStringList{"Dark","Light"}){controller.setTheme(theme);QTest::qWait(200);QVERIFY(window->grabWindow().save("build/screenshots/contribution-"+theme.toLower()+".png"));}
        window->resize(400,540);QTest::qWait(80);
        const auto buttonBottom=payloadButton->mapToScene({0,payloadButton->height()}).y();QVERIFY(buttonBottom<=window->height());
        QVERIFY(window->grabWindow().save("build/screenshots/contribution-compact.png"));
        auto* close=findVisualItem(window->contentItem(),"closeContributionButton");QVERIFY(close);QVERIFY(QMetaObject::invokeMethod(close,"clicked"));QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());QGuiApplication::clipboard()->clear();
    }
    void commandShortcutsRejectConflictsPersistAndRestore(){
        QTemporaryDir dir;const auto database=dir.filePath("commands.sqlite");
        {
            Library library(database);CommandShortcuts commands;commands.load(&library);
            QVERIFY(commands.entries().size()>=40);
            QVERIFY(commands.setShortcut("pen","E").contains("Borracha"));
            QVERIFY(commands.setShortcut("pen","]").contains("borracha"));
            QVERIFY(!commands.setShortcut("pen","Alt+F4").isEmpty());
            QVERIFY(!commands.setShortcut("pen","Ctrl+A").isEmpty());
            QVERIFY(!commands.setShortcut("pen","Ctrl+X, Ctrl+Y").isEmpty());
            QVERIFY(commands.setShortcut("pen","F6").isEmpty());
            QVERIFY(commands.setShortcut("eraser","P").isEmpty());
            QVERIFY(commands.setShortcut("hand","J").isEmpty());
            QVERIFY(commands.matches("pen",Qt::Key_F6,0));QVERIFY(!commands.matches("pen",Qt::Key_P,0));
            QVERIFY(commands.setShortcut("color7","").isEmpty());
        }
        {
            Library library(database);CommandShortcuts commands;commands.load(&library);
            QVERIFY(commands.matches("pen",Qt::Key_F6,0));QVERIFY(commands.matches("eraser",Qt::Key_P,0));QVERIFY(commands.matches("hand",Qt::Key_J,0));QCOMPARE(commands.bindings()["color7"].toStringList().size(),0);
            commands.resetDefaults();QVERIFY(commands.matches("pen",Qt::Key_P,0));QVERIFY(commands.matches("eraser",Qt::Key_E,0));QVERIFY(commands.matches("hand",Qt::Key_H,0));QVERIFY(commands.matches("color7",Qt::Key_7,0));
        }
        { Library library(database);CommandShortcuts commands;commands.load(&library);QVERIFY(commands.matches("pen",Qt::Key_P,0)); }
    }
    void commandPaletteCapturesWithoutExecutingAndAppliesBindings(){
        QTemporaryDir dir;AppController controller(nullptr,dir.path());controller.newDefault();QTRY_VERIFY(!controller.busy());
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));QCOMPARE(window->title(),QString("Scalar"));
        QVERIFY(window->findChild<QObject*>("applicationMenuBar"));QVERIFY(window->findChild<QObject*>("viewFullScreenAction"));QVERIFY(window->findChild<QObject*>("developerProfileAction"));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);auto* palette=window->findChild<QObject*>("commandPaletteDialog");QVERIFY(palette);
        canvas->forceActiveFocus();QTest::keyClick(window,Qt::Key_P,Qt::ControlModifier|Qt::ShiftModifier);QTRY_VERIFY(palette->property("opened").toBool());
        auto* search=findVisualItem(window->contentItem(),"commandSearchField");QVERIFY(search);search->setProperty("text","Caneta");
        auto* change=findVisualItem(window->contentItem(),"commandShortcut_pen");QVERIFY(change);QVERIFY(QMetaObject::invokeMethod(change,"clicked"));auto* capture=window->findChild<QObject*>("captureCommandShortcutDialog");QVERIFY(capture);QTRY_VERIFY(capture->property("opened").toBool());
        QTest::keyClick(window,Qt::Key_E);QTRY_VERIFY(capture->property("error").toString().contains("Borracha"));QCOMPARE(canvas->tool(),QString("pen"));
        QTest::keyClick(window,Qt::Key_F11);QTRY_VERIFY(capture->property("error").toString().contains("Tela cheia"));QVERIFY(window->visibility()!=QWindow::FullScreen);
        QTest::keyClick(window,Qt::Key_F6);QTRY_COMPARE(capture->property("proposed").toString(),QString("F6"));QVERIFY(capture->property("error").toString().isEmpty());
        auto* save=findVisualItem(window->contentItem(),"saveCommandShortcutButton");QVERIFY(save);QVERIFY(QMetaObject::invokeMethod(save,"clicked"));QTRY_VERIFY(!capture->property("visible").toBool());
        QDir().mkpath("build/screenshots");QVERIFY(window->grabWindow().save("build/screenshots/command-palette.png"));
        window->resize(520,640);QTest::qWait(60);QVERIFY(palette->property("width").toDouble()<=window->width()-32);QVERIFY(palette->property("height").toDouble()<=window->height()-32);QVERIFY(window->grabWindow().save("build/screenshots/command-palette-small.png"));window->resize(1200,800);
        QVERIFY(QMetaObject::invokeMethod(palette,"close"));QTRY_VERIFY(!palette->property("visible").toBool());canvas->forceActiveFocus();canvas->setTool("eraser");QTest::keyClick(window,Qt::Key_F6);QTRY_COMPARE(canvas->tool(),QString("pen"));canvas->setTool("eraser");QTest::keyClick(window,Qt::Key_P);QCOMPARE(canvas->tool(),QString("eraser"));
        QVERIFY(controller.commands()->setShortcut("hand","J").isEmpty());canvas->setTool("pen");QTest::keyPress(window,Qt::Key_J);QCOMPARE(canvas->tool(),QString("hand"));QTest::keyRelease(window,Qt::Key_J);QCOMPARE(canvas->tool(),QString("pen"));
        QVERIFY(QMetaObject::invokeMethod(palette,"open"));QTRY_VERIFY(palette->property("opened").toBool());auto* reset=findVisualItem(window->contentItem(),"restoreCommandDefaultsButton");QVERIFY(reset);QVERIFY(QMetaObject::invokeMethod(reset,"clicked"));auto* confirm=window->findChild<QObject*>("restoreCommandDefaultsDialog");QVERIFY(confirm);QTRY_VERIFY(confirm->property("opened").toBool());auto* restore=findVisualItem(window->contentItem(),"confirmRestoreCommandDefaultsButton");QVERIFY(restore);QVERIFY(QMetaObject::invokeMethod(restore,"clicked"));QTRY_VERIFY(!confirm->property("visible").toBool());QVERIFY(controller.commands()->matches("pen",Qt::Key_P,0));
        QVERIFY(QMetaObject::invokeMethod(palette,"close"));QTRY_VERIFY(!palette->property("visible").toBool());canvas->forceActiveFocus();canvas->setTool("eraser");QTest::keyClick(window,Qt::Key_P);QCOMPARE(canvas->tool(),QString("pen"));
        auto* fullScreen=window->findChild<QObject*>("viewFullScreenAction");QVERIFY(fullScreen);QVERIFY(QMetaObject::invokeMethod(fullScreen,"trigger"));QTRY_COMPARE(window->visibility(),QWindow::FullScreen);QVERIFY(QMetaObject::invokeMethod(fullScreen,"trigger"));QTRY_VERIFY(window->visibility()!=QWindow::FullScreen);
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void commandPaletteScrollsWithWheelAndTouchpad(){
        QTemporaryDir dir;
        AppController controller(nullptr,dir.path());
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("App",&controller);
        engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto* palette=window->findChild<QObject*>("commandPaletteDialog");
        QVERIFY(palette);
        QVERIFY(QMetaObject::invokeMethod(palette,"open"));
        QTRY_VERIFY(palette->property("opened").toBool());
        auto* list=findVisualItem(window->contentItem(),"commandList");
        auto* shortcut=findVisualItem(window->contentItem(),"commandShortcut_new");
        QVERIFY(list && shortcut);
        QVERIFY(list->property("contentHeight").toReal()>list->height());

        const auto position=shortcut->mapToScene({shortcut->width()/2,shortcut->height()/2});
        const auto scroll=[&](QPoint pixels,QPoint angle,Qt::ScrollPhase phase){
            QWheelEvent event(position,window->mapToGlobal(position),pixels,angle,
                Qt::NoButton,Qt::NoModifier,phase,false);
            QCoreApplication::sendEvent(window,&event);
        };
        const auto contentY=[&]{return list->property("contentY").toReal();};
        const auto top=contentY();
        scroll({},QPoint(0,-120),Qt::NoScrollPhase);
        QTRY_VERIFY(contentY()>top);
        scroll({},QPoint(0,120),Qt::NoScrollPhase);
        QTRY_COMPARE(contentY(),top);

        scroll(QPoint(0,-19),{},Qt::ScrollUpdate);
        QTRY_COMPARE(contentY(),top+19);
        scroll(QPoint(0,200),{},Qt::ScrollUpdate);
        QTRY_COMPARE(contentY(),top);
    }
    void libraryPagesShareHeaderAndContentMargins(){
        QTemporaryDir dir;AppController controller(nullptr,dir.path());controller.setTheme("Dark");controller.setReducedEffects(true);
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));auto* home=window->findChild<QQuickItem*>("libraryHomePage");QVERIFY(home);
        for(const auto& size:QList<QSize>{{1900,1000},{1200,800},{680,640}}){
            window->resize(size);home->setProperty("viewMode","folder");QTest::qWait(60);
            auto* baseline=findVisualItem(window->contentItem(),"libraryPageLayout");auto* heading=findVisualItem(window->contentItem(),"libraryPageHeader");QVERIFY(baseline);QVERIFY(heading);
            const auto position=baseline->mapToScene({0,0});const auto width=baseline->width();const auto headerPosition=heading->mapToScene({0,0});const auto headerHeight=heading->height();
            for(const auto& mode:QStringList{"settings","trash"}){
                home->setProperty("viewMode",mode);QTRY_VERIFY(findVisualItem(window->contentItem(),mode+"PageLayout"));QTest::qWait(30);
                auto* layout=findVisualItem(window->contentItem(),mode+"PageLayout");auto* header=findVisualItem(window->contentItem(),mode+"PageHeader");QVERIFY(header);
                QCOMPARE(layout->mapToScene({0,0}),position);QCOMPARE(layout->width(),width);QCOMPARE(header->mapToScene({0,0}),headerPosition);QCOMPARE(header->height(),headerHeight);
                QDir().mkpath("build/screenshots");QVERIFY(window->grabWindow().save("build/screenshots/"+mode+"-spacing-"+QString::number(size.width())+".png"));
            }
        }
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void portableBackupRoundTrip(){
        QTemporaryDir work;
        const auto zip=QUrl::fromLocalFile(work.filePath("backup.zip"));
        AppController source(nullptr,work.filePath("source"));
        source.setTheme("Dark");source.setShortenGuidedStroke(true);source.setHoldDelay(750);
        QVERIFY(source.commands()->setShortcut("pen","Ctrl+Alt+9").isEmpty());
        const auto folder=source.saveFolder({},"Aulas","#268fb5");
        source.newDefault();source.addPage();
        const auto external=work.filePath("external.scalar");
        source.saveAs(QUrl::fromLocalFile(external));QTRY_VERIFY(!source.busy());source.home();
        const auto id=source.recentProjects().first().toMap()["id"].toString();
        QVERIFY(source.moveProjectToFolder(id,folder));
        source.newDefault();source.home();QTRY_VERIFY(!source.busy());
        QString deleted;
        for(const auto& entry:source.recentProjects())if(entry.toMap()["id"].toString()!=id)deleted=entry.toMap()["id"].toString();
        QVERIFY(!deleted.isEmpty());source.trashProject(deleted);QTRY_VERIFY(!source.busy());
        const auto before=source.recentProjects();
        source.setLanguage("en");
        QCOMPARE(source.recentProjects(),before);
        QCOMPARE(source.exportBackup(zip),QString());
        AppController dest(nullptr,work.filePath("dest"));dest.setTheme("Light");dest.setLanguage("pt-BR");
        QCOMPARE(dest.importBackup(zip),QString());QCOMPARE(dest.language(),"en");QCOMPARE(dest.theme(),"Dark");QCOMPARE(dest.holdDelay(),750);QVERIFY(dest.shortenGuidedStroke());
        QCOMPARE(dest.commands()->describe("pen"),source.commands()->describe("pen"));
        QCOMPARE(dest.trashedProjects().size(),1);QCOMPARE(dest.recentProjects().size(),1);
        const auto entry=dest.recentProjects().first().toMap();QCOMPARE(entry["folderId"].toString(),folder);
        QVERIFY(QFileInfo::exists(QUrl(entry["thumbnail"].toString()).toLocalFile()));
        const auto path=entry["path"].toString();QVERIFY(path.startsWith(work.filePath("dest")+"/"));QCOMPARE(ProjectStore::load(path).project.pages.size(),std::size_t(2));
        QFile old(external),restored(path);QVERIFY(old.open(QIODevice::ReadOnly));QVERIFY(restored.open(QIODevice::ReadOnly));QCOMPARE(restored.readAll(),old.readAll());restored.close();old.close();
        const auto bad=work.filePath("broken.zip");QFile damaged(bad);QVERIFY(damaged.open(QIODevice::WriteOnly));damaged.write("broken");damaged.close();
        QVERIFY(!dest.importBackup(QUrl::fromLocalFile(bad)).isEmpty());QVERIFY(QFile::exists(path));QCOMPARE(dest.theme(),"Dark");
        dest.restoreProject(deleted);QTRY_VERIFY(!dest.busy());QCOMPARE(dest.recentProjects().size(),2);
        QCOMPARE(dest.factoryReset(),QString());QCOMPARE(dest.theme(),"System");QVERIFY(dest.recentProjects().isEmpty());QVERIFY(dest.folders().isEmpty());QVERIFY(dest.trashedProjects().isEmpty());QVERIFY(!QFile::exists(path));QVERIFY(QFile::exists(external));
        QCOMPARE(dest.importBackup(zip),QString());QCOMPARE(dest.recentProjects().size(),1);QVERIFY(dest.shutdown());QVERIFY(source.shutdown());
    }
    void backupResetRequiresConfirmation(){
        QTemporaryDir data;AppController app(nullptr,data.path());app.setTheme("Dark");
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);
        engine.rootContext()->setContextProperty("App",&app);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto click=[&](const char* name){auto* item=findVisualItem(window->contentItem(),name);QVERIFY(item);QVERIFY(QMetaObject::invokeMethod(item,"clicked"));};
        click("sidebarSection_backup");QTRY_VERIFY(window->findChild<QObject*>("backupPage"));click("factoryResetButton");
        auto* dialog=window->findChild<QObject*>("backupConfirmation");QVERIFY(dialog);QTRY_VERIFY(dialog->property("opened").toBool());
        QCOMPARE(app.theme(),"Dark");click("cancelBackupConfirmation");QTRY_VERIFY(!dialog->property("visible").toBool());QCOMPARE(app.theme(),"Dark");
        click("factoryResetButton");QTRY_VERIFY(dialog->property("opened").toBool());click("acceptBackupConfirmation");QCOMPARE(app.theme(),"System");
        QCOMPARE(warnings.size(),0);QVERIFY(app.shutdown());
    }
    void globalSettingsNavigationAndGuidedStrokeDefault(){
        QTemporaryDir directory;
        {
            AppController controller(nullptr,directory.path());controller.setShortenGuidedStroke(false);
            QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);
            engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
            QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(window);
            QVERIFY(QTest::qWaitForWindowExposed(window));
            auto* section=findVisualItem(window->contentItem(),"sidebarSection_settings");QVERIFY(section);QVERIFY(section->isVisible());
            QVERIFY(!window->findChild<QObject*>("homeSettingsButton"));
            QVERIFY(QMetaObject::invokeMethod(section,"clicked"));
            QTRY_VERIFY(window->findChild<QObject*>("settingsPage"));
            auto* settings=window->findChild<QObject*>("settingsPage");
            connect(&controller,&AppController::languageChanged,&engine,&QQmlEngine::retranslate);
            auto* language=settings->findChild<QObject*>("languageSelector");
            QVERIFY(language);
            auto* dialog=window->findChild<QObject*>("importBoardFileDialog");
            QVERIFY(dialog);
            QVERIFY(QMetaObject::invokeMethod(language,"activated",Q_ARG(int,2)));
            QCOMPARE(controller.language(),"en");
            QTRY_COMPARE(dialog->property("title").toString(),"Import board");
            QCOMPARE(language->property("displayText").toString(),"English");
            QVERIFY(QMetaObject::invokeMethod(language,"activated",Q_ARG(int,1)));
            QTRY_COMPARE(dialog->property("title").toString(),"Importar quadro");
            QCOMPARE(language->property("displayText").toString(),"Português (Brasil)");
            auto* toggle=settings->findChild<QObject*>("shortenGuidedStrokeToggle");QVERIFY(toggle);
            toggle->setProperty("checked",true);QVERIFY(QMetaObject::invokeMethod(toggle,"toggled"));QVERIFY(controller.shortenGuidedStroke());
            CanvasItem first,second;first.setController(&controller);second.setController(&controller);
            QVERIFY(first.shortenGuidedStroke());QVERIFY(second.shortenGuidedStroke());
            controller.newDefault();QVERIFY(first.shortenGuidedStroke());
            controller.newDefault();QVERIFY(second.shortenGuidedStroke());
            controller.setShortenGuidedStroke(false);QVERIFY(!first.shortenGuidedStroke());QVERIFY(!second.shortenGuidedStroke());
            controller.setShortenGuidedStroke(true);
            QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
        }
        AppController reopened(nullptr,directory.path());QVERIFY(reopened.shortenGuidedStroke());QVERIFY(reopened.shutdown());
    }
    void guidedStrokeCanBeShortenedByRetracing(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();
        const bool previous=canvas.shortenGuidedStroke();
        QPointingDevice pen("Test stylus",123,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,3);
        for(bool tablet:{false,true})for(bool arc:{false,true})for(bool enabled:{false,true})for(bool reverse:{false,true}){
            canvas.setRulerVisible(!arc);canvas.setProtractorVisible(arc);canvas.setTool("pen");canvas.setShortenGuidedStroke(enabled);
            const auto g=arc?canvas.protractorGeometry():canvas.rulerGeometry();
            const QPointF origin(g["x"].toDouble(),g["y"].toDouble());
            const double scale=arc?g["radius"].toDouble():g["scale"].toDouble();
            const auto point=[&](double coordinate){return arc?origin+QPointF(std::cos(coordinate*std::numbers::pi/180),-std::sin(coordinate*std::numbers::pi/180))*scale:origin+QPointF(coordinate*scale,0);};
            const auto send=[&](QEvent::Type type,double coordinate){
                const auto p=point(coordinate);const bool move=type==QEvent::MouseMove,release=type==QEvent::MouseButtonRelease;
                if(tablet){
                    QTabletEvent event(release?QEvent::TabletRelease:move?QEvent::TabletMove:QEvent::TabletPress,&pen,p,p,release?0.:.7,0,0,0,0,0,Qt::NoModifier,move?Qt::NoButton:Qt::LeftButton,release?Qt::NoButton:Qt::LeftButton);
                    QCoreApplication::sendEvent(&canvas,&event);return;
                }
                QMouseEvent event(type,p,p,move?Qt::NoButton:Qt::LeftButton,release?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
                if(move)canvas.mouseMoveEvent(&event);else if(release)canvas.mouseReleaseEvent(&event);else canvas.mousePressEvent(&event);
            };
            const auto value=[&](double coordinate){return reverse?120-coordinate:coordinate;};
            send(QEvent::MouseButtonPress,value(30));send(QEvent::MouseMove,value(60));send(QEvent::MouseMove,value(90));
            send(QEvent::MouseMove,value(70));send(QEvent::MouseMove,value(65));send(QEvent::MouseButtonRelease,value(65));
            QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
            for(const auto& sample:controller.page()->strokes.front().samples){
                const auto p=canvas.screenPoint({sample.position.x,sample.position.y})-origin;
                const double coordinate=arc?std::atan2(-p.y(),p.x())*180/std::numbers::pi:p.x()/scale;
                const double progress=reverse?120-coordinate:coordinate;
                QVERIFY(progress>=30-1e-6);QVERIFY(progress<=(enabled?65.:90.)+1e-6);
            }
            controller.undo();QVERIFY(controller.page()->strokes.empty());controller.redo();QCOMPARE(controller.page()->strokes.size(),std::size_t(1));controller.undo();
        }
        canvas.setShortenGuidedStroke(previous);
    }
    void protractorGuideSnapsAndKeepsInkOnArc(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* ui=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(ui);ui->setTool("protractor");QVERIFY(ui->protractorVisible());
        QVERIFY(window->findChild<QQuickItem*>("protractorToolButton"));QVERIFY(window->findChild<QQuickItem*>("protractorScale"));QVERIFY(window->findChild<QQuickItem*>("protractorNumbers"));
        ui->setProtractorNumbers(false);QTest::qWait(30);ui->setProtractorNumbers(true);QTest::qWait(30);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("protractor");
        QPointingDevice pen("Test stylus",123,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,3);
        bool tablet=false;
        const auto send=[&](QEvent::Type type,QPointF p){
            const bool release=type==QEvent::MouseButtonRelease,move=type==QEvent::MouseMove;
            if(tablet){QTabletEvent event(release?QEvent::TabletRelease:move?QEvent::TabletMove:QEvent::TabletPress,&pen,p,p,release?0.:.7,0,0,0,0,0,Qt::NoModifier,move?Qt::NoButton:Qt::LeftButton,release?Qt::NoButton:Qt::LeftButton);QCoreApplication::sendEvent(&canvas,&event);}
            else {QMouseEvent event(type,p,p,move?Qt::NoButton:Qt::LeftButton,release?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(release)canvas.mouseReleaseEvent(&event);else canvas.mouseMoveEvent(&event);}
        };
        for(bool stylus:{false,true})for(double rotation:{0.,37.})for(double radius:{25.,50.})for(bool ongoing:{false,true}){
            tablet=stylus;canvas.setProtractorRadius(radius);canvas.setProtractorAngle(rotation);canvas.setTool("pen");
            const auto g=canvas.protractorGeometry();const QPointF center(g["x"].toDouble(),g["y"].toDouble());const double scale=g["radius"].toDouble()/radius;
            const auto point=[&](double degrees,double distance){const double a=(degrees+rotation)*std::numbers::pi/180;return center+QPointF(std::cos(a),-std::sin(a))*distance*scale;};
            send(QEvent::MouseButtonPress,point(80,radius+(ongoing?8:1)));QVERIFY(canvas.drawing());
            if(ongoing)send(QEvent::MouseMove,point(80,radius-8));
            send(QEvent::MouseMove,point(120,radius+15));send(QEvent::MouseMove,point(40,radius-10));send(QEvent::MouseButtonRelease,point(150,radius+20));
            QCOMPARE(controller.page()->strokes.size(),std::size_t(1));const auto& samples=controller.page()->strokes.front().samples;QVERIFY(samples.size()>20);
            for(std::size_t i=ongoing?1:0;i<samples.size();++i){auto q=canvas.screenPoint({samples[i].position.x,samples[i].position.y});QVERIFY(std::abs(QLineF(q,center).length()/scale-radius)<1e-6);}
            controller.undo();
        }
        // Leaving either arc end must not draw the opposite half when the
        // pointer crosses the baseline's midpoint. Reentry at that end resumes.
        for(bool stylus:{false,true})for(double rotation:{0.,37.})for(bool left:{false,true}){
            tablet=stylus;canvas.setTool("pen");canvas.setProtractorAngle(rotation);
            const auto g=canvas.protractorGeometry();const QPointF center(g["x"].toDouble(),g["y"].toDouble());
            const double scale=g["radius"].toDouble()/canvas.protractorRadius(),r=canvas.protractorRadius();
            const auto point=[&](double x,double y){const auto q=rotatePoint({x,y},{},-rotation*std::numbers::pi/180);return center+QPointF(q.x,q.y)*scale;};
            const double side=left?-1.:1.;
            send(QEvent::MouseButtonPress,point(side*r*.995,-r*.1));QVERIFY(canvas.drawing());
            send(QEvent::MouseMove,point(side*r,2));
            send(QEvent::MouseMove,point(-side*r,2));
            send(QEvent::MouseMove,point(-side*r,-2));
            send(QEvent::MouseMove,point(side*r,2));
            send(QEvent::MouseMove,point(side*r*.98,-r*.2));
            send(QEvent::MouseButtonRelease,point(side*r*.98,-r*.2));
            QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
            for(const auto& sample:controller.page()->strokes.front().samples){
                const auto q=canvas.screenPoint({sample.position.x,sample.position.y})-center;
                const auto local=rotatePoint({q.x()/scale,q.y()/scale},{},rotation*std::numbers::pi/180);
                QVERIFY2(side*local.x>r*.95,qPrintable(QString("stylus=%1 rotation=%2 left=%3 x=%4 y=%5 radius=%6 samples=%7").arg(stylus).arg(rotation).arg(left).arg(local.x).arg(local.y).arg(r).arg(controller.page()->strokes.front().samples.size())));QVERIFY(std::abs(length(local)-r)<1e-6);
            }
            controller.undo();
        }
        tablet=false;canvas.setTool("protractor");canvas.setGeometryMagnet(true);
        const auto g=canvas.protractorGeometry();QPointF center(g["x"].toDouble(),g["y"].toDouble());
        // The center snaps only on release; rotation keeps that exact center.
        const auto target=(center+QPointF(40,30)-canvas.screenPoint({0,0}))/(g["radius"].toDouble()/canvas.protractorRadius());
        StrokeObject endpoint;endpoint.id=newId();endpoint.samples={{{target.x(),target.y()},1}};controller.addStroke(endpoint);
        canvas.setTool("select");
        send(QEvent::MouseButtonPress,center);QCOMPARE(canvas.tool(),QString("protractor"));
        send(QEvent::MouseMove,center+QPointF(43,32));
        QVERIFY(std::abs(canvas.protractorGeometry()["x"].toDouble()-center.x()-43)<1e-6);
        send(QEvent::MouseButtonRelease,center+QPointF(43,32));
        QCOMPARE(canvas.protractorGeometry()["x"].toDouble(),center.x()+40);QCOMPARE(canvas.protractorGeometry()["y"].toDouble(),center.y()+30);
        canvas.setProtractorAngle(0);const auto snapped=canvas.protractorGeometry();center={snapped["x"].toDouble(),snapped["y"].toDouble()};const double r=snapped["radius"].toDouble();
        canvas.setTool("select");
        send(QEvent::MouseButtonPress,center+QPointF(.72*r,-.16*r));QCOMPARE(canvas.tool(),QString("protractor"));
        send(QEvent::MouseMove,center+QPointF(.4*r,-.6*r));send(QEvent::MouseButtonRelease,center+QPointF(.4*r,-.6*r));
        QCOMPARE(canvas.protractorGeometry()["x"].toDouble(),center.x());QCOMPARE(canvas.protractorGeometry()["y"].toDouble(),center.y());QVERIFY(std::abs(canvas.protractorAngle())>10);
        QCOMPARE(warnings.size(),0);QVERIFY(controller.shutdown());
    }
    void rulerLocksInitialEdgeUntilRelease(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();canvas.setRulerVisible(true);canvas.setTool("pen");
        QPointingDevice pen("Test stylus",123,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,3);
        for(bool flipped:{false,true})for(bool tablet:{false,true})for(double rotation:{0.,32.})for(int edge:{0,1})for(double side:{-1.,1.})for(bool reverse:{false,true}){
            if(canvas.rulerGeometry()["flipped"].toBool()!=flipped)canvas.flipRuler();
            canvas.setRulerAngle(rotation);
            const auto g=canvas.rulerGeometry();const double scale=g["scale"].toDouble(),angle=rotation*std::numbers::pi/180;
            const auto point=[&](double x,double y){return QPointF(g["x"].toDouble()+scale*(x*std::cos(angle)-y*std::sin(angle)),g["y"].toDouble()+scale*(x*std::sin(angle)+y*std::cos(angle)));};
            const auto send=[&](QEvent::Type type,QPointF local){
                if(tablet){const bool release=type==QEvent::MouseButtonRelease,move=type==QEvent::MouseMove;QTabletEvent event(release?QEvent::TabletRelease:move?QEvent::TabletMove:QEvent::TabletPress,&pen,local,local,release?0.:.7,0,0,0,0,0,Qt::NoModifier,move?Qt::NoButton:Qt::LeftButton,release?Qt::NoButton:Qt::LeftButton);QCoreApplication::sendEvent(&canvas,&event);}
                else {QMouseEvent event(type,local,local,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseButtonRelease)canvas.mouseReleaseEvent(&event);else canvas.mouseMoveEvent(&event);}
            };
            const double y=edge*RulerGeometry::widthMm;
            send(QEvent::MouseButtonPress,point(reverse?90:20,y+side));QVERIFY(canvas.drawing());
            send(QEvent::MouseMove,point(reverse?70:40,6));
            send(QEvent::MouseMove,point(reverse?50:60,-40));
            send(QEvent::MouseMove,point(reverse?-20:canvas.rulerLength()+20,50));
            send(QEvent::MouseButtonRelease,point(reverse?-20:canvas.rulerLength()+20,50));
            QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
            const auto& stroke=controller.page()->strokes.front();QVERIFY(stroke.samples.size()>=3);
            for(const auto& sample:stroke.samples){const auto screen=canvas.screenPoint({sample.position.x,sample.position.y});const auto offset=screen-point(0,0);const double x=(offset.x()*std::cos(angle)+offset.y()*std::sin(angle))/scale;const double localY=(-offset.x()*std::sin(angle)+offset.y()*std::cos(angle))/scale;QVERIFY(std::abs(localY-y)<1e-8);QVERIFY(x>=-1e-8&&x<=canvas.rulerLength()+1e-8);}
            const auto last=stroke.samples.back().position;QVERIFY(QLineF(canvas.screenPoint({last.x,last.y}),point(reverse?0:canvas.rulerLength(),y)).length()<1e-6);
            controller.undo();QVERIFY(controller.page()->strokes.empty());
        }
        QVERIFY(controller.shutdown());
    }
    void rulerCapturesAnOngoingFreehandStroke(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();canvas.setRulerVisible(true);canvas.setTool("pen");
        QPointingDevice pen("Test stylus",123,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,3);
        for(bool tablet:{false,true})for(double rotation:{0.,-25.2})for(int edge:{0,1})for(bool crossing:{false,true}){
            canvas.setRulerAngle(rotation);const auto g=canvas.rulerGeometry();const double scale=g["scale"].toDouble(),angle=rotation*std::numbers::pi/180;
            const auto point=[&](double x,double y){return QPointF(g["x"].toDouble()+scale*(x*std::cos(angle)-y*std::sin(angle)),g["y"].toDouble()+scale*(x*std::sin(angle)+y*std::cos(angle)));};
            const auto local=[&](Point p){const auto offset=canvas.screenPoint({p.x,p.y})-point(0,0);return QPointF((offset.x()*std::cos(angle)+offset.y()*std::sin(angle))/scale,(-offset.x()*std::sin(angle)+offset.y()*std::cos(angle))/scale);};
            const auto send=[&](QEvent::Type type,QPointF p){
                const bool release=type==QEvent::MouseButtonRelease,move=type==QEvent::MouseMove;
                if(tablet){QTabletEvent event(release?QEvent::TabletRelease:move?QEvent::TabletMove:QEvent::TabletPress,&pen,p,p,release?0.:.7,0,0,0,0,0,Qt::NoModifier,move?Qt::NoButton:Qt::LeftButton,release?Qt::NoButton:Qt::LeftButton);QCoreApplication::sendEvent(&canvas,&event);}
                else {QMouseEvent event(type,p,p,move?Qt::NoButton:Qt::LeftButton,release?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(release)canvas.mouseReleaseEvent(&event);else canvas.mouseMoveEvent(&event);}
            };
            const double y=edge*RulerGeometry::widthMm,outside=edge?1.:-1.;
            send(QEvent::MouseButtonPress,point(20,y+outside*15));
            send(QEvent::MouseMove,point(30,y+outside*10));
            send(QEvent::MouseMove,point(50,y+outside*(crossing?-30:1)));
            QVERIFY(canvas.drawing());
            send(QEvent::MouseMove,point(70,y+outside*25));
            send(QEvent::MouseMove,point(canvas.rulerLength()+20,y-outside*25));
            send(QEvent::MouseButtonRelease,point(canvas.rulerLength()+20,y-outside*25));
            QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
            const auto& samples=controller.page()->strokes.front().samples;QVERIFY(samples.size()>=5);
            QVERIFY(std::abs(local(samples[0].position).y()-y-outside*15)<1e-8);
            QVERIFY(std::abs(local(samples[1].position).y()-y-outside*10)<1e-8);
            for(std::size_t i=2;i<samples.size();++i){const auto p=local(samples[i].position);QVERIFY(std::abs(p.y()-y)<1e-8);QVERIFY(p.x()>=-1e-8&&p.x()<=canvas.rulerLength()+1e-8);}
            QVERIFY(std::abs(local(samples.back().position).x()-canvas.rulerLength())<1e-8);
            controller.undo();QVERIFY(controller.page()->strokes.empty());
        }
        QVERIFY(controller.shutdown());
    }
    void rulerBlocksInkInsideBody(){
        QTemporaryDir dir;AppController controller(nullptr,dir.path());controller.newDefault();controller.setRecognitionEnabled(false);
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);canvas->setRulerVisible(true);canvas->setTool("pen");
        for(double angle:{0.,25.})for(bool snap:{false,true}){
            canvas->setRulerAngle(angle);canvas->setRulerSnap(snap);const auto map=canvas->rulerGeometry();const double scale=map["scale"].toDouble(),a=angle*std::numbers::pi/180;
            const auto point=[&](double x,double y){return canvas->mapToScene({map["x"].toDouble()+scale*(x*std::cos(a)-y*std::sin(a)),map["y"].toDouble()+scale*(x*std::sin(a)+y*std::cos(a))}).toPoint();};
            const auto start=point(20,-1),along=point(40,-1),inside=point(40,6);
            const auto count=controller.page()->strokes.size();QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start);QTest::mouseMove(window,along);QTest::mouseMove(window,inside);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,inside);
            QCOMPARE(controller.page()->strokes.size(),count+1);QVERIFY(!canvas->drawing());
            const auto& stroke=controller.page()->strokes.back();const auto last=stroke.samples.back().position;
            // Measure perpendicular distance in the ruler's local coordinates.
            const auto end=canvas->screenPoint({last.x,last.y});
            const auto offset=end-QPointF(map["x"].toDouble(),map["y"].toDouble());
            const double normal=(offset.y()*std::cos(a)-offset.x()*std::sin(a))/scale;
            QVERIFY2(std::abs(normal)<1.,qPrintable(QString::number(normal)));
            controller.undo();QCOMPARE(controller.page()->strokes.size(),count);
        }
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void compassCenterMarkIsErasableInkAndSessionScoped(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.setTheme("Dark");controller.newDefault();
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);QTRY_VERIFY(!controller.busy());canvas->setTool("compass");
        auto* options=findVisualItem(window->contentItem(),"toolOptionsBar");QVERIFY(options);QVERIFY(options->isVisible());
        QVERIFY(QMetaObject::invokeMethod(findVisualItem(window->contentItem(),"toolMoreOptionsButton"),"clicked"));QCoreApplication::processEvents();
        auto* toggle=findVisualItem(window->contentItem(),"toolbarCompassMarkCenter");QVERIFY(toggle);QVERIFY(toggle->isVisible());QVERIFY(toggle->property("checked").toBool());
        auto* draw=window->findChild<QObject*>("toolbarDrawCompassCircle");QVERIFY(draw);QVERIFY(QMetaObject::invokeMethod(draw,"clicked"));QVERIFY(canvas->isEnabled());
        QCOMPARE(controller.page()->shapes.size(),std::size_t(1));QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        const auto center=controller.page()->shapes.front().center,dot=controller.page()->strokes.front().samples.front().position;
        QVERIFY(center==dot);QCOMPARE(controller.page()->strokes.front().samples.size(),std::size_t(1));QVERIFY(!controller.page()->strokes.front().marker);QVERIFY(!strokeDisplayMesh(controller.page()->strokes.front()).empty());
        controller.undo();QVERIFY(controller.page()->shapes.empty());QVERIFY(controller.page()->strokes.empty());controller.redo();
        QCOMPARE(controller.page()->shapes.size(),std::size_t(1));QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        const auto path=directory.filePath("marked-center.scalar");controller.saveAs(QUrl::fromLocalFile(path));QTRY_VERIFY(!controller.busy());
        const auto saved=ProjectStore::load(path);QVERIFY2(saved,qPrintable(saved.error));QCOMPARE(saved.project.pages[0].strokes.size(),std::size_t(1));QVERIFY(saved.project.pages[0].strokes[0].samples[0].position==center);
        canvas->setTool("eraser");const auto point=canvas->mapToScene(canvas->screenPoint({center.x,center.y})).toPoint();
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,point);QVERIFY(controller.page()->strokes.empty());QCOMPARE(controller.page()->shapes.size(),std::size_t(1));controller.undo();QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        canvas->setTool("compass");QCoreApplication::processEvents();QVERIFY(options->isVisible());
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,toggle->mapToScene({toggle->width()/2,toggle->height()/2}).toPoint());QVERIFY(!controller.sessionCompassMarkCenter());
        QVERIFY(canvas->isEnabled());
        QVERIFY(options->isVisible());QVERIFY(!toggle->property("checked").toBool());
        QVERIFY(canvas->isEnabled());
        controller.addPage();canvas->setTool("compass");canvas->drawCompassCircle();QVERIFY(!controller.sessionCompassMarkCenter());QCOMPARE(controller.page()->shapes.size(),std::size_t(1));QVERIFY(controller.page()->strokes.empty());
        controller.selectPage(0);QVERIFY(!controller.sessionCompassMarkCenter());QTRY_VERIFY(!controller.busy());
        controller.newDefault();QVERIFY(controller.sessionCompassMarkCenter());
        QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
    }
    void rulerRotationControlSnapsToAbsoluteFifteenDegrees(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("ruler");
        QPointingDevice pen("Pen",1,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,3);
        const auto rulerPoint=[&](double x,double y){const auto g=canvas.rulerGeometry();const double a=g["angle"].toDouble()*std::numbers::pi/180,s=g["scale"].toDouble();return QPointF(g["x"].toDouble()+s*(x*std::cos(a)-y*std::sin(a)),g["y"].toDouble()+s*(x*std::sin(a)+y*std::cos(a)));};
        for(double degrees:{-1080.1,-360.,-33.6,-30.,0.,360.,725.}){
            canvas.setRulerAngle(degrees);
            QVERIFY(canvas.rulerAngle()>=-180&&canvas.rulerAngle()<=180);
            QVERIFY(std::abs(canvas.rulerAngle()-std::remainder(degrees,360.))<1e-8);
            const double display=canvas.rulerGeometry()["displayAngle"].toDouble();
            QVERIFY(display>=0&&display<360);
            const double expected=std::fmod(360.-std::remainder(degrees,360.),360.);
            QVERIFY(std::abs(display-expected)<1e-8);
        }
        for(bool rightHandle:{false,true})for(bool tablet:{false,true}){
            canvas.setRulerAngle(7); // Snap absolute angles, not offsets from the grab angle.
            const auto center=rulerPoint(canvas.rulerLength()/2,RulerGeometry::widthMm/2);
            const auto geometry=canvas.rulerGeometry();
            const double inset=geometry["rotationInset"].toDouble()/geometry["scale"].toDouble();
            const double radius=(canvas.rulerLength()/2-inset)*geometry["scale"].toDouble();
            const auto target=[&](double degrees){const auto a=degrees*std::numbers::pi/180;return center+QPointF(std::cos(a)*radius,std::sin(a)*radius)*(rightHandle?1.:-1.);};
            const auto send=[&](QEvent::Type type,QPointF local,Qt::KeyboardModifiers modifiers){
                const bool release=type==QEvent::MouseButtonRelease,move=type==QEvent::MouseMove;
                if(tablet){QTabletEvent event(release?QEvent::TabletRelease:move?QEvent::TabletMove:QEvent::TabletPress,&pen,local,local,release?0:.5,0,0,0,0,0,modifiers,move?Qt::NoButton:Qt::LeftButton,release?Qt::NoButton:Qt::LeftButton);QCoreApplication::sendEvent(&canvas,&event);}
                else {QMouseEvent event(type,local,local,move?Qt::NoButton:Qt::LeftButton,release?Qt::NoButton:Qt::LeftButton,modifiers);if(release)canvas.mouseReleaseEvent(&event);else if(move)canvas.mouseMoveEvent(&event);else canvas.mousePressEvent(&event);}
            };
            const auto angle=[&]{return std::remainder(canvas.rulerAngle(),360.);};
            send(QEvent::MouseButtonPress,rulerPoint(rightHandle?canvas.rulerLength()-inset:inset,RulerGeometry::widthMm/2),Qt::NoModifier);
            send(QEvent::MouseMove,target(23.2),Qt::NoModifier);QVERIFY(std::abs(angle()-23.2)<1e-8);
            QKeyEvent down(QEvent::KeyPress,Qt::Key_Control,Qt::ControlModifier);canvas.keyPressEvent(&down);QVERIFY(std::abs(angle()-30)<1e-8);
            send(QEvent::MouseMove,target(44),Qt::ControlModifier);QVERIFY(std::abs(angle()-45)<1e-8);
            QKeyEvent up(QEvent::KeyRelease,Qt::Key_Control,Qt::NoModifier);canvas.keyReleaseEvent(&up);QVERIFY(std::abs(angle()-44)<1e-8);
            send(QEvent::MouseMove,target(-22),Qt::ControlModifier);QVERIFY(std::abs(canvas.rulerAngle()+15)<1e-8);QVERIFY(std::abs(canvas.rulerGeometry()["displayAngle"].toDouble()-15)<1e-8);
            send(QEvent::MouseButtonRelease,target(-22),Qt::ControlModifier);QVERIFY(std::abs(canvas.rulerAngle()+15)<1e-8);
            QVERIFY(QLineF(center,rulerPoint(canvas.rulerLength()/2,RulerGeometry::widthMm/2)).length()<1e-8);
        }
        QVERIFY(controller.page()->strokes.empty());QVERIFY(controller.shutdown());
    }
    void geometryToolsSwitchOnClickAndEscapeSelects(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();
        canvas.setTool("compass");canvas.setTool("ruler");
        const auto send=[&](QEvent::Type type,QPointF local){QMouseEvent event(type,local,local,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseButtonRelease)canvas.mouseReleaseEvent(&event);else canvas.mouseMoveEvent(&event);};
        for(int i=0;i<2;++i){
            const auto compass=canvas.compassGeometry();
            const QPointF hinge(compass["hx"].toDouble(),compass["hy"].toDouble()),delta(25,-15);
            send(QEvent::MouseButtonPress,hinge);QCOMPARE(canvas.tool(),QString("compass"));QCOMPARE(canvas.selectedGuide(),QString("compass"));
            send(QEvent::MouseMove,hinge+delta);send(QEvent::MouseButtonRelease,hinge+delta);
            QVERIFY(std::abs(canvas.compassGeometry()["cx"].toDouble()-compass["cx"].toDouble()-delta.x())<1e-8);
            const auto ruler=canvas.rulerGeometry();
            const QPointF body(ruler["x"].toDouble()+20*ruler["scale"].toDouble(),ruler["y"].toDouble()+6*ruler["scale"].toDouble());
            send(QEvent::MouseButtonPress,body);QCOMPARE(canvas.tool(),QString("ruler"));QCOMPARE(canvas.selectedGuide(),QString("ruler"));
            send(QEvent::MouseMove,body+delta);send(QEvent::MouseButtonRelease,body+delta);
            QVERIFY(std::abs(canvas.rulerGeometry()["x"].toDouble()-ruler["x"].toDouble()-delta.x())<1e-8);
        }
        // Move the protractor away from the other guides, then switch in both
        // directions without reselecting their toolbar buttons.
        canvas.setProtractorVisible(true);
        auto protractor=canvas.protractorGeometry();
        QPointF center(protractor["x"].toDouble(),protractor["y"].toDouble());
        send(QEvent::MouseButtonPress,center);QCOMPARE(canvas.tool(),QString("protractor"));
        send(QEvent::MouseMove,center+QPointF(-220,-120));send(QEvent::MouseButtonRelease,center+QPointF(-220,-120));
        for(const auto& source:QStringList{"ruler","compass"}){
            canvas.setTool(source);protractor=canvas.protractorGeometry();
            center={protractor["x"].toDouble(),protractor["y"].toDouble()};const QPointF delta(23,17);
            send(QEvent::MouseButtonPress,center);QCOMPARE(canvas.tool(),QString("protractor"));QCOMPARE(canvas.selectedGuide(),QString("protractor"));
            send(QEvent::MouseMove,center+delta);send(QEvent::MouseButtonRelease,center+delta);
            QCOMPARE(canvas.protractorGeometry()["x"].toDouble(),center.x()+delta.x());QCOMPARE(canvas.protractorGeometry()["y"].toDouble(),center.y()+delta.y());
            const auto guide=source=="ruler"?canvas.rulerGeometry():canvas.compassGeometry();
            const QPointF grab=source=="ruler"?QPointF(guide["x"].toDouble()+20*guide["scale"].toDouble(),guide["y"].toDouble()+6*guide["scale"].toDouble()):QPointF(guide["hx"].toDouble(),guide["hy"].toDouble());
            send(QEvent::MouseButtonPress,grab);QCOMPARE(canvas.tool(),source);QCOMPARE(canvas.selectedGuide(),source);
            send(QEvent::MouseMove,grab+delta);send(QEvent::MouseButtonRelease,grab+delta);
            const auto moved=source=="ruler"?canvas.rulerGeometry():canvas.compassGeometry();const auto axis=source=="ruler"?"x":"cx";
            QVERIFY(std::abs(moved[axis].toDouble()-guide[axis].toDouble()-delta.x())<1e-8);
        }
        QKeyEvent escape(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
        canvas.keyPressEvent(&escape);QCOMPARE(canvas.tool(),QString("select"));
        QVERIFY(canvas.rulerVisible());QVERIFY(canvas.compassVisible());
        canvas.setTool("compass");const auto compass=canvas.compassGeometry();
        const QPointF pencil(compass["px"].toDouble(),compass["py"].toDouble());
        send(QEvent::MouseButtonPress,pencil);QVERIFY(canvas.drawing());
        canvas.keyPressEvent(&escape);QCOMPARE(canvas.tool(),QString("select"));QVERIFY(!canvas.drawing());
        send(QEvent::MouseButtonRelease,pencil);QVERIFY(controller.page()->strokes.empty());QVERIFY(controller.page()->shapes.empty());
        QVERIFY(canvas.rulerVisible());QVERIFY(canvas.compassVisible());QVERIFY(controller.shutdown());
    }
    void compassExclusiveToolTopGripAndRadiusSnap(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("compass");
        const auto send=[&](QEvent::Type type,QPointF local,Qt::KeyboardModifiers modifiers=Qt::NoModifier){QMouseEvent event(type,local,local,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,modifiers);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseButtonRelease)canvas.mouseReleaseEvent(&event);else canvas.mouseMoveEvent(&event);};
        send(QEvent::MouseButtonPress,{20,20});send(QEvent::MouseMove,{50,50});send(QEvent::MouseButtonRelease,{50,50});
        QVERIFY(!canvas.drawing());QVERIFY(controller.page()->strokes.empty());
        const auto heading=[&](){const auto g=canvas.compassGeometry();return std::atan2(g["py"].toDouble()-g["cy"].toDouble(),g["px"].toDouble()-g["cx"].toDouble())*180/std::numbers::pi;};
        for(double zoom:{1.,2.}){
            canvas.setZoom(zoom);canvas.setCompassRadius(34.4);
            auto g=canvas.compassGeometry();
            const QPointF center(g["cx"].toDouble(),g["cy"].toDouble()),tip(g["px"].toDouble(),g["py"].toDouble()),opening(g["ox"].toDouble(),g["oy"].toDouble());
            const double radius=g["radius"].toDouble(),angle=23.4*std::numbers::pi/180;
            const auto target=opening+center+QPointF(radius*std::cos(angle),radius*std::sin(angle))-tip;
            send(QEvent::MouseButtonPress,opening);send(QEvent::MouseMove,target,Qt::ControlModifier);
            QVERIFY(std::abs(heading()-23.4)<1e-8);
            QCOMPARE(canvas.compassRadius(),34.);
            const auto nextTarget=opening+center+QPointF(radius*34.6/34.4*std::cos(angle),radius*34.6/34.4*std::sin(angle))-tip;
            send(QEvent::MouseMove,nextTarget,Qt::ControlModifier);
            QCOMPARE(canvas.compassRadius(),35.);
            QKeyEvent up(QEvent::KeyRelease,Qt::Key_Control,Qt::NoModifier);canvas.keyReleaseEvent(&up);
            QVERIFY(std::abs(heading()-23.4)<1e-8);
            QVERIFY(std::abs(canvas.compassRadius()-34.6)<1e-8);
            QKeyEvent down(QEvent::KeyPress,Qt::Key_Control,Qt::ControlModifier);canvas.keyPressEvent(&down);
            QCOMPARE(canvas.compassRadius(),35.);
            send(QEvent::MouseButtonRelease,nextTarget,Qt::ControlModifier);
            QCOMPARE(canvas.compassRadius(),35.);
            g=canvas.compassGeometry();
            const double a=heading()*std::numbers::pi/180;
            const QPointF grip(g["hx"].toDouble()+21*zoom*std::sin(a),g["hy"].toDouble()-21*zoom*std::cos(a));
            send(QEvent::MouseButtonPress,grip);send(QEvent::MouseMove,grip+QPointF(30,15));send(QEvent::MouseButtonRelease,grip+QPointF(30,15));
            QVERIFY(std::abs(canvas.compassGeometry()["cx"].toDouble()-g["cx"].toDouble()-30)<1e-8);
            QVERIFY(std::abs(canvas.compassGeometry()["cy"].toDouble()-g["cy"].toDouble()-15)<1e-8);
            g=canvas.compassGeometry();
            const QPointF pivot(g["cx"].toDouble(),g["cy"].toDouble()),pencil(g["px"].toDouble(),g["py"].toDouble());
            const double endAngle=45.7*std::numbers::pi/180;
            const QPointF end=pivot+QPointF(g["radius"].toDouble()*std::cos(endAngle),g["radius"].toDouble()*std::sin(endAngle));
            send(QEvent::MouseButtonPress,pencil);send(QEvent::MouseMove,end,Qt::ControlModifier);
            QVERIFY(std::abs(heading()-45.7)<1e-8);
            QCOMPARE(canvas.compassRadius(),35.);
            canvas.keyReleaseEvent(&up);QVERIFY(std::abs(heading()-45.7)<1e-8);
            QKeyEvent cancel(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);canvas.keyPressEvent(&cancel);
        }
        QVERIFY(controller.page()->strokes.empty());QVERIFY(controller.shutdown());
    }
    void compassOffsetDrawHandlePreservesTipAndRadius(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("compass");
        for(double zoom:{1.,2.}){
            canvas.setZoom(zoom);
            const auto g=canvas.compassGeometry();
            const QPointF tip(g["px"].toDouble(),g["py"].toDouble()),center(g["cx"].toDouble(),g["cy"].toDouble()),handle(g["dx"].toDouble(),g["dy"].toDouble());
            QVERIFY(std::abs(QLineF(tip,handle).length()-34)<1e-8);
            const auto send=[&](QEvent::Type type,QPointF local){QMouseEvent event(type,local,local,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else canvas.mouseMoveEvent(&event);};
            send(QEvent::MouseButtonPress,handle);QVERIFY(canvas.drawing());
            send(QEvent::MouseMove,handle);
            QVERIFY(std::abs(canvas.compassGeometry()["px"].toDouble()-tip.x())<1e-8);
            QVERIFY(std::abs(canvas.compassGeometry()["py"].toDouble()-tip.y())<1e-8);
            const auto offset=handle-center;send(QEvent::MouseMove,center+QPointF(-offset.y(),offset.x()));
            const auto rotated=canvas.compassGeometry();const auto radius=tip-center;
            QVERIFY(std::abs(rotated["px"].toDouble()-(center.x()-radius.y()))<1e-8);
            QVERIFY(std::abs(rotated["py"].toDouble()-(center.y()+radius.x()))<1e-8);
            QCOMPARE(rotated["mm"],g["mm"]);
            QKeyEvent cancel(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);canvas.keyPressEvent(&cancel);
        }
        QVERIFY(controller.shutdown());
    }
    void compassInterruptedGesturesKeepLastTip(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();
        for(int finish=0;finish<3;++finish){
            canvas.setTool("compass");
            const auto g=canvas.compassGeometry();
            const QPointF center(g["cx"].toDouble(),g["cy"].toDouble()),handle(g["dx"].toDouble(),g["dy"].toDouble());
            const auto offset=handle-center;
            const auto send=[&](QEvent::Type type,QPointF point){QMouseEvent event(type,point,point,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else canvas.mouseMoveEvent(&event);};
            send(QEvent::MouseButtonPress,handle);
            send(QEvent::MouseMove,center+QPointF(offset.x()*.866025403784-offset.y()*.5,offset.x()*.5+offset.y()*.866025403784));
            const auto before=canvas.compassGeometry();
            if(finish==0)canvas.mouseUngrabEvent();
            else if(finish==1)canvas.setTool("pen");
            else {
                send(QEvent::MouseMove,center);
                send(QEvent::MouseMove,center-offset);
                QCOMPARE(canvas.compassGeometry()["px"],before["px"]);
                QCOMPARE(canvas.compassGeometry()["py"],before["py"]);
                canvas.mouseUngrabEvent();
            }
            QVERIFY(!canvas.drawing());
            QCOMPARE(canvas.compassGeometry()["px"],before["px"]);
            QCOMPARE(canvas.compassGeometry()["py"],before["py"]);
            const auto& arc=controller.page()->strokes[controller.page()->strokes.size()-2];
            const auto& last=arc.samples.back().position;
            const auto lastScreen=canvas.screenPoint(QPointF(last.x,last.y));
            QVERIFY(QLineF(lastScreen,QPointF(before["px"].toDouble(),before["py"].toDouble())).length()<1e-6);
        }
        QVERIFY(controller.shutdown());
    }
    void compassTabletReleaseIgnoresStalePosition(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("compass");
        QPointingDevice pen("Test stylus",123,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,3);
        const auto send=[&](QEvent::Type type,QPointF position){QTabletEvent event(type,&pen,position,position,type==QEvent::TabletRelease?0.:.6,0,0,0,0,0,Qt::NoModifier,type==QEvent::TabletMove?Qt::NoButton:Qt::LeftButton,type==QEvent::TabletRelease?Qt::NoButton:Qt::LeftButton);QCoreApplication::sendEvent(&canvas,&event);};
        const auto g=canvas.compassGeometry();
        const QPointF center(g["cx"].toDouble(),g["cy"].toDouble()),tip(g["px"].toDouble(),g["py"].toDouble());
        send(QEvent::TabletPress,tip);
        const auto offset=tip-center;
        send(QEvent::TabletMove,center+QPointF(offset.x()*.866025403784-offset.y()*.5,offset.x()*.5+offset.y()*.866025403784));
        const auto before=canvas.compassGeometry();
        send(QEvent::TabletRelease,center+QPointF(0,g["radius"].toDouble()));
        QVERIFY(!canvas.drawing());
        QCOMPARE(canvas.compassGeometry()["px"],before["px"]);
        QCOMPARE(canvas.compassGeometry()["py"],before["py"]);
        QCOMPARE(controller.page()->strokes.size(),std::size_t(2));
        const auto last=controller.page()->strokes.front().samples.back().position;
        QVERIFY(QLineF(canvas.screenPoint({last.x,last.y}),QPointF(before["px"].toDouble(),before["py"].toDouble())).length()<1e-6);
        QVERIFY(controller.shutdown());
    }
    void compassOpeningLock(){
        QTemporaryDir dir;AppController controller(nullptr,dir.path());controller.newDefault();
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("compass");
        canvas.setCompassRadius(25);canvas.setCompassLocked(true);
        canvas.setCompassRadius(40);QCOMPARE(canvas.compassRadius(),25.);
        const auto before=canvas.compassGeometry();
        const QPointF opening(before["ox"].toDouble(),before["oy"].toDouble());
        const auto send=[&](QEvent::Type type,QPointF pos){QMouseEvent event(type,pos,pos,Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);QCoreApplication::sendEvent(&canvas,&event);};
        send(QEvent::MouseButtonPress,opening);send(QEvent::MouseMove,opening+QPointF(20,10));send(QEvent::MouseButtonRelease,opening+QPointF(20,10));
        QCOMPARE(canvas.compassRadius(),25.);
        QCOMPARE(canvas.compassGeometry()["cx"],before["cx"]);
        QCOMPARE(canvas.compassGeometry()["cy"],before["cy"]);
        QVERIFY(std::abs(canvas.compassGeometry()["py"].toDouble()-before["py"].toDouble())>1);
        QVERIFY(controller.page()->strokes.empty());
        canvas.setCompassLocked(false);canvas.setCompassRadius(40);QCOMPARE(canvas.compassRadius(),40.);
        QVERIFY(controller.shutdown());
    }
    void rulerSnapAndCompassGestures(){
        QTemporaryDir dir;AppController controller(nullptr,dir.path());controller.setTheme("Dark");controller.newDefault();controller.setRecognitionEnabled(false);
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);QTRY_VERIFY(!controller.busy());
        canvas->setTool("ruler");QVERIFY(canvas->rulerVisible());auto ruler=canvas->rulerGeometry();
        const auto rulerPoint=[&](double x,double y){const auto m=canvas->rulerGeometry();const double a=m["angle"].toDouble()*std::numbers::pi/180,s=m["scale"].toDouble();return canvas->mapToScene({m["x"].toDouble()+s*(x*std::cos(a)-y*std::sin(a)),m["y"].toDouble()+s*(x*std::sin(a)+y*std::cos(a))}).toPoint();};
        auto center=rulerPoint(canvas->rulerLength()/3,6);QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,center);QTest::mouseMove(window,center+QPoint(25,-15));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,center+QPoint(25,-15));QVERIFY(std::abs(canvas->rulerGeometry()["x"].toDouble()-ruler["x"].toDouble()-25)<1);
        const auto beforeCancel=canvas->rulerGeometry();center=rulerPoint(canvas->rulerLength()/3,6);QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,center);QTest::mouseMove(window,center+QPoint(20,0));QTest::keyClick(window,Qt::Key_Escape);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,center+QPoint(20,0));QCOMPARE(canvas->rulerGeometry()["x"],beforeCancel["x"]);
        const auto resizeStart=rulerPoint(canvas->rulerLength(),6),resizeEnd=rulerPoint(150,6);QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,resizeStart);QTest::mouseMove(window,resizeEnd);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,resizeEnd);QVERIFY(std::abs(canvas->rulerLength()-150)<1);
        const auto rotateStart=rulerPoint(canvas->rulerGeometry()["rotationInset"].toDouble()/canvas->rulerGeometry()["scale"].toDouble(),6),rotateEnd=rulerPoint(canvas->rulerLength()/2,6-canvas->rulerLength()/2);QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,rotateStart);QTest::mouseMove(window,rotateEnd);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,rotateEnd);QVERIFY(std::abs(std::cos(canvas->rulerAngle()*std::numbers::pi/180))<.03);
        canvas->setRulerAngle(25);canvas->setTool("pen");
        QPointingDevice pen("Geometry test pen",456,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,1);
        const auto send=[&](QEvent::Type type,QPoint pos,double pressure){QTabletEvent event(type,&pen,pos,window->mapToGlobal(pos),pressure,0,0,0,0,0,Qt::NoModifier,type==QEvent::TabletMove?Qt::NoButton:Qt::LeftButton,type==QEvent::TabletRelease?Qt::NoButton:Qt::LeftButton);QCoreApplication::sendEvent(window,&event);};
        send(QEvent::TabletPress,rulerPoint(20,-1),.2);for(int i=1;i<=20;++i)send(QEvent::TabletMove,rulerPoint(20+i*3,-1+(i%3)*.2),.2+i*.035);send(QEvent::TabletRelease,rulerPoint(80,-1),0);
        QCOMPARE(controller.page()->strokes.size(),std::size_t(1));const auto stroke=controller.page()->strokes.front();const auto a=stroke.samples.front().position,b=stroke.samples.back().position;
        for(const auto& sample:stroke.samples)QVERIFY(length(sample.position-projectPointOntoLine(sample.position,a,b))<1e-8);QVERIFY(stroke.samples.back().pressure>stroke.samples.front().pressure+.4);
        controller.undo();QVERIFY(controller.page()->strokes.empty());controller.redo();QCOMPARE(controller.page()->strokes[0].samples.size(),stroke.samples.size());
        canvas->zoomBy(1.5);canvas->setRulerSnap(false);auto start=rulerPoint(25,-2),end=rulerPoint(65,-3);QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start);QTest::mouseMove(window,end);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,end);QCOMPARE(controller.page()->strokes.size(),std::size_t(2));
        canvas->setRulerVisible(false);canvas->setTool("compass");canvas->setCompassRadius(25);auto compass=canvas->compassGeometry();
        const auto compassCenter=canvas->mapToScene({compass["cx"].toDouble(),compass["cy"].toDouble()}).toPoint();QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,compassCenter);QTest::mouseMove(window,compassCenter+QPoint(15,8));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,compassCenter+QPoint(15,8));QVERIFY(std::abs(canvas->compassGeometry()["cx"].toDouble()-compass["cx"].toDouble()-15)<1);
        compass=canvas->compassGeometry();const auto opening=canvas->mapToScene({compass["ox"].toDouble(),compass["oy"].toDouble()}).toPoint();const auto openingEnd=opening+QPoint(qRound(compass["radius"].toDouble()*.4),0);QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,opening);QTest::mouseMove(window,opening);QVERIFY(std::abs(canvas->compassRadius()-25)<.1);QTest::mouseMove(window,openingEnd);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,openingEnd);QVERIFY(std::abs(canvas->compassRadius()-35)<1);QCOMPARE(canvas->compassGeometry()["cx"],compass["cx"]);canvas->setCompassRadius(25);
        compass=canvas->compassGeometry();const auto grip=canvas->mapToScene({compass["ox"].toDouble(),compass["oy"].toDouble()}).toPoint()+QPoint(3,-2);QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,grip);QTest::mouseMove(window,grip+QPoint(14,21));const auto opened=canvas->compassGeometry();QVERIFY(std::abs(opened["px"].toDouble()-compass["px"].toDouble()-14)<1);QVERIFY(std::abs(opened["py"].toDouble()-compass["py"].toDouble()-21)<1);QCOMPARE(opened["cx"],compass["cx"]);QTest::keyClick(window,Qt::Key_Escape);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,grip+QPoint(14,21));QCOMPARE(canvas->compassGeometry()["px"],compass["px"]);
        const auto hinge=canvas->mapToScene({compass["hx"].toDouble(),compass["hy"].toDouble()-24*compass["visualScale"].toDouble()}).toPoint();QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,hinge);QTest::mouseMove(window,hinge+QPoint(-12,8));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,hinge+QPoint(-12,8));QVERIFY(std::abs(canvas->compassGeometry()["cx"].toDouble()-compass["cx"].toDouble()+12)<1);QCOMPARE(canvas->compassRadius(),25.);
        compass=canvas->compassGeometry();auto* touch=QTest::createTouchDevice(QInputDevice::DeviceType::TouchScreen);const auto touchStart=canvas->mapToScene({compass["cx"].toDouble(),compass["cy"].toDouble()}).toPoint();QTest::touchEvent(window,touch).press(0,touchStart,window);QTest::touchEvent(window,touch).move(0,touchStart+QPoint(12,6),window);QTest::touchEvent(window,touch).release(0,touchStart+QPoint(12,6),window);QVERIFY(std::abs(canvas->compassGeometry()["cx"].toDouble()-compass["cx"].toDouble()-12)<1);QCOMPARE(controller.page()->strokes.size(),std::size_t(2));
        auto* lockButton=window->findChild<QQuickItem*>("compassLockButton");QVERIFY(lockButton);
        const auto lockPosition=[&](){return lockButton->mapToScene({lockButton->width()/2,lockButton->height()/2}).toPoint();};
        const auto clickLock=[&](){QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,lockPosition());};
        const auto tapLock=[&](){
            const auto point=lockPosition();
            send(QEvent::TabletPress,point,.6);
            send(QEvent::TabletRelease,point,0);
        };
        const auto beforeLock=canvas->compassGeometry();
        tapLock();QVERIFY(canvas->compassLocked());
        tapLock();QVERIFY(!canvas->compassLocked());
        QCOMPARE(canvas->compassGeometry(),beforeLock);
        QCOMPARE(controller.page()->strokes.size(),std::size_t(2));
        clickLock();QVERIFY(canvas->compassLocked());
        const auto compassPoint=[&](double angle){const auto m=canvas->compassGeometry();return canvas->mapToScene({m["cx"].toDouble()+m["radius"].toDouble()*std::cos(angle),m["cy"].toDouble()+m["radius"].toDouble()*std::sin(angle)}).toPoint();};
        send(QEvent::TabletPress,compassPoint(0),.6);for(int i=1;i<=180;++i)send(QEvent::TabletMove,compassPoint(i*2*std::numbers::pi/180),.6);send(QEvent::TabletRelease,compassPoint(2*std::numbers::pi),0);
        QCOMPARE(controller.page()->shapes.size(),std::size_t(1));QCOMPARE(controller.page()->shapes[0].kind,ShapeKind::Circle);QCOMPARE(controller.page()->shapes[0].radiusX,25.);QCOMPARE(controller.page()->shapes[0].radiusY,25.);QVERIFY(!canvas->drawing());
        clickLock();QVERIFY(!canvas->compassLocked());
        QCOMPARE(controller.page()->strokes.size(),std::size_t(3));QCOMPARE(controller.page()->strokes.back().samples.size(),std::size_t(1));QVERIFY(controller.page()->strokes.back().samples.front().position==controller.page()->shapes.front().center);
        controller.undo();QVERIFY(controller.page()->shapes.empty());QCOMPARE(controller.page()->strokes.size(),std::size_t(2));controller.redo();
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,compassPoint(0));for(int i=1;i<=45;++i)QTest::mouseMove(window,compassPoint(i*std::numbers::pi/90));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,compassPoint(std::numbers::pi/2));QCOMPARE(controller.page()->strokes.size(),std::size_t(5));
        const auto arc=controller.page()->strokes[controller.page()->strokes.size()-2];QVERIFY(arc.samples.size()>30);for(const auto& sample:arc.samples)QVERIFY(std::abs(length(sample.position-controller.page()->shapes[0].center)-25)<1e-8);
        const auto m=canvas->compassGeometry();QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,canvas->mapToScene({m["px"].toDouble(),m["py"].toDouble()}).toPoint());QTest::mouseMove(window,compassPoint(2));QTest::keyClick(window,Qt::Key_Escape);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,compassPoint(2));QCOMPARE(controller.page()->strokes.size(),std::size_t(5));QVERIFY(!canvas->drawing());
        QDir().mkpath("screenshots");QVERIFY(window->grabWindow().save("screenshots/milestone5-compass-dark.png"));canvas->setTool("ruler");canvas->centerGeometryTools();QVERIFY(window->grabWindow().save("screenshots/milestone5-guides-dark.png"));
        canvas->zoomBy(2);canvas->setTool("compass");const auto blueGeometry=canvas->compassGeometry();
        const auto bluePoint=canvas->mapToScene({blueGeometry["hx"].toDouble()*.13+blueGeometry["px"].toDouble()*.87,blueGeometry["hy"].toDouble()*.13+blueGeometry["py"].toDouble()*.87}).toPoint();
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,bluePoint);QCOMPARE(canvas->compassGeometry()["cx"],blueGeometry["cx"]);QCOMPARE(canvas->compassGeometry()["cy"],blueGeometry["cy"]);QCOMPARE(canvas->compassRadius(),25.);
        canvas->setTool("compass");QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,bluePoint);QTest::mouseMove(window,bluePoint+QPoint(15,6));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,bluePoint+QPoint(15,6));QCOMPARE(canvas->selectedGuide(),QString("compass"));QCOMPARE(canvas->tool(),QString("compass"));QCOMPARE(canvas->compassGeometry()["cx"],blueGeometry["cx"]);QVERIFY(canvas->compassRadius()!=25.);
        QTest::keyClick(window,Qt::Key_Delete);QVERIFY(!canvas->compassVisible());QCOMPARE(canvas->tool(),QString("select"));QVERIFY(canvas->rulerVisible());QCOMPARE(controller.page()->shapes.size(),std::size_t(1));
        canvas->setTool("ruler");const auto rulerCenter=rulerPoint(canvas->rulerLength()/2,6);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,rulerCenter);QCOMPARE(canvas->selectedGuide(),QString("ruler"));QTest::keyClick(window,Qt::Key_Delete);QVERIFY(!canvas->rulerVisible());QCOMPARE(canvas->tool(),QString("select"));QVERIFY(canvas->selectedGuide().isEmpty());QCOMPARE(controller.page()->strokes.size(),std::size_t(5));
        const auto path=dir.filePath("geometry.board");controller.saveAs(QUrl::fromLocalFile(path));QTRY_VERIFY(!controller.busy());controller.openPath(path);QTRY_VERIFY(!controller.loading());QCOMPARE(controller.page()->strokes.size(),std::size_t(5));QCOMPARE(controller.page()->shapes.size(),std::size_t(1));QVERIFY(!canvas->rulerVisible());QVERIFY(!canvas->compassVisible());
        window->resize(520,640);QTest::qWait(100);QVERIFY(window->grabWindow().save("screenshots/milestone5-small.png"));QCOMPARE(warnings.size(),0);QVERIFY(controller.shutdown());
    }
    void constructionsAndGeometryOptions(){
        QTemporaryDir dir;AppController controller(nullptr,dir.path());controller.newDefault();QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);QTRY_VERIFY(!controller.busy());
        const auto worldPoint=[&](Point p){const auto c=canvas->viewportCenter();const double scale=canvas->zoom()*96/25.4;return canvas->mapToScene({canvas->width()/2+(p.x-c.x())*scale,canvas->height()/2+(p.y-c.y())*scale}).toPoint();};
        ShapeObject line;line.id=newId();line.kind=ShapeKind::Line;line.vertices={{70,100},{140,100}};controller.addShape(line);canvas->setTool("select");QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,worldPoint({100,100}));QCOMPARE(canvas->selectedCount(),1);QVERIFY(canvas->constructFromSelection("bisector"));QCOMPARE(controller.page()->shapes.size(),std::size_t(2));controller.undo();QCOMPARE(controller.page()->shapes.size(),std::size_t(1));controller.redo();
        ShapeObject triangle;triangle.id=newId();triangle.kind=ShapeKind::Triangle;triangle.vertices={{70,150},{140,150},{105,210}};controller.addShape(triangle);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,worldPoint({105,165}));QVERIFY(canvas->constructFromSelection("circumcircle"));QCOMPARE(controller.page()->shapes.size(),std::size_t(4));const auto circle=controller.page()->shapes.back();for(auto vertex:triangle.vertices)QVERIFY(std::abs(length(vertex-circle.center)-circle.radiusX)<1e-8);
        canvas->setTool("ruler");auto* options=findVisualItem(window->contentItem(),"toolOptionsBar");QVERIFY(options);QVERIFY(options->isVisible());QDir().mkpath("screenshots");QVERIFY(window->grabWindow().save("screenshots/milestone5-ruler-options-light.png"));QVERIFY(canvas->isEnabled());
        canvas->setRulerVisible(false);canvas->setTool("compass");QCoreApplication::processEvents();QVERIFY(options->isVisible());QVERIFY(window->grabWindow().save("screenshots/milestone5-compass-options-light.png"));QVERIFY(canvas->isEnabled());
        canvas->drawCompassCircle();QCOMPARE(controller.page()->shapes.size(),std::size_t(5));
        window->resize(520,640);canvas->setTool("ruler");QVERIFY(options->isVisible());
        QVERIFY(options->property("height").toDouble()<window->height());QVERIFY(options->property("y").toDouble()>=0);QVERIFY(options->property("y").toDouble()+options->property("height").toDouble()<=window->height());
        QVERIFY(window->grabWindow().save("screenshots/milestone5-ruler-options-small.png"));QVERIFY(canvas->isEnabled());QCOMPARE(warnings.size(),0);QVERIFY(controller.shutdown());
    }
    void tabletPageNavigation_data(){
        QTest::addColumn<bool>("zeroPressurePress");
        QTest::addColumn<bool>("compact");
        for(bool zero:{false,true})for(bool compact:{false,true})
            QTest::newRow(qPrintable(QString("pressure-%1-compact-%2").arg(zero).arg(compact)))<<zero<<compact;
    }
    void tabletPageNavigation(){
        QFETCH(bool,zeroPressurePress);QFETCH(bool,compact);
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);
        engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(window);
        if(compact)window->resize(520,640);
        QVERIFY(QTest::qWaitForWindowExposed(window));QTRY_VERIFY(!controller.busy());
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);QTRY_VERIFY(canvas->isEnabled());
        QPointingDevice pen("UI test stylus",981,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,
            QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,1);
        auto send=[&](QEvent::Type type,QPointF position,double pressure){
            QTabletEvent event(type,&pen,position,window->mapToGlobal(position.toPoint()),pressure,0,0,0,0,0,Qt::NoModifier,
                type==QEvent::TabletMove?Qt::NoButton:Qt::LeftButton,type==QEvent::TabletRelease?Qt::NoButton:Qt::LeftButton);
            event.setAccepted(false);
            QCoreApplication::sendEvent(window,&event);
            // Platform delivery synthesizes mouse input for unhandled tablet
            // events. sendEvent bypasses that QGuiApplication platform step.
            if(!event.isAccepted()){
                const auto mouseType=type==QEvent::TabletPress?QEvent::MouseButtonPress:type==QEvent::TabletRelease?QEvent::MouseButtonRelease:QEvent::MouseMove;
                QMouseEvent mouse(mouseType,position,position,window->mapToGlobal(position.toPoint()),
                    event.button(),event.buttons(),event.modifiers(),Qt::MouseEventSynthesizedByQt);
                QCoreApplication::sendEvent(window,&mouse);
            }
        };
        auto click=[&](const QString& name){
            auto* button=findVisualItem(window->contentItem(),name);if(!button||!button->isVisible())return false;
            const auto position=button->mapToScene({button->width()/2,button->height()/2});
            send(QEvent::TabletPress,position,zeroPressurePress?0.:.6);
            send(QEvent::TabletMove,position+QPointF(1,0),.6);
            send(QEvent::TabletRelease,position+QPointF(1,0),0);
            return true;
        };
        QVERIFY(click("newPageButton"));QCOMPARE(controller.pageCount(),2);QCOMPARE(controller.currentPage(),1);
        QTRY_VERIFY(!controller.busy());QVERIFY(click("previousPageButton"));QCOMPARE(controller.currentPage(),0);
        QVERIFY(click("nextPageButton"));QCOMPARE(controller.currentPage(),1);
        QVERIFY(controller.page()->strokes.empty());QVERIFY(!canvas->drawing());
        QVERIFY(click("pageCounterButton"));auto* panel=window->findChild<QObject*>("pagesPanel");QVERIFY(panel);
        QTRY_VERIFY(panel->property("opened").toBool());QVERIFY(QMetaObject::invokeMethod(panel,"close"));
        QTRY_VERIFY(!panel->property("visible").toBool());QTRY_VERIFY(canvas->isEnabled());
        // Disabled controls and a drag starting on the navigator must never ink the board.
        QVERIFY(click("nextPageButton"));QCOMPARE(controller.currentPage(),1);
        auto* navigator=findVisualItem(window->contentItem(),"pageNavigator");QVERIFY(navigator);
        const auto start=navigator->mapToScene({2,2});const auto center=canvas->mapToScene({canvas->width()/2,canvas->height()/2});
        send(QEvent::TabletPress,start,.6);send(QEvent::TabletMove,center,.6);send(QEvent::TabletRelease,center,0);
        QVERIFY(controller.page()->strokes.empty());QVERIFY(!canvas->drawing());
        // A subsequent stroke still works, including a release over the navigator.
        send(QEvent::TabletPress,center,.6);send(QEvent::TabletMove,center+QPointF(20,0),.6);send(QEvent::TabletRelease,start,0);
        QCOMPARE(controller.page()->strokes.size(),std::size_t(1));QVERIFY(!canvas->drawing());
        QCOMPARE(warnings.size(),0);QVERIFY(controller.shutdown());
    }
    void numericFieldsSupportMouseAndPenScrubbing(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());QQmlEngine engine;engine.rootContext()->setContextProperty("App",&controller);QSignalSpy warnings(&engine,&QQmlEngine::warnings);
        QQmlComponent component(&engine);component.setData(R"(
            import QtQuick
            import "qrc:/qml/components" as C
            C.Field {
                width: 160; height: 44; text: sourceValue.toFixed(2)
                property real sourceValue: .4
                property real committed: .4
                validator: DoubleValidator { bottom: .1; top: 2; locale: "C" }
                onEditingFinished: if(acceptableInput)committed=Number(text)
            }
        )",QUrl());
        std::unique_ptr<QObject> object(component.create());QVERIFY2(object,qPrintable(component.errorString()));auto* field=qobject_cast<QQuickItem*>(object.get());QVERIFY(field);
        QQuickWindow window;window.resize(600,200);field->setParentItem(window.contentItem());field->setPosition({40,40});window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTest::mouseMove(&window,field->mapToScene({80,22}).toPoint());QTRY_COMPARE(window.cursor().shape(),Qt::SizeHorCursor);
        QTest::mouseMove(&window,{300,140});QTRY_VERIFY(window.cursor().shape()!=Qt::SizeHorCursor);
        const auto drag=[&](int distance){const auto start=field->mapToScene({80,22}).toPoint();QTest::mousePress(&window,Qt::LeftButton,Qt::NoModifier,start);QTest::mouseMove(&window,start+QPoint(distance/2,0));QTest::mouseMove(&window,start+QPoint(distance,0));QTest::mouseRelease(&window,Qt::LeftButton,Qt::NoModifier,start+QPoint(distance,0));};
        drag(80);QVERIFY(field->property("committed").toDouble()>.4);const auto raised=field->property("committed").toDouble();drag(-40);QVERIFY(field->property("committed").toDouble()<raised);
        drag(-500);QCOMPARE(field->property("committed").toDouble(),.1);drag(1200);QCOMPARE(field->property("committed").toDouble(),2.);
        QTest::mouseClick(&window,Qt::LeftButton,Qt::NoModifier,field->mapToScene({80,22}).toPoint());QVERIFY(field->hasActiveFocus());QTest::keyClick(&window,Qt::Key_A,Qt::ControlModifier);for(const auto key:{Qt::Key_0,Qt::Key_Period,Qt::Key_7,Qt::Key_5})QTest::keyClick(&window,key);QTest::keyClick(&window,Qt::Key_Return);QCOMPARE(field->property("committed").toDouble(),.75);
        QPointingDevice pen("Numeric test pen",453,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,1);
        const auto start=field->mapToScene({80,22});
        const auto tablet=[&](QEvent::Type type,int dx){const auto point=start+QPointF(dx,0);QTabletEvent event(type,&pen,point,window.mapToGlobal(point.toPoint()),type==QEvent::TabletRelease?0.:.5,0,0,0,0,0,Qt::NoModifier,type==QEvent::TabletMove?Qt::NoButton:Qt::LeftButton,type==QEvent::TabletRelease?Qt::NoButton:Qt::LeftButton);QCoreApplication::sendEvent(&window,&event);};
        const auto hoverPen=[&]{
            QTabletEvent event(QEvent::TabletMove,&pen,start,window.mapToGlobal(start.toPoint()),0.,0,0,0,0,0,Qt::NoModifier,Qt::NoButton,Qt::NoButton);
            QCoreApplication::sendEvent(&window,&event);
        };
        QTest::mouseMove(&window,{300,140});window.setCursor(QCursor(Qt::ArrowCursor));hoverPen();QTRY_COMPARE(window.cursor().shape(),Qt::SizeHorCursor);
        window.setCursor(QCursor(Qt::ArrowCursor));hoverPen();QTRY_COMPARE(window.cursor().shape(),Qt::SizeHorCursor);
        tablet(QEvent::TabletPress,0);tablet(QEvent::TabletMove,40);tablet(QEvent::TabletMove,80);tablet(QEvent::TabletRelease,80);QVERIFY(field->property("committed").toDouble()>.75);
        field->setProperty("sourceValue",1.25);QTRY_COMPARE(field->property("text").toString(),QString("1.25"));
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void quickPageNavigation(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.setTheme("Dark");controller.newDefault();controller.addPage();controller.selectPage(0);
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));QTRY_VERIFY(!controller.busy());
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);
        auto* next=findVisualItem(window->contentItem(),"nextPageButton");QVERIFY(next);QVERIFY(next->mapToScene(QPointF(0,0)).y()>window->height()-100);QVERIFY(next->mapToScene(QPointF(next->width(),0)).x()>window->width()-100);
        QDir().mkpath("screenshots");QVERIFY(window->grabWindow().save("screenshots/quick-pages-dark-bottom.png"));
        auto click=[&](const QString& name){auto* button=findVisualItem(window->contentItem(),name);if(!button)return false;QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,button->mapToScene(QPointF(button->width()/2,button->height()/2)).toPoint());return true;};
        QVERIFY(click("nextPageButton"));QCOMPARE(controller.currentPage(),1);QVERIFY(controller.page()->strokes.empty());QVERIFY(click("previousPageButton"));QCOMPARE(controller.currentPage(),0);
        QVERIFY(!findVisualItem(window->contentItem(),"previousPageButton")->isEnabled());QVERIFY(click("pageCounterButton"));auto* panel=window->findChild<QObject*>("pagesPanel");QVERIFY(panel);QTRY_VERIFY(panel->property("opened").toBool());QVERIFY(QMetaObject::invokeMethod(panel,"close"));QTRY_VERIFY(!panel->property("visible").toBool());
        auto* newPage=findVisualItem(window->contentItem(),"newPageButton");QVERIFY(newPage);
        auto* pagesButton=findVisualItem(window->contentItem(),"pageCounterButton");QVERIFY(pagesButton);
        auto* navigator=findVisualItem(window->contentItem(),"pageNavigator");QVERIFY(navigator);QCOMPARE(pagesButton->parentItem(),next->parentItem());
        QVERIFY(next->x()+next->width()<=newPage->x());QVERIFY(pagesButton->x()>findVisualItem(window->contentItem(),"previousPageButton")->x());QVERIFY(!findVisualItem(window->contentItem(),"openPagesButton"));
        QVERIFY(click("pageCounterButton"));QTRY_VERIFY(panel->property("opened").toBool());
        QVERIFY(panel->property("y").toDouble()+panel->property("height").toDouble()<navigator->y());
        QVERIFY(panel->property("y").toDouble()>60);QVERIFY(window->grabWindow().save("screenshots/pages-panel-bottom.png"));
        QVERIFY(click("pageCounterButton"));QTRY_VERIFY(!panel->property("visible").toBool());
        QSignalSpy enabledChanges(newPage,&QQuickItem::enabledChanged);
        controller.save();QVERIFY(!controller.documentBusy());QVERIFY(newPage->isEnabled());
        QVERIFY(click("newPageButton"));QCOMPARE(controller.pageCount(),3);QCOMPARE(controller.currentPage(),2);
        QTRY_VERIFY(!controller.busy());QTest::qWait(1500);QTRY_VERIFY(!controller.busy());
        QVERIFY(newPage->isEnabled());QCOMPARE(enabledChanges.count(),0);
        QVERIFY(click("fileMenuButton"));auto* dropdown=window->findChild<QObject*>("fileOptions");QVERIFY(dropdown);QTRY_VERIFY(dropdown->property("opened").toBool());
        QVERIFY(findVisualItem(window->contentItem(),"toolOptionsBar")->isVisible());auto* separator=findVisualItem(window->contentItem(),"headerContextSeparator");QVERIFY(separator);QVERIFY(separator->isVisible());QCOMPARE(separator->width(),1.);
        QVERIFY(window->grabWindow().save("screenshots/editor-file-dropdown-dark.png"));QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!dropdown->property("visible").toBool());
        window->resize(520,640);QTest::qWait(200);QVERIFY(click("fileMenuButton"));auto* fileOptions=window->findChild<QObject*>("fileOptions");QVERIFY(fileOptions);QTRY_VERIFY(fileOptions->property("opened").toBool());
        auto* exportButton=findVisualItem(window->contentItem(),"exportPdfButton");QVERIFY(exportButton);QVERIFY(exportButton->isVisible());QVERIFY(exportButton->width()>200);
        QVERIFY(window->grabWindow().save("screenshots/editor-file-actions-small.png"));
        QVERIFY(QMetaObject::invokeMethod(fileOptions,"close"));QTRY_VERIFY(!fileOptions->property("visible").toBool());
        QVERIFY(next->mapToScene(QPointF(0,0)).y()>window->height()-100);QVERIFY(next->mapToScene(QPointF(next->width(),0)).x()>window->width()-100);
        QDir().mkpath("screenshots");QVERIFY(window->grabWindow().save("screenshots/quick-pages-dark-small.png"));
        QVERIFY(click("pageCounterButton"));QTRY_VERIFY(panel->property("opened").toBool());
        QVERIFY(panel->property("y").toDouble()+panel->property("height").toDouble()<navigator->y());QVERIFY(panel->property("y").toDouble()>60);
        QVERIFY(window->grabWindow().save("screenshots/pages-panel-bottom-small.png"));QVERIFY(click("pageCounterButton"));QTRY_VERIFY(!panel->property("visible").toBool());
        QCOMPARE(warnings.size(),0);QVERIFY(controller.shutdown());
    }
    void infiniteCanvasDrawsOutsidePhysicalPage(){
        QTemporaryDir dir;AppController controller(nullptr,dir.path());controller.newProject("Infinite","Infinito",0,0,false,"Sem grade","#ffffff");QTRY_VERIFY(!controller.busy());QVERIFY(controller.pageInfinite());
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);QVERIFY(canvas->setZoom(.5));
        const auto screen=[&](Point p){return canvas->mapToScene(canvas->screenPoint({p.x,p.y})).toPoint();};
        const auto draw=[&](Point a,Point b){QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,screen(a));QTest::mouseMove(window,screen(b));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,screen(b));};
        draw({-80,80},{-60,90});QCOMPARE(controller.page()->strokes.size(),std::size_t(1));QVERIFY(controller.page()->strokes[0].samples[0].position.x<0);
        draw({400,200},{420,210});QCOMPARE(controller.page()->strokes.size(),std::size_t(2));
        canvas->setTool("hand");QTest::qWait(80);const auto shot=window->grabWindow();const auto outside=screen({-100,100});QCOMPARE(shot.pixelColor(outside),QColor(Qt::white));
        auto* panel=window->findChild<QObject*>("backgroundOptions");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"open"));QTRY_VERIFY(panel->property("opened").toBool());
        QCOMPARE(findVisualItem(window->contentItem(),"currentPageSizeSelector")->property("currentIndex").toInt(),3);
        QVERIFY(QMetaObject::invokeMethod(panel,"close"));QVERIFY(controller.setPageSize("A4",0,0,false));QVERIFY(!controller.pageInfinite());controller.undo();QVERIFY(controller.pageInfinite());controller.redo();QVERIFY(!controller.pageInfinite());controller.undo();
        controller.duplicatePage();QVERIFY(controller.pageInfinite());controller.addPage();QVERIFY(controller.pageInfinite());
        const auto path=dir.filePath("infinite.board");controller.saveAs(QUrl::fromLocalFile(path));QTRY_VERIFY(!controller.dirty());const auto loaded=ProjectStore::load(path);QVERIFY2(loaded,qPrintable(loaded.error));for(const auto& page:loaded.project.pages)QVERIFY(page.size.infinite);
        Page fillPage;fillPage.size.infinite=true;ShapeObject box;box.id=newId();box.kind=ShapeKind::Polygon;box.vertices={{-100,-100},{-80,-100},{-80,-80},{-100,-80}};box.style.rgba=0x000000ff;fillPage.shapes={box};const auto fill=fillInkRegion(fillPage,{-90,-90},Qt::red);QVERIFY2(fill.error.isEmpty(),qPrintable(fill.error));QVERIFY(fill.object.corners.front().x<0);QVERIFY(fill.object.corners.front().y<0);
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void duplicatePageWithRecoverableInkSavesAndCloses(){
        QTemporaryDir dir;AppController controller(nullptr,dir.path());controller.newDefault();
        StrokeObject stroke;stroke.id=newId();stroke.samples={{{10,10},1},{{20,20},1}};controller.addStroke(stroke);
        controller.eraseObjects({{CanvasObject(stroke),std::nullopt}},{stroke});QCOMPARE(controller.page()->erasedInk.size(),std::size_t(1));
        controller.duplicatePage();QCOMPARE(controller.pageCount(),2);QVERIFY(controller.page()->erasedInk[0].id!=stroke.id);
        StrokeObject active;active.id=newId();active.samples={{{30,30},1},{{40,40},1}};controller.addStroke(active);controller.duplicatePage();
        const auto path=dir.filePath("duplicate.board");controller.saveAs(QUrl::fromLocalFile(path));QTRY_VERIFY(!controller.busy());QVERIFY2(!controller.dirty(),qPrintable(controller.status()));
        const auto loaded=ProjectStore::load(path);QVERIFY2(loaded,qPrintable(loaded.error));QCOMPARE(loaded.project.pages.size(),std::size_t(3));
        for(const auto& page:loaded.project.pages)QVERIFY(page.erasedInk.empty());
        controller.home();QVERIFY(!controller.active());QVERIFY(controller.shutdown());
    }
    void currentPageSizeAndFullScreen(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();controller.addPage();
        StrokeObject stroke;stroke.id=newId();stroke.samples={{{20,30},1},{{40,50},1}};controller.addStroke(stroke);
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* fullScreen=findVisualItem(window->contentItem(),"fullScreenButton");QVERIFY(fullScreen);
        auto* fileButton=findVisualItem(window->contentItem(),"fileMenuButton");QVERIFY(fileButton);
        const auto centerY=[](QQuickItem* item){return item->mapToScene({item->width()/2,item->height()/2}).y();};
        auto* editor=window->findChild<CanvasItem*>("boardCanvas")->parentItem();QVERIFY(editor);
        const auto headerCenter=[&]{return editor->mapToScene({0,editor->property("headerRowHeight").toDouble()/2}).y();};
        QCOMPARE(centerY(fullScreen),headerCenter());QCOMPARE(centerY(fileButton),centerY(fullScreen));
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,fullScreen->mapToScene({fullScreen->width()/2,fullScreen->height()/2}).toPoint());QTRY_COMPARE(window->visibility(),QWindow::FullScreen);
        QTRY_COMPARE(centerY(fullScreen),headerCenter());QCOMPARE(centerY(fileButton),centerY(fullScreen));
        QTest::keyClick(window,Qt::Key_F11);QTRY_VERIFY(window->visibility()!=QWindow::FullScreen);
        QTRY_COMPARE(centerY(fullScreen),headerCenter());
        auto* panel=window->findChild<QObject*>("backgroundOptions");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"open"));QTRY_VERIFY(panel->property("opened").toBool());
        QCOMPARE(findVisualItem(window->contentItem(),"currentPageWidthField")->property("text").toString(),QLocale().toString(210.,'f',2));
        auto* orientation=findVisualItem(window->contentItem(),"currentPageOrientation");QVERIFY(orientation);QVERIFY(QMetaObject::invokeMethod(orientation,"selected",Q_ARG(int,1)));QCOMPARE(controller.pageWidth(),297.);QCOMPARE(controller.pageHeight(),210.);
        auto* preset=findVisualItem(window->contentItem(),"currentPageSizeSelector");QVERIFY(preset);preset->setProperty("currentIndex",1);
        QVERIFY(QMetaObject::invokeMethod(panel,"applyPageSize",Q_ARG(QVariant,true)));QCOMPARE(controller.pageWidth(),279.4);QCOMPARE(controller.pageHeight(),215.9);
        preset->setProperty("currentIndex",2);auto* width=findVisualItem(window->contentItem(),"currentPageWidthField");auto* height=findVisualItem(window->contentItem(),"currentPageHeightField");QVERIFY(width);QVERIFY(height);width->setProperty("text","300");height->setProperty("text","400");
        QVERIFY(QMetaObject::invokeMethod(panel,"applyPageSize",Q_ARG(QVariant,false)));QCOMPARE(controller.pageWidth(),300.);QCOMPARE(controller.pageHeight(),400.);
        QVERIFY(!controller.setPageSize("Personalizado",0,400,false));QCOMPARE(controller.pageWidth(),300.);
        QSignalSpy pageChanges(&controller,&AppController::pagesChanged);controller.undo();QCOMPARE(controller.pageWidth(),279.4);QCOMPARE(pageChanges.count(),1);controller.redo();QCOMPARE(controller.pageWidth(),300.);
        QCOMPARE(controller.page()->strokes.size(),std::size_t(1));QCOMPARE(controller.page()->strokes[0].samples[0].position.x,20.);QCOMPARE(controller.page()->strokes[0].samples[0].position.y,30.);
        QVERIFY(QMetaObject::invokeMethod(panel,"close"));QTRY_VERIFY(!panel->property("visible").toBool());controller.selectPage(0);QCOMPARE(controller.pageWidth(),210.);QCOMPARE(controller.pageHeight(),297.);controller.selectPage(1);
        const auto path=directory.filePath("resized.board");controller.saveAs(QUrl::fromLocalFile(path));QTRY_VERIFY(!controller.dirty());const auto loaded=ProjectStore::load(path);QVERIFY(loaded);QCOMPARE(loaded.project.pages[1].size.widthMm,300.);QCOMPARE(loaded.project.pages[1].size.heightMm,400.);
        window->resize(520,640);QTest::qWait(100);QVERIFY(fullScreen->mapToScene({fullScreen->width(),0}).x()<=window->width());QVERIFY(QMetaObject::invokeMethod(panel,"open"));QTRY_VERIFY(panel->property("opened").toBool());QVERIFY(panel->property("y").toDouble()+panel->property("height").toDouble()<=window->height());
        QDir().mkpath("screenshots");QVERIFY(window->grabWindow().save("screenshots/current-page-settings-small.png"));QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void panelButtonsToggleWithoutReopening(){
        QTemporaryDir dir;AppController controller(nullptr,dir.path());controller.newDefault();QTRY_VERIFY(!controller.busy());
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));window->resize(1400,900);
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);
        const auto click=[&](const char* name){auto* button=findVisualItem(window->contentItem(),name);QVERIFY(button);QVERIFY(QMetaObject::invokeMethod(button,"clicked"));QCoreApplication::processEvents();};
        for(const auto& value:std::vector<std::pair<const char*,const char*>>{{"backgroundOptionsButton","backgroundOptions"},{"fileMenuButton","fileOptions"}}){
            auto* bar=window->findChild<QObject*>(value.second);QVERIFY(bar);click(value.first);QTRY_VERIFY(bar->property("visible").toBool());QCOMPARE(canvas->isEnabled(),value.first==std::string("backgroundOptionsButton"));
            click(value.first);QTRY_VERIFY(!bar->property("visible").toBool());click(value.first);QTRY_VERIFY(bar->property("visible").toBool());if(value.first==std::string("backgroundOptionsButton"))click("closeDetailsButton");else QTest::keyClick(window,Qt::Key_Escape);QTRY_VERIFY(!bar->property("visible").toBool());
        }
        auto* pages=window->findChild<QObject*>("pagesPanel");QVERIFY(pages);
        for(const auto* name:{"pageCounterButton"}){click(name);QTRY_VERIFY(pages->property("opened").toBool());QVERIFY(!canvas->isEnabled());click(name);QTRY_VERIFY(!pages->property("visible").toBool());}
        for(const auto& value:std::vector<std::pair<const char*,const char*>>{{"penToolButton","pen"},{"markerToolButton","marker"},{"eraserToolButton","eraser"},{"rulerToolButton","ruler"},{"compassToolButton","compass"}}){
            canvas->setTool(value.second);click(value.first);QVERIFY(canvas->isEnabled());QVERIFY(findVisualItem(window->contentItem(),"toolOptionsBar")->isVisible());
        }
        canvas->setTool("pen");click("shapesToolButton");auto* shapes=window->findChild<QObject*>("shapePickerPopup");QVERIFY(shapes);QTRY_VERIFY(shapes->property("opened").toBool());QCOMPARE(canvas->tool(),QString("pen"));QVERIFY(!canvas->isEnabled());
        click("shapesToolButton");QTRY_VERIFY(!shapes->property("visible").toBool());click("shapesToolButton");QTRY_VERIFY(shapes->property("opened").toBool());
        QVERIFY(window->grabWindow().save("screenshots/shape-picker-popup.png"));click("pickShape_circle");QTRY_VERIFY(!shapes->property("visible").toBool());QCOMPARE(canvas->tool(),QString("circle"));QTRY_VERIFY(canvas->isEnabled());QVERIFY(findVisualItem(window->contentItem(),"shapeWidthField")->isVisible());
        for(const auto* tool:{"line","circle","ellipse","triangle","rectangle"}){canvas->setTool(tool);QCOMPARE(canvas->cursor().shape(),Qt::CrossCursor);}
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void visibleThumbnailsLoadWithoutScrollDebounce(){
        QTemporaryDir dir;AppController controller(nullptr,dir.path());controller.newDefault();QTRY_VERIFY(!controller.busy());
        for(int i=0;i<5;++i)controller.addPage();
        SaveWorkerBlock blocked;controller.requestPageThumbnails(0,6);
        controller.selectPage(0);StrokeObject stroke;stroke.id=newId();stroke.samples={{{10,10},1},{{20,20},1}};controller.addStroke(stroke);
        blocked.unblock();
        QTimer scrolling;scrolling.setInterval(20);connect(&scrolling,&QTimer::timeout,&controller,[&]{controller.requestPageThumbnails(0,6);});scrolling.start();
        QElapsedTimer elapsed;elapsed.start();
        const auto ready=[&]{for(const auto& page:controller.pages())if(page.toMap()["thumbnail"].toString().isEmpty())return false;return true;};
        QTRY_VERIFY_WITH_TIMEOUT(ready(),1500);scrolling.stop();
        qInfo()<<"Six visible page thumbnails:"<<elapsed.elapsed()<<"ms";
        const auto cached=controller.pages();controller.selectPage(3);controller.requestPageThumbnails(2,4);QTest::qWait(100);QCOMPARE(controller.pages(),cached);
        QVERIFY(controller.shutdown());
    }
    void thumbnailDiscardsOnlyEditedPageAndKeepsLatestImage(){
        QTemporaryDir dir;AppController controller(nullptr,dir.path());controller.newDefault();QTRY_VERIFY(!controller.busy());
        auto background=controller.background();background["gridType"]=int(GridType::None);background["color"]="#ff0000";controller.setBackground(background);
        SaveWorkerBlock blocked;controller.requestPageThumbnails(0,1);
        QSignalSpy layoutChanges(&controller,&AppController::pagesChanged);
        QSignalSpy thumbnailChanges(&controller,&AppController::pageThumbnailChanged);
        background["color"]="#0000ff";controller.setBackground(background);blocked.unblock();
        const auto thumbnail=[&]{return controller.pages()[0].toMap()["thumbnail"].toString();};
        QTRY_VERIFY_WITH_TIMEOUT(!thumbnail().isEmpty(),1500);
        QCOMPARE(layoutChanges.count(),0);
        QVERIFY(!thumbnailChanges.isEmpty());
        const auto data=thumbnail().section(',',1).toLatin1();const auto image=QImage::fromData(QByteArray::fromBase64(data));QVERIFY(!image.isNull());QCOMPARE(image.pixelColor(image.width()/2,image.height()/2),QColor("#0000ff"));
        const auto before=thumbnail();controller.addPage();
        SaveWorkerBlock second;controller.requestPageThumbnails(0,2);controller.selectPage(0);background["color"]="#00ff00";controller.setBackground(background);second.unblock();
        QTRY_VERIFY_WITH_TIMEOUT(!controller.pages()[1].toMap()["thumbnail"].toString().isEmpty(),1500);
        QTRY_VERIFY_WITH_TIMEOUT(thumbnail()!=before,1500);QVERIFY(controller.shutdown());
    }
    void pagesPanelScrollDoesNotZoomCanvas(){
        QTemporaryDir dir;AppController controller(nullptr,dir.path());controller.newDefault();QTRY_VERIFY(!controller.busy());
        for(int i=0;i<7;++i)controller.addPage();
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);QVERIFY(canvas->setZoom(1));
        auto* panel=window->findChild<QObject*>("pagesPanel");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"open"));QTRY_VERIFY(panel->property("opened").toBool());
        auto* grid=findVisualItem(window->contentItem(),"pagesGrid");QVERIFY(grid);
        const auto wheel=[&](QPointF position,int angle,QPoint pixels={},Qt::KeyboardModifiers modifiers=Qt::NoModifier){QWheelEvent event(position,window->mapToGlobal(position.toPoint()),pixels,QPoint(0,angle),Qt::NoButton,modifiers,Qt::NoScrollPhase,false);QCoreApplication::sendEvent(window,&event);};
        const auto position=grid->mapToScene({grid->width()/2,grid->height()/2});
        const auto center=canvas->viewportCenter();grid->setProperty("contentY",0);
        wheel(position,-120);QTRY_VERIFY(grid->property("contentY").toDouble()>0);QCOMPARE(canvas->zoom(),1.);QCOMPARE(canvas->viewportCenter(),center);
        const auto previous=grid->property("contentY").toDouble();wheel(position,0,{0,-40});QTRY_VERIFY(grid->property("contentY").toDouble()>previous);QCOMPARE(canvas->zoom(),1.);
        wheel(position,-120,{},Qt::ControlModifier);QCOMPARE(canvas->zoom(),1.);QCOMPARE(canvas->viewportCenter(),center);
        grid->setProperty("contentY",0);wheel(position,120);QTest::qWait(100);QCOMPARE(canvas->zoom(),1.);
        const auto background=qvariant_cast<QQuickItem*>(panel->property("background"));QVERIFY(background);wheel(background->mapToScene({10,10}),-120);QCOMPARE(canvas->zoom(),1.);
        wheel(canvas->mapToScene({200,160}),120);QCOMPARE(canvas->zoom(),1.05);QVERIFY(panel->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(panel,"close"));QTRY_VERIFY(!panel->property("visible").toBool());
        wheel(position,-120);QCOMPARE(canvas->zoom(),1.);QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
    }
    void tabletInkCursorRepairsWindowAndRespectsControls(){
        QTemporaryDir dir;AppController controller(nullptr,dir.path());controller.newDefault();controller.setRecognitionEnabled(false);QTRY_VERIFY(!controller.busy());
        QQuickWindow window;window.resize(1100,800);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        InspectableCanvas canvas(window.contentItem());canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);
        QQuickItem control(window.contentItem());control.setPosition({100,20});control.setWidth(400);control.setHeight(50);
        canvas.setProperty("tabletInputExclusions",QVariant::fromValue(QList<QQuickItem*>{&control}));
        QPointingDevice pen("Cursor regression pen",934,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,1);
        const auto send=[&](QEvent::Type type,QPointF position,double pressure=0.){
            const auto button=type==QEvent::TabletMove?Qt::NoButton:Qt::LeftButton;
            const auto buttons=pressure>0?Qt::LeftButton:Qt::NoButton;
            const auto scene=canvas.mapToScene(position);
            QTabletEvent event(type,&pen,scene,window.mapToGlobal(scene.toPoint()),pressure,0,0,0,0,0,Qt::NoModifier,button,buttons);
            QCoreApplication::sendEvent(&window,&event);
        };
        for(const auto* tool:{"pen","marker"}){
            canvas.setTool(tool);window.setCursor(QCursor(Qt::ArrowCursor));canvas.setCursor(QCursor(Qt::ArrowCursor));
            send(QEvent::TabletMove,{400,300});QCOMPARE(canvas.cursor().shape(),Qt::CrossCursor);QCOMPARE(window.cursor().shape(),Qt::CrossCursor);
            for(int i=0;i<3;++i){
                // Qt Quick can keep the item cursor correct while the native
                // window has reverted to the last toolbar/mouse cursor.
                window.setCursor(QCursor(Qt::ArrowCursor));send(QEvent::TabletPress,{400.,300.+i*10},.5);QCOMPARE(window.cursor().shape(),Qt::CrossCursor);
                window.setCursor(QCursor(Qt::ArrowCursor));send(QEvent::TabletMove,{430.,300.+i*10},.6);QCOMPARE(window.cursor().shape(),Qt::CrossCursor);
                window.setCursor(QCursor(Qt::ArrowCursor));send(QEvent::TabletRelease,{430.,300.+i*10});QCOMPARE(window.cursor().shape(),Qt::CrossCursor);
            }
            window.setCursor(QCursor(Qt::IBeamCursor));send(QEvent::TabletMove,{200,40});QCOMPARE(window.cursor().shape(),Qt::IBeamCursor);
            send(QEvent::TabletPress,{200,40},.5);const auto count=controller.page()->strokes.size();
            send(QEvent::TabletMove,{400,300},.5);QCOMPARE(window.cursor().shape(),Qt::IBeamCursor);QVERIFY(!canvas.drawing());
            send(QEvent::TabletRelease,{400,300});QCOMPARE(controller.page()->strokes.size(),count);
            send(QEvent::TabletMove,{410,310});QCOMPARE(window.cursor().shape(),Qt::CrossCursor);
            // Core mouse hover may be stale during pen proximity, but must
            // still repair the cursor without moving the tablet's ink/eraser.
            window.setCursor(QCursor(Qt::ArrowCursor));QHoverEvent hover(QEvent::HoverMove,{200,40},{200,40},{190,40},Qt::NoModifier);canvas.hoverMoveEvent(&hover);
            QCOMPARE(window.cursor().shape(),Qt::CrossCursor);
        }
        QCOMPARE(controller.page()->strokes.size(),std::size_t(6));
        QKeyEvent handPress(QEvent::KeyPress,Qt::Key_Space,Qt::NoModifier);canvas.keyPressEvent(&handPress);QCOMPARE(window.cursor().shape(),Qt::OpenHandCursor);
        QKeyEvent handRelease(QEvent::KeyRelease,Qt::Key_Space,Qt::NoModifier);canvas.keyReleaseEvent(&handRelease);QCOMPARE(window.cursor().shape(),Qt::CrossCursor);
        QGuiApplication::setOverrideCursor(QCursor(Qt::WaitCursor));send(QEvent::TabletMove,{400,300});
        const auto overrideShape=QGuiApplication::overrideCursor()->shape();QGuiApplication::restoreOverrideCursor();QCOMPARE(overrideShape,Qt::WaitCursor);
        window.setCursor(QCursor(Qt::IBeamCursor));
        QTabletEvent leave(QEvent::TabletLeaveProximity,&pen,{400,300},{400,300},0,0,0,0,0,0,Qt::NoModifier,Qt::NoButton,Qt::NoButton);QCoreApplication::sendEvent(qGuiApp,&leave);
        QCOMPARE(window.cursor().shape(),Qt::IBeamCursor);
        QHoverEvent mouse(QEvent::HoverMove,{400,300},{400,300},{390,300},Qt::NoModifier);canvas.hoverMoveEvent(&mouse);QCOMPARE(window.cursor().shape(),Qt::CrossCursor);
        window.setCursor(QCursor(Qt::ArrowCursor));QMouseEvent mousePress(QEvent::MouseButtonPress,{400,300},{400,300},Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);canvas.mousePressEvent(&mousePress);QCOMPARE(window.cursor().shape(),Qt::CrossCursor);
        window.setCursor(QCursor(Qt::ArrowCursor));QMouseEvent mouseMove(QEvent::MouseMove,{410,300},{410,300},Qt::NoButton,Qt::LeftButton,Qt::NoModifier);canvas.mouseMoveEvent(&mouseMove);QCOMPARE(window.cursor().shape(),Qt::CrossCursor);
        window.setCursor(QCursor(Qt::ArrowCursor));QMouseEvent mouseRelease(QEvent::MouseButtonRelease,{410,300},{410,300},Qt::LeftButton,Qt::NoButton,Qt::NoModifier);canvas.mouseReleaseEvent(&mouseRelease);QCOMPARE(window.cursor().shape(),Qt::CrossCursor);
        QVERIFY(controller.shutdown());
    }
    void tabletCursorOwnershipEndsWithCanvasLifecycle(){
        QTemporaryDir dir;AppController controller(nullptr,dir.path());controller.newDefault();QTRY_VERIFY(!controller.busy());
        QQuickWindow window;window.resize(1000,700);window.setCursor(QCursor(Qt::IBeamCursor));
        QQuickWindow other;other.setCursor(QCursor(Qt::SizeHorCursor));
        QPointingDevice pen("Lifecycle pen",935,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position,1,1);
        {
            CanvasItem canvas(window.contentItem());canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);
            const auto hover=[&]{QTabletEvent event(QEvent::TabletMove,&pen,{400,300},{400,300},0,0,0,0,0,0,Qt::NoModifier,Qt::NoButton,Qt::NoButton);QCoreApplication::sendEvent(&window,&event);};
            hover();QCOMPARE(window.cursor().shape(),Qt::CrossCursor);QCOMPARE(other.cursor().shape(),Qt::SizeHorCursor);
            canvas.setEnabled(false);QCOMPARE(window.cursor().shape(),Qt::IBeamCursor);canvas.setEnabled(true);
            hover();QCOMPARE(window.cursor().shape(),Qt::CrossCursor);canvas.setVisible(false);QCOMPARE(window.cursor().shape(),Qt::IBeamCursor);canvas.setVisible(true);
            hover();QCOMPARE(window.cursor().shape(),Qt::CrossCursor);QEvent deactivate(QEvent::WindowDeactivate);QCoreApplication::sendEvent(&window,&deactivate);QCOMPARE(window.cursor().shape(),Qt::IBeamCursor);
            hover();QCOMPARE(window.cursor().shape(),Qt::CrossCursor);
            canvas.setParentItem(other.contentItem());QVERIFY(window.cursor().shape()!=Qt::CrossCursor);
            QTabletEvent event(QEvent::TabletMove,&pen,{400,300},{400,300},0,0,0,0,0,0,Qt::NoModifier,Qt::NoButton,Qt::NoButton);QCoreApplication::sendEvent(&other,&event);QCOMPARE(other.cursor().shape(),Qt::CrossCursor);
        }
        QVERIFY(other.cursor().shape()!=Qt::CrossCursor);QVERIFY(controller.shutdown());
    }
    void inkCursorRestoresOnHoverAndPress(){
        QTemporaryDir dir;AppController controller(nullptr,dir.path());controller.newDefault();controller.setRecognitionEnabled(false);QTRY_VERIFY(!controller.busy());
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(700);canvas.setController(&controller);canvas.restorePageView();
        for(const auto* tool:{"pen","marker"}){
            canvas.setTool(tool);canvas.setCursor(QCursor(Qt::ArrowCursor));
            QHoverEvent enter(QEvent::HoverEnter,{400,300},{400,300},{390,300},Qt::NoModifier);canvas.hoverEnterEvent(&enter);QCOMPARE(canvas.cursor().shape(),Qt::CrossCursor);
            canvas.setCursor(QCursor(Qt::ArrowCursor));QHoverEvent move(QEvent::HoverMove,{410,300},{410,300},{400,300},Qt::NoModifier);canvas.hoverMoveEvent(&move);QCOMPARE(canvas.cursor().shape(),Qt::CrossCursor);
            canvas.setEnabled(false);canvas.setCursor(QCursor(Qt::ArrowCursor));canvas.setEnabled(true);QCOMPARE(canvas.cursor().shape(),Qt::CrossCursor);
            canvas.setCursor(QCursor(Qt::ArrowCursor));QMouseEvent press(QEvent::MouseButtonPress,{400,300},{400,300},Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);canvas.mousePressEvent(&press);QCOMPARE(canvas.cursor().shape(),Qt::CrossCursor);
            canvas.setCursor(QCursor(Qt::ArrowCursor));QMouseEvent drag(QEvent::MouseMove,{410,300},{410,300},Qt::NoButton,Qt::LeftButton,Qt::NoModifier);canvas.mouseMoveEvent(&drag);QCOMPARE(canvas.cursor().shape(),Qt::CrossCursor);
            QMouseEvent release(QEvent::MouseButtonRelease,{410,300},{410,300},Qt::LeftButton,Qt::NoButton,Qt::NoModifier);canvas.mouseReleaseEvent(&release);QCOMPARE(canvas.cursor().shape(),Qt::CrossCursor);
        }
        QCOMPARE(controller.page()->strokes.size(),std::size_t(2));QVERIFY(controller.shutdown());
    }
    void mouseWheelZoomWithOptionsOpen(){
        QTemporaryDir dir;AppController controller(nullptr,dir.path());controller.newDefault();QTRY_VERIFY(!controller.busy());
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(window);QVERIFY(QTest::qWaitForWindowExposed(window));auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);QVERIFY(canvas->setZoom(1));
        auto* panel=window->findChild<QObject*>("backgroundOptions");QVERIFY(panel);QVERIFY(QMetaObject::invokeMethod(panel,"open"));QTRY_VERIFY(panel->property("opened").toBool());QVERIFY(canvas->isEnabled());
        auto* field=findVisualItem(window->contentItem(),"currentPageSizeSelector");QVERIFY(field);const auto overPopup=field->mapToScene({field->width()/2,field->height()/2});
        const auto wheel=[&](QPointF position,Qt::KeyboardModifiers modifiers,int angle=120,QPoint pixels={}){QWheelEvent event(position,window->mapToGlobal(position.toPoint()),pixels,QPoint(0,angle),Qt::NoButton,modifiers,Qt::NoScrollPhase,false);QCoreApplication::sendEvent(window,&event);};
        wheel(overPopup,Qt::NoModifier);QCOMPARE(canvas->zoom(),1.);QVERIFY(panel->property("opened").toBool());
        wheel(canvas->mapToScene({200,160}),Qt::NoModifier,-120);QCOMPARE(canvas->zoom(),1/1.05);QVERIFY(panel->property("opened").toBool());
        wheel(overPopup,Qt::ControlModifier,-120);QCOMPARE(canvas->zoom(),1/1.05);
        wheel(overPopup,Qt::NoModifier,0,{0,40});QCOMPARE(canvas->zoom(),1/1.05);
        canvas->setProperty("wheelZoomEnabled",false);wheel(overPopup,Qt::NoModifier);QCOMPARE(canvas->zoom(),1/1.05);
        QVERIFY(QMetaObject::invokeMethod(panel,"close"));QTRY_VERIFY(!panel->property("visible").toBool());
        canvas->setProperty("wheelZoomEnabled",true);wheel(canvas->mapToScene({200,160}),Qt::NoModifier,120);QCOMPARE(canvas->zoom(),1.);
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void controlledWheelAndEditableZoom(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);canvas->setTool("hand");QVERIFY(canvas->setZoom(1));
        const QPointF pointer(canvas->width()/2+80,canvas->height()/2+35);const auto wheelPosition=canvas->mapToScene(pointer);
        const auto anchoredWorld=[&](){return canvas->viewportCenter()+QPointF(80,35)/(canvas->zoom()*96/25.4);};const auto before=anchoredWorld();
        QWheelEvent up(wheelPosition,window->mapToGlobal(wheelPosition.toPoint()),{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QCoreApplication::sendEvent(window,&up);QCOMPARE(canvas->zoom(),1.05);QVERIFY(QLineF(before,anchoredWorld()).length()<1e-8);
        QWheelEvent down(wheelPosition,window->mapToGlobal(wheelPosition.toPoint()),{},QPoint(0,-120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QCoreApplication::sendEvent(window,&down);QCOMPARE(canvas->zoom(),1.);
        auto* value=findVisualItem(window->contentItem(),"zoomValueArea");QVERIFY(value);auto* input=findVisualItem(window->contentItem(),"zoomValueInput");QVERIFY(input);
        const auto edit=[&](const QString& text){QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,value->mapToScene({value->width()/2,value->height()/2}).toPoint());input->setProperty("text",text);};
        edit(QLocale().toString(125.5,'f',1));QTest::keyClick(window,Qt::Key_Return);QCOMPARE(canvas->zoom(),1.255);QVERIFY(!input->isVisible());
        const auto center=canvas->viewportCenter();edit("250");QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,canvas->mapToScene({200,160}).toPoint());QCOMPARE(canvas->zoom(),2.5);QVERIFY(QLineF(center,canvas->viewportCenter()).length()<1e-8);
        edit("500");QTest::keyClick(window,Qt::Key_Escape);QCOMPARE(canvas->zoom(),2.5);
        edit("900");QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,canvas->mapToScene({200,160}).toPoint());QCOMPARE(canvas->zoom(),2.5);QVERIFY(!canvas->setZoom(0));QVERIFY(!canvas->setZoom(NAN));QVERIFY(!canvas->setZoom(9));
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void fullScreenAcrossNavigation(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));window->showMaximized();QTRY_COMPARE(window->visibility(),QWindow::Maximized);
        auto click=[&](const QString& name){QTest::qWait(50);auto* button=findVisualItem(window->contentItem(),name);if(!button)return false;QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,button->mapToScene({button->width()/2,button->height()/2}).toPoint());return true;};
        QVERIFY(click("fullScreenButton"));QTRY_COMPARE(window->visibility(),QWindow::FullScreen);
        controller.home();QTRY_VERIFY(!controller.active());auto* homeButton=findVisualItem(window->contentItem(),"homeFullScreenButton");QVERIFY(homeButton);QVERIFY(homeButton->property("selected").toBool());
        QVERIFY(click("homeFullScreenButton"));QTRY_COMPARE(window->visibility(),QWindow::Maximized);
        QVERIFY(click("homeFullScreenButton"));QTRY_COMPARE(window->visibility(),QWindow::FullScreen);QTest::keyClick(window,Qt::Key_F11);QTRY_COMPARE(window->visibility(),QWindow::Maximized);
        window->showNormal();window->resize(520,640);QTest::qWait(100);QVERIFY(homeButton->mapToScene({homeButton->width(),0}).x()<=window->width());QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void editingOtherPagesDoesNotRegenerateLibraryCover(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();QTRY_VERIFY(!controller.busy());controller.addPage();controller.save();QTRY_VERIFY(!controller.busy());
        const auto path=controller.recentProjects()[0].toMap()["path"].toString();QFile cover(path+".png");QVERIFY(cover.open(QIODevice::ReadWrite));
        const auto stamp=QDateTime::fromString("2020-01-01T00:00:00Z",Qt::ISODate);QVERIFY(cover.setFileTime(stamp,QFileDevice::FileModificationTime));cover.close();
        StrokeObject stroke{newId(),{},{{{20,20},1},{{50,50},1}}};controller.addStroke(stroke);controller.save();QTRY_VERIFY(!controller.busy());QCOMPARE(QFileInfo(cover).lastModified(),stamp);
        controller.selectPage(0);stroke.id=newId();controller.addStroke(stroke);controller.save();QTRY_VERIFY(!controller.busy());QVERIFY(QFileInfo(cover).lastModified()!=stamp);
        QVERIFY(controller.shutdown());
    }
    void openingManyImagePagesPreparesOnlyVisitedPages(){
        QTemporaryDir directory;Project project{newId(),"Lazy pages","now","now",{}};
        for(int index=0;index<5;++index){QImage bitmap(512,384,QImage::Format_RGB32);bitmap.fill(QColor::fromHsv(index*60,200,220));auto image=encodeImage(bitmap,{100,100},PageSize::a4());QVERIFY(image.error.isEmpty());Page page;page.id=newId();page.size=PageSize::a4();page.images.push_back(image.object);project.pages.push_back(std::move(page));}
        const auto path=directory.filePath("images.board");QVERIFY(ProjectStore::save(path,project).isEmpty());
        AppController controller(nullptr,directory.filePath("data"));controller.openPath(path);QTRY_VERIFY(!controller.loading());QVERIFY(controller.active());
        QVERIFY(!controller.image(project.pages[0].images[0].id).isNull());QVERIFY(controller.image(project.pages[1].images[0].id).isNull());QVERIFY(controller.image(project.pages[4].images[0].id).isNull());
        controller.selectPage(2);controller.selectPage(4);QTRY_VERIFY(!controller.pageImagesLoading());QCOMPARE(controller.currentPage(),4);
        QTRY_VERIFY(!controller.image(project.pages[4].images[0].id).isNull());QVERIFY(controller.image(project.pages[1].images[0].id).isNull());
        StrokeObject stroke{newId(),{},{{{20,20},1},{{50,50},1}}};controller.addStroke(stroke);controller.requestHome();QTRY_VERIFY(!controller.active());
        const auto saved=ProjectStore::load(path);QVERIFY(saved);QCOMPARE(saved.project.pages.size(),std::size_t(5));QCOMPARE(saved.images.size(),5);QCOMPARE(saved.project.pages[4].strokes.size(),std::size_t(1));
        controller.openPath(path);QTRY_VERIFY(!controller.loading());controller.selectPage(1);QTRY_VERIFY(!controller.pageImagesLoading());QVERIFY(!controller.image(project.pages[1].images[0].id).isNull());
        QVERIFY(controller.shutdown());
    }
    void nativeTitleBarFollowsApplicationTheme(){
#ifdef Q_OS_WIN
        if(QGuiApplication::platformName()!=QStringLiteral("windows"))QSKIP("Requires the native Windows platform.");
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.setTheme("Dark");
        QQuickWindow window;window.resize(640,480);window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto titleBarMode=[](QWindow& target){BOOL dark=FALSE;const auto result=DwmGetWindowAttribute(reinterpret_cast<HWND>(target.winId()),DWMWA_USE_IMMERSIVE_DARK_MODE,&dark,sizeof(dark));return SUCCEEDED(result)?int(dark):-1;};
        QCOMPARE(titleBarMode(window),1);
        controller.setTheme("Light");QCOMPARE(titleBarMode(window),0);
        controller.setTheme("Dark");QCOMPARE(titleBarMode(window),1);
        controller.setTheme("System");QCOMPARE(titleBarMode(window),int(controller.systemDark()));
        controller.setTheme("Dark");QQuickWindow second;second.resize(320,240);second.show();QVERIFY(QTest::qWaitForWindowExposed(&second));QCOMPARE(titleBarMode(second),1);
        second.hide();window.hide();QVERIFY(controller.shutdown());
#else
        QSKIP("Windows-only title bar integration.");
#endif
    }
    void deferredPageNavigationShowsInlineProgress(){
        QTemporaryDir directory;Project project{newId(),"Deferred pages","now","now",{}};
        for(int index=0;index<20;++index){Page page;page.id=newId();page.size=PageSize::a4();StrokeObject stroke;stroke.id=newId();stroke.samples={{{double(index),20},1},{{30,40},1}};page.strokes.push_back(stroke);project.pages.push_back(std::move(page));}
        const auto path=directory.filePath("pages.scalar");QVERIFY(ProjectStore::save(path,project).isEmpty());
        AppController controller(nullptr,directory.filePath("library"));QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        std::unique_ptr<SaveWorkerBlock> blocked;bool requested=false;QObject observer;
        connect(&controller,&AppController::changed,&observer,[&]{if(!requested&&controller.active()&&!controller.loading()){requested=true;blocked=std::make_unique<SaveWorkerBlock>();QTimer::singleShot(0,&observer,[&]{controller.selectPage(19);});}});
        controller.openPath(path);QTRY_VERIFY(requested);QTRY_VERIFY(controller.pageLoading());QCOMPARE(controller.currentPage(),0);
        auto* dialog=window->findChild<QObject*>("projectOperationDialog");QVERIFY(dialog);QVERIFY(!dialog->property("visible").toBool());
        auto* progress=findVisualItem(window->contentItem(),"pageImagesLoadingIndicator");QVERIFY(progress);QVERIFY(progress->isVisible());
        int ticks=0;QTimer heartbeat;heartbeat.setInterval(5);connect(&heartbeat,&QTimer::timeout,&controller,[&]{++ticks;});heartbeat.start();QTRY_VERIFY_WITH_TIMEOUT(ticks>=3,2000);
        blocked->unblock();QTRY_VERIFY_WITH_TIMEOUT(!controller.pageLoading(),10000);QCOMPARE(controller.currentPage(),19);QCOMPARE(controller.page()->strokes.front().samples.front().position.x,19.);QTRY_VERIFY(!dialog->property("visible").toBool());
        controller.selectPage(0);QCOMPARE(controller.currentPage(),0);QVERIFY(!controller.pageLoading());
        QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
    }
    void openingAnotherBoardSavesCurrentWithoutBlockingUi(){
        QTemporaryDir directory;Project target{newId(),"Next board","now","now",{{newId(),PageSize::a4(),0xffffffff,{}}}};
        const auto targetPath=directory.filePath("next.scalar");QVERIFY(ProjectStore::save(targetPath,target).isEmpty());
        AppController controller(nullptr,directory.filePath("library"));controller.newDefault();QTRY_VERIFY(!controller.busy());const auto previous=controller.recentProjects()[0].toMap()["path"].toString();
        SaveWorkerBlock blocked;StrokeObject stroke{newId(),{},{{{20,20},1},{{30,40},1}}};controller.addStroke(stroke);controller.save();
        int ticks=0;QTimer heartbeat;heartbeat.setInterval(5);connect(&heartbeat,&QTimer::timeout,&controller,[&]{++ticks;});heartbeat.start();
        controller.openPath(targetPath);QVERIFY(controller.leaving());QVERIFY(!controller.loading());QTRY_VERIFY_WITH_TIMEOUT(ticks>=3,2000);
        blocked.unblock();QTRY_VERIFY_WITH_TIMEOUT(!controller.leaving()&&!controller.loading(),10000);QCOMPARE(controller.projectName(),QString("Next board"));
        const auto saved=ProjectStore::load(previous);QVERIFY(saved);QCOMPARE(saved.project.pages.front().strokes.size(),std::size_t(1));QVERIFY(controller.shutdown());
    }
    void slowSaveAsShowsProgressAndKeepsCoverPrivate(){
        QTemporaryDir library,output;
        AppController app(nullptr,library.path());
        app.newDefault();QTRY_VERIFY(!app.busy());
        QVERIFY(app.renameCurrentProject("Revisão Final"));
        const auto suggested=app.suggestedSaveFile(QUrl::fromLocalFile(output.path()),app.projectName(),"scalar");
        QCOMPARE(suggested.fileName(),QString("Revisão Final.scalar"));
        QQmlApplicationEngine engine;engine.rootContext()->setContextProperty("App",&app);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* modal=window->findChild<QObject*>("projectOperationDialog");QVERIFY(modal);
        SaveWorkerBlock blocked;
        app.save();app.saveAs(suggested);
        QElapsedTimer elapsed;elapsed.start();
        QTest::qWait(200);QVERIFY(!modal->property("visible").toBool());
        QTRY_VERIFY(modal->property("visible").toBool());QVERIFY(elapsed.elapsed()>=450);QCOMPARE(window->findChild<QObject*>("projectOperationTitle")->property("text").toString(),QString("Salvando quadro"));
        blocked.unblock();QTRY_VERIFY(!app.busy());QTRY_VERIFY(!modal->property("visible").toBool());
        QCOMPARE(QDir(output.path()).entryList(QDir::Files),QStringList{suggested.fileName()});
        QVERIFY(ProjectStore::load(suggested.toLocalFile()));
        const auto cover=QUrl(app.recentProjects().first().toMap().value("thumbnail").toString()).toLocalFile();
        QVERIFY(cover.startsWith(library.path()+"/"));QVERIFY(QFileInfo::exists(cover));QVERIFY(app.shutdown());
    }
    void scalarImportAndOpeningMessages_data(){
        QTest::addColumn<QString>("language");
        QTest::newRow("pt-BR")<<QString("pt-BR");
        QTest::newRow("en")<<QString("en");
    }
    void scalarImportAndOpeningMessages(){
        QFETCH(QString,language);
        QTemporaryDir directory;
        AppController controller(nullptr,directory.filePath("library"));
        controller.setLanguage(language);
        const auto source=directory.filePath("lesson.scalar");
        Page first,second;first.id=newId();second.id=newId();
        QVERIFY(ProjectStore::save(source,Project{newId(),"Lesson","created","updated",{first,second}}).isEmpty());
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("App",&controller);
        engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* dialog=window->findChild<QObject*>("projectOperationDialog");
        auto* title=window->findChild<QObject*>("projectOperationTitle");
        auto* description=window->findChild<QObject*>("projectOperationDescription");
        QVERIFY(dialog);QVERIFY(title);QVERIFY(description);
        const bool english=language=="en";
        {
            SaveWorkerBlock blocked;
            QMimeData mime;mime.setUrls({QUrl::fromLocalFile(source)});
            QDragEnterEvent enter({20,20},Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);
            QCoreApplication::sendEvent(window,&enter);QVERIFY(enter.isAccepted());
            QDropEvent drop({20,20},Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);
            QCoreApplication::sendEvent(window,&drop);QVERIFY(drop.isAccepted());
            QTRY_VERIFY(controller.importingProject());
            QVERIFY(!dialog->property("visible").toBool());
            QTRY_VERIFY(dialog->property("visible").toBool());
            QCOMPARE(title->property("text").toString(),english?"Importing board":"Importando quadro");
            QCOMPARE(description->property("text").toString(),english?
                     "Please wait while Scalar adds the board to your library.":
                     "Aguarde enquanto o Scalar adiciona o quadro à sua biblioteca.");
        }
        QTRY_VERIFY(!controller.busy());
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QVERIFY(!controller.active());QVERIFY(!controller.importingProject());
        QCOMPARE(controller.recentProjects().size(),1);
        {
            SaveWorkerBlock blocked;
            controller.openPath(controller.recentProjects().first().toMap()["path"].toString());
            QTRY_VERIFY(dialog->property("visible").toBool());
            QCOMPARE(title->property("text").toString(),english?"Opening board":"Abrindo quadro");
            QCOMPARE(description->property("text").toString(),english?
                     "Please wait while the first page loads.":
                     "Aguarde enquanto a primeira página é preparada.");
        }
        QTRY_VERIFY(!controller.busy());
        QVERIFY(controller.active());QCOMPARE(controller.pageCount(),2);
        QVERIFY(controller.shutdown());
    }
    void openingAndExportingShowAnimatedModal_data(){
        QTest::addColumn<bool>("exporting");QTest::addColumn<bool>("pdf");QTest::addColumn<bool>("slow");
        QTest::newRow("open-fast")<<false<<false<<false;QTest::newRow("open-slow")<<false<<false<<true;
        QTest::newRow("open-pdf-fast")<<false<<true<<false;QTest::newRow("open-pdf-slow")<<false<<true<<true;QTest::newRow("export")<<true<<false<<false;
    }
    void openingAndExportingShowAnimatedModal(){
        QFETCH(bool,exporting);QFETCH(bool,pdf);QFETCH(bool,slow);QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();QTRY_VERIFY(!controller.busy());
        if(pdf){
            const auto source=directory.filePath("source.pdf");{QPdfWriter writer(source);QPainter painter(&writer);painter.drawText(100,100,"Opening a PDF board");}
            controller.inspectPdfFile(QUrl::fromLocalFile(source));QTRY_VERIFY(!controller.pdfBusy());controller.importPdfPages("1");QTRY_VERIFY(!controller.busy());controller.deletePage(0);controller.save();QTRY_VERIFY(!controller.busy());
        }
        const auto path=controller.recentProjects()[0].toMap()["path"].toString();if(!exporting)controller.home();
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* dialog=window->findChild<QObject*>("projectOperationDialog");auto* spinner=window->findChild<QObject*>("projectOperationSpinner");QVERIFY(dialog);QVERIFY(spinner);
        auto* title=window->findChild<QObject*>("projectOperationTitle");QVERIFY(title);QStringList titles;QObject observer;
        QSignalSpy visibility(dialog,SIGNAL(visibleChanged()));QElapsedTimer elapsed;
        connect(&controller,&AppController::changed,&observer,[&]{QTimer::singleShot(0,&observer,[&]{if(dialog->property("visible").toBool())titles.append(title->property("text").toString());});});
        SaveWorkerBlock blocked;
        int ticks=0;QTimer heartbeat;heartbeat.setInterval(5);connect(&heartbeat,&QTimer::timeout,&controller,[&]{++ticks;});heartbeat.start();
        const auto output=directory.filePath("export.pdf");
        elapsed.start();if(exporting)controller.exportPdf(QUrl::fromLocalFile(output));else controller.openPath(path);
        QCOMPARE(dialog->property("visible").toBool(),exporting);QVERIFY(dialog->property("modal").toBool());
        const auto expectedTitle=exporting?QString("Exportando"):QString("Abrindo quadro");QCOMPARE(title->property("text").toString(),expectedTitle);
        QTRY_VERIFY_WITH_TIMEOUT(ticks>=3,2000);
        if(!exporting){QTest::qWait(200);QVERIFY(!dialog->property("visible").toBool());}
        if(slow){QTRY_VERIFY_WITH_TIMEOUT(dialog->property("visible").toBool(),2000);QVERIFY(elapsed.elapsed()>=450);}
        if(exporting||slow){QVERIFY(spinner->property("running").toBool());QTest::keyClick(window,Qt::Key_Escape);QVERIFY(dialog->property("visible").toBool());}
        blocked.unblock();QTRY_VERIFY_WITH_TIMEOUT(!controller.loading()&&!controller.pageLoading()&&!controller.exporting(),10000);QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(title->property("text").toString(),expectedTitle);
        if(exporting||slow){QVERIFY(!titles.isEmpty());for(const auto& shown:titles)QCOMPARE(shown,expectedTitle);}
        else {QTest::qWait(1200);QVERIFY(visibility.isEmpty());QVERIFY(titles.isEmpty());QVERIFY(!dialog->property("openingDelayElapsed").toBool());}
        QVERIFY(controller.active());if(exporting)QVERIFY(QFileInfo(output).size()>0);QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
    }
    void leavingShowsSavingAndKeepsUiResponsive_data(){
        QTest::addColumn<bool>("closing");QTest::addColumn<bool>("slow");
        QTest::newRow("back-to-library-fast")<<false<<false;
        QTest::newRow("back-to-library-slow")<<false<<true;
        QTest::newRow("close-window-fast")<<true<<false;
        QTest::newRow("close-window-slow")<<true<<true;
    }
    void leavingShowsSavingAndKeepsUiResponsive(){
        QFETCH(bool,closing);QFETCH(bool,slow);QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();QTRY_VERIFY(!controller.busy());
        const auto path=controller.recentProjects()[0].toMap()["path"].toString();
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* dialog=window->findChild<QObject*>("savingBeforeLeavingDialog");QVERIFY(dialog);QSignalSpy ready(&controller,&AppController::shutdownReady);
        QSignalSpy visibility(dialog,SIGNAL(visibleChanged()));QElapsedTimer elapsed;elapsed.start();
        SaveWorkerBlock blocked;
        StrokeObject first{newId(),{},{{{20,20},1},{{50,50},1}}};controller.addStroke(first);controller.save();
        auto second=first;second.id=newId();second.samples={{{30,40},1},{{60,70},1}};controller.addStroke(second);
        int ticks=0;QTimer heartbeat;heartbeat.setInterval(5);connect(&heartbeat,&QTimer::timeout,&controller,[&]{++ticks;});heartbeat.start();
        if(closing)QVERIFY(!window->close());
        else {auto* back=findVisualItem(window->contentItem(),"editorBackButton");QVERIFY(back);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,back->mapToScene({back->width()/2,back->height()/2}).toPoint());}
        QVERIFY(controller.leaving());QVERIFY(controller.active());QVERIFY(window->isVisible());QTRY_VERIFY_WITH_TIMEOUT(ticks>=3,1000);QCOMPARE(ready.count(),0);
        QTest::qWait(200);QVERIFY(visibility.isEmpty());
        if(slow){
            QTRY_VERIFY(dialog->property("visible").toBool());QVERIFY(elapsed.elapsed()>=450);
            auto* spinner=window->findChild<QObject*>("savingBeforeLeavingSpinner");QVERIFY(spinner);QVERIFY(spinner->property("running").toBool());
        }
        // Repeating the request while a save is in flight must not start another exit.
        if(closing)window->close();else controller.requestHome();
        blocked.unblock();
        if(closing){QTRY_COMPARE(ready.count(),1);QTRY_VERIFY(!window->isVisible());}
        else {QTRY_VERIFY(!controller.active());QVERIFY(window->isVisible());QCOMPARE(ready.count(),0);QVERIFY(controller.shutdown());}
        if(!slow)QVERIFY(visibility.isEmpty());
        QVERIFY(!controller.leaving());const auto saved=ProjectStore::load(path);QVERIFY(saved);QCOMPARE(saved.project.pages[0].strokes.size(),std::size_t(2));QVERIFY(warnings.isEmpty());
    }
    void failedLeavingSaveKeepsProjectOpenAndCanRetry(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();QTRY_VERIFY(!controller.busy());
        const auto path=controller.recentProjects()[0].toMap()["path"].toString();QVERIFY(QFile::remove(path));QVERIFY(QDir().mkdir(path));
        QQmlApplicationEngine engine;engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        StrokeObject stroke{newId(),{},{{{20,20},1},{{50,50},1}}};controller.addStroke(stroke);controller.requestHome();
        QTRY_VERIFY(!controller.leaveError().isEmpty());QVERIFY(controller.active());QVERIFY(controller.dirty());QVERIFY(window->isVisible());
        auto* dialog=window->findChild<QObject*>("savingBeforeLeavingDialog");QVERIFY(dialog->property("visible").toBool());
        auto* spinner=window->findChild<QObject*>("savingBeforeLeavingSpinner");QVERIFY(!spinner->property("running").toBool());
        controller.cancelLeaving();QVERIFY(!controller.leaving());QVERIFY(controller.active());QVERIFY(controller.leaveError().isEmpty());
        controller.requestHome();QTRY_VERIFY(!controller.leaveError().isEmpty());QVERIFY(QDir().rmdir(path));controller.retryLeaving();
        QTRY_VERIFY(!controller.active());const auto saved=ProjectStore::load(path);QVERIFY(saved);QCOMPARE(saved.project.pages[0].strokes.size(),std::size_t(1));QVERIFY(controller.shutdown());
    }
    void reopenedCutImageUsesOneTextureOnFirstFrame(){
        QTemporaryDir dir;QImage bitmap(1600,1200,QImage::Format_ARGB32_Premultiplied);bitmap.fill(Qt::red);auto imported=encodeImage(bitmap,{105,148.5},PageSize::a4());QVERIFY(imported.error.isEmpty());
        auto image=imported.object;image.corners={{10,10},{200,10},{200,280},{10,280}};
        for(int index=0;index<600;++index){const double x=30+(index%20)*3,y=30+(index/20)*4;image.erasedRegions.push_back({{x,y},{x+1,y},1.5});}
        Project project{newId(),"Masked opening","now","now",{{newId(),PageSize::a4(),0xffffffff,{}}}};project.pages.front().images.push_back(image);const auto path=dir.filePath("cut.scalar");QVERIFY(ProjectStore::save(path,project).isEmpty());
        AppController controller(nullptr,dir.filePath("library"));controller.openPath(path);QTRY_VERIFY(!controller.loading());QVERIFY(!controller.preparedImage(controller.page()->images.front()).isNull());
        QQuickWindow window;window.resize(900,800);auto* canvas=new ZoomInspectableCanvas(window.contentItem());canvas->setWidth(900);canvas->setHeight(800);canvas->setController(&controller);canvas->fitPage();window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));QVERIFY(!window.grabWindow().isNull());QCOMPARE(canvas->textures.size(),std::size_t(1));
        const auto firstFrameNs=canvas->maxSyncNs;const auto frame=window.grabWindow();QCOMPARE(frame.pixelColor(canvas->screenPoint({30,30}).toPoint()),QColor(Qt::white));QCOMPARE(frame.pixelColor(canvas->screenPoint({180,220}).toPoint()),QColor(Qt::red));
        const auto initial=canvas->textures.front().first;controller.setBackground({{"color","#222222"}});QVERIFY(!window.grabWindow().isNull());QCOMPARE(canvas->textures.front().first,initial);
        canvas->zoomBy(8);QVERIFY(!window.grabWindow().isNull());QVERIFY(canvas->textures.size()>1);canvas->zoomBy(1/8.);QVERIFY(!window.grabWindow().isNull());QCOMPARE(canvas->textures.size(),std::size_t(1));
        qInfo()<<"600 cuts: first masked-image frame uses one texture; scene CPU"<<firstFrameNs/1000000.<<"ms";QVERIFY(controller.shutdown());
    }
    void imageTransformsReuseTextureAndResizeFromEveryCorner(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();QTRY_VERIFY(!controller.busy());
        QImage bitmap(1600,1000,QImage::Format_ARGB32_Premultiplied);bitmap.fill(Qt::green);
        auto imported=encodeImage(bitmap,{105,148.5},controller.page()->size);QVERIFY(imported.error.isEmpty());
        auto image=std::get<ImageObject>(transformed(CanvasObject(imported.object),{105,148.5},{},1,1,.3));
        controller.cacheImage(image.id,imported.image);controller.changeObjects({{{},CanvasObject(image)}},CommandKind::AddObject);
        QQuickWindow window;window.resize(800,700);auto* canvas=new ZoomInspectableCanvas(window.contentItem());canvas->setWidth(800);canvas->setHeight(700);canvas->setController(&controller);canvas->fitPage();canvas->setTool("select");
        window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));QVERIFY(!window.grabWindow().isNull());QCOMPARE(canvas->textures.size(),std::size_t(1));
        QSignalSpy destroyed(canvas->textures.front().first,&QObject::destroyed);
        const auto send=[&](QEvent::Type type,QPointF position){QMouseEvent event(type,position,position,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas->mousePressEvent(&event);else if(type==QEvent::MouseMove)canvas->mouseMoveEvent(&event);else canvas->mouseReleaseEvent(&event);};
        const auto start=canvas->screenPoint({105,148.5}).toPoint();send(QEvent::MouseButtonPress,start);
        for(int step=1;step<=20;++step){send(QEvent::MouseMove,start+QPoint(step,step/2));QVERIFY(!window.grabWindow().isNull());QCOMPARE(destroyed.count(),0);}
        send(QEvent::MouseButtonRelease,start+QPoint(20,10));QCOMPARE(canvas->selectedCount(),1);
        QVERIFY(length(controller.page()->images[0].corners[0]-image.corners[0])>1);
        controller.undo();QVERIFY(!window.grabWindow().isNull());QCOMPARE(controller.page()->images[0].corners,image.corners);QCOMPARE(destroyed.count(),0);
        for(int corner=0;corner<4;++corner){
            const auto before=controller.page()->images[0];QVariantMap handle;int resizeCount=0;
            for(const auto& value:canvas->selectionHandles()){const auto h=value.toMap();if(h["type"]=="resize"){++resizeCount;if(h["index"].toInt()==corner)handle=h;}}
            QCOMPARE(resizeCount,4);QVERIFY(!handle.isEmpty());
            const auto fixed=before.corners[corner],moving=before.corners[(corner+2)%4];
            const auto targetWorld=fixed+(moving-fixed)*1.2;
            const auto target=canvas->screenPoint({targetWorld.x,targetWorld.y}).toPoint();
            send(QEvent::MouseButtonPress,{handle["x"].toDouble(),handle["y"].toDouble()});
            send(QEvent::MouseMove,target);QVERIFY(!window.grabWindow().isNull());QCOMPARE(destroyed.count(),0);
            send(QEvent::MouseButtonRelease,target);
            const auto resized=controller.page()->images[0];QVERIFY(length(resized.corners[corner]-fixed)<1e-6);
            QVERIFY(length(resized.corners[1]-resized.corners[0])>length(before.corners[1]-before.corners[0])*1.15);
            controller.undo();QCOMPARE(controller.page()->images[0].corners,before.corners);controller.redo();QCOMPARE(controller.page()->images[0].corners,resized.corners);controller.undo();
            QVERIFY(!window.grabWindow().isNull());QCOMPARE(destroyed.count(),0);
        }
        bitmap.fill(Qt::red);controller.cacheImage(image.id,bitmap);canvas->update();QVERIFY(!window.grabWindow().isNull());QCOMPARE(destroyed.count(),1);
        window.hide();delete canvas;QVERIFY(controller.shutdown());
    }
    void imageSideHandlesResizeOnlyOneAxis(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();QImage bitmap(600,300,QImage::Format_ARGB32);bitmap.fill(Qt::cyan);
        auto imported=encodeImage(bitmap,{105,148.5},controller.page()->size);QVERIFY(imported.error.isEmpty());
        const double angle=.45;const auto image=std::get<ImageObject>(transformed(CanvasObject(imported.object),{105,148.5},{},1,1,angle));
        controller.cacheImage(image.id,imported.image);controller.changeObjects({{{},CanvasObject(image)}},CommandKind::AddObject);
        InspectableCanvas canvas;canvas.setWidth(1200);canvas.setHeight(900);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("select");canvas.selectText(QString::fromStdString(image.id));
        QCOMPARE(canvas.selectionHandles().size(),9);
        const auto send=[&](QEvent::Type type,QPointF point,Qt::KeyboardModifiers modifiers){QMouseEvent event(type,point,point,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,modifiers);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseMove)canvas.mouseMoveEvent(&event);else canvas.mouseReleaseEvent(&event);};
        for(const bool shift:{false,true})for(int edge=0;edge<4;++edge){
            QPointF start;for(const auto& value:canvas.selectionHandles()){const auto h=value.toMap();if(h["type"]=="resizeEdge"&&h["index"].toInt()==edge)start={h["x"].toDouble(),h["y"].toDouble()};}
            const auto delta=rotatePoint({edge==1?20.:edge==3?-20.:0,edge==2?15.:edge==0?-15.:0},{},angle)*(canvas.zoom()*96/25.4);
            const auto target=start+QPointF(delta.x,delta.y);const auto modifiers=shift?Qt::ShiftModifier:Qt::NoModifier;send(QEvent::MouseButtonPress,start,modifiers);send(QEvent::MouseMove,target,modifiers);send(QEvent::MouseButtonRelease,target,modifiers);
            const auto after=controller.page()->images.front();const auto oldW=length(image.corners[1]-image.corners[0]),oldH=length(image.corners[3]-image.corners[0]);
            const auto newW=length(after.corners[1]-after.corners[0]),newH=length(after.corners[3]-after.corners[0]);
            QVERIFY(std::abs(newW-(oldW+(edge%2?20:0)))<1e-8);QVERIFY(std::abs(newH-(oldH+(edge%2?0:15)))<1e-8);
            const int opposite=(edge+2)%4;const auto fixed=(image.corners[opposite]+image.corners[(opposite+1)%4])*.5;
            const auto fixedAfter=(after.corners[opposite]+after.corners[(opposite+1)%4])*.5;QVERIFY(length(fixedAfter-fixed)<1e-8);
            controller.undo();QCOMPARE(controller.page()->images.front().corners,image.corners);
        }QVERIFY(controller.shutdown());
    }
    void imageCropPreservesPixelsGeometryAndUndo(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();QImage bitmap(200,100,QImage::Format_ARGB32);bitmap.fill(Qt::yellow);
        {QPainter painter(&bitmap);painter.fillRect(0,0,100,100,Qt::red);}
        auto imported=encodeImage(bitmap,{105,148.5},controller.page()->size);const auto before=std::get<ImageObject>(transformed(CanvasObject(imported.object),{105,148.5},{},1,1,.4));
        controller.cacheImage(before.id,bitmap);controller.changeObjects({{{},CanvasObject(before)}},CommandKind::AddObject);
        InspectableCanvas canvas;canvas.setWidth(1200);canvas.setHeight(900);canvas.setController(&controller);canvas.restorePageView();canvas.selectText(QString::fromStdString(before.id));
        canvas.beginImageCrop();QVERIFY(canvas.imageCropping());canvas.setImageCropRect({.25,.2,.5,.6});canvas.cancelImageCrop();QCOMPARE(controller.page()->images.front().corners,before.corners);
        canvas.beginImageCrop();canvas.setImageCropRect({.25,.2,.5,.6});canvas.applyImageCrop();QVERIFY(!canvas.imageCropping());
        const auto after=controller.page()->images.front();QCOMPARE(after.pixelWidth,100);QCOMPARE(after.pixelHeight,60);QCOMPARE(controller.image(after.id),bitmap.copy(50,20,100,60));
        const auto expected=before.corners[0]+(before.corners[1]-before.corners[0])*.25+(before.corners[3]-before.corners[0])*.2;
        QVERIFY(length(after.corners[0]-expected)<1e-8);QCOMPARE(canvas.selectedCount(),1);
        controller.undo();QCOMPARE(controller.page()->images.front().id,before.id);QCOMPARE(controller.image(before.id),bitmap);
        controller.redo();QCOMPARE(controller.page()->images.front().id,after.id);QCOMPARE(controller.image(after.id),bitmap.copy(50,20,100,60));
        const auto path=directory.filePath("crop.board");controller.saveAs(QUrl::fromLocalFile(path));QTRY_VERIFY(!controller.dirty());const auto loaded=ProjectStore::load(path);QVERIFY(loaded);
        const auto saved=loaded.project.pages.front().images.front();QCOMPARE(saved.pixelWidth,100);QCOMPARE(saved.corners,after.corners);QVERIFY(saved.cropSource.has_value());QCOMPARE(*saved.cropSource->png,*before.png);
        auto invalid=loaded.project;invalid.pages.front().images.front().cropSource->width=0;QVERIFY(!ProjectStore::deserialize(ProjectStore::serialize(invalid)));
        invalid=loaded.project;invalid.pages.front().images.front().cropSource->pixelWidth=201;QVERIFY(!ProjectStore::deserialize(ProjectStore::serialize(invalid)));
        // Reopening a saved crop recovers original pixels and geometry, even after a transform.
        const auto moved=std::get<ImageObject>(transformed(CanvasObject(saved),{105,148.5},{10,20},1.3,1.3,.2));
        controller.changeObjects({{CanvasObject(after),CanvasObject(moved)}},CommandKind::TransformObject);canvas.selectText(QString::fromStdString(moved.id));
        canvas.beginImageCrop();QCOMPARE(canvas.imageCropRect(),QRectF(.25,.2,.5,.6));QCOMPARE(controller.image(moved.id),bitmap);
        canvas.cancelImageCrop();QCOMPARE(controller.image(moved.id),bitmap.copy(50,20,100,60));QCOMPARE(controller.page()->images.front().corners,moved.corners);
        canvas.beginImageCrop();canvas.setImageCropRect({0,0,1,1});canvas.applyImageCrop();
        const auto restored=controller.page()->images.front();QCOMPARE(restored.pixelWidth,200);QCOMPARE(restored.pixelHeight,100);QCOMPARE(controller.image(restored.id),bitmap);
        const auto expectedFull=std::get<ImageObject>(transformed(CanvasObject(before),{105,148.5},{10,20},1.3,1.3,.2));
        for(int i=0;i<4;++i)QVERIFY(length(restored.corners[i]-expectedFull.corners[i])<1e-8);
        controller.undo();QCOMPARE(controller.page()->images.front().corners,moved.corners);QCOMPARE(controller.image(moved.id),bitmap.copy(50,20,100,60));QVERIFY(controller.shutdown());
    }
    void selectionAlignmentUsesPageViewportAndGroupBounds(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();QImage bitmap(200,100,QImage::Format_ARGB32);bitmap.fill(Qt::green);auto imported=encodeImage(bitmap,{40,50},controller.page()->size);
        controller.cacheImage(imported.object.id,bitmap);controller.changeObjects({{{},CanvasObject(imported.object)}},CommandKind::AddObject);
        InspectableCanvas canvas;canvas.setWidth(1200);canvas.setHeight(900);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("select");canvas.selectText(QString::fromStdString(imported.object.id));
        canvas.alignSelection("right","page");QVERIFY(std::abs(bounds(CanvasObject(controller.page()->images.front())).right-controller.pageWidth())<1e-8);controller.undo();
        canvas.alignSelection("hcenter","page");auto box=bounds(CanvasObject(controller.page()->images.front()));QVERIFY(std::abs((box.left+box.right)/2-controller.pageWidth()/2)<1e-8);controller.undo();
        QVERIFY(controller.setPageSize("Infinito",210,297,false));const auto center=canvas.viewportCenter();canvas.alignSelection("hcenter","page");canvas.alignSelection("vcenter","page");
        box=bounds(CanvasObject(controller.page()->images.front()));QVERIFY(std::abs((box.left+box.right)/2-center.x())<1e-8);QVERIFY(std::abs((box.top+box.bottom)/2-center.y())<1e-8);
        controller.undo();controller.undo();controller.undo();
        StrokeObject stroke;stroke.id=newId();stroke.samples={{{90,90},1},{{120,110},1}};controller.addStroke(stroke);
        ShapeObject shape;shape.id=newId();shape.kind=ShapeKind::Circle;shape.center={150,80};shape.radiusX=shape.radiusY=5;controller.changeObjects({{{},CanvasObject(shape)}},CommandKind::AddObject);
        const auto send=[&](QEvent::Type type,QPointF point){QMouseEvent event(type,point,point,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseMove)canvas.mouseMoveEvent(&event);else canvas.mouseReleaseEvent(&event);};
        send(QEvent::MouseButtonPress,canvas.screenPoint({1,1}));send(QEvent::MouseMove,canvas.screenPoint({209,296}));send(QEvent::MouseButtonRelease,canvas.screenPoint({209,296}));QCOMPARE(canvas.selectedCount(),3);
        for(const auto* alignment:{"left","right","hcenter","top","bottom","vcenter"}){
            canvas.alignSelection(alignment);const auto all=objects(*controller.page());const auto first=bounds(all.front());
            const auto coordinate=[&](Bounds b){const QString key=alignment;return key=="left"?b.left:key=="right"?b.right:key=="hcenter"?(b.left+b.right)/2:key=="top"?b.top:key=="bottom"?b.bottom:(b.top+b.bottom)/2;};
            for(const auto& object:all)QVERIFY(std::abs(coordinate(bounds(object))-coordinate(first))<1e-8);controller.undo();
        }QVERIFY(controller.shutdown());
    }
    void imageAlignmentKeepsSelectionOutsideViewport(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QImage bitmap(64,32,QImage::Format_ARGB32);bitmap.fill(Qt::green);auto imported=encodeImage(bitmap,{105,148.5},controller.page()->size);
        controller.cacheImage(imported.object.id,imported.image);controller.changeObjects({{{},CanvasObject(imported.object)}},CommandKind::AddObject);
        InspectableCanvas canvas;canvas.setWidth(400);canvas.setHeight(300);canvas.setController(&controller);canvas.restorePageView();canvas.setZoom(4);canvas.setTool("select");canvas.selectText(QString::fromStdString(imported.object.id));
        for(const auto* alignment:{"left","right","top","bottom"}){
            canvas.alignSelection(alignment,"page");const auto box=bounds(CanvasObject(controller.page()->images.front()));
            const QRectF screenBounds(canvas.screenPoint({box.left,box.top}),canvas.screenPoint({box.right,box.bottom}));
            QVERIFY(!screenBounds.intersects(QRectF(0,0,canvas.width(),canvas.height())));
            QCOMPARE(canvas.selectedCount(),1);QCOMPARE(canvas.selectionName(),QString("Imagem"));QCOMPARE(canvas.selectionHandles().size(),9);
            controller.undo();QCOMPARE(canvas.selectedCount(),1);QCOMPARE(controller.page()->images.front().corners,imported.object.corners);
            controller.redo();QCOMPARE(canvas.selectedCount(),1);QCOMPARE(canvas.selectionHandles().size(),9);
            // An offscreen selection still accepts another alignment command.
            canvas.alignSelection(alignment==QString("left")||alignment==QString("right")?"hcenter":"vcenter","page");
            QCOMPARE(canvas.selectedCount(),1);
            const auto centered=bounds(CanvasObject(controller.page()->images.front()));
            QVERIFY(std::abs((centered.left+centered.right)/2-105)<1e-8);QVERIFY(std::abs((centered.top+centered.bottom)/2-148.5)<1e-8);
            controller.undo();controller.undo();
        }
        QVERIFY(controller.shutdown());
    }
    void selectionDistributionKeepsSizesEndpointsAndUndo(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QImage bitmap(64,32,QImage::Format_ARGB32);bitmap.fill(Qt::cyan);auto first=encodeImage(bitmap,{20,20},controller.page()->size);auto last=encodeImage(bitmap,{170,180},controller.page()->size);
        ShapeObject rectangle;rectangle.id=newId();rectangle.kind=ShapeKind::Rectangle;rectangle.vertices={{50,50},{75,50},{75,80},{50,80}};
        StrokeObject stroke;stroke.id=newId();stroke.samples={{{95,100},1},{{105,110},1}};
        controller.cacheImage(first.object.id,first.image);controller.cacheImage(last.object.id,last.image);
        controller.changeObjects({{{},CanvasObject(first.object)},{{},CanvasObject(rectangle)},{{},CanvasObject(stroke)},{{},CanvasObject(last.object)}},CommandKind::AddObject);
        InspectableCanvas canvas;canvas.setWidth(1200);canvas.setHeight(1000);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("select");
        const auto send=[&](QEvent::Type type,Point point){const auto p=canvas.screenPoint({point.x,point.y});QMouseEvent event(type,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseMove)canvas.mouseMoveEvent(&event);else canvas.mouseReleaseEvent(&event);};
        send(QEvent::MouseButtonPress,{1,1});send(QEvent::MouseMove,{205,260});send(QEvent::MouseButtonRelease,{205,260});QCOMPARE(canvas.selectedCount(),4);
        const auto ordered=[&](bool horizontal){auto all=objects(*controller.page());std::sort(all.begin(),all.end(),[&](const auto& a,const auto& b){const auto x=bounds(a),y=bounds(b);return horizontal?x.left+x.right<y.left+y.right:x.top+x.bottom<y.top+y.bottom;});return all;};
        for(const bool horizontal:{true,false}){
            const auto before=ordered(horizontal);canvas.distributeSelection(horizontal?"horizontal":"vertical");const auto after=ordered(horizontal);QCOMPARE(canvas.selectedCount(),4);
            const auto gap=[&](std::size_t i){const auto a=bounds(after[i-1]),b=bounds(after[i]);return horizontal?b.left-a.right:b.top-a.bottom;};
            for(std::size_t i=1;i<after.size();++i)QVERIFY(std::abs(gap(i)-gap(1))<1e-8);
            for(std::size_t i=0;i<after.size();++i){const auto a=bounds(before[i]),b=bounds(after[i]);QCOMPARE(objectId(before[i]),objectId(after[i]));QVERIFY(std::abs(a.width()-b.width())<1e-8);QVERIFY(std::abs(a.height()-b.height())<1e-8);
                QVERIFY(std::abs((horizontal?a.top:a.left)-(horizontal?b.top:b.left))<1e-8);if(i==0||i+1==after.size()){QVERIFY(std::abs(a.left-b.left)<1e-8);QVERIFY(std::abs(a.top-b.top)<1e-8);}}
            controller.undo();for(const auto& object:before){const auto restored=findObject(*controller.page(),objectId(object));QVERIFY(restored);QCOMPARE(bounds(*restored).left,bounds(object).left);QCOMPARE(bounds(*restored).top,bounds(object).top);}
            controller.redo();QCOMPARE(canvas.selectedCount(),4);controller.undo();
        }
        auto locked=rectangle;locked.properties.locked=true;++locked.properties.revision;controller.changeObjects({{CanvasObject(rectangle),CanvasObject(locked)}},CommandKind::ChangeStyle);
        QVERIFY(controller.setPageSize("Infinito",210,297,false));canvas.distributeSelection("horizontal");QCOMPARE(canvas.selectedCount(),4);
        QCOMPARE(controller.page()->shapes.front().vertices,rectangle.vertices);const auto distributed=ordered(true);const auto a=bounds(distributed[1]),b=bounds(distributed[2]),c=bounds(distributed[3]);QVERIFY(std::abs((b.left-a.right)-(c.left-b.right))<1e-8);
        QVERIFY(controller.shutdown());
    }
    void selectionDistributionButtonsOperateOnThreeImages(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());window->resize(1500,950);QVERIFY(QTest::qWaitForWindowExposed(window));auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);
        QImage bitmap(64,32,QImage::Format_ARGB32);bitmap.fill(Qt::cyan);std::vector<ObjectChange> changes;
        for(const double x:{50.,90.,165.}){auto image=encodeImage(bitmap,{x,100},controller.page()->size);controller.cacheImage(image.object.id,image.image);changes.push_back({{},CanvasObject(image.object)});}
        controller.changeObjects(std::move(changes),CommandKind::AddObject);canvas->fitPage();canvas->setTool("select");
        const auto first=canvas->mapToScene(canvas->screenPoint({20,80})).toPoint(),last=canvas->mapToScene(canvas->screenPoint({195,120})).toPoint();
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,first);QTest::mouseMove(window,last);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,last);QCOMPARE(canvas->selectedCount(),3);
        auto* bar=findVisualItem(window->contentItem(),"selectionDetails");QVERIFY(bar);QVERIFY(QMetaObject::invokeMethod(findVisualItem(window->contentItem(),"selectionMoreOptionsButton"),"clicked"));QCoreApplication::processEvents();auto* horizontal=findVisualItem(bar,"distributeSelection_horizontal");auto* vertical=findVisualItem(bar,"distributeSelection_vertical");QVERIFY(horizontal&&vertical);QVERIFY(horizontal->isVisible());QVERIFY(vertical->isVisible());
        QVERIFY(QMetaObject::invokeMethod(horizontal,"clicked"));auto images=controller.page()->images;std::sort(images.begin(),images.end(),[](const auto& a,const auto& b){return bounds(CanvasObject(a)).left<bounds(CanvasObject(b)).left;});const auto a=bounds(CanvasObject(images[0])),b=bounds(CanvasObject(images[1])),c=bounds(CanvasObject(images[2]));QVERIFY(std::abs((b.left-a.right)-(c.left-b.right))<1e-8);
        canvas->selectText(QString::fromStdString(images.front().id));QVERIFY(!horizontal->isVisible());QVERIFY(!vertical->isVisible());QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
    }
    void imageSelectionSurvivesZoomPanAndRenderRefresh(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());window->resize(1500,950);QVERIFY(QTest::qWaitForWindowExposed(window));auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);
        QImage bitmap(64,32,QImage::Format_ARGB32);bitmap.fill(Qt::green);controller.importImageData(bitmap,{60,100});QTRY_COMPARE(controller.page()->images.size(),std::size_t(1));QTRY_VERIFY(!controller.documentBusy());
        const auto id=controller.page()->images.front().id;QCOMPARE(canvas->selectedCount(),1);canvas->fitPage();const auto initialZoom=canvas->zoom();
        const auto position=canvas->mapToScene(canvas->screenPoint({165,210}));
        const auto wheel=[&](int angle,Qt::KeyboardModifiers modifiers=Qt::NoModifier){QWheelEvent event(position,window->mapToGlobal(position.toPoint()),{},QPoint(0,angle),Qt::NoButton,modifiers,Qt::NoScrollPhase,false);QCoreApplication::sendEvent(window,&event);};
        wheel(120*40);QVERIFY(canvas->zoom()>initialZoom*5);QVERIFY(!canvas->selectionFrame().intersects(QRectF(0,0,canvas->width(),canvas->height())));
        QTest::qWait(200);QCOMPARE(canvas->selectedCount(),1);QCOMPARE(canvas->selectionHandles().size(),9);auto* panel=findVisualItem(window->contentItem(),"selectionOptionsBar");QVERIFY(panel&&panel->isVisible());
        wheel(-120*40);QVERIFY(std::abs(canvas->zoom()-initialZoom)<1e-8);QVERIFY(canvas->selectionFrame().intersects(QRectF(0,0,canvas->width(),canvas->height())));QCOMPARE(canvas->selectedCount(),1);
        wheel(120*25,Qt::ControlModifier);QCOMPARE(canvas->selectedCount(),1);wheel(-120*25,Qt::ControlModifier);QCOMPARE(canvas->selectedCount(),1);
        // Render availability and edits to unrelated objects do not own selection.
        const auto cached=controller.image(id);controller.cacheImage(id,QImage{});StrokeObject stroke;stroke.id=newId();stroke.samples={{{20,20},1},{{30,30},1}};controller.addStroke(stroke);
        QCOMPARE(canvas->selectedCount(),1);controller.cacheImage(id,cached);controller.undo();QCOMPARE(canvas->selectedCount(),1);
        canvas->alignSelection("hcenter","page");QCOMPARE(canvas->selectedCount(),1);QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
    }
    void imageCropControlsPreviewAndCancel(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());window->resize(1400,950);QVERIFY(QTest::qWaitForWindowExposed(window));auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);
        QImage bitmap(800,600,QImage::Format_ARGB32);bitmap.fill(QColor("#f0a060"));controller.importImageData(bitmap,{105,148.5});QTRY_COMPARE(controller.page()->images.size(),std::size_t(1));canvas->setZoom(1);
        auto* button=findVisualItem(window->contentItem(),"cropImageButton");QVERIFY(button);QVERIFY(button->isVisible());QVERIFY(QMetaObject::invokeMethod(button,"clicked"));QTRY_VERIFY(canvas->imageCropping());
        auto* overlay=findVisualItem(window->contentItem(),"imageCropOverlay");QVERIFY(overlay);auto* handle=findVisualItem(overlay,"imageCropHandle_0");QVERIFY(handle);
        const auto start=handle->mapToScene({12,12}).toPoint();QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start);QTest::mouseMove(window,start+QPoint(60,50));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,start+QPoint(60,50));
        QVERIFY(canvas->imageCropRect().x()>0);QVERIFY(canvas->imageCropRect().y()>0);QTest::qWait(80);const auto preview=window->grabWindow();QVERIFY(!preview.isNull());QDir().mkpath("screenshots");QVERIFY(preview.save("screenshots/image-crop.png"));
        auto* cancel=findVisualItem(window->contentItem(),"cancelImageCropButton");QVERIFY(cancel);QVERIFY(QMetaObject::invokeMethod(cancel,"clicked"));QTRY_VERIFY(!canvas->imageCropping());QCOMPARE(controller.page()->images.front().pixelWidth,800);
        canvas->beginImageCrop();canvas->setImageCropRect({.25,.25,.5,.5});auto* apply=findVisualItem(window->contentItem(),"applyImageCropButton");QVERIFY(apply);QVERIFY(QMetaObject::invokeMethod(apply,"clicked"));
        QTRY_VERIFY(!canvas->imageCropping());QCOMPARE(controller.page()->images.front().pixelWidth,400);QCOMPARE(controller.page()->images.front().pixelHeight,300);
        QCOMPARE(apply->property("iconName").toString(),QString("check"));
        const auto originalWidth=canvas->selectionFrame().width()*2;
        canvas->beginImageCrop();QCOMPARE(canvas->imageCropRect(),QRectF(.25,.25,.5,.5));QVERIFY(std::abs(canvas->selectionFrame().width()-originalWidth)<1e-8);
        canvas->setImageCropRect({.125,.125,.75,.75});
        const auto outside=canvas->mapToScene(canvas->screenPoint({5,80})).toPoint();QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,outside);
        QTRY_VERIFY(!canvas->imageCropping());QCOMPARE(controller.page()->images.front().pixelWidth,600);
        controller.undo();canvas->selectText(QString::fromStdString(controller.page()->images.front().id));
        StrokeObject stroke;stroke.id=newId();stroke.samples={{{40,70},1},{{50,75},1}};controller.addStroke(stroke);
        const auto first=canvas->mapToScene(canvas->screenPoint({20,40})).toPoint(),last=canvas->mapToScene(canvas->screenPoint({180,220})).toPoint();
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,first);QTest::mouseMove(window,last);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,last);QTRY_COMPARE(canvas->selectedCount(),2);
        auto* more=findVisualItem(window->contentItem(),"selectionMoreOptionsButton");QVERIFY(more);QVERIFY(QMetaObject::invokeMethod(more,"clicked"));
        auto* dock=findVisualItem(window->contentItem(),"editorDetailsDock");QVERIFY(dock);QTRY_VERIFY(dock->isVisible());auto* align=findVisualItem(dock,"alignSelection_left");QVERIFY(align);QVERIFY(align->isVisible());QVERIFY(QMetaObject::invokeMethod(align,"clicked"));
        QCOMPARE(align->property("iconName").toString(),QString("alignLeft"));
        QVERIFY(std::abs(bounds(CanvasObject(controller.page()->images.front())).left-bounds(CanvasObject(controller.page()->strokes.front())).left)<1e-8);
        QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
    }
    void imageCornerResizePreservesRatioDuringRapidMoves(){
        for(const auto angle:{0.,.6})for(const auto zoom:{.5,1.8}){
            QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
            QImage bitmap(600,200,QImage::Format_ARGB32);bitmap.fill(Qt::cyan);auto imported=encodeImage(bitmap,{105,148.5},controller.page()->size);QVERIFY(imported.error.isEmpty());
            const auto image=std::get<ImageObject>(transformed(CanvasObject(imported.object),{105,148.5},{},1,1,angle));
            controller.cacheImage(image.id,imported.image);controller.changeObjects({{{},CanvasObject(image)}},CommandKind::AddObject);
            InspectableCanvas canvas;canvas.setWidth(1200);canvas.setHeight(900);canvas.setController(&controller);canvas.restorePageView();canvas.setZoom(zoom);canvas.setTool("select");
            const auto send=[&](QEvent::Type type,QPointF position,Qt::KeyboardModifiers modifiers=Qt::NoModifier){
                QMouseEvent event(type,position,position,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,modifiers);
                if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseMove)canvas.mouseMoveEvent(&event);else canvas.mouseReleaseEvent(&event);
            };
            const auto center=canvas.screenPoint({105,148.5});send(QEvent::MouseButtonPress,center);send(QEvent::MouseButtonRelease,center);QCOMPARE(canvas.selectedCount(),1);
            const auto handle=[&](int corner){for(const auto& value:canvas.selectionHandles()){const auto h=value.toMap();if(h["type"]=="resize"&&h["index"].toInt()==corner)return QPointF(h["x"].toDouble(),h["y"].toDouble());}return QPointF{};};
            const auto constrained=[&](int corner,Point point){const auto fixed=image.corners[corner],diagonal=image.corners[(corner+2)%4]-fixed,delta=point-fixed;const auto scale=std::clamp((delta.x*diagonal.x+delta.y*diagonal.y)/(diagonal.x*diagonal.x+diagonal.y*diagonal.y),.05,20.);return fixed+diagonal*scale;};
            for(int corner=0;corner<4;++corner){
                const auto fixed=image.corners[corner],moving=image.corners[(corner+2)%4];
                const double signX=corner==0||corner==3?1:-1,signY=corner==0||corner==1?1:-1;
                send(QEvent::MouseButtonPress,handle(corner));
                for(int move=0;move<12;++move){
                    const auto point=moving+rotatePoint({signX*(20+move%3*15),signY*(2+move%4*2)},{},angle);
                    const auto target=canvas.screenPoint({point.x,point.y});send(QEvent::MouseMove,target);
                    const auto expected=constrained(corner,point);QVERIFY(QLineF(handle(corner),canvas.screenPoint({expected.x,expected.y})).length()<1e-6);
                    QVERIFY(std::abs(canvas.selectionFrame().width()/canvas.selectionFrame().height()-length(image.corners[1]-image.corners[0])/length(image.corners[3]-image.corners[0]))<1e-8);
                }
                // Release may be the only event containing the final position.
                const auto point=moving+rotatePoint({signX*80,signY*3},{},angle);const auto target=canvas.screenPoint({point.x,point.y});
                send(QEvent::MouseButtonRelease,target);const auto expected=constrained(corner,point);QVERIFY(QLineF(handle(corner),canvas.screenPoint({expected.x,expected.y})).length()<1e-6);
                const auto resized=controller.page()->images.front();QVERIFY(length(resized.corners[corner]-fixed)<1e-8);
                QVERIFY(length(resized.corners[(corner+2)%4]-expected)<1e-8);
                controller.undo();QCOMPARE(controller.page()->images.front().corners,image.corners);controller.redo();QCOMPARE(controller.page()->images.front().corners,resized.corners);controller.undo();
            }
            const auto start=handle(0);const auto target=start+QPointF(120,20);send(QEvent::MouseButtonPress,start);send(QEvent::MouseMove,target);
            const auto constrainedHandle=handle(0);
            QKeyEvent press(QEvent::KeyPress,Qt::Key_Shift,Qt::ShiftModifier);canvas.keyPressEvent(&press);
            const auto ratio=length(image.corners[1]-image.corners[0])/length(image.corners[3]-image.corners[0]);
            QVERIFY(std::abs(canvas.selectionFrame().width()/canvas.selectionFrame().height()-ratio)<1e-8);
            QKeyEvent release(QEvent::KeyRelease,Qt::Key_Shift,Qt::NoModifier);canvas.keyReleaseEvent(&release);
            QVERIFY(QLineF(handle(0),constrainedHandle).length()<1e-6);send(QEvent::MouseButtonRelease,target);QVERIFY(std::abs(canvas.selectionFrame().width()/canvas.selectionFrame().height()-ratio)<1e-8);QVERIFY(controller.shutdown());
        }
    }
    void textResizeFromEveryCornerKeepsOppositeCornerFixed(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        TextObject text;text.id=newId();text.source="A sentence long enough to reflow when resizing the text box from any corner.";text.boxWidthMm=80;text.boxHeightMm=25;text.corners={{50,80},{130,80},{130,105},{50,105}};
        const auto prepared=prepareText(text);QVERIFY(prepared.error.isEmpty());
        text=std::get<TextObject>(transformed(CanvasObject(prepared.object),{50,80},{},1,1,.4));
        controller.cacheTextVisual(text.id,{prepared.image,prepared.geometry,prepared.error,prepared.naturalSize});controller.changeObjects({{{},CanvasObject(text)}},CommandKind::AddObject);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(800);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("select");canvas.selectText(QString::fromStdString(text.id));
        const auto send=[&](QEvent::Type type,QPointF position){QMouseEvent event(type,position,position,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseMove)canvas.mouseMoveEvent(&event);else canvas.mouseReleaseEvent(&event);};
        for(int corner=0;corner<4;++corner){
            QVariantMap handle;for(const auto& value:canvas.selectionHandles()){const auto h=value.toMap();if(h["type"]=="resize"&&h["index"].toInt()==corner)handle=h;}QVERIFY(!handle.isEmpty());
            const auto fixed=text.corners[corner],moving=text.corners[(corner+2)%4];const auto worldTarget=fixed+(moving-fixed)*.7;
            const auto target=canvas.screenPoint({worldTarget.x,worldTarget.y});
            send(QEvent::MouseButtonPress,{handle["x"].toDouble(),handle["y"].toDouble()});send(QEvent::MouseMove,target);send(QEvent::MouseButtonRelease,target);
            const auto resized=controller.page()->texts[0];QVERIFY(length(resized.corners[corner]-fixed)<1e-6);QVERIFY(resized.boxWidthMm<text.boxWidthMm*.75);QCOMPARE(resized.fontSizePt,text.fontSizePt);QCOMPARE(resized.source,text.source);
            controller.undo();QCOMPARE(controller.page()->texts[0].corners,text.corners);controller.redo();QCOMPARE(controller.page()->texts[0].corners,resized.corners);controller.undo();
        }
        QVERIFY(controller.shutdown());
    }
    void imageQmlSelectionAndDrop(){
        QTemporaryDir directory;AppController controller(nullptr,directory.filePath("data"));controller.newDefault();
        const auto path=directory.filePath(QString::fromUtf8("imagem com espaço #1.png"));
        QImage image(64,48,QImage::Format_RGB32);image.fill(Qt::blue);QVERIFY(image.save(path));
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);
        engine.rootContext()->setContextProperty("App",&controller);
        engine.rootContext()->setContextProperty("testImageUrl",QUrl::fromLocalFile(path));
        engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        // FileDialog.selectedFiles and DropArea.urls expose lists of QML URL values.
        QQmlExpression selection(qmlContext(window),window,"var source = Qt.createQmlObject('import QtQml; QtObject { property list<url> files: [testImageUrl] }', window); pageLoader.item.insertImages(source.files)");
        selection.evaluate();QVERIFY2(!selection.hasError(),qPrintable(selection.error().toString()));
        QTRY_COMPARE(controller.page()->images.size(),std::size_t(1));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);
        const auto position=canvas->mapToScene({canvas->width()/2,canvas->height()/2}).toPoint();
        QMimeData mime;mime.setUrls({QUrl::fromLocalFile(path)});
        QDragEnterEvent enter(position,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QCoreApplication::sendEvent(window,&enter);QVERIFY(enter.isAccepted());
        QDropEvent drop(position,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QCoreApplication::sendEvent(window,&drop);QVERIFY(drop.isAccepted());
        QTRY_COMPARE(controller.page()->images.size(),std::size_t(2));
        QCOMPARE(canvas->tool(),QString("select"));QCOMPARE(canvas->selectedCount(),1);QCOMPARE(canvas->selectionName(),QString("Imagem"));
        controller.undo();QCOMPARE(controller.page()->images.size(),std::size_t(1));controller.redo();QCOMPARE(controller.page()->images.size(),std::size_t(2));
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void multipleImagesOnSelectedPage(){
        QTemporaryDir directory;AppController controller(nullptr,directory.filePath("data"));controller.newDefault();controller.addPage();
        QImage image(64,48,QImage::Format_RGB32);image.fill(QColor("#397ce0"));QVariantList urls;
        for(const auto& suffix:QStringList{"png","jpg","bmp"}){const auto path=directory.filePath("image."+suffix);QVERIFY(image.save(path));urls.append(QUrl::fromLocalFile(path));}
        InspectableCanvas canvas;canvas.setController(&controller);canvas.setTool("pen");
        controller.importImages(urls,{50,60});QTRY_COMPARE(controller.page()->images.size(),std::size_t(3));
        QCOMPARE(canvas.tool(),QString("select"));QCOMPARE(canvas.selectedCount(),3);QCOMPARE(canvas.selectionHandles().size(),5);
        controller.undo();QVERIFY(controller.page()->images.empty());controller.redo();QCOMPARE(controller.page()->images.size(),std::size_t(3));
        controller.selectPage(0);QVERIFY(controller.page()->images.empty());controller.selectPage(1);
        auto* mime=new QMimeData;mime->setUrls({urls[0].toUrl(),urls[1].toUrl()});QGuiApplication::clipboard()->setMimeData(mime);
        controller.pasteImage({80,80});QTRY_COMPARE(controller.page()->images.size(),std::size_t(5));controller.undo();QCOMPARE(controller.page()->images.size(),std::size_t(3));
        QGuiApplication::clipboard()->setText("Texto na segunda página");controller.pasteImage({80,100});QTRY_COMPARE(controller.page()->texts.size(),std::size_t(1));controller.selectPage(0);QVERIFY(controller.page()->texts.empty());
        QGuiApplication::clipboard()->clear();QVERIFY(controller.shutdown());
    }
    void themeDefaultAndIndependentGrid(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.setTheme("Dark");controller.newDefault();QCOMPARE(controller.pageColor(),QColor("#000000"));
        auto values=controller.background();values["color"]="#214f43";values["gridColor"]="#abcdef";values["opacity"]=0.7;values["thicknessMm"]=0.4;controller.setBackground(values);
        controller.applyBackgroundPreset("Milimetrado");QCOMPARE(controller.pageColor(),QColor("#214f43"));QCOMPARE(controller.background()["gridColor"].toString(),QString("#abcdef"));QCOMPARE(controller.background()["opacity"].toDouble(),0.7);QCOMPARE(controller.background()["thicknessMm"].toDouble(),0.4);QCOMPARE(controller.page()->backgroundStyle.gridType,GridType::Millimetric);
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));auto* background=window->findChild<QObject*>("backgroundOptions");QVERIFY(background);QVERIFY(QMetaObject::invokeMethod(background,"open"));QTRY_VERIFY(background->property("opened").toBool());
        int index=-1;const auto presets=controller.gridPresets();for(int i=0;i<presets.size();++i)if(presets[i].toMap()["name"]=="Isométrico")index=i;QVERIFY(index>=0);
        QVERIFY(QMetaObject::invokeMethod(background,"chooseGrid",Q_ARG(QVariant,index)));QCOMPARE(controller.pageColor(),QColor("#214f43"));QCOMPARE(controller.background()["gridColor"].toString(),QString("#abcdef"));QCOMPARE(controller.page()->backgroundStyle.gridType,GridType::Isometric);
        controller.setTheme("Light");QCOMPARE(controller.pageColor(),QColor("#214f43"));controller.newDefault();QCOMPARE(controller.pageColor(),QColor("#ffffff"));
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void pdfTextSelectionCopyAndHighlight(){
#ifdef SCALAR_HAVE_QT_PDF
        QTemporaryDir dir;
        const auto path=dir.filePath("selection.pdf");
        {
            QPdfWriter writer(path);writer.setResolution(72);writer.setPageSize(QPageSize(QPageSize::A4));
            QPainter painter(&writer);
            QFont font; font.setPixelSize(18);painter.setFont(font);
            painter.drawText(70,100,"Scalar document");
            painter.drawText(70,135,"Second line");
        }
        QPdfDocument document;
        QCOMPARE(document.load(path),QPdfDocument::Error::None);
        const auto lines=document.getAllText(0).bounds();
        QVERIFY(lines.size()>=2);
        AppController controller(nullptr,dir.filePath("data"));
        QQmlApplicationEngine engine;
        QSignalSpy warnings(&engine,&QQmlEngine::warnings);
        engine.rootContext()->setContextProperty("App",&controller);
        engine.load(QUrl("qrc:/qml/Main.qml"));
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        window->resize(1400,850);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        controller.inspectPdfFile(QUrl::fromLocalFile(path));
        QTRY_VERIFY(!controller.pdfBusy());
        controller.importPdfPages("1",1);
        QTRY_VERIFY(controller.active()&&!controller.busy());
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");
        QVERIFY(canvas);
        QTRY_VERIFY(canvas->isEnabled());
        QCOMPARE(canvas->tool(),QString("pen"));
        canvas->setTool("select");
        QCOMPARE(canvas->cursor().shape(),Qt::ArrowCursor);
        const auto screen=[&](QPointF p){return canvas->mapToScene(canvas->screenPoint(p*(25.4/72))).toPoint();};
        const auto a=lines.front().boundingRect(),b=lines.back().boundingRect();
        const auto start=screen({a.left()+1,a.center().y()}),end=screen({b.right()-1,b.center().y()});
        QTest::mouseMove(window,start);
        QCOMPARE(window->cursor().shape(),Qt::ArrowCursor);
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start);
        QTest::mouseMove(window,end);
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,end);
        QTRY_VERIFY(canvas->pdfTextSelected());
        QTRY_VERIFY(canvas->pdfSelectionRects().size()>=2);
        QTest::keyClick(window,Qt::Key_C,Qt::ControlModifier);
        QTRY_VERIFY(QGuiApplication::clipboard()->text().contains("Scalar"));
        QVERIFY(QGuiApplication::clipboard()->text().contains("Second"));
        const auto selectedText=QGuiApplication::clipboard()->text();
        auto* menu=window->findChild<QObject*>("selectionContextMenu");
        QVERIFY(menu);
        const auto runAction=[&](const char* name){
            QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,start);
            QTRY_VERIFY(menu->property("opened").toBool());
            auto* action=findVisualItem(window->contentItem(),name);
            QVERIFY(action&&action->isEnabled());
            QVERIFY(QMetaObject::invokeMethod(action,"clicked"));
            QTRY_VERIFY(!menu->property("visible").toBool());
        };
        const auto reselect=[&]{
            QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start);
            QTest::mouseMove(window,end);
            QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,end);
            QTRY_VERIFY(canvas->pdfTextSelected());
        };
        QGuiApplication::clipboard()->clear();
        runAction("contextCopySelectionButton");
        QCOMPARE(QGuiApplication::clipboard()->text(),selectedText);
        runAction("contextClearSelectionButton");
        QVERIFY(!canvas->pdfTextSelected());
        reselect();
        QGuiApplication::clipboard()->clear();
        runAction("contextCutSelectionButton");
        QCOMPARE(QGuiApplication::clipboard()->text(),selectedText);
        QVERIFY(!canvas->pdfTextSelected());
        QVERIFY(controller.page()->shapes.size()>=2);
        for(const auto& cover:controller.page()->shapes){
            QCOMPARE(cover.fillOpacity,1.);
            QCOMPARE(cover.fillColor(),0xffffffffu);
        }
        controller.undo();QVERIFY(controller.page()->shapes.empty());
        reselect();
        QTest::keyClick(window,Qt::Key_X,Qt::ControlModifier);
        QVERIFY(!canvas->pdfTextSelected());
        QVERIFY(controller.page()->shapes.size()>=2);
        controller.undo();QVERIFY(controller.page()->shapes.empty());
        reselect();
        auto* marker=findVisualItem(window->contentItem(),"markerToolButton");
        QVERIFY(marker);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,marker->mapToScene({marker->width()/2,marker->height()/2}).toPoint());
        QTRY_COMPARE(canvas->tool(),QString("marker"));
        auto* swatch=findVisualItem(window->contentItem(),"toolbarInkColor_2");
        QVERIFY(swatch&&swatch->isVisible());
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,swatch->mapToScene({swatch->width()/2,swatch->height()/2}).toPoint());
        QTRY_VERIFY(canvas->pdfHighlighted());
        const auto count=controller.page()->shapes.size();
        QCOMPARE(count,std::size_t(canvas->pdfSelectionRects().size()));
        QCOMPARE(controller.page()->shapes.front().fillOpacity,canvas->markerOpacity());
        QCOMPARE(controller.page()->shapes.front().fillColor(),(std::uint32_t(canvas->markerColor().rgb())<<8)|255u);
        const auto firstColor=controller.page()->shapes.front().fillColor();
        auto* alternate=findVisualItem(window->contentItem(),"toolbarInkColor_3");
        QVERIFY(alternate&&alternate->isVisible());
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,alternate->mapToScene({alternate->width()/2,alternate->height()/2}).toPoint());
        QCOMPARE(controller.page()->shapes.size(),count);
        QVERIFY(controller.page()->shapes.front().fillColor()!=firstColor);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,end+QPoint(0,65));
        QVERIFY(!canvas->pdfTextSelected());
        QCOMPARE(controller.page()->shapes.size(),count);
        QVERIFY(controller.page()->strokes.empty());
        controller.undo();QCOMPARE(controller.page()->shapes.front().fillColor(),firstColor);
        controller.undo();QVERIFY(controller.page()->shapes.empty());
        controller.redo();QCOMPARE(controller.page()->shapes.size(),count);
        QVERIFY(warnings.isEmpty());
        QVERIFY(controller.shutdown());
#endif
    }
    void continuousZoomLargePdf(){
        QTemporaryDir dir;
        const auto path=dir.filePath("large.pdf");
        {
            QPdfWriter writer(path);
            writer.setResolution(72);
            writer.setPageSize(QPageSize(QPageSize::A4));
            QPainter painter(&writer);
            for(int i=0;i<450;++i){
                if(i)QVERIFY(writer.newPage());
                for(int line=0;line<40;++line)
                    painter.drawText(20,25+line*18,QString("Scalar PDF  %1   /   %2").arg(i+1).arg(line+1));
            }
        }
        AppController controller(nullptr,dir.filePath("data"));
        QQmlApplicationEngine engine;
        QSignalSpy warnings(&engine,&QQmlEngine::warnings);
        engine.rootContext()->setContextProperty("App",&controller);
        engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        window->resize(1280,800);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        controller.inspectPdfFile(QUrl::fromLocalFile(path));
        QTRY_VERIFY(!controller.pdfBusy());
        auto* dialog=window->findChild<QObject*>("importPdfDialog");
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        auto* confirm=findVisualItem(window->contentItem(),"confirmPdfImport");
        QVERIFY(confirm && confirm->isVisible());
        QVERIFY(QMetaObject::invokeMethod(confirm,"clicked"));
        auto* progress=findVisualItem(window->contentItem(),"pdfImportProgress");
        QVERIFY(progress && progress->isVisible());
        QCOMPARE(controller.pageCount(),0);
        QTRY_COMPARE(controller.pageCount(),450);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        auto* view=findVisualItem(window->contentItem(),"arrangedPages");
        QVERIFY(view);
        QTRY_VERIFY(view->isVisible());
        QTRY_VERIFY(view->property("contentHeight").toReal()>view->height()*350);
        QVERIFY(!findVisualItem(window->contentItem(),"arrangedPagesButton"));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");
        QVERIFY(canvas && canvas->isEnabled());
        QTRY_VERIFY(findVisualItem(view,"readingImage_1"));
        QTRY_VERIFY(!window->findChild<QObject*>("importPdfDialog")->property("visible").toBool());
        controller.selectPage(225);
        canvas->fitPage();
        auto* toolbar=findVisualItem(window->contentItem(),"floatingToolbar");
        QVERIFY(toolbar && toolbar->isVisible());
        QTest::qWait(200);
        const auto center=view->mapToScene({view->width()/2,view->height()/2});
        QTest::mouseMove(window,center.toPoint());
        QTest::keyPress(window,Qt::Key_H);
        QCOMPARE(window->cursor().shape(),Qt::OpenHandCursor);
        QCOMPARE(toolbar->property("activeTool").toString(),QString("hand"));
        const auto startY=view->property("contentY").toReal();
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,center.toPoint());
        for(int step=1;step<=5;++step)
            QTest::mouseMove(window,center.toPoint()+QPoint(0,step*12),15);
        QTRY_VERIFY(view->property("contentY").toReal()<startY);
        QCOMPARE(window->cursor().shape(),Qt::ClosedHandCursor);
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,center.toPoint()+QPoint(0,60));
        QCOMPARE(window->cursor().shape(),Qt::OpenHandCursor);
        QTest::keyRelease(window,Qt::Key_H);
        QCOMPARE(toolbar->property("activeTool").toString(),QString("pen"));
        QCOMPARE(window->cursor().shape(),Qt::BitmapCursor);
        canvas->setTool("eraser");
        QTest::mouseMove(window,center.toPoint());
        QCOMPARE(window->cursor().shape(),Qt::PointingHandCursor);
        QTest::keyPress(window,Qt::Key_H);
        QCOMPARE(window->cursor().shape(),Qt::OpenHandCursor);
        QTest::keyRelease(window,Qt::Key_H);
        QCOMPARE(window->cursor().shape(),Qt::PointingHandCursor);
        canvas->setTool("pen");
        canvas->alignPageToViewport({200,140},900);
        auto previewSize=[&]{
            const auto* item=findVisualItem(view,"readingImage_224");
            return item?item->property("image").value<QImage>().height():0;
        };
        QTRY_VERIFY(previewSize()>1200);
        const auto initialHeight=view->property("contentHeight").toReal();
        const auto initialPosition=view->property("contentY").toReal();
        QSignalSpy frames(window,&QQuickWindow::frameSwapped);
        QList<qint64> durations;
        QList<qint64> frameTimes;
        QElapsedTimer timer;
        for(int i=0;i<32;++i){
            QWheelEvent wheel(center,window->mapToGlobal(center),{},QPoint(0,i<16?120:-120),
                              Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
            timer.start();
            frames.clear();
            QCoreApplication::sendEvent(window,&wheel);
            durations.append(timer.nsecsElapsed()/1000);
            if(frames.isEmpty())QVERIFY(frames.wait(3000));
            frameTimes.append(timer.nsecsElapsed()/1000);
            if(i==15)QVERIFY(view->property("contentHeight").toReal()>initialHeight*2);
        }
        std::sort(durations.begin(),durations.end());
        qInfo()<<"450 page PDF zoom event (us), median / p95 / worst"
               <<durations[16]<<durations[30]<<durations.last();
        std::sort(frameTimes.begin(),frameTimes.end());
        qInfo()<<"450 page PDF zoom to frame swap (us), median / p95 / worst"
               <<frameTimes[16]<<frameTimes[30]<<frameTimes.last();
        QVERIFY(std::abs(view->property("contentY").toReal()-initialPosition)<2);
        QVERIFY(std::abs(view->property("contentHeight").toReal()-initialHeight)<1);
        QVERIFY(view->property("instantiatedPages").toInt()<=6);
        QTRY_VERIFY(findVisualItem(view,"readingImage_224"));
        auto* marker=findVisualItem(toolbar,"markerToolButton");
        QVERIFY(marker && marker->isVisible());
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,marker->mapToScene({marker->width()/2,marker->height()/2}).toPoint());
        QTRY_VERIFY(view->isVisible() && !view->property("interactive").toBool());
        QCOMPARE(controller.currentPage(),225);
        QCOMPARE(canvas->tool(),QString("marker"));
        QVERIFY(canvas->setZoom(.15));
        QTRY_VERIFY(findVisualItem(view,"readingImage_224"));
        QTRY_VERIFY(findVisualItem(view,"readingImage_226"));
        auto* previous=findVisualItem(view,"arrangedPage_224");
        auto* next=findVisualItem(view,"arrangedPage_226");
        QVERIFY(previous && next);
        const auto top=canvas->mapToScene(canvas->screenPoint({0,0}));
        const auto bottom=canvas->mapToScene(canvas->screenPoint({0,controller.pageHeight()}));
        QVERIFY(std::abs(previous->mapToScene({0,previous->height()}).y()-top.y()+12)<1);
        QVERIFY(std::abs(next->mapToScene({0,0}).y()-bottom.y()-12)<1);
        const auto nextOrigin=next->mapToScene({0,0});
        const auto target=next->mapToScene({next->width()/2,25}).toPoint();
        QVERIFY(QRect(QPoint(),window->size()).contains(target));
        QVERIFY(!toolbar->contains(toolbar->mapFromScene(target)));
        QTest::mouseMove(window,target);
        QTRY_COMPARE(window->cursor().shape(),Qt::BitmapCursor);
        const auto inkCursor=window->cursor().pixmap().cacheKey();
        QTest::keyPress(window,Qt::Key_H);
        QCOMPARE(canvas->tool(),QString("hand"));
        QCOMPARE(window->cursor().shape(),Qt::OpenHandCursor);
        QTest::keyRelease(window,Qt::Key_H);
        QCOMPARE(window->cursor().pixmap().cacheKey(),inkCursor);
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,target);
        QCOMPARE(controller.currentPage(),226);
        QVERIFY(!controller.pdfImage().isNull());
        QVERIFY(!controller.pdfPageRendering());
        QTest::mouseMove(window,target+QPoint(20,10));
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,target+QPoint(25,10));
        QCOMPARE(controller.page()->strokes.size(),1u);
        QVERIFY(controller.page()->strokes.front().marker);
        controller.undo();
        QVERIFY(QLineF(nextOrigin,canvas->mapToScene(canvas->screenPoint({0,0}))).length()<1);
        for(int i=0;i<500;++i){
            StrokeObject ink;
            ink.id=newId();
            ink.marker=i%20==0;
            ink.style.rgba=ink.marker?0xffcc0066:0x112233ff;
            for(int j=0;j<80;++j)
                ink.samples.push_back({{10.+(i%10)*19+j*.2,10.+(i/10)*5+std::sin(j*.4)},1});
            controller.addStroke(std::move(ink));
        }
        canvas->fitPage();
        QTest::qWait(300);
        const auto before=canvas->screenPoint({0,0});
        for(auto modifier:{Qt::ControlModifier,Qt::NoModifier}){
            frameTimes.clear();
            for(int i=0;i<32;++i){
                QWheelEvent wheel(center,window->mapToGlobal(center),{},QPoint(0,i<16?120:-120),
                                  Qt::NoButton,modifier,Qt::NoScrollPhase,false);
                frames.clear();
                timer.start();
                QCoreApplication::sendEvent(window,&wheel);
                if(frames.isEmpty())QVERIFY(frames.wait(3000));
                frameTimes.append(timer.nsecsElapsed()/1000);
                if(i==15)QVERIFY(QLineF(before,canvas->screenPoint({0,0})).length()>100);
            }
            std::sort(frameTimes.begin(),frameTimes.end());
            qInfo()<<(modifier==Qt::ControlModifier?"annotated scroll":"annotated zoom")
                   <<"to frame swap (us), median / p95 / worst"<<frameTimes[16]<<frameTimes[30]<<frameTimes.last();
            QVERIFY(QLineF(before,canvas->screenPoint({0,0})).length()<1);
            QCOMPARE(controller.page()->strokes.size(),500u);
        }
        canvas->setTool("pen");
        QVERIFY(canvas->setZoom(.15));
        QTRY_VERIFY(findVisualItem(view,"readingImage_225"));
        auto* above=findVisualItem(view,"arrangedPage_225");
        QVERIFY(above);
        const auto tip=above->mapToScene({above->width()/2,above->height()*.75});
        QPointingDevice pen("PDF stylus",955,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,
                            QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,1);
        auto sendPen=[&](QEvent::Type type,QPointF position,double pressure){
            QTabletEvent event(type,&pen,position,window->mapToGlobal(position),pressure,0,0,0,0,0,Qt::NoModifier,
                               type==QEvent::TabletMove?Qt::NoButton:Qt::LeftButton,pressure?Qt::LeftButton:Qt::NoButton);
            QCoreApplication::sendEvent(window,&event);
        };
        sendPen(QEvent::TabletPress,tip,.5);
        QCOMPARE(controller.currentPage(),225);
        QVERIFY(!controller.pdfImage().isNull());
        QVERIFY(!controller.pdfPageRendering());
        sendPen(QEvent::TabletMove,tip+QPointF(12,6),.8);
        sendPen(QEvent::TabletRelease,tip+QPointF(24,12),0);
        QCOMPARE(controller.page()->strokes.size(),1u);
        QVERIFY(!controller.page()->strokes.front().marker);
        QCOMPARE(window->cursor().shape(),Qt::BitmapCursor);
        QVERIFY(warnings.isEmpty());
        QVERIFY(controller.shutdown());
    }
    void pagesAndPdfImportDialog(){
        QTemporaryDir directory;const auto path=directory.filePath("lesson.pdf");
        {QPdfWriter writer(path);writer.setResolution(72);writer.setPageSize(QPageSize(QPageSize::A4));QPainter painter(&writer);painter.fillRect(QRect(50,50,120,100),Qt::blue);writer.setPageSize(QPageSize(QPageSize::Letter));QVERIFY(writer.newPage());painter.fillRect(QRect(50,50,120,100),Qt::red);}
        AppController controller(nullptr,directory.filePath("data"));QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));controller.inspectPdfFile(QUrl::fromLocalFile(path));
        auto* dialog=window->findChild<QObject*>("importPdfDialog");QVERIFY(dialog);QTRY_VERIFY(dialog->property("opened").toBool());QTRY_VERIFY(!controller.pdfBusy());QCOMPARE(controller.pdfPageCount(),2);
        auto* arrangement=findVisualItem(window->contentItem(),"pdfPageArrangement");QVERIFY(arrangement);QVERIFY(arrangement->setProperty("currentIndex",1));
        QDir().mkpath("screenshots");QVERIFY(window->grabWindow().save("screenshots/milestone4-pdf-dialog.png"));
        auto* confirm=findVisualItem(window->contentItem(),"confirmPdfImport");QVERIFY(confirm);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,confirm->mapToScene(QPointF(confirm->width()/2,confirm->height()/2)).toPoint());
        QTRY_COMPARE(controller.pageCount(),2);QTRY_VERIFY(!dialog->property("visible").toBool());
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);QTRY_VERIFY(!controller.pdfImage().isNull());
        QTRY_VERIFY(!controller.pages()[0].toMap()["thumbnail"].toString().isEmpty());QTRY_VERIFY(!controller.busy());
        QCOMPARE(controller.pageArrangement(),2);
        auto* arrangedPages=findVisualItem(window->contentItem(),"arrangedPages");QVERIFY(arrangedPages);
        QTRY_VERIFY(arrangedPages->isVisible());QCOMPARE(arrangedPages->property("orientation").toInt(),int(Qt::Horizontal));
        controller.setPageArrangement(1);QTRY_COMPARE(arrangedPages->property("orientation").toInt(),int(Qt::Vertical));
        QVERIFY(!findVisualItem(window->contentItem(),"arrangedPagesButton"));
        QVERIFY(canvas->isEnabled());
        QVERIFY(arrangedPages->property("contentHeight").toDouble()>arrangedPages->height());
        QTRY_VERIFY(findVisualItem(arrangedPages,"readingImage_1"));
        auto* next=findVisualItem(window->contentItem(),"nextPageButton");
        auto* previous=findVisualItem(window->contentItem(),"previousPageButton");
        QVERIFY(next&&previous);
        QVERIFY(QMetaObject::invokeMethod(next,"clicked"));
        QTRY_COMPARE(controller.currentPage(),1);
        QTRY_VERIFY(findVisualItem(arrangedPages,"readingImage_0"));
        QVERIFY(QMetaObject::invokeMethod(previous,"clicked"));
        QTRY_COMPARE(controller.currentPage(),0);
        QTRY_VERIFY(!controller.pdfImage().isNull());
        const auto insideBlue=[&]{return canvas->mapToScene(canvas->screenPoint({controller.pageWidth()*.2,controller.pageHeight()*.13}));};
        const auto pixel=[&]{
            const auto snapshot=window->grabWindow();
            return snapshot.pixelColor((insideBlue()*(double(snapshot.width())/window->width())).toPoint());
        };
        QTRY_VERIFY(pixel().blue()>200 && pixel().red()<60);
        const auto pointBeforeZoom=insideBlue();
        const auto zoomBefore=canvas->zoom();
        QWheelEvent zoom(pointBeforeZoom,window->mapToGlobal(pointBeforeZoom),{},QPoint(0,120),
                         Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QCoreApplication::sendEvent(window,&zoom);
        QVERIFY(canvas->zoom()>zoomBefore);
        QVERIFY(QLineF(insideBlue(),pointBeforeZoom).length()<2);
        QTRY_VERIFY(arrangedPages->isVisible() && !arrangedPages->property("interactive").toBool());QTRY_VERIFY(canvas->isEnabled());
        controller.duplicatePage();QCOMPARE(controller.pageCount(),3);QCOMPARE(controller.currentPage(),2);controller.addPage();QCOMPARE(controller.pageCount(),4);QVERIFY(!controller.page()->pdf);
        auto* open=findVisualItem(window->contentItem(),"pageCounterButton");QVERIFY(open);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,open->mapToScene(QPointF(open->width()/2,open->height()/2)).toPoint());auto* panel=window->findChild<QObject*>("pagesPanel");QVERIFY(panel);QTRY_VERIFY(panel->property("opened").toBool());QVERIFY(!canvas->isEnabled());
        QTRY_VERIFY(!controller.pages()[3].toMap()["thumbnail"].toString().isEmpty());QTRY_VERIFY(!controller.busy());QTest::qWait(200);QVERIFY(window->grabWindow().save("screenshots/milestone4-pages.png"));
        auto* thumbnail=findVisualItem(window->contentItem(),"pageThumbnail_1");QVERIFY(thumbnail);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,thumbnail->mapToScene(QPointF(thumbnail->width()/2,thumbnail->height()/2)).toPoint());QCOMPARE(controller.currentPage(),1);QVERIFY(std::abs(controller.pageWidth()-215.9)<0.4);
        QVERIFY(QMetaObject::invokeMethod(panel,"close"));QTRY_VERIFY(!panel->property("visible").toBool());QTest::keyClick(window,Qt::Key_PageUp,Qt::ControlModifier);QCOMPARE(controller.currentPage(),0);QTRY_VERIFY(!controller.pdfImage().isNull());
        const auto sourceBytes=*controller.page()->pdf->data;QSignalSpy request(&controller,&AppController::pdfImportRequested);
        QMimeData mime;mime.setUrls({QUrl::fromLocalFile(path)});const auto point=canvas->mapToScene(QPointF(260,200)).toPoint();QDragEnterEvent enter(point,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QCoreApplication::sendEvent(window,&enter);QDropEvent drop(QPointF(point),Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QCoreApplication::sendEvent(window,&drop);
        QTRY_COMPARE(request.size(),1);QTRY_VERIFY(!controller.pdfBusy());QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(QMetaObject::invokeMethod(dialog,"close"));QTRY_VERIFY(!dialog->property("visible").toBool());QCOMPARE(*controller.page()->pdf->data,sourceBytes);
        window->resize(520,640);QVERIFY(QMetaObject::invokeMethod(panel,"open"));QTRY_VERIFY(panel->property("opened").toBool());QTest::qWait(200);QVERIFY(window->grabWindow().save("screenshots/milestone4-pages-small.png"));
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void penPaletteShortcutsCustomColorAndIndicator(){
        QTemporaryDir directory;
        const QColor custom("#db7b28");
        {
            AppController controller(nullptr,directory.path());controller.newDefault();
            QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
            QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
            auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);QTRY_VERIFY(!controller.busy());
            auto* pen=window->findChild<QObject*>("penOptions");QVERIFY(pen);QVERIFY(!pen->property("visible").toBool());
            auto* palette=findVisualItem(window->contentItem(),"toolOptionsBar");QVERIFY(palette);
            std::vector<QColor> colors;
            for(int i=0;i<7;++i){
                auto* swatch=findVisualItem(palette,"toolbarInkColor_"+QString::number(i));QVERIFY(swatch);
                colors.push_back(swatch->property("swatch").value<QColor>());
            }
            QVERIFY(palette->mapToScene({0,palette->height()}).y()<=canvas->mapToScene({0,0}).y());
            // The shortcuts work independently of the compact color submenu.
            QTest::keyClick(window,Qt::Key_3);QCOMPARE(canvas->penColor(),colors[2]);
            auto* customButton=findVisualItem(window->contentItem(),"toolbarCustomColor");QVERIFY(customButton);QVERIFY(QMetaObject::invokeMethod(customButton,"clicked"));
            auto* dialog=window->findChild<QObject*>("penColorDialog");QVERIFY(dialog);QTRY_VERIFY(dialog->property("opened").toBool());
            QVERIFY(QMetaObject::invokeMethod(dialog,"load",Q_ARG(QVariant,custom.name())));
            auto* confirm=findVisualItem(window->contentItem(),"confirmCustomColor");QVERIFY(confirm);QVERIFY(QMetaObject::invokeMethod(confirm,"clicked"));QTRY_VERIFY(!dialog->property("visible").toBool());
            QCOMPARE(controller.customPenColor(),custom);QCOMPARE(canvas->penColor(),custom);
            auto* stored=findVisualItem(palette,"toolbarInkColor_6");QVERIFY(stored);QCOMPARE(stored->property("swatch").value<QColor>(),custom);
            QVERIFY(!pen->property("visible").toBool());canvas->forceActiveFocus();
            auto* indicator=findVisualItem(window->contentItem(),"penColorIndicator");auto* icon=findVisualItem(window->contentItem(),"penToolIcon");QVERIFY(indicator);QVERIFY(icon);
            QVERIFY(icon->mapToScene({0,icon->height()}).y()<=indicator->mapToScene({0,0}).y());
            QCOMPARE(icon->mapToScene({icon->width()/2,0}).x(),indicator->mapToScene({indicator->width()/2,0}).x());
            for(int i=0;i<7;++i){QTest::keyClick(window,static_cast<Qt::Key>(Qt::Key_1+i));QCOMPARE(canvas->penColor(),i==6?custom:colors[i]);QCOMPARE(indicator->property("color").value<QColor>(),canvas->penColor());}
            auto* markerIndicator=findVisualItem(window->contentItem(),"markerColorIndicator");auto* markerIcon=findVisualItem(window->contentItem(),"markerToolIcon");QVERIFY(markerIndicator);QVERIFY(markerIcon);
            QCOMPARE(indicator->height(),7.);QCOMPARE(markerIndicator->height(),indicator->height());
            QCOMPARE(indicator->mapToScene({0,0}).y(),markerIndicator->mapToScene({0,0}).y());
            QVERIFY(markerIcon->mapToScene({0,markerIcon->height()}).y()<=markerIndicator->mapToScene({0,0}).y());
            canvas->setTool("marker");
            for(int i=0;i<7;++i){QTest::keyClick(window,static_cast<Qt::Key>(Qt::Key_1+i));QCOMPARE(canvas->markerColor(),i==6?controller.customMarkerColor():colors[i]);QCOMPARE(canvas->penColor(),custom);QCOMPARE(markerIndicator->property("color").value<QColor>(),canvas->markerColor());QCOMPARE(indicator->property("color").value<QColor>(),custom);}
            QVERIFY(!pen->property("visible").toBool());
            QVERIFY(QMetaObject::invokeMethod(customButton,"clicked"));QTRY_VERIFY(dialog->property("opened").toBool());
            QVERIFY(QMetaObject::invokeMethod(dialog,"load",Q_ARG(QVariant,QString("#3cb579"))));QCOMPARE(canvas->penColor(),custom);
            QVERIFY(QMetaObject::invokeMethod(confirm,"clicked"));QTRY_VERIFY(!dialog->property("visible").toBool());
            QCOMPARE(controller.customMarkerColor(),QColor("#3cb579"));QCOMPARE(controller.customPenColor(),custom);QCOMPARE(canvas->markerColor(),QColor("#3cb579"));
            QVERIFY(!pen->property("visible").toBool());canvas->forceActiveFocus();
            QTest::keyClick(window,Qt::Key_1);QTest::keyClick(window,Qt::Key_7);QCOMPARE(canvas->markerColor(),QColor("#3cb579"));QCOMPARE(canvas->penColor(),custom);
            canvas->setTool("pen");QTest::keyClick(window,Qt::Key_2);QCOMPARE(canvas->penColor(),colors[1]);QCOMPARE(canvas->markerColor(),QColor("#3cb579"));QTest::keyClick(window,Qt::Key_7);
            QDir().mkpath("screenshots");QVERIFY(window->grabWindow().save("screenshots/independent-ink-indicators.png"));
            controller.addPage();QTest::keyClick(window,Qt::Key_2);QTest::keyClick(window,Qt::Key_7);QCOMPARE(canvas->penColor(),custom);
            canvas->setTool("text");QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,canvas->mapToScene({400,220}).toPoint());
            auto* source=findVisualItem(window->contentItem(),"textSource");QVERIFY(source);QTRY_VERIFY(source->hasActiveFocus());
            for(const char digit:std::string("1234567"))QTest::keyClick(window,digit);QCOMPARE(source->property("text").toString(),QString("1234567"));QCOMPARE(canvas->penColor(),custom);QTest::keyClick(window,Qt::Key_Escape);
            auto* zoomArea=findVisualItem(window->contentItem(),"zoomValueArea");QVERIFY(zoomArea);
            QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,zoomArea->mapToScene({zoomArea->width()/2,zoomArea->height()/2}).toPoint());
            auto* zoomInput=findVisualItem(window->contentItem(),"zoomValueInput");QVERIFY(zoomInput);QTRY_VERIFY(zoomInput->hasActiveFocus());
            QTest::keyClick(window,Qt::Key_5);QCOMPARE(zoomInput->property("text").toString(),QString("5"));QCOMPARE(canvas->penColor(),custom);QTest::keyClick(window,Qt::Key_Escape);
            // Cancelling a preview must preserve the saved custom swatch.
            QVERIFY(!pen->property("visible").toBool());
            QVERIFY(QMetaObject::invokeMethod(customButton,"clicked"));QTRY_VERIFY(dialog->property("opened").toBool());
            QVERIFY(QMetaObject::invokeMethod(dialog,"load",Q_ARG(QVariant,QString("#abcdef"))));
            QTest::keyClick(window,Qt::Key_1);QCOMPARE(canvas->penColor().name(),QString("#abcdef"));
            QVERIFY(QMetaObject::invokeMethod(dialog,"close"));QTRY_VERIFY(!dialog->property("visible").toBool());QCOMPARE(controller.customPenColor(),custom);QCOMPARE(canvas->penColor(),custom);
            QDir().mkpath("screenshots");QVERIFY(window->grabWindow().save("screenshots/pen-compact-numbered.png"));
            QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
        }
        AppController reopened(nullptr,directory.path());QCOMPARE(reopened.customPenColor(),custom);QCOMPARE(reopened.customMarkerColor(),QColor("#3cb579"));QVERIFY(reopened.shutdown());
    }
    void pdfImportAdaptsSelectedPaletteInks(){
        QTemporaryDir directory;const auto path=directory.filePath("white.pdf");
        {QPdfWriter writer(path);writer.setResolution(72);QPainter painter(&writer);painter.fillRect(QRect(0,0,600,800),Qt::white);}
        AppController controller(nullptr,directory.filePath("data"));controller.setTheme("Dark");controller.newDefault();
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);
        engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(window);QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");auto* pen=window->findChild<QObject*>("penOptions");QVERIFY(canvas);QVERIFY(pen);
        QCOMPARE(canvas->penColor(),QColor("#f4f4f5"));
        canvas->setTool("marker");QVERIFY(QMetaObject::invokeMethod(pen,"pickColor",Q_ARG(QVariant,2)));const auto darkMarker=canvas->markerColor();
        canvas->setTool("pen");
        controller.inspectPdfFile(QUrl::fromLocalFile(path));QTRY_VERIFY(!controller.pdfBusy());QCOMPARE(controller.pdfPageCount(),1);
        controller.importPdfPages("1");QTRY_VERIFY(controller.page()&&controller.page()->pdf);QTRY_VERIFY(!controller.pdfBusy());
        QCOMPARE(controller.pageColor(),QColor("#ffffff"));QTRY_COMPARE(canvas->penColor(),QColor("#18181b"));
        QVERIFY(canvas->markerColor().lightnessF()<darkMarker.lightnessF());
        const auto lightMarker=canvas->markerColor();
        controller.selectPage(0);QTRY_COMPARE(canvas->penColor(),QColor("#f4f4f5"));QTRY_COMPARE(canvas->markerColor(),darkMarker);
        controller.selectPage(1);QTRY_COMPARE(canvas->penColor(),QColor("#18181b"));QTRY_COMPARE(canvas->markerColor(),lightMarker);
        const QColor custom("#d17b2a");controller.setCustomPenColor(custom);canvas->setPenColor(custom);
        controller.selectPage(0);QCOMPARE(canvas->penColor(),custom);
        const QColor customMarker("#deab4c");controller.setCustomMarkerColor(customMarker);canvas->setMarkerColor(customMarker);
        controller.selectPage(1);QCOMPARE(canvas->markerColor(),customMarker);
        // The canvas's initial light-page ink predates the neutral swatch.
        canvas->setPenColor(QColor("#263345"));controller.selectPage(0);QTRY_COMPARE(canvas->penColor(),QColor("#f4f4f5"));
        QCOMPARE(warnings.size(),0);QVERIFY(controller.shutdown());
    }
    void liveBackgroundAndAdaptivePenColors(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);
        auto* pen=window->findChild<QObject*>("penOptions");QVERIFY(pen);QVERIFY(!pen->property("visible").toBool());
        auto* palette=findVisualItem(window->contentItem(),"toolOptionsBar");QVERIFY(palette);
        auto* blue=findVisualItem(palette,"toolbarInkColor_2");QVERIFY(blue);const auto lightInk=blue->property("swatch").value<QColor>();
        QVERIFY(!pen->property("visible").toBool());
        auto* background=window->findChild<QObject*>("backgroundOptions");QVERIFY(background);QVERIFY(QMetaObject::invokeMethod(background,"open"));QTRY_VERIFY(background->property("opened").toBool());
        auto* black=findVisualItem(window->contentItem(),"backgroundColor_9");QVERIFY(black);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,black->mapToScene(QPointF(black->width()/2,black->height()/2)).toPoint());
        QCOMPARE(controller.pageColor(),QColor("#000000"));QVERIFY(background->property("visible").toBool());controller.undo();QCOMPARE(controller.pageColor(),QColor("#ffffff"));controller.redo();QCOMPARE(controller.pageColor(),QColor("#000000"));
        auto* custom=findVisualItem(window->contentItem(),"customBackgroundColorButton");QVERIFY(custom);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,custom->mapToScene(QPointF(custom->width()/2,custom->height()/2)).toPoint());
        auto* color=window->findChild<QObject*>("backgroundColorDialog");QVERIFY(color);QTRY_VERIFY(color->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(color,"load",Q_ARG(QVariant,QString("#abcdef"))));QCOMPARE(controller.pageColor(),QColor("#abcdef"));
        QVERIFY(QMetaObject::invokeMethod(color,"close"));QTRY_VERIFY(!color->property("visible").toBool());QCOMPARE(controller.pageColor(),QColor("#000000"));
        QVERIFY(QMetaObject::invokeMethod(background,"close"));QTRY_VERIFY(!background->property("visible").toBool());
        QVERIFY(!pen->property("visible").toBool());
        blue=findVisualItem(palette,"toolbarInkColor_2");QVERIFY(blue);const auto darkInk=blue->property("swatch").value<QColor>();QVERIFY(darkInk.lightnessF()>lightInk.lightnessF());QVERIFY(std::abs(darkInk.hslHueF()-lightInk.hslHueF())<0.01);QVERIFY(std::abs(darkInk.hslSaturationF()-lightInk.hslSaturationF())<0.01);
        QDir().mkpath("screenshots");QVERIFY(window->grabWindow().save("screenshots/pen-adaptive-dark-page.png"));
        auto* customPen=findVisualItem(window->contentItem(),"toolbarCustomColor");QVERIFY(customPen);const auto previous=canvas->penColor();QVERIFY(QMetaObject::invokeMethod(customPen,"clicked"));
        auto* penColor=window->findChild<QObject*>("penColorDialog");QVERIFY(penColor);QTRY_VERIFY(penColor->property("opened").toBool());QVERIFY(!canvas->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(penColor,"load",Q_ARG(QVariant,QString("#ff8800"))));QCOMPARE(canvas->penColor().name(),QString("#ff8800"));
        auto* plane=findVisualItem(window->contentItem(),"colorSaturationPlane");QVERIFY(plane);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,plane->mapToScene(QPointF(plane->width()/2,plane->height()/2)).toPoint());QVERIFY(canvas->penColor()!=QColor("#ff8800"));
        QVERIFY(QMetaObject::invokeMethod(penColor,"load",Q_ARG(QVariant,QString("#ff8800"))));
        QVERIFY(QMetaObject::invokeMethod(penColor,"setRgb",Q_ARG(QVariant,2),Q_ARG(QVariant,255)));QCOMPARE(canvas->penColor().name(),QString("#ff88ff"));
        QTest::qWait(200);QVERIFY(window->grabWindow().save("screenshots/color-picker-complete.png"));
        window->resize(520,640);QTest::qWait(200);QVERIFY(penColor->property("height").toDouble()<=window->height()-32);QVERIFY(window->grabWindow().save("screenshots/color-picker-small.png"));
        QVERIFY(QMetaObject::invokeMethod(penColor,"close"));QTRY_VERIFY(!penColor->property("visible").toBool());QCOMPARE(canvas->penColor(),previous);
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void resizePreservesViewportCenter(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QQmlApplicationEngine engine;engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);canvas->fitPage();
        const auto center=canvas->viewportCenter();const double zoom=canvas->zoom();
        QVERIFY(QLineF(center,QPointF(controller.pageWidth()/2,controller.pageHeight()/2)).length()<1e-8);
        window->resize(1920,1080);QTRY_COMPARE(int(canvas->width()),1920);
        QVERIFY(QLineF(center,canvas->viewportCenter()).length()<1e-8);QCOMPARE(canvas->zoom(),zoom);
        canvas->zoomBy(1.6);canvas->setTool("hand");
        const auto start=canvas->mapToScene(QPointF(400,300)).toPoint();
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start);QTest::mouseMove(window,start+QPoint(80,45));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,start+QPoint(80,45));
        const auto panned=canvas->viewportCenter();const auto pannedZoom=canvas->zoom();QVERIFY(QLineF(center,panned).length()>1);
        window->resize(800,600);QTRY_COMPARE(int(canvas->width()),800);
        QVERIFY(QLineF(panned,canvas->viewportCenter()).length()<1e-8);QCOMPARE(canvas->zoom(),pannedZoom);
        window->resize(1920,1080);QTRY_COMPARE(int(canvas->width()),1920);
        QVERIFY(QLineF(panned,canvas->viewportCenter()).length()<1e-8);QCOMPARE(canvas->zoom(),pannedZoom);
        QVERIFY(controller.shutdown());
    }
    void shakyHoldAndConnectedLines(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QQmlApplicationEngine engine;engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);const auto origin=canvas->mapToScene(QPointF(420,240)).toPoint();
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,origin);for(int i=1;i<=30;++i)QTest::mouseMove(window,origin+QPoint(i*4,0));
        for(const auto& point:std::array<QPoint,4>{QPoint(118,6),QPoint(123,-4),QPoint(119,5),QPoint(121,2)})QTest::mouseMove(window,origin+point);
        QTRY_VERIFY_WITH_TIMEOUT(canvas->interactionHint().contains("reconhecid"),2000);
        QTest::mouseMove(window,origin+QPoint(150,40));
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,origin+QPoint(150,40));QCOMPARE(controller.page()->shapes[0].kind,ShapeKind::Line);
        const auto fixedOrigin=controller.page()->shapes[0].vertices[0];
        controller.undo();QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        QVERIFY(length(fixedOrigin-controller.page()->strokes[0].samples.front().position)<1e-8);
        controller.undo();QVERIFY(controller.page()->shapes.empty());
        for(const auto& vertices:std::vector<std::vector<Point>>{{{30,30},{90,30}},{{90.5,30.8},{90,80}},{{90,80},{30,80}},{{30,79.5},{30.8,30.5}}}){ShapeObject line;line.id=newId();line.kind=ShapeKind::Line;line.vertices=vertices;controller.addShape(line);}
        QTRY_COMPARE(controller.page()->shapes.size(),std::size_t(1));QCOMPARE(controller.page()->shapes[0].kind,ShapeKind::Polygon);QVERIFY(controller.page()->shapes[0].fillOpacity>0);
        controller.undo();QCOMPARE(controller.page()->shapes.size(),std::size_t(4));for(const auto& shape:controller.page()->shapes)QCOMPARE(shape.kind,ShapeKind::Line);controller.redo();QCOMPARE(controller.page()->shapes.size(),std::size_t(1));QVERIFY(controller.shutdown());
    }
    void folderTrashMovesAndRestoresWholeTree(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());
        const auto folder=controller.saveFolder({},"Pasta","#268fb5");const auto child=controller.saveFolder({},"Subpasta","#3ca889",folder);
        QStringList paths;
        for(const auto& target:QStringList{folder,child}){controller.newDefault();QTRY_VERIFY(!controller.dirty());controller.home();QTRY_VERIFY(!controller.active());const auto project=controller.recentProjects().first().toMap();paths.append(project["path"].toString());QVERIFY(controller.moveProjectToFolder(project["id"].toString(),target));}
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* dialog=window->findChild<QObject*>("deleteFolderDialog");QVERIFY(dialog);QVariant entry;for(const auto& f:controller.folders())if(f.toMap()["id"]==folder)entry=f;
        auto* card=findVisualItem(window->contentItem(),"folderCard_"+folder);QVERIFY(card);QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,card->mapToScene({card->width()/2,card->height()/2}).toPoint());
        auto* context=window->findChild<QObject*>("folderContextMenu");QVERIFY(context);QTRY_VERIFY(context->property("opened").toBool());
        auto* edit=findVisualItem(window->contentItem(),"contextEditFolderButton");QVERIFY(edit);QVERIFY(QMetaObject::invokeMethod(edit,"clicked"));auto* editor=window->findChild<QObject*>("folderDialog");QVERIFY(editor);QTRY_VERIFY(editor->property("opened").toBool());QVERIFY(!findVisualItem(window->contentItem(),"deleteFolderButton"));
        auto* picker=findVisualItem(window->contentItem(),"folderColorPicker");QVERIFY(picker);auto* last=findVisualItem(picker,"paletteColor_8");QVERIFY(last);QVERIFY(last->isVisible());QVERIFY(last->x()+last->width()<=picker->width());QVERIFY(picker->width()-last->x()-last->width()<10);QCOMPARE(last->y(),0.);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,last->mapToScene({last->width()/2,last->height()/2}).toPoint());
        auto* save=findVisualItem(window->contentItem(),"saveFolderButton");QVERIFY(save);QVERIFY(QMetaObject::invokeMethod(save,"clicked"));QTRY_VERIFY(!editor->property("visible").toBool());
        QVariantMap savedFolder;for(const auto& value:controller.folders())if(value.toMap()["id"].toString()==folder)savedFolder=value.toMap();QCOMPARE(savedFolder["name"].toString(),QString("Pasta"));QCOMPARE(savedFolder["color"].toString(),QString("#718096"));
        auto* sidebar=findVisualItem(window->contentItem(),"sidebarFolder_"+folder);QVERIFY(sidebar);QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,sidebar->mapToScene({sidebar->width()/2,sidebar->height()/2}).toPoint());QTRY_VERIFY(context->property("opened").toBool());
        auto* remove=findVisualItem(window->contentItem(),"contextDeleteFolderButton");QVERIFY(remove);QVERIFY(QMetaObject::invokeMethod(remove,"clicked"));QTRY_VERIFY(dialog->property("opened").toBool());
        auto* button=findVisualItem(window->contentItem(),"confirmFolderDeletion");QVERIFY(button);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,button->mapToScene({button->width()/2,button->height()/2}).toPoint());QTRY_VERIFY(!controller.busy());
        QVERIFY(controller.folders().isEmpty());QVERIFY(controller.recentProjects().isEmpty());QCOMPARE(controller.trashedProjects().size(),1);QVERIFY(controller.trashedProjects().first().toMap()["isFolder"].toBool());
        for(const auto& path:paths)QVERIFY(!QFile::exists(path));
        auto* open=findVisualItem(window->contentItem(),"sidebarSection_trash");QVERIFY(open);QVERIFY(QMetaObject::invokeMethod(open,"clicked"));QTest::qWait(100);QVERIFY(warnings.isEmpty());
        controller.restoreProject(folder);QTRY_VERIFY(!controller.busy());QCOMPARE(controller.folders().size(),2);QCOMPARE(controller.recentProjects().size(),2);QVERIFY(controller.trashedProjects().isEmpty());for(const auto& path:paths)QVERIFY(QFile::exists(path));
        QVERIFY(controller.deleteFolder(folder));QTRY_VERIFY(!controller.busy());controller.deleteProjectPermanently(folder);QTRY_VERIFY(!controller.busy());QVERIFY(controller.trashedProjects().isEmpty());QVERIFY(controller.folders().isEmpty());QVERIFY(controller.recentProjects().isEmpty());QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
    }
    void thumbnailSurroundIsTransparentAndLegacyPreviewsStayIntact(){
        Page page;page.id=newId();page.size=PageSize::a4();page.background=0x000000ff;
        const auto generated=pageThumbnail(page);QCOMPARE(generated.pixelColor(0,0).alpha(),0);QCOMPARE(generated.pixelColor(320,200),QColor(Qt::black));
        QTemporaryDir directory;const auto path=directory.filePath("old preview #1.png");
        QImage legacy(40,40,QImage::Format_ARGB32);legacy.fill(QColor("#e9eef1"));
        {QPainter painter(&legacy);painter.fillRect(10,5,20,30,Qt::black);painter.fillRect(15,15,10,10,QColor("#e9eef1"));}
        QVERIFY(legacy.save(path));
        QQmlEngine engine;engine.rootContext()->setContextProperty("previewFile",QUrl::fromLocalFile(path));
        QQmlComponent component(&engine);component.setData("import QtQuick\nimport Scalar 1.0\nQtObject { property url preview: Thumbnails.url(previewFile) }",QUrl());
        std::unique_ptr<QObject> object(component.create());QVERIFY2(object,qPrintable(component.errorString()));
        const auto source=object->property("preview").toUrl();QCOMPARE(source.scheme(),QString("image"));
        auto* provider=static_cast<QQuickImageProvider*>(engine.imageProvider("thumbnail"));QVERIFY(provider);
        const auto image=provider->requestImage(source.path().mid(1),nullptr,{});
        QVERIFY(!image.isNull());QCOMPARE(image.pixelColor(0,0).alpha(),0);QCOMPARE(image.pixelColor(10,5),QColor(Qt::black));QCOMPARE(image.pixelColor(20,20),QColor("#e9eef1"));
        QCOMPARE(QImage(path),legacy);
        const auto boardPath=directory.filePath("quadro restaurado #1.scalar");
        Project board{newId(),"Quadro","now","now",{page}};
        QVERIFY(ProjectStore::save(boardPath,board).isEmpty());
        engine.rootContext()->setContextProperty("boardPath",boardPath);
        component.setData("import QtQuick\nimport Scalar 1.0\nQtObject { property url preview: Thumbnails.projectUrl('', boardPath) }",QUrl());
        std::unique_ptr<QObject> restored(component.create());QVERIFY2(restored,qPrintable(component.errorString()));
        const auto restoredUrl=restored->property("preview").toUrl();
        const auto rebuilt=provider->requestImage(restoredUrl.path().mid(1),nullptr,{});
        QCOMPARE(rebuilt,generated);
    }
    void lightSidebarTransitionsStayLight(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.setTheme("Light");
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* home=findVisualItem(window->contentItem(),"sidebarSection_folder");auto* settings=findVisualItem(window->contentItem(),"sidebarSection_settings");QVERIFY(home);QVERIFY(settings);
        QTest::qWait(150);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,settings->mapToScene({settings->width()/2,settings->height()/2}).toPoint());
        for(int sample=0;sample<8;++sample){
            QTest::qWait(15);
            for(auto* button:{home,settings}){
                auto* background=button->property("background").value<QQuickItem*>();QVERIFY(background);
                const auto color=background->property("color").value<QColor>();
                QCOMPARE(color.alpha(),255);QVERIFY(color.red()>=220);QVERIFY(color.green()>=230);QVERIFY(color.blue()>=235);
            }
        }
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void sidebarIndicatorAnimatesWithinOnlySourceAndDestination(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* home=findVisualItem(window->contentItem(),"sidebarSection_folder");auto* trash=findVisualItem(window->contentItem(),"sidebarSection_trash");auto* middle=findVisualItem(window->contentItem(),"sidebarSection_all");QVERIFY(home);QVERIFY(trash);QVERIFY(middle);
        const auto indicator=[](QQuickItem* button){auto* background=button->property("background").value<QQuickItem*>();return background?background->findChild<QQuickItem*>("sidebarSelectionIndicator"):nullptr;};
        auto* origin=indicator(home);auto* destination=indicator(trash);auto* skipped=indicator(middle);QVERIFY(origin);QVERIFY(destination);QVERIFY(skipped);
        QTRY_COMPARE(origin->y(),(home->height()-origin->height())/2);
        window->resize(1000,720);QTest::qWait(30);QCOMPARE(origin->y(),(home->height()-origin->height())/2);
        const auto click=[&](QQuickItem* button){QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,button->mapToScene({button->width()/2,button->height()/2}).toPoint());};
        click(trash);QTest::qWait(50);QVERIFY(destination->opacity()>0);QVERIFY(destination->opacity()<1);QCOMPARE(skipped->opacity(),0.);QVERIFY(destination->y()<(trash->height()-destination->height())/2);QVERIFY(destination->parentItem()->clip());
        QTRY_COMPARE(destination->opacity(),1.);QCOMPARE(origin->opacity(),0.);QVERIFY(window->findChild<QQuickItem*>("trashPage"));QVERIFY(!window->findChild<QObject*>("trashDialog"));
        click(home);QTest::qWait(50);QVERIFY(origin->opacity()>0);QVERIFY(origin->y()>(home->height()-origin->height())/2);QCOMPARE(skipped->opacity(),0.);QTRY_COMPARE(origin->opacity(),1.);
        controller.setReducedEffects(true);click(trash);QTRY_COMPARE(destination->opacity(),1.);QCOMPARE(destination->y(),(trash->height()-destination->height())/2);
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void homeTrashConfirmationAndRestore(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.setTheme("Dark");controller.newProject("Quadro na lixeira","A4",210,297,false,"Branco");QTRY_VERIFY(!controller.dirty());controller.home();
        QTRY_COMPARE(controller.recentProjects().size(),1);const auto project=controller.recentProjects()[0].toMap();const auto id=project["id"].toString();const auto path=project["path"].toString();
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        QDir().mkpath("screenshots");QTest::qWait(100);QVERIFY(window->grabWindow().save("screenshots/home-modern-dark.png"));
        window->resize(1920,1080);QTest::qWait(100);QVERIFY(window->grabWindow().save("screenshots/home-modern-wide.png"));
        window->resize(520,640);QTest::qWait(100);QVERIFY(window->grabWindow().save("screenshots/home-modern-small.png"));window->resize(1200,800);QTest::qWait(100);
        auto* edit=findVisualItem(window->contentItem(),"editProjectButton_"+id);QVERIFY(edit);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,edit->mapToScene({edit->width()/2,edit->height()/2}).toPoint());auto* editDialog=window->findChild<QObject*>("editProjectDialog");QVERIFY(editDialog);QTRY_VERIFY(editDialog->property("opened").toBool());QVERIFY(!findVisualItem(window->contentItem(),"trashProjectButton"));QVERIFY(QMetaObject::invokeMethod(editDialog,"close"));QTRY_VERIFY(!editDialog->property("visible").toBool());
        const auto openDeletion=[&]{auto* card=findVisualItem(window->contentItem(),"projectCard_"+id);QVERIFY(card);QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,card->mapToScene({card->width()/2,card->height()/2}).toPoint());auto* menu=window->findChild<QObject*>("projectContextMenu");QVERIFY(menu);QTRY_VERIFY(menu->property("opened").toBool());auto* remove=findVisualItem(window->contentItem(),"contextDeleteProjectButton");QVERIFY(remove);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,remove->mapToScene({remove->width()/2,remove->height()/2}).toPoint());};
        openDeletion();
        auto* dialog=window->findChild<QObject*>("deleteProjectDialog");QVERIFY(dialog);QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(QFile::exists(path));QVERIFY(controller.trashedProjects().isEmpty());
        auto* content=dialog->property("contentItem").value<QQuickItem*>();QVERIFY(content);
        for(auto* item:content->findChildren<QQuickItem*>())QVERIFY(!item->property("text").toString().contains(path));
        auto* cancel=findVisualItem(window->contentItem(),"cancelProjectDeletion");QVERIFY(cancel);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,cancel->mapToScene(QPointF(cancel->width()/2,cancel->height()/2)).toPoint());QTRY_VERIFY(!dialog->property("visible").toBool());QCOMPARE(controller.recentProjects().size(),1);
        openDeletion();QTRY_VERIFY(dialog->property("opened").toBool());
        auto* confirm=findVisualItem(window->contentItem(),"confirmProjectDeletion");QVERIFY(confirm);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,confirm->mapToScene(QPointF(confirm->width()/2,confirm->height()/2)).toPoint());
        QTRY_VERIFY(!controller.busy());QCOMPARE(controller.trashedProjects().size(),1);QVERIFY(controller.recentProjects().isEmpty());QVERIFY(!QFile::exists(path));QTRY_VERIFY(!dialog->property("visible").toBool());
        auto* open=findVisualItem(window->contentItem(),"sidebarSection_trash");QVERIFY(open);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,open->mapToScene(QPointF(open->width()/2,open->height()/2)).toPoint());auto* trash=window->findChild<QQuickItem*>("trashPage");QVERIFY(trash);QTRY_VERIFY(trash->isVisible());QVERIFY(!window->findChild<QObject*>("trashDialog"));QDir().mkpath("screenshots");QVERIFY(window->grabWindow().save("screenshots/trash-dark.png"));
        auto* restore=findVisualItem(window->contentItem(),"restoreTrashedProject");QVERIFY(restore);QVERIFY(QMetaObject::invokeMethod(restore,"clicked"));QTRY_VERIFY(!controller.busy());QVERIFY(controller.trashedProjects().isEmpty());QCOMPARE(controller.recentProjects().size(),1);QVERIFY(QFile::exists(path));
        controller.trashProject(id);QTRY_VERIFY(!controller.busy());QTRY_VERIFY(findVisualItem(window->contentItem(),"deleteTrashedProject"));auto* permanent=findVisualItem(window->contentItem(),"deleteTrashedProject");QVERIFY(QMetaObject::invokeMethod(permanent,"clicked"));QTRY_VERIFY(dialog->property("opened").toBool());QVERIFY(QFile::exists(controller.trashedProjects().first().toMap()["trashPath"].toString()));
        confirm=findVisualItem(window->contentItem(),"confirmProjectDeletion");QVERIFY(confirm);QVERIFY(QMetaObject::invokeMethod(confirm,"clicked"));QTRY_VERIFY(!controller.busy());QVERIFY(controller.trashedProjects().isEmpty());QVERIFY(controller.recentProjects().isEmpty());QVERIFY(!QFile::exists(path));
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void missingProjectCanBeRemovedFromLibrary(){
        QTemporaryDir directory;
        const QString id="missing-board",path=directory.filePath("missing.board");
        QString folderId;
        {
            Library library(directory.filePath("library.sqlite"));
            folderId=library.saveFolder({},"Matemática","#268fb5");
            QVERIFY(!folderId.isEmpty());
            library.remember(id,"Quadro ausente",path,"2026-12-08T12:00:00.000Z");
            QVERIFY(library.moveToFolder(id,folderId));
        }
        QImage thumbnail(16,16,QImage::Format_RGB32);
        thumbnail.fill(Qt::black);
        QVERIFY(thumbnail.save(path+".png"));
        AppController controller(nullptr,directory.path());
        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("App",&controller);
        engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(QTest::qWaitForWindowExposed(window));
        const auto click=[&](QQuickItem* item,Qt::MouseButton button=Qt::LeftButton){
            QTest::mouseClick(window,button,Qt::NoModifier,item->mapToScene({item->width()/2,item->height()/2}).toPoint());
        };
        auto* folder=findVisualItem(window->contentItem(),"sidebarFolder_"+folderId);
        QVERIFY(folder);
        click(folder);
        auto* dialog=window->findChild<QObject*>("deleteProjectDialog");
        QVERIFY(dialog);
        const auto openRemoval=[&]{
            auto* card=findVisualItem(window->contentItem(),"projectCard_"+id);
            QVERIFY(card);
            click(card,Qt::RightButton);
            auto* menu=window->findChild<QObject*>("projectContextMenu");
            QVERIFY(menu);
            QTRY_VERIFY(menu->property("opened").toBool());
            auto* remove=findVisualItem(window->contentItem(),"contextDeleteProjectButton");
            QVERIFY(remove);
            click(remove);
            QTRY_VERIFY(dialog->property("opened").toBool());
        };
        openRemoval();
        auto* confirm=findVisualItem(window->contentItem(),"confirmProjectDeletion");
        QVERIFY(confirm);
        QCOMPARE(confirm->property("text").toString(),QString("Remover da biblioteca"));
        {
            QFile restored(path);
            QVERIFY(restored.open(QIODevice::WriteOnly));
            QCOMPARE(restored.write("available"),qint64(9));
        }
        click(confirm);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(controller.recentProjects().size(),1);
        QVERIFY(controller.trashedProjects().isEmpty());
        QVERIFY(QFile::exists(path));
        QVERIFY(QFile::remove(path));

        openRemoval();
        click(confirm);
        QTRY_VERIFY(!findVisualItem(window->contentItem(),"projectCard_"+id));
        QVERIFY(controller.recentProjects().isEmpty());
        QVERIFY(controller.trashedProjects().isEmpty());
        QCOMPARE(controller.folders().first().toMap().value("count").toInt(),0);
        QVERIFY(QFile::exists(path+".png"));
        QVERIFY(controller.shutdown());
        Library reopened(directory.filePath("library.sqlite"));
        QVERIFY(reopened.recent().isEmpty());
    }
    void bundledFontPickerDefaults(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());
        const auto families=controller.fontFamilies();QCOMPARE(families[0],controller.defaultTextFont());QCOMPARE(families[1],QString("Lobster Two"));
        QQmlEngine engine;engine.rootContext()->setContextProperty("App",&controller);QQmlComponent component(&engine,QUrl("qrc:/qml/components/FontSelector.qml"));
        std::unique_ptr<QObject> selector(component.create());QVERIFY2(selector,qPrintable(component.errorString()));
        QCOMPARE(selector->property("fontFamily").toString(),controller.defaultTextFont());
        QVariant label;QVERIFY(QMetaObject::invokeMethod(selector.get(),"familyLabel",Q_RETURN_ARG(QVariant,label),Q_ARG(QVariant,controller.defaultTextFont())));QCOMPARE(label.toString(),QString("LaTeX"));
        QVERIFY(QMetaObject::invokeMethod(selector.get(),"familyLabel",Q_RETURN_ARG(QVariant,label),Q_ARG(QVariant,QString("Lobster Two"))));QCOMPARE(label.toString(),QString("Lobster Two"));
    }
    void reopeningScalarReusesOnlyExactLibraryBoard(){
        QTemporaryDir dir;
        const auto data=dir.filePath("library");
        const auto path=dir.filePath("outside.scalar");
        const auto url=QUrl::fromLocalFile(path);
        Project board{newId(),"Lesson","created","updated",{}};
        Page first,second;
        first.id=newId();second.id=newId();
        board.pages={first,second};
        QVERIFY(ProjectStore::save(path,board).isEmpty());
        QVariantList before;
        QString internal;
        {
            AppController app(nullptr,data);
            app.requestImportProject(url,{},true);
            QTRY_VERIFY(!app.busy());
            QVERIFY(app.active());
            QCOMPARE(app.recentProjects().size(),1);
            const auto record=app.recentProjects().first().toMap();
            internal=record["path"].toString();
            QVERIFY(internal!=path);
            const auto folder=app.saveFolder({},"Lessons","#268fb5");
            QVERIFY(!folder.isEmpty());
            QVERIFY(app.moveProjectToFolder(record["id"].toString(),folder));
            before=app.recentProjects();
            QVERIFY(app.shutdown());
        }
        AppController app(nullptr,data);
        const auto files=QDir(data+"/projects").entryList(QDir::Files);
        app.requestImportProject(url,{},true);
        QTRY_VERIFY(!app.busy());
        QVERIFY(app.active());
        QCOMPARE(app.recentProjects(),before);
        QCOMPARE(QDir(data+"/projects").entryList(QDir::Files),files);
        app.home();
        const auto renamed=dir.filePath("renamed.SCALAR");
        QVERIFY(QFile::copy(path,renamed));
        app.open(QUrl::fromLocalFile(renamed));
        QTRY_VERIFY(!app.busy());
        QCOMPARE(app.recentProjects(),before);
        QVERIFY(app.active());
        app.home();
        // Same metadata and IDs, but the last (deferred) page differs.
        board.pages.back().background=0x112233ff;
        QVERIFY(ProjectStore::save(path,board).isEmpty());
        app.requestImportProject(url,{},true);
        QTRY_VERIFY(!app.busy());
        QCOMPARE(app.recentProjects().size(),2);
        QCOMPARE(ProjectStore::load(internal).project.pages.back().background,second.background);
        app.selectPage(1);QTRY_VERIFY(!app.busy());
        QCOMPARE(app.page()->background,board.pages.back().background);
        app.home();
        app.requestImportProject(url,{},true);
        QTRY_VERIFY(!app.busy());
        QCOMPARE(app.recentProjects().size(),2);
        QVERIFY(app.shutdown());
    }
    void externalScalarCollisionPreservesBothVersions(){
        QTemporaryDir dir;
        AppController app(nullptr,dir.filePath("library"));
        const auto first=dir.filePath("first.scalar"),other=dir.filePath("other.scalar");
        Page page;page.id=newId();
        Project board{newId(),"Geometry","created","updated",{page}};
        QVERIFY(ProjectStore::save(first,board).isEmpty());
        app.open(QUrl::fromLocalFile(first));QTRY_VERIFY(!app.busy());
        QCOMPARE(app.recentProjects().size(),1);
        const auto original=app.recentProjects().first();
        app.home();
        board.pages.front().background=0x123456ff;
        QVERIFY(ProjectStore::save(other,board).isEmpty());
        app.open(QUrl::fromLocalFile(other));QTRY_VERIFY(!app.busy());
        QCOMPARE(app.recentProjects().size(),2);
        QVERIFY(app.recentProjects().contains(original));
        QVERIFY(app.active());QCOMPARE(app.page()->background,0x123456ffu);
        app.home();
        app.open(QUrl::fromLocalFile(other));QTRY_VERIFY(!app.busy());
        QCOMPARE(app.recentProjects().size(),2);
        QVERIFY(app.recentProjects().contains(original));
        QVERIFY(app.shutdown());
    }
    void scalarDropImportsIndependentSavedCopiesAcrossWindow(){
        QTemporaryDir directory;const auto libraryPath=directory.filePath("library");
        Project original{newId(),"Aula de geometria – revisão","created","updated",{}};
        Page first;first.id=newId();first.size=PageSize::a4();first.backgroundStyle.gridType=GridType::Square;
        StrokeObject stroke;stroke.id=newId();stroke.samples={{{10,20},.4},{{30,40},.8}};first.strokes.push_back(stroke);
        ShapeObject shape;shape.id=newId();shape.kind=ShapeKind::Circle;shape.center={40,50};shape.radiusX=shape.radiusY=15;shape.properties.locked=true;first.shapes.push_back(shape);
        Page second;second.id=newId();second.size=PageSize::letter();second.background=0x171719ff;
        TextObject text;text.id=newId();text.source="Valor R$ 100,00";text.latexEnabled=false;text.corners={{10,10},{80,10},{80,30},{10,30}};second.texts.push_back(text);
        QImage image(12,12,QImage::Format_ARGB32);image.fill(Qt::green);const auto encoded=encodeImage(image,{80,80},second.size);QVERIFY(encoded.error.isEmpty());second.images.push_back(encoded.object);
        const auto pdfPath=directory.filePath("source.pdf");{QPdfWriter writer(pdfPath);QPainter painter(&writer);painter.drawText(100,100,"Embedded PDF");}
        QFile pdf(pdfPath);QVERIFY(pdf.open(QIODevice::ReadOnly));const auto pdfBytes=pdf.readAll();pdf.close();
        first.pdf=PdfPageObject{newId(),std::make_shared<const std::vector<std::uint8_t>>(pdfBytes.begin(),pdfBytes.end()),0,1,first.size};
        original.pages={first,second};const auto source=directory.filePath("aula com espaço #1.SCALAR.ZIP");QVERIFY(ProjectStore::save(source,original).isEmpty());
        QFile archive(source);QVERIFY(archive.open(QIODevice::ReadOnly));const auto sourceBytes=archive.readAll();archive.close();
        QStringList importedPaths;QSet<QString> importedIds;
        {
            AppController controller(nullptr,libraryPath);
            QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
            QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
            auto dropAt=[&](QPoint position){
                QMimeData mime;mime.setUrls({QUrl::fromLocalFile(source)});
                QDragEnterEvent enter(position,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QCoreApplication::sendEvent(window,&enter);QVERIFY(enter.isAccepted());
                QDragMoveEvent move(position,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QCoreApplication::sendEvent(window,&move);QVERIFY(move.isAccepted());
                QDropEvent drop(position,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QCoreApplication::sendEvent(window,&drop);QVERIFY(drop.isAccepted());
            };
            // Home, canvas fallback, editor header, floating toolbar, and modal popup.
            for(int area=0;area<5;++area){
                QPoint position(window->width()/2,window->height()/2);
                if(area==2)position={20,20};
                if(area==3){auto* toolbar=findVisualItem(window->contentItem(),"floatingToolbar");QVERIFY(toolbar);position=toolbar->mapToScene({toolbar->width()/2,toolbar->height()/2}).toPoint();}
                auto* projectDrop=findVisualItem(window->contentItem(),"projectImportDropArea");QVERIFY(projectDrop);
                if(area==1)projectDrop->setEnabled(false);
                QObject* settings=nullptr;
                if(area==4){settings=window->findChild<QObject*>("settingsDialog");QVERIFY(settings);QVERIFY(QMetaObject::invokeMethod(settings,"open"));QTRY_VERIFY(settings->property("opened").toBool());}
                dropAt(position);QTRY_VERIFY(!controller.leaving()&&!controller.loading());
                if(area==1)projectDrop->setEnabled(true);
                if(area==0)QVERIFY(!controller.active());
                QCOMPARE(controller.recentProjects().size(),area+1);
                for(const auto& value:controller.recentProjects()){
                    const auto record=value.toMap();const auto id=record["id"].toString();if(importedIds.contains(id))continue;
                    QVERIFY(id!=QString::fromStdString(original.id));importedIds.insert(id);const auto path=record["path"].toString();importedPaths.append(path);
                    QVERIFY(QFileInfo(path).absoluteFilePath()!=QFileInfo(source).absoluteFilePath());
                    const auto saved=ProjectStore::load(path);QVERIFY2(saved,qPrintable(saved.error));auto expected=original;expected.id=id.toStdString();
                    QCOMPARE(ProjectStore::serialize(saved.project),ProjectStore::serialize(expected));
                }
                if(area==0){controller.openPath(importedPaths.front());QTRY_VERIFY(!controller.loading());}
                QCOMPARE(controller.projectName(),QString::fromStdString(original.name));QCOMPARE(controller.pageCount(),2);QVERIFY(!controller.dirty());
                if(settings)QVERIFY(QMetaObject::invokeMethod(settings,"close"));
                controller.selectPage(1);QTRY_VERIFY(!controller.pageImagesLoading());QVERIFY(!controller.image(encoded.object.id).isNull());
            }
            QCOMPARE(importedIds.size(),5);QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
        }
        QVERIFY(archive.open(QIODevice::ReadOnly));QCOMPARE(archive.readAll(),sourceBytes);archive.close();QVERIFY(QFile::remove(source));QVERIFY(QFile::remove(pdfPath));
        AppController reopened(nullptr,libraryPath);QCOMPARE(reopened.recentProjects().size(),5);reopened.openPath(importedPaths.front());QTRY_VERIFY(!reopened.loading());
        QCOMPARE(reopened.projectName(),QString::fromStdString(original.name));QCOMPARE(reopened.pageCount(),2);QVERIFY(reopened.shutdown());
    }
    void scalarDropUsesCurrentProjectFolderOrBrowsedLibraryFolder(){
        QTemporaryDir directory;AppController controller(nullptr,directory.filePath("library"));
        const auto firstFolder=controller.saveFolder({},"Aulas","#268fb5"),secondFolder=controller.saveFolder({},"Exercícios","#3ca889");QVERIFY(!firstFolder.isEmpty());QVERIFY(!secondFolder.isEmpty());
        controller.newDefaultInFolder(firstFolder);QTRY_VERIFY(!controller.busy());const auto current=controller.recentProjects().front().toMap();QCOMPARE(current["folderId"].toString(),firstFolder);
        const auto source=directory.filePath("source.scalar.zip");QVERIFY(QFile::copy(current["path"].toString(),source));
        QQmlApplicationEngine engine;engine.rootContext()->setContextProperty("App",&controller);engine.rootContext()->setContextProperty("testFolder",secondFolder);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        QSet<QString> existingIds{current["id"].toString()};
        const auto importAndCheck=[&](const QString& expectedFolder,QPoint position=QPoint(20,20)){
            const bool wasActive=controller.active();
            QMimeData mime;mime.setUrls({QUrl::fromLocalFile(source)});
            QDragEnterEvent enter(position,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QCoreApplication::sendEvent(window,&enter);QVERIFY(enter.isAccepted());
            QDropEvent drop(position,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QCoreApplication::sendEvent(window,&drop);QVERIFY(drop.isAccepted());QTRY_VERIFY(!controller.busy());QCOMPARE(controller.active(),wasActive);
            bool found=false;
            for(const auto& value:controller.recentProjects()){const auto record=value.toMap();const auto id=record["id"].toString();if(existingIds.contains(id))continue;found=true;existingIds.insert(id);QCOMPARE(record["folderId"].toString(),expectedFolder);QVERIFY(QFile::exists(record["path"].toString()));}
            QVERIFY(found);
        };
        StrokeObject stroke;stroke.id=newId();stroke.samples={{{10,10},1},{{30,30},1}};controller.addStroke(stroke);
        importAndCheck(firstFolder);
        for(const auto& value:controller.recentProjects()){const auto record=value.toMap();if(record["id"]==current["id"])QCOMPARE(record["folderId"].toString(),firstFolder);}
        const auto saved=ProjectStore::load(current["path"].toString());QVERIFY2(saved,qPrintable(saved.error));QCOMPARE(saved.project.pages[0].strokes.size(),std::size_t(1));
        controller.home();QVERIFY(!controller.active());
        QQmlExpression browse(qmlContext(window),window,"pageLoader.item.activeFolder=testFolder");browse.evaluate();QVERIFY2(!browse.hasError(),qPrintable(browse.error().toString()));
        importAndCheck(secondFolder);
        controller.home();QVERIFY(!controller.active());
        QQmlExpression root(qmlContext(window),window,"pageLoader.item.activeFolder=''");root.evaluate();QVERIFY2(!root.hasError(),qPrintable(root.error().toString()));
        importAndCheck({});QCOMPARE(controller.recentProjects().size(),4);
        auto* card=findVisualItem(window->contentItem(),"folderCard_"+firstFolder);QVERIFY(card);
        auto* other=findVisualItem(window->contentItem(),"folderCard_"+secondFolder);QVERIFY(other);
        const auto cardPoint=card->mapToScene({card->width()/2,card->height()/2}).toPoint(),otherPoint=other->mapToScene({other->width()/2,other->height()/2}).toPoint();
        QMimeData hoverMime;hoverMime.setUrls({QUrl::fromLocalFile(source)});
        QDragEnterEvent hover(cardPoint,Qt::CopyAction,&hoverMime,Qt::LeftButton,Qt::NoModifier);QCoreApplication::sendEvent(window,&hover);QVERIFY(hover.isAccepted());QVERIFY(card->property("importDropActive").toBool());QVERIFY(!other->property("importDropActive").toBool());
        QDragMoveEvent move(otherPoint,Qt::CopyAction,&hoverMime,Qt::LeftButton,Qt::NoModifier);QCoreApplication::sendEvent(window,&move);QVERIFY(!card->property("importDropActive").toBool());QVERIFY(other->property("importDropActive").toBool());
        QDragLeaveEvent leave;QCoreApplication::sendEvent(window,&leave);QVERIFY(!other->property("importDropActive").toBool());
        importAndCheck(firstFolder,cardPoint);card=findVisualItem(window->contentItem(),"folderCard_"+firstFolder);QVERIFY(card);QVERIFY(!card->property("importDropActive").toBool());
        auto* sidebar=findVisualItem(window->contentItem(),"sidebarFolder_"+secondFolder);QVERIFY(sidebar);
        const auto sidebarPoint=sidebar->mapToScene({sidebar->width()/2,sidebar->height()/2}).toPoint();
        QDragEnterEvent sidebarHover(sidebarPoint,Qt::CopyAction,&hoverMime,Qt::LeftButton,Qt::NoModifier);QCoreApplication::sendEvent(window,&sidebarHover);QVERIFY(sidebar->property("importDropActive").toBool());
        QDragLeaveEvent sidebarLeave;QCoreApplication::sendEvent(window,&sidebarLeave);QVERIFY(!sidebar->property("importDropActive").toBool());
        importAndCheck(secondFolder,sidebarPoint);QVERIFY(!controller.active());QCOMPARE(controller.recentProjects().size(),6);QVERIFY(controller.shutdown());
    }
    void scalarDropSavesPendingTextAndKeepsCurrentBoardOnInvalidArchive(){
        QTemporaryDir directory;AppController controller(nullptr,directory.filePath("library"));controller.newProject("Original","A4",210,297,false,"Branco");QTRY_VERIFY(!controller.busy());
        const auto originalPath=controller.recentProjects().front().toMap()["path"].toString();
        Project imported{newId(),"Imported","created","updated",{}};Page page;page.id=newId();page.size=PageSize::a4();imported.pages.push_back(page);
        const auto path=directory.filePath("import.scalar");QVERIFY(ProjectStore::save(path,imported).isEmpty());
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);canvas->setTool("text");QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,canvas->mapToScene({canvas->width()/2,canvas->height()/2}).toPoint());
        auto* editor=findVisualItem(window->contentItem(),"textSource");QVERIFY(editor);QTRY_VERIFY(editor->hasActiveFocus());editor->setProperty("text","Texto ainda em edição");
        auto* inlineEditor=window->findChild<QObject*>("inlineTextEditor");QVERIFY(inlineEditor);QVERIFY(QMetaObject::invokeMethod(inlineEditor,"openFormatting"));
        auto* formatting=window->findChild<QObject*>("textDialog");QVERIFY(formatting);QTRY_VERIFY(formatting->property("opened").toBool());QVERIFY(QMetaObject::invokeMethod(formatting,"change",Q_ARG(QVariant,QString("fontSizePt")),Q_ARG(QVariant,20)));
        QMimeData mime;mime.setUrls({QUrl::fromLocalFile(path)});const QPoint position(20,20);
        QDragEnterEvent enter(position,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QCoreApplication::sendEvent(window,&enter);QVERIFY(enter.isAccepted());
        QDropEvent drop(position,Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QCoreApplication::sendEvent(window,&drop);QVERIFY(drop.isAccepted());
        QTRY_COMPARE(controller.projectName(),QString("Imported"));QTRY_VERIFY(!controller.busy());
        const auto saved=ProjectStore::load(originalPath);QVERIFY2(saved,qPrintable(saved.error));QCOMPARE(saved.project.pages[0].texts.size(),std::size_t(1));QCOMPARE(saved.project.pages[0].texts[0].source,std::string("Texto ainda em edição"));
        QCOMPARE(saved.project.pages[0].texts[0].fontSizePt,20.);
        StrokeObject stroke;stroke.id=newId();stroke.samples={{{20,20},1},{{40,40},1}};controller.addStroke(stroke);
        const auto invalid=directory.filePath("broken.zip");QFile broken(invalid);QVERIFY(broken.open(QIODevice::WriteOnly));broken.write("not a project");broken.close();
        controller.requestImportProject(QUrl::fromLocalFile(invalid));QTRY_VERIFY(!controller.busy());QCOMPARE(controller.projectName(),QString("Imported"));QCOMPARE(controller.page()->strokes.size(),std::size_t(1));QVERIFY(!controller.dirty());QCOMPARE(controller.recentProjects().size(),2);
        QVERIFY(!controller.canImportProject(QUrl("https://example.com/project.scalar")));QVERIFY(!controller.canImportProject(QUrl::fromLocalFile(directory.filePath("missing.scalar"))));
        QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
    }
    void scalarImportWaitsForSaveAndCanCancelAfterFailure(){
        QTemporaryDir directory;AppController controller(nullptr,directory.filePath("library"));controller.newDefault();QTRY_VERIFY(!controller.busy());
        const auto current=controller.recentProjects().front().toMap();const auto currentPath=current["path"].toString();
        const auto source=directory.filePath("source.scalar");QVERIFY(QFile::copy(currentPath,source));QVERIFY(QFile::remove(currentPath));QVERIFY(QDir().mkdir(currentPath));
        StrokeObject stroke;stroke.id=newId();stroke.samples={{{10,10},1},{{20,20},1}};controller.addStroke(stroke);
        controller.requestImportProject(QUrl::fromLocalFile(source));QTRY_VERIFY(!controller.leaveError().isEmpty());QVERIFY(controller.leaving());QVERIFY(controller.dirty());QVERIFY(!controller.loading());QCOMPARE(controller.page()->strokes.size(),std::size_t(1));QCOMPARE(controller.recentProjects().size(),1);
        controller.cancelLeaving();QVERIFY(!controller.leaving());QVERIFY(QDir().rmdir(currentPath));
        controller.requestImportProject(QUrl::fromLocalFile(source));QTRY_VERIFY(!controller.busy());QVERIFY(!controller.dirty());QCOMPARE(controller.recentProjects().size(),2);
        const auto saved=ProjectStore::load(currentPath);QVERIFY2(saved,qPrintable(saved.error));QCOMPARE(saved.project.pages[0].strokes.size(),std::size_t(1));QVERIFY(controller.shutdown());
    }
    void scalarFileTransfersCompleteBoardBetweenLibraries(){
        QTemporaryDir source,transfer,destination;
        const auto pdfPath=source.filePath("original.pdf");
        {QPdfWriter writer(pdfPath);QPainter painter(&writer);painter.drawText(100,100,"PDF incorporado");}
        QFile pdf(pdfPath);QVERIFY(pdf.open(QIODevice::ReadOnly));const auto pdfBytes=pdf.readAll();pdf.close();
        Project project{newId(),"Quadro portátil","now","now",{}};
        Page first;first.id=newId();first.size=PageSize::a4();first.backgroundStyle.gridType=GridType::Square;
        first.pdf=PdfPageObject{newId(),std::make_shared<const std::vector<std::uint8_t>>(pdfBytes.begin(),pdfBytes.end()),0,1,first.size};
        StrokeObject stroke;stroke.id=newId();stroke.samples={{{10,20},.4},{{30,40},.8}};first.strokes.push_back(stroke);
        ShapeObject shape;shape.id=newId();shape.kind=ShapeKind::Rectangle;shape.vertices={{20,20},{50,20},{50,40},{20,40}};shape.properties.locked=true;first.shapes.push_back(shape);
        QImage image(12,12,QImage::Format_ARGB32);image.fill(Qt::green);const auto encoded=encodeImage(image,{80,80},first.size);QVERIFY(encoded.error.isEmpty());first.images.push_back(encoded.object);
        Page second;second.id=newId();second.size=PageSize::letter();second.background=0x171719ff;
        TextObject text;text.id=newId();text.source="Valor R$ 100,00";text.latexEnabled=false;text.fontFamily="DejaVu Sans";text.corners={{10,10},{80,10},{80,30},{10,30}};text.formats={{0,5,true,false}};second.texts.push_back(text);
        project.pages={first,second};
        const auto legacy=source.filePath("original.board");QVERIFY(ProjectStore::save(legacy,project).isEmpty());
        const auto original=ProjectStore::load(legacy);QVERIFY2(original,qPrintable(original.error));
        const auto expected=ProjectStore::serialize(original.project);
        const auto exported=source.filePath("Quadro portátil.scalar");
        {
            AppController controller(nullptr,source.filePath("library"));controller.openPath(legacy);QTRY_VERIFY(!controller.loading());QVERIFY(controller.active());
            QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
            QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
            auto* fileMenu=window->findChild<QObject*>("fileOptions");QVERIFY(fileMenu);QVERIFY(QMetaObject::invokeMethod(fileMenu,"open"));QTRY_VERIFY(fileMenu->property("opened").toBool());
            auto* saveButton=findVisualItem(window->contentItem(),"saveBoardAsButton");QVERIFY(saveButton);QVERIFY(saveButton->isEnabled());
            auto* dialog=window->findChild<QObject*>("saveBoardFileDialog");QVERIFY(dialog);
            QCOMPARE(dialog->property("defaultSuffix").toString(),QString("scalar"));
            QVERIFY(dialog->setProperty("selectedFile",QUrl::fromLocalFile(exported)));
            QVERIFY(QMetaObject::invokeMethod(dialog,"accepted"));QVERIFY(QMetaObject::invokeMethod(dialog,"close"));
            QTRY_VERIFY(!controller.busy());QVERIFY2(!controller.dirty(),qPrintable(controller.status()));
            QVERIFY(QFile::exists(exported));QVERIFY(!QFile::exists(exported+".board"));
            QFile archive(exported);QVERIFY(archive.open(QIODevice::ReadOnly));QVERIFY(archive.read(4)==QByteArray::fromHex("504b0304"));archive.close();
            const auto saved=ProjectStore::load(exported);QVERIFY2(saved,qPrintable(saved.error));QCOMPARE(ProjectStore::serialize(saved.project),expected);
            // A file without a suffix also becomes a .scalar project.
            const auto noSuffix=source.filePath("sem extensão");controller.saveAs(QUrl::fromLocalFile(noSuffix));QTRY_VERIFY(!controller.busy());QVERIFY(QFile::exists(noSuffix+".scalar"));
            QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
        }
        const auto portable=transfer.filePath("transferido.scalar");QVERIFY(QFile::copy(exported,portable));
        QVERIFY(QFile::remove(pdfPath));QVERIFY(QFile::remove(legacy));
        QCOMPARE(QDir(transfer.path()).entryList(QDir::Files),QStringList{"transferido.scalar"});
        {
            AppController controller(nullptr,destination.path());controller.newDefault();
            QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
            QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
            auto* fileMenu=window->findChild<QObject*>("fileOptions");QVERIFY(fileMenu);QVERIFY(QMetaObject::invokeMethod(fileMenu,"open"));QTRY_VERIFY(fileMenu->property("opened").toBool());
            auto* importButton=window->findChild<QObject*>("importBoardButton");QVERIFY(importButton);QVERIFY(importButton->property("enabled").toBool());
            auto* dialog=window->findChild<QObject*>("importBoardFileDialog");QVERIFY(dialog);
            const auto filters=dialog->property("nameFilters").toStringList();QVERIFY(filters.join(' ').contains("*.scalar"));QVERIFY(filters.join(' ').contains("*.board"));
            QVERIFY(dialog->setProperty("selectedFile",QUrl::fromLocalFile(portable)));
            QVERIFY(QMetaObject::invokeMethod(dialog,"accepted"));QVERIFY(QMetaObject::invokeMethod(dialog,"close"));QTRY_VERIFY(!controller.loading());
            QCOMPARE(controller.projectName(),QString::fromStdString(project.name));QCOMPARE(controller.pageCount(),2);
            QCOMPARE(controller.page()->strokes.size(),std::size_t(1));QCOMPARE(controller.page()->shapes.size(),std::size_t(1));QVERIFY(controller.page()->shapes[0].properties.locked);
            QCOMPARE(controller.page()->images.size(),std::size_t(1));QVERIFY(!controller.image(encoded.object.id).isNull());
            QVERIFY(controller.page()->pdf);QCOMPARE(QByteArray(reinterpret_cast<const char*>(controller.page()->pdf->data->data()),controller.page()->pdf->data->size()),pdfBytes);
            QTRY_VERIFY(!controller.pdfImage().isNull());controller.selectPage(1);QTRY_VERIFY(!controller.pageLoading());QCOMPARE(controller.page()->texts[0].source,text.source);QVERIFY(!controller.page()->texts[0].latexEnabled);
            const auto reopened=destination.filePath("reaberto.scalar");controller.saveAs(QUrl::fromLocalFile(reopened));QTRY_VERIFY(!controller.busy());
            const auto saved=ProjectStore::load(reopened);QVERIFY2(saved,qPrintable(saved.error));QCOMPARE(ProjectStore::serialize(saved.project),expected);
            QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
        }
    }
    void latexPreferencePersistsAcrossSessions(){
        QTemporaryDir directory;
        {
            AppController controller(nullptr,directory.path());
            QVERIFY(!controller.defaultLatexEnabled());QVERIFY(!controller.sessionLatexEnabled());
            QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);
            engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
            QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
            auto* settings=window->findChild<QObject*>("settingsDialog");QVERIFY(settings);
            QVERIFY(QMetaObject::invokeMethod(settings,"open"));QTRY_VERIFY(settings->property("opened").toBool());
            auto* latex=findVisualItem(window->contentItem(),"defaultLatexControl");QVERIFY(latex);
            QCOMPARE(latex->property("currentIndex").toInt(),0);
            QVERIFY(QMetaObject::invokeMethod(latex,"selected",Q_ARG(int,1)));
            QVERIFY(controller.defaultLatexEnabled());QVERIFY(controller.sessionLatexEnabled());
            QCOMPARE(latex->property("currentIndex").toInt(),1);
            QVERIFY(QMetaObject::invokeMethod(latex,"selected",Q_ARG(int,0)));
            QVERIFY(!controller.defaultLatexEnabled());QCOMPARE(latex->property("currentIndex").toInt(),0);
            QVERIFY(QMetaObject::invokeMethod(settings,"close"));QTRY_VERIFY(!settings->property("visible").toBool());
            controller.newDefault();QVERIFY(!controller.sessionLatexEnabled());
            controller.setSessionLatexEnabled(true);
            controller.addPage();QVERIFY(controller.sessionLatexEnabled());
            controller.selectPage(0);QVERIFY(controller.sessionLatexEnabled());
            QVERIFY(!controller.defaultLatexEnabled());QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
        }
        {
            AppController controller(nullptr,directory.path());
            QVERIFY(!controller.defaultLatexEnabled());QVERIFY(!controller.sessionLatexEnabled());
            controller.newDefault();controller.setSessionLatexEnabled(true);
            QTRY_VERIFY(!controller.busy());controller.home();controller.newDefault();
            QVERIFY(!controller.sessionLatexEnabled());
            controller.setDefaultLatexEnabled(true);QVERIFY(controller.sessionLatexEnabled());
            QVERIFY(controller.shutdown());
        }
        AppController controller(nullptr,directory.path());
        QVERIFY(controller.defaultLatexEnabled());QVERIFY(controller.sessionLatexEnabled());QVERIFY(controller.shutdown());
    }
    void inlineLatexShowsBusyFeedbackAndRecoversFromErrors(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();controller.setSessionLatexEnabled(true);
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);
        auto* dialog=window->findChild<QObject*>("inlineTextEditor");QVERIFY(dialog);
        int nextY=220;
        const auto begin=[&]{canvas->setTool("text");QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,canvas->mapToScene(QPointF(400,nextY)).toPoint());nextY+=100;};
        begin();auto* source=findVisualItem(window->contentItem(),"textSource");QVERIFY(source);QTRY_VERIFY(source->hasActiveFocus());
        auto* indicator=findVisualItem(window->contentItem(),"inlineTextBusyIndicator");QVERIFY(indicator);
        auto* label=findVisualItem(window->contentItem(),"inlineTextBusyLabel");QVERIFY(label);
        auto* controls=findVisualItem(window->contentItem(),"inlineTextControls");QVERIFY(controls);
        QVERIFY(!indicator->isVisible());source->setProperty("text","$x^2$");
        QVERIFY(QMetaObject::invokeMethod(dialog,"finish"));QVERIFY(controller.textBusy());QVERIFY(indicator->isVisible());
        QCOMPARE(label->property("text").toString(),QString::fromUtf8("Compilando LaTeX"));QVERIFY(!source->isEnabled());QVERIFY(!controls->isEnabled());
        QTRY_VERIFY(!controller.textBusy());QVERIFY(controller.textError().isEmpty());QVERIFY(!dialog->property("active").toBool());QVERIFY(!indicator->isVisible());
        QCOMPARE(controller.page()->texts.size(),std::size_t(1));
        begin();QTRY_VERIFY(source->hasActiveFocus());source->setProperty("text","$\\frac{$");
        QVERIFY(QMetaObject::invokeMethod(dialog,"finish"));QVERIFY(indicator->isVisible());
        QTRY_VERIFY(!controller.textBusy());QVERIFY(!controller.textError().isEmpty());QVERIFY(!indicator->isVisible());
        QVERIFY(dialog->property("active").toBool());QVERIFY(source->isEnabled());
        controls=findVisualItem(window->contentItem(),"inlineTextControls");
        QVERIFY(controls);QVERIFY(controls->isEnabled());
        source->setProperty("text","$x^3$");QVERIFY(QMetaObject::invokeMethod(dialog,"finish"));QTRY_VERIFY(!controller.textBusy());
        QVERIFY(controller.textError().isEmpty());QCOMPARE(controller.page()->texts.size(),std::size_t(2));
        QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
    }
    void inlineLatexToggleKeepsCurrencyLiteral(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);canvas->setTool("text");
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,canvas->mapToScene(QPointF(400,220)).toPoint());
        auto* source=findVisualItem(window->contentItem(),"textSource");QVERIFY(source);QTRY_VERIFY(source->hasActiveFocus());
        const auto currency=QStringLiteral("Investiu R$ 8.000,00 e recebeu R$ 10.464,98.");source->setProperty("text",currency);
        auto* latex=findVisualItem(window->contentItem(),"inlineLatexButton");QVERIFY(latex);QVERIFY(latex->isVisible());
        QVERIFY(!latex->property("checked").toBool());
        QVERIFY(!source->property("latexEnabled").toBool());QVERIFY(source->hasActiveFocus());QCOMPARE(source->property("text").toString(),currency);
        QVERIFY(!canvas->isEnabled()); // Drawing is suspended while typing; navigation must still work.
        QVERIFY(QMetaObject::invokeMethod(source,"select",Q_ARG(int,0),Q_ARG(int,8)));
        const auto wheel=[&](Qt::KeyboardModifiers modifiers,int angle,QPoint pixels={},bool overText=true){
            const auto position=overText?source->mapToScene({source->width()/2,source->height()/2}):canvas->mapToScene({800,450});
            QWheelEvent event(position,window->mapToGlobal(position.toPoint()),pixels,{0,angle},Qt::NoButton,modifiers,Qt::NoScrollPhase,false);QCoreApplication::sendEvent(window,&event);
        };
        const auto zoom=canvas->zoom();wheel(Qt::NoModifier,120);QVERIFY(canvas->zoom()>zoom);
        wheel(Qt::NoModifier,-120,{},false);QVERIFY(std::abs(canvas->zoom()-zoom)<1e-8);
        const auto center=canvas->viewportCenter();const auto sourcePosition=source->mapToScene({0,0});const double scale=zoom*96/25.4;
        wheel(Qt::AltModifier,-120);QCOMPARE(canvas->zoom(),zoom);QCOMPARE(canvas->viewportCenter().y(),center.y());QVERIFY(std::abs(canvas->viewportCenter().x()-center.x()-60/scale)<1e-8);
        QVERIFY(std::abs(source->mapToScene({0,0}).x()-sourcePosition.x()+60)<1e-8);
        wheel(Qt::AltModifier,120,{},false);QVERIFY(QLineF(canvas->viewportCenter(),center).length()<1e-8);
        wheel(Qt::AltModifier,0,{-20,0});QCOMPARE(canvas->viewportCenter().y(),center.y());QVERIFY(std::abs(canvas->viewportCenter().x()-center.x()-20/scale)<1e-8);
        QCOMPARE(source->property("text").toString(),currency);QVERIFY(source->hasActiveFocus());QCOMPARE(source->property("selectionStart").toInt(),0);QCOMPARE(source->property("selectionEnd").toInt(),8);QVERIFY(controller.page()->texts.empty());
        QTest::keyClick(window,Qt::Key_Return,Qt::ControlModifier);QTRY_COMPARE(controller.page()->texts.size(),std::size_t(1));
        const auto& text=controller.page()->texts[0];QVERIFY(!text.latexEnabled);QVERIFY(text.math.empty());QCOMPARE(QString::fromStdString(text.source),currency);
        QVERIFY(!controller.textValues(QString::fromStdString(text.id))["latexEnabled"].toBool());
        controller.undo();QVERIFY(controller.page()->texts.empty());controller.redo();QVERIFY(!controller.page()->texts[0].latexEnabled);
        QVERIFY(!controller.sessionLatexEnabled());QVERIFY(!controller.defaultLatexEnabled());
        const auto beginBox=[&]{
            canvas->setTool("text");
            QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,canvas->mapToScene(QPointF(400,350)).toPoint());
        };
        beginBox();QTRY_VERIFY(source->hasActiveFocus());QVERIFY(!source->property("latexEnabled").toBool());
        QTest::keyClick(window,Qt::Key_Escape);
        controller.addPage();beginBox();QTRY_VERIFY(source->hasActiveFocus());QVERIFY(!source->property("latexEnabled").toBool());
        QTest::keyClick(window,Qt::Key_Escape);
        controller.selectPage(0);beginBox();QTRY_VERIFY(source->hasActiveFocus());QVERIFY(!source->property("latexEnabled").toBool());
        // ToolOptionsBar recreates its controls when leaving text mode.
        latex=findVisualItem(window->contentItem(),"inlineLatexButton");
        QVERIFY(latex);QVERIFY(latex->isVisible());QVERIFY(latex->isEnabled());
        QVERIFY(!latex->property("checked").toBool());
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,latex->mapToScene({latex->width()/2,latex->height()/2}).toPoint());
        QVERIFY(controller.sessionLatexEnabled());QTest::keyClick(window,Qt::Key_Escape);
        beginBox();QTRY_VERIFY(source->hasActiveFocus());QVERIFY(source->property("latexEnabled").toBool());
        QTest::keyClick(window,Qt::Key_Escape);
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void drawnInlineTextAndFormatting(){
        // The offscreen Windows platform only enumerates application fonts.
        // Register system fonts explicitly so this test also exercises scrolling.
#ifdef Q_OS_WIN
        if(QGuiApplication::platformName()=="offscreen")for(const auto& font:QStringList{"arial.ttf","times.ttf","calibri.ttf","consola.ttf","segoeui.ttf","tahoma.ttf","verdana.ttf","georgia.ttf"})QFontDatabase::addApplicationFont(QDir(qEnvironmentVariable("WINDIR","C:/Windows")).filePath("Fonts/"+font));
#endif
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);canvas->setTool("text");
        QSignalSpy boxes(canvas,&CanvasItem::textBoxRequested);
        const auto start=canvas->mapToScene(QPointF(400,220)).toPoint(),end=start+QPoint(260,120);
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start);QTest::mouseMove(window,end);
        QVERIFY(canvas->selectionRect().width()>200);
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,end);QCOMPARE(boxes.size(),1);
        const auto box=boxes[0][0].toRectF();
        auto* inlineEditor=window->findChild<QObject*>("inlineTextEditor");QVERIFY(inlineEditor);QTRY_VERIFY(inlineEditor->property("active").toBool());
        auto* dialog=window->findChild<QObject*>("textDialog");QVERIFY(dialog);QVERIFY(!dialog->property("visible").toBool());
        auto* source=findVisualItem(window->contentItem(),"textSource");QVERIFY(source);QTRY_VERIFY(source->hasActiveFocus());
        for(const char c:std::string("Aula de geometria"))QTest::keyClick(window,c);
        QVERIFY(QMetaObject::invokeMethod(source,"select",Q_ARG(int,0),Q_ARG(int,4)));
        auto* bold=findVisualItem(window->contentItem(),"inlineBoldButton");QVERIFY(bold);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,bold->mapToScene({bold->width()/2,bold->height()/2}).toPoint());
        auto* textDocument=source->property("textDocument").value<QObject*>();QVERIFY(textDocument);
        QVERIFY(controller.textEmphasis(textDocument,0,4)["bold"].toBool());QVERIFY(!controller.textEmphasis(textDocument,5,7)["bold"].toBool());
        QVERIFY(QMetaObject::invokeMethod(source,"select",Q_ARG(int,8),Q_ARG(int,16)));
        QTest::keyClick(window,Qt::Key_I,Qt::ControlModifier);
        QVERIFY(controller.textEmphasis(textDocument,8,16)["italic"].toBool());QVERIFY(!controller.textEmphasis(textDocument,0,4)["italic"].toBool());
        QDir().mkpath("screenshots");QVERIFY(window->grabWindow().save("screenshots/text-inline-cursive.png"));
        QVERIFY(!findVisualItem(window->contentItem(),"textFormatButton"));
        QVERIFY(window->grabWindow().save("screenshots/text-formatting.png"));
        QVERIFY(!controller.fontFamilies().empty());QVERIFY(controller.fontFamilies().contains(controller.defaultTextFont()));
        auto* fontSelector=findVisualItem(window->contentItem(),"toolbarTextFont");QVERIFY(fontSelector);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,fontSelector->mapToScene({fontSelector->width()/2,fontSelector->height()/2}).toPoint());
        auto* fontPopup=window->findChild<QObject*>("fontPickerPopup");QVERIFY(fontPopup);QTRY_VERIFY(fontPopup->property("opened").toBool());
        auto* fontList=findVisualItem(fontPopup->property("contentItem").value<QQuickItem*>(),"fontList");QVERIFY(fontList);QTRY_VERIFY(fontList->property("count").toInt()>6);
        QTest::qWait(100);
        auto* firstFont=findVisualItem(window->contentItem(),"fontOption_0");QVERIFY(firstFont);
        auto* firstFontBackground=findVisualItem(window->contentItem(),"fontOptionBackground_0");QVERIFY(firstFontBackground);
        const auto idleFontColor=firstFontBackground->property("color").value<QColor>();
        QTest::mouseMove(window,firstFont->mapToScene({firstFont->width()/2,firstFont->height()/2}).toPoint());
        QTRY_VERIFY(firstFont->property("hovered").toBool());
        QVERIFY(firstFontBackground->property("color").value<QColor>()!=idleFontColor);
        QVERIFY(firstFont->clip());
        auto* firstPreview=findVisualItem(window->contentItem(),"fontPreview_0");QVERIFY(firstPreview);QVERIFY(firstPreview->clip());
        QVERIFY(firstPreview->height()<firstFont->height());
        QVERIFY(window->grabWindow().save("screenshots/text-font-picker.png"));
        const auto wheelPosition=fontList->mapToScene({fontList->width()/2,fontList->height()/2});
        QTest::mouseMove(window,wheelPosition.toPoint());
        QTest::qWait(50);
        QWheelEvent wheel(wheelPosition,window->mapToGlobal(wheelPosition.toPoint()),{},QPoint(0,-120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QCoreApplication::sendEvent(window,&wheel);
        QTRY_VERIFY2(fontList->property("contentY").toDouble()>0,qPrintable(QString("wheel %1,%2; view %3x%4; content %5; accepted %6").arg(wheelPosition.x()).arg(wheelPosition.y()).arg(fontList->width()).arg(fontList->height()).arg(fontList->property("contentHeight").toDouble()).arg(wheel.isAccepted())));
        const double wheelEnd=fontList->property("contentY").toDouble();
        QVERIFY(!fontList->property("flicking").toBool());
        QTest::qWait(350);
        QCOMPARE(fontList->property("contentY").toDouble(),wheelEnd);
        QWheelEvent preciseWheel(wheelPosition,window->mapToGlobal(wheelPosition.toPoint()),QPoint(0,-17),{},Qt::NoButton,Qt::NoModifier,Qt::ScrollUpdate,false);
        QCoreApplication::sendEvent(window,&preciseWheel);
        QCOMPARE(fontList->property("contentY").toDouble(),wheelEnd+17.);
        auto* fontScrollBar=findVisualItem(window->contentItem(),"fontScrollBar");QVERIFY(fontScrollBar);
        fontList->setProperty("contentY",0.);
        QTest::qWait(100);
        const auto thumbStart=fontScrollBar->mapToScene({fontScrollBar->width()/2,5}).toPoint();
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,thumbStart);
        for(int step=1;step<=20;++step){
            QTest::mouseMove(window,thumbStart+QPoint(0,int((fontScrollBar->height()-15)*step/20)),10);
            QCoreApplication::processEvents();
        }
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,thumbStart+QPoint(0,int(fontScrollBar->height()-15)));
        QVERIFY(fontList->property("contentY").toDouble()>fontList->property("contentHeight").toDouble()/2);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,QPoint(600,170));
        QTRY_VERIFY(!fontPopup->property("visible").toBool());QVERIFY(!dialog->property("visible").toBool());
        QTest::qWait(180);QVERIFY(inlineEditor->property("active").toBool());
        QVERIFY(QMetaObject::invokeMethod(fontSelector,"clicked"));
        QTRY_VERIFY(fontPopup->property("opened").toBool());
        QVERIFY(window->grabWindow().save("screenshots/text-font-picker.png"));
        const auto selectedFont=controller.fontFamilies().contains("DejaVu Sans")?QString("DejaVu Sans"):QString("Lobster Two");
        auto* fontSearch=findVisualItem(window->contentItem(),"fontSearchField");QVERIFY(fontSearch);fontSearch->setProperty("text",selectedFont);
        QTRY_VERIFY(fontList->property("count").toInt()>0);QTRY_VERIFY(fontSearch->hasActiveFocus());
        QTest::keyClick(window,Qt::Key_Return);QTRY_VERIFY(!fontPopup->property("visible").toBool());
        QVERIFY(inlineEditor->property("draft").toMap()["fontFamily"].toString().contains(selectedFont));
        // A partial selection changes only its character formatting.
        QVERIFY(QMetaObject::invokeMethod(source,"selectAll"));
        auto* size=findVisualItem(window->contentItem(),"toolbarTextSize");QVERIFY(size);size->setProperty("editText","20");QVERIFY(QMetaObject::invokeMethod(size,"accepted"));QTRY_VERIFY(source->hasActiveFocus());
        QDir().mkpath("screenshots");QVERIFY(window->grabWindow().save("screenshots/text-inline-editing.png"));
        QTest::keyClick(window,Qt::Key_Return,Qt::ControlModifier);QTRY_VERIFY(!inlineEditor->property("active").toBool());QCOMPARE(controller.page()->texts.size(),std::size_t(1));
        const auto text=controller.page()->texts[0];QCOMPARE(text.source,std::string("Aula de geometria"));QCOMPARE(text.fontFamily,selectedFont.toStdString());QCOMPARE(text.fontSizePt,20.);QCOMPARE(text.boxWidthMm,box.width());
        // An explicit size applies to every run, including plain text.
        QCOMPARE(text.formats.size(),std::size_t(4));
        QCOMPARE(text.formats[0],(TextFormat{0,4,true,false,{},20.}));
        QCOMPARE(text.formats[1],(TextFormat{4,4,false,false,{},20.}));
        QCOMPARE(text.formats[2],(TextFormat{8,8,false,true,{},20.}));
        QCOMPARE(text.formats[3],(TextFormat{16,1,false,false,{},20.}));
        const auto formatted=ProjectStore::deserialize(ProjectStore::serialize(Project{newId(),"Formatted text","now","now",{*controller.page()}}));QVERIFY(formatted);QCOMPARE(formatted.project.pages[0].texts[0].formats,text.formats);
        QVERIFY(length(text.corners[0]-Point{box.x(),box.y()})<1e-8);QCOMPARE(canvas->selectedCount(),1);
        canvas->editSelectedText();QTRY_VERIFY(inlineEditor->property("active").toBool());source->setProperty("text","Texto revisado");
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,canvas->mapToScene(QPointF(200,150)).toPoint());QTRY_VERIFY(!inlineEditor->property("active").toBool());QCOMPARE(controller.page()->texts[0].source,std::string("Texto revisado"));
        controller.undo();QCOMPARE(controller.page()->texts[0].source,text.source);controller.redo();
        controller.save();QTRY_VERIFY(!controller.dirty());const auto loaded=ProjectStore::load(controller.recentProjects()[0].toMap()["path"].toString());QVERIFY(loaded);QCOMPARE(loaded.project.pages[0].texts[0].boxWidthMm,box.width());
        canvas->editSelectedText();QTRY_VERIFY(inlineEditor->property("active").toBool());source->setProperty("text","Texto salvo ao fechar");
        window->close();QTRY_VERIFY(!window->isVisible());
        const auto closed=ProjectStore::load(controller.recentProjects()[0].toMap()["path"].toString());QVERIFY(closed);QCOMPARE(closed.project.pages[0].texts[0].source,std::string("Texto salvo ao fechar"));
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void milestone3BackgroundAndText(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newProject("Milestone 3","A4",210,297,false,"Pontilhado");controller.setTheme("Dark");
        QCOMPARE(controller.page()->backgroundStyle.gridType,GridType::Dots);controller.applyBackgroundPreset("Isométrico");QCOMPARE(controller.page()->backgroundStyle.gridType,GridType::Isometric);
        controller.undo();QCOMPARE(controller.page()->backgroundStyle.gridType,GridType::Dots);controller.redo();
        auto custom=controller.background();custom["spacingX"]=7;custom["spacingY"]=9;controller.setBackground(custom);controller.saveBackgroundPreset("Grade de aula",custom);
        QVERIFY(controller.backgroundPresets().size()>9);controller.applyBackgroundPreset("Grade de aula");QCOMPARE(controller.page()->backgroundStyle.spacingY,9.);
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);canvas->setPenLineStyle("dotted");canvas->setDotSpacing(3.5);
        QCOMPARE(canvas->penLineStyle(),QString("dotted"));canvas->setTool("text");QSignalSpy request(canvas,&CanvasItem::textBoxRequested);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,canvas->mapToScene(QPointF(400,220)).toPoint());QTRY_COMPARE(request.size(),1);
        auto* dialog=window->findChild<QObject*>("inlineTextEditor");QVERIFY(dialog);QTRY_VERIFY(dialog->property("active").toBool());
        auto* editor=findVisualItem(window->contentItem(),"textSource");QVERIFY(editor);editor->setProperty("text","Aula de geometria");
        QDir().mkpath("screenshots");QVERIFY(window->grabWindow().save("screenshots/milestone3-inline-text.png"));QVERIFY(QMetaObject::invokeMethod(dialog,"cancel"));
        controller.upsertText({},QPointF(30,40),{{"source","Aula de geometria\nTexto editável"},{"fontSizePt",22},{"fontFamily","DejaVu Sans"},{"bold",true},{"alignment",1},{"color","#397ce0"}});
        QTRY_VERIFY(!controller.textBusy());QVERIFY2(controller.textError().isEmpty(),qPrintable(controller.textError()));QCOMPARE(controller.page()->texts.size(),std::size_t(1));
        const auto id=QString::fromStdString(controller.page()->texts[0].id);QCOMPARE(controller.textValues(id)["fontSizePt"].toDouble(),22.);QVERIFY(!controller.image(id.toStdString()).isNull());
        controller.undo();QVERIFY(controller.page()->texts.empty());controller.redo();QCOMPARE(controller.page()->texts.size(),std::size_t(1));
        auto values=controller.textValues(id);values["source"]="Texto revisado";values["italic"]=true;controller.upsertText(id,{},values);QTRY_VERIFY(!controller.textBusy());QVERIFY(controller.page()->texts[0].italic);controller.undo();QVERIFY(!controller.page()->texts[0].italic);controller.redo();
        QTRY_VERIFY(!dialog->property("visible").toBool());QTest::qWait(200);QVERIFY(window->grabWindow().save("screenshots/milestone3-dark-text.png"));
        auto* background=window->findChild<QObject*>("backgroundOptions");QVERIFY(background);QVERIFY(QMetaObject::invokeMethod(background,"open"));QTRY_VERIFY(background->property("opened").toBool());
        for(int i=0;i<9;++i){const auto* swatch=findVisualItem(window->contentItem(),"backgroundColor_"+QString::number(i));QVERIFY(swatch);const auto x=swatch->mapToScene(QPointF(swatch->width(),0)).x();QVERIFY(x<=window->width());}
        QVERIFY(window->grabWindow().save("screenshots/milestone3-background.png"));
        window->resize(520,640);QTest::qWait(200);
        const auto panelRight=double(window->width());
        double firstRow=0;bool wrapped=false;
        for(int i=0;i<9;++i){const auto* swatch=findVisualItem(window->contentItem(),"backgroundColor_"+QString::number(i));QVERIFY(swatch);const auto corner=swatch->mapToScene(QPointF(swatch->width(),0));QVERIFY(corner.x()<panelRight);if(i==0)firstRow=corner.y();else wrapped|=corner.y()>firstRow;}
        QVERIFY(wrapped);QVERIFY(window->grabWindow().save("screenshots/milestone3-background-small.png"));
        window->resize(1200,800);QTest::qWait(200);
        auto* choose=findVisualItem(window->contentItem(),"customBackgroundColorButton");QVERIFY(choose);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,choose->mapToScene(QPointF(choose->width()/2,choose->height()/2)).toPoint());
        auto* colorDialog=window->findChild<QObject*>("backgroundColorDialog");QVERIFY(colorDialog);QTRY_VERIFY(colorDialog->property("opened").toBool());QVERIFY(background->property("visible").toBool());QVERIFY(!canvas->isEnabled());
        QVERIFY(window->grabWindow().save("screenshots/milestone3-color-picker.png"));QVERIFY(QMetaObject::invokeMethod(colorDialog,"close"));QTRY_VERIFY(!colorDialog->property("visible").toBool());QVERIFY(QMetaObject::invokeMethod(background,"close"));
        controller.upsertText({},QPointF(30,70),{{"source","Área $\\pi r^2$\n$$\\int_a^b f(x)dx$$"},{"fontSizePt",20},{"color","#263345"}});QTRY_VERIFY(!controller.textBusy());QVERIFY2(controller.textError().isEmpty(),qPrintable(controller.textError()));QCOMPARE(controller.page()->texts.size(),std::size_t(2));QCOMPARE(controller.page()->texts.back().math.size(),std::size_t(2));QVERIFY(!controller.mathGeometry(controller.page()->texts.back().id).empty());
        QTest::qWait(200);QVERIFY(window->grabWindow().save("screenshots/milestone3-latex.png"));
        const auto file=directory.filePath("m3.board");controller.saveAs(QUrl::fromLocalFile(file));QTRY_VERIFY(!controller.dirty());controller.openPath(file);QTRY_VERIFY(!controller.loading());QCOMPARE(controller.page()->texts[0].source,std::string("Texto revisado"));QCOMPARE(controller.page()->backgroundStyle.spacingX,7.);
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void toolbarBlurUpdatesWithoutSettlingDelay(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);
        engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        if(!controller.toolbarBlurSupported())QSKIP("Backdrop blur requires the Qt Quick Effects module.");
        if(window->rendererInterface()->graphicsApi()==QSGRendererInterface::Software)QSKIP("Backdrop blur needs the GPU renderer.");
        auto* toolbar=findVisualItem(window->contentItem(),"floatingToolbar");QVERIFY(toolbar);
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);canvas->setZoom(2);
        auto background=controller.background();background["gridType"]=int(GridType::None);background["color"]="#000000";controller.setBackground(background);
        const QPoint sample=toolbar->mapToScene({toolbar->width()/2,8}).toPoint();
        const auto before=window->grabWindow();QVERIFY(!before.isNull());
        // Grab the next rendered frame immediately: a debounce would retain black.
        background["color"]="#ffffff";controller.setBackground(background);
        const auto after=window->grabWindow();QVERIFY(!after.isNull());
        QVERIFY(after.pixelColor(sample).lightness()>before.pixelColor(sample).lightness()+30);
        auto* settings=window->findChild<QObject*>("settingsDialog");QVERIFY(settings);
        QVERIFY(QMetaObject::invokeMethod(settings,"open"));
        auto* toggle=findVisualItem(window->contentItem(),"disableToolbarBlurSwitch");QVERIFY(toggle);
        toggle->setProperty("checked",true);QVERIFY(QMetaObject::invokeMethod(toggle,"toggled"));
        QVERIFY(controller.disableToolbarBlur());QVERIFY(toolbar->property("plainAppearance").toBool());
        QCOMPARE(toolbar->property("color").value<QColor>().alpha(),255);
        toggle->setProperty("checked",false);QVERIFY(QMetaObject::invokeMethod(toggle,"toggled"));
        QVERIFY(!controller.disableToolbarBlur());QVERIFY(!toolbar->property("plainAppearance").toBool());
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void toolbarBlurOptionFollowsSupport(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);
        engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* settings=window->findChild<QObject*>("settingsDialog");QVERIFY(settings);
        QVERIFY(QMetaObject::invokeMethod(settings,"open"));QTRY_VERIFY(settings->property("opened").toBool());
        auto* toggle=findVisualItem(window->contentItem(),"disableToolbarBlurSwitch");QVERIFY(toggle);
        QCOMPARE(toggle->isVisible(),controller.toolbarBlurSupported());
        QCOMPARE(toggle->parentItem()->isVisible(),controller.toolbarBlurSupported());
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void toolbarBlurSupportIsDetectedOnceFromImports(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);
        QSignalSpy supportChanges(&controller,&AppController::toolbarBlurSupportChanged);
        engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        QQmlComponent probe(&engine,QUrl("qrc:/qml/toolbars/ToolbarBlur.qml"),QQmlComponent::PreferSynchronous);
        QCOMPARE(controller.toolbarBlurSupported(),probe.isReady());
        const auto supported=controller.toolbarBlurSupported();const auto changes=supportChanges.count();
        controller.detectToolbarBlurSupport(engine.rootObjects().first());
        QCOMPARE(controller.toolbarBlurSupported(),supported);QCOMPARE(supportChanges.count(),changes);
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void toolbarBlurSupportAcceptsAvailableModuleOnOlderBuild(){
        // A stand-in module exercises runtime import detection even when the
        // build machine only has Qt 6.4. It does not test GPU blur rendering.
        QTemporaryDir directory;const auto moduleDir=directory.filePath("imports/QtQuick/Effects");QVERIFY(QDir().mkpath(moduleDir));
        QFile qmldir(moduleDir+"/qmldir");QVERIFY(qmldir.open(QIODevice::WriteOnly));
        qmldir.write("module QtQuick.Effects\nMultiEffect 1.0 MultiEffect.qml\n");qmldir.close();
        QFile effect(moduleDir+"/MultiEffect.qml");QVERIFY(effect.open(QIODevice::WriteOnly));
        effect.write("import QtQuick\nItem { property Item source; property bool blurEnabled; property int blurMax; property real blur; property bool autoPaddingEnabled; property bool maskEnabled; property Item maskSource }\n");effect.close();
        AppController controller(nullptr,directory.filePath("data"));QQmlApplicationEngine engine;
        engine.addImportPath(directory.filePath("imports"));QSignalSpy warnings(&engine,&QQmlEngine::warnings);
        engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());QVERIFY(controller.toolbarBlurSupported());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(window);QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* settings=window->findChild<QObject*>("settingsDialog");QVERIFY(settings);
        QVERIFY(QMetaObject::invokeMethod(settings,"open"));QTRY_VERIFY(settings->property("opened").toBool());
        auto* toggle=findVisualItem(window->contentItem(),"disableToolbarBlurSwitch");QVERIFY(toggle);QVERIFY(toggle->isVisible());
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void toolbarBlurPreferencePersists(){
        QTemporaryDir directory;
        { AppController controller(nullptr,directory.path());QVERIFY(!controller.disableToolbarBlur());
          controller.setDisableToolbarBlur(true);QVERIFY(!controller.reducedEffects());QVERIFY(controller.shutdown()); }
        { AppController controller(nullptr,directory.path());QVERIFY(controller.disableToolbarBlur());
          controller.setDisableToolbarBlur(false);QVERIFY(controller.shutdown()); }
        { AppController controller(nullptr,directory.path());QVERIFY(!controller.disableToolbarBlur());QVERIFY(controller.shutdown()); }
    }
    void uiAndMouseStroke(){
        QTemporaryDir dataDirectory;QVERIFY(dataDirectory.isValid());
        AppController controller(nullptr,dataDirectory.path());QQmlApplicationEngine engine;
        QSignalSpy warnings(&engine,&QQmlEngine::warnings);
        engine.rootContext()->setContextProperty("App",&controller);
        engine.load(QUrl("qrc:/qml/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto* newButton=window->findChild<QQuickItem*>("newProjectButton");QVERIFY(newButton);
        auto* label=newButton->property("contentItem").value<QQuickItem*>();QVERIFY(label);
        QCOMPARE(label->property("color").value<QColor>(),QColor("#ffffff"));
        QDir().mkpath("screenshots");
        QTest::qWait(100);QVERIFY(window->grabWindow().save("screenshots/home-light.png"));
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,newButton->mapToScene(QPointF(newButton->width()/2,newButton->height()/2)).toPoint());
        auto* dialog=window->findChild<QObject*>("newProjectDialog");QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        auto* nameInput=window->findChild<QQuickItem*>("projectNameInput");QVERIFY(nameInput);nameInput->setProperty("text","Test desktop");
        QTest::qWait(200);QVERIFY(window->grabWindow().save("screenshots/new-project.png"));
        auto* createButton=window->findChild<QQuickItem*>("createProjectButton");QVERIFY(createButton);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,createButton->mapToScene(QPointF(createButton->width()/2,createButton->height()/2)).toPoint());
        QTRY_VERIFY(controller.active());
        QCOMPARE(controller.projectName(),QString("Test desktop"));
        QTRY_VERIFY(!controller.busy());
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);
        QTRY_VERIFY(canvas->zoom()>0);
        QTRY_VERIFY(canvas->isEnabled());
        const auto page=controller.page();QVERIFY(page);QCOMPARE(page->size.widthMm,210.);
        const QPoint start=canvas->mapToScene(QPointF(canvas->width()/2,canvas->height()/2)).toPoint();
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start);
        for(int i=1;i<=12;++i)QTest::mouseMove(window,start+QPoint(i*4,i*2),2);
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,start+QPoint(48,24));
        QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        QVERIFY(controller.page()->strokes.front().samples.size()>2);
        const auto points=controller.page()->strokes.front().samples;
        canvas->zoomBy(1.5);QCOMPARE(controller.page()->strokes.front().samples.front().position.x,points.front().position.x);
        controller.undo();QVERIFY(controller.page()->strokes.empty());controller.redo();QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        QTest::qWait(100);QVERIFY(window->grabWindow().save("screenshots/editor-light.png"));
        auto* options=findVisualItem(window->contentItem(),"toolOptionsBar");QVERIFY(options);QVERIFY(options->isVisible());
        QTest::qWait(200);QVERIFY(window->grabWindow().save("screenshots/pen-options.png"));QVERIFY(canvas->isEnabled());
        controller.setTheme("Dark");QTest::qWait(200);QCOMPARE(controller.pageColor(),QColor("#ffffff"));
        QVERIFY(window->grabWindow().save("screenshots/editor-dark.png"));
        auto* settings=window->findChild<QObject*>("settingsDialog");QVERIFY(settings);QVERIFY(QMetaObject::invokeMethod(settings,"open"));
        QTest::qWait(200);QVERIFY(window->grabWindow().save("screenshots/settings-dark.png"));QVERIFY(QMetaObject::invokeMethod(settings,"close"));
        controller.setTheme("Light");
        QTemporaryDir dir;QVERIFY(dir.isValid());const auto path=dir.filePath("desktop.board");
        controller.saveAs(QUrl::fromLocalFile(path));QTRY_VERIFY(!controller.busy());
        QVERIFY(!controller.dirty());controller.home();QVERIFY(!controller.active());
        controller.openPath(path);QTRY_VERIFY(!controller.loading());QVERIFY(controller.active());
        QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        QCOMPARE(controller.page()->strokes.front().samples.size(),points.size());
        QCOMPARE(warnings.count(),0);
        QVERIFY(controller.shutdown());
    }
    void holdSmoothingKeepsTabletCurveAsInkAndRespectsShortcut(){
        for(const bool remapped:{false,true}){
            QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();controller.setHoldDelay(250);controller.setRecognitionEnabled(!remapped);
            InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(800);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("pen");
            const int key=remapped?Qt::Key_F8:Qt::Key_S;if(remapped)QVERIFY(controller.commands()->setShortcut("smoothCurve","F8").isEmpty());
            bool found=false;for(const auto& value:controller.commands()->entries())if(value.toMap()["id"]=="smoothCurve")found=true;QVERIFY(found);
            QPointingDevice pen("Graph pen",982,QInputDevice::DeviceType::Stylus,QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,1);
            const auto send=[&](QEvent::Type type,Point point,double pressure){const auto local=canvas.screenPoint({point.x,point.y});QTabletEvent event(type,&pen,local,local,pressure,0,0,0,0,0,Qt::NoModifier,type==QEvent::TabletMove?Qt::NoButton:Qt::LeftButton,type==QEvent::TabletRelease?Qt::NoButton:Qt::LeftButton);QCoreApplication::sendEvent(&canvas,&event);};
            const auto pressKey=[&]{QKeyEvent event(QEvent::KeyPress,key,Qt::NoModifier);canvas.keyPressEvent(&event);};
            if(!remapped)pressKey();send(QEvent::TabletPress,{40,70},.3);
            Point end;for(int i=1;i<=100;++i){end={40+i*.6,70+10*std::sin(i*.06)+(i%2?.3:-.3)};send(QEvent::TabletMove,end,.3+i*.005);}
            if(remapped)pressKey();
            QTRY_VERIFY_WITH_TIMEOUT(canvas.interactionHint().contains("Curva suavizada"),1500);
            QKeyEvent release(QEvent::KeyRelease,key,Qt::NoModifier);canvas.keyReleaseEvent(&release);
            send(QEvent::TabletRelease,end,0);QVERIFY(controller.page()->shapes.empty());QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
            const auto saved=controller.page()->strokes.front();QVERIFY(length(saved.samples.front().position-Point{40,70})<1e-8);QVERIFY(length(saved.samples.back().position-end)<1e-8);
            QVERIFY(saved.samples.back().pressure>saved.samples.front().pressure+.3);
            controller.undo();QVERIFY(controller.page()->strokes.empty());controller.redo();QCOMPARE(controller.page()->strokes.front().samples.size(),saved.samples.size());
            QVERIFY(controller.shutdown());
        }
    }
    void markerShapeCornersAndCapsHaveUniformOpacity(){
        QTemporaryDir dir;
        AppController controller(nullptr,dir.path());
        controller.newDefault();controller.setRecognitionEnabled(true);controller.setHoldDelay(250);
        auto background=controller.background();
        background["gridType"]=int(GridType::None);background["color"]="#ffffff";
        controller.setBackground(background);
        QQuickWindow window;window.resize(1000,800);
        auto* canvas=new CanvasItem(window.contentItem());
        canvas->setWidth(1000);canvas->setHeight(800);canvas->setController(&controller);canvas->fitPage();
        canvas->setTool("marker");canvas->setMarkerWidth(10);canvas->setMarkerColor(Qt::red);canvas->setMarkerOpacity(.4);
        ShapeObject box;box.id=newId();box.kind=ShapeKind::Polygon;
        box.vertices={{30,30},{100,30},{100,75},{30,75}};
        box.style.rgba=0xff000066;box.style.minWidthMm=box.style.maxWidthMm=10;box.fillOpacity=.1;
        controller.addShape(box);
        window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto screen=[&](double x){return canvas->screenPoint({x,100}).toPoint();};
        QTest::mousePress(&window,Qt::LeftButton,Qt::NoModifier,screen(30));
        for(int i=1;i<=35;++i)QTest::mouseMove(&window,screen(30+i*2));
        QTRY_VERIFY_WITH_TIMEOUT(!canvas->segmentGuide().isEmpty(),1500);
        const auto check=[&](const QImage& image,bool preview){
            QVERIFY(!image.isNull());
            for(QPointF p:{QPointF(30,30),QPointF(100,75),QPointF(65,28),QPointF(65,32),
                           QPointF(28,100),QPointF(32,100),QPointF(65,100),QPointF(98,100),QPointF(102,100)}){
                const auto pos=preview?QPointF(p.x()*image.width()/controller.pageWidth(),p.y()*image.height()/controller.pageHeight())
                                      :canvas->screenPoint(p)*(double(image.width())/window.width());
                const auto pixel=image.pixelColor(pos.toPoint());
                QVERIFY2(std::abs(pixel.green()-153)<5,qPrintable(QString("(%1,%2) %3").arg(p.x()).arg(p.y()).arg(pixel.name())));
            }
        };
        check(window.grabWindow(),false);
        QTest::mouseRelease(&window,Qt::LeftButton,Qt::NoModifier,screen(100));
        QCOMPARE(controller.page()->shapes.size(),2u);
        check(window.grabWindow(),false);
        check(pageReadingPreview(*controller.page()).image,true);
        QVERIFY(controller.shutdown());
    }
    void markerHoldRecognizesShapesAndPreservesInk(){
        QTemporaryDir directory;
        AppController controller(nullptr,directory.path());
        controller.newDefault();
        controller.setRecognitionEnabled(true);
        controller.setHoldDelay(250);
        InspectableCanvas canvas;
        canvas.setWidth(1000);canvas.setHeight(800);canvas.setController(&controller);canvas.restorePageView();
        canvas.setTool("marker");
        canvas.setMarkerWidth(6);
        canvas.setMarkerOpacity(.4);
        canvas.setMarkerColor(QColor("#23ab45"));
        const auto send=[&](QEvent::Type type,Point point){
            const auto p=canvas.screenPoint({point.x,point.y});
            QMouseEvent event(type,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,
                              type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);
            if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);
            else if(type==QEvent::MouseMove)canvas.mouseMoveEvent(&event);
            else canvas.mouseReleaseEvent(&event);
        };
        const auto line=[&]{
            send(QEvent::MouseButtonPress,{30,30});
            for(int i=1;i<=50;++i)send(QEvent::MouseMove,{30.+i,30});
        };
        line();
        QTRY_VERIFY_WITH_TIMEOUT(!canvas.segmentGuide().isEmpty(),1500);
        send(QEvent::MouseButtonRelease,{80,30});
        QCOMPARE(controller.page()->shapes.size(),1u);
        const auto& shape=controller.page()->shapes.front();
        QCOMPARE(shape.kind,ShapeKind::Line);
        QCOMPARE(shape.style.rgba,0x23ab4566u);
        QCOMPARE(shape.style.minWidthMm,6.);
        QCOMPARE(shape.style.maxWidthMm,6.);
        controller.undo();
        QCOMPARE(controller.page()->strokes.size(),1u);
        QVERIFY(controller.page()->strokes.front().marker);
        controller.redo();
        QCOMPARE(controller.page()->shapes.size(),1u);
        send(QEvent::MouseButtonPress,{100,80});
        for(int i=1;i<=180;++i){
            const double angle=i*2*std::numbers::pi/180;
            send(QEvent::MouseMove,{80+20*std::cos(angle),80+20*std::sin(angle)});
        }
        QTRY_VERIFY_WITH_TIMEOUT(canvas.interactionHint().contains("reconhecid"),1500);
        send(QEvent::MouseButtonRelease,{100,80});
        QCOMPARE(controller.page()->shapes.size(),2u);
        QCOMPARE(controller.page()->shapes.back().kind,ShapeKind::Circle);
        QCOMPARE(controller.page()->shapes.back().style.rgba,0x23ab4566u);
        controller.setRecognitionEnabled(false);
        line();
        QTest::qWait(500);
        send(QEvent::MouseButtonRelease,{80,30});
        QCOMPARE(controller.page()->shapes.size(),2u);
        QCOMPARE(controller.page()->strokes.size(),1u);
        QVERIFY(controller.page()->strokes.front().marker);
        QVERIFY(controller.shutdown());
    }
    void repeatedPaintingStaysInkAndSingleCircleStillRecognizes(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();controller.setHoldDelay(250);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(800);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("pen");
        const auto send=[&](QEvent::Type type,Point point){const auto p=canvas.screenPoint({point.x,point.y});QMouseEvent event(type,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseMove)canvas.mouseMoveEvent(&event);else canvas.mouseReleaseEvent(&event);};
        send(QEvent::MouseButtonPress,{52,50});for(int i=1;i<=480;++i){const double angle=i*2*std::numbers::pi/120;send(QEvent::MouseMove,{50+2*std::cos(angle),50+2*std::sin(angle)});}
        QTest::qWait(600);QVERIFY(!canvas.interactionHint().contains("reconhecid"));send(QEvent::MouseButtonRelease,{52,50});QVERIFY(controller.page()->shapes.empty());QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        send(QEvent::MouseButtonPress,{100,80});for(int i=1;i<=180;++i){const double angle=i*2*std::numbers::pi/180;send(QEvent::MouseMove,{80+20*std::cos(angle),80+20*std::sin(angle)});}
        QTRY_VERIFY_WITH_TIMEOUT(canvas.interactionHint().contains("reconhecid"),1500);
        // S can also rescue an already recognized preview before pen-up.
        QKeyEvent press(QEvent::KeyPress,Qt::Key_S,Qt::NoModifier);canvas.keyPressEvent(&press);QTRY_VERIFY_WITH_TIMEOUT(canvas.interactionHint().contains("Curva suavizada"),1500);
        send(QEvent::MouseButtonRelease,{100,80});QKeyEvent release(QEvent::KeyRelease,Qt::Key_S,Qt::NoModifier);canvas.keyReleaseEvent(&release);QVERIFY(controller.page()->shapes.empty());QCOMPARE(controller.page()->strokes.size(),std::size_t(2));
        // The held shortcut must not leak into the next stroke.
        send(QEvent::MouseButtonPress,{100,80});for(int i=1;i<=180;++i){const double angle=i*2*std::numbers::pi/180;send(QEvent::MouseMove,{80+20*std::cos(angle),80+20*std::sin(angle)});}
        QTRY_VERIFY_WITH_TIMEOUT(canvas.interactionHint().contains("reconhecid"),1500);send(QEvent::MouseButtonRelease,{100,80});QCOMPARE(controller.page()->shapes.size(),std::size_t(1));QCOMPARE(controller.page()->shapes.front().kind,ShapeKind::Circle);
        QVERIFY(controller.shutdown());
    }
    void holdRecognizesSmoothCurves(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());QQmlApplicationEngine engine;
        QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);
        engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        controller.newDefault();QTRY_VERIFY(!controller.busy());
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);QTRY_VERIFY(canvas->isEnabled());
        const auto center=canvas->mapToScene({canvas->width()/2,canvas->height()/2-100}).toPoint();
        for(const auto kind:{ShapeKind::Circle,ShapeKind::Ellipse}){
            std::vector<QPoint> points;
            for(int i=0;i<=180;++i){const double a=2*3.141592653589793*i/180;
                const double rx=kind==ShapeKind::Circle?50+2*std::sin(3*a):80;
                const double ry=kind==ShapeKind::Circle?rx:8;
                points.push_back(center+QPoint(qRound(rx*std::cos(a)),qRound(ry*std::sin(a))));
            }
            QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,points.front());
            for(std::size_t i=1;i<points.size();++i)QTest::mouseMove(window,points[i]);
            QTRY_VERIFY_WITH_TIMEOUT(canvas->interactionHint().contains("reconhecid"),2000);
            QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,points.back());
            QCOMPARE(controller.page()->shapes.back().kind,kind);
            if(kind==ShapeKind::Ellipse)QVERIFY(controller.page()->shapes.back().radiusX/controller.page()->shapes.back().radiusY>8);
            controller.undo();QVERIFY(!controller.page()->strokes.empty());controller.redo();
        }
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void regularPolygonAndIndependentFill(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());QQmlApplicationEngine engine;
        QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);
        engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        controller.newDefault();QTRY_VERIFY(!controller.busy());
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);QTRY_VERIFY(canvas->isEnabled());
        const auto origin=canvas->mapToScene({canvas->width()/2-70,canvas->height()/2-100}).toPoint();
        const std::array<QPointF,5> corners{{{60,0},{117,42},{95,109},{25,109},{3,42}}};
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,origin+corners[0].toPoint());
        for(std::size_t edge=0;edge<corners.size();++edge)for(int i=1;i<=30;++i){
            const double t=i/30.;auto point=corners[edge]+(corners[(edge+1)%corners.size()]-corners[edge])*t;
            if(edge==1)point.setX(point.x()+3*std::sin(3.141592653589793*t));
            QTest::mouseMove(window,origin+point.toPoint());
        }
        QTRY_VERIFY_WITH_TIMEOUT(canvas->interactionHint().contains("reconhecid"),2000);
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,origin+corners[0].toPoint());
        QCOMPARE(controller.page()->shapes.size(),std::size_t(1));
        QCOMPARE(controller.page()->shapes[0].kind,ShapeKind::Polygon);QCOMPARE(controller.page()->shapes[0].vertices.size(),std::size_t(5));
        controller.undo();QCOMPARE(controller.page()->strokes.size(),std::size_t(1));controller.redo();
        canvas->setTool("select");QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,origin+QPoint(55,50));
        QCOMPARE(canvas->selectionName(),QString("Polígono"));
        int vertices=0;for(const auto& handle:canvas->selectionHandles())if(handle.toMap()["type"]=="vertex")++vertices;
        QCOMPARE(vertices,5);
        const auto border=controller.page()->shapes[0].style.rgba;
        window->resize(1900,1000);QTest::qWait(100);
        auto* selectionBar=findVisualItem(window->contentItem(),"selectionOptionsBar");QVERIFY(selectionBar);QCoreApplication::processEvents();
        auto* widthField=findVisualItem(selectionBar,"selectedWidthField");QVERIFY(widthField);
        const auto fieldCenter=widthField->mapToScene({widthField->width()/2,widthField->height()/2}).toPoint();
        QTest::mouseMove(window,fieldCenter);QTRY_COMPARE(window->cursor().shape(),Qt::SizeHorCursor);
        auto* fillMenu=findVisualItem(selectionBar,"selectionFillColor");QVERIFY(fillMenu);QVERIFY(QMetaObject::invokeMethod(fillMenu,"clicked"));QCoreApplication::processEvents();
        const auto toggleFill=[&]{QTest::qWait(100);QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,fillMenu->mapToScene({fillMenu->width()/2,fillMenu->height()/2}).toPoint());};
        QTRY_VERIFY(fillMenu->property("popupOpen").toBool());toggleFill();QTRY_VERIFY(!fillMenu->property("popupOpen").toBool());toggleFill();QTRY_VERIFY(fillMenu->property("popupOpen").toBool());
        auto* picker=findVisualItem(window->contentItem(),"selectionFillColorPalette");QVERIFY(picker);
        auto* redFill=findVisualItem(picker,"paletteColor_3");QVERIFY(redFill);QVERIFY(redFill->isVisible());
        const auto fillColor=redFill->property("swatch").value<QColor>();
        const auto fillRgba=std::uint32_t(fillColor.red())<<24|std::uint32_t(fillColor.green())<<16|std::uint32_t(fillColor.blue())<<8|255u;
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,redFill->mapToScene({redFill->width()/2,redFill->height()/2}).toPoint());
        QCOMPARE(controller.page()->shapes[0].fillColor(),fillRgba);QCOMPARE(controller.page()->shapes[0].style.rgba,border);
        controller.undo();QVERIFY(!controller.page()->shapes[0].fillRgba);controller.redo();
        canvas->setSelectedColor(QColor("#397ce0"));QCOMPARE(controller.page()->shapes[0].style.rgba,std::uint32_t(0x397ce0ff));
        QCOMPARE(controller.page()->shapes[0].fillColor(),fillRgba);
        QCOMPARE(canvas->selectedFillColor().rgba(),fillColor.rgba());
        QVERIFY(fillMenu->property("popupOpen").toBool());
        auto* opacity=findVisualItem(window->contentItem(),"selectionFillColorOpacity");QVERIFY(opacity);QVERIFY(opacity->isVisible());
        const auto originalOpacity=canvas->selectedFill();
        const auto clickOpacity=[&](double x){QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,opacity->mapToScene({x,opacity->height()/2}).toPoint());};
        clickOpacity(1);QTRY_COMPARE(canvas->selectedFill(),0.);clickOpacity(opacity->width()-1);QTRY_COMPARE(canvas->selectedFill(),1.);
        QCOMPARE(controller.page()->shapes[0].fillOpacity,1.);QCOMPARE(controller.page()->shapes[0].style.rgba,std::uint32_t(0x397ce0ff));QCOMPARE(controller.page()->shapes[0].fillColor(),fillRgba);
        controller.undo();QTRY_COMPARE(canvas->selectedFill(),0.);controller.undo();QTRY_COMPARE(canvas->selectedFill(),originalOpacity);
        QDir().mkpath("screenshots");QVERIFY(window->grabWindow().save("screenshots/fill-opacity-dropdown.png"));toggleFill();QTRY_VERIFY(!fillMenu->property("popupOpen").toBool());
        // Editing a generic vertex is independent of the group resize handle.
        const auto handle=canvas->selectionHandles()[0].toMap();
        const auto vertexPoint=canvas->mapToScene({handle["x"].toDouble(),handle["y"].toDouble()}).toPoint();
        const auto oldVertex=controller.page()->shapes[0].vertices[0];
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,vertexPoint);
        QTest::mouseMove(window,vertexPoint+QPoint(-12,-5));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,vertexPoint+QPoint(-12,-5));
        QVERIFY(length(controller.page()->shapes[0].vertices[0]-oldVertex)>1);controller.undo();
        QVERIFY(length(controller.page()->shapes[0].vertices[0]-oldVertex)<1e-8);
        controller.setTheme("Dark");QTest::qWait(200);QDir().mkpath("screenshots");QVERIFY(window->grabWindow().save("screenshots/polygon-fill-panel.png"));
        const auto path=directory.filePath("polygon.board");controller.saveAs(QUrl::fromLocalFile(path));QTRY_VERIFY(!controller.busy());
        controller.home();controller.openPath(path);QTRY_VERIFY(!controller.loading());
        QCOMPARE(controller.page()->shapes[0].kind,ShapeKind::Polygon);QCOMPARE(controller.page()->shapes[0].fillColor(),fillRgba);
        QCOMPARE(controller.page()->shapes[0].style.rgba,std::uint32_t(0x397ce0ff));
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void shiftRecognitionAndManualPatterns(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());QQmlApplicationEngine engine;
        QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);
        engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        controller.newDefault();QTRY_VERIFY(!controller.busy());
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);QTRY_VERIFY(canvas->isEnabled());
        const auto start=canvas->mapToScene({canvas->width()/2-80,canvas->height()/2-100}).toPoint();
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start);
        for(int i=1;i<=20;++i)QTest::mouseMove(window,start+QPoint(i*6,0));
        QTest::keyPress(window,Qt::Key_Shift);
        QTRY_VERIFY_WITH_TIMEOUT(canvas->interactionHint().contains("reconhecid"),2000);
        QTest::keyRelease(window,Qt::Key_Shift);
        QVERIFY(!canvas->segmentGuide().isEmpty());
        const auto endpoint=start+QPoint(120,-47);QTest::mouseMove(window,endpoint);const auto freeAngle=canvas->segmentGuide()["angle"].toDouble();QVERIFY(freeAngle>15&&freeAngle<30);
        QTest::keyPress(window,Qt::Key_Control);QCOMPARE(canvas->segmentGuide()["angle"].toDouble(),15.);
        QTest::keyRelease(window,Qt::Key_Control);QVERIFY(std::abs(canvas->segmentGuide()["angle"].toDouble()-freeAngle)<1e-8);
        QTest::keyPress(window,Qt::Key_Control);QTest::mouseRelease(window,Qt::LeftButton,Qt::ControlModifier,endpoint);QTest::keyRelease(window,Qt::Key_Control);QVERIFY(canvas->segmentGuide().isEmpty());
        const auto delta=controller.page()->shapes[0].vertices[1]-controller.page()->shapes[0].vertices[0];QVERIFY(std::abs(std::atan2(-delta.y,delta.x)*180/std::numbers::pi-15)<1e-8);
        QCOMPARE(controller.page()->shapes[0].style.pattern,LinePattern::Dashed);
        controller.undo();QCOMPARE(controller.page()->strokes[0].style.pattern,LinePattern::Solid);
        controller.redo();QCOMPARE(controller.page()->shapes[0].style.pattern,LinePattern::Dashed);
        canvas->setTool("rectangle");auto* options=findVisualItem(window->contentItem(),"toolOptionsBar");QVERIFY(options);QCoreApplication::processEvents();
        auto* style=findVisualItem(options,"toolbarLineStyle");QVERIFY(style);
        QCOMPARE(style->property("displayText").toString(),QString("Contínuo"));
        QVERIFY(QMetaObject::invokeMethod(style,"activated",Q_ARG(int,1)));QCOMPARE(canvas->shapeLineStyle(),QString("dashed"));
        QCOMPARE(style->property("displayText").toString(),QString("Tracejado"));
        controller.setTheme("Dark");QTest::qWait(200);QDir().mkpath("screenshots");QVERIFY(window->grabWindow().save("screenshots/shape-options-styles.png"));
        canvas->setTool("circle");
        QTRY_VERIFY(canvas->isEnabled());QCOMPARE(canvas->tool(),QString("circle"));
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start+QPoint(0,90));
        QTest::mouseMove(window,start+QPoint(80,170));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,start+QPoint(80,170));
        QCOMPARE(controller.page()->shapes.size(),std::size_t(2));QCOMPARE(controller.page()->shapes[1].style.pattern,LinePattern::Dashed);
        canvas->setShapeLineStyle("dotted");canvas->setTool("rectangle");
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start+QPoint(100,90));
        QTest::mouseMove(window,start+QPoint(180,170));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,start+QPoint(180,170));
        QCOMPARE(controller.page()->shapes[2].style.pattern,LinePattern::Dotted);
        const auto path=directory.filePath("patterns.board");controller.saveAs(QUrl::fromLocalFile(path));QTRY_VERIFY(!controller.busy());
        controller.home();controller.openPath(path);QTRY_VERIFY(!controller.loading());
        QCOMPARE(controller.page()->shapes[0].style.pattern,LinePattern::Dashed);
        QCOMPARE(controller.page()->shapes[1].style.pattern,LinePattern::Dashed);
        auto* settings=window->findChild<QObject*>("settingsDialog");QVERIFY(settings);QVERIFY(QMetaObject::invokeMethod(settings,"open"));
        QTest::qWait(200);QVERIFY(settings->property("height").toDouble()<window->height());
        auto* hint=window->findChild<QObject*>("recognitionShiftHint");QVERIFY(hint);QVERIFY(hint->property("text").toString().contains("Shift"));
        QVERIFY(window->grabWindow().save("screenshots/settings-compact-dark.png"));
        controller.setTheme("Light");QTest::qWait(200);QVERIFY(window->grabWindow().save("screenshots/settings-compact-light.png"));
        window->resize(520,640);QTest::qWait(200);QVERIFY(settings->property("height").toDouble()<window->height());
        QVERIFY(window->grabWindow().save("screenshots/settings-compact-small.png"));
        QVERIFY(QMetaObject::invokeMethod(settings,"close"));
        QTRY_VERIFY(!settings->property("visible").toBool());
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());
    }
    void eraserPreviewRetainsLayerOrder(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());
        controller.newDefault();QTRY_VERIFY(!controller.busy());
        StrokeObject stroke{newId(),{},{{{10,30},0.5},{{80,30},0.5}}};controller.addStroke(stroke);
        QImage bitmap(80,80,QImage::Format_ARGB32);bitmap.fill(Qt::red);
        const auto path=directory.filePath("layer.png");QVERIFY(bitmap.save(path));
        controller.importImage(QUrl::fromLocalFile(path),{50,30});QTRY_COMPARE(controller.page()->images.size(),std::size_t(1));
        InspectableCanvas canvas;canvas.setWidth(800);canvas.setHeight(600);canvas.setController(&controller);canvas.fitPage();canvas.setTool("eraser");
        const double scale=canvas.zoom()*96/25.4;
        const QPointF point((800-210*scale)/2+20*scale,(600-297*scale)/2+30*scale);
        QMouseEvent press(QEvent::MouseButtonPress,point,point,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        canvas.mousePressEvent(&press);
        // Inspect the actual Scene Graph order during preview without requiring a GPU.
        std::unique_ptr<QSGNode> scene(canvas.updatePaintNode(nullptr,nullptr));
        auto* clip=scene->firstChild()->nextSibling();QVERIFY(clip);
        // The page grid is drawn below both fragments and the image.
        const int grid=controller.page()->backgroundStyle.gridType==GridType::None?0:1;
        QCOMPARE(clip->childCount(),grid+3);
        QCOMPARE(clip->lastChild()->type(),QSGNode::TransformNodeType);
        QMouseEvent release(QEvent::MouseButtonRelease,point,point,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
        canvas.mouseReleaseEvent(&release);
        scene.reset(canvas.updatePaintNode(scene.release(),nullptr));
        QCOMPARE(scene->firstChild()->nextSibling()->lastChild()->type(),QSGNode::TransformNodeType);
        QVERIFY(controller.shutdown());
    }
    void clipboardPngPreservesColorsAndTransparency(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QImage bitmap(64,32,QImage::Format_ARGB32_Premultiplied);bitmap.fill(Qt::transparent);
        {QPainter painter(&bitmap);painter.fillRect(QRect(4,4,56,24),QColor(235,190,100,80));painter.fillRect(QRect(12,8,3,16),QColor(242,201,102));}
        auto imported=encodeImage(bitmap,{48,44},controller.page()->size);imported.object.corners={{40,40},{56,40},{56,48},{40,48}};controller.cacheImage(imported.object.id,bitmap);controller.changeObjects({{{},CanvasObject(imported.object)}},CommandKind::AddObject);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(800);canvas.setController(&controller);canvas.restorePageView();canvas.selectText(QString::fromStdString(imported.object.id));
        const auto verify=[&]{
            canvas.copySelection();const auto* mime=QGuiApplication::clipboard()->mimeData();QVERIFY(mime);QCOMPARE(mime->formats().first(),QString("image/png"));QVERIFY(mime->hasImage());
            const auto png=QImage::fromData(mime->data("image/png"),"PNG");QVERIFY(!png.isNull());QCOMPARE(png.pixelColor(0,0).alpha(),0);
            const auto center=png.pixelColor(png.width()/2,png.height()/2);QCOMPARE(center.alpha(),80);QVERIFY(std::abs(center.red()-235)<=2);QVERIFY(std::abs(center.green()-190)<=2);QVERIFY(std::abs(center.blue()-100)<=2);
            const auto native=qvariant_cast<QImage>(mime->imageData());QCOMPARE(native.format(),QImage::Format_ARGB32);QCOMPARE(native.pixelColor(native.width()/2,native.height()/2),center);
            const auto loaded=ProjectStore::deserialize(mime->data("application/x-scalar-selection"));QVERIFY2(loaded,qPrintable(loaded.error));QCOMPARE(loaded.project.pages[0].images.size(),std::size_t(1));
#ifdef Q_OS_WIN
            const auto windowsPng=mime->data("application/x-qt-windows-mime;value=\"PNG\"");QCOMPARE(QImage::fromData(windowsPng,"PNG"),png);
            if(QGuiApplication::platformName()=="windows"){
                const auto format=RegisterClipboardFormatW(L"PNG");QVERIFY(IsClipboardFormatAvailable(format));
                IDataObject* clipboard=nullptr;HRESULT readResult=CLIPBRD_E_CANT_OPEN;
                QTRY_VERIFY_WITH_TIMEOUT(SUCCEEDED(readResult)||SUCCEEDED(readResult=OleGetClipboard(&clipboard)),5000);QVERIFY(clipboard);
                FORMATETC request{};request.cfFormat=CLIPFORMAT(format);request.dwAspect=DVASPECT_CONTENT;request.lindex=-1;request.tymed=TYMED_HGLOBAL;
                STGMEDIUM medium{};const auto status=clipboard->GetData(&request,&medium);QByteArray bytes;
                if(SUCCEEDED(status)){
                    const auto* memory=static_cast<const char*>(GlobalLock(medium.hGlobal));if(memory){bytes=QByteArray(memory,int(GlobalSize(medium.hGlobal)));GlobalUnlock(medium.hGlobal);}
                    ReleaseStgMedium(&medium);
                }
                clipboard->Release();QCOMPARE(status,HRESULT(S_OK));QCOMPARE(QImage::fromData(bytes,"PNG"),png);
            }
#endif
        };
        verify();
        canvas.setTool("fragment");
        const auto send=[&](QEvent::Type type,QPointF point){const auto local=canvas.screenPoint(point);QMouseEvent event(type,local,local,Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else canvas.mouseReleaseEvent(&event);};
        send(QEvent::MouseButtonPress,{40,40});send(QEvent::MouseButtonRelease,{56,48});QVERIFY(canvas.fragmentSelected());verify();
        QGuiApplication::clipboard()->clear();QVERIFY(controller.shutdown());
    }
    void imageSelectionUsesSurvivingPixelsIncludingSavedMasks(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QImage bitmap(200,1000,QImage::Format_ARGB32_Premultiplied);bitmap.fill(Qt::red);
        auto imported=encodeImage(bitmap,{60,140},controller.page()->size);auto image=imported.object;image.corners={{40,40},{80,40},{80,240},{40,240}};
        // Repeated mask resampling can leave one alpha level of invisible
        // residue below the surviving strip. Hit testing treats 254 as erased.
        QImage mask(200,900,QImage::Format_ARGB32_Premultiplied);mask.fill(QColor(0,0,0,254));QByteArray bytes;QBuffer buffer(&bytes);QVERIFY(buffer.open(QIODevice::WriteOnly));QVERIFY(mask.save(&buffer,"PNG"));
        image.eraseMask=EraseMask{{{40,60},{80,60},{80,240},{40,240}},std::make_shared<const std::vector<std::uint8_t>>(bytes.begin(),bytes.end()),200,900,{}};prepareEraseMask(*image.eraseMask,mask);
        controller.cacheImage(image.id,bitmap);controller.changeObjects({{{},CanvasObject(image)}},CommandKind::AddObject);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(800);canvas.setController(&controller);canvas.restorePageView();canvas.selectText(QString::fromStdString(image.id));
        const auto frame=canvas.selectionFrame();QVERIFY2(frame.height()<frame.width()*.52,"Erased tail must not extend selection to the original bottom edge");
        const auto send=[&](QEvent::Type type,QPointF point){QMouseEvent event(type,point,point,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseMove)canvas.mouseMoveEvent(&event);else canvas.mouseReleaseEvent(&event);};
        canvas.setTool("select");const auto start=canvas.screenPoint({60,50});send(QEvent::MouseButtonPress,start);send(QEvent::MouseMove,start+QPointF(30,15));
        QVERIFY(std::abs(canvas.selectionFrame().height()-frame.height())<1e-8);send(QEvent::MouseButtonRelease,start+QPointF(30,15));QVERIFY(std::abs(canvas.selectionFrame().height()-frame.height())<1e-8);
        controller.undo();QVERIFY(std::abs(canvas.selectionFrame().height()-frame.height())<1e-8);
        canvas.beginImageCrop();QVERIFY(canvas.imageCropping());QVERIFY(canvas.selectionFrame().height()>frame.height()*9);canvas.cancelImageCrop();QVERIFY(std::abs(canvas.selectionFrame().height()-frame.height())<1e-8);
        Project project;project.id=newId();project.name="Existing mask";project.pages.push_back(*controller.page());const auto loaded=ProjectStore::deserialize(ProjectStore::serialize(project));QVERIFY(loaded);QCOMPARE(loaded.project.pages.front().images.front().corners,image.corners);
        canvas.setTool("fragment");send(QEvent::MouseButtonPress,canvas.screenPoint({40,40}));send(QEvent::MouseButtonRelease,canvas.screenPoint({60,60}));QVERIFY(canvas.fragmentSelected());canvas.deleteSelection();
        QCOMPARE(controller.page()->images.size(),std::size_t(1));const auto trimmed=controller.page()->images.front();QVERIFY(trimmed.pixelHeight<=101);QVERIFY(bounds(CanvasObject(trimmed)).bottom<=60.2);
        canvas.setTool("select");canvas.selectText(QString::fromStdString(trimmed.id));QVERIFY(canvas.selectionFrame().height()<frame.height()*1.02);
        QVERIFY(controller.shutdown());
    }
    void fragmentCutsTrimImageBoundsAndPreserveUndo(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QImage bitmap(200,200,QImage::Format_ARGB32_Premultiplied);bitmap.fill(Qt::red);
        auto imported=encodeImage(bitmap,{60,60},controller.page()->size);auto original=imported.object;original.corners={{40,40},{80,40},{80,80},{40,80}};
        controller.cacheImage(original.id,bitmap);controller.changeObjects({{{},CanvasObject(original)}},CommandKind::AddObject);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(800);canvas.setController(&controller);canvas.restorePageView();
        const auto send=[&](QEvent::Type type,QPointF point){const auto p=canvas.screenPoint(point);QMouseEvent event(type,p,p,Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else canvas.mouseReleaseEvent(&event);};
        const auto cut=[&](QPointF from,QPointF to){canvas.setTool("fragment");send(QEvent::MouseButtonPress,from);send(QEvent::MouseButtonRelease,to);QVERIFY(canvas.fragmentSelected());canvas.cutSelection();};
        cut({35,35},{85,60});QCOMPARE(controller.page()->images.size(),std::size_t(1));
        const auto after=controller.page()->images.front();const auto box=bounds(CanvasObject(after));
        QCOMPARE(box.left,40.);QCOMPARE(box.right,80.);QVERIFY(std::abs(box.top-60)<.3);QCOMPARE(box.bottom,80.);
        QCOMPARE(after.pixelWidth,200);QVERIFY(after.pixelHeight<=101);QVERIFY(after.id!=original.id);QCOMPARE(controller.image(after.id).size(),QSize(after.pixelWidth,after.pixelHeight));
        canvas.setTool("select");canvas.selectText(QString::fromStdString(after.id));QVERIFY(canvas.selectionFrame().height()<canvas.selectionFrame().width()*.51);
        controller.undo();QCOMPARE(controller.page()->images.front().corners,original.corners);QCOMPARE(controller.image(original.id),bitmap);
        controller.redo();QCOMPARE(controller.page()->images.front().corners,after.corners);
        cut({35,70},{85,85});const auto middle=controller.page()->images.front();QVERIFY(middle.pixelHeight<=51);QVERIFY(bounds(CanvasObject(middle)).bottom<=70.3);
        Project project;project.id=newId();project.name="Trimmed";project.pages.push_back(*controller.page());const auto loaded=ProjectStore::deserialize(ProjectStore::serialize(project));QVERIFY(loaded);QCOMPARE(loaded.project.pages.front().images.front().corners,middle.corners);
        cut({35,35},{85,85});QVERIFY(controller.page()->images.empty());controller.undo();QCOMPARE(controller.page()->images.front().corners,middle.corners);
        QGuiApplication::clipboard()->clear();QVERIFY(controller.shutdown());
    }
    void maskedImageDragRetainsRasterTextures(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        QImage bitmap(800,800,QImage::Format_ARGB32_Premultiplied);bitmap.fill(Qt::red);auto imported=encodeImage(bitmap,{70,70},controller.page()->size);
        auto image=imported.object;image.corners={{40,40},{100,40},{100,100},{40,100}};image.erasedRegions={{{50,50},{60,50},2,false}};
        controller.cacheImage(image.id,bitmap);controller.changeObjects({{{},CanvasObject(image)}},CommandKind::AddObject);
        QQuickWindow window;window.resize(800,700);auto* canvas=new ZoomInspectableCanvas(window.contentItem());canvas->setWidth(800);canvas->setHeight(700);canvas->setController(&controller);canvas->fitPage();canvas->setTool("select");
        window.show();QVERIFY(QTest::qWaitForWindowExposed(&window));QVERIFY(!window.grabWindow().isNull());QVERIFY(!canvas->textures.empty());
        std::vector<std::unique_ptr<QSignalSpy>> destroyed;for(const auto& tile:canvas->textures)destroyed.push_back(std::make_unique<QSignalSpy>(tile.first,&QObject::destroyed));
        const auto send=[&](QEvent::Type type,QPointF point){QMouseEvent event(type,point,point,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas->mousePressEvent(&event);else if(type==QEvent::MouseMove)canvas->mouseMoveEvent(&event);else canvas->mouseReleaseEvent(&event);};
        const auto start=canvas->screenPoint({80,80});send(QEvent::MouseButtonPress,start);
        for(int i=1;i<=15;++i){send(QEvent::MouseMove,start+QPointF(i*2,i));QVERIFY(!window.grabWindow().isNull());for(const auto& spy:destroyed)QCOMPARE(spy->count(),0);}
        send(QEvent::MouseButtonRelease,start+QPointF(30,15));QVERIFY(length(controller.page()->images.front().corners[0]-image.corners[0])>1);
        controller.undo();QCOMPARE(controller.page()->images.front().corners,image.corners);controller.redo();QVERIFY(length(controller.page()->images.front().corners[0]-image.corners[0])>1);
        window.hide();delete canvas;QVERIFY(controller.shutdown());
    }
    void rectangularFragmentsCopyMoveAndLeavePersistentHoles(){
        for(const auto kind:{QString("image"),QString("shape"),QString("stroke"),QString("marker")}){
            QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
            CanvasObject original;
            if(kind=="image"){
                QImage bitmap(200,200,QImage::Format_ARGB32_Premultiplied);bitmap.fill(Qt::red);auto imported=encodeImage(bitmap,{60,60},controller.page()->size);
                imported.object.corners={{40,40},{80,40},{80,80},{40,80}};original=imported.object;controller.cacheImage(imported.object.id,bitmap);
            }else if(kind=="shape"){
                ShapeObject shape;shape.id=newId();shape.kind=ShapeKind::Rectangle;shape.vertices={{40,40},{80,40},{80,80},{40,80}};shape.fillOpacity=1;shape.style.rgba=0xff0000ff;original=shape;
            }else{
                StrokeObject stroke;stroke.id=newId();stroke.samples={{{40,60},1},{{80,60},1}};stroke.style.rgba=0xff0000ff;stroke.style.minWidthMm=stroke.style.maxWidthMm=6;stroke.marker=kind=="marker";original=stroke;
            }
            controller.changeObjects({{{},original}},CommandKind::AddObject);
            InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(800);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("fragment");
            const auto send=[&](QEvent::Type type,Point point){const auto p=canvas.screenPoint({point.x,point.y});QMouseEvent event(type,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseMove)canvas.mouseMoveEvent(&event);else canvas.mouseReleaseEvent(&event);};
            const auto select=[&]{canvas.setTool("fragment");send(QEvent::MouseButtonPress,{50,55});send(QEvent::MouseMove,{70,65});send(QEvent::MouseButtonRelease,{70,65});};
            select();QVERIFY(canvas.fragmentSelected());QCOMPARE(objects(*controller.page()).size(),std::size_t(1));
            canvas.copySelection();const auto* mime=QGuiApplication::clipboard()->mimeData();QVERIFY(mime->hasImage());QVERIFY(mime->hasFormat("application/x-scalar-selection"));
            const auto patch=qvariant_cast<QImage>(mime->imageData());QVERIFY(!patch.isNull());QVERIFY(patch.pixelColor(patch.width()/2,patch.height()/2).red()>200);
            if(kind=="stroke"||kind=="marker")QCOMPARE(patch.pixelColor(0,0).alpha(),0);
            canvas.clearSelection();QVERIFY(!canvas.fragmentSelected());QCOMPARE(objects(*controller.page()).size(),std::size_t(1));
            select();send(QEvent::MouseButtonPress,{60,60});send(QEvent::MouseMove,{100,100});send(QEvent::MouseButtonRelease,{100,100});
            QCOMPARE(objects(*controller.page()).size(),std::size_t(2));QCOMPARE(canvas.selectedCount(),1);QVERIFY(!canvas.fragmentSelected());
            const auto source=findObject(*controller.page(),objectId(original));QVERIFY(source);QVERIFY(std::visit([](const auto& item){if constexpr(requires{item.eraseMask;})return item.eraseMask.has_value();else return false;},*source));
            QVERIFY(!hitTest(*source,{60,60},0));QVERIFY(hitTest(*source,{45,60},0));
            const auto paint=[](const Page& page){QImage image(840,1188,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);QPainter painter(&image);painter.scale(4,4);const auto error=paintPage(painter,page,4);painter.end();return std::pair{image,error};};
            const auto [moved,error]=paint(*controller.page());QVERIFY2(error.isEmpty(),qPrintable(error));QCOMPARE(moved.pixelColor(240,240),QColor(Qt::white));QVERIFY(moved.pixelColor(400,400).red()>200);QVERIFY(moved.pixelColor(400,400).green()<20);
            Project project;project.id=newId();project.name="Fragments";project.pages.push_back(*controller.page());const auto path=directory.filePath("fragment.scalar");QVERIFY(ProjectStore::save(path,project).isEmpty());const auto loaded=ProjectStore::load(path);QVERIFY2(loaded,qPrintable(loaded.error));const auto [saved,savedError]=paint(loaded.project.pages[0]);QVERIFY(savedError.isEmpty());QCOMPARE(saved.pixelColor(240,240),QColor(Qt::white));QCOMPARE(saved.pixelColor(400,400),moved.pixelColor(400,400));
            controller.undo();QCOMPARE(objects(*controller.page()).size(),std::size_t(1));const auto restored=findObject(*controller.page(),objectId(original));QVERIFY(restored);QVERIFY(hitTest(*restored,{60,60},0));controller.redo();QCOMPARE(objects(*controller.page()).size(),std::size_t(2));QVERIFY(controller.shutdown());
        }
        QGuiApplication::clipboard()->clear();
    }
    void fragmentSelectionKeepsExistingErasureAndLockedObjects(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        ShapeObject locked;locked.id=newId();locked.kind=ShapeKind::Rectangle;locked.vertices={{40,40},{80,40},{80,80},{40,80}};locked.fillOpacity=1;locked.style.rgba=0x0000ffff;locked.properties.locked=true;
        auto source=locked;source.id=newId();source.properties.locked=false;source.properties.zIndex=1;source.style.rgba=0xff0000ff;source.erasedRegions={{{55,60},{55,60},1,false}};
        QImage mask(32,32,QImage::Format_ARGB32_Premultiplied);mask.fill(Qt::black);QByteArray data;QBuffer buffer(&data);QVERIFY(buffer.open(QIODevice::WriteOnly));QVERIFY(mask.save(&buffer,"PNG"));
        source.eraseMask=EraseMask{{{45,44},{49,44},{49,48},{45,48}},std::make_shared<const std::vector<std::uint8_t>>(data.begin(),data.end()),32,32,std::make_shared<const std::vector<std::uint8_t>>(1024,255)};
        controller.changeObjects({{{},CanvasObject(locked)},{{},CanvasObject(source)}},CommandKind::AddObject);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(800);canvas.setController(&controller);canvas.restorePageView();canvas.setTool("fragment");
        const auto send=[&](QEvent::Type type,Point point){const auto p=canvas.screenPoint({point.x,point.y});QMouseEvent event(type,p,p,type==QEvent::MouseMove?Qt::NoButton:Qt::LeftButton,type==QEvent::MouseButtonRelease?Qt::NoButton:Qt::LeftButton,Qt::NoModifier);if(type==QEvent::MouseButtonPress)canvas.mousePressEvent(&event);else if(type==QEvent::MouseMove)canvas.mouseMoveEvent(&event);else canvas.mouseReleaseEvent(&event);};
        send(QEvent::MouseButtonPress,{50,55});send(QEvent::MouseButtonRelease,{70,65});QVERIFY(canvas.fragmentSelected());canvas.copySelection();const auto bitmap=qvariant_cast<QImage>(QGuiApplication::clipboard()->mimeData()->imageData());QVERIFY(!bitmap.isNull());QCOMPARE(bitmap.pixelColor(bitmap.width()/4,bitmap.height()/2).alpha(),0);
        send(QEvent::MouseButtonPress,{60,60});send(QEvent::MouseMove,{100,100});send(QEvent::MouseButtonRelease,{100,100});
        QCOMPARE(controller.page()->shapes.size(),std::size_t(2));QVERIFY(!controller.page()->shapes[0].eraseMask);QVERIFY(controller.page()->shapes[0].properties.locked);
        const auto cut=findObject(*controller.page(),source.id);QVERIFY(cut);QVERIFY(!hitTest(*cut,{47,46},0));QVERIFY(!hitTest(*cut,{60,60},0));
        controller.undo();const auto restored=findObject(*controller.page(),source.id);QVERIFY(restored);QVERIFY(!hitTest(*restored,{47,46},0));QVERIFY(hitTest(*restored,{60,60},0));QGuiApplication::clipboard()->clear();QVERIFY(controller.shutdown());
    }
    void fragmentDragPreviewsHoleAndCanBeCancelled(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        // Image nodes render on both the software and GPU test backends.
        QImage bitmap(240,200,QImage::Format_ARGB32_Premultiplied);bitmap.fill(Qt::red);auto imported=encodeImage(bitmap,{70,85},controller.page()->size);imported.object.corners={{40,60},{100,60},{100,110},{40,110}};controller.cacheImage(imported.object.id,bitmap);controller.changeObjects({{{},CanvasObject(imported.object)}},CommandKind::AddObject);
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());window->resize(1400,1000);QVERIFY(QTest::qWaitForWindowExposed(window));QCoreApplication::processEvents();auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);canvas->fitPage();canvas->setTool("fragment");
        const auto point=[&](QPointF p){return canvas->mapToScene(canvas->screenPoint(p)).toPoint();};
        QTRY_VERIFY(window->grabWindow().pixelColor(point({65,80})).green()<40);
        const auto select=[&]{QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,point({50,70}));QTest::mouseMove(window,point({80,95}));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,point({80,95}));};
        select();QTRY_VERIFY(canvas->fragmentSelected());QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,point({65,80}));QTest::mouseMove(window,point({140,160}));
        QTRY_COMPARE(window->grabWindow().pixelColor(point({65,80})),QColor(Qt::white));QVERIFY(window->grabWindow().pixelColor(point({140,160})).red()>200);QVERIFY(window->grabWindow().pixelColor(point({140,160})).green()<40);QVERIFY(!controller.page()->images[0].eraseMask);QCOMPARE(controller.page()->images.size(),std::size_t(1));
        QTest::keyClick(window,Qt::Key_Escape);QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,point({140,160}));QVERIFY(!canvas->fragmentSelected());QTRY_VERIFY(window->grabWindow().pixelColor(point({65,80})).green()<40);QVERIFY(!controller.page()->images[0].eraseMask);QCOMPARE(controller.page()->images.size(),std::size_t(1));
        select();QTRY_VERIFY(canvas->fragmentSelected());QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,point({65,80}));QTest::mouseMove(window,point({140,160}));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,point({140,160}));QCOMPARE(controller.page()->images.size(),std::size_t(2));QVERIFY(controller.page()->images[0].eraseMask);QTRY_COMPARE(window->grabWindow().pixelColor(point({65,80})),QColor(Qt::white));
        QVERIFY(warnings.isEmpty());QVERIFY(controller.shutdown());
    }
    void fragmentToolbarShortcutsAndContextMenu(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        ShapeObject shape;shape.id=newId();shape.kind=ShapeKind::Rectangle;shape.vertices={{40,60},{100,60},{100,110},{40,110}};shape.fillOpacity=1;shape.style.rgba=0x397ce0ff;controller.addShape(shape);
        QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());window->resize(1500,1000);QVERIFY(QTest::qWaitForWindowExposed(window));auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);
        QCoreApplication::processEvents();canvas->fitPage();
        auto* button=findVisualItem(window->contentItem(),"fragmentToolButton");QVERIFY(button);QVERIFY(QMetaObject::invokeMethod(button,"clicked"));QCOMPARE(canvas->tool(),QString("fragment"));
        auto* hint=findVisualItem(window->contentItem(),"fragmentToolHint");QVERIFY(hint);QTRY_VERIFY(hint->isVisible());QTRY_VERIFY(hint->property("text").toString().startsWith("Arraste para selecionar"));QTRY_VERIFY(hint->width()>100);
        auto* separator=findVisualItem(window->contentItem(),"toolNameSeparator");QVERIFY(separator);QTRY_VERIFY(hint->mapToScene({0,0}).x()>separator->mapToScene({0,0}).x());QVERIFY(hint->mapToScene({0,0}).y()<100);
        QVERIFY(!findVisualItem(window->contentItem(),"editorStatusText")->isVisible());QVERIFY(window->grabWindow().save("screenshots/fragment-toolbar-hint.png"));

        const auto point=[&](QPointF p){return canvas->mapToScene(canvas->screenPoint(p)).toPoint();};
        const auto select=[&]{canvas->setTool("fragment");QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,point({50,70}));QTest::mouseMove(window,point({80,95}));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,point({80,95}));};
        select();QTRY_VERIFY(canvas->fragmentSelected());auto* frame=findVisualItem(window->contentItem(),"fragmentSelectionFrame");QVERIFY(frame);QVERIFY(frame->isVisible());QVERIFY(frame->property("animating").toBool());const auto phase=frame->property("dashOffset").toDouble();QTRY_VERIFY(frame->property("dashOffset").toDouble()!=phase);
        QTest::keyClick(window,Qt::Key_C,Qt::ControlModifier);QVERIFY(QGuiApplication::clipboard()->mimeData()->hasImage());QVERIFY(!controller.page()->shapes[0].eraseMask);
        QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,point({65,80}));auto* menu=window->findChild<QObject*>("selectionContextMenu");QVERIFY(menu);QTRY_VERIFY(menu->property("opened").toBool());
        for(const auto* name:{"contextCopySelectionButton","contextCutSelectionButton","contextPasteSelectionButton","contextClearSelectionButton"})QVERIFY(findVisualItem(window->contentItem(),name));
        auto* clear=findVisualItem(window->contentItem(),"contextClearSelectionButton");QVERIFY(QMetaObject::invokeMethod(clear,"clicked"));QTRY_VERIFY(!canvas->fragmentSelected());QVERIFY(!controller.page()->shapes[0].eraseMask);QTRY_VERIFY(!menu->property("visible").toBool());
        select();QTRY_VERIFY(canvas->fragmentSelected());QTest::keyClick(window,Qt::Key_X,Qt::ControlModifier);QTRY_VERIFY(!canvas->fragmentSelected());QVERIFY(controller.page()->shapes[0].eraseMask);
        controller.undo();QVERIFY(!controller.page()->shapes[0].eraseMask);
        const auto destination=point({140,150});QTest::mouseMove(window,destination);QCursor::setPos(window->mapToGlobal(destination));const auto expected=canvas->pastePosition();
        QTest::keyClick(window,Qt::Key_V,Qt::ControlModifier);QTRY_COMPARE(controller.page()->images.size(),std::size_t(1));const auto b=bounds(CanvasObject(controller.page()->images[0]));QVERIFY(std::abs((b.left+b.right)/2-expected.x())<1e-6);QVERIFY(std::abs((b.top+b.bottom)/2-expected.y())<1e-6);
        QTest::mouseClick(window,Qt::RightButton,Qt::NoModifier,point({160,200}));QTRY_VERIFY(menu->property("opened").toBool());auto* paste=findVisualItem(window->contentItem(),"contextPasteSelectionButton");QVERIFY(paste);QVERIFY(QMetaObject::invokeMethod(paste,"clicked"));QTRY_COMPARE(controller.page()->images.size(),std::size_t(2));const auto pasted=bounds(CanvasObject(controller.page()->images.back()));QVERIFY(std::abs((pasted.left+pasted.right)/2-160)<.5);QVERIFY(std::abs((pasted.top+pasted.bottom)/2-200)<.5);
        QVERIFY(warnings.isEmpty());QGuiApplication::clipboard()->clear();QVERIFY(controller.shutdown());
    }
    void pasteUsesMousePositionForObjectsAndExternalImages(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        StrokeObject stroke;stroke.id=newId();stroke.samples={{{40,40},1},{{60,50},1}};controller.addStroke(stroke);
        InspectableCanvas canvas;canvas.setWidth(1000);canvas.setHeight(800);canvas.setController(&controller);canvas.restorePageView();canvas.selectText(QString::fromStdString(stroke.id));canvas.copySelection();
        const auto hover=[&](QPointF point){const auto local=canvas.screenPoint(point);QHoverEvent event(QEvent::HoverMove,local,local,local);canvas.hoverMoveEvent(&event);};
        for(const double zoom:{.5,2.}){
            canvas.setZoom(zoom);hover({135,110});canvas.pasteSelection();const auto b=bounds(CanvasObject(controller.page()->strokes.back()));QVERIFY(std::abs((b.left+b.right)/2-135)<1e-6);QVERIFY(std::abs((b.top+b.bottom)/2-110)<1e-6);
        }
        QImage image(80,40,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::green);QGuiApplication::clipboard()->setImage(image);hover({90,180});canvas.pasteSelection();QTRY_COMPARE(controller.page()->images.size(),std::size_t(1));const auto b=bounds(CanvasObject(controller.page()->images.back()));QVERIFY(std::abs((b.left+b.right)/2-90)<1e-6);QVERIFY(std::abs((b.top+b.bottom)/2-180)<1e-6);
        QGuiApplication::clipboard()->clear();QVERIFY(controller.shutdown());
    }
    void denseBoardResizeReusesSceneUntilRelease(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newProject("Resize","A4",210,297,false,"Sem grade");
        std::vector<ObjectChange> changes;
        for(int i=0;i<2000;++i){
            StrokeObject stroke;stroke.id=newId();stroke.properties.zIndex=i;
            for(int j=0;j<64;++j)stroke.samples.push_back({{10.+i%50+j*.05,10.+i/50+j*.03},.8});
            changes.push_back({{},CanvasObject(std::move(stroke))});
        }
        controller.changeObjects(std::move(changes),CommandKind::AddObject);
        QQuickWindow window;window.resize(1600,900);
        InspectableCanvas canvas(window.contentItem());canvas.setWidth(1100);canvas.setHeight(800);canvas.setController(&controller);
        std::unique_ptr<QSGNode> scene(canvas.updatePaintNode(nullptr,nullptr));
        auto* first=scene->firstChild()->nextSibling()->firstChild();QVERIFY(first);
        const auto measure=[&](bool resizing){
            canvas.setViewportResizing(resizing);scene.reset(canvas.updatePaintNode(scene.release(),nullptr));
            QElapsedTimer timer;timer.start();
            for(int i=0;i<80;++i){canvas.setWidth(1000+(i%20)*10);scene.reset(canvas.updatePaintNode(scene.release(),nullptr));}
            return timer.nsecsElapsed();
        };
        const auto normal=measure(false),cached=measure(true);
        qInfo("2000 strokes / 128000 samples, 80 resize syncs: normal %.2f ms, cached %.2f ms",normal/1e6,cached/1e6);
        QVERIFY(cached<normal);QCOMPARE(scene->firstChild()->nextSibling()->firstChild(),first);
        // Edits invalidate the snapshot during a gesture; release restores the
        // normal refinement path. Growing the viewport must retain all objects.
        StrokeObject extra;extra.id=newId();extra.samples={{{190,20},1},{{195,30},1}};controller.addStroke(extra);
        scene.reset(canvas.updatePaintNode(scene.release(),nullptr));
        QCOMPARE(scene->firstChild()->nextSibling()->childCount(),2001);canvas.setWidth(1280);
        scene.reset(canvas.updatePaintNode(scene.release(),nullptr));canvas.setViewportResizing(false);
        scene.reset(canvas.updatePaintNode(scene.release(),nullptr));
        auto* clip=scene->firstChild()->nextSibling();QCOMPARE(clip->childCount(),2001);
        QVERIFY(controller.shutdown());
    }
    void largeSelectionSurvivesClosingSourceBoard(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        Project project;project.id=newId();project.name="Clipboard test";Page page;page.id=newId();
        constexpr int count=1200,samples=96;
        for(int i=0;i<count;++i){
            StrokeObject stroke;stroke.id=newId();stroke.properties.zIndex=i;stroke.style.rgba=0x91c4ffff;
            for(int j=0;j<samples;++j)stroke.samples.push_back({{10.+i%40+j*.02,10.+i/40+j*.01},.25+j*.005,12.,7.,3.,std::uint64_t(j),1,DeviceType::Stylus});
            page.strokes.push_back(std::move(stroke));
        }
        project.pages.push_back(std::move(page));QVERIFY(setSelectionClipboard(std::move(project)));
        std::string sourceId;
        {
            CanvasItem source;source.setWidth(800);source.setHeight(600);source.setController(&controller);
            source.pasteSelection();QCOMPARE(source.selectedCount(),count);
            sourceId=controller.page()->strokes.front().id;
            QVERIFY(source.copySelection());
        }
        const auto snapshot=selectionClipboardProject();QVERIFY(snapshot);QCOMPARE(snapshot->pages.front().strokes.size(),std::size_t(count));
        controller.home();QVERIFY(!controller.active());controller.newDefault();
        CanvasItem target;target.setWidth(800);target.setHeight(600);target.setController(&controller);
        target.pasteSelection();QCOMPARE(target.selectedCount(),count);QCOMPARE(controller.page()->strokes.size(),std::size_t(count));
        const auto& pasted=controller.page()->strokes.back();QVERIFY(controller.page()->strokes.front().id!=sourceId);
        QCOMPARE(pasted.samples.size(),std::size_t(samples));QCOMPARE(pasted.samples.back().pressure,.25+(samples-1)*.005);
        QCOMPARE(pasted.samples.back().device,DeviceType::Stylus);QCOMPARE(pasted.style.rgba,0x91c4ffffu);
        controller.undo();QVERIFY(controller.page()->strokes.empty());controller.redo();QCOMPARE(controller.page()->strokes.size(),std::size_t(count));
        // External clipboard replacement must never resurrect the cached selection.
        QGuiApplication::clipboard()->setText("External replacement");QVERIFY(!selectionClipboardProject());
        target.pasteSelection();QCOMPARE(controller.page()->strokes.size(),std::size_t(count));
        QTRY_VERIFY(!controller.documentBusy());
        QGuiApplication::clipboard()->clear();QVERIFY(controller.shutdown());
    }
    void selectionPasteWaitsForTargetAndKeepsShortcutSnapshot(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        CanvasItem canvas;canvas.setWidth(800);canvas.setHeight(600);canvas.setController(&controller);
        StrokeObject stroke;stroke.id=newId();stroke.samples={{{20,20},1},{{40,30},.5}};controller.addStroke(stroke);
        canvas.selectText(QString::fromStdString(stroke.id));QVERIFY(canvas.copySelection());controller.addPage();
        {
            SaveWorkerBlock blocker;
            controller.upsertText({},QPointF(20,20),{{"source","Loading target"},{"latexEnabled",false}});
            QVERIFY(controller.documentBusy());canvas.pasteSelection();QVERIFY(controller.page()->strokes.empty());
            QGuiApplication::clipboard()->setText("Changed during loading");
            blocker.unblock();
        }
        QTRY_VERIFY(!controller.documentBusy());QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        QCoreApplication::processEvents();QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        canvas.selectText(QString::fromStdString(controller.page()->strokes.front().id));QVERIFY(canvas.copySelection());
        {
            SaveWorkerBlock blocker;
            controller.upsertText({},QPointF(20,40),{{"source","Another load"},{"latexEnabled",false}});
            QVERIFY(controller.documentBusy());canvas.pasteSelection();canvas.setController(nullptr);
            blocker.unblock();
        }
        QTRY_VERIFY(!controller.documentBusy());canvas.setController(&controller);
        QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        QGuiApplication::clipboard()->clear();QVERIFY(controller.shutdown());
    }
    void selectionClipboardAcrossPages(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());controller.newDefault();
        CanvasItem canvas;canvas.setWidth(800);canvas.setHeight(600);canvas.setController(&controller);
        StrokeObject stroke;stroke.id=newId();stroke.samples={{{20,20},1},{{40,30},0.5}};controller.addStroke(stroke);
        canvas.selectText(QString::fromStdString(stroke.id));canvas.copySelection();
        QVERIFY(QGuiApplication::clipboard()->mimeData()->hasFormat("application/x-scalar-selection"));
        controller.addPage();canvas.pasteSelection();QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        QVERIFY(controller.page()->strokes[0].id!=stroke.id);QCOMPARE(controller.page()->strokes[0].samples.size(),stroke.samples.size());
        QCOMPARE(canvas.selectedCount(),1);controller.undo();QVERIFY(controller.page()->strokes.empty());controller.redo();QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        // A different process supplies only the public MIME format. Keep its
        // validated deserialization path working alongside the local snapshot.
        const auto serialized=QGuiApplication::clipboard()->mimeData()->data("application/x-scalar-selection");
        auto* external=new QMimeData;external->setData("application/x-scalar-selection",serialized);
        QGuiApplication::clipboard()->setMimeData(external);QVERIFY(!selectionClipboardProject());
        controller.addPage();canvas.pasteSelection();QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        QImage bitmap(8,6,QImage::Format_ARGB32);bitmap.fill(Qt::red);
        const auto path=directory.filePath(QString::fromUtf8("imagem ação sem extensão"));QVERIFY(bitmap.save(path,"PNG"));
        controller.importImage(QUrl::fromLocalFile(path),{50,50});QTRY_COMPARE(controller.page()->images.size(),std::size_t(1));
        canvas.selectText(QString::fromStdString(controller.page()->images[0].id));canvas.copySelection();controller.addPage();canvas.pasteSelection();
        QCOMPARE(controller.page()->images.size(),std::size_t(1));QVERIFY(!controller.image(controller.page()->images[0].id).isNull());
        QGuiApplication::clipboard()->clear();QVERIFY(controller.shutdown());
    }
    void webpImportWithoutQtPlugin(){
        QTemporaryDir directory;const auto path=directory.filePath("sample.webp");
        QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QByteArray::fromBase64("UklGRh4AAABXRUJQVlA4TBEAAAAvA4AAEAdQvKIUubSBiOh/AAA="));file.close();
        const auto imported=importImageFile(path,{50,50},{});
        QVERIFY2(imported.error.isEmpty(),qPrintable(imported.error));
        QCOMPARE(imported.image.size(),QSize(4,3));
        QCOMPARE(imported.image.pixelColor(0,0),QColor(40,120,200,180));
        QVERIFY(imported.object.png&&!imported.object.png->empty());
        QFile corrupt(directory.filePath("corrupt.webp"));QVERIFY(corrupt.open(QIODevice::WriteOnly));
        corrupt.write("RIFFxxxxWEBPbroken");corrupt.close();
        QVERIFY(!importImageFile(corrupt.fileName(),{50,50},{}).error.isEmpty());
    }
    void imagesProtectCoveredStrokes(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));
        controller.newDefault();QTRY_VERIFY(!controller.busy());
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);QTRY_VERIFY(canvas->isEnabled());
        const auto start=canvas->mapToScene({canvas->width()/2-100,canvas->height()/2-90}).toPoint();
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start);
        for(int i=1;i<=20;++i)QTest::mouseMove(window,start+QPoint(i*10,0));
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,start+QPoint(200,0));
        const auto original=controller.page()->strokes.front();
        const Point center=(original.samples.front().position+original.samples.back().position)*0.5;
        QImage bitmap(80,80,QImage::Format_ARGB32);bitmap.fill(Qt::red);
        const auto path=directory.filePath("shield.png");QVERIFY(bitmap.save(path));
        controller.importImage(QUrl::fromLocalFile(path),{center.x,center.y});QTRY_COMPARE(controller.page()->images.size(),std::size_t(1));
        const auto image=controller.page()->images.front();QVERIFY(image.properties.zIndex>original.properties.zIndex);
        canvas->setTool("eraser");canvas->setEraserRadius(2);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,start+QPoint(100,0));
        QCOMPARE(controller.page()->strokes.size(),std::size_t(1));QCOMPARE(controller.page()->strokes.front().id,original.id);
        // The sweep crosses both exposed ends and the image: retain only the covered middle.
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start);
        QTest::mouseMove(window,start+QPoint(200,0));
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,start+QPoint(200,0));
        QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        const auto remnant=controller.page()->strokes.front();
        QCOMPARE(remnant.properties.zIndex,original.properties.zIndex);
        QVERIFY(remnant.samples.front().position.x>original.samples.front().position.x);
        QVERIFY(remnant.samples.back().position.x<original.samples.back().position.x);
        // Moving the image exposes the preserved stroke to the next eraser gesture.
        const auto moved=transformed(image,center,{0,50});
        controller.changeObjects({{CanvasObject(image),moved}},CommandKind::TransformObject);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,start+QPoint(100,0));
        QCOMPARE(controller.page()->strokes.size(),std::size_t(2));
        controller.undo();QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        QVERIFY(controller.shutdown());
    }
    void holdRecognizesBowedSquare(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());
        QQmlApplicationEngine engine;engine.rootContext()->setContextProperty("App",&controller);
        engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(QTest::qWaitForWindowExposed(window));controller.newDefault();QTRY_VERIFY(!controller.busy());
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);QTRY_VERIFY(canvas->isEnabled());
        const auto origin=canvas->mapToScene({canvas->width()/2-60,canvas->height()/2-120}).toPoint();
        const std::array<QPointF,4> corners{{{0,0},{100,0},{100,100},{0,100}}};
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,origin);
        for(std::size_t edge=0;edge<4;++edge){
            const auto a=corners[edge],delta=corners[(edge+1)%4]-a;
            for(int i=1;i<=30;++i){const double t=i/30.;auto point=a+delta*t;
                if(edge==0)point.setY(point.y()+12*std::sin(3.141592653589793*t));
                QTest::mouseMove(window,origin+point.toPoint());
            }
        }
        QTRY_VERIFY_WITH_TIMEOUT(canvas->interactionHint().contains("reconhecid"),2000);
        QTest::keyPress(window,Qt::Key_Shift);QVERIFY(canvas->interactionHint().contains("tracejado"));
        QTest::keyRelease(window,Qt::Key_Shift);
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,origin);
        QCOMPARE(controller.page()->shapes.size(),std::size_t(1));
        QCOMPARE(controller.page()->shapes[0].kind,ShapeKind::Square);
        QCOMPARE(controller.page()->shapes[0].style.pattern,LinePattern::Dashed);
        controller.undo();QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        QVERIFY(controller.shutdown());
    }
    void tabletEraserDragAndConsecutiveGestures(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());
        QQmlApplicationEngine engine;engine.rootContext()->setContextProperty("App",&controller);
        engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(QTest::qWaitForWindowExposed(window));controller.newDefault();QTRY_VERIFY(!controller.busy());
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);QTRY_VERIFY(canvas->isEnabled());
        const auto start=canvas->mapToScene({canvas->width()/2-120,canvas->height()/2-80}).toPoint();
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start);
        for(int i=1;i<=30;++i)QTest::mouseMove(window,start+QPoint(i*8,0));
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,start+QPoint(240,0));
        QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        const auto original=controller.page()->strokes.front();
        canvas->setTool("eraser");canvas->setEraserRadius(2);
        QPointingDevice pen("Test stylus",123,QInputDevice::DeviceType::Stylus,
            QPointingDevice::PointerType::Pen,QInputDevice::Capability::Position|QInputDevice::Capability::Pressure,1,1);
        auto send=[&](QEvent::Type type,QPoint position){
            QTabletEvent event(type,&pen,position,window->mapToGlobal(position),type==QEvent::TabletRelease?0.:0.7,
                0,0,0,0,0,Qt::NoModifier,type==QEvent::TabletMove?Qt::NoButton:Qt::LeftButton,
                type==QEvent::TabletRelease?Qt::NoButton:Qt::LeftButton);
            QCoreApplication::sendEvent(window,&event);
        };
        send(QEvent::TabletPress,start+QPoint(60,0));
        // A sparse move must erase the entire swept path, including the gap between events.
        send(QEvent::TabletMove,start+QPoint(115,0));
        send(QEvent::TabletRelease,start+QPoint(120,0));
        QCOMPARE(controller.page()->strokes.size(),std::size_t(2));
        const auto firstCuts=controller.page()->strokes;
        auto totalLength=[&](){double result=0;for(const auto& stroke:controller.page()->strokes)
            for(std::size_t i=1;i<stroke.samples.size();++i)result+=length(stroke.samples[i].position-stroke.samples[i-1].position);return result;};
        const double firstLength=totalLength();
        double originalLength=0;for(std::size_t i=1;i<original.samples.size();++i)originalLength+=length(original.samples[i].position-original.samples[i-1].position);
        QVERIFY(firstLength<originalLength*0.8);
        send(QEvent::TabletPress,start+QPoint(175,0));
        send(QEvent::TabletMove,start+QPoint(185,0));
        send(QEvent::TabletRelease,start+QPoint(195,0));
        QCOMPARE(controller.page()->strokes.size(),std::size_t(3));QVERIFY(totalLength()<firstLength);
        controller.undo();QCOMPARE(controller.page()->strokes.size(),firstCuts.size());
        QVERIFY(std::abs(totalLength()-firstLength)<1e-8);
        controller.undo();QCOMPARE(controller.page()->strokes.size(),std::size_t(1));
        QCOMPARE(controller.page()->strokes[0].id,original.id);
        controller.redo();controller.redo();QCOMPARE(controller.page()->strokes.size(),std::size_t(3));
        // Mouse dragging follows the same continuous eraser pipeline.
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start+QPoint(25,-20));
        QTest::mouseMove(window,start+QPoint(25,20));
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,start+QPoint(25,20));
        QCOMPARE(controller.page()->strokes.size(),std::size_t(4));
        QVERIFY(controller.shutdown());
    }
    void recognitionEraserSelectionAndImages(){
        QTemporaryDir directory;AppController controller(nullptr,directory.path());QQmlApplicationEngine engine;QSignalSpy warnings(&engine,&QQmlEngine::warnings);engine.rootContext()->setContextProperty("App",&controller);engine.load(QUrl("qrc:/qml/Main.qml"));QVERIFY(!engine.rootObjects().isEmpty());
        auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());QVERIFY(QTest::qWaitForWindowExposed(window));controller.newDefault();QTRY_VERIFY(!controller.busy());
        auto* canvas=window->findChild<CanvasItem*>("boardCanvas");QVERIFY(canvas);QTRY_VERIFY(canvas->isEnabled());
        auto screen=[&](QPointF local){return canvas->mapToScene(local).toPoint();};
        const auto start=screen({canvas->width()/2-90,canvas->height()/2-90});
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,start);
        for(int i=1;i<=20;++i)QTest::mouseMove(window,start+QPoint(i*6,1),2);
        QTRY_VERIFY_WITH_TIMEOUT(canvas->interactionHint().contains("reconhecid"),2000);
        QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,start+QPoint(140,20));
        QCOMPARE(controller.page()->shapes.size(),std::size_t(1));QVERIFY(controller.page()->strokes.empty());QCOMPARE(controller.page()->shapes[0].kind,ShapeKind::Line);
        controller.undo();QCOMPARE(controller.page()->strokes.size(),std::size_t(1));QVERIFY(controller.page()->shapes.empty());
        canvas->setTool("eraser");canvas->setEraserRadius(2);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,start+QPoint(60,1));QCOMPARE(controller.page()->strokes.size(),std::size_t(2));
        controller.undo();QCOMPARE(controller.page()->strokes.size(),std::size_t(1));controller.redo();QCOMPARE(controller.page()->strokes.size(),std::size_t(2));
        canvas->setTool("circle");const auto shapeStart=start+QPoint(0,130);
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,shapeStart);QTest::mouseMove(window,shapeStart+QPoint(50,50));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,shapeStart+QPoint(50,50));QCOMPARE(controller.page()->shapes.size(),std::size_t(1));
        canvas->setTool("select");QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,shapeStart+QPoint(25,25));QCOMPARE(canvas->selectedCount(),1);QVERIFY(canvas->selectionHandles().size()>=4);
        const auto center=controller.page()->shapes[0].center;
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,shapeStart+QPoint(25,25));QTest::mouseMove(window,shapeStart+QPoint(45,35));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,shapeStart+QPoint(45,35));QVERIFY(length(controller.page()->shapes[0].center-center)>1);
        controller.undo();QVERIFY(length(controller.page()->shapes[0].center-center)<1e-8);
        const auto resizeHandles=canvas->selectionHandles();QVariantMap resize;
        for(const auto& h:resizeHandles)if(h.toMap()["type"].toString()=="resize"&&h.toMap()["index"].toInt()==0)resize=h.toMap();
        QVERIFY(!resize.isEmpty());const auto radius=controller.page()->shapes[0].radiusX;
        const auto resizePoint=screen({resize["x"].toDouble(),resize["y"].toDouble()});
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,resizePoint);QTest::mouseMove(window,resizePoint+QPoint(25,25));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,resizePoint+QPoint(25,25));QVERIFY(controller.page()->shapes[0].radiusX>radius);controller.undo();
        QVariantMap rotate;for(const auto& h:canvas->selectionHandles())if(h.toMap()["type"].toString()=="rotate")rotate=h.toMap();
        const auto rotatePosition=screen({rotate["x"].toDouble(),rotate["y"].toDouble()});
        QTest::mousePress(window,Qt::LeftButton,Qt::NoModifier,rotatePosition);QTest::mouseMove(window,rotatePosition+QPoint(30,10));QTest::mouseRelease(window,Qt::LeftButton,Qt::NoModifier,rotatePosition+QPoint(30,10));QVERIFY(std::abs(controller.page()->shapes[0].rotation)>0.1);controller.undo();
        canvas->setSelectedFill(0.25);QCOMPARE(controller.page()->shapes[0].fillOpacity,0.25);
        const auto layerBefore=objects(*controller.page());const auto selectedId=controller.page()->shapes[0].id;
        QCOMPARE(objectId(layerBefore.back()),selectedId);
        canvas->forceActiveFocus();QTest::keyClick(window,Qt::Key_Down,Qt::ControlModifier);
        auto layerAfter=objects(*controller.page());QCOMPARE(objectId(layerAfter[layerAfter.size()-2]),selectedId);QCOMPARE(canvas->selectedCount(),1);
        controller.undo();QCOMPARE(objectId(objects(*controller.page()).back()),selectedId);
        controller.redo();QCOMPARE(objectId(objects(*controller.page())[layerAfter.size()-2]),selectedId);
        QTest::keyClick(window,Qt::Key_Up,Qt::ControlModifier);QCOMPARE(objectId(objects(*controller.page()).back()),selectedId);
        auto* duplicateButton=window->findChild<QQuickItem*>("duplicateSelectionButton");QVERIFY(duplicateButton);QVERIFY(duplicateButton->property("label").toString().contains("Duplicar"));
        auto* selectionBar=findVisualItem(window->contentItem(),"selectionOptionsBar");QVERIFY(selectionBar);QVERIFY(QMetaObject::invokeMethod(findVisualItem(selectionBar,"selectionMoreOptionsButton"),"clicked"));QCoreApplication::processEvents();
        auto* backwardButton=window->findChild<QQuickItem*>("moveLayerBackwardButton");QVERIFY(backwardButton);
        QCOMPARE(backwardButton->property("tooltip").toString(),QString("Mover para trás (Ctrl + seta para baixo)"));
        auto* forwardButton=window->findChild<QQuickItem*>("moveLayerForwardButton");QVERIFY(forwardButton);
        QCOMPARE(forwardButton->property("tooltip").toString(),QString("Mover para frente (Ctrl + seta para cima)"));
        canvas->setTool("pen");QCOMPARE(canvas->cursor().shape(),Qt::CrossCursor);
        canvas->setTool("select");QCOMPARE(canvas->cursor().shape(),Qt::ArrowCursor);
        QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,backwardButton->mapToScene({backwardButton->width()/2,backwardButton->height()/2}).toPoint());
        QCOMPARE(objectId(objects(*controller.page())[layerAfter.size()-2]),selectedId);
        canvas->duplicateSelection();QCOMPARE(controller.page()->shapes.size(),std::size_t(2));canvas->deleteSelection();QCOMPARE(controller.page()->shapes.size(),std::size_t(1));
        QImage bitmap(80,60,QImage::Format_ARGB32);bitmap.fill(QColor("#397ce0"));QGuiApplication::clipboard()->setImage(bitmap);
        canvas->forceActiveFocus();QTest::keyClick(window,Qt::Key_V,Qt::ControlModifier);QTRY_COMPARE(controller.page()->images.size(),std::size_t(1));
        const auto centerPoint=screen({canvas->width()/2,canvas->height()/2});QTest::mouseClick(window,Qt::LeftButton,Qt::NoModifier,centerPoint);QCOMPARE(canvas->selectionName(),QString("Imagem"));
        const auto originalCorners=controller.page()->images[0].corners;canvas->duplicateSelection();QCOMPARE(controller.page()->images.size(),std::size_t(2));
        QVERIFY(!controller.image(controller.page()->images.back().id).isNull());canvas->deleteSelection();QCOMPARE(controller.page()->images.size(),std::size_t(1));
        QCOMPARE(controller.page()->images[0].corners,originalCorners);
        const auto path=directory.filePath("source.png");QVERIFY(bitmap.save(path));controller.importImage(QUrl::fromLocalFile(path),{100,100});QTRY_COMPARE(controller.page()->images.size(),std::size_t(2));
        auto* mime=new QMimeData;mime->setUrls({QUrl::fromLocalFile(path)});QGuiApplication::clipboard()->setMimeData(mime);canvas->pasteImage();QTRY_COMPARE(controller.page()->images.size(),std::size_t(3));
        QMimeData droppedMime;droppedMime.setUrls({QUrl::fromLocalFile(path)});
        QDragEnterEvent enter(centerPoint,Qt::CopyAction,&droppedMime,Qt::LeftButton,Qt::NoModifier);QCoreApplication::sendEvent(window,&enter);
        QDropEvent drop(QPointF(centerPoint),Qt::CopyAction,&droppedMime,Qt::LeftButton,Qt::NoModifier);QCoreApplication::sendEvent(window,&drop);
        QTRY_COMPARE(controller.page()->images.size(),std::size_t(4));
        const auto boardPath=directory.filePath("features.board");controller.saveAs(QUrl::fromLocalFile(boardPath));QTRY_VERIFY(!controller.busy());QVERIFY(!controller.dirty());controller.home();controller.openPath(boardPath);QTRY_VERIFY(!controller.loading());QVERIFY(controller.active());QCOMPARE(controller.page()->images.size(),std::size_t(4));QCOMPARE(controller.page()->shapes.size(),std::size_t(1));
        controller.setTheme("Dark");QTest::qWait(200);QVERIFY(window->grabWindow().save("screenshots/milestone2-dark-images.png"));
        QCOMPARE(warnings.count(),0);QVERIFY(controller.shutdown());QGuiApplication::clipboard()->clear();
    }

};
int main(int argc,char** argv){
    QGuiApplication app(argc,argv);app.setOrganizationName("ScalarTests");app.setApplicationName("Desktop");
    QQuickStyle::setStyle("Basic");
    qmlRegisterType<CanvasItem>("Scalar",1,0,"BoardCanvas");
    qmlRegisterType<SystemBrowser>("Scalar",1,0,"SystemBrowser");
    qmlRegisterType<scalar::ApplicationLogo>("Scalar",1,0,"ApplicationLogo");
    qmlRegisterType<scalar::NativeWindowFrame>("Scalar",1,0,"NativeWindowFrame");
    scalar::registerThumbnailProvider();
    qmlRegisterUncreatableType<AppController>("Scalar",1,0,"ApplicationController","Use App");
    DesktopTests tests;return QTest::qExec(&tests,argc,argv);
}
#include "desktop_tests.moc"
