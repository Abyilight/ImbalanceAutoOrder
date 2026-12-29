#pragma once
#include <windows.h>
#include <commctrl.h>
#include <objidl.h>
#pragma warning(push, 0)
#include <gdiplus.h>
#pragma warning(pop)
#include <algorithm>
#include <string>
#include "panel_language.h"
#include "ui_theme.h"

// Owned, synchronous like a system confirmation, but keeps the host pumping
// messages. The caller alone owns the decision to stop, minimize or close.
namespace close_dialog {
using namespace ui_theme;

enum Control { minimize = 101, dismiss = 410, heading, status, summary, note, warning, detail };
enum Face { titleFace, metaFace, bodyFace, strongFace, actionFace };
constexpr int width = 496;

struct Prompt {
    std::wstring caption, question, context, body, hint, caution, explanation, exit_label;
    bool urgent = false;
};

struct View {
    const Prompt& prompt;
    HWND hover = nullptr;
    HFONT fonts[5]{};
    int dpi = 96, dot_y = 0, warning_y = 0, divider_y = 0;
    int px(int value) const { return MulDiv(value, dpi, 96); }
    ~View() { for (const auto font : fonts) if (font) DeleteObject(font); }
};

inline Gdiplus::Color color(COLORREF c) {
    return Gdiplus::Color(GetRValue(c),GetGValue(c),GetBValue(c));
}

inline void tile(Gdiplus::Graphics& g, float x, float y, float w, float h, float r,
                 COLORREF fill, COLORREF line) {
    const float d = r*2;
    Gdiplus::GraphicsPath path;
    path.AddArc(x,y,d,d,180.f,90.f);
    path.AddArc(x+w-d,y,d,d,270.f,90.f);
    path.AddArc(x+w-d,y+h-d,d,d,0.f,90.f);
    path.AddArc(x,y+h-d,d,d,90.f,90.f);
    path.CloseFigure();
    Gdiplus::SolidBrush brush(color(fill));
    Gdiplus::Pen edge(color(line));
    g.FillPath(&brush,&path);
    g.DrawPath(&edge,&path);
}

inline void paint(HWND dialog, HDC target, const View& view) {
    RECT bounds{};
    GetClientRect(dialog,&bounds);
    PaintSurface buffer;
    const auto dc = buffer.create(target,bounds.right,bounds.bottom) ? buffer.dc() : target;
    const float scale = view.dpi/96.f;
    {
        using namespace Gdiplus;
        Graphics g(dc);
        g.Clear(color(kCard));
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.ScaleTransform(scale,scale);
        const bool urgent = view.prompt.urgent;
        const auto accent = urgent ? kDangerText : kAccentHover;
        const float bottom = bounds.bottom/scale;
        tile(g,0.5f,0.5f,width-1.f,bottom-1.f,13.f,kCard,kField);
        tile(g,25,24,50,50,10,urgent ? kDangerFill : kAccentTint,
             urgent ? kDangerLine : kField);
        Pen glyph(color(accent),2.4f);
        glyph.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
        glyph.SetLineJoin(LineJoinRound);
        if (urgent) {
            Point pulse[]{{36,49},{43,49},{47,39},{53,59},{57,49},{64,49}};
            g.DrawLines(&glyph,pulse,6);
        } else {
            g.DrawArc(&glyph,39,39,22,22,-54,288);
            g.DrawLine(&glyph,50,36,50,48);
        }
        SolidBrush dot(color(urgent ? kDangerText : kAccent));
        g.FillEllipse(&dot,92.f,view.dot_y/scale-3.f,6.f,6.f);
        const float divider = view.divider_y/scale;
        Pen line(color(kLine));
        g.DrawLine(&line,25.f,divider,width-25.f,divider);
        if (view.warning_y) {
            const float y = view.warning_y/scale;
            tile(g,25,y,width-50,divider-y-20,10,kWarnFill,kWarnLine);
            Pen amber(color(kWarnText),1.65f);
            amber.SetLineJoin(LineJoinRound);
            PointF triangle[]{{48,y+15},{57,y+31},{39,y+31}};
            g.DrawPolygon(&amber,triangle,3);
            g.DrawLine(&amber,48.f,y+20,48.f,y+25);
            SolidBrush mark(color(kWarnText));
            g.FillEllipse(&mark,47.f,y+27,2.f,2.f);
        }
    }
    if (buffer.dc()) BitBlt(target,0,0,bounds.right,bounds.bottom,dc,0,0,SRCCOPY);
}

inline void draw_button(const DRAWITEMSTRUCT& item, const View& view) {
    const bool cancel = item.CtlID == IDCANCEL, exit = item.CtlID == IDOK;
    const bool hot = view.hover == item.hwndItem, down = (item.itemState & ODS_SELECTED) != 0;
    const bool focus = (item.itemState & ODS_FOCUS) != 0;
    const auto ink = cancel ? kOnAccent : exit ? kDangerText : kHeaderText;
    const auto dc = item.hDC;
    const auto old = SelectObject(dc,view.fonts[actionFace]);
    wchar_t label[80]{};
    const int length = GetWindowTextW(item.hwndItem,label,static_cast<int>(std::size(label)));
    SIZE text{};
    GetTextExtentPoint32W(dc,label,length,&text);
    const float scale = view.dpi/96.f;
    const float w = item.rcItem.right/scale, h = item.rcItem.bottom/scale;
    {
        using namespace Gdiplus;
        Graphics g(dc);
        g.Clear(color(kCard));
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.ScaleTransform(scale,scale);
        if (item.CtlID == dismiss) {
            if (hot || down) tile(g,1,1,w-2,h-2,8,down ? kWell : kSoft,kField);
            Pen cross(color(hot ? kInk : kLabel),1.7f);
            cross.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
            g.DrawLine(&cross,11,11,21,21);
            g.DrawLine(&cross,11,21,21,11);
        } else {
            const auto fill = cancel ? (down ? kAccentDark : hot ? kAccentHover : kAccent) :
                exit ? (down ? kWell : hot ? RGB(83,37,54) : kDangerFill) :
                (down ? kWell : hot ? kRowHover : kSoft);
            const auto edge = cancel ? fill : focus ? kAccent :
                exit ? (hot ? kDangerText : kDangerLine) : hot ? kFieldHover : kField;
            tile(g,1,1,w-2,h-2,6,fill,edge);
            if (focus && !(item.itemState & ODS_NOFOCUSRECT))
                tile(g,4,4,w-8,h-8,6,fill,cancel ? kOnAccent : kAccent);
            if (!cancel) {
                const float x = (w-text.cx/scale-24)/2, y = h/2 + (down ? 1 : 0);
                Pen icon(color(ink),1.6f);
                icon.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
                icon.SetLineJoin(LineJoinRound);
                if (exit) {
                    PointF door[]{{x+7,y-7},{x+1,y-7},{x+1,y+7},{x+7,y+7}};
                    PointF arrow[]{{x+11,y-4},{x+15,y},{x+11,y+4}};
                    g.DrawLines(&icon,door,4);
                    g.DrawLines(&icon,arrow,3);
                    g.DrawLine(&icon,x+6,y,x+15,y);
                } else g.DrawLine(&icon,x+2,y,x+14,y);
            }
        }
    }
    if (item.CtlID != dismiss) {
        RECT r = item.rcItem;
        if (!cancel) r.left += view.px(24);
        if (down) OffsetRect(&r,0,view.px(1));
        SetBkMode(dc,TRANSPARENT);
        SetTextColor(dc,ink);
        DrawTextW(dc,label,length,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX);
    }
    SelectObject(dc,old);
}

inline LRESULT CALLBACK button_proc(HWND button,UINT msg,WPARAM key,LPARAM l,UINT_PTR id,DWORD_PTR data) {
    auto& view = *reinterpret_cast<View*>(data);
    if (msg == WM_GETDLGCODE && key == VK_RETURN) return DLGC_BUTTON|DLGC_WANTMESSAGE;
    if (msg == WM_KEYDOWN && key == VK_RETURN) {
        if (GetFocus() == button && !(l & (1L<<30))) SendMessageW(button,BM_CLICK,0,0);
        return 0;
    }
    if (msg == WM_MOUSEMOVE && view.hover != button) {
        TRACKMOUSEEVENT tracking{sizeof(tracking),TME_LEAVE,button,0};
        if (TrackMouseEvent(&tracking)) view.hover = button;
        InvalidateRect(button,nullptr,FALSE);
    } else if (msg == WM_MOUSELEAVE) {
        if (view.hover == button) view.hover = nullptr;
        InvalidateRect(button,nullptr,FALSE);
    } else if (msg == WM_NCDESTROY) RemoveWindowSubclass(button,button_proc,id);
    return DefSubclassProc(button,msg,key,l);
}

inline bool arrange(HWND window, View& view, int dpi, const RECT* suggested = nullptr) {
    const auto owner = GetWindow(window,GW_OWNER);
    MONITORINFO monitor{sizeof(MONITORINFO)};
    const auto screen = suggested ? MonitorFromRect(suggested,MONITOR_DEFAULTTONEAREST) :
                                    MonitorFromWindow(owner,MONITOR_DEFAULTTONEAREST);
    if (!GetMonitorInfoW(screen,&monitor)) return false;
    const auto area = monitor.rcWork;
    RECT center = area;
    if (suggested) center = *suggested;
    else if (!IsIconic(owner)) GetWindowRect(owner,&center);

    const auto& p = view.prompt;
    const int available = area.right-area.left-12;
    view.dpi = (std::min)(dpi,available*96/width);
    if (view.dpi < 72) return false;
    const auto px = [&](int n) {return view.px(n);};
    const int sizes[]{22,13,15,14,15};
    for (int i=0; i<5; ++i) {
        const auto font = CreateFontW(-px(sizes[i]),0,0,0,i==bodyFace ? FW_NORMAL : FW_SEMIBOLD,
            FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,
            DEFAULT_PITCH,panel_language::simplified_chinese ? L"Microsoft YaHei UI" : L"Segoe UI");
        if (!font) return false;
        if (view.fonts[i]) DeleteObject(view.fonts[i]);
        view.fonts[i] = font;
    }

    // Native controls keep keyboard navigation and accessible names. Measure
    // wrapped text in the selected language at the actual monitor scale.
    const auto place = [&](int id, const std::wstring& label, Face face, int x, int y, int w, int h) {
        HWND child = GetDlgItem(window,id);
        if (!child) {
            const bool action = face == actionFace;
            const DWORD style = action ? BS_OWNERDRAW | (id == dismiss ? 0 : WS_TABSTOP) : SS_NOPREFIX;
            child = CreateWindowExW(0,action ? L"BUTTON" : L"STATIC",label.c_str(),
                WS_CHILD|WS_VISIBLE|style,0,0,0,0,window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                GetModuleHandleW(nullptr),nullptr);
            if (!child || (action && !SetWindowSubclass(child,button_proc,1,reinterpret_cast<DWORD_PTR>(&view))))
                return false;
        }
        SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(view.fonts[face]),FALSE);
        return MoveWindow(child,x,y,w,h,FALSE) != FALSE;
    };
    int y = px(19);
    const auto label = [&](int id, const std::wstring& value, Face face, int left, int right) {
        RECT r{0,0,px(width-right)-px(left),0};
        const HDC dc = GetDC(window);
        if (!dc) return false;
        const auto old = SelectObject(dc,view.fonts[face]);
        const int height = DrawTextW(dc,value.c_str(),-1,&r,DT_CALCRECT|DT_WORDBREAK|DT_NOPREFIX);
        SelectObject(dc,old);
        ReleaseDC(window,dc);
        if (!height || !place(id,value,face,px(left),y,px(width-right)-px(left),height)) return false;
        if (id == status) view.dot_y = y + height/2;
        y += height;
        return true;
    };
    if (!label(heading,p.question,titleFace,91,56)) return false;
    y += px(4);
    if (!label(status,p.context,metaFace,105,54)) return false;
    y = (std::max)(y,px(74)) + px(19);
    if (!label(summary,p.body,bodyFace,26,26)) return false;
    if (!p.hint.empty()) {
        y += px(p.urgent ? 8 : 4);
        if (!label(note,p.hint,bodyFace,26,26)) return false;
    }
    if (!p.caution.empty()) {
        view.warning_y = y + px(17);
        y = view.warning_y + px(13);
        if (!label(warning,p.caution,strongFace,68,38)) return false;
        y += px(4);
        if (!label(detail,p.explanation,bodyFace,68,38)) return false;
        y += px(13);
    }
    view.divider_y = y + px(20);
    y = view.divider_y + px(17);
    const int cx = px(width), cy = y + px(62);
    const int maxH = area.bottom-area.top-12;
    if (cy > maxH) return arrange(window,view,view.dpi*maxH/cy-1,suggested);
    const auto left = std::clamp((center.left+center.right-cx)/2,area.left,area.right-cx);
    const auto top = std::clamp((center.top+center.bottom-cy)/2,area.top,area.bottom-cy);
    if (!SetWindowPos(window,nullptr,left,top,cx,cy,SWP_NOZORDER|SWP_NOACTIVATE)) return false;
    const auto region = CreateRoundRectRgn(0,0,cx+1,cy+1,px(26),px(26));
    if (region && !SetWindowRgn(window,region,FALSE)) DeleteObject(region);

