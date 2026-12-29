// Adapted from Claude's Axiom reply fixtures. Invented data only.
// Exercise identical production Runner / Monitor checks with and without delays.
#include "test_day_guard_scenarios.h"

namespace {
Reply wrap(const std::string& c) { return {200,true,"<Response><Success>true</Success><Content>" + c + "</Content><Errors></Errors></Response>"}; }
Reply not_yet(const std::string& r) { return {400,true,"<Response><Success>false</Success><Content></Content><Errors><Error>Invalid value for parameter requestid: " + r + ", order number was not found</Error></Errors></Response>"}; }
Reply state_reply(int n) {
    static const char* names[] = {"","Holding","Pending","Accepted","Part Filled","Part Cancelled","Multi Filled","Filled","Cancelled","Rejected","Junked"};
    return wrap("<OrderState state=\"" + std::to_string(n) + "\" description=\"" + names[n] + "\" fillCount=\"" + (n==4||n==5||n==7?"1":n==6?"2":"0") + "\" />");
}

struct Gateway {
    static constexpr const char* user = "TRADER";
    static constexpr const char* number = "TRADER__00000001M17E4C0100000";
    static constexpr const char* request = "7000001";
    const auto_live::Plan& plan;
    bool buying;
    Scenario scenario;
    int clock_ms, delay;
    int entries = 0, exits = 0, cancels = 0, exit_checks = 0;
    int state = 3;
    int reports = 0;
    int asked1 = 0, asked2 = 0, pend1 = 0, pend2 = 0;

