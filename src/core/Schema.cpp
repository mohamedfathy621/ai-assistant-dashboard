#include "core/Schema.h"

#include "core/FullStack.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <map>
#include <set>

using Json = nlohmann::json;

namespace core {
namespace {

// What the agent replies. Every field is required, so a column with no
// reference has empty strings there.
const char *const kSchema = R"({
"type":"object","additionalProperties":false,"required":["database","tables"],
"properties":{
"database":{"type":"string"},
"tables":{"type":"array","items":{
"type":"object","additionalProperties":false,"required":["name","columns"],
"properties":{"name":{"type":"string"},"columns":{"type":"array","items":{
"type":"object","additionalProperties":false,
"required":["name","type","primaryKey","nullable","unique","default","referencesTable","referencesColumn"],
"properties":{"name":{"type":"string"},"type":{"type":"string"},"primaryKey":{"type":"boolean"},
"nullable":{"type":"boolean"},"unique":{"type":"boolean"},"default":{"type":"string"},
"referencesTable":{"type":"string"},"referencesColumn":{"type":"string"}}}}}}}}})";

std::string trimmed(const std::string &text)
{
    const auto first = text.find_first_not_of(" \t\r\n");
    return first == std::string::npos ? "" : text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

std::string stringOf(const Json &object, const char *key, const std::string &where)
{
    const auto found = object.find(key);
    if (found == object.end() || found->is_null())
        return {};
    if (found->is_string())
        return trimmed(found->get<std::string>());
    if (found->is_number() || found->is_boolean())
        return found->dump();
    throw SchemaError(where + ": \"" + key + "\" must be text.");
}

bool flagOf(const Json &object, const char *key, bool fallback, const std::string &where)
{
    const auto found = object.find(key);
    if (found == object.end() || found->is_null())
        return fallback;
    if (!found->is_boolean())
        throw SchemaError(where + ": \"" + key + "\" must be true or false.");
    return found->get<bool>();
}

const Table *tableNamed(const DbSchema &schema, const std::string &name)
{
    const auto found = std::find_if(schema.tables.begin(), schema.tables.end(),
                                    [&](const Table &table) { return table.name == name; });
    return found == schema.tables.end() ? nullptr : &*found;
}

const Column *columnNamed(const Table &table, const std::string &name)
{
    const auto found = std::find_if(table.columns.begin(), table.columns.end(),
                                    [&](const Column &column) { return column.name == name; });
    return found == table.columns.end() ? nullptr : &*found;
}

std::string referenceText(const std::optional<ColumnRef> &reference)
{
    return reference ? reference->table + "." + reference->column : std::string("nothing");
}

} // namespace

DbSchema parseSchema(const std::string &text)
{
    Json json;
    try {
        json = Json::parse(text);
    } catch (const Json::exception &) {
        throw SchemaError("It is not valid JSON.");
    }
    if (!json.is_object())
        throw SchemaError("It must be a JSON object with \"tables\".");
    DbSchema schema;
    schema.database = stringOf(json, "database", "The schema");
    const auto tables = json.find("tables");
    if (tables == json.end() || !tables->is_array())
        throw SchemaError("It has no \"tables\" list.");
    std::set<std::string> tableNames;
    for (const Json &item : *tables) {
        if (!item.is_object())
            throw SchemaError("Each table must be an object.");
        Table table{stringOf(item, "name", "A table")};
        if (table.name.empty())
            throw SchemaError("A table has no name.");
        const std::string where = "Table " + table.name;
        if (!tableNames.insert(table.name).second)
            throw SchemaError(where + " is there twice.");
        const auto columns = item.find("columns");
        if (columns != item.end() && !columns->is_null()) {
            if (!columns->is_array())
                throw SchemaError(where + ": \"columns\" must be a list.");
            std::set<std::string> columnNames;
            for (const Json &entry : *columns) {
                if (!entry.is_object())
                    throw SchemaError(where + ": each column must be an object.");
                Column column{stringOf(entry, "name", where), ""};
                if (column.name.empty())
                    throw SchemaError(where + " has a column with no name.");
                const std::string at = "Column " + table.name + "." + column.name;
                if (!columnNames.insert(column.name).second)
                    throw SchemaError(at + " is there twice.");
                column.type = stringOf(entry, "type", at);
                column.primaryKey = flagOf(entry, "primaryKey", false, at);
                column.nullable = flagOf(entry, "nullable", !column.primaryKey, at);
                column.unique = flagOf(entry, "unique", false, at);
                column.defaultValue = stringOf(entry, "default", at);
                const auto references = entry.find("references");
                if (references != entry.end() && !references->is_null()) {
                    if (!references->is_object())
                        throw SchemaError(at + ": \"references\" must be an object with \"table\" and \"column\".");
                    ColumnRef reference{stringOf(*references, "table", at), stringOf(*references, "column", at)};
                    if (reference.table.empty())
                        throw SchemaError(at + " references no table.");
                    column.references = reference;
                }
                table.columns.push_back(std::move(column));
            }
        }
        schema.tables.push_back(std::move(table));
    }
    return schema;
}

