# 安全檢查與發佈資訊 20261223_125048

## 發佈檔
| 項目 | 值 |
|---|---|
| 檔名 | `CardDavTool_x64.exe`（375,024 bytes） |
| 版本 | `20261223_125048`（FileVersion 數值 `2026.1223.1250.48`） |
| 產品 / 公司 | `Thunderbird CardDAV Tool` / `CardDAV Tool` |
| 簽章 | 自簽 `CN=CardDAV Tool`，指紋 `A31878E85F4DE8E26E3B4B0906A4F9F89DB33D47`，SHA256 |
| 時間戳記 | DigiCert |
| SHA-256 | `C1688573400BD91B19EA0D74E083816B64F38B21CC70ED233C273AAB989DB0D4` |

## 木馬行為檢查：未發現
- 範圍：閱讀 `src/main.cpp` 全文、`dumpbin /dependents` 與 `/imports`、exe 內 URL 字串。
- 相依 DLL 僅系統元件（USER32、GDI32、COMCTL32、COMDLG32、SHELL32、ole32、gdiplus、ADVAPI32、KERNEL32）。
- 無網路、啟動外部程式、行程注入、鍵盤側錄相關匯入。
- `LoadLibraryExW`、`GetProcAddress`、`IsDebuggerPresent`：原始碼未直接呼叫，推定來自靜態連結的 CRT。
- URL 僅有時間戳記憑證內的 DigiCert 位址。
- 不讀寫密碼，不碰 `key4.db`、`logins.json`。
- 寫入範圍：Thunderbird `prefs.js`（先備份）、exe 同目錄 `CardDAVConfig.xml`、郵件目錄 `D:\Thunderbird-MailBOX\`。
- 開機自動啟動（`HKCU\...\Run`）與排程程式碼仍在原始碼中，但介面沒有入口可觸發。

## 限制
- 防毒掃描**未執行**：建置機的 Microsoft Defender 已停用。部署前請用端點防毒（例如 ApexOne）掃描。
- 靜態檢查不等於完整的惡意程式分析。
