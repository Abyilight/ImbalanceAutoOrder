# Locator v1.9 | Entry Strategy API v1

[Project](../README.md) / [Locator guide](./README.txt)

**v1.9 is the application version. v1 is the C++17 callback interface.** This guide describes the December 25, 2026 Locator working build. It does not apply to the v1.6 ZIP or to Next.

The strategy selects symbols and share counts. The engine owns the quotes, side, price, route, risk checks and submission. The callback is compiled in; it is not an HTTP endpoint, DLL, external command or script. This build has [no registered trading strategy](./entry_strategy_config.h). Fixed shares remain the default.

| Goal | Start here |
| --- | --- |
| Try a model without sending orders | [Locator](./README.txt) > **Algorithm Preview** |
| Implement a callback | [Types and validation](./entry_strategy.h) / [Registration](./entry_strategy_config.h) / [Offline sample](./entry_strategy_sample.h) |

## 1. Preview the sample

1. Open the main panel (ImbalanceAutoOrder.exe) and select **Algorithm Preview**. The same button is available in each paired settings window. Neither a running Locator nor an engine is required.
2. Choose **Highest imbalance (demo)**. Change **Budget / USD** (at most two decimal places) and **Top N** (1 to 3). The table recalculates the side, imbalance, limit, shares, order value and remaining budget. **Reset** restores $100 and two slots. **Close** or Esc dismisses the preview.
3. In paired settings, **Use algorithm** hides the fixed share count. With no strategy registered, the panel shows **PREVIEW ONLY** and disables the route picker and **Start Algorithm**. Clearing the checkbox restores the manual shares, route and **Start Auto Order**. **That button can start real trading.**

Preview uses three synthetic quotes. It does not read the real list, write trading state, send orders, change entry settings, or start or stop an engine. Trading windows, routing, cushions and automatic flattening are not part of the demo.

### What the default numbers mean

The [console example](./entry_strategy_demo.cpp) and graphical preview use the same sample and validator. The demo ranks by imbalance first, then splits $100 evenly between the first two slots.

| Symbol | Imbalance | Limit | Side | Shares | Order value |
| --- | ---: | ---: | :---: | ---: | ---: |
| SIM2.NQ | 9,000 | $25 | S | 2 | $50 |
| SIM1.NQ | 8,000 | $10 | B | 5 | $50 |
| SIM3.NQ | 1,000 | $4 | S | Not selected | — |

With a budget of $30, each slot receives $15. SIM2.NQ is skipped because one share costs $25. SIM1.NQ gets one share and $20 remains unused. SIM3.NQ does not replace the skipped symbol. This is an interface example, not a trading recommendation.

## 2. Implement and register a strategy

1. Define `std::vector<entry::Pick> my_entries(const entry::Snapshot& market)` in a separate header. Return each selected symbol once as `{full_symbol, positive_share_count}`, in priority order. Omit unwanted rows. **Never use zero shares to skip a row.** An empty vector means wait.
2. Test through `entry::evaluate` with synthetic inputs. The callback runs synchronously on the single snapshot-scanning thread. Its inputs are valid only during that call. Do not retain references, read files, wait on the network, place orders or modify engine state.
3. Once the model and budget are defined, include your header in the [registration file](./entry_strategy_config.h) and replace the empty `installed{}` with the following pattern. The ID accepts 1–32 ASCII letters, digits, underscores or hyphens. Change it when the formula changes. The second parameter is a positive **per-run order budget in cents**, not an amount inferred from the manual share field.

   ```cpp
   // Inside namespace entry. The strategy header supplies the budget and callback.
   inline constexpr Strategy installed{"my-model-v1", my_run_budget_cents, my_entries};
   ```

4. Use [build.ps1](./build.ps1) in an isolated build directory. Rebuild the launcher, settings panel and engine together. Do not mix versions. **Algorithm Preview > Strategy** can now switch between the sample and the installed strategy. The installed model uses its own read-only budget on the same three quotes, not the demo budget or ranking. Preview calls it on the panel thread, so keep it fast and free of side effects. Choosing a preview does not select a live mode.

## 3. Understand the paired controls

