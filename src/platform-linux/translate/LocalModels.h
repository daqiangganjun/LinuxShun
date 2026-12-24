#pragma once
#include "winshun.h"
#include "QtHttp.h"
#include "Http.h"
#include <algorithm>
#include <cctype>
namespace wsplugin {
#include "localTypes.inc"
inline LocalModels probeLocalModels(const std::string& endpoint = kLocalModelsEndpoint, int timeoutMs = 1500)
{
    LocalModels found;
    auto base=endpoint;
    while (!base.empty() && base.back()=='/') base.pop_back();
    if (!loopbackUrl(QUrl(QString::fromStdString(base)))) return found;
    const auto response=tr::get(base+"/models",timeoutMs,nullptr,{});
    const auto status=response.status;
    const auto& body=response.body;
#include "localParse.inc"
}
