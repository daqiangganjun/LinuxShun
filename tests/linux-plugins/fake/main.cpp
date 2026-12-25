#include "Lite.h"
#include <vector>
int wmain(int argc, wchar_t** argv);
int main(int argc, char** argv)
{
    std::vector<std::wstring> words;
    for (int i = 0; i < argc; ++i) words.push_back(ws::plugin::lite::wide(argv[i]));
    std::vector<wchar_t*> pointers;
    for (auto& word : words) pointers.push_back(word.data());
    pointers.push_back(nullptr);
    return wmain(argc, pointers.data());
}
