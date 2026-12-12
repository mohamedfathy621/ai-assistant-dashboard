#pragma once

#include <chrono>
#include <exception>
#include <filesystem>
#include <iostream>
#include <thread>

inline int g_failures = 0;

#define CHECK(condition)                                                              \
    do {                                                                              \
        if (!(condition)) {                                                           \
            ++g_failures;                                                             \
            std::cerr << __FILE__ << ":" << __LINE__ << ": failed: " #condition "\n"; \
        }                                                                             \
    } while (false)

// Antivirus programs briefly lock files that were just written, so a file action
// that throws is tried again for a few seconds before the error counts.
template <typename Action>
void retried(Action action)
{
    for (int attempt = 0;; ++attempt) {
        try {
            action();
            return;
        } catch (const std::exception &) {
            if (attempt == 100)
                throw;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }
}

// Deletes a folder of the tests' own, including git's read-only files.
inline void removeTree(const std::filesystem::path &folder)
{
    std::error_code ec;
    for (auto it = std::filesystem::recursive_directory_iterator(folder, ec);
         !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec))
        std::filesystem::permissions(it->path(), std::filesystem::perms::owner_write,
                                     std::filesystem::perm_options::add, ec);
    retried([&] { std::filesystem::remove_all(folder); });
}
