#pragma once
#include "Rules.h"
#include <QSettings>
namespace tabs {
class DolphinTabs {
public:
    explicit DolphinTabs(const QString& dir);
    ~DolphinTabs();
    QString problem;
    bool paused() const;
    bool pause(bool);
    void apply(Settings,bool reopen,bool restore,bool startup,bool zh);
    bool canRestore() const;
    bool restore();
private:
    QSettings journal;
    bool merge=true, remember=false, chinese=true;
    bool change(const QString&,const QString&);
    void release(const QString&);
    bool configure();
};
}
