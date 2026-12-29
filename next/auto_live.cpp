#define WIN32_LEAN_AND_MEAN
#include "auto_live.h"
#include "day_guard.h"
#include "entry_rejection.h"
#include "auto_live_runtime.h"
#include "auto_live_setup.h"
#include "feed_diagnostics.h"
#include "imbalance_udp.h"
#include "live_session.h"
#include "ppro_template_provider.h"
#include "auto_exits.h"
#include "live_schedule.h"
#include <atomic>
#include <cstring>
#include <exception>
#include <functional>
#include <iostream>
#include <set>
#include <thread>
#include <tuple>

namespace {
#ifdef IMBALANCE_AUTO_GUI
constexpr bool kAutomaticTemplates = true;
#else
constexpr bool kAutomaticTemplates = false;
#endif

#ifndef IMBALANCE_AUTO_GUI
std::atomic_bool stopping{false};

BOOL WINAPI stop_handler(DWORD event) {
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT) return FALSE;
    stopping = true;
    return TRUE;
}
#endif

std::string ascii(const std::wstring& value) {
    std::string result;
    for (const wchar_t ch : value) {
        if (ch < 32 || ch > 126) return {};
        result += static_cast<char>(ch);
    }
    return result;
}

const char* route_label(const std::string& route) {
    if (route.empty()) return "Auto";
    const auto* spec=auto_live::day_route(route);
    return spec ? spec->label : "Invalid";
}

const char* route_source(const std::string& source) {
    if (source=="preset_day") return "Source: built-in PPro8 DAY preset (no key binding).";
    if (source=="configured_day") return "Source: saved PPro8 DAY templates.";
    if (source=="preset_ioc") return "Source: built-in PPro8 IOC preset (no key binding).";
    if (source=="configured_ioc") return "Source: saved PPro8 IOC templates.";
    if (source=="preset") return "Source: built-in PPro8 auction preset.";
    if (source=="saved") return "Source: saved PPro8 auction template.";
    return "Unverified entry template.";
}

#ifndef IMBALANCE_AUTO_GUI
bool interactive_console() {
    DWORD mode = 0;
    return GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode) &&
        GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), &mode);
}

bool read_console_line(std::wstring& value) {
    wchar_t buffer[32768];
    DWORD received = 0;
    if (!ReadConsoleW(GetStdHandle(STD_INPUT_HANDLE), buffer, static_cast<DWORD>(std::size(buffer)),
                      &received, nullptr) || !received || buffer[received - 1] != L'\n') return false;
    while (received && (buffer[received - 1] == L'\n' || buffer[received - 1] == L'\r')) --received;
    value.assign(buffer, received);
    return true;
}

bool read_confirmation(std::string& value) {
    std::wstring line;
    if (!read_console_line(line)) return false;
    value = ascii(line);
    return true;
}

void usage() {
    std::cout <<
        "Use Auto live in ImbalanceNextLive.exe for graphical setup.\n"
        "ImbalanceAutoLiveConsole.exe open|close --settings FILE --udp PORT --window-et HH:MM:SS-HH:MM:SS\n"
        "  --buy-template NAME --sell-template SHORT_NAME\n"
        "  --max-shares N --max-notional N\n"
        "REAL PPro8 orders after interactive ARM LIVE confirmation. Passive loopback IMBALANCE UDP.\n"
        "Use plain Limit DAY templates from Keyboard Setup for entries in either window. No automatic exits.\n"
        "Settings supply the selected filter, shares, cushions and per-session attempt caps.\n"
        "Max shares is per order. Max notional is total attempted gross USD, up to eight decimals.\n";
}
#endif

using Choices = std::map<std::string,std::string>;
constexpr const char* venues[] = {"NASDAQ","NYSE","AMEX"};

// A mixed selection always names the market for every choice. In particular,
// missing DAY routes never inherit a neighboring market's pair.
bool parse_choices(const std::string& selection, const std::string& input, Choices& result,
                   bool routes, bool opening = false) {
    if (!market::live_selection(selection) || input.empty() || input.back()==',') return false;
    const bool mixed = selection.find('+') != selection.npos;
    Choices parsed;
    std::istringstream tokens(input);
    for (std::string item; std::getline(tokens,item,',');) {
        const auto colon = item.find(':');
        if (mixed != (colon != item.npos)) return false;
        const auto name = mixed ? item.substr(0,colon) : selection;
        const auto value = mixed ? item.substr(colon+1) : item;
        if (!market::includes_market(selection,name) || !parsed.emplace(name,value).second) return false;
        if (routes) {
            if (!ppro_template_provider::allowed_route(name,value)) return false;
        } else if (opening ? value!="MOO" && value!="LOO" && value!="MOO+LOO"
                           : value!="MOC" && value!="LOC" && value!="MOC+LOC") return false;
    }
    if (routes) for (const auto* name : venues)
        if (market::includes_market(selection,name) && !parsed.count(name)) return false;
    result=std::move(parsed);
    return !result.empty();
}

bool parse_options(int argc, wchar_t** argv, std::vector<auto_live::Plan>& plans, unsigned short& port,
                   std::string& error, const std::string& expected = {},
                   const auto_live_runtime::WindowChoice* choice = nullptr) {
    error.clear();
    if (argc < 2) return false;
    const std::wstring_view auction = argv[1];
    const bool both = kAutomaticTemplates && auction == L"both";
    const int gui_args = both ? 10 : 8;
    if ((!both && auction != L"open" && auction != L"close") ||
        (kAutomaticTemplates ? argc < gui_args || argc > gui_args + 30 || argc % 2 != 0 : (argc != 16 && argc != 18))) return false;
    auto_live::Plan plan;
    plan.opening = auction != L"close";
    std::map<std::wstring, std::wstring> args;
    for (int i = 2; i < argc; i += 2)
        if (!args.emplace(argv[i], argv[i + 1]).second) return false;
    for (const auto* key : {L"--settings", L"--window-et", L"--max-notional"})
        if (args.count(key) == 0) return false;
    const std::string open_type=args.count(L"--open-entry") ? ascii(args.at(L"--open-entry")) : "DAY";
    const std::string close_type=args.count(L"--close-entry") ? ascii(args.at(L"--close-entry")) : "DAY";
    if constexpr (kAutomaticTemplates) {
        for (const auto& arg : args) {
            if (arg.first != L"--settings" && arg.first != L"--window-et" && arg.first != L"--max-notional" &&
                arg.first != L"--auction-exit" && arg.first != L"--max-price" && arg.first != L"--fresh-top" &&
                arg.first != L"--rerank" && arg.first != L"--budget-top" &&
                arg.first != L"--max-cushion-pct" &&
                arg.first != L"--exit-reserve" && arg.first != L"--entry-route" &&
                arg.first != L"--fill-usd" && arg.first != L"--fill-shares" && arg.first != L"--fill-symbols" &&
                arg.first != L"--open-exit" && arg.first != L"--close-exit" &&
                arg.first != L"--open-entry" && arg.first != L"--close-entry" &&
                !(both && arg.first == L"--close-window-et")) return false;
        }
        if ((auction==L"close" && args.count(L"--open-entry")) || (auction==L"open" && args.count(L"--close-entry")) ||
            (open_type!="DAY" && open_type!="IOC") || (close_type!="DAY" && close_type!="IOC")) {
            error="Invalid entry method for the selected window.";
            return false;
        }
#ifndef IMBALANCE_HISTORICAL_FIXTURES
        if (!args.count(L"--entry-route") || args.count(L"--auction-exit") || args.count(L"--exit-reserve")) {
            error = "Check entry routes and auction types for the selected windows.";
            return false;
        }
#endif
        const auto limit = [&](const wchar_t* flag, long long& value, long long maximum) {
            if (!args.count(flag)) return true;
            return market::integer(ascii(args.at(flag)),value) && value > 0 && value <= maximum;
        };
        if (args.count(L"--fill-usd")) {
            const auto amount=auto_live::parse_usd(args.at(L"--fill-usd"));
            if (!amount) { error=auto_live::fill_total_error; return false; }
            plan.fill_usd.units=*amount;
        }
        if (!limit(L"--fill-shares",plan.fill_shares,9007199254740991LL) ||
            !limit(L"--fill-symbols",plan.fill_symbols,100000)) {
            error = "Shares and stocks must be positive whole numbers or blank.";
            return false;
        }
        if ((args.count(L"--open-exit") && auction == L"close") ||
            (args.count(L"--close-exit") && auction == L"open")) {
            error = "Choose MOO/LOO for open or MOC/LOC for close. The matching window must be enabled.";
            return false;
        }
        plan.exit.requested = args.count(L"--auction-exit") != 0;
        if (args.count(L"--exit-reserve")) {
            long long seconds = 0;
            if (!plan.exit.requested || !market::integer(ascii(args.at(L"--exit-reserve")), seconds) ||
                seconds < 5 || seconds > 3600) {
                error = "Exit reserve must be 5 to 3600 whole seconds.";
                return false;
            }
            plan.exit_reserve_sec = static_cast<int>(seconds);
        }
        if (args.count(L"--max-price")) {
            plan.max_price_units=auto_live::parse_usd(args.at(L"--max-price"),auto_live::kMaxPriceUnits);
            if (!plan.max_price_units) { error=auto_live::share_price_error; return false; }
        }
        if (args.count(L"--max-cushion-pct")) {
            const auto pct=auto_live::parse_usd(args.at(L"--max-cushion-pct"),100*auto_live::kPriceScale-1);
            if (!pct) { error=auto_live::cushion_cap_error; return false; }
            plan.max_cushion_pct_1e8=*pct;
        }
        if (args.count(L"--rerank") && args.at(L"--rerank") != L"on") return false;
        if (args.count(L"--fresh-top")) {
            if (args.at(L"--fresh-top") != L"on") return false;
            plan.fresh_top = true;
        }
        if (args.count(L"--budget-top")) {
            if (args.at(L"--budget-top") != L"on") return false;
            plan.budget_top = true;
        }
        if (plan.exit.requested) {
            const auto mode = args.find(L"--auction-exit");
            if (mode == args.end()) return false;
            if (mode->second != L"strategy") {
                double percent = 0;
                if (!market::number(market::trim(ascii(mode->second)), percent) || percent <= 0 || percent >= 100) return false;
                plan.exit.aggressive_pct = percent;
            }
        }
    }
    if constexpr (!kAutomaticTemplates) {
        // Retain compatibility with explicit short-only console invocations.
        const auto side = args.find(L"--sell-side");
        if (argc == 18 && (side == args.end() || side->second != L"short")) return false;
        const auto max_shares = args.find(L"--max-shares");
        long long share_limit = 0;
        if (max_shares == args.end() || !market::integer(ascii(max_shares->second), share_limit)) {
            error = "Maximum shares per order must be a whole number.";
            return false;
        }
        plan.max_shares = share_limit;
        if (!args.count(L"--buy-template") || !args.count(L"--sell-template") || !args.count(L"--udp")) return false;
        long long parsed_port = 0;
        if (!market::integer(ascii(args.at(L"--udp")), parsed_port) || parsed_port < 1024 ||
            parsed_port == 8080 || parsed_port > 65535) return false;
        port = static_cast<unsigned short>(parsed_port);
        plan.buy = ascii(args.at(L"--buy-template"));
        plan.sell = ascii(args.at(L"--sell-template"));
    }
    const auto window = auto_live_window::parse(args.at(L"--window-et"));
    if (!window) {
        error = "Enter a valid Eastern window (HH:MM:SS-HH:MM:SS), with start before end.";
        return false;
    }
    const auto notional=auto_live::parse_usd(args.at(L"--max-notional"));
    if (!notional) { error=auto_live::order_total_error; return false; }
    plan.max_dollars.units=*notional;
    plan.window = *window;
    preview_config::Config config;
    if (preview_config::load(args.at(L"--settings"), config, error) != preview_config::LoadResult::loaded) {
        if (error.empty()) error = "Save the selected strategy before arming";
        return false;
    }
    if (!expected.empty() && preview_config::encode(config) != expected) {
        error = "Strategy changed during startup. Check the saved settings and start again.";
        return false;
    }
    const size_t preset=choice ? choice->preset : config.selected;
    if (preset>=config.strategies.size() || (choice && choice->market!=config.strategies[preset].filter.market)) {
        error = "Strategy changed during startup. Check the saved settings and start again.";
        return false;
    }
    plan.strategy_index = preset + 1;
    plan.second_period = choice && choice->slot%2!=0;
    const auto& strategy = config.strategies[preset];
    plan.filter = strategy.filter;
    plan.settings.opening_cap = config.opening_cap;
    plan.settings.closing_cap = config.closing_cap;
    plan.settings.route = strategy.route;
    Choices routes, open_exits, close_exits;
    if constexpr (kAutomaticTemplates) {
        if (!market::live_selection(plan.filter.market)) {
            error = "UNKNOWN is view only. Save NASDAQ, NYSE or AMEX to arm.";
            return false;
        }
        if (args.count(L"--entry-route")) {
            plan.entry_route = ascii(args.at(L"--entry-route"));
            if (!parse_choices(plan.filter.market,plan.entry_route,routes,true)) {
                error = "Invalid entry route for the saved market. No order is armed.";
                return false;
            }
        }
    }
    if (!market::integer(strategy.shares, plan.settings.shares) ||
        !market::number(strategy.pct, plan.settings.cushion_pct) ||
        !market::number(strategy.absolute, plan.settings.cushion_abs)) {
        error = "Invalid shares, caps, cushion or order type";
        return false;
    }
    if (!(kAutomaticTemplates ? auto_live::valid_plan_limits(plan, error) : auto_live::valid_plan(plan, error))) return false;
    if ((args.count(L"--open-exit") &&
         !parse_choices(plan.filter.market,ascii(args.at(L"--open-exit")),open_exits,false,true)) ||
        (args.count(L"--close-exit") &&
         !parse_choices(plan.filter.market,ascii(args.at(L"--close-exit")),close_exits,false))) {
        error = "Check the auction types for each selected market and window.";
        return false;
    }
    const auto add_plan = [&] {
        plan.entry_type=plan.opening ? open_type : close_type;
        auto prepared = plan;
        const auto& exits = plan.opening ? open_exits : close_exits;
        for (const auto* venue : venues) {
            if (!routes.count(venue)) continue;
            auto leaf = plan;
            leaf.filter.market = venue;
            leaf.entry_route = routes.at(venue);
            if (exits.count(venue)) {
                leaf.exit_kind = exits.at(venue);
                leaf.exit.requested = true;
            }
            if (plan.filter.market==venue) prepared=std::move(leaf);
            else prepared.venues.push_back(std::move(leaf));
        }
        plans.push_back(std::move(prepared));
    };
    add_plan();
    if (both) {
        plan.opening = false;
        if (!args.count(L"--close-window-et")) return false;
        const auto close = auto_live_window::parse(args.at(L"--close-window-et"));
        if (!close) {
            error = "Enter a valid closing window (HH:MM:SS-HH:MM:SS), with start before end.";
            return false;
        }
        if (close->start_second < window->end_second) {
            error = "The closing window cannot overlap the opening window.";
            return false;
        }
        plan.window = *close;
        add_plan();
    }
    return true;
}

