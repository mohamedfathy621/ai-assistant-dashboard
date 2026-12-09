#pragma once

#include <cstddef>
#include <filesystem>
#include <vector>

namespace core {

// The folders that were open last time, in tab order.
struct Session {
    std::vector<std::filesystem::path> folders;
    std::size_t active = 0;
};

// A missing or damaged file gives an empty session.
Session loadSession(const std::filesystem::path &file);
// Throws std::runtime_error on failure.
void saveSession(const std::filesystem::path &file, const Session &session);

} // namespace core
