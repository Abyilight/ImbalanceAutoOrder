#include "trading_ledger.h"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <thread>

namespace {

using trading_ledger::Ledger;
using trading_ledger::OpenResult;
using trading_ledger::ReserveResult;
using trading_ledger::Session;
using trading_ledger::State;

int failures = 0;
void check(bool value, const char* message) {
    if (!value) { std::printf("FAIL: %s\n", message); ++failures; }
}

bool write_test_file(const std::wstring& path, const std::string& text) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) &&
              written == text.size() && FlushFileBuffers(file);
    if (!CloseHandle(file)) ok = false;
    if (!ok && !DeleteFileW(path.c_str()))
        std::printf("FAIL: incomplete test file cleanup: %lu\n", GetLastError());
    return ok;
}

void remove_test_file(const std::wstring& path) {
    if (!DeleteFileW(path.c_str())) {
        std::printf("FAIL: test file cleanup: %lu\n", GetLastError());
        ++failures;
    }
}

void new_ledger(const std::wstring& path) {
    std::string error;
    {
        Ledger ledger;
        if (ledger.open(path, "2026-11-24", error) != OpenResult::ready) {
            check(false, "create new ledger");
            return;
        }
        check(ledger.reserve(Session::opening, "NEW.NQ", 1, "2026-11-24", error) ==
                  ReserveResult::reserved &&
              ledger.finish(Session::opening, "NEW.NQ", State::accepted, "2026-11-24", error),
              "new ledger accepts and records an order");
    }
    remove_test_file(path);
}

void lifecycle(const std::wstring& path) {
    std::string error;
    if (!write_test_file(path, "IMBALANCE_LEDGER 1\nDAY 2026-11-24\n")) {
        check(false, "create lifecycle ledger");
        return;
    }
    {
        Ledger ledger;
        check(ledger.open(path, "2026-11-24", error) == OpenResult::ready, "new ledger opens");
        Ledger second;
        check(second.open(path, "2026-11-24", error) == OpenResult::error,
              "second ledger cannot share file");
        check(ledger.reserve(Session::opening, "AAA.NQ", 0, "2026-11-24", error) == ReserveResult::error,
              "zero cap is rejected");
        check(ledger.reserve(Session::opening, "AAA.NQ", 2, "2026-11-24", error) == ReserveResult::reserved,
              "reserve accepted order");
        check(ledger.finish(Session::opening, "AAA.NQ", State::accepted, "2026-11-24", error),
              "record acceptance");
        check(ledger.reserve(Session::opening, "BBB.NQ", 2, "2026-11-24", error) == ReserveResult::reserved &&
              ledger.finish(Session::opening, "BBB.NQ", State::rejected, "2026-11-24", error),
              "record rejection");
        check(ledger.accepted(Session::opening) == 1 &&
              ledger.reserve(Session::opening, "BBB.NQ", 2, "2026-11-24", error) == ReserveResult::duplicate,
              "rejection does not consume cap but remains fired");
        check(ledger.reserve(Session::opening, "CCC.NQ", 2, "2026-11-24", error) == ReserveResult::reserved &&
              ledger.reserve(Session::opening, "DDD.NQ", 2, "2026-11-24", error) == ReserveResult::cap_reached,
              "in-flight reservations consume capacity");
        check(ledger.finish(Session::opening, "CCC.NQ", State::unknown, "2026-11-24", error) &&
              ledger.reserve(Session::closing, "EEE.NQ", 2, "2026-11-24", error) == ReserveResult::unresolved,
              "unknown blocks both sessions");
        check(!ledger.reconcile(Session::opening, "CCC.NQ", State::blocked, "2026-11-24", error) &&
              ledger.reconcile(Session::opening, "CCC.NQ", State::rejected, "2026-11-24", error),
              "only explicit accepted or rejected reconciliation is allowed");
        check(ledger.reserve(Session::opening, "DDD.NQ", 2, "2026-11-24", error) == ReserveResult::reserved &&
              ledger.finish(Session::opening, "DDD.NQ", State::accepted, "2026-11-24", error),
              "resolved rejection frees accepted capacity");
        check(ledger.reserve(Session::closing, "AAA.NQ", 1, "2026-11-24", error) == ReserveResult::reserved &&
              ledger.finish(Session::closing, "AAA.NQ", State::accepted, "2026-11-24", error),
              "same symbol can be used once in each session");
        check(!ledger.advance_day("2026-11-23", error), "backwards trading date rejected");
    }
    {
        Ledger ledger;
        check(ledger.open(path, "2026-11-24", error) == OpenResult::reconciliation_required &&
              ledger.accepted(Session::opening) == 2 && ledger.accepted(Session::closing) == 1,
              "accepted counts survive restart and require review");
        check(ledger.reserve(Session::closing, "NEW.NQ", 10, "2026-11-24", error) ==
                  ReserveResult::unresolved &&
              !ledger.confirm_review(ledger.revision() + 1, error) &&
              ledger.confirm_review(ledger.revision(), error),
              "prior attempts block dispatch until current revision is reviewed");
        check(ledger.reserve(Session::opening, "AAA.NQ", 10, "2026-11-24", error) == ReserveResult::duplicate,
              "dedup survives restart");
        check(ledger.advance_day("2026-11-25", error) &&
              ledger.reserve(Session::opening, "AAA.NQ", 1, "2026-11-25", error) == ReserveResult::reserved &&
              ledger.finish(Session::opening, "AAA.NQ", State::blocked, "2026-11-25", error),
              "new day resets session state and blocked attempts are recorded");
    }
    {
        Ledger ledger;
        check(ledger.open(path, "2026-11-25", error) == OpenResult::reconciliation_required &&
              ledger.confirm_review(ledger.revision(), error) &&
              ledger.reserve(Session::opening, "AAA.NQ", 1, "2026-11-25", error) == ReserveResult::duplicate &&
              ledger.accepted(Session::opening) == 0,
              "blocked attempts survive restart without consuming accepted cap");
    }
    remove_test_file(path);
}

