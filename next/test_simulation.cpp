#include "simulation.h"
#include <cstdio>

static int failures = 0;
static void check(bool result, const char* message) {
    if (!result) { std::printf("FAIL: %s\n", message); ++failures; }
}

static market::Row row(const char* record) {
    market::Row result;
    std::string error;
    check(market::parse(record, result, error), "test record parses");
    return result;
}

int main() {
    const auto rejected = row("Symbol=REJ.NQ,Side=B,Volume=400,Mmid=Q,AuctionPrice=10");
    const auto buy = row("Symbol=AAA.NQ,Side=B,Volume=300,Mmid=Q,AuctionPrice=10");
    const auto sell = row("Symbol=BBB.NQ,Side=S,Volume=200,Mmid=Q,AuctionPrice=10");
    const auto missing = row("Symbol=CCC.NQ,Side=B,Volume=100,Mmid=Q");
    std::vector<market::Row> rows{rejected, buy, sell, missing};
    simulation::Settings settings;
    settings.opening_cap = 1;
    settings.closing_cap = 2;
    settings.cushion_pct = 2;
    settings.cushion_abs = 0.5;
    const auto strategy_exit = simulation::preview_exit_limits(10, settings, std::nullopt);
    const auto aggressive_exit = simulation::preview_exit_limits(10, settings, 10);
    const auto smaller_offset = simulation::preview_exit_limits(10, settings, 1);
    check(strategy_exit && strategy_exit->sell_long == 9.5 && strategy_exit->buy_to_cover == 10.5,
          "strategy exit uses the cushion in the opposite directions");
    check(aggressive_exit && aggressive_exit->sell_long == 9 && aggressive_exit->buy_to_cover == 11,
          "aggressive exit lowers the sell limit and raises the buy limit");
    check(smaller_offset && smaller_offset->sell_long == 9.5 && smaller_offset->buy_to_cover == 10.5,
          "aggressive percentage cannot narrow the existing price cushion");
    check(!simulation::preview_exit_limits(0, settings, 10) &&
          !simulation::preview_exit_limits(10, settings, 0) &&
          !simulation::preview_exit_limits(10, settings, 100), "invalid preview inputs are rejected");
    market::Filter filter;
    simulation::Engine engine;
    simulation::RunReport report;
    std::string error;
    check(engine.run(rows,filter,simulation::Session::opening,settings,0,report,error) &&
          engine.attempts(simulation::Session::opening)==1 && report.rejected==1 &&
          report.accepted==0 && report.cap_reached && engine.orders().size()==1,
          "one rejected entry exhausts a one-attempt cap");
    engine.reset();
    settings.opening_cap=2;
    check(engine.run(rows, filter, simulation::Session::opening, settings, 0, report, error), "opening simulation");
    check(engine.orders().size() == 2 &&
          engine.orders()[0].status == simulation::Status::rejected &&
          engine.orders()[1].symbol == "AAA.NQ" &&
          engine.orders()[1].price == 10.2 &&
          engine.accepted(simulation::Session::opening) == 1 &&
          report.accepted == 1 && report.rejected == 1 && report.cap_reached,
          "rejection consumes one of two attempts and buy cushion uses stricter value");
    check(engine.run(rows, filter, simulation::Session::opening, settings, 0, report, error) &&
          engine.orders().size() == 2 && report.cap_reached, "repeated execution respects cap and session dedup");
    check(engine.run(rows, filter, simulation::Session::closing, settings, 0, report, error) &&
          report.already_attempted==2 && engine.accepted(simulation::Session::closing) == 1 &&
          engine.orders().back().symbol == "BBB.NQ" && engine.orders().back().price == 9.8,
          "independent closing cap without reusing rejected or accepted opening claims");
    market::Filter rank_only;
    rank_only.top_n = 1;
    engine.cancel_filtered(rows, rank_only, 0);
    check(engine.orders()[1].status == simulation::Status::accepted,
          "leaving top N alone does not cancel");
    market::Filter no_buys;
    no_buys.side = "S";
    engine.cancel_filtered(rows, no_buys, 0);
    check(engine.orders()[1].status == simulation::Status::cancelled &&
          engine.accepted(simulation::Session::opening) == 1,
          "filter exclusion cancels but does not restore attempt cap");
    engine.flatten(simulation::Session::closing);
    check(engine.orders().back().status == simulation::Status::flattened, "session flatten simulation");
    {
        using simulation::CushionRule;
        double limit=0;
        auto cheap=buy;
        cheap.auction=0.47;
        auto fixed=settings;
        fixed.cushion_abs=0.20;
        fixed.cushion_pct=0;
        check(!simulation::price_for(cheap,fixed,limit,CushionRule::live_entry,20),"fixed-only premium blocked");
        check(simulation::price_for(cheap,fixed,limit,CushionRule::live_entry) && limit==0.67,"no implicit cap");
        fixed.cushion_pct=2;
        check(!simulation::price_for(cheap,fixed,limit,CushionRule::live_entry,2),"rounded buy exceeds cap");
        check(simulation::price_for(cheap,fixed,limit,CushionRule::live_entry,2.13) && limit==0.48,"nearer buy in cap");
        cheap.side="S";
        check(!simulation::price_for(cheap,fixed,limit,CushionRule::live_entry,2),"rounded short exceeds cap");
        check(simulation::price_for(cheap,fixed,limit,CushionRule::live_entry,2.13) && limit==0.46,"nearer short in cap");
        for (const auto& q:{buy,sell}) {
            check(simulation::price_for(q,settings,limit,CushionRule::live_entry,2),"exact percentage allowed");
            check(!simulation::price_for(q,settings,limit,CushionRule::live_entry,1.99999999),"strict decimal cap");
        }
    }
    settings.shares = 0;
    check(!engine.run(rows, filter, simulation::Session::closing, settings, 0, report, error),
          "invalid shares rejected");
    settings.shares = 100;
    settings.cushion_pct = 200;
    settings.cushion_abs = 0.1;
    double price = 0;
    check(!simulation::valid_settings(settings,error) && !simulation::price_for(sell,settings,price),
        "oversized percentage cannot become a penny sell");
    settings.cushion_pct = 100;
    check(!simulation::valid_settings(settings,error) && !simulation::price_for(buy,settings,price) &&
        !simulation::preview_exit_limits(10,settings,1), "100 percent rejected on both legs");
    settings.cushion_pct = 1;
    for (double fixed : {10.0,11.0}) {
        settings.cushion_abs = fixed;
        check(!simulation::price_for(sell, settings, price) && !simulation::price_for(buy, settings, price) &&
            !simulation::preview_exit_limits(10,settings,{}), "fixed cushion at or beyond reference");
    }
    settings.cushion_abs = 9.999;
    check(!simulation::price_for(sell,settings,price) && !simulation::price_for(buy,settings,price),
        "rounding to zero or double rejected");
    settings.cushion_abs = 9.99;
    check(simulation::price_for(sell,settings,price) && price == 0.01, "legitimate exact cent preserved");
    check(!simulation::price_for(missing, settings, price), "missing auction price cannot order");
    engine.reset();
    check(engine.orders().empty() && engine.accepted(simulation::Session::opening) == 0,
          "simulation reset");
    settings.cushion_pct = 0;
    settings.cushion_abs = 0;
    settings.opening_cap = 3;
    auto tiny = buy;
    tiny.auction = 0.005;
    check(!simulation::price_for(tiny,settings,price) &&
          !simulation::preview_exit_limits(0.005,settings,std::nullopt), "zero cushion rejects sub-penny limits");
    tiny.auction = 0.01;
    check(simulation::price_for(tiny,settings,price) && price == 0.01 &&
          simulation::preview_exit_limits(price,settings,std::nullopt), "one cent is valid with zero cushion");
    check(engine.run({missing}, filter, simulation::Session::opening, settings, 0, report, error) &&
          report.invalid_quote == 1 && report.accepted == 0,
          "missing auction price is reported");
    const auto zero=row("Symbol=ZERO.NQ,Side=B,Volume=0,Mmid=Q,AuctionPrice=1");
    const auto extra=row("Symbol=SMALL.NQ,Side=B,Volume=10,Mmid=Q,AuctionPrice=1.000000001");
    const auto wrong=row("Symbol=WRONG.NY,Side=B,Volume=10,Mmid=Q,AuctionPrice=1");
    check(engine.run({zero,extra,wrong},filter,simulation::Session::opening,settings,0,report,error) &&
          report.invalid_quote==3 && engine.attempts(simulation::Session::opening)==0,
          "zero volume, wire precision loss and listing mismatch never claim or spend");
    check(engine.run({rejected, buy}, filter, simulation::Session::opening, settings, 0, report, error) &&
          report.rejected == 1 && report.accepted == 1,
          "rejection and accepted simulation outcomes are reported");
    check(engine.run({rejected, buy}, filter, simulation::Session::opening, settings, 1, report, error) &&
          report.already_attempted == 2 && report.accepted == 0,
          "rejected and accepted symbols are not retried across strategies");
    check(engine.run({sell}, filter, simulation::Session::opening, settings, 1, report, error) &&
          report.accepted == 1 && engine.accepted(simulation::Session::opening) == 2 &&
          engine.orders().back().strategy == 1, "different strategies share the opening cap");
    market::Filter exclude_all;
    exclude_all.symbol = "NO_MATCH";
    engine.cancel_filtered({rejected, buy, sell}, exclude_all, 0);
    check(engine.orders()[1].status == simulation::Status::cancelled &&
          engine.orders().back().status == simulation::Status::accepted,
          "filter exclusion only cancels orders from its own strategy");
    check(engine.run({missing},filter,simulation::Session::opening,settings,1,report,error) &&
          report.cap_reached && engine.attempts(simulation::Session::opening)==3,
          "cancel does not release attempts");
    engine.reset();
    check(engine.run({buy},filter,simulation::Session::closing,settings,1,report,error) &&
          report.accepted==1 && engine.attempts(simulation::Session::opening)==0,
          "explicit scratch reset starts a new simulated day");
    std::printf("%s\n", failures ? "SIMULATION TESTS FAILED" : "SIMULATION TESTS PASSED");
    return failures ? 1 : 0;
}
