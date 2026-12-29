// Real loopback sockets on ephemeral ports only. No PProAPI discovery or order engine.
#include "preview.cpp"

namespace {
void require_board(bool ok, const char* step) {
    if (!ok) { std::fprintf(stderr,"FAILED: %s (%d)\n",step,WSAGetLastError()); std::exit(1); }
}

bool pending_request(SOCKET server, long seconds) {
    fd_set fds{};
    FD_SET(server,&fds);
    timeval timeout{seconds,0};
    return select(0,&fds,nullptr,nullptr,&timeout)==1;
}

void expect_request(SOCKET server,const std::string& path,bool reject=false) {
    require_board(pending_request(server,4),"receive subscription");
    SOCKET client=accept(server,nullptr,nullptr);
    require_board(client!=INVALID_SOCKET,"accept");
    DWORD timeout=2000;
    require_board(setsockopt(client,SOL_SOCKET,SO_RCVTIMEO,reinterpret_cast<const char*>(&timeout),sizeof(timeout))==0,"timeout");
    std::string wire;
    char buf[4096];
    while (wire.find("\r\n\r\n")==std::string::npos) {
        const int n=recv(client,buf,sizeof(buf),0);
        require_board(n>0 && wire.size()<16384,"complete request");
        wire.append(buf,n);
    }
    require_board(wire.find("GET "+path+" HTTP/1.1\r\n")==0,"exact feed request");
    const char* response=reject ? "HTTP/1.1 400 Unsupported\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"
                                : "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\n{}";
    const int len=static_cast<int>(std::strlen(response));
    require_board(send(client,response,len,0)==len,"mock reply");
    closesocket(client);
}
}

