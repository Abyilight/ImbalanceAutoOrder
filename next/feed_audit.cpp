#include "feed_audit.h"
#include "offline_feed.h"
#include "preview_config.h"
#include <iostream>
#include <array>
#include <filesystem>
#include <fstream>
#include <set>
#include <tuple>

namespace {
constexpr size_t kReportLimit = 40;

// Strict offline comparison of normalized updates, not a snapshot or a
// certification of either provider. Arrival order across keys is irrelevant;
// corrections within a key retain their order and duplicate multiplicity.
using Key=std::tuple<std::string,std::string,std::string>; // Symbol, MarketTime, Type
using Values=std::tuple<std::string,long long,std::optional<double>,std::optional<double>,
                        std::optional<long long>,std::string>;
struct Stream {
    size_t updates=0, duplicates=0, view_only=0;
    std::set<std::string> symbols;
};
struct Venue {
    Stream streams[2];
    std::map<Key,std::array<std::vector<Values>,2>> events;
};

bool valid_utc(const std::string& utc) {
    constexpr std::string_view layout="0000-00-00T00:00:00.000Z";
    if (utc.size()!=layout.size()) return false;
    for (size_t i=0;i<utc.size();++i) {
        if (layout[i]=='0' ? utc[i]<'0' || utc[i]>'9' : layout[i]!=utc[i]) return false;
    }
    SYSTEMTIME date{};
    date.wYear=static_cast<WORD>(std::stoi(utc.substr(0,4)));
    date.wMonth=static_cast<WORD>(std::stoi(utc.substr(5,2)));
    date.wDay=static_cast<WORD>(std::stoi(utc.substr(8,2)));
    FILETIME time{};
    return SystemTimeToFileTime(&date,&time) && market::valid_market_time(utc.substr(11,12));
}

bool read_updates(const wchar_t* path, size_t side, Venue (&venues)[3], std::string& day) {
    const char* label=side?"Candidate":"Reference";
    std::ifstream input(std::filesystem::path(path),std::ios::binary);
    char buffer[8196];
    size_t number=0, bytes=0;
    while (input.getline(buffer,sizeof(buffer))) {
        ++number;
        const auto size=static_cast<size_t>(input.gcount());
        bytes+=size;
        if (input.eof() || !size || number>feed_audit::kMaxUpdates || bytes>feed_audit::kMaxUpdateBytes) {
            std::cerr<<label<<": incomplete final line or input limit exceeded\n";
            return false;
        }
        std::string line(buffer,size-1); // Drop delimiter; retain embedded NULs for rejection.
        if (number==1 && line.compare(0,3,"\xEF\xBB\xBF")==0) line.erase(0,3);
        if (!line.empty() && line.back()=='\r') line.pop_back();
        market::Row row;
        std::string error;
        if (line.size()>8192 || std::any_of(line.begin(),line.end(),[](unsigned char c){return c<32 || c>126;}) ||
            !feed_audit::parse_update(line,row,error) ||
            !market::primary_listing(row.symbol,row.mmid) || !market::valid_market_time(row.market_time) ||
            !valid_utc(row.capture_utc) || (!day.empty() && row.capture_utc.compare(0,10,day)!=0)) {
            std::cerr<<label<<": invalid primary update, time or capture date at line "<<number<<'\n';
            return false;
        }
        if (day.empty()) day=row.capture_utc.substr(0,10);
        auto& venue=venues[row.mmid=="Q"?0:row.mmid=="N"?1:2];
        auto& stream=venue.streams[side];
        ++stream.updates;
        if (market::display_only_symbol(row.symbol)) ++stream.view_only;
        stream.symbols.insert(row.symbol);
        venue.events[{row.symbol,row.market_time,row.auction_type}][side].emplace_back(
            row.side,row.size,row.auction,row.continuous,row.paired,row.auction_status);
    }
    if (!input.eof() || input.bad() || !number) {
        std::cerr<<label<<": empty, unreadable or oversized record\n";
        return false;
    }
    return true;
}

int compare_updates(const wchar_t* reference,const wchar_t* candidate) {
    std::error_code ec;
    if (std::filesystem::equivalent(reference,candidate,ec) || ec) {
        std::cerr<<"Two distinct readable captures are required\n";
        return 2;
    }
    Venue venues[3];
    std::string day;
    if (!read_updates(reference,0,venues,day) || !read_updates(candidate,1,venues,day)) return 2;
    bool complete_reference=true, equal=true;
    size_t printed=0;
    std::cout<<"Listing updates / UTC date "<<day<<'\n';
    for (size_t i=0;i<std::size(venues);++i) {
        auto& venue=venues[i];
        auto& a=venue.streams[0];
        auto& b=venue.streams[1];
        if (a.updates==a.view_only) complete_reference=false;
        size_t missing=0, extra=0, different=0, reordered=0, missing_symbols=0, extra_symbols=0;
        for (const auto& symbol:a.symbols) if (!b.symbols.count(symbol)) ++missing_symbols;
        for (const auto& symbol:b.symbols) if (!a.symbols.count(symbol)) ++extra_symbols;
        for (const auto& [key,pair]:venue.events) {
            const bool identical=pair[0]==pair[1];
            if (identical && pair[0].size()==1) continue;
            // Match equal values first so one missing repeat does not turn
            // all later same-time corrections into field differences.
            std::map<Values,std::array<size_t,2>> counts;
            for (size_t j=0;j<2;++j)
                for (const auto& value:pair[j])
                    if (++counts[value][j]>1) ++venue.streams[j].duplicates;
            if (identical) continue;
            size_t left=0, right=0;
            for (const auto& item:counts) {
                const auto& n=item.second;
                if (n[0]>n[1]) left+=n[0]-n[1]; else right+=n[1]-n[0];
            }
            const auto changed=(std::min)(left,right);
            missing+=left-changed;
            extra+=right-changed;
            different+=changed;
            if (!left && !right) ++reordered;
            if (printed++<kReportLimit)
                std::cout<<"  "<<std::get<0>(key)<<' '<<std::get<1>(key)<<" type="<<std::get<2>(key)<<" missing="<<left-changed
                         <<" extra="<<right-changed<<" changed="<<changed<<" reordered="<<(!left && !right)<<'\n';
        }
        if (missing || extra || different || reordered) equal=false;
        std::cout<<(i==0?"NASDAQ":i==1?"NYSE":"AMEX")<<" reference="<<a.updates<<" candidate="<<b.updates
                 <<" missing_symbols="<<missing_symbols<<" extra_symbols="<<extra_symbols
                 <<" missing_updates="<<missing<<" extra_updates="<<extra<<" changed="<<different
                 <<" reordered_groups="<<reordered<<" duplicates="<<a.duplicates<<'/'<<b.duplicates
                 <<" view_only="<<a.view_only<<'/'<<b.view_only<<'\n';
    }
    std::cout<<"Offline only. Capture alignment, independence, rejected inputs and upstream coverage are not verified.\n";
    if (!complete_reference) {
        std::cerr<<"Reference must include all three primary markets\n";
        return 2;
    }
    std::cout<<(equal?"UPDATE SETS MATCH\n":"UPDATE SETS DIFFER\n");
    return equal?0:1;
}

void list(const char* label, const std::vector<std::string>& values) {
    std::cout << label << " (" << values.size() << "):";
    for (size_t i = 0; i < (std::min)(kReportLimit, values.size()); ++i) std::cout << ' ' << values[i];
    if (kReportLimit < values.size()) std::cout << " ...";
    std::cout << '\n';
}
}

