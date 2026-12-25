#pragma once
#include "RuntimeTrust.h"
#include "platform/OcrPackage.h"
#include "platform/OcrFiles.h"
namespace ws::models {
inline constexpr qint64 compressed = 11306877;
inline ocr::Package package()
{
    return {QString(ocr::kVersion), u"LinuxShun-OCR-linux-x64.zip"_s, compressed + 1829618 + 4489813 + 7758305,
        {{QString(runtimeName), runtimeHash, runtimeSize},
         {u"ocr/PP-OCRv6_det_tiny.onnx"_s, "f42c0fbd294d95eac1a550e131b277dac97462c8025fa4b6c3cec1b7894bd3d5", 1829618},
         {u"ocr/PP-OCRv6_rec_tiny.onnx"_s, "e16e242de5937ad92609223f19bc2aff3727ee40b095f996907c24749bad251b", 4489813},
         {u"table/slanet-plus.onnx"_s, "d57a942af6a2f57d6a4a0372573c696a2379bf5857c45e2ac69993f3b334514b", 7758305}}};
}

}
