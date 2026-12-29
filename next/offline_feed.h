#pragma once

#include "market.h"
#include <windows.h>
#include <map>

namespace offline_feed {

inline bool parse_lines(const std::string& content, std::map<std::string, market::Row>& rows,
                        std::string& error, bool require_unique_symbols = false,
                        market::ParseMode mode = market::ParseMode::standard) {
    if (content.empty() || content.size() > 16 * 1024 * 1024) {
        error = "Offline feed file is empty or exceeds 16 MiB";
        return false;
    }
    std::map<std::string, market::Row> candidate;
    size_t start = content.size() >= 3 &&
        static_cast<unsigned char>(content[0]) == 0xEF &&
        static_cast<unsigned char>(content[1]) == 0xBB &&
        static_cast<unsigned char>(content[2]) == 0xBF ? 3 : 0;
    while (start < content.size()) {
        const size_t end = content.find('\n', start);
        const std::string line = market::trim(content.substr(start, end == std::string::npos
            ? std::string::npos : end - start));
        if (!line.empty()) {
            market::Row row;
            if (!market::parse(line, row, error, mode)) {
                error = "Invalid offline feed line: " + error;
                return false;
            }
            const bool present = candidate.count(row.symbol) != 0;
            if (require_unique_symbols && present) {
                error = "Duplicate snapshot symbol: " + row.symbol;
                return false;
            }
            if (candidate.size() >= 100000 && !present) {
                error = "Offline feed exceeds 100000 symbols";
                return false;
            }
            candidate[row.symbol] = std::move(row);
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    if (candidate.empty()) { error = "Offline feed has no valid rows"; return false; }
    rows = std::move(candidate);
    error.clear();
    return true;
}

inline bool load(const std::wstring& path, std::map<std::string, market::Row>& rows,
                 std::string& error, bool require_unique_symbols = false,
                 market::ParseMode mode = market::ParseMode::standard) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = "Cannot open offline feed: " + std::to_string(GetLastError());
        return false;
    }
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 || size.QuadPart > 16 * 1024 * 1024) {
        error = "Invalid offline feed file size";
        CloseHandle(file);
        return false;
    }
    std::string content(static_cast<size_t>(size.QuadPart), '\0');
    DWORD total = 0;
    while (total < content.size()) {
        DWORD read = 0;
        if (!ReadFile(file, &content[total], static_cast<DWORD>(content.size() - total), &read,
                      nullptr) || read == 0) {
            error = "Cannot read complete offline feed: " + std::to_string(GetLastError());
            CloseHandle(file);
            return false;
        }
        total += read;
    }
    if (!CloseHandle(file)) {
        error = "Cannot close offline feed: " + std::to_string(GetLastError());
        return false;
    }
    return parse_lines(content, rows, error, require_unique_symbols, mode);
}

} // namespace offline_feed
