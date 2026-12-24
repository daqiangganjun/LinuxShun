#include "PictureFile.h"
#include <QImageReader>
#include <QBuffer>
namespace ws {
QImage decodePictureData(const QByteArray& bytes,int largest,QSize* original,int frame,int* frames,qint64 limit)
{
    QBuffer data;
    data.setData(bytes);
    if (!data.open(QIODevice::ReadOnly)) return {};
    QImageReader reader(&data);
    reader.setAutoTransform(true);
    const auto size=reader.size();
    if (original) *original=size;
    if (!size.isValid() || (limit>0 && qint64(size.width())*size.height()>limit)) return {};
    if (frames) *frames=qMax(1,reader.imageCount());
    if (frame>0 && !reader.jumpToImage(frame)) {
        for (int i=0;i<frame;++i) if (reader.read().isNull()) return {};
    }
    if (largest>0 && std::max(size.width(),size.height())>largest)
        reader.setScaledSize((QSizeF(size)*double(largest)/std::max(size.width(),size.height())).toSize());
    return reader.read();
}
}
