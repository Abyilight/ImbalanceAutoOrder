#define WIN32_LEAN_AND_MEAN
#ifdef AUTO_LIVE_REDIRECT
#include <windows.h>
#include <shellapi.h>
#include <filesystem>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    wchar_t image[32768]{};
    const DWORD length = GetModuleFileNameW(nullptr, image, static_cast<DWORD>(std::size(image)));
    if (!length || length >= std::size(image)) return 2;
    const auto directory = std::filesystem::path(std::wstring(image, length)).parent_path();
    const auto exe = directory / L"ImbalanceNextLive.exe";
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", exe.c_str(), L"--auto-live",
                                               directory.c_str(), SW_SHOWNORMAL)) > 32) return 0;
    MessageBoxW(nullptr, L"Open ImbalanceNextLive.exe from the same installation.",
                L"Cannot open Imbalance Auto Order Next", MB_OK | MB_ICONERROR);
    return 2;
}
#else
#include "auto_live_panel.h"
#include "close_dialog.h"
#include "auto_live_window.h"
#include "auction_exit.h"
#include "auto_exits.h"
#include "live_schedule.h"
#include "preview_config.h"
#include "ui_theme.h"
#include "symbol_blacklist.h"
#include "input_style.h"
#include "clock_sync.h"
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <objidl.h>
#pragma warning(push, 0)
#include <gdiplus.h>
#pragma warning(pop)
#include <algorithm>
#include <memory>
#include <sstream>
#include <thread>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace auto_live_panel {
// A class is paired as one unit. Pin the source, names and sides as well as
// the number so refresh cannot silently turn a previous choice into a new one.
struct ExitPicks {
    std::array<std::optional<auto_exits::Candidate>,exit_setup::count> picked{};
    std::array<bool,exit_setup::count> seen{};

    void resolve(auto_exits::Snapshot& scan) {
        for (int n=0;n<exit_setup::count;++n) {
            const auto& choices=scan.candidates[n];
            if (!seen[n] && choices.size()==1) picked[n]=choices.front();
            if (!choices.empty()) seen[n]=true;
            if (choices.empty() && !picked[n]) continue;
            const bool match=picked[n] && std::find(choices.begin(),choices.end(),*picked[n])!=choices.end();
            auto_exits::select_candidate(scan,n,match ? picked[n]->id : std::string{});
        }
    }
};

struct ExitProbe {
    std::atomic_bool stop{false};
    std::thread reader;
    auto_exits::Snapshot data,second;
    int close_second=0;
    bool success=false;
};

struct SavedPresets {
    preview_config::Config config;
    std::string encoded;
};

