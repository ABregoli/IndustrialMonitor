#pragma once
#include <filesystem>
#include <string>

namespace im {

// I percorsi nell'applicazione sono sempre stringhe UTF-8.
inline std::filesystem::path pathFromUtf8(const std::string& s) {
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
}
inline std::string pathToUtf8(const std::filesystem::path& p) {
    const auto s = p.u8string();
    return std::string(s.begin(), s.end());
}

}  // namespace im
