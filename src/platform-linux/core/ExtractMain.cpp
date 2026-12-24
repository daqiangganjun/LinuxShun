#include "Extract.h"
#include "Render.h"
#include "ArchiveList.h"
#include <cstdio>
#include <cstdlib>
#include <sys/stat.h>
#include <unistd.h>

int main(int argc, char** argv)
{
    using namespace ws;
    struct stat info {};
    if (argc != 4 || fstat(STDIN_FILENO, &info) || !S_ISREG(info.st_mode))
        return 2;
    const auto operation = std::strtoul(argv[1], nullptr, 10);
    const auto limit = std::strtoul(argv[2], nullptr, 10);
    extract::Options options {std::min(limit, 24ul << 20), unsigned(std::strtoul(argv[3], nullptr, 10))};
    extract::HandleSource source(nullptr, info.st_size);
    extractproto::ResponseHeader response;
    std::string payload;
    switch (operation) {
    case extractproto::kRequestMagic: {
        doctext::DocText text;
        response.status = extract::extract(source, options, text);
        if (response.status == extractproto::Status::Ok)
            payload = doctext::serialize(text);
        break;
    }
    case extractproto::kListMagic:
        response.status=listArchive(limit,payload);
        break;
    case extractproto::kTableMagic: {
        tableproto::Workbook workbook;
        response.status = extract::extractTable(source, options, workbook);
        if (response.status == extractproto::Status::Ok)
            payload = tableproto::serialize(workbook);
        break;
    }
    case extractproto::kRenderMagic: {
        extract::Picture image;
        response.status = extract::render(source, std::min(limit, 4096ul), image);
        if (response.status == extractproto::Status::Ok) {
            extractproto::PictureHeader header {image.width, image.height, image.fullWidth, image.fullHeight};
            payload.assign(reinterpret_cast<const char*>(&header), sizeof header);
            payload.append(image.bgra);
        }
        break;
    }
    default: return 2;
    }
    response.payloadBytes = payload.size();
    if (std::fwrite(&response, sizeof response, 1, stdout) != 1 ||
        std::fwrite(payload.data(), 1, payload.size(), stdout) != payload.size())
        return 3;
    return std::fflush(stdout) != 0;
}
