#pragma once

#include "live_order_transport.h"
#include <set>

namespace live_order {

constexpr unsigned short kPort = 8080;
constexpr const char* kGetEnvironment = "/GetEnvironment?";

struct Identity {
    std::string environment;
    std::string user;
};

inline bool valid_identity(const Identity& value) {
    return (value.environment == "Live" || value.environment == "TMS") &&
           trading_ledger::valid_order_reference(value.user);
}

// The vendor emits quoted fields, not a general XML attribute document.
inline bool environment_fields(std::string_view text, Identity& value) {
    std::map<std::string_view, std::string_view> fields;
    while (!text.empty()) {
        if (text.front() == ' ') { text.remove_prefix(1); continue; }
        const auto equal = text.find('=');
        if (equal == std::string_view::npos || equal + 2 >= text.size() || text[equal + 1] != '"') return false;
        const auto field = text.substr(0, equal);
        if (field != "Environment" && field != "User" && field != "DataDir") return false;
        const auto close = text.find('"', equal + 2);
        if (close == std::string_view::npos || (close + 1 < text.size() && text[close + 1] != ' ') ||
            !fields.emplace(field, text.substr(equal + 2, close - equal - 2)).second) return false;
        text.remove_prefix(close + 1);
    }
    value = {std::string(fields["Environment"]), std::string(fields["User"])};
    return valid_identity(value);
}

inline bool environment_attributes(std::string_view text, Identity& value) {
    if (text.size() > 4096 || text.size() <= 16 || text.substr(text.size() - 2) != "/>") return false;
    text.remove_suffix(2);
    if (text.substr(0, 13) == "<Environment=") text.remove_prefix(1);
    else if (text.substr(0, 13) == "<Environment ") text.remove_prefix(13);
    else return false;
    return environment_fields(text, value);
}

// The Axiom scalar envelope is literal. Validate all bytes, including the
// success flag and empty Errors element. Callers must validate the contents.
inline std::string_view xml_response_content(std::string_view text) {
    constexpr std::string_view start = "<Response><Success>true</Success><Content>";
    constexpr std::string_view end = "</Content><Errors></Errors></Response>";
    if (text.size() > 4096 || text.size() < start.size() + end.size() ||
        text.substr(0, start.size()) != start || text.substr(text.size() - end.size()) != end) return {};
    return text.substr(start.size(), text.size() - start.size() - end.size());
}

inline bool xml_environment(std::string_view text, Identity& value) {
    const auto content = xml_response_content(text);
    if (content.empty()) return false;
    const auto fields = market::trim(std::string(content));
    return fields.find_first_of("<>\t\r\n") == std::string::npos && environment_fields(fields, value);
}

inline bool allow_environment_xml_padding(std::string_view body) {
    Identity ignored;
    return xml_environment(body, ignored);
}

inline bool environment(const order_acceptance::Reply& reply, Identity& value) {
    if (!reply.framed || reply.status != 200) return false;
    order_acceptance::Json content;
    if (order_acceptance::payload(reply, content) && content.kind == order_acceptance::Json::Kind::object) {
        for (const auto& item : content.fields)
            for (const char* key : {"Environment","User"})
                if (item.first != key && !_stricmp(item.first.c_str(),key)) return false;
        const auto* type = content.field("Environment");
        const auto* user = content.field("User");
        if (!type || !user || type->kind != order_acceptance::Json::Kind::text ||
            user->kind != order_acceptance::Json::Kind::text) return false;
        value = {type->value, user->value};
        return valid_identity(value);
    }
    const auto body = market::trim(reply.body);
    return xml_environment(body, value) || environment_attributes(body, value);
}

struct Ticket {
    std::string user;
    std::string symbol;
    std::string side;
    std::string shares;
    std::string price;
    std::string order_name;
};

inline bool valid_order_symbol(const std::string& symbol) {
    const size_t dot = symbol.rfind('.');
    return symbol.size() <= 16 && market::valid_symbol(symbol) &&
        dot != std::string::npos && dot != 0 && dot + 1 < symbol.size();
}

inline bool valid_ticket(const Ticket& ticket, std::string& error) {
    if (!valid_order_symbol(ticket.symbol) || !trading_ledger::valid_order_reference(ticket.user)) {
        error = "Enter an exact PPro8 User ID and a symbol with exchange suffix";
        return false;
    }
    long long shares = 0;
    double price = 0;
    const auto point = ticket.price.find('.');
    if (!market::integer(ticket.shares, shares) || shares < 1 || shares > 2147483647 ||
        !market::number(ticket.price, price) || price <= 0 || price > 1000000 || ticket.price.size() > 16 ||
        (point != std::string::npos && (point == 0 || point + 1 == ticket.price.size() || ticket.price.size() - point - 1 > 8))) {
        error = "Enter positive shares and a positive decimal limit (at most 8 decimal places)";
        return false;
    }
    if (ticket.order_name.empty() || ticket.order_name.size() > 240 || market::trim(ticket.order_name) != ticket.order_name ||
        !std::all_of(ticket.order_name.begin(), ticket.order_name.end(), [](unsigned char ch) { return ch >= 32 && ch <= 126; })) {
        error = "Copy the exact ASCII order name from PPro8 Keyboard Setup";
        return false;
    }
    std::istringstream words(ascii_lower(ticket.order_name));
    std::set<std::string> tokens;
    for (std::string word; words >> word;) tokens.insert(word);
    const bool buy = tokens.count("buy") != 0;
    const bool sell = tokens.count("sell") != 0;
    const bool short_sale = tokens.count("short") || tokens.count("sell->short") || tokens.count("shortsell");
    if (static_cast<int>(buy) + static_cast<int>(sell) + static_cast<int>(short_sale) != 1 ||
        !((buy && ticket.side == "buy") || (sell && ticket.side == "sell") || (short_sale && ticket.side == "short")) ||
        !(tokens.count("limit") || tokens.count("loo") || tokens.count("loc")) ||
        tokens.count("market") || tokens.count("mkt") || tokens.count("stop") || tokens.count("peg") ||
        tokens.count("moo") || tokens.count("moc") || tokens.count("sweep") || tokens.count("reserve")) {
        error = "Order name must clearly match the chosen side and a supported Limit, LOO or LOC template";
        return false;
    }
    error.clear();
    return true;
}

// Immutable per run. Cache only URL escaping, not template validation,
// authorization, prices or an assembled request.
class EntryForms {
    struct Form { std::string name, shares, suffix; };
    std::vector<Form> forms_;
    static std::string suffix(const std::string& name, const std::string& shares) {
        return "&ordername=" + order_acceptance::encode(name) + "&shares=" + order_acceptance::encode(shares);
    }
public:
    void add(const std::string& name, long long shares) {
        if (name.empty() || shares<=0) return;
        const auto count = std::to_string(shares);
        forms_.push_back({name, count, suffix(name, count)});
    }
    std::string path(const Ticket& ticket) const {
        using order_acceptance::encode;
        std::string result;
        result.reserve(96 + ticket.order_name.size()*3);
        result = "/ExecuteOrder?symbol=";
        result += encode(ticket.symbol);
        result += "&limitprice=";
        result += encode(ticket.price);
        for (const auto& form : forms_) {
            if (form.name == ticket.order_name && form.shares == ticket.shares) {
                result += form.suffix;
                return result;
            }
        }
        result += suffix(ticket.order_name,ticket.shares);
        return result;
    }
};

inline std::string execute_path(const Ticket& ticket) {
    return EntryForms{}.path(ticket);
}

inline std::string literal_value(std::string text, const char* tag) {
    text = market::trim(text);
    const std::string begin = std::string("<") + tag + ">";
    const std::string end = std::string("</") + tag + ">";
    if (text.size() < begin.size() + end.size() || text.compare(0, begin.size(), begin) != 0 ||
        text.compare(text.size() - end.size(), end.size(), end) != 0) return {};
    return text.substr(begin.size(), text.size() - begin.size() - end.size());
}

inline bool axiom_order_number(std::string_view value) {
    // Axiom order numbers have 29 characters: the user ID padded with underscores
    // to 8, then 21 letters and digits. Only a 6-letter user ID shows exactly "__".
    if (value.size() != 29) return false;
    const auto name = value.substr(0, 8), tail = value.substr(8);
    const auto pad = name.find('_');
    const auto plain = [](std::string_view s) {
        return std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isalnum(c) != 0; });
    };
    return pad != 0 && plain(name.substr(0, pad)) &&
           (pad == name.npos || name.find_first_not_of('_', pad) == name.npos) &&
           plain(tail) && tail.find_first_of("123456789") != tail.npos;
}

