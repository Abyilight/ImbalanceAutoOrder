#pragma once

#include <windows.h>
#include <atomic>
#include <charconv>
#include <filesystem>
#include <iomanip>
#include <initializer_list>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

namespace trade_audit {

inline std::string utc_now() {
    SYSTEMTIME now{};
    GetSystemTime(&now);
    char text[32];
    sprintf_s(text, "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ", now.wYear, now.wMonth,
              now.wDay, now.wHour, now.wMinute, now.wSecond, now.wMilliseconds);
    return text;
}

inline void quoted(std::string& out, std::string_view value) {
    constexpr char hex[] = "0123456789abcdef";
    out += '"';
    for (unsigned char ch : value) {
        if (ch < 32 || ch >= 127) {
            out += "\\u00";
            out += hex[ch >> 4];
            out += hex[ch & 15];
        } else {
            if (ch == '"' || ch == '\\') out += '\\';
            out += static_cast<char>(ch);
        }
    }
    out += '"';
}

inline std::string number(const std::optional<double>& value) {
    if (!value) return {};
    char text[64];
    const auto result = std::to_chars(text, text + sizeof(text), *value, std::chars_format::general, 17);
    if (result.ec == std::errc{}) return std::string(text, result.ptr);
    std::ostringstream buffer;
    buffer.imbue(std::locale::classic());
    buffer << std::setprecision(17) << *value;
    return buffer.str();
}

class Log {
public:
    Log() = default;
    ~Log() { if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_); }
    Log(const Log&) = delete;
    Log& operator=(const Log&) = delete;

    enum class Kind { trade, board };
    bool open_beside_executable(Kind kind = Kind::trade) {
        wchar_t image[32768];
        const DWORD count = GetModuleFileNameW(nullptr, image, static_cast<DWORD>(std::size(image)));
        if (!count || count >= std::size(image)) return false;
        return open(std::filesystem::path(std::wstring(image, count)).parent_path() / L"logs", kind);
    }

    bool open(const std::filesystem::path& directory, Kind kind = Kind::trade) {
        if (file_ != INVALID_HANDLE_VALUE || !good_) return false;
        std::error_code ec;
        std::filesystem::create_directory(directory, ec);
        if (ec) return false;
        auto stamp = utc_now();
        for (char& ch : stamp) if (ch == ':') ch = '-';
        const std::string stem = (kind == Kind::board ? "board_" : "auto_live_") + stamp;
        const auto suffix = "_" + std::to_string(GetCurrentProcessId()) + ".jsonl";
        // Consecutive route checks can start in the same millisecond. Never
        // truncate a previous audit or mask an error other than a name collision.
        for (int i=0; i<32; ++i) {
            path_ = directory / (stem + (i ? "-" + std::to_string(i) : "") + suffix);
            file_ = CreateFileW(path_.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file_ != INVALID_HANDLE_VALUE) return true;
            if (GetLastError() != ERROR_FILE_EXISTS) return false;
        }
        return false;
    }

    const std::filesystem::path& path() const { return path_; }
    bool good() const { return good_; }

    using Field = std::pair<const char*, std::string>;
    bool write(const char* event, std::initializer_list<Field> fields = {}, bool durable = false) {
        return append(event,fields,durable,false);
    }

    // Only the single feed producer may defer ordinary feed_update records
    // inside a closed publication gate. Every other event drains earlier
    // records under the same lock, including before any durable action.
    bool feed_update(std::initializer_list<Field> fields, bool grouped) {
        return append("feed_update",fields,false,grouped);
    }
    bool finish_feed() {
        std::lock_guard<std::mutex> lock(mutex_);
        return good_ && file_ != INVALID_HANDLE_VALUE && drain(false);
    }

private:
    bool append(const char* event, std::initializer_list<Field> fields, bool durable, bool grouped) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!good_ || file_ == INVALID_HANDLE_VALUE) return false;
        try {
            return append_locked(event,fields,durable,grouped);
        } catch (...) {
            // Never append to, or publish through, a partially formatted line.
            good_ = false;
            throw;
        }
    }
    bool append_locked(const char* event, std::initializer_list<Field> fields, bool durable, bool grouped) {
        auto& line = pending_;
        if (line.capacity() < 512) line.reserve(512);
        line += "{\"seq\":";
        line += std::to_string(++sequence_);
        line += ",\"utc\":";
        quoted(line, utc_now());
        line += ",\"event\":";
        quoted(line, event);
        for (const auto& field : fields) {
            line += ',';
            quoted(line, field.first);
            line += ':';
            quoted(line, field.second);
        }
        line += "}\n";
        if (grouped && line.size() < 64*1024) return true;
        return drain(durable);
    }
    bool drain(bool durable) {
        if (pending_.empty()) return true;
        DWORD count = 0;
        if (pending_.size() > MAXDWORD ||
            !WriteFile(file_, pending_.data(), static_cast<DWORD>(pending_.size()), &count, nullptr) ||
            count != pending_.size() || (durable && !FlushFileBuffers(file_))) {
            good_ = false;
            return false;
        }
        pending_.clear();
        return true;
    }

    std::string pending_;
    HANDLE file_ = INVALID_HANDLE_VALUE;
    std::filesystem::path path_;
    std::mutex mutex_;
    std::atomic_bool good_{true};
    unsigned long long sequence_ = 0;
};

} // namespace trade_audit
