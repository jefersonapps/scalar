#include "PdfRenderCache.h"
#include <QtConcurrent>
namespace scalar {
PdfRenderCache::PdfRenderCache(QObject* parent):QObject(parent){
    renderPool_.setMaxThreadCount(1);
    renderPool_.setExpiryTimeout(10000);
    connect(&watcher_,&QFutureWatcher<Result>::finished,this,[this]{
        running_=false;
        const auto result=watcher_.result();
        if(!result.image.isNull())cache_.insert(result.key,new QImage(result.image),int(result.image.sizeInBytes()/1024)+1);
        if(result.key==desired_){
            if(result.error.isEmpty()){image_=result.image;++revision_;emit imageChanged();}
            else {desired_.clear();emit failed(result.error);}
        }
        start();
    });
}
PdfRenderCache::~PdfRenderCache(){watcher_.waitForFinished();}
void PdfRenderCache::clear(){pending_.reset();desired_.clear();pageKey_.clear();cache_.clear();image_={};++revision_;emit imageChanged();}
void PdfRenderCache::request(const std::optional<PdfPageObject>& pdf,PageSize physical,double scale,const QImage& preview){
    if(!pdf){if(!desired_.isEmpty())clear();return;}
    const auto pageKey=QString::fromStdString(pdf->assetId)+":"+QString::number(pdf->pageIndex);
    const auto size=pdfRenderSize(pdf->size.valid()?pdf->size:physical,scale);const auto key=pageKey+":"+QString::number(size.width())+"x"+QString::number(size.height());
    if(key==desired_)return;
    const bool switched=pageKey!=pageKey_;
    pageKey_=pageKey;desired_=key;pending_.reset();
    if(const auto* cached=cache_.object(key)){image_=*cached;++revision_;emit imageChanged();return;}
    if(switched)image_=preview;
    pending_=Request{*pdf,size,key};
    if(switched){++revision_;emit imageChanged();}
    start();
}
void PdfRenderCache::start(){
    if(running_||!pending_)return;
    const auto request=*pending_;pending_.reset();
    running_=true;
    watcher_.setFuture(QtConcurrent::run(&renderPool_,[request]{Result r;r.key=request.key;r.image=renderPdf(request.page,request.size,&r.error,true);return r;}));
}
}
