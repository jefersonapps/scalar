#pragma once
#include "documents/Document.h"
#include <QString>
class QPainter;
class QImage;
namespace scalar {
QString paintPage(QPainter& painter,const Page& page,double pixelsPerMm,bool paintBackground=true,bool reusePdf=false,QImage* pdfLayer=nullptr);
}
