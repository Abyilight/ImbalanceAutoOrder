#pragma once

#include "simulation.h"
#include <windows.h>
#include <array>
#include <atomic>
#include <iomanip>
#include <sstream>

namespace preview_config {

struct Strategy {
    market::Filter filter;
    std::array<std::string, 8> bounds{};
    std::string shares = "100";
    std::string pct = "0";
    std::string absolute = "0";
    int route = 0;
};

struct Config {
    std::vector<Strategy> strategies{Strategy{}};
    size_t selected = 0;
    long long opening_cap = 5;
    long long closing_cap = 5;
};

enum class LoadResult { loaded, missing, error };

inline bool prepare(Config& config, std::string& error) {
    if (config.strategies.empty() || config.strategies.size() > 64 ||
        config.selected >= config.strategies.size()) {
        error = "Invalid strategy count or selection";
        return false;
    }
    for (Strategy& strategy : config.strategies) {
        market::Filter& filter = strategy.filter;
        const int sort = static_cast<int>(filter.sort);
        size_t invalid_line = 0;
        if (!market::normalize_symbol_filter(filter.symbol, filter.symbol, invalid_line) ||
            (filter.side != "" && filter.side != "B" && filter.side != "S" && filter.side != "N") ||
            !market::selection_mask(filter.market) ||
            sort < 0 || sort > 6 || filter.top_n < 1 || filter.top_n > 100000) {
            error = "Invalid strategy filter";
            return false;
        }
        market::Range* ranges[] = {&filter.size, &filter.auction, &filter.continuous, &filter.paired};
        for (size_t i = 0; i < 4; ++i) {
            *ranges[i] = {};
            for (size_t j = 0; j < 2; ++j) {
                const std::string& input = strategy.bounds[i * 2 + j];
                if (input.empty()) continue;
                double value = 0;
                if (!market::number(input, value)) { error = "Invalid filter range"; return false; }
                if (j == 0) ranges[i]->min = value;
                else ranges[i]->max = value;
            }
            if (ranges[i]->min && ranges[i]->max && *ranges[i]->min > *ranges[i]->max) {
                error = "Filter minimum exceeds maximum";
                return false;
            }
        }
        simulation::Settings settings;
        settings.opening_cap = config.opening_cap;
        settings.closing_cap = config.closing_cap;
        settings.route = strategy.route;
        if (!market::integer(strategy.shares, settings.shares) ||
            !market::number(strategy.pct, settings.cushion_pct) ||
            !market::number(strategy.absolute, settings.cushion_abs) ||
            !simulation::valid_settings(settings, error)) {
            if (error.empty()) error = "Invalid simulation settings";
            return false;
        }
    }
    error.clear();
    return true;
}

inline std::string encode(const Config& config) {
    std::ostringstream out;
    out << "IMBALANCE_PREVIEW_SETTINGS 1\n" << config.strategies.size() << ' '
        << config.selected << ' ' << config.opening_cap << ' ' << config.closing_cap << '\n';
    for (const Strategy& strategy : config.strategies) {
        const market::Filter& filter = strategy.filter;
        out << std::quoted(filter.symbol) << ' ' << std::quoted(filter.side) << ' '
            << std::quoted(filter.market) << ' ' << static_cast<int>(filter.sort) << ' '
            << (filter.descending ? 1 : 0) << ' ' << filter.top_n << '\n';
        for (const std::string& bound : strategy.bounds) out << std::quoted(bound) << ' ';
        out << '\n' << std::quoted(strategy.shares) << ' ' << std::quoted(strategy.pct) << ' '
            << std::quoted(strategy.absolute) << ' ' << strategy.route << '\n';
    }
    return out.str();
}

inline bool decode(const std::string& text, Config& output, std::string& error) {
    std::istringstream in(text);
    std::string magic;
    int version = 0;
    size_t count = 0;
    Config candidate;
    if (!(in >> magic >> version >> count >> candidate.selected >> candidate.opening_cap >>
          candidate.closing_cap) || magic != "IMBALANCE_PREVIEW_SETTINGS" || version != 1 ||
        count < 1 || count > 64) {
        error = "Invalid preview settings header";
        return false;
    }
    candidate.strategies.clear();
    candidate.strategies.resize(count);
    for (Strategy& strategy : candidate.strategies) {
        int sort = 0, descending = 0;
        market::Filter& filter = strategy.filter;
        if (!(in >> std::quoted(filter.symbol) >> std::quoted(filter.side) >>
              std::quoted(filter.market) >> sort >> descending >> filter.top_n) ||
            sort < 0 || sort > 6 || (descending != 0 && descending != 1)) {
            error = "Invalid preview strategy header";
            return false;
        }
        filter.sort = static_cast<market::Sort>(sort);
        filter.descending = descending == 1;
        for (std::string& bound : strategy.bounds) {
            if (!(in >> std::quoted(bound))) { error = "Incomplete filter ranges"; return false; }
        }
        if (!(in >> std::quoted(strategy.shares) >> std::quoted(strategy.pct) >>
              std::quoted(strategy.absolute) >> strategy.route)) {
            error = "Incomplete simulation settings";
            return false;
        }
    }
    in >> std::ws;
    if (!in.eof()) { error = "Unexpected trailing settings data"; return false; }
    if (!prepare(candidate, error)) return false;
    output = std::move(candidate);
    return true;
}

inline LoadResult load(const std::wstring& path, Config& output, std::string& error) {
    error.clear();
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const DWORD code = GetLastError();
        if (code == ERROR_FILE_NOT_FOUND) return LoadResult::missing;
        error = "Cannot open preview settings: " + std::to_string(code);
        return LoadResult::error;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 || size.QuadPart > 1024 * 1024) {
        error = "Invalid preview settings size";
        CloseHandle(file);
        return LoadResult::error;
    }
    std::string text(static_cast<size_t>(size.QuadPart), '\0');
    DWORD total = 0;
    while (total < text.size()) {
        DWORD read = 0;
        if (!ReadFile(file, &text[total], static_cast<DWORD>(text.size() - total), &read, nullptr) ||
            read == 0) {
            error = "Cannot read complete preview settings: " + std::to_string(GetLastError());
            CloseHandle(file);
            return LoadResult::error;
        }
        total += read;
    }
    if (!CloseHandle(file)) {
        error = "Cannot close preview settings: " + std::to_string(GetLastError());
        return LoadResult::error;
    }
    return decode(text, output, error) ? LoadResult::loaded : LoadResult::error;
}

