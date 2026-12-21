#include "CanvasItem.h"
#include "tools/StrokeEraser.h"
#include "rendering/StrokeMesh.h"
#include "clipboard/ImageImporter.h"
#include "input/InputDiagnostics.h"
#include "input/CanvasCursor.h"
#include <QJsonArray>
#include <QtConcurrent>
#include <QKeyEvent>
#include <QWheelEvent>
#include <QTouchEvent>
#include <QLineF>
#include <QNativeGestureEvent>
#include <QHoverEvent>
#include <QCursor>
#include <QPainter>
#include <QGuiApplication>
#include <QStyleHints>
#include <QDropEvent>
#include <QMimeData>
#include <functional>
#include <utility>
namespace scalar {
namespace {
const QCursor& pdfInkCursor(){
    // Opaque two-tone edges stay visible over both paper and dark artwork.
    static const QCursor cursor=[]{
        QPixmap bitmap(33,33);
        bitmap.fill(Qt::transparent);
        QPainter painter(&bitmap);
        for(int width:{3,1}){
            painter.setPen(QPen(width==3?Qt::white:Qt::black,width,Qt::SolidLine,Qt::SquareCap));
            for(int direction:{-1,1}){
                painter.drawLine(16+direction*4,16,16+direction*13,16);
                painter.drawLine(16,16+direction*4,16,16+direction*13);
            }
        }
        painter.end();
        return QCursor(bitmap,16,16);
    }();
    return cursor;
}
class TabletEventTrace {
public:
    TabletEventTrace(CanvasItem* canvas,const QTabletEvent* event,QPointF local):canvas_(canvas),event_(event),local_(local){
        if(!InputDiagnostics::enabled())return;
        beforeTool_=canvas->tool();beforeVisible_=canvas->eraserVisible();beforePosition_=canvas->eraserPosition();timer_.start();
    }
    ~TabletEventTrace(){
        if(!timer_.isValid())return;
        const auto duration=timer_.nsecsElapsed()/1000;
        const auto after=canvas_->eraserPosition();
        InputDiagnostics::write({{"phase","tablet"},{"duration_us",double(duration)},
            {"event",int(event_->type())},{"timestamp",double(event_->timestamp())},
            {"device",event_->pointingDevice()?event_->pointingDevice()->name():QString{}},
            {"pointer",int(event_->pointerType())},{"button",int(event_->button())},{"buttons",int(event_->buttons().toInt())},
            {"pressure",event_->pressure()},{"local",QJsonArray{local_.x(),local_.y()}},
            {"global",QJsonArray{event_->globalPosition().x(),event_->globalPosition().y()}},
            {"tool_before",beforeTool_},{"tool_after",canvas_->tool()},
            {"visible_before",beforeVisible_},{"visible_after",canvas_->eraserVisible()},
            {"cursor_before",QJsonArray{beforePosition_.x(),beforePosition_.y()}},
            {"cursor_after",QJsonArray{after.x(),after.y()}},{"drawing",canvas_->drawing()}});
    }
private:
    CanvasItem* canvas_;
    const QTabletEvent* event_;
    QPointF local_,beforePosition_;
    QString beforeTool_;
    bool beforeVisible_=false;
    QElapsedTimer timer_;
};
Qt::CursorShape selectionResizeCursor(double degrees){
    const int direction=(int(std::round(std::remainder(degrees,180.)/45))+5)%4;
    constexpr Qt::CursorShape cursors[]={Qt::SizeHorCursor,Qt::SizeFDiagCursor,Qt::SizeVerCursor,Qt::SizeBDiagCursor};
    return cursors[direction];
}
template<class Object> void appendErasedRegion(Object& object,Point from,Point to,double radius,bool restore){
    if(!object.erasedRegions.empty()){
        auto& previous=object.erasedRegions.back();
        if(previous.restore==restore&&previous.radius==radius&&length(previous.to-from)<1e-8&&distanceToSegment(previous.to,previous.from,to)<1e-6){
            if(previous.to!=to){previous.to=to;++object.properties.revision;}
            return;
        }
    }
    object.erasedRegions.push_back({from,to,radius,restore});++object.properties.revision;
}
class TabletProximityFilter final : public QObject {
public:
    TabletProximityFilter(CanvasItem* parent,std::function<void(bool)> proximity):QObject(parent),canvas_(parent),proximity_(std::move(proximity)){}
protected:
    bool eventFilter(QObject*,QEvent* event) override {
        if(event->type()==QEvent::TabletEnterProximity||event->type()==QEvent::TabletLeaveProximity){
            TabletEventTrace trace(canvas_,static_cast<QTabletEvent*>(event),{});proximity_(event->type()==QEvent::TabletEnterProximity);
        }
        return false;
    }
private:
    CanvasItem* canvas_;
    std::function<void(bool)> proximity_;
};
}
CanvasItem::CanvasItem(QQuickItem* parent):QQuickItem(parent){
    pdfTextPool_.setMaxThreadCount(1);
    connect(&pdfTextWatcher_,&QFutureWatcher<PdfTextSelection>::finished,this,[this]{
        pdfTextBusy_=false;
        if(pdfTextRequestEpoch_==pdfTextEpoch_&&controller_&&controller_->page()&&
           !(queuedPdfText_&&queuedPdfText_->second)){
            pdfText_=pdfTextWatcher_.result();
            if(pdfTextReleased_&&!pdfTextSelected())finishMarquee(pdfTextEnd_);
            else emit selectionChanged();
        }
        if(auto next=std::exchange(queuedPdfText_,{}))requestPdfSelection(next->first,next->second);
    });
    pointerCursor_=new CanvasCursor(this);
    connect(this,&CanvasItem::drawingChanged,this,[this]{if(controller_)controller_->setInkActive(drawing());});
    if(InputDiagnostics::enabled()){
        auto* heartbeat=new QTimer(this);heartbeat->setInterval(16);
        auto last=std::make_shared<QElapsedTimer>();last->start();
        connect(heartbeat,&QTimer::timeout,this,[last]{const auto elapsed=last->nsecsElapsed()/1000;last->restart();if(elapsed>50000)InputDiagnostics::write({{"phase","gui-stall"},{"duration_us",double(elapsed)}});});
        heartbeat->start();
    }
    if(auto* app=QGuiApplication::instance())app->installEventFilter(new TabletProximityFilter(this,[this](bool entered){
        tabletInProximity_=entered;
        if(!entered){pointerCursor_->clearTablet();tabletButtons_=Qt::NoButton;setTabletEraser(false);eraserCursorVisible_=false;emit selectionChanged();}
    }));
    setFlag(ItemHasContents,true);setFlag(ItemIsFocusScope,true);setAcceptedMouseButtons(Qt::LeftButton|Qt::MiddleButton|Qt::RightButton);setAcceptTouchEvents(true);setAcceptHoverEvents(true);setClip(true);
    setCursor(QCursor(Qt::CrossCursor));
    holdTimer_.setSingleShot(true);connect(&holdTimer_,&QTimer::timeout,this,&CanvasItem::beginRecognition);
    connect(this,&QQuickItem::enabledChanged,this,[this]{if(!isEnabled())smoothShortcutKey_=0;});
    connect(this,&QQuickItem::visibleChanged,this,[this]{if(!isVisible())smoothShortcutKey_=0;});
    viewRefinementTimer_.setSingleShot(true);viewRefinementTimer_.setInterval(150);
    connect(&viewRefinementTimer_,&QTimer::timeout,this,[this]{
        if(controller_){const auto scale=view_.pixelsPerMm*view_.zoom*(window()?window()->devicePixelRatio():1);controller_->refreshTextTextures(scale);controller_->refreshPdf(scale);}
        update();
    });
    connect(&recognitionWatcher_,&QFutureWatcher<RecognitionResult>::finished,this,[this]{
        if(requestEpoch_!=inputEpoch_||!controller_)return;auto result=recognitionWatcher_.result();if(!result.shape)return;
        if(state_==State::Drawing||state_==State::PossibleHold){previewShape_=*result.shape;if(recognitionDashed_||shiftHeld_)previewShape_->style.pattern=LinePattern::Dashed;state_=State::ShapePreview;emit drawingChanged();if(previewShape_->kind==ShapeKind::Line)updateRecognizedLine(lastPan_);else selectionUpdated();}
        else if(state_==State::Idle&&controller_->page()){
            if(auto before=findObject(*controller_->page(),current_.id);before&&std::holds_alternative<StrokeObject>(*before)&&properties(*before).revision==current_.properties.revision){controller_->changeObjects({{before,CanvasObject(*result.shape)}},CommandKind::ConvertStrokeToShape);selectionUpdated();}
        }
    });
    connect(this,&QQuickItem::enabledChanged,this,[this]{if(!isEnabled()){pointerCursor_->clearTablet();tabletInProximity_=false;tabletButtons_=Qt::NoButton;space_=false;if(state_!=State::Idle||!fragmentSelected())cancelStroke();setTemporaryHand(false);setTabletEraser(false);}updateCursor();});
    connect(this,&QQuickItem::visibleChanged,this,[this]{if(!isVisible()){pointerCursor_->clearTablet();tabletInProximity_=false;tabletButtons_=Qt::NoButton;space_=false;cancelStroke();setTemporaryHand(false);setTabletEraser(false);}});
    const auto attachWindow=[this](QQuickWindow* w){
        disconnect(handFocusConnection_);
        if(filteredWindow_)filteredWindow_->removeEventFilter(this);
        filteredWindow_=w;if(w)w->installEventFilter(this);
        if(w)handFocusConnection_=connect(w,&QQuickWindow::activeFocusItemChanged,this,[this]{if(textInputFocused())setTemporaryHand(false);});
    };
    connect(this,&QQuickItem::windowChanged,this,attachWindow);
    if(window())attachWindow(window());
}
CanvasItem::~CanvasItem(){
    delete pointerCursor_;pointerCursor_=nullptr;
    if(imageCropping_&&controller_)controller_->cacheImage(cropImageId_,cropDisplayBitmap_);
    disconnect(this,nullptr,this,nullptr);
    if(controller_&&drawing())controller_->setInkActive(false);
    if(filteredWindow_){filteredWindow_->removeEventFilter(this);disconnect(filteredWindow_,nullptr,this,nullptr);}
}
void CanvasItem::setController(AppController* c){
    selectedObjectsCacheValid_=false;
    imageVisibleExtents_.clear();
    if(controller_==c)return;disconnect(pendingPasteConnection_);pendingPasteConnection_={};cancelImageCrop();if(controller_)disconnect(controller_,nullptr,this,nullptr);controller_=c;viewPageId_.clear();magneticPage_=nullptr;magneticRevision_=~std::uint64_t(0);compassMagnet_.reset();rulerMagnet_.reset();
    if(c)connect(c,&AppController::documentChanged,this,[this]{
        struct SelectionRevision {std::string id;std::size_t kind;std::uint64_t revision;};
        std::vector<SelectionRevision> previouslySelected;previouslySelected.reserve(selectedObjectsCache_.size());
        for(const auto& object:selectedObjectsCache_)previouslySelected.push_back({objectId(object),object.index(),properties(object).revision});
        cancelImageCrop();
        if(compassMagnet_||rulerMagnet_||protractorMagnet_){protractorMagnet_.reset();compassMagnet_.reset();rulerMagnet_.reset();emit geometryToolsChanged();}
        // An external edit/undo invalidates the gesture's spatial snapshot.
        // commitErase switches to Idle before publishing its own changes.
        if(state_==State::Erasing||affineSelectionPreview_)cancelStroke();
        if(fragmentSelected()||state_==State::SelectingFragment||state_==State::MovingFragment)clearFragment();
        if(controller_->page()){
            selection_.prune(*controller_->page());const auto ids=selection_.ids();
            for(const auto& id:ids)if(auto object=findObject(*controller_->page(),id)){
                const auto previous=std::find_if(previouslySelected.begin(),previouslySelected.end(),[&](const auto& item){return item.id==id;});
                // Zoom can asynchronously refresh other objects' textures. An
                // unchanged selection must not depend on those render updates.
                const bool changed=previous==previouslySelected.end()||previous->kind!=object->index()||previous->revision!=properties(*object).revision;
                if(!properties(*object).visible||(changed&&!hasVisibleInk(*object)))selection_.select(id,true);
            }
        }else selection_.clear();selectionUpdated();update();
    });
    if(c)connect(c,&AppController::pageChanged,this,[this]{clearPdfSelection();disconnect(pendingPasteConnection_);pendingPasteConnection_={};cancelStroke();resetGeometryTools();selection_.clear();selectionUpdated();restorePageView();});
    if(c)connect(c,&AppController::preferencesChanged,this,&CanvasItem::penChanged);
    if(c)connect(c,&AppController::imagesImported,this,[this](const QStringList& ids){
        if(ids.isEmpty())return;
        setTool("select");selection_.clear();
        for(const auto& id:ids)selection_.select(id.toStdString(),true);
        selectionUpdated();if(isVisible())forceActiveFocus();
    });
    if(c&&c->pageColor().lightness()<128)setPenColor(QColor("#f4f4f5"));emit controllerChanged();update();
}
void CanvasItem::setTool(const QString& t){
    InputDiagnosticSpan diagnostic("tool-switch");
    if(t!="fragment"&&t!="protractor"&&t!="ruler"&&t!="compass"&&t!="text"&&t!="eraser"&&t!="pen"&&t!="marker"&&t!="hand"&&t!="select"&&t!="line"&&t!="circle"&&t!="ellipse"&&t!="triangle"&&t!="rectangle")return;
    if(t==tool_)return;
    if(t!="marker"&&t!="hand"&&t!="select")clearPdfSelection();
    // Selecting the current tool leaves contact uninterrupted. Switching away
    // from ink finishes it with its original tool, pressure and smoothing.
    if(state_==State::DrawingCompass)finishGeometryPointer();
    else if(drawing()){if(!current_.samples.empty())endPointer(current_.samples.back());else commit();}
    else if(state_==State::Erasing)commitErase();
    else if(geometryGesture())finishGeometryPointer();
    handToolBefore_.clear();tabletToolBefore_.clear();cancelStroke();selectedGuide_.clear();tool_=t;updateCursor();if(t=="ruler"||t=="compass"||t=="protractor"){selection_.clear();selectionUpdated();}if(t=="protractor")setProtractorVisible(true);if(t=="ruler")setRulerVisible(true);if(t=="compass")setCompassVisible(true);emit geometryToolsChanged();emit toolChanged();emit drawingChanged();
}
void CanvasItem::setPenColor(const QColor& c){if(!c.isValid())return;color_=c;style_.rgba=(std::uint32_t(c.red())<<24)|(std::uint32_t(c.green())<<16)|(std::uint32_t(c.blue())<<8)|255;emit penChanged();}
void CanvasItem::setPenWidth(double w){style_.maxWidthMm=std::clamp(w,0.1,5.0);style_.minWidthMm=std::min(0.15,style_.maxWidthMm);emit penChanged();}
void CanvasItem::setShortenGuidedStroke(bool value){
    if(!controller_||value==shortenGuidedStroke())return;
    cancelStroke();controller_->setShortenGuidedStroke(value);
}
void CanvasItem::trimGuidedStroke(Point position){
    if(!shortenGuidedStroke()||current_.samples.size()<=guidedStart_+1)return;
    const auto coordinate=[this](Point p){return guidedArc_?protractor_.arcAngle(p):ruler_.local(p).x;};
    const double start=coordinate(current_.samples[guidedStart_].position);
    const double last=coordinate(current_.samples.back().position),next=coordinate(position);
    const double direction=last>=start?1.:-1.;
    if((next-last)*direction>=0)return;
    const double remaining=std::max(0.,(next-start)*direction);
    const auto previousSize=current_.samples.size();
    while(current_.samples.size()>guidedStart_+1&&
          (coordinate(current_.samples.back().position)-start)*direction>=remaining-1e-9)
        current_.samples.pop_back();
    // The live renderer seals immutable chunks. Retraction invalidates them,
    // even when the next append restores the previous sample count.
    if(current_.samples.size()!=previousSize)current_.id=newId();
}
void CanvasItem::setPressureGamma(double g){style_.gamma=std::clamp(g,0.3,3.0);emit penChanged();}
QString CanvasItem::shapeLineStyle() const {return manualShapePattern_==LinePattern::Dashed?"dashed":manualShapePattern_==LinePattern::Dotted?"dotted":"solid";}
void CanvasItem::setShapeLineStyle(const QString& value){
    if(value!="solid"&&value!="dashed"&&value!="dotted")return;
    manualShapePattern_=value=="dashed"?LinePattern::Dashed:value=="dotted"?LinePattern::Dotted:LinePattern::Solid;
    emit penChanged();
}
QString CanvasItem::penLineStyle() const {return style_.pattern==LinePattern::Dashed?"dashed":style_.pattern==LinePattern::Dotted?"dotted":"solid";}
void CanvasItem::setPenLineStyle(const QString& value){
    if(value!="solid"&&value!="dashed"&&value!="dotted")return;
    style_.pattern=value=="dashed"?LinePattern::Dashed:value=="dotted"?LinePattern::Dotted:LinePattern::Solid;emit penChanged();
}
void CanvasItem::viewUpdated(bool interactive){
    if(controller_&&!viewPageId_.isEmpty())controller_->rememberPageView(viewPageId_,{view_.zoom,view_.screenToWorld({width()/2,height()/2})});
    if(viewportResizing_)viewRefinementTimer_.stop();
    else if(interactive)viewRefinementTimer_.start();
    else {viewRefinementTimer_.stop();if(controller_){const auto scale=view_.pixelsPerMm*view_.zoom*(window()?window()->devicePixelRatio():1);controller_->refreshTextTextures(scale);controller_->refreshPdf(scale);}}
    update();emit viewChanged();emit selectionChanged();emit geometryToolsChanged();
}
void CanvasItem::setViewportResizing(bool value){
    if(viewportResizing_==value)return;
    viewportResizing_=value;
    if(value){viewRefinementTimer_.stop();update();}
    else viewUpdated();
    emit viewportResizingChanged();
}
void CanvasItem::restorePageView(){
    if(!controller_||!controller_->page()){viewPageId_.clear();return;}
    if(width()<1||height()<1)return;
    const auto id=QString::fromStdString(controller_->page()->id);
    if(id==viewPageId_)return;
    const bool first=viewPageId_.isEmpty();viewPageId_=id;
    if(const auto saved=controller_->sessionPageView(id)){
        view_.zoom=saved->zoom;view_.pan={width()/2-saved->center.x*view_.pixelsPerMm*view_.zoom,height()/2-saved->center.y*view_.pixelsPerMm*view_.zoom};
        viewUpdated(false);
    }else if(first)fitPage();
    else {
        const auto area=pageRenderBounds(*controller_->page());const double scale=view_.pixelsPerMm*view_.zoom;
        view_.pan={std::max(40.,(width()-area.width()*scale)/2)-area.left*scale,40-area.top*scale};
        viewUpdated(false);
    }
}
void CanvasItem::alignPageToViewport(QPointF origin,double pageWidth){
    if(!controller_||!controller_->page()||controller_->pageInfinite()||pageWidth<=0)return;
    viewPageId_=QString::fromStdString(controller_->page()->id);
    view_.zoom=std::clamp(pageWidth/(controller_->pageWidth()*view_.pixelsPerMm),.05,8.);
    view_.pan={origin.x(),origin.y()};
    viewUpdated(false);
}
void CanvasItem::fitPage(){
    if(!controller_||!controller_->active()||width()<1||height()<1)return;
    viewPageId_=QString::fromStdString(controller_->page()->id);
    cancelStroke();const double margin=40;
    const auto area=pageRenderBounds(*controller_->page());
    view_.zoom=std::clamp(std::min((width()-margin*2)/(area.width()*view_.pixelsPerMm),(height()-margin*2)/(area.height()*view_.pixelsPerMm)),0.05,8.0);
    const auto center=area.center();view_.pan={width()/2-center.x*view_.pixelsPerMm*view_.zoom,height()/2-center.y*view_.pixelsPerMm*view_.zoom};viewUpdated(false);
}
void CanvasItem::zoomBy(double f){if(drawing()||state_==State::Erasing)return;view_.zoomAt({width()/2,height()/2},f);viewUpdated();}
bool CanvasItem::setZoom(double value){
    if(!std::isfinite(value)||value<.05||value>8||drawing()||state_==State::Erasing)return false;
    view_.zoomAt({width()/2,height()/2},value/view_.zoom);viewUpdated();return true;
}
void CanvasItem::importDroppedImages(const QVariantList& urls,const QString& html,QPointF position){
    // Browser drags may carry a link URL and the actual image in text/html.
    // Prefer the image source so linked thumbnails don't import the target page.
    const auto sources=imageDropSources(urls,html);importImagesAt(sources,position);
}
void CanvasItem::begin(PointerSample s){
    if(!controller_||!controller_->active())return;
    if(!controller_->pageInfinite()&&(s.position.x<0||s.position.y<0||s.position.x>controller_->pageWidth()||s.position.y>controller_->pageHeight()))return;
    selection_.clear();selectionUpdated();++inputEpoch_;holdTimer_.stop();previewShape_.reset();
    guidedArcBoundary_.reset();
    guidedStart_=0;
    guidedArc_=protractorVisible_&&tool_=="pen"&&protractor_.nearArc(s.position,rulerSnapDistance_);
    if(guidedArc_)s.position=protractor_.at(protractor_.arcAngle(s.position));
    guidedEdge_.reset();if(!guidedArc_&&rulerVisible_&&rulerSnap_&&tool_=="pen"){guidedEdge_=ruler_.nearEdge(s.position,rulerSnapDistance_);if(guidedEdge_)s.position=ruler_.project(s.position,*guidedEdge_);}
    auto ink=style_;if(tool_=="marker"){ink.rgba=(std::uint32_t(markerColor_.red())<<24)|(std::uint32_t(markerColor_.green())<<16)|(std::uint32_t(markerColor_.blue())<<8)|std::uint32_t(std::lround(markerOpacity_*255));ink.minWidthMm=ink.maxWidthMm=markerWidth_;ink.pattern=LinePattern::Solid;}
    smoothFreehand_=!rulerVisible_&&!protractorVisible_&&(tool_=="pen"||tool_=="marker");
    smoothOnlyStroke_=smoothShortcutKey_!=0&&tool_=="pen"&&!guidedArc_&&!guidedEdge_;holdSmoothApplied_=false;beforeHoldSmoothing_.clear();
    recognitionDashed_=false;input_.reset();current_={newId(),ink,{input_.filter(s,smoothFreehand_)}};holdAnchor_=lastPan_=s.position;
    freehandSamples_=current_.samples;
    liveCurveStableSamples_=current_.samples.size();
    liveCurveReleasePrefix_=1;liveCurveReleaseSegment_=0;
    current_.marker=tool_=="marker";
    state_=State::Drawing;
    if(!guidedArc_&&!guidedEdge_&&(tool_=="pen"||current_.marker)&&(controller_->recognitionEnabled()||smoothOnlyStroke_))
        holdTimer_.start(controller_->holdDelay());
    emit drawingChanged();update();
}
void CanvasItem::append(PointerSample s){
    if(!drawing())return;
    lastPan_=s.position;
    if(state_==State::ShapePreview){updateRecognizedLine(s.position);return;}
    const bool usesRuler=rulerVisible_&&tool_=="pen";
    if(protractorVisible_&&tool_=="pen"&&!guidedEdge_&&!guidedArc_){
        const auto entry=current_.samples.empty()?std::optional<Point>{}:protractor_.entryPoint(current_.samples.back().position,s.position);
        if(entry||protractor_.nearArc(s.position,rulerSnapDistance_)){
            guidedArc_=true;holdTimer_.stop();++inputEpoch_;state_=State::Drawing;
            auto contact=s;contact.position=protractor_.at(protractor_.arcAngle(entry.value_or(s.position)));
            current_.samples.push_back(input_.filter(contact,false));
            guidedStart_=current_.samples.size()-1;
        }
    }
    if(guidedArc_){
        // Retain the same contour until release, including pointer drift and reversal.
        double a=protractor_.arcAngle(current_.samples.back().position);
        const auto local=protractor_.local(s.position);
        double b=protractor_.arcAngle(s.position);
        // Below the baseline, nearest-point projection switches between the
        // two ends at the center. Keep the end we actually reached instead of
        // interpreting that switch as a sweep across the whole semicircle.
        if(local.y>0&&!guidedArcBoundary_)guidedArcBoundary_=a<std::numbers::pi/2?0.:std::numbers::pi;
        if(guidedArcBoundary_){
            if(local.y<=0&&std::abs(b-*guidedArcBoundary_)<std::numbers::pi/2)guidedArcBoundary_.reset();
            else b=*guidedArcBoundary_;
        }
        if(length(local)<1e-6)b=a;
        trimGuidedStroke(protractor_.at(b));
        a=protractor_.arcAngle(current_.samples.back().position);
        if(std::abs(b-a)<1e-9){update();return;}
        const int steps=std::max(1,int(std::ceil(std::abs(b-a)*protractor_.radiusMm/.3)));
        for(int i=1;i<=steps;++i){auto point=s;point.position=protractor_.at(a+(b-a)*i/steps);current_.samples.push_back(input_.filter(point,false));}
        update();return;
    }
    if(usesRuler&&rulerSnap_&&!guidedEdge_){
        // Catch the first crossed edge even when input events skip over the ruler.
        const auto entry=current_.samples.empty()?std::optional<Point>{}:ruler_.entryPoint(current_.samples.back().position,s.position);
        guidedEdge_=entry?ruler_.nearEdge(*entry,1e-6):ruler_.nearEdge(s.position,rulerSnapDistance_);
        if(guidedEdge_){
            holdTimer_.stop();++inputEpoch_;state_=State::Drawing;
            if(entry){
                auto contact=s;contact.position=ruler_.project(*entry,*guidedEdge_);
                contact=input_.filter(contact,false);
                if(length(contact.position-current_.samples.back().position)>.005)current_.samples.push_back(contact);
            }
            guidedStart_=current_.samples.size()-1;
        }
    }
    // Once an edge is reached, keep it until release regardless of cursor drift.
    if(guidedEdge_){s.position=ruler_.project(s.position,*guidedEdge_);trimGuidedStroke(s.position);}
    // Stop at the physical edge, including fast moves that cross the entire ruler.
    if(usesRuler&&!guidedEdge_&&!current_.samples.empty()){
        if(const auto entry=ruler_.entryPoint(current_.samples.back().position,s.position)){
            s.position=*entry;s=input_.filter(s);
            if(length(s.position-current_.samples.back().position)>0.005)current_.samples.push_back(s);
            commit();return;
        }
    }
    const auto rawPosition=s.position;
    s=input_.filter(s,smoothFreehand_);
    auto& samples=smoothFreehand_?freehandSamples_:current_.samples;
    const bool added=samples.empty()||length(s.position-samples.back().position)>0.005;
    if(added&&!beforeHoldSmoothing_.empty()){current_.samples=std::move(beforeHoldSmoothing_);beforeHoldSmoothing_.clear();++current_.properties.revision;}
    if(added)samples.push_back(s);
    if(smoothFreehand_&&added){
        if(!current_.marker){
            // Finalize one segment once its five-point smoothing window is complete.
            // A new input point never rebuilds the already smoothed prefix.
            current_.samples.resize(liveCurveStableSamples_);
            if(samples.size()>=5){
                liveCurveReleasePrefix_=liveCurveStableSamples_;liveCurveReleaseSegment_=samples.size()-5;
                appendSmoothStrokeSegment(samples,samples.size()-5,current_.samples);liveCurveStableSamples_=current_.samples.size();
            }
            for(std::size_t segment=samples.size()>4?samples.size()-4:0;segment+1<samples.size();++segment)
                appendSmoothStrokeSegment(samples,segment,current_.samples);
        }else current_.samples.push_back(samples.back());
    }
    if(!guidedArc_&&!guidedEdge_&&(tool_=="pen"||current_.marker)&&controller_&&(controller_->recognitionEnabled()||smoothOnlyStroke_)&&!current_.samples.empty()){
        if(length(rawPosition-holdAnchor_)>0.6){holdAnchor_=rawPosition;holdTimer_.start(controller_->holdDelay());state_=State::PossibleHold;++inputEpoch_;}
        else if(!holdTimer_.isActive()&&state_!=State::PossibleHold){holdTimer_.start(controller_->holdDelay());state_=State::PossibleHold;}
    }
    update();
}
void CanvasItem::updateRecognizedLine(Point end){
    if(!previewShape_||previewShape_->kind!=ShapeKind::Line||previewShape_->vertices.size()!=2)return;
    lastPan_=end;
    if(angleSnap_){const auto start=previewShape_->vertices[0],delta=end-start;const double step=std::numbers::pi/12,angle=std::round(std::atan2(delta.y,delta.x)/step)*step;end=start+Point{std::cos(angle),std::sin(angle)}*length(delta);}
    previewShape_->vertices[1]=end;selectionUpdated();
}
void CanvasItem::beginRecognition(){
    if(!controller_||(state_!=State::Drawing&&state_!=State::PossibleHold)||current_.samples.empty()||guidedArc_||guidedEdge_)return;
    if(smoothOnlyStroke_){
        if(!beforeHoldSmoothing_.empty())return;
        beforeHoldSmoothing_=current_.samples;
        current_.samples=smoothHeldStrokeSamples(smoothFreehand_?freehandSamples_:current_.samples);
        holdSmoothApplied_=true;++current_.properties.revision;++inputEpoch_;emit drawingChanged();update();return;
    }
    if(!controller_->recognitionEnabled()||isRepetitiveInk(current_))return;
    if(recognitionWatcher_.isRunning()){holdTimer_.start(100);return;}
    recognitionDashed_=shiftHeld_;requestEpoch_=inputEpoch_;const auto snapshot=current_;
    const auto page=controller_->page()?*controller_->page():Page{};
    recognitionWatcher_.setFuture(QtConcurrent::run([snapshot,page]{
        if(auto angle=recognizeRightAngle(page,snapshot))return RecognitionResult{angle,.95};
        return recognizeShape(snapshot,page);
    }));
}
void CanvasItem::commit(){
    beforeHoldSmoothing_.clear();
    if(state_==State::DrawingCompass){finishGeometryPointer();return;}
    // Treat clicks and pointer jitter as an aborted shape, at any zoom level.
    if(state_==State::CreatingShape&&length(lastPan_-dragStart_)*view_.pixelsPerMm*view_.zoom<3){cancelStroke();return;}
    if(!drawing())return;holdTimer_.stop();++inputEpoch_;
    if(controller_){if(previewShape_&&state_==State::ShapePreview)controller_->addRecognizedStroke(current_,*previewShape_);else if(previewShape_&&state_==State::CreatingShape)controller_->addShape(*previewShape_);else controller_->addStroke(current_);}
    state_=State::Idle;current_={};previewShape_.reset();guidedArc_=false;guidedArcBoundary_.reset();guidedEdge_.reset();emit drawingChanged();selectionUpdated();
}
void CanvasItem::cancelStroke(){
    if(state_==State::Marquee)clearPdfSelection();
    tabletTextPress_.reset();
    tabletTextTapId_.clear();
    beforeHoldSmoothing_.clear();
    clearFragment();
    cancelImageCrop();
    compassMagnet_.reset();rulerRotationPivot_.reset();
    eraserCursorVisible_=false;
    eraseIndex_.clear();restoreIndex_.clear();restoreIndexReady_=false;
    guidedArc_=false;guidedArcBoundary_.reset();if(protractorBefore_)protractor_=*protractorBefore_;protractorBefore_.reset();
    if(rulerBefore_)ruler_=*rulerBefore_;if(compassBefore_)compass_=*compassBefore_;rulerBefore_.reset();compassBefore_.reset();compassPointerAngle_.reset();guidedEdge_.reset();
    const bool was=drawing();holdTimer_.stop();++inputEpoch_;state_=State::Idle;current_={};previewShape_.reset();editBefore_.clear();editPreview_.clear();eraseBefore_.clear();erasePreview_.clear();eraseShapesBefore_.clear();eraseShapesPreview_.clear();eraseFillsBefore_.clear();eraseFillsPreview_.clear();recoverableInk_.clear();tabletActive_=false;touchDistance_=0;
    updateCursor();
    affineSelectionPreview_=false;selectionPreviewTransform_.reset();textResizeVisual_.reset();if(was)emit drawingChanged();emit geometryToolsChanged();selectionUpdated();update();
}
ShapeObject CanvasItem::directShape(Point a,Point b) const{
    ShapeObject s;s.id=current_.id;s.style=style_;s.style.pattern=manualShapePattern_;
    const double w=std::max(0.2,std::abs(b.x-a.x)),h=std::max(0.2,std::abs(b.y-a.y));
    if(tool_=="line"){if(angleSnap_){const auto delta=b-a;const double angle=std::round(std::atan2(delta.y,delta.x)/(std::numbers::pi/12))*(std::numbers::pi/12);b=a+Point{std::cos(angle),std::sin(angle)}*length(delta);}s.kind=ShapeKind::Line;s.vertices={a,b};s.fillOpacity=0;}
    else if(tool_=="circle"){s.kind=ShapeKind::Circle;s.center=a;s.radiusX=s.radiusY=std::max(0.2,length(b-a));}
    else if(tool_=="ellipse"){s.kind=ShapeKind::Ellipse;s.center=a;s.radiusX=w;s.radiusY=h;}
    else if(tool_=="triangle"){s.kind=ShapeKind::Triangle;s.vertices={a,{a.x+w,b.y},{a.x-w,b.y}};}
    else {s.kind=ShapeKind::Rectangle;s.vertices={{std::min(a.x,b.x),std::min(a.y,b.y)},{std::max(a.x,b.x),std::min(a.y,b.y)},{std::max(a.x,b.x),std::max(a.y,b.y)},{std::min(a.x,b.x),std::max(a.y,b.y)}};}
    return s;
}
void CanvasItem::startPointer(PointerSample s,Qt::KeyboardModifiers modifiers){
    const bool dismissHighlight=tool_=="marker"&&pdfTextSelected();
    clearPdfSelection();
    if(dismissHighlight)return;
    updateCursor();
    angleSnap_=modifiers.testFlag(Qt::ControlModifier);
    shiftHeld_=modifiers.testFlag(Qt::ShiftModifier);
    if(tool_=="fragment"){startFragment(s.position);return;}
    if(tool_=="marker"&&modifiers.testFlag(Qt::ControlModifier)){if(controller_)controller_->fillRegion(s.position,markerColor_,markerOpacity_);return;}
    if(beginGeometryPointer(s))return;
    if(tool_=="compass"||tool_=="ruler"||tool_=="protractor")return;
    selectedGuide_.clear();emit geometryToolsChanged();
    if(tool_=="text"){
        if(!controller_||!controller_->page())return;
        if(!controller_->pageInfinite()&&(s.position.x<0||s.position.y<0||s.position.x>controller_->pageWidth()||s.position.y>controller_->pageHeight()))return;
        const auto id=editableTextAt(s.position);
        if(!id.isEmpty()){
            emit textPointerRequested({s.position.x,s.position.y},id);
            return;
        }
        selection_.clear();dragStart_=lastPan_=s.position;state_=State::CreatingText;selectionUpdated();return;
    }
    if(tool_=="eraser"){
        InputDiagnosticSpan diagnostic("eraser-start");
        if(!controller_||!controller_->page())return;cancelStroke();selection_.clear();state_=State::Erasing;eraserCtrl_=modifiers.testFlag(Qt::ControlModifier);shiftHeld_=modifiers.testFlag(Qt::ShiftModifier);recoverableInk_=controller_->page()->erasedInk;lastPan_=s.position;eraseBefore_.clear();erasePreview_.clear();eraseShapesBefore_.clear();eraseShapesPreview_.clear();eraseFillsBefore_.clear();eraseFillsPreview_.clear();
        const auto& page=*controller_->page();
        for(const auto& stroke:page.strokes)eraseIndex_.insert(&stroke);
        for(const auto& shape:page.shapes)eraseIndex_.insert(&shape);
        for(const auto& image:page.images)if(image.inkFill)eraseIndex_.insert(&image);
        eraserWorldPosition_=s.position;eraserCursorVisible_=true;eraseAt(s.position);return;
    }
    if(tool_=="select"){beginSelection(s.position,modifiers);return;}
    begin(s);if(state_==State::Idle)return;
    if(tool_!="pen"&&tool_!="marker"&&tool_!="ruler"&&tool_!="compass"){dragStart_=lastPan_=s.position;state_=State::CreatingShape;previewShape_=directShape(dragStart_,dragStart_);selectionUpdated();}
}
void CanvasItem::movePointer(PointerSample s){
    if(tool_=="pen"||tool_=="marker")updateCursor();
    if(state_==State::SelectingFragment||state_==State::MovingFragment){moveFragment(s.position);return;}
    if(state_==State::CreatingText){lastPan_=s.position;selectionUpdated();return;}
    if(moveGeometryPointer(s))return;
    if(state_==State::Erasing){eraseAt(s.position);return;}
    if(state_==State::CreatingShape){lastPan_=s.position;previewShape_=directShape(dragStart_,s.position);selectionUpdated();return;}
    if(state_==State::Moving||state_==State::Resizing||state_==State::Rotating||state_==State::EditingHandle||state_==State::Marquee){updateSelection(s.position);return;}
    append(s);
}
void CanvasItem::endPointer(PointerSample s){
    if(state_==State::SelectingFragment||state_==State::MovingFragment){finishFragment(s.position);return;}
    if(state_==State::CreatingText){
        state_=State::Idle;selectionUpdated();
        const auto w=std::abs(s.position.x-dragStart_.x),h=std::abs(s.position.y-dragStart_.y);
        emit textBoxRequested({std::min(s.position.x,dragStart_.x),std::min(s.position.y,dragStart_.y),w<2?60:w,h<2?18:h});return;
    }
    if(geometryGesture()){moveGeometryPointer(s);finishGeometryPointer();}
    else if(state_==State::Erasing){if(s.position.x!=lastPan_.x||s.position.y!=lastPan_.y)eraseAt(s.position);commitErase();}
    else if(drawing()){
        movePointer(s);
        if(smoothOnlyStroke_&&holdSmoothApplied_){
            if(smoothFreehand_&&!freehandSamples_.empty()){freehandSamples_.back().position=s.position;current_.samples=smoothHeldStrokeSamples(freehandSamples_);}
            else current_.samples=smoothHeldStrokeSamples(beforeHoldSmoothing_.empty()?current_.samples:beforeHoldSmoothing_);
        }else if(smoothFreehand_&&!previewShape_&&!freehandSamples_.empty()){
            // Preserve the pen-up endpoint instead of leaving the filter's lag.
            freehandSamples_.back().position=s.position;
            if(current_.marker)current_.samples=smoothStrokeSamples(freehandSamples_);
            else {
                // Pen-up only changes the final smoothing window. Retain the
                // exact finalized prefix instead of smoothing the full stroke.
                current_.samples.resize(liveCurveReleasePrefix_);
                for(auto segment=liveCurveReleaseSegment_;segment+1<freehandSamples_.size();++segment)
                    appendSmoothStrokeSegment(freehandSamples_,segment,current_.samples);
            }
        }
        commit();
    }
    else if(state_==State::Marquee){
        state_=State::Idle;
        if(!marqueeAdditive_&&controller_->page()->pdf&&length(s.position-dragStart_)*view_.pixelsPerMm*view_.zoom>2){
            requestPdfSelection(s.position,true);
            emit selectionChanged();
        }else {clearPdfSelection();finishMarquee(s.position);}
    }
    else if(state_==State::Moving||state_==State::Resizing||state_==State::Rotating||state_==State::EditingHandle){updateSelection(s.position);commitSelection();}
}
void CanvasItem::eraseAt(Point point){
    InputDiagnosticSpan diagnostic("eraser-move",8000);
    if(!controller_||!controller_->page())return;
    const auto nearby=eraseIndex_.query(lastPan_,point,eraserRadius_);
    const auto eraseVisible=[&](const StrokeObject& stroke){
        std::vector<std::array<Point,4>> shields;
        for(const auto& image:controller_->page()->images)
            if(!image.inkFill&&image.properties.visible&&image.properties.zIndex>stroke.properties.zIndex&&image.corners.size()==4){
                std::array<Point,4> corners;std::copy(image.corners.begin(),image.corners.end(),corners.begin());shields.push_back(corners);
            }
        auto cut=cutStroke(stroke,lastPan_,point,eraserRadius_,shields);
        if(!cut.removed.empty()){
            eraseIndex_.erase(stroke.id);for(const auto& fragment:cut.visible)eraseIndex_.insert(&fragment);
            if(restoreIndexReady_)for(const auto& fragment:cut.removed)restoreIndex_.insert(&fragment);
            recoverableInk_.insert(recoverableInk_.end(),std::make_move_iterator(cut.removed.begin()),std::make_move_iterator(cut.removed.end()));
        }
        return std::move(cut.visible);
    };
    if(shiftHeld_){
        if(!restoreIndexReady_){for(const auto& ink:recoverableInk_)restoreIndex_.insert(&ink);restoreIndexReady_=true;}
        const auto restorable=restoreIndex_.query(lastPan_,point,eraserRadius_);
        std::vector<StrokeObject> remaining;
        for(auto& ink:recoverableInk_){
            if(ink.properties.locked||!ink.properties.visible||!restorable.contains(ink.id)){remaining.push_back(std::move(ink));continue;}
            auto cut=cutStroke(ink,lastPan_,point,eraserRadius_);
            restoreIndex_.erase(ink.id);for(const auto& fragment:cut.visible)restoreIndex_.insert(&fragment);for(const auto& fragment:cut.removed)eraseIndex_.insert(&fragment);
            erasePreview_.insert(erasePreview_.end(),std::make_move_iterator(cut.removed.begin()),std::make_move_iterator(cut.removed.end()));
            remaining.insert(remaining.end(),std::make_move_iterator(cut.visible.begin()),std::make_move_iterator(cut.visible.end()));
        }recoverableInk_=std::move(remaining);
    }else {
    std::vector<StrokeObject> candidates=std::move(erasePreview_);
    erasePreview_.clear();
    for(auto& stroke:candidates){
        if(stroke.marker||!nearby.contains(stroke.id)){erasePreview_.push_back(std::move(stroke));continue;}
        auto fragments=eraseVisible(stroke);erasePreview_.insert(erasePreview_.end(),std::make_move_iterator(fragments.begin()),std::make_move_iterator(fragments.end()));
    }
    // Process newly touched originals after existing fragments: never clip the
    // fragments a second time with the same swept segment.
    for(const auto& s:controller_->page()->strokes){if(s.marker||s.properties.locked||!s.properties.visible||!nearby.contains(s.id))continue;
        if(std::none_of(eraseBefore_.begin(),eraseBefore_.end(),[&](const auto& b){return b.id==s.id;})){
            auto fragments=eraseVisible(s);
            if(fragments.size()!=1||fragments[0].id!=s.id){eraseBefore_.push_back(s);erasePreview_.insert(erasePreview_.end(),std::make_move_iterator(fragments.begin()),std::make_move_iterator(fragments.end()));}
        }
    }
    }
    // Keep translucent markers whole. Splitting them adds overlapping round
    // caps, which darken the ink and cannot erase its interior precisely.
    for(const auto& original:controller_->page()->strokes){
        if(!original.marker||original.properties.locked||!original.properties.visible||!nearby.contains(original.id))continue;
        if(!strokeTouchesEraser(original,lastPan_,point,eraserRadius_))continue;
        auto it=std::find_if(erasePreview_.begin(),erasePreview_.end(),[&](const auto& stroke){return stroke.id==original.id;});
        if(shiftHeld_&&(it==erasePreview_.end()?original.erasedRegions.empty():it->erasedRegions.empty()))continue;
        if(it==erasePreview_.end()){eraseBefore_.push_back(original);erasePreview_.push_back(original);it=std::prev(erasePreview_.end());}
        appendErasedRegion(*it,lastPan_,point,eraserRadius_,shiftHeld_);
    }
    // Bucket fills are marker ink stored as an image, and are erased without Ctrl.
    for(const auto& original:controller_->page()->images){
        if(!original.inkFill||original.properties.locked||!original.properties.visible||original.corners.size()!=4||!nearby.contains(original.id))continue;
        ShapeObject footprint;footprint.kind=ShapeKind::Polygon;footprint.vertices=original.corners;footprint.style.minWidthMm=footprint.style.maxWidthMm=0;
        if(!shapeTouchesEraser(footprint,lastPan_,point,eraserRadius_))continue;
        auto it=std::find_if(eraseFillsPreview_.begin(),eraseFillsPreview_.end(),[&](const auto& fill){return fill.id==original.id;});
        if(shiftHeld_&&(it==eraseFillsPreview_.end()?original.erasedRegions.empty():it->erasedRegions.empty()))continue;
        if(it==eraseFillsPreview_.end()){eraseFillsBefore_.push_back(original);eraseFillsPreview_.push_back(original);it=std::prev(eraseFillsPreview_.end());}
        appendErasedRegion(*it,lastPan_,point,eraserRadius_,shiftHeld_);
    }
    if(eraserShapes_||eraserCtrl_||shiftHeld_){
        for(const auto& original:controller_->page()->shapes){
            if(original.properties.locked||!original.properties.visible||!nearby.contains(original.id))continue;
            auto it=std::find_if(eraseShapesPreview_.begin(),eraseShapesPreview_.end(),[&](const auto& shape){return shape.id==original.id;});
            if(!shapeTouchesEraser(original,lastPan_,point,eraserRadius_))continue;
            if(shiftHeld_&&(it==eraseShapesPreview_.end()?original.erasedRegions.empty():it->erasedRegions.empty()))continue;
            if(it==eraseShapesPreview_.end()){eraseShapesBefore_.push_back(original);eraseShapesPreview_.push_back(original);it=std::prev(eraseShapesPreview_.end());}
            appendErasedRegion(*it,lastPan_,point,eraserRadius_,shiftHeld_);
        }
    }
    lastPan_=point;eraserWorldPosition_=point;selectionUpdated();
}
void CanvasItem::commitErase(){
    InputDiagnosticSpan diagnostic("eraser-commit",8000);
    eraserCursorVisible_=false;
    eraseIndex_.clear();restoreIndex_.clear();restoreIndexReady_=false;
    std::vector<ObjectChange> changes;for(const auto& s:eraseBefore_)changes.push_back({CanvasObject(s),{}});for(const auto& s:erasePreview_)changes.push_back({{},CanvasObject(s)});
    for(std::size_t i=0;i<eraseShapesBefore_.size();++i)changes.push_back({CanvasObject(eraseShapesBefore_[i]),CanvasObject(eraseShapesPreview_[i])});
    for(std::size_t i=0;i<eraseFillsBefore_.size();++i)changes.push_back({CanvasObject(eraseFillsBefore_[i]),CanvasObject(eraseFillsPreview_[i])});
    state_=State::Idle;eraseBefore_.clear();erasePreview_.clear();eraseShapesBefore_.clear();eraseShapesPreview_.clear();eraseFillsBefore_.clear();eraseFillsPreview_.clear();if(controller_)controller_->eraseObjects(std::move(changes),std::move(recoverableInk_));recoverableInk_.clear();selectionUpdated();
}
void CanvasItem::setTabletEraser(bool erasing){
    if(erasing==!tabletToolBefore_.isEmpty())return;
    const auto previous=erasing?tool_:tabletToolBefore_;
    // A driver can change pointer type while the tip is still touching the tablet.
    if(state_==State::Erasing)commitErase();else if(drawing())commit();else if(state_!=State::Idle)cancelStroke();
    const auto next=erasing?QStringLiteral("eraser"):previous;
    // setTool already clears the idle gesture state; avoid doing that work twice.
    if(next==tool_)cancelStroke();else setTool(next);
    tabletToolBefore_=erasing?previous:QString{};
}
bool CanvasItem::canvasOwnsPointer(QPointF local) const{
    if(!isVisible()||!isEnabled()||!contains(local)||toolbarExclusion_.contains(local)||optionsExclusion_.contains(local))return false;
    return std::none_of(tabletInputExclusions_.cbegin(),tabletInputExclusions_.cend(),[&](QQuickItem* item){
        return item&&item->isVisible()&&item->contains(item->mapFromItem(this,local));
    });
}
QString CanvasItem::editableTextAt(Point position) const{
    if(!controller_||!controller_->page())return {};
    const auto& texts=controller_->page()->texts;
    for(auto text=texts.rbegin();text!=texts.rend();++text){
        if(text->properties.visible&&!text->properties.locked&&hitTest(CanvasObject(*text),position,0))
            return QString::fromStdString(text->id);
    }
    return {};
}
void CanvasItem::finishTabletTextTap(QPointF local){
    const auto press=std::exchange(tabletTextPress_,std::nullopt);
    const auto* hints=QGuiApplication::styleHints();
    if(!press||tool_!="select"||tabletTextPressTime_.elapsed()>hints->mouseDoubleClickInterval()){
        tabletTextTapId_.clear();
        return;
    }
    const auto point=world(local);
    const auto id=editableTextAt(point);
    const auto tapDistance=std::max(hints->mouseDoubleClickDistance(),hints->startDragDistance());
    if(!id.isEmpty()&&id==tabletTextTapId_&&tabletTextTapTime_.elapsed()<=hints->mouseDoubleClickInterval()
        &&QLineF(local,tabletTextTapPosition_).length()<=tapDistance){
        tabletTextTapId_.clear();
        emit textPointerRequested({point.x,point.y},id);
        return;
    }
    tabletTextTapId_=id;
    tabletTextTapPosition_=local;
    tabletTextTapTime_.restart();
}
bool CanvasItem::tablet(QTabletEvent* e,QPointF local){
    pointerPosition_=local;
    TabletEventTrace diagnostic(this,e,local);
    if(!isVisible()||!isEnabled()){pointerCursor_->clearTablet();return false;}
    tabletInProximity_=true;
    const bool overControl=std::any_of(tabletInputExclusions_.cbegin(),tabletInputExclusions_.cend(),[&](QQuickItem* item){
        return item&&item->isVisible()&&item->contains(item->mapFromItem(this,local));
    });
    // A floating control owns the whole pen gesture, even if the tip moves onto
    // the board. Let Qt Quick deliver it to buttons, sliders and pointer handlers.
    if(!tabletActive_){
        const bool uiGesture=tabletUiActive_;
        if(e->type()==QEvent::TabletPress&&overControl)tabletUiActive_=true;
        if(e->type()==QEvent::TabletRelease&&!e->buttons().testFlag(Qt::LeftButton))tabletUiActive_=false;
        if(overControl||uiGesture){pointerCursor_->clearTablet();return false;}
    }
    const bool inside=canvasOwnsPointer(local);
    // Hover and every contact event must repair both cursor layers, even when
    // the tool and the QQuickItem cursor have not changed since the last sample.
    pointerCursor_->tabletTarget(inside);updateCursor();
    const bool eraserPointer=e->pointerType()==QPointingDevice::PointerType::Eraser;
    auto buttons=e->buttons();
    if(e->type()==QEvent::TabletPress)buttons|=e->button();
    else if(e->type()==QEvent::TabletRelease)buttons&=~Qt::MouseButtons(e->button());
    if(e->type()==QEvent::TabletRelease&&(!buttons.testFlag(Qt::LeftButton)||e->pressure()<=0)){
        eraserCursorVisible_=false;emit selectionChanged();
    }
    bool erasing=eraserPointer,penRequested=false,sideButtonHandled=false;
#ifdef Q_OS_LINUX
    // Standard stylus side buttons: lower/right temporarily erases; upper/middle selects pen.
    const bool penPointer=e->pointerType()==QPointingDevice::PointerType::Pen;
    erasing|=penPointer&&buttons.testFlag(Qt::RightButton);
    penRequested=penPointer&&inside&&!erasing&&buttons.testFlag(Qt::MiddleButton)&&!tabletButtons_.testFlag(Qt::MiddleButton);
    sideButtonHandled=penPointer&&(e->button()==Qt::RightButton||e->button()==Qt::MiddleButton||buttons.testFlag(Qt::RightButton)||buttons.testFlag(Qt::MiddleButton));
#endif
    tabletButtons_=buttons;
    const bool changedMode=handToolBefore_.isEmpty()&&((erasing!=!tabletToolBefore_.isEmpty())||(penRequested&&tool_!="pen"));
    const bool wasContact=tabletActive_;
    if(handToolBefore_.isEmpty()){
        if(!erasing||inside)setTabletEraser(erasing);
        if(penRequested)setTool(QStringLiteral("pen"));
    }
    const bool continuingContact=e->type()==QEvent::TabletMove||(e->type()==QEvent::TabletRelease&&buttons.testFlag(Qt::LeftButton));
    if(changedMode&&wasContact&&continuingContact&&e->pressure()>0&&inside){
        startPointer(InputManager::tablet(*e,world(local)),e->modifiers());tabletActive_=true;
    }
    angleSnap_=e->modifiers().testFlag(Qt::ControlModifier);eraserCtrl_=angleSnap_;if(tool_=="eraser"||state_==State::Resizing)shiftHeld_=e->modifiers().testFlag(Qt::ShiftModifier);
    if(e->type()==QEvent::TabletPress){
        if(!inside||!isVisible()||!isEnabled())return false;
        // Side-button presses in hover must not draw or erase until tip contact.
        if(e->pressure()<=0){e->accept();return true;}
        forceActiveFocus();
        if(tabletActive_){movePointer(InputManager::tablet(*e,world(local)));e->accept();return true;}
        if(tool_!="hand"&&!space_){
            emit pagePointerPressed(local);
            if(controller_&&controller_->pageLoading()){e->accept();return true;}
        }
        tabletTextPress_.reset();
        if(tool_=="select"&&!space_&&buttons==Qt::LeftButton&&e->pointerType()==QPointingDevice::PointerType::Pen
            &&!editableTextAt(world(local)).isEmpty()){
            tabletTextPress_=local;
            tabletTextPressTime_.restart();
        }
        if(tool_=="hand"||space_){state_=State::Panning;lastPan_={local.x(),local.y()};updateCursor();}
        else startPointer(InputManager::tablet(*e,world(local)),e->modifiers());
        tabletActive_=isEnabled();
    } else if(!tabletActive_){
        // Some drivers report zero pressure at press, or coalesce the press into
        // a move. Recover tip contact without treating hover buttons as ink.
        if(e->type()==QEvent::TabletMove&&inside&&e->pressure()>0&&buttons.testFlag(Qt::LeftButton)){
            forceActiveFocus();
            if(tool_=="hand"||space_){state_=State::Panning;lastPan_={local.x(),local.y()};updateCursor();}
            else startPointer(InputManager::tablet(*e,world(local)),e->modifiers());
            tabletActive_=isEnabled();
        }else{if(tool_=="eraser"&&e->type()!=QEvent::TabletRelease){eraserCursorVisible_=inside;if(inside)eraserWorldPosition_=world(local);emit selectionChanged();}if(sideButtonHandled){e->accept();return true;}return false;}
    }
    else if(e->type()==QEvent::TabletMove){
        if(tabletTextPress_&&QLineF(local,*tabletTextPress_).length()>QGuiApplication::styleHints()->startDragDistance())
            tabletTextPress_.reset();
        if(state_==State::Panning){const Point p{local.x(),local.y()};view_.pan=view_.pan+p-lastPan_;lastPan_=p;viewUpdated();}
        else movePointer(InputManager::tablet(*e,world(local)));
    } else if(e->type()==QEvent::TabletRelease){
        if(e->pressure()>0&&buttons.testFlag(Qt::LeftButton)){
            movePointer(InputManager::tablet(*e,world(local)));e->accept();return true;
        }
        // Release pressure often drops to zero; retain the final nonzero sample.
        eraserCursorVisible_=false;emit selectionChanged();
        auto sample=InputManager::tablet(*e,world(local));
        if(tabletTextPress_)sample.position=world(*tabletTextPress_);
        // Pen-up coordinates can jump to the last mouse/toolbar position on some drivers.
        if(state_==State::Erasing)sample.position=lastPan_;
        if(!current_.samples.empty())sample.pressure=current_.samples.back().pressure;
        // Tip-up coordinates may belong to the mouse rather than the stylus.
        if(geometryGesture()&&compassBefore_)finishGeometryPointer();else endPointer(sample);
        state_=State::Idle;tabletActive_=false;updateCursor();
        // Some drivers send stale coordinates at tip-up. Use the last contact
        // position for tap detection, independent of the release coordinates.
        if(tabletTextPress_)finishTabletTextTap(*tabletTextPress_);
        else tabletTextTapId_.clear();
    }
    e->accept();return true;
}
bool CanvasItem::handleTextPen(QTabletEvent* event){
    if(event->pointerType()!=QPointingDevice::PointerType::Pen)return false;
    const auto scene=event->position();
    if(event->type()==QEvent::TabletPress){
        textPenStart_.reset();
        if(!textSelectionTarget_ || event->button()!=Qt::LeftButton ||
           !contains(mapFromScene(scene)) || !textSelectionTarget_->contains(textSelectionTarget_->mapFromScene(scene)))
            return false;
        auto* box=textSelectionTarget_->parentItem();
        const auto local=box->mapFromScene(scene);
        if(box->childAt(local.x(),local.y())!=textSelectionTarget_)return false;
        for(auto* item:tabletInputExclusions_){
            if(item && item->isVisible() && item->contains(item->mapFromScene(scene)))return false;
        }
        textPenStart_=scene;
        textPenDragging_=false;
    }
    if(!textPenStart_)return false;
    // Own the whole contact before Qt can generate a second mouse selection.
    // Tip-up coordinates are unreliable, so release only ends the gesture.
    if(event->type()==QEvent::TabletRelease || !textSelectionTarget_){
        textPenStart_.reset();
    }else if(event->type()==QEvent::TabletPress){
        const auto start=textSelectionTarget_->mapFromScene(scene);
        const auto* hints=QGuiApplication::styleHints();
        const auto tolerance=std::max(hints->mouseDoubleClickDistance(),hints->startDragDistance());
        const bool doubleTap=textPenTapTimer_.isValid()
            && textPenTapTimer_.elapsed()<=hints->mouseDoubleClickInterval()
            && QLineF(scene,textPenTapPosition_).length()<=tolerance;
        emit penTextSelection(start,start);
        if(doubleTap){
            textPenTapTimer_.invalidate();
            emit penWordRequested();
        }else{
            textPenTapPosition_=scene;
            textPenTapTimer_.restart();
        }
    }else if(event->pressure()>0 && event->buttons().testFlag(Qt::LeftButton)){
        if(!textPenDragging_ && QLineF(*textPenStart_,scene).length()>=QGuiApplication::styleHints()->startDragDistance()){
            textPenDragging_=true;
            textPenTapTimer_.invalidate();
        }
        if(textPenDragging_)
            emit penTextSelection(textSelectionTarget_->mapFromScene(*textPenStart_),textSelectionTarget_->mapFromScene(scene));
    }
    event->accept();
    return true;
}
bool CanvasItem::eventFilter(QObject* object,QEvent* e){
    if(object==filteredWindow_){
        if(e->type()==QEvent::WindowDeactivate){
            pointerCursor_->mouseLeft();
            textPenStart_.reset();
            textPenTapTimer_.invalidate();
        }
        if(e->type()==QEvent::MouseButtonPress && static_cast<QMouseEvent*>(e)->source()==Qt::MouseEventNotSynthesized)
            textPenTapTimer_.invalidate();
        if(textPenStart_ && (e->type()==QEvent::MouseButtonPress || e->type()==QEvent::MouseMove ||
                            e->type()==QEvent::MouseButtonRelease || e->type()==QEvent::MouseButtonDblClick)){
            if(static_cast<QMouseEvent*>(e)->source()!=Qt::MouseEventNotSynthesized)return true;
        }
        if((e->type()==QEvent::DragEnter||e->type()==QEvent::DragMove||e->type()==QEvent::Drop)&&isVisible()&&isEnabled()&&controller_&&controller_->active()){
            auto* drop=static_cast<QDropEvent*>(e);const auto position=mapFromScene(drop->position());
            if(QRectF(0,0,width(),height()).contains(position)&&drop->mimeData()->hasImage()){
                // Native browser drags often provide the bitmap directly. Use
                // it without a second download (also works for protected/blob images).
                if(e->type()==QEvent::Drop){
                    const auto image=qvariant_cast<QImage>(drop->mimeData()->imageData());
                    if(!image.isNull()){const auto world=view_.screenToWorld({position.x(),position.y()});controller_->importImageData(image,{world.x,world.y});drop->acceptProposedAction();return true;}
                }else {drop->acceptProposedAction();return true;}
            }
        }
        if(e->type()==QEvent::KeyPress||e->type()==QEvent::KeyRelease){
            auto* key=static_cast<QKeyEvent*>(e);
            if(e->type()==QEvent::KeyPress&&key->key()==Qt::Key_Escape&&isEnabled()&&pdfTextSelected()){
                clearPdfSelection();key->accept();return true;
            }
            if(handleSmoothShortcut(key))return true;
            if(e->type()==QEvent::KeyRelease&&key->key()==handShortcutKey_&&!handToolBefore_.isEmpty()){
                if(!key->isAutoRepeat()){setTemporaryHand(false);handShortcutKey_=0;}key->accept();return true;
            }
            if(e->type()==QEvent::KeyPress&&controller_&&controller_->commands()->matches("hand",key->key(),key->modifiers().toInt())&&isVisible()&&isEnabled()&&!textInputFocused()){
                if(!key->isAutoRepeat()){handShortcutKey_=key->key();setTemporaryHand(true);}key->accept();return true;
            }
        }
        // Capture the trigger state before Qt Quick dismisses an outside popup.
        if(InputDiagnostics::enabled()&&(e->type()==QEvent::MouseButtonPress||e->type()==QEvent::MouseButtonRelease||e->type()==QEvent::MouseMove)){
            const auto* mouse=static_cast<QMouseEvent*>(e);
            InputDiagnostics::write({{"phase","mouse"},{"event",int(e->type())},{"source",int(mouse->source())},
                {"button",int(mouse->button())},{"buttons",int(mouse->buttons().toInt())},
                {"local",QJsonArray{mouse->position().x(),mouse->position().y()}},{"tool",tool_},{"visible",eraserVisible()}});
        }
        if(e->type()==QEvent::MouseButtonPress){const auto* mouse=static_cast<QMouseEvent*>(e);if(mouse->button()==Qt::LeftButton)emit windowPointerPressed(mouse->position());}
        if(e->type()==QEvent::MouseButtonRelease){const auto* mouse=static_cast<QMouseEvent*>(e);if(mouse->button()==Qt::LeftButton)emit windowPointerReleased();}
        if(e->type()==QEvent::TouchBegin){const auto* touch=static_cast<QTouchEvent*>(e);if(!touch->points().isEmpty())emit windowPointerPressed(touch->points().front().position());}
        if(e->type()==QEvent::TouchEnd||e->type()==QEvent::TouchCancel)emit windowPointerReleased();
        if(e->type()==QEvent::Wheel&&isVisible()&&wheelZoomEnabled_&&controller_&&controller_->active()&&!drawing()&&state_!=State::Erasing){
            auto* wheel=static_cast<QWheelEvent*>(e);const auto local=mapFromScene(wheel->position());
            // Let Qt Quick deliver scrolling to controls above the canvas first.
            for(auto* item:wheelInputExclusions_)
                if(item&&item->isVisible()&&item->contains(item->mapFromScene(wheel->position())))return false;
            if(QRectF(0,0,width(),height()).contains(local)){
                const auto delta=wheel->pixelDelta().isNull()?wheel->angleDelta():wheel->pixelDelta();
                if(wheel->modifiers().testFlag(Qt::ControlModifier)||wheel->modifiers().testFlag(Qt::AltModifier)||(delta.y()==0&&delta.x()!=0))panWheel(*wheel);
                else zoomWheelAt(local,*wheel);
                wheel->accept();return true;
            }
        }
        if(!imageCropping_&&(e->type()==QEvent::TabletPress||e->type()==QEvent::TabletMove||e->type()==QEvent::TabletRelease)){
            auto* t=static_cast<QTabletEvent*>(e);
            if(handleTextPen(t))return true;
            return tablet(t,mapFromScene(t->position()));
        }
        if(e->type()==QEvent::WindowDeactivate){smoothShortcutKey_=0;pointerCursor_->clearTablet();tabletUiActive_=false;tabletInProximity_=false;tabletButtons_=Qt::NoButton;space_=false;if(state_!=State::Idle||!fragmentSelected())cancelStroke();setTemporaryHand(false);setTabletEraser(false);}
        if(e->type()==QEvent::NativeGesture && isVisible() && isEnabled() && !drawing()) {
            auto* gesture=static_cast<QNativeGestureEvent*>(e);
            const auto local=mapFromScene(gesture->position());
            if(gesture->gestureType()==Qt::ZoomNativeGesture && QRectF(0,0,width(),height()).contains(local)) {
                view_.zoomAt({local.x(),local.y()},std::exp(gesture->value()));viewUpdated();e->accept();return true;
            }
        }
    }
    return QQuickItem::eventFilter(object,e);
}
bool CanvasItem::event(QEvent* e){if(e->type()==QEvent::TabletPress||e->type()==QEvent::TabletMove||e->type()==QEvent::TabletRelease)return tablet(static_cast<QTabletEvent*>(e),static_cast<QTabletEvent*>(e)->position());return QQuickItem::event(e);}
void CanvasItem::mousePressEvent(QMouseEvent* e){
    pointerPosition_=e->position();
    if(e->button()==Qt::RightButton){
        contextPointerPosition_=e->position();
        if(fragmentSelected()||pdfTextSelected()){emit selectionContextRequested(e->position());e->accept();return;}
        if(tool_=="select"&&state_==State::Idle&&controller_&&controller_->page()){
            const auto point=world(e->position());
            if(!selectedCount()||!selectedBounds().contains(point)){
                const auto all=objects(*controller_->page());for(auto i=all.rbegin();i!=all.rend();++i)
                    if(hitTest(*i,point,12/(view_.pixelsPerMm*view_.zoom))&&hasVisibleInk(*i,point)){selection_.select(objectId(*i));selectionUpdated();break;}
            }
            emit selectionContextRequested(e->position());
        }e->accept();return;
    }
    if(tabletActive_||e->source()!=Qt::MouseEventNotSynthesized){e->accept();return;}
    if(e->button()==Qt::LeftButton&&!space_&&tool_!="hand"){
        emit pagePointerPressed(e->position());
        if(controller_&&controller_->pageLoading()){e->accept();return;}
    }
    forceActiveFocus();if(space_||tool_=="hand"||e->button()==Qt::MiddleButton){state_=State::Panning;lastPan_={e->position().x(),e->position().y()};updateCursor();}
    else startPointer(InputManager::mouse(*e,world(e->position())),e->modifiers());pointerCursor_->mouseTarget(e->position());e->accept();
}
void CanvasItem::mouseMoveEvent(QMouseEvent* e){
    pointerPosition_=e->position();
    angleSnap_=e->modifiers().testFlag(Qt::ControlModifier);eraserCtrl_=angleSnap_;if(tool_=="eraser"||state_==State::Resizing)shiftHeld_=e->modifiers().testFlag(Qt::ShiftModifier);
    if(tabletActive_){e->accept();return;}
    if(state_==State::Panning){const Point p{e->position().x(),e->position().y()};view_.pan=view_.pan+p-lastPan_;lastPan_=p;viewUpdated();}
    else movePointer(InputManager::mouse(*e,world(e->position())));pointerCursor_->mouseTarget(e->position());e->accept();
}
void CanvasItem::mouseDoubleClickEvent(QMouseEvent* e){
    if(tool_=="select"||tool_=="text"){
        const auto point=world(e->position());
        const auto id=editableTextAt(point);
        if(!id.isEmpty()){
            cancelStroke();emit textPointerRequested({point.x,point.y},id);e->accept();return;
        }
    }
    // Qt replaces the second press in a rapid sequence with a double-click.
    // It must still begin ink, otherwise its moves and release have no stroke.
    mousePressEvent(e);
}
void CanvasItem::mouseReleaseEvent(QMouseEvent* e){if(e->button()==Qt::RightButton){e->accept();return;}angleSnap_=e->modifiers().testFlag(Qt::ControlModifier);eraserCtrl_=angleSnap_;if(tool_=="eraser"||state_==State::Resizing)shiftHeld_=e->modifiers().testFlag(Qt::ShiftModifier);if(tabletActive_){e->accept();return;}eraserCursorVisible_=false;emit selectionChanged();endPointer(InputManager::mouse(*e,world(e->position())));state_=State::Idle;updateCursor();pointerCursor_->mouseTarget(e->position());e->accept();}
void CanvasItem::hoverEnterEvent(QHoverEvent* e){
    updateCursor();
    pointerCursor_->mouseTarget(e->position());
    QQuickItem::hoverEnterEvent(e);
}
void CanvasItem::hoverMoveEvent(QHoverEvent* e){
    pointerPosition_=e->position();
    // X11 sends stale Virtual core pointer hover alongside genuine tablet events,
    // even with MouseEventNotSynthesized. The tablet alone owns the cursor in proximity.
    if(tabletInProximity_){
        updateCursor();
        if(InputDiagnostics::enabled())InputDiagnostics::write({{"phase","hover-ignored"},{"local",QJsonArray{e->position().x(),e->position().y()}},{"tool",tool_}});
        e->accept();return;
    }
    const auto before=InputDiagnostics::enabled()?eraserPosition():QPointF{};
    if(tool_=="select"&&state_==State::Idle){
        bool resizing=false,edge=false;int corner=0;double nearest=12;for(const auto& value:selectionHandles()){const auto handle=value.toMap();
            const auto distance=QLineF(e->position(),QPointF(handle["x"].toDouble(),handle["y"].toDouble())).length();
            if(distance<nearest){nearest=distance;edge=handle["type"].toString()=="resizeEdge";resizing=edge||handle["type"].toString()=="resize";corner=handle["index"].toInt();}}
        const auto local=rotatePoint(world(e->position())-selectionFrame_.origin,{},-selectionFrame_.angle);
        if(resizing)setCursor(QCursor(selectionResizeCursor(selectionRotation()+(edge?(corner%2?-45:45):(corner%2?90:0)))));
        else if(selectedCount()&&Bounds{0,0,selectionFrame_.width,selectionFrame_.height}.contains(local))setCursor(QCursor(Qt::SizeAllCursor));
        else updateCursor();
    }else updateCursor();
    if(tool_=="eraser"&&state_==State::Idle){eraserCursorVisible_=contains(e->position());if(eraserCursorVisible_)eraserWorldPosition_=world(e->position());emit selectionChanged();}
    if(InputDiagnostics::enabled()){
        const auto after=eraserPosition();
        InputDiagnostics::write({{"phase","hover"},{"pointer",int(e->pointerType())},
            {"device",e->pointingDevice()?e->pointingDevice()->name():QString{}},
            {"local",QJsonArray{e->position().x(),e->position().y()}},{"tool",tool_},{"visible",eraserVisible()},
            {"cursor_before",QJsonArray{before.x(),before.y()}},{"cursor_after",QJsonArray{after.x(),after.y()}}});
    }
    pointerCursor_->mouseTarget(e->position());QQuickItem::hoverMoveEvent(e);
}
void CanvasItem::hoverLeaveEvent(QHoverEvent* e){pointerCursor_->mouseLeft();if(tabletInProximity_){e->accept();return;}eraserCursorVisible_=false;updateCursor();emit selectionChanged();QQuickItem::hoverLeaveEvent(e);}
void CanvasItem::mouseUngrabEvent(){
    if(tabletActive_||tabletInProximity_)return;
    // Qt releases the grab after a completed selection and when its menu opens.
    if(state_==State::Idle&&fragmentSelected())return;
    // A lost mouse grab must not discard ink already shown to the user.
    if(state_==State::DrawingCompass)finishGeometryPointer();
    else if(drawing()&&!current_.samples.empty())endPointer(current_.samples.back());
    else cancelStroke();
}
void CanvasItem::zoomWheelAt(QPointF point,const QWheelEvent& event){
    const double steps=event.angleDelta().y()?event.angleDelta().y()/120.:event.pixelDelta().y()/40.;
    view_.zoomAt({point.x(),point.y()},std::pow(1.05,steps));viewUpdated();
}
void CanvasItem::panWheel(const QWheelEvent& event){
    // Positive wheel deltas move the content in the direction of the gesture.
    const auto delta=event.pixelDelta().isNull()?QPointF(event.angleDelta())/120.*60.:QPointF(event.pixelDelta());
    const bool horizontal=event.modifiers().testFlag(Qt::AltModifier)||(delta.y()==0&&delta.x()!=0);
    const double pixels=horizontal?(delta.y()!=0?delta.y():delta.x()):delta.y();
    if(pixels==0)return;
    if(horizontal)view_.pan.x+=pixels;else view_.pan.y+=pixels;
    viewUpdated();
}
void CanvasItem::wheelEvent(QWheelEvent* e){
    if(!drawing()&&state_!=State::Erasing){
        const auto delta=e->pixelDelta().isNull()?e->angleDelta():e->pixelDelta();
        if(e->modifiers().testFlag(Qt::ControlModifier)||e->modifiers().testFlag(Qt::AltModifier)||(delta.y()==0&&delta.x()!=0))panWheel(*e);
        else if(wheelZoomEnabled_)zoomWheelAt(e->position(),*e);
    }e->accept();
}
void CanvasItem::touchEvent(QTouchEvent* e){
    if(tabletActive_){e->accept();return;}
    if(geometryGesture()&&state_!=State::DrawingCompass){
        if(e->type()==QEvent::TouchCancel)cancelStroke();
        else if(e->type()==QEvent::TouchEnd)finishGeometryPointer();
        else if(!e->points().isEmpty())moveGeometryPointer({world(e->points()[0].position()),1,0,0,0,0,0,DeviceType::Touch});
        e->accept();return;
    }
    if(tabletActive_||drawing()||state_==State::Erasing){e->accept();return;}
    if(e->type()==QEvent::TouchCancel||e->type()==QEvent::TouchEnd){state_=State::Idle;touchDistance_=0;updateCursor();e->accept();return;}
    const auto points=e->points();if(points.isEmpty())return;
    if(e->type()==QEvent::TouchBegin&&points.size()==1&&beginGeometryPointer({world(points[0].position()),1,0,0,0,0,0,DeviceType::Touch})){e->accept();return;}
    QPointF center=points[0].position();double distance=0;
    if(points.size()>1){center=(center+points[1].position())/2;distance=QLineF(points[0].position(),points[1].position()).length();}
    if(state_==State::TouchGesture){view_.pan=view_.pan+Point{center.x()-touchCenter_.x(),center.y()-touchCenter_.y()};if(distance>0&&touchDistance_>0)view_.zoomAt({center.x(),center.y()},distance/touchDistance_);viewUpdated();}
    state_=State::TouchGesture;touchCenter_=center;touchDistance_=distance;updateCursor();e->accept();
}
void CanvasItem::updateCursor(){
    const auto shape=state_==State::Panning||state_==State::TouchGesture?Qt::ClosedHandCursor:
        tool_=="hand"||space_?Qt::OpenHandCursor:
        state_==State::Resizing?selectionResizeCursor(editFrame_.angle*180/std::numbers::pi+(resizeEdge_>=0?(resizeEdge_%2?-45:45):(resizeCorner_%2?90:0))):
        state_==State::Moving||state_==State::MovingFragment?Qt::SizeAllCursor:
        tool_=="eraser"?Qt::PointingHandCursor:
        tool_=="pen"||tool_=="marker"||tool_=="fragment"||tool_=="line"||tool_=="circle"||tool_=="ellipse"||tool_=="triangle"||tool_=="rectangle"?Qt::CrossCursor:Qt::ArrowCursor;
    const bool paper=controller_&&controller_->page()&&controller_->page()->pdf;
    if(paper&&shape==Qt::CrossCursor)setCursor(pdfInkCursor());
    else setCursor(QCursor(shape));
    if(pointerCursor_)pointerCursor_->refresh();
}
bool CanvasItem::textInputFocused() const {
    const auto* focus=window()?window()->activeFocusItem():nullptr;
    return focus&&(focus->inherits("QQuickTextInput")||focus->inherits("QQuickTextEdit"));
}
void CanvasItem::setTemporaryHand(bool enabled){
    if(enabled==!handToolBefore_.isEmpty())return;
    if(enabled){
        setTabletEraser(false);const auto previous=tool_;setTool("hand");handToolBefore_=previous;
    }else {const auto previous=handToolBefore_;setTool(previous);}
    // A stationary pointer won't produce a hover event after the key change.
    pointerCursor_->refreshMouse();
}
bool CanvasItem::handleSmoothShortcut(QKeyEvent* e){
    if(e->type()==QEvent::KeyRelease&&e->key()==smoothShortcutKey_){if(!e->isAutoRepeat())smoothShortcutKey_=0;e->accept();return true;}
    if(e->type()!=QEvent::KeyPress||!controller_||!controller_->active()||!isVisible()||!isEnabled()||textInputFocused()||imageCropping_
        ||!controller_->commands()->matches("smoothCurve",e->key(),e->modifiers().toInt()))return false;
    if(!e->isAutoRepeat()){
        smoothShortcutKey_=e->key();
        if(tool_=="pen"&&(state_==State::Drawing||state_==State::PossibleHold||state_==State::ShapePreview)&&!guidedArc_&&!guidedEdge_){
            smoothOnlyStroke_=true;++inputEpoch_;previewShape_.reset();state_=State::PossibleHold;
            holdTimer_.start(controller_->holdDelay());emit drawingChanged();update();
        }
    }
    e->accept();return true;
}
void CanvasItem::keyPressEvent(QKeyEvent* e){if(handleSmoothShortcut(e))return;if(imageCropping_&&(e->key()==Qt::Key_Escape||e->key()==Qt::Key_Return||e->key()==Qt::Key_Enter)){if(e->key()==Qt::Key_Escape)cancelImageCrop();else applyImageCrop();e->accept();return;}if(e->key()==Qt::Key_Shift){shiftHeld_=true;
    if(state_==State::ShapePreview&&previewShape_){previewShape_->style.pattern=LinePattern::Dashed;recognitionDashed_=true;emit drawingChanged();update();}else if(state_==State::Resizing)updateSelection(lastPan_);e->accept();}
    else if((controller_?controller_->commands()->matches("hand",e->key(),e->modifiers().toInt()):e->key()==Qt::Key_H&&e->modifiers()==Qt::NoModifier)&&!textInputFocused()){if(!e->isAutoRepeat()){handShortcutKey_=e->key();setTemporaryHand(true);}e->accept();}else if(e->key()==Qt::Key_Control){eraserCtrl_=angleSnap_=true;if(state_==State::ResizingCompass){auto sample=current_.samples.empty()?PointerSample{}:current_.samples.back();sample.position=lastPan_;moveGeometryPointer(sample);}else if(state_==State::RotatingRuler)moveGeometryPointer({lastPan_});else if(state_==State::Rotating||state_==State::EditingHandle)updateSelection(lastPan_);else if(state_==State::CreatingShape){previewShape_=directShape(dragStart_,lastPan_);selectionUpdated();}else if(state_==State::ShapePreview)updateRecognizedLine(lastPan_);e->accept();}else if(e->key()==Qt::Key_Space){space_=true;updateCursor();e->accept();}else if(e->key()==Qt::Key_Escape){cancelStroke();if(tool_=="compass"||tool_=="ruler"||tool_=="protractor")setTool("select");e->accept();}else QQuickItem::keyPressEvent(e);}
void CanvasItem::keyReleaseEvent(QKeyEvent* e){if(handleSmoothShortcut(e))return;if(e->key()==Qt::Key_Shift){shiftHeld_=false;if(state_==State::Resizing)updateSelection(lastPan_);e->accept();}else if(e->key()==handShortcutKey_&&!handToolBefore_.isEmpty()){if(!e->isAutoRepeat()){setTemporaryHand(false);handShortcutKey_=0;}e->accept();}else if(e->key()==Qt::Key_Control){eraserCtrl_=angleSnap_=false;if(state_==State::ResizingCompass){auto sample=current_.samples.empty()?PointerSample{}:current_.samples.back();sample.position=lastPan_;moveGeometryPointer(sample);}else if(state_==State::RotatingRuler)moveGeometryPointer({lastPan_});else if(state_==State::Rotating||state_==State::EditingHandle)updateSelection(lastPan_);else if(state_==State::CreatingShape){previewShape_=directShape(dragStart_,lastPan_);selectionUpdated();}else if(state_==State::ShapePreview)updateRecognizedLine(lastPan_);e->accept();}else if(e->key()==Qt::Key_Space){space_=false;updateCursor();e->accept();}else QQuickItem::keyReleaseEvent(e);}
void CanvasItem::geometryChange(const QRectF& current,const QRectF& previous){
    QQuickItem::geometryChange(current,previous);
    if(current.size()==previous.size()||current.isEmpty())return;
    if(previous.isEmpty()){restorePageView();return;}
    // Keep the same world point at the viewport center without changing zoom.
    if(state_!=State::Idle)cancelStroke();
    view_.pan=view_.pan+Point{(current.width()-previous.width())/2,
                             (current.height()-previous.height())/2};
    viewUpdated();
}
}
