#pragma once

#include "paper_demo.h"

// A local-only, UI-thread controller shared by the preview and integration tests.
// No networking or real account reconciliation is implemented here.
namespace paper_workspace {

class Workspace {
public:
    bool open(const std::wstring& path, const std::string& day, std::string& error) {
        if (attempted_) { error = "Paper ledger already initialized; restart after storage errors"; return false; }
        attempted_ = true;
        const auto result = ledger_.open(path, day, error);
        if (result == trading_ledger::OpenResult::error) return false;
        error.clear();
        return true;
    }

    bool initialized() const { return attempted_; }
    trading_ledger::Snapshot snapshot() { return ledger_.snapshot(); }

    bool run(bool demo_source, const std::vector<market::Row>& rows,
             const market::Filter& filter, trading_ledger::Session session,
             const simulation::Settings& settings, const std::string& day,
             paper_demo::Report& report, std::string& error) {
        report = {};
        if (!demo_source) { error = "Durable paper runs require built-in Demo data"; return false; }
        const auto current = ledger_.snapshot();
        if (!current.available) { error = "Paper ledger unavailable"; return false; }
        if (current.review_required || current.unresolved) {
            report.unresolved = true;
            error = "Paper history requires review or has unresolved outcomes";
            return false;
        }
        return paper_demo::run(rows, filter, session, settings, day, ledger_, report, error);
    }

    bool review(unsigned long long revision, const std::string& day, std::string& error) {
        // Ledger confirmation rejects stale revisions and any unresolved submission.
        // Confirming review never erases same-day attempts.
        if (!trading_ledger::valid_day(day) || day < ledger_.active_day()) {
            error = "Invalid or backwards paper day";
            return false;
        }
        if (!ledger_.confirm_review(revision, error)) return false;
        return ledger_.advance_day(day, error);
    }

    bool resolve_as_rejected(trading_ledger::Session session, const std::string& symbol,
                             unsigned long long revision, const std::string& recorded_day,
                             std::string& error) {
        const auto current = ledger_.snapshot();
        if (!current.available || current.revision != revision || current.day != recorded_day) {
            error = "Paper record changed; inspect the current ledger again";
            return false;
        }
        return ledger_.reconcile(session, symbol, trading_ledger::State::rejected, recorded_day, error);
    }

private:
    bool attempted_ = false;
    trading_ledger::Ledger ledger_;
};

inline const char* state_name(trading_ledger::State state) {
    switch (state) {
    case trading_ledger::State::reserved: return "RESERVED";
    case trading_ledger::State::accepted: return "ACCEPTED";
    case trading_ledger::State::rejected: return "REJECTED";
    case trading_ledger::State::blocked: return "BLOCKED";
    case trading_ledger::State::unknown: return "UNKNOWN";
    }
    return "INVALID";
}

} // namespace paper_workspace
