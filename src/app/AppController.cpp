#include <QCoreApplication>
#include "AppController.h"
#include "AppBackup.h"
#include "AppUpdates.h"
#include "input/NumericFieldCursor.h"
#include <QSettings>
#include "tools/RegionFill.h"
#include "documents/Backgrounds.h"
#include "math/MathRenderer.h"
#include "persistence/Thumbnail.h"
#include <QStandardPaths>
#include <QDir>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QUuid>
#include <QGuiApplication>
#include <QPalette>
#include <QEvent>
#include <QClipboard>
#include <QMimeData>
#include <QStyleHints>
#include <QtConcurrent>
#include <QLoggingCategory>
#include <QFontDatabase>
#include <QFont>
#include <QFontInfo>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QWindow>
#include <QPlatformSurfaceEvent>
#ifdef Q_OS_LINUX
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#endif
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <dwmapi.h>
#endif
#include "rendering/TextFormatting.h"
#include <numbers>
Q_LOGGING_CATEGORY(appLog,"scalar.app")
namespace scalar {
namespace {
#ifdef Q_OS_LINUX
const auto portalService = QStringLiteral("org.freedesktop.portal.Desktop");
const auto portalPath = QStringLiteral("/org/freedesktop/portal/desktop");
const auto portalSettings = QStringLiteral("org.freedesktop.portal.Settings");
const auto appearanceGroup = QStringLiteral("org.freedesktop.appearance");
const auto colorSchemeKey = QStringLiteral("color-scheme");
#endif
// Imports receive a new library ID. All other persisted fields, including
// page and object IDs, must match before an existing board may be reused.
bool sameBoard(const Project& left,const Project& right){
    if(left.name!=right.name||left.createdAt!=right.createdAt||left.updatedAt!=right.updatedAt||left.pageArrangement!=right.pageArrangement
       ||left.pages.size()!=right.pages.size())return false;
    QSet<QString> comparedPdfs;
    for(std::size_t i=0;i<left.pages.size();++i){
        if(left.pages[i].id!=right.pages[i].id)return false;
        auto a=ProjectStore::resolvePage(left.pages[i]);
        auto b=ProjectStore::resolvePage(right.pages[i]);
        if(!a||!b)return false;
        auto& first=a.project.pages.front();
        auto& second=b.project.pages.front();
        if(first.pdf.has_value()!=second.pdf.has_value())return false;
        if(first.pdf){
            auto& x=*first.pdf;
            auto& y=*second.pdf;
            if(x.assetId!=y.assetId||!x.data||!y.data)return false;
            const auto key=QString::fromStdString(x.assetId);
            if(!comparedPdfs.contains(key)&&*x.data!=*y.data)return false;
            comparedPdfs.insert(key);
            // Compare PDF references without base64-encoding entire documents.
            x.data.reset();
            y.data.reset();
        }
        Project pageA{left.id,left.name,left.createdAt,left.updatedAt,{std::move(first)}};
        Project pageB{left.id,left.name,left.createdAt,left.updatedAt,{std::move(second)}};
        if(ProjectStore::serialize(pageA)!=ProjectStore::serialize(pageB))return false;
    }
    return true;
}

bool sameTextVisual(const TextObject& a,const TextObject& b){
    return a.source==b.source&&a.fontFamily==b.fontFamily&&a.style.rgba==b.style.rgba
        &&a.lineSpacing==b.lineSpacing&&a.fontSizePt==b.fontSizePt&&a.boxWidthMm==b.boxWidthMm&&a.boxHeightMm==b.boxHeightMm
        &&a.bold==b.bold&&a.italic==b.italic&&a.alignment==b.alignment&&a.latexEnabled==b.latexEnabled
        &&a.corners==b.corners&&a.math==b.math&&a.formats==b.formats&&a.paragraphs==b.paragraphs;
}
QString now(){return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);}
OpenProjectResult prepareOpenedProject(LoadResult loaded,double scale){
    OpenProjectResult result{std::move(loaded),{},scale};
    if(!result.document||result.document.project.pages.empty())return result;
    const auto& page=result.document.project.pages.front();const auto c=page.background;
    const QColor background((c>>24)&255,(c>>16)&255,(c>>8)&255,c&255);
    for(const auto& text:page.texts){
        const auto natural=textNaturalSize(text);double gain=1;
        if(text.corners.size()==4)gain=std::max({1.,length(text.corners[1]-text.corners[0])/natural.width(),length(text.corners[3]-text.corners[0])/natural.height()});
        result.texts.insert(QString::fromStdString(text.id),textVisual(text,scale*gain,background));
    }
    return result;
}
std::optional<OpenProjectResult> matchingBoard(const Project& project,const QVariantList& candidates,double scale){
    for(const auto& value:candidates){
        const auto entry=value.toMap();
        const auto path=entry.value("path").toString();
        if(entry.value("name").toString()!=QString::fromStdString(project.name)||
           entry.value("updated").toString()!=QString::fromStdString(project.updatedAt))continue;
        auto stored=ProjectStore::load(path,ImageLoading::FirstPage);
        if(!stored||QString::fromStdString(stored.project.id)!=entry.value("id").toString())continue;
        if(!sameBoard(project,stored.project))continue;
        auto opened=prepareOpenedProject(std::move(stored),scale);
        opened.libraryPath=path;
        opened.reused=true;
        return opened;
    }
    return std::nullopt;
}
OpenProjectResult loadBoardFile(const QString& source,const QVariantList& candidates,
                                const QString& projectsDir,double scale,bool importCopy){
    auto result=ProjectStore::load(source,ImageLoading::FirstPage);
    if(!result)return prepareOpenedProject(std::move(result),scale);

    // Registered paths are already unambiguous when navigating the library.
    const bool registered=!candidates.isEmpty()&&candidates.first().toMap()["path"].toString()==source;
    if(!importCopy&&registered)return prepareOpenedProject(std::move(result),scale);
    if(auto match=matchingBoard(result.project,candidates,scale))return std::move(*match);

    // An edited external copy can still carry a registered board's ID.
    // Never replace the existing library record with the other version.
    const auto sourceId=QString::fromStdString(result.project.id);
    const bool collision=std::any_of(candidates.cbegin(),candidates.cend(),[&](const QVariant& entry){
        return entry.toMap()["id"].toString()==sourceId;
    });
    if(!importCopy&&!collision)return prepareOpenedProject(std::move(result),scale);
    result.project.id=newId();
    const auto path=projectsDir+"/"+QString::fromStdString(result.project.id)+".scalar";
    result.error=ProjectStore::save(path,result.project);
    if(result.error.isEmpty())saveThumbnail(result.project,path+".png");
    auto opened=prepareOpenedProject(std::move(result),scale);
    opened.libraryPath=path;
    return opened;
}
void applyWindowTheme(QWindow* window,bool dark){
#ifdef Q_OS_WIN
    if(!window||!window->handle()||QGuiApplication::platformName()!=QStringLiteral("windows"))return;
    const BOOL enabled=dark?TRUE:FALSE;
    DwmSetWindowAttribute(reinterpret_cast<HWND>(window->winId()),DWMWA_USE_IMMERSIVE_DARK_MODE,&enabled,sizeof(enabled));
#else
    Q_UNUSED(window);Q_UNUSED(dark);
#endif
}
}
void AppController::detectToolbarBlurSupport(QObject* qmlOwner){
    if(toolbarBlurSupportChecked_)return;
    auto* engine=qmlEngine(qmlOwner);if(!engine)return;
    toolbarBlurSupportChecked_=true;
    // Compile the optional component in the active engine, without creating
    // an effect or allocating GPU resources. Missing imports are expected.
    QQmlComponent component(engine,QUrl("qrc:/qml/toolbars/ToolbarBlur.qml"),QQmlComponent::PreferSynchronous);
    toolbarBlurSupported_=component.isReady();
    if(toolbarBlurSupported_)emit toolbarBlurSupportChanged();
}
AppController::AppController(QObject* parent,const QString& dataDirectory):QObject(parent), updates_(new AppUpdates(this)) {
    installNumericFieldCursor();
    prefetchPool_.setMaxThreadCount(1);prefetchPool_.setThreadPriority(QThread::LowPriority);
    connect(&pageOpenWatcher_,&QFutureWatcher<OpenProjectResult>::finished,this,[this]{finishPageOpen(pageOpenWatcher_.future().takeResult());});
    connect(&prefetchWatcher_,&QFutureWatcher<OpenProjectResult>::finished,this,[this]{
        if(prefetchGeneration_==projectGeneration_){auto result=prefetchWatcher_.future().takeResult();if(result.document&&!result.document.project.pages.empty()){
            const auto id=result.document.project.pages.front().id;
            if(std::any_of(project_.pages.begin(),project_.pages.end(),[&](const Page& page){return page.id==id;}))preparedPages_.insert(QString::fromStdString(id),std::move(result));
        }}
        QTimer::singleShot(0,this,&AppController::prefetchNextPage);
    });
    connect(&recorder_,&ConstructionRecorder::changed,this,[this,position=-2,count=-1]() mutable {
        const bool changedCount=count!=recorder_.count();count=recorder_.count();
        if(position!=recorder_.position()||(constructionPlayback()&&changedCount)){
            position=recorder_.position();++revision_;textRasterRevision_=0;
            if(page()){const auto decoded=ProjectStore::decodePageImages(*page());for(auto it=decoded.images.cbegin();it!=decoded.images.cend();++it)images_.insert(it.key(),it.value());}
            refreshTextTextures(textRasterRequestedScale_);emit documentChanged();
        }
        emit changed();
    });
    connect(&recorder_,&ConstructionRecorder::replayFrameChanged,this,&AppController::documentChanged);
    connect(this,&AppController::pageChanged,this,[this]{recorder_.stop();recorder_.closePreview();});
    registerTextFonts();
    dataDir_=dataDirectory.isEmpty()?QStandardPaths::writableLocation(QStandardPaths::AppDataLocation):dataDirectory;
    if(const auto error=recoverInterruptedBackup(dataDir_);!error.isEmpty())qFatal("%s",qPrintable(error));
    QDir().mkpath(dataDir_+"/projects"); library_=std::make_unique<Library>(dataDir_+"/library.sqlite");
    applyLanguage();
    commands_.load(library_.get());
    recognitionEnabled_=library_->setting("recognitionEnabled",true).toBool();holdDelay_=std::clamp(library_->setting("holdDelay",1000).toInt(),250,1500);
    shortenGuidedStroke_=library_->setting("shortenGuidedStroke",QSettings().value("pen/shortenGuidedStroke",false)).toBool();
    sessionLatexEnabled_=defaultLatexEnabled();
    if(sessionLatexEnabled_)warmMathRuntime();
    qGuiApp->installEventFilter(this);
    connect(this,&AppController::preferencesChanged,this,[this]{
        const auto mode=theme();const bool dark=mode=="Dark"||(mode=="System"&&systemDark());
        for(auto* window:QGuiApplication::topLevelWindows())applyWindowTheme(window,dark);
    });
    connect(&exportWatcher_,&QFutureWatcher<QString>::finished,this,[this]{exportPending_=false;const auto error=exportWatcher_.result();status_=error.isEmpty()?QCoreApplication::translate("Scalar", "Arquivo exportado"):error;emit changed();});
    connect(&duplicateWatcher_,&QFutureWatcher<SaveResult>::finished,this,&AppController::finishDuplicate);
    thumbnailsTimer_.setSingleShot(true);thumbnailsTimer_.setInterval(700);
    connect(&thumbnailsTimer_,&QTimer::timeout,this,[this]{if(inkActive_)thumbnailsTimer_.start();else beginThumbnails();});
    connect(&thumbnailsWatcher_,&QFutureWatcher<QHash<QString,QString>>::finished,this,[this]{
        thumbnailsPending_=false;
        const auto result=thumbnailsWatcher_.result();for(auto i=result.begin();i!=result.end();++i){
            // Only edits to this page invalidate its in-flight image. Navigation
            // and edits elsewhere must not discard completed work.
            if(!renderingThumbnails_.contains(i.key()))continue;
            thumbnails_.insert(i.key(),i.value());dirtyThumbnails_.remove(i.key());
            emit pageThumbnailChanged(i.key(),i.value());
        }
        renderingThumbnails_.clear();
        if(inkActive_)scheduleThumbnails();else beginThumbnails();
    });
    readingPool_.setMaxThreadCount(1);
    readingPool_.setExpiryTimeout(10000);
    connect(&readingWatcher_,&QFutureWatcher<ReadingPreview>::finished,this,[this]{
        readingPending_=false;
        const auto id=std::exchange(readingInFlight_,{});
        const auto preview=readingWatcher_.result();
        if(readingQueue_.contains(id)&&(!preview.image.isNull()||!readingPreviews_.contains(id))){
            if(!preview.pdfLayer.isNull())readingPdfLayers_.insert(id,preview.pdfLayer);
            readingPreviews_.insert(id,QVariant::fromValue(preview.image));
            emit readingPreviewsChanged();
        }
        startReadingPreview();
    });
    connect(&pdfCache_,&PdfRenderCache::imageChanged,this,&AppController::documentChanged);
    connect(&pdfCache_,&PdfRenderCache::failed,this,[this](const QString& error){status_=error;emit documentChanged();emit changed();});
    connect(&pdfWatcher_,&QFutureWatcher<PdfInfo>::finished,this,[this]{pdfPending_=false;pdfInfo_=pdfWatcher_.result();status_=pdfInfo_.error.isEmpty()?QCoreApplication::translate("Scalar", "Escolha as páginas para importar"):pdfInfo_.error;emit changed();});
#if QT_VERSION >= QT_VERSION_CHECK(6,5,0)
    connect(qGuiApp->styleHints(),&QStyleHints::colorSchemeChanged,this,[this]{emit preferencesChanged();});
#endif
#ifdef Q_OS_LINUX
    watchDesktopColorScheme();
#endif
    connect(&imageWatcher_,&QFutureWatcher<std::vector<ImportedImage>>::finished,this,[this]{
        imageImportPending_=false;const auto imported=imageWatcher_.result();if(importProjectId_!=QString::fromStdString(project_.id)||!page()||importPageId_!=QString::fromStdString(page()->id)){emit changed();return;}
        std::vector<ObjectChange> changes;QStringList errors,ids;auto z=nextZIndex();
        for(const auto& item:imported){if(!item.error.isEmpty()){errors.append(item.error);continue;}
            auto object=item.object;object.properties.zIndex=z++;ids.append(QString::fromStdString(object.id));images_.insert(ids.back(),item.image);changes.push_back({{},CanvasObject(std::move(object))});}
        if(!changes.empty()){history().apply(current(),std::move(changes),CommandKind::AddObject);mutate();emit imagesImported(ids);}
        if(!errors.isEmpty()){status_=errors.join(" · ");emit changed();}else if(imported.empty())emit changed();
    });
    connect(&pageImagesWatcher_,&QFutureWatcher<PageImages>::finished,this,[this]{
        pageImagesPending_=false;
        if(pageImagesProjectId_!=project_.id){emit changed();refreshPageImages();return;}
        const auto result=pageImagesWatcher_.result();
        for(auto it=result.images.begin();it!=result.images.end();++it)images_.insert(it.key(),it.value());
        preparedImages_.insert(result.preparedImages);
        if(!result.error.isEmpty())status_=result.error;
        emit documentChanged();emit changed();
        if(result.error.isEmpty()||(page()&&pageImagesPageId_!=page()->id))refreshPageImages();
    });
    connect(&fillWatcher_,&QFutureWatcher<ImportedImage>::finished,this,[this]{
        fillPending_=false;
        if(fillRevision_!=revision_||!page()||page()->id!=fillPageId_){emit changed();return;}
        auto result=fillWatcher_.result();
        if(!result.error.isEmpty()){status_=result.error;emit changed();return;}
        result.object.properties.zIndex=nextZIndex();images_.insert(QString::fromStdString(result.object.id),result.image);
        history().apply(current(),{{{},CanvasObject(result.object)}},CommandKind::AddObject);mutate();
        status_=QCoreApplication::translate("Scalar", "Região preenchida · Ctrl+Z para desfazer");emit changed();
    });
    connect(&closedLinesWatcher_,&QFutureWatcher<std::optional<ClosedLines>>::finished,this,[this]{
        if(closeLinesRevision_!=revision_){if(active())closeLines(latestLineId_);return;}
        const auto result=closedLinesWatcher_.result();if(!result||!active())return;std::vector<ObjectChange> changes;
        for(const auto& id:result->lineIds){const auto before=findObject(*page(),id);if(!before||!std::holds_alternative<ShapeObject>(*before))return;changes.push_back({before,{}});}
        changes.push_back({{},CanvasObject(result->polygon)});changeObjects(std::move(changes),CommandKind::ConvertStrokeToShape);
    });
    connect(&trashWatcher_,&QFutureWatcher<TrashResult>::finished,this,[this]{
        const auto r=trashWatcher_.result();bool success=r.error.isEmpty();
        // Keep a folder's durable manifest after a partial move; maintenance
        // resumes it and restoration can recover files from either location.
        if(r.action==TrashAction::Move&&!success&&!r.entry.value("isFolder").toBool())library_->forgetTrash(r.entry.value("id").toString(),false);
        if(r.action==TrashAction::Restore&&success)success=library_->forgetTrash(r.entry.value("id").toString(),false);
        if(r.action==TrashAction::Delete&&success)success=library_->forgetTrash(r.entry.value("id").toString(),true);
        for(const auto& entry:r.expired)if(!library_->forgetTrash(entry.toMap().value("id").toString(),true))success=false;
        const bool folder=r.entry.value("isFolder").toBool();
        status_=!success?(!r.error.isEmpty()?r.error:QCoreApplication::translate("Scalar", "Não foi possível atualizar a lixeira.")):r.action==TrashAction::Move?(folder?QCoreApplication::translate("Scalar", "Pasta movida para a lixeira por 30 dias"):QCoreApplication::translate("Scalar", "Quadro movido para a lixeira por 30 dias")):r.action==TrashAction::Restore?(folder?QCoreApplication::translate("Scalar", "Pasta restaurada"):QCoreApplication::translate("Scalar", "Quadro restaurado")):r.action==TrashAction::Delete?(folder?QCoreApplication::translate("Scalar", "Pasta excluída permanentemente"):QCoreApplication::translate("Scalar", "Quadro excluído permanentemente")):QCoreApplication::translate("Scalar", "Pronto para suas ideias");
        trashPending_=false;emit recentChanged();emit changed();
    });
    trashExpiry_.setInterval(60*60*1000);connect(&trashExpiry_,&QTimer::timeout,this,&AppController::maintainTrashedProjects);trashExpiry_.start();
    QTimer::singleShot(0,this,&AppController::maintainTrashedProjects);
    connect(&textWatcher_,&QFutureWatcher<PreparedText>::finished,this,[this]{
        textPending_=false;const auto prepared=textWatcher_.result();textError_=prepared.error;
        if(textProjectId_!=QString::fromStdString(project_.id)||!page()||textPageId_!=QString::fromStdString(page()->id)){emit changed();return;}
        if(!prepared.error.isEmpty()){status_=prepared.error;emit changed();return;}
        auto object=prepared.object;cacheTextVisual(object.id,{prepared.image,prepared.geometry,prepared.error,prepared.naturalSize,prepared.mathColors});
        history().apply(current(),{{textBefore_,CanvasObject(object)}},textBefore_?CommandKind::ChangeStyle:CommandKind::AddObject);textRasterRevision_=0;mutate();emit textCommitted(QString::fromStdString(object.id));
    });
    connect(&textRasterWatcher_,&QFutureWatcher<QHash<QString,TextVisual>>::finished,this,[this]{
        textRasterPending_=false;
        bool updated=false;
        if(active()&&textRasterProjectId_==QString::fromStdString(project_.id)
            &&textRasterPageId_==QString::fromStdString(page()->id)){
            const auto results=textRasterWatcher_.result();
            for(auto& object:(constructionPlayback()?recorder_.replayPage()->texts:current().texts)){
                const auto key=QString::fromStdString(object.id);
                const auto input=textRasterPendingInputs_.constFind(key);
                const auto visual=results.constFind(key);
                if(input==textRasterPendingInputs_.cend()||visual==results.cend()
                    ||input->background!=pageColor()||!sameTextVisual(input->object,object))continue;
                cacheTextVisual(object.id,*visual);
                textRasterInputs_.insert(key,*input);
                if(!visual->error.isEmpty())status_=visual->error;
                ++object.properties.revision;updated=true;
            }
        }
        textRasterPendingInputs_.clear();textRasterRevision_=0;
        if(updated)emit documentChanged();
        refreshTextTextures(textRasterRequestedScale_);
    });
    recovery_=library_->setting("cleanShutdown","true").toString()=="false"&&QFile::exists(dataDir_+"/session.board");
    library_->setSetting("cleanShutdown","false");
    status_=library_->error().isEmpty()?QCoreApplication::translate("Scalar", "Pronto para suas ideias"):library_->error();
    autosave_.setSingleShot(true); autosave_.setInterval(1600);
    connect(&autosave_,&QTimer::timeout,this,[this]{if(inkActive_)autosave_.start();else beginSave();});
    connect(&saveWatcher_,&QFutureWatcher<SaveResult>::finished,this,&AppController::finishSave);
    leaveTimer_.setInterval(16);
    connect(&leaveTimer_,&QTimer::timeout,this,&AppController::continueLeaving);
    connect(&renameWatcher_,&QFutureWatcher<SaveResult>::finished,this,&AppController::finishRename);
    connect(&loadWatcher_,&QFutureWatcher<OpenProjectResult>::finished,this,[this]{
        loading_=false;const auto opened=loadWatcher_.result();const auto& result=opened.document;
        const bool imported=importingProject_&&!opened.reused;importingProject_=false;
        if(result){
            if(!opened.libraryPath.isEmpty())pendingOpenPath_=opened.libraryPath;
            const bool recovered=pendingOpenPath_==dataDir_+"/session.board";
            const auto target=recovered ? dataDir_+"/projects/"+QString::fromStdString(result.project.id)+".board" : pendingOpenPath_;
            if(!imported||openImportedProject_){install(result.project,target,&opened);refreshTextTextures(textRasterRequestedScale_);}
            if(!opened.reused)library_->remember(QString::fromStdString(result.project.id),QString::fromStdString(result.project.name),target,QString::fromStdString(result.project.updatedAt));
            if(imported&&!pendingImportFolder_.isEmpty())library_->moveToFolder(QString::fromStdString(result.project.id),pendingImportFolder_);
            emit recentChanged();status_=recovered?QCoreApplication::translate("Scalar", "Quadro recuperado"):QCoreApplication::translate("Scalar", "Projeto aberto");
            if(imported)status_=QCoreApplication::translate("Scalar", "Projeto importado e salvo neste dispositivo");
            if(recovered||(!imported&&(result.compacted||result.legacyStorage))){
                // Rewriting storage must preserve the board's last edit time.
                dirty_=true;
                coverDirty_|=result.compacted;
                beginSave();
            }
        } else {status_=result.error;qCWarning(appLog)<<status_;}
        pendingImportFolder_.clear();emit changed();
    });
}
bool AppController::eventFilter(QObject* watched,QEvent* event){
    if(event->type()==QEvent::Show||event->type()==QEvent::WinIdChange
       ||(event->type()==QEvent::PlatformSurface&&static_cast<QPlatformSurfaceEvent*>(event)->surfaceEventType()==QPlatformSurfaceEvent::SurfaceCreated)){
        if(auto* window=qobject_cast<QWindow*>(watched)){const auto mode=theme();applyWindowTheme(window,mode=="Dark"||(mode=="System"&&systemDark()));}
    }
    if(watched==qGuiApp && event->type()==QEvent::ApplicationPaletteChange)emit preferencesChanged();
    return QObject::eventFilter(watched,event);
}
AppController::~AppController(){
    if(!closed_)flush();
    loadWatcher_.waitForFinished();
    // takeResult() invalidates the completed page futures on Qt 6.4.
    if(pageOpenWatcher_.isRunning())pageOpenWatcher_.waitForFinished();
    if(prefetchWatcher_.isRunning())prefetchWatcher_.waitForFinished();
    imageWatcher_.waitForFinished();
    pageImagesWatcher_.waitForFinished();
    textWatcher_.waitForFinished();
    textRasterWatcher_.waitForFinished();
    trashWatcher_.waitForFinished();
    closedLinesWatcher_.waitForFinished();
    pdfWatcher_.waitForFinished();
    thumbnailsWatcher_.waitForFinished();
    readingWatcher_.waitForFinished();
    exportWatcher_.waitForFinished();
}
QColor AppController::pageColor() const { const auto c=page()?page()->background:0xffffffff;return QColor(int((c>>24)&255),int((c>>16)&255),int((c>>8)&255),int(c&255)); }
#ifdef Q_OS_LINUX
void AppController::watchDesktopColorScheme() {
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected())
        return;
    bus.connect(portalService, portalPath, portalSettings, QStringLiteral("SettingChanged"),
                this, SLOT(desktopSettingChanged(QString,QString,QDBusVariant)));
    auto request = QDBusMessage::createMethodCall(portalService, portalPath, portalSettings,
                                                  QStringLiteral("Read"));
    request << appearanceGroup << colorSchemeKey;
    auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(request), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher* call) {
        const QDBusPendingReply<QDBusVariant> reply = *call;
        if (!reply.isError())
            setDesktopColorScheme(reply.value().variant());
        call->deleteLater();
    });
}

