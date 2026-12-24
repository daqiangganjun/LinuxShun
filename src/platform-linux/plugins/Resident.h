#pragma once
#include <malloc.h>
#include <sys/prctl.h>
#include <csignal>
#include <QCoreApplication>
#include "Proxy.h"

namespace wsplugin {
namespace crashnote {
inline void doing(const char* name) { prctl(PR_SET_NAME,name); }
}
struct Working { ~Working(){ malloc_trim(0); } };
inline void trimWhenIdle(){ mallopt(M_TRIM_THRESHOLD,128*1024); }
}
