#include "CodeHighlighting.h"
#include <QFontDatabase>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
namespace scalar {
namespace {
enum Language { Unknown,Python,JavaScript,Java,TypeScript };
enum Mode { Normal,BlockComment,TripleSingle,TripleDouble,Template };
int language(const QString& name){
    const auto id=name.toLower();
    if(id=="python"||id=="py"||id=="python3")return Python;
    if(id=="javascript"||id=="js"||id=="jsx")return JavaScript;
    if(id=="java")return Java;
    if(id=="typescript"||id=="ts"||id=="tsx")return TypeScript;
    return Unknown;
}
const QSet<QString>& keywords(int lang){
    const auto words=[](const QString& source){const auto list=source.split(' ');return QSet<QString>(list.begin(),list.end());};
    static const QSet<QString> python=words(QStringLiteral("False None True and as assert async await break class continue def del elif else except finally for from global if import in is lambda nonlocal not or pass raise return try while with yield match case"));
    static const QSet<QString> javascript=words(QStringLiteral("async await break case catch class const continue debugger default delete do else export extends false finally for from function get if import in instanceof let new null of return set static super switch this throw true try typeof undefined var void while with yield"));
    static const QSet<QString> java=words(QStringLiteral("abstract assert boolean break byte case catch char class const continue default do double else enum extends final finally float for if implements import instanceof int interface long native new package private protected public record return short static strictfp super switch synchronized this throw throws transient try var void volatile while true false null sealed permits non-sealed"));
    static const QSet<QString> typescript=javascript|QSet<QString>{"any","as","boolean","declare","enum","implements","interface","keyof","namespace","never","number","private","protected","public","readonly","string","type","unknown"};
    return lang==Python?python:lang==Java?java:lang==TypeScript?typescript:javascript;
}
}
CodeLine highlightCodeLine(const QString& text,CodeState previous){
    static const QRegularExpression fence(QStringLiteral("^ {0,3}(`{3,})([\\w+#.-]*)[ \\t]*$"));
    const auto match=fence.match(text);
    CodeLine out;out.next=previous;
    if(match.hasMatch()&&(!previous.fence||(match.captured(2).isEmpty()&&match.capturedLength(1)>=previous.fence))){
        out.code=true;out.spans.push_back({0,int(text.size()),CodeToken::Fence});
        out.next=previous.fence?CodeState{}:CodeState{int(std::min<qsizetype>(match.capturedLength(1),0x7fffff)),language(match.captured(2)),Normal};return out;
    }
    if(!previous.fence)return out;
    out.code=true;
    if(previous.language==Unknown){out.spans.push_back({0,int(text.size()),CodeToken::Plain});return out;}
    const bool python=previous.language==Python;
    auto& mode=out.next.mode;
    const auto add=[&](int first,int last,CodeToken token){if(last>first)out.spans.push_back({first,last-first,token});};
    int i=0,plainStart=0;
    while(i<text.size()){
        const int start=i;CodeToken token=CodeToken::Plain;
        if(mode!=Normal){
            const auto endToken=mode==BlockComment?QStringLiteral("*/"):mode==TripleSingle?QStringLiteral("'''"):mode==TripleDouble?QStringLiteral("\"\"\""):QStringLiteral("`");
            token=mode==BlockComment?CodeToken::Comment:CodeToken::String;
            while(i<text.size()){
                if(mode!=BlockComment&&text[i]=='\\'){i=std::min(int(text.size()),i+2);continue;}
                if(text.mid(i,endToken.size())==endToken){i+=endToken.size();mode=Normal;break;}++i;
            }
        }else if((python&&text[i]=='#')||(!python&&text.mid(i,2)=="//")){token=CodeToken::Comment;i=text.size();}
        else if(!python&&text.mid(i,2)=="/*"){
            const auto end=text.indexOf("*/",i+2);i=end<0?text.size():end+2;mode=end<0?BlockComment:Normal;token=CodeToken::Comment;
        }else if((python||previous.language==Java)&&((text.mid(i,3)=="\"\"\"")||(python&&text.mid(i,3)=="'''"))){
            const auto delimiter=text.mid(i,3);const auto end=text.indexOf(delimiter,i+3);
            i=end<0?text.size():end+3;mode=end<0?(delimiter=="'''"?TripleSingle:TripleDouble):Normal;token=CodeToken::String;
        }else if(text[i]=='\''||text[i]=='"'||(!python&&previous.language!=Java&&text[i]=='`')){
            const auto quote=text[i++];bool closed=false;
            while(i<text.size()){if(text[i]=='\\'){i=std::min(int(text.size()),i+2);continue;}if(text[i++]==quote){closed=true;break;}}
            if(quote=='`'&&!closed)mode=Template;token=CodeToken::String;
        }else if(text[i].isDigit()&&(i==0||!(text[i-1].isLetterOrNumber()||text[i-1]=='_'))){
            ++i;while(i<text.size()&&(text[i].isLetterOrNumber()||text[i]=='.'||text[i]=='_'))++i;token=CodeToken::Number;
        }else if(text[i].isLetter()||text[i]=='_'||(!python&&text[i]=='$')){
            ++i;while(i<text.size()&&(text[i].isLetterOrNumber()||text[i]=='_'||(!python&&text[i]=='$')))++i;
            if(keywords(previous.language).contains(text.mid(start,i-start)))token=CodeToken::Keyword;
            else {auto next=i;while(next<text.size()&&text[next].isSpace())++next;if(next<text.size()&&text[next]=='(')token=CodeToken::Function;}
        }else {++i;continue;}
        if(token!=CodeToken::Plain){add(plainStart,start,CodeToken::Plain);add(start,i,token);plainStart=i;}
    }
    add(plainStart,text.size(),CodeToken::Plain);return out;
}
std::vector<CodeSpan> codeSpans(const QString& source){
    std::vector<CodeSpan> spans;CodeState state;int offset=0;
    for(const auto& line:source.split('\n')){
        const auto result=highlightCodeLine(line,state);state=result.next;
        for(auto span:result.spans){span.start+=offset;spans.push_back(span);}offset+=line.size()+1;
    }return spans;
}
std::vector<CodeSpan> codeFenceRanges(const QString& source){
    std::vector<CodeSpan> ranges;
    for(auto span:codeSpans(source)){
        if(span.token!=CodeToken::Fence)continue;
        const auto end=span.start+span.length;
        // Remove the paragraph separator too. A final closing fence consumes
        // the preceding separator, so it does not leave an empty last line.
        if(end==source.size()||(end+1==source.size()&&source[end]=='\n')){
            if(span.start>0&&source[span.start-1]=='\n'){--span.start;++span.length;}
            if(end<source.size())++span.length;
        }else if(end<source.size()&&source[end]=='\n')++span.length;
        if(!ranges.empty()&&span.start<=ranges.back().start+ranges.back().length){
            auto& previous=ranges.back();previous.length=std::max(previous.start+previous.length,span.start+span.length)-previous.start;
        }else ranges.push_back(span);
    }return ranges;
}
QTextCharFormat codeFormat(CodeToken token,bool dark){
    QTextCharFormat format;format.setFontFamilies({QFontDatabase::systemFont(QFontDatabase::FixedFont).family()});
    format.setFontStyleHint(QFont::Monospace);format.setFontFixedPitch(true);format.setFontItalic(false);
    const auto color=[&]()->const char*{switch(token){
        case CodeToken::Keyword:return dark?"#c4b5fd":"#6d28d9";
        case CodeToken::String:return dark?"#86efac":"#166534";
        case CodeToken::Comment:case CodeToken::Fence:return dark?"#94a3b8":"#475569";
        case CodeToken::Number:return dark?"#fcd34d":"#92400e";
        case CodeToken::Function:return dark?"#93c5fd":"#1d4ed8";
        default:return dark?"#e2e8f0":"#1e293b";
    }};
    format.setForeground(QColor(color()));return format;
}
std::string maskCodeForMath(const std::string& source){
    auto result=source;CodeState state;
    for(std::size_t first=0;first<source.size();){
        const auto newline=source.find('\n',first),end=newline==std::string::npos?source.size():newline;
        const auto line=highlightCodeLine(QString::fromUtf8(source.data()+first,end-first),state);state=line.next;
        if(line.code)std::fill(result.begin()+first,result.begin()+end,' ');
        first=end+1;
    }return result;
}
}
