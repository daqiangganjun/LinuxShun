#pragma once
#include "Recording.h"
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
};
}
