#pragma once

#include "auto_live_window.h"
#include "exchange_calendar.h"
#include "trading_desk.h"
#include <algorithm>
#include <climits>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <set>
#include <shlwapi.h>
#include <xmllite.h>

#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "xmllite.lib")

namespace auction_exit {

inline constexpr char kLocImbalanceBuy[] = "NSDQ Buy NSDQ LOC ImbalanceOnly DAY";
inline constexpr char kLocRegularBuy[] = "NSDQ Buy NSDQ LOC Regular DAY";

struct Plan {
    bool requested = false;
    std::string sell, buy, kind;
    int cutoff = -1;
    std::optional<double> aggressive_pct;
    // Populated only by a fresh, class-pinned Nasdaq LOC scan. A missing
    // ordinary Sell alone never means the template can be used for covers.
    std::string cover_class{};
    bool cover_only() const { return !cover_class.empty(); }
    bool exact_cover() const {
        return requested && kind=="LOC" && sell.empty() &&
               ((cover_class=="880" && buy==kLocImbalanceBuy) ||
                (cover_class=="881" && buy==kLocRegularBuy));
    }
    bool enabled() const { return !kind.empty(); }
    bool limit() const { return kind == "LOO" || kind == "LOC"; }
};

// Shared by the editor and the live plan. This caps a configured deadline;
// it never supplies a missing cutoff or extends a shorter broker window.
inline int deadline(const std::string& venue,bool opening,bool limit,int configured,int auction_second) {
    if (venue!="NASDAQ" || limit) return configured;
    const int last=opening ? (exchange_calendar::kOpen-2)*60 : auction_second-5*60;
    return (std::min)(configured,last);
}

inline std::string template_kind(const std::string& name, const char* side, bool opening) {
    if (name.empty() || name.size() > 240 || market::trim(name) != name ||
        std::any_of(name.begin(), name.end(), [](unsigned char ch) { return ch < 32 || ch > 126; })) return {};
    std::istringstream words(live_order::ascii_lower(name));
    std::string gateway, verb, destination, kind, token;
    if (!(words >> gateway >> verb >> destination >> kind) || verb != side) return {};
    if (kind != (opening ? "loo" : "loc") && kind != (opening ? "moo" : "moc")) return {};
    while (words >> token) {
        if (token == "anon" || token == "imbalanceonly" || token == "regular" ||
            (opening ? token == "onopen" : token == "onclose" || token == "day")) continue;
        return {};
    }
    for (auto& ch : kind) ch = static_cast<char>(ch - 'a' + 'A');
    return kind;
}

// Use the exact same, case-sensitive gateway / destination test in setup and at arm time.
inline bool paired_route(const std::string& sell, const std::string& buy) {
    const auto route=[](const std::string& name) {
        std::istringstream words(name);
        std::string gateway,side,destination;
        words >> gateway >> side >> destination;
        return std::make_pair(gateway,destination);
    };
    return route(sell) == route(buy);
}

inline bool load_checked(const std::filesystem::path& path, const std::string& market_name, bool opening,
                         int window_start, Plan& plan, std::string& issue) {
    issue = "Cannot read auction_exit.ini.";
    std::ifstream file(path);
    if (!file) return false;
    issue = "Malformed, duplicate or oversized auction_exit.ini fields.";
    const auto scope = "[" + market_name + "]";
    const std::string prefix = opening ? "open_" : "close_";
    std::map<std::string, std::string> fields;
    std::string section, line;
    bool seen_scope = false;
    size_t bytes = 0;
    while (std::getline(file, line)) {
        bytes += line.size() + 1;
        if (bytes > 16384) return false;
        line = market::trim(line);
        if (line.empty() || line.front() == ';' || line.front() == '#') continue;
        if (line.front() == '[') {
            if (line == scope && seen_scope) return false;
            if (line == scope) seen_scope = true;
            section = line;
            continue;
        }
        if (section != scope) continue;
        const auto equals = line.find('=');
        if (equals == std::string::npos ||
            !fields.emplace(market::trim(line.substr(0, equals)), market::trim(line.substr(equals + 1))).second)
            return false;
    }
    if (!file.eof()) return false;
    plan.sell = fields[prefix + "sell"];
    plan.buy = fields[prefix + "buy"];
    plan.kind = template_kind(plan.sell, "sell", opening);
    issue.clear();
    for (const auto* key : {"sell", "buy", "cutoff_et"})
        if (fields[prefix + key].empty()) issue += " " + prefix + key;
    if (!issue.empty()) { issue = "Missing:" + issue; return false; }
    if (plan.kind.empty() || plan.kind != template_kind(plan.buy, "buy", opening)) {
        issue = "Check " + prefix + "sell and " + prefix + "buy: require matching " +
                (opening ? "MOO or LOO." : "MOC or LOC.");
        return false;
    }
    const auto time = fields[prefix + "cutoff_et"];
    std::wstring parsed(time.begin(), time.end());
    std::wstring_view input(parsed);
    plan.cutoff = auto_live_window::read_time(input);
    if (!input.empty() || plan.cutoff <= window_start ||
        plan.cutoff > (opening ? exchange_calendar::kOpen : exchange_calendar::kClose) * 60) {
        issue = "Check " + prefix + "cutoff_et: use Eastern HH:MM:SS after window start and no later than auction.";
        return false;
    }
    return true;
}

inline bool load(const std::filesystem::path& path, const std::string& market_name, bool opening,
                 int window_start, Plan& plan) {
    std::string issue;
    return load_checked(path, market_name, opening, window_start, plan, issue);
}

struct Xml {
    std::wstring name, text;
    std::map<std::wstring, std::wstring> attributes;
    std::vector<Xml> children;
    std::wstring attribute(const wchar_t* field) const {
        const auto found = attributes.find(field);
        return found == attributes.end() ? L"" : found->second;
    }
    const Xml* only(const wchar_t* label) const {
        const Xml* result = nullptr;
        for (const auto& child : children) {
            if (child.name != label) continue;
            if (result) return nullptr;
            result = &child;
        }
        return result;
    }
};

struct Release {
    void operator()(IUnknown* object) const { if (object) object->Release(); }
};

// A failed query is not evidence of an empty book, even on a raw report
// without a Response wrapper. Check nested feed acknowledgements too.
inline const wchar_t* local_name(const std::wstring& name) {
    const auto colon = name.rfind(L':');
    return name.c_str() + (colon == std::wstring::npos ? 0 : colon + 1);
}

inline bool valid_xml_status(const Xml& node) {
    const auto name = local_name(node.name);
    if (!_wcsicmp(name,L"Success"))
        return node.children.empty() && node.text == L"true";
    if (!_wcsicmp(name,L"Errors") || !_wcsicmp(name,L"Error"))
        return node.children.empty() && node.text.empty() && node.attributes.empty();
    return true;
}

inline bool parse_xml(const order_acceptance::Reply& reply, Xml& root, bool* shadow=nullptr) {
    if (shadow) *shadow=false;
    if (!reply.framed || reply.status != 200 || reply.body.empty() || reply.body.size() > live_order::kReportBytes) return false;
    std::unique_ptr<IStream, Release> source(SHCreateMemStream(
        reinterpret_cast<const BYTE*>(reply.body.data()), static_cast<UINT>(reply.body.size())));
    IXmlReader* handle = nullptr;
    if (!source || FAILED(CreateXmlReader(__uuidof(IXmlReader), reinterpret_cast<void**>(&handle), nullptr))) return false;
    std::unique_ptr<IXmlReader, Release> reader(handle);
    if (FAILED(reader->SetProperty(XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit)) ||
        FAILED(reader->SetProperty(XmlReaderProperty_MaxElementDepth, 12)) ||
        FAILED(reader->SetInput(source.get()))) return false;
    // Bound the expanded tree as well as the input byte count.
    size_t nodes = 0, attributes = 0;
    std::vector<Xml*> stack{&root};
    HRESULT status;
    XmlNodeType type{};
    while ((status = reader->Read(&type)) == S_OK) {
        const wchar_t* value = nullptr;
        if (type == XmlNodeType_Element) {
            if (FAILED(reader->GetQualifiedName(&value, nullptr))) return false;
            if (++nodes > 65536) return false;
            auto& node = stack.back()->children.emplace_back();
            node.name = value;
            const bool empty = reader->IsEmptyElement() != FALSE;
            HRESULT attr = reader->MoveToFirstAttribute();
            for (; attr == S_OK; attr = reader->MoveToNextAttribute()) {
                if (FAILED(reader->GetQualifiedName(&value, nullptr))) return false;
                if (++attributes > 350000 || node.attributes.size() >= 128) return false;
                const std::wstring key(value);
                if (FAILED(reader->GetValue(&value, nullptr)) || !node.attributes.emplace(key, value).second) return false;
                const auto label = local_name(key);
                if (!_wcsicmp(label,L"Success") && wcscmp(value,L"true")) return false;
                if ((!_wcsicmp(label,L"Errors") || !_wcsicmp(label,L"Error")) && *value) return false;
                // Reject shadow fields for identity and execution data, not unrelated extensions.
                for (const auto* field : {L"Success",L"Errors",L"Error",L"Symbol",L"Side",L"Account",L"OrderNumber",L"RequestID",
                        L"OrderState",L"Volume",L"Shares",L"Position",L"MarketDateTime",L"Currency",L"Message",L"id",L"name"}) {
                    if (_wcsicmp(field,label) != 0) continue;
                    if (key.find(L':') != key.npos) {
                        if (shadow) *shadow=true;
                        return false;
                    }
                    for (const auto& other : node.attributes)
                        if (other.first != key && !_wcsicmp(other.first.c_str(),field)) {
                            if (shadow) *shadow=true;
                            return false;
                        }
                    break;
                }
            }
            if (FAILED(attr) || FAILED(reader->MoveToElement())) return false;
            if (empty && !valid_xml_status(node)) return false;
            if (!empty) stack.push_back(&node);
        } else if (type == XmlNodeType_EndElement) {
            if (stack.size() <= 1 || !valid_xml_status(*stack.back())) return false;
            stack.pop_back();
        } else if (type == XmlNodeType_Text || type == XmlNodeType_CDATA) {
            if (FAILED(reader->GetValue(&value, nullptr))) return false;
            stack.back()->text += value;
        }
    }
    return status == S_FALSE && stack.size() == 1 && root.children.size() == 1 && root.text.empty();
}

inline const Xml* content(const Xml& document) {
    const auto& node = document.children.front();
    if (node.name != L"Response" && node.name != L"Responce") return &node;
    const auto* success = node.only(L"Success");
    const auto* errors = node.only(L"Errors");
    const auto* payload = node.only(L"Content");
    if (!success || success->text != L"true" || !success->children.empty() ||
        node.children.size() != (errors ? 3u : 2u) || !node.text.empty() ||
        (errors && (!errors->text.empty() || !errors->children.empty())) ||
        !payload || !payload->text.empty() || payload->children.size() != 1) return nullptr;
    return &payload->children.front();
}

inline std::wstring wide(const std::string& s) { return {s.begin(), s.end()}; }

inline bool positive(const std::wstring& value, long long& result) {
    if (value.empty() || value.size() > 10 || value.find_first_not_of(L"0123456789") != std::wstring::npos) return false;
    result = 0;
    for (const auto ch : value) result = result * 10 + (ch - L'0');
    return result > 0 && result <= INT_MAX;
}

struct Position {
    long long shares = 0;
    std::wstring account;
};

// A malformed symbol is not proof that this row belongs to some other stock.
inline bool valid_report_symbol(const std::wstring& value) {
    if (value.size() > 64) return false;
    std::string ascii;
    for (const auto c : value) {
        if (c > 127) return false;
        ascii += static_cast<char>(c);
    }
    return market::valid_symbol(ascii);
}

// Never normalize two different accounts into one. Reject whitespace and
// unsupported characters instead of using them as ownership evidence.
inline bool valid_account(const std::wstring& account) {
    return !account.empty() && std::all_of(account.begin(),account.end(),
        [](wchar_t c){ return c >= 33 && c <= 126; });
}

// Axiom also reports numeric currency on NCSA execution rows. Require
// corroborating USD account evidence, not a global mapping of code 1.
inline bool usd_execution(const Xml& row, const Xml& region) {
    const auto currency = row.attribute(L"Currency");
    if (currency == L"USD") return true;
    const auto account = row.attribute(L"Account");
    return currency == L"1" && region.attribute(L"id") == L"1" && region.attribute(L"name") == L"NCSA" &&
           row.attribute(L"Message") == L"OrderStatus" && account.size() > 6 &&
           account.compare(account.size()-6,6,L"__USD1") == 0;
}

inline std::optional<Position> position(const order_acceptance::Reply& reply, const std::string& user,
                                        const std::string& symbol) {
    Xml document;
    if (!trading_ledger::valid_order_reference(user) ||
        (!symbol.empty() && !live_order::valid_order_symbol(symbol)) ||
        reply.definitely_unsent || reply.size_limit || !parse_xml(reply, document)) return std::nullopt;
    const auto* root = content(document);
    if (!root) return std::nullopt;
    // Position reports attest to absence as well as presence. Do not
    // interpret an unexpected attribute on a container as an empty book.
    const auto& envelope = document.children.front();
    if (root != &envelope && (!envelope.attributes.empty() ||
        std::any_of(envelope.children.begin(),envelope.children.end(),
                    [](const Xml& part) { return !part.attributes.empty(); }))) return std::nullopt;
    if (root->name == L"Positions") {
        if (!root->attributes.empty() || !root->text.empty()) return std::nullopt;
        if (root->children.empty()) return Position{}; // Explicit legacy empty list.
        if (root->children.size() != 1) return std::nullopt;
        root = &root->children.front();
    }
    if (root->name != L"Trader" || root->attribute(L"id") != wide(user) ||
        root->attributes.size() != 1 || !root->text.empty() || root->children.empty()) return std::nullopt;

    // The legacy layout has direct Position children. Axiom groups all
    // positions under Region, including an empty Region 1 when flat.
    const bool grouped = root->children.front().name == L"Region";
    std::set<long long> regions;
    std::set<std::wstring> symbols;
    Position found;
    const auto target = wide(symbol);
    const auto read = [&](const Xml& row, bool us) {
        const auto name = row.attribute(L"Symbol");
        if (row.name != L"Position" || !row.children.empty() || !row.text.empty() ||
            !valid_report_symbol(name) || !symbols.insert(name).second) return false;
        const auto dot = name.rfind(L'.');
        if (us && (dot == name.npos || !dot || dot + 1 == name.size())) return false;
        const auto suffix = dot == name.npos ? std::wstring_view{} : std::wstring_view(name).substr(dot);
        if (!us && (name == target || suffix == L".NQ" || suffix == L".NY" || suffix == L".AM")) return false;
        // Validate every row, also for the empty-symbol preflight. A bad
        // account or quantity on another row must not make the report pass.
        const auto account = row.attribute(L"Account");
        if (!valid_account(account)) return false;
        for (const auto& field : row.attributes)
            if (field.first != L"Symbol" && field.first != L"Side" && field.first != L"Volume" &&
                field.first != L"Account" && field.first != L"AssetClass" && field.first != L"AveragePrice")
                return false;
        const auto side = row.attribute(L"Side");
        const bool held_long = side == L"B" || (!grouped && side == L"Long");
        if (!held_long && side != L"S" && (grouped || side != L"Short")) return false;
        auto size = row.attribute(L"Volume");
        // The grouped Axiom layout uses signed quantities. Legacy rows
        // may instead supply an unsigned magnitude and a separate side.
        const bool negative = !size.empty() && size.front() == L'-';
        if ((negative && side != L"S") || (grouped && side == L"S" && !negative))
            return false;
        if (negative) size.erase(0, 1);
        long long volume = 0;
        if (!positive(size, volume)) return false;
        if (name == target) found = {held_long ? volume : -volume, account};
        return true;
    };
    for (const auto& item : root->children) {
        if (!grouped) {
            if (!read(item, true)) return std::nullopt;
            continue;
        }
        const auto id = item.attribute(L"id");
        long long region = 0;
        if (item.name != L"Region" || !item.text.empty() || !positive(id,region) || id.front() == L'0' ||
            !regions.insert(region).second) return std::nullopt;
        const auto label = item.attributes.find(L"name");
        if (label != item.attributes.end() &&
            (label->second.empty() || (region == 1) != (label->second == L"NCSA"))) return std::nullopt;
        if (item.attributes.size() != (label == item.attributes.end() ? 1u : 2u)) return std::nullopt;
        for (const auto& row : item.children) if (!read(row,region == 1)) return std::nullopt;
    }
    if (grouped && !regions.count(1)) return std::nullopt;
    return found;
}

enum class Working { clear, present, unavailable, invalid };

inline Working working_orders(const order_acceptance::Reply& reply, const std::string& symbol,
                              const std::string& order = {}, const std::string& request = {},
                              const std::string& entry_order = {}, const std::string& entry_request = {}) {
    if (!reply.framed || reply.status != 200) return Working::unavailable;
    Xml document;
    if (!parse_xml(reply, document)) return Working::invalid;
    const auto* root = content(document);
    if (!root || root->name != L"Orders" || !root->text.empty()) return Working::invalid;
    const auto target = wide(symbol);
    Working result = Working::clear;
    const auto number = wide(order), id = wide(request);
    const auto original_number = wide(entry_order), original_id = wide(entry_request);
    for (const auto& row : root->children) {
        const auto name = row.attribute(L"symbol");
        if (row.name != L"Order" || !row.children.empty() || !row.text.empty() || !valid_report_symbol(name))
            return Working::invalid;
        bool has_number = false, has_id = false, same_number = false, same_id = false;
        for (const auto& field : row.attributes) {
            const bool is_number = !_wcsicmp(field.first.c_str(),L"OrderNumber");
            if (!is_number && _wcsicmp(field.first.c_str(),L"RequestID")) continue;
            const auto& value = field.second;
            if (!trading_ledger::valid_trade_id(value)) return Working::invalid;
            // The IOC was already terminal and clear before this exit was sent.
            if (value == (is_number ? original_number : original_id)) return Working::invalid;
            if (is_number) { has_number = !number.empty(); same_number = value == number; }
            else { has_id = !id.empty(); same_id = value == id; }
        }
        if ((same_number || same_id) && (name != target || (has_number && !same_number) || (has_id && !same_id)))
            return Working::invalid;
        if (name == target) result = Working::present;
    }
    return result;
}

inline bool no_working_order(const order_acceptance::Reply& reply, const std::string& symbol) {
    return working_orders(reply,symbol) == Working::clear;
}

inline bool execution_time(const std::wstring& stamp, const std::wstring& date) {
    // Verified transaction shape: YYYYMMDD-HH:MM:SS.mmm (no suffix).
    if (stamp.size() != 21 || stamp.compare(0, 8, date) != 0 || stamp[8] != L'-') return false;
    std::string time;
    for (size_t i = 9; i < stamp.size(); ++i) {
        if (stamp[i] > 127) return false;
        time += static_cast<char>(stamp[i]);
    }
    return market::valid_market_time(time);
}

struct FillLine {
    std::wstring stamp, side;
    long long shares;
    bool filled;
};
using FillHistory = std::map<long long,FillLine>;

constexpr int kMaxFillToleranceMs = 250;
struct FillTolerance {
    int early_ms = 0, late_ms = 0;
    int maximum() const { return (std::max)(early_ms,late_ms); }
    bool valid() const {
        return early_ms >= 0 && late_ms >= 0 && maximum() <= kMaxFillToleranceMs;
    }
};

// Each leg has its own send and receipt stamps. Keep the verified offsets
// with the watch so deferred reports use the same policy as the first poll.
struct ExecutionTimes {
    std::function<int()> now;
    int entry = -1, exit = -1;
    FillTolerance tolerance{};

