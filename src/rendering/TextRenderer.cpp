#include <QCoreApplication>
#include "TextRenderer.h"
#include "CodeHighlighting.h"
#include "geometry/Geometry.h"
#include <tuple>
#include "math/MathRenderer.h"
#include "MathMesh.h"
#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QRegularExpression>
#include <QXmlStreamReader>
#include <QTextBoundaryFinder>
#include <QTextDocument>
#include <QTextCursor>
#include <QTextBlock>
#include <memory>
#include <QFontDatabase>
static void initializeTextFontResources(){Q_INIT_RESOURCE(text_fonts);}
namespace scalar {
namespace { QString latexFontFamily; }
void registerTextFonts(){
    static const bool registered=[]{
        initializeTextFontResources();
        for(const auto* name:{"Regular","Italic","Bold"})QFontDatabase::addApplicationFont(QString(":/assets/fonts/LobsterTwo-%1.otf").arg(name));
        for(const auto* style:{"regular","italic","bold","bolditalic"}){
            const auto id=QFontDatabase::addApplicationFont(QString(":/assets/fonts/lmroman10-%1.otf").arg(style));
            if(latexFontFamily.isEmpty()&&id>=0)latexFontFamily=QFontDatabase::applicationFontFamilies(id).value(0);
        }
        return true;
    }();
    (void)registered;
}
QString latexTextFont(){registerTextFonts();return latexFontFamily;}
QFont documentFont(const QString& family,int pixelSize,bool bold,bool italic){
    QFont result(family);
    result.setPixelSize(std::max(1,pixelSize));result.setBold(bold);result.setItalic(italic);
#ifdef Q_OS_LINUX
    // Qt 6's fontconfig fallback can dereference an invalid charset for some
    // installed fonts. Keep explicitly chosen fonts on their own glyph engine.
    result.setStyleStrategy(QFont::NoFontMerging);
#endif
    return result;
}
namespace {
constexpr double baseScale=96./25.4;
TextParagraph paragraphAt(const TextObject& t,std::size_t paragraphStart){
    const auto it=std::lower_bound(t.paragraphs.begin(),t.paragraphs.end(),paragraphStart,[](const TextParagraph& p,std::size_t start){return p.start<start;});
    TextParagraph result{paragraphStart,t.alignment,t.lineSpacing};
    if(it!=t.paragraphs.end() && it->start==paragraphStart){
        result.alignment=it->alignment;
        if(it->lineSpacing)result.lineSpacing=it->lineSpacing;
    }
    return result;
}
Qt::Alignment qtAlignment(int value){return value==1?Qt::AlignHCenter:value==2?Qt::AlignRight:value==3?Qt::AlignJustify:Qt::AlignLeft;}
QColor textColor(const TextObject& t){const auto c=t.style.rgba;return QColor((c>>24)&255,(c>>16)&255,(c>>8)&255,c&255);}
QFont font(const TextObject& t,double scale){return documentFont(QString::fromStdString(t.fontFamily),int(std::round(t.fontSizePt*25.4/72*scale)),t.bold,t.italic);}
bool darkCode(const TextObject& t,const QColor& background){return background.isValid()?background.lightnessF()<.5:textColor(t).lightnessF()>.5;}
// Use the same paragraph shaping and wrapping engine as the inline TextArea.
std::unique_ptr<QTextDocument> plainDocument(const TextObject& t,const QColor& background={}){
    auto doc=std::make_unique<QTextDocument>();
    doc->setDocumentMargin(2);
    doc->setDefaultFont(font(t,baseScale));
    auto option=doc->defaultTextOption();
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    option.setUseDesignMetrics(true);
    option.setAlignment(t.alignment==1?Qt::AlignHCenter:t.alignment==2?Qt::AlignRight:t.alignment==3?Qt::AlignJustify:Qt::AlignLeft);
    doc->setDefaultTextOption(option);
    doc->setPlainText(QString::fromStdString(t.source));
    QTextCursor cursor(doc.get());cursor.select(QTextCursor::Document);

    for(auto paragraph=doc->begin();paragraph.isValid();paragraph=paragraph.next()){
        const auto style=paragraphAt(t,paragraph.position());
        QTextCursor c(paragraph);
        QTextBlockFormat format;
        format.setAlignment(qtAlignment(style.alignment));
        format.setLineHeight(style.lineSpacing*100,QTextBlockFormat::ProportionalHeight);
        c.mergeBlockFormat(format);
    }
    QTextCharFormat base;base.setForeground(textColor(t));cursor.mergeCharFormat(base);
    const int limit=doc->characterCount()-1;
    for(const auto& f:t.formats){
        cursor.setPosition(int(std::min<std::size_t>(f.start,limit)));
        cursor.setPosition(int(std::min<std::size_t>(f.start+f.length,limit)),QTextCursor::KeepAnchor);
        QTextCharFormat format;format.setFontWeight(f.bold?QFont::Bold:QFont::Normal);format.setFontItalic(f.italic);
        if(f.fontSizePt)format.setProperty(QTextFormat::FontPixelSize,qRound(f.fontSizePt*96./72));
        if(f.rgba){const auto c=*f.rgba;format.setForeground(QColor((c>>24)&255,(c>>16)&255,(c>>8)&255,c&255));}
        cursor.mergeCharFormat(format);
    }
    for(const auto& span:codeSpans(QString::fromStdString(t.source))){
        cursor.setPosition(span.start);cursor.setPosition(span.start+span.length,QTextCursor::KeepAnchor);
        cursor.mergeCharFormat(codeFormat(span.token,darkCode(t,background)));
    }
    const auto fences=codeFenceRanges(QString::fromStdString(t.source));
    for(auto fence=fences.rbegin();fence!=fences.rend();++fence){
        cursor.setPosition(fence->start);cursor.setPosition(fence->start+fence->length,QTextCursor::KeepAnchor);cursor.removeSelectedText();
    }
    doc->setTextWidth(t.boxWidthMm>0?std::max(5.,t.boxWidthMm*baseScale):80*baseScale);
    if(t.boxWidthMm<=0)doc->setTextWidth(doc->idealWidth());
    return doc;
}
QSizeF plainSize(QTextDocument& doc,const TextObject& t){
    auto size=doc.size();
    // QTextDocument quantizes layout coordinates to 1/64 px; retain the exact
    // box width so repeated resizing/editing never accumulates that rounding.
    if(t.boxWidthMm>0)size.setWidth(t.boxWidthMm*baseScale);
    size.setHeight(std::max(size.height(),t.boxHeightMm*baseScale));return size;
}
// MathJax's viewBox origin encodes the distance from the top to the baseline.
double mathAscent(const MathFragment& math,double em){
    QXmlStreamReader xml(QString::fromStdString(math.svg));
    while(!xml.atEnd()){xml.readNext();if(xml.isStartElement()){
        const auto box=xml.attributes().value("viewBox").toString().split(QRegularExpression("[\\s,]+"),Qt::SkipEmptyParts);
        if(box.size()==4)return -box[1].toDouble()*em/1000;
        break;
    }}
    return math.heightEm*em;
}
QImage svgBitmap(const std::string& svg,QSize size,QColor color){
    const auto mesh=svgMathMesh(svg);if(!mesh.error.isEmpty())return {};
    QXmlStreamReader xml(QString::fromStdString(svg));double width=1,height=1;
    while(!xml.atEnd()){xml.readNext();if(xml.isStartElement()){const auto box=xml.attributes().value("viewBox").toString().split(QRegularExpression("[\\s,]+"),Qt::SkipEmptyParts);if(box.size()==4){width=box[2].toDouble()/1000;height=box[3].toDouble()/1000;}break;}}
    if(width<=0||height<=0)return {};
    QImage image(size,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);QPainter painter(&image);painter.setRenderHint(QPainter::Antialiasing);painter.scale(size.width()/width,size.height()/height);
    QPainterPath triangles;triangles.setFillRule(Qt::WindingFill);
    for(std::size_t i=0;i+2<mesh.vertices.size();i+=3){const auto a=mesh.vertices[i],b=mesh.vertices[i+1],c=mesh.vertices[i+2];triangles.moveTo(a.x,a.y);triangles.lineTo(b.x,b.y);triangles.lineTo(c.x,c.y);triangles.closeSubpath();}
    painter.fillPath(triangles,color);return image;
}
QFont runFont(QFont base,bool bold,bool italic,bool monospace,int pixels){
    base.setPixelSize(pixels);
    base.setBold(bold);base.setItalic(italic);
    if(monospace){base.setFamilies({QFontDatabase::systemFont(QFontDatabase::FixedFont).family()});base.setStyleHint(QFont::Monospace);base.setFixedPitch(true);base.setItalic(false);}
    return base;
}
struct Run {QString text;const MathFragment* math=nullptr;double x=0,y=0,width=0,height=0;bool bold=false,italic=false;std::uint32_t rgba=0;bool monospace=false;int pixels=0;};
struct Layout {std::vector<Run> runs;double width=0,height=0;};
Layout layout(const TextObject& t,const QColor& background={}){
    const auto f=font(t,baseScale);const QFontMetricsF metrics(f);const double lineHeight=metrics.height(),maxWidth=t.boxWidthMm>0?std::max(1.,t.boxWidthMm*baseScale-4):std::max(120.,80*baseScale);
    Layout out;double x=0,y=0,h=lineHeight;std::size_t start=0;
    struct CodeInk {int start,length;std::uint32_t rgba;};
    std::vector<CodeInk> code;
    for(const auto& span:codeSpans(QString::fromStdString(t.source))){
        const auto color=codeFormat(span.token,darkCode(t,background)).foreground().color();
        code.push_back({span.start,span.length,(std::uint32_t(color.red())<<24)|(std::uint32_t(color.green())<<16)|(std::uint32_t(color.blue())<<8)|255});
    }
    std::size_t lineStart=0;
    auto paragraph=paragraphAt(t,0);
    int alignment=paragraph.alignment;
    std::vector<std::tuple<std::size_t,std::size_t,double,bool,int>> lines;
    auto finishLine=[&](bool wrapped=false){
        double ascent=0,descent=0;
        for(std::size_t i=lineStart;i<out.runs.size();++i){const auto& run=out.runs[i];
            const auto rf=runFont(f,run.bold,run.italic,run.monospace,run.pixels);const QFontMetricsF rm(rf);
            const auto a=run.math?mathAscent(*run.math,run.pixels):rm.ascent();
            ascent=std::max(ascent,a);descent=std::max(descent,run.math?run.height-a:rm.descent());
        }
        for(std::size_t i=lineStart;i<out.runs.size();++i){auto& run=out.runs[i];
            const auto rf=runFont(f,run.bold,run.italic,run.monospace,run.pixels);
            run.y+=ascent-(run.math?mathAscent(*run.math,run.pixels):QFontMetricsF(rf).ascent());
        }
        if(alignment==3){
            auto end=out.runs.size();
            while(end>lineStart&&!out.runs[end-1].math&&out.runs[end-1].text.trimmed().isEmpty())--end;
            if(end>lineStart)x=out.runs[end-1].x+out.runs[end-1].width;
        }
        lines.emplace_back(lineStart,out.runs.size(),x,wrapped,alignment);
        h=lineStart==out.runs.size()?lineHeight:ascent+descent;lineStart=out.runs.size();
    };
    auto newline=[&](bool wrapped=false){finishLine(wrapped);out.width=std::max(out.width,x);x=0;y+=h*paragraph.lineSpacing;h=lineHeight;};
    auto add=[&](QString word,const MathFragment* math,bool bold,bool italic,std::uint32_t rgba,bool monospace,int pixels){
        const double em=pixels;
        const QFontMetricsF runMetrics(runFont(f,bold,italic,monospace,pixels));
        const double w=math?math->widthEm*em:runMetrics.horizontalAdvance(word),height=math?math->heightEm*em:runMetrics.height();
        if(math&&math->display&&x>0)newline();
        if(x>0&&x+w>maxWidth&&!(alignment==3&&!math&&word.trimmed().isEmpty()))newline(!(math&&math->display));
        out.runs.push_back({word,math,x,y,w,height,bold,italic,rgba,monospace,pixels});x+=w;h=std::max(h,height);
        if(math&&math->display)newline();
    };
    auto wordRun=[&](const QString& word,bool bold,bool italic,std::uint32_t rgba,bool monospace,int pixels){
        const QFontMetricsF runMetrics(runFont(f,bold,italic,monospace,pixels));
        if(t.boxWidthMm<=0||runMetrics.horizontalAdvance(word)<=maxWidth){add(word,nullptr,bold,italic,rgba,monospace,pixels);return;}
        // Wrap long words at grapheme boundaries, preserving accents and emoji.
        QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme,word);QString chunk;int start=0;
        for(int end=finder.toNextBoundary();end>=0;end=finder.toNextBoundary()){
            const auto grapheme=word.mid(start,end-start);start=end;
            if(!chunk.isEmpty()&&runMetrics.horizontalAdvance(chunk+grapheme)>maxWidth){add(chunk,nullptr,bold,italic,rgba,monospace,pixels);chunk.clear();}
            chunk+=grapheme;
        }
        if(!chunk.isEmpty())add(chunk,nullptr,bold,italic,rgba,monospace,pixels);
    };
    auto styleAt=[&](std::size_t position){
        auto style=std::tuple{t.bold,t.italic,t.style.rgba,false,f.pixelSize()};
        const auto it=std::upper_bound(t.formats.begin(),t.formats.end(),position,[](std::size_t p,const TextFormat& f){return p<f.start;});
        if(it!=t.formats.begin()){const auto& format=*std::prev(it);if(position<format.start+format.length)style={format.bold,format.italic,format.rgba.value_or(t.style.rgba),false,format.fontSizePt?qRound(format.fontSizePt*96./72):f.pixelSize()};}
        const auto ink=std::upper_bound(code.begin(),code.end(),position,[](std::size_t p,const CodeInk& span){return p<std::size_t(span.start);});
        if(ink!=code.begin()){const auto& span=*std::prev(ink);if(position<std::size_t(span.start+span.length)){std::get<2>(style)=span.rgba;std::get<3>(style)=true;}}
        return style;
    };
    auto styledWord=[&](const QString& word,std::size_t position){
        for(qsizetype first=0;first<word.size();){auto last=first+1;const auto style=styleAt(position+first);
            while(last<word.size()&&styleAt(position+last)==style)++last;
            wordRun(word.mid(first,last-first),std::get<0>(style),std::get<1>(style),std::get<2>(style),std::get<3>(style),std::get<4>(style));first=last;
        }
    };
    const bool hasJustified=t.alignment==3||std::any_of(t.paragraphs.begin(),t.paragraphs.end(),[](const TextParagraph& p){return p.alignment==3;});
    auto plain=[&](std::string value,std::size_t byteStart){const auto text=QString::fromStdString(value);const auto pieces=text.split(QRegularExpression(hasJustified?"(?<=\\s)|(?=\\s)":"(?<=\\s)|(?=\\n)"));
        std::size_t position=QString::fromStdString(t.source.substr(0,byteStart)).size();
        for(const auto& word:pieces){if(word.contains('\n')){auto parts=word.split('\n');for(int i=0;i<parts.size();++i){if(!parts[i].isEmpty())styledWord(parts[i],position);position+=parts[i].size();if(i+1<parts.size()){newline();++position;paragraph=paragraphAt(t,position);alignment=paragraph.alignment;}}}else if(!word.isEmpty()){styledWord(word,position);position+=word.size();}}
    };
    const auto source=QString::fromStdString(t.source);
    std::vector<std::pair<std::size_t,std::size_t>> fences;
    for(const auto& fence:codeFenceRanges(source))fences.emplace_back(source.left(fence.start).toUtf8().size(),source.left(fence.start+fence.length).toUtf8().size());
    const auto visiblePlain=[&](std::size_t first,std::size_t end){
        for(const auto& fence:fences){
            if(fence.second<=first)continue;if(fence.first>=end)break;
            if(fence.first>first)plain(t.source.substr(first,fence.first-first),first);
            first=std::min(end,fence.second);
        }
        if(first<end)plain(t.source.substr(first,end-first),first);
    };
    for(const auto& m:t.math){visiblePlain(start,m.start);const auto style=styleAt(QString::fromStdString(t.source.substr(0,m.start+(m.display?2:1))).size());add({},&m,t.bold,t.italic,std::get<2>(style),false,std::get<4>(style));start=m.start+m.length;}visiblePlain(start,t.source.size());
    finishLine();
    out.width=std::max(1.,std::max(out.width,x));out.height=std::max(lineHeight,y+h);
    if(t.boxWidthMm>0)out.width=std::max(out.width,t.boxWidthMm*baseScale-4);
    if(t.boxHeightMm>0)out.height=std::max(out.height,t.boxHeightMm*baseScale-4);
    for(const auto& [first,last,right,wrapped,lineAlignment]:lines){
        if(lineAlignment==1||lineAlignment==2){
            for(auto i=first;i<last;++i)out.runs[i].x+=(out.width-right)*(lineAlignment==1?.5:1.);
        }else if(lineAlignment==3&&wrapped){
            // Stretch only inter-word spaces on automatically wrapped lines.
            // Paragraph endings and display equations retain their natural spacing.
            auto begin=first,end=last;
            const auto space=[&](std::size_t i){return !out.runs[i].math&&out.runs[i].text.trimmed().isEmpty();};
            while(begin<end&&space(begin))++begin;
            while(end>begin&&space(end-1))--end;
            std::size_t gaps=0;
            for(auto i=begin;i<end;++i)if(space(i))++gaps;
            if(!gaps)continue;
            const auto& tail=out.runs[end-1];
            const double extra=std::max(0.,maxWidth-tail.x-tail.width)/gaps;
            double shift=0;
            for(auto i=begin;i<end;++i){out.runs[i].x+=shift;if(space(i))shift+=extra;}
        }
    }
    return out;
}
}
bool svgRenderingAvailable(){return true;}
QString paintVectorText(QPainter& painter,const TextObject& t,const QColor& background){
    if(t.math.empty()){
        auto doc=plainDocument(t,background);painter.save();painter.scale(1/baseScale,1/baseScale);doc->drawContents(&painter);painter.restore();return {};
    }
    const auto l=layout(t,background);
    painter.save();painter.scale(1/baseScale,1/baseScale);painter.translate(2,2);painter.setFont(font(t,baseScale));painter.setPen(textColor(t));
    for(const auto& run:l.runs){
        const auto c=run.rgba;const QColor color((c>>24)&255,(c>>16)&255,(c>>8)&255,c&255);painter.setPen(color);
        if(!run.math){const auto rf=runFont(font(t,baseScale),run.bold,run.italic,run.monospace,run.pixels);painter.setFont(rf);painter.drawText(QPointF(run.x,run.y+QFontMetricsF(rf).ascent()),run.text);continue;}
        const double em=run.pixels;
        const auto mesh=svgMathMesh(run.math->svg);if(!mesh.error.isEmpty()){painter.restore();return mesh.error;}
        QPainterPath path;path.setFillRule(Qt::WindingFill);
        for(std::size_t i=0;i+2<mesh.vertices.size();i+=3){const auto a=mesh.vertices[i],b=mesh.vertices[i+1],c=mesh.vertices[i+2];path.moveTo(run.x+a.x*em,run.y+a.y*em);path.lineTo(run.x+b.x*em,run.y+b.y*em);path.lineTo(run.x+c.x*em,run.y+c.y*em);path.closeSubpath();}
        painter.fillPath(path,color);
    }
    painter.restore();return {};
}
static QImage renderBitmap(const TextObject& t,double scale,bool includeMath,const QColor& background={}){
    if(t.math.empty()){
        auto doc=plainDocument(t,background);const auto size=plainSize(*doc,t);
        const double ratio=std::min(scale/baseScale,4096./std::max(size.width(),size.height()));
        QImage image(std::max(1,int(std::ceil(size.width()*ratio))),std::max(1,int(std::ceil(size.height()*ratio))),QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
        QPainter painter(&image);painter.setRenderHint(QPainter::TextAntialiasing);painter.scale(ratio,ratio);doc->drawContents(&painter);return image;
    }
    const auto l=layout(t,background);const double ratio=std::min(scale/baseScale,4096./std::max(l.width+4,l.height+4));
    QImage image(std::max(1,int(std::ceil((l.width+4)*ratio))),std::max(1,int(std::ceil((l.height+4)*ratio))),QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
    QPainter p(&image);p.setRenderHint(QPainter::Antialiasing);p.setRenderHint(QPainter::TextAntialiasing);p.setRenderHint(QPainter::SmoothPixmapTransform);p.scale(ratio,ratio);p.translate(2,2);p.setFont(font(t,baseScale));p.setPen(textColor(t));
    for(const auto& run:l.runs){const auto c=run.rgba;const QColor color((c>>24)&255,(c>>16)&255,(c>>8)&255,c&255);p.setPen(color);if(run.math){if(!includeMath)continue;const auto bitmap=svgBitmap(run.math->svg,QSize(std::max(1,int(run.width*ratio)),std::max(1,int(run.height*ratio))),color);p.drawImage(QRectF(run.x,run.y,run.width,run.height),bitmap);}else {const auto rf=runFont(font(t,baseScale),run.bold,run.italic,run.monospace,run.pixels);p.setFont(rf);p.drawText(QPointF(run.x,run.y+QFontMetricsF(rf).ascent()),run.text);}}
    return image;
}
QImage textBitmap(const TextObject& t,double scale,const QColor& background){return renderBitmap(t,scale,true,background);}
QSizeF textNaturalSize(const TextObject& t){if(t.math.empty()){auto doc=plainDocument(t);return plainSize(*doc,t)/baseScale;}const auto l=layout(t);return {(l.width+4)/baseScale,(l.height+4)/baseScale};}
TextVisual textVisual(const TextObject& t,double scale,const QColor& background){
    TextVisual visual;visual.text=renderBitmap(t,scale,false,background);visual.naturalSize=textNaturalSize(t);if(t.math.empty())return visual;const auto l=layout(t,background);
    for(const auto& run:l.runs)if(run.math){const double em=run.pixels;auto mesh=svgMathMesh(run.math->svg);if(!mesh.error.isEmpty()){visual.error=mesh.error;return visual;}
        visual.mathColors.push_back({visual.math.size(),mesh.vertices.size(),run.rgba});
        for(auto p:mesh.vertices)visual.math.push_back({(run.x+2+p.x*em)/baseScale,(run.y+2+p.y*em)/baseScale});
    }return visual;
}
PreparedText prepareText(TextObject t,const QColor& background){
    auto fragments=t.latexEnabled?mathFragments(maskCodeForMath(t.source)):std::vector<MathFragment>{};
    if(!fragments.empty()&&!svgRenderingAvailable())return {t,{},QCoreApplication::translate("Scalar", "O pacote Scalar precisa de um renderizador SVG para matemática.")};
    const auto error=renderMath(fragments);if(!error.isEmpty())return {t,{},error};t.math=std::move(fragments);
    const auto size=textNaturalSize(t);const auto origin=t.corners.empty()?Point{20,20}:t.corners[0];
    const auto edge=t.corners.size()==4?t.corners[1]-origin:Point{1,0};const auto angle=std::atan2(edge.y,edge.x);
    const double w=size.width(),h=size.height();
    t.corners={origin,rotatePoint(origin+Point{w,0},origin,angle),rotatePoint(origin+Point{w,h},origin,angle),rotatePoint(origin+Point{0,h},origin,angle)};
    auto visual=textVisual(t,baseScale*2,background);return {t,visual.text,visual.error,std::move(visual.math),visual.naturalSize,std::move(visual.mathColors)};
}
}
