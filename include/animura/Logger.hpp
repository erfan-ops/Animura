#pragma once

#include <string>
#include <string_view>
#include <sstream>
#include <memory>
#include <vector>
#include <mutex>
#include <source_location>
#include <fstream>

/**
 * @brief Centralized, thread-safe logging system for Animura.
 *
 * Writes timestamped log entries to `Animura.log` beside the executable.
 * The file is truncated on each application startup. Supports six log
 * levels and automatic capture of source location and thread ID for
 * Warning/Error/Critical entries.
 *
 * ## Usage
 * ```
 * LOG_INFO("Application started");
 * LOG_WARNING("Schema validation failed: " << errors);
 * LOG_ERROR("Failed to load DLL: " << GetLastError());
 * LOG_CRITICAL("Fatal exception: " << e.what());
 * ```
 *
 * ## Thread Safety
 * All LOG_* macros are safe to call from any thread. Formatting happens
 * before lock acquisition; the file write is serialized via std::mutex.
 *
 * ## Extensibility
 * The ILogSink interface supports adding additional sinks (debugger,
 * console, rotating files) without modifying the Logger class.
 *
 * @see Logger for the singleton implementation.
 */

namespace animura {

/**
 * @brief Centralized logging singleton.
 *
 * Logger owns a collection of ILogSink instances and provides the
 * thread-safe `log()` method used by the LOG_* macros. The primary
 * sink is a FileSink writing to `Animura.log` beside the executable.
 *
 * ## Lifecycle
 * - The singleton is created on first use (via `instance()`).
 * - The log file is opened lazily on the first `log()` call.
 * - The file is truncated on open so each run has a fresh log.
 * - The file is flushed on Warning/Error/Critical, buffered otherwise.
 *
 * @note No Qt dependency — safe to use from any thread, including
 *       the module worker thread.
 */
class Logger {
public:
    /**
     * @brief Log severity levels.
     *
     * Ordered by increasing severity. The level determines:
     * - Whether the entry includes verbose metadata (file, line, thread).
     * - Whether the sink is flushed immediately after writing.
     */
    enum class Level {
        Trace,    ///< Verbose diagnostic, filtered at compile time by default.
        Debug,    ///< Development-time diagnostic.
        Info,     ///< Normal operational messages.
        Warning,  ///< Recoverable issue, fallback taken.
        Error,    ///< Operation failed, but application continues.
        Critical  ///< Fatal condition, application may terminate.
    };

    /**
     * @brief Returns the global Logger singleton.
     *
     * Thread-safe after C++11 guarantees for static local initialization.
     */
    static Logger& instance();

    /**
     * @brief Writes a formatted log entry to all registered sinks.
     *
     * Captured automatically by the LOG_* macros. Direct calls are
     * supported but the macro interface is preferred.
     *
     * @param level   Severity of the entry.
     * @param message Pre-formatted message text.
     * @param loc     Source location (auto-captured by macros).
     */
    void log(Level level, std::string_view message,
             std::source_location loc = std::source_location::current());

    /**
     * @brief Adds a sink. Logger takes ownership.
     *
     * @param sink The sink to add. Must not be null.
     */
    void addSink(std::unique_ptr<class ILogSink> sink);

    /**
     * @brief Flushes all registered sinks immediately.
     *
     * Called automatically on Warning/Error/Critical. Can also be
     * called explicitly before potential crash points.
     */
    void flushAll();

    /**
     * @brief Closes all sinks and releases resources.
     *
     * Safe to call multiple times. After shutdown, subsequent log()
     * calls are silently dropped.
     */
    void shutdown();

    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;

private:
    Logger();
    ~Logger();

    /** Formats a level enum to its string representation. */
    static const char* levelToString(Level level) noexcept;

    /** Formats the current timestamp as "YYYY-MM-DD HH:MM:SS.mmm". */
    static std::string formatTimestamp();

    std::vector<std::unique_ptr<ILogSink>> m_sinks;
    std::mutex m_mutex;
    bool m_shutdown{false};
};

// ── Sink Interface ────────────────────────────────────────────────

/**
 * @brief Abstract sink for log output.
 *
 * Implement this to add new output targets (console, debugger,
 * network, rotating files, JSON, etc.). Each sink receives fully
 * formatted log entries from the Logger.
 */
class ILogSink {
public:
    virtual ~ILogSink() = default;

    /**
     * @brief Writes a formatted log entry to this sink.
     *
     * Called under the Logger's mutex — implementations must not
     * block for extended periods.
     *
     * @param level     Severity of the entry.
     * @param formatted Fully formatted entry text (with trailing newline).
     */
    virtual void write(Logger::Level level, std::string_view formatted) = 0;

