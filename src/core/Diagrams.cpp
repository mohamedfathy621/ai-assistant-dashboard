#include "core/Diagrams.h"

#include "core/FullStack.h"
#include "core/TextFile.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <system_error>

namespace fs = std::filesystem;
using Json = nlohmann::ordered_json;

namespace core {
namespace {

constexpr std::array<const char *, 8> kKindNames{"client",  "frontend", "service", "database",
                                                 "cache",   "queue",    "storage", "external"};

const char *const kSchema = R"({
"type":"object","additionalProperties":false,"required":["nodes","edges"],
"properties":{
"nodes":{"type":"array","items":{
"type":"object","additionalProperties":false,"required":["id","label","kind","group","technology"],
"properties":{"id":{"type":"string"},"label":{"type":"string"},
"kind":{"type":"string","enum":["client","frontend","service","database","cache","queue","storage","external"]},
"group":{"type":"string","enum":["frontend","backend","external"]},"technology":{"type":"string"}}}},
"edges":{"type":"array","items":{
"type":"object","additionalProperties":false,"required":["from","to","label"],
"properties":{"from":{"type":"string"},"to":{"type":"string"},"label":{"type":"string"}}}}}})";

std::string trimmed(const std::string &text)
{
    const auto first = text.find_first_not_of(" \t\r\n");
    return first == std::string::npos ? "" : text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

std::string textOf(const Json &object, const char *key)
{
    const auto found = object.find(key);
    return found != object.end() && found->is_string() ? trimmed(found->get<std::string>()) : std::string();
}

std::string groupOf(const std::string &group)
{
    return group == "frontend" || group == "backend" ? group : std::string("external");
}

// Drops edges to nodes that are not there, and nodes without an id.
Architecture cleaned(Architecture architecture)
{
    std::set<std::string> ids;
    std::erase_if(architecture.nodes, [&](const ArchNode &node) { return node.id.empty() || !ids.insert(node.id).second; });
    std::erase_if(architecture.edges, [&](const ArchEdge &edge) {
        return !ids.contains(edge.from) || !ids.contains(edge.to) || edge.from == edge.to;
    });
    for (ArchNode &node : architecture.nodes) {
        node.group = groupOf(node.group);
        if (node.label.empty())
            node.label = node.id;
    }
    return architecture;
}

// ---- Mermaid ----

// Letters, digits, _ and -, as Mermaid allows in an ERD's names.
std::string mermaidName(const std::string &name, const char *fallback)
{
    std::string result;
    for (const char c : name) {
        const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        result += plain ? c : '_';
    }
    if (result.empty())
        result = fallback;
    if (result.front() >= '0' && result.front() <= '9')
        result = "_" + result;
    return result;
}

std::string mermaidType(const std::string &type)
{
    std::string result;
    for (const char c : type) {
        const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
                           c == '-' || c == '(' || c == ')' || c == '[' || c == ']';
        result += plain ? c : '_';
    }
    if (result.empty())
        return "unknown";
    if (!((result.front() >= 'a' && result.front() <= 'z') || (result.front() >= 'A' && result.front() <= 'Z') ||
          result.front() == '_'))
        result = "_" + result;
    return result;
}

// Text inside a quoted Mermaid label.
std::string mermaidText(const std::string &text)
{
    std::string result;
    for (const char c : text) {
        if (c == '"')
            result += "#quot;";
        else if (c == '<')
            result += "#lt;";
        else if (c == '>')
            result += "#gt;";
        else if (c == '\n' || c == '\r')
            result += ' ';
        else
            result += c;
    }
    return result;
}

std::string nodeId(const std::string &id)
{
    std::string result = "n_";
    for (const char c : id)
        result += ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) ? c : '_';
    return result;
}

// ---- Layout ----

constexpr double kMargin = 30;
constexpr double kPadding = 12;
constexpr double kColumnGap = 90;
constexpr double kRowGap = 30;
constexpr double kGroupGap = 70;
constexpr double kGroupPadding = 20;

double lineHeightOf(const MeasureText &measure)
{
    return std::ceil(std::max(measure("Ag", true).height, measure("Ag", false).height)) + 8;
}

