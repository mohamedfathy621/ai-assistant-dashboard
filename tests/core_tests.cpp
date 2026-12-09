#include "check.h"
#include "core/Project.h"
#include "core/Session.h"
#include "core/TextFile.h"

#include <windows.h>

#include <fstream>
#include <functional>
#include <stdexcept>

namespace fs = std::filesystem;
using core::Project;
using core::Version;

namespace {

const std::string kArabic = "\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7"; // "marhaba"

void writeBytes(const fs::path &file, const std::string &bytes)
{
    std::ofstream(file, std::ios::binary) << bytes;
}

bool throws(const std::function<void()> &action)
{
    try {
        action();
    } catch (const std::runtime_error &) {
        return true;
    }
    return false;
}

void testVersions()
{
    CHECK(Version::parse("V-0.0.1") == (Version{0, 0, 1}));
    CHECK(Version::parse("v1.2.3") == (Version{1, 2, 3}));
    CHECK(Version::parse("1.0.10") == (Version{1, 0, 10}));
    for (const char *bad : {"", "V-", "1.2", "1.2.3.4", "1.-2.3", "1.2.x", "../1.0.0", "1.0.0 ", "99999999999.0.0"})
        CHECK(!Version::parse(bad));
    CHECK((Version{1, 0, 2}) < (Version{1, 0, 10}));
    CHECK((Version{0, 0, 2}).toString() == "V-0.0.2");
}

void testTextFiles(const fs::path &dir)
{
    const fs::path file = dir / "input.txt";
    writeBytes(file, "a\r\nb\rc\n");
    CHECK(core::readTextFile(file) == "a\nb\nc\n");
    writeBytes(file, "\xEF\xBB\xBF" + kArabic);
    CHECK(core::readTextFile(file) == kArabic);
    writeBytes(file, std::string("\xFF\xFE\x45\x06\x0D\x00\x0A\x00", 8));
    CHECK(core::readTextFile(file) == "\xD9\x85\n");
    writeBytes(file, std::string("\xFE\xFF\x06\x45", 4));
    CHECK(core::readTextFile(file) == "\xD9\x85");
    writeBytes(file, "");
    CHECK(core::readTextFile(file).empty());
    writeBytes(file, std::string("PK\0\1", 4));
    CHECK(throws([&] { core::readTextFile(file); }));
    writeBytes(file, std::string(5 * 1024 * 1024 + 1, 'x'));
    CHECK(throws([&] { core::readTextFile(file); }));
    CHECK(throws([&] { core::readTextFile(dir / "missing.txt"); }));
}

void testProject(const fs::path &dir)
{
    const fs::path root = dir / L"\x0645\x0634\x0631\x0648\x0639"; // Arabic folder name
    fs::create_directories(root);
    const Project project(root);

    CHECK(project.name() == root.filename().wstring());
    CHECK(Project(root / "").name() == project.name());
    CHECK(Project("H:\\").name() == L"H:\\");
    CHECK(project.isSameFolder(root / "." / ""));
    CHECK(!project.isSameFolder(dir));
    CHECK(!project.isSameFolder(dir / "missing"));

    // Looking at a project must not create anything in it.
    CHECK(project.versions().empty());
    CHECK(project.loadInstructions({0, 0, 1}).empty());
    CHECK(fs::is_empty(root));

    project.saveInstructions({0, 0, 10}, "ten");
    project.saveInstructions({0, 0, 2}, "old");
    project.saveInstructions({0, 0, 2}, kArabic);
    CHECK(fs::exists(root / ".ai-dashboard" / "instructions" / "V-0.0.2.md"));
    CHECK(project.loadInstructions({0, 0, 2}) == kArabic);
    CHECK(project.loadInstructions({0, 0, 10}) == "ten");

    const fs::path folder = root / ".ai-dashboard" / "instructions";
    writeBytes(folder / "notes.md", "x");
    writeBytes(folder / "0.0.3.md", "x");
    writeBytes(folder / L"\x0645.md", "x");
    CHECK((project.versions() == std::vector<Version>{{0, 0, 2}, {0, 0, 10}}));

    // A failed save keeps the old text and leaves no temporary file behind.
    const fs::path saved = project.instructionsFile({0, 0, 2});
    SetFileAttributesW(saved.c_str(), FILE_ATTRIBUTE_READONLY);
    CHECK(throws([&] { project.saveInstructions({0, 0, 2}, "new"); }));
    SetFileAttributesW(saved.c_str(), FILE_ATTRIBUTE_NORMAL);
    CHECK(project.loadInstructions({0, 0, 2}) == kArabic);
    CHECK(!fs::exists(saved.wstring() + L".tmp"));

    const Project gone(dir / "gone");
    CHECK(throws([&] { gone.saveInstructions({0, 0, 1}, "x"); }));
    CHECK(!fs::exists(gone.root()));
}

void testSession(const fs::path &dir)
{
    const fs::path file = dir / "settings" / "session.txt";
    CHECK(core::loadSession(file).folders.empty());

    const core::Session session{{dir / "one", dir / L"\x0645\x0634\x0631\x0648\x0639 two"}, 1};
    core::saveSession(file, session);
    CHECK(core::loadSession(file).folders == session.folders);
    CHECK(core::loadSession(file).active == 1);

    core::saveSession(file, {});
    CHECK(core::loadSession(file).folders.empty());

    writeBytes(file, "nonsense");
    CHECK(core::loadSession(file).folders.empty());
    writeBytes(file, "7\nC:\\a\n");
    CHECK(core::loadSession(file).active == 0);
}

} // namespace

int main()
{
    const fs::path dir = fs::temp_directory_path() / ("dashboard-core-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(dir);
    testVersions();
    testTextFiles(dir);
    testProject(dir);
    testSession(dir);
    fs::remove_all(dir);
    std::cout << (g_failures ? "FAILED\n" : "All core tests passed\n");
    return g_failures ? 1 : 0;
}