int main() {
    imbalance_udp::UdpInput original;
    require_board(original.open(0) && original.port()>=49152,"exclusive listener");
    unsigned short port=original.port();
    const auto reject=[](const auto&,unsigned short,unsigned short){return false;};
    require_board(!confirm_board_port(port,reject) && port==original.port(),"cancel preserves port");
    require_board(confirm_board_port(port,[&](const std::string& owner,unsigned short busy,unsigned short alt){
        return busy==original.port() && alt>=49152 && alt!=busy &&
            owner.find(" PID "+std::to_string(GetCurrentProcessId()))!=std::string::npos;
    }) && port!=original.port(),"confirmed alternate");
    require_board(confirm_board_port(port,reject),"available port needs no override");
    SOCKET server=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    sockaddr_in addr{};
    addr.sin_family=AF_INET;
    addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    int length=sizeof(addr);
    const BOOL exclusive=TRUE;
    require_board(server!=INVALID_SOCKET &&
        setsockopt(server,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<const char*>(&exclusive),sizeof(exclusive))==0 &&
        bind(server,reinterpret_cast<sockaddr*>(&addr),length)==0 &&
        getsockname(server,reinterpret_cast<sockaddr*>(&addr),&length)==0 && listen(server,2)==0,"mock listener");
    const auto api=ntohs(addr.sin_port);
    require_board(api>=49152 && api!=8080,"mock port");
    for (auto connect_api:{BoardMode::listen,BoardMode::standard,BoardMode::with_amex,BoardMode::amex_only}) {
        g_running=true;
        g_worker=std::thread(feed_worker,nullptr,0u,api,original.port(),connect_api);
        g_worker.join();
        require_board(!g_running && !pending_request(server,0),"occupied port blocks HTTP and never steals feed");
    }
    g_running=true;
    g_worker=std::thread(feed_worker,nullptr,0u,api,port,board_mode("NASDAQ+NYSE"));
    const std::string query="symbol=*.NQ,*.NY&feedtype=IMBALANCE";
    expect_request(server,"/Register?"+query);
    expect_request(server,"/SetOutput?"+query+"&output="+std::to_string(port)+"&status=on");
    SYSTEMTIME utc{},et{};
    GetSystemTime(&utc);
    std::string day,error;
    require_board(trading_ledger::eastern_time(utc,et,day,error),"ET clock");
    char stamp[40];
    sprintf_s(stamp,"%02u:%02u:%02u.%03u",et.wHour,et.wMinute,et.wSecond,et.wMilliseconds);
    const std::string packet=std::string("Message=IMBALANCE,Symbol=TEST.NQ,Mmid=Q,Side=B,Volume=50,AuctionPrice=10,MarketTime=")+stamp+
        "\nMessage=Imbalance,Symbol=SIM.NY,Source=NYSE,Side=S,Volume=90,AuctionPrice=11,MarketTime="+stamp+"\n";
    addr.sin_port=htons(port);
    SOCKET tx=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
    const auto snapshot_rx=[] {
        std::lock_guard<std::mutex> lock(g_rows_mutex);
        return g_board_rx;
    };
    require_board(snapshot_rx().port==port && !snapshot_rx().packets &&
        std::strstr(snapshot_rx().empty_hint(),"No UDP packets"),"bound but silent");
    const auto inject=[&](const std::string& bytes, ULONGLONG expected) {
        const int count=static_cast<int>(bytes.size());
        require_board(sendto(tx,bytes.data(),count,0,reinterpret_cast<sockaddr*>(&addr),length)==count,"diagnostic packet");
        for(int i=0;i<200 && snapshot_rx().packets<expected;++i) Sleep(10);
        require_board(snapshot_rx().packets==expected,"published diagnostics");
    };
    inject("Message=TRADE\nMessage=STATUS\nMessage=TRADE\nMessage=STATUS\n",1);
    require_board(snapshot_rx().other==4 && std::strstr(snapshot_rx().empty_hint(),"no IMBALANCE") &&
        snapshot_rows().empty(),"non-imbalance messages are not quotes");
    inject("Message=IMBALANCE,Symbol=VEN.X,Mmid=X,Side=B,Volume=50\nbad-field\n",2);
    require_board(snapshot_rx().unsupported==1 && snapshot_rx().malformed==1 && snapshot_rows().empty(),
        "unsupported venue and invalid record are distinct");
    inject("Message=IMBALANCE,Symbol=TIME.NQ,Mmid=Q,Side=B,Volume=90,MarketTime=invalid\n",3);
    require_board(snapshot_rx().invalid_time==1 && std::strstr(snapshot_rx().empty_hint(),"MarketTime") &&
        snapshot_rows().empty(),"missing time never admitted");
    market::Row view_test;
    market::WireStats view_stats;
    const std::string typed="Message=Imbalance,Symbol=TEST+A.NY,Source=NYSE,Side=B,Volume=60,MarketTime="+std::string(stamp);
    require_board(auto_live::parse_wire(typed,view_test,error,&view_stats) && error==market::kDisplayOnlySymbol &&
        view_stats.plus_rejected==1 && !auto_live::parse_wire(typed,view_test,error,&view_stats,true),
        "board display syntax never expands the strategy parser");
    auto_live::FeedRows strict;
    ULONGLONG effective=0;
    require_board(strict.ingest(view_test,10000,nullptr,auto_live::market_ms(stamp),&effective) && !effective &&
        !strict.current_quote(view_test.symbol) && !market::valid_symbol(view_test.symbol),
        "board quote cannot enter a strategy cache even by direct ingestion");
    BoardRx times;
    times.observed(33900101,33900000,0);
    times.observed(33900100,33900000,10000);
    times.observed(33900000,33905000,5000);
    require_board(times.deltas.ahead==1 && times.deltas.minimum==-100 && times.deltas.maximum==5000,
        "accepted lead and delay extrema exclude rejected records");
    times.observed(33900000,33905001,0);
    times.observed(33900000,33900000,0);
    require_board(times.future==1 && times.late==1 && times.ignored==1 && times.last_delta_ms==5001,
        "separate future, expired and out-of-sequence updates");
    require_board(times.deltas.whole_second==1 && times.deltas.fractional==1,
        "count whole and fractional MarketTime only for usable records");
    inject(packet,4);
    require_board(snapshot_rx().packets==4 && snapshot_rx().usable==2 && snapshot_rx().other==4,
        "mixed feed recovers and preserves diagnostic counts");
    require_board(snapshot_rx().wire.named==1 && snapshot_rx().wire.nyse==1 &&
        snapshot_rx().wire.mmid==3 && snapshot_rx().wire.other==4, "wire formats counted before time checks");
    const auto display=rank_display_rows(snapshot_rows(),market::Filter{});
    require_board(display.size()==2 && display.front().symbol=="SIM.NY" && display.back().symbol=="TEST.NQ" &&
                  original.queued(0)==0 && !pending_request(server,0),"board receives both markets without touching original");
#ifdef IMBALANCE_LIVE_ENTRY
    const std::string correction=std::string("Message=Imbalance,Symbol=SIM.NY,Mmid=Q,Side=B,Volume=250,MarketTime=")+stamp;
    inject(correction,5);
    const auto unchanged=rank_display_rows(snapshot_rows(),market::Filter{});
    require_board(snapshot_rx().usable==2 && unchanged.size()==2 && unchanged.front().symbol=="SIM.NY" &&
        unchanged.front().mmid=="N" && unchanged.front().side=="S","wrong venue cannot overwrite NYSE quote");
    inject(correction+",Source=NYSE",6);
    const auto remaining=snapshot_rows();
    require_board(snapshot_rx().wire.conflicts==1 && remaining.size()==1 && remaining.front().symbol=="TEST.NQ",
        "conflicting sources quarantine only the named listing");
    inject(packet,7);
    require_board(snapshot_rows().size()==1,"same stamp cannot revive the quarantined listing");
#endif
    stop_feed();
    clear_rows();
    require_board(!snapshot_rx().port && !snapshot_rx().packets,"reset on feed change");
    const std::string am="symbol=*.AM&feedtype=IMBALANCE";
    g_running=true;
    g_worker=std::thread(feed_worker,nullptr,0u,api,port,board_mode("AMEX"));
    expect_request(server,"/Register?"+am);
    expect_request(server,"/SetOutput?"+am+"&output="+std::to_string(port)+"&status=on");
    const std::string sample="Message=Imbalance,Symbol=AAA.AM,Source=AMEX,Side=B,Volume=70,MarketTime="+std::string(stamp);
    inject(sample+"\nMessage=Imbalance,Symbol=BBB.AM,Source=NYSE,Side=S,Volume=80,MarketTime="+stamp+
           "\nSymbol=CCC.AM,Mmid=A,Side=B,Volume=40,MarketTime="+stamp+
           "\nSymbol=BAD.AM,Side=B,Volume=55,MarketTime="+stamp+"\n",1);
    market::Filter am_filter;
    am_filter.market="AMEX";
    require_board(snapshot_rx().usable==3 && snapshot_rx().wire.amex==1 &&
        rank_display_rows(snapshot_rows(),am_filter).size()==3 &&
        rank_display_rows(snapshot_rows(),market::Filter{}).empty(),"AMEX board, not NYSE; no suffix-only wire");
#ifdef IMBALANCE_LIVE_ENTRY
    inject(sample+",Mmid=N",2);
    inject(sample,3);
    require_board(snapshot_rx().wire.conflicts==1 && snapshot_rows().size()==2,"AMEX conflict fence");
#endif
    stop_feed();
    clear_rows();
    g_running=true;
    g_worker=std::thread(feed_worker,nullptr,0u,api,port,board_mode("NASDAQ+NYSE+AMEX"));
    expect_request(server,"/Register?"+query);
    expect_request(server,"/SetOutput?"+query+"&output="+std::to_string(port)+"&status=on");
    expect_request(server,"/Register?"+am,true);
    inject(packet,1);
    require_board(snapshot_rx().usable==2 && !pending_request(server,0) && snapshot_rx().amex_failed &&
        std::string_view(snapshot_rx().setup)=="amex_failed","AMEX refusal preserves Q/N and failure status");
    stop_feed();
    clear_rows();
    g_running=true;
    g_worker=std::thread(feed_worker,nullptr,0u,api,port,board_mode("AMEX+UNKNOWN"));
    expect_request(server,"/Register?"+am);
    expect_request(server,"/SetOutput?"+am+"&output="+std::to_string(port)+"&status=on",true);
    for (int i=0;i<100 && g_running;++i) Sleep(10);
    require_board(!g_running && !pending_request(server,0) && std::string_view(snapshot_rx().setup)=="failed",
        "AMEX-only refusal stops without Q/N fallback");
    stop_feed();
    clear_rows();
    g_running=true;
    g_worker=std::thread(feed_worker,nullptr,0u,api,port,board_mode("NASDAQ+NYSE+AMEX"));
    expect_request(server,"/Register?"+query);
    expect_request(server,"/SetOutput?"+query+"&output="+std::to_string(port)+"&status=on");
    expect_request(server,"/Register?"+am);
    expect_request(server,"/SetOutput?"+am+"&output="+std::to_string(port)+"&status=on");
    const std::string nyse_am="Message=Imbalance,Symbol=TEST.AM,Source=NYSE,Side=B,Volume=50,MarketTime="+std::string(stamp);
    const std::string view="Message=Imbalance,Symbol=SHOW+.NY,Source=NYSE,Side=B,Volume=999,MarketTime="+std::string(stamp);
    inject("Message=Imbalance,Symbol=TEST.AM,Source=ARCA,Side=B,Volume=110,MarketTime="+std::string(stamp),1);
    require_board(!g_bad_until && snapshot_rx().wire.arca==1 && snapshot_rx().malformed==0 &&
        std::strstr(snapshot_rx().empty_hint(),"ARCA excluded") && snapshot_rows().empty(),
        "ARCA alone is not a primary quote or a malformed primary update");
    inject(packet+nyse_am+"\n"+view+"\n",2);
    const auto three=snapshot_rx();
    require_board(three.mode==BoardMode::with_amex && std::string_view(three.setup)=="http_2xx" &&
        three.usable==3 && three.wire.nyse_am==1 && three.counts.nq==1 && three.counts.ny==1 &&
        three.counts.am==1 && three.counts.view==1 && three.wire.plus_display==1 && !three.amex_failed &&
        !pending_request(server,0),"three markets plus independent display-only receipt");
    market::Filter all;
    all.market="NASDAQ+NYSE+AMEX+UNKNOWN";
    all.top_n=1;
    const auto top=rank_display_rows(snapshot_rows(),all);
    require_board(top.size()==1 && top[0].symbol=="SIM.NY","display only never displaces Top 1");
    all.top_n=100;
    const auto full=rank_display_rows(snapshot_rows(),all,nullptr,true);
    require_board(full.size()==4 && full[0].symbol=="SHOW+.NY","show all keeps literal plus");
    inject(view+",PairedVolume=BAD\n"+nyse_am+",ContinuousPrice=x\n"+view,3);
    require_board(snapshot_rx().wire.invalid_volume==1 && snapshot_rx().wire.invalid_price==1 &&
        snapshot_rx().wire.am_invalid_price==1 && !snapshot_rx().wire.am_invalid_volume &&
        snapshot_rows().size()==2,"per-market diagnostics and same-stamp rejection fences for display-only quotes");
    stop_feed();
    clear_rows();
    require_board(!snapshot_rx().wire.arca && !snapshot_rx().counts.nq && !snapshot_rx().counts.view,
        "new session clears independent counters");
    closesocket(tx);
    closesocket(server);
    std::puts("BOARD PORT CONFLICT AND FEED RECOVERY PASSED (LOOPBACK MOCK ONLY)");
    return 0;
}
