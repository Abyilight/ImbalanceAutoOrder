#pragma once

// Shared, modeless view for the two Win32 panels. Include after the host's
// palette, fonts and drawing helpers. No launch, save or order commands here.
#include "entry_strategy_config.h"
#include "entry_strategy_sample.h"

namespace entry_preview {

constexpr int width = 620, height = 472;
constexpr int model_id = 201, budget_id = 202, count_id = 203, reset_id = 204;
constexpr char class_name[] = "AutoOrderEntryPreview";
constexpr COLORREF blue = RGB(29, 78, 216), muted = RGB(71, 85, 105);
constexpr COLORREF pale = RGB(239, 246, 255), error_color = RGB(185, 28, 28);

// One panel per process. A preview owns only synthetic inputs and a plan.
struct Result {
    bool installed = false;
    int slots = 0;
    entry::Snapshot market;
    entry::Plan plan;
};
static HWND window = nullptr;
static Result result;

inline std::string number(std::int64_t value) {
    auto s = std::to_string(value);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3)
        s.insert(i, 1, ',');
    return s;
}

inline std::string usd(std::int64_t cents) {
    return "$" + number(cents / 100) + (cents % 100 < 10 ? ".0" : ".") +
           std::to_string(cents % 100);
}

// Positive sample dollars, at most nine whole digits and two fractional.
// Parse the entire text, never round a fractional cent or reuse a stale plan.
inline std::int64_t sample_cents(std::string_view s) {
    const auto dot = s.find('.');
    const auto dollars = s.substr(0, dot);
    const auto fraction = dot == s.npos ? std::string_view{} : s.substr(dot + 1);
    if (dollars.empty() || dollars.size() > 9 || fraction.size() > 2 ||
        (dot != s.npos && fraction.empty())) return 0;
    std::int64_t cents = 0;
    for (char c : dollars) {
        if (c < '0' || c > '9') return 0;
        cents = cents * 10 + c - '0';
    }
    cents *= 100;
    for (size_t i = 0; i < fraction.size(); ++i) {
        if (fraction[i] < '0' || fraction[i] > '9') return 0;
        cents += (fraction[i] - '0') * (i == 0 ? 10 : 1);
    }
    return cents;
}

static void refresh(HWND hwnd) {
    const int model = (int)SendDlgItemMessageA(hwnd, model_id, CB_GETCURSEL, 0, 0);
    const int slots = 1 + (int)SendDlgItemMessageA(hwnd, count_id, CB_GETCURSEL, 0, 0);
    char budget[32]{};
    const HWND edit = GetDlgItem(hwnd, budget_id);
    if (GetWindowTextLengthA(edit) < (int)sizeof(budget))
        GetWindowTextA(edit, budget, (int)sizeof(budget));
    result = {};
    result.installed = model == 1;
    result.slots = slots;
    const auto strategy = result.installed ? entry::installed :
                          entry::sample::strategy(sample_cents(budget), slots);
    result.market = entry::sample::snapshot(strategy.run_budget_cents);
    if (model == 0 && !strategy.run_budget_cents)
        result.plan.error = "Enter $0.01 to $999,999,999.99 using digits and up to two decimals.";
    else if (model != 0 && model != 1)
        result.plan.error = "Select a strategy.";
    else
        result.plan = entry::evaluate(strategy, result.market);
    for (int id : {budget_id, count_id, reset_id})
        ShowWindow(GetDlgItem(hwnd, id), result.installed ? SW_HIDE : SW_SHOWNA);
    InvalidateRect(hwnd, nullptr, FALSE);
}

static void label(HDC dc, const std::string& text, int x, int y, int w,
                  HFONT font, COLORREF color, UINT align = DT_LEFT) {
    RECT rc{x, y, x + w, y + 24};
    HGDIOBJ old = SelectObject(dc, font ? font : GetStockObject(DEFAULT_GUI_FONT));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextA(dc, text.c_str(), -1, &rc, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | align);
    SelectObject(dc, old);
}

