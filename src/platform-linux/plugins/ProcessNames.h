#pragma once
// POSIX 同名函数的声明必须先于上游命名空间。
#include <signal.h>
#include <unistd.h>
#define kill wsKill
