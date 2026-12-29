#pragma once

#include <cstdio>
#include <optional>
#include <string>
#include <string_view>

namespace auto_live_window {

constexpr int kSecondsPerMinute = 60;
constexpr int kSecondsPerDay = 24 * 60 * kSecondsPerMinute;

struct Window {
    int start_second = -1;
    int end_second = -1;

    bool valid() const { return start_second >= 0 && start_second < end_second && end_second < kSecondsPerDay; }
    bool contains(int second) const { return second >= start_second && second < end_second; }
};

inline void skip_spaces(std::wstring_view& input) {
    const auto first = input.find_first_not_of(L" \t\u00a0\u3000");
    input.remove_prefix(first == std::wstring_view::npos ? input.size() : first);
}

inline bool take_separator(std::wstring_view& input, std::wstring_view allowed) {
    skip_spaces(input);
    if (input.empty() || allowed.find(input.front()) == std::wstring_view::npos) return false;
    input.remove_prefix(1);
    return true;
}

inline int read_component(std::wstring_view& input) {
    skip_spaces(input);
    int value = -1;
    for (int i = 0; i < 2 && !input.empty(); ++i) {
        const wchar_t ch = input.front();
        int digit;
        if (ch >= L'0' && ch <= L'9') digit = ch - L'0';
        else if (ch >= L'\uff10' && ch <= L'\uff19') digit = ch - L'\uff10';
        else break;
        value = i == 0 ? digit : value * 10 + digit;
        input.remove_prefix(1);
    }
    return value;
}

inline int read_time(std::wstring_view& input) {
    constexpr std::wstring_view colon = L":\uff1a";
    const int hour = read_component(input);
    if (hour < 0 || hour >= 24 || !take_separator(input, colon)) return -1;
    const int minute = read_component(input);
    const int second = take_separator(input, colon) ? read_component(input) : 0;
    if (minute < 0 || minute >= 60 || second < 0 || second >= 60) return -1;
    return (hour * 60 + minute) * kSecondsPerMinute + second;
}

// Repair formatting only; never roll over, fill in missing minutes, or reorder endpoints.
inline std::optional<Window> parse(std::wstring_view input) {
    const int start = read_time(input);
    if (start < 0 || !take_separator(input, L"-~\u2013\u2014\u2212\u301c\uff0d\uff5e")) return std::nullopt;
    const Window window{start, read_time(input)};
    skip_spaces(input);
    if (!window.valid() || !input.empty()) return std::nullopt;
    return window;
}

inline std::string format_time(int second) {
    char text[9]{};
    sprintf_s(text, "%02d:%02d:%02d", second / 3600, second / kSecondsPerMinute % 60, second % 60);
    return text;
}

} // namespace auto_live_window
