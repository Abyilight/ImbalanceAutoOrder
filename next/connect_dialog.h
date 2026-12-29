#pragma once
#include <windows.h>
#include <commctrl.h>
#include <objidl.h>
#pragma warning(push, 0)
#include <gdiplus.h>
#pragma warning(pop)
#include <algorithm>
#include <string>
#include "ui_theme.h"

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

// Display only. The caller still validates PProAPI and starts the subscription.
namespace connect_dialog {
using namespace ui_theme;

constexpr int kDialogWidth = 526, kDialogHeight = 326;
enum { title = 320, endpoint, request, coverage, warning, impact, noOrders, closeButton };
alignas(DWORD) inline constexpr struct {
    DLGTEMPLATE dialog;
    WORD menu, windowClass, caption;
} layout{{WS_POPUP | WS_CLIPCHILDREN | DS_NOIDLEMSG,0,0,0,0,1,1},0,0,0};

struct Dialog {
    unsigned short api, udp;
    bool chinese;
    const wchar_t* markets = L"NASDAQ + NYSE";
    int dpi = 96;
    HWND hover = nullptr;
    HFONT fonts[4]{};
    ~Dialog() { for (auto font : fonts) if (font) DeleteObject(font); }
    int px(int n) const { return MulDiv(n,dpi,96); }
};

inline Gdiplus::Color color(COLORREF c) {
    return Gdiplus::Color(GetRValue(c),GetGValue(c),GetBValue(c));
}

inline void box(Gdiplus::Graphics& g,int x,int y,int w,int h,int radius,COLORREF fill,COLORREF edge) {
    Gdiplus::GraphicsPath path;
    const int d=radius*2;
    path.AddArc(x,y,d,d,180,90);
    path.AddArc(x+w-d,y,d,d,270,90);
    path.AddArc(x+w-d,y+h-d,d,d,0,90);
    path.AddArc(x,y+h-d,d,d,90,90);
    path.CloseFigure();
    Gdiplus::SolidBrush brush(color(fill));
    Gdiplus::Pen line(color(edge));
    g.FillPath(&brush,&path);
    g.DrawPath(&line,&path);
}

inline void paint(HDC target,const Dialog& data) {
    const int cx=data.px(kDialogWidth), cy=data.px(kDialogHeight);
    PaintSurface buffer;
    HDC dc=buffer.create(target,cx,cy)?buffer.dc():target;
    RECT bounds{0,0,cx,cy};
    const auto brush=static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc,kCard);
    FillRect(dc,&bounds,brush);
    SetDCBrushColor(dc,kFieldHover);
    FrameRect(dc,&bounds,brush);
    {
        using namespace Gdiplus;
        Graphics g(dc);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.ScaleTransform(data.dpi/96.f,data.dpi/96.f);
        Pen divider(color(kLine));
        g.DrawLine(&divider,24,253,502,253);
        box(g,24,22,46,46,10,kAccentTint,kField);
        Pen signal(color(kAccentHover),2.2f);
        signal.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
        Point pulse[]={{33,45},{39,45},{43,36},{50,54},{54,45},{61,45}};
        g.DrawLines(&signal,pulse,6);

        box(g,24,141,478,92,10,kWarnFill,kWarnLine);
        Pen amber(color(kWarnText),1.65f);
        amber.SetLineJoin(LineJoinRound);
        Point triangle[]={{49,157},{59,175},{39,175}};
        g.DrawPolygon(&amber,triangle,3);
        g.DrawLine(&amber,49,163,49,168);
        SolidBrush dot(color(kWarnText));
        g.FillEllipse(&dot,48,170,2,2);

        Pen safe(color(kBuy),1.6f);
        safe.SetLineJoin(LineJoinRound);
        Point shield[]={{33,281},{41,284},{40,293},{33,299},{26,293},{25,284}};
        g.DrawPolygon(&safe,shield,6);
        Point tick[]={{29,289},{32,292},{37,287}};
        g.DrawLines(&safe,tick,3);
    }
    if (buffer.dc()) BitBlt(target,0,0,cx,cy,dc,0,0,SRCCOPY);
}

