# 功能說明（v 以建置時間戳記 YYYYMMDD_HHMMSS 為版本號）

## 介面
- 全域字型 14px。頁籤、標籤、按鈕採不同色彩：藍=讀取/儲存、綠=匯出、橘=載入/立即執行、紅=寫入、灰=瀏覽；頁籤「通訊錄」藍、「排程與自動啟動」橘；標籤依區塊分色。
- 頁籤順序：「郵件帳號」（最左、預設顯示）、「通訊錄」。「排程與自動啟動」頁籤已依需求移除，排程不再可用。
- 「通訊錄」頁籤：讀取本機 Thunderbird CardDAV、匯出/載入 XML、寫入本機（寫入前備份 prefs.js）。
- 頁籤二「排程與自動啟動」：每日/每週指定時間自動執行「匯出」或「匯入」；可勾選匯入時覆寫。

## 郵件帳號（最左頁籤）
- 使用者名稱預設為 Windows 登入帳號；電子郵件預設 `<使用者>@<POP 主機去掉第一層>`（可改）。
- 預設 POP3：`ms.wra.gov.tw` 995 SSL/TLS；SMTP：`ms.wra.gov.tw` 587 STARTTLS；驗證：普通密碼。伺服器、Port、安全性可改。
- 郵件儲存目錄固定為 `D:\Thunderbird-MailBOX\WRAP-<使用者名稱>`（不存在會建立）；mbox 儲存、保留於伺服器 3 天、每 10 分鐘檢查。
- 同主機+同帳號重複寫入只會更新，不會新增重複帳號。不寫入密碼。
- 需先手動執行 Thunderbird 一次產生 Profile；啟動時及寫入時若沒有 Profile 會提醒。

## 系統匣與自動啟動
- 排程啟用時，按視窗關閉鈕會縮到系統匣繼續待命；系統匣右鍵選單：顯示視窗 / 立即執行排程工作 / 離開。
- 「隨 Windows 開機自動啟動」寫入 `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`，啟動參數 `/tray`，啟動後直接隱藏。
- 單一執行個體：重複啟動只會叫出既有視窗。
- 排程設定存於 `HKCU\Software\CardDavTool`。排程時若 Thunderbird 正在執行，匯入會中止並於下個週期同一時間點（20 秒內）重試，不記錄為已執行。

## 環境檢查
啟動時檢查 Thunderbird 是否安裝與設定檔資料夾是否存在；缺少時彈出提示，並提供安裝指令
`winget install --id Mozilla.Thunderbird -e`（可複製到剪貼簿）。

## 命令列
```
CardDavTool_x64.exe /import [XML路徑] [/profile 設定檔資料夾] [/y]
CardDavTool_x64.exe /export [/profile 設定檔資料夾]
CardDavTool_x64.exe /tray
```
結束碼：0 成功、1 參數錯誤、2 XML 無效或無資料、3 找不到 Profile、4 Thunderbird 執行中、5 已有設定且未加 /y、6 寫入失敗。

## 建置與簽章
- `build-msvc.bat`（x64 Native Tools Command Prompt for VS）：產生 `version.h`（時間戳記版本）、編譯資源與主程式（MSVC、x64、/MT）。
- `tools\sign.ps1`：Authenticode 簽章（SHA256）。正式發佈請改用正式程式碼簽章憑證，自簽憑證僅供內部測試。
