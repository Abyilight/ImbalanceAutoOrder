#define WIN32_LEAN_AND_MEAN
#include "mock_cancel.h"
#include "entry_rejection.h"
#include <fstream>

namespace {
using namespace trading_desk;
using order_acceptance::Reply;
int failures = 0;
void check(bool ok, const char* message) {
    if (!ok) { std::printf("FAIL: %s\n", message); ++failures; }
}

Reply ok(const std::string& value) {
    return {200, true, "{\"Responce\":{\"Success\":true,\"Content\":" + value + "}}"};
}

Reply xml_ok(const std::string& value) {
    return {200, true, "<Response><Success>true</Success><Content>" + value + "</Content><Errors></Errors></Response>"};
}

Reply axiom_state(int code) {
    static const char* descriptions[] = {"", "Holding", "Pending", "Accepted", "Part Filled", "Part Cancelled",
                                        "Multi Filled", "Filled", "Cancelled", "Rejected", "Junked"};
    return xml_ok("<OrderState state=\"" + std::to_string(code) + "\" description=\"" + descriptions[code] +
                  "\" fillCount=\"" + (code == 6 ? "2" : code == 4 || code == 5 || code == 7 ? "1" : "0") + "\" />");
}

struct Mock {
    std::vector<std::string> paths;
    std::vector<Reply> replies;
    Reply operator()(const std::string& path) {
        const size_t i = paths.size();
        paths.push_back(path);
        if (i >= replies.size()) { check(false, "unexpected request or retry"); return {}; }
        return replies[i];
    }
};

void check_rejection_binding() {
    using Issue=order_acceptance::LinkIssue;
    const auto check_batch=[](Issue issue,const std::string& body,const char* expected,bool available=false) {
        Reply reply{200,true,body};
        reply.link_issue=issue;
        auction_exit::Xml doc;
        const char* failure=nullptr;
        const auto* trader=entry_rejection::read_batch(reply,"MOCK",doc,failure);
        check((trader!=nullptr)==available && (expected ? failure && std::string_view(failure)==expected : !failure),
              "optional rejection details never hide a broken Live binding");
    };
    const std::string empty=R"(<Trader name="MOCK"/>)";
    check_batch(Issue::none,empty,nullptr,true);
    check_batch(Issue::none,"<truncated",nullptr);
    check_batch(Issue::none,R"(<Trader name="OTHER"/>)","blotter_identity");
    check_batch(Issue::connect,"",nullptr);
    check_batch(Issue::listener,"","blotter_listener");
    check_batch(Issue::peer,empty,"blotter_peer");
    check_batch(Issue::environment,"","blotter_environment");
    check_batch(Issue::identity,"","blotter_identity");
}
} // namespace