- Each new panel starts in fixed-share mode. With **Use algorithm** selected, **Save Settings** stores only shared windows, cushions and flatten settings. It preserves manual shares and route, and does not save the algorithm toggle, its route or preview inputs.
- A registered model requires its own explicit **EDGA ROUT Limit DAY** choice. No new panel inherits the manual route, even if it has the same name. Check the model ID and displayed dollar budget. Only **Start Algorithm** attempts to start the model. The callback determines size; the mode cannot change while the engine runs. Restoring manual mode on a broad list can apply a fixed quantity to every eligible symbol.
- A paired Locator and valid trading window are required. You can leave the full intended universe visible. A strategy may narrow that list but cannot add filtered-out symbols. Unresolved, neutral and invalid-price rows are excluded. Snapshot-only mode, CSV, UDP and the [independent Axiom probe](./axiom_filter_probe.cpp) do not authorize algorithm entries. The picker offers the existing plain Limit DAY buy/sell pair only. There is no automatic route substitution or guarantee of account permission.

## 4. Snapshot reference

| Field | Meaning |
| --- | --- |
| `now`, `window_end` | Local observation and window end in Unix seconds, not exchange timestamps. |
| `remaining_cents` | Unused order budget for this engine run across its windows. Not a fill cap, account balance or budget shared by separate processes. |
| `rows` | Usable candidates sorted by symbol. `symbol` includes the market suffix. The quote determines `side` (B or S). |
| `auction_e8`, `continuous_e8` | Auction price and optional continuous price, in units of $0.00000001. |
| `limit_cents` | Final per-share limit after side, cushion and wire formatting, in cents. Use this value for sizing. |
| `imbalance` | Optional imbalance shares. CIRC is reread roughly every 250 ms, not atomically with SNAP. It cannot establish exchange time or ordering. Offset 0x88 is outside the 135-byte record and is not used for strategy data. |
| `already_attempted` | The engine retains previously attempted rows for ranking only. Do not select them. Other instances are checked through the shared reservation. |

## 5. Validation and failure behavior

| Event | Engine behavior |
| --- | --- |
| Invalid response or exception | Unknown, duplicate or previously attempted symbols, nonpositive shares, sizes above INT_MAX, overspending or exceptions stop new algorithm entries for the run before reserving any part of that response. No fallback to 100 shares. Previously queued or sent orders are not automatically canceled. |
| Quote or list changes | The [engine](./imbalance_order.cpp) rereads selected quotes and the authorized list. It will not apply stale sizing after a row or list revision changes, a decision expires or a window closes. Earlier enqueues are not reversed. List age does not prove quote freshness. |
| Conflicting quotes | In both modes, more than one actionable B/S quote for the same full symbol excludes it, even across different source suffixes. The engine checks again before reservation. An unattempted symbol can return when the conflict clears; existing claims remain. |
| Queue and budget | Enqueue attempts follow pick order; parallel submitters do not guarantee arrival order. Only a successful enqueue spends budget. Rejection, uncertainty or a later block does not refund it. If the queue is full before reservation, the next scan can reconsider the symbol. |
| Later omission | Dropping a symbol from subsequent picks is not a cancellation. Daily deduplication, manual review, dispatch checks, no resend, tracking and flatten rules still apply. |
| Halt or repeated price floor | The settings panel reads complete log events from the current launch. A log over 32 KiB or a later list update cannot hide **Algorithm halted**. The $0.01 floor remains in force; repeated floor messages during algorithm scanning are logged at most once every five seconds. |

**Paired launch:** With `--follow-created`, supply exactly one `--shares` option followed by a separate positive integer or `algo:<id>:<budget_cents>` argument. Missing or combined arguments, unknown options, absent strategies, ID or budget mismatches, and mixed order sources block startup.

**Windows:** Enter Eastern time in the panel. The engine receives local time as `HH:MM:SS-HH:MM:SS`, separated by semicolons for multiple windows. Midnight crossings are allowed. Invalid syntax, out-of-range times, equal endpoints, empty segments or a repeated `--window` invalidate the entire set. Algorithm mode cannot omit the window.

## 6. Offline checks

| Scope | Fixture |
| --- | --- |
| Panel | [Intercepted launch calls](./test_entry_panel.cpp) |
| Engine | [Synthetic rows and intercepted network functions](./test_entry_strategy.cpp) |
| Pair ownership | [Two simulated Locators](./test_multi_locator.ps1) |
| Conflict and recovery | [Collision simulation](./test_locator_conflict.ps1) |

Use a clean build copy. The integration scripts build private fixtures in a new directory under `build/` and use loopback ports other than 8080. Do not deploy the test executables. These tests do not verify a live account, quote age, templates, fills or end-to-end latency.
