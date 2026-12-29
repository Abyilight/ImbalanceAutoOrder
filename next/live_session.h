#pragma once

#include "local_ppro.h"
#include <optional>
#include <shlobj.h>
#include <filesystem>
#include <tlhelp32.h>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")

namespace live_session {

struct SessionBinding {
    local_ppro::Endpoint endpoint;
    std::string user;
    ULONGLONG process_start = 0;
};

inline ULONGLONG process_start(DWORD pid) {
    const HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid);
    if (!handle) return 0;
    FILETIME created{}, exited{}, kernel{}, user{};
    const bool valid = GetProcessTimes(handle, &created, &exited, &kernel, &user) &&
                       WaitForSingleObject(handle, 0) == WAIT_TIMEOUT;
    CloseHandle(handle);
    return valid ? (static_cast<ULONGLONG>(created.dwHighDateTime) << 32) | created.dwLowDateTime : 0;
}

inline bool discover_session(const std::string& expected_user, SessionBinding& binding, std::string& error,
                             live_order::WireObserver observer = {}) {
    const auto local = local_ppro::discover();
    if (local.status != local_ppro::Status::found) { error = local_ppro::describe(local); return false; }
    const auto started = process_start(local.endpoint.pid);
    if (!started) { error = "Cannot verify the local PProAPI process start"; return false; }
    live_order::Connection probe(std::move(observer));
    live_order::Identity identity;
    if (!local_ppro::identify(probe, local.endpoint, identity, false, error)) return false;
    if (process_start(local.endpoint.pid) != started) { error = "Local PProAPI restarted during identification"; return false; }
    if (identity.environment != "Live") {
        error = "Local PPro8 is logged into " + identity.environment + ". Live orders are locked.";
        return false;
    }
    if (!expected_user.empty() && identity.user != expected_user) {
        error = "Local PPro8 User ID differs from the specified user.";
        return false;
    }
    binding = {local.endpoint, identity.user, started};
    return true;
}

class VerifiedGateway {
public:
    using LinkIssue = order_acceptance::LinkIssue;
    LinkIssue link_issue() const { return issue_; }
    struct Checks {
        local_ppro::Discovery (*discover)() = local_ppro::discover;
        DWORD (*peer)(live_order::Connection&) = live_order::production_peer;
        ULONGLONG (*started)(DWORD) = process_start;
    };

    explicit VerifiedGateway(live_order::WireObserver observer = {}) : VerifiedGateway(std::move(observer), Checks{}) {}
    VerifiedGateway(live_order::WireObserver observer, Checks checks) : observer_(std::move(observer)), checks_(checks) {}

    bool open(const SessionBinding& binding, std::string& error) {
        pending_.reset();
        binding_ = binding;
        return prepare(error);
    }

    // Call before the caller's final trading-window, date or freshness checks.
    bool prepare() { std::string error; return prepare(error); }

    order_acceptance::Reply operator()(const std::string& path,
                                        const live_order::Connection::FirstByteGuard& guard = {}) {
        // Tracking can prepare a fresh connection; an operation with side effects
        // must already have one when its caller runs the final dispatch checks.
        if ((!pending_ && path.compare(0, 4, "/Get") != 0) || !prepare()) {
            live_order::Connection trace(observer_);
            trace.report_not_sent(path, "peer_or_identity_not_verified");
            order_acceptance::Reply failed{0, false, {}, true};
            failed.link_issue = path.compare(0,4,"/Get")==0 ? issue_ : LinkIssue::peer;
            return failed;
        }
        bool peer_failed = false;
        auto reply = pending_->get_ppro_single(path, path == live_order::kGetEnvironment
            ? live_order::allow_environment_xml_padding : nullptr,
            [&] {
                {
                    execution_timing::Meter verify(&execution_timing::Sample::validation);
                    if (!same_peer()) { peer_failed=true; return false; }
                }
                return !guard || guard();
            });
        if (peer_failed) reply.link_issue = LinkIssue::peer;
        pending_.reset();
        // Use the dispatch parser for every envelope. Numeric IDs carry no
        // user prefix. Keep the original bytes for audit and conflict handling.
        if (reply.framed && reply.status == 200 && path.find("/GetOrderNumber?") == 0) {
            const auto number = live_order::identifier(reply, "OrderNumber");
            if (number.size() == 29 && number.find_first_not_of("0123456789") != number.npos) {
                std::string prefix = binding_.user;
                if (prefix.size() < 8) prefix.resize(8, '_');
                reply.foreign_order = !live_order::axiom_order_number(number) || number.compare(0,8,prefix) != 0;
            }
        }
        return reply;
    }

private:
    LinkIssue issue_ = LinkIssue::none;