void crash_recovery(const std::wstring& path) {
    std::string error;
    if (!write_test_file(path, "IMBALANCE_LEDGER 1\nDAY 2026-11-24\n")) {
        check(false, "create recovery ledger");
        return;
    }
    {
        Ledger ledger;
        check(ledger.open(path, "2026-11-24", error) == OpenResult::ready &&
              ledger.reserve(Session::opening, "CRASH.NQ", 1, "2026-11-24", error) == ReserveResult::reserved,
              "record reservation before simulated crash");
    }
    {
        Ledger ledger;
        check(ledger.open(path, "2026-11-25", error) == OpenResult::reconciliation_required &&
              ledger.active_day() == "2026-11-24", "crash reservation remains unknown across days");
        check(ledger.reserve(Session::closing, "OTHER.NQ", 1, "2026-11-24", error) == ReserveResult::unresolved,
              "crash reservation blocks new orders");
        check(!ledger.confirm_review(ledger.revision(), error),
              "unresolved submission cannot be reviewed away");
    }
    {
        Ledger ledger;
        check(ledger.open(path, "2026-11-25", error) == OpenResult::reconciliation_required &&
              ledger.active_day() == "2026-11-24", "unknown outcome survives a second restart");
        const auto before = ledger.revision();
        check(ledger.reconcile(Session::opening, "CRASH.NQ", State::accepted, "2026-11-24", error) &&
              !ledger.confirm_review(before, error) &&
              ledger.confirm_review(ledger.revision(), error) &&
              ledger.accepted(Session::opening) == 1 && ledger.advance_day("2026-11-25", error),
              "explicit reconciliation allows day rollover");
    }
    {
        Ledger ledger;
        check(ledger.open(path, "2026-11-25", error) == OpenResult::reconciliation_required &&
              ledger.reserve(Session::opening, "NEXT.NQ", 1, "2026-11-25", error) ==
                  ReserveResult::unresolved,
              "prior attempts require review even after day rollover");
    }
    remove_test_file(path);
}

