// Offline editor tests. All files are synthetic and live in a private TEMP subdirectory.
#include "exit_setup.h"
#include <cstdio>
#include <iterator>

namespace {
namespace fs = std::filesystem;
using namespace exit_setup;
int checks = 0, failures = 0;

void expect(bool ok, const char* label) {
    ++checks;
    if (!ok) {
        ++failures;
        std::printf("FAIL: %s\n",label);
    }
}

Row sample(int n) {
    const wchar_t* names[] = {L"MOO OnOpen",L"LOO OnOpen",L"MOC OnClose",L"LOC OnClose"};
    const wchar_t* times[] = {L"09:28:00",L"09:29:00",L"15:55:00",L"15:58:00"};
    const auto prefix = L"MOCK" + std::to_wstring(n/4);
    return {prefix+L" Sell TEST "+names[n%4], prefix+L" Buy TEST "+names[n%4], times[n%4]};
}

void validate() {
    Rows rows{};
    Selection selected{};
    expect(!first_issue(rows,selected),"all off");
    for (int n=0;n<count;++n) {
        selected[n]=true;
        const auto blank = first_issue(rows,selected);
        expect(blank.error==Error::blank && blank.row==n,"selected empty row");
        rows[n]=sample(n);
        expect(!first_issue(rows,selected),"valid market and kind");
    }
    auto bad = [](int n,int field,const wchar_t* value,Error error) {
        auto fields=sample(n);
        fields[field]=value;
        auto issue=check(n,fields);
        expect(issue.error==error && issue.row==n && issue.field==field,"field validation");
    };
    bad(0,0,L"MOCK0 Sell->Short TEST MOO OnOpen",Error::sell);
    bad(0,0,L"MOCK0 Sell TEST MOO OnClose",Error::sell);
    bad(1,0,L"MOCK0 Sell TEST MOO OnOpen",Error::sell);
    bad(2,0,L"MOCK0 Sell TEST MOC\n[AMEX.LOC]",Error::sell);
    bad(2,0,L"MOCK0 Sell TEST MOC \u2605",Error::sell);
    bad(2,1,L"MOCK0 Sell TEST MOC",Error::buy);
    bad(3,1,L"MOCK0 Buy TEST MOC",Error::buy);
    bad(3,1,L"",Error::buy);
    bad(4,1,L"MOCK0 Buy TEST MOO",Error::route);
    bad(8,1,L"MOCK2 Buy OTHER MOO",Error::route);
    for (const auto* t : {L"",L"00:00:00",L"09:30:01",L"09:60",L"09:29:60",L"24:00",L"9",L"09:28x"})
        bad(1,2,t,Error::cutoff);
    bad(11,2,L"16:00:01",Error::cutoff);
    auto longest=sample(0);
    longest[0].insert(0,240-longest[0].size(),L'X');
    // Keep gateway names identical; the Buy verb is one character shorter.
    longest[1]=longest[0];
    longest[1].replace(longest[1].find(L"Sell"),4,L"Buy");
    expect(!check(0,longest),"240-character sell");
    longest[0].insert(0,1,L'X');
    expect(check(0,longest).error==Error::sell,"241-character sell");
    longest=sample(0);
    longest[1].insert(0,241-longest[1].size(),L'X');
    expect(check(0,longest).error==Error::buy,"241-character buy");
    for (int n=1;n<count;n+=2) {
        rows[n][2]=rows[n-1][2];
        const auto order=first_issue(rows,selected);
        expect(order.error==Error::sequence && order.row==n && order.field==2,"equal cutoffs rejected");
        selected[n-1]=false;
        expect(!first_issue(rows,selected),"limit alone has no sequence requirement");
        selected[n-1]=true;
        rows[n]=sample(n);
    }
    rows[0][2]=L"09:30:00";
    rows[2][2]=L"16:00:00";
    expect(!first_issue(rows,selected),"NASDAQ hard switch precedes configured limit");
    rows[3][2]=L"12:55:00";
    const int half_day=exchange_calendar::kEarlyClose*60;
    expect(first_issue(rows,selected,half_day).error==Error::sequence,"half-day limit must follow switch");
    rows[3][2]=L"12:55:01";
    expect(!first_issue(rows,selected,half_day),"possible half-day configuration");
    expect(first_issue(rows,selected).error==Error::sequence,"do not infer a half day from a cutoff");
    rows[3][2]=L"15:54:00";
    expect(!first_issue(rows,selected,half_day),"half day uses actual calendar even with a later LOC");
    rows[3]=sample(3);
    rows[4][2]=L"09:30:00";
    expect(first_issue(rows,selected).error==Error::sequence,"NYSE has independent cutoff");
}

std::string bytes(const fs::path& p) {
    std::ifstream in(p,std::ios::binary);
    return {std::istreambuf_iterator<char>(in),{}};
}

void disk(const fs::path& dir) {
    const auto path=dir/L"auction_exit.ini";
    const auto write=[&](const std::string& data) {
        std::ofstream out(path,std::ios::binary|std::ios::trunc);
        out << data;
        out.close();
        expect(out.good(),"write fixture");
    };
    const auto backups=[&]() {
        std::multiset<std::string> found;
        for (const auto& item:fs::directory_iterator(dir))
            if (item.path().extension()==L".bak") found.insert(bytes(item.path()));
        return found;
    };
    Document d;
    expect(!d.open(dir),"missing file not synthesized");
    for (const auto* data:{"[AMEX.MOO]\n[AMEX.MOO]\n","[NYSE.LOC]\nclose_buy=\n close_buy =x",
                            "[NASDAQ.LOO]\ninvalid","[NYSE.MOO]\rmalformed\n","bad\x1a"}) {
        write(data);
        expect(!d.open(dir),"duplicate or malformed input");
    }
    write(std::string("a\0b",3));
    expect(!d.open(dir),"embedded NUL");
    write(std::string(16384,'#'));
    expect(!d.open(dir),"oversize file");
    const std::string keep="; comment\r\n[Other]\r\nopaque = abc=123  \r\n# keep\r\n";
    const std::string original=keep+"[NASDAQ.MOO]\r\n extra = retain \r\nopen_sell=\r\n"
        "[AMEX.LOC]\r\nclose_buy=  MOCK2 Buy TEST LOC OnClose  ";
    write(original);
    expect(d.open(dir) && d.initial[11][1]==sample(11)[1],"read and trim partial row");
    expect(!d.save(d.initial,{}) && backups().empty() && bytes(path)==original,"no-op is byte exact");
    Rows all{};
    Selection selected{};
    selected.fill(true);
    for (int n=0;n<count;++n) all[n]=sample(n);
    auto rows=all;
    rows[0][0]=L"MOCK0 Sell->Short TEST MOO";
    expect(d.save(rows,{}).error==Error::sell,"invalid changed inactive row rejected");
    rows=all;
    rows[1][2]=L"09:28";
    expect(d.save(rows,selected).error==Error::sequence,"invalid sequence not saved");
    rows[0]={};
    rows[11][2]=rows[10][2];
    const auto late=d.save(rows,selected);
    expect(late.error==Error::sequence && late.row==11,"blank earlier pair cannot hide later invalid sequence");
    expect(backups().empty() && bytes(path)==original,"rejected save untouched");
    rows=all;
    rows[0][2]=L"9:28";
    expect(!d.save(rows,selected),"expand partial last section before adding absent sections");
    const auto edited=bytes(path);
    expect(edited.find(keep+"[NASDAQ.MOO]\r\n extra = retain \r\n")==0,"preserve comments and unrelated fields");
    expect(backups()==std::multiset<std::string>{original},"byte-exact backup");
    expect(d.save(rows,selected).error==Error::stale,"old document cannot save twice");
    expect(d.open(dir) && d.initial==all,"all twelve normalized rows round-trip");
    for (int n=0;n<count;++n) {
        auction_exit::Plan p;
        expect(auction_exit::load(path,scope(n),n%4<2,0,p) && p.sell==ascii(all[n][0]) &&
            p.buy==ascii(all[n][1]) && p.cutoff==seconds(all[n]),"production reader round-trip");
    }
    rows=all;
    rows[5]={};
    expect(!d.save(rows,{}) && d.open(dir) && d.initial==rows,"clear one inactive row only");
    expect(backups()==std::multiset<std::string>{original,edited},"separate backups per save");
    const auto prior=backups();
    const auto other=bytes(path)+"# external update\n";
    write(other);
    expect(d.save(all,selected).error==Error::stale && bytes(path)==other && backups()==prior,
           "external change protected");
    write("");
    expect(d.open(dir) && !d.save(all,selected) && d.open(dir) && d.initial==all,"start from empty file");
    write("[AMEX.MOC]\nclose_sell=\n[OTHER]\nkeep=ok");
    rows={};
    rows[10]=all[10];
    expect(d.open(dir) && !d.save(rows,{}) && d.open(dir) && d.initial==rows &&
        bytes(path).find("[OTHER]\nkeep=ok")!=std::string::npos,"extend partial section before unrelated section");
    const std::string large(16383,'#');
    write(large);
    const auto before=backups();
    expect(d.open(dir) && d.save(all,selected).error==Error::file &&
        bytes(path)==large && backups()==before,"oversize staged data cannot replace original");
    write("[NASDAQ.MOO]\nopen_sell=\nopen_buy=\nopen_cutoff_et=\n");
    rows={};
    rows[11]=all[11];
    rows[11][2]=L"\uff11\uff15\uff1a\uff15\uff18";
    expect(d.open(dir) && !d.save(rows,selected) && d.open(dir) && d.initial[11]==all[11] &&
        first_issue(d.initial,selected).error==Error::blank,"save ready row without approving blank selections");
    const auto saved=bytes(path);
    const auto saved_backups=backups();
    const HANDLE lock=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    expect(lock!=INVALID_HANDLE_VALUE,"lock synthetic input");
    if (lock!=INVALID_HANDLE_VALUE) {
        const auto issue=d.save(all,selected);
        CloseHandle(lock);
        expect(issue.error==Error::file && bytes(path)==saved && backups()==saved_backups,
               "failed replacement leaves input and backups intact");
    }
    for (const auto& item:fs::directory_iterator(dir))
        if (item.path().extension()==L".tmp") expect(false,"temporary file leaked");
}
}

int main() {
    validate();
    const auto dir=fs::temp_directory_path() /
        (L"next-exit-setup-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    if (!fs::create_directory(dir)) return 2;
    disk(dir);
    for (const auto& item:fs::directory_iterator(dir)) fs::remove(item.path());
    fs::remove(dir);
    std::printf("Exit setup: %d checks, %d failures\n",checks,failures);
    return failures ? 1 : 0;
}
