#pragma once
#include <windows.h>
#include <wincrypt.h>
#include <cstring>
#include <string>
#include <vector>
#pragma comment(lib, "crypt32.lib")

namespace catalog_launcher {
// Display feedback only. The strategy must still reopen the ledger and verify the account.
inline constexpr int kClaimRecorded = 45;
namespace detail {
enum class Tool : WORD { catalog = 102, review = 103 };

// Pin both helpers to this build and hold the checked file open through CreateProcess.
inline bool launch_pinned(const std::wstring& path,Tool tool,bool chinese,HANDLE* child=nullptr) noexcept try {
    const HMODULE module=GetModuleHandleW(nullptr);
    const bool review=tool==Tool::review;
    std::wstring directory;
    if (review) {
        wchar_t image[32768]{};
        const DWORD n=GetModuleFileNameW(module,image,32768);
        if (!n || n>=32768) return false;
        directory.assign(image,n);
        const auto separator=directory.find_last_of(L"\\/");
        if (separator==std::wstring::npos) return false;
        directory.resize(separator+1);
        if (path!=directory+L"ImbalanceLedgerReview.exe") return false;
    }
    const auto resource=FindResourceW(module,MAKEINTRESOURCEW(static_cast<WORD>(tool)),MAKEINTRESOURCEW(10));
    if (!resource || SizeofResource(module,resource)!=32) return false;
    const auto expected=LockResource(LoadResource(module,resource));
    if (!expected) return false;
    HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                             FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if (file==INVALID_HANDLE_VALUE) return false;
    struct Close { HANDLE h; ~Close(){CloseHandle(h);} } guard{file};
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file,&info) || info.nFileSizeHigh || info.nFileSizeLow==0 ||
        info.nFileSizeLow>16*1024*1024 || (info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY)))
        return false;
    std::vector<BYTE> bytes(info.nFileSizeLow);
    DWORD length=0,hash_size=32;
    BYTE hash[32]{};
    if (!ReadFile(file,bytes.data(),info.nFileSizeLow,&length,nullptr) || length!=info.nFileSizeLow ||
        !CryptHashCertificate2(L"SHA256",0,nullptr,bytes.data(),length,hash,&hash_size) ||
        hash_size!=32 || std::memcmp(expected,hash,32)!=0) return false;
    std::wstring command=L"\""+path+L"\"";
    if (review) command+=chinese?L" --guided-zh":L" --guided-en";
    else command+=chinese?L" --zh":L" --en";
    STARTUPINFOW startup{};
    startup.cb=sizeof(startup);
    PROCESS_INFORMATION viewer{};
    if (!CreateProcessW(path.c_str(),command.data(),nullptr,nullptr,FALSE,review?CREATE_NEW_CONSOLE:0,
                        nullptr,review?directory.c_str():nullptr,&startup,&viewer))
        return false;
    CloseHandle(viewer.hThread);
    if (child) *child=viewer.hProcess;
    else CloseHandle(viewer.hProcess);
    return true;
} catch (...) {
    return false;
}
} // namespace detail

inline bool launch(const std::wstring& path,bool chinese) {
    return detail::launch_pinned(path,detail::Tool::catalog,chinese);
}

inline HANDLE launch_review(const std::wstring& path,bool chinese) {
    HANDLE child=nullptr;
    return detail::launch_pinned(path,detail::Tool::review,chinese,&child) ? child : nullptr;
}
} // namespace catalog_launcher
