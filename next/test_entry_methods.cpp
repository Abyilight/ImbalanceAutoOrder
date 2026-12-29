// Production parsing, binding and dispatch gates with synthetic data only.
// No broker, socket, account, profile scan or historical fixture overrides.
#if !defined(IMBALANCE_LIVE_ENTRY) || !defined(IMBALANCE_AUTO_GUI) || defined(IMBALANCE_HISTORICAL_FIXTURES)
#error Use the production GUI build flags
#endif
#include "auto_live.cpp"
#include <fstream>

namespace {
using Plans=std::vector<auto_live::Plan>;
using Pair=ppro_template_provider::Pair;
using Scan=auto_exits::Snapshot;
using Path=std::filesystem::path;
using Words=std::vector<std::wstring>;
constexpr int regular=16*3600, early=13*3600;
const std::string epoch="2026-12-16_05-34-45/"+std::string(64,'A');
const std::string test_day="2026-12-17";
const auto* const split_route=L"NASDAQ:EDGA_ROUT,AMEX:ARCA_ARCX";
#define REQUIRE(expr) do { if (!(expr)) { std::cerr<<"FAIL line "<<__LINE__<<": " #expr "\n"; return false; } } while (false)

bool catalog(Scan& result,int close=regular) {
    // Saved BSC and built-in BC are distinct. Only the former can supply
    // an ordinary Sell for an exit as well as Sell->Short for entry.
    const auto json=R"({"schema":"next-ppro-auction-v1","user":"MOCK","pid":123,"generation":")"+epoch+
        R"(","rows":{"0":{"market":"NASDAQ","kind":"MOO","id":"888","format":"NSDQ %Side% NSDQ MOO Regular OnOpen","sides":"BS"},)"
        R"("1":{"market":"NASDAQ","kind":"LOO","id":"882","format":"NSDQ %Side% NSDQ LOO %RefSide% ImbalanceOnly OnOpen","sides":"BSC"},)"
        R"("2":{"market":"NASDAQ","kind":"MOC","id":"886","format":"NSDQ %Side% NSDQ MOC DAY","sides":"BS"},)"
        R"("3":{"market":"NASDAQ","kind":"LOC","id":"880","format":"NSDQ %Side% NSDQ LOC %RefSide% ImbalanceOnly DAY","sides":"BSC"},)"
        R"("4":{"market":"NYSE","kind":"LOO","id":"2842","format":"NYSE %Side% NYSE LOO %RefSide% OnOpen","sides":"BC","source":"preset"},)"
        R"("5":{"market":"AMEX","kind":"LOO","id":"2689","format":"NYSE %Side% NYSEAmerican(AMEX) LOO %RefSide% OnOpen","sides":"BC","source":"preset"},)"
        R"("6":{"market":"AMEX","kind":"LOC","id":"2690","format":"NYSE %Side% NYSEAmerican(AMEX) LOC %RefSide% DAY","sides":"BC","source":"preset"},)"
        R"("7":{"market":"NASDAQ","kind":"LOO","id":"883","format":"NSDQ %Side% NSDQ LOO %RefSide% Regular OnOpen","sides":"BC","source":"preset"},)"
        R"("8":{"market":"NASDAQ","kind":"LOC","id":"881","format":"NSDQ %Side% NSDQ LOC %RefSide% Regular DAY","sides":"BC","source":"preset"}}})";
    return auto_exits::accept(json,0,close,result);
}

bool options(const Path& path,Plans& plans,const std::string& selection,const std::wstring& mode,
             const Words& flags, const std::string& side={}) {
    preview_config::Config settings;
    settings.strategies.front().filter.market=selection;
    settings.strategies.front().filter.side=side;
    settings.strategies.front().shares="2";
    std::string error;
    if (!preview_config::save(path.wstring(),settings,error)) return false;
    Words args{L"fixture",mode,L"--settings",path.wstring(),L"--window-et",
        mode==L"close" ? L"15:40-16:00" : L"09:25-09:30",L"--max-notional",L"500",L"--max-price",L"50"};
    if (mode==L"both") args.insert(args.end(),{L"--close-window-et",L"15:40-16:00"});
    args.insert(args.end(),flags.begin(),flags.end());
    std::vector<wchar_t*> argv;
    for (auto& arg:args) argv.push_back(arg.data());
    unsigned short port=0;
    plans.clear();
    return parse_options(static_cast<int>(argv.size()),argv.data(),plans,port,error,preview_config::encode(settings))
        && !port && !plans.empty();
}

SYSTEMTIME calendar_time(WORD yr, WORD month, WORD day, WORD h, WORD m=0, WORD s=0) {
    SYSTEMTIME time{yr,month,0,day,h,m,s,0};
    FILETIME file{};
    if (!SystemTimeToFileTime(&time,&file) || !FileTimeToSystemTime(&file,&time)) return {};
    return time;
}

