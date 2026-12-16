# Thunderbird CardDAV 匯出／匯入工具

C++17 + 原生 Win32 小工具：讀取本機 Thunderbird（115 / 128 ESR 以上）的 CardDAV 通訊錄設定，匯出為 XML，再在另一台電腦寫入 `prefs.js`。不處理密碼（密碼由 Thunderbird 首次同步時詢問）。

## 功能
- GUI：讀取、匯出 XML、載入 XML、寫入。
- CLI：`CardDavTool_x64.exe /import [XML路徑] [/profile 資料夾] [/y]`
  - 結束碼：0 成功、1 參數錯誤、2 XML 無效、3 找不到 Profile、4 Thunderbird 執行中、5 已有設定且未加 `/y`、6 寫入失敗。
- 寫入前自動備份 `prefs.js.yyyyMMddHHmmss.bak`，保留原行尾，輸出無 BOM UTF-8。

## 寫入的 `prefs.js` 鍵
`ldap_2.servers.<id>.` 底下：`dirType`(102)、`description`、`carddav.url`、`carddav.username`、`carddav.syncinterval`、`filename`、`uid`。

## 編譯
1. 準備資產（需 `D:\AI-Prg\WRAP-logo.png`，或改 `tools\setup-assets.ps1` 的來源路徑）：
   `powershell -ExecutionPolicy Bypass -File tools\setup-assets.ps1`
2. MSVC（x64 Native Tools Command Prompt）：`build-msvc.bat`
3. MinGW-w64：`build-mingw.bat`（需先用 `g++ -dumpspecs` 產生拿掉 `default-manifest.o` 的 `nomanifest.specs`）

## 簽章
`tools\sign.ps1`：`-Pfx`、`-Thumbprint` 或 `-SelfSigned`。自簽憑證需由管理員信任；未簽章或新編譯的檔案可能被防毒（例如 ApexOne）判為可疑。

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
