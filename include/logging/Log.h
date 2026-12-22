#pragma once
// Facciata su spdlog: log asincrono, su file rotante, in formato strutturato
// "evento chiave=valore". Il parametro `module` identifica il modulo sorgente.
#include <spdlog/spdlog.h>

#include <string>
#include <string_view>

namespace im::log {

struct Options {
    std::string directory;  // UTF-8
    std::string level = "info";
    std::size_t maxFileSizeMb = 5;
    std::size_t maxFiles = 5;
};

void initialize(const Options& options);
void shutdown();

template <typename... Args>
void write(spdlog::level::level_enum level, std::string_view module, spdlog::format_string_t<Args...> fmt, Args&&... args) {
    auto logger = spdlog::default_logger();
    if (!logger || !logger->should_log(level)) return;
    logger->log(level, "[{}] {}", module, spdlog::fmt_lib::format(fmt, std::forward<Args>(args)...));
}
template <typename... Args>
void debug(std::string_view m, spdlog::format_string_t<Args...> f, Args&&... a) { write(spdlog::level::debug, m, f, std::forward<Args>(a)...); }
template <typename... Args>
void info(std::string_view m, spdlog::format_string_t<Args...> f, Args&&... a) { write(spdlog::level::info, m, f, std::forward<Args>(a)...); }
template <typename... Args>
void warn(std::string_view m, spdlog::format_string_t<Args...> f, Args&&... a) { write(spdlog::level::warn, m, f, std::forward<Args>(a)...); }
template <typename... Args>
void error(std::string_view m, spdlog::format_string_t<Args...> f, Args&&... a) { write(spdlog::level::err, m, f, std::forward<Args>(a)...); }

}  // namespace im::log
