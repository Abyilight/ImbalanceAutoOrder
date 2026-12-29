# ImbalanceAutoOrder

兩套 Windows x64 工具，用於觀察美股開盤、收盤的買賣失衡行情，並透過 PPro8 的本機 API 處理委託。**Locator** 沿用 PPro8 的篩選清單；**Next** 有獨立看板，不需要開啟 Locator。

Windows C++17 tools for US equity auction imbalances. Choose the original Locator workflow or Next's independent market board. **Development builds, tested offline only. Both can place real orders.**

> [!WARNING]
> **這兩套程式都能送出真實委託，尚未經實盤驗證。** Locator 的 **Start Auto Order** 和 Next 的 **Enable live** 不是預覽。Next 按一次即授權該輪下單，沒有第二次確認；停止或關閉 Next 不會自動撤單或平倉。收到受理訊息不等於成交，結果不明時不要重送。

## 選擇版本

| 版本 | 適用情境 | 文件與原始碼 |
| --- | --- | --- |
| **Locator v1.9** | 以 PPro8 原版 Locator 顯示的股票為範圍。可用合成行情預覽選股和股數計算，預設未註冊實盤算法。 | [操作手冊](./locator/README.txt) · [策略介面](./locator/ENTRY_STRATEGY.md) · [原始碼](./locator/) |
| **Next 2.13.4-dev R64** | 獨立行情看板，兩段開盤和兩段收盤時窗可分別選方案。進場使用 Limit DAY 或 IOC；MOO、LOO、MOC、LOC 僅用於平倉。 | [操作手冊](./next/START_HERE.txt) · [原始碼](./next/) |

**[下載 Windows x64 開發版與 SHA-256 校驗檔](https://github.com/Abyilight/ImbalanceAutoOrder/releases/tag/next-r64-locator-v1.9)**。在 Assets 選擇對應的 ZIP；GitHub 自動產生的 **Source code** 是原始碼，不含執行檔。PPro8 終端、行情訂閱和帳戶權限不隨附。

請完整解壓至新的本機資料夾，不要覆蓋現有安裝、混用版本或讓多份程式同時操作同一帳戶。新資料夾不會自動沿用原本的黑名單與全部設定。不要刪除或搬移既有的交易帳本和每日防重紀錄。

## 先離線查看

- **Locator**：開啟主面板，選 **Algorithm Preview**。範例只使用三筆合成行情，不需要啟動下單引擎。
- **Next**：直接開啟套件內的 `Live\ImbalanceCatalog.exe` 瀏覽離線目錄。目錄不是目前帳戶的可用路由清單，也不是交易授權。

## 從原始碼建置

使用 Windows x64、Windows PowerShell、Visual Studio 2022 Build Tools（MSVC C++ x64）及 Windows 10 SDK。腳本預期使用預設安裝路徑。在**獨立的原始碼副本**中，從倉庫根目錄執行所需版本的指令：

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\locator\build.ps1
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\next\build.ps1
```

成功時會顯示 `BUILD OK`。輸出位於各自的原始碼目錄，建置目錄不是可直接部署的套件。

- [Locator 建置腳本](./locator/build.ps1) 編譯主面板、設定視窗、引擎及離線範例。可執行 `.\locator\entry_strategy_demo.exe` 查看合成資料的計算結果。整合測試使用[模擬程式](./locator/fixtures/)及獨立測試目錄。
- [Next 建置腳本](./next/build.ps1) 會執行離線檢查，包括模擬回覆、行情回放、訂單狀態與防重測試。實盤主程式和同次建置的輔助程式必須配套使用。

測試只使用隔離環境及模擬閘道，切勿連接實盤端口 8080。回報問題時請用合成資料重現，不要上傳帳戶資訊、鍵盤設定、原始交易回覆、帳本或日誌。
