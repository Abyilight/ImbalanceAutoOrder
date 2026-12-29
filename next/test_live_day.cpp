// Compile with the live GUI flags. No broker, profile, socket, or historical fixture override.
#if !defined(IMBALANCE_LIVE_ENTRY) || !defined(IMBALANCE_AUTO_GUI) || defined(IMBALANCE_HISTORICAL_FIXTURES)
#error Use the production GUI build flags
#endif
#include "auto_live.cpp"

namespace {
bool dual_feed_setup() {
    const std::vector<std::string> expected{
        "/Register?symbol=*.NQ&feedtype=IMBALANCE",
        "/SetOutput?symbol=*.NQ&feedtype=IMBALANCE&output=56123&status=on",
        "/Register?symbol=*.NY&feedtype=IMBALANCE",
        "/SetOutput?symbol=*.NY&feedtype=IMBALANCE&output=56123&status=on",
        "/Register?symbol=*.AM&feedtype=IMBALANCE",
        "/SetOutput?symbol=*.AM&feedtype=IMBALANCE&output=56123&status=on"};
    for (size_t fail = 0; fail <= expected.size(); ++fail) {
        std::vector<std::string> calls;
        const auto request = [&](const std::string& target) -> order_acceptance::Reply {
            calls.push_back(target);
            return {calls.size() == fail ? 500u : 200u,true,""};
        };
        std::string error;
        if (configure_feed("NASDAQ+UNKNOWN",56123,request,error) ||
            configure_feed("AMEX+UNKNOWN",56123,request,error) ||
            configure_feed("",56123,request,error) || !calls.empty()) return false;
        if (configure_feed("NASDAQ+NYSE+AMEX",56123,request,error) != (fail == 0) ||
            calls.size() != (fail ? fail : expected.size()) ||
            !std::equal(calls.begin(),calls.end(),expected.begin())) return false;
    }
    return true;
}

bool source_quarantine() {
    const std::string line = "Message=Imbalance,Symbol=T.NY,Source=NYSE,Side=B,Volume=7,MarketTime=09:25:01.000";
    const std::string update = "Symbol=T.NY,Source=NYSE,Side=S,Volume=7,MarketTime=09:25:01.000";
    for (const auto& bad : {line+",AuctionPrice=BAD", line+",Mmid=Q", line+",Source=NASDAQ",
                            "Message=Imbalance,"+update+",Message=STATUS",
                            "Message=STATUS,"+update+",Message=IMBALANCE"}) {
        auto_live::FeedRows feed;
        feed.catalog_only = true;
        auto_live::Arrivals view;
        size_t rev = 0;
        market::Row quote, id;
        std::string error;
        const auto ms = auto_live::market_ms("09:25:01.000");
        if (auto_live::parse_wire(line,quote,error) || !feed.ingest(quote,10000,nullptr,ms) ||
            !feed.copy_changed(rev,view)) return false;
        const auto original = view.at(quote.symbol);
        for (const auto& other : {"Message=STATUS,"+update, "Message=STATUS,"+update+",Message=TRADE"}) {
            const auto* why = auto_live::parse_wire(other,id,error);
            if (!why || !feed.reject_wire(other,why,10000,ms,id) || !feed.still_current(original)) return false;
        }
        const auto* reason = auto_live::parse_wire(bad,id,error);
        if (!reason || !feed.still_current(original) || !feed.reject_wire(bad,reason,10000,ms,id) ||
            feed.still_current(original)) return false;
        ULONGLONG usable = 0;
        if (!feed.ingest(quote,10001,nullptr,ms+1,&usable) || usable) return false;
        quote.market_time = "09:25:01.002";
        if (!feed.ingest(quote,10002,nullptr,ms+2,&usable) || usable!=10002) return false;
    }
    return true;
}

// No ledger file or gateway. Count whether the candidate even reaches the
// injected connection boundary, before reservation or any broker call.
bool ioc_price_gate(auto_live::Plan plan,market::Row row) {
    plan.settings.cushion_abs=1;
    plan.settings.shares=2;
    const auto reaches=[&](long long price_cap,long long gross_cap,bool expected) {
        plan.max_price_units=price_cap;
        plan.max_dollars=gross_cap;
        auto_live::Runner runner(plan,"FIXTURE");
        auto_live::Arrivals rows{{row.symbol,{row,GetTickCount64(),1}}};
        trading_ledger::Ledger unopened;
        std::ostringstream log;
        int calls=0;
        const auto connect=[&](auto&&,std::string&,const std::string&) {
            ++calls;
            return trading_desk::Result::rejected;
        };
        const auto eligible=[](const auto&) -> const char* {return nullptr;};
        return runner.process(rows,unopened,"2026-12-17",connect,eligible,log) && calls==(expected ? 1 : 0);
    };
    // Reference USD 50. A buy uses 51 after cushioning, a short uses 49.
    for (const bool buy : {true,false}) {
        row.side=buy ? "B" : "S";
        const long long price=buy ? 51 : 49;
        const auto units=price*auto_live::kPriceScale;
        if (!reaches(units-1,price*2,false) || !reaches(units,price*2-1,false) ||
            !reaches(units,price*2,true)) return false;
    }
    return true;
}

bool check_ioc(auto_live::Plan plan,const market::Row& quote,const std::string& day_json,
               const ppro_template_provider::Pair& day_pair) {
    if (plan.entry_type!="IOC") return false;
    const std::map<std::string,std::string> ids{
        {"ARCA_ARCX","790"},{"EDGA_ROUT","967"},{"EDGX_ROUT","1170"},{"NSDQ_NSDQ","892"}};
    const auto& id=ids.at(plan.entry_route);
    const auto generation="2026-12-17_01-02-03/"+std::string(64,'B')+"/"+id+"/"+id;
    const auto replace=[](std::string s,const std::string& from,const std::string& to) {
        return s.replace(s.find(from),from.size(),to);
    };
    const auto buy=replace(day_pair.buy,"Limit DAY","Limit IOC");
    const auto sell=replace(day_pair.sell,"Limit DAY","Limit IOC");
    const auto& venue=plan.filter.market;
    const auto response=std::string("{\"schema\":\"next-ppro-entry-ioc-v1\",\"kind\":\"Limit IOC\",\"market\":\"")+
        venue+"\",\"side\":\"short\",\"user\":\"FIXTURE\",\"pid\":123,\"buy\":\""+buy+
        "\",\"sell\":\""+sell+"\",\"generation\":\""+generation+"\",\"route\":\""+plan.entry_route+
        "\",\"source\":\"configured_ioc\"}";
    ppro_template_provider::Pair pair;
    std::string error;
    const auto accept=[&](const std::string& json) {
        return ppro_template_provider::accept(json,0,plan,123,"FIXTURE",pair,error);
    };
    if (!accept(response) || pair.source!="configured_ioc" || pair.generation!=generation ||
        pair.buy!=buy || pair.sell!=sell || pair==day_pair) return false;
    const auto configured=pair;
    const auto preset_json=replace(response,"configured_ioc","preset_ioc");
    if (!accept(preset_json) || pair.source!="preset_ioc" || pair==configured) return false;
    const auto preset=pair;
    if (!accept(preset_json) || !(pair==preset) ||
        !accept(replace(preset_json,"BBB","BBA")) || pair==preset) return false;
    const std::string other=plan.entry_route=="ARCA_ARCX" ? "EDGA_ROUT" : "ARCA_ARCX";
    for (const auto& json : {response,preset_json}) {
        for (const auto& bad : {day_json,replace(json,"entry-ioc-v1","entry-day-v1"),
                replace(json,"Limit IOC","Limit DAY"),replace(json,"_ioc","_day"),
                replace(json,plan.entry_route,other),replace(json,venue,venue=="NASDAQ" ? "AMEX" : "NASDAQ"),
                replace(json,generation,day_pair.generation),replace(json,generation,generation+"/1"),
                replace(json,"/"+id+"/"+id,"/"+id+"/"+ids.at(other)),
                replace(json,"/"+id+"/"+id,"/"+ids.at(other)+"/"+ids.at(other)),
                replace(json,"BBB","BBG"),replace(json,"FIXTURE","OTHER"),replace(json,":123",":124"),
                replace(json,buy,day_pair.buy),replace(json,sell,day_pair.sell),
                replace(json,sell,""),replace(json,"Sell->Short","Sell")}) {
            if (accept(bad) || !(pair==ppro_template_provider::Pair{})) return false;
        }
    }
    plan.entry_type="DAY";
    if (accept(response) || accept(preset_json)) return false;
    plan.entry_type="IOC";
    plan.catalog_templates=true;
    plan.buy=buy;
    plan.sell=sell;
    if (!auto_live::valid_plan(plan,error)) return false;
    auto row=quote;
    live_order::Ticket ticket;
    long long units=0;
    const auto make=[&]() {return auto_live::make_entry_ticket(row,plan,"FIXTURE",ticket,units);};
    for (const bool buying : {true,false}) {
        row.side=buying ? "B" : "S";
        if (!make() || ticket.side!=(buying ? "buy" : "short") || ticket.order_name!=(buying ? buy : sell) ||
            ticket.price!="50.00000000" || units!=50*auto_live::kPriceScale || ticket.shares!="1") return false;
        const auto expected="/ExecuteOrder?symbol="+row.symbol+"&limitprice=50.00000000&ordername="+
            order_acceptance::encode(buying ? buy : sell)+"&shares=1";
        if (live_order::execute_path(ticket)!=expected) return false;
    }
    row.side="B";
    plan.sell=day_pair.sell;
    if (make() || auto_live::valid_plan(plan,error)) return false;
    plan.sell=sell;
    plan.entry_type="DAY";
    if (make()) return false;
    plan.entry_type="IOC";
    const auto selected=plan.entry_route;
    plan.entry_route=other;
    if (make()) return false;
    plan.entry_route=selected;
    for (const auto* ending : {"","FOK","IOCPlus","SIOC","ioc","IOC Reserve","IOC DAY"}) {
        plan.buy=replace(buy,"IOC",ending);
        if (make() || auto_live::valid_plan(plan,error) || accept(replace(response,buy,plan.buy))) return false;
    }
    plan.buy=buy;
    row.auction.reset();
    if (make()) return false;
    return ioc_price_gate(plan,quote);
}

bool check_route(const std::wstring& path, const std::string& venue, const std::string& route) {
    const bool arca = route == "ARCA_ARCX";
    const bool nq = venue == "NASDAQ";
    const bool nsdq=route=="NSDQ_NSDQ", edgx=route=="EDGX_ROUT";
    const std::string gateway=arca?"ARCA":nsdq?"NSDQ":edgx?"EDGX":"EDGA";
    const std::string ending=arca?" ARCX Limit DAY":nsdq?" NSDQ Limit DAY":" ROUT Limit DAY";
    const std::string buy = gateway+" Buy"+ending;
    const std::string sell = gateway+" Sell->Short"+ending;
    const std::string class_key=arca?"789":nsdq?"891":edgx?"1169":"966";
    const std::string generation="2026-12-17_01-02-03/"+std::string(64,'B')+"/"+class_key+"/"+class_key;
    preview_config::Config config;
    config.strategies.front().filter.market = venue;
    config.strategies.front().shares = "1";
    std::string error;
    if (!preview_config::save(path, config, error)) return false;
    std::vector<auto_live::Plan> plans;
    const auto parse = [&](std::vector<std::wstring> tokens) {
        std::vector<wchar_t*> args;
        for (auto& t : tokens) args.push_back(t.data());
        unsigned short port = 0;
        plans.clear();
        return parse_options(static_cast<int>(args.size()), args.data(), plans, port, error,
                             preview_config::encode(config));
    };
    std::vector<std::wstring> tokens{L"fixture", L"open", L"--settings", path, L"--window-et",
                                     L"09:25-09:30", L"--max-notional", L"1000"};
    if (parse(tokens)) return false;
    tokens.insert(tokens.end(), {L"--entry-route", std::wstring(route.begin(), route.end())});
    if (venue.empty() || venue.find("UNKNOWN") != std::string::npos ||
        venue.find('+') != std::string::npos)
        return !parse(tokens) && plans.empty();
    auto exit = tokens;
    exit.insert(exit.end(), {L"--auction-exit", L"strategy"});
    auto protected_run=tokens;
    protected_run.insert(protected_run.end(),{L"--fill-usd",L"80",L"--fill-shares",L"5",L"--fill-symbols",L"2"});
    if (!parse(protected_run) || plans.front().fill_usd.units!=80*auto_live::kPriceScale || plans.front().fill_shares!=5 ||
        plans.front().fill_symbols!=2 || plans.front().exit.requested) return false;
    for (const auto* bad : {L"",L"0",L"100001",L"-2",L"1.5"}) {
        auto invalid=protected_run;
        invalid.back()=bad;
        if (parse(invalid)) return false;
    }
    protected_run[1]=L"both";
    protected_run.insert(protected_run.end(),{L"--close-window-et",L"15:40-15:49",
                         L"--open-exit",L"MOO",L"--close-exit",L"LOC"});
    if (!parse(protected_run) || plans.size()!=2 || plans[0].exit_kind!="MOO" || plans[1].exit_kind!="LOC" ||
        !plans[0].exit.requested || !plans[1].exit.requested || plans[1].fill_symbols!=2) return false;
    protected_run.back()=L"LOO";
    if (parse(protected_run)) return false;
    if (parse(exit) || !parse(tokens) || plans.size() != 1 || plans.front().entry_type!="DAY") return false;
    auto& plan = plans.front();
    const std::string response = "{\"schema\":\"next-ppro-entry-day-v1\",\"kind\":\"Limit DAY\",\"market\":\"" +
        venue + "\",\"side\":\"short\",\"user\":\"FIXTURE\",\"pid\":123,\"buy\":\"" + buy +
        "\",\"sell\":\"" + sell + "\",\"generation\":\"" + generation + "\",\"route\":\"" + route +
        "\",\"source\":\"configured_day\"}";
    ppro_template_provider::Pair pair;
    const auto accept=[&](const std::string& data) {
        return ppro_template_provider::accept(data,0,plan,123,"FIXTURE",pair,error);
    };
    if (!accept(response)) return false;
    const auto saved=pair;
    auto preset=response;
    preset.replace(preset.find("configured_day"),14,"preset_day");
    if (!accept(preset) || pair.source!="preset_day" || pair==saved) return false;
    auto wrong=preset;
    wrong.replace(wrong.find(generation),generation.size(),generation.substr(0,84)+"/12/12");
    if (accept(wrong)) return false;
    wrong=preset;
    wrong.replace(wrong.find("Sell->Short"),11,"Sell");
    if (accept(wrong)) return false;
    if (!accept(preset) || pair.buy!=buy || pair.sell!=sell) return false;
    plan.buy = pair.buy;
    plan.sell = pair.sell;
    plan.catalog_templates = true;
    if (!auto_live::valid_plan(plan, error)) return false;
    market::Row row;
    if (auto_live::parse_wire(std::string("Message=Imbalance,Symbol=") +
            (nq ? "TEST.NQ,Source=NASDAQ" : venue=="NYSE" ? "TEST.NY,Source=NYSE" : "TEST.AM,Source=NYSE") +
            ",Volume=100,Side=B,AuctionPrice=50,ContinuousPrice=50,MarketTime=09:25:01.000",row,error) ||
        auto_live::catalog_venue(row)!=venue) return false;
    live_order::Ticket ticket;
    long long units = 0;
    const auto make = [&] { return auto_live::make_entry_ticket(row, plan, "FIXTURE", ticket, units); };
    const auto original = row;
    row.symbol = nq ? "OTHER.NY" : "OTHER.NQ";
    if (make() || auto_live::rank_values(row,plan)) return false;
    row.mmid = nq ? "N" : "Q";
    if (auto_live::rank_values(row,plan) || make()) return false;
    row.mmid.clear();
    if (make() || auto_live::rank_values(row,plan)) return false;
    row.symbol = "TEST.AM";
    for (const auto* mmid : {"A","N","Q"}) {
        row.mmid = mmid;
        const bool primary = row.mmid=="A";
        if (make() != (primary && venue=="AMEX") ||
            auto_live::rank_values(row,plan) != (primary && venue=="AMEX") ||
            auto_live::catalog_venue(row).empty()==primary) return false;
    }
    row = original;
    if (!make() || ticket.side != "buy" || ticket.order_name != buy) return false;
    row.side = "S";
    if (!make() || ticket.side != "short" || ticket.order_name != sell) return false;
    row.side = "N";
    if (make()) return false;
    row.side = "B";
    plan.catalog_templates = false;
    if (make()) return false;
    plan.catalog_templates = true;
    plan.exit.requested = true;
    if (make()) return false;
    plan.exit.requested = false;
    plan.entry_route.clear();
    if (make()) return false;
    plan.entry_route = route;
    plan.sell = arca ? "EDGA Sell->Short ROUT Limit DAY" : "ARCA Sell->Short ARCX Limit DAY";
    if (make()) return false;
    plan.sell = sell;
    for (const char* tif : {"IOC", "SIOC"}) {
        plan.buy = buy.substr(0, buy.size() - 3) + tif;
        if (auto_live::valid_plan(plan, error) || make()) return false;
    }
    // Parsing replaces the plan vector; use only the copied DAY evidence below.
    for (const bool opening : {true,false}) {
        auto options=tokens;
        options[1]=opening ? L"open" : L"close";
        options[5]=opening ? L"09:25-09:30" : L"15:40-15:49";
        options.insert(options.end(),{opening ? L"--open-entry" : L"--close-entry",L"IOC"});
        if (!parse(options) || plans.size()!=1 || plans[0].opening!=opening ||
            !check_ioc(plans[0],original,response,saved)) return false;
        options.back()=L"DAY";
        if (!parse(options) || plans[0].entry_type!="DAY") return false;
        for (const auto* bad : {L"",L"ioc",L"IOC ",L"SIOC",L"IOCPlus",L"DAY+IOC",L"IOC,DAY",L"FOK"}) {
            options.back()=bad;
            if (parse(options)) return false;
        }
        options.back()=L"IOC";
        options[options.size()-2]=opening ? L"--close-entry" : L"--open-entry";
        if (parse(options)) return false;
    }
    return true;
}

bool mixed(const std::filesystem::path& dir, const std::wstring& path) {
    preview_config::Config config;
    config.strategies.front().filter.market="NASDAQ+NYSE+AMEX";
    config.strategies.front().shares="10";
    std::string issue;
    if (!preview_config::save(path,config,issue)) return false;
    const auto run=[&](const std::wstring& routes, const std::wstring& open, const std::wstring& close,
                       std::vector<auto_live::Plan>& plans,std::initializer_list<std::wstring> entries={}) {
        std::vector<std::wstring> options{L"fixture",L"both",L"--settings",path,L"--window-et",L"09:25-09:30",
            L"--close-window-et",L"15:50-16:00",L"--max-notional",L"500",L"--entry-route",routes,
            L"--fill-shares",L"20"};
        if (!open.empty()) options.insert(options.end(),{L"--open-exit",open});
        if (!close.empty()) options.insert(options.end(),{L"--close-exit",close});
        options.insert(options.end(),entries);
        std::vector<wchar_t*> args;
        for (auto& opt : options) args.push_back(opt.data());
        unsigned short port=0;
        plans.clear();
        return parse_options(static_cast<int>(args.size()),args.data(),plans,port,issue);
    };
    const auto routes=L"NASDAQ:ARCA_ARCX,NYSE:EDGA_ROUT,AMEX:EDGA_ROUT";
    const auto open=L"NASDAQ:MOO+LOO";
    const auto close=L"NASDAQ:MOC+LOC,AMEX:MOC";
    std::vector<auto_live::Plan> plans;
    const auto split=L"NASDAQ:ARCA_ARCX,NYSE:EDGA_ROUT,AMEX:EDGX_ROUT";
    const auto verify_pair=[&](const std::string& first,const std::string& last) {
        if (plans.size()!=2 || !plans[0].opening || plans[1].opening) return false;
        for (auto& session : plans) {
            const auto& tif=session.opening ? first : last;
            if (session.entry_type!=tif || session.venues.size()!=3) return false;
            session.catalog_templates=true;
            for (auto& leg : session.venues) {
                const bool nq=leg.filter.market=="NASDAQ";
                const bool ny=leg.filter.market=="NYSE";
                const std::string gateway=nq ? "ARCA" : ny ? "EDGA" : "EDGX";
                const std::string destination=nq ? "ARCX" : "ROUT";
                if (leg.entry_type!=tif || leg.entry_route!=gateway+"_"+destination ||
                    leg.opening!=session.opening || leg.fill_shares!=20) return false;
                leg.catalog_templates=true;
                leg.buy=gateway+" Buy "+destination+" Limit "+tif;
                leg.sell=gateway+" Sell->Short "+destination+" Limit "+tif;
                market::Row quote;
                const auto wire=std::string("Message=Imbalance,Symbol=TEST")+
                    (nq ? ".NQ,Source=NASDAQ" : ny ? ".NY,Source=NYSE" : ".AM,Source=NYSE")+
                    ",Volume=100,Side=B,AuctionPrice=12,ContinuousPrice=12,MarketTime="+
                    (session.opening ? "09:25:01.000" : "15:50:01.000");
                if (auto_live::parse_wire(wire,quote,issue)) return false;
                live_order::Ticket ticket;
                long long units=0;
                if (!auto_live::make_entry_ticket(quote,session,"FIXTURE",ticket,units) ||
                    ticket.order_name!=leg.buy || ticket.shares!="10") return false;
                quote.side="S";
                if (!auto_live::make_entry_ticket(quote,session,"FIXTURE",ticket,units) ||
                    ticket.order_name!=leg.sell) return false;
            }
        }
        return true;
    };
    if (!run(split,L"",L"",plans) || !verify_pair("DAY","DAY") ||
        !run(split,L"",L"",plans,{L"--open-entry",L"IOC"}) || !verify_pair("IOC","DAY") ||
        !run(split,L"",L"",plans,{L"--close-entry",L"IOC"}) || !verify_pair("DAY","IOC") ||
        !run(split,L"",L"",plans,{L"--open-entry",L"IOC",L"--close-entry",L"DAY"}) || !verify_pair("IOC","DAY") ||
        !run(split,L"",L"",plans,{L"--open-entry",L"DAY",L"--close-entry",L"IOC"}) || !verify_pair("DAY","IOC") ||
        !run(split,L"",L"",plans,{L"--open-entry",L"IOC",L"--close-entry",L"IOC"}) || !verify_pair("IOC","IOC") ||
        run(split,L"",L"",plans,{L"--open-entry",L"IOC",L"--open-entry",L"DAY"}) ||
        run(split,L"",L"",plans,{L"--open-entry",L"IOC",L"--close-entry",L"SIOC"})) return false;
    for (const auto* value : {L"NASDAQ:ARCA_ARCX,NYSE:EDGA_ROUT",L"EDGA_ROUT",
            L"NASDAQ:ARCA_ARCX,NYSE:OTHER,AMEX:EDGA_ROUT",
            L"NASDAQ:ARCA_ARCX,NASDAQ:EDGA_ROUT,NYSE:EDGA_ROUT,AMEX:EDGA_ROUT"})
        if (run(value,open,close,plans)) return false;
    for (const auto* value : {L"MOO",L"NASDAQ:LOO+MOO",L"NASDAQ:MOO,NASDAQ:LOO",L"NASDAQ:MOO+MOO",
            L"NASDAQ:MOC",L"UNKNOWN:LOO",L"NASDAQ:MOO,",L"NYSE:",L"AMEX:LOC"})
        if (run(routes,value,close,plans)) return false;
    if (!run(routes,open,close,plans) || plans.size()!=2 || plans[0].venues.size()!=3 ||
        plans[1].venues.size()!=3) return false;
    const auto ini=dir/"auction_exit.ini";
    const auto save=[&](const std::string& loc_time) {
        std::ofstream file(ini);
        for (const auto* name : {"NASDAQ","AMEX"}) for (const std::string kind : {"MOO","LOO","MOC","LOC"}) {
            const bool opening = kind.back()=='O';
            const auto prefix = opening ? "open_" : "close_";
            file << "[" << name << "." << kind << "]\n" << prefix << "sell=MOCK Sell X " << kind << "\n"
                 << prefix << "buy=MOCK Buy X " << kind << "\n" << prefix << "cutoff_et="
                 << (opening ? "09:29:30" : kind=="LOC" ? loc_time : "15:59:30") << "\n";
        }
    };
    save("15:54:59");
    if (day_guard::load_exit(dir,plans[1].venues[0],issue)) return false;
    save("15:58:00");
    for (auto& session : plans) {
        session.catalog_templates=true;
        for (auto& leg : auto_live::by_market(session)) {
            if (leg.exit.requested) {
                if (!day_guard::load_exit(dir,leg,issue)) return false;
                leg.window.end_second=leg.cutoff(leg.later.enabled()?leg.later:leg.exit);
            }
            leg.catalog_templates=true;
            const bool arca=leg.filter.market=="NASDAQ";
            leg.buy=arca ? "ARCA Buy ARCX Limit DAY" : "EDGA Buy ROUT Limit DAY";
            leg.sell=arca ? "ARCA Sell->Short ARCX Limit DAY" : "EDGA Sell->Short ROUT Limit DAY";
        }
    }
    if (!day_guard::unchanged(dir,plans,issue)) return false;
    save("15:57:59");
    if (day_guard::unchanged(dir,plans,issue)) return false;
    const auto& oq=plans[0].venues[0];
    const auto& cq=plans[1].venues[0];
    const auto& am=plans[1].venues[2];
    if (!oq.opening || !oq.later.enabled() || !cq.later.enabled() ||
        oq.exit_at(34079)!=&oq.exit || oq.exit_at(34080)!=&oq.later || oq.exit_at(34170) ||
        cq.exit_at(57299)!=&cq.exit || cq.exit_at(57300)!=&cq.later || cq.exit_at(57480) ||
        am.exit_at(57480)!=&am.exit || am.exit.kind!="MOC" || am.exit_at(57570) ||
        plans[1].venues[1].exit.enabled() || cq.entry_end()!=57475 || am.entry_end()!=57565 ||
        plans[1].entry_end()!=57600 || !plans[1].any_exits()) return false;
    SYSTEMTIME et{2026,12,3,16,15,55,0,0};
    if (!auto_live::entry_timing(cq,et,2001) || auto_live::entry_timing(cq,et,2000) ||
        auto_live::entry_timing(am,et,4500)) return false;
    auto early=cq;
    early.auction_second=13*3600;
    early.window={12*3600+50*60,13*3600};
    if (early.exit_at(46499)!=&early.exit || early.exit_at(46500)!=&early.later) return false;
    for (const std::string suffix : {".NQ",".NY",".AM"}) {
        market::Row row;
        const auto line="Message=Imbalance,Symbol=AAA"+suffix+",Source="+(suffix==".NQ"?"NSDQ":"NYSE")+
            ",MarketTime=15:55:00.000,Volume=100,Side=B,AuctionPrice=12,ContinuousPrice=12";
        if (auto_live::parse_wire(line,row,issue)) return false;
        const auto* leaf=auto_live::plan_for(plans[1],row);
        if (!leaf || leaf->fill_shares!=20 || leaf->filter.market !=
            (suffix==".NQ" ? "NASDAQ" : suffix==".NY" ? "NYSE" : "AMEX")) return false;
        live_order::Ticket ticket;
        long long units=0;
        if (!auto_live::make_entry_ticket(row,plans[1],"FIXTURE",ticket,units) || ticket.order_name!=leaf->buy) return false;
        row.side="S";
        if (!auto_live::make_entry_ticket(row,plans[1],"FIXTURE",ticket,units) || ticket.order_name!=leaf->sell) return false;
        if (suffix==".AM") {
            auto_live::FeedRows feed;
            feed.catalog_only=true;
            auto_live::Arrivals seen;
            size_t rev=0;
            if (!feed.ingest(row,1000,nullptr,57300000) || !feed.copy_changed(rev,seen)) return false;
            const auto bad=line+",Volume=bad";
            market::Row id;
            const auto* why=auto_live::parse_wire(bad,id,issue);
            if (!why || !feed.reject_wire(bad,why,1001,57300001,id) || feed.still_current(seen.at(row.symbol))) return false;
        }
    }
    return std::filesystem::remove(ini);
}

bool setup_test(const std::filesystem::path& dir) {
    const auto ini=dir/"auction_exit.ini";
    auto_live::Plan p;
    p.exit.requested=true;
    p.exit_kind="MOC";
    p.filter.market="NYSE";
    p.window={15*3600,16*3600};
    std::string issue;
    const auto save=[&](const std::string& buy,const std::string& cutoff) {
        std::ofstream file(ini);
        file << "[NYSE.MOC]\nclose_sell=TEST Sell TEST MOC OnClose\nclose_buy=" << buy
             << "\nclose_cutoff_et=" << cutoff << "\n";
    };
    if (day_guard::load_exit(dir,p,issue)) return false;
    save("TEST Buy TEST LOC OnClose","15:47:00");
    if (day_guard::load_exit(dir,p,issue)) return false;
    save("TEST Buy OTHER MOC OnClose","15:47:00");
    if (day_guard::load_exit(dir,p,issue)) return false;
    save("TEST Buy TEST MOC OnClose","15:47:00");
    { std::ofstream extra(ini,std::ios::app); extra << "[NYSE.MOC]\n"; }
    if (day_guard::load_exit(dir,p,issue)) return false;
    save("TEST Buy TEST MOC OnClose","15:47:00");
    if (!day_guard::load_exit(dir,p,issue) || !day_guard::unchanged(dir,{p},issue)) return false;
    save("TEST Buy TEST MOC OnClose","15:48:00");
    return !day_guard::unchanged(dir,{p},issue) && std::filesystem::remove(ini);
}
}