void concurrency(const std::wstring& path) {
    std::string error;
    if (!write_test_file(path, "IMBALANCE_LEDGER 1\nDAY 2026-11-24\n")) {
        check(false, "create concurrency ledger");
        return;
    }
    {
        Ledger ledger;
        check(ledger.open(path, "2026-11-24", error) == OpenResult::ready, "concurrency ledger opens");
        std::array<ReserveResult, 8> outcomes{};
        std::vector<std::thread> threads;
        for (size_t i = 0; i < outcomes.size(); ++i) {
            threads.emplace_back([&, i] {
                std::string thread_error;
                outcomes[i] = ledger.reserve(Session::opening, "T" + std::to_string(i) + ".NQ",
                                             2, "2026-11-24", thread_error);
            });
        }
        for (auto& thread : threads) thread.join();
        int reserved = 0, capped = 0;
        for (const auto outcome : outcomes) {
            if (outcome == ReserveResult::reserved) ++reserved;
            if (outcome == ReserveResult::cap_reached) ++capped;
        }
        check(reserved == 2 && capped == 6, "concurrent strategies cannot exceed shared cap");
    }
    remove_test_file(path);
}

void limit_cancels(const std::wstring& path) {
    constexpr Session entry = Session::opening, exit = Session::closing;
    const std::string day = "2026-12-16";
    std::string error;
    {
        Ledger ledger;
        if (ledger.open(path, day, error) != OpenResult::ready) {
            check(false, "create limit ledger");
            return;
        }
        const auto submit = [&](Session leg, const std::string& symbol, const std::string& order, State result) {
            return ledger.reserve(leg,symbol,20,day,error) == ReserveResult::reserved &&
                ledger.remember_reference(leg,symbol,false,"R"+order,day,error) &&
                ledger.remember_reference(leg,symbol,true,order,day,error) &&
                ledger.finish(leg,symbol,result,day,error);
        };
        check(submit(entry,"ABC.NQ","O1",State::accepted) && submit(exit,"ABC.NQ","O2",State::accepted) &&
              submit(entry,"DEF.NY","O3",State::accepted) && submit(entry,"OLD.NY","O4",State::accepted) &&
              submit(entry,"END.NY","O5",State::accepted) && submit(entry,"MAN.NY","O6",State::accepted) &&
              ledger.observe_state(entry,"ABC.NQ","O1",day,4,error) &&
              ledger.observe_state(entry,"END.NY","O5",day,5,error), "working, partial and terminal fixtures");
        check(ledger.reserve(entry,"REF.NY",20,day,error) == ReserveResult::reserved &&
              !ledger.begin_limit_cancel("ABC.NQ","O1",day,error) &&
              ledger.finish(entry,"REF.NY",State::accepted,day,error) &&
              !ledger.begin_limit_cancel("REF.NY","",day,error), "no cancel during submission or without an order ID");
        check(submit(entry,"UNK.NQ","O7",State::unknown) &&
              !ledger.begin_limit_cancel("UNK.NQ","O7",day,error) &&
              !ledger.begin_limit_cancel("ABC.NQ","O1",day,error) &&
              ledger.reconcile(entry,"UNK.NQ",State::accepted,day,error) &&
              !ledger.begin_limit_cancel("UNK.NQ","O7",day,error), "manual resolution does not authorize automatic cancel");
        check(ledger.begin_cancel(entry,"MAN.NY","O6",day,error) &&
              !ledger.begin_limit_cancel("ABC.NQ","O1",day,error) &&
              ledger.finish_cancel(entry,"MAN.NY","O6",day,6,error) &&
              !ledger.begin_limit_cancel("MAN.NY","O6",day,error), "manual and automatic pending groups cannot mix");
        const auto revision = ledger.revision();
        check(!ledger.begin_limit_cancel("ABC.NQ","O2",day,error) &&
              !ledger.begin_limit_cancel("ABC.NQ","O1",day,error,exit) &&
              !ledger.begin_limit_cancel("ABC.NQ","O1",day,error,static_cast<Session>(2)) &&
              !ledger.begin_limit_cancel("ABC.NQ","O1","2026-12-17",error) &&
              !ledger.begin_limit_cancel("DEF.NY","O1",day,error) &&
              !ledger.begin_limit_cancel("END.NY","O5",day,error) &&
              ledger.revision()==revision, "wrong day, leg, symbol, order or terminal cannot claim cancel");
        check(ledger.begin_limit_cancel("ABC.NQ","O1",day,error) &&
              ledger.begin_limit_cancel("ABC.NQ","O2",day,error,exit) &&
              ledger.begin_limit_cancel("DEF.NY","O3",day,error) &&
              !ledger.begin_limit_cancel("ABC.NQ","O1",day,error) &&
              !ledger.begin_cancel(entry,"OLD.NY","O4",day,error) &&
              ledger.reserve(entry,"NEW.NY",20,day,error)==ReserveResult::unresolved &&
              ledger.observe_state(entry,"ABC.NQ","O1",day,6,error,true) &&
              ledger.snapshot().unresolved, "distinct pending cancels block orders; receipt alone does not finalize");
    }
    {
        Ledger ledger;
        check(ledger.open(path,day,error,true)==OpenResult::reconciliation_required, "reload limit cancel batch");
        const auto snapshot = ledger.snapshot();
        check(snapshot.unresolved && std::count_if(snapshot.records.begin(),snapshot.records.end(),
              [](const auto& r){return r.cancel_pending;})==3 &&
              !ledger.begin_limit_cancel("ABC.NQ","O1",day,error) &&
              !ledger.confirm_review(snapshot.revision,error) &&
              ledger.finish_cancel(entry,"ABC.NQ","O1",day,6,error) &&
              ledger.finish_cancel(exit,"ABC.NQ","O2",day,5,error) && ledger.snapshot().unresolved,
              "restart requires independent terminal evidence for every pending order");
        check(!ledger.observe_state(entry,"DEF.NY","O3",day,trading_ledger::kInvalidReport,error) &&
              !ledger.finish_cancel(entry,"DEF.NY","O3",day,6,error) &&
              !ledger.confirm_review(ledger.revision(),error) &&
              ledger.reconcile(entry,"DEF.NY",State::accepted,day,error) &&
              ledger.confirm_review(ledger.revision(),error) &&
              !ledger.begin_limit_cancel("DEF.NY","O3",day,error) &&
              !ledger.begin_cancel(entry,"DEF.NY","O3",day,error) &&
              !ledger.begin_limit_cancel("OLD.NY","O4",day,error) &&
              !ledger.begin_cancel(entry,"ABC.NQ","O1",day,error),
              "conflict and stale orders never re-enable automatic cancellation after review");
    }
    {
        Ledger ledger;
        check(ledger.open(path,day,error,true)==OpenResult::reconciliation_required &&
              !ledger.snapshot().unresolved && ledger.confirm_review(ledger.revision(),error) &&
              !ledger.begin_limit_cancel("OLD.NY","O4",day,error) &&
              !ledger.begin_cancel(entry,"DEF.NY","O3",day,error) &&
              ledger.advance_day("2026-12-17",error), "finals and conflicts survive a second restart");
    }
    remove_test_file(path);
}

