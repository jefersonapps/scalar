#include <QtTest>
#include <QTemporaryDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QBuffer>
#include "persistence/ProjectStore.h"
#include "persistence/Library.h"
#include "documents/Backgrounds.h"
#include "geometry/Geometry.h"
using namespace scalar;
class PersistenceTests : public QObject {
    Q_OBJECT
private slots:
    void cutImagesPrepareTransparencyWithoutChangingOriginal(){
        Project project{newId(),"Cut image","now","now",{{newId(),PageSize::a4(),0xffffffff,{}}}};
        QImage bitmap(1000,1000,QImage::Format_ARGB32_Premultiplied);bitmap.fill(Qt::red);QByteArray png;QBuffer buffer(&png);QVERIFY(buffer.open(QIODevice::WriteOnly));QVERIFY(bitmap.save(&buffer,"PNG"));
        ImageObject image;image.id=newId();image.corners={{10,10},{110,10},{110,110},{10,110}};image.pixelWidth=1000;image.pixelHeight=1000;image.png=std::make_shared<const std::vector<std::uint8_t>>(png.begin(),png.end());
        for(int index=0;index<400;++index){const double x=20+(index%20)*2,y=20+(index/20)*2;image.erasedRegions.push_back({{x,y},{x+.5,y},1});}project.pages.front().images.push_back(image);
        QTemporaryDir dir;const auto path=dir.filePath("cut.scalar");QVERIFY(ProjectStore::save(path,project).isEmpty());
        const auto loaded=ProjectStore::load(path,ImageLoading::FirstPage);QVERIFY2(loaded,qPrintable(loaded.error));const auto& saved=loaded.project.pages.front().images.front();const auto id=QString::fromStdString(saved.id);
        QVERIFY(saved.eraseMask);QVERIFY(saved.erasedRegions.empty());QVERIFY(*saved.png==*image.png);QCOMPARE(loaded.images[id].convertToFormat(QImage::Format_ARGB32),bitmap.convertToFormat(QImage::Format_ARGB32));QVERIFY(loaded.preparedImages.contains(id));const auto& prepared=loaded.preparedImages[id];QVERIFY(prepared.matches(saved));
        QCOMPARE(prepared.bitmap.pixelColor(prepared.bitmap.width()/10,prepared.bitmap.height()/10).alpha(),0);QCOMPARE(prepared.bitmap.pixelColor(prepared.bitmap.width()*8/10,prepared.bitmap.height()*8/10),QColor(Qt::red));
        auto moved=std::get<ImageObject>(transformed(CanvasObject(saved),{60,60},{5,8},1.2,.8,.3));QVERIFY(prepared.matches(moved));
        moved.erasedRegions.push_back({{90,90},{95,95},2});QVERIFY(!prepared.matches(moved));moved=saved;moved.eraseMask->corners.front().x+=1;QVERIFY(!prepared.matches(moved));
    }
    void boardsAbove128MiBSaveRecoveryAndReopen(){
        QTemporaryDir dir;Project project{newId(),"Large board","now","now",{}};
        // Binary assets alone exceed the old quota, without base64 overhead.
        auto pdf=std::make_shared<std::vector<std::uint8_t>>(65*1024*1024,std::uint8_t(' '));
        const QByteArray header("%PDF-1.7\n");std::copy(header.begin(),header.end(),pdf->begin());
        for(int index=0;index<2;++index){Page page;page.id=newId();page.size=PageSize::a4();page.pdf=PdfPageObject{newId(),pdf,0,1,page.size};project.pages.push_back(std::move(page));}
        const auto recovery=dir.filePath("session.board"),path=dir.filePath("large.scalar");
        const auto error=ProjectStore::saveCopies({recovery,path},project);QVERIFY2(error.isEmpty(),qPrintable(error));
        QVERIFY(QFileInfo(path).size()>128LL*1024*1024);QCOMPARE(QFileInfo(recovery).size(),QFileInfo(path).size());
        for(const auto& savedPath:{recovery,path}){
            const auto loaded=ProjectStore::load(savedPath,ImageLoading::FirstPage);QVERIFY2(loaded,qPrintable(loaded.error));
            QCOMPARE(loaded.project.pages.size(),std::size_t(2));QCOMPARE(loaded.project.name,project.name);
            for(const auto& page:loaded.project.pages){const auto resolved=ProjectStore::resolvePage(page);QVERIFY(resolved);QVERIFY(resolved.project.pages.front().pdf);QVERIFY(*resolved.project.pages.front().pdf->data==*pdf);}
        }
    }
    void indexedPagesAreLazyAndSavingKeepsUnopenedContent(){
        QTemporaryDir dir;Project project{newId(),"Progressive","now","now",{}};
        for(int index=0;index<12;++index){Page page;page.id=newId();page.size=PageSize::a4();StrokeObject stroke;stroke.id=newId();stroke.samples={{{double(index),20},.5},{{30,40},1}};page.strokes.push_back(stroke);project.pages.push_back(std::move(page));}
        const auto path=dir.filePath("progressive.scalar");QVERIFY(ProjectStore::save(path,project).isEmpty());
        QElapsedTimer timer;timer.start();auto opened=ProjectStore::load(path,ImageLoading::FirstPage);const auto firstMs=timer.elapsed();QVERIFY2(opened,qPrintable(opened.error));
        QVERIFY(!opened.project.pages.front().deferred);QVERIFY(opened.project.pages.back().deferred);QVERIFY(opened.project.pages.back().strokes.empty());
        {std::lock_guard lock(opened.project.pages.back().deferred->mutex);QVERIFY(!opened.project.pages.back().deferred->cached);}
        opened.project.pages.front().strokes.front().samples.front().position.x=99;
        // Save over the source while most pages are still lazy. Every pending
        // page must be resolved before the source is atomically replaced.
        {const auto error=ProjectStore::save(path,opened.project);QVERIFY2(error.isEmpty(),qPrintable(error));}
        const auto last=ProjectStore::resolvePage(opened.project.pages.back());QVERIFY(last);QCOMPARE(last.project.pages.front().strokes.front().samples.front().position.x,11.);
        const auto complete=ProjectStore::load(path);QVERIFY(complete);QCOMPARE(complete.project.pages.front().strokes.front().samples.front().position.x,99.);QCOMPARE(complete.project.pages.back().strokes.front().samples.front().position.x,11.);
        qInfo()<<"Indexed 12-page board: first page"<<firstMs<<"ms";
        // Damaging the last page must not prevent displaying the first page;
        // visiting, fully loading, or saving the damaged page must fail.
        QFile file(path);QVERIFY(file.open(QIODevice::ReadWrite));auto bytes=file.readAll();const auto position=bytes.indexOf(QByteArray::fromStdString(project.pages.back().strokes.front().id));QVERIFY(position>0);bytes[position]='!';QVERIFY(file.seek(0));QCOMPARE(file.write(bytes),bytes.size());file.close();
        const auto partial=ProjectStore::load(path,ImageLoading::FirstPage);QVERIFY(partial);QVERIFY(!ProjectStore::resolvePage(partial.project.pages.back()));QVERIFY(!ProjectStore::load(path));
        const auto original=bytes;QVERIFY(!ProjectStore::save(path,partial.project).isEmpty());QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),original);
    }
    void noProjectQuotaForPageOrSampleCount(){
        QTemporaryDir dir;Project project{newId(),"Beyond old counts","now","now",{}};
        for(int index=0;index<1001;++index){Page page;page.id=newId();page.size=PageSize::a4();StrokeObject stroke;stroke.id=newId();stroke.samples.resize(2000);for(int sample=0;sample<2000;++sample)stroke.samples[sample].position={double(sample%200),double(sample/200)};page.strokes.push_back(std::move(stroke));project.pages.push_back(std::move(page));}
        const auto path=dir.filePath("many.scalar");const auto error=ProjectStore::save(path,project);QVERIFY2(error.isEmpty(),qPrintable(error));
        const auto opened=ProjectStore::load(path);QVERIFY2(opened,qPrintable(opened.error));QCOMPARE(opened.project.pages.size(),std::size_t(1001));
        std::size_t samples=0;for(const auto& page:opened.project.pages)samples+=page.strokes.front().samples.size();QCOMPARE(samples,std::size_t(2002000));
    }
    void imagesOnOtherPagesAreDecodedOnDemand(){
        QTemporaryDir dir;Project project{newId(),"Image pages","now","now",{}};
        QImage bitmap(1024,768,QImage::Format_ARGB32);bitmap.fill(Qt::blue);QByteArray png;QBuffer buffer(&png);QVERIFY(buffer.open(QIODevice::WriteOnly));QVERIFY(bitmap.save(&buffer,"PNG"));
        const auto bytes=std::make_shared<const std::vector<std::uint8_t>>(png.begin(),png.end());
        for(int index=0;index<24;++index){Page page;page.id=newId();page.size=PageSize::a4();ImageObject image;image.id=newId();image.corners={{10,10},{110,10},{110,85},{10,85}};image.pixelWidth=1024;image.pixelHeight=768;image.png=bytes;page.images.push_back(image);project.pages.push_back(std::move(page));}
        const auto path=dir.filePath("images.board");QVERIFY(ProjectStore::save(path,project).isEmpty());
        QElapsedTimer timer;timer.start();const auto eager=ProjectStore::load(path);const auto eagerMs=timer.elapsed();timer.restart();const auto first=ProjectStore::load(path,ImageLoading::FirstPage);const auto firstMs=timer.elapsed();
        QVERIFY(eager);QVERIFY(first);QCOMPARE(eager.images.size(),24);QCOMPARE(first.images.size(),1);QCOMPARE(ProjectStore::serialize(eager.project),ProjectStore::serialize(first.project));
        const auto selected=ProjectStore::decodePageImages(first.project.pages.back());QVERIFY(selected.error.isEmpty());QCOMPARE(selected.images.size(),1);QCOMPARE(selected.images.value(QString::fromStdString(project.pages.back().images[0].id)).size(),bitmap.size());
        qInfo()<<"24 image pages: eager open"<<eagerMs<<"ms; first-page open"<<firstMs<<"ms";
        // Damage compressed data while leaving a readable PNG header. A deferred
        // decode must report the error, and full validation must still reject it.
        auto corrupt=png;const auto idat=corrupt.indexOf("IDAT");QVERIFY(idat>=0);corrupt[idat+4]=char(uchar(corrupt[idat+4])^0xff);
        project.pages.back().images[0].png=std::make_shared<const std::vector<std::uint8_t>>(corrupt.begin(),corrupt.end());{const auto error=ProjectStore::save(path,project);QVERIFY2(error.isEmpty(),qPrintable(error));}
        const auto deferred=ProjectStore::load(path,ImageLoading::FirstPage);QVERIFY(deferred);QVERIFY(!ProjectStore::decodePageImages(deferred.project.pages.back()).error.isEmpty());QVERIFY(!ProjectStore::load(path));
        project.pages.back().images[0].png=bytes;
        // A later page's header is validated when that page is requested,
        // without holding up the first page; full loading still rejects it.
        project.pages.back().images[0].pixelWidth=500;QVERIFY(ProjectStore::save(path,project).isEmpty());
        const auto headerDeferred=ProjectStore::load(path,ImageLoading::FirstPage);QVERIFY(headerDeferred);QVERIFY(!ProjectStore::decodePageImages(headerDeferred.project.pages.back()).error.isEmpty());QVERIFY(!ProjectStore::load(path));
    }
    void savingCopiesPreservesAtomicWritesAndValidation(){
        QTemporaryDir dir;Project project{newId(),"Copies","now","now",{{newId(),PageSize::a4(),0xffffffff,{}}}};
        const auto recovery=dir.filePath("session.board"),path=dir.filePath("project.board");QVERIFY(ProjectStore::saveCopies({recovery,path},project).isEmpty());
        QFile source(recovery),target(path);QVERIFY(source.open(QIODevice::ReadOnly));QVERIFY(target.open(QIODevice::ReadOnly));const auto original=target.readAll();QCOMPARE(source.readAll(),original);source.close();target.close();
        auto invalid=project;invalid.pages[0].size.widthMm=-1;QVERIFY(!ProjectStore::saveCopies({recovery,path},invalid).isEmpty());QVERIFY(target.open(QIODevice::ReadOnly));QCOMPARE(target.readAll(),original);target.close();
        project.name="Changed";const auto blocked=dir.filePath("directory.board");QVERIFY(QDir().mkdir(blocked));QVERIFY(!ProjectStore::saveCopies({recovery,blocked},project).isEmpty());QCOMPARE(ProjectStore::load(recovery).project.name,project.name);
        QVERIFY(ProjectStore::saveCopies({path},project).isEmpty());QCOMPARE(ProjectStore::load(path).project.name,project.name);
    }
    void manyPagesSaveAndOpenTiming(){
        QTemporaryDir dir;Project project{newId(),"Many pages","now","now",{}};
        auto pdf=std::make_shared<std::vector<std::uint8_t>>(3*1024*1024,std::uint8_t(' '));
        const QByteArray header("%PDF-1.7\n");std::copy(header.begin(),header.end(),pdf->begin());const auto assetId=newId();
        for(int index=0;index<96;++index){
            Page page;page.id=newId();page.size=PageSize::a4();page.pdf=PdfPageObject{assetId,pdf,index,96,page.size};
            for(int strokeIndex=0;strokeIndex<24;++strokeIndex){StrokeObject stroke;stroke.id=newId();for(int sample=0;sample<32;++sample)stroke.samples.push_back({{double(sample),double(strokeIndex+index)},.7});page.strokes.push_back(std::move(stroke));}
            project.pages.push_back(std::move(page));
        }
        project.pages.back().strokes[0].samples[0].position.x+=1;
        QElapsedTimer timer;timer.start();const auto recovery=dir.filePath("recovery.board"),path=dir.filePath("many.board");
        QVERIFY(ProjectStore::saveCopies({recovery,path},project).isEmpty());
        const auto saveMs=timer.elapsed();timer.restart();const auto first=ProjectStore::load(path,ImageLoading::FirstPage);const auto firstMs=timer.elapsed();QVERIFY(first);QVERIFY(first.project.pages.back().deferred);
        {std::lock_guard lock(first.project.pages.back().deferred->mutex);QVERIFY(!first.project.pages.back().deferred->cached);}
        timer.restart();const auto loaded=ProjectStore::load(path);const auto loadMs=timer.elapsed();
        QVERIFY2(loaded,qPrintable(loaded.error));QCOMPARE(loaded.project.pages.size(),std::size_t(96));QCOMPARE(loaded.project.pages.back().strokes[0].samples[0].position.x,1.);
        QVERIFY(loaded.project.pages.front().pdf->data==loaded.project.pages.back().pdf->data);
        qInfo()<<"96 pages / shared 3 MiB PDF / 73728 samples: save recovery + project"<<saveMs<<"ms; first page"<<firstMs<<"ms; full open"<<loadMs<<"ms; archive"<<QFileInfo(path).size()<<"bytes";
    }
    void storedErasureContainsOnlyPermanentResult(){
        QTemporaryDir dir;Project project{newId(),"Erase session","now","now",{{newId(),PageSize::a4(),0xffffffff,{}}}};
        StrokeObject marker;marker.id=newId();marker.marker=true;marker.style.minWidthMm=marker.style.maxWidthMm=5;marker.samples={{{20,30},1},{{100,30},1}};marker.erasedRegions={{{50,30},{50,30},3},{{50,30},{50,30},1,true}};project.pages[0].strokes.push_back(marker);auto deleted=marker;deleted.id=newId();project.pages[0].erasedInk.push_back(deleted);
        const auto path=dir.filePath("permanent.board");QVERIFY(ProjectStore::save(path,project).isEmpty());const auto loaded=ProjectStore::load(path);QVERIFY2(loaded,qPrintable(loaded.error));QVERIFY(loaded.project.pages[0].erasedInk.empty());const auto& saved=loaded.project.pages[0].strokes.front();QVERIFY(saved.erasedRegions.empty());QVERIFY(saved.eraseMask);QVERIFY(saved.eraseMask->alpha);QVERIFY(!loaded.compacted);
        const auto maskJson=QJsonDocument::fromJson(ProjectStore::serialize(loaded.project)).object();QCOMPARE(maskJson["version"].toInt(),5);QVERIFY(ProjectStore::deserialize(ProjectStore::serialize(loaded.project)));
        // Legacy files migrate once; an already consolidated save is stable.
        QFile legacy(dir.filePath("legacy.board"));QVERIFY(legacy.open(QIODevice::WriteOnly));legacy.write(ProjectStore::archive(ProjectStore::serialize(project)));legacy.close();const auto migrated=ProjectStore::load(legacy.fileName());QVERIFY(migrated);QVERIFY(migrated.compacted);QVERIFY(migrated.project.pages[0].strokes.front().erasedRegions.empty());QVERIFY(migrated.project.pages[0].erasedInk.empty());
        QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto before=file.readAll();file.close();QVERIFY(ProjectStore::save(path,loaded.project).isEmpty());QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),before);
    }
    void folderNewColorsSaveWithoutRenaming(){
        QTemporaryDir dir;const auto database=dir.filePath("folder-colors.sqlite");
        const QStringList colors{"#397ce0","#e07936","#d65757","#718096"};
        QString id;
        { Library library(database);id=library.saveFolder({},"Matemática","#268fb5");QVERIFY(!id.isEmpty()); }
        for(const auto& color:colors){
            { Library library(database);QCOMPARE(library.saveFolder(id,"Matemática",color),id); }
            { Library library(database);QCOMPARE(library.folders().size(),1);const auto folder=library.folders().first().toMap();QCOMPARE(folder["name"].toString(),QString("Matemática"));QCOMPARE(folder["color"].toString(),color); }
        }
    }
    void folderOrganizationPersists(){
        QTemporaryDir dir;const auto database=dir.filePath("folders.sqlite");QString folder;
        { Library library(database);QVERIFY(library.error().isEmpty());library.remember("board","Aula",dir.filePath("a.board"),"2026-10-03");folder=library.saveFolder({},"Geometria","#268fb5");QVERIFY(!folder.isEmpty());QVERIFY(library.saveFolder({},"geometria","#3ca889").isEmpty());QVERIFY(library.saveFolder({}," ","#268fb5").isEmpty());QVERIFY(library.saveFolder({},"Inválida","#ffffff").isEmpty());QVERIFY(!library.moveToFolder("missing",folder));QVERIFY(!library.moveToFolder("board","missing"));QVERIFY(library.moveToFolder("board",folder));QCOMPARE(library.folders()[0].toMap()["count"].toInt(),1);library.remember("board","Aula salva",dir.filePath("a.board"),"2026-10-04");QCOMPARE(library.recent()[0].toMap()["folderId"].toString(),folder);QCOMPARE(library.saveFolder(folder,"Matemática","#9765c5"),folder); }
        { Library library(database);QCOMPARE(library.folders()[0].toMap()["name"].toString(),QString("Matemática"));QCOMPARE(library.folders()[0].toMap()["color"].toString(),QString("#9765c5"));QCOMPARE(library.recent()[0].toMap()["folderId"].toString(),folder);QVERIFY(library.moveToFolder("board",{}));QVERIFY(library.recent()[0].toMap()["folderId"].toString().isEmpty());QCOMPARE(library.folders()[0].toMap()["count"].toInt(),0);const auto child=library.saveFolder({},"Álgebra","#3ca889",folder);QVERIFY(!child.isEmpty());library.remember("nested","Subpasta",dir.filePath("nested.board"),"2026-10-05");QVERIFY(library.moveToFolder("nested",child));QVariantMap childEntry;for(const auto& entry:library.folders())if(entry.toMap()["id"]==child)childEntry=entry.toMap();QCOMPARE(childEntry["parentId"].toString(),folder);QCOMPARE(childEntry["count"].toInt(),1);QVERIFY(library.deleteFolder(folder));childEntry={};for(const auto& entry:library.folders())if(entry.toMap()["id"]==child)childEntry=entry.toMap();QVERIFY(childEntry.isEmpty());QVERIFY(library.folders().isEmpty());QCOMPARE(library.trash().size(),1);QVERIFY(library.trash()[0].toMap()["isFolder"].toBool());QVERIFY(library.forgetTrash(folder,false));QCOMPARE(library.folders().size(),2);QVERIFY(!library.deleteFolder("missing"));for(int i=0;i<30;++i)library.remember(QString::number(i),"Quadro",dir.filePath(QString::number(i)),"2026-10-03");QCOMPARE(library.recent().size(),32); }
    }
    void saveLoad(){
        QTemporaryDir dir;QVERIFY(dir.isValid());
        Project p{newId(),"Geometria · aula 1","2026-10-03","2026-10-03",{{newId(),PageSize::a4(),0xffffffff,{{newId(),{},{{{5,6},0.2,12,-8,40,1234,1,DeviceType::Stylus},{{8,9},0.8}}}}},{newId(),PageSize::letter(true),0x214f43ff,{}}}};
        const auto path=dir.filePath("test.board");QVERIFY(ProjectStore::save(path,p).isEmpty());
        const auto loaded=ProjectStore::load(path);QVERIFY2(bool(loaded),qPrintable(loaded.error));
        QCOMPARE(ProjectStore::serialize(loaded.project),ProjectStore::serialize(p));
        QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));const auto original=file.readAll();file.close();
        p.pages[0].size.widthMm=0;QVERIFY(!ProjectStore::save(path,p).isEmpty());
        QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),original);
    }
    void shapesImagesAndLegacy(){
        QTemporaryDir dir;Project p{newId(),"Formas","now","now",{{newId(),PageSize::a4(),0xffffffff,{}}}};
        StrokeObject cut{newId(),{},{{{12,10},1},{{40,10},1}}};
        cut.style.pattern=LinePattern::Dashed;
        cut.patternOffsetMm=12.375;
        p.pages.front().strokes.push_back(cut);
        ShapeObject circle;circle.id=newId();circle.kind=ShapeKind::Circle;circle.center={40,60};circle.radiusX=circle.radiusY=12;circle.fillOpacity=0.15;circle.style.pattern=LinePattern::Dotted;circle.style.dotSpacingMm=3.5;circle.fillRgba=0xcc5364ff;p.pages[0].shapes.push_back(circle);
        ShapeObject polygon;polygon.id=newId();polygon.kind=ShapeKind::Polygon;polygon.vertices={{0,0},{40,0},{40,10},{10,10},{10,40},{0,40}};polygon.fillRgba=0x167b69ff;p.pages[0].shapes.push_back(polygon);
        QImage bitmap(32,24,QImage::Format_ARGB32);bitmap.fill(Qt::red);QByteArray png;QBuffer buffer(&png);QVERIFY(buffer.open(QIODevice::WriteOnly));QVERIFY(bitmap.save(&buffer,"PNG"));
        ImageObject image;image.id=newId();image.corners={{10,10},{30,10},{30,25},{10,25}};image.pixelWidth=32;image.pixelHeight=24;image.png=std::make_shared<const std::vector<std::uint8_t>>(png.begin(),png.end());p.pages[0].images.push_back(image);
        const auto path=dir.filePath("v2.board");QVERIFY(ProjectStore::save(path,p).isEmpty());const auto loaded=ProjectStore::load(path);QVERIFY2(bool(loaded),qPrintable(loaded.error));
        QCOMPARE(ProjectStore::serialize(p),ProjectStore::serialize(loaded.project));QCOMPARE(loaded.images.value(QString::fromStdString(image.id)).size(),QSize(32,24));
        QCOMPARE(loaded.project.pages.front().strokes.front().patternOffsetMm,cut.patternOffsetMm);
        Project legacy{newId(),"Legacy","now","now",{{newId(),PageSize::a4(),0xffffffff,{{newId(),{},{{{1,2},0.5},{{3,4},1}}}}}}};
        auto root=QJsonDocument::fromJson(ProjectStore::serialize(legacy)).object();root["version"]=1;
        auto pages=root["pages"].toArray();auto page=pages[0].toObject();auto objects=page["objects"].toArray();auto stroke=objects[0].toObject();auto oldStyle=stroke["style"].toObject();for(const char* key:{"pattern","dashLengthMm","gapLengthMm","dotSpacingMm"})oldStyle.remove(key);stroke["style"]=oldStyle;stroke.remove("zIndex");stroke.remove("locked");stroke.remove("visible");objects[0]=stroke;page["objects"]=objects;pages[0]=page;root["pages"]=pages;
        const auto old=ProjectStore::deserialize(QJsonDocument(root).toJson());QVERIFY(bool(old));QCOMPARE(old.project.pages[0].strokes.size(),std::size_t(1));QCOMPARE(old.project.pages[0].strokes[0].style.pattern,LinePattern::Solid);
    }
    void backgroundsTextAndMath(){
        QTemporaryDir dir;Project p{newId(),"Texto e fundo","now","now",{{newId(),PageSize::letter(),0xffffffff,{}}}};
        auto& page=p.pages[0];page.backgroundStyle={GridType::Isometric,0xcc5364ff,0.4,0.2,7,9};
        TextObject t;t.id=newId();t.source="Área $x^2$";t.fontFamily="DejaVu Sans";t.fontSizePt=24;t.bold=true;t.italic=true;t.alignment=2;t.corners={{10,10},{80,10},{80,30},{10,30}};
        t.boxWidthMm=70;t.boxHeightMm=20;t.lineSpacing=1.5;
        t.formats={{0,4,false,true,0xcc5364ff}};
        t.math={{"x^2","<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 1000 1000\"><path d=\"M0 0L1000 1000\"/></svg>",false,6,5,1,1}};page.texts.push_back(t);
        const auto path=dir.filePath("v3.board");QVERIFY2(ProjectStore::save(path,p).isEmpty(),"v3 save");const auto loaded=ProjectStore::load(path);QVERIFY2(bool(loaded),qPrintable(loaded.error));
        QCOMPARE(ProjectStore::serialize(loaded.project),ProjectStore::serialize(p));QCOMPARE(loaded.project.pages[0].texts[0].math[0].latex,std::string("x^2"));
        QCOMPARE(loaded.project.pages[0].texts[0].lineSpacing,1.5);
        auto invalidSpacing=p;invalidSpacing.pages[0].texts[0].lineSpacing=0;QVERIFY(!ProjectStore::deserialize(ProjectStore::serialize(invalidSpacing)));
        auto broken=p;broken.pages[0].texts[0].math[0].start=0;QVERIFY(!ProjectStore::deserialize(ProjectStore::serialize(broken)));
        broken=p;broken.pages[0].texts[0].formats[0].length=100;QVERIFY(!ProjectStore::deserialize(ProjectStore::serialize(broken)));
        broken=p;broken.pages[0].backgroundStyle.spacingY=0;QVERIFY(!ProjectStore::deserialize(ProjectStore::serialize(broken)));
        broken=p;broken.pages[0].texts[0].math[0].svg="<svg><image href=\"file:///tmp/private.png\"/></svg>";QVERIFY(!ProjectStore::deserialize(ProjectStore::serialize(broken)));
        {Library library(dir.filePath("presets.sqlite"));QVERIFY(library.saveBackgroundPreset("Minha grade",backgroundValues(page.background,page.backgroundStyle)));}
        {Library library(dir.filePath("presets.sqlite"));QCOMPARE(library.backgroundPresets().size(),1);std::uint32_t color;BackgroundStyle style;QVERIFY(parseBackground(library.backgroundPresets()[0].toMap(),color,style));QVERIFY(style==page.backgroundStyle);}
    }
    void corruptArchive(){
        auto data=ProjectStore::archive("{}");QString error;data[42]='!';
        QVERIFY(ProjectStore::unpack(data,error).isEmpty());QVERIFY(!error.isEmpty());
    }
    void circularArcRoundTrip(){
        Project p{newId(),"Arco","now","now",{{newId(),PageSize::a4(),0xffffffff,{}}}};
        ShapeObject arc;arc.id=newId();arc.kind=ShapeKind::CircularArc;arc.fillOpacity=0;
        arc.vertices={{20,10},{17.071,17.071},{10,20}};arc.center={10,10};arc.radiusX=arc.radiusY=10;
        p.pages[0].shapes.push_back(arc);
        ShapeObject right;right.id=newId();right.kind=ShapeKind::RightAngle;right.vertices={{20,20},{24,20},{24,24},{20,24}};right.fillOpacity=.10;p.pages[0].shapes.push_back(right);
        p.pages[0].shapes.back().erasedRegions={{{21,21},{23,23},.5}};
        const auto loaded=ProjectStore::deserialize(ProjectStore::serialize(p));QVERIFY2(bool(loaded),qPrintable(loaded.error));
        QCOMPARE(loaded.project.pages[0].shapes[0].kind,ShapeKind::CircularArc);
        QCOMPARE(loaded.project.pages[0].shapes[1].kind,ShapeKind::RightAngle);
        QCOMPARE(ProjectStore::serialize(loaded.project),ProjectStore::serialize(p));
    }
    void rejectSchema(){
        QVERIFY(!ProjectStore::deserialize("{}"));
        Project p{newId(),"Test","now","now",{{newId(),PageSize::a4(),0xffffffff,{}}}};
        auto root=QJsonDocument::fromJson(ProjectStore::serialize(p)).object();root["version"]=99;
        QVERIFY(!ProjectStore::deserialize(QJsonDocument(root).toJson()));
    }
    void rejectInvalidPatterns(){
        Project p{newId(),"Styles","now","now",{{newId(),PageSize::a4(),0xffffffff,{{newId(),{},{{{1,2},1},{{3,4},1}}}}}}};
        const auto baseline=QJsonDocument::fromJson(ProjectStore::serialize(p)).object();
        for(const auto& value:std::vector<QJsonValue>{-1,3,1.5,"dashed"}){
            auto root=baseline;auto pages=root["pages"].toArray();auto page=pages[0].toObject();auto objects=page["objects"].toArray();
            auto object=objects[0].toObject();auto style=object["style"].toObject();style["pattern"]=value;object["style"]=style;
            objects[0]=object;page["objects"]=objects;pages[0]=page;root["pages"]=pages;
            QVERIFY(!ProjectStore::deserialize(QJsonDocument(root).toJson()));
        }
    }
    void sqlite(){
        QTemporaryDir dir;const auto path=dir.filePath("library.sqlite");
        {Library lib(path);QVERIFY2(lib.error().isEmpty(),qPrintable(lib.error()));lib.setSetting("theme","Dark");lib.remember("one","Aula",dir.filePath("a.board"),"2026-10-03");lib.remember("one","Aula 2",dir.filePath("a.board"),"2026-10-04");QCOMPARE(lib.recent().size(),1);}
        {Library lib(path);QCOMPARE(lib.setting("theme").toString(),QString("Dark"));QCOMPARE(lib.recent().front().toMap()["name"].toString(),QString("Aula 2"));}
    }
};
QTEST_GUILESS_MAIN(PersistenceTests)
#include "persistence_tests.moc"