    using panel_language::translate;
    return place(IDOK,p.exit_label,actionFace,px(24),y,px(p.urgent ? 161 : 110),px(40)) &&
           place(minimize,translate("Minimize"),actionFace,px(width-275),y,px(132),px(40)) &&
           place(IDCANCEL,translate("Cancel"),actionFace,px(width-132),y,px(108),px(40)) &&
           place(dismiss,translate("Cancel"),actionFace,px(width-48),px(14),px(32),px(32));
}

inline INT_PTR CALLBACK proc(HWND window, UINT msg, WPARAM w, LPARAM l) {
    auto view = reinterpret_cast<View*>(GetWindowLongPtrW(window,DWLP_USER));
    if (msg == WM_INITDIALOG) {
        view = reinterpret_cast<View*>(l);
        SetWindowLongPtrW(window,DWLP_USER,l);
        SetWindowTextW(window,view->prompt.caption.c_str());
        if (!arrange(window,*view,GetDpiForWindow(GetWindow(window,GW_OWNER)))) {
            EndDialog(window,-1);
            return TRUE;
        }
        SendMessageW(window,DM_SETDEFID,IDCANCEL,0);
        SetFocus(GetDlgItem(window,IDCANCEL));
        return FALSE;
    }
    if (!view) return FALSE;
    switch (msg) {
    case WM_DPICHANGED:
        if (!arrange(window,*view,HIWORD(w),reinterpret_cast<const RECT*>(l))) EndDialog(window,IDCANCEL);
        else RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
        return TRUE;
    case WM_ERASEBKGND: return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        const auto dc = BeginPaint(window,&ps);
        paint(window,dc,*view);
        EndPaint(window,&ps);
        return TRUE;
    }
    case WM_PRINTCLIENT: paint(window,reinterpret_cast<HDC>(w),*view); return TRUE;
    case WM_CTLCOLORSTATIC: {
        const auto dc = reinterpret_cast<HDC>(w);
        const int id = GetDlgCtrlID(reinterpret_cast<HWND>(l));
        const auto bg = id == warning || id == detail ? kWarnFill : kCard;
        SetTextColor(dc,id == heading ? kInk : id == warning ? kWarnText :
                        id == status ? kLabel : id == note && !view->prompt.urgent ? kLabel : kBody);
        SetBkColor(dc,bg);
        SetDCBrushColor(dc,bg);
        return reinterpret_cast<INT_PTR>(GetStockObject(DC_BRUSH));
    }
    case WM_DRAWITEM:
        buffer_item(*reinterpret_cast<DRAWITEMSTRUCT*>(l),[&](const auto& item){draw_button(item,*view);});
        return TRUE;
    case WM_LBUTTONDOWN:
        if (HIWORD(l) < view->px(80)) SendMessageW(window,WM_NCLBUTTONDOWN,HTCAPTION,GetMessagePos());
        return TRUE;
    case WM_COMMAND: {
        const int id = LOWORD(w);
        // A bare IDOK from the dialog manager must never authorize exit.
        if ((id == IDOK || id == minimize) && HIWORD(w) == BN_CLICKED && l &&
            reinterpret_cast<HWND>(l) == GetDlgItem(window,id)) {
            EndDialog(window,id);
            return TRUE;
        }
        if (id != IDOK && id != IDCANCEL && id != dismiss) return FALSE;
        [[fallthrough]];
    }
    case WM_CLOSE:
        EndDialog(window,IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

inline int show(HWND owner, const Prompt& prompt, bool graphics_ready) {
    if (graphics_ready) {
        alignas(DWORD) const struct {
            DLGTEMPLATE dialog;
            WORD menu, window_class, caption;
        } layout{{WS_POPUP|WS_CLIPCHILDREN|DS_NOIDLEMSG,0,0,0,0,1,1},0,0,0};
        View view{prompt};
        const auto result = DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&layout.dialog,owner,
                                                    proc,reinterpret_cast<LPARAM>(&view));
        if (result != -1) return static_cast<int>(result);
    }
    std::wstring message = prompt.question;
    for (const auto* line : {&prompt.body,&prompt.hint,&prompt.caution,&prompt.explanation})
        if (!line->empty()) message += L"\n\n" + *line;
    return MessageBoxW(owner,message.c_str(),prompt.caption.c_str(),MB_OKCANCEL|MB_DEFBUTTON2|MB_ICONWARNING);
}

} // namespace close_dialog
