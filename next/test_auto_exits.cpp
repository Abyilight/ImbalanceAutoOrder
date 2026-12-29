// Synthetic scans and a private TEMP directory only. No probe, gateway or account access.
#include "auto_exits.h"
#include <cstdio>
#include <iterator>
#include <vector>

namespace {
using auto_exits::Snapshot;
constexpr int regular = 16*3600, early = 13*3600;
const std::string generation = "2026-12-16_05-34-45/" + std::string(64,'A');
const std::string day = generation + "/966/966";
int checks = 0, failures = 0;

void expect(bool ok, const std::string& label) {
    ++checks;
    if (!ok) {
        ++failures;
        std::printf("FAIL: %s\n",label.c_str());
    }
}

std::string change(std::string input,const std::string& from,const std::string& to) {
    return input.replace(input.find(from),from.size(),to);
}

std::string report(const std::vector<std::string>& entries) {
    std::string out = R"({"schema":"next-ppro-auction-v1","user":"MOCK","pid":123,"generation":")" +
        generation + R"(","rows":{)";
    for (size_t i=0;i<entries.size();++i) {
        if (i) out += ',';
        out += '"' + std::to_string(i) + "\":" + entries[i];
    }
    return out + "}}";
}

const std::string moo = R"({"market":"NASDAQ","kind":"MOO","id":"888","format":"NSDQ %Side% NSDQ MOO Regular OnOpen","sides":"BS"})";
const std::string loo = R"({"market":"NASDAQ","kind":"LOO","id":"882","format":"NSDQ %Side% NSDQ LOO %RefSide% ImbalanceOnly OnOpen","sides":"BS"})";
const std::string moc = R"({"market":"NASDAQ","kind":"MOC","id":"886","format":"NSDQ %Side% NSDQ MOC DAY","sides":"BS"})";
const std::string loc = R"({"market":"NASDAQ","kind":"LOC","id":"880","format":"NSDQ %Side% NSDQ LOC %RefSide% ImbalanceOnly DAY","sides":"BSC"})";
const std::string ny = R"({"market":"NYSE","kind":"MOC","id":"2840","format":"NYSE %Side% NYSE MOC Regular DAY","sides":"BS"})";
const std::string am = R"({"market":"AMEX","kind":"MOC","id":"794","format":"ARCA %Side% PO+ MOC DAY","sides":"BS"})";

void market_rows() {
    const std::string json = report({am,moo,ny,loc,moc,loo});
    Snapshot s;
    expect(auto_exits::accept(json,0,regular,s) && s.error.empty(),"mixed market report");
    const auto ready=[&](int n,const char* id,const wchar_t* sell,const wchar_t* buy,const wchar_t* time) {
        expect(s.status[n]=="ready" && s.classes[n]==id && s.rows[n]==exit_setup::Row{sell,buy,time} &&
               !exit_setup::check(n,s.rows[n]),"exact names and cutoff: "+exit_setup::scope(n));
    };
    ready(0,"888",L"NSDQ Sell NSDQ MOO Regular OnOpen",L"NSDQ Buy NSDQ MOO Regular OnOpen",L"09:28:00");
    ready(1,"882",L"NSDQ Sell NSDQ LOO ImbalanceOnly OnOpen",L"NSDQ Buy NSDQ LOO ImbalanceOnly OnOpen",L"09:29:30");
    ready(2,"886",L"NSDQ Sell NSDQ MOC DAY",L"NSDQ Buy NSDQ MOC DAY",L"15:55:00");
    ready(3,"880",L"NSDQ Sell NSDQ LOC ImbalanceOnly DAY",L"NSDQ Buy NSDQ LOC ImbalanceOnly DAY",L"15:58:00");
    ready(6,"2840",L"NYSE Sell NYSE MOC Regular DAY",L"NYSE Buy NYSE MOC Regular DAY",L"15:50:00");
    ready(10,"794",L"ARCA Sell PO+ MOC DAY",L"ARCA Buy PO+ MOC DAY",L"15:50:00");
    for (int n : {4,5,7,8,9,11})
        expect(s.status[n]=="missing" && s.classes[n].empty() && s.rows[n][0].empty() &&
               s.rows[n][1].empty(),"no cross-market fallback: "+exit_setup::scope(n));
    exit_setup::Selection enabled{};
    for (int n : {0,1,2,3,6,10}) enabled[n]=true;
    expect(!exit_setup::first_issue(s.rows,enabled,regular),"NASDAQ pairs, NYSE and AMEX MOC only");
    Snapshot h;
    expect(auto_exits::accept(json,0,early,h) && !exit_setup::first_issue(h.rows,enabled,early) &&
           !auto_exits::same(s,h),"half day re-evaluates cutoffs");
    for (int n=0;n<exit_setup::count;++n)
        expect(exit_setup::seconds(h.rows[n])==exit_setup::seconds(s.rows[n])-(n%4>=2 ? 10800 : 0),
               "half day: "+exit_setup::scope(n));
    expect(auto_exits::accept(report({}),0,regular,s),"empty scan replaces last scan");
    for (int n=0;n<exit_setup::count;++n)
        expect(s.status[n]=="missing" && s.classes[n].empty() && s.rows[n][0].empty() &&
               s.rows[n][1].empty(),"empty: "+exit_setup::scope(n));
}

