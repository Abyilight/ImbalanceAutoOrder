#pragma once
#include "auto_live_runtime.h"
#include "clock_sync.h"
#include <thread>

namespace clock_panel {
using Reading=auto_live_runtime::ClockReading;
using State=Reading::State;
using clock_sync::Status;

struct Report {
    Reading reading{};
    clock_sync::Result sync{};
    ULONGLONG at=0;
};

inline const char* status_name(Status status) {
    switch (status) {
    case Status::none: return "read_only";
    case Status::requested: return "resync_returned_ok";
    case Status::canceled: return "canceled";
    case Status::busy: return "busy";
    case Status::terminal: return "terminal_running";
    case Status::engine: return "other_engine";
    case Status::unknown: return "process_check_failed";
    case Status::service: return "service_error";
    case Status::denied: return "admin_denied";
    case Status::failed: return "sync_failed";
    }
    return "unknown";
}

inline const char* state_name(State state) {
    switch (state) {
    case State::unavailable: return "unavailable";
    case State::in_range: return "in_range";
    case State::quote_risk: return "slow_sample";
    case State::offset: return "over_limit";
    case State::conflict: return "conflict";
    case State::step: return "clock_changed";
    }
    return "unknown";
}

enum class Tone { neutral, good, warn, bad };
struct Caption {
    std::wstring title, detail;
    Tone tone=Tone::neutral;
};

inline Caption describe(const Report& report, bool checking, bool syncing, bool zh, ULONGLONG now, int limit) {
    if (syncing) return {zh ? L"\u6b63\u5728\u6821\u65f6\u5e76\u590d\u6d4b..." : L"Syncing and checking...",
                         zh ? L"\u7b49\u5f85 Windows \u00b7 \u6682\u52ff\u4ea4\u6613" : L"Wait for Windows \u00b7 Do not trade",Tone::warn};
    if (checking) return {zh ? L"\u6b63\u5728\u68c0\u6d4b\u7535\u8111\u65f6\u95f4..." : L"Checking PC clock...",
                          zh ? L"\u53ea\u8bfb \u00b7 \u4e0d\u4f1a\u4fee\u6539\u65f6\u95f4" : L"Read only \u00b7 No clock changes"};
    const auto& r=report.reading;
    const auto ms=r.server_minus_pc_ms;
    const auto age=now>=report.at ? (now-report.at)/1000 : 0;
    const auto bound=L"\u00b1"+std::to_wstring(limit)+L" ms";
    Caption c;
    if (r.state==State::unavailable) {
        c={zh ? L"\u7535\u8111\u65f6\u95f4\u672a\u6838\u5b9e" : L"PC time unverified",
           zh ? L"\u68c0\u67e5\u7f51\u7edc\u548c NTP \u00b7 UDP 123" : L"Check network \u00b7 NTP UDP 123",Tone::warn};
    } else if (r.state==State::step) {
        c={zh ? L"\u68c0\u6d4b\u5230\u65f6\u949f\u8df3\u53d8" : L"Clock changed during check",
           zh ? L"\u8bf7\u7b49\u65f6\u95f4\u7a33\u5b9a\u540e\u590d\u6d4b" : L"Wait, then recheck",Tone::bad};
    } else {
        if (r.state==State::conflict) {
            c.title=zh ? L"\u65f6\u95f4\u6e90\u51b2\u7a81 \u00b7 \u6700\u5927 " : L"Conflicting \u00b7 Max ";
            c.detail=zh ? L"\u8bf7\u68c0\u67e5\u65f6\u95f4\u6e90\u5e76\u590d\u6d4b" : L"Check sources and recheck";
            c.tone=Tone::bad;
        } else {
            c.title=ms<0 ? (zh ? L"\u7535\u8111\u65f6\u95f4\u5feb " : L"PC fast ") :
                    ms>0 ? (zh ? L"\u7535\u8111\u65f6\u95f4\u6162 " : L"PC slow ") : (zh ? L"\u7535\u8111\u65f6\u95f4\u504f\u5dee " : L"PC offset ");
            if (r.state==State::offset) {
                c.detail=(zh ? L"\u8d85\u51fa " : L"Over ")+bound+(zh ? L" \u00b7 \u8bf7\u540c\u6b65\u65f6\u95f4" : L" \u00b7 Sync time");
                c.tone=Tone::bad;
            } else if (r.state==State::quote_risk) {
                c.detail=zh ? L"\u504f\u6162\u53ef\u80fd\u5f71\u54cd\u884c\u60c5 \u00b7 \u8bf7\u6821\u65f6" : L"Slow sample \u00b7 Quote risk";
                c.tone=Tone::warn;
            } else {
                c.detail=(zh ? L"\u5728\u542f\u52a8\u8303\u56f4\u5185 \u00b7 " : L"Within start limit \u00b7 ")+bound;
                c.tone=Tone::good;
            }
        }
        c.title+=std::to_wstring(ms<0 ? -ms : ms)+L" ms";
    }
    if (report.at && r.state!=State::step) {
        const auto elapsed=age<60 ? std::to_wstring(age)+(zh ? L" \u79d2\u524d" : L"s ago") :
            std::to_wstring(age/60)+(zh ? L" \u5206\u524d" : L"m ago");
        c.title+=L" \u00b7 "+elapsed;
        if (age>=600 && (c.tone==Tone::good || c.tone==Tone::warn)) {
            c.detail=zh ? L"\u4e0a\u6b21\u6d4b\u91cf\u5df2\u8fc7\u671f \u00b7 \u8bf7\u590d\u6d4b" : L"Old reading \u00b7 Recheck";
            c.tone=Tone::warn;
        }
    }
    switch (report.sync.status) {
    case Status::none: return c;
    case Status::requested:
        // A successful /resync exit is not a time measurement.
        if (r.state==State::offset) c.detail=zh ? L"\u4ecd\u8d85\u9650 \u00b7 \u7b49\u5f85\u6821\u65f6\u540e\u518d\u590d\u6d4b" : L"Still over \u00b7 Wait and recheck";
        return c;
    case Status::terminal: c.detail=zh ? L"\u8bf7\u5728\u975e\u4ea4\u6613\u65f6\u5173\u95ed PPro8 \u518d\u6821\u65f6" : L"Sync only with PPro8 closed"; break;
    case Status::engine: c.detail=zh ? L"\u8bf7\u5148\u786e\u8ba4\u5176\u4ed6\u4ea4\u6613\u7a0b\u5e8f\u5df2\u9000\u51fa" : L"Other trading app running"; break;
    case Status::busy: c.detail=zh ? L"\u8bf7\u5148\u505c\u6b62\u884c\u60c5\u5e76\u5173\u95ed PPro8" : L"Stop feed and close PPro8 first"; break;
    case Status::unknown: c.detail=zh ? L"\u65e0\u6cd5\u6838\u5b9e\u5176\u4ed6\u4ea4\u6613\u7a0b\u5e8f" : L"Cannot verify trading apps"; break;
    case Status::canceled: c.detail=zh ? L"\u5df2\u53d6\u6d88\u6821\u65f6" : L"Time sync canceled"; break;
    case Status::denied: c.detail=zh ? L"\u6821\u65f6\u9700\u8981\u7ba1\u7406\u5458\u6743\u9650" : L"Sync needs admin rights"; break;
    case Status::service: c.detail=zh ? L"\u68c0\u67e5 W32Time \u670d\u52a1" : L"Check W32Time"; break;
    case Status::failed: c.detail=zh ? L"\u6821\u65f6\u5931\u8d25 \u00b7 \u68c0\u67e5\u65f6\u95f4\u6e90" : L"Time sync failed"; break;
    }
    if (report.sync.code && (report.sync.status==Status::service || report.sync.status==Status::failed))
        c.detail+=L" ("+std::to_wstring(report.sync.code)+L")";
    c.tone=Tone::warn;
    return c;
}

// Apart from cancel, worker results are read only after join. An actual
// preflight always supersedes an older, possibly still pending idle check.
struct Monitor {
    using Measure=Reading (*)(const std::atomic_bool&);
    using Sync=clock_sync::Result (*)(const std::atomic_bool&);
#if defined(IMBALANCE_OFFLINE_EXIT_UI) || defined(OFFLINE_UI_CAPTURE)
    Measure measure=nullptr;
    Sync sync=nullptr;
#else
    static constexpr Measure measure=auto_live_runtime::check_clock;
    static constexpr Sync sync=clock_sync::synchronize;
#endif
    std::thread worker;
    std::atomic_bool cancel{false};
    bool syncing=false;
    Report shown{}, result{};
    bool busy() const { return worker.joinable(); }
    bool start(bool change) {
        if (busy()) return false;
#if defined(IMBALANCE_OFFLINE_EXIT_UI) || defined(OFFLINE_UI_CAPTURE)
        if (!measure || (change && !sync)) return false;
#endif
        cancel=false;
        syncing=change;
        result=shown;
        try {
            worker=std::thread([this,change] {
                try {
                    result.sync=change ? sync(cancel) : clock_sync::Result{};
                    const auto status=result.sync.status;
                    if (status==Status::none || status==Status::requested || status==Status::failed ||
                        status==Status::service || status==Status::denied || status==Status::canceled) {
                        if (!cancel) {
                            result.reading=measure(cancel);
                            result.at=GetTickCount64();
                        }
                    }
                } catch (...) {
                    result={};
                    if (change) result.sync.status=Status::failed;
                }
            });
            return true;
        } catch (...) {
            syncing=false;
            shown={};
            if (change) shown.sync.status=Status::failed;
            return false;
        }
    }
    void preflight(Reading value) {
        cancel=true;
        shown={value,{},GetTickCount64()};
    }
    bool poll() {
        if (!busy() || WaitForSingleObject(worker.native_handle(),0)==WAIT_TIMEOUT) return false;
        worker.join();
        syncing=false;
        if (!cancel) shown=result;
        return true;
    }
    void shutdown() {
        cancel=true;
        if (busy()) worker.join();
        syncing=false;
    }
    ~Monitor() { shutdown(); }
};
} // namespace clock_panel
