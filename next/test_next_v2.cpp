#define IMBALANCE_HISTORICAL_FIXTURES
#define IMBALANCE_AUTO_GUI
#include "auto_live.cpp"
#include <iostream>
#include <fstream>

namespace fs = std::filesystem;
using namespace trading_ledger;
using order_acceptance::Reply;

namespace {
int failures = 0, checks = 0;
void check(bool ok, const char* label) {
    ++checks;
    if (!ok) { ++failures; std::cerr << "FAIL " << label << '\n'; }
}

void clock_cases(const fs::path& root) {
    using Action = WindowClockCheck::Action;
    WindowClockCheck schedule;
    check(schedule.decide(121,700000,1,true,false)==Action::ready &&
          schedule.decide(120,700000,1,true,false)==Action::probe, "old sample before any window");
    check(WindowClockCheck{}.decide(120,700000,100000,true,false)==Action::ready, "recent startup is sufficient");
    check(WindowClockCheck{}.decide(900,700000,690000,false,false)==Action::probe &&
          WindowClockCheck{}.decide(900,700000,690000,false,true)==Action::block &&
          WindowClockCheck{}.decide(0,700000,690000,false,false)==Action::block, "idle correction only");
    schedule.retry_at=715000;
    check(schedule.decide(106,714999,1,true,false)==Action::wait &&
          schedule.decide(105,715000,1,true,false)==Action::probe &&
          schedule.decide(30,790000,1,true,false)==Action::block, "retry and cutoff");
    ClockGuard slow_limit;
    slow_limit.observe(80);
    check(!slow_limit.slow_warning(), "80 ms slow has not crossed warning threshold");
    slow_limit.observe(81);
    check(slow_limit.slow_warning() && slow_limit.start_margin(), "slow warning below startup limit");
    check(stripchart_offset("Header\r\n09:26:00, -04.2120000s\r\n") == -4212, "PC ahead");
    check(stripchart_offset("09:26:00, +04,2180000s") == 4218, "PC behind with decimal comma");
    check(stripchart_offset("09:26:00, +00.0000000s") == 0, "exact offset");
    check(stripchart_offset("09:26:00, -00.2500001s") == -251, "do not truncate over-limit offset");
    for (const char* bad : {"", "timeout", "09:26:00, error: 0x800705B4", "t, -00.001s",
                            "t, +00.0000000s\nfailed", "t, +00.000?000s", "t, 00.0000000s"})
        check(!stripchart_offset(bad), "unusable time sample");
    ClockGuard bounds;
    bounds.observe(-250);
    check(bounds.within(0) && !bounds.within(1) && bounds.within(-500) && !bounds.within(-501),
          "offset and elapsed time have opposite signs");
    ClockGuard correction;
    check(!correction.within(-269), "unmeasured clock has no correction credit");
    correction.observe(-175);
    check(correction.within(-269) && !correction.within(76), "normal backward slew towards accurate time");
    correction.observe(-5);
    check(!correction.within(-269), "must honor the closest sample too");
    ClockGuard slow;
    slow.observe(175);
    check(slow.within(269) && !slow.within(-76), "normal forward slew towards accurate time");
    bounds.observe(250);
    check(bounds.within(0) && !bounds.within(-1), "all measurements must agree with limit");
    check(!bounds.start_margin(), "do not start without timer headroom");
    ClockGuard margin;
    margin.observe(218);
    margin.observe(-218);
    check(margin.start_margin() && margin.within(-32) && margin.within(32) &&
          !margin.within(-33) && !margin.within(33), "32 ms margin without widening the runtime limit");
    trade_audit::Log audit;
    check(audit.open(root/"clock"), "clock audit");
    {
        using State=ClockReading::State;
        using Outcome=auto_live_runtime::StartOutcome;
        const auto report=[&](std::optional<long long> first, std::optional<long long> second,
                              std::optional<long long> third, State expected, long long ms, bool exits=true) {
            ClockGuard guard;
            std::atomic_bool cancel{false};
            std::ostringstream out;
            auto_live_runtime::Interaction ui{cancel,out,{},{}};
            const std::optional<long long> values[]={first,second,third};
            int calls=0,updates=0;
            ClockReading seen{};
            ui.clock_report=[&](ClockReading r){ ++updates; seen=r; };
            const bool ok=clock_preflight(guard,exits,cancel,audit,out,
                [&](const char*,const std::atomic_bool&){return values[calls++];},false,&ui);
            const bool blocked=expected==State::offset || expected==State::conflict;
            const auto outcome=blocked ? Outcome::clock_offset : expected==State::unavailable && exits ?
                Outcome::clock_unverified : Outcome::none;
            check(updates==1 && seen.state==expected && seen.server_minus_pc_ms==ms &&
                  calls==(first && second ? 2 : 3) && ui.outcome==outcome &&
                  ok==(outcome==Outcome::none),"R62: live and displayed clock decision agree");
            if (expected==State::offset) check(out.str().find(ms<0 ? "is fast" : "is slow")!=std::string::npos,
                                             "R62: signed offset translated to PC direction");
        };
        report(-454,-455,{},State::offset,-455);
        report({},{},-458,State::offset,-458);
        report({},-456,-455,State::offset,-456);
        report(218,0,{},State::quote_risk,218);
        report(219,0,{},State::offset,219,false);
        report(-218,0,{},State::in_range,-218);
        report(0,-219,{},State::offset,-219);
        report(-450,451,{},State::conflict,451);
        report({},{},{},State::unavailable,0);
        report({},{},{},State::unavailable,0,false);
        report(0,0,{},State::in_range,0);
        check(clock_reading(ClockGuard{},false).state==State::step &&
              auto_live_runtime::clock_start_limit_ms()==218,"R62: step distinct from skew");
    }
    const auto probe = [&](bool exits, std::optional<long long> a, std::optional<long long> b,
                           bool expected, const char* message, bool cancel = false) {
        std::atomic_bool stop{false};
        std::ostringstream out;
        ClockGuard guard;
        int calls = 0;
        const bool allowed = clock_preflight(guard,exits,stop,audit,out,
            [&](const char*,const std::atomic_bool&) {
                stop = cancel;
                return ++calls == 1 ? a : b;
            });
        const bool active = expected && exits;
        check(allowed == expected && calls == (cancel ? 1 : (a && b ? 2 : 3)) &&
            guard.fill_tolerance.early_ms == (active && (a.value_or(100)<100 || b.value_or(100)<100) ? 250 : 0) &&
            guard.fill_tolerance.late_ms == (active && (a.value_or(-100)>-100 || b.value_or(-100)>-100) ? 250 : 0) &&
            out.str().find(message) != std::string::npos,"preflight decision and diagnostic");
    };
    probe(true,-4212,-4218,false,"-4218 ms");
    probe(true,4200,0,false,"4200 ms");
    probe(false,0,-4250,false,"Not armed");
    probe(true,{}, {},false,"NTP");
    probe(false,{}, {},true,"WARNING");
    probe(true,{},15,true,"");
    probe(true,0,0,true,"");
    probe(true,{},0,true,"");
    probe(true,100,218,true,"");
    probe(false,81,0,true,"over 80 ms slow");
    probe(true,-218,-100,true,"");
    probe(true,-99,-99,true,"");
    probe(true,99,99,true,"");
    probe(true,-5,{},true,"");
    probe(true,-218,-1,true,"");
    probe(true,100,-5,true,"");
    probe(true,100,{},false,"",true);
    probe(true,0,-10,true,"");
    probe(true,0,0,false,"",true);
    probe(true,218,-218,true,"");
    probe(true,219,0,false,"218 ms");
    probe(true,-219,{},false,"218 ms");
    probe(false,0,240,false,"218 ms");
    probe(false,0,-15,true,"");
    trade_audit::Log unavailable;
    std::atomic_bool stop{false};
    ClockGuard guard;
    std::ostringstream failure;
    for (const int value : {15,219}) {
        const bool ok=clock_preflight(guard,true,stop,audit,failure,
            [value](const char* host,const std::atomic_bool&) -> std::optional<long long> {
                if (std::string(host)=="time.cloudflare.com") return value;
                return {};
            });
        check(ok==(value==15) && guard.measured && guard.low==value && guard.high==value,
              "fallback sample and limit");
    }
    guard.fill_tolerance = {250,250};
    check(!clock_preflight(guard,true,stop,unavailable,failure,
              [](const char*,const std::atomic_bool&){return std::optional<long long>{100};}) &&
          guard.fill_tolerance.maximum() == 0 && failure.str().find("Not armed.") != std::string::npos &&
          failure.str().find("trade audit") != std::string::npos, "clock audit failure visible and blocks start");
    std::ifstream records(audit.path());
    const std::string data((std::istreambuf_iterator<char>(records)),{});
    check(data.find("\"fill_tolerance_ms\":\"250\"") != std::string::npos &&
          data.find("\"fill_tolerance_ms\":\"0\"") != std::string::npos &&
          data.find("\"startup_limit_ms\":\"218\"") != std::string::npos, "clock policy captured");
    for (const auto* pair : {"\"fill_early_ms\":\"0\",\"fill_late_ms\":\"0\"",
                             "\"fill_early_ms\":\"250\",\"fill_late_ms\":\"0\"",
                             "\"fill_early_ms\":\"0\",\"fill_late_ms\":\"250\"",
                             "\"fill_early_ms\":\"250\",\"fill_late_ms\":\"250\""})
        check(data.find(pair) != std::string::npos,"directional clock audit");
}

void slow_clock_cases() {
    using namespace auction_exit;
    int clock = 33960500;
    ExecutionTimes measured{[&] { return clock; }};
    measured.tolerance = {0,250};
    check(measured.start(false), "slow clock IOC guard");
    FillHistory lines{{1,{L"20261214-09:26:00.499",L"B",10,true}}};
    check(!measured.covers(lines,false,clock), "slow clock does not excuse pre-send execution");
    for (const bool closing : {false,true}) {
        if (closing) {
            clock += 100;
            check(measured.start(true), "slow clock exit guard");
        }
        const auto received = clock;
        Reply report{200,true,""};
        report.transactions_et_ms = received;
        clock += 25;
        const auto saved = measured;
        const auto boundary = [&](int delta) {
            lines.at(1).stamp = L"20261214-09:26:00." + std::to_wstring(received%1000 + delta);
            return saved.covers(lines,closing,saved.receipt(report));
        };
        check(boundary(1), "slow PC +1 ms");
        check(boundary(250), "slow PC inclusive receipt bound");
        check(!boundary(251), "audit delay cannot extend receipt bound");
        check(!saved.covers(lines,closing,received-1), "receipt before local send invalid");
    }
    for (const int invalid : {-1,251}) {
        measured.tolerance.late_ms = invalid;
        check(!measured.start(true) && !measured.covers(lines,true,clock), "invalid late tolerance");
    }
}

void execution_report_cases() {
    using namespace auction_exit;
    int clock = 33960500; // 09:26:00.500 ET
    ExecutionTimes times{[&] { return clock; }};
    FillHistory fills_seen{{1,{L"20261214-09:26:00.500",L"B",10,true}}};
    check(!times.covers(fills_seen,false,clock), "no dispatch timestamp");
    check(times.start(false) && times.covers(fills_seen,false,clock), "same millisecond fill");
    fills_seen.at(1).stamp = L"20261214-09:26:00.499";
    check(!times.covers(fills_seen,false,clock), "IOC before dispatch");
    auto verified = times;
    verified.tolerance.early_ms = 250;
    fills_seen.at(1).stamp = L"20261214-09:26:00.250";
    check(verified.covers(fills_seen,false,clock), "verified IOC at early boundary");
    fills_seen.at(1).stamp = L"20261214-09:26:00.249";
    check(!verified.covers(fills_seen,false,clock), "too early by one millisecond");
    verified.tolerance.early_ms = 251;
    check(!verified.covers(fills_seen,false,clock), "cannot expand early bound beyond clock limit");
    verified.tolerance.early_ms = 250;
    fills_seen.at(1).stamp = L"20261214-09:26:00.501";
    check(!verified.covers(fills_seen,false,clock), "no future tolerance");
    Reply report{200,true,""};
    report.transactions_et_ms = clock;
    clock += 50;
    check(!times.covers(fills_seen,false,times.receipt(report)), "audit delay cannot legitimize future fill");
    check(times.start(true) && !times.covers(fills_seen,true,clock), "exit before its own dispatch");
    check(verified.start(true) && verified.covers(fills_seen,true,clock), "verified exit within bound");
    auto later = verified;
    fills_seen.at(1).stamp = L"20261214-09:26:00.300";
    check(later.covers(fills_seen,true,clock), "later polling retains the exit tolerance");
    fills_seen.at(1).stamp = L"20261214-09:26:00.299";
    check(!later.covers(fills_seen,true,clock), "later polling still uses the exit send time");
    auto polling = times;
    fills_seen.at(1).stamp = L"20261214-09:26:00.551";
    check(!polling.covers(fills_seen,true,clock), "future exit on poll");
    ++clock;
    check(polling.covers(fills_seen,true,clock), "poll includes exact receipt boundary");
    clock = -1;
    check(!polling.start(true) && !polling.covers(fills_seen,true,clock), "invalid clock");
    for (const std::string flags : {" Success=\"false\"", " Errors=\"failed\"", " eRroR=\"failed\"",
             " Success=\"true\" success=\"true\"", " xmlns:q=\"urn:test\" q:Success=\"false\""}) {
        check(!position({200,true,"<Positions"+flags+"/>"},"TEST","A.NQ"), "failed positions not flat");
        check(!no_working_order({200,true,"<Orders"+flags+"/>"},"A.NQ"), "failed orders not clear");
    }
    check(no_working_order({200,true,"<Orders Success=\"true\" Errors=\"\"/>"},"A.NQ"), "empty orders");
    const std::string xml = "<Response><Success>true</Success><Content/>";
    for (const std::string bad : {xml+"<Errors/></Response><extra/>",xml+"<Errors/></Response",
        "<?xml garbage?>"+xml+"<Errors/></Response>",xml+"<Errors id=\"bad\"/></Response>",
        xml+"<Success>false</Success><Errors/></Response>",xml+std::string("<Errors/></Response>")+'\0'+"bad"})
        check(!feed_reply_confirmed({200,true,bad}), "invalid feed envelope");
    for (const std::string body : {"<Feed>", "<Feed></Other>", "<Feed Success=\"false\"/>",
            "<Feed><Success>false</Success></Feed>", "<Feed><Error>failed</Error></Feed>"})
        check(!feed_reply_confirmed({200,true,"<Response><Success>true</Success><Content>"+body+
            "</Content><Errors/></Response>"}), "invalid feed content");
    check(feed_reply_confirmed({200,true,xml+"<Errors/></Response>"}), "valid feed control");
}

void decimal_limits() {
    market::Row row;
    simulation::Settings settings;
    const auto price = [&](double base, double pct, double fixed, double buy, double sell) {
        settings.cushion_pct = pct;
        settings.cushion_abs = fixed;
        row.auction = base;
        double limit = 0;
        row.side = "B";
        check(simulation::price_for(row,settings,limit) && limit == buy, "decimal buy ceiling");
        row.side = "S";
        check(simulation::price_for(row,settings,limit) && limit == sell, "decimal sell floor");
    };
    price(263400,0.01,0,263426.34,263373.66);
    price(0.99990001,0.01,0,1.01,0.99);
    price(1.00010001,0.01,0,1.01,0.99);
    price(100,0.01,0.010000000001,100.02,99.98);
    price(10,0.5,0.03,10.05,9.95);
    price(1,0,1e-250,1.01,0.99);
    price(10.101,0,0,10.101,10.101);
}

void ledger_cases(const fs::path& root) {
    const auto shared = root / "profile";
    const auto old = root / "installation1";
    const auto other = root / "installation2";
    fs::create_directory(old);
    fs::create_directory(other);
    const auto file = old / "live_desk_TEST.txt";
    const std::string day = "2026-12-10";
    std::string why;
    {
        Ledger legacy;
        check(legacy.open(file.wstring(), day, why) == OpenResult::ready, "legacy created");
        check(legacy.reserve(Session::opening, "A.NQ", 1, day, why) == ReserveResult::reserved &&
              legacy.finish(Session::opening, "A.NQ", State::blocked, day, why), "existing claim");
    }
    const auto file_bytes = [&] {
        std::ifstream input(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    };
    const auto original = file_bytes();
    {
        live_session::LedgerBinding a, b;
        Ledger x, y;
        check(a.open_at(shared, {old}, "TEST", x, day, why) == OpenResult::reconciliation_required,
              "old file pinned without clearing claim");
        check(b.open_at(shared, {other}, "TEST", y, day, why) == OpenResult::error, "parallel copy blocked");
    }
    {
        live_session::LedgerBinding a;
        Ledger x;
        check(a.open_at(shared, {other}, "TEST", x, day, why) == OpenResult::reconciliation_required &&
              x.confirm_review(x.snapshot().revision, why) &&
              x.reserve(Session::opening, "A.NQ", 10, day, why) == ReserveResult::duplicate,
              "another installation still sees same-day claim");
    }
    check(!original.empty() && original == file_bytes(), "old bytes unchanged after review and duplicate check");
    fs::copy_file(file, other / file.filename());
    {
        live_session::LedgerBinding a;
        Ledger x;
        check(a.open_at(shared, {other}, "TEST", x, day, why) == OpenResult::error,
              "conflicting legacy copy blocked");
    }
    fs::rename(file, old / "moved.txt");
    {
        live_session::LedgerBinding a;
        Ledger x;
        check(a.open_at(shared, {}, "TEST", x, day, why) == OpenResult::error && !fs::exists(file),
              "missing pinned ledger never recreated");
    }
}

void ledger_startup_cases(const fs::path& root) {
    using auto_live_runtime::StartOutcome;
    auto_live::Plan open;
    open.opening = true;
    open.window = {9 * 3600 + 25 * 60, 9 * 3600 + 30 * 60};
    const SYSTEMTIME before{2026,12,4,17,9,23,45,326}, during{2026,12,4,17,9,27,48,105};
    const SYSTEMTIME cutoff{2026,12,4,17,9,30,0,0}, late{2026,12,4,17,9,37,53,177};
    check(check_start_window(open,before,true)==StartOutcome::none &&
          check_start_window(open,during,true)==StartOutcome::none, "time gate permits pre-open and in-window checks");
    check(check_start_window(open,cutoff,true)==StartOutcome::window_ended &&
          check_start_window(open,late,true)==StartOutcome::window_ended &&
          check_start_window(open,late,false)==StartOutcome::clock_or_window, "expired ET window distinct from bad clock");
    const auto file = (root / "startup_mock.txt").wstring();
    const std::string day = "2026-12-16", next = "2026-12-17", symbol = "MOCK.NQ";
    std::string error;
    trade_audit::Log audit;
    check(audit.open(root / "startup_audit"), "isolated ledger startup audit");
    std::atomic_bool stop{false};
    std::ostringstream out;
    bool prompted = false, switched = false;
    auto_live_runtime::Interaction ui{stop,out,
        [&](const auto&,const auto&) { prompted=true; return false; },{}};
    ui.take_feed = [&] { switched=true; return false; };
    check(execute(0,nullptr,audit,ui)==2 && ui.outcome==StartOutcome::blocked && out.str().empty(),
          "opening UI without explicit enable cannot start validation");
    ui.outcome = StartOutcome::none;
    ui.direct_enable = true;
    stop = true;
    wchar_t title[] = L"fixture";
    wchar_t* argv[] = {title};
    check(execute(1,argv,audit,ui)==2 && !ui.direct_enable && !prompted && !switched,
          "invalid setup consumes click without a prompt or feed handoff");
    stop = false;
    {
        using live_session::InstallationCheck;
        using Issue = live_session::InstallationIssue;
        check(live_session::release_hint(root / "Dev_20261217_R47" / "Live")=="R47 " &&
              live_session::release_hint(root / "Dev_20261217_Rsecret" / "Live").empty() &&
              live_session::release_hint(root / "Private" / "Live").empty(), "only release tags in process hints");
        Ledger unopened;
        for (const auto& problem : {
            InstallationCheck{Issue::other_copy,7001,"R47 ImbalanceNextLive.exe (PID 7001)"},
            InstallationCheck{Issue::retired,7002,"ImbalanceTradingDesk.exe (PID 7002)"},
            InstallationCheck{Issue::unverified,7003,"ImbalanceLedgerReview.exe (PID 7003)",ERROR_ACCESS_DENIED},
            InstallationCheck{Issue::scan_failed,0,{},ERROR_PARTIAL_COPY}}) {
            ui.outcome=StartOutcome::none;
            ui.blocker.clear();
            out.str("");
            error=problem.message();
            const bool conflict=problem.issue==Issue::other_copy || problem.issue==Issue::retired;
            check(!begin_live_day(OpenResult::error,unopened,day,error,audit,ui,problem) &&
                  ui.outcome==(conflict ? StartOutcome::other_live_copy : StartOutcome::installation_unverified) &&
                  !ui.blocker.empty() && (problem.label.empty() || ui.blocker==problem.label) &&
                  out.str().find(error)!=std::string::npos && out.str().find("ledger")==std::string::npos &&
                  !switched && !prompted && !fs::exists(file), "pre-file block is not a ledger error");
        }
        ui.blocker.clear();
    }
    const auto start = [&](Ledger& ledger, const std::string& date, bool existing, bool expected, const char* label) {
        ui.outcome = StartOutcome::none;
        const auto opened = ledger.open(file,date,error,existing);
        const bool proceed = begin_live_day(opened,ledger,date,error,audit,ui);
        check(proceed == expected && ui.outcome == (expected ? StartOutcome::none : StartOutcome::ledger_unavailable) &&
              !prompted && !switched, label);
    };
    {
        Ledger ledger;
        start(ledger,day,false,true,"new ledger starts with no dialog");
        Ledger busy;
        start(busy,day,true,false,"live ledger still requires exclusive ownership");
        check(ledger.reserve(Session::opening,symbol,1,day,error)==ReserveResult::reserved,
              "reserve isolated startup claim");
        check(ledger.finish(Session::opening,symbol,State::unknown,day,error),"persist unknown without receipt");
        check(!ledger.begin_live_day(day,error) && ledger.snapshot().unresolved &&
              ledger.reserve(Session::opening,"NEW.NQ",2,day,error)==ReserveResult::unresolved,
              "an unknown in the running strategy stops dispatch");
    }
    {
        Ledger ledger;
        start(ledger,next,true,true,"prior-day UNKNOWN no longer blocks enable");
        check(out.str().find("Earlier orders today")==std::string::npos,"no held-order warning after rollover");
        const auto saved = ledger.snapshot();
        check(saved.day==next && saved.records.empty() && !saved.review_required && !saved.unresolved,
              "prior-day UNKNOWN not imported as a current order");
        check(ledger.reserve(Session::opening,symbol,2,next,error)==ReserveResult::reserved,
              "crash recovery fixture");
    }
    {
        Ledger ledger;
        start(ledger,next,true,true,"same-day recovered reservation needs no historical dialog");
        check(out.str().find("Earlier orders today are unresolved.")!=std::string::npos &&
              out.str().find("outside this run's fill limits and automatic cancels")!=std::string::npos &&
              !prompted,"same-day warning is informational only");
        const auto saved = ledger.snapshot();
        check(!saved.unresolved && !saved.review_required && saved.records.size()==1 &&
              saved.records.front().held && saved.records.front().state==State::unknown,
              "held record is not promoted to accepted or rejected");
        check(ledger.reserve(Session::opening,symbol,2,next,error)==ReserveResult::duplicate,
              "same-day claim survives direct enable");
        check(ledger.reserve(Session::opening,"SKIP.NQ",2,next,error)==ReserveResult::reserved &&
              ledger.finish(Session::opening,"SKIP.NQ",State::rejected,next,error),
              "other symbols can proceed");
    }
    {
        Ledger ledger;
        start(ledger,next,true,true,"repeated startup needs no review");
        check(ledger.snapshot().records.size()==2 &&
              ledger.reserve(Session::opening,"SKIP.NQ",3,next,error)==ReserveResult::duplicate,
              "rejected claim is retained too");
    }
    {
        Ledger ledger;
        start(ledger,day,true,false,"future ledger day still blocks");
    }
    std::ifstream stream(fs::path(file),std::ios::binary);
    const std::string body((std::istreambuf_iterator<char>(stream)),{});
    check(body.find("UNKNOWN 0 \"MOCK.NQ\"\nLIVE_DAY 2026-12-17\n")!=std::string::npos &&
          body.find("RESOLVE_")==std::string::npos && !prompted && !switched,
          "append-only history with no invented resolution");
}

void timing_and_feed() {
    FeedStats stats;
    for (const auto tick : {100ULL,5000ULL,100ULL}) auto_live::record_latest(stats.usable,tick);
    check(stats.usable.load()==5000,"telemetry retains newest effective tick across corrections");
    auto_live::Plan p;
    p.window = {57300,57600};
    p.exit.cutoff = p.window.end_second;
    p.exit.kind = "LOC";
    SYSTEMTIME et{2026,12,4,10,15,59,54,999};
    check(!auto_live::entry_timing(p, et, 2000), "reserve available");
    check(auto_live::entry_timing(p, et, 2001) != nullptr, "insufficient quote budget");
    et.wSecond = 55;
    check(auto_live::entry_timing(p, et, 0) != nullptr, "entry blocked before exit cutoff");
    p.exit.kind = "MOC";
    check(auto_live::entry_timing(p, et, 0) != nullptr, "market auction also reserves time");
    p.exit.kind.clear();
    check(!auto_live::entry_timing(p, et, 4900), "ordinary workflow unchanged");
    auto_live::FeedRows feed;
    auto_live::Arrivals snap;
    size_t seen = 0;
    market::Row row{"TEST.NQ","B","Q",100,1.99,1.99,{}};
    row.market_time = "15:55:00.500";
    check(feed.ingest(row, 100) && feed.copy_changed(seen,snap), "first quote");
    const auto old = snap.at(row.symbol);
    row.market_time.clear();
    check(feed.ingest(row, 101) && feed.copy_changed(seen,snap) &&
          !feed.still_current(old) && !snap.at(row.symbol).usable, "missing time quarantines snapshot");
    row.market_time = "15:54:00.500";
    check(feed.ingest(row, 102) && !feed.copy_changed(seen,snap), "timestamp regression cannot revive");
    row.market_time = "15:55:00.501";
    check(feed.ingest(row, 103) && feed.copy_changed(seen,snap) && snap.at(row.symbol).usable,
          "new time releases quarantine");
    const auto fresh = snap.at(row.symbol);
    ULONGLONG effective = 0;
    check(feed.ingest(row,8000,nullptr,-1,&effective) && !feed.copy_changed(seen,snap) &&
        effective==103 && feed.still_current(fresh), "identical repeat preserves revision and age");
    row.auction = 2.01;
    check(feed.ingest(row,8001) && feed.copy_changed(seen,snap) && !feed.still_current(fresh) &&
        snap.at(row.symbol).tick==103, "same-time price correction invalidates without renewing freshness");
    check(feed.ingest(row,8002,nullptr,auto_live::market_ms(row.market_time)+5001) &&
        feed.copy_changed(seen,snap) && !snap.at(row.symbol).usable,"stale identical repeat quarantined");
    check(feed.ingest(row,8003) && !feed.copy_changed(seen,snap) && !snap.at(row.symbol).usable,
        "repeat cannot undo quarantine");
    row.market_time = "15:55:00.502";
    check(feed.ingest(row,8004) && feed.copy_changed(seen,snap) && snap.at(row.symbol).usable,
        "new time releases quarantine after repeat");
    row.market_time = "25:00:00.000";
    check(feed.ingest(row, 8001) && feed.copy_changed(seen,snap) && !snap.at(row.symbol).usable,
          "bad time quarantine");
}

// Synthetic Axiom 0.54 responses. Keep request IDs and order numbers distinct.
const std::string kEntryOrder = "FIXTURE_00000001M17E4C0100000";
const std::string kExitOrder = "FIXTURE_00000002M17E4C0100000";

Reply axiom(const std::string& content) {
    return {200, true, "<Response><Success>true</Success><Content>" + content +
        "</Content><Errors></Errors></Response>"};
}

Reply axiom_state(int state) {
    static const char* names[] = {"", "Holding", "Pending", "Accepted", "Part Filled", "Part Cancelled",
                                  "Multi Filled", "Filled", "Cancelled", "Rejected", "Junked"};
    if (state <= 0 || state > 10) return {};
    const auto fills = state == 6 ? "2" : (state == 4 || state == 5 || state == 7) ? "1" : "0";
    return axiom("<OrderState state=\"" + std::to_string(state) + "\" description=\"" +
                 names[state] + "\" fillCount=\"" + fills + "\" />");
}

std::string positions_xml(int shares = 0, const std::string& account = "ACCOUNT") {
    std::string body = R"(<Trader id="FIXTURE"><Region id="1">)";
    if (shares) {
        body += R"(<Position Symbol="FIX.NQ" AssetClass="1" Volume=")" + std::to_string(shares) +
            "\" Side=\"" + (shares > 0 ? "B" : "S") + "\" Account=\"" + account + "\" AveragePrice=\"10.00\" />";
    }
    return body + R"(</Region><Region id="2"></Region></Trader>)";
}

void repeated_during_dispatch(const fs::path& root) {
    const std::string user="FIXTURE", day="2026-12-10";
    auto_live::Plan plan;
    plan.settings.shares=10;
    plan.max_dollars=1000;
    plan.buy="MOCK Buy MOCK Limit IOC";
    plan.sell="MOCK Sell->Short MOCK Limit IOC";
    for (bool correction : {false,true}) {
        auto_live::FeedRows feed;
        auto_live::Arrivals cache;
        size_t revision = 0;
        market::Row row{"FIX.NQ","B","Q",1200,10.0,10.0,{}};
        row.market_time="09:29:01.000";
        check(feed.ingest(row,GetTickCount64()) && feed.copy_changed(revision,cache),"dispatch quote");
        Ledger ledger;
        std::string error;
        check(ledger.open((root/(correction?"changed":"repeat")).wstring(),day,error)==OpenResult::ready,
            "repeat test ledger");
        int sends=0;
        auto mock=[&](const std::string& path)->Reply {
            if (path.find("/ExecuteOrder?")==0) { ++sends; return axiom("7000001"); }
            if (path==trading_desk::order_number_path("7000001")) return axiom(kEntryOrder);
            if (path==trading_desk::state_path(kEntryOrder)) return axiom_state(6);
            return {};
        };
        auto link=[&](auto dispatch,std::string&,const std::string&){
            return dispatch(mock,[&](){
                if (correction) row.paired=30;
                return feed.ingest(row,GetTickCount64());
            });
        };
        auto eligible=[&](const auto_live::Arrival& item)->const char*{
            return feed.still_current(item)?nullptr:"quote_replaced";
        };
        auto_live::Runner runner(plan,user);
        std::ostringstream output;
        const bool proceed=runner.process(cache,ledger,day,link,eligible,output);
        const auto snap=ledger.snapshot();
        check(proceed && runner.skips.unsent==(correction?1ULL:0ULL) && sends==(correction?0:1) && !snap.unresolved && snap.records.size()==1 &&
            snap.records.front().state==(correction?State::blocked:State::accepted),
            "identical packet allows one send but a changed packet blocks after reservation");
        feed.copy_changed(revision,cache);
        auto_live::Runner again(plan,user);
        check(again.process(cache,ledger,day,link,eligible,output) && sends==(correction?0:1),
            "retained claim prevents a second dispatch");
    }
}

void direct_enable_dispatch(const fs::path& root) {
    const std::string day = "2026-12-17";
    const auto file = (root/"direct_enable_mock.txt").wstring();
    std::string error;
    {
        Ledger old;
        check(old.open(file,day,error)==OpenResult::ready &&
              old.reserve(Session::opening,"OLD.NQ",5,day,error)==ReserveResult::reserved &&
              old.finish(Session::opening,"OLD.NQ",State::unknown,day,error),"stopped run with unknown");
    }
    Ledger ledger;
    check(ledger.open(file,day,error,true)==OpenResult::reconciliation_required &&
          ledger.begin_live_day(day,error),"direct same-day restart");
    auto_live::Plan plan;
    plan.settings.shares=10;
    plan.max_dollars=1000;
    plan.buy="MOCK Buy MOCK Limit IOC";
    plan.sell="MOCK Sell->Short MOCK Limit IOC";
    plan.filter.top_n=1;
    auto_live::Runner runner(plan,"FIXTURE");
    runner.retain_claims(ledger.snapshot());
    int connects=0, sends=0;
    auto mock=[&](const std::string& path)->Reply {
        if (path.find("/ExecuteOrder?")==0) { ++sends; return axiom("7000001"); }
        if (path==trading_desk::order_number_path("7000001")) return axiom(kEntryOrder);
        if (path==trading_desk::state_path(kEntryOrder)) return axiom_state(6);
        return {};
    };
    auto link=[&](auto dispatch,std::string&,const std::string&) {
        ++connects;
        return dispatch(mock,[] {return true;});
    };
    auto eligible=[](const auto_live::Arrival&)->const char* { return nullptr; };
    market::Row row{"OLD.NQ","B","Q",1200,10.0,10.0,{}};
    auto_live::Arrivals rows{{row.symbol,{row,GetTickCount64(),1}}};
    std::ostringstream output;
    check(runner.process(rows,ledger,day,link,eligible,output) && !connects && !sends,
          "old symbol skipped without any account query or retry");
    row.symbol="FIX.NQ";
    rows.clear();
    rows.emplace(row.symbol,auto_live::Arrival{row,GetTickCount64(),2});
    check(runner.process(rows,ledger,day,link,eligible,output) && connects==1 && sends==1 &&
          ledger.accepted(Session::opening)==1,"eligible fresh symbol dispatched to mock");
    check(runner.process(rows,ledger,day,link,eligible,output) && connects==1 && sends==1,
          "fresh quote cannot repeat this run's submission");
}

void dispatch_cases(const fs::path& root) {
    const std::string user="FIXTURE", day="2026-12-10";
    std::string error;
    auto_live::Plan p;
    p.max_dollars=1000;
    p.settings.shares=10;
    p.settings.cushion_abs=0.05;
    p.buy="MOCK Buy MOCK Limit IOC";
    p.sell="MOCK Sell->Short MOCK Limit IOC";
    p.filter.top_n=1;
    p.max_price_units=2*auto_live::kPriceScale;
    market::Row row{"NEW.NQ","B","Q",100,1.99,1.99,{}};
    auto older = row;
    older.symbol="OLD.NQ"; older.size=200;
    auto_live::Arrivals rows{{row.symbol,{row,GetTickCount64(),2}},{older.symbol,{older,0,1}}};
    int calls = 0, checks_before_send = 0;
    bool invalidate = false;
    auto connect = [&](auto dispatch, std::string&, const std::string&) {
        auto exchange = [&](const std::string&) -> Reply { ++calls; return {}; };
        return dispatch(exchange, [] {return true;});
    };
    auto validate = [&](const auto_live::Arrival& a) -> const char* {
        if (a.row.symbol == older.symbol) return "stale";
        if (invalidate && ++checks_before_send == 4) return "quote_replaced";
        return nullptr;
    };
    std::ostringstream out;
    auto run = [&](Ledger& ledger) {
        auto_live::Runner runner(p,user);
        runner.minimum_tick = 1;
        return runner.process(rows,ledger,day,connect,validate,out);
    };
    const auto path = (root / "test.txt").wstring();
    {
        Ledger ledger;
        check(ledger.open(path,day,error)==OpenResult::ready, "test ledger");
        check(run(ledger) && !calls && ledger.snapshot().records.empty(),"fixed top cannot promote");
        p.fresh_top = true;
        check(run(ledger) && !calls && ledger.snapshot().records.empty(),"1.99 plus 0.05 exceeds 2.00 cap");
        p.max_price_units=204000000;
        invalidate=true;
        check(run(ledger) && checks_before_send==4 && !calls && !ledger.snapshot().unresolved &&
              ledger.snapshot().records.size()==1 && ledger.snapshot().records.front().state==State::blocked,
              "last guard no send classified BLOCK not UNKNOWN");
        invalidate=false;
        check(run(ledger) && !calls,"blocked claim retained");
        rows.erase(row.symbol);
        row.symbol="LOST.NQ";
        rows.emplace(row.symbol,auto_live::Arrival{row,GetTickCount64(),3});
        check(!run(ledger) && calls==1 && ledger.snapshot().unresolved,"lost reply held");
    }
    Ledger reopened;
    check(reopened.open(path,day,error)==OpenResult::reconciliation_required && reopened.snapshot().unresolved &&
          !run(reopened) && calls==1,"no retry after restart");
}

void risk_options(const fs::path& root) {
    const auto ini = (root / "strategy.ini").wstring();
    preview_config::Config cfg;
    cfg.strategies.front().filter.market = "NYSE";
    std::string error;
    check(preview_config::save(ini,cfg,error),"save synthetic strategy");
    std::vector<std::wstring> values{L"test",L"close",L"--settings",ini,L"--window-et",L"15:55-16:00",
        L"--max-notional",L"1000",L"--max-price",L"2.00000001",L"--fresh-top",L"on",L"--auction-exit",
        L"strategy",L"--exit-reserve",L"7"};
    std::vector<auto_live::Plan> plans;
    auto parse = [&] {
        plans.clear();
        std::vector<wchar_t*> args;
        for (auto& value : values) args.push_back(value.data());
        unsigned short port=0;
        return parse_options(static_cast<int>(args.size()),args.data(),plans,port,error);
    };
    check(parse() && plans.size()==1 && plans.front().exit.requested &&
        plans.front().max_price_units == 200000001 && plans.front().fresh_top &&
        plans.front().rerank && plans.front().exit_reserve_sec==7,"risk options and mandatory rank recheck");
    values.insert(values.end(), {L"--rerank", L"on"});
    check(parse() && plans.front().rerank, "combined dynamic ranking");
    values.back()=L"off";
    check(!parse(),"cannot disable live rank check");
    values.resize(values.size()-2);
    values.back()=L"4";
    check(!parse(),"no undersized reserve");
    values.back()=L"5";
    values[9]=L"2.000000001";
    check(!parse(),"no unrepresentable precision");
    values[9]=L"0";
    check(!parse(),"no silent disabled zero price");
    values[9]=L"2.00";
    values[11]=L"off";
    check(!parse(),"invalid explicit ranking mode");
    values[11]=L"on";
    values[7]=L"500.25";
    values[9]=L".125";
    values.insert(values.end(),{L"--fill-usd",L"50.25"});
    check(parse() && plans.size()==1 && plans.front().max_dollars.units==50025000000LL &&
          plans.front().max_price_units==12500000 && plans.front().fill_usd.units==5025000000LL,
          "three independent USD limits preserve fractions");
    for (const auto index : {7,9,17}) {
        const auto valid=values[index];
        for (const auto bad : {L"0",L"",L".",L"1.",L"-1",L"+1",L"1,5",L"1e2",L"1.0.1",
                               L"3.000000001",L"10000000000.00000001",L"9999999999999999999999"}) {
            values[index]=bad;
            check(!parse(),"malformed USD limit must not be rounded, dropped or enabled");
        }
        values[index]=valid;
    }
    values[9]=L"1000000.00000001";
    check(!parse(),"price cap range is narrower than the total range");
    check(auto_live::parse_usd(L"\uff10\uff0e\uff15")==50000000 &&
          !auto_live::parse_usd(std::wstring(32,L'0')+L"1"),"USD input width and full-width digits");
    check(auto_live::format_usd(999999999999999999LL)=="9999999999.99999999" &&
          auto_live::format_usd(1)=="0.00000001" &&
          auto_live::format_usd(5*auto_live::kPriceScale,true)=="5.00","precise USD formatting");
}

void benchmark(const fs::path& root) {
    auto_live::Arrivals rows;
    for (int i=0; i<5000; ++i) {
        market::Row row{"S"+std::to_string(i)+".NQ","B","Q",(i*3571)%5000,10.0,10.0,{}};
        rows.emplace(row.symbol,auto_live::Arrival{row,GetTickCount64(),1});
    }
    std::string error;
    const std::string user="MOCK";
    Ledger ledger;
    check(ledger.open((root/"bench.txt").wstring(),"2026-12-10",error)==OpenResult::ready,"bench ledger");
    auto_live::Plan plan;
    plan.filter.top_n=20;
    auto_live::Runner runner(plan,user);
    std::vector<long long> samples;
    std::ostringstream out;
    for (int i=0;i<100;++i) {
        runner.process(rows,ledger,"2026-12-10",
            [](auto, std::string&,const std::string&){return trading_desk::Result::blocked;},
            [](const auto&){return "blocked";},out);
        samples.push_back(runner.last_selection_us);
    }
    std::sort(samples.begin(),samples.end());
    std::cout << "Synthetic rank only, 5000 rows, Top 20, 100 iterations (us): p50=" << samples[49]
        << " p95=" << samples[94] << " p99=" << samples[98] << " max=" << samples.back() << '\n';
}
void time_rank_stop(const fs::path& root) {
    market::Row row{"AAA.NQ","B","Q",100,1.99,1.99,{}};
    row.market_time = "15:55:00.025";
    constexpr int ms = 57300025;
    check(auto_live::market_ms(row.market_time)==ms, "millisecond precision");
    check(!auto_live::time_valid(row, ms+5001) && auto_live::time_valid(row, ms+5000), "transit cutoff");
    check(!auto_live::time_valid(row, ms-1) && !auto_live::time_valid(row, ms+30, ms+1), "future or pre-window");
    for (int lead : {1,20,100,101,250}) {
        auto_live::FeedRows jitter;
        ULONGLONG tick=0;
        check(jitter.ingest(row,10000,nullptr,ms-lead,&tick) && tick==(lead<=100 ? 10000ULL : 0ULL),
              "bounded receive lead, never a negative age");
        check(!auto_live::time_valid(row,ms-lead) && auto_live::time_valid(row,ms),
              "receive jitter never grants early dispatch");
    }
    auto_live::FeedRows feed;
    auto_live::Arrivals snapshot;
    size_t seen=0;
    ULONGLONG effective=0;
    const auto now=GetTickCount64();
    check(feed.ingest(row,now,nullptr,ms+5100,&effective) && !effective && !feed.copy_changed(seen,snapshot),
          "stale first datagram never authorized");
    check(feed.ingest(row,now,nullptr,ms+500,&effective) && effective==now-500, "transit included");
    row.symbol="BBB.NQ"; row.size=80;
    check(feed.ingest(row,now) && feed.copy_changed(seen,snapshot),"top two");
    auto_live::Plan plan;
    plan.filter.top_n=2;
    const auto b=snapshot.at("BBB.NQ");
    check(feed.in_top(b,plan,seen,0,0),"B qualifies");
    row.symbol="CCC.NQ"; row.size=90;
    check(feed.ingest(row,now) && feed.still_current(b) && !feed.in_top(b,plan,seen,0,0),
          "C displaces B even when B has not changed");
    plan.blacklist.insert(row.symbol);
    check(feed.in_top(b,plan,seen,0,0),"blacklist applied on rerank");
    auto filtered=plan;
    filtered.blacklist.clear();
    filtered.filter.symbol="BBB\nCCC";
    check(feed.in_top(b,filtered,seen,0,0),"cache only matching symbols");
    filtered.filter.symbol="NQ";
    check(!feed.in_top(b,filtered,seen,0,0),"term change invalidates negative cache");
    filtered.filter.size.max=90;
    check(feed.in_top(b,filtered,seen,0,0),"cached symbols do not freeze numeric filters");
    std::atomic_bool stop{false};
    StopFiles markers{root/"STOP_LOCAL",root/"STOP_SHARED"};
    check(!stopped(markers,stop),"clean marker fixture");
    {std::ofstream file(markers.shared); file << "stop";}
    check(stopped(markers,stop),"shared marker blocks");
    fs::remove(markers.shared);
    {std::ofstream file(markers.local); file << "stop";}
    check(stopped(markers,stop),"local marker blocks");
    const std::string user="FIXTURE";
    auto_live::Runner runner(plan,user);
    plan.fresh_top=true;
    plan.settings.closing_cap=1;
    std::ostringstream out;
    Ledger ledger;
    auto process=[&] {
        return runner.process(snapshot,ledger,"2026-12-10",
            [](auto,std::string&,const auto&){return trading_desk::Result::blocked;},
            [](const auto&){return "skip";},out);
    };
    check(process() && runner.next_expiry==now-500+auto_live::kFreshMs+1,"fresh mode schedules expiry without packets");
    plan.settings.closing_cap=0;
    runner.last_selection_us=-1;
    check(process() && runner.last_selection_us==-1,"cap skips selection");
}

void check_exits(const fs::path& root) {
    const std::string day="2026-11-25", user="FIXTURE";
    const live_order::Ticket entry{user,"FIX.NQ","buy","10","10.00","MOCK Buy MOCK Limit IOC"};
    auction_exit::Watch watch{entry,kExitOrder,{4,L"ACCOUNT"},4,3};
    watch.entry_order=kEntryOrder;
    watch.entry_history.emplace(1,auction_exit::FillLine{L"20261125-09:29:59.999",L"B",2,true});
    watch.entry_history.emplace(2,auction_exit::FillLine{L"20261125-09:26:00.000",L"B",2,false});
    const auto open_report=[](const std::string& body) {
        return auction_exit::working_orders(Reply{200,true,body},"FIX.NQ","EXIT","R_EXIT");
    };
    check(open_report(R"(<Orders><Order symbol="OTHER.NQ" OrderNumber="EXIT"/></Orders>)")==auction_exit::Working::invalid &&
          open_report(R"(<Orders><Order symbol="OTHER.NQ" RequestID="R_EXIT"/></Orders>)")==auction_exit::Working::invalid,
          "known exit references cannot clear a different symbol");
    check(open_report(R"(<Orders><Order symbol="OTHER.NQ" OrderNumber="DIFFERENT"/></Orders>)")==auction_exit::Working::clear &&
          open_report(R"(<Orders><Order symbol="FIX.NQ"/></Orders>)")==auction_exit::Working::present,
          "unrelated order and valid no-ID response remain supported");
    int quantity=2, held=2, state=4, submissions=0;
    auto query=[&](const std::string& path)->Reply {
        if (path==trading_desk::state_path(kExitOrder)) return axiom_state(state);
        if (path=="/GetOpenOrders?user=FIXTURE") return axiom("<Orders></Orders>");
        if (path=="/GetOpenPositions?user=FIXTURE") return axiom(positions_xml(held));
        if (path=="/GetTransactions?user=FIXTURE")
            return axiom(R"(<Trader name="FIXTURE"><Region id="1"><Transaction OrderNumber="FIXTURE_00000002M17E4C0100000" Symbol="FIX.NQ" Currency="USD" MarketDateTime="20261125-09:30:00.000" Account="ACCOUNT" OrderState="Filled" Side="S" Shares=")" +
                std::to_string(quantity)+R"(" Position="2"/></Region></Trader>)");
        ++submissions;
        return {};
    };
    trade_audit::Log audit;
    check(audit.open(root),"isolated tracking log");
    auto_live::Plan plan;
    auto_live::Runner runner(plan,user);
    runner.watches.push_back(watch);
    std::ostringstream out;
    auto poll=[&]{return runner.poll_exit(query,day,out,audit);};
    check(poll() && !runner.watches.empty() && runner.watches.front().remaining==2 &&
        out.str().find("EXIT PARTIAL:")!=std::string::npos,"partial residual verified");
    state=6; quantity=4;
    check(!poll() && !runner.watches.empty(),"reported fill with residual blocks");
    held=0;
    check(poll() && runner.watches.empty() && out.str().find("EXIT FLAT:")!=std::string::npos,"matched fill and flat");
    auto missing=watch;
    missing.entry_history.clear();
    std::string detail;
    check(!auction_exit::reconcile(missing,6,day,query,detail) && !missing.flat,
          "cannot confirm flat without the original entry executions");
    // Position 1 is later than position 2. Only the second exit line is too early.
    auto split=[&](const std::string& path)->Reply {
        if (path!="/GetTransactions?user=FIXTURE") return query(path);
        auto reply=query(path);
        auto& body=reply.body;
        body.replace(body.find("Shares=\"4\""),10,"Shares=\"2\"");
        auto line=body.substr(body.find("<Transaction"),body.find("</Region>")-body.find("<Transaction"));
        line.replace(line.find("Position=\"2\""),12,"Position=\"3\"");
        line.replace(line.find("09:30:00.000"),12,"09:29:59.998");
        body.insert(body.find("</Region>"),line);
        return reply;
    };
    auto multi=watch;
    check(!auction_exit::reconcile(multi,6,day,split,detail) && !multi.flat &&
          detail.find("predates")!=std::string::npos,"all exit fills must follow the latest entry, regardless of sequence");
    runner.watches.push_back(watch);
    for (int s : {5,8,9,0}) {
        state=s;
        check(!poll() && !runner.watches.empty(),"late cancellation, rejection or lost query");
    }
    check(submissions==0,"tracking is read only");
    auto broken=[](const std::string&)->Reply {throw std::runtime_error("tracking exception");};
    bool caught=false;
    try { runner.poll_exit(broken,day,out,audit); }
    catch (const std::runtime_error&) { caught=true; }
    const auto warning=out.str();
    runner.report_pending(out);
    check(caught && runner.watches.size()==1 && warning.find("POSITION REVIEW: FIX.NQ / exit "+kExitOrder)!=std::string::npos &&
        out.str()==warning,"tracking exception warns exactly once and preserves unresolved watch");
}

