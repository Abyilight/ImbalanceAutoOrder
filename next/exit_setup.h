#pragma once
#include "auction_exit.h"
#include <array>

// Local, fixed-scope editor. It has no gateway, runner, order or ledger access.
namespace exit_setup {
constexpr const char* venues[] = {"NASDAQ","NYSE","AMEX"};
constexpr const char* kinds[] = {"MOO","LOO","MOC","LOC"};
constexpr int count = 12;
using Row = std::array<std::wstring,3>;
using Rows = std::array<Row,count>;
using Selection = std::array<bool,count>;

inline std::string scope(int n) { return std::string(venues[n/4]) + "." + kinds[n%4]; }
inline std::string key(int n, int field) {
    return std::string(n%4 < 2 ? "open_" : "close_") + (field == 0 ? "sell" : field == 1 ? "buy" : "cutoff_et");
}
inline std::string ascii(const std::wstring& s) {
    if (std::any_of(s.begin(),s.end(),[](wchar_t c){return c < 32 || c > 126;})) return {};
    std::string result;
    for (const auto ch : s) result.push_back(static_cast<char>(ch));
    return result;
}

enum class Error { none, blank, sell, buy, route, cutoff, sequence, file, stale };
struct Issue {
    Error error = Error::none;
    int row = 0, field = 0;
    explicit operator bool() const { return error != Error::none; }
};

inline int seconds(const Row& row) {
    std::wstring_view input(row[2]);
    const int t = auto_live_window::read_time(input);
    return input.empty() ? t : -1;
}

inline Issue check(int n, const Row& row) {
    const bool opening = n%4 < 2;
    if (row == Row{}) return {Error::blank,n};
    const auto sell = ascii(row[0]), buy = ascii(row[1]);
    if (auction_exit::template_kind(sell,"sell",opening) != kinds[n%4]) return {Error::sell,n};
    if (auction_exit::template_kind(buy,"buy",opening) != kinds[n%4]) return {Error::buy,n,1};
    if (!auction_exit::paired_route(sell,buy)) return {Error::route,n,1};
    const int t = seconds(row);
    if (t <= 0 || t > (opening ? exchange_calendar::kOpen : exchange_calendar::kClose)*60)
        return {Error::cutoff,n,2};
    return {};
}

inline int deadline(const Rows& rows,int n,int close_second) {
    return auction_exit::deadline(venues[n/4],n%4<2,n%2!=0,seconds(rows[n]),close_second);
}

inline Issue first_issue(const Rows& rows, const Selection& selected,int close_second=exchange_calendar::kClose*60) {
    for (int n=0;n<count;++n) if (selected[n]) {
        if (const auto issue = check(n,rows[n])) return issue;
        if (n%2 && selected[n-1] && seconds(rows[n])<=deadline(rows,n-1,close_second)) return {Error::sequence,n,2};
    }
    return {};
}

class Document {
    std::filesystem::path file_;
    std::string original_;
    std::array<std::map<std::string,size_t>,count> positions_;
    std::array<size_t,count> ends_{};

    static bool read(const std::filesystem::path& path,std::string& data) {
        const auto attr = GetFileAttributesW(path.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES || (attr & (FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))) return false;
        std::ifstream f(path,std::ios::binary);
        if (!f) return false;
        data.resize(32769);
        f.read(data.data(),static_cast<std::streamsize>(data.size()));
        data.resize(static_cast<size_t>(f.gcount()));
        return f.eof() && !f.bad() && data.find_first_of("\0\x1a",0,2)==std::string::npos;
    }