void bindings() {
    Snapshot s;
    const auto side=[&](const std::string& sides,const char* status,bool sell,bool buy) {
        expect(auto_exits::accept(report({change(moo,"BS",sides),ny}),0,regular,s) &&
               s.status[0]==status && s.status[6]=="ready" &&
               s.rows[0][0]==(sell ? L"NSDQ Sell NSDQ MOO Regular OnOpen" : L"") &&
               s.rows[0][1]==(buy ? L"NSDQ Buy NSDQ MOO Regular OnOpen" : L"") &&
               bool(exit_setup::check(0,s.rows[0]))==!(sell && buy),"bindings: "+sides);
    };
    side("B","unbound",false,true);
    side("C","no_sell",false,false);
    side("S","no_buy",true,false);
    side("BC","no_sell",false,true);
    side("SC","no_buy",true,false);
    side("BS","ready",true,true);
    side("BSC","ready",true,true);
    const auto alt=change(change(loo,"882","901"),"ImbalanceOnly","Regular");
    const auto other=change(loo,"882","902");
    for (const auto& json : {report({loo,alt,am}),report({alt,loo,other,am}),
                             report({change(loo,"BS","B"),change(alt,"BS","S"),am})})
        expect(auto_exits::accept(json,0,regular,s) && s.status[1]=="ambiguous" &&
               s.classes[1].empty() && s.rows[1][0].empty() && s.rows[1][1].empty() &&
               s.status[10]=="ready","no precedence or side stitching between classes");
    for (const auto& row : {change(moo,"NSDQ %Side%","NYSE %Side%"),change(moo,"%Side%","Sell->Short"),
                            change(moo,"Regular","D-Quote"),change(moo,"OnOpen","OnOpen &x=1"),
                            change(moo,"OnOpen","OnOpen "),change(moo,"MOO Regular","MOC Regular")})
        expect(auto_exits::accept(report({row,ny}),0,regular,s) && s.status[0]=="invalid" &&
               s.classes[0].empty() && s.rows[0][0].empty() && s.rows[0][1].empty() &&
               s.status[6]=="ready","unsupported route: "+row);
    expect(auto_exits::accept(report({change(am,"AMEX","NYSE")}),0,regular,s) &&
           s.status[6]=="invalid" && s.status[10]=="missing","PO+ cannot authorize another market");
}

