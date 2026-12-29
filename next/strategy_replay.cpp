#include "mock_rehearsal.h"
#include "offline_feed.h"
#include <filesystem>
#include <iomanip>
#include <iostream>

namespace {
void usage() {
    std::cout << "ImbalanceStrategyReplay - OFFLINE ONLY; NEVER SENDS ORDERS\n"
        "  ImbalanceStrategyReplay.exe <candidate_snapshot.txt> <UTC cutoff> <open|close>\n"
        "                              [--reference <file>] [--settings <preview_settings.ini>]\n"
        "                              [--mock-ledger <new directory> --window-et HH:MM-HH:MM\n"
        "                               --max-shares N --max-notional N [--mock-scenario open|partial|lost-lookup]]\n"
        "Mock ledger replay uses the bundled 2026 Nasdaq/NYSE core calendar; other years are blocked.\n"
        "Mock limits: shares per order and gross attempted notional in whole dollars. No real account.\n"
        "UTC cutoff: YYYY-MM-DDThh:mm:ss.fffZ. Without an independent reference, preview only.\n";
}

void print_arrivals(const char* source, const strategy_replay::ArrivalIssues& issues) {
    std::cout << source << " capture times: missing/invalid=" << issues.missing_or_invalid <<
        ", future=" << issues.future << ", stale=" << issues.stale << '\n';
}

std::string ascii(const wchar_t* value) {
    std::string result;
    for (; *value; ++value) {
        if (*value < 32 || *value > 126) return {};
        result += static_cast<char>(*value);
    }
    return result;
}
int replay_main(int argc, wchar_t** argv, decltype(&mock_rehearsal::run) run_mock) {
    if (argc == 2 && std::wstring(argv[1]) == L"--help") { usage(); return 0; }
    if (argc < 4 || argc % 2 != 0) { usage(); return 2; }
    const std::wstring mode = argv[3];
    if (mode != L"open" && mode != L"close") { usage(); return 2; }
    const auto as_of = ascii(argv[2]);
    std::wstring reference_path, settings_path, mock_path;
    std::wstring window, max_shares, notional, scenario_value;
    for (int i = 4; i < argc; i += 2) {
        const std::wstring key = argv[i];
        if (!*argv[i + 1]) { usage(); return 2; }
        if (key == L"--reference" && reference_path.empty()) reference_path = argv[i + 1];
        else if (key == L"--settings" && settings_path.empty()) settings_path = argv[i + 1];
        else if (key == L"--mock-ledger" && mock_path.empty()) mock_path = argv[i + 1];
        else if (key == L"--window-et" && window.empty()) window = argv[i + 1];
        else if (key == L"--max-shares" && max_shares.empty()) max_shares = argv[i + 1];
        else if (key == L"--max-notional" && notional.empty()) notional = argv[i + 1];
        else if (key == L"--mock-scenario" && scenario_value.empty()) scenario_value = argv[i + 1];
        else { usage(); return 2; }
    }
    mock_rehearsal::Limits limits;
    auto scenario = mock_rehearsal::Scenario::open;
    if (!mock_path.empty()) {
        if (!mock_rehearsal::parse_limits(ascii(window.c_str()), ascii(max_shares.c_str()), ascii(notional.c_str()), limits)) {
            std::cerr << "Mock ledger requires a valid Eastern window, max shares and max notional.\n";
            return 2;
        }
        if (scenario_value == L"partial") scenario = mock_rehearsal::Scenario::partial;
        else if (scenario_value == L"lost-lookup") scenario = mock_rehearsal::Scenario::lost_lookup;
        else if (!scenario_value.empty() && scenario_value != L"open") { usage(); return 2; }
    } else if (!window.empty() || !max_shares.empty() || !notional.empty() || !scenario_value.empty()) {
        usage();
        return 2;
    }
    feed_audit::Rows candidate, reference;
    preview_config::Config config;
    std::string error;
    // Normalize explicit NYSE-published AMEX imbalances as Live does; a bare
    // N identifier is not authority for an .AM listing.
    constexpr auto mode_for_feed=market::ParseMode::realtime;
    if (!offline_feed::load(argv[1], candidate, error, true,mode_for_feed)) { std::cerr << "Candidate: " << error << '\n'; return 2; }
    if (!reference_path.empty()) {
        if (!offline_feed::load(reference_path, reference, error, true,mode_for_feed)) { std::cerr << "Reference: " << error << '\n'; return 2; }
        std::error_code comparison_error;
        if (std::filesystem::equivalent(argv[1], reference_path, comparison_error) || comparison_error) {
            std::cerr << "Reference must be a different, independently collected file.\n";
            return 2;
        }
    }
    if (!settings_path.empty() && preview_config::load(settings_path, config, error) != preview_config::LoadResult::loaded) {
        std::cerr << "Cannot load the selected strategy: " << (error.empty() ? "settings not found" : error) << '\n';
        return 2;
    }
    simulation::Settings settings;
    strategy_replay::Report report;
    const auto session = mode == L"open" ? simulation::Session::opening : simulation::Session::closing;
    const auto result = strategy_replay::qualify(candidate, reference_path.empty() ? nullptr : &reference,
        as_of, session, config, settings, report, error);
    if (result == strategy_replay::Result::invalid) { std::cerr << error << '\n'; return 2; }

    std::cout << "OFFLINE ONLY / LIVE AUTHORIZATION DISABLED\n"
              << "Ranked candidates for strategy " << config.selected + 1 << ": " << report.ranked.size() << '\n';
    for (size_t i = 0; i < (std::min)(report.ranked.size(), size_t{20}); ++i) {
        const auto& row = report.ranked[i];
        std::cout << "  " << i + 1 << ". " << row.symbol << ' ' << row.side << " volume=" << row.size << '\n';
    }
    print_arrivals("Candidate", report.candidate_arrivals);
    if (report.parity) {
        print_arrivals("Reference", report.reference_arrivals);
        std::cout << "Comparison: missing=" << report.parity->missing.size() << ", extra=" << report.parity->extra.size()
                  << ", changed=" << report.parity->different.size() << ", ranking="
                  << (report.parity->reference_top == report.parity->candidate_top ? "equal" : "different") << '\n';
    }
    if (result == strategy_replay::Result::blocked) { std::cout << "BLOCKED: " << error << '\n'; return 1; }
    std::cout << "Matching captures do not prove live coverage, freshness or trading eligibility.\n";
    if (!mock_path.empty()) return run_mock(report.ranked, settings, session, as_of, limits, scenario, mock_path);

    simulation::Engine engine;
    if (!engine.run(report.ranked, config.strategies[config.selected].filter, session,
                    settings, config.selected, report.simulation, error)) {
        std::cerr << error << '\n';
        return 2;
    }
    std::cout << "Synthetic orders: accepted=" << report.simulation.accepted << ", rejected=" << report.simulation.rejected
              << ", invalid quote=" << report.simulation.invalid_quote << '\n';
    for (size_t i = 0; i < (std::min)(engine.orders().size(), size_t{20}); ++i) {
        const auto& order = engine.orders()[i];
        std::cout << "  " << order.symbol << ' ' << order.side << ' ' << order.shares << " @ " <<
            std::setprecision(10) << order.price << ' ' <<
            (order.status == simulation::Status::accepted ? "MOCK ACCEPTED" : "MOCK REJECTED") << '\n';
    }
    return 0;
}
} // namespace

#ifndef IMBALANCE_REPLAY_TEST_ENTRY
int wmain(int argc, wchar_t** argv) {
    return replay_main(argc, argv, mock_rehearsal::run);
}
#endif
