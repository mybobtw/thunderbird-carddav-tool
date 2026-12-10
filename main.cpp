// Thunderbird CardDAV 匯出/匯入工具 (C++17 / Win32)
// 密碼以 PBKDF2-HMAC-SHA256 + AES-256-CBC (CNG) 加密，跨機可解；不碰 key4.db / logins.json。
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <algorithm>
using std::min;
using std::max;
#include <gdiplus.h>
#include <string>
#include <vector>
#include <map>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <cstring>
#include "resource.h"

#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "gdiplus.lib")

using std::wstring;
using std::string;
using std::vector;
typedef vector<BYTE> Bytes;

// ============================ 資料模型 ============================
struct Book {
    wstring desc, url, user;
    int sync = 30;
};
struct Entry { wstring id; Book b; };   // 本機 prefs.js 內既有項目

// ============================ 字串 / 編碼 ============================
static wstring Utf8ToWide(const string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}
static string WideToUtf8(const wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}

// ---- XML 跳脫 / 還原 ----
static wstring XmlEsc(const wstring& s) {
    wstring o;
    for (wchar_t c : s) {
        switch (c) {
        case L'&': o += L"&amp;"; break; case L'<': o += L"&lt;"; break; case L'>': o += L"&gt;"; break;
        case L'"': o += L"&quot;"; break; case L'\'': o += L"&apos;"; break; default: o += c;
        }
    }
    return o;
}
static wstring XmlUnesc(const wstring& s) {
    wstring o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] != L'&') { o += s[i]; continue; }
        size_t e = s.find(L';', i);
        if (e == wstring::npos || e - i > 10) { o += s[i]; continue; }
        wstring n = s.substr(i + 1, e - i - 1);
        if (n == L"amp") o += L'&'; else if (n == L"lt") o += L'<'; else if (n == L"gt") o += L'>';
        else if (n == L"quot") o += L'"'; else if (n == L"apos") o += L'\'';
        else if (n.size() > 1 && n[0] == L'#') {
            unsigned long cp = (n[1] == L'x' || n[1] == L'X') ? wcstoul(n.c_str() + 2, nullptr, 16) : wcstoul(n.c_str() + 1, nullptr, 10);
            if (cp > 0xFFFF) { cp -= 0x10000; o += (wchar_t)(0xD800 + (cp >> 10)); o += (wchar_t)(0xDC00 + (cp & 0x3FF)); }
            else o += (wchar_t)cp;
        } else { o += s[i]; continue; }
        i = e;
    }
    return o;
}
// 取 <name>…</name> 內文；找不到回傳空字串
static wstring XmlTag(const wstring& blk, const wstring& name) {
    size_t a = blk.find(L"<" + name + L">");
    if (a == wstring::npos) return L"";
    a += name.size() + 2;
    size_t b = blk.find(L"</" + name + L">", a);
    return b == wstring::npos ? L"" : XmlUnesc(blk.substr(a, b - a));
}

// ============================ 檔案 / 系統 ============================
static bool ReadAll(const wstring& p, string& out) {
    HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz; GetFileSizeEx(h, &sz);
    out.assign((size_t)sz.QuadPart, '\0');
    DWORD rd = 0; bool ok = out.empty() || ReadFile(h, &out[0], (DWORD)out.size(), &rd, nullptr);
    CloseHandle(h);
    if (out.size() >= 3 && (BYTE)out[0] == 0xEF && (BYTE)out[1] == 0xBB && (BYTE)out[2] == 0xBF) out.erase(0, 3);
    return ok;
}
static bool WriteAll(const wstring& p, const string& data) {
    HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0; bool ok = data.empty() || WriteFile(h, data.data(), (DWORD)data.size(), &wr, nullptr);
    CloseHandle(h);
    return ok && wr == data.size();
}
static bool Exists(const wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

// 以 GetModuleFileNameW 取得 exe 所在資料夾
static wstring ExeDir() {
    wchar_t b[MAX_PATH * 2]; GetModuleFileNameW(nullptr, b, MAX_PATH * 2);
    wstring s = b; return s.substr(0, s.find_last_of(L'\\'));
}
static wstring ConfigPath() { return ExeDir() + L"\\CardDAVConfig.xml"; }

static wstring TbRoot() {                       // %APPDATA%\Thunderbird
    wchar_t b[MAX_PATH]; SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, b);
    return wstring(b) + L"\\Thunderbird";
}
static vector<wstring> FindProfiles() {
    vector<wstring> r; wstring dir = TbRoot() + L"\\Profiles";
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return r;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && fd.cFileName[0] != L'.') {
            wstring p = dir + L"\\" + fd.cFileName;
            if (Exists(p + L"\\prefs.js")) r.push_back(p);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return r;
}
static wstring Lower(wstring s) { for (auto& c : s) c = (wchar_t)towlower(c); return s; }
static vector<wstring> SplitLines(const wstring& t) {
    vector<wstring> r; size_t i = 0;
    while (i <= t.size()) {
        size_t e = t.find(L'\n', i); if (e == wstring::npos) e = t.size();
        wstring l = t.substr(i, e - i); if (!l.empty() && l.back() == L'\r') l.pop_back();
        r.push_back(l); i = e + 1;
    }
    return r;
}
// 以 profiles.ini 找預設 Profile 在 list 中的索引；找不到回 0
static int PickDefault(const vector<wstring>& list) {
    string raw; if (!ReadAll(TbRoot() + L"\\profiles.ini", raw)) return 0;
    wstring sec, installDef, flagDef, curPath; bool curDefault = false;
    auto flush = [&] { if (sec.rfind(L"Profile", 0) == 0 && curDefault && flagDef.empty()) flagDef = curPath; curDefault = false; curPath.clear(); };
    for (auto& l : SplitLines(Utf8ToWide(raw))) {
        if (!l.empty() && l[0] == L'[') { flush(); sec = l.substr(1, l.find(L']') - 1); continue; }
        size_t eq = l.find(L'='); if (eq == wstring::npos) continue;
        wstring k = l.substr(0, eq), v = l.substr(eq + 1);
        if (sec.rfind(L"Install", 0) == 0 && k == L"Default" && installDef.empty()) installDef = v;
        if (sec.rfind(L"Profile", 0) == 0) { if (k == L"Path") curPath = v; if (k == L"Default" && v == L"1") curDefault = true; }
    }
    flush();
    wstring rel = !installDef.empty() ? installDef : flagDef;
    if (rel.empty()) return 0;
    for (auto& c : rel) if (c == L'/') c = L'\\';
    wstring full = Lower(rel.find(L':') != wstring::npos ? rel : TbRoot() + L"\\" + rel);
    for (size_t i = 0; i < list.size(); i++) if (Lower(list[i]) == full) return (int)i;
    return 0;
}

