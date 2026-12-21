#pragma once
#include "documents/Document.h"
#include <QString>
#include <QImage>
namespace scalar {
QImage pageThumbnail(const Page&,QSize size={640,400});
struct ReadingPreview {
    QImage image;
    QImage pdfLayer;
};
ReadingPreview pageReadingPreview(const Page&,int edge=0);
bool saveThumbnail(const Project&,const QString& path);
void registerThumbnailProvider();
}