int main() {
    check_rejection_binding();
    wchar_t temp[MAX_PATH] = {};
    const DWORD length = GetTempPathW(MAX_PATH, temp);
    if (!length || length >= MAX_PATH) return 1;
    const std::wstring path = std::wstring(temp) + L"desk_" + std::to_wstring(GetCurrentProcessId()) +
        L"_" + std::to_wstring(GetTickCount64()) + L".txt";
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return 1;
    const std::string day = "2026-11-25";
    const std::string next_day = "2026-11-26";
    const live_order::Ticket first{"MOCK", "ALPHA.NQ", "buy", "2", "10.50", "Mock Buy Limit"};
    auto second = first;
    second.symbol = "BETA.NQ";
    auto third = first;
    third.symbol = "GAMMA.NQ";
    std::string error;
    auto yes = [] { return true; };
    const auto lookup = ok(R"({"RequestID":"R1","OrderNumber":"O1"})");
    const auto wrong_request = ok(R"({"RequestId":"R2","OrderNumber":"O2"})");
    const auto wrong_order = ok(R"({"OrderNumber":"O9","OrderState":8})");
    const auto open_order = ok(R"({"RequestID":"R1","OrderNumber":"O1","OrderState":3})");
    const auto filled = ok(R"({"RequestID":"R1","OrderNumber":"O1","OrderState":6})");
    const auto rejected = ok(R"({"OrderState":9})");
    const auto cancelled = ok(R"({"OrderState":8})");
    const auto xml_request = xml_ok("0012345");
    const std::string number1 = "MOCK____00000001M17E4C0100000", number2 = "MOCK____00000002M17E4C0100000";
    const std::string number3 = "MOCK____00000003M17E4C0100000";
    const auto xml_number = xml_ok(number1);
    const auto xml_open = axiom_state(3);
    check(live_order::identifier(xml_request,"RequestID") == "0012345" &&
          live_order::identifier(xml_number,"OrderNumber") == number1 &&
          live_order::identifier(xml_number,"RequestID").empty() &&
          live_order::identifier(xml_request,"OrderNumber") == "0012345" &&
          state_code(xml_ok("3"),"O1","R1") == 3 && !state_code(xml_request,"O1","R1"),
          "XML scalar identifiers preserve leading zeros; only order lookup accepts a qualified number");
    for (size_t user_size = 1; user_size <= 8; ++user_size) {
        const auto number = std::string(user_size,'A') + std::string(8-user_size,'_') + "00000001M17E4C0100000";
        check(live_order::identifier(xml_ok(number),"OrderNumber") == number &&
              live_order::identifier(xml_ok(number),"RequestID").empty(), "Axiom padded user lengths 1-8");
    }
    for (const auto* bad : {"MOCK__00000002M17E4C0100000", "MOCKUSER__00000002M17E4C0100000",
                           "________00000001M17E4C0100000", "MO_CK___00000001M17E4C0100000",
                           "MOCK____00000000M00E0C0000000", "MOCK____00000001M17E_C0100000"})
        check(live_order::identifier(xml_ok(bad),"OrderNumber").empty(), "malformed Axiom number rejected");
    for (int code = 1; code <= 9; ++code)
        check(checked_state(axiom_state(code),number1,"0012345",first.symbol) == code, "Axiom state code and description");
    for (const auto& bad : {axiom_state(10),
            xml_ok(R"(<OrderState state="3" description="Rejected" fillCount="0" />)"),
            xml_ok(R"(<OrderState state="3" description="Accepted" fillCount="1" />)"),
            xml_ok(R"(<OrderState state="9" description="Rejected" fillCount="1" />)"),
            xml_ok(R"(<OrderState state="7" description="Filled" fillCount="0" />)"),
            xml_ok(R"(<OrderState state="3" description="Accepted" fillCount="-1" />)"),
            xml_ok(R"(<OrderState state="3" description="Accepted" fillCount="1.0" />)"),
            xml_ok(R"(<OrderState state="3" state="7" description="Accepted" fillCount="0" />)"),
            xml_ok(R"(<OrderState state="3" description="Accepted" fillCount="0" /><OrderState state="9" />)")})
        check(checked_state(bad,number1,"0012345",first.symbol) == kInvalidReport,
              "junked, conflicting, repeated or malformed state needs review");
    for (const auto& invalid : {std::string{}, std::string("0"), std::string("0000"), std::string(81,'4'),
             std::string(" 3"), std::string("3 "), std::string("-1"), std::string("1.0"),
             std::string("3\0",2), std::string("unknown"), std::string("OK"), std::string("true"),
             std::string("__1234"), std::string("MOCK__"), std::string("MOCK__000"),
             std::string("MOCK__1__2"), std::string("MOCK__error"), std::string("<OrderState>3</OrderState>")}) {
        const auto bad = xml_ok(invalid);
        check(live_order::identifier(bad,"RequestID").empty() &&
              live_order::identifier(bad,"OrderNumber").empty() && !state_code(bad,"O1","R1"),
              "invalid XML scalar refused");
    }
    const auto scalar = xml_ok("3").body;
    for (const auto& bad : {Reply{500,true,scalar}, Reply{200,false,scalar},
             Reply{200,true,scalar,true}, Reply{200,true,scalar,false,true},
             Reply{200,true,scalar + scalar}, Reply{200,true,scalar + "extra"},
             Reply{200,true,scalar.substr(0,scalar.size()-1)},
             Reply{500,true,xml_open.body}, Reply{200,false,xml_open.body},
             Reply{200,true,xml_open.body + xml_open.body}, Reply{200,true,xml_open.body + "extra"},
             Reply{200,true,"<Response><Success>false</Success><Content>3</Content><Errors></Errors></Response>"},
             Reply{200,true,"<Response><Success>true</Success><Content>3</Content><Errors>busy</Errors></Response>"},
             xml_ok("3</Content><Content>4"), xml_ok("3</Content><Success>false</Success><Content>4")}) {
        check(live_order::identifier(bad,"RequestID").empty() &&
              live_order::identifier(bad,"OrderNumber").empty() && !state_code(bad,"O1","R1"),
              "failed, ambiguous, unframed, or incomplete XML envelope refused");
    }
    const std::string not_ready = "<Response><Success>false</Success><Content></Content><Errors><Error>"
        "Invalid value for parameter requestid: 0012345, order number was not found</Error></Errors></Response>";
    for (const auto& bad : {Reply{400,false,not_ready}, Reply{500,true,not_ready}, Reply{400,true,not_ready + not_ready},
                            Reply{400,true,not_ready,true}, Reply{400,true,not_ready,false,true},
                            Reply{400,true,not_ready + " "},
                            Reply{400,true,"<Response><Success>false</Success><Content></Content><Errors><Error>"
                                "Invalid value for parameter requestid: 12345, order number was not found</Error></Errors></Response>"}}) {
        {
            Ledger ledger;
            if (ledger.open(path,day,error) != OpenResult::ready) return 1;
            Mock gateway{{},{xml_request, bad}};
            check(dispatch(ledger,first,day,gateway,yes,error) == Result::unknown &&
                  ledger.snapshot().unresolved && gateway.paths == std::vector<std::string>{
                      live_order::execute_path(first), order_number_path("0012345")},
                  "never retry a lookup unless status, framing, full error envelope and exact request ID match");
        }
        check(DeleteFileW(path.c_str()) != 0, "clean isolated not-ready fixture");
    }
    for (int failed_step = 0; failed_step < 3; ++failed_step) {
        {
            Ledger ledger;
            if (ledger.open(path,day,error) != OpenResult::ready) return 1;
            Mock gateway{{},{xml_request, xml_number, xml_open}};
            gateway.replies.at(failed_step) = xml_ok("unknown");
            check(dispatch(ledger,first,day,gateway,yes,error) == Result::unknown &&
                  dispatch(ledger,first,day,gateway,yes,error) != Result::accepted &&
                  gateway.paths.size() == static_cast<size_t>(failed_step + 1),
                  "unrecognized XML at any step stops the flow without retry");
        }
        {
            Ledger ledger;
            if (ledger.open(path,day,error) != OpenResult::reconciliation_required) return 1;
            const auto snapshot = ledger.snapshot();
            const auto& record = snapshot.records.at(0);
            check(snapshot.unresolved && record.state == State::unknown &&
                  record.request_id == (failed_step ? "0012345" : "") &&
                  record.order_number == (failed_step == 2 ? number1 : "") &&
                  !ledger.confirm_review(snapshot.revision,error),
                  "only verified references survive restart; unconfirmed XML requires review");
        }
        check(DeleteFileW(path.c_str()) != 0, "clean isolated XML ledger");
    }
    check(live_order::identifier({200,true,"<OrderNumber>O1 </OrderNumber>"},"OrderNumber").empty() &&
          live_order::identifier({200,true,"<RequestID> R1</RequestID>"},"RequestID").empty() &&
          live_order::identifier({200,true," <OrderNumber>O1</OrderNumber>\r\n"},"OrderNumber")=="O1",
          "reject spaces inside XML identifiers only");
    live_order::Identity identity;
    check(live_order::environment(ok(R"({"Environment":"Live","User":"MOCK"})"),identity) &&
          !live_order::environment(ok(R"({"Environment":"Live","environment":"TMS","User":"MOCK"})"),identity) &&
          !live_order::environment(ok(R"({"Environment":"Live","User":"MOCK","user":"OTHER"})"),identity),
          "ambiguous environment or user must not identify a session");
    for (const auto& bad : {ok(R"({"OrderNumber":"O1","OrderNumber":"O2"})"),
                            ok(R"({"RequestID":"R1","OrderState":6})"),
                            ok(R"({"RequestID":"R1","ordernumber":"O1","OrderState":6})"),
                            ok(R"({"RequestID":"R1","OrderNumber":"O2"})"),
                            Reply{200,true,R"({"Responce":{"Success":true,"success":false,"Content":"O1"}})"}}) {
        for (bool delayed : {false,true}) {
            {
                Ledger ledger;
                if (ledger.open(path,day,error)!=OpenResult::ready) return 1;
                Mock send{{},{lookup,delayed ? Reply{} : bad}};
                check(dispatch(ledger,first,day,send,yes,error)==Result::unknown && send.paths.size()==2,
                      "ambiguous or lost lookup stops dispatch");
                if (delayed) {
                    Mock retry{{},{bad}};
                    check(!sync(ledger,ledger.snapshot().records.at(0),day,day,retry,error) &&
                          retry.paths.size()==1,"lost lookup permits one requested check");
                }
            }
            {
                Ledger ledger;
                if (ledger.open(path,day,error)!=OpenResult::reconciliation_required) return 1;
                const auto s=ledger.snapshot();
                Mock query{{},{lookup,open_order}};
                check(s.unresolved && s.records.at(0).conflict_state==kInvalidReport &&
                      !sync(ledger,s.records.at(0),day,day,query,error) && query.paths.empty() &&
                      !ledger.confirm_review(s.revision,error),"a clean lookup cannot erase a conflict");
            }
            check(DeleteFileW(path.c_str())!=0,"clean lookup fixture");
        }
    }
    for (int mode=0; mode<10; ++mode) {
        {
            Ledger ledger;
            if (ledger.open(path,day,error)!=OpenResult::ready) return 1;
            const auto mixed=ok(R"({"OrderNumber":"O1","OrderState":6,"orderstate":3})");
            const Reply padded{200,true,"<OrderNumber>O1 </OrderNumber>"};
            Mock send{{},{lookup,mode==7 ? mixed : mode==8 ? padded : lookup,mode==0 ? rejected : open_order}};
            check(dispatch(ledger,first,day,send,yes,error)==(mode==0 ? Result::rejected :
                  mode==7 || mode==8 ? Result::unknown : Result::accepted),
                  "seed terminal and cancel conflicts");
            if ((mode>=1 && mode<=5) || mode==9) {
                Mock action{{},{open_order,mode==3 || mode==5 ? filled : mode==4 ? wrong_order : mode==9 ? padded : Reply{},
                                mode==2 ? filled : mode==5 ? Reply{} : cancelled}};
                const auto terminal=cancel(ledger,ledger.snapshot().records.at(0),day,action,yes,error);
                check(terminal==(mode==1 ? 8 : mode==2 ? 6 : 0) && action.paths.size()==(mode==4 || mode==9 ? 2u : 3u),
                      "cancel receipt alone never finalizes; only one cancel");
            }
            if (mode==0 || mode==1 || mode==2 || mode==6) {
                Mock query{{},{mode==6 ? ok(R"({"OrderState":6,"orderstate":3})") : mode==2 ? open_order : filled}};
                check(!sync(ledger,ledger.snapshot().records.at(0),day,day,query,error),"status conflict");
            }
            check(ledger.snapshot().unresolved && ledger.reserve(Session::opening,second.symbol,5,day,error)
                  ==ReserveResult::unresolved,"conflict or pending cancel immediately blocks another symbol");
        }
        {
            Ledger ledger;
            if (ledger.open(path,day,error)!=OpenResult::reconciliation_required) return 1;
            if (mode==5) {
                Mock query{{},{cancelled}};
                check(!sync(ledger,ledger.snapshot().records.at(0),day,day,query,error) && query.paths.size()==1,
                      "cancel receipt state survives lost query and restart");
            }
            const auto snap=ledger.snapshot();
            const auto rec=snap.records.at(0);
            Mock no_calls{};
            check(snap.unresolved && rec.conflict_state && !ledger.confirm_review(snap.revision,error) &&
                  !ledger.advance_day(next_day,error) && !sync(ledger,rec,day,day,no_calls,error) &&
                  !cancel(ledger,rec,day,no_calls,yes,error) && no_calls.paths.empty() &&
                  ledger.reconcile(rec.session,rec.symbol,State::accepted,day,error),
                  "restart requires manual conflict review");
        }
        {
            Ledger ledger;
            if (ledger.open(path,day,error)!=OpenResult::reconciliation_required) return 1;
            const auto snap=ledger.snapshot();
            check(!snap.unresolved && snap.records.at(0).conflict_state && ledger.confirm_review(snap.revision,error) &&
                  !ledger.begin_cancel(Session::opening,first.symbol,"O1",day,error),"resolved conflict remains noncancelable");
        }
        check(DeleteFileW(path.c_str()) != 0,"clean conflict fixture");
    }
    for (int mode : {0,1,2,3,4,5}) {
        {
            Ledger ledger;
            if (ledger.open(path,day,error)!=OpenResult::ready) return 1;
            const auto partial = ok(R"({"OrderState":4})");
            Mock send{{},{mode==1 || mode==2 || mode==3 ? lookup : filled,
                          mode==1 || mode==5 ? filled : mode==4 ? open_order : lookup,
                          mode==5 ? filled : mode==2 || mode==3 ? partial : open_order}};
            const auto result = dispatch(ledger,first,day,send,yes,error);
            if (mode==2 || mode==3)
                check(result==Result::accepted && !ledger.observe_state(Session::opening,first.symbol,
                      "O1",day,mode==2 ? 8 : 9,error), "partial then cancellation or rejection conflicts");
            else check(result==(mode==5 ? Result::accepted : Result::unknown), "early status carried forward");
            check(send.paths.size()==(mode==4 ? 2u : 3u), "conflict stops without retry");
        }
        {
            Ledger ledger;
            if (ledger.open(path,day,error)!=OpenResult::reconciliation_required) return 1;
            const auto snap=ledger.snapshot();
            const auto rec=snap.records.at(0);
            if (mode==5) check(!snap.unresolved && rec.terminal_state==6, "consistent early terminal restored");
            else {
                Mock query{};
                check(snap.unresolved && rec.conflict_state==(mode==2 ? 8 : mode==3 ? 9 : 3) &&
                      rec.evidence()==(mode==2 || mode==3 ? 4 : 6) &&
                      !ledger.confirm_review(snap.revision,error) && !sync(ledger,rec,day,day,query,error) &&
                      !ledger.reconcile(rec.session,rec.symbol,State::rejected,day,error) &&
                      ledger.reconcile(rec.session,rec.symbol,State::accepted,day,error) &&
                      ledger.confirm_review(ledger.snapshot().revision,error) &&
                      !cancel(ledger,ledger.snapshot().records.at(0),day,query,yes,error) && query.paths.empty(),
                      "conflict survives restart and manual reconciliation cannot enable cancel");
            }
        }
        check(DeleteFileW(path.c_str()) != 0,"clean isolated conflict fixture");
    }
    for (const char* bad : {"REQUEST 0 ALPHA.NQ 0\n", "REQUEST_HINT 0 ALPHA.NQ R1 0\n",
                            "REQUEST 0 ALPHA.NQ R1\nORDER 0 ALPHA.NQ 0\nACCEPT 0 ALPHA.NQ\n"}) {
        std::ofstream corrupt(path.c_str(),std::ios::binary);
        corrupt << "IMBALANCE_LEDGER 1\nDAY " << day << "\nRESERVE 0 ALPHA.NQ\n" << bad;
        corrupt.close();
        Ledger ledger;
        check(corrupt.good() && ledger.open(path,day,error)==OpenResult::error,"zero reference fails replay");
    }
    for (const char* tail : {"TERMINAL 0 ALPHA.NQ 6\nREJECT 0 ALPHA.NQ\n",
                            "REJECT 0 ALPHA.NQ\nTERMINAL 0 ALPHA.NQ 6\n",
                            "REJECT 0 ALPHA.NQ\nPARTIAL 0 ALPHA.NQ 4\n",
                            "UNKNOWN 0 ALPHA.NQ\nRESOLVE_REJECT 0 ALPHA.NQ\nTERMINAL 0 ALPHA.NQ 6\n"}) {
        std::ofstream corrupt(path.c_str(),std::ios::binary);
        corrupt << "IMBALANCE_LEDGER 1\nDAY " << day << "\nRESERVE 0 ALPHA.NQ\nREQUEST 0 ALPHA.NQ R1\n"
                   "ORDER 0 ALPHA.NQ O1\n" << tail;
        corrupt.close();
        Ledger ledger;
        check(corrupt.good() && ledger.open(path,day,error)==OpenResult::error, "inconsistent history fails replay");
    }
    check(DeleteFileW(path.c_str()) != 0,"clean isolated replay fixture");
    {
        Ledger ledger;
        if (ledger.open(path,day,error)!=OpenResult::ready) return 1;
        Mock send{{},{xml_request,xml_number,xml_open}};
        Mock stop{{},{xml_open,{},axiom_state(4)}};
        Mock status{{},{axiom_state(8)}};
        check(dispatch(ledger,first,day,send,yes,error)==Result::accepted &&
              cancel(ledger,ledger.snapshot().records.at(0),day,stop,yes,error)==4 &&
              !sync(ledger,ledger.snapshot().records.at(0),day,day,status,error) &&
              stop.paths.size()==3 && status.paths.size()==1,"partial during cancel cannot become zero fill");
    }
    {
        Ledger ledger;
        if (ledger.open(path,day,error)!=OpenResult::reconciliation_required) return 1;
        const auto saved=ledger.snapshot();
        check(saved.unresolved && saved.records.at(0).conflict_state==8 &&
              !ledger.confirm_review(saved.revision,error),"pending cancel conflict restored as manual review");
    }
    check(DeleteFileW(path.c_str()) != 0,"clean isolated pending fixture");
    Snapshot summary;
    summary.records={{Session::opening,first.symbol,State::accepted},{Session::closing,first.symbol,State::accepted}};
    check(summary.counts()=="1 symbols / 1 entry claims / 1 exit claims","unique symbols counted separately");
    for (int mode : {0,1,2,3,4,5}) {
        const auto receipt = mode == 0 ? ok(R"({"RequestID":"R1","OrderNumber":"O9"})") :
            ok(R"({"RequestID":"R1","OrderNumber":"O1"})");
        {
            Ledger ledger;
            if (ledger.open(path,day,error)!=OpenResult::ready) return 1;
            Mock send{{}, {receipt,lookup,mode==1 ? filled : open_order}};
            check(dispatch(ledger,first,day,send,yes,error)==(mode==0 ? Result::unknown : Result::accepted),
                  "receipt must agree with subsequent lookup");
            auto record=ledger.snapshot().records.at(0);
            Mock query{{},{filled}};
            if (mode==2) check(sync(ledger,record,day,day,query,error)==6, "sync records terminal");
            if (mode==3) check(cancel(ledger,record,day,query,yes,error)==6, "cancel preflight records terminal");
            if (mode>=4) {
                Mock bad{{},{mode==4 ? ok(R"({"OrderState":3,"orderstate":9})") :
                                       ok(R"({"OrderState":3,"Symbol":"OTHER.NQ"})")}};
                check(!cancel(ledger,record,day,bad,yes,error) && bad.paths.size()==1,
                      "wrong symbol or contradictory state blocks cancel");
            }
        }
        if (mode<4) {
            Ledger ledger;
            if (ledger.open(path,day,error)!=OpenResult::reconciliation_required) return 1;
            const auto snap=ledger.snapshot();
            const auto rec=snap.records.at(0);
            Mock query{{},{mode==0 ? lookup : open_order}};
            if (mode==0) check(snap.unresolved && rec.order_number.empty() && rec.receipt_order=="O9",
                               "receipt constraint restored without claiming wrong order");
            else check(rec.terminal_state==6 && ledger.confirm_review(snap.revision,error),
                       "terminal survives ledger replay");
            const size_t expected = mode==0 ? 0u : 1u;
            check((mode!=0 || rec.conflict_state==kInvalidReport) &&
                  !sync(ledger,rec,day,day,query,error) && query.paths.size()==expected &&
                  !cancel(ledger,rec,day,query,yes,error) && query.paths.size()==expected,
                  "no conflict recovery or terminal regression after restart");
        }
        check(DeleteFileW(path.c_str()) != 0,"clean isolated R4 fixture");
    }
    for (int mode : {0, 1, 2, 3}) {
        {
            Ledger ledger;
            if (ledger.open(path,day,error)!=OpenResult::ready) return 1;
            Mock exchange{{}, {ok("\"R1\""), mode==0 ? wrong_request : lookup, mode==1 ? wrong_order : open_order}};
            const auto result = dispatch(ledger,first,day,exchange,yes,error);
            const auto record = ledger.snapshot().records.at(0);
            if (mode < 2) {
                check(result == Result::unknown && ledger.snapshot().unresolved &&
                      record.order_number == (mode==0 ? "" : "O1"), "contradictory lookup or state stays unknown");
                Mock recheck{{}, {mode==0 ? wrong_request : wrong_order}};
                check(!sync(ledger,record,day,day,recheck,error,yes) && ledger.snapshot().unresolved &&
                      !cancel(ledger,record,day,recheck,yes,error) && recheck.paths.empty(),
                      "status cannot reconcile a wrong echo or authorize cancel");
            } else {
                check(result == Result::accepted, "matching echoes accepted");
                Mock action{{}, {mode==2 ? wrong_order : open_order, {}, wrong_order}};
                check(!cancel(ledger,record,day,action,yes,error) && action.paths.size()==(mode==2 ? 1u : 3u) &&
                      ledger.snapshot().unresolved, "cancel checks identity before and after transmission");
            }
        }
        check(DeleteFileW(path.c_str()) != 0,"clean isolated echo fixture");
    }
    {
        Ledger ledger;
        check(ledger.open(path, day, error) == OpenResult::ready, "new ledger");
        Mock first_send{{}, {xml_request, xml_number, xml_open}};
        auto verify = [&] {
            const auto state = ledger.snapshot();
            return state.records.size() == 1 && state.records[0].state == State::reserved;
        };
        check(dispatch(ledger, first, day, first_send, verify, error) == Result::accepted &&
              first_send.paths == std::vector<std::string>{live_order::execute_path(first),
                  order_number_path("0012345"), state_path(number1)}, "persist before sending and track exact order");
        Mock second_send{{}, {xml_ok("7000002"), xml_ok(number2), axiom_state(4)}};
        check(dispatch(ledger, second, day, second_send, yes, error) == Result::accepted &&
              ledger.snapshot().records.size() == 2, "second distinct symbol same workspace despite first open order");
        check(dispatch(ledger, first, day, second_send, yes, error) == Result::duplicate &&
              second_send.paths.size() == 3, "same-day symbol never resent");
        check(dispatch(ledger, third, next_day, second_send, yes, error) == Result::blocked &&
              second_send.paths.size() == 3, "date rollover requires review");
        const auto owned = ledger.snapshot().records.back();
        Mock cancel_order{{}, {axiom_state(4), {}, axiom_state(4)}};
        check(cancel(ledger, owned, day, cancel_order, yes, error) == 4 &&
              cancel_order.paths == std::vector<std::string>{state_path(number2),
                  "/CancelOrder?type=ordernumber&ordernumber=" + number2, state_path(number2)} &&
              ledger.snapshot().unresolved, "one exact cancel remains pending when no terminal state");
        check(dispatch(ledger, third, day, second_send, yes, error) == Result::blocked &&
              second_send.paths.size() == 3, "pending cancel locks new orders");
    }
    {
        Ledger ledger;
        check(ledger.open(path, day, error) == OpenResult::reconciliation_required, "restart loads review");
        auto state = ledger.snapshot();
        if (state.records.size() != 2) return 1;
        Mock query{{}, {axiom_state(7)}};
        const auto pending = state.records.back();
        check(sync(ledger,pending,day,next_day,query,error)==0 && query.paths.empty() &&
            ledger.snapshot().unresolved && ledger.snapshot().revision==state.revision,
            "different day cannot clear pending cancel by order number");
        check(!resolve_prior_cancel(ledger,pending,day,day,7,error) &&
            !resolve_prior_cancel(ledger,pending,day,next_day,4,error) && ledger.snapshot().unresolved,
            "same-day or nonterminal manual cancel resolution blocked");
        Mock midnight{{}, {axiom_state(7)}};
        int clock_checks = 0;
        check(sync(ledger,pending,day,day,midnight,error,[&](){return ++clock_checks < 3;})==0 &&
            midnight.paths.size()==1 && ledger.snapshot().unresolved, "rollover during lookup preserves lock");
        check(sync(ledger, state.records.back(), day, day, query, error) == 7 &&
              query.paths == std::vector<std::string>{state_path(number2)} && !ledger.snapshot().unresolved,
              "restart query detects fill and never sends another cancel");
        check(!ledger.confirm_review(state.revision, error) &&
              ledger.confirm_review(ledger.snapshot().revision, error), "review current revision only");
        check(dispatch(ledger, first, day, query, yes, error) == Result::duplicate && query.paths.size() == 1,
              "review preserves the day's claims");
        Mock lost_lookup{{}, {xml_ok("7000003"), {}}};
        check(dispatch(ledger, third, day, lost_lookup, yes, error) == Result::unknown,
              "unknown order lookup locks and retains request ID");
        state = ledger.snapshot();
        Mock recover{{}, {xml_ok(number3), axiom_state(9)}};
        check(sync(ledger,state.records.back(),day,next_day,recover,error)==0 && recover.paths.empty() &&
            ledger.snapshot().unresolved, "prior request ID is not looked up");
        check(sync(ledger, state.records.back(), day, day, recover, error) == 9 &&
              recover.paths == std::vector<std::string>{order_number_path("7000003"), state_path(number3)} &&
              ledger.snapshot().records.back().state == State::rejected, "recover unknown, persist order number, and never resubmit");
    }
    {
        Ledger ledger;
        check(ledger.open(path, day, error) == OpenResult::reconciliation_required &&
              ledger.snapshot().records.size() == 3 && ledger.snapshot().records.back().order_number == number3,
              "recovery events remain replayable across restart");
    }
    check(DeleteFileW(path.c_str()) != 0, "remove only the isolated temp ledger");
    {
        Ledger ledger;
        Mock no_query{};
        check(ledger.open(path,day,error)==OpenResult::ready &&
            ledger.reserve(Session::opening,first.symbol,2,day,error)==ReserveResult::reserved &&
            ledger.remember_reference(Session::opening,first.symbol,false,"R1",day,error) &&
            ledger.remember_reference(Session::opening,first.symbol,true,"KNOWN1",day,error) &&
            ledger.finish(Session::opening,first.symbol,State::unknown,day,error),"known ID uncertain");
        const auto snap=ledger.snapshot();
        if (snap.records.empty()) return 1;
        check(sync(ledger,snap.records.front(),day,next_day,no_query,error)==0 && no_query.paths.empty() &&
            ledger.snapshot().unresolved && ledger.snapshot().revision==snap.revision,
            "known order number cannot reconcile a different day");
        check(ledger.reconcile(Session::opening,first.symbol,State::accepted,day,error) &&
            ledger.begin_cancel(Session::opening,first.symbol,"KNOWN1",day,error),"create pending cancel");
    }
    {
        Ledger ledger;
        check(ledger.open(path,next_day,error)==OpenResult::reconciliation_required,"prior day review");
        const auto snap=ledger.snapshot();
        if (snap.records.empty()) return 1;
        check(resolve_prior_cancel(ledger,snap.records.front(),day,next_day,8,error) &&
            !ledger.snapshot().unresolved && ledger.snapshot().review_required &&
            !ledger.advance_day(next_day,error) && ledger.confirm_review(ledger.snapshot().revision,error) &&
            ledger.advance_day(next_day,error), "manual terminal resolution still requires review");
    }
    check(DeleteFileW(path.c_str()) != 0,"clean isolated prior-day ledger");
    for (int rollover : {1, 2, 3, 4}) {
        {
            Ledger ledger;
            Mock seed{{}, {xml_request, xml_number, xml_open}};
            if (ledger.open(path, day, error) != OpenResult::ready ||
                dispatch(ledger, first, day, seed, yes, error) != Result::accepted) return 1;
            const auto owned = ledger.snapshot().records.front();
            int calls = 0, cancels = 0;
            auto gateway = [&](const std::string& target) -> Reply {
                ++calls;
                if (target.find("/CancelOrder?") == 0) { ++cancels; return {}; }
                return axiom_state(calls == 1 ? 3 : 6);
            };
            const int terminal = cancel(ledger, owned, day, gateway, [&] { return calls < rollover; }, error);
            const auto snap = ledger.snapshot();
            check(calls == (std::min)(3, rollover) && cancels == (rollover == 1 ? 0 : 1) &&
                terminal == (rollover == 4 ? 6 : 0) && snap.records.front().cancel_final_state == terminal &&
                snap.unresolved == (rollover == 2 || rollover == 3), "cancel rejects cross-day replies");
            if (snap.unresolved)
                check(!cancel(ledger, snap.records.front(), day, gateway, yes, error) && cancels == 1,
                    "never resend a cross-day pending cancel");
        }
        check(DeleteFileW(path.c_str()) != 0, "clean isolated rollover fixture");
    }
    std::printf("%s\n", failures ? "TRADING DESK TESTS FAILED" : "TRADING DESK TESTS PASSED (NO REAL GATEWAY)");
    return failures ? 1 : 0;
}