    bool listener_matches() const {
        const auto current = checks_.discover();
        return binding_.process_start && binding_.endpoint.pid && binding_.endpoint.port &&
               current.status == local_ppro::Status::found && current.endpoint == binding_.endpoint &&
               checks_.started(current.endpoint.pid) == binding_.process_start;
    }

    bool failed_connect(std::string& error, bool operation_open) {
        // A restart or ambiguous listener racing a failed TCP connect is
        // never classified as a harmless outage. No socket survives failure.
        issue_ = !listener_matches() ? LinkIssue::listener :
                 operation_open && !same_peer() ? LinkIssue::peer : LinkIssue::connect;
        pending_.reset();
        error = issue_ == LinkIssue::connect ? "Cannot connect to the local PProAPI" :
                                              "Cannot verify the local PProAPI after a failed connection";
        return false;
    }

    bool same_peer() {
        return pending_ && pending_->can_request() && checks_.peer(*pending_) == binding_.endpoint.pid &&
               checks_.started(binding_.endpoint.pid) == binding_.process_start;
    }

    bool prepare(std::string& error) {
        execution_timing::Meter verify(&execution_timing::Sample::validation);
        issue_ = LinkIssue::none;
        if (pending_) {
            if (same_peer()) return true;
            pending_.reset();
            issue_ = LinkIssue::peer;
            error = "Verified PProAPI operation socket changed before send";
            return false;
        }
        if (!listener_matches()) {
            issue_ = LinkIssue::listener;
            error = "Local PProAPI listener changed or is ambiguous. Check PPro8 before restarting.";
            return false;
        }
        const auto& endpoint = binding_.endpoint;
        pending_.emplace(observer_);
        if (!pending_->open(endpoint.port)) return failed_connect(error,false);
        // Check Live and the expected user after opening the actual operation
        // socket. The vendor does not carry that identity on the order request.
        live_order::Connection probe(observer_);
        live_order::Identity identity;
        // Neither socket sends data until both reverse tuples have been
        // attributed to the pinned process. Never reuse the snapshot after I/O.
        if (checks_.peer == live_order::production_peer) {
            if (!probe.open(endpoint.port)) return failed_connect(error,true);
            if (pending_->ppro_owner(&probe) != endpoint.pid ||
                checks_.started(endpoint.pid) != binding_.process_start) {
                pending_.reset();
                issue_ = LinkIssue::peer;
                error = "Cannot verify both new PProAPI sockets";
                return false;
            }
            if (!live_order::environment(probe.get_ppro_single(live_order::kGetEnvironment,
                    live_order::allow_environment_xml_padding), identity)) {
                pending_.reset();
                issue_ = LinkIssue::environment;
                error = "Unrecognized or incomplete GetEnvironment reply";
                return false;
            }
        } else if (!same_peer() ||
                    !local_ppro::identify(probe, endpoint, identity, false, error, checks_.peer)) {
            pending_.reset();
            issue_ = LinkIssue::peer;
            return false;
        }
        if (identity.environment != "Live" || identity.user != binding_.user || !same_peer()) {
            pending_.reset();
            issue_ = LinkIssue::identity;
            error = "Local PPro8 environment, user or process changed before send";
            return false;
        }
        error.clear();
        return true;
    }

    live_order::WireObserver observer_;
    Checks checks_;
    SessionBinding binding_;
    std::optional<live_order::Connection> pending_;
};

enum class InstallationIssue { none, other_copy, retired, unverified, scan_failed };

struct InstallationCheck {
    InstallationIssue issue = InstallationIssue::none;
    DWORD pid = 0;
    std::string label{};
    DWORD win32_error = 0;

    std::string message() const {
        switch (issue) {
        case InstallationIssue::other_copy: return "Another Live installation is open: " + label;
        case InstallationIssue::retired: return "A legacy sender is open: " + label;
        case InstallationIssue::unverified:
            return "Cannot verify " + label + " (Windows error " + std::to_string(win32_error) + ")";
        case InstallationIssue::scan_failed:
            return "Cannot enumerate running Live copies (Windows error " + std::to_string(win32_error) + ")";
        default: return {};
        }
    }
};

