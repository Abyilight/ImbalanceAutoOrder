#include "preview.cpp"
#include <cwchar>
#include <filesystem>
#include <fstream>

#ifndef IMBALANCE_LIVE_ENTRY
LRESULT CALLBACK track_selection(HWND window,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data) {
    const auto result=DefSubclassProc(window,msg,wp,lp);
    if(msg==WM_NOTIFY) {
        const auto* info=reinterpret_cast<NMHDR*>(lp);
        if(info && info->hwndFrom==g_list &&
           (info->code==LVN_ITEMCHANGED || info->code==LVN_ODSTATECHANGED))
            *reinterpret_cast<bool*>(data)=true;
    }
    return result;
}
#endif

#ifdef IMBALANCE_LIVE_ENTRY
LRESULT CALLBACK count_scroll_layout(HWND window, UINT message, WPARAM wparam, LPARAM lparam,
                                     UINT_PTR, DWORD_PTR data) {
    if (message == WM_WINDOWPOSCHANGING) ++*reinterpret_cast<unsigned*>(data);
    return DefSubclassProc(window, message, wparam, lparam);
}

void CALLBACK enter_symbol_filter(HWND host, UINT, UINT_PTR id, DWORD) {
    const HWND dialog = GetLastActivePopup(host);
    const HWND field = GetFocus();
    if (dialog == host || !field || GetParent(field) != dialog) return;
    KillTimer(host, id);
    SetWindowTextW(field, L"");
    if (id == 10) SendMessageW(field, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(L"unsaved\r\nabc.nq"));
    SendMessageW(dialog, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
    if (IsWindow(dialog)) PostMessageW(dialog, WM_CLOSE, 0, 0);
}

#endif

// Runs the real preview window procedure in a hidden window. The parent copies
// this executable into a unique temporary folder, so all exe-relative state is
// isolated. No feed connection button is invoked and no socket is opened here.
int child_case(bool reopen) {
    int failures = 0;
    auto check = [&](bool value, const char* name) {
        if (!value) { std::printf("FAIL: %s\n", name); ++failures; }
    };
    INITCOMMONCONTROLSEX init{sizeof(init), ICC_LISTVIEW_CLASSES};
    if (!InitCommonControlsEx(&init)) return 1;
    WNDCLASSW wc{};
    wc.lpfnWndProc = window_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"IsolatedPreviewWorkflow";
    if (!RegisterClassW(&wc)) return 1;
    HWND window = CreateWindowExW(0, wc.lpszClassName, L"Hidden paper workflow test",
        WS_OVERLAPPEDWINDOW | WS_VSCROLL | WS_CLIPCHILDREN, 0, 0, 1280, 980, nullptr, nullptr, wc.hInstance, nullptr);
    if (!window) return 1;
#ifdef IMBALANCE_LIVE_ENTRY
    start_board_log();
    check(board_log != nullptr,"standalone board log opens without auto mode");
    if (board_log) {
        const auto path = board_log->path();
        set_status("Waiting for live market data.");
        refresh();
        refresh();
        board_log.reset();
        std::ifstream input(path, std::ios::binary);
        const std::string data((std::istreambuf_iterator<char>(input)), {});
        input.close();
        check(path.filename().wstring().find(L"board_")==0 &&
              data.find("\"event\":\"board_started\"")!=std::string::npos &&
              data.find("\"event\":\"board_status\"")!=std::string::npos &&
              data.find("\"event\":\"board_health\"")!=std::string::npos &&
              data.find("board_health")==data.rfind("board_health") &&
              data.find("\"reception\":\"No feed\"")!=std::string::npos &&
              data.find("\"nq_gap_seconds\":\"0\"")!=std::string::npos &&
              data.find("\"visible\":\"0\"")!=std::string::npos,"standalone board log and throttling");
        check(DeleteFileW(path.c_str()) && RemoveDirectoryW(path.parent_path().c_str()),"isolated board cleanup");
    }
#endif
    const auto columns=ListView_GetHeader(g_list);
    check(columns && Header_GetItemCount(columns)==9 && GetDlgItem(g_page,kBreadth) && g_largest_size==0 && !detail_row(),
          "empty dashboard has no invented values");
    NMLVCUSTOMDRAW empty_draw{};
    empty_draw.nmcd.hdr={g_list,kList,NM_CUSTOMDRAW};
    empty_draw.nmcd.dwDrawStage=CDDS_PREPAINT;
    check((GetWindowLongPtrW(g_list,GWL_STYLE)&WS_CLIPCHILDREN) &&
        (SendMessageW(window,WM_NOTIFY,kList,reinterpret_cast<LPARAM>(&empty_draw)) & CDRF_NOTIFYPOSTPAINT),
        "empty state paints within the list, independently of its protected header");
    check(grouped(L"1234567890")==L"1,234,567,890" && grouped(L"-")==L"-", "volume formatting");
    {
        market::Row r{"PAIR.NQ","B","Q",600000,23.10,23.02,120000};
        auto c=compare_quote(&r);
        check(chart_number(c.delta,4,true)==L"+0.0800" && chart_number(c.percent,2,true,L"%")==L"+0.35%" &&
              chart_number(c.multiple,2,false,L"\u00d7")==L"5.00\u00d7" &&
              bar_pixels(c.paired,c.imbalance)==72 && bar_pixels(c.imbalance,c.imbalance)==358,
              "price comparison uses continuous price and volume bars start at zero");
        r.auction=9.0; r.continuous=12.0; r.side="S"; r.paired=1200000;
        c=compare_quote(&r);
        check(chart_number(c.delta,4,true)==L"\u22123.0000" && chart_number(c.percent,2,true,L"%")==L"\u221225.00%" &&
              c.multiple==0.5 && bar_pixels(c.imbalance,c.paired)==179,"negative price gap and smaller imbalance");
        r.side="B"; r.continuous=9.0;
        c=compare_quote(&r);
        check(c.delta==0.0 && c.percent==0.0 && chart_number(c.percent,2,true,L"%")==L"0.00%", "equal prices");
        r.continuous=0.0; r.paired=0; r.size=0;
        c=compare_quote(&r);
        check(c.delta==9.0 && !c.percent && !c.multiple && bar_pixels(0,0)==0,"zero base never divides");
        r.auction.reset(); r.continuous=12.0; r.paired.reset();
        c=compare_quote(&r);
        check(!c.delta && !c.percent && !c.multiple && chart_number(c.percent,2,true,L"%")==L"\u2014" &&
              c.continuous==12 && !compare_quote(nullptr).delta,"absent price, missing volume or empty table");
    }
    auto click = [&](int id) {
        SendMessageW(g_page, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), 0);
    };
    const auto rect_for=[](HWND child) {
        RECT rect{};
        GetWindowRect(child,&rect);
        return rect;
    };
    const auto button_rect=rect_for(GetDlgItem(g_page,kRefreshData));
    check(button_rect.left>rect_for(g_update_metric).right &&
          button_rect.right<rect_for(GetDlgItem(g_page,kExpand)).left &&
          button_rect.bottom<rect_for(g_list).top,"refresh has a separate slot next to last update");
    click(kRefreshData);
    check(g_visible.empty() && !g_running && !g_last_valid_tick.load() &&
        text_of(kRefreshData)=="No data","refresh never starts a feed or fabricates data");
    g_feedback_until=1;
    SendMessageW(window,WM_TIMER,kRefreshTimer,0);
    check(text_of(kRefreshData)=="Refresh data","refresh acknowledgment expires");
    RECT overview{},expanded{},restored{};
    GetWindowRect(g_list,&overview);
    click(kExpand);
    GetWindowRect(g_list,&expanded);
    check(rect_for(GetDlgItem(g_page,kRefreshData)).top==button_rect.top-206,
          "refresh follows expanded table");
    check(g_expanded && expanded.top==overview.top-206 && expanded.bottom==overview.bottom &&
        !(GetWindowLongPtrW(GetDlgItem(g_page,kMix),GWL_STYLE)&WS_VISIBLE) &&
        !(GetWindowLongPtrW(GetDlgItem(g_page,kBreadth),GWL_STYLE)&WS_VISIBLE),
        "expanded list uses both summary panels and keeps its bottom edge");
    click(kExpand);
    GetWindowRect(g_list,&restored);
    check(!g_expanded && EqualRect(&overview,&restored) &&
        (GetWindowLongPtrW(GetDlgItem(g_page,kMix),GWL_STYLE)&WS_VISIBLE) &&
        (GetWindowLongPtrW(GetDlgItem(g_page,kBreadth),GWL_STYLE)&WS_VISIBLE),
        "summary and original list geometry restored");
    const auto shown=[](int id) {
        return (GetWindowLongPtrW(GetDlgItem(g_page,id),GWL_STYLE)&WS_VISIBLE)!=0;
    };
    check(shown(kBoard) && shown(kList) && shown(kConnect) && !shown(kSymbol) && !shown(kPaperOpen),
          "default market board uses only board controls");
    if (!reopen) {
#ifdef IMBALANCE_LIVE_ENTRY
        {
            const auto signal=[] {
                wchar_t text[256]{};
                GetWindowTextW(g_signal,text,static_cast<int>(std::size(text)));
                return std::wstring(text);
            };
            const auto saved=g_filter;
            const auto info=[] {
                wchar_t text[300]{};
                GetWindowTextW(g_feed_info,text,static_cast<int>(std::size(text)));
                return std::wstring(text);
            };
            const auto saved_source=g_source;
            refresh(true);
            check(signal().find(L"No feed")==0,"initial badge reports no receiver");
            g_source="PProAPI";
            g_running=true;
            BoardRx rx;
            rx.port=19112;
            publish_board_rx(rx);
            g_filter.market="NASDAQ+NYSE";
            refresh(true);
            check(signal().find(L"Waiting for UDP  0/2")==0 && signal().find(L"NQ missing")!=std::wstring::npos &&
                  signal().find(L"NY missing")!=std::wstring::npos,"HTTP setup alone is not quote receipt");
            rx.packets=1;
            rx.last_packet=GetTickCount64();
            publish_board_rx(rx);
            refresh();
            check(signal().find(L"Waiting for quotes  0/2")==0,"non-quote packets do not imply receipt");
            g_filter.market="NASDAQ+NYSE+AMEX+UNKNOWN";
            g_filter.size.min=1000;
            market::Row nq{"UNIT.NQ","B","Q",10,1.0,1.0,100};
            market::Row ny{"UNIT.NY","B","N",10,1.0,1.0,100};
            market::Row am{"UNIT.AM","B","N",10,1.0,1.0,100};
            BoardMarkets sample;
            nq.effective_tick=100;
            sample.update({nq});
            check(sample.progress(market::kNasdaq,100+auto_live::kFreshMs,true).recent==1 &&
                  sample.progress(market::kNasdaq,101+auto_live::kFreshMs,true).stale,
                  "market ages expire without another packet");
            market::Row plus{"UNIT+.NY","B","N",100000,77.0,88.0,200};
            rx.mode=BoardMode::standard;
            rx.wire.unknown_source=rx.wire.arca=17;
            rx.counts.cadence.observe(57301000);
            rx.counts.cadence.observe(57303000);
            publish_board_rx(rx);
            check(put_row(plus),"synthetic display-only quote");
            refresh(true);
            check(g_visible.empty() && !g_last_valid_tick && signal().find(L"0/3")!=std::wstring::npos &&
                  g_empty_message.find("Show all")!=std::string::npos &&
                  info().find(L"Reconnect")!=std::wstring::npos && info().find(L"ARCA excluded: 17")!=std::wstring::npos &&
                  info().find(L"NQ gaps (s): 1")!=std::wstring::npos,"view-only quote is not evidence of market freshness");
            click(kShowAll);
            check(g_visible.size()==1 && health_cell(0,8)=="View only" && g_auto_live.exit_symbol.empty(),
                  "show all has label and cannot use display-only reference price");
            click(kShowAll);
            check(put_row(nq) && put_row(ny,rx.last_packet-7000),"synthetic mixed ages");
            refresh(true);
            check(g_visible.empty() && signal().find(L"Partial feed  1/3")==0 &&
                  signal().find(L"NY stale")!=std::wstring::npos && signal().find(L"AM missing")!=std::wstring::npos,
                  "before filters: missing versus stale with UNKNOWN excluded");
            check(put_row(ny) && put_row(am),"complete all three listing markets");
            refresh();
            check(signal().find(L"Recent quotes  3/3")==0 && g_visible.empty(),"NYSE .AM updates count for AM only");
            check(g_signal_color==kWarnText,"3/3 does not mask gaps or omitted AMEX request");
            rx.mode=BoardMode::with_amex;
            rx.amex_failed=true;
            publish_board_rx(rx);
            refresh();
            check(info().find(L"AMEX subscription failed")!=std::wstring::npos,
                  "incidental AMEX quote does not mask setup failure");
            display_quote(nq,GetTickCount64(),false);
            refresh();
            check(signal().find(L"Partial feed  2/3")==0 && signal().find(L"NQ missing")!=std::wstring::npos,
                  "quarantine removes market evidence");
            g_filter.market="NYSE";
            check(put_row(ny,rx.last_packet-7000),"age selected market");
            refresh(true);
            check(signal().find(L"Stale feed  0/1")==0 && signal().find(L"AM ")==std::wstring::npos,
                  "unselected recent market does not mask a stale one");
            rx.last_packet=GetTickCount64()-11000;
            publish_board_rx(rx);
            refresh();
            check(signal().find(L"No UDP updates  0/1")==0 && signal().find(L"NY stale")!=std::wstring::npos,
                  "silent receiver cannot keep old quotes recent");
            g_running=false;
            refresh();
            check(signal().find(L"Feed stopped")==0 && signal().find(L"recent")==std::wstring::npos,
                  "held symbols do not indicate a running feed");
            clear_rows();
            g_filter=saved;
            g_source=saved_source;
            refresh(true);
        }
        {
            const auto saved=g_filter;
            for(int i=0;i<90;++i) {
                market::Row row{"FIX"+std::to_string(i)+(i?".AM":".NY"),"B","N",12103-i,1.94,0.0,12115};
                check(put_row(row),"synthetic board insertion");
                if(i%5==0) refresh();
            }
            refresh();
            check(g_visible.size()==1 && ListView_GetItemCount(g_list)==1 &&
                  detail_row() && detail_row()->symbol=="FIX0.NY","single visible quote from mixed listings");
            click(kShowAll);
            check(g_show_all && g_visible.size()==90 && ListView_GetItemCount(g_list)==90 &&
                  same_filter(saved,g_filter) && !g_running && !g_run,"show held rows without altering eligibility");
            ListView_EnsureVisible(g_list,89,FALSE);
            click(kShowAll);
            check(!g_show_all && g_visible.size()==1 && ListView_GetItemCount(g_list)==1 &&
                  ListView_GetTopIndex(g_list)==0 && same_filter(saved,g_filter),"restore filtered top row after scrolling");
            ListView_SetItemCountEx(g_list,0,0);
            refresh();
            check(ListView_GetItemCount(g_list)==1,"repair stale native row count");
            market::WireStats stats;
            market::Row row;
            std::string why;
            const auto bad="Message=Imbalance,Symbol=MASK.NY,Side=B,Volume=100,Source=ARCA";
            check(auto_live::parse_wire(bad,row,why,&stats,true) && stats.unknown_source==1 &&
                  stats.unknown_ny==1 && std::string_view(stats.last_unknown)=="ARCA" &&
                  auto_live::parse_wire(bad,row,why),"reject unknown source for both display and trading");
            check(auto_live::parse_wire("Message=Imbalance,Symbol=MASK.NQ,Source=PRIVATE",row,why,&stats,true) &&
                  stats.unknown_nq==1 && std::string_view(stats.last_unknown)=="other","no arbitrary source text logged");
            clear_rows();
            refresh();
        }
#endif
        const auto hit = [](int column) {
            NMHEADERW event{};
            event.hdr.hwndFrom = ListView_GetHeader(g_list);
            event.hdr.idFrom = GetDlgCtrlID(event.hdr.hwndFrom);
            event.hdr.code = HDN_ITEMCLICKW;
            event.iItem = column;
            SendMessageW(g_list, WM_NOTIFY, event.hdr.idFrom, reinterpret_cast<LPARAM>(&event));
        };
        const auto arrow = [](int column, wchar_t mark) {
            wchar_t text[80]{};
            LVCOLUMNW col{};
            col.mask = LVCF_TEXT;
            col.pszText = text;
            col.cchTextMax = static_cast<int>(std::size(text));
            SendMessageW(g_list, LVM_GETCOLUMNW, column, reinterpret_cast<LPARAM>(&col));
            return std::wcschr(text,mark) != nullptr;
        };
        const auto original = g_filter;
        const auto original_source = g_source;
        g_source = "UDP LISTEN";
        g_running = true;
        g_filter = market::Filter{};
        g_filter.top_n = 2;
        g_filter.sort = market::Sort::symbol;
        g_filter.descending = false;
        const auto stamp = GetTickCount64();
        market::Row a{"AAA.NQ","B","Q",9,101.25,8.0,120};
        market::Row b{"BBB.NY","S","N",100,9.25,10.0,90};
        const market::Row c{"CCC.NY","B","N",2000,200.0,20.0,300};
        check(put_row(a,stamp) && put_row(b,stamp-12000) && put_row(c,stamp),"board sorting input");
        refresh(true);
        check(g_visible.size()==2 && !text_of(kPresetRank).empty(),"preset rank summary and Top N");
        ListView_SetItemState(g_list,0,LVIS_SELECTED,LVIS_SELECTED);
        for (int column=0;column<9;++column) {
            const bool a_high = column==3 || column==5;
            hit(column);
            check(g_board_sort.column==column && g_board_sort.descending && arrow(column,L'\u25bc') &&
                  g_visible.size()==2 && g_visible.front().symbol==(a_high?a.symbol:b.symbol),
                  "column first click descending within current Top N");
            check(detail_row() && detail_row()->symbol==a.symbol &&
                  g_visible_health[detail_index()].state==feed_health::State::recent,
                  "selection and health stay paired after sort");
            hit(column);
            check(!g_board_sort.descending && arrow(column,L'\u25b2') &&
                  g_visible.front().symbol==(a_high?b.symbol:a.symbol),"second click ascending");
            hit(column);
            check(g_board_sort.column==-1 && !arrow(column,L'\u25b2') && !arrow(column,L'\u25bc') &&
                  g_visible.front().symbol==a.symbol,"third click restores original ranking");
        }
        hit(3);
        hit(2);
        check(g_board_sort.column==2 && !arrow(3,L'\u25bc') && g_visible.front().symbol==b.symbol,
              "switching columns restarts descending");
        a.size=150;
        b.continuous.reset();
        check(put_row(a) && put_row(b),"quote update under a header sort");
        refresh();
        check(g_visible.front().symbol==a.symbol && detail_row()->symbol==a.symbol,
              "new quote reorders rows without losing selection");
        hit(4);
        hit(4);
        check(g_visible.back().symbol==b.symbol && g_filter.sort==market::Sort::symbol && !g_filter.descending,
              "missing prices last in ascending order; no strategy change");
        hit(4);
        ListView_SetItemState(g_list,-1,0,LVIS_SELECTED|LVIS_FOCUSED);
        g_running=false;
        g_source=original_source;
        g_filter=original;
        clear_rows();
        refresh(true);
    }
    const auto filter_open=[] { return !!IsWindowVisible(g_filters); };
    check(!filter_open() && !GetDlgItem(g_page,kSymbol) && !GetDlgItem(g_page,kStrategies),
          "filter controls live in a separate owned window, no third tab");
    const int targets[]={GetDlgItem(g_filters,kEditSymbols)?kEditSymbols:kSymbol,kSide,kSizeMin,kAuctionMin,
                         kContinuousMin,kPairedMin,kMarket,kPresetRank,kPresetRank};
    for (int i=0;i<9;++i) {
        RECT header_cell{};
        const auto before=g_board_sort;
        check(Header_GetItemRect(columns,i,&header_cell),"column exists");
        const auto point=MAKELPARAM(header_cell.left+3,header_cell.top+4);
        SendMessageW(columns,WM_RBUTTONDOWN,MK_RBUTTON,point);
        SendMessageW(columns,WM_RBUTTONUP,0,point);
        check(filter_open() && GetFocus()==GetDlgItem(g_filters,targets[i]) &&
            g_board_sort.column==before.column && g_board_sort.descending==before.descending &&
            g_view==View::board && shown(kList),"right-click opens at related filter without sorting or navigating");
        SendMessageW(g_filters,WM_CLOSE,0,0);
    }
    SendMessageW(g_list,WM_CONTEXTMENU,reinterpret_cast<WPARAM>(g_list),-1);
    check(filter_open() && shown(kFilters) && shown(kList) && shown(kConnect) && shown(kRefreshData) &&
          GetWindow(g_filters,GW_OWNER)==window && IsWindowEnabled(window),"keyboard context opens without disabling the board");
    SetDlgItemTextW(g_filters,kTop,L"0");
    SendDlgItemMessageW(g_filters,kApply,BM_CLICK,0,0);
    check(filter_open() && g_filter_error && g_filter.top_n!=0,"invalid Top N keeps the editor open and retains ranking");
    SendMessageW(g_filters,WM_COMMAND,IDCANCEL,0);
    check(!filter_open() && text_of(kTop)==std::to_string(g_filter.top_n),"cancel discards only the filter draft");
    click(kFilters);
    const auto toggle_market = [](int id) { SendDlgItemMessageW(g_filters, id, BM_CLICK, 0, 0); };
    {
        const auto field_bounds = [&](int id) { return rect_for(GetDlgItem(g_filters, id)); };
        check(field_bounds(kSymbol).bottom < field_bounds(kMarket).top &&
              field_bounds(kApply).bottom - rect_for(g_filters).top <= 600,
              "filter content fits the compact popup");
        auto right=rect_for(g_filters).left;
        for (const auto& option : kMarketChecks) {
            const auto style = GetWindowLongPtrW(GetDlgItem(g_filters, option.id), GWL_STYLE);
            const auto bounds = field_bounds(option.id);
            check(IsWindowVisible(GetDlgItem(g_filters,option.id)) && (style & BS_TYPEMASK) == BS_AUTOCHECKBOX &&
                  (style & WS_TABSTOP) && right < bounds.left && bounds.right < rect_for(g_filters).right &&
                  text_of(option.id) == option.name, "separate keyboard-accessible market checkboxes");
            right = bounds.right;
        }
        check(market_selection() == "NASDAQ+NYSE" && !IsDlgButtonChecked(g_filters, kMarketUnknown),
              "old Q/N default checks both known markets only");
        const auto verify_click = [&](int id, const char* expected) {
            toggle_market(id);
            market::Filter draft;
            std::string reason;
            check(read_filter(draft, reason) && draft.market == expected, "independent checkboxes read back a market union");
        };
        verify_click(kMarket, "NYSE");
        verify_click(kMarketUnknown, "NYSE+UNKNOWN");
        verify_click(kMarketNyse, "UNKNOWN");
        verify_click(kMarket, "NASDAQ+UNKNOWN");
        verify_click(kMarketUnknown, "NASDAQ");
        toggle_market(kMarket);
        std::string reason;
        check(market_selection().empty() && !apply_current_filter(reason) && reason == kMissingMarket &&
              g_filter.market.empty() && g_strategies[g_strategy].filter.market.empty(),
              "zero checks reject apply and leave the old filter intact");
        verify_click(kMarketNyse, "NYSE");
        verify_click(kMarket, "NASDAQ+NYSE");
        verify_click(kMarketUnknown, "NASDAQ+NYSE+UNKNOWN");
        verify_click(kMarketAmex, "NASDAQ+NYSE+AMEX+UNKNOWN");
        verify_click(kMarketUnknown, "NASDAQ+NYSE+AMEX");
        verify_click(kMarket, "NYSE+AMEX");
        verify_click(kMarketNyse, "AMEX");
        for (unsigned mask = 1; mask <= 15; ++mask) {
            show_market_selection(market::selection_name(mask));
            check(market_selection() == market::selection_name(mask), "four independent markets restored");
        }
        activate_strategy(g_strategy);
        check(market_selection() == "NASDAQ+NYSE", "restoring a legacy preset resets all four checks");
        const auto original=g_strategies[g_strategy];
        SendDlgItemMessageW(g_filters,kPresetRank,CB_SETCURSEL,4,0);
        SendDlgItemMessageW(g_filters,kRankDirection,CB_SETCURSEL,1,0);
        SetDlgItemTextW(g_filters,kTop,L"37");
        SendDlgItemMessageW(g_filters,kApply,BM_CLICK,0,0);
        check(!filter_open() && g_filter.top_n==37 && g_filter.sort==market::Sort::continuous &&
              !g_filter.descending && g_board_sort.column<0,"preset ranking and Top N applied separately from display order");
        g_strategies[g_strategy]=original;
        activate_strategy(g_strategy);
        click(kFilters);
    }
    const auto initial=text_of(kTop);
    SetDlgItemTextA(g_filters,kTop,"31");
    click(kBoard);
    MSG key{};
    key.hwnd=g_list; key.message=WM_KEYDOWN; key.wParam=VK_F5;
    check(board_shortcut(key) && g_feedback_until!=0 && text_of(kTop)=="31" &&
        g_filter.top_n!=31,"F5 refreshes applied ranking without committing draft edits");
    refresh_feedback(nullptr,false);
    click(kExpand);
    click(kFilters);
    key.hwnd=GetDlgItem(g_filters,kTop);
    check(!board_shortcut(key) && !g_feedback_until,"F5 is scoped to the board");
    check(text_of(kTop)=="31" && shown(kList) && filter_open(),"unsaved filters survive focus mode");
    SetDlgItemTextA(g_filters,kTop,initial.c_str());
    SendMessageW(g_filters,WM_COMMAND,IDCANCEL,0);
    click(kBoard);
    check(shown(kList) && g_expanded && !shown(kMix),"focus mode survives navigation");
    click(kExpand);
#ifdef IMBALANCE_LIVE_ENTRY
    if (!reopen) {
        for (const int id : {kDemo, kOpenFeed, kOrderType, kSimOpen, kSimClose, kSimFlatOpen, kSimFlatClose,
                             kSimReset, kSimLog, kPaperView, kPaperOpen, kPaperClose, kPaperReview,
                             kPaperUnknown, kPaperResolve, kPaperState, kPaperLog})
            check(!GetDlgItem(g_page, id), "live panel has no synthetic data, scratch orders or paper controls");
        click(kDemo);
        click(kPaperOpen);
        refresh();
        std::wstring paper;
        std::string error;
        check(g_visible.empty() && exe_relative_path(L"paper_demo_ledger.txt", paper, error) &&
              GetFileAttributesW(paper.c_str()) == INVALID_FILE_ATTRIBUTES,
              "synthetic and paper commands cannot populate the live panel or create a ledger");
        check(!GetDlgItem(g_page,148) && kAutoLive==149, "retired command has no control or alias");
        SendMessageW(g_page,WM_COMMAND,MAKEWPARAM(148,BN_CLICKED),0);
        check(g_view==View::board && !g_auto_live.worker.joinable(),"retired command is inert");
        for (const int id : {kConnect, kListenUdp, kStop, kAutoLive, kCatalog})
            check(GetDlgItem(g_page, id) != nullptr, "market data and live actions remain available");
        for (const int id : {kShares, kOpenCap, kCloseCap, kPct, kAbsolute})
            check(!GetDlgItem(g_page, id) && field_window(id) && GetParent(field_window(id)) == g_auto_live.window,
                  "entry setting exists only in the Live strategy pane");
        const auto location = [&](int id) {
            RECT bounds{};
            GetWindowRect(field_window(id), &bounds);
            return bounds;
        };
        const auto strategy = location(kStrategies), filter = location(kSymbol);
        check(strategy.bottom < filter.top && location(kAddStrategy).right < location(kSaveSettings).left &&
              location(kAddStrategy).left > strategy.right && filter.right < location(kEditSymbols).left &&
              location(kApply).top > location(kPairedMax).bottom && location(kAutoLive).bottom < location(kMix).top &&
              location(kAutoLive).right < location(kCatalog).left && location(kCatalog).right < location(kLanguage).left &&
              location(kConnect).top > location(kList).bottom,
              "strategy columns, navigation and source actions have separate bounds");
        click(kFilters);
        const auto set_language = [&](int index) {
            SendDlgItemMessageW(g_page, kLanguage, CB_SETCURSEL, index, 0);
            SendMessageW(g_page, WM_COMMAND, MAKEWPARAM(kLanguage, CBN_SELCHANGE), 0);
        };
        const auto caption = [](HWND control) {
            wchar_t value[128]{};
            GetWindowTextW(control, value, static_cast<int>(std::size(value)));
            return std::wstring(value);
        };
        check(SendDlgItemMessageW(g_page, kLanguage, CB_GETCURSEL, 0, 0) == 0 &&
              caption(GetDlgItem(g_page,kFilters))==L"Filters" &&
              caption(GetDlgItem(g_page,kAutoLive))==L"Live strategy" &&
              caption(GetDlgItem(g_filters,kAddStrategy))==L"New preset" &&
              caption(GetDlgItem(g_filters,kStrategies))==L"Preset 1" &&
              caption(GetDlgItem(g_filters, kApply)) == L"Apply filters", "default is English");
        check((GetWindowLongPtrW(GetDlgItem(g_filters, kSymbol), GWL_STYLE) & ES_READONLY) != 0,
              "symbol filter is read-only on the main page");
        if (!SetTimer(window, 10, 10, enter_symbol_filter)) return 1;
        click(kEditSymbols);
        KillTimer(window, 10);
        check(g_symbol_filter_draft == "UNSAVED\nABC.NQ", "editor accepts multiple lines and converts to uppercase");
        SendDlgItemMessageW(g_filters, kSide, CB_SETCURSEL, 2, 0);
        toggle_market(kMarketNyse);
        toggle_market(kMarketUnknown);
        set_language(1);
        refresh();
        check(panel_language::translate("ERROR: Minimum exceeds maximum for AucPx; previous filters retained.")==
              L"\u9519\u8bef\uff1a\u4e0b\u9650\u4e0d\u80fd\u5927\u4e8e\u4e0a\u9650\uff1a\u7ade\u4ef7\u4ef7\uff08\u5df2\u4fdd\u7559\u539f\u7b5b\u9009\u6761\u4ef6\uff09","localized filter validation and field name");
        check(caption(GetDlgItem(g_page,kFilters))==L"\u7b5b\u9009" &&
              !GetDlgItem(g_page,148) &&
              caption(GetDlgItem(g_page,kRefreshData))==L"\u5237\u65b0\u6570\u636e" &&
              caption(GetDlgItem(g_page,kAutoLive))==L"\u5b9e\u76d8\u7b56\u7565" &&
              caption(GetDlgItem(g_filters,kStrategies))==L"\u65b9\u6848 1" &&
              caption(GetDlgItem(g_filters,kAddStrategy))==L"\u65b0\u589e\u65b9\u6848",
              "Chinese filter and live labels survive a status refresh");
        click(kApply);
        wchar_t heading[32]{};
        LVCOLUMNW column{};
        column.mask = LVCF_TEXT;
        column.pszText = heading;
        column.cchTextMax = static_cast<int>(std::size(heading));
        SendMessageW(g_list, LVM_GETCOLUMNW, 0, reinterpret_cast<LPARAM>(&column));
        check(caption(GetDlgItem(g_filters, kApply)) == L"\u5e94\u7528\u7b5b\u9009" &&
              std::wstring_view(heading) == L"\u4ee3\u7801" &&
              caption(g_status).find(L"\u5df2\u5e94\u7528\u7b5b\u9009") == 0,
              "Chinese updates controls, status and result heading with Unicode text");
        check(text_of(kSymbol) == "UNSAVED, ABC.NQ" && SendDlgItemMessageW(g_filters, kSide, CB_GETCURSEL, 0, 0) == 2 &&
              g_filter.market == "NASDAQ+UNKNOWN" && caption(GetDlgItem(g_filters,kMarketUnknown)) == L"\u672a\u77e5",
              "language change does not modify filter input, side or market selection");
        set_language(0);
        refresh();
        check(caption(GetDlgItem(g_page,kFilters))==L"Filters" &&
              caption(GetDlgItem(g_page,kAutoLive))==L"Live strategy" &&
              !GetDlgItem(g_page,148) &&
              caption(GetDlgItem(g_filters,kStrategies))==L"Preset 1","restore English preset and navigation");
        check(caption(GetDlgItem(g_filters, kApply)) == L"Apply filters" && text_of(kSymbol) == "UNSAVED, ABC.NQ" &&
              market_selection() == "NASDAQ+UNKNOWN" && caption(GetDlgItem(g_filters,kMarketUnknown)) == L"UNKNOWN",
              "switching back restores English without resetting edits");
        SendDlgItemMessageW(g_filters, kSide, CB_SETCURSEL, 0, 0);
        SetWindowTextW(field_window(kShares), L"37");
        SetWindowTextW(field_window(kOpenCap), L"2");
        SetWindowTextW(field_window(kAbsolute), L"0.05");
        g_strategies[g_strategy].route = 2;
        click(kSaveSettings);
        std::wstring path;
        preview_config::Config saved;
        check(settings_path(path, error) && preview_config::load(path, saved, error) == preview_config::LoadResult::loaded &&
              saved.opening_cap == 2 && saved.strategies[0].shares == "37" &&
              saved.strategies[0].filter.symbol == "UNSAVED\nABC.NQ" &&
              saved.strategies[0].filter.market == "NASDAQ+UNKNOWN" &&
              saved.strategies[0].absolute == "0.05" && saved.strategies[0].route == 2,
              "live panel saves executable order parameters without a simulated route selector");
        toggle_market(kMarket);
        toggle_market(kMarketUnknown);
        size_t preset = 0;
        check(g_auto_live.main_market(preset).empty() && !save_settings(error) && error == kMissingMarket,
              "zero checks cannot select a route or overwrite saved markets");
        restore_settings();
        check(market_selection() == "NASDAQ+UNKNOWN" && g_filter.market == "NASDAQ+UNKNOWN",
              "restored settings recover multiple markets including UNKNOWN");
        toggle_market(kMarketUnknown);
        toggle_market(kMarketAmex);
        click(kSaveSettings);
        toggle_market(kMarketAmex);
        restore_settings();
        check(market_selection() == "NASDAQ+AMEX" && g_filter.market == "NASDAQ+AMEX" &&
              g_auto_live.main_market(preset) == "NASDAQ+AMEX", "AMEX survives save and reload");
        toggle_market(kMarketAmex);
        toggle_market(kMarketNyse);
        if (!SetTimer(window, 11, 10, enter_symbol_filter)) return 1;
        click(kEditSymbols);
        KillTimer(window, 11);
        check(g_symbol_filter_draft.empty() && text_of(kSymbol).empty(), "clearing the editor removes the symbol filter");
        click(kSaveSettings);
        // SSH desktop work areas can clamp the initial top-level height.
        // Exercise the full-height case explicitly, then the short viewport below.
        if (!SetWindowPos(window, nullptr, 0, 0, 1280, 980,
                SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE)) return 1;
        const HWND pane = g_auto_live.window;
        check(preview_config::load(path, saved, error) == preview_config::LoadResult::loaded &&
              saved.strategies[0].filter.market == "NASDAQ+NYSE", "save explicit dual-market selection");
        click(kFilters);
        toggle_market(kMarketNyse);
        click(kApply);
        click(kAutoLive);
        check(g_auto_live.route_market == "NASDAQ" && g_auto_live.route_preset == g_strategy,
              "DAY route follows the main NASDAQ filter on first show");
        RECT bounds{}, client{};
        GetWindowRect(pane, &bounds);
        MapWindowPoints(nullptr, window, reinterpret_cast<POINT*>(&bounds), 2);
        GetClientRect(window, &client);
        std::printf("panel y=%ld..%ld client=%ld scroll=%d\n",bounds.top,bounds.bottom,client.bottom,g_scroll_y);
        check(pane && GetParent(pane) == g_page && GetAncestor(pane, GA_ROOT) == window &&
              g_view==View::execution && !shown(kList) && (GetWindowLongPtrW(pane,GWL_STYLE)&WS_VISIBLE) &&
              bounds.top>=0 && bounds.bottom<=client.bottom && !g_auto_live.worker.joinable(),
              "Live strategy reveals the embedded pane without arming");
        for (const auto id : {auto_live_panel::kOpenMoo,auto_live_panel::kOpenLoo,auto_live_panel::kCloseMoc,
                              auto_live_panel::kCloseLoc,auto_live_panel::kNyMoo,auto_live_panel::kNyLoo,
                              auto_live_panel::kNyMoc,auto_live_panel::kNyLoc,auto_live_panel::kAmMoo,
                              auto_live_panel::kAmLoo,auto_live_panel::kAmMoc,auto_live_panel::kAmLoc}) {
            check(IsDlgButtonChecked(pane,id)==BST_UNCHECKED &&
                  (GetWindowLongPtrW(GetDlgItem(pane,id),GWL_STYLE)&BS_TYPEMASK)==BS_AUTOCHECKBOX,
                  "each market starts with all auction exits off");
        }
        for (const auto id : {auto_live_panel::kFillUsd,auto_live_panel::kFillShares,auto_live_panel::kFillSymbols,
                              auto_live_panel::kOpenMoo,auto_live_panel::kOpenLoo,auto_live_panel::kCloseMoc,
                              auto_live_panel::kCloseLoc}) {
            const auto field = GetDlgItem(pane,id);
            const auto rect = rect_for(field);
            check(field && (GetWindowLongPtrW(field,GWL_STYLE)&WS_VISIBLE) && rect.bottom <= rect_for(pane).bottom &&
                  rect.right <= rect_for(pane).right, "fill caps and auction choices fit the live pane");
        }
        show_strategies();
        check(g_scroll_y==0 && g_auto_live.window==pane && filter_open() && shown(kList) &&
            !(GetWindowLongPtrW(pane,GWL_STYLE)&WS_VISIBLE),"return preserves the hidden execution pane");
        toggle_market(kMarket);
        toggle_market(kMarketNyse);
        click(kApply);
        click(kAutoLive);
        check(g_auto_live.route_market == "NYSE" && !g_auto_live.worker.joinable(),
              "DAY route follows the main NYSE filter without arming");
        show_strategies();
        toggle_market(kMarket);
        click(kApply);
        click(kAutoLive);
        check(g_auto_live.route_market == "NASDAQ+NYSE" && !g_auto_live.worker.joinable(),
              "DAY route sees both checked markets without arming");
        show_strategies();
        toggle_market(kMarketAmex);
        click(kApply);
        click(kAutoLive);
        check(g_auto_live.route_market == "NASDAQ+NYSE+AMEX" &&
              IsWindowEnabled(GetDlgItem(pane,auto_live_panel::kNasdaqRoute)) &&
              IsWindowEnabled(GetDlgItem(pane,auto_live_panel::kNyseRoute)) &&
              IsWindowEnabled(GetDlgItem(pane,auto_live_panel::kAmexRoute)) && !g_auto_live.worker.joinable(),
              "all selected listing markets expose their own DAY routes");
        show_strategies();
        toggle_market(kMarketAmex);
        click(kApply);
        SetWindowPos(window,nullptr,0,0,1280,525,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
        SendMessageW(window, WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-WHEEL_DELTA / 2)), 0);
        check(g_scroll_y == 40, "a partial wheel detent scrolls proportionally");
        show_strategies();
        check(g_scroll_y == 0, "partial scrolling can return to the top");

        // Track the execution page in a short viewport. Hidden controls must not drift.
        click(kAutoLive);
        scroll_to(0);
        const HWND nested = field_window(kShares);
        unsigned page_moves = 0, control_moves = 0;
        check(SetWindowSubclass(g_page, count_scroll_layout, 24, reinterpret_cast<DWORD_PTR>(&page_moves)) &&
              SetWindowSubclass(g_list, count_scroll_layout, 24, reinterpret_cast<DWORD_PTR>(&control_moves)) &&
              SetWindowSubclass(pane, count_scroll_layout, 24, reinterpret_cast<DWORD_PTR>(&control_moves)),
              "install move counters on the page and representative child controls");
        const auto before_filter = location(kSymbol);
        const auto before_list = location(kList);
        RECT before_pane{}, before_nested{};
        GetWindowRect(pane, &before_pane);
        GetWindowRect(nested, &before_nested);
        const auto aligned = [&](int offset) {
            RECT pane_rect{}, nested_rect{};
            GetWindowRect(pane, &pane_rect);
            GetWindowRect(nested, &nested_rect);
            return location(kSymbol).top == before_filter.top &&
                   location(kList).top == before_list.top - offset &&
                   pane_rect.top == before_pane.top - offset &&
                   nested_rect.top == before_nested.top - offset;
        };
        const auto thumb = [&](WORD action, WORD position) {
            SendMessageW(window, WM_VSCROLL, MAKEWPARAM(action, position), 0);
        };
        g_in_scrollbar_loop = true;
        for (WORD position = 0; position <= 133; position += 1) thumb(SB_THUMBTRACK, position);
        check(g_thumb_position == 133 && g_drag_image.dc() && g_scroll_y == 0 &&
              aligned(0) && !page_moves && !control_moves,
              "thumb motion presents a composed image without moving individual controls");
        PaintSurface frame;
        HDC target = GetDC(window);
        const bool allocated = frame.create(target, 80, 60);
        ReleaseDC(window, target);
        if (allocated) {
            DRAWITEMSTRUCT item{};
            item.hwndItem = g_drag_view;
            item.hDC = frame.dc();
            item.rcItem = {0, 0, 80, 60};
            SendMessageW(window, WM_DRAWITEM, 0, reinterpret_cast<LPARAM>(&item));
        }
        // Sample the live marker and the clear gutter before the heading.
        // x=55 is now inside the heading, so its pixels depend on font and language.
        check(allocated && GetPixel(frame.dc(), 38, kAutoLiveY + 34 - 133) == kDangerText &&
              GetPixel(frame.dc(), 47, 5) == kCard &&
              GetPixel(frame.dc(), 38, kAutoLiveY + 48 - 133) == kCard,
              "the held thumb paints the offscreen pane at the tracked offset, not the old page");
        g_dirty.store(true);
        SendMessageW(window, WM_TIMER, kRefreshTimer, 0);
        check(g_dirty.load(), "dragging leaves pending market data for the next regular refresh");
        thumb(SB_THUMBPOSITION, 340);
        thumb(SB_ENDSCROLL, 0);
        check(g_scroll_y == 0 && !page_moves && !control_moves,
              "the real controls stay put until the native loop exits");
        g_in_scrollbar_loop = false;
        finish_thumb();
        check(!g_thumb_position && g_scroll_y == 340 && GetScrollPos(window, SB_VERT) == 340 && aligned(340) &&
              !g_drag_image.dc() && page_moves == 1 && control_moves == 0,
              "releasing the thumb commits the exact final offset without moving child controls");
        RemoveWindowSubclass(g_page, count_scroll_layout, 24);
        RemoveWindowSubclass(g_list, count_scroll_layout, 24);
        RemoveWindowSubclass(pane, count_scroll_layout, 24);
        SendMessageW(window, WM_TIMER, kRefreshTimer, 0);
        check(!g_dirty.load(), "regular display refresh resumes after releasing the thumb");
        thumb(SB_THUMBTRACK, 245);
        SendMessageW(window, WM_CANCELMODE, 0, 0);
        thumb(SB_ENDSCROLL, 0);
        check(!g_thumb_position && g_scroll_y == 340 && aligned(340),
              "a cancelled drag discards its pending offset");
        thumb(SB_THUMBTRACK, 245);
        thumb(SB_ENDSCROLL, 0);
        check(!g_thumb_position && g_scroll_y == 245 && aligned(245),
              "end-scroll commits the last tracked position when there is no separate final position");
        SendMessageW(window, WM_VSCROLL, MAKEWPARAM(SB_BOTTOM, 0), 0);
        SetWindowPos(window, nullptr, 0, 0, 1280, 980, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        check(g_scroll_y == g_scroll_limit && aligned(g_scroll_limit),
              "resizing at the bottom clamps the viewport without child drift");
        SendMessageW(window, WM_VSCROLL, MAKEWPARAM(SB_TOP, 0), 0);
        check(g_scroll_y == 0 && aligned(0) && !g_auto_live.worker.joinable(),
              "scrolling back restores the original layout without arming");
        click(kFilters);
        const HWND next_tab = GetNextDlgTabItem(g_filters, GetDlgItem(g_filters, kStrategies), FALSE);
        check(next_tab && IsChild(g_filters, next_tab), "keyboard tab navigation stays in the editor");
        SendMessageW(g_filters,WM_CLOSE,0,0);
        click(kBoard);
    }
#else
    click(kPaperView);
    check(shown(kPaperOpen) && shown(kSimOpen) && !shown(kList) && !shown(kApply),"paper workspace");
    click(kBoard);
    check(!shown(kPaperOpen) && !shown(kSimOpen) && shown(kList),"board restored after ledger");
    if (!reopen) {
        click(kPaperOpen);
        check(!g_paper.initialized(), "GUI blocks non-demo input before creating a ledger");
    } else {
        const auto state = g_paper.snapshot();
        check(state.available && state.review_required && state.unresolved && state.records.size() == 7,
              "GUI startup reloads durable attempts and unknown/review guards");
        click(kDemo);
        click(kPaperOpen);
        check(g_paper.snapshot().revision == state.revision,
              "GUI paper button cannot bypass restart guard");
        std::string error, day;
        check(g_paper.resolve_as_rejected(trading_ledger::Session::opening, "UNKDEMO.NQ",
              state.revision, state.day, error), "resolve restored synthetic outcome through shared controller");
        check(trading_ledger::eastern_day(day, error) &&
              g_paper.review(g_paper.snapshot().revision, day, error), "review restored synthetic history");
        click(kPaperClose);
        check(g_paper.snapshot().records.size() == 7 && !g_paper.snapshot().unresolved,
              "GUI close cannot reuse the day's durable opening claims after recovery");
        refresh_paper();
        check(text_of(kPaperState).find("READY") != std::string::npos,
              "GUI paper status reflects current reviewed state");
    }
    if (!reopen) {
        {
            std::wstring file;
            std::string err;
            if(!exe_relative_path(L"board_fixture.txt",file,err)) return 1;
            const auto write_row=[&](const std::string& line) {
                HANDLE h=CreateFileW(file.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
                if(h==INVALID_HANDLE_VALUE) return false;
                DWORD n=0;
                const bool ok=WriteFile(h,line.data(),static_cast<DWORD>(line.size()),&n,nullptr) && n==line.size();
                CloseHandle(h);
                return ok;
            };
            check(write_row("Symbol=TEST.NQ,Side=B,Volume=700,Mmid=Q\n") &&
                  read_feed_file(file,false),"load isolated file for manual refresh");
            refresh();
            check(detail_row() && detail_row()->symbol=="TEST.NQ" && detail_row()->size==700 &&
                  g_visible.size()==1,"initial file snapshot");
            ListView_SetItemState(g_list,0,LVIS_SELECTED,LVIS_SELECTED);
            check(write_row("Symbol=TEST.NQ,Side=B,Volume=200,Mmid=Q\nSymbol=NEXT.NY,Side=S,Volume=400,Mmid=N\n"),
                  "prepare reordered file");
            click(kRefreshData);
            check(detail_row() && detail_row()->symbol=="TEST.NQ" && detail_index()==1 &&
                  detail_row()->size==200,"offline selection follows the symbol across reload");
            check(write_row("Symbol=NEXT.NY,Side=S,Volume=400,Mmid=N\n"),"replace test snapshot");
            click(kRefreshData);
            check(text_of(kRefreshData)=="File reloaded" && detail_row() && detail_row()->size==400 &&
                  detail_row()->symbol=="NEXT.NY" && !g_last_valid_tick.load() &&
                  g_visible_health.size()==1 && g_visible_health[0].state==feed_health::State::historical,
                  "refresh reads the changed file while preserving historical status");
            check(write_row("bad row\n"),"stage damaged test file");
            click(kRefreshData);
            check(text_of(kRefreshData)=="Reload failed" && !g_running && detail_row() && detail_row()->size==400 &&
                  g_visible.size()==1 && g_visible[0].symbol=="NEXT.NY","bad reread retains previous data");
            if(!DeleteFileW(file.c_str())) return 1;
        }
        click(kDemo);
        refresh();
        check(detail_row() && detail_row()==&g_visible.front() && g_largest_size==600000 &&
              detail_size(*detail_row())==L"+600,000" &&
              ListView_GetItemCount(g_list)>0,
              "first filtered symbol is the default detail");
        check(g_visible.size() == 7 && g_visible_health.size() == 7 &&
              g_visible_health[0].state == feed_health::State::synthetic,
              "GUI demo table shows synthetic per-symbol health");
        const auto demo_tick=g_last_valid_tick.load();
        const auto pane=GetDlgItem(g_page,kMix);
        // A hidden ancestor can suppress the Win32 update region even for direct invalidation.
        // Check synchronous selection dispatch as well as damage when supported by this window.
        bool notified=false;
        check(SetWindowSubclass(window,track_selection,47,reinterpret_cast<DWORD_PTR>(&notified))!=FALSE,
              "install selection observer");
        InvalidateRect(pane,nullptr,FALSE);
        const bool tracks_damage=GetUpdateRect(pane,nullptr,FALSE)!=FALSE;
        ValidateRect(pane,nullptr);
        ListView_SetItemState(g_list,3,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
        RemoveWindowSubclass(window,track_selection,47);
        check(notified,"synchronous list selection notification");
        check(!tracks_damage || GetUpdateRect(pane,nullptr,FALSE),"detail invalidated after selection");
        check(detail_row() && detail_row()->symbol=="MSFT.NQ","selected symbol appears before timer");
        check(detail_row() &&
              chart_number(compare_quote(detail_row()).delta,4,true)==L"+0.1300" &&
              chart_number(compare_quote(detail_row()).multiple,2,false)==L"1.43" &&
              detail_size(*detail_row())==L"\u2212157,000" && detail_quote(*detail_row(),3)==L"420.1500" &&
              detail_quote(*detail_row(),4)==L"420.0200" && detail_quote(*detail_row(),5)==L"110,000",
              "sell sign, auction price, continuous price and paired shares for the selected stock");
        ListView_SetItemState(g_list,6,LVIS_SELECTED,LVIS_SELECTED);
        check(detail_row() && detail_row()->symbol=="DEMO.NQ" && detail_size(*detail_row())==L"9,000" &&
              !compare_quote(detail_row()).percent && !compare_quote(detail_row()).multiple &&
              detail_quote(*detail_row(),3)==L"\u2014" && detail_quote(*detail_row(),5)==L"\u2014",
              "neutral and unavailable values clear previous quote fields");
        g_largest_size=0;
        g_dirty.store(false);
        click(kRefreshData);
        check(detail_row() && detail_row()->symbol=="DEMO.NQ" && g_largest_size==600000 &&
              g_last_valid_tick.load()==demo_tick && g_source=="DEMO" && !g_running &&
              text_of(kRefreshData)=="Recalculated","force refresh retains preview choice and timing");
        ListView_SetItemState(g_list,-1,0,LVIS_SELECTED|LVIS_FOCUSED);
        check(detail_row() && detail_row()==&g_visible.front(),"clearing selection returns to rank one");
        click(kPaperOpen);
        check(g_paper.snapshot().records.size() == 5,
              "GUI default cap counts the rejection as one of five attempts");
        const auto revision = g_paper.snapshot().revision;
        g_strategy = 1;
        click(kPaperOpen);
        check(g_paper.snapshot().revision == revision, "GUI repeated click cannot duplicate attempts");
        g_strategy = 0;
        g_source = "OFFLINE FILE";
        click(kPaperClose);
        check(g_paper.snapshot().revision == revision,
              "historical source cannot append attempts or clear existing paper state");
        g_source = "DEMO";
        SetDlgItemTextA(g_page, kOpenCap, "6");
        click(kPaperOpen);
        check(g_paper.snapshot().records.size()==6,"sixth attempt uses the increased demo cap");
        SetDlgItemTextA(g_page, kOpenCap, "7");
        click(kPaperUnknown);
        check(g_paper.snapshot().unresolved && g_paper.snapshot().records.size() == 7,
              "GUI synthetic unknown exercise blocks further runs");
    }

#endif
#ifdef IMBALANCE_LIVE_ENTRY
    if (!reopen) {
        g_source = "UDP LISTEN";
        g_running = true;
        g_filter = market::Filter{};
        g_filter.sort = market::Sort::size;
        g_filter.descending = true;
        g_filter.top_n = 2;
        const market::Row first{"AAA.NQ", "B", "Q", 200, 31.0, 10.0, {}};
        const market::Row other{"BBB.NY", "S", "N", 100, 25.0, {}, {}};
        {
            auto_live::FeedRows ordinary;
            ordinary.display=display_quote;
            const auto now=GetTickCount64();
            const auto stamp=auto_live::market_ms("09:29:05.000");
            auto packet=[&](std::string msg,int ms) {
                market::Row r;
                std::string why;
                if(auto_live::parse_wire(msg,r,why)) return false;
                return ordinary.ingest(std::move(r),now,nullptr,ms);
            };
            const std::string base="Message=IMBALANCE,Symbol=CHK.NQ,Mmid=Q,Side=B,Volume=120,AuctionPrice=101,MarketTime=";
            check(packet(base+"09:29:05.000",stamp+125),"shared parser live tick");
            refresh();
            check(detail_row() && detail_row()->auction==101 && !detail_row()->change &&
                g_visible_health.front().age_ms>=125 && text_of(kCount).find("09:29:05.125")!=std::string::npos,
                "show exchange and receipt time with transit age");
            check(!packet("Message=TRADE,Symbol=CHK.NQ,Mmid=Q,Side=S,Volume=1,MarketTime=09:29:05.000",stamp)
                && !packet("Symbol=CHK.NQ,Mmid=X,Side=B,Volume=2",stamp) &&
                !packet(std::string(8200,'A'),stamp) && !packet(base+"09:29:05.000,Message=TRADE",stamp),
                "unsupported wire messages do not overwrite imbalance");
            check(packet(base+"09:29:05.000",stamp+700) && ordinary.revision()==1,"identical replay ignored");
            check(packet("Symbol=CHK.NQ,Mmid=Q,Side=S,Volume=80,AuctionPrice=99,MarketTime=09:29:05.010",stamp+20),
                "new side accepted");
            refresh();
            check(detail_row() && detail_row()->change==-200,"signed side change since previous valid tick");
            check(packet(base+"09:29:00.100",stamp),"regression handled");
            refresh();
            check(!detail_row() && !g_auto_live.entry_auction,"regression quarantines old and new prices");
            check(packet(base+"09:29:06.000",stamp+899),"future tick handled");
            refresh();
            check(!detail_row(),"future quote cannot seed a draft");
            check(packet(base+"09:29:06.000",stamp+999),"minor receipt jitter handled");
            refresh();
            check(detail_row() && !detail_row()->change,"minor lead accepted without old comparison");
            check(packet(base+"09:29:06.001",stamp+1002),"new time accepted");
            refresh();
            check(detail_row() && detail_row()->change==0,"same size after recovery");
            auto_live::Plan rules;
            rules.filter=g_filter; rules.max_price_units=100*auto_live::kPriceScale;
            rules.fresh_top=true;
            g_auto_live.publish(rules,1,0);
            refresh();
            check(g_run && same_filter(g_filter,g_run->plan.filter) && health_cell(0,8)=="Price cap",
                "confirmed live limits appear on board");
            g_filter.top_n=3;
            rules.blacklist.insert("CHK.NQ");
            g_auto_live.publish(rules,1,0);
            refresh();
            check(g_run && !same_filter(g_filter,g_run->plan.filter) && health_cell(0,8)=="Blacklisted",
                "changed view cannot change signed-off rules");
            g_filter=rules.filter;
            clear_rows();
            rules.blacklist.clear();
            rules.filter.top_n=1;
            rules.fresh_top=false;
            rules.filter.market="NASDAQ";
            rules.catalog_templates=true;
            g_auto_live.publish(rules,1,0);
            const std::string high="Symbol=HIGH.NQ,Mmid=Q,Side=B,Volume=500,AuctionPrice=90,MarketTime=";
            check(packet(high+"09:29:05.000",stamp) && packet(high+"09:29:04.000",stamp) &&
                packet("Symbol=LOW.NQ,Mmid=Q,Side=B,Volume=100,AuctionPrice=10,MarketTime=09:29:05.000",stamp),
                "create quarantined leader and fresh runner-up");
            refresh();
            check(g_visible.size()==1 && g_visible.front().symbol=="LOW.NQ" && health_cell(0,8)=="Outside Top N",
                "fixed Top N does not promote past a hidden quarantined row");
            rules.fresh_top=true;
            g_auto_live.publish(rules,1,0);
            refresh();
            check(health_cell(0,8)=="Shortlisted","fresh Top N promotes the runner-up");
            auto contrary=g_visible.front();
            contrary.symbol="OTHER.NY";
            contrary.size=5000;
            rank_live_view({contrary,g_visible.front()},now);
            check(g_live_top.size()==1 && g_live_top.count("LOW.NQ") && screening(contrary)=="Filtered",
                "wrong listing cannot take a catalog slot on the live board");
            auto invalid=g_visible.at(0);
            invalid.auction=10.123456789;
            check(screening(invalid)=="Invalid limit","board rejects unrepresentable wire price");
            invalid.auction=10;
            rules.exit.kind="LOO";
            g_auto_live.publish(rules,1,0);
            refresh();
            invalid.continuous=10.123456789;
            std::string limit;
            check(screening(invalid)=="Exit price" && auto_live::exit_price(invalid,rules,limit) && limit.empty(),
                  "board and engine reject exit precision beyond eight decimals");
            invalid.continuous=10.12345678;
            check(screening(invalid)=="Shortlisted" && !auto_live::exit_price(invalid,rules,limit) &&
                  limit=="10.12345678", "board accepts exact eight-decimal limit");
            auto combined = rules;
            combined.exit = {};
            combined.filter.market = "NASDAQ+AMEX";
            auto nq = rules;
            nq.opening = true;
            nq.window = {9*3600+25*60,9*3600+30*60};
            nq.exit.kind = "MOO";
            nq.exit.cutoff = nq.window.end_second;
            nq.later.kind = "LOO";
            nq.later.cutoff = nq.window.end_second;
            auto am = nq;
            am.filter.market = "AMEX";
            am.later = {};
            combined.venues = {nq,am};
            g_auto_live.publish(combined,1,0);
            refresh();
            auto old_quote = invalid;
            old_quote.market_time = "09:27:59.999";
            old_quote.continuous.reset();
            const int change = 9*3600+28*60;
            check(screening(old_quote,change-1)=="Shortlisted" && screening(old_quote,change)=="Exit price" &&
                  screening(old_quote,nq.entry_end())=="Entry closed" && screening(old_quote,-1)=="Check ET",
                  "live board uses current ET across the NQ switch even without a quote update");
            old_quote.symbol = "AAA.AM";
            old_quote.mmid = "A";
            g_live_top.insert(old_quote.symbol);
            check(screening(old_quote,change)=="Shortlisted", "AMEX keeps its independent market exit at NQ cutoff");
            rules.exit.kind.clear();
            g_auto_live.publish(rules,1,0);
            refresh();
            invalid.symbol="VERYLONGTICKERNAME.NQ";
            g_live_top.insert(invalid.symbol);
            check(screening(invalid)=="Invalid symbol","board enforces ticket symbol length");
            check(packet(high+"09:29:05.001",stamp+1),"new quote releases quarantine");
            refresh();
            check(g_rank_quarantined.empty() && g_visible.size()==2 && health_cell(0,8)=="Shortlisted",
                "recovered symbol has only one ranking slot");
            {
                const auto original_filter=g_filter;
                auto priced=rules;
                priced.budget_top=true;
                priced.board_remaining_units=10*priced.settings.shares*auto_live::kPriceScale;
                g_filter=priced.filter;
                g_auto_live.publish(priced,1,0);
                refresh();
                check(g_visible.size()==1 && g_visible.front().symbol=="LOW.NQ" && health_cell(0,8)=="Shortlisted",
                    "aligned board includes budget-qualified runner-up rather than original top one");
                --priced.board_remaining_units;
                g_auto_live.publish(priced,1,0);
                refresh();
                check(g_visible.empty() && g_live_top.empty(),"board follows reduced order budget without new packet");
                g_filter=original_filter;
                refresh(true);
                check(g_visible.size()==2 && health_cell(0,8)=="Order budget","different board filter retains price diagnostics");
                g_auto_live.publish(rules,1,0);
                refresh();
            }
            clear_rows();
            check(packet(high+"09:29:05.002",stamp+4902) &&
                packet("Symbol=NEW.NQ,Mmid=Q,Side=B,Volume=50,AuctionPrice=20,MarketTime=09:29:09.902",stamp+4902) &&
                packet("Symbol=HIGH.NQ,Mmid=Q,Side=B,Volume=510,AuctionPrice=90,MarketTime=09:29:05.002",stamp+4952),
                "older same-time correction after a fresh symbol");
            check(g_last_valid_tick.load()==now && g_health.observe(feed_health::Source::udp,"HIGH.NQ",now,true).age_ms==4900,
                "global update cannot regress and a corrected row cannot renew its age");
            clear_rows();
            BoardFeed board;
            const auto receive = [&](const std::string& day, const std::string& time) {
                market::Row r;
                std::string why;
                return board.begin_day(day) && !auto_live::parse_wire(high+time,r,why) &&
                    board.rows->ingest(std::move(r),now,nullptr,auto_live::market_ms(time));
            };
            check(receive("2026-12-11","15:59:59.000") && receive("2026-12-11","09:29:05.000") &&
                  g_rows.empty() && !g_quarantined.empty(), "same-day regression stays quarantined");
            check(receive("2026-12-14","09:29:05.000") && g_rows.count("HIGH.NQ")==1 &&
                  g_quarantined.empty() && !g_rows.at("HIGH.NQ").change && !board.begin_day("2026-12-11"),
                  "verified new ET day resets board; date reversal refused");
            std::atomic_store(&g_published,std::shared_ptr<const AppliedRun>{});
            clear_rows(); refresh();
        }
        {
            market::Row missing, unknown, other_exchange, explicit_venue;
            std::string error;
            check(market::parse("Symbol=CCC.NQ,Side=B,Volume=300", missing, error) &&
                  market::parse("Symbol=DDD.RT.NY,Side=S,Volume=400,Mmid=UNKNOWN", unknown, error) &&
                  market::parse("Symbol=EEE.AM,Side=S,Volume=500", other_exchange, error) &&
                  market::parse("Symbol=FFF.NQ,Side=S,Volume=600,Mmid=N", explicit_venue, error),
                  "prepare feed records with missing, unknown and explicit auction venues");
            for (const auto& row : {missing, unknown, other_exchange, explicit_venue})
                check(put_row(row), "pass a market-listing fixture through real row ingestion");
            refresh();
            check(g_visible.size() == 2 && g_visible[0].symbol == "FFF.NQ" &&
                  cell(g_visible[0], 6) == "NYSE" && g_visible[1].symbol == "DDD.RT.NY" &&
                  cell(g_visible[1], 6) == "NY (listing)",
                  "Q/N view shows inferred listings and preserves an explicit contrary auction venue");
            check(detail_row() && detail_row()->symbol=="FFF.NQ" && detail_size(*detail_row())==L"\u2212600",
                  "Top N shows only first ranked quote");
            g_filter.market = "NASDAQ";
            g_dirty = true;
            refresh();
            check(g_visible.size() == 1 && g_visible[0].symbol == "CCC.NQ" &&
                  g_visible[0].mmid.empty() && cell(g_visible[0], 6) == "NQ (listing)" &&
                  !market::matches(g_visible[0], g_filter),
                  "NASDAQ view labels suffix evidence without changing strict auction eligibility");
            ListView_SetItemState(g_list, 0, LVIS_SELECTED, LVIS_SELECTED);
            refresh();
            check(g_auto_live.exit_symbol.empty(), "an inferred listing alone cannot create an exit reference");
            g_filter.side = "S";
            g_dirty = true;
            refresh();
            check(g_visible.empty() && g_empty_message=="No rows match the current filters.",
                  "inferred rows respect other filters and a filtered-out feed shows the correct message");
            auto fallback_filter = market::Filter{};
            fallback_filter.sort = market::Sort::market;
            fallback_filter.descending = false;
            const auto sorted = rank_display_rows(snapshot_rows(), fallback_filter);
            check(sorted.size() == 3 && sorted[0].symbol == "CCC.NQ" && sorted[1].symbol == "DDD.RT.NY" &&
                  sorted[2].symbol == "FFF.NQ", "market sort groups listing and confirmed markets consistently");
            fallback_filter.market = "NASDAQ+NYSE";
            const auto both = rank_display_rows(snapshot_rows(), fallback_filter);
            check(both.size() == 3 && both[0].symbol == "CCC.NQ" && both[1].symbol == "DDD.RT.NY" &&
                  both[2].symbol == "FFF.NQ" && !market::matches(missing, fallback_filter),
                  "explicit dual-market view preserves listing hints for display only");
            fallback_filter.market = "AMEX";
            const auto am = rank_display_rows(snapshot_rows(),fallback_filter);
            check(am.size()==1 && am.front().symbol=="EEE.AM" && cell(am.front(),6)=="AM (listing)" &&
                  !market::matches(am.front(),fallback_filter), "AM listing hint never grants auction eligibility");
            fallback_filter.market = "NYSE+UNKNOWN";
            check(rank_display_rows(snapshot_rows(), fallback_filter).size() == 4,
                  "overlapping inferred and unknown venues do not duplicate rows");
            fallback_filter.market = "UNKNOWN";
            const auto unresolved = rank_display_rows(snapshot_rows(), fallback_filter);
            check(unresolved.size() == 3 && !market::matches(other_exchange, market::Filter{}),
                  "unknown view still includes inferred rows and unsupported suffixes remain unknown");
            g_filter.market.clear();
            g_filter.side.clear();
            clear_rows();
        }
        check(put_row(first) && put_row(other), "prepare the isolated arrivals without sockets");
        refresh();
        check(detail_row() && detail_row()->symbol=="AAA.NQ" &&
              ListView_GetNextItem(g_list, -1, LVNI_SELECTED) == -1 &&
              g_auto_live.exit_symbol == "AAA.NQ" && g_auto_live.exit_cntpx == 10.0,
              "live feed seeds the exit preview without selecting a market row");
        const auto snapshot = snapshot_rows();
        for (const auto sort : {market::Sort::symbol, market::Sort::side, market::Sort::size,
                               market::Sort::auction, market::Sort::continuous, market::Sort::paired,
                               market::Sort::market}) {
            for (const bool descending : {false, true}) {
                auto filter = g_filter;
                filter.sort = sort;
                filter.descending = descending;
                filter.top_n = 1;
                const auto display = rank_display_rows(snapshot, filter);
                const auto expected = market::select(snapshot, filter);
                check(display.size() == 1 && expected.size() == 1 && display[0].symbol == expected[0].symbol,
                      "display Top N preserves ordering and missing fields");
            }
        }
        auto leader=other;
        leader.size=350;
        check(put_row(leader),"change first rank");
        refresh();
        check(detail_row() && detail_row()->symbol=="BBB.NY" && detail_row()->size==350 &&
              ListView_GetNextItem(g_list,-1,LVNI_SELECTED)==-1,"default follows rank without seeding a draft");
        check(put_row(other),"restore initial ranking");
        refresh();
        ListView_SetItemState(g_list, 0, LVIS_SELECTED, LVIS_SELECTED);
        check(g_auto_live.exit_symbol == "AAA.NQ" && g_auto_live.exit_cntpx == 10.0,
              "selecting the quote passes CntPx, not AucPx, to the embedded pane");
        auto reordered = other;
        reordered.size = 300;
        auto updated = first;
        updated.continuous = 11.0;
        check(put_row(reordered) && put_row(updated), "refresh CntPx and reorder the virtual list");
        const auto tick=g_last_valid_tick.load();
        const auto generation=g_generation.load();
        click(kRefreshData);
        check(g_running && g_generation.load()==generation && g_last_valid_tick.load()==tick &&
              ListView_GetNextItem(g_list,-1,LVNI_SELECTED)==1 && g_visible.size()==2 &&
              detail_row()==&g_visible[1] && detail_row()->symbol=="AAA.NQ" &&
              compare_quote(detail_row()).delta==20.0 && !compare_quote(detail_row()).multiple &&
              detail_quote(*detail_row(),4)==L"11.0000" && detail_size(*detail_row())==L"+200",
              "manual refresh consumes new data without restarting, retiming or changing selected symbol");
        check(g_auto_live.exit_symbol == "AAA.NQ" && g_auto_live.exit_cntpx == 11.0,
              "quote refresh follows the selected symbol through ranking changes");
        g_health.accept("AAA.NQ", GetTickCount64() - feed_health::Tracker::kRecentMs - 1);
        click(kRefreshData);
        check(g_auto_live.exit_symbol.empty() && !g_auto_live.exit_cntpx,
              "stale selection cannot supply an exit reference or fall back to another symbol");
        check(g_visible_health[1].state == feed_health::State::stale &&
              text_of(kCount).find("Stale/stopped/unknown: 1") != std::string::npos,
              "unchanged market rows still advance their age and stale count");
        g_filter.symbol = "BBB.NY";
        g_dirty = true;
        refresh();
        check(detail_row() && detail_row()->symbol=="BBB.NY" && detail_index()==0 &&
              ListView_GetNextItem(g_list,-1,LVNI_SELECTED)==-1,"removed detail safely falls back to first");
        check(g_auto_live.exit_symbol.empty() && !g_auto_live.exit_cntpx, "removed selection clears the exit reference");
        ListView_SetItemState(g_list, 0, LVIS_SELECTED, LVIS_SELECTED);
        check(g_auto_live.exit_symbol == "BBB.NY" && !g_auto_live.exit_cntpx,
              "a missing CntPx does not fall back to AucPx");
        g_running = false;
        click(kRefreshData);
        check(text_of(kRefreshData)=="Feed stopped" && !g_running && g_last_valid_tick.load()==tick,
              "stopped feed stays stopped during manual refresh");
        check(!g_auto_live.exit_cntpx, "stopped data cannot seed exit preview");
        g_running = true;
        g_auto_live.startup_notice("Blocked before handoff");
        wchar_t notice[64]{};
        GetWindowTextW(g_status,notice,static_cast<int>(std::size(notice)));
        check(g_running && std::wstring_view(notice)==L"Blocked before handoff" && detail_row() &&
              detail_row()->symbol=="BBB.NY" && !g_worker.joinable(), "startup blocker preserves independent board and selection");
        g_running = false;
        g_auto_live.switch_feed(true);
        check(GetMenu(window) && GetMenuItemID(GetMenu(window),0) == kStopRun, "stop menu pinned");
        g_auto_live.display(first, GetTickCount64(), true);
        g_filter = market::Filter{};
        click(kRefreshData);
        check(GetMenu(window) && g_running && GetMenuItemID(GetMenu(window),0)==kStopRun,
              "manual refresh leaves shared execution feed and Stop action intact");
        check(g_visible.size()==1 && g_visible.front().symbol=="AAA.NQ" &&
              g_auto_live.exit_cntpx==10.0, "engine quote reaches shared table");
        check(detail_row() && detail_row()->symbol==first.symbol && g_largest_size==first.size,
              "detail follows shared quote");
        g_auto_live.display(first, GetTickCount64(), false);
        refresh();
        check(g_visible.empty() && !g_auto_live.exit_cntpx, "engine quarantine clears shared table");
        check(g_largest_size==0 && !detail_row(),"quarantine clears the symbol card");
        g_auto_live.switch_feed(false);
        check(!GetMenu(window) && !g_running, "stop menu removed after run");
    }
#endif
    check(g_running.load() == false && !g_worker.joinable(), "workflow never starts a feed worker");
#ifdef IMBALANCE_LIVE_ENTRY
    // Drive only this child process's owned modal, never the desktop or a real Live window.
    enum : UINT_PTR { escape=20, enter=21, accept=22 };
    const auto try_close = [window](UINT_PTR timer) {
        static bool prompted;
        prompted = false;
        if (!IsWindow(window) || !SetTimer(window, timer, 20, [](HWND host, UINT, UINT_PTR id, DWORD) {
            const auto dialog = GetLastActivePopup(host);
            if (dialog == host || !IsWindowVisible(dialog) || GetWindow(dialog, GW_OWNER) != host ||
                GetWindowThreadProcessId(dialog, nullptr) != GetCurrentThreadId() || IsWindowEnabled(host)) return;
            KillTimer(host, id);
            prompted = true;
            if (id == accept && GetDlgItem(dialog,IDOK)) SendDlgItemMessageW(dialog,IDOK,BM_CLICK,0,0);
            else if (id == accept) SendMessageW(dialog, TDM_CLICK_BUTTON, IDOK, 0);
            else PostMessageW(dialog, WM_KEYDOWN, id == escape ? VK_ESCAPE : VK_RETURN, 1);
        })) return false;
        if (timer == escape) SendMessageW(window, WM_SYSCOMMAND, SC_CLOSE, 0);
        else SendMessageW(window, WM_CLOSE, 0, 0);
        if (IsWindow(window)) KillTimer(window, timer);
        return prompted;
    };
    const auto before_close = g_generation.load();
    check(try_close(escape) && IsWindow(window) && IsWindowEnabled(window) &&
          g_generation.load() == before_close && !g_auto_live.closing,
          "Escape cancels system close without stopping the board or leaving a pending exit");
    // Exercise a slow board drain with no sockets. Waiting synchronously on
    // the UI thread would stall until the fixture's deadline and fail.
    std::atomic_bool release_board{false};
    g_running = true;
    g_worker = std::thread([&] {
        const auto deadline = GetTickCount64() + 4000;
        while (!release_board && GetTickCount64() < deadline) Sleep(1);
    });
    check(try_close(enter) && IsWindow(window) && !IsIconic(window) && g_running &&
          g_worker.joinable() && !g_auto_live.closing && g_generation.load() == before_close,
          "Enter defaults to cancel, not minimize or exit");
    check(try_close(accept) && IsWindow(window) && g_worker.joinable() && !g_running && g_auto_live.closing,
          "authorized exit signals the board but keeps its host responsive");
    SendMessageW(window, WM_CLOSE, 0, 0);
    wchar_t title[200]{};
    GetWindowTextW(window, title, static_cast<int>(std::size(title)));
    check(IsWindow(window) && std::wstring_view(title).find(L"PID " + std::to_wstring(GetCurrentProcessId())) !=
          std::wstring_view::npos, "closing title identifies process through repeated close");
    release_board = true;
    const auto deadline = GetTickCount64() + 2000;
    while (IsWindow(window) && GetTickCount64() < deadline) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        Sleep(1);
    }
    check(!IsWindow(window) && !g_worker.joinable(), "board joined before the live parent exits");
    if (g_worker.joinable()) g_worker.join();
#else
    SendMessageA(window, WM_CLOSE, 0, 0);
#endif
    std::printf("%s\n", failures ? "GUI CHILD FAILED" : "GUI CHILD PASSED");
    return failures ? 1 : 0;
}

int main(int argc, char** argv) {
    wchar_t exe[32768] = {}, temp[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
    const DWORD temp_length = GetTempPathW(MAX_PATH, temp);
    if (!length || length >= std::size(exe) || !temp_length || temp_length >= MAX_PATH) return 1;
    const std::wstring temp_prefix = std::wstring(temp) + L"imbalance_preview_gui_";
    if (argc > 1) {
        const std::wstring module(exe, length);
        if (module.compare(0, temp_prefix.size(), temp_prefix) != 0) return 2;
        if (argc == 2 && std::strcmp(argv[1], "--first") == 0) {
            // CREATE_NO_WINDOW disconnects stdout. Keep the failing assertion
            // visible in the build log, even on a non-interactive desktop.
            FILE* report = nullptr;
            const auto log = std::filesystem::path(module).parent_path() / L"workflow-child.txt";
            if (_wfreopen_s(&report,log.c_str(),L"wx",stdout)) return 2;
            setvbuf(stdout,nullptr,_IONBF,0);
            return child_case(false);
        }
#ifndef IMBALANCE_LIVE_ENTRY
        if (argc == 2 && std::strcmp(argv[1], "--reopen") == 0) return child_case(true);
#endif
        return 2;
    }
    const std::wstring directory = temp_prefix +
        std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(GetTickCount64());
    if (!CreateDirectoryW(directory.c_str(), nullptr)) return 1;
    const auto child_exe = directory + L"\\test_preview_workflow.exe";
    if (!CopyFileW(exe, child_exe.c_str(), TRUE)) return 1;
#ifdef IMBALANCE_LIVE_ENTRY
    const wchar_t* phases[] = {L"--first"};
#else
    const wchar_t* phases[] = {L"--first", L"--reopen"};
#endif
    bool ok = true;
    for (const auto* phase : phases) {
        std::wstring command = L"\"" + child_exe + L"\" " + phase;
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(child_exe.c_str(), command.data(), nullptr, nullptr, FALSE,
                            CREATE_NO_WINDOW, nullptr, directory.c_str(), &startup, &process)) {
            ok = false;
            break;
        }
        constexpr DWORD child_timeout_ms = 15000;
        const DWORD wait = WaitForSingleObject(process.hProcess, child_timeout_ms);
        DWORD code = 1;
        if (wait == WAIT_OBJECT_0) GetExitCodeProcess(process.hProcess, &code);
        else {
            TerminateProcess(process.hProcess, 1);
            WaitForSingleObject(process.hProcess, 5000);
        }
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        if (std::wcscmp(phase,L"--first") == 0) {
            const auto file = directory + L"\\workflow-child.txt";
            std::ifstream report{std::filesystem::path(file)};
            std::string line;
            while (std::getline(report,line)) std::printf("%s\n",line.c_str());
            report.close();
            if (!DeleteFileW(file.c_str())) ok = false;
        }
        if (code != 0) {
            std::printf("FAIL: workflow %ls child code %lu, wait %lu\n",phase,code,wait);
            ok = false;
            break;
        }
    }
    // A completed test process can leave its image mapped briefly. Only
    // retry removal of our temporary executables, never a launch or assertion.
    const auto remove_test_image = [](const std::wstring& path) {
        for (int attempt = 0; !DeleteFileW(path.c_str()); ++attempt) {
            const DWORD error = GetLastError();
            if (attempt >= 100 || (error != ERROR_ACCESS_DENIED && error != ERROR_SHARING_VIOLATION)) {
                std::printf("FAIL: test image cleanup (Win32 %lu)\n", error);
                return false;
            }
            Sleep(10);
        }
        return true;
    };
#ifdef IMBALANCE_LIVE_ENTRY
    const auto settings = directory + L"\\preview_settings.ini";
    if (!DeleteFileW(settings.c_str())) ok = false;
    if (!remove_test_image(child_exe) || !RemoveDirectoryW(directory.c_str())) ok = false;
    std::printf("%s\n", ok ? "LIVE-ONLY WORKFLOW TESTS PASSED" : "LIVE-ONLY WORKFLOW TESTS FAILED");
#else
    const auto ledger = directory + L"\\paper_demo_ledger.txt";
    if (!DeleteFileW(ledger.c_str()) || !remove_test_image(child_exe) || !RemoveDirectoryW(directory.c_str())) ok = false;
    std::printf("%s\n", ok ? "PREVIEW WORKFLOW TESTS PASSED" : "PREVIEW WORKFLOW TESTS FAILED");
#endif
    return ok ? 0 : 1;
}