void cross_leg_reports(const fs::path& root) {
    const std::string day="2026-11-25", user="FIXTURE";
    const live_order::Ticket ticket{user,"FIX.NQ","buy","10","10.00","MOCK Buy MOCK Limit IOC"};
    auto_live::Plan plan;
    plan.exit.kind="LOO";
    plan.exit.sell="MOCK Sell MOCK LOO OnOpen";
    trade_audit::Log audit;
    check(audit.open(root/"cross_leg"),"isolated cross-leg audit");
    enum Case { clean, omitted, unrelated, equal_time, changed_qty, early_exit, early_omitted, early_partial,
                changed_symbol, wrong_open, wrong_request,
                wrong_account, missing_transport };
    for (bool delayed : {false,true}) for (Case test : {clean,omitted,unrelated,equal_time,changed_qty,
                                                       early_exit,early_omitted,early_partial,changed_symbol,
                                                       wrong_open,wrong_request,wrong_account,missing_transport}) {
        const bool conflict = test>=changed_qty && test!=missing_transport;
        const bool success = test<changed_qty;
        const auto file=(root/("legs_"+std::to_string(delayed)+"_"+std::to_string(test))).wstring();
        int exits=0, entries=0;
        bool tracking=false;
        auto mock=[&](const std::string& path)->Reply {

            if (path.find("/ExecuteOrder?")==0) {
                if (path.find("IOC")!=std::string::npos) { ++entries; return axiom("7000001"); }
                ++exits; return axiom("7000002");
            }
            if (path==trading_desk::order_number_path("7000001")) return axiom(kEntryOrder);
            if (path==trading_desk::order_number_path("7000002")) return axiom(kExitOrder);
            if (path==trading_desk::state_path(kEntryOrder)) return axiom_state(5);
            if (path==trading_desk::state_path(kExitOrder))
                return axiom_state(delayed && !tracking ? 3 : (test==wrong_request || test==early_partial) ? 4 : 6);
            if (path=="/GetOpenOrders?user=FIXTURE")
                return axiom(exits && test==wrong_open ?
                    R"(<Orders><Order symbol="OTHER.NQ" RequestID="7000001"/></Orders>)" : "<Orders></Orders>");
            if (path=="/GetOpenPositions?user=FIXTURE") {
                if (!exits) return axiom(positions_xml(2,"A"));
                if (test==early_partial) return axiom(positions_xml(1,"A"));
                if (test==wrong_account) return axiom(positions_xml(1,"B"));
                return axiom(positions_xml());
            }
            if (path!="/GetTransactions?user=FIXTURE" || (exits && test==missing_transport)) return {};
            std::string body=R"(<Transaction OrderNumber="FIXTURE_00000001M17E4C0100000" RequestID="7000001" Symbol="FIX.NQ" Currency="USD" MarketDateTime="20261125-09:26:00.000" Account="A" OrderState="Partially Filled" Side="B" Shares="2" Position="1"/>)";
            if (exits) {
                if (test==changed_qty) body.replace(body.find("Shares=\"2\""),10,"Shares=\"5\"");
                if (test==changed_symbol) body.replace(body.find("FIX.NQ"),6,"OTHER.NQ");
                if (test==omitted || test==early_omitted) body.clear();
                if (test==unrelated) body=R"(<Transaction OrderNumber="OTHER" RequestID="7000003" Symbol="OTHER.NQ"/>)";
                if (test==early_partial)
                    body+=R"(<Transaction OrderNumber="FIXTURE_00000002M17E4C0100000" RequestID="7000002" Symbol="FIX.NQ" Currency="USD" MarketDateTime="20261125-09:25:59.999" Account="A" OrderState="Partially Filled" Side="S" Shares="1" Position="2"/>)";
                else body+=test==wrong_request ?
                    R"(<Transaction OrderNumber="FIXTURE_00000002M17E4C0100000" RequestID="7000003" Symbol="FIX.NQ" Currency="USD" MarketDateTime="20261125-09:30:00.000" Account="A" OrderState="Partially Filled" Side="S" Shares="1" Position="2"/>)" :
                    R"(<Transaction OrderNumber="FIXTURE_00000002M17E4C0100000" RequestID="7000002" Symbol="FIX.NQ" Currency="USD" MarketDateTime="20261125-09:30:00.000" Account="A" OrderState="Filled" Side="S" Shares="2" Position="2"/>)";
                if (test==equal_time || test==early_exit || test==early_omitted)
                    body.replace(body.find("09:30:00.000"),12,test==equal_time ? "09:26:00.000" : "09:25:59.999");
            }
            return axiom("<Trader name=\"FIXTURE\"><Region id=\"1\">"+body+"</Region></Trader>");
        };
        std::string error;
        auto yes=[](){return true;};
        {
            Ledger ledger;
            using trading_desk::Result;
            if (ledger.open(file,day,error)!=OpenResult::ready ||
                trading_desk::dispatch(ledger,ticket,day,mock,yes,error)!=Result::accepted) {
                check(false,"cross-leg fixture setup"); return;
            }
            auction_exit::Watch watch;
            const auto result=auction_exit::after_entry(plan.exit,ticket,kEntryOrder,"10.00",ledger,day,mock,yes,
                error,nullptr,&watch,5,GetTickCount64()+3000,"7000001");
            bool ok=result==Result::accepted;
            if (delayed && ok) {
                auto_live::Runner runner(plan,user);
                runner.watches.push_back(watch);
                std::ostringstream out;
                tracking=true;
                ok=runner.poll_exit(mock,day,out,audit,&ledger);
                check((out.str().find("EXIT FLAT:")!=std::string::npos)==success,"tracked flat requires consistent legs");
            } else check(watch.flat==success,"immediate flat requires consistent legs");
            check(ok==success && entries==1 && exits==1 && ledger.snapshot().unresolved==conflict,
                  "exit conflict differs from missing confirmation; never resend");
        }
        Ledger restored;
        if (restored.open(file,day,error)!=OpenResult::reconciliation_required) {
            check(false,"reopen cross-leg ledger"); return;
        }
        const auto snapshot=restored.snapshot();
        check(snapshot.unresolved==conflict && restored.confirm_review(snapshot.revision,error)==!conflict &&
              (!conflict || (!restored.advance_day("2026-11-26",error) &&
               !restored.begin_cancel(Session::closing,ticket.symbol,kExitOrder,day,error))),
              "exit conflict survives restart and blocks ordinary review, rollover and cancel");
    }
}

