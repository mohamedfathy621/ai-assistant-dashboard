#pragma once

#include <chrono>
#include <exception>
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