// The longest path to each item from those with nothing before them, ignoring
// cycles. before(i) lists the items that come before i.
std::vector<int> ranksOf(std::size_t count, const std::function<std::vector<std::size_t>(std::size_t)> &before)
{
    std::vector<int> ranks(count, -1);
    std::vector<bool> visiting(count, false);
    std::function<int(std::size_t)> rank = [&](std::size_t i) -> int {
        if (ranks[i] >= 0)
            return ranks[i];
        if (visiting[i])
            return 0; // a cycle
        visiting[i] = true;
        int result = 0;
        for (const std::size_t other : before(i))
            if (other != i)
                result = std::max(result, rank(other) + 1);
        visiting[i] = false;
        return ranks[i] = result;
    };
    for (std::size_t i = 0; i < count; ++i)
        rank(i);
    return ranks;
}

// Places boxes in columns by rank, from x, each column's boxes one below the
// other from y. Returns the right edge and the bottom.
Point placeColumns(std::vector<DrawnBox> &boxes, const std::vector<std::size_t> &which, const std::vector<int> &ranks,
                   double x, double y)
{
    int last = 0;
    for (const std::size_t i : which)
        last = std::max(last, ranks[i]);
    double right = x, bottom = y;
    for (int column = 0; column <= last; ++column) {
        double width = 0, at = y;
        for (const std::size_t i : which) {
            if (ranks[i] != column)
                continue;
            boxes[i].x = x;
            boxes[i].y = at;
            at += boxes[i].height + kRowGap;
            width = std::max(width, boxes[i].width);
        }
        if (width == 0)
            continue;
        bottom = std::max(bottom, at - kRowGap);
        right = x + width;
        x += width + kColumnGap;
    }
    return {right, bottom};
}

// Where the line from the box's centre toward the point leaves the box.
Point border(const DrawnBox &box, Point toward)
{
    const Point centre{box.x + box.width / 2, box.y + box.height / 2};
    const double dx = toward.x - centre.x, dy = toward.y - centre.y;
    if (dx == 0 && dy == 0)
        return centre;
    const double sx = dx == 0 ? 1e18 : (box.width / 2) / std::abs(dx);
    const double sy = dy == 0 ? 1e18 : (box.height / 2) / std::abs(dy);
    const double s = std::min(sx, sy);
    return {centre.x + dx * s, centre.y + dy * s};
}

DrawnBox::Style styleOf(ArchNode::Kind kind)
{
    using Kind = ArchNode::Kind;
    using Style = DrawnBox::Style;
    switch (kind) {
    case Kind::Client:
        return Style::Client;
    case Kind::Frontend:
        return Style::Frontend;
    case Kind::Database:
        return Style::Database;
    case Kind::Cache:
        return Style::Cache;
    case Kind::Queue:
        return Style::Queue;
    case Kind::Storage:
        return Style::Storage;
    case Kind::External:
        return Style::External;
    case Kind::Service:
        break;
    }
    return Style::Service;
}

void addTitle(Drawing &drawing, const std::string &title, const MeasureText &measure)
{
    drawing.title = title;
    drawing.titleHeight = title.empty() ? 0 : std::ceil(measure(title, true).height) + 16;
}

} // namespace

std::string kindName(ArchNode::Kind kind)
{
    return kKindNames.at(static_cast<std::size_t>(kind));
}

ArchNode::Kind kindNamed(const std::string &name)
{
    for (std::size_t i = 0; i < kKindNames.size(); ++i)
        if (name == kKindNames[i])
            return static_cast<ArchNode::Kind>(i);
    return ArchNode::Kind::Service;
}