// Expand the GUI rows through the same strict single-window parser at the
// click and after a scheduled wait. Never partially commit a set of windows.
bool parse_run(int argc,wchar_t** argv,const auto_live_runtime::Interaction& ui,
               std::vector<auto_live::Plan>& plans,unsigned short& port,std::string& error) {
    if (argc<2 || std::wstring_view(argv[1])!=L"windows")
        return ui.windows.empty() && parse_options(argc,argv,plans,port,error,ui.strategy_snapshot);
    if (!kAutomaticTemplates || ui.windows.empty() || ui.windows.size()>4 ||
        ui.strategy_snapshot.empty() || argc%2) return false;
    // Exit flags belong only to the corresponding row, never to common options.
    for (int i=2;i<argc;i+=2) {
        const std::wstring_view key=argv[i];
        if (key!=L"--settings" && key!=L"--max-notional" && key!=L"--max-price" &&
            key!=L"--fresh-top" && key!=L"--budget-top" && key!=L"--max-cushion-pct" &&
            key!=L"--fill-usd" && key!=L"--fill-shares" && key!=L"--fill-symbols") return false;
    }
    std::vector<auto_live::Plan> parsed;
    size_t next_slot=0;
    for (const auto& row:ui.windows) {
        if (row.slot<next_slot || row.slot>=4 || row.route.empty() ||
            (row.method!="DAY" && row.method!="IOC")) return false;
        next_slot=row.slot+1;
        const bool opening=row.slot<2;
        std::vector<std::wstring> args(argv,argv+argc);
        args[1]=opening ? L"open" : L"close";
        args.insert(args.end(),{L"--window-et",row.time,L"--entry-route",auto_exits::widen(row.route),
            opening?L"--open-entry":L"--close-entry",auto_exits::widen(row.method)});
        if (!row.exits.empty())
            args.insert(args.end(),{opening?L"--open-exit":L"--close-exit",auto_exits::widen(row.exits)});
        std::vector<wchar_t*> words;
        for (auto& arg:args) {
            if (arg.find(L'\0')!=arg.npos) return false;
            words.push_back(arg.data());
        }
        if (!parse_options(static_cast<int>(words.size()),words.data(),parsed,port,error,ui.strategy_snapshot,&row))
            return false;
        if (parsed.size()>1 && parsed.back().window.start_second<parsed[parsed.size()-2].window.end_second) {
            error="Trading windows must be in order and cannot overlap.";
            return false;
        }
    }
    plans=std::move(parsed);
    return true;
}

std::string requested_markets_for_run(const std::vector<auto_live::Plan>& plans) {
    std::string markets;
    for (const auto* venue:venues) {
        if (!std::any_of(plans.begin(),plans.end(),[&](const auto& p) {
            return market::includes_market(p.filter.market,venue);
        })) continue;
        if (!markets.empty()) markets+='+';
        markets+=venue;
    }
    return markets;
}

bool feed_reply_confirmed(const order_acceptance::Reply& reply) {
    if (!reply.framed || reply.status < 200 || reply.status >= 300) return false;
    auto body = market::trim(reply.body);
    // A successful feed command can be empty or carry the PProAPI JSON/XML envelope.
    order_acceptance::Json content;
    if (body.empty() || order_acceptance::payload(reply, content)) return true;
    auction_exit::Xml document;
    if (!auction_exit::parse_xml(reply,document)) return false;
    const auto& root = document.children.front();
    return root.name == L"Response" && root.text.empty() && root.children.size() == 3 &&
        root.only(L"Success") && root.only(L"Content") && root.only(L"Errors");
}

template<class Request>
bool configure_feed(const std::string& selection, unsigned short udp_port, Request request, std::string& error) {
    if (!market::live_selection(selection)) return false;
    // One receiver, one combined ranking. No market may trade after partial setup.
    for (const std::string venue : venues) {
        if (!market::includes_market(selection, venue)) continue;
        const std::string query = std::string("symbol=*.") + (venue == "NASDAQ" ? "NQ" : venue == "NYSE" ? "NY" : "AM") + "&feedtype=IMBALANCE";
        for (const auto& command : {std::string("Register"), std::string("SetOutput")}) {
            auto target = "/" + command + "?" + query;
            if (command == "SetOutput") target += "&output=" + std::to_string(udp_port) + "&status=on";
            const auto reply = request(target);
            if (feed_reply_confirmed(reply)) continue;
            error = venue + " " + command + ": subscription not confirmed (" +
                (reply.status ? "HTTP " + std::to_string(reply.status) : "no complete HTTP reply") + ")";
            return false;
        }
    }
    return true;
}

// Read-only preflight. Offsets are diagnostic evidence, never a correction
// to the trading window, to a fill timestamp or to the system clock.
constexpr int kClockLimitMs = auction_exit::kMaxFillToleranceMs;
// Leave room for clock granularity at startup rather than expanding the
// runtime clock bound beyond the maximum accepted early fill.
constexpr int kClockStartLimitMs = kClockLimitMs - 32;

std::optional<long long> stripchart_offset(const std::string& output) {
    // w32tm /dataonly /samples:1 ends with "local time, +/-ss.fffffff s"
    // (no space before s). Ignore localized headers, never parse error codes.
    const auto text = market::trim(output);
    const auto sep = text.rfind(", ");
    if (sep == std::string::npos || text.find('\n',sep) != std::string::npos) return {};
    const auto field = text.substr(sep+2);
    if (field.size() < 11 || field.size() > 22 || (field[0] != '-' && field[0] != '+') ||
        field.back() != 's') return {};
    const auto point = field.size()-9;
    if (field[point] != '.' && field[point] != ',') return {};
    long long ticks = 0;
    for (size_t i = 1; i+1 < field.size(); ++i) {
        if (i == point) continue;
        if (field[i] < '0' || field[i] > '9') return {};
        // Saturate absurd offsets rather than overflowing or treating them as missing.
        if (ticks < 100000000000LL) ticks = ticks*10 + field[i]-'0';
    }
    const auto ms = (ticks+9999)/10000; // round magnitude outwards, including at the limit
    return field[0] == '-' ? -ms : ms;
}

std::optional<long long> measure_clock(const char* host, const std::atomic_bool& stop) {
    wchar_t system[MAX_PATH];
    const auto size = GetSystemDirectoryW(system,MAX_PATH);
    if (!size || size >= MAX_PATH) return {};
    const auto exe = std::filesystem::path(system) / L"w32tm.exe";
    const auto command = L"\"" + exe.wstring() + L"\" /stripchart /computer:" +
        auction_exit::wide(host) + L" /samples:1 /dataonly";
    std::string output;
    DWORD code = 1;
    if (!ppro_template_provider::capture(exe,command,stop,output,code,3500) || code) return {};
    return stripchart_offset(output);
}

struct ClockGuard {
    // Compare elapsed UTC with elapsed uptime, including time spent in ARM
    // dialogs. No helper process or network call on the dispatch path.
    static long long baseline() {
        FILETIME file{};
        GetSystemTimeAsFileTime(&file);
        const auto utc = (static_cast<ULONGLONG>(file.dwHighDateTime) << 32) | file.dwLowDateTime;
        return static_cast<long long>(utc / 10000) - static_cast<long long>(GetTickCount64());
    }
    long long origin = baseline();
    ULONGLONG checked_at = GetTickCount64();
    long long low = 0, high = 0;
    bool measured = false;
    auction_exit::FillTolerance fill_tolerance{};
    void observe(long long ms) {
        if (!measured) low = high = ms;
        measured = true;
        low = (std::min)(low,ms);
        high = (std::max)(high,ms);
    }
    bool within(long long delta) const {
        return low >= -kClockLimitMs && high <= kClockLimitMs &&
            delta >= high-kClockLimitMs && delta <= low+kClockLimitMs;
    }
    bool stable() const { return within(baseline()-origin); }
    bool start_margin() const { return low >= -kClockStartLimitMs && high <= kClockStartLimitMs; }
    bool slow_warning() const { return measured && high > 80; }
};

constexpr char kSlowClockWarning[] =
    "WARNING: PC clock is over 80 ms slow. Quotes more than 100 ms ahead will be rejected.";

// An idle measurement can be reused for a later window. Derive its fill
// tolerance from all remaining windows, not just the one about to open.
bool remaining_auction_exits(const std::vector<auto_live::Plan>& plans, size_t first) {
    for (size_t i=first; i<plans.size(); ++i)
        if (plans[i].any_exits()) return true;
    return false;
}

// Idle checks are outside dispatch. A failed probe never replaces the active guard.
struct WindowClockCheck {
    enum class Action { ready, probe, wait, block };
    bool assessed = false;
    ULONGLONG retry_at = 0;
    Action decide(int seconds_left, ULONGLONG now, ULONGLONG checked_at, bool stable, bool tracking) {
        if (tracking) return stable && !retry_at ? Action::ready : Action::block;
        const bool assess = !assessed && seconds_left <= 120;
        if (assess) assessed = true;
        const bool old = now < checked_at || now - checked_at > 600000;
        if (stable && !retry_at && !(assess && old)) return Action::ready;
        if (seconds_left <= 30) return Action::block;
        return now < retry_at ? Action::wait : Action::probe;
    }
};

using auto_live_runtime::ClockReading;
ClockReading clock_reading(const ClockGuard& guard, bool stable) {
    using State = ClockReading::State;
    if (!guard.start_margin()) {
        const bool conflict = guard.low < -kClockStartLimitMs && guard.high > kClockStartLimitMs;
        return {conflict ? State::conflict : State::offset, -guard.low > guard.high ? guard.low : guard.high};
    }
    if (!stable) return {State::step};
    if (!guard.measured) return {};
    return {guard.slow_warning() ? State::quote_risk : State::in_range,
            -guard.low > guard.high ? guard.low : guard.high};
}

constexpr const char* clock_hosts[] = {"time.windows.com","time.google.com","time.cloudflare.com"};
struct ClockSamples {
    std::optional<long long> values[std::size(clock_hosts)]{};
    size_t queried = 0;
    template<class Measure>
    bool collect(ClockGuard& guard, const std::atomic_bool& stop, Measure measure, bool recheck) {
        for (size_t i = 0; i < std::size(clock_hosts); ++i) {
            if (i == 2 && values[0] && values[1]) break;
            if (stop) return false;
            ++queried;
            values[i] = measure(clock_hosts[i],stop);
            if (values[i]) guard.observe(*values[i]);
            if (recheck && !guard.start_margin()) break;
        }
        return !stop;
    }
};

template<class Measure>
bool clock_preflight(ClockGuard& guard, bool exits, const std::atomic_bool& stop,
                     trade_audit::Log& audit, std::ostream& out, Measure measure, bool recheck = false,
                     auto_live_runtime::Interaction* ui = nullptr) {
    guard = ClockGuard{};
    ClockSamples samples;
    if (!samples.collect(guard,stop,measure,recheck)) return false;
    const bool stable = guard.start_margin() && guard.stable();
    // Near zero the sign of a network measurement is not reliable.
    constexpr int directionMarginMs = 100;
    const bool verified = stable && guard.measured && exits;
    const auction_exit::FillTolerance tolerance{
        verified && guard.low < directionMarginMs ? kClockLimitMs : 0,
        verified && guard.high > -directionMarginMs ? kClockLimitMs : 0};
    const auto audit_error = [&] {
        out << "Not armed. Cannot write or flush the clock check to the trade audit. Check log access and free space.\n"
            << std::flush;
        return false;
    };
    for (size_t i = 0; i < samples.queried; ++i) {
        const auto value = samples.values[i];
        if (!audit.write("clock_sample", {{"server",clock_hosts[i]},
                {"server_minus_local_ms",value ? std::to_string(*value) : "unavailable"},
                {"limit_ms",std::to_string(kClockLimitMs)},{"startup_limit_ms",std::to_string(kClockStartLimitMs)},
                {"fill_tolerance_ms",std::to_string(tolerance.maximum())},
                {"fill_early_ms",std::to_string(tolerance.early_ms)},
                {"fill_late_ms",std::to_string(tolerance.late_ms)}},true)) return audit_error();
    }
    if (stop) return false;
    const auto reading = clock_reading(guard,stable);
    if (ui && ui->clock_report) ui->clock_report(reading);
    if (!stable || (!guard.measured && exits && !recheck)) {
        if (!audit.write(recheck ? "clock_recheck_blocked" : "startup_blocked",
                         {{"reason",stable ? "clock_unverified" : "clock_skew_or_step"}},true))
            return audit_error();
        if (ui && !recheck) {
            using auto_live_runtime::StartOutcome;
            ui->outcome = stable ? StartOutcome::clock_unverified :
                guard.start_margin() ? StartOutcome::clock_step : StartOutcome::clock_offset;
        }
        out << "Not armed. ";
        if (reading.state == ClockReading::State::offset)
            out << (reading.server_minus_pc_ms < 0 ? "PC clock is fast. " : "PC clock is slow. ");
        if (reading.state == ClockReading::State::conflict) out << "Time sources disagree. ";
        if (!stable) out << (guard.start_margin() ? "PC clock change exceeds " : "PC clock offset exceeds startup limit of ")
            << (guard.start_margin() ? kClockLimitMs : kClockStartLimitMs)
            << " ms. Largest observed server minus PC offset: "
            << (-guard.low > guard.high ? guard.low : guard.high) << " ms. ";
        else out << "Auction exit requires a time sample. Check NTP availability (UDP 123). ";
        out << "Verify time sync outside trading with trading programs closed.\n";
        return false;
    }
    if (guard.slow_warning()) {
        if (!audit.write("clock_warning", {{"reason","slow_pc_quote_risk"},
                {"server_minus_local_ms",std::to_string(guard.high)}},true)) return audit_error();
        out << kSlowClockWarning << '\n' << std::flush;
    }
    if (!guard.measured && !recheck) out << "WARNING: PC time could not be verified. Check the Eastern clock.\n";
    guard.fill_tolerance = tolerance;
    return true;
}

bool clock_et(SYSTEMTIME& et, std::string& day) {
    SYSTEMTIME utc{};
    GetSystemTime(&utc);
    std::string error;
    return trading_ledger::eastern_time(utc, et, day, error);
}

struct StopFiles {
    std::filesystem::path local, shared;
};

bool stopped(const StopFiles& marker, const std::atomic_bool& stop) {
    const auto present = [](const std::filesystem::path& file) {
        return file.empty() || GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES ||
               GetLastError() != ERROR_FILE_NOT_FOUND;
    };
    return stop || present(marker.local) || present(marker.shared) || stop;
}

