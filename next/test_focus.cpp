// Hidden, synthetic fixtures. No sockets, API discovery, accounts or live enable.
#define OFFLINE_UI_CAPTURE
#include "preview.cpp"

namespace {
namespace f = focus_window;
using focus_signals::Quote;
using focus_signals::Event;
int checks = 0, failures = 0;
void check(bool condition, const char* name) {
    ++checks;
    if (condition) return;
    std::printf("FAILED: %s\n",name);
    ++failures;
}
market::Row sample(std::string key = "TEST.NQ") {
    market::Row r;
    r.symbol = std::move(key);
    r.mmid = "Q";
    r.side = "B";
    r.market_time = "09:29:40.000";
    r.auction_type = "O";
    r.auction = .4672;
    r.continuous = .4770;
    r.size = 8000;
    r.paired = 12300;
    return r;
}
auto_live::Plan terms() {
    auto_live::Plan p;
    p.filter.market = "NASDAQ";
    p.settings.shares = 10;
    p.settings.cushion_pct = 2;
    p.settings.cushion_abs = .20;
    return p;
}
void price_tests() {
    using focus_signals::prices;
    auto plan = terms();
    auto r = sample();
    const auto close = [](std::optional<double> a,double b){return a && std::abs(*a-b)<1e-9;};
    auto p = prices(r,&plan);
    check(close(p.spread,.0098) && close(p.percent,.0098/.4672*100),"B spread and rate");
    check(close(p.limit,.48) && close(p.residual,-.003),"positive spread but negative residual");
    check(f::price(p.spread,true)==L"+0.0098" && f::price(p.percent,true,true)==L"+2.10%" &&
          f::price(p.residual,true)==L"-0.0030","sub-dollar precision");
    plan.board_remaining_units = 480000000;
    check(!*prices(r,&plan).reason,"exact budget boundary");
    --plan.board_remaining_units;
    check(std::string(prices(r,&plan).reason)=="Over budget","remaining dollars and shares");
    plan.max_price_units = 47000000;
    check(std::string(prices(r,&plan).reason)=="Over price cap","price cap distinct");
    plan.max_cushion_pct_1e8 = 260000000;
    p = prices(r,&plan);
    check(!p.limit && !p.residual && p.spread && std::string(p.reason)=="Invalid limit","rounded movement cap");
    plan = terms();
    r.side = "S"; r.continuous = .44;
    p = prices(r,&plan);
    check(close(p.spread,.0272) && close(p.limit,.45) && close(p.residual,.01),"S sign and limit");
    r.continuous = r.auction;
    check(prices(r,&plan).spread == 0.0 && f::price(prices(r,&plan).spread,true)==L"0.0000","real zero not missing");
    for (const std::optional<double> missing : {std::optional<double>{},std::optional<double>{0.0},std::optional<double>{-1.0}}) {
        r.continuous = missing;
        p = prices(r,&plan);
        check(!p.spread && !p.percent && !p.residual && p.limit,"missing C never invents spread");
        r.continuous = .44; r.auction = missing;
        p = prices(r,&plan);
        check(!p.spread && !p.limit && !p.residual,"invalid A");
        r.auction = .4672;
    }
    for (const char* side : {"N","?",""}) {
        r.side = side;
        check(!prices(r,&plan).spread && !prices(r,&plan).limit,"unknown direction");
    }
    r = sample(); r.size = 0;
    check(!prices(r,&plan).residual,"zero size");
    r = sample("TEST+.NQ");
    check(!prices(r,&plan).limit && prices(r,&plan).spread,"display-only symbol has no limit");
    r = sample();
    check(!prices(r,nullptr).limit && prices(r,nullptr).spread,"no plan, no guessed limit");
    auto ny = terms();
    ny.filter.market = "NYSE"; ny.settings.cushion_pct = 1;
    auto combined = plan;
    combined.filter.market = "NASDAQ+NYSE";
    combined.venues = {ny,plan};
    r.symbol = "TEST.NY"; r.mmid = "N";
    check(close(prices(r,&combined).limit,.48),"venue-specific leaf");
    r.auction = 10; r.continuous = 11;
    check(close(prices(r,&combined).limit,10.1),"different price on NYSE leaf");
    check(!prices(r,&plan).limit,"wrong market");
    r.symbol = "TEST.AM"; r.mmid = "A";
    check(!prices(r,&combined).limit,"missing market leg");
    for (const char* type : {"LOO","MOO","LOC","MOC"}) {
        plan.entry_type = type;
        check(!prices(sample(),&plan).limit,"auction types never used for entry");
    }
    using focus_signals::watch_key;
    check(watch_key(L"  abc.nq ")=="ABC.NQ" && watch_key(L"abc.ny")=="ABC.NY" &&
          watch_key(L"abc.am")=="ABC.AM","full key, case and whitespace");
    check(watch_key(L"ABC+.NQ")=="ABC+.NQ","literal plus preserved");
    for (auto bad : {L"",L"ABC",L"ABC*",L".NQ",L"A..NQ",L"ABC.NZ",L"AB C.NQ",L"ABC.NQ;A.NY",L"\u4e2d.NQ"})
        check(watch_key(bad).empty(),"no partial or fuzzy watch keys");
}
void history_tests() {
    auto r = sample();
    auto step = [&](long long n, const char* side, int second, const Quote* before) {
        Quote q(r);
        q.side = side;
        q.size = n;
        q.market_time = "09:29:"+std::to_string(second)+".000";
        q.effective_tick = 1000ULL*second;
        q.observe(before);
        return q;
    };
    const auto a = step(8000,"S",40,nullptr);
    const auto b = step(3000,"B",41,&a);
    check(b.stats.event==Event::to_buy && b.stats.peak==3000 && b.prior.volume==-8000,"flip resets side peak");
    check(b.size-std::abs(b.prior.volume)==-5000,"not +11000");
    const auto c = step(6000,"B",42,&b);
    check(c.stats.event==Event::doubled && c.stats.count==3,"exact double");
    const auto corrected = step(5000,"B",42,&c);
    check(corrected.stats.count==3 && corrected.stats.event==Event::to_buy && corrected.stats.peak==5000 &&
          corrected.prior.volume==3000 && corrected.stats.event_tick==41000,"correction undoes peak and event");
    const auto d = step(3000,"B",43,&c);
    check(d.stats.event==Event::doubled,"exact half not below");
    const auto e = step(2999,"B",44,&d);
    check(e.stats.event==Event::retreat && e.stats.event_tick==44000,"cross below half");
    const auto g = step(2999,"B",45,&e);
    check(g.stats.repeats==1 && g.stats.event_tick==44000,"same update no re-alert");
    const auto h = step(2998,"B",46,&g);
    check(h.stats.repeats==0 && h.stats.event_tick==44000,"staying below half is not a crossing");
    check(h.recent_event(49000)==Event::retreat && h.recent_event(49001)==Event::none,"badge has own expiry");
    r.paired = 55;
    const auto paired = step(2999,"B",46,&g);
    check(!paired.stats.repeats,"paired volume changes");
    r.continuous = .5;
    const auto price = step(2999,"B",47,&paired);
    check(!price.stats.repeats,"price changes");
    const auto gap = step(30000,"S",53,&price);
    check(gap.stats.count==1 && gap.stats.event==Event::none,"stale gap resets");
    const auto flat = step(0,"N",54,&gap);
    check(!flat.stats.count && step(100,"B",55,&flat).stats.count==1,"neutral interruption");
    check(step(1,"B",52,&gap).stats.count==1,"regressed clock resets");
    r.auction_type = "C";
    check(step(1,"B",54,&gap).stats.count==1,"auction change resets");
    r.auction_type = "O"; r.mmid = "N";
    check(step(1,"B",54,&gap).stats.count==1,"source change resets");
    r.mmid = "Q"; r.receipt_et_ms = auto_live::market_ms(gap.market_time)+5001;
    check(step(1,"B",54,&gap).stats.count==1,"transit time counts");
    r = sample();
    auto edge = step(2000,"S",55,&h);
    edge = step(1999,"B",56,&edge);
    const auto reverse = step(5000,"S",57,&edge);
    check(reverse.stats.event==Event::to_sell && reverse.stats.peak==5000,"opposite-side jump is a turn");
    const auto recover = step(5000,"B",47,&h);
    check(step(1000,"B",48,&recover).stats.event_tick==48000,"rearm after recovery");
}

void cache_tests() {
    clear_rows();
    const auto consistent = [] {
        const auto& rows = ranking_snapshot();
        if (rows.size()!=g_slot.size() || rows.size()!=g_rows.size()) return false;
        for (size_t i=0;i<rows.size();++i) {
            const auto at = g_rows.find(rows[i].symbol);
            if (at==g_rows.end() || g_slot.at(rows[i].symbol)!=i || !same_display_row(rows[i],at->second)) return false;
        }
        return true;
    };
    for (const char* key : {"D.NQ","B.NQ","E.NQ","C.NQ","A.NQ"}) put_row(sample(key));
    check(consistent(),"out of order insertion");
    for (const char* key : {"D.NQ","B.NQ","E.NQ","C.NQ","A.NQ"}) {
        auto r = sample(key);
        r.size = 600;
        r.side = "S";
        put_row(r);
    }
    check(consistent() && g_rank_data.front().change==-8600,"stable slot update and original signed change");
    display_quote(sample("C.NQ"),GetTickCount64(),false);
    put_row(sample("AA.NQ"));
    put_row(sample("B.NQ"));
    check(consistent() && g_slot.count("AA.NQ") && !g_slot.count("C.NQ"),"same length, different keys rebuild slots");
    display_quote(sample("AA.NQ"),GetTickCount64(),false);
    check(consistent(),"incremental removal after bulk update");
    put_row(sample("E.NQ"));
    check(consistent(),"update a moved slot");
    clear_rows();
    check(consistent(),"clear map and slot cache");
}

bool capture(const wchar_t* file) {
    RECT rc{};
    GetClientRect(f::host,&rc);
    ui_theme::PaintSurface frame;
    auto dc = GetDC(f::host);
    const bool ok = frame.create(dc,rc.right,rc.bottom);
    ReleaseDC(f::host,dc);
    if (!ok) return false;
    // A hidden owned tool can return an empty bitmap from PrintWindow.
    // Render its real client and request each native child into the same DC.
    dc = frame.dc();
    f::paint(dc);
    for (HWND child=GetWindow(f::host,GW_CHILD); child; child=GetWindow(child,GW_HWNDNEXT)) {
        RECT bounds{};
        GetWindowRect(child,&bounds);
        MapWindowPoints(nullptr,f::host,reinterpret_cast<POINT*>(&bounds),2);
        const auto saved = SaveDC(dc);
        IntersectClipRect(dc,bounds.left,bounds.top,bounds.right,bounds.bottom);
        SetViewportOrgEx(dc,bounds.left,bounds.top,nullptr);
        SendMessageW(child,WM_PRINT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT|PRF_ERASEBKGND|PRF_NONCLIENT|PRF_CHILDREN);
        RestoreDC(dc,saved);
    }
    if (GetPixel(dc,2,2)!=kCanvas || GetPixel(dc,28,f::kTopY+10)!=kTableHead) return false;
    Gdiplus::Bitmap image(rc.right,rc.bottom,PixelFormat24bppRGB);
    {
        Gdiplus::Graphics graphics(&image);
        auto target = graphics.GetHDC();
        BitBlt(target,0,0,rc.right,rc.bottom,frame.dc(),0,0,SRCCOPY);
        graphics.ReleaseHDC(target);
    }
    const CLSID png{0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0x00,0x00,0xf8,0x1e,0xf3,0x2e}};
    return image.Save(file,&png)==Gdiplus::Ok;
}