    bool prepare() const { return true; }
    bool dual() const { return scenario>=Scenario::dual_before; }
    int boundary() const { return (plan.opening ? 34080 : 57300)*1000; }
    std::string stamp() const {
        if (dual()) return plan.opening ? "09:27:59" : "15:54:59";
        if (!plan.exit.cover_class.empty()) return "15:56:00";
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
        return std::string("<Transaction Message=\"OrderStatus\" MarketDateTime=\"20261216-") +
            (exit && scenario==Scenario::dual_cross ? auto_live_window::format_time(boundary()/1000) + ".000" :
                stamp() + (exit ? ".200" : ".100")) +
            "\" Currency=\"1\" Symbol=\"UNIT.NQ\" Gateway=\"4\" Side=\"" + side + "\" OrderNumber=\"" + (exit ? "TRADER__00000002M17E4C0100000" : "TRADER__00000001M17E4C0100000") +
            "\" Price=\"" + (exit ? "30.000000" : "20.000000") + "\" Shares=\"" + size() + "\" Position=\"" + id +
            "\" OrderState=\"" + status + "\" CurrencyChargeGway=\"1\" ChargeGway=\"0.01\" OrderFlags=\"9\" CurrencyCharge=\"1\""
            " Account=\"1TESTACCOUNT__USD1\" InfoCode=\"255\" InfoText=\"LiqFlags eq ^Tag9882 eq 6^Tag31 eq 20^Tag150 eq 2\" />";
    }
    Reply operator()(const std::string& path) {
        if (path == "/GetOpenOrders?user=TRADER") {
            if (scenario==Scenario::dual_cross && entries) clock_ms=boundary();
            if (entries && scenario==Scenario::working) return wrap("<Orders><Order symbol=\"UNIT.NQ\"/></Orders>");
            return wrap("<Orders></Orders>");
        }
        if (path == "/GetOpenPositions?user=TRADER") {
            if (entries && scenario==Scenario::missing_position) return {};
            if ((!entries && scenario!=Scenario::preexisting) || exits || scenario==Scenario::flat_position)
                return wrap("<Trader id=\"TRADER\"><Region id=\"1\"></Region><Region id=\"2\"></Region></Trader>");
            const bool positive=buying || scenario==Scenario::long_position;
            const auto account=scenario==Scenario::wrong_account ? "OTHER__USD1" : "1TESTACCOUNT__USD1";
            return wrap(std::string("<Trader id=\"TRADER\"><Region id=\"1\"><Position Symbol=\"UNIT.NQ\" AssetClass=\"1\" Volume=\"") +
                (positive ? "" : "-") + (scenario == Scenario::mismatch ? "11" : size()) + "\" Side=\"" + (positive ? "B" : "S") +
                "\" Account=\"" + account + "\" AveragePrice=\"20.00\" /></Region><Region id=\"2\"></Region></Trader>");
        }
        if (path == "/GetTransactions?user=TRADER") {
            require(entries == 1,"fill report must follow the entry");
            ++reports;
            return wrap("<Trader name=\"TRADER\"><Region id=\"1\" name=\"NCSA\" >" + execution(false) +
                (exits ? execution(true) : "") + "</Region></Trader>");
        }
        if (path == "/GetOrderNumber?requestid=7000001") return ++asked1 <= delay ? not_yet("7000001") : wrap("TRADER__00000001M17E4C0100000");
        if (path == "/GetOrderNumber?requestid=7000002") return ++asked2 <= delay ? not_yet("7000002") : wrap("TRADER__00000002M17E4C0100000");
        if (path == "/GetOrderState?ordernumber=TRADER__00000001M17E4C0100000") return state_reply(++pend1 <= delay ? 2 : state);
        if (path == "/GetOrderState?ordernumber=TRADER__00000002M17E4C0100000") {
            if (++pend2 <= delay) return state_reply(2);
            ++exit_checks;
            return state_reply(scenario==Scenario::cover_rejected ? 9 : 6);
        }
        require(false,path.c_str());
        return {};
    }
    Reply operator()(const std::string& path, const std::function<bool()>& before_send) {
        if (entries && (scenario==Scenario::dual_race || scenario==Scenario::cover_race)) {
            clock_ms=dual() ? boundary() : plan.exit.cutoff*1000;
            require(before_send && !before_send(),"exit crossing cutoff must be blocked, not rebuilt");
            return {0,false,{},true};
        }
        require(before_send && before_send(),"first-byte authorization");
        if (path == "/CancelOrder?type=ordernumber&ordernumber=TRADER__00000001M17E4C0100000") {
            require(scenario == Scenario::limit && state == 4 && !exits && !cancels,"one exact cancel");
            ++cancels;
            state = 5;
            return wrap("");
        }
        require(!cancels,"no order after fill cap");
        const auto& cover=plan.exit.cover_class;
        if (!entries) {
            const auto expected = std::string("/ExecuteOrder?symbol=UNIT.NQ&limitprice=") +
                (cover.empty() ? "20.00000000" : "19.80000000") + "&ordername=EDGA%20" +
                (buying ? "Buy" : "Sell-%3EShort") + "%20ROUT%20Limit%20" + plan.entry_type + "&shares=10";
            require(path == expected,path.c_str());
            ++entries;
            return wrap("7000001");
        }
        require(!exits && (state == 5 || state == 6) &&
                (scenario == Scenario::full || scenario == Scenario::partial || scenario == Scenario::pending ||
                 scenario == Scenario::cover_lost || scenario == Scenario::cover_rejected || dual()),
                "no premature, duplicate or unsafe exit");
        const auto& chosen = scenario==Scenario::dual_cross ? plan.later : plan.exit;
        const auto name = cover.empty() ? std::string("TEST%20") + (buying ? "Sell" : "Buy") + "%20MOCK%20" + chosen.kind :
            std::string("NSDQ%20Buy%20NSDQ%20LOC%20") + (cover=="880" ? "ImbalanceOnly" : "Regular") + "%20DAY";
        const auto expected = "/ExecuteOrder?symbol=UNIT.NQ&ordername=" + name + "&shares=" + size() +
            (chosen.limit() ? (buying ? "&limitprice=29.70000000" : "&limitprice=30.30000000") : "");
        require(path == expected,path.c_str());
        ++exits;
        if (scenario==Scenario::dual_lost || scenario==Scenario::cover_lost) return {};
        return wrap("7000002");
    }
};

int run_cover_matrix() {
    const auto root=std::filesystem::temp_directory_path() /
        ("loc_cover_mock_" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(GetTickCount64()));
    require(std::filesystem::create_directory(root),"isolated cover-only fixtures");
    int count=0;
    for (const auto* id : {"880","881"}) {
        const auto test=[&](Scenario scenario,bool ioc=false,bool buying=false) {
            run<Gateway>(root/std::to_string(++count),"LOC",buying,scenario,0,id,ioc);
        };
        for (bool ioc : {false,true}) {
            test(Scenario::full,ioc);
            test(Scenario::partial,ioc);
            test(Scenario::full,ioc,true); // The S-only plan must never open a long.
        }
        for (auto scenario : {Scenario::pending,Scenario::preexisting,Scenario::long_position,Scenario::flat_position,
                              Scenario::missing_position,Scenario::wrong_account,Scenario::working,Scenario::mismatch,
                              Scenario::changed_ticket,Scenario::changed_class,
                              Scenario::stale,Scenario::cutoff,Scenario::cover_race,Scenario::share_limit,
                              Scenario::cover_lost,Scenario::cover_rejected})
            test(scenario);
    }
    return count;
}

} // namespace

int main() {
    const int covers=run_cover_matrix();
    std::printf("NASDAQ LOC COVER ONLY: PASSED (%d mock runs; no network)\n",covers);
    int count = 0;
    for (int retries : {0,3}) count += run_matrix<Gateway>(retries);
    std::printf("DAY GUARD, REAL REPLY FORMAT: PASSED (%d mock runs; no network)\n",count);
}