live_order::WireObserver gateway_trace(trade_audit::Log& audit, const char* phase, std::string attempt = {},
                                       std::ostream* alerts = nullptr) {
    return [&audit, phase, alerts, attempt = std::move(attempt)](const std::string& target,
                            const live_order::WireTrace& trace, std::string_view bytes) {
        constexpr size_t sample_limit = 4096;
        const auto sample = bytes.substr(0, sample_limit);
        if (alerts && trace.body_limit == live_order::kReportBytes &&
            std::string_view(trace.result) == "response_size_limit") {
            *alerts << "REPORT TOO LARGE: " << target.substr(0, target.find('?'))
                    << " / limit " << trace.body_limit << " bytes";
            if (trace.content_length >= 0) *alerts << " / declared " << trace.content_length;
            *alerts << ". Verify orders, fills and positions in PPro8.\n" << std::flush;
        }
        audit.write("gateway_transport", {{"phase", phase}, {"attempt", attempt}, {"target", target},
            {"port", std::to_string(trace.port)}, {"transport", trace.result},
            {"socket_error", std::to_string(trace.socket_error)}, {"http_status_seen", std::to_string(trace.status)},
            {"framed", trace.framed ? "true" : "false"}, {"request_bytes", std::to_string(trace.request_bytes)},
            {"sent_bytes", std::to_string(trace.sent_bytes)}, {"received_bytes", std::to_string(trace.received_bytes)},
            {"body_limit_bytes", std::to_string(trace.body_limit)},
            {"content_length", trace.content_length >= 0 ? std::to_string(trace.content_length) : ""},
            {"send_ms", std::to_string(trace.send_ms)}, {"elapsed_ms", std::to_string(trace.elapsed_ms)},
            {"wire_us",execution_timing::value(trace.end_us ? trace.end_us-trace.start_us : -1)},
            {"first_send_us",execution_timing::value(trace.first_send_us ? trace.first_send_us-trace.start_us : -1)},
            {"first_response_us",execution_timing::value(trace.first_read_us ? trace.first_read_us-trace.first_send_us : -1)},
            {"response_us",execution_timing::value(trace.first_send_us && trace.framed ? trace.end_us-trace.first_send_us : -1)},
            {"reply_sample", std::string(sample)},
            {"omitted_bytes", std::to_string(trace.received_bytes - sample.size())}});
    };
}

// One producer, one display worker, no unbounded backlog. The producer
// retains small tails and drains them itself (no wake-up for a single row).
// Every revision, including a revocation, reaches the board in arrival order.
// The worker never sees a gateway, account, plan, ledger or order queue.
class DisplayPipeline {
    struct Update { market::Row row; ULONGLONG tick; bool valid; };
    static constexpr size_t chunk = 64;
    using Sink = void (*)(const market::Row&, ULONGLONG, bool);
    Sink sink_;
    std::atomic_bool& failed_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::vector<Update> tail_, batch_;
    bool busy_ = false, closing_ = false;
    std::thread worker_;

    void deliver(std::vector<Update>& list) {
        for (const auto& event : list) sink_(event.row,event.tick,event.valid);
        list.clear();
    }
    void consume() noexcept {
        try {
            std::unique_lock<std::mutex> lock(mutex_);
            for (;;) {
                changed_.wait(lock,[&]{ return busy_ || closing_; });
                if (!busy_) return;
                lock.unlock();
                deliver(batch_);
                lock.lock();
                busy_ = false;
                changed_.notify_one();
            }
        } catch (...) {
            failed_ = true;
            std::lock_guard<std::mutex> lock(mutex_);
            busy_ = false;
            changed_.notify_one();
        }
    }
public:
    DisplayPipeline(Sink sink, std::atomic_bool& failed) : sink_(sink), failed_(failed) {
        tail_.reserve(chunk);
        batch_.reserve(chunk);
        worker_ = std::thread([this]{ consume(); });
    }
    ~DisplayPipeline() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            closing_ = true;
        }
        changed_.notify_one();
        worker_.join();
    }
    void push(const market::Row& row, ULONGLONG tick, bool valid) {
        if (failed_) return;
        tail_.push_back({row,tick,valid});
        if (tail_.size()<chunk) return;
        std::unique_lock<std::mutex> lock(mutex_);
        changed_.wait(lock,[&]{ return !busy_; });
        if (failed_) return;
        batch_.swap(tail_);
        busy_ = true;
        changed_.notify_one();
    }
    bool finish() {
        std::unique_lock<std::mutex> lock(mutex_);
        changed_.wait(lock,[&]{ return !busy_; });
        lock.unlock();
        if (failed_) return false;
        deliver(tail_);
        return true;
    }
};

struct FeedStats {
    DisplayPipeline* board = nullptr;
    std::atomic_bool backlog{false};
    std::atomic<ULONGLONG> last{0}, usable{0}, rate{0}, invalid{0};
    void (*diagnostics)(const market::WireStats&, const feed_diagnostics::Receipt&) = nullptr;
};

template<class Receive>
void guarded_receive(std::atomic_bool& failed, trade_audit::Log& audit, Receive receive) noexcept {
    try {
        receive();
    } catch (...) {
        failed = true; // Block sends before attempting any diagnostics.
        try { audit.write("feed_error", {{"reason", "receiver_exception"}}, true); }
        catch (...) {} // The runner still reports pending positions and joins this thread.
    }
}

void read_feed(imbalance_udp::UdpInput& udp, auto_live::FeedRows& rows, std::atomic_bool& failed,
               const std::atomic_bool& finished, const std::atomic_bool& stop,
               trade_audit::Log& audit, FeedStats& stats) {
    ULONGLONG rate_start = GetTickCount64(), samples = 0;
    auto_live::ReceiptDeltas deltas;
    market::WireStats wire;
    feed_diagnostics::Receipt counts;
    ULONGLONG next_diagnostics = 0;
    const auto report = [&](ULONGLONG now, bool final = false) {
        if (stats.diagnostics && (final || now >= next_diagnostics)) {
            stats.diagnostics(wire, counts);
            next_diagnostics = now + 250;
        }
    };
    ULONGLONG next_summary = GetTickCount64() + 5000;
    ULONGLONG last_packet = 0;
    size_t packets = 0, bytes = 0, supported = 0, ignored = 0, suppressed = 0;
    size_t queue_samples = 0, queued = 0;
    long long max_packet_us = 0, max_batch_us = 0, batch_start = 0;
    size_t batch_packets = 0, max_batch_packets = 0;
    bool draining = false;
    const auto summary = [&](bool final, ULONGLONG now) {
        const auto usable = stats.usable.load();
        return audit.write("feed_health", {{"final", final ? "true" : "false"},
            {"not_imbalance",std::to_string(wire.other)},
            {"message_imbalance_mixed",std::to_string(wire.named)},
            {"mmid_records",std::to_string(wire.mmid)},
            {"source_nyse",std::to_string(wire.nyse)},{"source_nasdaq",std::to_string(wire.nasdaq)},
            {"source_amex",std::to_string(wire.amex)},
            {"source_arca",std::to_string(wire.arca)},
            {"source_nsdq",std::to_string(wire.nsdq)},{"source_unknown",std::to_string(wire.unknown_source)},
            {"source_conflict",std::to_string(wire.conflicts)},{"source_nyse_am",std::to_string(wire.nyse_am)},
            {"unknown_source_kind",wire.last_unknown},{"unknown_nq",std::to_string(wire.unknown_nq)},
            {"unknown_ny",std::to_string(wire.unknown_ny)},{"unknown_am",std::to_string(wire.unknown_am)},
            {"am_invalid_symbol",std::to_string(wire.am_invalid_symbol)},
            {"am_invalid_side",std::to_string(wire.am_invalid_side)},
            {"am_invalid_volume",std::to_string(wire.am_invalid_volume)},
            {"am_invalid_price",std::to_string(wire.am_invalid_price)},
            {"invalid_symbol",std::to_string(wire.invalid_symbol)},{"invalid_side",std::to_string(wire.invalid_side)},
            {"invalid_volume",std::to_string(wire.invalid_volume)},{"invalid_price",std::to_string(wire.invalid_price)},
            {"plus_display",std::to_string(wire.plus_display)},{"plus_rejected",std::to_string(wire.plus_rejected)},
            {"usable_nq",std::to_string(counts.nq)},{"usable_ny",std::to_string(counts.ny)},
            {"usable_am",std::to_string(counts.am)},{"view_only",std::to_string(counts.view)},
            {"nq_observed_seconds",std::to_string(counts.cadence.observed_seconds())},
            {"nq_gap_seconds",std::to_string(counts.cadence.gap_seconds())},
            {"accepted_ahead",std::to_string(deltas.ahead)},
            {"stamp_whole",std::to_string(deltas.whole_second)},
            {"stamp_fractional",std::to_string(deltas.fractional)},
            {"min_delta_ms",deltas.sampled ? std::to_string(deltas.minimum) : ""},
            {"max_delta_ms",deltas.sampled ? std::to_string(deltas.maximum) : ""},
            {"unknown_suppressed",std::to_string(suppressed)},{"invalid_records",std::to_string(stats.invalid.load())},
            {"last_usable_age_ms",usable && now>=usable ? std::to_string(now-usable) : ""},
            {"packets", std::to_string(packets)}, {"bytes", std::to_string(bytes)},
            {"rcvbuf_bytes", std::to_string(udp.buffer_bytes())}, {"coverage", "unverified"},
            {"max_batch_packets", std::to_string(max_batch_packets)}, {"max_batch_us", std::to_string(max_batch_us)},
            {"backlog", stats.backlog ? "true" : "false"},
            {"max_packet_us", std::to_string(max_packet_us)}, {"queue_samples", std::to_string(queue_samples)},
            {"queue_nonempty", std::to_string(queued)}, {"supported_records", std::to_string(supported)}, {"wire_ignored_records", std::to_string(ignored)},
            {"last_packet_age_ms", packets ? std::to_string(now - last_packet) : ""}});
    };
    const auto socket_failure = [&] {
        const int code = WSAGetLastError();
        failed = true;
        audit.write("feed_error", {{"socket_error", std::to_string(code)}}, true);
    };
    // Keep the publication gate closed across a burst, including empty
    // datagrams. A queue error is never evidence that the burst is complete.
    const auto finish_packet = [&] {
        // Include packets that accumulated during audit I/O in this burst.
        if (!audit.finish_feed()) { failed = true; return false; }
        int pending = udp.queued();
        if (stats.board && !pending) {
            if (!stats.board->finish()) {
                audit.write("feed_error", {{"reason","display_failure"}}, true);
                return false;
            }
            pending = udp.queued();
        }
        if (pending < 0) { socket_failure(); return false; }
        ++queue_samples;
        if (pending) ++queued;
        max_batch_packets = (std::max)(max_batch_packets, ++batch_packets);
        max_batch_us = (std::max)(max_batch_us, execution_timing::now() - batch_start);
        if (stats.backlog != (pending != 0)) stats.backlog = pending != 0;
        if (!pending) {
            if (!rows.commit_packet()) { failed = true; return false; }
            draining = false;
        }
        return true;
    };
    char buffer[65536];
    std::string line;
    while (!stop && !finished && !failed) {
        if (!draining) {
            const int available = udp.queued(100);
            if (available < 0) { socket_failure(); return; }
            if (available) {
                rows.begin_packet(&audit);
                draining = true;
                batch_packets = 0;
                batch_start = execution_timing::now();
            }
        }
        const int count = draining ? udp.receive(buffer) : 0;
        if (count < 0) { socket_failure(); return; }
        const auto received_us = execution_timing::now();
        const auto receipt = GetTickCount64();
        SYSTEMTIME received_et{};
        std::string received_day;
        if (count && !clock_et(received_et,received_day)) {
            failed=true;
            audit.write("feed_error", {{"reason","receipt_clock_unavailable"}}, true);
            return;
        }
        if (receipt - rate_start >= 1000) {
            stats.rate = samples * 1000 / (receipt - rate_start);
            samples = 0;
            rate_start = receipt;
        }
        if (receipt >= next_summary) {
            if (!summary(false, receipt)) { failed = true; return; }
            next_summary = receipt + 5000;
        }
        if (!count) {
            if (draining && !finish_packet()) return;
            report(receipt);
            continue;
        }
        ++packets;
        stats.last = receipt;
        const int receipt_ms = auto_live::eastern_second(received_et)*1000 + received_et.wMilliseconds;
        ++samples;
        bytes += static_cast<size_t>(count);
        last_packet = receipt;
        const char* const end = buffer + count;
        for (const char* start = buffer; start < end; ) {
            const auto newline = static_cast<const char*>(std::memchr(start, '\n', end - start));
            line.assign(start, newline ? newline : end);
            start = newline ? newline + 1 : end;
            market::Row row;
            std::string error;
            const auto unknown_before = wire.unknown_source;
            const auto arca_before = wire.arca;
            if (const auto* reason = auto_live::parse_wire(line,row,error,&wire)) {
                ++ignored;
                ++stats.invalid;
                // Only suppress an empty UI event. Named revocations and all
                // rejection fences still run, including for unsupported sources.
                const bool quiet_empty = wire.arca > arca_before || error == market::kDisplayOnlySymbol;
                if (!rows.reject_wire(line, reason, receipt, receipt_ms, row, &audit, quiet_empty)) {
                    failed = true;
                    if (audit.good()) audit.write("feed_error", {{"reason", "quarantine_limit"}}, true);
                    return;
                }
                // Sample unrelated traffic only. Keep exact totals in feed_health
                // and never suppress quote rejections or quarantine evidence.
                if (std::string_view(reason) == "not_imbalance" && wire.other > 3) continue;
                // Empty-identity noise dominated the R34 rejection log. Keep
                // exact counts, all revocations, and the first three samples.
                if (wire.unknown_source > unknown_before && wire.unknown_source > 3 &&
                    !row.sequence && row.symbol.empty()) { ++suppressed; continue; }
                // Parser errors may contain arbitrary wire text. Log only their fixed diagnostic part.
                const auto detail = error.compare(0, 21, "Duplicate feed field:") == 0
                    ? "Duplicate feed field" : error;
                if (!audit.write("feed_ignored", {{"reason", reason}, {"detail", detail},
                        {"symbol", row.symbol}, {"mmid", row.mmid}, {"market_time", row.market_time},
                        {"invalidated_revision", std::to_string(row.sequence)}, {"wire_bytes", std::to_string(line.size())}})) {
                    failed = true; return;
                }
            } else {
                row.received_us = received_us;
                row.parsed_us = execution_timing::now();
                ++supported;
                const int stamp = auto_live::market_ms(row.market_time);
                const auto listing = feed_diagnostics::listing(row);
                ULONGLONG effective = 0;
                if (!rows.ingest(std::move(row), receipt, &audit, receipt_ms, &effective)) {
                    if (audit.good()) audit.write("feed_error", {{"reason", "symbol_table_limit"}}, true);
                    failed = true;
                    return;
                }
                if (effective) {
                    counts.observe(listing,stamp,received_et);
                    deltas.observe(receipt_ms-stamp,stamp);
                    auto_live::record_latest(stats.usable, effective);
                }
                else ++stats.invalid;
            }
        }
        if (!finish_packet()) return;
        max_packet_us = (std::max)(max_packet_us, execution_timing::now() - received_us);
        report(receipt);
    }
    const auto now = GetTickCount64();
    if (stats.board && !failed && !stats.board->finish()) failed = true;
    if (!summary(true, now)) failed = true;
    report(now, true);
}

