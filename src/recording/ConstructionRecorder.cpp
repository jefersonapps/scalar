#include <QCoreApplication>
#include "ConstructionRecorder.h"
#include "EncoderInstaller.h"
#include "geometry/Geometry.h"
#include "rendering/PageRenderer.h"
#include "persistence/ProjectStore.h"
#include <QtConcurrent>
#include <QImage>
#include <QPainter>
#include <QProcess>
#include <QStandardPaths>
#include <QFile>
#include <QSaveFile>
#include <QDir>
#include <cmath>
#include <unordered_set>
#include <utility>
namespace scalar {
namespace {
constexpr int stepMs=800;
constexpr int drawMs=650;
constexpr int exportFps=15;
constexpr int framesPerStep=stepMs*exportFps/1000;

std::optional<Page> readStep(const QString& path){
    QFile file(path+".json");
    if(!file.open(QIODevice::ReadOnly))return {};
    auto state=ProjectStore::deserialize(file.readAll());
    if(!state||state.project.pages.empty())return {};
    return std::move(state.project.pages.front());
}

void appendGrowingStroke(Page& page,StrokeObject stroke,double progress,quint64 revision){
    if(stroke.samples.size()<2)return;
    double total=0;
    for(size_t i=1;i<stroke.samples.size();++i)
        total+=length(stroke.samples[i].position-stroke.samples[i-1].position);
    double remaining=total*progress;
    if(remaining<=0)return;
    for(size_t i=1;i<stroke.samples.size();++i){
        const auto& start=stroke.samples[i-1];
        auto& end=stroke.samples[i];
        const auto delta=end.position-start.position;
        const auto segment=length(delta);
        if(segment>remaining){
            const auto fraction=remaining/segment;
            end.position=start.position+delta*fraction;
            end.pressure=start.pressure+(end.pressure-start.pressure)*fraction;
            stroke.samples.resize(i+1);
            break;
        }
        remaining-=segment;
    }
    stroke.id="replay:"+stroke.id;
    stroke.properties.revision=revision;
    page.strokes.push_back(std::move(stroke));
}

Page growingStep(const Page& before,const Page& after,double progress,quint64 revision){
    if(progress>=1)return after;
    Page frame=before;
    std::unordered_set<std::string> existing;
    for(const auto& stroke:before.strokes)existing.insert(stroke.id);
    for(const auto& shape:before.shapes)existing.insert(shape.id);
    for(const auto& stroke:after.strokes)
        if(!existing.contains(stroke.id))appendGrowingStroke(frame,stroke,progress,revision);
    for(const auto& shape:after.shapes){
        if(existing.contains(shape.id))continue;
        StrokeObject outline{shape.id,shape.style,{},shape.properties,false,shape.erasedRegions,shape.eraseMask};
        for(const auto point:shapeOutline(shape))outline.samples.push_back({point});
        if(!outline.samples.empty()&&shape.kind!=ShapeKind::Line&&shape.kind!=ShapeKind::CircularArc)
            outline.samples.push_back(outline.samples.front());
        appendGrowingStroke(frame,std::move(outline),progress,revision);
    }
    return frame;
}

QString saveFrame(const Page& page,QRectF region,const QString& path){
    QImage image(1280,720,QImage::Format_RGB32);
    image.fill(QColor((page.background>>24)&255,(page.background>>16)&255,(page.background>>8)&255));
    QPainter painter(&image);
    const double scale=std::min(1280./region.width(),720./region.height());
    painter.translate((1280-region.width()*scale)/2,(720-region.height()*scale)/2);
    painter.scale(scale,scale);
    painter.translate(-region.x(),-region.y());
    const auto error=paintPage(painter,page,scale);
    painter.end();
    if(!error.isEmpty())return error;
    return image.save(path,"PNG")?QString{}:QCoreApplication::translate("Scalar", "Não foi possível gravar um quadro da animação.");
}
}
ConstructionRecorder::ConstructionRecorder(QObject* parent):QObject(parent){
    connect(this,&ConstructionRecorder::changed,this,&ConstructionRecorder::playheadChanged);
    connect(this,&ConstructionRecorder::replayFrameChanged,this,&ConstructionRecorder::playheadChanged);
    timer_.setInterval(1000/30);
    connect(&timer_,&QTimer::timeout,this,&ConstructionRecorder::advancePlayback);
    encoderProgressTimer_.setInterval(150);
    connect(&encoderProgressTimer_,&QTimer::timeout,this,&ConstructionRecorder::changed);
    connect(&encoderWorker_,&QFutureWatcher<QString>::finished,this,[this]{
        encoderProgressTimer_.stop();
        encoderInstallPending_=false;
        encoderError_=encoderCancelled_?QString{}:encoderWorker_.result();
        if(!encoderCancelled_&&encoderError_.isEmpty()){
            emit encoderInstalled();
            const auto destination=std::exchange(pendingDestination_,QUrl{});
            const auto format=std::exchange(pendingFormat_,QString{});
            if(!destination.isEmpty())exportAnimation(destination,format);
        }
        emit changed();
    });
    connect(&worker_,&QFutureWatcher<QString>::finished,this,[this]{
        captureBusy_=false;const auto failure=worker_.result();
        if(failure.isEmpty())frames_.append(directory_.filePath(QString("%1-%2.png").arg(generation_).arg(frames_.size())));
        else {error_=failure;recording_=false;queue_.clear();}
        process();emit changed();
    });
    connect(&exportWorker_,&QFutureWatcher<QString>::finished,this,[this]{error_=exportWorker_.result();exportStatus_=error_.isEmpty()?QCoreApplication::translate("Scalar", "Animação exportada"):"";emit changed();});
}
ConstructionRecorder::~ConstructionRecorder(){
    encoderCancelled_=true;
    worker_.waitForFinished();exportWorker_.waitForFinished();encoderWorker_.waitForFinished();
}
bool ConstructionRecorder::encoderAvailable() const{return !constructionEncoder().isEmpty();}
void ConstructionRecorder::installEncoder(){
    if(installingEncoder())return;
    encoderError_.clear();
    encoderProgress_=0;encoderCancelled_=false;encoderInstallPending_=true;
    encoderWorker_.setFuture(QtConcurrent::run([this]{return installConstructionEncoder(encoderProgress_,encoderCancelled_);}));
    encoderProgressTimer_.start();emit changed();
}
void ConstructionRecorder::cancelEncoderInstall(){
    encoderCancelled_=true;
    pendingDestination_.clear();pendingFormat_.clear();encoderError_.clear();
    emit changed();
}
void ConstructionRecorder::start(const Page& page,QRectF region){
    if(pending()||exporting()||installingEncoder()||!directory_.isValid()||!region.isValid()||!std::isfinite(region.width())||!std::isfinite(region.height()))return;
    clear();region_=region;pageId_=page.id;recording_=true;capture(page);
}
void ConstructionRecorder::capture(const Page& page){
    if(!recording_)return;
    if(page.id!=pageId_){stop();return;}
    queue_.push_back(page);process();emit changed();
}
void ConstructionRecorder::process(){
    if(captureBusy_||queue_.empty())return;
    captureBusy_=true;
    auto page=std::move(queue_.front());queue_.pop_front();
    const auto region=region_;const auto path=directory_.filePath(QString("%1-%2.png").arg(generation_).arg(frames_.size()));
    worker_.setFuture(QtConcurrent::run([page=std::move(page),region,path]{
        const auto error=saveFrame(page,region,path);
        if(!error.isEmpty())return error;
        QSaveFile state(path+".json");const auto bytes=ProjectStore::serialize(Project{"recording","Construction","","",{page}});
        if(!state.open(QIODevice::WriteOnly)||state.write(bytes)!=bytes.size()||!state.commit())return QCoreApplication::translate("Scalar", "Não foi possível guardar os objetos do passo.");
        return QString{};
    }));
}
void ConstructionRecorder::stop(){recording_=false;timer_.stop();emit changed();}
void ConstructionRecorder::seek(int value){
    if(recording_||pending()||count()==0)return;
    const auto target=std::clamp(value,0,count()-1);
    auto page=readStep(frames_[target]);
    if(!page){error_=QCoreApplication::translate("Scalar", "Não foi possível abrir o passo gravado.");emit changed();return;}
    const bool sameStep=position_==target;
    timer_.stop();transitionStart_.reset();transitionEnd_.reset();pausedMs_=0;fraction_=0;
    replay_=std::move(page);position_=target;
    if(sameStep)emit replayFrameChanged();
    emit changed();
}
void ConstructionRecorder::scrub(double value){
    if(recording_||pending()||count()<2||!std::isfinite(value))return;
    value=std::clamp(value,0.,double(count()-1));
    const int index=int(value);
    if(value==index){seek(index);return;}
    const bool notify=playing()||position_!=index;
    timer_.stop();
    // Keep both snapshots in memory while dragging within the same step.
    if(position_!=index||!transitionEnd_){
        auto start=readStep(frames_[index]);
        auto end=readStep(frames_[index+1]);
        if(!start||!end){error_=QCoreApplication::translate("Scalar", "Não foi possível abrir o passo gravado.");emit changed();return;}
        transitionStart_=std::move(start);
        transitionEnd_=std::move(end);
        position_=index;
    }
    fraction_=value-index;
    pausedMs_=int(fraction_*stepMs);
    renderTransition();
    if(notify)emit changed();
}
void ConstructionRecorder::renderTransition(){
    const auto progress=std::min(.999,fraction_*stepMs/drawMs);
    replay_=growingStep(*transitionStart_,*transitionEnd_,progress,++replayRevision_);
    emit replayFrameChanged();
}
void ConstructionRecorder::advancePlayback(){
    if(!transitionEnd_){
        if(!replay_||position_+1>=count()){timer_.stop();emit changed();return;}
        transitionEnd_=readStep(frames_[position_+1]);
        if(!transitionEnd_){timer_.stop();error_=QCoreApplication::translate("Scalar", "Não foi possível abrir o próximo passo.");emit changed();return;}
        transitionStart_=*replay_;
        pausedMs_=0;stepClock_.restart();
    }
    const auto elapsed=pausedMs_+stepClock_.elapsed();
    if(elapsed>=stepMs){
        replay_=std::move(transitionEnd_);
        transitionStart_.reset();transitionEnd_.reset();pausedMs_=0;
        ++position_;fraction_=0;
        if(position_+1>=count())timer_.stop();
        emit changed();
    }else{
        fraction_=double(elapsed)/stepMs;
        renderTransition();
    }
}
void ConstructionRecorder::togglePlayback(){
    if(recording_||pending()||count()<2)return;
    if(playing()){
        if(transitionEnd_)pausedMs_+=stepClock_.elapsed();
        timer_.stop();
    }else{
        if(position_<0||position_>=count()-1)seek(0);
        if(!replay_||position_>=count()-1)return;
        stepClock_.restart();timer_.start();
    }
    emit changed();
}
void ConstructionRecorder::closePreview(){
    timer_.stop();position_=-1;replay_.reset();transitionStart_.reset();transitionEnd_.reset();pausedMs_=0;fraction_=0;emit changed();
}
void ConstructionRecorder::clear(){
    if(pending()||exporting()||installingEncoder())return;
    transitionStart_.reset();transitionEnd_.reset();pausedMs_=0;fraction_=0;pendingDestination_.clear();pendingFormat_.clear();
    stop();for(const auto& path:frames_){QFile::remove(path);QFile::remove(path+".json");}replay_.reset();frames_.clear();position_=-1;error_.clear();exportStatus_.clear();++generation_;emit changed();
}
void ConstructionRecorder::deleteStep(int index){
    if(recording_||pending()||exporting()||installingEncoder()||index<0||index>=count())return;
    timer_.stop();const auto path=frames_.takeAt(index);QFile::remove(path);QFile::remove(path+".json");
    exportStatus_.clear();
    if(frames_.isEmpty())closePreview();else seek(std::min(index,count()-1));
}
void ConstructionRecorder::exportAnimation(const QUrl& destination,const QString& format){
    if(recording_||pending()||exporting()||installingEncoder()||count()<2)return;
    error_.clear();exportStatus_.clear();
    if(!destination.isLocalFile()||(format!="gif"&&format!="mp4")){error_=QCoreApplication::translate("Scalar", "Escolha um arquivo GIF ou MP4 local.");emit changed();return;}
    const auto encoder=constructionEncoder();
    if(encoder.isEmpty()){
        pendingDestination_=destination;pendingFormat_=format;encoderError_.clear();emit encoderRequired();emit changed();return;
    }
    auto target=destination.toLocalFile();if(!target.endsWith("."+format,Qt::CaseInsensitive))target+="."+format;
    const auto frames=frames_;
    const auto output=directory_.filePath("export."+format);
    const auto region=region_;
    exportWorker_.setFuture(QtConcurrent::run([encoder,frames,output,target,format,region]{
        QTemporaryDir sequence;if(!sequence.isValid())return QCoreApplication::translate("Scalar", "Não foi possível preparar a exportação.");
        int frame=0;
        const auto nextPath=[&]{return sequence.filePath(QString::number(frame++)+".png");};
        auto previous=readStep(frames.first());
        if(!previous||!QFile::copy(frames.first(),nextPath()))return QCoreApplication::translate("Scalar", "Não foi possível preparar o primeiro passo.");
        for(int index=1;index<frames.size();++index){
            auto next=readStep(frames[index]);
            if(!next)return QCoreApplication::translate("Scalar", "Não foi possível preparar um passo da exportação.");
            for(int sample=1;sample<=framesPerStep;++sample){
                const double progress=double(sample*1000)/(exportFps*drawMs);
                if(progress>=1){
                    if(!QFile::copy(frames[index],nextPath()))return QCoreApplication::translate("Scalar", "Não foi possível copiar um quadro da animação.");
                }else{
                    const auto error=saveFrame(growingStep(*previous,*next,progress,frame),region,nextPath());
                    if(!error.isEmpty())return error;
                }
            }
            previous=std::move(next);
        }
        for(int sample=0;sample<framesPerStep-1;++sample)
            if(!QFile::copy(frames.last(),nextPath()))return QCoreApplication::translate("Scalar", "Não foi possível preparar o último passo.");
        const auto pattern=sequence.filePath("%d.png");
        QProcess process;QStringList args{"-y","-v","error","-framerate",QString::number(exportFps),"-start_number","0","-i",pattern};
        if(format=="mp4")args<<"-c:v"<<"libx264"<<"-pix_fmt"<<"yuv420p"<<"-r"<<"30"<<"-movflags"<<"+faststart";
        else args<<"-filter_complex"<<"[0:v]split[a][b];[a]palettegen=stats_mode=single[p];[b][p]paletteuse=new=1"<<"-loop"<<"0";
        args<<output;process.start(encoder,args);
        if(!process.waitForStarted(10000))return QCoreApplication::translate("Scalar", "Não foi possível iniciar o FFmpeg.");
        if(!process.waitForFinished(300000)){process.kill();process.waitForFinished();return QCoreApplication::translate("Scalar", "A exportação excedeu o tempo limite.");}
        if(process.exitStatus()!=QProcess::NormalExit||process.exitCode()!=0)return QCoreApplication::translate("Scalar", "Falha na exportação: ")+QString::fromUtf8(process.readAllStandardError()).left(1000);
        QFile input(output);QSaveFile result(target);
        if(!input.open(QIODevice::ReadOnly)||!result.open(QIODevice::WriteOnly))return QCoreApplication::translate("Scalar", "Não foi possível salvar a animação no local escolhido.");
        while(!input.atEnd()){const auto bytes=input.read(1024*1024);if(bytes.isEmpty()&&input.error()!=QFile::NoError)return QCoreApplication::translate("Scalar", "Falha ao ler a animação exportada.");if(result.write(bytes)!=bytes.size())return QCoreApplication::translate("Scalar", "Falha ao gravar a animação.");}
        return result.commit()?QString{}:QCoreApplication::translate("Scalar", "Não foi possível concluir o arquivo exportado.");
    }));emit changed();
}
}
