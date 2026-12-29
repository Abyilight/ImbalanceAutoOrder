#pragma once
// Included by preview.cpp in its UI namespace. Modeless, with a private
// command target. Never route commands back to the trading controls.
namespace focus_window {
using focus_signals::Event;
using panel_language::translate;
using panel_language::widen;
constexpr size_t kPageSize = 40;
constexpr int kTopY = 100, kBottom = 164;
enum Command { board = 610, pinned, symbol, add, toggle, back, forward };
constexpr struct Column { const char* label; int width; } columns[] = {
    {"Sym",130}, {"Side",60}, {"Size",104}, {"Prev size",104}, {"Last event",128},
    {"Spread",102}, {"Spread %",87}, {"Est. limit",102}, {"Residual",102}, {"Age",68}, {"Note",146}
};
struct Line {
    std::string key;
    std::array<std::wstring, std::size(columns)> cells;
    std::wstring context, quote, activity;
    bool caution = false;
    bool valid = false;
    int residual = 0;
};
HWND host = nullptr, table = nullptr;
HIMAGELIST spacing = nullptr;
std::vector<std::string> pins;
std::vector<Line> lines;
size_t page = 0;
bool watch = false, chinese = false;
std::wstring summary, page_text;
const char* warning = nullptr;
bool changing = false;

std::wstring price(const std::optional<double>& value, bool sign = false, bool pct = false) {
    if (!value || !std::isfinite(*value)) return L"--";
    const auto n = *value;
    wchar_t text[64]{};
    if (std::abs(n) >= 1e10 || (n && std::abs(n) < (pct ? 0.005 : 0.00005)))
        swprintf_s(text, L"%.3g",n);
    else swprintf_s(text,pct ? L"%.2f" : L"%.4f",n == 0 ? 0.0 : n);
    return std::wstring(sign && n > 0 ? L"+" : L"") + text + (pct ? L"%" : L"");
}

std::wstring recent(Event event) {
    switch (event) {
    case Event::to_buy: return L"S \u2192 B";
    case Event::to_sell: return L"B \u2192 S";
    case Event::doubled: return translate("Size x2+");
    case Event::retreat: return translate("Below half");
    default: return L"";
    }
}

struct Snapshot {
    std::string key;
    focus_signals::Quote row;
    feed_health::Observation health;
    bool on_board = false, held = false;
};

Line describe(const Snapshot& snap, ULONGLONG now, const auto_live::Plan* plan) {
    using State = feed_health::State;
    Line line;
    const auto& r = snap.row;
    line.key = snap.key;
    auto& c = line.cells;
    c.fill(L"--");
    c[0] = widen(line.key);
    const auto state = snap.health.state;
    c[10] = translate(snap.held ? "Quarantined" : r.symbol.empty() ? "Not received" :
        state == State::recent ? (snap.on_board ? "On board" : "Off board") : feed_health::name(state));
    line.context = c[10];
    if (r.symbol.empty()) return line;
    c[1] = widen(r.side);
    c[2] = std::to_wstring(r.size);
    if (has_age(state)) c[9] = std::to_wstring(snap.health.age_ms / 1000) + L"s";
    line.context += L"   \u00b7   " + widen(r.market_time);
    const bool sample = state == State::synthetic || state == State::historical;
    if (!sample && (state != State::recent || !focus_signals::fresh(r.effective_tick,now))) return line;
    line.valid = true;
    const auto p = focus_signals::prices(r,plan);
    c[5] = price(p.spread,true);
    c[6] = price(p.percent,true,true);
    c[7] = price(p.limit);
    c[8] = price(p.residual,true);
    if (p.residual) line.residual = (*p.residual > 0) - (*p.residual < 0);
    if (r.prior.volume) c[3] = std::to_wstring(std::abs(r.prior.volume));
    const auto mark = sample ? Event::none : r.recent_event(now);
    c[4] = recent(mark);
    if (mark != Event::none)
        c[4] += L"  " + std::to_wstring((now-r.stats.event_tick)/1000) + L"s";
    line.caution = *p.reason && !sample;
    if (line.caution) c[10] = translate(p.reason);
    line.quote = translate("AucPx") + L"   " + price(r.auction) +
                  L"      " + translate("CntPx") + L"   " + price(r.continuous);
    if (*p.reason) line.quote += L"      " + translate(p.reason);
    if (mark != Event::none) {
        // The most recent event and the most recent pair of quotes can differ.
        line.quote += L"      " + recent(mark) + L"   " + std::to_wstring(r.stats.event_from) +
            L" \u2192 " + std::to_wstring(r.stats.event_to);
    }
    if (r.stats.count) {
        line.activity = translate("Observations") + L"  " + std::to_wstring(r.stats.count) +
            L"       " + translate("Unchanged") + L"  " + std::to_wstring(r.stats.repeats);
        if (r.prior.volume) {
            wchar_t ratio[48]{};
            const auto prev = std::abs(r.prior.volume);
            swprintf_s(ratio,L"%.2fx",static_cast<double>(r.size)/prev);
            line.activity += L"       " + translate("Size change") + L"  " +
                (r.size > prev ? L"+" : L"") + std::to_wstring(r.size - prev) + L"   (" + ratio + L")";
        }
        line.activity += L"       " + translate("Side peak") + L"  " + std::to_wstring(r.stats.peak) +
            L"   (" + price(100.0*r.size/r.stats.peak,false,true) + L")";
    }
    return line;
}

int selected() {
    const int index = ListView_GetNextItem(table,-1,LVNI_SELECTED);
    return static_cast<size_t>(index) < lines.size() ? index : -1;
}
bool is_pin(const std::string& key) {
    return std::find(pins.begin(),pins.end(),key) != pins.end();
}

void footer() {
    if (changing || !host || !table) return;
    const auto i = selected();
    const bool remove = i >= 0 && is_pin(lines[i].key);
    SetDlgItemTextW(host,toggle,translate(remove ? "Unpin" : "Pin row").c_str());
    EnableWindow(GetDlgItem(host,toggle),i >= 0);
    RECT rc{};
    GetClientRect(host,&rc);
    rc.top = rc.bottom - kBottom;
    InvalidateRect(host,&rc,FALSE);
}

void captions() {
    chinese = panel_language::simplified_chinese;
    SetWindowTextW(host,translate("Next Focus  |  Read only").c_str());
    SetDlgItemTextW(host,board,translate("Board").c_str());
    SetDlgItemTextW(host,pinned,(translate("Pinned") + L"  " + std::to_wstring(pins.size())).c_str());
    SetDlgItemTextW(host,add,translate("Add symbol").c_str());
    for (int i=0; i<static_cast<int>(std::size(columns)); ++i) {
        auto title = translate(columns[i].label);
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT;
        col.pszText = title.data();
        SendMessageW(table,LVM_SETCOLUMNW,i,reinterpret_cast<LPARAM>(&col));
    }
    InvalidateRect(ListView_GetHeader(table),nullptr,FALSE);
    InvalidateRect(host,nullptr,FALSE);
}

// Page through the board's existing display order, never sort its data.
// Only the exact keys for this page are copied while holding the board
// lock. Pricing, translation, formatting and all HWND calls are outside it.
void refresh(bool changed, const std::string& target = {}) {
    if (!host || !table || IsIconic(host)) return;
    const bool language = chinese != panel_language::simplified_chinese;
    if (language) captions();
    const auto total = watch ? pins.size() : g_visible.size();
    const auto last = total ? (total-1)/kPageSize : 0;
    page = (std::min)(page,last);
    const auto start = page*kPageSize;
    const auto count = (std::min)(kPageSize,total-start);
    std::vector<Snapshot> batch(count);
    for (size_t i=0; i<count; ++i) {
        batch[i].key = watch ? pins[start+i] : g_visible[start+i].symbol;
        batch[i].on_board = !watch;
    }
    // Check board membership only when its composition or our page changed.
    static std::unordered_set<std::string> present;
    if (watch) {
        if (changed || language || count != lines.size()) {
            present.clear();
            std::unordered_set<std::string> wanted;
            for (const auto& item : batch) wanted.insert(item.key);
            for (const auto& item : g_visible) {
                if (present.size() == count) break;
                if (wanted.count(item.symbol)) present.insert(item.symbol);
            }
        }
        for (auto& item : batch) item.on_board = present.count(item.key) != 0;
    }
    auto_live::Plan estimate;
    std::string error;
    const auto_live::Plan* plan = nullptr;
    const char* source = "Screen cushions only";
#ifdef IMBALANCE_LIVE_ENTRY
    if (g_run) {
        plan = &g_run->plan;
        source = "Run estimates";
    } else if (g_source == "AUTO LIVE (shared)") source = "No active plan";
    else
#endif
    {
        estimate.filter.market = "NASDAQ+NYSE+AMEX";
        if (read_order_settings(estimate.settings,error)) plan = &estimate;
        else source = "Check settings";
    }
    const auto feed = health_source();
    ULONGLONG now;
    {
        std::lock_guard<std::mutex> guard(g_rows_mutex);
        now = GetTickCount64();
        const bool running = g_running.load();
        for (auto& item : batch) {
            const auto pos = g_rows.find(item.key);
            if (pos == g_rows.end()) {
#ifdef IMBALANCE_LIVE_ENTRY
                item.held = g_quarantined.count(item.key) != 0;
#endif
                continue;
            }
            item.row = pos->second;
            item.health = g_health.observe(feed,item.key,now,running);
        }
    }
    auto header = translate(source) + L"    \u00b7    " + translate("Read only. No orders or subscriptions.");
    auto range = std::to_wstring(total ? start+1 : 0) + L" \u2013 " + std::to_wstring(start+count) +
        L"   /   " + std::to_wstring(total);
    if (header != summary || range != page_text || language) {
        summary = std::move(header);
        page_text = std::move(range);
        RECT strip{0,55,32000,kTopY};
        InvalidateRect(host,&strip,FALSE);
    }
    EnableWindow(GetDlgItem(host,back),page != 0);
    EnableWindow(GetDlgItem(host,forward),page < last);
    const auto sel = selected();
    const std::string key = !target.empty() ? target : sel >= 0 ? lines[sel].key : "";
    int next = -1;
    std::vector<Line> result;
    result.reserve(count);
    std::array<bool,kPageSize> dirty{};
    for (size_t i=0; i<count; ++i) {
        auto line = describe(batch[i],now,plan);
        if (key == line.key) next = static_cast<int>(i);
        dirty[i] = i >= lines.size() || line.cells != lines[i].cells ||
            line.valid != lines[i].valid || line.caution != lines[i].caution;
        result.push_back(std::move(line));
    }
    const auto detail = [](int i) -> const Line* {
        return lines.empty() ? nullptr : &lines[i<0 ? 0 : i];
    };
    const auto* before = detail(sel);
    changing = true;
    const bool resized = count != lines.size();
    lines.swap(result);
    const auto* after = detail(next);
    const bool repaint = resized || language || sel != next || !target.empty() ||
        (before && after && (before->quote != after->quote || before->activity != after->activity ||
                             before->context != after->context || before->key != after->key));
    if (resized) ListView_SetItemCountEx(table,static_cast<int>(count),LVSICF_NOSCROLL|LVSICF_NOINVALIDATEALL);
    if (sel != next) {
        ListView_SetItemState(table,-1,0,LVIS_SELECTED|LVIS_FOCUSED);
        if (next >= 0) ListView_SetItemState(table,next,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
    }
    if (!target.empty() && next >= 0) ListView_EnsureVisible(table,next,FALSE);
    if (resized || language) InvalidateRect(table,nullptr,FALSE);
    else for (int i=0; i<static_cast<int>(count); ++i) if (dirty[i]) ListView_RedrawItems(table,i,i);
    changing = false;
    if (repaint) footer();
}

void move_to(bool pinned_view, size_t index, const std::string& key = {}) {
    watch = pinned_view;
    warning = nullptr;
    page = index;
    ListView_SetItemState(table,-1,0,LVIS_SELECTED|LVIS_FOCUSED);
    if (!lines.empty()) ListView_EnsureVisible(table,0,FALSE);
    captions();
    refresh(true,key);
    footer();
}

void pin(std::string key) {
    if (key.empty()) {
        warning = "Use a full symbol: ABC.NQ, ABC.NY or ABC.AM";
        InvalidateRect(host,nullptr,FALSE);
        return;
    }
    if (!is_pin(key)) pins.push_back(key);
    SetDlgItemTextW(host,symbol,L"");
    const auto offset = std::find(pins.begin(),pins.end(),key) - pins.begin();
    move_to(true,static_cast<size_t>(offset)/kPageSize,key);
}

void toggle_selected() {
    const auto i = selected();
    if (i < 0) return;
    const auto key = lines[i].key;
    const auto pos = std::find(pins.begin(),pins.end(),key);
    if (pos == pins.end()) pin(key);
    else {
        pins.erase(pos);
        move_to(watch,page,watch ? "" : key);
    }
}

void layout() {
    RECT rc{};
    GetClientRect(host,&rc);
    const auto w = rc.right;
    MoveWindow(GetDlgItem(host,back),w-108,18,38,34,TRUE);
    MoveWindow(GetDlgItem(host,forward),w-62,18,38,34,TRUE);
    MoveWindow(table,24,kTopY,w-48,rc.bottom-kTopY-kBottom,TRUE);
}

void label(HDC dc, RECT box, const std::wstring& value, HFONT font, COLORREF color, UINT align = DT_LEFT) {
    auto old = SelectObject(dc,font);
    SetTextColor(dc,color);
    SetBkMode(dc,TRANSPARENT);
    DrawTextW(dc,value.c_str(),-1,&box,DT_SINGLELINE|DT_NOPREFIX|DT_VCENTER|DT_END_ELLIPSIS|align);
    SelectObject(dc,old);
}

void paint(HDC dc) {
    RECT rc{};
    GetClientRect(host,&rc);
    input_style::fill(dc,rc,kCanvas);
    const LONG right = rc.right-24, y = rc.bottom-kBottom;
    label(dc,{24,12,142,56},translate("Focus"),g_title_font,kInk);
    label(dc,{24,57,right-174,88},warning ? translate(warning) : summary,g_ui_font,warning ? kWarnText : kLabel);
    label(dc,{right-168,57,right,88},page_text,g_ui_font,kLabel,DT_RIGHT);
    const auto sel = selected();
    {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        round_rect(g,{24,y+12,right,y+96},9.f,kSummary,kLine);
    }
    if (lines.empty()) {
        label(dc,{44,y+15,right-18,y+93},translate(watch ? "Pin a full symbol or double-click a board row." :
            "No board rows. Add a full symbol to watch it."),g_section_font,kLabel);
    } else {
        const auto& item = lines[sel < 0 ? 0 : sel];
        const LONG divide = 260;
        const auto tone = item.valid ? kInk : kMuted;
        label(dc,{44,y+22,divide-12,y+56},item.cells[0],item.key.size()>14?g_ui_font:g_value_font,tone);
        label(dc,{44,y+56,divide-8,y+82},item.context,g_small_font,kLabel);
        input_style::fill(dc,{divide,y+30,divide+1,y+78},kField);
        label(dc,{divide+22,y+22,right-16,y+56},item.quote,
              item.quote.size()>76 || right<1070?g_ui_font:g_section_font,tone);
        label(dc,{divide+22,y+56,right-16,y+82},item.activity,g_ui_font,kLabel);
    }
    label(dc,{24,y+104,right,y+130},translate("Spread: B = Cnt - Auc, S = Auc - Cnt. Residual uses the rounded limit instead of Auc. Not profit."),g_small_font,kLabel);
    label(dc,{24,y+130,right,y+155},translate("Latest event: turn, size at least 2x, or below half the side peak. Pins last until app exit."),g_small_font,kMuted);
}

HWND child(int id, const wchar_t* type, DWORD style, int x, int w, const wchar_t* name = L"") {
    HWND window = CreateWindowExW(0,type,name,WS_CHILD|WS_VISIBLE|WS_TABSTOP|style,
        x,18,w,34,host,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
    if (window) SendMessageW(window,WM_SETFONT,reinterpret_cast<WPARAM>(g_ui_font),FALSE);
    if (window && id != symbol && id != kList) SetWindowSubclass(window,button_proc,1,0);
    return window;
}

bool create() {
    ui_theme::apply_window_chrome(host);
    if (!child(board,L"BUTTON",BS_OWNERDRAW,146,108) || !child(pinned,L"BUTTON",BS_OWNERDRAW,262,122) ||
        !child(symbol,L"EDIT",ES_AUTOHSCROLL,406,180) ||
        !child(add,L"BUTTON",BS_OWNERDRAW,594,112) || !child(toggle,L"BUTTON",BS_OWNERDRAW,714,100) ||
        !child(back,L"BUTTON",BS_OWNERDRAW,826,38,L"\u2039") ||
        !child(forward,L"BUTTON",BS_OWNERDRAW,872,38,L"\u203a")) return false;
    auto entry=GetDlgItem(host,symbol);
    SetWindowSubclass(entry,input_style::inset,20,kCanvas);
    SetWindowPos(entry,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED);
    SendDlgItemMessageW(host,symbol,EM_SETLIMITTEXT,128,0);
    SendDlgItemMessageW(host,symbol,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(8,8));
    SendDlgItemMessageW(host,symbol,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(L"ABC.NQ"));
    table = child(kList,WC_LISTVIEWW,LVS_REPORT|LVS_SINGLESEL|LVS_OWNERDATA|LVS_SHOWSELALWAYS|LVS_NOSORTHEADER|LVS_SHAREIMAGELISTS,18,900);
    if (!table) return false;
    ListView_SetUnicodeFormat(table,TRUE);
    ListView_SetExtendedListViewStyle(table,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER);
    ListView_SetBkColor(table,kCard);
    ListView_SetTextBkColor(table,kCard);
    ListView_SetTextColor(table,kInk);
    dark_style(table,L"DarkMode_Explorer");
    SetWindowSubclass(table,frame_proc,2,0);
    spacing = ImageList_Create(1,39,ILC_COLOR32,1,1);
    if (spacing) ListView_SetImageList(table,spacing,LVSIL_SMALL);
    SendMessageW(ListView_GetHeader(table),WM_SETFONT,reinterpret_cast<WPARAM>(g_value_font),TRUE);
    for (int i=0; i<static_cast<int>(std::size(columns)); ++i) {
        LVCOLUMNW col{};
        col.mask = LVCF_WIDTH|LVCF_FMT|LVCF_SUBITEM;
        col.cx = columns[i].width;
        col.iSubItem = i;
        col.fmt = (i>=2 && i!=4 && i!=10) ? LVCFMT_RIGHT : LVCFMT_LEFT;
        if (SendMessageW(table,LVM_INSERTCOLUMNW,i,reinterpret_cast<LPARAM>(&col)) < 0) return false;
    }
    layout();
    return true;
}

LRESULT notify(NMHDR* info) {
    if (info->hwndFrom != table) return 0;
    if (info->code == LVN_ITEMCHANGED || info->code == LVN_ODSTATECHANGED) footer();
    if (info->code == NM_DBLCLK) {
        const auto i = static_cast<size_t>(reinterpret_cast<NMITEMACTIVATE*>(info)->iItem);
        if (i < lines.size()) pin(lines[i].key);
    }
    if (info->code == LVN_GETDISPINFOW) {
        auto& item = reinterpret_cast<NMLVDISPINFOW*>(info)->item;
        if ((item.mask & LVIF_TEXT) && static_cast<size_t>(item.iItem)<lines.size() &&
            static_cast<size_t>(item.iSubItem)<std::size(columns))
            wcsncpy_s(item.pszText,item.cchTextMax,lines[item.iItem].cells[item.iSubItem].c_str(),_TRUNCATE);
    }
    if (info->code != NM_CUSTOMDRAW) return 0;
    auto* draw = reinterpret_cast<NMLVCUSTOMDRAW*>(info);
    if (draw->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
    const auto index = draw->nmcd.dwItemSpec;
    if (draw->nmcd.dwDrawStage == CDDS_ITEMPREPAINT && index < lines.size()) {
        const auto& line = lines[index];
        auto dc = draw->nmcd.hdc;
        RECT row{};
        if (!ListView_GetItemRect(table,static_cast<int>(index),&row,LVIR_BOUNDS) || IsRectEmpty(&row))
            return CDRF_DODEFAULT;
        const bool active=static_cast<int>(index)==selected();
        RECT bounds{};
        GetClientRect(table,&bounds);
        row.right = (std::max)(row.right,bounds.right);
        input_style::fill(dc,row,active?kAccentTint:(draw->nmcd.uItemState&CDIS_HOT)?kRowHover:kCard);
        input_style::fill(dc,{row.left,row.bottom-1,row.right,row.bottom},kHairline);
        if (active) input_style::fill(dc,{row.left,row.top+6,row.left+3,row.bottom-6},kAccent);
        const HWND header = ListView_GetHeader(table);
        for (int col=0; col<static_cast<int>(std::size(columns)); ++col) {
            RECT cell{};
            if (!Header_GetItemRect(header,col,&cell) || cell.right-cell.left<=20) continue;
            MapWindowPoints(header,table,reinterpret_cast<POINT*>(&cell),2);
            cell.top = row.top;
            cell.bottom = row.bottom;
            InflateRect(&cell,-10,0);
            const auto& value=line.cells[col];
            const bool quantity=col==2 || col==3;
            const bool numeric=col>=2 && col!=4 && col!=10;
            auto color=col==0 || col==2?kInk:col>=9?kLabel:kBody;
            if (!line.valid || value==L"--") color=kMuted;
            else if(col==4 || (col==10 && line.caution)) color=kWarnText;
            else if(col==1 && value==L"B") color=kBuy;
            else if(col==1 && value==L"S") color=kDangerText;
            else if(col==8 && line.residual) color=line.residual<0?kDangerText:kBuy;
            const auto face=col==0 && value.size()<12?g_section_font:g_ui_font;
            label(dc,cell,quantity && value!=L"--"?grouped(value):value,face,color,numeric?DT_RIGHT:DT_LEFT);
        }
        return CDRF_SKIPDEFAULT;
    }
    return CDRF_DODEFAULT;
}

LRESULT CALLBACK proc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        host = window;
        return create() ? 0 : -1;
    case WM_GETMINMAXINFO:
        reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {954,420};
        return 0;
    case WM_SIZE: if (table && wp != SIZE_MINIMIZED) layout(); return 0;
    case WM_NOTIFY: return notify(reinterpret_cast<NMHDR*>(lp));
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(window,&ps);
        paint(dc);
        EndPaint(window,&ps);
        return 0;
    }
    case WM_CTLCOLOREDIT:
        SetBkColor(reinterpret_cast<HDC>(wp),kWell);
        SetTextColor(reinterpret_cast<HDC>(wp),kInk);
        return reinterpret_cast<LRESULT>(g_well_brush);
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        buffer_item(item,[](const DRAWITEMSTRUCT& area) {
            const auto id = area.CtlID;
            const bool active = id == static_cast<UINT>(watch ? pinned : board);
            const bool off = (area.itemState&ODS_DISABLED) != 0;
            const bool hot = !off && g_hover_button==area.hwndItem;
            const bool down = (area.itemState&ODS_SELECTED) != 0;
            const bool tab = id==board || id==pinned;
            const auto face = off?kCard:down?kWell:active?kAccentTint:hot?kSoft:tab?kCanvas:kCard;
            const auto edge = active?kAccentDeep:off || tab?face:hot?kFieldHover:kField;
            const auto color = off?kDisabled:active || id==add?kAccentHover:tab && !hot?kLabel:kInk;
            input_style::fill(area.hDC,area.rcItem,kCanvas);
            {
                Gdiplus::Graphics g(area.hDC);
                g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                round_rect(g,area.rcItem,6.f,face,edge);
            }
            wchar_t name[96]{};
            GetWindowTextW(area.hwndItem,name,96);
            label(area.hDC,area.rcItem,name,id==back || id==forward?g_value_font:g_ui_font,color,DT_CENTER);
            if ((area.itemState&ODS_FOCUS) && !(area.itemState&ODS_NOFOCUSRECT)) {
                auto box = area.rcItem;
                InflateRect(&box,-3,-3);
                DrawFocusRect(area.hDC,&box);
            }
        });
        return TRUE;
    }
    case WM_COMMAND: {
        if (HIWORD(wp) != BN_CLICKED) break;
        switch (LOWORD(wp)) {
        case board: move_to(false,0); break;
        case pinned: move_to(true,0); break;
        case back: if (page) move_to(watch,page-1); break;
        case forward: move_to(watch,page+1); break;
        case toggle: toggle_selected(); break;
        case add: {
            wchar_t input[130]{};
            GetDlgItemTextW(window,symbol,input,130);
            pin(focus_signals::watch_key(input));
            break;
        }
        case IDCANCEL: DestroyWindow(window); break;
        }
        return 0;
    }
    case WM_NCDESTROY:
        if (spacing) ImageList_Destroy(spacing);
        spacing = nullptr;
        table = host = nullptr;
        lines.clear();
        return DefWindowProcW(window,msg,wp,lp);
    }
    return DefWindowProcW(window,msg,wp,lp);
}