namespace {
constexpr UINT_PTR kExitPoll=1;
constexpr UINT kTakeFeed = WM_APP + 5;
constexpr UINT kSchedule = WM_APP + 6;
constexpr UINT kExitUpdated=WM_APP+9;
#if defined(IMBALANCE_OFFLINE_EXIT_UI) || defined(OFFLINE_UI_CAPTURE)
// Offline UI builds cannot call the real PPro8 reader, even with no fixture installed.
bool (*mock_exit_read)(const std::filesystem::path&,const std::atomic_bool&,int,auto_exits::Snapshot&)=nullptr;
#endif
constexpr wchar_t kClass[] = L"ImbalanceEmbeddedAutoLive";
constexpr UINT kOutput = WM_APP + 1, kFinished = WM_APP + 3, kPath = WM_APP + 4;
enum Id { kSettings = 100, kOpen, kClose, kOpenWindow, kCloseWindow, kTemplateMode, kAmount,
          kStart, kStop, kBrowse, kStrategy, kLogs, kConsole, kLogPath, kStatus, kPpro,
          kBlacklist, kEditBlacklist, kExitReference, kExitResult, kEntrySave, kEntryNote,
          kAuctionExit, kExitDiagnostics, kExitPercent, kMaxPrice, kReserve, kFreshTop, kMetrics, kWarning, kRerank, kImport, kMerge, kExitSetup,
          kRouteLabel, kRouteCheck, kNasdaqLabel, kNyseLabel, kAmexLabel, kExitHint,
          kOrderLimits, kTradeLimits, kRanking, kLimitAction, kLimitWarning, kRealOrders,
    kBudgetTop, kBudgetHint, kMaxMove, kOpen2, kClose2, kOpen2Window, kClose2Window,
    kExitSetup2, kEditingPreset, kPresetBase=160, kDetailBase=170, kRouteBase=250, kExitBase=270 };
enum BlacklistDialogId { kBlacklistInput = 101, kBlacklistError, kBlacklistTitle, kBlacklistHint };
constexpr int kBlacklistHeaderBottom = 54, kBlacklistFooterTop = 197;

void post_text(HWND window, UINT message, std::wstring text) {
    auto copy = std::make_unique<std::wstring>(std::move(text));
    if (PostMessageW(window, message, 0, reinterpret_cast<LPARAM>(copy.get()))) copy.release();
}

class StatusOutput : public std::stringbuf {
public:
    explicit StatusOutput(HWND window) : window_(window) {}
    int sync() override {
        const auto pending = str();
        if (!pending.empty()) post_text(window_, kOutput, panel_language::widen(pending));
        str({});
        return 0;
    }
private:
    HWND window_;
};

std::wstring text(HWND window, int id) {
    const auto child = GetDlgItem(window, id);
    const int length = GetWindowTextLengthW(child);
    std::wstring value(static_cast<size_t>(length) + 1, L'\0');
    value.resize(static_cast<size_t>(GetWindowTextW(child, value.data(), length + 1)));
    return value;
}

std::wstring normalize_window(HWND window, int id, const std::wstring& value) {
    const auto parsed = auto_live_window::parse(value);
    if (!parsed) return {};
    auto normalized = panel_language::widen(auto_live_window::format_time(parsed->start_second) + "-" +
                                            auto_live_window::format_time(parsed->end_second));
    if (normalized != value) SetDlgItemTextW(window, id, normalized.c_str());
    return normalized;
}

// Same palette as the main window (ui_theme.h).
using namespace ui_theme;

HBRUSH well_brush() {
    static const HBRUSH brush = CreateSolidBrush(kWell);
    return brush;
}

Gdiplus::Color gdip_color(COLORREF color, BYTE alpha = 255) {
    return Gdiplus::Color(alpha, GetRValue(color), GetGValue(color), GetBValue(color));
}

void round_rect(Gdiplus::Graphics& g, float left, float top, float right, float bottom, float radius,
                COLORREF fill, COLORREF border, bool stroke = true, BYTE alpha = 255) {
    Gdiplus::GraphicsPath path;
    const float d = radius * 2.0f;
    path.AddArc(left, top, d, d, 180.0f, 90.0f);
    path.AddArc(right - d, top, d, d, 270.0f, 90.0f);
    path.AddArc(right - d, bottom - d, d, d, 0.0f, 90.0f);
    path.AddArc(left, bottom - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
    Gdiplus::SolidBrush brush(gdip_color(fill, alpha));
    g.FillPath(&brush, &path);
    if (stroke) {
        Gdiplus::Pen pen(gdip_color(border), 1.0f);
        g.DrawPath(&pen, &path);
    }
}

// Subtle 1px frame for bordered edits, accented while focused.
LRESULT CALLBACK frame_proc(HWND window, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (message == WM_NCPAINT || message == WM_PAINT) {
        const LRESULT result = DefSubclassProc(window, message, w, l);
        if (HDC dc = GetWindowDC(window)) {
            RECT bounds{};
            GetWindowRect(window, &bounds);
            OffsetRect(&bounds, -bounds.left, -bounds.top);
            const COLORREF color = !IsWindowEnabled(window) ? kLine : GetFocus() == window ? kAccent : kField;
            HBRUSH brush = CreateSolidBrush(color);
            FrameRect(dc, &bounds, brush);
            DeleteObject(brush);
            ReleaseDC(window, dc);
        }
        return result;
    }
    if (message == WM_SETFOCUS || message == WM_KILLFOCUS || message == WM_ENABLE) {
        const LRESULT result = DefSubclassProc(window, message, w, l);
        RedrawWindow(window, nullptr, nullptr, RDW_FRAME | RDW_INVALIDATE | RDW_NOCHILDREN);
        return result;
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, frame_proc, 1);
    return DefSubclassProc(window, message, w, l);
}

// IsDialogMessage may synthesize a button command for Enter. Never enable
// trading from that default action or a bare WM_COMMAND. Require the live
// control's own click notification on mouse or keyboard activation.
LRESULT CALLBACK enable_proc(HWND window, UINT message, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data) {
    if (message == WM_GETDLGCODE && w == VK_RETURN) return DLGC_BUTTON | DLGC_WANTMESSAGE;
    if ((message == WM_KEYDOWN || message == WM_KEYUP || message == WM_CHAR) && w == VK_RETURN) return 0;
    if (message == WM_LBUTTONUP || (message == WM_KEYUP && w == VK_SPACE && GetFocus() == window)) {
        auto& panel = *reinterpret_cast<Panel*>(data);
        panel.enable_action = true;
        const auto result = DefSubclassProc(window, message, w, l);
        panel.enable_action = false;
        return result;
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, enable_proc, id);
    return DefSubclassProc(window, message, w, l);
}
LRESULT CALLBACK hover_proc(HWND window, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) {
    auto* panel = reinterpret_cast<Panel*>(data);
    if (message == WM_MOUSEMOVE && panel->hover != window) {
        if (panel->hover) InvalidateRect(panel->hover, nullptr, FALSE);
        panel->hover = window;
        TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, window, 0};
        TrackMouseEvent(&tracking);
        InvalidateRect(window, nullptr, FALSE);
    } else if (message == WM_MOUSELEAVE && panel->hover == window) {
        panel->hover = nullptr;
        InvalidateRect(window, nullptr, FALSE);
    } else if (message == WM_NCDESTROY) {
        if (panel->hover == window) panel->hover = nullptr;
        RemoveWindowSubclass(window, hover_proc, 2);
    }
    return DefSubclassProc(window, message, w, l);
}

void draw_toggle(const Panel& panel, HWND window, HDC target) {
    RECT rc{};
    GetClientRect(window, &rc);
    if (!RectVisible(target, &rc)) return;
    PaintSurface surface;
    const HDC dc = surface.create(target, rc.right, rc.bottom) ? surface.dc() : target;
    FillRect(dc, &rc, panel.background);
    const bool radio = (GetWindowLongW(window, GWL_STYLE) & BS_TYPEMASK) == BS_AUTORADIOBUTTON;
    const bool on = SendMessageW(window, BM_GETCHECK, 0, 0) == BST_CHECKED;
    const bool disabled = !IsWindowEnabled(window);
    const bool hover = panel.hover == window;
    const float size = 18.0f, top = (rc.bottom - size) / 2.0f;
    {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        const COLORREF border = disabled ? kLine : on ? kAccent : hover ? kAccent : kFieldHover;
        if (radio) {
            Gdiplus::SolidBrush well(gdip_color(kWell));
            Gdiplus::Pen pen(gdip_color(border), 1.0f);
            g.FillEllipse(&well, 0.5f, top + 0.5f, size - 1.0f, size - 1.0f);
            g.DrawEllipse(&pen, 0.5f, top + 0.5f, size - 1.0f, size - 1.0f);
            if (on) {
                Gdiplus::SolidBrush dot(gdip_color(disabled ? kAccentDeep : kAccent));
                g.FillEllipse(&dot, 5.0f, top + 5.0f, 8.0f, 8.0f);
            }
        } else {
            round_rect(g, 0.5f, top + 0.5f, size - 0.5f, top + size - 0.5f, 4.0f,
                       on ? (disabled ? kAccentDeep : kAccent) : kWell, border);
            if (on) {
                Gdiplus::Pen tick(gdip_color(kOnAccent), 2.2f);
                tick.SetLineJoin(Gdiplus::LineJoinRound);
                tick.SetStartCap(Gdiplus::LineCapRound);
                tick.SetEndCap(Gdiplus::LineCapRound);
                const Gdiplus::PointF points[] = {{4.6f, top + 9.4f}, {7.9f, top + 12.6f}, {13.4f, top + 5.8f}};
                g.DrawLines(&tick, points, 3);
            }
        }
        if (GetFocus() == window && !disabled) {
            Gdiplus::Pen ring(gdip_color(kAccent, 120), 1.5f);
            if (radio) g.DrawEllipse(&ring, -1.0f, top - 1.0f, size + 2.0f, size + 2.0f);
            else g.DrawRectangle(&ring, -1.0f, top - 1.0f, size + 2.0f, size + 2.0f);
        }
    }
    wchar_t caption[128]{};
    GetWindowTextW(window, caption, static_cast<int>(std::size(caption)));
    const auto font = reinterpret_cast<HFONT>(SendMessageW(window, WM_GETFONT, 0, 0));
    HGDIOBJ old_font = SelectObject(dc, font ? font : panel.normal);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, disabled ? kDisabled : on ? kInk : kBody);
    RECT text{24, 0, rc.right, rc.bottom};
    DrawTextW(dc, caption, -1, &text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, old_font);
    if (dc != target) BitBlt(target, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
}

// Draws checkboxes and radio buttons with the app palette; Windows would paint
// them with black text, which is unreadable on the dark cards.
LRESULT CALLBACK toggle_proc(HWND window, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) {
    auto* panel = reinterpret_cast<Panel*>(data);
    if (panel->gdiplus) {
        if (message == WM_ERASEBKGND) return 1;
        if (message == WM_PAINT) {
            PAINTSTRUCT paint{};
            const HDC dc = BeginPaint(window, &paint);
            draw_toggle(*panel, window, dc);
            EndPaint(window, &paint);
            return 0;
        }
        if (message == WM_PRINTCLIENT) {
            draw_toggle(*panel, window, reinterpret_cast<HDC>(w));
            return 0;
        }
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, toggle_proc, 3);
    const LRESULT result = DefSubclassProc(window, message, w, l);
    if (message == BM_SETCHECK || message == WM_SETFOCUS || message == WM_KILLFOCUS || message == WM_ENABLE)
        InvalidateRect(window, nullptr, FALSE);
    return result;
}

// Only replace the empty read-only console. As soon as text arrives, the
// native edit owns drawing, scrolling, selection and copying as usual.
LRESULT CALLBACK idle_console(HWND window,UINT message,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR data) {
    if(message==WM_NCDESTROY) RemoveWindowSubclass(window,idle_console,id);
    if((message==WM_PAINT || message==WM_PRINTCLIENT) && GetWindowTextLengthW(window)==0) {
        PAINTSTRUCT ps{};
        HDC dc=message==WM_PAINT?BeginPaint(window,&ps):reinterpret_cast<HDC>(w);
        RECT bounds{};
        GetClientRect(window,&bounds);
        FillRect(dc,&bounds,well_brush());
        const int mid=bounds.bottom/2-15;
        {
            Gdiplus::Graphics g(dc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.TranslateTransform(bounds.right*.5f,static_cast<float>(mid));
            Gdiplus::Pen stroke(gdip_color(kFieldHover),1.5f);
            stroke.SetLineCap(Gdiplus::LineCapRound,Gdiplus::LineCapRound,Gdiplus::DashCapRound);
            g.DrawEllipse(&stroke,-16,-16,32,32);
            g.DrawLine(&stroke,0,-9,0,0);
            g.DrawLine(&stroke,0,0,7,4);
        }
        const auto font=SelectObject(dc,reinterpret_cast<Panel*>(data)->normal);
        SetBkMode(dc,TRANSPARENT);
        SetTextColor(dc,kMuted);
        RECT caption{0,mid+23,bounds.right,mid+53};
        const auto title=panel_language::translate(L"No activity yet");
        DrawTextW(dc,title.c_str(),-1,&caption,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
        SelectObject(dc,font);
        if(message==WM_PAINT) EndPaint(window,&ps);
        return 0;
    }
    const bool was_empty=message==WM_SETTEXT && !GetWindowTextLengthW(window);
    const auto result=DefSubclassProc(window,message,w,l);
    if(message==WM_SETTEXT && (was_empty || !GetWindowTextLengthW(window)))
        InvalidateRect(window,nullptr,TRUE);
    return result;
}


// Keep the file name visible on long paths without shortening the edit's
// value. On focus, give the native read-only edit back its selection/scroll.
LRESULT CALLBACK path_preview(HWND field,UINT msg,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR) {
    if(msg==WM_NCDESTROY) RemoveWindowSubclass(field,path_preview,id);
    if((msg==WM_PAINT || msg==WM_PRINTCLIENT) && GetFocus()!=field) {
        PAINTSTRUCT ps{};
        HDC dc=msg==WM_PAINT?BeginPaint(field,&ps):reinterpret_cast<HDC>(w);
        if(dc) {
            RECT r{};
            GetClientRect(field,&r);
            const auto saved=SaveDC(dc);
            FillRect(dc,&r,well_brush());
            InflateRect(&r,-8,0);
            SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(field,WM_GETFONT,0,0)));
            SetBkMode(dc,TRANSPARENT);
            SetTextColor(dc,IsWindowEnabled(field)?kBody:kDisabled);
            const auto value=text(GetParent(field),kSettings);
            DrawTextW(dc,value.c_str(),-1,&r,DT_NOPREFIX|DT_SINGLELINE|DT_VCENTER|DT_PATH_ELLIPSIS|DT_END_ELLIPSIS);
            RestoreDC(dc,saved);
        }
        if(msg==WM_PAINT) EndPaint(field,&ps);
        return 0;
    }
    return DefSubclassProc(field,msg,w,l);
}

HWND control(Panel& panel, const wchar_t* cls, const wchar_t* caption, DWORD style,
             int x, int y, int w, int h, int id = 0, bool headline = false) {
    const bool is_button = std::wstring_view(cls) == L"BUTTON";
    const auto button_type = style & BS_TYPEMASK;
    const bool drawn_button = is_button && button_type != BS_AUTOCHECKBOX && button_type != BS_AUTORADIOBUTTON;
    if (drawn_button) style = (style & ~BS_TYPEMASK) | BS_OWNERDRAW;
    const bool single_edit=std::wstring_view(cls)==L"EDIT" && !(style & ES_MULTILINE);
    const HWND child=CreateWindowExW(0,cls,caption,WS_CHILD | WS_VISIBLE | (single_edit ? style & ~WS_BORDER : style),x,y,w,h,
        panel.window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    if (std::wstring_view(cls) == L"STATIC" || is_button)
        panel.captions.set(child, caption);
    SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(headline ? panel.title : panel.normal), TRUE);
    if (drawn_button) SetWindowSubclass(child, hover_proc, 2, reinterpret_cast<DWORD_PTR>(&panel));
    if (is_button && !drawn_button) {
        SetWindowSubclass(child, hover_proc, 2, reinterpret_cast<DWORD_PTR>(&panel));
        SetWindowSubclass(child, toggle_proc, 3, reinterpret_cast<DWORD_PTR>(&panel));
    }
    if (std::wstring_view(cls) == L"EDIT" && (style & WS_VSCROLL)) dark_style(child, L"DarkMode_Explorer");
    if (std::wstring_view(cls) == L"EDIT") {
        SendMessageW(child, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(8, 8));
        if (style & WS_BORDER) {
            if(id==kSettings) SetWindowSubclass(child,path_preview,24,0);
            if(single_edit) SetWindowSubclass(child,input_style::inset,20,0);
            else SetWindowSubclass(child,frame_proc,1,0);
            SetWindowPos(child, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }
    }
    return child;
}

void set_font(HWND child, HFONT font) {
    if (child && font) SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
}

void label(Panel& panel, const wchar_t* caption, int x, int y, int width) {
    set_font(control(panel, L"STATIC", caption, SS_NOPREFIX, x, y, width, 20), panel.label);
}

void edit(Panel& panel, int id, const wchar_t* caption, int x, int y, int width, int limit) {
    const auto field = control(panel, L"EDIT", caption, WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, x, y, width, 29, id);
    SendMessageW(field, EM_SETLIMITTEXT, static_cast<WPARAM>(limit), 0);
}

bool checked(HWND window, int id) {
    return SendDlgItemMessageW(window, id, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

void checkbox(Panel& panel, int id, const wchar_t* caption, int x, int y, int width, int height=29) {
    control(panel, L"BUTTON", caption, BS_AUTOCHECKBOX | WS_TABSTOP, x, y, width, height, id);
}

void button(Panel& panel, int id, const wchar_t* caption, int x, int y, int width) {
    const auto child = control(panel, L"BUTTON", caption, WS_TABSTOP | BS_PUSHBUTTON, x, y, width, 31, id);
    if (id == kStart) SetWindowSubclass(child, enable_proc, 4, reinterpret_cast<DWORD_PTR>(&panel));
}

bool uses_main_strategy(const Panel& panel) {
    const auto default_file = panel.directory / L"preview_settings.ini";
    return _wcsicmp(text(panel.window, kSettings).c_str(), default_file.c_str()) == 0;
}

void preview_entry_limits(Panel& panel) {
    const HWND note = GetDlgItem(panel.window, kEntryNote);
    if (!note) return;
    if (!uses_main_strategy(panel)) {
        panel.captions.set(note,L"Entry fields are for the main strategy; this run uses the chosen file.");
        return;
    }
    if (!panel.entry_auction || !IsWindowEnabled(GetDlgItem(panel.window,kEntryPct))) {
        panel.captions.set(note,L"Save before arming. Entry uses the smaller cushion when both are positive.");
        return;
    }
    const auto parse = [&](int id, double& value) {
        std::string input;
        for (const wchar_t ch : text(panel.window,id)) {
            if (ch > 127) return false;
            input.push_back(static_cast<char>(ch));
        }
        return market::number(market::trim(input), value);
    };
    simulation::Settings settings;
    market::Row ref;
    ref.auction = panel.entry_auction;
    const bool valid = parse(kEntryPct,settings.cushion_pct) && parse(kEntryAbsolute,settings.cushion_abs);
    const auto cap_text=text(panel.window,kMaxMove);
    const auto cap=cap_text.empty() ? std::optional<long long>{0} :
        auto_live::parse_usd(cap_text,100*auto_live::kPriceScale-1);
    const auto limit = [&](const char* side) -> std::wstring {
        ref.side = side;
        double price = 0;
        if (!valid || !cap || !simulation::price_for(ref,settings,price,simulation::CushionRule::live_entry,
                static_cast<double>(*cap)/auto_live::kPriceScale))
            return panel_language::simplified_chinese ? L"\u62e6\u622a" : L"BLOCK";
        wchar_t buf[40]{};
        swprintf_s(buf,L"%.8f",price);
        std::wstring result(buf);
        while (result.size() > result.find(L'.')+3 && result.back()==L'0') result.pop_back();
        return result;
    };
    const bool zh = panel_language::simplified_chinese;
    const auto line = panel_language::widen(panel.exit_symbol) +
        (zh ? L"    \u8bd5\u7b97    \u4e70\u5165  " : L"    Preview    Buy  ") + limit("B") +
        (zh ? L"    \u5356\u7a7a  " : L"    Short  ") + limit("S") +
        (zh ? L"    |    \u542f\u52a8\u524d\u4fdd\u5b58\u3002\u53cc\u7f13\u51b2\u53d6\u5c0f\u3002" : L"    |    Save before arming. Dual cushions: smaller.");
    panel.captions.set(note,line);
}

// Keep the three market selectors independent and in the canonical market order.
constexpr struct MarketControls {
    const char* venue;
    int label, route;
    int moo, loo, moc, loc;
} kMarkets[] = {
    {"NASDAQ", kNasdaqLabel, kNasdaqRoute, kOpenMoo, kOpenLoo, kCloseMoc, kCloseLoc},
    {"NYSE",   kNyseLabel, kNyseRoute, kNyMoo, kNyLoo, kNyMoc, kNyLoc},
    {"AMEX",   kAmexLabel, kAmexRoute, kAmMoo, kAmLoo, kAmMoc, kAmLoc}
};

// Stable IDs for the original first-period controls. Each additional cell
// has its own HWND; changing one row never copies settings into another.
struct Slot {
    int index, enabled, time, method;
    const wchar_t* title;
    const wchar_t* initial;
    bool opening() const { return index<2; }
    bool second() const { return index%2!=0; }
    int preset() const { return kPresetBase+index; }
    int detail() const { return kDetailBase+index; }
    int route(const MarketControls& row) const {
        return kRouteBase+index*3+static_cast<int>(&row-kMarkets);
    }
    int exit_id(const MarketControls& row,bool limit) const {
        if (second()) return kExitBase+static_cast<int>(&row-kMarkets)*4+(opening()?0:2)+(limit?1:0);
        return opening() ? (limit ? row.loo : row.moo) : (limit ? row.loc : row.moc);
    }
};
constexpr Slot kSlots[]={
    {0,kOpen,kOpenWindow,kOpenEntryType,L"Open 1",L"09:25:00-09:28:00"},
    {1,kOpen2,kOpen2Window,kOpen2EntryType,L"Open 2",L"09:28:00-09:30:00"},
    {2,kClose,kCloseWindow,kCloseEntryType,L"Close 1",L"15:50:00-15:55:00"},
    {3,kClose2,kClose2Window,kClose2EntryType,L"Close 2",L"15:55:00-16:00:00"}
};

std::wstring preset_name(size_t index) { return L"#"+std::to_wstring(index+1); }

const preview_config::Strategy* saved_preset(const Panel& panel,const Slot& slot) {
    if (!panel.presets) return nullptr;
    const auto i=SendDlgItemMessageW(panel.window,slot.preset(),CB_GETCURSEL,0,0);
    const auto& config=panel.presets->config;
    if (i<0 || static_cast<size_t>(i)>=config.strategies.size() ||
        text(panel.window,slot.preset())!=preset_name(i)) return nullptr;
    return &config.strategies[i];
}

std::string slot_market(const Panel& panel,const Slot& slot) {
    const auto* strategy=saved_preset(panel,slot);
    return strategy ? strategy->filter.market : std::string{};
}

void show_preset_details(Panel& panel,const Slot& slot) {
    const auto* strategy=saved_preset(panel,slot);
    std::wstring description;
    if (!strategy && checked(panel.window,slot.enabled)) {
        description=panel_language::translate(L"Save or import a strategy first.");
    } else if (strategy && checked(panel.window,slot.enabled)) {
        const auto& filter=strategy->filter;
        description=panel_language::widen(filter.market)+L"  /  "+
            (filter.side.empty()?panel_language::translate(L"Any"):panel_language::widen(filter.side))+
            L"  /  "+panel_language::widen(strategy->shares)+(panel_language::simplified_chinese?L" \u80a1":L" sh")+
            L"  /  Top "+std::to_wstring(filter.top_n)+L"  /  "+
            panel_language::widen(strategy->pct+"%  $"+strategy->absolute);
    }
    SetDlgItemTextW(panel.window,slot.detail(),description.c_str());
}

void populate_presets(Panel& panel,bool reset) {
    for (const auto& slot:kSlots) {
        const auto combo=GetDlgItem(panel.window,slot.preset());
        const auto previous=SendMessageW(combo,CB_GETCURSEL,0,0);
        SendMessageW(combo,CB_RESETCONTENT,0,0);
        if (!panel.presets) continue;
        const auto& config=panel.presets->config;
        for (size_t i=0;i<config.strategies.size();++i) {
            if (SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(preset_name(i).c_str()))!=
                static_cast<LRESULT>(i)) {
                SendMessageW(combo,CB_RESETCONTENT,0,0);
                break;
            }
        }
        SendMessageW(combo,CB_SETCURSEL,reset ? config.selected : previous,0);
    }
}

constexpr struct DayRoute {
    const wchar_t* caption;
    const char* flag;
} kDayRoutes[] = {
    {L"None",nullptr},
    {L"ARCA / ARCX","ARCA_ARCX"},
    {L"EDGA / ROUT","EDGA_ROUT"},
    {L"EDGX / ROUT","EDGX_ROUT"},
    {L"NSDQ / NSDQ","NSDQ_NSDQ"}
};

int route_index(HWND window,int id) {
    const auto index=SendDlgItemMessageW(window,id,CB_GETCURSEL,0,0);
    // Do not silently map a malformed or partially populated list to a different route.
    return index>0 && index<static_cast<int>(std::size(kDayRoutes)) &&
        text(window,id)==kDayRoutes[index].caption ? static_cast<int>(index) : 0;
}

void populate_routes(HWND window,int id,bool per_slot=false) {
    const auto combo=GetDlgItem(window,id);
    const auto selected=SendMessageW(combo,CB_GETCURSEL,0,0);
    SendMessageW(combo,CB_RESETCONTENT,0,0);
    for (int i=0;i<static_cast<int>(std::size(kDayRoutes));++i) {
        const auto title=i ? std::wstring(kDayRoutes[i].caption) :
            panel_language::translate(per_slot ? L"Market default" : kDayRoutes[i].caption);
        if (SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(title.c_str()))!=i) {
            SendMessageW(combo,CB_RESETCONTENT,0,0);
            return;
        }
    }
    SendMessageW(combo,CB_SETCURSEL,selected,0);
}

struct EntryMethod {
    const wchar_t* caption;
    const char* tif;
};
constexpr EntryMethod kEntryMethods[]={{L"Limit DAY","DAY"},{L"Limit IOC","IOC"}};

void populate_entry_methods(HWND window,int id,bool initial=false) {
    const auto combo=GetDlgItem(window,id);
    const auto pos=initial ? 0 : SendMessageW(combo,CB_GETCURSEL,0,0);
    SendMessageW(combo,CB_RESETCONTENT,0,0);
    const auto& methods=kEntryMethods;
    for (int i=0;i<static_cast<int>(std::size(methods));++i) {
        const auto title=panel_language::translate(methods[i].caption);
        if (SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(title.c_str()))!=i) {
            SendMessageW(combo,CB_RESETCONTENT,0,0);
            return;
        }
    }
    SendMessageW(combo,CB_SETCURSEL,pos,0);
}

std::optional<std::string> entry_method(HWND window,bool opening,bool second=false) {
    const auto& slot=kSlots[(opening?0:2)+(second?1:0)];
    if (!checked(window,slot.enabled)) return std::string{};
    const int id=slot.method;
    const auto pos=SendDlgItemMessageW(window,id,CB_GETCURSEL,0,0);
    const auto& methods=kEntryMethods;
    if (pos<0 || pos>=static_cast<int>(std::size(methods)) ||
        text(window,id)!=panel_language::translate(methods[pos].caption)) return std::nullopt;
    return methods[pos].tif;
}

// Scrolling the surrounding pane must not change a collapsed trading selector.
LRESULT CALLBACK route_combo(HWND combo,UINT msg,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR) {
    if (msg==WM_NCDESTROY) RemoveWindowSubclass(combo,route_combo,id);
    if (msg==WM_MOUSEWHEEL && !SendMessageW(combo,CB_GETDROPPEDSTATE,0,0))
        return SendMessageW(GetParent(combo),msg,w,l);
    return DefSubclassProc(combo,msg,w,l);
}

std::optional<std::string> selected_route(const Panel& panel,const Slot* slot=nullptr) {
    const auto selection=slot ? slot_market(panel,*slot) : panel.route_market;
    if (!market::live_selection(selection)) return std::nullopt;
    std::string routes;
    for (const auto& row : kMarkets) {
        if (!market::includes_market(selection,row.venue)) continue;
        int id=row.route;
        if (slot) {
            const int cell=slot->route(row);
            if (!GetDlgItem(panel.window,cell)) return std::nullopt;
            if (SendDlgItemMessageW(panel.window,cell,CB_GETCURSEL,0,0)!=0) id=cell;
            else if (text(panel.window,cell)!=panel_language::translate(L"Market default")) return std::nullopt;
        }
        const auto index=route_index(panel.window,id);
        if (!index) return std::nullopt;
        if (!routes.empty()) routes += ',';
        if (row.venue != selection) routes += std::string(row.venue) + ":";
        routes += kDayRoutes[index].flag;
    }
    if (routes.empty()) return std::nullopt;
    return routes;
}

bool routes_ready(const Panel& panel) {
    bool chosen=false;
    for (const auto& slot:kSlots) if (checked(panel.window,slot.enabled)) {
        chosen=true;
        if (!selected_route(panel,&slot) || !entry_method(panel.window,slot.opening(),slot.second())) return false;
    }
    return chosen || selected_route(panel).has_value();
}

struct Auctions {
    exit_setup::Selection required{};
    bool any=false;
    bool cover_allowed=false,side_mismatch=false;
    std::optional<auto_live_window::Window> windows[2];
    bool second;
    const Slot& closing_slot() const { return kSlots[second?3:2]; }
    explicit Auctions(const Panel& panel,bool late=false) : second(late) {
        const auto& open=kSlots[second?1:0];
        const auto& close=closing_slot();
        const auto closing_method=entry_method(panel.window,false,second);
        int n=0;
        for (const auto& row : kMarkets) {
            for (const int id : {open.exit_id(row,false),open.exit_id(row,true),
                                 close.exit_id(row,false),close.exit_id(row,true)}) {
                required[n]=checked(panel.window,id);
                any|=required[n];
                ++n;
            }
        }
        if (any) {
            windows[0]=auto_live_window::parse(text(panel.window,open.time));
            windows[1]=auto_live_window::parse(text(panel.window,close.time));
        }
        // The board cannot grant cover-only eligibility. Require saved S and, for
        // the main strategy, a matching visible side. Capture rechecks the file.
        const auto* strategy=saved_preset(panel,close);
        if (strategy && required[3] && !required[2] &&
            (closing_method=="DAY" || closing_method=="IOC") &&
            market::live_selection(strategy->filter.market) && market::includes_market(strategy->filter.market,"NASDAQ")) {
            const bool saved_short=strategy->filter.side=="S";
            side_mismatch=uses_main_strategy(panel) && strategy==&panel.presets->config.strategies[panel.presets->config.selected] &&
                (panel.main_short_only && panel.main_short_only())!=saved_short;
            cover_allowed=saved_short && !side_mismatch;
        }
    }
    auto_exits::Snapshot& scan(Panel& panel) const {
        return second ? panel.exit_probe->second : panel.exit_probe->data;
    }
    std::shared_ptr<ExitPicks>& picks(Panel& panel) const {
        return second ? panel.second_exit_picks : panel.exit_picks;
    }
};

bool exit_busy(const Panel& panel) {
    return panel.exit_probe && panel.exit_probe->reader.joinable();
}

// Only read the result on the UI thread after joining the reader.
std::wstring read_status(const Panel& panel) {
    const bool zh=panel_language::simplified_chinese;
    if (exit_busy(panel)) return zh ? L"\u6b63\u5728\u8bfb\u53d6 PPro8 \u7ade\u4ef7\u6a21\u677f..." : L"Reading PPro8 auction templates...";
    if (panel.exit_probe && panel.exit_probe->success && panel.exit_probe->data.error.empty()) return {};
    if (panel.exit_probe && panel.exit_probe->data.error=="profile")
        return zh ? L"\u65e0\u6cd5\u552f\u4e00\u8bc6\u522b PPro8 \u5b9e\u76d8\u914d\u7f6e\u3002\u8bf7\u68c0\u67e5\u5b9e\u76d8\u7a97\u53e3\u540e\u91cd\u65b0\u8bfb\u53d6\u3002" :
                    L"Cannot identify a unique PPro8 Live profile. Check the Live window and refresh.";
    if (panel.exit_probe && panel.exit_probe->data.error=="changed")
        return zh ? L"\u8bfb\u53d6\u671f\u95f4 PPro8 \u914d\u7f6e\u6709\u53d8\u52a8\u3002\u8bf7\u91cd\u65b0\u8bfb\u53d6\u3002" : L"PPro8 changed during the read. Refresh to check again.";
    return zh ? L"\u65e0\u6cd5\u8bfb\u53d6 PPro8 \u7ade\u4ef7\u6a21\u677f\u3002\u8bf7\u68c0\u67e5 PPro8 \u540e\u91cd\u65b0\u8bfb\u53d6\u3002" :
                L"PPro8 auction templates unavailable. Check PPro8 and refresh.";
}

std::wstring template_issue(const auto_exits::Snapshot& scan,int n,const Auctions& modes,int close_second) {
    const bool zh=panel_language::simplified_chinese;
    const auto& selected=modes.required;
    const auto& status=scan.status[n];
    if (status=="unselected" && n==3 && selected[n] && !modes.cover_allowed &&
        !scan.candidates[n].empty() && std::all_of(scan.candidates[n].begin(),scan.candidates[n].end(),
            [](const auto& item){return item.sides=="BC";}))
        return zh ? L"\u7f3a\u5c11\u666e\u901a Sell\uff0c\u4e0d\u80fd\u81ea\u52a8\u5e73\u591a\u3002" :
                    L"No plain Sell for long exits. See Auction types for alternatives.";
    if (status=="unselected") return zh ? L"\u8bf7\u5728\u7ade\u4ef7\u6a21\u677f\u5217\u8868\u4e2d\u9009\u62e9\u7c7b\u522b\u3002" :
                                        L"Choose a class from the auction template list.";
    if (status=="missing") return zh ? L"PPro8 \u4e2d\u672a\u627e\u5230\u6b64\u7c7b\u578b\u7684\u6a21\u677f\u3002" : L"No PPro8 templates for this type.";
    if (selected[n] && auto_exits::cover_available(scan,n)) {
        if (selected[2]) return zh ? L"MOC + LOC \u5e73\u4ed3\u9700\u8981\u666e\u901a Sell \u548c Buy\uff0c\u4e0d\u80fd\u53ea\u7528 Buy\u3002" :
                                    L"MOC + LOC exits need ordinary Sell and Buy, not Buy alone.";
        if (modes.side_mismatch) return zh ? L"\u5f53\u524d\u65b9\u5411\u4e0e\u5df2\u4fdd\u5b58\u7b56\u7565\u4e0d\u7b26\u3002\u8bf7\u6838\u5bf9\u7b56\u7565\u540e\u4fdd\u5b58\u3002" :
                                            L"Check the strategy side and save it. Current and saved settings must match.";
        if (!modes.cover_allowed) return zh ? L"\u4e0d\u9650\u65b9\u5411\u6216\u4e70\u5165\u9700\u666e\u901a Sell \u5e73\u591a\u3002Sell->Short \u4ec5\u7528\u4e8e\u8fdb\u573a\u3002\u8bf7\u68c0\u67e5 PPro8 \u6a21\u677f\u3002" :
            L"Any/Buy needs ordinary Sell + Buy to exit. Sell->Short is entry only. Check PPro8.";
        if (!scan.pid || scan.user.empty() || !auto_exits::valid_generation(scan.generation) ||
            exit_setup::seconds(scan.rows[n])!=auto_exits::cutoff(n,close_second))
            return zh ? L"\u8bf7\u91cd\u65b0\u8bfb\u53d6 PPro8 \u914d\u7f6e\u548c\u622a\u6b62\u65f6\u95f4\u3002" : L"Refresh the PPro8 profile and cutoff.";
        return {};
    }
    if (status=="preset_only") return zh ? L"\u5185\u7f6e\u9884\u8bbe\u53ea\u6709 Buy \u548c Sell->Short\uff0c\u7f3a\u5c11\u666e\u901a Sell\u3002" :
                                          L"Built-in preset has Buy and Sell->Short, not regular Sell.";
    if (status=="preset_many") return zh ? L"\u6709\u591a\u9879\u5185\u7f6e\u9884\u8bbe\uff0c\u4f46\u6ca1\u6709\u666e\u901a Sell\u3002\u4ec5\u4f9b\u67e5\u770b\u3002" :
                                          L"Multiple presets without regular Sell. View only.";
    if (status=="no_sell") {
        if (scan.rows[n][1].empty())
            return zh ? L"\u53ea\u6709 Sell->Short\uff0c\u7f3a\u5c11\u5e73\u591a\u7684 Sell \u548c\u56de\u8865\u7684 Buy\u3002" :
                        L"Only Sell->Short found. Missing both Sell and Buy to close.";
        return zh ? L"\u5356\u51fa\u4fa7\u53ea\u6709 Sell->Short\uff0c\u4e0d\u80fd\u4ee3\u66ff\u5e73\u591a\u7684 Sell\u3002" :
                    L"Only Sell->Short on the sell side. Cannot use it to close.";
    }
    if (status=="no_buy") return zh ? L"\u7f3a\u5c11\u4e70\u5165\u56de\u8865\u7684 Buy \u6a21\u677f\u3002" : L"Missing Buy to cover a short position.";
    if (status=="unbound" && !scan.rows[n][1].empty() && scan.rows[n][0].empty())
        return zh ? L"\u53ea\u6709\u56de\u8865\u7684 Buy\uff0c\u7f3a\u5c11\u5e73\u591a\u7684 Sell\u3002" : L"Buy only. Missing Sell to close a long position.";
    if (status=="unbound") return zh ? L"\u6b64\u5e02\u573a\u6ca1\u6709\u914d\u5bf9\u7684\u5e73\u4ed3\u6a21\u677f\u3002" : L"No matched template pair for this market.";
    if (status=="ambiguous") return zh ? L"\u6709\u591a\u7ec4\u51b2\u7a81\u7684\u6a21\u677f\uff0c\u65e0\u6cd5\u81ea\u52a8\u9009\u62e9\u3002" : L"Conflicting matches. Cannot choose a unique pair.";
    if (status!="ready") return zh ? L"\u6a21\u677f\u683c\u5f0f\u4e0d\u53d7\u652f\u6301\u3002" : L"Unsupported template format.";
    const auto& rows=scan.rows;
    using exit_setup::Error;
    switch (exit_setup::check(n,rows[n]).error) {
    case Error::none: break;
    case Error::sell: return zh ? L"\u5e73\u591a\u7684 Sell \u6a21\u677f\u65e0\u6548\u3002" : L"Invalid Sell template for closing a long position.";
    case Error::buy: return zh ? L"\u56de\u8865\u7684 Buy \u6a21\u677f\u65e0\u6548\u3002" : L"Invalid Buy template for covering a short position.";
    case Error::route: return zh ? L"\u4e24\u4fa7\u7684\u7f51\u5173\u6216\u76ee\u7684\u5730\u4e0d\u4e00\u81f4\u3002" : L"Gateway or destination mismatch.";
    case Error::cutoff: return zh ? L"\u65e0\u6cd5\u786e\u5b9a\u622a\u6b62\u65f6\u95f4\u3002" : L"Cannot determine the cutoff.";
    default: return zh ? L"\u672a\u627e\u5230\u5b8c\u6574\u7684\u6a21\u677f\u5bf9\u3002" : L"No complete template pair.";
    }
    if (n%2 && selected[n] && selected[n-1] && scan.status[n-1]=="ready") {
        exit_setup::Selection pair{};
        pair[n]=pair[n-1]=true;
        if (exit_setup::first_issue(rows,pair,close_second).error==Error::sequence)
            return zh ? L"\u9650\u4ef7\u622a\u6b62\u4e0d\u665a\u4e8e\u5e02\u4ef7\u622a\u6b62\uff0c\u65e0\u6cd5\u5207\u6362\u3002\u8bf7\u53ea\u9009\u4e00\u79cd\u3002" :
                        L"Limit cutoff is not later than market cutoff. Select just one type.";
    }
    return {};
}

std::wstring row_issue(const auto_exits::Snapshot& scan,int n,const Auctions& modes,int close_second) {
    const auto issue=template_issue(scan,n,modes,close_second);
    // A dual selection may legitimately start after the market leg expired.
    if (!issue.empty() || !modes.required[n] || (n%2==0 && modes.required[n+1])) return issue;
    const auto& window=modes.windows[n%4/2];
    if (!window) return {};
    const bool zh=panel_language::simplified_chinese;
    const auto end=exit_setup::deadline(scan.rows,n,close_second);
    if (window->start_second>=end)
        return panel_language::widen(auto_live_window::format_time(end))+
            (zh ? L" ET \u622a\u6b62\u3002\u65f6\u6bb5\u8d77\u70b9\u4e0d\u65e9\u4e8e\u622a\u6b62\u65f6\u95f4\uff0c\u8bf7\u68c0\u67e5\u65f6\u6bb5\u6216\u59d4\u6258\u7c7b\u578b\u3002"
                : L" ET cutoff. Window starts at or after cutoff. Check the window or order type.");
    static const int reserve=auto_live::Plan{}.exit_reserve_sec;
    const auto last=(std::min)(window->end_second,end);
    if (last-window->start_second<=reserve)
        return panel_language::widen(auto_live_window::format_time(last))+
            (zh ? L" ET \u524d\u9700\u8981\u8d85\u8fc7 " : L" ET. Allow more than ")+std::to_wstring(reserve)+
            (zh ? L" \u79d2\u4ee5\u9884\u7559\u5e73\u4ed3\u65f6\u95f4\u3002" : L" s before this deadline for the exit reserve.");
    return {};
}
int setup_close_for_click(const Panel& panel,SYSTEMTIME et) {
    // Mirror the checked venue legs, including manual exits that can run
    // longer than another venue in the same slot. No order names are needed.
    std::vector<auto_live::Plan> legs;
    for (const auto& slot:kSlots) if (checked(panel.window,slot.enabled)) {
        const auto selection=slot_market(panel,slot);
        const auto time=auto_live_window::parse(text(panel.window,slot.time));
        if (!time || !market::live_selection(selection)) { legs.clear(); break; }
        for (const auto& row:kMarkets) if (market::includes_market(selection,row.venue)) {
            auto& leg=legs.emplace_back();
            leg.opening=slot.opening();
            leg.window=*time;
            leg.filter.market=row.venue;
            const bool limit=checked(panel.window,slot.exit_id(row,true));
            leg.exit.requested=limit || checked(panel.window,slot.exit_id(row,false));
            if (leg.exit.requested)
                leg.exit_kind=slot.opening() ? (limit ? "LOO" : "MOO") : (limit ? "LOC" : "MOC");
        }
    }
    return live_schedule::target_session(et,legs) ? live_schedule::close_second(et) : exchange_calendar::kClose * 60;
}

int setup_close_second(const Panel& panel) {
    SYSTEMTIME utc{},et{};
    GetSystemTime(&utc);
    std::string day,error;
    if (trading_ledger::eastern_time(utc,et,day,error)) return setup_close_for_click(panel,et);
    return exchange_calendar::kClose * 60; // Display only. No verified date blocks startup.
}

// The probe owns its inputs, never references controls, and cannot arm orders.
// Poll the thread handle without waiting; no cross-thread window calls during shutdown.
void begin_exit_read(Panel& panel,int close_second) {
    if (panel.closing || panel.worker.joinable() || exit_busy(panel)) return;
    panel.exit_probe.reset();
    try {
        auto probe=std::make_shared<ExitProbe>();
        probe->close_second=close_second;
        panel.exit_probe=probe;
        if (!SetTimer(panel.window,kExitPoll,40,nullptr)) return;
        probe->reader=std::thread([probe,directory=panel.directory] {
            try {
#if defined(IMBALANCE_OFFLINE_EXIT_UI) || defined(OFFLINE_UI_CAPTURE)
                probe->success=mock_exit_read && mock_exit_read(directory,probe->stop,probe->close_second,probe->data);
#else
                probe->success=auto_exits::read(directory,probe->stop,probe->close_second,probe->data);
#endif
            } catch (...) { probe->success=false; }
        });
    } catch (...) { KillTimer(panel.window,kExitPoll); }
}

// The route check validates entries only. An unrelated incomplete exit should
// block arming, not prevent a read-only check of an otherwise valid entry.
std::wstring auction_issue(const Panel& panel,const Auctions& modes) {
    for (int n=0;n<exit_setup::count;++n) if (modes.required[n]) {
        const auto& slot=kSlots[(n%4<2?0:2)+(modes.second?1:0)];
        const auto selection=slot_market(panel,slot);
        if (!market::live_selection(selection) || !market::includes_market(selection,kMarkets[n/4].venue))
            return panel_language::widen(exit_setup::scope(n))+L"   "+panel_language::translate(slot.title)+L"   "+
                panel_language::translate(L"Exit market not in preset. Restore the preset or clear this exit.");
    }
    if (const auto issue=read_status(panel); !issue.empty()) return issue;
    const auto& probe=*panel.exit_probe;
    for (int n=0;n<exit_setup::count;++n) {
        if (!modes.required[n]) continue;
        const auto error=row_issue(modes.second?probe.second:probe.data,n,modes,probe.close_second);
        if (!error.empty())
            return panel_language::widen(exit_setup::scope(n)) + L"   " +
                panel_language::translate(kSlots[(n%4<2?0:2)+(modes.second?1:0)].title)+L"   "+error;
    }
    return {};
}

constexpr wchar_t kLimitActionText[]=L"At any trade limit, stop new orders and try to cancel this run's open orders, including exits.";
constexpr wchar_t kShareConflictText[]=L"Entry shares exceed the fill cap. No resizing. At a limit, stop and try to cancel this run's orders, including exits.";

// Preview the initial ceiling only. The runner uses remaining funds and the
// actual cushioned limit; it never changes the operator's size to fit.
std::wstring budget_hint(HWND window,long long shares) {
    const bool zh=panel_language::simplified_chinese;
    const auto amount=text(window,kAmount);
    const auto ceiling=text(window,kMaxPrice);
    const auto fill=text(window,kFillUsd);
    const auto money=[](long long units) {return L"$"+panel_language::widen(auto_live::format_usd(units,true));};
    const auto quantity=std::to_wstring(shares)+(zh ? L" \u80a1" : shares==1 ? L" share" : L" shares");
    std::optional<long long> price;
    if (!ceiling.empty()) {
        price=auto_live::parse_usd(ceiling,auto_live::kMaxPriceUnits);
        if (!price) return zh ? L"\u8bf7\u6838\u5bf9\u6bcf\u80a1\u4ef7\u683c\u4e0a\u9650\uff0c\u6700\u591a\u516b\u4f4d\u5c0f\u6570\u3002" : L"Check the per-share cap. Use up to eight decimals.";
    }
    if (amount.empty()) {
        // Show the cost of one order without ever increasing a spending limit.
        if (price && shares>0 && shares<=auto_live::kMaxTotalUnits / *price)
            return money(*price)+(zh ? L"/\u80a1 x " : L"/share x ")+quantity+L" = "+money(*price*shares)+
                (zh ? L"\u3002\u8bf7\u586b\u5199\u672c\u8f6e\u4e0b\u5355\u603b\u989d\u3002" : L". Enter the run total.");
        return zh ? L"\u586b\u5199\u672c\u8f6e\u4e0b\u5355\u603b\u989d\u540e\u663e\u793a\u6bcf\u80a1\u9650\u4ef7\u4e0a\u9650\u3002\u53ef\u8f93\u5165\u5c0f\u6570\u3002" :
                    L"Enter the run total in USD (e.g. 50.25) to preview the per-share cap.";
    }
    const auto total=auto_live::parse_usd(amount);
    if (!total) return panel_language::translate(auto_live::order_total_error);
    if (!fill.empty() && !auto_live::parse_usd(fill)) return panel_language::translate(auto_live::fill_total_error);
    if (shares<=0) return zh ? L"\u8bf7\u6838\u5bf9\u8fdb\u573a\u80a1\u6570\u3002" : L"Check entry shares.";
    const auto units=auto_live::entry_ceiling(*total,shares,price);
    const auto run=zh ? L"\u672c\u8f6e\u603b\u989d "+money(*total) : money(*total)+L" total";
    if (units<auto_live::kPriceScale/100)
        return run+(zh ? L"  |  \u6bcf\u80a1\u4e0a\u9650\u4f4e\u4e8e $0.01\uff0c\u65e0\u6cd5\u8fdb\u573a\u3002" : L"  |  Per-share cap below $0.01. No entry fits.");
    const bool capped=price && *price < *total/shares;
    const auto basis=capped ? run+L", "+quantity+(zh ? L"  |  " : L"  |  Price cap: ")
                            : run+L" / "+quantity+L" = ";
    const bool budget=checked(window,kBudgetTop);
    const auto preview=basis+money(units)+(zh ? L"/\u80a1\u4e0a\u9650" : L"/share max");
    if (preview.size()>64)
        return preview+(zh ? (budget ? L"  |  \u9884\u7b97\u4f18\u5148" : L"  |  \u6392\u540d\u4f18\u5148")
                           : (budget ? L"  |  Budget first." : L"  |  Top N first."));
    return preview+
        (zh ? (budget ? L"   |   \u9884\u7b97\u4f18\u5148\uff0c\u540e\u7eed\u53ef\u9012\u8865" : L"   |   \u5148\u53d6\u524d N \u540d\uff0c\u8d85\u9884\u7b97\u4e0d\u9012\u8865")
            : (budget ? L"   |   Budget first. Lower ranks can move up." : L"   |   Top N first. No backfill."));
}

void update_limit_notes(Panel& panel,const Auctions& modes) {
    const auto field=GetDlgItem(panel.window,kLimitAction);
    if (!field) return;
    const bool main=uses_main_strategy(panel);
    const auto shares=main ? exit_setup::ascii(text(panel.window,kEntryShares)) : panel.saved_shares;
    long long qty=0,cap=0;
    if (!market::integer(shares,qty) || qty>1000000000LL) qty=0;
    long long largest=0,smallest=0;
    for (const auto& slot:kSlots) if (checked(panel.window,slot.enabled)) {
        const auto* saved=saved_preset(panel,slot);
        if (!saved) continue;
        long long count=qty;
        if (!main || saved!=&panel.presets->config.strategies[panel.presets->config.selected])
            if (!market::integer(saved->shares,count)) continue;
        largest=(std::max)(largest,count);
        smallest=smallest ? (std::min)(smallest,count) : count;
    }
    if (largest) qty=largest;
    const auto prefix=largest!=smallest && auto_live::parse_usd(text(panel.window,kAmount)) ?
        panel_language::translate(L"Largest order: ") : std::wstring{};
    panel.captions.set(GetDlgItem(panel.window,kBudgetHint),
        panel.live_budget.empty() ? prefix+budget_hint(panel.window,qty) : panel.live_budget);
    panel.share_limit_warning=market::integer(exit_setup::ascii(text(panel.window,kFillShares)),cap) && cap>0 &&
                              (qty>cap || (qty==cap && (modes.any || Auctions(panel,true).any)));
    panel.captions.set(field,!panel.share_limit_warning ? kLimitActionText : qty>cap ? kShareConflictText :
        L"One full entry hits the share cap. Stop new orders and try to cancel this run's open orders, including exits.");
}
// Preview only. The runner independently resolves the selected templates again.
void exit_hint(Panel& panel) {
    const auto hint=GetDlgItem(panel.window,kExitHint);
    if (!hint || panel.worker.joinable() || panel.closing) return;
    if (panel.clock_syncing) {
        EnableWindow(GetDlgItem(panel.window,kStart),FALSE);
        EnableWindow(GetDlgItem(panel.window,kRouteCheck),FALSE);
        return;
    }
    const Auctions modes(panel),late(panel,true);
    update_limit_notes(panel,modes);
    const bool zh=panel_language::simplified_chinese;
    std::wstring message;
    panel.second_exit_issue=false;
    if (modes.any || late.any) {
        const int close_second=setup_close_second(panel);
        if (!panel.exit_probe || panel.exit_probe->close_second!=close_second)
            begin_exit_read(panel,close_second);
        if (modes.any) message=auction_issue(panel,modes);
        if (message.empty() && late.any) {
            message=auction_issue(panel,late);
            panel.second_exit_issue=!message.empty();
        }
    } else if (!exit_busy(panel) && !panel.exit_dialog) {
        panel.exit_probe.reset();
    }
    panel.exit_issue=!message.empty();
    if (!panel.exit_issue) message=(modes.any || late.any)
        ? (zh ? L"\u5df2\u5339\u914d\u6240\u9009 PPro8 \u7ade\u4ef7\u6a21\u677f\u3002\u542f\u7528\u524d\u5c06\u91cd\u65b0\u6838\u5bf9\uff0c\u4ea4\u6613\u6743\u9650\u4ecd\u9700\u786e\u8ba4\u3002"
              : L"PPro8 auction templates matched. Rechecked before arming; verify trading permissions.")
        : (zh ? L"\u7ade\u4ef7\u5e73\u4ed3\u5df2\u5173\u95ed\u3002\u52fe\u9009\u540e\u81ea\u52a8\u8bfb\u53d6 PPro8 \u6a21\u677f\uff1b\u672a\u52fe\u9009\u65f6\u9700\u81ea\u884c\u7ba1\u7406\u6301\u4ed3\u3002"
              : L"Auction exits off. Check a type to read PPro8 templates, or manage positions manually.");
    if (!panel.exit_issue) {
        const bool cover1=modes.cover_allowed && auto_exits::cover_available(modes.scan(panel),3);
        const bool cover2=late.cover_allowed && auto_exits::cover_available(late.scan(panel),3);
        if (cover1 || cover2) {
            const auto names=(cover1 ? panel_language::translate(kSlots[2].title) : std::wstring{})+
                (cover1 && cover2 ? L" + " : L"")+(cover2 ? panel_language::translate(kSlots[3].title) : std::wstring{});
            message=panel_language::widen(exit_setup::scope(3))+L"   "+names+L"   "+
                panel_language::translate(L"Short entries only; LOC Buy to cover");
        }
    }
    SetWindowTextW(hint,message.c_str());
    const bool ready=!exit_busy(panel) && routes_ready(panel);
    EnableWindow(GetDlgItem(panel.window,kRouteCheck),ready);
    EnableWindow(GetDlgItem(panel.window,kStart),!panel.exit_issue && ready);
    if (const HWND setup=GetDlgItem(panel.window,kExitSetup)) InvalidateRect(setup,nullptr,FALSE);
    if (const HWND setup=GetDlgItem(panel.window,kExitSetup2)) InvalidateRect(setup,nullptr,FALSE);
}

void show_routes(Panel& panel, bool running) {
    const auto window = panel.window;
    bool supported = market::live_selection(panel.route_market);
    const bool ready = routes_ready(panel);
    if (running) {
        EnableWindow(GetDlgItem(window, kStart),FALSE);
        EnableWindow(GetDlgItem(window, kRouteCheck),FALSE);
    }
    EnableWindow(GetDlgItem(window, kExitSetup), !running);
    EnableWindow(GetDlgItem(window, kExitSetup2), !running);
    for (const auto& slot:kSlots) show_preset_details(panel,slot);
    for (const auto& row : kMarkets) {
        bool selected=market::live_selection(panel.route_market) && market::includes_market(panel.route_market,row.venue);
        for (const auto& slot:kSlots) {
            const auto market=slot_market(panel,slot);
            const bool eligible=checked(window,slot.enabled) && market::live_selection(market) &&
                                market::includes_market(market,row.venue);
            selected|=eligible;
            EnableWindow(GetDlgItem(window,slot.route(row)),!running && eligible);
            for (int id:{slot.exit_id(row,false),slot.exit_id(row,true)}) {
                // Disabling a whole slot drops its choices. A preset change is
                // not permission to drop an exit from a still-enabled slot.
                if (!checked(window,slot.enabled) && !running) CheckDlgButton(window,id,BST_UNCHECKED);
                const bool retained=checked(window,id);
                selected|=retained;
                EnableWindow(GetDlgItem(window,id), !running && (eligible || retained));
            }
        }
        supported|=selected;
        EnableWindow(GetDlgItem(window,row.label),selected);
        EnableWindow(GetDlgItem(window,row.route), !running && selected);
    }
    if (!running) exit_hint(panel);
    panel.captions.set(GetDlgItem(window, kTemplateMode), !supported
        ? L"Select NASDAQ, NYSE or AMEX in Board filters. UNKNOWN is view only."
        : !ready ? L"Select an entry route for each active market before checking or arming."
        : L"DAY may remain open. IOC cancels the unfilled balance. Check orders and positions in PPro8.");
}

void refresh_routes(Panel& panel, bool reset = false) {
    if (panel.worker.joinable() || !GetDlgItem(panel.window, kRouteCheck)) return;
    const auto file = text(panel.window, kSettings);
    size_t preset = 0;
    std::string market;
    preview_config::Config config;
    std::string error;
    const bool loaded=preview_config::load(file,config,error)==preview_config::LoadResult::loaded;
    if (uses_main_strategy(panel) && panel.main_market) {
        market=panel.main_market(preset);
    } else if (loaded) {
        preset=config.selected;
        market=config.strategies[preset].filter.market;
    }
    const auto* saved=loaded && preset==config.selected && market==config.strategies[preset].filter.market ?
        &config.strategies[preset] : nullptr;
    panel.route_side=saved ? saved->filter.side : std::string{};
    panel.saved_shares=saved ? saved->shares : std::string{};
    const bool changed=reset || panel.route_file!=file || panel.route_preset!=preset ||
        panel.route_market!=market || loaded!=static_cast<bool>(panel.presets) ||
        (loaded && panel.presets->config.strategies.size()!=config.strategies.size());
    if (changed) {
        if (!Auctions(panel).any) panel.exit_picks.reset();
        if (!Auctions(panel,true).any) panel.second_exit_picks.reset();
        for (const auto& slot:kSlots)
            SendDlgItemMessageW(panel.window,slot.method,CB_SETCURSEL,0,0);
        for (const auto& row : kMarkets) {
            SendDlgItemMessageW(panel.window,row.route,CB_SETCURSEL,0,0);
            for (const auto& slot:kSlots)
                SendDlgItemMessageW(panel.window,slot.route(row),CB_SETCURSEL,0,0);
        }
    }
    panel.presets=loaded ? std::make_shared<SavedPresets>(SavedPresets{config,preview_config::encode(config)}) : nullptr;
    populate_presets(panel,changed);
    SetDlgItemTextW(panel.window,kEditingPreset,uses_main_strategy(panel) ? preset_name(preset).c_str() : L"--");
    panel.route_file = file;
    panel.route_preset = preset;
    panel.route_market = market;
    show_routes(panel, false);
}

void active(Panel& panel, bool running) {
    if (!running) panel.live_budget.clear();
    for (int id : {kSettings, kAmount, kMaxPrice, kMaxMove, kFreshTop, kBrowse, kEditBlacklist,
                   kBudgetTop, kImport, kMerge, kStart})
        EnableWindow(GetDlgItem(panel.window, id), !running);
    for (int id : {kUseOrderCap, kFillShares, kFillSymbols})
        EnableWindow(GetDlgItem(panel.window, id), !running);
    EnableWindow(GetDlgItem(panel.window,kFillUsd), !running && !panel.independent_fill_usd);
    const bool main_strategy = uses_main_strategy(panel);
    for (const int id : {kEntryShares, kEntryOpenCap, kEntryCloseCap, kEntryPct, kEntryAbsolute})
        EnableWindow(GetDlgItem(panel.window, id), !running && main_strategy);
    EnableWindow(GetDlgItem(panel.window, kEntrySave), !running && main_strategy && panel.save_strategy);
    preview_entry_limits(panel);
    for (const auto& slot:kSlots) {
        EnableWindow(GetDlgItem(panel.window,slot.enabled),!running);
        for (int id:{slot.time,slot.method,slot.preset()})
            EnableWindow(GetDlgItem(panel.window,id),!running && checked(panel.window,slot.enabled));
    }
    EnableWindow(GetDlgItem(panel.window, kStop), running && !panel.stop);
    show_routes(panel, running);
}

// Use the panel's contrast for prompts and the linked amount. Never put
// placeholder text into an edit value. The native edit still owns input.
LRESULT CALLBACK limit_edit_proc(HWND field,UINT msg,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR) {
    if (msg==WM_NCDESTROY) RemoveWindowSubclass(field,limit_edit_proc,id);
    if ((msg==WM_PAINT || msg==WM_PRINTCLIENT) && GetFocus()!=field) {
        const bool linked=GetDlgCtrlID(field)==kFillUsd && !IsWindowEnabled(field) &&
                          checked(GetParent(field),kUseOrderCap);
        wchar_t display[64]{};
        const bool empty=GetWindowTextLengthW(field)==0;
        if (linked && !empty) GetWindowTextW(field,display,static_cast<int>(std::size(display)));
        else if (empty) SendMessageW(field,EM_GETCUEBANNER,reinterpret_cast<WPARAM>(display),std::size(display));
        if (*display) {
            PAINTSTRUCT ps{};
            HDC dc=msg==WM_PAINT ? BeginPaint(field,&ps) : reinterpret_cast<HDC>(w);
            RECT rc{};
            GetClientRect(field,&rc);
            const int saved=SaveDC(dc);
            FillRect(dc,&rc,well_brush());
            SetBkMode(dc,TRANSPARENT);
            SetTextColor(dc,empty ? kMuted : kAccentHover);
            SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(field,WM_GETFONT,0,0)));
            InflateRect(&rc,-8,0);
            DrawTextW(dc,display,-1,&rc,DT_LEFT|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
            RestoreDC(dc,saved);
            if (msg==WM_PAINT) EndPaint(field,&ps);
            return 0;
        }
    }
    return DefSubclassProc(field,msg,w,l);
}

