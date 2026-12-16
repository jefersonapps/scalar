#include <QCoreApplication>
#pragma once
// Scalar's indexed ZIP64 profile. Entries are stored, independently checked,
// and addressed through the central directory; opening never scans page data.
#include <QFile>
#include <QSaveFile>
#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QFileInfo>
#include <QDateTime>
#include <array>
#include <limits>
namespace scalar::paged {
inline quint32 crc(const QByteArray& data){
    static const auto table=[]{std::array<quint32,256> t{};for(quint32 i=0;i<256;++i){auto v=i;for(int j=0;j<8;++j)v=(v>>1)^((v&1)?0xedb88320:0);t[i]=v;}return t;}();
    quint32 sum=0xffffffff;for(unsigned char value:data)sum=(sum>>8)^table[(sum^value)&255];return sum^0xffffffff;
}
inline void put(QByteArray& b,quint64 value,int count){for(int i=0;i<count;++i)b.append(char((value>>(8*i))&255));}
inline quint64 get(const QByteArray& b,qsizetype at,int count){
    if(at<0||at>b.size()||count>b.size()-at)return 0;quint64 v=0;for(int i=0;i<count;++i)v|=quint64(uchar(b[at+i]))<<(8*i);return v;
}
struct Entry {QByteArray name;quint64 offset=0,size=0;quint32 checksum=0;};
class Writer {
    QIODevice& file_;QList<Entry> entries_;
    bool write(const QByteArray& data){return file_.write(data)==data.size();}
public:
    explicit Writer(QIODevice& file):file_(file){}
    bool add(const QByteArray& name,const QByteArray& data){
        Entry e{name,quint64(file_.pos()),quint64(data.size()),crc(data)};QByteArray h;
        put(h,0x04034b50,4);put(h,45,2);put(h,0,2);put(h,0,2);put(h,0,2);put(h,33,2);put(h,e.checksum,4);
        put(h,0xffffffff,4);put(h,0xffffffff,4);put(h,name.size(),2);put(h,20,2);h+=name;
        put(h,1,2);put(h,16,2);put(h,e.size,8);put(h,e.size,8);
        if(!write(h)||!write(data))return false;entries_.append(e);return true;
    }
    bool finish(){
        const auto directory=quint64(file_.pos());
        for(const auto& e:entries_){QByteArray h;
            put(h,0x02014b50,4);put(h,45,2);put(h,45,2);put(h,0,2);put(h,0,2);put(h,0,2);put(h,33,2);put(h,e.checksum,4);
            put(h,0xffffffff,4);put(h,0xffffffff,4);put(h,e.name.size(),2);put(h,28,2);put(h,0,2);put(h,0,2);put(h,0,2);put(h,0,4);put(h,0xffffffff,4);h+=e.name;
            put(h,1,2);put(h,24,2);put(h,e.size,8);put(h,e.size,8);put(h,e.offset,8);if(!write(h))return false;
        }
        const auto end=quint64(file_.pos()),directorySize=end-directory;QByteArray h;
        put(h,0x06064b50,4);put(h,44,8);put(h,45,2);put(h,45,2);put(h,0,4);put(h,0,4);put(h,entries_.size(),8);put(h,entries_.size(),8);put(h,directorySize,8);put(h,directory,8);
        put(h,0x07064b50,4);put(h,0,4);put(h,end,8);put(h,1,4);
        put(h,0x06054b50,4);put(h,0,2);put(h,0,2);put(h,0xffff,2);put(h,0xffff,2);put(h,0xffffffff,4);put(h,0xffffffff,4);put(h,0,2);return write(h);
    }
};
class Reader {
    QFile file_;QMutex mutex_;QHash<QByteArray,Entry> entries_;quint64 directory_=0;
    qint64 sourceSize_=0;QDateTime sourceModified_;
    struct CloseFile {QFile& file;~CloseFile(){file.close();}};
public:
    explicit Reader(const QString& path):file_(path){}
    QString open(){
        if(!file_.open(QIODevice::ReadOnly))return file_.errorString();
        CloseFile close{file_};sourceSize_=file_.size();sourceModified_=QFileInfo(file_).lastModified();
        const auto fail=QCoreApplication::translate("Scalar", "Índice do quadro inválido ou corrompido.");
        if(file_.size()<98||!file_.seek(file_.size()-98))return fail;const auto tail=file_.read(98);
        if(tail.size()!=98||get(tail,0,4)!=0x06064b50||get(tail,4,8)!=44||get(tail,16,4)||get(tail,20,4)||get(tail,24,8)!=get(tail,32,8)
           ||get(tail,56,4)!=0x07064b50||get(tail,60,4)||get(tail,64,8)!=quint64(file_.size()-98)||get(tail,72,4)!=1
           ||get(tail,76,4)!=0x06054b50||get(tail,80,2)||get(tail,82,2)||get(tail,84,2)!=0xffff||get(tail,86,2)!=0xffff||get(tail,88,4)!=0xffffffff||get(tail,92,4)!=0xffffffff||get(tail,96,2))return fail;
        const auto count=get(tail,32,8),size=get(tail,40,8);directory_=get(tail,48,8);
        if(directory_>quint64(file_.size()-98)||size!=quint64(file_.size()-98)-directory_||count>size/74||!file_.seek(qint64(directory_)))return fail;
        quint64 previousEnd=0;
        for(quint64 i=0;i<count;++i){const auto h=file_.read(46);if(h.size()!=46||get(h,0,4)!=0x02014b50||get(h,8,2)||get(h,10,2)||get(h,20,4)!=0xffffffff||get(h,24,4)!=0xffffffff||get(h,30,2)!=28||get(h,32,2)||get(h,34,2)||get(h,42,4)!=0xffffffff)return fail;
            const auto name=file_.read(qint64(get(h,28,2))),extra=file_.read(28);if(name.isEmpty()||name.size()!=get(h,28,2)||extra.size()!=28||get(extra,0,2)!=1||get(extra,2,2)!=24||get(extra,4,8)!=get(extra,12,8)||entries_.contains(name))return fail;
            Entry e{name,get(extra,20,8),get(extra,4,8),quint32(get(h,16,4))};const quint64 overhead=50+quint64(name.size());
            if(e.offset!=previousEnd||e.offset>directory_||overhead>directory_-e.offset||e.size>directory_-e.offset-overhead)return fail;
            previousEnd=e.offset+overhead+e.size;entries_.insert(name,e);
        }
        if(quint64(file_.pos())!=directory_+size||previousEnd!=directory_)return fail;return {};
    }
    QByteArray read(const QByteArray& name,QString& error){
        QMutexLocker lock(&mutex_);const auto fail=[&]{error=QCoreApplication::translate("Scalar", "Conteúdo do quadro inválido ou corrompido: ")+QString::fromUtf8(name);return QByteArray{};};
        // Never hold a Windows file lock between page reads. Saving resolves
        // every remaining page before atomically replacing the source. An
        // external replacement must instead be reported, never mixed in.
        if(!file_.open(QIODevice::ReadOnly)){error=file_.errorString();return {};}
        CloseFile close{file_};
        if(file_.size()!=sourceSize_||QFileInfo(file_).lastModified()!=sourceModified_){error=QCoreApplication::translate("Scalar", "O arquivo do quadro foi alterado. Abra-o novamente para carregar esta página.");return {};}
        if(!entries_.contains(name))return fail();const auto e=entries_.value(name);
        if(e.size>quint64(std::numeric_limits<qsizetype>::max())||!file_.seek(qint64(e.offset)))return fail();const auto h=file_.read(30);
        if(h.size()!=30||get(h,0,4)!=0x04034b50||get(h,6,2)||get(h,8,2)||get(h,14,4)!=e.checksum||get(h,18,4)!=0xffffffff||get(h,22,4)!=0xffffffff||get(h,26,2)!=name.size()||get(h,28,2)!=20||file_.read(name.size())!=name)return fail();
        const auto extra=file_.read(20);if(extra.size()!=20||get(extra,0,2)!=1||get(extra,2,2)!=16||get(extra,4,8)!=e.size||get(extra,12,8)!=e.size)return fail();
        auto data=file_.read(qint64(e.size));if(quint64(data.size())!=e.size||crc(data)!=e.checksum)return fail();return data;
    }
};
}
