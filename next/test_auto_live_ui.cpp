#ifndef IMBALANCE_OFFLINE_EXIT_UI
#define IMBALANCE_OFFLINE_EXIT_UI
#endif
#include "auto_live_ui.cpp"
#include <algorithm>
#include <fstream>
#include <iostream>

namespace {
std::atomic_bool fake_started{false}, arguments_ok{false}, rejected_after_stop{false}, expect_both{false};

bool returned_to_strategies = false;
bool simulate_ledger_unavailable = false;
bool simulate_other_copy = false;
bool simulate_schedule = false;
std::filesystem::path race_blacklist;
std::atomic_bool wake_schedule{false};
std::atomic_int schedule_calls{0};
std::atomic_int direct_calls{0};
std::atomic_int cover_calls{0};
std::atomic_bool four_captured{false};
std::string expected_cover_snapshot;
bool include_881=false;
int feed_changes = 0;
std::string startup_text;

std::atomic_bool route_read_only{false};
int save_calls = 0;
struct BlacklistUiFixture { bool save; bool passed = false; };
std::atomic_int exit_calls{0};
std::atomic_bool hold_probe{false}, missing_sell{true}, stop_seen{false};
std::atomic<DWORD> probe_thread{0};

bool fake_exits(const std::filesystem::path&,const std::atomic_bool& stop,int close_second,auto_exits::Snapshot& data) {
    ++exit_calls;
    probe_thread=GetCurrentThreadId();
    const auto deadline=GetTickCount64()+2000;
    while (hold_probe && !stop && GetTickCount64()<deadline) Sleep(1);
    if (stop) { stop_seen=true; return false; }
    data.pid=123;
    data.user="OFFLINE";
    data.generation="2026-12-17_00-00-00/"+std::string(64,'A');
    for (int n=0;n<exit_setup::count;++n) {
        const auto kind=panel_language::widen(exit_setup::kinds[n%4]);
        data.rows[n]={L"MOCK Sell TEST "+kind,L"MOCK Buy TEST "+kind,
                      panel_language::widen(auto_live_window::format_time(auto_exits::cutoff(n,close_second)))};
        data.status[n]="ready";
        data.classes[n]=std::to_string(100+n);
        data.candidates[n]={{data.classes[n],"saved","BS","MOCK %Side% TEST "+exit_setup::ascii(kind),
                             data.rows[n][1],data.rows[n][0],{}}};
    }
    data.rows[1][0]=L"NSDQ Sell NSDQ LOO ImbalanceOnly OnOpen";
    data.rows[1][1]=L"NSDQ Buy NSDQ LOO ImbalanceOnly OnOpen";
    data.classes[3]="880";
    data.rows[3][0]=missing_sell ? L"" : L"NSDQ Sell NSDQ LOC ImbalanceOnly DAY";
    data.rows[3][1]=L"NSDQ Buy NSDQ LOC ImbalanceOnly DAY";
    if (missing_sell) data.status[3]="no_sell";
    data.status[11]="missing";
    data.candidates[11].clear();
    data.classes[11].clear();
    data.rows[11][0].clear();
    data.rows[11][1].clear();
    data.classes[1]="882";
    data.candidates[1]={{"882","saved","BS","NSDQ %Side% NSDQ LOO %RefSide% ImbalanceOnly OnOpen",data.rows[1][1],data.rows[1][0],{}},
                        {"883","preset","BC","NSDQ %Side% NSDQ LOO %RefSide% Regular OnOpen",L"NSDQ Buy NSDQ LOO Regular OnOpen",{},
                         L"NSDQ Sell->Short NSDQ LOO Regular OnOpen"}};
    data.candidates[3]={{"880","saved",missing_sell ? "BC" : "BSC","NSDQ %Side% NSDQ LOC %RefSide% ImbalanceOnly DAY",
                         data.rows[3][1],data.rows[3][0],L"NSDQ Sell->Short NSDQ LOC ImbalanceOnly DAY"}};
    if (include_881) data.candidates[3].push_back({"881","preset","BC","NSDQ %Side% NSDQ LOC %RefSide% Regular DAY",
        L"NSDQ Buy NSDQ LOC Regular DAY",{},L"NSDQ Sell->Short NSDQ LOC Regular DAY"});
    data.status[8]="preset_only";
    data.classes[8]="2688";
    data.rows[8][0].clear();
    data.rows[8][1]=L"NYSE Buy NYSEAmerican(AMEX) MOO OnOpen";
    data.candidates[8]={{"2688","preset","BC",{},data.rows[8][1],{},L"NYSE Sell->Short NYSEAmerican(AMEX) MOO OnOpen"}};
    data.status[10]="preset_many";
    data.classes[10].clear();
    data.rows[10][0].clear();
    data.rows[10][1].clear();
    data.candidates[10]={{"2687","preset","BC",{},L"NYSE Buy NYSEAmerican(AMEX) MOC DAY",{},
                          L"NYSE Sell->Short NYSEAmerican(AMEX) MOC DAY"},
                         {"794","preset","BC",{},L"ARCA Buy PO+ MOC DAY",{},L"ARCA Sell->Short PO+ MOC DAY"}};
    return true;
}

enum class Pick { refresh, cancel, exit, cover, exits_only, manual, late };
struct ExitFixture {
    Pick action=Pick::refresh;
    bool refreshed=false, passed=false;
    ULONGLONG deadline=GetTickCount64()+3000;
};
void CALLBACK drive_exit_setup(HWND host,UINT,UINT_PTR timer,DWORD) {
    using namespace auto_live_panel;
    const auto dialog=GetLastActivePopup(host);
    if (dialog==host || GetWindow(dialog,GW_OWNER)!=host) return;
    auto& fixture=*reinterpret_cast<ExitFixture*>(GetPropW(host,L"ExitFixture"));
    if (!IsWindowEnabled(GetDlgItem(dialog,kSetupReload)) && GetTickCount64()<fixture.deadline) return;
    const auto pos=[&](int row){return SendDlgItemMessageW(dialog,kSetupChoice+row,CB_GETCURSEL,0,0);};
    const auto choose=[&](int row,int index) {
        const auto combo=GetDlgItem(dialog,kSetupChoice+row);
        SendMessageW(combo,CB_SETCURSEL,index,0);
        SendMessageW(dialog,WM_COMMAND,MAKEWPARAM(kSetupChoice+row,CBN_SELCHANGE),reinterpret_cast<LPARAM>(combo));
    };
    const auto apply=GetDlgItem(dialog,kSetupApply);
    bool ok=!IsWindowEnabled(host) &&
        text(dialog,kSetupNotice).find(L"PPro8")!=std::wstring::npos &&
        (GetWindowLongPtrW(GetDlgItem(dialog,kSetupFull),GWL_STYLE)&ES_READONLY) &&
        (GetWindowLongPtrW(GetDlgItem(dialog,kSetupFull),GWL_STYLE)&WS_VSCROLL);
    for (int i=0;i<4;++i)
        ok=ok && (GetWindowLongPtrW(GetDlgItem(dialog,kSetupChoice+i),GWL_STYLE)&3)==CBS_DROPDOWNLIST;
    if (fixture.action==Pick::manual) {
        KillTimer(host,timer);
        ok=ok && !IsWindowEnabled(apply) && IsWindowVisible(GetDlgItem(dialog,kSetupManual));
        SendDlgItemMessageW(dialog,kSetupManual,BM_CLICK,0,0);
        fixture.passed=ok && IsWindowEnabled(apply) && !IsWindowEnabled(GetDlgItem(dialog,kSetupChoice+3)) &&
            text(dialog,kSetupNotice).find(L"Apply removes LOC exit")!=std::wstring::npos;
        SendDlgItemMessageW(dialog,kSetupApply,BM_CLICK,0,0);
        } else if (fixture.action==Pick::exits_only) {
            KillTimer(host,timer);
            fixture.passed=ok && !IsWindowEnabled(apply) && !IsWindowEnabled(GetDlgItem(dialog,kSetupChoice+3)) &&
                GetDlgItem(dialog,458)==nullptr && IsWindowVisible(GetDlgItem(dialog,kSetupManual)) &&
                text(dialog,kSetupNotice).find(L"exits only")!=std::wstring::npos &&
                text(dialog,kSetupFull).find(L"[View only]")!=std::wstring::npos;
            SendDlgItemMessageW(dialog,IDCANCEL,BM_CLICK,0,0);
    } else if (fixture.action==Pick::cover || fixture.action==Pick::late) {
        KillTimer(host,timer);
        if (fixture.action==Pick::late) choose(1,1);
        for (int i : {2,1}) {
            choose(3,i);
            ok=ok && pos(3)==i && text(dialog,kSetupState+3).find(L"Exit   /   Short entries only; LOC Buy to cover")==0 &&
                text(dialog,kSetupFull).find(i==1 ? L"Class 880" : L"Class 881")!=std::wstring::npos;
        }
        fixture.passed=ok && IsWindowEnabled(apply);
        SendDlgItemMessageW(dialog,fixture.passed?kSetupApply:IDCANCEL,BM_CLICK,0,0);
    } else if (fixture.action!=Pick::refresh) {
        KillTimer(host,timer);
        choose(1,fixture.action==Pick::cancel ? 2 : 1);
        fixture.passed=ok && text(dialog,kSetupFull).find(fixture.action==Pick::exit ?
            L"[Selected]   Hotkey   /   Class 882" : L"[Selected]   Built-in preset   /   Class 883")==0;
        SendDlgItemMessageW(dialog,fixture.action==Pick::cancel?IDCANCEL:kSetupApply,BM_CLICK,0,0);
    } else if (!fixture.refreshed && GetTickCount64()<fixture.deadline) {
        ok=ok && text(dialog,kSetupKind+3)==L"LOC  *" && pos(1)==0 && pos(3)==0 && !IsWindowEnabled(apply) &&
            text(dialog,kSetupState+3).find(L"Sell->Short")!=std::wstring::npos &&
            text(dialog,kSetupFull).find(L"NSDQ Sell->Short NSDQ LOC ImbalanceOnly DAY")!=std::wstring::npos;
        choose(1,1);
        const auto pair=text(dialog,kSetupFull);
        ok=ok && pair.find(L"NSDQ Sell NSDQ LOO ImbalanceOnly OnOpen")!=std::wstring::npos &&
            pair.find(L"NSDQ Sell->Short NSDQ LOO Regular OnOpen")!=std::wstring::npos &&
            text(dialog,kSetupChoice+1).find(L"#882   /   Hotkey   /   NSDQ %Side%")==0;
        SendDlgItemMessageW(dialog,kSetupTab+2,BM_CLICK,0,0);
        ok=ok && pos(0)==1 && pos(2)==0 && !IsWindowEnabled(GetDlgItem(dialog,kSetupChoice+3)) &&
            text(dialog,kSetupState+3).find(L"No PPro8")!=std::wstring::npos;
        choose(2,2);
        const auto presets=text(dialog,kSetupFull);
        ok=ok && presets.find(L"Class 2687")!=std::wstring::npos && presets.find(L"Class 794")!=std::wstring::npos &&
            presets.find(L"NYSE Sell->Short NYSEAmerican(AMEX) MOC DAY")!=std::wstring::npos &&
            presets.find(L"ARCA Buy PO+ MOC DAY")!=std::wstring::npos;
        SendDlgItemMessageW(dialog,kSetupTab,BM_CLICK,0,0);
        ok=ok && pos(1)==1;
        missing_sell=false; // Same ID, different sides: must demand a deliberate new choice.
        SendDlgItemMessageW(dialog,kSetupReload,BM_CLICK,0,0);
        SendMessageW(dialog,WM_COMMAND,MAKEWPARAM(kSetupReload,BN_CLICKED),0);
        fixture.passed=ok && !IsWindowEnabled(GetDlgItem(dialog,kSetupReload)) &&
            !IsWindowEnabled(GetDlgItem(dialog,kSetupApply)) && !IsWindowEnabled(GetDlgItem(dialog,kSetupChoice+1));
        fixture.refreshed=true;
        return;
    } else {
        KillTimer(host,timer);
        fixture.passed=fixture.passed && ok && pos(1)==1 && pos(3)==0 &&
            text(dialog,kSetupState+3).find(L"changed")!=std::wstring::npos;
        choose(3,1);
        fixture.passed=fixture.passed && text(dialog,kSetupState+3).find(L"matched")!=std::wstring::npos;
        SendDlgItemMessageW(dialog,kSetupApply,BM_CLICK,0,0);
    }
    PostMessageW(dialog,WM_CLOSE,0,0);
}

void CALLBACK drive_blacklist_editor(HWND host, UINT, UINT_PTR id, DWORD) {
    using namespace auto_live_panel;
    const auto dialog = GetLastActivePopup(host);
    const auto field = GetDlgItem(dialog, kBlacklistInput);
    if (dialog == host || !field || GetWindow(dialog, GW_OWNER) != host) return;
    KillTimer(host, id);
    auto& fixture = *reinterpret_cast<BlacklistUiFixture*>(GetPropW(host, L"BlacklistUiFixture"));
    bool ok = !IsWindowEnabled(host) && text(dialog, kBlacklistInput) == L"AAPL.AM\r\nAAPL.NQ\r\nAAPL.NY\r\nMSFT.NQ\r\n";
    SetDlgItemTextW(dialog, kBlacklistInput, L"");
    SendMessageW(field, WM_CHAR, L'n', 1);
    SendMessageW(field, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(L"vda.nq\r\nibm.ny"));
    ok = ok && text(dialog, kBlacklistInput) == L"NVDA.NQ\r\nIBM.NY";
    if (!fixture.save) {
        SetDlgItemTextW(dialog, kBlacklistInput, L"NVDA.NQ\r\nIBM");
        SendMessageW(dialog, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
        ok = ok && IsWindow(dialog) && text(dialog, kBlacklistError).find(L"line 2") != std::wstring::npos;
    }
    fixture.passed = ok;
    if (IsWindow(dialog))
        SendMessageW(dialog, WM_COMMAND, MAKEWPARAM(fixture.save ? IDOK : IDCANCEL, BN_CLICKED), 0);
    // The fixture must not leave a modal window open if validation unexpectedly fails.
    if (IsWindow(dialog)) EndDialog(dialog, IDCANCEL);
}

// Exercise the real owned dialog. No desktop enumeration, global input or
// control of other processes. The test runner never connects to a gateway.
struct CloseFixture {
    enum Action { dismiss, minimize, accept, alert, cross };
    Action action;
    bool prompted = false, warned = false;
    static bool check_layout(HWND dialog, bool live) {
        using auto_live_panel::text;
        if ((GetWindowLongPtrW(dialog,GWL_STYLE)&WS_CAPTION) ||
            LOWORD(SendMessageW(dialog,DM_GETDEFID,0,0))!=IDCANCEL ||
            text(dialog,close_dialog::status).find(std::to_wstring(GetCurrentProcessId()))==std::wstring::npos ||
            (live && (text(dialog,close_dialog::warning).empty() || text(dialog,close_dialog::detail).empty())))
            return false;
        RECT frame{}, occupied[10]{};
        if (!GetWindowRect(dialog,&frame)) return false;
        int count=0;
        const int ids[]={IDOK,close_dialog::minimize,IDCANCEL,close_dialog::dismiss,
                         close_dialog::heading,close_dialog::status,close_dialog::summary,
                         close_dialog::note,close_dialog::warning,close_dialog::detail};
        for (const int id:ids) {
            const auto child=GetDlgItem(dialog,id);
            if (!child && id>=close_dialog::note) continue;
            RECT bounds{}, overlap{};
            if (!IsWindowVisible(child) || !GetWindowRect(child,&bounds) || IsRectEmpty(&bounds) ||
                !IntersectRect(&overlap,&bounds,&frame) || !EqualRect(&bounds,&overlap) ||
                text(dialog,id).empty()) return false;
            if (id<=close_dialog::dismiss && (GetWindowLongPtrW(child,GWL_STYLE)&BS_TYPEMASK)!=BS_OWNERDRAW)
                return false;
            for (int i=0;i<count;++i) if (IntersectRect(&overlap,&bounds,&occupied[i])) return false;
            occupied[count++]=bounds;
        }
        return true;
    }


    static void CALLBACK drive(HWND host, UINT, UINT_PTR timer, DWORD) {
        using namespace auto_live_panel;
        auto* test = static_cast<CloseFixture*>(GetPropW(host,L"CloseFixture"));
        const auto dialog = GetLastActivePopup(host);
        if (!test || dialog == host || GetWindow(dialog,GW_OWNER) != host ||
            GetWindowThreadProcessId(dialog,nullptr) != GetCurrentThreadId() || !IsWindowVisible(dialog)) return;
        auto& panel = *reinterpret_cast<Panel*>(GetWindowLongPtrW(host,GWLP_USERDATA));
        if (timer == 34) {
            wchar_t title[80]{};
            GetWindowTextW(dialog,title,static_cast<int>(std::size(title)));
            if (std::wstring_view(title) != L"Position review required") return;
            KillTimer(host,timer);
            test->warned = panel.review && !panel.closing && !panel.worker.joinable();
            PostMessageW(dialog,WM_CLOSE,0,0);
            return;
        }
        KillTimer(host,timer);
        const bool was_stopped = panel.stop;
        SendMessageW(host,WM_CLOSE,0,0); // A second request must not authorize or nest.
        test->prompted = !IsWindowEnabled(host) && panel.asking_close && !panel.closing &&
                         panel.stop == was_stopped && GetLastActivePopup(host) == dialog &&
                         check_layout(dialog,panel.worker.joinable() && panel.order_run);
        if (test->action == alert) {
            // Both an alert and completion can arrive in the modal loop.
            SendMessageW(panel.window,kOutput,0,reinterpret_cast<LPARAM>(new std::wstring(L"ORDER REVIEW: Offline test\n")));
            SendMessageW(panel.window,kFinished,0,0);
            SetTimer(host,34,20,drive);
        }
        if (test->action == cross && GetDlgItem(dialog,close_dialog::dismiss))
            SendDlgItemMessageW(dialog,close_dialog::dismiss,BM_CLICK,0,0);
        else if (test->action == dismiss || test->action == cross) PostMessageW(dialog,WM_CLOSE,0,0);
        else if (GetDlgItem(dialog,IDOK)) {
            // A basic fallback prompt must fail the minimize check, not hang.
            const int id = test->action == minimize ? kMinimizeOnClose : IDOK;
            SendDlgItemMessageW(dialog,GetDlgItem(dialog,id) ? id : IDCANCEL,BM_CLICK,0,0);
        } else SendMessageW(dialog,TDM_CLICK_BUTTON,test->action == minimize ? kMinimizeOnClose : IDOK,0);
    }

    bool run(HWND host) {
        if (!SetPropW(host,L"CloseFixture",this) || !SetTimer(host,33,20,drive)) return false;
        SendMessageW(host,WM_CLOSE,0,0);
        if (IsWindow(host)) {
            KillTimer(host,33);
            KillTimer(host,34);
            RemovePropW(host,L"CloseFixture");
        }
        return prompted && (action != alert || warned);
    }
};

LRESULT CALLBACK host_proc(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_CLOSE) {
        auto* panel = reinterpret_cast<auto_live_panel::Panel*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (panel && !auto_live_panel::defer_parent_close(*panel)) DestroyWindow(window);
        return 0;
    }
    return DefWindowProcW(window, message, w, l);
}
}

