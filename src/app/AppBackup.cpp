#include <QCoreApplication>
#include "AppController.h"
#include "AppBackup.h"
#include "persistence/PagedArchive.h"
#include <QDirIterator>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QUuid>

namespace scalar {
namespace {
QString unavailable(){return QCoreApplication::translate("Scalar", "Feche o quadro e aguarde o término das operações em andamento.");}
QString invalid(){return QCoreApplication::translate("Scalar", "O ZIP não é um backup válido do Scalar ou está incompleto.");}
constexpr qint64 blockSize = 4*1024*1024;
const QStringList managed{"projects","trash","session.board","library.sqlite","library.sqlite-wal","library.sqlite-shm"};

// Each old entry is renamed before any new entry is installed. Until the
// journal is removed, startup can always put the original library back.
bool rollBack(QDir base,const QDir& stage,const QStringList& originals){
    QDir old(stage.filePath("old")),incoming(stage.filePath("new"));
    for(const auto& name:managed){
        const bool moved=old.exists(name);
        if(!moved && originals.contains(name))continue;
        if(base.exists(name)&&!base.rename(name,incoming.filePath(name)))return false;
        if(moved&&!old.rename(name,base.filePath(name)))return false;
    }
    return true;
}

bool portablePath(const QString& path){
    if(path=="session.board")return true;
    const auto parts=path.split('/');
    if(parts.size()<2 || (parts.first()!="projects" && parts.first()!="trash"))return false;
    static const QRegularExpression unsafe(R"([\\:<>"|?*\x00-\x1f])");
    static const QRegularExpression device(R"(^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(\.|$))",QRegularExpression::CaseInsensitiveOption);
    for(const auto& part:parts)
        if(part.isEmpty()||part.endsWith('.')||part.endsWith(' ')||part.contains(unsafe)||part.contains(device))return false;
    return true;
}
QByteArray blockName(int file,qint64 block){return "data/"+QByteArray::number(file)+"/"+QByteArray::number(block);}
QString checkReferences(const QVariantMap& tables,const QSet<QString>& files){
    QSet<QString> trashed;
    for(const auto& item:tables.value("trash").toList()){
        const auto row=item.toMap();
        if(!files.contains(row.value("trashPath").toString())&&!files.contains(row.value("originalPath").toString()))return QCoreApplication::translate("Scalar", "Arquivo de quadro ausente na lixeira.");
        trashed.insert(row.value("id").toString());
    }
    for(const auto& item:tables.value("projects").toList()){
        const auto row=item.toMap();
        if(!trashed.contains(row.value("id").toString())&&!files.contains(row.value("path").toString()))return QCoreApplication::translate("Scalar", "Arquivo ausente para o quadro ")+row.value("name").toString();
    }
    return {};
}
template<typename MapPath> bool mapPaths(QVariantMap& tables,MapPath map){
    for(const auto& table:{QString("projects"),QString("trash")}){
        auto rows=tables.value(table).toList();
        if(!tables.contains(table))return false;
        for(auto& entry:rows){
            auto row=entry.toMap();
            const auto keys=table=="projects"?QStringList{"path"}:QStringList{"originalPath","trashPath"};
            for(const auto& key:keys){
                const auto result=map(row.value(key).toString());
                if(result.isEmpty())return false;
                row[key]=result;
            }
            entry=row;
        }
        tables[table]=rows;
    }
    return true;
}
}
QString recoverInterruptedBackup(const QString& directory){
    const QDir base(directory);
    for(const auto& info:base.entryInfoList({"backup-stage-*"},QDir::Dirs|QDir::NoSymLinks|QDir::NoDotAndDotDot)){
        QDir stage(info.absoluteFilePath());
        QFile marker(stage.filePath("install.json"));
        if(!marker.exists())continue;
        if(!marker.open(QIODevice::ReadOnly))return marker.errorString();
        const auto manifest=QJsonDocument::fromJson(marker.readAll());marker.close();
        if(!manifest.isArray()||!rollBack(base,stage,manifest.toVariant().toStringList())||!marker.remove())
            return QCoreApplication::translate("Scalar", "Dados preservados para recuperação em ")+stage.path();
        stage.removeRecursively();
    }
    return {};
}
QString AppController::exportBackup(const QUrl& url){
    if(active()||busy()||exporting())return unavailable();
    if(!url.isLocalFile())return QCoreApplication::translate("Scalar", "Escolha um arquivo local.");
    QString error;
    auto tables=library_->backupTables(error);
    if(!error.isEmpty())return error;
    QMap<QString,QString> files;
    QHash<QString,QString> mapped;
    const QDir base(dataDir_);
    for(const auto& folder:{"projects","trash"}){
        const QFileInfo root(base.filePath(folder));
        if(!root.exists())continue;
        if(!root.isDir()||!root.isReadable()||root.isSymLink())return QCoreApplication::translate("Scalar", "Não foi possível ler ")+root.filePath();
        QDirIterator it(root.filePath(),QDir::AllEntries|QDir::NoDotAndDotDot|QDir::Hidden|QDir::System,QDirIterator::Subdirectories);
        while(it.hasNext()){
            const auto source=it.next();
            const auto info=it.fileInfo();
            if(!info.isReadable()||info.isSymLink())return QCoreApplication::translate("Scalar", "Não foi possível incluir ")+source;
            if(info.isFile())files.insert(base.relativeFilePath(source),source);
        }
    }
    if(base.exists("session.board"))files.insert("session.board",base.filePath("session.board"));
    if(!mapPaths(tables,[&](const QString& source){
        if(source.isEmpty())return QString();
        if(mapped.contains(source))return mapped.value(source);
        auto path=base.relativeFilePath(source);
        if(!portablePath(path))path="projects/"+QUuid::createUuid().toString(QUuid::WithoutBraces)+".scalar";
        mapped.insert(source,path);
        if(QFileInfo::exists(source))files.insert(path,source);
        if(QFileInfo::exists(source+".png"))files.insert(path+".png",source+".png");
        return path;
    }))return invalid();
    const QSet<QString> names(files.keyBegin(),files.keyEnd());
    if(auto missing=checkReferences(tables,names);!missing.isEmpty())return missing;
    const QFileInfo destination(url.toLocalFile());
    if(!base.relativeFilePath(destination.absoluteFilePath()).startsWith("../") && !QDir::isAbsolutePath(base.relativeFilePath(destination.absoluteFilePath())))return QCoreApplication::translate("Scalar", "Salve o ZIP fora da pasta interna do Scalar.");
    for(const auto& source:files)if(QFileInfo(source)==destination)return QCoreApplication::translate("Scalar", "Escolha um destino diferente dos arquivos da biblioteca.");
    QSaveFile output(url.toLocalFile());
    if(!output.open(QIODevice::WriteOnly))return output.errorString();
    paged::Writer writer(output);
    QVariantList entries;
    for(auto it=files.cbegin();it!=files.cend();++it){
        if(!portablePath(it.key()))return QCoreApplication::translate("Scalar", "Nome de arquivo incompatível: ")+it.key();
        QFile input(it.value());
        if(!input.open(QIODevice::ReadOnly))return input.errorString();
        const auto length=input.size();
        const auto modified=QFileInfo(input).lastModified();
        for(qint64 offset=0;offset<length;offset+=blockSize){
            const auto count=qMin(blockSize,length-offset);
            const auto bytes=input.read(count);
            if(bytes.size()!=count||!writer.add(blockName(entries.size(),offset/blockSize),bytes))return QCoreApplication::translate("Scalar", "Falha ao copiar ")+input.fileName();
        }
        if(input.size()!=length||QFileInfo(input).lastModified()!=modified)return QCoreApplication::translate("Scalar", "O arquivo mudou durante a cópia: ")+input.fileName();
        entries.append(QVariantMap{{"path",it.key()},{"bytes",QString::number(length)}});
    }
    const QVariantMap manifest{{"format","scalar-backup-1"},{"tables",tables},{"files",entries},{"shorten",shortenGuidedStroke_},{"recovery",recovery_},{"sessionLatex",sessionLatexEnabled_},{"compassCenter",sessionCompassMarkCenter_}};
    if(!writer.add("backup.json",QJsonDocument::fromVariant(manifest).toJson(QJsonDocument::Compact))||!writer.finish()||!output.commit())return QCoreApplication::translate("Scalar", "Não foi possível concluir o ZIP.");
    return {};
}
QString AppController::importBackup(const QUrl& file){
    if(!file.isLocalFile()||file.toLocalFile().isEmpty())return invalid();
    return replaceFromBackup(file.toLocalFile());
}
QString AppController::factoryReset(){return replaceFromBackup({});}
QString AppController::replaceFromBackup(const QString& archive){
    if(active()||busy()||exporting())return unavailable();
    QDir base(dataDir_);
    QTemporaryDir stage(base.filePath("backup-stage-XXXXXX"));
    if(!stage.isValid())return stage.errorString();
    QDir incoming(stage.filePath("new")),previous(stage.filePath("old"));
    if(!incoming.mkpath("projects")||!previous.mkpath("."))return QCoreApplication::translate("Scalar", "Sem espaço para preparar a restauração.");
    bool recover=false,sessionLatex=false,compassCenter=true;
    {
        Library replacement(incoming.filePath("library.sqlite"));
        if(!replacement.error().isEmpty())return replacement.error();
        bool shorten=false;
        if(!archive.isEmpty()){
            paged::Reader reader(archive);
            if(!reader.open().isEmpty())return invalid();
            QString error;
            const auto manifest=QJsonDocument::fromJson(reader.read("backup.json",error)).toVariant().toMap();
            if(!error.isEmpty()||manifest.value("format")!="scalar-backup-1"||manifest.value("files").metaType().id()!=QMetaType::QVariantList)return invalid();
            auto tables=manifest.value("tables").toMap();
            QSet<QString> files;
            int index=0;
            for(const auto& entry:manifest.value("files").toList()){
                const auto item=entry.toMap();
                const auto path=item.value("path").toString();
                bool ok=false;const auto length=item.value("bytes").toString().toLongLong(&ok);
                if(!ok||length<0||!portablePath(path))return invalid();
                QFile file(incoming.filePath(path));
                if(!incoming.mkpath(QFileInfo(file).absolutePath())||!file.open(QIODevice::WriteOnly|QIODevice::NewOnly))return invalid();
                for(qint64 offset=0;offset<length;offset+=blockSize){
                    const auto data=reader.read(blockName(index,offset/blockSize),error);
                    if(!error.isEmpty()||data.size()!=qMin(blockSize,length-offset)||file.write(data)!=data.size())return invalid();
                }
                if(!file.flush())return file.errorString();
                files.insert(path);++index;
            }
            if(!checkReferences(tables,files).isEmpty())return invalid();
            if(!mapPaths(tables,[&](const QString& path){return portablePath(path)?base.absoluteFilePath(path):QString();}))return invalid();
            if(auto err=replacement.loadBackupTables(tables);!err.isEmpty())return err;
            shorten=manifest.value("shorten").toBool();
            sessionLatex=manifest.value("sessionLatex").toBool();
            compassCenter=manifest.value("compassCenter",true).toBool();
            recover=manifest.value("recovery").toBool()&&files.contains("session.board");
        }
        replacement.setSetting("shortenGuidedStroke",shorten);
        replacement.setSetting("cleanShutdown","false");
    }
    library_.reset();
    QStringList originals;
    for(const auto& name:managed)if(base.exists(name))originals.append(name);
    const auto journal=stage.filePath("install.json");
    QSaveFile marker(journal);
    const auto record=QJsonDocument::fromVariant(originals).toJson();
    QString failure;
    if(!marker.open(QIODevice::WriteOnly)||marker.write(record)!=record.size()||!marker.commit())failure=QCoreApplication::translate("Scalar", "Não foi possível preparar a troca dos dados.");
    if(failure.isEmpty())for(const auto& name:originals){
        if(!base.rename(name,previous.filePath(name))){failure=QCoreApplication::translate("Scalar", "Não foi possível substituir os dados atuais.");break;}
    }
    if(failure.isEmpty())for(const auto& name:managed){
        if(!incoming.exists(name))continue;
        if(!incoming.rename(name,base.filePath(name))){failure=QCoreApplication::translate("Scalar", "Falha ao instalar os dados.");break;}
    }
    if(failure.isEmpty()){
        library_=std::make_unique<Library>(base.filePath("library.sqlite"));
        failure=library_->error();
        if(failure.isEmpty()&&!QFile::remove(journal))failure=QCoreApplication::translate("Scalar", "Não foi possível concluir a restauração.");
    }
    if(!failure.isEmpty()){
        library_.reset();
        if(QFile::exists(journal)&&!rollBack(base,QDir(stage.path()),originals)){
            stage.setAutoRemove(false);failure+=QCoreApplication::translate("Scalar", " Arquivos preservados em ")+stage.path();
        }
        library_=std::make_unique<Library>(base.filePath("library.sqlite"));
    }
    commands_.load(library_.get());
    if(!failure.isEmpty())return failure;
    recovery_=recover;
    applyLanguage();
    recognitionEnabled_=library_->setting("recognitionEnabled",true).toBool();
    holdDelay_=library_->setting("holdDelay",1000).toInt();
    shortenGuidedStroke_=library_->setting("shortenGuidedStroke",false).toBool();
    setSessionLatexEnabled(sessionLatex);
    setSessionCompassMarkCenter(compassCenter);
    pendingFolderId_.clear();pendingImportFolder_.clear();newProjectDirectory_.clear();
    emit commands_.changed();emit preferencesChanged();emit recentChanged();emit changed();
    return {};
}
}
