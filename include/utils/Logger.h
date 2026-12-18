#pragma once

#include <mutex>
#include <string>
#include <string_view>

namespace restaurant::utils {

enum class LogLevel {
    Debug = 0,
    Info = 1,
    Warn = 2,
    Error = 3
};

/**
 * Thread-safe structured console logger.
 * Never pass secrets, passwords, JWTs, or database credentials to log methods.
 */
class Logger {
public:
    static Logger& instance();

    void setLevel(LogLevel level);
    void setLevelFromString(std::string_view level);
    LogLevel level() const;

    void debug(std::string_view component, std::string_view message);
    void info(std::string_view component, std::string_view message);
    void warn(std::string_view component, std::string_view message);
    void error(std::string_view component, std::string_view message);

private:
    Logger() = default;
    void log(LogLevel msgLevel, std::string_view component, std::string_view message);

    mutable std::mutex mutex_;
    LogLevel minLevel_{LogLevel::Info};
};

}  // namespace restaurant::utils