Architecture parseArchitecture(const std::string &text)
{
    Json json;
    try {
        json = Json::parse(text);
    } catch (const Json::exception &) {
        throw std::runtime_error("The architecture is not valid JSON.");
    }
    if (!json.is_object() || !json.contains("nodes") || !json.at("nodes").is_array())
        throw std::runtime_error("The architecture has no \"nodes\" list.");
    Architecture architecture;
    for (const Json &item : json.at("nodes")) {
        if (item.is_object())
            architecture.nodes.push_back({textOf(item, "id"), textOf(item, "label"), kindNamed(textOf(item, "kind")),
                                          textOf(item, "group"), textOf(item, "technology")});
    }
    if (const auto edges = json.find("edges"); edges != json.end() && edges->is_array()) {
        for (const Json &item : *edges) {
            if (item.is_object())
                architecture.edges.push_back({textOf(item, "from"), textOf(item, "to"), textOf(item, "label")});
        }
    }
    return cleaned(std::move(architecture));
}

std::string architectureText(const Architecture &architecture)
{
    Json nodes = Json::array(), edges = Json::array();
    for (const ArchNode &node : architecture.nodes)
        nodes.push_back(Json{{"id", node.id},
                             {"label", node.label},
                             {"kind", kindName(node.kind)},
                             {"group", node.group},
                             {"technology", node.technology}});
    for (const ArchEdge &edge : architecture.edges)
        edges.push_back(Json{{"from", edge.from}, {"to", edge.to}, {"label", edge.label}});
    return Json{{"nodes", std::move(nodes)}, {"edges", std::move(edges)}}.dump(2) + "\n";
}

std::optional<fs::path> fullStackRoot(const Project &project)
{
    if (fullStackOf(project))
        return project.root();
    const auto part = partOf(project);
    if (!part)
        return std::nullopt;
    const Project parent(project.root().parent_path());
    const auto stack = fullStackOf(parent);
    if (!stack)
        return std::nullopt;
    const fs::path folder = project.root().filename();
    if (folder != fs::path(part->part == Part::Frontend ? stack->frontend : stack->backend))
        return std::nullopt;
    return parent.root();
}

fs::path architectureFile(const fs::path &root)
{
    return root / ".ai-dashboard" / "architecture.json";
}

std::optional<SavedArchitecture> loadArchitecture(const fs::path &root)
{
    std::error_code ec;
    if (!fs::is_regular_file(architectureFile(root), ec))
        return std::nullopt;
    try {
        const Json json = Json::parse(readTextFile(architectureFile(root)));
        SavedArchitecture saved{parseArchitecture(json.at("architecture").dump()), {}};
        saved.when = std::chrono::system_clock::time_point(std::chrono::seconds(json.at("updated").get<long long>()));
        return saved;
    } catch (const std::exception &) {
        return std::nullopt;
    }
}

void saveArchitecture(const fs::path &root, const Architecture &architecture)
{
    const auto now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch());
    Json json = Json::object();
    json["updated"] = now.count();
    json["architecture"] = Json::parse(architectureText(architecture));
    writeTextFile(architectureFile(root), json.dump(2) + "\n");
}

ArchitectureReader::ArchitectureReader(Agent &agent, fs::path root, std::string model)
    : m_agent(agent), m_root(std::move(root)), m_model(std::move(model))
{
}

Architecture ArchitectureReader::read(std::stop_token stop)
{
    const auto stack = fullStackOf(Project(m_root));
    if (!stack)
        throw std::runtime_error("This folder is not a full stack project.");
    std::string prompt =
        "The current folder is the root of the full stack project \"" + stack->title + "\": its frontend is in " +
        stack->frontend + "/ and its backend in " + stack->backend +
        "/. Read and search both parts' files to describe the architecture of the whole project. Do not change, "
        "create or delete any files, and do not run commands: only reply.\n\n"
        "Rules:\n"
        "- nodes: the project's components, as the code shows them: the clients users use, such as a browser or a "
        "mobile app; the frontend apps; the backend's services and workers; its databases, caches, queues and file "
        "storage; and the external services the code calls, such as payments, email or sign-in.\n"
        "- id: short and unique, in lower case letters, digits and hyphens. label: a short name for people.\n"
        "- kind: what the component is. group: \"frontend\" or \"backend\" for what each part runs, and "
        "\"external\" for clients and for services outside the project.\n"
        "- technology: its framework or engine, with the version where the files say it, or empty.\n"
        "- edges: which component calls or uses which, from the caller to the called, with a short label saying "
        "how, such as \"REST /api\", \"SQL\" or \"SMTP\".\n"
        "- Between 2 and 20 nodes. Describe only what the code shows, not what it should have.\n"
        "\nReply with nodes and edges.\n";

    const AgentReply reply =
        m_agent.ask({withSharedContext(prompt, m_root, m_agent.log()), kSchema, "", m_root, true, m_model}, stop);
    Architecture architecture;
    try {
        architecture = parseArchitecture(reply.json);
    } catch (const std::exception &) {
        throw AgentError("The agent's answer could not be used. Please try again.");
    }
    if (architecture.nodes.empty())
        throw AgentError("The agent described no components. Please try again.");
    return architecture;
}

