#pragma once
#include <QTextCharFormat>
#include <QString>
#include <vector>
#include <string>
namespace scalar {
enum class CodeToken { Plain, Fence, Keyword, String, Comment, Number, Function };
struct CodeState {
    int fence=0,language=0,mode=0;
    int encoded() const {return fence ? (fence<<8)|(language<<4)|mode : 0;}
    static CodeState decode(int value){return value>=256?CodeState{value>>8,(value>>4)&15,value&15}:CodeState{};}
};
struct CodeSpan {int start=0,length=0;CodeToken token=CodeToken::Plain;};
struct CodeLine {bool code=false;CodeState next;std::vector<CodeSpan> spans;};
CodeLine highlightCodeLine(const QString& text,CodeState previous);
std::vector<CodeSpan> codeSpans(const QString& source);
std::vector<CodeSpan> codeFenceRanges(const QString& source);
QTextCharFormat codeFormat(CodeToken token,bool dark);
std::string maskCodeForMath(const std::string& source);
}