void AppController::desktopSettingChanged(const QString& group, const QString& key,
                                          const QDBusVariant& value) {
    if (group == appearanceGroup && key == colorSchemeKey)
        setDesktopColorScheme(value.variant());
}

void AppController::setDesktopColorScheme(const QVariant& value) {
    // Settings.Read wraps the setting in two D-Bus variants.
    const auto setting = value.metaType() == QMetaType::fromType<QDBusVariant>()
        ? value.value<QDBusVariant>().variant() : value;
    if (setting.metaType().id() != QMetaType::UInt)
        return;
    const auto scheme = setting.toUInt();
    std::optional<bool> dark;
    if (scheme == 1 || scheme == 2)
        dark = scheme == 1;
    if (desktopDark_ != dark) {
        desktopDark_ = dark;
        emit preferencesChanged();
    }
}
#endif
bool AppController::systemDark() const {
#ifdef Q_OS_LINUX
    if (desktopDark_.has_value())
        return *desktopDark_;
#endif
#if QT_VERSION >= QT_VERSION_CHECK(6,5,0)
    const auto scheme=qGuiApp->styleHints()->colorScheme();
    if(scheme!=Qt::ColorScheme::Unknown)return scheme==Qt::ColorScheme::Dark;
#endif
    return QGuiApplication::palette().color(QPalette::Window).lightness()<128;
}
QString AppController::theme() const { return library_->setting("theme","System").toString(); }
void AppController::setNumericDragCursor(QObject* field,bool active){
    setNumericFieldDragCursor(field,active);
}
void AppController::setTheme(const QString& v){if(v!="Light"&&v!="Dark"&&v!="System")return;library_->setSetting("theme",v);emit preferencesChanged();}
bool AppController::reducedEffects() const {return library_->setting("reducedEffects",false).toBool();}
void AppController::setReducedEffects(bool v){library_->setSetting("reducedEffects",v);emit preferencesChanged();}
bool AppController::disableToolbarBlur() const {return library_->setting("disableToolbarBlur",false).toBool();}
void AppController::setDisableToolbarBlur(bool value){if(value==disableToolbarBlur())return;library_->setSetting("disableToolbarBlur",value);emit preferencesChanged();}
QString AppController::defaultSize() const{return library_->setting("defaultSize","A4").toString();}
bool AppController::defaultLatexEnabled() const {return library_->setting("defaultLatexEnabled",false).toBool();}
QColor AppController::customPenColor() const {return QColor(library_->setting("customPenColor","#268fb5").toString());}
void AppController::setCustomPenColor(const QColor& value){if(!value.isValid()||value==customPenColor())return;library_->setSetting("customPenColor",value.name(QColor::HexArgb));emit preferencesChanged();}
QColor AppController::customMarkerColor() const {return QColor(library_->setting("customMarkerColor","#b98624").toString());}
void AppController::setCustomMarkerColor(const QColor& value){if(!value.isValid()||value==customMarkerColor())return;library_->setSetting("customMarkerColor",value.name(QColor::HexArgb));emit preferencesChanged();}
void AppController::setDefaultLatexEnabled(bool value){library_->setSetting("defaultLatexEnabled",value);setSessionLatexEnabled(value);emit preferencesChanged();}
void AppController::setSessionLatexEnabled(bool value){if(sessionLatexEnabled_==value)return;sessionLatexEnabled_=value;if(value)warmMathRuntime();emit sessionLatexEnabledChanged();}
void AppController::setDefaultSize(const QString& v){if(v!="A4"&&v!="Carta")return;library_->setSetting("defaultSize",v);emit preferencesChanged();}
bool AppController::defaultLandscape() const{return library_->setting("defaultLandscape",false).toBool();}
void AppController::setDefaultLandscape(bool v){library_->setSetting("defaultLandscape",v);emit preferencesChanged();}
QString AppController::defaultBackground() const{const auto value=library_->setting("defaultBackground","Pautado").toString();return value=="Branco"||value=="Preto"||value=="Verde"?"Sem grade":value;}
void AppController::setDefaultBackground(const QString& v){bool found=false;for(const auto& preset:gridPresets())if(preset.toMap().value("name").toString()==v)found=true;if(!found)return;library_->setSetting("defaultBackground",v);emit preferencesChanged();}
void AppController::install(Project p,const QString& path,const OpenProjectResult* prepared){
    readingInFlight_.clear();requestReadingPreviews(-1,-1);
    ++projectGeneration_;preparedPages_.clear();prefetchIndex_=1;
    setSessionLatexEnabled(defaultLatexEnabled());setSessionCompassMarkCenter(true);
    project_=std::move(p);currentPage_=0;path_=path;coverDirty_=!QFileInfo::exists(path+".png");
    images_.clear();preparedImages_.clear();textRasterInputs_.clear();textMeshes_.clear();textMathColors_.clear();textSizes_.clear();histories_.clear();
    thumbnails_.clear();dirtyThumbnails_.clear();requestedThumbnails_.clear();renderingThumbnails_.clear();
    for(const auto& page:project_.pages)dirtyThumbnails_.insert(QString::fromStdString(page.id));
    pageOpening_=false;pdfCache_.clear();dirty_=false;++revision_;textRasterRevision_=0;
    // Install the first page's visuals before notifying the canvas: opening a
    // board must never expose empty text boxes while a second job renders them.
    if(prepared){
        images_=prepared->document.images;
        preparedImages_=prepared->document.preparedImages;
        for(const auto& t:page()->texts){
            const auto key=QString::fromStdString(t.id);const auto visual=prepared->texts.constFind(key);
            if(visual==prepared->texts.cend())continue;
            cacheTextVisual(t.id,*visual);textRasterInputs_.insert(key,{t,prepared->scale,pageColor()});
        }
    }
    scheduleThumbnails();refreshPdf(textRasterScale_);
    emit pagesChanged();emit pageChanged();emit documentChanged();emit changed();
    QTimer::singleShot(0,this,&AppController::prefetchNextPage);
}
void AppController::prefetchNextPage(){
    if(!active()||leaving()||prefetchWatcher_.isRunning())return;
    while(prefetchIndex_<pageCount()){
        const auto& candidate=project_.pages[prefetchIndex_++];
        if(preparedPages_.contains(QString::fromStdString(candidate.id)))continue;
        const auto snapshot=candidate;const double scale=std::pow(2.,std::ceil(std::log2(std::clamp(textRasterRequestedScale_*1.5,1.,64.))));prefetchGeneration_=projectGeneration_;
        prefetchWatcher_.setFuture(QtConcurrent::run(&prefetchPool_,[snapshot,scale]{return prepareOpenedProject(ProjectStore::resolvePage(snapshot,true),scale);}));return;
    }
}
void AppController::beginPageOpen(int index){
    if(pageOpening_||index<0||index>=pageCount())return;
    pendingPageId_=project_.pages[index].id;pageOpenGeneration_=projectGeneration_;
    const auto id=QString::fromStdString(pendingPageId_);
    if(preparedPages_.contains(id)){finishPageOpen(preparedPages_.take(id));return;}
    pageOpening_=true;emit changed();const auto snapshot=project_.pages[index];
    const double scale=std::pow(2.,std::ceil(std::log2(std::clamp(textRasterRequestedScale_*1.5,1.,64.))));
    pageOpenWatcher_.setFuture(QtConcurrent::run([snapshot,scale]{return prepareOpenedProject(ProjectStore::resolvePage(snapshot,true),scale);}));
}
void AppController::finishPageOpen(OpenProjectResult prepared){
    pageOpening_=false;
    const auto requestedId=std::exchange(pendingPageId_,{});
    if(pageOpenGeneration_!=projectGeneration_){emit changed();return;}
    if(!prepared.document){status_=prepared.document.error;emit changed();return;}
    const auto found=std::find_if(project_.pages.begin(),project_.pages.end(),[&](const Page& page){return page.id==requestedId;});
    if(found==project_.pages.end()){emit changed();return;}
    if(prepared.document.project.pages.front().id!=requestedId){
        const auto completedId=QString::fromStdString(prepared.document.project.pages.front().id);preparedPages_.insert(completedId,std::move(prepared));beginPageOpen(int(found-project_.pages.begin()));return;
    }
    const int index=int(found-project_.pages.begin());*found=std::move(prepared.document.project.pages.front());
    for(auto it=prepared.document.images.cbegin();it!=prepared.document.images.cend();++it)images_.insert(it.key(),it.value());
    preparedImages_.insert(prepared.document.preparedImages);
    const auto color=found->background;const QColor background((color>>24)&255,(color>>16)&255,(color>>8)&255,color&255);
    for(const auto& text:found->texts){const auto id=QString::fromStdString(text.id);const auto visual=prepared.texts.constFind(id);if(visual!=prepared.texts.cend()){cacheTextVisual(text.id,*visual);textRasterInputs_.insert(id,{text,prepared.scale,background});}}
    preparedPages_.remove(QString::fromStdString(requestedId));selectPage(index);emit changed();
}
void AppController::newProject(const QString& name,const QString& preset,double width,double height,bool landscape,const QString& background,const QString& pageColor) {
    if(loading_)return;
    PageSize size=preset=="A4"?PageSize::a4():preset=="Carta"?PageSize::letter():PageSize{width,height};
    if(preset=="Infinito"){size=PageSize::a4();size.infinite=true;}
    if(!size.valid()){status_=QCoreApplication::translate("Scalar", "Use dimensões entre 10 e 5000 mm.");emit changed();return;}
    if(landscape&&size.widthMm<size.heightMm)std::swap(size.widthMm,size.heightMm);
    if(!landscape&&size.widthMm>size.heightMm)std::swap(size.widthMm,size.heightMm);
    if(!flush())return;
    Project p{newId(),(name.trimmed().isEmpty()?QCoreApplication::translate("Scalar", "Quadro sem título"):name.trimmed()).toStdString(),now().toStdString(),now().toStdString(),{}};
    const bool dark=theme()=="Dark"||(theme()=="System"&&systemDark());
    const QColor chosen=pageColor.isEmpty()?QColor(dark?"#000000":"#ffffff"):QColor(pageColor);
    if(!chosen.isValid()){status_=QCoreApplication::translate("Scalar", "Cor de página inválida.");emit changed();return;}
    const auto rgba=(std::uint32_t(chosen.red())<<24)|(std::uint32_t(chosen.green())<<16)|(std::uint32_t(chosen.blue())<<8)|255;
    p.pages.push_back({newId(),size,rgba,{}});
    for(const auto& preset:backgroundPresets())if(preset.toMap().value("name").toString()==background){std::uint32_t ignored;parseBackground(preset.toMap(),ignored,p.pages[0].backgroundStyle);}
    const QString directory=newProjectDirectory_.isEmpty()?dataDir_+"/projects":newProjectDirectory_;
    const QString path=directory+"/"+QString::fromStdString(p.id)+".board";
    install(std::move(p),path); mutate(); beginSave();
}
void AppController::newDefault(){newProject(QCoreApplication::translate("Scalar", "Novo quadro"),defaultSize(),210,297,defaultLandscape(),defaultBackground());}
bool AppController::renameProject(const QString& id,const QString& name){
    const auto label=name.trimmed();
    if(label.isEmpty()||label.size()>120||renamePending_||loading_)return false;
    if(active()&&id==QString::fromStdString(project_.id)){
        if(projectName()!=label){project_.name=label.toStdString();mutate();}
        return true;
    }
    if(busy())return false;
    const auto entry=library_->project(id);if(entry.isEmpty())return false;
    if(entry.value("name").toString()==label)return true;
    const auto path=entry.value("originalPath").toString(),updated=now();
    renamePending_=true;status_=QCoreApplication::translate("Scalar", "Salvando nome do quadro");emit changed();
    renameWatcher_.setFuture(QtConcurrent::run([id,label,path,updated]{
        auto loaded=ProjectStore::load(path);
        QString error=loaded.error;
        if(loaded){
            if(QString::fromStdString(loaded.project.id)!=id)error=QCoreApplication::translate("Scalar", "O arquivo não corresponde ao quadro.");
            else {loaded.project.name=label.toStdString();loaded.project.updatedAt=updated.toStdString();error=ProjectStore::save(path,loaded.project);}
        }
        return SaveResult{error,id,label,path,updated,0};
    }));
    return true;
}
void AppController::finishRename(){
    if(!renamePending_||renameWatcher_.isRunning())return;
    const auto result=renameWatcher_.result();renamePending_=false;
    if(result.error.isEmpty()){library_->remember(result.id,result.name,result.path,result.updated);emit recentChanged();status_=QCoreApplication::translate("Scalar", "Nome do quadro atualizado");}
    else status_=QCoreApplication::translate("Scalar", "Não foi possível renomear: ")+result.error;
    emit changed();
}
QVariantList AppController::searchProjects(const QString& query,const QString& folderId,const QString& scope) const{
    const auto normalize=[](const QString& input){
        QString result;
        for(const auto character:input.normalized(QString::NormalizationForm_D).toCaseFolded())
            if(character.category()!=QChar::Mark_NonSpacing&&character.category()!=QChar::Mark_SpacingCombining)result+=character;
        return result;
    };
    const auto term=normalize(query.trimmed());QVariantList result;
    for(const auto& value:library_->recent()){
        const auto entry=value.toMap();
        if(term.isEmpty()&&scope=="folder"&&entry.value("folderId").toString()!=folderId)continue;
        if(!normalize(entry.value("name").toString()).contains(term))continue;
        result.append(value);
        if(term.isEmpty()&&scope=="recent"&&result.size()==12)break;
    }
    return result;
}
void AppController::newDefaultInFolder(const QString& folderId){
    if(folderId.isEmpty()) { newDefault(); return; }
    bool exists=false;
    for(const auto& entry:folders())if(entry.toMap().value("id").toString()==folderId){exists=true;break;}
    if(!exists){status_=QCoreApplication::translate("Scalar", "A pasta não está mais disponível.");emit changed();return;}
    pendingFolderId_=folderId;
    newDefault();
}
void AppController::mutate(){if(active())recorder_.capture(current());dirty_=true;if(currentPage_==0)coverDirty_=true;++revision_;project_.updatedAt=now().toStdString();autosave_.start();refreshTextTextures(textRasterRequestedScale_);if(page()){const auto id=QString::fromStdString(page()->id);dirtyThumbnails_.insert(id);renderingThumbnails_.remove(id);
    if(readingInFlight_==id)readingInFlight_.clear();
    if(readingPreviews_.remove(id))emit readingPreviewsChanged();
    if(readingQueue_.contains(id))startReadingPreview();
}scheduleThumbnails();emit documentChanged();emit changed();}
void AppController::addStroke(StrokeObject s){if(!active()||constructionPlayback()||loading_||s.samples.empty())return;s.properties.zIndex=nextZIndex();history().add(current(),std::move(s));mutate();}
void AppController::fillRegion(Point seed,QColor color,double opacity){
    if(!active()||documentBusy())return;
    fillPending_=true;fillRevision_=revision_;fillPageId_=current().id;status_=QCoreApplication::translate("Scalar", "Identificando região fechada");emit changed();
    const auto snapshot=current();fillWatcher_.setFuture(QtConcurrent::run([snapshot,seed,color,opacity]{return fillInkRegion(snapshot,seed,color,2.,opacity);}));
}
std::int64_t AppController::nextZIndex() const{
    std::int64_t value=0;if(page()){for(const auto& s:page()->strokes)value=std::max(value,s.properties.zIndex+1);for(const auto& s:page()->shapes)value=std::max(value,s.properties.zIndex+1);for(const auto& s:page()->images)value=std::max(value,s.properties.zIndex+1);for(const auto& s:page()->texts)value=std::max(value,s.properties.zIndex+1);}return value;
}
void AppController::addRecognizedStroke(StrokeObject stroke,ShapeObject shape){
    const auto id=shape.id;const bool line=shape.kind==ShapeKind::Line;
    if(!active()||loading_)return;stroke.properties.zIndex=nextZIndex();shape.properties.zIndex=stroke.properties.zIndex;
    shape=alignCircularSector(current(),std::move(shape));
    history().add(current(),stroke);history().apply(current(),{{CanvasObject(stroke),CanvasObject(std::move(shape))}},CommandKind::ConvertStrokeToShape);mutate();if(line)closeLines(id);
}
void AppController::importImage(const QUrl& url,QPointF center){
    importImages({url},center);
}
void AppController::importImages(const QVariantList& urls,QPointF center){
    if(!active()||loading_||imageImportPending_||urls.isEmpty())return;QList<QUrl> sources;
    for(auto value:urls){
        // QML URL lists can wrap each entry in an additional QVariant.
        while(value.metaType()==QMetaType::fromType<QVariant>())value=value.value<QVariant>();
        const auto url=value.toUrl();
        if(url.isLocalFile()||url.scheme()=="http"||url.scheme()=="https"||url.scheme()=="data")sources.append(url);
        else if(QFileInfo(value.toString()).isAbsolute())sources.append(QUrl::fromLocalFile(value.toString()));
    }
    if(sources.isEmpty()){status_=QCoreApplication::translate("Scalar", "Nenhuma imagem local ou da web foi encontrada.");emit changed();return;}if(sources.size()>32){status_=QCoreApplication::translate("Scalar", "Importe até 32 imagens por vez.");emit changed();return;}
    importProjectId_=QString::fromStdString(project_.id);importPageId_=QString::fromStdString(page()->id);const auto size=page()->size;
    imageImportPending_=true;imageWatcher_.setFuture(QtConcurrent::run([sources,center,size]{std::vector<ImportedImage> result;qint64 memory=0;int offset=0;
        for(const auto& source:sources){auto image=importImageUrl(source,{center.x()+offset,center.y()+offset},size);memory+=image.image.sizeInBytes();
            if(memory>256*1024*1024){result.push_back({{},{},QCoreApplication::translate("Scalar", "O lote excede 256 MiB de imagens decodificadas.")});break;}
            if(image.error.isEmpty())offset+=3;result.push_back(std::move(image));}return result;
    }));status_=QCoreApplication::translate("Scalar", "Importando imagens");emit changed();
}
void AppController::importImageData(QImage image,QPointF center){
    if(!active()||loading_||imageImportPending_||image.isNull())return;
    const auto size=page()->size;importProjectId_=QString::fromStdString(project_.id);importPageId_=QString::fromStdString(page()->id);
    imageImportPending_=true;imageWatcher_.setFuture(QtConcurrent::run([image=std::move(image),center,size]{return std::vector<ImportedImage>{encodeImage(image,{center.x(),center.y()},size)};}));status_=QCoreApplication::translate("Scalar", "Importando imagem");emit changed();
}
void AppController::pasteImage(QPointF center){
    if(!active()||loading_||imageImportPending_)return;
    const auto* mime=QGuiApplication::clipboard()->mimeData();
    if(mime->hasImage())importImageData(QGuiApplication::clipboard()->image(),center);
    else if(mime->hasUrls()&&!mime->urls().isEmpty()){const auto url=mime->urls().first();if(QFileInfo(url.toLocalFile()).suffix().compare("pdf",Qt::CaseInsensitive)==0)inspectPdfFile(url);else {QVariantList urls;for(const auto& u:mime->urls())urls.append(u);importImages(urls,center);}}
    else if(mime->hasText())upsertText({},center,{{"source",mime->text()},{"color",pageColor().lightness()<128?"#f4f4f5":"#263345"}});
    else {status_=QCoreApplication::translate("Scalar", "A área de transferência não contém imagem ou texto.");emit changed();}
}
void AppController::addShape(ShapeObject shape){const auto id=shape.id;const bool line=shape.kind==ShapeKind::Line;if(!active()||constructionPlayback()||loading_)return;shape.properties.zIndex=nextZIndex();history().apply(current(),{{{},CanvasObject(std::move(shape))}},CommandKind::AddObject);mutate();if(line)closeLines(id);}
void AppController::changeObjects(std::vector<ObjectChange> changes,CommandKind kind){if(!active()||constructionPlayback()||loading_||changes.empty())return;history().apply(current(),std::move(changes),kind);mutate();}
void AppController::eraseObjects(std::vector<ObjectChange> changes,std::vector<StrokeObject> recoverable){if(!active()||constructionPlayback()||loading_||changes.empty())return;history().erase(current(),std::move(changes),std::move(recoverable));mutate();}
bool AppController::recognitionEnabled() const{return recognitionEnabled_;}
void AppController::setShortenGuidedStroke(bool value){
    if(value==shortenGuidedStroke_)return;
    shortenGuidedStroke_=value;library_->setSetting("shortenGuidedStroke",value);emit preferencesChanged();
}
void AppController::setRecognitionEnabled(bool value){recognitionEnabled_=value;library_->setSetting("recognitionEnabled",value);emit preferencesChanged();}
int AppController::holdDelay() const{return holdDelay_;}
void AppController::setHoldDelay(int value){holdDelay_=std::clamp(value,250,1500);library_->setSetting("holdDelay",holdDelay_);emit preferencesChanged();}
void AppController::undo(){if(active()&&!constructionPlayback()){const auto size=current().size;if(history().undo(current())){mutate();if(size.widthMm!=pageWidth()||size.heightMm!=pageHeight()||size.infinite!=pageInfinite())emit pagesChanged();}}}
void AppController::redo(){if(active()&&!constructionPlayback()){const auto size=current().size;if(history().redo(current())){mutate();if(size.widthMm!=pageWidth()||size.heightMm!=pageHeight()||size.infinite!=pageInfinite())emit pagesChanged();}}}
void AppController::save(){if(active()&&!loading_){manualSaving_=true;dirty_=true;beginSave();emit changed();}}
void AppController::saveAs(const QUrl& url){
    if(!active()||loading_||!url.isLocalFile()||url.toLocalFile().isEmpty())return;
    manualSaving_=true;
    if(savePending_){queuedSaveAs_=url.toLocalFile();emit changed();return;}
    path_=url.toLocalFile();
    if(!path_.endsWith(".scalar",Qt::CaseInsensitive)&&!path_.endsWith(".board",Qt::CaseInsensitive))path_+=".scalar";
    dirty_=true;coverDirty_=true;beginSave();
}
void AppController::beginSave(){
    if(!active()||!dirty_||loading_)return;
    if(savePending_){autosave_.start();return;}
    auto snapshot=project_;const auto path=path_;const auto recovery=dataDir_+"/session.board";const auto rev=revision_;
    const auto cover=library_->coverPath(QString::fromStdString(snapshot.id),path);
    const bool saveCover=coverDirty_||!QFileInfo::exists(cover);
    status_=QCoreApplication::translate("Scalar", "Salvando");
    savePending_=true;
    saveWatcher_.setFuture(QtConcurrent::run([snapshot=std::move(snapshot),path,recovery,rev,saveCover,cover]{
        const auto error=ProjectStore::saveCopies({recovery,path},snapshot);
        const bool coverSaved=error.isEmpty()&&saveCover&&QDir().mkpath(QFileInfo(cover).absolutePath())&&saveThumbnail(snapshot,cover);
        return SaveResult{error,QString::fromStdString(snapshot.id),QString::fromStdString(snapshot.name),path,QString::fromStdString(snapshot.updatedAt),rev,coverSaved};
    }));emit changed();
}
void AppController::finishSave(){
    if(!savePending_||!saveWatcher_.future().isValid()||saveWatcher_.isRunning())return;
    savePending_=false;
    const auto r=saveWatcher_.result();
    if(r.error.isEmpty()) {
        library_->remember(r.id,r.name,r.path,r.updated);
        if(r.id==QString::fromStdString(project_.id) && !pendingFolderId_.isEmpty()){
            library_->moveToFolder(r.id,pendingFolderId_);
            pendingFolderId_.clear();
        }
        emit recentChanged();
        if(r.revision==revision_ && r.id==QString::fromStdString(project_.id)){dirty_=false;if(r.coverSaved)coverDirty_=false;status_=QCoreApplication::translate("Scalar", "Salvo neste dispositivo");} else {status_=QCoreApplication::translate("Scalar", "Alterações pendentes");autosave_.start();}
    } else {status_=QCoreApplication::translate("Scalar", "Falha ao salvar: ")+r.error;qCWarning(appLog)<<status_;if(leaving()){leaveError_=status_;leaveTimer_.stop();}}
    if(!queuedSaveAs_.isEmpty()){
        const auto target=queuedSaveAs_;queuedSaveAs_.clear();saveAs(QUrl::fromLocalFile(target));return;
    }
    if(manualSaving_&&dirty_&&r.error.isEmpty()){beginSave();return;}
    manualSaving_=false;
    emit changed();
}
bool AppController::flush(){
    if(duplicatePending_){duplicateWatcher_.waitForFinished();finishDuplicate();}
    if(renamePending_){renameWatcher_.waitForFinished();finishRename();}
    if(pdfPending_){status_=QCoreApplication::translate("Scalar", "Aguarde a leitura do PDF.");emit changed();return false;}
    if(textPending_){status_=QCoreApplication::translate("Scalar", "Aguarde a conversão do texto.");emit changed();return false;}
    if(imageImportPending_){status_=QCoreApplication::translate("Scalar", "Aguarde a importação da imagem.");emit changed();return false;}
    autosave_.stop();
    if(savePending_){saveWatcher_.waitForFinished();finishSave();}
    if(active()&&dirty_){beginSave();saveWatcher_.waitForFinished();finishSave();}
    return !dirty_;
}
void AppController::open(const QUrl& url){if(url.isLocalFile())openPath(url.toLocalFile());}
bool AppController::canImportProject(const QUrl& url) const {
    if(!url.isLocalFile())return false;
    const QFileInfo file(url.toLocalFile());const auto suffix=file.suffix();
    return file.isFile()&&file.isReadable()&&(suffix.compare("scalar",Qt::CaseInsensitive)==0||suffix.compare("board",Qt::CaseInsensitive)==0||suffix.compare("zip",Qt::CaseInsensitive)==0);
}
void AppController::requestImportProject(const QUrl& url,const QString& folderId,bool openAfterImport){
    if(leaving()||loading_||!canImportProject(url))return;
    openImportedProject_=active()||openAfterImport;
    pendingImportFolder_=folderId;
    if(active())for(const auto& value:library_->recent()){
        const auto record=value.toMap();if(record["id"].toString()==QString::fromStdString(project_.id)){pendingImportFolder_=record["folderId"].toString();break;}
    }
    pendingImportSource_=url.toLocalFile();beginLeaving(LeaveAction::ImportProject);
}
void AppController::beginProjectImport(){
    const auto source=pendingImportSource_;pendingImportSource_.clear();
    const auto projectsDir=dataDir_+"/projects";
    loading_=true;importingProject_=true;pendingOpenPath_.clear();pendingFolderId_.clear();status_=QCoreApplication::translate("Scalar", "Importando quadro");
    const double scale=std::pow(2.,std::ceil(std::log2(std::clamp(textRasterRequestedScale_*1.5,1.,64.))));
    // Snapshot on the SQLite owner thread. Explicit drops into library
    // folders remain copy operations. File reads run on the worker.
    const auto candidates=openImportedProject_&&source.endsWith(".scalar",Qt::CaseInsensitive)
        ?library_->importCandidates(source):QVariantList{};
    loadWatcher_.setFuture(QtConcurrent::run(loadBoardFile,source,candidates,projectsDir,scale,true));
    emit changed();
}
void AppController::openPath(const QString& path){
    for(const auto& value:library_->trash()){const auto e=value.toMap();if(QFileInfo(e["originalPath"].toString()).absoluteFilePath()==QFileInfo(path).absoluteFilePath()||QFileInfo(e["trashPath"].toString()).absoluteFilePath()==QFileInfo(path).absoluteFilePath()){status_=QCoreApplication::translate("Scalar", "Restaure o quadro na lixeira antes de abri-lo.");emit changed();return;}}
    if(leaving()||trashPending_||loading_||pageLoading())return;
    if(active()&&(dirty_||savePending_)){pendingOpenPath_=path;beginLeaving(LeaveAction::OpenProject);return;}
    if(!flush())return;loading_=true;pendingOpenPath_=path;status_=QCoreApplication::translate("Scalar", "Abrindo projeto");
    const double scale=std::pow(2.,std::ceil(std::log2(std::clamp(textRasterRequestedScale_*1.5,1.,64.))));
    const auto candidates=path.endsWith(".scalar",Qt::CaseInsensitive)?library_->importCandidates(path):QVariantList{};
    loadWatcher_.setFuture(QtConcurrent::run(loadBoardFile,path,candidates,dataDir_+"/projects",scale,false));
    emit changed();
}
void AppController::home(){if(loading_||pageLoading()||!flush())return;++projectGeneration_;preparedPages_.clear();project_={};status_.clear();currentPage_=0;images_.clear();preparedImages_.clear();textRasterInputs_.clear();textMeshes_.clear();textMathColors_.clear();textSizes_.clear();histories_.clear();thumbnails_.clear();dirtyThumbnails_.clear();requestedThumbnails_.clear();renderingThumbnails_.clear();pdfCache_.clear();thumbnailsTimer_.stop();++revision_;emit pagesChanged();emit pageChanged();emit documentChanged();emit changed();}
void AppController::requestNewInCurrentFolder(){if(active()&&!loading_&&!leaving())beginLeaving(LeaveAction::NewProject);}
void AppController::requestHome(){beginLeaving(LeaveAction::Home);}
void AppController::requestShutdown(){beginLeaving(LeaveAction::Shutdown);}
void AppController::beginLeaving(LeaveAction action){
    if(leaving()){
        if(action==LeaveAction::Shutdown)leaveAction_=action;
        return;
    }
    leaveAction_=action;leaveError_.clear();autosave_.stop();thumbnailsTimer_.stop();
    leaveTimer_.start();emit changed();
}
void AppController::retryLeaving(){if(!leaving()||leaveError_.isEmpty())return;leaveError_.clear();leaveTimer_.start();emit changed();}
void AppController::cancelLeaving(){leaveTimer_.stop();leaveAction_=LeaveAction::None;leaveError_.clear();pendingImportSource_.clear();pendingImportFolder_.clear();emit changed();}
void AppController::continueLeaving(){
    if(!leaving()||!leaveError_.isEmpty())return;
    // Let pending edits finish and keep the event loop free to animate the
    // saving dialog. Never wait for a worker from a navigation/close event.
    if(loading_||pageLoading()||imageImportPending_||textPending_||trashPending_||pdfPending_||renamePending_||fillPending_||exportPending_
       ||closedLinesWatcher_.isRunning()||thumbnailsPending_||textRasterPending_||savePending_)return;
    autosave_.stop();
    if(active()&&dirty_){beginSave();return;}
    const auto action=leaveAction_;leaveTimer_.stop();leaveAction_=LeaveAction::None;
    if(action==LeaveAction::Home)home();
    else if(action==LeaveAction::OpenProject){const auto path=pendingOpenPath_;pendingOpenPath_.clear();openPath(path);}
    else if(action==LeaveAction::ImportProject)beginProjectImport();
    else if(action==LeaveAction::NewProject){
        // The previous project is saved before choosing the destination for
        // its successor, including both library folders and external paths.
        QString folder;
        for(const auto& value:library_->recent()){const auto record=value.toMap();if(record.value("id").toString()==QString::fromStdString(project_.id)){folder=record.value("folderId").toString();break;}}
        newProjectDirectory_=QFileInfo(path_).absolutePath();
        pendingFolderId_=folder;
        newDefault();
        newProjectDirectory_.clear();
    }
    else if(shutdown()){emit changed();emit shutdownReady();}
}
void AppController::recover(){if(!recovery_)return;recovery_=false;openPath(dataDir_+"/session.board");}
void AppController::discardRecovery(){recovery_=false;QFile::remove(dataDir_+"/session.board");emit changed();}
bool AppController::shutdown(){
    if(loading_||trashPending_||fillPending_)return false;
    if(!flush())return false;
    QFile::remove(dataDir_+"/session.board");library_->setSetting("cleanShutdown","true");closed_=true;return true;
}
QVariantMap AppController::background() const {return backgroundValues(page()?page()->background:0xffffffff,page()?page()->backgroundStyle:BackgroundStyle{});}
QVariantList AppController::backgroundPresets() const {auto presets=builtinBackgrounds();presets.append(library_->backgroundPresets());return presets;}
bool AppController::validBackground(const QVariantMap& values) const {std::uint32_t color;BackgroundStyle style;return parseBackground(values,color,style);}
void AppController::setBackground(const QVariantMap& values){
    std::uint32_t color;BackgroundStyle style;
    if(!active()||loading_||!parseBackground(values,color,style))return;
    if(page()->background==color&&page()->backgroundStyle==style)return;
    history().background(current(),color,style);mutate();
}
void AppController::applyBackgroundPreset(const QString& name){for(const auto& preset:gridPresets())if(preset.toMap().value("name").toString()==name){auto value=background();for(const auto* key:{"gridType","spacingX","spacingY"})value[key]=preset.toMap().value(key);setBackground(value);return;}}
void AppController::saveBackgroundPreset(const QString& name,const QVariantMap& values){
    std::uint32_t color;BackgroundStyle style;const auto label=name.trimmed();
    if(label.isEmpty()||label.size()>80||!parseBackground(values,color,style))return;
    for(const auto& builtin:builtinBackgrounds())if(builtin.toMap().value("name").toString()==label){status_=QCoreApplication::translate("Scalar", "Escolha um nome diferente dos presets padrão.");emit changed();return;}
    if(library_->saveBackgroundPreset(label,backgroundValues(color,style)))emit preferencesChanged();
}

