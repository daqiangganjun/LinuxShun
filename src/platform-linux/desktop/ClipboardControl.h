#pragma once
#include "Backend.h"

#include <QByteArray>
#include <QList>
#include <QMap>

namespace ws::desktop {

// 不需要焦点的剪贴板读写。
struct ClipboardControl : Backend {
    Q_OBJECT
public:
    using Backend::Backend;
    static constexpr const char* kId = "clipboard";
    static std::vector<Candidate<ClipboardControl>> candidates();
    static std::unique_ptr<ClipboardControl> none(Support why);
    enum Feature { Primary = 1 }; // 划选缓冲区
    using Formats = QMap<QByteArray, QByteArray>;
    virtual QList<QByteArray> types(bool primary = false) const = 0;
    virtual void receive(const QByteArray& type, int fd, bool primary = false) = 0; // 写入端交给对方
    virtual void publish(const Formats& data) = 0;
    virtual void clear() = 0;
signals:
    void selectionChanged(bool primary);
};

}