// No WinSock, PProAPI requests, ledger access or order dispatch in this GUI fixture.
int auto_live_runtime::start(std::vector<std::wstring> arguments, Interaction& ui) {
    if (!ui.blacklist_snapshot) return 2;
    if (!race_blacklist.empty()) {
        symbol_blacklist::LockedList locked;
        if (!ui.direct_enable || *ui.blacklist_snapshot!="OTHER.NQ" ||
            !symbol_blacklist::save(race_blacklist,{"RACE.NQ"}) || !locked.open(race_blacklist,true) ||
            same_blacklist(ui.blacklist_snapshot,locked)) return 2;
        ui.outcome=StartOutcome::blacklist_changed;
        return 2;
    }
    if (ui.windows.size()==4) {
        bool valid=arguments.at(1)==L"windows" && ui.direct_enable && !ui.confirm &&
            !ui.strategy_snapshot.empty() && ui.exit_snapshot && ui.second_exit_snapshot &&
            ui.exit_snapshot!=ui.second_exit_snapshot && ui.second_exit_snapshot->classes[3]=="880";
        const char* routes[]={"ARCA_ARCX","EDGA_ROUT","EDGX_ROUT","NSDQ_NSDQ"};
        const char* exits[]={"MOO","LOO","MOC","LOC"};
        const wchar_t* times[]={L"09:25:00-09:28:00",L"09:28:00-09:30:00",L"15:50:00-15:55:00",L"15:55:00-16:00:00"};
        for (size_t i=0;i<4;++i) {
            const auto& row=ui.windows[i];
            valid=valid && row.slot==i && row.preset==i && row.route==routes[i] && row.time==times[i] &&
                  row.method==(i%2 ? "IOC" : "DAY") && row.exits==exits[i] && row.market=="NASDAQ";
        }
        four_captured=valid;
        return 0;
    }
    if (simulate_schedule) {
        ++schedule_calls;
        if (!ui.direct_enable || ui.confirm || !ui.schedule || !ui.take_feed || !ui.click_utc.wYear ||
            ui.strategy_snapshot.empty() || !ui.schedule("2026-12-18 09:25:00 ET") || ui.take_feed()) return 2;
        const auto deadline=GetTickCount64()+6000;
        while (!ui.stop && !wake_schedule && GetTickCount64()<deadline) Sleep(1);
        if (ui.stop) {
            if (ui.schedule({}) || ui.take_feed()) return 2;
            ui.outcome=StartOutcome::stopped_before_arm;
            return 1;
        }
        if (!wake_schedule || !ui.schedule({})) return 2;
        // A failed recheck still must not hand off the board or enable a second run.
        ui.outcome=StartOutcome::blocked;
        return 2;
    }
    if (expected_cover_snapshot.empty()) ++direct_calls; else ++cover_calls;
    if (!ui.direct_enable || ui.confirm || !ui.take_feed || ui.stop || ui.strategy_snapshot.empty()) return 1;
    if (simulate_other_copy) {
        ui.outcome = StartOutcome::other_live_copy;
        ui.blocker = "R47 ImbalanceNextLive.exe (PID 7001)";
        return 2;
    }
    if (simulate_ledger_unavailable) {
        ui.outcome = StartOutcome::ledger_unavailable;
        return 2;
    }
    const auto has = [&](const wchar_t* value) {
        return std::find(arguments.begin(), arguments.end(), value) != arguments.end();
    };
    if (arguments.size()<6 || arguments[1]!=L"windows" || arguments[2]!=L"--settings" ||
        arguments[4]!=L"--max-notional" || ui.windows.empty()) return 1;
    const auto& first=ui.windows.front();
    const auto& last=ui.windows.back();
    if (!expected_cover_snapshot.empty()) {
        arguments_ok=ui.strategy_snapshot==expected_cover_snapshot && ui.exit_snapshot &&
            auto_exits::cover_available(*ui.exit_snapshot,3) && last.method=="IOC" && last.slot==2 &&
            ui.exit_snapshot->classes[3]=="880" && last.exits=="NASDAQ:LOC" &&
            has(L"--fill-shares") && has(L"10") && !has(L"--sell-side") && !has(L"--sell-template");
        return 0;
    }
    if (first.method=="IOC") {
        arguments_ok=!ui.exit_snapshot && ui.windows.size()==2 && first.slot==0 && last.slot==2 &&
            (last.method=="IOC" || last.method=="DAY") && first.route=="EDGA_ROUT" &&
            last.route=="EDGA_ROUT" && arguments.size()==8 &&
            arguments[6]==L"--max-cushion-pct" && arguments[7]==L"12.25";
        return 0;
    }
    arguments_ok = (expect_both
        ? first.method=="DAY" && last.method=="DAY" && ui.exit_snapshot &&
            ui.exit_snapshot->classes[1]=="882" && ui.exit_snapshot->classes[3]=="880" &&
            arguments.size()==12 && first.route=="EDGA_ROUT" && last.route=="EDGA_ROUT" &&
            arguments[5]==L"500.25" &&
            arguments[6]==L"--fill-usd" && arguments[7]==L"200.25" &&
            arguments[8]==L"--fill-shares" && arguments[9]==L"21" &&
            arguments[10]==L"--fill-symbols" && arguments[11]==L"2" &&
            ui.windows.size()==2 && first.slot==0 && first.exits=="MOO+LOO" && last.slot==2 &&
            last.exits=="MOC+LOC" && first.time==L"09:25:00-09:28:00" && last.time==L"12:55:07-13:00:00"
        : ui.windows.size()==1 && first.slot==2 && first.method=="DAY" && !ui.exit_snapshot &&
            arguments.size()==8 && arguments[6]==L"--budget-top" && arguments[7]==L"on" &&
            first.route=="ARCA_ARCX" && first.time==L"15:50:00-15:55:00" && !has(L"--close-window-et")) &&
        !has(L"--auction-exit") && !has(L"--exit-reserve") &&
        !has(L"--max-shares") && has(L"--max-notional") && !has(L"--udp") && !has(L"--timed-auction") &&
        std::find(arguments.begin(), arguments.end(), L"--buy-template") == arguments.end() &&
        std::find(arguments.begin(), arguments.end(), L"--sell-template") == arguments.end() &&
        !has(L"--sell-side");
    if (!ui.take_feed()) return 1;
    ui.log_path(L"C:\\Fixture\\logs\\test.jsonl");
    ui.out << "Fake runner awaiting stop.\n" << std::flush;
    fake_started = true;
    const auto deadline = GetTickCount64() + 6000;
    while (!ui.stop && GetTickCount64() < deadline) Sleep(1);
    if (ui.stop) rejected_after_stop = !ui.take_feed();
    return 1;
}

int auto_live_runtime::check_entry_route(const std::filesystem::path&, const std::string& market,
                                         const std::string& route, Interaction& ui) {
    route_read_only = (ui.windows.size()==2
        ? market=="NASDAQ" && route=="EDGA_ROUT" && ui.windows[0].method=="IOC" && ui.windows[1].method=="DAY" && !ui.exit_snapshot
        : ui.windows.size()<=1 && !ui.exit_snapshot &&
          ((market == "NASDAQ" && route == "ARCA_ARCX") ||
           (market == "NASDAQ+NYSE+AMEX" && route == "NASDAQ:ARCA_ARCX,NYSE:EDGX_ROUT,AMEX:NSDQ_NSDQ"))) &&
        !ui.direct_enable && !ui.confirm && !ui.take_feed;
    ui.log_path(L"C:\\Fixture\\logs\\route-check.jsonl");
    return 0;
}

