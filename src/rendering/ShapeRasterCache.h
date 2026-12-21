#pragma once
#include "documents/Document.h"
#include <QImage>
#include <QPainterPath>
#include <QRectF>
#include <map>
namespace scalar {
inline bool hasTranslucentBorder(const ShapeObject& shape){
    const auto alpha=shape.style.rgba&255;
    return alpha>0&&alpha<255;
}
// Build the stroke once for the whole shape, including round joins and caps.
struct TranslucentShapePaths {
    QPainterPath fill,border;
    TranslucentShapePaths(const ShapeObject&,const std::vector<Point>& outline);
    void paint(QPainter&,const ShapeObject&) const;
};
// Fixed-size visibility tiles: brush work depends on its pixel footprint,
// not on the number of triangles produced by earlier cuts.
class ShapeRasterCache {
public:
    static constexpr int tilePixels=256;
    using Key=std::pair<int,int>;
    struct Tile {
        QRectF worldRect;
        QRectF inkRect;
        QImage original,mask,image;
        std::vector<std::uint8_t> coverage; // four fixed subpixel visibility samples
        std::size_t applied=0;
        std::uint64_t revision=0;
    };
    void update(const ShapeObject& shape,double pixelsPerMm,QRectF visible);
    void update(const StrokeObject& stroke,double pixelsPerMm,QRectF visible);
    void update(const ImageObject& image,const QImage& bitmap,double pixelsPerMm,QRectF visible);
    const std::map<Key,Tile>& tiles() const {return tiles_;}
    std::size_t updatedTiles() const {return updatedTiles_;}
private:
    void updateImpl(const ShapeObject& shape,double pixelsPerMm,QRectF visible,const StrokeObject* stroke,const QImage* bitmap=nullptr);
    std::map<Key,Tile> tiles_;
    std::vector<double> signature_;
    std::vector<ErasedRegion> applied_;
    std::vector<PointerSample> displaySamples_;
    double scale_=0;
    QImage permanentMask_;
    std::uint64_t generation_=0;
    std::size_t updatedTiles_=0;
};
}
