#include "CanvasItem.h"
#include <QBuffer>
namespace scalar {
void CanvasItem::distributeSelection(const QString& axis){
    if(!controller_||!controller_->page()||controller_->documentBusy()||imageCropping_||(axis!="horizontal"&&axis!="vertical"))return;
    auto selected=selectedObjects();if(selected.size()<3)return;
    const bool horizontal=axis=="horizontal";
    const auto start=[&](const Bounds& box){return horizontal?box.left:box.top;};
    const auto end=[&](const Bounds& box){return horizontal?box.right:box.bottom;};
    std::stable_sort(selected.begin(),selected.end(),[&](const auto& a,const auto& b){const auto x=bounds(a),y=bounds(b);return start(x)+end(x)<start(y)+end(y);});
    // Endpoints and locked objects anchor each interval. Preserve object sizes
    // and distribute the remaining objects by equal edge-to-edge gaps.
    std::vector<std::size_t> anchors{0};
    for(std::size_t i=1;i+1<selected.size();++i)if(properties(selected[i]).locked)anchors.push_back(i);
    anchors.push_back(selected.size()-1);std::vector<ObjectChange> changes;
    for(std::size_t interval=1;interval<anchors.size();++interval){
        const auto first=anchors[interval-1],last=anchors[interval];if(last<=first+1)continue;
        double occupied=0;for(auto i=first;i<=last;++i){const auto box=bounds(selected[i]);occupied+=end(box)-start(box);}
        const double gap=(end(bounds(selected[last]))-start(bounds(selected[first]))-occupied)/double(last-first);
        double position=end(bounds(selected[first]))+gap;
        for(auto i=first+1;i<last;++i){
            const auto box=bounds(selected[i]);const double delta=position-start(box);
            if(std::abs(delta)>1e-9)changes.push_back({selected[i],transformed(selected[i],{},horizontal?Point{delta,0}:Point{0,delta})});
            position+=end(box)-start(box)+gap;
        }
    }
    if(!changes.empty())controller_->changeObjects(std::move(changes),CommandKind::TransformObject);
    selectionUpdated();forceActiveFocus();
}
void CanvasItem::alignSelection(const QString& alignment,const QString& reference){
    if(!controller_||!controller_->page()||controller_->documentBusy()||imageCropping_)return;
    const auto selected=selectedObjects();if(selected.empty())return;
    auto target=selectedBounds();
    if(reference=="page"||selected.size()==1){
        if(controller_->pageInfinite()){
            const auto first=world({0,0}),last=world({width(),height()});target={first.x,first.y,last.x,last.y};
        }else target={0,0,controller_->pageWidth(),controller_->pageHeight()};
    }
    std::vector<ObjectChange> changes;
    for(const auto& object:selected){
        if(properties(object).locked)continue;const auto box=bounds(object);Point delta{};
        if(alignment=="left")delta.x=target.left-box.left;
        else if(alignment=="right")delta.x=target.right-box.right;
        else if(alignment=="hcenter")delta.x=(target.left+target.right-box.left-box.right)/2;
        else if(alignment=="top")delta.y=target.top-box.top;
        else if(alignment=="bottom")delta.y=target.bottom-box.bottom;
        else if(alignment=="vcenter")delta.y=(target.top+target.bottom-box.top-box.bottom)/2;
        else return;
        if(length(delta)>1e-9)changes.push_back({object,transformed(object,{},delta)});
    }
    if(!changes.empty())controller_->changeObjects(std::move(changes),CommandKind::TransformObject);
    selectionUpdated();forceActiveFocus();
}
void CanvasItem::beginImageCrop(){
    if(!controller_||controller_->documentBusy())return;
    const auto selected=selectedObjects();if(selected.size()!=1||!std::holds_alternative<ImageObject>(selected.front())||properties(selected.front()).locked)return;
    if(imageCropping_)return;
    auto preview=std::get<ImageObject>(selected.front());if(preview.corners.size()!=4)return;
    const auto display=controller_->image(preview.id);if(display.isNull())return;
    QRectF rect(0,0,1,1);QImage original=display;
    if(preview.cropSource){
        const auto& source=*preview.cropSource;
        original=QImage::fromData(source.png->data(),int(source.png->size()),"PNG");if(original.isNull())return;
        rect={source.left,source.top,source.width,source.height};
        const auto horizontal=(preview.corners[1]-preview.corners[0])*(1/source.width),vertical=(preview.corners[3]-preview.corners[0])*(1/source.height);
        const auto origin=preview.corners[0]-horizontal*source.left-vertical*source.top;
        preview.corners={origin,origin+horizontal,origin+horizontal+vertical,origin+vertical};
        preview.png=source.png;preview.pixelWidth=source.pixelWidth;preview.pixelHeight=source.pixelHeight;
    }
    setTool("select");cropImageId_=preview.id;cropDisplayBitmap_=display;imageCropRect_=rect;imageCropping_=true;
    controller_->cacheImage(preview.id,original);editPreview_={CanvasObject(preview)};
    selectionUpdated();emit imageCropChanged();forceActiveFocus();
}
void CanvasItem::cancelImageCrop(){
    if(!imageCropping_)return;
    if(controller_&&!cropDisplayBitmap_.isNull())controller_->cacheImage(cropImageId_,cropDisplayBitmap_);
    cropDisplayBitmap_={};editPreview_.clear();imageCropping_=false;cropImageId_.clear();
    selectionUpdated();emit imageCropChanged();
}
void CanvasItem::setImageCropRect(const QRectF& rect){
    if(!imageCropping_||!std::isfinite(rect.x())||!std::isfinite(rect.y())||!std::isfinite(rect.width())||!std::isfinite(rect.height()))return;
    const auto clipped=rect.normalized().intersected(QRectF(0,0,1,1));if(clipped.width()<.005||clipped.height()<.005||clipped==imageCropRect_)return;
    imageCropRect_=clipped;emit imageCropChanged();
}
void CanvasItem::applyImageCrop(){
    if(!imageCropping_||!controller_||!controller_->page()||controller_->documentBusy())return;
    const auto object=findObject(*controller_->page(),cropImageId_);
    if(!object||!std::holds_alternative<ImageObject>(*object)||properties(*object).locked){cancelImageCrop();return;}
    const auto before=std::get<ImageObject>(*object);const auto bitmap=controller_->image(before.id);if(bitmap.isNull()||before.corners.size()!=4)return;
    const int left=std::clamp(int(std::lround(imageCropRect_.left()*bitmap.width())),0,bitmap.width()-1);
    const int top=std::clamp(int(std::lround(imageCropRect_.top()*bitmap.height())),0,bitmap.height()-1);
    const int right=std::clamp(int(std::lround(imageCropRect_.right()*bitmap.width())),left+1,bitmap.width());
    const int bottom=std::clamp(int(std::lround(imageCropRect_.bottom()*bitmap.height())),top+1,bitmap.height());
    const QRectF applied(double(left)/bitmap.width(),double(top)/bitmap.height(),double(right-left)/bitmap.width(),double(bottom-top)/bitmap.height());
    const auto previous=before.cropSource?QRectF(before.cropSource->left,before.cropSource->top,before.cropSource->width,before.cropSource->height):QRectF(0,0,1,1);
    if(applied==previous){cancelImageCrop();return;}
    const auto cropped=bitmap.copy(left,top,right-left,bottom-top);QByteArray png;QBuffer buffer(&png);buffer.open(QIODevice::WriteOnly);if(!cropped.save(&buffer,"PNG"))return;
    auto after=before;after.id=newId();after.pixelWidth=cropped.width();after.pixelHeight=cropped.height();
    after.png=std::make_shared<const std::vector<std::uint8_t>>(png.begin(),png.end());++after.properties.revision;
    const auto& full=std::get<ImageObject>(editPreview_.front());
    const auto origin=full.corners[0],horizontal=full.corners[1]-origin,vertical=full.corners[3]-origin;
    after.cropSource=ImageCropSource{full.png,bitmap.width(),bitmap.height(),applied.x(),applied.y(),applied.width(),applied.height()};
    const auto point=[&](int x,int y){return origin+horizontal*(double(x)/bitmap.width())+vertical*(double(y)/bitmap.height());};
    after.corners={point(left,top),point(right,top),point(right,bottom),point(left,bottom)};
    // Separate cache identities let undo restore the original pixels immediately.
    controller_->cacheImage(after.id,cropped);cancelImageCrop();
    controller_->changeObjects({{CanvasObject(before),{}},{ {},CanvasObject(after)}},CommandKind::TransformObject);
    selection_.select(after.id);selectionUpdated();forceActiveFocus();
}
}