    std::string render(const Rows& rows) const {
        // Offsets are in the original byte stream. Preserve all untouched lines, including comments.
        std::map<size_t,std::pair<size_t,std::string>> changes;
        const std::string eol = original_.find("\r\n")==std::string::npos ? "\n" : "\r\n";
        std::string new_sections;
        for (int n=0;n<count;++n) if (rows[n] != initial[n]) {
            std::string extra;
            if (!ends_[n]) extra = "[" + scope(n) + "]" + eol;
            for (int f=0;f<3;++f) {
                const auto field = key(n,f);
                const auto value = field + "=" + ascii(rows[n][f]);
                const auto it = positions_[n].find(field);
                if (it==positions_[n].end()) extra += value + eol;
                else {
                    const auto begin = it->second;
                    auto end = original_.find_first_of("\r\n",begin);
                    if (end == std::string::npos) end = original_.size();
                    changes[begin] = {end-begin,value};
                }
            }
            if (!ends_[n]) new_sections += eol + extra;
            else if (!extra.empty()) {
                const size_t pos = ends_[n];
                if (pos && original_[pos-1]!='\n') extra = eol + extra;
                changes[pos].second += extra;
            }
        }
        auto result = original_;
        for (auto it=changes.rbegin();it!=changes.rend();++it)
            result.replace(it->first,it->second.first,it->second.second);
        return result + new_sections;
    }
public:
    Rows initial{};
    bool open(const std::filesystem::path& directory) {
        *this = Document{};
        file_ = directory / L"auction_exit.ini";
        if (!read(file_,original_)) return false;
        int section = -1;
        size_t bytes = 0;
        for (size_t pos=0;pos<original_.size();) {
            auto end = original_.find('\n',pos);
            if (end==std::string::npos) end=original_.size();
            auto line=original_.substr(pos,end-pos);
            const auto begin=pos;
            pos=end+1;
            if (!line.empty() && line.back()=='\r') line.pop_back();
            bytes+=line.size()+1;
            if (bytes>16384 || line.find('\r')!=std::string::npos) return false;
            line=market::trim(line);
            if (line.empty() || line[0]==';' || line[0]=='#') continue;
            if (line[0]=='[') {
                if (section>=0) ends_[section]=begin;
                section=-1;
                for (int n=0;n<count;++n) if (line=="["+scope(n)+"]") {
                    if (ends_[n]) return false;
                    section=n;
                    ends_[n]=original_.size();
                    break;
                }
            } else if (section>=0) {
                const auto eq=line.find('=');
                const auto field=market::trim(line.substr(0,eq));
                if (eq==std::string::npos || !positions_[section].emplace(field,begin).second) return false;
                for (int f=0;f<3;++f) if (field==key(section,f)) {
                    const auto value=market::trim(line.substr(eq+1));
                    initial[section][f].assign(value.begin(),value.end());
                }
            }
        }
        return true;
    }

    Issue save(Rows rows,const Selection& selected,int close_second=exchange_calendar::kClose*60) const {
        for (int n=0;n<count;++n) if (rows[n]!=initial[n] && rows[n]!=Row{}) {
            if (const auto issue=check(n,rows[n])) return issue;
            const auto formatted=auto_live_window::format_time(seconds(rows[n]));
            rows[n][2].assign(formatted.begin(),formatted.end());
        }
        for (int n=1;n<count;n+=2)
            if (selected[n] && selected[n-1] && !check(n,rows[n]) && !check(n-1,rows[n-1]) &&
                seconds(rows[n])<=deadline(rows,n-1,close_second)) return {Error::sequence,n,2};
        std::string latest;
        if (!read(file_,latest) || latest!=original_) return {Error::stale};
        if (rows==initial) return {};
        const auto data=render(rows);
        wchar_t tmp[MAX_PATH]{};
        if (!GetTempFileNameW(file_.parent_path().c_str(),L"iex",0,tmp)) return {Error::file};
        struct Cleanup { const wchar_t* path; ~Cleanup() { if (path) DeleteFileW(path); } } cleanup{tmp};
        const auto backup=std::wstring(tmp)+L".auction_exit.bak";
        if (GetFileAttributesW(backup.c_str())!=INVALID_FILE_ATTRIBUTES) return {Error::file};
        const HANDLE output=CreateFileW(tmp,GENERIC_WRITE,0,nullptr,TRUNCATE_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if (output==INVALID_HANDLE_VALUE) return {Error::file};
        DWORD written=0;
        const bool ok=WriteFile(output,data.data(),static_cast<DWORD>(data.size()),&written,nullptr)
            && written==data.size() && FlushFileBuffers(output);
        CloseHandle(output);
        if (!ok) return {Error::file};
        // Re-read the staged bytes through the production parser before swapping files.
        for (int n=0;n<count;++n) if (rows[n]!=initial[n]) {
            auction_exit::Plan plan;
            std::string why;
            const bool loaded=auction_exit::load_checked(tmp,scope(n),n%4<2,0,plan,why);
            if (rows[n]==Row{}) {
                if (loaded || why.find("Missing:")!=0) return {Error::file,n};
            } else if (!loaded || plan.kind!=kinds[n%4] || plan.sell!=ascii(rows[n][0]) ||
                       plan.buy!=ascii(rows[n][1]) || plan.cutoff!=seconds(rows[n])) return {Error::file,n};
        }
        if (!read(file_,latest) || latest!=original_) return {Error::stale};
        if (!ReplaceFileW(file_.c_str(),tmp,backup.c_str(),0,nullptr,nullptr)) return {Error::file};
        cleanup.path=nullptr;
        return {};
    }
};
} // namespace exit_setup