int wmain(int argc, wchar_t** argv) {
    if (argc==4 && std::wstring_view(argv[1])==L"--updates")
        return compare_updates(argv[2],argv[3]);
    if ((argc != 3 && argc != 4) || std::wstring_view(argv[1])==L"--updates") {
        std::cerr << "Usage: ImbalanceFeedAudit.exe <reference.txt> <candidate.txt> [preview_settings.ini]\n"
                     "       ImbalanceFeedAudit.exe --updates <reference.txt> <candidate.txt>\n";
        return 2;
    }
    feed_audit::Rows reference, candidate;
    std::string error;
    constexpr auto mode = market::ParseMode::offline_audit;
    // Audit accepts update logs as well as snapshots; the last row per symbol wins.
    if (!offline_feed::load(argv[1], reference, error, false, mode)) {
        std::cerr << "Reference: " << error << '\n';
        return 2;
    }
    if (!offline_feed::load(argv[2], candidate, error, false, mode)) {
        std::cerr << "Candidate: " << error << '\n';
        return 2;
    }
    preview_config::Config config;
    if (argc == 4 && preview_config::load(argv[3], config, error) != preview_config::LoadResult::loaded) {
        std::cerr << "Cannot read selected strategy: " << (error.empty() ? "settings file missing" : error) << '\n';
        return 2;
    }
    const auto result = feed_audit::compare(reference, candidate, config.strategies[config.selected].filter);
    std::cout << "Snapshot only: last row per symbol. Use --updates to compare three-market histories.\n";
    std::cout << "Reference symbols: " << reference.size() << "; candidate symbols: " << candidate.size() << '\n';
    list("Missing from candidate", result.missing);
    list("Extra in candidate", result.extra);
    std::cout << "Symbols with field differences: " << result.different.size() << '\n';
    for (size_t i = 0; i < (std::min)(kReportLimit, result.different.size()); ++i) {
        const auto& diff = result.different[i];
        std::cout << "  " << diff.symbol << ':';
        for (const char* field : diff.fields) std::cout << ' ' << field;
        std::cout << '\n';
    }
    if (result.different.size() > kReportLimit)
        std::cout << "  ... (" << result.different.size() - kReportLimit
                  << " more symbols with field differences)\n";
    list("Reference selected ranking", result.reference_top);
    list("Candidate selected ranking", result.candidate_top);
    std::cout << "Selected rankings: " << (result.reference_top == result.candidate_top ? "equal" : "different") << '\n';
    std::cout << (result.matches() ? "CAPTURES MATCH" : "CAPTURES DIFFER") << '\n'
              << "Offline comparison only. Capture alignment, provenance, completeness and packet recovery are not verified.\n";
    return result.matches() ? 0 : 1;
}