int main() {
    if (!dual_feed_setup()) {
        std::cerr << "Dual-market setup guards failed\n";
        return 1;
    }
    if (!source_quarantine()) {
        std::cerr << "Source quarantine failed\n";
        return 1;
    }
    const auto dir = std::filesystem::temp_directory_path() /
        ("next_live_day_" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(GetTickCount64()));
    if (!std::filesystem::create_directory(dir)) return 1;
    if (!setup_test(dir)) return 1;
    const auto path = dir / "fixture.ini";
    if (!mixed(dir,path.wstring())) { std::cerr << "Mixed market guards failed\n"; return 1; }
    for (unsigned mask = 0; mask <= 15; ++mask) {
        const auto venue = market::selection_name(mask);
        for (const auto* route : {"ARCA_ARCX", "EDGA_ROUT", "EDGX_ROUT", "NSDQ_NSDQ"}) {
            if (!check_route(path.wstring(), venue, route)) {
                std::cerr << "Live DAY/IOC fixture failed: " << venue << ' ' << route << '\n';
                return 1;
            }
        }
    }
    if (!std::filesystem::remove(path) || !std::filesystem::remove(dir)) return 1;
    std::cout << "LIVE DAY CHECKS PASSED (DAY/IOC, 4 routes, 3 markets, exact ET switches, production GUI flags, offline only)\n";
}
