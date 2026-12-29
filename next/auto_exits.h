#pragma once
#include "exit_setup.h"
#include "ppro_template_provider.h"
#include "day_guard.h"

namespace auto_exits {
using namespace exit_setup;

// A catalog item may be visible even without a shortcut. Only an explicit
// regular Sell may populate the exit plan, never the convertible short side.
struct Candidate {
    std::string id,source,sides,format;
    std::wstring buy,sell,short_sell;
    bool operator==(const Candidate& b) const {
        return id==b.id && source==b.source && sides==b.sides && format==b.format &&
               buy==b.buy && sell==b.sell && short_sell==b.short_sell;
    }
};

// Only a successful, fresh scan can be used by the runner. The disk report
// is for people; it never supplies authority, a name or a missing side.
struct Snapshot {
    Rows rows{};
    std::array<std::string,count> status{}, classes{};
    std::array<std::vector<Candidate>,count> candidates{};
    std::string error, user, generation;
    DWORD pid=0;
};

// Times are conservative exchange-policy limits, not prices, broker permissions
// or timestamps extracted from Keyboard Setup. No late offset-only exception.
// https://www.nasdaqtrader.com/Trader.aspx?id=OpenClose
// https://www.nyse.com/trade/auctions
inline int cutoff(int n,int close_second) {
    if (n==0) return exchange_calendar::kOpen*60-120;
    if (n==1) return exchange_calendar::kOpen*60-30;
    if (n==2) return close_second-300;
    if (n==3) return close_second-120;
    if (n%4<2) return exchange_calendar::kOpen*60-(n>=8 ? 5 : 0);
    return close_second-600;
}

// Only exact, named exchange routes. Never infer a class from a symbol,
// transfer bindings between markets, or substitute a D-quote or floor broker.
inline bool supported(int n,const std::string& format) {
    static constexpr const char* routes[][3]={
        {"NSDQ %Side% NSDQ MOO Regular OnOpen",nullptr,nullptr},
        {"NSDQ %Side% NSDQ LOO %RefSide% Regular OnOpen","NSDQ %Side% NSDQ LOO %RefSide% ImbalanceOnly OnOpen",nullptr},
        {"NSDQ %Side% NSDQ MOC DAY",nullptr,nullptr},
        {"NSDQ %Side% NSDQ LOC %RefSide% Regular DAY","NSDQ %Side% NSDQ LOC %RefSide% ImbalanceOnly DAY",nullptr},
        {"NYSE %Side% NYSE MOO OnOpen",nullptr,nullptr},
        {"NYSE %Side% NYSE LOO %RefSide% OnOpen",nullptr,nullptr},
        {"NYSE %Side% NYSE MOC Regular DAY",nullptr,nullptr},
        {"NYSE %Side% NYSE LOC %RefSide% Regular DAY","NYSE %Side% NYSE LOC %RefSide% DAY",nullptr},
        {"NYSE %Side% NYSEAmerican(AMEX) MOO OnOpen",nullptr,nullptr},
        {"NYSE %Side% NYSEAmerican(AMEX) LOO %RefSide% OnOpen",nullptr,nullptr},
        {"NYSE %Side% NYSEAmerican(AMEX) MOC DAY","ARCA %Side% PO+ MOC DAY",nullptr},
        {"NYSE %Side% NYSEAmerican(AMEX) LOC %RefSide% DAY",nullptr,nullptr}
    };
    static_assert(std::size(routes)==count);
    for (const auto* option:routes[n]) if (option && format==option) return true;
    return false;
}

// Presets are pinned to the inspected 0.54 catalog, not just the name of a
// gateway. For NYSE there is no matching ordinary LOC in this catalog.
inline bool catalog_match(int n,const std::string& id,const std::string& format) {
    if (n==0 && id=="887") return format=="NSDQ %Side% NSDQ MOO ImbalanceOnly OnOpen";
    if (!supported(n,format)) return false;
    switch (n) {
    case 0: return id=="888";
    case 1: return id==(format.find(" ImbalanceOnly ")!=format.npos ? "882" : "883");
    case 2: return id=="886";
    case 3: return id==(format.find(" ImbalanceOnly ")!=format.npos ? "880" : "881");
    case 4: return id=="2841";
    case 5: return id=="2842";
    case 6: return id=="2840";
    case 8: return id=="2688";
    case 9: return id=="2689";
    case 10: return id==(format.rfind("ARCA ",0)==0 ? "794" : "2687");
    case 11: return id=="2690";
    default: return false;
    }
}

inline std::string value(const order_acceptance::Json& obj,const char* key,
                         order_acceptance::Json::Kind kind=order_acceptance::Json::Kind::text) {
    const auto* field=obj.field(key);
    return field && field->kind==kind ? field->value : std::string{};
}

inline bool class_id(const std::string& id) {
    return !id.empty() && id.size()<=8 && id.front()!='0' && id.find_first_not_of("0123456789")==id.npos;
}

inline bool valid_generation(const std::string& s) {
    return ppro_template_provider::valid_catalog_generation(s);
}

inline bool matches(const Snapshot& scan,DWORD pid,const std::string& user,const std::string& day_generation) {
    if (!scan.error.empty() || !pid || scan.pid!=pid || scan.user!=user || user.empty() ||
        !valid_generation(scan.generation) || day_generation.rfind(scan.generation+"/",0)!=0) return false;
    const auto suffix=day_generation.substr(scan.generation.size()+1);
    const auto slash=suffix.find('/');
    return slash!=suffix.npos && class_id(suffix.substr(0,slash)) && suffix.substr(0,slash)==suffix.substr(slash+1);
}

inline bool same(const Snapshot& a,const Snapshot& b) {
    return a.error.empty() && b.error.empty() && a.pid && a.pid==b.pid && a.generation==b.generation &&
           a.user==b.user && a.classes==b.classes && a.status==b.status && a.rows==b.rows &&
           a.candidates==b.candidates;
}

inline std::wstring widen(const std::string& name) { return {name.begin(),name.end()}; }

inline bool accept(const std::string& output,DWORD code,int close_second,Snapshot& result) {
    using order_acceptance::Json;
    result={};
    result.error="unavailable";
    Json root;
    if (output.size()>4096 || !order_acceptance::JsonReader(output).read(root) || root.kind!=Json::Kind::object) return false;
    if (code) {
        const auto error=value(root,"error");
        if (error=="profile" || error=="changed") result.error=error;
        return false;
    }
    if (close_second!=exchange_calendar::kClose*60 && close_second!=exchange_calendar::kEarlyClose*60) return false;
    const auto* entries=root.field("rows");
    const auto pid=value(root,"pid",Json::Kind::integer);
    Snapshot scan;
    scan.user=value(root,"user");
    scan.generation=value(root,"generation");
    if (root.fields.size()!=5 || value(root,"schema")!="next-ppro-auction-v1" ||
        !entries || entries->kind!=Json::Kind::object || entries->fields.size()>32 ||
        !valid_generation(scan.generation) || scan.user.empty() || scan.user.size()>80 ||
        scan.user.find_first_not_of("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_-")!=scan.user.npos ||
        pid.empty() || pid.size()>10 || pid=="0" || (pid.size()==10 && pid>"4294967295")) return false;
    scan.pid=static_cast<DWORD>(std::strtoull(pid.c_str(),nullptr,10));
    for (int n=0;n<count;++n) {
        scan.status[n]="missing";
        scan.rows[n][2]=widen(auto_live_window::format_time(cutoff(n,close_second)));
    }
    std::set<std::pair<std::string,std::string>> seen;
    std::map<std::string,std::string> formats;
    for (size_t i=0;i<entries->fields.size();++i) {
        const auto* row=entries->field(std::to_string(i).c_str());
        if (!row || row->kind!=Json::Kind::object) return false;
        const bool builtin=row->field("source")!=nullptr;
        if (row->fields.size()!=(builtin ? 6u : 5u) || (builtin && value(*row,"source")!="preset")) return false;
        const auto venue=value(*row,"market"), kind=value(*row,"kind"), id=value(*row,"id");
        const auto format=value(*row,"format"), sides=value(*row,"sides");
        int n=0;
        while (n<count && (venue!=venues[n/4] || kind!=kinds[n%4])) ++n;
        if (n==count || !class_id(id) || !seen.emplace(venue,id).second ||
            format.empty() || format.size()>240 || ascii(widen(format))!=format ||
            (sides!="B" && sides!="S" && sides!="C" && sides!="BS" && sides!="BC" && sides!="SC" && sides!="BSC")) return false;
        if (!formats.emplace(id,format).second && formats.at(id)!=format) return false;
        auto& status=scan.status[n];
        // A class string with %Side% is not evidence for S. The supported
        // US catalog preset side mask is BC. Never combine separate sources.
        if (builtin && (sides!="BC" || !catalog_match(n,id,format))) return false;
        if (!builtin && !supported(n,format)) {
            if (status=="missing") status="invalid";
            continue;
        }
        auto name=format;
        if (const auto ref=name.find(" %RefSide%"); ref!=name.npos) name.erase(ref,10);
        const auto pos=name.find("%Side%");
        Candidate item{id,builtin ? "preset" : "saved",sides,format,{},{},{}};
        if (sides.find('S')!=sides.npos) item.sell=widen(std::string(name).replace(pos,6,"Sell"));
        if (sides.find('B')!=sides.npos) item.buy=widen(std::string(name).replace(pos,6,"Buy"));
        if (sides.find('C')!=sides.npos) item.short_sell=widen(std::string(name).replace(pos,6,"Sell->Short"));
        scan.candidates[n].push_back(item);
        if (builtin) continue;
        auto& fields=scan.rows[n];
        if (!scan.classes[n].empty() || status=="ambiguous") {
            status="ambiguous";
            scan.classes[n].clear();
            fields[0].clear();
            fields[1].clear();
            continue;
        }
        scan.classes[n]=id;
        fields[0]=item.sell;
        fields[1]=item.buy;
        // C means Sell->Short, not the ordinary Sell used to reduce a position.
        if (fields[0].empty()) status=sides.find('C')!=sides.npos ? "no_sell" : "unbound";
        else if (fields[1].empty()) status="no_buy";
        else status=check(n,fields) ? "invalid" : "ready";
    }
    for (int n=0;n<count;++n) {
        auto& choices=scan.candidates[n];
        if (choices.empty()) continue;
        std::sort(choices.begin(),choices.end(),[](const Candidate& a,const Candidate& b) {
            if (a.source!=b.source) return a.source=="saved";
            return a.id<b.id;
        });
        if (scan.status[n]!="missing") continue;
        if (choices.size()>1) { scan.status[n]="preset_many"; continue; }
        scan.status[n]="preset_only";
        scan.classes[n]=choices.front().id;
        scan.rows[n][1]=choices.front().buy;
    }
    result=std::move(scan);
    return true;
}

// Select one complete catalog record. Never stitch a Sell from one class
// onto a Buy from a different class, even if their labels look identical.
inline bool select_candidate(Snapshot& scan,int n,const std::string& id) {
    if (n<0 || n>=count) return false;
    const auto wanted=id; // may alias scan.classes[n]
    auto& row=scan.rows[n];
    row[0].clear();
    row[1].clear();
    scan.classes[n].clear();
    const auto& choices=scan.candidates[n];
    auto& status=scan.status[n];
    status=choices.empty() ? "missing" : "unselected";
    if (!scan.error.empty() || !class_id(wanted)) return false;
    const Candidate* item=nullptr;
    for (const auto& choice:choices) if (choice.id==wanted) {
        if (item) return false;
        item=&choice;
    }
    if (!item) return false;
    scan.classes[n]=wanted;
    row[0]=item->sell;
    row[1]=item->buy;
    if (item->source=="preset") status="preset_only";
    else if (item->source!="saved") status="invalid";
    else if (row[0].empty()) status=item->short_sell.empty() ? "unbound" : "no_sell";
    else if (row[1].empty()) status="no_buy";
    else status=check(n,row) ? "invalid" : "ready";
    return true;
}

inline const Candidate* chosen(const Snapshot& scan,int n) {
    if (n<0 || n>=count || scan.classes[n].empty()) return nullptr;
    const Candidate* found=nullptr;
    for (const auto& c:scan.candidates[n]) if (c.id==scan.classes[n]) {
        if (found) return nullptr;
        found=&c;
    }
    return found;
}

enum class SelectionCheck { current_process, scheduled_wake };

// Rebind IDs against the new probe, never take an order name from the UI.
// A selection is scoped to the exact profile, source, format, sides and cutoff.
inline bool apply_selection(Snapshot& fresh,const Snapshot& pinned,const Selection& selected,
                            SelectionCheck scope=SelectionCheck::current_process) {
    if (!fresh.error.empty() || !pinned.error.empty() || !fresh.pid || !pinned.pid ||
        fresh.user.empty() || fresh.user!=pinned.user) return false;
    if (scope==SelectionCheck::scheduled_wake) {
        if (!ppro_template_provider::same_scheduled_catalog(fresh.generation,pinned.generation)) return false;
    } else if (fresh.pid!=pinned.pid || !valid_generation(fresh.generation) ||
               fresh.generation!=pinned.generation) return false;
    Snapshot resolved=fresh;
    for (int n=0;n<count;++n) if (selected[n]) {
        const auto* expected=chosen(pinned,n);
        if (!expected || !select_candidate(resolved,n,expected->id)) return false;
        const auto* current=chosen(resolved,n);
        if (!current || !(*current==*expected) || resolved.rows[n]!=pinned.rows[n] ||
            resolved.status[n]!=pinned.status[n]) return false;
    }
    fresh=std::move(resolved);
    return true;
}

// Exact Nasdaq BC candidate with an independently usable Buy. This is
// capability only; the saved direction and held quantity are checked later.
inline bool cover_available(const Snapshot& scan,int n) {
    if (n!=3 || !scan.error.empty() || !scan.rows[n][0].empty()) return false;
    const auto* c=chosen(scan,n);
    if (!c || !catalog_match(n,c->id,c->format) || c->buy!=scan.rows[n][1]) return false;
    const bool exact=(c->id=="880" && ascii(c->buy)==auction_exit::kLocImbalanceBuy &&
        c->short_sell==L"NSDQ Sell->Short NSDQ LOC ImbalanceOnly DAY") ||
        (c->id=="881" && ascii(c->buy)==auction_exit::kLocRegularBuy &&
        c->short_sell==L"NSDQ Sell->Short NSDQ LOC Regular DAY");
    return exact && c->sides=="BC" && c->sell.empty() &&
           ((c->source=="saved" && scan.status[n]=="no_sell") ||
            (c->source=="preset" && scan.status[n]=="preset_only"));
}

inline int index_for(std::string_view market,std::string_view kind) {
    for (int n=0;n<count;++n) if (market==venues[n/4] && kind==kinds[n%4]) return n;
    return -1;
}

inline bool bind_exit(const Snapshot& scan,auto_live::Plan& plan,std::string& issue) {
    if (!plan.continuous_entry()) { issue="Only Limit DAY and Limit IOC can open positions."; return false; }
    return day_guard::resolve_exit(plan,issue,[&](const std::string& section,int start,
                                                auction_exit::Plan& selected,std::string& why) {
        int n=0;
        while (n<count && scope(n)!=section) ++n;
        why="No verified PPro8 Sell and Buy pair.";
        if (n==count || !scan.error.empty() || !class_id(scan.classes[n])) return false;
        const bool cover=plan.filter.side=="S" && plan.exit_kind=="LOC" &&
                         scan.pid && !scan.user.empty() && valid_generation(scan.generation) &&
                         cover_available(scan,n);
        if (!cover && (scan.status[n]!="ready" || check(n,scan.rows[n]))) return false;
        const auto& row=scan.rows[n];
        const int end=seconds(row);
        if (end!=cutoff(n,plan.auction_second) || end<=start) {
            why="Check the auction cutoff and trading window.";
            return false;
        }
        if (cover) selected.cover_class=scan.classes[n];
        selected.sell=ascii(row[0]);
        selected.buy=ascii(row[1]);
        selected.kind=kinds[n%4];
        selected.cutoff=end;
        why.clear();
        return true;
    });
}

inline bool scan_current(const std::filesystem::path& dir,const std::atomic_bool& stop,int close_second,Snapshot& result) {
    result={};
    result.error="unavailable";
    std::filesystem::path shell;
    std::wstring command;
    if (stop || !ppro_template_provider::probe_base(dir,shell,command)) return false;
    std::string output;
    DWORD code=2;
    return ppro_template_provider::capture(shell,command+L" -Auction",stop,output,code) &&
           !stop && accept(output,code,close_second,result);
}

inline constexpr char report_header[]="; Imbalance Next R64 - automatic PPro8 exit report (not an input)";
inline std::string report(const Snapshot& scan) {
    std::ostringstream out;
    out << report_header << "\r\n"
        << "; Last successful scan only. No names, sides or permissions are inferred from this file.\r\n"
        << "; Cutoffs are market-policy ceilings in Eastern time, exclusive. Broker times may be earlier.\r\n"
        << "; saved = keyboard binding; preset = catalog without binding. Paired exits require ready.\r\n"
        << "; Next never uses Sell->Short to close longs. Only verified Nasdaq LOC Buy can cover a short-only BC plan.\r\n";
    for (int n=0;n<count;++n) {
        out << "\r\n[" << scope(n) << "]\r\n; " << scan.status[n];
        if (!scan.classes[n].empty()) out << " / class " << scan.classes[n];
        out << "\r\n";
        for (int field=0;field<3;++field) out << key(n,field) << "=" << ascii(scan.rows[n][field]) << "\r\n";
        for (const auto& choice:scan.candidates[n]) {
            out << "; " << choice.source << " #" << choice.id << " " << choice.sides << ": " << choice.format << "\r\n";
            if (!choice.short_sell.empty()) out << "; NOT a regular Sell: " << ascii(choice.short_sell) << "\r\n";
        }
    }
    return out.str();
}

// Never replace a previous version's hand-authored settings, or a reparse
// point. A stale/unwritable report has no bearing on live template checks.
inline bool publish(const std::filesystem::path& dir,const Snapshot& scan) {
    if (!scan.error.empty() || !scan.pid || !valid_generation(scan.generation)) return false;
    const auto file=dir / L"auction_exit.ini";
    const auto data=report(scan);
    const auto attr=GetFileAttributesW(file.c_str());
    const bool exists=attr!=INVALID_FILE_ATTRIBUTES;
    if (!exists && GetLastError()!=ERROR_FILE_NOT_FOUND) return false;
    ppro_template_provider::Handle source;
    if (exists) {
        if (attr & (FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY)) return false;
        source.value=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,
                                 OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if (source.value==INVALID_HANDLE_VALUE) return false;
        char bytes[16385];
        DWORD length=0;
        if (!ReadFile(source.value,bytes,sizeof(bytes),&length,nullptr) || length>=sizeof(bytes)) return false;
        const std::string_view original(bytes,length);
        if (original.rfind(report_header,0)!=0) return false;
        if (original==data) return true;
    }
    const auto tmp=dir / (L"auction_exit."+std::to_wstring(GetCurrentProcessId())+L"."+
        std::to_wstring(GetCurrentThreadId())+L"."+std::to_wstring(GetTickCount64())+L".tmp");
    ppro_template_provider::Handle out;
    out.value=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (out.value==INVALID_HANDLE_VALUE) return false;
    DWORD written=0;
    const bool ok=WriteFile(out.value,data.data(),static_cast<DWORD>(data.size()),&written,nullptr) &&
                  written==data.size() && FlushFileBuffers(out.value);
    out.reset();
    source.reset(); // MoveFileEx cannot replace an open destination on all Windows filesystems.
    if (ok && MoveFileExW(tmp.c_str(),file.c_str(),MOVEFILE_WRITE_THROUGH|(exists?MOVEFILE_REPLACE_EXISTING:0))) return true;
    DeleteFileW(tmp.c_str());
    return false;
}

inline bool read(const std::filesystem::path& dir,const std::atomic_bool& stop,int close_second,Snapshot& result) {
    if (!scan_current(dir,stop,close_second,result)) return false;
    if (!stop) publish(dir,result);
    return !stop;
}
} // namespace auto_exits