// The envelope has no echo. Interpret its scalar only for the requested
// endpoint; a request ID alone is not an order number or evidence of a fill.
inline std::string xml_identifier(std::string_view body, std::string_view key) {
    const std::string value(xml_response_content(body));
    if (!trading_ledger::valid_trade_id(value) || (key != "RequestID" && key != "OrderNumber")) return {};
    if (value.find_first_not_of("0123456789") == std::string::npos) return value;
    return key == "OrderNumber" && axiom_order_number(value) ? value : std::string{};
}

inline std::string identifier(const order_acceptance::Reply& reply, const char* key, const std::string& request = {},
                              const std::string& symbol = {}, std::string* receipt_order = nullptr,
                              int* observation = nullptr) {
    if (observation) *observation = 0;
    if (receipt_order) receipt_order->clear();
    if (!reply.framed || reply.status != 200 || reply.definitely_unsent || reply.size_limit || reply.foreign_order) return {};
    auto value = order_acceptance::response_field(reply, key, true, request, {}, symbol, receipt_order, observation);
    if (value.empty()) value = xml_identifier(reply.body, key);
    if (value.empty()) value = literal_value(reply.body, key);
    if (value.empty() && std::string(key) == "RequestID") value = literal_value(reply.body, "RequestId");
    if (value.empty() && std::string(key) == "RequestID") {
        const auto raw = market::trim(reply.body);
        long long number = 0;
        if (market::integer(raw, number) && number > 0) value = raw;
    }
    return trading_ledger::valid_trade_id(value) ? value : std::string{};
}

inline bool identify(Connection& connection, unsigned short port, DWORD& pid, Identity& id,
              bool keep_open, std::string& error, DWORD (*peer)(Connection&), DWORD expected_pid = 0) {
    if (!connection.open(port)) { error = "Cannot connect to local PProAPI"; return false; }
    pid = peer(connection);
    if (!pid) { error = "Connected peer is not verified as PProApi.exe"; return false; }
    if (expected_pid && pid != expected_pid) { error = "Local PProAPI process changed before identification"; return false; }
    const auto reply = keep_open ? connection.get(kGetEnvironment, true, allow_environment_xml_padding)
                                 : connection.get_ppro_single(kGetEnvironment, allow_environment_xml_padding);
    if (!environment(reply, id)) {
        error = "Unrecognized or incomplete GetEnvironment reply";
        return false;
    }
    if (keep_open && (!connection.can_request() || peer(connection) != pid)) {
        error = "Cannot keep the verified PProAPI connection open";
        return false;
    }
    error.clear();
    return true;
}

inline DWORD production_peer(Connection& connection) { return connection.ppro_owner(); }

} // namespace live_order
