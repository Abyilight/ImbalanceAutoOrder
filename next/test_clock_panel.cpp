// Hidden GUI and synthetic system responses only. The UAC/command implementation
// is not compiled into this test. Never run a feed, a live strategy, or w32tm.
#if !defined(IMBALANCE_LIVE_ENTRY) || !defined(IMBALANCE_AUTO_GUI) || !defined(IMBALANCE_OFFLINE_EXIT_UI)
#error Build this fixture with the offline live UI flags
#endif
#define OFFLINE_UI_CAPTURE
#include "preview.cpp"

namespace {
using clock_sync::Action;
using clock_sync::Result;
using clock_sync::Status;
using clock_panel::State;
using clock_panel::Tone;
int count=0, failures=0;
void expect(bool ok, const char* label) {
    ++count;
    if (!ok) { ++failures; std::printf("FAIL: %s\n",label); }
}

struct FakeWindows {
    Status first=Status::none, second=Status::none;
    int probes=0, starts=0, syncs=0, pauses=0;
    DWORD state=SERVICE_RUNNING, start_code=0, sync_code=0;
    Result traders() { return {++probes==1 ? first : second}; }
    clock_sync::Service service() const { return {state,0}; }
    void pause() { if (++pauses==2) state=SERVICE_RUNNING; }
    DWORD invoke(Action a) {
        if (a==Action::start_service) { ++starts; state=SERVICE_START_PENDING; return start_code; }
        ++syncs;
        return sync_code;
    }
};

void system_tests() {
    using clock_sync::process;
    std::atomic_bool stop{false};
    for (auto name : {L"ppro8.exe",L"PPROAPI.EXE"}) expect(process(name)==Status::terminal,"terminal gate");
    for (auto name : {L"ImbalanceNextLive.exe",L"imbalance_order.exe",L"ImbalanceAutoLiveConsole.exe"})
        expect(process(name)==Status::engine,"another engine");
    expect(process(L"explorer.exe")==Status::none,"ordinary process");
    for (auto block : {Status::engine,Status::terminal,Status::unknown}) {
        FakeWindows s;
        s.first=block;
        s.state=SERVICE_STOPPED;
        expect(clock_sync::request(s,stop).status==block && !s.syncs && !s.starts,"blocked before admin request");
        s.first=Status::none;
        s.second=block;
        s.probes=0;
        expect(clock_sync::request(s,stop).status==block && !s.syncs && s.starts==1,"recheck after service start");
    }
    FakeWindows s;
    expect(clock_sync::request(s,stop).status==Status::requested && s.syncs==1 && !s.starts,"running service");
    s={};
    s.state=SERVICE_STOPPED;
    expect(clock_sync::request(s,stop).status==Status::requested && s.syncs==1 && s.pauses==2 && s.starts==1,
           "manual Windows Time start; one resync");
    s={};
    s.state=SERVICE_STOPPED;
    s.start_code=ERROR_SERVICE_DISABLED;
    expect(clock_sync::request(s,stop).status==Status::service && !s.syncs && s.starts==1,"disabled: do not configure");
    s={};
    s.state=SERVICE_STOP_PENDING;
    expect(clock_sync::request(s,stop).status==Status::service && !s.syncs && !s.starts,"unexpected service state");
    for (auto code : {ERROR_CANCELLED,ERROR_ACCESS_DENIED,ERROR_TIMEOUT}) {
        s={};
        s.sync_code=code;
        const auto result=clock_sync::request(s,stop);
        const auto expected=code==ERROR_CANCELLED ? Status::canceled : code==ERROR_ACCESS_DENIED ? Status::denied : Status::failed;
        expect(result.status==expected && result.code==static_cast<DWORD>(code) && s.syncs==1,"no retry on UAC/error");
    }
    stop=true;
    s={};
    expect(clock_sync::request(s,stop).status==Status::canceled && !s.syncs && !s.starts,"cancel before launching");
}

std::atomic_int reads{0}, syncs{0};
std::atomic_bool hold{false};
std::atomic<DWORD> measured_on{0}, synced_on{0};
clock_panel::Reading next_reading{State::offset,-458};
Result next_sync{Status::requested};
clock_panel::Reading fake_measure(const std::atomic_bool& stop) {
    ++reads;
    measured_on=GetCurrentThreadId();
    while (hold && !stop) Sleep(1);
    return next_reading;
}
Result fake_sync(const std::atomic_bool& stop) {
    ++syncs;
    synced_on=GetCurrentThreadId();
    while (hold && !stop) Sleep(1);
    return next_sync;
}

bool wait_clock() {
    const auto until=GetTickCount64()+3000;
    while (g_clock.busy() && GetTickCount64()<until) { update_clock_panel(); Sleep(1); }
    return !g_clock.busy() && !g_auto_live.clock_syncing;
}
void click_time() {
    const auto button=GetDlgItem(g_page,kClockSync);
    SendMessageW(button,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(10,10));
    SendMessageW(button,WM_LBUTTONUP,0,MAKELPARAM(10,10));
}
void window_tests() {
    g_clock.measure=fake_measure;
    g_clock.sync=fake_sync;
    hold=true;
    WNDCLASSW wc{};
    wc.lpfnWndProc=window_proc;
    wc.hInstance=GetModuleHandleW(nullptr);
    wc.lpszClassName=L"NextOfflineClockTest";
    if (!RegisterClassW(&wc)) { expect(false,"register hidden host"); return; }
    const HWND host=CreateWindowExW(0,wc.lpszClassName,L"Offline clock test",
        WS_OVERLAPPEDWINDOW | WS_VSCROLL | WS_CLIPCHILDREN,0,0,1280,980,nullptr,nullptr,wc.hInstance,nullptr);
    if (!host) { expect(false,"create hidden host"); return; }
    KillTimer(host,kLocalPproTimer);
    KillTimer(host,kRefreshTimer);
    const auto button=GetDlgItem(g_page,kClockSync);
    expect(g_clock.busy() && !g_auto_live.clock_syncing && !IsWindowEnabled(button) && !syncs,
           "launch auto-measures without sync or blocking UI");
    hold=false;
    expect(wait_clock() && reads==1 && measured_on!=GetCurrentThreadId() && !syncs && !g_auto_live.worker.joinable(),
           "read-only background launch");
    expect(g_clock_caption.title.find(L"PC fast 458 ms")==0 && g_clock_caption.tone==Tone::bad &&
           g_clock_caption.detail.find(L"218 ms")!=std::wstring::npos,"R61 incident: PC ahead");
    SendDlgItemMessageW(g_page,kLanguage,CB_SETCURSEL,1,0);
    change_language();
    expect(g_clock_caption.title.find(L"\u7535\u8111\u65f6\u95f4\u5feb 458 ms")==0 &&
           g_clock_caption.detail.find(L"\u8bf7\u540c\u6b65\u65f6\u95f4")!=std::wstring::npos,"Chinese warning");
    SendDlgItemMessageW(g_page,kLanguage,CB_SETCURSEL,0,0);
    change_language();
    SendMessageW(host,WM_COMMAND,MAKEWPARAM(kClockSync,BN_CLICKED),reinterpret_cast<LPARAM>(button));
    SendMessageW(button,BM_CLICK,0,0);
    SendMessageW(button,WM_KEYDOWN,VK_RETURN,0);
    SendMessageW(button,WM_KEYUP,VK_RETURN,0);
    expect(!g_clock.busy() && !syncs,"no bare command, BM_CLICK or Enter sync");
    g_auto_live.scheduled_et="2026-12-23";
    click_time();
    g_auto_live.scheduled_et.clear();
    g_auto_live.review=true;
    click_time();
    g_auto_live.review=false;
    g_auto_live.owns_feed=true;
    click_time();
    g_auto_live.owns_feed=false;
    g_auto_live.asking_close=true;
    click_time();
    g_auto_live.asking_close=false;
    g_auto_live.worker=std::thread([]{});
    click_time();
    g_auto_live.worker.join();
    expect(!syncs && !g_clock.busy(),"schedule, review, feed, close dialog and worker all block");
    g_running=true;
    click_time();
    g_running=false;
    expect(!syncs && !g_clock.busy() && g_clock.shown.sync.status==Status::busy,"standalone feed block");
    hold=true;
    click_time();
    const auto live=FindWindowExW(g_auto_live.window,nullptr,L"BUTTON",L"Enable live");
    expect(g_auto_live.clock_syncing && g_clock.busy() && !IsWindowEnabled(button) &&
           live && !IsWindowEnabled(live),"sync interlock");
    click_time();
    begin_clock_check(true);
    hold=false;
    expect(wait_clock() && synced_on!=GetCurrentThreadId() && syncs==1 && reads==2 &&
        g_clock_caption.tone==Tone::bad && g_clock_caption.detail.find(L"Still over")==0,
        "one sync, fresh sample; successful exit alone is not success");
    next_reading={State::in_range,9};
    SendDlgItemMessageW(g_page,kClockCheck,BM_CLICK,0,0);
    expect(wait_clock() && reads==3 && syncs==1 && g_clock_caption.tone==Tone::good &&
        g_clock_caption.title.find(L"PC slow 9 ms")==0,"manual recheck never syncs");
    next_reading={};
    click_time();
    expect(wait_clock() && syncs==2 && reads==4 && g_clock_caption.tone==Tone::warn &&
        g_clock_caption.detail.find(L"UDP 123")!=std::wstring::npos,"sync without sample remains unverified");
    next_sync={Status::canceled,ERROR_CANCELLED};
    click_time();
    expect(wait_clock() && syncs==3 && g_clock_caption.detail.find(L"canceled")!=std::wstring::npos,
        "canceled UAC is explicit, never retried");
    hold=true;
    begin_clock_check(false);
    SendMessageW(host,kClockReport,static_cast<WPARAM>(State::offset),static_cast<LPARAM>(-455));
    expect(wait_clock() && g_clock.shown.reading.server_minus_pc_ms==-455 &&
        g_clock_caption.title.find(L"PC fast 455 ms")==0,"actual preflight replaces stale background probe");
    expect(!g_auto_live.worker.joinable() && !g_auto_live.armed && !g_auto_live.owns_feed &&
        g_auto_live.scheduled_et.empty() && !g_running,"no automatic enable or feed");
    begin_clock_check(false);
    DestroyWindow(host);
    expect(!g_clock.busy() && !g_clock.syncing && syncs==3,"shutdown joins pending check");
}

void display_tests() {
    const auto describe=[](State state,long long value,ULONGLONG age=0) {
        return clock_panel::describe({{state,value},{},100},false,false,false,age+100,218);
    };
    expect(describe(State::in_range,0).title.find(L"PC offset 0 ms")==0,"zero not missing");
    expect(describe(State::offset,456).title.find(L"PC slow 456 ms")==0,"positive server offset means slow PC");
    expect(describe(State::conflict,-451).title.find(L"Conflicting")==0,"contradictory sources");
    expect(describe(State::step,0).title.find(L"changed")!=std::wstring::npos,"clock change");
    expect(describe(State::quote_risk,81).tone==Tone::warn,"slow quote risk");
    expect(describe(State::in_range,-10,601000).tone==Tone::warn,"never leave a stale green status");
    expect(std::string(clock_panel::status_name(Status::requested))=="resync_returned_ok" &&
           std::string(clock_panel::state_name(State::offset))=="over_limit","distinct command and measured result in log");
}
} // namespace

int main() {
    INITCOMMONCONTROLSEX init{sizeof(init),ICC_LISTVIEW_CLASSES};
    if (!InitCommonControlsEx(&init)) return 1;
    system_tests();
    display_tests();
    window_tests();
    std::printf("Clock panel: %d checks, %d failures\n",count,failures);
    if (!failures) std::puts("CLOCK PANEL AND SYNC PASSED (OFFLINE)");
    return failures ? 1 : 0;
}
