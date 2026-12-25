#pragma once
namespace ws {
inline constexpr unsigned long FILE_ATTRIBUTE_DIRECTORY = 16, FILE_ATTRIBUTE_REPARSE_POINT = 1024;
inline constexpr unsigned long FILE_ATTRIBUTE_HIDDEN = 2, FILE_ATTRIBUTE_OFFLINE = 4096, FILE_ATTRIBUTE_SYSTEM = 4;
inline constexpr unsigned long FILE_ATTRIBUTE_RECALL_ON_OPEN = 0x40000, FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS = 0x400000;
inline constexpr unsigned long INVALID_FILE_ATTRIBUTES = 0xffffffff;
}
