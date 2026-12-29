#pragma once

#include "auction_exit.h"

// Diagnostic only. Neither Blotter contents nor query failures may authorize
// a retry, change the ledger outcome or credit the order budget.
namespace entry_rejection {

inline std::string decimal(std::wstring_view value) {
    if (value.empty() || value.size()>18 || value.front()==L'.' || value.back()==L'.') return {};
    bool point=false;
    std::string result;
    for (wchar_t c : value) {
        if (c==L'.' && !point) point=true;
        else if (c<L'0' || c>L'9') return {};
        result.push_back(static_cast<char>(c));
    }
    return result;
}

// Do not forward arbitrary broker text, account fields or multiline data to
// the UI / audit. Keep the observed PriceRange fields, never assume a limit.
inline std::string describe(const auction_exit::Xml& row) {
    const auto text=row.attribute(L"InfoText");
    const auto number=[&](const wchar_t* key) {
        const auto pos=text.find(key);
        if (pos==text.npos) return std::string{};
        const auto start=text.find_first_not_of(L" \t",pos+wcslen(key));
        if (start==text.npos) return std::string{};
        return decimal(text.substr(start,text.find_first_of(L" \t%",start)-start));
    };
    if (text.find(L"PriceRange - AGGRESSIVE")!=text.npos) {
        std::string reason="PriceRange - AGGRESSIVE";
        const auto price=number(L"OrderPrice "), ref=number(L"RefPrice "), limit=number(L"Limit ");
        if (!price.empty()) reason+=" / order $"+price;
        if (!ref.empty()) reason+=" / ref $"+ref;
        if (!limit.empty()) reason+=" / limit "+limit+"%";
        return reason;
    }
    for (const auto* label : {"PriceRange","Buying Power","Short Sale Restriction","Short Locate",
                              "Invalid Price","Invalid Tick","Insufficient Funds","Market Closed",
                              "Not Authorized","Not Shortable"}) {
        if (text.find(auction_exit::wide(label))!=text.npos) return label;
    }
    const auto code=decimal(row.attribute(L"InfoCode"));
    if (!code.empty() && code.size()<=6 && code.find('.')==code.npos) return "InfoCode "+code+" / see PPro8 Blotter";
    return {};
}

// A missing diagnostic is optional. A broken Live binding is not. Decode
// the private report once per batch; expose only fixed failure codes.
inline const auction_exit::Xml* read_batch(const order_acceptance::Reply& report,const std::string& user,
                                           auction_exit::Xml& doc,const char*& failure) {
    using Issue=order_acceptance::LinkIssue;
    failure=nullptr;
    switch (report.link_issue) {
    case Issue::none: break;
    case Issue::connect: return nullptr; // Listener and any open peer were rechecked.
    case Issue::listener: failure="blotter_listener"; return nullptr;
    case Issue::peer: failure="blotter_peer"; return nullptr;
    case Issue::environment: failure="blotter_environment"; return nullptr;
    default: failure="blotter_identity"; return nullptr;
    }
    if (report.size_limit || report.definitely_unsent || !auction_exit::parse_xml(report,doc)) return nullptr;
    const auto* root=auction_exit::content(doc);
    if (!root || root->name!=L"Trader") return nullptr;
    const auto trader=root->attribute(L"name");
    if (trader.empty()) return nullptr;
    if (trader!=auction_exit::wide(user)) { failure="blotter_identity"; return nullptr; }
    return root;
}

inline std::string match_order(const auction_exit::Xml& root,const live_order::Ticket& ticket,
                               const std::string& day,const std::string& order,const std::string& request) {
    using auction_exit::wide;
    if (!trading_ledger::valid_day(day) || !trading_ledger::valid_trade_id(order) ||
        !trading_ledger::valid_trade_id(request) || !trading_ledger::valid_order_reference(ticket.user) ||
        !live_order::valid_order_symbol(ticket.symbol) || (ticket.side!="buy" && ticket.side!="short") ||
        root.name!=L"Trader" || root.attribute(L"name")!=wide(ticket.user) || !root.text.empty()) return {};
    auto date=wide(day);
    date.erase(std::remove(date.begin(),date.end(),L'-'),date.end());
    const auto id=wide(order), req=wide(request);
    const auction_exit::Xml* rejected=nullptr;
    for (const auto& region : root.children) {
        if (region.name!=L"Region" || !region.text.empty()) return {};
        for (const auto& row : region.children) {
            if (row.name!=L"Transaction" || !row.children.empty() || !row.text.empty()) return {};
            const bool same=row.attribute(L"OrderNumber")==id;
            for (const auto& [key,value] : row.attributes) {
                if (!_wcsicmp(auction_exit::local_name(key),L"RequestID") &&
                    (key.find(L':')!=key.npos || same!=(value==req))) return {};
            }
            if (!same) continue;
            const auto side=row.attribute(L"Side");
            if (region.attribute(L"id")!=L"1" || row.attribute(L"Symbol")!=wide(ticket.symbol) ||
                !auction_exit::execution_time(row.attribute(L"MarketDateTime"),date) ||
                (ticket.side=="buy" ? side!=L"B" : side!=L"S" && side!=L"T")) return {};
            if (row.attribute(L"OrderState")!=L"Rejected") continue;
            if (rejected || row.attribute(L"Message")!=L"OrderStatus") return {};
            rejected=&row;
        }
    }
    return rejected ? describe(*rejected) : std::string{};
}

inline std::string match(const order_acceptance::Reply& report,const live_order::Ticket& ticket,
                         const std::string& day,const std::string& order,const std::string& request) {
    auction_exit::Xml doc;
    const char* failure=nullptr;
    const auto* root=read_batch(report,ticket.user,doc,failure);
    return root ? match_order(*root,ticket,day,order,request) : std::string{};
}

} // namespace entry_rejection
