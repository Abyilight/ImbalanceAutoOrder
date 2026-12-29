#define wmain review_main
#include "ledger_review.cpp"
#undef wmain
#include <fstream>

namespace {
bool prior_dialog_checks() {
    const std::string user="TESTUSER", day="2026-12-16", today="2026-12-17", symbol="MOCK.NQ";
    const auto match = [&](const wchar_t* u, const wchar_t* d, const wchar_t* s, bool checked) {
        return prior_review_dialog::matches(user,day,symbol,u,d,s,checked);
    };
    if (!match(L"TESTUSER",L"2026-12-16",L"MOCK.NQ",true) ||
        match(L"TESTUSER",L"2026-12-16",L"MOCK.NQ",false) ||
        match(L"TESTUSER",L"2026-12-17",L"MOCK.NQ",true) ||
        match(L"ANOTHER",L"2026-12-16",L"MOCK.NQ",true) ||
        match(L"TESTUSER",L"2026-12-16",L"MOCK.NY",true) ||
        match(L"TESTUSER",L"2026-12-16",L"MOCK.NQ extra",true)) return false;

    wchar_t dir[MAX_PATH]{}, file[MAX_PATH]{};
    const DWORD n = GetTempPathW(MAX_PATH,dir);
    if (!n || n >= MAX_PATH || !GetTempFileNameW(dir,L"grv",0,file)) return false;
    struct Cleanup { const wchar_t* path; ~Cleanup() { DeleteFileW(path); } } cleanup{file};
    {
        std::ofstream f(file,std::ios::binary);
        f << "IMBALANCE_LEDGER 1\nDAY 2026-12-16\nRESERVE 0 \"MOCK.NQ\"\nUNKNOWN 0 \"MOCK.NQ\"\n";
        if (!f.flush()) return false;
    }
    std::string error;
    {
        Ledger ledger;
        if (ledger.open(file,today,error,true)!=OpenResult::reconciliation_required) return false;
        const auto saved=ledger.snapshot();
        if (!simple_prior_entry(saved,today) || simple_prior_entry(saved,day) || simple_prior_entry(saved,"")) return false;
        const auto refused = [&](auto mutate) {
            auto copy=saved;
            mutate(copy.records.front());
            return !simple_prior_entry(copy,today);
        };
        if (!refused([](auto& r){r.session=Session::closing;}) || !refused([](auto& r){r.state=State::reserved;}) ||
            !refused([](auto& r){r.cancel_pending=true;}) || !refused([](auto& r){r.request_id="1";}) ||
            !refused([](auto& r){r.order_number="2";}) || !refused([](auto& r){r.conflict_state=-1;}) ||
            !refused([](auto& r){r.partial=true;}) || !refused([](auto& r){r.receipt_order="3";})) return false;
        auto multi=saved;
        multi.records.push_back({Session::opening,"OTHER.NQ",State::unknown});
        if (simple_prior_entry(multi,today)) return false;
        int prompts=0, verifies=0;
        bool consent=false, identity=true;
        std::string observed=today;
        const auto run=[&](const std::string& when) {
            return guide_prior_entry(ledger,user,when,[&](const auto& u,const auto& d,const auto& s) {
                ++prompts;
                return u==user && d==day && s==symbol && consent;
            },[&](std::string& after,std::string&) {
                ++verifies;
                after=observed;
                return identity;
            },error);
        };
        if (run(day)!=GuidedResult::console || prompts || verifies ||
            run(today)!=GuidedResult::canceled || prompts!=1 || verifies) return false;
        consent=true;
        identity=false;
        if (run(today)!=GuidedResult::failed || verifies!=1) return false;
        identity=true;
        observed="2026-12-18";
        if (run(today)!=GuidedResult::failed || ledger.revision()!=saved.revision ||
            !ledger.snapshot().unresolved || ledger.confirm_review(saved.revision,error)) return false;
        observed=today;
        if (run(today)!=GuidedResult::recorded || run(today)!=GuidedResult::console || verifies!=3 ||
            ledger.confirm_review(saved.revision,error) || ledger.advance_day(today,error)) return false;
    }
    Ledger reopened;
    if (reopened.open(file,today,error,true)!=OpenResult::reconciliation_required) return false;
    const auto saved=reopened.snapshot();
    return saved.available && !saved.unresolved && saved.review_required && saved.day==day &&
        saved.records.size()==1 && saved.records.front().state==State::accepted &&
        !saved.records.front().accepted_this_run && !saved.records.front().evidence() &&
        reopened.confirm_review(saved.revision,error) &&
        reopened.reserve(Session::opening,symbol,5,day,error)==ReserveResult::duplicate &&
        reopened.advance_day(today,error) && reopened.snapshot().day==today;
}

bool guidance_checks() {
    Snapshot snapshot;
    snapshot.available = snapshot.review_required = snapshot.unresolved = true;
    snapshot.day = "2026-12-16";
    snapshot.records = {
        {Session::opening,"DEMO.NQ",State::unknown},
        {Session::closing,"DEMO.NQ",State::accepted,"REQ2","ORD2",true},
        {Session::opening,"OTHER.NY",State::rejected,"REQ3","ORD3"}
    };
    const auto render = [&](const std::string& day, bool only=true) {
        std::ostringstream out;
        auto* saved = std::cout.rdbuf(out.rdbuf());
        display(snapshot,day,only);
        std::cout.rdbuf(saved);
        return out.str();
    };
    const auto has = [](const std::string& text, const char* part) {
        return text.find(part)!=std::string::npos;
    };
    const auto prior = render("2026-12-17");
    if (!has(prior,"Unresolved claims: 2") ||
        !has(prior,"DEMO.NQ [entry]  UNKNOWN  request=-  order=-") ||
        !has(prior,"DEMO.NQ [exit]  ACCEPTED  request=REQ2  order=ORD2  cancel pending") ||
        !has(prior,"prior-day ledger; no status queries") ||
        !has(prior,"Manual check only") || !has(prior,"original terminal state") ||
        has(prior,"Use status") || has(prior,"OTHER.NY") ||
        !has(prior,"review cannot clear") || !has(prior,"leave locked") ||
        !has(render("2026-12-17",false),"OTHER.NY [entry]  REJECTED")) return false;
    const auto same = render(snapshot.day);
    if (!has(same,"Manual check only") || !has(same,"today's pending cancel") ||
        has(same,"original terminal state")) return false;
    snapshot.records[0].request_id = "REQ1";
    if (!has(render(snapshot.day),"Use status to check today's order")) return false;
    snapshot.records[0].conflict_state = kInvalidReport;
    const auto conflict = render(snapshot.day);
    if (!has(conflict,"INVALID REPORT") || !has(conflict,"Manual check only") ||
        has(conflict,"Use status to check today's order")) return false;
    for (const auto* invalid : {"", "2026-12-15"}) {
        const auto blocked = render(invalid);
        if (!has(blocked,"check the clock") || has(blocked,"Use status") ||
            has(blocked,"resolve only")) return false;
    }
    snapshot.unresolved = false;
    snapshot.records.clear();
    if (!has(render(snapshot.day),"Account review required")) return false;
    snapshot.review_required = false;
    if (!has(render(snapshot.day),"does not verify positions")) return false;
    snapshot.available = false;
    return has(render(snapshot.day),"Ledger unavailable");
}
}

