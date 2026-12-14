#pragma once

#include "core/Project.h"

#include <filesystem>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace core {

// Files at a backend's root that agents keep up to date, with a snapshot for
// each version, taken by the app after every update:
//   <backend>/db-schema.json                         the database schema
//   <backend>/openapi.json                           the OpenAPI document
//   <backend>/.ai-dashboard/schema/V-1.0.0.json      their snapshots
//   <backend>/.ai-dashboard/openapi/V-1.0.0.json
// A version's snapshot changes until it is marked done; the next version then
// starts one of its own.

enum class BackendDoc { Schema, OpenApi };

// "db-schema.json" or "openapi.json".
std::string docFileName(BackendDoc doc);
// "schema" or "OpenAPI document", for the user.
std::string docName(BackendDoc doc);
std::filesystem::path docPath(const Project &backend, BackendDoc doc);
std::filesystem::path snapshotPath(const Project &backend, BackendDoc doc, const Version &version);

// Whether the file is there: the schema was written, or OpenAPI started.
bool hasDoc(const Project &backend, BackendDoc doc);
// What is wrong with the text as this file, or nullopt if it can be used.
std::optional<std::string> docProblem(BackendDoc doc, const std::string &text);

// Versions with a snapshot, oldest first.
std::vector<Version> snapshotVersions(const Project &backend, BackendDoc doc);
// nullopt if the version has none, or it cannot be read.
std::optional<std::string> readSnapshot(const Project &backend, BackendDoc doc, const Version &version);
// The latest version before this one with a snapshot, to show what changed.
std::optional<Version> previousSnapshot(const Project &backend, BackendDoc doc, const Version &version);

struct SnapshotResult {
    enum class Outcome {
        NoFile,    // the file is not there
        Invalid,   // it cannot be used; problem says why, and nothing was saved
        Unchanged, // the snapshot holds it already
        Saved,
    };
    Outcome outcome = Outcome::NoFile;
    std::string problem{};
};
// Saves the file as the version's snapshot if it can be used and differs.
// Throws std::runtime_error if it could not be written.
SnapshotResult takeSnapshot(const Project &backend, BackendDoc doc, const Version &version);

// Writes the file and the version's snapshot, and adds the rule to keep it up
// to date to AGENTS.md. With commit, commits these files only, and returns the
// commit's id. Throws std::runtime_error.
std::string saveDoc(const Project &backend, BackendDoc doc, const Version &version, const std::string &text,
                    bool commit, std::stop_token stop);

// The rule in AGENTS.md, and for agents implementing a plan.
std::string docRule(BackendDoc doc);
// The rules for an agent that implements a plan in the backend: the schema's
// always, and OpenAPI's once it was started. Empty for other projects.
std::string docRules(const Project &project);

// The version the backend works on: the latest with instructions or
// benchmarks, or V-0.0.1 for a new project.
Version currentVersion(const Project &project);

} // namespace core