// A release folder is a display hint only. Never use it to authorize a sender,
// or copy arbitrary Windows account / directory names into a status or log.
inline std::string release_hint(const std::filesystem::path& directory) {
    if (_wcsicmp(directory.filename().c_str(), L"Live")) return {};
    const auto folder = directory.parent_path().filename().wstring();
    if (folder.size() < 15 || folder.size() > 20 || folder.compare(0,4,L"Dev_") ||
        folder.compare(12,2,L"_R") || folder.find_first_not_of(L"0123456789",4) != 12 ||
        folder.find_first_not_of(L"0123456789",14) != std::wstring::npos) return {};
    std::string tag;
    for (size_t i = 13; i < folder.size(); ++i) tag += static_cast<char>(folder[i]);
    return tag + " ";
}

// Refuse foreign or retired senders before opening any account files. Copies
// in the same directory are still serialized by the per-account file lock.
inline InstallationCheck check_installation(const std::filesystem::path& home) {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return {InstallationIssue::scan_failed,0,{},GetLastError()};
    struct SnapshotGuard {
        HANDLE handle;
        ~SnapshotGuard() { CloseHandle(handle); }
    } guard{snapshot};
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (!Process32FirstW(snapshot, &entry)) return {InstallationIssue::scan_failed,0,{},GetLastError()};
    do {
        const auto pid = entry.th32ProcessID;
        if (pid == GetCurrentProcessId()) continue;
        const auto name = entry.szExeFile;
        const bool retired = !_wcsicmp(name,L"ImbalanceTradingDesk.exe") ||
                             !_wcsicmp(name,L"ImbalanceLiveOrderTest.exe");
        if (!retired && _wcsicmp(name,L"ImbalanceNextLive.exe") &&
            _wcsicmp(name,L"ImbalanceLedgerReview.exe") &&
            _wcsicmp(name,L"ImbalanceAutoLiveConsole.exe")) continue;
        std::string label;
        for (const wchar_t* p = name; *p; ++p)
            label += (*p >= 32 && *p < 127) ? static_cast<char>(*p) : '?';
        label += " (PID " + std::to_string(pid) + ")";
        if (retired) return {InstallationIssue::retired,pid,label};
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!process) {
            const DWORD denied = GetLastError();
            return {InstallationIssue::unverified,pid,label,denied};
        }
        wchar_t path[32768];
        DWORD length = static_cast<DWORD>(std::size(path));
        const BOOL queried = QueryFullProcessImageNameW(process, 0, path, &length);
        const DWORD code = queried ? ERROR_SUCCESS : GetLastError();
        CloseHandle(process);
        if (!queried || !length || length >= std::size(path))
            return {InstallationIssue::unverified,pid,label,queried ? ERROR_INVALID_DATA : code};
        const auto directory = std::filesystem::path(path).parent_path();
        if (_wcsicmp(directory.c_str(),home.c_str()))
            return {InstallationIssue::other_copy,pid,release_hint(directory)+label};
    } while (Process32NextW(snapshot,&entry));
    const DWORD code = GetLastError();
    if (code != ERROR_NO_MORE_FILES) return {InstallationIssue::scan_failed,0,{},code};
    return {};
}

// One binding per Windows profile and Live identity, even across extracted copies.
// Pin an existing legacy file in place so that the old desk's exclusive file lock
// still works. Never silently start a fresh ledger if a pinned file disappears.
class LedgerBinding {
    HANDLE lock_ = INVALID_HANDLE_VALUE;
public:
    InstallationCheck installation{};
    LedgerBinding() = default;
    LedgerBinding(const LedgerBinding&) = delete;
    LedgerBinding& operator=(const LedgerBinding&) = delete;
    ~LedgerBinding() { if (lock_ != INVALID_HANDLE_VALUE) CloseHandle(lock_); }