inline bool save(const std::wstring& path, const Config& input, std::string& error) {
    Config checked = input;
    if (!prepare(checked, error)) return false;
    const std::string text = encode(checked);
    static std::atomic<unsigned> sequence{0};
    const std::wstring temp = path + L".tmp." + std::to_wstring(GetCurrentProcessId()) +
                              L"." + std::to_wstring(sequence.fetch_add(1));
    HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = "Cannot create temporary settings: " + std::to_string(GetLastError());
        return false;
    }
    DWORD total = 0;
    while (total < text.size()) {
        DWORD written = 0;
        if (!WriteFile(file, text.data() + total, static_cast<DWORD>(text.size() - total),
                       &written, nullptr) || written == 0) {
            error = "Cannot write preview settings: " + std::to_string(GetLastError());
            break;
        }
        total += written;
    }
    if (error.empty() && !FlushFileBuffers(file))
        error = "Cannot flush preview settings: " + std::to_string(GetLastError());
    if (!CloseHandle(file) && error.empty())
        error = "Cannot close preview settings: " + std::to_string(GetLastError());
    if (error.empty() && !MoveFileExW(temp.c_str(), path.c_str(),
                                      MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        error = "Cannot replace preview settings: " + std::to_string(GetLastError());
    if (!error.empty()) {
        if (!DeleteFileW(temp.c_str()))
            error += "; temporary settings cleanup failed: " + std::to_string(GetLastError());
        return false;
    }
    return true;
}

} // namespace preview_config