void check_ioc_deadline(const fs::path& root) {
    const std::string day="2026-11-25";
    const live_order::Ticket ticket{"FIXTURE","FIX.NQ","buy","10","10.00","MOCK Buy MOCK Limit IOC"};
    auction_exit::Plan plan;
    plan.kind="LOO";
    plan.sell="MOCK Sell MOCK LOO OnOpen";
    using trading_desk::Result;
    enum Case { immediate_conflict, late_conflict, late_empty, late_missing, full_partial, late_full_partial, excess, late_excess, oversize_report };
    for (Case test : {immediate_conflict,late_conflict,late_empty,late_missing,full_partial,late_full_partial,
                      excess,late_excess,oversize_report}) {
        const bool partial = test==full_partial || test==late_full_partial;
        const bool excess_position = test==excess || test==late_excess;
        const int status = (partial || excess_position) ? 5 : 8;
        const auto file=(root/("deadline_"+std::to_string(test))).wstring();
        const bool conflict=partial || excess_position || test==immediate_conflict || test==late_conflict;
        std::string error;
        auto yes=[](){return true;};
        int entries=0, queries=0, unexpected=0;
        ULONGLONG until=0;
        auto mock=[&](const std::string& path)->Reply {
            if (path==live_order::execute_path(ticket)) {
                ++entries;
                return axiom("7000001");
            }
            if (path==trading_desk::order_number_path("7000001")) return axiom(kEntryOrder);
            if (path==trading_desk::state_path(kEntryOrder))
                return axiom_state(status);
            if (excess_position && path=="/GetOpenOrders?user=FIXTURE") return axiom("<Orders></Orders>");
            if (excess_position && path=="/GetOpenPositions?user=FIXTURE") {
                const auto now=GetTickCount64();
                if (test==late_excess && now<until) Sleep(static_cast<DWORD>(until-now)+25);
                return axiom(positions_xml(11,"A"));
            }
            if (path=="/GetTransactions?user=FIXTURE") {
                ++queries;
                if (test==oversize_report) return {0,false,{},false,true};
                if (!excess_position && test!=immediate_conflict && test!=full_partial) {
                    const auto now=GetTickCount64();
                    if (now<until) Sleep(static_cast<DWORD>(until-now)+25);
                }
                if (test==late_missing) return {};
                if (test==late_empty) return axiom(R"(<Trader name="FIXTURE"/>)");
                return axiom(R"(<Trader name="FIXTURE"><Region id="1"><Transaction OrderNumber="FIXTURE_00000001M17E4C0100000" RequestID="7000001" Symbol="FIX.NQ" Currency="USD" MarketDateTime="20261125-09:26:00.000" Account="A" OrderState="Partially Filled" Side="B" Shares=")" +
                    std::string(partial?"10":"2") + R"(" Position="1"/></Region></Trader>)");
            }
            ++unexpected;
            return {};
        };
        {
            Ledger ledger;
            if (ledger.open(file,day,error)!=OpenResult::ready ||
                trading_desk::dispatch(ledger,ticket,day,mock,yes,error)!=Result::accepted) {
                check(false,"deadline fixture setup"); return;
            }
            until=GetTickCount64()+250;
            std::optional<long long> confirmed;
            const auto result=auction_exit::after_entry(plan,ticket,kEntryOrder,"10.00",ledger,day,mock,yes,
                error,&confirmed,nullptr,status,until,"7000001");
            check(result==Result::blocked && entries==1 && queries==1 && !unexpected && !confirmed &&
                  ledger.snapshot().unresolved==conflict,"validate received IOC evidence before timeout or next query");
        }
        Ledger reopened;
        if (reopened.open(file,day,error)!=OpenResult::reconciliation_required) {
            check(false,"reopen deadline fixture"); return;
        }
        const auto s=reopened.snapshot();
        check(s.unresolved==conflict && s.records.at(0).terminal_state==status &&
              s.records.at(0).conflict_state==(conflict?kInvalidReport:0) &&
              reopened.confirm_review(s.revision,error)==!conflict &&
              (!conflict || (!reopened.advance_day("2026-11-26",error) &&
               reopened.reserve(Session::opening,"NEXT.NQ",10,day,error)==ReserveResult::unresolved)),
              "late contradiction stays locked; no false conflict on missing or empty reports");
    }
}