bool schedule_tests(const Path& path, Scan pinned) {
    Plans plans;
    std::string error;
    const auto choose=[&](SYSTEMTIME click) { return select_session(click,plans,&pinned,error); };
    const auto after=calendar_time(2026,12,17,17,35,50);
    const Words route{L"--entry-route",L"EDGA_ROUT"};
    REQUIRE(options(path,plans,"NASDAQ",L"open",route));
    const auto next=choose(after);
    REQUIRE(next && next->deferred && !next->skipped && next->label()=="2026-12-18 09:25:00 ET" &&
            next->end==34200 && next->close==regular);
    const auto day_is=[&](SYSTEMTIME click, const char* wanted) {
        const auto target=choose(click);
        return target && target->day==wanted && target->deferred==(target->day!=live_schedule::date(click));
    };
    REQUIRE(day_is(calendar_time(2026,12,17,9,24,59),"2026-12-17"));
    REQUIRE(day_is(calendar_time(2026,12,17,9,29,59),"2026-12-17"));
    REQUIRE(day_is(calendar_time(2026,12,17,9,30),"2026-12-18"));
    REQUIRE(day_is(calendar_time(2026,12,18,16),"2026-12-21"));
    REQUIRE(day_is(calendar_time(2026,12,19,8),"2026-12-21"));
    REQUIRE(day_is(calendar_time(2026,12,20,16),"2026-12-21"));
    REQUIRE(day_is(calendar_time(2026,12,24,13),"2026-12-28"));
    REQUIRE(day_is(calendar_time(2026,12,25,9),"2026-12-28"));
    REQUIRE(day_is(calendar_time(2026,12,31,17),"2027-01-04"));
    REQUIRE(day_is(calendar_time(2028,2,28,20),"2028-02-29"));
    REQUIRE(!choose(calendar_time(2028,12,29,16)));
    REQUIRE(!choose(calendar_time(2029,1,2,8)));
    for (const bool spring : {true,false}) {
        const auto friday=calendar_time(2027,spring?3:11,spring?12:5,18);
        const auto monday=calendar_time(2027,spring?3:11,spring?15:8,spring?13:14,23);
        SYSTEMTIME local{};
        std::string day;
        REQUIRE(trading_ledger::eastern_time(monday,local,day,error));
        REQUIRE(local.wHour==9 && local.wMinute==23 && day_is(friday,day.c_str()));
    }
    REQUIRE(options(path,plans,"NASDAQ",L"both",route));
    auto target=choose(calendar_time(2026,12,17,9,30));
    REQUIRE(target && !target->deferred && target->skipped && target->start==56400);
    target=choose(after);
    REQUIRE(target && target->deferred && !target->skipped && target->start==33900);
    REQUIRE(options(path,plans,"NASDAQ",L"close",route));
    REQUIRE(day_is(calendar_time(2026,12,17,15,59,59),"2026-12-17"));
    REQUIRE(day_is(calendar_time(2026,12,17,16),"2026-12-18"));
    REQUIRE(!choose(calendar_time(2026,12,23,16)) && error.find("13:00:00")!=error.npos);
    REQUIRE(!choose(calendar_time(2026,12,24,10)));
    REQUIRE(day_is(calendar_time(2026,12,24,13),"2026-12-28"));
    plans.front().window={45900,46800};
    target=choose(calendar_time(2026,12,23,16));
    REQUIRE(target && target->day=="2026-12-24" && target->close==early && target->start==45900);
    plans.front().window={34200,34200};
    REQUIRE(!choose(after));
    plans.front().window={34000,34300};
    REQUIRE(!choose(after));

    REQUIRE(auto_exits::select_candidate(pinned,3,"880"));
    REQUIRE(!options(path,plans,"NASDAQ",L"close",{L"--close-entry",L"LOC"}));
    REQUIRE(options(path,plans,"NASDAQ",L"close",{L"--entry-route",L"EDGA_ROUT",L"--close-exit",L"LOC"}));
    REQUIRE(!select_session(after,plans,nullptr,error));
    REQUIRE(day_is(calendar_time(2026,12,17,15,57,54),"2026-12-17"));
    REQUIRE(day_is(calendar_time(2026,12,17,15,57,55),"2026-12-18"));
    REQUIRE(plans.front().window.end_second==regular); // Scheduling did not mutate the input.
    REQUIRE(options(path,plans,"NASDAQ+AMEX",L"close",
                    {L"--entry-route",split_route,L"--close-exit",L"NASDAQ:LOC"}));
    REQUIRE(day_is(calendar_time(2026,12,17,15,58),"2026-12-17")); // AMEX still open.
    REQUIRE(day_is(after,"2026-12-18"));

    // Target-day policy must be picked before checking the date-specific
    // pinned templates; neither a stale pin nor a later wake may extend it.
    {
        Scan half;
        REQUIRE(catalog(half,early) && auto_exits::select_candidate(half,3,"881"));
        REQUIRE(options(path,plans,"NASDAQ",L"close",
            {L"--entry-route",L"EDGA_ROUT",L"--close-exit",L"LOC"},"S"));
        auto& closing=plans.front();
        closing.window={12*3600+55*60,early};
        const auto afternoon=calendar_time(2026,12,23,14);
        const auto morning=calendar_time(2026,12,23,10);
        REQUIRE(!select_session(morning,plans,&half,error)); // stale early pin on a regular day
        REQUIRE(!select_session(afternoon,plans,&pinned,error)); // stale regular pin on an early target
        for (const auto click:{calendar_time(2026,12,23,12,59,55),afternoon,calendar_time(2026,12,23,16)}) {
            const auto selected=select_session(click,plans,&half,error);
            REQUIRE(selected && selected->deferred && selected->day=="2026-12-24" && selected->close==early &&
                selected->start==46500 && selected->end==46675 && selected->skipped==0);
        }
        REQUIRE(day_is(calendar_time(2026,12,23,12,59,54),"2026-12-23"));
        auto wake=half;
        wake.pid=456;
        wake.generation.replace(0,19,"2026-12-24_04-13-05");
        auto rechecked=plans;
        REQUIRE(prepare_auctions(rechecked,wake,half,early,error,auto_exits::SelectionCheck::scheduled_wake));
        REQUIRE(rechecked[0].entry_end()==46675 && rechecked[0].exit.cover_class=="881");
        wake.rows[3][2]=L"15:58:00";
        rechecked=plans;
        REQUIRE(!prepare_auctions(rechecked,wake,half,early,error,auto_exits::SelectionCheck::scheduled_wake));
        closing.second_period=true;
        REQUIRE(select_session(afternoon,plans,&half,error,&half));
        REQUIRE(!select_session(afternoon,plans,&half,error,&pinned));
        closing.second_period=false;
        REQUIRE(day_is(calendar_time(2026,12,24,12,57,55),"2026-12-28"));
        REQUIRE(!choose(calendar_time(2026,12,24,12,57,54)));
        auto manual=closing;
        manual.exit_kind.clear();
        manual.exit.requested=false;
        manual.window={early,early+600};
        plans.push_back(manual);
        REQUIRE(day_is(calendar_time(2026,12,23,13,1),"2026-12-23"));
        std::cout<<"R64 TARGET-DAY LOC CUTOFF PASSED (both close periods, stale pins, wake, manual window)\n";
    }

    // Real wait and audit code, with a synthetic ET clock and isolated stop markers.
    const auto dir=path.parent_path();
    const StopFiles marker{dir/"local.stop",dir/"shared.stop"};
    enum class Case { ready, inside, late, tomorrow, rewind, no_clock, button, local, shared, bad_log };
    for (const auto mode : {Case::ready,Case::inside,Case::late,Case::tomorrow,Case::rewind,
                            Case::no_clock,Case::button,Case::local,Case::shared,Case::bad_log}) {
        std::ostringstream messages;
        std::atomic_bool stop{false};
        auto_live_runtime::Interaction ui{stop,messages,{},{}};
        std::vector<std::string> events;
        ui.schedule=[&](const std::string& label){events.push_back(label);return true;};
        int sleeps=0;
        const auto clock=[&](SYSTEMTIME& now,std::string& day) {
            if (sleeps>2) return false;
            if (!sleeps) now=after;
            else if (sleeps==1) now=calendar_time(2026,12,18,9,22,59);
            else if (mode==Case::no_clock) return false;
            else if (mode==Case::late) now=calendar_time(2026,12,18,9,30);
            else if (mode==Case::tomorrow) now=calendar_time(2026,12,19,9);
            else if (mode==Case::rewind) now=after;
            else now=calendar_time(2026,12,18,9,mode==Case::inside?26:23);
            day=live_schedule::date(now);
            return true;
        };
        const auto pause=[&]{
            if (++sleeps==2) {
                if (mode==Case::button) stop=true;
                if (mode==Case::local) std::ofstream(marker.local)<<"stop";
                if (mode==Case::shared) std::ofstream(marker.shared)<<"stop";
            }
        };
        Path log;
        const bool ready=mode==Case::ready || mode==Case::inside;
        {
            trade_audit::Log audit;
            if (mode!=Case::bad_log) REQUIRE(audit.open(dir));
            REQUIRE(await_schedule(*next,test_day,marker,audit,ui,clock,pause)==ready);
            log=audit.path();
        }
        if (mode==Case::bad_log) { REQUIRE(events.empty() && !sleeps); continue; }
        REQUIRE(sleeps==2 && events.size()==(ready?2u:1u) && events.front()==next->label());
        if (ready) REQUIRE(events.back().empty());
        else if (mode==Case::button || mode==Case::shared || mode==Case::local)
            REQUIRE(ui.outcome==StartOutcome::stopped_before_arm);
        else REQUIRE(ui.outcome==StartOutcome::clock_or_window);
        {
            std::ifstream file(log);
            std::string first,last,extra;
            REQUIRE(std::getline(file,first) && std::getline(file,last) && !std::getline(file,extra));
            REQUIRE(first.find("live_scheduled")!=first.npos && first.find("2026-12-18")!=first.npos);
            REQUIRE(last.find(ready?"schedule_preflight":"schedule_ended")!=last.npos);
        }
        REQUIRE(std::filesystem::remove(log));
        if (mode==Case::local) REQUIRE(std::filesystem::remove(marker.local));
        if (mode==Case::shared) REQUIRE(std::filesystem::remove(marker.shared));
    }
    std::cout<<"R53 SCHEDULE PASSED (ET, DST, early close, deadlines, stops, expiry, audit; offline)\n";
    return true;
}

