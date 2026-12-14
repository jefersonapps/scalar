#pragma once
#include "documents/Document.h"
#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QHash>
#include <QImage>
#include <functional>
#include <mutex>
namespace scalar {
struct PreparedImage {
    QImage bitmap;
    std::shared_ptr<const std::vector<std::uint8_t>> source,mask;
    std::vector<Point> maskInImage;
    bool matches(const ImageObject& image) const;
};
struct LoadResult { Project project; QString error; QHash<QString,QImage> images{}; bool compacted=false; bool legacyStorage=false; QHash<QString,PreparedImage> preparedImages; explicit operator bool() const { return error.isEmpty(); } };
enum class ImageLoading { AllPages, FirstPage };
struct PageImages { QHash<QString,QImage> images; QString error; QHash<QString,PreparedImage> preparedImages; };
struct DeferredPage {
    std::mutex mutex;
    std::function<LoadResult()> read;
    std::optional<LoadResult> cached;
};
class ProjectStore {
public:
    static QString discardErasureHistory(Project& project);
    static QByteArray serialize(const Project& project);
    static LoadResult deserialize(const QByteArray& json);
    static QString save(const QString& path,const Project& project);
    static QString saveCopies(const QStringList& paths,const Project& project);
    static LoadResult load(const QString& path,ImageLoading images=ImageLoading::AllPages);
    static PageImages decodePageImages(const Page& page);
    static LoadResult resolvePage(const Page& page,bool decodeImages=false);
    static LoadResult materialize(const Project& project);
    static QByteArray archive(const QByteArray& json);
    static QByteArray unpack(const QByteArray& zip,QString& error);
};
}