    /** Flushes buffered output. Called under the Logger's mutex. */
    virtual void flush() = 0;
};

/**
 * @brief File-based log sink.
 *
 * Opens `Animura.log` beside the executable on first write.
 * The file is truncated so each run has a fresh log.
 */
class FileSink : public ILogSink {
public:
    FileSink();
    ~FileSink() override;

    void write(Logger::Level level, std::string_view formatted) override;
    void flush() override;

private:
    /** Resolves the log file path and opens it in truncation mode. */
    void ensureOpen();

    std::ofstream m_file;
    std::string m_filePath;
    bool m_openFailed{false};
};

// ── Log Stream Helper ─────────────────────────────────────────────

namespace detail {

/**
 * @brief Lightweight ostringstream wrapper for the LOG_* macros.
 *
 * Enables stream-chaining syntax:
 * ```
 * LOG_INFO("Value: " << x << ", " << y);
 * ```
 */
class LogStream {
public:
    template<typename T>
    LogStream& operator<<(const T& value) {
        m_stream << value;
        return *this;
    }

    std::string str() const { return m_stream.str(); }

private:
    std::ostringstream m_stream;
};

} // namespace detail

} // namespace animura

// ── Logging Macros ────────────────────────────────────────────────

/**
 * @def LOG_TRACE(msg)
 * @brief Logs a trace-level diagnostic message.
 *
 * Compiles to a no-op in Release builds by default.
 * Enable with #define LOG_LEVEL_TRACE before including Logger.hpp.
 */
#if defined(LOG_LEVEL_TRACE)
#define LOG_TRACE(msg) \
    do { \
        auto _animura_stream_ = ::animura::detail::LogStream(); \
        _animura_stream_ << msg; \
        ::animura::Logger::instance().log( \
            ::animura::Logger::Level::Trace, \
            _animura_stream_.str(), \
            std::source_location::current()); \
    } while(0)
#else
#define LOG_TRACE(msg) ((void)0)
#endif

/**
 * @def LOG_DEBUG(msg)
 * @brief Logs a debug-level diagnostic message.
 */
#if defined(LOG_LEVEL_DEBUG) || !defined(NDEBUG)
#define LOG_DEBUG(msg) \
    do { \
        auto _animura_stream_ = ::animura::detail::LogStream(); \
        _animura_stream_ << msg; \
        ::animura::Logger::instance().log( \
            ::animura::Logger::Level::Debug, \
            _animura_stream_.str(), \
            std::source_location::current()); \
    } while(0)
#else
#define LOG_DEBUG(msg) ((void)0)
#endif

/**
 * @def LOG_INFO(msg)
 * @brief Logs an informational message about normal operation.
 */
#define LOG_INFO(msg) \
    do { \
        auto _animura_stream_ = ::animura::detail::LogStream(); \
        _animura_stream_ << msg; \
        ::animura::Logger::instance().log( \
            ::animura::Logger::Level::Info, \
            _animura_stream_.str(), \
            std::source_location::current()); \
    } while(0)

/**
 * @def LOG_WARNING(msg)
 * @brief Logs a warning about a recoverable issue or fallback behavior.
 */
#define LOG_WARNING(msg) \
    do { \
        auto _animura_stream_ = ::animura::detail::LogStream(); \
        _animura_stream_ << msg; \
        ::animura::Logger::instance().log( \
            ::animura::Logger::Level::Warning, \
            _animura_stream_.str(), \
            std::source_location::current()); \
    } while(0)

/**
 * @def LOG_ERROR(msg)
 * @brief Logs an error about a failed operation.
 */
#define LOG_ERROR(msg) \
    do { \
        auto _animura_stream_ = ::animura::detail::LogStream(); \
        _animura_stream_ << msg; \
        ::animura::Logger::instance().log( \
            ::animura::Logger::Level::Error, \
            _animura_stream_.str(), \
            std::source_location::current()); \
    } while(0)

/**
 * @def LOG_CRITICAL(msg)
 * @brief Logs a critical/fatal condition.
 */
#define LOG_CRITICAL(msg) \
    do { \
        auto _animura_stream_ = ::animura::detail::LogStream(); \
        _animura_stream_ << msg; \
        ::animura::Logger::instance().log( \
            ::animura::Logger::Level::Critical, \
            _animura_stream_.str(), \
            std::source_location::current()); \
    } while(0)