inline void button_face(const DRAWITEMSTRUCT& item,const Dialog& data) {
    const bool hovered=data.hover==item.hwndItem, pressed=(item.itemState&ODS_SELECTED)!=0;
    const bool primary=item.CtlID==IDYES, close=item.CtlID==closeButton;
    const bool focused=(item.itemState&ODS_FOCUS)!=0;
    HDC dc=item.hDC;
    SetDCBrushColor(dc,kCard);
    FillRect(dc,&item.rcItem,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    {
        using namespace Gdiplus;
        Graphics g(dc);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.ScaleTransform(data.dpi/96.f,data.dpi/96.f);
        if (close) {
            if (hovered || pressed) box(g,1,1,29,29,7,kSoft,kField);
            Pen pen(color(hovered?kInk:kLabel),1.6f);
            g.DrawLine(&pen,10,10,21,21);
            g.DrawLine(&pen,10,21,21,10);
            return;
        }
        const auto fill=primary ? (pressed?kAccentDark:hovered?kAccentHover:kAccent) :
                                   (pressed?kWell:hovered?kRowHover:kSoft);
        const int w=primary?115:99;
        box(g,1,1,w-2,35,8,fill,primary?fill:focused?kAccent:hovered?kFieldHover:kField);
        if (primary && focused) box(g,4,4,w-8,29,6,fill,kOnAccent);
    }
    wchar_t text[64]{};
    GetWindowTextW(item.hwndItem,text,64);
    const auto old=SelectObject(dc,data.fonts[3]);
    SetTextColor(dc,primary?kOnAccent:kInk);
    SetBkMode(dc,TRANSPARENT);
    auto rect=item.rcItem;
    if (pressed) OffsetRect(&rect,0,data.px(1));
    DrawTextW(dc,text,-1,&rect,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
    SelectObject(dc,old);
}

inline LRESULT CALLBACK button_proc(HWND button,UINT msg,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR ptr) {
    auto& data=*reinterpret_cast<Dialog*>(ptr);
    if (msg==WM_GETDLGCODE && w==VK_RETURN) return DLGC_BUTTON|DLGC_WANTMESSAGE;
    if (msg==WM_KEYDOWN && w==VK_RETURN) {
        if (GetFocus()==button && !(l & (1L<<30))) SendMessageW(button,BM_CLICK,0,0);
        return 0;
    }
    if (msg==WM_MOUSEMOVE && data.hover!=button) {
        TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,button,0};
        if (TrackMouseEvent(&track)) data.hover=button;
        InvalidateRect(button,nullptr,FALSE);
    } else if (msg==WM_MOUSELEAVE && data.hover==button) {
        data.hover=nullptr;
        InvalidateRect(button,nullptr,FALSE);
    }
    if (msg==WM_NCDESTROY) RemoveWindowSubclass(button,button_proc,id);
    return DefSubclassProc(button,msg,w,l);
}

inline bool arrange(HWND window,Dialog& data,int dpi,const RECT* suggested=nullptr) {
    if (!data.markets || !*data.markets) return false;
    RECT center{};
    if (suggested) center=*suggested;
    else if (!GetWindowRect(GetWindow(window,GW_OWNER),&center)) return false;
    MONITORINFO monitor{sizeof(MONITORINFO)};
    if (!GetMonitorInfoW(MonitorFromRect(&center,MONITOR_DEFAULTTONEAREST),&monitor)) return false;
    const auto area=monitor.rcWork;
    const int availableW=area.right-area.left-12, availableH=area.bottom-area.top-12;
    data.dpi=(std::min)({dpi,availableW*96/kDialogWidth,availableH*96/kDialogHeight});
    if (data.dpi<72) return false;
    const int cx=data.px(kDialogWidth), cy=data.px(kDialogHeight);
    const auto x=std::clamp((center.left+center.right-cx)/2,area.left,area.right-cx);
    const auto y=std::clamp((center.top+center.bottom-cy)/2,area.top,area.bottom-cy);
    if (!SetWindowPos(window,nullptr,x,y,cx,cy,SWP_NOZORDER|SWP_NOACTIVATE)) return false;

    const bool zh=data.chinese;
    const int sizes[]={22,14,15,15};
    for (int i=0;i<4;++i) {
        const auto font=CreateFontW(-data.px(sizes[i]),0,0,0,i==0 || i==3?FW_SEMIBOLD:FW_NORMAL,
            FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,
            DEFAULT_PITCH,zh?L"Microsoft YaHei UI":L"Segoe UI");
        if (!font) return false;
        if (data.fonts[i]) DeleteObject(data.fonts[i]);
        data.fonts[i]=font;
    }
    const auto place=[&](int id,const std::wstring& text,int face,int left,int top,int w,int h) {
        HWND child=GetDlgItem(window,id);
        const bool button=id==IDYES || id==IDCANCEL || id==closeButton;
        if (!child) {
            const DWORD style=button ? BS_OWNERDRAW | (id==closeButton?0:WS_TABSTOP) : SS_NOPREFIX;
            child=CreateWindowExW(0,button?L"BUTTON":L"STATIC",text.c_str(),WS_CHILD|WS_VISIBLE|style,
                0,0,0,0,window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
            if (!child || (button && !SetWindowSubclass(child,button_proc,1,reinterpret_cast<DWORD_PTR>(&data))))
                return false;
        }
        SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(data.fonts[face]),FALSE);
        return MoveWindow(child,data.px(left),data.px(top),data.px(w),data.px(h),TRUE)!=FALSE;
    };
    const auto heading=zh?L"\u8fde\u63a5\u5e02\u573a\u884c\u60c5\uff1f":L"Connect market data?";
    const auto ports=L"PProAPI  "+std::to_wstring(data.api)+L"     \u2192     UDP  "+std::to_wstring(data.udp);
    const auto scope=std::wstring(zh?L"\u8bf7\u6c42\u5e02\u573a\uff1a":L"Requested: ")+data.markets+
        (zh?L"\u3002\u65e0\u6cd5\u4fdd\u8bc1\u884c\u60c5\u5b8c\u6574\u3002":L". Full coverage not guaranteed.");
    return SetWindowTextW(window,heading) &&
        place(title,heading,0,85,15,374,31) &&
        place(endpoint,ports,1,86,48,373,22) &&
        place(request,zh?L"\u5c06\u5411\u672c\u673a PProAPI \u53d1\u9001 Register \u548c SetOutput \u8bf7\u6c42\u3002":
                         L"This sends Register and SetOutput requests to local PProAPI.",2,24,87,478,23) &&
        place(coverage,scope,2,24,110,478,23) &&
        place(warning,zh?L"\u505c\u6b62\u884c\u60c5\u4e0d\u4f1a\u8fd8\u539f\u5171\u4eab\u8bbe\u7f6e\u3002":
                         L"Stopping the feed will not restore shared settings.",3,72,155,415,23) &&
        place(impact,zh?L"\u8fde\u63a5\u53ef\u80fd\u66f4\u6539\u5171\u4eab\u8f93\u51fa\u8bbe\u7f6e\u3002\r\n\u5982\u679c\u8fd9\u4f1a\u5f71\u54cd\u6b63\u5728\u8fd0\u884c\u7684\u4ea4\u6613\u7b56\u7565\uff0c\u8bf7\u53d6\u6d88\u3002":
                        L"Connecting may change the shared output.\r\nCancel if this could disrupt an active trading strategy.",1,72,181,413,44) &&
        place(noOrders,zh?L"\u4ec5\u8fde\u63a5\u884c\u60c5\uff0c\u4e0d\u4f1a\u4e0b\u5355":L"No orders will be sent",1,51,280,205,23) &&
        place(IDCANCEL,zh?L"\u53d6\u6d88":L"Cancel",3,276,271,100,38) &&
        place(IDYES,zh?L"\u8fde\u63a5":L"Connect",3,386,271,116,38) &&
        place(closeButton,zh?L"\u5173\u95ed":L"Close",1,475,15,32,32);
}

inline INT_PTR CALLBACK proc(HWND window,UINT msg,WPARAM w,LPARAM l) {
    auto data=reinterpret_cast<Dialog*>(GetWindowLongPtrW(window,DWLP_USER));
    if (msg==WM_INITDIALOG) {
        data=reinterpret_cast<Dialog*>(l);
        SetWindowLongPtrW(window,DWLP_USER,l);
        const auto owner=GetWindow(window,GW_OWNER);
        if (!data || !owner || !arrange(window,*data,GetDpiForWindow(owner))) {
            EndDialog(window,IDCANCEL);
            return TRUE;
        }
        SendMessageW(window,DM_SETDEFID,IDCANCEL,0);
        SetFocus(GetDlgItem(window,IDCANCEL));
        return FALSE;
    }
    if (!data) return FALSE;
    switch (msg) {
    case WM_DPICHANGED:
        if (!arrange(window,*data,HIWORD(w),reinterpret_cast<RECT*>(l))) EndDialog(window,IDCANCEL);
        else RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
        return TRUE;
    case WM_ERASEBKGND: return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc=BeginPaint(window,&ps);
        paint(dc,*data);
        EndPaint(window,&ps);
        return TRUE;
    }
    case WM_PRINTCLIENT: paint(reinterpret_cast<HDC>(w),*data); return TRUE;
    case WM_CTLCOLORSTATIC: {
        const auto id=GetDlgCtrlID(reinterpret_cast<HWND>(l));
        HDC dc=reinterpret_cast<HDC>(w);
        const auto bg=(id==warning || id==impact)?kWarnFill:kCard;
        SetTextColor(dc,id==title?kInk:id==warning?kWarnText:id==endpoint?kLabel:id==noOrders?kBuy:kBody);
        SetBkColor(dc,bg);
        SetDCBrushColor(dc,bg);
        return reinterpret_cast<INT_PTR>(GetStockObject(DC_BRUSH));
    }
    case WM_DRAWITEM:
        buffer_item(*reinterpret_cast<DRAWITEMSTRUCT*>(l),[&](const auto& item){button_face(item,*data);});
        return TRUE;
    case WM_LBUTTONDOWN:
        if (HIWORD(l)<data->px(76)) SendMessageW(window,WM_NCLBUTTONDOWN,HTCAPTION,GetMessagePos());
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(w)==IDYES && HIWORD(w)==BN_CLICKED && l && reinterpret_cast<HWND>(l)==GetDlgItem(window,IDYES)) {
            EndDialog(window,IDYES);
            return TRUE;
        }
        if (LOWORD(w)!=IDCANCEL && LOWORD(w)!=IDOK && LOWORD(w)!=closeButton) break;
        [[fallthrough]];
    case WM_CLOSE:
        EndDialog(window,IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

inline bool confirm(HWND owner,unsigned short api,unsigned short udp,bool chinese,
                    const wchar_t* markets=L"NASDAQ + NYSE") {
    Dialog data{api,udp,chinese,markets};
    return DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&layout.dialog,GetAncestor(owner,GA_ROOT),
        proc,reinterpret_cast<LPARAM>(&data))==IDYES;
}
} // namespace connect_dialog
