#pragma once
#include <windows.h>
#include <commctrl.h>
#include <algorithm>
#include <string>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "comctl32.lib")

// Confirmation only. The caller validates eligibility and the original record.
namespace prior_review_dialog {
namespace detail {
constexpr int max_chars=80;
inline bool displayable(const std::string& value) {
    return !value.empty() && value.size()<=max_chars &&
        std::all_of(value.begin(),value.end(),[](char ch){return ch>='!' && ch<='~';});
}
inline bool exact(const std::string& expected,const std::wstring& entered) {
    return displayable(expected) && expected.size()==entered.size() &&
        std::equal(expected.begin(),expected.end(),entered.begin());
}
} // namespace detail

inline bool matches(const std::string& user,const std::string& day,const std::string& symbol,
                    const std::wstring& entered_user,const std::wstring& entered_day,
                    const std::wstring& entered_symbol,bool checked) {
    const auto dot=symbol.rfind('.');
    return checked && dot!=std::string::npos && dot!=0 && dot+1<symbol.size() &&
        day.size()==10 && day[4]=='-' && day[7]=='-' &&
        detail::exact(user,entered_user) && detail::exact(day,entered_day) && detail::exact(symbol,entered_symbol);
}

namespace detail {
enum { title=610, subtitle, recorded, retype, field, value=field+3, edit=value+3,
       verified=edit+3, impact, claim, locked };
alignas(DWORD) inline constexpr struct {
    DLGTEMPLATE dialog;
    WORD menu, windowClass, caption;
} layout{{WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME|DS_NOIDLEMSG,0,0,0,0,1,1},0,0,0};

struct Fonts {
    HFONT faces[3]{};
    ~Fonts() { for (auto f : faces) if (f) DeleteObject(f); }
};

struct Dialog {
    const std::string& user;
    const std::string& day;
    const std::string& symbol;
    bool chinese;
    bool action=false, approved=false;
    Fonts fonts;
};

inline bool ready(HWND window,const Dialog& data) {
    if (IsDlgButtonChecked(window,verified)!=BST_CHECKED) return false;
    wchar_t typed[3][max_chars+2]{};
    for (int i=0;i<3;++i) {
        const HWND child=GetDlgItem(window,edit+i);
        const int n=GetWindowTextLengthW(child);
        if (n<=0 || n>max_chars || GetWindowTextW(child,typed[i],max_chars+2)!=n) return false;
    }
    return matches(data.user,data.day,data.symbol,typed[0],typed[1],typed[2],true);
}

// A dialog manager can synthesize a default-button command for Enter. Only
// accept a real button notification inside a click or Space release.
inline LRESULT CALLBACK confirm_proc(HWND button,UINT msg,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR ptr) {
    if (msg==WM_GETDLGCODE && w==VK_RETURN) return DLGC_BUTTON|DLGC_WANTMESSAGE;
    if ((msg==WM_KEYDOWN || msg==WM_KEYUP || msg==WM_CHAR) && w==VK_RETURN) return 0;
    if (msg==WM_LBUTTONUP || (msg==WM_KEYUP && w==VK_SPACE)) {
        auto& data=*reinterpret_cast<Dialog*>(ptr);
        data.action=true;
        const auto result=DefSubclassProc(button,msg,w,l);
        data.action=false;
        return result;
    }
    if (msg==WM_NCDESTROY) RemoveWindowSubclass(button,confirm_proc,id);
    return DefSubclassProc(button,msg,w,l);
}

inline bool arrange(HWND window,Dialog& data,int dpi,const RECT* suggested=nullptr) {
    RECT center{};
    if (suggested) center=*suggested;
    else if (!GetWindowRect(window,&center)) return false;
    MONITORINFO monitor{sizeof(MONITORINFO)};
    if (!GetMonitorInfoW(MonitorFromRect(&center,MONITOR_DEFAULTTONEAREST),&monitor)) return false;
    const auto area=monitor.rcWork;
    if (!suggested) center=area;
    const int longest=static_cast<int>((std::max)({data.user.size(),data.day.size(),data.symbol.size()}));
    const int column=(std::max)(234,10*longest+12);
    const int width=438+column, height=438;
    RECT frame{};
    if (dpi<=0 || !AdjustWindowRectExForDpi(&frame,layout.dialog.style,FALSE,
            static_cast<DWORD>(GetWindowLongPtrW(window,GWL_EXSTYLE)),dpi)) return false;
    const int borderX=frame.right-frame.left, borderY=frame.bottom-frame.top;
    const int availableW=area.right-area.left-borderX-8, availableH=area.bottom-area.top-borderY-8;
    const int scale=(std::min)({dpi,availableW*96/width,availableH*96/height});
    if (scale<72) return false;
    const auto px=[scale](int n){return MulDiv(n,scale,96);};
    const int cx=px(width)+borderX, cy=px(height)+borderY;
    const auto x=std::clamp((center.left+center.right-cx)/2,area.left,area.right-cx);
    const auto y=std::clamp((center.top+center.bottom-cy)/2,area.top,area.bottom-cy);
    if (!SetWindowPos(window,nullptr,x,y,cx,cy,SWP_NOZORDER|SWP_NOACTIVATE)) return false;

    const bool zh=data.chinese;
    Fonts old;
    for (int i=0;i<3;++i) {
        const auto f=CreateFontW(-px(i==0?20:15),0,0,0,i==0?FW_SEMIBOLD:FW_NORMAL,FALSE,FALSE,FALSE,
            DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,
            i==2?L"Consolas":zh?L"Microsoft YaHei UI":L"Segoe UI");
        if (!f) return false;
        old.faces[i]=data.fonts.faces[i];
        data.fonts.faces[i]=f;
    }
    const auto place=[&](int id,const wchar_t* text,int face,int left,int top,int w,int h) {
        auto child=GetDlgItem(window,id);
        if (!child) {
            const bool input=id>=edit && id<verified;
            const bool button=id==IDYES || id==IDCANCEL || id==verified;
            const DWORD style=input ? WS_TABSTOP|ES_AUTOHSCROLL :
                id==verified ? WS_TABSTOP|BS_AUTOCHECKBOX|BS_MULTILINE :
                id==IDCANCEL ? WS_TABSTOP|BS_DEFPUSHBUTTON :
                id==IDYES ? WS_TABSTOP|WS_DISABLED|BS_PUSHBUTTON :
                SS_NOPREFIX|SS_CENTERIMAGE|((id==title || id==subtitle)?SS_CENTER:SS_LEFT);
            child=CreateWindowExW(input?WS_EX_CLIENTEDGE:0,input?L"EDIT":button?L"BUTTON":L"STATIC",
                text,WS_CHILD|WS_VISIBLE|style,0,0,0,0,window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                GetModuleHandleW(nullptr),nullptr);
            if (!child || (id==IDYES && !SetWindowSubclass(child,confirm_proc,1,reinterpret_cast<DWORD_PTR>(&data))))
                return false;
        }
        SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(data.fonts.faces[face]),FALSE);
        return MoveWindow(child,px(left),px(top),px(w),px(h),TRUE)!=FALSE;
    };
    const int right=138+column;
    if (!SetWindowTextW(window,zh?L"\u6838\u5bf9\u5386\u53f2\u8ba2\u5355":L"Review prior order") ||
        !place(title,zh?L"\u5386\u53f2\u4ea4\u6613\u65e5  /  \u5f00\u4ed3\u8ba2\u5355\u72b6\u6001\u672a\u77e5 (UNKNOWN)":L"Prior trading day  /  Entry status UNKNOWN",0,0,0,width,41) ||
        !place(subtitle,zh?L"\u672a\u4fdd\u5b58\u8ba2\u5355\u53f7\u6216\u8bf7\u6c42 ID\u3002":L"No order number or request ID was saved.",1,0,41,width,31) ||
        !place(recorded,zh?L"\u539f\u59cb\u8bb0\u5f55":L"Original record",1,138,84,column,26) ||
        !place(retype,zh?L"\u8bf7\u539f\u6837\u8f93\u5165\uff0c\u542b\u5e02\u573a\u540e\u7f00":L"Retype exactly, including market suffix",1,right,84,276,26))
        return false;
    const wchar_t* labels[]={zh?L"\u7528\u6237 ID":L"User ID",zh?L"\u7f8e\u4e1c\u65e5\u671f":L"Date (ET)",zh?L"\u80a1\u7968\u4ee3\u7801":L"Symbol"};
    const std::string* items[]={&data.user,&data.day,&data.symbol};
    for (int i=0;i<3;++i) {
        const std::wstring expected(items[i]->begin(),items[i]->end());
        const int top=115+i*42;
        if (!place(field+i,labels[i],1,24,top,108,30) ||
            !place(value+i,expected.c_str(),2,138,top,column-8,30) ||
            !place(edit+i,L"",2,right,top,276,30)) return false;
    }
    const bool ok=place(verified,zh?L"\u6211\u5df2\u5728 PPro8 \u6838\u5b9e\u8fd9\u7b14\u539f\u59cb\u5f00\u4ed3\u8ba2\u5355\u3001\u6210\u4ea4\u8bb0\u5f55\u3001\u672a\u7ed3\u8ba2\u5355\u548c\u6301\u4ed3\u3002":
        L"I verified this original entry order, fills, open orders and positions in PPro8.",1,24,246,width-48,38) &&
        place(impact,zh?L"\u4e3a\u8c28\u614e\u8d77\u89c1\uff0c\u8d26\u672c\u5c06\u8fd9\u6b21\u4e0b\u5355\u89c6\u4e3a\u5df2\u53d7\u7406\uff0c\u4f46\u8fd9\u4e0d\u80fd\u8bc1\u660e\u8ba2\u5355\u5df2\u6210\u4ea4\u3002":
        L"For safety, the ledger counts this attempt as accepted. This does not prove a fill.",1,24,291,width-48,24) &&
        place(claim,zh?L"\u4e0d\u4f1a\u53d1\u9001\u4ea4\u6613\u6307\u4ee4\u3002\u8be5\u80a1\u7968\u5728\u539f\u4ea4\u6613\u65e5\u7684\u4e0b\u5355\u8bb0\u5f55\u4ecd\u4f1a\u4fdd\u7559\u3002":
        L"No trades are sent. This symbol stays reserved for the original date.",1,24,315,width-48,24) &&
        place(locked,zh?L"\u5982\u672a\u6838\u5b9e\u5168\u90e8\u4fe1\u606f\uff0c\u8bf7\u53d6\u6d88\u4ee5\u4fdd\u6301\u8d26\u672c\u9501\u5b9a\u3002":
        L"If you have not verified everything, cancel to keep the ledger locked.",1,24,339,width-48,24) &&
        place(IDCANCEL,zh?L"\u53d6\u6d88":L"Cancel",1,width-310,380,108,36) &&
        place(IDYES,zh?L"\u8bb0\u5f55\u6838\u5bf9\u7ed3\u679c":L"Record review",1,width-190,380,166,36);
    return ok;
}

inline INT_PTR CALLBACK proc(HWND window,UINT msg,WPARAM w,LPARAM l) {
    try {
        auto data=reinterpret_cast<Dialog*>(GetWindowLongPtrW(window,DWLP_USER));
        if (msg==WM_INITDIALOG) {
            data=reinterpret_cast<Dialog*>(l);
            SetWindowLongPtrW(window,DWLP_USER,l);
            if (!data || !arrange(window,*data,GetDpiForWindow(window))) {
                EndDialog(window,IDCANCEL);
                return TRUE;
            }
            SendMessageW(window,DM_SETDEFID,IDCANCEL,0);
            SetFocus(GetDlgItem(window,edit));
            return FALSE;
        }
        if (!data) return FALSE;
        switch (msg) {
        case WM_DPICHANGED:
            if (!arrange(window,*data,HIWORD(w),reinterpret_cast<const RECT*>(l))) EndDialog(window,IDCANCEL);
            else RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
            return TRUE;
        case WM_CTLCOLORSTATIC: {
            const int id=GetDlgCtrlID(reinterpret_cast<HWND>(l));
            if (id!=title && id!=subtitle) return FALSE;
            HDC dc=reinterpret_cast<HDC>(w);
            SetTextColor(dc,id==title?RGB(236,231,255):RGB(251,206,136));
            SetBkColor(dc,RGB(29,27,39));
            SetDCBrushColor(dc,RGB(29,27,39));
            return reinterpret_cast<INT_PTR>(GetStockObject(DC_BRUSH));
        }
        case WM_COMMAND: {
            const int id=LOWORD(w);
            if ((id>=edit && id<verified && HIWORD(w)==EN_CHANGE) || (id==verified && HIWORD(w)==BN_CLICKED)) {
                EnableWindow(GetDlgItem(window,IDYES),ready(window,*data));
                return TRUE;
            }
            if (id==IDYES) {
                const auto button=GetDlgItem(window,IDYES);
                data->approved=data->action && HIWORD(w)==BN_CLICKED && button==reinterpret_cast<HWND>(l) &&
                    IsWindowEnabled(button) && ready(window,*data);
                EndDialog(window,data->approved?IDYES:IDCANCEL);
                return TRUE;
            }
            if (id!=IDCANCEL && id!=IDOK) return FALSE;
            [[fallthrough]];
        }
        case WM_CLOSE:
            EndDialog(window,IDCANCEL);
            return TRUE;
        }
    } catch (...) {
        EndDialog(window,IDCANCEL);
        return TRUE;
    }
    return FALSE;
}
} // namespace detail

inline bool show(const std::string& user,const std::string& day,const std::string& symbol,bool chinese) {
    if (!detail::displayable(user) || !detail::displayable(day) || !detail::displayable(symbol)) return false;
    detail::Dialog data{user,day,symbol,chinese};
    return DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&detail::layout.dialog,nullptr,
        detail::proc,reinterpret_cast<LPARAM>(&data))==IDYES && data.approved;
}
} // namespace prior_review_dialog
