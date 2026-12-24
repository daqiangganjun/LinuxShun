// A stand-in for ws.exe (tst_commandline): only what the settings page asks of
// it, `ws skill --install claude --encoding utf8`. It writes a SKILL.md into
// %CLAUDE_CONFIG_DIR%\skills\winshun (else the user's .claude), prints the
// path as UTF-8 and exits 0, as the real one does. FAKE_WS_FAIL=<text> makes
// it fail with that text on standard error and exit code 7; FAKE_WS_BOTH=1
// has it write to both streams first.
#ifdef __linux__
#include <QString>
#include <vector>
using HANDLE = FILE*;
#else
#include <windows.h>
#endif

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

std::wstring variable(const wchar_t* name)
{
#ifdef __linux__
    return QString::fromUtf8(qgetenv(QString::fromWCharArray(name).toUtf8().constData())).toStdWString();
#else
    wchar_t buffer[32768];
    const DWORD n = ::GetEnvironmentVariableW(name, buffer, static_cast<DWORD>(std::size(buffer)));
    return n > 0 && n < std::size(buffer) ? std::wstring(buffer, n) : std::wstring();
#endif
}

void write(HANDLE handle, const std::wstring& text)
{
#ifdef __linux__
    auto bytes=QString::fromStdWString(text).toUtf8();
    fwrite(bytes.data(),1,bytes.size(),handle);
#else
    const int size = ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string utf8(static_cast<std::size_t>(size), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), utf8.data(), size, nullptr, nullptr);
    DWORD written = 0;
    ::WriteFile(handle, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
#endif
}

} // namespace

#ifdef __linux__
int main(int argc,char** args)
{
    std::vector<std::wstring> argv;
    for (int i=0;i<argc;++i) argv.push_back(QString::fromUtf8(args[i]).toStdWString());
    auto* out=stdout;
    auto* err=stderr;
#else
int wmain(int argc, wchar_t** argv)
{
    const HANDLE out = ::GetStdHandle(STD_OUTPUT_HANDLE);
    const HANDLE err = ::GetStdHandle(STD_ERROR_HANDLE);
#endif
    // The settings page also says --encoding utf8, whatever WS_ENCODING holds in its environment.
    if (argc != 6 || std::wstring(argv[1]) != L"skill" || std::wstring(argv[2]) != L"--install" || std::wstring(argv[3]) != L"claude"
        || std::wstring(argv[4]) != L"--encoding" || std::wstring(argv[5]) != L"utf8") {
        write(err, L"usage: ws skill --install claude --encoding utf8\n");
        return 2;
    }
    if (!variable(L"FAKE_WS_BOTH").empty())
        write(out, L"to standard output first\n");
    if (const std::wstring why = variable(L"FAKE_WS_FAIL"); !why.empty()) {
        write(err, why + L"\n");
        return 7;
    }
#ifdef __linux__
    std::filesystem::path folder=qgetenv("CLAUDE_CONFIG_DIR").toStdString();
    if (!folder.is_absolute()) return 7;
#else
    std::filesystem::path folder = variable(L"CLAUDE_CONFIG_DIR");
    if (folder.empty())
        folder = std::filesystem::path(variable(L"USERPROFILE")) / L".claude";
#endif
    folder /= L"skills";
    folder /= L"winshun";
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    const std::filesystem::path file = folder / L"SKILL.md";
    std::ofstream(file) << "---\nname: winshun\ndescription: fake\n---\n";
#ifdef __linux__
    write(out, QString::fromStdString(file.string()).toStdWString()+L"\n");
#else
    write(out, file.wstring() + L"\n");
#endif
    return 0;
}
