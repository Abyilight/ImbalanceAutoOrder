#pragma once

#include "exchange_calendar.h"
#include <bitset>
#include <cstdint>
#include <map>
#include <set>
#include <string>

namespace feed_health {

enum class Source { none, demo, historical, udp, api };
enum class State { missing, synthetic, historical, stopped, recent, stale };

struct Observation {
    State state = State::missing;
    std::uint64_t age_ms = 0;
};

// Feed-wide NASDAQ MarketTime buckets, not a per-symbol or packet-loss test.
// One instance per receiver and ET day. Only submit usable primary NQ quotes.
// Count only between actual observations, separately for the two one-second
// publication windows (Nasdaq Equity 4, Rules 4752 and 4754). A delayed update
// in a previously empty second repairs the count; it never refreshes a quote.
class NasdaqCadence {
    template<unsigned Seconds>
    struct Window {
        std::bitset<Seconds> seen;
        unsigned first=Seconds, last=0, observed=0;

        void record(int second, int end) {
            const auto slot=static_cast<unsigned>(second-(end-static_cast<int>(Seconds)));
            if (slot>=Seconds || seen[slot]) return;
            seen[slot]=true;
            if (slot<first) first=slot;
            if (slot>last) last=slot;
            ++observed;
        }
        unsigned span() const { return observed ? last-first+1 : 0; }
    };
    Window<120> open_;
    Window<300> close_;
public:
    void observe(int stamp_ms, exchange_calendar::Status session=exchange_calendar::Status::regular) {
        using exchange_calendar::Status;
        if (session!=Status::regular && session!=Status::early_close) return;
        const int second=stamp_ms/1000;
        if (second<exchange_calendar::kOpen*60) {
            open_.record(second,exchange_calendar::kOpen*60);
        } else {
            const int close=session==Status::early_close ? exchange_calendar::kEarlyClose : exchange_calendar::kClose;
            close_.record(second,close*60);
        }
    }
    unsigned observed_seconds() const { return open_.observed+close_.observed; }
    unsigned span_seconds() const { return open_.span()+close_.span(); }
    unsigned gap_seconds() const { return span_seconds()-observed_seconds(); }
    void reset() { *this={}; }
};

// Arrival age is diagnostic only: it cannot establish exchange time, packet
// ordering, authentication, completeness, or authorization to trade.
class Tracker {
public:
    static constexpr std::uint64_t kRecentMs = 5000;
    void accept(const std::string& symbol,std::uint64_t now) {
        auto [at,added]=arrivals_.try_emplace(symbol,now);
        if (!added) {
            erase_time(at->second);
            at->second=now;
        }
        recent_.insert(now);
    }
    void forget(const std::string& symbol) {
        const auto at=arrivals_.find(symbol);
        if (at==arrivals_.end()) return;
        erase_time(at->second);
        arrivals_.erase(at);
    }
    void reject() { ++rejected_; }
    void reset() { arrivals_.clear(); recent_.clear(); last_count_=0; rejected_ = 0; }
    std::uint64_t rejected() const { return rejected_; }

    // The display uses this for its aggregate without looking up each symbol again.
    size_t recent_count(std::uint64_t now) const {
        if (now<last_count_) {
            recent_.clear();
            for (const auto& e:arrivals_) recent_.insert(e.second);
        }
        last_count_=now;
        while (!recent_.empty() && now>=*recent_.begin() && now-*recent_.begin()>kRecentMs)
            recent_.erase(recent_.begin());
        if (recent_.empty() || *recent_.rbegin()<=now) return recent_.size();
        return static_cast<size_t>(std::distance(recent_.begin(),recent_.upper_bound(now)));
    }

    Observation observe(Source source, const std::string& symbol, std::uint64_t now,
                        bool receiver_running) const {
        if (source == Source::demo) return {State::synthetic, 0};
        if (source == Source::historical) return {State::historical, 0};
        if (source == Source::none) return {};
        const auto found = arrivals_.find(symbol);
        if (found == arrivals_.end() || now < found->second) return {};
        const auto age = now - found->second;
        if (!receiver_running) return {State::stopped, age};
        return {age <= kRecentMs ? State::recent : State::stale, age};
    }

private:
    mutable std::multiset<std::uint64_t> recent_;
    mutable std::uint64_t last_count_=0;
    void erase_time(std::uint64_t time) {
        const auto pos=recent_.find(time);
        if (pos!=recent_.end()) recent_.erase(pos);
    }
    std::map<std::string, std::uint64_t> arrivals_;
    std::uint64_t rejected_ = 0;
};

inline const char* name(State state) {
    switch (state) {
    case State::synthetic: return "DEMO";
    case State::historical: return "HISTORICAL";
    case State::stopped: return "STOPPED";
    case State::recent: return "RECENT / UNVERIFIED";
    case State::stale: return "STALE";
    case State::missing: return "UNKNOWN";
    }
    return "UNKNOWN";
}

} // namespace feed_health
