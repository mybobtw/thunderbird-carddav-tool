# Thunderbird CardDAV 匯出／匯入工具

C++17 + 原生 Win32 小工具：讀取本機 Thunderbird（115 / 128 ESR 以上）的 CardDAV 通訊錄設定，匯出為 XML，再在另一台電腦寫入 `prefs.js`。不處理密碼（密碼由 Thunderbird 首次同步時詢問）。

## 功能
- GUI 兩個頁籤：「郵件帳號」（POP3 + SMTP，預設顯示）、「通訊錄」（讀取、匯出 XML、載入 XML、寫入）。
- CLI：
  ```
  CardDavTool_x64.exe /import [XML路徑] [/profile 資料夾] [/y]
  CardDavTool_x64.exe /export [/profile 資料夾]
  CardDavTool_x64.exe /mail [/user 名稱] [/email 地址] [/profile 資料夾]
  ```
  結束碼：0 成功、1 參數錯誤、2 XML 無效或無資料、3 找不到 Profile、4 Thunderbird 執行中、5 已有設定且未加 `/y`、6 寫入失敗。
- 寫入前自動備份 `prefs.js.yyyyMMddHHmmss.bak`，保留原行尾，輸出無 BOM UTF-8。
- 詳細說明：[docs/features.md](docs/features.md)、安全檢查：[docs/security-check.md](docs/security-check.md)。

## 目錄
| 路徑 | 內容 |
|---|---|
| `src\` | 原始碼 |
| `docs\` | 文件 |
| `build\` | 建置輸出（不納入版控） |
| `Assets\` | 圖示資產 |
| `tools\` | 簽章與資產腳本 |

## 寫入的 `prefs.js` 鍵
`ldap_2.servers.<id>.` 底下：`dirType`(102)、`description`、`carddav.url`、`carddav.username`、`carddav.syncinterval`、`filename`、`uid`。

## 編譯
MSVC x64（x64 Native Tools Command Prompt for VS）：
```
.\build-msvc.bat
```
輸出：`build\CardDavTool_x64.exe`。版本號為建置時間 `YYYYMMDD_HHMMSS`（檔案版本數值欄為 `YYYY.MMDD.HHMM.SS`）。

圖示資產在 `Assets\`（`app.ico`、`logo.png` 為成品，直接納入版控；改 `logo.svg` 後需自行用繪圖工具重新輸出）。

本專案不使用 PowerShell。

## 簽章
需要 Windows SDK 的 `signtool`（x64 Native Tools Command Prompt for VS）與 `CurrentUser\My` 內的程式碼簽署憑證：
```cmd
tools\sign.bat <指紋> [時間戳記伺服器URL]
```
`.pfx` 檔請先匯入憑證存放區（`certutil -user -importpfx cert.pfx`）。發佈版為自簽憑證（`CN=CardDAV Tool`）加 DigiCert 時間戳記；未受信任的電腦會顯示簽章不受信任，可能被防毒（例如 ApexOne）判為可疑。下載後請比對 Release 附的 SHA-256：
```cmd
certutil -hashfile build\CardDavTool_x64.exe SHA256
```

## XML 格式
```xml
<CardDAVConfig>
  <Books>
    <Book>
      <Description>名稱</Description>
      <ServerUrl>https://example.com/carddav/</ServerUrl>
      <Username>user</Username>
      <SyncIntervalMinutes>30</SyncIntervalMinutes>
    </Book>
  </Books>
</CardDAVConfig>
```
