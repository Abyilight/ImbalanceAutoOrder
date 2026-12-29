#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace auto_live_setup {

// Keep arguments as tokens, not a command line. Template names and file paths
// with spaces must reach exactly the same validator used by scripted launches.
template<class Prompt>
bool collect(const std::filesystem::path& settings, Prompt prompt, std::vector<std::wstring>& args) {
    args = {L"ImbalanceAutoLive.exe"};
    std::wstring auction;
    if (!prompt(L"Auction (open/close)", auction) || (auction != L"open" && auction != L"close")) return false;
    args.push_back(auction);

    std::wstring file;
    if (!prompt(L"Saved strategy file [" + settings.wstring() + L"] (Enter uses this path)", file)) return false;
    if (file.size() >= 2 && file.front() == L'"' && file.back() == L'"') file = file.substr(1, file.size() - 2);
    args.push_back(L"--settings");
    args.push_back(file.empty() ? settings.wstring() : file);

    const struct { const wchar_t* option; const wchar_t* question; } fields[] = {
        {L"--udp", L"Existing PProAPI IMBALANCE UDP port (not the HTTP API port)"},
        {L"--window-et", L"Eastern trading window (HH:MM:SS-HH:MM:SS)"},
        {L"--buy-template", L"Exact buy order name from PPro8 Keyboard Setup"},
        {L"--sell-template", L"Exact short entry order name from PPro8 Keyboard Setup"},
        {L"--max-shares", L"Maximum shares per order"},
        {L"--max-notional", L"Maximum total gross notional for this run (USD, up to eight decimals)"}
    };
    for (const auto& field : fields) {
        std::wstring value;
        if (!prompt(field.question, value) || value.empty()) return false;
        args.push_back(field.option);
        args.push_back(std::move(value));
    }
    return true;
}

} // namespace auto_live_setup
