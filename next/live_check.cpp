#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include "preview_config.h"
#include "feed_audit.h"
#include "imbalance_udp.h"

#include <fstream>
#include <filesystem>
#include <iostream>
#include <map>

#pragma comment(lib, "ws2_32.lib")

namespace {

constexpr size_t kMaxLine = 8192;
volatile LONG stopping = 0;

BOOL WINAPI stop_capture(DWORD event) {
    if (event != CTRL_C_EVENT && event != CTRL_BREAK_EVENT) return FALSE;
    InterlockedExchange(&stopping, 1);
    return TRUE;
}

std::string utc_now() {
    SYSTEMTIME utc{};
    GetSystemTime(&utc);
    char text[32];
    sprintf_s(text, "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ", utc.wYear, utc.wMonth,
              utc.wDay, utc.wHour, utc.wMinute, utc.wSecond, utc.wMilliseconds);
    return text;
}

std::wstring default_output() {
    wchar_t path[32768];
    const DWORD length = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    if (length == 0 || length >= std::size(path)) return {};
    std::string stamp = utc_now();
    stamp.erase(std::remove(stamp.begin(), stamp.end(), ':'), stamp.end());
    const std::wstring exe(path, length);
    const size_t slash = exe.find_last_of(L'\\');
    if (slash == std::wstring::npos) return {};
    return exe.substr(0, slash + 1) + L"live_check_" + std::wstring(stamp.begin(), stamp.end()) +
        L"_" + std::to_wstring(GetCurrentProcessId());
}

struct Options {
    bool udp = false;
    unsigned short port = 19112;
    unsigned seconds = 120;
    std::wstring log;
    std::wstring settings;
    std::wstring output;
};

bool parse_args(int argc, wchar_t** argv, Options& out) {
    bool source = false, duration = false;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::wstring key = argv[i];
        const std::wstring value = argv[i + 1];
        if (key == L"--udp" || key == L"--seconds") {
            if (value.empty() || value.size() > 5) return false;
            unsigned n = 0;
            for (const wchar_t ch : value) {
                if (ch < L'0' || ch > L'9') return false;
                n = n * 10 + static_cast<unsigned>(ch - L'0');
            }
            if (key == L"--udp") {
                if (source || (n != 0 && n < 1024) || n == 8080 || n > 65535) return false;
                source = out.udp = true;
                out.port = static_cast<unsigned short>(n);
            } else {
                if (duration || n < 1 || n > 1800) return false;
                duration = true;
                out.seconds = static_cast<unsigned>(n);
            }
        } else if (key == L"--follow" && !source && !value.empty()) {
            source = true;
            out.log = value;
        } else if (key == L"--settings" && out.settings.empty() && !value.empty()) {
            out.settings = value;
        } else if (key == L"--out" && out.output.empty() && !value.empty()) {
            out.output = value;
        } else return false;
    }
    return (argc % 2 == 1) && source;
}

void usage() {
    std::cout << "ImbalanceLiveCheck - LIVE MARKET DATA ONLY; ORDERS DISABLED\n"
                 "  No arguments: listen on local UDP 19112 for 120 seconds.\n"
                 "  ImbalanceLiveCheck.exe --udp 19112 --seconds 120\n"
                 "  ImbalanceLiveCheck.exe --follow <existing imbalance log> --seconds 120\n"
                 "  Optional: --settings <preview_settings.ini> --out <new folder>\n"
                 "Passive from an existing source. No HTTP requests or order functions.\n";
}

using imbalance_udp::UdpInput;

