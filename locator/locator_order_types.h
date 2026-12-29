#pragma once

// Shared by the settings dropdown and the engine's algorithm mode check.
static constexpr const char* ROUTE_LABELS[] = {
    "LOO ImbalanceOnly OnOpen",
    "LOC ImbalanceOnly DAY",
    "EDGA ROUT Limit DAY",
};
static constexpr const char* ROUTE_NAMES_BUY[] = {
    "NSDQ Buy NSDQ LOO ImbalanceOnly OnOpen",
    "NSDQ Buy NSDQ LOC ImbalanceOnly DAY",
    "EDGA Buy ROUT Limit DAY",
};
static constexpr const char* ROUTE_NAMES_SELL[] = {
    "NSDQ Sell->Short NSDQ LOO ImbalanceOnly OnOpen",
    "NSDQ Sell->Short NSDQ LOC ImbalanceOnly DAY",
    "EDGA Sell->Short ROUT Limit DAY",
};
static constexpr int kLocatorLimitDay = 2;
