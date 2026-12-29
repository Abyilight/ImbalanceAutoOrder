// UI-only: no preview window, service discovery, gateway, feed or account.
#include "connect_dialog.h"
#include <cstdio>
#include <cwchar>

namespace {
using namespace connect_dialog;
enum class Action { cancel, accept, enter, tabEnter, escape, close, cross, ambiguous };
Action action;
bool snapshots=false;
int failures=0;

void check(bool ok,const char* label) {
    if (!ok) { ++failures; std::fprintf(stderr,"FAIL %s (%d)\n",label,static_cast<int>(action)); }
}

std::wstring text(HWND dialog,int id) {
    wchar_t buffer[256]{};
    GetDlgItemTextW(dialog,id,buffer,256);
    return buffer;
}

bool save(HWND dialog,const wchar_t* path) {
    RECT bounds{};
    if (!GetClientRect(dialog,&bounds)) return false;
    Gdiplus::Bitmap image(bounds.right,bounds.bottom,PixelFormat24bppRGB);
    {
        Gdiplus::Graphics graphics(&image);
        HDC dc=graphics.GetHDC();
        SendMessageW(dialog,WM_PRINT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT|PRF_CHILDREN|PRF_ERASEBKGND);
        graphics.ReleaseHDC(dc);
    }
    const CLSID png={0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0x00,0x00,0xf8,0x1e,0xf3,0x2e}};
    return image.Save(path,&png)==Gdiplus::Ok;
}

void inspect(HWND dialog,const Dialog& data) {
    check(text(dialog,endpoint).find(L"17801")!=std::wstring::npos &&
          text(dialog,endpoint).find(L"61935")!=std::wstring::npos,"selected endpoints");
    check(text(dialog,request).find(L"Register")!=std::wstring::npos &&
          text(dialog,request).find(L"SetOutput")!=std::wstring::npos &&
          text(dialog,request).find(data.chinese?L"\u672c\u673a PProAPI":L"local PProAPI")!=std::wstring::npos,
          "shared local output requests");
    const auto labels=text(dialog,coverage);
    check(labels.find(std::wstring(data.chinese?L"\u8bf7\u6c42\u5e02\u573a\uff1a":L"Requested: ")+data.markets+
                      (data.chinese?L"\u3002":L"."))==0,"requested markets match subscription");
    check(text(dialog,warning).find(data.chinese?L"\u4e0d\u4f1a\u8fd8\u539f":L"will not restore")!=std::wstring::npos &&
          text(dialog,coverage).find(data.chinese?L"\u65e0\u6cd5\u4fdd\u8bc1":L"not guaranteed")!=std::wstring::npos &&
          text(dialog,noOrders).find(data.chinese?L"\u4e0d\u4f1a\u4e0b\u5355":L"No orders")!=std::wstring::npos,
          "irreversible on stop, no full coverage guarantee and no orders");
    for (int id=title;id<=noOrders;++id) {
        auto child=GetDlgItem(dialog,id);
        RECT bounds{}, measure{};
        GetClientRect(child,&bounds);
        measure.right=bounds.right;
        HDC dc=GetDC(child);
        const auto old=SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(child,WM_GETFONT,0,0)));
        DrawTextW(dc,text(dialog,id).c_str(),-1,&measure,DT_WORDBREAK|DT_CALCRECT|DT_NOPREFIX);
        SelectObject(dc,old);
        ReleaseDC(child,dc);
        check(measure.bottom>0 && measure.bottom<=bounds.bottom && measure.right<=bounds.right,"visible labels");
    }
}

void key(HWND dialog,WPARAM vk) {
    MSG msg{GetFocus(),WM_KEYDOWN,vk,1};
    if (!IsDialogMessageW(dialog,&msg)) DispatchMessageW(&msg);
}