bool parsing(const Path& path) {
    Plans plans;
    const auto both=[&](const Words& flags) {return options(path,plans,"NASDAQ",L"both",flags);};
    REQUIRE(!both({L"--open-entry",L"LOO",L"--close-entry",L"LOC"}));
    REQUIRE(both({L"--entry-route",L"EDGA_ROUT",L"--max-cushion-pct",L"12.34567891"}));
    for (const auto& session:plans) REQUIRE(session.max_cushion_pct_1e8==1234567891);
    for (auto bad : {L"",L"0",L"-1",L"100",L"1e1",L"10.000000001"})
        REQUIRE(!both({L"--entry-route",L"EDGA_ROUT",L"--max-cushion-pct",bad}));
    for (const auto& bad:std::vector<Words>{
            {L"--open-entry",L"LOO",L"--close-entry",L"LOC",L"--entry-route",L"EDGA_ROUT"},
            {L"--open-entry",L"LOO",L"--close-entry",L"LOC",L"--open-exit",L"MOO"},
            {L"--open-entry",L"LOO",L"--close-entry",L"LOC",L"--close-exit",L"MOC+LOC"},
            {L"--open-entry",L"LOO",L"--close-entry",L"IOC"},
            {L"--open-entry",L"DAY",L"--close-entry",L"LOC"},
            {L"--open-entry",L"LOO",L"--open-exit",L"LOO",L"--entry-route",L"EDGA_ROUT"},
            {L"--close-entry",L"LOC",L"--close-exit",L"MOC",L"--entry-route",L"EDGA_ROUT"}})
        REQUIRE(!both(bad));
    for (const auto* wrong:{L"MOO",L"MOC",L"LOO",L"LOC",L"loo",L"LOO+IOC",L"IOC+LOO",L"LOO "}) {
        REQUIRE(!options(path,plans,"NASDAQ",L"open",{L"--open-entry",wrong}));
        REQUIRE(!options(path,plans,"NASDAQ",L"open",{L"--open-entry",wrong,L"--entry-route",L"EDGA_ROUT"}));
    }
    for (const auto* wrong:{L"MOO",L"MOC",L"LOO",L"LOC",L"loc",L"LOC+IOC",L"LOC "}) {
        REQUIRE(!options(path,plans,"NASDAQ",L"close",{L"--close-entry",wrong}));
        REQUIRE(!options(path,plans,"NASDAQ",L"close",{L"--close-entry",wrong,L"--entry-route",L"EDGA_ROUT"}));
    }
    return true;
}

bool resolve_pair(const auto_live::Plan& leg,Pair& pair) {
    const auto* spec=auto_live::entry_route(leg.entry_route,leg.entry_type);
    if (!spec || !leg.continuous_entry()) return false;
    pair={spec->buy,spec->short_sell,epoch+"/"+spec->preset_id+"/"+spec->preset_id,
          leg.entry_type=="IOC" ? "preset_ioc" : "preset_day"};
    return true;
}

bool scheduled_rebind(const Path& path, const Scan& pinned) {
    const auto wake=auto_exits::SelectionCheck::scheduled_wake;
    const std::string next="2026-12-18_04-13-05/"+std::string(64,'A');
    Plans plans;
    std::string error;
    REQUIRE(options(path,plans,"NASDAQ+AMEX",L"both",{L"--open-entry",L"DAY",L"--close-entry",L"IOC",
        L"--entry-route",split_route,L"--open-exit",L"NASDAQ:LOO",L"--close-exit",L"NASDAQ:MOC+LOC"}));
    auto first=plans;
    auto original=pinned;
    REQUIRE(prepare_auctions(first,original,pinned,regular,error));
    Pairs before,after;
    REQUIRE(collect_entries(first,original,123,"MOCK",resolve_pair,before,error) && before.size()==4);
    auto fresh=pinned;
    fresh.pid=456;
    fresh.generation=next;
    REQUIRE(!prepare_auctions(plans,fresh,pinned,regular,error)); // not a scheduled wake
    REQUIRE(prepare_auctions(plans,fresh,pinned,regular,error,wake));
    const auto restarted=[&](const auto_live::Plan& leg,Pair& pair) {
        if (!resolve_pair(leg,pair)) return false;
        pair.generation.replace(0,epoch.size(),next);
        return true;
    };
    REQUIRE(!collect_entries(plans,fresh,123,"MOCK",restarted,after,error));
    REQUIRE(!collect_entries(plans,fresh,456,"OTHER",restarted,after,error));
    REQUIRE(!collect_entries(plans,fresh,456,"MOCK",resolve_pair,after,error)); // mixed epochs
    REQUIRE(collect_entries(plans,fresh,456,"MOCK",restarted,after,error));
    REQUIRE(!(before==after) && same_scheduled_entries(before,after) && same_scheduled_entries(before,before));
    REQUIRE(!same_scheduled_entries({},{}));
    const PairKey key{"NASDAQ","IOC","EDGA_ROUT"};
    for (int change=0;change<10;++change) {
        auto bad=after;
        auto& leg=bad.at(key);
        switch (change) {
        case 0: leg.buy+="x"; break;
        case 1: leg.sell+="x"; break;
        case 2: leg.source="configured_ioc"; break;
        case 3: leg.generation=next+"/888/888"; break;
        case 4: leg.generation[next.size()-1]='B'; break;
        case 5: bad.emplace(PairKey{"NYSE","IOC","EDGA_ROUT"},leg); bad.erase(key); break;
        case 6: bad.emplace(PairKey{"NASDAQ","DAY","EDGA_ROUT"},leg); bad.erase(key); break;
        case 7: bad.erase(key); break;
        case 8: leg.source.clear(); break;
        case 9: leg.generation.clear(); break;
        }
        REQUIRE(!same_scheduled_entries(before,bad) && !same_scheduled_entries(bad,before));
    }
    for (const auto& invalid:std::vector<std::string>{"",next,next+"/1/2",next+"/0/0",next+"/01/01",
            next+"/1/1/1",next+"/x/x",next+"/123456789/123456789",next+"z/1/1",
            "2026-02-29_04-13-05/"+std::string(64,'A')+"/1/1",
            "2026-12-18_24-00-00/"+std::string(64,'A')+"/1/1",
            "2026-12-18_04-13-05/"+std::string(64,'G')+"/1/1"}) {
        auto bad=after;
        bad.at(key).generation=invalid;
        REQUIRE(!same_scheduled_entries(bad,bad));
    }
    exit_setup::Selection mask{};
    REQUIRE(requested_auctions(plans,mask));
    auto current=fresh;
    current.pid=0;
    REQUIRE(!auto_exits::apply_selection(current,pinned,mask,wake));
    current=fresh;
    current.generation[18]='6';
    REQUIRE(!auto_exits::apply_selection(current,fresh,mask)); // another restart at final verification
    current=fresh;
    current.pid++;
    REQUIRE(!auto_exits::apply_selection(current,fresh,mask));
    std::cout<<"R54 SCHEDULED REBIND PASSED (synthetic; exact keys, sides, class, login and recheck)\n";
    return true;
}

