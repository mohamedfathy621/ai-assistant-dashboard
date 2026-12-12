// Stands in for agy.exe (Google Antigravity) in the tests, so that they need no
// agent or account. "mode.txt" next to the program selects what it does. Every
// prompt is recorded in "calls.txt" next to it.

#include <nlohmann/json.hpp>

#include <windows.h>

#include <fcntl.h>
#include <io.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using Json = nlohmann::json;

namespace {

std::string utf8(const std::wstring &text)
{
    const std::u8string result = fs::path(text).u8string();
    return {result.begin(), result.end()};
}

std::string readFile(const fs::path &file)
{
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

// Antivirus programs briefly lock files that were just written, so a write that
// fails is tried again for a while.
void setMode(const fs::path &folder, const char *mode)
{
    for (int attempt = 0; attempt < 100; ++attempt) {
        std::ofstream out(folder / "mode.txt", std::ios::binary | std::ios::trunc);
        if (out << mode && (out.close(), !out.fail()))
            return;
        Sleep(50);
    }
    std::cerr << "mode.txt could not be written";
}

// A stream-json run: the start event, then the result.
// A stream-json run: the start, the steps as they happen, then the result.
void printResult(const Json &result)
{
    std::cout << R"({"event":"init","conversation_id":"conversation-1","init":{"model":"agy-test-model","tools":[]}})"
              << "\n";
    std::cout << R"({"event":"step_update","step_update":{"step_index":1,"state":"ACTIVE","step_type":"tool",)"
                 R"("tool_name":"read_file","tool_info":{"name":"read_file","parameters":{"Path":"C:\\project\\README.md"}}}})"
              << "\n";
    std::cout << R"({"event":"step_update","step_update":{"step_index":2,"state":"DONE","step_type":"agent_response",)"
                 R"("text_delta":"Looking at the project."}})"
              << "\n";
    std::cout << Json{{"event", "result"}, {"result", result}}.dump() << "\n";
}

Json success(const std::string &output)
{
    return {{"conversation_id", "conversation-1"},
            {"status", "SUCCESS"},
            {"response", output},
            {"structured_output", Json::parse(output)}};
}

Json failure(const std::string &error)
{
    return {{"conversation_id", "conversation-1"}, {"status", "ERROR"}, {"error", error}, {"finished_reason", "error"}};
}

bool g_planSchema = false; // the answer asked for is a plan
bool g_evalSchema = false; // the answer asked for is verdicts on metrics
bool g_summarySchema = false; // the answer asked for is a full stack part's summary

int answerPrompt(const std::string &mode, const std::string &prompt)
{
    if (mode == "expired") {
        printResult(failure("Authentication required. Please sign in again."));
        std::cerr << R"(AGY_ERROR: {"status":"UNAUTHENTICATED"})" << "\n";
        return 3;
    }
    if (mode == "quota") {
        printResult(failure("You have used up your quota. It resets 3pm."));
        return 3;
    }
    if (mode == "garbage") {
        std::cout << "Hello!";
        return 0;
    }
    if (mode == "unstructured") {
        printResult({{"conversation_id", "conversation-1"}, {"status", "SUCCESS"}, {"response", "I cannot do that"}});
        return 0;
    }
    if (mode == "denied") {
        printResult({{"conversation_id", "conversation-1"},
                     {"status", "SUCCESS"},
                     {"response", ""},
                     {"denied_actions", {{{"action", "write_file"}, {"display_name", "Edit"}}}}});
        return 0;
    }
    if (mode == "slow")
        Sleep(60000);

    if (g_summarySchema) {
        printResult(success(R"({"partSummary":"# API\n\n- `GET /products` lists them.\n\n```\n## not a heading\n```\n## Running\n\n`npm start`"})"));
        return 0;
    }

    if (g_evalSchema) {
        printResult(success(
            R"({"notes":"Payment needs a person to check.","verdicts":[)"
                R"({"benchmark":"b-sign","metric":"Works","met":false,"reason":"No sign-in page."},)"
                R"({"benchmark":"b-shop","metric":" Lists products ","met":true,"reason":"shop.py lists them."},)"
                R"({"benchmark":"b-shop","metric":"Lists products","met":false,"reason":"A second opinion."},)"
                R"({"benchmark":"b-gone","metric":"x","met":true,"reason":"Not a benchmark."},)"
                R"({"benchmark":"b-shop","metric":"Not a metric","met":true,"reason":"Made up."}]})"));
        return 0;
    }

    // A plan of action, when the answer asked for has one.
    if (g_planSchema) {
        if (prompt.find("<feedback>") != std::string::npos)
            printResult(success(R"({"questions":[],"plan":"# Revised plan\n\nAs you asked."})"));
        else if (mode == "questions" && prompt.find("The user's answers") == std::string::npos)
            printResult(success(R"({"questions":["Which database should it use?"],"plan":""})"));
        else
            printResult(success(R"({"questions":[],"title":"Shop first","plan":"# Plan\n\n1. Build the sign-in page.\n2. List the products."})"));
        return 0;
    }

    if (prompt.find("<feedback>") != std::string::npos)
        printResult(success(R"({"questions":[],"benchmarks":[{"title":"Revised benchmark","metrics":["As you asked"]}]})"));
    else if (mode == "questions" && prompt.find("The user's answers") == std::string::npos)
        printResult(success(R"({"questions":["Who will use the app?","Which languages should it support?"],"benchmarks":[]})"));
    else
        printResult(success(R"({"questions":[],"benchmarks":[)"
                            R"({"title":"Users can sign in","metrics":["A new user signs in within one minute","A wrong password shows an error"]},)"
                            R"({"title":"صفحة المنتجات","metrics":["Shows every product"]}]})"));
    return 0;
}

} // namespace

int wmain(int argc, wchar_t **argv)
{
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    const std::vector<std::wstring> arguments(argv + 1, argv + argc);
    const std::wstring command = arguments.empty() ? L"" : arguments[0];

    wchar_t self[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    const fs::path folder = fs::path(self).parent_path();

    // Stands in for the installer: install <target>, or fail without one. It
    // always installs the latest version.
    if (command == L"install") {
        if (arguments.size() < 2) {
            std::cerr << "Download failed";
            return 1;
        }
        Sleep(300);
        fs::create_directories(fs::path(arguments[1]).parent_path());
        fs::copy_file(self, arguments[1], fs::copy_options::overwrite_existing);
        std::ofstream(fs::path(arguments[1]).parent_path() / "mode.txt") << "signed-out";
        return 0;
    }

    const std::string mode = readFile(folder / "mode.txt");
    // The API key variables must never reach it.
    const bool apiKey = GetEnvironmentVariableW(L"GEMINI_API_KEY", nullptr, 0) != 0;

    if (command == L"--version") {
        std::cout << (mode == "old" ? "1.1.13" : mode == "no-version" ? "unknown" : "1.5.28") << "\n";
        return 0;
    }
    if (command == L"models") {
        if (mode == "signed-out") {
            std::cerr << "Error: not signed in\n";
            return 1;
        }
        std::cout << "Fetching available models...\r\nagy-fast\tAgy Fast (Low)\r\nagy-deep\tAgy Deep (High)\r\n";
        return 0;
    }
    // The plan's quota: one group with a weekly and a daily limit.
    if (command == L"usage" && arguments.size() > 1 && arguments[1] == L"--json") {
        if (mode == "signed-out") {
            std::cerr << "Error: not signed in\n";
            return 1;
        }
        if (mode == "no-usage") {
            std::cout << R"({"status":"SUCCESS","command":{"name":"usage","data":{"groups":[]}}})";
            return 0;
        }
        std::cout << R"({"conversation_id":"","status":"SUCCESS","response":"x","command":{"name":"usage","data":{)"
                     R"("groups":[{"name":"Gemini Models","buckets":[)"
                     R"({"id":"w","name":"Weekly Limit Remaining","window":"weekly","remaining_fraction":0.75,"reset_time":"2026-12-18T03:11:19Z"},)"
                     R"({"id":"d","name":"Daily Limit Remaining","window":"daily","remaining_fraction":0.1}]}]}}})";
        return 0;
    }
    if (command == L"login" && arguments.size() > 1 && arguments[1] == L"--status") {
        if (mode == "broken") {
            std::cerr << "Something is wrong";
            return 3;
        }
        const bool out = mode == "signed-out" || mode == "refuse-login" || apiKey;
        std::cout << (out ? "Not signed in." : "Signed in (Google OAuth).") << "\n";
        return out ? 1 : 0;
    }
    if (command == L"login") {
        if (mode != "refuse-login")
            setMode(folder, "ready");
        return 0;
    }
    if (command == L"logout") {
        if (mode != "stuck")
            setMode(folder, "signed-out");
        return 0;
    }

    // A conversation turn: one message on standard input.
    const std::string input{std::istreambuf_iterator<char>(std::cin), {}};
    const Json message = Json::parse(input, nullptr, false);
    const std::string prompt = message.is_object() && message.contains("message")
                                   ? message["message"].value("content", std::string())
                                   : "(not a message: " + input + ")";
    std::ofstream calls(folder / "calls.txt", std::ios::binary | std::ios::app);
    calls << "folder: " << utf8(fs::current_path().wstring()) << "\narguments:";
    for (const std::wstring &argument : arguments)
        calls << " [" << utf8(argument) << "]";
    calls << "\napi key: " << (apiKey ? "yes" : "no") << "\nprompt: " << prompt << "\n====\n";
    calls.close();
    g_planSchema = std::any_of(arguments.begin(), arguments.end(),
                               [](const std::wstring &argument) { return argument.find(L"\"plan\"") != std::wstring::npos; });
    g_evalSchema = std::any_of(arguments.begin(), arguments.end(),
                               [](const std::wstring &argument) { return argument.find(L"\"verdicts\"") != std::wstring::npos; });
    g_summarySchema = std::any_of(arguments.begin(), arguments.end(), [](const std::wstring &argument) {
        return argument.find(L"\"partSummary\"") != std::wstring::npos;
    });
    return answerPrompt(mode, prompt);
}
