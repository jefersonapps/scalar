#include <QCoreApplication>
#include "CanvasItem.h"
#include <QtConcurrent>
#include <QClipboard>
#include <QGuiApplication>
#include <QMimeData>
#include "persistence/ProjectStore.h"
#include "clipboard/SelectionClipboard.h"
namespace scalar {
bool CanvasItem::hasVisibleInk(const CanvasObject& object,std::optional<Point> near) const{
    if(!properties(object).visible)return false;
    if(const auto* text=std::get_if<TextObject>(&object))return (text->style.rgba&255)!=0;
    if(const auto* stroke=std::get_if<StrokeObject>(&object)){
        if(stroke->samples.empty()||(stroke->style.rgba&255)==0)return false;
        // Split pen fragments already contain only surviving samples. Keep
        // ordinary solid ink selection independent of its mesh size.
        if(stroke->erasedRegions.empty()&&!stroke->eraseMask&&stroke->style.pattern==LinePattern::Solid)return true;
    }
    const auto box=bounds(object);const double tolerance=12/(view_.pixelsPerMm*view_.zoom);
    QRectF area(box.left,box.top,box.width(),box.height());area=area.adjusted(-1,-1,1,1);
    double scale=std::clamp(256/std::max({area.width(),area.height(),1.}),.25,4.);
    ShapeRasterCache local;ShapeRasterCache* cache=&local;bool outsideViewport=false;
    if(near){area=QRectF(near->x-tolerance,near->y-tolerance,tolerance*2,tolerance*2);scale=std::clamp(view_.pixelsPerMm*view_.zoom,1.,64.);}
    else {if(visibilityCaches_.size()>32)visibilityCaches_.clear();cache=&visibilityCaches_[objectId(object)];
        // Bound raster work to the viewport for unusually large objects.
        const auto a=world({0,0}),b=world({width(),height()});const QRectF viewport(a.x,a.y,b.x-a.x,b.y-a.y);
        // A viewport-limited scan cannot establish that offscreen ink is empty.
        // Keep those objects selected after transforms, alignment and undo.
        outsideViewport=!viewport.contains(area);area=area.intersected(viewport);if(area.isEmpty())return true;}
    std::visit([&](const auto& item){using T=std::decay_t<decltype(item)>;if constexpr(std::is_same_v<T,ImageObject>)cache->update(item,controller_->image(item.id),scale,area);else if constexpr(!std::is_same_v<T,TextObject>)cache->update(item,scale,area);},object);
    for(const auto& [key,tile]:cache->tiles()){
        const auto& image=tile.image;const double pixelScale=(image.width()-2)/tile.worldRect.width();
        for(int y=1;y+1<image.height();++y){const auto* row=reinterpret_cast<const QRgb*>(image.constScanLine(y));for(int x=1;x+1<image.width();++x){
            if(!qAlpha(row[x]))continue;const Point point{tile.worldRect.left()+(x-.5)/pixelScale,tile.worldRect.top()+(y-.5)/pixelScale};
            if(!area.contains(QPointF(point.x,point.y)))continue;
            if(!near||length(point-*near)<=tolerance+.75/pixelScale)return true;
        }}
    }return outsideViewport;
}
bool CanvasItem::selectedShowAngle() const{
    const auto& selected=selectedObjects();if(selected.size()!=1)return false;
    const auto* shape=std::get_if<ShapeObject>(&selected.front());return shape&&shape->kind==ShapeKind::CircularSector&&shape->showAngle;
}
void CanvasItem::setSelectedShowAngle(bool visible){
    if(!controller_)return;const auto& selected=selectedObjects();if(selected.size()!=1)return;
    auto after=selected.front();auto* shape=std::get_if<ShapeObject>(&after);
    if(!shape||shape->kind!=ShapeKind::CircularSector||shape->showAngle==visible)return;
    shape->showAngle=visible;++shape->properties.revision;controller_->changeObjects({{selected.front(),after}},CommandKind::ChangeStyle);selectionUpdated();
}
QVariantList CanvasItem::sectorAngles() const{
    QVariantList result;if(!controller_||!controller_->page())return result;
    for(const auto& stored:controller_->page()->shapes){
        const ShapeObject* shape=&stored;for(const auto& object:editPreview_)if(const auto* preview=std::get_if<ShapeObject>(&object);preview&&preview->id==stored.id){shape=preview;break;}
        for(const auto& preview:eraseShapesPreview_)if(preview.id==stored.id){shape=&preview;break;}
        if(shape->kind!=ShapeKind::CircularSector||!shape->showAngle||!shape->properties.visible||shape->vertices.size()<4)continue;
        if(!hasVisibleInk(CanvasObject(*shape)))continue;
        double sweep=0;for(std::size_t i=2;i<shape->vertices.size();++i){const auto a=shape->vertices[i-1]-shape->center,b=shape->vertices[i]-shape->center;sweep+=std::atan2(a.x*b.y-a.y*b.x,a.x*b.x+a.y*b.y);}
        const auto first=shape->vertices[1]-shape->center;const double middle=std::atan2(first.y,first.x)+sweep/2;
        auto label=shape->center+Point{std::cos(middle),std::sin(middle)}*(shape->radiusX+4);
        if(affineSelectionPreview_&&selection_.contains(shape->id)){const auto mapped=selectionPreviewTransform_.map(QPointF(label.x,label.y));label={mapped.x(),mapped.y()};}
        const auto point=view_.worldToScreen(label);
        result.append(QVariantMap{{"x",point.x},{"y",point.y},{"angle",std::clamp(std::abs(sweep)*180/std::numbers::pi,0.,360.)}});
    }return result;
}
namespace {
double objectAngle(const CanvasObject& object){
    return std::visit([](const auto& item){
        using T=std::decay_t<decltype(item)>;
        if constexpr(std::is_same_v<T,ShapeObject>){if(item.kind==ShapeKind::Circle||item.kind==ShapeKind::Ellipse)return item.rotation;
            if(item.vertices.size()>1){const auto edge=item.vertices[1]-item.vertices[0];return std::atan2(edge.y,edge.x);}}
        else if constexpr(std::is_same_v<T,StrokeObject>){if(!item.samples.empty())for(const auto& sample:item.samples){const auto edge=sample.position-item.samples.front().position;if(length(edge)>1e-6)return std::atan2(edge.y,edge.x);}}
        else if(item.corners.size()>1){const auto edge=item.corners[1]-item.corners[0];return std::atan2(edge.y,edge.x);}
        return 0.;
    },object);
}
double PenStyle::* spacingField(const QString& field){if(field=="dashLength")return &PenStyle::dashLengthMm;if(field=="gapLength")return &PenStyle::gapLengthMm;if(field=="dotSpacing")return &PenStyle::dotSpacingMm;return nullptr;}
}
double CanvasItem::selectedPatternSpacing(const QString& field) const{
    const auto member=spacingField(field);if(!member)return 0;const auto& selected=selectedObjects();if(selected.empty())return PenStyle{}.*member;
    return std::visit([&](const auto& object){if constexpr(std::is_same_v<std::decay_t<decltype(object)>,StrokeObject>||std::is_same_v<std::decay_t<decltype(object)>,ShapeObject>)return object.style.*member;else return PenStyle{}.*member;},selected.front());
}
void CanvasItem::setSelectedPatternSpacing(const QString& field,double value){
    const auto member=spacingField(field);if(!controller_||!member||!std::isfinite(value))return;value=std::clamp(value,.1,100.);
    std::vector<ObjectChange> changes;for(auto object:selectedObjects()){auto before=object;bool changed=false;std::visit([&](auto& item){if constexpr(std::is_same_v<std::decay_t<decltype(item)>,StrokeObject>||std::is_same_v<std::decay_t<decltype(item)>,ShapeObject>){if(item.style.*member!=value){item.style.*member=value;++item.properties.revision;changed=true;}}},object);if(changed)changes.push_back({before,object});}
    if(!changes.empty())controller_->changeObjects(std::move(changes),CommandKind::ChangeStyle);selectionUpdated();
}
QVariantMap CanvasItem::segmentGuide() const{
    if(state_!=State::Moving&&state_!=State::Rotating&&state_!=State::EditingHandle&&state_!=State::Resizing&&state_!=State::CreatingShape&&state_!=State::ShapePreview)return {};
    if(affineSelectionPreview_)return {};
    const auto& selected=(state_==State::CreatingShape||state_==State::ShapePreview)&&previewShape_?std::vector<CanvasObject>{*previewShape_}:selectedObjects();
    if(selected.size()!=1)return {};const auto* line=std::get_if<ShapeObject>(&selected.front());if(!line||line->kind!=ShapeKind::Line||line->vertices.size()!=2)return {};
    const auto delta=line->vertices[1]-line->vertices[0];if(length(delta)<1e-8)return {};double degrees=std::atan2(-delta.y,delta.x)*180/std::numbers::pi;if(degrees<0)degrees+=360;if(degrees>=360-1e-8)degrees=0;
    const auto origin=view_.worldToScreen(line->vertices[0]);return {{"x",origin.x},{"y",origin.y},{"angle",degrees},{"snapped",angleSnap_&&(state_==State::Rotating||state_==State::EditingHandle||state_==State::CreatingShape)}};
}
const std::vector<CanvasObject>& CanvasItem::selectedObjects() const{
    if(!editPreview_.empty())return editPreview_;
    if(!selectedObjectsCacheValid_){
        selectedObjectsCache_.clear();
        if(controller_&&controller_->page())for(const auto& id:selection_.ids())if(auto o=findObject(*controller_->page(),id))selectedObjectsCache_.push_back(std::move(*o));
        selectedObjectsCacheValid_=true;
    }
    return selectedObjectsCache_;
}
Bounds CanvasItem::selectedBounds() const{
    if(affineSelectionPreview_){const auto r=selectionPreviewTransform_.mapRect(QRectF(editBounds_.left,editBounds_.top,editBounds_.width(),editBounds_.height()));return {r.left(),r.top(),r.right(),r.bottom()};}
    const auto& selected=selectedObjects();if(selected.empty())return {};
    const auto extent=[&](const CanvasObject& object){auto visual=object;if(auto* image=std::get_if<ImageObject>(&visual))image->corners=visibleImageCorners(*image);return bounds(visual);};
    auto b=extent(selected[0]);for(const auto& o:selected){const auto r=extent(o);b.left=std::min(b.left,r.left);b.right=std::max(b.right,r.right);b.top=std::min(b.top,r.top);b.bottom=std::max(b.bottom,r.bottom);}return b;
}
QRectF CanvasItem::selectionRect() const{
    if(pdfTextSelected())return {};
    Bounds b;if(state_==State::Marquee||state_==State::CreatingText)b={std::min(dragStart_.x,lastPan_.x),std::min(dragStart_.y,lastPan_.y),std::max(dragStart_.x,lastPan_.x),std::max(dragStart_.y,lastPan_.y)};else if(selectedCount())b=selectedBounds();else return {};
    const auto a=view_.worldToScreen({b.left,b.top}),c=view_.worldToScreen({b.right,b.bottom});return {a.x,a.y,c.x-a.x,c.y-a.y};
}
QRectF CanvasItem::selectionFrame() const{
    if(state_==State::Marquee||state_==State::CreatingText)return selectionRect();
    if(!selectedCount())return {};
    const auto origin=view_.worldToScreen(selectionFrame_.origin);const auto scale=view_.zoom*view_.pixelsPerMm;
    return {origin.x,origin.y,selectionFrame_.width*scale,selectionFrame_.height*scale};
}
double CanvasItem::selectionRotation() const{return state_==State::Marquee||state_==State::CreatingText?0:selectionFrame_.angle*180/std::numbers::pi;}
QVariantList CanvasItem::selectionHandles() const{
    QVariantList result;if(!selectedCount()||state_==State::Marquee)return result;
    const auto add=[&](Point p,const QString& type,int index){const auto screen=view_.worldToScreen(p);result.append(QVariantMap{{"x",screen.x},{"y",screen.y},{"type",type},{"index",index}});};
    const auto& selected=selectedObjects();
    if(selected.size()==1)if(const auto* s=std::get_if<ShapeObject>(&selected[0])){
        if(s->kind==ShapeKind::Line||s->kind==ShapeKind::Triangle||s->kind==ShapeKind::Polygon){for(std::size_t i=0;i<s->vertices.size();++i)add(s->vertices[i],"vertex",int(i));}
        if(s->kind==ShapeKind::Circle||s->kind==ShapeKind::Ellipse){add(s->center,"center",0);add(rotatePoint(s->center+Point{s->radiusX,0},s->center,s->rotation),"radiusX",0);if(s->kind==ShapeKind::Ellipse)add(rotatePoint(s->center+Point{0,s->radiusY},s->center,s->rotation),"radiusY",0);}
    }
    const auto& f=selectionFrame_;const auto world=[&](Point local){return f.origin+rotatePoint(local,{},f.angle);};
    add(world({f.width,f.height}),"resize",0);add(world({0,f.height}),"resize",1);
    add(world({0,0}),"resize",2);add(world({f.width,0}),"resize",3);
    add(world({f.width/2,-28/(view_.zoom*view_.pixelsPerMm)}),"rotate",0);
    if(selected.size()==1&&std::holds_alternative<ImageObject>(selected.front())){
        add(world({f.width/2,0}),"resizeEdge",0);add(world({f.width,f.height/2}),"resizeEdge",1);
        add(world({f.width/2,f.height}),"resizeEdge",2);add(world({0,f.height/2}),"resizeEdge",3);
    }return result;
}
QString CanvasItem::selectionName() const{
    const auto& selected=selectedObjects();if(selected.size()!=1)return QString::number(selected.size())+QCoreApplication::translate("Scalar", " objetos");if(const auto* s=std::get_if<ShapeObject>(&selected[0]))return QString::fromStdString(shapeName(s->kind));if(std::holds_alternative<TextObject>(selected[0]))return "Texto";return std::holds_alternative<ImageObject>(selected[0])?"Imagem":"Traço";
}
double CanvasItem::selectedWidth() const{
    const auto& selected=selectedObjects();if(selected.empty())return 0.85;
    return std::visit([](const auto& s){if constexpr(std::is_same_v<std::decay_t<decltype(s)>,ImageObject>)return 0.85;else return s.style.maxWidthMm;},selected.front());
}
double CanvasItem::selectedMarkerOpacity() const{
    const auto& selected=selectedObjects();
    if(selected.size()!=1)return -1;
    const auto* stroke=std::get_if<StrokeObject>(&selected.front());
    return stroke&&stroke->marker ? (stroke->style.rgba&255)/255. : -1;
}
void CanvasItem::setSelectedMarkerOpacity(double opacity){
    if(!controller_||!std::isfinite(opacity)||selectedMarkerOpacity()<0)return;
    const auto& before=selectedObjects().front();
    auto stroke=std::get<StrokeObject>(before);
    const auto alpha=std::uint32_t(std::lround(std::clamp(opacity,.01,1.)*255));
    if((stroke.style.rgba&255)==alpha)return;
    stroke.style.rgba=(stroke.style.rgba&0xffffff00u)|alpha;
    ++stroke.properties.revision;
    controller_->changeObjects({{before,stroke}},CommandKind::ChangeStyle);
    selectionUpdated();
}
double CanvasItem::selectedFill() const{const auto& selected=selectedObjects();if(selected.size()==1)if(const auto* s=std::get_if<ShapeObject>(&selected[0]))return s->fillOpacity;return 0;}
int CanvasItem::selectedPattern() const{
    int result=-1;for(const auto& object:selectedObjects()){
        const int pattern=std::visit([](const auto& s){if constexpr(std::is_same_v<std::decay_t<decltype(s)>,StrokeObject>||std::is_same_v<std::decay_t<decltype(s)>,ShapeObject>)return int(s.style.pattern);else return -1;},object);
        if(pattern<0||(result>=0&&result!=pattern))return -1;result=pattern;
    }return result;
}
void CanvasItem::setSelectedPattern(int pattern){
    if(!controller_||pattern<0||pattern>2)return;
    std::vector<ObjectChange> changes;for(auto object:selectedObjects()){
        auto before=object;bool changed=false;
        std::visit([&](auto& s){if constexpr(std::is_same_v<std::decay_t<decltype(s)>,StrokeObject>||std::is_same_v<std::decay_t<decltype(s)>,ShapeObject>){if(int(s.style.pattern)!=pattern){s.style.pattern=LinePattern(pattern);++s.properties.revision;changed=true;}}},object);
        if(changed)changes.push_back({before,object});
    }controller_->changeObjects(std::move(changes),CommandKind::ChangeStyle);selectionUpdated();
}
QColor CanvasItem::selectedFillColor() const{
    const auto& selected=selectedObjects();if(selected.size()==1)if(const auto* s=std::get_if<ShapeObject>(&selected[0]))return QColor::fromRgba((s->fillColor()>>8)|0xff000000);
    return {};
}
QColor CanvasItem::selectedBorderColor() const{
    const auto& selected=selectedObjects();if(selected.size()==1)return std::visit([](const auto& s)->QColor{
        if constexpr(std::is_same_v<std::decay_t<decltype(s)>,ImageObject>)return {};
        else return QColor::fromRgba((s.style.rgba>>8)|0xff000000);
    },selected.front());return {};
}
QString CanvasItem::interactionHint() const{
    if((state_==State::Drawing||state_==State::PossibleHold)&&smoothOnlyStroke_&&!guidedArc_&&!guidedEdge_)return !beforeHoldSmoothing_.empty()?QCoreApplication::translate("Scalar", "Curva suavizada · solte a caneta para concluir"):QCoreApplication::translate("Scalar", "Mantenha a caneta parada para suavizar a curva sem reconhecer forma");
    if(tool_=="fragment")return fragmentSelected()?QCoreApplication::translate("Scalar", "Arraste dentro da seleção para mover · Ctrl+C: copiar · Ctrl+X: recortar · Esc: desfazer seleção"):QCoreApplication::translate("Scalar", "Arraste para selecionar um trecho de imagens, formas ou traços");
    if(state_==State::DrawingCompass)return compassComplete_?QCoreApplication::translate("Scalar", "Circunferência completa · solte para confirmar"):QCoreApplication::translate("Scalar", "Compasso · gire a ponta para desenhar um arco");
    if(drawing()&&guidedEdge_)return QCoreApplication::translate("Scalar", "Snap da régua · traço alinhado");
    if(state_==State::ShapePreview&&previewShape_){
        const auto kind=previewShape_->kind;
        const bool feminine=kind==ShapeKind::Line||kind==ShapeKind::Ellipse;
        return QCoreApplication::translate("Scalar",shapeName(kind).c_str())+(feminine?QCoreApplication::translate("Scalar", " reconhecida"):QCoreApplication::translate("Scalar", " reconhecido"))
            +(previewShape_->style.pattern==LinePattern::Dashed?QCoreApplication::translate("Scalar", " · tracejado"):QCoreApplication::translate("Scalar", " · Shift: tracejar"))
            +(kind==ShapeKind::Line?" · Ctrl: 15°":"");
    }
    if(state_==State::CreatingShape)return QCoreApplication::translate("Scalar", "Arraste para definir a forma");
    return drawing()?QCoreApplication::translate("Scalar", "Escrevendo · segure para reconhecer uma forma"):"";
}
void CanvasItem::selectionUpdated(){
    selectedObjectsCacheValid_=false;
    if(affineSelectionPreview_){emit selectionChanged();update();return;}
    const auto& selected=selectedObjects();
    if(!selected.empty()){
        const bool intrinsic=selected.size()==1&&!std::holds_alternative<StrokeObject>(selected[0]);
        if(frameIds_!=selection_.ids()){frameIds_=selection_.ids();frameAngleOffset_=intrinsic?0:-objectAngle(selected[0]);}
        const double angle=objectAngle(selected[0])+(intrinsic?0:frameAngleOffset_);
        std::optional<Bounds> localBounds;
        const auto include=[&](Point p){p=rotatePoint(p,{},-angle);if(!localBounds)localBounds=Bounds{p.x,p.y,p.x,p.y};else{
            localBounds->left=std::min(localBounds->left,p.x);localBounds->right=std::max(localBounds->right,p.x);localBounds->top=std::min(localBounds->top,p.y);localBounds->bottom=std::max(localBounds->bottom,p.y);}};
        for(const auto& object:selected)std::visit([&](const auto& item){using T=std::decay_t<decltype(item)>;
            if constexpr(std::is_same_v<T,StrokeObject>){for(const auto& sample:item.samples)include(sample.position);}
            else if constexpr(std::is_same_v<T,ShapeObject>){for(auto p:shapeOutline(item))include(p);}
            else if constexpr(std::is_same_v<T,ImageObject>){for(auto p:visibleImageCorners(item))include(p);}
            else {for(auto p:item.corners)include(p);}
        },object);
        if(localBounds)selectionFrame_={rotatePoint({localBounds->left,localBounds->top},{},angle),localBounds->width(),localBounds->height(),angle};
    }else {frameIds_.clear();selectionFrame_={};frameAngleOffset_=0;}
    emit selectionChanged();update();
}
void CanvasItem::beginSelection(Point p,Qt::KeyboardModifiers modifiers){
    angleSnap_=modifiers.testFlag(Qt::ControlModifier);
    if(!controller_||!controller_->page())return;
    dragStart_=p;lastPan_=p;const double tolerance=12/(view_.pixelsPerMm*view_.zoom);handleIndex_=-1;
    resizeEdge_=-1;double nearest=12;
    const auto handles=selectionHandles();for(int i=0;i<handles.size();++i){const auto h=handles[i].toMap();const auto screen=view_.worldToScreen(p);
        const auto distance=length(screen-Point{h["x"].toDouble(),h["y"].toDouble()});
        if(distance<nearest){nearest=distance;handleIndex_=i;const auto type=h["type"].toString();resizeCorner_=h["index"].toInt();resizeEdge_=type=="resizeEdge"?resizeCorner_:-1;state_=type=="resize"||type=="resizeEdge"?State::Resizing:type=="rotate"?State::Rotating:State::EditingHandle;}}
    const auto local=rotatePoint(p-selectionFrame_.origin,{},-selectionFrame_.angle);
    if(handleIndex_<0&&selectedCount()>0&&!(modifiers&Qt::ShiftModifier)&&Bounds{0,0,selectionFrame_.width,selectionFrame_.height}.contains(local))state_=State::Moving;
    else if(handleIndex_<0){std::optional<CanvasObject> hit;const auto all=objects(*controller_->page());for(auto i=all.rbegin();i!=all.rend();++i)if(hitTest(*i,p,tolerance)&&hasVisibleInk(*i,p)){hit=*i;break;}
        if(hit){const auto id=objectId(*hit);if(modifiers&Qt::ShiftModifier){selection_.select(id,true);state_=State::Idle;selectionUpdated();return;}if(!selection_.contains(id))selection_.select(id);state_=State::Moving;}
        else {marqueeAdditive_=bool(modifiers&Qt::ShiftModifier);if(!marqueeAdditive_)selection_.clear();state_=State::Marquee;lastPan_=p;selectionUpdated();return;}}
    selectionUpdated();editBefore_=selectedObjects();editPreview_=editBefore_;editBounds_=selectedBounds();editFrame_=selectionFrame_;textResizeVisual_.reset();
    affineSelectionPreview_=editBefore_.size()>1&&(state_==State::Moving||state_==State::Resizing||state_==State::Rotating);
    // A masked image uses raster tiles. Translate their existing scene nodes
    // throughout the gesture instead of rebuilding every tile on each event.
    if(state_==State::Moving&&editBefore_.size()==1)if(const auto* image=std::get_if<ImageObject>(&editBefore_.front()))
        affineSelectionPreview_=image->eraseMask.has_value()||!image->erasedRegions.empty();
    selectionPreviewTransform_.reset();previewTransformCenter_={};previewTranslation_={};previewScale_=1;previewRotation_=0;
    if(editBefore_.size()==1)if(const auto* text=std::get_if<TextObject>(&editBefore_[0]))editTextSize_=textNaturalSize(*text);
    selectionUpdated();updateCursor();
}
void CanvasItem::updateSelection(Point p){
    if(state_==State::Marquee){
        lastPan_=p;
        if(!marqueeAdditive_&&controller_->page()->pdf&&length(p-dragStart_)*view_.pixelsPerMm*view_.zoom>2)
            requestPdfSelection(p,false);
        selectionUpdated();return;
    }
    const auto center=editFrame_.origin+rotatePoint({editFrame_.width/2,editFrame_.height/2},{},editFrame_.angle);
    if(state_==State::Rotating){
        const auto a=dragStart_-center,b=p-center;
        previewRotation_=std::atan2(b.y,b.x)-std::atan2(a.y,a.x);
        // Snap the selection's absolute orientation. A group keeps a single
        // rigid transform, preserving the angles and spacing between its objects.
        if(angleSnap_){const double step=std::numbers::pi/12;previewRotation_=std::round((editFrame_.angle+previewRotation_)/step)*step-editFrame_.angle;}
    }
    if(affineSelectionPreview_){
        lastPan_=p;previewTransformCenter_=editFrame_.origin+rotatePoint({editFrame_.width/2,editFrame_.height/2},{},editFrame_.angle);
        if(state_==State::Moving)previewTranslation_=p-dragStart_;
        else if(state_==State::Resizing){
            const bool right=resizeCorner_==0||resizeCorner_==3,bottom=resizeCorner_==0||resizeCorner_==1;
            previewTransformCenter_=editFrame_.origin+rotatePoint({right?0:editFrame_.width,bottom?0:editFrame_.height},{},editFrame_.angle);
            auto local=rotatePoint(p-previewTransformCenter_,{},-editFrame_.angle);local.x*=right?1:-1;local.y*=bottom?1:-1;
            previewScale_=std::min(std::clamp(local.x/std::max(.1,editFrame_.width),.05,20.),std::clamp(local.y/std::max(.1,editFrame_.height),.05,20.));
        }
        QTransform transform;transform.translate(previewTransformCenter_.x+previewTranslation_.x,previewTransformCenter_.y+previewTranslation_.y);transform.rotateRadians(previewRotation_);transform.scale(previewScale_,previewScale_);transform.translate(-previewTransformCenter_.x,-previewTransformCenter_.y);selectionPreviewTransform_=transform;
        const auto origin=transform.map(QPointF(editFrame_.origin.x,editFrame_.origin.y));
        selectionFrame_={{origin.x(),origin.y()},editFrame_.width*previewScale_,editFrame_.height*previewScale_,editFrame_.angle+previewRotation_};
        emit selectionChanged();update();return;
    }
    lastPan_=p;editPreview_=editBefore_;
    for(auto& o:editPreview_){
        if(state_==State::Moving)o=transformed(o,center,p-dragStart_);
        else if(state_==State::Resizing){
            const bool right=resizeEdge_>=0?resizeEdge_!=3:resizeCorner_==0||resizeCorner_==3,bottom=resizeEdge_>=0?resizeEdge_!=0:resizeCorner_==0||resizeCorner_==1;
            auto anchor=editFrame_.origin+rotatePoint({right?0:editFrame_.width,bottom?0:editFrame_.height},{},editFrame_.angle);
            auto local=rotatePoint(p-anchor,{},-editFrame_.angle);local.x*=right?1:-1;local.y*=bottom?1:-1;
            if(editBefore_.size()==1&&std::holds_alternative<TextObject>(o)){
                auto& text=std::get<TextObject>(o);const auto origin=text.corners[0];const auto edge=text.corners[1]-origin;
                const double gain=length(edge)/std::max(.1,editTextSize_.width()),angle=std::atan2(edge.y,edge.x);
                text.boxWidthMm=std::clamp(local.x/std::max(.01,gain),5.,10000.);
                text.boxHeightMm=std::clamp(local.y/std::max(.01,gain),5.,10000.);
                const auto size=textNaturalSize(text);const auto horizontal=rotatePoint({size.width()*gain,0},{},angle),vertical=rotatePoint({0,size.height()*gain},{},angle);
                const auto fixedCorner=text.corners[resizeCorner_];
                text.corners={origin,origin+horizontal,origin+horizontal+vertical,origin+vertical};
                const auto shift=fixedCorner-text.corners[resizeCorner_];for(auto& corner:text.corners)corner=corner+shift;
                ++text.properties.revision;
                textResizeVisual_=textVisual(text,std::clamp(view_.zoom*view_.pixelsPerMm*gain,1.,8.),controller_?controller_->pageColor():QColor{});
            }else if(auto* image=std::get_if<ImageObject>(&o)){
                // Corners scale uniformly around the opposite corner. Side
                // handles change only their own axis, including on rotated images.
                auto sx=resizeEdge_==0||resizeEdge_==2?1.:std::clamp(local.x/std::max(.1,editFrame_.width),.05,20.);
                auto sy=resizeEdge_==1||resizeEdge_==3?1.:std::clamp(local.y/std::max(.1,editFrame_.height),.05,20.);
                if(resizeEdge_<0){
                    const auto w=editFrame_.width,h=editFrame_.height;
                    sx=sy=std::clamp((local.x*w+local.y*h)/std::max(.01,w*w+h*h),.05,20.);
                }
                const auto map=[&](Point point){const auto p=rotatePoint(point-anchor,{},-editFrame_.angle);return anchor+rotatePoint({p.x*sx,p.y*sy},{},editFrame_.angle);};
                for(auto& point:image->corners)point=map(point);
                if(image->eraseMask)for(auto& point:image->eraseMask->corners)point=map(point);
                for(auto& erased:image->erasedRegions){erased.from=map(erased.from);erased.to=map(erased.to);erased.radius*=std::min(sx,sy);}
                ++image->properties.revision;
            }else{
                const auto sx=std::clamp(local.x/std::max(.1,editFrame_.width),.05,20.),sy=std::clamp(local.y/std::max(.1,editFrame_.height),.05,20.);
                const auto scale=std::min(sx,sy);o=transformed(o,anchor,{},scale,scale);
            }
        }
        else if(state_==State::Rotating)o=transformed(o,center,{},1,1,previewRotation_);
        else if(state_==State::EditingHandle){auto* shape=std::get_if<ShapeObject>(&o);if(!shape)continue;
            const auto handles=selectionHandles();if(handleIndex_<0||handleIndex_>=handles.size())continue;const auto handle=handles[handleIndex_].toMap();const auto type=handle["type"].toString();
            if(type=="vertex"){auto point=p;const int index=handle["index"].toInt();if(angleSnap_&&shape->kind==ShapeKind::Line&&shape->vertices.size()==2){const auto anchor=shape->vertices[1-index],delta=p-anchor;const double step=std::numbers::pi/12,angle=std::round(std::atan2(delta.y,delta.x)/step)*step;point=anchor+Point{std::cos(angle),std::sin(angle)}*length(delta);}shape->vertices[index]=point;}
            else if(type=="center")shape->center=p;
            else {const auto local=rotatePoint(p,shape->center,-shape->rotation)-shape->center;if(type=="radiusX")shape->radiusX=std::clamp(std::abs(local.x),0.2,5000.);else shape->radiusY=std::clamp(std::abs(local.y),0.2,5000.);if(shape->kind==ShapeKind::Circle)shape->radiusY=shape->radiusX;}
            ++shape->properties.revision;
        }
    }selectionUpdated();
}
void CanvasItem::commitSelection(){
    if(affineSelectionPreview_){
        for(std::size_t i=0;i<editBefore_.size();++i)editPreview_[i]=transformed(editBefore_[i],previewTransformCenter_,previewTranslation_,previewScale_,previewScale_,previewRotation_);
        affineSelectionPreview_=false;selectionPreviewTransform_.reset();
    }
    std::vector<ObjectChange> changes;
    for(std::size_t i=0;i<editBefore_.size();++i){
        bool changed=length(lastPan_-dragStart_)>0.01||(state_==State::Rotating&&std::abs(previewRotation_)>1e-12);
        // Ctrl can snap a segment even when the pointer has not moved.
        if(const auto* before=std::get_if<ShapeObject>(&editBefore_[i]);before&&before->kind==ShapeKind::Line)
            if(const auto* after=std::get_if<ShapeObject>(&editPreview_[i]))changed|=before->vertices!=after->vertices;
        if(changed)changes.push_back({editBefore_[i],editPreview_[i]});
    }
    if(controller_&&textResizeVisual_&&!changes.empty())controller_->cacheTextVisual(objectId(editPreview_[0]),*textResizeVisual_);
    state_=State::Idle;editBefore_.clear();editPreview_.clear();textResizeVisual_.reset();if(controller_)controller_->changeObjects(std::move(changes),CommandKind::TransformObject);selectionUpdated();
}
QString CanvasItem::selectedTextId() const {const auto& selected=selectedObjects();if(selected.size()==1&&std::holds_alternative<TextObject>(selected[0]))return QString::fromStdString(objectId(selected[0]));return {};}
void CanvasItem::editSelectedText(){const auto id=selectedTextId();if(!id.isEmpty())emit textRequested({},id);}
void CanvasItem::deleteSelection(){
    if(fragmentSelected()){commitFragment(true);return;}
    if(selectedGuide_=="protractor"){setProtractorVisible(false);setTool("select");selectedGuide_.clear();emit geometryToolsChanged();return;}
    if(selectedGuide_=="compass"){setCompassVisible(false);setTool("select");selectedGuide_.clear();emit geometryToolsChanged();return;}
    if(selectedGuide_=="ruler"){setRulerVisible(false);setTool("select");selectedGuide_.clear();emit geometryToolsChanged();return;}
    if(!controller_)return;std::vector<ObjectChange> changes;for(auto o:selectedObjects())changes.push_back({o,{}});selection_.clear();controller_->changeObjects(std::move(changes),CommandKind::DeleteObject);selectionUpdated();
}
void CanvasItem::finishMarquee(Point end){
    selection_.marquee(*controller_->page(),{std::min(dragStart_.x,end.x),std::min(dragStart_.y,end.y),
        std::max(dragStart_.x,end.x),std::max(dragStart_.y,end.y)},marqueeAdditive_,end.x<dragStart_.x);
    const auto ids=selection_.ids();
    for(const auto& id:ids)
        if(auto object=findObject(*controller_->page(),id);object&&!hasVisibleInk(*object))selection_.select(id,true);
    selectionUpdated();
}
void CanvasItem::clearPdfSelection(){
    ++pdfTextEpoch_;
    queuedPdfText_.reset();
    if(!pdfTextSelected())return;
    pdfText_={};
    pdfHighlightIds_.clear();
    emit selectionChanged();
}
void CanvasItem::requestPdfSelection(Point end,bool released){
    // Keep only the newest drag position; never build a queue of PDF parses.
    if(pdfTextBusy_){
        if(pdfTextRequestEpoch_==pdfTextEpoch_&&end==pdfTextEnd_){
            queuedPdfText_.reset();
            pdfTextReleased_=released;
        }else queuedPdfText_=std::make_pair(end,released);
        return;
    }
    if(!controller_||!controller_->page()||!controller_->page()->pdf)return;
    pdfTextBusy_=true;
    pdfTextRequestEpoch_=pdfTextEpoch_;
    pdfTextReleased_=released;
    pdfTextEnd_=end;
    const auto& page=*controller_->page();
    pdfTextWatcher_.setFuture(QtConcurrent::run(&pdfTextPool_,[pdf=*page.pdf,size=page.size,start=dragStart_,end]{
        return selectPdfText(pdf,size,start,end);
    }));
}
QVariantList CanvasItem::pdfSelectionRects() const {
    QVariantList result;
    for(const auto& r:pdfText_.lines){
        const auto a=view_.worldToScreen({r.left(),r.top()});
        const double scale=view_.zoom*view_.pixelsPerMm;
        result.append(QRectF(a.x,a.y,r.width()*scale,r.height()*scale));
    }
    return result;
}
static ShapeObject pdfLineBox(const QRectF& r,std::int64_t z){
    ShapeObject shape;
    shape.id=newId();shape.kind=ShapeKind::Rectangle;
    shape.properties.zIndex=z;
    shape.style.rgba=0;
    shape.vertices={{r.left(),r.top()},{r.right(),r.top()},{r.right(),r.bottom()},{r.left(),r.bottom()}};
    return shape;
}
void CanvasItem::cutSelection(){
    if(!pdfTextSelected()){
        if(!copySelection())return;
        if(fragmentSelected())commitFragment(true);else deleteSelection();
        return;
    }
    if(!controller_||!controller_->page()||controller_->documentBusy()||!copySelection())return;
    // The PDF is immutable. Cover only its selected lines, below board annotations.
    std::vector<ObjectChange> changes;
    for(const auto& line:pdfText_.lines){
        auto cover=pdfLineBox(line,-1);
        cover.fillRgba=0xffffffffu;
        cover.fillOpacity=1;
        changes.push_back({{},CanvasObject(std::move(cover))});
    }
    clearPdfSelection();
    controller_->changeObjects(std::move(changes),CommandKind::AddObject);
}
void CanvasItem::highlightPdfSelection(){
    if(!controller_||!controller_->page()||!pdfTextSelected()||tool_!="marker"||controller_->documentBusy())return;
    const bool recolor=pdfHighlighted();
    if(recolor&&pdfHighlightIds_.size()!=std::size_t(pdfText_.lines.size())){clearPdfSelection();return;}
    auto z=controller_->nextZIndex();
    std::vector<ObjectChange> changes;
    std::vector<std::string> ids;
    for(const auto& r:pdfText_.lines){
        ShapeObject shape;
        std::optional<CanvasObject> before;
        if(recolor){
            before=findObject(*controller_->page(),pdfHighlightIds_.at(ids.size()));
            if(!before||!std::holds_alternative<ShapeObject>(*before)){clearPdfSelection();return;}
            shape=std::get<ShapeObject>(*before);
            ++shape.properties.revision;
        }else shape=pdfLineBox(r,z++);
        shape.fillRgba=(std::uint32_t(markerColor_.rgb())<<8)|255u;
        shape.fillOpacity=markerOpacity_;
        ids.push_back(shape.id);
        changes.push_back({before,CanvasObject(std::move(shape))});
    }
    pdfHighlightIds_=std::move(ids);
    controller_->changeObjects(std::move(changes),recolor?CommandKind::ChangeStyle:CommandKind::AddObject);
    emit selectionChanged();
}
bool CanvasItem::copySelection(){
    if(pdfTextSelected()){
        QGuiApplication::clipboard()->setText(pdfText_.text);
        return true;
    }
    if(!controller_||!controller_->page())return false;
    auto selected=fragmentSelected()?std::vector<CanvasObject>{*fragmentImage_}:selectedObjects();if(selected.empty())return false;
    Page page;page.id=newId();page.size=controller_->page()->size;page.background=controller_->page()->background;
    for(auto& object:selected)std::visit([&](auto& item){
        using T=std::decay_t<decltype(item)>;
        if constexpr(std::is_same_v<T,StrokeObject>)page.strokes.push_back(std::move(item));
        else if constexpr(std::is_same_v<T,ShapeObject>)page.shapes.push_back(std::move(item));
        else if constexpr(std::is_same_v<T,ImageObject>)page.images.push_back(std::move(item));
        else page.texts.push_back(std::move(item));
    },object);
    Project project;project.id=newId();project.name="Clipboard";project.pages.push_back(std::move(page));
    const bool copied=setSelectionClipboard(std::move(project),fragmentSelected()?fragmentBitmap_:QImage{});
    if(!copied)controller_->reportClipboardStatus(QCoreApplication::translate("Scalar", "Não foi possível copiar. Tente novamente."));
    return copied;
}
void CanvasItem::pasteSelection(bool atContext){
    if(!controller_||!controller_->page())return;
    auto center=pastePosition();
    if(atContext&&contextPointerPosition_){const auto p=world(*contextPointerPosition_);center={p.x,p.y};}
    auto snapshot=selectionClipboardProject();
    if(!snapshot){
        const auto* mime=QGuiApplication::clipboard()->mimeData();
        if(!mime||!mime->hasFormat("application/x-scalar-selection")){
            if(controller_->documentBusy())controller_->reportClipboardStatus(QCoreApplication::translate("Scalar", "Aguarde o carregamento do quadro para colar a imagem."));
            else controller_->pasteImage(center);
            return;
        }
        auto loaded=ProjectStore::deserialize(mime->data("application/x-scalar-selection"));
        if(!loaded){controller_->reportClipboardStatus(QCoreApplication::translate("Scalar", "Não foi possível colar: %1").arg(loaded.error));return;}
        snapshot=std::make_shared<const Project>(std::move(loaded.project));
    }
    if(snapshot->pages.empty())return;
    disconnect(pendingPasteConnection_);pendingPasteConnection_={};
    if(controller_->documentBusy()){
        const auto pageId=controller_->page()->id;
        // Retain the clipboard at the time of the shortcut. The receiver
        // cancels this connection if the canvas is destroyed.
        pendingPasteConnection_=connect(controller_,&AppController::changed,this,[this,snapshot,center,pageId]{
            if(!controller_->page()||controller_->page()->id!=pageId){
                disconnect(pendingPasteConnection_);pendingPasteConnection_={};return;
            }
            if(controller_->documentBusy())return;
            disconnect(pendingPasteConnection_);pendingPasteConnection_={};
            pasteObjects(objects(snapshot->pages.front()),center);
            controller_->reportClipboardStatus(QCoreApplication::translate("Scalar", "Seleção colada."));
        });
        controller_->reportClipboardStatus(QCoreApplication::translate("Scalar", "Aguardando o carregamento para colar a seleção"));
        return;
    }
    pasteObjects(objects(snapshot->pages.front()),center);
}
void CanvasItem::pasteObjects(std::vector<CanvasObject> copied,QPointF center){
    if(copied.empty())return;
    // Keep relative geometry and center the pasted group under the mouse.
    auto box=bounds(copied.front());
    for(const auto& object:copied){const auto b=bounds(object);box.left=std::min(box.left,b.left);box.top=std::min(box.top,b.top);box.right=std::max(box.right,b.right);box.bottom=std::max(box.bottom,b.bottom);}
    const Point offset{center.x()-(box.left+box.right)/2,center.y()-(box.top+box.bottom)/2};
    std::stable_sort(copied.begin(),copied.end(),[](const auto& a,const auto& b){return properties(a).zIndex<properties(b).zIndex;});
    selection_.clear();std::vector<ObjectChange> changes;auto z=controller_->nextZIndex();
    changes.reserve(copied.size());
    for(auto& source:copied){auto object=transformed(source,{},offset);const auto id=newId();
        if(const auto* image=std::get_if<ImageObject>(&object)){
            const auto& png=*image->png;controller_->cacheImage(id,QImage::fromData(png.data(),int(png.size()),"PNG"));
        }
        std::visit([&](auto& item){item.id=id;item.properties.zIndex=z++;},object);
        changes.push_back({{},std::move(object)});selection_.select(id,true);
    }
    controller_->changeObjects(std::move(changes),CommandKind::AddObject);setTool("select");selectionUpdated();
}
void CanvasItem::duplicateSelection(){
    if(!controller_)return;std::vector<ObjectChange> changes;auto selected=selectedObjects();selection_.clear();auto z=controller_->nextZIndex();
    for(auto o:selected){o=transformed(o,{},{5,5});const auto id=newId();if(std::holds_alternative<ImageObject>(o)||std::holds_alternative<TextObject>(o))controller_->aliasImage(objectId(o),id);std::visit([&](auto& s){s.id=id;s.properties.zIndex=z++;},o);changes.push_back({{},o});selection_.select(id,true);}
    controller_->changeObjects(std::move(changes),CommandKind::AddObject);selectionUpdated();
}
void CanvasItem::moveSelectionLayer(bool forward){
    if(!controller_||!controller_->page()||state_!=State::Idle||!selectedCount())return;
    const auto before=objects(*controller_->page());auto ordered=before;bool moved=false;
    // Move each selected block by one neighbor, preserving its internal order.
    if(forward){
        for(std::size_t i=ordered.size();i>1;--i)
            if(selection_.contains(objectId(ordered[i-2]))&&!selection_.contains(objectId(ordered[i-1]))){std::swap(ordered[i-2],ordered[i-1]);moved=true;}
    }else{
        for(std::size_t i=1;i<ordered.size();++i)
            if(selection_.contains(objectId(ordered[i]))&&!selection_.contains(objectId(ordered[i-1]))){std::swap(ordered[i],ordered[i-1]);moved=true;}
    }
    if(!moved)return;
    std::vector<ObjectChange> changes;
    for(std::size_t i=0;i<ordered.size();++i){
        auto& object=ordered[i];auto& p=properties(object);
        if(p.zIndex==static_cast<int>(i))continue;
        const auto original=findObject(*controller_->page(),objectId(object));
        p.zIndex=static_cast<int>(i);++p.revision;changes.push_back({original,object});
    }
    controller_->changeObjects(std::move(changes),CommandKind::ChangeLayer);selectionUpdated();
}
void CanvasItem::recognizeSelection(){
    const auto& selected=selectedObjects();if(!controller_||selected.size()!=1||recognitionWatcher_.isRunning())return;
    if(const auto* s=std::get_if<StrokeObject>(&selected[0])){
        current_=*s;requestEpoch_=++inputEpoch_;state_=State::Idle;
        const auto snapshot=*s;const auto page=controller_->page()?*controller_->page():Page{};
        recognitionWatcher_.setFuture(QtConcurrent::run([snapshot,page]{return recognizeShape(snapshot,page);}));
    }
}
void CanvasItem::setSelectedFill(double opacity){
    if(!controller_)return;std::vector<ObjectChange> changes;for(auto o:selectedObjects()){auto before=o;if(auto* s=std::get_if<ShapeObject>(&o)){s->fillOpacity=std::clamp(opacity,0.,1.);++s->properties.revision;changes.push_back({before,o});}}
    controller_->changeObjects(std::move(changes),CommandKind::ChangeStyle);selectionUpdated();
}
void CanvasItem::setSelectedFillColor(const QColor& color){
    if(!controller_||!color.isValid())return;std::vector<ObjectChange> changes;
    for(auto object:selectedObjects())if(auto* shape=std::get_if<ShapeObject>(&object);shape&&shape->kind!=ShapeKind::Line){
        auto before=object;shape->fillRgba=(std::uint32_t(color.red())<<24)|(std::uint32_t(color.green())<<16)|(std::uint32_t(color.blue())<<8)|255;
        ++shape->properties.revision;changes.push_back({before,object});
    }
    controller_->changeObjects(std::move(changes),CommandKind::ChangeStyle);selectionUpdated();
}
void CanvasItem::setSelectedColor(const QColor& color){
    if(!controller_||!color.isValid())return;
    const auto rgb=(std::uint32_t(color.red())<<24)|(std::uint32_t(color.green())<<16)|(std::uint32_t(color.blue())<<8);
    std::vector<ObjectChange> changes;
    for(auto object:selectedObjects()){
        if(std::holds_alternative<ImageObject>(object))continue;
        auto before=object;
        const auto* stroke=std::get_if<StrokeObject>(&object);
        const auto alpha=stroke&&stroke->marker ? stroke->style.rgba&255 : 255;
        std::visit([&](auto& s){
            if constexpr(!std::is_same_v<std::decay_t<decltype(s)>,ImageObject>){
                s.style.rgba=rgb|alpha;
                if constexpr(std::is_same_v<std::decay_t<decltype(s)>,TextObject>)for(auto& span:s.formats)span.rgba.reset();
                ++s.properties.revision;
            }
        },object);
        changes.push_back({before,object});
    }
    controller_->changeObjects(std::move(changes),CommandKind::ChangeStyle);selectionUpdated();
}
void CanvasItem::setSelectedWidth(double width){
    if(!controller_)return;std::vector<ObjectChange> changes;for(auto o:selectedObjects()){if(std::holds_alternative<ImageObject>(o))continue;auto before=o;std::visit([&](auto& s){if constexpr(!std::is_same_v<std::decay_t<decltype(s)>,ImageObject>){s.style.maxWidthMm=std::clamp(width,0.2,5.);s.style.minWidthMm=std::min(s.style.minWidthMm,s.style.maxWidthMm);++s.properties.revision;}},o);changes.push_back({before,o});}
    controller_->changeObjects(std::move(changes),CommandKind::ChangeStyle);selectionUpdated();
}
}
