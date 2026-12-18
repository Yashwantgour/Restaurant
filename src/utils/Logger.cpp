#include "utils/Logger.h"

#include <chrono>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <sstream>

namespace restaurant::utils {

namespace {

std::string_view levelToString(LogLevel level) {
    switch (level) {
        case LogLevel::Debug:
            return "DEBUG";
        case LogLevel::Info:
            return "INFO";
        case LogLevel::Warn:
            return "WARN";
        case LogLevel::Error:
            return "ERROR";
    }
    return "INFO";
}

std::string utcTimestamp() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t nowTime = std::chrono::system_clock::to_time_t(now);
    std::tm utcTm{};
#if defined(_WIN32)
    gmtime_s(&utcTm, &nowTime);
#else
    gmtime_r(&nowTime, &utcTm);
#endif
    std::ostringstream oss;
    oss << std::put_time(&utcTm, "%Y-%m-%dT%H:%M:%SZ");
    return oss.str();
}

}  // namespace

Logger& Logger::instance() {
    static Logger logger;
    return logger;
}

void Logger::setLevel(LogLevel level) {
    std::lock_guard<std::mutex> lock(mutex_);
    minLevel_ = level;
}

void Logger::setLevelFromString(std::string_view level) {
    if (level == "debug") {
        setLevel(LogLevel::Debug);
    } else if (level == "warn" || level == "warning") {
        setLevel(LogLevel::Warn);
    } else if (level == "error") {
        setLevel(LogLevel::Error);
    } else {
        setLevel(LogLevel::Info);
    }
}

LogLevel Logger::level() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return minLevel_;
}

void Logger::debug(std::string_view component, std::string_view message) {
    log(LogLevel::Debug, component, message);
}

void Logger::info(std::string_view component, std::string_view message) {
    log(LogLevel::Info, component, message);
}

void Logger::warn(std::string_view component, std::string_view message) {
    log(LogLevel::Warn, component, message);
}

void Logger::error(std::string_view component, std::string_view message) {
    log(LogLevel::Error, component, message);
}

void Logger::log(LogLevel msgLevel, std::string_view component, std::string_view message) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (static_cast<int>(msgLevel) < static_cast<int>(minLevel_)) {
        return;
    }

    auto& stream = (msgLevel == LogLevel::Error) ? std::cerr : std::cout;
    stream << utcTimestamp()
           << " [" << levelToString(msgLevel) << "]"
           << " [" << component << "] "
           << message << '\n';
    stream.flush();
}

}  // namespace restaurant::utils
