#pragma once

#include "market.h"
#include <windows.h>
#include <atomic>
#include <filesystem>
#include <set>
#include <sstream>
#include <string_view>

namespace symbol_blacklist {

using List = std::set<std::string, std::less<>>;
inline constexpr wchar_t kFileName[] = L"auto_live_blacklist.txt";
inline constexpr size_t kMaxText = 65535;

inline bool normalize_symbol(std::string& symbol) {
    for (char& ch : symbol)
        if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    return market::valid_symbol(symbol) &&
        symbol.find_first_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") != std::string::npos;
}

inline bool has_market(std::string_view symbol) {
    if (symbol.size() <= 3) return false;
    const auto suffix = symbol.substr(symbol.size() - 3);
    return suffix == ".NQ" || suffix == ".NY" || suffix == ".AM";
}

inline bool parse(const std::string& text, List& output) {
    if (text.size() > kMaxText) return false;
    constexpr char separators[] = ",; \t\r\n";
    List parsed;
    for (size_t start = text.find_first_not_of(separators); start != std::string::npos;) {
        const size_t end = text.find_first_of(separators, start);
        auto symbol = text.substr(start, end == std::string::npos ? end : end - start);
        if (!normalize_symbol(symbol)) return false;
        parsed.insert(std::move(symbol));
        if (end == std::string::npos) break;
        start = text.find_first_not_of(separators, end);
    }
    output = std::move(parsed);
    return true;
}

inline List qualified_entries(const List& symbols) {
    List result;
    for (const auto& symbol : symbols) {
        if (has_market(symbol)) {
            result.insert(symbol);
        } else {
            // Preserve the old bare-symbol rule when opening a saved list for editing.
            result.insert(symbol + ".NQ");
            result.insert(symbol + ".NY");
            result.insert(symbol + ".AM");
        }
    }
    return result;
}

inline bool parse_editor(const std::string& text, List& output, size_t& invalid_line) {
    invalid_line = 0;
    if (text.size() > kMaxText) return false;
    std::istringstream lines(text);
    List parsed;
    size_t number = 0;
    for (std::string line; std::getline(lines, line);) {
        ++number;
        auto symbol = market::trim(line);
        if (symbol.empty()) continue;
        if (!normalize_symbol(symbol) || !has_market(symbol) ||
            symbol.find_first_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") >= symbol.size() - 3) {
            invalid_line = number;
            return false;
        }
        parsed.insert(std::move(symbol));
    }
    output = std::move(parsed);
    return true;
}

inline std::string format(const List& symbols, std::string_view separator = " ") {
    std::string text;
    for (const auto& symbol : symbols) {
        if (!text.empty()) text += separator;
        text += symbol;
    }
    return text;
}

inline bool blocks(const List& symbols, std::string_view symbol) {
    if (symbols.empty()) return false;
    if (symbols.find(symbol) != symbols.end()) return true;
    return has_market(symbol) && symbols.find(symbol.substr(0, symbol.size() - 3)) != symbols.end();
}

// Hold the exact saved list open without write/delete sharing for the entire run.
// Opening a missing list creates the empty file so it cannot be added mid-run either.
class LockedList {
public:
    LockedList() = default;
    LockedList(const LockedList&) = delete;
    LockedList& operator=(const LockedList&) = delete;
    ~LockedList() { if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_); }

    bool open(const std::filesystem::path& path, bool for_run) {
        file_ = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                            for_run ? OPEN_ALWAYS : OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file_ == INVALID_HANDLE_VALUE) return !for_run && GetLastError() == ERROR_FILE_NOT_FOUND;
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(file_, &size) || size.QuadPart < 0 ||
            size.QuadPart > static_cast<LONGLONG>(kMaxText)) return false;
        std::string text(static_cast<size_t>(size.QuadPart), '\0');
        DWORD read = 0;
        return (text.empty() || (ReadFile(file_, text.data(), static_cast<DWORD>(text.size()), &read, nullptr) &&
                                 read == text.size())) && parse(text, symbols);
    }

    List symbols;
private:
    HANDLE file_ = INVALID_HANDLE_VALUE;
};

inline bool save(const std::filesystem::path& path, const List& symbols) {
    const auto text = format(symbols, "\r\n");
    if (text.size() > kMaxText) return false;
    static std::atomic<unsigned> sequence{0};
    const auto temp = path.wstring() + L".tmp." + std::to_wstring(GetCurrentProcessId()) +
                      L"." + std::to_wstring(sequence.fetch_add(1));
    const HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const bool complete = WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) &&
                          written == text.size() && FlushFileBuffers(file);
    const bool closed = CloseHandle(file) != FALSE;
    const bool replaced = complete && closed &&
        MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!replaced) DeleteFileW(temp.c_str());
    return replaced;
}

} // namespace symbol_blacklist
