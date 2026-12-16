#include <QCoreApplication>
#include "AppController.h"
#include "Branding.h"
#include "NativeWindowFrame.h"
#include "persistence/Thumbnail.h"
#include "browser/SystemBrowser.h"
#include "canvas/CanvasItem.h"
#include "input/InputDiagnostics.h"
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QSurfaceFormat>
#include <QTimer>
#include <QQuickWindow>
#include <QCommandLineParser>
#include <QDir>
#include <QImage>
#include <QLoggingCategory>
#include <QTemporaryDir>
#include <memory>
int main(int argc,char** argv){
#ifdef Q_OS_LINUX
    // GTK3 foreign child windows use X11; Wayland desktops provide XWayland.
    if(qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM") && !qEnvironmentVariableIsEmpty("DISPLAY"))
        qputenv("QT_QPA_PLATFORM", "xcb");
#endif
    QSurfaceFormat format;format.setSamples(4);QSurfaceFormat::setDefaultFormat(format);
    QGuiApplication app(argc,argv);app.setOrganizationName("Scalar");app.setApplicationName("Scalar");app.setApplicationVersion(SCALAR_VERSION);
    app.setDesktopFileName(QStringLiteral("scalar"));
    app.setWindowIcon(scalar::applicationIcon());
    QQuickStyle::setStyle("Basic");
    QCommandLineParser parser;parser.addHelpOption();parser.addVersionOption();
    parser.addPositionalArgument("quadro",QCoreApplication::translate("Scalar", "Importar e abrir uma cópia do arquivo .scalar."),"[quadro.scalar]");
    parser.addOption({"smoke-test","Exit after a short UI startup check."});
    parser.addOption({"smoke-language","Override language in the temporary smoke-test profile.","language"});
    parser.addOption({"screenshot","Save a startup screenshot to a PNG path.","path"});
    parser.addOption({"editor","Start with a new default project."});parser.process(app);
    scalar::InputDiagnostics::write({{"phase","session"},{"binary",QCoreApplication::applicationFilePath()},
        {"build",__DATE__ " " __TIME__},{"qt",qVersion()},{"platform",QGuiApplication::platformName()}});
    qmlRegisterType<scalar::CanvasItem>("Scalar",1,0,"BoardCanvas");
    qmlRegisterType<scalar::SystemBrowser>("Scalar",1,0,"SystemBrowser");
    qmlRegisterType<scalar::ApplicationLogo>("Scalar",1,0,"ApplicationLogo");
    qmlRegisterType<scalar::NativeWindowFrame>("Scalar",1,0,"NativeWindowFrame");
    scalar::registerThumbnailProvider();
    qmlRegisterUncreatableType<scalar::AppController>("Scalar",1,0,"ApplicationController","Use the App singleton context.");
    // Smoke checks must not write projects/settings into the user's library.
    std::unique_ptr<QTemporaryDir> smokeData;
    if(parser.isSet("smoke-test")){smokeData=std::make_unique<QTemporaryDir>();if(!smokeData->isValid())return 2;}
    scalar::AppController controller(nullptr,smokeData?smokeData->path():QString{});QQmlApplicationEngine engine;
    if(smokeData && parser.isSet("smoke-language"))controller.setLanguage(parser.value("smoke-language"));
    bool qmlWarnings=false;
    QObject::connect(&engine,&QQmlEngine::warnings,&app,[&](const QList<QQmlError>&){qmlWarnings=true;});engine.rootContext()->setContextProperty("App",&controller);
    QObject::connect(&controller,&scalar::AppController::languageChanged,&engine,&QQmlEngine::retranslate);
    engine.load(QUrl("qrc:/qml/Main.qml"));if(engine.rootObjects().isEmpty())return 1;
    if(smokeData && parser.isSet("screenshot")){
        if(auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first()))window->resize(1600,900);
    }
    const auto files=parser.positionalArguments();
    if(!files.isEmpty()){
        const auto file=QUrl::fromLocalFile(QFileInfo(files.first()).absoluteFilePath());
        if(files.size()!=1||!controller.canImportProject(file)){
            controller.reportClipboardStatus(QCoreApplication::translate("Scalar", "Não foi possível localizar ou ler o arquivo selecionado."));
        }else controller.requestImportProject(file,{},true);
    }else if(parser.isSet("editor"))controller.newDefault();
    if(parser.isSet("screenshot"))QTimer::singleShot(1200,&app,[&]{auto* window=qobject_cast<QQuickWindow*>(engine.rootObjects().first());if(!window||!window->grabWindow().save(parser.value("screenshot")))app.exit(2);});
    if(parser.isSet("smoke-test"))QTimer::singleShot(1800,&app,[&]{if(controller.shutdown())app.exit(qmlWarnings?4:0);else app.exit(3);});
    return app.exec();
}