    trading_ledger::OpenResult open_at(const std::filesystem::path& root,
        const std::vector<std::filesystem::path>& legacy, const std::string& user,
        trading_ledger::Ledger& ledger, const std::string& day, std::string& error) {
        namespace fs = std::filesystem;
        using trading_ledger::OpenResult;
        error = "Cannot lock shared Live ledger or verify its location. Check other installations.";
        if (!trading_ledger::valid_order_reference(user) || lock_ != INVALID_HANDLE_VALUE) return OpenResult::error;
        const auto name = L"live_desk_" + std::wstring(user.begin(), user.end()) + L".txt";
        std::error_code ec;
        fs::create_directories(root, ec);
        if (ec) return OpenResult::error;
        const auto index = root / (name + L".binding");
        const auto guard = root / (name + L".lock");
        lock_ = CreateFileW(guard.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                            OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (lock_ == INVALID_HANDLE_VALUE) return OpenResult::error;
        const bool existing = fs::exists(index, ec);
        if (ec) return OpenResult::error;
        struct IndexFile {
            HANDLE file = INVALID_HANDLE_VALUE;
            ~IndexFile() { if (file != INVALID_HANDLE_VALUE) CloseHandle(file); }
        } binding;
        fs::path chosen;
        if (existing) {
            binding.file = CreateFileW(index.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                                       FILE_ATTRIBUTE_NORMAL, nullptr);
            LARGE_INTEGER size{};
            if (binding.file == INVALID_HANDLE_VALUE || !GetFileSizeEx(binding.file, &size) || size.QuadPart <= 0 || size.QuadPart > 65534 ||
                size.QuadPart % 2) return OpenResult::error;
            std::wstring buf(static_cast<size_t>(size.QuadPart / 2), L'\0');
            DWORD count = 0;
            if (!ReadFile(binding.file, buf.data(), size.LowPart, &count, nullptr) || count != size.LowPart ||
                buf.find(L'\0') != std::wstring::npos) return OpenResult::error;
            chosen = buf;
            if (!chosen.is_absolute() || _wcsicmp(chosen.filename().c_str(), name.c_str()) ||
                !fs::is_regular_file(chosen, ec) || ec) return OpenResult::error;
        }
        auto candidates = legacy;
        candidates.push_back(root);
        for (const auto& dir : candidates) {
            const auto file = dir / name;
            if (!fs::exists(file, ec)) {
                if (ec) return OpenResult::error;
                continue;
            }
            if (!chosen.empty() && (!fs::equivalent(file, chosen, ec) || ec)) {
                error = "Conflicting Live ledgers. Reconcile all copies before continuing.";
                return OpenResult::error;
            }
            chosen = file;
        }
        const bool require_existing = !chosen.empty();
        if (!require_existing) chosen = root / name;
        const auto status = ledger.open(chosen.wstring(), day, error, require_existing);
        if (status == OpenResult::error || existing) return status;
        const DWORD bytes = static_cast<DWORD>(chosen.native().size() * sizeof(wchar_t));
        DWORD written = 0;
        binding.file = CreateFileW(index.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (binding.file == INVALID_HANDLE_VALUE || !WriteFile(binding.file, chosen.c_str(), bytes, &written, nullptr) ||
            written != bytes || !FlushFileBuffers(binding.file)) {
            error = "Cannot persist the shared Live ledger binding.";
            return OpenResult::error;
        }
        return status;
    }

    trading_ledger::OpenResult open(const std::string& user, trading_ledger::Ledger& ledger,
                                     const std::string& day, std::string& error) {
        namespace fs = std::filesystem;
        using trading_ledger::OpenResult;
        installation = {};
        error = "Cannot verify Live installation or Windows profile.";
        wchar_t exe[32768];
        const DWORD size = GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
        if (!size || size >= std::size(exe)) return OpenResult::error;
        const auto home = fs::path(exe).parent_path();
        installation = check_installation(home);
        if (installation.issue != InstallationIssue::none) {
            error = installation.message();
            return OpenResult::error;
        }
        PWSTR profile = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &profile))) return OpenResult::error;
        const auto root = fs::path(profile) / L"ImbalanceAutoOrderNext" / L"Live";
        CoTaskMemFree(profile);
        std::vector<fs::path> candidates{home};
        for (auto dir = home; dir != dir.root_path(); dir = dir.parent_path()) {
            if (!_wcsicmp(dir.filename().c_str(), L"ImbalanceAutoOrder")) {
                candidates.push_back(dir / L"ImbalanceAutoOrderNext");
                break;
            }
        }
        // A newly extracted copy may be launched outside the original tree.
        const DWORD drives = GetLogicalDrives();
        if (!drives) return OpenResult::error;
        for (int i = 0; i < 26; ++i) {
            if (!(drives & (1u << i))) continue;
            wchar_t volume[] = L"A:\\";
            volume[0] = static_cast<wchar_t>(L'A' + i);
            if (GetDriveTypeW(volume) == DRIVE_FIXED)
                candidates.push_back(fs::path(volume) / L"ImbalanceAutoOrder" / L"ImbalanceAutoOrderNext");
        }
        return open_at(root, candidates, user, ledger, day, error);
    }
};

inline bool no_legacy_receipt() {
    PWSTR root = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &root))) return false;
    const auto path = std::wstring(root) + L"\\ImbalanceAutoOrderNext\\live_order_attempt.txt";
    CoTaskMemFree(root);
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return false;
    const auto code = GetLastError();
    return code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND;
}

} // namespace live_session
