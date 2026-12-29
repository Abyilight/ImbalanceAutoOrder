#include "offline_feed.h"
#include "feed_audit.h"
#include <cstdio>

namespace {
int failures = 0;
void check(bool condition, const char* name) {
    if (!condition) { std::printf("FAIL: %s\n", name); ++failures; }
}

bool write_file(const std::wstring& path, const std::string& content) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const bool ok = WriteFile(file, content.data(), static_cast<DWORD>(content.size()),
                              &written, nullptr) && written == content.size() &&
                    FlushFileBuffers(file);
    CloseHandle(file);
    return ok;
}
} // namespace

int main() {
    wchar_t exe[32768] = {};
    const DWORD length = GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
    if (!length || length >= std::size(exe)) return 1;
    const std::wstring name(exe, length);
    const size_t slash = name.find_last_of(L'\\');
    if (slash == std::wstring::npos) return 1;
    const std::wstring path = name.substr(0, slash + 1) + L"offline_feed_test_" +
        std::to_wstring(GetCurrentProcessId()) + L"_" +
        std::to_wstring(GetTickCount64()) + L".txt";
    const std::string content =
        "LocalTime=09:29:00.100,MarketTime=09:29:00.050,Symbol=AAA.NQ,Side=B,"
        "Volume=100,Mmid=Q,AuctionPrice=12.34,PairedVolume=200\r\n"
        "LocalTime=09:29:00.200,MarketTime=09:29:00.150,Symbol=AAA.NQ,Side=S,"
        "Volume=300,Mmid=Q,AuctionPrice=12.35,PairedVolume=400\r\n"
        "Symbol=BBB.NY,Side=B,Volume=250,Mmid=N,AuctionPrice=22.50\r\n";
    std::map<std::string, market::Row> rows;
    std::string error;
    check(offline_feed::parse_lines(content, rows, error) && rows.size() == 2 &&
          rows.at("AAA.NQ").size == 300 && rows.at("AAA.NQ").side == "S",
          "offline updates replace the same symbol");
    const size_t before = rows.size();
    check(!offline_feed::parse_lines(content + "Symbol=BAD.NQ,Side=B\n", rows, error) &&
          rows.size() == before && rows.at("AAA.NQ").size == 300,
          "malformed file cannot partially replace displayed rows");
    check(!offline_feed::parse_lines("\r\n", rows, error) && rows.size() == before,
          "empty feed fails closed");
    check(offline_feed::parse_lines(
              std::string("\xEF\xBB\xBF") +
              "Symbol=BOM.NQ,Side=B,Volume=1,Mmid=Q,AuctionPrice=1\n",
              rows, error) && rows.size() == 1 && rows.at("BOM.NQ").size == 1,
          "UTF-8 BOM feed can be previewed");
    check(write_file(path, content) && offline_feed::load(path, rows, error) &&
          rows.size() == 2 && rows.at("BBB.NY").size == 250,
          "offline file can be read without a gateway");
    market::Filter filter;
    filter.top_n = 1;
    if (rows.count("AAA.NQ") && rows.count("BBB.NY")) {
        check(feed_audit::compare(rows, rows, filter).matches(), "matching normalized captures compare equal");
        auto candidate = rows;
        candidate.at("BBB.NY").paired = 1;
        check(!feed_audit::compare(rows, candidate, filter).matches(),
              "same ranking cannot hide field difference below Top N");
        candidate.at("AAA.NQ").size = 100;
        candidate.at("AAA.NQ").side = "B";
        const auto reordered = feed_audit::compare(rows, candidate, filter);
        check(reordered.reference_top == std::vector<std::string>{"AAA.NQ"} &&
              reordered.candidate_top == std::vector<std::string>{"BBB.NY"} &&
              reordered.different.size() == 2, "comparison finds actual ranking and field drift");
        candidate.erase("AAA.NQ");
        candidate.emplace("EXTRA.NQ", market::Row{"EXTRA.NQ", "B", "Q", 1, {}, {}, {}});
        const auto unequal = feed_audit::compare(rows, candidate, filter);
        check(unequal.missing == std::vector<std::string>{"AAA.NQ"} &&
              unequal.extra == std::vector<std::string>{"EXTRA.NQ"}, "missing and extra symbols reported separately");
    }
    if (!DeleteFileW(path.c_str())) {
        std::printf("FAIL: delete isolated offline feed fixture: %lu\n", GetLastError());
        ++failures;
    }
    std::printf("%s\n", failures ? "OFFLINE FEED TESTS FAILED" : "OFFLINE FEED TESTS PASSED");
    return failures ? 1 : 0;
}