std::string schemaText(const DbSchema &schema)
{
    using Ordered = nlohmann::ordered_json;
    Ordered tables = Ordered::array();
    for (const Table &table : schema.tables) {
        Ordered columns = Ordered::array();
        for (const Column &column : table.columns) {
            Ordered item = Ordered::object();
            item["name"] = column.name;
            item["type"] = column.type;
            item["primaryKey"] = column.primaryKey;
            item["nullable"] = column.nullable;
            item["unique"] = column.unique;
            if (!column.defaultValue.empty())
                item["default"] = column.defaultValue;
            if (column.references)
                item["references"] = Ordered{{"table", column.references->table}, {"column", column.references->column}};
            columns.push_back(std::move(item));
        }
        tables.push_back(Ordered{{"name", table.name}, {"columns", std::move(columns)}});
    }
    return Ordered{{"database", schema.database}, {"tables", std::move(tables)}}.dump(2) + "\n";
}

std::vector<std::string> schemaProblems(const DbSchema &schema)
{
    std::vector<std::string> problems;
    for (const Table &table : schema.tables) {
        for (const Column &column : table.columns) {
            if (!column.references)
                continue;
            const std::string at = "Column " + table.name + "." + column.name + " references ";
            const Table *target = tableNamed(schema, column.references->table);
            if (!target)
                problems.push_back(at + "the table " + column.references->table + ", which is not in the schema.");
            else if (!column.references->column.empty() && !columnNamed(*target, column.references->column))
                problems.push_back(at + referenceText(column.references) + ", which is not in the schema.");
        }
    }
    return problems;
}

std::vector<SchemaChange> schemaChanges(const DbSchema &before, const DbSchema &after)
{
    using Kind = SchemaChange::Kind;
    std::vector<SchemaChange> changes;
    for (const Table &table : before.tables) {
        if (!tableNamed(after, table.name))
            changes.push_back({Kind::TableRemoved, table.name});
    }
    for (const Table &table : after.tables) {
        const Table *old = tableNamed(before, table.name);
        if (!old) {
            changes.push_back({Kind::TableAdded, table.name});
            continue;
        }
        for (const Column &column : old->columns) {
            if (!columnNamed(table, column.name))
                changes.push_back({Kind::ColumnRemoved, table.name, column.name});
        }
        for (const Column &column : table.columns) {
            const Column *was = columnNamed(*old, column.name);
            if (!was) {
                changes.push_back({Kind::ColumnAdded, table.name, column.name});
                continue;
            }
            std::vector<std::string> parts;
            if (was->type != column.type)
                parts.push_back("type " + (was->type.empty() ? "none" : was->type) + " to " +
                                (column.type.empty() ? "none" : column.type));
            if (was->primaryKey != column.primaryKey)
                parts.push_back(column.primaryKey ? "now the primary key" : "no longer the primary key");
            if (was->nullable != column.nullable)
                parts.push_back(column.nullable ? "now nullable" : "now not null");
            if (was->unique != column.unique)
                parts.push_back(column.unique ? "now unique" : "no longer unique");
            if (was->defaultValue != column.defaultValue)
                parts.push_back("default " + (was->defaultValue.empty() ? "none" : was->defaultValue) + " to " +
                                (column.defaultValue.empty() ? "none" : column.defaultValue));
            if (was->references != column.references)
                parts.push_back("references " + referenceText(was->references) + " to " +
                                referenceText(column.references));
            if (parts.empty())
                continue;
            std::string detail;
            for (const std::string &part : parts)
                detail += (detail.empty() ? "" : ", ") + part;
            changes.push_back({Kind::ColumnChanged, table.name, column.name, detail});
        }
    }
    return changes;
}