void open(std::string key = {}) {
    if (!host) {
        WNDCLASSW wc{};
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
        wc.lpfnWndProc = proc;
        wc.lpszClassName = L"NextFocusReadOnly";
        if (!RegisterClassW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return;
        MONITORINFO monitor{sizeof(MONITORINFO)};
        if (!GetMonitorInfoW(MonitorFromWindow(g_window,MONITOR_DEFAULTTONEAREST),&monitor)) return;
        const auto work = monitor.rcWork;
        const LONG w = (std::min)(1224L,work.right-work.left);
        const LONG h = (std::min)(674L,work.bottom-work.top);
        if (!CreateWindowExW(WS_EX_TOOLWINDOW,wc.lpszClassName,L"",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
                work.left+(work.right-work.left-w)/2,work.top+(work.bottom-work.top-h)/2,w,h,
                g_window,nullptr,wc.hInstance,nullptr)) return;
        move_to(watch,page);
    }
    if (IsIconic(host)) ShowWindow(host,SW_RESTORE);
    if (!key.empty()) pin(std::move(key));
    if (IsWindowVisible(g_window)) {
        ShowWindow(host,SW_SHOW);
        SetForegroundWindow(host);
    }
}

bool process(MSG& msg) {
    if (!host || (msg.hwnd != host && !IsChild(host,msg.hwnd))) return false;
    if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) DestroyWindow(host);
    else if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN && msg.hwnd == GetDlgItem(host,symbol))
        SendMessageW(host,WM_COMMAND,add,0);
    else if (!IsDialogMessageW(host,&msg)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return true;
}
} // namespace focus_window
