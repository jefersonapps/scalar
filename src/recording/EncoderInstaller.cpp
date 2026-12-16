#include <QCoreApplication>
#include "EncoderInstaller.h"
#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>

namespace scalar {
namespace {
#ifdef Q_OS_WIN
const QString program="ffmpeg.exe";
#else
const QString program="ffmpeg";
#endif

QString encoderPath(){
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation))
        .filePath("tools/ffmpeg/"+program);
}
QString archiveName(){
#if defined(Q_OS_WIN) && defined(Q_PROCESSOR_X86_64)
    return "ffmpeg-n8.1-latest-win64-gpl-8.1.zip";
#elif defined(Q_OS_WIN) && defined(Q_PROCESSOR_ARM_64)
    return "ffmpeg-n8.1-latest-winarm64-gpl-8.1.zip";
#elif defined(Q_OS_LINUX) && defined(Q_PROCESSOR_X86_64)
    return "ffmpeg-n8.1-latest-linux64-gpl-8.1.tar.xz";
#elif defined(Q_OS_LINUX) && defined(Q_PROCESSOR_ARM_64)
    return "ffmpeg-n8.1-latest-linuxarm64-gpl-8.1.tar.xz";
#else
    return {};
#endif
}

bool download(QNetworkAccessManager& network,const QString& asset,QIODevice& output,qint64 limit,const std::atomic<bool>& cancelled,
              std::atomic<int>* progress=nullptr){
    QNetworkRequest request(QUrl("https://github.com/FFmpeg-Builds/FFmpeg-Builds/releases/download/latest/"+asset));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(30000);
    auto* reply=network.get(request);
    QEventLoop loop;
    QTimer deadline;
    deadline.setSingleShot(true);
    QObject::connect(&deadline,&QTimer::timeout,reply,&QNetworkReply::abort);
    QObject::connect(reply,&QNetworkReply::finished,&loop,&QEventLoop::quit);
    QTimer cancelCheck;
    QObject::connect(&cancelCheck,&QTimer::timeout,reply,[reply,&cancelled]{if(cancelled)reply->abort();});
    cancelCheck.start(100);
    bool written=true;
    qint64 received=0;
    const auto consume=[&]{
        const auto bytes=reply->readAll();
        received+=bytes.size();
        if(received>limit||output.write(bytes)!=bytes.size()){
            written=false;
            reply->abort();
        }
    };
    QObject::connect(reply,&QIODevice::readyRead,&loop,consume);
    if(progress)QObject::connect(reply,&QNetworkReply::downloadProgress,&loop,[progress](qint64 n,qint64 total){
        if(total>0)*progress=int(qBound(qint64(0),90*n/total,qint64(90)));
    });
    deadline.start(600000);
    if(!reply->isFinished())loop.exec();
    if(reply->bytesAvailable())consume();
    const bool ok=written&&received>0&&reply->error()==QNetworkReply::NoError&&reply->url().scheme()=="https";
    delete reply;
    return ok;
}

bool run(QProcess& process,const QString& executable,const QStringList& arguments,int timeout){
    process.start(executable,arguments);
    if(!process.waitForStarted(10000))return false;
    if(!process.waitForFinished(timeout)){process.kill();process.waitForFinished();return false;}
    return process.exitStatus()==QProcess::NormalExit&&process.exitCode()==0;
}
}

QString constructionEncoder(){
    const QFileInfo installed(encoderPath());
    return installed.isFile()&&installed.isExecutable()?installed.absoluteFilePath():QStandardPaths::findExecutable(program);
}

