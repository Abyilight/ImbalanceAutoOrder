#pragma once
#include <chrono>
#include <string>

namespace execution_timing {
inline long long now() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
struct Sample {
    long long received=0, parse=-1, rank=-1, validation=0, ledger=0;
    long long dispatch=-1, reply=-1, pre_check=-1, pre_ledger=-1;
    long long entry_sent=0, followup=-1, exit_check=-1, total=-1, peer=0, peer_count=0;
    long long table_us=0, table_count=0, pre_tables=0, pre_table_us=0;
    long long number_reads=0, state_reads=0, lookup_pauses=0, lookup_pause_us=0;
    void submitted(long long first) {
        if (entry_sent || !first) return;
        entry_sent=first;
        if (received && first>=received) dispatch=first-received;
        pre_check=validation; pre_ledger=ledger;
        pre_tables=table_count; pre_table_us=table_us;
    }
};
// Scoped per dispatch thread. No shared clock state, allocation or logging in the wire guard.
inline thread_local Sample* active=nullptr;
struct Scope {
    Sample* previous=active;
    explicit Scope(Sample& sample) { active=&sample; }
    ~Scope() { active=previous; }
};
struct Meter {
    long long Sample::*field;
    long long start;
    explicit Meter(long long Sample::*f):field(f),start(active?now():0){}
    ~Meter() { if (active && start) active->*field+=now()-start; }
};
inline std::string value(long long us) {return us<0 ? "--" : std::to_string(us);}
} // namespace execution_timing
