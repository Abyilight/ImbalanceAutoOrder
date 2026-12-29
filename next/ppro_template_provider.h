#pragma once

#include "auto_live.h"
#include <atomic>
#include <filesystem>

namespace ppro_template_provider {

struct Pair {
    std::string buy;
    std::string sell;
    std::string generation;
    std::string source{};

    bool operator==(const Pair& other) const {
        return buy == other.buy && sell == other.sell && generation == other.generation && source == other.source;
    }
};

inline bool allowed_route(const std::string& selection, const std::string& route) {
    // The probe processes one explicit market per call, except for the
    // original same-class dual-market check. Never infer an AMEX binding.
    if (selection == "NASDAQ+NYSE") return route == "EDGA_ROUT";
    return (selection == "NASDAQ" || selection == "NYSE" || selection == "AMEX") &&
           auto_live::day_route(route)!=nullptr;
}

constexpr std::string_view start_pattern="0000-00-00_00-00-00/";
constexpr size_t catalog_size=start_pattern.size()+64; // client start + KeyboardSetup.xml SHA-256

inline bool valid_catalog_generation(const std::string& s) {
    if (s.size()!=catalog_size || s.find_first_not_of("0123456789ABCDEF",start_pattern.size())!=s.npos)
        return false;
    for (size_t i=0;i<start_pattern.size();++i)
        if (start_pattern[i]=='0' ? (s[i]<'0' || s[i]>'9') : s[i]!=start_pattern[i]) return false;
    return trading_ledger::valid_day(s.substr(0,10)) && s.compare(11,2,"23")<=0 &&
           s.compare(14,2,"59")<=0 && s.compare(17,2,"59")<=0;
}

// The two class IDs must be identical, positive, canonical decimal IDs.
inline std::string pair_class(const std::string& id) {
    constexpr size_t first=catalog_size+1;
    if (id.size()<first+3 || id[catalog_size]!='/' || !valid_catalog_generation(id.substr(0,catalog_size))) return {};
    const auto sep=id.find('/',first);
    if (sep==id.npos || sep<=first || sep>first+8 || id[first]=='0') return {};
    const auto key=id.substr(first,sep-first);
    return key.find_first_not_of("0123456789")==key.npos && id.substr(sep+1)==key ? key : std::string{};
}

// Only across the scheduled wait. Never substitute this for equality within
// either preflight: the process epoch must be stable throughout each check.
inline bool same_scheduled_catalog(const std::string& a,const std::string& b) {
    return valid_catalog_generation(a) && valid_catalog_generation(b) &&
           a.compare(start_pattern.size(),64,b,start_pattern.size(),64)==0;
}

inline bool same_scheduled_pair(const Pair& a,const Pair& b) {
    const auto key=pair_class(a.generation);
    return !a.buy.empty() && a.buy==b.buy && !a.sell.empty() && a.sell==b.sell &&
           !a.source.empty() && a.source==b.source && !key.empty() && key==pair_class(b.generation) &&
           same_scheduled_catalog(a.generation.substr(0,catalog_size),b.generation.substr(0,catalog_size));
}

inline bool pair_matches(const auto_live::Plan& plan,const Pair& found,bool strict=true) {
    const auto* route=auto_live::entry_route(plan.entry_route,plan.entry_type);
    if (!route || !allowed_route(plan.filter.market,plan.entry_route) ||
        found.buy!=route->buy || found.sell!=route->short_sell) return false;
    const bool ioc=plan.entry_type=="IOC";
    if (ioc ? (found.source!="configured_ioc" && found.source!="preset_ioc") :
              (found.source!="configured_day" && found.source!="preset_day")) return false;
    const bool pinned=ioc || found.source=="preset_day" || plan.entry_route=="EDGX_ROUT" || plan.entry_route=="NSDQ_NSDQ";
    if (pinned || strict) {
        const auto key=pair_class(found.generation);
        if (key.empty()) return false;
        if (pinned && (plan.filter.market=="NASDAQ+NYSE" || key!=route->preset_id)) return false;
    }
    return true;
}

inline bool accept(const std::string& output, DWORD code, const auto_live::Plan& plan,
                   DWORD pid, const std::string& user, Pair& pair, std::string& error) {
    using order_acceptance::Json;
    Json root;
    pair = {};
    error = "PPro8 template discovery failed. No order is armed.";
    if (!order_acceptance::JsonReader(output).read(root) || root.kind != Json::Kind::object) return false;
    const auto value = [&](const char* name, Json::Kind kind = Json::Kind::text) -> std::string {
        const auto* field = root.field(name);
        return field && field->kind == kind ? field->value : std::string{};
    };
    if (code != 0) {
        const auto detail = value("error");
        if (!detail.empty() && detail.size() <= 500) {
            const auto context = "Cannot verify " + plan.filter.market + " " + plan.entry_route + ". ";
            error = !plan.entry_route.empty() && detail.rfind(context, 0) == 0 && detail.size() > context.size()
                ? detail.substr(context.size()) : detail;
        }
        return false;
    }
    const bool ioc=plan.entry_type=="IOC";
    if (!allowed_route(plan.filter.market, plan.entry_route) ||
        value("kind") != (ioc?"Limit IOC":"Limit DAY") || value("market") != plan.filter.market ||
        value("side") != "short" || value("user") != user ||
        value("pid", Json::Kind::integer) != std::to_string(pid)) return false;
    Pair found{value("buy"), value("sell"), value("generation")};
    if (found.generation.empty() || found.generation.size() > 128) return false;
    if (root.fields.size() != 11 || value("schema") != (ioc?"next-ppro-entry-ioc-v1":"next-ppro-entry-day-v1") ||
        value("route") != plan.entry_route) return false;
    found.source = value("source");
    if (!pair_matches(plan,found,false)) return false;
    if (!auto_live::valid_entry_template("buy", found.buy, error,plan.entry_type) ||
        !auto_live::valid_entry_template("short", found.sell, error,plan.entry_type)) return false;
    pair = std::move(found);
    error.clear();
    return true;
}

struct Handle {
    HANDLE value = nullptr;
    ~Handle() { reset(); }
    void reset() {
        if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value);
        value = nullptr;
    }
};

