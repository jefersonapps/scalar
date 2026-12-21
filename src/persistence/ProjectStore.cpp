#include <QCoreApplication>
#include "ProjectStore.h"
#include "ZipArchive.h"
#include "PagedArchive.h"
#include "documents/Backgrounds.h"
#include "math/SvgValidation.h"
#include <QFile>
#include <QSaveFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QSet>
#include <QBuffer>
#include <QImageReader>
#include <QTemporaryFile>
#include <limits>
#include "geometry/Geometry.h"
#include "rendering/EraseMask.h"
namespace scalar {
namespace {
QString text(const std::string& s) { return QString::fromStdString(s); }
bool finite(const QJsonValue& v) { return v.isDouble()&&std::isfinite(v.toDouble()); }
bool color(const QJsonValue& v) { return finite(v)&&v.toDouble()>=0&&v.toDouble()<=4294967295.0&&std::floor(v.toDouble())==v.toDouble(); }
QString compactInk(CanvasObject& object){
    return std::visit([&](auto& item)->QString{
        if constexpr(requires{item.erasedRegions;}){
            if(item.erasedRegions.empty())return {};
            auto b=bounds(object);double padding=1;if constexpr(requires{item.style;})padding+=item.style.maxWidthMm;
            QRectF limits(b.left-padding,b.top-padding,b.width()+2*padding,b.height()+2*padding),area;
            for(const auto& region:item.erasedRegions){QRectF r(std::min(region.from.x,region.to.x)-region.radius,std::min(region.from.y,region.to.y)-region.radius,std::abs(region.to.x-region.from.x)+2*region.radius,std::abs(region.to.y-region.from.y)+2*region.radius);area=area.united(r.intersected(limits));}
            if(item.eraseMask)for(auto p:item.eraseMask->corners)area=area.united(QRectF(p.x,p.y,1e-6,1e-6));
            if(area.isEmpty()){item.erasedRegions.clear();return {};}
            const double scale=std::min(16.,4094/std::max(area.width(),area.height()));area=area.adjusted(-1/scale,-1/scale,1/scale,1/scale);
            QImage image(std::max(1,int(std::ceil(area.width()*scale))),std::max(1,int(std::ceil(area.height()*scale))),QImage::Format_ARGB32_Premultiplied);
            if(image.isNull())return QCoreApplication::translate("Scalar", "Não foi possível consolidar os apagamentos.");image.fill(Qt::transparent);
            QPainter painter(&image);painter.setRenderHint(QPainter::Antialiasing);painter.scale(scale,scale);painter.translate(-area.left(),-area.top());
            for(const auto& region:item.erasedRegions){painter.setCompositionMode(region.restore?QPainter::CompositionMode_DestinationOut:QPainter::CompositionMode_SourceOver);painter.setPen(QPen(Qt::black,region.radius*2,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
                if(region.from==region.to){painter.setPen(Qt::NoPen);painter.setBrush(Qt::black);painter.drawEllipse(QPointF(region.from.x,region.from.y),region.radius,region.radius);painter.setBrush(Qt::NoBrush);}else painter.drawLine(QPointF(region.from.x,region.from.y),QPointF(region.to.x,region.to.y));}
            // A session can restore its own cuts, never the permanent mask.
            if(item.eraseMask){painter.setCompositionMode(QPainter::CompositionMode_SourceOver);paintEraseMask(painter,*item.eraseMask,decodeEraseMask(*item.eraseMask));}painter.end();
            QByteArray png;QBuffer buffer(&png);buffer.open(QIODevice::WriteOnly);if(!image.save(&buffer,"PNG"))return QCoreApplication::translate("Scalar", "Falha ao salvar a máscara de apagamento.");
            const double right=area.left()+image.width()/scale,bottom=area.top()+image.height()/scale;
            item.eraseMask=EraseMask{{{area.left(),area.top()},{right,area.top()},{right,bottom},{area.left(),bottom}},std::make_shared<const std::vector<std::uint8_t>>(png.begin(),png.end())};prepareEraseMask(*item.eraseMask,image);item.erasedRegions.clear();
        }return {};
    },object);
}
}
QString ProjectStore::discardErasureHistory(Project& project){
    const auto compactItems=[](auto& items)->QString{for(auto& item:items){if(item.erasedRegions.empty())continue;CanvasObject object=item;const auto error=compactInk(object);if(!error.isEmpty())return error;item=std::get<std::decay_t<decltype(item)>>(std::move(object));}return {};};
    for(auto& page:project.pages){page.erasedInk.clear();for(const auto& error:{compactItems(page.strokes),compactItems(page.shapes),compactItems(page.images)})if(!error.isEmpty())return error;}
    return {};
}
QByteArray ProjectStore::serialize(const Project& p) {
    if(std::any_of(p.pages.begin(),p.pages.end(),[](const Page& page){return bool(page.deferred);})){const auto resolved=materialize(p);return resolved?serialize(resolved.project):QByteArray{};}
    bool hasMasks=false;
    const auto writeMask=[&](QJsonObject& record,const std::optional<EraseMask>& mask){if(!mask)return;hasMasks=true;QJsonArray corners;for(auto p:mask->corners)corners.append(QJsonArray{p.x,p.y});const auto png=QByteArray(reinterpret_cast<const char*>(mask->png->data()),qsizetype(mask->png->size()));record["eraseMask"]=QJsonObject{{"corners",corners},{"png",QString::fromLatin1(png.toBase64())}};};
    QJsonArray pages;QJsonObject pdfAssets;
    for(const auto& page:p.pages) {
        QJsonArray strokes;
        std::vector<const StrokeObject*> ink;ink.reserve(page.strokes.size()+page.erasedInk.size());for(const auto& stroke:page.strokes)ink.push_back(&stroke);for(const auto& stroke:page.erasedInk)ink.push_back(&stroke);
        for(std::size_t index=0;index<ink.size();++index) {const auto& s=*ink[index];
            QJsonArray points;
            for(const auto& v:s.samples) points.append(QJsonArray{v.position.x,v.position.y,v.pressure,v.tiltX,v.tiltY,v.rotation,double(v.timestamp),double(v.buttons),int(v.device)});
            QJsonObject object{{"id",text(s.id)},{"type","stroke"},{"style",QJsonObject{{"rgba",double(s.style.rgba)},{"minWidthMm",s.style.minWidthMm},{"maxWidthMm",s.style.maxWidthMm},{"gamma",s.style.gamma},{"sensitivity",s.style.sensitivity},{"pattern",int(s.style.pattern)},{"dashLengthMm",s.style.dashLengthMm},{"gapLengthMm",s.style.gapLengthMm},{"dotSpacingMm",s.style.dotSpacingMm}}},{"samples",points},{"zIndex",double(s.properties.zIndex)},{"locked",s.properties.locked},{"visible",s.properties.visible}};
            if(s.patternOffsetMm>0)object["patternOffsetMm"]=s.patternOffsetMm;
            if(!s.erasedRegions.empty()){QJsonArray regions;for(const auto& erased:s.erasedRegions){QJsonArray region{erased.from.x,erased.from.y,erased.to.x,erased.to.y,erased.radius};if(erased.restore)region.append(true);regions.append(region);}object["erasedRegions"]=regions;}
            writeMask(object,s.eraseMask);if(s.marker)object["marker"]=true;if(index>=page.strokes.size())object["type"]="erasedStroke";strokes.append(object);
        }
        for(const auto& shape:page.shapes){
            QJsonArray vertices;for(auto p:shape.vertices)vertices.append(QJsonArray{p.x,p.y});
            const auto& st=shape.style;
            QJsonObject record{{"id",text(shape.id)},{"type","shape"},{"kind",int(shape.kind)},
                {"style",QJsonObject{{"rgba",double(st.rgba)},{"minWidthMm",st.minWidthMm},{"maxWidthMm",st.maxWidthMm},{"gamma",st.gamma},{"sensitivity",st.sensitivity},{"pattern",int(st.pattern)},{"dashLengthMm",st.dashLengthMm},{"gapLengthMm",st.gapLengthMm},{"dotSpacingMm",st.dotSpacingMm}}},
                {"vertices",vertices},{"center",QJsonArray{shape.center.x,shape.center.y}},{"radiusX",shape.radiusX},{"radiusY",shape.radiusY},{"rotation",shape.rotation},{"fillOpacity",shape.fillOpacity},{"fillRgba",shape.fillRgba?QJsonValue(double(*shape.fillRgba)):QJsonValue(QJsonValue::Null)},
                {"zIndex",double(shape.properties.zIndex)},{"locked",shape.properties.locked},{"visible",shape.properties.visible}};
            if(shape.showAngle)record["showAngle"]=true;
            writeMask(record,shape.eraseMask);
            if(!shape.erasedRegions.empty()){QJsonArray regions;for(const auto& erased:shape.erasedRegions){QJsonArray region{erased.from.x,erased.from.y,erased.to.x,erased.to.y,erased.radius};if(erased.restore)region.append(true);regions.append(region);}record["erasedRegions"]=regions;}
            strokes.append(record);
        }
        for(const auto& image:page.images){
            QJsonArray corners;for(auto p:image.corners)corners.append(QJsonArray{p.x,p.y});
            const auto png=QByteArray(reinterpret_cast<const char*>(image.png->data()),qsizetype(image.png->size()));
            QJsonObject object{{"id",text(image.id)},{"type","image"},{"corners",corners},{"png",QString::fromLatin1(png.toBase64())},{"pixelWidth",image.pixelWidth},{"pixelHeight",image.pixelHeight},{"zIndex",double(image.properties.zIndex)},{"locked",image.properties.locked},{"visible",image.properties.visible}};
            if(image.inkFill)object["inkFill"]=true;
            if(image.cropSource){
                const auto& source=*image.cropSource;
                const auto original=QByteArray::fromRawData(reinterpret_cast<const char*>(source.png->data()),qsizetype(source.png->size()));
                object["cropSource"]=QJsonObject{{"png",QString::fromLatin1(original.toBase64())},{"pixelWidth",source.pixelWidth},{"pixelHeight",source.pixelHeight},{"rect",QJsonArray{source.left,source.top,source.width,source.height}}};
            }
            writeMask(object,image.eraseMask);
            if(!image.erasedRegions.empty()){QJsonArray regions;for(const auto& e:image.erasedRegions)regions.append(QJsonArray{e.from.x,e.from.y,e.to.x,e.to.y,e.radius,e.restore});object["erasedRegions"]=regions;}strokes.append(object);
        }
        for(const auto& t:page.texts){
            QJsonArray paragraphs;
            for(const auto& p:t.paragraphs){
                QJsonObject paragraph{{"start",double(p.start)},{"alignment",p.alignment}};
                if(p.lineSpacing)paragraph.insert("lineSpacing",p.lineSpacing);
                paragraphs.append(paragraph);
            }
            QJsonArray formats;
            for(const auto& f:t.formats){
                QJsonObject span{{"start",double(f.start)},{"length",double(f.length)},{"bold",f.bold},{"italic",f.italic}};
                if(f.rgba)span.insert("rgba",double(*f.rgba));
                if(f.fontSizePt)span.insert("fontSizePt",f.fontSizePt);
                formats.append(span);
            }
            QJsonArray corners,math;for(auto point:t.corners)corners.append(QJsonArray{point.x,point.y});
            for(const auto& f:t.math)math.append(QJsonObject{{"latex",text(f.latex)},{"svg",text(f.svg)},{"display",f.display},{"start",double(f.start)},{"length",double(f.length)},{"widthEm",f.widthEm},{"heightEm",f.heightEm}});
            strokes.append(QJsonObject{{"id",text(t.id)},{"type","text"},{"latexEnabled",t.latexEnabled},{"source",text(t.source)},{"fontFamily",text(t.fontFamily)},{"fontSizePt",t.fontSizePt},{"lineSpacing",t.lineSpacing},{"boxWidthMm",t.boxWidthMm},{"boxHeightMm",t.boxHeightMm},{"bold",t.bold},{"italic",t.italic},{"alignment",t.alignment},{"paragraphs",paragraphs},{"rgba",double(t.style.rgba)},{"corners",corners},{"math",math},{"formats",formats},{"zIndex",double(t.properties.zIndex)},{"locked",t.properties.locked},{"visible",t.properties.visible}});
        }
        QJsonObject record{{"id",text(page.id)},{"widthMm",page.size.widthMm},{"heightMm",page.size.heightMm},{"background",double(page.background)},{"backgroundStyle",QJsonObject::fromVariantMap(backgroundValues(page.background,page.backgroundStyle))},{"objects",strokes}};
        if(page.size.infinite)record.insert("infinite",true);
        if(page.pdf){const auto& pdf=*page.pdf;
            if(!pdfAssets.contains(text(pdf.assetId))){const auto bytes=pdf.data?QByteArray::fromRawData(reinterpret_cast<const char*>(pdf.data->data()),qsizetype(pdf.data->size())):QByteArray{};pdfAssets.insert(text(pdf.assetId),QJsonObject{{"data",QString::fromLatin1(bytes.toBase64())},{"pageCount",pdf.sourcePageCount}});}
            const auto size=pdf.size.valid()?pdf.size:page.size;
            record.insert("pdf",QJsonObject{{"asset",text(pdf.assetId)},{"pageIndex",pdf.pageIndex},{"widthMm",size.widthMm},{"heightMm",size.heightMm}});
        }pages.append(record);
    }
    return QJsonDocument(QJsonObject{{"format","scalar.board"},{"version",hasMasks?5:4},{"units","mm"},{"id",text(p.id)},{"name",text(p.name)},{"createdAt",text(p.createdAt)},{"updatedAt",text(p.updatedAt)},{"pages",pages},{"pdfAssets",pdfAssets},{"pageArrangement",p.pageArrangement}}).toJson(QJsonDocument::Compact);
}
LoadResult ProjectStore::deserialize(const QByteArray& data) {
    auto fail=[](const QString& reason){return LoadResult{{},reason};};
    QJsonParseError error; const auto doc=QJsonDocument::fromJson(data,&error);
    if(error.error!=QJsonParseError::NoError||!doc.isObject()) return fail(QCoreApplication::translate("Scalar", "JSON inválido."));
    const auto root=doc.object();
    if(root["format"]!="scalar.board"||(root["version"].toInt()<1||root["version"].toInt()>5)||root["units"]!="mm") return fail(QCoreApplication::translate("Scalar", "Formato ou versão não suportado."));
    Project p; p.id=root["id"].toString().toStdString(); p.name=root["name"].toString().toStdString();
    p.createdAt=root["createdAt"].toString().toStdString(); p.updatedAt=root["updatedAt"].toString().toStdString();
    p.pageArrangement=std::clamp(root["pageArrangement"].toInt(),0,2);
    if(p.id.empty()||p.name.empty()||!root["pages"].isArray()) return fail(QCoreApplication::translate("Scalar", "Metadados incompletos."));
    const auto pages=root["pages"].toArray(); if(pages.isEmpty()) return fail(QCoreApplication::translate("Scalar", "Quantidade de páginas inválida."));
    p.pages.reserve(pages.size());
    QSet<QString> ids; ids.insert(text(p.id));
    auto claim=[&](const QString& id){if(id.isEmpty()||ids.contains(id))return false; ids.insert(id); return true;};
    QHash<QString,PdfPageObject> assets;
    if(root["version"].toInt()>=4){
        if(!root["pdfAssets"].isObject())return fail(QCoreApplication::translate("Scalar", "Assets PDF inválidos."));
        const auto jsonAssets=root["pdfAssets"].toObject();
        for(auto i=jsonAssets.begin();i!=jsonAssets.end();++i){
            const auto entry=i.value().toObject();const auto count=entry["pageCount"].toInt(-1);
            const auto decoded=QByteArray::fromBase64Encoding(entry["data"].toString().toLatin1(),QByteArray::AbortOnBase64DecodingErrors);
            if(!claim(i.key())||!entry["data"].isString()||!decoded||decoded.decoded.size()>64*1024*1024||!decoded.decoded.left(1024).contains("%PDF-")||count<1||count>1000||entry["pageCount"].toDouble()!=count)return fail(QCoreApplication::translate("Scalar", "PDF incorporado inválido."));
            assets.insert(i.key(),PdfPageObject{i.key().toStdString(),std::make_shared<const std::vector<std::uint8_t>>(decoded.decoded.begin(),decoded.decoded.end()),0,count});
        }
    }
    for(const auto& pageValue:pages) {
        if(!pageValue.isObject()) return fail(QCoreApplication::translate("Scalar", "Página inválida.")); const auto o=pageValue.toObject(); Page page;
        if(!claim(o["id"].toString())||!finite(o["widthMm"])||!finite(o["heightMm"])||!color(o["background"])||!o["objects"].isArray()) return fail(QCoreApplication::translate("Scalar", "Página inválida."));
        page.id=o["id"].toString().toStdString(); page.size={o["widthMm"].toDouble(),o["heightMm"].toDouble()}; page.background=std::uint32_t(o["background"].toDouble());
        if(o.contains("backgroundStyle")){std::uint32_t bg;if(!o["backgroundStyle"].isObject()||!parseBackground(o["backgroundStyle"].toObject().toVariantMap(),bg,page.backgroundStyle)||bg!=page.background)return fail(QCoreApplication::translate("Scalar", "Fundo de página inválido."));}
        if(o.contains("infinite")){if(!o["infinite"].isBool())return fail(QCoreApplication::translate("Scalar", "Modo de página inválido."));page.size.infinite=o["infinite"].toBool();}
        if(!page.size.valid())return fail(QCoreApplication::translate("Scalar", "Dimensões físicas inválidas."));
        if(o.contains("pdf")){
            const auto ref=o["pdf"].toObject();const auto asset=ref["asset"].toString();const int index=ref["pageIndex"].toInt(-1);
            if(root["version"].toInt()<4||!o["pdf"].isObject()||!assets.contains(asset)||index<0||index>=assets[asset].sourcePageCount||ref["pageIndex"].toDouble()!=index)return fail(QCoreApplication::translate("Scalar", "Página PDF inválida."));
            page.pdf=assets[asset];page.pdf->pageIndex=index;page.pdf->size=page.size;
            if(ref.contains("widthMm")||ref.contains("heightMm")){
                if(!finite(ref["widthMm"])||!finite(ref["heightMm"]))return fail(QCoreApplication::translate("Scalar", "Dimensões PDF inválidas."));
                page.pdf->size={ref["widthMm"].toDouble(),ref["heightMm"].toDouble()};
                if(!page.pdf->size.valid())return fail(QCoreApplication::translate("Scalar", "Dimensões PDF inválidas."));
            }
        }
        for(const auto& value:o["objects"].toArray()) {
            const auto s=value.toObject();
            std::optional<EraseMask> mask;
            if(s.contains("eraseMask")){
                if(root["version"].toInt()<5||!s["eraseMask"].isObject())return fail(QCoreApplication::translate("Scalar", "Máscara de apagamento inválida."));const auto m=s["eraseMask"].toObject();const auto corners=m["corners"].toArray();if(corners.size()!=4||!m["png"].isString())return fail(QCoreApplication::translate("Scalar", "Máscara de apagamento inválida."));EraseMask parsed;
                for(const auto& value:corners){const auto p=value.toArray();if(p.size()!=2||!finite(p[0])||!finite(p[1])||std::abs(p[0].toDouble())>1e6||std::abs(p[1].toDouble())>1e6)return fail(QCoreApplication::translate("Scalar", "Máscara fora dos limites."));parsed.corners.push_back({p[0].toDouble(),p[1].toDouble()});}
                if(!isSimplePolygon(parsed.corners))return fail(QCoreApplication::translate("Scalar", "Geometria da máscara inválida."));auto bytes=QByteArray::fromBase64(m["png"].toString().toLatin1(),QByteArray::AbortOnBase64DecodingErrors);QBuffer buffer(&bytes);buffer.open(QIODevice::ReadOnly);QImageReader reader(&buffer,"PNG");const auto size=reader.size();if(size.width()<1||size.height()<1||size.width()>4096||size.height()>4096)return fail(QCoreApplication::translate("Scalar", "PNG da máscara inválido."));const auto decoded=reader.read();if(decoded.isNull())return fail(QCoreApplication::translate("Scalar", "PNG da máscara inválido."));prepareEraseMask(parsed,decoded);parsed.png=std::make_shared<const std::vector<std::uint8_t>>(bytes.begin(),bytes.end());mask=std::move(parsed);
            }
            if(s["type"]=="text"){
                if(root["version"].toInt()<3||!claim(s["id"].toString())||!s["source"].isString()||!s["fontFamily"].isString()||!finite(s["fontSizePt"])||!color(s["rgba"])||!s["bold"].isBool()||!s["italic"].isBool()||!finite(s["alignment"])||!s["corners"].isArray()||!s["math"].isArray()||!finite(s["zIndex"])||std::abs(s["zIndex"].toDouble())>9007199254740991.0||std::floor(s["zIndex"].toDouble())!=s["zIndex"].toDouble()||!s["locked"].isBool()||!s["visible"].isBool())return fail(QCoreApplication::translate("Scalar", "Texto inválido."));
                if(s.contains("latexEnabled")&&!s["latexEnabled"].isBool())return fail(QCoreApplication::translate("Scalar", "Opção LaTeX inválida."));
                TextObject t;t.latexEnabled=s["latexEnabled"].toBool(true);t.id=s["id"].toString().toStdString();t.source=s["source"].toString().toStdString();t.fontFamily=s["fontFamily"].toString().toStdString();t.fontSizePt=s["fontSizePt"].toDouble();t.lineSpacing=s["lineSpacing"].toDouble(1);t.bold=s["bold"].toBool();t.italic=s["italic"].toBool();t.alignment=s["alignment"].toInt(-1);t.style.rgba=std::uint32_t(s["rgba"].toDouble());
                if((s.contains("lineSpacing")&&(!finite(s["lineSpacing"])||t.lineSpacing<.5||t.lineSpacing>3))||t.source.empty()||t.source.size()>32768||t.fontFamily.size()>256||t.fontSizePt<6||t.fontSizePt>144||t.alignment<0||t.alignment>3||t.alignment!=s["alignment"].toDouble())return fail(QCoreApplication::translate("Scalar", "Texto fora dos limites."));
                for(const auto* field:{"boxWidthMm","boxHeightMm"})if(s.contains(field)&&(!finite(s[field])||s[field].toDouble()<0||s[field].toDouble()>10000))return fail(QCoreApplication::translate("Scalar", "Dimensões de texto inválidas."));
                t.boxWidthMm=s["boxWidthMm"].toDouble();t.boxHeightMm=s["boxHeightMm"].toDouble();
                if(s.contains("formats")){
                    if(!s["formats"].isArray())return fail(QCoreApplication::translate("Scalar", "Formatação de texto inválida."));
                    std::size_t previous=0;const auto count=s["source"].toString().size();
                    for(const auto& value:s["formats"].toArray()){
                        const auto f=value.toObject();const auto start=f["start"].toDouble(),length=f["length"].toDouble();
                        if(!finite(f["start"])||!finite(f["length"])||start<previous||length<=0||start>count||length>count-start||std::floor(start)!=start||std::floor(length)!=length||!f["bold"].isBool()||!f["italic"].isBool())return fail(QCoreApplication::translate("Scalar", "Formatação de texto inválida."));
                        TextFormat span{std::size_t(start),std::size_t(length),f["bold"].toBool(),f["italic"].toBool()};
                        if(f.contains("fontSizePt")){
                            span.fontSizePt=f["fontSizePt"].toDouble();
                            if(!(span.fontSizePt>=6 && span.fontSizePt<=144))return fail(QCoreApplication::translate("Scalar", "Tamanho de fonte inválido."));
                        }
                        if(f.contains("rgba")){const auto color=f["rgba"].toDouble(-1);if(!finite(f["rgba"])||color<0||color>4294967295.||std::floor(color)!=color)return fail(QCoreApplication::translate("Scalar", "Cor de texto inválida."));span.rgba=std::uint32_t(color);}
                        t.formats.push_back(span);previous=std::size_t(start+length);
                    }
                }
                if(s.contains("paragraphs")){
                    if(!s["paragraphs"].isArray())return fail(QCoreApplication::translate("Scalar", "Parágrafos inválidos."));
                    const auto source=QString::fromStdString(t.source);int previous=-1;
                    for(const auto& value:s["paragraphs"].toArray()){
                        const auto p=value.toObject();const double start=p["start"].toDouble(-1),alignment=p["alignment"].toDouble(-1);
                        if(!finite(p["start"])||!finite(p["alignment"])||start<=previous||start>source.size()||start!=std::floor(start)||alignment<0||alignment>3||alignment!=std::floor(alignment)||(start>0&&source[int(start)-1]!='\n'))return fail(QCoreApplication::translate("Scalar", "Alinhamento de parágrafo inválido."));
                        const auto spacing=p["lineSpacing"].toDouble();
                        if(p.contains("lineSpacing") && !(spacing>=.5 && spacing<=3))return fail(QCoreApplication::translate("Scalar", "Espaçamento inválido."));
                        t.paragraphs.push_back({std::size_t(start),int(alignment),spacing});previous=int(start);
                    }
                }
                const auto corners=s["corners"].toArray();if(corners.size()!=4)return fail(QCoreApplication::translate("Scalar", "Texto sem quatro cantos."));
                for(const auto& v:corners){const auto c=v.toArray();if(c.size()!=2||!finite(c[0])||!finite(c[1])||std::abs(c[0].toDouble())>1e6||std::abs(c[1].toDouble())>1e6)return fail(QCoreApplication::translate("Scalar", "Posição de texto inválida."));t.corners.push_back({c[0].toDouble(),c[1].toDouble()});}
                std::size_t previous=0;
                for(const auto& value:s["math"].toArray()){
                    const auto m=value.toObject();MathFragment f;f.latex=m["latex"].toString().toStdString();f.svg=m["svg"].toString().toStdString();f.display=m["display"].toBool();f.widthEm=m["widthEm"].toDouble();f.heightEm=m["heightEm"].toDouble();
                    if(!finite(m["start"])||!finite(m["length"])||m["start"].toDouble()<0||m["length"].toDouble()<3||m["start"].toDouble()>32768||m["length"].toDouble()>32768||std::floor(m["start"].toDouble())!=m["start"].toDouble()||std::floor(m["length"].toDouble())!=m["length"].toDouble()||!finite(m["widthEm"])||!finite(m["heightEm"])||f.widthEm<=0||f.heightEm<=0||f.widthEm>2000||f.heightEm>2000||!validMathSvg(f.svg))return fail(QCoreApplication::translate("Scalar", "Matemática inválida."));
                    f.start=std::size_t(m["start"].toDouble());f.length=std::size_t(m["length"].toDouble());
                    const std::string delimiter=f.display?"$$":"$";
                    if(f.start<previous||f.start+f.length>t.source.size()||t.source.substr(f.start,f.length)!=delimiter+f.latex+delimiter)return fail(QCoreApplication::translate("Scalar", "Fonte LaTeX inconsistente."));previous=f.start+f.length;t.math.push_back(std::move(f));
                }
                t.properties={s["locked"].toBool(),s["visible"].toBool(),std::int64_t(s["zIndex"].toDouble()),0};page.texts.push_back(std::move(t));continue;
            }
            if(s["type"]=="image"){
                if(root["version"].toInt()<2||!claim(s["id"].toString())||!s["corners"].isArray()||!s["png"].isString()||!finite(s["zIndex"])||std::abs(s["zIndex"].toDouble())>9007199254740991.0||std::floor(s["zIndex"].toDouble())!=s["zIndex"].toDouble()||!s["locked"].isBool()||!s["visible"].isBool())return fail(QCoreApplication::translate("Scalar", "Imagem inválida."));
                ImageObject image;image.id=s["id"].toString().toStdString();image.pixelWidth=s["pixelWidth"].toInt();image.pixelHeight=s["pixelHeight"].toInt();
                image.eraseMask=mask;
                if(s.contains("cropSource")){
                    if(!s["cropSource"].isObject())return fail(QCoreApplication::translate("Scalar", "Origem do recorte inválida."));
                    const auto source=s["cropSource"].toObject();const auto rect=source["rect"].toArray();
                    if(rect.size()!=4||!source["png"].isString())return fail(QCoreApplication::translate("Scalar", "Origem do recorte inválida."));
                    for(const auto& value:rect)if(!finite(value))return fail(QCoreApplication::translate("Scalar", "Limites do recorte inválidos."));
                    if(rect[0].toDouble()<0||rect[1].toDouble()<0||rect[2].toDouble()<=0||rect[3].toDouble()<=0||rect[0].toDouble()+rect[2].toDouble()>1.000000001||rect[1].toDouble()+rect[3].toDouble()>1.000000001)return fail(QCoreApplication::translate("Scalar", "Limites do recorte inválidos."));
                    const int width=source["pixelWidth"].toInt(),height=source["pixelHeight"].toInt();
                    if(width<=0||height<=0||width>8192||height>8192||double(width)*height>32000000)return fail(QCoreApplication::translate("Scalar", "Resolução da origem do recorte inválida."));
                    const auto original=QByteArray::fromBase64Encoding(source["png"].toString().toLatin1(),QByteArray::AbortOnBase64DecodingErrors);
                    if(!original||original.decoded.size()>32*1024*1024)return fail(QCoreApplication::translate("Scalar", "PNG da origem do recorte inválido."));
                    QBuffer buffer;buffer.setData(original.decoded);buffer.open(QIODevice::ReadOnly);QImageReader reader(&buffer,"PNG");
                    if(reader.size()!=QSize(width,height))return fail(QCoreApplication::translate("Scalar", "Dimensões da origem do recorte inválidas."));
                    image.cropSource=ImageCropSource{std::make_shared<const std::vector<std::uint8_t>>(original.decoded.begin(),original.decoded.end()),width,height,rect[0].toDouble(),rect[1].toDouble(),rect[2].toDouble(),rect[3].toDouble()};
                }
                if(s.contains("inkFill")){if(!s["inkFill"].isBool())return fail(QCoreApplication::translate("Scalar", "Preenchimento inválido."));image.inkFill=s["inkFill"].toBool();}
            if(s.contains("erasedRegions")){
                if(!s["erasedRegions"].isArray()||s["erasedRegions"].toArray().size()>10000)return fail(QCoreApplication::translate("Scalar", "Recortes inválidos."));
                for(const auto& value:s["erasedRegions"].toArray()){
                    if(!value.isArray())return fail(QCoreApplication::translate("Scalar", "Recorte inválido."));const auto region=value.toArray();if(region.size()!=5&&region.size()!=6)return fail(QCoreApplication::translate("Scalar", "Recorte inválido."));
                    for(int field=0;field<5;++field)if(!finite(region[field])||std::abs(region[field].toDouble())>1e6)return fail(QCoreApplication::translate("Scalar", "Recorte inválido."));
                    if(region.size()==6&&!region[5].isBool())return fail(QCoreApplication::translate("Scalar", "Restauração inválida."));
                    if(region[4].toDouble()<=0||region[4].toDouble()>5000)return fail(QCoreApplication::translate("Scalar", "Raio de recorte inválido."));
                    image.erasedRegions.push_back({{region[0].toDouble(),region[1].toDouble()},{region[2].toDouble(),region[3].toDouble()},region[4].toDouble(),region.size()==6&&region[5].toBool()});
                }
            }
                if(image.pixelWidth<=0||image.pixelHeight<=0||image.pixelWidth>8192||image.pixelHeight>8192||double(image.pixelWidth)*image.pixelHeight>32000000)return fail(QCoreApplication::translate("Scalar", "Resolução de imagem inválida."));
                const auto corners=s["corners"].toArray();if(corners.size()!=4)return fail(QCoreApplication::translate("Scalar", "Imagem sem quatro cantos."));
                for(const auto& v:corners){const auto c=v.toArray();if(c.size()!=2||!finite(c[0])||!finite(c[1])||std::abs(c[0].toDouble())>1e6||std::abs(c[1].toDouble())>1e6)return fail(QCoreApplication::translate("Scalar", "Posição de imagem inválida."));image.corners.push_back({c[0].toDouble(),c[1].toDouble()});}
                const auto decoded=QByteArray::fromBase64Encoding(s["png"].toString().toLatin1(),QByteArray::AbortOnBase64DecodingErrors);if(!decoded||decoded.decoded.size()>32*1024*1024||!decoded.decoded.startsWith(QByteArray::fromHex("89504e470d0a1a0a")))return fail(QCoreApplication::translate("Scalar", "PNG inválido."));
                image.png=std::make_shared<const std::vector<std::uint8_t>>(decoded.decoded.begin(),decoded.decoded.end());image.properties={s["locked"].toBool(),s["visible"].toBool(),std::int64_t(s["zIndex"].toDouble()),0};page.images.push_back(std::move(image));continue;
            }
            const auto style=s["style"].toObject(); StrokeObject stroke;
            if((s["type"]!="stroke"&&s["type"]!="shape"&&s["type"]!="erasedStroke")||!claim(s["id"].toString())||!color(style["rgba"]))return fail(QCoreApplication::translate("Scalar", "Objeto inválido."));
            stroke.id=s["id"].toString().toStdString();
            if(s.contains("patternOffsetMm")){
                if(!finite(s["patternOffsetMm"])||s["patternOffsetMm"].toDouble()<0)return fail(QCoreApplication::translate("Scalar", "Posição do padrão de traço inválida."));
                stroke.patternOffsetMm=s["patternOffsetMm"].toDouble();
            }
            if(s.contains("marker")){if(!s["marker"].isBool())return fail(QCoreApplication::translate("Scalar", "Marcador inválido."));stroke.marker=s["marker"].toBool();}
            for(const char* key:{"minWidthMm","maxWidthMm","gamma","sensitivity"}) if(!finite(style[key]))return fail(QCoreApplication::translate("Scalar", "Estilo inválido."));
            stroke.style={std::uint32_t(style["rgba"].toDouble()),style["minWidthMm"].toDouble(),style["maxWidthMm"].toDouble(),style["gamma"].toDouble(),style["sensitivity"].toDouble()};
            if(style.contains("pattern")){
                if(!finite(style["pattern"])||style["pattern"].toDouble()!=style["pattern"].toInt(-1)||style["pattern"].toInt(-1)<0||style["pattern"].toInt()>2)return fail(QCoreApplication::translate("Scalar", "Padrão de contorno inválido."));
                stroke.style.pattern=LinePattern(style["pattern"].toInt());
            }
            for(const auto& field:std::vector<std::pair<const char*,double*>>{{"dashLengthMm",&stroke.style.dashLengthMm},{"gapLengthMm",&stroke.style.gapLengthMm},{"dotSpacingMm",&stroke.style.dotSpacingMm}}){
                if(style.contains(field.first)){
                    if(!finite(style[field.first])||style[field.first].toDouble()<0.1||style[field.first].toDouble()>100)return fail(QCoreApplication::translate("Scalar", "Espaçamento do contorno inválido."));
                    *field.second=style[field.first].toDouble();
                }
            }
            const auto& st=stroke.style;
            if(st.minWidthMm<=0||st.maxWidthMm<st.minWidthMm||st.maxWidthMm>100||st.gamma<=0||st.gamma>10||st.sensitivity<=0||st.sensitivity>10) return fail(QCoreApplication::translate("Scalar", "Pressão inválida."));
            if(root["version"].toInt()>=2){
                if(!finite(s["zIndex"])||std::abs(s["zIndex"].toDouble())>9007199254740991.0||std::floor(s["zIndex"].toDouble())!=s["zIndex"].toDouble()||!s["locked"].isBool()||!s["visible"].isBool())return fail(QCoreApplication::translate("Scalar", "Propriedades inválidas."));
                stroke.properties={s["locked"].toBool(),s["visible"].toBool(),std::int64_t(s["zIndex"].toDouble()),0};
            }else stroke.properties.zIndex=std::int64_t(page.strokes.size());
            if(s.contains("erasedRegions")){
                if(!s["erasedRegions"].isArray()||s["erasedRegions"].toArray().size()>10000)return fail(QCoreApplication::translate("Scalar", "Recortes inválidos."));
                for(const auto& value:s["erasedRegions"].toArray()){
                    if(!value.isArray())return fail(QCoreApplication::translate("Scalar", "Recorte inválido."));const auto region=value.toArray();if(region.size()!=5&&region.size()!=6)return fail(QCoreApplication::translate("Scalar", "Recorte inválido."));
                    for(int field=0;field<5;++field)if(!finite(region[field])||std::abs(region[field].toDouble())>1e6)return fail(QCoreApplication::translate("Scalar", "Recorte inválido."));
                    if(region.size()==6&&!region[5].isBool())return fail(QCoreApplication::translate("Scalar", "Restauração inválida."));
                    if(region[4].toDouble()<=0||region[4].toDouble()>5000)return fail(QCoreApplication::translate("Scalar", "Raio de recorte inválido."));
                    stroke.erasedRegions.push_back({{region[0].toDouble(),region[1].toDouble()},{region[2].toDouble(),region[3].toDouble()},region[4].toDouble(),region.size()==6&&region[5].toBool()});
                }
            }
            if(s["type"]=="shape"){
                if(root["version"].toInt()<2||!finite(s["kind"])||s["kind"].toInt(-1)<0||s["kind"].toInt(-1)>9||!s["vertices"].isArray()||!s["center"].isArray())return fail(QCoreApplication::translate("Scalar", "Forma inválida."));
                ShapeObject shape;shape.id=stroke.id;shape.style=stroke.style;shape.properties=stroke.properties;shape.kind=ShapeKind(s["kind"].toInt());
                if(s.contains("showAngle")&&!s["showAngle"].isBool())return fail(QCoreApplication::translate("Scalar", "Visibilidade de ângulo inválida."));shape.showAngle=s["showAngle"].toBool(false);
                const auto c=s["center"].toArray();if(c.size()!=2||!finite(c[0])||!finite(c[1])||std::abs(c[0].toDouble())>1e6||std::abs(c[1].toDouble())>1e6)return fail(QCoreApplication::translate("Scalar", "Centro inválido."));shape.center={c[0].toDouble(),c[1].toDouble()};
                for(const char* key:{"radiusX","radiusY","rotation","fillOpacity"})if(!finite(s[key]))return fail(QCoreApplication::translate("Scalar", "Forma não numérica."));
                shape.radiusX=s["radiusX"].toDouble();shape.radiusY=s["radiusY"].toDouble();shape.rotation=s["rotation"].toDouble();shape.fillOpacity=s["fillOpacity"].toDouble();
                if(s.contains("fillRgba")&&!s["fillRgba"].isNull()){if(!color(s["fillRgba"]))return fail(QCoreApplication::translate("Scalar", "Cor de preenchimento inválida."));shape.fillRgba=std::uint32_t(s["fillRgba"].toDouble());}
                if(shape.radiusX<=0||shape.radiusY<=0||shape.radiusX>5000||shape.radiusY>5000||shape.fillOpacity<0||shape.fillOpacity>1)return fail(QCoreApplication::translate("Scalar", "Forma fora dos limites."));
                const auto v=s["vertices"].toArray();const int expected=shape.kind==ShapeKind::Line?2:shape.kind==ShapeKind::Triangle?3:(shape.kind==ShapeKind::Rectangle||shape.kind==ShapeKind::Square||shape.kind==ShapeKind::RightAngle)?4:0;
                if((shape.kind==ShapeKind::Polygon||shape.kind==ShapeKind::CircularArc||shape.kind==ShapeKind::CircularSector)?(v.size()<3||v.size()>2048):(v.size()!=expected))return fail(QCoreApplication::translate("Scalar", "Vértices inválidos."));
                for(const auto& vertex:v){const auto a=vertex.toArray();if(a.size()!=2||!finite(a[0])||!finite(a[1])||std::abs(a[0].toDouble())>1e6||std::abs(a[1].toDouble())>1e6)return fail(QCoreApplication::translate("Scalar", "Vértice inválido."));shape.vertices.push_back({a[0].toDouble(),a[1].toDouble()});}
                if(shape.kind==ShapeKind::Circle&&std::abs(shape.radiusX-shape.radiusY)>1e-6)return fail(QCoreApplication::translate("Scalar", "Círculo inválido."));
                shape.erasedRegions=std::move(stroke.erasedRegions);shape.eraseMask=mask;
                page.shapes.push_back(std::move(shape));continue;
            }
            if(!s["samples"].isArray())return fail(QCoreApplication::translate("Scalar", "Traço inválido."));
            const auto samples=s["samples"].toArray(); if(samples.isEmpty()) return fail(QCoreApplication::translate("Scalar", "Traço vazio."));
            stroke.samples.reserve(samples.size());
            for(const auto& sample:samples) {
                if(!sample.isArray())return fail(QCoreApplication::translate("Scalar", "Amostra inválida.")); const auto a=sample.toArray();
                if(a.size()!=9)return fail(QCoreApplication::translate("Scalar", "Amostra incompleta.")); for(const auto& n:a)if(!finite(n))return fail(QCoreApplication::translate("Scalar", "Amostra não numérica."));
                if(std::abs(a[0].toDouble())>1e6||std::abs(a[1].toDouble())>1e6||a[2].toDouble()<0||a[2].toDouble()>1||a[6].toDouble()<0||a[6].toDouble()>9007199254740991.0||a[7].toDouble()<0||a[7].toDouble()>4294967295.0||a[8].toInt(-1)<0||a[8].toInt(-1)>2) return fail(QCoreApplication::translate("Scalar", "Amostra fora dos limites."));
                stroke.samples.push_back({{a[0].toDouble(),a[1].toDouble()},a[2].toDouble(),a[3].toDouble(),a[4].toDouble(),a[5].toDouble(),std::uint64_t(a[6].toDouble()),std::uint32_t(a[7].toDouble()),DeviceType(a[8].toInt())});
            }
            stroke.eraseMask=mask;if(s["type"]=="erasedStroke")page.erasedInk.push_back(std::move(stroke));else page.strokes.push_back(std::move(stroke));
        }
        p.pages.push_back(std::move(page));
    }
    return {std::move(p),{}};
}
QByteArray ProjectStore::archive(const QByteArray& json) {
    const auto bytes=packBoard(std::span(reinterpret_cast<const std::uint8_t*>(json.constData()),std::size_t(json.size())));
    return QByteArray(reinterpret_cast<const char*>(bytes.data()),qsizetype(bytes.size()));
}
QByteArray ProjectStore::unpack(const QByteArray& zip,QString& error) {
    const auto result=inspectBoard(std::span(reinterpret_cast<const std::uint8_t*>(zip.constData()),std::size_t(zip.size())));
    error=QString::fromStdString(result.error);
    return QByteArray(reinterpret_cast<const char*>(result.json.data()),qsizetype(result.json.size()));
}
QString ProjectStore::save(const QString& path,const Project& p) {
    return saveCopies({path},p);
}
QString ProjectStore::saveCopies(const QStringList& paths,const Project& p) {
    if(paths.isEmpty())return QCoreApplication::translate("Scalar", "Nenhum destino de salvamento.");
    // Build a complete, validated archive before touching either destination.
    // Page-sized buffers avoid multiplying the whole board's memory footprint.
    QTemporaryFile staged;if(!staged.open())return staged.errorString();paged::Writer writer(staged);
    Project metadata{p.id,p.name,p.createdAt,p.updatedAt,{}};QJsonArray refs;QJsonObject assets;QSet<QString> ids;ids.insert(text(p.id));
    metadata.pageArrangement=p.pageArrangement;
    for(std::size_t index=0;index<p.pages.size();++index){
        auto resolved=resolvePage(p.pages[index]);if(!resolved)return resolved.error;auto page=std::move(resolved.project.pages.front());
        QJsonObject ref;
        if(page.pdf){const auto& pdf=*page.pdf;const auto key=text(pdf.assetId);const auto entry="assets/"+QByteArray::number(assets.size())+".pdf";
            if(!assets.contains(key)){
                if(key.isEmpty()||ids.contains(key)||!pdf.data||pdf.data->empty())return QCoreApplication::translate("Scalar", "PDF incorporado inválido.");ids.insert(key);
                auto bytes=QByteArray::fromRawData(reinterpret_cast<const char*>(pdf.data->data()),qsizetype(pdf.data->size()));
                if(!bytes.first(std::min(qsizetype(1024),bytes.size())).contains("%PDF-")||pdf.sourcePageCount<1)return QCoreApplication::translate("Scalar", "PDF incorporado inválido.");
                if(!writer.add(entry,bytes))return staged.errorString();assets.insert(key,QJsonObject{{"entry",QString::fromLatin1(entry)},{"pageCount",pdf.sourcePageCount}});
            }
            if(pdf.pageIndex<0||pdf.pageIndex>=pdf.sourcePageCount)return QCoreApplication::translate("Scalar", "Página PDF inválida.");
            const auto size=pdf.size.valid()?pdf.size:page.size;
            ref=QJsonObject{{"asset",key},{"pageIndex",pdf.pageIndex},{"widthMm",size.widthMm},{"heightMm",size.heightMm}};page.pdf.reset();
        }
        if(ids.contains(text(page.id)))return QCoreApplication::translate("Scalar", "Identificador de página duplicado.");ids.insert(text(page.id));
        Project single{p.id,p.name,p.createdAt,p.updatedAt,{std::move(page)}};
        auto error=discardErasureHistory(single);if(!error.isEmpty())return error;const auto json=serialize(single);
        {const auto validation=deserialize(json);if(!validation)return validation.error;}
        for(const auto& object:objects(single.pages.front())){const auto id=text(objectId(object));if(ids.contains(id))return QCoreApplication::translate("Scalar", "Identificador de objeto duplicado.");ids.insert(id);}
        if(!writer.add("pages/"+QByteArray::number(qulonglong(index))+".json",json))return staged.errorString();
        const auto& saved=single.pages.front();Page stub;stub.id=saved.id;stub.size=saved.size;stub.background=saved.background;stub.backgroundStyle=saved.backgroundStyle;metadata.pages.push_back(std::move(stub));refs.append(ref);
    }
    auto manifest=QJsonDocument::fromJson(serialize(metadata)).object();manifest["storage"]="scalar.paged";manifest["storageVersion"]=1;manifest["pagePdfs"]=refs;manifest["assets"]=assets;
    if(!deserialize(QJsonDocument(manifest).toJson(QJsonDocument::Compact)))return QCoreApplication::translate("Scalar", "Metadados do quadro inválidos.");
    if(!writer.add("manifest.json",QJsonDocument(manifest).toJson(QJsonDocument::Compact))||!writer.finish()||!staged.flush())return staged.errorString();
    for(const auto& path:paths){
        QSaveFile file(path);file.setDirectWriteFallback(false);
        if(!file.open(QIODevice::WriteOnly))return QCoreApplication::translate("Scalar", "Não foi possível preparar o salvamento: ")+file.errorString();
        if(!staged.seek(0))return staged.errorString();
        while(!staged.atEnd()){const auto bytes=staged.read(1024*1024);if(bytes.isEmpty())return staged.errorString();if(file.write(bytes)!=bytes.size())return file.errorString();}
        if(!file.commit())return QCoreApplication::translate("Scalar", "Não foi possível substituir o quadro salvo: ")+file.errorString();
    }
    return {};
}
LoadResult ProjectStore::resolvePage(const Page& page,bool decodeImages){
    LoadResult result;
    if(page.deferred){std::lock_guard lock(page.deferred->mutex);if(!page.deferred->cached)page.deferred->cached=page.deferred->read();result=*page.deferred->cached;}
    else result.project.pages.push_back(page);
    if(result&&decodeImages){const auto decoded=decodePageImages(result.project.pages.front());result.images=decoded.images;result.preparedImages=decoded.preparedImages;result.error=decoded.error;}
    return result;
}
LoadResult ProjectStore::materialize(const Project& project){
    LoadResult result;result.project=project;
    for(auto& page:result.project.pages){auto resolved=resolvePage(page);if(!resolved)return resolved;page=std::move(resolved.project.pages.front());result.compacted|=resolved.compacted;}
    return result;
}
namespace {
std::vector<Point> normalizedMask(const ImageObject& image){
    if(!image.eraseMask||image.corners.size()!=4||image.eraseMask->corners.size()!=4)return {};
    QPolygonF world;for(auto point:image.corners)world.append(QPointF(point.x,point.y));
    const QPolygonF unit{{0,0},{1,0},{1,1},{0,1}};QTransform transform;
    if(!QTransform::quadToQuad(world,unit,transform))return {};
    std::vector<Point> result;for(auto point:image.eraseMask->corners){const auto p=transform.map(QPointF(point.x,point.y));result.push_back({p.x(),p.y()});}return result;
}
PreparedImage prepareImage(const ImageObject& image,const QImage& bitmap){
    PreparedImage result;if(!image.eraseMask||!image.erasedRegions.empty()||bitmap.isNull())return result;
    result.maskInImage=normalizedMask(image);if(result.maskInImage.size()!=4)return {};
    const auto& savedMask=*image.eraseMask;
    const double width=length(result.maskInImage[1]-result.maskInImage[0]),height=length(result.maskInImage[3]-result.maskInImage[0]);
    const double desired=std::max({1.,savedMask.pixelWidth/std::max(1.,width*bitmap.width()),savedMask.pixelHeight/std::max(1.,height*bitmap.height())});
    const double capacity=std::max(1.,std::min(4096./std::max(bitmap.width(),bitmap.height()),std::sqrt(16777216./(double(bitmap.width())*bitmap.height()))));
    const double gain=std::min(desired,capacity);const QSize size(std::max(bitmap.width(),int(std::ceil(bitmap.width()*gain))),std::max(bitmap.height(),int(std::ceil(bitmap.height()*gain))));
    result.bitmap=(size==bitmap.size()?bitmap:bitmap.scaled(size,Qt::IgnoreAspectRatio,Qt::SmoothTransformation)).convertToFormat(QImage::Format_ARGB32_Premultiplied);QPainter painter(&result.bitmap);
    painter.setCompositionMode(QPainter::CompositionMode_DestinationOut);
    auto mask=*image.eraseMask;for(std::size_t index=0;index<4;++index){const auto p=result.maskInImage[index];mask.corners[index]={p.x*size.width(),p.y*size.height()};}
    const auto maskBitmap=mask.alpha&&mask.alpha->size()==std::size_t(mask.pixelWidth)*mask.pixelHeight?QImage(mask.alpha->data(),mask.pixelWidth,mask.pixelHeight,mask.pixelWidth,QImage::Format_Alpha8):decodeEraseMask(mask);
    paintEraseMask(painter,mask,maskBitmap);painter.end();result.source=image.png;result.mask=image.eraseMask->png;return result;
}
QString readImage(const ImageObject& image,QImage* output){
    if(!image.png||image.png->empty())return QCoreApplication::translate("Scalar", "PNG inválido.");
    auto bytes=QByteArray::fromRawData(reinterpret_cast<const char*>(image.png->data()),qsizetype(image.png->size()));QBuffer buffer(&bytes);buffer.open(QIODevice::ReadOnly);QImageReader reader(&buffer,"PNG");
    if(reader.size()!=QSize(image.pixelWidth,image.pixelHeight))return QCoreApplication::translate("Scalar", "Dimensões PNG não correspondem aos metadados.");
    if(output){*output=reader.read();if(output->isNull())return QCoreApplication::translate("Scalar", "PNG não pôde ser decodificado.");}
    return {};
}
}
bool PreparedImage::matches(const ImageObject& image) const {
    if(bitmap.isNull()||source!=image.png||!image.eraseMask||mask!=image.eraseMask->png||!image.erasedRegions.empty())return false;
    const auto current=normalizedMask(image);if(current.size()!=maskInImage.size())return false;
    for(std::size_t index=0;index<current.size();++index)if(length(current[index]-maskInImage[index])>1e-8)return false;return true;
}
PageImages ProjectStore::decodePageImages(const Page& page){
    if(page.deferred){const auto resolved=resolvePage(page);if(!resolved)return {{},resolved.error};return decodePageImages(resolved.project.pages.front());}
    PageImages result;
    for(const auto& image:page.images){QImage decoded;result.error=readImage(image,&decoded);if(!result.error.isEmpty())return result;const auto id=QString::fromStdString(image.id);result.images.insert(id,decoded);auto prepared=prepareImage(image,decoded);if(!prepared.bitmap.isNull())result.preparedImages.insert(id,std::move(prepared));}
    return result;
}
LoadResult ProjectStore::load(const QString& path,ImageLoading imageLoading) {
    QFile file(path); if(!file.open(QIODevice::ReadOnly))return {{},file.errorString()};
    const auto header=file.peek(64);
    if(header.mid(30,12)!="project.json"){
        auto reader=std::make_shared<paged::Reader>(path);auto error=reader->open();if(!error.isEmpty())return {{},error};
        const auto bytes=reader->read("manifest.json",error);if(!error.isEmpty())return {{},error};
        QJsonParseError parse;const auto document=QJsonDocument::fromJson(bytes,&parse);const auto manifest=document.object();
        if(parse.error!=QJsonParseError::NoError||manifest["storage"]!="scalar.paged"||manifest["storageVersion"]!=1||!manifest["pagePdfs"].isArray()||!manifest["assets"].isObject())return {{},QCoreApplication::translate("Scalar", "Índice do quadro inválido.")};
        auto result=deserialize(bytes);if(!result)return result;const auto refs=manifest["pagePdfs"].toArray();if(refs.size()!=qsizetype(result.project.pages.size()))return {{},QCoreApplication::translate("Scalar", "Referências de páginas inválidas.")};
        struct PdfSource {std::mutex mutex;std::shared_ptr<const std::vector<std::uint8_t>> bytes;QString error;QByteArray entry;int count=0;};
        struct Registry {std::mutex mutex;QSet<QString> ids;};auto registry=std::make_shared<Registry>();registry->ids.insert(text(result.project.id));
        for(const auto& page:result.project.pages)registry->ids.insert(text(page.id));
        QHash<QString,std::shared_ptr<PdfSource>> sources;const auto assets=manifest["assets"].toObject();
        for(auto it=assets.begin();it!=assets.end();++it){const auto asset=it.value().toObject();const auto count=asset["pageCount"].toInt(-1);const auto entry=asset["entry"].toString().toLatin1();
            if(it.key().isEmpty()||registry->ids.contains(it.key())||count<1||count!=asset["pageCount"].toDouble()||!entry.startsWith("assets/"))return {{},QCoreApplication::translate("Scalar", "Asset PDF inválido.")};
            registry->ids.insert(it.key());auto source=std::make_shared<PdfSource>();source->entry=entry;source->count=count;sources.insert(it.key(),source);
        }
        for(std::size_t index=0;index<result.project.pages.size();++index){auto& stub=result.project.pages[index];
            const auto expected=manifest["pages"].toArray()[qsizetype(index)].toObject();if(!expected["objects"].toArray().isEmpty())return {{},QCoreApplication::translate("Scalar", "Índice contém objetos fora da página.")};
            std::optional<PdfPageObject> pdf;std::shared_ptr<PdfSource> source;
            if(!refs[qsizetype(index)].isObject())return {{},QCoreApplication::translate("Scalar", "Referência PDF inválida.")};const auto ref=refs[qsizetype(index)].toObject();
            if(!ref.isEmpty()){const auto asset=ref["asset"].toString();const int pageIndex=ref["pageIndex"].toInt(-1);PageSize size{ref["widthMm"].toDouble(),ref["heightMm"].toDouble()};source=sources.value(asset);
                if(!source||pageIndex<0||pageIndex>=source->count||pageIndex!=ref["pageIndex"].toDouble()||!size.valid())return {{},QCoreApplication::translate("Scalar", "Referência PDF inválida.")};
                pdf=PdfPageObject{asset.toStdString(),{},pageIndex,source->count,size};stub.pdf=pdf;
            }
            auto deferred=std::make_shared<DeferredPage>();
            deferred->read=[reader,index,expected,pdf,source,registry]{
                QString error;const auto json=reader->read("pages/"+QByteArray::number(qulonglong(index))+".json",error);if(!error.isEmpty())return LoadResult{{},error};
                auto loaded=ProjectStore::deserialize(json);if(!loaded)return loaded;if(loaded.project.pages.size()!=1)return LoadResult{{},QCoreApplication::translate("Scalar", "Conteúdo da página inválido.")};
                auto record=QJsonDocument::fromJson(json).object()["pages"].toArray()[0].toObject();record["objects"]=QJsonArray{};
                if(record!=expected)return LoadResult{{},QCoreApplication::translate("Scalar", "Página não corresponde ao índice.")};
                if(source){std::lock_guard lock(source->mutex);if(!source->bytes&&source->error.isEmpty()){
                    const auto data=reader->read(source->entry,source->error);
                    if(source->error.isEmpty()&&!data.first(std::min(qsizetype(1024),data.size())).contains("%PDF-"))source->error=QCoreApplication::translate("Scalar", "PDF incorporado inválido.");
                    if(source->error.isEmpty())source->bytes=std::make_shared<const std::vector<std::uint8_t>>(data.begin(),data.end());
                }if(!source->error.isEmpty())return LoadResult{{},source->error};loaded.project.pages.front().pdf=pdf;loaded.project.pages.front().pdf->data=source->bytes;}
                {std::lock_guard lock(registry->mutex);for(const auto& object:objects(loaded.project.pages.front())){const auto id=text(objectId(object));if(registry->ids.contains(id))return LoadResult{{},QCoreApplication::translate("Scalar", "Identificador de objeto duplicado.")};registry->ids.insert(id);}}
                loaded.error=ProjectStore::discardErasureHistory(loaded.project);return loaded;
            };
            stub.deferred=std::move(deferred);
        }
        const auto count=imageLoading==ImageLoading::AllPages?result.project.pages.size():std::size_t(1);
        for(std::size_t index=0;index<count;++index){auto loaded=resolvePage(result.project.pages[index],true);if(!loaded)return loaded;result.project.pages[index]=std::move(loaded.project.pages.front());result.images.insert(loaded.images);result.preparedImages.insert(loaded.preparedImages);}
        return result;
    }
    const auto zip=file.readAll();if(file.error()!=QFile::NoError)return {{},file.errorString()};
    const auto payload=inspectBoard(std::span(reinterpret_cast<const std::uint8_t*>(zip.constData()),std::size_t(zip.size())));
    if(!payload)return {{},QString::fromStdString(payload.error)};
    const auto json=QByteArray::fromRawData(reinterpret_cast<const char*>(payload.json.data()),qsizetype(payload.json.size()));auto result=deserialize(json);if(!result)return result;
    result.legacyStorage=true;
    for(const auto& page:result.project.pages){result.compacted|=!page.erasedInk.empty();for(const auto& object:objectViews(page))std::visit([&](const auto* item){if constexpr(requires{item->erasedRegions;})result.compacted|=!item->erasedRegions.empty();},object);}
    if(result.compacted){result.error=discardErasureHistory(result.project);if(!result.error.isEmpty())return result;}
    for(std::size_t index=0;index<result.project.pages.size();++index)for(const auto& image:result.project.pages[index].images){
        const bool decode=imageLoading==ImageLoading::AllPages||index==0;QImage decoded;
        const auto imageError=readImage(image,decode?&decoded:nullptr);if(!imageError.isEmpty())return {{},imageError};
        if(decode){const auto id=QString::fromStdString(image.id);result.images.insert(id,decoded);auto prepared=prepareImage(image,decoded);if(!prepared.bitmap.isNull())result.preparedImages.insert(id,std::move(prepared));}
    }return result;
}
}
