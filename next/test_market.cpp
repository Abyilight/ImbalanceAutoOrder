#include "market.h"
#include <cstdio>

static int failures = 0;
static void check(bool result, const char* message) {
    if (!result) { std::printf("FAIL: %s\n", message); ++failures; }
}

static void display_symbol_checks() {
    using market::ParseMode;
    market::WireStats stats;
    market::Row row;
    std::string error;
    const std::string lead = "Message=Imbalance,Side=B,Volume=5,MarketTime=08:01:23.456,Symbol=";
    for (const auto* sample : {"TEST+.NY,Source=NYSE", "TEST+.AM,Source=NYSE,Mmid=N",
                               "TEST+1.AM,Source=AMEX", "TEST+A.NQ,Source=NSDQ", "TEST+.NY,Mmid=N",
                               "TEST+.AM,Mmid=A", "TEST+.NQ,Mmid=Q"}) {
        const auto line = lead + sample;
        const auto symbol = std::string(sample).substr(0,std::string_view(sample).find(','));
        check(market::display_only_symbol(symbol) && !market::valid_symbol(symbol) &&
              market::parse(line,row,error,ParseMode::board,&stats) &&
              row.symbol == symbol && row.size == 5 && row.market_time == "08:01:23.456",
              "board keeps literal plus with an explicit matching venue");
        std::string filter;
        size_t bad_line = 0;
        check(!market::normalize_symbol_filter(symbol,filter,bad_line) && bad_line==1,
              "display syntax cannot enter the saved strategy symbol grammar");
        for (const auto mode : {ParseMode::realtime, ParseMode::offline_audit, ParseMode::standard}) {
            market::Row rejected;
            check(!market::parse(line,rejected,error,mode,&stats) && rejected.symbol.empty() &&
                  error==market::kDisplayOnlySymbol, "plus is never accepted outside the board");
        }
    }
    check(stats.plus_display==7 && stats.plus_rejected==21 && !stats.invalid_symbol,
          "separate plus display and non-board rejection counts");
    for (const auto* bad : {"+", "+.NY", "+X.NY", "X++.NY", "X+Y+.NY", "X+ Y.NY", "X+/.NY",
                            "X+&p=1.NY", "X%2B.NY", "x+.NY", "X+.NY+", "X+.NY.NY", "X+.XX"})
        check(!market::display_only_symbol(bad) && !market::parse(lead+bad+",Source=NYSE",row,error,ParseMode::board),
              "reject malformed or encoded plus identifiers");
    check(market::display_only_symbol(std::string(60,'Z')+"+.NY") &&
          !market::display_only_symbol(std::string(61,'Z')+"+.NY"), "plus identifier has the same wire length bound");
    for (const auto* bad : {"X+.NY", "X+.NY,Mmid=Q", "X+.NY,Source=ARCA", "X+.NY,Source=NYSE,Mmid=Q",
                            "X+.NY,Source=NYSE,Symbol=Y.NY", "X+.AM,Mmid=N", "X+.AM,Source=NYSE,Mmid=A",
                            "X+.NQ,Source=NYSE","X+.AM,Source=NSDQ"})
        check(!market::parse(lead+bad,row,error,ParseMode::board),
              "no unverified, ambiguous or conflicting plus listings");
    check(!market::parse("Symbol=X+.AM,Side=B,Volume=1,Source=NYSE,Mmid=N",row,error,ParseMode::board),
          "NYSE on a plus AM listing requires a tagged imbalance");
    const std::string bad_lead="Message=Imbalance,Source=NYSE,";
    for (const auto* bad : {"Symbol=BAD++.NY,Side=B,Volume=2", "Symbol=X+.NY,Side=X,Volume=1",
                            "Symbol=X+.NY,Side=S,Volume=-1", "Symbol=X+.NY,Side=B,Volume=1,PairedVolume=oops",
                            "Symbol=X+.NY,Side=B,Volume=1,AuctionPrice=nan",
                            "Symbol=X+.NY,Side=S,Volume=1,ContinuousPrice=-1"})
        check(!market::parse(bad_lead+bad,row,error,ParseMode::board,&stats),
              "board-only symbols do not bypass field checks");
    check(stats.invalid_symbol==1 && stats.invalid_side==1 && stats.invalid_volume==2 &&
          stats.invalid_price==2 && stats.plus_display==7 && stats.plus_rejected==21,
          "malformed input has a specific diagnostic and never counts as displayed");
    check(!market::parse(lead+"X+.AM,Source=ARCA",row,error,ParseMode::board,&stats) &&
          !market::parse(lead+"X.NQ,Source=ARCA",row,error,ParseMode::realtime,&stats) &&
          !market::parse(lead+"X.NY,Source=UNKNOWN",row,error,ParseMode::realtime,&stats) &&
          stats.arca==2 && stats.unknown_source==3 && stats.unknown_am==1 && stats.unknown_nq==1,
          "ARCA counted as unsupported, never as the primary listing");
}

