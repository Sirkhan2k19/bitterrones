// Logging: one function, std::format, timestamps from steady_clock measured
// from program start. Later steps prefix messages with a connection id.
#pragma once

#include <chrono>
#include <cstdio>
#include <format>
#include <string>
#include <utility>

namespace runtime {

enum class level { debug, info, warn, error };

inline const char* level_name(level lv) noexcept {
    switch (lv) {
    case level::debug: return "DEBUG";
    case level::info:  return "INFO";
    case level::warn:  return "WARN";
    case level::error: return "ERROR";
    }
    return "?";
}

inline std::chrono::steady_clock::time_point log_epoch() noexcept {
    static const auto start = std::chrono::steady_clock::now();
    return start;
}

template <typename... Args>
void log(level lv, std::format_string<Args...> fmt, Args&&... args) {
    using namespace std::chrono;
    const auto elapsed = duration_cast<microseconds>(steady_clock::now() - log_epoch());
    const std::string msg = std::format(fmt, std::forward<Args>(args)...);
    std::fprintf(stderr, "[%11.3f ms] %-5s %s\n",
                 static_cast<double>(elapsed.count()) / 1000.0,
                 level_name(lv), msg.c_str());
}

} // namespace rt