bool verify_binding(Plans& plans,const Scan& pinned,size_t expected_calls,int close=regular) {
    std::string error;
    size_t probes=0;
    const auto resolve=[&](const auto_live::Plan& leg,Pair& pair) {
        ++probes;
        return resolve_pair(leg,pair);
    };
    Pairs entries;
    const auto original=plans;
    for (int pass=0;pass<2;++pass) {
        plans=original;
        Scan fresh;
        REQUIRE(catalog(fresh,close));
        REQUIRE(prepare_auctions(plans,fresh,pinned,close,error));
        Pairs current;
        REQUIRE(collect_entries(plans,fresh,123,"MOCK",resolve,current,error));
        REQUIRE(!current.empty() && (!pass || entries==current));
        entries=std::move(current);
    }
    REQUIRE(probes==expected_calls*2);
    for (auto& session:plans) {
        session.catalog_templates=true;
        for (auto& leg:auto_live::by_market(session)) {
            const auto& p=entries.at(entry_key(leg));
            REQUIRE(!leg.entry_route.empty() && leg.continuous_entry());
            leg.buy=p.buy;
            leg.sell=p.sell;
            leg.catalog_templates=true;
            REQUIRE(auto_live::valid_plan(leg,error));
        }
    }
    return true;
}

bool short_covers(const Path& path) {
    const auto json=R"({"schema":"next-ppro-auction-v1","user":"MOCK","pid":123,"generation":")"+epoch+
        R"(","rows":{"0":{"market":"NASDAQ","kind":"LOC","id":"880","format":"NSDQ %Side% NSDQ LOC %RefSide% ImbalanceOnly DAY","sides":"BC"},)"
        R"("1":{"market":"NASDAQ","kind":"LOC","id":"881","format":"NSDQ %Side% NSDQ LOC %RefSide% Regular DAY","sides":"BC","source":"preset"},)"
        R"("2":{"market":"NASDAQ","kind":"MOC","id":"886","format":"NSDQ %Side% NSDQ MOC DAY","sides":"BS"}}})";
    Scan base;
    REQUIRE(auto_exits::accept(json,0,regular,base));
    std::string error;
    for (auto id:{"880","881"}) for (auto method:{L"DAY",L"IOC"}) {
        auto pinned=base;
        REQUIRE(auto_exits::select_candidate(pinned,3,id));
        REQUIRE(auto_exits::cover_available(pinned,3) && !auto_exits::cover_available(pinned,2));
        const Words flags{L"--close-entry",method,L"--entry-route",L"EDGA_ROUT",L"--close-exit",L"LOC"};
        Plans plans;
        REQUIRE(options(path,plans,"NASDAQ",L"close",flags,"S"));
        auto wake=base;
        wake.pid=456;
        wake.generation.replace(0,19,"2026-12-18_04-13-05");
        REQUIRE(prepare_auctions(plans,wake,pinned,regular,error,auto_exits::SelectionCheck::scheduled_wake));
        REQUIRE(plans.front().exit.cover_class==id && plans.front().exit.exact_cover() && plans.front().exit.sell.empty());
        for (auto side:{"","B","N","S"}) {
            REQUIRE(options(path,plans,"NASDAQ",L"close",flags,side));
            auto fresh=base;
            plans[0].window.start_second=57300; // 15:55:00 ET
            const bool pass=prepare_auctions(plans,fresh,pinned,regular,error);
            REQUIRE(pass==(plans[0].filter.side=="S"));
            if (!pass) REQUIRE(error.find("No verified PPro8 Sell and Buy pair")!=error.npos);
        }
        auto& p=plans[0];
        REQUIRE(p.exit.cover_class==id && p.exit.exact_cover() && p.exit.sell.empty());
        REQUIRE(p.entry_end()==57475 && p.exit_at(57479) && !p.exit_at(57480));
        REQUIRE(p.exit.buy==auto_exits::ascii(pinned.rows[3][1]));
        Pairs pairs;
        REQUIRE(collect_entries(plans,pinned,123,"MOCK",resolve_pair,pairs,error));
        p.catalog_templates=true;
        p.buy=pairs.at(entry_key(p)).buy;
        p.sell=pairs.at(entry_key(p)).sell;
        market::Row row{"TEST.NQ","S","Q",1000,10,10,{}};
        live_order::Ticket t;
        long long units=0;
        REQUIRE(auto_live::make_entry_ticket(row,p,"MOCK",t,units) && t.side=="short");
        const auto buy=auction_exit::executable_path(t,p.exit,2,"10.00000000");
        REQUIRE(buy.find("ordername="+order_acceptance::encode(p.exit.buy)+"&shares=2&limitprice=10.00000000")!=buy.npos);
        REQUIRE(auction_exit::executable_path(t,p.exit,3,"10").empty());
        REQUIRE(auction_exit::executable_path(t,p.exit,0,"10").empty());
        REQUIRE(auction_exit::executable_path(t,p.exit,2,"").empty());
        REQUIRE(auction_exit::executable_path(t,p.exit,2,"0").empty());
        auto other=t;
        other.side="buy";
        REQUIRE(auction_exit::executable_path(other,p.exit,2,"10").empty());
        row.side="B";
        REQUIRE(!auto_live::make_entry_ticket(row,p,"MOCK",t,units));
        row.side="S";
        for (int change=0;change<8;++change) {
            auto bad=p;
            if (!change) bad.filter.side.clear();
            if (change==1) bad.exit.sell=p.sell;
            if (change==2) bad.exit.cover_class=bad.exit.cover_class=="880"?"881":"880";
            if (change==3) bad.exit.buy.clear();
            if (change==4) bad.exit.cutoff++;
            if (change==5) bad.later=bad.exit;
            if (change==6) bad.filter.market="AMEX";
            if (change==7) bad.exit.cover_class.clear();
            REQUIRE(!auto_live::make_entry_ticket(row,bad,"MOCK",t,units));
        }
        auto combined=p;
        combined.venues={p};
        combined.filter.market="NASDAQ+NYSE";
        combined.exit={};
        combined.exit_kind.clear();
        REQUIRE(auto_live::make_entry_ticket(row,combined,"MOCK",t,units));
        combined.filter.side="B";
        REQUIRE(!auto_live::make_entry_ticket(row,combined,"MOCK",t,units));
        for (int change=0;change<8;++change) {
            auto fresh=base;
            auto& c=fresh.candidates[3][std::string(id)=="880"?0:1];
            if (!change) c.buy=L"NSDQ Buy NSDQ LOC DAY";
            if (change==1) c.short_sell.clear();
            if (change==2) c.source="unknown";
            if (change==3) c.sides="S";
            if (change==4) c.id="999";
            if (change==5) ++fresh.pid;
            if (change==6) fresh.generation[23]='D';
            if (change==7) fresh.user="OTHER";
            auto attempt=plans;
            REQUIRE(!prepare_auctions(attempt,fresh,pinned,regular,error));
        }
        auto dual=plans;
        dual[0].exit_kind="MOC+LOC";
        auto fresh=base;
        REQUIRE(!prepare_auctions(dual,fresh,pinned,regular,error));
        auto late=plans;
        late[0].window.start_second=57475;
        fresh=base;
        REQUIRE(!prepare_auctions(late,fresh,pinned,regular,error));
    }
    std::cout<<"NASDAQ LOC SHORT COVER GATES PASSED (saved S only, 880 and 881, simulated)\n";
    return true;
}