void catalog_presets() {
    const auto builtin=[](std::string row) {
        return change(change(row,"BS","BC"),"}",R"(,"source":"preset"})");
    };
    const auto regular_loo=builtin(change(change(loo,"882","883"),"ImbalanceOnly","Regular"));
    const auto imbalance_loo=builtin(loo);
    const auto saved=change(loo,"BS","BC");
    Snapshot a,b;
    expect(auto_exits::accept(report({regular_loo}),0,regular,a) &&
           a.status[1]=="preset_only" && a.classes[1]=="883" && a.rows[1][0].empty() &&
           a.rows[1][1]==L"NSDQ Buy NSDQ LOO Regular OnOpen" &&
           a.candidates[1].size()==1 &&
           a.candidates[1][0].short_sell==L"NSDQ Sell->Short NSDQ LOO Regular OnOpen",
           "unbound class has real Buy and convertible short, never ordinary Sell");
    auto_live::Plan plan;
    plan.filter.market="NASDAQ"; plan.opening=true; plan.exit.requested=true;
    plan.exit_kind="LOO"; plan.window={9*3600,34200};
    std::string error;
    expect(!auto_exits::bind_exit(a,plan,error) && !plan.any_exits(),"catalog BC cannot exit long");
    expect(auto_exits::accept(report({regular_loo,imbalance_loo}),0,regular,b) &&
           b.status[1]=="preset_many" && b.classes[1].empty() && b.candidates[1].size()==2 &&
           b.rows[1][1].empty() && !auto_exits::same(a,b),"no arbitrary class selected");
    expect(auto_exits::accept(report({regular_loo,saved}),0,regular,a) &&
           auto_exits::accept(report({saved,regular_loo}),0,regular,b) &&
           auto_exits::same(a,b) && a.status[1]=="no_sell" && a.classes[1]=="882" &&
           a.candidates[1].front().source=="saved","saved and built-in kept separate and stable");
    expect(auto_exits::accept(report({regular_loo,loo}),0,regular,a) && a.status[1]=="ready" &&
           auto_exits::bind_exit(a,plan,error) && plan.exit.sell=="NSDQ Sell NSDQ LOO ImbalanceOnly OnOpen",
           "complete saved pair remains exact");
    expect(auto_exits::accept(report({loo}),0,regular,b) && !auto_exits::same(a,b),
           "preset disappearance noticed at recheck");
    for (const auto& invalid : {change(regular_loo,"883","882"),change(regular_loo,"BC","BS"),
          change(regular_loo,"BC","BSC"),change(regular_loo,"preset","saved"),
          change(regular_loo,"NASDAQ","NYSE"),change(regular_loo,"Regular","ImbalanceOnly")})
        expect(!auto_exits::accept(report({invalid}),0,regular,b),"reject false catalog evidence");
    expect(!auto_exits::accept(report({saved,imbalance_loo}),0,regular,b),"no duplicate class across sources");
    expect(auto_exits::accept(report({builtin(change(change(moo,"888","887"),"Regular","ImbalanceOnly"))}),0,regular,b) &&
           b.status[0]=="preset_only" && b.candidates[0][0].id=="887","imbalance MOO remains separately visible");
}

void identity() {
    const auto json=report({moo});
    Snapshot a,b;
    expect(auto_exits::accept(json,0,regular,a) && auto_exits::matches(a,123,"MOCK",day),"DAY identity");
    expect(!auto_exits::matches(a,0,"MOCK",day) && !auto_exits::matches(a,124,"MOCK",day) &&
           !auto_exits::matches(a,123,"mock",day) && !auto_exits::matches(a,123,"",day),"PID and user");
    for (const auto* suffix : {"","/","/966","/966/965","/966/966/","/0/0","/01/01","/x/x",
                               "/123456789/123456789","x/966/966"})
        expect(!auto_exits::matches(a,123,"MOCK",generation+suffix),std::string("bad DAY suffix: ")+suffix);
    expect(!auto_exits::matches(a,123,"MOCK",change(day,"05-34","05-35")) &&
           !auto_exits::matches(a,123,"MOCK",change(day,"AAA","AAB")),"different date or digest");
    expect(auto_exits::accept(json+"\r\n",0,regular,b) && auto_exits::same(a,b),"same scan");
    for (const auto& changed : {change(json,"123","124"),change(json,"MOCK","TEST"),change(json,"AAA","AAB"),
                                change(json,"888","889"),change(json,"BS","BC")})
        expect(auto_exits::accept(changed,0,regular,b) && !auto_exits::same(a,b),"changed scan: "+changed);
    b=a; b.rows[0][0]+=L"x";
    expect(!auto_exits::same(a,b),"changed name");
    b=a; b.status[0]="missing";
    expect(!auto_exits::same(a,b),"changed status");
    b=a; b.error="changed";
    expect(!auto_exits::same(a,b) && !auto_exits::matches(b,123,"MOCK",day),"failed scan");
    expect(!auto_exits::same({},{}),"default snapshots not authoritative");
}

auto_live::Plan requested(const char* venue,const char* kinds,bool opening=false,int close=regular) {
    auto_live::Plan p;
    p.filter.market=venue;
    p.exit.requested=true;
    p.exit_kind=kinds;
    p.opening=opening;
    p.auction_second=opening ? 9*3600+30*60 : close;
    p.window={p.auction_second-1200,p.auction_second};
    return p;
}

