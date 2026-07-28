/**
 * @file Logger.cpp
 * @brief Implementation of the centralized logging system.
 *
 * Provides thread-safe file-based logging with automatic timestamp,
 * source location, and thread ID capture. The log file is opened
 * beside the executable and truncated on each application startup.
 *
 * ## File Location
 * The log file `Animura.log` is created in the same directory as
 * the running executable, resolved via GetModuleFileNameW.
 *
 * ## Thread Safety
 * A std::mutex serializes all writes. Formatting is performed before
 * lock acquisition to minimize contention. Flushing occurs under
 * the lock for Warning/Error/Critical levels.
 *
 * ## Error Resilience
 * If the log file cannot be opened, messages are silently dropped
 * to avoid infinite recursion or crashes from logging failures.
 */

#include <Logger.hpp>

#include <Windows.h>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <filesystem>

namespace animura {

// ── Helpers ────────────────────────────────────────────────────────

namespace {

/**
 * @brief Resolves the absolute path to the log file beside the executable.
 *
 * Uses GetModuleFileNameW to find the executable directory, then
 * appends "Animura.log".
 *
 * @return Absolute path like "C:\...\build\Release\Animura.log".
 */
std::string resolveLogPath() {
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    std::filesystem::path p(exePath);
    p = p.parent_path() / L"Animura.log";
    // Convert wide path to UTF-8 for std::ofstream compatibility.
    std::wstring wp = p.wstring();
    int len = WideCharToMultiByte(CP_UTF8, 0, wp.c_str(), -1,
                                   nullptr, 0, nullptr, nullptr);
    std::string result(len - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wp.c_str(), -1,
                         &result[0], len, nullptr, nullptr);
    return result;
}

/** Guard against recursive logging attempts. */
thread_local bool t_inLogCall = false;

} // namespace

// ── Logger ─────────────────────────────────────────────────────────

Logger::Logger() {
    // Auto-register the default file sink so the log file is ready
    // before the first message arrives.
    m_sinks.push_back(std::make_unique<FileSink>());
}

Logger& Logger::instance() {
    static Logger s;
    return s;
}

Logger::~Logger() {
    shutdown();
}

void Logger::log(Level level, std::string_view message, std::source_location loc) {
    // ── Recursion guard ──────────────────────────────────────────
    // If a log call itself triggers another log call (e.g., an
    // exception during formatting), silently drop the inner call.
    if (t_inLogCall) return;
    t_inLogCall = true;
    struct Guard { ~Guard() { t_inLogCall = false; } } guard;

    // ── Format the entry (no lock held) ──────────────────────────
    std::string formatted;
    formatted.reserve(512);

    // Timestamp
    formatted += '[';
    formatted += formatTimestamp();
    formatted += "] [";
    formatted += levelToString(level);
    formatted += ']';

    // Verbose metadata for Warning and above.
    if (level >= Level::Warning) {
        formatted += "\n  File      : ";
        formatted += loc.file_name();
        formatted += ':';
        formatted += std::to_string(loc.line());
        formatted += "\n  Function  : ";
        formatted += loc.function_name();
        formatted += "\n  Thread    : ";
        formatted += std::to_string(GetCurrentThreadId());
    }

    formatted += '\n';
    formatted += "  Message   : ";
    formatted += message;
    formatted += '\n';

    // ── Write to sinks (under lock) ──────────────────────────────
    {
        std::lock_guard<std::mutex> lock(m_mutex);

        if (m_shutdown || m_sinks.empty()) {
            return;
        }

        for (auto& sink : m_sinks) {
            sink->write(level, formatted);
        }

        // Flush on Warning and above to survive crashes.
        if (level >= Level::Warning) {
            for (auto& sink : m_sinks) {
                sink->flush();
            }
        }
    }
}

void Logger::addSink(std::unique_ptr<ILogSink> sink) {
    if (!sink) return;
    std::lock_guard<std::mutex> lock(m_mutex);
    m_sinks.push_back(std::move(sink));
}

void Logger::flushAll() {
    std::lock_guard<std::mutex> lock(m_mutex);
    for (auto& sink : m_sinks) {
        sink->flush();
    }
}

void Logger::shutdown() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_shutdown) return;
    m_shutdown = true;
    for (auto& sink : m_sinks) {
        sink->flush();
    }
    m_sinks.clear();
}

const char* Logger::levelToString(Level level) noexcept {
    switch (level) {
        case Level::Trace:    return "TRACE";
        case Level::Debug:    return "DEBUG";
        case Level::Info:     return "INFO";
        case Level::Warning:  return "WARNING";
        case Level::Error:    return "ERROR";
        case Level::Critical: return "CRITICAL";
    }
    return "???";
}

std::string Logger::formatTimestamp() {
    auto now = std::chrono::system_clock::now();
    auto time = std::chrono::system_clock::to_time_t(now);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                  now.time_since_epoch()) % 1000;

    std::tm tm{};
    localtime_s(&tm, &time);

    std::ostringstream oss;
    oss << std::put_time(&tm, "%Y-%m-%d %H:%M:%S")
        << '.' << std::setfill('0') << std::setw(3) << ms.count();
    return oss.str();
}

// ── FileSink ───────────────────────────────────────────────────────

FileSink::FileSink()
    : m_filePath(resolveLogPath()) {
}

FileSink::~FileSink() {
    if (m_file.is_open()) {
        m_file.close();
    }
}

void FileSink::write(Logger::Level /*level*/, std::string_view formatted) {
    ensureOpen();
    if (m_file.is_open()) {
        m_file.write(formatted.data(), static_cast<std::streamsize>(formatted.size()));
    }
}

void FileSink::flush() {
    if (m_file.is_open()) {
        m_file.flush();
    }
}

void FileSink::ensureOpen() {
    if (m_file.is_open() || m_openFailed) return;

    m_file.open(m_filePath, std::ios::out | std::ios::trunc);
    if (!m_file.is_open()) {
        m_openFailed = true;
    }
}

} // namespace animura
