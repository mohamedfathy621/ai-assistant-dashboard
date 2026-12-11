#pragma once

#include <chrono>
#include <cstddef>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace core {

enum class LogKind {
    Info,  // what the app does: starting, finishing
    Agent, // what the agent says
    Tool,  // what the agent does, such as reading a file
    Error,
    Raw, // a line exactly as the program printed it
};

struct LogEntry {
    std::chrono::system_clock::time_point time;
    LogKind kind = LogKind::Info;
    std::string text; // UTF-8, one line or more
};

// Collects what agents report while they work. Agents write to it from worker
// threads; the window that shows it is told about new entries. It outlives the
// windows, so that a late report never reaches a closed one.
class AgentLog {
public:
    static constexpr std::size_t kMaxEntries = 5000; // the oldest are dropped

    void write(LogKind kind, std::string text);
    // All entries so far, oldest first.
    std::vector<LogEntry> entries() const;
    void clear();
    // Called from the writing thread after each new entry, or on clear(), with
    // the log locked: it must not use the log, only arrange to read it later. Pass
    // nullptr to stop; no call is running once that returns.
    void setListener(std::function<void()> listener);

private:
    mutable std::mutex m_mutex;
    std::vector<LogEntry> m_entries;
    std::function<void()> m_listener;
};

} // namespace core
