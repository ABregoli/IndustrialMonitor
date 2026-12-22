#include "core/DataDirectory.h"

#include <windows.h>

#include <fstream>

#include "core/Path.h"

namespace im {
namespace {
// Dati accanto all'eseguibile (installazione portatile) oppure, se la cartella
// non e' scrivibile (es. Programmi), in %LOCALAPPDATA%.
std::filesystem::path writableDirectory(const std::filesystem::path& preferred) {
    const auto probe = preferred / ".write_test";
    {
        std::ofstream out(probe);
        if (out) {
            out.close();
            std::error_code ec;
            std::filesystem::remove(probe, ec);
            return preferred;
        }
    }
    wchar_t local[MAX_PATH];
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return preferred;
    const auto dir = std::filesystem::path(local) / "IndustrialMonitor";
    std::filesystem::create_directories(dir);
    return dir;
}
}  // namespace

std::filesystem::path executableDirectory() {
    std::wstring buffer(32768, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    buffer.resize(n);
    return std::filesystem::path(buffer).parent_path();
}

std::filesystem::path prepareDataDirectory(const std::string& requested) {
    const auto exe = executableDirectory();
    const auto base = std::filesystem::absolute(requested.empty() ? writableDirectory(exe) : pathFromUtf8(requested)).make_preferred();
    const auto config = base / "config";
    if (config != exe / "config") {
        std::filesystem::create_directories(config);
        std::filesystem::copy(exe / "config", config, std::filesystem::copy_options::skip_existing);
    }
    return base;
}

}  // namespace im
