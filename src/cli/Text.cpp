#include "Text.h"

#ifdef _WIN32
#include "ExplorerLanguage.h" // windowsIsChinese
#endif

#ifdef __linux__
#include "../platform-linux/brand/Brand.h"
#endif
#include <windows.h>

#include <atomic>
#ifdef __linux__
#include <map>
#include <mutex>
#endif
#include <cwctype>

namespace ws::cli {

namespace {

std::atomic<Lang> g_language {Lang::En};

bool startsWithIgnoringCase(std::wstring_view text, std::wstring_view prefix) noexcept
{
    if (text.size() < prefix.size())
        return false;
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        if (std::towlower(text[i]) != std::towlower(prefix[i]))
            return false;
    }
    return true;
}

} // namespace

void setLanguage(Lang lang) noexcept
{
    g_language.store(lang, std::memory_order_relaxed);
}

Lang language() noexcept
{
    return g_language.load(std::memory_order_relaxed);
}

Lang languageNamed(std::wstring_view name) noexcept
{
    if (startsWithIgnoringCase(name, L"zh"))
        return Lang::Zh;
    if (startsWithIgnoringCase(name, L"en"))
        return Lang::En;
#ifdef __linux__
    return QLocale::system().language() == QLocale::Chinese ? Lang::Zh : Lang::En;
#else
    // As Win顺 does (Settings::resolveLanguage): the language Windows itself
    // is shown in, not the first of the preferred languages.
    return explorerlang::windowsIsChinese() ? Lang::Zh : Lang::En;
#endif
}

std::wstring_view tr(const Text& text) noexcept
{
#ifdef __linux__
    // 返回的视图要长期有效，改写结果留在表里。
    static std::mutex lock;
    static std::map<std::wstring_view, std::wstring> rewritten;
    const bool chinese = language() == Lang::Zh;
    const std::wstring_view source = chinese ? text.zh : text.en;
    const std::scoped_lock guard(lock);
    auto found = rewritten.find(source);
    if (found == rewritten.end())
        found = rewritten.emplace(source, brand::rewrite(QString::fromStdWString(std::wstring(source)),
            QLatin1StringView(chinese ? "zh" : "en")).toStdWString()).first;
    return found->second;
#endif
    return language() == Lang::Zh ? text.zh : text.en;
}

} // namespace ws::cli
