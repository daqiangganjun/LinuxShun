#include "platform/PaddleOcr.h"
#include "platform/OcrFiles.h"
#include "QrCode.h"
#include <QGuiApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <numeric>
#include <thread>

using namespace Qt::StringLiterals;
namespace {
int distance(QString a, QString b)
{
    QList<int> row(b.size() + 1);
    std::iota(row.begin(), row.end(), 0);
    for (int i = 0; i < a.size(); ++i) {
        int diagonal = row[0]++;
        for (int j = 0; j < b.size(); ++j) {
            const int best = std::min({1 + row[j], 1 + row[j + 1], diagonal + int(a[i] != b[j])});
            diagonal = std::exchange(row[j + 1], best);
        }
    }
    return row.last();
}

QImage draw(const QStringList& lines, int pixels)
{
    QImage image(1380, (lines.size() * 2 + 1) * pixels, QImage::Format_RGB32);
    image.fill(Qt::white);
    QPainter p(&image);
    QFont font(u"Alibaba PuHuiTi 3.0"_s);
    font.setPixelSize(pixels);
    p.setFont(font);
    for (int i = 0; i < lines.size(); ++i)
        p.drawText(24, 2 * (i + 1) * pixels, lines[i]);
    return image;
}
}

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    const QDir work(QCoreApplication::applicationDirPath());
    ws::ocr::setComponentsRoot(work.filePath(u"components"_s));
    if (ws::ocr::installedFolder().isEmpty()) {
        qInfo("Use test.sh models to install OCR test data");
        return 77;
    }
    // 固定用基础模型。只读取工具的两幅样图和已知答案，绝不读取本机历史。
    ws::ocr::setComponentsRoot(work.filePath(u"metrics-empty"_s));
    QElapsedTimer clock;
    clock.start();
    const int threads = std::clamp(int(std::thread::hardware_concurrency()) / 2, 1, 4);
    QString error;
    const auto reader = ws::PaddleOcr::load(work.path(), threads, &error);
    if (!reader) {
        qCritical() << "OCR load failed" << error;
        return 1;
    }
    QJsonObject report{{u"load_ms"_s, clock.elapsed()}, {u"threads"_s, threads}};
    QJsonArray samples;
    auto read = [&](const QString& name, const QImage& image, const QString& expected = {}) {
        if (image.isNull())
            return false;
        QStringList lines;
        clock.restart();
        if (!reader->read(image, &lines, &error))
            return false;
        const auto readMs = clock.elapsed();
        auto words = ws::capture::withQrCodes(lines.join(u'\n'), image);
        QJsonObject result{{u"name"_s, name}, {u"read_ms"_s, readMs}, {u"total_ms"_s, clock.elapsed()},
            {u"width"_s, image.width()}, {u"height"_s, image.height()}, {u"lines"_s, lines.size()}};
        if (!expected.isEmpty()) {
            result[u"chars"_s] = expected.size();
            result[u"edits"_s] = distance(expected, words.remove(u'\n').remove(u' '));
        }
        samples.append(result);
        if (!expected.isEmpty() && result.value(u"edits"_s).toInt() != 0) {
            qWarning() << "OCR character regression" << name << result;
            return false;
        }
        return true;
    };
    const QStringList zh{u"截图识别与表格测试，窗口可以移动并调整大小。"_s, u"打开文件后按快捷键复制选中的内容。"_s,
        u"请在设置中选择翻译服务，然后再试一次。"_s, u"图像保存在当前目录，原文件不会被覆盖。"_s,
        u"拖动边框可以更改选区，双击可以完成操作。"_s};
    const QStringList en{u"Screen capture and text recognition"_s, u"Choose a folder and save the picture."_s,
        u"Drag to select the words in this image."_s, u"Press Enter to finish editing."_s, u"Clipboard history and settings 2026"_s};
    for (const auto& lines : {zh, en}) {
        for (int px : {16, 22, 32}) {
            const auto key = (lines == zh ? u"zh-"_s : u"en-"_s) + QString::number(px);
            if (!read(key, draw(lines, px), lines.join(QString()).remove(u' ')))
                return 1;
        }
    }
#include "wideTable.inc"
    if (!read(u"poster"_s, QImage(QStringLiteral(POSTER))) || !read(u"wide"_s, table))
        return 1;
    report[u"samples"_s] = samples;
    const auto json = QJsonDocument(report).toJson();
    QFile out(work.filePath(u"accuracy.json"_s));
    qInfo().noquote() << json;
    return out.open(QIODevice::WriteOnly) && out.write(json) == json.size() ? 0 : 1;
}
