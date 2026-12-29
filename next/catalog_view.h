#pragma once
#include <windows.h>
#include <commctrl.h>
#include <algorithm>
#include <array>
#include <cwctype>
#include <new>
#include <set>
#include <string>
#include <vector>
#include "input_style.h"
#include "catalog_model.h"

#pragma comment(lib,"comctl32.lib")
#pragma comment(lib,"gdi32.lib")
#pragma comment(lib,"user32.lib")

// Local reference only. No account state, order API or route-selection callback.
namespace catalog_view {
using namespace ui_theme;
using catalog_model::Row;
constexpr wchar_t property[]=L"Imbalance.CatalogView";
enum { market=801,gateway,destination,kind,search,clear,list,head,total,previous,page,next,
       original,select_all,heading,notice,warning,details,labels=830 };
constexpr int row_h=27;
using Keys=std::array<std::wstring,4>;
inline std::wstring fold(std::wstring s) {
    for (auto& c:s) c=static_cast<wchar_t>(std::towupper(c));
    return s;
}
inline std::wstring name(const std::wstring& text,int id) {
    return (text.empty() ? L"\u2014" : text)+L"  #"+std::to_wstring(id);
}

struct View {
    HWND dlg=nullptr;
    bool zh=false, busy=true;
    HFONT body=nullptr,title=nullptr,strong=nullptr,mono=nullptr;
    HBRUSH card=CreateSolidBrush(kCard),well=CreateSolidBrush(kWell);
    std::vector<Keys> keys;
    std::vector<std::wstring> index;
    std::array<std::vector<std::wstring>,4> options;
    std::vector<int> found;
    int start=0,limit=10;
    ~View() {
        for (auto f:{body,title,strong,mono}) if (f) DeleteObject(f);
        if (card) DeleteObject(card);
        if (well) DeleteObject(well);
    }
    HWND get(int id) const { return GetDlgItem(dlg,id); }
    void put(int id,const std::wstring& s) const { SetWindowTextW(get(id),s.c_str()); }
    int selected() const {
        const int pos=static_cast<int>(SendMessageW(get(list),LB_GETCURSEL,0,0));
        return pos<0 || start+pos>=static_cast<int>(found.size()) ? -1 : found[start+pos];
    }
    void show_detail() const {
        const auto pos=selected();
        if (pos<0) {
            put(details,zh ? L"\u6ca1\u6709\u5339\u914d\u9879\uff0c\u8bf7\u66f4\u6539\u7b5b\u9009\u6761\u4ef6\u3002" : L"No matches. Change the filters or clear the search.");
            put(original,L"");
        } else {
            const auto& r=catalog_model::rows()[pos];
            const auto& k=keys[pos];
            put(details,(zh?L"\u6a21\u677f\u539f\u6587    #":L"Original format    #")+std::to_wstring(r.id)+
                        L"    /    "+k[0]+L"    /    "+k[1]+L"    /    "+k[2]+L"    /    "+r.sides);
            put(original,r.format);
        }
        EnableWindow(get(select_all),pos>=0);
    }
    void render(int offset=0) {
        const int n=static_cast<int>(found.size());
        const HWND box=get(list);
        SendMessageW(box,WM_SETREDRAW,FALSE,0);
        SendMessageW(box,LB_RESETCONTENT,0,0);
        for (int i=start;i<(std::min)(start+limit,n);++i) {
            const auto& r=catalog_model::rows()[found[i]];
            SendMessageW(box,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(r.format.c_str()));
        }
        SendMessageW(box,LB_SETCURSEL,offset,0);
        SendMessageW(box,WM_SETREDRAW,TRUE,0);
        InvalidateRect(box,nullptr,TRUE);
        put(total,std::to_wstring(n)+L" / "+std::to_wstring(keys.size())+
            (zh ? L" \u6761\u76ee\u5f55\u8bb0\u5f55" : L" catalog entries"));
        put(page,std::to_wstring(n ? start/limit+1 : 0)+L"   /   "+std::to_wstring((n+limit-1)/limit));
        EnableWindow(get(previous),start>0);
        EnableWindow(get(next),start+limit<n);
        show_detail();
    }
    // Compare complete labels, including case, destination whitespace and numeric IDs.
    // Search is case-insensitive but never changes or deduplicates the stored records.
    void filter(int changed,bool keep=false) {
        busy=true;
        found.clear();
        for (int i=0;i<static_cast<int>(keys.size());++i) found.push_back(i);
        for (int col=0;col<4;++col) {
            const auto combo=get(market+col);
            int pos=static_cast<int>(SendMessageW(combo,CB_GETCURSEL,0,0));
            auto& choices=options[col];
            if (market+col>changed) {
                std::set<std::wstring> entries;
                for (int i:found) entries.insert(keys[i][col]);
                choices.assign(entries.begin(),entries.end());
                SendMessageW(combo,CB_RESETCONTENT,0,0);
                SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(zh?L"\u5168\u90e8":L"All"));
                for (const auto& s:choices)
                    SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(s.empty()?(zh?L"\u672a\u5206\u7c7b":L"Unclassified"):s.c_str()));
                if (!keep || pos<0 || pos>static_cast<int>(choices.size())) pos=0;
                SendMessageW(combo,CB_SETCURSEL,pos,0);
            }
            if (pos>0 && pos<=static_cast<int>(choices.size()))
                found.erase(std::remove_if(found.begin(),found.end(),[&](int i){return keys[i][col]!=choices[pos-1];}),found.end());
        }
        wchar_t query[257]{};
        GetWindowTextW(get(search),query,257);
        auto q=fold(query);
        if (!q.empty()) {
            const bool id=q.find_first_not_of(L"0123456789",q[0]==L'#'?1:0)==q.npos;
            if (id && q[0]==L'#') q.erase(0,1);
            found.erase(std::remove_if(found.begin(),found.end(),[&](int i){
                return id ? std::to_wstring(catalog_model::rows()[i].id)!=q : index[i].find(q)==q.npos;
            }),found.end());
        }
        start=0;
        render();
        busy=false;
    }

    void language(bool chinese) {
        const int pos=selected();
        zh=chinese;
        SetWindowTextW(dlg,zh ? L"PPro8 \u76ee\u5f55" : L"PPro8 catalog");
        put(heading,zh ? L"\u5168\u90e8\u5e02\u573a\u9884\u8bbe" : L"All market presets");
        put(notice,zh ? L"\u672c\u673a\u76ee\u5f55\u5feb\u7167  2026-12-17    /    \u4ec5\u4f9b\u67e5\u9605" : L"Local catalog snapshot   2026-12-17    /    Read only");
        put(warning,zh ? L"\u65b9\u5411\u4ee3\u7801\u548c\u6a21\u677f\u539f\u6587\u6765\u81ea\u76ee\u5f55\uff0c\u4e0d\u4ee3\u8868\u8d26\u6237\u6743\u9650\u3002\u6b64\u7a97\u53e3\u65e0\u6cd5\u4e0b\u5355\u3002" :
            L"Side codes and formats do not indicate trading permission. This window cannot send orders.");
        const wchar_t* captions[]={zh?L"\u5e02\u573a":L"Market",zh?L"\u7f51\u5173":L"Gateway",zh?L"\u76ee\u7684\u5730":L"Destination",
                                   zh?L"\u7c7b\u578b":L"Kind",zh?L"\u641c\u7d22 / \u7c7b\u522b ID":L"Search / class ID"};
        for (int i=0;i<5;++i) put(labels+i,captions[i]);
        put(clear,zh ? L"\u6e05\u9664" : L"Clear");
        put(previous,zh ? L"\u4e0a\u4e00\u9875" : L"Previous");
        put(next,zh ? L"\u4e0b\u4e00\u9875" : L"Next");
        put(select_all,zh ? L"\u5168\u9009\u539f\u6587" : L"Select text");
        put(IDCANCEL,zh ? L"\u5173\u95ed" : L"Close");
        filter(0,true);
        if (pos>=0) {
            const auto it=std::find(found.begin(),found.end(),pos);
            if (it!=found.end()) {
                const auto i=static_cast<int>(it-found.begin());
                start=i/limit*limit;
                render(i-start);
            }
        }
        InvalidateRect(get(head),nullptr,TRUE);
    }

    void layout() {
        RECT rc{}; GetClientRect(dlg,&rc);
        const int width=(std::max)(830,static_cast<int>(rc.right)),right=width-22;
        const auto move=[&](int id,int x,int y,int w,int h) { MoveWindow(get(id),x,y,w,h,TRUE); };
        move(heading,22,14,335,35);
        move(notice,360,24,right-360,22);
        const int portions[]={0,20,39,64,78,100};
        for (int i=0;i<5;++i) {
            const int x=22+portions[i]*(width-125)/100;
            const int w=(portions[i+1]-portions[i])*(width-125)/100-10;
            move(labels+i,x,60,w,20);
            move(market+i,x,82,w,i==4?30:330);
        }
        move(clear,right-81,81,81,31);
        move(head,22,130,width-44,28);
        const int absolute=start+(std::max)(0,static_cast<int>(SendMessageW(get(list),LB_GETCURSEL,0,0)));
        limit=(std::max)(3,(static_cast<int>(rc.bottom)-346)/row_h);
        const int y=158+limit*row_h;
        move(list,22,158,width-44,limit*row_h);
        move(total,22,y+15,320,22);
        move(previous,right-304,y+7,98,30);
        move(page,right-205,y+14,106,22);
        move(next,right-98,y+7,98,30);
        move(details,22,y+54,right-152,21);
        move(select_all,right-117,y+45,117,29);
        move(original,22,y+82,width-44,52);
        RECT inside{};
        if (GetClientRect(get(original),&inside)) {
            InflateRect(&inside,-9,-8);
            SendMessageW(get(original),EM_SETRECTNP,0,reinterpret_cast<LPARAM>(&inside));
        }
        move(warning,22,y+151,width-170,24);
        move(IDCANCEL,right-98,y+144,98,31);
        if (!busy) { start=absolute/limit*limit; render(absolute-start); }
    }

    static LRESULT CALLBACK paginate(HWND box,UINT msg,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR data) {
        if (msg==WM_NCDESTROY) RemoveWindowSubclass(box,paginate,id);
        if (msg==WM_KEYDOWN && (w==VK_NEXT || w==VK_PRIOR || w==VK_HOME || w==VK_END)) {
            auto& v=*reinterpret_cast<View*>(data);
            if (v.found.empty()) return 0;
            const auto last=static_cast<int>(v.found.size())-1;
            const auto pos=v.start+(std::max)(0,static_cast<int>(SendMessageW(box,LB_GETCURSEL,0,0)));
            const auto target=w==VK_HOME ? 0 : w==VK_END ? last :
                std::clamp<int>(pos+(w==VK_PRIOR?-1:1)*v.limit,0,last);
            v.start=target/v.limit*v.limit;
            v.render(target-v.start);
            return 0;
        }
        return DefSubclassProc(box,msg,w,l);
    }
    bool init() {
        body=interface_font(14);
        title=interface_font(22,FW_SEMIBOLD);
        strong=interface_font(13,FW_SEMIBOLD);
        mono=CreateFontW(-14,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,FIXED_PITCH|FF_MODERN,L"Consolas");
        if (!card || !well || !title || !body || !strong || !mono) return false;
        bool ok=true;
        const auto add=[&](const wchar_t* cls,int id,DWORD style,HFONT f) {
            const auto w=CreateWindowExW(0,cls,L"",WS_CHILD|WS_VISIBLE|style,0,0,10,10,dlg,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
            if (!w) ok=false;
            SendMessageW(w,WM_SETFONT,reinterpret_cast<WPARAM>(f),0);
            return w;
        };
        add(L"STATIC",heading,SS_NOPREFIX,title);
        add(L"STATIC",notice,SS_RIGHT|SS_NOPREFIX,strong);
        for (int i=0;i<5;++i) add(L"STATIC",labels+i,SS_NOPREFIX,strong);
        for (int id=market;id<=kind;++id) {
            const auto combo=add(L"COMBOBOX",id,CBS_HASSTRINGS|CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP,body);
            dark_style(combo,L"DarkMode_Explorer");
            SendMessageW(combo,CB_SETITEMHEIGHT,static_cast<WPARAM>(-1),24);
            SendMessageW(combo,CB_SETDROPPEDWIDTH,315,0);
            SetWindowSubclass(combo,input_style::combo_face,20,kCard);
        }
        const auto query=add(L"EDIT",search,ES_AUTOHSCROLL|WS_TABSTOP,body);
        SendMessageW(query,EM_SETLIMITTEXT,256,0);
        SendMessageW(query,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(7,7));
        SetWindowSubclass(query,input_style::inset,20,0);
        add(L"BUTTON",clear,BS_OWNERDRAW|WS_TABSTOP,body);
        add(L"STATIC",head,SS_OWNERDRAW,strong);
        const auto box=add(L"LISTBOX",list,WS_TABSTOP|LBS_HASSTRINGS|LBS_OWNERDRAWFIXED|LBS_NOTIFY|LBS_NOINTEGRALHEIGHT,body);
        SendMessageW(box,LB_SETITEMHEIGHT,0,row_h);
        SetWindowSubclass(box,paginate,20,reinterpret_cast<DWORD_PTR>(this));
        for (int id : {previous,next,select_all}) add(L"BUTTON",id,BS_OWNERDRAW|WS_TABSTOP,body);
        add(L"STATIC",total,SS_NOPREFIX,strong);
        add(L"STATIC",page,SS_CENTER|SS_NOPREFIX,strong);
        add(L"STATIC",details,SS_NOPREFIX|SS_ENDELLIPSIS,strong);
        const auto raw=add(L"EDIT",original,WS_TABSTOP|ES_READONLY|ES_MULTILINE|ES_AUTOVSCROLL|WS_VSCROLL,mono);
        SendMessageW(raw,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(9,9));
        dark_style(raw,L"DarkMode_Explorer");
        add(L"STATIC",warning,SS_NOPREFIX,body);
        add(L"BUTTON",IDCANCEL,BS_OWNERDRAW|WS_TABSTOP,body);
        if (!ok) return false;
        for (const auto& r:catalog_model::rows()) {
            keys.push_back({name(r.code+L"  "+r.market_name,r.market),name(r.gateway_name,r.gateway),
                            name(r.destination_name,r.destination)+L" / G"+std::to_wstring(r.gateway),r.kind});
            index.push_back(fold(r.format+L"\n"+r.code+L"\n"+r.market_name+L"\n"+r.gateway_name+
                                 L"\n"+r.destination_name+L"\n"+r.kind+L"\n"+r.sides+L"\n"+r.tif));
        }
        layout();
        language(zh);
        return true;
    }

    void draw(const DRAWITEMSTRUCT& item) const {
        HDC dc=item.hDC;
        RECT rc=item.rcItem;
        SetBkMode(dc,TRANSPARENT);
        const auto text=[&](std::wstring s,RECT rect,HFONT font,COLORREF ink,UINT align=DT_LEFT) {
            const auto old=SelectObject(dc,font);
            SetTextColor(dc,ink);
            DrawTextW(dc,s.c_str(),-1,&rect,DT_NOPREFIX|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|align);
            SelectObject(dc,old);
        };
        if (item.CtlID==head || item.CtlID==list) {
            const bool hdr=item.CtlID==head;
            const int pos=start+static_cast<int>(item.itemID);
            if (!hdr && (pos<start || pos>=static_cast<int>(found.size()))) {
                input_style::fill(dc,rc,kWell);
                return;
            }
            const bool on=!hdr && (item.itemState&ODS_SELECTED);
            input_style::fill(dc,rc,hdr?kTableHead:on?kAccentTint:kCard);
            input_style::fill(dc,{rc.left,rc.bottom-1,rc.right,rc.bottom},kHairline);
            if (on) input_style::fill(dc,{rc.left,rc.top,rc.left+3,rc.bottom},kAccent);
            const int cols[]={0,9,27,42,66,79,91,100};
            const wchar_t* headers[]={zh?L"\u7c7b\u522b ID":L"Class ID",zh?L"\u5e02\u573a":L"Market",zh?L"\u7f51\u5173":L"Gateway",
                zh?L"\u76ee\u7684\u5730":L"Destination",zh?L"\u7c7b\u578b":L"Kind",zh?L"\u6709\u6548\u671f":L"TIF",zh?L"\u65b9\u5411":L"Sides"};
            std::wstring cells[7];
            if (!hdr) {
                const auto& r=catalog_model::rows()[found[pos]];
                cells[0]=std::to_wstring(r.id);
                cells[1]=r.code+L"   "+r.market_name;
                cells[2]=r.gateway_name;
                cells[3]=r.destination_name;
                cells[4]=r.kind;
                cells[5]=r.tif;
                cells[6]=r.sides;
            }
            for (int i=0;i<7;++i) {
                RECT cell{rc.left+10+rc.right*cols[i]/100,rc.top,rc.left-4+rc.right*cols[i+1]/100,rc.bottom};
                text(hdr?headers[i]:cells[i].empty()?L"\u2014":cells[i],cell,hdr?strong:i==0||i==6?mono:body,
                     hdr?kLabel:i==0||i==6?kAccentHover:on?kInk:kBody);
            }
            if (item.itemState&ODS_FOCUS) DrawFocusRect(dc,&rc);
            return;
        }
        const bool focus=(item.itemState&ODS_FOCUS)!=0,down=(item.itemState&ODS_SELECTED)!=0,
                   disabled=(item.itemState&ODS_DISABLED)!=0,primary=item.CtlID==IDCANCEL;
        input_style::fill(dc,rc,kCard);
        const auto pen=CreatePen(PS_SOLID,1,focus?kAccentHover:disabled?kLine:primary?kAccent:kField);
        const auto old=SelectObject(dc,pen);
        const auto brush=SelectObject(dc,GetStockObject(DC_BRUSH));
        SetDCBrushColor(dc,disabled?kCard:primary?(down?kAccentDark:kAccent):down?kWell:kSoft);
        RoundRect(dc,0,0,rc.right,rc.bottom,12,12);
        SelectObject(dc,old);
        SelectObject(dc,brush);
        DeleteObject(pen);
        wchar_t caption[64]{};
        GetWindowTextW(item.hwndItem,caption,64);
        text(caption,rc,strong,disabled?kDisabled:primary?kOnAccent:kInk,DT_CENTER);
    }
};