void selection() {
    const auto json=report({moo,loo,moc,loc,ny,am});
    Snapshot s;
    std::string why;
    expect(auto_exits::accept(json,0,regular,s),"scan for selection");
    auto p=requested("NASDAQ","MOO+LOO",true);
    constexpr int switch_at=9*3600+28*60;
    expect(!p.any_exits() && !p.exit_at(switch_at-1),"selection alone cannot supply templates");
    expect(auto_exits::bind_exit(s,p,why) && why.empty() && p.exit.kind=="MOO" && p.later.kind=="LOO" &&
           p.exit.sell=="NSDQ Sell NSDQ MOO Regular OnOpen" &&
           p.later.buy=="NSDQ Buy NSDQ LOO ImbalanceOnly OnOpen","bind both NASDAQ opening legs");
    expect(p.exit_at(switch_at-1)==&p.exit && p.exit_at(switch_at)==&p.later &&
           p.exit_at(switch_at+89)==&p.later && !p.exit_at(switch_at+90),"09:28 and 09:29:30 exclusive");
    p.window.start_second=switch_at;
    expect(auto_exits::bind_exit(s,p,why) && p.exit_at(switch_at)==&p.later,"window starts at LOO switch");
    p.exit_kind="LOO";
    expect(auto_exits::bind_exit(s,p,why) && p.exit.kind=="LOO" && !p.later.enabled(),"rebind clears second leg");
    p=requested("NASDAQ","MOO",true);
    p.window.start_second=switch_at;
    expect(!auto_exits::bind_exit(s,p,why) && !p.any_exits(),"MOO alone expired at start");
    p=requested("NASDAQ","MOC+LOC",false,early);
    expect(!auto_exits::bind_exit(s,p,why) && !p.any_exits(),"regular scan rejected for early close");
    for (const int end : {regular,early}) {
        p=requested("NASDAQ","MOC+LOC",false,end);
        expect(auto_exits::accept(json,0,end,s) && auto_exits::bind_exit(s,p,why) &&
               p.exit.kind=="MOC" && p.later.kind=="LOC" &&
               p.exit_at(end-301)==&p.exit && p.exit_at(end-300)==&p.later &&
               p.exit_at(end-121)==&p.later && !p.exit_at(end-120),"MOC/LOC switch and expiry");
        p=requested("AMEX","MOC",false,end);
        expect(auto_exits::bind_exit(s,p,why) && p.exit.sell=="ARCA Sell PO+ MOC DAY" &&
               p.exit_at(end-601)==&p.exit && !p.exit_at(end-600) && !p.later.enabled(),"AMEX MOC alone");
        p=requested("NYSE","MOC",false,end);
        expect(auto_exits::bind_exit(s,p,why) && p.exit.buy=="NYSE Buy NYSE MOC Regular DAY" &&
               p.exit.cutoff==end-600,"NYSE MOC independent of AMEX");
    }
    expect(auto_exits::accept(report({moo,change(loo,"BS","BC"),am}),0,regular,s),"scan missing ordinary Sell");
    for (auto plan : {requested("NASDAQ","MOO+LOO",true),requested("NASDAQ","LOO",true),
                      requested("AMEX","MOC+LOC"),requested("NASDAQ","MOO"),requested("NASDAQ+NYSE","MOC")})
        expect(!auto_exits::bind_exit(s,plan,why) && !why.empty() && !plan.any_exits() && !plan.later.enabled(),
               "no partial plan or implicit fallback: "+plan.filter.market+" "+plan.exit_kind);
    p=requested("NASDAQ","MOO",true);
    expect(auto_exits::bind_exit(s,p,why) && !p.exit_at(switch_at),"unselected LOO does not block MOO");
    p=requested("NASDAQ","MOO",true);
    p.exit.requested=false;
    expect(!auto_exits::bind_exit(s,p,why) && !p.any_exits(),"scan does not opt in");
    p.exit.requested=true;
    s.rows[0][2]=L"09:28:01";
    expect(!auto_exits::bind_exit(s,p,why),"cutoff cannot be extended");
    s.rows[0][2]=L"09:28:00";
    s.error="changed";
    expect(!auto_exits::bind_exit(s,p,why),"scan failure blocks previously ready row");
}