int run(const std::vector<auto_live::Plan>& plans, const live_session::SessionBinding& binding,
        trading_ledger::Ledger& ledger, imbalance_udp::UdpInput& udp,
        const StopFiles& marker, const std::string& day, trade_audit::Log& audit,
        auto_live_runtime::Interaction& ui, ClockGuard clock_guard = {},
        decltype(&measure_clock) remeasure = nullptr) {
    auto_live::FeedRows feed;
    feed.catalog_only = std::all_of(plans.begin(), plans.end(), [](const auto& p) { return p.catalog_templates; });
    feed.active_plan.store(&plans.front(),std::memory_order_release);
    feed.queue_clear = [&udp] { return udp.queued() == 0; };
    if (ui.publish) ui.publish(plans.front(),0,0);
    std::atomic_bool failed{false};
    std::atomic_bool finished{false};
    FeedStats stats;
    std::optional<DisplayPipeline> board;
    if (ui.display) {
        stats.board = &board.emplace(ui.display,failed);
        feed.display = [&](const market::Row& row, ULONGLONG tick, bool valid) {
            board->push(row,tick,valid);
        };
    }
    stats.diagnostics = ui.diagnostics;
    ULONGLONG next_display = 0, next_poll = 0;
    std::thread receiver([&] {
        guarded_receive(failed, audit, [&] { read_feed(udp, feed, failed, finished, ui.stop, audit, stats); });
    });
    const struct FeedJoin {
        std::atomic_bool& finished;
        std::thread& receiver;
        ~FeedJoin() {
            finished = true;
            if (receiver.joinable()) receiver.join();
        }
    } join_feed{finished, receiver};
    auto_live::Runner runner(plans.front(), binding.user);
    runner.retain_claims(ledger.snapshot());
    ui.out << "ORDER BUDGET LEFT: $" << auto_live::format_usd(runner.remaining_units(),true)
           << " / $" << auto_live::format_usd(plans.front().max_dollars.units,true) << '\n' << std::flush;
    long long board_remaining = runner.remaining_units();
    const auto publish_budget = [&](const auto_live::Plan& plan, ULONGLONG start, size_t boundary) {
        if (!ui.publish) return;
        auto view = plan;
        board_remaining = view.board_remaining_units = runner.remaining_units();
        ui.publish(view,start,boundary);
    };
    ULONGLONG next_summary = 0, reported = 0;
    const bool passive_run = std::all_of(plans.begin(),plans.end(),[](const auto& p) {
        if (p.fill_limits() || p.any_exits()) return false;
        for (const auto& leg : auto_live::by_market(p))
            if (leg.fill_limits() || leg.exit.requested || leg.later.enabled()) return false;
        return true;
    });
    day_guard::Monitor monitor(passive_run);
    if (passive_run)
        ui.out << "Passive fills: checked outside entry windows. Each order still requires confirmation.\n" << std::flush;
    runner.fill_tolerance = clock_guard.fill_tolerance;
    runner.execution_clock = [day, &clock_guard, previous = -1]() mutable {
        SYSTEMTIME et{};
        std::string current;
        if (!clock_et(et, current) || current != day || !clock_guard.stable()) return -1;
        const int stamp = auto_live::eastern_second(et)*1000 + et.wMilliseconds;
        if (stamp < previous) return -1;
        previous = stamp;
        return stamp;
    };
    auto_live::Runner::ReviewOnError review{runner, ui.out, &audit};
    size_t session = 0;
    // Tracking is independent of permission to cancel or submit an exit.
    runner.track_day = [&](const auto_live::Plan& active,const live_order::Ticket& t,const std::string& order,const std::string& request,
                           int state,const auction_exit::ExecutionTimes& times) {
        monitor.add(active,t,order,request,state,times);
        if (monitor.left_for_review()) {
            ui.out << "UNVERIFIED ENTRY: " << t.symbol << " / " << order
                   << " / Check in PPro8. Passive tracking is off.\n" << std::flush;
            audit.write("position_review_required",{{"symbol",t.symbol},{"order",order},
                        {"detail","passive_tracking_off"}},true);
        }
    };
    auto_live::Arrivals snapshot;
    ULONGLONG window_tick = 0;
    size_t revision = 0, window_revision = 0;
    const auto connect = [&](auto dispatch, std::string& error, const std::string& attempt) {
        live_session::VerifiedGateway gateway(gateway_trace(audit, "order", attempt, &ui.out));
        if (!gateway.open(binding, error)) {
            audit.write("gateway_check_failed", {{"attempt", attempt}, {"detail", error}}, true);
            return trading_desk::Result::blocked;
        }
        return dispatch(gateway, [&] { return gateway.prepare(); });
    };
    const auto ineligible = [&](const auto_live::Arrival& sample, bool preclaim=false, bool first_byte=false) -> const char* {
        execution_timing::Meter meter(&execution_timing::Sample::validation);
        SYSTEMTIME et{};
        std::string now_day;
        const auto now = GetTickCount64();
        if (!audit.good()) return "audit_write_failed";
        if (failed) return "feed_error";
        if (stopped(marker, ui.stop)) return "stop_requested";
        if (!clock_et(et, now_day)) return "clock_error";
        if (now_day != day) return "trading_date_changed";
        if (sample.tick < window_tick) return "before_window";
        if (sample.tick > now) return "clock_changed";
        if (now - sample.tick > auto_live::kFreshMs) return "quote_stale";
        const auto& plan = plans[session];
        if (!sample.usable) return "invalid_market_time";
        const auto* leaf = auto_live::plan_for(plan,sample.row);
        if (!leaf) return "unverified_market";
        if (const auto* reason = auto_live::entry_timing(*leaf, et, now - sample.tick)) return reason;
        if (symbol_blacklist::blocks(plan.blacklist, sample.row.symbol)) return "symbol_blacklisted";
        // A short wait can save a reserved attempt, but must not stretch
        // the interval from the final peer check to the first byte.
        const int stamp = auto_live::market_ms(sample.row.market_time);
        const int check_ms = auto_live::eastern_second(et)*1000 + et.wMilliseconds;
        const bool wait_for_packet = !preclaim && !first_byte && stamp>=0 &&
            auto_live::entry_headroom(sample.tick,now) && auto_live::entry_headroom(stamp,check_ms) &&
            plan.window.end_second*1000-check_ms>=static_cast<int>(auto_live::kEntryMarginMs);
        if (const auto* issue = feed.rank_issue(sample,plan,revision,window_revision,window_tick,
                                                 runner.remaining_units(),wait_for_packet)) return issue;
        if (!audit.good()) return "audit_write_failed";
        if (failed) return "feed_error";
        if (!clock_et(et, now_day) || now_day != day || !clock_guard.stable()) return "clock_changed";
        const auto final_tick = GetTickCount64();
        const int now_ms = auto_live::eastern_second(et)*1000 + et.wMilliseconds;
        if (stamp < 0) return "invalid_market_time";
        const int lead = stamp - now_ms;
        if (lead > 0 && lead <= auto_live::kReceiveLeadMs) {
            // Re-evaluate the snapshot before claiming, even without another packet.
            // No send, ledger reservation or bypass of the final time check.
            const auto due = final_tick + static_cast<ULONGLONG>(lead);
            if (!runner.next_expiry || due < runner.next_expiry) runner.next_expiry = due;
            return "await_market_time";
        }
        if (lead < -static_cast<int>(auto_live::kFreshMs)) return "quote_stale";
        if (!auto_live::time_valid(sample.row, now_ms,
                                  plan.window.start_second*1000)) return "market_time_outside_window";
        if (const auto* reason = auto_live::entry_timing(*leaf, et, final_tick - sample.tick)) return reason;
        if (preclaim && !auto_live::entry_headroom(stamp,now_ms)) return "quote_expiring";
        // A long selection or preflight may have crossed the next poll.
        // Yield only before reserving; never interrupt tracking after a send.
        if (preclaim && !passive_run && monitor.active() && final_tick>=monitor.next) return "fill_poll_due";
        if (leaf->later.enabled() && auto_live::eastern_second(et) >= leaf->cutoff(leaf->exit)) {
            std::string check;
            if (const auto* issue = auto_live::exit_price(sample.row,*leaf,check,&leaf->later)) return issue;
        }
        return stopped(marker, ui.stop) ? "stop_requested" : nullptr;
    };
    const auto exit_allowed = [&] {
        SYSTEMTIME et{};
        std::string now_day;
        return audit.good() && !failed && !stopped(marker, ui.stop) && clock_et(et, now_day) &&
            now_day == day && clock_guard.stable() && plans[session].window.contains(auto_live::eastern_second(et));
    };
    int result = 0;
    const char* reason = "stop_marker_or_marker_check";
    const auto monitoring_allowed = [&] {
        SYSTEMTIME et{};
        std::string current;
        return !stopped(marker,ui.stop) && audit.good() && !failed && clock_et(et,current) &&
               current==day && clock_guard.stable();
    };
    // Do not download an account report on the hot path. Record the rejection
    // immediately, then match the original IDs against one snapshot at idle.
    struct Rejection { live_order::Ticket ticket; long long balance; };
    std::vector<Rejection> rejected;
    runner.rejected_entry = [&](const live_order::Ticket& ticket) {
        rejected.push_back({ticket,runner.remaining_units()});
        ui.out << "ENTRY REJECTED: " << ticket.symbol << " / Checking reason after the window.\n" << std::flush;
        audit.write("entry_rejection_pending",{{"symbol",ticket.symbol},
                    {"remaining_usd",auto_live::format_usd(runner.remaining_units(),true)}},true);
    };
    const auto report_rejections = [&](bool permit_lookup) -> const char* {
        if (rejected.empty()) return nullptr;
        const auto saved=ledger.snapshot();
        auction_exit::Xml doc;
        const auction_exit::Xml* trader=nullptr;
        const char* failure=nullptr;
        if (permit_lookup && saved.available && saved.day==day && monitoring_allowed()) {
            live_session::VerifiedGateway report; // No wire observer for this private report.
            std::string error;
            order_acceptance::Reply reply{};
            if (!report.open(binding,error)) reply.link_issue=report.link_issue();
            else if (monitoring_allowed())
                reply=report(auction_exit::query("GetBlotter",binding.user));
            trader=entry_rejection::read_batch(reply,binding.user,doc,failure);
        }
        if (failure) {
            audit.write("rejection_lookup_failed",{{"reason",failure}},true);
            ui.out << "Live identity not verified during rejection lookup. Run stopped. Check PPro8.\n" << std::flush;
        }
        for (const auto& [ticket,balance] : rejected) {
            std::string detail;
            if (trader && ticket.user==binding.user && monitoring_allowed()) {
                for (const auto& r : saved.records) {
                    if (r.session!=trading_ledger::Session::opening || r.symbol!=ticket.symbol ||
                        r.terminal_state!=9 || r.conflict_state || r.held ||
                        (r.state!=trading_ledger::State::rejected && !r.accepted_this_run)) continue;
                    detail=entry_rejection::match_order(*trader,ticket,day,r.order_number,r.request_id);
                    break;
                }
            }
            if (detail.empty()) detail="Reason unavailable / see PPro8 Blotter";
            ui.out << "REJECTION DETAIL: " << ticket.symbol << " / " << detail << '\n' << std::flush;
            if (!audit.write("entry_rejected",{{"symbol",ticket.symbol},{"reason",detail},
                                          {"remaining_usd",auto_live::format_usd(balance,true)}},true)) break;
        }
        rejected.clear();
        return failure;
    };
    WindowClockCheck schedule;
    while (!stopped(marker, ui.stop)) {
        SYSTEMTIME et{};
        std::string now_day;
        if (!audit.good()) { reason = "audit_write_failed"; result = 2; break; }
        if (failed) { reason = "feed_error"; result = 2; break; }
        if (!clock_et(et, now_day)) { reason = "clock_error"; result = 2; break; }
        const int second = auto_live::eastern_second(et);
        if (now_day != day) { reason = "trading_date_changed"; break; }
        const auto& plan = plans[session];
        const bool stable = clock_guard.stable();
        const int until = plan.window.start_second - second;
        if (!stable && (!remeasure || (window_tick && until > 0) || plan.window.contains(second) ||
                        !runner.watches.empty())) {
            reason = "clock_skew_or_step"; result = 2; break;
        }
        if (schedule.retry_at && until <= 30) { reason = "clock_recheck_failed"; result = 2; break; }
        // Only passive observation may time out. No more entries in any
        // selected session. Never mark unresolved orders complete or cancel.
        if (passive_run && session+1==plans.size() && monitor.active() &&
            second>=plan.window.end_second+day_guard::kPassiveTailSeconds) {
            if (!monitor.leave_for_review("passive_timeout",audit,ui.out)) {
                reason="audit_write_failed"; result=2;
            } else reason="passive_timeout";
            break;
        }
        if (!rejected.empty() && until>120 && !monitor.active() && runner.watches.empty() && stable) {
            if (const auto* failure=report_rejections(true)) {
                reason=failure; result=1; break;
            }
            continue;
        }
        const auto poll_slot=[&](int at) {
            return !passive_run || day_guard::passive_poll_slot(plan.window.start_second-at,
                session+1==plans.size(),at-plan.window.end_second);
        };
        if (poll_slot(second) && monitor.active() && GetTickCount64()>=monitor.next) {
            // Account reports are not written to the high-frequency wire log.
            // Log verified aggregates and durable cancel/exit outcomes instead.
            live_session::VerifiedGateway gateway;
            std::string error;
            const bool opened=gateway.open(binding,error);
            const auto current_slot=[&] {
                SYSTEMTIME current_et{};
                std::string current_day;
                if (!clock_et(current_et,current_day) || current_day!=day || !clock_guard.stable())
                    return day_guard::PollSlot::invalid;
                return poll_slot(auto_live::eastern_second(current_et))
                    ? day_guard::PollSlot::open : day_guard::PollSlot::closed;
            };
            const bool ok=opened ? monitor.poll(gateway,monitoring_allowed,ledger,day,runner,feed,audit,ui.out,current_slot)
                : monitor.connection_failed(gateway.link_issue(),monitoring_allowed() && runner.watches.empty(),audit,ui.out);
            if (!ok) {
                reason = monitor.conflict_reason() ? monitor.conflict_reason() :
                    monitor.hit ? "limit_cancel_unresolved" : "fill_monitor_failed";
                result=1;
                break;
            }
            if (monitor.hit) { reason="fill_limit_reached"; break; }
            if (monitor.review_only && !monitor.active() && runner.watches.empty()) {
                reason="exit_review_required"; result=1; break;
            }
            continue; // Re-read clock, window and stop after account queries.
        }
        if (!runner.watches.empty()) {
            const auto calendar = exchange_calendar::us_equities(et.wYear, et.wMonth, et.wDay, et.wDayOfWeek);
            const int auction = plan.opening ? exchange_calendar::kOpen :
                calendar == exchange_calendar::Status::early_close ? exchange_calendar::kEarlyClose : exchange_calendar::kClose;
            if (second >= auction*60 + 90) { reason = "exit_review_timeout"; result = 1; break; }
            if (GetTickCount64() >= next_poll) {
                live_session::VerifiedGateway check(gateway_trace(audit, "exit_tracking", {}, &ui.out));
                std::string error;
                if (!check.open(binding, error) || !runner.poll_exit(check, day, ui.out, audit, &ledger)) {
                    reason = "exit_tracking_failed"; result = 1; break;
                }
                next_poll = GetTickCount64() + (std::max)(100ULL, 2000ULL / (runner.watches.size()+1));
                continue; // Re-read ET after any blocking status call.
            }
        }
        // A submitted auction exit can remain working until the cross. Keep
        // watching it through the next segment of the SAME auction. Never
        // carry an open-auction watch into the closing auction.
        if (second >= plan.window.end_second && (runner.watches.empty() ||
            (session+1<plans.size() && plans[session+1].opening==plan.opening))) {
            if (session+1 == plans.size() && monitor.active()) {
                if (window_tick) {
                    ui.out << (passive_run
                        ? "Entry window ended. Tracking for up to 2 minutes after the window. Orders may remain open.\n"
                        : "Entry window ended. Monitoring working orders until terminal, stop or ET date change.\n") << std::flush;
                    window_tick=0;
                }
                Sleep(25);
                continue;
            }
            if (++session == plans.size()) { reason = "window_ended"; break; }
            runner.start_session(plans[session]);
            feed.active_plan.store(&plans[session],std::memory_order_release);
            schedule = {};
            window_tick = 0;
            publish_budget(plans[session],0,feed.revision());
            continue;
        }
        if (remeasure && !window_tick) {
            const auto tick = GetTickCount64();
            const auto action = schedule.decide(until,tick,clock_guard.checked_at,stable,!runner.watches.empty());
            using Action = WindowClockCheck::Action;
            if (action == Action::block) {
                reason = "clock_recheck_failed"; result = 2; break;
            }
            if (action == Action::wait) { Sleep(25); continue; }
            if (action == Action::probe) {
                ClockGuard candidate;
                const char* trigger = schedule.retry_at ? "retry" : stable ? "sample_age" : "idle_clock_change";
                if (!audit.write("clock_recheck", {{"session",plan.opening?"open":"close"},
                        {"reason",trigger},{"seconds_to_window",std::to_string(until)}},true) ||
                    !clock_preflight(candidate,remaining_auction_exits(plans,session),
                                     ui.stop,audit,ui.out,remeasure,true,&ui)) {
                    reason = "clock_recheck_failed"; result = 2; break;
                }
                if (!candidate.measured) {
                    if (!audit.write("clock_retry", {{"reason","no_time_samples"}},true)) {
                        reason = "audit_write_failed"; result = 2; break;
                    }
                    schedule.retry_at = tick + 15000;
                    continue;
                }
                SYSTEMTIME after{};
                std::string after_day;
                if (!clock_et(after,after_day) || after_day != day ||
                    auto_live::eastern_second(after) >= plan.window.start_second || !candidate.stable()) {
                    reason = "clock_recheck_failed"; result = 2; break;
                }
                clock_guard = candidate;
                runner.fill_tolerance = clock_guard.fill_tolerance;
                schedule.retry_at = 0;
                continue;
            }
        }
        const bool selecting = plan.window.contains(second) && !runner.capped() && (passive_run || !monitor.hold);
        if (selecting) {
            if (!window_tick) {
                window_tick = GetTickCount64();
                runner.minimum_tick = window_tick;
                // Fence earlier segments out of the new preset's Top N.
                window_revision = feed.window_boundary(plan);
                publish_budget(plan,window_tick,window_revision);
                if (!audit.write("window_started", {{"session", plan.opening ? "open" : "close"},
                        {"window_id",plan.window_id()},{"strategy",std::to_string(plan.strategy_index)},
                        {"eligible_receipt_tick_ms", std::to_string(window_tick)},
                        {"after_revision", std::to_string(window_revision)}})) {
                    reason = "audit_write_failed"; result = 2; break;
                }
                ui.out << plan.window_id() << "  " << auto_live_window::format_time(plan.window.start_second)
                       << " ET  #" << plan.strategy_index << "  Limit " << plan.entry_type << '\n'
                       << "Trading window is open. Waiting for eligible IMBALANCE updates.\n" << std::flush;
            }
            if (feed.copy_changed(revision, snapshot,
                    runner.next_expiry && GetTickCount64() >= runner.next_expiry) &&
                !runner.process(snapshot, ledger, day, connect, ineligible, ui.out, &audit, revision, window_revision,
                                exit_allowed)) {
                reason = audit.good() ? "order_flow_blocked" : "audit_write_failed";
                result = 1;
                break;
            }
            if (ui.publish && board_remaining != runner.remaining_units())
                publish_budget(plan,window_tick,window_revision);
        }
        const auto now = GetTickCount64();
        if (now >= next_summary && reported != runner.skips.count()) {
            runner.skips.show(ui.out);
            reported = runner.skips.count();
            next_summary = now + 30000;
        }
        if (now >= next_display) {
            const auto last = stats.last.load();
            const auto usable = stats.usable.load();
            const auto& m=runner.last;
            using execution_timing::value;
            ui.out << "METRICS: " << stats.rate.load() << "/s  pkt " << (last && now>=last ? value(now-last) : "--")
                << "ms  age " << (usable && now>=usable ? value(now-usable) : "--") << "ms  bad " << stats.invalid.load() << (stats.backlog ? "  backlog" : "  coverage ?")
                << "\n" << (runner.last_symbol.empty()?"Latest":runner.last_symbol)
                << " (us)  feed " << value(m.parse) << "  rank " << value(m.rank)
                << "\nCheck " << value(m.pre_check) << "  ledger " << value(m.pre_ledger)
                << "\nTo send " << value(m.dispatch) << "  reply " << value(m.reply)
                << "\nPost " << value(m.followup) << "  exit " << value(m.exit_check) << "  all " << value(m.total)
                << "\n" << std::flush;
            next_display = now + 1000;
        }
        if (selecting && !runner.capped()) feed.wait_for_change(revision,runner.next_expiry);
        else Sleep(25);
    }
    if (const auto* failure=report_rejections(!result && (std::string_view(reason)=="window_ended" ||
                                                         std::string_view(reason)=="passive_timeout"))) {
        reason=failure; result=1;
    }
    if (monitor.review_only && !result) result=1;
    if (monitor.active() && (!monitor.hit || result!=0)) {
        ui.out << "POSITION REVIEW: Monitoring stopped. Verify working orders, fills and positions now. Do not resend.\n" << std::flush;
        if (passive_run) monitor.list_pending(ui.stop?"operator_stop":reason,audit,ui.out);
        else audit.write("position_review_required",{{"detail",reason}},true);
        if (!result) result=1;
    }
    runner.report_pending(ui.out);
    for (const auto& watch : runner.watches) {
        audit.write("position_review_required", {{"symbol", watch.entry.symbol}, {"order", watch.order},
                    {"detail", reason}}, true);
        result = 1;
    }
    const std::string loop_reason = reason;
    if (ui.stop) reason = "operator_stop";
    finished = true;
    receiver.join();
    const auto& counts=runner.skips;
    if (counts.count()!=reported) counts.show(ui.out);
    audit.write("entry_skip_summary", {{"unit","row_checks"},
        {"budget",std::to_string(counts.budget)}, {"near_expiry",std::to_string(counts.expiring)},
        {"quote_stale",std::to_string(counts.stale)}, {"stale_unsent_subset",std::to_string(counts.stale_unsent)},
        {"unsent_after_claim",std::to_string(counts.unsent)},
        {"rank_changed",std::to_string(counts.outside)}, {"rank_busy",std::to_string(counts.busy)},
        {"quote_replaced",std::to_string(counts.replaced)}},true);
    if (!audit.good()) { reason = "audit_write_failed"; result = 2; }
    else if (failed) { reason = "feed_error"; result = 2; }
    audit.write("run_stopped", {{"reason", reason}, {"loop_reason",loop_reason},
        {"session",plans[(std::min)(session,plans.size()-1)].opening?"open":"close"},
        {"attempt_cap_reached",runner.capped() && !runner.entries_stopped?"true":"false"},
        {"fill_cap_reached",monitor.hit?"true":"false"},
        {"remaining_usd",auto_live::format_usd(runner.remaining_units(),true)},
        {"monitor_active",monitor.active()?"true":"false"},
        {"passive_review",monitor.left_for_review()?"true":"false"},
        {"pending_exits",std::to_string(runner.watches.size())},
        {"last_symbol",runner.last_symbol}, {"revision",std::to_string(revision)}}, true);
    if (failed || result == 2) ui.out << "Automatic run stopped on a feed, clock, or audit error.\n";
    ui.out << "Automatic run ended. Check PPro8 for open orders, fills and positions. No automatic resend or flatten.\n" << std::flush;
    return result;
}

