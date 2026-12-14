#include "Thumbnail.h"
#include "ProjectStore.h"
#include "rendering/PageRenderer.h"
#include "geometry/Geometry.h"
#include <QImage>
#include <QPainter>
#include <QSaveFile>
#include <QQuickImageProvider>
#include <QQmlEngine>
#include <QUrl>
#include <vector>
namespace scalar {
namespace {
QString encodePath(const QUrl& path){
    return QString::fromLatin1(path.toEncoded().toBase64(QByteArray::Base64UrlEncoding|QByteArray::OmitTrailingEquals));
}
QString decodePath(const QString& encoded){
    return QUrl::fromEncoded(QByteArray::fromBase64(encoded.toUtf8(),QByteArray::Base64UrlEncoding)).toLocalFile();
}
class ThumbnailSource : public QObject {
    Q_OBJECT
public:
    Q_INVOKABLE QUrl url(const QUrl& source) const {
        return source.isLocalFile()?QUrl("image://thumbnail/"+encodePath(source)):source;
    }
    Q_INVOKABLE QUrl projectUrl(const QUrl& preview,const QString& projectPath) const {
        if(projectPath.isEmpty())return url(preview);
        return QUrl("image://thumbnail/"+(preview.isLocalFile()?encodePath(preview):QString())
                    +"/"+encodePath(QUrl::fromLocalFile(projectPath)));
    }
};
class ThumbnailProvider : public QQuickImageProvider {
public:
    ThumbnailProvider():QQuickImageProvider(Image,ForceAsynchronousImageLoading){}
    QImage requestImage(const QString& id,QSize* size,const QSize& requested) override {
        const auto separator=id.indexOf('/');
        const auto preview=decodePath(separator<0?id:id.left(separator));
        QImage image;
        if(!preview.isEmpty())image.load(preview);
        if(image.isNull()){
            if(separator<0)return {};
            const auto board=ProjectStore::load(decodePath(id.mid(separator+1)),ImageLoading::FirstPage);
            if(!board||board.project.pages.empty())return {};
            image=pageThumbnail(board.project.pages.front());
            if(size)*size=image.size();
            return requested.isValid()?image.scaled(requested,Qt::KeepAspectRatio,Qt::SmoothTransformation):image;
        }
        image=image.convertToFormat(QImage::Format_ARGB32);
        // Older previews contain a baked-in light surround. Remove only the
        // matching pixels connected to the outside, preserving enclosed ink.
        constexpr QRgb legacy=qRgb(233,238,241);
        std::vector<QPoint> pending;
        const auto visit=[&](int x,int y){
            auto* row=reinterpret_cast<QRgb*>(image.scanLine(y));
            if(row[x]==legacy){row[x]=0;pending.emplace_back(x,y);}
        };
        for(int x=0;x<image.width();++x){visit(x,0);visit(x,image.height()-1);}
        for(int y=0;y<image.height();++y){visit(0,y);visit(image.width()-1,y);}
        while(!pending.empty()){
            const auto point=pending.back();pending.pop_back();const int x=point.x(),y=point.y();
            if(x>0)visit(x-1,y);if(x+1<image.width())visit(x+1,y);
            if(y>0)visit(x,y-1);if(y+1<image.height())visit(x,y+1);
        }
        if(size)*size=image.size();
        return requested.isValid()?image.scaled(requested,Qt::KeepAspectRatio,Qt::SmoothTransformation):image;
    }
};
}
void registerThumbnailProvider(){
    qmlRegisterSingletonType<ThumbnailSource>("Scalar",1,0,"Thumbnails",[](QQmlEngine* engine,QJSEngine*)->QObject*{
        engine->addImageProvider("thumbnail",new ThumbnailProvider);
        return new ThumbnailSource;
    });
}
QImage pageThumbnail(const Page& source,QSize size){
    const auto loaded=ProjectStore::resolvePage(source);if(!loaded)return {};const auto& page=loaded.project.pages.front();
    const int width=size.width(),height=size.height();
    QImage image(width,height,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);
    QPainter painter(&image);painter.setRenderHint(QPainter::Antialiasing);
    const auto area=pageRenderBounds(page);
    const double scale=std::min((width-24)/area.width(),(height-24)/area.height());
    painter.translate((width-scale*area.width())/2,(height-scale*area.height())/2);painter.scale(scale,scale);painter.translate(-area.left,-area.top);
    paintPage(painter,page,scale);painter.end();return image;
}

bool saveThumbnail(const Project& project,const QString& path){
    if(project.pages.empty())return false;const auto image=pageThumbnail(project.pages.front());
    QSaveFile file(path);if(!file.open(QIODevice::WriteOnly))return false;
    if(!image.save(&file,"PNG"))return false;return file.commit();
}
}
#include "Thumbnail.moc"