inline INT_PTR CALLBACK procedure(HWND dlg,UINT msg,WPARAM w,LPARAM l) {
    if (msg==WM_INITDIALOG) {
        MONITORINFO mi{sizeof(mi)};
        RECT bounds{0,0,1040,680};
        if (!GetMonitorInfoW(MonitorFromWindow(GetWindow(dlg,GW_OWNER),MONITOR_DEFAULTTOPRIMARY),&mi) ||
            !AdjustWindowRectEx(&bounds,static_cast<DWORD>(GetWindowLongPtrW(dlg,GWL_STYLE)),FALSE,
                                static_cast<DWORD>(GetWindowLongPtrW(dlg,GWL_EXSTYLE)))) {
            DestroyWindow(dlg); return TRUE;
        }
        const RECT area=mi.rcWork;
        const int width=(std::min)(area.right-area.left,bounds.right-bounds.left);
        const int height=(std::min)(area.bottom-area.top,bounds.bottom-bounds.top);
        SetWindowPos(dlg,nullptr,(area.left+area.right-width)/2,(area.top+area.bottom-height)/2,
                     width,height,SWP_NOZORDER|SWP_NOACTIVATE);
        apply_window_chrome(dlg);
        const auto v=new(std::nothrow) View;
        if (!v) { DestroyWindow(dlg); return TRUE; }
        SetWindowLongPtrW(dlg,DWLP_USER,reinterpret_cast<LONG_PTR>(v));
        v->dlg=dlg;
        v->zh=l!=0;
        if (!v->init()) DestroyWindow(dlg);
        return TRUE;
    }
    auto* v=reinterpret_cast<View*>(GetWindowLongPtrW(dlg,DWLP_USER));
    if (!v) return FALSE;
    if (msg==WM_NCDESTROY) {
        const auto owner=GetWindow(dlg,GW_OWNER);
        if (owner && GetPropW(owner,property)==dlg) RemovePropW(owner,property);
        SetWindowLongPtrW(dlg,DWLP_USER,0);
        delete v;
    } else if (msg==WM_CLOSE || (msg==WM_COMMAND && LOWORD(w)==IDCANCEL)) {
        DestroyWindow(dlg); return TRUE;
    } else if (msg==WM_GETMINMAXINFO) {
        reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize={860,492};
        return TRUE;
    } else if (msg==WM_SIZE && w!=SIZE_MINIMIZED && !v->busy) {
        v->layout(); return TRUE;
    } else if (msg==WM_ERASEBKGND) {
        RECT rc{}; GetClientRect(dlg,&rc);
        FillRect(reinterpret_cast<HDC>(w),&rc,v->card); return TRUE;
    } else if (msg==WM_CTLCOLORSTATIC || msg==WM_CTLCOLOREDIT || msg==WM_CTLCOLORLISTBOX) {
        const auto dc=reinterpret_cast<HDC>(w);
        const int id=GetDlgCtrlID(reinterpret_cast<HWND>(l));
        const bool field=msg!=WM_CTLCOLORSTATIC || id==original;
        SetTextColor(dc,field || id==heading?kInk:id==notice || id==total?kAccentHover:id==warning?kMuted:kLabel);
        SetBkColor(dc,field?kWell:kCard);
        return reinterpret_cast<INT_PTR>(field?v->well:v->card);
    } else if (msg==WM_MEASUREITEM) {
        reinterpret_cast<MEASUREITEMSTRUCT*>(l)->itemHeight=row_h;
        return TRUE;
    } else if (msg==WM_DRAWITEM) {
        buffer_item(*reinterpret_cast<DRAWITEMSTRUCT*>(l),[&](const DRAWITEMSTRUCT& item){v->draw(item);});
        return TRUE;
    } else if (msg==WM_COMMAND && !v->busy) {
        const int id=LOWORD(w),event=HIWORD(w);
        if (id>=market && id<=kind && event==CBN_SELCHANGE) v->filter(id);
        else if (id==search && event==EN_CHANGE) v->filter(search);
        else if (id==list && event==LBN_SELCHANGE) v->show_detail();
        else if (id==clear && event==BN_CLICKED) {
            v->busy=true;
            v->put(search,L"");
            v->filter(0);
        } else if (id==select_all && event==BN_CLICKED) {
            SetFocus(v->get(original));
            SendMessageW(v->get(original),EM_SETSEL,0,-1);
        } else if ((id==previous || id==next) && event==BN_CLICKED) {
            const int start=v->start+(id==previous?-1:1)*v->limit;
            if (start>=0 && start<static_cast<int>(v->found.size())) {
                v->start=start;
                v->render();
            }
        } else return FALSE;
        return TRUE;
    }
    return FALSE;
}