bool requested_auctions(const std::vector<auto_live::Plan>& plans,exit_setup::Selection& first,
                        exit_setup::Selection* second=nullptr) {
    first={};
    if (second) *second={};
    for (const auto& session:plans) for (const auto& plan:auto_live::by_market(session)) {
        if (!session.continuous_entry() || session.entry_type!=plan.entry_type ||
            session.opening!=plan.opening || session.second_period!=plan.second_period) return false;
        if (!plan.exit.requested) continue;
        if (plan.second_period && !second) return false;
        auto& mask=plan.second_period ? *second : first;
        const auto& kinds=plan.exit_kind;
        if (kinds.empty() || kinds.back()=='+') return false;
        std::istringstream stream(kinds);
        for (std::string kind;std::getline(stream,kind,'+');) {
            const auto n=auto_exits::index_for(plan.filter.market,kind);
            if (n<0 || mask[n] || (n%4<2)!=plan.opening) return false;
            mask[n]=true;
        }
    }
    return true;
}

bool has_selection(const exit_setup::Selection& mask) {
    return std::any_of(mask.begin(),mask.end(),[](bool b){return b;});
}

// One read, two independent selections. The two periods can even choose
// different classes of the same venue / exit kind. Never borrow a missing pin.
bool prepare_auctions(std::vector<auto_live::Plan>& plans,auto_exits::Snapshot& fresh,
                      const auto_exits::Snapshot& pinned,int close_second,std::string& error,
                      auto_exits::SelectionCheck scope=auto_exits::SelectionCheck::current_process,
                      const auto_exits::Snapshot* pinned2=nullptr,auto_exits::Snapshot* resolved2=nullptr) {
    exit_setup::Selection mask{},mask2{};
    auto second=fresh;
    if (!requested_auctions(plans,mask,&mask2) || !auto_exits::apply_selection(fresh,pinned,mask,scope) ||
        (has_selection(mask2) && (!pinned2 || !auto_exits::apply_selection(second,*pinned2,mask2,scope)))) {
        error="Auction selection changed. Refresh the template list and select again.";
        return false;
    }
    for (auto& session:plans) {
        for (auto& plan:auto_live::by_market(session)) {
            if (!plan.exit.requested) continue;
            plan.auction_second=close_second;
            if (!auto_exits::bind_exit(plan.second_period ? second : fresh,plan,error)) return false;
            if (plan.exit.cover_only() && session.filter.side!="S") {
                error="Buy-only LOC requires a saved short-only strategy.";
                return false;
            }
            plan.window.end_second=plan.cutoff(plan.later.enabled()?plan.later:plan.exit);
            if (plan.entry_end()<=plan.window.start_second) {
                error="Trading window must exceed the auction exit reserve.";
                return false;
            }
        }
    }
    if (resolved2) *resolved2=std::move(second);
    error.clear();
    return true;
}

bool verify_auction_scan(const auto_exits::Snapshot& raw,const auto_exits::Snapshot& pinned,
                         const exit_setup::Selection& mask) {
    auto fresh=raw;
    return auto_exits::apply_selection(fresh,pinned,mask) && auto_exits::same(pinned,fresh);
}

using PairKey=std::tuple<std::string,std::string,std::string>; // venue, method and route
using Pairs=std::map<PairKey,ppro_template_provider::Pair>;
PairKey entry_key(const auto_live::Plan& plan) {return {plan.filter.market,plan.entry_type,plan.entry_route};}

// Both maps come from collect_entries, each bound to its own verified Live
// process. The target-day login must separately match the user at the click.
bool same_scheduled_entries(const Pairs& pinned,const Pairs& current) {
    return !pinned.empty() && pinned.size()==current.size() &&
        std::equal(pinned.begin(),pinned.end(),current.begin(),[](const auto& a,const auto& b) {
            return a.first==b.first && ppro_template_provider::same_scheduled_pair(a.second,b.second);
        });
}

template<class Resolve>
bool collect_entries(const std::vector<auto_live::Plan>& plans,const auto_exits::Snapshot& catalog,
                     DWORD pid,const std::string& user,Resolve resolve,Pairs& pairs,std::string& error) {
    pairs.clear();
    std::string generation;
    for (const auto& session:plans) for (const auto& leg:auto_live::by_market(session)) {
        if (!session.continuous_entry() || session.entry_type!=leg.entry_type) return false;
        auto [it,added]=pairs.try_emplace(entry_key(leg));
        auto& pair=it->second;
        if ((added && !resolve(leg,pair)) || !ppro_template_provider::pair_matches(leg,pair)) {
            error=leg.filter.market+": "+(error.empty()?"Entry method and template pair do not match.":error);
            return false;
        }
        if (catalog.pid && !auto_exits::matches(catalog,pid,user,pair.generation)) {
            error="PPro8 exit and entry templates do not share the same Live profile.";
            return false;
        }
        const auto& id=pair.generation;
        const auto last=id.rfind('/');
        const auto classes=last==id.npos || !last?id.npos:id.rfind('/',last-1);
        if (classes==id.npos || !ppro_template_provider::valid_catalog_generation(id.substr(0,classes)) ||
            (!generation.empty() && id.substr(0,classes)!=generation)) {
            error="PPro8 profile changed between markets. No order is armed.";
            return false;
        }
        generation=id.substr(0,classes);
    }
    return !pairs.empty();
}

using auto_live_runtime::StartOutcome;

StartOutcome check_start_window(const auto_live::Plan& plan, const SYSTEMTIME& et, bool clock_valid) {
    if (!clock_valid || !auto_live::valid_day_window(plan, et)) return StartOutcome::clock_or_window;
    return auto_live::eastern_second(et) >= plan.entry_end() ? StartOutcome::window_ended : StartOutcome::none;
}

bool identify_live(const std::string& expected_user, live_session::SessionBinding& binding,
                   trade_audit::Log& audit, auto_live_runtime::Interaction& ui) {
    // No UDP socket is opened when identifying an account for a future run.
    WSADATA version{};
    const int socket_startup = WSAStartup(MAKEWORD(2, 2), &version);
    if (socket_startup != 0) {
        audit.write("startup_blocked", {{"reason", "winsock_startup_failed"},
            {"socket_error", std::to_string(socket_startup)}}, true);
        return false;
    }
    const struct WinsockCleanup { ~WinsockCleanup() { WSACleanup(); } } cleanup;
    std::string error;
    if (live_session::discover_session(expected_user, binding, error, gateway_trace(audit, "startup")))
        return audit.good();
    audit.write("startup_blocked", {{"reason", "identity_or_ledger_path"}, {"detail", error}}, true);
    ui.out << "No live order armed: " << error << '\n';
    return false;
}

#ifdef IMBALANCE_AUTO_GUI
bool check_copy(const live_session::InstallationCheck& installation,
                trade_audit::Log& audit, auto_live_runtime::Interaction& ui) {
    using Issue = live_session::InstallationIssue;
    // A failed process check occurs before binding or opening any ledger.
    if (installation.issue != Issue::none) {
        const bool conflict = installation.issue == Issue::other_copy || installation.issue == Issue::retired;
        ui.outcome = conflict ? StartOutcome::other_live_copy : StartOutcome::installation_unverified;
        ui.blocker = installation.label.empty()
            ? "Windows error " + std::to_string(installation.win32_error) : installation.label;
        const auto detail = installation.message();
        audit.write("startup_blocked", {{"reason", conflict ? "other_live_copy" : "installation_unverified"},
            {"detail", detail}, {"blocking_pid", std::to_string(installation.pid)},
            {"win32_error", std::to_string(installation.win32_error)}}, true);
        ui.out << detail << ".\n" << (conflict
            ? "Check the other window, including minimized copies. Close it only if idle.\n"
            : "Check running copies and Windows permissions.\n");
        return false;
    }
    return true;
}

