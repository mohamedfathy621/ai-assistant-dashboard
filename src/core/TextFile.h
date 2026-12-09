#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace core {

// Both functions throw std::runtime_error with a readable message on failure.

// Reads a text file as UTF-8 with "\n" line endings. Understands UTF-8, UTF-16
// and, for older files, the Windows system code page. Rejects binary files.
std::string readTextFile(const std::filesystem::path &file);

// Writes UTF-8 text, creating parent folders. The old file is only replaced
// once the new one is fully written, so a failed save never loses data.
void writeTextFile(const std::filesystem::path &file, std::string_view text);

} // namespace core