QStringList AppController::fontFamilies() const {
    auto families=QFontDatabase::families();
    const auto primary=defaultTextFont();
    families.removeAll(primary);families.removeAll(QStringLiteral("Lobster Two"));
    families.prepend(QStringLiteral("Lobster Two"));families.prepend(primary);
    return families;
}
QString AppController::defaultTextFont() const {return latexTextFont();}
QFont AppController::textFont(const QString& family,int pixelSize,bool bold,bool italic) const {return documentFont(family,pixelSize,bold,italic);}
QVariantMap AppController::textEmphasis(QObject* document,int start,int end) const {return scalar::textEmphasis(document,start,end);}
void AppController::formatTextSelection(QObject* document,int start,int end,bool bold,bool enabled){scalar::formatTextSelection(document,start,end,bold,enabled);}
void AppController::colorTextSelection(QObject* document,int start,int end,const QColor& color){scalar::colorTextSelection(document,start,end,color);}
QVariantList AppController::textFormats(QObject* document,bool bold,bool italic) const {return scalar::textFormats(document,bold,italic);}
void AppController::setTextLineSpacing(QObject* document,double value){scalar::setTextLineSpacing(document,value);}
void AppController::formatTextMetric(QObject* document,int start,int end,const QString& key,double value){
    scalar::formatTextMetric(document,start,end,key,value);
}
void AppController::restoreTextFormats(QObject* document,const QVariantList& formats){scalar::restoreTextFormats(document,formats);}
void AppController::alignTextSelection(QObject* document,int start,int end,int alignment){scalar::alignTextSelection(document,start,end,alignment);}
int AppController::textAlignment(QObject* document,int position) const {return scalar::textAlignment(document,position);}
QVariantList AppController::textParagraphs(QObject* document) const {return scalar::textParagraphs(document);}
void AppController::restoreTextParagraphs(QObject* document,int alignment,const QVariantList& paragraphs){scalar::restoreTextParagraphs(document,alignment,paragraphs);}
QVariantMap AppController::textValues(const QString& id) const {
    if(page())if(auto object=findObject(*page(),id.toStdString()))if(const auto* t=std::get_if<TextObject>(&*object)){
        const auto c=t->style.rgba;const auto origin=t->corners[0],edge=t->corners[1]-origin;
        QVariantList paragraphs;
        for(const auto& p:t->paragraphs)
            paragraphs.append(QVariantMap{{"start",int(p.start)},{"alignment",p.alignment},{"lineSpacing",p.lineSpacing}});
        QVariantList formats;for(const auto& f:t->formats){QVariantMap span{{"start",int(f.start)},{"length",int(f.length)},{"bold",f.bold},{"italic",f.italic}};
            if(f.fontSizePt)span.insert("fontSizePt",f.fontSizePt);
            if(f.rgba){const auto c=*f.rgba;span.insert("color",QColor((c>>24)&255,(c>>16)&255,(c>>8)&255,c&255).name(QColor::HexArgb));}formats.append(span);}
        return {{"latexEnabled",t->latexEnabled},{"source",QString::fromStdString(t->source)},{"fontFamily",QString::fromStdString(t->fontFamily)},{"fontSizePt",t->fontSizePt},{"lineSpacing",t->lineSpacing},{"bold",t->bold},{"italic",t->italic},{"alignment",t->alignment},{"color",QColor((c>>24)&255,(c>>16)&255,(c>>8)&255,c&255).name()},
            {"paragraphs",paragraphs},{"formats",formats},{"x",origin.x},{"y",origin.y},{"width",length(edge)},{"height",length(t->corners[3]-origin)},{"rotation",std::atan2(edge.y,edge.x)*180/std::numbers::pi},{"boxWidthMm",t->boxWidthMm},{"boxHeightMm",t->boxHeightMm}};
    }return {};
}
void AppController::upsertText(const QString& id,QPointF position,const QVariantMap& v){
    if(!active()||loading_||textPending_)return;TextObject t;textBefore_.reset();
    if(!id.isEmpty()){
        auto original=findObject(*page(),id.toStdString());if(!original||!std::holds_alternative<TextObject>(*original))return;
        textBefore_=original;t=std::get<TextObject>(*original);++t.properties.revision;
    }else{t.id=newId();t.properties.zIndex=nextZIndex();t.corners={{position.x(),position.y()}};}
    const auto source=v.value("source").toString();const QColor c(v.value("color","#263345").toString());
    t.latexEnabled=v.value("latexEnabled",t.latexEnabled).toBool();
    t.source=source.toStdString();t.fontFamily=v.value("fontFamily",defaultTextFont()).toString().toStdString();t.fontSizePt=v.value("fontSizePt",16).toDouble();t.lineSpacing=v.value("lineSpacing",1).toDouble();t.bold=v.value("bold",false).toBool();t.italic=v.value("italic",false).toBool();t.alignment=v.value("alignment",0).toInt();
    t.boxWidthMm=v.value("boxWidthMm",t.boxWidthMm).toDouble();t.boxHeightMm=v.value("boxHeightMm",t.boxHeightMm).toDouble();
    if(t.fontFamily.empty())t.fontFamily=defaultTextFont().toStdString();
    if(!std::isfinite(t.boxWidthMm)||!std::isfinite(t.boxHeightMm)||t.boxWidthMm<0||t.boxWidthMm>10000||t.boxHeightMm<0||t.boxHeightMm>10000){textError_=QCoreApplication::translate("Scalar", "Dimensões da caixa de texto inválidas.");emit changed();return;}
    if(source.trimmed().isEmpty()||t.source.size()>32768||!c.isValid()||!std::isfinite(t.fontSizePt)||!std::isfinite(t.lineSpacing)||t.lineSpacing<.5||t.lineSpacing>3||t.fontSizePt<6||t.fontSizePt>144||t.alignment<0||t.alignment>3){textError_=QCoreApplication::translate("Scalar", "Use texto de até 32 KiB e tamanho de 6 a 144 pt.");emit changed();return;}
    if(v.contains("paragraphs")){
        t.paragraphs.clear();int previous=-1;
        for(const auto& value:v["paragraphs"].toList()){
            const auto p=value.toMap();const int start=p.value("start",-1).toInt(),alignment=p.value("alignment",-1).toInt();
            if(start<=previous||start>source.size()||alignment<0||alignment>3||(start>0&&source[start-1]!='\n')){textError_=QCoreApplication::translate("Scalar", "Alinhamento de parágrafo inválido.");emit changed();return;}
            const double spacing=p["lineSpacing"].toDouble();
            if(spacing && !(spacing>=.5 && spacing<=3)){textError_=QCoreApplication::translate("Scalar", "Espaçamento inválido.");emit changed();return;}
            t.paragraphs.push_back({std::size_t(start),alignment,spacing});previous=start;
        }
    }
    if(v.contains("formats")){
        t.formats.clear();int previous=0;
        for(const auto& value:v["formats"].toList()){const auto f=value.toMap();const int start=f["start"].toInt(),length=f["length"].toInt();
            if(start<previous||length<=0||start>source.size()||length>source.size()-start){textError_=QCoreApplication::translate("Scalar", "Formatação de texto inválida.");emit changed();return;}
            TextFormat span{std::size_t(start),std::size_t(length),f["bold"].toBool(),f["italic"].toBool()};
            span.fontSizePt=f["fontSizePt"].toDouble();
            if(span.fontSizePt && !(span.fontSizePt>=6 && span.fontSizePt<=144)){textError_=QCoreApplication::translate("Scalar", "Tamanho de fonte inválido.");emit changed();return;}
            if(f.contains("color")){const QColor color(f["color"].toString());if(!color.isValid()){textError_=QCoreApplication::translate("Scalar", "Cor de texto inválida.");emit changed();return;}
                span.rgba=(std::uint32_t(color.red())<<24)|(std::uint32_t(color.green())<<16)|(std::uint32_t(color.blue())<<8)|color.alpha();}
            t.formats.push_back(span);previous=start+length;
        }
    }
    t.style.rgba=(std::uint32_t(c.red())<<24)|(std::uint32_t(c.green())<<16)|(std::uint32_t(c.blue())<<8)|255;
    const auto background=pageColor();
    textProjectId_=QString::fromStdString(project_.id);textPageId_=QString::fromStdString(page()->id);textPending_=true;textError_.clear();textWatcher_.setFuture(QtConcurrent::run([t,background]{return prepareText(t,background);}));emit changed();
}
void AppController::refreshTextTextures(double scale){
    if(std::isfinite(scale)&&scale>0)textRasterRequestedScale_=scale;
    if(!active()||page()->texts.empty()||textRasterPending_)return;
    const double bucket=std::pow(2.,std::ceil(std::log2(std::clamp(textRasterRequestedScale_*1.5,1.,64.))));
    if(bucket==textRasterScale_&&textRasterRevision_==revision_)return;
    textRasterScale_=bucket;textRasterRevision_=revision_;
    std::vector<TextObject> texts;
    const auto background=pageColor();
    for(const auto& object:page()->texts){
        const auto key=QString::fromStdString(object.id);
        const auto cached=textRasterInputs_.constFind(key);
        if(cached!=textRasterInputs_.cend()&&cached->bucket==bucket&&cached->background==background
            &&sameTextVisual(cached->object,object))continue;
        texts.push_back(object);
        textRasterPendingInputs_.insert(key,{object,bucket,background});
    }
    if(texts.empty())return;
    textRasterProjectId_=QString::fromStdString(project_.id);
    textRasterPageId_=QString::fromStdString(page()->id);
    textRasterPending_=true;
    textRasterWatcher_.setFuture(QtConcurrent::run([texts=std::move(texts),bucket,background]{QHash<QString,TextVisual> result;for(const auto& t:texts){
        const auto natural=textNaturalSize(t);double gain=1;
        if(t.corners.size()==4)gain=std::max({1.,length(t.corners[1]-t.corners[0])/natural.width(),length(t.corners[3]-t.corners[0])/natural.height()});
        result.insert(QString::fromStdString(t.id),textVisual(t,bucket*gain,background));
    }return result;}));
}