bool begin_live_day(trading_ledger::OpenResult opened, trading_ledger::Ledger& ledger,
                    const std::string& day, std::string& error, trade_audit::Log& audit,
                    auto_live_runtime::Interaction& ui,
                    const live_session::InstallationCheck& installation = {}) {
    if (!check_copy(installation, audit, ui)) return false;
    if (opened == trading_ledger::OpenResult::error || !ledger.begin_live_day(day, error)) {
        ui.outcome = StartOutcome::ledger_unavailable;
        audit.write("startup_blocked", {{"reason", "ledger_unavailable"}, {"detail", error}}, true);
        ui.out << "Cannot open the live ledger: " << error
               << ". Check other running instances and file access. Do not delete the ledger.\n";
        return false;
    }
    const auto saved = ledger.snapshot();
    size_t held = 0;
    for (const auto& record : saved.records) if (record.held) ++held;
    if (held) {
        ui.out << "Earlier orders today are unresolved. Their symbols stay blocked.\n"
               << "They may still fill outside this run's fill limits and automatic cancels. Do not resend.\n"
               << std::flush;
    }
    return audit.write("live_day_started", {{"trading_day_et", day},
        {"retained_claims", std::to_string(saved.records.size())}, {"held_claims", std::to_string(held)}}, true);
}

std::optional<live_schedule::Target> select_session(const SYSTEMTIME& click, const std::vector<auto_live::Plan>& plans,
                                                    const auto_exits::Snapshot* pinned, std::string& error,
                                                    const auto_exits::Snapshot* pinned2=nullptr) {
    return live_schedule::choose(click, plans, [&](auto& preview, int close, auto& issue) {
        exit_setup::Selection mask{},mask2{};
        if (!requested_auctions(preview,mask,&mask2)) { issue = "Invalid auction selection."; return false; }
        if (!has_selection(mask) && !has_selection(mask2)) return true;
        if (!pinned) { issue = "Missing auction templates."; return false; }
        auto scan = *pinned;
        return prepare_auctions(preview,scan,*pinned,close,issue,auto_exits::SelectionCheck::current_process,pinned2);
    }, error);
}

template<class Clock, class Pause>
bool await_schedule(const live_schedule::Target& target, const std::string& clicked_day,
                    const StopFiles& marker, trade_audit::Log& audit, auto_live_runtime::Interaction& ui,
                    Clock clock, Pause pause) {
    using live_schedule::Wake;
    const auto stop = [&] { return stopped(marker, ui.stop); };
    const auto interrupted = [&] {
        if (stop()) ui.outcome = StartOutcome::stopped_before_arm;
        return false;
    };
    if (stop() || !ui.schedule || !audit.write("live_scheduled", {
            {"click_day_et", clicked_day}, {"trading_day_et", target.day},
            {"first_start_et", auto_live_window::format_time(target.start)},
            {"first_entry_end_et", auto_live_window::format_time(target.end)},
            {"prepare_sec", std::to_string(live_schedule::preparation_seconds)}}, true) ||
        !ui.schedule(target.label())) return interrupted();
    ui.out << "Scheduled once: " << target.label() << "\n"
           << "Keep this app open. Use Cancel schedule to stop.\n"
           << "After a PPro8 restart, sign in to the same Live user before checks begin.\n"
           << "Checks begin up to 2 minutes early. No orders before the window.\n" << std::flush;
    // Detect wall-clock steps against uptime between polls, not accumulated
    // oscillator drift over a long weekend. ET daylight changes do not step UTC.
    ClockGuard interval;
    const auto sample = [&](SYSTEMTIME& et, std::string& day) {
        const auto before = ClockGuard::baseline();
        if (!clock(et, day) || !interval.stable()) return false;
        interval.origin = before;
        return true;
    };
    const auto wake = live_schedule::wait(target, clicked_day, sample, stop, pause);
    if (wake != Wake::ready) {
        const bool canceled = wake == Wake::canceled;
        ui.outcome = canceled ? StartOutcome::stopped_before_arm : StartOutcome::clock_or_window;
        audit.write("schedule_ended", {{"trading_day_et", target.day},
            {"reason", canceled ? "stop_requested" : wake == Wake::expired ? "expired" : "clock_error"}}, true);
        ui.out << (canceled ? "Schedule canceled. No order was armed.\n" :
                              "Clock changed or scheduled window missed. No rollover. Not armed.\n");
        return false;
    }
    if (!ui.schedule({}) || stop() || !audit.write("schedule_preflight", {{"trading_day_et", target.day}}, true))
        return interrupted();
    ui.out << "Rechecking scheduled run: " << target.label() << '\n' << std::flush;
    return true;
}
#endif

int execute(int argc, wchar_t** argv, trade_audit::Log& audit, auto_live_runtime::Interaction& ui) {
#ifdef IMBALANCE_AUTO_GUI
    if (!ui.direct_enable) {
        ui.outcome = StartOutcome::blocked;
        audit.write("startup_blocked", {{"reason", "explicit_enable_required"}}, true);
        return 2;
    }
    ui.direct_enable = false; // Consume this click even if a later startup check fails.
#endif
    std::vector<auto_live::Plan> plans;
    unsigned short port = 0;
    std::string error;
    if (!parse_run(argc,argv,ui,plans,port,error)) {
        audit.write("startup_blocked", {{"reason", "invalid_options"}, {"detail", error}}, true);
        ui.out << (error.empty() ? (kAutomaticTemplates ? "Invalid settings. Check the Eastern windows and limits."
            : "Invalid settings. Check the feed port, Eastern window and limits.") : error) << '\n';
        return 2;
    }
    if (ui.stop) {
        ui.outcome = StartOutcome::stopped_before_arm;
        audit.write("startup_blocked", {{"reason", "operator_stop"}}, true);
        return 1;
    }
    const auto executable_dir = audit.path().parent_path().parent_path();
    PWSTR profile = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &profile))) {
        ui.out << "Cannot verify shared stop location. No order is armed.\n";
        return 2;
    }
    const StopFiles marker{executable_dir / L"STOP_AUTO_LIVE", std::filesystem::path(profile) / L"STOP_AUTO_LIVE"};
    CoTaskMemFree(profile);
    if (stopped(marker, ui.stop)) {
        audit.write("startup_blocked", {{"reason", "stop_requested"}}, true);
        ui.out << "Stop requested, or STOP_AUTO_LIVE is present or cannot be checked.\n";
        return 2;
    }
    symbol_blacklist::LockedList blacklist;
    if (!blacklist.open(executable_dir / symbol_blacklist::kFileName, true)) {
        audit.write("startup_blocked", {{"reason", "symbol_blacklist_unavailable"}}, true);
        ui.out << "Cannot read the symbol blacklist. No order is armed.\n";
        return 2;
    }
#ifdef IMBALANCE_AUTO_GUI
    // Compare under the lock that stays alive through scheduling and execution.
    if (!auto_live_runtime::same_blacklist(ui.blacklist_snapshot,blacklist)) {
        ui.outcome = StartOutcome::blacklist_changed;
        audit.write("startup_blocked", {{"reason", "symbol_blacklist_changed"}}, true);
        ui.out << auto_live_runtime::blacklist_change_notice << '\n';
        return 2;
    }
#endif
    live_session::SessionBinding binding;
    std::string expected_user;
    Pairs scheduled_entries;
    auto_exits::Snapshot auction_scan,auction_scan2;
    exit_setup::Selection auction_mask{},auction_mask2{};
    bool needs_catalog = false;
    const auto read_auctions = [&](int auction_close) {
        if (!requested_auctions(plans,auction_mask,&auction_mask2)) {
            ui.out << "Invalid auction selection. No order is armed.\n";
            return false;
        }
        needs_catalog=has_selection(auction_mask) || has_selection(auction_mask2);
        if (!needs_catalog) return true;
        if (!ui.exit_snapshot || !auto_exits::scan_current(executable_dir,ui.stop,auction_close,auction_scan)) {
            audit.write("startup_blocked",{{"reason","auction_probe_failed"},{"detail",auction_scan.error}},true);
            ui.out << "PPro8 auction templates unavailable. No order is armed.\n";
            return false;
        }
        // Only the second read, after a successful scheduled wait, may bind
        // to a new process. collect_entries checks it against the new login.
        const auto scope=scheduled_entries.empty() ? auto_exits::SelectionCheck::current_process
                                                   : auto_exits::SelectionCheck::scheduled_wake;
        if (!prepare_auctions(plans,auction_scan,*ui.exit_snapshot,auction_close,error,scope,
                              ui.second_exit_snapshot.get(),&auction_scan2)) {
            audit.write("startup_blocked",{{"reason","auction_exit_configuration_invalid"},{"detail",error}},true);
            ui.out << "Not armed. PPro8 auction: " << error << '\n';
            return false;
        }
        return true;
    };
    const auto resolve_templates=[&](Pairs& pairs) {
        return collect_entries(plans,auction_scan,binding.endpoint.pid,binding.user,
            [&](const auto& leg,auto& pair) {
                return !stopped(marker,ui.stop) &&
                    ppro_template_provider::resolve(executable_dir,leg,binding.endpoint.pid,binding.user,
                                                   ui.stop,pair,error);
            },pairs,error);
    };

#ifdef IMBALANCE_AUTO_GUI
    SYSTEMTIME click{};
    std::string clicked_day;
    if (!trading_ledger::eastern_time(ui.click_utc, click, clicked_day, error) || ui.strategy_snapshot.empty()) {
        ui.outcome = StartOutcome::clock_or_window;
        audit.write("startup_blocked", {{"reason", "missing_click_time_or_strategy"}}, true);
        return 2;
    }
    const auto target = select_session(click,plans,ui.exit_snapshot.get(),error,ui.second_exit_snapshot.get());
    if (!target) {
        ui.outcome = StartOutcome::clock_or_window;
        audit.write("startup_blocked", {{"reason", "no_valid_window"}, {"detail", error}}, true);
        ui.out << "Not armed. " << error << '\n';
        return 2;
    }
    if (target->skipped) {
        if (!audit.write("elapsed_windows_skipped", {{"trading_day_et",target->day},
                {"count",std::to_string(target->skipped)},{"next_window",plans[target->skipped].window_id()}},true)) return 2;
        plans.erase(plans.begin(),plans.begin()+target->skipped);
        ui.out << "Elapsed windows skipped. Running only today's remaining windows.\n" << std::flush;
    }
    if (target->deferred) {
        // Pin the Live identity and exact route/profile at the click. Do not
        // touch the trading ledger, account reports or order feed overnight.
        if (!check_copy(live_session::check_installation(executable_dir), audit, ui) ||
            !identify_live({}, binding, audit, ui) || !read_auctions(target->close)) return 2;
        expected_user = binding.user;
        if (expected_user.empty() || !resolve_templates(scheduled_entries)) {
            audit.write("startup_blocked", {{"reason","schedule_templates_unavailable"},{"detail",error}},true);
            ui.out << "Not scheduled. " << error << '\n';
            return 2;
        }
        if (!await_schedule(*target, clicked_day, marker, audit, ui, clock_et, [] { Sleep(250); }))
            return ui.outcome == StartOutcome::stopped_before_arm ? 1 : 2;
        // Restart all normal preflight checks, never the authorization step.
        // Neither yesterday's bound objects nor its clipped windows are reused.
        binding = {};
        auction_scan = {};
        auction_scan2 = {};
        plans.clear();
        if (!parse_run(argc,argv,ui,plans,port,error)) {
            audit.write("startup_blocked", {{"reason", "scheduled_options_changed"}, {"detail", error}}, true);
            ui.out << "Not armed. " << error << '\n';
            return 2;
        }
    }
#endif
    SYSTEMTIME et{};
    std::string day;
    const bool clock_valid = clock_et(et, day);
    const int auction_close = live_schedule::close_second(et);
#ifdef IMBALANCE_AUTO_GUI
    if (!clock_valid || day != target->day || auction_close != target->close ||
        (target->deferred && auto_live::eastern_second(et) < target->start - live_schedule::preparation_seconds)) {
        ui.outcome = StartOutcome::clock_or_window;
        audit.write("startup_blocked", {{"reason", "target_day_or_clock_changed"}}, true);
        ui.out << "Clock or selected session changed. Not armed.\n";
        return 2;
    }
#endif
    if (stopped(marker, ui.stop)) { ui.outcome = StartOutcome::stopped_before_arm; return 1; }
    if (!read_auctions(auction_close)) return 2;
#ifdef IMBALANCE_AUTO_GUI
    if (plans.front().window.start_second != target->start || plans.front().entry_end() != target->end) {
        ui.outcome = StartOutcome::clock_or_window;
        audit.write("startup_blocked", {{"reason", "effective_window_changed"}}, true);
        ui.out << "Clock or selected session changed. Not armed.\n";
        return 2;
    }
#endif
    const int second = auto_live::eastern_second(et);
    using auto_live_window::kSecondsPerMinute;
    for (const auto& plan : plans) {
        const auto result = check_start_window(plan, et, clock_valid);
        if (result != StartOutcome::none) {
            ui.outcome = result;
            const bool ended = result == StartOutcome::window_ended;
            if (ended) ui.blocker = auto_live_window::format_time(plan.entry_end()) + " ET";
            audit.write("startup_blocked", {{"reason", ended ? "window_ended" : "clock_or_window_unavailable"},
                {"trading_day_et", day}, {"entry_end_sec_et", std::to_string(plan.entry_end())},
                {"current_min_et", clock_valid ? std::to_string(second / kSecondsPerMinute) : ""},
                {"current_sec_et", clock_valid ? std::to_string(second) : ""},
                {"window_start_min_et", std::to_string(plan.window.start_second / kSecondsPerMinute)},
                {"window_end_min_et", std::to_string(plan.window.end_second / kSecondsPerMinute)},
                {"window_start_sec_et", std::to_string(plan.window.start_second)},
                {"window_end_sec_et", std::to_string(plan.window.end_second)},
                {"session", plan.opening ? "open" : "close"}}, true);
            ui.out << "The selected Eastern window is not available today.\n";
            if (ended)
                ui.out << "Entry window ended at " << auto_live_window::format_time(plan.entry_end())
                       << " ET. Current time: " << auto_live_window::format_time(second) << " ET.\n";
            return 2;
        }
    }
    ClockGuard clock_guard;
    const bool needs_exit = remaining_auction_exits(plans,0);
    if (!clock_preflight(clock_guard,needs_catalog,ui.stop,audit,ui.out,measure_clock,false,&ui)) return 2;
    if (!live_session::no_legacy_receipt()) {
        audit.write("startup_blocked", {{"reason", "previous_live_receipt"}}, true);
        ui.out << "Previous single-order receipt exists or cannot be verified. Reconcile it before running.\n";
        return 2;
    }
    for (auto& plan : plans) plan.blacklist = blacklist.symbols;
    if (!identify_live(expected_user, binding, audit, ui)) return 2;
    if (needs_exit || plans.front().fill_limits()) {
        WSADATA exit_sockets{};
        const bool wsa_ready = WSAStartup(MAKEWORD(2, 2), &exit_sockets) == 0;
        bool exit_queries_ready = false;
        if (wsa_ready) {
            const struct Cleanup { ~Cleanup() { WSACleanup(); } } cleanup;
            live_session::VerifiedGateway gateway(gateway_trace(audit, "auction_exit_preflight", {}, &ui.out));
            const auto report = [&](const char* command) {
                auto reply = gateway(auction_exit::query(command, binding.user));
                if (reply.framed && reply.body.size() >= live_order::kReportBytes * 9 / 10)
                    ui.out << "WARNING: " << command << " has " << live_order::kReportBytes - reply.body.size()
                           << " bytes left before the report limit. Larger reports can block auction exits.\n";
                return reply;
            };
            fill_totals::Tracker tracker;
            fill_totals::Totals totals;
            exit_queries_ready = !ui.stop && gateway.open(binding, error) &&
                (!needs_exit || (auction_exit::no_working_order(report("GetOpenOrders"), "") &&
                 auction_exit::position(report("GetOpenPositions"), binding.user, ""))) &&
                tracker.read(report("GetTransactions"),binding.user,day,{},totals);
        }
        if (!exit_queries_ready || ui.stop || !audit.good()) {
            audit.write("startup_blocked", {{"reason", "auction_exit_queries_unavailable"}, {"detail", error}}, true);
            ui.out << "Cannot verify required PPro8 XML reports for fills or auction exits. No order is armed.\n";
            return 2;
        }
    }
    Pairs selected;
    if constexpr (kAutomaticTemplates) {
        ui.out << "Checking PPro8 entry templates. No order is armed.\n" << std::flush;
        if (!resolve_templates(selected)) {
            audit.write("startup_blocked", {{"reason", "automatic_templates_unavailable"},
                {"market_filter", plans.front().filter.market}, {"template_stage", "initial"},
                {"entry_route", plans.front().entry_route.empty() ? "auto" : plans.front().entry_route}, {"detail", error}}, true);
            ui.out << error << "\nUse Check route to inspect the selected entry method without arming.\n";
            return 2;
        }
        if (!scheduled_entries.empty()) {
            if (!same_scheduled_entries(scheduled_entries,selected)) {
                audit.write("startup_blocked", {{"reason","scheduled_templates_changed"}}, true);
                ui.out << "Scheduled PPro8 templates or profile changed. Not armed.\n";
                return 2;
            }
            const bool changed=!(scheduled_entries==selected);
            if (!audit.write("schedule_templates_verified",{{"client_start_changed",changed?"true":"false"}},true)) return 2;
            if (changed) ui.out << "PPro8 start time changed. Same Live user and templates verified. Continuing checks.\n" << std::flush;
        }
        for (auto& session : plans) {
            session.catalog_templates = true;
            for (auto& leg : auto_live::by_market(session)) {
                const auto& pair = selected.at(entry_key(leg));
                leg.buy = pair.buy;
                leg.sell = pair.sell;
                leg.catalog_templates = true;
            }
        }
    }
    using trade_audit::number;
