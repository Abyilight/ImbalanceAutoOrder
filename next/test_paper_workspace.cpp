#include "paper_workspace.h"
#include <cstdio>

int main() {
    using namespace trading_ledger;
    int failures = 0;
    auto check = [&](bool value, const char* name) {
        if (!value) { std::printf("FAIL: %s\n", name); ++failures; }
    };
    wchar_t temp[MAX_PATH] = {};
    if (!GetTempPathW(MAX_PATH, temp)) return 1;
    const std::wstring directory = std::wstring(temp) + L"imbalance_paper_workspace_" +
        std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(GetTickCount64());
    if (!CreateDirectoryW(directory.c_str(), nullptr)) return 1;
    const auto path = directory + L"\\paper_demo_ledger.txt";
    const auto corrupt = directory + L"\\corrupt.txt";
    const std::string day = "2026-11-25";
    std::string error;
    market::Row good, unknown, rejected;
    if (!market::parse("Symbol=GOOD.NQ,Side=B,Volume=10,Mmid=Q,AuctionPrice=25", good, error) ||
        !market::parse("Symbol=UNKDEMO.NQ,Side=S,Volume=5,Mmid=Q,AuctionPrice=15", unknown, error) ||
        !market::parse("Symbol=REJDEMO.NQ,Side=B,Volume=20,Mmid=Q,AuctionPrice=30", rejected, error)) return 1;
    market::Filter filter;
    simulation::Settings settings;
    settings.opening_cap = 2;
    settings.closing_cap = 2;
    paper_demo::Report report;
    {
        paper_workspace::Workspace workspace;
        check(!workspace.run(true, {}, filter, Session::opening, settings, day, report, error),
              "empty input cannot bypass an unopened ledger");
        check(workspace.open(path, day, error), "new paper workspace opens");
        const auto revision = workspace.snapshot().revision;
        check(!workspace.run(false, {good}, filter, Session::opening, settings, day, report, error) &&
              workspace.snapshot().revision == revision && workspace.snapshot().records.empty(),
              "non-demo data cannot consume or persist paper attempts");
        check(workspace.run(true, {rejected, good}, filter, Session::opening, settings, day, report, error) &&
              report.accepted == 1 && report.rejected == 1,
              "shared UI controller persists synthetic acceptance and rejection");
        check(workspace.run(true, {rejected, good}, filter, Session::opening, settings, day, report, error) &&
              report.duplicate == 2 && report.accepted == 0,
              "another strategy shares symbol deduplication");
        simulation::Engine scratch;
        scratch.reset();
        check(workspace.snapshot().records.size() == 2, "scratch reset does not erase durable state");
        paper_workspace::Workspace second;
        check(!second.open(path, day, error) && !second.snapshot().available,
              "another preview cannot share the durable ledger");
        check(!workspace.run(true, {unknown}, filter, Session::closing, settings, day, report, error) &&
              report.unknown == 1 && workspace.snapshot().unresolved,
              "synthetic unknown is durable and blocks both sessions");
        check(!workspace.run(true, {}, filter, Session::opening, settings, day, report, error) &&
              report.unresolved, "empty selection does not hide the unresolved guard");
    }
    {
        paper_workspace::Workspace workspace;
        check(workspace.open(path, day, error) && workspace.snapshot().review_required &&
              workspace.snapshot().records.size() == 3,
              "restart restores attempts and requires review");
        const auto state = workspace.snapshot();
        check(!workspace.review(state.revision, day, error), "unknown cannot be reviewed away");
        check(!workspace.resolve_as_rejected(Session::closing, unknown.symbol, state.revision + 1,
                                             day, error), "stale resolution is rejected");
        check(workspace.resolve_as_rejected(Session::closing, unknown.symbol, state.revision, day, error),
              "explicit synthetic rejection resolves one unknown");
        check(!workspace.review(state.revision, day, error), "resolution invalidates earlier review");
        check(!workspace.run(true, {good}, filter, Session::closing, settings, day, report, error),
              "resolution alone does not clear restart review");
        check(workspace.review(workspace.snapshot().revision, day, error), "current paper review succeeds");
        auto fresh=good;
        fresh.symbol="NEW.NQ";
        check(workspace.run(true, {unknown, good, fresh}, filter, Session::closing, settings, day, report, error) &&
              report.duplicate == 2 && report.accepted == 1,
              "resolved and opening claims survive restart; only a new symbol can continue");
    }
    {
        paper_workspace::Workspace workspace;
        check(workspace.open(path, "2026-11-26", error) && workspace.snapshot().day == day &&
              workspace.snapshot().review_required, "cross-day restart waits for history review");
        check(workspace.review(workspace.snapshot().revision, "2026-11-26", error) &&
              workspace.snapshot().records.empty() && workspace.snapshot().day == "2026-11-26",
              "review permits Eastern-day rollover without deleting ledger history");
    }
    HANDLE file = CreateFileW(corrupt.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD written = 0;
    check(file != INVALID_HANDLE_VALUE, "create corrupt fixture");
    if (file != INVALID_HANDLE_VALUE) {
        const char text[] = "IMBALANCE_LEDGER 1\nDAY 2026-11-25\nRESERVE 0 \"BROKEN.NQ\"";
        check(WriteFile(file, text, sizeof(text) - 1, &written, nullptr) != 0, "write corrupt fixture");
        CloseHandle(file);
    }
    {
        paper_workspace::Workspace workspace;
        check(!workspace.open(corrupt, day, error) && !workspace.snapshot().available &&
              !workspace.run(true, {good}, filter, Session::opening, settings, day, report, error),
              "partial ledger record blocks runs without overwriting history");
    }
    {
        paper_workspace::Workspace workspace;
        check(!workspace.open(directory + L"\\missing\\paper.txt", day, error) &&
              !workspace.run(true, {good}, filter, Session::opening, settings, day, report, error),
              "storage failure cannot fall back to an in-memory paper order");
    }
    check(DeleteFileW(path.c_str()) != 0 && DeleteFileW(corrupt.c_str()) != 0 &&
          RemoveDirectoryW(directory.c_str()) != 0, "isolated test state removed");
    std::printf("%s\n", failures ? "PAPER WORKSPACE TESTS FAILED" : "PAPER WORKSPACE TESTS PASSED");
    return failures ? 1 : 0;
}
