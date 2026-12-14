#pragma once

#include "core/Agent.h"
#include "core/Project.h"
#include "core/Schema.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace core {

// Diagrams of a full stack project: the ERD of the backend's schema, made by
// the app alone, and the architecture of the whole project, which the agent
// describes. Each can be written as Mermaid in a Markdown file, or laid out
// as a Drawing for the UI to draw as an image.

// ---- The architecture ----

struct ArchNode {
    enum class Kind { Client, Frontend, Service, Database, Cache, Queue, Storage, External };
    std::string id;
    std::string label;
    Kind kind = Kind::Service;
    std::string group;      // "frontend", "backend" or "external"
    std::string technology; // such as "Flask" or "PostgreSQL 16", or empty

    bool operator==(const ArchNode &) const = default;
};

struct ArchEdge {
    std::string from;
    std::string to;
    std::string label; // such as "REST /api" or "SQL"

    bool operator==(const ArchEdge &) const = default;
};

struct Architecture {
    std::vector<ArchNode> nodes;
    std::vector<ArchEdge> edges;

    bool operator==(const Architecture &) const = default;
};

// "client", "frontend", ... as the file has them; unknown kinds are services.
std::string kindName(ArchNode::Kind kind);
ArchNode::Kind kindNamed(const std::string &name);

// Throws std::runtime_error if the text is not an architecture. Edges to
// nodes that are not there are left out.
Architecture parseArchitecture(const std::string &text);
std::string architectureText(const Architecture &architecture);

// The root of the full stack project the folder is, or is a part of; nullopt
// if it is neither, or the root is not where the part says.
std::optional<std::filesystem::path> fullStackRoot(const Project &project);
// <root>/.ai-dashboard/architecture.json: the last description, so that it can
// be drawn again without the agent.
std::filesystem::path architectureFile(const std::filesystem::path &root);
struct SavedArchitecture {
    Architecture architecture;
    std::chrono::system_clock::time_point when;
};
std::optional<SavedArchitecture> loadArchitecture(const std::filesystem::path &root);
void saveArchitecture(const std::filesystem::path &root, const Architecture &architecture);

// Asks an agent to read both parts of a full stack project and describe its
// architecture. It works in the root, reads only, and runs no commands.
class ArchitectureReader {
public:
    ArchitectureReader(Agent &agent, std::filesystem::path root, std::string model = {});
    // Throws AgentError.
    Architecture read(std::stop_token stop);

private:
    Agent &m_agent;
    std::filesystem::path m_root;
    std::string m_model;
};

// ---- Mermaid ----

// The diagram's Mermaid code, without a code fence.
std::string erdMermaid(const DbSchema &schema);
std::string architectureMermaid(const Architecture &architecture);
// A Markdown file with a title and the diagram in a mermaid code block.
std::string mermaidMarkdown(const std::string &title, const std::string &mermaid);

// ---- Drawings, for images ----

struct Point {
    double x = 0;
    double y = 0;
};
struct Size {
    double width = 0;
    double height = 0;
};
// How big a line of text is when drawn, in pixels.
using MeasureText = std::function<Size(const std::string &text, bool bold)>;

struct DrawnBox {
    enum class Style { Table, Client, Frontend, Service, Database, Cache, Queue, Storage, External };
    double x = 0, y = 0, width = 0, height = 0;
    Style style = Style::Table;
    std::string title;
    std::vector<std::string> lines{}; // below the title: columns, or the technology
    double lineHeight = 0;            // of the title and of each line
};

struct DrawnLine {
    enum class End { None, Arrow, One, Many };
    std::vector<Point> points; // from the start to the end
    std::string label{};
    Point labelAt{};
    End start = End::None;
    End end = End::None;
    bool dashed = false;
};

struct DrawnGroup {
    double x = 0, y = 0, width = 0, height = 0;
    std::string title;
};

struct Drawing {
    double width = 0;
    double height = 0;
    std::string title;
    double titleHeight = 0;
    std::vector<DrawnGroup> groups{};
    std::vector<DrawnBox> boxes{};
    std::vector<DrawnLine> lines{};
};

// Tables placed in columns, each to the right of the tables it references,
// with a line from each reference to the column it points to.
Drawing erdDrawing(const DbSchema &schema, const std::string &title, const MeasureText &measure);
// Nodes in their groups, left to right as the connections go.
Drawing architectureDrawing(const Architecture &architecture, const std::string &title, const MeasureText &measure);

} // namespace core
