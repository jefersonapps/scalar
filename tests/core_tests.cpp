#include "commands/History.h"
#include "selection/SelectionModel.h"
#include "rendering/StrokeMesh.h"
#include "rendering/BackgroundMesh.h"
#include <iostream>
#include <fstream>
#include "persistence/ZipArchive.h"
#include <stdexcept>
#include <set>
#include <numbers>
using namespace scalar;
void check(bool b,const char* message) { if(!b) throw std::runtime_error(message); }
void near(double a,double b) { check(std::abs(a-b)<1e-9,"numeric mismatch"); }
int main(int argc,char** argv) {
    try {
        near(PageSize::a4().widthMm,210); near(PageSize::a4().heightMm,297);
        near(PageSize::a4(true).widthMm,297); near(PageSize::a4(true).heightMm,210);
        near(PageSize::letter().widthMm,215.9); near(PageSize::letter(true).widthMm,279.4);
        check(!PageSize{0,297}.valid(),"zero size accepted");
        check(!PageSize{NAN,297}.valid(),"NaN accepted");
        ViewTransform view;
        for(double z:{0.05,1.,1.25,1.5,2.,8.}) {
            view.zoom=z; auto p=view.screenToWorld(view.worldToScreen({43.7,-12})); near(p.x,43.7); near(p.y,-12);
            const auto w=view.screenToWorld({300,240}); view.zoomAt({300,240},1.1);
            near(view.screenToWorld({300,240}).x,w.x); near(view.screenToWorld({300,240}).y,w.y);
        }
        {
            Page page;StrokeObject stroke;stroke.id=newId();stroke.samples={{{0,0},1},{{100,100},1}};page.strokes.push_back(stroke);
            SelectionModel selection;
            selection.marquee(page,{45,40,55,60},false,true);check(selection.contains(stroke.id),"crossing marquee missed stroke segment");
            selection.marquee(page,{45,40,55,60},false,false);check(selection.ids().empty(),"containment marquee selected partial stroke");
            selection.marquee(page,{0,80,10,90},false,true);check(selection.ids().empty(),"crossing marquee selected empty bounding-box corner");
            selection.marquee(page,{-1,-1,101,101},false,false);check(selection.contains(stroke.id),"containment marquee missed full stroke");
            page.strokes[0].properties.locked=true;selection.marquee(page,{-1,-1,101,101},false,true);check(selection.ids().empty(),"marquee selected locked object");
            page.strokes[0].properties.locked=false;page.strokes[0].properties.visible=false;selection.marquee(page,{-1,-1,101,101},false,true);check(selection.ids().empty(),"marquee selected hidden object");
            TextObject text;text.id=newId();text.corners={{20,20},{40,20},{40,40},{20,40}};page.texts.push_back(text);
            selection.marquee(page,{35,35,50,50},false,true);check(selection.contains(text.id),"crossing marquee missed text");
            selection.marquee(page,{200,200,210,210},true,true);check(selection.contains(text.id),"additive marquee lost selection");
        }
        PenStyle style; near(style.maxWidthMm,0.40); near(style.width(0),style.minWidthMm); near(style.width(1),style.maxWidthMm);
        const std::vector<PointerSample> curve{{{0,0},.2},{{1,1},.6},{{2,0},.8},{{3,1},1}};
        const auto curved=smoothStrokeSamples(curve);
        check(curved.front().position==curve.front().position&&curved.back().position==curve.back().position,"curve endpoints moved");
        check(curved.size()>curve.size(),"curves not interpolated");
        for(std::size_t i=1;i+1<curved.size();++i){
            const auto before=curved[i].position-curved[i-1].position,after=curved[i+1].position-curved[i].position;
            if(length(before)>1e-8&&length(after)>1e-8)check((before.x*after.x+before.y*after.y)/(length(before)*length(after))>.85,"interpolated handwriting has abrupt corners");
        }
        for(const auto& sample:curved){check(std::isfinite(sample.position.x)&&std::isfinite(sample.position.y),"invalid curve coordinate");check(sample.pressure>=.2&&sample.pressure<=1,"curve pressure overshoot");}
        const auto line=smoothStrokeSamples({{{0,0},1},{{1,0},1},{{2,0},1}});
        for(const auto& sample:line)near(sample.position.y,0);
        check(smoothStrokeSamples({{{1,2},1}}).size()==1,"smoothing lost tap");
        std::vector<PointerSample> graph;for(int i=0;i<=120;++i)graph.push_back({{i*.25,std::sin(i*.25/4)*5+(i%2?.35:-.35)},.2+.6*i/120});
        const auto held=smoothHeldStrokeSamples(graph);check(held.front().position==graph.front().position&&held.back().position==graph.back().position,"hold smoothing moved graph endpoints");
        double roughError=0,smoothError=0;for(const auto& sample:graph)roughError+=std::pow(sample.position.y-std::sin(sample.position.x/4)*5,2);for(const auto& sample:held){smoothError+=std::pow(sample.position.y-std::sin(sample.position.x/4)*5,2);check(sample.pressure>=.2&&sample.pressure<=.8+1e-9,"hold smoothing changed pressure range");}
        check(smoothError/held.size()<roughError/graph.size()*.5,"hold smoothing did not remove graph jitter");
        check(smoothHeldStrokeSamples({{{1,2},.5}}).size()==1,"hold smoothing lost dot");
        // Graph-sized waves survive a tiny local averaging kernel. Hold
        // smoothing should remove them at different scales and orientations.
        for(const double scale:{.3,1.,3.,30.})for(const double rotation:{0.,.65}){
            std::vector<PointerSample> parabola;std::vector<Point> ideal;
            const auto move=[&](Point p){return rotatePoint(p*scale,{},rotation)+Point{80,30};};
            for(int i=0;i<=240;++i){const double t=i/240.,x=-30+60*t;const Point p{x,.06*x*x};ideal.push_back(p);
                const double wave=(.9*std::sin(t*14*std::numbers::pi)+.25*std::sin(t*38*std::numbers::pi))*std::sin(t*std::numbers::pi);
                const Point normal{- .12*x,1};parabola.push_back({move(p+normal*(wave/length(normal))),.2+.6*t});}
            const auto result=smoothHeldStrokeSamples(parabola);
            const auto error=[&](const auto& samples){double sum=0;for(const auto& sample:samples){const auto p=rotatePoint((sample.position-Point{80,30})*(1/scale),{},-rotation);double distance=1e9;for(std::size_t i=1;i<ideal.size();++i)distance=std::min(distance,distanceToSegment(p,ideal[i-1],ideal[i]));sum+=distance*distance;}return sum/samples.size();};
            const double originalError=error(parabola),smoothedError=error(result);
            if(smoothedError>=originalError*.20)std::cerr<<"parabola scale="<<scale<<" rotation="<<rotation<<" original error="<<originalError<<" smoothed error="<<smoothedError<<'\n';
            check(smoothedError<originalError*.20,"hold smoothing left broad waves in a parabola");
            check(result.front().position==parabola.front().position&&result.back().position==parabola.back().position,"strong smoothing moved graph endpoints");
            double bottom=1e9;for(const auto& sample:result){const auto p=rotatePoint((sample.position-Point{80,30})*(1/scale),{},-rotation);bottom=std::min(bottom,p.y);check(std::isfinite(p.x)&&std::isfinite(p.y),"strong smoothing produced invalid coordinates");}
            check(std::abs(bottom)<1,"strong smoothing flattened the parabola vertex");
            std::vector<Point> coarse{result.front().position};double accumulated=0;
            for(std::size_t i=1;i<result.size();++i){accumulated+=length(result[i].position-result[i-1].position);if(accumulated>=2*scale){coarse.push_back(result[i].position);accumulated=0;}}
            int reverseTurns=0;for(std::size_t i=2;i<coarse.size();++i){const auto a=coarse[i-1]-coarse[i-2],b=coarse[i]-coarse[i-1];if(std::atan2(a.x*b.y-a.y*b.x,a.x*b.x+a.y*b.y)<-.015)++reverseTurns;}
            check(reverseTurns<=1,"smoothed parabola still contains visible curvature reversals");
        }
        const std::vector<PointerSample> sparse{{{0,0},.1},{{50,40},.9},{{100,0},.3},{{150,40},.7}};
        const auto adaptive=smoothStrokeSamples(sparse);check(adaptive.size()>200,"large curved strokes were left as coarse segments");
        for(const auto& sample:adaptive){check(std::isfinite(sample.position.x)&&std::isfinite(sample.position.y),"adaptive curve invalid");check(sample.pressure>=.1&&sample.pressure<=.9,"adaptive pressure overshoot");}
        // Replacing only the provisional tip must match full materialization.
        std::vector<PointerSample> incremental{sparse.front()},prefix{sparse.front()};std::size_t stable=1;
        for(std::size_t i=1;i<sparse.size();++i){prefix.push_back(sparse[i]);incremental.resize(stable);if(prefix.size()>=3){appendSmoothStrokeSegment(prefix,prefix.size()-3,incremental);stable=incremental.size();}appendSmoothStrokeSegment(prefix,prefix.size()-2,incremental);}
        check(incremental.size()==adaptive.size(),"incremental curve differs from final curve");for(std::size_t i=0;i<adaptive.size();++i){near(length(incremental[i].position-adaptive[i].position),0);near(incremental[i].pressure,adaptive[i].pressure);}
        const auto flowing=smoothStrokeSamples({{{0,0},.1},{{10,0},.5},{{20,0},.9},{{30,0},.5}});bool curvedPressure=false;
        for(const auto& sample:flowing)if(sample.position.x>10&&sample.position.x<20){const double linear=.5+.4*(sample.position.x-10)/10;if(std::abs(sample.pressure-linear)>.01)curvedPressure=true;}
        check(curvedPressure,"pressure transitions remained angular");
        check(style.width(0.3)<style.width(0.8),"pressure not monotonic");
        StrokeObject stroke{newId(),style,{{{0,0},0.2},{{10,0},0.8},{{10,0},1}}};
        const auto mesh=strokeMesh(stroke); check(!mesh.empty() && mesh.size()%3==0,"invalid mesh");
        for(auto p:mesh) check(std::isfinite(p.x)&&std::isfinite(p.y),"non-finite mesh");
        check(strokeMesh({newId(),style,{{{2,3},1}}}).size()==36,"tap lost");
        Page page; History history; history.add(page,stroke); history.add(page,{newId(),style,{{{5,5},1}}});
        check(history.undo(page)&&page.strokes.size()==1,"undo");
        check(history.redo(page)&&page.strokes.size()==2,"redo");
        check(history.undo(page),"undo branch"); history.add(page,{newId(),style,{{{7,7},1}}});
        check(!history.canRedo() && !history.redo(page),"redo branch retained");
        const auto stored=page.strokes.front().samples.front().position;
        view.zoomAt({100,100},2); check(page.strokes.front().samples.front().position==stored,"zoom mutated document");
        BackgroundStyle background;History backgroundHistory;Page gridPage;
        background.gridType=GridType::Square;background.spacingX=5;background.spacingY=10;
        backgroundHistory.background(gridPage,0x18221eff,background);
        check(backgroundHistory.undo(gridPage)&&gridPage.background==0xffffffff&&gridPage.backgroundStyle.gridType==GridType::None,"background undo");
        check(backgroundHistory.redo(gridPage)&&gridPage.backgroundStyle.spacingY==10,"background redo");
        for(auto type:{GridType::Ruled,GridType::Square,GridType::Dots,GridType::Millimetric,GridType::Isometric}){
            background.gridType=type;const auto grid=backgroundMesh(background,{0,0,210,297},1);
            check(!grid.empty()&&grid.size()%3==0,"invalid grid mesh");for(auto p:grid)check(std::isfinite(p.x)&&std::isfinite(p.y),"nonfinite grid");
        }
        background.spacingX=0;check(backgroundMesh(background,{0,0,210,297}).empty(),"zero grid spacing accepted");
        TextObject text;text.id=newId();text.source="Aula";text.corners={{10,10},{30,10},{30,20},{10,20}};
        check(hitTest(text,{15,15},0),"text hit test");
        const auto moved=transformed(text,{},{5,8},2,2);near(bounds(moved).left,25);near(bounds(moved).top,28);
        History textHistory;Page textPage;textHistory.apply(textPage,{{{},CanvasObject(text)}},CommandKind::AddObject);
        check(textPage.texts.size()==1&&textHistory.undo(textPage)&&textPage.texts.empty()&&textHistory.redo(textPage)&&textPage.texts.size()==1,"text history");
        const std::string fixture="{\"format\":\"scalar.board\",\"version\":1,\"units\":\"mm\"}";
        const Bytes payload(fixture.begin(),fixture.end());
        const auto archive=packBoard(payload); const auto decoded=unpackBoard(archive);
        check(bool(decoded)&&decoded.json==payload,"ZIP roundtrip");
        const auto inspected=inspectBoard(archive);check(bool(inspected)&&inspected.json.data()==archive.data()+42&&inspected.json.size()==payload.size(),"ZIP borrowed payload inspection");
        const std::string known="123456789";const auto knownArchive=packBoard(std::span(reinterpret_cast<const std::uint8_t*>(known.data()),known.size()));
        check(knownArchive[14]==0x26&&knownArchive[15]==0x39&&knownArchive[16]==0xf4&&knownArchive[17]==0xcb,"ZIP CRC-32 differs from standard check vector");
        for(std::size_t n=0;n<archive.size();++n)check(!unpackBoard(std::span(archive.data(),n)),"truncated ZIP accepted");
        auto damaged=archive;damaged[45]^=1;check(!unpackBoard(damaged)&&!inspectBoard(damaged),"CRC failure accepted");
        damaged=archive;damaged[18]=255;damaged[19]=255;damaged[20]=255;damaged[21]=255;check(!unpackBoard(damaged),"oversized ZIP accepted");
        damaged=archive;damaged[8]=8;check(!unpackBoard(damaged),"unsupported compression accepted");
        std::ofstream out(argc>1?argv[1]:"fixture.board",std::ios::binary);check(bool(out),"fixture file open failed");out.write(reinterpret_cast<const char*>(archive.data()),std::streamsize(archive.size()));
        std::set<std::string> ids; for(int i=0;i<10000;++i) check(ids.insert(newId()).second,"duplicate id");
        std::cout << "PASS: physical sizes, orientation, coordinate transforms, zoom anchor, pressure, mesh, taps, undo/redo, IDs, ZIP, CRC, truncation\n";
    } catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
