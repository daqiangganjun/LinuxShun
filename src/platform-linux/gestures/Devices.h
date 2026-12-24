#pragma once
#include <string>
#include <vector>
namespace mouse {
struct Choice { std::string id,name,node,seat; unsigned long number; };
std::vector<Choice> enumerate();
int virtualEvent(const char* name,const std::string& seat);
}
