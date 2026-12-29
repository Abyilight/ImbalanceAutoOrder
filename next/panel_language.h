#pragma once

#include <windows.h>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace panel_language {

// Only the GUI thread reads or changes this preference. Protocol and audit
// text always use the original English strings.
inline bool simplified_chinese = false;
constexpr wchar_t kChinese[] = L"\u7b80\u4f53\u4e2d\u6587";

inline std::wstring widen(std::string_view value) {
    return std::wstring(value.begin(), value.end());
}

inline std::wstring translate_line(std::wstring_view english, bool allow_divider = true) {
    static const std::unordered_map<std::wstring_view, std::wstring_view> phrases{
        {L"Exits 1...",L"\u5e73\u4ed3 1..."},
        {L"Exits 2...",L"\u5e73\u4ed3 2..."},
        {L"+ exit",L"+ \u5e73\u4ed3"},
        {L"Open 1",L"\u5f00\u76d8 1"},
        {L"Open 2",L"\u5f00\u76d8 2"},
        {L"Close 1",L"\u6536\u76d8 1"},
        {L"Close 2",L"\u6536\u76d8 2"},
        {L"Editing preset",L"\u5f53\u524d\u7f16\u8f91\u65b9\u6848"},
        {L"Open cap (1+2)",L"\u5f00\u76d8\u4e0a\u9650 (1+2)"},
        {L"Close cap (1+2)",L"\u6536\u76d8\u4e0a\u9650 (1+2)"},
        {L"Window",L"\u65f6\u6bb5"},
        {L"Start - end",L"\u5f00\u59cb - \u7ed3\u675f"},
        {L"Entry",L"\u8fdb\u573a"},
        {L"Market default",L"\u5e02\u573a\u9ed8\u8ba4\u8def\u7531"},
        {L"Largest order: ",L"\u6700\u5927\u80a1\u6570\uff1a"},
        {L"Trading windows must be in order and cannot overlap.",L"\u4ea4\u6613\u65f6\u6bb5\u987b\u4f9d\u6b21\u6392\u5217\uff0c\u4e0d\u80fd\u91cd\u53e0\u3002"},
        {L"Elapsed windows skipped. Running only today's remaining windows.",L"\u5df2\u8df3\u8fc7\u7ed3\u675f\u7684\u65f6\u6bb5\u3002\u53ea\u6267\u884c\u4eca\u5929\u4f59\u4e0b\u7684\u5df2\u9009\u65f6\u6bb5\u3002"},
        {L"Recheck",L"\u590d\u6d4b"},
        {L"Sync time",L"\u4e00\u952e\u6821\u65f6"},
        {L"CHECK CLOCK",L"\u68c0\u67e5\u65f6\u949f"},
        {L"Last start blocked: PC time outside the limit. Sync time outside trading, then recheck.",
         L"\u4e0a\u6b21\u542f\u52a8\u88ab\u963b\u6b62\uff1a\u7535\u8111\u65f6\u95f4\u504f\u5dee\u8d85\u9650\u3002\u8bf7\u5728\u975e\u4ea4\u6613\u65f6\u540c\u6b65\u65f6\u95f4\uff0c\u518d\u590d\u6d4b\u3002"},
        {L"Last start blocked: clock changed. Wait for stable time and recheck.",
         L"\u4e0a\u6b21\u542f\u52a8\u88ab\u963b\u6b62\uff1a\u68c0\u6d4b\u5230\u65f6\u949f\u8df3\u53d8\u3002\u8bf7\u7b49\u5f85\u65f6\u95f4\u7a33\u5b9a\u540e\u590d\u6d4b\u3002"},
        {L"Last start blocked: auction exit requires a time sample. Check network and NTP (UDP 123).",
         L"\u4e0a\u6b21\u542f\u52a8\u88ab\u963b\u6b62\uff1a\u7ade\u4ef7\u5e73\u4ed3\u9700\u8981\u65f6\u95f4\u6837\u672c\u3002\u8bf7\u68c0\u67e5\u7f51\u7edc\u548c NTP\uff08UDP 123\uff09\u3002"},
        {L"Not armed: time sync in progress or cannot be verified.",L"\u672a\u542f\u7528\uff1a\u6821\u65f6\u4e2d\u6216\u65e0\u6cd5\u6838\u5b9e\u6821\u65f6\u72b6\u6001\u3002"},
        {L"Over budget",L"\u8d85\u51fa\u4e0b\u5355\u9884\u7b97"},
        {L"Over price cap",L"\u8d85\u51fa\u6bcf\u80a1\u4e0a\u9650"},
        {L"Focus",L"\u7126\u70b9\u89c2\u5bdf"},
        {L"Next Focus  |  Read only",L"Next \u7126\u70b9\u89c2\u5bdf  |  \u53ea\u8bfb"},
        {L"Board",L"\u770b\u677f"},
        {L"Pinned",L"\u81ea\u9009"},
        {L"Add symbol",L"\u6dfb\u52a0\u81ea\u9009"},
        {L"Unpin",L"\u79fb\u51fa\u81ea\u9009"},
        {L"Pin row",L"\u52a0\u5165\u81ea\u9009"},
        {L"Prev size",L"\u524d\u6b21\u80a1\u6570"},
        {L"Last event",L"\u6700\u8fd1\u5f02\u52a8"},
        {L"Spread",L"\u65b9\u5411\u4ef7\u5dee"},
        {L"Spread %",L"\u4ef7\u5dee\u7387"},
        {L"Est. limit",L"\u4f30\u7b97\u9650\u4ef7"},
        {L"Residual",L"\u9650\u4ef7\u540e\u4f59\u5dee"},
        {L"Note",L"\u8bf4\u660e"},
        {L"Size x2+",L"\u653e\u91cf \u22652\u500d"},
        {L"Below half",L"\u8dcc\u7834\u534a\u5cf0"},
        {L"No AucPx",L"\u7f3a\u7ade\u4ef7\u4ef7"},
        {L"No CntPx",L"\u7f3a\u8fde\u7eed\u4ef7"},
        {L"No market plan",L"\u65e0\u5bf9\u5e94\u5e02\u573a"},
        {L"Check settings",L"\u68c0\u67e5\u53c2\u6570"},
        {L"Quarantined",L"\u884c\u60c5\u9694\u79bb"},
        {L"Not received",L"\u672a\u6536\u5230"},
        {L"On board",L"\u699c\u5185"},
        {L"Off board",L"\u699c\u5916"},
        {L"Observations",L"\u8fde\u7eed\u89c2\u5bdf"},
        {L"Unchanged",L"\u8fde\u7eed\u672a\u53d8"},
        {L"Size change",L"\u5b9e\u9645\u589e\u51cf"},
        {L"Side peak",L"\u540c\u5411\u5cf0\u503c"},
        {L"Screen cushions only",L"\u6309\u753b\u9762\u7f13\u51b2\u4f30\u7b97\uff0c\u4e0d\u542b\u672c\u8f6e\u9650\u5236"},
        {L"Run estimates",L"\u6309\u672c\u8f6e\u53c2\u6570\u4f30\u7b97"},
        {L"No active plan",L"\u6682\u65e0\u672c\u8f6e\u53c2\u6570"},
        {L"Read only. No orders or subscriptions.",L"\u53ea\u8bfb\uff0c\u4e0d\u4e0b\u5355\u3001\u4e0d\u589e\u52a0\u8ba2\u9605\u3002"},
        {L"Use a full symbol: ABC.NQ, ABC.NY or ABC.AM",L"\u8bf7\u8f93\u5165\u5b8c\u6574\u4ee3\u7801\uff0c\u4f8b\u5982 ABC.NQ\u3001ABC.NY \u6216 ABC.AM"},
        {L"Pin a full symbol or double-click a board row.",L"\u8f93\u5165\u5b8c\u6574\u4ee3\u7801\uff0c\u6216\u53cc\u51fb\u770b\u677f\u4e2d\u7684\u4e00\u884c\u52a0\u5165\u81ea\u9009\u3002"},
        {L"No board rows. Add a full symbol to watch it.",L"\u770b\u677f\u6682\u65e0\u6570\u636e\u3002\u53ef\u8f93\u5165\u5b8c\u6574\u4ee3\u7801\u52a0\u5165\u81ea\u9009\u3002"},
        {L"Spread: B = Cnt - Auc, S = Auc - Cnt. Residual uses the rounded limit instead of Auc. Not profit.",L"\u65b9\u5411\u4ef7\u5dee\uff1aB \u7528\u8fde\u7eed\u4ef7\u51cf\u7ade\u4ef7\u4ef7\uff0cS \u76f8\u53cd\u3002\u4f59\u5dee\u628a\u7ade\u4ef7\u4ef7\u6362\u4e3a\u53d6\u6574\u540e\u7684\u9650\u4ef7\uff0c\u4e0d\u4ee3\u8868\u5229\u6da6\u3002"},
        {L"Latest event: turn, size at least 2x, or below half the side peak. Pins last until app exit.",L"\u6700\u8fd1\u5f02\u52a8\uff1a\u8f6c\u5411\u3001\u540c\u5411\u80a1\u6570\u81f3\u5c11\u7ffb\u500d\uff0c\u6216\u8dcc\u7834\u540c\u5411\u5cf0\u503c\u4e00\u534a\u3002\u81ea\u9009\u4fdd\u7559\u81f3\u9000\u51fa\u7a0b\u5e8f\u3002"},
        {L"SCHEDULED", L"\u5df2\u9884\u7ea6"},
        {L"Live strategy: scheduled", L"\u5b9e\u76d8\u7b56\u7565\uff1a\u5df2\u9884\u7ea6"},
        {L"Cancel schedule", L"\u53d6\u6d88\u9884\u7ea6"},
        {L"After all selected windows end, Enable live schedules the next trading day. Stop does not cancel orders or close positions.",
         L"\u6240\u9009\u65f6\u6bb5\u5168\u90e8\u7ed3\u675f\u540e\uff0c\u201c\u542f\u7528\u5b9e\u76d8\u201d\u5c06\u9884\u7ea6\u4e0b\u4e00\u4e2a\u4ea4\u6613\u65e5\u3002\u505c\u6b62\u4e0d\u4f1a\u64a4\u5355\u6216\u5e73\u4ed3\u3002"},
        {L"Cancel the schedule and exit?", L"\u53d6\u6d88\u672c\u6b21\u9884\u7ea6\u5e76\u9000\u51fa\uff1f"},
        {L"Keep this app open. Use Cancel schedule to stop.", L"\u8bf7\u4fdd\u6301\u672c\u7a0b\u5e8f\u8fd0\u884c\u3002\u70b9\u51fb\u201c\u53d6\u6d88\u9884\u7ea6\u201d\u53ef\u505c\u6b62\u3002"},
        {L"After a PPro8 restart, sign in to the same Live user before checks begin.", L"\u5982 PPro8 \u91cd\u542f\uff0c\u8bf7\u5728\u9884\u68c0\u524d\u91cd\u65b0\u767b\u5f55\u540c\u4e00\u5b9e\u76d8\u7528\u6237\u3002"},
        {L"PPro8 start time changed. Same Live user and templates verified. Continuing checks.", L"PPro8 \u542f\u52a8\u65f6\u95f4\u5df2\u53d8\u3002\u5b9e\u76d8\u7528\u6237\u548c\u6a21\u677f\u4e00\u81f4\uff0c\u7ee7\u7eed\u9884\u68c0\u3002"},
        {L"Earlier orders today are unresolved. Their symbols stay blocked.", L"\u4eca\u5929\u6709\u5148\u524d\u59d4\u6258\u7684\u7ed3\u679c\u4e0d\u660e\uff0c\u76f8\u5173\u80a1\u7968\u4ecd\u7981\u6b62\u91cd\u590d\u4e0b\u5355\u3002"},
        {L"They may still fill outside this run's fill limits and automatic cancels. Do not resend.", L"\u8fd9\u4e9b\u59d4\u6258\u4ecd\u53ef\u80fd\u6210\u4ea4\uff0c\u4e0d\u8ba1\u5165\u672c\u8f6e\u6210\u4ea4\u4e0a\u9650\uff0c\u4e5f\u4e0d\u5728\u672c\u8f6e\u81ea\u52a8\u64a4\u5355\u8303\u56f4\u5185\u3002\u8bf7\u52ff\u91cd\u53d1\u3002"},
        {L"Checks begin up to 2 minutes early. No orders before the window.", L"\u6700\u591a\u63d0\u524d 2 \u5206\u949f\u91cd\u65b0\u68c0\u67e5\uff0c\u4e0d\u4f1a\u63d0\u524d\u4e0b\u5355\u3002"},
        {L"Schedule canceled. No order was armed.", L"\u9884\u7ea6\u5df2\u53d6\u6d88\uff0c\u672a\u542f\u7528\u4e0b\u5355\u3002"},
        {L"Clock changed or scheduled window missed. No rollover. Not armed.", L"\u65f6\u949f\u5f02\u5e38\u6216\u5df2\u9519\u8fc7\u9884\u7ea6\u65f6\u6bb5\u3002\u672a\u542f\u7528\uff0c\u4e0d\u518d\u987a\u5ef6\u3002"},
        {L"Open has ended. Only today's selected close window will run.", L"\u5f00\u76d8\u65f6\u6bb5\u5df2\u7ed3\u675f\u3002\u4ec5\u4f7f\u7528\u4eca\u5929\u5df2\u52fe\u9009\u7684\u6536\u76d8\u65f6\u6bb5\u3002"},
        {L"Clock or selected session changed. Not armed.", L"\u65f6\u949f\u6216\u4ea4\u6613\u65e5\u5df2\u53d1\u751f\u53d8\u5316\uff0c\u672a\u542f\u7528\u3002"},
        {L"Scheduled PPro8 templates or profile changed. Not armed.", L"\u9884\u7ea6\u65f6\u7684 PPro8 \u6a21\u677f\u6216\u914d\u7f6e\u5df2\u53d8\u66f4\uff0c\u672a\u542f\u7528\u3002"},
        {L"No verified trading date for this schedule. Check the Eastern calendar.", L"\u65e0\u6cd5\u786e\u8ba4\u9884\u7ea6\u4ea4\u6613\u65e5\uff0c\u8bf7\u68c0\u67e5\u7f8e\u4e1c\u4ea4\u6613\u65e5\u5386\u3002"},
        {L"Invalid effective entry window.", L"\u5b9e\u9645\u8fdb\u573a\u65f6\u6bb5\u65e0\u6548\u3002"},
        {L"Missing auction templates.", L"\u7f3a\u5c11\u7ade\u4ef7\u6a21\u677f\u3002"},
        {L"No",L"\u5426"},
        {L"Attempted gross USD cap", L"\u59d4\u6258\u603b\u989d\u4e0a\u9650 USD"},
        {L"Order limits", L"\u4e0b\u5355\u4e0a\u9650"},
        {L"Trade limits", L"\u6210\u4ea4\u4e0a\u9650"},
        {L"Run total ($)", L"\u672c\u8f6e\u603b\u989d ($)"},
        {L"Fill total ($)", L"\u6210\u4ea4\u603b\u989d ($)"},
        {L"Per share ($)", L"\u6bcf\u80a1\u4ef7\u683c ($)"},
        {L"Same as order total", L"\u8ddf\u968f\u4e0b\u5355\u603b\u989d"},
        {L"Stock ranking", L"\u80a1\u7968\u6392\u540d"},
        {L"Rank within budget", L"\u53ea\u5728\u9884\u7b97\u5185\u6392\u540d"},
        {L"Order budget", L"\u4e0b\u5355\u9884\u7b97"},
        {L"Use recent quotes only", L"\u53ea\u7528\u6700\u65b0\u884c\u60c5\u6392\u540d"},
        {L"Recheck before ordering", L"\u4e0b\u5355\u524d\u518d\u67e5\u6392\u540d"},
        {L"Required", L"\u5fc5\u586b"},
        {L"Linked", L"\u5df2\u5173\u8054"},
        {L"Enter the total order limit in dollars.", L"\u8bf7\u586b\u5199\u4e0b\u5355\u603b\u989d\u4e0a\u9650\uff08\u7f8e\u5143\uff09\u3002"},
        {L"No limit", L"\u4e0d\u9650"},
        {L"Enter an order total and make sure both dollar limits match.", L"\u8bf7\u586b\u5199\u4e0b\u5355\u603b\u989d\uff0c\u5e76\u786e\u8ba4\u4e24\u4e2a\u91d1\u989d\u4e0a\u9650\u4e00\u81f4\u3002"},
        {L"Open filters...", L"\u6253\u5f00\u7b5b\u9009\u7a97\u53e3..."},
        {L"Fill caps (optional)", L"\u6210\u4ea4\u4e0a\u9650\uff08\u9009\u586b\uff09"},
        {L"USD", L"\u7f8e\u5143"},
        {L"Stocks", L"\u4e0d\u540c\u80a1\u7968\u6570"},
        {L"At any trade limit, stop new orders and try to cancel this run's open orders, including exits.", L"\u8fbe\u5230\u4efb\u4e00\u6210\u4ea4\u4e0a\u9650\uff0c\u5c31\u505c\u6b62\u4e0b\u5355\uff0c\u5e76\u5c1d\u8bd5\u64a4\u9500\u672c\u6b21\u6240\u6709\u6302\u5355\uff08\u542b\u5e73\u4ed3\u5355\uff09\u3002"},
        {L"Entry shares exceed the fill cap. No resizing. At a limit, stop and try to cancel this run's orders, including exits.", L"\u8fdb\u573a\u80a1\u6570\u8d85\u8fc7\u6210\u4ea4\u80a1\u6570\u4e0a\u9650\uff0c\u4e0d\u4f1a\u7f29\u5355\u3002\u6210\u4ea4\u8fbe\u9650\u540e\u505c\u5355\u5e76\u5c1d\u8bd5\u64a4\u9500\u672c\u8f6e\u6302\u5355\uff08\u542b\u5e73\u4ed3\u5355\uff09\u3002"},
        {L"One full entry hits the share cap. Stop new orders and try to cancel this run's open orders, including exits.", L"\u4e00\u7b14\u8fdb\u573a\u5168\u90e8\u6210\u4ea4\u5373\u8fbe\u80a1\u6570\u4e0a\u9650\uff0c\u505c\u6b62\u65b0\u5355\u5e76\u5c1d\u8bd5\u64a4\u9500\u672c\u6b21\u6302\u5355\uff08\u542b\u5e73\u4ed3\u5355\uff09\uff0c\u53ef\u80fd\u65e0\u6cd5\u81ea\u52a8\u5e73\u4ed3\u3002"},
        {L"Short entries only; LOC Buy to cover", L"\u4ec5\u9650\u5356\u7a7a\u8fdb\u573a\uff1bLOC \u4f7f\u7528 Buy \u56de\u8865\u7a7a\u4ed3\u3002"},
        {L"Trades can exceed limits. Stop ends monitoring but does not cancel orders or close positions.", L"\u6210\u4ea4\u53ef\u80fd\u8d85\u9650\u3002\u624b\u52a8\u505c\u6b62\u53ea\u4f1a\u7ed3\u675f\u76d1\u63a7\uff0c\u4e0d\u4f1a\u64a4\u5355\u6216\u5e73\u4ed3\u3002"},
        {L"Entry: Limit DAY. Stop ends monitoring; it does not cancel or flatten.", L"\u9650\u4ef7 DAY \u8fdb\u573a\u3002\u624b\u52a8\u505c\u6b62\u4f1a\u7ed3\u675f\u76d1\u63a7\uff0c\u4e0d\u4f1a\u64a4\u5355\u6216\u5e73\u4ed3\u3002"},
        {L"Only verified terminal DAY fills before cutoff can exit. Working entries may survive the cutoff.", L"\u53ea\u5bf9\u622a\u6b62\u524d\u5df2\u6838\u5b9e\u4e14\u59d4\u6258\u5df2\u7ed3\u675f\u7684 DAY \u6210\u4ea4\u7533\u8bf7\u5e73\u4ed3\u3002\u8fdb\u573a\u6302\u5355\u53ef\u80fd\u5728\u622a\u6b62\u540e\u4ecd\u6709\u6548\u3002"},
        {L"Trades may exceed limits between checks. Cancels can fail. Limits do not close positions.", L"\u4e24\u6b21\u68c0\u67e5\u4e4b\u95f4\u53ef\u80fd\u8d85\u9650\uff0c\u64a4\u5355\u4e5f\u53ef\u80fd\u5931\u8d25\u3002\u8fbe\u5230\u4e0a\u9650\u4e0d\u4f1a\u81ea\u52a8\u5e73\u4ed3\u3002"},
        {L"No trade limits. No automatic cancellation.", L"\u672a\u8bbe\u6210\u4ea4\u4e0a\u9650\uff0c\u4e0d\u4f1a\u81ea\u52a8\u64a4\u5355\u3002"},
        {L"Fill limits OFF: no automatic cancellation.", L"\u6210\u4ea4\u4e0a\u9650\u5df2\u5173\u95ed\uff0c\u4e0d\u4f1a\u81ea\u52a8\u64a4\u5355\u3002"},
        {L"Shares and stocks must be positive whole numbers or blank.", L"\u6210\u4ea4\u80a1\u6570\u548c\u80a1\u7968\u6570\u91cf\u987b\u586b\u6b63\u6574\u6570\uff0c\u6216\u7559\u7a7a\u3002"},
        {L"Choose MOO/LOO for open or MOC/LOC for close. The matching window must be enabled.", L"\u5f00\u76d8\u9009 MOO/LOO\uff0c\u6536\u76d8\u9009 MOC/LOC\uff0c\u5e76\u542f\u7528\u76f8\u5e94\u65f6\u6bb5\u3002"},
        {L"MarketTime must be Eastern, within 5s. Entry cap excludes exits.", L"\u884c\u60c5\u65f6\u95f4\u5fc5\u987b\u662f\u7f8e\u4e1c\u65f6\u95f4\u4e14\u4e0d\u8d85\u8fc7 5 \u79d2\u3002\u8fdb\u573a\u4e0a\u9650\u4e0d\u5305\u62ec\u5e73\u4ed3\u3002"},
        {L"Exit price: CntPx and strategy cushion", L"\u5e73\u4ed3\u4ef7\uff1aCntPx \u52a0\u7b56\u7565\u7f13\u51b2"},
        {L"Exit price: Market; no limit price", L"\u5e73\u4ed3\u4ef7\uff1a\u5e02\u4ef7\uff0c\u65e0\u9650\u4ef7\u4fdd\u62a4"},
        {L"Auction types...", L"\u7ade\u4ef7\u6a21\u677f..."},
        {L"Cannot open auction templates.", L"\u65e0\u6cd5\u6253\u5f00\u7ade\u4ef7\u6a21\u677f\u3002"},
        {L"Limit DAY", L"\u9650\u4ef7 DAY"},
        {L"Limit IOC", L"\u9650\u4ef7 IOC"},
        {L"Entry method: Limit DAY",L"\u8fdb\u573a\u6302\u5355\uff1a\u9650\u4ef7 DAY"},
        {L"Entry method: Limit IOC",L"\u8fdb\u573a\u6302\u5355\uff1a\u9650\u4ef7 IOC"},
        {L"Invalid entry method for the selected window.",L"\u6302\u5355\u65b9\u5f0f\u4e0d\u9002\u7528\u4e8e\u6240\u9009\u65f6\u6bb5\u3002"},
        {L"Entry method and template pair do not match.",L"\u8fdb\u573a\u6302\u5355\u65b9\u5f0f\u4e0e\u53cc\u5411\u6a21\u677f\u4e0d\u5339\u914d\u3002"},
        {L"Check entry routes and auction types for the selected windows.",L"\u8bf7\u6838\u5bf9\u6240\u9009\u65f6\u6bb5\u7684\u8fdb\u573a\u8def\u7531\u548c\u7ade\u4ef7\u7c7b\u578b\u3002"},
        {L"Invalid auction selection. No order is armed.",L"\u7ade\u4ef7\u9009\u9879\u65e0\u6548\uff0c\u672a\u542f\u7528\u4e0b\u5355\u3002"},
        {L"PPro8 auction templates unavailable. No order is armed.",L"\u65e0\u6cd5\u8bfb\u53d6 PPro8 \u7ade\u4ef7\u6a21\u677f\uff0c\u672a\u542f\u7528\u4e0b\u5355\u3002"},
        {L"PPro8 exit and entry templates do not share the same Live profile.",L"\u5e73\u4ed3\u53ca\u8fdb\u573a\u6a21\u677f\u6765\u81ea\u4e0d\u540c\u7684\u5b9e\u76d8\u914d\u7f6e\uff0c\u672a\u542f\u7528\u4e0b\u5355\u3002"},
        {L"Checking PPro8 entry templates. No order is armed.",L"\u6b63\u5728\u6838\u5bf9 PPro8 \u8fdb\u573a\u6a21\u677f\uff0c\u672a\u542f\u7528\u4e0b\u5355\u3002"},
        {L"Use Check route to inspect the selected entry method without arming.",L"\u53ef\u7528\u201c\u68c0\u67e5\u8def\u7531\u201d\u6838\u5bf9\u6240\u9009\u8fdb\u573a\u65b9\u5f0f\uff0c\u4e0d\u4f1a\u542f\u7528\u4e0b\u5355\u3002"},
        {L"Auction selection changed. Refresh the template list and select again.",L"\u7ade\u4ef7\u6a21\u677f\u5df2\u53d8\u5316\u3002\u8bf7\u5237\u65b0\u5217\u8868\u5e76\u91cd\u65b0\u9009\u62e9\u3002"},
        {L"No matching limit pair. Check route, method and reference side.",L"\u7f3a\u5c11\u914d\u5bf9\u7684\u9650\u4ef7\u6a21\u677f\u3002\u8bf7\u68c0\u67e5\u8def\u7531\u3001\u6302\u5355\u65b9\u5f0f\u53ca\u53c2\u8003\u4ef7\u8bbe\u7f6e\u3002"},
        {L"Source: built-in PPro8 IOC preset (no key binding).",L"\u6765\u6e90\uff1aPPro8 \u5185\u7f6e IOC \u9884\u8bbe\uff08\u672a\u7ed1\u5b9a\u5feb\u6377\u952e\uff09\u3002"},
        {L"Source: saved PPro8 IOC templates.",L"\u6765\u6e90\uff1a\u5df2\u7ed1\u5b9a\u952e\u4f4d\u7684 PPro8 IOC \u6a21\u677f\u3002"},
        {L"Source: built-in PPro8 auction preset.",L"\u6765\u6e90\uff1aPPro8 \u5185\u7f6e\u7ade\u4ef7\u9884\u8bbe\u3002"},
        {L"Source: saved PPro8 auction template.",L"\u6765\u6e90\uff1a\u5df2\u7ed1\u5b9a\u952e\u4f4d\u7684 PPro8 \u7ade\u4ef7\u6a21\u677f\u3002"},
        {L"Stop ends monitoring; it does not cancel or flatten.",L"\u505c\u6b62\u4f1a\u7ed3\u675f\u76d1\u63a7\uff0c\u4e0d\u4f1a\u64a4\u5355\u6216\u5e73\u4ed3\u3002"},
        {L"Only verified terminal entry fills before cutoff can exit. Working orders may survive the cutoff.",L"\u53ea\u6709\u5728\u622a\u6b62\u524d\u5df2\u7ec8\u7ed3\u5e76\u6838\u5b9e\u6210\u4ea4\u7684\u8fdb\u573a\u5355\u624d\u80fd\u5e73\u4ed3\u3002\u622a\u6b62\u540e\u4ecd\u53ef\u80fd\u6709\u6302\u5355\u3002"},
        {L"Entry window ended. Monitoring working orders until terminal, stop or ET date change.",L"\u8fdb\u573a\u65f6\u6bb5\u5df2\u7ed3\u675f\u3002\u76d1\u63a7\u6302\u5355\u76f4\u81f3\u7ec8\u7ed3\u3001\u505c\u6b62\u6216\u7f8e\u4e1c\u65e5\u671f\u53d8\u5316\u3002"},
        {L"New orders disabled. Monitoring remaining orders for fill limits only.",L"\u5df2\u505c\u6b62\u65b0\u5355\uff0c\u4ec5\u76d1\u63a7\u4f59\u5355\u7684\u6210\u4ea4\u4e0a\u9650\u3002"},
        {L"Expected one exact Limit IOC catalog class for the selected route.",L"\u6240\u9009\u8def\u7531\u5fc5\u987b\u7cbe\u786e\u5339\u914d\u4e00\u4e2a\u9650\u4ef7 IOC \u7c7b\u522b\u3002"},
        {L"Inconsistent Limit IOC catalog metadata.",L"\u9650\u4ef7 IOC \u76ee\u5f55\u4fe1\u606f\u4e0d\u4e00\u81f4\u3002"},
        {L"A verified limit entry is required.",L"\u8fdb\u573a\u5fc5\u987b\u4f7f\u7528\u5df2\u6838\u5b9e\u7684\u9650\u4ef7\u6a21\u677f\u3002"},
        {L"Open entry",L"\u5f00\u76d8\u8fdb\u573a"},
        {L"Close entry",L"\u6536\u76d8\u8fdb\u573a"},
        {L"Max move %",L"\u504f\u79bb\u4e0a\u9650 %"},
        {L"Max move % must be above 0 and below 100 (up to eight decimals), or blank.",L"\u504f\u79bb\u4e0a\u9650\u987b\u5927\u4e8e 0 \u4e14\u5c0f\u4e8e 100\uff0c\u6700\u591a\u516b\u4f4d\u5c0f\u6570\uff0c\u4e5f\u53ef\u7559\u7a7a\u3002"},
        {L"Entry window ended. Tracking for up to 2 minutes after the window. Orders may remain open.",L"\u8fdb\u573a\u5df2\u7ed3\u675f\u3002\u4ec5\u8ddf\u8e2a\u81f3\u65f6\u6bb5\u7ed3\u675f\u540e\u4e24\u5206\u949f\uff0c\u6302\u5355\u53ef\u80fd\u4ecd\u6709\u6548\u3002"},
        {L"Tracking read unavailable. Rechecking once.",L"\u6682\u65f6\u65e0\u6cd5\u8bfb\u53d6\u6210\u4ea4\u6216\u72b6\u6001\uff0c\u5c06\u518d\u67e5\u4e00\u6b21\u3002"},
        {L"POSITION REVIEW: Tracking off. Check open orders and fills in PPro8.",L"\u6838\u5bf9\u6301\u4ed3\uff1a\u8ddf\u8e2a\u5df2\u505c\u3002\u8bf7\u6838\u5bf9 PPro8 \u6302\u5355\u53ca\u6210\u4ea4\u3002"},
        {L"Passive fills: checked outside entry windows. Each order still requires confirmation.",L"\u88ab\u52a8\u8ddf\u8e2a\uff1a\u8fdb\u573a\u65f6\u6bb5\u5916\u6838\u5bf9\u6210\u4ea4\u3002\u6bcf\u7b14\u9001\u51fa\u540e\u4ecd\u7acb\u5373\u786e\u8ba4\u5355\u53f7\u548c\u72b6\u6001\u3002"},
        {L"POSITION REVIEW: Tracking timed out. Check open orders and fills in PPro8.",L"\u6838\u5bf9\u6301\u4ed3\uff1a\u8ddf\u8e2a\u5df2\u8d85\u65f6\u3002\u8bf7\u6838\u5bf9 PPro8 \u6302\u5355\u53ca\u6210\u4ea4\u3002"},
        {L"Entry route", L"\u8fdb\u573a\u8def\u7531"},
        {L"Select an entry route for each active market before checking or arming.", L"\u8bf7\u4e3a\u6bcf\u4e2a\u6240\u9009\u5e02\u573a\u6307\u5b9a\u8fdb\u573a\u8def\u7531\uff0c\u518d\u68c0\u67e5\u6216\u542f\u7528\u3002"},
        {L"DAY may remain open. IOC cancels the unfilled balance. Check orders and positions in PPro8.", L"DAY \u53ef\u80fd\u7ee7\u7eed\u6302\u5355\uff0cIOC \u7684\u672a\u6210\u4ea4\u90e8\u5206\u4f1a\u53d6\u6d88\u3002\u8bf7\u5728 PPro8 \u4e2d\u6838\u5bf9\u59d4\u6258\u548c\u6301\u4ed3\u3002"},
        {L"Checking the selected entry route. Read only; no orders.", L"\u6b63\u5728\u68c0\u67e5\u6240\u9009\u8fdb\u573a\u8def\u7531\u3002\u53ea\u8bfb\u68c0\u67e5\uff0c\u4e0d\u4f1a\u4e0b\u5355\u3002"},
        {L"Invalid entry route for the saved market. No order is armed.", L"\u6240\u9009\u8fdb\u573a\u8def\u7531\u4e0d\u9002\u7528\u4e8e\u5df2\u4fdd\u5b58\u7684\u5e02\u573a\uff0c\u672a\u542f\u7528\u4e0b\u5355\u3002"},
        {L"Strategy changed. Check the markets and select the entry route again.", L"\u7b56\u7565\u5df2\u66f4\u6539\u3002\u8bf7\u6838\u5bf9\u5e02\u573a\u5e76\u91cd\u65b0\u9009\u62e9\u8fdb\u573a\u8def\u7531\u3002"},
        {L"Both: market until cutoff, then limit. Regular NASDAQ cutoff by 09:28 / 15:55 ET. No checks = off.", L"\u53cc\u9009\u65f6\u4f18\u5148\u5e02\u4ef7\uff0c\u622a\u6b62\u540e\u53ea\u7528\u9650\u4ef7\u3002NASDAQ \u5e38\u89c4\u65e5\u6700\u665a\u7f8e\u4e1c 09:28 / 15:55 \u5207\u6362\u3002\u4e0d\u52fe\u9009\u5373\u5173\u95ed\u3002"},
        {L"Check the markets and trading windows for your selected exits.", L"\u8bf7\u786e\u8ba4\u6240\u9009\u5e73\u4ed3\u7c7b\u578b\u5bf9\u5e94\u7684\u5e02\u573a\u53ca\u4ea4\u6613\u65f6\u6bb5\u3002"},
        {L"Check the auction types for each selected market and window.", L"\u8bf7\u6838\u5bf9\u5404\u5e02\u573a\u3001\u5404\u65f6\u6bb5\u7684\u7ade\u4ef7\u59d4\u6258\u7c7b\u578b\u3002"},
        {L"Select a DAY route for each active market before checking or arming.", L"\u8bf7\u4e3a\u6bcf\u4e2a\u6240\u9009\u5e02\u573a\u6307\u5b9a DAY \u8def\u7531\uff0c\u518d\u68c0\u67e5\u6216\u542f\u7528\u3002"},
        {L"Select NASDAQ, NYSE or AMEX in Board filters. UNKNOWN is view only.", L"\u8bf7\u5728\u884c\u60c5\u7b5b\u9009\u4e2d\u9009\u62e9 NASDAQ\u3001NYSE \u6216 AMEX\u3002\u672a\u77e5\u5e02\u573a\u4ec5\u4f9b\u67e5\u770b\u3002"},
        {L"Right-click a header", L"\u53f3\u952e\u70b9\u51fb\u5217\u6807\u9898\u7b5b\u9009"},
        {L"UNKNOWN is view only. Apply filters before connecting for AMEX. Data availability is not guaranteed.", L"\u672a\u77e5\u5e02\u573a\u4ec5\u4f9b\u67e5\u770b\u3002\u8ba2\u9605 AMEX \u524d\u8bf7\u5148\u5e94\u7528\u7b5b\u9009\uff0c\u518d\u8fde\u63a5\u884c\u60c5\u3002\u6570\u636e\u6e90\u4e0d\u4fdd\u8bc1\u63d0\u4f9b AMEX \u884c\u60c5\u3002"},
        {L"Filters applied. Reconnect to request AMEX data. Data availability is not guaranteed.", L"\u7b5b\u9009\u5df2\u5e94\u7528\u3002\u91cd\u65b0\u8fde\u63a5\u53ef\u5c1d\u8bd5\u8ba2\u9605 AMEX\uff0c\u6570\u636e\u6e90\u4e0d\u4fdd\u8bc1\u63d0\u4f9b\u884c\u60c5\u3002"},
        {L"UNKNOWN is view only. Save NASDAQ, NYSE or AMEX to arm.", L"\u672a\u77e5\u5e02\u573a\u4ec5\u4f9b\u67e5\u770b\u3002\u8bf7\u4fdd\u5b58 NASDAQ\u3001NYSE \u6216 AMEX \u540e\u518d\u542f\u7528\u3002"},
        {L"All markets share the same ranking, order limits and trade limits.", L"\u6240\u6709\u5e02\u573a\u5171\u7528\u540c\u4e00\u6392\u540d\u3001\u4e0b\u5355\u4e0a\u9650\u548c\u6210\u4ea4\u4e0a\u9650\u3002"},
        {L"One symbol per line. Include the market: .NQ, .NY or .AM.", L"\u6bcf\u884c\u4e00\u4e2a\u80a1\u7968\u4ee3\u7801\uff0c\u5e26\u6709 .NQ\u3001.NY \u6216 .AM \u5e02\u573a\u540e\u7f00\u3002"},
        {L"Automatic auction exit: Off", L"\u81ea\u52a8\u7ade\u4ef7\u5e73\u4ed3\uff1a\u5173\u95ed"},
        {L"Entry closed", L"\u8fdb\u573a\u5df2\u622a\u6b62"},
        {L"Check ET", L"\u6838\u5bf9\u7f8e\u4e1c\u65f6\u95f4"},
        {L"Open exit", L"\u5f00\u76d8\u5e73\u4ed3"},
        {L"Close exit", L"\u6536\u76d8\u5e73\u4ed3"},
        {L"Off", L"\u5173\u95ed"},
        {L"Check IMBALANCE fields and market. No usable quotes.",L"\u6682\u65e0\u53ef\u7528\u884c\u60c5\uff0c\u8bf7\u68c0\u67e5 IMBALANCE \u5b57\u6bb5\u548c\u5e02\u573a\u4ee3\u7801\u3002"},
        {L"AMEX subscription failed. Still listening for NASDAQ and NYSE.",L"AMEX \u8ba2\u9605\u5931\u8d25\u3002\u4ecd\u5728\u76d1\u542c NASDAQ \u548c NYSE\u3002"},
        {L"UDP listen only. No PProAPI settings changed. Waiting for quotes.",L"\u4ec5\u76d1\u542c UDP\uff0c\u672a\u4fee\u6539 PProAPI \u8bbe\u7f6e\u3002\u6b63\u5728\u7b49\u5f85\u884c\u60c5\u3002"},
        {L"Updates do not prove full coverage.",L"\u6536\u5230\u66f4\u65b0\u4e0d\u4ee3\u8868\u884c\u60c5\u5b8c\u6574\u3002"},
        {L"AMEX subscription failed",L"AMEX \u8ba2\u9605\u5931\u8d25"},
        {L"Reconnect for selected markets",L"\u6240\u9009\u5e02\u573a\u672a\u5168\u90e8\u8ba2\u9605\uff0c\u8bf7\u91cd\u65b0\u8fde\u63a5"},
        {L"NQ gaps (s)",L"NQ \u65e0\u66f4\u65b0\u79d2\u6570"},
        {L"ARCA excluded",L"\u5df2\u6392\u9664 ARCA"},
        {L"ARCA excluded. Waiting for primary market quotes.",L"\u5df2\u6392\u9664 ARCA\u3002\u6b63\u5728\u7b49\u5f85\u4e3b\u5e02\u573a\u884c\u60c5\u3002"},
        {L"Only view-only quotes received. Select Show all.",L"\u76ee\u524d\u53ea\u6709\u4ec5\u4f9b\u67e5\u770b\u7684\u884c\u60c5\u3002\u8bf7\u9009\u62e9\u300c\u663e\u793a\u5168\u90e8\u300d\u3002"},
        {L"View only (Show all)",L"\u4ec5\u4f9b\u67e5\u770b\uff08\u663e\u793a\u5168\u90e8\uff09"},
        {L"View-only excluded",L"\u5df2\u6392\u9664\u4ec5\u4f9b\u67e5\u770b\u7684\u884c\u60c5"},
        {L"UDP LISTEN",L"UDP \u76d1\u542c"},
        {L"ERROR: PProAPI changed or unavailable. Board stopped. Connect again.",L"\u9519\u8bef\uff1aPProAPI \u5df2\u66f4\u6362\u6216\u4e0d\u53ef\u7528\uff0c\u770b\u677f\u5df2\u505c\u6b62\u63a5\u6536\uff0c\u8bf7\u91cd\u65b0\u8fde\u63a5\u3002"},
        {L"No UDP packets yet. Check the feed output and port.",L"\u5c1a\u672a\u6536\u5230 UDP \u6570\u636e\u5305\uff0c\u8bf7\u68c0\u67e5\u884c\u60c5\u8f93\u51fa\u548c\u63a5\u6536\u7aef\u53e3\u3002"},
        {L"Check MarketTime and the PC clock. No usable quotes.",L"\u884c\u60c5\u65f6\u95f4\u5f02\u5e38\uff0c\u8bf7\u68c0\u67e5 MarketTime \u548c\u672c\u673a\u65f6\u949f\u3002"},
        {L"Check IMBALANCE fields and venue (Q/N). No usable quotes.",L"\u5c1a\u65e0\u53ef\u7528\u884c\u60c5\uff0c\u8bf7\u68c0\u67e5 IMBALANCE \u5b57\u6bb5\u548c\u5e02\u573a\u4ee3\u7801\uff08Q/N\uff09\u3002"},
        {L"No usable quotes. Check the board log for rejected updates.",L"\u6682\u65e0\u53ef\u7528\u884c\u60c5\uff0c\u8bf7\u67e5\u770b\u770b\u677f\u65e5\u5fd7\u4e2d\u7684\u62d2\u6536\u539f\u56e0\u3002"},
        {L"UDP received, but no IMBALANCE records yet.",L"\u5df2\u6536\u5230 UDP \u6570\u636e\u5305\uff0c\u5c1a\u672a\u6536\u5230 IMBALANCE \u5931\u8861\u884c\u60c5\u3002"},
        {L"UDP received, but no records yet.",L"\u5df2\u6536\u5230 UDP \u6570\u636e\u5305\uff0c\u5c1a\u65e0\u884c\u60c5\u8bb0\u5f55\u3002"},
        {L"IMBALANCE received. Check the latest quote age for each market.",L"\u5df2\u6536\u5230 IMBALANCE \u5931\u8861\u884c\u60c5\uff0c\u8bf7\u6838\u5bf9\u5404\u5e02\u573a\u6700\u65b0\u884c\u60c5\u7684\u65f6\u6548\u3002"},
        {L"UDP port in use: ", L"UDP \u7aef\u53e3\u5df2\u88ab\u5360\u7528\uff1a"},
        {L"Use this port for market data instead: ", L"\u662f\u5426\u6539\u7528\u6b64\u7aef\u53e3\u63a5\u6536\u884c\u60c5\uff1a"},
        {L"Changing the shared output can interrupt other receivers. Cancel if another strategy is running.",
         L"\u4fee\u6539\u5171\u4eab\u884c\u60c5\u8f93\u51fa\u53ef\u80fd\u4e2d\u65ad\u5176\u4ed6\u7a0b\u5e8f\u63a5\u6536\u3002\u5982\u6709\u5176\u4ed6\u7b56\u7565\u5728\u8fd0\u884c\uff0c\u8bf7\u53d6\u6d88\u3002"},
        {L"No activity yet",L"\u6682\u65e0\u8fd0\u884c\u8bb0\u5f55"},
        {L"Market board",L"\u884c\u60c5\u770b\u677f"},
        {L"Display only, not subscription status",L"\u4ec5\u4e3a\u770b\u677f\u8bbe\u7f6e\uff0c\u4e0d\u4ee3\u8868\u884c\u60c5\u8ba2\u9605\u72b6\u6001"},
        {L"Symbol filters",L"\u4ee3\u7801\u7b5b\u9009\u6761\u4ef6\u6570"},
        {L"Board filters",L"\u884c\u60c5\u7b5b\u9009"},
        {L"Preset catalog",L"\u5168\u5e02\u573a\u9884\u8bbe\u76ee\u5f55"},
        {L"Cannot open preset catalog. Check the matching offline viewer.",L"\u65e0\u6cd5\u6253\u5f00\u9884\u8bbe\u76ee\u5f55\u3002\u8bf7\u68c0\u67e5\u540c\u7248\u672c\u7684\u79bb\u7ebf\u67e5\u770b\u5668\u3002"},
        {L"Filters",L"\u7b5b\u9009"},
        {L"Preset",L"\u65b9\u6848"},
        {L"Range",L"\u6570\u503c\u8303\u56f4"},
        {L"View only",L"\u4ec5\u4f9b\u67e5\u770b"},
        {L"Clear criteria",L"\u6e05\u9664\u7b5b\u9009\u6761\u4ef6"},
        {L"Ranking selects the Top N. Header clicks only sort displayed rows.",L"\u65b9\u6848\u6392\u540d\u51b3\u5b9a\u524d N \u540d\u3002\u5de6\u952e\u70b9\u51fb\u8868\u5934\u53ea\u6539\u53d8\u663e\u793a\u987a\u5e8f\u3002"},
        {L"Apply updates the board. Save settings also saves this preset and entry settings for the next run.",L"\u5e94\u7528\u53ea\u66f4\u65b0\u770b\u677f\u3002\u4fdd\u5b58\u8bbe\u7f6e\u4f1a\u540c\u65f6\u4fdd\u5b58\u65b9\u6848\u548c\u8fdb\u573a\u53c2\u6570\uff0c\u4f9b\u4e0b\u6b21\u8fd0\u884c\u4f7f\u7528\u3002"},
        {L"Apply before connecting for AMEX. Board changes do not update a running strategy.",L"\u8ba2\u9605 AMEX \u524d\u8bf7\u5148\u5e94\u7528\u7b5b\u9009\u3002\u770b\u677f\u6539\u52a8\u4e0d\u4f1a\u6539\u53d8\u8fd0\u884c\u4e2d\u7684\u7b56\u7565\u3002"},
        {L"Select a ranking field and direction.",L"\u8bf7\u9009\u62e9\u6392\u540d\u5b57\u6bb5\u548c\u987a\u5e8f\u3002"},
        {L"Select a side.",L"\u8bf7\u9009\u62e9\u65b9\u5411\u3002"},
        {L"Top N must be between 1 and 100000",L"\u524d N \u540d\u5fc5\u987b\u5728 1 \u81f3 100000 \u4e4b\u95f4\u3002"},
        {L"Invalid symbol filter",L"\u4ee3\u7801\u7b5b\u9009\u6761\u4ef6\u65e0\u6548\u3002"},
        {L"Imbalance (shares)", L"\u5931\u8861\u91cf\uff08\u80a1\uff09"},
        {L"Refresh data", L"\u5237\u65b0\u6570\u636e"},
        {L"Show all", L"\u663e\u793a\u5168\u90e8"},
        {L"Use filters", L"\u6062\u590d\u7b5b\u9009"},
        {L"All held quotes", L"\u5168\u90e8\u5df2\u63a5\u6536\u884c\u60c5"},
        {L"No UDP updates", L"UDP \u65e0\u66f4\u65b0"},
        {L"Recalculated", L"\u5df2\u91cd\u65b0\u8ba1\u7b97"},
        {L"Reload failed", L"\u91cd\u8bfb\u5931\u8d25"},
        {L"File reloaded", L"\u5df2\u91cd\u8bfb\u6587\u4ef6"},
        {L"Feed stopped", L"\u884c\u60c5\u5df2\u505c\u6b62"},
        {L"No fresh data", L"\u65e0\u6700\u65b0\u884c\u60c5"},
        {L"No matches", L"\u65e0\u5339\u914d\u7ed3\u679c"},
        {L"Price gap", L"\u4ef7\u5dee"},
        {L"Imbalance / paired", L"\u5931\u8861\u91cf / \u914d\u5bf9\u91cf"},
        {L"Imbalance shares", L"\u5931\u8861\u80a1\u6570"},
        {L"Auction price", L"\u7ade\u4ef7\u4ef7"},
        {L"Continuous price", L"\u8fde\u7eed\u4ef7"},
        {L"Paired shares", L"\u914d\u5bf9\u80a1\u6570"},
        {L"No feed", L"\u672a\u8fde\u63a5\u884c\u60c5"},
        {L"Waiting for UDP", L"\u7b49\u5f85 UDP \u6570\u636e\u5305"},
        {L"Waiting for quotes", L"\u7b49\u5f85\u6709\u6548\u884c\u60c5"},
        {L"Recent quotes", L"\u8fd1 5 \u79d2\u6709\u884c\u60c5"},
        {L"Recent", L"\u8fd1 5 \u79d2"},
        {L"Fresh Top", L"\u6700\u65b0 Top"},
        {L"Partial feed", L"\u90e8\u5206\u5e02\u573a\u6709\u66f4\u65b0"},
        {L"Stale feed", L"\u884c\u60c5\u5df2\u8fc7\u671f"},
        {L"UNKNOWN only", L"\u4ec5\u663e\u793a\u672a\u77e5\u5e02\u573a"},
        {L"missing", L"\u6682\u65e0"},
        {L"stale", L"\u8fc7\u671f"},
        {L"Data warning", L"\u884c\u60c5\u8fc7\u671f\u6216\u5f02\u5e38"},
        {L"Filters match", L"\u7b5b\u9009\u4e00\u81f4"},
        {L"Board changed / Live unchanged", L"\u770b\u677f\u5df2\u6539\uff0c\u5b9e\u76d8\u6cbf\u7528\u539f\u8bbe\u5b9a"},
        {L"Min", L"\u4e0b\u9650"},
        {L"Max", L"\u4e0a\u9650"},
        {L"Expand table", L"\u5c55\u5f00\u884c\u60c5\u8868"},
        {L"Show summary", L"\u663e\u793a\u6982\u89c8"},
        {L"Data source", L"\u6570\u636e\u6e90"},
        {L"Trading", L"\u4ea4\u6613"},
        {L"Market results", L"\u884c\u60c5\u5217\u8868"},
        {L"Filter & ranking", L"\u7b5b\u9009\u4e0e\u6392\u540d"},
        {L"Strategy", L"\u7b56\u7565"},
        {L"Visible mix", L"\u5f53\u524d\u5217\u8868\u5206\u5e03"},
        {L"Offline safety", L"\u79bb\u7ebf\u5b89\u5168"},
        {L"Scratch simulation", L"\u4e34\u65f6\u6a21\u62df\u59d4\u6258"},
        {L"Paper ledger   /   Demo only", L"\u6a21\u62df\u8d26\u672c   /   \u4ec5\u6f14\u793a"},
        {L"LIVE MODE", L"\u5b9e\u76d8\u6a21\u5f0f"},
        {L"Buy", L"\u4e70\u65b9"},
        {L"Neutral", L"\u4e2d\u6027"},
        {L"By visible symbol count", L"\u6309\u5f53\u524d\u5217\u8868\u7684\u80a1\u7968\u6570\u91cf"},
        {L"Waiting for rows", L"\u7b49\u5f85\u884c\u60c5"},
        {L"Feed offline", L"\u884c\u60c5\u672a\u8fde\u63a5"},
        {L"Switch preset", L"\u5207\u6362\u65b9\u6848"},
        {L"Open and close attempt limits are shared across presets.", L"\u6240\u6709\u65b9\u6848\u5171\u7528\u5f00\u76d8\u548c\u6536\u76d8\u59d4\u6258\u5c1d\u8bd5\u4e0a\u9650\u3002"},
        {L"Filters and order settings loaded.", L"\u5df2\u8f7d\u5165\u7b5b\u9009\u6761\u4ef6\u548c\u59d4\u6258\u8bbe\u7f6e\u3002"},
        {L"Filters and order settings saved for the next run.", L"\u5df2\u4fdd\u5b58\u7b5b\u9009\u6761\u4ef6\u548c\u59d4\u6258\u8bbe\u7f6e\uff0c\u4f9b\u4e0b\u6b21\u8fd0\u884c\u4f7f\u7528\u3002"},
        {L"Filters applied. Save settings to use them in your next live run.", L"\u5df2\u5e94\u7528\u7b5b\u9009\u3002\u8bf7\u4fdd\u5b58\u8bbe\u7f6e\uff0c\u4f9b\u4e0b\u4e00\u6b21\u5b9e\u76d8\u8fd0\u884c\u4f7f\u7528\u3002"},
        {L"Switch preview preset", L"\u5207\u6362\u9884\u89c8\u65b9\u6848"},
        {L"Simulation caps remain shared across presets.", L"\u6240\u6709\u65b9\u6848\u5171\u7528\u6a21\u62df\u4e0a\u9650\u3002"},
        {L"ERROR: cannot restore preset list.", L"\u9519\u8bef\uff1a\u65e0\u6cd5\u6062\u590d\u65b9\u6848\u5217\u8868\u3002"},
        {L"Live strategy", L"\u5b9e\u76d8\u7b56\u7565"},
        {L"Live strategy: stopping", L"\u5b9e\u76d8\u7b56\u7565\uff1a\u6b63\u5728\u505c\u6b62"},
        {L"Live strategy: armed", L"\u5b9e\u76d8\u7b56\u7565\uff1a\u5df2\u542f\u7528"},
        {L"Live strategy: starting", L"\u5b9e\u76d8\u7b56\u7565\uff1a\u6b63\u5728\u542f\u52a8"},
        {L"Live strategy controls the feed. Use Stop new orders to stop the run.", L"\u5b9e\u76d8\u7b56\u7565\u6b63\u5728\u4f7f\u7528\u884c\u60c5\u6e90\u3002\u8bf7\u6309\u201c\u505c\u6b62\u65b0\u5355\u201d\u505c\u6b62\u8fd0\u884c\u3002"},
        {L"Live strategy stopped. Check PPro8 orders, fills and positions.", L"\u5b9e\u76d8\u7b56\u7565\u5df2\u505c\u6b62\u3002\u8bf7\u68c0\u67e5 PPro8 \u59d4\u6258\u3001\u6210\u4ea4\u548c\u6301\u4ed3\u3002"},
        {L"Live strategy controls the feed. Use Stop new orders.", L"\u5b9e\u76d8\u7b56\u7565\u6b63\u5728\u4f7f\u7528\u884c\u60c5\u6e90\u3002\u8bf7\u6309\u201c\u505c\u6b62\u65b0\u5355\u201d\u3002"},
        {L"Preset changed.", L"\u5df2\u5207\u6362\u65b9\u6848\u3002"},
        {L"ERROR: maximum of 64 presets reached.", L"\u9519\u8bef\uff1a\u6700\u591a\u53ef\u6dfb\u52a0 64 \u4e2a\u65b9\u6848\u3002"},
        {L"ERROR: cannot add preset.", L"\u9519\u8bef\uff1a\u65e0\u6cd5\u6dfb\u52a0\u65b9\u6848\u3002"},
        {L"New preset selected.", L"\u5df2\u9009\u4e2d\u65b0\u65b9\u6848\u3002"},
        {L"New preset", L"\u65b0\u589e\u65b9\u6848"},
        {L"LINKED PRESET", L"\u5173\u8054\u65b9\u6848"},
        {L"Selection rules", L"\u7b5b\u9009\u6761\u4ef6\u4e0e\u6392\u5e8f"},
        {L"Back to filters", L"\u8fd4\u56de\u7b5b\u9009\u4e0e\u6392\u540d"},
        {L"Each preset includes filters, ranking, entry shares and price cushions. Edit order settings in Live strategy.", L"\u6bcf\u4e2a\u65b9\u6848\u90fd\u5305\u542b\u7b5b\u9009\u6761\u4ef6\u3001\u6392\u540d\u3001\u8fdb\u573a\u80a1\u6570\u548c\u4ef7\u683c\u7f13\u51b2\u3002\u8bf7\u5728\u201c\u5b9e\u76d8\u7b56\u7565\u201d\u4e2d\u7f16\u8f91\u59d4\u6258\u8bbe\u7f6e\u3002"},
        {L"Save changes before arming. Attempt caps are shared across presets.", L"\u542f\u7528\u524d\u8bf7\u4fdd\u5b58\u4fee\u6539\u3002\u6240\u6709\u65b9\u6848\u5171\u7528\u5f00\u76d8\u548c\u6536\u76d8\u59d4\u6258\u5c1d\u8bd5\u4e0a\u9650\u3002"},
        {L"Import...", L"\u5bfc\u5165\u7b56\u7565..."},
        {L"Merge list...", L"\u5408\u5e76\u540d\u5355..."},
        {L"CHECK SAVED SETTINGS", L"\u8bf7\u6838\u5bf9\u5df2\u4fdd\u5b58\u7684\u8bbe\u7f6e"},
        {L"Import strategy", L"\u5bfc\u5165\u7b56\u7565"},
        {L"Merge list", L"\u5408\u5e76\u9ed1\u540d\u5355"},
        {L"Add symbols from this file to the existing blacklist?", L"\u5c06\u6587\u4ef6\u4e2d\u7684\u80a1\u7968\u4ee3\u7801\u52a0\u5165\u73b0\u6709\u9ed1\u540d\u5355\u5417\uff1f"},
        {L"Replace main strategies and unsaved edits? Saved settings are backed up. Blacklist and exit templates stay separate.", L"\u8981\u66ff\u6362\u4e3b\u7b56\u7565\u5e76\u653e\u5f03\u672a\u4fdd\u5b58\u7684\u4fee\u6539\u5417\uff1f\u7a0b\u5e8f\u4f1a\u5148\u5907\u4efd\u5df2\u4fdd\u5b58\u7684\u8bbe\u7f6e\u3002\u9ed1\u540d\u5355\u548c\u5e73\u4ed3\u6a21\u677f\u4e0d\u53d7\u5f71\u54cd\u3002"},
        {L"Reconcile open orders, fills and positions in PPro8 now. Close again after review.", L"\u8bf7\u7acb\u5373\u5728 PPro8 \u6838\u5bf9\u6302\u5355\u3001\u6210\u4ea4\u548c\u6301\u4ed3\uff0c\u6838\u5bf9\u540e\u518d\u5173\u95ed\u7a97\u53e3\u3002"},
        {L"Symbol blacklist (*.txt)", L"\u80a1\u7968\u9ed1\u540d\u5355 (*.txt)"},
        {L"Blacklist merged.", L"\u5df2\u5408\u5e76\u9ed1\u540d\u5355\u3002"},
        {L"Cannot merge blacklist.", L"\u65e0\u6cd5\u5408\u5e76\u9ed1\u540d\u5355\u3002"},
        {L"Strategy imported. Check the settings before enabling live orders.", L"\u5df2\u5bfc\u5165\u7b56\u7565\uff0c\u8bf7\u5728\u542f\u7528\u5b9e\u76d8\u524d\u68c0\u67e5\u8bbe\u7f6e\u3002"},
        {L"Import failed. Cannot back up existing settings.", L"\u5bfc\u5165\u5931\u8d25\u3002\u65e0\u6cd5\u5907\u4efd\u73b0\u6709\u8bbe\u7f6e\u3002"},
        {L"Save or import a strategy first.", L"\u8bf7\u5148\u4fdd\u5b58\u6216\u5bfc\u5165\u7b56\u7565\u3002"},
        {L"Select at least one market.", L"\u8bf7\u81f3\u5c11\u52fe\u9009\u4e00\u4e2a\u5e02\u573a\u3002"},
        {L"ERROR: Select at least one market. Previous filters retained.", L"\u9519\u8bef\uff1a\u8bf7\u81f3\u5c11\u52fe\u9009\u4e00\u4e2a\u5e02\u573a\u3002\u5df2\u4fdd\u7559\u539f\u7b5b\u9009\u6761\u4ef6\u3002"},
        {L"ERROR: settings not saved: Select at least one market.", L"\u8bbe\u7f6e\u672a\u4fdd\u5b58\uff1a\u8bf7\u81f3\u5c11\u52fe\u9009\u4e00\u4e2a\u5e02\u573a\u3002"},
        {L"Cannot save strategy: Select at least one market.", L"\u65e0\u6cd5\u4fdd\u5b58\u7b56\u7565\uff1a\u8bf7\u81f3\u5c11\u52fe\u9009\u4e00\u4e2a\u5e02\u573a\u3002"},
        {L"Automatic UDP setup changes the PProAPI IMBALANCE output for selected markets.", L"\u81ea\u52a8\u914d\u7f6e UDP \u4f1a\u66f4\u6539\u6240\u9009\u5e02\u573a\u7684 PProAPI \u5931\u8861\u884c\u60c5\u8f93\u51fa\u3002"},
        {L"Save NASDAQ, NYSE or both without UNKNOWN before arming.", L"\u8bf7\u52fe\u9009 NASDAQ\u3001NYSE \u6216\u4e24\u8005\u5e76\u4fdd\u5b58\u7b56\u7565\u3002\u52fe\u9009\u201c\u672a\u77e5\u201d\u65f6\u65e0\u6cd5\u542f\u7528\u5b9e\u76d8\u3002"},
        {L"Template market: NASDAQ+NYSE", L"\u6a21\u677f\u5e02\u573a\uff1aNASDAQ+NYSE"},
        {L"Check saved templates for NASDAQ.", L"\u8bf7\u68c0\u67e5 NASDAQ \u5df2\u4fdd\u5b58\u7684\u6a21\u677f\u3002"},
        {L"Check saved templates for NYSE.", L"\u8bf7\u68c0\u67e5 NYSE \u5df2\u4fdd\u5b58\u7684\u6a21\u677f\u3002"},
        {L"Strategy changed. Check the markets and select the DAY route again.", L"\u7b56\u7565\u5df2\u66f4\u6539\u3002\u8bf7\u6838\u5bf9\u5e02\u573a\u5e76\u91cd\u65b0\u9009\u62e9 DAY \u8def\u7531\u3002"},
        {L"Exit reserve must be 5 to 3600 whole seconds.", L"\u5e73\u4ed3\u9884\u7559\u65f6\u95f4\u5fc5\u987b\u662f 5 \u5230 3600 \u4e4b\u95f4\u7684\u6574\u6570\u79d2\u3002"},
        {L"Total gross USD", L"\u8fdb\u573a\u603b\u989d\u4e0a\u9650\uff08\u7f8e\u5143\uff09"},
        {L"Max entry USD (optional)", L"\u6bcf\u80a1\u8fdb\u573a\u4e0a\u9650\uff08\u53ef\u9009\uff09"},
        {L"Exit reserve (s)", L"\u5e73\u4ed3\u9884\u7559\uff08\u79d2\uff09"},
        {L"Exit Imbalance Next?", L"\u786e\u5b9a\u9000\u51fa Imbalance Next\uff1f"},
        {L"Stop the live strategy and exit?", L"\u505c\u6b62\u5b9e\u76d8\u7b56\u7565\u5e76\u9000\u51fa\uff1f"},
        {L"Exit after the live strategy stops?", L"\u5b9e\u76d8\u7b56\u7565\u505c\u6b62\u540e\u9000\u51fa\uff1f"},
        {L"Exit with an active alert?", L"\u4ecd\u6709\u4ea4\u6613\u8b66\u62a5\uff0c\u786e\u5b9a\u9000\u51fa\uff1f"},
        {L"Check orders, fills and positions in PPro8.", L"\u8bf7\u5728 PPro8 \u67e5\u770b\u59d4\u6258\u3001\u6210\u4ea4\u548c\u6301\u4ed3\u3002"},
        {L"Unsaved changes will be lost.", L"\u9000\u51fa\u540e\uff0c\u672a\u4fdd\u5b58\u7684\u66f4\u6539\u5c06\u4f1a\u4e22\u5931\u3002"},
        {L"Minimize to keep Imbalance Next running.", L"\u5982\u679c\u60f3\u8ba9\u7a0b\u5e8f\u7ee7\u7eed\u8fd0\u884c\uff0c\u8bf7\u9009\u62e9\u6700\u5c0f\u5316\u3002"},
        {L"The strategy can still send live orders while you decide or when the app is minimized.", L"\u786e\u8ba4\u671f\u95f4\u6216\u7a97\u53e3\u6700\u5c0f\u5316\u540e\uff0c\u7b56\u7565\u4ecd\u53ef\u80fd\u53d1\u9001\u771f\u5b9e\u59d4\u6258\u3002"},
        {L"Exiting stops monitoring and new orders, including exits.", L"\u9000\u51fa\u5c06\u505c\u6b62\u76d1\u63a7\uff0c\u4e0d\u518d\u53d1\u9001\u65b0\u5355\uff0c\u5305\u62ec\u5c1a\u672a\u53d1\u51fa\u7684\u5e73\u4ed3\u5355\u3002"},
        {L"Exiting does not cancel orders or close positions.", L"\u9000\u51fa\u4e0d\u4f1a\u64a4\u5355\u6216\u5e73\u4ed3\u3002"},
        {L"Orders already sent may still fill.", L"\u5df2\u53d1\u51fa\u7684\u59d4\u6258\u4ecd\u53ef\u80fd\u6210\u4ea4\u3002"},
        {L"Cancel keeps this window open. It won't restart the strategy.", L"\u9009\u62e9\u53d6\u6d88\u53ea\u4f1a\u4fdd\u7559\u7a97\u53e3\uff0c\u4e0d\u4f1a\u91cd\u65b0\u542f\u52a8\u7b56\u7565\u3002"},
        {L"Not armed", L"\u672a\u542f\u7528\u5b9e\u76d8"},
        {L"Stopping strategy", L"\u6b63\u5728\u505c\u6b62\u7b56\u7565"},
        {L"Review required", L"\u9700\u8981\u6838\u5bf9"},
        {L"Checking route", L"\u6b63\u5728\u68c0\u67e5\u8def\u7531"},
        {L"Strategy stopped", L"\u7b56\u7565\u5df2\u505c\u6b62"},
        {L"Stop and exit", L"\u505c\u6b62\u5e76\u9000\u51fa"},
        {L"Exit", L"\u9000\u51fa"},
        {L"Minimize", L"\u6700\u5c0f\u5316"},
        {L"Exiting - waiting for background tasks", L"\u6b63\u5728\u9000\u51fa\uff0c\u7b49\u5f85\u540e\u53f0\u4efb\u52a1\u7ed3\u675f"},
        {L"Live strategy: checking route", L"\u5b9e\u76d8\u7b56\u7565\uff1a\u6b63\u5728\u68c0\u67e5\u8def\u7531"},
        {L"CHECK POSITION NOW", L"\u7acb\u5373\u6838\u5bf9\u6301\u4ed3"},
        {L"Position review required", L"\u9700\u8981\u6838\u5bf9\u6301\u4ed3"},
        {L"Switch strategy", L"\u5207\u6362\u7b56\u7565"},
        {L"Open and close attempt limits are shared across strategies.", L"\u6240\u6709\u7b56\u7565\u5171\u4eab\u5f00\u76d8\u548c\u6536\u76d8\u7684\u59d4\u6258\u5c1d\u8bd5\u4e0a\u9650\u3002"},
        {L"Strategy and order settings loaded.", L"\u5df2\u8f7d\u5165\u7b56\u7565\u4e0e\u59d4\u6258\u8bbe\u7f6e\u3002"},
        {L"Strategy and order settings saved for the next run.", L"\u5df2\u4fdd\u5b58\u7b56\u7565\u4e0e\u59d4\u6258\u8bbe\u7f6e\uff0c\u5c06\u7528\u4e8e\u4e0b\u4e00\u6b21\u8fd0\u884c\u3002"},
        {L"Filters applied. Save settings for the next auto live run.", L"\u5df2\u5e94\u7528\u7b5b\u9009\u3002\u8bf7\u4fdd\u5b58\u8bbe\u7f6e\uff0c\u4e0b\u6b21\u542f\u7528\u5b9e\u76d8\u65f6\u624d\u4f1a\u4f7f\u7528\u3002"},
        {L"Waiting for live market data.", L"\u6b63\u5728\u7b49\u5f85\u5b9e\u65f6\u884c\u60c5\u3002"},
        {L"ORDER SETTINGS", L"\u5b9e\u76d8\u59d4\u6258\u8bbe\u7f6e"},
        {L"Cushion %", L"\u7f13\u51b2 %"},
        {L"Cushion $", L"\u7f13\u51b2 $"},
        {L"Save settings before arming. Auto live reads PPro8 templates automatically.", L"\u542f\u7528\u524d\u8bf7\u4fdd\u5b58\u8bbe\u7f6e\u3002\u81ea\u52a8\u5b9e\u76d8\u533a\u4f1a\u81ea\u52a8\u8bfb\u53d6 PPro8 \u6a21\u677f\u3002"},
        {L"Connect to PProAPI or listen on the configured UDP port.", L"\u8bf7\u8fde\u63a5 PProAPI \u6216\u76d1\u542c\u5df2\u914d\u7f6e\u7684 UDP \u7aef\u53e3\u3002"},
        {L"Strategy changed.", L"\u5df2\u5207\u6362\u7b56\u7565\u3002"},
        {L"New strategy selected.", L"\u5df2\u9009\u4e2d\u65b0\u7b56\u7565\u3002"},
        {L"ERROR: maximum of 64 strategies reached.", L"\u9519\u8bef\uff1a\u6700\u591a\u53ef\u6dfb\u52a0 64 \u4e2a\u7b56\u7565\u3002"},
        {L"Listening on loopback UDP only. No API request sent.", L"\u6b63\u5728\u76d1\u542c\u672c\u673a UDP\uff0c\u672a\u53d1\u9001 API \u8bf7\u6c42\u3002"},
        {L"The feed and market coverage are unverified. Connecting does not send orders.", L"\u884c\u60c5\u6570\u636e\u548c\u5e02\u573a\u8986\u76d6\u672a\u7ecf\u9a8c\u8bc1\u3002\u8fde\u63a5\u884c\u60c5\u4e0d\u4f1a\u53d1\u9001\u59d4\u6258\u3002"},
        {L"Connect market data", L"\u8fde\u63a5\u5b9e\u65f6\u884c\u60c5"},
        {L"Connecting to PProAPI market data.", L"\u6b63\u5728\u8fde\u63a5 PProAPI \u5b9e\u65f6\u884c\u60c5\u3002"},
        {L"API setup returned HTTP 2xx. Waiting for UDP quotes.", L"API \u8bbe\u7f6e\u8fd4\u56de HTTP 2xx\uff0c\u6b63\u5728\u7b49\u5f85 UDP \u884c\u60c5\u3002"},
        {L"UDP listener stopped. PProAPI settings were not changed. Rows may be stale.", L"\u5df2\u505c\u6b62 UDP \u76d1\u542c\uff0c\u672a\u4fee\u6539 PProAPI \u8bbe\u7f6e\u3002\u8868\u4e2d\u884c\u60c5\u53ef\u80fd\u5df2\u8fc7\u65f6\u3002"},
        {L"Feed stopped locally; PProAPI output is not restored. Rows may be stale.", L"\u5df2\u505c\u6b62\u672c\u673a\u63a5\u6536\uff0c\u4e0d\u4f1a\u6062\u590d PProAPI \u8f93\u51fa\u3002\u8868\u4e2d\u884c\u60c5\u53ef\u80fd\u5df2\u8fc7\u65f6\u3002"},
        {L"DATA SOURCE", L"\u6570\u636e\u6765\u6e90"},
        {L"Demo data", L"\u6f14\u793a\u6570\u636e"},
        {L"Open feed file", L"\u6253\u5f00\u884c\u60c5\u6587\u4ef6"},
        {L"Listen UDP only", L"\u4ec5\u76d1\u542c UDP"},
        {L"Connect PProAPI", L"\u8fde\u63a5 PProAPI"},
        {L"Stop feed", L"\u505c\u6b62\u63a5\u6536"},
        {L"API port", L"API \u7aef\u53e3"},
        {L"UDP port", L"UDP \u7aef\u53e3"},
        {L"Ledger", L"\u6a21\u62df\u8d26\u672c"},
        {L"No data. Live orders are disabled.", L"\u65e0\u884c\u60c5\u3002\u5c1a\u672a\u542f\u7528\u5b9e\u76d8\u4e0b\u5355\u3002"},
        {L"STRATEGY", L"\u7b56\u7565"},
        {L"New strategy", L"\u65b0\u5efa\u7b56\u7565"},
        {L"Save settings", L"\u4fdd\u5b58\u8bbe\u7f6e"},
        {L"SCRATCH SIMULATION", L"\u4e34\u65f6\u6a21\u62df\u59d4\u6258"},
        {L"Shares", L"\u80a1\u6570"},
        {L"Open cap", L"\u5f00\u76d8\u4e0a\u9650"},
        {L"Close cap", L"\u6536\u76d8\u4e0a\u9650"},
        {L"Pct", L"\u767e\u5206\u6bd4"},
        {L"Abs", L"\u7edd\u5bf9\u503c"},
        {L"Order type", L"\u59d4\u6258\u7c7b\u578b"},
        {L"Scratch open", L"\u6a21\u62df\u5f00\u76d8"},
        {L"Scratch close", L"\u6a21\u62df\u6536\u76d8"},
        {L"Flatten open", L"\u5f00\u76d8\u6a21\u62df\u5e73\u4ed3"},
        {L"Flatten close", L"\u6536\u76d8\u6a21\u62df\u5e73\u4ed3"},
        {L"Reset simulation", L"\u91cd\u7f6e\u6a21\u62df"},
        {L"FILTER & RANKING", L"\u7b5b\u9009\u4e0e\u6392\u540d"},
        {L"Symbol contains", L"\u4ee3\u7801\u5305\u542b"},
        {L"Side", L"\u65b9\u5411"},
        {L"Market", L"\u5e02\u573a"},
        {L"Preset ranking", L"\u65b9\u6848\u6392\u540d"},
        {L"Click a board column to sort: descending, ascending, then reset. This only reorders the displayed rows.",
         L"\u70b9\u51fb\u884c\u60c5\u770b\u677f\u8868\u5934\uff1a\u964d\u5e8f\u3001\u5347\u5e8f\u3001\u6062\u590d\u9ed8\u8ba4\u3002\u4ec5\u6539\u53d8\u663e\u793a\u987a\u5e8f\uff0c\u4e0d\u6539\u53d8\u65b9\u6848\u6392\u540d\u3002"},
        {L"Top N", L"\u524d N \u540d"},
        {L"Any", L"\u4e0d\u9650"},
        {L"B", L"B \u4e70\u65b9"},
        {L"S", L"S \u5356\u65b9"},
        {L"N", L"N \u65e0\u5931\u8861"},
        {L"UNKNOWN", L"\u672a\u77e5"},
        {L"Symbol", L"\u80a1\u7968\u4ee3\u7801"},
        {L"Sym", L"\u4ee3\u7801"},
        {L"Size", L"\u5931\u8861\u91cf"},
        {L"AucPx", L"\u7ade\u4ef7\u4ef7"},
        {L"CntPx", L"\u8fde\u7eed\u4ef7"},
        {L"PV", L"\u914d\u5bf9\u91cf"},
        {L"Age", L"\u65f6\u957f"},
        {L"Count", L"\u6570\u91cf"},
        {L"Feed telemetry", L"\u884c\u60c5\u76d1\u63a7"},
        {L"No active feed metrics", L"\u6682\u65e0\u81ea\u52a8\u884c\u60c5\u6307\u6807"},
        {L"Data state", L"\u6570\u636e\u72b6\u6001"},
        {L"Blacklisted",L"\u9ed1\u540d\u5355"},{L"Filtered",L"\u672a\u901a\u8fc7\u7b5b\u9009"},
        {L"Pre-window",L"\u65f6\u6bb5\u524d"},{L"Outside Top N",L"\u6392\u540d\u4ee5\u5916"},
        {L"No direction",L"\u65e0\u65b9\u5411"},{L"Invalid limit",L"\u9650\u4ef7\u65e0\u6548"},
        {L"Price cap",L"\u8d85\u8fc7\u4ef7\u683c\u4e0a\u9650"},{L"Exit price",L"\u51fa\u573a\u4ef7\u65e0\u6548"},
        {L"Invalid symbol",L"\u4ee3\u7801\u65e0\u6548"},
        {L"Shortlisted",L"\u521d\u7b5b\u901a\u8fc7"},{L"Net change",L"\u51c0\u5931\u8861\u53d8\u5316"},
        {L"Ascending", L"\u5347\u5e8f"},
        {L"Descending", L"\u964d\u5e8f"},
        {L"Apply filters", L"\u5e94\u7528\u7b5b\u9009"},
        {L"to", L"\u81f3"},
        {L"Unknown markets excluded by default  /  Empty bounds are ignored  /  Q/N mapping unverified", L"\u9ed8\u8ba4\u6392\u9664\u672a\u77e5\u5e02\u573a  /  \u5ffd\u7565\u7a7a\u767d\u533a\u95f4  /  Q/N \u6620\u5c04\u672a\u7ecf\u9a8c\u8bc1"},
        {L"MARKET RESULTS", L"\u884c\u60c5\u7ed3\u679c"},
        {L"Detecting local PProAPI...", L"\u6b63\u5728\u68c0\u6d4b\u672c\u673a PProAPI..."},
        {L"Auto live", L"\u81ea\u52a8\u5b9e\u76d8"},
        {L"Auto live: starting", L"\u5b9e\u76d8\uff1a\u6b63\u5728\u542f\u52a8"},
        {L"Auto live: armed", L"\u5b9e\u76d8\uff1a\u5df2\u542f\u7528"},
        {L"Auto live: stopping", L"\u5b9e\u76d8\uff1a\u6b63\u5728\u505c\u6b62"},
        {L"No data", L"\u65e0\u884c\u60c5"},
        {L"No rows to display", L"\u6682\u65e0\u7ed3\u679c"},
        {L"No rows match the current filters.", L"\u5f53\u524d\u7b5b\u9009\u6761\u4ef6\u65e0\u5339\u914d\u884c\u60c5\u3002"},
        {L"Waiting for valid imbalance updates.", L"\u6b63\u5728\u7b49\u5f85\u6709\u6548\u5931\u8861\u884c\u60c5\u3002"},
        {L"NQ (listing)", L"NQ (\u4e0a\u5e02)"},
        {L"NY (listing)", L"NY (\u4e0a\u5e02)"},
        {L"Load Demo data or open a feed file to begin.", L"\u8bf7\u8f7d\u5165\u6f14\u793a\u6570\u636e\u6216\u6253\u5f00\u884c\u60c5\u6587\u4ef6\u3002"},
        {L"DURABLE PAPER LEDGER - DEMO ONLY", L"\u6301\u4e45\u5316\u6a21\u62df\u8d26\u672c\uff08\u4ec5\u6f14\u793a\uff09"},
        {L"Saved attempts, shared caps and restart review. Uses left-panel settings. No live orders.", L"\u8bb0\u5f55\u59d4\u6258\u5c1d\u8bd5\u3001\u5171\u4eab\u4e0a\u9650\u548c\u91cd\u542f\u590d\u6838\u3002\u4f7f\u7528\u5de6\u4fa7\u8bbe\u7f6e\uff0c\u4e0d\u53d1\u9001\u5b9e\u76d8\u59d4\u6258\u3002"},
        {L"Paper open", L"\u6a21\u62df\u8d26\u672c\u5f00\u76d8"},
        {L"Paper close", L"\u6a21\u62df\u8d26\u672c\u6536\u76d8"},
        {L"Review history", L"\u590d\u6838\u5386\u53f2"},
        {L"Inject unknown", L"\u6a21\u62df\u7ed3\u679c\u672a\u77e5"},
        {L"Resolve as rejected", L"\u6807\u8bb0\u4e3a\u5df2\u62d2\u7edd"},
        {L"OFFLINE SAFETY", L"\u79bb\u7ebf\u6a21\u62df\u987b\u77e5"},
        {L"Local Demo only. No live orders.", L"\u4ec5\u9650\u672c\u673a\u6f14\u793a\uff0c\u4e0d\u53d1\u9001\u5b9e\u76d8\u59d4\u6258\u3002"},
        {L"UNKNOWN blocks paper runs.", L"\u5b58\u5728\u672a\u77e5\u7ed3\u679c\u65f6\u6682\u505c\u6a21\u62df\u8d26\u672c\u3002"},
        {L"Use free OPEN capacity to inject it.", L"\u53ef\u7528\u5269\u4f59\u5f00\u76d8\u989d\u5ea6\u6a21\u62df\u672a\u77e5\u7ed3\u679c\u3002"},
        {L"Resolve UNKNOWN, then review restored history when requested.", L"\u5148\u5904\u7406\u672a\u77e5\u7ed3\u679c\uff0c\u518d\u6309\u63d0\u793a\u590d\u6838\u6062\u590d\u7684\u5386\u53f2\u8bb0\u5f55\u3002"},
        {L"Reset keeps durable attempts.", L"\u91cd\u7f6e\u4e0d\u4f1a\u5220\u9664\u8d26\u672c\u4e2d\u7684\u59d4\u6258\u5c1d\u8bd5\u3002"},
        {L"Recent data is still unverified.", L"\u6700\u65b0\u6570\u636e\u4ecd\u672a\u7ecf\u9a8c\u8bc1\u3002"},
        {L"IMBALANCE  /  RESEARCH WORKSPACE", L"\u7ade\u4ef7\u5931\u8861  /  \u7b56\u7565\u5de5\u4f5c\u533a"},
        {L"Market imbalance", L"\u7ade\u4ef7\u5931\u8861\u884c\u60c5"},
        {L"WORKSPACE STATUS", L"\u5de5\u4f5c\u533a\u72b6\u6001"},
        {L"MARKET & STRATEGIES", L"\u884c\u60c5\u4e0e\u7b56\u7565"},
        {L"LIVE ORDERS LOCKED", L"\u5b9e\u76d8\u59d4\u6258\u5df2\u9501\u5b9a"},
        {L"VISIBLE ROWS", L"\u53ef\u89c1\u884c\u6570"},
        {L"HELD SYMBOLS", L"\u5df2\u63a5\u6536\u4ee3\u7801\u6570"},
        {L"LAST UPDATE", L"\u6700\u8fd1\u66f4\u65b0"},
        {L"FEED COVERAGE", L"\u884c\u60c5\u8986\u76d6"},
        {L"UNVERIFIED", L"\u672a\u7ecf\u9a8c\u8bc1"},
        {L"Stop new orders does not cancel or flatten orders already sent.", L"\u505c\u6b62\u65b0\u5355\u4e0d\u4f1a\u64a4\u9500\u5df2\u53d1\u9001\u59d4\u6258\u6216\u81ea\u52a8\u5e73\u4ed3\u3002"},
        {L"Preview workspace  /  No live orders or schedules  /  Stop does not restore PProAPI output", L"\u9884\u89c8\u5de5\u4f5c\u533a  /  \u65e0\u5b9e\u76d8\u59d4\u6258\u6216\u8ba1\u5212\u4efb\u52a1  /  \u505c\u6b62\u63a5\u6536\u4e0d\u4f1a\u6062\u590d PProAPI \u8f93\u51fa\u8bbe\u7f6e"},
        {L"Imbalance Auto Order Next", L"\u7ade\u4ef7\u5931\u8861\u81ea\u52a8\u4e0b\u5355"},
        {L"No local PProAPI listener found", L"\u672a\u627e\u5230\u672c\u673a PProAPI \u76d1\u542c\u7aef\u53e3"},
        {L"Multiple local PProAPI listeners; none selected", L"\u68c0\u6d4b\u5230\u591a\u4e2a\u672c\u673a PProAPI \u76d1\u542c\u7aef\u53e3\uff0c\u672a\u9009\u62e9\u4efb\u4f55\u7aef\u53e3"},
        {L"Cannot inspect local PProAPI listeners", L"\u65e0\u6cd5\u68c0\u6d4b\u672c\u673a PProAPI \u76d1\u542c\u7aef\u53e3"},
        {L"Local PProAPI not verified", L"\u672a\u80fd\u9a8c\u8bc1\u672c\u673a PProAPI"},
        {L"DEMO", L"\u6f14\u793a"},
        {L"OFFLINE FILE", L"\u79bb\u7ebf\u6587\u4ef6"},
        {L"Historical file; freshness unknown", L"\u5386\u53f2\u6587\u4ef6\uff0c\u65f6\u6548\u672a\u77e5"},
        {L"No accepted update", L"\u5c1a\u65e0\u6709\u6548\u66f4\u65b0"},
        {L"RECENT", L"\u8fd1\u671f\u66f4\u65b0"},
        {L"STALE", L"\u5df2\u8fc7\u65f6"},
        {L"STOPPED", L"\u5df2\u505c\u6b62"},
        {L"HISTORICAL", L"\u5386\u53f2\u6570\u636e"},
        {L"MISSING", L"\u7f3a\u5931"},
        {L"Unapplied filter edits will be discarded. Apply filters first to keep them.", L"\u672a\u5e94\u7528\u7684\u7b5b\u9009\u6539\u52a8\u4f1a\u4e22\u5931\u3002\u8981\u4fdd\u7559\uff0c\u8bf7\u5148\u5e94\u7528\u7b5b\u9009\u3002"},
        {L"Simulation caps remain shared across strategies.", L"\u5404\u7b56\u7565\u4ecd\u5171\u4eab\u6a21\u62df\u4e0a\u9650\u3002"},
        {L"Switch preview strategy", L"\u5207\u6362\u9884\u89c8\u7b56\u7565"},
        {L"Review the restored synthetic attempts in the DURABLE PAPER LEDGER panel.", L"\u8bf7\u5728\u6301\u4e45\u5316\u6a21\u62df\u8d26\u672c\u4e2d\u590d\u6838\u5df2\u6062\u590d\u7684\u6a21\u62df\u59d4\u6258\u5c1d\u8bd5\u3002"},
        {L"Continue this local-only paper session? Today's attempts and accepted counts are retained.", L"\u7ee7\u7eed\u672c\u673a\u6a21\u62df\uff1f\u4eca\u5929\u7684\u59d4\u6258\u5c1d\u8bd5\u4e0e\u53d7\u7406\u6570\u91cf\u4f1a\u4fdd\u7559\u3002"},
        {L"An Eastern date rollover clears only the active day's counters; prior events remain on disk.", L"\u8de8\u8d8a\u7f8e\u4e1c\u65e5\u671f\u65f6\u53ea\u91cd\u7f6e\u5f53\u524d\u7edf\u8ba1\uff0c\u5386\u53f2\u8bb0\u5f55\u4ecd\u4fdd\u5b58\u5728\u78c1\u76d8\u3002"},
        {L"This does not review an account or unlock live trading.", L"\u8fd9\u4e0d\u4f1a\u590d\u6838\u5b9e\u76d8\u8d26\u6237\uff0c\u4e5f\u4e0d\u4f1a\u89e3\u9501\u5b9e\u76d8\u4ea4\u6613\u3002"},
        {L"Review synthetic paper history", L"\u590d\u6838\u6a21\u62df\u8d26\u672c\u5386\u53f2"},
        {L"Synthetic paper record only:", L"\u4ec5\u9650\u6a21\u62df\u8d26\u672c\u8bb0\u5f55\uff1a"},
        {L"Mark this UNKNOWN attempt as REJECTED for this local exercise?", L"\u5c06\u672c\u6b21\u6a21\u62df\u59d4\u6258\u7684\u672a\u77e5\u7ed3\u679c\u6807\u8bb0\u4e3a\u5df2\u62d2\u7edd\uff1f"},
        {L"The symbol remains deduplicated. No account or live order is changed.", L"\u8be5\u4ee3\u7801\u4ecd\u4fdd\u7559\u53bb\u91cd\u8bb0\u5f55\uff0c\u4e0d\u4f1a\u66f4\u6539\u4efb\u4f55\u8d26\u6237\u6216\u5b9e\u76d8\u59d4\u6258\u3002"},
        {L"Resolve one synthetic outcome", L"\u5904\u7406\u4e00\u7b14\u672a\u77e5\u6a21\u62df\u7ed3\u679c"},
        {L"This sends Register and SetOutput requests to local PProAPI.", L"\u8fd9\u4f1a\u5411\u672c\u673a PProAPI \u53d1\u9001 Register \u548c SetOutput \u8bf7\u6c42\u3002"},
        {L"They may change shared settings, which Stop will NOT restore.", L"\u8fd9\u4e9b\u8bf7\u6c42\u53ef\u80fd\u66f4\u6539\u5171\u4eab\u8bbe\u7f6e\uff0c\u505c\u6b62\u63a5\u6536\u4e0d\u4f1a\u6062\u590d\u539f\u8bbe\u7f6e\u3002"},
        {L"The feed and market coverage are unverified. No orders can be sent.", L"\u6570\u636e\u6e90\u548c\u5e02\u573a\u8986\u76d6\u672a\u7ecf\u9a8c\u8bc1\u3002\u6b64\u64cd\u4f5c\u4e0d\u4f1a\u53d1\u9001\u59d4\u6258\u3002"},
        {L"Continue only if this will not affect an active trading setup.", L"\u8bf7\u786e\u8ba4\u4e0d\u4f1a\u5f71\u54cd\u6b63\u5728\u8fd0\u884c\u7684\u4ea4\u6613\u8bbe\u7f6e\u540e\u518d\u7ee7\u7eed\u3002"},
        {L"Connect read-only market preview", L"\u8fde\u63a5\u884c\u60c5\u9884\u89c8"},
        {L"Reset all simulation records? No live orders are affected.", L"\u91cd\u7f6e\u6240\u6709\u4e34\u65f6\u6a21\u62df\u8bb0\u5f55\uff1f\u4e0d\u4f1a\u5f71\u54cd\u5b9e\u76d8\u59d4\u6258\u3002"},
        {L"Not opened. Uses paper_demo_ledger.txt beside the executable.", L"\u5c1a\u672a\u6253\u5f00\u3002\u4f7f\u7528\u7a0b\u5e8f\u76ee\u5f55\u4e2d\u7684 paper_demo_ledger.txt\u3002"},
        {L"LOCKED: unresolved synthetic outcome", L"\u5df2\u9501\u5b9a\uff1a\u6709\u672a\u5904\u7406\u7684\u6a21\u62df\u7ed3\u679c"},
        {L"LOCKED: review restored paper attempts", L"\u5df2\u9501\u5b9a\uff1a\u8bf7\u590d\u6838\u6062\u590d\u7684\u6a21\u62df\u59d4\u6258"},
        {L"READY: built-in Demo only", L"\u5c31\u7eea\uff1a\u4ec5\u9650\u5185\u7f6e\u6f14\u793a\u6570\u636e"},
        {L"LOCKED: storage error or ledger already in use", L"\u5df2\u9501\u5b9a\uff1a\u5b58\u50a8\u9519\u8bef\u6216\u8d26\u672c\u6b63\u5728\u4f7f\u7528"},
        {L"Strategy changed. Simulation caps and dedup are shared.", L"\u5df2\u5207\u6362\u7b56\u7565\u3002\u6a21\u62df\u4e0a\u9650\u548c\u53bb\u91cd\u8bb0\u5f55\u7531\u5404\u7b56\u7565\u5171\u4eab\u3002"},
        {L"Filters applied. Preview only; orders disabled.", L"\u5df2\u5e94\u7528\u7b5b\u9009\u3002\u6b64\u64cd\u4f5c\u53ea\u66f4\u65b0\u9884\u89c8\uff0c\u4e0d\u4f1a\u53d1\u9001\u59d4\u6258\u3002"},
        {L"Preview settings saved. Scratch records are not saved; durable paper history is separate.", L"\u5df2\u4fdd\u5b58\u9884\u89c8\u8bbe\u7f6e\u3002\u4e34\u65f6\u6a21\u62df\u8bb0\u5f55\u4e0d\u4f1a\u4fdd\u5b58\uff1b\u6a21\u62df\u8d26\u672c\u72ec\u7acb\u4fdd\u5b58\u3002"},
        {L"Preview settings loaded. Scratch records are not saved; durable paper history is separate.", L"\u5df2\u8f7d\u5165\u9884\u89c8\u8bbe\u7f6e\u3002\u4e34\u65f6\u6a21\u62df\u8bb0\u5f55\u4e0d\u4f1a\u4fdd\u5b58\uff1b\u6a21\u62df\u8d26\u672c\u72ec\u7acb\u4fdd\u5b58\u3002"},
        {L"New preview strategy. Simulation caps and dedup are shared.", L"\u5df2\u521b\u5efa\u7b56\u7565\u3002\u6a21\u62df\u4e0a\u9650\u548c\u53bb\u91cd\u8bb0\u5f55\u7531\u5404\u7b56\u7565\u5171\u4eab\u3002"},
        {L"A feed is already running. Stop it first.", L"\u884c\u60c5\u63a5\u6536\u6b63\u5728\u8fd0\u884c\uff0c\u8bf7\u5148\u505c\u6b62\u3002"},
        {L"ERROR: UDP port must be between 1024 and 65535.", L"\u9519\u8bef\uff1aUDP \u7aef\u53e3\u5fc5\u987b\u5728 1024 \u81f3 65535 \u4e4b\u95f4\u3002"},
        {L"ERROR: API port must be between 1024 and 65535.", L"\u9519\u8bef\uff1aAPI \u7aef\u53e3\u5fc5\u987b\u5728 1024 \u81f3 65535 \u4e4b\u95f4\u3002"},
        {L"Listening on loopback UDP only. No API request sent. Orders disabled.", L"\u6b63\u5728\u76d1\u542c\u672c\u673a UDP\u3002\u672a\u53d1\u9001 API \u8bf7\u6c42\u6216\u59d4\u6258\u3002"},
        {L"Connecting to PProAPI. Orders disabled.", L"\u6b63\u5728\u8fde\u63a5 PProAPI\u3002\u4e0d\u4f1a\u53d1\u9001\u59d4\u6258\u3002"},
        {L"Local PProAPI changed during confirmation. No subscription was sent.", L"\u786e\u8ba4\u671f\u95f4\u672c\u673a PProAPI \u8fde\u63a5\u53d1\u751f\u53d8\u5316\uff0c\u672a\u53d1\u9001\u8ba2\u9605\u8bf7\u6c42\u3002"},
        {L"Simulation reset. No live orders were affected.", L"\u5df2\u91cd\u7f6e\u4e34\u65f6\u6a21\u62df\uff0c\u672a\u5f71\u54cd\u5b9e\u76d8\u59d4\u6258\u3002"},
        {L"SIMULATION ONLY: no flatten request was sent.", L"\u4ec5\u6a21\u62df\uff0c\u672a\u53d1\u9001\u5e73\u4ed3\u8bf7\u6c42\u3002"},
        {L"Paper review blocked: resolve synthetic UNKNOWN records first. No live account is involved.", L"\u8bf7\u5148\u5904\u7406\u672a\u77e5\u7684\u6a21\u62df\u7ed3\u679c\u3002\u6b64\u64cd\u4f5c\u4e0d\u6d89\u53ca\u5b9e\u76d8\u8d26\u6237\u3002"},
        {L"No restored paper history needs review. Same-day attempts remain deduplicated.", L"\u6ca1\u6709\u9700\u8981\u590d\u6838\u7684\u5386\u53f2\u6a21\u62df\u8bb0\u5f55\u3002\u5f53\u65e5\u59d4\u6258\u5c1d\u8bd5\u4ecd\u4fdd\u7559\u53bb\u91cd\u3002"},
        {L"Paper history reviewed. Today's dedup retained. Live orders remain disabled.", L"\u5df2\u590d\u6838\u6a21\u62df\u5386\u53f2\u3002\u5f53\u65e5\u53bb\u91cd\u8bb0\u5f55\u4fdd\u7559\uff0c\u672a\u89e3\u9501\u5b9e\u76d8\u4e0b\u5355\u3002"},
        {L"No synthetic UNKNOWN attempt to resolve.", L"\u6ca1\u6709\u5f85\u5904\u7406\u7684\u672a\u77e5\u6a21\u62df\u7ed3\u679c\u3002"},
        {L"Synthetic outcome resolved as rejected. If restart review is required, use Review history.", L"\u5df2\u5c06\u6a21\u62df\u7ed3\u679c\u6807\u8bb0\u4e3a\u62d2\u7edd\u3002\u82e5\u91cd\u542f\u540e\u9700\u8981\u590d\u6838\uff0c\u8bf7\u6309\u590d\u6838\u5386\u53f2\u3002"},
        {L"Automatic live orders", L"\u5b9e\u76d8\u81ea\u52a8\u4e0b\u5355"},
        {L"OTHER LIVE COPY", L"\u53e6\u4e00\u4e2a\u5b9e\u76d8\u7a0b\u5e8f\u5df2\u6253\u5f00"},
        {L"Not armed: close the other copy only if idle.", L"\u672a\u542f\u7528\uff1a\u8bf7\u68c0\u67e5\u53e6\u4e00\u7a97\u53e3\uff0c\u53ea\u5728\u95f2\u7f6e\u65f6\u5173\u95ed\u3002"},
        {L"CHECK LIVE COPIES", L"\u68c0\u67e5\u5b9e\u76d8\u7a0b\u5e8f"},
        {L"Not armed: cannot verify running copies.", L"\u672a\u542f\u7528\uff1a\u65e0\u6cd5\u6838\u5b9e\u6b63\u5728\u8fd0\u884c\u7684\u7a0b\u5e8f\u3002"},
        {L"Check the other window, including minimized copies. Close it only if idle.", L"\u8bf7\u68c0\u67e5\u5176\u4ed6\u7a97\u53e3\uff0c\u5305\u62ec\u5df2\u6700\u5c0f\u5316\u7684\u7a97\u53e3\u3002\u4ec5\u5728\u95f2\u7f6e\u65f6\u5173\u95ed\u3002"},
        {L"Check running copies and Windows permissions.", L"\u8bf7\u68c0\u67e5\u8fd0\u884c\u4e2d\u7684\u7a0b\u5e8f\u548c Windows \u6743\u9650\u3002"},
        {L"LEDGER UNAVAILABLE", L"\u8d26\u672c\u4e0d\u53ef\u7528"},
        {L"Not armed: cannot open the ledger. Check other instances and file access. Do not delete it.", L"\u672a\u542f\u7528\uff1a\u65e0\u6cd5\u6253\u5f00\u8d26\u672c\u3002\u8bf7\u68c0\u67e5\u5176\u4ed6\u8fd0\u884c\u5b9e\u4f8b\u548c\u6587\u4ef6\u6743\u9650\u3002\u8bf7\u52ff\u5220\u9664\u8d26\u672c\u3002"},
        {L"ENTRY WINDOW ENDED", L"\u8fdb\u573a\u65f6\u6bb5\u5df2\u7ed3\u675f"},
        {L"Not armed: the entry window ended. See Run activity for the cutoff and current ET time.", L"\u672a\u542f\u7528\uff1a\u8fdb\u573a\u65f6\u6bb5\u5df2\u7ed3\u675f\u3002\u8bf7\u5728\u8fd0\u884c\u8bb0\u5f55\u67e5\u770b\u622a\u6b62\u65f6\u95f4\u548c\u5f53\u524d\u7f8e\u4e1c\u65f6\u95f4\u3002"},
        {L"CHECK ET WINDOW", L"\u8bf7\u68c0\u67e5\u7f8e\u4e1c\u65f6\u6bb5"},
        {L"Not armed: check the clock, trading day and selected Eastern time windows.", L"\u672a\u542f\u7528\uff1a\u8bf7\u68c0\u67e5\u65f6\u949f\u3001\u4ea4\u6613\u65e5\u548c\u9009\u5b9a\u7684\u7f8e\u4e1c\u65f6\u6bb5\u3002"},
        {L"FEED SETUP FAILED", L"\u884c\u60c5\u8bbe\u7f6e\u5931\u8d25"},
        {L"Not armed: feed setup failed. Check Run activity and reconnect the market board.", L"\u672a\u542f\u7528\uff1a\u884c\u60c5\u8bbe\u7f6e\u5931\u8d25\u3002\u8bf7\u68c0\u67e5\u8fd0\u884c\u8bb0\u5f55\u5e76\u91cd\u65b0\u8fde\u63a5\u884c\u60c5\u770b\u677f\u3002"},
        {L"START BLOCKED", L"\u542f\u52a8\u53d7\u963b"},
        {L"Not armed: see Run activity for the startup check that did not pass.", L"\u672a\u542f\u7528\uff1a\u8bf7\u5728\u8fd0\u884c\u8bb0\u5f55\u67e5\u770b\u672a\u901a\u8fc7\u7684\u542f\u52a8\u68c0\u67e5\u3002"},
        {L"START CANCELED", L"\u542f\u52a8\u5df2\u53d6\u6d88"},
        {L"Not armed: a stop was requested during startup.", L"\u672a\u542f\u7528\uff1a\u542f\u52a8\u65f6\u6536\u5230\u505c\u6b62\u8bf7\u6c42\u3002"},
        {L"NOT ARMED", L"\u672a\u542f\u7528"},
        {L"BLACKLIST CHANGED", L"\u9ed1\u540d\u5355\u5df2\u66f4\u6539"},
        {L"Live identity not verified during rejection lookup. Run stopped. Check PPro8.", L"\u67e5\u8be2\u62d2\u5355\u539f\u56e0\u65f6\u65e0\u6cd5\u6838\u5b9e\u5b9e\u76d8\u8eab\u4efd\u3002\u672c\u8f6e\u5df2\u505c\u6b62\u3002\u8bf7\u6838\u5bf9 PPro8\u3002"},
        {L"Not armed: blacklist changed. Check the current list before enabling.", L"\u672a\u542f\u7528\uff1a\u9ed1\u540d\u5355\u5df2\u66f4\u6539\u3002\u8bf7\u6838\u5bf9\u5f53\u524d\u540d\u5355\u540e\u518d\u542f\u7528\u3002"},
        {L"Exit market not in preset. Restore the preset or clear this exit.", L"\u5e73\u4ed3\u5e02\u573a\u4e0d\u5728\u65b9\u6848\u5185\u3002\u8bf7\u6062\u590d\u65b9\u6848\u6216\u53d6\u6d88\u52fe\u9009\u6b64\u5e73\u4ed3\u3002"},
        {L"Saved strategy", L"\u5df2\u4fdd\u5b58\u7684\u7b56\u7565"},
        {L"TRADING", L"\u4ea4\u6613"},
        {L"ENTRY SETTINGS", L"\u8fdb\u573a\u8bbe\u7f6e"},
        {L"Entry shares", L"\u8fdb\u573a\u80a1\u6570"},
        {L"Strategy file for this run", L"\u672c\u6b21\u8fd0\u884c\u7684\u7b56\u7565\u6587\u4ef6"},
        {L"Entry settings", L"\u8fdb\u573a\u8bbe\u7f6e"},
        {L"Save strategy", L"\u4fdd\u5b58\u7b56\u7565"},
        {L"Edit entry settings in Auto live.", L"\u8fdb\u573a\u8bbe\u7f6e\u8bf7\u5230\u81ea\u52a8\u5b9e\u76d8\u533a\u4fee\u6539\u3002"},
        {L"Save changes before arming. Attempt caps are shared across main strategies.", L"\u542f\u7528\u524d\u8bf7\u4fdd\u5b58\u4fee\u6539\u3002\u5404\u4e3b\u7b56\u7565\u5171\u7528\u5f00\u76d8\u548c\u6536\u76d8\u7b14\u6570\u4e0a\u9650\u3002"},
        {L"Entry fields are for the main strategy; this run uses the chosen file.", L"\u8fd9\u4e9b\u8fdb\u573a\u8bbe\u7f6e\u5c5e\u4e8e\u4e3b\u7b56\u7565\uff1b\u672c\u6b21\u8fd0\u884c\u4f7f\u7528\u6240\u9009\u6587\u4ef6\u3002"},
        {L"Strategy saved.", L"\u7b56\u7565\u5df2\u4fdd\u5b58\u3002"},
        {L"Trading windows (Eastern time)", L"\u4ea4\u6613\u65f6\u6bb5\uff08\u7f8e\u4e1c\u65f6\u95f4\uff09"},
        {L"Risk cap: total gross USD", L"\u98ce\u63a7\uff1a\u603b\u540d\u4e49\u91d1\u989d\u4e0a\u9650\uff08\u7f8e\u5143\uff09"},
        {L"Browse...", L"\u6d4f\u89c8..."},
        {L"Back to strategies", L"\u8fd4\u56de\u7b56\u7565"},
        {L"Auction", L"\u7ade\u4ef7\u65f6\u6bb5"},
        {L"Trading window (Eastern time)", L"\u4ea4\u6613\u65f6\u95f4\uff08\u7f8e\u4e1c\uff09"},
        {L"Open", L"\u5f00\u76d8"},
        {L"Close", L"\u6536\u76d8"},
        {L"Entry direction follows the imbalance: Buy or Short.", L"\u8fdb\u573a\u65b9\u5411\u8ddf\u968f\u5931\u8861\u65b9\u5411\uff1a\u4e70\u5165\u6216\u5356\u7a7a\u3002"},
        {L"Stop does not restore the previous output.", L"\u505c\u6b62\u540e\u4e0d\u4f1a\u6062\u590d\u539f\u6765\u7684\u884c\u60c5\u8f93\u51fa\u3002"},
        {L"Entry: Limit DAY, not an opening or closing auction order. Unfilled shares are canceled.", L"\u8fdb\u573a\u4e3a\u9650\u4ef7 DAY\uff0c\u4e0d\u662f\u5f00\u76d8\u6216\u6536\u76d8\u7ade\u4ef7\u5355\u3002\u672a\u6210\u4ea4\u90e8\u5206\u53d6\u6d88\u3002"},
        {L"No automatic exits. Check working orders and positions in PPro8.", L"\u672c\u6b21\u4e0d\u81ea\u52a8\u5e73\u4ed3\u3002\u8bf7\u5728 PPro8 \u6838\u5bf9\u6302\u5355\u548c\u6301\u4ed3\u3002"},
        {L"Symbol filters use partial matches, not an exact list.", L"\u4ee3\u7801\u7b5b\u9009\u4f7f\u7528\u90e8\u5206\u5339\u914d\uff0c\u4e0d\u662f\u7cbe\u786e\u540d\u5355\u3002"},
        {L"Auto auction exit (MOO/LOO/MOC/LOC)", L"\u81ea\u52a8\u7ade\u4ef7\u5e73\u4ed3\uff08MOO/LOO/MOC/LOC\uff09"},
        {L"Check exit setup", L"\u68c0\u67e5\u5e73\u4ed3\u8bbe\u7f6e"},
        {L"PPro8 exit templates unavailable. No order is armed.", L"\u65e0\u6cd5\u6838\u5b9e PPro8 \u5e73\u4ed3\u6a21\u677f\uff0c\u672a\u542f\u7528\u4e0b\u5355\u3002"},
        {L"PPro8 exit and DAY templates do not share the same Live profile.", L"\u5e73\u4ed3\u6a21\u677f\u548c DAY \u8fdb\u573a\u6a21\u677f\u4e0d\u5c5e\u4e8e\u540c\u4e00\u4e2a PPro8 \u5b9e\u76d8\u914d\u7f6e\u3002"},
        {L"Blank or 0 uses the saved strategy cushion.", L"\u7559\u7a7a\u6216\u586b 0 \u65f6\u4f7f\u7528\u5df2\u4fdd\u5b58\u7684\u7b56\u7565\u7f13\u51b2\u3002"},
        {L"Enter an offset from 0% to less than 100%.", L"\u8bf7\u8f93\u5165 0%\uff08\u542b\uff09\u81f3 100%\uff08\u4e0d\u542b\uff09\u7684\u504f\u79fb\u3002"},
        {L"Enter an aggressive exit offset above 0% and below 100%.", L"\u8bf7\u8f93\u5165\u5927\u4e8e 0% \u4e14\u5c0f\u4e8e 100% \u7684\u79ef\u6781\u5e73\u4ed3\u504f\u79fb\u3002"},
        {L"Save PPro8 exit diagnostics", L"\u4fdd\u5b58 PPro8 \u5e73\u4ed3\u8bca\u65ad"},
        {L"READ-ONLY CHECK", L"\u53ea\u8bfb\u68c0\u67e5"},
        {L"PPro8 replies saved locally. This did not enable or send orders.", L"\u5df2\u5c06 PPro8 \u56de\u590d\u4fdd\u5b58\u5728\u672c\u673a\u3002\u672a\u542f\u7528\u6216\u53d1\u9001\u8ba2\u5355\u3002"},
        {L"One or more PPro8 replies were unavailable. Check the local diagnostics log.", L"\u672a\u80fd\u53d6\u5f97\u6240\u6709 PPro8 \u56de\u590d\uff0c\u8bf7\u68c0\u67e5\u672c\u673a\u8bca\u65ad\u65e5\u5fd7\u3002"},
        {L"LOO/LOC exit limit", L"\u004c\u004f\u004f\u002f\u004c\u004f\u0043\u0020\u51fa\u573a\u9650\u4ef7"},
        {L"Strategy price and cushion", L"\u7b56\u7565\u4ef7\u548c\u4ef7\u683c\u7f13\u51b2"},
        {L"Aggressive limit", L"\u79ef\u6781\u9650\u4ef7"},
        {L"Market CntPx", L"\u884c\u60c5 CntPx"},
        {L"Aggressive offset (%)", L"\u79ef\u6781\u504f\u79fb\uff08\u0025\uff09"},
        {L"Calculate", L"\u8ba1\u7b97"},
        {L"Waiting for a valid market CntPx.", L"\u7b49\u5f85\u6709\u6548\u7684\u884c\u60c5 CntPx\u3002"},
        {L"Check CntPx and enter an offset greater than 0% and below 100%.", L"\u8bf7\u68c0\u67e5\u0020\u0043\u006e\u0074\u0050\u0078\uff0c\u5e76\u8f93\u5165\u5927\u4e8e\u0020\u0030\u0025\u0020\u4e14\u5c0f\u4e8e\u0020\u0031\u0030\u0030\u0025\u0020\u7684\u504f\u79fb\u3002"},
        {L"Cannot calculate exit limits from this CntPx and the saved cushion.", L"\u65e0\u6cd5\u7528\u6b64\u0020\u0043\u006e\u0074\u0050\u0078\u0020\u548c\u5df2\u4fdd\u5b58\u7684\u7f13\u51b2\u8ba1\u7b97\u51fa\u573a\u9650\u4ef7\u3002"},
        {L"Cannot read the saved strategy for the exit price preview.", L"\u65e0\u6cd5\u8bfb\u53d6\u51fa\u573a\u4ef7\u683c\u9884\u89c8\u6240\u9700\u7684\u5df2\u4fdd\u5b58\u7b56\u7565\u3002"},
        {L"No verified NASDAQ market in the saved NCSA profile.", L"\u65e0\u6cd5\u6838\u5b9e NCSA \u914d\u7f6e\u4e2d\u7684 NASDAQ \u5e02\u573a\u3002"},
        {L"No verified NYSE market in the saved NCSA profile.", L"\u65e0\u6cd5\u6838\u5b9e NCSA \u914d\u7f6e\u4e2d\u7684 NYSE \u5e02\u573a\u3002"},
        {L"Automatic entry requires a plain Limit DAY template from PPro8 Keyboard Setup.", L"\u81ea\u52a8\u8fdb\u573a\u9700\u8981 PPro8 \u952e\u76d8\u8bbe\u7f6e\u4e2d\u7684\u666e\u901a\u9650\u4ef7 DAY \u6a21\u677f\u3002"},
        {L"The automatic templates or run conditions changed before arming. No order is armed.", L"\u542f\u7528\u524d\u6a21\u677f\u6216\u8fd0\u884c\u6761\u4ef6\u5df2\u6539\u53d8\u3002\u5c1a\u672a\u542f\u7528\u4e0b\u5355\u3002"},
        {L"Entry: Limit DAY. Unfilled orders can remain working. Stop does not cancel or flatten.", L"\u9650\u4ef7 DAY \u8fdb\u573a\uff1a\u672a\u6210\u4ea4\u8ba2\u5355\u53ef\u80fd\u7ee7\u7eed\u6302\u5355\u3002\u505c\u6b62\u4e0d\u4f1a\u64a4\u5355\u6216\u5e73\u4ed3\u3002"},
        {L"None", L"\u672a\u9009\u62e9"},
        {L"DAY orders may remain open. Manage orders and positions in PPro8.", L"DAY \u8ba2\u5355\u53ef\u80fd\u7ee7\u7eed\u6302\u5355\u3002\u8bf7\u5728 PPro8 \u624b\u52a8\u7ba1\u7406\u59d4\u6258\u548c\u6301\u4ed3\u3002"},
        {L"DAY route", L"DAY \u8def\u7531"},
        {L"Auto (saved)", L"\u81ea\u52a8\uff08\u5df2\u4fdd\u5b58\uff09"},
        {L"Check route", L"\u68c0\u67e5\u8def\u7531"},
        {L"Auto uses saved Limit DAY templates only. Unfilled shares are canceled.", L"\u81ea\u52a8\u6a21\u5f0f\u53ea\u4f7f\u7528\u5df2\u4fdd\u5b58\u7684\u9650\u4ef7 DAY \u6a21\u677f\u3002\u672a\u6210\u4ea4\u90e8\u5206\u4f1a\u88ab\u53d6\u6d88\u3002"},
        {L"Limit DAY only. Verify the selected route in PPro8. No fallback to another route.", L"\u4ec5\u4f7f\u7528\u9650\u4ef7 DAY\uff0c\u4e0d\u4f1a\u6539\u8d70\u5176\u4ed6\u8def\u7531\u3002\u8bf7\u5728 PPro8 \u4e2d\u6838\u5bf9\u6240\u9009\u8def\u7531\u3002"},
        {L"Invalid DAY route for the saved market. No order is armed.", L"\u6240\u9009 DAY \u8def\u7531\u4e0d\u9002\u7528\u4e8e\u5df2\u4fdd\u5b58\u7684\u5e02\u573a\uff0c\u672a\u542f\u7528\u4e0b\u5355\u3002"},
        {L"Checking the selected DAY route. Read only; no orders.", L"\u6b63\u5728\u68c0\u67e5\u6240\u9009 DAY \u8def\u7531\u3002\u53ea\u8bfb\u68c0\u67e5\uff0c\u4e0d\u4f1a\u4e0b\u5355\u3002"},
        {L"Checking PPro8 Limit DAY templates. No order is armed.", L"\u6b63\u5728\u6838\u5bf9 PPro8 \u9650\u4ef7 DAY \u6a21\u677f\uff0c\u672a\u542f\u7528\u4e0b\u5355\u3002"},
        {L"Use Check route to inspect the selected DAY route without arming.", L"\u53ef\u70b9\u51fb\u201c\u68c0\u67e5\u8def\u7531\u201d\u6838\u5bf9\u6240\u9009 DAY \u8def\u7531\uff0c\u4e0d\u4f1a\u542f\u7528\u4e0b\u5355\u3002"},
        {L"DAY route: Auto", L"DAY \u8def\u7531\uff1a\u81ea\u52a8\uff08\u5df2\u4fdd\u5b58\uff09"},
        {L"DAY route: ARCA / ARCX", L"DAY \u8def\u7531\uff1aARCA / ARCX"},
        {L"DAY route: EDGA / ROUT", L"DAY \u8def\u7531\uff1aEDGA / ROUT"},
        {L"DAY route: EDGX / ROUT", L"DAY \u8def\u7531\uff1aEDGX / ROUT"},
        {L"DAY route: NSDQ / NSDQ", L"DAY \u8def\u7531\uff1aNSDQ / NSDQ"},
        {L"Source: built-in PPro8 DAY preset (no key binding).",L"\u6765\u6e90\uff1aPPro8 \u5185\u7f6e DAY \u9884\u8bbe\uff08\u672a\u7ed1\u5b9a\u5feb\u6377\u952e\uff09\u3002"},
        {L"A verified Limit DAY entry is required.",L"\u8bf7\u9009\u62e9\u5df2\u6838\u5b9e\u7684\u9650\u4ef7 DAY \u8fdb\u573a\u6a21\u677f\u3002"},
        {L"Select a Limit DAY route and a specific auction type for each requested exit.",L"\u8bf7\u9009\u62e9\u9650\u4ef7 DAY \u8def\u7531\u53ca\u5bf9\u5e94\u7684\u7ade\u4ef7\u5e73\u4ed3\u7c7b\u578b\u3002"},
        {L"No matching DAY pair. Check the route, presets and Reference Side=None.",L"\u672a\u5339\u914d\u5230\u53cc\u5411 DAY\u3002\u8bf7\u68c0\u67e5\u8def\u7531\u3001\u9884\u8bbe\u548c\u53c2\u8003\u4ef7\u8bbe\u7f6e\uff08None\uff09\u3002"},
        {L"Template market: NASDAQ", L"\u6a21\u677f\u5e02\u573a\uff1aNASDAQ"},
        {L"Template market: NYSE", L"\u6a21\u677f\u5e02\u573a\uff1aNYSE"},
        {L"Catalog DAY matched to saved DAY settings. Verify both DAY names in PPro8.", L"\u6765\u6e90\uff1a\u6309\u5df2\u4fdd\u5b58\u7684 DAY \u8bbe\u7f6e\u5339\u914d\u5230\u76ee\u5f55\u4e2d\u7684 DAY\u3002\u8bf7\u5728 PPro8 \u6838\u5bf9\u53cc\u5411 DAY \u540d\u79f0\u3002"},
        {L"Source: saved PPro8 DAY templates.", L"\u6765\u6e90\uff1aPPro8 \u5df2\u4fdd\u5b58\u7684 DAY \u6a21\u677f\u3002"},
        {L"Buy and Sell->Short matched. Permissions not verified. Not armed.", L"\u5df2\u5339\u914d\u4e70\u5165\u548c\u5356\u7a7a\u6a21\u677f\u3002\u672a\u9a8c\u8bc1\u4ea4\u6613\u6743\u9650\uff0c\u672a\u542f\u7528\u4e0b\u5355\u3002"},
        {L"No verified market in the saved NCSA profile.", L"\u65e0\u6cd5\u5728\u5df2\u4fdd\u5b58\u7684 NCSA \u914d\u7f6e\u4e2d\u6838\u5b9e\u6240\u9009\u5e02\u573a\u3002"},
        {L"Auto needs one saved Buy and one Sell->Short DAY. Check PPro8 Keyboard Setup.", L"\u81ea\u52a8\u6a21\u5f0f\u8981\u6c42\u5df2\u4fdd\u5b58\u7684\u4e70\u5165\u3001\u5356\u7a7a DAY \u6a21\u677f\u5404\u4e00\u4e2a\u3002\u8bf7\u68c0\u67e5 PPro8 \u952e\u76d8\u8bbe\u7f6e\u3002"},
        {L"No matching DAY pair. Check the route, both saved sides and Reference Side=None.", L"\u672a\u5339\u914d\u5230\u53cc\u5411 DAY\u3002\u8bf7\u68c0\u67e5\u8def\u7531\u3001\u5df2\u4fdd\u5b58\u7684\u4e70\u5165\u548c\u5356\u7a7a\u8bbe\u7f6e\u4ee5\u53ca Reference Side=None\u3002"},
        {L"Cannot verify the PPro8 profile or catalog. No order is armed.", L"\u65e0\u6cd5\u6838\u5b9e PPro8 \u914d\u7f6e\u6216\u76ee\u5f55\uff0c\u672a\u542f\u7528\u4e0b\u5355\u3002"},
        {L"Cannot identify a supported PPro8 Live profile from the current window", L"\u5f53\u524d\u7a97\u53e3\u65e0\u53ef\u8bc6\u522b\u7684 PPro8 Live \u914d\u7f6e\u3002"},
        {L"PPro8 window account differs from the identified API account", L"PPro8 \u7a97\u53e3\u8d26\u53f7\u4e0e\u5df2\u8bc6\u522b\u7684 API \u8d26\u53f7\u4e0d\u4e00\u81f4\u3002"},
        {L"Cannot identify the matching PProAPI and catalog processes", L"\u65e0\u6cd5\u8bc6\u522b\u5339\u914d\u7684 PProAPI \u548c\u76ee\u5f55\u8fdb\u7a0b\u3002"},
        {L"PPro8 catalog does not belong to the identified API process", L"PPro8 \u76ee\u5f55\u4e0d\u5c5e\u4e8e\u5df2\u8bc6\u522b\u7684 API \u8fdb\u7a0b\u3002"},
        {L"PPro8 profile or observed candidates changed during the read", L"\u8bfb\u53d6\u8fc7\u7a0b\u4e2d PPro8 \u914d\u7f6e\u6216\u5019\u9009\u6a21\u677f\u53d1\u751f\u4e86\u53d8\u5316\u3002"},
        {L"PPro8 profile changed between markets. No order is armed.", L"\u4e0d\u540c\u5e02\u573a\u7684 PPro8 \u914d\u7f6e\u4e0d\u4e00\u81f4\uff0c\u672a\u542f\u7528\u4e0b\u5355\u3002"},
        {L"Expected exactly one PPro8 in this Windows session", L"\u5f53\u524d Windows \u4f1a\u8bdd\u4e2d\u5fc5\u987b\u6709\u4e14\u4ec5\u6709\u4e00\u4e2a PPro8 \u8fdb\u7a0b\u3002"},
        {L"Unverified vendor binary or mixed installation", L"\u65e0\u6cd5\u9a8c\u8bc1\u7a0b\u5e8f\u6765\u6e90\uff0c\u6216\u7a0b\u5e8f\u6765\u81ea\u4e0d\u540c\u5b89\u88c5\u76ee\u5f55\u3002"},
        {L"Cannot verify a unique NCSA Keyboard Setup region", L"\u65e0\u6cd5\u5728\u952e\u76d8\u8bbe\u7f6e\u4e2d\u786e\u8ba4\u552f\u4e00\u7684 NCSA \u533a\u57df\u3002"},
        {L"Invalid Keyboard Setup file size", L"\u952e\u76d8\u8bbe\u7f6e\u6587\u4ef6\u5927\u5c0f\u65e0\u6548\u3002"},
        {L"Unsupported Keyboard Setup profile", L"\u4e0d\u652f\u6301\u6b64\u952e\u76d8\u8bbe\u7f6e\u914d\u7f6e\u3002"},
        {L"Invalid entry route class key in the observed catalog", L"\u5f53\u524d\u76ee\u5f55\u4e2d\u7684\u8fdb\u573a\u8def\u7531\u7c7b\u522b\u952e\u65e0\u6548\u3002"},
        {L"Repeated entry class ID in the observed catalog", L"\u5f53\u524d\u76ee\u5f55\u4e2d\u7684\u8fdb\u573a\u7c7b\u522b ID \u91cd\u590d\u3002"},
        {L"Mismatched entry route class ID in the observed catalog", L"\u5f53\u524d\u76ee\u5f55\u4e2d\u7684\u8fdb\u573a\u8def\u7531\u7c7b\u522b ID \u4e0d\u5339\u914d\u3002"},
        {L"No verified AMEX market in the saved NCSA profile.", L"\u65e0\u6cd5\u6838\u5b9e NCSA \u914d\u7f6e\u4e2d\u7684 AMEX \u5e02\u573a\u3002"},
        {L"Unsupported entry route for this market. No alternate route was selected.", L"\u6b64\u5e02\u573a\u4e0d\u652f\u6301\u8be5\u8fdb\u573a\u8def\u7531\uff0c\u672a\u6539\u7528\u5176\u4ed6\u8def\u7531\u3002"},
        {L"Select a market and a saved Limit DAY route.", L"\u8bf7\u9009\u62e9\u5e02\u573a\u548c\u5df2\u4fdd\u5b58\u7684\u9650\u4ef7 DAY \u8def\u7531\u3002"},
        {L"Automatic auction exit: Off", L"\u81ea\u52a8\u7ade\u4ef7\u5e73\u4ed3\uff1a\u5173\u95ed"},
        {L"WARNING: PC time unverified; verify Eastern time before arming.", L"\u8b66\u544a\uff1a\u65e0\u6cd5\u9a8c\u8bc1\u7535\u8111\u65f6\u95f4\uff0c\u8bf7\u5728\u542f\u7528\u524d\u6838\u5bf9\u7f8e\u4e1c\u65f6\u95f4\u3002"},
        {L"Unsaved changes. Check the strategy and click Save strategy before arming.", L"\u6709\u672a\u4fdd\u5b58\u7684\u66f4\u6539\u3002\u8bf7\u6838\u5bf9\u5e76\u4fdd\u5b58\u7b56\u7565\uff0c\u518d\u542f\u7528\u4e0b\u5355\u3002"},
        {L"Strategy changed during startup. Check the saved settings and start again.", L"\u542f\u52a8\u671f\u95f4\u7b56\u7565\u5df2\u6539\u53d8\u3002\u8bf7\u68c0\u67e5\u4fdd\u5b58\u7684\u8bbe\u7f6e\uff0c\u91cd\u65b0\u5f00\u59cb\u3002"},
        {L"Strategy changed. Check the markets and select the DAY route again.", L"\u7b56\u7565\u5df2\u6539\u53d8\u3002\u8bf7\u6838\u5bf9\u5e02\u573a\u5e76\u91cd\u65b0\u9009\u62e9 DAY \u8def\u7531\u3002"},
        {L"Cannot read the symbol blacklist. No order is armed.", L"\u65e0\u6cd5\u8bfb\u53d6\u80a1\u7968\u9ed1\u540d\u5355\uff0c\u672a\u542f\u7528\u4e0b\u5355\u3002"},
        {L"Not armed. Auction exit requires a time sample. Check NTP availability (UDP 123). Verify time sync outside trading with trading programs closed.", L"\u672a\u542f\u7528\u4e0b\u5355\u3002\u7ade\u4ef7\u5e73\u4ed3\u9700\u8981\u65f6\u95f4\u6821\u9a8c\uff0c\u8bf7\u68c0\u67e5 NTP\uff08UDP 123\uff09\u3002\u8bf7\u5728\u4ea4\u6613\u65f6\u6bb5\u5916\u5173\u95ed\u4ea4\u6613\u7a0b\u5e8f\u540e\u6838\u5bf9\u65f6\u95f4\u540c\u6b65\u3002"},
        {L"PPro8 template discovery failed. No order is armed.", L"\u65e0\u6cd5\u8bfb\u53d6 PPro8 \u6a21\u677f\uff0c\u672a\u542f\u7528\u4e0b\u5355\u3002"},
        {L"Cannot run automatic PPro8 template discovery. No order is armed.", L"\u65e0\u6cd5\u542f\u52a8 PPro8 \u6a21\u677f\u68c0\u67e5\uff0c\u672a\u542f\u7528\u4e0b\u5355\u3002"},
        {L"Expected one exact Limit DAY catalog class for the selected route.", L"\u76ee\u5f55\u4e2d\u5fc5\u987b\u6709\u4e14\u4ec5\u6709\u4e00\u4e2a\u4e0e\u6240\u9009\u8def\u7531\u5b8c\u5168\u76f8\u7b26\u7684\u9650\u4ef7 DAY \u7c7b\u522b\u3002"},
        {L"No unique saved route binding for the selected Limit DAY.", L"\u5df2\u4fdd\u5b58\u7684\u8def\u7531\u8bbe\u7f6e\u65e0\u6cd5\u552f\u4e00\u5339\u914d\u6240\u9009\u9650\u4ef7 DAY\u3002"},
        {L"The selected route requires valid saved sides and Reference Side=None.", L"\u6240\u9009\u8def\u7531\u8981\u6c42\u5df2\u4fdd\u5b58\u7684\u59d4\u6258\u65b9\u5411\u6709\u6548\uff0c\u4e14 Reference Side=None\u3002"},
        {L"The selected route requires saved Buy and Sell->Short on the same class.", L"\u6240\u9009\u8def\u7531\u5fc5\u987b\u5728\u540c\u4e00\u59d4\u6258\u7c7b\u522b\u4e0b\u4fdd\u5b58\u4e70\u5165\u548c\u5356\u7a7a\u4e24\u4e2a\u65b9\u5411\u3002"},
        {L"Template market: ", L"\u6a21\u677f\u5e02\u573a\uff1a"},
        {L"Sell", L"\u5356\u51fa"},
        {L"Short", L"\u5356\u7a7a"},
        {L"Maximum shares per order", L"\u6bcf\u7b14\u6700\u5927\u80a1\u6570"},
        {L"Maximum total gross USD", L"\u7d2f\u8ba1\u540d\u4e49\u91d1\u989d\u4e0a\u9650\uff08\u7f8e\u5143\uff09"},
        {L"Enable live", L"\u542f\u7528\u5b9e\u76d8"},
        {L"Real orders", L"\u771f\u5b9e\u59d4\u6258"},
        {L"Stop new orders", L"\u505c\u6b62\u65b0\u5355"},
        {L"Symbol blacklist", L"\u80a1\u7968\u9ed1\u540d\u5355"},
        {L"Symbols", L"\u80a1\u7968\u4ee3\u7801"},
        {L"Save blacklist", L"\u4fdd\u5b58\u9ed1\u540d\u5355"},
        {L"Symbol blacklist saved.", L"\u5df2\u4fdd\u5b58\u80a1\u7968\u9ed1\u540d\u5355\u3002"},
        {L"Edit blacklist...", L"\u7f16\u8f91\u9ed1\u540d\u5355\u002e\u002e\u002e"},
        {L"Edit symbol blacklist", L"\u7f16\u8f91\u80a1\u7968\u9ed1\u540d\u5355"},
        {L"Edit...", L"\u7f16\u8f91\u002e\u002e\u002e"},
        {L"Edit symbol filters", L"\u7f16\u8f91\u4ee3\u7801\u7b5b\u9009"},
        {L"One fragment per line. A match on any line passes.", L"\u6bcf\u884c\u4e00\u4e2a\u4ee3\u7801\u7247\u6bb5\uff0c\u5339\u914d\u4efb\u610f\u4e00\u884c\u5373\u53ef\u3002"},
        {L"Use list", L"\u4f7f\u7528\u5217\u8868"},
        {L"The symbol filter list is too long.", L"\u4ee3\u7801\u7b5b\u9009\u5217\u8868\u8fc7\u957f\u3002"},
        {L"Cannot read the saved blacklist.", L"\u65e0\u6cd5\u8bfb\u53d6\u5df2\u4fdd\u5b58\u7684\u9ed1\u540d\u5355\u3002"},
        {L"Cannot open the blacklist editor.", L"\u65e0\u6cd5\u6253\u5f00\u9ed1\u540d\u5355\u7f16\u8f91\u7a97\u53e3\u3002"},
        {L"The symbol blacklist is too long.", L"\u80a1\u7968\u9ed1\u540d\u5355\u8d85\u51fa\u957f\u5ea6\u4e0a\u9650\u3002"},
        {L"Cancel", L"\u53d6\u6d88"},
        {L"Cannot read the symbol blacklist. No order is armed.", L"\u65e0\u6cd5\u8bfb\u53d6\u80a1\u7968\u9ed1\u540d\u5355\u3002\u672a\u542f\u7528\u4e0b\u5355\u3002"},
        {L"Cannot save the blacklist. Stop any active auto live run and check file access.", L"\u65e0\u6cd5\u4fdd\u5b58\u9ed1\u540d\u5355\u3002\u8bf7\u505c\u6b62\u6b63\u5728\u8fd0\u884c\u7684\u81ea\u52a8\u5b9e\u76d8\uff0c\u5e76\u68c0\u67e5\u6587\u4ef6\u6743\u9650\u3002"},
        {L"Open logs", L"\u6253\u5f00\u65e5\u5fd7"},
        {L"Run activity", L"\u8fd0\u884c\u8bb0\u5f55"},
        {L"CHECKING SETTINGS", L"\u6b63\u5728\u68c0\u67e5\u8bbe\u7f6e"},
        {L"STOPPING", L"\u6b63\u5728\u505c\u6b62"},
        {L"STARTING LIVE", L"\u6b63\u5728\u542f\u52a8\u5b9e\u76d8"},
        {L"ARMED - REAL ORDERS", L"\u5df2\u542f\u7528\uff1a\u771f\u5b9e\u59d4\u6258"},
        {L"STOPPED - CHECK LOG", L"\u5df2\u505c\u6b62\uff0c\u8bf7\u67e5\u770b\u65e5\u5fd7"},
        {L"Select at least one trading window.", L"\u8bf7\u81f3\u5c11\u9009\u62e9\u4e00\u4e2a\u4ea4\u6613\u65f6\u6bb5\u3002"},
        {L"Fill in the highlighted field before requesting a live run.", L"\u8bf7\u5148\u586b\u5199\u5f53\u524d\u9009\u4e2d\u7684\u5b57\u6bb5\u3002"},
        {L"Enter a valid Eastern window (HH:MM:SS-HH:MM:SS), with start before end.", L"\u8bf7\u8f93\u5165\u6709\u6548\u7684\u7f8e\u4e1c\u65f6\u6bb5\uff08HH:MM:SS-HH:MM:SS\uff09\uff0c\u5f00\u59cb\u65f6\u95f4\u5fc5\u987b\u65e9\u4e8e\u7ed3\u675f\u65f6\u95f4\u3002"},
        {L"Validating settings and connecting to local PPro8. No order is armed.", L"\u6b63\u5728\u9a8c\u8bc1\u8bbe\u7f6e\u5e76\u8fde\u63a5\u672c\u673a PPro8\uff0c\u5c1a\u672a\u542f\u7528\u4e0b\u5355\u3002"},
        {L"Cannot start the background runner. No order was armed.", L"\u65e0\u6cd5\u542f\u52a8\u540e\u53f0\u7a0b\u5e8f\uff0c\u672a\u542f\u7528\u4e0b\u5355\u3002"},
        {L"Cannot open the requested file or folder.", L"\u65e0\u6cd5\u6253\u5f00\u6307\u5b9a\u6587\u4ef6\u6216\u6587\u4ef6\u5939\u3002"},
        {L"Cannot open the audit folder.", L"\u65e0\u6cd5\u6253\u5f00\u65e5\u5fd7\u6587\u4ef6\u5939\u3002"},
        {L"Stop requested. In-flight requests may still complete.", L"\u5df2\u8bf7\u6c42\u505c\u6b62\u65b0\u5355\u3002\u5df2\u53d1\u9001\u7684\u8bf7\u6c42\u4ecd\u53ef\u80fd\u5b8c\u6210\u3002"},
        {L"Verify the funding account and templates in PPro8 and stop any other sender on that account.", L"\u8bf7\u5728 PPro8 \u6838\u5bf9\u8d44\u91d1\u8d26\u6237\u53ca\u59d4\u6258\u6a21\u677f\uff0c\u5e76\u505c\u6b62\u8be5\u8d26\u6237\u4e0a\u5176\u4ed6\u81ea\u52a8\u4e0b\u5355\u7a0b\u5e8f\u3002"},
        {L"After arming, eligible orders are submitted automatically.", L"\u542f\u7528\u540e\uff0c\u7b26\u5408\u6761\u4ef6\u7684\u59d4\u6258\u4f1a\u81ea\u52a8\u53d1\u9001\u3002"},
        {L"Earlier activity is available in the audit file.", L"\u66f4\u65e9\u7684\u8fd0\u884c\u8bb0\u5f55\u8bf7\u67e5\u770b\u65e5\u5fd7\u6587\u4ef6\u3002"},
        {L"Saved strategy (*.ini)", L"\u5df2\u4fdd\u5b58\u7684\u7b56\u7565 (*.ini)"},
        {L"All files (*.*)", L"\u6240\u6709\u6587\u4ef6 (*.*)"},
        {L"Text files (*.txt;*.log)", L"\u6587\u672c\u6587\u4ef6 (*.txt;*.log)"},
        {L"DEMO data only. No gateway connection. Orders disabled.", L"\u4ec5\u4f7f\u7528\u6f14\u793a\u6570\u636e\u3002\u672a\u8fde\u63a5\u7f51\u5173\uff0c\u4e5f\u4e0d\u4f1a\u53d1\u9001\u59d4\u6258\u3002"},
        {L"Offline feed file loaded. Historical preview only; orders disabled.", L"\u5df2\u8f7d\u5165\u79bb\u7ebf\u884c\u60c5\u6587\u4ef6\u3002\u4ec5\u9884\u89c8\u5386\u53f2\u6570\u636e\uff0c\u4e0d\u53d1\u9001\u59d4\u6258\u3002"},
        {L"Restored paper attempts require review. Live orders remain disabled.", L"\u8bf7\u590d\u6838\u6062\u590d\u7684\u6a21\u62df\u59d4\u6258\u3002\u5c1a\u672a\u542f\u7528\u5b9e\u76d8\u4e0b\u5355\u3002"},
        {L"ERROR: durable paper runs require built-in Demo data. No ledger attempt recorded.", L"\u9519\u8bef\uff1a\u6a21\u62df\u8d26\u672c\u9700\u8981\u5185\u7f6e\u6f14\u793a\u6570\u636e\uff0c\u672a\u8bb0\u5f55\u59d4\u6258\u5c1d\u8bd5\u3002"},
        {L"ERROR: simulation works only with Demo data, not a PProAPI feed.", L"\u9519\u8bef\uff1a\u4e34\u65f6\u6a21\u62df\u53ea\u80fd\u4f7f\u7528\u6f14\u793a\u6570\u636e\uff0c\u4e0d\u80fd\u4f7f\u7528 PProAPI \u5b9e\u65f6\u884c\u60c5\u3002"},
        {L"ERROR: maximum of 64 preview strategies reached.", L"\u9519\u8bef\uff1a\u6700\u591a\u53ef\u6dfb\u52a0 64 \u4e2a\u7b56\u7565\u3002"},
        {L"ERROR: cannot add strategy.", L"\u9519\u8bef\uff1a\u65e0\u6cd5\u6dfb\u52a0\u7b56\u7565\u3002"},
        {L"ERROR: cannot restore strategy list.", L"\u9519\u8bef\uff1a\u65e0\u6cd5\u6062\u590d\u7b56\u7565\u5217\u8868\u3002"},
        {L"Invalid shares, caps, cushion or order type", L"\u7b56\u7565\u7684\u80a1\u6570\u3001\u59d4\u6258\u7b14\u6570\u4e0a\u9650\u3001\u7f13\u51b2\u6216\u8ba2\u5355\u7c7b\u578b\u65e0\u6548\u3002"},
        {L"Maximum shares per order must be a whole number.", L"\u6bcf\u7b14\u59d4\u6258\u7684\u80a1\u6570\u4e0a\u9650\u5fc5\u987b\u662f\u6574\u6570\u3002"},
        {L"Maximum shares per order must be at least the saved strategy's entry shares.", L"\u6bcf\u7b14\u59d4\u6258\u7684\u80a1\u6570\u4e0a\u9650\u4e0d\u5f97\u4f4e\u4e8e\u5df2\u4fdd\u5b58\u7b56\u7565\u7684\u8fdb\u573a\u80a1\u6570\u3002"},
        {L"Enter a positive order total in USD, up to 10000000000 with at most eight decimals.", L"\u672c\u8f6e\u4e0b\u5355\u603b\u989d\u987b\u5927\u4e8e 0 \u4e14\u4e0d\u8d85\u8fc7 10000000000 \u7f8e\u5143\uff0c\u6700\u591a\u516b\u4f4d\u5c0f\u6570\u3002"},
        {L"Enter a positive trade total in USD, up to 10000000000 with at most eight decimals, or leave blank.", L"\u6210\u4ea4\u603b\u989d\u987b\u5927\u4e8e 0 \u4e14\u4e0d\u8d85\u8fc7 10000000000 \u7f8e\u5143\uff0c\u6700\u591a\u516b\u4f4d\u5c0f\u6570\uff0c\u6216\u7559\u7a7a\u3002"},
        {L"Invalid maximum entry price. Use up to eight decimals, or leave blank.", L"\u6bcf\u80a1\u4e0a\u9650\u65e0\u6548\u3002\u8bf7\u586b\u5199\u6700\u591a\u516b\u4f4d\u5c0f\u6570\u7684\u6b63\u6570\uff0c\u6216\u7559\u7a7a\u3002"},
        {L"Enter a valid closing window (HH:MM:SS-HH:MM:SS), with start before end.", L"\u8bf7\u8f93\u5165\u6709\u6548\u7684\u7f8e\u4e1c\u6536\u76d8\u65f6\u6bb5\uff08HH:MM:SS-HH:MM:SS\uff09\uff0c\u5f00\u59cb\u5fc5\u987b\u65e9\u4e8e\u7ed3\u675f\u3002"},
        {L"The closing window cannot overlap the opening window.", L"\u6536\u76d8\u65f6\u6bb5\u4e0d\u80fd\u4e0e\u5f00\u76d8\u65f6\u6bb5\u91cd\u53e0\u3002"},
        {L"Save the selected strategy before arming", L"\u8bf7\u5148\u4fdd\u5b58\u6240\u9009\u7b56\u7565\uff0c\u518d\u542f\u7528\u5b9e\u76d8\u4e0b\u5355\u3002"},
        {L"The selected Eastern window is not available today.", L"\u6240\u9009\u7f8e\u4e1c\u65f6\u6bb5\u4eca\u5929\u4e0d\u53ef\u7528\u3002"},
        {L"Cannot exclusively bind the local feed port.", L"\u65e0\u6cd5\u72ec\u5360\u672c\u673a\u884c\u60c5\u7aef\u53e3\u3002"},
        {L"AUTO LIVE ARMED. Waiting for the trading window and usable feed.", L"\u5b9e\u76d8\u81ea\u52a8\u4e0b\u5355\u5df2\u542f\u7528\uff0c\u6b63\u5728\u7b49\u5f85\u4ea4\u6613\u65f6\u6bb5\u548c\u53ef\u7528\u884c\u60c5\u3002"},
        {L"Trading window is open. Waiting for eligible IMBALANCE updates.", L"\u4ea4\u6613\u65f6\u6bb5\u5df2\u5f00\u59cb\uff0c\u6b63\u5728\u7b49\u5f85\u7b26\u5408\u6761\u4ef6\u7684\u5931\u8861\u884c\u60c5\u3002"},
        {L"WARNING: PC clock is over 80 ms slow. Quotes more than 100 ms ahead will be rejected.", L"\u8b66\u544a\uff1a\u672c\u673a\u65f6\u949f\u6162\u4e86 80 \u6beb\u79d2\u4ee5\u4e0a\uff0c\u5c06\u62d2\u6536\u8d85\u524d\u8d85\u8fc7 100 \u6beb\u79d2\u7684\u884c\u60c5\u3002"},
        {L"Automatic run stopped on a feed, clock, or audit error.", L"\u884c\u60c5\u3001\u65f6\u949f\u6216\u65e5\u5fd7\u51fa\u9519\uff0c\u81ea\u52a8\u4e0b\u5355\u5df2\u505c\u6b62\u3002"},
        {L"Automatic run ended. Check PPro8 for open orders, fills and positions. No automatic resend or flatten.", L"\u672c\u6b21\u81ea\u52a8\u4e0b\u5355\u5df2\u7ed3\u675f\u3002\u8bf7\u5728 PPro8 \u4e2d\u6838\u5bf9\u672a\u7ed3\u59d4\u6258\u3001\u6210\u4ea4\u4e0e\u6301\u4ed3\u3002\u4e0d\u4f1a\u81ea\u52a8\u91cd\u9001\u6216\u5e73\u4ed3\u3002"},
        {L"Automatic runner failed. Check the audit file and PPro8.", L"\u81ea\u52a8\u4e0b\u5355\u8fd0\u884c\u5931\u8d25\uff0c\u8bf7\u67e5\u770b\u65e5\u5fd7\u53ca PPro8\u3002"},
        {L"Cannot create or flush the trade audit under logs. No new order can be sent.", L"\u65e0\u6cd5\u521b\u5efa\u6216\u5199\u5165\u4ea4\u6613\u65e5\u5fd7\uff0c\u4e0d\u4f1a\u53d1\u9001\u65b0\u5355\u3002"},
        {L"Trade audit write failed. Check PPro8 and the live ledger.", L"\u5199\u5165\u4ea4\u6613\u65e5\u5fd7\u5931\u8d25\uff0c\u8bf7\u6838\u5bf9 PPro8 \u548c\u5b9e\u76d8\u8d26\u672c\u3002"},
        {L"Invalid settings. Check the feed port, Eastern window and limits.", L"\u8bbe\u7f6e\u65e0\u6548\uff0c\u8bf7\u68c0\u67e5\u884c\u60c5\u7aef\u53e3\u3001\u7f8e\u4e1c\u65f6\u6bb5\u53ca\u9650\u989d\u3002"},
        {L"Invalid settings. Check the Eastern windows and limits.", L"\u8bbe\u7f6e\u65e0\u6548\uff0c\u8bf7\u68c0\u67e5\u7f8e\u4e1c\u65f6\u6bb5\u548c\u9650\u989d\u3002"},
        {L"Stop requested, or STOP_AUTO_LIVE is present or cannot be checked.", L"\u6536\u5230\u505c\u6b62\u8bf7\u6c42\uff0c\u6216 STOP_AUTO_LIVE \u6587\u4ef6\u5b58\u5728\u6216\u65e0\u6cd5\u68c0\u67e5\u3002"},
        {L"FILE", L"\u6587\u4ef6"},
    };
    const auto translated = phrases.find(english);
    if (translated != phrases.end()) return std::wstring(translated->second);
    // Preserve raw gateway errors; only unpack the board's own filter validation wrappers.
    for (std::wstring_view prefix : {L"ERROR: settings not saved: ",L"ERROR: "}) {
        if (english.substr(0,prefix.size())!=prefix) continue;
        const auto body=english.substr(prefix.size());
        for (std::wstring_view suffix : {L"; previous filters retained.",L". Current filter may have been applied."}) {
            if (body.size()<=suffix.size() || body.substr(body.size()-suffix.size())!=suffix) continue;
            const auto detail=body.substr(0,body.size()-suffix.size());
            return std::wstring(prefix==L"ERROR: " ? L"\u9519\u8bef\uff1a" : L"\u8bbe\u7f6e\u672a\u4fdd\u5b58\uff1a") + translate_line(detail,false) +
                (suffix.front()==L';' ? L"\uff08\u5df2\u4fdd\u7559\u539f\u7b5b\u9009\u6761\u4ef6\uff09" : L"\uff08\u5f53\u524d\u7b5b\u9009\u6761\u4ef6\u53ef\u80fd\u5df2\u5e94\u7528\uff09");
        }
    }
    // The template probe may omit a final period. Localize recognized diagnostics
    // only, keeping the venue, raw audit records and arbitrary payloads intact.
    if (const auto colon=english.find(L": "); colon!=std::wstring_view::npos) {
        const auto venue=english.substr(0,colon);
        if (venue==L"NASDAQ" || venue==L"NYSE" || venue==L"AMEX") {
            const auto detail=english.substr(colon+2);
            auto found=phrases.find(detail);
            if (found==phrases.end() && !detail.empty() && detail.back()==L'.')
                found=phrases.find(detail.substr(0,detail.size()-1));
            if (found!=phrases.end()) return std::wstring(venue)+L"\uff1a"+std::wstring(found->second);
            if (detail.rfind(L"No unique configured Limit DAY buy/short pair for ",0)==0)
                return std::wstring(venue)+L"\uff1a"+translate_line(detail,false);
            return std::wstring(english);
        }
    }
    if (const auto divider = english.find(L"  /  "); allow_divider && divider != std::wstring_view::npos) {
        const auto lead = phrases.find(english.substr(0, divider));
        if (lead != phrases.end())
            return std::wstring(lead->second) + L"  /  " + translate_line(english.substr(divider + 5), false);
    }

    // Translate only the generated labels, never account IDs or template names.
    const auto slash = english.find(L" / ");
    if (slash != std::wstring_view::npos) {
        const auto venue = english.substr(0,slash);
        if (venue == L"NASDAQ" || venue == L"NYSE" || venue == L"AMEX") {
            const auto detail = english.substr(slash + 3);
            if (detail.substr(0,11) == L"DAY route: ") return std::wstring(venue) + L" / " + translate_line(detail,false);
            auto window = std::wstring(detail);
            if (window.rfind(L"Open  ",0) == 0) window.replace(0,4,L"\u5f00\u76d8");
            if (window.rfind(L"Close  ",0) == 0) window.replace(0,5,L"\u6536\u76d8");
            const auto cap = window.find(L"Max attempts: ");
            if (cap != std::wstring::npos) window.replace(cap,14,L"\u6700\u591a\u5c1d\u8bd5\uff1a");
            return std::wstring(venue) + L" / " + window;
        }
    }
    if (english.rfind(L"Then LOO until ",0)==0 || english.rfind(L"Then LOC until ",0)==0)
        return L"\u968f\u540e "+translate_line(english.substr(5),false);
    if (allow_divider && english.rfind(L"Not armed. ",0)==0 && english.rfind(L"Not armed. auction_exit.ini [",0)!=0)
        return L"\u672a\u542f\u7528\u4e0b\u5355\u3002"+translate_line(english.substr(11),false);
    if (english.rfind(L"NASDAQ ",0)==0 || english.rfind(L"NYSE ",0)==0 || english.rfind(L"AMEX ",0)==0) {
        const auto cutoff=english.find(L" cutoff: ");
        const auto reason=english.find(L". Trading window must exceed the auction exit reserve. No orders armed.");
        if (cutoff!=english.npos && reason!=english.npos && cutoff+9<reason)
            return std::wstring(english.substr(0,cutoff))+L" \u622a\u6b62\uff1a"+std::wstring(english.substr(cutoff+9,reason-cutoff-9))+
                L"\u3002\u4ea4\u6613\u65f6\u6bb5\u987b\u957f\u4e8e\u7ade\u4ef7\u5e73\u4ed3\u9884\u7559\u65f6\u95f4\uff0c\u672a\u542f\u7528\u4e0b\u5355\u3002";
    }
    for (const auto* kind : {L"MOO ",L"LOO ",L"MOC ",L"LOC "}) {
        if (english.substr(0,4) != kind) continue;
        auto line = std::wstring(english);
        if (line.find(L"then until ") == 4) line.replace(4,11,L"\u968f\u540e\u53ef\u7528\u81f3 ");
        else if (line.find(L"until ") == 4) line.replace(4,6,L"\u53ef\u7528\u81f3 ");
        else break;
        if (const auto pos = line.find(L" / Market"); pos != std::wstring::npos)
            line.replace(pos,9,L" / \u5e02\u4ef7");
        if (const auto pos = line.find(L" / CntPx + cushion"); pos != std::wstring::npos)
            line.replace(pos,18,L" / CntPx + \u7f13\u51b2");
        return line;
    }
    constexpr std::pair<std::wstring_view, std::wstring_view> prefixes[]{
        {L"ORDER BUDGET LEFT: ", L"\u5269\u4f59\u4e0b\u5355\u9884\u7b97 / \u603b\u989d\uff1a"},
        {L"ENTRY REJECTED: ", L"\u8fdb\u573a\u62d2\u5355\uff1a"},
        {L"ENTRY SKIPPED: ",L"\u8df3\u8fc7\u8fdb\u573a\uff1a"},
        {L"REJECTION DETAIL: ",L"\u62d2\u5355\u8be6\u60c5\uff1a"},
        {L"UNVERIFIED ENTRY: ",L"\u5f85\u6838\u5bf9\u8fdb\u573a\uff1a"},
        {L"ENTRY STATUS: ", L"\u8fdb\u573a\u72b6\u6001\uff1a"},
        {L"ENTRY FILLS: USD ", L"\u8fdb\u573a\u7d2f\u8ba1\u6210\u4ea4\uff1aUSD "},
        {L"Entry cushion: smaller if both positive: ", L"\u8fdb\u573a\u7f13\u51b2\uff08\u4e24\u9879\u4e3a\u6b63\u65f6\u53d6\u5c0f\uff09\uff1a"},
        {L"Save before arming. Entry uses the smaller cushion when both are positive.",L"\u542f\u52a8\u524d\u8bf7\u4fdd\u5b58\u3002\u8fdb\u573a\u65f6\u5982\u4e24\u9879\u7f13\u51b2\u90fd\u4e3a\u6b63\uff0c\u4f7f\u7528\u8f83\u5c0f\u7684\u4e00\u9879\u3002"},
        {L"Scheduled once: ", L"\u9884\u7ea6\u4e00\u6b21\uff0c\u7f8e\u4e1c\u65f6\u95f4\uff1a"},
        {L"Rechecking scheduled run: ", L"\u6b63\u5728\u91cd\u65b0\u68c0\u67e5\u672c\u6b21\u9884\u7ea6\uff1a"},
        {L"Not scheduled. ", L"\u672a\u9884\u7ea6\u3002"},
        {L"Check the selected windows for ", L"\u8bf7\u6838\u5bf9\u6240\u9009\u4ea4\u6613\u65f6\u6bb5\uff1a"},
        {L"Entry skips (row checks): ",L"\u8df3\u8fc7\u8fdb\u573a\uff08\u6309\u884c\u68c0\u67e5\u6b21\u6570\uff09\uff1a"},
        {L"QUOTE EXPIRED: ",L"\u62a5\u4ef7\u5df2\u8fc7\u671f\uff1a"},
        {L"Another Live installation is open: ", L"\u53e6\u4e00\u4e2a\u5b9e\u76d8\u7a0b\u5e8f\u5df2\u6253\u5f00\uff1a"},
        {L"A legacy sender is open: ", L"\u68c0\u6d4b\u5230\u65e7\u7248\u4e0b\u5355\u7a0b\u5e8f\uff1a"},
        {L"Windows error ", L"Windows \u9519\u8bef "},
        {L"Entry route: ",L"\u8fdb\u573a\u8def\u7531\uff1a"},
        {L"Auction class: ",L"\u7ade\u4ef7\u8fdb\u573a\u7c7b\u522b\uff1a"},
        {L"Exit class: ",L"\u5e73\u4ed3\u7c7b\u522b\uff1a"},
        {L"PPro8 auction: ",L"PPro8 \u7ade\u4ef7\uff1a"},
        {L"PPro8 exits: ",L"PPro8 \u5e73\u4ed3\uff1a"},
        {L"Invalid minimum for ",L"\u4e0b\u9650\u65e0\u6548\uff1a"},
        {L"Invalid maximum for ",L"\u4e0a\u9650\u65e0\u6548\uff1a"},
        {L"Minimum exceeds maximum for ",L"\u4e0b\u9650\u4e0d\u80fd\u5927\u4e8e\u4e0a\u9650\uff1a"},
        {L"Entry window ended at ", L"\u8fdb\u573a\u5df2\u4e8e\u4ee5\u4e0b\u65f6\u95f4\u622a\u6b62\uff1a"},
        {L"Template market: ", L"\u6a21\u677f\u5e02\u573a\uff1a"},
        {L"Cannot arm. Exit setup: [", L"\u65e0\u6cd5\u542f\u7528\u3002\u5e73\u4ed3\u8bbe\u7f6e\uff1a["},
        {L"Not armed. auction_exit.ini [", L"\u672a\u542f\u7528\u3002auction_exit.ini ["},
        {L"Automatic auction exit: ", L"\u81ea\u52a8\u7ade\u4ef7\u5e73\u4ed3\uff1a"},
        {L"Sell long: ", L"\u5356\u51fa\u5e73\u591a\uff1a"},
        {L"Cover short: ", L"\u4e70\u5165\u56de\u8865\uff1a"},
        {L"Order total limit ($), including unfilled orders: ", L"\u4e0b\u5355\u603b\u989d\u4e0a\u9650\uff08\u7f8e\u5143\uff0c\u542b\u672a\u6210\u4ea4\u8ba2\u5355\uff09\uff1a"},
        {L"Price limit per share ($) after cushion: ", L"\u6bcf\u80a1\u4ef7\u683c\u4e0a\u9650\uff08\u7f8e\u5143\uff0c\u542b\u7f13\u51b2\uff09\uff1a"},
        {L"Cushion: larger of ", L"\u7f13\u51b2\u53d6\u8f83\u5927\u503c\uff1a"},
        {L"Volume ", L"\u5931\u8861\u91cf "},
        {L"Top ", L"\u6392\u540d\u524d "},
        {L"Trade limits for entries: total ($) ", L"\u8fdb\u573a\u6210\u4ea4\u4e0a\u9650\uff1a\u603b\u989d\uff08\u7f8e\u5143\uff09"},
        {L"Last entry before ", L"\u6700\u8fdf\u987b\u5728\u6b64\u65f6\u95f4\u524d\u8fdb\u573a\uff1a"},
        {L"No unique configured Limit DAY buy/short pair for ", L"\u9650\u4ef7 DAY \u4e70\u5165\u548c\u5356\u7a7a\u6a21\u677f\u9700\u5404\u6709\u4e00\u4e2a\uff1a"},
        {L"Import failed. ", L"\u5bfc\u5165\u5931\u8d25\u3002"},
        {L"Offline check only. Not armed. ", L"\u4ec5\u79bb\u7ebf\u68c0\u67e5\uff0c\u672a\u542f\u7528\u4e0b\u5355\u3002"},
        {L"ERROR: ", L"\u9519\u8bef\uff1a"},
        {L"Preset ", L"\u65b9\u6848 "},
        {L"Strategy ", L"\u7b56\u7565 "},
        {L"Local PProAPI detected on port ", L"\u5df2\u68c0\u6d4b\u5230\u672c\u673a PProAPI\uff0c\u7aef\u53e3 "},
        {L"Last accepted update ", L"\u6700\u8fd1\u6709\u6548\u66f4\u65b0\u8ddd\u4eca "},
        {L"Stale/stopped/unknown: ", L"\u8fc7\u65f6\uff0f\u505c\u6b62\uff0f\u672a\u77e5\uff1a"},
        {L"Run finished (code ", L"\u672c\u6b21\u8fd0\u884c\u5df2\u7ed3\u675f\uff08\u4ee3\u7801 "},
        {L"Buy: ", L"\u4e70\u5165\u6a21\u677f\uff1a"},
        {L"Use one symbol fragment on line ", L"\u8bf7\u68c0\u67e5\u4ee3\u7801\u7b5b\u9009\u884c\u53f7\uff1a"},
        {L"Short entry: ", L"\u5356\u7a7a\u8fdb\u573a\u6a21\u677f\uff1a"},
        {L"Sell to close long: ", L"\u5356\u51fa\u5e73\u591a\u9650\u4ef7\uff1a"},
        {L"Buy to cover short: ", L"\u4e70\u5165\u56de\u8865\u9650\u4ef7\uff1a"},
        {L"Sell: ", L"\u5356\u51fa\uff0f\u5356\u7a7a\u6a21\u677f\uff1a"},
        {L"Eastern window: ", L"\u7f8e\u4e1c\u65f6\u6bb5\uff1a"},
        {L"Max attempts: ", L"\u6700\u591a\u5c1d\u8bd5\uff1a"},
        {L"Shares per order: ", L"\u6bcf\u7b14\u80a1\u6570\uff1a"},
        {L"Gross cap for this run (USD): ", L"\u672c\u6b21\u540d\u4e49\u603b\u989d\u4e0a\u9650\uff08\u7f8e\u5143\uff09\uff1a"},
        {L"Blacklisted entries: ", L"\u9ed1\u540d\u5355\u6761\u76ee\uff1a"},
        {L"Use one symbol with .NQ, .NY or .AM on line ", L"\u4e0b\u5217\u884c\u987b\u586b\u5199\u4e00\u4e2a\u5e26 .NQ\u3001.NY \u6216 .AM \u540e\u7f00\u7684\u80a1\u7968\u4ee3\u7801\uff1a\u7b2c "},
        {L"Automatic IMBALANCE feed setup failed. No order is armed. ", L"\u81ea\u52a8\u914d\u7f6e\u5931\u8861\u884c\u60c5\u5931\u8d25\uff0c\u5c1a\u672a\u542f\u7528\u4e0b\u5355\u3002"},
        {L"IMBALANCE feed configured on UDP port ", L"\u5df2\u914d\u7f6e\u5931\u8861\u884c\u60c5\uff0cUDP \u7aef\u53e3 "},
        {L"REAL automatic orders for ", L"\u5b9e\u76d8\u81ea\u52a8\u4e0b\u5355\u7528\u6237\uff1a"},
        {L"Cannot open the live ledger: ", L"\u65e0\u6cd5\u6253\u5f00\u5b9e\u76d8\u8d26\u672c\uff1a"},
        {L"No live order armed: ", L"\u672a\u542f\u7528\u5b9e\u76d8\u4e0b\u5355\uff1a"},
        {L"DURABLE PAPER ONLY:", L"\u4ec5\u9650\u6a21\u62df\u8d26\u672c\uff1a"},
        {L"PAPER BLOCKED: ", L"\u6a21\u62df\u8d26\u672c\u5df2\u963b\u6b62\uff1a"},
        {L"SIM ONLY: ", L"\u4ec5\u6a21\u62df\uff1a"},
        {L"UDP ", L"UDP \u7aef\u53e3 "},
        {L"ET  ", L"ET  "},
    };
    for (const auto& entry : prefixes) {
        if (english.substr(0, entry.first.size()) != entry.first) continue;
        std::wstring detail(english.substr(entry.first.size()));
        if (entry.first==L"Invalid minimum for " || entry.first==L"Invalid maximum for " ||
            entry.first==L"Minimum exceeds maximum for ") {
            const auto field=phrases.find(detail);
            if (field!=phrases.end()) detail=field->second;
        }
        // Translate known labels in generated numeric summaries, never template names.
        const auto replace = [&](std::wstring_view from, std::wstring_view to) {
            if (const auto pos = detail.find(from); pos != std::wstring::npos)
                detail.replace(pos, from.size(), to);
        };
        if (entry.first==L"Entry skips (row checks): ") {
            replace(L"budget=",L"\u8d85\u9884\u7b97=");
            replace(L"near expiry=",L"\u5373\u5c06\u8fc7\u671f=");
            replace(L"stale=",L"\u5df2\u8fc7\u671f=");
            replace(L"outside Top N=",L"\u6392\u540d\u5728\u524d N \u540d\u5916=");
            replace(L"rank busy=",L"\u6392\u540d\u66f4\u65b0\u4e2d=");
            replace(L"replaced=",L"\u62a5\u4ef7\u5df2\u66f4\u65b0=");
        }
        if (entry.first==L"QUOTE EXPIRED: " || entry.first==L"ENTRY SKIPPED: ")
            replace(L" / Not sent. Day claim kept. Checking other symbols.",L" / \u672a\u53d1\u9001\u3002\u4fdd\u7559\u5f53\u65e5\u9632\u91cd\u8bb0\u5f55\u3002\u7ee7\u7eed\u68c0\u67e5\u5176\u4ed6\u80a1\u7968\u3002");
        if (entry.first==L"PPro8 exits: " || entry.first==L"PPro8 auction: ") {
            replace(L"Auction selection changed. Refresh the template list and select again.",L"\u7ade\u4ef7\u6a21\u677f\u5df2\u53d8\u5316\uff0c\u8bf7\u91cd\u65b0\u8bfb\u53d6\u5e76\u9009\u62e9\u3002");
            replace(L"Trading window must exceed the auction exit reserve.",L"\u4ea4\u6613\u65f6\u6bb5\u5fc5\u987b\u957f\u4e8e\u9884\u7559\u5e73\u4ed3\u65f6\u95f4\u3002");
            replace(L"No verified PPro8 Sell and Buy pair.",L"\u672a\u627e\u5230\u53ef\u6838\u5b9e\u7684\u666e\u901a\u5356\u51fa\u53ca\u4e70\u56de\u6a21\u677f\u3002");
            replace(L"Check the auction cutoff and trading window.",L"\u8bf7\u6838\u5bf9\u7ade\u4ef7\u622a\u6b62\u65f6\u95f4\u53ca\u4ea4\u6613\u65f6\u6bb5\u3002");
            replace(L"The limit cutoff must be after the market cutoff.",L"\u9650\u4ef7\u622a\u6b62\u65f6\u95f4\u5fc5\u987b\u665a\u4e8e\u5e02\u4ef7\u622a\u6b62\u65f6\u95f4\u3002");
            replace(L"Check both sides, auction type, gateway and destination.",L"\u8bf7\u6838\u5bf9\u65b9\u5411\u3001\u7ade\u4ef7\u7c7b\u578b\u3001\u7f51\u5173\u548c\u76ee\u7684\u5730\u3002");
            replace(L"Select the market and the correct auction types.",L"\u8bf7\u9009\u62e9\u5e02\u573a\u548c\u6b63\u786e\u7684\u7ade\u4ef7\u7c7b\u578b\u3002");
        }
        if (entry.first == L"Cannot arm. Exit setup: [" || entry.first == L"Not armed. auction_exit.ini [") {
            replace(L"Missing:",L"\u7f3a\u5c11\uff1a");
            replace(L"Cannot read auction_exit.ini.",L"\u65e0\u6cd5\u8bfb\u53d6 auction_exit.ini\u3002");
            replace(L"Malformed, duplicate or oversized auction_exit.ini fields.",L"auction_exit.ini \u683c\u5f0f\u6709\u8bef\u3001\u5b57\u6bb5\u91cd\u590d\u6216\u8fc7\u957f\u3002");
            replace(L"Check both template types.",L"\u8bf7\u68c0\u67e5\u4e24\u4e2a\u6a21\u677f\u7684\u7c7b\u578b\u3002");
            replace(L"Select the market and the correct auction types.",L"\u8bf7\u9009\u62e9\u5e02\u573a\u53ca\u5bf9\u5e94\u7684\u7ade\u4ef7\u5355\u7c7b\u578b\u3002");
            replace(L"Check open_sell and open_buy: require matching MOO or LOO.",L"\u8bf7\u68c0\u67e5 open_sell \u548c open_buy\uff0c\u4e24\u4fa7\u987b\u540c\u4e3a MOO \u6216\u540c\u4e3a LOO\u3002");
            replace(L"Check close_sell and close_buy: require matching MOC or LOC.",L"\u8bf7\u68c0\u67e5 close_sell \u548c close_buy\uff0c\u4e24\u4fa7\u987b\u540c\u4e3a MOC \u6216\u540c\u4e3a LOC\u3002");
            replace(L"Check open_cutoff_et:",L"\u8bf7\u68c0\u67e5 open_cutoff_et\uff1a");
            replace(L"Check close_cutoff_et:",L"\u8bf7\u68c0\u67e5 close_cutoff_et\uff1a");
            replace(L" use Eastern HH:MM:SS after window start and no later than auction.",L"\u8bf7\u586b\u7f8e\u4e1c\u65f6\u95f4 HH:MM:SS\uff0c\u987b\u665a\u4e8e\u65f6\u6bb5\u5f00\u59cb\u4e14\u4e0d\u665a\u4e8e\u7ade\u4ef7\u3002");
            replace(L"Check both sides, auction type, gateway and destination.",L"\u8bf7\u6838\u5bf9\u53cc\u5411\u6a21\u677f\u3001\u7ade\u4ef7\u7c7b\u578b\u3001\u7f51\u5173\u548c\u76ee\u7684\u5730\u3002");
            replace(L"The limit cutoff must be after the market cutoff.",L"\u9650\u4ef7\u622a\u6b62\u65f6\u95f4\u5fc5\u987b\u665a\u4e8e\u5e02\u4ef7\u622a\u6b62\u65f6\u95f4\u3002");
        }
        if (entry.first == L"Trade limits for entries: total ($) ") {
            replace(L" / shares ", L" / \u603b\u80a1\u6570 ");
            replace(L" / stocks ", L" / \u4e0d\u540c\u80a1\u7968\u6570 ");
            for (int i = 0; i < 3; ++i) replace(L"off", L"\u4e0d\u9650");
        }
        if (entry.first==L"Price limit per share ($) after cushion: " && detail==L"OFF") detail=L"\u4e0d\u9650";
        if (entry.first==L"Strategy " && detail.find(L" / side ")!=detail.npos) {
            replace(L" / side all",L" / \u5168\u90e8\u65b9\u5411");
            // The filter and the sort key can both be "side".
            replace(L" / side ",L" / \u65b9\u5411 ");
            replace(L" / symbol ",L" / \u80a1\u7968\u4ee3\u7801 ");
            replace(L" / volume ",L" / \u5931\u8861\u91cf ");
            replace(L" / auction ",L" / \u7ade\u4ef7 ");
            replace(L" / continuous ",L" / \u8fde\u7eed\u4ef7 ");
            replace(L" / paired ",L" / \u914d\u5bf9\u91cf ");
            replace(L" / market ",L" / \u5e02\u573a ");
            replace(L" / side ",L" / \u65b9\u5411 ");
            replace(L" DESC",L" \u964d\u5e8f");
            replace(L" ASC",L" \u5347\u5e8f");
        }
        if (entry.first==L"ENTRY STATUS: ") {
            replace(L" / Rejected / ",L" / \u62d2\u5355 / ");
            replace(L" / Cancelled / ",L" / \u5df2\u64a4\u5355 / ");
            replace(L" / Part cancelled / ",L" / \u90e8\u5206\u6210\u4ea4\u540e\u64a4\u5355 / ");
            replace(L" / Filled / ",L" / \u5168\u90e8\u6210\u4ea4 / ");
            replace(L" / Part filled / ",L" / \u90e8\u5206\u6210\u4ea4 / ");
            replace(L" / Awaiting terminal / ",L" / \u7b49\u5f85\u7ec8\u6001 / ");
            replace(L" / Working / ",L" / \u6302\u5355\u4e2d / ");
        }
        if (entry.first==L"UNVERIFIED ENTRY: ")
            replace(L"Check in PPro8. Passive tracking is off.",L"\u88ab\u52a8\u8ddf\u8e2a\u5df2\u505c\u6b62\uff0c\u8bf7\u5728 PPro8 \u6838\u5bf9\u3002");
        if (entry.first==L"ENTRY REJECTED: " || entry.first==L"REJECTION DETAIL: ") {
            replace(L"Checking reason after the window.",L"\u65f6\u6bb5\u7ed3\u675f\u540e\u6838\u5bf9\u539f\u56e0\u3002");
            replace(L"PriceRange - AGGRESSIVE",L"\u4ef7\u683c\u504f\u79bb\u8fc7\u5927 (PriceRange - AGGRESSIVE)");
            replace(L" / order $",L" / \u59d4\u6258 $");
            replace(L" / ref $",L" / \u53c2\u8003 $");
            replace(L" / limit ",L" / \u9650\u5236 ");
            replace(L"Reason unavailable",L"\u672a\u53d6\u5f97\u539f\u56e0");
            replace(L"see PPro8 Blotter",L"\u8bf7\u67e5\u770b PPro8 Blotter");
        }
        if (entry.first==L"ENTRY FILLS: USD ") {
            replace(L" / shares ",L" / \u80a1\u6570 ");
            replace(L" / symbols ",L" / \u80a1\u7968\u6570 ");
        }
        if (entry.first==L"Cushion: larger of " || entry.first==L"Entry cushion: smaller if both positive: ") {
            replace(L"% or $",L"% \u6216 $");
            replace(L" / symbols all",L" / \u5168\u90e8\u80a1\u7968");
            replace(L" / symbols ",L" / \u80a1\u7968\u7b5b\u9009 ");
        }
        if (entry.first==L"Volume ") {
            replace(L" / auction ",L" / \u7ade\u4ef7 ");
            replace(L" / paired ",L" / \u914d\u5bf9\u91cf ");
        }
        if (entry.first==L"Top ") {
            replace(L" / within remaining order budget",L" / \u5728\u5269\u4f59\u4e0b\u5355\u9884\u7b97\u5185\u6392\u540d");
            replace(L" / recent quotes only, lower ranks can move up",L" \u540d / \u53ea\u7528\u6700\u65b0\u884c\u60c5\u6392\u540d\uff0c\u540e\u9762\u7684\u80a1\u7968\u53ef\u9012\u8865");
            replace(L" / include older quotes",L" \u540d / \u65e7\u884c\u60c5\u4e5f\u53c2\u4e0e\u6392\u540d");
            replace(L" / recheck before ordering",L" / \u4e0b\u5355\u524d\u518d\u67e5\u6392\u540d");
            replace(L" / no rank recheck",L" / \u4e0b\u5355\u524d\u4e0d\u518d\u67e5\u6392\u540d");
        }
        if (entry.first == L"Check the selected windows for ") replace(L". Market close: ", L"\uff0c\u6536\u76d8\u65f6\u95f4\uff1a");
        if (entry.first == L"Entry window ended at ") replace(L" ET. Current time: ", L" ET\u3002\u5f53\u524d\u65f6\u95f4\uff1a");
        if (entry.first == L"Last entry before ") {
            replace(L" ET. Exit reserve: ", L" \u7f8e\u4e1c\u65f6\u95f4\uff0c\u9884\u7559\u5e73\u4ed3\u65f6\u95f4\uff1a");
            replace(L"s (no fill guarantee)", L" \u79d2\uff08\u4e0d\u4fdd\u8bc1\u6210\u4ea4\uff09");
        }
        if (entry.first == L"REAL automatic orders for ") replace(L" on local API ", L"\uff0c\u672c\u673a API \u7aef\u53e3 ");
        if (entry.first == L"No unique configured Limit DAY buy/short pair for ") {
            replace(L". Buy=", L"\uff0c\u4e70\u5165=");
            replace(L" Sell->Short=", L"\uff0c\u5356\u7a7a=");
        }
        if(entry.first==L"ET  ") {
            replace(L"Market ET  ",L"\u884c\u60c5\u65f6\u95f4  ");
            replace(L"Received ET  ",L"\u63a5\u6536\u65f6\u95f4  ");
            replace(L"Age  ",L"\u6570\u636e\u5e74\u9f84  ");
        }
        if (entry.first == L"Eastern window: ") replace(L" to ", L" \u81f3 ");
        if (entry.first == L"Cannot open the live ledger: ")
            replace(L". Check other running instances and file access. Do not delete the ledger.",
                    L"\u3002\u8bf7\u68c0\u67e5\u5176\u4ed6\u8fd0\u884c\u5b9e\u4f8b\u548c\u6587\u4ef6\u8bbf\u95ee\u6743\u9650\u3002\u8bf7\u52ff\u5220\u9664\u8d26\u672c\u3002");
        if (entry.first == L"Run finished (code ") replace(L").", L"\uff09\u3002");
        if (entry.first == L"Stale/stopped/unknown: ") {
            replace(L"Malformed: ", L"\u683c\u5f0f\u9519\u8bef\uff1a");
            replace(L"Rejected: ", L"\u5df2\u62d2\u6536\uff1a");
            replace(L"Unknown source: ", L"\u5176\u4e2d\u672a\u77e5\u6765\u6e90\uff1a");
            replace(L"  /  Latest quote by market, before filters. Stale after 5s.",L"  /  \u8d85\u8fc7 5 \u79d2\u89c6\u4e3a\u8fc7\u671f\u3002\u5404\u5e02\u573a\u65f6\u6548\u6309\u7b5b\u9009\u524d\u884c\u60c5\u7edf\u8ba1\u3002");
            replace(L"  /  Arrival age >5s is stale; coverage always unverified", L"  /  \u5230\u8fbe\u8d85\u8fc7 5 \u79d2\u89c6\u4e3a\u8fc7\u65f6\uff1b\u8986\u76d6\u8303\u56f4\u59cb\u7ec8\u672a\u7ecf\u9a8c\u8bc1");
        }
        return std::wstring(entry.second) + detail;
    }
    return std::wstring(english);
}