// Compare closed, synthetic ledgers byte-for-byte. A live start must not
// silently write a RESOLVE event, invent a cancel outcome, or drop evidence.
bool exact_history(const std::wstring& path, const std::string& expected) {
    std::ifstream file(std::filesystem::path(path), std::ios::binary);
    return file && std::string(std::istreambuf_iterator<char>(file), {}) == expected && !file.bad();
}

const std::string base_day = "IMBALANCE_LEDGER 1\nDAY 2026-12-16\n";
const std::string unknown_entry =
    "RESERVE 0 \"OLD.NQ\"\nREQUEST 0 \"OLD.NQ\" \"R1\"\nORDER 0 \"OLD.NQ\" \"O1\"\nUNKNOWN 0 \"OLD.NQ\"\n";
const std::string pending_exit =
    "RESERVE 1 \"OLD.NQ\"\nREQUEST 1 \"OLD.NQ\" \"R2\"\nORDER 1 \"OLD.NQ\" \"O2\"\n"
    "ACCEPT 1 \"OLD.NQ\"\nLIMIT_CANCEL 1 \"OLD.NQ\" \"O2\"\n";

void live_start_guards(const std::wstring& path) {
    const std::string day = "2026-12-16";
    std::string error;
    if (!write_test_file(path,"IMBALANCE_LEDGER 1\nDAY 2026-12-15\n")) {
        check(false,"create idle ledger");
        return;
    }
    {
        Ledger ledger;
        check(ledger.open(path,day,error,true)==OpenResult::ready &&
              ledger.active_day()==day && ledger.begin_live_day(day,error),
              "normal rollover of an idle prior day retains the startup revision");
    }
    check(exact_history(path,"IMBALANCE_LEDGER 1\nDAY 2026-12-15\nDAY 2026-12-16\n"),
          "no isolation marker needed on an idle ledger");
    remove_test_file(path);
    const auto interrupted = base_day + "RESERVE 0 \"RAW.NY\"\n";
    if (!write_test_file(path,interrupted)) { check(false,"create interrupted ledger"); return; }
    {
        Ledger ledger;
        check(ledger.open(path,day,error,true)==OpenResult::reconciliation_required &&
              ledger.begin_live_day(day,error) &&
              ledger.reserve(Session::opening,"RAW.NY",10,day,error)==ReserveResult::duplicate,
              "crash recovery preserves the original reservation");
    }
    check(exact_history(path,interrupted+"UNKNOWN 0 \"RAW.NY\"\nLIVE_DAY 2026-12-16\n"),
          "recover a crash as unknown before isolating it");
    remove_test_file(path);
    if (!write_test_file(path, base_day)) { check(false, "create startup ledger"); return; }
    {
        Ledger ledger;
        check(ledger.open(path,day,error,true)==OpenResult::ready &&
              !ledger.begin_live_day("2026-12-17",error) && ledger.active_day()==day,
              "live start cannot choose a different date from open");
    }
    {
        Ledger ledger;
        check(ledger.open(path,day,error,true)==OpenResult::ready &&
              ledger.reserve(Session::opening,"TEST.NQ",10,day,error)==ReserveResult::reserved &&
              !ledger.begin_live_day(day,error) && ledger.snapshot().unresolved &&
              ledger.finish(Session::opening,"TEST.NQ",State::unknown,day,error) &&
              !ledger.begin_live_day(day,error), "late live start cannot hide a current reservation or unknown");
    }
    {
        Ledger ledger;
        check(ledger.open(path,day,error,true)==OpenResult::reconciliation_required &&
              ledger.begin_live_day(day,error) && !ledger.begin_live_day(day,error),
              "live start is one shot, even before a new submission");
        check(ledger.reserve(Session::opening,"NEW.NQ",10,day,error)==ReserveResult::reserved &&
              ledger.finish(Session::opening,"NEW.NQ",State::unknown,day,error) &&
              !ledger.begin_live_day(day,error) && ledger.snapshot().unresolved &&
              ledger.reserve(Session::opening,"OTHER.NQ",10,day,error)==ReserveResult::unresolved,
              "current unknown still stops new claims");
    }
    remove_test_file(path);
}

