#include "core/Session.h"

#include "core/TextFile.h"

#include <charconv>
#include <sstream>
#include <stdexcept>
#include <string>

namespace core {

// File format: the active tab's index, then one folder per line.

Session loadSession(const std::filesystem::path &file)
{
    std::string text;
    try {
        text = readTextFile(file);
    } catch (const std::runtime_error &) {
        return {};
    }

    std::istringstream lines(text);
    std::string line;
    std::getline(lines, line);
    Session session;
    const auto result = std::from_chars(line.data(), line.data() + line.size(), session.active);
    if (result.ec != std::errc())
        return {};

    while (std::getline(lines, line)) {
        if (!line.empty())
            session.folders.emplace_back(std::u8string(line.begin(), line.end()));
    }
    if (session.active >= session.folders.size())
        session.active = 0;
    return session;
}

void saveSession(const std::filesystem::path &file, const Session &session)
{
    std::string text = std::to_string(session.active) + "\n";
    for (const auto &folder : session.folders) {
        const std::u8string utf8 = folder.u8string();
        text.append(utf8.begin(), utf8.end());
        text += '\n';
    }
    writeTextFile(file, text);
}

} // namespace core
