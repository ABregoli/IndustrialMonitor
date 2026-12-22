#include "logging/Log.h"

#include <spdlog/async.h>
#include <spdlog/sinks/rotating_file_sink.h>

#include <chrono>
#include <filesystem>

#include "core/Path.h"

namespace im::log {

void initialize(const Options& o) {
    const auto dir = pathFromUtf8(o.directory);
    std::filesystem::create_directories(dir);
    // spdlog usa percorsi nella code page ANSI: il percorso nativo stretto e'
    // corretto per i nomi rappresentabili in quella code page.
    const std::string file = (dir / "industrial_monitor.log").string();
    spdlog::drop_all();
    spdlog::init_thread_pool(8192, 1);
    auto sink = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(file, o.maxFileSizeMb * 1024 * 1024, o.maxFiles);
    auto logger = std::make_shared<spdlog::async_logger>("im", sink, spdlog::thread_pool(), spdlog::async_overflow_policy::overrun_oldest);
    logger->set_pattern("%Y-%m-%dT%H:%M:%S.%e%z %-5l tid=%t %v");
    logger->set_level(spdlog::level::from_str(o.level));
    logger->flush_on(spdlog::level::warn);
    spdlog::set_default_logger(logger);
    spdlog::flush_every(std::chrono::seconds(3));
}

void shutdown() { spdlog::shutdown(); }

}  // namespace im::log
