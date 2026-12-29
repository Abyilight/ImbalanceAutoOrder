#pragma once

#include "auto_live.h"
#include "fill_totals.h"

namespace day_guard {

using trading_ledger::Session;
using trading_ledger::Ledger;
using trade_audit::Log;
using auto_live::Plan;
using fill_totals::Entry;

template<class Lookup>
bool resolve_exit(Plan& plan, std::string& issue, Lookup lookup) {
    const std::string market_type = plan.opening ? "MOO" : "MOC";
    const std::string limit_type = plan.opening ? "LOO" : "LOC";
    const bool dual = plan.exit_kind == market_type + "+" + limit_type;
    if (!plan.exit.requested || !market::live_selection(plan.filter.market) ||
        plan.filter.market.find('+') != std::string::npos ||
        (!dual && plan.exit_kind != market_type && plan.exit_kind != limit_type)) {
        issue = "Select the market and the correct auction types.";
        return false;
    }
    const auto read = [&](const std::string& kind, auction_exit::Plan& option) {
        const auto scope = plan.filter.market + "." + kind;
        option.requested = true;
        // A window may start after the first leg of a pair has expired.
        const int start = dual && kind == market_type ? 0 : plan.window.start_second;
        if (!lookup(scope,start,option,issue)) {
            issue = "[" + scope + "] " + issue;
            return false;
        }
        if (option.cover_only()) {
            if (kind=="LOC" && auto_live::valid_cover(plan,option)) return true;
            issue = "[" + scope + "] Buy-only LOC requires a short-only Nasdaq strategy.";
            return false;
        }
        if (option.kind != kind || !auction_exit::paired_route(option.sell,option.buy)) {
            issue = "[" + scope + "] Check both sides, auction type, gateway and destination.";
            return false;
        }
        return true;
    };
    auction_exit::Plan first, second;
    if (!read(dual ? market_type : plan.exit_kind,first) || (dual && !read(limit_type,second))) return false;
    if (dual && second.cutoff <= plan.route_deadline(first)) {
        issue = "The limit cutoff must be after the market cutoff.";
        return false;
    }
    plan.exit = std::move(first);
    plan.later = std::move(second);
    return true;
}

// Legacy offline fixtures only. The live executable resolves from a fresh
// PPro8 scan and never consults an INI as a template source.
inline bool load_exit(const std::filesystem::path& directory, Plan& plan, std::string& issue) {
    return resolve_exit(plan,issue,[&](const std::string& scope,int start,auction_exit::Plan& option,std::string& detail) {
        return auction_exit::load_checked(directory / L"auction_exit.ini",scope,plan.opening,start,option,detail);
    });
}

inline bool unchanged(const std::filesystem::path& directory, const std::vector<Plan>& plans, std::string& issue) {
    const auto same = [](const auction_exit::Plan& a,const auction_exit::Plan& b) {
        return a.kind==b.kind && a.sell==b.sell && a.buy==b.buy && a.cutoff==b.cutoff &&
               a.cover_class==b.cover_class;
    };
    for (const auto& session : plans) for (const auto& plan : auto_live::by_market(session)) {
        if (!plan.exit.requested) continue;
        auto fresh = plan;
        if (!load_exit(directory,fresh,issue)) return false;
        if (!same(fresh.exit,plan.exit) || !same(fresh.later,plan.later)) {
            issue = "Auction exit setup changed. Review both templates and cutoff again.";
            return false;
        }
    }
    return true;
}

inline const char* reached(const Plan& plan, const fill_totals::Totals& n) {
    if (plan.fill_usd.units && n.units >= plan.fill_usd.units) return "filled_usd";
    if (plan.fill_shares && n.shares >= plan.fill_shares) return "filled_shares";
    if (plan.fill_symbols && n.symbols >= plan.fill_symbols) return "filled_symbols";
    return nullptr;
}

inline std::string usd(long long units) {
    const auto scale = auto_live::kPriceScale;
    return std::to_string(units/scale) + "." + std::to_string(scale + units%scale).substr(1);
}

// No account-level wildcard and no cancellation of an order acquired on restart.
// Persist one attempt for each verified open order. Send the whole batch before
// reconciliation: a lost response for one order must not strand the others.
template<class Gateway, class Allowed>
bool cancel_all(Ledger& ledger, const std::string& day, Gateway& gateway, Allowed allowed,
                Log& audit, std::ostream& out) {
    std::vector<trading_ledger::Record> batch;
    struct Observation { trading_ledger::Record record; int state; bool receipt; };
    std::vector<Observation> deferred;
    const auto snapshot = ledger.snapshot();
    if (!snapshot.available || snapshot.day != day || snapshot.review_required || snapshot.unresolved) return false;
    bool ok = true;
    std::string error;
    for (const auto& r : snapshot.records) {
        if (!r.accepted_this_run || r.state != trading_ledger::State::accepted ||
            r.terminal_state || r.cancel_final_state) continue;
        if (r.order_number.empty() || r.request_id.empty() || r.cancel_pending || r.conflict_state || !allowed()) {
            ok = false;
            continue;
        }
        const auto reply = gateway(trading_desk::state_path(r.order_number));
        const int state = trading_desk::checked_state(reply,r.order_number,r.request_id,r.symbol);
        if (state < 3 || trading_ledger::regressed(r.evidence(),state)) {
            if (state) deferred.push_back({r,state,false});
            audit.write("cancel_unverified",{{"symbol",r.symbol},{"state",std::to_string(state)}},true);
            ok = false;
            continue;
        }
        if (!ledger.observe_state(r.session,r.symbol,r.order_number,day,state,error)) {
            ok=false;
            continue;
        }
        if (state >= 5) continue;
        if (!gateway.prepare() || !allowed() || !audit.good() ||
            !ledger.begin_limit_cancel(r.symbol,r.order_number,day,error,r.session)) {
            ok = false;
            continue;
        }
        batch.push_back(r);
        if (!audit.write("limit_cancel_attempt",{{"symbol",r.symbol},{"order",r.order_number},
                 {"leg",r.session==Session::opening ? "entry" : "exit"}},true)) {
            ok = false;
            break;
        }
        const auto target = "/CancelOrder?type=ordernumber&ordernumber=" + order_acceptance::encode(r.order_number);
        const auto receipt = gateway(target,[&] { return allowed() && audit.good(); });
        // Neither an HTTP success nor an empty response proves cancellation.
        const int echo = order_acceptance::cancel_echo(receipt,r);
        if (echo) deferred.push_back({r,echo,true});
        audit.write("limit_cancel_reply",{{"symbol",r.symbol},{"status",std::to_string(receipt.status)},
                     {"framed",receipt.framed ? "true" : "false"},
                     {"definitely_unsent",receipt.definitely_unsent ? "true" : "false"}},true);
    }
    // Record conflicts after dispatching unrelated requests. An invalid echo
    // locks its own order for review, never grants a retry or hides other orders.
    for (const auto& note : deferred) {
        const auto& r=note.record;
        if (!ledger.observe_state(r.session,r.symbol,r.order_number,day,note.state,error,note.receipt)) ok=false;
    }
    const auto deadline = GetTickCount64()+3000;
    do {
        for (auto it=batch.begin(); it!=batch.end();) {
            if (!allowed()) return false;
            const auto& r = *it;
            const auto reply = gateway(trading_desk::state_path(r.order_number));
            const int state = trading_desk::checked_state(reply,r.order_number,r.request_id,r.symbol);
            if (state && !ledger.observe_state(r.session,r.symbol,r.order_number,day,state,error)) {
                ok = false;
                it=batch.erase(it);
            } else if (state >= 5) {
                if (!ledger.finish_cancel(r.session,r.symbol,r.order_number,day,state,error)) ok = false;
                audit.write("limit_cancel_terminal",{{"symbol",r.symbol},{"state",std::to_string(state)}},true);
                out << "Cancel check: " << r.symbol << " / terminal state " << state << '\n';
                it=batch.erase(it);
            } else ++it;
        }
        if (batch.empty()) break;
        Sleep(75); // Status queries only. Never repeat a cancel request.
    } while (GetTickCount64()<deadline);
    return ok && batch.empty() && audit.good() && !ledger.snapshot().unresolved;
}

constexpr int kPassiveTailSeconds = 120;
inline constexpr bool passive_poll_slot(int until_start, bool last_session, int since_end) {
    return until_start>120 || (last_session && since_end>=0 && since_end<kPassiveTailSeconds);
}
enum class PollSlot { open, closed, invalid };
class Monitor {
    struct Pending {
        Plan plan;
        int state;
        auction_exit::ExecutionTimes times;
        ULONGLONG missing_since = 0;
        bool done = false;
        int reported_state = 0;
        long long reported_shares = -1;
        bool contradicts(long long filled) const {
            return (state>=8 && filled) || (state==5 && filled>=plan.settings.shares);
        }
    };
    std::vector<Entry> entries_;
    std::vector<Pending> progress_;
    fill_totals::Tracker tracker_;
    fill_totals::Totals totals_;
    size_t cursor_ = 0;
    ULONGLONG check_state_at_ = 0;
    bool passive_run_ = false, left_for_review_ = false;
    const char* conflict_ = nullptr;
    unsigned read_failures_ = 0;