void candidate_selection() {
    const auto alternate=change(change(change(loo,"882","883"),"ImbalanceOnly","Regular"),"BS","BSC");
    const auto json=report({loo,alternate,am});
    Snapshot pinned,fresh;
    exit_setup::Selection selected{};
    selected[1]=selected[10]=true;
    if (!auto_exits::accept(json,0,regular,pinned) || pinned.candidates[1].size()!=2) {
        expect(false,"two saved opening choices");
        return;
    }
    fresh=pinned;
    expect(!auto_exits::apply_selection(fresh,pinned,selected),"ambiguous choice needs an explicit class");
    expect(!auto_exits::select_candidate(pinned,-1,"883") &&
           !auto_exits::select_candidate(pinned,exit_setup::count,"883"),"reject out-of-range choices");
    expect(auto_exits::select_candidate(pinned,1,"883") && pinned.status[1]=="ready" &&
           pinned.classes[1]=="883" && pinned.rows[1]==exit_setup::Row{L"NSDQ Sell NSDQ LOO Regular OnOpen",
           L"NSDQ Buy NSDQ LOO Regular OnOpen",L"09:29:30"},"choose non-first saved class");
    expect(auto_exits::select_candidate(pinned,10,pinned.classes[10]) && pinned.classes[10]=="794",
           "selecting current class preserves its identifier");
    std::string issue;
    auto x=requested("NASDAQ","LOO",true);
    expect(auto_exits::accept(report({am,alternate,loo}),0,regular,fresh) &&
           auto_exits::apply_selection(fresh,pinned,selected) && auto_exits::same(fresh,pinned) &&
           auto_exits::bind_exit(fresh,x,issue) && x.exit.sell=="NSDQ Sell NSDQ LOO Regular OnOpen",
           "reapply explicit choices after a reordered scan");
    for (const auto& id:{"","0883","794","999"}) {
        auto s=pinned;
        expect(!auto_exits::select_candidate(s,1,id) && s.classes[1].empty() &&
               s.rows[1][0].empty() && s.rows[1][1].empty() && s.status[1]=="unselected" &&
               s.rows[10]==pinned.rows[10] && !auto_exits::apply_selection(fresh,s,selected),
               std::string("no stale class or market fallback: ")+id);
    }
    auto duplicate=pinned;
    duplicate.candidates[1].push_back(duplicate.candidates[1].back());
    expect(!auto_exits::select_candidate(duplicate,1,"883"),"duplicate class is not a choice");
    for (const auto& changed:{change(json,"MOCK","SECOND"),change(json,"123","124"),
                             change(json,"AAA","AAB"),report({loo,am}),report({loo,alternate}),
                             change(json,"BSC","BS"),change(json,"883","884")})
        expect(auto_exits::accept(changed,0,regular,fresh) &&
               !auto_exits::apply_selection(fresh,pinned,selected),"identity, side or class drift blocks recheck");
    expect(auto_exits::accept(json,0,early,fresh) && !auto_exits::apply_selection(fresh,pinned,selected),
           "a changed selected close cutoff invalidates the scan");
    const auto reject=[&](const auto& modify,const char* why) {
        auto s=pinned;
        modify(s);
        expect(!auto_exits::apply_selection(s,pinned,selected),why);
    };
    reject([](Snapshot& s){s.error="changed";},"failed recheck");
    reject([](Snapshot& s){s.candidates[1].back().format+=" x";},"changed class format");
    reject([](Snapshot& s){s.candidates[1].back().source="preset";},"changed class source");
    reject([](Snapshot& s){s.candidates[1].back().buy+=L" x";},"changed actual Buy");
    reject([](Snapshot& s){s.candidates[1].back().sell+=L" x";},"changed actual Sell");
    reject([](Snapshot& s){s.candidates[1].back().short_sell+=L" x";},"changed actual convertible short");
    auto stale=pinned;
    stale.rows[1][0]=L"NSDQ Sell NSDQ LOO ImbalanceOnly OnOpen";
    fresh=pinned;
    expect(!auto_exits::apply_selection(fresh,stale,selected),"a pinned display name must match its class");
    expect(auto_exits::accept(report({change(loo,"BS","B"),change(alternate,"BSC","SC")}),0,regular,fresh) &&
           auto_exits::select_candidate(fresh,1,"882") && fresh.rows[1][0].empty() &&
        !auto_exits::bind_exit(fresh,x,issue) &&
           auto_exits::select_candidate(fresh,1,"883") && fresh.rows[1][1].empty() &&
        !auto_exits::bind_exit(fresh,x,issue),
           "selection never joins partial sides from separate classes");
}

auto_live::Plan entry_plan(const char* market,bool opening,int close=regular) {
    auto p=requested(market,"",opening,close);
    p.exit.requested=false;
    p.entry_type=opening ? "LOO" : "LOC";
    return p;
}

