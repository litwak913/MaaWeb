#pragma once

#include <spdlog/sinks/ostream_sink.h>
#include <spdlog/spdlog.h>

#include <memory>
#include <sstream>
#include <utility>

namespace maaweb::test {

struct CaptureLog {
    std::ostringstream output;
    std::shared_ptr<spdlog::logger> previous = spdlog::default_logger();

    CaptureLog()
    {
        auto sink = std::make_shared<spdlog::sinks::ostream_sink_mt>(output);
        auto logger = std::make_shared<spdlog::logger>("test-http", sink);
        logger->set_level(spdlog::level::debug);
        spdlog::set_default_logger(std::move(logger));
    }

    ~CaptureLog() { spdlog::set_default_logger(previous); }
};

} // namespace maaweb::test