void packet_gate() {
    auto_live::FeedRows rows;
    auto_live::Plan plan;
    plan.filter.top_n=1;
    const auto now=GetTickCount64();
    market::Row a{"FIX.NQ","B","Q",100,10.0,10.0,{}};
    a.market_time="09:25:00.000";
    size_t rev=0;
    auto_live::Arrivals view;
    rows.begin_packet();
    check(rows.ingest(a,now) && !rows.copy_changed(rev,view,true) && view.empty() &&
          rows.revision()==0, "partial packet invisible even on expiry");
    a.market_time="09:25:00.010"; a.side="S";
    check(rows.ingest(a,now),"newer opposite side");
    rows.commit_packet();
    check(rows.copy_changed(rev,view) && rev==2 && view.size()==1 &&
          view.at(a.symbol).row.side=="S", "only final side published");
    const auto previous=view.at(a.symbol);
    rows.begin_packet();
    check(!rows.still_current(previous) && !rows.in_top(previous,plan,rev,0,0) &&
          !rows.copy_changed(rev,view), "incomplete packet blocks existing candidate and rank recheck");
    check(rows.ingest(a,now),"duplicate quote");
    rows.commit_packet();
    check(rows.copy_changed(rev,view) && rev==2 && rows.still_current(previous) &&
          !rows.copy_changed(rev,view),"one recheck after overlap without renewing quote");
    rows.begin_packet();
    a.market_time="09:25:00.020"; a.side="B";
    check(rows.ingest(a,now) && !rows.copy_changed(rev,view) && !rows.still_current(previous),
          "aborted receiver cannot expose an incomplete packet");
    imbalance_udp::UdpInput udp;
    check(udp.open(0) && udp.buffer_bytes()>=16777216 && udp.queued()==0,"exclusive UDP capacity readback");
}