std::string describe(const SchemaChange &change)
{
    using Kind = SchemaChange::Kind;
    switch (change.kind) {
    case Kind::TableAdded:
        return "Table " + change.table + " added";
    case Kind::TableRemoved:
        return "Table " + change.table + " removed";
    case Kind::ColumnAdded:
        return "Column " + change.table + "." + change.column + " added";
    case Kind::ColumnRemoved:
        return "Column " + change.table + "." + change.column + " removed";
    case Kind::ColumnChanged:
        break;
    }
    return "Column " + change.table + "." + change.column + ": " + change.detail;
}

std::string describe(const Column &column)
{
    std::string text = column.type.empty() ? "no type" : column.type;
    if (column.primaryKey)
        text += ", primary key";
    if (!column.nullable)
        text += ", not null";
    if (column.unique)
        text += ", unique";
    if (!column.defaultValue.empty())
        text += ", default " + column.defaultValue;
    if (column.references)
        text += ", references " + referenceText(column.references);
    return text;
}

SchemaReader::SchemaReader(Agent &agent, Project backend, std::string model)
    : m_agent(agent), m_backend(std::move(backend)), m_model(std::move(model))
{
}

DbSchema SchemaReader::read(const std::optional<DbSchema> &current, std::stop_token stop)
{
    std::string prompt =
        "The current folder is a backend project. Read and search its files to describe its database schema as "
        "the code defines it now: its models, migrations, SQL files and ORM definitions. Do not change, create or "
        "delete any files, do not run commands, and do not read files outside the current folder: only reply.\n\n"
        "Rules:\n"
        "- database: the database engine the backend uses, such as \"PostgreSQL\" or \"SQLite\", or empty if it "
        "uses none.\n"
        "- tables: every table, or collection for a document database, with every column or field: its name as "
        "the database knows it, its type, and whether it is the primary key (or part of it), nullable and "
        "unique.\n"
        "- default: the column's default as the code writes it, or empty.\n"
        "- referencesTable and referencesColumn: the table and column a foreign key points to, or both empty.\n"
        "- If the backend has no database, reply with an empty database and no tables.\n"
        "- Describe only what the code defines, not what it should define.\n";
    if (current && !current->tables.empty())
        prompt += "- The schema as it was last written is below. Keep its table and column order where they still "
                  "hold, and add new ones after.\n\n<current-schema>\n" +
                  schemaText(*current) + "</current-schema>\n";
    prompt += "\nReply with database and tables.\n";

    const AgentReply reply = m_agent.ask(
        {withSharedContext(prompt, m_backend.root(), m_agent.log()), kSchema, "", m_backend.root(), true, m_model},
        stop);
    DbSchema schema;
    try {
        const Json json = Json::parse(reply.json);
        schema.database = trimmed(json.at("database").get<std::string>());
        for (const Json &item : json.at("tables")) {
            Table table{trimmed(item.at("name").get<std::string>())};
            for (const Json &entry : item.at("columns")) {
                Column column{trimmed(entry.at("name").get<std::string>()), trimmed(entry.at("type").get<std::string>())};
                column.primaryKey = entry.at("primaryKey").get<bool>();
                column.nullable = entry.at("nullable").get<bool>();
                column.unique = entry.at("unique").get<bool>();
                column.defaultValue = trimmed(entry.at("default").get<std::string>());
                const std::string target = trimmed(entry.at("referencesTable").get<std::string>());
                if (!target.empty())
                    column.references = ColumnRef{target, trimmed(entry.at("referencesColumn").get<std::string>())};
                table.columns.push_back(std::move(column));
            }
            table.columns.erase(std::remove_if(table.columns.begin(), table.columns.end(),
                                               [](const Column &column) { return column.name.empty(); }),
                                table.columns.end());
            schema.tables.push_back(std::move(table));
        }
    } catch (const Json::exception &) {
        throw AgentError("The agent's answer could not be used. Please try again.");
    }
    std::erase_if(schema.tables, [](const Table &table) { return table.name.empty(); });
    // Checked as the file will be, so that what is saved can be read again.
    try {
        return parseSchema(schemaText(schema));
    } catch (const SchemaError &error) {
        throw AgentError(std::string("The agent's schema could not be used. ") + error.what());
    }
}

} // namespace core
