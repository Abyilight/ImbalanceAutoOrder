#pragma once

#include "market.h"
#include <map>

namespace feed_audit {

using Rows = std::map<std::string, market::Row>;

// Updates are streamed to disk, not loaded into the 16 MiB snapshot reader.
constexpr size_t kMaxUpdateBytes=256*1024*1024;
constexpr size_t kMaxUpdates=1000000;

// The offline update record includes accepted board-only identifiers. Never
// widen the live grammar, and do not admit a bare N as an AMEX publisher.
inline bool parse_update(const std::string& line, market::Row& row, std::string& error) {
    if (market::parse(line,row,error,market::ParseMode::realtime)) return true;
    if (error!=market::kDisplayOnlySymbol ||
        !market::parse(line,row,error,market::ParseMode::board) ||
        !market::display_only_symbol(row.symbol)) return false;
    if (market::amex_display(row.symbol,row.mmid)) row.mmid="A";
    return market::primary_listing(row.symbol,row.mmid);
}

struct FieldDifference {
    std::string symbol;
    std::vector<const char*> fields;
};

struct Comparison {
    std::vector<std::string> missing;
    std::vector<std::string> extra;
    std::vector<FieldDifference> different;
    std::vector<std::string> reference_top;
    std::vector<std::string> candidate_top;
    bool matches() const {
        return missing.empty() && extra.empty() && different.empty() && reference_top == candidate_top;
    }
};

inline std::vector<std::string> top(const Rows& rows, const market::Filter& filter) {
    std::vector<market::Row> input;
    input.reserve(rows.size());
    for (const auto& entry : rows) input.push_back(entry.second);
    std::vector<std::string> result;
    for (const auto& row : market::select(input, filter)) result.push_back(row.symbol);
    return result;
}

inline Comparison compare(const Rows& reference, const Rows& candidate, const market::Filter& filter) {
    Comparison result;
    for (const auto& [symbol, row] : reference) {
        const auto found = candidate.find(symbol);
        if (found == candidate.end()) { result.missing.push_back(symbol); continue; }
        const auto& other = found->second;
        std::vector<const char*> fields;
        if (row.side != other.side) fields.push_back("Side");
        if (row.size != other.size) fields.push_back("Volume");
        if (row.mmid != other.mmid) fields.push_back("Mmid");
        if (row.auction != other.auction) fields.push_back("AuctionPrice");
        if (row.continuous != other.continuous) fields.push_back("ContinuousPrice");
        if (row.paired != other.paired) fields.push_back("PairedVolume");
        if (row.market_time != other.market_time) fields.push_back("MarketTime");
        if (row.auction_type != other.auction_type) fields.push_back("Type");
        if (row.auction_status != other.auction_status) fields.push_back("Status");
        if (!fields.empty()) result.different.push_back({symbol, std::move(fields)});
    }
    for (const auto& entry : candidate)
        if (!reference.count(entry.first)) result.extra.push_back(entry.first);
    result.reference_top = top(reference, filter);
    result.candidate_top = top(candidate, filter);
    return result;
}

} // namespace feed_audit
