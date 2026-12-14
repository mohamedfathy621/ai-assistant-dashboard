#include "core/BackendDocs.h"

#include "core/Benchmarks.h"
#include "core/FullStack.h"
#include "core/Git.h"
#include "core/OpenApi.h"
#include "core/Schema.h"
#include "core/TextFile.h"

#include <algorithm>
#include <set>
#include <system_error>

namespace fs = std::filesystem;

namespace core {
namespace {

std::string folderOf(BackendDoc doc)
{
    return doc == BackendDoc::Schema ? "schema" : "openapi";
}

std::string normalized(const std::string &text)
{
    std::string result = text;
    while (!result.empty() && (result.back() == '\n' || result.back() == ' '))
        result.pop_back();
    return result;
}

} // namespace

std::string docFileName(BackendDoc doc)
{
    return doc == BackendDoc::Schema ? "db-schema.json" : "openapi.json";
}

std::string docName(BackendDoc doc)
{
    return doc == BackendDoc::Schema ? "schema" : "OpenAPI document";
}

fs::path docPath(const Project &backend, BackendDoc doc)
{
    return backend.root() / docFileName(doc);
}

fs::path snapshotPath(const Project &backend, BackendDoc doc, const Version &version)
{
    return backend.root() / ".ai-dashboard" / folderOf(doc) / (version.toString() + ".json");
}

bool hasDoc(const Project &backend, BackendDoc doc)
{
    std::error_code ec;
    return fs::is_regular_file(docPath(backend, doc), ec);
}

std::optional<std::string> docProblem(BackendDoc doc, const std::string &text)
{
    try {
        if (doc == BackendDoc::Schema)
            parseSchema(text);
        else
            parseOpenApi(text);
    } catch (const std::runtime_error &error) {
        return std::string(error.what());
    }
    return std::nullopt;
}

std::vector<Version> snapshotVersions(const Project &backend, BackendDoc doc)
{
    std::set<Version> versions;
    std::error_code ec;
    const fs::path folder = backend.root() / ".ai-dashboard" / folderOf(doc);
    for (fs::directory_iterator it(folder, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        if (it->path().extension() != ".json")
            continue;
        if (const auto version = Version::parse(it->path().stem().string()))
            versions.insert(*version);
    }
    return {versions.begin(), versions.end()};
}

std::optional<std::string> readSnapshot(const Project &backend, BackendDoc doc, const Version &version)
{
    std::error_code ec;
    const fs::path file = snapshotPath(backend, doc, version);
    if (!fs::is_regular_file(file, ec))
        return std::nullopt;
    try {
        return readTextFile(file);
    } catch (const std::exception &) {
        return std::nullopt;
    }
}

std::optional<Version> previousSnapshot(const Project &backend, BackendDoc doc, const Version &version)
{
    std::optional<Version> previous;
    for (const Version &each : snapshotVersions(backend, doc)) {
        if (each < version)
            previous = each;
    }
    return previous;
}

SnapshotResult takeSnapshot(const Project &backend, BackendDoc doc, const Version &version)
{
    if (!hasDoc(backend, doc))
        return {};
    std::string text;
    try {
        text = readTextFile(docPath(backend, doc));
    } catch (const std::exception &error) {
        return {SnapshotResult::Outcome::Invalid, error.what()};
    }
    if (const auto problem = docProblem(doc, text))
        return {SnapshotResult::Outcome::Invalid, *problem};
    if (const auto saved = readSnapshot(backend, doc, version); saved && normalized(*saved) == normalized(text))
        return {SnapshotResult::Outcome::Unchanged};
    writeTextFile(snapshotPath(backend, doc, version), normalized(text) + "\n");
    return {SnapshotResult::Outcome::Saved};
}

std::string saveDoc(const Project &backend, BackendDoc doc, const Version &version, const std::string &text,
                    bool commit, std::stop_token stop)
{
    if (const auto problem = docProblem(doc, text))
        throw std::runtime_error("The " + docName(doc) + " could not be used. " + *problem);
    backend.requireFolder();
    const bool existed = hasDoc(backend, doc);
    writeTextFile(docPath(backend, doc), normalized(text) + "\n");
    writeTextFile(snapshotPath(backend, doc, version), normalized(text) + "\n");
    const fs::path agents = agentsFile(backend.root());
    std::error_code ec;
    const std::string before = fs::exists(agents, ec) ? readTextFile(agents) : std::string();
    const std::string after = withAgentsRule(before, docRule(doc));
    if (after != before)
        writeTextFile(agents, after);
    if (!commit)
        return {};
    const std::string what = doc == BackendDoc::Schema ? "the database schema" : "the OpenAPI document";
    const std::string message = (existed ? "Update " : "Add ") + what + " for " + version.toString();
    const fs::path snapshot = fs::relative(snapshotPath(backend, doc, version), backend.root());
    return Git(backend.root()).commitFiles({docFileName(doc), snapshot.generic_string(), "AGENTS.md"}, message, stop);
}

std::string docRule(BackendDoc doc)
{
    if (doc == BackendDoc::Schema)
        return "- Keep db-schema.json up to date: whenever you change the database schema, change it to match, in "
               "its format (tables, each with columns that have name, type, primaryKey, nullable, unique, default and "
               "references with table and column).";
    return "- Keep openapi.json up to date: whenever you add, change or remove an endpoint, change it to match. It is "
           "the API's OpenAPI 3.1 document, in JSON.";
}

std::string docRules(const Project &project)
{
    const auto part = partOf(project);
    if (!part || part->part != Part::Backend)
        return {};
    std::string rules = docRule(BackendDoc::Schema);
    if (!hasDoc(project, BackendDoc::Schema))
        rules += " If there is none yet and you add a database, create it.";
    rules += "\n";
    if (hasDoc(project, BackendDoc::OpenApi))
        rules += docRule(BackendDoc::OpenApi) + "\n";
    return rules;
}

Version currentVersion(const Project &project)
{
    std::set<Version> versions;
    for (const Version &version : project.versions())
        versions.insert(version);
    const BenchmarkFile file(project);
    for (const Version &version : file.versions())
        versions.insert(version);
    return versions.empty() ? Version{} : *versions.rbegin();
}

} // namespace core
