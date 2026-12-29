#include "feed_health.h"
#include <cstdio>

int main() {
    using namespace feed_health;
    int failures = 0;
    auto check = [&](bool value, const char* name) {
        if (!value) { std::printf("FAIL: %s\n", name); ++failures; }
    };
    using exchange_calendar::Status;
    constexpr int open=(9*60+28)*60000, close=(15*60+55)*60000, early=(12*60+55)*60000;
    NasdaqCadence nq;
    for (int stamp : {-1,0,open-1,open+120000,early,close-1,close+300000,86400000})
        nq.observe(stamp);
    nq.observe(open,Status::closed);
    nq.observe(close,Status::unverified);
    check(!nq.observed_seconds() && !nq.span_seconds() && !nq.gap_seconds(),
          "no invented gaps outside the one-second cadence or known sessions");
    nq.observe(open+119999);
    nq.observe(open+119000);
    check(nq.observed_seconds()==1 && nq.span_seconds()==1 && !nq.gap_seconds(),
          "late start and duplicate seconds do not count as gaps");
    nq.observe(open);
    nq.observe(close+3000);
    check(nq.observed_seconds()==3 && nq.span_seconds()==121 && nq.gap_seconds()==118,
          "out-of-order first second extends only its window; no midday gap");
    const auto prior=nq;
    for (int i=1;i<119;++i) nq.observe(open+i*1000);
    check(!nq.gap_seconds() && prior.gap_seconds()==118,"late fill repairs only current snapshot");
    nq.reset();
    check(!nq.observed_seconds() && !nq.gap_seconds() && !nq.span_seconds(),"receiver reset");
    // Known synthetic interval: both endpoints observed, 78 interior seconds absent.
    for (int i=0;i<176;++i) {
        if (i%2 && i<156) continue;
        nq.observe(close+i*1000);
        nq.observe(close+i*1000+999);
    }
    check(nq.span_seconds()==176 && nq.observed_seconds()==98 && nq.gap_seconds()==78,
          "176-second close interval, count missing seconds not missing symbols");
    nq.observe(close+299999);
    check(nq.span_seconds()==300 && nq.gap_seconds()==201,"regular close last millisecond");
    nq.reset();
    for (int stamp : {early-1,early,early+299999,early+300000,close})
        nq.observe(stamp,Status::early_close);
    check(nq.observed_seconds()==2 && nq.gap_seconds()==298,"early close replaces the regular close window");
    Tracker tracker;
    tracker.accept("OLD.NQ", 100);
    tracker.accept("NEW.NQ", 5200);
    check(tracker.observe(Source::udp, "OLD.NQ", 5300, true).state == State::stale &&
          tracker.observe(Source::udp, "NEW.NQ", 5300, true).state == State::recent,
          "a new symbol update does not refresh an old symbol");
    check(tracker.observe(Source::api, "OLD.NQ", 5100, true).state == State::recent &&
          tracker.observe(Source::api, "OLD.NQ", 5101, true).state == State::stale,
          "five-second arrival threshold boundary");
    tracker.accept("OLD.NQ", 5400);
    check(tracker.observe(Source::udp, "OLD.NQ", 5401, true).age_ms == 1,
          "same-symbol update refreshes its own arrival time");
    check(tracker.observe(Source::udp, "OLD.NQ", 5401, false).state == State::stopped,
          "stopped receiver never labels stored data recent");
    check(tracker.observe(Source::demo, "OLD.NQ", 90000, false).state == State::synthetic &&
          tracker.observe(Source::historical, "OLD.NQ", 5401, true).state == State::historical,
          "demo and historical sources do not claim real-time freshness");
    check(tracker.observe(Source::udp, "MISSING.NQ", 6000, true).state == State::missing &&
          tracker.observe(Source::udp, "OLD.NQ", 5399, true).state == State::missing &&
          tracker.observe(Source::none, "OLD.NQ", 6000, true).state == State::missing,
          "missing arrival and backwards monotonic time fail closed");
    tracker.reject();
    tracker.reject();
    tracker.accept("NEW.NQ", 7000);
    check(tracker.rejected() == 2, "valid updates do not erase malformed record count");
    check(tracker.recent_count(7000)==2 && tracker.recent_count(10401)==1,"expire only older row");
    tracker.accept("NEW.NQ",10700);
    tracker.accept("DUP.NQ",10700);
    tracker.forget("NEW.NQ");
    check(tracker.recent_count(10701)==1 && tracker.recent_count(15701)==0 &&
        tracker.recent_count(10701)==1,"same ticks, forget, expiry and clock regression");
    tracker.reset();
    check(tracker.rejected() == 0 &&
          tracker.observe(Source::udp, "NEW.NQ", 7001, true).state == State::missing,
          "source reset removes prior-session arrivals and errors");
    std::printf("%s\n", failures ? "FEED HEALTH TESTS FAILED" : "FEED HEALTH TESTS PASSED");
    return failures ? 1 : 0;
}
