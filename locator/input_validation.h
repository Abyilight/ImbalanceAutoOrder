#pragma once

#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <string>

static bool positive_shares(const std::string& text, int& value) {
    if (text.empty()) return false;
    for (char c : text) if (c < '0' || c > '9') return false;
    errno = 0;
    char* end = nullptr;
    long parsed = strtol(text.c_str(), &end, 10);
    if (errno == ERANGE || *end != '\0' || parsed <= 0 || parsed > INT_MAX) return false;
    value = static_cast<int>(parsed);
    return true;
}

static bool nonnegative_number(const std::string& text) {
    if (text.empty()) return false;
    for (char c : text)
        if ((c < '0' || c > '9') && c != '.') return false;
    errno = 0;
    char* end = nullptr;
    double value = strtod(text.c_str(), &end);
    return end != text.c_str() && *end == '\0' && errno != ERANGE &&
           std::isfinite(value) && value >= 0;
}

static bool valid_et_time(const std::string& text, int& minutes) {
    if (text.size() != 5 && text.size() != 8) return false;
    if (text[2] != ':' || (text.size() == 8 && text.substr(5) != ":00")) return false;
    for (int i : {0, 1, 3, 4}) if (text[i] < '0' || text[i] > '9') return false;
    int hour = (text[0] - '0') * 10 + text[1] - '0';
    int minute = (text[3] - '0') * 10 + text[4] - '0';
    if (hour >= 24 || minute >= 60) return false;
    minutes = hour * 60 + minute;
    return true;
}