void socket_batch(const fs::path& root) {
    imbalance_udp::UdpInput udp;
    trade_audit::Log audit;
    SYSTEMTIME et{};
    std::string day;
    if (!udp.open(0) || !audit.open(root/"socket_batch") || !clock_et(et,day)) {
        check(false,"loopback fixture"); return;
    }
    auto sender=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    sockaddr_in address{};
    address.sin_family=AF_INET;
    address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    address.sin_port=htons(udp.port());
    auto send_line=[&](const std::string& line) {
        const int n=static_cast<int>(line.size());
        return sendto(sender,line.data(),n,0,reinterpret_cast<sockaddr*>(&address),sizeof(address))==n;
    };
    char stamp[24];
    sprintf_s(stamp,"%02u:%02u:%02u.%03u",et.wHour,et.wMinute,et.wSecond,et.wMilliseconds);
    const auto line=std::string("Message=IMBALANCE,Symbol=FIX.NQ,Mmid=Q,Volume=1000,AuctionPrice=10,MarketTime=")+stamp+",Side=";
    std::string noise;
    for (int n=0;n<20;++n) noise+="Message=Imbalance,Symbol=X.NY,Source=ARCA,Volume=3,Side=B\n";
    const bool sent=send_line(noise+line+"B\n") && send_line("") && send_line(line+"S");
    closesocket(sender);
    if (!sent || udp.queued(100)!=1) { check(false,"queue three datagrams"); return; }

    auto_live::FeedRows rows;
    rows.queue_clear=[&] { return udp.queued()==0; };
    static auto_live::FeedRows* active=nullptr;
    static size_t exposed=0;
    active=&rows;
    exposed=0;
    rows.display=[](const market::Row&, unsigned long long, bool) { exposed+=active->revision(); };
    FeedStats stats;
    std::atomic_bool failed{false}, finished{false}, stop{false};
    std::thread worker([&]{ read_feed(udp,rows,failed,finished,stop,audit,stats); });
    for (int i=0;i<200 && !failed && rows.revision()<2;++i) Sleep(5);
    finished=true;
    worker.join();
    active=nullptr;
    size_t revision=0;
    auto_live::Arrivals view;
    check(!failed && stats.invalid==20 && !stats.backlog && !exposed && udp.queued()==0 &&
          rows.copy_changed(revision,view) && revision==2 && view.at("FIX.NQ").row.side=="S",
          "empty datagram cannot split a queued reversal");
    std::ifstream log(audit.path());
    const std::string evidence((std::istreambuf_iterator<char>(log)), {});
    check(evidence.find("\"invalid_records\":\"20\"")!=std::string::npos &&
          evidence.find("\"unknown_suppressed\":\"17\"")!=std::string::npos &&
          evidence.find("\"source_unknown\":\"20\"")!=std::string::npos &&
          evidence.find("\"unknown_ny\":\"20\"")!=std::string::npos &&
          evidence.find("\"last_usable_age_ms\":\"\"")==std::string::npos &&
          evidence.find("\"last_usable_age_ms\":")!=std::string::npos &&
          evidence.find("\"receipt_et_ms\":")!=std::string::npos,"feed timing and health evidence");
    bool clear=false;
    rows.queue_clear=[&] { return clear; };
    check(!rows.still_current(view.at("FIX.NQ")), "queued datagram blocks before reader runs");
    clear=true;
    check(rows.copy_changed(revision,view) && rows.still_current(view.at("FIX.NQ")),
          "recheck after queue is clear");
}

