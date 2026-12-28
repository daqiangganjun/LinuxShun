#pragma once
#include "Catalog.h"
#include "Gallery.h"

namespace ws::plugin::bundled {
inline gallery::Index galleryIndex(const Catalog& catalog)
{
    gallery::Index index;
    for (const auto& e : catalog.entries()) {
        if (!e.manifest || e.source!=plugin::Entry::Source::Bundled) continue;
        gallery::Item item;
        item.id=e.id;
        item.name=e.manifest->name;
        item.description=e.manifest->description;
        item.version=e.manifest->version;
        item.author=e.manifest->author;
        item.bundled=true;
        item.fit=e.manifest->fit;
        item.review=gallery::Review::Official;
        item.permissions=e.manifest->permissions.names();
        for (const auto& cmd : e.manifest->commands)
            item.keywords.append(catalog.keywordsOf(e.id,cmd.id));
        index.items.push_back(std::move(item));
    }
    return index;
}
}
