#include "paper_demo.h"
#include <cstdio>

namespace {
int failures = 0;

void check(bool condition, const char* name) {
    if (!condition) { std::printf("FAIL: %s\n", name); ++failures; }
}

market::Row row(const char* text) {
    market::Row result;
    std::string error;
    if (!market::parse(text, result, error)) {
        std::printf("FAIL: fixture: %s\n", error.c_str());
        ++failures;
    }
    return result;
}

} // namespace

int main() {
    wchar_t exe[32768] = {};
    const DWORD length = GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
    if (!length || length >= std::size(exe)) return 1;
    const std::wstring name(exe, length);
    const size_t slash = name.find_last_of(L'\\');
    if (slash == std::wstring::npos) return 1;
    const std::wstring directory = name.substr(0, slash + 1) + L"paper_test_" +
        std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(GetTickCount64());
    if (!CreateDirectoryW(directory.c_str(), nullptr)) {
        std::printf("FAIL: create isolated paper test directory: %lu\n", GetLastError());
        return 1;
    }
    const std::wstring ledger_path = directory + L"\\paper_ledger.txt";
    const std::string day = "2026-11-25";
    const std::vector<market::Row> rows = {
        row("Symbol=REJDEMO.NQ,Side=B,Volume=600,Mmid=Q,AuctionPrice=20,PairedVolume=100"),
        row("Symbol=AAPL.NQ,Side=B,Volume=500,Mmid=Q,AuctionPrice=25,PairedVolume=90"),
        row("Symbol=UNKDEMO.NQ,Side=S,Volume=400,Mmid=Q,AuctionPrice=30,PairedVolume=80"),
        row("Symbol=MSFT.NQ,Side=S,Volume=300,Mmid=Q,AuctionPrice=35,PairedVolume=70"),
        row("Symbol=BAD.NQ,Side=N,Volume=200,Mmid=Q,PairedVolume=60")
    };
    market::Filter filter;
    filter.top_n = 1;
    simulation::Settings settings;
    settings.opening_cap = 1;
    settings.closing_cap = 2;
    std::string error;
    paper_demo::Report report;
    {
        trading_ledger::Ledger ledger;
        check(ledger.open(ledger_path, day, error) == trading_ledger::OpenResult::ready,
              "new isolated paper ledger opens");
        check(paper_demo::run(rows, filter, trading_ledger::Session::opening, settings,
                              day, ledger, report, error) && report.rejected == 1 &&
              report.accepted == 0 && ledger.accepted(trading_ledger::Session::opening) == 0,
              "top ranked rejected symbol stays in the top position");
        filter.top_n = 2;
        check(paper_demo::run(rows,filter,trading_ledger::Session::opening,settings,day,ledger,report,error)
              && report.duplicate==1 && report.cap_reached && !report.accepted && ledger.snapshot().records.size()==1,
              "durable paper rejection spends an attempt");
        settings.opening_cap=2;
        check(paper_demo::run(rows, filter, trading_ledger::Session::opening, settings,
                              day, ledger, report, error) && report.duplicate == 1 &&
              report.accepted == 1 && ledger.accepted(trading_ledger::Session::opening) == 1,
              "rejection stays claimed and another symbol may use a second attempt");
        check(paper_demo::run(rows, filter, trading_ledger::Session::opening, settings,
                              day, ledger, report, error) && report.duplicate == 2 &&
              report.accepted == 0,
              "second strategy cannot resubmit either symbol");
        check(paper_demo::run(rows,filter,trading_ledger::Session::closing,settings,day,ledger,report,error)
              && report.duplicate==2 && !report.accepted && !report.rejected,
              "opening claims also exclude the same symbols at close");
        const auto zero=row("Symbol=ZERO.NQ,Side=B,Volume=0,Mmid=Q,AuctionPrice=10");
        check(paper_demo::run({zero},filter,trading_ledger::Session::closing,settings,day,ledger,report,error)
              && report.invalid_quote==1 && ledger.snapshot().records.size()==2,"zero volume never reserves");
        filter.symbol = "UNKDEMO";
        check(!paper_demo::run(rows, filter, trading_ledger::Session::closing, settings,
                               day, ledger, report, error) && report.unknown == 1 &&
              report.unresolved,
              "synthetic unknown outcome stops paper run");
        filter.symbol.clear();
        filter.top_n = 4;
        check(!paper_demo::run(rows, filter, trading_ledger::Session::closing, settings,
                               day, ledger, report, error) && report.unresolved,
              "unknown outcome blocks another strategy");
    }
    {
        trading_ledger::Ledger ledger;
        check(ledger.open(ledger_path, day, error) ==
                  trading_ledger::OpenResult::reconciliation_required,
              "restart requires account review");
        check(!ledger.confirm_review(ledger.revision(), error),
              "review cannot clear an unknown outcome");
        const auto revision = ledger.revision();
        check(ledger.reconcile(trading_ledger::Session::closing, "UNKDEMO.NQ",
                               trading_ledger::State::rejected, day, error) &&
              !ledger.confirm_review(revision, error) &&
              ledger.confirm_review(ledger.revision(), error),
              "reconciliation invalidates stale review and current review unlocks");
        filter.symbol = "MSFT";
        check(paper_demo::run(rows, filter, trading_ledger::Session::closing, settings,
                              day, ledger, report, error) && report.accepted == 1,
              "resolved paper ledger can continue without reusing unknown symbol");
    }
    {
        trading_ledger::Ledger ledger;
        check(ledger.open(ledger_path, day, error) ==
                  trading_ledger::OpenResult::reconciliation_required,
              "paper accepted records still require review on another restart");
    }
    if (!DeleteFileW(ledger_path.c_str())) {
        std::printf("FAIL: delete isolated paper ledger: %lu\n", GetLastError());
        ++failures;
    }
    if (!RemoveDirectoryW(directory.c_str())) {
        std::printf("FAIL: delete isolated paper directory: %lu\n", GetLastError());
        ++failures;
    }
    std::printf("%s\n", failures ? "PAPER DEMO TESTS FAILED" : "PAPER DEMO TESTS PASSED");
    return failures ? 1 : 0;
}
