#include "CanvasItem.h"
#include "rendering/EraseMask.h"
#include <QBuffer>
#include <QCursor>
#include <QPainter>
namespace scalar {
namespace {
std::shared_ptr<const std::vector<std::uint8_t>> pngBytes(const QImage& image){
    QByteArray data;QBuffer buffer(&data);buffer.open(QIODevice::WriteOnly);
    if(!image.save(&buffer,"PNG"))return {};
    return std::make_shared<const std::vector<std::uint8_t>>(data.begin(),data.end());
}
std::vector<Point> corners(QRectF area){return {{area.left(),area.top()},{area.right(),area.top()},{area.right(),area.bottom()},{area.left(),area.bottom()}};}
QRectF inkBounds(const CanvasObject& object){
    const auto b=bounds(object);const double margin=std::visit([](const auto& item){if constexpr(requires{item.style;})return item.style.maxWidthMm/2+1;else return 1.;},object);
    return QRectF(b.left,b.top,b.width(),b.height()).adjusted(-margin,-margin,margin,margin);
}
bool hasPixels(const QImage& image){
    for(int y=0;y<image.height();++y){const auto* row=reinterpret_cast<const QRgb*>(image.constScanLine(y));for(int x=0;x<image.width();++x)if(qAlpha(row[x]))return true;}return false;
}
CanvasObject rectangularHole(CanvasObject object,QRectF cut){
    std::visit([&](auto& item){
        if constexpr(requires{item.eraseMask;}){
            QRectF area=cut;
            if(item.eraseMask)for(auto p:item.eraseMask->corners)area=area.united(QRectF(p.x,p.y,1e-6,1e-6));
            const double scale=std::min({16.,4096/area.width(),4096/area.height(),std::sqrt(8000000/(area.width()*area.height()))});
            QImage bitmap(std::max(1,int(std::ceil(area.width()*scale))),std::max(1,int(std::ceil(area.height()*scale))),QImage::Format_ARGB32_Premultiplied);bitmap.fill(Qt::transparent);
            QPainter painter(&bitmap);painter.scale(bitmap.width()/area.width(),bitmap.height()/area.height());painter.translate(-area.left(),-area.top());
            if(item.eraseMask)paintEraseMask(painter,*item.eraseMask,decodeEraseMask(*item.eraseMask));
            painter.fillRect(cut,Qt::black);painter.end();
            EraseMask mask;mask.corners=corners(area);mask.png=pngBytes(bitmap);prepareEraseMask(mask,bitmap);item.eraseMask=std::move(mask);++item.properties.revision;
        }
    },object);return object;
}
}
QPointF CanvasItem::pastePosition() const {
    QPointF local=pointerPosition_.value_or(QPointF(width()/2,height()/2));
    if(window())local=mapFromScene(window()->mapFromGlobal(QCursor::pos()));
    const auto p=world(local);return {p.x,p.y};
}
QRectF CanvasItem::fragmentSelectionRect() const {
    QRectF area=fragmentArea_;
    if(state_==State::SelectingFragment)area=QRectF(QPointF(dragStart_.x,dragStart_.y),QPointF(lastPan_.x,lastPan_.y)).normalized();
    else area.translate(fragmentOffset_.x,fragmentOffset_.y);
    if(area.isEmpty())return {};
    const auto a=view_.worldToScreen({area.left(),area.top()}),b=view_.worldToScreen({area.right(),area.bottom()});return {a.x,a.y,b.x-a.x,b.y-a.y};
}
void CanvasItem::clearFragment(){
    if(fragmentImage_&&controller_)controller_->cacheImage(fragmentImage_->id,{});
    fragmentArea_={};fragmentOffset_={};fragmentImage_.reset();fragmentBitmap_={};fragmentOriginals_.clear();fragmentHoles_.clear();
    if(state_==State::SelectingFragment||state_==State::MovingFragment)state_=State::Idle;
}
void CanvasItem::clearSelection(){clearFragment();selection_.clear();selectionUpdated();forceActiveFocus();}
void CanvasItem::startFragment(Point point){
    if(!controller_||!controller_->page()||controller_->documentBusy())return;
    if(fragmentSelected()&&fragmentArea_.contains(QPointF(point.x,point.y))){dragStart_=point;state_=State::MovingFragment;return;}
    clearSelection();dragStart_=lastPan_=point;state_=State::SelectingFragment;selectionUpdated();
}
void CanvasItem::moveFragment(Point point){
    lastPan_=point;
    if(state_==State::MovingFragment){
        fragmentOffset_=point-dragStart_;
        if(length(fragmentOffset_)*view_.pixelsPerMm*view_.zoom>=3){
            prepareFragmentHoles();
            fragmentImage_->corners=corners(fragmentArea_.translated(fragmentOffset_.x,fragmentOffset_.y));++fragmentImage_->properties.revision;
        }else {fragmentOffset_={};fragmentHoles_.clear();fragmentImage_->corners=corners(fragmentArea_);++fragmentImage_->properties.revision;}
    }
    selectionUpdated();
}
void CanvasItem::finishFragment(Point point){
    moveFragment(point);
    if(state_==State::SelectingFragment){
        fragmentArea_=QRectF(QPointF(dragStart_.x,dragStart_.y),QPointF(point.x,point.y)).normalized();state_=State::Idle;
        if(fragmentArea_.width()*view_.pixelsPerMm*view_.zoom>=3&&fragmentArea_.height()*view_.pixelsPerMm*view_.zoom>=3)captureFragment();else clearFragment();
    }else if(state_==State::MovingFragment){
        if(!fragmentHoles_.empty())commitFragment();else state_=State::Idle;
    }
    selectionUpdated();updateCursor();
}
void CanvasItem::captureFragment(){
    if(!controller_||!controller_->page())return;
    if(!controller_->pageInfinite())fragmentArea_=fragmentArea_.intersected(QRectF(0,0,controller_->pageWidth(),controller_->pageHeight()));
    if(fragmentArea_.isEmpty()){clearFragment();return;}
    auto candidates=objects(*controller_->page());
    std::erase_if(candidates,[&](const CanvasObject& object){const auto& p=properties(object);return !p.visible||p.locked||std::holds_alternative<TextObject>(object)||!fragmentArea_.intersects(inkBounds(object));});
    std::stable_sort(candidates.begin(),candidates.end(),[](const auto& a,const auto& b){return properties(a).zIndex<properties(b).zIndex;});
    double scale=std::max(8.,view_.pixelsPerMm*view_.zoom);
    for(const auto& object:candidates)if(const auto* image=std::get_if<ImageObject>(&object);image&&image->corners.size()==4){scale=std::max({scale,image->pixelWidth/std::max(.001,length(image->corners[1]-image->corners[0])),image->pixelHeight/std::max(.001,length(image->corners[3]-image->corners[0]))});}
    scale=std::min({scale,64.,4096/fragmentArea_.width(),4096/fragmentArea_.height(),std::sqrt(8000000/(fragmentArea_.width()*fragmentArea_.height()))});
    const QSize size(std::max(1,int(std::ceil(fragmentArea_.width()*scale))),std::max(1,int(std::ceil(fragmentArea_.height()*scale))));
    fragmentBitmap_=QImage(size,QImage::Format_ARGB32_Premultiplied);fragmentBitmap_.fill(Qt::transparent);
    QPainter composite(&fragmentBitmap_);
    for(const auto& object:candidates){
        QImage layer(size,QImage::Format_ARGB32_Premultiplied);layer.fill(Qt::transparent);QPainter painter(&layer);
        painter.scale(size.width()/fragmentArea_.width(),size.height()/fragmentArea_.height());painter.translate(-fragmentArea_.left(),-fragmentArea_.top());painter.setClipRect(fragmentArea_);
        ShapeRasterCache raster;
        std::visit([&](const auto& item){using T=std::decay_t<decltype(item)>;
            if constexpr(std::is_same_v<T,ImageObject>){auto bitmap=controller_->image(item.id);if(bitmap.isNull()&&item.png)bitmap=QImage::fromData(item.png->data(),int(item.png->size()),"PNG");raster.update(item,bitmap,scale,fragmentArea_);}
            else if constexpr(!std::is_same_v<T,TextObject>)raster.update(item,scale,fragmentArea_);
        },object);
        for(const auto& [key,tile]:raster.tiles())painter.drawImage(tile.worldRect,tile.image,QRectF(1,1,ShapeRasterCache::tilePixels,ShapeRasterCache::tilePixels));
        painter.end();if(!hasPixels(layer))continue;
        composite.drawImage(0,0,layer);fragmentOriginals_.push_back(object);
    }
    composite.end();
    if(fragmentOriginals_.empty()){clearFragment();return;}
    ImageObject image;image.id=newId();image.corners=corners(fragmentArea_);image.png=pngBytes(fragmentBitmap_);image.pixelWidth=size.width();image.pixelHeight=size.height();image.properties.zIndex=controller_->nextZIndex();
    if(!image.png){clearFragment();return;}
    controller_->cacheImage(image.id,fragmentBitmap_);fragmentImage_=std::move(image);
}
void CanvasItem::prepareFragmentHoles(){
    if(!fragmentHoles_.empty())return;
    for(const auto& original:fragmentOriginals_){const auto cut=fragmentArea_.intersected(inkBounds(original));fragmentHoles_.push_back(rectangularHole(original,cut));}
}
void CanvasItem::commitFragment(bool removeOnly){
    if(!fragmentSelected()||!controller_||controller_->documentBusy())return;
    prepareFragmentHoles();std::vector<ObjectChange> changes;
    for(std::size_t i=0;i<fragmentOriginals_.size();++i)changes.push_back({fragmentOriginals_[i],fragmentHoles_[i]});
    const auto image=*fragmentImage_;const auto bitmap=fragmentBitmap_;
    if(!removeOnly)changes.push_back({{},CanvasObject(image)});
    clearFragment();selection_.clear();if(!removeOnly)controller_->cacheImage(image.id,bitmap);controller_->changeObjects(std::move(changes),CommandKind::TransformObject);
    if(!removeOnly){setTool("select");selection_.select(image.id);}
    selectionUpdated();
}
void CanvasItem::cutSelection(){
    if(fragmentSelected()){copySelection();commitFragment(true);}else {copySelection();deleteSelection();}
}
}
