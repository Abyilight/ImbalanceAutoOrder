// Hidden window for visual QA only. Never run a feed, arm, or touch a production account.
#define OFFLINE_UI_CAPTURE
#include "preview.cpp"

int main() {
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
    KillTimer(window,kRefreshTimer);
#ifdef IMBALANCE_LIVE_ENTRY
    KillTimer(window,kLocalPproTimer);
    const auto snapshot_filters=[](const wchar_t* name) {
        ui_theme::PaintSurface frame;
        const auto dc=GetDC(g_filters);
        const bool allocated=frame.create(dc,kFilterWidth,kFilterHeight);
        ReleaseDC(g_filters,dc);
        if (!allocated) return false;
        RedrawWindow(g_filters,nullptr,nullptr,RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
        if (!PrintWindow(g_filters,frame.dc(),PW_CLIENTONLY)) return false;
        Gdiplus::Bitmap image(kFilterWidth,kFilterHeight,PixelFormat24bppRGB);
        {
            Gdiplus::Graphics graphics(&image);
            auto target=graphics.GetHDC();
            BitBlt(target,0,0,kFilterWidth,kFilterHeight,frame.dc(),0,0,SRCCOPY);
            graphics.ReleaseHDC(target);
        }
        const CLSID png={0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0x00,0x00,0xf8,0x1e,0xf3,0x2e}};
        return image.Save(name,&png)==Gdiplus::Ok;
    };
    const auto save = [](const wchar_t* name) {
#else
    const auto save = [](const wchar_t* name) {
#endif
        refresh();
        begin_drag_view();
        if (!g_drag_image.dc()) return false;
        RECT rc{};
        GetClientRect(g_page,&rc);
        Gdiplus::Bitmap bitmap(rc.right,rc.bottom,PixelFormat24bppRGB);
        {
            Gdiplus::Graphics ctx(&bitmap);
            HDC target=ctx.GetHDC();
            BitBlt(target,0,0,rc.right,rc.bottom,g_drag_image.dc(),0,0,SRCCOPY);
            ctx.ReleaseHDC(target);
        }
        const CLSID png={0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0x00,0x00,0xf8,0x1e,0xf3,0x2e}};
        const auto result=bitmap.Save(name,&png);
        finish_thumb(false);
        return result==Gdiplus::Ok;
    };
#ifdef IMBALANCE_LIVE_ENTRY
    if (!save(L"Live-empty.png")) return 2;
    g_clock.preflight({clock_panel::State::offset,-458});
    SendDlgItemMessageW(g_page,kLanguage,CB_SETCURSEL,1,0);
    change_language();
    if (!save(L"Clock-fast-ZH.png")) return 2;
    SendDlgItemMessageW(g_page,kLanguage,CB_SETCURSEL,0,0);
    change_language();
    g_clock.preflight({clock_panel::State::in_range,12});
    update_clock_panel();
    g_source="PProAPI";
    g_running=true;
    BoardRx silent;
    silent.port=19112;
    publish_board_rx(silent);
    set_status("API setup returned HTTP 2xx. Waiting for UDP quotes.");
    if (!save(L"Waiting-UDP.png")) return 2;
    SendDlgItemMessageW(g_page,kLanguage,CB_SETCURSEL,1,0);
    change_language();
    if (!save(L"Waiting-UDP-ZH.png")) return 2;
    SendDlgItemMessageW(g_page,kLanguage,CB_SETCURSEL,0,0);
    change_language();
    clear_rows();
    static const char* rows[] = {
        "Symbol=REJDEMO.NQ,Side=B,Volume=600000,Mmid=Q,AuctionPrice=23.10,ContinuousPrice=23.02,PairedVolume=120000",
        "Symbol=AAPL.NQ,Side=B,Volume=196000,Mmid=Q,AuctionPrice=230.10,ContinuousPrice=230.02,PairedVolume=320000",
        "Symbol=MSFT.NQ,Side=S,Volume=157000,Mmid=Q,AuctionPrice=419.15,ContinuousPrice=420.02,PairedVolume=310000",
        "Symbol=NVDA.NQ,Side=B,Volume=530000,Mmid=Q,AuctionPrice=140.20,ContinuousPrice=140.10,PairedVolume=690000",
        "Symbol=IBM.NY,Side=S,Volume=125000,Mmid=N,AuctionPrice=220.55,ContinuousPrice=220.60,PairedVolume=45000",
        "Symbol=KO.NY,Side=B,Volume=80000,Mmid=N,AuctionPrice=60.33,ContinuousPrice=60.30,PairedVolume=125000",
        "Symbol=DEMO.NQ,Side=N,Volume=9000,Mmid=Q,ContinuousPrice=12.30"
    };
    for (const char* text : rows) {
        market::Row row;
        std::string error;
        if (!market::parse(text, row, error)) {
            set_status("ERROR: invalid demo record: " + error);
            return 3;
        }
        row.market_time="09:29:05.000";
        row.receipt_et_ms=auto_live::market_ms(row.market_time)+24;
        row.sequence=1;
        if (row.symbol=="REJDEMO.NQ") {
            auto before=row; before.size=525000; before.market_time="09:29:04.000";
            if (!put_row(before)) return 3;
        }
        if (!put_row(row)) {
            set_status("ERROR: demo row limit reached.");
            return 3;
        }
    }
    g_source="AUTO LIVE (shared)";
    g_running=true;
    set_status("Offline UI test   /   Synthetic rows only");
    const auto saved_filter=g_filter;
    g_filter.market="NASDAQ+NYSE+AMEX";
    BoardRx partial;
    partial.wire.arca=partial.wire.unknown_source=5698;
    partial.wire.plus_rejected=2;
    partial.counts.cadence.observe(34143000);
    partial.counts.cadence.observe(34146000);
    publish_board_rx(partial);
    if (!save(L"Partial-feed.png")) return 2;
    SendDlgItemMessageW(g_page,kLanguage,CB_SETCURSEL,1,0);
    change_language();
    if (!save(L"Partial-feed-ZH.png")) return 2;
    SendDlgItemMessageW(g_page,kLanguage,CB_SETCURSEL,0,0);
    change_language();
    g_filter=saved_filter;
    publish_board_rx({});
    auto_live::Plan synthetic;
    synthetic.filter=g_filter;
    synthetic.fresh_top=true;
    synthetic.max_price_units=300*auto_live::kPriceScale;
    synthetic.blacklist.insert("IBM.NY");
    publish_run(synthetic,1,0);
    if (!save(L"Live.png")) return 2;
    ListView_SetItemState(g_list,1,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
    if(!save(L"Positive.png")) return 2;
    ListView_SetItemState(g_list,3,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
    if(!save(L"Selected.png")) return 2;
    ListView_SetItemState(g_list,6,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
    if(!save(L"Neutral.png")) return 2;
    ListView_SetItemState(g_list,-1,0,LVIS_SELECTED|LVIS_FOCUSED);
    SendMessageW(g_page,WM_COMMAND,MAKEWPARAM(kExpand,BN_CLICKED),0);
    SendMessageW(g_page,WM_COMMAND,MAKEWPARAM(kRefreshData,BN_CLICKED),0);
    if (!save(L"Refreshed.png")) return 2;
    refresh_feedback(nullptr,false);
    if (!save(L"Expanded.png")) return 2;
    SendMessageW(g_page,WM_COMMAND,MAKEWPARAM(kExpand,BN_CLICKED),0);
    open_filters(2);
    if (!snapshot_filters(L"Filters-EN.png")) return 2;
    show_market_selection("NASDAQ+NYSE+AMEX");
    if (!snapshot_filters(L"AMEX-EN.png")) return 2;
    SendMessageW(g_filters,WM_COMMAND,MAKEWPARAM(kApply,BN_CLICKED),0);
    const auto fixture=g_auto_live.directory/(L"offline-presets-"+std::to_wstring(GetTickCount64()));
    if (!std::filesystem::create_directory(fixture)) return 3;
    auto& pane=g_auto_live;
    pane.directory=fixture;
    const auto presets_path=fixture/L"preview_settings.ini";
    preview_config::Config presets;
    presets.strategies.front().filter.market="NASDAQ+NYSE+AMEX";
    presets.strategies.push_back(presets.strategies.front());
    auto& alternate=presets.strategies.back();
    alternate.filter.market="NASDAQ";
    alternate.filter.side="S";
    alternate.filter.top_n=10;
    alternate.pct="0.25";
    alternate.shares="25";
    std::string issue;
    if (!preview_config::save(presets_path.wstring(),presets,issue)) return 3;
    SetDlgItemTextW(pane.window,100,presets_path.c_str());
    switch_view(View::execution);
    g_clock.preflight({clock_panel::State::offset,327});
    update_clock_panel();
    if (!save(L"Execution-EN.png")) return 2;
    g_clock.preflight({clock_panel::State::offset,-458});
    update_clock_panel();
    // Synthetic UI only. Never click review, route checks or connect.
    for (const wchar_t* name : {L"Open 1", L"Open 2", L"Close 1", L"Close 2"}) {
        const auto toggle = FindWindowExW(g_auto_live.window,nullptr,L"BUTTON",name);
        if (!toggle) return 3;
        SendMessageW(toggle,BM_CLICK,0,0);
    }
    const auto choose_route=[](int id,int index) {
        const auto combo_box=GetDlgItem(g_auto_live.window,id);
        SendMessageW(combo_box,CB_SETCURSEL,index,0);
        SendMessageW(g_auto_live.window,WM_COMMAND,MAKEWPARAM(id,CBN_SELCHANGE),reinterpret_cast<LPARAM>(combo_box));
    };
    choose_route(auto_live_panel::kNasdaqRoute,4);
    choose_route(auto_live_panel::kNyseRoute,3);
    choose_route(auto_live_panel::kAmexRoute,1);
    choose_route(auto_live_panel::kOpen2EntryType,1);
    choose_route(auto_live_panel::kCloseEntryType,1);
    choose_route(161,1);
    choose_route(163,1);
    choose_route(253,2);
    choose_route(259,3);
    for (const int id : std::initializer_list<int>{auto_live_panel::kOpenMoo,271,auto_live_panel::kCloseMoc,273})
        SendDlgItemMessageW(g_auto_live.window,id,BM_CLICK,0,0);
    if (!save(L"Routes-EN.png")) return 2;
    switch_view(View::board);
    SendDlgItemMessageW(g_page,kLanguage,CB_SETCURSEL,1,0);
    change_language();
    if (!save(L"Live-ZH.png")) return 2;
    ListView_SetItemState(g_list,3,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);
    if(!save(L"Selected-ZH.png")) return 2;
    open_filters(6);
    show_market_selection("NASDAQ+NYSE");
    if (!snapshot_filters(L"Filters.png")) return 2;
    show_market_selection("NASDAQ+NYSE+AMEX");
    if (!snapshot_filters(L"AMEX.png")) return 2;
    SendMessageW(g_filters,WM_COMMAND,MAKEWPARAM(kApply,BN_CLICKED),0);
    SendMessageW(g_page,WM_COMMAND,MAKEWPARAM(kAutoLive,BN_CLICKED),0);
    if (!save(L"Execution.png")) return 2;
    g_running=false;
    std::atomic_store(&g_published,std::shared_ptr<const AppliedRun>{});
#else
    load_demo();
    if (!save(L"Preview.png")) return 2;
    SendMessageW(g_page,WM_COMMAND,MAKEWPARAM(kPaperView,BN_CLICKED),0);
    if (!save(L"Ledger.png")) return 2;
#endif
    DestroyWindow(window);
    return 0;
}