void workflow() {
    INITCOMMONCONTROLSEX init{sizeof(init),ICC_LISTVIEW_CLASSES};
    InitCommonControlsEx(&init);
    WNDCLASSW wc{};
    wc.lpfnWndProc = window_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"FocusHiddenTest";
    if (!RegisterClassW(&wc)) { check(false,"register class"); return; }
    HWND window = CreateWindowExW(0,wc.lpszClassName,L"Test",WS_OVERLAPPEDWINDOW|WS_VSCROLL|WS_CLIPCHILDREN,
        0,0,1280,980,nullptr,nullptr,wc.hInstance,nullptr);
    if (!window) { check(false,"hidden window"); return; }
    KillTimer(window,kRefreshTimer);
    KillTimer(window,kLocalPproTimer);
    check(Header_GetItemCount(ListView_GetHeader(g_list))==9,"all original board columns");
    g_source = "UDP LISTEN";
    g_running.store(true);
    auto plan = terms();
    plan.filter.top_n = 1;
    plan.board_remaining_units = 5000000000LL;
    g_filter = plan.filter;
    const auto now = GetTickCount64();
    publish_run(plan,now-3000,0);
    BoardFeed source;
    check(source.begin_day("2026-12-18"),"test day");
    auto r = sample("FLIP.NQ");
    r.side = "S";
    source.rows->ingest(r,now-2300);
    r.market_time = "09:29:41.000"; r.side = "B"; r.size = 3000;
    source.rows->ingest(r,now-1300);
    r.market_time = "09:29:42.000";
    source.rows->ingest(r,now-300);
    source.rows->ingest(r,now);
    check(g_rows.at(r.symbol).stats.count==3 && g_rows.at(r.symbol).effective_tick==now-300,"wire replay never renews age");
    refresh(true);
    SendMessageW(window,WM_COMMAND,kFocus,0);
    if (!f::host || !f::table || f::lines.size()!=1) {
        check(false,"focus tool opens with current board");
        g_running.store(false); DestroyWindow(window); return;
    }
    check(f::lines[0].cells[4].find(L"S \u2192 B")==0 && f::lines[0].cells[8]==L"-0.0030" &&
          f::lines[0].activity.find(L"Unchanged  1")!=std::wstring::npos,"pre-coalescing signal and estimate");
    NMITEMACTIVATE click{};
    click.hdr.hwndFrom = g_list;
    click.hdr.code = NM_DBLCLK;
    click.iItem = 0;
    SendMessageW(window,WM_NOTIFY,kList,reinterpret_cast<LPARAM>(&click));
    check(f::watch && f::pins.size()==1 && f::selected()==0,"double click pins exact key");
    auto add_key=[](const wchar_t* key) {
        SetDlgItemTextW(f::host,f::symbol,key);
        SendMessageW(f::host,WM_COMMAND,f::add,0);
    };
    add_key(L" flip.nq ");
    check(f::pins.size()==1,"pin idempotent");
    add_key(L"F");
    check(f::warning && f::pins.size()==1,"invalid pin blocked");
    auto ny = sample("FLIP.NY");
    ny.mmid = "N"; ny.auction=12; ny.continuous=12.18;
    source.rows->ingest(ny,now-400);
    auto x = sample("SURGE.NQ");
    x.auction = 3.20; x.continuous = 3.34;
    source.rows->ingest(x,now-1700);
    x.size=24000; x.market_time="09:29:41.000";
    source.rows->ingest(x,now-700);
    auto s = sample("FADE.NQ");
    s.side="S"; s.continuous=.44;
    source.rows->ingest(s,now-1200);
    s.size=3300; s.market_time="09:29:41.000";
    source.rows->ingest(s,now-200);
    auto missing = sample("WAIT.NQ");
    missing.continuous.reset();
    source.rows->ingest(missing,now-500);
    auto old = sample("STALE.NQ");
    source.rows->ingest(old,now-6000);
    auto cap = sample("CAPPED.NQ");
    cap.auction=7.0500; cap.continuous=7.2900;
    source.rows->ingest(cap,now-600);
    refresh(true);
    add_key(L"SURGE.NQ"); add_key(L"FADE.NQ"); add_key(L"FLIP.NY");
    add_key(L"WAIT.NQ"); add_key(L"CAPPED.NQ"); add_key(L"STALE.NQ"); add_key(L"NEW.AM");
    add_key(L"FLIP.NQ");
    check(f::lines.size()==8 && f::lines[0].cells[10]==L"Off board" &&
        f::lines[1].cells[10]==L"On board" && f::lines[3].cells[10]==L"No market plan","pinned across filters and venues");
    check(f::lines[1].cells[4].find(L"Size x2+")==0 && f::lines[2].cells[4].find(L"Below half")==0,
        "doubling and retreat visible");
    check(f::lines[4].cells[8]==L"--" && f::lines[4].cells[7]==L"0.4800" && f::lines[5].cells[10]==L"Over budget","reason and residual independent");
    check(f::lines[0].quote.find(L"8000 \u2192 3000")!=std::wstring::npos &&
        f::lines[0].cells[3]==L"3000","event quantities survive unchanged new observation");
    check(!f::lines[6].valid && f::lines[6].cells[5]==L"--" && f::lines[7].cells[10]==L"Not received","stale and missing suppressed");
    check(g_visible.size()==1 && g_visible.front().symbol==x.symbol && g_live_top.size()==1 &&
          g_live_top.count(x.symbol) && !g_auto_live.armed && !g_worker.joinable() &&
          g_filter.top_n==1 && !g_show_all && !g_auto_live.worker.joinable(),"pins do not select, change filters, subscribe or arm");
    check(capture(L"Focus-EN.png"),"English snapshot");
    SendDlgItemMessageW(g_page,kLanguage,CB_SETCURSEL,1,0);
    change_language();
    check(f::chinese && f::lines[0].cells[10]==L"\u699c\u5916" && capture(L"Focus-ZH.png"),"Chinese snapshot");
    SendDlgItemMessageW(g_page,kLanguage,CB_SETCURSEL,0,0);
    change_language();
    x.market_time = "09:29:40.000";
    source.rows->ingest(x,now);
    refresh();
    check(!f::lines[1].valid && f::lines[1].cells[10]==L"Quarantined" &&
          f::lines[1].cells[7]==L"--" && !g_rows.count(x.symbol),"quarantine cannot leak prices");
    g_running.store(false);
    refresh();
    check(!f::lines[0].valid && f::lines[0].cells[5]==L"--" && f::lines[0].cells[4]==L"--","stop removes signals");
    g_running.store(true);
    check(source.begin_day("2026-12-21"),"roll board day");
    refresh();
    check(f::pins.size()==8 && f::lines[0].cells[10]==L"Not received","pins but no stale data survive reset");
    source.rows->ingest(r,GetTickCount64());
    refresh();
    check(g_rows.at(r.symbol).stats.count==1 && f::lines[0].cells[4].empty(),"new day no inherited streak");
    SendMessageW(f::host,WM_COMMAND,f::toggle,0);
    check(f::pins.size()==7 && !f::is_pin("FLIP.NQ") && f::is_pin("FLIP.NY"),"remove exact selected key");
    SendMessageW(f::host,WM_CLOSE,0,0);
    check(!f::host && IsWindow(window) && g_running.load(),"close tool never stops main");
    f::open();
    check(f::pins.size()==7 && f::lines.size()==7,"reopen retains pins");
    g_filter.top_n=500;
    for (int i=0;i<89;++i) {
        auto q = sample("SYM"+std::to_string(i)+".NQ");
        q.size = 10000+i;
        source.rows->ingest(q,GetTickCount64());
    }
    refresh(true);
    SendMessageW(f::host,WM_COMMAND,f::board,0);
    check(f::lines.size()==40 && g_visible.size()==90,"focus paging does not truncate board");
    ListView_SetItemState(f::table,1,LVIS_SELECTED,LVIS_SELECTED);
    const auto key = f::lines[1].key;
    std::swap(g_visible[1],g_visible[2]);
    f::refresh(true);
    check(f::selected()==2 && f::lines[2].key==key,"selection follows exact symbol");
    SendMessageW(f::host,WM_COMMAND,f::forward,0);
    SendMessageW(f::host,WM_COMMAND,f::forward,0);
    check(f::lines.size()==10 && f::selected()<0,"last page and selection");
    SendMessageW(f::host,WM_COMMAND,f::back,0);
    check(f::page==1 && f::lines.size()==40,"previous page");
    std::atomic_store(&g_published,std::shared_ptr<const AppliedRun>{});
    SetWindowTextA(field_window(kPct),"2");
    SetWindowTextA(field_window(kAbsolute),"0.2");
    refresh(true);
    check(f::lines.front().cells[7]==L"0.4800" && f::summary.find(L"Screen cushions only")==0,
          "standalone board uses screen cushions, not old run");
    SetWindowTextA(field_window(kPct),"bad");
    refresh();
    check(f::lines.front().cells[7]==L"--" && f::lines.front().cells[5]==L"+0.0098",
          "invalid settings never reuse estimate");
    g_running.store(false);
    refresh();
    DestroyWindow(window);
    check(!f::host && !f::table && !f::spacing,"owned tool cleanup");
}
} // namespace

int main() {
    price_tests();
    history_tests();
    cache_tests();
    workflow();
    std::printf("Focus: %d checks, %d failures\n",checks,failures);
    if (!failures) std::puts("FOCUS READ-ONLY WORKFLOW PASSED");
    return failures ? 1 : 0;
}
