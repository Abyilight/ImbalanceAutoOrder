#pragma once
// Client-area artwork. All metrics are derived from the displayed snapshot only.
void ink(HDC dc,const std::wstring& value,RECT rect,COLORREF color,HFONT font,UINT align=DT_LEFT) {
    const auto old=SelectObject(dc,font);
    SetBkMode(dc,TRANSPARENT);
    SetTextColor(dc,color);
    DrawTextW(dc,value.c_str(),-1,&rect,align|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
    SelectObject(dc,old);
}

void rule(Gdiplus::Graphics& g,int x,int y,int w,int h) {
    Gdiplus::SolidBrush b(gdip_color(kLine));
    g.FillRectangle(&b,x,y,w,h);
}

// Open, unboxed balance mark. The shell keeps its multi-resolution .ico.
void masthead(Gdiplus::Graphics& g) {
    using namespace Gdiplus;
    Pen beam(gdip_color(kInk),1.9f);
    beam.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
    beam.SetLineJoin(LineJoinRound);
    g.DrawLine(&beam,44,19,44,46);
    g.DrawLine(&beam,36,46,52,46);
    g.DrawLine(&beam,30,26,58,22);
    SolidBrush ink_brush(gdip_color(kInk));
    for (const int x : {34,54}) {
        const int y=x==34?26:23;
        const Point sling[]={{x-6,y+11},{x,y},{x+6,y+11}};
        Pen wire(gdip_color(kInk),1.4f);
        g.DrawLines(&wire,sling,3);
        g.FillPie(&ink_brush,x-7,y+6,14,10,0.f,180.f);
    }
#ifdef IMBALANCE_LIVE_ENTRY
    SolidBrush live(gdip_color(kDangerText));
    g.FillEllipse(&live,203,29,7,7);
#endif
    Pen info(gdip_color(kMuted),1.3f);
    g.DrawEllipse(&info,30,81,15,15);
    g.DrawLine(&info,37,88,37,93);
    g.DrawLine(&info,37,84,37,86);
}

// One quiet surface spans the two independently invalidated summary controls.
// Cache only the plate and separators; never cache quotes or status indicators.
ui_theme::PaintSurface g_art;
bool ensure_banner(HDC dc) {
    if(g_art.matches(1248,206)) return true;
    if(!g_art.create(dc,1248,206)) return false;
    input_style::fill(g_art.dc(),{0,0,1248,206},kCard);
    Gdiplus::Graphics g(g_art.dc());
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    round_rect(g,{28,16,1228,196},12.f,kSummary,kLine);
    for(int x:{424,838}) rule(g,x,40,1,132);
    return true;
}

#ifndef IMBALANCE_LIVE_ENTRY
void draw_banner(HDC dc,int width,int height) {
    input_style::fill(dc,{0,110,width,110+height},kSummary);
}
#endif

// Small section glyphs used by the market board and ledger.

void glyph(Gdiplus::Graphics& g,int x,int y,int kind) {
    using namespace Gdiplus;
    const auto s=g.Save();
    g.TranslateTransform(static_cast<float>(x),static_cast<float>(y));
    Pen p(gdip_color(kAccent),1.7f);
    p.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
    if(kind==0) {
        Point v[]={{0,9},{4,9},{7,2},{11,16},{14,9},{18,9}};
        g.DrawLines(&p,v,6);
    } else if(kind==1) {
        for(int i=0;i<3;++i) {
            int a=i==1?12:5,b=i*6+3;
            g.DrawLine(&p,1,b,a-2,b);
            g.DrawLine(&p,a+2,b,17,b);
            g.DrawEllipse(&p,a-2,b-2,4,4);
        }
    } else if(kind==2) {
        for(int i=0;i<3;++i) {
            g.DrawLine(&p,1,i*6+3,3,i*6+3);
            g.DrawLine(&p,7,i*6+3,17,i*6+3);
        }
    } else if(kind==3) {
        Point v[]={{2,5},{17,5},{13,1}},u[]={{16,13},{1,13},{5,17}};
        g.DrawLines(&p,v,3);g.DrawLines(&p,u,3);
    } else if(kind==4) {
        g.DrawArc(&p,1,1,16,16,0,264);
        g.DrawArc(&p,10,0,8,8,270,90);
        g.DrawLine(&p,10,0,10,8);g.DrawLine(&p,10,8,18,8);
    } else {
        g.DrawRectangle(&p,2,7,14,10);
        g.DrawArc(&p,5,0,8,12,180,180);
    }
    g.Restore(s);
}

std::wstring grouped(std::wstring value) {
    const size_t start=!value.empty() && value[0]==L'-'?1:0;
    for(size_t n=value.size();n>start+3;n-=3) value.insert(n-3,1,L',');
    return value;
}

std::wstring detail_size(const market::Row& row) {
    const auto amount=grouped(std::to_wstring(row.size));
    return (row.side=="B"?L"+":row.side=="S"?L"\u2212":L"")+amount;
}

std::wstring detail_quote(const market::Row& row,int column) {
    const auto value=cell(row,column);
    if(value=="-") return L"\u2014";
    const auto wide=panel_language::widen(value);
    return column==5?grouped(wide):wide;
}

struct BoardComparison {
    std::optional<double> delta,percent,multiple;
    double auction=0,continuous=0,imbalance=0,paired=0;
};

BoardComparison compare_quote(const market::Row* row) {
    BoardComparison c;
    if(!row) return c;
    c.auction=row->auction.value_or(0);
    c.continuous=row->continuous.value_or(0);
    c.imbalance=static_cast<double>(row->size);
    c.paired=static_cast<double>(row->paired.value_or(0));
    if(row->auction && row->continuous) {
        c.delta=c.auction-c.continuous;
        if(c.continuous>0) c.percent=(*c.delta/c.continuous)*100;
    }
    if(c.paired>0) c.multiple=c.imbalance/c.paired;
    return c;
}

std::wstring chart_number(std::optional<double> value,int digits,bool sign,const wchar_t* suffix=L"") {
    if(!value || !std::isfinite(*value)) return L"\u2014";
    const double magnitude=std::abs(*value);
    wchar_t text[64]{};
    if(magnitude>=1e8 || (magnitude>0 && magnitude<(digits==4?.00005:.005)))
        swprintf_s(text,L"%.2g",magnitude);
    else swprintf_s(text,L"%.*f",digits,magnitude);
    const auto prefix=!sign || *value==0?L"":*value>0?L"+":L"\u2212";
    return std::wstring(prefix)+text+suffix;
}

// Both volume bars have the same zero and maximum.
int bar_pixels(double amount,double peak,int width=358) {
    if(!(peak>0) || !(amount>0)) return 0;
    return static_cast<int>((std::min)(1.0,amount/peak)*width+.5);
}

// Fit the full numeric label before falling back to an ellipsis for exceptional lengths.
void metric(HDC dc,const std::wstring& value,RECT r,COLORREF color,HFONT face,UINT align=DT_LEFT) {
    for(HFONT font:{face,g_title_font,g_value_font,g_section_font}) {
        SIZE measure{};
        const auto old=SelectObject(dc,font);
        const bool fit=GetTextExtentPoint32W(dc,value.c_str(),static_cast<int>(value.size()),&measure)
            && measure.cx<=r.right-r.left;
        SelectObject(dc,old);
        if(fit) { ink(dc,value,r,color,font,align); return; }
    }
    ink(dc,value,r,color,g_ui_font,align);
}

// A blank board has no quote to visualize. Show the applied view instead
// of empty gauges. Do not read any draft controls or imply a live subscription.
void paint_board_scope(HDC dc,bool first) {
    using panel_language::translate;
    if(first) {
        std::wstring markets;
        for(const auto& choice:kMarketChecks) {
            if(!g_show_all && !market::includes_market(g_filter.market,choice.name)) continue;
            if(!markets.empty()) markets+=L"  \u00b7  ";
            markets+=translate(choice.name);
        }
        ink(dc,translate(g_show_all?"All held quotes":"Board filters"),{52,40,402,69},kLabel,g_section_font);
        metric(dc,markets.empty()?L"\u2014":markets,{51,71,402,125},kInk,g_title_font);
        ink(dc,translate("Display only, not subscription status"),{52,133,402,164},kMuted,g_ui_font);
        return;
    }
    const auto& side=g_filter.side;
    const bool any=g_show_all || side.empty();
    const auto terms=g_show_all || g_filter.symbol.empty()?0:1+std::count(g_filter.symbol.begin(),g_filter.symbol.end(),'\n');
    ink(dc,translate("Side"),{28,40,386,69},kLabel,g_section_font);
    ink(dc,translate(any?"Any":side=="B"?"Buy":side=="S"?"Sell":"Neutral"),
        {27,71,386,125},kInk,g_title_font);
    ink(dc,translate("Symbol filters")+L"   "+std::to_wstring(terms),{28,133,386,164},kMuted,g_ui_font);
    ink(dc,translate("Preset ranking"),{442,40,780,69},kLabel,g_section_font);
    const auto count=g_show_all?translate("All held quotes"):translate("Top "+std::to_string(g_filter.top_n));
    ink(dc,count,{441,71,780,125},kInk,g_title_font);
    const auto column=static_cast<size_t>(g_filter.sort);
    if(column<=static_cast<size_t>(market::Sort::market))
        ink(dc,translate(kHeadings[column])+L"   \u00b7   "+translate(g_filter.descending?"Descending":"Ascending"),
            {442,133,780,164},kMuted,g_ui_font);
}

void paint_symbol_detail(const DRAWITEMSTRUCT& item) {
    const auto dc=item.hDC;
    const auto* row=detail_row();
    if(ensure_banner(dc))
        BitBlt(dc,0,0,item.rcItem.right,206,g_art.dc(),item.CtlID==kMix?0:424,0,SRCCOPY);
    else input_style::fill(dc,item.rcItem,kSummary);
    using panel_language::translate;
    if(!row) { paint_board_scope(dc,item.CtlID==kMix); return; }
    const bool buy=row->side=="B", sell=row->side=="S";
    const auto side=buy?kBuy:sell?kDangerText:kLabel;
    if(item.CtlID==kMix) {
        const auto ticker=panel_language::widen(row->symbol);
        ink(dc,ticker,{52,32,312,66},kInk,ticker.size()>15?g_section_font:g_value_font);
        const auto tag=translate(buy?"Buy":sell?"Sell":"Neutral");
        ink(dc,tag,{315,32,396,66},side,g_section_font,DT_RIGHT);
        metric(dc,detail_size(*row),{49,64,402,124},kInk,g_metric_font);
        ink(dc,translate("Imbalance (shares)"),{52,124,398,149},kLabel,g_ui_font);
        const auto i=detail_index();
        auto status=translate(cell(*row,6));
        if(i<g_visible_health.size()) {
            const auto age=health_cell(i,7);
            if(age!="--") status+=L"   \u00b7   "+panel_language::widen(age);
            status+=L"   \u00b7   "+translate(health_cell(i,8));
        }
        const auto state=i<g_visible_health.size()?g_visible_health[i].state:feed_health::State::missing;
        const bool warn=state==feed_health::State::stale || state==feed_health::State::stopped ||
                        state==feed_health::State::missing;
        ink(dc,status,{52,151,402,179},warn?kDangerText:kMuted,g_ui_font);
        return;
    }
    const auto c=compare_quote(row);
    const auto price_color=!c.delta?kMuted:*c.delta==0?kBody:*c.delta>0?kBuy:kDangerText;
    const auto diff=chart_number(c.delta,4,true);
    const auto pct=chart_number(c.percent,2,true,L"%");
    const auto ratio=chart_number(c.multiple,2,false,L"\u00d7");

    ink(dc,translate("Price gap"),{28,32,220,66},kBody,g_section_font);
    metric(dc,diff,{26,61,258,110},price_color,g_quote_font);
    ink(dc,pct,{258,64,386,108},price_color,pct.size()>10?g_ui_font:g_section_font,DT_RIGHT);

    // Signed price gap, saturated at +/- 1%. The adjacent number is never clipped to the scale.
    constexpr int center=207;
    if(c.percent) {
        input_style::fill(dc,{28,116,386,119},kTrack);
        const int extent=static_cast<int>((std::min)(1.0,std::abs(*c.percent))*179.0+.5);
        const int left=*c.percent>0?center:center-extent;
        if(extent) input_style::fill(dc,{left,116,left+extent,119},price_color);
        input_style::fill(dc,{center-1,112,center+1,123},kBody);
    }
    for(int i=0;i<2;++i) {
        const auto val=detail_quote(*row,3+i);
        const RECT slot{i?212:28,128,i?386:202,151};
        const auto align=i?DT_RIGHT:DT_LEFT;
        ink(dc,translate(i?"Continuous price":"Auction price"),slot,kLabel,g_ui_font,align);
        ink(dc,val,{slot.left,150,slot.right,179},kInk,val.size()>14?g_ui_font:g_section_font,align);
    }
    ink(dc,translate("Imbalance / paired"),{442,32,640,66},kBody,g_section_font);
    ink(dc,ratio,{636,32,780,66},c.multiple?kInk:kMuted,ratio.size()>9?g_ui_font:g_value_font,DT_RIGHT);
    const double peak=(std::max)(c.imbalance,c.paired);
    for(int i=0;i<2;++i) {
        const int y=70+i*42;
        const auto value=i?detail_quote(*row,5):grouped(std::to_wstring(row->size));
        ink(dc,translate(i?"Paired shares":"Imbalance shares"),{442,y,573,y+24},kLabel,g_ui_font);
        ink(dc,value,{576,y,780,y+24},kInk,value.size()>18?g_small_font:g_ui_font,DT_RIGHT);
        if(i && !row->paired) continue;
        const int width=bar_pixels(i?c.paired:c.imbalance,peak,338);
        input_style::fill(dc,{442,y+28,780,y+32},kTrack);
        if(width) input_style::fill(dc,{442,y+28,442+width,y+32},i?kPaired:side);
    }
    ink(dc,translate("Net change"),{442,151,565,179},kLabel,g_ui_font);
    const auto change=row->change;
    const auto label=change?((*change>0?L"+":*change<0?L"\u2212":L"")+grouped(std::to_wstring(std::llabs(*change)))):L"\u2014";
    ink(dc,label,{565,151,780,179},!change||!*change?kMuted:*change>0?kBuy:kDangerText,g_ui_font,DT_RIGHT);
}

bool draw_market_row(const NMLVCUSTOMDRAW& draw,size_t index) {
    const HDC dc=draw.nmcd.hdc;
    const auto& row=g_visible[index];
    // Older list controls can pass the paint region rather than the row
    // bounds in nmcd.rc. Never suppress native drawing without a usable row.
    RECT bounds{};
    if (!ListView_GetItemRect(g_list,static_cast<int>(index),&bounds,LVIR_BOUNDS) ||
        IsRectEmpty(&bounds)) return false;
    RECT client{};
    if(GetClientRect(g_list,&client)) bounds.right=(std::max)(bounds.right,client.right);
    const bool selected=(ListView_GetItemState(g_list,static_cast<int>(index),LVIS_SELECTED)&LVIS_SELECTED)!=0;
    const auto base=selected?kAccentTint:(draw.nmcd.uItemState&CDIS_HOT)?kRowHover:kCard;
    const auto signal=row.side=="B"?kBuy:row.side=="S"?kDangerText:kLabel;
    input_style::fill(dc,bounds,base);
    input_style::fill(dc,{bounds.left,bounds.bottom-1,bounds.right,bounds.bottom},kHairline);
    if(selected || (index==0 && detail_index()==0))
        input_style::fill(dc,{bounds.left,bounds.top+6,bounds.left+3,bounds.bottom-6},selected?kAccent:kMuted);
    const HWND header=ListView_GetHeader(g_list);
    for(int i=0;i<9;++i) {
        RECT r{};
        if(!Header_GetItemRect(header,i,&r)) continue;
        MapWindowPoints(header,g_list,reinterpret_cast<POINT*>(&r),2);
        r.top=bounds.top; r.bottom=bounds.bottom;
        if(r.right-r.left<18) continue;
        const auto text=i>=7?health_cell(index,i):cell(row,i);
        auto value=i>=6?panel_language::translate(text):panel_language::widen(text);
        if(i==2 || i==5) value=grouped(value);
        COLORREF color=i==0?kInk:i>=6?kLabel:kBody;
        const int mid=(r.top+r.bottom)/2;
        const int width=r.right-r.left;
        if(i==0 && width>=155) {
            const auto number=(index<9?L"0":L"")+std::to_wstring(index+1);
            ink(dc,number,{r.left+10,r.top,r.left+48,r.bottom},kMuted,g_label_font);
            r.left+=37;
        }
        if(i==1 && width>=88 && (row.side=="B" || row.side=="S" || row.side=="N")) {
            {
                Gdiplus::Graphics g(dc);
                g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                Gdiplus::Pen arrow(gdip_color(signal),1.8f);
                const int x=static_cast<int>(r.left)+15;
                const int dy=row.side=="B"?-5:row.side=="S"?5:0;
                g.DrawLine(&arrow,x-5,mid-dy,x+5,mid+dy);
                if(dy) {
                    g.DrawLine(&arrow,x-3,mid+dy,x+5,mid+dy);
                    g.DrawLine(&arrow,x+5,mid+dy,x+5,mid-dy);
                }
            }
            ink(dc,panel_language::translate(row.side=="B"?"Buy":row.side=="S"?"Sell":"Neutral"),
                {r.left+32,mid-13,r.right-2,mid+12},signal,g_ui_font);
            continue;
        }
        if(i==2 && g_largest_size>0 && width>=160 && value.size()<=11) {
            const int w=width-117;
            const int length=static_cast<int>(static_cast<double>(row.size)/static_cast<double>(g_largest_size)*w+.5);
            input_style::fill(dc,{r.left+9,mid-2,r.left+9+w,mid+2},kLine);
            if(length>0) input_style::fill(dc,{r.left+9,mid-2,r.left+9+length,mid+2},signal);
            color=kInk;
        }
        if(i>=7 && index<g_visible_health.size()) {
            const auto state=g_visible_health[index].state;
            if(state==feed_health::State::stale || state==feed_health::State::stopped ||
               state==feed_health::State::missing) color=kDangerText;
            else color=i==8?kLabel:kMuted;
#ifdef IMBALANCE_LIVE_ENTRY
            if (g_run && i==8 && state==feed_health::State::recent) color=text=="Shortlisted"?kBuy:kWarnText;
#endif
            if(i==8 && width>34) {
                Gdiplus::Graphics g(dc);
                g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                Gdiplus::SolidBrush b(gdip_color(color));
                g.FillEllipse(&b,static_cast<int>(r.left)+10,mid-3,6,6);
                r.left+=13;
            }
        }
        r.left+=10; r.right-=10;
        if(i==0 && value.size()>3 && value[value.size()-3]==L'.') {
            const auto ticker=value.substr(0,value.size()-3);
            SIZE size{};
            const auto old=SelectObject(dc,g_section_font);
            GetTextExtentPoint32W(dc,ticker.c_str(),static_cast<int>(ticker.size()),&size);
            SelectObject(dc,old);
            if(size.cx+27<=r.right-r.left) {
                ink(dc,ticker,r,kInk,g_section_font);
                r.left+=size.cx+1;
                r.top+=2;
                ink(dc,value.substr(value.size()-3),r,kMuted,g_label_font);
                continue;
            }
        }
        ink(dc,value,r,color,i==8?g_small_font:i==2 && value.size()<10?g_section_font:i>=2 && i<=5?g_table_font:g_ui_font,i>=2&&i<=5?DT_RIGHT:DT_LEFT);
    }
    return true;
}
void paint_waiting(const DRAWITEMSTRUCT& item) {
    using namespace Gdiplus;
    input_style::fill(item.hDC,item.rcItem,kCard);
    Graphics g(item.hDC);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    // Three empty rows and a header, drawn only in the table's empty state.
    round_rect(g,{56,23,114,67},7.f,kSummary,kField);
    Pen line(gdip_color(kFieldHover),1.5f);
    line.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
    g.DrawLine(&line,57,35,113,35);
    for(int y : {44,52,60}) {
        g.DrawLine(&line,65,y,76,y);
        g.DrawLine(&line,86,y,104,y);
    }
    SolidBrush dot(gdip_color(kAccent));
    g.FillEllipse(&dot,63,27,4,4);
}
