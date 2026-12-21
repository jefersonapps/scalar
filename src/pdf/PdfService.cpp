#include <QCoreApplication>
#include "PdfService.h"
#include <QFile>
#include <QFileInfo>
#include <QBuffer>
#include <QRegularExpression>
#include <QSet>
#include <QPainter>
#ifdef SCALAR_HAVE_QT_PDF
#include <QPdfDocument>
#include <QPdfSelection>
#endif
namespace scalar {
#ifdef SCALAR_HAVE_QT_PDF
namespace {
struct PdfRenderDocument {
    std::shared_ptr<const std::vector<std::uint8_t>> data;
    QBuffer buffer;
    QPdfDocument document{nullptr};

    void open(const std::shared_ptr<const std::vector<std::uint8_t>>& bytes) {
        if(data==bytes)return;
        document.close();
        buffer.close();
        buffer.setData(QByteArray::fromRawData(reinterpret_cast<const char*>(bytes->data()),qsizetype(bytes->size())));
        data=bytes;
        buffer.open(QIODevice::ReadOnly);
        document.load(&buffer);
    }
};
}
#endif
PdfTextSelection selectPdfText(const PdfPageObject& page,PageSize size,Point start,Point end){
    PdfTextSelection result;
#ifdef SCALAR_HAVE_QT_PDF
    if(!page.data||page.data->empty())return result;
    thread_local PdfRenderDocument source;
    source.open(page.data);
    auto& document=source.document;
    if(document.status()!=QPdfDocument::Status::Ready||page.pageIndex<0||page.pageIndex>=document.pageCount())return result;
    const auto points=document.pagePointSize(page.pageIndex);
    if(page.size.valid())size=page.size;
    if(points.isEmpty()||!size.valid())return result;
    const double sx=points.width()/size.widthMm,sy=points.height()/size.heightMm;
    const QPointF a(start.x*sx,start.y*sy),b(end.x*sx,end.y*sy);
    const auto selection=document.getSelection(page.pageIndex,a,b);
    if(selection.text().trimmed().isEmpty())return result;
    for(const auto& polygon:selection.bounds()){
        const auto r=polygon.boundingRect();
        if(!r.isEmpty())result.lines.append(QRectF(r.x()/sx,r.y()/sy,r.width()/sx,r.height()/sy));
    }
    if(!result.lines.isEmpty())result.text=selection.text();
#else
    Q_UNUSED(page);Q_UNUSED(size);Q_UNUSED(start);Q_UNUSED(end);
#endif
    return result;
}
bool pdfAvailable(){
#ifdef SCALAR_HAVE_QT_PDF
    return true;
#else
    return false;
#endif
}
QSize pdfRenderSize(PageSize page,double scale){
    scale=std::pow(2.,std::ceil(std::log2(std::clamp(scale,0.25,32.))));
    const double width=page.widthMm*scale,height=page.heightMm*scale;
    const double limit=std::min({1.,4096./std::max(width,height),std::sqrt(16000000./(width*height))});
    return {std::max(1,int(std::floor(width*limit))),std::max(1,int(std::floor(height*limit)))};
}
std::vector<int> pdfPageRange(const QString& range,int count,QString& error){
    error.clear();std::vector<int> result;QSet<int> seen;
    if(count<1||count>1000){error=QCoreApplication::translate("Scalar", "O PDF deve ter de 1 a 1000 páginas.");return {};}
    if(range.trimmed().isEmpty()){for(int i=0;i<count;++i)result.push_back(i);return result;}
    const QRegularExpression pattern("^\\s*(\\d+)\\s*(?:-\\s*(\\d+)\\s*)?$");
    for(const auto& part:range.split(',')){
        const auto match=pattern.match(part);bool ok=false;
        const int first=match.captured(1).toInt(&ok),last=match.captured(2).isEmpty()?first:match.captured(2).toInt();
        if(!match.hasMatch()||!ok||first<1||last<first||last>count){error=QCoreApplication::translate("Scalar", "Use páginas como 1, 3-5 dentro do documento.");return {};}
        for(int i=first-1;i<last;++i)if(!seen.contains(i)){seen.insert(i);result.push_back(i);}
    }return result;
}
PdfInfo inspectPdf(const QString& path){
    PdfInfo result;result.name=QFileInfo(path).completeBaseName();QFile file(path);
    if(!file.open(QIODevice::ReadOnly)){result.error=file.errorString();return result;}
    const auto length=file.size();
    if(length>64*1024*1024){result.error=QCoreApplication::translate("Scalar", "PDF excede 64 MiB.");return result;}
    auto bytes=std::make_shared<std::vector<std::uint8_t>>(std::size_t(length));
    if(file.read(reinterpret_cast<char*>(bytes->data()),length)!=length){
        result.error=file.errorString();return result;
    }
    result.assetId=newId();result.data=bytes;
#ifdef SCALAR_HAVE_QT_PDF
    QBuffer buffer;buffer.setData(QByteArray::fromRawData(reinterpret_cast<const char*>(bytes->data()),qsizetype(length)));
    buffer.open(QIODevice::ReadOnly);QPdfDocument document(nullptr);document.load(&buffer);
    if(document.status()!=QPdfDocument::Status::Ready){result.error=QCoreApplication::translate("Scalar", "PDF inválido, corrompido ou protegido por senha.");return result;}
    if(document.pageCount()<1||document.pageCount()>1000){result.error=QCoreApplication::translate("Scalar", "O PDF deve ter de 1 a 1000 páginas.");return result;}
    for(int i=0;i<document.pageCount();++i){const auto size=document.pagePointSize(i);PageSize physical{size.width()*25.4/72,size.height()*25.4/72};
        if(!physical.valid()){result.error=QCoreApplication::translate("Scalar", "Uma página do PDF tem dimensões fora dos limites de 10 a 5000 mm.");result.sizes.clear();return result;}
        result.sizes.push_back(physical);
    }
#else
    result.error=QCoreApplication::translate("Scalar", "Este build não inclui o módulo Qt PDF.");
#endif
    return result;
}
QImage renderPdf(const PdfPageObject& page,QSize size,QString* error,bool reuseDocument){
    if(error)error->clear();
#ifdef SCALAR_HAVE_QT_PDF
    if(!page.data||page.data->empty()||size.isEmpty()||size.width()>4096||size.height()>4096||qint64(size.width())*size.height()>16000000){if(error)*error=QCoreApplication::translate("Scalar", "Renderização PDF fora dos limites.");return {};}
    // The canvas uses a dedicated, single-thread pool. Keep Qt objects on
    // their creating thread and retain the backing bytes until they close.
    std::optional<PdfRenderDocument> temporary;
    PdfRenderDocument* source;
    if(reuseDocument){
        thread_local PdfRenderDocument cached;
        source=&cached;
    }else source=&temporary.emplace();
    source->open(page.data);
    auto& document=source->document;
    if(document.status()!=QPdfDocument::Status::Ready||page.pageIndex<0||page.pageIndex>=document.pageCount()){if(error)*error=QCoreApplication::translate("Scalar", "Não foi possível abrir a página PDF incorporada.");return {};}
    const auto bitmap=document.render(page.pageIndex,size);
    if(bitmap.isNull()){if(error)*error=QCoreApplication::translate("Scalar", "Não foi possível renderizar a página PDF.");return {};}
    // PDF paper is white even when the document has no explicit background.
    // Qt PDF returns transparent pixels there; flatten once in the cached render
    // so changing the board color cannot reveal hidden white text or lose black ink.
    QImage paper(bitmap.size(),QImage::Format_RGB32);paper.fill(Qt::white);
    QPainter painter(&paper);painter.drawImage(0,0,bitmap);painter.end();return paper;
#else
    if(error)*error=QCoreApplication::translate("Scalar", "Este build não inclui o módulo Qt PDF.");return {};
#endif
}
}
