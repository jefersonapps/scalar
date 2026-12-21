#include <QCoreApplication>
#include "AppController.h"
#include "persistence/Thumbnail.h"
#include "documents/Backgrounds.h"
#include "export/PdfExporter.h"
#include <QtConcurrent>
#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>
namespace scalar {
void AppController::finishDuplicate(){
    if(!duplicatePending_||duplicateWatcher_.isRunning())return;
    const auto result=duplicateWatcher_.result();duplicatePending_=false;
    if(result.error.isEmpty()){
        library_->remember(result.id,result.name,result.path,result.updated);
        library_->moveToFolder(result.id,duplicateFolderId_);
        status_=QCoreApplication::translate("Scalar", "Quadro duplicado");emit recentChanged();
    }else status_=QCoreApplication::translate("Scalar", "Não foi possível duplicar: ")+result.error;
    emit changed();
}
void AppController::duplicateProject(const QString& id){
    if(active()||busy()||exportPending_)return;
    const auto entry=library_->project(id);if(entry.isEmpty())return;
    duplicateFolderId_.clear();
    for(const auto& value:library_->recent())if(value.toMap().value("id").toString()==id){duplicateFolderId_=value.toMap().value("folderId").toString();break;}
    const auto source=entry.value("originalPath").toString();
    const auto copyId=QString::fromStdString(newId());
    const auto path=dataDir_+"/projects/"+copyId+".board";
    duplicatePending_=true;status_=QCoreApplication::translate("Scalar", "Duplicando quadro");emit changed();
    duplicateWatcher_.setFuture(QtConcurrent::run([source,path,copyId,id]{
        auto loaded=ProjectStore::load(source);
        SaveResult result;result.path=path;result.id=copyId;result.error=loaded.error;
        if(!loaded)return result;
        if(QString::fromStdString(loaded.project.id)!=id){result.error=QCoreApplication::translate("Scalar", "O arquivo não corresponde ao quadro.");return result;}
        auto& copy=loaded.project;copy.id=copyId.toStdString();
        result.name=QCoreApplication::translate("Scalar", "(Cópia) ")+QString::fromStdString(copy.name);copy.name=result.name.toStdString();
        result.updated=QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
        copy.createdAt=copy.updatedAt=result.updated.toStdString();
        result.error=ProjectStore::save(path,copy);
        if(result.error.isEmpty())saveThumbnail(copy,path+".png");
        return result;
    }));
}
void AppController::exportLibraryProject(const QString& id,const QUrl& url,bool pdf){
    if(active()||busy()||exportPending_||!url.isLocalFile())return;
    const auto entry=library_->project(id);if(entry.isEmpty())return;
    const auto source=entry.value("originalPath").toString();auto path=url.toLocalFile();
    const QString suffix=pdf?".pdf":".scalar";if(!path.endsWith(suffix,Qt::CaseInsensitive))path+=suffix;
    if(QFileInfo(source).absoluteFilePath()==QFileInfo(path).absoluteFilePath()){
        status_=QCoreApplication::translate("Scalar", "Escolha um destino diferente do quadro original.");emit changed();return;
    }
    exportPending_=true;status_=QCoreApplication::translate("Scalar", "Exportando quadro");emit changed();
    exportWatcher_.setFuture(QtConcurrent::run([source,path,pdf,id]{
        const auto loaded=ProjectStore::load(source);if(!loaded)return loaded.error;
        if(QString::fromStdString(loaded.project.id)!=id)return QCoreApplication::translate("Scalar", "O arquivo não corresponde ao quadro.");
        return pdf?exportProjectPdf(loaded.project,path):ProjectStore::save(path,loaded.project);
    }));
}
QUrl AppController::suggestedPdfExportFile(const QUrl& folder) const{
    return suggestedSaveFile(folder,projectName(),"pdf");
}
QUrl AppController::suggestedSaveFile(const QUrl& folder,QString name,const QString& extension) const{
    name=name.trimmed();
    name.replace(QRegularExpression("[<>:\"/\\\\|?*\\x00-\\x1f]"),"_");
    while(name.endsWith('.')||name.endsWith(' '))name.chop(1);
    if(name.isEmpty())name=QCoreApplication::translate("Scalar", "Quadro");
    if(QRegularExpression("^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\\.|$)",QRegularExpression::CaseInsensitiveOption).match(name).hasMatch())name.prepend('_');
    const QString suffix="."+extension;
    if(!name.endsWith(suffix,Qt::CaseInsensitive))name+=suffix;
    const auto directory=folder.isLocalFile()&&!folder.toLocalFile().isEmpty()?folder.toLocalFile():QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return QUrl::fromLocalFile(QDir(directory).filePath(name));
}
void AppController::exportSelection(std::vector<CanvasObject> selected,const QUrl& url,bool svg){
    if(documentBusy()||exportPending_||selected.empty()||!url.isLocalFile())return;
    auto path=url.toLocalFile();const QString suffix=svg?".svg":".pdf";if(!path.endsWith(suffix,Qt::CaseInsensitive))path+=suffix;
    exportPending_=true;status_=QCoreApplication::translate("Scalar", "Exportando seleção");emit changed();
    exportWatcher_.setFuture(QtConcurrent::run([selected=std::move(selected),path,svg]{return exportSelectedObjects(selected,path,svg);}));
}
void AppController::exportPdf(const QUrl& url){
    if(!active()||loading_||imageImportPending_||textPending_||pdfPending_||exportPending_||!url.isLocalFile())return;
    auto path=url.toLocalFile();if(!path.endsWith(".pdf",Qt::CaseInsensitive))path+=".pdf";
    const auto snapshot=project_;exportPending_=true;status_=QCoreApplication::translate("Scalar", "Exportando todas as páginas");emit changed();
    exportWatcher_.setFuture(QtConcurrent::run([snapshot,path]{return exportProjectPdf(snapshot,path);}));
}
QVariantList AppController::gridPresets() const {
    QVariantList result;auto none=backgroundValues(0xffffffff,BackgroundStyle{});none["name"]="Sem grade";none["builtin"]=true;none.remove("color");result.append(none);
    for(const auto& value:backgroundPresets()){auto preset=value.toMap();const auto name=preset["name"].toString();if(name=="Branco"||name=="Preto"||name=="Verde")continue;preset.remove("color");result.append(preset);}return result;
}
QVariantList AppController::pages() const {
    QVariantList result;
    for(int i=0;i<pageCount();++i){const auto& p=project_.pages[i];const auto id=QString::fromStdString(p.id);
        result.append(QVariantMap{{"id",id},{"index",i},{"widthMm",p.size.widthMm},{"heightMm",p.size.heightMm},{"pdf",bool(p.pdf)},{"infinite",p.size.infinite},{"thumbnail",thumbnails_.value(id)}});
    }return result;
}
void AppController::selectPage(int index){
    if(index<0||index>=pageCount()||index==currentPage_||loading_||imageImportPending_||textPending_||pdfPending_)return;
    if(pageOpening_&&!pendingPageId_.empty()){pendingPageId_=project_.pages[index].id;return;}
    pageOpening_=false;
    const auto& target=project_.pages[index];
    const bool missingImages=std::any_of(target.images.begin(),target.images.end(),[&](const ImageObject& image){return !images_.contains(QString::fromStdString(image.id));});
    if(target.deferred||missingImages){beginPageOpen(index);return;}
    currentPage_=index;++revision_;textRasterRevision_=0;latestLineId_.clear();
    refreshPageImages();refreshTextTextures(textRasterRequestedScale_);refreshPdf(textRasterScale_);scheduleThumbnails();emit pageChanged();emit documentChanged();emit changed();
}
void AppController::addPage(){
    if(!page()||documentBusy())return;
    Page blank;blank.id=newId();blank.size=page()->size;blank.background=page()->background;blank.backgroundStyle=page()->backgroundStyle;
    project_.pages.push_back(std::move(blank));selectPage(pageCount()-1);mutate();emit pagesChanged();
}
void AppController::deletePage(int index){
    if(index<0||index>=pageCount()||documentBusy())return;
    const auto removedId=project_.pages[index].id;const bool selected=index==currentPage_;
    preparedPages_.remove(QString::fromStdString(removedId));
    if(index<prefetchIndex_)--prefetchIndex_;
    if(index==0)coverDirty_=true;
    const auto size=project_.pages[index].size;const auto background=project_.pages[index].background;const auto style=project_.pages[index].backgroundStyle;
    histories_.erase(removedId);pageViews_.remove(QString::fromStdString(removedId));thumbnails_.remove(QString::fromStdString(removedId));dirtyThumbnails_.remove(QString::fromStdString(removedId));renderingThumbnails_.remove(QString::fromStdString(removedId));
    for(const auto& object:objects(project_.pages[index])){const auto id=QString::fromStdString(objectId(object));images_.remove(id);preparedImages_.remove(id);textMeshes_.remove(id);textSizes_.remove(id);textMathColors_.remove(id);}
    project_.pages.erase(project_.pages.begin()+index);
    if(project_.pages.empty()){Page blank;blank.id=newId();blank.size=size;blank.background=background;blank.backgroundStyle=style;project_.pages.push_back(std::move(blank));currentPage_=0;}
    else if(index<currentPage_)--currentPage_;else currentPage_=std::min(currentPage_,pageCount()-1);
    latestLineId_.clear();textRasterRevision_=0;mutate();
    if(selected){refreshPageImages();refreshTextTextures(textRasterRequestedScale_);refreshPdf(textRasterScale_);emit pageChanged();}
    emit pagesChanged();emit changed();
}
bool AppController::setPageSize(const QString& preset,double width,double height,bool landscape){
    if(!page()||documentBusy())return false;
    PageSize size=preset=="A4"?PageSize::a4():preset=="Carta"?PageSize::letter():PageSize{width,height};
    if(preset=="Infinito"){size=current().size;size.infinite=true;}
    if(!size.valid())return false;
    if((landscape&&size.widthMm<size.heightMm)||(!landscape&&size.widthMm>size.heightMm))std::swap(size.widthMm,size.heightMm);
    if(size.widthMm==pageWidth()&&size.heightMm==pageHeight()&&size.infinite==pageInfinite())return true;
    if(current().pdf&&!current().pdf->size.valid())current().pdf->size=current().size;
    history().resizePage(current(),size);mutate();emit pagesChanged();return true;
}
void AppController::duplicatePage(){
    if(!page()||documentBusy())return;
    auto copy=*page();copy.id=newId();
    for(auto& stroke:copy.erasedInk){stroke.id=newId();stroke.properties.revision=0;}
    for(const auto& before:objects(copy)){
        auto after=before;const auto id=newId();if(std::holds_alternative<ImageObject>(after)||std::holds_alternative<TextObject>(after))aliasImage(objectId(before),id);
        std::visit([&](auto& object){object.id=id;object.properties.revision=0;},after);replaceObject(copy,objectId(before),after);
    }
    project_.pages.push_back(std::move(copy));selectPage(pageCount()-1);mutate();emit pagesChanged();
}
void AppController::inspectPdfFile(const QUrl& url){
    if(loading_||imageImportPending_||textPending_||pdfPending_||!url.isLocalFile())return;
    pdfInfo_={};pdfPending_=true;const auto path=url.toLocalFile();
    pdfWatcher_.setFuture(QtConcurrent::run([path]{return inspectPdf(path);}));status_=QCoreApplication::translate("Scalar", "Lendo PDF");emit changed();emit pdfImportRequested();
}
void AppController::cancelPdfImport(){if(pdfPending_)return;pdfInfo_={};emit changed();}
void AppController::setPageArrangement(int arrangement){
    if(!active()||arrangement<0||arrangement>2||project_.pageArrangement==arrangement)return;
    project_.pageArrangement=arrangement;
    dirty_=true;++revision_;project_.updatedAt=QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString();
    autosave_.start();emit pagesChanged();emit changed();
}
void AppController::importPdfPages(const QString& range,int arrangement){
    if(pdfPending_||loading_||pdfInfo_.sizes.empty())return;QString error;const auto selected=pdfPageRange(range,pdfPageCount(),error);
    if(!error.isEmpty()){pdfInfo_.error=error;emit changed();return;}
    std::vector<Page> imported;for(int index:selected){Page p;p.id=newId();p.size=pdfInfo_.sizes[index];p.pdf=PdfPageObject{pdfInfo_.assetId,pdfInfo_.data,index,pdfPageCount(),p.size};imported.push_back(std::move(p));}
    const bool fresh=!active();const int first=pageCount();
    if(fresh){Project p;p.id=newId();p.name=pdfInfo_.name.toStdString();if(p.name.empty())p.name=QCoreApplication::translate("Scalar", "PDF importado").toStdString();p.createdAt=p.updatedAt=QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString();p.pages=std::move(imported);const auto path=dataDir_+"/projects/"+QString::fromStdString(p.id)+".board";install(std::move(p),path);}
    else {for(auto& p:imported){dirtyThumbnails_.insert(QString::fromStdString(p.id));project_.pages.push_back(std::move(p));}selectPage(first);}
    if(arrangement>=0&&arrangement<=2)project_.pageArrangement=arrangement;
    mutate();refreshPdf(textRasterScale_);emit pagesChanged();pdfInfo_={};status_=QCoreApplication::translate("Scalar", "PDF importado · anote sobre as páginas");emit changed();emit pdfImported();
}
void AppController::refreshPageImages(){
    if(!page()||pageImagesPending_)return;
    Page missing;for(const auto& image:page()->images)if(images_.value(QString::fromStdString(image.id)).isNull())missing.images.push_back(image);
    if(missing.images.empty())return;
    pageImagesPending_=true;pageImagesProjectId_=project_.id;pageImagesPageId_=page()->id;
    pageImagesWatcher_.setFuture(QtConcurrent::run([missing=std::move(missing)]{return ProjectStore::decodePageImages(missing);}));emit changed();
}
QVariantMap AppController::readingPreviews() const {
    auto result=readingPreviews_;
    // Keep the paper visible when leaving an edited sheet until the worker
    // finishes compositing its latest ink.
    for(const auto& id:readingQueue_)
        if(!result.contains(id)&&readingPdfLayers_.contains(id))result.insert(id,readingPdfLayers_.value(id));
    return result;
}
void AppController::requestReadingPreviews(int first,int last,int exclude){
    QStringList requested;
    if(first>=0&&last>=first){
        for(int i=first;i<=last&&i<pageCount();++i)
            if(i!=exclude)requested.append(QString::fromStdString(project_.pages[i].id));
        if(first>0&&first<=pageCount()&&first-1!=exclude)requested.append(QString::fromStdString(project_.pages[first-1].id));
    }
    if(first>=0&&requested==readingQueue_){startReadingPreview();return;}
    readingQueue_=std::move(requested);
    readingTargets_.clear();
    const auto activeId=exclude>=0&&exclude<pageCount()?QString::fromStdString(project_.pages[exclude].id):QString{};
    bool removed=false;
    for(auto it=readingPreviews_.begin();it!=readingPreviews_.end();){
        if(it.key()==activeId||readingQueue_.contains(it.key()))++it;
        else {it=readingPreviews_.erase(it);removed=true;}
    }
    readingPdfLayers_.removeIf([&](auto it){return it.key()!=activeId&&!readingQueue_.contains(it.key());});
    if(removed||!readingPdfLayers_.isEmpty())emit readingPreviewsChanged();
    startReadingPreview();
}
void AppController::refineReadingPreviews(int first,int last,int pixels){
    readingTargets_.clear();
    if(first<0)return;
    const int edge=std::clamp(pixels,1200,3072);
    for(int i=first;i<=last&&i<pageCount();++i){
        const auto& page=project_.pages[i];
        if(page.pdf)readingTargets_.insert(QString::fromStdString(page.id),edge);
    }
    startReadingPreview();
}
void AppController::startReadingPreview(){
    if(readingPending_||leaving())return;
    // Fill missing sheets before spending time refining a visible preview.
    for(bool refine:{false,true})for(const auto& id:readingQueue_){
        int edge=0;
        if(!refine){
            if(readingPreviews_.contains(id))continue;
        }else{
            edge=readingTargets_.take(id);
            if(!edge)continue;
            const auto image=readingPreviews_.value(id).value<QImage>();
            if(std::max(image.width(),image.height())>=edge)continue;
        }
        const auto found=std::find_if(project_.pages.begin(),project_.pages.end(),[&](const Page& page){return QString::fromStdString(page.id)==id;});
        if(found==project_.pages.end())continue;
        readingInFlight_=id;
        readingPending_=true;
        readingWatcher_.setFuture(QtConcurrent::run(&readingPool_,[page=*found,edge]{
            return pageReadingPreview(page,edge);
        }));
        return;
    }
}
void AppController::requestPageThumbnails(int first,int count){
    if(!active()||first<0||count<=0||first>=pageCount())return;
    const int end=first+std::min(count,pageCount()-first);
    requestedThumbnails_.clear();
    for(int index=first;index<end;++index)requestedThumbnails_.insert(QString::fromStdString(project_.pages[index].id));
    requestedThumbnails_.insert(QString::fromStdString(page()->id));
    // Visible pages should start now, rather than waiting for the ink debounce.
    if(inkActive_)scheduleThumbnails();
    else {thumbnailsTimer_.stop();beginThumbnails();}
}
void AppController::scheduleThumbnails(){
    if(!active()||leaving())return;
    requestedThumbnails_.insert(QString::fromStdString(page()->id));
    if(thumbnailsPending_||thumbnailsTimer_.isActive())return;
    for(const auto& id:requestedThumbnails_)if(dirtyThumbnails_.contains(id)){thumbnailsTimer_.start(700);return;}
}
void AppController::beginThumbnails(){
    if(!active()||leaving()||dirtyThumbnails_.isEmpty())return;
    if(thumbnailsPending_)return;
    std::vector<Page> snapshot;renderingThumbnails_.clear();
    const auto include=[&](const Page& candidate){const auto id=QString::fromStdString(candidate.id);if(!dirtyThumbnails_.contains(id)||!requestedThumbnails_.contains(id))return false;snapshot.push_back(candidate);renderingThumbnails_.insert(id);return true;};
    if(!include(*page()))for(const auto& candidate:project_.pages)if(include(candidate))break;
    if(snapshot.empty())return;
    thumbnailsPending_=true;
    thumbnailsWatcher_.setFuture(QtConcurrent::run([snapshot=std::move(snapshot)]{QHash<QString,QString> result;
        for(const auto& page:snapshot){auto image=pageThumbnail(page,{192,160});QByteArray png;QBuffer buffer(&png);buffer.open(QIODevice::WriteOnly);image.save(&buffer,"PNG");result.insert(QString::fromStdString(page.id),"data:image/png;base64,"+QString::fromLatin1(png.toBase64()));}return result;
    }));
}
}
