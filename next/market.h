#pragma once

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace market {

struct Row {
    std::string symbol;
    std::string side;
    std::string mmid;
    long long size = 0;
    std::optional<double> auction;
    std::optional<double> continuous;
    std::optional<long long> paired;
    std::string capture_utc{};
    std::string market_time{};
    std::string auction_type{};
    std::string auction_status{};
    // Local diagnostics are never part of wire equality or authorization.
    int receipt_et_ms = -1;
    unsigned long long effective_tick = 0, sequence = 0;
    long long received_us = 0, parsed_us = 0;
    std::optional<long long> change{};
};

inline std::string trim(const std::string& value) {
    const size_t first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    return value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
}

inline bool integer(const std::string& value, long long& out) {
    if (value.empty()) return false;
    for (unsigned char c : value) if (c < '0' || c > '9') return false;
    errno = 0;
    char* end = nullptr;
    const long long n = std::strtoll(value.c_str(), &end, 10);
    if (errno == ERANGE || !end || *end || n > 9007199254740991LL) return false;
    out = n;
    return true;
}

inline bool number(const std::string& value, double& out) {
    if (value.empty()) return false;
    for (unsigned char c : value)
        if ((c < '0' || c > '9') && c != '.') return false;
    errno = 0;
    char* end = nullptr;
    const double n = std::strtod(value.c_str(), &end);
    if (errno == ERANGE || !end || end == value.c_str() || *end ||
        !std::isfinite(n) || n < 0) return false;
    out = n;
    return true;
}

inline bool valid_symbol(const std::string& s) {
    if (s.empty() || s.size() > 64) return false;
    for (unsigned char c : s) {
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '.' || c == '-' || c == '^' || c == '_' || c == '/')) return false;
    }
    return true;
}