int main() {
    display_symbol_checks();
    market::Row row;
    std::string error;
    const std::string text = "LocalTime=15:57:15.113,MarketTime=15:57:15.072,"
        "Side=S,Type=O,Status=,Symbol=LKQ.NQ,Price=32.875,Volume=3578,"
        "Mmid=Q,AuctionPrice=32.84,ContinuousPrice=32.86,PairedVolume=67428";
    check(market::parse(text, row, error), "official example parses");
    check(row.symbol == "LKQ.NQ" && row.side == "S" && row.size == 3578 &&
          row.auction && *row.auction == 32.84 && row.continuous &&
          *row.continuous == 32.86 && row.paired && *row.paired == 67428 &&
          market::market_name(row) == "NASDAQ", "official field mapping");
    const std::string native = "LocalTime=09:33:15.989,Message=Imbalance,MarketTime=09:33:15.267,"
        "Side=B,Type=O,Status=A,Symbol=MASK.NY,Price=0,Volume=166,Source=NYSE,"
        "AuctionPrice=32.195000,ContinuousPrice=33.500000,PairedVolume=4,MktOrdVolume=0,MktOrdSide=0,"
        "NearIndicativeClosingPx=0,FarIndicativeClosingPx=0,PxVariation=0";
    for (auto mode : {market::ParseMode::realtime,market::ParseMode::offline_audit}) {
        check(market::parse(native,row,error,mode) && row.mmid=="N" && row.symbol=="MASK.NY" &&
              row.size==166 && row.auction==32.195 && row.continuous==33.5 && row.paired==4 &&
              row.market_time=="09:33:15.267" && row.auction_status=="A", "masked NYSE packet");
        check(market::parse(native+",Mmid=N",row,error,mode), "consistent Source and Mmid");
        for (const auto* extra : {",Mmid=Q",",Mmid=",",Source=NYSE",",Message=STATUS"})
            check(!market::parse(native+extra,row,error,mode), "conflicting or duplicate identities");
        const std::string nq = "Symbol=T.NQ,Side=S,Volume=9,";
        check(market::parse(nq+"Message=IMBALANCE,Source=NSDQ",row,error,mode) && row.mmid=="Q",
              "NSDQ with explicit tag and matching listing");
        check(market::parse(nq+"Message=Imbalance,Mmid=Q",row,error,mode) && row.mmid=="Q",
              "mixed case on legacy venue");
        for (const auto* fields : {"Source=NASDAQ","Message=Imbalance,Source=NYSE",
            "Message=Imbalance,Source=UNKNOWN","Message=TRADE,Source=NASDAQ",
            "Message=Imbalance,Source=,Mmid=Q","Message=imbalance,Source=NASDAQ"})
            check(!market::parse(nq+fields,row,error,mode), "no guessing a missing or inconsistent identity");
    }
    check(!market::parse(native+",source=NASDAQ",row,error,market::ParseMode::realtime),
          "mis-cased venue key cannot hide a conflict");
    check(market::parse("Symbol=BRK/A.NY,Side=B,Volume=10,Mmid=N,AuctionPrice=500", row, error) &&
          row.symbol == "BRK/A.NY", "PPro8 class-share symbol containing slash");
    check(!market::parse("Symbol=A.NQ,Side=B,Volume=2,Volume=3", row, error),
          "duplicate fields rejected");
    check(!market::parse("Symbol=A.NQ,Side=B,Volume=12bad", row, error),
          "invalid volume rejected");
    check(!market::parse("Symbol=A.NQ,Side=B,Volume=9007199254740992", row, error),
          "volume exceeding exact ranking precision rejected");
    check(!market::parse("Symbol=A.NQ,Side=B,Volume=2,AuctionPrice=NaN", row, error),
          "non-finite price rejected");
    check(market::parse("Symbol=A.NQ,Side=B,Volume=2,Mmid=Q", row, error),
          "missing optional values are accepted as unavailable");
    market::Filter filter;
    filter.auction.min = 1.0;
    check(!market::matches(row, filter), "missing filtered price cannot pass");
    filter.auction.min.reset();
    market::Row a, b, c;
    check(market::parse("Symbol=A.NQ,Side=B,Volume=100,Mmid=Q,AuctionPrice=4", a, error), "parse A");
    check(market::parse("Symbol=B.NY,Side=S,Volume=200,Mmid=N,AuctionPrice=3", b, error), "parse B");
    check(market::parse("Symbol=C.NQ,Side=B,Volume=200,Mmid=Q", c, error), "parse C");
    filter.top_n = 2;
    auto selected = market::select({a, c, b}, filter);
    check(selected.size() == 2 && selected[0].symbol == "B.NY" &&
          selected[1].symbol == "C.NQ", "top N with deterministic ties");
    filter.market = "NASDAQ";
    filter.side = "B";
    filter.size.min = 150;
    selected = market::select({a, b, c}, filter);
    check(selected.size() == 1 && selected[0].symbol == "C.NQ", "combined filters before ranking");
    market::Row unknown;
    check(market::parse("Symbol=D.XX,Side=B,Volume=500,Mmid=X", unknown, error), "parse unknown market");
    market::Row amex, listing;
    check(market::parse("Symbol=E.AM,Side=B,Volume=500,Mmid=A", amex, error) &&
          market::parse("Message=Imbalance,Symbol=F.AM,Side=B,Volume=600,Source=NYSE", listing, error) &&
          market::market_name(amex) == "AMEX" && market::market_name(listing) == "AMEX" &&
          market::primary_listing(amex.symbol,amex.mmid) && !market::primary_listing(listing.symbol,listing.mmid),
          "plain N on an AM listing is display-only; A requires an AM listing");
    const std::string am = "Symbol=TEST.AM,Side=S,Volume=42,";
    const auto live = market::ParseMode::realtime;
    market::WireStats wire;
    for (const auto* identity : {"Message=Imbalance,Source=NYSE","Message=IMBALANCE,Source=NYSE,Mmid=N",
                                "Message=Imbalance,Source=AMEX","Mmid=A"}) {
        check(market::parse(am+identity,row,error,live,&wire) && row.mmid=="A" &&
              market::primary_listing(row.symbol,row.mmid) && market::market_name(row)=="AMEX",
              "explicit AMEX listing and publisher are normalized before dispatch");
        filter = market::Filter{};
        filter.market = "NYSE";
        check(!market::matches(row,filter),"AMEX cannot be selected as NYSE");
    }
    check(wire.nyse==2 && wire.nyse_am==2 && wire.amex==1 && !wire.conflicts,
          "AMEX diagnostics retain the publisher");
    for (const auto* identity : {"", "Mmid=N", "Mmid=Q", "Message=Imbalance,Mmid=N",
                                "Source=NYSE", "Source=NYSE,Mmid=N", "Message=TRADE,Source=NYSE",
                                "Message=Imbalance,Source=NYSE,Mmid=A", "Message=Imbalance,Source=NYSE,Mmid=Q",
                                "Message=Imbalance,Source=AMEX,Mmid=N", "Message=Imbalance,Source=NSDQ",
                                "Message=Imbalance,Source=NYSE,Source=AMEX","Message=Imbalance,source=NYSE"})
        check(!market::parse(am+identity,row,error,live,&wire),"unverified or conflicting AMEX identity");
    check(!market::parse(am+"Message=Imbalance,Source=ARCA",row,error,live,&wire) &&
          wire.unknown_source==1 && wire.unknown_am==1 && !wire.unknown_ny && !wire.unknown_nq &&
          std::string_view(wire.last_unknown)=="ARCA","unknown trading source stays blocked and counted");
    check(!market::parse("Message=Imbalance,Symbol=TEST.NY,Source=AMEX,Side=B,Volume=2",row,error,live) &&
          !market::parse("Symbol=TEST.NQ,Mmid=A,Side=B,Volume=2",row,error,live) &&
          !market::parse("Symbol=.AM,Mmid=A,Side=B,Volume=2",row,error,live),
          "AMEX venue requires nonempty AM listing");
    check(market::parse(am+"Message=Imbalance,Source=NYSE",row,error,market::ParseMode::board) &&
          row.mmid=="N" && market::market_name(row)=="AMEX","standalone board keeps raw NYSE publisher");
    filter = market::Filter{};
    selected = market::select({a, unknown, amex, listing}, filter);
    check(selected.size() == 1 && selected[0].symbol == "A.NQ", "unknown market excluded by default");
    filter.market = "UNKNOWN";
    selected = market::select({a, unknown}, filter);
    check(selected.size() == 1 && selected[0].symbol == "D.XX", "unknown market is explicitly viewable");
    for (unsigned mask = 1; mask <= 15; ++mask) {
        filter.market = market::selection_name(mask);
        check(market::selection_mask(filter.market) == mask &&
              market::matches(a, filter) == ((mask & 1u) != 0) &&
              market::matches(b, filter) == ((mask & 2u) != 0) &&
              market::matches(unknown, filter) == ((mask & 4u) != 0) &&
              market::matches(amex, filter) == ((mask & 8u) != 0) &&
              market::matches(listing, filter) == ((mask & 8u) != 0) &&
              market::live_selection(filter.market) == ((mask & market::kUnknown) == 0),
              "each checked venue contributes independently");
    }
    filter.market = "NASDAQ+NYSE";
    filter.top_n = 1;
    selected = market::select({a, b, unknown}, filter);
    check(selected.size() == 1 && selected[0].symbol == "B.NY", "both markets share one Top N");
    filter.market = "NASDAQ+NYSE+AMEX";
    selected = market::select({a,b,amex,listing}, filter);
    check(selected.size() == 1 && selected[0].symbol == "F.AM", "one Top N including AMEX");
    filter.market = "NASDAQ+NYS";
    check(market::select({a, b, unknown}, filter).empty(), "malformed combinations match nothing");
    for (const auto* invalid : {"", "NASDAQ+NYS", "AMEX+NYSE", "AMEX+AMEX", "UNKNOWN", "NASDAQ+AMEX+UNKNOWN"})
        check(!market::live_selection(invalid),"no implicit, unsupported or malformed live market");
    filter = market::Filter{};
    filter.sort = market::Sort::auction;
    filter.descending = false;
    selected = market::select({c, a, b}, filter);
    check(selected.size() == 3 && selected[0].symbol == "B.NY" &&
          selected[1].symbol == "A.NQ" && selected[2].symbol == "C.NQ",
          "missing sort values remain last");
    std::printf("%s\n", failures ? "TESTS FAILED" : "TESTS PASSED");
    return failures ? 1 : 0;
}
