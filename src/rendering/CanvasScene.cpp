#include "canvas/CanvasItem.h"
#include "input/InputDiagnostics.h"
#include "StrokeMesh.h"
#include "ShapeMesh.h"
#include "ShapeRasterCache.h"
#include "BackgroundMesh.h"
#include "geometry/Geometry.h"
#include <QElapsedTimer>
#include <QtConcurrent>
#include <QSGGeometryNode>
#include <QSGFlatColorMaterial>
#include <QSGTransformNode>
#include <QSGClipNode>
#include <QSGSimpleRectNode>
#include <QSGSimpleTextureNode>
#include <QSGOpacityNode>
#include <QMatrix4x4>
#include <QSet>
#include <QPainter>
#include <QPainterPath>
#include <numbers>
#include <unordered_map>
namespace scalar {
namespace {
QColor fromRgba(std::uint32_t c){return QColor((c>>24)&255,(c>>16)&255,(c>>8)&255,c&255);}
struct SceneRoot : QSGTransformNode {
    QSGSimpleRectNode* paper=new QSGSimpleRectNode;
    QSGClipNode* clip=new QSGClipNode;
    struct Entry {
        QSGNode* node;std::uint64_t revision;std::size_t kind;bool editing=false;double rasterScale=0;QRectF rasterBounds;QRectF objectBounds;
        QSGTransformNode* preview=nullptr;
        QSGNode* container() const {return preview?preview:node;}
    };
    std::unordered_map<std::string,Entry> strokes;
    struct RasterShape {
        ShapeRasterCache raster;
        struct Texture {std::unique_ptr<QSGTexture> texture;std::uint64_t revision=0;};
        std::map<ShapeRasterCache::Key,Texture> textures;
        QFuture<ShapeRasterCache> pending;
        std::uint64_t pendingRevision=0;
        double pendingScale=0;
        QRectF pendingBounds;
        bool hasPending=false,prepared=false;
    };
    std::unordered_map<std::string,RasterShape> rasterShapes;
    QSGNode* live=nullptr;
    struct LivePen {
        std::string id;
        std::uint64_t revision=0;
        std::size_t sealed=0;
        double distanceMm=0;
        QSGNode* tail=nullptr;
    } livePen;
    quint64 documentRevision=0,pdfSceneRevision=0;
    QRectF documentViewport;
    QRectF inkCoverage;
    bool reusableInk=false;
    bool wasDrawing=false;
    bool wasViewportResizing=false;
    double documentScale=0;
    struct LiveMarker {
        struct Tile {QImage image;std::unique_ptr<QSGTexture> texture;QSGSimpleTextureNode* node=nullptr;};
        std::map<std::pair<int,int>,Tile> tiles;
        std::string id;
        std::size_t samples=0;
        double scale=0;
    } liveMarker;
    QSGNode* grid=nullptr;
    QSGNode* pdf=nullptr;
    quint64 pdfRevision=0;
    std::string pdfPageId;
    BackgroundStyle gridStyle;
    QRectF gridBounds;
    double gridScale=0;
    SceneRoot(){appendChildNode(paper);appendChildNode(clip);clip->setIsRectangular(true);}
};
class InkGeometryNode : public QSGGeometryNode {
public:
    QRectF bounds;
    bool blocked=false;
    bool isSubtreeBlocked() const override{return blocked;}
    void setVisibleIn(QRectF visible){const bool next=!bounds.intersects(visible);if(next!=blocked){blocked=next;markDirty(DirtySubtreeBlocked);}}
};
template<class Node=QSGGeometryNode> Node* meshNode(std::span<const Point> vertices,QColor color) {
    auto* node=new Node;
    auto* geometry=new QSGGeometry(QSGGeometry::defaultAttributes_Point2D(),int(vertices.size()));
    geometry->setDrawingMode(QSGGeometry::DrawTriangles);
    auto* data=geometry->vertexDataAsPoint2D();for(std::size_t i=0;i<vertices.size();++i)data[i].set(float(vertices[i].x),float(vertices[i].y));
    node->setGeometry(geometry);node->setFlag(QSGNode::OwnsGeometry);
    auto* material=new QSGFlatColorMaterial;material->setColor(color);node->setMaterial(material);node->setFlag(QSGNode::OwnsMaterial);return node;
}
void appendMeshNodes(QSGNode& root,std::span<const Point> vertices,QColor color){
    // Qt Quick may generate 16-bit indices when batching even non-indexed
    // geometry. Split on triangle boundaries so no node can wrap those indices.
    constexpr std::size_t maxVertices=60000;
    for(std::size_t offset=0;offset<vertices.size();offset+=maxVertices){
        const auto chunk=vertices.subspan(offset,std::min(maxVertices,vertices.size()-offset));
        auto* node=meshNode<InkGeometryNode>(chunk,color);
        double left=chunk.front().x,right=left,top=chunk.front().y,bottom=top;for(auto p:chunk){left=std::min(left,p.x);right=std::max(right,p.x);top=std::min(top,p.y);bottom=std::max(bottom,p.y);}node->bounds=QRectF(QPointF(left,top),QPointF(right,bottom));root.appendChildNode(node);
    }
}
QSGNode* objectNode(const StrokeObject& stroke,QQuickWindow* window,double rasterScale=12.){
    auto* root=new QSGNode;const auto color=fromRgba(stroke.style.rgba);
    if(color.alpha()==255||!window){appendMeshNodes(*root,strokeDisplayMesh(stroke),color);return root;}
    // Flatten translucent ink once so overlapping triangles do not darken a stroke.
    const auto b=bounds(CanvasObject(stroke));const double margin=stroke.style.maxWidthMm/2+.2;
    const QRectF rect(b.left-margin,b.top-margin,b.width()+2*margin,b.height()+2*margin);
    const double scale=std::min({rasterScale,2048/rect.width(),2048/rect.height(),std::sqrt(2000000./(rect.width()*rect.height()))});
    QImage bitmap(std::max(1,int(std::ceil(rect.width()*scale))),std::max(1,int(std::ceil(rect.height()*scale))),QImage::Format_ARGB32_Premultiplied);bitmap.fill(Qt::transparent);
    QPainter painter(&bitmap);painter.setRenderHint(QPainter::Antialiasing);painter.scale(scale,scale);painter.translate(-rect.x(),-rect.y());
    if(stroke.marker&&stroke.style.pattern==LinePattern::Solid&&!stroke.samples.empty()){
        // Paint opaque coverage first, then apply opacity once. A centerline
        // avoids an expensive union of thousands of overlapping triangles.
        auto opaque=color;opaque.setAlpha(255);
        painter.setPen(QPen(opaque,stroke.style.maxWidthMm,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        QPainterPath centerline;const auto first=stroke.samples.front().position;centerline.moveTo(first.x,first.y);
        for(std::size_t i=1;i<stroke.samples.size();++i){const auto p=stroke.samples[i].position;centerline.lineTo(p.x,p.y);}
        if(stroke.samples.size()==1)painter.drawPoint(QPointF(first.x,first.y));else painter.drawPath(centerline);
        painter.resetTransform();painter.setCompositionMode(QPainter::CompositionMode_DestinationIn);painter.fillRect(bitmap.rect(),QColor(0,0,0,color.alpha()));
    }else{
    const auto mesh=strokeMesh(stroke);QPainterPath path;path.setFillRule(Qt::WindingFill);
    for(std::size_t i=0;i+2<mesh.size();i+=3){auto a=mesh[i],b=mesh[i+1],c=mesh[i+2];
        if((b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x)<0)std::swap(b,c);
        path.moveTo(a.x,a.y);path.lineTo(b.x,b.y);path.lineTo(c.x,c.y);path.closeSubpath();}
    painter.fillPath(path,color);
    }
    painter.end();
    auto* texture=window->createTextureFromImage(bitmap);if(!texture)return root;
    auto* node=new QSGSimpleTextureNode;node->setTexture(texture);node->setOwnsTexture(true);node->setFiltering(QSGTexture::Linear);node->setRect(rect);root->appendChildNode(node);return root;
}
void appendLiveMarker(SceneRoot& root,const StrokeObject& stroke,QQuickWindow* window,double scale){
    constexpr int pixels=256;
    auto& cache=root.liveMarker;
    if(cache.id!=stroke.id||cache.scale!=scale||cache.samples>stroke.samples.size()){
        if(root.live){root.clip->removeChildNode(root.live);delete root.live;root.live=nullptr;}
        cache={};cache.id=stroke.id;cache.scale=scale;
        auto* opacity=new QSGOpacityNode;opacity->setOpacity(fromRgba(stroke.style.rgba).alphaF());root.live=opacity;root.clip->appendChildNode(root.live);
    }
    const double side=pixels/scale,margin=stroke.style.maxWidthMm/2+2/scale;
    auto color=fromRgba(stroke.style.rgba);color.setAlpha(255);
    std::map<std::pair<int,int>,QPainterPath> paths;
    for(std::size_t i=cache.samples;i<stroke.samples.size();++i){
        const auto a=stroke.samples[i?i-1:0].position,b=stroke.samples[i].position;
        const int left=int(std::floor((std::min(a.x,b.x)-margin)/side)),right=int(std::floor((std::max(a.x,b.x)+margin)/side));
        const int top=int(std::floor((std::min(a.y,b.y)-margin)/side)),bottom=int(std::floor((std::max(a.y,b.y)+margin)/side));
        for(int y=top;y<=bottom;++y)for(int x=left;x<=right;++x){auto& path=paths[{x,y}];path.moveTo(a.x,a.y);path.lineTo(b.x,b.y);}
    }
    for(const auto& [key,path]:paths){
        auto& tile=cache.tiles[key];const QRectF rect(key.first*side,key.second*side,side,side);
        if(tile.image.isNull()){
            tile.image=QImage(pixels+2,pixels+2,QImage::Format_ARGB32_Premultiplied);tile.image.fill(Qt::transparent);
            tile.node=new QSGSimpleTextureNode;tile.node->setFiltering(QSGTexture::Linear);tile.node->setRect(rect);tile.node->setSourceRect(QRectF(1,1,pixels,pixels));
        }
        QPainter painter(&tile.image);painter.setRenderHint(QPainter::Antialiasing);painter.translate(1,1);painter.scale(scale,scale);painter.translate(-rect.x(),-rect.y());
        painter.setPen(QPen(color,stroke.style.maxWidthMm,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));painter.drawPath(path);
        if(cache.samples==0&&!stroke.samples.empty()){const auto p=stroke.samples.front().position;painter.drawPoint(QPointF(p.x,p.y));}
        painter.end();
        auto texture=std::unique_ptr<QSGTexture>(window->createTextureFromImage(tile.image));
        if(texture){tile.node->setTexture(texture.get());tile.texture=std::move(texture);if(!tile.node->parent())root.live->appendChildNode(tile.node);}
        else if(!tile.node->parent()){delete tile.node;tile.node=nullptr;tile.image={};}
    }
    cache.samples=stroke.samples.size();
}
QSGNode* objectNode(const ShapeObject& shape){
    auto* root=new QSGNode;auto color=fromRgba(shape.fillColor());color.setAlphaF(shape.fillOpacity);
    root->appendChildNode(meshNode(shapeFillMesh(shape),color));root->appendChildNode(meshNode(shapeBorderMesh(shape),fromRgba(shape.style.rgba)));return root;
}
template<class Object>
QSGNode* rasterShapeNode(const Object& shape,QQuickWindow* window,SceneRoot::RasterShape& cached,double scale,QRectF visible,const QImage& bitmap={}){
    if(!cached.prepared){if constexpr(std::is_same_v<Object,ImageObject>)cached.raster.update(shape,bitmap,scale,visible);else cached.raster.update(shape,scale,visible);}
    cached.prepared=false;
    const auto& tiles=cached.raster.tiles();
    std::erase_if(cached.textures,[&](const auto& entry){return !tiles.contains(entry.first);});
    auto* root=new QSGNode;
    for(const auto& [key,tile]:tiles){
        if(tile.inkRect.isEmpty())continue;
        auto& texture=cached.textures[key];
        if(texture.revision!=tile.revision){texture.texture.reset(window->createTextureFromImage(tile.image));texture.revision=tile.revision;}
        if(!texture.texture)continue;
        auto* node=new QSGSimpleTextureNode;node->setTexture(texture.texture.get());node->setFiltering(QSGTexture::Linear);
        const double pixels=ShapeRasterCache::tilePixels/tile.worldRect.width();const auto ink=tile.inkRect;
        node->setSourceRect(QRectF(1+(ink.left()-tile.worldRect.left())*pixels,1+(ink.top()-tile.worldRect.top())*pixels,ink.width()*pixels,ink.height()*pixels));node->setRect(ink);root->appendChildNode(node);
    }
    return root;
}
struct ImageNode : QSGTransformNode {
    qint64 bitmapKey=0;
    void setCorners(const std::vector<Point>& corners){
        if(corners.size()!=4)return;
        const auto origin=corners[0],edge=corners[1]-origin;
        QMatrix4x4 matrix;matrix.translate(float(origin.x),float(origin.y));matrix.rotate(float(std::atan2(edge.y,edge.x)*180/std::numbers::pi),0,0,1);setMatrix(matrix);
        if(auto* texture=static_cast<QSGSimpleTextureNode*>(firstChild()))texture->setRect(0,0,length(edge),length(corners[3]-origin));
    }
};
template<class Object> QSGNode* imageNode(const Object& image,QQuickWindow* window,const QImage& bitmap){
    auto* root=new ImageNode;if(image.corners.size()!=4||!window||bitmap.isNull())return root;
    auto* node=new QSGSimpleTextureNode;auto* texture=window->createTextureFromImage(bitmap);if(!texture)return root;
    node->setTexture(texture);node->setOwnsTexture(true);node->setFiltering(QSGTexture::Linear);root->appendChildNode(node);root->setCorners(image.corners);root->bitmapKey=bitmap.cacheKey();return root;
}


}
QSGNode* CanvasItem::updatePaintNode(QSGNode* old,UpdatePaintNodeData*){
    InputDiagnosticSpan diagnostic("render-sync",8000);
    auto* root=static_cast<SceneRoot*>(old);if(!root)root=new SceneRoot;
    QMatrix4x4 matrix;matrix.translate(float(view_.pan.x),float(view_.pan.y));matrix.scale(float(view_.pixelsPerMm*view_.zoom));root->setMatrix(matrix);
    const Page* page=controller_?controller_->page():nullptr;
    const auto a=view_.screenToWorld({0,0}),b=view_.screenToWorld({width(),height()});
    const QRectF viewport(a.x,a.y,b.x-a.x,b.y-a.y);
    // Prepare the whole possible horizontal viewport once per divider gesture.
    // Its world center stays fixed as the dock changes width, so subsequent
    // frames can reuse meshes and masked tiles without traversing the document.
    const double extra=viewportResizing_&&window()?std::max(0.,double(window()->width())-width())/(2*view_.pixelsPerMm*view_.zoom):0;
    const auto coverage=viewport.adjusted(-extra,0,extra,0);
    const auto paper=page&&page->size.infinite?coverage.adjusted(-coverage.width()*.5,-coverage.height()*.5,coverage.width()*.5,coverage.height()*.5):QRectF(0,0,page?page->size.widthMm:0,page?page->size.heightMm:0);
    root->paper->setRect(paper);root->paper->setColor(page?fromRgba(page->background):QColor(Qt::transparent));
    root->clip->setClipRect(paper);
    const QRectF visible=coverage.intersected(paper);
    const double scale=view_.pixelsPerMm*view_.zoom;
    const bool navigating=viewportResizing_||viewRefinementTimer_.isActive()||affineSelectionPreview_||drawing();
    // Resolution bands avoid rebuilding masks for every 5% wheel step. While
    // navigating, existing textures are transformed; refinement runs at rest.
    const double physicalScale=scale*(window()?window()->devicePixelRatio():1.);
    const double targetRasterScale=std::pow(2.,std::ceil(std::log2(physicalScale)*2)/2);
    const auto bufferedVisible=visible.adjusted(-visible.width()*.25,-visible.height()*.25,visible.width()*.25,visible.height()*.25).intersected(root->paper->rect());
    const double gridScale=navigating&&root->grid?root->gridScale:targetRasterScale;
    const auto gridBounds=root->grid&&root->gridScale==gridScale&&root->gridBounds.contains(visible)?root->gridBounds:bufferedVisible;
    if(!page||root->pdfPageId!=page->id||root->pdfRevision!=(controller_?controller_->pdfImageRevision():0)){
        if(root->pdf){root->clip->removeChildNode(root->pdf);delete root->pdf;root->pdf=nullptr;}
        if(page&&page->pdf){const auto size=page->pdf->size.valid()?page->pdf->size:page->size;ImageObject base;base.corners={{0,0},{size.widthMm,0},{size.widthMm,size.heightMm},{0,size.heightMm}};
            root->pdf=imageNode(base,window(),controller_->pdfImage());root->clip->prependChildNode(root->pdf);}
        root->pdfPageId=page?page->id:"";root->pdfRevision=controller_?controller_->pdfImageRevision():0;
    }
    if(!page||!root->grid||root->gridStyle!=page->backgroundStyle||root->gridBounds!=gridBounds||root->gridScale!=gridScale){
        if(root->grid){root->clip->removeChildNode(root->grid);delete root->grid;root->grid=nullptr;}
        if(page&&page->backgroundStyle.gridType!=GridType::None){auto color=fromRgba(page->backgroundStyle.gridColor);color.setAlphaF(color.alphaF()*page->backgroundStyle.opacity);
            root->grid=meshNode(backgroundMesh(page->backgroundStyle,{gridBounds.left(),gridBounds.top(),gridBounds.right(),gridBounds.bottom()},4/gridScale),color);
            if(root->pdf)root->clip->insertChildNodeAfter(root->grid,root->pdf);else root->clip->prependChildNode(root->grid);root->gridStyle=page->backgroundStyle;root->gridBounds=gridBounds;root->gridScale=gridScale;}
    }

    // Pointer updates only change live ink. Do not traverse/sort the whole page
    // or refine cached objects on every sample of an otherwise unchanged scene.
    // Keep the prepared scene through release so the native browser can
    // resume before the canvas refines its settled viewport.
    const bool retainResizeScene=viewportResizing_||(root->wasViewportResizing&&viewRefinementTimer_.isActive());
    const bool resizeReuse=retainResizeScene&&root->wasViewportResizing&&state_==State::Idle
        &&root->documentScale==scale&&root->documentViewport.adjusted(-1e-6,-1e-6,1e-6,1e-6).contains(coverage);
    // Panning and zooming only change the root transform while the visible
    // ink stays inside the prepared region. Refine raster tiles at rest.
    const bool stableInk=page&&page->pdf&&page->images.empty()&&page->texts.empty()
        &&(state_==State::Idle||state_==State::Panning||state_==State::TouchGesture)
        &&editPreview_.empty()&&fragmentHoles_.empty()&&!affineSelectionPreview_;
    const bool navigationReuse=stableInk&&root->reusableInk&&viewRefinementTimer_.isActive()
        &&(visible.isEmpty()||root->inkCoverage.contains(visible));
    const bool reuseDocument=controller_
        &&root->documentRevision==controller_->documentRevision()
        &&root->pdfSceneRevision==controller_->pdfImageRevision()
        &&(navigationReuse||resizeReuse||(drawing()&&root->wasDrawing&&root->documentViewport==viewport));
    if(!reuseDocument){
    root->reusableInk=stableInk;
    root->inkCoverage=bufferedVisible;
    QSet<QString> present,rasterPresent;
    QElapsedTimer refinementBudget;refinementBudget.start();
    bool refined=false,refinementPending=false;
    int markerJobs=0;for(const auto& [id,cache]:root->rasterShapes)if(cache.hasPending)++markerJobs;
    if(page){
        // Cache completed meshes; changing a selected object invalidates only its node.
        auto all=objectViews(*page);
        std::erase_if(all,[&](const auto& object){const auto id=std::visit([](const auto* s){return s->id;},object);
            return (state_==State::Erasing&&std::any_of(eraseBefore_.begin(),eraseBefore_.end(),[&](const auto& s){return s.id==id;}))
                ||(state_==State::Erasing&&std::any_of(eraseShapesBefore_.begin(),eraseShapesBefore_.end(),[&](const auto& s){return s.id==id;}))
                ||(state_==State::Erasing&&std::any_of(eraseFillsBefore_.begin(),eraseFillsBefore_.end(),[&](const auto& s){return s.id==id;}))
                ||(!editPreview_.empty()&&selection_.contains(id))
                ||(!fragmentHoles_.empty()&&std::any_of(fragmentOriginals_.begin(),fragmentOriginals_.end(),[&](const auto& original){return objectId(original)==id;}));});
        if(!fragmentHoles_.empty()){
            for(const auto& object:fragmentHoles_)std::visit([&](const auto& item){all.emplace_back(&item);},object);
            if(fragmentImage_)all.emplace_back(&*fragmentImage_);
        }
        for(const auto& stroke:erasePreview_)all.emplace_back(&stroke);
        for(const auto& shape:eraseShapesPreview_)all.emplace_back(&shape);
        for(const auto& fill:eraseFillsPreview_)all.emplace_back(&fill);
        for(const auto& object:editPreview_)std::visit([&](const auto& s){all.emplace_back(&s);},object);
        std::stable_sort(all.begin(),all.end(),[](const auto& a,const auto& b){
            return std::visit([](const auto* s){return s->properties.zIndex;},a)<std::visit([](const auto* s){return s->properties.zIndex;},b);});
        QSGNode* previous=root->grid?root->grid:root->pdf;
        for(const auto& object:all){const auto& props=std::visit([](const auto* s)->const ObjectProperties&{return s->properties;},object);const auto id=std::visit([](const auto* s){return s->id;},object);
            if(!props.visible||QString::fromStdString(id)==editingTextId_)continue;
            const bool affineEditing=affineSelectionPreview_&&selection_.contains(id);
            const bool editing=!affineSelectionPreview_&&!editPreview_.empty()&&selection_.contains(id);
            const auto* imageObject=std::get_if<const ImageObject*>(&object);
            auto preparedBitmap=imageObject?controller_->preparedImage(**imageObject):QImage{};
            if(!preparedBitmap.isNull()&&(*imageObject)->corners.size()==4){
                const auto& corners=(*imageObject)->corners;
                const double density=std::min(preparedBitmap.width()/std::max(1e-6,length(corners[1]-corners[0])),preparedBitmap.height()/std::max(1e-6,length(corners[3]-corners[0])));
                if(physicalScale>density)preparedBitmap={};
            }
            const bool raster=window()&&preparedBitmap.isNull()&&std::visit([](const auto* s){
                using T=std::decay_t<decltype(*s)>;
                if constexpr(std::is_same_v<T,StrokeObject>)if(s->marker)return true;
                if constexpr(std::is_same_v<T,ShapeObject>)if(hasTranslucentBorder(*s))return true;
                if constexpr(std::is_same_v<T,StrokeObject>||std::is_same_v<T,ShapeObject>||std::is_same_v<T,ImageObject>)
                    return !s->erasedRegions.empty()||s->eraseMask.has_value();
                return false;
            },object);
            const auto* stroke=std::get_if<const StrokeObject*>(&object);
            const bool marker=raster&&stroke&&(*stroke)->marker;
            if(raster)rasterPresent.insert(QString::fromStdString(id));
            present.insert(QString::fromStdString(id));auto it=root->strokes.find(id);
            const bool unchanged=it!=root->strokes.end()&&it->second.revision==props.revision&&it->second.kind==object.index()&&!it->second.editing&&!editing;
            double rasterScale=targetRasterScale;
            if(raster&&!marker&&unchanged&&it->second.rasterScale>0){
                if(navigating)rasterScale=it->second.rasterScale;
                else if(it->second.rasterScale!=targetRasterScale){
                    // Refinement must not stall every object in the same frame.
                    // Always permit one object, then respect a small CPU budget.
                    if(refined&&refinementBudget.elapsed()>=4){rasterScale=it->second.rasterScale;refinementPending=true;}
                    else refined=true;
                }
            }
            const auto needed=unchanged?visible.intersected(it->second.objectBounds):visible;
            if(marker&&navigating&&unchanged)rasterScale=it->second.rasterScale;
            auto rasterBounds=unchanged&&it->second.rasterScale==rasterScale&&(needed.isEmpty()||it->second.rasterBounds.contains(needed))?it->second.rasterBounds:bufferedVisible;
            if(affineEditing&&raster&&unchanged){rasterScale=it->second.rasterScale;rasterBounds=it->second.rasterBounds;}
            if(marker&&unchanged&&needed.isEmpty()){rasterScale=it->second.rasterScale;rasterBounds=it->second.rasterBounds;}
            bool acceptMarker=false;
            if(marker){auto& cache=root->rasterShapes[id];
                if(!unchanged&&cache.hasPending){cache.pending.cancel();cache.pending={};cache.hasPending=false;--markerJobs;}
                if(unchanged&&cache.hasPending&&cache.pending.isFinished()){
                    const bool matches=cache.pendingRevision==props.revision&&cache.pendingScale==rasterScale&&(needed.isEmpty()||cache.pendingBounds.contains(needed));
                    if(!matches){cache.pending={};cache.hasPending=false;--markerJobs;}
                    else if(!refined||refinementBudget.elapsed()<4){acceptMarker=true;refined=true;rasterScale=cache.pendingScale;rasterBounds=cache.pendingBounds;}
                }
                if(unchanged&&!acceptMarker&&(rasterScale!=it->second.rasterScale||rasterBounds!=it->second.rasterBounds)){
                    if(!cache.hasPending&&markerJobs<2&&state_!=State::Erasing&&!drawing()){
                        cache.pendingRevision=props.revision;cache.pendingScale=rasterScale;cache.pendingBounds=rasterBounds;cache.hasPending=true;++markerJobs;
                        // Own the snapshot; the worker never reads the document,
                        // scene nodes or graphics resources. Stale results are
                        // discarded after edits, undo, page changes or new zoom.
                        cache.pending=QtConcurrent::run([snapshot=**stroke,rasterScale,rasterBounds]{ShapeRasterCache result;result.update(snapshot,rasterScale,rasterBounds);return result;});
                    }
                    rasterScale=it->second.rasterScale;rasterBounds=it->second.rasterBounds;refinementPending=true;
                }
            }
            bool reuseImage=false,imageTextureChanged=imageObject&&it!=root->strokes.end()&&(raster==(dynamic_cast<ImageNode*>(it->second.node)!=nullptr));
            if(!raster&&it!=root->strokes.end()&&it->second.kind==object.index())if(const auto* image=std::get_if<const ImageObject*>(&object)){
                auto* node=dynamic_cast<ImageNode*>(it->second.node);
                imageTextureChanged=imageTextureChanged||(node&&node->bitmapKey!=(preparedBitmap.isNull()?controller_->image(id):preparedBitmap).cacheKey());
                if(node&&node->firstChild()&&!imageTextureChanged){
                    // Moving, resizing and rotating preserve the bitmap. Keep its
                    // texture resident instead of uploading it on every event.
                    node->setCorners((*image)->corners);it->second.revision=props.revision;it->second.editing=editing;reuseImage=true;
                }
            }
            if(!reuseImage&&it!=root->strokes.end()&&(imageTextureChanged||it->second.revision!=props.revision||it->second.kind!=object.index()||it->second.editing||editing||(raster&&(it->second.rasterScale!=rasterScale||it->second.rasterBounds!=rasterBounds)))){auto* container=it->second.container();root->clip->removeChildNode(container);delete container;root->strokes.erase(it);it=root->strokes.end();}
            if(it==root->strokes.end()){auto* node=std::visit([&](const auto* s)->QSGNode*{
                using T=std::decay_t<decltype(*s)>;
                if constexpr(std::is_same_v<T,TextObject>){
                    const auto* preview=editing&&textResizeVisual_?&*textResizeVisual_:nullptr;
                    auto* node=imageNode(*s,window(),preview?preview->text:controller_->image(s->id));
                    const auto vertices=preview?std::span<const Point>(preview->math):controller_->mathGeometry(s->id);if(!vertices.empty()&&s->corners.size()==4){
                        const auto origin=s->corners[0];const auto edge=s->corners[1]-origin;
                        // Meshes are in local mm; resizing is a geometry transform.
                        auto* transform=new QSGTransformNode;QMatrix4x4 m;
                        const auto natural=preview?preview->naturalSize:controller_->textSize(s->id);m.scale(float(length(edge)/natural.width()),float(length(s->corners[3]-origin)/natural.height()));transform->setMatrix(m);
                        const auto colors=preview?std::span<const MathColorRun>(preview->mathColors):controller_->mathColors(s->id);
                        if(colors.empty())transform->appendChildNode(meshNode(vertices,fromRgba(s->style.rgba)));
                        else for(const auto& run:colors)if(run.start<=vertices.size()&&run.count<=vertices.size()-run.start)transform->appendChildNode(meshNode(vertices.subspan(run.start,run.count),fromRgba(run.rgba)));
                        node->appendChildNode(transform);
                    }return node;
                }else if constexpr(std::is_same_v<T,ImageObject>){if(raster)return rasterShapeNode(*s,window(),root->rasterShapes[s->id],rasterScale,rasterBounds,controller_->image(s->id));return imageNode(*s,window(),preparedBitmap.isNull()?controller_->image(s->id):preparedBitmap);}else if constexpr(std::is_same_v<T,StrokeObject>){if(raster){auto& cache=root->rasterShapes[s->id];if(acceptMarker){cache.raster=cache.pending.takeResult();cache.textures.clear();cache.hasPending=false;cache.prepared=true;--markerJobs;}return rasterShapeNode(*s,window(),cache,rasterScale,rasterBounds);}return objectNode(*s,window());}else {
                    if(raster)return rasterShapeNode(*s,window(),root->rasterShapes[s->id],rasterScale,rasterBounds);
                    return objectNode(*s);
                }
},object);it=root->strokes.emplace(id,SceneRoot::Entry{node,props.revision,object.index(),editing}).first;root->clip->appendChildNode(node);it->second.rasterScale=rasterScale;it->second.rasterBounds=rasterBounds;
                if(raster)it->second.objectBounds=std::visit([](const auto* s){const auto area=bounds(CanvasObject(*s));double padding=0;if constexpr(requires{s->style;})padding=s->style.maxWidthMm*.5;return QRectF(QPointF(area.left-padding,area.top-padding),QPointF(area.right+padding,area.bottom+padding));},object);
            }
            // A view transform does not change stacking. Detaching every object
            // here invalidates the renderer's batches on every wheel event.
            // Touch the child list only when an edit really changes its order.
            auto& entry=it->second;
            if(affineEditing){
                if(!entry.preview){entry.preview=new QSGTransformNode;root->clip->insertChildNodeBefore(entry.preview,entry.node);root->clip->removeChildNode(entry.node);entry.preview->appendChildNode(entry.node);}
                const QMatrix4x4 preview(selectionPreviewTransform_);if(entry.preview->matrix()!=preview)entry.preview->setMatrix(preview);
            }else if(entry.preview){
                entry.preview->removeChildNode(entry.node);root->clip->insertChildNodeBefore(entry.node,entry.preview);root->clip->removeChildNode(entry.preview);delete entry.preview;entry.preview=nullptr;
            }
            if(raster&&root->reusableInk){
                const auto required=bufferedVisible.intersected(entry.objectBounds);
                if(!required.isEmpty()&&!entry.rasterBounds.contains(required))root->reusableInk=false;
            }
            const auto objectVisible=affineEditing?selectionPreviewTransform_.inverted().mapRect(visible)
                :stableInk?bufferedVisible:visible;
            if(!raster)for(auto* child=entry.node->firstChild();child;child=child->nextSibling())if(auto* ink=dynamic_cast<InkGeometryNode*>(child))ink->setVisibleIn(objectVisible.adjusted(-1/physicalScale,-1/physicalScale,1/physicalScale,1/physicalScale));
            auto* node=entry.container();
            if(node->previousSibling()!=previous){
                root->clip->removeChildNode(node);
                if(previous)root->clip->insertChildNodeAfter(node,previous);
                else root->clip->prependChildNode(node);
            }
            previous=node;
        }
    }
    if(refinementPending)QMetaObject::invokeMethod(this,[this]{QTimer::singleShot(16,this,[this]{update();});},Qt::QueuedConnection);
    for(auto it=root->strokes.begin();it!=root->strokes.end();){if(!present.contains(QString::fromStdString(it->first))){auto* container=it->second.container();root->clip->removeChildNode(container);delete container;it=root->strokes.erase(it);}else ++it;}
    std::erase_if(root->rasterShapes,[&](const auto& entry){return !rasterPresent.contains(QString::fromStdString(entry.first));});
    root->documentRevision=controller_?controller_->documentRevision():0;
    root->pdfSceneRevision=controller_?controller_->pdfImageRevision():0;
    root->documentViewport=coverage;
    root->documentScale=scale;
    }
    root->wasDrawing=drawing();
    root->wasViewportResizing=retainResizeScene;
    const bool liveMarker=drawing()&&!previewShape_&&current_.marker&&window();
    const bool livePen=drawing()&&!previewShape_&&!current_.marker
        &&(current_.style.rgba&255)==255;
    if(liveMarker){
        root->livePen={};
        appendLiveMarker(*root,current_,window(),std::clamp(physicalScale,1.,12.));
    }else if(livePen){
        auto& cache=root->livePen;
        if(cache.id!=current_.id||cache.revision!=current_.properties.revision){
            if(root->live){root->clip->removeChildNode(root->live);delete root->live;}
            root->live=new QSGNode;root->clip->appendChildNode(root->live);
            root->liveMarker={};cache={current_.id,current_.properties.revision};
        }
        if(cache.tail){root->live->removeChildNode(cache.tail);delete cache.tail;cache.tail=nullptr;}
        // Only seal samples whose smoothing window can no longer change.
        // Overlap one sample at each seam; opaque round caps cover the join.
        const bool smoothingFreehand=smoothFreehand_&&(state_==State::Drawing||state_==State::PossibleHold);
        const auto stable=smoothingFreehand?std::min(liveCurveStableSamples_,current_.samples.size()):current_.samples.size();
        constexpr std::size_t chunkSize=128;
        const auto appendChunk=[&](std::size_t first,std::size_t end){
            StrokeObject chunk;chunk.style=current_.style;
            chunk.samples.assign(current_.samples.begin()+first,current_.samples.begin()+end);
            auto* node=new QSGNode;appendMeshNodes(*node,strokeDisplayMesh(chunk,cache.distanceMm),fromRgba(chunk.style.rgba));
            root->live->appendChildNode(node);return node;
        };
        while(cache.sealed+chunkSize<stable){
            appendChunk(cache.sealed,cache.sealed+chunkSize+1);
            for(std::size_t i=cache.sealed;i<cache.sealed+chunkSize;++i)
                cache.distanceMm+=length(current_.samples[i+1].position-current_.samples[i].position);
            cache.sealed+=chunkSize;
        }
        if(cache.sealed<current_.samples.size())cache.tail=appendChunk(cache.sealed,current_.samples.size());
    }else{
    root->livePen={};
    if(root->live){root->clip->removeChildNode(root->live);delete root->live;root->live=nullptr;}
    root->liveMarker={};
    if(drawing()){
        root->live=new QSGNode;
        if(previewShape_&&window()&&hasTranslucentBorder(*previewShape_))
            root->live->appendChildNode(rasterShapeNode(*previewShape_,window(),root->rasterShapes[previewShape_->id],targetRasterScale,bufferedVisible));
        else if(previewShape_)root->live->appendChildNode(objectNode(*previewShape_));
        else root->live->appendChildNode(objectNode(current_,window(),std::clamp(physicalScale,1.,12.)));
        root->clip->appendChildNode(root->live);
    }
    }
    return root;
}
}