static bool TbRunning() {
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (s == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe; pe.dwSize = sizeof(pe); bool f = false;
    for (BOOL ok = Process32FirstW(s, &pe); ok; ok = Process32NextW(s, &pe))
        if (_wcsicmp(pe.szExeFile, L"thunderbird.exe") == 0) { f = true; break; }
    CloseHandle(s);
    return f;
}

// ============================ prefs.js 讀寫 ============================
static const wchar_t* P = L"ldap_2.servers.";

static bool ParsePref(const wstring& line, wstring& key, wstring& raw) {
    size_t i = line.find_first_not_of(L" \t");
    if (i == wstring::npos || line.compare(i, 11, L"user_pref(\"") != 0) return false;
    i += 11; size_t q = line.find(L'"', i); if (q == wstring::npos) return false;
    key = line.substr(i, q - i);
    size_t c = line.find(L',', q); size_t e = line.rfind(L");"); if (c == wstring::npos || e == wstring::npos || e < c) return false;
    size_t s = line.find_first_not_of(L" \t", c + 1);
    raw = s == wstring::npos || s > e ? L"" : line.substr(s, e - s);
    return true;
}
// 去引號並還原 \uXXXX（中文）、\\、\" 等跳脫
static wstring Unquote(const wstring& raw) {
    if (raw.size() < 2 || raw[0] != L'"' || raw.back() != L'"') return raw;
    wstring o;
    for (size_t i = 1; i + 1 < raw.size(); i++) {
        wchar_t c = raw[i];
        if (c != L'\\' || i + 2 >= raw.size() + 0) { o += c; continue; }
        wchar_t n = raw[++i];
        if (n == L'u' && i + 4 < raw.size()) { o += (wchar_t)wcstoul(raw.substr(i + 1, 4).c_str(), nullptr, 16); i += 4; }
        else if (n == L'x' && i + 2 < raw.size()) { o += (wchar_t)wcstoul(raw.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; }
        else if (n == L'n') o += L'\n'; else if (n == L't') o += L'\t'; else if (n == L'r') o += L'\r';
        else o += n;
    }
    return o;
}
static wstring Quote(const wstring& s) {
    wstring o = L"\"";
    for (wchar_t c : s) { if (c == L'\\' || c == L'"') o += L'\\'; o += c; }
    return o + L"\"";
}
static bool LoadPrefs(const wstring& profile, vector<wstring>& lines) {
    string raw; if (!ReadAll(profile + L"\\prefs.js", raw)) return false;
    lines = SplitLines(Utf8ToWide(raw));
    while (!lines.empty() && lines.back().empty()) lines.pop_back();
    return true;
}
// 解析所有 CardDAV：dirType==102 或含 carddav.url
static vector<Entry> ParseCardDav(const vector<wstring>& lines) {
    vector<wstring> order; std::map<wstring, std::map<wstring, wstring>> m;
    size_t pl = wcslen(P);
    for (auto& l : lines) {
        wstring k, r; if (!ParsePref(l, k, r) || k.compare(0, pl, P) != 0) continue;
        wstring rest = k.substr(pl); size_t d = rest.find(L'.'); if (d == wstring::npos) continue;
        wstring id = rest.substr(0, d);
        if (!m.count(id)) order.push_back(id);
        m[id][rest.substr(d + 1)] = Unquote(r);
    }
    vector<Entry> res;
    for (auto& id : order) {
        auto& kv = m[id];
        if (kv[L"dirType"] != L"102" && !kv.count(L"carddav.url")) continue;
        Entry e; e.id = id; e.b.desc = kv[L"description"]; e.b.url = kv[L"carddav.url"]; e.b.user = kv[L"carddav.username"];
        e.b.sync = kv.count(L"carddav.syncinterval") ? _wtoi(kv[L"carddav.syncinterval"].c_str()) : 30;
        res.push_back(e);
    }
    return res;
}
static wstring TrimSlash(wstring s) { while (!s.empty() && s.back() == L'/') s.pop_back(); return s; }
static const Entry* FindMatch(const vector<Entry>& ex, const Book& b) {
    for (auto& e : ex) if (_wcsicmp(TrimSlash(e.b.url).c_str(), TrimSlash(b.url).c_str()) == 0) return &e;
    for (auto& e : ex) if (_wcsicmp(e.b.desc.c_str(), b.desc.c_str()) == 0) return &e;
    return nullptr;
}
static wstring NewId(const vector<wstring>& lines, const wstring& desc) {
    wstring leaf;
    for (wchar_t c : desc) if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') || c == L'_') leaf += c;
    if (leaf.empty()) leaf = L"carddav";
    wstring id = leaf; int n = 0;
    auto used = [&](const wstring& i) { wstring t = L"\"" + wstring(P) + i + L"."; for (auto& l : lines) if (l.find(t) != wstring::npos) return true; return false; };
    while (used(id)) id = leaf + L"_" + std::to_wstring(++n);
    return id;
}
static wstring NewUuid() {
    Bytes b(16); { GUID g; CoCreateGuid(&g); memcpy(b.data(), &g, 16); } b[6] = (b[6] & 0x0F) | 0x40; b[8] = (b[8] & 0x3F) | 0x80;
    wchar_t s[40]; _snwprintf(s, 40, L"%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
        b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
    return s;
}
static wstring NewDbName(const wstring& profile, const vector<wstring>& lines) {
    for (int n = 1;; n++) {
        wstring f = L"abook-" + std::to_wstring(n) + L".sqlite", t = L"\"" + f + L"\"";
        bool used = Exists(profile + L"\\" + f);
        for (auto& l : lines) if (!used && l.find(t) != wstring::npos) used = true;
        if (!used) return f;
    }
}
// 備份 → 更新/新增 → 無 BOM UTF-8 寫回。回傳錯誤訊息（空=成功），bak 回傳備份路徑
static wstring ApplyBooks(const wstring& profile, const vector<Book>& books, wstring& bak) {
    vector<wstring> lines; if (!LoadPrefs(profile, lines)) return L"無法讀取 prefs.js";
    bool crlf = false; { string rawp; if (ReadAll(profile + L"\\prefs.js", rawp)) crlf = rawp.find("\r\n") != string::npos; }
    SYSTEMTIME t; GetLocalTime(&t); wchar_t ts[32];
    _snwprintf(ts, 32, L"%04d%02d%02d%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    wstring path = profile + L"\\prefs.js"; bak = path + L"." + ts + L".bak";
    if (!CopyFileW(path.c_str(), bak.c_str(), TRUE)) return L"備份失敗（備份檔已存在或無權限）";

    for (auto& b : books) {
        vector<Entry> ex = ParseCardDav(lines);
        const Entry* m = FindMatch(ex, b);
        wstring id = m ? m->id : NewId(lines, b.desc);
        wstring pre = wstring(P) + id + L".";
        auto idxOf = [&](const wstring& key) -> int {
            for (size_t i = 0; i < lines.size(); i++) { wstring k, r; if (ParsePref(lines[i], k, r) && k == key) return (int)i; }
            return -1;
        };
        auto set = [&](const wstring& key, const wstring& raw) {
            wstring full = pre + key, nl = L"user_pref(\"" + full + L"\", " + raw + L");";
            int i = idxOf(full); if (i >= 0) lines[i] = nl; else lines.push_back(nl);
        };
        set(L"dirType", L"102");
        set(L"description", Quote(b.desc));
        set(L"carddav.url", Quote(b.url));
        set(L"carddav.username", Quote(b.user));
        set(L"carddav.syncinterval", std::to_wstring(b.sync));
        if (idxOf(pre + L"filename") < 0) set(L"filename", Quote(NewDbName(profile, lines)));
        if (idxOf(pre + L"uid") < 0) set(L"uid", Quote(NewUuid()));
    }
    wstring all; for (auto& l : lines) all += l + (crlf ? L"\r\n" : L"\n");   // 保留原檔行尾
    if (!WriteAll(path, WideToUtf8(all))) return L"寫入 prefs.js 失敗";   // WideToUtf8 不含 BOM
    return L"";
}

// ============================ UI ============================
enum {
    ID_PROFILE = 1001, ID_BROWSE, ID_STATUS, ID_LIST,
    ID_READ, ID_EXPORT, ID_LOAD, ID_WRITE, ID_LOG, ID_TITLE
};

static HINSTANCE g_inst; static HWND g_wnd, g_list;
static vector<Book> g_books; static vector<wstring> g_profiles;
static bool g_populating = false;
static HFONT g_font, g_fontBig;
static Gdiplus::Bitmap* g_logo = nullptr; static IStream* g_logoStream = nullptr;

static wstring GetText(int id) {
    HWND h = GetDlgItem(g_wnd, id); int n = GetWindowTextLengthW(h);
    wstring s(n + 1, L'\0'); GetWindowTextW(h, &s[0], n + 1); s.resize(n); return s;
}
static void SetText(int id, const wstring& s) { SetWindowTextW(GetDlgItem(g_wnd, id), s.c_str()); }
static void Log(const wstring& s) {
    HWND h = GetDlgItem(g_wnd, ID_LOG); SYSTEMTIME t; GetLocalTime(&t); wchar_t ts[16];
    _snwprintf(ts, 16, L"[%02d:%02d:%02d] ", t.wHour, t.wMinute, t.wSecond);
    SendMessageW(h, EM_SETSEL, (WPARAM)-1, (LPARAM)-1);
    SendMessageW(h, EM_REPLACESEL, FALSE, (LPARAM)(wstring(ts) + s + L"\r\n").c_str());
}
static void Warn(const wstring& s) { MessageBoxW(g_wnd, s.c_str(), L"提示", MB_OK | MB_ICONWARNING); }

static wstring CurProfile() {
    int i = (int)SendDlgItemMessageW(g_wnd, ID_PROFILE, CB_GETCURSEL, 0, 0);
    if (i < 0) return L"";
    wchar_t b[MAX_PATH * 2] = {}; SendDlgItemMessageW(g_wnd, ID_PROFILE, CB_GETLBTEXT, i, (LPARAM)b); return b;
}
static void RefreshStatus() {
    wstring p = CurProfile(), t; vector<wstring> lines;
    if (p.empty() || !LoadPrefs(p, lines)) t = L"（找不到 prefs.js）";
    else {
        auto ex = ParseCardDav(lines);
        if (ex.empty()) t = L"目前未設定 CardDAV";
        for (size_t i = 0; i < ex.size(); i++) t += (i ? L"\r\n" : L"") + ex[i].b.desc + L"  /  " + ex[i].b.url + L"  /  " + ex[i].b.user;
    }
    SetText(ID_STATUS, t);
}
static void Populate(bool checked) {
    g_populating = true; ListView_DeleteAllItems(g_list);
    for (size_t i = 0; i < g_books.size(); i++) {
        auto& b = g_books[i]; LVITEMW it = {}; it.mask = LVIF_TEXT; it.iItem = (int)i; it.pszText = (LPWSTR)b.desc.c_str();
        ListView_InsertItem(g_list, &it);
        ListView_SetItemText(g_list, (int)i, 1, (LPWSTR)b.url.c_str());
        ListView_SetItemText(g_list, (int)i, 2, (LPWSTR)b.user.c_str());
        wstring s = std::to_wstring(b.sync); ListView_SetItemText(g_list, (int)i, 3, (LPWSTR)s.c_str());
        ListView_SetCheckState(g_list, (int)i, checked);
    }
    g_populating = false;
}
static vector<Book> Checked() {
    vector<Book> r;
    for (size_t i = 0; i < g_books.size(); i++) if (ListView_GetCheckState(g_list, (int)i)) r.push_back(g_books[i]);
    return r;
}
static bool Validate(const vector<Book>& v) {
    if (v.empty()) { Warn(L"請至少勾選一筆通訊錄"); return false; }
    for (auto& b : v) {
        if (b.desc.empty()) { Warn(L"顯示名稱不可空白：" + b.url); return false; }
        if (b.url.compare(0, 7, L"http://") != 0 && b.url.compare(0, 8, L"https://") != 0) { Warn(L"網址須以 http:// 或 https:// 開頭：" + b.url); return false; }
    }
    return true;
}

// ---- 匯出 / 載入 XML（不含密碼、不加密）----
static void ExportXml() {
    auto v = Checked(); if (!Validate(v)) return;
    wstring x = L"<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n<CardDAVConfig>\r\n  <Books>\r\n";
    for (auto& b : v)
        x += L"    <Book>\r\n      <Description>" + XmlEsc(b.desc) + L"</Description>\r\n      <ServerUrl>" + XmlEsc(b.url) +
             L"</ServerUrl>\r\n      <Username>" + XmlEsc(b.user) + L"</Username>\r\n      <SyncIntervalMinutes>" + std::to_wstring(b.sync) +
             L"</SyncIntervalMinutes>\r\n    </Book>\r\n";
    x += L"  </Books>\r\n</CardDAVConfig>\r\n";
    if (WriteAll(ConfigPath(), WideToUtf8(x))) Log(L"已匯出 " + std::to_wstring(v.size()) + L" 筆 → " + ConfigPath());
    else Log(L"匯出失敗：" + ConfigPath());
}
// silent=true：啟動自動載入，不跳視窗
static bool ParseXml(const wstring& path, vector<Book>& books) {
    string raw; if (!ReadAll(path, raw)) return false;
    wstring x = Utf8ToWide(raw);
    for (size_t pos = 0;;) {
        size_t a = x.find(L"<Book>", pos); if (a == wstring::npos) break;
        size_t e = x.find(L"</Book>", a); if (e == wstring::npos) break;
        wstring blk = x.substr(a, e - a); pos = e + 7;
        Book b; b.desc = XmlTag(blk, L"Description"); b.url = XmlTag(blk, L"ServerUrl"); b.user = XmlTag(blk, L"Username");
        int n = _wtoi(XmlTag(blk, L"SyncIntervalMinutes").c_str()); b.sync = n < 0 ? 30 : n;
        books.push_back(b);
    }
    return true;
}
static void LoadXml(const wstring& path, bool silent) {
    vector<Book> books;
    if (!ParseXml(path, books)) { if (!silent) Warn(L"無法讀取檔案"); return; }
    if (books.empty()) { if (!silent) Warn(L"XML 內找不到通訊錄"); return; }
    g_books = books; Populate(true);
    Log(L"已載入 " + std::to_wstring(books.size()) + L" 筆：" + path);
}
static void ActionLoad() {
    wchar_t f[MAX_PATH] = {}; wstring dir = ExeDir();
    OPENFILENAMEW o = {}; o.lStructSize = sizeof(o); o.hwndOwner = g_wnd; o.lpstrFile = f; o.nMaxFile = MAX_PATH;
    o.lpstrFilter = L"XML (*.xml)\0*.xml\0\0"; o.lpstrInitialDir = dir.c_str(); o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (GetOpenFileNameW(&o)) LoadXml(f, false);
}

// ---- 讀取 / 寫入 Thunderbird ----
static void ActionRead() {
    vector<wstring> lines; wstring p = CurProfile();
    if (p.empty() || !LoadPrefs(p, lines)) { Warn(L"找不到 prefs.js，請選擇設定檔"); return; }
    auto ex = ParseCardDav(lines);
    if (ex.empty()) { Log(L"此設定檔沒有 CardDAV。"); return; }
    g_books.clear(); for (auto& e : ex) g_books.push_back(e.b);
    Populate(true); Log(L"已讀取 " + std::to_wstring(ex.size()) + L" 筆（密碼不在 Thunderbird 設定檔中，不處理）。");
}
static void ActionWrite() {
    auto v = Checked(); if (!Validate(v)) return;
    wstring p = CurProfile(); vector<wstring> lines;
    if (p.empty() || !LoadPrefs(p, lines)) { Warn(L"設定檔路徑無效（找不到 prefs.js）"); return; }
    if (TbRunning()) { MessageBoxW(g_wnd, L"偵測到 thunderbird.exe 正在執行。請先關閉 Thunderbird 再寫入。", L"Thunderbird 執行中", MB_OK | MB_ICONSTOP); return; }
    auto ex = ParseCardDav(lines);
    if (!ex.empty()) {
        wstring m = L"目標電腦已存在 CardDAV 設定：\n\n";
        for (auto& e : ex) m += L"• " + e.b.desc + L"\n  " + e.b.url + L"\n";
        m += L"\n目標電腦已存在 CardDAV 設定，是否覆寫（Overwrite）現有設定？";
        if (MessageBoxW(g_wnd, m.c_str(), L"覆寫確認", MB_YESNO | MB_ICONWARNING) != IDYES) { Log(L"使用者取消，未寫入。"); return; }
    }
    wstring bak, err = ApplyBooks(p, v, bak);
    if (!err.empty()) { Log(L"寫入失敗：" + err); return; }
    Log(L"已備份：" + bak); Log(L"已寫入 " + std::to_wstring(v.size()) + L" 筆。開啟 Thunderbird 後於首次同步輸入密碼。");
    RefreshStatus();
}


static void ActionBrowse() {
    BROWSEINFOW bi = {}; bi.hwndOwner = g_wnd; bi.lpszTitle = L"選擇 Thunderbird 設定檔資料夾（含 prefs.js）"; bi.ulFlags = BIF_NEWDIALOGSTYLE | BIF_RETURNONLYFSDIRS;
    LPITEMIDLIST pi = SHBrowseForFolderW(&bi); if (!pi) return;
    wchar_t b[MAX_PATH]; if (SHGetPathFromIDListW(pi, b)) {
        if (!Exists(wstring(b) + L"\\prefs.js")) Warn(L"此資料夾沒有 prefs.js");
        else {
            LRESULT i = SendDlgItemMessageW(g_wnd, ID_PROFILE, CB_FINDSTRINGEXACT, -1, (LPARAM)b);
            if (i == CB_ERR) i = SendDlgItemMessageW(g_wnd, ID_PROFILE, CB_ADDSTRING, 0, (LPARAM)b);
            SendDlgItemMessageW(g_wnd, ID_PROFILE, CB_SETCURSEL, i, 0); RefreshStatus();
        }
    }
    CoTaskMemFree(pi);
}

// ---- 內嵌 PNG → GDI+ ----
static void LoadLogo() {
    HRSRC r = FindResourceW(g_inst, MAKEINTRESOURCEW(IDB_LOGO), RT_RCDATA); if (!r) return;
    HGLOBAL lr = LoadResource(g_inst, r); DWORD sz = SizeofResource(g_inst, r); void* d = LockResource(lr); if (!d) return;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, sz); memcpy(GlobalLock(g), d, sz); GlobalUnlock(g);
    if (SUCCEEDED(CreateStreamOnHGlobal(g, TRUE, &g_logoStream))) g_logo = Gdiplus::Bitmap::FromStream(g_logoStream);
}

static HWND Mk(const wchar_t* cls, const wchar_t* txt, DWORD st, int x, int y, int w, int h, int id, DWORD ex = 0) {
    return CreateWindowExW(ex, cls, txt, WS_CHILD | WS_VISIBLE | st, x, y, w, h, g_wnd, (HMENU)(INT_PTR)id, g_inst, nullptr);
}
#define LBL(t, x, y, w) Mk(L"STATIC", t, 0, x, y + 3, w, 20, -1)
#define BTN(t, x, y, w, id) Mk(WC_BUTTONW, t, WS_TABSTOP | BS_OWNERDRAW, x, y, w, 28, id)
#define EDT(x, y, w, id, extra) Mk(WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL | extra, x, y, w, 24, id, WS_EX_CLIENTEDGE)

static void CreateUi() {
    HWND t = Mk(L"STATIC", L"CardDAV 通訊錄：匯出與匯入", 0, 190, 22, 500, 30, ID_TITLE); SendMessageW(t, WM_SETFONT, (WPARAM)g_fontBig, TRUE);
    LBL(L"Thunderbird 設定檔", 16, 76, 120);
    Mk(WC_COMBOBOXW, L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, 140, 76, 600, 300, ID_PROFILE);
    BTN(L"瀏覽資料夾…", 750, 75, 94, ID_BROWSE);
    LBL(L"此設定檔現有的 CardDAV（名稱 / 網址 / 帳號）", 16, 110, 400);
    Mk(WC_EDITW, L"", ES_MULTILINE | ES_READONLY | WS_VSCROLL | ES_AUTOVSCROLL, 16, 134, 828, 96, ID_STATUS, WS_EX_CLIENTEDGE);

    g_list = Mk(WC_LISTVIEWW, L"", WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS, 16, 240, 828, 250, ID_LIST, WS_EX_CLIENTEDGE);
    ListView_SetExtendedListViewStyle(g_list, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
    const wchar_t* cn[] = { L"顯示名稱 Description", L"伺服器網址 Server URL", L"帳號 Username", L"同步(分)" }; int cw[] = { 190, 360, 170, 80 };
    for (int i = 0; i < 4; i++) { LVCOLUMNW c = {}; c.mask = LVCF_TEXT | LVCF_WIDTH; c.pszText = (LPWSTR)cn[i]; c.cx = cw[i]; ListView_InsertColumn(g_list, i, &c); }

    BTN(L"從本機 Thunderbird 讀取", 16, 502, 200, ID_READ); BTN(L"匯出成 XML", 224, 502, 130, ID_EXPORT);
    BTN(L"載入 XML", 362, 502, 130, ID_LOAD); BTN(L"寫入至本機 Thunderbird", 500, 502, 200, ID_WRITE);
    Mk(WC_EDITW, L"", ES_MULTILINE | ES_READONLY | WS_VSCROLL | ES_AUTOVSCROLL, 16, 542, 828, 160, ID_LOG, WS_EX_CLIENTEDGE);

    auto setf = [](HWND h, LPARAM) -> BOOL { if (h != GetDlgItem(g_wnd, ID_TITLE)) SendMessageW(h, WM_SETFONT, (WPARAM)g_font, TRUE); return TRUE; };
    EnumChildWindows(g_wnd, setf, 0);

    g_profiles = FindProfiles();
    for (auto& p : g_profiles) SendDlgItemMessageW(g_wnd, ID_PROFILE, CB_ADDSTRING, 0, (LPARAM)p.c_str());
    if (!g_profiles.empty()) SendDlgItemMessageW(g_wnd, ID_PROFILE, CB_SETCURSEL, PickDefault(g_profiles), 0);
    RefreshStatus();
    if (Exists(ConfigPath())) LoadXml(ConfigPath(), true);   // 啟動自動載入
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CREATE: g_wnd = h; CreateUi(); return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        if (g_logo) {
            Gdiplus::Graphics g(dc); g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            float bw = (float)g_logo->GetWidth(), bh = (float)g_logo->GetHeight(), s = min(160.f / bw, 56.f / bh);
            g.DrawImage(g_logo, 16.f, 8.f, bw * s, bh * s);   // 等比縮放
        }
        EndPaint(h, &ps); return 0;
    }
    case WM_DRAWITEM: {
        // 自繪按鈕：依功能上色（藍=讀取、綠=匯出、橘=載入、紅=寫入、灰=瀏覽）
        DRAWITEMSTRUCT* d = (DRAWITEMSTRUCT*)l;
        if (d->CtlType != ODT_BUTTON) break;
        COLORREF c;
        switch (d->CtlID) {
        case ID_READ: c = RGB(0x1E, 0x6F, 0xD9); break;
        case ID_EXPORT: c = RGB(0x2E, 0x9E, 0x4F); break;
        case ID_LOAD: c = RGB(0xE0, 0x82, 0x1A); break;
        case ID_WRITE: c = RGB(0xC8, 0x3A, 0x3A); break;
        default: c = RGB(0x6B, 0x72, 0x80);
        }
        bool down = (d->itemState & ODS_SELECTED) != 0, focus = (d->itemState & ODS_FOCUS) != 0;
        auto sh = [](COLORREF x, int k) { return RGB(max(0, min(255, (int)GetRValue(x) + k)), max(0, min(255, (int)GetGValue(x) + k)), max(0, min(255, (int)GetBValue(x) + k))); };
        HBRUSH br = CreateSolidBrush(down ? sh(c, -30) : c); FillRect(d->hDC, &d->rcItem, br); DeleteObject(br);
        HBRUSH fr = CreateSolidBrush(sh(c, -50)); FrameRect(d->hDC, &d->rcItem, fr); DeleteObject(fr);
        wchar_t t[128]; GetWindowTextW(d->hwndItem, t, 128);
        SetBkMode(d->hDC, TRANSPARENT); SetTextColor(d->hDC, RGB(255, 255, 255));
        HGDIOBJ of = SelectObject(d->hDC, g_font);
        RECT r = d->rcItem; if (down) OffsetRect(&r, 1, 1);
        DrawTextW(d->hDC, t, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(d->hDC, of);
        if (focus) { RECT f = d->rcItem; InflateRect(&f, -3, -3); DrawFocusRect(d->hDC, &f); }
        return TRUE;
    }
    case WM_COMMAND: {        int id = LOWORD(w), ev = HIWORD(w);
        if (id == ID_PROFILE && ev == CBN_SELCHANGE) { RefreshStatus(); return 0; }
        if (ev != BN_CLICKED) return 0;
        int sel = ListView_GetNextItem(g_list, -1, LVNI_SELECTED);
        switch (id) {
        case ID_BROWSE: ActionBrowse(); break;
        case ID_READ: ActionRead(); break;
        case ID_EXPORT: ExportXml(); break;
        case ID_LOAD: ActionLoad(); break;
        case ID_WRITE: ActionWrite(); break;
        }
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// ============================ 命令列模式 ============================
// 用法：CardDavTool.exe /import [XML路徑] [/profile 設定檔資料夾] [/y]
//   不給 XML 路徑：用 exe 同目錄的 CardDAVConfig.xml；不給 /profile：用 profiles.ini 的預設 Profile
//   /y：目標已有 CardDAV 時直接覆寫（沿用原識別碼）；不給則中止
// 結束碼：0 成功 1 參數錯誤 2 XML 無法讀取或無資料 3 找不到 Profile 4 Thunderbird 執行中 5 已有設定且未加 /y 6 寫入失敗
static void CliOut(const wstring& s) {
    HANDLE o = GetStdHandle(STD_OUTPUT_HANDLE); if (!o || o == INVALID_HANDLE_VALUE) return;
    wstring t = s + L"\r\n"; DWORD n = 0;
    if (GetConsoleMode(o, &n)) WriteConsoleW(o, t.c_str(), (DWORD)t.size(), &n, nullptr);
    else { string u = WideToUtf8(t); WriteFile(o, u.data(), (DWORD)u.size(), &n, nullptr); }   // 導向檔案/管線時輸出 UTF-8
}
static int RunCli(int argc, wchar_t** argv) {
    wstring xml, profile; bool yes = false, imp = false;
    for (int i = 1; i < argc; i++) {
        wstring a = argv[i]; size_t k = 0; while (k < a.size() && (a[k] == L'/' || a[k] == L'-')) k++;
        wstring o = Lower(a.substr(k));
        if (k == 0) { xml = a; continue; }
        if (o == L"import") imp = true;
        else if (o == L"y" || o == L"yes") yes = true;
        else if (o == L"profile" && i + 1 < argc) profile = argv[++i];
        else if (o == L"xml" && i + 1 < argc) xml = argv[++i];
        else { CliOut(L"用法：CardDavTool.exe /import [XML路徑] [/profile 設定檔資料夾] [/y]"); return 1; }
    }
    if (!imp) { CliOut(L"用法：CardDavTool.exe /import [XML路徑] [/profile 設定檔資料夾] [/y]"); return 1; }
    if (xml.empty()) xml = ConfigPath();
    vector<Book> books;
    if (!ParseXml(xml, books) || books.empty()) { CliOut(L"錯誤：無法讀取 XML 或內容無通訊錄：" + xml); return 2; }
    for (auto& b : books)
        if (b.desc.empty() || (b.url.compare(0, 7, L"http://") != 0 && b.url.compare(0, 8, L"https://") != 0)) { CliOut(L"錯誤：XML 內有無效項目（名稱空白或網址非 http/https）：" + b.url); return 2; }
    if (profile.empty()) { auto l = FindProfiles(); if (!l.empty()) profile = l[PickDefault(l)]; }
    while (!profile.empty() && profile.back() == L'\\') profile.pop_back();
    vector<wstring> lines;
    if (profile.empty() || !LoadPrefs(profile, lines)) { CliOut(L"錯誤：找不到 Thunderbird 設定檔（prefs.js）：" + profile); return 3; }
    if (TbRunning()) { CliOut(L"錯誤：thunderbird.exe 正在執行，請先關閉。"); return 4; }
    auto ex = ParseCardDav(lines);
    if (!ex.empty() && !yes) {
        CliOut(L"目標已存在 CardDAV 設定：");
        for (auto& e : ex) CliOut(L"  " + e.b.desc + L"  " + e.b.url);
        CliOut(L"未寫入。若要覆寫請加 /y。"); return 5;
    }
    wstring bak, err = ApplyBooks(profile, books, bak);
    if (!err.empty()) { CliOut(L"錯誤：" + err); return 6; }
    CliOut(L"已備份：" + bak); CliOut(L"已寫入 " + std::to_wstring(books.size()) + L" 筆 → " + profile);
    return 0;
}
int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int show) {
    {   // 有命令列參數就走 CLI，不開視窗
        int argc = 0; wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv && argc > 1) {
            HANDLE so = GetStdHandle(STD_OUTPUT_HANDLE);   // 已被導向（檔案/管線）就直接用；否則附加到父主控台
            if (!so || so == INVALID_HANDLE_VALUE || GetFileType(so) == FILE_TYPE_UNKNOWN) AttachConsole(ATTACH_PARENT_PROCESS);
            int rc = RunCli(argc, argv); LocalFree(argv); return rc;
        }
    }
    g_inst = inst;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    INITCOMMONCONTROLSEX ic = { sizeof(ic), ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES }; InitCommonControlsEx(&ic);
    Gdiplus::GdiplusStartupInput gi; ULONG_PTR tok; Gdiplus::GdiplusStartup(&tok, &gi, nullptr);
    LoadLogo();

    NONCLIENTMETRICSW ncm = { sizeof(ncm) }; SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    g_font = CreateFontIndirectW(&ncm.lfMessageFont);
    LOGFONTW big = ncm.lfMessageFont; big.lfHeight = big.lfHeight * 14 / 10 * 1; big.lfWeight = FW_BOLD; g_fontBig = CreateFontIndirectW(&big);

    WNDCLASSEXW wc = { sizeof(wc) }; wc.lpfnWndProc = WndProc; wc.hInstance = inst; wc.lpszClassName = L"CardDavToolWnd";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(IDI_ICON1)); wc.hIconSm = wc.hIcon;   // 標題列/工作列圖示
    RegisterClassExW(&wc);

    RECT rc = { 0, 0, 860, 716 }; DWORD st = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    AdjustWindowRect(&rc, st, FALSE);
    HWND hw = CreateWindowExW(WS_EX_CONTROLPARENT, wc.lpszClassName, L"Thunderbird CardDAV 匯出／匯入工具", st, CW_USEDEFAULT, CW_USEDEFAULT,
                              rc.right - rc.left, rc.bottom - rc.top, nullptr, nullptr, inst, nullptr);
    ShowWindow(hw, show); UpdateWindow(hw);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (IsDialogMessageW(hw, &msg)) continue;
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
    delete g_logo; if (g_logoStream) g_logoStream->Release();
    Gdiplus::GdiplusShutdown(tok);
    CoUninitialize();
    return (int)msg.wParam;
}