int main() {
    if (!prior_dialog_checks()) { std::cerr << "Guided review checks failed\n"; return 1; }
    std::cout << "GUIDED PRIOR REVIEW PASSED (OFFLINE)\n";
    if (!guidance_checks()) { std::cerr << "Ledger guidance checks failed\n"; return 1; }
    std::cout << "PENDING AND REVIEW GUIDANCE PASSED (SYNTHETIC SNAPSHOTS)\n";
    for (const auto* input : {L"launch", L"session", L"--draft", L"submit", L"cancel", L"--guided-en extra", L"--guided-zh=approve"}) {
        wchar_t name[] = L"review";
        std::wstring option(input);
        wchar_t* args[] = {name,option.data()};
        if (review_main(2,args) != 2) return 1;
    }
    std::string reason;
    live_order::Connection closed([&](const auto&, const auto& trace, auto) { reason = trace.result; });
    for (const auto* target : {"/GetEnvironment?extra", "/ExecuteOrder?", "/CancelOrder?", "/Flatten", "/GetOrderState?ordernumber=",
            "/GetOrderState?ordernumber=0", "/GetOrderNumber?requestid=ABC&x=y",
            "/GetOrderNumber?requestid=X\r\n", "/GetOrderNumber?requestid=%23"}) {
        reason.clear();
        if (status_query(target) || !closed.get_ppro_single(target).definitely_unsent ||
            reason != "review_query_blocked") return 1;
    }
    for (const auto& target : {std::string(live_order::kGetEnvironment),
            trading_desk::order_number_path("REQ-01"), trading_desk::state_path("ORD_01")}) {
        reason.clear();
        if (!closed.get_ppro_single(target).definitely_unsent ||
            reason != "invalid_request_or_socket_closed") return 1;
    }
    if (!status_query(trading_desk::order_number_path("REQ-01")) ||
        !status_query(trading_desk::state_path("ORD_01"))) return 1;
    Ledger isolated;
    const SessionBinding binding{};
    std::istringstream input("unused\n");
    auto* saved = std::cin.rdbuf(input.rdbuf());
    process_record(isolated,binding,"cancel");
    process_record(isolated,binding,"submit");
    std::cin.rdbuf(saved);
    if (input.tellg()!=0 || !isolated.snapshot().records.empty()) return 1;
    std::cout << "LEDGER REVIEW GUARDS PASSED (OFFLINE)\n";
    return 0;
}
