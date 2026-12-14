#pragma once
#include "documents/Document.h"
#include <QObject>
#include <QFutureWatcher>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QTimer>
#include <QRectF>
#include <QUrl>
#include <deque>
#include <atomic>
namespace scalar {
class ConstructionRecorder : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool recording READ recording NOTIFY changed)
    Q_PROPERTY(bool pending READ pending NOTIFY changed)
    Q_PROPERTY(bool playing READ playing NOTIFY changed)
    Q_PROPERTY(bool exporting READ exporting NOTIFY changed)
    Q_PROPERTY(int count READ count NOTIFY changed)
    Q_PROPERTY(int position READ position WRITE seek NOTIFY changed)
    Q_PROPERTY(double playhead READ playhead NOTIFY playheadChanged)
    Q_PROPERTY(QUrl frame READ frame NOTIFY changed)
    Q_PROPERTY(QString exportStatus READ exportStatus NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(bool encoderAvailable READ encoderAvailable NOTIFY changed)
    Q_PROPERTY(bool installingEncoder READ installingEncoder NOTIFY changed)
    Q_PROPERTY(int encoderProgress READ encoderProgress NOTIFY changed)
    Q_PROPERTY(QString encoderError READ encoderError NOTIFY changed)
public:
    explicit ConstructionRecorder(QObject* parent=nullptr);
    ~ConstructionRecorder() override;
    bool recording() const{return recording_;}
    bool pending() const{return captureBusy_||!queue_.empty();}
    bool playing() const{return timer_.isActive();}
    bool exporting() const{return exportWorker_.isRunning();}
    int count() const{return frames_.size();}
    int position() const{return position_;}
    double playhead() const{return position_+fraction_;}
    QUrl frame() const{return position_>=0&&position_<count()?QUrl::fromLocalFile(frames_[position_]):QUrl{};}
    QString exportStatus() const{return exportStatus_;}
    QString error() const{return error_;}
    bool encoderAvailable() const;
    bool installingEncoder() const{return encoderInstallPending_;}
    int encoderProgress() const{return encoderProgress_.load();}
    QString encoderError() const{return encoderError_;}
    Page* replayPage(){return replay_ ? &*replay_ : nullptr;}
    const Page* replayPage() const{return replay_ ? &*replay_ : nullptr;}
    void start(const Page& page,QRectF region);
    void capture(const Page& page);
    Q_INVOKABLE void stop();
    Q_INVOKABLE void seek(int position);
    Q_INVOKABLE void scrub(double value);
    Q_INVOKABLE void togglePlayback();
    Q_INVOKABLE void closePreview();
    Q_INVOKABLE void exportAnimation(const QUrl& destination,const QString& format);
    Q_INVOKABLE void installEncoder();
    Q_INVOKABLE void cancelEncoderInstall();
    Q_INVOKABLE void clear();
    Q_INVOKABLE void deleteStep(int index);
signals:
    void changed();
    void replayFrameChanged();
    void playheadChanged();
    void encoderRequired();
    void encoderInstalled();
private:
    void process();
    void advancePlayback();
    void renderTransition();
    QTemporaryDir directory_;
    std::deque<Page> queue_;
    QStringList frames_;
    QFutureWatcher<QString> worker_,exportWorker_,encoderWorker_;
    QTimer timer_,encoderProgressTimer_;
    QElapsedTimer stepClock_;
    QRectF region_;
    std::string pageId_;
    QString error_,exportStatus_;
    int position_=-1,generation_=0;
    std::optional<Page> replay_;
    std::optional<Page> transitionStart_,transitionEnd_;
    int pausedMs_=0;
    double fraction_=0;
    quint64 replayRevision_=0;
    std::atomic<int> encoderProgress_{0};
    std::atomic<bool> encoderCancelled_{false};
    QUrl pendingDestination_;
    QString pendingFormat_,encoderError_;
    bool encoderInstallPending_=false;
    bool recording_=false,captureBusy_=false;
};
}
