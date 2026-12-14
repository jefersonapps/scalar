#pragma once
#include <QObject>
#include <QVariantList>
#include <QVariantMap>
#include <QColor>
namespace scalar {
QVariantMap textEmphasis(QObject* document,int start,int end);
void formatTextSelection(QObject* document,int start,int end,bool bold,bool enabled);
void colorTextSelection(QObject* document,int start,int end,const QColor& color);
QVariantList textFormats(QObject* document,bool defaultBold,bool defaultItalic);
void setTextLineSpacing(QObject* document,double value);
void formatTextMetric(QObject* document,int start,int end,const QString& key,double value);
void restoreTextFormats(QObject* document,const QVariantList& formats);
void alignTextSelection(QObject* document,int start,int end,int alignment);
int textAlignment(QObject* document,int position);
QVariantList textParagraphs(QObject* document);
void restoreTextParagraphs(QObject* document,int alignment,const QVariantList& paragraphs);
}