void limit_entries() {
    const auto bc=change(loo,"BS","BC");
    const auto builtin=[](std::string row) {return change(row,"}",R"(,"source":"preset"})");};
    const auto alt=change(change(bc,"882","883"),"ImbalanceOnly","Regular");
    const auto json=report({builtin(bc),builtin(alt),loc,
        builtin(change(change(change(loc,"880","881"),"ImbalanceOnly","Regular"),"BSC","BC")),
        R"({"market":"NYSE","kind":"LOO","id":"2842","format":"NYSE %Side% NYSE LOO %RefSide% OnOpen","sides":"BC"})",
        R"({"market":"AMEX","kind":"LOO","id":"2689","format":"NYSE %Side% NYSEAmerican(AMEX) LOO %RefSide% OnOpen","sides":"BC"})",
        R"({"market":"AMEX","kind":"LOC","id":"2690","format":"NYSE %Side% NYSEAmerican(AMEX) LOC %RefSide% DAY","sides":"BC"})"});
    Snapshot s;
    std::string why;
    constexpr int open=34200;
    for (int close:{regular,early}) {
        expect(auto_exits::accept(json,0,close,s) && !auto_exits::chosen(s,1),
               "two built-in LOO classes do not imply a default");
        const auto check=[&](int n,const char* id,const char* buy,int cutoff) {
            const auto label=exit_setup::scope(n)+" #"+id;
            auto p=entry_plan(exit_setup::venues[n/4],n%4==1,close);
            const auto start=p.window.start_second;
            exit_setup::Selection chosen{};
            chosen[n]=true;
            Snapshot fresh;
            expect(auto_exits::select_candidate(s,n,id) &&
                auto_exits::accept(json,0,close,fresh) && auto_exits::apply_selection(fresh,s,chosen) &&
                fresh.classes[n]==id && auto_exits::seconds(fresh.rows[n])==cutoff &&
                auto_exits::ascii(fresh.rows[n][1])==buy && !auto_live::valid_entry_template("buy",buy,why,p.entry_type)
                && !auto_live::valid_entry_template("short",change(buy," Buy "," Sell->Short "),why,p.entry_type)
                && !auto_live::exact_entry(p) && !auto_live::valid_plan(p,why) &&
                p.window.start_second==start,"exit class cannot open positions: "+label);
            auto x=requested(exit_setup::venues[n/4],exit_setup::kinds[n%4],n%4==1,close);
            const bool ordinary=std::string(id)=="880"; // Only this saved row has BSC.
            expect(auto_exits::bind_exit(s,x,why)==ordinary &&
                   (!ordinary || x.exit.sell=="NSDQ Sell NSDQ LOC ImbalanceOnly DAY"),
                   "convertible short never stands in for ordinary Sell: "+label);
        };
        check(1,"882","NSDQ Buy NSDQ LOO ImbalanceOnly OnOpen",open-30);
        check(1,"883","NSDQ Buy NSDQ LOO Regular OnOpen",open-30);
        check(3,"880","NSDQ Buy NSDQ LOC ImbalanceOnly DAY",close-120);
        check(3,"881","NSDQ Buy NSDQ LOC Regular DAY",close-120);
        check(5,"2842","NYSE Buy NYSE LOO OnOpen",open);
        check(9,"2689","NYSE Buy NYSEAmerican(AMEX) LOO OnOpen",open-5);
        check(11,"2690","NYSE Buy NYSEAmerican(AMEX) LOC DAY",close-600);
    }
    const auto ny_loc=R"({"market":"NYSE","kind":"LOC","id":"2843","format":"NYSE %Side% NYSE LOC %RefSide% DAY","sides":"BC"})";
    for (const auto& row:{loo,change(loo,"BS","B"),change(loo,"BS","C"),change(bc,"882","883"),
                         change(bc,"882","999"),change(bc,"ImbalanceOnly","Regular")}) {
        auto p=entry_plan("NASDAQ",true);
        expect(auto_exits::accept(report({row}),0,regular,s) && !auto_live::valid_plan(p,why) &&
            !auto_exits::bind_exit(s,p,why) && !why.empty(),"reject partial side or non-catalog pair: "+row);
    }
    expect(auto_exits::accept(report({bc,change(moo,"BS","BC"),change(moc,"BS","BC"),ny_loc,loc}),0,regular,s),
           "scan for entry guard checks");
    for (const auto* kind:{"MOO","MOC","LOO","LOC",""}) {
        auto p=entry_plan("NASDAQ",true);
        p.entry_type=kind;
        p.entry_route="EDGA_ROUT";
        expect(!auto_exits::bind_exit(s,p,why) && !auto_live::exact_entry(p),"no auction entry with a route");
    }
}