void live_same_day(const std::wstring& path) {
    constexpr auto entry = Session::opening;
    const std::string day = "2026-12-16";
    const std::string history = base_day + unknown_entry;
    std::string error;
    if (!write_test_file(path,history)) { check(false,"create unknown history"); return; }
    for (int run=0;run<2;++run) {
        Ledger ledger;
        check(ledger.open(path,day,error,true)==OpenResult::reconciliation_required &&
              ledger.snapshot().unresolved && !ledger.confirm_review(ledger.revision(),error) &&
              ledger.begin_live_day(day,error), "isolate prior unknown at startup only");
        const auto view = ledger.snapshot();
        check(view.available && !view.review_required && !view.unresolved && view.records.size()==1 &&
              view.records[0].held && view.records[0].state==State::unknown &&
              view.records[0].request_id=="R1" && view.records[0].order_number=="O1" &&
              !view.records[0].accepted_this_run &&
              ledger.reserve(entry,"CAPPED.NY",1,day,error)==ReserveResult::cap_reached &&
              ledger.reserve(entry,"OLD.NQ",10,day,error)==ReserveResult::duplicate,
              "held unknown retains identity, capacity and same-leg dedup without ownership");
    }
    check(exact_history(path,history+"LIVE_DAY 2026-12-16\n"),
          "reopening held history does not duplicate the boundary or resolve it");
    {
        Ledger ledger;
        check(ledger.open(path,day,error,true)==OpenResult::reconciliation_required &&
              ledger.snapshot().unresolved && ledger.reconcile(entry,"OLD.NQ",State::accepted,day,error) &&
              ledger.confirm_review(ledger.revision(),error) &&
              !ledger.begin_limit_cancel("OLD.NQ","O1",day,error) &&
              ledger.reserve(entry,"OLD.NQ",10,day,error)==ReserveResult::duplicate,
              "strict manual reconciliation preserves claim and does not adopt the old order");
    }
    remove_test_file(path);
}

