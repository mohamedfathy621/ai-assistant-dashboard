#pragma once

#include "core/Agent.h"
#include "core/Project.h"

#include <stdexcept>
#include <stop_token>
#include <string>
#include <vector>

namespace core {

// A backend's OpenAPI document, as agents keep it in openapi.json at its root.

struct OpenApiError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// One operation: a method on a path.
struct Endpoint {
    std::string method; // upper case, such as "GET"
    std::string path;
    std::string summary;   // its summary, or else its description's first line
    std::string operation; // the operation's JSON, to tell when it changed

    bool operator==(const Endpoint &) const = default;
};

struct OpenApiDoc {
    std::string openapi; // "3.1.0"
    std::string title;
    std::string version;
    std::vector<Endpoint> endpoints; // by path, then method, as in the file
};

// Throws OpenApiError, saying what is wrong, if the text is not an OpenAPI 3
// document in JSON with "info" and "paths".
OpenApiDoc parseOpenApi(const std::string &text);
// The text with two spaces of indentation, keys in their order.
std::string formattedJson(const std::string &text);

struct EndpointChange {
    enum class Kind { Added, Removed, Changed };
    Kind kind;
    std::string method;
    std::string path;

    bool operator==(const EndpointChange &) const = default;
};
std::vector<EndpointChange> endpointChanges(const OpenApiDoc &before, const OpenApiDoc &after);
// "GET /api/books added"
std::string describe(const EndpointChange &change);

// Asks an agent to read a backend's code and write its OpenAPI 3.1 document,
// or bring the current one up to date. The agent reads the backend's files
// only, and cannot change them or run commands. Saving is left to the caller.
class OpenApiWriter {
public:
    OpenApiWriter(Agent &agent, Project backend, std::string model = {});
    // current: openapi.json as it is now, or empty to write it from scratch.
    // Returns the document, formatted. Throws AgentError.
    std::string write(const std::string &current, std::stop_token stop);

private:
    Agent &m_agent;
    Project m_backend;
    std::string m_model;
};

} // namespace core