constexpr struct LimitTip { int id; const wchar_t* en; const wchar_t* zh; } limit_tips[]={
    {kEntryPct,L"Entry: when both cushions are positive, use the smaller change from AucPx, then round to cents. Exit rules are unchanged.",
        L"\u8fdb\u573a\uff1a\u4e24\u9879\u5747\u4e3a\u6b63\u65f6\uff0c\u53d6 AucPx \u7684\u8f83\u5c0f\u7f13\u51b2\uff0c\u518d\u6309\u7f8e\u5206\u53d6\u6574\u3002\u5e73\u4ed3\u89c4\u5219\u4e0d\u53d8\u3002"},
    {kEntryAbsolute,L"With 0% the fixed dollar cushion acts alone. It can be large for low-priced stocks. Example: $0.50 + min(2%, $0.20) = $0.51.",
        L"\u767e\u5206\u6bd4\u4e3a 0 \u65f6\u53ea\u7528\u56fa\u5b9a\u7f13\u51b2\uff0c\u4f4e\u4ef7\u80a1\u504f\u79bb\u53ef\u80fd\u5f88\u5927\u3002\u4f8b\uff1a$0.50 + min(2%, $0.20) = $0.51\u3002"},
    {kMaxMove,L"Optional for this run. Block entries if the rounded limit moves more than this % from AucPx. Not a broker price guarantee.",
        L"\u4ec5\u672c\u6b21\u3002\u8fdb\u573a\u9650\u4ef7\u53d6\u6574\u540e\u504f\u79bb AucPx \u8d85\u8fc7\u6b64\u767e\u5206\u6bd4\u5219\u4e0d\u4e0b\u5355\u3002\u7559\u7a7a\u4e0d\u9650\u3002"},
    {kAmount,L"USD for all entry orders this run, including unfilled orders. $50.25 for 10 shares allows $5.025 per share.",
        L"\u672c\u8f6e\u6240\u6709\u8fdb\u573a\u59d4\u6258\u7684\u603b\u989d\uff08\u7f8e\u5143\uff09\uff0c\u672a\u6210\u4ea4\u7684\u59d4\u6258\u4e5f\u8ba1\u5165\u3002\u603b\u989d $50.25\uff0c\u4e70\u5356 10 \u80a1\u65f6\u6bcf\u80a1\u6700\u591a $5.025\u3002"},
    {kMaxPrice,L"USD per share after the cushion. Enter 50 for $50 per share. The remaining run total also applies.",
        L"\u7f13\u51b2\u540e\u7684\u6bcf\u80a1\u9650\u4ef7\u4e0a\u9650\uff08\u7f8e\u5143\uff09\u3002\u586b 50 \u8868\u793a\u6bcf\u80a1 $50\uff0c\u540c\u65f6\u4ecd\u53d7\u672c\u8f6e\u5269\u4f59\u4e0b\u5355\u603b\u989d\u9650\u5236\u3002"},
    {kFillUsd,L"Total USD actually filled this run, including partial fills. Decimals are allowed, e.g. 50.25.",
        L"\u672c\u8f6e\u5b9e\u9645\u6210\u4ea4\u603b\u989d\uff08\u7f8e\u5143\uff09\uff0c\u542b\u90e8\u5206\u6210\u4ea4\u3002\u53ef\u4ee5\u8f93\u5165\u5c0f\u6570\uff0c\u4f8b\u5982 50.25\u3002"},
    {kUseOrderCap,L"Changing the order total also updates the trade limit. Uncheck to set it separately.",
        L"\u4fee\u6539\u4e0b\u5355\u603b\u989d\u65f6\uff0c\u6210\u4ea4\u603b\u989d\u4e0a\u9650\u4e5f\u4f1a\u8ddf\u7740\u53d8\u3002\u53d6\u6d88\u52fe\u9009\u53ef\u5355\u72ec\u8bbe\u7f6e\u3002"},
    {kFillShares,L"Counts filled entry shares across stocks. It does not reduce the order size.",
        L"\u7d2f\u8ba1\u6240\u6709\u80a1\u7968\u7684\u8fdb\u573a\u6210\u4ea4\u80a1\u6570\u3002\u6210\u4ea4\u540e\u624d\u68c0\u67e5\uff0c\u4e0d\u4f1a\u7f29\u51cf\u4e0b\u5355\u80a1\u6570\u3002"},
    {kFillSymbols,L"Count each stock once, even if it trades several times.",
        L"\u540c\u4e00\u53ea\u80a1\u7968\u6210\u4ea4\u591a\u6b21\uff0c\u4e5f\u53ea\u7b97\u4e00\u53ea\u3002"},
    {kFreshTop,L"Skip old or invalid quotes. Lower-ranked stocks can move up.",
        L"\u6392\u540d\u65f6\u8df3\u8fc7\u8fc7\u671f\u6216\u65e0\u6548\u884c\u60c5\uff0c\u6392\u5728\u540e\u9762\u7684\u80a1\u7968\u53ef\u4ee5\u9012\u8865\u3002"},
    {kRerank,L"Skip the order if the stock has dropped out of the top N.",
        L"\u4e0b\u5355\u524d\u518d\u67e5\u4e00\u6b21\u3002\u80a1\u7968\u8dcc\u51fa\u524d N \u540d\u5c31\u8df3\u8fc7\u3002"},
    {kBudgetTop,L"Exclude orders above the remaining budget or per-share cap before ranking. Lower-ranked stocks can move up.",
        L"\u6392\u540d\u524d\u6392\u9664\u8d85\u51fa\u5269\u4f59\u4e0b\u5355\u603b\u989d\u6216\u6bcf\u80a1\u4e0a\u9650\u7684\u80a1\u7968\uff0c\u540e\u9762\u7684\u80a1\u7968\u53ef\u9012\u8865\u3002"}
};