bool rechecks(const Path& path,const Scan& pinned) {
    Plans plans;
    std::string error;
    REQUIRE(options(path,plans,"NASDAQ+AMEX",L"both",{L"--open-entry",L"DAY",L"--close-entry",L"IOC",
            L"--entry-route",split_route}));
    REQUIRE(verify_binding(plans,pinned,4));
    Pairs pairs;
    REQUIRE(collect_entries(plans,{},123,"MOCK",resolve_pair,pairs,error) && pairs.size()==4);
    REQUIRE(pairs.at({"NASDAQ","DAY","EDGA_ROUT"}).generation==epoch+"/966/966");
    REQUIRE(pairs.at({"NASDAQ","IOC","EDGA_ROUT"}).generation==epoch+"/967/967");
    REQUIRE(pairs.at({"AMEX","DAY","ARCA_ARCX"}).generation==epoch+"/789/789");
    REQUIRE(pairs.at({"AMEX","IOC","ARCA_ARCX"}).generation==epoch+"/790/790");
    for (int change=0;change<7;++change) {
        const auto altered=[&](const auto_live::Plan& leg,Pair& pair) {
            pair=pairs.at(entry_key(leg));
            if (leg.filter.market=="NASDAQ" && leg.entry_type=="IOC") {
                if (change==0) pair=pairs.at({"NASDAQ","DAY","EDGA_ROUT"});
                if (change==1) pair=pairs.at({"AMEX","IOC","ARCA_ARCX"});
                if (change==2) pair.generation[22]='C';
                if (change==3) pair.source="unknown";
                if (change==4) pair.generation=epoch+"/967/966";
                if (change==5) pair.generation=epoch+"/966/966";
                if (change==6) return false;
            }
            return true;
        };
        Pairs rejected;
        REQUIRE(!collect_entries(plans,{},123,"MOCK",altered,rejected,error));
    }
    REQUIRE(options(path,plans,"NASDAQ",L"both",{L"--open-entry",L"IOC",L"--close-entry",L"IOC",
            L"--entry-route",L"EDGA_ROUT",L"--open-exit",L"MOO+LOO",L"--close-exit",L"MOC+LOC"}));
    exit_setup::Selection selected{},expected{};
    for (int i=0;i<4;++i) expected[i]=true;
    REQUIRE(requested_auctions(plans,selected) && selected==expected);
    const auto unbound=plans;
    REQUIRE(verify_binding(plans,pinned,1));
    REQUIRE(plans[0].exit_at(34079)==&plans[0].exit && plans[0].exit_at(34080)==&plans[0].later);
    REQUIRE(plans[1].exit_at(57299)==&plans[1].exit && plans[1].exit_at(57300)==&plans[1].later);
    REQUIRE(plans[0].entry_end()==34165 && plans[1].entry_end()==57475);
    for (int n=0;n<4;++n) {
        auto fresh=pinned;
        fresh.candidates[n].erase(fresh.candidates[n].begin());
        auto attempted=unbound;
        REQUIRE(!prepare_auctions(attempted,fresh,pinned,regular,error));
    }
    for (int change=0;change<6;++change) {
        auto fresh=pinned;
        if (change==0) fresh.pid++;
        if (change==1) fresh.user="OTHER";
        if (change==2) fresh.generation[24]='F';
        if (change==3) fresh.rows[1][2]=L"09:29:31";
        if (change==4) fresh.candidates[3].front().sides="BC";
        if (change==5) fresh.candidates[1].front().source="preset";
        auto attempted=unbound;
        REQUIRE(!prepare_auctions(attempted,fresh,pinned,regular,error));
    }
    auto preset=pinned;
    REQUIRE(auto_exits::select_candidate(preset,1,"883"));
    auto fresh=pinned;
    auto attempted=unbound;
    REQUIRE(!prepare_auctions(attempted,fresh,preset,regular,error)); // BC is not BS.
    return true;
}

enum class Outcome { accepted,rejected,cutoff,lost };
using Reply=order_acceptance::Reply;
Reply envelope(const std::string& content) {
    return {200,true,"<Response><Success>true</Success><Content>"+content+"</Content><Errors></Errors></Response>"};
}

// Move only the synthetic clock, at the transport's first-byte guard. The
// outer session can still be open even when its particular leaf just closed.
bool simulate(const Path& dir,const auto_live::Plan& session,const std::string& suffix,
              const std::string& side,int deadline,const std::string& expected,Outcome outcome,
              const Plans* following=nullptr) {
    using namespace trading_ledger;
    auto now=deadline-1;
    const auto wire="Message=Imbalance,Symbol=TEST"+suffix+",Source="+(suffix==".NQ" ? "NASDAQ" : "NYSE")+
        ",MarketTime="+auto_live_window::format_time(now)+".000,Volume=50,Side="+side+
        ",AuctionPrice=50,ContinuousPrice=50";
    market::Row row;
    std::string error;
    REQUIRE(!auto_live::parse_wire(wire,row,error));
    const auto* leg=auto_live::plan_for(session,row);
    REQUIRE(leg && leg->entry_end()==deadline && leg->max_price_units==50*auto_live::kPriceScale);
    const auto expected_path="/ExecuteOrder?symbol="+row.symbol+"&limitprice=50.00000000&ordername="+
        order_acceptance::encode(expected)+"&shares=2";
    const auto eligible=[&](const auto_live::Arrival& a)->const char* {
        const auto* leaf=auto_live::plan_for(session,a.row);
        if (!leaf) return "wrong_market";
        SYSTEMTIME et{};
        et.wHour=static_cast<WORD>(now/3600);
        et.wMinute=static_cast<WORD>(now/60%60);
        et.wSecond=static_cast<WORD>(now%60);
        return auto_live::entry_timing(*leaf,et,0);
    };
    int connections=0,guards=0,sent=0,tracked=0,unexpected=0,reports=0;
    const std::string number="MOCK____00000001M17E4C0100000";
    const auto gateway=[&](const std::string& target,const std::function<bool()>& first_byte={}) -> Reply {
        if (target==auction_exit::query("GetOpenOrders","MOCK")) return envelope("<Orders/>");
        if (target==auction_exit::query("GetOpenPositions","MOCK"))
            return envelope(R"(<Trader id="MOCK"><Region id="1" name="NCSA"/></Trader>)");
        if (target==expected_path && first_byte) {
            ++guards;
            if (outcome==Outcome::cutoff) ++now;
            if (!first_byte()) return {0,false,{},true};
            ++sent;
            if (outcome==Outcome::lost) return {};
            return envelope("123");
        }
        if (target==trading_desk::order_number_path("123")) { ++reports; return envelope(number); }
        if (target==trading_desk::state_path(number)) {
            ++reports;
            return envelope(outcome==Outcome::rejected ?
                R"(<OrderState state="9" description="Rejected" fillCount="0" />)" :
                R"(<OrderState state="3" description="Accepted" fillCount="0" />)");
        }
        ++unexpected;
        return {};
    };
    const auto connect=[&](auto&& dispatch,std::string&,const std::string&) {
        ++connections;
        return dispatch(gateway,[]{return true;});
    };
    auto_live::Runner runner(session,"MOCK");
    runner.execution_clock=[&]{return now*1000;};
    runner.track_day=[&](const auto_live::Plan& leaf,const live_order::Ticket& t,const std::string& order,
                         const std::string& request,int state,const auction_exit::ExecutionTimes&) {
        ++tracked;
        if (leaf.entry_type!=session.entry_type || leaf.filter.market!=leg->filter.market ||
            t.order_name!=expected || t.side!=(side=="B" ? "buy" : "short") ||
            order!=number || request!="123" || state!=3) ++unexpected;
    };
    const auto path=dir/"fake_ledger.txt";
    REQUIRE(!std::filesystem::exists(path));
    {
        Ledger ledger;
        REQUIRE(ledger.open(path.wstring(),test_day,error)==OpenResult::ready);
        std::ostringstream log;
        auto_live::Arrivals quotes{{row.symbol,{row,GetTickCount64(),1}}};
        const auto run=[&] {
            return runner.process(quotes,ledger,test_day,connect,eligible,log,nullptr,0,0,[]{return true;});
        };
        auto& quote=quotes.at(row.symbol);
        quote.row.auction=51;
        REQUIRE(run() && !connections && ledger.snapshot().records.empty());
        quote.row.auction=50;
        ++quote.revision;
        const bool terminal=outcome==Outcome::accepted || outcome==Outcome::rejected;
        if (run()!=terminal) {
            std::cerr<<expected<<" / test outcome "<<static_cast<int>(outcome)<<": "<<log.str();
            return false;
        }
        now=deadline-1;
        ++quote.revision;
        REQUIRE(run()); // A newer quote, even back in-window, cannot retry a claim.
        REQUIRE(connections==1 && guards==1 && sent==(outcome==Outcome::cutoff ? 0 : 1));
        REQUIRE(!unexpected && reports==(terminal ? 2 : 0) && tracked==(outcome==Outcome::accepted ? 1 : 0));
        const auto snapshot=ledger.snapshot();
        const auto state=outcome==Outcome::accepted ? State::accepted : outcome==Outcome::rejected ? State::rejected :
                         outcome==Outcome::cutoff ? State::blocked : State::unknown;
        REQUIRE(snapshot.available && snapshot.records.size()==1 && snapshot.records.front().state==state);
        REQUIRE(snapshot.records.front().symbol==row.symbol);
        if (outcome==Outcome::lost) REQUIRE(snapshot.unresolved);
        if (following) {
            REQUIRE(outcome==Outcome::rejected && runner.capped());
            const auto remaining=runner.remaining_units();
            REQUIRE(remaining==400*auto_live::kPriceScale);
            for (size_t n=1;n<following->size();++n) {
                const auto& next=following->at(n);
                runner.start_session(next);
                REQUIRE(runner.capped()==next.opening);
                now=next.window.start_second;
                ++quote.revision;
                quote.tick=GetTickCount64();
                quote.row.side=next.filter.side;
                REQUIRE(run() && connections==1 && sent==1 && ledger.snapshot().records.size()==1);
                REQUIRE(runner.remaining_units()==remaining);
            }
        }
    }
    REQUIRE(std::filesystem::remove(path));
    return true;
}