// Board identifiers must never extend the order, ledger or filter grammar.
// Preserve the literal '+'; do not decode it, remove it or collapse two keys.
inline bool display_only_symbol(std::string_view s) {
    if (s.size() < 5 || s.size() > 64) return false;
    const auto plus = s.find('+');
    if (plus == 0 || plus == s.npos) return false;
    const auto suffix = s.substr(s.size() - 3);
    if (suffix != ".NY" && suffix != ".NQ" && suffix != ".AM") return false;
    for (size_t i = 0; i < s.size() - 3; ++i) {
        const char c = s[i];
        if (i != plus && !(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9')) return false;
    }
    return true;
}

inline bool valid_market_time(const std::string& value) {
    if (value.size() != 12 || value[2] != ':' || value[5] != ':' || value[8] != '.') return false;
    for (size_t i = 0; i < value.size(); ++i) {
        if (i != 2 && i != 5 && i != 8 && (value[i] < '0' || value[i] > '9')) return false;
    }
    return value.substr(0, 2) <= "23" && value.substr(3, 2) <= "59" && value.substr(6, 2) <= "59";
}

enum class ParseMode { standard, offline_audit, realtime, board };

// Axiom emits Message=Imbalance with Source; the documented/legacy feed
// uses Mmid and may omit Message. Never infer a venue from the listing alone.
inline constexpr char kWrongMessage[] = "Message must be IMBALANCE or Imbalance when present";
inline constexpr char kDisplayOnlySymbol[] = "Display-only symbol; not eligible for trading";
inline bool imbalance_message(std::string_view value) {
    return value == "IMBALANCE" || value == "Imbalance";
}

inline std::string_view source_mmid(std::string_view source) {
    if (source == "NYSE") return "N";
    if (source == "NASDAQ" || source == "NSDQ") return "Q";
    if (source == "AMEX") return "A";
    return {};
}

inline bool primary_listing(std::string_view symbol, std::string_view mmid) {
    if (symbol.size() <= 3) return false;
    const auto suffix = symbol.substr(symbol.size() - 3);
    return (mmid == "N" && suffix == ".NY") || (mmid == "Q" && suffix == ".NQ") ||
           (mmid == "A" && suffix == ".AM");
}

// Display may retain the raw NYSE publisher. Live AMEX rows are normalized
// separately, never by the symbol alone or by an untagged N identifier.
inline bool amex_symbol(std::string_view symbol) {
    return symbol.size() > 3 && symbol.substr(symbol.size() - 3) == ".AM";
}

inline bool amex_display(std::string_view symbol, std::string_view mmid) {
    return (mmid == "A" || mmid == "N") && amex_symbol(symbol);
}

// Receiver-local counters for the decoded fields, before quote eligibility.
// No raw datagrams or arbitrary field values are retained.
struct WireStats {
    unsigned long long named = 0, other = 0, mmid = 0;
    unsigned long long nyse = 0, nasdaq = 0, nsdq = 0, amex = 0, unknown_source = 0, conflicts = 0;
    unsigned long long nyse_am = 0; // Explicit NYSE imbalance publisher, .AM listing.
    unsigned long long arca = 0; // Subset of unknown_source, never a primary listing.
    unsigned long long plus_display = 0, plus_rejected = 0;
    unsigned long long invalid_symbol = 0, invalid_side = 0, invalid_volume = 0, invalid_price = 0;
    // Subset after publisher validation. Unparseable identities stay unattributed.
    unsigned long long am_invalid_symbol = 0, am_invalid_side = 0, am_invalid_volume = 0, am_invalid_price = 0;
    unsigned long long unknown_ny = 0, unknown_nq = 0, unknown_am = 0;
    const char* last_unknown = "none";

    // Diagnostics only, never a source mapping. Keep only fixed category
    // names, not raw user-supplied field text, symbols or datagrams.
    void unknown_board_source(std::string_view source, std::string_view symbol) {
        if (symbol.size()>3) {
            const auto suffix=symbol.substr(symbol.size()-3);
            if (suffix==".NY") ++unknown_ny;
            else if (suffix==".NQ") ++unknown_nq;
            else if (suffix==".AM") ++unknown_am;
        }
        last_unknown=source.empty()?"empty":"other";
        for (const auto* label:{"ARCA","ARCX","NYSE ARCA","NYSEARCA","BATS","BZX","EDGA",
                                "EDGX","BRKR","NSDQBX","NASDAQ BX","BX","IEX","MEMX","NYSE American",
                                "NASDAQ OMX","Nasdaq","N","Q","A","UNKNOWN"}) {
            if (source==label) { last_unknown=label; break; }
        }
    }
};

// A mis-cased reserved key is not an extension. Never select one of two
// conflicting spellings. Canonicalization is for rejection and quarantine only.
namespace wire {
enum Field { symbol, mmid, side, volume, market_time, message, auction, continuous,
             paired, type, status, capture_utc, source, extension };
inline constexpr std::string_view names[] = {"Symbol","Mmid","Side","Volume","MarketTime","Message",
    "AuctionPrice","ContinuousPrice","PairedVolume","Type","Status","CaptureUtc","Source"};
static_assert(std::size(names) == extension);

inline Field field(std::string_view key, bool fold_case) {
    for (size_t i=0; i<std::size(names); ++i) {
        const auto name = names[i];
        if (key.size()!=name.size()) continue;
        if (key==name) return static_cast<Field>(i);
        if (!fold_case) continue;
        const auto lower=[](char c) { return (c>='A' && c<='Z') ? c+('a'-'A') : int(c); };
        if (std::equal(key.begin(),key.end(),name.begin(),[&](char a,char b){return lower(a)==lower(b);}))
            return static_cast<Field>(i);
    }
    return extension;
}

inline std::string_view trimmed(std::string_view s) {
    const auto space = [](char c) { return c==' ' || c=='\t' || c=='\r' || c=='\n'; };
    while (!s.empty() && space(s.front())) s.remove_prefix(1);
    while (!s.empty() && space(s.back())) s.remove_suffix(1);
    return s;
}
} // namespace wire

inline std::string_view wire_key(std::string_view key) {
    const auto field = wire::field(key, true);
    return field==wire::extension ? key : wire::names[field];
}

inline bool parse(const std::string& text, Row& row, std::string& error,
                  ParseMode mode = ParseMode::standard, WireStats* stats = nullptr) {
    // Views never outlive the input. Presence is distinct from an empty
    // value; extensions must still participate in duplicate detection.
    const std::string_view input(text);
    std::optional<std::string_view> fields[wire::extension];
    std::optional<std::unordered_map<std::string_view, bool>> extensions;
    const bool strict = mode==ParseMode::realtime || mode==ParseMode::board;
    size_t pos = 0;
    while (pos < text.size()) {
        const size_t end = text.find(',', pos);
        const auto item = wire::trimmed(input.substr(pos, end - pos));
        if (!item.empty()) {
            const size_t equal = item.find('=');
            if (equal == std::string::npos || equal == 0) {
                error = "Malformed feed field";
                return false;
            }
            const auto key = wire::trimmed(item.substr(0, equal));
            const auto slot = wire::field(key, strict);
            bool duplicate = false;
            if (slot == wire::extension) {
                if (!extensions) extensions.emplace();
                duplicate = !extensions->emplace(key, true).second;
            } else {
                if (wire::names[slot] != key) {
                    error = "Noncanonical feed field";
                    return false;
                }
                duplicate = fields[slot].has_value();
                fields[slot] = wire::trimmed(item.substr(equal+1));
            }
            if (duplicate) {
                error = "Duplicate feed field: " + std::string(key);
                return false;
            }
        }
        if (end == std::string::npos) break;
        pos = end + 1;
    }
    const auto get = [&](wire::Field field) { return fields[field].value_or(std::string_view{}); };
    Row candidate;
    candidate.symbol = get(wire::symbol);
    candidate.side = get(wire::side);
    candidate.mmid = get(wire::mmid);
    candidate.capture_utc = get(wire::capture_utc);
    candidate.market_time = get(wire::market_time);
    candidate.auction_type = get(wire::type);
    candidate.auction_status = get(wire::status);
    const auto& message = fields[wire::message];
    const auto& source = fields[wire::source];
    if (mode != ParseMode::standard || source) {
        if (message && !imbalance_message(*message)) {
            if (stats) ++stats->other;
            error = kWrongMessage;
            return false;
        }
        const bool has_mmid = fields[wire::mmid].has_value();
        if (stats) {
            if (message && *message == "Imbalance") ++stats->named;
            if (has_mmid) ++stats->mmid;
        }
        if (source) {
            const auto venue = source_mmid(*source);
            if (stats) {
                if (*source == "NYSE") ++stats->nyse;
                else if (*source == "NASDAQ") ++stats->nasdaq;
                else if (*source == "NSDQ") ++stats->nsdq;
                else if (*source == "AMEX") ++stats->amex;
                else {
                    ++stats->unknown_source;
                    if (*source == "ARCA") ++stats->arca;
                    if (mode == ParseMode::board || mode == ParseMode::realtime)
                        stats->unknown_board_source(*source,candidate.symbol);
                }
            }
            if (venue.empty() || (!has_mmid && !message)) {
                error = "Unverified imbalance Source or missing Message";
                return false;
            }
            // Axiom also publishes .AM imbalances under Source=NYSE. Check
            // any explicit Mmid against the publisher before normalization.
            const bool nyse_am = *source == "NYSE" && amex_symbol(candidate.symbol) &&
                                 message;
            const bool display_only = mode != ParseMode::realtime && amex_display(candidate.symbol, venue);
            if ((has_mmid && candidate.mmid != venue) ||
                (!primary_listing(candidate.symbol, venue) && !nyse_am && !display_only)) {
                if (stats) ++stats->conflicts;
                error = "Source conflicts with Mmid or listing";
                return false;
            }
            if (stats && nyse_am) ++stats->nyse_am;
            candidate.mmid = mode == ParseMode::realtime && nyse_am ? std::string_view("A") : venue;
        } else if (mode == ParseMode::realtime && (candidate.mmid == "A" || amex_symbol(candidate.symbol)) &&
                   !primary_listing(candidate.symbol, candidate.mmid)) {
            if (stats) ++stats->conflicts;
            error = "Unverified AMEX imbalance identity";
            return false;
        }
        if (mode == ParseMode::offline_audit && !candidate.market_time.empty() && !valid_market_time(candidate.market_time)) {
            error = "Invalid MarketTime; expected HH:MM:SS.mmm";
            return false;
        }
    }
    const auto am_fields = [&] {
        return amex_display(candidate.symbol,candidate.mmid) &&
               (candidate.mmid=="A" || (source && *source=="NYSE" && message));
    };
    const bool board_symbol = !valid_symbol(candidate.symbol);
    if (board_symbol) {
        if (!display_only_symbol(candidate.symbol)) {
            if (stats) { ++stats->invalid_symbol; if (am_fields()) ++stats->am_invalid_symbol; }
            error = "Missing or invalid Symbol";
            return false;
        }
        // The .AM exception requires the actual NYSE imbalance message. A
        // bare N or an unsupported publisher cannot authenticate a '+' row.
        if (!primary_listing(candidate.symbol,candidate.mmid) &&
            !(amex_symbol(candidate.symbol) && source &&
              *source == "NYSE" && message)) {
            if (stats) ++stats->conflicts;
            error = "Unverified display symbol venue";
            return false;
        }
    }
    if (candidate.side != "B" && candidate.side != "S" && candidate.side != "N") {
        if (stats) { ++stats->invalid_side; if (am_fields()) ++stats->am_invalid_side; }
        error = "Missing or invalid Side";
        return false;
    }
    if (!integer(std::string(get(wire::volume)), candidate.size)) {
        if (stats) { ++stats->invalid_volume; if (am_fields()) ++stats->am_invalid_volume; }
        error = "Missing or invalid Volume";
        return false;
    }
    if (candidate.mmid.size() > 16) {
        error = "Invalid Mmid";
        return false;
    }
    for (unsigned char c : candidate.mmid) {
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) {
            error = "Invalid Mmid";
            return false;
        }
    }
    auto read_price = [&](wire::Field slot, std::optional<double>& dst) -> bool {
        const auto raw = get(slot);
        if (raw.empty()) return true;
        double value = 0;
        if (!number(std::string(raw), value)) {
            if (stats) { ++stats->invalid_price; if (am_fields()) ++stats->am_invalid_price; }
            error = std::string("Invalid ") + std::string(wire::names[slot]);
            return false;
        }
        dst = value;
        return true;
    };
    if (!read_price(wire::auction, candidate.auction) ||
        !read_price(wire::continuous, candidate.continuous)) return false;
    const auto paired = get(wire::paired);
    if (!paired.empty()) {
        long long value = 0;
        if (!integer(std::string(paired), value)) {
            if (stats) { ++stats->invalid_volume; if (am_fields()) ++stats->am_invalid_volume; }
            error = "Invalid PairedVolume";
            return false;
        }
        candidate.paired = value;
    }
    if (board_symbol) {
        if (mode != ParseMode::board) {
            if (stats) ++stats->plus_rejected;
            error = kDisplayOnlySymbol;
            return false;
        }
        if (stats) ++stats->plus_display;
    }
    row = std::move(candidate);
    error.clear();
    return true;
}

inline std::string market_name(const Row& row) {
    if (amex_display(row.symbol, row.mmid)) return "AMEX";
    if (row.mmid == "Q") return "NASDAQ";
    if (row.mmid == "N") return "NYSE";
    return row.mmid.empty() ? "UNKNOWN" : row.mmid;
}

// Canonical preset encoding. The old empty "Q/N only" value is for display
// until the operator explicitly saves the checked markets in the new UI.
inline constexpr unsigned kNasdaq = 1, kNyse = 2, kUnknown = 4, kAmex = 8;
inline constexpr std::string_view kSelections[] = {
    "", "NASDAQ", "NYSE", "NASDAQ+NYSE", "UNKNOWN", "NASDAQ+UNKNOWN",
    "NYSE+UNKNOWN", "NASDAQ+NYSE+UNKNOWN",
    "AMEX", "NASDAQ+AMEX", "NYSE+AMEX", "NASDAQ+NYSE+AMEX",
    "AMEX+UNKNOWN", "NASDAQ+AMEX+UNKNOWN", "NYSE+AMEX+UNKNOWN", "NASDAQ+NYSE+AMEX+UNKNOWN"
};

inline unsigned selection_mask(std::string_view selection) {
    if (selection.empty()) return kNasdaq | kNyse;
    for (unsigned i = 1; i < std::size(kSelections); ++i)
        if (selection == kSelections[i]) return i;
    return 0;
}

inline std::string selection_name(unsigned mask) {
    return mask < std::size(kSelections) ? std::string(kSelections[mask]) : std::string{};
}

inline bool includes_market(std::string_view selection, std::string_view name) {
    const unsigned bit = name == "NASDAQ" ? kNasdaq : name == "NYSE" ? kNyse :
                         name == "AMEX" ? kAmex : name == "UNKNOWN" ? kUnknown : 0u;
    return (selection_mask(selection) & bit) != 0;
}

inline bool live_selection(std::string_view selection) {
    const auto mask = selection_mask(selection);
    return !selection.empty() && mask && !(mask & ~(kNasdaq | kNyse | kAmex));
}

struct Range {
    std::optional<double> min;
    std::optional<double> max;
    bool matches(const std::optional<double>& value) const {
        if (!min && !max) return true;
        return value && (!min || *value >= *min) && (!max || *value <= *max);
    }
};

enum class Sort { symbol, side, size, auction, continuous, paired, market };

constexpr size_t kMaxSymbolFilter = 8192;

inline bool normalize_symbol_filter(std::string_view input, std::string& normalized, size_t& invalid_line) {
    invalid_line = 0;
    if (input.size() > 2 * kMaxSymbolFilter) return false;
    std::string result;
    for (size_t number = 1; !input.empty(); ++number) {
        const auto end = input.find('\n');
        auto term = trim(std::string(input.substr(0, end)));
        if (!term.empty()) {
            for (char& ch : term)
                if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
            if (!valid_symbol(term)) { invalid_line = number; return false; }
            if (!result.empty()) result += '\n';
            result += term;
            if (result.size() > kMaxSymbolFilter) return false;
        }
        if (end == std::string_view::npos) break;
        input.remove_prefix(end + 1);
    }
    normalized = std::move(result);
    return true;
}

struct Filter {
    std::string symbol;
    std::string side;
    std::string market;
    Range size;
    Range auction;
    Range continuous;
    Range paired;
    Sort sort = Sort::size;
    bool descending = true;
    size_t top_n = 20;
};

inline bool symbol_contains_any(std::string_view symbol, std::string_view terms) {
    if (terms.empty()) return true;
    while (!terms.empty()) {
        const auto end = terms.find('\n');
        const auto term = terms.substr(0, end);
        if (!term.empty() && symbol.find(term) != std::string_view::npos) return true;
        if (end == std::string_view::npos) break;
        terms.remove_prefix(end + 1);
    }
    return false;
}

// Cache only substring membership. Price, side, venue and quantity are live.
class SymbolCache {
    std::string terms_;
    std::unordered_map<std::string,bool> entries_;
public:
    void prepare(const Filter& f) {
        if (terms_ != f.symbol) {
            entries_.clear();
            terms_ = f.symbol;
        }
    }
    std::optional<bool> lookup(const std::string& symbol) const {
        if (terms_.empty()) return true;
        const auto it = entries_.find(symbol);
        if (it == entries_.end()) return std::nullopt;
        return it->second;
    }
    bool contains(const std::string& symbol) {
        if (auto match = lookup(symbol)) return *match;
        const bool value = symbol_contains_any(symbol,terms_);
        if (entries_.size() >= 100000) entries_.clear();
        entries_.emplace(symbol,value);
        return value;
    }
};

inline bool matches_values(const Row& row, const Filter& filter) {
    if (!filter.side.empty() && row.side != filter.side) return false;
    const unsigned venue = amex_display(row.symbol, row.mmid) ? kAmex :
                           row.mmid == "Q" ? kNasdaq : row.mmid == "N" ? kNyse : kUnknown;
    if (!(selection_mask(filter.market) & venue)) return false;
    return filter.size.matches(static_cast<double>(row.size)) &&
           filter.auction.matches(row.auction) &&
           filter.continuous.matches(row.continuous) &&
           filter.paired.matches(row.paired ? std::optional<double>(static_cast<double>(*row.paired))
                                            : std::nullopt);
}

inline bool matches(const Row& row, const Filter& filter) {
    return symbol_contains_any(row.symbol,filter.symbol) && matches_values(row,filter);
}

inline std::optional<double> sort_number(const Row& row, Sort sort) {
    switch (sort) {
    case Sort::size: return static_cast<double>(row.size);
    case Sort::auction: return row.auction;
    case Sort::continuous: return row.continuous;
    case Sort::paired: return row.paired ? std::optional<double>(static_cast<double>(*row.paired))
                                         : std::nullopt;
    default: return std::nullopt;
    }
}

inline bool rank_before(const Row& a, const Row& b, const Filter& filter) {
    int cmp = 0;
    if (filter.sort == Sort::symbol) cmp = a.symbol.compare(b.symbol);
    else if (filter.sort == Sort::side) cmp = a.side.compare(b.side);
    else if (filter.sort == Sort::market) cmp = market_name(a).compare(market_name(b));
    else {
        const auto av = sort_number(a, filter.sort);
        const auto bv = sort_number(b, filter.sort);
        if (av.has_value() != bv.has_value()) return av.has_value();
        if (av && bv) cmp = *av < *bv ? -1 : (*av > *bv ? 1 : 0);
    }
    if (cmp != 0) return filter.descending ? cmp > 0 : cmp < 0;
    if (a.symbol != b.symbol) return a.symbol < b.symbol;
    return a.mmid < b.mmid;
}

inline std::vector<Row> select(const std::vector<Row>& rows, const Filter& filter) {
    std::vector<Row> result;
    for (const Row& row : rows) if (matches(row, filter)) result.push_back(row);
    std::sort(result.begin(), result.end(), [&](const Row& a, const Row& b) {
        return rank_before(a, b, filter);
    });
    if (result.size() > filter.top_n) result.resize(filter.top_n);
    return result;
}

} // namespace market
