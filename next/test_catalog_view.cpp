#include "catalog_view.h"
#include <iostream>
#include <stdexcept>

namespace {
using namespace catalog_view;
void require(bool ok,const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}
std::wstring caption(HWND child) {
    std::wstring s(static_cast<size_t>(GetWindowTextLengthW(child))+1,L'\0');
    s.resize(static_cast<size_t>(GetWindowTextW(child,s.data(),static_cast<int>(s.size()))));
    return s;
}
struct Audit {
    const std::vector<Row>& rows=catalog_model::rows();
    View& v;
    int pages=0,groups=0,markets=0,gates=0,links=0,kinds=0,visits=0;
    std::vector<int> counts;
    explicit Audit(View& view) : v(view),counts(rows.size()) {}

    void choose(int id,int pos) {
        require(SendMessageW(v.get(id),CB_SETCURSEL,pos,0)==pos,"combo index");
        SendMessageW(v.dlg,WM_COMMAND,MAKEWPARAM(id,CBN_SELCHANGE),reinterpret_cast<LPARAM>(v.get(id)));
    }

    void audit(const std::vector<int>& expected,int depth) {
        ++groups;
        require(!expected.empty() && v.start==0 && expected==v.found,"filter or ordering mismatch");
        for (int first=0;first<static_cast<int>(expected.size());first+=v.limit) {
            if (first) SendMessageW(v.get(next),BM_CLICK,0,0);
            ++pages;
            const int size=(std::min)(v.limit,static_cast<int>(expected.size())-first);
            require(v.start==first && SendMessageW(v.get(list),LB_GETCOUNT,0,0)==size,"page size");
            require(!!IsWindowEnabled(v.get(previous))==(first>0) &&
                    !!IsWindowEnabled(v.get(next))==(first+size<static_cast<int>(expected.size())),"page actions");
            for (int i=0;i<size;++i) {
                ++visits;
                const auto pos=expected[first+i];
                ++counts[pos];
                const auto& row=rows[pos];
                const auto length=SendMessageW(v.get(list),LB_GETTEXTLEN,i,0);
                require(length==static_cast<LRESULT>(row.format.size()),"list text length");
                std::wstring line(static_cast<size_t>(length)+1,L'\0');
                SendMessageW(v.get(list),LB_GETTEXT,i,reinterpret_cast<LPARAM>(line.data()));
                require(line.c_str()==row.format,"list text");
                SendMessageW(v.get(list),LB_SETCURSEL,i,0);
                SendMessageW(v.dlg,WM_COMMAND,MAKEWPARAM(list,LBN_SELCHANGE),reinterpret_cast<LPARAM>(v.get(list)));
                const auto info=caption(v.get(details));
                require(caption(v.get(original))==row.format && v.selected()==pos &&
                    info.find(row.market_name)!=info.npos && info.find(row.gateway_name)!=info.npos &&
                    info.find(row.destination_name)!=info.npos && info.find(row.sides)!=info.npos &&
                    info.find(L"Original format    #"+std::to_wstring(row.id)+L" ")==0,"detail text");
            }
        }
        if (!depth) {
            while (v.start) {
                const int first=v.start;
                SendMessageW(v.get(previous),BM_CLICK,0,0);
                require(v.start==first-v.limit,"reverse page");
            }
        }
        if (depth==4) return;
        const int id=market+depth;
        const int n=static_cast<int>(SendMessageW(v.get(id),CB_GETCOUNT,0,0));
        int covered=0;
        for (int pos=1;pos<n;++pos) {
            choose(id,pos);
            require(!v.found.empty(),"empty selector");
            const auto& key=rows[v.found[0]];
            std::vector<int> subset;
            for (const auto i:expected) {
                const auto& r=rows[i];
                if (depth==0 ? r.market==key.market :
                    depth==1 ? r.gateway==key.gateway :
                    depth==2 ? r.destination==key.destination : r.kind==key.kind) subset.push_back(i);
            }
            covered+=static_cast<int>(subset.size());
            if (depth==0) ++markets;
            if (depth==1) ++gates;
            if (depth==2) ++links;
            if (depth==3) ++kinds;
            audit(subset,depth+1);
        }
        require(covered==static_cast<int>(expected.size()),"filter coverage");
    }
};
void run() {
    const auto owner=CreateWindowExW(0,L"STATIC",L"Offline catalog owner",WS_OVERLAPPEDWINDOW,
        0,0,1200,800,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    require(owner!=nullptr,"hidden owner");
    const auto dialog=open(owner,false);
    require(dialog && GetWindow(dialog,GW_OWNER)==owner && IsWindowEnabled(owner) && !IsWindowVisible(dialog),"modeless");
    auto& view=*reinterpret_cast<View*>(GetWindowLongPtrW(dialog,DWLP_USER));
    require(GetWindowLongPtrW(view.get(original),GWL_STYLE)&ES_READONLY,"read only");
    require(caption(view.get(notice)).find(L"2026-12-17")!=std::wstring::npos,"snapshot date");
    Audit audit(view);
    std::vector<int> all;
    for (int i=0;i<static_cast<int>(audit.rows.size());++i) all.push_back(i);
    audit.audit(all,0);
    std::cout<<"snapshot rows="<<audit.rows.size()<<" markets="<<audit.markets<<" M_G="<<audit.gates
        <<" M_G_D="<<audit.links<<" M_G_D_K="<<audit.kinds<<" groups="<<audit.groups
        <<" pages="<<audit.pages<<" row comparisons="<<audit.visits<<'\n';
    require(audit.rows.size()==2682 && audit.markets==16 && audit.gates==193 && audit.links==433,"snapshot totals");
    for (const auto v:audit.counts) require(v==5,"missing or duplicate combination");
    SendMessageW(view.get(clear),BM_CLICK,0,0);
    require(view.found==all && view.start==0,"reset");
    SendMessageW(view.get(list),WM_KEYDOWN,VK_END,0);
    require(view.selected()==all.back(),"end");
    require(open(owner,true)==dialog && view.selected()==all.back(),"language keeps page and selection");
    SendMessageW(view.get(list),WM_KEYDOWN,VK_HOME,0);
    SendMessageW(view.get(list),WM_KEYDOWN,VK_NEXT,0);
    require(view.selected()==view.limit,"page down");
    SendMessageW(view.get(list),WM_KEYDOWN,VK_PRIOR,0);
    require(view.selected()==0 && open(owner,false)==dialog,"page up");
    view.put(search,L"#883");
    require(!view.found.empty(),"id filter");
    for (int i:view.found) require(audit.rows[i].id==883,"exact id");
    view.put(search,L"NYSE American (AMEX)");
    require(!view.found.empty(),"destination with spaces");
    view.put(search,L"nSdQ %sIdE% nSdQ lOo");
    const auto raw=caption(view.get(original));
    require(raw.find(L"%Side%")!=raw.npos && raw.find(L"%RefSide%")!=raw.npos,"unexpanded format");
    SendMessageW(view.get(select_all),BM_CLICK,0,0);
    DWORD first=1,last=1;
    SendMessageW(view.get(original),EM_GETSEL,reinterpret_cast<WPARAM>(&first),reinterpret_cast<LPARAM>(&last));
    require(!first && last==raw.size(),"select original");
    SendMessageW(view.get(original),WM_CHAR,L'X',0);
    require(caption(view.get(original))==raw,"write protection");
    const auto result=view.found;
    require(open(owner,true)==dialog && view.zh && view.found==result &&
            caption(view.get(notice)).find(L"\u4ec5\u4f9b\u67e5\u9605")!=std::wstring::npos,"reuse and translate");
    view.put(search,L"NO_SUCH_SNAPSHOT_ITEM_00000");
    require(view.found.empty() && caption(view.get(original)).empty() && !IsWindowEnabled(view.get(select_all)),
            "no stale result");
    SendMessageW(view.get(clear),BM_CLICK,0,0);
    require(view.found==all && caption(view.get(search)).empty(),"clear text");
    SendMessageW(dialog,WM_COMMAND,IDCANCEL,0);
    require(!IsWindow(dialog) && !GetPropW(owner,property) && IsWindowEnabled(owner),"close cleanup");
    const auto reopened=open(owner,true);
    require(reopened!=nullptr,"reopen");
    DestroyWindow(owner);
    require(!IsWindow(reopened),"owner cleanup");
}
}
int main() {
    try { run(); }
    catch (const std::exception& e) { std::cerr<<"CATALOG VIEW FAILED: "<<e.what()<<'\n'; return 1; }
    std::cout<<"CATALOG VIEW PASSED (OFFLINE ONLY)\n";
    return 0;
}
