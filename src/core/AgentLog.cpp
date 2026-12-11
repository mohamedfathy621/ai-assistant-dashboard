#include "core/AgentLog.h"

namespace core {

void AgentLog::write(LogKind kind, std::string text)
{
    std::lock_guard lock(m_mutex);
    if (m_entries.size() >= kMaxEntries)
        m_entries.erase(m_entries.begin(), m_entries.begin() + kMaxEntries / 10);
    m_entries.push_back({std::chrono::system_clock::now(), kind, std::move(text)});
    if (m_listener)
        m_listener();
}

std::vector<LogEntry> AgentLog::entries() const
{
    std::lock_guard lock(m_mutex);
    return m_entries;
}

void AgentLog::clear()
{
    std::lock_guard lock(m_mutex);
    m_entries.clear();
    if (m_listener)
        m_listener();
}

void AgentLog::setListener(std::function<void()> listener)
{
    std::lock_guard lock(m_mutex);
    m_listener = std::move(listener);
}

} // namespace core