void check_prior_queries(const fs::path& root) {
    Ledger ledger;
    std::string error;
    const std::string day="2026-12-10";
    check(ledger.open((root/"prior.txt").wstring(),day,error)==OpenResult::ready,"prior queries ledger");
    auto_live::Plan plan;
    plan.opening=true; plan.settings.shares=10; plan.max_dollars=1000;
    plan.buy="MOCK Buy MOCK Limit IOC"; plan.sell="MOCK Sell->Short MOCK Limit IOC";
    plan.exit.kind="LOO"; plan.exit.buy="MOCK Buy MOCK LOO OnOpen"; plan.exit.sell="MOCK Sell MOCK LOO OnOpen";
    market::Row row{"FIX.NQ","B","Q",1200,10.0,10.0,{}};
    auto_live::Arrivals data{{row.symbol,{row,GetTickCount64(),1}}};
    int queries=0, unexpected=0;
    auto mock=[&](const std::string& path)->Reply {
        if (path.find("/GetOpenOrders?")==0) { ++queries; return axiom("<Orders></Orders>"); }
        if (path.find("/GetOpenPositions?")==0) { ++queries; return axiom(positions_xml()); }
        ++unexpected; return {};
    };
    auto yes=[] { return true; };
    auto link=[&](auto dispatch,std::string&,const std::string&) { return dispatch(mock,yes); };
    auto validate=[&](const auto_live::Arrival&)->const char* { return queries==2?"quote_replaced":nullptr; };
    std::ostringstream out;
    auto_live::Runner runner(plan,"FIXTURE");
    check(runner.process(data,ledger,day,link,validate,out,nullptr,1,0,yes) &&
          queries==2 && !unexpected && ledger.snapshot().records.empty(),
          "change during preflight queries skips before reservation");
    bool equal=trade_audit::number(std::nullopt).empty();
    for (double x : {0.,-0.,1.99,0.00000001,9.85,10.,123456789.12345678,1e20}) {
        std::ostringstream original;
        original.imbue(std::locale::classic());
        original << std::setprecision(17) << x;
        equal=equal && trade_audit::number(x)==original.str();
    }
    check(equal,"audit formatting preserves original price precision");
    auto no_exit = plan;
    no_exit.exit = {};
    auto_live::Runner guarded(no_exit,"FIXTURE");
    trade_audit::Log audit;
    check(audit.open(root/"guard_audit"),"guard log");
    bool at_wire = false;
    int calls = 0;
    auto channel = [&](const std::string&,const std::function<bool()>& guard = {}) -> Reply {
        ++calls;
        at_wire = true;
        check(guard && !guard(),"last check blocks before any bytes");
        return {0,false,{},true};
    };
    auto connect = [&](auto dispatch,std::string&,const std::string&) { return dispatch(channel,yes); };
    auto eligibility = [&](const auto_live::Arrival&)->const char* {return at_wire?"quote_replaced":nullptr;};
        const auto balance=guarded.remaining_units();
        check(guarded.process(data,ledger,day,connect,eligibility,out,&audit) &&
              guarded.remaining_units()==balance && guarded.skips.replaced==1 && guarded.skips.unsent==1 &&
          calls==1 && ledger.snapshot().records.size()==1,"unsent guard keeps one reservation");
    std::ifstream report(audit.path());
    const std::string events((std::istreambuf_iterator<char>(report)), {});
    check(events.find("\"first_byte_block\":\"quote_replaced\"")!=std::string::npos &&
          events.find("\"definitely_unsent\":\"true\"")!=std::string::npos &&
          events.find("\"unsent_reason\":\"quote_replaced\"")!=std::string::npos &&
          events.find("\"result\":\"blocked\"")!=std::string::npos,"zero-send evidence with exact cause");
}

void repeated_fields() {
    const int ms=auto_live::market_ms("09:26:00.500");
    const auto now=GetTickCount64();
    const std::string base="Message=IMBALANCE,Symbol=FIX.NQ,Mmid=Q,Side=S,Volume=100,AuctionPrice=11,MarketTime=09:26:00.400,";
    for (const char* repeat : {"Symbol=FIX.NQ","Mmid=Q","Message=IMBALANCE","MarketTime=09:26:00.400",
                               "side=B","SYMBOL=FIX.NQ","MMID=Q","markettime=09:26:00.400",
                               "volume=500","Auctionprice=20","continuousprice=11","pairedvolume=100"}) {
        auto_live::FeedRows rows;
        auto_live::Arrivals view;
        size_t rev=0;
        market::Row quote{"FIX.NQ","B","Q",100,10.0,10.0,{}}, bad;
        quote.market_time="09:26:00.100";
        const std::string line=base+repeat;
        std::string error;
        const auto* reason=auto_live::parse_wire(line,bad,error);
        check(reason && rows.ingest(quote,now,nullptr,ms) && rows.copy_changed(rev,view) &&
              rows.reject_wire(line,reason,now,ms,bad) && !rows.still_current(view.at(quote.symbol)) &&
              rows.copy_changed(rev,view) && !view.at(quote.symbol).usable,"matching repeated identity revokes prior quote");
        for (const char* time : {"09:26:00.250","09:26:00.400","09:26:00.450"}) {
            quote.market_time=time;
            check(rows.ingest(quote,now,nullptr,ms) &&
                  rows.copy_changed(rev,view)==(quote.market_time=="09:26:00.450"),
                  "recovery requires a strictly newer quote");
        }
    }
    check(auto_live::rejected_identity(base+"MarketTime=BAD,MarketTime=09:26:00.400").market_time.empty() &&
          auto_live::rejected_identity(base+"MarketTime=09:26:00.450").market_time.empty() &&
          auto_live::rejected_identity(base+"Symbol=OTHER.NQ,Symbol=FIX.NQ").symbol.empty(),
          "conflicting repeats cannot establish a trusted identity or clock");
}

void rejected_quotes() {
    for (const int lead : {0,1,50,100,101}) {
        auto_live::FeedRows rows;
        market::Row quote{"CAP.NQ","B","Q",100,10.0,10.0,{}}, bad;
        quote.market_time="09:29:09.990";
        const int receipt=auto_live::market_ms("09:29:10.000");
        const std::string stamp="09:29:10."+std::to_string(1000+lead).substr(1);
        const std::string wire="Message=IMBALANCE,Symbol=CAP.NQ,Mmid=Q,Side=S,Volume=100,AuctionPrice=BAD,MarketTime="+stamp;
        std::string error;
        const auto* why=auto_live::parse_wire(wire,bad,error);
        ULONGLONG effective=0;
        check(rows.ingest(quote,10000,nullptr,receipt) && why &&
              rows.reject_wire(wire,why,10001,receipt,bad), "quarantine malformed lead");
        quote.market_time=stamp;
        check(rows.ingest(quote,10102,nullptr,receipt+lead,&effective) && (effective!=0)==(lead>100),
              "valid receipt budget fences same-time recovery; outliers do not pin");
        quote.market_time="09:29:10.102";
        check(rows.ingest(quote,10103,nullptr,receipt+102,&effective) && effective!=0, "newer timestamp releases lead fence");
    }
    for (const auto& suffix : {std::string("09:29:10.000,AuctionPrice=10")+char(0),
                               "09:29:10.000,AuctionPrice="+std::string(8200,'0'),
                               std::string("09:29:11.000,AuctionPrice=BAD"),
                               std::string("09:29:10.000,MarketTime=09:29:10.000"),
                               std::string("09:29:10.000,MarketTime=BAD"),
                               std::string("09:29:10.000,MarketTime")}) {
        auto_live::FeedRows rows;
        auto_live::Arrivals snapshot;
        market::Row buy{"FIX.NQ","B","Q",100,10.0,10.0,{}}, bad;
        buy.market_time="09:29:09.990";
        const auto now=GetTickCount64();
        const auto ms=auto_live::market_ms("09:29:10.000");
        size_t rev=0;
        std::string error;
        const auto line="Message=IMBALANCE,Symbol=FIX.NQ,Mmid=Q,Side=S,Volume=100,MarketTime="+suffix;
        const auto* why=auto_live::parse_wire(line,bad,error);
        check(rows.ingest(buy,now,nullptr,ms) && rows.copy_changed(rev,snapshot) && why &&
              rows.reject_wire(line,why,now,ms,bad) && !rows.still_current(snapshot.at(buy.symbol)),
              "wire errors and bad future updates revoke old direction");
        buy.market_time="09:29:10.001";
        check(rows.ingest(buy,now+1,nullptr,ms+1) && rows.copy_changed(rev,snapshot) &&
              rows.still_current(snapshot.at(buy.symbol)), "no future quarantine lockout");
    }
    auto_live::FeedRows feed;
    auto_live::Arrivals cache;
    size_t rev = 0;
    const auto now = GetTickCount64();
    const auto ms = auto_live::market_ms("09:29:10.000");
    market::Row quote{"FIX.NQ","B","Q",100,10.0,10.0,{}};
    quote.market_time="09:29:09.000";
    auto other=quote;
    other.symbol="OTHER.NQ";
    check(feed.ingest(quote,now,nullptr,ms) && feed.ingest(other,now,nullptr,ms) &&
          feed.copy_changed(rev,cache),"seed both symbols");
    const auto original=cache.at(quote.symbol);
    const auto untouched=cache.at(other.symbol);
    auto_live::Plan single;
    single.opening=true;
    check(feed.window_boundary(single)==0,"opening keeps original fixed ranking");
    single.opening=false;
    check(feed.window_boundary(single)==rev && !feed.in_top(untouched,single,rev,rev,0),
          "closing boundary excludes earlier quotes even when armed for closing only");
    const auto reject = [&](const std::string& fields) {
        const auto line="Symbol=FIX.NQ,Side=S,Volume=100,AuctionPrice=BAD,"+fields;
        market::Row row;
        std::string error;
        const auto* why=auto_live::parse_wire(line,row,error);
        return why && feed.reject_wire(line,why,now,ms,row);
    };
    check(reject("Mmid=N,MarketTime=09:29:09.500") &&
          reject("Mmid=Q,Message=OTHER,MarketTime=09:29:09.500") &&
          reject("Mmid=Q,Symbol=OTHER.NQ,MarketTime=09:29:09.500") &&
          reject("Mmid=Q,MarketTime=09:29:08.000") &&
          feed.still_current(original) && feed.still_current(untouched),"ignore unrelated, ambiguous and older errors");
    auto_live::Plan plan;
    plan.filter.top_n=2;
    plan.fresh_top=true;
    check(reject("Message=IMBALANCE,Mmid=Q,MarketTime=09:29:09.500") &&
          !feed.still_current(original) && !feed.in_top(original,plan,rev,0,1) &&
          feed.copy_changed(rev,cache) && !cache.at(quote.symbol).usable && feed.still_current(untouched),
          "bad sell price revokes the previous buy even with reranking");
    plan.fresh_top=false;
    plan.filter.top_n=1;
    check(feed.in_top(untouched,plan,0,original.revision,0) && !feed.in_top(untouched,plan,0,0,0),
          "fixed top retains a quarantined quote only inside its original session");
    quote.market_time="09:29:09.500";
    check(feed.ingest(quote,now,nullptr,ms) && !feed.copy_changed(rev,cache),
          "same timestamp cannot revive a rejected quote");
    quote.market_time="09:29:09.501";
    check(feed.ingest(quote,now,nullptr,ms) && feed.copy_changed(rev,cache) &&
          cache.at(quote.symbol).usable,"strictly newer good quote releases quarantine");
    check(reject("Mmid=Q,MarketTime=09:29:09.501") && !feed.still_current(cache.at(quote.symbol)),
          "a malformed same-time correction also revokes the quote");
}