void create_limit_tips(Panel& panel) {
    panel.limit_tips=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,nullptr,
        WS_POPUP|TTS_ALWAYSTIP|TTS_NOPREFIX,0,0,0,0,panel.window,nullptr,GetModuleHandleW(nullptr),nullptr);
    if (!panel.limit_tips) return;
    SendMessageW(panel.limit_tips,TTM_SETMAXTIPWIDTH,0,320);
    for (const auto& tip:limit_tips) {
        TOOLINFOW tool{};
        tool.cbSize=sizeof(tool);
        tool.hwnd=panel.window;
        tool.uFlags=TTF_SUBCLASS|TTF_IDISHWND;
        tool.uId=reinterpret_cast<UINT_PTR>(GetDlgItem(panel.window,tip.id));
        tool.lpszText=LPSTR_TEXTCALLBACKW;
        SendMessageW(panel.limit_tips,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tool));
    }
}

void limit_hints(HWND window) {
    const int fields[]={kAmount,kMaxPrice,kMaxMove,kFillUsd,kFillShares,kFillSymbols};
    for (const int id : fields) {
        const auto cue=panel_language::translate(id==kAmount ? L"Required" :
            id==kFillUsd && checked(window,kUseOrderCap) ? L"Linked" : L"No limit");
        SendDlgItemMessageW(window,id,EM_SETCUEBANNER,0,reinterpret_cast<LPARAM>(cue.c_str()));
        InvalidateRect(GetDlgItem(window,id),nullptr,FALSE);
    }
}

void create_controls(Panel& panel) {
    Gdiplus::GdiplusStartupInput startup;
    if (Gdiplus::GdiplusStartup(&panel.gdiplus, &startup, nullptr) != Gdiplus::Ok) panel.gdiplus = 0;
    panel.background = CreateSolidBrush(kCard);
    panel.soft = CreateSolidBrush(kSoft);
    panel.section = interface_font(16,FW_SEMIBOLD);
    panel.label = interface_font(13);
    panel.note = interface_font(13);
    panel.mono = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                             CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
    const auto section=[&](const wchar_t* name,int x,int y,int width) {
        set_font(control(panel,L"STATIC",name,SS_NOPREFIX|SS_CENTERIMAGE,x,y,width,26),panel.section);
    };
    section(L"Strategy file for this run",34,2,430);
    set_font(control(panel, L"STATIC", L"NOT ARMED", SS_OWNERDRAW, 474, 10, 284, 30, kStatus), panel.label);
    set_font(control(panel, L"STATIC", L"", SS_NOPREFIX, 34, 29, 435, 21, kPpro), panel.note);
    const auto preset = panel.directory / L"preview_settings.ini";
    control(panel, L"EDIT", preset.c_str(), WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL | ES_READONLY,
            24, 56, 369, 29, kSettings);
    button(panel, kImport, L"Import...", 403, 55, 106);
    button(panel, kBrowse, L"Browse...", 520, 55, 92);
    button(panel, kStrategy, L"Open filters...", 622, 55, 136);

    section(L"Editing preset",50,99,135);
    set_font(control(panel,L"STATIC",L"",SS_NOPREFIX|SS_CENTERIMAGE,186,99,48,26,kEditingPreset),panel.section);
    label(panel,L"Market CntPx",236,103,101);
    set_font(control(panel,L"STATIC",L"",SS_NOPREFIX | SS_ENDELLIPSIS,341,103,264,20,kExitReference),panel.note);
    button(panel, kEntrySave, L"Save strategy", 620, 97, 138);
    const struct { const wchar_t* caption; const wchar_t* initial; int id,width; } fields[] = {
        {L"Entry shares", L"100", kEntryShares,114}, {L"Open cap (1+2)", L"5", kEntryOpenCap,119},
        {L"Close cap (1+2)", L"5", kEntryCloseCap,119}, {L"Cushion %", L"0", kEntryPct,108},
        {L"Cushion $", L"0", kEntryAbsolute,108}, {L"Max move %", L"", kMaxMove,116},
    };
    int x = 24;
    for (const auto& field : fields) {
        label(panel, field.caption, x, 134, field.width);
        edit(panel,field.id,field.initial,x,155,field.width,field.id==kMaxMove?auto_live::kUsdChars+1:24);
        x+=field.width+10;
    }
    set_font(control(panel, L"STATIC", L"", SS_NOPREFIX, 24, 191, 734, 20, kEntryNote), panel.note);
    const auto selector=[&](int id,int left,int top,int width,int height) {
        const auto combo=control(panel,L"COMBOBOX",L"",WS_TABSTOP|WS_VSCROLL|CBS_DROPDOWNLIST|CBS_HASSTRINGS,
                                 left,top,width,height,id);
        dark_style(combo,L"DarkMode_Explorer");
        SendMessageW(combo,CB_SETITEMHEIGHT,static_cast<WPARAM>(-1),23);
        SendMessageW(combo,CB_SETITEMHEIGHT,0,25);
        SetWindowSubclass(combo,input_style::combo_face,21,kCard);
        SetWindowSubclass(combo,route_combo,22,0);
        return combo;
    };

    section(L"Trading windows (Eastern time)",825,2,383);
    label(panel,L"Window",796,31,79);
    label(panel,L"Start - end",879,31,151);
    label(panel,L"Preset",1036,31,65);
    label(panel,L"Entry",1108,31,100);
    for (const auto& slot:kSlots) {
        const int top=53+slot.index*54;
        checkbox(panel,slot.enabled,slot.title,796,top,80);
        edit(panel,slot.time,slot.initial,879,top,151,64);
        set_font(GetDlgItem(panel.window,slot.time),panel.mono);
        SendDlgItemMessageW(panel.window,slot.time,EM_SETCUEBANNER,0,reinterpret_cast<LPARAM>(slot.initial));
        selector(slot.preset(),1036,top,66,280);
        selector(slot.method,1108,top,100,125);
        populate_entry_methods(panel.window,slot.method,true);
        set_font(control(panel,L"STATIC",L"",SS_NOPREFIX|SS_ENDELLIPSIS,798,top+31,410,20,slot.detail()),panel.note);
    }
    label(panel,L"Symbol blacklist",796,276,142);
    control(panel, L"EDIT", L"", WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL | ES_READONLY,
            942,271,266,29,kBlacklist);
    button(panel,kMerge,L"Merge list...",942,306,125);
    button(panel,kEditBlacklist,L"Edit blacklist...",1077,306,131);

    // Keep the two dollar totals aligned. Only executions count toward trade limits.
    set_font(control(panel,L"STATIC",L"Order limits",SS_NOPREFIX,24,238,104,24,kOrderLimits),panel.section);
    label(panel,L"Run total ($)",133,240,92);
    // One extra character beyond the parser limit: overlong pastes must not
    // silently become a shorter, valid dollar amount.
    edit(panel,kAmount,L"",229,235,102,auto_live::kUsdChars+1);
    label(panel,L"Per share ($)",344,240,91);
    edit(panel,kMaxPrice,L"",436,235,98,auto_live::kUsdChars+1);

    set_font(control(panel,L"STATIC",L"Trade limits",SS_NOPREFIX,24,281,104,24,kTradeLimits),panel.section);
    label(panel,L"Fill total ($)",133,283,92);
    edit(panel,kFillUsd,L"",229,278,102,auto_live::kUsdChars+1);
    checkbox(panel,kUseOrderCap,L"Same as order total",344,278,190);
    label(panel,L"Shares",133,323,92);
    edit(panel,kFillShares,L"",229,318,102,32);
    label(panel,L"Stocks",344,323,91);
    edit(panel,kFillSymbols,L"",436,318,98,32);
    for (const int id:std::initializer_list<int>{kAmount,kMaxPrice,kMaxMove,kFillUsd,kFillShares,kFillSymbols})
        SetWindowSubclass(GetDlgItem(panel.window,id),limit_edit_proc,23,0);
    limit_hints(panel.window);

    set_font(control(panel,L"STATIC",L"Stock ranking",SS_NOPREFIX,562,233,196,24,kRanking),panel.section);
    checkbox(panel,kFreshTop,L"Use recent quotes only",562,262,196,25);
    checkbox(panel,kRerank,L"Recheck before ordering",562,292,196,25);
    CheckDlgButton(panel.window,kRerank,BST_CHECKED);
    EnableWindow(GetDlgItem(panel.window,kRerank),FALSE);
    checkbox(panel,kBudgetTop,L"Rank within budget",562,322,196,25);
    create_limit_tips(panel);
    set_font(control(panel,L"STATIC",L"",SS_NOPREFIX,24,361,734,20,kBudgetHint),panel.note);
    set_font(control(panel,L"STATIC",kLimitActionText,
                     SS_NOPREFIX,24,384,734,20,kLimitAction),panel.note);
    set_font(control(panel,L"STATIC",L"Trades can exceed limits. Stop ends monitoring but does not cancel orders or close positions.",
                     SS_NOPREFIX,24,407,734,20,kLimitWarning),panel.note);

    set_font(control(panel,L"STATIC",L"Entry route",SS_NOPREFIX|SS_CENTERIMAGE,24,434,135,26,kRouteLabel),panel.section);
    for (const auto& slot:kSlots) {
        const int left=174+slot.index*148;
        section(slot.title,left,434,76);
        label(panel,L"+ exit",left+80,439,60);
    }
    int y = 464;
    for (const auto& row : kMarkets) {
        set_font(control(panel,L"STATIC",panel_language::widen(row.venue).c_str(),SS_NOPREFIX,24,y,132,20,row.label),panel.label);
        set_font(selector(row.route,24,y+21,136,196),panel.label);
        populate_routes(panel.window,row.route);
        for (const auto& slot:kSlots) {
            const int left=174+slot.index*148;
            set_font(selector(slot.route(row),left,y,140,196),panel.label);
            populate_routes(panel.window,slot.route(row),true);
            checkbox(panel,slot.exit_id(row,false),slot.opening()?L"MOO":L"MOC",left,y+28,70,24);
            checkbox(panel,slot.exit_id(row,true),slot.opening()?L"LOO":L"LOC",left+72,y+28,68,24);
        }
        y += 56;
    }
    set_font(control(panel,L"STATIC",L"",SS_NOPREFIX | SS_ENDELLIPSIS,24,635,734,20,kExitHint),panel.note);
    set_font(control(panel,L"STATIC",L"",SS_NOPREFIX,24,655,734,20,kTemplateMode),panel.note);
    set_font(control(panel,L"STATIC",L"",SS_NOPREFIX | SS_ENDELLIPSIS,24,675,734,20,kWarning),panel.label);
    button(panel, kRouteCheck, L"Check route", 24, 701, 115);
    button(panel, kExitSetup, L"Exits 1...", 146, 701, 90);
    button(panel, kExitSetup2, L"Exits 2...", 243, 701, 90);
    set_font(control(panel, L"STATIC", L"Real orders", SS_CENTER | SS_CENTERIMAGE | SS_NOPREFIX,
                     337, 701, 101, 31, kRealOrders), panel.section);
    button(panel, kStart, L"Enable live", 442, 701, 164);
    button(panel, kStop, L"Stop new orders", 616, 701, 142);
    section(L"Feed telemetry",825,352,343);
    set_font(control(panel,L"STATIC",L"No active feed metrics",SS_NOPREFIX,796,382,412,94,kMetrics),panel.mono);
    section(L"Run activity",825,491,224);
    button(panel,kLogs,L"Open logs",1070,489,138);
    set_font(control(panel,L"EDIT",L"",WS_VSCROLL|ES_MULTILINE|ES_AUTOVSCROLL|ES_READONLY|
                     WS_TABSTOP,802,535,400,169,kConsole),panel.mono);
    SetWindowSubclass(GetDlgItem(panel.window,kConsole),idle_console,17,reinterpret_cast<DWORD_PTR>(&panel));
    set_font(control(panel, L"EDIT", L"", ES_READONLY | ES_AUTOHSCROLL | WS_TABSTOP, 796, 710, 410, 25, kLogPath),
             panel.note);
    refresh_routes(panel, true);
    active(panel, false);
}

std::wstring edit_lines(const std::wstring& input) {
    std::wstring line;
    for (wchar_t ch : panel_language::translate(input)) {
        if (ch == L'\n' && (line.empty() || line.back() != L'\r')) line += L'\r';
        line += ch;
    }
    return line;
}

void append(Panel& panel, const std::wstring& input) {
    const HWND field = GetDlgItem(panel.window, kConsole);
    if (panel.activity.size() > 50000) {
        panel.activity = L"Earlier activity is available in the audit file.\n";
        SetWindowTextW(field, edit_lines(panel.activity).c_str());
    }
    panel.activity += input;
    const auto line = edit_lines(input);
    SendMessageW(field, EM_SETSEL, static_cast<WPARAM>(-1), static_cast<LPARAM>(-1));
    SendMessageW(field, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(line.c_str()));
}

void show_blacklist(Panel& panel, const symbol_blacklist::List& symbols) {
    panel.displayed_blacklist.reset();
    const auto canonical=auto_live_runtime::blacklist_text(symbols);
    const auto value=panel_language::widen(canonical);
    if (SetDlgItemTextW(panel.window,kBlacklist,value.c_str()) && text(panel.window,kBlacklist)==value)
        panel.displayed_blacklist=canonical;
}

void load_blacklist(Panel& panel) {
    symbol_blacklist::LockedList blacklist;
    panel.displayed_blacklist.reset();
    if (blacklist.open(panel.directory / symbol_blacklist::kFileName, false))
        show_blacklist(panel,blacklist.symbols);
    if (!panel.displayed_blacklist)
        append(panel, L"Cannot read the symbol blacklist. No order is armed.\n");
}

bool check_displayed_blacklist(Panel& panel) {
    // Do not even start a worker for an already stale view. The worker checks
    // again under its own run-long lock in case the file changes after this.
    symbol_blacklist::LockedList saved;
    if (!saved.open(panel.directory / symbol_blacklist::kFileName,false)) {
        panel.displayed_blacklist.reset();
        append(panel,L"Cannot read the symbol blacklist. No order is armed.\n");
        return false;
    }
    if (GetDlgItem(panel.window,kBlacklist) && auto_live_runtime::same_blacklist(panel.displayed_blacklist,saved) &&
        text(panel.window,kBlacklist)==panel_language::widen(*panel.displayed_blacklist)) return true;
    show_blacklist(panel,saved.symbols);
    append(panel,panel_language::widen(auto_live_runtime::blacklist_change_notice)+L"\n");
    if (!panel.review) {
        panel.outcome=auto_live_runtime::StartOutcome::blacklist_changed;
        panel.captions.set(GetDlgItem(panel.window,kStatus),L"BLACKLIST CHANGED");
        panel.exit_color=kWarnText;
        panel.captions.set(GetDlgItem(panel.window,kWarning),panel_language::widen(auto_live_runtime::blacklist_change_notice));
    }
    return false;
}

struct SymbolListEditor {
    Panel& panel;
    std::wstring initial;
    std::string* filter = nullptr;
    bool loaded = true;
};

void paint_button(const Panel& panel, const DRAWITEMSTRUCT& item);

bool save_symbol_list(HWND dialog, SymbolListEditor& editor) {
    std::string input;
    for (wchar_t ch : text(dialog, kBlacklistInput))
        input += ch <= 127 ? static_cast<char>(ch) : '?';
    symbol_blacklist::List symbols;
    std::string filter;
    size_t invalid_line = 0;
    const bool valid = editor.filter ? market::normalize_symbol_filter(input, filter, invalid_line)
                                     : symbol_blacklist::parse_editor(input, symbols, invalid_line);
    if (!valid) {
        const auto field = GetDlgItem(dialog, kBlacklistInput);
        if (invalid_line) {
            const auto start = SendMessageW(field, EM_LINEINDEX, invalid_line - 1, 0);
            const auto end = start + SendMessageW(field, EM_LINELENGTH, static_cast<WPARAM>(start), 0);
            SendMessageW(field, EM_SETSEL, static_cast<WPARAM>(start), end);
            SendMessageW(field, EM_SCROLLCARET, 0, 0);
        }
        const auto message = invalid_line
            ? panel_language::translate(editor.filter ? L"Use one symbol fragment on line "
                                                       : L"Use one symbol with .NQ, .NY or .AM on line ") +
                std::to_wstring(invalid_line) + L"."
            : panel_language::translate(editor.filter ? L"The symbol filter list is too long."
                                                       : L"The symbol blacklist is too long.");
        SetDlgItemTextW(dialog, kBlacklistError, message.c_str());
        SetFocus(field);
        return false;
    }
    if (editor.filter) {
        *editor.filter = std::move(filter);
        return true;
    }
    if (!symbol_blacklist::save(editor.panel.directory / symbol_blacklist::kFileName, symbols)) {
        SetDlgItemTextW(dialog, kBlacklistError, panel_language::translate(
            L"Cannot save the blacklist. Stop any active auto live run and check file access.").c_str());
        return false;
    }
    show_blacklist(editor.panel, symbols);
    append(editor.panel, L"Symbol blacklist saved.\n");
    return true;
}