inline HWND open(HWND owner,bool zh) {
    if (owner) {
        const HWND existing=static_cast<HWND>(GetPropW(owner,property));
        if (existing && IsWindow(existing) && GetWindow(existing,GW_OWNER)==owner) {
            auto* view=reinterpret_cast<View*>(GetWindowLongPtrW(existing,DWLP_USER));
            if (view && view->zh!=zh) view->language(zh);
            if (IsIconic(existing)) ShowWindow(existing,SW_RESTORE);
            if (IsWindowVisible(owner)) SetForegroundWindow(existing);
            return existing;
        }
    }
    alignas(DWORD) const struct {
        DLGTEMPLATE dialog;
        WORD menu,window_class,caption;
    } layout{{WS_POPUP|WS_CLIPCHILDREN|WS_CAPTION|WS_SYSMENU|WS_THICKFRAME|WS_MAXIMIZEBOX,0,0,0,0,1,1},0,0,0};
    const auto dlg=CreateDialogIndirectParamW(GetModuleHandleW(nullptr),&layout.dialog,owner,procedure,zh);
    if (!dlg || !IsWindow(dlg)) return nullptr;
    if (owner && !SetPropW(owner,property,dlg)) { DestroyWindow(dlg); return nullptr; }
    if (!owner || IsWindowVisible(owner)) ShowWindow(dlg,SW_SHOWNORMAL);
    return dlg;
}
} // namespace catalog_view
