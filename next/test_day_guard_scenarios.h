#pragma once
// Real Runner + Monitor + isolated ledger; all gateway calls are in-memory.
#if !defined(IMBALANCE_LIVE_ENTRY) || !defined(IMBALANCE_AUTO_GUI) || defined(IMBALANCE_HISTORICAL_FIXTURES)
#error Use the production GUI flags for this test.
#endif
#include "day_guard.h"
#include <cstdio>

namespace {
using order_acceptance::Reply;
static_assert(day_guard::passive_poll_slot(121,true,-200) && !day_guard::passive_poll_slot(120,true,-200));
static_assert(!day_guard::passive_poll_slot(0,true,-1) && !day_guard::passive_poll_slot(-1,false,0));
static_assert(day_guard::passive_poll_slot(-1,true,0) && day_guard::passive_poll_slot(-1,true,119));
static_assert(!day_guard::passive_poll_slot(-1,true,120));
const std::string day = "2026-12-16";
enum class Scenario { full, partial, pending, stale, cutoff, mismatch, limit, terminal_limit, late_fill,
                      preexisting, long_position, flat_position, missing_position, wrong_account, working,
                      changed_ticket, changed_class,
                      share_limit, cover_race, cover_lost, cover_rejected,
                      dual_before, dual_cross, dual_race, dual_lost };

void require(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr,"FAIL: %s\n",what); std::exit(1); }
}