// Production parsing and Runner with a temporary ledger. No API or real clock
// wait: inject a failing check at each point between reservation and first byte.
bool entry_guards(const Path& dir,const Path& path,const Scan& pinned) {
    using namespace trading_ledger;
    using namespace auto_live;
    Plans plans;
    REQUIRE(options(path,plans,"NASDAQ",L"close",{L"--entry-route",L"EDGA_ROUT"}));
    REQUIRE(!plans[0].budget_top);
    REQUIRE(!options(path,plans,"NASDAQ",L"close",{L"--entry-route",L"EDGA_ROUT",L"--budget-top",L"yes"}));
    REQUIRE(options(path,plans,"NASDAQ+AMEX",L"both",{L"--entry-route",split_route,L"--budget-top",L"on"}));
    for (const auto& session:plans) {
        REQUIRE(session.budget_top && session.venues.size()==2);
        for (const auto& leg:session.venues) REQUIRE(leg.budget_top);
    }
    REQUIRE(options(path,plans,"NASDAQ",L"close",{L"--entry-route",L"EDGA_ROUT",L"--budget-top",L"on",
        L"--fresh-top",L"on",L"--rerank",L"on"}));
    REQUIRE(verify_binding(plans,pinned,1));
    auto plan=plans.front();
    plan.max_dollars=50;
    plan.settings.shares=100;
    plan.settings.closing_cap=2;
    plan.settings.cushion_pct=plan.settings.cushion_abs=0;
    plan.filter.top_n=1;
    plan.filter.sort=market::Sort::size;
    plan.filter.descending=true;
    const auto funds=50*kPriceScale;
    REQUIRE(entry_ceiling(funds,100,{})==50000000 && entry_ceiling(funds,100,30000000)==30000000);
    REQUIRE(!entry_ceiling(funds,0,{}) && !entry_ceiling(0,100,{}));
    REQUIRE(entry_headroom(100,5000) && !entry_headroom(100,5001) && !entry_headroom(101,100));
    const auto now=GetTickCount64();
    market::Row first{"FIRST.NQ","B","Q",200,0.50,0.44,{}};
    first.market_time="15:54:50.178";
    auto high=first, second=first;
    high.symbol="HIGH.NQ"; high.size=300; high.auction=0.50000001;
    second.symbol="NEXT.NQ"; second.size=100; second.auction=0.25;
    REQUIRE(within_budget(first,plan,funds) && !within_budget(high,plan,funds));
    {
        auto fractional=plan;
        fractional.max_dollars.units=auto_live::parse_usd(L"50.25").value();
        fractional.fill_usd.units=auto_live::parse_usd(L".50").value();
        const auto balance=auto_live::Runner(fractional,"MOCK").remaining_units();
        auto exact=first;
        exact.auction=0.5025;
        REQUIRE(balance==5025000000LL && within_budget(exact,fractional,balance));
        REQUIRE(!within_budget(exact,fractional,balance-1));
        REQUIRE(!day_guard::reached(fractional,{49999999,1,1}) && day_guard::reached(fractional,{50000000,1,1}));
    }
    auto invalid=first; invalid.side="N";
    REQUIRE(budget_check(invalid,plan,funds)==Budget::invalid && budget_check(high,plan,funds)==Budget::over);
    REQUIRE(!within_budget(first,plan,funds-1) && within_budget(second,plan,funds-1));
    plan.settings.cushion_abs=0.001;
    REQUIRE(!within_budget(first,plan,funds));
    plan.settings.cushion_abs=0;
    plan.max_price_units=49999999;
    REQUIRE(!within_budget(first,plan,funds));
    plan.max_price_units.reset();
    FeedRows feed;
    REQUIRE(feed.ingest(first,now));
    const auto old=feed.revision();
    const auto sample=feed.current_quote(first.symbol);
    REQUIRE(sample && feed.ingest(high,now));
    REQUIRE(!feed.rank_issue(*sample,plan,old,0,1,funds));
    REQUIRE(feed.rank_issue(*sample,plan,old,0,1,funds-1));
    auto legacy=plan; legacy.budget_top=false;
    const auto* dropped=feed.rank_issue(*sample,legacy,old,0,1,funds);
    REQUIRE(dropped && std::string_view(dropped)=="rank_changed");
    feed.queue_clear=[] {return false;};
    const auto* busy=feed.rank_issue(*sample,plan,old,0,1,funds);
    REQUIRE(busy && std::string_view(busy)=="rank_busy");
    const auto file=dir/"entry_margin.txt";
    enum class Case { reserved, prior_to_send, first_byte, uncertain, identity, stopped, no_proof, capped };
    for (const auto* block:{"quote_stale","quote_replaced","rank_busy","rank_changed"})
    for (const auto mode:{Case::reserved,Case::prior_to_send,Case::first_byte,Case::uncertain,
                          Case::identity,Case::stopped,Case::no_proof,Case::capped}) {
        const bool recover=mode==Case::reserved || mode==Case::prior_to_send ||
                           mode==Case::first_byte || mode==Case::capped;
        std::string error;
        {
            Ledger ledger;
            REQUIRE(ledger.open(file.wstring(),test_day,error)==OpenResult::ready);
            auto active=plan;
            if (mode==Case::capped) active.settings.closing_cap=1;
            Runner runner(active,"MOCK");
            runner.minimum_tick=1;
            std::ostringstream out;
            Arrivals quotes{{first.symbol,{first,now,1}},{high.symbol,{high,now,2}}};
            int connects=0,checks=0,sends=0;
            bool at_guard=false;
            bool poll_due=false;
            const auto eligible=[&](const Arrival& a,bool preclaim=false)->const char* {
                if (a.row.symbol!=first.symbol) return nullptr;
                ++checks;
                if (preclaim && poll_due) return "fill_poll_due";
            if (mode==Case::reserved && checks==3) return block;
            if (mode==Case::prior_to_send && checks==4) return block;
                if (!at_guard) return nullptr;
            return mode==Case::stopped ? "stop_requested" : block;
            };
            const auto gw=[&](const std::string& target,const std::function<bool()>& guard={}) -> Reply {
                if (guard) {
                    if (mode==Case::no_proof) return {0,false,{},true};
                    at_guard=true;
                    const bool ok=guard();
                    at_guard=false;
                    if (!ok) return {0,false,{},mode!=Case::uncertain};
                    ++sends;
                    if (target.find("symbol=NEXT.NQ")==std::string::npos) return {};
                    return envelope("123");
                }
                if (target==trading_desk::order_number_path("123")) return envelope("MOCK____00000001M17E4C0100000");
                return envelope(R"(<OrderState state="9" description="Rejected" fillCount="0" />)");
            };
            const auto connect=[&](auto dispatch,std::string&,const std::string&) {
                ++connects;
                return dispatch(gw,[&]{return mode!=Case::identity;});
            };
            const auto run=[&](Runner& r){ return r.process(quotes,ledger,test_day,connect,eligible,out); };
            Runner old_runner(legacy,"MOCK");
            old_runner.minimum_tick=1;
            REQUIRE(run(old_runner) && !connects && old_runner.skips.budget==1);
            for (const auto age:{4959ULL,4976ULL}) {
                quotes.at(first.symbol).tick=GetTickCount64()-age;
                REQUIRE(run(runner) && !connects && ledger.snapshot().records.empty());
            }
            REQUIRE(runner.skips.expiring==2);
            quotes.at(first.symbol).tick=GetTickCount64();
            poll_due=true;
            REQUIRE(run(runner) && !connects && runner.next_expiry && ledger.snapshot().records.empty());
            poll_due=false;
            checks=0;
            REQUIRE(run(runner)==recover);
            REQUIRE(connects==1 && sends==0 && runner.skips.unsent==(recover?1ULL:0ULL));
            auto snap=ledger.snapshot();
            REQUIRE(snap.records.size()==1 && snap.records.front().state==
                (mode==Case::uncertain ? State::unknown : State::blocked));
            if (recover) {
                REQUIRE(runner.remaining_units()==funds && runner.next_expiry);
                REQUIRE(runner.skips.stale_unsent==(std::string_view(block)=="quote_stale"?1ULL:0ULL));
                REQUIRE(run(runner) && connects==1 && !sends);
                quotes.erase(first.symbol);
                quotes.emplace(second.symbol,Arrival{second,GetTickCount64(),3});
                REQUIRE(run(runner));
                if (mode==Case::capped) REQUIRE(!sends && runner.capped());
                else {
                    REQUIRE(sends==1 && connects==2 && runner.capped());
                    REQUIRE(runner.remaining_units()==25*kPriceScale);
                    REQUIRE(ledger.snapshot().records.size()==2);
                }
                Runner restart(active,"MOCK");
                restart.retain_claims(ledger.snapshot());
                quotes={{first.symbol,{first,GetTickCount64(),4}}};
                const auto before=connects;
                REQUIRE(run(restart) && connects==before);
            }
        }
        REQUIRE(std::filesystem::remove(file));
    }
    std::cout<<"R57 ENTRY GUARDS PASSED (four reasons, three guard points, restart, no resend)\n";
    return true;
}

