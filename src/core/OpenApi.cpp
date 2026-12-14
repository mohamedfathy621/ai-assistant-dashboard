#include "core/OpenApi.h"

#include "core/FullStack.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>

using Json = nlohmann::ordered_json;

namespace core {
namespace {

const char *const kSchema = R"({
"type":"object","additionalProperties":false,"required":["document"],
"properties":{"document":{"type":"string"}}})";

constexpr std::array<const char *, 8> kMethods{"get", "put", "post", "delete", "options", "head", "patch", "trace"};

std::string trimmed(const std::string &text)
{
    const auto first = text.find_first_not_of(" \t\r\n");
    return first == std::string::npos ? "" : text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

std::string upper(std::string text)
{
    for (char &c : text)
        if (c >= 'a' && c <= 'z')
            c = static_cast<char>(c - 'a' + 'A');
    return text;
}

std::string textOf(const Json &object, const char *key)
{
    const auto found = object.find(key);
    return found != object.end() && found->is_string() ? trimmed(found->get<std::string>()) : std::string();
}

// The document's JSON, from a reply that may have wrapped it in a code fence.
std::string withoutFence(std::string text)
{
    text = trimmed(text);
    if (text.starts_with("```")) {
        const auto line = text.find('\n');
        const auto end = text.rfind("```");
        if (line != std::string::npos && end > line)
            text = trimmed(text.substr(line + 1, end - line - 1));
    }
    return text;
}

const Endpoint *find(const OpenApiDoc &doc, const Endpoint &endpoint)
{
    const auto found = std::find_if(doc.endpoints.begin(), doc.endpoints.end(), [&](const Endpoint &other) {
        return other.method == endpoint.method && other.path == endpoint.path;
    });
    return found == doc.endpoints.end() ? nullptr : &*found;
}

} // namespace

OpenApiDoc parseOpenApi(const std::string &text)
{
    Json json;
    try {
        json = Json::parse(text);
    } catch (const Json::exception &) {
        throw OpenApiError("It is not valid JSON.");
    }
    if (!json.is_object())
        throw OpenApiError("It must be a JSON object.");
    OpenApiDoc doc;
    doc.openapi = textOf(json, "openapi");
    if (!doc.openapi.starts_with("3."))
        throw OpenApiError("It must say which OpenAPI 3 version it follows, such as \"openapi\": \"3.1.0\".");
    const auto info = json.find("info");
    if (info == json.end() || !info->is_object())
        throw OpenApiError("It has no \"info\" object.");
    doc.title = textOf(*info, "title");
    doc.version = textOf(*info, "version");
    if (doc.title.empty() || doc.version.empty())
        throw OpenApiError("Its \"info\" needs a \"title\" and a \"version\".");
    const auto paths = json.find("paths");
    if (paths == json.end()) {
        if (json.contains("webhooks") || json.contains("components"))
            return doc; // allowed by OpenAPI 3.1
        throw OpenApiError("It has no \"paths\" object.");
    }
    if (!paths->is_object())
        throw OpenApiError("Its \"paths\" must be an object.");
    for (const auto &[path, item] : paths->items()) {
        if (!path.starts_with("/"))
            throw OpenApiError("The path \"" + path + "\" must start with /.");
        if (!item.is_object())
            throw OpenApiError("The path " + path + " must be an object.");
        for (const char *method : kMethods) {
            const auto operation = item.find(method);
            if (operation == item.end())
                continue;
            if (!operation->is_object())
                throw OpenApiError(upper(method) + " " + path + " must be an object.");
            std::string summary = textOf(*operation, "summary");
            if (summary.empty())
                summary = textOf(*operation, "description").substr(0, textOf(*operation, "description").find('\n'));
            doc.endpoints.push_back({upper(method), path, summary, operation->dump()});
        }
    }
    return doc;
}

std::string formattedJson(const std::string &text)
{
    return Json::parse(text).dump(2) + "\n";
}

std::vector<EndpointChange> endpointChanges(const OpenApiDoc &before, const OpenApiDoc &after)
{
    using Kind = EndpointChange::Kind;
    std::vector<EndpointChange> changes;
    for (const Endpoint &endpoint : before.endpoints) {
        if (!find(after, endpoint))
            changes.push_back({Kind::Removed, endpoint.method, endpoint.path});
    }
    for (const Endpoint &endpoint : after.endpoints) {
        const Endpoint *old = find(before, endpoint);
        if (!old)
            changes.push_back({Kind::Added, endpoint.method, endpoint.path});
        else if (old->operation != endpoint.operation)
            changes.push_back({Kind::Changed, endpoint.method, endpoint.path});
    }
    return changes;
}

std::string describe(const EndpointChange &change)
{
    const std::string name = change.method + " " + change.path;
    switch (change.kind) {
    case EndpointChange::Kind::Added:
        return name + " added";
    case EndpointChange::Kind::Removed:
        return name + " removed";
    case EndpointChange::Kind::Changed:
        break;
    }
    return name + " changed";
}

OpenApiWriter::OpenApiWriter(Agent &agent, Project backend, std::string model)
    : m_agent(agent), m_backend(std::move(backend)), m_model(std::move(model))
{
}

std::string OpenApiWriter::write(const std::string &current, std::stop_token stop)
{
    std::string prompt =
        "The current folder is a backend project. Read and search its files to write the OpenAPI 3.1 document of "
        "its HTTP API as the code defines it now. Do not change, create or delete any files, do not run commands, "
        "and do not read files outside the current folder: only reply.\n\n"
        "Rules:\n"
        "- Cover every endpoint the code defines, with its path and query parameters, request body, responses "
        "with their status codes, and the security it needs.\n"
        "- Give each operation an operationId and a short summary. Put shared data models under "
        "components/schemas and refer to them with $ref.\n"
        "- If the backend's framework can produce OpenAPI itself, such as FastAPI, NestJS or springdoc, follow "
        "what it produces, with its paths and names.\n"
        "- Describe only what the code does, not what it should do. If the backend has no HTTP API, write a "
        "document with an empty \"paths\" object.\n"
        "- \"openapi\" is \"3.1.0\", and \"info\" has the backend's title and version.\n";
    if (const std::string now = trimmed(current); !now.empty())
        prompt += "- The document as it was last written is below. Bring it up to date with the code, and keep what "
                  "still holds as it is.\n\n<current-document>\n" +
                  now + "\n</current-document>\n";
    prompt += "\nReply with document: the whole document as JSON text.\n";

    const AgentReply reply = m_agent.ask(
        {withSharedContext(prompt, m_backend.root(), m_agent.log()), kSchema, "", m_backend.root(), true, m_model},
        stop);
    std::string document;
    try {
        document = withoutFence(Json::parse(reply.json).at("document").get<std::string>());
    } catch (const Json::exception &) {
        throw AgentError("The agent's answer could not be used. Please try again.");
    }
    try {
        parseOpenApi(document);
    } catch (const OpenApiError &error) {
        throw AgentError(std::string("The agent's OpenAPI document could not be used. ") + error.what());
    }
    return formattedJson(document);
}

} // namespace core
