#include "SelectionClipboard.h"
#include "persistence/ProjectStore.h"
#include "rendering/PageRenderer.h"
#include "geometry/Geometry.h"
#include <QBuffer>
#include <QClipboard>
#include <QGuiApplication>
#include <QMimeData>
#include <QPainter>

namespace scalar {
namespace {
class SelectionMimeData final : public QMimeData {
public:
    SelectionMimeData(Project project, QImage fragment)
        : project(std::make_shared<const Project>(std::move(project))), bitmap(std::move(fragment)) {}
    std::shared_ptr<const Project> project;
    QStringList formats() const override {
        return {"image/png",
#ifdef Q_OS_WIN
            "application/x-qt-windows-mime;value=\"PNG\"",
#endif
            "application/x-qt-image", "application/x-scalar-selection"};
    }
    bool hasFormat(const QString& format) const override { return formats().contains(format); }
protected:
    QVariant retrieveData(const QString& format, QMetaType type) const override {
        if(format=="application/x-scalar-selection") {
            if(json.isEmpty())json=ProjectStore::serialize(*project);
            return json;
        }
        if(format=="application/x-qt-image"||format=="image/png"||
           format=="application/x-qt-windows-mime;value=\"PNG\"") {
            ensureBitmap();
            if(format=="application/x-qt-image")return bitmap;
            if(png.isEmpty()&&!bitmap.isNull()) {
                QBuffer buffer(&png);buffer.open(QIODevice::WriteOnly);bitmap.save(&buffer,"PNG");
            }
            return png;
        }
        return QMimeData::retrieveData(format,type);
    }
private:
    mutable QImage bitmap;
    mutable QByteArray json,png;
    mutable bool rendered=false;
    void ensureBitmap() const {
        if(rendered)return;
        rendered=true;
        if(bitmap.isNull()) {
            auto preview=project->pages.front();preview.size.infinite=true;
            const auto area=pageRenderBounds(preview,.5);
            const double scale=std::min({8.,4096/std::max(area.width(),area.height()),
                std::sqrt(8000000/std::max(.001,area.width()*area.height()))});
            bitmap=QImage(std::max(1,int(std::ceil(area.width()*scale))),
                std::max(1,int(std::ceil(area.height()*scale))),QImage::Format_ARGB32_Premultiplied);
            if(bitmap.isNull())return;
            bitmap.fill(Qt::transparent);
            QPainter painter(&bitmap);painter.scale(scale,scale);painter.translate(-area.left,-area.top);
            const auto error=paintPage(painter,preview,scale,false);painter.end();
            if(!error.isEmpty()){bitmap={};return;}
        }
        bitmap=bitmap.convertToFormat(QImage::Format_ARGB32);
    }
};
}
bool setSelectionClipboard(Project project,QImage fragment) {
    auto* mime=new SelectionMimeData(std::move(project),std::move(fragment));
    auto* clipboard=QGuiApplication::clipboard();clipboard->setMimeData(mime);
    return clipboard->mimeData()==mime;
}
std::shared_ptr<const Project> selectionClipboardProject() {
    const auto* mime=dynamic_cast<const SelectionMimeData*>(QGuiApplication::clipboard()->mimeData());
    return mime?mime->project:nullptr;
}
}