// Use the production dialog procedure, closing it before the modal window is shown.
INT_PTR CALLBACK test_proc(HWND dialog,UINT msg,WPARAM w,LPARAM l) {
    if (msg==WM_APP+1) { EndDialog(dialog,-2); return TRUE; }
    const auto result=proc(dialog,msg,w,l);
    if (msg!=WM_INITDIALOG || !GetDlgItem(dialog,IDYES)) return result;
    const auto& data=*reinterpret_cast<const Dialog*>(l);
    check(!IsWindowEnabled(GetWindow(dialog,GW_OWNER)),"modal owner");
    check(LOWORD(SendMessageW(dialog,DM_GETDEFID,0,0))==IDCANCEL &&
          GetFocus()==GetDlgItem(dialog,IDCANCEL),"cancel is default and focused");
    if (action==Action::cancel) {
        for (int dpi : {96,120,144,168,192}) {
            RECT pos{};
            GetWindowRect(dialog,&pos);
            SendMessageW(dialog,WM_DPICHANGED,MAKEWPARAM(dpi,dpi),reinterpret_cast<LPARAM>(&pos));
            inspect(dialog,data);
            if (snapshots) {
                const auto path=std::wstring(data.chinese?L"Connect-ZH-":L"Connect-EN-")+std::to_wstring(dpi)+L".png";
                check(save(dialog,path.c_str()),"snapshot");
            }
        }
    } else inspect(dialog,data);
    PostMessageW(dialog,WM_APP+1,0,0); // fail rather than wait if the action does nothing
    switch (action) {
    case Action::cancel: SendDlgItemMessageW(dialog,IDCANCEL,BM_CLICK,0,0); break;
    case Action::accept: SendDlgItemMessageW(dialog,IDYES,BM_CLICK,0,0); break;
    case Action::enter: key(dialog,VK_RETURN); break;
    case Action::tabEnter:
        key(dialog,VK_TAB);
        check(GetFocus()==GetDlgItem(dialog,IDYES),"Tab focuses Connect");
        key(dialog,VK_RETURN);
        break;
    case Action::escape: key(dialog,VK_ESCAPE); break;
    case Action::close: SendMessageW(dialog,WM_CLOSE,0,0); break;
    case Action::cross: SendDlgItemMessageW(dialog,closeButton,BM_CLICK,0,0); break;
    case Action::ambiguous:
        SendMessageW(dialog,WM_COMMAND,IDYES,0);
        SendMessageW(dialog,WM_COMMAND,IDOK,0);
        break;
    }
    return FALSE;
}
}

int wmain(int argc,wchar_t** argv) {
    snapshots=argc==2 && std::wcscmp(argv[1],L"--snapshots")==0;
    Gdiplus::GdiplusStartupInput startup;
    ULONG_PTR token=0;
    if (Gdiplus::GdiplusStartup(&token,&startup,nullptr)!=Gdiplus::Ok) return 2;
    const auto instance=GetModuleHandleW(nullptr);
    HWND owner=CreateWindowExW(0,L"STATIC",L"Offline confirmation test",WS_POPUP,
        0,0,800,600,nullptr,nullptr,instance,nullptr);
    if (!owner) return 2;
    for (bool zh : {false,true}) for (auto test : {Action::cancel,Action::accept,Action::enter,Action::tabEnter,
                                                  Action::escape,Action::close,Action::cross,Action::ambiguous}) {
        action=test;
        Dialog data{17801,61935,zh};
        if (test==Action::cancel) data.markets=L"NASDAQ + NYSE + AMEX";
        if (test==Action::accept) data.markets=L"AMEX";
        const auto result=DialogBoxIndirectParamW(instance,&layout.dialog,owner,test_proc,reinterpret_cast<LPARAM>(&data));
        const bool yes=test==Action::accept || test==Action::tabEnter;
        check(result==(yes?IDYES:IDCANCEL) && IsWindowEnabled(owner),"safe modal result");
    }
    DestroyWindow(owner);
    Gdiplus::GdiplusShutdown(token);
    if (failures) return 1;
    std::puts("CONNECT DIALOG TESTS PASSED");
    return 0;
}
