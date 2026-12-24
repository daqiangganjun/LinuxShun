#pragma once
#include "WorkerPool.h"
#include "History.h"
#include "IndexService.h"
#include "Launcher.h"
#include "../core/SearchSource.h"
#include "SystemCatalog.h"

class PreviewSearch final : public ws::SearchEngine, public ws::SearchSource {
    struct Data {
        ws::IndexService service {{}, {.initialIndex = std::make_shared<ws::FileIndex>(0)}};
        ws::AppCatalog apps;
        ws::SystemCatalog places;
        ws::History history;
        ws::WorkerPool workers {2};
        Data();
    };
    explicit PreviewSearch(std::unique_ptr<Data> data);
    std::unique_ptr<Data> m_data;
    ws::SearchResults find(const Request& request) override;

public:
    PreviewSearch();
    bool verify(bool testActions = false);
    ws::Launcher launcher;
};