class LogInput {
public:
    ~LogInput() { if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_); }

    bool open(const std::wstring& path) {
        path_ = path;
        file_ = open_read();
        LARGE_INTEGER size{};
        if (file_ == INVALID_HANDLE_VALUE || GetFileType(file_) != FILE_TYPE_DISK ||
            !GetFileInformationByHandle(file_, &identity_) || !GetFileSizeEx(file_, &size)) return false;
        offset_ = size.QuadPart;
        if (offset_ != 0) {
            // Do not begin in the middle of a record already being written.
            LARGE_INTEGER last{};
            last.QuadPart = offset_ - 1;
            char byte = 0;
            DWORD read = 0;
            if (!SetFilePointerEx(file_, last, nullptr, FILE_BEGIN) ||
                !ReadFile(file_, &byte, 1, &read, nullptr) || read != 1) return false;
            skip_prefix = byte != '\n';
        }
        return SetFilePointerEx(file_, size, nullptr, FILE_BEGIN) != 0;
    }

    int receive(char (&buffer)[65536]) {
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(file_, &size) || size.QuadPart < offset_) return -1;
        const auto now = GetTickCount64();
        if (now - checked_ >= 1000) {
            const HANDLE current = open_read();
            if (current == INVALID_HANDLE_VALUE) return -1;
            BY_HANDLE_FILE_INFORMATION fresh{};
            const bool same = GetFileInformationByHandle(current, &fresh) &&
                fresh.dwVolumeSerialNumber == identity_.dwVolumeSerialNumber &&
                fresh.nFileIndexHigh == identity_.nFileIndexHigh && fresh.nFileIndexLow == identity_.nFileIndexLow;
            CloseHandle(current);
            if (!same) return -1;
            checked_ = now;
        }
        DWORD read = 0;
        if (!ReadFile(file_, buffer, sizeof(buffer), &read, nullptr)) return -1;
        offset_ += read;
        if (read == 0) Sleep(100);
        return static_cast<int>(read);
    }

    bool skip_prefix = false;