#ifndef IMBALANCE_AUTO_GUI
    const auto confirmation = "ARM LIVE " + binding.user;
    std::ostringstream summary;
    summary << "REAL automatic orders for " << binding.user << " on local API " << binding.endpoint.port;
    if (!clock_guard.measured) summary << "\nWARNING: PC time unverified; verify Eastern time before arming.";
    if (clock_guard.slow_warning()) summary << '\n' << kSlowClockWarning;
#endif
    for (const auto& session : plans) for (const auto& plan : auto_live::by_market(session)) {
        const auto& filter = plan.filter;
        const auto& scan=plan.second_period ? auction_scan2 : auction_scan;
        const auto cutoff = [&](const auction_exit::Plan& leg) {
            return leg.enabled() ? auto_live_window::format_time(plan.cutoff(leg)) : std::string{};
        };
        const auto exit_class = [&](const auction_exit::Plan& option)->std::string {
            const int n=auto_exits::index_for(filter.market,option.kind);
            return n<0 ? "" : scan.classes[n];
        };
        if (!audit.write("effective_plan", {{"trading_day_et", day}, {"session", plan.opening ? "open" : "close"},
            {"window_id",plan.window_id()},
            {"window_start_min_et", std::to_string(plan.window.start_second / kSecondsPerMinute)},
            {"window_end_min_et", std::to_string(plan.window.end_second / kSecondsPerMinute)},
            {"window_start_sec_et", std::to_string(plan.window.start_second)},
            {"window_end_sec_et", std::to_string(plan.window.end_second)},
            {"feed_port", kAutomaticTemplates ? "automatic" : std::to_string(port)}, {"api_port", std::to_string(binding.endpoint.port)},
            {"api_pid", std::to_string(binding.endpoint.pid)}, {"user", binding.user},
            {"template_source", kAutomaticTemplates ? selected.at(entry_key(plan)).source : "explicit_console_limits"},
            {"entry_route", kAutomaticTemplates ? plan.entry_route : "console"},
            {"entry_order_type",auto_live::entry_label(plan)},{"entry_auction_class",""},
            {"max_cushion_pct",plan.max_cushion_pct_1e8?auto_live::format_usd(plan.max_cushion_pct_1e8):""},
            {"first_exit_class",exit_class(plan.exit)},{"later_exit_class",exit_class(plan.later)},
            {"auction_exit_type", plan.exit.enabled() ? plan.exit_kind : "off"},
            {"auction_exit_source",plan.exit.cover_only()
                ? (scan.status[3]=="preset_only" ? "ppro_preset" : "ppro_saved_catalog")
                : plan.exit.enabled() ? "ppro_saved_catalog" : "off"},
            {"auction_exit_mode",plan.exit.cover_only() ? "loc_buy_to_cover" : plan.exit.enabled() ? "paired" : "off"},
            {"market_cutoff_et",plan.exit.limit() ? "" : cutoff(plan.exit)},
            {"limit_cutoff_et",cutoff(plan.exit.limit() ? plan.exit : plan.later)},
            {"combined_filter",session.filter.market},
                {"exit_reserve_sec", std::to_string(plan.exit.enabled() ? plan.exit_reserve_sec : 0)},
                {"max_entry_price_1e8", plan.max_price_units ? std::to_string(*plan.max_price_units) : ""},
                {"fresh_top", plan.fresh_top ? "true" : "false"},
                {"budget_top", plan.budget_top ? "true" : "false"},
                {"entry_margin_ms", std::to_string(auto_live::kEntryMarginMs)},
            {"strategy", std::to_string(plan.strategy_index)}, {"rerank", plan.rerank ? "true" : "false"},
            {"entry_cushion_rule","smaller_if_both_positive"},{"track_entry_fills","true"},
            {"buy_template", plan.buy}, {"sell_template", plan.sell}, {"sell_side", "short"},
            {"shares", std::to_string(plan.settings.shares)},
            {"max_shares", plan.max_shares ? std::to_string(*plan.max_shares) : "not configured"},
            {"max_gross_usd", auto_live::format_usd(plan.max_dollars.units)}, {"opening_cap", std::to_string(plan.settings.opening_cap)},
            {"fill_usd",auto_live::format_usd(plan.fill_usd.units)},{"fill_shares",std::to_string(plan.fill_shares)},
            {"fill_symbols",std::to_string(plan.fill_symbols)},
            {"closing_cap", std::to_string(plan.settings.closing_cap)}, {"cushion_pct", number(plan.settings.cushion_pct)},
            {"cushion_abs", number(plan.settings.cushion_abs)}, {"symbol_filter", filter.symbol},
            {"symbol_blacklist", symbol_blacklist::format(session.blacklist)},
            {"side_filter", filter.side}, {"market_filter", filter.market}, {"sort", std::to_string(static_cast<int>(filter.sort))},
            {"descending", filter.descending ? "true" : "false"}, {"top_n", std::to_string(filter.top_n)},
            {"volume_min", number(filter.size.min)}, {"volume_max", number(filter.size.max)},
            {"auction_min", number(filter.auction.min)}, {"auction_max", number(filter.auction.max)},
            {"continuous_min", number(filter.continuous.min)}, {"continuous_max", number(filter.continuous.max)},
            {"paired_min", number(filter.paired.min)}, {"paired_max", number(filter.paired.max)}}, true)) return 2;
#ifndef IMBALANCE_AUTO_GUI
        summary << "\n\n" << filter.market << " / " << (plan.opening ? "Open" : "Close") << "  "
                << auto_live_window::format_time(plan.window.start_second) << " - "
                << auto_live_window::format_time(plan.window.end_second) << " ET"
                << " / Max attempts: " << (plan.opening ? plan.settings.opening_cap : plan.settings.closing_cap);
        summary << "\nEntry method: " << auto_live::entry_label(plan);
        summary << "\nBuy: " << plan.buy << "\nShort entry: " << plan.sell;
        if (plan.exit.enabled()) {
            summary << "\nLast entry before " << auto_live_window::format_time(plan.entry_end())
                    << " ET. Exit reserve: " << plan.exit_reserve_sec << "s (no fill guarantee)";
            for (const auto* option : {&plan.exit,&plan.later}) if (option->enabled()) {
                summary << (option == &plan.later ? "\nThen " : "\n") << option->kind << " until "
                        << cutoff(*option) << " ET" << (option->limit() ? " / CntPx + cushion" : " / Market")
                        << "\nExit class: " << exit_class(*option)
                        << "\nSell long: " << option->sell << "\nCover short: " << option->buy;
            }
        } else summary << "\nAutomatic auction exit: Off";
#endif
    }
    const auto& first = plans.front();
#ifndef IMBALANCE_AUTO_GUI
    summary << "\n\nStop ends monitoring; it does not cancel or flatten.";
    if (!needs_exit) summary << "\nNo automatic exits. Check working orders and positions in PPro8.";
    else summary << "\nOnly verified terminal entry fills before cutoff can exit. Working orders may survive the cutoff.";
    if (first.fill_limits()) {
        const auto value = [](long long n) { return n ? std::to_string(n) : "off"; };
        summary << "\nTrade limits for entries: total ($) " << (first.fill_usd.units ? auto_live::format_usd(first.fill_usd.units) : "off") << " / shares " << value(first.fill_shares)
                << " / stocks " << value(first.fill_symbols)
                << "\nAt any trade limit, stop new orders and try to cancel this run's open orders, including exits."
                << "\nTrades may exceed limits between checks. Cancels can fail. Limits do not close positions.";
    } else summary << "\nNo trade limits. No automatic cancellation.";
    const auto& f = first.filter;
    if (!f.symbol.empty()) summary << "\nSymbol filters use partial matches, not an exact list.";
    const char* sorts[] = {"symbol", "side", "volume", "auction", "continuous", "paired", "market"};
    summary << "\nStrategy " << first.strategy_index << " / " << f.market << " / side " << (f.side.empty() ? "all" : f.side)
            << " / " << sorts[static_cast<int>(f.sort)] << (f.descending ? " DESC" : " ASC")
            << "\nEntry cushion: smaller if both positive: " << number(first.settings.cushion_pct) << "% or $" << number(first.settings.cushion_abs)
            << " / symbols " << (f.symbol.empty() ? "all" : f.symbol.substr(0,60) + (f.symbol.size()>60 ? "..." : ""))
            << "\nVolume " << number(f.size.min) << ".." << number(f.size.max)
            << " / auction " << number(f.auction.min) << ".." << number(f.auction.max)
            << " / CntPx " << number(f.continuous.min) << ".." << number(f.continuous.max)
            << " / paired " << number(f.paired.min) << ".." << number(f.paired.max)
            << "\nShares per order: " << first.settings.shares << "\nOrder total limit ($), including unfilled orders: " << auto_live::format_usd(first.max_dollars.units);
    summary << "\nBlacklisted entries: " << first.blacklist.size();
    summary << "\nPrice limit per share ($) after cushion: "
            << (first.max_price_units ? std::to_string(*first.max_price_units / auto_live::kPriceScale) + "." +
                std::to_string(auto_live::kPriceScale + *first.max_price_units % auto_live::kPriceScale).substr(1) : "OFF")
            << "\nTop " << first.filter.top_n << (first.fresh_top ? " / recent quotes only, lower ranks can move up" : " / include older quotes")
            << (first.budget_top ? " / within remaining order budget" : "")
            << " / recheck before ordering"
            << "\nMarketTime must be Eastern, within 5s. Entry cap excludes exits.";
    summary << "\nUDP " << port;
    summary << "\n\nVerify the funding account and templates in PPro8 and stop any other sender on that account."
              << "\nAfter arming, eligible orders are submitted automatically.";
#endif
    std::string today;
    const auto first_window_available = [&] {
        return clock_guard.stable() && clock_et(et, today) && today == day && auto_live::eastern_second(et) < first.entry_end();
    };
    const auto can_finish_startup = [&] {
        if (stopped(marker, ui.stop)) ui.outcome = StartOutcome::stopped_before_arm;
        else if (!first_window_available()) ui.outcome = StartOutcome::clock_or_window;
        else return true;
        return false;
    };
#ifdef IMBALANCE_AUTO_GUI
    if (!can_finish_startup()) {
        audit.write("arm_blocked", {{"reason", "clock_window_or_stop_changed"}}, true);
        return 1;
    }
    if (!audit.write("direct_enable", {}, true)) return 2;
#else
    const char* arm_blocked = nullptr;
    if (stopped(marker, ui.stop)) arm_blocked = "stop_requested_before_confirmation";
    else if (!ui.confirm || !ui.confirm(summary.str(), confirmation)) {
        ui.outcome = StartOutcome::none;
        arm_blocked = "confirmation_declined";
    }
    else if (stopped(marker, ui.stop)) arm_blocked = "stop_requested_after_confirmation";
    else if (!first_window_available()) {
        ui.outcome = StartOutcome::clock_or_window;
        arm_blocked = "window_unavailable_after_confirmation";
    }
    if (arm_blocked) {
        if (ui.outcome == StartOutcome::blocked) ui.outcome = StartOutcome::stopped_before_arm;
        audit.write("arm_blocked", {{"reason", arm_blocked}}, true);
        return 1;
    }
    if (!audit.write("arm_confirmed", {}, true)) return 2;
#endif
    live_session::LedgerBinding workspace;
    trading_ledger::Ledger ledger;
    const auto opened = workspace.open(binding.user, ledger, day, error);
#ifdef IMBALANCE_AUTO_GUI
    if (!begin_live_day(opened, ledger, day, error, audit, ui, workspace.installation)) return 2;
#else
    const auto saved = ledger.snapshot();
    if (opened == trading_ledger::OpenResult::error || !saved.available || saved.unresolved) {
        audit.write("startup_blocked", {{"reason", "ledger_unavailable_or_unresolved"}, {"detail", error}}, true);
        ui.out << "Cannot start console trading: " << error << '\n';
        return 2;
    }
    if (opened == trading_ledger::OpenResult::reconciliation_required) {
        const auto review = "REVIEW LIVE " + binding.user;
        std::string review_summary = "Existing ledger " + saved.day + ": " + saved.counts() +
            ".\nReview PPro8 orders, fills and positions independently. Same-day claims are retained.";
        size_t exit_claims = 0;
        for (const auto& record : saved.records) {
            if (record.session != trading_ledger::Session::closing) continue;
            if (++exit_claims <= 3) review_summary += "\nCheck auction exit " + record.symbol +
                " / order " + (record.order_number.empty() ? "unverified" : record.order_number);
        }
        if (exit_claims) review_summary += "\nAuction exit claims: " + std::to_string(exit_claims) +
            ". Check ALL legs in PPro8. Acceptance does not prove flat.";
        if (stopped(marker, ui.stop) || !ui.confirm(review_summary, review) || stopped(marker, ui.stop) ||
            !first_window_available() ||
            !ledger.confirm_review(saved.revision, error) || !ledger.advance_day(day, error)) {
            ui.outcome = StartOutcome::blocked;
            audit.write("ledger_review_blocked", {{"detail", error}}, true);
            ui.out << "Review did not complete; no automatic order sent. " << error << '\n';
            return 2;
        }
        if (!audit.write("ledger_review_confirmed", {{"previous_day_et", saved.day}}, true)) return 2;
    }
