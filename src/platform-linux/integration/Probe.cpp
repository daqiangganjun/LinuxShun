#include "Probe.h"
#include <QCoreApplication>
#include <QJsonDocument>
#include <utility>

using namespace Qt::StringLiterals;
namespace ws::integration {
Probe::Probe(QObject* parent) : QObject(parent)
{
    idle.setSingleShot(true);
    idle.setTimerType(Qt::PreciseTimer);
    timeout.setSingleShot(true);
    connect(&idle,&QTimer::timeout,this,&Probe::closeWorker);
    connect(&timeout,&QTimer::timeout,this,[this] {
        qWarning("Accessibility request timed out");
        closeWorker();
        finish({});
    });
}

Probe::~Probe()
{
    for (auto* process : findChildren<QProcess*>(Qt::FindDirectChildrenOnly)) {
        process->disconnect(this);
        if (process->state()!=QProcess::NotRunning) {
            process->kill();
            process->waitForFinished(200);
        }
    }
}

void Probe::closeWorker()
{
    if (auto* old=std::exchange(worker,nullptr)) {
        old->disconnect(this);
        if (old->state()==QProcess::NotRunning) old->deleteLater();
        else {
            connect(old,&QProcess::finished,old,&QObject::deleteLater);
            old->kill();
        }
    }
}

void Probe::cancel(bool stop)
{
    pending={};
    next={};
    current={};
    // 只读请求可在后台结束，切换前台时必须立刻中止有写入可能的请求。
    if (stop || editing) {
        busy=editing=false;
        idle.stop();
        timeout.stop();
        closeWorker();
    }
}

void Probe::request(QJsonObject args,Reply done)
{
    pending=std::move(done);
    next=std::move(args);
    if (!busy) send();
}

void Probe::send()
{
    idle.stop();
    busy=true;
    editing=next.contains(u"text"_s);
    current=std::exchange(pending,{});
    if (!worker) {
        worker=new QProcess(this);
        worker->setStandardErrorFile(QProcess::nullDevice());
        connect(worker,&QProcess::readyReadStandardOutput,this,[this] {
            if (!worker->canReadLine()) return;
            finish(QJsonDocument::fromJson(worker->readLine()).object());
        });
        auto failed=[this] {
            qWarning("Accessibility helper stopped unexpectedly");
            closeWorker();
            finish({});
        };
        connect(worker,&QProcess::finished,this,failed);
        connect(worker,&QProcess::errorOccurred,this,[failed](QProcess::ProcessError error) {
            if (error==QProcess::FailedToStart) failed();
        });
        worker->start(QCoreApplication::applicationDirPath()+u"/../lib/linuxshun/access-worker"_s);
    }
    timeout.start(2000);
    worker->write(QJsonDocument(next).toJson(QJsonDocument::Compact)+'\n');
    next={};
}

void Probe::finish(QJsonObject result)
{
    timeout.stop();
    busy=editing=false;
    auto done=std::exchange(current,{});
    if (pending) send();
    else if (worker) idle.start(60000);
    if (done) done(std::move(result));
}
}
