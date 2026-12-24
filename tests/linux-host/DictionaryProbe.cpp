#include "Dictionary.h"
#include <QCoreApplication>
#include <iostream>

int main(int argc,char** argv)
{
    QCoreApplication app(argc,argv);
    if (argc!=6) return 2;
    using namespace wsplugin::dict;
    auto book=bookFromId(argv[1]);
    std::atomic_bool stop=false;
    std::string error;
    std::filesystem::path file(argv[2]);
    if (book!=Book::English) {
        auto extracted=file.parent_path()/(std::string(bookId(book))+".source");
        if (!extractFile(file,book==Book::Japanese?".json":".u8",extracted,stop,error)) {
            std::cerr<<error<<'\n';
            return 3;
        }
        file=extracted;
    }
    if (!importFile(book,file,argv[3],stop,error) || !ready(argv[3],book)) {
        std::cerr<<error<<'\n';
        return 4;
    }
    winshun::Query query;
    query.text=argv[4];
    const auto rows=lookup(query,argv[3],false);
    for (const auto& row : rows) {
        if (row.title.find(argv[5])!=std::string::npos || row.subtitle.find(argv[5])!=std::string::npos) {
            std::cout<<"Offline lookup OK: "<<bookId(book)<<" ("<<rows.size()<<" rows)\n";
            return 0;
        }
    }
    std::cerr<<"No matching dictionary entry\n";
    return 5;
}