void live_limit_restart(const std::wstring& path) {
    constexpr auto entry = Session::opening;
    const std::string day = "2026-12-16";
    const std::string history = base_day + pending_exit;
    std::string error;
    if (!write_test_file(path,history)) { check(false,"create pending limit history"); return; }
    {
        Ledger ledger;
        check(ledger.open(path,day,error,true)==OpenResult::reconciliation_required &&
              ledger.snapshot().unresolved && ledger.begin_live_day(day,error),
              "pending limit cancel can be isolated on restart");
        const auto view = ledger.snapshot();
        check(!view.unresolved && view.records.size()==1 && view.records[0].held &&
              view.records[0].cancel_pending && !view.records[0].accepted_this_run &&
              !ledger.begin_limit_cancel("OLD.NQ","O2",day,error,Session::closing) &&
              ledger.reserve(Session::closing,"OLD.NQ",10,day,error)==ReserveResult::duplicate,
              "pending exit cancel is not repeated or replaced");
        check(ledger.reserve(entry,"NEW.NY",10,day,error)==ReserveResult::reserved &&
              !ledger.remember_reference(entry,"NEW.NY",false,"R2",day,error) &&
              ledger.remember_reference(entry,"NEW.NY",false,"R3",day,error) &&
              ledger.remember_reference(entry,"NEW.NY",true,"O3",day,error) &&
              ledger.finish(entry,"NEW.NY",State::accepted,day,error) &&
              ledger.begin_limit_cancel("NEW.NY","O3",day,error) &&
              ledger.reserve(entry,"LATER.NY",10,day,error)==ReserveResult::unresolved &&
              ledger.finish_cancel(entry,"NEW.NY","O3",day,8,error) && !ledger.snapshot().unresolved,
              "old request ID stays unique and a new cancellation has an independent lifecycle");
    }
    {
        Ledger ledger;
        check(ledger.open(path,day,error,true)==OpenResult::reconciliation_required &&
              ledger.snapshot().unresolved && !ledger.confirm_review(ledger.revision(),error) &&
              !ledger.finish_cancel(entry,"NEW.NY","O3",day,8,error) &&
              ledger.finish_cancel(Session::closing,"OLD.NQ","O2",day,8,error) &&
              !ledger.snapshot().unresolved && ledger.confirm_review(ledger.revision(),error),
              "strict replay after a new cancel still requires the old cancel to be resolved");
    }
    {
        Ledger ledger;
        check(ledger.open(path,day,error,true)==OpenResult::reconciliation_required &&
              ledger.begin_live_day(day,error) && !ledger.snapshot().unresolved &&
              ledger.reserve(entry,"NEW.NY",10,day,error)==ReserveResult::duplicate,
              "both cancellation finals replay without reviving a claim");
    }
    remove_test_file(path);
}