#endif
    if constexpr (kAutomaticTemplates) {
        Pairs rechecked;
        auto_exits::Snapshot fresh;
        error.clear();
        const char* issue = nullptr;
        if (stopped(marker, ui.stop)) issue = "stop_before_recheck";
        else if (!resolve_templates(rechecked)) issue = "lookup_failed";
        else if (!(rechecked == selected)) issue = "pair_or_profile_changed";
        else if (needs_catalog && (!auto_exits::scan_current(executable_dir,ui.stop,auction_close,fresh) ||
                                !verify_auction_scan(fresh,auction_scan,auction_mask) ||
                                (has_selection(auction_mask2) && !verify_auction_scan(fresh,auction_scan2,auction_mask2))))
            issue = "exit_setup_changed";
        else if (!can_finish_startup()) issue = ui.outcome == StartOutcome::stopped_before_arm
            ? "stop_after_recheck" : "clock_or_window_changed";
        if (issue) {
            audit.write("startup_blocked", {{"reason", "automatic_templates_or_session_changed"},
                {"market_filter", first.filter.market}, {"template_stage", "recheck"}, {"template_issue", issue},
                {"entry_route", first.entry_route.empty() ? "auto" : first.entry_route},
                {"template_source", selected.begin()->second.source}, {"detail", error}}, true);
            ui.out << "The automatic templates or run conditions changed before arming. No order is armed.\n";
            if (!error.empty()) ui.out << error << "\nUse Check route to inspect the selected entry method without arming.\n";
            return 2;
        }
    }
    // Keep the board running until startup checks pass. The synchronous
    // handoff can take time, so check the stop and ET guards on both sides.
    if (ui.take_feed && (!can_finish_startup() || !ui.take_feed() || !can_finish_startup())) {
        audit.write("arm_blocked", {{"reason", "feed_handoff_interrupted"}}, true);
        ui.out << "Feed handoff interrupted. Check the clock, window and stop status. Not armed.\n";
        return 2;
    }
    imbalance_udp::UdpInput udp;
    if (!udp.open(port)) {
        ui.outcome = StartOutcome::feed_failed;
        audit.write("startup_blocked", {{"reason", "udp_bind_failed"}, {"port", std::to_string(port)}}, true);
        ui.out << "Cannot exclusively bind the local feed port.\n";
        return 2;
    }
    if constexpr (kAutomaticTemplates) {
        std::string identity_error;
        const auto request = [&](const std::string& target) -> order_acceptance::Reply {
            if (!audit.good() || stopped(marker, ui.stop) || !first_window_available()) return {};
            live_session::VerifiedGateway gateway(gateway_trace(audit, "feed_setup"));
            if (!gateway.open(binding, identity_error) || !audit.good() || stopped(marker, ui.stop) ||
                !first_window_available()) return {};
            return gateway(target);
        };
        error.clear();
        const bool configured = configure_feed(requested_markets_for_run(plans), udp.port(), request, error);
        if (!can_finish_startup()) {
            audit.write("arm_blocked", {{"reason", "clock_window_or_stop_changed"},
                {"stage", "feed_setup"}, {"feed_configured", configured ? "true" : "false"}}, true);
            ui.out << "Clock, window or stop status changed during feed setup. Not armed.\n";
            return 2;
        }
        if (!configured) {
            ui.outcome = StartOutcome::feed_failed;
            audit.write("startup_blocked", {{"reason", "automatic_feed_unavailable"}, {"detail", error},
                {"identity_error", identity_error}, {"port", std::to_string(udp.port())}}, true);
            ui.out << "Automatic IMBALANCE feed setup failed. No order is armed. "
                   << (identity_error.empty() ? error : identity_error) << '\n';
            return 2;
        }
        ui.out << "IMBALANCE feed configured on UDP port " << udp.port() << ".\n";
    }
    const bool window_ok = first_window_available();
    if (!window_ok || stopped(marker,ui.stop)) {
        ui.outcome = window_ok ? StartOutcome::stopped_before_arm : StartOutcome::clock_or_window;
        audit.write("arm_blocked", {{"reason","clock_window_or_stop_changed"}},true);
        ui.out << "Clock, window or stop status changed. Not armed.\n";
        return 2;
    }
    if (!audit.write("armed", {{"mode", "live"}, {"source", "local_imbalance_udp"},
            {"feed_port", std::to_string(udp.port())}}, true)) return 2;
    ui.outcome = StartOutcome::armed;
    ui.out << "AUTO LIVE ARMED. Waiting for the trading window and usable feed.\n" << std::flush;
    return run(plans, binding, ledger, udp, marker, day, audit, ui, clock_guard, measure_clock);
}

template<class Query>
int capture_exit_replies(const std::string& user, trade_audit::Log& audit, auto_live_runtime::Interaction& ui,
                         Query query) {
    bool captured = true;
    for (const auto* endpoint : {"GetTransactions", "GetOpenPositions"}) {
        if (ui.stop) return 1;
        const auto reply = query("/" + std::string(endpoint) + "?user=" + order_acceptance::encode(user));
        if (!audit.write("exit_read_only_reply", {{"endpoint", endpoint}, {"http_status", std::to_string(reply.status)},
                {"framed", reply.framed ? "true" : "false"}, {"body", reply.body}}, true)) return 2;
        captured = captured && reply.framed && reply.status == 200 && !reply.body.empty();
    }
    if (ui.stop) return 1;
    ui.out << (captured ? "PPro8 replies saved locally. This did not enable or send orders.\n"
                        : "One or more PPro8 replies were unavailable. Check the local diagnostics log.\n");
    return captured ? 0 : 2;
}

template<class Run>
int with_audit(auto_live_runtime::Interaction& ui, Run action, const char* mode = "live") {
    trade_audit::Log audit;
    if (!audit.open_beside_executable() || !audit.write("run_started", {{"schema", "auto_live_v2"},
            {"mode", mode}, {"release", "2.13.4-dev-R64-20261228"}, {"pid",std::to_string(GetCurrentProcessId())},
            {"build", __DATE__ " " __TIME__}}, true)) {
        ui.out << "Cannot create or flush the trade audit under logs. No new order can be sent.\n" << std::flush;
        return 2;
    }
    ui.log_path(audit.path());
    int result = 2;
    try {
        result = action(audit);
    } catch (const std::exception& error) {
        audit.write("run_error", {{"detail", error.what()}}, true);
        ui.out << "Automatic runner failed. Check the audit file and PPro8.\n";
    } catch (...) {
        audit.write("run_error", {{"detail", "unhandled_exception"}}, true);
        ui.out << "Automatic runner failed. Check the audit file and PPro8.\n";
    }
    if (!audit.write("run_ended", {{"exit_code", std::to_string(result)}}, true)) {
        ui.out << "Trade audit write failed. Check PPro8 and the live ledger.\n" << std::flush;
        return 2;
    }
    ui.out << std::flush;
    return result;
}

#ifndef IMBALANCE_AUTO_GUI
int guided_setup(trade_audit::Log& audit, auto_live_runtime::Interaction& ui) {
    if (!interactive_console() || !SetConsoleCtrlHandler(stop_handler, TRUE)) {
        audit.write("startup_blocked", {{"reason", "interactive_console_required"}}, true);
        std::cerr << "Guided setup requires an interactive Windows console. No order sent.\n";
        return 2;
    }
    if (!audit.write("setup_started", {{"mode", "guided_console"}})) return 2;
    const auto executable_dir = audit.path().parent_path().parent_path();
    const auto settings = executable_dir / L"preview_settings.ini";
    std::wcout << L"Imbalance Auto Live - guided setup\n"
                  L"No orders can be sent until you explicitly ARM LIVE. Enter Q to quit any prompt.\n";
    std::error_code ec;
    if (!std::filesystem::is_regular_file(settings, ec)) {
        std::wcout << L"Default strategy file not found. Use Save settings in ImbalanceNextLive.exe, "
                      L"or enter the path to another saved strategy.\n";
    }
    const auto prompt = [](const std::wstring& title, std::wstring& value) {
        std::wcout << title << L": " << std::flush;
        return !stopping && read_console_line(value) && value != L"q" && value != L"Q" && !stopping;
    };
    std::vector<std::wstring> tokens;
    if (!auto_live_setup::collect(settings, prompt, tokens)) {
        audit.write("setup_cancelled_or_invalid", {}, true);
        std::cout << "Setup did not complete. No order sent.\n";
        return 1;
    }
    std::vector<wchar_t*> arguments;
    for (auto& token : tokens) arguments.push_back(token.data());
    return execute(static_cast<int>(arguments.size()), arguments.data(), audit, ui);
}

void pause_guided_exit(bool guided) {
    if (!guided || !interactive_console() || stopping) return;
    std::wcout << L"Press Enter to close this window." << std::flush;
    std::wstring ignored;
    read_console_line(ignored);
}
#endif
} // namespace

int auto_live_runtime::clock_start_limit_ms() { return kClockStartLimitMs; }

auto_live_runtime::ClockReading auto_live_runtime::check_clock(const std::atomic_bool& stop) {
    ClockGuard guard;
    ClockSamples samples;
    if (!samples.collect(guard,stop,measure_clock,false)) return {};
    return clock_reading(guard,guard.start_margin() && guard.stable());
}

int auto_live_runtime::start(std::vector<std::wstring> arguments, Interaction& ui) {
    ui.outcome = StartOutcome::blocked;
    ui.blocker.clear();
    std::vector<wchar_t*> argv;
    for (auto& argument : arguments) argv.push_back(argument.data());
    return with_audit(ui, [&](trade_audit::Log& audit) {
        return execute(static_cast<int>(argv.size()), argv.data(), audit, ui);
    });
}

// A local report is advisory only. Never reuse its result when arming a plan.
int auto_live_runtime::check_entry_route(const std::filesystem::path& dir, const std::string& selection,
                                         const std::string& input, Interaction& ui) {
    std::set<PairKey> checks;
    const auto append=[&](const std::string& markets,const std::string& routes,const std::string& type) {
        if (type!="DAY" && type!="IOC") return false;
        Choices by_venue;
        if (!parse_choices(markets,routes,by_venue,true)) return false;
        for (const auto& item:by_venue) checks.emplace(item.first,type,item.second);
        return true;
    };
    for (const auto& row:ui.windows)
        if (!append(row.market,row.route,row.method)) return 2;
    if (ui.windows.empty()) {
        for (const auto& type:{ui.open_entry,ui.close_entry})
            if (!type.empty() && !append(selection,input,type)) return 2;
        if (checks.empty() && !append(selection,input,"DAY")) return 2;
    }
    return with_audit(ui, [&](trade_audit::Log& audit) {
        int result=0;
        for (const auto& [market,type,route]:checks) {
            if (ui.stop) return 1;
            ui.out << "Template market: " << market << "\nEntry method: Limit " << type << '\n';
            std::string source,issue,buy,sell;
            bool blocked=false;
            {
                ui.out<<"Entry route: "<<route_label(route)<<'\n'<<std::flush;
                std::string report;
                DWORD code=2;
                const bool completed=ppro_template_provider::check_entry(dir,market,route,ui.stop,report,code,type);
                if (ui.stop) return 1;
                const auto match=market+" PAIR FOUND - "+route+" Limit "+type+" Buy=1 Sell->Short=1 source=";
                const auto* spec=auto_live::entry_route(route,type);
                if (completed && code==0 && spec) {
                    const auto line=market::trim(report);
                    for (const auto* origin:{"configured_","preset_"}) {
                        const auto label=std::string(origin)+(type=="DAY"?"day":"ioc");
                        if (line==match+label) source=label;
                    }
                    buy=spec->buy;
                    sell=spec->short_sell;
                }
                blocked=completed && code==3;
                if (source.empty()) {
                    issue=blocked?"route_not_matched":"probe_failed";
                    ui.out<<(blocked?"No matching limit pair. Check route, method and reference side.\n":
                                      "Cannot verify the PPro8 profile or catalog. No order is armed.\n");
                }
            }
            if (!source.empty()) {
                ui.out<<route_source(source)<<"\nBuy: "<<buy<<"\nShort entry: "<<sell<<'\n'
                      <<"Buy and Sell->Short matched. Permissions not verified. Not armed.\n";
            }
            if (!audit.write("entry_route_check", {{"market_filter",market},{"entry_route",route},
                        {"entry_type",type},{"entry_auction_class",""},{"template_issue",issue},
                    {"blocked_market",blocked?market:""},{"template_source",source},
                    {"result",!source.empty()?"matched":blocked?"blocked":"error"}},true)) {
                ui.out<<"Trade audit write failed. Check PPro8 and the live ledger.\n";
                return 2;
            }
            if (source.empty()) result=!blocked || result==2 ? 2 : 3;
        }
        return result;
    }, "entry_check");
}

int auto_live_runtime::capture_exit_evidence(Interaction& ui) {
    return with_audit(ui, [&](trade_audit::Log& audit) {
        if (ui.stop) return 1;
        WSADATA version{};
        if (WSAStartup(MAKEWORD(2, 2), &version) != 0) {
            ui.out << "Cannot initialize the local PPro8 connection.\n";
            return 2;
        }
        const struct Cleanup { ~Cleanup() { WSACleanup(); } } cleanup;
        const auto local = local_ppro::discover();
        if (local.status != local_ppro::Status::found) {
            ui.out << local_ppro::describe(local) << '\n';
            return 2;
        }
        live_order::Identity binding;
        std::string error;
        {
            live_order::Connection probe;
            if (!local_ppro::identify(probe, local.endpoint, binding, false, error)) {
                ui.out << error << '\n';
                return 2;
            }
        }
        return capture_exit_replies(binding.user, audit, ui, [&](const std::string& path) {
            live_order::Connection connection;
            live_order::Identity current;
            if (!local_ppro::identify(connection, local.endpoint, current, true, error)) {
                ui.out << error << '\n';
                return order_acceptance::Reply{};
            }
            if (ui.stop || current.user != binding.user || current.environment != binding.environment ||
                connection.ppro_owner() != local.endpoint.pid) return order_acceptance::Reply{};
            return connection.get(path);
        });
    }, "read_only_exit_diagnostics");
}

#ifndef IMBALANCE_AUTO_GUI
int wmain(int argc, wchar_t** argv) {
    if (argc == 2 && std::wstring(argv[1]) == L"--help") { usage(); return 0; }
    const bool guided = argc == 1;
    auto_live_runtime::Interaction ui{stopping, std::cout,
        [](const std::string& summary, const std::string& expected) {
            std::cout << summary << "\nType " << expected << ": " << std::flush;
            std::string answer;
            return read_confirmation(answer) && answer == expected;
        },
        [](const std::filesystem::path& path) {
            std::wcout << L"Trade audit: " << path.wstring() << L'\n' << std::flush;
        }};
    const int result = with_audit(ui, [&](trade_audit::Log& audit) {
        if (guided) return guided_setup(audit, ui);
        if (!interactive_console() || !SetConsoleCtrlHandler(stop_handler, TRUE)) {
            audit.write("startup_blocked", {{"reason", "interactive_console_required"}}, true);
            ui.out << "An interactive Windows console is required.\n";
            return 2;
        }
        return execute(argc, argv, audit, ui);
    });
    pause_guided_exit(guided);
    return result;
}
#endif
