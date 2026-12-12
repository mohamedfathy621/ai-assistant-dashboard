// Stands in for claude.exe in the tests, so that they need no agent or account.
// "mode.txt" next to the program selects what it does. Every prompt is recorded
// in "calls.txt" next to it.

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

// A stream-json run: the start, what Claude says and does, then the result.
std::string stream(const std::string &result)
{
    return std::string(R"({"type":"system","subtype":"init","session_id":"session-1","model":"claude-test-model"})") +
           "\n" +
           R"({"type":"assistant","message":{"content":[{"type":"text","text":"Looking at the project."},)"
           R"({"type":"tool_use","name":"Read","input":{"file_path":"C:\\project\\README.md"}}]}})" + "\n" +
           R"({"type":"user","message":{"content":[{"type":"tool_result","content":"# Readme"}]}})" + "\n" + result +
           "\n";
}

std::string reply(const std::string &output)
{
    return stream(R"({"type":"result","subtype":"success","is_error":false,"session_id":"session-1","result":"",)"
                  R"("structured_output":)" + output + "}");
}

std::string failure(const std::string &fields)
{
    return stream(R"({"type":"result","subtype":"success","is_error":true,"session_id":"session-1",)" + fields +
                  "}");
}

bool g_planSchema = false; // the answer asked for is a plan
bool g_testSchema = false; // the answer asked for is test files
bool g_evalSchema = false; // the answer asked for is verdicts on metrics
bool g_summarySchema = false; // the answer asked for is a full stack part's summary

