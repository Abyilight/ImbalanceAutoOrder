#pragma once

#include <windows.h>
#include <tlhelp32.h>
#include <winsvc.h>
#include <shellapi.h>
#include <objbase.h>
#include <atomic>
#include <string>
#pragma comment(lib,"advapi32.lib")
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"shell32.lib")

// Only an explicit idle GUI action may call synchronize(). No timer, CLI,
// strategy, saved setting or clock reading is an authorization to change time.
namespace clock_sync {
enum class Status { none, requested, canceled, busy, terminal, engine, unknown, service, denied, failed };
struct Result {
    Status status = Status::none;
    DWORD code = 0;
};

inline Status process(const wchar_t* name) {
    if (!_wcsicmp(name,L"PPro8.exe") || !_wcsicmp(name,L"PProAPI.exe")) return Status::terminal;
    for (const auto* exe : {L"ImbalanceNextLive.exe",L"ImbalanceTradingDesk.exe",L"ImbalanceLiveOrderTest.exe",
            L"ImbalanceAutoLive.exe",L"ImbalanceAutoLiveConsole.exe",L"ImbalanceLedgerReview.exe",
            L"ImbalanceAutoOrder.exe",L"autotrade_config.exe",L"imbalance_order.exe"})
        if (!_wcsicmp(name,exe)) return Status::engine;
    return Status::none;
}

inline Result classify(DWORD error, Status otherwise) {
    if (error == ERROR_CANCELLED) return {Status::canceled,error};
    if (error == ERROR_ACCESS_DENIED || error == ERROR_ELEVATION_REQUIRED ||
        error == static_cast<DWORD>(E_ACCESSDENIED)) return {Status::denied,error};
    return {otherwise,error};
}

enum class Action { start_service, resync };
struct Service { DWORD state, error; };

// Test seam: offline fixtures supply process snapshots, service state and command results.
template<class System>
Result request(System& system, const std::atomic_bool& cancel) {
    if (cancel) return {Status::canceled};
    if (auto check=system.traders(); check.status!=Status::none) return check;
    auto service=system.service();
    if (service.state==SERVICE_STOPPED) {
        if (cancel) return {Status::canceled};
        const auto code=system.invoke(Action::start_service);
        if (code && code!=ERROR_SERVICE_ALREADY_RUNNING) return classify(code,Status::service);
        service=system.service();
    }
    for (int n=0; n<50 && service.state==SERVICE_START_PENDING && !cancel; ++n) {
        system.pause();
        service=system.service();
    }
    if (cancel) return {Status::canceled};
    if (service.state!=SERVICE_RUNNING) return classify(service.error,Status::service);
    // Service startup or an administrator prompt can take time. Never retry a request.
    if (auto check=system.traders(); check.status!=Status::none) return check;
    if (cancel) return {Status::canceled};
    const auto code=system.invoke(Action::resync);
    return code ? classify(code,Status::failed) : Result{Status::requested};
}

#if !defined(IMBALANCE_OFFLINE_EXIT_UI) && !defined(OFFLINE_UI_CAPTURE)
// Also visible to another copy opened while the UAC prompt is outstanding.
// Never leave a lock file or require administrator rights just to read the clock.
inline constexpr wchar_t busy_name[]=L"Global\\ImbalanceNextClockSync-v1";
inline bool pending() {
    HANDLE h=OpenMutexW(SYNCHRONIZE,FALSE,busy_name);
    if (!h) return GetLastError()!=ERROR_FILE_NOT_FOUND;
    CloseHandle(h);
    return true;
}

namespace detail {
struct WindowsTime {
    Result traders() const {
        HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
        if (snapshot==INVALID_HANDLE_VALUE) return {Status::unknown,GetLastError()};
        PROCESSENTRY32W entry{};
        entry.dwSize=sizeof(entry);
        Result result{Status::unknown};
        for (BOOL ok=Process32FirstW(snapshot,&entry); ok; ok=Process32NextW(snapshot,&entry)) {
            if (entry.th32ProcessID!=GetCurrentProcessId()) {
                const auto match=process(entry.szExeFile);
                if (match!=Status::none) { result={match}; break; }
            }
            result={};
        }
        const auto error=GetLastError();
        CloseHandle(snapshot);
        if (result.status==Status::none && error!=ERROR_NO_MORE_FILES) return {Status::unknown,error};
        return result;
    }
    Service service() const {
        const auto manager=OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT);
        if (!manager) return {0,GetLastError()};
        const auto handle=OpenServiceW(manager,L"W32Time",SERVICE_QUERY_STATUS);
        SERVICE_STATUS status{};
        const DWORD error=handle && QueryServiceStatus(handle,&status) ? ERROR_SUCCESS : GetLastError();
        if (handle) CloseServiceHandle(handle);
        CloseServiceHandle(manager);
        return {status.dwCurrentState,error};
    }
    void pause() const { Sleep(100); }

    // Only Windows' own binaries with fixed arguments. No script, PATH search,
    // working-directory executable, user-specified host or persistent configuration.
    DWORD invoke(Action action) const {
        wchar_t directory[MAX_PATH]{};
        const auto n=GetSystemDirectoryW(directory,MAX_PATH);
        if (!n || n>=MAX_PATH) return ERROR_PATH_NOT_FOUND;
        const bool start=action==Action::start_service;
        const auto path=std::wstring(directory)+(start ? L"\\sc.exe" : L"\\w32tm.exe");
        SHELLEXECUTEINFOW info{};
        info.cbSize=sizeof(info);
        info.fMask=SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
        info.lpVerb=L"runas";
        info.lpFile=path.c_str();
        info.lpDirectory=directory;
        info.lpParameters=start ? L"start W32Time" : L"/resync";
        info.nShow=SW_HIDE;
        if (!ShellExecuteExW(&info)) {
            const DWORD error=GetLastError();
            return error ? error : ERROR_GEN_FAILURE;
        }
        if (!info.hProcess) return ERROR_INVALID_HANDLE;
        // Do not release the live interlock or kill an elevated process on a timeout.
        // This worker does not own any HWND; the UI remains responsive.
        DWORD code=ERROR_GEN_FAILURE;
        if (WaitForSingleObject(info.hProcess,INFINITE)==WAIT_OBJECT_0) {
            if (!GetExitCodeProcess(info.hProcess,&code)) code=ERROR_GEN_FAILURE;
        }
        CloseHandle(info.hProcess);
        return code;
    }
};
} // namespace detail

inline Result synchronize(const std::atomic_bool& cancel) {
    SetLastError(ERROR_SUCCESS);
    const HANDLE gate=CreateMutexW(nullptr,FALSE,busy_name);
    const auto error=GetLastError();
    if (!gate) return {Status::unknown,error};
    struct Release { HANDLE h; ~Release(){ CloseHandle(h); } } release{gate};
    if (error==ERROR_ALREADY_EXISTS) return {Status::busy};
    const auto hr=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    if (FAILED(hr)) return {Status::failed,static_cast<DWORD>(hr)};
    struct Uninit { ~Uninit(){ CoUninitialize(); } } uninit;
    detail::WindowsTime windows;
    return request(windows,cancel);
}
#else
inline bool pending() { return false; }
#endif
} // namespace clock_sync
