#include "preview_config.h"
#include <cstdio>

static int failures = 0;
static void check(bool result, const char* message) {
    if (!result) { std::printf("FAIL: %s\n", message); ++failures; }
}

int main() {
    wchar_t exe[32768] = {};
    const DWORD size = GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
    if (size == 0 || size >= std::size(exe)) {
        std::printf("FAIL: cannot locate test executable\n");
        return 1;
    }
    const std::wstring directory(exe, size);
    const size_t slash = directory.find_last_of(L'\\');
    if (slash == std::wstring::npos) {
        std::printf("FAIL: cannot locate test directory\n");
        return 1;
    }
    const std::wstring path = directory.substr(0, slash + 1) + L"preview_settings_test_" +
                              std::to_wstring(GetCurrentProcessId()) + L"_" +
                              std::to_wstring(GetTickCount64()) + L".ini";
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
        std::printf("FAIL: test settings path already exists\n");
        return 1;
    }
    preview_config::Config config;
    std::string error;
    preview_config::Config loaded;
    check(preview_config::load(path, loaded, error) == preview_config::LoadResult::missing,
          "missing settings are distinguished from errors");
    config.strategies.resize(2);
    config.selected = 1;
    config.opening_cap = 2;
    config.closing_cap = 7;
    config.strategies[0].filter.symbol = "brk/a\r\n abc.nq ";
    config.strategies[0].filter.side = "S";
    config.strategies[0].filter.market = "NYSE";
    config.strategies[0].bounds[2] = "11.25";
    config.strategies[0].bounds[3] = "17.5";
    config.strategies[0].shares = "250";
    config.strategies[1].filter.sort = market::Sort::paired;
    config.strategies[1].filter.descending = false;
    config.strategies[1].filter.top_n = 3;
    config.strategies[1].pct = "2.5";
    config.strategies[1].route = 2;
    check(preview_config::save(path, config, error), "settings saved");
    check(preview_config::load(path, loaded, error) == preview_config::LoadResult::loaded &&
          loaded.selected == 1 && loaded.strategies.size() == 2 &&
          loaded.opening_cap == 2 && loaded.closing_cap == 7 &&
          loaded.strategies[0].filter.symbol == "BRK/A\nABC.NQ" &&
          market::symbol_contains_any("BRK/A.NY", loaded.strategies[0].filter.symbol) &&
          market::symbol_contains_any("ABC.NQ", loaded.strategies[0].filter.symbol) &&
          !market::symbol_contains_any("ABC.NY", loaded.strategies[0].filter.symbol) &&
          loaded.strategies[0].filter.auction.min &&
          *loaded.strategies[0].filter.auction.min == 11.25 &&
          loaded.strategies[1].filter.sort == market::Sort::paired &&
          !loaded.strategies[1].filter.descending && loaded.strategies[1].route == 2,
          "multiple strategies and shared caps round-trip");
    auto invalid = config;
    check(loaded.strategies[1].filter.market.empty(), "old Q/N encoding is not silently made tradable");
    for (unsigned mask = 1; mask <= 15; ++mask) {
        auto many = config;
        many.strategies[1].filter.market = market::selection_name(mask);
        check(preview_config::decode(preview_config::encode(many), loaded, error) &&
              loaded.strategies[0].filter.market == "NYSE" &&
              loaded.strategies[1].filter.market == many.strategies[1].filter.market,
              "market combinations round-trip per preset");
    }
    for (const auto* bad : {"+NYSE", "NYSE+", "NASDAQ+NASDAQ", "NASDAQ+NYSE+OTHER", "NYSE+NASDAQ", " "}) {
        invalid.strategies[1].filter.market = bad;
        check(!preview_config::decode(preview_config::encode(invalid), loaded, error), "reject ambiguous market setting");
    }
    invalid = config;
    invalid.strategies[0].pct = "100";
    check(!preview_config::save(path,invalid,error), "reject dangerous cushion before replacing saved preset");
    invalid = config;
    invalid.strategies[0].bounds[2] = "30";
    check(!preview_config::save(path, invalid, error), "invalid range is rejected");
    check(preview_config::load(path, loaded, error) == preview_config::LoadResult::loaded &&
          loaded.strategies[0].bounds[2] == "11.25",
          "failed validation preserves previous settings");
    invalid = config;
    invalid.strategies[0].shares = "0";
    check(!preview_config::save(path, invalid, error), "zero shares are rejected");
    check(!preview_config::decode("IMBALANCE_PREVIEW_SETTINGS 1\n1 0 1 1\n", loaded, error),
          "truncated settings are rejected");
    check(!preview_config::decode(preview_config::encode(config) + "unexpected", loaded, error),
          "trailing data are rejected");
    check(!preview_config::save(path + L"\\missing\\settings.ini", config, error),
          "write failures are reported");
    if (!DeleteFileW(path.c_str())) {
        std::printf("FAIL: could not remove test file: %lu\n", GetLastError());
        ++failures;
    }
    std::printf("%s\n", failures ? "SETTINGS TESTS FAILED" : "SETTINGS TESTS PASSED");
    return failures ? 1 : 0;
}