void live_rollover(const std::wstring& path) {
    const std::string today = "2026-12-17";
    std::string error;
    for (const auto& tail : {unknown_entry, pending_exit}) {
        const auto prior = base_day + tail;
        if (!write_test_file(path,prior)) { check(false,"create prior day ledger"); return; }
        {
            Ledger ledger;
            check(ledger.open(path,today,error,true)==OpenResult::reconciliation_required &&
                  !ledger.advance_day(today,error) && ledger.begin_live_day(today,error) &&
                  ledger.active_day()==today && !ledger.snapshot().unresolved,
                  "new live day isolates prior unknown or pending cancellation");
        }
        check(exact_history(path,prior+"LIVE_DAY 2026-12-17\n"),
              "prior-day records are preserved exactly, no synthetic outcome");
        {
            Ledger ledger;
            check(ledger.open(path,today,error,true)!=OpenResult::error &&
                  ledger.begin_live_day(today,error) &&
                  ledger.reserve(Session::opening,"FRESH.NY",10,today,error)==ReserveResult::reserved &&
                  ledger.finish(Session::opening,"FRESH.NY",State::blocked,today,error),
                  "a new symbol remains eligible after cross-day replay");
        }
        remove_test_file(path);
    }
}

void invalid_live_history(const std::wstring& path) {
    std::string error;
    const auto held = unknown_entry + "LIVE_DAY 2026-12-16\n";
    const std::string invalid[] = {
        "LIVE_DAY 2026-12-16\n",
        "RESERVE 0 \"RAW.NY\"\nLIVE_DAY 2026-12-16\n",
        "RESERVE 0 \"RAW.NY\"\nLIVE_DAY 2026-12-17\n",
        unknown_entry + "DAY 2026-12-17\n",
        unknown_entry + "LIVE_DAY 2026-12-15\n",
        unknown_entry + "LIVE_DAY 2026-12-16 extra\n",
        unknown_entry + "LIVE_DAY 2026-12-17",
        held + "LIVE_DAY 2026-12-16\n",
        held + "DAY 2026-12-17\n",
        held + "RESERVE 0 \"OLD.NQ\"\n",
        held + "RESERVE 0 \"NEW.NQ\"\nREQUEST 0 \"NEW.NQ\" \"R1\"\n",
        held + "RESERVE 0 \"NEW.NQ\"\nREQUEST 0 \"NEW.NQ\" \"R4\"\nORDER 0 \"NEW.NQ\" \"O1\"\n"
    };
    for (const auto& tail : invalid) {
        if (!write_test_file(path,base_day+tail)) { check(false,"create invalid live history"); return; }
        {
            Ledger ledger;
            check(ledger.open(path,"2026-12-17",error,true)==OpenResult::error &&
                  !ledger.begin_live_day("2026-12-17",error), "malformed live history fails closed");
        }
        remove_test_file(path);
    }
}

