#pragma once
#include "SearchEngine.h"

namespace ws {
class SearchSource {
public:
    virtual ~SearchSource() = default;
    virtual SearchResults find(const SearchEngine::Request&) = 0;
};
}