inline std::wstring translate(std::wstring_view english) {
    if (!simplified_chinese || english.empty()) return std::wstring(english);
    std::wstring result;
    while (!english.empty()) {
        const auto newline = english.find_first_of(L"\r\n");
        result += translate_line(english.substr(0, newline));
        if (newline == std::wstring_view::npos) break;
        const auto resume = english.find_first_not_of(L"\r\n", newline);
        result += english.substr(newline, resume == std::wstring_view::npos ? resume : resume - newline);
        if (resume == std::wstring_view::npos) break;
        english.remove_prefix(resume);
    }
    return result;
}

inline std::wstring translate(std::string_view english) { return translate(widen(english)); }

class Captions {
public:
    void set(HWND control, std::wstring english) {
        if (!control) return;
        const auto current = source_.find(control);
        if (current != source_.end() && current->second == english) return;
        SetWindowTextW(control, translate(english).c_str());
        source_.insert_or_assign(control, std::move(english));
    }

    void refresh() const {
        for (const auto& entry : source_)
            SetWindowTextW(entry.first, translate(entry.second).c_str());
    }

private:
    std::map<HWND, std::wstring> source_;
};

inline LRESULT add_choice(HWND box, std::wstring_view english) {
    const auto value = translate(english);
    return SendMessageW(box, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(value.c_str()));
}

inline void set_choices(HWND box, const std::vector<std::wstring>& names, LRESULT selected) {
    SendMessageW(box, CB_RESETCONTENT, 0, 0);
    for (const auto& name : names) add_choice(box, name);
    SendMessageW(box, CB_SETCURSEL, selected, 0);
}

inline std::wstring file_filter(std::wstring_view description, const wchar_t* pattern) {
    std::wstring result = translate(description);
    result.push_back(L'\0');
    result += pattern;
    result.push_back(L'\0');
    result += translate(L"All files (*.*)");
    result.append(L"\0*.*\0", 5);
    return result;
}

inline int confirm(HWND parent, std::string_view body, std::string_view title, UINT flags) {
    return MessageBoxW(parent, translate(body).c_str(), translate(title).c_str(), flags);
}

inline void draw(HDC dc, std::string_view english, RECT* bounds, UINT flags) {
    const auto value = translate(english);
    DrawTextW(dc, value.c_str(), static_cast<int>(value.size()), bounds, flags);
}

} // namespace panel_language
