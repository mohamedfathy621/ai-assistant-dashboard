#pragma once

#include "core/Agent.h"
#include "core/Project.h"

#include <optional>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <vector>

namespace core {

// A backend's database schema, as agents keep it in db-schema.json at its
// root: the tables, their columns and the references between them.
//
//   {
//     "database": "SQLite",
//     "tables": [
//       { "name": "books", "columns": [
//         { "name": "id", "type": "INTEGER", "primaryKey": true, "nullable": false },
//         { "name": "author_id", "type": "INTEGER",
//           "references": { "table": "authors", "column": "id" } } ] } ]
//   }
//
// Only "name" is required for a table and a column; the rest have defaults.

struct ColumnRef {
    std::string table;
    std::string column;

    bool operator==(const ColumnRef &) const = default;
};

struct Column {
    std::string name;
    std::string type{};
    bool primaryKey = false;
    bool nullable = true;
    bool unique = false;
    std::string defaultValue{}; // as the code writes it, or empty
    std::optional<ColumnRef> references{};

    bool operator==(const Column &) const = default;
};

struct Table {
    std::string name;
    std::vector<Column> columns{};

    bool operator==(const Table &) const = default;
};

struct DbSchema {
    std::string database; // the engine, such as "PostgreSQL"; empty if none
    std::vector<Table> tables{};

    bool operator==(const DbSchema &) const = default;
};

struct SchemaError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Throws SchemaError, saying what is wrong, if the text is not a schema.
DbSchema parseSchema(const std::string &text);
// The schema as db-schema.json holds it.
std::string schemaText(const DbSchema &schema);
// References to tables or columns that are not in the schema, one line each.
std::vector<std::string> schemaProblems(const DbSchema &schema);

// What changed from one version's schema to the next.
struct SchemaChange {
    enum class Kind { TableAdded, TableRemoved, ColumnAdded, ColumnRemoved, ColumnChanged };
    Kind kind;
    std::string table;
    std::string column{}; // for the column changes
    std::string detail{}; // what changed in a column, such as "type INTEGER to REAL"

    bool operator==(const SchemaChange &) const = default;
};
// Tables and columns are matched by name; the order is the after's.
std::vector<SchemaChange> schemaChanges(const DbSchema &before, const DbSchema &after);
// One line for the user, such as "Column books.price: type INTEGER to REAL".
std::string describe(const SchemaChange &change);
// "INTEGER, primary key, not null, references authors.id"
std::string describe(const Column &column);

// Asks an agent to read a backend's code, such as its models and migrations,
// and describe its database schema. The agent reads the backend's files only,
// and cannot change them or run commands. Saving is left to the caller.
class SchemaReader {
public:
    SchemaReader(Agent &agent, Project backend, std::string model = {});
    // current: the schema as db-schema.json has it now, if any, to keep its
    // names and order where they still hold. Throws AgentError.
    DbSchema read(const std::optional<DbSchema> &current, std::stop_token stop);

private:
    Agent &m_agent;
    Project m_backend;
    std::string m_model;
};

} // namespace core