private:
    HANDLE open_read() const {
        return CreateFileW(path_.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    std::wstring path_;
    HANDLE file_ = INVALID_HANDLE_VALUE;
    BY_HANDLE_FILE_INFORMATION identity_{};
    long long offset_ = 0;
    ULONGLONG checked_ = 0;
};

std::string field(const std::string& text, const char* key) {
    size_t start = 0;
    const std::string name(key);
    while (start < text.size()) {
        const size_t comma = text.find(',', start);
        const auto part = text.substr(start, comma == std::string::npos ? comma : comma - start);
        const size_t equal = part.find('=');
        if (equal != std::string::npos && market::trim(part.substr(0, equal)) == name)
            return market::trim(part.substr(equal + 1));
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return {};
}

struct Sample {
    market::Row row;
    std::string most_recent_market_time;
    std::string snapshot_line;
    ULONGLONG arrival = 0;
};

std::string normalize(const std::string& source, const market::Row& row,
                      const std::string& received) {
    std::string line = "CaptureUtc=" + received + ",Symbol=" + row.symbol +
        ",Side=" + row.side + ",Volume=" + std::to_string(row.size) + ",Mmid=" + row.mmid;
    if (!row.market_time.empty()) line += ",MarketTime=" + row.market_time;
    if (!row.auction_type.empty()) line += ",Type=" + row.auction_type;
    if (!row.auction_status.empty()) line += ",Status=" + row.auction_status;
    if (row.auction) line += ",AuctionPrice=" + field(source, "AuctionPrice");
    if (row.continuous) line += ",ContinuousPrice=" + field(source, "ContinuousPrice");
    if (row.paired) line += ",PairedVolume=" + std::to_string(*row.paired);
    return line + '\n';
}

struct Capture {
    std::ofstream updates;
    std::map<std::string, Sample> latest;
    size_t bytes = 0;
    size_t accepted = 0;
    size_t rejected = 0;
    size_t view_only = 0;
    size_t no_market_time = 0;
    size_t backwards_time = 0;

    bool accept_line(std::string text, ULONGLONG tick, const std::string& utc) {
        if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);
        text = market::trim(text);
        if (text.empty()) return true;
        if (text.size() > kMaxLine || !std::all_of(text.begin(), text.end(), [](unsigned char ch) {
                return (ch >= 32 && ch <= 126) || ch == '\t';
            })) {
            ++rejected;
            return true;
        }
        market::Row row;
        std::string parse_error;
        if (!feed_audit::parse_update(text,row,parse_error)) {
            ++rejected;
            return true;
        }

        const bool has_valid_market_time = market::valid_market_time(row.market_time);
        if (!has_valid_market_time) ++no_market_time;
        const auto normalized = normalize(text, row, utc);
        const bool display_only=market::display_only_symbol(row.symbol);
        const auto found=latest.find(row.symbol);
        if (!display_only && latest.size()>=100000 && found==latest.end()) return false;
        if (accepted+view_only>=feed_audit::kMaxUpdates ||
            bytes+normalized.size()>feed_audit::kMaxUpdateBytes || !(updates<<normalized)) return false;
        bytes += normalized.size();
        // Keep view-only updates for comparison, never in the ranked snapshot.
        if (display_only) { ++view_only; return true; }
        ++accepted;
        auto& sample = latest[row.symbol];
        if (sample.row.mmid != row.mmid || sample.row.auction_type != row.auction_type)
            sample.most_recent_market_time.clear();
        if (has_valid_market_time) {
            if (row.market_time < sample.most_recent_market_time) ++backwards_time;
            else sample.most_recent_market_time = row.market_time;
        }
        sample.row = std::move(row);
        sample.arrival = tick;
        sample.snapshot_line = normalized;
        return true;
    }

    void report(std::ostream& output, const market::Filter& filter, ULONGLONG now) const {
        std::vector<market::Row> rows;
        rows.reserve(latest.size());
        size_t stale = 0, nasdaq = 0, nyse = 0, amex = 0;
        for (const auto& [symbol, sample] : latest) {
            rows.push_back(sample.row);
            if (now - sample.arrival > 5000) ++stale;
            if (sample.row.mmid == "Q") ++nasdaq;
            if (sample.row.mmid == "N") ++nyse;
            if (sample.row.mmid == "A") ++amex;
        }
        const auto selected = market::select(rows, filter);
        output << "Accepted records: " << accepted << "; rejected records: " << rejected << '\n'
               << "Additional view-only records in updates.txt: " << view_only << '\n'
               << "Symbols held: " << latest.size() << " (Q=" << nasdaq << ", N=" << nyse << ", A=" << amex << ", other="
               << latest.size() - nasdaq - nyse - amex << "); arrival older than 5s: " << stale << '\n'
               << "Missing/invalid MarketTime: " << no_market_time << "; backwards MarketTime: " << backwards_time << '\n'
               << "Selected: " << selected.size() << "; first " << (std::min)(size_t{10}, selected.size())
               << " (includes stale rows):\n";
        for (size_t i = 0; i < (std::min)(size_t{10}, selected.size()); ++i) {
            const auto& row = selected[i];
            output << "  " << row.symbol << ' ' << row.side << ' ' << row.size << " age="
                   << (now - latest.at(row.symbol).arrival) / 1000 << "s\n";
        }
        output << "FEED COVERAGE UNVERIFIED / NO ORDER REQUESTS\n" << std::flush;
    }
};

bool consume(Capture& capture, const char* data, int count, bool packet,
             std::string& pending, bool& skipping) {
    const auto tick = GetTickCount64();
    const auto utc = utc_now();
    for (int i = 0; i < count; ++i) {
        if (data[i] == '\n') {
            if (!skipping && !capture.accept_line(std::move(pending), tick, utc)) return false;
            pending.clear();
            skipping = false;
        } else if (!skipping) {
            if (pending.size() == kMaxLine) {
                ++capture.rejected;
                pending.clear();
                skipping = true;
            } else pending += data[i];
        }
    }
    if (packet) {
        if (!skipping && !capture.accept_line(std::move(pending), tick, utc)) return false;
        pending.clear();
        skipping = false;
    }
    return true;
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc == 2 && std::wstring(argv[1]) == L"--help") { usage(); return 0; }
    Options options;
    if (argc == 1) options.udp = true;
    else if (!parse_args(argc, argv, options)) { usage(); return 2; }
    preview_config::Config config;
    std::string error;
    if (!options.settings.empty() && preview_config::load(options.settings, config, error) !=
        preview_config::LoadResult::loaded) {
        std::cerr << "Cannot read the saved strategy: " << (error.empty() ? "settings file missing" : error) << '\n';
        return 2;
    }
    UdpInput udp;
    LogInput log;
    if (options.udp ? !udp.open(options.port) : !log.open(options.log)) {
        std::cerr << "Cannot open the passive source. Check the log path or choose an unused local UDP port.\n";
        return 2;
    }
    if (options.output.empty()) options.output = default_output();
    if (options.output.empty() || !CreateDirectoryW(options.output.c_str(), nullptr)) {
        std::cerr << "Cannot create a new capture folder. Existing folders are never overwritten.\n";
        return 2;
    }
    const std::filesystem::path output(options.output);
    Capture capture;
    capture.updates.open(output / L"updates.txt", std::ios::binary);
    if (!capture.updates || !SetConsoleCtrlHandler(stop_capture, TRUE)) {
        std::cerr << "Cannot create capture file or register the stop handler.\n";
        return 2;
    }
    if (options.udp) std::cout << "Listening on 127.0.0.1:" << udp.port() << " UDP\n";
    else std::cout << "Following new complete lines in the existing log\n";
    std::cout << "Capture seconds: " << options.seconds << " (Ctrl+C to finish early).\n"
              << "Waiting for data. FEED COVERAGE UNVERIFIED / NO ORDER REQUESTS\n" << std::flush;
    std::wcout << L"Capture folder: " << options.output << std::endl;
    const auto from = utc_now();
    const auto deadline = GetTickCount64() + options.seconds * 1000ULL;
    ULONGLONG next_report = GetTickCount64() + 5000;
    const char* stop_reason = "time elapsed";
    bool interrupted = false;
    std::string pending;
    bool skipping = log.skip_prefix;
    const auto& filter = config.strategies[config.selected].filter;
    while (!InterlockedCompareExchange(&stopping, 0, 0) && GetTickCount64() < deadline) {
        char buffer[65536];
        const int read = options.udp ? udp.receive(buffer) : log.receive(buffer);
        if (read < 0) { stop_reason = "source read failed, was truncated, or was replaced"; interrupted = true; break; }
        if (read && !consume(capture, buffer, read, options.udp, pending, skipping)) {
            stop_reason = "capture size/symbol limit or write failure";
            interrupted = true;
            break;
        }
        const auto now = GetTickCount64();
        if (now >= next_report) {
            capture.report(std::cout, filter, now);
            next_report = now + 5000;
        }
    }
    if (InterlockedCompareExchange(&stopping, 0, 0) && !interrupted) stop_reason = "operator stopped capture";
    const auto until = utc_now();
    const auto end_tick = GetTickCount64();
    if (!pending.empty()) ++capture.rejected;
    capture.updates.close();
    std::ofstream snapshot(output / L"candidate_snapshot.txt", std::ios::binary);
    for (const auto& entry : capture.latest) snapshot << entry.second.snapshot_line;
    snapshot.close();
    if (!capture.updates || !snapshot) {
        stop_reason = "capture file write or close failure";
        interrupted = true;
    }
    std::ofstream summary(output / L"summary.txt", std::ios::binary);
    summary << "Capture UTC start: " << from << "\nCapture UTC end: " << until
            << "\nSource: " << (options.udp ? "passive IPv4 loopback UDP" : "existing log, appended records only")
            << "\nStop reason: " << stop_reason << "\nCapture interrupted: " << (interrupted ? "yes" : "no") << '\n';
    capture.report(summary, filter, end_tick);
    summary.close();
    capture.report(std::cout, filter, end_tick);
    std::cout << "Stopped: " << stop_reason << '\n';
    if (!summary) { std::cerr << "Could not write summary.txt\n"; return 2; }
    if (interrupted) return 2;
    if (!capture.accepted) { std::cerr << "No usable data arrived; this run does not validate the feed.\n"; return 1; }
    return 0;
}
