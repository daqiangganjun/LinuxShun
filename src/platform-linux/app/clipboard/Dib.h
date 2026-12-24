#pragma once
#include <QtTypes>
#pragma pack(push, 1)
struct BITMAPFILEHEADER { quint16 bfType; quint32 bfSize, reserved, bfOffBits; };
struct BITMAPINFOHEADER {
    quint32 biSize;
    qint32 biWidth, biHeight;
    quint16 biPlanes, biBitCount;
    quint32 biCompression, imageSize, xDensity, yDensity, biClrUsed, important;
};
#pragma pack(pop)
constexpr quint32 BI_BITFIELDS = 3;
constexpr quint32 BI_RGB = 0;
struct BITMAPV5HEADER {
    quint32 size;
    qint32 bV5Width, bV5Height;
    quint16 bV5Planes, bV5BitCount;
    quint32 bV5Compression, reserved[5], bV5RedMask, bV5GreenMask, bV5BlueMask, bV5AlphaMask, extra[17];
};
static_assert(sizeof(BITMAPV5HEADER) == 124);
