#pragma once
#include "Download.h"
#include "LlamaServer.h"
#include <csignal>
#include <future>
#include <sys/stat.h>
#include <sys/wait.h>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QCryptographicHash>
#include "Proxy.h"
namespace lm {
std::filesystem::path runtime(const std::string& data,bool gpu=false);
bool installed(const std::string& data);
DownloadResult install(const std::string& data,const std::atomic_bool&,const DownloadProgress&,bool chinese);
int launchProcess(const Launch&,int& readEnd,std::thread& owner);
unsigned long exitCode(int pid);
std::uint64_t rss(int pid);
std::int64_t sleepOffset();
}
