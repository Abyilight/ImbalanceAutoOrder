// In-memory fixtures only. No PPro8, account, socket or ledger.
#include "auction_exit.h"
#include <cstdio>

namespace {
using order_acceptance::Reply;
int failures = 0, checks = 0;

void check(bool condition, const std::string& detail) {
    ++checks;
    if (!condition) {
        ++failures;
        std::printf("FAIL: %s\n",detail.c_str());
    }
}

std::string envelope(const std::string& body) {
    return "<Response><Success>true</Success><Content>" + body + "</Content><Errors></Errors></Response>";
}
std::string trader(const std::string& body) {
    return "<Trader id=\"TRADER\">" + body + "</Trader>";
}
std::string region(const std::string& rows, const std::string& id = "1") {
    return "<Region id=\"" + id + "\">" + rows + "</Region>";
}
std::string row(const std::string& side, const std::string& qty, const std::string& symbol = "UNIT.NQ",
                const std::string& account = "ACCT__USD1") {
    return "<Position Symbol=\"" + symbol + "\" AssetClass=\"1\" Volume=\"" + qty + "\" Side=\"" +
        side + "\" Account=\"" + account + "\" AveragePrice=\"20.00\" />";
}
void rejected(const std::string& body) {
    const Reply report{200,true,body};
    check(!auction_exit::position(report,"TRADER","UNIT.NQ"),"lookup accepted: " + body);
    check(!auction_exit::position(report,"TRADER",""),"preflight accepted: " + body);
}
void accepted(const std::string& body, long long shares) {
    const Reply report{200,true,body};
    const auto position = auction_exit::position(report,"TRADER","UNIT.NQ");
    check(position && position->shares == shares &&
          position->account == (shares ? L"ACCT__USD1" : L""),"lookup failed: " + body);
    check(auction_exit::position(report,"TRADER","").has_value(),"preflight failed: " + body);
}
} // namespace

int main() {
    const auto buy = row("B","10");
    const auto short_sale = row("S","-10");
    const auto other = row("B","20","OTHER.AM");
    const auto abroad = region(row("B","200","1234","ACCT_HKD"),"2");
    const auto empty = trader(region("") + region("","2"));
    const auto wrapped = envelope(trader(region(buy) + abroad));
    accepted(empty,0);
    accepted(envelope(empty),0);
    accepted(wrapped,10);
    accepted(envelope(trader(abroad + region(short_sale + other))),-10);
    accepted(trader("<Region name=\"NCSA\" id=\"1\">" + other + "</Region>"),0);
    accepted(trader(region(other + buy)),10);
    accepted(trader(region(row("S","-2147483647"))),-2147483647);
    accepted("<Positions/>",0);
    accepted("<Positions>" + trader(row("Long","10")) + "</Positions>",10);
    accepted(trader(row("Short","10")),-10);
    accepted(trader(row("S","10")),-10);
    accepted(trader(buy),10);

    for (const auto& invalid : {
            row("B","-10"),row("S","10"),row("S","--1"),row("Short","-10"),row("Long","10"),
            row("B","0"),row("B","+10"),row("B"," 10"),row("S","-0"),row("B","10.5"),
            row("S","-2147483648"),row("B","2147483648"),row("","10"),row("T","10"),
            row("B","10","UNIT"),row("B","10","UNIT.NQ "),row("B","10","UNIT.NQ",""),
            row("B","10","UNIT.NQ","ACCT 2"),row("B","10","UNIT.NQ"," A"),
            row("S","-10","UNIT.NQ","A\" Account=\"B"),row("B","10","UNIT.NQ","A\" account=\"B"),
            row("B","10","UNIT.NQ","A\" xmlns:q=\"urn:test\" q:Account=\"B"),
            row("B","10","UNIT.NQ","A\" Shares=\"20"),row("B","10","UNIT.NQ","A\" side=\"S"),
            row("S","-1","UNIT.NQ","A\" Symbol=\"OTHER.NQ"),
            std::string("<Position Symbol=\"OTHER.AM\"/>"),std::string("<Position/>"),
            std::string("<Other/>"),std::string("not empty")}) {
        rejected(envelope(trader(region(invalid))));
    }
    rejected(trader(region(buy + row("S","8","OTHER.AM"))));
    rejected(trader(region(buy + buy)));
    rejected(trader(region(other + other)));
    rejected(trader(region(buy + row("B","10","UNIT.NQ","B"))));
    rejected(trader(region(buy + short_sale)));
    rejected(trader(region(buy) + region("")));
    rejected(trader(region("") + region("") + abroad));
    rejected(trader(region("") + abroad + abroad));
    rejected(trader(region("") + region(buy,"2")));
    rejected(trader(region("") + region(other,"2")));
    rejected(trader(abroad));
    rejected(trader(""));
    rejected(trader(buy + region("")));
    rejected(trader(region("") + buy));
    rejected(trader(region(region(buy))));
    rejected(trader(row("Short","-10")));
    rejected(trader("<Region id=\"1\" name=\"OTHER\"/>"));
    rejected(trader("<Region id=\"1\" Account=\"A\"/>"));
    for (const char* id : {"","0","01","1 "," 1","-1","NCSA","1.0","1234567890123"})
        rejected(trader(region("",id)));
    rejected("<Trader id=\"OTHER\"><Region id=\"1\"/></Trader>");
    rejected("<Trader id=\"TRADER\" name=\"OTHER\"><Region id=\"1\"/></Trader>");
    rejected("<Trader><Region id=\"1\"/></Trader>");
    rejected("<Positions id=\"TRADER\"/>");
    rejected("<Positions>" + empty + empty + "</Positions>");
    rejected("<Response><Success>false</Success><Content>" + empty + "</Content></Response>");
    rejected("<Response><Success>true</Success><Content>" + empty + "</Content><Errors>failed</Errors></Response>");
    rejected(wrapped + empty);
    rejected(wrapped.substr(0,wrapped.size()-1));
    rejected("<!DOCTYPE Trader [<!ENTITY secret 'hidden'>]>" + empty);
    const Reply report{200,true,empty};
    check(!auction_exit::position(report,"","UNIT.NQ"),"missing user");
    check(!auction_exit::position(report,"OTHER","UNIT.NQ"),"different user");
    check(!auction_exit::position(report,"TRADER","UNIT.NQ "),"invalid queried symbol");
    for (const auto& bad : {Reply{500,true,empty},Reply{200,false,empty},
                            Reply{200,true,empty,true},Reply{200,true,empty,false,true}})
        check(!auction_exit::position(bad,"TRADER","UNIT.NQ"),"invalid transport accepted");
    std::printf("POSITION REPORTS: %d checks, %d failures\n",checks,failures);
    return failures ? 1 : 0;
}