inline bool capture(const std::filesystem::path& executable, std::wstring command,
                    const std::atomic_bool& stop, std::string& output, DWORD& code, ULONGLONG timeout_ms = 10000) {
    if (stop) return false;
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    Handle read, write, input;
    if (!CreatePipe(&read.value, &write.value, &inherit, 4096) ||
        !SetHandleInformation(read.value, HANDLE_FLAG_INHERIT, 0)) return false;
    input.value = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (input.value == INVALID_HANDLE_VALUE) return false;

    SIZE_T bytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    if (!bytes) return false;
    std::vector<unsigned char> storage(bytes);
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &bytes)) return false;
    HANDLE inherited[]{write.value, input.value};
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = input.value;
    startup.StartupInfo.hStdOutput = write.value;
    startup.StartupInfo.hStdError = write.value;
    PROCESS_INFORMATION process{};
    const bool started = UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
        inherited, sizeof(inherited), nullptr, nullptr) &&
        CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, TRUE,
                       CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr,
                       &startup.StartupInfo, &process);
    DeleteProcThreadAttributeList(startup.lpAttributeList);
    if (!started) return false;
    const Handle child{process.hProcess}, thread{process.hThread};
    write.reset();
    input.reset();
    output.clear();
    const auto deadline = GetTickCount64() + timeout_ms;
    while (!stop && GetTickCount64() < deadline) {
        const auto status = WaitForSingleObject(child.value, 25);
        if (status != WAIT_TIMEOUT && status != WAIT_OBJECT_0) break;
        DWORD available = 0;
        if (!PeekNamedPipe(read.value, nullptr, 0, nullptr, &available, nullptr)) {
            if (GetLastError() == ERROR_BROKEN_PIPE && status == WAIT_OBJECT_0)
                return GetExitCodeProcess(child.value, &code) != FALSE;
            if (GetLastError() == ERROR_BROKEN_PIPE) continue;
            break;
        }
        if (!available && status == WAIT_OBJECT_0) return GetExitCodeProcess(child.value, &code) != FALSE;
        if (!available) continue;
        char chunk[1024];
        DWORD size = 0;
        if (output.size() + available > 4096 ||
            !ReadFile(read.value, chunk, (std::min)(available, static_cast<DWORD>(sizeof(chunk))), &size, nullptr)) break;
        output.append(chunk, size);
    }
    TerminateProcess(child.value, 2); // Only our own hidden helper; never PPro8 or an order engine.
    WaitForSingleObject(child.value, 1000);
    return false;
}

inline bool probe_base(const std::filesystem::path& dir, std::filesystem::path& shell, std::wstring& command) {
    wchar_t system[32768];
    const auto size = GetSystemDirectoryW(system, static_cast<UINT>(std::size(system)));
    if (!size || size >= std::size(system)) return false;
    shell = std::filesystem::path(system) / L"WindowsPowerShell\\v1.0\\powershell.exe";
    const auto script = dir / L"probe_ppro_templates.ps1";
    const auto attributes = GetFileAttributesW(script.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
        return false;
    command = L"\"" + shell.wstring() +
        L"\" -NoLogo -NoProfile -NonInteractive -ExecutionPolicy RemoteSigned -File \"" + script.wstring() + L"\"";
    return true;
}

inline bool probe_command(const std::filesystem::path& dir, const std::string& market, const std::string& route,
                          bool check_only, std::filesystem::path& shell, std::wstring& command,
                          std::string_view tif="DAY") {
    if (!allowed_route(market, route) || !auto_live::entry_route(route,tif) ||
        (tif=="IOC" && market=="NASDAQ+NYSE") || !probe_base(dir,shell,command)) return false;
    command += (check_only ? L" -CheckEntry -Market " : L" -Pair -Market ") + std::wstring(market.begin(), market.end());
    command += L" -EntryRoute " + std::wstring(route.begin(), route.end());
    if (tif=="IOC") command+=L" -EntryTif IOC";
    return true;
}

inline bool check_entry(const std::filesystem::path& dir, const std::string& market, const std::string& route,
                        const std::atomic_bool& stop, std::string& output, DWORD& code,std::string_view tif="DAY") {
    output.clear();
    code = 2;
    std::filesystem::path shell;
    std::wstring command;
    return probe_command(dir, market, route, true, shell, command,tif) &&
        capture(shell, std::move(command), stop, output, code);
}

inline bool resolve(const std::filesystem::path& dir, const auto_live::Plan& plan, DWORD pid,
                    const std::string& user, const std::atomic_bool& stop, Pair& pair, std::string& error) {
    pair = {};
    error = "Cannot run automatic PPro8 template discovery. No order is armed.";
    std::filesystem::path shell;
    std::wstring command;
    if (!pid || !trading_ledger::valid_order_reference(user) ||
        !probe_command(dir, plan.filter.market, plan.entry_route, false, shell, command,plan.entry_type)) return false;
    command += L" -SellSide short -ExpectedUser " + std::wstring(user.begin(), user.end()) +
        L" -ApiPid " + std::to_wstring(pid);
    std::string output;
    DWORD code = 0;
    return capture(shell, std::move(command), stop, output, code) &&
        accept(output, code, plan, pid, user, pair, error);
}

} // namespace ppro_template_provider
