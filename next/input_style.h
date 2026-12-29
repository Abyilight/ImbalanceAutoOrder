#pragma once
#include <commctrl.h>
#include "ui_theme.h"

namespace input_style {
using namespace ui_theme;

inline void fill(HDC dc, RECT rect, COLORREF color) {
    const auto previous = SetDCBrushColor(dc, color);
    FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    SetDCBrushColor(dc, previous);
}

// Single-line edits retain the native caret, clipboard and validation. Reserve
// vertical breathing room in the non-client area, including on WM_PRINT.
inline LRESULT CALLBACK inset(HWND w, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR bg) {
    if (msg == WM_NCCALCSIZE) {
        auto* r = reinterpret_cast<RECT*>(lp);
        const auto result = DefSubclassProc(w,msg,wp,lp);
        if (r->bottom-r->top >= 25) { r->top+=5; r->bottom-=4; r->left+=2; r->right-=2; }
        return result;
    }
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(w,inset,id);
    if (msg==WM_SETFOCUS || msg==WM_KILLFOCUS || msg==WM_ENABLE)
        RedrawWindow(w,nullptr,nullptr,RDW_FRAME|RDW_INVALIDATE|RDW_NOCHILDREN);
    const auto result = DefSubclassProc(w,msg,wp,lp);
    if (msg == WM_PRINT || msg == WM_NCPAINT || msg == WM_PAINT) {
        HDC dc = msg == WM_PRINT ? reinterpret_cast<HDC>(wp) : GetWindowDC(w);
        if (!dc) return result;
        RECT box{}, inside{};
        GetWindowRect(w,&box);
        GetClientRect(w,&inside);
        MapWindowPoints(w,nullptr,reinterpret_cast<POINT*>(&inside),2);
        OffsetRect(&inside,-box.left,-box.top);
        OffsetRect(&box,-box.left,-box.top);
        const int save=SaveDC(dc);
        ExcludeClipRect(dc,inside.left,inside.top,inside.right,inside.bottom);
        fill(dc,box,bg?static_cast<COLORREF>(bg):kCard);
        const auto edge = !IsWindowEnabled(w) ? kLine : GetFocus()==w ? kAccent : kField;
        HPEN outline=CreatePen(PS_SOLID,1,edge);
        SelectObject(dc,outline);
        SelectObject(dc,GetStockObject(DC_BRUSH));
        SetDCBrushColor(dc,kWell);
        RoundRect(dc,0,0,box.right,box.bottom,10,10);
        RestoreDC(dc,save);
        DeleteObject(outline);
        if(msg!=WM_PRINT) ReleaseDC(w,dc);
    }
    return result;
}

// Draw the closed face only. The list, keyboard navigation and accessibility
// remain the native dropdown's responsibilities.
inline LRESULT CALLBACK combo_face(HWND w,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR bg) {
    if (msg==WM_PAINT || msg==WM_PRINT || msg==WM_PRINTCLIENT) {
        PAINTSTRUCT ps{};
        HDC dc=msg==WM_PAINT ? BeginPaint(w,&ps) : reinterpret_cast<HDC>(wp);
        RECT r{};
        GetClientRect(w,&r);
        const int saved=SaveDC(dc);
        const bool active=GetFocus()==w || SendMessageW(w,CB_GETDROPPEDSTATE,0,0);
        const bool enabled=IsWindowEnabled(w)!=FALSE;
        fill(dc,r,static_cast<COLORREF>(bg));
        const auto edge=CreatePen(PS_SOLID,1,!enabled?kLine:active?kAccent:kField);
        SelectObject(dc,edge);
        SelectObject(dc,GetStockObject(DC_BRUSH));
        SetDCBrushColor(dc,kWell);
        RoundRect(dc,0,0,r.right,r.bottom,10,10);
        const auto arrow=CreatePen(PS_SOLID,2,enabled?kLabel:kDisabled);
        SelectObject(dc,arrow);
        const int y=r.bottom/2-2;
        MoveToEx(dc,r.right-18,y,nullptr);
        LineTo(dc,r.right-14,y+4);
        LineTo(dc,r.right-10,y);
        wchar_t caption[192]{};
        GetWindowTextW(w,caption,static_cast<int>(std::size(caption)));
        SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(w,WM_GETFONT,0,0)));
        SetBkMode(dc,TRANSPARENT);
        SetTextColor(dc,enabled?kInk:kDisabled);
        r.left+=9; r.right-=22;
        DrawTextW(dc,caption,-1,&r,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
        RestoreDC(dc,saved);
        DeleteObject(edge);
        DeleteObject(arrow);
        if (msg==WM_PAINT) EndPaint(w,&ps);
        return 0;
    }
    if(msg==WM_ERASEBKGND) return 1;
    if(msg==WM_NCDESTROY) RemoveWindowSubclass(w,combo_face,id);
    const auto result=DefSubclassProc(w,msg,wp,lp);
    if(msg==CB_SETCURSEL || msg==WM_SETFOCUS || msg==WM_KILLFOCUS || msg==WM_ENABLE ||
       msg==WM_KEYDOWN || msg==WM_CHAR || msg==WM_MOUSEWHEEL || msg==WM_COMMAND || msg==WM_LBUTTONUP)
        InvalidateRect(w,nullptr,FALSE);
    return result;
}
} // namespace input_style