void ambiguous_catalog_quotes() {
    const int ms=auto_live::market_ms("09:26:00.500");
    const auto now=GetTickCount64();
    for (const auto* extra : {"Symbol=ALT.NQ","symbol=ALT.NQ","Symbol=ALT.NQ,Mmid=N,Mmid=Q"}) {
        auto_live::FeedRows rows;
        rows.catalog_only=true;
        auto_live::Arrivals view;
        size_t rev=0;
        market::Row quote{"FIX.NQ","B","Q",100,10.,10.,{}}, bad;
        quote.market_time="09:26:00.100";
        for (const auto* symbol : {"FIX.NQ","ALT.NQ","OTHER.NQ"}) {
            quote.symbol=symbol;
            check(rows.ingest(quote,now,nullptr,ms),"seed independent quote");
        }
        const std::string line=std::string("Symbol=FIX.NQ,Mmid=Q,Volume=100,Side=S,MarketTime=09:26:00.400,")+extra;
        std::string error;
        const auto* reason=auto_live::parse_wire(line,bad,error);
        check(reason && rows.reject_wire(line,reason,now,ms,bad) && bad.symbol.empty() &&
              rows.copy_changed(rev,view) && !view.at("FIX.NQ").usable && !view.at("ALT.NQ").usable &&
              view.at("OTHER.NQ").usable,"quarantine only named catalog pairs without guessing");
        quote.symbol="ALT.NQ";
        quote.market_time="09:26:00.400";
        check(rows.ingest(quote,now,nullptr,ms) && !rows.copy_changed(rev,view),"ambiguous quote fence");
        quote.market_time="09:26:00.401";
        check(rows.ingest(quote,now,nullptr,ms) && rows.copy_changed(rev,view) &&
              view.at("ALT.NQ").usable && !view.at("FIX.NQ").usable,"recover each symbol independently");
    }
}

void venue_matrix() {
    const auto now=GetTickCount64();
    const int ms=auto_live::market_ms("09:26:00.500");
    for (bool ny : {false,true}) for (bool catalog : {false,true}) for (bool buy : {false,true}) {
        const std::string venue=ny?"N":"Q", other=ny?"Q":"N", symbol=ny?"FIX.NY":"FIX.NQ";
        market::Row good{symbol,buy?"B":"S",venue,100,10.,10.,{}};
        good.market_time="09:26:00.100";
        auto contrary=good;
        contrary.mmid=other;
        auto_live::FeedRows feed;
        feed.catalog_only=catalog;
        const auto reject=[&](const std::string& stamp) {
            const auto line="Symbol="+symbol+",Mmid="+venue+",Side="+(buy?"S":"B")+
                ",Volume=100,MarketTime=09:26:00."+stamp+",AuctionPrice=BAD";
            market::Row id;
            std::string error;
            const auto* why=auto_live::parse_wire(line,id,error);
            return why && feed.reject_wire(line,why,now,ms,id);
        };
        check(feed.ingest(contrary,now,nullptr,ms) && feed.revision()==(catalog?0u:1u) &&
              reject("400") && reject("300"),"venue-specific fence never rolls back or revokes other venue");
        const auto rev=feed.revision();
        for (const auto* time : {"09:26:00.250","09:26:00.350","09:26:00.400"}) {
            good.market_time=time;
            check(feed.ingest(good,now,nullptr,ms) && feed.revision()==rev,"older and equal times stay rejected");
        }
        good.market_time="09:26:00.450";
        size_t seen=0;
        auto_live::Arrivals view;
        check(feed.ingest(good,now,nullptr,ms) && feed.copy_changed(seen,view) &&
              view.at(symbol).row.mmid==venue && feed.still_current(view.at(symbol)),"strictly newer recovery");
        if (catalog) {
            contrary.market_time="09:26:00.500";
            ULONGLONG effective=123;
            check(feed.ingest(contrary,now,nullptr,ms,&effective) && !effective &&
                  feed.still_current(view.at(symbol)),"cross-venue update cannot evict an eligible quote");
        }
        auto_live::Plan plan;
        plan.catalog_templates=true;
        plan.filter.market=ny?"NYSE":"NASDAQ";
        plan.filter.top_n=1;
        auto leader=good;
        leader.symbol=ny?"BAD.NQ":"BAD.NY";
        leader.size=500;
        // Mixed feeds can still contain contrary rows. Force both recheck paths.
        feed.catalog_only=false;
        check(feed.ingest(leader,now,nullptr,ms) && feed.copy_changed(seen,view),"seed mixed venue ranking");
        for (bool fresh : {false,true}) {
            plan.fresh_top=fresh;
            check(!auto_live::rank_values(leader,plan) && auto_live::rank_values(good,plan) &&
                  !feed.in_top(view.at(leader.symbol),plan,seen,0,0) && feed.in_top(view.at(symbol),plan,0,0,0),
                  "selection and dispatch agree before and after revision changes");
        }
    }
}

void zero_references(const fs::path& root) {
    const std::string day="2026-12-14";
    check(valid_order_reference("0000") && valid_trade_id("0001") && valid_trade_id(L"00A") &&
          !valid_trade_id(L"\u0130") && !valid_trade_id(std::string(80,'0')),"trade IDs differ from user names");
    for (const std::string id : {"0","00","0000","0001"}) {
        const bool valid=id=="0001";
        const auto receipt=[&](std::string body) {return Reply{200,true,std::move(body)};};
        const auto json=[&](std::string body) {
            return receipt("{\"Responce\":{\"Success\":true,\"Content\":"+body+"}}");
        };
        for (const std::string key : {"RequestID","OrderNumber"}) {
            const auto xml=receipt("<"+key+">"+id+"</"+key+">");
            const auto object=json("{\""+key+"\":\""+id+"\"}");
            const auto expected=valid?id:std::string{};
            check(live_order::identifier(xml,key.c_str())==expected &&
                  live_order::identifier(object,key.c_str())==expected &&
                  live_order::identifier(json("\""+id+"\""),key.c_str())==expected,"structured identifier parity");
            const auto orders=receipt("<Orders><Order symbol=\"FIX.NQ\" "+key+"=\""+id+"\"/></Orders>");
            check(auction_exit::working_orders(orders,"FIX.NQ")==
                  (valid?auction_exit::Working::present:auction_exit::Working::invalid),"open order identifier");
        }
        std::string hint;
        const auto response=json("{\"RequestID\":\"R1\",\"OrderNumber\":\""+id+"\"}");
        check(live_order::identifier(response,"RequestID",{}, {}, &hint)==(valid?"R1":"") &&
              hint==(valid?id:""),"receipt hint cannot contain all zeros");
        const auto transactions=receipt("<Trader name=\"FIXTURE\"><Region id=\"1\"><Transaction OrderNumber=\""+
                                        id+"\"/></Region></Trader>");
        const live_order::Ticket ticket{"FIXTURE","FIX.NQ","buy","10","10","MOCK Buy MOCK Limit IOC"};
        check(auction_exit::fills(transactions,ticket,"OTHER",day).has_value()==valid,"transaction identifier");
        const auto file=root/("prior_"+id);
        const std::string history="IMBALANCE_LEDGER 1\nDAY "+day+"\nRESERVE 0 \"FIX.NQ\"\nREQUEST 0 \"FIX.NQ\" \""+
                                  id+"\"\nUNKNOWN 0 \"FIX.NQ\"\n";
        std::ofstream(file,std::ios::binary)<<history;
        {
            Ledger prior;
            std::string why;
            check(prior.open(file.wstring(),day,why,true)==(valid?OpenResult::reconciliation_required:OpenResult::error)
                  && prior.reserve(Session::opening,"NEXT.NQ",10,day,why)!=ReserveResult::reserved,
                  "legacy unknown or malformed reference blocks new claims");
        }
        std::ifstream input(file,std::ios::binary);
        check(std::string(std::istreambuf_iterator<char>(input),{})==history,"preserve prior ledger bytes");
    }
}

void check_receiver_and_skips(const fs::path& root) {
    std::string error;
    const std::string user = "FIXTURE", day = "2026-12-10";
    Ledger ledger;
    check(ledger.open((root/"skips.txt").wstring(),day,error)==OpenResult::ready,"isolated skip ledger");
    fs::path file;
    {
        trade_audit::Log audit;
        check(audit.open(root/"receiver"),"receiver log");
        file = audit.path();
        std::atomic_bool failed{false};
        std::thread worker([&] {
            guarded_receive(failed,audit,[] { throw std::runtime_error("synthetic feed exception"); });
        });
        worker.join();
        check(failed,"receiver exception signals stop instead of terminating the process");
        auto_live::Plan plan;
        plan.max_dollars = 1000;
        plan.filter.top_n = 131;
        auto_live::Arrivals rows;
        for (int i=0; i<131; ++i) {
            market::Row row{"T"+std::to_string(i)+".NQ","B","Q",500-i,10.0,10.0,{}};
            rows.emplace(row.symbol,auto_live::Arrival{row,GetTickCount64(),1});
        }
        const auto skip=[](const auto_live::Arrival& item) { return item.row.size>370 ? "stale" : "other"; };
        const auto unexpected=[](auto,std::string&,const std::string&) {return trading_desk::Result::blocked;};
        auto_live::Runner runner(plan,user);
        std::ostringstream out;
        check(runner.process(rows,ledger,day,unexpected,skip,out,&audit) &&
              ledger.snapshot().records.empty(),"skip-only selection has no reservations");
    }
    std::ifstream input(file);
    const std::string log((std::istreambuf_iterator<char>(input)),std::istreambuf_iterator<char>());
    check(log.find("receiver_exception")!=std::string::npos &&
          log.find(R"("rank":"1","count":"128","symbols":"T0.NQ,T1.NQ,)")!=std::string::npos &&
          log.find(R"("rank":"129","count":"2","symbols":"T128.NQ,T129.NQ","reason":"stale")")!=std::string::npos &&
          log.find(R"("rank":"131","count":"1","symbol":"T130.NQ","reason":"other")")!=std::string::npos,
          "batched audit preserves rank, symbol order, reason boundaries and final partial group");
}