    bool unavailable(const char* why, Log& audit, std::ostream& out) {
        if (!passive_run_ || !audit.good() || hit || review_only) return false;
        if (++read_failures_ > 1) return leave_for_review(why,audit,out);
        // One new read-only poll in an eligible idle slot. Never resubmit.
        hold=true;
        next=GetTickCount64()+500;
        out << "Tracking read unavailable. Rechecking once.\n" << std::flush;
        return audit.write("passive_read_retry",{{"detail",why}},true);
    }
    bool failed(const char* code, bool retryable, Log& audit, std::ostream& out) {
        if (!audit.write("tracking_read_failed",{{"detail",code}},true)) return false;
        return retryable && unavailable(code,audit,out);
    }
    bool record_conflict(const char* code, auto_live::Runner& runner, Log& audit, std::ostream& out) {
        conflict_=code;
        runner.entries_stopped=true;
        out << "POSITION REVIEW: " << code << ". Verify orders and positions in PPro8.\n" << std::flush;
        return audit.write("tracking_read_failed",{{"detail",code}},true) &&
               audit.write("position_review_required",{{"detail",code}},true);
    }
public:
    explicit Monitor(bool passive_run=false) : passive_run_(passive_run) {}
    bool left_for_review() const { return left_for_review_; }
    const char* conflict_reason() const { return conflict_; }
    bool connection_failed(order_acceptance::LinkIssue issue, bool eligible, Log& audit, std::ostream& out) {
        using Issue=order_acceptance::LinkIssue;
        const char* code=issue==Issue::connect ? "tracking_connect" :
            issue==Issue::listener ? "tracking_listener" : issue==Issue::peer ? "tracking_peer" :
            issue==Issue::environment ? "tracking_environment" : "tracking_identity";
        return failed(code,eligible && issue==Issue::connect,audit,out);
    }
    bool list_pending(const char* why, Log& audit, std::ostream& out) const {
        bool logged=true;
        for (size_t i=0;i<entries_.size();++i) {
            if (progress_[i].done) continue;
            const auto& e=entries_[i];
            out << "UNVERIFIED ENTRY: " << e.ticket.symbol << " / " << e.order << '\n' << std::flush;
            if (!audit.write("position_review_required",{{"symbol",e.ticket.symbol},
                    {"order",e.order},{"detail",why}},true)) logged=false;
        }
        return logged;
    }
    bool leave_for_review(const char* why, Log& audit, std::ostream& out) {
        if (!passive_run_ || !audit.good() || hit || review_only || !active()) return false;
        out << (std::string_view(why)=="passive_timeout"
            ? "POSITION REVIEW: Tracking timed out. Check open orders and fills in PPro8.\n"
            : "POSITION REVIEW: Tracking off. Check open orders and fills in PPro8.\n") << std::flush;
        if (!list_pending(why,audit,out)) return false;
        // Retain the ledger, tracker history and pending states untouched.
        left_for_review_=true;
        hold=false;
        return true;
    }
    bool hit = false, hold = false, review_only = false;
    ULONGLONG next = 0;
    bool active() const {
        return !left_for_review_ && std::any_of(progress_.begin(),progress_.end(),[](const auto& p){return !p.done;});
    }
    void add(const Plan& plan,const live_order::Ticket& ticket,const std::string& order,
             const std::string& request,int state,const auction_exit::ExecutionTimes& times) {
        if (plan.fill_limits() || plan.exit.requested || plan.any_exits() || plan.later.enabled()) passive_run_=false;
        const bool pending=active();
        entries_.push_back({ticket,order,request});
        progress_.push_back({plan,state,times});
        // Keep the existing cadence when multiple passive entries are accepted.
        if (!passive_run_ || !pending) next = 0;
    }

