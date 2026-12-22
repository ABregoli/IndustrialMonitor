#include "core/DataDirectory.h"

#include <windows.h>

#include <fstream>

#include "core/Path.h"

namespace im {
namespace {
std::filesystem::path environmentFolder(const wchar_t* variable) {
    wchar_t value[MAX_PATH];
    const DWORD n = GetEnvironmentVariableW(variable, value, MAX_PATH);
    return n == 0 || n >= MAX_PATH ? std::filesystem::path() : std::filesystem::path(value);
}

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
    const auto local = environmentFolder(L"LOCALAPPDATA");
    if (local.empty()) return preferred;
    const auto dir = local / "IndustrialMonitor";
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

std::filesystem::path defaultDataDirectory(const std::filesystem::path& exe, const std::string& name) {
    const auto shared = environmentFolder(L"PROGRAMDATA");
    if (!shared.empty() && std::filesystem::exists(exe / kInstalledMarker)) return shared / pathFromUtf8(name);
    return writableDirectory(exe);
}

std::filesystem::path prepareDataDirectory(const std::string& requested, const std::string& name) {
    const auto exe = executableDirectory();
    const auto base = std::filesystem::absolute(requested.empty() ? defaultDataDirectory(exe, name) : pathFromUtf8(requested)).make_preferred();
    const auto config = base / "config";
    if (config != exe / "config") {
        std::filesystem::create_directories(config);
        std::filesystem::copy(exe / "config", config, std::filesystem::copy_options::skip_existing);
    }
    return base;
}

}  // namespace im