void paint_blacklist_background(HWND window, HDC dc, const Panel& panel) {
    RECT client{};
    GetClientRect(window, &client);
    FillRect(dc, &client, panel.soft);
    RECT header{0, 0, 0, kBlacklistHeaderBottom};
    RECT footer{0, kBlacklistFooterTop, 0, 0};
    RECT accent{16, 12, 18, 29};
    MapDialogRect(window, &header);
    MapDialogRect(window, &footer);
    MapDialogRect(window, &accent);
    header.right = footer.right = client.right;
    footer.bottom = client.bottom;
    FillRect(dc, &header, panel.background);
    FillRect(dc, &footer, panel.background);
    const auto brush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    const auto previous = SetDCBrushColor(dc, kAccent);
    FillRect(dc, &accent, brush);
    SetDCBrushColor(dc, kLine);
    const RECT header_line{0, header.bottom - 1, client.right, header.bottom};
    const RECT footer_line{0, footer.top, client.right, footer.top + 1};
    FillRect(dc, &header_line, brush);
    FillRect(dc, &footer_line, brush);
    SetDCBrushColor(dc, previous);
}

INT_PTR CALLBACK symbol_list_dialog_proc(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_INITDIALOG) {
        auto& editor = *reinterpret_cast<SymbolListEditor*>(l);
        SetWindowLongPtrW(window, DWLP_USER, l);
        SetWindowTextW(window, panel_language::translate(editor.filter ? L"Edit symbol filters" : L"Edit symbol blacklist").c_str());
        const auto add = [&](const wchar_t* cls, const std::wstring& caption, DWORD style, int id, RECT rect, HFONT font) {
            MapDialogRect(window, &rect);
            const auto child = CreateWindowExW(0, cls, caption.c_str(), WS_CHILD | WS_VISIBLE | style,
                rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, window,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
            set_font(child, font);
            return child;
        };
        const auto& panel = editor.panel;
        add(L"STATIC", panel_language::translate(editor.filter ? L"Symbol contains" : L"Symbol blacklist"), SS_NOPREFIX,
            kBlacklistTitle, {24, 8, 284, 31}, panel.title);
        add(L"STATIC", panel_language::translate(editor.filter ? L"One fragment per line. A match on any line passes."
            : L"One symbol per line. Include the market: .NQ, .NY or .AM."),
            SS_NOPREFIX, kBlacklistHint, {16, 35, 284, 51}, panel.note);
        add(L"STATIC", panel_language::translate(L"Symbols"), SS_NOPREFIX, -1, {16, 62, 284, 75}, panel.label);
        const auto field = add(L"EDIT", L"", WS_BORDER | WS_TABSTOP | WS_VSCROLL |
            ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_UPPERCASE,
            kBlacklistInput, {16, 78, 284, 171}, panel.mono);
        add(L"STATIC", editor.loaded ? L"" : panel_language::translate(
            L"Cannot read the saved blacklist."), SS_NOPREFIX, kBlacklistError, {16, 176, 284, 194}, panel.note);
        const auto cancel = add(L"BUTTON", panel_language::translate(L"Cancel"), WS_TABSTOP | BS_PUSHBUTTON,
            IDCANCEL, {134, 203, 197, 222}, panel.normal);
        const auto save = add(L"BUTTON", panel_language::translate(editor.filter ? L"Use list" : L"Save blacklist"),
            WS_TABSTOP | BS_DEFPUSHBUTTON,
            IDOK, {205, 203, 284, 222}, panel.normal);
        if (!field) { EndDialog(window, -1); return TRUE; }
        ui_theme::apply_window_chrome(window);
        dark_style(field, L"DarkMode_Explorer");
        SetWindowSubclass(field, frame_proc, 1, 0);
        for (const auto button : {cancel, save})
            SetWindowSubclass(button, hover_proc, 2, reinterpret_cast<DWORD_PTR>(&editor.panel));
        RECT padding{6, 5, 0, 0}, content{};
        MapDialogRect(window, &padding);
        GetClientRect(field, &content);
        InflateRect(&content, -padding.left, -padding.top);
        SendMessageW(field, EM_SETRECT, 0, reinterpret_cast<LPARAM>(&content));
        auto value = editor.initial;
        const auto limit = editor.filter ? 2 * market::kMaxSymbolFilter : symbol_blacklist::kMaxText;
        if (!value.empty() && value.size() + 2 <= limit) value += L"\r\n";
        SendMessageW(field, EM_SETLIMITTEXT, limit + 1, 0);
        SetWindowTextW(field, value.c_str());
        SetFocus(field);
        SendMessageW(field, EM_SETSEL, value.size(), static_cast<LPARAM>(value.size()));
        SendMessageW(field, EM_SCROLLCARET, 0, 0);
        return FALSE;
    }
    auto* editor = reinterpret_cast<SymbolListEditor*>(GetWindowLongPtrW(window, DWLP_USER));
    if (!editor) return FALSE;
    const auto& panel = editor->panel;
    if (message == WM_ERASEBKGND) {
        paint_blacklist_background(window, reinterpret_cast<HDC>(w), panel);
        return TRUE;
    }
    if (message == WM_CTLCOLOREDIT) {
        const auto dc = reinterpret_cast<HDC>(w);
        SetBkColor(dc, kWell);
        SetTextColor(dc, kInk);
        return reinterpret_cast<INT_PTR>(well_brush());
    }
    if (message == WM_CTLCOLORSTATIC) {
        const auto dc = reinterpret_cast<HDC>(w);
        const int id = GetDlgCtrlID(reinterpret_cast<HWND>(l));
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, id == kBlacklistError ? kDangerText : id == kBlacklistTitle ? kInk : kLabel);
        return reinterpret_cast<INT_PTR>(id == kBlacklistTitle || id == kBlacklistHint ? panel.background : panel.soft);
    }
    if (message == WM_NOTIFY && (w == IDOK || w == IDCANCEL) && panel.gdiplus) {
        const auto& draw = *reinterpret_cast<const NMCUSTOMDRAW*>(l);
        if (draw.hdr.code == NM_CUSTOMDRAW && draw.dwDrawStage == CDDS_PREPAINT) {
            // Keep the themed button's native keyboard/default-button behavior.
            DRAWITEMSTRUCT item{};
            item.CtlID = static_cast<UINT>(w);
            item.hwndItem = draw.hdr.hwndFrom;
            item.hDC = draw.hdc;
            item.rcItem = draw.rc;
            if (draw.uItemState & CDIS_SELECTED) item.itemState |= ODS_SELECTED;
            if (draw.uItemState & CDIS_DISABLED) item.itemState |= ODS_DISABLED;
            if (draw.uItemState & CDIS_FOCUS) item.itemState |= ODS_FOCUS;
            if (SendMessageW(item.hwndItem, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS) item.itemState |= ODS_NOFOCUSRECT;
            buffer_item(item, [&](const DRAWITEMSTRUCT& local) { paint_button(panel, local); });
            SetWindowLongPtrW(window, DWLP_MSGRESULT, CDRF_SKIPDEFAULT);
            return TRUE;
        }
    }
    if (message == WM_COMMAND && HIWORD(w) == BN_CLICKED) {
        if (LOWORD(w) == IDCANCEL) { EndDialog(window, IDCANCEL); return TRUE; }
        if (LOWORD(w) == IDOK) {
            if (save_symbol_list(window, *editor)) EndDialog(window, IDOK);
            return TRUE;
        }
    }
    if (message == WM_CLOSE) { EndDialog(window, IDCANCEL); return TRUE; }
    return FALSE;
}

INT_PTR open_symbol_list(SymbolListEditor& editor) {
    // Empty resource-free template; the localized controls are created in WM_INITDIALOG.
    alignas(DWORD) const struct {
        DLGTEMPLATE dialog;
        WORD menu, window_class, title;
    } layout{{WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER,
              0, 0, 0, 0, 300, 229}, 0, 0, 0};
    return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &layout.dialog, GetAncestor(editor.panel.window, GA_ROOT),
                                 symbol_list_dialog_proc, reinterpret_cast<LPARAM>(&editor));
}

void edit_blacklist(Panel& panel) {
    if (panel.worker.joinable()) return;
    SymbolListEditor editor{panel, {}};
    {
        symbol_blacklist::LockedList blacklist;
        editor.loaded = blacklist.open(panel.directory / symbol_blacklist::kFileName, false);
        if (editor.loaded) {
            const auto entries = symbol_blacklist::qualified_entries(blacklist.symbols);
            editor.initial = panel_language::widen(symbol_blacklist::format(entries, "\r\n"));
            show_blacklist(panel, entries);
        }
    }
    if (open_symbol_list(editor) == -1)
        append(panel, L"Cannot open the blacklist editor.\n");
}

bool import_settings(Panel& panel, const std::filesystem::path& source, std::string& error) {
    if (panel.worker.joinable() || !panel.reload_settings) return false;
    preview_config::Config config;
    if (preview_config::load(source.wstring(), config, error) != preview_config::LoadResult::loaded) return false;
    const auto target = panel.directory / L"preview_settings.ini";
    const auto backup = target.wstring() + L".bak." + std::to_wstring(GetTickCount64());
    if (!CopyFileW(target.c_str(), backup.c_str(), TRUE) && GetLastError() != ERROR_FILE_NOT_FOUND) {
        error = "Cannot back up existing settings.";
        return false;
    }
    if (!preview_config::save(target.wstring(), config, error)) return false;
    panel.reload_settings();
    SetDlgItemTextW(panel.window, kSettings, target.c_str());
    refresh_routes(panel, true);
    return true;
}

bool merge_blacklist(Panel& panel, const std::filesystem::path& source) {
    if (panel.worker.joinable()) return false;
    const auto target = panel.directory / symbol_blacklist::kFileName;
    symbol_blacklist::List merged;
    {
        symbol_blacklist::LockedList existing, incoming;
        if (!existing.open(target, false) || !incoming.open(source, false) || incoming.symbols.empty()) return false;
        merged = existing.symbols;
        merged.insert(incoming.symbols.begin(), incoming.symbols.end());
    }
    if (symbol_blacklist::format(merged, "\r\n").size() > symbol_blacklist::kMaxText) return false;
    if (!symbol_blacklist::save(target, merged)) return false;
    load_blacklist(panel);
    return true;
}

enum class Job { orders, route };
void start_worker(Panel& panel, Job job, std::vector<std::wstring> arguments = {}, std::string route = {},
                  SYSTEMTIME click_utc = {});

bool capture_strategy(Panel& panel, std::string& error) {
    panel.snapshot.clear();
    preview_config::Config config;
    if (preview_config::load(text(panel.window, kSettings), config, error) != preview_config::LoadResult::loaded) {
        if (error.empty()) error = "Save or import a strategy first.";
        return false;
    }
    const auto saved = preview_config::encode(config);
    if (uses_main_strategy(panel)) {
        std::string screen;
        if (!panel.screen_config || !panel.screen_config(screen, error)) return false;
        if (screen != saved) {
            error = "Unsaved changes. Check the strategy and click Save strategy before arming.";
            return false;
        }
    }
    if (panel.route_file != text(panel.window, kSettings) || panel.route_preset != config.selected ||
        panel.route_market != config.strategies[config.selected].filter.market) {
        refresh_routes(panel, true);
        error = "Strategy changed during startup. Check the saved settings and start again.";
        return false;
    }
    const auto& selected=config.strategies[config.selected];
    if (panel.route_side!=selected.filter.side || panel.saved_shares!=selected.shares ||
        !panel.presets || panel.presets->encoded!=saved) {
        refresh_routes(panel);
        error = "Strategy changed during startup. Check the saved settings and start again.";
        return false;
    }
    panel.snapshot = saved;
    return true;
}

bool add_run_controls(Panel& panel, std::vector<std::wstring>& args) {
    const auto hwnd = panel.window;
    if (!GetDlgItem(hwnd,kMaxMove)) return false;
    const auto max_move=text(hwnd,kMaxMove);
    if (!max_move.empty()) {
        if (!auto_live::parse_usd(max_move,100*auto_live::kPriceScale-1)) {
            SetFocus(GetDlgItem(hwnd,kMaxMove));
            append(panel,panel_language::widen(auto_live::cushion_cap_error)+L"\n");
            return false;
        }
        args.emplace_back(L"--max-cushion-pct");
        args.push_back(max_move);
    }
    if (!GetDlgItem(hwnd,kUseOrderCap) || checked(hwnd,kUseOrderCap)!=panel.independent_fill_usd.has_value() ||
        (panel.independent_fill_usd && (text(hwnd,kAmount).empty() || text(hwnd,kFillUsd)!=text(hwnd,kAmount)))) {
        append(panel,L"Enter an order total and make sure both dollar limits match.\n");
        return false;
    }
    for (const auto& cap : {std::pair<int,const wchar_t*>{kFillUsd,L"--fill-usd"},
                            {kFillShares,L"--fill-shares"},{kFillSymbols,L"--fill-symbols"}}) {
        const auto field = GetDlgItem(hwnd,cap.first);
        if (!field) return false;
        auto value = text(hwnd,cap.first);
        if (value.empty()) continue;
        if (cap.first==kFillUsd) {
            if (!auto_live::parse_usd(value)) {
                SetFocus(GetDlgItem(hwnd,panel.independent_fill_usd ? kAmount : kFillUsd));
                append(panel,panel_language::widen(auto_live::fill_total_error)+L"\n");
                return false;
            }
        } else if (value.find_first_not_of(L"0123456789") != std::wstring::npos ||
                   value.find_first_not_of(L'0') == std::wstring::npos) {
            SetFocus(field);
            append(panel,L"Shares and stocks must be positive whole numbers or blank.\n");
            return false;
        }
        args.emplace_back(cap.second);
        args.push_back(std::move(value));
    }
    return true;
}

// Read the actual controls once on the UI thread. Route checks need a
// market and method, not an exit pin, valid trading time or live budget.
bool capture_windows(Panel& panel,std::vector<auto_live_runtime::WindowChoice>& choices,bool diagnostic=false) {
    const auto hwnd=panel.window;
    choices.clear();
    int previous_end=0;
    for (const auto& slot:kSlots) {
        if (!GetDlgItem(hwnd,slot.enabled)) return false;
        const bool on=checked(hwnd,slot.enabled);
        const auto selection=slot_market(panel,slot);
        std::string exits;
        for (const auto& row:kMarkets) {
            const int m=slot.exit_id(row,false),l=slot.exit_id(row,true);
            if (!GetDlgItem(hwnd,m) || !GetDlgItem(hwnd,l)) return false;
            const bool use_market=checked(hwnd,m),use_limit=checked(hwnd,l);
            if (!use_market && !use_limit) continue;
            if (!on || !market::live_selection(selection) || !market::includes_market(selection,row.venue)) {
                if (diagnostic) continue;
                append(panel,L"Check the markets and trading windows for your selected exits.\n");
                return false;
            }
            if (!exits.empty()) exits+=',';
            if (row.venue!=selection) exits+=std::string(row.venue)+":";
            if (use_market) exits+=slot.opening() ? "MOO" : "MOC";
            if (use_market && use_limit) exits+='+';
            if (use_limit) exits+=slot.opening() ? "LOO" : "LOC";
        }
        if (!on) continue;
        const auto method=entry_method(hwnd,slot.opening(),slot.second());
        const auto route=selected_route(panel,&slot);
        const auto* strategy=saved_preset(panel,slot);
        if (!method || method->empty() || !route || !strategy) {
            append(panel,L"Invalid entry route for the saved market. No order is armed.\n");
            return false;
        }
        std::wstring time;
        if (!diagnostic) {
            time=normalize_window(hwnd,slot.time,text(hwnd,slot.time));
            const auto range=auto_live_window::parse(time);
            if (!range || range->start_second<previous_end) {
                SetFocus(GetDlgItem(hwnd,slot.time));
                append(panel,range ? L"Trading windows must be in order and cannot overlap.\n" :
                    L"Enter a valid Eastern window (HH:MM:SS-HH:MM:SS), with start before end.\n");
                return false;
            }
            previous_end=range->end_second;
        }
        const auto preset=static_cast<size_t>(strategy-panel.presets->config.strategies.data());
        choices.push_back({static_cast<size_t>(slot.index),preset,time,selection,*route,*method,exits});
    }
    if (choices.empty() && !diagnostic) {
        append(panel,L"Select at least one trading window.\n");
        return false;
    }
    return true;
}

void start(Panel& panel) {
    if (panel.worker.joinable() || exit_busy(panel) || panel.closing || panel.exit_dialog ||
        panel.clock_syncing || panel.browsing_preset) return;
    if (clock_sync::pending()) {
        append(panel,L"Not armed: time sync in progress or cannot be verified.\n");
        return;
    }
    SYSTEMTIME click_utc{};
    GetSystemTime(&click_utc);
    exit_hint(panel);
    if (panel.exit_issue) {
        SetFocus(GetDlgItem(panel.window,panel.second_exit_issue ? kExitSetup2 : kExitSetup));
        return;
    }
    const auto amount=text(panel.window,kAmount);
    if (!auto_live::parse_usd(amount)) {
        SetFocus(GetDlgItem(panel.window,kAmount));
        append(panel,amount.empty()?L"Enter the total order limit in dollars.\n":
            panel_language::widen(auto_live::order_total_error)+L"\n");
        return;
    }
    std::vector<std::wstring> arguments{L"ImbalanceNextLive.exe",L"windows",L"--settings",
                                        text(panel.window,kSettings),L"--max-notional",amount};
    const auto ceiling = text(panel.window, kMaxPrice);
    if (!ceiling.empty()) {
        if (!auto_live::parse_usd(ceiling,auto_live::kMaxPriceUnits)) {
            SetFocus(GetDlgItem(panel.window,kMaxPrice));
            append(panel,panel_language::widen(auto_live::share_price_error)+L"\n");
            return;
        }
        arguments.emplace_back(L"--max-price");
        arguments.push_back(ceiling);
    }
    if (checked(panel.window, kFreshTop)) {
        arguments.emplace_back(L"--fresh-top");
        arguments.emplace_back(L"on");
    }
    if (checked(panel.window,kBudgetTop)) {
        arguments.emplace_back(L"--budget-top");
        arguments.emplace_back(L"on");
    }
    std::string error;
    if (!capture_strategy(panel, error)) {
        append(panel, L"Not armed. " + panel_language::widen(error) + L"\n");
        if (!panel.review) panel.captions.set(GetDlgItem(panel.window, kStatus), L"CHECK SAVED SETTINGS");
        return;
    }
    // Window-specific fields never enter the common risk options.
    if (!add_run_controls(panel, arguments) || !check_displayed_blacklist(panel)) return;
    start_worker(panel, Job::orders, std::move(arguments), {}, click_utc);
}

void start_worker(Panel& panel, Job job, std::vector<std::wstring> arguments, std::string route,
                  SYSTEMTIME click_utc) {
    if (panel.worker.joinable() || exit_busy(panel) || panel.closing || panel.exit_dialog || panel.clock_syncing) return;
    const bool diagnostics = job != Job::orders;
    std::vector<auto_live_runtime::WindowChoice> choices;
    if (!capture_windows(panel,choices,diagnostics)) return;
    const Auctions modes(panel),late(panel,true);
    const bool needs_scan=!diagnostics && (modes.any || late.any);
    if (needs_scan && (panel.exit_issue || (modes.any && !auction_issue(panel,modes).empty()) ||
                       (late.any && !auction_issue(panel,late).empty()))) return;
    // A previous alert remains visible through validation and read-only checks.
    // Only a fresh, explicit order run replaces the prior run's status.
    if (!diagnostics) {
        panel.review = false;
        panel.captions.set(GetDlgItem(panel.window,kWarning),L"");
    }
    // A read-only check must not replay a previous arm failure as its own result.
    if (!panel.review && panel.outcome != auto_live_runtime::StartOutcome::none &&
        panel.outcome != auto_live_runtime::StartOutcome::armed) {
        panel.captions.set(GetDlgItem(panel.window, kWarning), L"");
        if (panel.startup_notice) panel.startup_notice("NOT ARMED");
    }
    panel.outcome = auto_live_runtime::StartOutcome::none;
    panel.activity.clear();
    panel.captions.set(GetDlgItem(panel.window,kMetrics),L"");
    SetDlgItemTextW(panel.window, kConsole, L"");
    append(panel, diagnostics ? L"Checking the selected entry route. Read only; no orders.\n"
                              : L"Validating settings and connecting to local PPro8. No order is armed.\n");
    SetDlgItemTextW(panel.window, kLogPath, L"");
    if (!panel.review)
        panel.captions.set(GetDlgItem(panel.window, kStatus), diagnostics ? L"READ-ONLY CHECK" : L"CHECKING SETTINGS");
    panel.order_run = !diagnostics;
    panel.stop = false;
    panel.armed = false;
    active(panel, true);
    try {
        std::shared_ptr<const auto_exits::Snapshot> scan,scan2;
        if (needs_scan) {
            scan=std::make_shared<const auto_exits::Snapshot>(panel.exit_probe->data);
            if (late.any) scan2=std::make_shared<const auto_exits::Snapshot>(panel.exit_probe->second);
        }
        panel.worker = std::thread([&panel, args = std::move(arguments), diagnostics, job, scan, scan2,
                                    choices=std::move(choices),click_utc,blacklist=panel.displayed_blacklist,
                                    market = panel.route_market, route = std::move(route)]() mutable {
            const HWND window = panel.window;
            StatusOutput buffer(window);
            std::ostream out(&buffer);
            auto_live_runtime::Interaction ui{panel.stop, out, {},
                [window](const std::filesystem::path& path) { post_text(window, kPath, path.wstring()); },
                panel.display,panel.snapshot,panel.publish,scan,{},{},panel.diagnostics};
            ui.windows=std::move(choices);
            ui.second_exit_snapshot=scan2;
            ui.direct_enable = !diagnostics;
            if (!diagnostics) {
                ui.blacklist_snapshot=std::move(blacklist);
                ui.click_utc = click_utc;
                ui.clock_report = panel.clock_report;
                ui.schedule = [window](const std::string& label) {
                    return SendMessageW(window, kSchedule, 0, reinterpret_cast<LPARAM>(&label)) != 0;
                };
                ui.take_feed = [window] { return SendMessageW(window, kTakeFeed, 0, 0) != 0; };
            }
            int code = 2;
            try {
                if (job == Job::route) code = auto_live_runtime::check_entry_route(panel.directory, market, route, ui);
                else code = auto_live_runtime::start(std::move(args), ui);
            }
            catch (...) { out << "Automatic runner failed. Check the audit file and PPro8.\n"; }
            out << std::flush;
            panel.blocker = std::move(ui.blocker);
            PostMessageW(window, kFinished, static_cast<WPARAM>(code), static_cast<LPARAM>(ui.outcome));
        });
    } catch (const std::system_error&) {
        active(panel, false);
        if (!panel.review) panel.captions.set(GetDlgItem(panel.window, kStatus), L"NOT ARMED");
        append(panel, L"Cannot start the background runner. No order was armed.\n");
    }
}