    template<class Gateway, class Allowed>
    bool poll(Gateway& gateway, Allowed allowed, Ledger& ledger, const std::string& day,
              auto_live::Runner& runner, auto_live::FeedRows& feed, Log& audit, std::ostream& out,
              const std::function<PollSlot()>& slot={}) {
        if (hit || conflict_ || !allowed() || !audit.good()) return false;
        if (!active()) return true;
        const auto& user=entries_.front().ticket.user;
        const auto can_retry=[&] { return passive_run_ && runner.watches.empty() && allowed(); };
        // Recheck before opening a new read and again after connection,
        // identity and writable waits. Only a known zero-byte slot closure
        // is a deferral; never disguise an identity/clock failure as one.
        bool deferred=false;
        const auto read=[&](const std::string& path) -> order_acceptance::Reply {
            if (!passive_run_ || !slot) return gateway(path);
            const auto guard=[&] {
                const auto status=allowed() ? slot() : PollSlot::invalid;
                deferred=status==PollSlot::closed;
                return status==PollSlot::open;
            };
            if (!guard()) return {0,false,{},true};
            auto reply=gateway(path,guard);
            deferred=deferred && reply.definitely_unsent && reply.link_issue==order_acceptance::LinkIssue::none;
            return reply;
        };
        const auto& clock=runner.execution_clock ? runner.execution_clock : progress_.front().times.now;
        auto report=read(auction_exit::query("GetTransactions",user));
        // Pin one guarded ET receipt for the entire snapshot, before XML
        // parsing, audit writes or a potentially slow status read for another order.
        if (!report.transactions_et_ms && clock && report.framed) report.transactions_et_ms=clock();
        if (deferred) return true;
        if (report.link_issue!=order_acceptance::LinkIssue::none)
            return connection_failed(report.link_issue,can_retry(),audit,out);
        if (report.framed && report.transactions_et_ms &&
            (*report.transactions_et_ms<0 || *report.transactions_et_ms>=86400000)) {
            record_conflict("report_clock",runner,audit,out);
            return false;
        }
        fill_totals::Totals now;
        std::optional<fill_totals::Totals> uncontested;
        bool unreadable=false;
        const char* detail=nullptr;
        // Only auto-exit tickets have a first-byte clock. Never invent one
        // for manual legs, including those in another window of the same run.
        const auto timing=[&](size_t i) {
            const auto& p=progress_[i];
            return p.plan.exit.enabled() ? &p.times : nullptr;
        };
        if (!tracker_.read(report,user,day,entries_,now,&unreadable,&detail,
                [&](size_t i,long long shares){ return progress_[i].contradicts(shares); },&uncontested,timing)) {
            if (!uncontested) {
                if (failed(detail,unreadable && can_retry(),audit,out)) return true;
                runner.entries_stopped=true;
                out << "POSITION REVIEW: Missing or inconsistent execution report. Orders may still be open.\n" << std::flush;
                return false;
            }
            // Contradictory execution evidence always stops the run. Independent
            // current-run fills alone can still require the limit-cancel batch.
            if (!record_conflict(detail,runner,audit,out)) return false;
            now=*uncontested;
        }
        const auto* reason=reached(progress_.front().plan,now);
        if (conflict_ && !reason) return false;
        if (reason) {
            hit=true;
            runner.entries_stopped=true;
        }
        if (reason || now.units!=totals_.units || now.shares!=totals_.shares || !next) {
            totals_=now;
            out << "ENTRY FILLS: USD " << usd(now.units) << " / shares " << now.shares
                << " / symbols " << now.symbols << '\n' << std::flush;
            if (!audit.write("entry_fills",{{"gross_usd",usd(now.units)},{"shares",std::to_string(now.shares)},
                {"symbols",std::to_string(now.symbols)}},reason!=nullptr)) return false;
        }
        if (reason) {
            out << "FILL LIMIT: " << reason << ". Stopping new orders. Canceling this run's working orders.\n" << std::flush;
            if (!audit.write("fill_limit_reached",{{"reason",reason}},true)) return false;
            const bool verified=cancel_all(ledger,day,gateway,allowed,audit,out);
            if (verified) runner.watches.clear(); // Terminal orders, not proof of flat positions.
            out << "POSITION REVIEW: " << (verified ? "No tracked working orders left at last check."
                : "Cancellation incomplete or uncertain. Do not retry automatically.")
                << " Verify all orders, late fills and positions in PPro8. No flatten.\n" << std::flush;
            audit.write("position_review_required",{{"detail",verified ? "fill_limit_terminal_check" : "cancel_unresolved"}},true);
            return verified && !conflict_;
        }
        const bool passive=std::none_of(progress_.begin(),progress_.end(),[](const Pending& p) {
            return !p.done && (p.plan.fill_limits() || p.plan.exit.enabled());
        });
        const auto tick=GetTickCount64();
        // One round-robin state refresh per interval. All fills above are checked
        // on every poll; known terminal orders never need another state request.
        if (tick>=check_state_at_) {
            for (size_t n=0;n<entries_.size();++n) {
                const auto i=cursor_++%entries_.size();
                auto& p=progress_[i];
                if (p.done || p.state>=5) continue;
                const auto& e=entries_[i];
                const auto status=read(trading_desk::state_path(e.order));
                if (deferred) { --cursor_; break; }
                if (status.link_issue!=order_acceptance::LinkIssue::none)
                    return connection_failed(status.link_issue,can_retry(),audit,out);
                const auto state=trading_desk::checked_state(status,e.order,e.request,e.ticket.symbol);
                std::string error;
                if (!state) {
                    const bool outage=!status.definitely_unsent && !status.foreign_order &&
                        (!status.framed || status.status>=500);
                    return failed(outage?"state_unavailable":"state_invalid",outage && can_retry(),audit,out);
                }
                if (!ledger.observe_state(Session::opening,e.ticket.symbol,e.order,day,state,error) || state<3)
                    return failed("state_not_verified",false,audit,out);
                read_failures_=0;
                p.state=state;
                if (p.contradicts(tracker_.shares_for(e.order))) {
                    record_conflict("state_fill_conflict",runner,audit,out);
                    return false;
                }
                check_state_at_=tick+(passive ? 500 : 200);
                if (state>=5) {
                    // The report was requested BEFORE this terminal observation.
                    // A partial cancel can include another fill in between.
                    hold=true;
                    next=0;
                    return true;
                }
                break;
            }
        }
        if (!deferred) read_failures_=0;
        next=GetTickCount64()+(passive ? 500 : 100);
        hold=false;
        for (size_t i=0;i<entries_.size();++i) {
            const auto& e=entries_[i];
            auto& p=progress_[i];
            const long long filled=tracker_.shares_for(e.order);
            const auto size=p.plan.settings.shares;
            if (p.done) continue;
            if (((p.state==4 || p.state==5) && !filled) || ((p.state==6 || p.state==7) && filled!=size)) {
                if (!p.missing_since) p.missing_since=tick;
                if (tick-p.missing_since>=3000) return failed("fill_missing",false,audit,out);
                hold=true;
                continue;
            }
            p.missing_since=0;
            if (p.reported_state!=p.state || p.reported_shares!=filled) {
                const auto* status=p.state==9 ? "Rejected" : p.state==8 ? "Cancelled" :
                    p.state==5 ? "Part cancelled" : p.state>=6 ? "Filled" :
                    filled==size ? "Awaiting terminal" : filled ? "Part filled" : "Working";
                const auto amount=auto_live::format_usd(tracker_.units_for(e.order),true);
                out << "ENTRY STATUS: " << e.ticket.symbol << " / " << status << " / "
                    << filled << '/' << size << " / $" << amount << '\n' << std::flush;
                if (!audit.write("entry_status",{{"symbol",e.ticket.symbol},{"state",std::to_string(p.state)},
                    {"window_id",p.plan.window_id()},{"strategy",std::to_string(p.plan.strategy_index)},
                    {"status",status},{"shares",std::to_string(filled)},{"ordered",std::to_string(size)},
                    {"gross_usd",amount}},p.state>=5)) return false;
                p.reported_state=p.state;
                p.reported_shares=filled;
                if (p.state==9 && runner.rejected_entry) runner.rejected_entry(e.ticket);
            }
            if (p.state<5) continue;
            if (p.plan.exit.enabled() && filled && !review_only) {
                if (hold) continue;
                bool dispatch_started=false;
                if (!submit_exit(p,e,report,gateway,allowed,ledger,day,runner,feed,audit,out,dispatch_started)) {
                    runner.entries_stopped=true;
                    out << "POSITION REVIEW: " << e.ticket.symbol
                        << " / auction exit not verified. Check orders and positions in PPro8 now. No retry.\n" << std::flush;
                    if (!audit.write("position_review_required",{{"symbol",e.ticket.symbol},
                        {"detail",dispatch_started?"exit_unverified":"exit_not_sent"}},true)) return false;
                    if (dispatch_started || !p.plan.fill_limits() || !allowed()) return false;
                    // Missing a cutoff or quote must not strand OTHER working
                    // DAY orders. Keep only fill checks and exact cancellations.
                    review_only=true;
                    p.done=true;
                    next=0;
                    if (!active()) return false;
                    out << "New orders disabled. Monitoring remaining orders for fill limits only.\n" << std::flush;
                    return true;
                }
                p.done=true;
                next=0; // Re-read account activity before any further dispatch.
                break;
            }
            p.done=true;
        }
        return true;
    }

private:
    template<class Gateway, class Allowed>
    static bool submit_exit(Pending& p,const Entry& entry,const order_acceptance::Reply& report,
                            Gateway& gateway,Allowed allowed,Ledger& ledger,const std::string& day,
                            auto_live::Runner& runner,auto_live::FeedRows& feed,Log& audit,std::ostream& out,
                            bool& dispatch_started) {
        const auto& t=entry.ticket;
        const auto& plan=p.plan;
        const auction_exit::Plan* chosen=nullptr;
        const int received=report.transactions_et_ms.value_or(-1);
        const auto deadline=GetTickCount64()+auction_exit::kConfirmationMs;
        const auto in_window=[&] {
            if (!allowed() || !audit.good() || GetTickCount64()>=deadline || !p.times.now) return false;
            const auto stamp=p.times.now();
            if (stamp < 0) return false;
            const auto* current=plan.exit_at(stamp/1000);
            return current && (!chosen || current==chosen);
        };
        if (!in_window()) return false;
        auction_exit::Watch watch;
        watch.entry=t;
        watch.entry_order=entry.order;
        watch.entry_request=entry.request;
        const auto fills=auction_exit::fills(report,t,entry.order,day,entry.request,&watch.entry_history);
        if (!fills || !fills->shares || !p.times.covers(watch.entry_history,false,received)) return false;
        const auto held=auction_exit::position(gateway(auction_exit::query("GetOpenPositions",t.user)),t.user,t.symbol);
        if (!held || held->shares!=fills->shares || held->account!=fills->account ||
            auction_exit::working_orders(gateway(auction_exit::query("GetOpenOrders",t.user)),t.symbol,
                                        entry.order,entry.request)!=auction_exit::Working::clear) return false;
        if (plan.later.cover_only()) return false;
        if (plan.exit.cover_only()) {
            // A live Buy can open a long. Only cover this run's exact,
            // terminal short fill, never a stale or unrelated short position.
            if (!auto_live::valid_cover(plan,plan.exit) || !plan.catalog_templates ||
                !auto_live::exact_entry(plan) || t.side!="short" || t.order_name!=plan.sell ||
                !market::primary_listing(t.symbol,"Q") || held->shares>=0 ||
                (p.state!=5 && p.state!=6 && p.state!=7)) return false;
        }
        watch.initial=*held;
        watch.remaining=std::llabs(held->shares);
        // A DAY fill and the account checks may straddle the switch. Select
        // once, after those checks. A change after reservation blocks the
        // first byte; it never authorizes another claim or a different send.
        const int decision=p.times.now();
        if (decision<0 || !(chosen=plan.exit_at(decision/1000))) return false;
        const auto& exit=*chosen;
        std::optional<auto_live::Arrival> quote;
        std::string limit;
        if (exit.limit()) {
            quote=feed.current_quote(t.symbol);
            if (!quote || !auto_live::matches_venue(quote->row,plan)) return false;
            auto row=quote->row;
            row.side=t.side=="buy" ? "B" : "S"; // Direction belongs to the position, not a later imbalance.
            if (auto_live::exit_price(row,plan,limit,chosen)) return false;
        }
        const auto safe=[&] {
            if (!in_window()) return false;
            if (!quote) return true;
            const auto tick=GetTickCount64();
            return tick>=quote->tick && tick-quote->tick<=auto_live::kFreshMs && feed.still_current(*quote) &&
                   auto_live::time_valid(quote->row,p.times.now(),plan.window.start_second*1000);
        };
        if (!safe()) return false;
        const auto exchange=[&](const std::string& path) -> order_acceptance::Reply {
            if (path.compare(0,14,"/ExecuteOrder?")!=0) return gateway(path);
            if (!audit.write("auction_exit_attempt",{{"symbol",t.symbol},{"type",exit.kind},
                {"window_id",plan.window_id()},{"strategy",std::to_string(plan.strategy_index)},
                {"venue",plan.filter.market},{"decision_et_ms",std::to_string(decision)},
                {"cutoff_et",auto_live_window::format_time(plan.cutoff(exit))},
                {"shares",std::to_string(watch.remaining)},{"limit",limit}},true)) return {0,false,{},true};
            return gateway(path,[&]{return safe() && p.times.start(true) &&
                    p.times.exit >= decision && plan.exit_at(p.times.exit/1000)==chosen;});
        };
        int state=0;
        std::string error;
        const auto path=auction_exit::executable_path(t,exit,watch.remaining,limit);
        if (path.empty()) return false;
        dispatch_started=true;
        const auto result=trading_desk::dispatch_path(ledger,Session::closing,t.symbol,
            path,day,exchange,
            [&]{return gateway.prepare() && safe();},error,&watch.order,&state,&watch.request);
        audit.write("auction_exit_result",{{"symbol",t.symbol},{"window_id",plan.window_id()},
            {"strategy",std::to_string(plan.strategy_index)},{"result",auto_live::result_name(result)},{"detail",error}},true);
        if (result!=trading_desk::Result::accepted || watch.order.empty()) return false;
        watch.times=p.times;
        if (!auction_exit::reconcile(watch,state,day,gateway,error,&ledger)) return false;
        auto_live::Runner::show_exit(watch,out);
        if (!watch.flat) runner.watches.push_back(std::move(watch));
        return true;
    }
};
} // namespace day_guard
