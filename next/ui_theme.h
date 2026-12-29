#pragma once
#include <windows.h>
#include <uxtheme.h>

#pragma comment(lib, "uxtheme.lib")

// Shared dark palette for the main window and the embedded Auto live panel.
// Neutral ink and paper values. Blue is for interaction; market signals,
// risk and warnings have their own colors and always retain text labels.
namespace ui_theme {

// Keep GDI+ rasterization in local memory. Drawing alpha paths directly onto a
// display DC can require a display readback for every scanline of every path.
class PaintSurface {
public:
    PaintSurface() = default;
    PaintSurface(const PaintSurface&) = delete;
    PaintSurface& operator=(const PaintSurface&) = delete;
    ~PaintSurface() { reset(); }

    void reset() {
        if (dc_) DeleteDC(dc_);
        if (bitmap_) DeleteObject(bitmap_);
        dc_ = nullptr;
        bitmap_ = nullptr;
        size_ = {};
    }

    bool matches(LONG width, LONG height) const {
        return dc_ && width == size_.cx && height == size_.cy;
    }

    bool create(HDC target, LONG width, LONG height) {
        reset();
        if (width <= 0 || height <= 0) return false;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void* pixels = nullptr;
        dc_ = CreateCompatibleDC(target);
        bitmap_ = CreateDIBSection(target, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
        if (!dc_ || !bitmap_ || !SelectObject(dc_, bitmap_)) {
            reset();
            return false;
        }
        size_ = {width, height};
        return true;
    }

    HDC dc() const { return dc_; }

private:
    HDC dc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    SIZE size_{};
};

template<class Draw>
void buffer_item(const DRAWITEMSTRUCT& item, Draw draw) {
    const LONG width = item.rcItem.right - item.rcItem.left;
    const LONG height = item.rcItem.bottom - item.rcItem.top;
    if (!RectVisible(item.hDC, &item.rcItem)) return;
    PaintSurface surface;
    if (!surface.create(item.hDC, width, height)) {
        draw(item);
        return;
    }
    DRAWITEMSTRUCT local = item;
    local.hDC = surface.dc();
    local.rcItem = {0, 0, width, height};
    draw(local);
    BitBlt(item.hDC, item.rcItem.left, item.rcItem.top, width, height, local.hDC, 0, 0, SRCCOPY);
}

constexpr COLORREF kCanvas = RGB(19, 20, 22);
constexpr COLORREF kCard = RGB(25, 26, 28);
constexpr COLORREF kSoft = RGB(40, 42, 45);
constexpr COLORREF kWell = RGB(18, 19, 21);
constexpr COLORREF kLine = RGB(51, 53, 56);
constexpr COLORREF kField = RGB(67, 69, 73);
constexpr COLORREF kFieldHover = RGB(119, 126, 134);
constexpr COLORREF kInk = RGB(246, 246, 243);
constexpr COLORREF kBody = RGB(222, 224, 227);
constexpr COLORREF kLabel = RGB(185, 189, 195);
constexpr COLORREF kMuted = RGB(158, 163, 171);
constexpr COLORREF kDisabled = RGB(126, 131, 138);
constexpr COLORREF kAccent = RGB(165, 202, 245);
constexpr COLORREF kAccentHover = RGB(203, 224, 248);
constexpr COLORREF kAccentDark = RGB(133, 175, 226);
constexpr COLORREF kAccentDeep = RGB(88, 124, 163);
constexpr COLORREF kAccentTint = RGB(39, 53, 69);
constexpr COLORREF kRowHover = RGB(34, 37, 41);
constexpr COLORREF kOnAccent = RGB(18, 31, 47);
constexpr COLORREF kHeader = RGB(21, 22, 24);
constexpr COLORREF kHeaderText = RGB(233, 235, 237);
constexpr COLORREF kHeaderMuted = RGB(172, 176, 182);
constexpr COLORREF kWarnFill = RGB(55, 43, 29);
constexpr COLORREF kWarnLine = RGB(110, 81, 45);
constexpr COLORREF kWarnText = RGB(244, 190, 117);
constexpr COLORREF kDanger = RGB(184, 52, 63);
constexpr COLORREF kDangerText = RGB(255, 140, 142);
constexpr COLORREF kDangerFill = RGB(60, 34, 38);
constexpr COLORREF kDangerLine = RGB(116, 55, 62);
constexpr COLORREF kBuy = RGB(106, 214, 179);
constexpr COLORREF kSummary = RGB(34, 36, 39);
constexpr COLORREF kTableHead = RGB(33, 35, 38);
constexpr COLORREF kHairline = RGB(45, 47, 50);
constexpr COLORREF kTrack = RGB(66, 70, 76);
constexpr COLORREF kPaired = RGB(160, 172, 188);

// Prefer a single locally installed face with Latin, tabular digits and
// Simplified Chinese. Fall back to Windows fonts, never download a web font.
inline int CALLBACK found_face(const LOGFONTW*,const TEXTMETRICW*,DWORD,LPARAM context) {
    *reinterpret_cast<bool*>(context) = true;
    return 0;
}

inline bool has_face(const wchar_t* name) {
    LOGFONTW request{};
    request.lfCharSet = DEFAULT_CHARSET;
    wcscpy_s(request.lfFaceName,name);
    bool available=false;
    if (HDC dc=GetDC(nullptr)) {
        EnumFontFamiliesExW(dc,&request,found_face,reinterpret_cast<LPARAM>(&available),0);
        ReleaseDC(nullptr,dc);
    }
    return available;
}

inline HFONT interface_font(int pixels,int weight=FW_NORMAL) {
    static const wchar_t* face=has_face(L"Noto Sans SC") ? L"Noto Sans SC" :
        has_face(L"Microsoft YaHei UI") ? L"Microsoft YaHei UI" : L"Segoe UI";
    const auto quality=wcscmp(face,L"Segoe UI")==0 ? CLEARTYPE_QUALITY : ANTIALIASED_QUALITY;
    return CreateFontW(-pixels,0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,quality,DEFAULT_PITCH,face);
}

// Color the title bar like the header band and use the dark frame. The
// attributes are optional (Windows 10 2004+ / Windows 11), so failure is harmless.
inline void apply_window_chrome(HWND window) {
    using SetAttribute = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (!dwm) return;
    const auto set = reinterpret_cast<SetAttribute>(
        reinterpret_cast<void*>(GetProcAddress(dwm, "DwmSetWindowAttribute")));
    if (set) {
        const BOOL dark = TRUE;
        set(window, 20, &dark, sizeof(dark));
        const COLORREF caption = kHeader, text = kHeaderText;
        set(window, 35, &caption, sizeof(caption));
        set(window, 36, &text, sizeof(text));
        set(window, 34, &caption, sizeof(caption));
    }
    FreeLibrary(dwm);
}

// Asks Windows for the dark variant of a control's visual style (scroll bars,
// combo boxes). Older systems ignore the name and keep the default look.
inline void dark_style(HWND control, const wchar_t* style) {
    if (control) SetWindowTheme(control, style, nullptr);
}

} // namespace ui_theme
