#pragma once
#include <QString>

namespace ws::credentials {
enum class Status { Ready, Missing, Unavailable, Failed };
Status status();
QString problem();
void clear();
bool available();
}