void check_first_byte() {
    WSADATA ws{};
    if (WSAStartup(MAKEWORD(2,2),&ws)) {check(false,"socket init");return;}
    const SOCKET server=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    sockaddr_in addr{};
    addr.sin_family=AF_INET;
    addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    int length=sizeof(addr);
    if (server==INVALID_SOCKET || bind(server,reinterpret_cast<sockaddr*>(&addr),length) ||
        listen(server,1) || getsockname(server,reinterpret_cast<sockaddr*>(&addr),&length) || ntohs(addr.sin_port)==8080) {
        check(false,"isolated ephemeral socket"); closesocket(server); WSACleanup(); return;
    }
    {
        live_order::WireTrace capture;
        live_order::Connection client([&](const std::string&,const live_order::WireTrace& tr,std::string_view){
            capture=tr;
        });
        if (!client.open(ntohs(addr.sin_port))) {check(false,"loopback");closesocket(server);WSACleanup();return;}
        const SOCKET peer=accept(server,nullptr,nullptr);
        int calls=0;
        const auto reply=client.get_ppro_single("/Fixture",nullptr,[&] {++calls;return false;});
        char byte{};
        check(reply.definitely_unsent && calls==1 && recv(peer,&byte,1,0)==0,"wire guard sends zero bytes");
        check(!capture.first_send_us && !capture.sent_bytes && !capture.first_read_us,
            "blocked submission never reports dispatch or response");
        closesocket(peer);
    }
    {
        live_order::WireTrace capture;
        live_order::Connection client([&](const std::string&,const live_order::WireTrace& tr,std::string_view){
            capture=tr;
        });
        if (!client.open(ntohs(addr.sin_port))) {check(false,"fixture");closesocket(server);WSACleanup();return;}
        const SOCKET peer=accept(server,nullptr,nullptr);
        std::thread response([peer]{
            char bytes[1024]{};
            if (recv(peer,bytes,sizeof(bytes),0)>0) {
                const char data[]="HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nOK";
                Sleep(15);
                send(peer,data,static_cast<int>(sizeof(data)-1),0);
            }
            closesocket(peer);
        });
        execution_timing::Sample times;
        times.received=execution_timing::now();
        execution_timing::Scope scope(times);
        const auto reply=client.get_ppro_single("/ExecuteOrder?synthetic_only",nullptr,[]{return true;});
        response.join();
        check(reply.framed && capture.start_us<=capture.first_send_us &&
            capture.first_send_us<=capture.first_read_us && capture.first_read_us<=capture.end_us &&
            times.dispatch==capture.first_send_us-times.received && times.reply==capture.end_us-capture.first_send_us,
            "local send timestamp and delayed framed response are separate");
    }
    // Only read-only account reports get the larger bounded body allowance.
    const auto probe=[&](const std::string& path,const std::string& wire) {
        live_order::Connection client;
        if (!client.open(ntohs(addr.sin_port))) return Reply{};
        const auto peer=accept(server,nullptr,nullptr);
        std::thread response([peer,&wire] {
            char bytes[1024]{};
            if (recv(peer,bytes,sizeof(bytes),0)>0) {
                const std::string message="HTTP/1.1 200 OK\r\nConnection: close\r\n"+wire;
                size_t at=0;
                while (at<message.size()) {
                    int n=send(peer,message.data()+at,static_cast<int>(message.size()-at),0);
                    if (n<=0) break;
                    at+=n;
                }
            }
            closesocket(peer);
        });
        auto reply=client.get_ppro_single(path);
        response.join();
        return reply;
    };
    const std::string reports="/GetTransactions?user=FIXTURE";
    std::string xml=R"(<Trader name="FIXTURE"/>)";
    xml.resize(65537,' ');
    const auto chunked=std::string("Transfer-Encoding: chunked\r\n\r\n");
    const auto single=std::string("Content-Length: 65537\r\n\r\n");
    const auto large=probe(reports,single+xml);
    auction_exit::Xml doc;
    check(large.framed && large.body==xml && auction_exit::parse_xml(large,doc),
          "transaction report across former limit");
    check(probe("/GetBlotter?user=FIXTURE",single+xml).body==xml &&
          probe("/GetBlotterExtra",single).size_limit,"exact blotter report path only");
    check(probe("/GetOpenPositions?user=FIXTURE",chunked+"10001\r\n"+xml+"\r\n0\r\n\r\n").body==xml &&
          probe("/GetOpenOrders?user=FIXTURE",single+xml).body==xml,"other report endpoints, including chunked");
    const auto cap=std::to_string(live_order::kReportBytes+1);
    check(probe(reports,"Content-Length: "+cap+"\r\n\r\n").size_limit &&
          probe(reports,chunked+"1\r\nx\r\n400000\r\n").size_limit,"oversized declared and cumulative chunked reports");
    check(probe("/GetOrderState?ordernumber=MOCK",single).size_limit &&
          probe("/GetTransactionsExtra",single).size_limit &&
          probe("/ExecuteOrder?synthetic_only",single).size_limit,"receipt and similar paths keep small body limit");
    check(!probe(reports,single+"<Trader/>").framed && !probe(reports,chunked+"10001\r\n"+xml).framed,
          "truncated reports still blocked");
    closesocket(server);
    WSACleanup();
}
}

static void opening_regressions() {
    market::Row row;
    row.symbol="TEST.NQ";
    row.side="B";
    row.size=100;
    row.auction=0.4672;
    auto_live::Plan plan;
    plan.settings.cushion_pct=2;
    plan.settings.cushion_abs=0.20;
    char wire[32]{};
    long long units=0;
    const auto price=[&](long long expected) {
        return auto_live::entry_price(row,plan,wire,units) && units==expected;
    };
    check(price(48000000),"smaller entry cushion for low price");
    double old=0;
    check(simulation::price_for(row,plan.settings,old) && old==0.67,"paper price unchanged");
    row.side="S";
    check(price(45000000),"short entry uses smaller cushion and floors");
    row.auction=20;
    check(price(1980000000),"absolute cushion smaller on higher price");
    row.side="B";
    check(price(2020000000),"higher-price buy uses fixed if smaller");
    const auto exits=simulation::preview_exit_limits(20,plan.settings,std::nullopt);
    check(exits && exits->sell_long==19.60 && exits->buy_to_cover==20.40,"exit cushion unchanged");
    row.auction=0.20;
    check(!auto_live::entry_price(row,plan,wire,units),"unsafe fixed cushion still blocked");
    row.auction=0.205;
    check(!auto_live::entry_price(row,plan,wire,units),"previous rounded double-price block retained");
    row.auction=0.78;
    plan.settings.cushion_pct=0;
    check(price(98000000),"single fixed input still explicit");
    plan.settings.cushion_pct=2;
    plan.settings.cushion_abs=0;
    check(price(80000000),"single percent input");
    plan.settings.cushion_pct=0;
    row.auction=0.4672;
    check(price(46720000),"zero cushion preserves exact quote");

    const live_order::Ticket ticket{"FIXTURE","TEST.NQ","buy","10","0.67000000","TEST"};
    const std::string rejected=R"(<Transaction Message="OrderStatus" MarketDateTime="20261218-09:25:20.589" Symbol="TEST.NQ" Side="B" OrderNumber="O1" OrderState="Rejected" InfoCode="255" InfoText="Order failed PriceRange - AGGRESSIVE:  OrderPrice 0.67 RefPrice 0.4675 Limit 20.00% aggressive. PRIVATE" />)";
    const auto report=[&](std::string rows) {
        return Reply{200,true,"<Response><Success>true</Success><Content><Trader name=\"FIXTURE\"><Region id=\"1\">"+
            rows+"</Region></Trader></Content><Errors></Errors></Response>"};
    };
    const auto reason=[&](const Reply& reply) {
        return entry_rejection::match(reply,ticket,"2026-12-18","O1","R1");
    };
    check(reason(report(rejected))=="PriceRange - AGGRESSIVE / order $0.67 / ref $0.4675 / limit 20.00%",
          "bounded blotter reason without arbitrary text");
    check(reason(report(rejected+rejected)).empty(),"ambiguous rejection not attributed");
    for (const auto& edit : std::map<std::string,std::string>{{"FIXTURE","OTHER"},{"20261218","20261217"},
            {"TEST.NQ","OTHER.NQ"},{"Side=\"B\"","Side=\"T\""},{"O1","O2"},{"Rejected","Accepted"},
            {"id=\"1\"","id=\"2\""},{"InfoCode=","RequestID=\"R2\" InfoCode="},{"true","false"}}) {
        auto reply=report(rejected);
        reply.body.replace(reply.body.find(edit.first),edit.first.size(),edit.second);
        check(reason(reply).empty(),"reject unrelated or malformed reason");
    }
    auto reply=report(rejected);
    reply.framed=false;
    check(reason(reply).empty(),"incomplete blotter");
    reply=report(rejected);
    reply.size_limit=true;
    check(reason(reply).empty(),"oversized blotter");
}

void burst_guards(const fs::path& root) {
    static std::vector<size_t> observed;
    std::atomic_bool failed{false};
    {
        DisplayPipeline board([](const market::Row& row,ULONGLONG tick,bool valid) {
            observed.push_back((row.sequence==tick && valid==(tick%3!=0)) ? row.sequence : 0);
        },failed);
        market::Row message;
        for (size_t i=1;i<=513;++i) {
            message.sequence=i;
            board.push(message,i,i%3!=0);
        }
        check(board.finish() && !failed && observed.size()==513, "drain worker and synchronous tail");
        bool ordered=true;
        for (size_t i=0;i<observed.size();++i) ordered &= observed[i]==i+1;
        check(ordered, "valid and revoked display rows retain order");
    }
    {
        DisplayPipeline board([](const market::Row&,ULONGLONG,bool){ throw 1; },failed);
        for (size_t i=0;i<128;++i) board.push({},i,true);
        check(!board.finish() && failed, "display exception stops publication and joins");
    }
    auto_live::Plan plan;
    plan.filter.market="NASDAQ";
    plan.filter.side="B";
    plan.budget_top=true;
    plan.settings.shares=10;
    auto_live::FeedRows feed;
    feed.active_plan.store(&plan);
    auto_live::Arrivals snapshot;
    market::Row row{"MOCK.NQ","B","Q",200,4.0,4.0,{}};
    row.market_time="09:26:00.100";
    size_t rev=0;
    fs::path file;
    const auto tick=GetTickCount64();
    {
        trade_audit::Log audit;
        check(audit.open(root/"grouped"),"open grouped audit");
        file=audit.path();
        feed.begin_packet(&audit);
        check(feed.ingest(row,tick,&audit) && !feed.copy_changed(rev,snapshot,true) &&
              audit.write("durable_fence",{},true),"drain earlier records without authorizing");
        row.auction=4.25;
        check(feed.ingest(row,tick+1,&audit) && !feed.copy_changed(rev,snapshot,true) &&
              feed.commit_packet() && feed.copy_changed(rev,snapshot) && rev==2,
              "only final audited correction can publish");
    }
    std::ifstream log(file);
    std::string line;
    for (const auto* expected : {"feed_update","durable_fence","feed_update"})
        check(std::getline(log,line) && line.find(std::string("\"event\":\"")+expected+"\"")!=std::string::npos,
              "grouped and durable records preserve sequence");
    check(!std::getline(log,line),"no repeated audit records");
    if (snapshot.count(row.symbol)) {
        const auto& arrival=snapshot.at(row.symbol);
        const auto total=arrival.inputs.price_units*plan.settings.shares;
        check(arrival.prepared(plan) && arrival.matches_values(plan) && arrival.tick==tick &&
              arrival.row.auction==row.auction && total>0 &&
              arrival.fits(plan,total)==auto_live::Budget::fits &&
              arrival.fits(plan,total-1)==auto_live::Budget::over &&
              arrival.fits(plan,total-1)==auto_live::budget_check(row,plan,total-1),
              "cached inputs never renew clock or cache remaining budget");
        auto_live::Plan other=plan;
        other.filter.side="S";
        check(!arrival.prepared(other) && !arrival.matches_values(other),"different plan falls back to fresh values");
        row.market_time="09:26:00.099";
        check(feed.ingest(row,tick+2) && feed.copy_changed(rev,snapshot) &&
              !snapshot.at(row.symbol).usable && !snapshot.at(row.symbol).prepared(plan),
              "invalidated revision cannot reuse prepared inputs");
    } else check(false,"missing burst quote");
    trade_audit::Log unopened;
    auto_live::FeedRows bad;
    bad.begin_packet(&unopened);
    rev=0;
    check(!bad.ingest(row,tick,&unopened) && !bad.commit_packet() && !bad.copy_changed(rev,snapshot,true),
          "audit failure keeps publication closed");
}

int main() {
    opening_regressions();
    const auto root = fs::temp_directory_path() / ("NextV2_mock_" + std::to_string(GetCurrentProcessId()) +
        "_" + std::to_string(GetTickCount64()));
    if (!fs::create_directory(root)) return 2;
    clock_cases(root);
    slow_clock_cases();
    execution_report_cases();
    decimal_limits();
    ledger_cases(root);
    ledger_startup_cases(root);
    direct_enable_dispatch(root);
    timing_and_feed();
    repeated_during_dispatch(root);
    dispatch_cases(root);
    risk_options(root);
    time_rank_stop(root);
    check_exits(root);
    cross_leg_reports(root);
    check_ioc_deadline(root);
    packet_gate();
    burst_guards(root);
    socket_batch(root);
    check_prior_queries(root);
    repeated_fields();
    rejected_quotes();
    venue_matrix();
    ambiguous_catalog_quotes();
    zero_references(root);
    check_receiver_and_skips(root);
    check_first_byte();
    benchmark(root);
    for (const auto& entry : fs::recursive_directory_iterator(root))
        if (entry.is_regular_file()) fs::remove(entry.path());
    for (const auto& entry : fs::directory_iterator(root)) if (entry.is_directory()) fs::remove(entry.path());
    fs::remove(root);
    std::cout << "Next v2 mock checks=" << checks << " failures=" << failures << '\n';
    return failures ? 1 : 0;
}
