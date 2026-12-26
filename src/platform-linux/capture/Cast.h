#pragma once
#include "Recording.h"
#include <QRectF>
namespace ws::capture::recording {
class Cast {
    struct Impl;
    std::unique_ptr<Impl> d;
public:
    Cast();
    ~Cast();
    bool open(const Options&, Control&, QString& error);
    bool interrupted() const;
    quint32 node() const;
    int remote() const; // PipeWire 描述符，-1 用默认连接
    QRectF crop() const; // 流画面中要保留的部分（0 到 1），空为整幅
};
}