void single_routes() {
    // Synthetic class numbers. A saved assignment is not assumed to exist on any real system.
    const std::string json=report({
        moo,change(loo,"ImbalanceOnly","Regular"),moc,change(loc,"ImbalanceOnly","Regular"),
        R"({"market":"NYSE","kind":"MOO","id":"101","format":"NYSE %Side% NYSE MOO OnOpen","sides":"BS"})",
        R"({"market":"NYSE","kind":"LOO","id":"102","format":"NYSE %Side% NYSE LOO %RefSide% OnOpen","sides":"BS"})",
        ny,R"({"market":"NYSE","kind":"LOC","id":"104","format":"NYSE %Side% NYSE LOC %RefSide% Regular DAY","sides":"BS"})",
        R"({"market":"AMEX","kind":"MOO","id":"201","format":"NYSE %Side% NYSEAmerican(AMEX) MOO OnOpen","sides":"BS"})",
        R"({"market":"AMEX","kind":"LOO","id":"202","format":"NYSE %Side% NYSEAmerican(AMEX) LOO %RefSide% OnOpen","sides":"BS"})",
        R"({"market":"AMEX","kind":"MOC","id":"203","format":"NYSE %Side% NYSEAmerican(AMEX) MOC DAY","sides":"BS"})",
        R"({"market":"AMEX","kind":"LOC","id":"204","format":"NYSE %Side% NYSEAmerican(AMEX) LOC %RefSide% DAY","sides":"BS"})"
    });
    Snapshot s;
    std::string why;
    expect(auto_exits::accept(json,0,regular,s),"all venues");
    for (int n=0;n<exit_setup::count;++n) {
        const auto* kind=exit_setup::kinds[n%4];
        auto p=requested(exit_setup::venues[n/4],kind,n%4<2);
        expect(auto_exits::bind_exit(s,p,why) && p.exit.kind==kind && !p.later.enabled() &&
               p.exit.sell.find('%')==std::string::npos && p.exit.buy.find('%')==std::string::npos &&
               p.exit_at(p.exit.cutoff-1)==&p.exit && !p.exit_at(p.exit.cutoff),
               "one exit: "+exit_setup::scope(n));
    }
    for (const auto* venue : {"NYSE","AMEX"}) for (bool opening : {true,false}) {
        auto p=requested(venue,opening ? "MOO+LOO" : "MOC+LOC",opening);
        expect(!auto_exits::bind_exit(s,p,why) && !p.any_exits() && !p.later.enabled(),
               "equal cutoffs are not two usable windows: "+p.filter.market+" "+p.exit_kind);
    }
}

void publication() {
    namespace fs=std::filesystem;
    const auto dir=fs::temp_directory_path() /
        (L"next-auto-exits-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    if (!fs::create_directory(dir)) { expect(false,"create private directory"); return; }
    const auto previous=fs::current_path();
    fs::current_path(dir);
    const auto path=dir/L"auction_exit.ini";
    const auto bytes=[&]() {
        std::ifstream in(path,std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in),{});
    };
    Snapshot s,partial;
    expect(auto_exits::accept(report({moo,am}),0,regular,s) &&
           auto_exits::accept(report({change(moo,"BS","BC")}),0,early,partial),"report fixtures");
    expect(!auto_exits::publish(dir,{}) && !fs::exists(path),"no empty report");
    expect(auto_exits::publish(dir,s) && auto_exits::publish(dir,s),"create and refresh unchanged report");
    const auto first=bytes();
    expect(first==auto_exits::report(s) && first.find("not an input")!=first.npos &&
           first.find("[NASDAQ.MOO]\r\n; ready / class 888")!=first.npos &&
           first.find("open_sell=NSDQ Sell NSDQ MOO Regular OnOpen")!=first.npos &&
           first.find("open_cutoff_et=09:28:00")!=first.npos &&
           first.find("close_buy=ARCA Buy PO+ MOC DAY")!=first.npos &&
           first.find("[AMEX.LOC]\r\n; missing")!=first.npos,"visible names, classes, times and status");
    std::string why;
    auto p=requested("NASDAQ","MOO",true);
    expect(!auto_exits::bind_exit(partial,p,why) && !p.any_exits(),"previous report cannot supply missing Sell");
    partial.error="changed";
    expect(!auto_exits::publish(dir,partial) && bytes()==first,"scan error keeps last good report");
    partial.error.clear();
    const HANDLE lock=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    expect(lock!=INVALID_HANDLE_VALUE,"lock synthetic report");
    if (lock!=INVALID_HANDLE_VALUE) {
        expect(!auto_exits::publish(dir,partial) && bytes()==first,"failed replacement leaves report intact");
        CloseHandle(lock);
    }
    const bool replaced=auto_exits::publish(dir,partial);
    if (!replaced) std::printf("Report refresh failed: Win32 error %lu\n",GetLastError());
    expect(replaced && bytes()==auto_exits::report(partial),"replace previous automatic report");
    expect(bytes().find("; no_sell / class 888\r\nopen_sell=\r\n")!=std::string::npos &&
           bytes().find("close_cutoff_et=12:55:00")!=std::string::npos,"partial report clears stale values");
    const std::string legacy="[NASDAQ.MOO]\r\nopen_sell=OLD Sell TEST MOO OnOpen\r\n"
        "open_buy=OLD Buy TEST MOO OnOpen\r\nopen_cutoff_et=09:25:00\r\n";
    std::ofstream(path,std::ios::binary|std::ios::trunc)<<legacy;
    expect(!auto_exits::publish(dir,s) && bytes()==legacy,"never replace a hand-written file");
    expect(!auto_exits::bind_exit(partial,p,why) && !p.any_exits(),"no legacy fallback");
    expect(auto_exits::bind_exit(s,p,why) && p.exit.sell=="NSDQ Sell NSDQ MOO Regular OnOpen" &&
           p.exit.cutoff==9*3600+28*60 && bytes()==legacy,"only the scan supplies names and cutoff");
    fs::current_path(previous);
    expect(fs::remove(path) && fs::is_empty(dir) && fs::remove(dir),"no temporary report leaked");
}