bool split_windows(const Path& dir,const Path& path,const Scan& pinned) {
    preview_config::Config config;
    config.opening_cap=config.closing_cap=1;
    config.strategies.resize(4);
    for (size_t i=0;i<4;++i) {
        auto& preset=config.strategies[i];
        preset.filter.market="NASDAQ";
        preset.filter.side=i%2 ? "S" : "B";
        preset.shares="2";
    }
    std::string error;
    REQUIRE(preview_config::save(path.wstring(),config,error));
    std::atomic_bool stop{false};
    std::ostringstream out;
    auto_live_runtime::Interaction ui{stop,out,{},{}};
    ui.strategy_snapshot=preview_config::encode(config);
    ui.windows={{0,0,L"09:25-09:28","NASDAQ","EDGA_ROUT","DAY","MOO"},
                {1,1,L"09:28-09:30","NASDAQ","NSDQ_NSDQ","IOC","LOO"},
                {2,2,L"15:50-15:55","NASDAQ","ARCA_ARCX","DAY","MOC"},
                {3,3,L"15:55-16:00","NASDAQ","EDGA_ROUT","IOC","LOC"}};
    const auto rows=ui.windows;
    Words args{L"fixture",L"windows",L"--settings",path.wstring(),L"--max-notional",L"500",L"--max-price",L"50"};
    std::vector<wchar_t*> argv;
    for (auto& arg:args) argv.push_back(arg.data());
    Plans plans;
    const auto parse=[&] {
        unsigned short port=0;
        plans.clear();
        error.clear();
        return parse_run(static_cast<int>(argv.size()),argv.data(),ui,plans,port,error) && !port;
    };
    REQUIRE(parse() && plans.size()==4 && requested_markets_for_run(plans)=="NASDAQ");
    const auto choose=[&](WORD h,WORD m,WORD s=0) {
        return select_session(calendar_time(2026,12,17,h,m,s),plans,&pinned,error,&pinned);
    };
    REQUIRE(choose(9,25) && choose(9,25)->skipped==0);
    REQUIRE(choose(9,28) && choose(9,28)->skipped==1 && choose(9,28)->start==34080);
    REQUIRE(choose(9,30) && choose(9,30)->skipped==2 && choose(9,30)->start==57000);
    REQUIRE(choose(15,55) && choose(15,55)->skipped==3 && choose(15,55)->start==57300);
    REQUIRE(choose(16,0) && choose(16,0)->deferred && choose(16,0)->skipped==0);
    exit_setup::Selection mask{},mask2{};
    REQUIRE(requested_auctions(plans,mask,&mask2) && mask[0] && mask[2] && mask2[1] && mask2[3]);
    auto one=pinned,two=pinned;
    const auto same=auto_exits::SelectionCheck::current_process;
    REQUIRE(!prepare_auctions(plans,one,pinned,regular,error));
    REQUIRE(prepare_auctions(plans,one,pinned,regular,error,same,&pinned,&two));
    REQUIRE(verify_auction_scan(pinned,one,mask) && verify_auction_scan(pinned,two,mask2));
    Pairs entries;
    REQUIRE(collect_entries(plans,one,123,"MOCK",resolve_pair,entries,error) && entries.size()==4);
    const int ends[]={34075,34165,57295,57475};
    const char* ids[]={"open1","open2","close1","close2"};
    auto_live::FeedRows feed;
    REQUIRE(feed.ingest(market::Row{"FIRST.NQ","B","Q",200,0.50,0.44,{}},GetTickCount64()));
    for (size_t i=0;i<4;++i) {
        auto& leg=plans[i];
        const auto& pair=entries.at(entry_key(leg));
        leg.buy=pair.buy; leg.sell=pair.sell; leg.catalog_templates=true;
        REQUIRE(leg.window_id()==std::string_view(ids[i]) && leg.strategy_index==i+1);
        REQUIRE(leg.entry_type==rows[i].method && leg.entry_route==rows[i].route && leg.exit_kind==rows[i].exits);
        REQUIRE(leg.filter.side==config.strategies[i].filter.side && leg.entry_end()==ends[i]);
        REQUIRE(auto_live::valid_plan(leg,error) && feed.window_boundary(leg)==(i ? feed.revision() : 0));
        const auto& name=i%2 ? leg.sell : leg.buy;
        REQUIRE(simulate(dir,leg,".NQ",leg.filter.side,ends[i],name,Outcome::accepted));
        REQUIRE(simulate(dir,leg,".NQ",leg.filter.side,ends[i],name,Outcome::cutoff));
    }
    REQUIRE(simulate(dir,plans.front(),".NQ","B",ends[0],plans.front().buy,Outcome::rejected,&plans));
    // Same kind, same market, distinct classes. The late cover needs a saved short-only preset.
    ui.windows[2].exits="LOC";
    REQUIRE(parse());
    auto late=pinned;
    REQUIRE(auto_exits::select_candidate(late,3,"881"));
    one=pinned;
    REQUIRE(prepare_auctions(plans,one,pinned,regular,error,same,&late,&two));
    REQUIRE(!plans[2].exit.cover_only() && plans[3].exit.cover_class=="881" && plans[3].exit.exact_cover());
    ui.windows[3].preset=2;
    REQUIRE(parse() && !prepare_auctions(plans,one,pinned,regular,error,same,&late));
    ui.windows=rows; ui.windows[1].exits="MOO";
    REQUIRE(parse() && !choose(9,25));
    ui.windows=rows; ui.windows[3].exits="MOC";
    REQUIRE(parse() && !choose(9,25));
    ui.windows=rows; ui.windows[1].time=L"09:27:59-09:30";
    REQUIRE(!parse());
    ui.windows=rows; ui.windows[3].slot=2;
    REQUIRE(!parse());
    ui.windows=rows; ui.windows[1].preset=4;
    REQUIRE(!parse());
    ui.windows=rows; ui.windows[1].method="LOO";
    REQUIRE(!parse());
    ui.windows=rows; ui.windows[3].market="AMEX";
    REQUIRE(!parse());
    ui.windows={rows[1],rows[3]};
    ui.windows[0].exits.clear();
    config.strategies[1].filter.market=ui.windows[0].market="NYSE";
    config.strategies[1].shares="13";
    REQUIRE(preview_config::save(path.wstring(),config,error) && !parse());
    ui.strategy_snapshot=preview_config::encode(config);
    REQUIRE(parse() && plans.size()==2 && plans[0].settings.shares==13 && plans[1].settings.shares==2);
    REQUIRE(requested_markets_for_run(plans)=="NASDAQ+NYSE" && choose(15,55) && choose(15,55)->skipped==1);
    std::cout<<"FOUR WINDOW ENGINE TESTS PASSED\n";
    return true;
}

