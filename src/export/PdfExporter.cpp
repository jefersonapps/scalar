#include <QCoreApplication>
#include "PdfExporter.h"
#include "rendering/PageRenderer.h"
#include "geometry/Geometry.h"
#include "persistence/ProjectStore.h"
#include <QPdfWriter>
#include <QPdfDocument>
#include <QPainter>
#include <QPageSize>
#include <QFileInfo>
#include <QDir>
#include <QSaveFile>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <algorithm>
#include <cmath>
#ifdef SCALAR_HAVE_QT_SVG
#include <QSvgGenerator>
#endif
namespace scalar {
namespace {
QString qpdfExecutable(){
    const auto app=QCoreApplication::applicationDirPath();
    const auto bundled=QStandardPaths::findExecutable("qpdf",{app+"/qpdf",app+"/../libexec/scalar"});
    return bundled.isEmpty()?QStandardPaths::findExecutable("qpdf"):bundled;
}

bool hasAnnotations(const Page& page){
    const auto visible=[](const auto& object){return object.properties.visible;};
    return page.backgroundStyle.gridType!=GridType::None
        ||std::any_of(page.strokes.begin(),page.strokes.end(),visible)
        ||std::any_of(page.shapes.begin(),page.shapes.end(),visible)
        ||std::any_of(page.images.begin(),page.images.end(),visible)
        ||std::any_of(page.texts.begin(),page.texts.end(),visible);
}

QString renderPages(const Project& project,const std::vector<Bounds>& areas,
                    const std::vector<PageSize>& sizes,const std::vector<double>& factors,
                    QIODevice& output,const std::vector<std::size_t>& indices,bool overlay,int dpi){
    QPdfWriter writer(&output);
    writer.setResolution(dpi);
    writer.setTitle(QString::fromStdString(project.name));
    writer.setCreator("Scalar");
    const auto configure=[&](PageSize size){
        writer.setPageSize(QPageSize(QSizeF(size.widthMm,size.heightMm),QPageSize::Millimeter,{},QPageSize::ExactMatch));
        writer.setPageMargins(QMarginsF(0,0,0,0));
    };
    configure(sizes[indices.front()]);
    QPainter painter(&writer);
    if(!painter.isActive())return QCoreApplication::translate("Scalar", "Não foi possível iniciar a exportação PDF.");
    bool first=true;
    for(const auto index:indices){
        if(!first){
            configure(sizes[index]);
            if(!writer.newPage())return QCoreApplication::translate("Scalar", "Não foi possível criar uma página PDF.");
        }
        first=false;
        const auto& page=project.pages[index];
        painter.save();
        const double scale=writer.resolution()/25.4*factors[index];
        painter.scale(scale,scale);
        painter.translate(-areas[index].left,-areas[index].top);
        QString error;
        if(overlay){
            auto annotations=page;
            annotations.pdf.reset();
            error=paintPage(painter,annotations,scale,false);
        }else{
            error=paintPage(painter,page,scale,true,true);
        }
        painter.restore();
        if(!error.isEmpty())return error;
    }
    if(!painter.end())return QCoreApplication::translate("Scalar", "Não foi possível finalizar o PDF.");
    return {};
}

QString assemblePdf(const QString& qpdf,const QString& directory,const Project& project,
                    const std::vector<Bounds>& areas,const std::vector<PageSize>& sizes,
                    const std::vector<double>& factors,const std::vector<bool>& reuse){
    QStringList args{"--empty","--pages"};
    QHash<const void*,QString> sources;
    std::vector<std::size_t> generated,overlays;
    QStringList destinations;
    for(std::size_t i=0;i<project.pages.size();++i){
        const auto& page=project.pages[i];
        if(!reuse[i]){
            generated.push_back(i);
            args<<"./generated.pdf"<<QString::number(generated.size());
            continue;
        }
        const auto& pdf=*page.pdf;
        auto file=sources.value(pdf.data.get());
        if(file.isEmpty()){
            file="./source-"+QString::number(sources.size())+".pdf";
            QFile original(QDir(directory).filePath(file));
            if(!original.open(QIODevice::WriteOnly))return original.errorString();
            const auto bytes=QByteArray::fromRawData(reinterpret_cast<const char*>(pdf.data->data()),qsizetype(pdf.data->size()));
            if(original.write(bytes)!=bytes.size()||!original.flush())return original.errorString();
            sources.insert(pdf.data.get(),file);
        }
        args<<file<<QString::number(pdf.pageIndex+1);
        if(hasAnnotations(page)){overlays.push_back(i);destinations<<QString::number(i+1);}
    }
    args<<"--";
    const auto writePages=[&](const QString& name,const std::vector<std::size_t>& indices,bool overlay){
        if(indices.empty())return QString{};
        QFile output(QDir(directory).filePath(name));
        if(!output.open(QIODevice::WriteOnly))return output.errorString();
        const auto error=renderPages(project,areas,sizes,factors,output,indices,overlay,300);
        if(!error.isEmpty())return error;
        return output.flush()?QString{}:output.errorString();
    };
    if(const auto error=writePages("generated.pdf",generated,false);!error.isEmpty())return error;
    if(const auto error=writePages("annotations.pdf",overlays,true);!error.isEmpty())return error;
    if(!overlays.empty())args<<"--overlay"<<"./annotations.pdf"<<"--to="+destinations.join(',')<<"--";
    args<<"--object-streams=generate"<<"./output.pdf";
    // An argument file avoids the Windows command-line limit on large projects.
    QFile arguments(QDir(directory).filePath("arguments.txt"));
    if(!arguments.open(QIODevice::WriteOnly))return arguments.errorString();
    const auto contents=args.join('\n').toUtf8();
    if(arguments.write(contents)!=contents.size()||!arguments.flush())return arguments.errorString();
    arguments.close();
    QProcess process;
    process.setWorkingDirectory(directory);
    process.start(qpdf,{"@arguments.txt"});
    if(!process.waitForStarted()||!process.waitForFinished(300000)||process.exitStatus()!=QProcess::NormalExit||
       (process.exitCode()!=0&&process.exitCode()!=3)){
        if(process.state()!=QProcess::NotRunning){process.kill();process.waitForFinished();}
        const auto detail=QString::fromLocal8Bit(process.readAllStandardError()).trimmed();
        return QCoreApplication::translate("Scalar", "Falha ao montar o PDF: %1").arg(detail.isEmpty()?process.errorString():detail);
    }
    return {};
}
}
QString exportSelectedObjects(const std::vector<CanvasObject>& selected,const QString& path,bool svg){
    Page page;page.id=newId();page.background=0;page.size.infinite=true;
    for(const auto& object:selected)if(properties(object).visible)replaceObject(page,objectId(object),object);
    if(objects(page).empty())return QCoreApplication::translate("Scalar", "A seleção não possui objetos visíveis.");
    // Crop in physical units, with a tiny allowance for antialiasing.
    const auto area=pageRenderBounds(page,.5);
    page.size={std::max(1.,area.width()),std::max(1.,area.height())};
    const auto source=objects(page);for(const auto& object:source)replaceObject(page,objectId(object),transformed(object,{}, {-area.left,-area.top}));
    if(!svg){Project project;project.id=newId();project.name=QCoreApplication::translate("Scalar", "Seleção Scalar").toStdString();project.pages.push_back(std::move(page));return exportProjectPdf(project,path);}
#ifdef SCALAR_HAVE_QT_SVG
    QSaveFile output(path);output.setDirectWriteFallback(false);if(!output.open(QIODevice::WriteOnly))return output.errorString();
    QSvgGenerator generator;generator.setOutputDevice(&output);generator.setResolution(96);
    generator.setSize(QSize(std::max(1,int(std::ceil(page.size.widthMm*96/25.4))),std::max(1,int(std::ceil(page.size.heightMm*96/25.4)))));
    generator.setViewBox(QRectF(0,0,page.size.widthMm,page.size.heightMm));generator.setTitle(QCoreApplication::translate("Scalar", "Seleção Scalar"));
    QPainter painter(&generator);if(!painter.isActive())return QCoreApplication::translate("Scalar", "Não foi possível iniciar a exportação SVG.");
    const auto error=paintPage(painter,page,96/25.4);const bool ended=painter.end();if(!error.isEmpty())return error;
    if(!ended)return QCoreApplication::translate("Scalar", "Não foi possível finalizar o SVG.");
    if(!output.commit())return output.errorString();return {};
#else
    return QCoreApplication::translate("Scalar", "Esta instalação não possui suporte à exportação SVG.");
#endif
}
QString exportProjectPdf(const Project& source,const QString& path){
    const auto loaded=ProjectStore::materialize(source);if(!loaded)return loaded.error;const auto& project=loaded.project;
    if(project.pages.empty())return QCoreApplication::translate("Scalar", "O quadro não possui páginas.");
    std::vector<Bounds> areas;std::vector<PageSize> sizes;std::vector<double> factors;
    for(const auto& page:project.pages){
        if(!page.size.valid())return QCoreApplication::translate("Scalar", "Dimensões de página inválidas.");
        const auto area=pageRenderBounds(page);
        // Keep very large infinite drawings within PDF page-size limits while
        // preserving their proportions and including the entire drawing.
        const double factor=page.size.infinite?std::min({1.,5000./area.width(),5000./area.height()}):1.;
        areas.push_back(area);sizes.push_back({area.width()*factor,area.height()*factor});factors.push_back(factor);
    }
    std::vector<bool> reuse;
    for(const auto& page:project.pages){
        const auto original=page.pdf&&page.pdf->size.valid()?page.pdf->size:page.size;
        reuse.push_back(page.pdf&&page.pdf->data&&!page.pdf->data->empty()&&!page.size.infinite&&
                       std::abs(original.widthMm-page.size.widthMm)<.01&&
                       std::abs(original.heightMm-page.size.heightMm)<.01);
    }
    const bool needsQpdf=std::any_of(reuse.begin(),reuse.end(),[](bool page){return page;});
    const auto qpdf=needsQpdf?qpdfExecutable():QString{};
    if(needsQpdf&&qpdf.isEmpty())
        return QCoreApplication::translate("Scalar", "O QPDF é necessário para exportar preservando o texto pesquisável.");
    QTemporaryDir staging(QFileInfo(path).absolutePath()+"/.scalar-pdf-XXXXXX");
    if(!staging.isValid())return staging.errorString();
    QFile temporary(staging.filePath("output.pdf"));
    if(!qpdf.isEmpty()){
        const auto error=assemblePdf(qpdf,staging.path(),project,areas,sizes,factors,reuse);
        if(!error.isEmpty())return error;
    }else{
        if(!temporary.open(QIODevice::WriteOnly))return temporary.errorString();
        std::vector<std::size_t> indices;
        for(std::size_t i=0;i<project.pages.size();++i)indices.push_back(i);
        const auto error=renderPages(project,areas,sizes,factors,temporary,indices,false,300);
        if(!error.isEmpty())return error;
        if(!temporary.flush())return temporary.errorString();
        temporary.close();
    }
    {
        QPdfDocument verify(nullptr);if(verify.load(temporary.fileName())!=QPdfDocument::Error::None||verify.pageCount()!=int(project.pages.size()))return QCoreApplication::translate("Scalar", "Falha ao validar o PDF exportado.");
        for(int i=0;i<verify.pageCount();++i){const auto points=verify.pagePointSize(i);const auto size=sizes[i];
            if(std::abs(points.width()*25.4/72-size.widthMm)>0.5||std::abs(points.height()*25.4/72-size.heightMm)>0.5)return QCoreApplication::translate("Scalar", "O PDF não preservou as dimensões físicas da página.");
        }
    }
    if(!temporary.open(QIODevice::ReadOnly))return temporary.errorString();
    QSaveFile destination(path);destination.setDirectWriteFallback(false);
    if(!destination.open(QIODevice::WriteOnly))return destination.errorString();
    while(!temporary.atEnd()){const auto bytes=temporary.read(1024*1024);if(bytes.isEmpty()&&temporary.error()!=QFileDevice::NoError)return temporary.errorString();if(destination.write(bytes)!=bytes.size())return destination.errorString();}
    if(!destination.commit())return destination.errorString();return {};
}
}