static void paint(HWND hwnd, HDC dc) {
    const auto& market = result.market;
    const auto& plan = result.plan;
    auto fill = [&](RECT r, COLORREF color) {
        SetDCBrushColor(dc, color);
        FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    };
    fill({0, 0, width, height}, CLR_BG);
    fill({0, 0, width, 70}, CLR_HEADER);
    fill({0, 70, width, 72}, CLR_ACCENT);
    draw_logo(dc, 18, 16, 36);
    label(dc, "Algorithm Preview", 66, 10, 360, g_font_title, CLR_CARD);
    label(dc, "Synthetic quotes only. No orders are sent.", 67, 37, 406, g_font,
          RGB(203, 213, 225));
    {
        Gdiplus::Graphics g(dc);
        gdip_round_rect(g, {487, 22, 595, 48}, 22, true, RGB(30, 58, 109), 0);
    }
    label(dc, "OFFLINE", 487, 23, 108, g_font_caps, RGB(191, 219, 254), DT_CENTER);
    draw_card(dc, {16, 86, 604, 190});
    label(dc, "STRATEGY", 32, 93, 230, g_font_caps, blue);
    if (!entry::installed.configured())
        label(dc, "Highest imbalance (demo)", 32, 119, 240, g_font_bold, CLR_TEXT);
    if (result.installed) {
        label(dc, "RUN LIMIT  /  USD", 302, 93, 270, g_font_caps, blue);
        label(dc, usd(market.remaining_cents), 302, 119, 280, g_font_bold, CLR_TEXT);
        label(dc, "The installed strategy chooses symbols and shares for this sample.", 32, 155,
              552, g_font, muted);
    } else {
        label(dc, "BUDGET  /  USD", 288, 93, 132, g_font_caps, blue);
        label(dc, "TOP N", 438, 93, 60, g_font_caps, blue);
        {
            Gdiplus::Graphics g(dc);
            const bool focus = GetFocus() == GetDlgItem(hwnd, budget_id);
            gdip_round_rect(g, {288, 117, 422, 146}, 8, false,
                            plan.error ? error_color : focus ? CLR_ACCENT : CLR_FIELD, 1);
        }
        label(dc, "Rank by imbalance, split the budget equally and round down to whole shares.",
              32, 155, 554, g_font, muted);
    }

    draw_card(dc, {16, 204, 604, 403});
    const int x[] = {32, 121, 170, 275, 355, 440};
    const int w[] = {86, 44, 94, 68, 75, 147};
    auto cell = [&](int column, int y, const std::string& s, HFONT font, COLORREF color) {
        label(dc, s, x[column], y, w[column], font, color, column >= 2 ? DT_RIGHT : DT_LEFT);
    };
    const char* names[] = {"SYMBOL", "SIDE", "IMBALANCE", "LIMIT", "SHARES", "ORDER VALUE"};
    for (int col = 0; col < 6; ++col) cell(col, 212, names[col], g_font_caps, muted);
    if (plan.error) {
        label(dc, plan.error, 30, 287, 560, g_font_bold, error_color, DT_CENTER);
    } else {
        std::vector<size_t> rows;
        std::int64_t used = 0;
        for (const auto& d : plan.decisions) {
            rows.push_back(d.row);
            used += d.cost_cents;
        }
        for (size_t i = 0; i < market.rows.size(); ++i)
            if (std::find(rows.begin(), rows.end(), i) == rows.end()) rows.push_back(i);
        if (!result.installed)
            std::sort(rows.begin(), rows.end(), [&](size_t a, size_t b) {
                return entry::sample::larger_imbalance(market.rows[a], market.rows[b]);
            });
        int rank = 0;
        for (auto i : rows) {
            const auto& row = market.rows[i];
            const auto pick = std::find_if(plan.decisions.begin(), plan.decisions.end(),
                                           [i](const auto& d) { return d.row == i; });
            const bool selected = pick != plan.decisions.end();
            const int y = 246 + 35 * rank++;
            if (selected) fill({25, y - 4, 595, y + 28}, pale);
            const auto ink = selected ? CLR_TEXT : CLR_MUTED;
            cell(0, y, row.symbol, g_font_bold, ink);
            cell(1, y, row.side == 'B' ? "Buy" : "Sell", g_font, ink);
            cell(2, y, number(*row.imbalance), g_font, ink);
            cell(3, y, usd(row.limit_cents), g_font, ink);
            cell(4, y, selected ? number(pick->shares) : "-", g_font_bold, selected ? blue : ink);
            cell(5, y, selected ? usd(pick->cost_cents) :
                 !result.installed && rank <= result.slots ? "Below 1 share" : "Not selected",
                 g_font, ink);
        }
        fill({32, 350, 588, 351}, CLR_BORDER);
        label(dc, std::to_string(plan.decisions.size()) + " of 3 selected", 32, 363, 108,
              g_font_bold, blue);
        label(dc, "Used  " + usd(used), 139, 363, 207, g_font_bold, CLR_TEXT, DT_RIGHT);
        label(dc, "Left  " + usd(market.remaining_cents - used), 350, 363, 238, g_font_bold,
              CLR_TEXT, DT_RIGHT);
    }
    label(dc, "Preview changes do not affect any Locator or live settings.", 20, 426, 440,
          g_font, muted);
}

static LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        auto control = [&](int id, const char* cls, const char* text, DWORD style,
                           int x, int y, int w, int h) {
            HWND child = CreateWindowExA(0, cls, text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style,
                                         x, y, w, h, hwnd, (HMENU)(INT_PTR)id, g_hinst, nullptr);
            SendMessageA(child, WM_SETFONT, (WPARAM)g_font, TRUE);
            return child;
        };
        HWND model = control(model_id, "COMBOBOX", "", CBS_DROPDOWNLIST, 32, 120, 240, 110);
        HWND budget = control(budget_id, "EDIT", "100.00", ES_AUTOHSCROLL, 296, 123, 118, 19);
        HWND count = control(count_id, "COMBOBOX", "", CBS_DROPDOWNLIST, 438, 120, 62, 120);
        HWND reset = control(reset_id, "BUTTON", "Reset", BS_OWNERDRAW, 514, 117, 73, 29);
        HWND close = control(IDCANCEL, "BUTTON", "Close", BS_OWNERDRAW, 496, 420, 108, 36);
        if (!model || !budget || !count || !reset || !close) return -1;
        enable_hover(reset);
        enable_hover(close);
        SendMessageA(model, CB_ADDSTRING, 0, (LPARAM)"Highest imbalance (demo)");
        if (entry::installed.configured()) {
            SendMessageA(model, CB_ADDSTRING, 0, (LPARAM)std::string(entry::installed.id).c_str());
            SendMessageA(model, CB_SETDROPPEDWIDTH, 440, 0);
        } else {
            ShowWindow(model, SW_HIDE);
        }
        SendMessageA(model, CB_SETCURSEL, 0, 0);
        for (const char* n : {"1", "2", "3"}) SendMessageA(count, CB_ADDSTRING, 0, (LPARAM)n);
        SendMessageA(count, CB_SETCURSEL, 1, 0);
        return 0;
    }
    case WM_COMMAND: {
        const int id = LOWORD(wp), code = HIWORD(wp);
        if (id == IDCANCEL && code == BN_CLICKED) {
            DestroyWindow(hwnd);
        } else if (id == reset_id && code == BN_CLICKED) {
            SendDlgItemMessageA(hwnd, count_id, CB_SETCURSEL, 1, 0);
            SetDlgItemTextA(hwnd, budget_id, "100.00");
            refresh(hwnd);
        } else if (window == hwnd && ((id == budget_id && code == EN_CHANGE) ||
                   ((id == model_id || id == count_id) && code == CBN_SELCHANGE))) {
            refresh(hwnd);
        } else if (id == budget_id && (code == EN_SETFOCUS || code == EN_KILLFOCUS)) {
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_DRAWITEM: {
        const auto& d = *reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        if (d.CtlType != ODT_BUTTON) break;
        const bool close = d.CtlID == IDCANCEL;
        const bool hover = GetPropA(d.hwndItem, "hov") || (d.itemState & ODS_SELECTED);
        FillRect(d.hDC, &d.rcItem, close ? g_bg : g_white);
        {
            Gdiplus::Graphics g(d.hDC);
            gdip_round_rect(g, d.rcItem, 9, true, close ? (hover ? blue : CLR_ACCENT) :
                            (hover ? pale : CLR_CARD), 0);
            gdip_round_rect(g, d.rcItem, 9, false, close ? CLR_ACCENT : CLR_FIELD, 1);
        }
        label(d.hDC, close ? "Close" : "Reset", 0, (d.rcItem.bottom - 24) / 2,
              d.rcItem.right, g_font_bold, close ? CLR_CARD : blue, DT_CENTER);
        if (d.itemState & ODS_FOCUS) {
            RECT r = d.rcItem;
            InflateRect(&r, -3, -3);
            DrawFocusRect(d.hDC, &r);
        }
        return TRUE;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        paint(hwnd, dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_NCDESTROY:
        window = nullptr;
        result = {};
        break;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static void open(HWND owner, bool installed = false) {
    bool created = false;
    if (!window) {
        WNDCLASSA wc{};
        wc.lpfnWndProc = proc;
        wc.hInstance = g_hinst;
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.lpszClassName = class_name;
        if (!RegisterClassA(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            SetWindowTextA(g_status, "Cannot register the algorithm preview.");
            return;
        }
        constexpr DWORD style = WS_CAPTION | WS_SYSMENU | WS_POPUP;
        RECT frame{0, 0, width, height}, parent{};
        AdjustWindowRectEx(&frame, style, FALSE, WS_EX_COMPOSITED);
        GetWindowRect(owner, &parent);
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoA(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &mi);
        const int w = frame.right - frame.left, h = frame.bottom - frame.top;
        const int x = (std::max)(mi.rcWork.left, (std::min)(mi.rcWork.right - w,
                                   (parent.left + parent.right - w) / 2));
        const int y = (std::max)(mi.rcWork.top, (std::min)(mi.rcWork.bottom - h,
                                   (parent.top + parent.bottom - h) / 2));
        window = CreateWindowExA(WS_EX_COMPOSITED, class_name, "Algorithm Preview - Offline",
                                 style, x, y, w, h, owner, nullptr, g_hinst, nullptr);
        if (!window) {
            SetWindowTextA(g_status, "Cannot open the algorithm preview.");
            return;
        }
        created = true;
    }
    const bool use_installed = installed && entry::installed.configured();
    if (created || use_installed != result.installed) {
        SendDlgItemMessageA(window, model_id, CB_SETCURSEL, use_installed ? 1 : 0, 0);
        refresh(window);
    }
    if (IsWindowVisible(owner)) {
        ShowWindow(window, SW_SHOW);
        SetForegroundWindow(window);
        SetFocus(GetDlgItem(window, result.installed ? model_id : budget_id));
    }
}

static bool handle_message(MSG& msg) {
    // Only the preview is a dialog. The host buttons have their own command IDs.
    return window && (msg.hwnd == window || IsChild(window, msg.hwnd)) &&
           IsDialogMessageA(window, &msg);
}

} // namespace entry_preview