void corruption(const std::wstring& path) {
    std::string error;
    const char* invalid[] = {
        "IMBALANCE_LEDGER 1\nDAY 2026-11-24\nRESERVE 0 \"AAA.NQ\"",
        "IMBALANCE_LEDGER 1\nDAY 2026-11-24\nACCEPT 0 \"AAA.NQ\"\n",
        "IMBALANCE_LEDGER 1\nDAY 2026-11-24\nRESERVE 0 \"AAA.NQ\"\n"
            "RESERVE 0 \"AAA.NQ\"\n",
        "IMBALANCE_LEDGER 1\nDAY 2026-11-24\nRESERVE 0 \"AAA.NQ\"\nDAY 2026-11-25\n"
    };
    for (const char* content : invalid) {
        if (!write_test_file(path, content)) {
            check(false, "create malformed ledger fixture");
            return;
        }
        {
            Ledger ledger;
            check(ledger.open(path, "2026-11-25", error) == OpenResult::error,
                  "malformed ledger fails closed");
        }
        remove_test_file(path);
    }
    const std::string accepted = "IMBALANCE_LEDGER 1\nDAY 2026-11-24\nRESERVE 0 \"A.NY\"\n"
        "REQUEST 0 \"A.NY\" \"R1\"\nORDER 0 \"A.NY\" \"O1\"\nACCEPT 0 \"A.NY\"\n";
    for (const auto* bad : {"LIMIT_CANCEL 0 \"A.NY\" \"O2\"\n", "LIMIT_CANCEL 1 \"A.NY\" \"O1\"\n",
                            "LIMIT_CANCEL 0 \"A.NY\" \"O1\"\nLIMIT_CANCEL 0 \"A.NY\" \"O1\"\n",
                            "TERMINAL 0 \"A.NY\" 5\nLIMIT_CANCEL 0 \"A.NY\" \"O1\"\n",
                            "LIMIT_CANCEL 0 \"A.NY\" \"O1\"\nRESERVE 0 \"OTHER.NY\"\n",
                            "LIMIT_CANCEL 0 \"A.NY\" \"O1\"\nDAY 2026-11-25\n"}) {
        if (!write_test_file(path,accepted+bad)) {
            check(false,"create malformed limit fixture");
            return;
        }
        {
            Ledger ledger;
            check(ledger.open(path,"2026-11-25",error)==OpenResult::error,"malformed limit replay fails closed");
        }
        remove_test_file(path);
    }
}

} // namespace

int main() {
    wchar_t exe[32768] = {};
    const DWORD length = GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
    if (length == 0 || length >= std::size(exe)) return 1;
    const std::wstring name(exe, length);
    const size_t slash = name.find_last_of(L'\\');
    if (slash == std::wstring::npos) return 1;
    const std::wstring directory = name.substr(0, slash + 1) + L"ledger_test_" +
                                   std::to_wstring(GetCurrentProcessId()) + L"_" +
                                   std::to_wstring(GetTickCount64());
    if (!CreateDirectoryW(directory.c_str(), nullptr)) {
        std::printf("FAIL: create ledger test directory: %lu\n", GetLastError());
        return 1;
    }
    const std::wstring paths[] = {directory + L"\\new.txt", directory + L"\\life.txt",
                                  directory + L"\\crash.txt", directory + L"\\threads.txt",
                                  directory + L"\\corrupt.txt"};
    check(trading_ledger::valid_day("2024-02-29") && !trading_ledger::valid_day("2025-02-29"),
          "calendar validation");
    std::string day, error;
    check(trading_ledger::eastern_day(day, error) && trading_ledger::valid_day(day),
          "Eastern trading day resolves");
    new_ledger(paths[0]);
    lifecycle(paths[1]);
    crash_recovery(paths[2]);
    concurrency(paths[3]);
    corruption(paths[4]);
    limit_cancels(directory + L"\\limit.txt");
    live_start_guards(directory + L"\\start.txt");
    live_same_day(directory + L"\\same-day.txt");
    live_limit_restart(directory + L"\\limit-restart.txt");
    live_rollover(directory + L"\\rollover.txt");
    invalid_live_history(directory + L"\\invalid-live.txt");
    if (!RemoveDirectoryW(directory.c_str())) {
        std::printf("FAIL: ledger test directory cleanup: %lu\n", GetLastError());
        ++failures;
    }
    std::printf("%s\n", failures ? "LEDGER TESTS FAILED" : "LEDGER TESTS PASSED");
    return failures ? 1 : 0;
}