template<class Gateway>
void run(const std::filesystem::path& dir, const std::string& kind, bool buying, Scenario scenario, int delay,
         const std::string& cover_class = {}, bool ioc = false) {
    require(std::filesystem::create_directory(dir),"isolated directory");
    std::string error;
    trading_ledger::Ledger ledger;
    require(ledger.open((dir/"mock_ledger").wstring(),day,error)==trading_ledger::OpenResult::ready,"ledger");
    trade_audit::Log audit;
    require(audit.open(dir/"audit"),"audit");
    auto_live::Plan plan;
    plan.opening = kind == "MOO" || kind == "LOO";
    plan.window = plan.opening ? auto_live_window::Window{33900,34200} : auto_live_window::Window{57000,57600};
    plan.catalog_templates = true;
    plan.entry_route = "EDGA_ROUT";
    plan.entry_type = ioc ? "IOC" : "DAY";
    plan.buy = "EDGA Buy ROUT Limit " + plan.entry_type;
    plan.sell = "EDGA Sell->Short ROUT Limit " + plan.entry_type;
    plan.filter.market = "NASDAQ";
    plan.settings.shares = 10;
    plan.max_dollars = 5000;
    plan.exit.requested = true;
    plan.exit_kind = plan.exit.kind = kind;
    plan.exit.cutoff = plan.window.end_second;
    plan.exit.sell = "TEST Sell MOCK " + kind;
    plan.exit.buy = "TEST Buy MOCK " + kind;
    const bool cover = !cover_class.empty();
    if (cover) {
        require(kind=="LOC" && (cover_class=="880" || cover_class=="881"),"NASDAQ cover fixture");
        plan.filter.side = "S";
        plan.window = {57300,57480}; // 15:55 through the exclusive 15:58 ceiling.
        plan.exit.cutoff = plan.window.end_second;
        plan.exit.cover_class = cover_class;
        plan.exit.sell.clear();
        plan.exit.buy = cover_class=="880" ? "NSDQ Buy NSDQ LOC ImbalanceOnly DAY" : "NSDQ Buy NSDQ LOC Regular DAY";
        plan.settings.cushion_pct = 1.0;
        require(plan.entry_end()==57475,"LOC reserve at 15:57:55");
    } else if (plan.exit.limit()) plan.exit.aggressive_pct = 1.0;
    if (scenario == Scenario::limit || scenario == Scenario::late_fill) plan.fill_shares = 4;
    if (scenario == Scenario::terminal_limit) plan.fill_usd = 200;
    if (scenario == Scenario::share_limit) plan.fill_shares = 10;
    require(auto_live::valid_plan(plan,error),"valid continuous entry plan");
    Gateway mock{plan,buying,scenario,(plan.window.start_second+60)*1000,delay};
    if (mock.dual()) {
        plan.later=plan.exit;
        plan.later.kind=plan.opening?"LOO":"LOC";
        plan.later.sell="TEST Sell MOCK "+plan.later.kind;
        plan.later.buy="TEST Buy MOCK "+plan.later.kind;
        plan.later.aggressive_pct=1.0;
        plan.exit_kind+="+"+plan.later.kind;
        mock.clock_ms=mock.boundary()-1000;
    }
    auto_live::FeedRows feed;
    feed.catalog_only = true;
    market::Row quote{"UNIT.NQ",buying ? "B" : "S","Q",500,20.0,21.0,{}};
    quote.market_time = mock.stamp()+".000";
    require(feed.ingest(quote,GetTickCount64(),nullptr,mock.clock_ms),"initial quote");
    auto second = quote;
    second.symbol = "NEXT.NQ";
    second.size = 450;
    require(feed.ingest(second,GetTickCount64(),nullptr,mock.clock_ms),"second rank");
    auto_live::Arrivals rows;
    size_t revision = 0;
    require(feed.copy_changed(revision,rows) && rows.size()==2,"rank snapshot");
    auto_live::Plan combined=plan;
    if (mock.dual()) {
        auto am=plan;
        am.filter.market="AMEX";
        am.later=am.exit={};
        am.exit_kind.clear();
        combined.venues={am,plan};
        combined.exit=combined.later={};
        combined.exit_kind.clear();
        combined.filter.market="NASDAQ+AMEX";
    }
    auto_live::Runner runner(combined,Gateway::user);
    day_guard::Monitor monitor;
    runner.execution_clock = [&] { return mock.clock_ms; };
    runner.track_day = [&](const auto& active,const auto& ticket,const auto& order,const auto& request,int state,const auto& times) {
        require(state==3 && order==Gateway::number && request==Gateway::request && times.entry==mock.clock_ms,"working entry tracked");
        require(active.filter.market=="NASDAQ" && active.venues.empty(),"track only matched venue");
        if (cover) require(ticket.side=="short" && ticket.order_name==active.sell && active.exit.cover_class==cover_class &&
                           active.exit.sell.empty() && active.filter.side=="S","track only the selected short entry");
        // Corrupt only the monitor handoff; all fill, position and clock evidence
        // remains valid. Neither another valid route nor the other LOC class may pass.
        if (scenario==Scenario::changed_ticket || scenario==Scenario::changed_class) {
            auto altered=active;
            auto observed=ticket;
            if (scenario==Scenario::changed_ticket) observed.order_name="EDGX Sell->Short ROUT Limit DAY";
            else altered.exit.cover_class=cover_class=="880" ? "881" : "880";
            monitor.add(altered,observed,order,request,state,times);
            return;
        }
        monitor.add(active,ticket,order,request,state,times);
    };
    std::ostringstream out;
    const auto allowed = [] { return true; };
    const auto connect = [&](auto dispatch,std::string&,const std::string&) { return dispatch(mock,allowed); };
    const auto eligible = [&](const auto& sample) -> const char* {
        return feed.still_current(sample) ? nullptr : "replaced";
    };
    const auto process = [&] { return runner.process(rows,ledger,day,connect,eligible,out,&audit,revision,0,allowed); };
    if (cover && buying) {
        live_order::Ticket ticket;
        long long units=0;
        require(!auto_live::make_entry_ticket(quote,combined,Gateway::user,ticket,units),"no long ticket for cover-only LOC");
        require(process() && !mock.entries && !mock.exits && !monitor.active() && ledger.snapshot().records.empty(),
                "buy imbalance cannot trigger a cover-only strategy");
        return;
    }
    if (scenario==Scenario::preexisting) {
        require(!process() && !mock.entries && !mock.exits && !monitor.active() && ledger.snapshot().records.empty(),
                "non-flat starting position blocks entry");
        return;
    }
    require(process(),"entry processing");
    require(mock.entries==1 && !mock.exits && monitor.active(),"yield to monitor before next rank");
    mock.clock_ms += 200;
    quote.market_time = mock.stamp()+".200";
    if (scenario==Scenario::cover_race) {
        mock.clock_ms=plan.exit.cutoff*1000-100;
        quote.market_time="15:57:59.900"; // Still fresh when only the first-byte clock crosses cutoff.
    }
    quote.side = buying ? "S" : "B";
    quote.continuous = 30.0;
    require(feed.ingest(quote,GetTickCount64(),nullptr,mock.clock_ms),"new CntPx, reversed imbalance");
    const auto poll = [&] { return monitor.poll(mock,allowed,ledger,day,runner,feed,audit,out); };
    if (scenario == Scenario::pending) {
        mock.state = 4;
        require(poll() && monitor.active() && !mock.exits && !mock.cancels,"working partial waits for terminal");
        Sleep(225); // Round-robin state refresh interval is 200 ms.
    }
    mock.state = scenario == Scenario::limit ? 4 : mock.size()=="10" ? 6 : 5;
    if (scenario == Scenario::stale) mock.clock_ms += 5001;
    if (scenario == Scenario::cutoff) mock.clock_ms = plan.exit.cutoff*1000;
    const bool immediate_limit=scenario==Scenario::limit || scenario==Scenario::terminal_limit || scenario==Scenario::share_limit;
    if (!immediate_limit)
        require(poll() && monitor.hold && !monitor.next && !mock.exits && monitor.active(),
                "re-read fills after terminal state before any further dispatch");
    const bool ok = poll();
    const auto snap = ledger.snapshot();
    require(mock.entries==1 && audit.good() && snap.available,"trade and audit ownership");
    if (immediate_limit || scenario==Scenario::late_fill) {
        require(ok && monitor.hit && !mock.exits && snap.records.size()==1 && !snap.unresolved &&
                mock.cancels==(scenario==Scenario::limit ? 1 : 0),"fill limit precedes exit and next rank");
        require(!poll() && mock.entries==1 && !mock.exits && mock.cancels<=1,"latched limit; no retry");
        require(runner.capped() && process() &&
                ledger.snapshot().records.size()==1 && mock.entries==1,"blocked runner remains stopped");
    } else if (scenario==Scenario::cover_race || scenario==Scenario::cover_lost || scenario==Scenario::cover_rejected) {
        using namespace trading_ledger;
        const auto state=scenario==Scenario::cover_race ? State::blocked :
            scenario==Scenario::cover_lost ? State::unknown : State::rejected;
        const int sends=scenario==Scenario::cover_race ? 0 : 1;
        require(!ok && runner.entries_stopped && mock.exits==sends && !mock.cancels &&
                snap.records.size()==2 && snap.unresolved==(state==State::unknown) &&
                std::any_of(snap.records.begin(),snap.records.end(),[&](const auto& record) {
                    return record.session==Session::closing && record.symbol=="UNIT.NQ" && record.state==state;
                }),"blocked, lost or rejected cover retains its exact claim");
        require(runner.capped() && process() && mock.entries==1 && mock.exits==sends &&
                ledger.snapshot().records.size()==2,"no retry after a failed cover");
    } else if (scenario==Scenario::dual_race || scenario==Scenario::dual_lost) {
        const bool lost=scenario==Scenario::dual_lost;
        require(!ok && runner.entries_stopped && mock.exits==(lost?1:0) &&
                snap.records.size()==2 && snap.unresolved==lost && !mock.cancels,
                "first byte boundary or unknown exit retains claims and stops without another send");
    } else if (scenario==Scenario::mismatch || scenario==Scenario::stale || scenario==Scenario::cutoff ||
               scenario==Scenario::long_position || scenario==Scenario::flat_position ||
               scenario==Scenario::missing_position || scenario==Scenario::wrong_account || scenario==Scenario::working ||
               scenario==Scenario::changed_ticket || scenario==Scenario::changed_class) {
        require(!ok && runner.entries_stopped && !mock.exits && !mock.cancels && snap.records.size()==1,"unsafe exit blocked");
    } else {
        require(ok && !monitor.active() && !monitor.hit && mock.exits==1 && mock.exit_checks==1 &&
                !mock.cancels && runner.watches.empty() && snap.records.size()==2 && !snap.unresolved &&
                out.str().find("EXIT FLAT: UNIT.NQ")!=std::string::npos,"verified exit and flat position");
        require(poll() && mock.exits==1,"no duplicate exit after completion");
    }
}