int main() {
    using namespace auto_live_panel;
    WNDCLASSW wc{};
    wc.lpfnWndProc = host_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"ImbalancePaneWorkflowHost";
    if (!RegisterClassW(&wc)) return 1;
    Panel panel;
    const HWND host = CreateWindowExW(0, wc.lpszClassName, L"Hidden auto-live UI fixture", WS_OVERLAPPEDWINDOW,
        0, 0, 1280, 700, nullptr, nullptr, wc.hInstance, nullptr);
    if (!host) return 1;
    SetWindowLongPtrW(host, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&panel));
    const auto font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    if (!create(panel, host, 20, 0, font, font, [] { returned_to_strategies = true; },
                [](std::string&) { ++save_calls; return true; })) return 1;
    const HWND window = panel.window;
    const auto enable = GetDlgItem(window,kStart);
    if (!enable || panel.worker.joinable() || direct_calls || panel.enable_action ||
        text(window,kStart)!=L"Enable live" || text(window,kRealOrders)!=L"Real orders" ||
        (GetWindowLongPtrW(GetDlgItem(window,kRealOrders),GWL_STYLE)&SS_TYPEMASK)!=SS_CENTER) return 1;
    if (!(GetWindowLongPtrW(GetDlgItem(window, kSettings), GWL_STYLE) & ES_READONLY)) return 1;
    const auto click = [&](int id) { SendDlgItemMessageW(window, id, BM_CLICK, 0, 0); };
    const auto check_box = [&](int id) { SendDlgItemMessageW(window, id, BM_CLICK, 0, 0); };
    const auto cue = [&](int id) {
        wchar_t value[64]{};
        SendDlgItemMessageW(window,id,EM_GETCUEBANNER,reinterpret_cast<WPARAM>(value),std::size(value));
        return std::wstring(value);
    };
    const auto check_tips = [&](bool zh) {
        if (!panel.limit_tips || std::size(limit_tips)!=12 ||
            SendMessageW(panel.limit_tips,TTM_GETTOOLCOUNT,0,0)!=static_cast<LRESULT>(std::size(limit_tips))) return false;
        for (const auto& tip:limit_tips) {
            TOOLINFOW info{};
            info.cbSize=sizeof(info);
            info.hwnd=window;
            info.uId=reinterpret_cast<UINT_PTR>(GetDlgItem(window,tip.id));
            info.uFlags=TTF_IDISHWND;
            wchar_t buffer[128]{};
            info.lpszText=buffer;
            SendMessageW(panel.limit_tips,TTM_GETTEXTW,std::size(buffer),reinterpret_cast<LPARAM>(&info));
            if (std::wstring(buffer)!=(zh ? tip.zh : tip.en)) return false;
        }
        return true;
    };
    const auto pump = [&](auto ready) {
        const auto deadline = GetTickCount64() + 3000;
        while (!ready() && GetTickCount64() < deadline) {
            MSG message{};
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
            Sleep(1);
        }
        return ready();
    };
    click(kStart);
    bool ok = GetParent(window) == host && !panel.worker.joinable() && !IsWindowEnabled(GetDlgItem(window, kStop));
    if (!check_tips(false) || cue(kAmount)!=L"Required" || !text(window,kAmount).empty() ||
        text(window,kOrderLimits)!=L"Order limits" || text(window,kTradeLimits)!=L"Trade limits" ||
        text(window,kRanking)!=L"Stock ranking" || text(window,kFreshTop)!=L"Use recent quotes only" ||
        text(window,kUseOrderCap)!=L"Same as order total") {
        std::cerr<<"English limit captions or hints failed\n"; return 1;
    }
    const int optional_limits[]={kMaxPrice,kMaxMove,kFillUsd,kFillShares,kFillSymbols};
    for (int id:optional_limits)
        ok=ok && cue(id)==L"No limit" && text(window,id).empty();
    ok = ok && !checked(window,kFreshTop) && text(window,kMaxPrice).empty() &&
        !GetDlgItem(window,kReserve) && !GetDlgItem(window,kAuctionExit) && IsWindowEnabled(GetDlgItem(window,kExitSetup)) && !GetDlgItem(window,kExitDiagnostics);
    ok = ok && !checked(window,kOpenMoo) && !checked(window,kOpenLoo) && !checked(window,kCloseMoc) && !checked(window,kCloseLoc) &&
        !IsWindowEnabled(GetDlgItem(window,kOpenMoo)) && !IsWindowEnabled(GetDlgItem(window,kCloseMoc));
    for (int id : {kFillUsd,kFillShares,kFillSymbols})
        ok = ok && IsWindowEnabled(GetDlgItem(window,id)) && text(window,id).empty();
    // No optional cancellation by default. Linking must be deliberate, reversible
    // and independent of price per share, shares and symbol limits.
    std::vector<std::wstring> risk;
    SetDlgItemTextW(window,kAmount,L"50");
    SetDlgItemTextW(window,kMaxPrice,L"10");
    const auto notes_fit=[&] {
        for (const auto caption : {L"Run total ($)",L"Fill total ($)",L"Per share ($)"}) {
            const auto label=panel_language::translate(caption);
            const HWND field=FindWindowExW(window,nullptr,L"Static",label.c_str());
            RECT bounds{},need{};
            if (!field || !GetWindowRect(field,&bounds)) return false;
            const auto dc=GetDC(field);
            const auto previous=SelectObject(dc,panel.label);
            DrawTextW(dc,label.c_str(),-1,&need,DT_NOPREFIX|DT_CALCRECT|DT_SINGLELINE);
            SelectObject(dc,previous);
            ReleaseDC(field,dc);
            if (need.right>bounds.right-bounds.left || need.bottom>bounds.bottom-bounds.top) {
                std::cerr<<"USD label clipped: "<<need.right<<"x"<<need.bottom<<"\n"; return false;
            }
        }
        RECT last{};
        for (const int id : {kBudgetTop,kBudgetHint,kLimitAction,kLimitWarning}) {
            const HWND field=GetDlgItem(window,id);
            RECT bounds{},need{};
            if (!field || !GetWindowRect(field,&bounds) || bounds.top<last.bottom) return false;
            const HDC dc=GetDC(field);
            const auto previous=SelectObject(dc,reinterpret_cast<HFONT>(SendMessageW(field,WM_GETFONT,0,0)));
            DrawTextW(dc,text(window,id).c_str(),-1,&need,DT_NOPREFIX|DT_CALCRECT|DT_SINGLELINE);
            SelectObject(dc,previous);
            ReleaseDC(field,dc);
            if (need.right+(id==kBudgetTop ? 26 : 0)>bounds.right-bounds.left || need.bottom>bounds.bottom-bounds.top) {
                std::cerr<<"Limit note clipped: "<<id<<" "<<need.right<<"x"<<need.bottom<<"\n"; return false;
            }
            last=bounds;
        }
        return true;
    };
    // Reproduce the two totals at ten shares. Typing a decimal through the
    // edit control must update the preview without changing any other limit.
    SetDlgItemTextW(window,kEntryShares,L"10");
    SetDlgItemTextW(window,kMaxPrice,L"");
    const auto shows=[&](const wchar_t* expected) {
        return text(window,kBudgetHint).find(expected)!=std::wstring::npos && notes_fit();
    };
    if (!shows(L"$50.00 total / 10 shares = $5.00/share")) return 1;
    SetDlgItemTextW(window,kAmount,L"500");
    if (!shows(L"$500.00 total / 10 shares = $50.00/share")) return 1;
    const auto type_limit=[&](int id,const std::wstring& value) {
        SendDlgItemMessageW(window,id,EM_SETSEL,0,-1);
        for (const auto c : value) SendDlgItemMessageW(window,id,WM_CHAR,c,1);
    };
    type_limit(kAmount,L"50.25");
    if (text(window,kAmount)!=L"50.25" || !shows(L"$50.25 total / 10 shares = $5.025/share")) return 1;
    type_limit(kMaxPrice,L"4.99");
    if (!shows(L"Price cap: $4.99/share") || text(window,kAmount)!=L"50.25") return 1;
    SetDlgItemTextW(window,kAmount,L"");
    SetDlgItemTextW(window,kMaxPrice,L"50");
    if (!shows(L"$50.00/share x 10 shares = $500.00") || !text(window,kAmount).empty()) return 1;
    type_limit(kAmount,L"9999999999.99999999");
    type_limit(kMaxPrice,L"999999.99999999");
    if (!shows(L"Price cap: $999999.99999999/share")) return 1;
    SetDlgItemTextW(window,kEntryShares,L"100");
    SetDlgItemTextW(window,kAmount,L"50");
    SetDlgItemTextW(window,kMaxPrice,L"10");
    // R51 close scenario: $50 / 100, independent 50-share post-fill cap, no exits.
    SetDlgItemTextW(window,kFillShares,L"50");
    if (checked(window,kBudgetTop) || text(window,kBudgetTop)!=L"Rank within budget" ||
        text(window,kBudgetHint).find(L"$0.50/share")==std::wstring::npos ||
        text(window,kBudgetHint).find(L"Top N first")==std::wstring::npos ||
        !panel.share_limit_warning || text(window,kLimitAction)!=kShareConflictText || !notes_fit()) return 1;
    check_box(kBudgetTop);
    SetDlgItemTextW(window,kMaxPrice,L"0.34567891");
    if (text(window,kBudgetHint).find(L"$0.34567891/share")==std::wstring::npos ||
        text(window,kBudgetHint).find(L"Lower ranks")==std::wstring::npos ||
        text(window,kEntryShares)!=L"100" || text(window,kFillShares)!=L"50" || !notes_fit()) return 1;
    SetDlgItemTextW(window,kMaxPrice,L"0.345678911");
    if (text(window,kBudgetHint).find(L"eight decimals")==std::wstring::npos) return 1;
    SetDlgItemTextW(window,kMaxPrice,L"");
    SetDlgItemTextW(window,kEntryShares,L"300");
    if (text(window,kBudgetHint).find(L"$0.16666666/share")==std::wstring::npos) return 1;
    SetDlgItemTextW(window,kEntryShares,L"5001");
    if (text(window,kBudgetHint).find(L"No entry fits")==std::wstring::npos) return 1;
    SetDlgItemTextW(window,kEntryShares,L"100");
    SetDlgItemTextW(window,kMaxPrice,L"10");
    panel_language::simplified_chinese=true;
    refresh_language(panel);
    if (text(window,kBudgetTop)!=L"\u53ea\u5728\u9884\u7b97\u5185\u6392\u540d" || !checked(window,kBudgetTop) ||
        text(window,kBudgetHint).find(L"$0.50")==std::wstring::npos ||
        text(window,kBudgetHint).find(L"\u53ef\u9012\u8865")==std::wstring::npos ||
        text(window,kLimitAction).find(L"\u4e0d\u4f1a\u7f29\u5355")==std::wstring::npos || !notes_fit() ||
        panel_language::translate("Order budget")!=L"\u4e0b\u5355\u9884\u7b97" ||
        panel_language::translate("Entry skips (row checks): budget=123 near expiry=34 stale=5 outside Top N=7 rank busy=8 replaced=9")!=
            L"\u8df3\u8fc7\u8fdb\u573a\uff08\u6309\u884c\u68c0\u67e5\u6b21\u6570\uff09\uff1a\u8d85\u9884\u7b97=123 \u5373\u5c06\u8fc7\u671f=34 \u5df2\u8fc7\u671f=5 \u6392\u540d\u5728\u524d N \u540d\u5916=7 \u6392\u540d\u66f4\u65b0\u4e2d=8 \u62a5\u4ef7\u5df2\u66f4\u65b0=9" ||
        panel_language::translate("QUOTE EXPIRED: TEST.NQ / Not sent. Day claim kept. Checking other symbols.")!=
            L"\u62a5\u4ef7\u5df2\u8fc7\u671f\uff1aTEST.NQ / \u672a\u53d1\u9001\u3002\u4fdd\u7559\u5f53\u65e5\u9632\u91cd\u8bb0\u5f55\u3002\u7ee7\u7eed\u68c0\u67e5\u5176\u4ed6\u80a1\u7968\u3002") return 1;
    panel_language::simplified_chinese=false;
    refresh_language(panel);
    check_box(kBudgetTop);
    SetDlgItemTextW(window,kFillShares,L"");
    if (panel.share_limit_warning || text(window,kLimitAction)!=kLimitActionText) return 1;
    ok=ok && !checked(window,kUseOrderCap) && add_run_controls(panel,risk) && risk.empty();
    check_box(kUseOrderCap);
    ok=ok && !IsWindowEnabled(GetDlgItem(window,kFillUsd)) && text(window,kFillUsd)==L"50" &&
       add_run_controls(panel,risk) && risk==std::vector<std::wstring>{L"--fill-usd",L"50"};
    check_box(kUseOrderCap);
    ok=ok && IsWindowEnabled(GetDlgItem(window,kFillUsd)) && text(window,kFillUsd).empty();
    SetDlgItemTextW(window,kFillUsd,L"22");
    SetDlgItemTextW(window,kFillShares,L"10");
    SetDlgItemTextW(window,kFillSymbols,L"5");
    check_box(kUseOrderCap);
    SetDlgItemTextW(window,kAmount,L"60");
    panel_language::simplified_chinese=true;
    refresh_language(panel);
    if (!check_tips(true) || cue(kAmount)!=L"\u5fc5\u586b" || cue(kFillUsd)!=L"\u5df2\u5173\u8054" || cue(kFillShares)!=L"\u4e0d\u9650" ||
        text(window,kOrderLimits)!=L"\u4e0b\u5355\u4e0a\u9650" || text(window,kTradeLimits)!=L"\u6210\u4ea4\u4e0a\u9650" ||
        text(window,kRanking)!=L"\u80a1\u7968\u6392\u540d" || text(window,kFreshTop)!=L"\u53ea\u7528\u6700\u65b0\u884c\u60c5\u6392\u540d" ||
        text(window,kBudgetHint).find(L"$0.60")==std::wstring::npos ||
        !checked(window,kUseOrderCap) || text(window,kFillUsd)!=L"60" || IsWindowEnabled(GetDlgItem(window,kFillUsd))) {
        std::cerr<<"Chinese limit captions, hints or linked amount failed\n"; return 1;
    }
    panel_language::simplified_chinese=false;
    refresh_language(panel);
    risk.clear();
    ok=ok && text(window,kMaxPrice)==L"10" && text(window,kFillUsd)==L"60" && add_run_controls(panel,risk) &&
       risk==std::vector<std::wstring>{L"--fill-usd",L"60",L"--fill-shares",L"10",L"--fill-symbols",L"5"};
    active(panel,true);
    ok=ok && !IsWindowEnabled(GetDlgItem(window,kUseOrderCap)) && !IsWindowEnabled(GetDlgItem(window,kAmount));
    active(panel,false);
    ok=ok && !IsWindowEnabled(GetDlgItem(window,kFillUsd));
    SetDlgItemTextW(window,kFillUsd,L"999");
    risk.clear();
    ok=ok && !add_run_controls(panel,risk) && risk.empty();
    for (auto invalid : {L"",L"0",L"1.000000001",L"1.",L"-2",L"1,5"}) {
        SetDlgItemTextW(window,kAmount,invalid);
        ok=ok && !add_run_controls(panel,risk) && risk.empty();
    }
    SetDlgItemTextW(window,kAmount,L"1.50");
    ok=ok && !IsWindowEnabled(GetDlgItem(window,kFillUsd)) && text(window,kFillUsd)==L"1.50" &&
       add_run_controls(panel,risk) &&
       risk==std::vector<std::wstring>{L"--fill-usd",L"1.50",L"--fill-shares",L"10",L"--fill-symbols",L"5"};
    check_box(kUseOrderCap);
    ok=ok && text(window,kFillUsd)==L"22" && IsWindowEnabled(GetDlgItem(window,kFillUsd));
    type_limit(kFillUsd,L".75");
    risk.clear();
    ok=ok && add_run_controls(panel,risk) &&
       risk==std::vector<std::wstring>{L"--fill-usd",L".75",L"--fill-shares",L"10",L"--fill-symbols",L"5"};
    for (const auto id : {kFillShares,kFillSymbols}) {
        const auto saved=text(window,id);
        SetDlgItemTextW(window,id,L"1.5");
        risk.clear();
        ok=ok && !add_run_controls(panel,risk);
        SetDlgItemTextW(window,id,saved.c_str());
    }
    for (int id : {kFillUsd,kFillShares,kFillSymbols}) SetDlgItemTextW(window,id,L"");
    SetDlgItemTextW(window,kAmount,L"");
    SetDlgItemTextW(window,kMaxPrice,L"");
    const auto original_path = text(window, kSettings);
    ok = ok && text(window, kEntryShares) == L"100" && IsWindowEnabled(GetDlgItem(window, kEntrySave));
    click(kEntrySave);
    SetDlgItemTextW(window, kSettings, L"C:\\Fixture\\another-strategy.ini");
    ok = ok && save_calls == 1 && !IsWindowEnabled(GetDlgItem(window, kEntryShares)) &&
        !IsWindowEnabled(GetDlgItem(window, kEntrySave));
    click(kEntrySave);
    SetDlgItemTextW(window, kSettings, original_path.c_str());
    ok = ok && save_calls == 1 && IsWindowEnabled(GetDlgItem(window, kEntryShares));
    wchar_t temp[MAX_PATH]{};
    const auto temp_length = GetTempPathW(MAX_PATH, temp);
    if (!temp_length || temp_length >= MAX_PATH) return 1;
    panel.directory = std::filesystem::path(temp) / (L"imbalance_blacklist_ui_" +
        std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(GetTickCount64()));
    if (!CreateDirectoryW(panel.directory.c_str(), nullptr)) return 1;
    const auto blacklist_path = panel.directory / symbol_blacklist::kFileName;
    const auto strategy_path = panel.directory / L"exit-preview-test.ini";
    preview_config::Config config;
    config.strategies.front().absolute = "0.5";
    config.strategies.front().filter.market = "NASDAQ";
    std::string config_error;
    if (!preview_config::save(strategy_path.wstring(), config, config_error)) return 1;
    SetDlgItemTextW(window, kSettings, strategy_path.c_str());
    const auto choose_route=[&](int id,int index) {
        const auto combo=GetDlgItem(window,id);
        SendMessageW(combo,CB_SETCURSEL,index,0);
        SendMessageW(window,WM_COMMAND,MAKEWPARAM(id,CBN_SELCHANGE),reinterpret_cast<LPARAM>(combo));
    };
    for (const auto& market : kMarkets) {
        const auto combo=GetDlgItem(window,market.route);
        ok=ok && (GetWindowLongPtrW(combo,GWL_STYLE)&3)==CBS_DROPDOWNLIST &&
           SendMessageW(combo,CB_GETCOUNT,0,0)==5 && SendMessageW(combo,CB_GETCURSEL,0,0)==0 &&
           text(window,market.route)==L"None" && !route_index(window,market.route);
    }
    ok = ok && !selected_route(panel) && IsWindowEnabled(GetDlgItem(window,kNasdaqRoute)) &&
        !IsWindowEnabled(GetDlgItem(window,kNyseRoute)) && !IsWindowEnabled(GetDlgItem(window,kAmexRoute)) &&
        text(window,kRouteLabel)==L"Entry route" && text(window,kNasdaqLabel)==L"NASDAQ";
    choose_route(kNasdaqRoute,3);
    ok=ok && selected_route(panel)=="EDGX_ROUT" && text(window,kNasdaqRoute)==L"EDGX / ROUT";
    SendDlgItemMessageW(window,kNasdaqRoute,WM_MOUSEWHEEL,MAKEWPARAM(0,WHEEL_DELTA),0);
    ok=ok && selected_route(panel)=="EDGX_ROUT";
    choose_route(kNasdaqRoute,4);
    ok=ok && selected_route(panel)=="NSDQ_NSDQ" && text(window,kNasdaqRoute)==L"NSDQ / NSDQ";
    choose_route(kNasdaqRoute,-1);
    ok=ok && !selected_route(panel) && !IsWindowEnabled(GetDlgItem(window,kStart));
    choose_route(kNasdaqRoute,1);
    ok = ok && selected_route(panel) == "ARCA_ARCX" && !fake_started;
    click(kRouteCheck);
    ok = ok && panel.worker.joinable() && !IsWindowEnabled(GetDlgItem(window, kStart)) &&
        !IsWindowEnabled(GetDlgItem(window,kNasdaqRoute));
    if (!pump([&] { return !panel.worker.joinable(); })) return 1;
    ok = ok && route_read_only && !fake_started && selected_route(panel) == "ARCA_ARCX" &&
        text(window, kLogPath).find(L"route-check.jsonl") != std::wstring::npos;
    config.strategies.front().filter.market = "NYSE";
    if (!preview_config::save(strategy_path.wstring(), config, config_error)) return 1;
    ok = ok && !capture_strategy(panel, config_error) && !route_index(window,kNyseRoute) &&
        !IsWindowEnabled(GetDlgItem(window,kNasdaqRoute)) && !route_index(window,kNasdaqRoute) &&
        IsWindowEnabled(GetDlgItem(window,kNyseRoute));
    choose_route(kNyseRoute,1);
    ok = ok && selected_route(panel) == "ARCA_ARCX";
    choose_route(kNyseRoute,2);
    ok = ok && selected_route(panel) == "EDGA_ROUT";
    config.strategies.front().filter.market = "NASDAQ+NYSE+AMEX";
    if (!preview_config::save(strategy_path.wstring(), config, config_error)) return 1;
    click(kRouteCheck);
    ok = ok && !panel.worker.joinable() && !selected_route(panel) &&
        !route_index(window,kNasdaqRoute) && !route_index(window,kNyseRoute) && !route_index(window,kAmexRoute) &&
        IsWindowEnabled(GetDlgItem(window,kNasdaqRoute)) && !IsWindowEnabled(GetDlgItem(window,kStart));
    choose_route(kNasdaqRoute,1);
    choose_route(kNyseRoute,2);
    ok = ok && !selected_route(panel) && !IsWindowEnabled(GetDlgItem(window,kRouteCheck));
    choose_route(kAmexRoute,2);
    ok = ok && selected_route(panel) == "NASDAQ:ARCA_ARCX,NYSE:EDGA_ROUT,AMEX:EDGA_ROUT" &&
        capture_strategy(panel,config_error) && IsWindowEnabled(GetDlgItem(window,kStart)) &&
        IsWindowEnabled(GetDlgItem(window,kRouteCheck));
    choose_route(kAmexRoute,4);
    choose_route(kNyseRoute,3);
    ok = ok && selected_route(panel)=="NASDAQ:ARCA_ARCX,NYSE:EDGX_ROUT,AMEX:NSDQ_NSDQ";
    panel_language::simplified_chinese=true;
    refresh_language(panel);
    ok = ok && selected_route(panel)=="NASDAQ:ARCA_ARCX,NYSE:EDGX_ROUT,AMEX:NSDQ_NSDQ";
    panel_language::simplified_chinese=false;
    refresh_language(panel);
    route_read_only = false;
    click(kRouteCheck);
    ok = ok && panel.worker.joinable() && !IsWindowEnabled(GetDlgItem(window,kNyseRoute)) &&
        !IsWindowEnabled(GetDlgItem(window,kAmexRoute)) && !IsWindowEnabled(GetDlgItem(window,kExitSetup));
    if (!pump([&] { return !panel.worker.joinable(); })) return 1;
    ok = ok && route_read_only && !fake_started;

    check_box(kOpen);
    check_box(kClose);
    for (const auto& row : kMarkets) {
        for (int id : {row.moo,row.loo,row.moc,row.loc}) {
            const auto field = GetDlgItem(window,id);
            ok = ok && IsWindowEnabled(field) && !checked(window,id) &&
                (GetWindowLongPtrW(field,GWL_STYLE) & BS_TYPEMASK) == BS_AUTOCHECKBOX;
        }
    }
    mock_exit_read=fake_exits;
    hold_probe=true;
    check_box(kCloseLoc);
    check_box(kCloseMoc);
    check_box(kCloseMoc);
    ok=ok && exit_busy(panel) && !IsWindowEnabled(GetDlgItem(window,kStart)) &&
       !IsWindowEnabled(GetDlgItem(window,kRouteCheck)) && text(window,kExitHint).find(L"Reading PPro8")==0;
    click(kStart);
    click(kRouteCheck);
    hold_probe=false;
    if (!pump([&] { return !exit_busy(panel); })) return 1;
    ok=ok && exit_calls==1 && probe_thread!=GetCurrentThreadId() && !panel.worker.joinable() && !fake_started &&
        text(window,kExitHint).find(L"NASDAQ.LOC")==0 && text(window,kExitHint).find(L"Sell->Short")!=std::wstring::npos &&
        !IsWindowEnabled(GetDlgItem(window,kStart));
    const auto pick=[&](Pick action,int setup=kExitSetup) {
        ExitFixture choice{action};
        if (!SetPropW(host,L"ExitFixture",&choice) || !SetTimer(host,5,30,drive_exit_setup)) return false;
        click(setup);
        KillTimer(host,5);
        RemovePropW(host,L"ExitFixture");
        return choice.passed && !panel.exit_dialog;
    };
    // Only a saved, short-only filter can use a BC Nasdaq LOC after a DAY or IOC entry.
    {
        auto& strategy=config.strategies.front();
        const auto save_side=[&](const char* side) {
            strategy.filter.side=side;
            return preview_config::save(strategy_path.wstring(),config,config_error);
        };
        const auto enabled=[&]{return IsWindowEnabled(enable) && !panel.exit_issue;};
        if (text(window,kExitHint).find(L"Any/Buy needs ordinary Sell")==std::wstring::npos) return 1;
        strategy.shares="10";
        if (!save_side("S")) return 1;
        refresh_routes(panel);
        SetDlgItemTextW(window,kFillShares,L"10");
        if (!enabled() || !panel.share_limit_warning || !capture_strategy(panel,config_error) ||
            text(window,kLimitAction).find(L"One full entry")==std::wstring::npos ||
            text(window,kExitHint).find(L"Short entries only; LOC Buy to cover")==std::wstring::npos) return 1;
        panel_language::simplified_chinese=true;
        refresh_language(panel);
        if (!enabled() || text(window,kExitHint).find(L"\u4ec5\u9650\u5356\u7a7a\u8fdb\u573a")==std::wstring::npos ||
            text(window,kLimitAction).find(L"\u80a1\u6570\u4e0a\u9650")==std::wstring::npos) return 1;
        panel_language::simplified_chinese=false;
        refresh_language(panel);
        SetDlgItemTextW(window,kFillShares,L"11");
        if (panel.share_limit_warning || text(window,kLimitAction)!=kLimitActionText) return 1;
        SetDlgItemTextW(window,kFillShares,L"9");
        if (!panel.share_limit_warning) return 1;
        SetDlgItemTextW(window,kFillShares,L"10");
        const auto original=text(window,kCloseWindow);
        SetDlgItemTextW(window,kCloseWindow,L"15:57:55-16:00:00");
        if (enabled() || text(window,kExitHint).find(L"5 s")==std::wstring::npos) return 1;
        SetDlgItemTextW(window,kCloseWindow,L"15:57:54-16:00:00");
        if (!enabled()) return 1;
        SetDlgItemTextW(window,kCloseWindow,L"15:55:00-15:55:05");
        if (enabled() || text(window,kExitHint).find(L"15:55:05")==std::wstring::npos) return 1;
        SetDlgItemTextW(window,kCloseWindow,original.c_str());
        check_box(kCloseMoc);
        if (enabled() || text(window,kExitHint).find(L"MOC + LOC")==std::wstring::npos) return 1;
        check_box(kCloseMoc);
    choose_route(kCloseEntryType,-1);
    if (enabled() || entry_method(window,false)) return 1;
        choose_route(kCloseEntryType,1);
        include_881=true;
        if (!enabled() || !pick(Pick::cover) || !enabled() || exit_calls!=2 || cover_calls) return 1;
        include_881=false;
        auto& scan=panel.exit_probe->data;
        const auto original_scan=scan;
        scan.generation.clear();
        exit_hint(panel);
        if (enabled()) return 1;
        scan=original_scan;
        scan.candidates[3].front().buy+=L" CHANGED";
        exit_hint(panel);
        if (enabled()) return 1;
        scan=original_scan;
        exit_hint(panel);
        expected_cover_snapshot=preview_config::encode(config);
        arguments_ok=false;
        SetDlgItemTextW(window,kAmount,L"500");
        click(kStart);
        if (!pump([&]{return !panel.worker.joinable();}) || !arguments_ok || cover_calls!=1 || direct_calls ||
            !enabled() || text(window,kFillShares)!=L"10") return 1;
        // Between preview and the button click, the file is no longer short-only.
        if (!save_side("B")) return 1;
        click(kStart);
        if (enabled() || panel.worker.joinable() || !panel.snapshot.empty() || cover_calls!=1 || direct_calls ||
            text(window,kExitHint).find(L"Any/Buy needs ordinary Sell")==std::wstring::npos) return 1;
        expected_cover_snapshot.clear();
        SetDlgItemTextW(window,kAmount,L"");
        SetDlgItemTextW(window,kFillShares,L"");
        choose_route(kCloseEntryType,0);
        strategy.shares="100";
        for (const auto* side : {"N",""}) {
            if (!save_side(side)) return 1;
            refresh_routes(panel);
            if (enabled() || panel.share_limit_warning) return 1;
        }
    }
    for (const auto* state : {"no_buy","unbound","missing","ambiguous","invalid","preset_only","preset_many","unknown"}) {
        auto& scan=panel.exit_probe->data;
        scan.rows[3][0]=L"MOCK Sell TEST LOC";
        scan.status[3]=state;
        exit_hint(panel);
        click(kStart);
        if (!panel.exit_issue || panel.worker.joinable() || IsWindowEnabled(GetDlgItem(window,kStart))) return 1;
    }
    panel.exit_probe->success=false;
    panel_language::simplified_chinese=true;
    for (const auto* state : {"profile","changed","unavailable"}) {
        panel.exit_probe->data.error=state;
        refresh_language(panel);
        ok=ok && text(window,kExitSetup)==L"\u5e73\u4ed3 1..." &&
            text(window,kExitHint).find(L"\u91cd\u65b0\u8bfb\u53d6")!=std::wstring::npos && panel.exit_issue;
    }
    panel_language::simplified_chinese=false;
    refresh_language(panel);
    ExitFixture viewer;
    if (!SetPropW(host,L"ExitFixture",&viewer) || !SetTimer(host,5,30,drive_exit_setup)) return 1;
    click(kExitSetup);
    KillTimer(host,5);
    RemovePropW(host,L"ExitFixture");
    if (!viewer.passed || exit_calls!=4 || panel.exit_issue || panel.worker.joinable() || panel.exit_dialog ||
        !IsWindowEnabled(GetDlgItem(window,kStart))) {
        std::cerr << "Auction class selection failed, reads=" << exit_calls << "\n";
        return 1;
    }
    if (!pick(Pick::cancel) || panel.exit_probe->data.classes[1]!="882" ||
        panel.exit_probe->data.classes[10]!="794" || panel.exit_issue) return 1;
    {
        auto pins=*panel.exit_picks;
        auto changed=panel.exit_probe->data;
        changed.candidates[1].erase(changed.candidates[1].begin());
        changed.candidates[3][0].source="preset";
        changed.candidates[10][1].buy+=L" CHANGED";
        pins.resolve(changed);
        for (int n : {1,3,10})
            if (!changed.classes[n].empty() || changed.status[n]!="unselected") return 1;
    }
    check_box(kNyMoo);
    check_box(kNyLoo);
    ok=ok && panel.exit_issue && text(window,kExitHint).find(L"NYSE.LOO")==0;
    check_box(kNyMoo);
    check_box(kNyLoo);

    for (int id : {kOpenMoo,kOpenLoo,kCloseMoc,kAmMoc,kNyLoo}) check_box(id);
    std::vector<std::wstring> flags;
    std::vector<auto_live_runtime::WindowChoice> windows;
    ok=ok && capture_windows(panel,windows) && windows.size()==2 &&
        windows.front().exits=="NASDAQ:MOO+LOO,NYSE:LOO" && windows.back().exits=="NASDAQ:MOC+LOC,AMEX:MOC";
    choose_route(kNyseRoute,0);
    ok = ok && route_index(window,kNasdaqRoute)==1 && route_index(window,kAmexRoute)==4 && !selected_route(panel);
    check_box(kOpen);
    ok = ok && !checked(window,kOpenMoo) && !checked(window,kOpenLoo) && !checked(window,kNyLoo) &&
        checked(window,kAmMoc) && checked(window,kCloseMoc);
    CheckDlgButton(window,kOpenLoo,BST_CHECKED);
    flags.clear();
    ok = ok && !capture_windows(panel,windows);
    check_box(kClose);
    {
        auto four=config;
        four.strategies.resize(5);
        four.strategies.back().filter.market="NYSE";
        for (size_t i=0;i<4;++i) {
            auto& strategy=four.strategies[i];
            strategy.filter.market="NASDAQ";
            strategy.filter.side=(i%2 ? "S" : "B");
            strategy.shares=std::to_string(i+1);
        }
        if (!preview_config::save(strategy_path.wstring(),four,config_error)) return 1;
        refresh_routes(panel);
        missing_sell=true;
        include_881=true;
        choose_route(kNasdaqRoute,1);
        for (const auto& slot:kSlots) {
            SetDlgItemTextW(window,slot.time,L"");
            check_box(slot.enabled);
            choose_route(slot.preset(),slot.index);
            choose_route(slot.method,slot.index%2);
            if (slot.index) choose_route(slot.route(kMarkets[0]),slot.index+1);
            check_box(slot.exit_id(kMarkets[0],slot.second()));
            if (text(window,slot.time)!=slot.initial || text(window,slot.detail()).empty()) return 1;
        }
        if (!pump([&]{return !exit_busy(panel);}) || !panel.exit_issue || !panel.second_exit_issue ||
            text(window,kExitHint).find(L"Open 2")==std::wstring::npos) return 1;
        if (!pick(Pick::late,kExitSetup2)) return 1;
        if (panel.exit_issue || !panel.second_exit_picks || !panel.exit_picks ||
            panel.exit_picks->picked[1] || panel.exit_picks->picked[3] ||
            !panel.second_exit_picks->picked[1] || !panel.second_exit_picks->picked[3] ||
            !IsWindowEnabled(GetDlgItem(window,kStart))) return 1;
        panel_language::simplified_chinese=true;
        refresh_language(panel);
        if (text(window,kExitSetup2)!=L"\u5e73\u4ed3 2..." || !capture_windows(panel,windows) ||
            windows.size()!=4 || windows[3].preset!=3 || windows[3].exits!="LOC") return 1;
        panel_language::simplified_chinese=false;
        refresh_language(panel);
        {
            // Browse across markets using the native dropdown. A highlight is
            // not a decision to turn the second period's LOC into a manual exit.
            const auto& slot=kSlots[3];
            const auto combo=GetDlgItem(window,slot.preset());
            const int loc=slot.exit_id(kMarkets[0],true);
            for (bool cancel:{false,true}) {
                SendMessageW(combo,CB_SHOWDROPDOWN,TRUE,0);
                SendMessageW(combo,WM_KEYDOWN,VK_DOWN,1);
                if (slot_market(panel,slot)!="NYSE" || !checked(window,loc)) return 1;
                if (!cancel) SendMessageW(combo,WM_KEYDOWN,VK_UP,1);
                SendMessageW(combo,WM_KEYDOWN,cancel ? VK_ESCAPE : VK_RETURN,1);
                if (slot_market(panel,slot)!="NASDAQ" || !checked(window,loc) || !IsWindowEnabled(enable) ||
                    !capture_windows(panel,windows) || windows.size()!=4 || windows[3].exits!="LOC" ||
                    windows[3].preset!=3 || windows[3].method!="IOC") return 1;
            }
            choose_route(slot.preset(),4);
            choose_route(slot.route(kMarkets[1]),2);
            if (!checked(window,loc) || !IsWindowEnabled(GetDlgItem(window,loc)) ||
                !panel.exit_issue || IsWindowEnabled(enable) || capture_windows(panel,windows) ||
                text(window,kExitHint).find(L"NASDAQ.LOC   Close 2")!=0) return 1;
            click(kStart);
            if (panel.worker.joinable()) return 1;
            panel_language::simplified_chinese=true;
            refresh_language(panel);
            if (text(window,kExitHint).find(L"\u5e73\u4ed3\u5e02\u573a")==std::wstring::npos) return 1;
            panel_language::simplified_chinese=false;
            refresh_language(panel);
            choose_route(slot.preset(),3);
            if (panel.exit_issue || !IsWindowEnabled(enable) || !checked(window,loc)) return 1;
            choose_route(slot.preset(),4);
            check_box(loc);
            if (checked(window,loc) || IsWindowEnabled(GetDlgItem(window,loc)) ||
                panel.exit_issue || !IsWindowEnabled(enable)) return 1;
            choose_route(slot.preset(),3);
            check_box(loc);
            if (!checked(window,loc) || panel.exit_issue || !IsWindowEnabled(enable)) return 1;
            std::cout<<"R64 PRESET BROWSE, ESC AND INCOMPATIBLE EXIT BLOCK PASSED (OFFLINE)\n";
        }
        choose_route(kSlots[3].preset(),0);
        if (!panel.exit_issue || IsWindowEnabled(GetDlgItem(window,kStart))) return 1;
        choose_route(kSlots[3].preset(),3);
        SetDlgItemTextW(window,kOpen2Window,L"09:27:59-09:30:00");
        if (capture_windows(panel,windows)) return 1;
        SetDlgItemTextW(window,kOpen2Window,kSlots[1].initial);
        SetDlgItemTextW(window,kAmount,L"500");
        click(kStart);
        if (!pump([&]{return !panel.worker.joinable();}) || !four_captured) return 1;
        check_box(kOpen);
        check_box(kClose);
        if (!capture_windows(panel,windows) || windows.size()!=2 || windows[0].slot!=1 || windows[1].slot!=3 ||
            windows[0].exits!="LOO" || windows[1].exits!="LOC" || checked(window,kOpenMoo) ||
            checked(window,kCloseMoc)) return 1;
        check_box(kOpen2);
        SetDlgItemTextW(window,kClose2Window,L"12:55-13:00");
        const SYSTEMTIME noon{2026,12,3,23,12,0,0,0},afternoon{2026,12,3,23,14,0,0,0};
        if (setup_close_for_click(panel,noon)!=16*3600 || setup_close_for_click(panel,afternoon)!=13*3600) return 1;
        check_box(kClose2);
        if (!pump([&]{return !exit_busy(panel);})) return 1;
        include_881=false;
        SetDlgItemTextW(window,kAmount,L"");
        std::cout<<"FOUR WINDOW UI TESTS PASSED (OFFLINE)\n";
    }
    SetDlgItemTextW(window,kOpenWindow,L"");
    SetDlgItemTextW(window,kCloseWindow,L"");
    for (unsigned mask = 1; mask <= 15; ++mask) {
        config.strategies.front().filter.market = market::selection_name(mask);
        if (!preview_config::save(strategy_path.wstring(), config, config_error)) return 1;
        refresh_routes(panel);
        ok = ok && !selected_route(panel) && !IsWindowEnabled(GetDlgItem(window,kStart)) &&
            !IsWindowEnabled(GetDlgItem(window,kRouteCheck));
        for (const auto& row : kMarkets) {
            const bool allowed = !(mask & market::kUnknown) && (mask & market::selection_mask(row.venue));
            ok = ok && !!IsWindowEnabled(GetDlgItem(window,row.route))==allowed && !route_index(window,row.route);
            if (allowed) choose_route(row.route,2);
        }
        ok = ok && selected_route(panel).has_value() == !(mask & market::kUnknown);
    }
    config.strategies.front().filter.market = "";
    if (!preview_config::save(strategy_path.wstring(), config, config_error)) return 1;
    refresh_routes(panel);
    ok = ok && !route_index(window,kNasdaqRoute) && !selected_route(panel) &&
        !IsWindowEnabled(GetDlgItem(window,kNasdaqRoute)) && !IsWindowEnabled(GetDlgItem(window, kRouteCheck));
    config.strategies.front().filter.market = "NASDAQ";
    if (!preview_config::save(strategy_path.wstring(), config, config_error)) return 1;
    refresh_routes(panel);
    choose_route(kNasdaqRoute,1);

    market::Row quoted;
    quoted.symbol = "FIX.NQ";
    quoted.auction = 99;
    set_exit_reference(panel, &quoted);

    quoted.continuous = 10;
    set_exit_reference(panel, &quoted);
    ok = ok && text(window, kExitReference) == L"FIX.NQ  |  10.0000";
    const std::wstring profile=L"NASDAQ: Cannot identify a supported PPro8 Live profile from the current window";
    SendMessageW(window,kOutput,0,reinterpret_cast<LPARAM>(new std::wstring(profile+L"\n")));
    SendMessageW(window,kOutput,0,reinterpret_cast<LPARAM>(
        new std::wstring(L"METRICS: 0\nORDER REVIEW: Fixture only.\nAUTO LIVE ARMED.\n")));
    panel_language::simplified_chinese = true;
    refresh_language(panel);
    ok = ok && panel_language::translate("Cannot open the live ledger: LOCKED. Check other running instances and file access. Do not delete the ledger.") ==
        L"\u65e0\u6cd5\u6253\u5f00\u5b9e\u76d8\u8d26\u672c\uff1aLOCKED\u3002\u8bf7\u68c0\u67e5\u5176\u4ed6\u8fd0\u884c\u5b9e\u4f8b\u548c\u6587\u4ef6\u8bbf\u95ee\u6743\u9650\u3002\u8bf7\u52ff\u5220\u9664\u8d26\u672c\u3002";
    ok=ok && text(window,kUseOrderCap)==L"\u8ddf\u968f\u4e0b\u5355\u603b\u989d" && text(window,kStrategy)==L"\u6253\u5f00\u7b5b\u9009\u7a97\u53e3..." &&
        text(window,kConsole).find(L"NASDAQ\uff1a\u5f53\u524d\u7a97\u53e3\u65e0\u53ef\u8bc6\u522b\u7684 PPro8 Live \u914d\u7f6e\u3002")!=std::wstring::npos &&
        panel.activity.find(profile)!=std::wstring::npos &&
        panel_language::translate(profile+L".")==panel_language::translate(profile) &&
        panel_language::translate("NYSE: Cannot verify the PPro8 profile or catalog. No order is armed.").find(L"NYSE\uff1a\u65e0\u6cd5\u6838\u5b9e")==0 &&
        panel_language::translate("AMEX: The selected route requires saved Buy and Sell->Short on the same class.").find(L"AMEX\uff1a\u6240\u9009\u8def\u7531")==0 &&
        panel_language::translate("AMEX: external data")==L"AMEX: external data" &&
        panel_language::translate("Buy: MOCK Buy TEST LOC")==L"\u4e70\u5165\u6a21\u677f\uff1aMOCK Buy TEST LOC" &&
        panel_language::translate("NASDAQ MOO+LOO cutoff: 09:29:59 ET. Trading window must exceed the auction exit reserve. No orders armed.").find(L"NASDAQ MOO+LOO \u622a\u6b62\uff1a09:29:59 ET\u3002")==0 &&
        panel_language::translate("Strategy 1 / NASDAQ+NYSE / side B / side DESC")==L"\u7b56\u7565 1 / NASDAQ+NYSE / \u65b9\u5411 B / \u65b9\u5411 \u964d\u5e8f" &&
        panel_language::translate("Cushion: larger of 2% or $0.5 / symbols TEST.NY")==L"\u7f13\u51b2\u53d6\u8f83\u5927\u503c\uff1a2% \u6216 $0.5 / \u80a1\u7968\u7b5b\u9009 TEST.NY" &&
        panel_language::translate("Top 2 / include older quotes / recheck before ordering")==L"\u6392\u540d\u524d 2 \u540d / \u65e7\u884c\u60c5\u4e5f\u53c2\u4e0e\u6392\u540d / \u4e0b\u5355\u524d\u518d\u67e5\u6392\u540d" &&
        panel_language::translate("Trade limits for entries: total ($) 500 / shares off / stocks 3")==L"\u8fdb\u573a\u6210\u4ea4\u4e0a\u9650\uff1a\u603b\u989d\uff08\u7f8e\u5143\uff09500 / \u603b\u80a1\u6570 \u4e0d\u9650 / \u4e0d\u540c\u80a1\u7968\u6570 3" &&
        panel_language::translate("Order total limit ($), including unfilled orders: 500")==L"\u4e0b\u5355\u603b\u989d\u4e0a\u9650\uff08\u7f8e\u5143\uff0c\u542b\u672a\u6210\u4ea4\u8ba2\u5355\uff09\uff1a500" &&
        panel_language::translate("Not armed. Save or import a strategy first.").find(L"\u672a\u542f\u7528\u4e0b\u5355\u3002\u8bf7\u5148")==0 &&
        panel_language::translate("Then LOO until 09:29:50 ET / CntPx + cushion")==L"\u968f\u540e LOO \u53ef\u7528\u81f3 09:29:50 ET / CntPx + \u7f13\u51b2" &&
        panel_language::translate("Price limit per share ($) after cushion: OFF").find(L"\u4e0d\u9650")!=std::wstring::npos;
    panel_language::simplified_chinese = false;
    refresh_language(panel);
    ok=ok && text(window,kConsole).find(profile)!=std::wstring::npos;
    ok = ok && panel.review && text(window,kWarning)==L"ORDER REVIEW: Fixture only." &&
        text(window,kStatus)==L"CHECK POSITION NOW" && text(window,kExitReference)==L"FIX.NQ  |  10.0000";
    using auto_live_runtime::StartOutcome;
    SendMessageW(window, kFinished, 2, static_cast<LPARAM>(StartOutcome::ledger_unavailable));
    ok = ok && text(window,kStatus)==L"CHECK POSITION NOW" && text(window,kWarning)==L"ORDER REVIEW: Fixture only.";
    panel.review = panel.armed = false;
    panel.blocker = "09:30:00 ET";
    SendMessageW(window, kFinished, 2, static_cast<LPARAM>(StartOutcome::window_ended));
    ok = ok && text(window,kStatus)==L"ENTRY WINDOW ENDED" && text(window,kWarning).find(L"09:30:00 ET")!=std::wstring::npos;
    panel.blocker.clear();
    SendMessageW(window,kFinished,2,static_cast<LPARAM>(StartOutcome::clock_offset));
    ok=ok && text(window,kStatus)==L"CHECK CLOCK" && text(window,kWarning).find(L"Sync time")!=std::wstring::npos;
    SendMessageW(window,kFinished,2,static_cast<LPARAM>(StartOutcome::clock_step));
    ok=ok && text(window,kWarning).find(L"clock changed")!=std::wstring::npos;
    SendMessageW(window,kFinished,2,static_cast<LPARAM>(StartOutcome::clock_unverified));
    ok=ok && text(window,kWarning).find(L"UDP 123")!=std::wstring::npos;
    SendMessageW(window, kFinished, 2, static_cast<LPARAM>(StartOutcome::ledger_unavailable));
    ok = ok && text(window,kStatus)==L"LEDGER UNAVAILABLE" && !panel.owns_feed;
    panel.outcome = StartOutcome::none;
    panel.captions.set(GetDlgItem(window,kWarning),L"");

    const auto main_ini = panel.directory / L"preview_settings.ini";
    panel.reload_settings = [] {};
    panel.screen_config = [](std::string& encoded, std::string&) {
        encoded = "UNSAVED"; return true;
    };
    if (!import_settings(panel, strategy_path, config_error)) return 1;
    ok = ok && uses_main_strategy(panel) && !route_index(window,kNasdaqRoute) && checked(window, kRerank) &&
        !IsWindowEnabled(GetDlgItem(window,kRerank)) &&
        !capture_strategy(panel, config_error) && panel.snapshot.empty();
    panel.screen_config = [](std::string& encoded, std::string&) {
        preview_config::Config saved;
        saved.strategies.front().absolute = "0.5";
        saved.strategies.front().filter.market = "NASDAQ";
        encoded = preview_config::encode(saved);
        return true;
    };
    ok = ok && capture_strategy(panel, config_error) && !panel.snapshot.empty();
    {
        // A changed on-screen side cannot upgrade an Any file, or inherit stale short eligibility.
        CheckDlgButton(window,kClose,BST_CHECKED);
        CheckDlgButton(window,kCloseLoc,BST_CHECKED);
        panel.main_short_only=[] {return true;};
        if (Auctions(panel).cover_allowed || !Auctions(panel).side_mismatch) return 1;
        auto saved=config;
        saved.strategies.front().filter.side="S";
        if (!preview_config::save(main_ini.wstring(),saved,config_error)) return 1;
        refresh_routes(panel);
        if (!pump([&]{return !exit_busy(panel);}) || !Auctions(panel).cover_allowed ||
            capture_strategy(panel,config_error)) return 1;
        panel.main_short_only=[] {return false;};
        if (Auctions(panel).cover_allowed || !Auctions(panel).side_mismatch) return 1;
        panel.main_short_only=nullptr;
        if (Auctions(panel).cover_allowed) return 1;
        CheckDlgButton(window,kClose,BST_UNCHECKED);
        CheckDlgButton(window,kCloseLoc,BST_UNCHECKED);
        if (!preview_config::save(main_ini.wstring(),config,config_error)) return 1;
        refresh_routes(panel);
        if (!capture_strategy(panel,config_error)) return 1;
    }
    std::cout << "SHORT ONLY LOC EXIT AND SHARE CAP UI PASSED (OFFLINE)\n";
    quoted.auction = 10;
    set_exit_reference(panel,&quoted);
    SetDlgItemTextW(window,kEntryPct,L"2");
    SetDlgItemTextW(window,kEntryAbsolute,L"0.5");
    ok = ok && text(window,kEntryNote).find(L"10.20") != std::wstring::npos &&
        text(window,kEntryNote).find(L"9.80") != std::wstring::npos;
    quoted.auction = 11;
    set_exit_reference(panel,&quoted);
    ok = ok && text(window,kEntryNote).find(L"11.22") != std::wstring::npos;
    SetDlgItemTextW(window,kEntryPct,L"100");
    ok = ok && text(window,kEntryNote).find(L"BLOCK") != std::wstring::npos;
    SetDlgItemTextW(window,kEntryPct,L"0");
    set_exit_reference(panel,nullptr);
    ok = ok && text(window,kEntryNote).find(L"FIX.NQ") == std::wstring::npos;
    ok = DeleteFileW(strategy_path.c_str()) && ok;
    {
        std::ofstream legacy(blacklist_path, std::ios::binary);
        legacy << "msft.nq aapl";
        if (!legacy) return 1;
    }
    load_blacklist(panel);
    const auto read_only = GetDlgItem(window, kBlacklist);
    SendMessageW(read_only, WM_CHAR, L'x', 1);
    ok = ok && (GetWindowLongPtrW(read_only, GWL_STYLE) & ES_READONLY) != 0 &&
        text(window, kBlacklist) == L"AAPL.AM AAPL.NQ AAPL.NY MSFT.NQ";
    if (!symbol_blacklist::save(blacklist_path,{"AAPL.AM","AAPL.NQ","AAPL.NY","MSFT.NQ"}) ||
        !check_displayed_blacklist(panel)) return 1;
    for (const bool save : {false, true}) {
        BlacklistUiFixture fixture{save};
        if (!SetPropW(host, L"BlacklistUiFixture", &fixture) ||
            !SetTimer(host, 3, 10, drive_blacklist_editor)) return 1;
        click(kEditBlacklist);
        KillTimer(host, 3);
        RemovePropW(host, L"BlacklistUiFixture");
        ok = ok && fixture.passed && text(window, kBlacklist) ==
            (save ? L"IBM.NY NVDA.NQ" : L"AAPL.AM AAPL.NQ AAPL.NY MSFT.NQ");
    }
    load_blacklist(panel);
    ok = ok && text(window, kBlacklist) == L"IBM.NY NVDA.NQ";
    const auto additions = panel.directory / L"add.txt";
    { std::ofstream list(additions); list << "IBM.NY TSLA.NQ"; }
    ok = ok && merge_blacklist(panel, additions) && text(window, kBlacklist) == L"IBM.NY NVDA.NQ TSLA.NQ";
    ok = DeleteFileW(additions.c_str()) && ok;
    for (int id : {kOpen, kClose})
        ok = ok && (GetWindowLongPtrW(GetDlgItem(window, id), GWL_STYLE) & BS_TYPEMASK) == BS_AUTOCHECKBOX;
    ok = ok && !IsWindowEnabled(GetDlgItem(window,kStart)) && !IsWindowEnabled(GetDlgItem(window,kRouteCheck));
    ok = ok && !IsWindowEnabled(GetDlgItem(window, kOpenWindow)) && !IsWindowEnabled(GetDlgItem(window, kCloseWindow));
    SetDlgItemTextW(window, kAmount, L"500");
    check_box(kClose);
    ok = ok && checked(window, kClose) &&
        !IsWindowEnabled(GetDlgItem(window, kOpenWindow)) && IsWindowEnabled(GetDlgItem(window, kCloseWindow)) &&
        text(window, kOpenWindow).empty() && text(window, kCloseWindow) == L"15:50:00-15:55:00" &&
        text(window, kTemplateMode) == L"Select an entry route for each active market before checking or arming.";
    ok = ok && !panel.worker.joinable() && !fake_started;
    click(kExitDiagnostics); click(kAuctionExit); click(kStart); click(kRouteCheck);
    ok = ok && !panel.worker.joinable() && !fake_started && !selected_route(panel);
    choose_route(kNasdaqRoute,1);
    ok = ok && IsWindowEnabled(GetDlgItem(window,kStart)) && selected_route(panel) == "ARCA_ARCX";

    for (const auto id : std::initializer_list<int>{kAmount,kMaxPrice,kFillUsd}) {
        const auto saved=text(window,id);
        for (const auto* invalid : {L"0", L"000", L"-1", L"1.100000001", L" 2", L"3a", L"1."}) {
            SetDlgItemTextW(window,id,invalid);
            click(kStart);
            if (panel.worker.joinable()) return 1;
            ok = ok && !fake_started;
        }
        SetDlgItemTextW(window,id,saved.c_str());
    }
    SetDlgItemTextW(window,kFillUsd,L"");
    ok = ok && !IsWindowEnabled(GetDlgItem(window,kOpenLoo)) && IsWindowEnabled(GetDlgItem(window,kCloseMoc));
    check_box(kCloseMoc);
    if (!pump([&] { return !exit_busy(panel); })) return 1;
    SetDlgItemTextW(window,kFillShares,L"9");
    flags.clear();
    ok = ok && add_run_controls(panel,flags) &&
        flags==std::vector<std::wstring>{L"--fill-shares",L"9"} &&
        capture_windows(panel,windows) && windows.size()==1 && windows.front().exits=="MOC";
    check_box(kCloseMoc);
    SetDlgItemTextW(window,kFillShares,L"");
    panel.startup_notice = [](const char* message) { startup_text = message; };
    panel.switch_feed = [](bool) { ++feed_changes; };
    // A stale displayed list must stop the click. Also exercise a change
    // between the UI check and taking the run-long lock in a mock worker.
    if (!symbol_blacklist::save(blacklist_path,{"OTHER.NQ"})) return 1;
    click(kStart);
    if (panel.worker.joinable() || direct_calls || feed_changes || text(window,kBlacklist)!=L"OTHER.NQ" ||
        text(window,kStatus)!=L"BLACKLIST CHANGED") return 1;
    race_blacklist=blacklist_path;
    click(kStart);
    if (!pump([&] { return !panel.worker.joinable(); }) || direct_calls || feed_changes ||
        text(window,kBlacklist)!=L"RACE.NQ" || panel.outcome!=StartOutcome::blacklist_changed ||
        text(window,kStatus)!=L"BLACKLIST CHANGED") return 1;
    race_blacklist.clear();
    std::cout<<"R64 BLACKLIST NORMALIZATION, STALE VIEW AND LOCK RACE PASSED (OFFLINE)\n";
    // A startup check can still fail without ever handing off the board.
    if (direct_calls || !IsWindowEnabled(enable)) return 1;
    panel.clock_syncing=true;
    refresh_exit_hint(panel);
    if (IsWindowEnabled(enable) || idle_for_sync(panel)) return 1;
    click(kStart);
    if (panel.worker.joinable() || panel.armed || direct_calls || feed_changes) return 1;
    panel.clock_syncing=false;
    refresh_exit_hint(panel);
    if (!IsWindowEnabled(enable) || direct_calls) return 1;
    simulate_other_copy = true;
    click(kStart);
    if (!pump([&] { return !panel.worker.joinable(); })) return 1;
    simulate_other_copy = false;
    const auto warning=text(window,kWarning);
    if (direct_calls!=1 || panel.armed || panel.owns_feed || feed_changes || !panel.snapshot.empty() ||
        text(window,kStatus)!=L"OTHER LIVE COPY" || warning.find(L"R47 ImbalanceNextLive.exe (PID 7001)")==warning.npos ||
        warning.find(L"ledger")!=warning.npos || startup_text.find("PID 7001")==startup_text.npos ||
        !IsWindowEnabled(enable) || SendMessageW(window,kTakeFeed,0,0)) return 1;
    panel_language::simplified_chinese=true;
    refresh_language(panel);
    if (text(window,kStatus)!=L"\u53e6\u4e00\u4e2a\u5b9e\u76d8\u7a0b\u5e8f\u5df2\u6253\u5f00" ||
        text(window,kWarning).find(L"\u672a\u542f\u7528")!=0 || text(window,kWarning).find(L"PID 7001")==warning.npos) return 1;
    panel_language::simplified_chinese=false;
    refresh_language(panel);
    if (text(window,kWarning)!=warning) return 1;
    std::cout<<"LIVE INSTALLATION CONFLICT UI PASSED (OFFLINE)\n";
    simulate_ledger_unavailable = true;
    click(kStart);
    if (!pump([&] { return !panel.worker.joinable(); })) return 1;
    simulate_ledger_unavailable = false;
    if (direct_calls!=2 || panel.armed || panel.owns_feed || feed_changes || !panel.snapshot.empty() ||
        !panel.blocker.empty() || text(window,kWarning).find(L"PID 7001")!=warning.npos ||
        text(window,kStatus)!=L"LEDGER UNAVAILABLE" || startup_text.find("cannot open the ledger")==std::string::npos ||
        SendMessageW(window,kTakeFeed,0,0)) return 1;
    panel_language::simplified_chinese = true;
    refresh_language(panel);
    if (text(window,kStart)!=L"\u542f\u7528\u5b9e\u76d8" || text(window,kRealOrders)!=L"\u771f\u5b9e\u59d4\u6258" ||
        text(window,kStatus)!=L"\u8d26\u672c\u4e0d\u53ef\u7528") return 1;
    panel_language::simplified_chinese = false;
    refresh_language(panel);
    click(kRouteCheck);
    if (!pump([&] { return !panel.worker.joinable(); }) || startup_text != "NOT ARMED" ||
        text(window,kStatus)!=L"NOT ARMED" || !text(window,kWarning).empty() || !panel.blocker.empty() || feed_changes) return 1;
    std::cout << "STARTUP BLOCKER AND BOARD PRESERVATION PASSED (OFFLINE)\n";

    simulate_schedule=true;
    for (int pass=1;pass<=2;++pass) {
        click(kStart);
        if (!pump([&]{return !panel.scheduled_et.empty();})) return 1;
        click(kStart);
        if (schedule_calls!=pass || !panel.worker.joinable() || !panel.order_run || panel.stop ||
            panel.armed || panel.owns_feed || feed_changes || IsWindowEnabled(enable) ||
            !IsWindowEnabled(GetDlgItem(window,kStop)) || IsWindowEnabled(GetDlgItem(window,kCloseWindow)) ||
            text(window,kStatus)!=L"SCHEDULED" || text(window,kStop)!=L"Cancel schedule" ||
            text(window,kWarning)!=L"Scheduled once: 2026-12-18 09:25:00 ET" ||
            startup_text!="Scheduled once: 2026-12-18 09:25:00 ET") return 1;
        panel_language::simplified_chinese=true;
        refresh_language(panel);
        if (text(window,kStatus)!=L"\u5df2\u9884\u7ea6" || text(window,kStop)!=L"\u53d6\u6d88\u9884\u7ea6" ||
            text(window,kWarning).find(L"2026-12-18 09:25:00 ET")==std::wstring::npos) return 1;
        if (panel_language::translate("After a PPro8 restart, sign in to the same Live user before checks begin.").find(L"\u540c\u4e00\u5b9e\u76d8\u7528\u6237")==std::wstring::npos ||
            panel_language::translate("PPro8 start time changed. Same Live user and templates verified. Continuing checks.").find(L"\u7ee7\u7eed\u9884\u68c0")==std::wstring::npos ||
            panel_language::translate("Earlier orders today are unresolved. Their symbols stay blocked.").find(L"\u7981\u6b62\u91cd\u590d\u4e0b\u5355")==std::wstring::npos ||
            panel_language::translate("They may still fill outside this run's fill limits and automatic cancels. Do not resend.").find(L"\u4e0d\u8ba1\u5165\u672c\u8f6e\u6210\u4ea4\u4e0a\u9650")==std::wstring::npos) return 1;
        panel_language::simplified_chinese=false;
        refresh_language(panel);
        if (pass==1) {
            if (!CloseFixture{CloseFixture::dismiss}.run(host) || panel.stop || panel.scheduled_et.empty()) return 1;
            if (!CloseFixture{CloseFixture::minimize}.run(host) || !IsIconic(host) || panel.stop ||
                panel.scheduled_et.empty()) return 1;
            ShowWindow(host,SW_HIDE);
            click(kStop);
        } else wake_schedule=true;
        if (!pump([&]{return !panel.worker.joinable();}) || !panel.scheduled_et.empty() ||
            text(window,kStop)!=L"Stop new orders" || !IsWindowEnabled(enable) || panel.armed || panel.owns_feed ||
            feed_changes || !panel.snapshot.empty() || text(window,kWarning).find(L"09:25:00")!=std::wstring::npos ||
            text(window,kStatus)!=(pass==1 ? L"START CANCELED" : L"START BLOCKED")) return 1;
    }
    simulate_schedule=false;
    std::cout<<"R53 SCHEDULE UI PASSED (one click, EN/ZH, close, minimize, cancel, recheck; offline)\n";

    // No command ID, Enter, wrong source, or disabled notification may start a run.
    if (!IsWindowEnabled(enable)) return 1;
    for (auto source : {HWND{}, GetDlgItem(window,kStop), enable})
        SendMessageW(window,WM_COMMAND,MAKEWPARAM(kStart,BN_CLICKED),reinterpret_cast<LPARAM>(source));
    SendMessageW(enable,WM_KEYDOWN,VK_RETURN,1);
    SendMessageW(enable,WM_CHAR,VK_RETURN,1);
    SendMessageW(enable,WM_KEYUP,VK_RETURN,1);
    EnableWindow(enable,FALSE);
    click(kStart);
    EnableWindow(enable,TRUE);
    if (panel.worker.joinable() || direct_calls!=2 || panel.enable_action || feed_changes) return 1;

    // A previous run's alert is visible until another deliberate Enable click.
    panel.review = true;
    panel.captions.set(GetDlgItem(window,kWarning),L"ORDER REVIEW: Fixture only.");
    check_box(kBudgetTop);
    if (!checked(window,kBudgetTop) || text(window,kWarning)!=L"ORDER REVIEW: Fixture only.") return 1;
    click(kStart);
    if (!panel.worker.joinable()) { DestroyWindow(window); return 1; }
    const bool reached_worker = pump([&] { return fake_started.load(); });
    click(kStart);
    if (!reached_worker || direct_calls!=3 || panel.review || panel.enable_action || !text(window,kWarning).empty() ||
        !panel.owns_feed || feed_changes!=1 || SendMessageW(window,kTakeFeed,0,0)) return 1;
    ok = ok && reached_worker && !IsWindowEnabled(GetDlgItem(window, kStart)) && IsWindowEnabled(GetDlgItem(window, kStop));
    ok = ok && !IsWindowEnabled(GetDlgItem(window, kAuctionExit)) &&
        !IsWindowEnabled(GetDlgItem(window, kExitPercent));
    for (int id : {kFillUsd,kFillShares,kFillSymbols,kUseOrderCap,kOpenMoo,kOpenLoo,kCloseMoc,kCloseLoc,kOpenEntryType,kCloseEntryType})
        ok = ok && !IsWindowEnabled(GetDlgItem(window,id));
    ok = ok && IsWindowEnabled(GetDlgItem(window, kBlacklist)) && !IsWindowEnabled(GetDlgItem(window, kEditBlacklist));
    panel_language::simplified_chinese = true;
    refresh_language(panel);
    if (IsWindowEnabled(GetDlgItem(window,kBudgetTop)) || !checked(window,kBudgetTop) ||
        text(window,kBudgetHint).find(L"\u53ef\u9012\u8865")==std::wstring::npos) return 1;
    // The first live budget replaces the preview, survives language changes
    // and must not carry over into the next run.
    SendMessageW(window,kOutput,0,reinterpret_cast<LPARAM>(
        new std::wstring(L"AUTO LIVE: TEST.NQ\nORDER BUDGET LEFT: $0.70 / $50.00\n")));
    ok = ok && text(window,kBudgetHint).find(L"\u5269\u4f59\u4e0b\u5355\u9884\u7b97")==0 &&
        text(window,kBudgetHint).find(L"$0.70 / $50.00")!=std::wstring::npos &&
        checked(window,kRerank) && !IsWindowEnabled(GetDlgItem(window,kRerank)) &&
        panel_language::translate("ENTRY STATUS: TEST.NQ / Filled / 10/10 / $49.00").find(L"\u5168\u90e8\u6210\u4ea4")!=std::wstring::npos &&
        panel_language::translate("ENTRY REJECTED: TEST.NQ / PriceRange - AGGRESSIVE").find(L"\u4ef7\u683c\u504f\u79bb")!=std::wstring::npos;
    ok = ok && panel_language::translate("Stop and exit") == L"\u505c\u6b62\u5e76\u9000\u51fa" &&
        panel_language::translate("Minimize") == L"\u6700\u5c0f\u5316" &&
        text(window, kImport) == L"\u5bfc\u5165\u7b56\u7565..." &&
        text(window, kMerge) == L"\u5408\u5e76\u540d\u5355..." &&
        text(window, kRerank) == L"\u4e0b\u5355\u524d\u518d\u67e5\u6392\u540d" &&
        panel_language::translate("CHECK SAVED SETTINGS") == L"\u8bf7\u6838\u5bf9\u5df2\u4fdd\u5b58\u7684\u8bbe\u7f6e" &&
        panel_language::translate("Merge list") == L"\u5408\u5e76\u9ed1\u540d\u5355" &&
        panel_language::translate("Import strategy") == L"\u5bfc\u5165\u7b56\u7565" &&
        panel_language::translate("Add symbols from this file to the existing blacklist?") ==
            L"\u5c06\u6587\u4ef6\u4e2d\u7684\u80a1\u7968\u4ee3\u7801\u52a0\u5165\u73b0\u6709\u9ed1\u540d\u5355\u5417\uff1f" &&
        panel_language::translate("Replace main strategies and unsaved edits? Saved settings are backed up. Blacklist and exit templates stay separate.") ==
            L"\u8981\u66ff\u6362\u4e3b\u7b56\u7565\u5e76\u653e\u5f03\u672a\u4fdd\u5b58\u7684\u4fee\u6539\u5417\uff1f\u7a0b\u5e8f\u4f1a\u5148\u5907\u4efd\u5df2\u4fdd\u5b58\u7684\u8bbe\u7f6e\u3002\u9ed1\u540d\u5355\u548c\u5e73\u4ed3\u6a21\u677f\u4e0d\u53d7\u5f71\u54cd\u3002" &&
        panel_language::translate("Reconcile open orders, fills and positions in PPro8 now. Close again after review.") ==
            L"\u8bf7\u7acb\u5373\u5728 PPro8 \u6838\u5bf9\u6302\u5355\u3001\u6210\u4ea4\u548c\u6301\u4ed3\uff0c\u6838\u5bf9\u540e\u518d\u5173\u95ed\u7a97\u53e3\u3002" &&
        text(window, kStop) == L"\u505c\u6b62\u65b0\u5355" &&
        text(window, kRouteCheck) == L"\u68c0\u67e5\u8def\u7531" &&
        text(window, kRouteLabel) == L"\u8fdb\u573a\u8def\u7531" && !IsWindowEnabled(GetDlgItem(window,kExitSetup)) &&
        !IsWindowEnabled(GetDlgItem(window, kRouteCheck)) && !IsWindowEnabled(GetDlgItem(window,kNasdaqRoute)) &&
        text(window,kNyseRoute)==L"\u672a\u9009\u62e9" && selected_route(panel)=="ARCA_ARCX" &&
        text(window, kCloseWindow) == L"15:50:00-15:55:00" && checked(window, kClose) &&
        panel.worker.joinable() && !panel.stop;
    panel_language::simplified_chinese = false;
    refresh_language(panel);
    ok = ok && text(window, kImport) == L"Import..." && text(window, kMerge) == L"Merge list..." &&
        text(window,kBudgetHint)==L"ORDER BUDGET LEFT: $0.70 / $50.00" &&
        text(window, kRerank) == L"Recheck before ordering" &&
        text(window, kStop) == L"Stop new orders" && panel.worker.joinable() && !panel.stop;
    click(kStrategy);
    ok = ok && returned_to_strategies && panel.worker.joinable() && !panel.stop;
    click(kStop);
    click(kStart);
    ok = ok && panel.stop && direct_calls==3 && !IsWindowEnabled(enable) && !IsWindowEnabled(GetDlgItem(window,kStop));
    if (!pump([&] { return !panel.worker.joinable(); })) return 1;
    ok = ok && feed_changes==2 && !panel.owns_feed && arguments_ok && rejected_after_stop && !panel.worker.joinable() &&
        IsWindowEnabled(GetDlgItem(window, kStart)) &&
        IsWindowEnabled(GetDlgItem(window, kBlacklist)) && IsWindowEnabled(GetDlgItem(window, kEditBlacklist)) &&
        text(window, kLogPath).find(L"test.jsonl") != std::wstring::npos && text(window, kStatus) == L"NOT ARMED";
    fake_started = false;
    rejected_after_stop = false;
    if (!ok || !IsWindowEnabled(GetDlgItem(window,kBudgetTop)) ||
        IsWindowEnabled(GetDlgItem(window,kRerank)) || !panel.live_budget.empty() ||
        text(window,kBudgetHint).find(L"$0.70 /")!=std::wstring::npos) return 1;
    check_box(kBudgetTop);
    if (checked(window,kBudgetTop)) return 1;
    std::cout<<"BUDGET TOP N AND SHARE WARNING UI PASSED (OFFLINE)\n";
    expect_both = true;

    choose_route(kNasdaqRoute,2);
    ok = ok && selected_route(panel) == "EDGA_ROUT";

    missing_sell=true;
    include_881=true;
    check_box(kCloseLoc);
    if (!pump([&]{return !exit_busy(panel);}) || !pick(Pick::exits_only) || !checked(window,kCloseLoc) ||
        entry_method(window,false)!="DAY" || !panel.exit_issue || IsWindowEnabled(enable) || fake_started) return 1;
    if (!pump([&]{return !exit_busy(panel);}) || !pick(Pick::manual) || checked(window,kCloseLoc) ||
        entry_method(window,false)!="DAY" || selected_route(panel)!="EDGA_ROUT" ||
        panel.exit_issue || !IsWindowEnabled(enable) || fake_started) return 1;
    panel.exit_picks.reset();
    missing_sell=false;
    include_881=false;
    std::cout<<"FILTERED LOC CHOICES PASSED\n";
    SetDlgItemTextW(window, kCloseWindow, L" 12\uff1a55\uff1a6 \uff5e 13:00 ");
    SendMessageW(window, WM_COMMAND, MAKEWPARAM(kCloseWindow, EN_KILLFOCUS), 0);
    ok = ok && text(window, kCloseWindow) == L"12:55:06-13:00:00";
    check_box(kClose);
    ok = ok && !checked(window, kClose) && !IsWindowEnabled(GetDlgItem(window, kCloseWindow));
    check_box(kClose);
    ok = ok && text(window, kCloseWindow) == L"12:55:06-13:00:00";
    check_box(kOpen);
    ok = ok && checked(window, kOpen) && checked(window, kClose) && text(window, kOpenWindow) == L"09:25:00-09:28:00";
    SetDlgItemTextW(window, kOpenWindow, L"");
    click(kStart);
    ok = ok && !panel.worker.joinable();
    check_box(kOpenMoo);
    if (!pump([&] { return !exit_busy(panel); })) return 1;
    flags.clear();
    ok = ok && capture_windows(panel,windows,true) && windows.size()==2 && windows.front().exits=="MOO";
    check_box(kOpen);
    check_box(kOpen);
    ok = ok && !checked(window,kOpenMoo) && !checked(window,kOpenLoo);
    ok = ok && text(window, kOpenWindow) == L"09:25:00-09:28:00";
    SetDlgItemTextW(window, kCloseWindow, L"12:55:60-13:00");
    click(kStart);
    ok = ok && !panel.worker.joinable() && text(window, kCloseWindow) == L"12:55:60-13:00" &&
        text(window, kConsole).find(L"Enter a valid Eastern window") != std::wstring::npos;
    SetDlgItemTextW(window, kCloseWindow, L" 12:55:7 - 13:00 ");
    for (int id : {kOpenEntryType,kCloseEntryType}) {
        const auto combo=GetDlgItem(window,id);
        ok=ok && (GetWindowLongPtrW(combo,GWL_STYLE)&3)==CBS_DROPDOWNLIST &&
            SendMessageW(combo,CB_GETCOUNT,0,0)==2 && text(window,id)==L"Limit DAY";
    }
    choose_route(kOpenEntryType,-1);
    if (IsWindowEnabled(GetDlgItem(window,kStart)) || entry_method(window,true)) return 1;
    choose_route(kOpenEntryType,1);
    flags.clear();
    ok=ok && capture_windows(panel,windows) && windows.size()==2 && windows.front().method=="IOC";
    for (int id : {kOpenEntryType,kCloseEntryType}) {
        const auto combo=GetDlgItem(window,id);
        const auto pos=SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(
                id==kOpenEntryType?L"Limit LOO":L"Limit LOC"));
        if (pos!=2) return 1;
        choose_route(id,2);
        flags.clear();
        if (entry_method(window,id==kOpenEntryType) || capture_windows(panel,windows) ||
            IsWindowEnabled(GetDlgItem(window,kStart))) return 1;
        SendMessageW(combo,CB_DELETESTRING,2,0);
        choose_route(id,id==kOpenEntryType?1:0);
    }
    SetDlgItemTextW(window,kMaxMove,L"100");
    flags.clear();
    if (add_run_controls(panel,flags)) return 1;
    SetDlgItemTextW(window,kMaxMove,L"12.25");
    flags.clear();
    if (!add_run_controls(panel,flags) ||
        flags!=std::vector<std::wstring>{L"--max-cushion-pct",L"12.25"} ||
        !capture_windows(panel,windows) || windows.front().method!="IOC") return 1;
    SetDlgItemTextW(window,kMaxMove,L"");
    panel_language::simplified_chinese=true;
    refresh_language(panel);
    ok=ok && text(window,kOpenEntryType)==L"\u9650\u4ef7 IOC" && text(window,kCloseEntryType)==L"\u9650\u4ef7 DAY" &&
        entry_method(window,true)=="IOC" && entry_method(window,false)=="DAY" && !panel.exit_issue;
    panel_language::simplified_chinese=false;
    refresh_language(panel);
    route_read_only=false;
    click(kRouteCheck);
    if (!pump([&]{return !panel.worker.joinable();}) || !route_read_only) return 1;
    SetDlgItemTextW(window,kMaxMove,L"12.25");
    for (int pos : {1,0}) {
        choose_route(kCloseEntryType,pos);
        arguments_ok=false;
        click(kStart);
        if (!pump([&]{return !panel.worker.joinable();}) || !arguments_ok) return 1;
    }
    SetDlgItemTextW(window,kMaxMove,L"");
    // An incomplete exit must not prevent a read-only DAY/IOC route check.
    SetDlgItemTextW(window,kCloseWindow,L"15:55:00-16:00:00");
    check_box(kCloseMoc);
    if (!pump([&]{return !exit_busy(panel);})) return 1;
    if (!panel.exit_issue || IsWindowEnabled(GetDlgItem(window,kStart)) || !IsWindowEnabled(GetDlgItem(window,kRouteCheck))) return 1;
    route_read_only=false;
    click(kRouteCheck);
    if (!pump([&]{return !panel.worker.joinable();}) || !route_read_only) return 1;
    check_box(kCloseMoc);
    SetDlgItemTextW(window,kCloseWindow,L" 12:55:7 - 13:00 ");
    choose_route(kOpenEntryType,0);
    choose_route(kCloseEntryType,0);
    check_box(kOpenMoo);
    check_box(kOpenLoo);
    check_box(kCloseMoc);
    if (!pump([&] { return !exit_busy(panel); })) return 1;
    if (!panel.exit_issue || !pick(Pick::exit)) return 1;
    SetDlgItemTextW(window,kCloseWindow,L"15:55:00-16:00:00");
    ok=ok && panel.exit_issue && !IsWindowEnabled(GetDlgItem(window,kStart)) &&
        text(window,kExitHint).find(L"NASDAQ.MOC")==0;
    check_box(kCloseLoc);
    ok=ok && !panel.exit_issue && IsWindowEnabled(GetDlgItem(window,kStart));
    SetDlgItemTextW(window,kCloseWindow,L" 12:55:7 - 13:00 ");
    SetDlgItemTextW(window,kAmount,L"500.25");
    SetDlgItemTextW(window,kFillUsd,L"200.25");
    SetDlgItemTextW(window,kFillShares,L"21");
    SetDlgItemTextW(window,kFillSymbols,L"2");
    click(kStart);
    const bool dismissed = CloseFixture{CloseFixture::dismiss}.run(host);
    const bool restarted = pump([&] { return fake_started.load(); });
    ok = ok && dismissed && restarted && panel.worker.joinable() && !panel.stop &&
         panel.order_run && panel.owns_feed && !panel.closing && !panel.asking_close;
    SendMessageW(window,kOutput,0,reinterpret_cast<LPARAM>(new std::wstring(L"AUTO LIVE ARMED. Offline test\n")));
    const bool minimized = CloseFixture{CloseFixture::minimize}.run(host);
    ok = ok && minimized && IsIconic(host) && panel.worker.joinable() && panel.armed &&
         !panel.stop && panel.owns_feed && !panel.closing && !panel.asking_close;
    ShowWindow(host,SW_HIDE);
    ok = ok && text(window, kCloseWindow) == L"12:55:07-13:00:00";
    const bool accepted = CloseFixture{CloseFixture::accept}.run(host);
    ok = ok && accepted && IsWindow(host) && panel.closing && panel.stop;
    SendMessageW(host, WM_CLOSE, 0, 0);
    ok = ok && IsWindow(host) && panel.closing && panel.stop && panel.worker.joinable();
    const bool closed = pump([&] { return !IsWindow(host); });
    ok = ok && closed && !panel.worker.joinable() && rejected_after_stop && arguments_ok;
    // Close while a separate background read is blocked. The UI must not wait
    // synchronously, keep a joinable thread, or launch the order runner.
    Panel other;
    const auto second=CreateWindowExW(0,wc.lpszClassName,L"Probe shutdown fixture",WS_OVERLAPPEDWINDOW,
        0,0,1280,700,nullptr,nullptr,wc.hInstance,nullptr);
    if (!second || !create(other,second,20,0,font,font,[]{})) return 1;
    SetWindowLongPtrW(second,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&other));
    other.directory=panel.directory;
    if (!CloseFixture{CloseFixture::cross}.run(second) || !IsWindow(second) || other.closing || other.stop)
        return 1;
    other.order_run=true;
    other.worker=std::thread([]{});
    const bool alert=CloseFixture{CloseFixture::alert}.run(second);
    ok=ok && alert && IsWindow(second) && other.review && !other.closing && !other.worker.joinable();
    hold_probe=true;
    begin_exit_read(other,setup_close_second(other));
    const bool kept=CloseFixture{CloseFixture::dismiss}.run(second);
    ok=ok && kept && exit_busy(other) && !other.exit_probe->stop && !other.closing;
    const bool confirmed=CloseFixture{CloseFixture::accept}.run(second);
    ok=ok && confirmed;
    const bool waiting=IsWindow(second) && other.closing && exit_busy(other) && other.exit_probe->stop;
    if (!pump([&] { return !IsWindow(second); })) return 1;
    ok=ok && waiting && stop_seen && !other.exit_probe && !other.worker.joinable();
    ok = DeleteFileW(main_ini.c_str()) && ok;
    ok = ok && !std::filesystem::exists(panel.directory/L"auction_exit.ini");
    ok = DeleteFileW(blacklist_path.c_str()) && ok;
    ok = RemoveDirectoryW(panel.directory.c_str()) && ok;
    ok = ok && direct_calls==6;
    if (ok) std::cout << "R55 USD LIMIT UI PASSED (OFFLINE)\n";
    if (ok) std::cout << "DARK CLOSE DIALOG PASSED (OFFLINE)\n";
    if (ok) std::cout << "LIVE CLOSE CONFIRMATION PASSED (OFFLINE)\n";
    if (ok) std::cout << "DIRECT ENABLE WORKFLOW PASSED (OFFLINE)\n";
    std::cout << (ok ? "EMBEDDED AUTO LIVE WORKFLOW PASSED (FAKE RUNNER ONLY)" : "EMBEDDED AUTO LIVE WORKFLOW FAILED") << '\n';
    return ok ? 0 : 1;
}