void open_item(Panel& panel, const std::filesystem::path& path) {
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(panel.window, L"open", path.c_str(), nullptr,
                                        panel.directory.c_str(), SW_SHOWNORMAL)) <= 32)
        append(panel, L"Cannot open the requested file or folder.\n");
}

enum SetupId { kSetupTab = 401, kSetupKind = 410, kSetupField = 420, kSetupState = 440,
               kSetupTitle = 450, kSetupLegend, kSetupNotice, kSetupReload, kSetupFull, kSetupFullTitle,
    kSetupTiming, kSetupApply, kSetupManual=459, kSetupChoice = 460 };

struct ExitView {
    Panel& panel;
    Auctions modes;
    bool manual=false;
    const exit_setup::Selection& selected;
    ExitPicks draft;
    auto_exits::Snapshot scan;
    int page=0,detail_row=-1;
    bool page_chosen=false,updating=false;
    COLORREF states[4]{};
    explicit ExitView(Panel& p,bool second=false) : panel(p), modes(p,second), selected(modes.required) {
        if (modes.picks(p)) draft=*modes.picks(p);
    }

    int initial_page() const {
        int first=-1;
        for (int n=0;n<exit_setup::count;++n) if (selected[n]) {
            if (first<0) first=n/4;
            if (read_status(panel).empty() &&
                !row_issue(modes.scan(panel),n,modes,panel.exit_probe->close_second).empty()) return n/4;
        }
        if (first>=0) return first;
        for (int i=0;i<3;++i) if (market::includes_market(panel.route_market,kMarkets[i].venue)) return i;
        return 0;
    }

    static std::wstring source(const auto_exits::Candidate& item) {
        const bool zh=panel_language::simplified_chinese;
        if (item.source=="saved") return zh ? L"\u5df2\u7ed1\u952e\u4f4d" : L"Hotkey";
        if (item.source=="preset") return zh ? L"\u5185\u7f6e\u9884\u8bbe" : L"Built-in preset";
        return zh ? L"\u6765\u6e90\u672a\u77e5" : L"Unknown source";
    }
    static std::wstring option(const auto_exits::Candidate& item) {
        return L"#"+panel_language::widen(item.id)+L"   /   "+source(item)+L"   /   "+panel_language::widen(item.format);
    }

    bool usable(int n,const auto_exits::Candidate& c,const Auctions& plan) const {
        if (manual && n==3) return false;
        if (!selected[n]) return true;
        auto trial=scan;
        return auto_exits::select_candidate(trial,n,c.id) &&
            row_issue(trial,n,plan,panel.exit_probe->close_second).empty();
    }

    bool can_apply() const {
        if (!read_status(panel).empty() || panel.worker.joinable() || panel.closing) return false;
        for (int n=0;n<exit_setup::count;++n) if (selected[n] &&
            !row_issue(scan,n,modes,panel.exit_probe->close_second).empty()) return false;
        return true;
    }

    // Keep the chosen DAY/IOC and offer an explicit manual exit only.
    bool offer_manual() const {
        if (manual || page!=0 || slot_market(panel,modes.closing_slot())!="NASDAQ" || !selected[3] ||
            selected[2] || modes.side_mismatch || !modes.windows[1] || !read_status(panel).empty() ||
            panel.worker.joinable() || panel.closing) return false;
        bool verified_cover=false;
        for (const auto& c:scan.candidates[3]) {
            if (usable(3,c,modes)) return false;
            auto trial=scan;
            if (auto_exits::select_candidate(trial,3,c.id) && auto_exits::cover_available(trial,3))
                verified_cover=true;
        }
        return verified_cover;
    }

    void detail(HWND dlg,int row) {
        detail_row=row;
        for (int i=0;i<4;++i) InvalidateRect(GetDlgItem(dlg,kSetupKind+i),nullptr,FALSE);
        const bool zh=panel_language::simplified_chinese;
        std::wstring caption=zh ? L"\u6a21\u677f\u8be6\u60c5" : L"Template details";
        std::wstring value;
        if (row>=0 && row<4 && read_status(panel).empty()) {
            const int n=page*4+row;
            const auto& choices=scan.candidates[n];
            caption=panel_language::widen(exit_setup::scope(n));
            if (!choices.empty()) caption+=L"   ("+std::to_wstring(choices.size())+L")";
            // Show the draft first, then the remaining alternatives. No string
            // in this read-only field is ever used to resolve or send an order.
            for (bool active : {true,false}) for (const auto& item : choices) {
                if (active!=(scan.classes[n]==item.id)) continue;
                if (!value.empty()) value+=L"\r\n\r\n";
                if (!usable(n,item,modes)) value+=zh ? L"\u005b\u4ec5\u67e5\u770b]   " : L"[View only]   ";
                else if (active) value+=zh ? L"[\u5df2\u9009]   " : L"[Selected]   ";
                value+=source(item)+(zh ? L"   /   \u7c7b\u522b " : L"   /   Class ")+panel_language::widen(item.id);
                if (!item.buy.empty()) value+=L"\r\n"+item.buy;
                if (!item.sell.empty()) value+=L"\r\n"+item.sell;
                if (!item.short_sell.empty()) value+=L"\r\n"+item.short_sell;
            }
            if (value.empty()) value=row_issue(scan,n,modes,panel.exit_probe->close_second);
        }
        SetDlgItemTextW(dlg,kSetupFullTitle,caption.c_str());
        SetDlgItemTextW(dlg,kSetupFull,value.c_str());
    }

    void indicators(HWND dlg) {
        EnableWindow(GetDlgItem(dlg,kSetupApply),can_apply());
        const bool zh=panel_language::simplified_chinese;
        for (int row=0;row<4;++row) {
            const int n=page*4+row;
            std::wstring state;
            states[row]=kMuted;
            if (read_status(panel).empty()) {
                state=row_issue(scan,n,modes,panel.exit_probe->close_second);
                if (manual && n==3) state=zh ? L"\u624b\u52a8\u5e73\u4ed3" : L"Manual exit in PPro8";
                else if (draft.picked[n] && scan.classes[n].empty())
                    state=L"#"+panel_language::widen(draft.picked[n]->id)+
                        (zh ? L" \u5df2\u66f4\u6539\u6216\u4e0d\u518d\u53ef\u7528\uff0c\u8bf7\u91cd\u65b0\u9009\u62e9\u3002" : L" changed or disappeared. Choose again.");
                else if (scan.status[n]=="unselected" && !selected[n])
                    state=zh ? L"\u672c\u6b21\u4e0d\u4f7f\u7528" : L"Not used this run";
                if (state.empty()) {
                    if (modes.cover_allowed && auto_exits::cover_available(scan,n))
                        state=panel_language::translate(L"Short entries only; LOC Buy to cover");
                    else state=zh ? L"\u5df2\u5339\u914d\u540c\u4e00\u7c7b\u522b\u7684 Sell \u548c Buy" : L"Sell and Buy matched on the same class";
                    states[row]=kBuy;
                } else if (selected[n]) states[row]=kWarnText;
            if (selected[n]) state=(zh?L"\u5e73\u4ed3   /   ":L"Exit   /   ")+state;
                const auto count=SendDlgItemMessageW(dlg,kSetupChoice+row,CB_GETCOUNT,0,0)-1;
                if (count>1)
                    state+=L"   /   "+std::to_wstring(count)+(zh ? L" \u4e2a\u9009\u9879" : L" options");
            }
            SetDlgItemTextW(dlg,kSetupState+row,state.c_str());
        }
    }

    void choose(HWND dlg,int row) {
        if (updating || !read_status(panel).empty() || panel.worker.joinable() || panel.closing) return;
        const int n=page*4+row;
        const int id=kSetupChoice+row;
        const auto pos=SendDlgItemMessageW(dlg,id,CB_GETCURSEL,0,0);
        const auto& choices=scan.candidates[n];
        const auto idx=SendDlgItemMessageW(dlg,id,CB_GETITEMDATA,pos,0);
        if (pos>0 && idx>=0 && idx<static_cast<int>(choices.size()) && usable(n,choices[idx],modes) &&
            text(dlg,id)==option(choices[idx])) {
            draft.picked[n]=choices[idx];
        } else if (pos==0 && !(draft.picked[n] && scan.classes[n].empty())) {
            draft.picked[n].reset();
        } else return;
        draft.seen[n]=true;
        draft.resolve(scan);
        indicators(dlg);
        detail(dlg,row);
    }

    void show(HWND dlg,int index) {
        updating=true;
        page=index;
        const bool zh=panel_language::simplified_chinese;
        const auto status=read_status(panel);
        const bool ready=status.empty();
        scan=ready ? modes.scan(panel) : auto_exits::Snapshot{};
        if (ready) draft.resolve(scan);
        const bool equal=ready && scan.rows[page*4][2]==scan.rows[page*4+1][2] &&
            scan.rows[page*4+2][2]==scan.rows[page*4+3][2];
        SetDlgItemTextW(dlg,kSetupTiming,equal ?
            (zh ? L"\u5e02\u4ef7\u4e0e\u9650\u4ef7\u540c\u65f6\u622a\u6b62\u3002\u5f00\u76d8\u548c\u6536\u76d8\u5404\u9009\u4e00\u79cd\u3002" :
                  L"Same cutoff for both types. Choose one per session.") :
            (zh ? L"\u5e73\u4ed3\u53cc\u9009\uff1a\u5148\u7528\u5e02\u4ef7 MOO / MOC\uff0c\u622a\u6b62\u540e\u53ea\u7528\u9650\u4ef7 LOO / LOC" :
                  L"Dual exits: MOO / MOC first, then LOO / LOC only"));
        SetDlgItemTextW(dlg,kSetupNotice,ready ?
            (zh ? L"MOO / LOO / MOC / LOC \u4ec5\u7528\u4e8e\u5e73\u4ed3\u3002\u5e94\u7528\u4ec5\u66f4\u65b0\u672c\u6b21\u9009\u62e9\uff0c\u4e0d\u4f1a\u4e0b\u5355\u6216\u4fee\u6539 PPro8\u3002" :
                  L"MOO / LOO / MOC / LOC are exits only. Apply updates this run; it never sends orders or changes PPro8.") :
            status.c_str());
        EnableWindow(GetDlgItem(dlg,kSetupReload),!exit_busy(panel) && !panel.closing);
        const bool offer=offer_manual() && selected_route(panel,&modes.closing_slot()).has_value();
        ShowWindow(GetDlgItem(dlg,kSetupManual),offer ? SW_SHOWNA : SW_HIDE);
        if (ready && manual) SetDlgItemTextW(dlg,kSetupNotice,zh ?
            L"\u4fdd\u7559\u539f\u8fdb\u573a\u65b9\u5f0f\uff0c\u53d6\u6d88 LOC \u5e73\u4ed3\u3002\u9700\u5728 PPro8 \u624b\u52a8\u5e73\u4ed3\u3002" :
            L"Keep DAY/IOC entry. Apply removes LOC exit. Manage closing positions manually in PPro8.");
        ShowWindow(GetDlgItem(dlg,kSetupTiming),offer ? SW_HIDE : SW_SHOWNA);
        for (int i=0;i<3;++i) InvalidateRect(GetDlgItem(dlg,kSetupTab+i),nullptr,FALSE);
        int first=-1;
        for (int i=0;i<4;++i) {
            const int n=page*4+i;
            const auto kind=panel_language::widen(exit_setup::kinds[i])+(selected[n] ? L"  *" : L"");
            SetDlgItemTextW(dlg,kSetupKind+i,kind.c_str());
            SetDlgItemTextW(dlg,kSetupField+i,scan.rows[n][2].c_str());
            const auto& choices=scan.candidates[n];
            const auto combo=GetDlgItem(dlg,kSetupChoice+i);
            SendMessageW(combo,CB_RESETCONTENT,0,0);
            std::wstring hint=!ready ? L"\u2014" :
                choices.empty() ? (zh ? L"\u65e0\u53ef\u7528\u9009\u9879" : L"No available classes") :
                zh ? L"\u8bf7\u9009\u62e9\u6a21\u677f\u7c7b\u522b" : L"Choose a template class";
            SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(hint.c_str()));
            int chosen=0;
            for (const auto& item : choices) {
                if (!usable(n,item,modes)) continue;
                const auto label=option(item);
                const auto pos=SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));
                if (pos>0) SendMessageW(combo,CB_SETITEMDATA,pos,&item-choices.data());
                if (item.id==scan.classes[n]) chosen=static_cast<int>(pos);
            }
            const bool available=SendMessageW(combo,CB_GETCOUNT,0,0)>1;
            if (manual && n==3) {
                SendMessageW(combo,CB_RESETCONTENT,0,0);
                SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(zh ?
                    L"\u4e0d\u81ea\u52a8\u5e73\u4ed3" : L"No automatic close exit"));
            } else if (ready && !available && !choices.empty()) {
                SendMessageW(combo,CB_RESETCONTENT,0,0);
                SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(zh ?
                    L"\u5f53\u524d\u7b56\u7565\u65e0\u53ef\u7528\u7c7b\u522b" : L"No compatible class for this setup - see details"));
            }
            SendMessageW(combo,CB_SETCURSEL,chosen,0);
            EnableWindow(combo,ready && available && !panel.worker.joinable());
            if (first<0 || (!selected[page*4+first] && selected[n]) ||
                (!selected[page*4+first] && !choices.empty() && scan.candidates[page*4+first].empty())) first=i;
        }
        indicators(dlg);
        detail(dlg,first);
        updating=false;
        InvalidateRect(dlg,nullptr,TRUE);
    }
};

INT_PTR CALLBACK exit_setup_proc(HWND dlg,UINT msg,WPARAM w,LPARAM l) {
    if (msg==WM_INITDIALOG) SetWindowLongPtrW(dlg,DWLP_USER,l);
    auto* view=reinterpret_cast<ExitView*>(GetWindowLongPtrW(dlg,DWLP_USER));
    if (!view) return FALSE;
    auto& panel=view->panel;
    if (msg==WM_INITDIALOG) {
        const bool zh=panel_language::simplified_chinese;
        SetWindowTextW(dlg,zh ? L"\u7ade\u4ef7\u59d4\u6258" : L"Auction orders");
        apply_window_chrome(dlg);
        MONITORINFO monitor{};
        monitor.cbSize=sizeof(monitor);
        RECT frame{0,0,896,548};
        if (!GetMonitorInfoW(MonitorFromWindow(GetWindow(dlg,GW_OWNER),MONITOR_DEFAULTTONEAREST),&monitor) ||
            !AdjustWindowRectEx(&frame,static_cast<DWORD>(GetWindowLongPtrW(dlg,GWL_STYLE)),FALSE,
                                static_cast<DWORD>(GetWindowLongPtrW(dlg,GWL_EXSTYLE)))) {
            EndDialog(dlg,-1); return TRUE;
        }
        const auto& area=monitor.rcWork;
        const int extra=std::clamp<int>(area.bottom-area.top-(frame.bottom-frame.top)-16,0,84);
        const int width=frame.right-frame.left,height=frame.bottom-frame.top+extra;
        SetWindowPos(dlg,nullptr,(area.left+area.right-width)/2,(area.top+area.bottom-height)/2,width,height,SWP_NOZORDER);
        bool built=true;
        const auto add=[&](const wchar_t* cls,int id,const wchar_t* caption,DWORD style,
                           int x,int y,int cx,int cy,HFONT font) {
            const auto child=CreateWindowExW(0,cls,caption,WS_VISIBLE|WS_CHILD|style,x,y,cx,cy,dlg,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
            if (!child) built=false;
            set_font(child,font);
            return child;
        };
        const auto action=[&](int id,const std::wstring& caption,int x,int y,int cx) {
            const auto b=add(L"BUTTON",id,caption.c_str(),BS_OWNERDRAW|WS_TABSTOP,x,y,cx,36,panel.normal);
            SetWindowSubclass(b,hover_proc,2,reinterpret_cast<DWORD_PTR>(&panel));
        };
        const auto title=panel_language::translate(L"Auction templates")+L"    /    "+
            panel_language::translate(kSlots[view->modes.second?1:0].title)+L" + "+
            panel_language::translate(view->modes.closing_slot().title);
        add(L"STATIC",kSetupTitle,title.c_str(),SS_NOPREFIX,24,14,580,34,panel.title);
        add(L"STATIC",kSetupNotice,L"",SS_NOPREFIX,24,51,848,22,panel.normal);
        add(L"STATIC",kSetupLegend,zh ? L"* \u672c\u6b21\u5df2\u52fe\u9009" : L"* Selected for this run",SS_RIGHT|SS_NOPREFIX,615,23,257,20,panel.label);
        for (int m=0;m<3;++m)
            action(kSetupTab+m,panel_language::widen(exit_setup::venues[m]),24+120*m,82,112);
        add(L"STATIC",kSetupTiming,L"",
            SS_RIGHT|SS_NOPREFIX,388,91,484,22,panel.note);
        const int x[]={24,97,769};
        const int cx[]={69,660,103};
        const wchar_t* headings[]={zh ? L"\u7c7b\u578b" : L"Type",zh ? L"\u7c7b\u522b ID   /   \u6765\u6e90   /   PPro8 \u6a21\u677f\u539f\u6587" :
            L"Class ID   /   Source   /   PPro8 format",zh ? L"\u622a\u6b62\u65f6\u95f4  ET" : L"Cutoff  /  ET"};
        for (int i=0;i<3;++i) add(L"STATIC",-1,headings[i],SS_NOPREFIX,x[i],135,cx[i],19,panel.label);
        for (int row=0;row<4;++row) {
            const int y=157+row*59;
            const auto kind=add(L"BUTTON",kSetupKind+row,L"",BS_OWNERDRAW|WS_TABSTOP,x[0],y,65,28,panel.label);
            SetWindowSubclass(kind,hover_proc,2,reinterpret_cast<DWORD_PTR>(&panel));
            const auto combo=add(L"COMBOBOX",kSetupChoice+row,L"",WS_TABSTOP|WS_VSCROLL|CBS_DROPDOWNLIST|CBS_HASSTRINGS,
                                 x[1],y,cx[1],211,panel.normal);
            dark_style(combo,L"DarkMode_Explorer");
            SendMessageW(combo,CB_SETITEMHEIGHT,static_cast<WPARAM>(-1),24);
            SendMessageW(combo,CB_SETDROPPEDWIDTH,735,0);
            SetWindowSubclass(combo,input_style::combo_face,21,kCard);
            SetWindowSubclass(combo,route_combo,22,0);
            add(L"STATIC",kSetupField+row,L"",SS_NOTIFY|SS_NOPREFIX|SS_CENTERIMAGE,x[2],y,cx[2],28,panel.mono);
            add(L"STATIC",kSetupState+row,L"",SS_NOTIFY|SS_NOPREFIX,x[1],y+32,775,21,panel.note);
        }
        add(L"STATIC",kSetupFullTitle,L"",SS_NOPREFIX,24,397,247,21,panel.label);
        add(L"STATIC",-1,zh ? L"\u70b9\u51fb\u7c7b\u578b\u6838\u5bf9\u5b8c\u6574\u540d\u79f0\u3002Sell->Short \u4e0d\u80fd\u5e73\u591a\u3002" :
                             L"Click a type for details. View-only classes cannot be applied.",
            SS_NOPREFIX|SS_RIGHT,275,397,597,21,panel.note);
        const auto full=add(L"EDIT",kSetupFull,L"",ES_READONLY|ES_MULTILINE|WS_TABSTOP|ES_AUTOVSCROLL|WS_VSCROLL,
                            24,420,848,55+extra,zh ? panel.note : panel.mono);
        dark_style(full,L"DarkMode_Explorer");
        SendMessageW(full,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(9,9));
        RECT inside{};
        if (extra>12 && GetClientRect(full,&inside)) {
            InflateRect(&inside,-9,-6);
            SendMessageW(full,EM_SETRECTNP,0,reinterpret_cast<LPARAM>(&inside));
        }
        add(L"STATIC",-1,zh ? L"\u622a\u6b62\u65f6\u95f4\u662f\u5e02\u573a\u89c4\u5219\u4e0a\u9650\uff0c\u5238\u5546\u53ef\u80fd\u66f4\u65e9\u622a\u6b62\u3002\r\n\u5339\u914d\u6a21\u677f\u4e0d\u4ee3\u8868\u5df2\u83b7\u4ea4\u6613\u6743\u9650\u3002" :
                             L"Cutoffs are market-rule limits. Brokers may close earlier.\r\nA template match does not confirm permission to trade.",
            SS_NOPREFIX,24,493+extra,438,43,panel.note);
        action(kSetupManual,zh ? L"\u4fdd\u7559\u8fdb\u573a / \u624b\u52a8\u5e73\u4ed3" :
            L"Keep entry / manual exit",635,82,237);
        action(kSetupReload,zh ? L"\u91cd\u65b0\u8bfb\u53d6" : L"Refresh",475,495+extra,117);
        action(IDCANCEL,zh ? L"\u53d6\u6d88" : L"Cancel",604,495+extra,110);
        action(kSetupApply,zh ? L"\u5e94\u7528\u9009\u62e9" : L"Apply choices",726,495+extra,146);
        if (!built) { EndDialog(dlg,-1); return TRUE; }
        panel.exit_dialog=dlg;
        view->show(dlg,view->initial_page());
        SetFocus(GetDlgItem(dlg,kSetupTab+view->page));
        return FALSE;
    }
    if (msg==WM_NCDESTROY) panel.exit_dialog=nullptr;
    if (msg==WM_CLOSE || (msg==WM_COMMAND && LOWORD(w)==IDCANCEL)) { EndDialog(dlg,IDCANCEL); return TRUE; }
    if (msg==kExitUpdated) {
        view->show(dlg,view->page_chosen ? view->page : view->initial_page());
        return TRUE;
    }
    if (msg==WM_COMMAND) {
        const int id=LOWORD(w);
        if (id>=kSetupChoice && id<kSetupChoice+4) {
            if (HIWORD(w)==CBN_SETFOCUS) view->detail(dlg,id-kSetupChoice);
            if (HIWORD(w)==CBN_CLOSEUP || (HIWORD(w)==CBN_SELCHANGE &&
                !SendDlgItemMessageW(dlg,id,CB_GETDROPPEDSTATE,0,0))) view->choose(dlg,id-kSetupChoice);
            return TRUE;
        }
        if (HIWORD(w)==BN_CLICKED && id==kSetupManual && l && selected_route(panel,&view->modes.closing_slot()) &&
            reinterpret_cast<HWND>(l)==GetDlgItem(dlg,id) && !view->updating && view->offer_manual()) {
            view->manual=true;
            view->modes.required[3]=false;
            view->draft.picked[3].reset();
            view->draft.seen[3]=true;
            view->show(dlg,0);
            return TRUE;
        }
        if (HIWORD(w)==BN_CLICKED && id==kSetupApply && l && reinterpret_cast<HWND>(l)==GetDlgItem(dlg,id) &&
            !view->updating && view->can_apply()) {
            if (view->manual) {
                const auto& slot=view->modes.closing_slot();
                const int loc=slot.exit_id(kMarkets[0],true);
                if (slot_market(panel,slot)!="NASDAQ" || !checked(panel.window,loc) ||
                    checked(panel.window,slot.exit_id(kMarkets[0],false)) || !checked(panel.window,slot.enabled) ||
                    !selected_route(panel,&slot)) return TRUE;
                CheckDlgButton(panel.window,loc,BST_UNCHECKED);
            }
            auto& picks=view->modes.picks(panel);
            picks=std::make_shared<ExitPicks>(view->draft);
            picks->resolve(view->modes.scan(panel));
            EndDialog(dlg,kSetupApply);
            return TRUE;
        }
        if (HIWORD(w)==BN_CLICKED && id>=kSetupKind && id<kSetupKind+4) {
            view->detail(dlg,id-kSetupKind);
            return TRUE;
        }
        if (HIWORD(w)==STN_CLICKED && id>=kSetupState && id<kSetupState+4) {
            view->detail(dlg,id-kSetupState);
            return TRUE;
        }
        if (HIWORD(w)==STN_CLICKED && id>=kSetupField && id<kSetupField+4) {
            view->detail(dlg,id-kSetupField);
            return TRUE;
        }
        if (HIWORD(w)==BN_CLICKED && id>=kSetupTab && id<kSetupTab+3) {
            view->page_chosen=true;
            view->show(dlg,id-kSetupTab);
            return TRUE;
        }
        if (HIWORD(w)==BN_CLICKED && id==kSetupReload && !exit_busy(panel) && !panel.closing) {
            SetFocus(GetDlgItem(dlg,kSetupTab+view->page));
            begin_exit_read(panel,setup_close_second(panel));
            exit_hint(panel);
            view->show(dlg,view->page);
            return TRUE;
        }
    }
    if (msg==WM_ERASEBKGND) {
        const auto dc=reinterpret_cast<HDC>(w);
        RECT client{}; GetClientRect(dlg,&client);
        FillRect(dc,&client,panel.background);
        input_style::fill(dc,{24,388,client.right-24,389},kLine);
        input_style::fill(dc,{24,client.bottom-64,client.right-24,client.bottom-63},kLine);
        return TRUE;
    }
    if (msg==WM_CTLCOLOREDIT || msg==WM_CTLCOLORSTATIC || msg==WM_CTLCOLORLISTBOX) {
        const auto dc=reinterpret_cast<HDC>(w);
        const int id=GetDlgCtrlID(reinterpret_cast<HWND>(l));
        const bool field=msg==WM_CTLCOLORLISTBOX || id==kSetupFull;
        SetTextColor(dc,field || id==kSetupTitle ? kInk :
                     id>=kSetupState && id<kSetupState+4 ? view->states[id-kSetupState] :
                     id==kSetupNotice && !read_status(panel).empty() ? kWarnText :
                     id==kSetupLegend || id==kSetupFullTitle ? kAccentHover : kLabel);
        SetBkColor(dc,field ? kWell : kCard);
        return reinterpret_cast<INT_PTR>(field ? well_brush() : panel.background);
    }
    if (msg==WM_DRAWITEM) {
        const auto& item=*reinterpret_cast<const DRAWITEMSTRUCT*>(l);
        buffer_item(item,[&](DRAWITEMSTRUCT local) {
            if (local.CtlID==static_cast<UINT>(kSetupTab+view->page) || local.CtlID==kSetupApply) local.CtlID=IDOK;
            if (view->detail_row>=0 && local.CtlID==static_cast<UINT>(kSetupKind+view->detail_row))
                local.itemState|=ODS_CHECKED;
            paint_button(panel,local);
        });
        return TRUE;
    }
    return FALSE;
}

void view_exits(Panel& panel,bool second=false) {
    if (panel.exit_dialog || panel.closing) return;
    ExitView view(panel,second);
    begin_exit_read(panel,setup_close_second(panel));
    exit_hint(panel);
    alignas(DWORD) const struct {
        DLGTEMPLATE dialog;
        WORD menu, window_class, title;
    } layout{{WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME,0,0,0,0,300,200},0,0,0};
    const auto result=DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&layout.dialog,
        GetAncestor(panel.window,GA_ROOT),exit_setup_proc,reinterpret_cast<LPARAM>(&view));
    panel.exit_dialog=nullptr;
    if (result==kSetupApply && view.manual) show_routes(panel,false);
    if (result==-1) append(panel,L"Cannot open auction templates.\n");
    exit_hint(panel);
}