template<class Gateway>
int run_matrix(int delay) {
    const auto directory = std::filesystem::temp_directory_path() /
        ("day_mock_" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(GetTickCount64()));
    require(std::filesystem::create_directory(directory),"isolated fixture root");
    int count = 0;
    const auto test = [&](const std::string& type,bool buy,Scenario scenario) {
        run<Gateway>(directory/std::to_string(++count),type,buy,scenario,delay);
    };
    for (const auto* type : {"MOO","MOC","LOO","LOC"}) {
        for (bool buy : {true,false}) {
            test(type,buy,Scenario::full);
            test(type,buy,Scenario::partial);
        }
    }
    test("LOC",true,Scenario::pending);
    test("LOC",true,Scenario::stale);
    test("LOO",false,Scenario::stale);
    test("MOC",true,Scenario::cutoff);
    test("MOO",false,Scenario::mismatch);
    test("MOC",true,Scenario::limit);
    test("LOC",false,Scenario::terminal_limit);
    test("MOC",true,Scenario::late_fill);
    for (const auto* type : {"MOO","MOC"}) for (bool buying : {true,false})
        for (auto s : {Scenario::dual_before, Scenario::dual_cross, Scenario::dual_race, Scenario::dual_lost})
            test(type,buying,s);
    return count;
}
} // namespace