bool AppController::deleteFolder(const QString& id){
    if(active()||busy()||!library_->deleteFolder(id,dataDir_+"/trash"))return false;
    for(const auto& value:library_->trash()){
        const auto entry=value.toMap();if(entry.value("isFolder").toBool()&&entry.value("id").toString()==id){
            trashPending_=true;trashWatcher_.setFuture(QtConcurrent::run([entry]{return moveProjectToTrash(entry);}));emit changed();emit recentChanged();return true;
        }
    }
    return false;
}
bool AppController::projectFileMissing(const QString& id) const {
    const auto entry=library_->project(id);
    return !entry.isEmpty() && !QFileInfo::exists(entry.value("originalPath").toString());
}
void AppController::trashProject(const QString& id,bool referenceOnly){
    if(active()||busy())return;auto entry=library_->project(id);if(entry.isEmpty())return;
    if(!QFileInfo::exists(entry.value("originalPath").toString())){
        const bool removed=library_->forgetMissingProject(id);
        status_=removed ? QCoreApplication::translate("Scalar", "Quadro removido da biblioteca") : QCoreApplication::translate("Scalar", "Não foi possível remover o quadro da biblioteca.");
        if(removed)emit recentChanged();
        emit changed();
        return;
    }
    if(referenceOnly){
        status_=QCoreApplication::translate("Scalar", "O arquivo está disponível novamente. Abra o menu do quadro para tentar outra vez.");
        emit changed();
        return;
    }
    entry["trashPath"]=dataDir_+"/trash/"+QUuid::createUuid().toString(QUuid::WithoutBraces)+".board";entry["deletedAt"]=now();
    if(!library_->recordTrash(entry)){status_=QCoreApplication::translate("Scalar", "Não foi possível registrar o quadro na lixeira.");emit changed();return;}
    trashPending_=true;trashWatcher_.setFuture(QtConcurrent::run([entry]{return moveProjectToTrash(entry);}));emit changed();emit recentChanged();
}
void AppController::restoreProject(const QString& id){
    if(active()||busy())return;for(const auto& value:library_->trash()){const auto e=value.toMap();if(e["id"].toString()==id){trashPending_=true;trashWatcher_.setFuture(QtConcurrent::run([e]{return restoreTrashedProject(e);}));emit changed();return;}}
}
void AppController::deleteProjectPermanently(const QString& id){
    if(active()||busy())return;for(const auto& value:library_->trash()){const auto e=value.toMap();if(e["id"].toString()==id){trashPending_=true;trashWatcher_.setFuture(QtConcurrent::run([e]{return deleteTrashedProject(e);}));emit changed();return;}}
}
void AppController::maintainTrashedProjects(){
    if(busy()||library_->trash().isEmpty())return;const auto entries=library_->trash();trashPending_=true;trashWatcher_.setFuture(QtConcurrent::run([entries]{return maintainTrash(entries);}));emit changed();
}

void AppController::closeLines(const std::string& newest){
    latestLineId_=newest;if(!active()||closedLinesWatcher_.isRunning())return;
    Page snapshot;for(const auto& s:page()->shapes)if(s.kind==ShapeKind::Line)snapshot.shapes.push_back(s);
    if(snapshot.shapes.size()<3)return;closeLinesRevision_=revision_;
    closedLinesWatcher_.setFuture(QtConcurrent::run([snapshot,newest]{return closeConnectedLines(snapshot,newest);}));
}

}