void render_card(HDC dc, const RECT& client) {
    HBRUSH canvas = CreateSolidBrush(kCard);
    FillRect(dc, &client, canvas);
    DeleteObject(canvas);
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    const float bottom=static_cast<float>(client.bottom-4);
    Gdiplus::SolidBrush divider(gdip_color(kLine));
    g.FillRectangle(&divider,776,0,1,static_cast<int>(client.bottom)-8);
    for (int y : {91,218,429}) g.FillRectangle(&divider,24,y,734,1);
    g.FillRectangle(&divider,548,235,1,112);
    for (int y : {263,345,481}) g.FillRectangle(&divider,796,y,412,1);
    Gdiplus::Pen stroke(gdip_color(kLabel),1.55f);
    stroke.SetLineCap(Gdiplus::LineCapRound,Gdiplus::LineCapRound,Gdiplus::DashCapRound);
    // Entry, schedule, feed and journal: a small, unboxed set of line icons.
    g.DrawLine(&stroke,25,112,38,112);
    g.DrawLine(&stroke,32,106,38,112);
    g.DrawLine(&stroke,32,118,38,112);
    g.DrawEllipse(&stroke,798,7,16,16);
    g.DrawLine(&stroke,806,10,806,15);
    g.DrawLine(&stroke,806,15,810,17);
    Gdiplus::Point pulse[]={{797,365},{802,365},{805,358},{809,372},{812,365},{816,365}};
    g.DrawLines(&stroke,pulse,6);
    for(int y : {498,504,510}) {
        g.DrawLine(&stroke,798,y,800,y);
        g.DrawLine(&stroke,804,y,814,y);
    }
    round_rect(g,795.5f,526.5f,1208.5f,bottom-33.5f,7.f,kWell,kLine);
    round_rect(g,16.0f,10.0f,21.0f,44.0f,2.0f,kDangerText,kDangerText,false);
}

void paint_card(Panel& panel, HDC target) {
    RECT client{}, clip{}, damage{};
    GetClientRect(panel.window, &client);
    if (GetClipBox(target, &clip) == ERROR || !IntersectRect(&damage, &clip, &client)) return;
    if (!panel.card.matches(client.right, client.bottom)) {
        if (!panel.card.create(target, client.right, client.bottom)) {
            render_card(target, client);
            return;
        }
        render_card(panel.card.dc(), client);
    }
    BitBlt(target, damage.left, damage.top, damage.right - damage.left, damage.bottom - damage.top,
           panel.card.dc(), damage.left, damage.top, SRCCOPY);
}