std::string erdMermaid(const DbSchema &schema)
{
    std::string text = "erDiagram\n";
    std::set<std::string> names;
    for (const Table &table : schema.tables)
        names.insert(table.name);
    for (const Table &table : schema.tables) {
        text += "    " + mermaidName(table.name, "table") + " {\n";
        for (const Column &column : table.columns) {
            std::string keys;
            if (column.primaryKey)
                keys += "PK";
            if (column.references)
                keys += std::string(keys.empty() ? "" : ", ") + "FK";
            if (column.unique && !column.primaryKey)
                keys += std::string(keys.empty() ? "" : ", ") + "UK";
            text += "        " + mermaidType(column.type) + " " + mermaidName(column.name, "column") +
                    (keys.empty() ? "" : " " + keys) + "\n";
        }
        text += "    }\n";
    }
    for (const Table &table : schema.tables) {
        for (const Column &column : table.columns) {
            if (!column.references || !names.contains(column.references->table))
                continue;
            const std::string parentSide = column.nullable ? "|o" : "||";
            const std::string childSide = column.unique ? "o|" : "o{";
            text += "    " + mermaidName(column.references->table, "table") + " " + parentSide + "--" + childSide +
                    " " + mermaidName(table.name, "table") + " : \"" + mermaidText(column.name) + "\"\n";
        }
    }
    return text;
}

std::string architectureMermaid(const Architecture &architecture)
{
    const auto shape = [](const ArchNode &node) {
        std::string label = mermaidText(node.label);
        if (!node.technology.empty())
            label += "<br/><small>" + mermaidText(node.technology) + "</small>";
        const std::string id = nodeId(node.id);
        switch (node.kind) {
        case ArchNode::Kind::Client:
            return id + "([\"" + label + "\"])";
        case ArchNode::Kind::Database:
        case ArchNode::Kind::Cache:
        case ArchNode::Kind::Storage:
            return id + "[(\"" + label + "\")]";
        case ArchNode::Kind::Queue:
            return id + "[/\"" + label + "\"/]";
        case ArchNode::Kind::External:
            return id + "{{\"" + label + "\"}}";
        case ArchNode::Kind::Frontend:
        case ArchNode::Kind::Service:
            break;
        }
        return id + "[\"" + label + "\"]";
    };
    std::string text = "flowchart LR\n";
    for (const char *group : {"frontend", "backend", "external"}) {
        std::string nodes;
        for (const ArchNode &node : architecture.nodes)
            if (groupOf(node.group) == group)
                nodes += "        " + shape(node) + "\n";
        if (nodes.empty())
            continue;
        const std::string title = group == std::string("frontend") ? "Frontend"
                                  : group == std::string("backend") ? "Backend"
                                                                     : "External";
        text += "    subgraph " + std::string(group) + "[\"" + title + "\"]\n" + nodes + "    end\n";
    }
    for (const ArchEdge &edge : architecture.edges) {
        text += "    " + nodeId(edge.from) + " -->";
        if (!edge.label.empty())
            text += "|\"" + mermaidText(edge.label) + "\"|";
        text += " " + nodeId(edge.to) + "\n";
    }
    return text;
}

std::string mermaidMarkdown(const std::string &title, const std::string &mermaid)
{
    std::string text = mermaid;
    while (!text.empty() && text.back() == '\n')
        text.pop_back();
    return "# " + title + "\n\n```mermaid\n" + text + "\n```\n";
}

