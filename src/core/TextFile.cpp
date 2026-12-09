#include "core/TextFile.h"

#include <windows.h>

#include <fstream>
#include <iterator>
#include <stdexcept>
#include <system_error>

namespace fs = std::filesystem;

namespace core {
namespace {

constexpr std::uintmax_t kMaxBytes = 5 * 1024 * 1024;

std::string toUtf8(std::wstring_view wide)
{
    if (wide.empty())
        return {};
    const int length = static_cast<int>(wide.size());
    const int size = WideCharToMultiByte(CP_UTF8, 0, wide.data(), length, nullptr, 0, nullptr, nullptr);
    std::string out(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), length, out.data(), size, nullptr, nullptr);
    return out;
}

// Returns false if the bytes are not valid in the given code page.
bool decode(std::string_view bytes, UINT codePage, std::wstring &out)
{
    const int length = static_cast<int>(bytes.size());
    const int size = MultiByteToWideChar(codePage, MB_ERR_INVALID_CHARS, bytes.data(), length, nullptr, 0);
    if (size == 0)
        return false;
    out.resize(size);
    MultiByteToWideChar(codePage, MB_ERR_INVALID_CHARS, bytes.data(), length, out.data(), size);
    return true;
}

std::wstring decodeUtf16(std::string_view bytes, bool bigEndian)
{
    std::wstring out;
    out.reserve(bytes.size() / 2);
    for (std::size_t i = 0; i + 1 < bytes.size(); i += 2) {
        const auto first = static_cast<unsigned char>(bytes[i]);
        const auto second = static_cast<unsigned char>(bytes[i + 1]);
        out.push_back(static_cast<wchar_t>(bigEndian ? (first << 8 | second) : (second << 8 | first)));
    }
    return out;
}

std::string normaliseNewlines(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '\r') {
            out.push_back(text[i]);
        } else {
            out.push_back('\n');
            if (i + 1 < text.size() && text[i + 1] == '\n')
                ++i;
        }
    }
    return out;
}

} // namespace

std::string decodeText(std::string_view bytes)
{
    if (bytes.empty())
        return {};
    std::wstring wide;
    if (!decode(bytes, CP_UTF8, wide) && !decode(bytes, CP_ACP, wide))
        throw std::runtime_error("The text encoding is not supported.");
    return normaliseNewlines(toUtf8(wide));
}

std::string readTextFile(const fs::path &file)
{
    std::error_code ec;
    const auto size = fs::file_size(file, ec);
    if (ec)
        throw std::runtime_error("The file could not be opened.");
    if (size > kMaxBytes)
        throw std::runtime_error("The file is larger than 5 MB.");

    std::ifstream in(file, std::ios::binary);
    if (!in)
        throw std::runtime_error("The file could not be opened.");
    const std::string bytes{std::istreambuf_iterator<char>(in), {}};
    if (in.bad())
        throw std::runtime_error("The file could not be read.");

    std::string_view view = bytes;
    if (view.starts_with("\xFF\xFE"))
        return normaliseNewlines(toUtf8(decodeUtf16(view.substr(2), false)));
    if (view.starts_with("\xFE\xFF"))
        return normaliseNewlines(toUtf8(decodeUtf16(view.substr(2), true)));
    if (view.starts_with("\xEF\xBB\xBF"))
        view.remove_prefix(3);
    if (view.find('\0') != std::string_view::npos)
        throw std::runtime_error("This does not look like a text file.");

    return decodeText(view);
}

void writeTextFile(const fs::path &file, std::string_view text)
{
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    if (ec)
        throw std::runtime_error("The folder for this file could not be created.");

    fs::path temp = file;
    temp += L".tmp";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.close();
        if (!out) {
            fs::remove(temp, ec);
            throw std::runtime_error("The file could not be written.");
        }
    }
    if (!MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        fs::remove(temp, ec);
        throw std::runtime_error("The file could not be replaced. It may be read-only or in use.");
    }
}

} // namespace core