void paint_status(const Panel& panel, const DRAWITEMSTRUCT& item) {
    FillRect(item.hDC, &item.rcItem, panel.background);
    wchar_t caption[96]{};
    GetWindowTextW(item.hwndItem, caption, static_cast<int>(std::size(caption)));
    const bool running = panel.worker.joinable();
    COLORREF fill = kSoft, border = kLine, text = kLabel, dot = kMuted;
    if (panel.review || (running && panel.armed && !panel.stop)) {
        fill = kDangerFill; border = kDangerLine; text = kDangerText; dot = kDangerText;
    } else if (running || panel.armed || panel.outcome != auto_live_runtime::StartOutcome::none) {
        fill = kWarnFill; border = kWarnLine; text = kWarnText; dot = kWarnText;
    }
    HGDIOBJ old_font = SelectObject(item.hDC, panel.label ? panel.label : panel.normal);
    SIZE measure{};
    GetTextExtentPoint32W(item.hDC, caption, static_cast<int>(wcslen(caption)), &measure);
    const int height = item.rcItem.bottom - item.rcItem.top;
    const int width = (std::min)(static_cast<int>(measure.cx) + 48, static_cast<int>(item.rcItem.right - item.rcItem.left));
    const RECT pill{item.rcItem.right - width, item.rcItem.top, item.rcItem.right, item.rcItem.bottom};
    {
        Gdiplus::Graphics g(item.hDC);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        round_rect(g, pill.left + 0.5f, pill.top + 0.5f, pill.right - 0.5f, pill.bottom - 0.5f,
                   6.0f, fill, border);
        Gdiplus::SolidBrush mark(gdip_color(dot));
        g.FillEllipse(&mark, static_cast<float>(pill.left + 14), pill.top + height / 2.0f - 4.0f, 8.0f, 8.0f);
    }
    RECT label{pill.left + 28, pill.top, pill.right - 12, pill.bottom};
    SetBkMode(item.hDC, TRANSPARENT);
    SetTextColor(item.hDC, text);
    DrawTextW(item.hDC, caption, -1, &label, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(item.hDC, old_font);
}

void paint_button(const Panel& panel, const DRAWITEMSTRUCT& item) {
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool hover = panel.hover == item.hwndItem;
    const bool save = item.CtlID == IDOK;
    const bool primary = item.CtlID == kStart || save ||
        (panel.exit_issue && item.CtlID == static_cast<UINT>(panel.second_exit_issue ? kExitSetup2 : kExitSetup));
    const bool danger = item.CtlID == kStop;
    COLORREF fill = pressed ? kWell : hover ? kRowHover : kSoft;
    COLORREF border = hover ? kFieldHover : kField, text = kHeaderText;
    if (item.CtlID>=kSetupKind && item.CtlID<kSetupKind+4 && (item.itemState&ODS_CHECKED)) {
        fill=kAccentTint;
        border=kAccent;
        text=kAccentHover;
    }
    if (item.CtlID == kStart) {
        fill = border = pressed ? RGB(143, 30, 49) : hover ? RGB(204, 49, 75) : RGB(183, 36, 60);
        text = RGB(255, 255, 255);
    } else if (primary) {
        fill = border = pressed ? kAccentDark : hover ? kAccentHover : kAccent;
        text = kOnAccent;
    } else if (danger) {
        fill = pressed ? RGB(36, 14, 18) : hover ? RGB(70, 26, 32) : kDangerFill;
        border = hover ? RGB(185, 64, 72) : kDangerLine;
        text = kDangerText;
    }
    if (disabled) {
        fill = kCard;
        border = kLine;
        text = kDisabled;
    }
    FillRect(item.hDC, &item.rcItem, panel.background);
    {
        Gdiplus::Graphics g(item.hDC);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        const float bottom = static_cast<float>(item.rcItem.bottom);
        round_rect(g, item.rcItem.left + 0.5f, item.rcItem.top + 0.5f, item.rcItem.right - 0.5f, bottom - 0.5f,
                   6.0f, fill, border);
        if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) {
            Gdiplus::GraphicsPath ring;
            const float l = item.rcItem.left + 2.5f, t = item.rcItem.top + 2.5f;
            const float r = item.rcItem.right - 3.0f, b = bottom - 3.0f, d = 12.0f;
            ring.AddArc(l, t, d, d, 180.0f, 90.0f);
            ring.AddArc(r - d, t, d, d, 270.0f, 90.0f);
            ring.AddArc(r - d, b - d, d, d, 0.0f, 90.0f);
            ring.AddArc(l, b - d, d, d, 90.0f, 90.0f);
            ring.CloseFigure();
            Gdiplus::Pen pen(primary ? Gdiplus::Color(200, 255, 255, 255) : gdip_color(kAccent), 1.5f);
            g.DrawPath(&pen, &ring);
        }
    }
    wchar_t caption[128]{};
    GetWindowTextW(item.hwndItem, caption, static_cast<int>(std::size(caption)));
    HGDIOBJ old_font = SelectObject(item.hDC, panel.normal);
    SetBkMode(item.hDC, TRANSPARENT);
    SetTextColor(item.hDC, text);
    RECT bounds = item.rcItem;
    if (pressed) OffsetRect(&bounds, 0, 1);
    DrawTextW(item.hDC, caption, -1, &bounds, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(item.hDC, old_font);
}

void show_finished_status(Panel& panel) {
    using auto_live_runtime::StartOutcome;
    const HWND status = GetDlgItem(panel.window, kStatus);
    if (panel.review || panel.armed) {
        panel.captions.set(status, panel.review ? L"CHECK POSITION NOW" : L"STOPPED - CHECK LOG");
        return;
    }
    struct Notice { StartOutcome outcome; const wchar_t* caption; const char* message; };
    static constexpr Notice notices[] = {
        {StartOutcome::blacklist_changed, L"BLACKLIST CHANGED", auto_live_runtime::blacklist_change_notice},
        {StartOutcome::other_live_copy, L"OTHER LIVE COPY",
         "Not armed: close the other copy only if idle."},
        {StartOutcome::installation_unverified, L"CHECK LIVE COPIES",
         "Not armed: cannot verify running copies."},
        {StartOutcome::ledger_unavailable, L"LEDGER UNAVAILABLE",
         "Not armed: cannot open the ledger. Check other instances and file access. Do not delete it."},
        {StartOutcome::window_ended, L"ENTRY WINDOW ENDED",
         "Not armed: the entry window ended. See Run activity for the cutoff and current ET time."},
        {StartOutcome::clock_or_window, L"CHECK ET WINDOW",
         "Not armed: check the clock, trading day and selected Eastern time windows."},
        {StartOutcome::clock_offset, L"CHECK CLOCK",
         "Last start blocked: PC time outside the limit. Sync time outside trading, then recheck."},
        {StartOutcome::clock_step, L"CHECK CLOCK",
         "Last start blocked: clock changed. Wait for stable time and recheck."},
        {StartOutcome::clock_unverified, L"CHECK CLOCK",
         "Last start blocked: auction exit requires a time sample. Check network and NTP (UDP 123)."},
        {StartOutcome::feed_failed, L"FEED SETUP FAILED",
         "Not armed: feed setup failed. Check Run activity and reconnect the market board."},
        {StartOutcome::stopped_before_arm, L"START CANCELED",
         "Not armed: a stop was requested during startup."},
        {StartOutcome::blocked, L"START BLOCKED",
         "Not armed: see Run activity for the startup check that did not pass."},
    };
    for (const auto& notice : notices) {
        if (panel.outcome != notice.outcome) continue;
        panel.captions.set(status, notice.caption);
        panel.exit_color = kWarnText;
        std::string message = notice.message;
        if ((panel.outcome == StartOutcome::other_live_copy ||
             panel.outcome == StartOutcome::installation_unverified) && !panel.blocker.empty())
            message += "  /  " + panel.blocker;
        std::wstring warning = panel_language::widen(message);
        if (panel.outcome == StartOutcome::window_ended && !panel.blocker.empty())
            warning = L"ENTRY WINDOW ENDED  /  " + panel_language::widen(panel.blocker);
        panel.captions.set(GetDlgItem(panel.window, kWarning), warning);
        if (panel.startup_notice) panel.startup_notice(message.c_str());
        return;
    }
    panel.captions.set(status, L"NOT ARMED");
}

constexpr int kMinimizeOnClose = close_dialog::minimize;

int ask_close(const Panel& panel, HWND owner) {
    using panel_language::translate;
    // Includes validation and waiting for the trading window. "armed" alone
    // can be false during startup or remain true after a completed run.
    const bool live = panel.worker.joinable() && panel.order_run;
    const bool stopping = live && panel.stop.load();
    const bool scheduled = live && !stopping && !panel.scheduled_et.empty();
    const auto pid = L"PID " + std::to_wstring(GetCurrentProcessId());
    close_dialog::Prompt prompt;
    prompt.urgent = live || panel.review;
    prompt.caption = translate("Imbalance Auto Order Next") + L"  |  " + pid;
    prompt.question = translate(panel.review ? "Exit with an active alert?" :
        !live ? "Exit Imbalance Next?" : stopping ? "Exit after the live strategy stops?" :
        scheduled ? "Cancel the schedule and exit?" : "Stop the live strategy and exit?");
    prompt.context = translate(panel.review ? "Review required" : stopping ? "Stopping strategy" :
        scheduled ? "SCHEDULED" : live ? "Live strategy" : panel.worker.joinable() ? "Checking route" :
        panel.armed ? "Strategy stopped" : "Not armed") + L"    \u00b7    " + pid;
    prompt.exit_label = translate(live ? "Stop and exit" : "Exit");

    if (live) {
        prompt.body = translate(stopping ?
            "Cancel keeps this window open. It won't restart the strategy." :
            "The strategy can still send live orders while you decide or when the app is minimized.");
        prompt.hint = scheduled ? translate("Scheduled once: " + panel.scheduled_et) :
            translate("Exiting stops monitoring and new orders, including exits.");
    } else {
        prompt.body = translate("Unsaved changes will be lost.");
        prompt.hint = translate("Minimize to keep Imbalance Next running.");
    }
    if (live || panel.review || panel.armed) {
        prompt.caution = translate("Exiting does not cancel orders or close positions.");
        prompt.explanation = translate("Orders already sent may still fill.");
        if (panel.review)
            prompt.explanation += L"\r\n" + translate("Check orders, fills and positions in PPro8.");
    }
    return close_dialog::show(owner,prompt,panel.gdiplus != 0);
}

void keep_review_visible(Panel& panel) {
    panel.closing = false;
    panel.asking_close = true;
    panel_language::confirm(GetAncestor(panel.window, GA_ROOT),
        "Reconcile open orders, fills and positions in PPro8 now. Close again after review.",
        "Position review required", MB_OK | MB_ICONWARNING);
    panel.asking_close = false;
}

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_NCCREATE) {
        const auto cs = reinterpret_cast<const CREATESTRUCTW*>(l);
        auto* panel = static_cast<Panel*>(cs->lpCreateParams);
        panel->window = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(panel));
    }
    auto* panel = reinterpret_cast<Panel*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!panel) return DefWindowProcW(window, message, w, l);
    switch (message) {
    case WM_CREATE:
        create_controls(*panel);
        load_blacklist(*panel);
        
        return 0;
    case WM_NOTIFY: {
        const auto* hdr=reinterpret_cast<const NMHDR*>(l);
        if (!hdr || hdr->hwndFrom!=panel->limit_tips || hdr->code!=TTN_GETDISPINFOW) break;
        auto* info=reinterpret_cast<NMTTDISPINFOW*>(l);
        const int id=GetDlgCtrlID(reinterpret_cast<HWND>(hdr->idFrom));
        for (const auto& tip:limit_tips) if (tip.id==id) {
            info->lpszText=const_cast<wchar_t*>(panel_language::simplified_chinese ? tip.zh : tip.en);
            return 0;
        }
        break;
    }
    case WM_SHOWWINDOW:
        if (w) refresh_routes(*panel);
        break;
    case WM_CTLCOLORSTATIC: {
        const HDC dc = reinterpret_cast<HDC>(w);
        const HWND child = reinterpret_cast<HWND>(l);
        const int id = GetDlgCtrlID(child);
        if (id == kConsole) {
            SetBkColor(dc, kWell);
            SetTextColor(dc, kBody);
            return reinterpret_cast<LRESULT>(well_brush());
        }
        wchar_t class_name[8]{};
        GetClassNameW(child, class_name, static_cast<int>(std::size(class_name)));
        if (_wcsicmp(class_name, L"Edit") == 0 && id != kLogPath) {
            // Read-only edits report as static controls; keep them styled like inputs.
            SetBkColor(dc, kWell);
            SetTextColor(dc, IsWindowEnabled(child) ? kInk : kDisabled);
            return reinterpret_cast<LRESULT>(well_brush());
        }
        SetBkColor(dc, kCard);
        SetBkMode(dc, TRANSPARENT);
        COLORREF color = kLabel;
        if (id == kWarning) color = panel->review ? kDangerText : panel->exit_color;
        else if (id == kRealOrders) color = kDangerText;
        else if (id==kBudgetHint) color=kAccentHover;
        else if (reinterpret_cast<HFONT>(SendMessageW(child,WM_GETFONT,0,0))==panel->section) color=kInk;
        else if (id==kLimitAction) color=panel->share_limit_warning ? kWarnText : kBody;
        else if (id == kExitHint) color = panel->exit_issue ? kWarnText : kBody;
        else if (id == kNasdaqLabel || id == kNyseLabel || id == kAmexLabel)
            color = IsWindowEnabled(child) ? kInk : kDisabled;
        else if (id == kMetrics || id == kPpro || id == kTemplateMode || id == kLogPath) color = kMuted;
        else if (reinterpret_cast<HFONT>(SendMessageW(child, WM_GETFONT, 0, 0)) == panel->title) color = kInk;
        SetTextColor(dc, color);
        return reinterpret_cast<LRESULT>(panel->background);
    }
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLOREDIT:
        SetBkColor(reinterpret_cast<HDC>(w), kWell);
        SetTextColor(reinterpret_cast<HDC>(w), kInk);
        return reinterpret_cast<LRESULT>(well_brush());
    case WM_ERASEBKGND:
    case WM_PRINTCLIENT:
        paint_card(*panel, reinterpret_cast<HDC>(w));
        return 1;
    case WM_DRAWITEM: {
        const auto* item = reinterpret_cast<const DRAWITEMSTRUCT*>(l);
        if (item && (item->CtlType == ODT_STATIC || item->CtlType == ODT_BUTTON)) {
            buffer_item(*item, [&](const DRAWITEMSTRUCT& local) {
                if (local.CtlType == ODT_STATIC) paint_status(*panel, local);
                else paint_button(*panel, local);
            });
            return TRUE;
        }
        break;
    }
    case WM_CLOSE:
        if (!panel->asking_close && !panel->closing)
            PostMessageW(GetAncestor(window, GA_ROOT), WM_CLOSE, 0, 0);
        return 0;
    case WM_COMMAND:
        if (panel->closing && LOWORD(w) != kStop) return 0;
        if ((HIWORD(w)==EN_CHANGE && (LOWORD(w)==kAmount || LOWORD(w)==kMaxPrice || LOWORD(w)==kFillUsd)) ||
            (HIWORD(w)==BN_CLICKED && LOWORD(w)==kBudgetTop)) {
            if (panel->worker.joinable()) return 0;
            if (LOWORD(w)==kAmount && panel->independent_fill_usd)
                SetDlgItemTextW(window,kFillUsd,text(window,kAmount).c_str());
            update_limit_notes(*panel,Auctions(*panel));
            return 0;
        }
        if (HIWORD(w) == EN_CHANGE && (LOWORD(w) == kEntryShares || LOWORD(w) == kFillShares)) {
            exit_hint(*panel);
            return 0;
        }
        for (const auto& slot:kSlots) if (LOWORD(w)==slot.time) {
            if (HIWORD(w)==EN_CHANGE) exit_hint(*panel);
            if (HIWORD(w)==EN_KILLFOCUS && !panel->worker.joinable())
                normalize_window(window,slot.time,text(window,slot.time));
            return 0;
        }
        if (HIWORD(w) == EN_CHANGE && LOWORD(w) == kSettings) {
            if (GetDlgItem(window, kRouteCheck)) {
                refresh_routes(*panel);
                active(*panel, panel->worker.joinable());
            }
            
            return 0;
        }
        if (HIWORD(w)==EN_CHANGE && (LOWORD(w)==kEntryPct || LOWORD(w)==kEntryAbsolute || LOWORD(w)==kMaxMove)) {
            preview_entry_limits(*panel);
            return 0;
        }

        if (LOWORD(w)>=kPresetBase && LOWORD(w)<kPresetBase+4 && !panel->worker.joinable()) {
            const int id=LOWORD(w);
            if (HIWORD(w)==CBN_DROPDOWN) {
                panel->browsing_preset=id;
                panel->previous_preset=SendDlgItemMessageW(window,id,CB_GETCURSEL,0,0);
                return 0;
            }
            if (panel->browsing_preset==id) {
                if (HIWORD(w)==CBN_SELCHANGE) return 0; // Highlight only, not a committed strategy.
                if (HIWORD(w)==CBN_SELENDCANCEL)
                    SendDlgItemMessageW(window,id,CB_SETCURSEL,panel->previous_preset,0);
                if (HIWORD(w)==CBN_CLOSEUP) panel->browsing_preset=0;
            }
        }
        if (HIWORD(w)==CBN_SELCHANGE || HIWORD(w)==CBN_SELENDCANCEL || HIWORD(w)==CBN_CLOSEUP) {
            const int id=LOWORD(w);
            if ((id>=kOpenEntryType && id<=kClose2EntryType) ||
                (id>=kRouteBase && id<kRouteBase+12) || (id>=kPresetBase && id<kPresetBase+4)) {
                if (!panel->worker.joinable()) show_routes(*panel,false);
                return 0;
            }
            for (const auto& row : kMarkets) if (LOWORD(w)==row.route) {
                if (!panel->worker.joinable() && IsWindowEnabled(GetDlgItem(window,row.route)))
                    show_routes(*panel,false);
                return 0;
            }
        }
        if (HIWORD(w) != BN_CLICKED) break;
        for (const auto& slot:kSlots) if (LOWORD(w)==slot.enabled) {
            if (!panel->worker.joinable() && checked(window,slot.enabled) && text(window,slot.time).empty())
                SetDlgItemTextW(window,slot.time,slot.initial);
            active(*panel,panel->worker.joinable());
            return 0;
        }
        for (const auto& row : kMarkets) {
            const int id = LOWORD(w);
            if (id == row.moo || id == row.loo || id == row.moc || id == row.loc ||
                (id>=kExitBase && id<kExitBase+12)) {
                if (!panel->worker.joinable()) show_routes(*panel,false);
                return 0;
            }
        }
        switch (LOWORD(w)) {
        case kUseOrderCap: {
            if (panel->worker.joinable()) return 0;
            const bool link=checked(window,kUseOrderCap);
            if (link && !panel->independent_fill_usd) {
                panel->independent_fill_usd=text(window,kFillUsd);
                SetDlgItemTextW(window,kFillUsd,text(window,kAmount).c_str());
            } else if (!link && panel->independent_fill_usd) {
                SetDlgItemTextW(window,kFillUsd,panel->independent_fill_usd->c_str());
                panel->independent_fill_usd.reset();
            }
            EnableWindow(GetDlgItem(window,kFillUsd),!link);
            limit_hints(window);
            return 0;
        }
        case kExitSetup: case kExitSetup2:
            if (!panel->worker.joinable() && IsWindowEnabled(GetDlgItem(window,LOWORD(w))))
                view_exits(*panel,LOWORD(w)==kExitSetup2);
            return 0;
        case kRouteCheck:
            if (!panel->worker.joinable() && IsWindowEnabled(GetDlgItem(window, kRouteCheck))) {
                // An external strategy may have changed since this pane was opened.
                refresh_routes(*panel);
                const auto route = selected_route(*panel);
                if (routes_ready(*panel)) start_worker(*panel,Job::route,{},route.value_or(""));
                else append(*panel, L"Strategy changed. Check the markets and select the entry route again.\n");
            }
            return 0;

        case kStart: {
            const auto button = GetDlgItem(window, kStart);
            if (panel->enable_action && button && button == reinterpret_cast<HWND>(l) &&
                IsWindowEnabled(button) && IsWindowEnabled(GetAncestor(window, GA_ROOT))) {
                panel->enable_action = false;
                start(*panel);
            }
            return 0;
        }
        case kEntrySave:
            if (!panel->worker.joinable() && uses_main_strategy(*panel) && panel->save_strategy) {
                std::string error;
                const bool saved = panel->save_strategy(error);
                append(*panel, (saved ? L"Strategy saved.\n" : L"Cannot save strategy: " + panel_language::widen(error) + L"\n"));
                if (saved) refresh_routes(*panel);
            }
            return 0;
        case kEditBlacklist: edit_blacklist(*panel); return 0;
        case kStop:
            if (panel->worker.joinable() && !panel->stop.exchange(true)) {
                if (!panel->review) panel->captions.set(GetDlgItem(window, kStatus), L"STOPPING");
                append(*panel, L"Stop requested. In-flight requests may still complete.\n");
            }
            active(*panel, panel->worker.joinable());
            return 0;
        case kMerge: case kImport: case kBrowse: {
            if (panel->worker.joinable()) return 0;
            const int action = LOWORD(w);
            wchar_t chosen[32768]{};
            OPENFILENAMEW picker{};
            picker.lStructSize = sizeof(picker);
            picker.hwndOwner = GetAncestor(window, GA_ROOT);
            const auto filter = action == kMerge ? panel_language::file_filter(L"Symbol blacklist (*.txt)", L"*.txt")
                                                 : panel_language::file_filter(L"Saved strategy (*.ini)", L"*.ini");
            picker.lpstrFilter = filter.c_str();
            picker.lpstrFile = chosen;
            picker.nMaxFile = static_cast<DWORD>(std::size(chosen));
            picker.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
            if (!GetOpenFileNameW(&picker)) return 0;
            if (action == kBrowse) SetDlgItemTextW(window, kSettings, chosen);
            else if (action == kMerge) {
                if (panel_language::confirm(picker.hwndOwner, "Add symbols from this file to the existing blacklist?",
                    "Merge list", MB_YESNO | MB_DEFBUTTON2) == IDYES)
                    append(*panel, merge_blacklist(*panel, chosen) ? L"Blacklist merged.\n" : L"Cannot merge blacklist.\n");
            } else if (panel_language::confirm(picker.hwndOwner,
                "Replace main strategies and unsaved edits? Saved settings are backed up. Blacklist and exit templates stay separate.",
                "Import strategy", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES) {
                std::string error;
                append(*panel, import_settings(*panel, chosen, error) ? L"Strategy imported. Check the settings before enabling live orders.\n"
                    : L"Import failed. " + panel_language::widen(error) + L"\n");
                
            }
            return 0;
        }
        case kStrategy:
            if (panel->back_to_strategies) panel->back_to_strategies();
            return 0;
        case kLogs: {
            const auto path = panel->directory / L"logs";
            std::error_code error;
            std::filesystem::create_directory(path, error);
            if (!error) open_item(*panel, path);
            else append(*panel, L"Cannot open the audit folder.\n");
            return 0;
        }
        }
        break;
    case kSchedule: {
        if (!l || !panel->worker.joinable() || !panel->order_run || panel->stop || panel->closing ||
            panel->review || panel->owns_feed || panel->armed) return FALSE;
        panel->scheduled_et = *reinterpret_cast<const std::string*>(l);
        const bool waiting = !panel->scheduled_et.empty();
        const auto notice = waiting ? "Scheduled once: " + panel->scheduled_et : "Live strategy: starting";
        panel->captions.set(GetDlgItem(window,kStatus), waiting ? L"SCHEDULED" : L"CHECKING SETTINGS");
        panel->captions.set(GetDlgItem(window,kStop), waiting ? L"Cancel schedule" : L"Stop new orders");
        panel->exit_color = kWarnText;
        panel->captions.set(GetDlgItem(window,kWarning), waiting ? panel_language::widen(notice) : L"");
        if (panel->startup_notice) panel->startup_notice(notice.c_str());
        return TRUE;
    }
    case kTakeFeed:
        if (!panel->worker.joinable() || panel->stop || panel->closing || panel->review || panel->owns_feed ||
            !panel->scheduled_et.empty())
            return FALSE;
        if (panel->switch_feed) {
            panel->switch_feed(true);
            panel->owns_feed = true;
        }
        panel->captions.set(GetDlgItem(window, kStatus), L"STARTING LIVE");
        return TRUE;
    case kOutput: {
        std::unique_ptr<std::wstring> output(reinterpret_cast<std::wstring*>(l));
        const auto budget=output->rfind(L"ORDER BUDGET LEFT: $");
        if (budget!=std::wstring::npos && (!budget || (*output)[budget-1]==L'\n')) {
            panel->live_budget=output->substr(budget,output->find(L'\n',budget)-budget);
            panel->captions.set(GetDlgItem(window,kBudgetHint),panel->live_budget);
        }
        auto alert = output->find(L"POSITION REVIEW:");
        if (alert == std::wstring::npos) alert = output->find(L"ORDER REVIEW:");
        if (alert == std::wstring::npos && output->rfind(L"METRICS: ", 0) == 0) {
            panel->captions.set(GetDlgItem(window,kMetrics),output->substr(9));
            return 0;
        }
        if (!panel->review) {
            for (const auto* prefix : {L"EXIT FLAT: ", L"EXIT PARTIAL: ", L"EXIT WAITING: "}) {
                const auto at = output->find(prefix);
                if (at == std::wstring::npos) continue;
                panel->exit_color = prefix[5] == L'F' ? RGB(57,196,134) :
                                    prefix[5] == L'P' ? RGB(245,145,51) : RGB(237,189,68);
                panel->captions.set(GetDlgItem(window,kWarning),output->substr(at, output->find(L'\n', at)-at));
            }
        }
        if (alert != std::wstring::npos) {
            panel->review = true;
            panel->captions.set(GetDlgItem(window, kStatus), L"CHECK POSITION NOW");
            panel->captions.set(GetDlgItem(window,kWarning),output->substr(alert, output->find(L'\n', alert) - alert));
            MessageBeep(MB_ICONHAND);
            FlashWindow(GetAncestor(window, GA_ROOT), TRUE);
        }
        if (output->find(L"AUTO LIVE ARMED.") != std::wstring::npos) {
            panel->armed = true;
            if (!panel->stop && !panel->review) panel->captions.set(GetDlgItem(window, kStatus), L"ARMED - REAL ORDERS");
        }
        append(*panel, *output);
        return 0;
    }
    case kPath: {
        std::unique_ptr<std::wstring> path(reinterpret_cast<std::wstring*>(l));
        SetDlgItemTextW(window, kLogPath, path->c_str());
        return 0;
    }
    case WM_TIMER:
        if (w!=kExitPoll || !exit_busy(*panel)) break;
        if (WaitForSingleObject(panel->exit_probe->reader.native_handle(),0)!=WAIT_OBJECT_0) return 0;
        panel->exit_probe->reader.join();
        KillTimer(window,kExitPoll);
        if (panel->closing) {
            PostMessageW(GetAncestor(window, GA_ROOT), WM_CLOSE, 0, 0);
            return 0;
        }
        if (panel->exit_probe->stop) panel->exit_probe->success=false;
        if (panel->exit_probe->success && panel->exit_probe->data.error.empty()) {
            panel->exit_probe->second=panel->exit_probe->data;
            if (!panel->exit_picks) panel->exit_picks=std::make_shared<ExitPicks>();
            if (!panel->second_exit_picks) panel->second_exit_picks=std::make_shared<ExitPicks>();
            panel->exit_picks->resolve(panel->exit_probe->data);
            panel->second_exit_picks->resolve(panel->exit_probe->second);
        }
        exit_hint(*panel);
        if (panel->exit_dialog) SendMessageW(panel->exit_dialog,kExitUpdated,0,0);
        return 0;
    case kFinished:
        if (panel->worker.joinable()) panel->worker.join();
        panel->scheduled_et.clear();
        panel->captions.set(GetDlgItem(window,kStop), L"Stop new orders");
        panel->outcome = static_cast<auto_live_runtime::StartOutcome>(l);
        if (panel->outcome==auto_live_runtime::StartOutcome::blacklist_changed) load_blacklist(*panel);
        if (panel->outcome == auto_live_runtime::StartOutcome::armed) panel->armed = true;
        if (panel->owns_feed && panel->switch_feed) panel->switch_feed(false);
        panel->owns_feed = false;
        panel->captions.set(GetDlgItem(window,kMetrics),L"No active feed metrics");
        panel->snapshot.clear();
        if (panel->closing && panel->review) keep_review_visible(*panel);
        if (panel->closing) {
            PostMessageW(GetAncestor(window, GA_ROOT), WM_CLOSE, 0, 0);
            return 0;
        }
        active(*panel, false);
        refresh_routes(*panel);
        
        show_finished_status(*panel);
        append(*panel, L"Run finished (code " + std::to_wstring(w) + L").\n");
        return 0;
    case WM_DESTROY:
        if (exit_busy(*panel)) {
            panel->exit_probe->stop=true;
            panel->exit_probe->reader.join();
        }
        panel->exit_probe.reset();
        panel->exit_picks.reset();
        panel->card.reset();
        if (panel->background) DeleteObject(panel->background);
        if (panel->soft) DeleteObject(panel->soft);
        for (HFONT font : {panel->section, panel->label, panel->note, panel->mono})
            if (font) DeleteObject(font);
        panel->background = panel->soft = nullptr;
        panel->section = panel->label = panel->note = panel->mono = nullptr;
        if (panel->gdiplus) Gdiplus::GdiplusShutdown(panel->gdiplus);
        panel->gdiplus = 0;
        panel->window = nullptr;
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}
} // namespace

bool create(Panel& panel, HWND parent, int x, int y, HFONT normal, HFONT title, void (*back)(),
            bool (*save_strategy)(std::string&)) {
    wchar_t image[32768]{};
    const DWORD length = GetModuleFileNameW(nullptr, image, static_cast<DWORD>(std::size(image)));
    if (!length || length >= std::size(image)) return false;
    panel.directory = std::filesystem::path(std::wstring(image, length)).parent_path();
    panel.normal = normal;
    panel.title = title;
    panel.back_to_strategies = back;
    panel.save_strategy = save_strategy;
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.lpfnWndProc = window_proc;
    wc.hInstance = instance;
    wc.lpszClassName = kClass;
    wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    return CreateWindowExW(WS_EX_CONTROLPARENT, kClass, L"",
        WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, x, y, kWidth, kHeight,
        parent, nullptr, instance, &panel) != nullptr;
}

void set_endpoint(Panel& panel, const std::string& caption) {
    if (panel.window) panel.captions.set(GetDlgItem(panel.window, kPpro), panel_language::widen(caption));
}

bool edit_symbol_filter(Panel& panel, std::string& filter) {
    if (!panel.window) return false;
    SymbolListEditor editor{panel, {}, &filter};
    for (const char ch : filter) {
        if (ch == '\n') editor.initial += L'\r';
        editor.initial += static_cast<unsigned char>(ch);
    }
    return open_symbol_list(editor) == IDOK;
}

void set_exit_reference(Panel& panel, const market::Row* row) {
    if (!panel.window) return;
    const std::string symbol = row ? row->symbol : std::string{};
    const auto value = row && row->continuous && *row->continuous > 0 && *row->continuous <= 1000000
        ? row->continuous : std::nullopt;
    const auto auction = row && row->auction && *row->auction > 0 && *row->auction <= 1000000
        ? row->auction : std::nullopt;
    if (symbol == panel.exit_symbol && value == panel.exit_cntpx && auction == panel.entry_auction) return;
    panel.entry_auction = auction;
    panel.exit_symbol = symbol;
    panel.exit_cntpx = value;
    wchar_t price[32] = L"--";
    if (value) swprintf_s(price, L"%.4f", *value);
    const auto display = symbol.empty() ? L"" : panel_language::widen(symbol) + L"  |  " + price;
    panel.captions.set(GetDlgItem(panel.window,kExitReference),display);
    preview_entry_limits(panel);
    
}

void refresh_exit_hint(Panel& panel) {
    if (panel.window) exit_hint(panel);
}

bool idle_for_sync(const Panel& panel) {
    return panel.window && !panel.worker.joinable() && !panel.owns_feed && panel.scheduled_et.empty() &&
        !panel.review && !panel.asking_close && !panel.closing && !panel.exit_dialog && !exit_busy(panel) &&
        !panel.clock_syncing;
}

void refresh_language(Panel& panel) {
    if (!panel.window) return;
    panel.captions.refresh();
    limit_hints(panel.window);
    for (const auto& row : kMarkets) populate_routes(panel.window,row.route);
    for (const auto& slot:kSlots) {
        populate_entry_methods(panel.window,slot.method);
        for (const auto& row:kMarkets) populate_routes(panel.window,slot.route(row),true);
        show_preset_details(panel,slot);
    }
    if (panel.worker.joinable()) update_limit_notes(panel,Auctions(panel));
    else exit_hint(panel);
    preview_entry_limits(panel);
    // Consolas has no CJK glyphs on some Windows hosts.
    for (const int id : {kMetrics,kConsole})
        set_font(GetDlgItem(panel.window,id),panel_language::simplified_chinese ? panel.note : panel.mono);
    SetDlgItemTextW(panel.window, kConsole, edit_lines(panel.activity).c_str());
    SendDlgItemMessageW(panel.window, kConsole, EM_SETSEL, static_cast<WPARAM>(-1), static_cast<LPARAM>(-1));
    SendDlgItemMessageW(panel.window, kConsole, EM_SCROLLCARET, 0, 0);
}

void focus(const Panel& panel) {
    if (panel.window) SetFocus(GetDlgItem(panel.window, kStrategy));
}

void request_stop(Panel& panel) {
    if (panel.window && panel.worker.joinable())
        SendMessageW(panel.window, WM_COMMAND, MAKEWPARAM(kStop, BN_CLICKED), 0);
}

bool defer_parent_close(Panel& panel) {
    // Completion posts WM_CLOSE again. It must neither prompt a second time
    // nor destroy a window while another thread can still call into it.
    if (panel.closing) return panel.worker.joinable() || exit_busy(panel);
    const HWND owner = GetAncestor(panel.window, GA_ROOT);
    if (panel.asking_close || !IsWindowEnabled(owner)) return true;
    const bool had_review = panel.review;
    panel.asking_close = true;
    const int choice = ask_close(panel, owner);
    panel.asking_close = false;
    if (choice != IDOK) {
        if (choice == kMinimizeOnClose && (had_review || !panel.review)) ShowWindow(owner, SW_MINIMIZE);
        return true;
    }

    // The modal loop still processes feed handoff, alerts and completion.
    // Never consume a new warning that the question did not mention.
    if (!had_review && panel.review && !panel.worker.joinable()) {
        keep_review_visible(panel);
        return true;
    }
    panel.closing = true;
    if (exit_busy(panel)) panel.exit_probe->stop = true;
    request_stop(panel);
    return panel.worker.joinable() || exit_busy(panel);
}

} // namespace auto_live_panel
#endif