Drawing erdDrawing(const DbSchema &schema, const std::string &title, const MeasureText &measure)
{
    Drawing drawing;
    addTitle(drawing, title, measure);
    const double lineHeight = lineHeightOf(measure);
    const auto indexOf = [&](const std::string &name) -> std::optional<std::size_t> {
        for (std::size_t i = 0; i < schema.tables.size(); ++i)
            if (schema.tables[i].name == name)
                return i;
        return std::nullopt;
    };

    for (const Table &table : schema.tables) {
        DrawnBox box;
        box.style = DrawnBox::Style::Table;
        box.title = table.name;
        box.lineHeight = lineHeight;
        double width = measure(table.name, true).width;
        for (const Column &column : table.columns) {
            std::string keys;
            if (column.primaryKey)
                keys += " PK";
            if (column.references)
                keys += " FK";
            if (column.unique && !column.primaryKey)
                keys += " UK";
            const std::string line = column.name + "  " + (column.type.empty() ? "?" : column.type) + keys;
            width = std::max(width, measure(line, false).width);
            box.lines.push_back(line);
        }
        box.width = std::ceil(width) + 2 * kPadding;
        box.height = lineHeight * static_cast<double>(1 + box.lines.size()) + 6;
        drawing.boxes.push_back(std::move(box));
    }
    // A table goes to the right of the tables it references.
    const std::vector<int> ranks = ranksOf(schema.tables.size(), [&](std::size_t i) {
        std::vector<std::size_t> parents;
        for (const Column &column : schema.tables[i].columns)
            if (column.references)
                if (const auto parent = indexOf(column.references->table))
                    parents.push_back(*parent);
        return parents;
    });
    std::vector<std::size_t> all(schema.tables.size());
    for (std::size_t i = 0; i < all.size(); ++i)
        all[i] = i;
    const double top = kMargin + drawing.titleHeight;
    const Point end = placeColumns(drawing.boxes, all, ranks, kMargin, top);
    drawing.width = std::max(end.x + kMargin, measure(title, true).width + 2 * kMargin);
    drawing.height = std::max(end.y, top) + kMargin;

    // The lines, from the referenced column to the referencing one.
    std::map<double, int> loops; // per right edge, how many loops are there already
    for (std::size_t i = 0; i < schema.tables.size(); ++i) {
        const Table &table = schema.tables[i];
        for (std::size_t row = 0; row < table.columns.size(); ++row) {
            const Column &column = table.columns[row];
            if (!column.references)
                continue;
            const auto parentIndex = indexOf(column.references->table);
            if (!parentIndex)
                continue;
            const DrawnBox &child = drawing.boxes[i];
            const DrawnBox &parent = drawing.boxes[*parentIndex];
            const Table &parentTable = schema.tables[*parentIndex];
            std::size_t target = 0;
            bool found = false;
            for (std::size_t r = 0; r < parentTable.columns.size(); ++r)
                if (parentTable.columns[r].name == column.references->column) {
                    target = r;
                    found = true;
                }
            const double childY = child.y + lineHeight * static_cast<double>(row + 1) + lineHeight / 2;
            const double parentY = found ? parent.y + lineHeight * static_cast<double>(target + 1) + lineHeight / 2
                                         : parent.y + lineHeight / 2;
            DrawnLine line;
            line.label = column.name;
            line.start = DrawnLine::End::One;
            line.end = DrawnLine::End::Many;
            if (parent.x + parent.width < child.x) {
                const double from = parent.x + parent.width;
                const double middle = from + kColumnGap / 2;
                line.points = {{from, parentY}, {middle, parentY}, {middle, childY}, {child.x, childY}};
                line.labelAt = {middle, (parentY + childY) / 2};
            } else {
                // In the same column, or itself: a loop on the right.
                const double right = std::max(parent.x + parent.width, child.x + child.width);
                const double out = right + 16 + 10 * loops[right]++;
                line.points = {{parent.x + parent.width, parentY}, {out, parentY}, {out, childY},
                               {child.x + child.width, childY}};
                line.labelAt = {out, (parentY + childY) / 2};
                drawing.width = std::max(drawing.width, out + measure(column.name, false).width + kMargin);
            }
            drawing.lines.push_back(std::move(line));
        }
    }
    return drawing;
}

