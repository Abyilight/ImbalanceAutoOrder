// Deliberate compatibility matrix for the pre-Axiom literal-tag fixtures.
// test_day_guard_real_replies runs the same scenarios on grouped Axiom reports.
#include "test_day_guard_scenarios.h"

namespace {
struct Gateway {
    static constexpr const char* user = "FIXTURE";
    static constexpr const char* number = "O1";
    static constexpr const char* request = "R1";
    const auto_live::Plan& plan;
    bool buying;
    Scenario scenario;
    int clock_ms, unused_delay;
    int entries = 0, exits = 0, cancels = 0, exit_checks = 0;
    int state = 3;
    int reports = 0;

    bool prepare() const { return true; }
    bool dual() const { return scenario>=Scenario::dual_before; }
    int boundary() const { return (plan.opening ? 34080 : 57300)*1000; }
    std::string stamp() const {
        if (dual()) return plan.opening ? "09:27:59" : "15:54:59";
        return plan.opening ? "09:26:00" : "15:51:00";
    }
    std::string size() const {
        if (scenario == Scenario::late_fill) return reports < 2 ? "2" : "4";
        return scenario == Scenario::partial || scenario == Scenario::pending ||
               scenario == Scenario::limit ? "4" : "10";
    }
    std::string execution(bool exit) const {
        const auto id = exit ? "2" : "1";
        const auto side = exit ? (buying ? "S" : "B") : (buying ? "B" : "T");
        const auto status = exit || size() == "10" ? "Filled" : "Partially Filled";
        return std::string("<Transaction OrderNumber=\"O") + id + "\" RequestID=\"R" + id +
            "\" Position=\"" + id + "\" Account=\"ACCT\" Symbol=\"UNIT.NQ\" Currency=\"USD\" Side=\"" + side +
            "\" OrderState=\"" + status + "\" Shares=\"" + size() + "\" Price=\"" + (exit ? "30.00" : "20.00") +
            "\" MarketDateTime=\"20261216-" +
            (exit && scenario==Scenario::dual_cross ? auto_live_window::format_time(boundary()/1000) + ".000" :
                stamp() + (exit ? ".200" : ".100")) + "\"/>";
    }
    Reply operator()(const std::string& path) {
        if (path == "/GetOpenOrders?user=FIXTURE") {
            if (scenario==Scenario::dual_cross && entries) clock_ms=boundary();
            return {200,true,"<Orders/>"};
        }
        if (path == "/GetOpenPositions?user=FIXTURE") {
            if (!entries || exits) return {200,true,"<Positions/>"};
            return {200,true,std::string("<Trader id=\"FIXTURE\"><Position Symbol=\"UNIT.NQ\" Account=\"ACCT\" Side=\"") +
                (buying ? "Long" : "Short") + "\" Volume=\"" +
                (scenario == Scenario::mismatch ? "11" : size()) + "\"/></Trader>"};
        }
        if (path == "/GetTransactions?user=FIXTURE") {
            require(entries == 1,"fill report must follow the entry");
            ++reports;
            return {200,true,"<Trader name=\"FIXTURE\"><Region id=\"1\">" + execution(false) +
                (exits ? execution(true) : "") + "</Region></Trader>"};
        }
        if (path == "/GetOrderNumber?requestid=R1") return {200,true,"<OrderNumber>O1</OrderNumber>"};
        if (path == "/GetOrderNumber?requestid=R2") return {200,true,"<OrderNumber>O2</OrderNumber>"};
        if (path == "/GetOrderState?ordernumber=O1")
            return {200,true,"<OrderState>" + std::to_string(state) + "</OrderState>"};
        if (path == "/GetOrderState?ordernumber=O2") {
            ++exit_checks;
            return {200,true,"<OrderState>6</OrderState>"};
        }
        require(false,path.c_str());
        return {};
    }
    Reply operator()(const std::string& path, const std::function<bool()>& before_send) {
        if (entries && scenario==Scenario::dual_race) {
            clock_ms=boundary();
            require(before_send && !before_send(),"market exit crossing switch must be blocked, not rebuilt");
            return {0,false,{},true};
        }
        require(before_send && before_send(),"first-byte authorization");
        if (path == "/CancelOrder?type=ordernumber&ordernumber=O1") {
            require(scenario == Scenario::limit && state == 4 && !exits && !cancels,"one exact cancel");
            ++cancels;
            state = 5;
            return {200,true,"<Response><Success>true</Success></Response>"};
        }
        require(!cancels,"no order after fill cap");
        if (!entries) {
            const auto expected = std::string("/ExecuteOrder?symbol=UNIT.NQ&limitprice=20.00000000&ordername=EDGA%20") +
                (buying ? "Buy" : "Sell-%3EShort") + "%20ROUT%20Limit%20DAY&shares=10";
            require(path == expected,path.c_str());
            ++entries;
            return {200,true,"<RequestID>R1</RequestID>"};
        }
        require(!exits && (state == 5 || state == 6) &&
                (scenario == Scenario::full || scenario == Scenario::partial || scenario == Scenario::pending || dual()),
                "no premature, duplicate or unsafe exit");
        const auto& chosen = scenario==Scenario::dual_cross ? plan.later : plan.exit;
        const auto expected = std::string("/ExecuteOrder?symbol=UNIT.NQ&ordername=TEST%20") +
            (buying ? "Sell" : "Buy") + "%20MOCK%20" + chosen.kind + "&shares=" + size() +
            (chosen.limit() ? (buying ? "&limitprice=29.70000000" : "&limitprice=30.30000000") : "");
        require(path == expected,path.c_str());
        ++exits;
        if (scenario==Scenario::dual_lost) return {};
        return {200,true,"<RequestID>R2</RequestID>"};
    }
};

// R64: scripted ET and a synthetic account. No API connection or system clock changes.
constexpr int base_ms=(15*3600+56*60)*1000;
enum class Delay { none, report_prepare, report_reply, status_prepare };
struct PollGateway {
    int now=base_ms+200, reports=0, states=0, covers=0, cancels=0;
    int fill_ms=0, other_delay=0;
    bool independent=false;
    Delay delay=Delay::none;
    bool prepare() const {return true;}
    Reply operator()(const std::string& path,const std::function<bool()>& guard={}) {
        const bool transactions=path=="/GetTransactions?user=FIXTURE";
        const bool status=path=="/GetOrderState?ordernumber=O2";
        if ((transactions && delay==Delay::report_prepare) || (status && delay==Delay::status_prepare)) now+=1000;
        if (guard && !guard()) return {0,false,{},true};
        if (transactions) {
            ++reports;
            if (delay==Delay::report_reply) now+=1000;
            const auto line=[&](const std::string& id) {
                return "<Transaction OrderNumber=\"O"+id+"\" RequestID=\"R"+id+"\" Symbol=\"SIM"+id+
                    ".NQ\" Side=\"T\" Currency=\"USD\" Account=\"TEST\" Shares=\"10\" Position=\"1\" "
                    "OrderState=\"Filled\" Price=\"20\" MarketDateTime=\"20261216-15:56:00."+std::to_string(fill_ms)+"\"/>";
            };
            return {200,true,"<Trader name=\"FIXTURE\"><Region id=\"1\">"+
                (fill_ms ? line("1") : "")+(independent ? line("3") : "")+"</Region></Trader>"};
        }
        if (status) {
            ++states;
            now+=other_delay;
            return {200,true,cancels ? "<OrderState>8</OrderState>" : "<OrderState>3</OrderState>"};
        }
        if (path=="/CancelOrder?type=ordernumber&ordernumber=O2") {
            require(guard && !cancels++,"single cancel of other verified working order");
            return {200,true,"<Response><Success>true</Success></Response>"};
        }
        if (path=="/GetOpenPositions?user=FIXTURE")
            return {200,true,"<Trader id=\"FIXTURE\"><Region id=\"1\"><Position Symbol=\"SIM1.NQ\" "
                "Account=\"TEST\" Side=\"S\" Volume=\"-10\"/></Region></Trader>"};
        if (path=="/GetOpenOrders?user=FIXTURE") return {200,true,"<Orders/>"};
        if (path.find("/ExecuteOrder?symbol=SIM1.NQ&ordername=NSDQ%20Buy%20NSDQ%20LOC%20Regular%20DAY&shares=10&limitprice=")==0) {
            require(guard && !covers++,"single exact cover");
            return {200,true,"<RequestID>R4</RequestID>"};
        }
        if (path=="/GetOrderNumber?requestid=R4") return {200,true,"<OrderNumber>O4</OrderNumber>"};
        if (path=="/GetOrderState?ordernumber=O4") return {200,true,"<OrderState>3</OrderState>"};
        require(false,path.c_str());
        return {};
    }
};

struct PollCase {
    trading_ledger::Ledger ledger;
    trade_audit::Log audit;
    auto_live::Plan plan;
    auto_live::FeedRows feed;
    std::ostringstream out;
    PollGateway gateway;
    day_guard::Monitor monitor;
    explicit PollCase(bool passive=false):monitor(passive) {
        using namespace trading_ledger;
        static int serial=0;
        const auto dir=std::filesystem::temp_directory_path() /
            ("monitor_mock_"+std::to_string(GetCurrentProcessId())+"_"+std::to_string(GetTickCount64())+"_"+std::to_string(++serial));
        std::string error;
        require(std::filesystem::create_directory(dir) && audit.open(dir/"audit") &&
            ledger.open((dir/"ledger").wstring(),day,error)==OpenResult::ready,"private monitor fixture");
        plan.settings.shares=10;
        plan.max_dollars=1000;
        plan.window={57300,57480};
        plan.second_period=true;
        plan.strategy_index=2;
        plan.catalog_templates=true;
        plan.entry_route="EDGA_ROUT";
        plan.buy=auto_live::day_route(plan.entry_route)->buy;
        plan.sell=auto_live::day_route(plan.entry_route)->short_sell;
        plan.filter.market="NASDAQ";
        plan.filter.side="S";
        if (!passive) {
            plan.exit_kind=plan.exit.kind="LOC";
            plan.exit.requested=true;
            plan.exit.cover_class="881";
            plan.exit.buy=auction_exit::kLocRegularBuy;
            plan.exit.cutoff=57480;
            require(auto_live::valid_cover(plan,plan.exit),"cover binding");
        }
        market::Row row{"SIM1.NQ","S","Q",500,20.0,21.0,{}};
        row.market_time="15:56:00.000";
        require(feed.ingest(row,GetTickCount64(),nullptr,base_ms),"cover quote");
    }
    void add(const std::string& id,int state) {
        using namespace trading_ledger;
        const auto symbol="SIM"+id+".NQ", order="O"+id, request="R"+id;
        const auto s=Session::opening;
        std::string error;
        require(ledger.reserve(s,symbol,10,day,error)==ReserveResult::reserved &&
            ledger.remember_reference(s,symbol,false,request,day,error) &&
            ledger.remember_reference(s,symbol,true,order,day,error) &&
            ledger.observe_state(s,symbol,order,day,state,error) &&
            ledger.finish(s,symbol,State::accepted,day,error),"synthetic tracked entry");
        auction_exit::ExecutionTimes times;
        if (plan.exit.enabled()) times={[this]{return gateway.now;},base_ms,-1,{250,250}};
        monitor.add(plan,{"FIXTURE",symbol,"short","10","20",plan.sell},order,request,state,times);
    }
    bool poll(auto_live::Runner& runner,const std::function<day_guard::PollSlot()>& slot={}) {
        return monitor.poll(gateway,[]{return true;},ledger,day,runner,feed,audit,out,slot);
    }
};

void monitor_regressions() {
    for (int stamp:{450,451,800,-1}) {
        PollCase f;
        auto_live::Runner runner(f.plan,"FIXTURE");
        f.add("2",3);
        f.add("1",6);
        f.gateway.other_delay=700;
        f.gateway.fill_ms=stamp<0 ? 200 : stamp;
        if (stamp<0) runner.execution_clock=[] {return -1;};
        const bool ok=stamp==450;
        require(f.poll(runner)==ok && f.gateway.covers==(ok?1:0) && !f.gateway.cancels &&
            f.gateway.states==(ok?1:0) && runner.entries_stopped!=ok,
            "receipt pinned before slow status; inclusive 250 ms only; invalid clock stops");
    }
    {
        PollCase f;
        auto_live::Runner runner(f.plan,"FIXTURE");
        f.add("1",3);
        f.gateway.fill_ms=800;
        require(!f.poll(runner) && runner.entries_stopped &&
            f.out.str().find("fill_time_conflict")!=std::string::npos,
            "reject an impossible fill before a working order becomes terminal");
        f.gateway.now+=700;
        require(!f.poll(runner) && f.gateway.reports==1 && !f.gateway.states &&
            !f.gateway.cancels && !f.gateway.covers,"a later poll cannot erase a time conflict");
    }
    {
        PollCase f;
        auto_live::Runner runner(f.plan,"FIXTURE");
        runner.execution_clock=[&]{return f.gateway.now;};
        auto cover=f.plan;
        f.plan.exit={};
        f.plan.exit_kind.clear();
        f.add("2",3); // Manual leg: no first-byte stamp.
        f.plan=cover;
        f.add("1",6);
        f.gateway.fill_ms=200;
        require(f.poll(runner) && f.gateway.covers==1 && !f.gateway.cancels &&
            !f.monitor.conflict_reason(),"manual ticket does not invalidate another leg's verified clock");
    }
    for (int state:{5,8}) for (int cap:{10,11}) for (bool extra:{false,true}) {
        PollCase f;
        f.plan.fill_shares=cap;
        auto_live::Runner runner(f.plan,"FIXTURE");
        f.add("1",state);
        if (state==8) require(f.poll(runner) && !f.monitor.active(),"cancelled with zero fills");
        f.add("2",3);
        if (extra) f.add("3",6);
        f.gateway.fill_ms=200;
        f.gateway.independent=extra;
        const bool cancel=extra && cap==10;
        require(!f.poll(runner) && runner.entries_stopped && f.monitor.hit==cancel &&
            f.monitor.conflict_reason() && std::string_view(f.monitor.conflict_reason())=="state_fill_conflict" &&
            f.out.str().find("POSITION REVIEW:")!=std::string::npos &&
            !f.poll(runner) && f.gateway.cancels==(cancel?1:0) && !f.gateway.covers,
            "state conflict stops; only independent fills can require a single cancel");
    }
    for (bool tail:{false,true}) for (auto delay:{Delay::none,Delay::report_prepare,Delay::report_reply,Delay::status_prepare}) {
        PollCase f(true);
        auto_live::Runner runner(f.plan,"FIXTURE");
        f.add("2",3);
        f.gateway.delay=delay;
        const auto slot=[&] {
            const int elapsed=(f.gateway.now-base_ms)/1000;
            return day_guard::passive_poll_slot(tail ? -300 : 121-elapsed,tail,119+elapsed)
                ? day_guard::PollSlot::open : day_guard::PollSlot::closed;
        };
        require(f.poll(runner,slot) && f.monitor.active() && !f.monitor.left_for_review() &&
            f.gateway.reports==(delay!=Delay::report_prepare?1:0) && f.gateway.states==(delay==Delay::none?1:0) &&
            !f.gateway.cancels && !f.gateway.covers,"no new read after gap/tail deadline, including prepare");
    }
    std::puts("R64 MONITOR: 22/22 PASSED (receipt, independent caps, passive first-byte slots)");
}
} // namespace

int main() {
    monitor_regressions();
    const int count = run_matrix<Gateway>(0);
    std::printf("DAY GUARD PASSED (%d mock runs; no network)\n",count);
}
