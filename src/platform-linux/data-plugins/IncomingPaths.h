#pragma once
#include "Saver.h"
#include <algorithm>
#include <QTemporaryDir>

namespace shunsync {

// 目录以原始前缀为键。每层的文件和目录共用一个名称集合。
class IncomingPaths {
    struct Folder {
        std::string path;
        std::map<std::wstring,int> names;
    };
    std::map<std::string,Folder> folders;
public:
    std::string place(const std::string& path,bool directory)
    {
        auto* parent=&folders[""];
        for (size_t start=0;;) {
            const auto slash=path.find('/',start);
            const bool folder=directory || slash!=std::string::npos;
            const auto prefix=path.substr(0,slash);
            if (folder && folders.contains(prefix)) {
                parent=&folders.at(prefix);
            } else {
                auto segment=path.substr(start,slash-start);
                // 单段的第二位冒号在嵌套路径里是普通非法字符，并非盘符。
                std::replace(segment.begin(),segment.end(),':','_');
                const auto safe=localsend::safeRelativePath(segment);
                if (!safe) return {};
                auto leaf=localsend::reserveName(*safe,folder,parent->names);
                auto allocated=parent->path+localsend::narrow(leaf);
                if (!folder) return allocated;
                parent=&folders[prefix];
                parent->path=allocated+"/";
            }
            if (slash==std::string::npos) return parent->path.substr(0,parent->path.size()-1);
            start=slash+1;
        }
    }
};
}
