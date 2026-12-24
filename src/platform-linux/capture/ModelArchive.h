#include "ModelSpec.h"
#pragma once
#include "ModelDownload.h"
#include "platform/OcrPackage.h"
#include "platform/OcrFiles.h"
#include <QCryptographicHash>
#include <QProcess>
#include <QUrl>
#include <QFile>
#include <QScopeGuard>
#include <miniz.h>

namespace ws::models {
inline const QString runtime = u"https://github.com/microsoft/onnxruntime/releases/download/v1.30.0/onnxruntime-linux-x64-1.30.0.tgz"_s;
inline const QString base = u"https://www.modelscope.cn/models/RapidAI/RapidOCR/resolve/v3.10.0/onnx/PP-OCRv6/"_s;
inline const QStringList urls = {runtime, base + u"det/PP-OCRv6_det_tiny.onnx"_s, base + u"rec/PP-OCRv6_rec_tiny.onnx"_s,
    u"https://www.modelscope.cn/models/RapidAI/RapidTable/resolve/v2.0.0/slanet-plus.onnx"_s};
// 只从已校验的官方包读一个普通文件到标准输出，不向磁盘解包。
inline QByteArray library(const QByteArray& bytes)
{
    if (bytes.size() != compressed || QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()
            != "a5ed5a3cac51fbb2e90da632ae43d19212faaa20e76484e62bcb7c23ddb3b3fd")
        return {};
    QProcess tar;
    tar.setProcessEnvironment(QProcessEnvironment());
    tar.start(u"/usr/bin/tar"_s, {u"-xzOf"_s, u"-"_s, u"onnxruntime-linux-x64-1.30.0/lib/libonnxruntime.so.1.30.0"_s});
    tar.write(bytes);
    tar.closeWriteChannel();
    return tar.waitForFinished() && tar.exitCode() == 0 ? tar.readAllStandardOutput() : QByteArray();
}

// 各源合成上游安装器接受的包，离线导入、校验、发布仍用同一条路径。
inline download::Fetched bundle(const download::Fetcher& web, const download::Progress& progress, const QString& local = {})
{
    mz_zip_archive zip {};
    if (!mz_zip_writer_init_heap(&zip, 0, 0))
        return {};
    const auto close = qScopeGuard([&] { mz_zip_writer_end(&zip); });
    const auto spec = package();
    const Parts parts(ocr::componentsRoot());
    qint64 done = 0;
    for (int i = 0; i < urls.size(); ++i) {
        const auto& file = spec.files.at(i);
        const auto size = i ? file.size : compressed;
        if (!progress(done))
            return {};
        download::Fetched part;
        if (local.isEmpty())
            part.body = parts.read(file.sha256, file.size);
        if (!part.body.isEmpty()) {
            part.status = 200;
        } else if (!local.isEmpty()) {
            const QString path = i ? QFileInfo(local).dir().filePath(QUrl(urls[i]).fileName()) : local;
            QFile input(path);
            if (!input.open(QIODevice::ReadOnly) || input.size() != size)
                return {};
            part = {200, input.read(size)};
        } else {
            part = web(urls[i], size, [&](qint64 n) { return progress(done + n); });
            if (!i && part.status == 200)
                part.body = library(part.body);
        }
        if (part.status != 200)
            return {0, {}, part.error};
        if (!i && !local.isEmpty())
            part.body = library(part.body);
        if (part.body.size() != file.size || QCryptographicHash::hash(part.body, QCryptographicHash::Sha256).toHex() != file.sha256
            || !mz_zip_writer_add_mem(&zip, file.path.toUtf8().constData(), part.body.constData(), part.body.size(), 0))
            return {200, {}, 23};
        if (local.isEmpty()) parts.save(file.sha256, part.body);
        done += size;
    }
    void* memory = nullptr;
    size_t size = 0;
    if (!mz_zip_writer_finalize_heap_archive(&zip, &memory, &size))
        return {};
    QByteArray data(static_cast<char*>(memory), size);
    mz_free(memory);
    return {200, std::move(data)};
}
}
