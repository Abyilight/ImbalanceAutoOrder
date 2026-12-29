#define IMBALANCE_HISTORICAL_FIXTURES
#define IMBALANCE_AUTO_GUI
#include "auto_live.cpp"
#include <fstream>
#include <iostream>
#include <memory>

namespace {
constexpr char kFixturePair[] = R"({"schema":"next-ppro-entry-day-v1","kind":"Limit DAY","market":"NASDAQ","side":"short","user":"FIXTURE","pid":123,"buy":"ARCA Buy ARCX Limit DAY","sell":"ARCA Sell->Short ARCX Limit DAY","generation":"mock-profile/71/71","route":"ARCA_ARCX","source":"configured_day"})";

bool blacklist_fixture(const std::filesystem::path& path) {
    using namespace symbol_blacklist;
    List entries;
    if (!parse(" aapl, MSFT.nq; brk.b\r\n AAPL ", entries) || entries.size() != 3 ||
        !blocks(entries, "AAPL.NQ") || !blocks(entries, "AAPL.NY") || blocks(entries, "XAAPL.NQ") ||
        !blocks(entries, "MSFT.NQ") || blocks(entries, "MSFT.NY") || !blocks(entries, "BRK.B.NY") ||
        parse("AAPL,*", entries) || entries.size() != 3) return false;
    const auto qualified = qualified_entries(entries);
    if (qualified != List{"AAPL.AM", "AAPL.NQ", "AAPL.NY", "BRK.B.AM", "BRK.B.NQ", "BRK.B.NY", "MSFT.NQ"} ||
        !blocks(entries,"AAPL.AM") || blocks(entries,"MSFT.AM")) return false;
    size_t invalid_line = 0;
    List edited;
    if (!parse_editor(" nvda.nq\r\n\r\nibm.ny\nnvda.nq", edited, invalid_line) ||
        edited != List{"IBM.NY", "NVDA.NQ"} || invalid_line ||
        parse_editor("IBM.NY\r\nNVDA", edited, invalid_line) || invalid_line != 2 ||
        parse_editor("NVDA.NQ IBM.NY", edited, invalid_line) || invalid_line != 1 ||
        parse_editor("NVDA.NQ,IBM.NY", edited, invalid_line) || invalid_line != 1 ||
        parse_editor("NVDA.NZ", edited, invalid_line) || invalid_line != 1 ||
        edited != List{"IBM.NY", "NVDA.NQ"}) return false;
    bool ok = true;
    {
        LockedList first_run;
        ok = first_run.open(path, true) && first_run.symbols.empty() && !save(path, qualified);
    }
    if (!save(path, qualified)) return false;
    {
        std::ifstream saved(path, std::ios::binary);
        const std::string contents((std::istreambuf_iterator<char>(saved)), {});
        ok = contents == "AAPL.AM\r\nAAPL.NQ\r\nAAPL.NY\r\nBRK.B.AM\r\nBRK.B.NQ\r\nBRK.B.NY\r\nMSFT.NQ" && ok;
    }
    {
        LockedList run;
        ok = run.open(path, true) && run.symbols == qualified && !save(path, {}) && ok;
    }
    if (!save(path, {})) return false;
    {
        LockedList run;
        ok = run.open(path, true) && run.symbols.empty() && ok;
    }
    {
        std::ofstream corrupt(path, std::ios::binary | std::ios::trunc);
        corrupt << "AAPL, *";
        if (!corrupt) ok = false;
    }
    {
        LockedList run;
        ok = !run.open(path, true) && ok;
    }
    return DeleteFileW(path.c_str()) && ok;
}

bool automatic_feed_fixture() {
    imbalance_udp::UdpInput udp;
    if (!udp.open(0) || udp.port() < 1024 || udp.port() == 8080) return false;
    const std::vector<std::string> expected{"/Register?symbol=*.NQ&feedtype=IMBALANCE",
        "/SetOutput?symbol=*.NQ&feedtype=IMBALANCE&output=" + std::to_string(udp.port()) + "&status=on"};
    std::string error;
    for (int fail_at : {0, 1, 2}) {
        std::vector<std::string> sent;
        const bool configured = configure_feed("NASDAQ", udp.port(), [&](const std::string& target) -> order_acceptance::Reply {
            sent.push_back(target);
            if (fail_at == static_cast<int>(sent.size())) return {200, true, R"({"Responce":{"Success":false,"Content":""}})"};
            return {200, true, R"({"Responce":{"Success":true,"Content":""}})"};
        }, error);
        if (configured != (fail_at == 0) || sent.size() != (fail_at == 1 ? 1u : 2u) ||
            !std::equal(sent.begin(), sent.end(), expected.begin())) return false;
    }
    return feed_reply_confirmed({200, true, ""}) &&
        feed_reply_confirmed({200, true, R"(<?xml version="1.0"?>
<Response><Success>true</Success><Content><RegistryQueueSize PProApi="1"/></Content><Errors/></Response>)"}) &&
        !feed_reply_confirmed({200, true, "<Response><Success>true</Success><Content/><Errors><Error>bad</Error></Errors></Response>"}) &&
        !feed_reply_confirmed({200, true, "<Response><Success>true</Success><Content/><Errors/>"}) &&
        !feed_reply_confirmed({200, false, ""}) && !feed_reply_confirmed({400, true, ""});
}

bool multi_window_options_fixture(const std::wstring& path) {
    preview_config::Config config;
    config.strategies.front().filter.market = "NASDAQ";
    config.strategies.front().shares = "10";
    std::string error;
    if (!preview_config::save(path, config, error)) return false;
    const auto parse = [&](std::vector<std::wstring> tokens, std::vector<auto_live::Plan>& plans) {
        std::vector<wchar_t*> args;
        for (auto& token : tokens) args.push_back(token.data());
        unsigned short port = 0;
        return parse_options(static_cast<int>(args.size()), args.data(), plans, port, error) && port == 0;
    };
    std::vector<std::wstring> tokens{L"fixture", L"both", L"--settings", path, L"--window-et", L"09:25-09:30",
        L"--max-notional", L"1000"};
    std::vector<auto_live::Plan> plans;
    bool ok = !parse(tokens, plans);
    tokens.insert(tokens.end(), {L"--close-window-et", L"15:55:07-16:00:00"});
    ok = ok && parse(tokens, plans) && plans.size() == 2 && plans[0].opening && !plans[1].opening &&
        plans[0].settings.shares == 10 && plans[1].settings.shares == 10 &&
        !plans[0].max_shares && !plans[1].max_shares &&
        plans[0].window.start_second == 33900 && plans[0].window.end_second == 34200 &&
        plans[1].window.start_second == 57307 && plans[1].window.end_second == 57600;
    ok = ok && plans[0].entry_route.empty() && plans[1].entry_route.empty();
    auto explicit_tokens = tokens;
    explicit_tokens.insert(explicit_tokens.end(), {L"--entry-route", L"ARCA_ARCX"});
    plans.clear();
    ok = ok && parse(explicit_tokens, plans) && plans.size() == 2 &&
        plans[0].entry_route == "ARCA_ARCX" && plans[1].entry_route == "ARCA_ARCX";
    config.strategies.front().filter.market = "NYSE";
    if (!preview_config::save(path, config, error)) return false;
    plans.clear();
    ok = ok && parse(explicit_tokens,plans) && plans.size()==2 && plans[0].filter.market=="NYSE" &&
        plans[0].entry_route=="ARCA_ARCX" && plans[1].entry_route=="ARCA_ARCX";
    for (const auto* bad : {L"ARCA", L"EDGA", L"edga_rout", L"", L"EDGA_ROUT ", L"\uff21"}) {
        plans.clear();
        explicit_tokens.back() = bad;
        ok = ok && !parse(explicit_tokens, plans) && plans.empty();
    }
    explicit_tokens.back() = L"EDGA_ROUT";
    plans.clear();
    ok = ok && parse(explicit_tokens, plans) && plans.size() == 2 && plans[1].entry_route == "EDGA_ROUT";
    explicit_tokens.insert(explicit_tokens.end(), {L"--entry-route", L"EDGA_ROUT"});
    plans.clear();
    ok = ok && !parse(explicit_tokens, plans);
    tokens.back() = L"09:29:59-09:30:01";
    plans.clear();
    ok = ok && !parse(tokens, plans) && error == "The closing window cannot overlap the opening window.";
    tokens.back() = L"15:55-16:00";
    tokens[7] = L"0";
    ok = ok && !parse(tokens, plans) && error == auto_live::order_total_error;
    tokens[7] = L"1000";
    tokens.insert(tokens.end(), {L"--timed-auction", L"on"});
    plans.clear();
    ok = ok && !parse(tokens, plans);
    return DeleteFileW(path.c_str()) && ok;
}

bool mixed_clock_fixture(trade_audit::Log& audit) {
    auto_live::Plan manual,loc;
    loc.second_period=true;
    loc.exit.kind="LOC";
    const std::vector<auto_live::Plan> plans{manual,loc};
    auto combined=manual;
    combined.venues={manual,loc};
    if (!remaining_auction_exits(plans,0) || !remaining_auction_exits(plans,1) ||
        !remaining_auction_exits({manual,combined},0) || remaining_auction_exits({loc,manual},1)) return false;
    WindowClockCheck first,second;
    using Action=WindowClockCheck::Action;
    if (first.decide(120,1000100,100,true,false)!=Action::probe ||
        second.decide(0,1420100,1000100,true,false)!=Action::ready) return false;
    std::atomic_bool stop{false};
    std::ostringstream out;
    ClockGuard guard;
    const auto measure=[](const char*,const std::atomic_bool&){return std::optional<long long>(-80);};
    if (!clock_preflight(guard,remaining_auction_exits(plans,0),stop,audit,out,measure,true)) return false;
    auto_live::Runner runner(plans.front(),"FIXTURE");
    runner.fill_tolerance=guard.fill_tolerance;
    runner.start_session(plans.back());
    constexpr int base=57360000;
    const auction_exit::ExecutionTimes times{[]{return 57360200;},base+160,-1,runner.fill_tolerance};
    const auction_exit::FillHistory fills{{1,{L"20261222-15:56:00.100",L"T",10,true}}};
    return times.covers(fills,false,base+200) && times.tolerance.early_ms==250 &&
           !clock_preflight(guard,true,stop,audit,out,
               [](const char*,const std::atomic_bool&){return std::optional<long long>(219);},true);
}

bool second_window_fixture() {
    using auto_live_window::parse;
    const auto window = parse(L" \uff19\uff1a\uff12\uff19\uff1a\uff10\uff17 \uff5e 9:29:8 ");
    SYSTEMTIME et{2026, 11, 3, 25, 9, 29, 6, 999};
    if (!window || auto_live_window::format_time(window->start_second) != "09:29:07" ||
        auto_live_window::format_time(window->end_second) != "09:29:08" ||
        window->contains(auto_live::eastern_second(et))) return false;
    et.wSecond = 7;
    if (!window->contains(auto_live::eastern_second(et))) return false;
    et.wSecond = 8;
    if (window->contains(auto_live::eastern_second(et))) return false;
    for (const auto* invalid : {L"09:29:60-09:30", L"09:60-10:01", L"09:30-09:29", L"09:30-09:30",
                               L"15:55-24:00", L"0929-0930", L"9:29:-09:30", L"9:29-09:30 extra"}) {
        if (parse(invalid)) return false;
    }
    return true;
}

// Synthetic Axiom 0.54 responses. Keep request IDs and order numbers distinct.
const std::string kEntryOrder = "FIXTURE_00000001M17E4C0100000";
const std::string kExitOrder = "FIXTURE_00000002M17E4C0100000";

order_acceptance::Reply axiom(const std::string& content) {
    return {200, true, "<Response><Success>true</Success><Content>" + content +
        "</Content><Errors></Errors></Response>"};
}

order_acceptance::Reply axiom_state(int state) {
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

bool live_auction_exit_fixture(const std::wstring& path) {
    using namespace trading_ledger;
    using trading_desk::Result;
    constexpr auto day = "2026-11-25";
    std::string error;
    bool ok = true;
    {
        Ledger ledger;
        if (ledger.open(path, day, error) != OpenResult::ready) return false;
        auction_exit::Plan plan;
        plan.sell = "MOCK Sell MOCK LOO OnOpen";
        plan.buy = "MOCK Buy MOCK LOO OnOpen";
        plan.kind = auction_exit::template_kind(plan.sell, "sell", true);
        const live_order::Ticket entry{"FIXTURE", "FIX.NQ", "buy", "10", "10.00", "MOCK Buy MOCK Limit IOC"};
        const std::string report = R"(<Trader name="FIXTURE"><Region id="1"><Transaction OrderNumber="FIXTURE_00000001M17E4C0100000" Symbol="FIX.NQ" Currency="USD" MarketDateTime="20261125-09:26:00.000" Account="ACCOUNT" OrderState="Partially Filled" Side="B" Shares="4" Position="2"/></Region></Trader>)";
        const auto positions = positions_xml(4);

        const auto completed = auction_exit::fills(axiom(report), entry, kEntryOrder, day);
        const auto held = auction_exit::position(axiom(positions), entry.user, entry.symbol);
        for (bool is_short : {false,true}) for (bool final_fill : {false,true}) {
            auto ticket = entry;
            auto tx = report, pos = positions;
            if (is_short) {
                ticket.side="short";
                tx.replace(tx.find("Side=\"B\""),8,"Side=\"T\"");
                pos = positions_xml(-4);
            }
            if (final_fill) tx.erase(tx.find("Partially "),10);
            const auto good = auction_exit::fills(axiom(tx),ticket,kEntryOrder,day);
            const auto position = auction_exit::position(axiom(pos),ticket.user,ticket.symbol);
            if (!good || good->shares!=(is_short ? -4 : 4) || !position || position->shares!=good->shares) return false;
            tx.replace(tx.find("ACCOUNT"),7," ");
            pos.replace(pos.find("ACCOUNT"),7," ");
            if (auction_exit::fills(axiom(tx),ticket,kEntryOrder,day) ||
                auction_exit::position(axiom(pos),ticket.user,ticket.symbol)) return false;
        }
        auto padded = positions;
        padded.insert(padded.find("FIX.NQ")+6," ");
        auto other = positions;
        other.replace(other.find("FIX.NQ"),6,"OTHER.NQ");
        const auto unrelated = auction_exit::position(axiom(other),entry.user,entry.symbol);
        if (auction_exit::position(axiom(padded),entry.user,entry.symbol) || !unrelated || unrelated->shares ||
            auction_exit::no_working_order(axiom(R"(<Orders><Order symbol="FIX.NQ "/></Orders>)"),entry.symbol) ||
            !auction_exit::no_working_order(axiom(R"(<Orders><Order symbol="OTHER.NQ"/></Orders>)"),entry.symbol))
            return false;
        ok = plan.kind == "LOO" && completed && held && completed->shares == 4 && held->shares == 4 &&
            held->account == completed->account &&
            auction_exit::template_kind("MOCK Sell->Short MOCK LOO OnOpen", "sell", true).empty() &&
            auction_exit::template_kind("MOCK Sell MOCK LOC DAY", "sell", true).empty();
        auto market = plan;
        market.kind = "MOO";
        market.sell = "MOCK Sell MOCK MOO OnOpen";
        ok = ok && auction_exit::executable_path(entry, market, 4, "").find("limitprice") == std::string::npos;
        auto short_entry = entry;
        short_entry.side = "short";
        auto short_report = report;
        short_report.replace(short_report.find("Side=\"B\""), 8, "Side=\"T\"");
        const auto short_fills = auction_exit::fills(axiom(short_report), short_entry, kEntryOrder, day);
        const auto short_held = auction_exit::position(axiom(positions_xml(-4)),
            short_entry.user, short_entry.symbol);
        market.buy = "MOCK Buy MOCK MOC OnClose";
        market.kind = auction_exit::template_kind(market.buy, "buy", false);
        ok = ok && short_fills && short_held && short_fills->shares == -4 && short_held->shares == -4 &&
            market.kind == "MOC" && auction_exit::executable_path(short_entry, market, 4, "") ==
                "/ExecuteOrder?symbol=FIX.NQ&ordername=MOCK%20Buy%20MOCK%20MOC%20OnClose&shares=4";
        market.buy = "MOCK Buy MOCK LOC DAY";
        market.kind = auction_exit::template_kind(market.buy, "buy", false);
        ok = ok && market.kind == "LOC" && auction_exit::executable_path(short_entry, market, 4, "10.50") ==
            "/ExecuteOrder?symbol=FIX.NQ&ordername=MOCK%20Buy%20MOCK%20LOC%20DAY&shares=4&limitprice=10.50";
        int sends = 0;
        bool lost = false;
        const auto exchange = [&](const std::string& target) -> order_acceptance::Reply {
            if (target == trading_desk::state_path(kEntryOrder)) return axiom_state(5);
            if (target == "/GetTransactions?user=FIXTURE") return axiom(report);
            if (target == "/GetOpenPositions?user=FIXTURE") return axiom(positions);
            if (target == "/GetOpenOrders?user=FIXTURE") return axiom("<Orders></Orders>");
            if (target == "/ExecuteOrder?symbol=FIX.NQ&ordername=MOCK%20Sell%20MOCK%20LOO%20OnOpen&shares=4&limitprice=9.50") {
                ++sends;
                return lost ? order_acceptance::Reply{} : axiom("7000002");
            }
            if (target == "/GetOrderNumber?requestid=7000002") return axiom(kExitOrder);
            if (target == trading_desk::state_path(kExitOrder)) return axiom_state(3);
            return {};
        };
        const auto allowed = [] { return true; };
        const auto stopped = [] { return false; };
        {
            Ledger accepted;
            const auto accepted_file = path + L".accepted";
            if (accepted.open(accepted_file, day, error) != OpenResult::ready) return false;
            ok = ok && auction_exit::after_entry(plan, entry, kEntryOrder, "9.50", accepted, day, exchange, allowed, error)
                == Result::accepted && sends == 1 && accepted.snapshot().records.size() == 1 &&
                accepted.snapshot().records.front().order_number == kExitOrder;
            ok = ok && auction_exit::after_entry(plan, entry, kEntryOrder, "9.50", accepted, day, exchange, allowed, error)
                == Result::duplicate && sends == 1;
        }
        ok = DeleteFileW((path + L".accepted").c_str()) && ok;
        sends = 0;
        ok = ok && auction_exit::after_entry(plan, entry, kEntryOrder, "9.50", ledger, day, exchange, stopped, error)
            == Result::blocked && sends == 0 && ledger.snapshot().records.empty();
        lost = true;
        ok = ok && auction_exit::after_entry(plan, entry, kEntryOrder, "9.50", ledger, day, exchange, allowed, error)
            == Result::unknown && sends == 1 && ledger.snapshot().unresolved;
        lost = false;
        ok = ok && auction_exit::after_entry(plan, entry, kEntryOrder, "9.50", ledger, day, exchange, allowed, error)
            == Result::blocked && sends == 1;
    }
    {
        Ledger ledger;
        ok = ok && ledger.open(path, day, error) == OpenResult::reconciliation_required &&
            ledger.snapshot().unresolved && ledger.snapshot().records.front().session == Session::closing;
    }
    return DeleteFileW(path.c_str()) && ok;
}

bool ioc_then_auction_exit_fixture(const std::wstring& path) {
    using namespace trading_ledger;
    constexpr auto day = "2026-11-25";
    const std::string user = "FIXTURE";
    auto_live::Plan plan;
    plan.opening = true;
    plan.settings.shares = 10;
    plan.settings.cushion_abs = 0.5;
    plan.max_shares = 10;
    plan.max_dollars = 1000;
    plan.buy = "MOCK Buy MOCK Limit IOC";
    plan.sell = "MOCK Sell->Short MOCK Limit IOC";
    plan.exit.buy = "MOCK Buy MOCK LOO OnOpen";
    plan.exit.sell = "MOCK Sell MOCK LOO OnOpen";
    plan.exit.kind = "LOO";
    market::Row row{"FIX.NQ", "B", "Q", 1200, 10.0, 10.0, {}};
    // Each case represents a different quote. Never renew it during dispatch.
    const auto fresh_quote = [&] {
        return auto_live::Arrivals{{row.symbol, {row, GetTickCount64(), 1}}};
    };

    const auto held = positions_xml(4);
    const auto filled = R"(<Trader name="FIXTURE"><Region id="1"><Transaction OrderNumber="FIXTURE_00000001M17E4C0100000" Symbol="FIX.NQ" Currency="USD" MarketDateTime="20261125-09:26:00.000" Account="ACCOUNT" OrderState="Partially Filled" Side="B" Shares="4" Position="2"/></Region></Trader>)";
    bool preexisting = true;
    int entries = 0, exits = 0, exit_state = 3;
    auto exchange = [&](const std::string& request) -> order_acceptance::Reply {
        if (request == "/GetOpenOrders?user=FIXTURE") return axiom("<Orders></Orders>");
        if (request == "/GetOpenPositions?user=FIXTURE") return axiom(preexisting || entries ? held : positions_xml());
        if (request == "/GetTransactions?user=FIXTURE") return axiom(filled);
        if (request == "/ExecuteOrder?symbol=FIX.NQ&limitprice=10.50000000&ordername=MOCK%20Buy%20MOCK%20Limit%20IOC&shares=10") {
            ++entries;
            return axiom("7000001");
        }
        if (request == "/ExecuteOrder?symbol=FIX.NQ&ordername=MOCK%20Sell%20MOCK%20LOO%20OnOpen&shares=4&limitprice=9.50000000") {
            ++exits;
            return axiom("7000002");
        }
        if (request == "/GetOrderNumber?requestid=7000001") return axiom(kEntryOrder);
        if (request == "/GetOrderNumber?requestid=7000002") return axiom(kExitOrder);
        if (request == trading_desk::state_path(kEntryOrder)) return axiom_state(5);
        if (request == trading_desk::state_path(kExitOrder))
            return axiom_state(exit_state);
        return {};
    };
    const auto allowed = [] { return true; };
    const auto connect = [&](auto dispatch, std::string&, const std::string&) { return dispatch(exchange, allowed); };
    const auto eligible = [](const auto_live::Arrival&) -> const char* { return nullptr; };
    bool ok;
    {
        Ledger ledger;
        std::string error;
        if (ledger.open(path, day, error) != OpenResult::ready) return false;
        std::ostringstream out;
        auto_live::Runner reject_existing(plan, user);
        ok = !reject_existing.process(fresh_quote(), ledger, day, connect, eligible, out, nullptr, 1, 0, allowed) &&
            entries == 0 && exits == 0 && ledger.snapshot().records.empty();
        preexisting = false;
        auto_live::Runner runner(plan, user);
        ok = ok && runner.process(fresh_quote(), ledger, day, connect, eligible, out, nullptr, 1, 0, allowed) &&
            entries == 1 && exits == 1 && ledger.snapshot().records.size() == 2 &&
            runner.watches.size() == 1 && out.str().find("EXIT WAITING: FIX.NQ") != std::string::npos;
    }
    if (!DeleteFileW(path.c_str())) return false;
    for (int mode : {0,1,2,3,4,5,6,7,8}) {
        Ledger ledger;
        std::string error;
        const auto sample = path + L".zero" + std::to_wstring(mode);
        if (ledger.open(sample,day,error) != OpenResult::ready) return false;
        std::ostringstream out;
        int sends = 0, checks = 0, reads = 0;
        auto mock = [&](const std::string& req) -> order_acceptance::Reply {
            if (req.find("/GetOpenOrders?") == 0) {
                ++checks;
                if (sends && mode == 1) return {};
                if (sends && mode == 2) return axiom(R"(<Orders><Order symbol="FIX.NQ"/></Orders>)");
                return axiom("<Orders></Orders>");
            }
            if (req.find("/GetOpenPositions?") == 0) return axiom(positions_xml());
            if (req.find("/GetTransactions?") == 0) return axiom(R"(<Trader name="FIXTURE"/>)");
            if (req.find("/ExecuteOrder?") == 0) { ++sends; return axiom("7000001"); }
            if (req.find("/GetOrderNumber?") == 0) return axiom(kEntryOrder);
            if (req.find("/GetOrderState?") == 0) {
                ++reads;
                if (mode == 8) throw std::runtime_error("IOC lookup exception");
                const int first[] = {8,8,8,6,5,4,3,8};
                const int state = reads == 1 ? first[mode] : mode == 7 ? 5 : mode == 6 && reads == 2 ? 4 : 8;
                return axiom_state(state);
            }
            return {};
        };
        const auto link = [&](auto dispatch,std::string&,const std::string&) { return dispatch(mock,allowed); };
        auto_live::Runner runner(plan,user);
        bool proceed = false, threw = false;
        try { proceed = runner.process(fresh_quote(),ledger,day,link,eligible,out,nullptr,1,0,allowed); }
        catch (const std::runtime_error&) { threw = true; }
        ok = ok && threw == (mode == 8) && proceed == (mode == 0) && sends == 1 &&
            checks == (mode < 3 ? 2 : 1) && runner.watches.empty() &&
            ledger.snapshot().records.size() == 1 &&
            (out.str().find("POSITION REVIEW: FIX.NQ") != std::string::npos) == (mode != 0);
    }
    for (int mode = 0; mode <= 8; ++mode) ok = DeleteFileW((path + L".zero" + std::to_wstring(mode)).c_str()) && ok;
    // Include contradictions within a single report and delayed valid evidence.
    for (int mode = 0; mode <= 26; ++mode) {
        const auto sample = path + L".evidence" + std::to_wstring(mode);
        {
            Ledger ledger;
            std::string error;
            if (ledger.open(sample,day,error) != OpenResult::ready) return false;
            int polls = 0;
            int state_reads = 0;
            entries = exits = 0;
            const auto revise = [&](std::string body) {
                if (polls > 1 && mode == 1) body.replace(body.find("\"4\""),3,"\"2\"");
                if (polls > 1 && mode == 2) body.replace(body.find("ACCOUNT"),7,"OTHER");
                if (mode == 18) body.replace(body.find("ACCOUNT"),7," ");
                return axiom(body);
            };
            auto mock = [&](const std::string& req) -> order_acceptance::Reply {
                if (req == trading_desk::state_path(kEntryOrder) && mode == 0) return axiom_state(8);
                if (req == trading_desk::state_path(kEntryOrder) && mode == 8) return axiom_state(6);
                if (req == trading_desk::state_path(kEntryOrder) && mode == 10 && ++state_reads == 2)
                    return order_acceptance::Reply{200, true, R"({"Responce":{"Success":true,"Content":{"OrderNumber":"OTHER","OrderState":5}}})"};
                if (req == trading_desk::state_path(kEntryOrder) && mode == 14)
                    return order_acceptance::Reply{200, true, R"({"Responce":{"Success":true,"Content":{"Symbol":"OTHER.NQ","OrderState":5}}})"};
                if (req == trading_desk::state_path(kEntryOrder) && mode == 15)
                    return order_acceptance::Reply{200, true, R"({"Responce":{"Success":true,"Content":{"OrderState":5,"orderstate":9}}})"};
                if (req.find("/GetTransactions?") == 0) {
                    ++polls;
                    if (mode == 3) Sleep(3050);
                    if (mode == 8) return axiom(R"(<Trader name="FIXTURE"/>)");
                    if (polls == 1) {
                        if (mode == 9) return {};
                        std::string bad = filled;
                        if (mode == 5) {
                            auto second = bad.substr(bad.find("<Transaction"),bad.find("</Region>")-bad.find("<Transaction"));
                            second.replace(second.find("ACCOUNT"),7,"OTHER");
                            second.replace(second.find("Position=\"2\""),12,"Position=\"3\"");
                            bad.insert(bad.find("</Region>"),second);
                        }
                        if (mode == 6) bad.replace(bad.find("Side=\"B\""),8,"Side=\"S\"");
                        if (mode == 7) bad.replace(bad.find("09:26:00.000"),12,"99:88:77.123");
                        if (mode == 12 || mode == 13) bad.insert(bad.find("OrderNumber"),
                            mode == 12 ? "RequestID=\"OTHER\" " : "RequestID=\"7000001\" ");
                        if (mode == 16 || mode == 17) {
                            bad.insert(bad.find("OrderNumber"),"RequestID=\"7000001\" ");
                            if (mode == 16) {
                                auto extra = bad.substr(bad.find("<Transaction"),bad.find("</Region>")-bad.find("<Transaction"));
                                extra.replace(extra.find(kEntryOrder),kEntryOrder.size(),"OTHER");
                                bad.insert(bad.find("</Region>"),extra);
                            } else bad.insert(bad.find(kEntryOrder)+kEntryOrder.size()," ");
                        }
                        if (mode == 18) return revise(bad);
                        if (mode == 20) bad.insert(bad.find("Side="),"side=\"S\" ");
                        if (mode == 21) bad.replace(bad.find("/>"),2,">INVALID</Transaction>");
                        if (mode == 22) bad.replace(bad.find("Position=\"2\""),12,"Position=\"3\"");
                        if (mode == 26) bad.insert(bad.find("Account="),"account=\"OTHER\" ");
                        return axiom(bad);
                    }
                    if (mode == 0 && polls > 1) return axiom(R"(<Trader name="FIXTURE"/>)");
                    return revise(filled);
                }
                if (entries && req.find("/GetOpenPositions?") == 0 && mode == 8) return axiom(positions_xml());
                if (entries && req.find("/GetOpenPositions?") == 0 && mode == 11 && polls == 1) {
                    std::string mixed = held;
                    mixed.insert(mixed.find("</Region>"),
                        R"(<Position Symbol="FIX.NQ" AssetClass="1" Volume="1" Side="B" Account="OTHER" AveragePrice="10.00"/>)");
                    return axiom(mixed);
                }
                if (entries && req.find("/GetOpenPositions?") == 0)
                    return mode == 0 && polls > 1 ? axiom(positions_xml()) : revise(held);
                if (polls == 1 && mode == 19 && req.find("/GetOpenOrders?") == 0)
                    return axiom(R"(<Orders><Order symbol="FIX.NQ "/></Orders>)");
                if (polls == 1 && mode == 23 && req.find("/GetOpenOrders?") == 0)
                    return axiom(R"(<Orders><Order symbol="OTHER.NQ" OrderNumber="FIXTURE_00000001M17E4C0100000" RequestID="7000001"/></Orders>)");
                if (polls == 1 && mode == 24 && req.find("/GetOpenOrders?") == 0)
                    return axiom(R"(<Orders><Order symbol="OTHER.NQ" OrderNumber="O9" RequestID="R9"/></Orders>)");
                if (polls == 1 && mode == 25 && req.find("/GetOpenOrders?") == 0)
                    return axiom(R"(<Orders><Order symbol="OTHER.NQ" Symbol="FIX.NQ"/></Orders>)");
                if (polls == 1 && (mode == 1 || mode == 2 || mode == 4 || mode == 22) && req.find("/GetOpenOrders?") == 0)
                    return axiom(R"(<Orders><Order symbol="FIX.NQ"/></Orders>)");
                return exchange(req);
            };
            const auto link = [&](auto dispatch,std::string&,const std::string&) { return dispatch(mock,allowed); };
            auto_live::Runner runner(plan,user);
            std::ostringstream out;
            const auto open_window = [&] { return mode != 8 || polls == 0; };
            const bool proceed = runner.process(fresh_quote(),ledger,day,link,eligible,out,nullptr,1,0,open_window);
            const bool stable = mode == 4 || mode == 9 || mode == 13 || mode == 24;
            if (mode == 12 || mode >= 16) ok = ok && polls == (mode==22 ? 2 : 1);
            if (mode == 14 || mode == 15) ok = ok && !polls && ledger.snapshot().unresolved;
            if (mode == 5 || mode == 6 || mode == 7 || mode == 11) ok = ok && polls == 1;
            if (mode == 8) ok = ok && out.str().find("confirmed entry shares: unverified") != std::string::npos;
            if (mode == 10) ok = ok && polls == 0 && ledger.snapshot().unresolved;
            if (mode >= 16 && mode != 24) ok = ok && ledger.snapshot().unresolved;
            ok = ok && proceed == stable && entries == 1 && exits == (stable ? 1 : 0) &&
                ledger.snapshot().records.size() == (stable ? 2u : 1u) &&
                (out.str().find("POSITION REVIEW: FIX.NQ") != std::string::npos) == !stable;
        }
        ok = DeleteFileW(sample.c_str()) && ok;
    }
    for (const auto code : {5, 8, 9}) {
        entries = exits = 0;
        exit_state = code;
        Ledger ledger;
        std::string error;
        const auto fixture_path = path + std::to_wstring(code);
        if (ledger.open(fixture_path, day, error) != OpenResult::ready) return false;
        std::ostringstream out;
        auto_live::Runner runner(plan, user);
        ok = ok && !runner.process(fresh_quote(), ledger, day, connect, eligible, out, nullptr, 1, 0, allowed) &&
            entries == 1 && exits == 1 && ledger.snapshot().records.size() == 2 &&
            out.str().find("POSITION REVIEW: FIX.NQ") != std::string::npos;
    }
    for (const auto code : {5, 8, 9}) ok = DeleteFileW((path + std::to_wstring(code)).c_str()) && ok;
    exit_state = 3;
    {
        // The IOC is accepted, then the exit window closes before a protective order.
        entries = exits = 0;
        Ledger ledger;
        std::string error;
        if (ledger.open(path, day, error) != OpenResult::ready) return false;
        std::ostringstream out;
        auto_live::Runner runner(plan, user);
        const auto before_entry_only = [&] { return entries == 0; };
        ok = ok && !runner.process(fresh_quote(), ledger, day, connect, eligible, out, nullptr, 1, 0, before_entry_only)
            && entries == 1 && exits == 0 && ledger.snapshot().records.size() == 1
            && out.str().find("POSITION REVIEW: FIX.NQ") != std::string::npos;
    }
    return DeleteFileW(path.c_str()) && ok;
}

bool exit_diagnostics_fixture(const std::filesystem::path& directory) {
    if (!CreateDirectoryW(directory.c_str(), nullptr)) return false;
    std::filesystem::path path;
    bool ok = false;
    {
        trade_audit::Log audit;
        if (audit.open(directory)) {
            path = audit.path();
            std::atomic_bool stop{false};
            std::ostringstream out;
            auto_live_runtime::Interaction ui{stop, out, {}, {}};
            std::vector<std::string> queries;
            const auto exchange = [&](const std::string& target) {
                queries.push_back(target);
                return order_acceptance::Reply{200, true, "<Fixture/>"};
            };
            ok = capture_exit_replies("FIXTURE", audit, ui, exchange) == 0 &&
                queries == std::vector<std::string>{"/GetTransactions?user=FIXTURE", "/GetOpenPositions?user=FIXTURE"};
            stop = true;
            ok = ok && capture_exit_replies("FIXTURE", audit, ui, exchange) == 1 && queries.size() == 2;
        }
    }
    if (!path.empty()) {
        std::ifstream saved(path, std::ios::binary);
        const std::string contents{std::istreambuf_iterator<char>(saved), {}};
        ok = ok && contents.find("\"endpoint\":\"GetTransactions\"") != std::string::npos &&
            contents.find("\"endpoint\":\"GetOpenPositions\"") != std::string::npos &&
            contents.find("<Fixture/>") != std::string::npos;
        saved.close();
        ok = DeleteFileW(path.c_str()) && ok;
    }
    return RemoveDirectoryW(directory.c_str()) && ok;
}

bool template_discovery_fixture() {
    wchar_t executable[32768];
    const auto size = GetModuleFileNameW(nullptr, executable, static_cast<DWORD>(std::size(executable)));
    if (!size || size >= std::size(executable)) return false;
    const std::filesystem::path self(std::wstring(executable, size));
    auto_live::Plan plan;
    plan.opening = true;
    plan.entry_route = "ARCA_ARCX";
    plan.filter.market = "NASDAQ";
    const std::atomic_bool stop{false};
    std::string output, error;
    DWORD code = 2;
    ppro_template_provider::Pair pair;
    using ppro_template_provider::accept;
    if (!ppro_template_provider::capture(self, L"\"" + self.wstring() + L"\" --template-probe-fixture",
                                         stop, output, code) ||
        !accept(output, code, plan, 123, "FIXTURE", pair, error) ||
        pair.buy != "ARCA Buy ARCX Limit DAY" || pair.sell != "ARCA Sell->Short ARCX Limit DAY" ||
        pair.source != "configured_day") return false;
    if (accept(output, code, plan, 124, "FIXTURE", pair, error) ||
        accept(output, code, plan, 123, "OTHER", pair, error) ||
        accept(output + "extra", code, plan, 123, "FIXTURE", pair, error) ||
        accept(output, 2, plan, 123, "FIXTURE", pair, error)) return false;
    auto changed = plan;
    changed.opening = false;
    if (!accept(output, code, changed, 123, "FIXTURE", pair, error)) return false;
    changed = plan;
    auto wrong_side = output;
    wrong_side.replace(wrong_side.find("\"short\""), 7, "\"sell\"");
    if (accept(wrong_side, code, changed, 123, "FIXTURE", pair, error)) return false;
    changed = plan;
    changed.filter.market = "NYSE";
    if (accept(output, code, changed, 123, "FIXTURE", pair, error)) return false;
    changed.filter.market.clear();
    if (accept(output, code, changed, 123, "FIXTURE", pair, error)) return false;
    auto wrong_kind = output;
    const std::string buy = "ARCA Buy ARCX Limit DAY";
    wrong_kind.replace(wrong_kind.find(buy), buy.size(), "MOCK Buy MOCK LOO OnOpen");
    return !accept(wrong_kind, 0, plan, 123, "FIXTURE", pair, error) &&
        !accept(R"({"error":"No unique configured Limit DAY buy/short pair for NASDAQ. Buy=0 Sell->Short=0."})",
                2, plan, 123, "FIXTURE", pair, error) &&
        error == "No unique configured Limit DAY buy/short pair for NASDAQ. Buy=0 Sell->Short=0." &&
        pair == ppro_template_provider::Pair{};
}

bool explicit_entry_route_fixture() {
    using ppro_template_provider::allowed_route;
    using ppro_template_provider::Pair;
    if (allowed_route("NASDAQ", "") || allowed_route("NYSE", "") ||
        !allowed_route("NASDAQ", "ARCA_ARCX") || !allowed_route("NYSE", "ARCA_ARCX") ||
        !allowed_route("AMEX", "ARCA_ARCX") || !allowed_route("AMEX", "EDGA_ROUT") ||
        !allowed_route("NASDAQ", "EDGA_ROUT") || !allowed_route("NYSE", "EDGA_ROUT") ||
        allowed_route("", "") || allowed_route("OTHER", "EDGA_ROUT") ||
        allowed_route("NASDAQ", "edga_rout") || allowed_route("NASDAQ", "EDGA_ROUT -Extra")) return false;

    const std::string arca = R"({"schema":"next-ppro-entry-day-v1","kind":"Limit DAY","market":"NASDAQ","side":"short","user":"FIXTURE","pid":123,"buy":"ARCA Buy ARCX Limit DAY","sell":"ARCA Sell->Short ARCX Limit DAY","generation":"fixture/71/71","route":"ARCA_ARCX","source":"configured_day"})";
    const std::string edga = R"({"schema":"next-ppro-entry-day-v1","kind":"Limit DAY","market":"NYSE","side":"short","user":"FIXTURE","pid":123,"buy":"EDGA Buy ROUT Limit DAY","sell":"EDGA Sell->Short ROUT Limit DAY","generation":"fixture/72/72","route":"EDGA_ROUT","source":"configured_day"})";
    const auto change = [](std::string json, const std::string& from, const std::string& to) {
        return json.replace(json.find(from), from.size(), to);
    };
    auto_live::Plan plan;
    plan.filter.market = "NASDAQ";
    Pair pair;
    std::string error;
    const auto read = [&](const std::string& json) {
        return ppro_template_provider::accept(json, 0, plan, 123, "FIXTURE", pair, error);
    };
    if (read(arca) || read(kFixturePair)) return false;
    plan.entry_route = "ARCA_ARCX";
    if (!read(arca) || !error.empty() || pair.source != "configured_day") return false;
    const Pair confirmed = pair;
    if (!read(arca) || !(confirmed == pair) ||
        read(change(arca, "configured_day", "catalog_ioc")) || confirmed == pair ||
        !read(change(arca, "fixture/71/71", "fixture/72/72")) || confirmed == pair) return false;

    for (const auto& invalid : {
        change(arca, "day-v1", "ioc-v2"), change(arca, "day-v1", "ioc-v1"),
        change(arca, "Limit DAY", "Limit IOC"), change(arca, "Buy ARCX Limit DAY", "Buy ARCX Limit IOC"),
        change(arca, "Sell->Short ARCX Limit DAY", "Sell->Short ARCX Limit IOC"),
        change(arca, "ARCA_ARCX", "EDGA_ROUT"), change(arca, "configured_day", "configured_ppro8_catalog"),
        change(arca, R"(,"source":"configured_day")", ""), change(arca, "}", R"(,"extra":1})"),
        change(arca, "Buy ARCX Limit DAY", "Buy ARCX Limit SIOC"),
        change(arca, "Sell->Short ARCX Limit DAY", "Sell->Short ARCX Limit ANON IOC"),
        change(arca, "ARCA Buy ARCX", "EDGA Buy ROUT"), change(arca, "ARCA Sell->Short ARCX", "EDGA Sell->Short ROUT"),
        change(arca, "Sell->Short", "Short"), change(arca, "FIXTURE", "OTHER"), change(arca, "123", "124")}) {
        pair = confirmed;
        if (read(invalid) || error.empty() || !(pair == Pair{})) return false;
    }
    plan.filter.market = "NYSE";
    if (read(arca) || !read(change(arca, "NASDAQ", "NYSE"))) return false;
    plan.filter.market = "AMEX";
    if (read(arca) || !read(change(arca, "NASDAQ", "AMEX"))) return false;
    plan.filter.market = "NYSE";
    plan.entry_route = "EDGA_ROUT";
    if (!read(edga) || pair.source != "configured_day" ||
        read(change(edga, "EDGA Buy ROUT", "EDGA Buy ARCX")) ||
        read(change(edga, "EDGA Sell->Short ROUT", "EDGA Sell->Short ARCX"))) return false;
    plan.filter.market = "NASDAQ";
    if (!read(change(edga, "NYSE", "NASDAQ")) || read(arca)) return false;
    plan.entry_route = "OTHER";
    if (read(change(arca, "ARCA_ARCX", "OTHER"))) return false;

    // Invalid input must also clear a previous resolution before any helper can run.
    pair = confirmed;
    const std::atomic_bool stopped{true};
    return !ppro_template_provider::resolve({}, plan, 0, "FIXTURE", stopped, pair, error) && pair == Pair{};
}
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--template-probe-fixture") {
        std::cout << kFixturePair << '\n';
        return 0;
    }
    if (argc != 1 || !template_discovery_fixture() || !explicit_entry_route_fixture() ||
        !automatic_feed_fixture() || !second_window_fixture()) return 1;
    const std::filesystem::path preset = L"C:\\Ordinary Folder\\preview_settings.ini";
    const std::vector<std::wstring> answers{L"close", L"", L"19112", L"12:55-13:00",
        L"MOCK Buy MOCK Limit IOC", L"MOCK Sell->Short MOCK Limit IOC", L"20", L"1000"};
    std::vector<std::wstring> arguments;
    size_t answer = 0;
    bool setup_ok = auto_live_setup::collect(preset, [&](const std::wstring&, std::wstring& value) {
        value = answers.at(answer++);
        return true;
    }, arguments);
    if (!setup_ok || arguments.size() != 16 || arguments[1] != L"close" || arguments[3] != preset.wstring() ||
        arguments[9] != L"MOCK Buy MOCK Limit IOC" || arguments[11] != L"MOCK Sell->Short MOCK Limit IOC") return 1;
    answer = 0;
    auto missing = answers;
    missing.back().clear();
    if (auto_live_setup::collect(preset, [&](const std::wstring&, std::wstring& value) {
            value = missing.at(answer++);
            return true;
        }, arguments)) return 1;
    if (auto_live_setup::collect(preset, [](const std::wstring&, std::wstring&) { return false; }, arguments)) return 1;

    auto_live::Plan plan;
    plan.opening = true;
    plan.window = {569 * 60, 570 * 60};
    plan.max_shares = 20;
    plan.max_dollars = 600;
    plan.settings.shares = 20;
    plan.settings.opening_cap = 2;
    plan.buy = "MOCK Buy MOCK Limit IOC";
    plan.sell = "MOCK Sell->Short MOCK Limit IOC";
    plan.filter.top_n = 3;
    plan.blacklist = {"BLOCK.NQ"};
    const std::string day = "2026-11-25", user = "FIXTURE";
    std::string error;
    bool ok = auto_live::valid_plan(plan, error);
    auto wrong = plan;
    wrong.sell = plan.buy;
    ok = ok && !auto_live::valid_plan(wrong, error);
    wrong.sell = "MOCK Sell MOCK Limit IOC";
    ok = ok && !auto_live::valid_plan(wrong, error);
    SYSTEMTIME et{2026, 11, 5, 27, 12, 59, 59, 0};
    auto early = plan;
    early.opening = false;
    early.window = {779 * 60, 780 * 60};
    ok = ok && auto_live::valid_day_window(early, et);
    ++early.window.end_second;
    ok = ok && !auto_live::valid_day_window(early, et);
    // Live runs follow the calendar years (2026-2028), not only 2026.
    const SYSTEMTIME first_2027{2027, 1, 1, 4, 9, 29, 0, 0};       // Mon Jan 4, regular
    const SYSTEMTIME new_year_2027{2027, 1, 5, 1, 9, 29, 0, 0};    // Fri Jan 1, closed
    const SYSTEMTIME early_2027{2027, 11, 5, 26, 12, 59, 0, 0};    // Fri Nov 26, 1 p.m. close
    const SYSTEMTIME first_2029{2029, 1, 2, 2, 9, 29, 0, 0};       // Tue Jan 2, unverified year
    ok = ok && auto_live::valid_day_window(plan, first_2027) &&
        !auto_live::valid_day_window(plan, new_year_2027) && !auto_live::valid_day_window(plan, first_2029);
    auto later_open = plan;
    ++later_open.window.end_second;
    ok = ok && !auto_live::valid_day_window(later_open, first_2027);
    auto close_2027 = plan;
    close_2027.opening = false;
    close_2027.window = {779 * 60, 780 * 60};
    ok = ok && auto_live::valid_day_window(close_2027, early_2027);
    close_2027.window = {950 * 60, 960 * 60};
    ok = ok && !auto_live::valid_day_window(close_2027, early_2027) && auto_live::valid_day_window(close_2027, first_2027);

    wchar_t temp[MAX_PATH]{};
    const auto length = GetTempPathW(MAX_PATH, temp);
    if (!length || length >= MAX_PATH) return 1;
    const auto path = std::wstring(temp) + L"imbalance_auto_test_" + std::to_wstring(GetCurrentProcessId()) +
        L"_" + std::to_wstring(GetTickCount64()) + L".txt";
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return 1;
    if (!blacklist_fixture(path + L".blacklist")) {
        std::cerr << "Symbol blacklist file or matching fixture failed.\n";
        return 1;
    }
    if (!multi_window_options_fixture(path + L".ini")) return 1;
    if (!exit_diagnostics_fixture(path + L".diagnostics")) return 1;
    if (!live_auction_exit_fixture(path + L".exit") || !ioc_then_auction_exit_fixture(path + L".legs")) {
        std::cerr << "Auction exit fixtures failed.\n";
        return 1;
    }
    const auto audit_directory = path + L"_audit";
    auto audit = std::make_unique<trade_audit::Log>();
    if (!audit->open(audit_directory)) return 1;
    const auto audit_path = audit->path();
    ok = ok && audit->write("run_started", {{"fixture", "first\nsecond\""}}, true);
    if (!mixed_clock_fixture(*audit)) return 1;
    std::cout << "R64 MIXED WINDOW CLOCK PASSED (synthetic measurements only)\n";
    auto_live::FeedRows feed;
    market::Row aaa{"AAA.NQ", "B", "Q", 500, 10.25, {}, {}};
    market::Row bbb{"BBB.NY", "S", "N", 400, 8.75, {}, {}};
    aaa.market_time = bbb.market_time = "09:29:01.000";
    auto scoped = plan;
    scoped.catalog_templates = true;
    scoped.filter.market = "NASDAQ";
    auto mismatched = bbb;
    mismatched.mmid = "Q";
    live_order::Ticket ticket;
    long long units = 0;
    ok = ok && auto_live::make_entry_ticket(aaa, scoped, user, ticket, units) &&
        !auto_live::make_entry_ticket(mismatched, scoped, user, ticket, units) &&
        auto_live::valid_entry_template("buy", "MOCK Buy MOCK Limit ANON SIOC", error);
    market::Row stale{"OLD.NY", "B", "N", 450, 8.75, {}, {}};
    market::Row blacklisted{"BLOCK.NQ", "B", "Q", 900, 10.25, {}, {}};
    stale.market_time = blacklisted.market_time = "09:29:01.000";
    ok = ok && feed.ingest(aaa, 100, audit.get()) && feed.ingest(bbb, 105, audit.get()) &&
        feed.ingest(stale, 3, audit.get()) && feed.ingest(blacklisted, 105, audit.get());
    size_t revision = 0;
    auto_live::Arrivals rows;
    ok = ok && feed.copy_changed(revision, rows) && !feed.copy_changed(revision, rows);
    const auto ineligible = [&](const auto_live::Arrival& sample) -> const char* {
        if (sample.tick < 100) return "quote_stale";
        return feed.still_current(sample) ? nullptr : "quote_replaced";
    };
    int sends = 0;
    bool lose_reply = false;
    const auto connect = [&](auto dispatch, std::string&, const std::string&) {
        const auto gateway = [&](const std::string& request) -> order_acceptance::Reply {
            std::string content;
            if (request.find("/ExecuteOrder?") == 0) {
                ++sends;
                const std::string_view expected[]{
                    "/ExecuteOrder?symbol=AAA.NQ&limitprice=10.25000000&ordername=MOCK%20Buy%20MOCK%20Limit%20IOC&shares=20",
                    "/ExecuteOrder?symbol=BBB.NY&limitprice=8.75000000&ordername=MOCK%20Sell-%3EShort%20MOCK%20Limit%20IOC&shares=20",
                    "/ExecuteOrder?symbol=CCC.NQ&limitprice=11.00000000&ordername=MOCK%20Sell-%3EShort%20MOCK%20Limit%20IOC&shares=20",
                };
                if (sends > static_cast<int>(std::size(expected)) || request != expected[sends - 1]) ok = false;
                if (lose_reply) return {};
                content = "\"R" + std::to_string(sends) + "\"";
            } else if (request.find("/GetOrderNumber?") == 0) {
                content = "{\"OrderNumber\":\"O" + std::to_string(sends) + "\"}";
            } else {
                content = "{\"OrderState\":3}";
            }
            return {200, true, "{\"Responce\":{\"Success\":true,\"Content\":" + content + "}}"};
        };
        return dispatch(gateway, [] { return true; });
    };
    {
        trading_ledger::Ledger ledger;
        if (ledger.open(path, day, error) != trading_ledger::OpenResult::ready) return 1;
        std::ostringstream log;
        trade_audit::Log unavailable;
        for (const char* other : {"MOO OnOpen", "LOO OnOpen", "MOC DAY", "LOC DAY",
                "Limit DAY", "Limit FOK", "Limit IOC Reserve", "Limit OnOpen IOC", "Market IOC"}) {
            auto invalid = plan;
            invalid.buy = std::string("MOCK Buy MOCK ") + other;
            invalid.sell = std::string("MOCK Sell->Short MOCK ") + other;
            auto_live::Runner invalid_runner(invalid, user);
            ok = ok && !auto_live::valid_plan(invalid, error) &&
                invalid_runner.process(rows, ledger, day, connect, ineligible, log) &&
                sends == 0 && ledger.snapshot().records.empty();
        }
        auto_live::Runner blocked(plan, user);
        ok = ok && !blocked.process(rows, ledger, day, connect, ineligible, log, &unavailable, revision) &&
            sends == 0 && ledger.snapshot().records.empty();
        auto tight = plan;
        tight.max_dollars = 100;
        auto_live::Runner limited(tight, user);
        ok = ok && limited.process(rows, ledger, day, connect, ineligible, log, audit.get(), revision) &&
            sends == 0 && ledger.snapshot().records.empty();
        auto_live::Runner runner(plan, user);
        bool current = true;
        const auto disconnect = [&](auto dispatch, std::string& detail, const std::string& attempt) {
            current = false;
            return connect(dispatch, detail, attempt);
        };
        ok = ok && runner.process(rows, ledger, day, disconnect,
            [&](const auto_live::Arrival& sample) -> const char* {
                return current ? ineligible(sample) : "stop_requested";
            }, log, audit.get(), revision) &&
            sends == 0 && ledger.snapshot().records.empty();
        ok = ok && runner.process(rows, ledger, day, connect, ineligible, log, audit.get(), revision) &&
            sends == 2 && ledger.snapshot().records.size() == 2;
        ok = ok && runner.process(rows, ledger, day, connect, ineligible, log, audit.get(), revision) && sends == 2;
        const auto open_revision = feed.revision();
        auto close = plan;
        close.opening = false;
        close.window = {955 * 60, 960 * 60};
        runner.start_session(close);
        ok = ok && runner.process(rows, ledger, day, connect, ineligible, log, audit.get(), revision, open_revision) &&
            sends == 2;
        market::Row ccc{"CCC.NQ", "S", "Q", 490, 11.0, {}, {}};
        market::Row ddd{"DDD.NQ", "B", "Q", 480, 12.0, {}, {}};
        market::Row expensive{"EXP.NQ", "B", "Q", 700, 20.0, {}, {}};
    aaa.market_time = ccc.market_time = ddd.market_time = expensive.market_time = "15:55:01.000";
        lose_reply = true;
        ok = ok && feed.ingest(expensive, 120, audit.get()) && feed.ingest(aaa, 120, audit.get()) &&
            feed.ingest(ccc, 120, audit.get()) && feed.ingest(ddd, 120, audit.get()) &&
            feed.ingest(blacklisted, 120, audit.get()) && feed.copy_changed(revision, rows);
        ok = ok && !runner.process(rows, ledger, day, connect, ineligible, log, audit.get(), revision, open_revision) &&
            sends == 3 && ledger.snapshot().unresolved && ledger.snapshot().records.size() == 3;
    }
    ok = ok && audit->write("run_ended", {}, true);
    audit.reset();
    {
        std::ifstream captured(audit_path, std::ios::binary);
        const std::string contents((std::istreambuf_iterator<char>(captured)), {});
        for (const char* expected : {"first\\u000asecond\\\"", "\"event\":\"feed_update\"", "\"reason\":\"quote_stale\"",
                "\"reason\":\"gross_notional_cap\"", "\"reason\":\"stop_requested\"", "\"event\":\"gateway_request\"",
                "\"blacklist_excluded\":\"1\"",
                "\"prior_session_excluded\":\"4\"", "\"freshness_excluded\":\"0\"",
                "\"symbol_filter_excluded\":\"0\"", "\"value_filter_excluded\":\"0\"",
                "\"below_top_n\":", "\"quote_age_at_scan_ms\":", "\"imbalance_size\":",
                "\"definitely_unsent\":\"false\"", "\"leg\":\"entry\"",
                "\"request_id\":\"R1\"", "\"order_number\":\"O2\"", "\"framed\":\"false\"", "\"result\":\"unknown\"",
                "\"event\":\"run_ended\""}) {
            if (contents.find(expected) == std::string::npos) {
                std::cerr << "Missing audit evidence: " << expected << '\n';
                ok = false;
            }
        }
    }
    if (!DeleteFileW(audit_path.c_str()) || !RemoveDirectoryW(audit_directory.c_str())) ok = false;
    {
        trading_ledger::Ledger ledger;
        ok = ok && ledger.open(path, day, error) == trading_ledger::OpenResult::reconciliation_required;
        ok = ok && ledger.snapshot().records.size() == 3 && ledger.snapshot().unresolved;
    }
    if (!DeleteFileW(path.c_str())) ok = false;
    std::cout << (ok ? "AUTO LIVE ENGINE FIXTURES PASSED (LOCAL UDP, SIMULATED GATEWAY)" : "AUTO LIVE ENGINE FIXTURES FAILED") << '\n';
    return ok ? 0 : 1;
}