int answerPrompt(const std::string &mode, const std::string &prompt)
{
    if (mode == "signed-out") {
        std::cout << failure(R"("api_error_status":null,"api_error":"no_credential","result":"Not logged in")");
        return 1;
    }
    if (mode == "limit") {
        std::cout << failure(R"("api_error_status":429,"result":"You've hit your limit · resets 3pm")");
        return 1;
    }
    if (mode == "offline") {
        std::cout << failure(R"("api_error_status":null,"result":"Unable to connect. Check your internet connection")");
        return 1;
    }
    if (mode == "old") {
        std::cerr << "error: unknown option '--restricted'\n";
        return 1;
    }
    if (mode == "garbage") {
        std::cout << "Hello!";
        return 0;
    }
    if (mode == "unstructured") {
        std::cout << stream(R"({"type":"result","is_error":false,"session_id":"session-1","result":"I cannot do that"})");
        return 0;
    }
    if (mode == "slow")
        Sleep(60000);

    // A part's summary, with headings too big for its section.
    if (g_summarySchema) {
        std::cout << reply(mode == "no-summary" ? R"({"partSummary":" "})"
                                                 : R"({"partSummary":"# API\n\n- `GET /products` lists them.\n\n```\n## not a heading\n```\n## Running\n\n`npm start`"})");
        return 0;
    }

    // Verdicts on a plan's metrics: in another order, once twice, and some for
    // metrics that do not exist.
    if (g_evalSchema) {
        if (mode == "no-verdicts")
            std::cout << reply(R"({"notes":"Only a person can check these.","verdicts":[]})");
        else
            std::cout << reply(
                R"({"notes":"Payment needs a person to check.","verdicts":[)"
                R"({"benchmark":"b-sign","metric":"Works","met":false,"reason":"No sign-in page."},)"
                R"({"benchmark":"b-shop","metric":" Lists products ","met":true,"reason":"shop.py lists them."},)"
                R"({"benchmark":"b-shop","metric":"Lists products","met":false,"reason":"A second opinion."},)"
                R"({"benchmark":"b-gone","metric":"x","met":true,"reason":"Not a benchmark."},)"
                R"({"benchmark":"b-shop","metric":"Not a metric","met":true,"reason":"Made up."}]})");
        return 0;
    }

    // Test files for a plan, when the answer asked for has them: one good, one
    // outside the project, and one with backslashes that checks a metric twice.
    if (g_testSchema) {
        if (prompt.find("<feedback>") != std::string::npos)
            std::cout << reply(R"({"questions":[],"notes":"","tests":[{"file":"tests/revised_test.py",)"
                               R"("content":"pass\n","command":"python tests/revised_test.py","metrics":[]}]})");
        else if (mode == "questions" && prompt.find("The user's answers") == std::string::npos)
            std::cout << reply(R"({"questions":["Which test framework?"],"notes":"","tests":[]})");
        else if (mode == "no-tests")
            std::cout << reply(R"({"questions":[],"notes":"Only a person can check these.","tests":[]})");
        else
            std::cout << reply(
                R"({"questions":[],"notes":"Payment needs a person to check.","tests":[)"
                R"({"file":"./tests/test_shop.py","content":"def test_list():\n    assert True\n",)"
                R"("command":"python -m pytest tests/test_shop.py",)"
                R"("metrics":[{"benchmark":"b-shop","metric":"Lists products"},{"benchmark":"b-gone","metric":"x"},)"
                R"({"benchmark":"b-shop","metric":"Not a metric"}]},)"
                R"({"file":"..\\outside.py","content":"x","command":"python x","metrics":[]},)"
                R"({"file":"tests\\sign_in_test.py","content":"ok","command":"python tests/sign_in_test.py",)"
                R"("metrics":[{"benchmark":"b-sign","metric":"Works"},{"benchmark":"b-sign","metric":"Works"}]}]})");
        return 0;
    }

    // A plan of action, when the answer asked for has one.
    if (g_planSchema) {
        if (prompt.find("<feedback>") != std::string::npos)
            std::cout << reply(R"({"questions":[],"plan":"# Revised plan\n\nAs you asked."})");
        else if (mode == "questions" && prompt.find("The user's answers") == std::string::npos)
            std::cout << reply(R"({"questions":["Which database should it use?"],"plan":""})");
        else if (mode == "empty-plan")
            std::cout << reply(R"({"questions":[],"plan":"  "})");
        else
            std::cout << reply(R"({"questions":[],"title":"Shop first","plan":"# Plan\n\n1. Build the sign-in page.\n2. List the products."})");
        return 0;
    }

    if (prompt.find("<feedback>") != std::string::npos)
        std::cout << reply(R"({"questions":[],"benchmarks":[{"title":"Revised benchmark","metrics":["As you asked"]}]})");
    else if (mode == "no-benchmarks")
        std::cout << reply(R"({"questions":[],"benchmarks":[]})");
    else if (mode == "questions" && prompt.find("The user's answers") == std::string::npos)
        std::cout << reply(R"({"questions":["Who will use the app?","Which languages should it support?"],"benchmarks":[]})");
    else
        std::cout << reply(R"({"questions":[],"benchmarks":[)"
                           R"({"title":"Users can sign in","metrics":["A new user signs in within one minute","A wrong password shows an error"]},)"
                           R"({"title":"صفحة المنتجات","metrics":["Shows every product"]}]})");
    return 0;
}

} // namespace

int wmain(int argc, wchar_t **argv)
{
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    const std::vector<std::wstring> arguments(argv + 1, argv + argc);
    const std::wstring command = arguments.empty() ? L"" : arguments[0];

    // For the tests of running programs.
    if (command == L"echo") {
        for (const std::wstring &argument : arguments)
            std::cout << "[" << utf8(argument) << "]";
        std::cout << "|" << std::string{std::istreambuf_iterator<char>(std::cin), {}};
        std::cerr << "to stderr";
        return 7;
    }
    if (command == L"variable") {
        std::cout << (GetEnvironmentVariableW(arguments.at(1).c_str(), nullptr, 0) ? "set" : "missing");
        return 0;
    }
    // Lines with both kinds of ending, the last one unfinished, on both streams.
    if (command == L"lines") {
        std::cout << "one\r\ntwo\n" << std::flush;
        std::cerr << "warning\n" << std::flush;
        std::cout << "three";
        return 0;
    }
    // Starts a copy of itself that holds the pipes open, then waits or ends.
    if (command == L"child") {
        std::wstring line = L"\"" + std::wstring(argv[0]) + L"\" sleep";
        STARTUPINFOW startup{};
        startup.cb = sizeof startup;
        PROCESS_INFORMATION info{};
        CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &info);
        if (arguments.size() > 1)
            Sleep(60000);
        return 0;
    }
    if (command == L"sleep") {
        Sleep(60000);
        return 0;
    }

    wchar_t self[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    const fs::path folder = fs::path(self).parent_path();

    // Stands in for the installer: install <target>, or fail without one.
    if (command == L"install") {
        if (arguments.size() < 2) {
            std::cerr << "Failed to get latest version";
            return 1;
        }
        Sleep(300);
        fs::create_directories(fs::path(arguments[1]).parent_path());
        fs::copy_file(self, arguments[1]);
        std::ofstream(fs::path(arguments[1]).parent_path() / "mode.txt") << "signed-out";
        return 0;
    }

    const std::string mode = readFile(folder / "mode.txt");
    if (command == L"auth" && arguments.at(1) == L"login") {
        if (mode != "refuse-login")
            setMode(folder, "ready");
        return 0;
    }
    if (command == L"auth" && arguments.at(1) == L"logout") {
        if (mode != "stuck")
            setMode(folder, "signed-out");
        return 0;
    }
    if (command == L"auth") {
        if (mode == "broken") {
            std::cerr << "Something is wrong";
            return 3;
        }
        const bool out = mode == "signed-out" || mode == "refuse-login";
        std::cout << (out ? R"({"loggedIn": false})" : R"({"loggedIn": true, "email": "someone"})");
        return out;
    }

    const std::string prompt{std::istreambuf_iterator<char>(std::cin), {}};

    // "/usage" is answered without the model, with a usage report.
    if (prompt == "/usage") {
        std::ofstream(folder / "usage-calls.txt", std::ios::binary | std::ios::app)
            << "folder: " << utf8(fs::current_path().wstring()) << "\narguments:" << [&] {
                   std::string all;
                   for (const std::wstring &argument : arguments)
                       all += " [" + utf8(argument) + "]";
                   return all;
               }() << "\n";
        if (mode == "old") {
            std::cerr << "error: unknown option '--no-session-persistence'\n";
            return 1;
        }
        std::cout << R"({"type":"system","subtype":"init","session_id":"s","model":"claude-test-model"})" "\n";
        if (mode == "no-usage")
            std::cout << R"({"type":"assistant","message":{"content":[]},"usage_report":{"rate_limits":null}})" "\n";
        else
            std::cout << R"({"type":"assistant","message":{"content":[]},"usage_report":{"rate_limits":{"limits":[)"
                         R"({"kind":"session","group":"session","percent":7,"resets_at":"2026-12-11T21:50:00.555297+00:00"},)"
                         R"({"kind":"weekly_all","group":"weekly","percent":9,"resets_at":"2026-12-17T20:00:00+02:00"},)"
                         R"({"kind":"weekly_scoped","group":"weekly","percent":130,"resets_at":null,)"
                         R"("scope":{"model":{"display_name":"Opus"}}}]}}})" "\n";
        std::cout << R"({"type":"result","subtype":"success","is_error":false,"session_id":"s","result":""})" "\n";
        return 0;
    }

    // The "initialize" request, answered with the models of the user's plan.
    if (std::find(arguments.begin(), arguments.end(), L"--input-format") != arguments.end() &&
        prompt.find(R"("subtype":"initialize")") != std::string::npos) {
        if (mode == "old") {
            std::cerr << "error: unknown option '--input-format'\n";
            return 1;
        }
        if (mode == "refuse-init") {
            std::cout << R"j({"type":"control_response","response":{"subtype":"error","request_id":"models",)j"
                         R"j("error":"Not logged in"}})j" "\n";
            return 1;
        }
        std::cout << R"j({"type":"control_response","response":{"subtype":"success","request_id":"models",)j"
                     R"j("response":{"commands":[],"models":[)j"
                     R"j({"value":"default","resolvedModel":"claude-test-opus-9","displayName":"Default (recommended)","description":"Opus"},)j"
                     R"j({"value":"opus","resolvedModel":"claude-test-opus-9","displayName":"Opus 9","description":"Most capable"},)j"
                     R"j({"value":"sonnet","resolvedModel":"claude-test-sonnet-9","displayName":"Sonnet 9","description":"Everyday"},)j"
                     R"j({"value":"opus[1m]","resolvedModel":"claude-test-opus-9[1m]","displayName":"Opus 9 (1M context)","description":"Long"},)j"
                     R"j({"value":"claude-test-old","displayName":"Old model","description":"No resolved id"}]}}})j" "\n";
        return 0;
    }

    std::ofstream calls(folder / "calls.txt", std::ios::binary | std::ios::app);
    calls << "folder: " << utf8(fs::current_path().wstring()) << "\narguments:";
    for (const std::wstring &argument : arguments)
        calls << " [" << utf8(argument) << "]";
    calls << "\nprompt: " << prompt << "\n====\n";
    calls.close();
    g_planSchema = std::any_of(arguments.begin(), arguments.end(),
                               [](const std::wstring &argument) { return argument.find(L"\"plan\"") != std::wstring::npos; });
    g_testSchema = std::any_of(arguments.begin(), arguments.end(),
                               [](const std::wstring &argument) { return argument.find(L"\"tests\"") != std::wstring::npos; });
    g_evalSchema = std::any_of(arguments.begin(), arguments.end(),
                               [](const std::wstring &argument) { return argument.find(L"\"verdicts\"") != std::wstring::npos; });
    g_summarySchema = std::any_of(arguments.begin(), arguments.end(), [](const std::wstring &argument) {
        return argument.find(L"\"partSummary\"") != std::wstring::npos;
    });
    return answerPrompt(mode, prompt);
}
