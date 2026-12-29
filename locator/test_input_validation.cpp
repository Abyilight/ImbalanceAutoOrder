#include "input_validation.h"
#include <cstdio>

int main() {
    int value = 0;
    bool ok = positive_shares("100", value) && value == 100 &&
              positive_shares("2147483647", value) && value == INT_MAX;
    for (const char* s : {"", "0", "-1", "12abc", "1 2", "2147483648"})
        ok = !positive_shares(s, value) && ok;
    for (const char* s : {"0", "0.05", "2"})
        ok = nonnegative_number(s) && ok;
    for (const char* s : {"", ".", "-1", "nan", "inf", "1e999", "1 2", "1.2.3"})
        ok = !nonnegative_number(s) && ok;
    ok = valid_et_time("09:30:00", value) && value == 570 && ok;
    ok = valid_et_time("16:00", value) && value == 960 && ok;
    for (const char* s : {"", "9:30", "24:00", "09:60", "09:30:01", "09:30:00x"})
        ok = !valid_et_time(s, value) && ok;
    std::printf("%s input validation\n", ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