Drawing architectureDrawing(const Architecture &architecture, const std::string &title, const MeasureText &measure)
{
    Drawing drawing;
    addTitle(drawing, title, measure);
    const double lineHeight = lineHeightOf(measure);
    const auto &nodes = architecture.nodes;
    std::map<std::string, std::size_t> index;
    for (std::size_t i = 0; i < nodes.size(); ++i)
        index[nodes[i].id] = i;

    for (const ArchNode &node : nodes) {
        DrawnBox box;
        box.style = styleOf(node.kind);
        box.title = node.label;
        box.lineHeight = lineHeight;
        double width = measure(node.label, true).width;
        if (!node.technology.empty()) {
            box.lines.push_back(node.technology);
            width = std::max(width, measure(node.technology, false).width);
        }
        box.width = std::max(std::ceil(width) + 2 * kPadding + 8, 120.0);
        box.height = lineHeight * static_cast<double>(1 + box.lines.size()) + 18;
        drawing.boxes.push_back(std::move(box));
    }

    // Groups left to right: users, the frontend, the backend, then the rest.
    const auto groupKey = [&](const ArchNode &node) {
        return node.kind == ArchNode::Kind::Client ? std::string("users") : groupOf(node.group);
    };
    // Within a group, each node goes to the right of the nodes that call it.
    const std::vector<int> ranks = ranksOf(nodes.size(), [&](std::size_t i) {
        std::vector<std::size_t> callers;
        for (const ArchEdge &edge : architecture.edges)
            if (edge.to == nodes[i].id && groupKey(nodes[index.at(edge.from)]) == groupKey(nodes[i]))
                callers.push_back(index.at(edge.from));
        return callers;
    });
    const double groupTitle = std::ceil(measure("Ag", true).height) + 10;
    double x = kMargin, bottom = kMargin + drawing.titleHeight;
    const double top = kMargin + drawing.titleHeight;
    for (const auto &[key, name] : std::array<std::pair<const char *, const char *>, 4>{
             {{"users", "Users"}, {"frontend", "Frontend"}, {"backend", "Backend"}, {"external", "External"}}}) {
        std::vector<std::size_t> members;
        for (std::size_t i = 0; i < nodes.size(); ++i)
            if (groupKey(nodes[i]) == key)
                members.push_back(i);
        if (members.empty())
            continue;
        const double inner = x + kGroupPadding;
        const Point end = placeColumns(drawing.boxes, members, ranks, inner, top + groupTitle + kGroupPadding);
        const double width = std::max(end.x + kGroupPadding - x, measure(name, true).width + 2 * kGroupPadding);
        drawing.groups.push_back({x, top, width, end.y + kGroupPadding - top, name});
        bottom = std::max(bottom, end.y + kGroupPadding);
        x += width + kGroupGap;
    }
    drawing.width = std::max(x - kGroupGap + kMargin, measure(title, true).width + 2 * kMargin);
    drawing.height = bottom + kMargin;

    for (const ArchEdge &edge : architecture.edges) {
        const DrawnBox &from = drawing.boxes[index.at(edge.from)];
        const DrawnBox &to = drawing.boxes[index.at(edge.to)];
        const Point fromCentre{from.x + from.width / 2, from.y + from.height / 2};
        const Point toCentre{to.x + to.width / 2, to.y + to.height / 2};
        DrawnLine line;
        line.points = {border(from, toCentre), border(to, fromCentre)};
        line.label = edge.label;
        line.labelAt = {(line.points[0].x + line.points[1].x) / 2, (line.points[0].y + line.points[1].y) / 2};
        line.end = DrawnLine::End::Arrow;
        line.dashed = to.style == DrawnBox::Style::External;
        drawing.lines.push_back(std::move(line));
    }
    return drawing;
}

} // namespace core