    int receipt(const order_acceptance::Reply& report) const {
        if (report.transactions_et_ms) return *report.transactions_et_ms;
        return now ? now() : -1;
    }

    bool start(bool closing) {
        if (!tolerance.valid()) return false;
        if (!now) return true; // Standalone historical replay.
        const int stamp = now();
        if (stamp < 0 || stamp >= 86400000 || (closing && (entry < 0 || stamp < entry))) return false;
        (closing ? exit : entry) = stamp;
        return true;
    }
    // Both transaction readers validate date and timestamp syntax first.
    // Check each complete snapshot as it arrives, including nonterminal fills.
    template<class Lines>
    bool covers_live(const Lines& lines, bool closing, int received) const {
        if (!now || !tolerance.valid()) return false;
        const int sent = closing ? exit : entry;
        if (sent < 0 || received < sent || received >= 86400000) return false;
        for (const auto& item : lines) {
            const auto& s = item.second.stamp;
            if (s.size() != 21) return false;
            const auto pair = [&](int i) { return (s[i]-L'0')*10 + s[i+1]-L'0'; };
            const int ms = ((pair(9)*60 + pair(12))*60 + pair(15))*1000 + pair(18)*10 + s[20]-L'0';
            // Adjust neither timestamp. The trading date and cross-leg
            // ordering checks remain strict, including at midnight.
            if (ms < sent - tolerance.early_ms || ms > received + tolerance.late_ms) return false;
        }
        return true;
    }
    bool covers(const FillHistory& lines, bool closing, int received) const {
        if (!now) return tolerance.valid(); // Standalone historical replay.
        return covers_live(lines,closing,received);
    }
};

inline std::optional<Position> read_fills(const Xml& document, const live_order::Ticket& entry,
                                          const std::string& number, const std::string& day,
                                          const std::string& request, FillHistory* history,
                                          const FillHistory* finalized = nullptr) {
    const auto* root = content(document);
    if (!root || root->name != L"Trader" || root->attribute(L"name") != wide(entry.user) || !root->text.empty())
        return std::nullopt;
    if (!trading_ledger::valid_day(day)) return std::nullopt;
    auto date = wide(day);
    date.erase(std::remove(date.begin(), date.end(), L'-'), date.end());
    FillHistory sequence;
    Position result;
    const auto order_number = wide(number);
    const auto request_id = wide(request);
    const auto symbol = wide(entry.symbol);
    long long ordered = 0;
    if (!market::integer(entry.shares, ordered) || ordered <= 0) return std::nullopt;
    for (const auto& region : root->children) {
        if (region.name != L"Region" || !region.text.empty()) return std::nullopt;
        for (const auto& row : region.children) {
            const auto order = row.attribute(L"OrderNumber");
            if (row.name != L"Transaction" || order.empty() || !row.children.empty() || !row.text.empty())
                return std::nullopt;
            if (!trading_ledger::valid_trade_id(order)) return std::nullopt;
            if (!request_id.empty()) {
                for (const auto& attr : row.attributes) {
                    if (_wcsicmp(attr.first.c_str(), L"RequestID") == 0 &&
                        ((attr.second == request_id) != (order == order_number)))
                        return std::nullopt;
                }
            }
            if (order != order_number) continue;
            const auto state = row.attribute(L"OrderState");
            const auto account = row.attribute(L"Account");
            const auto side = row.attribute(L"Side");
            long long shares = 0, seq = 0;
            if (region.attribute(L"id") != L"1" || row.attribute(L"Symbol") != symbol ||
                !usd_execution(row,region) || !valid_account(account) ||
                (result.shares && result.account != account) ||
                (entry.side == "buy" ? side != L"B" : side != L"S" && side != L"T") ||
                !execution_time(row.attribute(L"MarketDateTime"), date) ||
                (state != L"Filled" && state != L"Partially Filled") ||
                !positive(row.attribute(L"Shares"), shares) || shares > ordered - result.shares ||
                !positive(row.attribute(L"Position"), seq) ||
                !sequence.emplace(seq,FillLine{row.attribute(L"MarketDateTime"),side,shares,state==L"Filled"}).second)
                return std::nullopt;
            // A later report may omit historical executions, but any repeated
            // entry line must agree with the exact quantity used to size the exit.
            if (finalized) {
                const auto old = finalized->find(seq);
                if (old == finalized->end() || old->second.shares != shares || old->second.side != side ||
                    old->second.stamp != row.attribute(L"MarketDateTime") ||
                    (old->second.filled && state != L"Filled")) return std::nullopt;
            }
            result.shares += shares;
            result.account = account;
        }
    }
    // Never combine reports or infer a delta. Each complete report must
    // independently cover all previously observed execution lines.
    if (history) {
        for (const auto& old : *history) {
            const auto current = sequence.find(old.first);
            if (current == sequence.end() || current->second.stamp != old.second.stamp ||
                current->second.side != old.second.side || current->second.shares < old.second.shares ||
                (old.second.filled && !current->second.filled)) return std::nullopt;
        }
        *history = std::move(sequence);
    }
    if (entry.side == "short") result.shares = -result.shares;
    return result;
}

inline std::optional<Position> fills(const order_acceptance::Reply& reply, const live_order::Ticket& entry,
                                     const std::string& number, const std::string& day,
                                     const std::string& request = {}, FillHistory* history = nullptr) {
    Xml document;
    if (!parse_xml(reply, document)) return std::nullopt;
    return read_fills(document,entry,number,day,request,history);
}

inline std::string query(const char* command, const std::string& user) {
    return "/" + std::string(command) + "?user=" + order_acceptance::encode(user);
}

inline std::string executable_path(const live_order::Ticket& entry, const Plan& plan, long long shares,
                                   const std::string& limit_price) {
    if ((entry.side!="buy" && entry.side!="short") || shares<=0) return {};
    const auto& name = entry.side == "buy" ? plan.sell : plan.buy;
    if (name.empty() || (plan.limit() && limit_price.empty())) return {};
    if (plan.cover_only()) {
        long long requested=0;
        double price=0;
        if (entry.side!="short" || !plan.exact_cover() ||
            !market::integer(entry.shares,requested) || shares>requested ||
            !market::number(limit_price,price) || !(price>=0.01 && price<=1000000)) return {};
    }
    std::string path = "/ExecuteOrder?symbol=" + order_acceptance::encode(entry.symbol) +
        "&ordername=" + order_acceptance::encode(name) + "&shares=" + std::to_string(shares);
    if (plan.limit()) path += "&limitprice=" + order_acceptance::encode(limit_price);
    return path;
}

// A receipt identifies an order. Only matching execution and account evidence
// can establish that our position is flat.
struct Watch {
    live_order::Ticket entry;
    std::string order;
    Position initial;
    long long remaining = 0;
    int state = 0;
    bool flat = false;
    std::string request{};
    FillHistory history{};
    std::string entry_order{}, entry_request{};
    FillHistory entry_history{};
    ExecutionTimes times{};
};

template<class Exchange>
bool reconcile(Watch& watch, int state, const std::string& day, Exchange& exchange, std::string& detail,
               trading_ledger::Ledger* ledger = nullptr) {
    if (state == 5 || state == 8 || state == 9) {
        detail = state == 5 ? "Exit partially cancelled" : state == 8 ? "Exit cancelled" : "Exit rejected";
        return false;
    }
    if (state == 3 && watch.state != 4) {
        watch.state = state;
        detail = "Exit open, waiting for fills";
        return true;
    }
    if (state != 4 && state != 6 && state != 7) {
        detail = "Exit state unknown or regressed";
        return false;
    }
    auto opposite = watch.entry;
    opposite.side = opposite.side == "buy" ? "short" : "buy";
    opposite.shares = std::to_string(std::llabs(watch.initial.shares));
    const auto conflict = [&](const char* reason) {
        detail = reason;
        if (ledger) {
            std::string why;
            ledger->observe_state(trading_ledger::Session::closing,watch.entry.symbol,watch.order,day,
                                  trading_ledger::kInvalidReport,why);
            detail += " " + why;
        }
        return false;
    };
    detail = "Exit fills, current position or working orders unverified";
    const auto transactions = exchange(query("GetTransactions",opposite.user));
    if (!transactions.framed || transactions.status != 200) return false;
    const int received = watch.times.receipt(transactions);
    Xml document;
    if (!parse_xml(transactions,document)) return conflict("Invalid exit transaction report.");
    if (watch.entry_order.empty() || watch.entry_history.empty())
        return conflict("Missing entry execution evidence for exit verification.");
    const auto prior = read_fills(document,watch.entry,watch.entry_order,day,watch.entry_request,
                                  nullptr,&watch.entry_history);
    if (!prior || (prior->shares && prior->account != watch.initial.account))
        return conflict("Entry evidence changed during exit verification.");
    const auto done = read_fills(document,opposite,watch.order,day,watch.request,&watch.history);
    if (!done || (done->shares && done->account != watch.initial.account))
        return conflict("Invalid or conflicting exit executions.");
    if (!watch.times.covers(watch.history,true,received))
        return conflict("Exit fill outside verified send and report times. Check clocks and positions.");
    // Both legs use the same fixed-width MarketDateTime field validated by
    // read_fills. Sequence numbers are not chronological. Use the original entry
    // even if the latest report omits it, and permit equal millisecond stamps.
    const auto latest = std::max_element(watch.entry_history.begin(),watch.entry_history.end(),
        [](const auto& a, const auto& b) { return a.second.stamp < b.second.stamp; });
    for (const auto& line : watch.history)
        if (line.second.stamp < latest->second.stamp)
            return conflict("Exit execution predates the last confirmed entry fill. Check both orders in PPro8.");
    const auto positions = exchange(query("GetOpenPositions",opposite.user));
    if (!positions.framed || positions.status != 200) return false;
    const auto held = position(positions,opposite.user,opposite.symbol);
    if (!held || (held->shares && (held->account != watch.initial.account ||
        (held->shares > 0) != (watch.initial.shares > 0))) || std::llabs(held->shares) > watch.remaining)
        return conflict("Invalid or conflicting exit position.");
    const bool partial = state == 4;
    // The sources may lag each other. Missing confirmation is not proof of a conflict.
    if (!done->shares || watch.initial.shares + done->shares != held->shares ||
        partial != (held->shares != 0)) return false;
    if (!partial) {
        const auto working = working_orders(exchange(query("GetOpenOrders",opposite.user)),opposite.symbol,
                                            watch.order,watch.request,watch.entry_order,watch.entry_request);
        if (working == Working::invalid) return conflict("Invalid or conflicting open orders after exit.");
        if (working != Working::clear) return false;
    }
    watch.state = state;
    watch.remaining = std::llabs(held->shares);
    watch.flat = !partial;
    detail = partial ? "Exit partially filled" : "Exit filled and flat verified";
    return true;
}

constexpr ULONGLONG kConfirmationMs = 3000;

template<class Exchange, class Allowed>
trading_desk::Result after_entry(const Plan& plan, const live_order::Ticket& entry, const std::string& order,
                                 const std::string& limit_price, trading_ledger::Ledger& ledger, const std::string& day,
                                 Exchange& exchange, Allowed allowed, std::string& error,
                                 std::optional<long long>* confirmed = nullptr, Watch* tracking = nullptr,
                                 int previous_state = 0, ULONGLONG deadline = GetTickCount64() + kConfirmationMs,
                                 const std::string& request = {}, const ExecutionTimes& times = {}) {
    using trading_desk::Result;
    if (confirmed) confirmed->reset();
    // The legacy IOC helper has no saved side or venue binding. Only the
    // monitored live path may submit a single-sided Nasdaq cover.
    if (plan.cover_only()) {
        error = "LOC cover requires monitored short entries.";
        return Result::blocked;
    }
    const auto within_budget = [&] { return GetTickCount64() < deadline && allowed() && GetTickCount64() < deadline; };
    // The two sources can lag independently, but neither may erase prior evidence.
    std::wstring account;
    long long fills_seen = 0, held_seen = 0, ordered = 0;
    if (!market::integer(entry.shares, ordered) || ordered <= 0) {
        error = "Invalid IOC entry quantity. Verify fills in PPro8.";
        return Result::blocked;
    }
    FillHistory history;
    const auto invalid_report = [&](const char* reason) {
        error = reason;
        if (!request.empty()) {
            std::string detail;
            ledger.observe_state(trading_ledger::Session::opening,entry.symbol,order,day,
                                 trading_ledger::kInvalidReport,detail);
            error += " " + detail;
            if (!ledger.snapshot().available) return Result::storage_error;
        }
        return Result::blocked;
    };
    const auto consistent = [&](const std::optional<Position>& sample, long long& seen, int state) {
        if (!sample) return true; // Missing data never authorizes an exit.
        const auto count = std::llabs(sample->shares);
        if (count < seen) return false;
        if (!count) return true;
        if (state == 8 || (sample->shares > 0) != (entry.side == "buy") ||
            (!account.empty() && account != sample->account)) return false;
        account = sample->account;
        seen = count;
        return true;
    };
    while (within_budget()) {
        const auto status = exchange(trading_desk::state_path(order));
        const int state = trading_desk::checked_state(status, order, request, entry.symbol);
        // Preserve evidence from dispatch and every poll. Both 6 and 7 mean filled.
        if (state && !request.empty() &&
            !ledger.observe_state(trading_ledger::Session::opening,entry.symbol,order,day,state,error))
            return Result::blocked;
        if (state == trading_ledger::kInvalidReport) {
            error = "Invalid or conflicting IOC status reply. Verify the original order in PPro8.";
            return Result::blocked;
        }
        const auto canonical = [](int code) { return code == 7 ? 6 : code; };
        if ((previous_state >= 5 && canonical(state) != canonical(previous_state)) ||
            (previous_state == 4 && (state < 4 || state >= 8))) {
            error = "Conflicting IOC states " + std::to_string(previous_state) + " -> " +
                std::to_string(state) + ". Verify fills and position in PPro8.";
            return Result::blocked;
        }
        if (state >= 3) previous_state = state;
        if (state == 5 || state == 6 || state == 7 || state == 8) {
            if (GetTickCount64() >= deadline) break;
            // Missing transport data may arrive later. A complete invalid report
            // (including conflicting rows) must never be erased by a later poll.
            const auto transactions = exchange(query("GetTransactions", entry.user));
            const int received = times.receipt(transactions);
            if (transactions.size_limit) {
                error = "Transaction report too large. Verify IOC fills and positions in PPro8.";
                return Result::blocked;
            }
            const auto executed = fills(transactions, entry, order, day, request,&history);
            if (executed && !times.covers(history,false,received))
                return invalid_report("IOC fill outside verified send and report times. Check clocks and positions.");
            // A deadline stops further requests, not validation of evidence
            // already received. Persist contradictions before any more I/O.
            if ((!executed && transactions.framed && transactions.status == 200) ||
                !consistent(executed, fills_seen, state) ||
                (state == 5 && fills_seen >= ordered)) {
                return invalid_report("Invalid or conflicting IOC transactions. Verify fills and account in PPro8.");
            }
            if (GetTickCount64() >= deadline) break;
            const auto orders = exchange(query("GetOpenOrders", entry.user));
            if (orders.size_limit) {
                error = "Open order report too large. Verify orders in PPro8.";
                return Result::blocked;
            }
            const auto working = working_orders(orders, entry.symbol,order,request);
            if (working == Working::invalid) {
                return invalid_report("Malformed open order report. Verify orders and positions in PPro8.");
            }
            const bool no_order = working == Working::clear;
            if (GetTickCount64() >= deadline) break;
            const auto positions = exchange(query("GetOpenPositions", entry.user));
            if (positions.size_limit) {
                error = "Position report too large. Verify the account in PPro8.";
                return Result::blocked;
            }
            const auto held = position(positions, entry.user, entry.symbol);
            // Starting position was verified flat. Excess exposure cannot be
            // attributed to our IOC. Preserve it for explicit reconciliation,
            // even when the position reply arrived after the polling deadline.
            if (held && std::llabs(held->shares) > ordered) {
                const auto detail = "Position exceeds IOC quantity: held=" + std::to_string(held->shares) +
                    " ordered=" + std::to_string(ordered) + ". Check account activity; no automatic exit.";
                return invalid_report(detail.c_str());
            }
            if ((!held && positions.framed && positions.status == 200) ||
                !consistent(held, held_seen, state)) {
                return invalid_report("Conflicting IOC fills, position or account. Check PPro8; do not resend.");
            }
            if (GetTickCount64() >= deadline) break;
            if (executed && held && executed->shares == held->shares && executed->account == held->account) {
                const auto quantity = std::llabs(held->shares);
                if (state == 8 && !quantity) {
                    if (!no_order) {
                        error = "Zero IOC fills but working orders were not ruled out. Verify open orders before continuing.";
                        return Result::blocked;
                    }
                    if (confirmed) *confirmed = 0;
                    error = "IOC canceled without fills. No auction exit needed.";
                    return Result::accepted;
                }
                const bool matches_state = quantity > 0 && (state == 5 ? quantity < ordered
                    : (state == 6 || state == 7) && quantity == ordered);
                if (matches_state && no_order) {
                    if (confirmed) *confirmed = quantity;
                    Watch watch{entry, {}, *held, quantity};
                    watch.entry_order = order;
                    watch.entry_request = request;
                    watch.entry_history = std::move(history);
                    int observed = 0;
                    const auto path = executable_path(entry, plan, quantity, limit_price);
                    if (path.empty()) { error = "Invalid auction exit ticket."; return Result::blocked; }
                    const auto result = trading_desk::dispatch_path(ledger, trading_ledger::Session::closing, entry.symbol,
                        path, day, exchange, within_budget, error,
                        &watch.order, &observed, &watch.request);
                    if (result != Result::accepted) return result;
                    watch.times = times;
                    if (watch.order.empty() || watch.order == order || !reconcile(watch, observed, day, exchange, error, &ledger))
                        return ledger.snapshot().available ? Result::unknown : Result::storage_error;
                    if (tracking) *tracking = std::move(watch);
                    return Result::accepted;
                }
            }
        }
        if (state == 9) break;
        Sleep(75);
    }
    error = "Auction exit not sent: IOC fills, remaining position or exit window could not be verified.";
    return Result::blocked;
}

} // namespace auction_exit
