// Standalone offline reference. Do not link any trading, feed or API code.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <objidl.h>
#pragma warning(push, 0)
#include <gdiplus.h>
#pragma warning(pop)
#include "catalog_view.h"
#include <cwchar>

#pragma comment(lib,"comctl32.lib")
#pragma comment(lib,"gdiplus.lib")
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR command,int) {
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES|ICC_LISTVIEW_CLASSES};
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token=0;
    if (!InitCommonControlsEx(&controls) ||
        Gdiplus::GdiplusStartup(&token,&input,nullptr)!=Gdiplus::Ok) return 2;
    const HWND popup=catalog_view::open(nullptr,!command || std::wcscmp(command,L"--en")!=0);
    if (popup) {
        for (const int which : {ICON_BIG,ICON_SMALL}) {
            const int size=GetSystemMetrics(which==ICON_BIG?SM_CXICON:SM_CXSMICON);
            const auto icon=LoadImageW(instance,MAKEINTRESOURCEW(101),IMAGE_ICON,size,size,LR_SHARED);
            if (icon) SendMessageW(popup,WM_SETICON,which,reinterpret_cast<LPARAM>(icon));
        }
    }
    MSG message{};
    BOOL result=0;
    while (IsWindow(popup) && (result=GetMessageW(&message,nullptr,0,0))>0) {
        if (!IsDialogMessageW(popup,&message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    Gdiplus::GdiplusShutdown(token);
    return popup && result>=0 ? 0 : 1;
}