bool dispatch_cases(const Path& dir,const Path& path,const Scan& pinned) {
    Plans plans;
    std::string error;
    REQUIRE(options(path,plans,"NASDAQ+NYSE+AMEX",L"open",{L"--entry-route",
            L"NASDAQ:EDGA_ROUT,NYSE:NSDQ_NSDQ,AMEX:ARCA_ARCX"}));
    REQUIRE(verify_binding(plans,pinned,3));
    const auto opening=plans.at(0);
    REQUIRE(opening.entry_end()==34200 && opening.venues.size()==3);
    for (const auto result:{Outcome::accepted,Outcome::rejected,Outcome::lost,Outcome::cutoff}) {
        REQUIRE(simulate(dir,opening,".NQ","B",34200,"EDGA Buy ROUT Limit DAY",result));
        REQUIRE(simulate(dir,opening,".NY","S",34200,"NSDQ Sell->Short NSDQ Limit DAY",result));
        REQUIRE(simulate(dir,opening,".AM","B",34200,"ARCA Buy ARCX Limit DAY",result));
    }
    REQUIRE(options(path,plans,"NASDAQ",L"close",{L"--entry-route",L"EDGA_ROUT"}));
    REQUIRE(verify_binding(plans,pinned,1));
    for (const auto* kind:{"MOO","LOO","MOC","LOC"}) {
        auto bad=plans;
        auto& p=bad[0];
        p.entry_type=kind;
        p.buy="NSDQ Buy NSDQ "+p.entry_type+" Regular DAY";
        p.sell="NSDQ Sell->Short NSDQ "+p.entry_type+" Regular DAY";
        exit_setup::Selection mask{};
        Pairs ignored;
        REQUIRE(!requested_auctions(bad,mask) && !auto_live::valid_plan(p,error));
        REQUIRE(!collect_entries(bad,pinned,123,"MOCK",resolve_pair,ignored,error));
        for (const auto* side:{"B","S"}) {
            market::Row row;
            row.symbol="TEST.NQ"; row.side=side; row.mmid="Q"; row.auction=1; row.size=10;
            live_order::Ticket ticket;
            long long units=0;
            REQUIRE(!auto_live::make_entry_ticket(row,p,"MOCK",ticket,units));
            p.entry_type="DAY"; // A valid method must not hide a forged template either.
            REQUIRE(!auto_live::make_entry_ticket(row,p,"MOCK",ticket,units));
            p.entry_type=kind;
        }
    }
    Scan half;
    REQUIRE(catalog(half,early));
    REQUIRE(options(path,plans,"NASDAQ",L"close",{L"--entry-route",L"EDGA_ROUT",L"--close-exit",L"LOC"}));
    plans[0].window={12*3600+40*60,early};
    REQUIRE(verify_binding(plans,half,1,early));
    REQUIRE(simulate(dir,plans[0],".NQ","S",46675,"EDGA Sell->Short ROUT Limit DAY",Outcome::cutoff));

    REQUIRE(options(path,plans,"NASDAQ+AMEX",L"both",{L"--open-entry",L"DAY",L"--close-entry",L"IOC",
        L"--entry-route",split_route,L"--close-exit",L"NASDAQ:MOC+LOC"}));
    REQUIRE(verify_binding(plans,pinned,4));
    REQUIRE(simulate(dir,plans[0],".NQ","B",34200,"EDGA Buy ROUT Limit DAY",Outcome::accepted));
    REQUIRE(simulate(dir,plans[1],".NQ","S",57475,"EDGA Sell->Short ROUT Limit IOC",Outcome::cutoff));
    REQUIRE(simulate(dir,plans[1],".AM","B",57600,"ARCA Buy ARCX Limit IOC",Outcome::rejected));
    REQUIRE(options(path,plans,"NASDAQ",L"both",{L"--open-entry",L"DAY",L"--close-entry",L"DAY",
            L"--entry-route",L"EDGA_ROUT",L"--open-exit",L"MOO+LOO"}));
    REQUIRE(verify_binding(plans,pinned,1));
    REQUIRE(simulate(dir,plans[0],".NQ","B",34165,"EDGA Buy ROUT Limit DAY",Outcome::accepted));
    REQUIRE(simulate(dir,plans[1],".NQ","S",57600,"EDGA Sell->Short ROUT Limit DAY",Outcome::accepted));
    return true;
}
} // namespace

int main() {
    const auto dir=std::filesystem::temp_directory_path()/
        ("next_entry_methods_"+std::to_string(GetCurrentProcessId())+"_"+std::to_string(GetTickCount64()));
    if (!std::filesystem::create_directory(dir)) return 1;
    const auto path=dir/"fixture.ini";
    Scan pinned;
    if (!catalog(pinned) || !schedule_tests(path,pinned) || !scheduled_rebind(path,pinned) ||
        !parsing(path) || !short_covers(path) || !rechecks(path,pinned) ||
        !entry_guards(dir,path,pinned) || !split_windows(dir,path,pinned) || !dispatch_cases(dir,path,pinned)) return 1;
    if (!std::filesystem::remove(path) || !std::filesystem::remove(dir)) return 1;
    std::cout<<"ENTRY METHOD TESTS PASSED (synthetic only; DAY, IOC, auction exits only, first byte, no retry)\n";
}