QString installConstructionEncoder(std::atomic<int>& progress,const std::atomic<bool>& cancelled){
    const auto asset=archiveName();
    if(asset.isEmpty())return QCoreApplication::translate("Scalar", "A instalação automática exige Windows ou Linux x64 ou ARM64.");
    const auto tar=QStandardPaths::findExecutable("tar");
    if(tar.isEmpty())return QCoreApplication::translate("Scalar", "O utilitário tar é necessário para extrair o FFmpeg.");
    const auto destination=encoderPath();
    const auto parent=QFileInfo(destination).absolutePath();
    if(!QDir().mkpath(parent))return QCoreApplication::translate("Scalar", "Não foi possível preparar a pasta do FFmpeg.");
    QTemporaryDir staging(parent+"/download-XXXXXX");
    if(!staging.isValid())return QCoreApplication::translate("Scalar", "Não foi possível preparar o download do FFmpeg.");
    const auto archive=staging.filePath("package");
    const auto stagedProgram=staging.filePath(program);
    QNetworkAccessManager network;
    QByteArray manifest;
    QBuffer checksums(&manifest);
    checksums.open(QIODevice::WriteOnly);
    if(!download(network,"checksums.sha256",checksums,128*1024,cancelled))return QCoreApplication::translate("Scalar", "Não foi possível baixar a verificação do FFmpeg. Verifique a conexão.");
    const QRegularExpression entry("(?m)^([0-9a-fA-F]{64})[ \\t]+\\*?"+QRegularExpression::escape(asset)+"\\s*$");
    const auto match=entry.match(QString::fromUtf8(manifest));
    if(!match.hasMatch())return QCoreApplication::translate("Scalar", "Não foi possível verificar a versão do FFmpeg disponível.");
    QFile package(archive);
    if(!package.open(QIODevice::WriteOnly)||!download(network,asset,package,512*1024*1024,cancelled,&progress)||!package.flush())
        return QCoreApplication::translate("Scalar", "Não foi possível concluir o download do FFmpeg. Verifique a conexão e o espaço disponível.");
    package.close();
    progress=91;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if(!package.open(QIODevice::ReadOnly)||!hash.addData(&package)||hash.result().toHex()!=match.captured(1).toLatin1().toLower())
        return QCoreApplication::translate("Scalar", "O download do FFmpeg não passou na verificação. Tente novamente.");
    package.close();
    QProcess list;
    if(!run(list,tar,{"-tf",archive},60000))return QCoreApplication::translate("Scalar", "Não foi possível ler o pacote do FFmpeg.");
    const QRegularExpression bin("^(?:\\./)?[A-Za-z0-9_-][A-Za-z0-9_.-]*/bin/"+QRegularExpression::escape(program)+"$");
    QString member;
    for(const auto& line:QString::fromUtf8(list.readAllStandardOutput()).split('\n')){
        const auto path=line.trimmed();
        if(bin.match(path).hasMatch()){member=path;break;}
    }
    if(member.isEmpty())return QCoreApplication::translate("Scalar", "O executável do FFmpeg não foi encontrado no pacote.");
    progress=95;
    QProcess extract;
    extract.setStandardOutputFile(stagedProgram);
    if(!run(extract,tar,{"-xOf",archive,member},120000)||!QFileInfo(stagedProgram).size())
        return QCoreApplication::translate("Scalar", "Não foi possível extrair o FFmpeg.");
    const auto executablePermissions=QFile::ReadOwner|QFile::WriteOwner|QFile::ExeOwner;
    if(!QFile::setPermissions(stagedProgram,executablePermissions))return QCoreApplication::translate("Scalar", "Não foi possível tornar o FFmpeg executável.");
    QProcess verify;
    if(!run(verify,stagedProgram,{"-version"},10000))return QCoreApplication::translate("Scalar", "Esta versão do FFmpeg não pôde ser executada neste computador.");
    progress=98;
    QFile binary(stagedProgram);
    QSaveFile installed(destination);
    if(!binary.open(QIODevice::ReadOnly)||!installed.open(QIODevice::WriteOnly)||!installed.setPermissions(executablePermissions))
        return QCoreApplication::translate("Scalar", "Não foi possível instalar o FFmpeg.");
    while(!binary.atEnd()){
        const auto bytes=binary.read(1024*1024);
        if(bytes.isEmpty()||installed.write(bytes)!=bytes.size())return QCoreApplication::translate("Scalar", "Não foi possível concluir a instalação do FFmpeg.");
    }
    if(cancelled)return {};
    if(!installed.commit())return QCoreApplication::translate("Scalar", "Não foi possível concluir a instalação do FFmpeg.");
    progress=100;
    return {};
}
}
