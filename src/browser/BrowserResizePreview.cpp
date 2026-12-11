#include "SystemBrowser.h"
#include <QBuffer>
#include <QFutureWatcher>
#include <QImageWriter>
#include <QGuiApplication>
#include <QQuickWindow>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>

namespace scalar {
namespace {
QImage blurPass(const QImage& source,bool horizontal){
    QImage result(source.size(),source.format());
    constexpr int radius=3,count=radius*2+1;
    const int lines=horizontal?source.height():source.width(),length=horizontal?source.width():source.height();
    for(int line=0;line<lines;++line){
        const auto pixel=[&](int position){return horizontal?source.pixel(std::clamp(position,0,length-1),line):source.pixel(line,std::clamp(position,0,length-1));};
        int red=0,green=0,blue=0;
        for(int i=-radius;i<=radius;++i){const auto c=pixel(i);red+=qRed(c);green+=qGreen(c);blue+=qBlue(c);}
        for(int i=0;i<length;++i){
            const auto color=qRgb(red/count,green/count,blue/count);
            result.setPixel(horizontal?i:line,horizontal?line:i,color);
            const auto before=pixel(i-radius),after=pixel(i+radius+1);
            red+=qRed(after)-qRed(before);green+=qGreen(after)-qGreen(before);blue+=qBlue(after)-qBlue(before);
        }
    }
    return result;
}
QUrl encodePreview(const QImage& image){
    QByteArray bytes;QBuffer buffer(&bytes);buffer.open(QIODevice::WriteOnly);
    QImageWriter writer(&buffer,"PNG");writer.setCompression(1);
    if(!writer.write(image))return {};
    return QUrl(QStringLiteral("data:image/png;base64,")+QString::fromLatin1(bytes.toBase64()));
}
using Preview=std::pair<QUrl,QUrl>;
Preview blurredPreview(QImage image){
    if(image.isNull())return {};
    image=image.scaled(SystemBrowser::ResizePreviewExtent,SystemBrowser::ResizePreviewExtent,Qt::KeepAspectRatio,Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
    const auto original=encodePreview(image);
    // A tiny, preblurred texture is stretched during the gesture. No blur
    // shader, image encoding or further captures run on resize frames.
    for(int pass=0;pass<2;++pass)image=blurPass(blurPass(image,true),false);
    return {original,encodePreview(image)};
}
}
void SystemBrowser::setResizing(bool value){
    if(resizing_==value)return;
    resizing_=value;const auto generation=++previewGeneration_;
    disconnect(previewFrameConnection_);previewFrameConnection_={};previewFramesLeft_=0;
    if(previewPresented_){previewPresented_=false;emit resizePreviewPresentedChanged();}
    if(!resizePreview_.isEmpty()||!resizeSource_.isEmpty()){resizePreview_={};resizeSource_={};emit resizePreviewChanged();}
    if(value&&window()){
        const auto platform=QGuiApplication::platformName();
        if(platform=="windows"||platform=="xcb")previewMouseGrabbed_=window()->setMouseGrabEnabled(true);
    }else if(previewMouseGrabbed_){if(window())window()->setMouseGrabEnabled(false);previewMouseGrabbed_=false;}
    if(value){
        // Capture the native pixels before hiding the web view. The platform
        // capture is already small; blur and PNG encoding run off the UI thread.
        auto image=captureResizeImage();
        if(!image.isNull()){
            auto* watcher=new QFutureWatcher<Preview>(this);
            connect(watcher,&QFutureWatcher<Preview>::finished,this,[this,watcher,generation]{
                const auto preview=watcher->result();watcher->deleteLater();
                if(!resizing_||previewGeneration_!=generation)return;
                if(preview.first.isEmpty()||preview.second.isEmpty()){
                    previewPresented_=true;syncGeometry();emit resizePreviewPresentedChanged();return;
                }
                resizeSource_=preview.first;resizePreview_=preview.second;emit resizePreviewChanged();
            });
            watcher->setFuture(QtConcurrent::run([image=std::move(image)]()mutable{return blurredPreview(std::move(image));}));
        }else{previewPresented_=true;emit resizePreviewPresentedChanged();}
    }
    syncGeometry();emit resizingChanged();
}
void SystemBrowser::presentResizePreview(){
    if(!resizing_||resizePreview_.isEmpty()||resizeSource_.isEmpty()||previewPresented_||previewFramesLeft_)return;
    if(!window()){previewPresented_=true;syncGeometry();emit resizePreviewPresentedChanged();return;}
    const auto generation=previewGeneration_;
    // The first swap can belong to a frame already in flight. Waiting for a
    // second swap ensures the snapshot is underneath the native view before
    // hiding it, so there is never an empty frame during the handoff.
    previewFramesLeft_=2;
    previewFrameConnection_=connect(window(),&QQuickWindow::frameSwapped,this,[this,generation]{
        if(!resizing_||previewGeneration_!=generation)return;
        if(--previewFramesLeft_>0){if(window())window()->update();return;}
        disconnect(previewFrameConnection_);previewFrameConnection_={};
        previewPresented_=true;syncGeometry();emit resizePreviewPresentedChanged();
    },Qt::QueuedConnection);
    window()->update();
}
}