void malformed() {
    const auto json=report({moo});
    Snapshot saved;
    expect(auto_exits::accept(json,0,regular,saved),"seed valid snapshot");
    const auto reject=[&](const std::string& bad,const std::string& why,DWORD code=0,int close=regular,
                          const char* error="unavailable") {
        Snapshot s=saved;
        expect(!auto_exits::accept(bad,code,close,s) && s.error==error && !s.pid && s.user.empty() &&
               s.generation.empty() && s.rows==Snapshot{}.rows && s.status==Snapshot{}.status &&
               s.classes==Snapshot{}.classes,"fail closed: "+why);
    };
    reject(json,"failed process with valid output",1);
    reject(R"({"error":"profile"})","profile",1,regular,"profile");
    reject(R"({"error":"changed"})","changed",1,regular,"changed");
    reject(R"({"error":"arbitrary"})","do not echo arbitrary error",1);
    reject(json,"unknown session",0,0);
    reject(json,"unapproved close",0,regular-1);
    reject(json.substr(0,json.size()-1),"truncated");
    reject(json+json,"second document");
    reject(json+std::string(1,'\0'),"embedded NUL");
    reject(json+std::string(4097-json.size(),' '),"oversized");
    reject(change(json,"auction-v1","auction-v2"),"schema");
    reject(change(json,R"("pid":123,)", ""),"missing key");
    reject(change(json,"123","123,\"extra\":1"),"extra key");
    reject(change(json,"123","123,\"pid\":124"),"duplicate key");
    for (const auto* pid : {"0","01","-1","1.5","4294967296","\"123\"","true","null"})
        reject(change(json,"123",pid),std::string("pid: ")+pid);
    for (const auto& user : {std::string{},std::string(81,'A'),std::string("../"),std::string("A B"),std::string("\xff")})
        reject(change(json,"MOCK",user),"invalid user");
    for (const auto* invalid : {"aaA","AXA","A/A","AA","AAAA"})
        reject(change(json,"AAA",invalid),"invalid hash");
    reject(change(json,"_05-","_0Z-"),"timestamp");
    reject(change(json,"/AAA","-AAA"),"generation separator");
    reject(change(report({}),"{}","[]"),"rows type");
    reject(change(json,"\"0\":","\"1\":"),"non-contiguous row keys");
    reject(change(json,moo,"null"),"row type");
    reject(change(json,"\"id\":","\"extra\":1,\"id\":"),"extra row key");
    reject(change(json,"\"id\":","\"id\":\"9\",\"id\":"),"duplicate row key");
    reject(change(json,"NASDAQ","OTHER"),"market");
    reject(change(json,"\"MOO\"","\"DAY\""),"kind");
    reject(change(json,"\"888\"","888"),"id type");
    for (const auto* id : {"","0","0888","-1","8x","123456789"})
        reject(change(json,"888",id),std::string("id: ")+id);
    reject(report({moo,moo}),"duplicate class");
    reject(report({moo,change(ny,"2840","888")}),"same class, different formats");
    reject(change(json,"Regular","Reg\nular"),"control character");
    reject(change(json,"Regular",std::string(241,'X')),"format length");
    for (const auto* sides : {"","SB","CB","CS","SS","BB","BSSC","BSX","bs","B S"})
        reject(report({ny,change(moo,"BS",sides)}),std::string("invalid second row: ")+sides);
    std::vector<std::string> rows;
    for (int i=1;i<=33;++i) rows.push_back(change(moo,"888",std::to_string(i)));
    reject(report(rows),"row count limit");
}
} // namespace

int main() {
    market_rows();
    bindings();
    catalog_presets();
    identity();
    malformed();
    selection();
    candidate_selection();
    limit_entries();
    single_routes();
    publication();
    std::printf("Auto exits: %d checks, %d failures\n",checks,failures);
    return failures ? 1 : 0;
}
