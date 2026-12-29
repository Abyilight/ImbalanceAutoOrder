// Synthetic XML only. No account, network, clock or ledger access.
#include "fill_totals.h"
#include <cstdio>

namespace {
using fill_totals::Entry;
using fill_totals::Tracker;
using fill_totals::Totals;
using order_acceptance::Reply;

const std::vector<Entry> entries{
    {{"FIXTURE","AAA.NQ","buy","100","13.00","TEST Buy Limit"},"O1","R1"},
    {{"FIXTURE","BBB.NY","short","10","1.00","TEST Sell->Short Limit"},"O2","R2"}
};
const std::string day = "2026-12-16";
const std::string buy = R"(<Transaction OrderNumber="O1" RequestID="R1" Account="ABC" Symbol="AAA.NQ" Currency="USD" Side="B" Shares="2" Price="12.34" Position="1" OrderState="Partially Filled" MarketDateTime="20261216-15:59:58.000"/>)";
const std::string sale = R"(<Transaction OrderNumber="O2" Account="ABC" Symbol="BBB.NY" Currency="USD" Side="T" Shares="10" Price="1.00000001" Position="2" OrderState="Filled" MarketDateTime="20261216-15:59:59.005"/>)";
const std::string foreign = R"(<Transaction OrderNumber="OTHER" RequestID="OTHERREQ" Symbol="AAA.NQ"/>)";

void check(bool condition, const char* message) {
    if (!condition) { std::fprintf(stderr,"FAILED: %s\n",message); std::exit(1); }
}

std::string edit(std::string s, const std::string& from, const std::string& to) {
    const auto pos = s.find(from);
    check(pos != s.npos,"bad test case");
    return s.replace(pos,from.size(),to);
}

Reply report(const std::string& lines) {
    return {200,true,"<Trader name=\"FIXTURE\"><Region id=\"1\">" + lines + "</Region></Trader>"};
}

void snapshots() {
    Tracker t;
    Totals n;
    check(t.read({200,true,"<Trader name=\"FIXTURE\"/>"},"FIXTURE",day,{},n) &&
          !n.shares && !n.units && !n.symbols && !t.shares_for("O1"),"empty trader");
    check(t.read(report(""),"FIXTURE",day,entries,n) && !n.units,"empty region");
    const std::vector<Entry> initial{entries.front()};
    check(!t.read(report(""),"FIXTURE",day,initial,n),"cannot silently drop owned orders");
    check(t.read(report(foreign + buy),"FIXTURE",day,entries,n) &&
          n.shares == 2 && n.symbols == 1 && n.units == 2468000000LL &&
          t.shares_for("O1") == 2 && !t.shares_for("O2"),"partial fill and unrelated manual order");
    const auto more = edit(buy,"Shares=\"2\"","Shares=\"4\"");
    check(t.read(report(more),"FIXTURE",day,entries,n) && n.shares == 4,"partial quantity advanced");
    auto second = edit(edit(edit(buy,"Position=\"1\"","Position=\"3\""),"12.34","12.01"),
                       "Shares=\"2\"","Shares=\"96\"");
    second = edit(second,"Partially Filled","Filled");
    auto wrapped = report(sale + more + second);
    wrapped.body = "<Response><Success>true</Success><Content>" + wrapped.body +
        "</Content><Errors/></Response>";
    check(t.read(wrapped,"FIXTURE",day,entries,n) && t.shares_for("O1") == 100 &&
          t.shares_for("O2") == 10 && n.shares == 110 && n.symbols == 2 &&
          n.units == 4*1234000000LL + 96*1201000000LL + 10*100000001LL,"gross fills both sides");
    const auto previous = n.units;
    check(t.read(report(second + more + sale),"FIXTURE",day,entries,n) && n.units == previous,
          "reordered repeats do not double count");
    for (const auto& changed : {second + sale, second + buy + sale, second + more + sale + sale,
            second + more + edit(sale,"1.00000001","1.01"),
            second + more + edit(sale,"Filled","Partially Filled"),
            second + more + edit(sale,"59.005","59.006"),
            second + more + edit(sale,"Side=\"T\"","Side=\"S\""),
            edit(second + more + sale,"ABC","OTHER")}) {
        check(!t.read(report(changed),"FIXTURE",day,entries,n) && n.units == previous &&
              t.shares_for("O1") == 100 && t.shares_for("O2") == 10,"immutable history");
    }
    check(t.read(wrapped,"FIXTURE",day,entries,n) && n.units == previous,"valid snapshot after failed read");
    Tracker growing;
    check(growing.read(report(buy),"FIXTURE",day,initial,n) &&
          growing.read(report(buy + sale),"FIXTURE",day,entries,n) && n.shares == 12 &&
          n.symbols == 2,"add new accepted tickets without losing history");
}

void numeric_currency() {
    const auto line = edit(edit(edit(buy,"Currency=\"USD\"","Message=\"OrderStatus\" Currency=\"1\""),
                                 "ABC","FIXTURE__USD1")," RequestID=\"R1\"","");
    auto xml = edit(report(line).body,"id=\"1\"","id=\"1\" name=\"NCSA\"");
    xml = "<Response><Success>true</Success><Content>" + xml + "</Content><Errors></Errors></Response>";
    for (const auto& body : {xml,edit(xml,"USD1","CAD1"),edit(xml,"NCSA","UNKNOWN"),
            edit(xml,"Currency=\"1\"","Currency=\"2\""),edit(xml,"OrderStatus","Other"),
            edit(xml,"Message=","message=\"Other\" Message="),
            edit(xml,"Currency=","xmlns:x=\"urn:fixture\" x:Currency=\"CAD\" Currency=")}) {
        Tracker t;
        Totals n;
        const Reply r{200,true,body};
        const auto fills=auction_exit::fills(r,entries.front().ticket,"O1",day,"R1");
        check(t.read(r,"FIXTURE",day,entries,n)==(body==xml) && fills.has_value()==(body==xml) &&
            (!fills || (fills->shares==2 && n.shares==2 && n.units==2468000000LL)),
            "numeric currency requires complete NCSA USD execution evidence on both paths");
    }
}

void diagnostics() {
    Tracker t;
    Totals n;
    bool retry=false;
    const char* detail=nullptr;
    const auto reject=[&](const std::string& body,const char* expected,bool soft,bool conflict=false) {
        const auto old=n.units;
        const auto prev=t.shares_for("O1");
        check(!t.read(report(body),"FIXTURE",day,entries,n,&retry,&detail,
            [&](size_t i,long long qty){return conflict && !i && qty;}) &&
            retry==soft && detail && std::string_view(detail)==expected &&
            old==n.units && prev==t.shares_for("O1"),expected);
    };
    const auto price=edit(foreign,"/>"," price=\"2\"/>");
    const auto number=edit(foreign,"OTHER\"","000\"");
    reject(price+buy,"price_field_format",true);
    reject(edit(foreign,"/>"," xmlns:x=\"urn:fixture\" x:Price=\"1\"/>"),"price_field_format",true);
    reject(edit(foreign,"Transaction","Manual"),"row_not_transaction",true);
    reject(edit(number,"AAA.NQ","CCC.NQ"),"order_number_format",true);
    reject(number,"order_number_format",false);
    reject("<Transaction/>","order_number_format",false);
    reject(price+edit(buy,"Price=","price="),"price_field_format",false);
    reject(price+edit(foreign,"OTHERREQ","R1"),"request_conflict",false);
    reject(price+edit(buy,"Shares=\"2\"","Shares=\"101\""),"owned_shares",false);
    reject(buy+price+edit(sale,"ABC","XYZ"),"owned_account_currency",false);
    reject(price+edit(buy,"OrderNumber=","ordernumber=\"OTHER\" OrderNumber="),"report_shadow",false);
    reject(price+edit(foreign,"/>",">"+buy+"</Transaction>"),"nested_transaction",false);
    reject(price+buy,"state_fill_conflict",false,true);
    // State contradictions are not a valid snapshot even when the rest
    // parses. Only independent orders may trigger a stop/cancel threshold.
    std::optional<Totals> independent;
    const auto conflict=[](size_t i,long long qty){return i==0 && qty>0;};
    check(!t.read(report(buy+sale),"FIXTURE",day,entries,n,&retry,&detail,conflict,&independent)
        && !retry && detail && std::string_view(detail)=="state_fill_conflict"
        && independent && independent->units==1000000010LL && independent->shares==10 &&
        independent->symbols==1 && !n.units && !t.shares_for("O1") && !t.shares_for("O2"),
        "complete report conflict keeps only independent dollar, share and symbol lower bounds");
    check(!t.read(report(price+sale+buy),"FIXTURE",day,entries,n,&retry,&detail,conflict,&independent)
        && !retry && !independent && !n.units && !t.shares_for("O2"),
        "malformed snapshot cannot authorize cancels even with unrelated fills");
    check(t.read(report(buy),"FIXTURE",day,entries,n,&retry,&detail) && !retry && !detail &&
          n.shares==2,"successful recovery from unrelated report error");
    reject(price,"fill_history_regression",false);
    reject(price+edit(buy,"Shares=\"2\"","Shares=\"7\""),"price_field_format",true);
    std::puts("R59 REPORT DIAGNOSTICS PASSED");
}

void guards() {
    Tracker t;
    Totals n;
    for (const auto& r : {Reply{}, Reply{200,false,report(buy).body}, Reply{500,true,report(buy).body},
            Reply{200,true,"<Response><Success>false</Success><Content>" + report(buy).body + "</Content></Response>"},
            Reply{200,true,"<Trader name=\"OTHER\"/>"},Reply{200,true,"<Orders/>"},
            Reply{200,true,edit(report(buy).body,"id=\"1\"","id=\"2\"")},
            Reply{200,true,edit(report(buy).body,"</Trader>","")}}) {
        check(!t.read(r,"FIXTURE",day,entries,n),"framing, account and envelope guards");
    }
    for (const auto& s : {buy + buy, edit(buy,"USD","CAD"), edit(buy,"B\" Shares","S\" Shares"),
            edit(buy,"20261216","20261215"), edit(buy,"AAA.NQ","BBB.NY"), edit(buy,"R1","R2"),
            edit(buy,"R1","BAD"), edit(foreign,"OTHERREQ","R1"), edit(buy,"Partially Filled","Accepted"),
            edit(buy,"Price=\"12.34\"",""), edit(buy,"Price=","price=\"12\" Price="),
            edit(buy,"Shares=\"2\"","Shares=\"101\""), buy + edit(sale,"ABC","OTHER"),
            edit(buy,"Position=\"1\"","Position=\"0\"")}) {
        check(!t.read(report(s),"FIXTURE",day,entries,n),"identity, line and ownership guards");
    }
    for (const auto* bad : {"","-2","0",".01","1.","1..1","1e2","nan","1.200000001",
                            "92233720368.54775807","92233720368.54775808","99999999999999999999999"}) {
        check(!t.read(report(edit(buy,"12.34",bad)),"FIXTURE",day,entries,n),"price or overflow guard");
    }
    check(!t.read(report(edit(buy,"12.34","46116860184.27387903") + sale),"FIXTURE",day,entries,n),
          "cross-order addition overflow");
    auto invalid = entries;
    invalid[0].ticket.user = "OTHER";
    check(!t.read(report(""),"FIXTURE",day,invalid,n),"foreign ticket");
    invalid = entries;
    invalid[0].request = "R2";
    check(!t.read(report(""),"FIXTURE",day,invalid,n),"duplicate requests");
    invalid = entries;
    invalid[0].order = "O2";
    check(!t.read(report(""),"FIXTURE",day,invalid,n),"duplicate order IDs");
    check(t.read(report(edit(sale,"Side=\"T\"","Side=\"S\"")),"FIXTURE",day,entries,n) &&
          n.units == 1000000010LL && n.shares == 10 && t.shares_for("O2") == 10,"short S positive quantity");
    check(!t.read(report(sale),"FIXTURE","2026-12-17",entries,n),"day rollover");
}
}

int main() {
    snapshots();
    numeric_currency();
    guards();
    diagnostics();
    std::puts("FILL TOTALS PASSED (synthetic GetTransactions snapshots only)");
}
