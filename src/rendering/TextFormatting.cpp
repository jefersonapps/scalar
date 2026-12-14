#include "TextFormatting.h"
#include "CodeHighlighting.h"
#include <QQuickTextDocument>
#include <QTextDocument>
#include <QTextCursor>
#include <QTextBlock>
#include <QTextFragment>
#include <QSyntaxHighlighter>
#include <QFontDatabase>
#include <QPointer>
#include <algorithm>
#include <cmath>
namespace scalar {
namespace {
class MathSourceHighlighter final : public QSyntaxHighlighter {
public:
    explicit MathSourceHighlighter(QTextDocument* doc,QObject* editor):QSyntaxHighlighter(doc),editor_(editor){
        setObjectName("scalarMathSourceHighlighter");
        if(editor&&editor->metaObject()->indexOfSignal("latexEnabledChanged()")>=0)
            QObject::connect(editor,SIGNAL(latexEnabledChanged()),this,SLOT(rehighlight()));
        if(editor&&editor->metaObject()->indexOfSignal("syntaxBackgroundChanged()")>=0)
            QObject::connect(editor,SIGNAL(syntaxBackgroundChanged()),this,SLOT(rehighlight()));
        format_.setFontFamilies({QFontDatabase::systemFont(QFontDatabase::FixedFont).family()});
        format_.setFontStyleHint(QFont::Monospace);format_.setFontFixedPitch(true);format_.setFontItalic(false);
    }
protected:
    void highlightBlock(const QString& text) override {
        const auto code=highlightCodeLine(text,CodeState::decode(previousBlockState()));
        if(code.code){
            const auto background=editor_?editor_->property("syntaxBackground").value<QColor>():QColor{};
            const bool dark=!background.isValid()||background.lightnessF()<.5;
            for(const auto& span:code.spans)setFormat(span.start,span.length,codeFormat(span.token,dark));
            setCurrentBlockState(code.next.encoded());return;
        }
        if(editor_&&editor_->property("latexEnabled").isValid()&&!editor_->property("latexEnabled").toBool()){setCurrentBlockState(0);return;}
        int delimiter=std::max(0,previousBlockState()),start=delimiter?0:-1;
        for(int i=0;i<text.size();++i){
            if(delimiter&&text[i]=='%')break;
            if(text[i]=='\\'){++i;continue;}
            if(text[i]!='$')continue;
            const bool doubled=i+1<text.size()&&text[i+1]=='$';
            if(!delimiter){delimiter=doubled?2:1;start=i;i+=delimiter-1;}
            else if(delimiter==1||doubled){highlightMath(text,start,i+delimiter);i+=delimiter-1;delimiter=0;start=-1;}
        }
        if(delimiter)highlightMath(text,start,text.size());
        setCurrentBlockState(delimiter);
    }
private:
    void highlightMath(const QString& text,int start,int end){
        setFormat(start,end-start,format_);
        const auto background=editor_?editor_->property("syntaxBackground").value<QColor>():QColor{};
        const bool dark=!background.isValid()||background.lightnessF()<.5;
        const QColor command(dark?"#93c5fd":"#1d4ed8"),symbol(dark?"#c4b5fd":"#6d28d9"),number(dark?"#fcd34d":"#92400e"),comment(dark?"#94a3b8":"#64748b");
        const auto paint=[&](int offset,int length,const QColor& color){auto token=format_;token.setForeground(color);setFormat(offset,length,token);};
        // A linear scan of changed blocks; no LaTeX rendering or parsing runtime.
        for(int i=start;i<end;++i){
            const auto c=text[i];
            if(c=='%'){paint(i,end-i,comment);break;}
            if(c=='\\'){
                const int begin=i++;
                if(i<end&&text[i].isLetter()){while(i<end&&text[i].isLetter())++i;}
                else if(i<end)++i;
                paint(begin,i-begin,command);--i;
            }else if(c.isDigit()||(c=='.'&&i+1<end&&text[i+1].isDigit())){
                const int begin=i;while(i+1<end&&(text[i+1].isDigit()||text[i+1]=='.'))++i;
                paint(begin,i-begin+1,number);
            }else if(QStringView(u"${}[]()_^&=+-*/<>|").contains(c))paint(i,1,symbol);
        }
    }
    QTextCharFormat format_;
    QPointer<QObject> editor_;
};
QTextDocument* document(QObject* wrapper){auto* quick=qobject_cast<QQuickTextDocument*>(wrapper);return quick?quick->textDocument():nullptr;}
QTextCursor range(QTextDocument* doc,int start,int end){
    QTextCursor cursor(doc);const int limit=std::max(0,doc->characterCount()-1);
    cursor.setPosition(std::clamp(start,0,limit));cursor.setPosition(std::clamp(end,0,limit),QTextCursor::KeepAnchor);return cursor;
}
}
static constexpr int sizeInPoints=QTextFormat::UserProperty+1;
static void applySize(QTextCharFormat& format,double points){
    format.setProperty(QTextFormat::FontPixelSize,qRound(points*96./72));
    format.setProperty(sizeInPoints,points);
}
void formatTextMetric(QObject* wrapper,int start,int end,const QString& key,double value){
    auto* doc=document(wrapper);
    if(!doc || !std::isfinite(value))return;
    if(key=="fontSizePt" && value>=6 && value<=144){
        QTextCharFormat format;
        applySize(format,value);
        range(doc,start,end).mergeCharFormat(format);
    }else if(key=="lineSpacing" && value>=.5 && value<=3){
        QTextBlockFormat format;
        format.setLineHeight(value*100,QTextBlockFormat::ProportionalHeight);
        range(doc,start,std::max(start,end-1)).mergeBlockFormat(format);
    }
}
QVariantMap textEmphasis(QObject* wrapper,int start,int end){
    auto* doc=document(wrapper);if(!doc)return {};
    const auto cursor=range(doc,start,end);bool bold=true,italic=true;
    for(int position=cursor.selectionStart();position<std::max(cursor.selectionEnd(),cursor.selectionStart()+1);++position){
        auto character=range(doc,position,position+1);const auto font=character.charFormat().font().resolve(doc->defaultFont());
        bold&=font.bold();italic&=font.italic();
    }
    const auto color=range(doc,cursor.selectionStart(),cursor.selectionStart()+1).charFormat().foreground();
    const auto first=range(doc,cursor.selectionStart(),cursor.selectionStart()+1);
    return {{"bold",bold},{"italic",italic},{"color",color.style()==Qt::NoBrush?QString{}:color.color().name(QColor::HexArgb)},
            {"fontSizePt",first.charFormat().doubleProperty(sizeInPoints)},
            {"lineSpacing",range(doc,start,start).blockFormat().lineHeight()/100.}};
}
void formatTextSelection(QObject* wrapper,int start,int end,bool bold,bool enabled){
    auto* doc=document(wrapper);if(!doc||start==end)return;
    auto cursor=range(doc,start,end);QTextCharFormat format;
    if(bold)format.setFontWeight(enabled?QFont::Bold:QFont::Normal);else format.setFontItalic(enabled);
    cursor.mergeCharFormat(format);
}
void colorTextSelection(QObject* wrapper,int start,int end,const QColor& color){
    auto* doc=document(wrapper);if(!doc||!color.isValid())return;
    auto cursor=range(doc,start,end);QTextCharFormat format;format.setForeground(color);cursor.mergeCharFormat(format);
}
QVariantList textFormats(QObject* wrapper,bool defaultBold,bool defaultItalic){
    QVariantList result;auto* doc=document(wrapper);if(!doc)return result;
    for(auto block=doc->begin();block.isValid();block=block.next())for(auto it=block.begin();!it.atEnd();++it){
        const auto fragment=it.fragment();if(!fragment.isValid())continue;
        const auto font=fragment.charFormat().font().resolve(doc->defaultFont());
        const auto brush=fragment.charFormat().foreground();const bool colored=brush.style()!=Qt::NoBrush;
        const auto size=fragment.charFormat().doubleProperty(sizeInPoints);
        if(font.bold()==defaultBold&&font.italic()==defaultItalic&&!colored&&!size)continue;
        QVariantMap span{{"start",fragment.position()},{"length",fragment.length()},{"bold",font.bold()},{"italic",font.italic()}};
        if(colored)span.insert("color",brush.color().name(QColor::HexArgb));
        if(size)span.insert("fontSizePt",size);
        if(!result.isEmpty()){
            auto previous=result.back().toMap();
            if(previous["start"].toInt()+previous["length"].toInt()==fragment.position()&&previous["bold"]==span["bold"]&&previous["italic"]==span["italic"]&&previous.value("color")==span.value("color")&&previous.value("fontSizePt")==span.value("fontSizePt")){
                previous["length"]=previous["length"].toInt()+fragment.length();result.back()=previous;continue;
            }
        }
        result.append(span);
    }
    return result;
}
void setTextLineSpacing(QObject* wrapper,double value){
    auto* doc=document(wrapper);if(!doc||!std::isfinite(value))return;
    auto cursor=range(doc,0,doc->characterCount()-1);QTextBlockFormat format;
    format.setLineHeight(std::clamp(value,.5,3.)*100,QTextBlockFormat::ProportionalHeight);cursor.mergeBlockFormat(format);
}
namespace {
Qt::Alignment paragraphAlignment(int value){return value==1?Qt::AlignHCenter:value==2?Qt::AlignRight:value==3?Qt::AlignJustify:Qt::AlignLeft;}
}
void alignTextSelection(QObject* wrapper,int start,int end,int alignment){
    auto* doc=document(wrapper);if(!doc||alignment<0||alignment>3)return;
    // A selection ending exactly at the next paragraph does not include it.
    auto cursor=range(doc,std::min(start,end),start==end?end:std::max(start,end)-1);
    QTextBlockFormat format;format.setAlignment(paragraphAlignment(alignment));cursor.mergeBlockFormat(format);
}
int textAlignment(QObject* wrapper,int position){
    auto* doc=document(wrapper);if(!doc)return 0;
    const auto alignment=range(doc,position,position).blockFormat().alignment();
    return alignment.testFlag(Qt::AlignJustify)?3:alignment.testFlag(Qt::AlignHCenter)?1:alignment.testFlag(Qt::AlignRight)?2:0;
}
QVariantList textParagraphs(QObject* wrapper){
    QVariantList result;auto* doc=document(wrapper);if(!doc)return result;
    for(auto block=doc->begin();block.isValid();block=block.next())
        result.append(QVariantMap{{"start",block.position()},{"alignment",textAlignment(wrapper,block.position())},
                                 {"lineSpacing",block.blockFormat().lineHeight()/100.}});
    return result;
}
void restoreTextParagraphs(QObject* wrapper,int alignment,const QVariantList& paragraphs){
    auto* doc=document(wrapper);if(!doc)return;
    auto cursor=range(doc,0,doc->characterCount()-1);QTextBlockFormat format;format.setAlignment(paragraphAlignment(alignment));cursor.mergeBlockFormat(format);
    for(const auto& value:paragraphs){
        const auto p=value.toMap();
        const auto start=p["start"].toInt();
        alignTextSelection(wrapper,start,start,p["alignment"].toInt());
        if(p["lineSpacing"].toDouble()>0)formatTextMetric(wrapper,start,start,"lineSpacing",p["lineSpacing"].toDouble());
    }
}
void restoreTextFormats(QObject* wrapper,const QVariantList& formats){
    auto* doc=document(wrapper);if(!doc)return;
    auto all=range(doc,0,doc->characterCount()-1);all.setCharFormat(QTextCharFormat{});
    for(const auto& value:formats){const auto span=value.toMap();auto cursor=range(doc,span["start"].toInt(),span["start"].toInt()+span["length"].toInt());
        QTextCharFormat format;format.setFontWeight(span["bold"].toBool()?QFont::Bold:QFont::Normal);format.setFontItalic(span["italic"].toBool());
        if(span.contains("fontSizePt"))applySize(format,span["fontSizePt"].toDouble());
        if(span.contains("color"))format.setForeground(QColor(span["color"].toString()));cursor.mergeCharFormat(format);
    }
    // Additional layout formats affect editing only, leaving saved source and
    // emphasis spans intact. Qt updates changed blocks as the user types.
    auto* highlighter=doc->findChild<QSyntaxHighlighter*>("scalarMathSourceHighlighter");
    if(!highlighter)highlighter=new MathSourceHighlighter(doc,wrapper->parent());
    highlighter->rehighlight();
}
}
