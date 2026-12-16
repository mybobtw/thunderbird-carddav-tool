// Thunderbird CardDAV 匯出/匯入工具 (C++17 / Win32)
// 讀取 / 匯出 / 匯入 Thunderbird CardDAV 設定（不含密碼，不碰 key4.db / logins.json）；含排程、系統匣、開機自動啟動。
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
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
#include "version.h"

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

// ============================ 郵件帳號（POP3 + SMTP）============================
// 連線安全性代碼：3=SSL/TLS 2=STARTTLS 0=無（POP socketType 與 SMTP try_ssl 共用此編碼）
struct MailCfg {
    wstring user, email, popHost = L"ms.wra.gov.tw", smtpHost = L"ms.wra.gov.tw";
    int popPort = 995, popSec = 3, smtpPort = 587, smtpSec = 2;
};
static const wchar_t* kNoProfileMsg = L"找不到 Thunderbird 設定檔（尚無 prefs.js）。\n請先手動執行 Thunderbird 一次（出現主視窗後關閉），讓它產生 Profile，再使用本程式匯入參數。";
static wstring WinUserName() { wchar_t b[256]; DWORD n = 256; return GetUserNameW(b, &n) ? wstring(b) : wstring(); }
static wstring MailDir(const wstring& user) { return L"D:\\Thunderbird-MailBOX\\WRAP-" + user; }
static wstring MailDomain(const wstring& host) { size_t d = host.find(L'.'); return d == wstring::npos ? host : host.substr(d + 1); }
static MailCfg DefaultMail() { MailCfg c; c.user = WinUserName(); c.email = c.user + L"@" + MailDomain(c.popHost); return c; }

static wstring ApplyMail(const wstring& profile, const MailCfg& c, wstring& bak) {
    wstring dir = MailDir(c.user);
    int dr = SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    if (dr != ERROR_SUCCESS && dr != ERROR_ALREADY_EXISTS && dr != ERROR_FILE_EXISTS) return L"無法建立郵件目錄（D: 槽是否存在？）：" + dir;
    vector<wstring> lines; if (!LoadPrefs(profile, lines)) return L"無法讀取 prefs.js";
    bool crlf = false; { string rawp; if (ReadAll(profile + L"\\prefs.js", rawp)) crlf = rawp.find("\r\n") != string::npos; }
    SYSTEMTIME t; GetLocalTime(&t); wchar_t ts[32];
    _snwprintf(ts, 32, L"%04d%02d%02d%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    wstring path = profile + L"\\prefs.js"; bak = path + L"." + ts + L".bak";
    if (!CopyFileW(path.c_str(), bak.c_str(), TRUE)) return L"備份失敗（備份檔已存在或無權限）";

    auto idxOf = [&](const wstring& key) -> int {
        for (size_t i = 0; i < lines.size(); i++) { wstring k, r; if (ParsePref(lines[i], k, r) && k == key) return (int)i; }
        return -1;
    };
    auto get = [&](const wstring& key) -> wstring { int i = idxOf(key); if (i < 0) return L""; wstring k, r; ParsePref(lines[i], k, r); return Unquote(r); };
    auto set = [&](const wstring& key, const wstring& raw) {
        wstring nl = L"user_pref(\"" + key + L"\", " + raw + L");"; int i = idxOf(key);
        if (i >= 0) lines[i] = nl; else lines.push_back(nl);
    };
    auto S = [](const wstring& s) { return Quote(s); };
    auto N = [](int n) { return std::to_wstring(n); };
    // 取出 prefix<id>.<rest> 形式的所有 id（去重）
    auto ids = [&](const wstring& prefix) {
        vector<wstring> r;
        for (auto& l : lines) {
            wstring k, v; if (!ParsePref(l, k, v) || k.compare(0, prefix.size(), prefix) != 0) continue;
            wstring rest = k.substr(prefix.size()); size_t d = rest.find(L'.'); if (d == wstring::npos) continue;
            wstring id = rest.substr(0, d); if (std::find(r.begin(), r.end(), id) == r.end()) r.push_back(id);
        }
        return r;
    };
    auto nextId = [&](const wstring& prefix, const wstring& stem) {   // stem 後接數字，取最大值 +1
        int mx = 0; for (auto& id : ids(prefix)) if (id.compare(0, stem.size(), stem) == 0) mx = max(mx, _wtoi(id.c_str() + stem.size()));
        return stem + std::to_wstring(mx + 1);
    };
    auto addList = [&](const wstring& key, const wstring& id) {
        wstring cur = get(key), out; bool has = false; size_t i = 0;
        while (i <= cur.size()) { size_t e = cur.find(L',', i); if (e == wstring::npos) e = cur.size(); wstring tk = cur.substr(i, e - i);
            if (!tk.empty()) { if (tk == id) has = true; out += (out.empty() ? L"" : L",") + tk; } i = e + 1; }
        if (!has) out += (out.empty() ? L"" : L",") + id;
        set(key, S(out));
    };

    // --- 收信伺服器：同主機+同帳號就更新，否則新增 ---
    wstring sid;
    for (auto& id : ids(L"mail.server.")) {
        wstring p = L"mail.server." + id + L".";
        if (get(p + L"type") == L"pop3" && _wcsicmp(get(p + L"hostname").c_str(), c.popHost.c_str()) == 0 && _wcsicmp(get(p + L"userName").c_str(), c.user.c_str()) == 0) { sid = id; break; }
    }
    if (sid.empty()) sid = nextId(L"mail.server.", L"server");
    wstring aid, iid;
    for (auto& id : ids(L"mail.account.")) if (get(L"mail.account." + id + L".server") == sid) { aid = id; wstring il = get(L"mail.account." + id + L".identities"); iid = il.substr(0, il.find(L',')); break; }
    if (aid.empty()) aid = nextId(L"mail.account.", L"account");
    if (iid.empty()) iid = nextId(L"mail.identity.", L"id");
    // --- 寄信伺服器 ---
    wstring smid;
    for (auto& id : ids(L"mail.smtpserver.")) {
        wstring p = L"mail.smtpserver." + id + L".";
        if (_wcsicmp(get(p + L"hostname").c_str(), c.smtpHost.c_str()) == 0 && _wcsicmp(get(p + L"username").c_str(), c.user.c_str()) == 0) { smid = id; break; }
    }
    if (smid.empty()) smid = nextId(L"mail.smtpserver.", L"smtp");

    wstring sp = L"mail.server." + sid + L".";
    set(sp + L"type", S(L"pop3")); set(sp + L"hostname", S(c.popHost)); set(sp + L"port", N(c.popPort)); set(sp + L"userName", S(c.user));
    set(sp + L"name", S(c.email)); set(sp + L"socketType", N(c.popSec)); set(sp + L"authMethod", L"3");   // 3=普通密碼
    set(sp + L"directory", S(dir));
    set(sp + L"storeContractID", S(L"@mozilla.org/msgstore/berkeleystore;1"));   // mbox
    set(sp + L"login_at_startup", L"true"); set(sp + L"check_new_mail", L"true"); set(sp + L"check_time", L"10");
    set(sp + L"download_on_biff", L"true");
    set(sp + L"leave_on_server", L"true"); set(sp + L"delete_by_age_from_server", L"true");
    set(sp + L"num_days_to_leave_on_server", L"3"); set(sp + L"delete_mail_left_on_server", L"false");
    wstring ap = L"mail.account." + aid + L".";
    set(ap + L"server", S(sid)); set(ap + L"identities", S(iid));
    wstring ip = L"mail.identity." + iid + L".";
    set(ip + L"fullName", S(c.user)); set(ip + L"useremail", S(c.email)); set(ip + L"smtpServer", S(smid)); set(ip + L"valid", L"true");
    wstring mp = L"mail.smtpserver." + smid + L".";
    set(mp + L"hostname", S(c.smtpHost)); set(mp + L"port", N(c.smtpPort)); set(mp + L"try_ssl", N(c.smtpSec));
    set(mp + L"auth_method", L"3"); set(mp + L"username", S(c.user)); set(mp + L"description", S(L""));
    addList(L"mail.accountmanager.accounts", aid);
    addList(L"mail.smtpservers", smid);
    if (idxOf(L"mail.accountmanager.defaultaccount") < 0) set(L"mail.accountmanager.defaultaccount", S(aid));
    if (idxOf(L"mail.smtp.defaultserver") < 0) set(L"mail.smtp.defaultserver", S(smid));

    wstring all; for (auto& l : lines) all += l + (crlf ? L"\r\n" : L"\n");
    if (!WriteAll(path, WideToUtf8(all))) return L"寫入 prefs.js 失敗";
    return L"";
}

// ============================ 共用工作（GUI / CLI / 排程共用）============================
static wstring BooksToXml(const vector<Book>& v) {
    wstring x = L"<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n<CardDAVConfig>\r\n  <Books>\r\n";
    for (auto& b : v)
        x += L"    <Book>\r\n      <Description>" + XmlEsc(b.desc) + L"</Description>\r\n      <ServerUrl>" + XmlEsc(b.url) +
             L"</ServerUrl>\r\n      <Username>" + XmlEsc(b.user) + L"</Username>\r\n      <SyncIntervalMinutes>" + std::to_wstring(b.sync) +
             L"</SyncIntervalMinutes>\r\n    </Book>\r\n";
    return x + L"  </Books>\r\n</CardDAVConfig>\r\n";
}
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
static bool ValidBook(const Book& b) {
    return !b.desc.empty() && (b.url.compare(0, 7, L"http://") == 0 || b.url.compare(0, 8, L"https://") == 0);
}
static wstring DefaultProfile() { auto l = FindProfiles(); return l.empty() ? L"" : l[PickDefault(l)]; }

// 匯入：XML → Profile。回傳碼：0 成功 2 XML 無效 3 無 Profile 4 Thunderbird 執行中 5 已有設定且未允許覆寫 6 寫入失敗
static int TaskImport(wstring xml, wstring profile, bool overwrite, wstring& msg) {
    if (xml.empty()) xml = ConfigPath();
    vector<Book> books;
    if (!ParseXml(xml, books) || books.empty()) { msg = L"無法讀取 XML 或內容無通訊錄：" + xml; return 2; }
    for (auto& b : books) if (!ValidBook(b)) { msg = L"XML 內有無效項目（名稱空白或網址非 http/https）：" + b.url; return 2; }
    if (profile.empty()) profile = DefaultProfile();
    while (!profile.empty() && profile.back() == L'\\') profile.pop_back();
    vector<wstring> lines;
    if (profile.empty() || !LoadPrefs(profile, lines)) { msg = L"找不到 Thunderbird Profile（prefs.js）：" + profile + L"。請先手動執行 Thunderbird 一次以產生 Profile。"; return 3; }
    if (TbRunning()) { msg = L"thunderbird.exe 正在執行，請先關閉。"; return 4; }
    auto ex = ParseCardDav(lines);
    if (!ex.empty() && !overwrite) {
        msg = L"目標已存在 CardDAV 設定且未允許覆寫（CLI 請加 /y）：";
        for (auto& e : ex) msg += L" " + e.b.desc;
        return 5;
    }
    wstring bak, err = ApplyBooks(profile, books, bak);
    if (!err.empty()) { msg = err; return 6; }
    msg = L"已備份：" + bak + L"；已寫入 " + std::to_wstring(books.size()) + L" 筆 → " + profile;
    return 0;
}
// 匯出：Profile 的 CardDAV → CardDAVConfig.xml（exe 同目錄）
static int TaskExport(wstring profile, wstring& msg) {
    if (profile.empty()) profile = DefaultProfile();
    while (!profile.empty() && profile.back() == L'\\') profile.pop_back();
    vector<wstring> lines;
    if (profile.empty() || !LoadPrefs(profile, lines)) { msg = L"找不到 Thunderbird 設定檔（prefs.js）：" + profile; return 3; }
    auto ex = ParseCardDav(lines);
    if (ex.empty()) { msg = L"此設定檔沒有 CardDAV，未匯出。"; return 2; }
    vector<Book> v; for (auto& e : ex) v.push_back(e.b);
    if (!WriteAll(ConfigPath(), WideToUtf8(BooksToXml(v)))) { msg = L"寫入失敗：" + ConfigPath(); return 6; }
    msg = L"已匯出 " + std::to_wstring(v.size()) + L" 筆 → " + ConfigPath();
    return 0;
}

// ============================ 設定（登錄檔 HKCU\Software\CardDavTool）============================
static const wchar_t* RK = L"Software\\CardDavTool";
static DWORD RegGetDw(const wchar_t* n, DWORD d) {
    DWORD v = d, sz = sizeof(v);
    return RegGetValueW(HKEY_CURRENT_USER, RK, n, RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS ? v : d;
}
static void RegSetDw(const wchar_t* n, DWORD v) {
    HKEY k; if (RegCreateKeyExW(HKEY_CURRENT_USER, RK, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) == ERROR_SUCCESS) { RegSetValueExW(k, n, 0, REG_DWORD, (BYTE*)&v, sizeof(v)); RegCloseKey(k); }
}
static wstring RegGetStr(const wchar_t* n) {
    wchar_t b[1024]; DWORD sz = sizeof(b);
    return RegGetValueW(HKEY_CURRENT_USER, RK, n, RRF_RT_REG_SZ, nullptr, b, &sz) == ERROR_SUCCESS ? wstring(b) : wstring();
}
static void RegSetStr(const wchar_t* n, const wstring& s) {
    HKEY k; if (RegCreateKeyExW(HKEY_CURRENT_USER, RK, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) == ERROR_SUCCESS) {
        RegSetValueExW(k, n, 0, REG_SZ, (const BYTE*)s.c_str(), (DWORD)((s.size() + 1) * sizeof(wchar_t))); RegCloseKey(k);
    }
}
// 開機自動啟動：HKCU\...\Run，啟動時帶 /tray 直接隱藏到系統匣
static const wchar_t* RUNK = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static bool AutoStartGet() { return RegGetValueW(HKEY_CURRENT_USER, RUNK, L"CardDavTool", RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS; }
static void AutoStartSet(bool on) {
    HKEY k; if (RegOpenKeyExW(HKEY_CURRENT_USER, RUNK, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    if (on) {
        wchar_t p[MAX_PATH * 2]; GetModuleFileNameW(nullptr, p, MAX_PATH * 2);
        wstring v = L"\"" + wstring(p) + L"\" /tray";
        RegSetValueExW(k, L"CardDavTool", 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
    } else RegDeleteValueW(k, L"CardDavTool");
    RegCloseKey(k);
}

// 排程：每日 / 每週（day: 0=週日…6=週六）
struct Sched { bool on = false; int freq = 0, day = 1, hour = 9, min = 0, task = 0; bool over = false; };   // task: 0 匯出 1 匯入
static Sched LoadSched() {
    Sched s; s.on = RegGetDw(L"SchedOn", 0) != 0; s.freq = RegGetDw(L"SchedFreq", 0) ? 1 : 0; s.day = RegGetDw(L"SchedDay", 1) % 7;
    s.hour = RegGetDw(L"SchedHour", 9) % 24; s.min = RegGetDw(L"SchedMin", 0) % 60; s.task = RegGetDw(L"SchedTask", 0) ? 1 : 0; s.over = RegGetDw(L"SchedOver", 0) != 0;
    return s;
}
static void SaveSched(const Sched& s) {
    RegSetDw(L"SchedOn", s.on); RegSetDw(L"SchedFreq", s.freq); RegSetDw(L"SchedDay", s.day); RegSetDw(L"SchedHour", s.hour);
    RegSetDw(L"SchedMin", s.min); RegSetDw(L"SchedTask", s.task); RegSetDw(L"SchedOver", s.over);
}
static const wchar_t* kDayName[] = { L"週日", L"週一", L"週二", L"週三", L"週四", L"週五", L"週六" };
static wstring NextRunText(const Sched& s) {
    if (!s.on) return L"（排程未啟用）";
    SYSTEMTIME n; GetLocalTime(&n); FILETIME fn; SystemTimeToFileTime(&n, &fn);
    for (int d = 0; d <= 8; d++) {
        SYSTEMTIME c = n; c.wHour = (WORD)s.hour; c.wMinute = (WORD)s.min; c.wSecond = 0; c.wMilliseconds = 0;
        FILETIME f; SystemTimeToFileTime(&c, &f);
        ULARGE_INTEGER u; u.LowPart = f.dwLowDateTime; u.HighPart = f.dwHighDateTime; u.QuadPart += (ULONGLONG)d * 864000000000ULL;
        f.dwLowDateTime = u.LowPart; f.dwHighDateTime = u.HighPart; FileTimeToSystemTime(&f, &c);
        if (s.freq == 1 && c.wDayOfWeek != s.day) continue;
        if (CompareFileTime(&f, &fn) <= 0) continue;
        wchar_t b[64]; _snwprintf(b, 64, L"%04d-%02d-%02d %02d:%02d（%s）", c.wYear, c.wMonth, c.wDay, c.wHour, c.wMinute, kDayName[c.wDayOfWeek]);
        return b;
    }
    return L"";
}

// ============================ UI ============================
enum {
    ID_TAB = 1001, ID_PROFILE, ID_BROWSE, ID_STATUS, ID_LIST,
    ID_READ, ID_EXPORT, ID_LOAD, ID_WRITE, ID_LOG, ID_TITLE,
    ID_S_ON, ID_S_FREQ, ID_S_DAY, ID_S_TIME, ID_S_TASK, ID_S_OVER, ID_S_NEXT, ID_S_SAVE, ID_S_RUN, ID_S_AUTO,
    ID_M_USER, ID_M_MAIL, ID_M_POPHOST, ID_M_POPPORT, ID_M_POPSEC, ID_M_SMTPHOST, ID_M_SMTPPORT, ID_M_SMTPSEC, ID_M_DIR, ID_M_WRITE
};
#define WM_TRAY (WM_APP + 1)
#define WM_SHOWMAIN (WM_APP + 2)
#define TIMER_SCHED 2
#define MENU_SHOW 1
#define MENU_RUN 2
#define MENU_EXIT 3
static const wchar_t* kWndClass = L"CardDavToolWnd";

static HINSTANCE g_inst; static HWND g_wnd, g_list, g_tab;
static vector<Book> g_books;
static bool g_mailSetting = false, g_emailAuto = true;
static bool g_populating = false, g_quit = false, g_startHidden = false, g_trayAdded = false, g_tipShown = false;
static HFONT g_font, g_fontBig;                       // 全域字型 14px
static Gdiplus::Bitmap* g_logo = nullptr; static IStream* g_logoStream = nullptr;
static vector<HWND> g_pg[3];                          // 兩個頁籤的控制項
static std::map<HWND, COLORREF> g_lblColor;           // 標籤文字顏色
static NOTIFYICONDATAW g_nid;
static UINT g_msgTaskbar;

// 色彩：按鈕依功能、頁籤各自一色、標籤依頁面與用途區分
static const COLORREF kBlue = RGB(0x1E, 0x6F, 0xD9), kGreen = RGB(0x2E, 0x9E, 0x4F), kOrange = RGB(0xE0, 0x82, 0x1A),
    kRed = RGB(0xC8, 0x3A, 0x3A), kGray = RGB(0x6B, 0x72, 0x80), kPurple = RGB(0x7C, 0x3A, 0xED);
static const COLORREF kTabCol[3] = { kBlue, kOrange, kGreen };
static const COLORREF kCap0 = RGB(0x1D, 0x4E, 0x89), kHead0 = RGB(0x0F, 0x76, 0x6E), kCap1 = RGB(0x9A, 0x34, 0x12), kCap2 = RGB(0x16, 0x65, 0x34);

static COLORREF Shade(COLORREF x, int k) {
    return RGB(max(0, min(255, (int)GetRValue(x) + k)), max(0, min(255, (int)GetGValue(x) + k)), max(0, min(255, (int)GetBValue(x) + k)));
}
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

// ---- 系統匣 ----
static void TrayAdd() {
    if (g_trayAdded) return;
    ZeroMemory(&g_nid, sizeof(g_nid)); g_nid.cbSize = sizeof(g_nid); g_nid.hWnd = g_wnd; g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP; g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = LoadIconW(g_inst, MAKEINTRESOURCEW(IDI_ICON1));
    wcscpy_s(g_nid.szTip, L"Thunderbird CardDAV 工具");
    g_trayAdded = Shell_NotifyIconW(NIM_ADD, &g_nid) != FALSE;
}
static void TrayDel() { if (g_trayAdded) { Shell_NotifyIconW(NIM_DELETE, &g_nid); g_trayAdded = false; } }
static void TrayBalloon(const wstring& title, const wstring& msg) {
    if (!g_trayAdded) return;
    NOTIFYICONDATAW n = g_nid; n.uFlags = NIF_INFO; n.dwInfoFlags = NIIF_INFO;
    wcsncpy_s(n.szInfoTitle, title.c_str(), _TRUNCATE); wcsncpy_s(n.szInfo, msg.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &n);
}
static void UpdateTray() { if (LoadSched().on || g_startHidden) TrayAdd(); else if (IsWindowVisible(g_wnd)) TrayDel(); }
static void ShowMain() { ShowWindow(g_wnd, SW_SHOW); ShowWindow(g_wnd, SW_RESTORE); SetForegroundWindow(g_wnd); }

// ---- 通訊錄頁 ----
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
        if (!ValidBook(b)) { Warn(L"網址須以 http:// 或 https:// 開頭：" + b.url); return false; }
    }
    return true;
}
static void ExportXml() {
    auto v = Checked(); if (!Validate(v)) return;
    if (WriteAll(ConfigPath(), WideToUtf8(BooksToXml(v)))) Log(L"已匯出 " + std::to_wstring(v.size()) + L" 筆 → " + ConfigPath());
    else Log(L"匯出失敗：" + ConfigPath());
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
static void ActionRead() {
    vector<wstring> lines; wstring p = CurProfile();
    if (p.empty() || !LoadPrefs(p, lines)) { Warn(kNoProfileMsg); return; }
    auto ex = ParseCardDav(lines);
    if (ex.empty()) { Log(L"此設定檔沒有 CardDAV。"); return; }
    g_books.clear(); for (auto& e : ex) g_books.push_back(e.b);
    Populate(true); Log(L"已讀取 " + std::to_wstring(ex.size()) + L" 筆（密碼不在 Thunderbird 設定檔中，不處理）。");
}
static void ActionWrite() {
    auto v = Checked(); if (!Validate(v)) return;
    wstring p = CurProfile(); vector<wstring> lines;
    if (p.empty() || !LoadPrefs(p, lines)) { Warn(kNoProfileMsg); return; }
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
static int ComboSec(int id) { int i = (int)SendDlgItemMessageW(g_wnd, id, CB_GETCURSEL, 0, 0); return i == 1 ? 2 : i == 2 ? 0 : 3; }
static void UpdateMailDerived() {
    g_mailSetting = true;
    wstring u = GetText(ID_M_USER); SetText(ID_M_DIR, MailDir(u));
    if (g_emailAuto) SetText(ID_M_MAIL, u + L"@" + MailDomain(GetText(ID_M_POPHOST)));
    g_mailSetting = false;
}
static void ActionMail() {
    MailCfg c; c.user = GetText(ID_M_USER); c.email = GetText(ID_M_MAIL);
    c.popHost = GetText(ID_M_POPHOST); c.popPort = _wtoi(GetText(ID_M_POPPORT).c_str()); c.popSec = ComboSec(ID_M_POPSEC);
    c.smtpHost = GetText(ID_M_SMTPHOST); c.smtpPort = _wtoi(GetText(ID_M_SMTPPORT).c_str()); c.smtpSec = ComboSec(ID_M_SMTPSEC);
    if (c.user.empty() || c.email.find(L'@') == wstring::npos || c.popHost.empty() || c.smtpHost.empty() || c.popPort <= 0 || c.smtpPort <= 0) { Warn(L"請填妥使用者名稱、電子郵件地址（含 @）、伺服器名稱與 Port"); return; }
    wstring p = CurProfile(); vector<wstring> lines;
    if (p.empty() || !LoadPrefs(p, lines)) { Warn(kNoProfileMsg); return; }
    if (TbRunning()) { MessageBoxW(g_wnd, L"偵測到 thunderbird.exe 正在執行。請先關閉 Thunderbird 再寫入。", L"Thunderbird 執行中", MB_OK | MB_ICONSTOP); return; }
    wstring bak, err = ApplyMail(p, c, bak);
    if (!err.empty()) { Log(L"郵件帳號寫入失敗：" + err); return; }
    Log(L"已備份：" + bak); Log(L"已寫入郵件帳號 " + c.email + L"；郵件目錄 " + MailDir(c.user) + L"。開啟 Thunderbird 後首次收信輸入密碼。");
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

// ---- 排程頁 ----
static Sched SchedFromUi() {
    Sched s; s.on = SendDlgItemMessageW(g_wnd, ID_S_ON, BM_GETCHECK, 0, 0) == BST_CHECKED;
    s.freq = (int)SendDlgItemMessageW(g_wnd, ID_S_FREQ, CB_GETCURSEL, 0, 0); if (s.freq < 0) s.freq = 0;
    s.day = (int)SendDlgItemMessageW(g_wnd, ID_S_DAY, CB_GETCURSEL, 0, 0); if (s.day < 0) s.day = 1;
    SYSTEMTIME t = {}; DateTime_GetSystemtime(GetDlgItem(g_wnd, ID_S_TIME), &t); s.hour = t.wHour; s.min = t.wMinute;
    s.task = (int)SendDlgItemMessageW(g_wnd, ID_S_TASK, CB_GETCURSEL, 0, 0); if (s.task < 0) s.task = 0;
    s.over = SendDlgItemMessageW(g_wnd, ID_S_OVER, BM_GETCHECK, 0, 0) == BST_CHECKED;
    return s;
}
static void SchedToUi(const Sched& s) {
    SendDlgItemMessageW(g_wnd, ID_S_ON, BM_SETCHECK, s.on ? BST_CHECKED : BST_UNCHECKED, 0);
    SendDlgItemMessageW(g_wnd, ID_S_FREQ, CB_SETCURSEL, s.freq, 0);
    SendDlgItemMessageW(g_wnd, ID_S_DAY, CB_SETCURSEL, s.day, 0);
    SYSTEMTIME t; GetLocalTime(&t); t.wHour = (WORD)s.hour; t.wMinute = (WORD)s.min; DateTime_SetSystemtime(GetDlgItem(g_wnd, ID_S_TIME), GDT_VALID, &t);
    SendDlgItemMessageW(g_wnd, ID_S_TASK, CB_SETCURSEL, s.task, 0);
    SendDlgItemMessageW(g_wnd, ID_S_OVER, BM_SETCHECK, s.over ? BST_CHECKED : BST_UNCHECKED, 0);
    SendDlgItemMessageW(g_wnd, ID_S_AUTO, BM_SETCHECK, AutoStartGet() ? BST_CHECKED : BST_UNCHECKED, 0);
    SetText(ID_S_NEXT, NextRunText(s));
    EnableWindow(GetDlgItem(g_wnd, ID_S_DAY), s.freq == 1);
}
static int RunScheduled(const Sched& s) {
    wstring prof = RegGetStr(L"Profile"), msg;
    int rc = s.task == 0 ? TaskExport(prof, msg) : TaskImport(L"", prof, s.over, msg);
    wstring head = wstring(L"[排程] ") + (s.task == 0 ? L"匯出" : L"匯入");
    Log(head + (rc == 0 ? L" 成功：" : L" 失敗（代碼 " + std::to_wstring(rc) + L"）：") + msg);
    if (!IsWindowVisible(g_wnd)) TrayBalloon(L"CardDAV 排程", wstring(rc == 0 ? L"成功：" : L"失敗：") + msg);
    return rc;
}
// 每 20 秒檢查一次；到點且本分鐘尚未執行才跑。Thunderbird 執行中（代碼 4）不記錄，下個週期重試
static void SchedTick() {
    Sched s = LoadSched(); if (!s.on) return;
    SYSTEMTIME t; GetLocalTime(&t);
    if (t.wHour != s.hour || t.wMinute != s.min) return;
    if (s.freq == 1 && t.wDayOfWeek != s.day) return;
    wchar_t key[32]; _snwprintf(key, 32, L"%04d%02d%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute);
    if (RegGetStr(L"LastRun") == key) return;
    int rc = RunScheduled(s);
    if (rc != 4) RegSetStr(L"LastRun", key);
    SetText(ID_S_NEXT, NextRunText(s));
}
static void ActionSaveSched() {
    Sched s = SchedFromUi(); SaveSched(s); RegSetStr(L"Profile", CurProfile());
    AutoStartSet(SendDlgItemMessageW(g_wnd, ID_S_AUTO, BM_GETCHECK, 0, 0) == BST_CHECKED);
    SetText(ID_S_NEXT, NextRunText(s)); UpdateTray();
    Log(s.on ? L"排程已儲存並啟用，下次執行：" + NextRunText(s) : L"排程已儲存（未啟用）。");
}

// ---- 環境檢查（啟動時）----
static bool CopyToClipboard(const wstring& s) {
    if (!OpenClipboard(g_wnd)) return false; EmptyClipboard();
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * sizeof(wchar_t));
    if (h) { memcpy(GlobalLock(h), s.c_str(), (s.size() + 1) * sizeof(wchar_t)); GlobalUnlock(h); SetClipboardData(CF_UNICODETEXT, h); }
    CloseClipboard(); return h != nullptr;
}
static void CheckEnv(bool popup) {
    const wchar_t* cands[] = { L"%ProgramFiles%\\Mozilla Thunderbird\\thunderbird.exe", L"%ProgramFiles(x86)%\\Mozilla Thunderbird\\thunderbird.exe",
                               L"%LOCALAPPDATA%\\Programs\\Mozilla Thunderbird\\thunderbird.exe" };
    bool inst = false;
    for (auto c : cands) { wchar_t b[MAX_PATH]; ExpandEnvironmentStringsW(c, b, MAX_PATH); if (Exists(b)) { inst = true; break; } }
    if (!inst) {
        HKEY k; if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\thunderbird.exe", 0, KEY_READ, &k) == ERROR_SUCCESS) { inst = true; RegCloseKey(k); }
    }
    bool prof = !FindProfiles().empty();
    if (inst && prof) { Log(L"環境檢查：通過（已找到 Thunderbird 與 Profile）。"); return; }
    const wchar_t* cmd = L"winget install --id Mozilla.Thunderbird -e";
    wstring m;
    if (!inst) m += L"• 找不到 Thunderbird 程式。\n  安裝指令：" + wstring(cmd) + L"\n\n";
    if (!prof) m += L"• 尚未產生 Thunderbird Profile（找不到 prefs.js）。\n  請先手動執行 Thunderbird 一次（出現主視窗後關閉），否則無法匯入所需參數。\n";
    Log(L"環境檢查：缺少必要元件，詳見提示。" + wstring(!inst ? L" 安裝指令：" : L"") + (!inst ? cmd : L""));
    if (!popup) return;
    MessageBoxW(g_wnd, m.c_str(), L"環境檢查", MB_OK | MB_ICONWARNING);
    if (!inst && MessageBoxW(g_wnd, L"是否把安裝指令複製到剪貼簿？", L"環境檢查", MB_YESNO | MB_ICONQUESTION) == IDYES) CopyToClipboard(cmd);
}

// ---- 內嵌 PNG → GDI+ ----
static void LoadLogo() {
    HRSRC r = FindResourceW(g_inst, MAKEINTRESOURCEW(IDB_LOGO), RT_RCDATA); if (!r) return;
    HGLOBAL lr = LoadResource(g_inst, r); DWORD sz = SizeofResource(g_inst, r); void* d = LockResource(lr); if (!d) return;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, sz); memcpy(GlobalLock(g), d, sz); GlobalUnlock(g);
    if (SUCCEEDED(CreateStreamOnHGlobal(g, TRUE, &g_logoStream))) g_logo = Gdiplus::Bitmap::FromStream(g_logoStream);
}

// ---- 建立控制項 ----
static HWND Mk(int pg, const wchar_t* cls, const wchar_t* txt, DWORD st, int x, int y, int w, int h, int id, DWORD ex = 0) {
    HWND c = CreateWindowExW(ex, cls, txt, WS_CHILD | WS_VISIBLE | st, x, y, w, h, g_wnd, (HMENU)(INT_PTR)id, g_inst, nullptr);
    if (pg >= 0) g_pg[pg].push_back(c);
    return c;
}
static HWND Lbl(int pg, const wchar_t* t, int x, int y, int w, COLORREF col, int h = 24, int id = -1) {
    HWND c = Mk(pg, L"STATIC", t, 0, x, y + 3, w, h, id); g_lblColor[c] = col; return c;
}
static HWND Btn(int pg, const wchar_t* t, int x, int y, int w, int id) { return Mk(pg, WC_BUTTONW, t, WS_TABSTOP | BS_OWNERDRAW, x, y, w, 34, id); }
static HWND Edt(int pg, int x, int y, int w, int id, DWORD extra = 0) { return Mk(pg, WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL | extra, x, y, w, 28, id, WS_EX_CLIENTEDGE); }
static HWND Chk(int pg, const wchar_t* t, int x, int y, int w, int id) { return Mk(pg, WC_BUTTONW, t, WS_TABSTOP | BS_AUTOCHECKBOX, x, y, w, 28, id); }
static HWND Cbo(int pg, int x, int y, int w, int id) { return Mk(pg, WC_COMBOBOXW, L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, x, y, w, 300, id); }

static void ShowPage(int i) {
    for (int p = 0; p < 3; p++) for (HWND h : g_pg[p]) ShowWindow(h, p == i ? SW_SHOW : SW_HIDE);
}
static void CreateUi() {
    HWND t = Mk(-1, L"STATIC", L"CardDAV 通訊錄：匯出與匯入", 0, 84, 20, 700, 36, ID_TITLE); SendMessageW(t, WM_SETFONT, (WPARAM)g_fontBig, TRUE);
    g_lblColor[t] = kBlue;
    g_tab = Mk(-1, WC_TABCONTROLW, L"", WS_TABSTOP | TCS_OWNERDRAWFIXED | TCS_FIXEDWIDTH, 16, 70, 948, 38, ID_TAB);
    const wchar_t* tn[] = { L"通訊錄", L"排程與自動啟動", L"郵件帳號" };
    for (int i = 0; i < 3; i++) { TCITEMW ti = {}; ti.mask = TCIF_TEXT; ti.pszText = (LPWSTR)tn[i]; TabCtrl_InsertItem(g_tab, i, &ti); }
    TabCtrl_SetItemSize(g_tab, 190, 36);

    // 頁籤 0：通訊錄
    Lbl(0, L"Thunderbird 設定檔", 16, 122, 170, kCap0);
    Cbo(0, 190, 120, 640, ID_PROFILE);
    Btn(0, L"瀏覽資料夾…", 840, 118, 124, ID_BROWSE);
    Lbl(0, L"此設定檔現有的 CardDAV（名稱 / 網址 / 帳號）", 16, 160, 600, kHead0);
    Mk(0, WC_EDITW, L"", ES_MULTILINE | ES_READONLY | WS_VSCROLL | ES_AUTOVSCROLL, 16, 190, 948, 76, ID_STATUS, WS_EX_CLIENTEDGE);
    Lbl(0, L"作業清單（勾選者才會匯出／寫入）", 16, 272, 600, kHead0);
    g_list = Mk(0, WC_LISTVIEWW, L"", WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS, 16, 302, 948, 210, ID_LIST, WS_EX_CLIENTEDGE);
    ListView_SetExtendedListViewStyle(g_list, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
    const wchar_t* cn[] = { L"顯示名稱 Description", L"伺服器網址 Server URL", L"帳號 Username", L"同步(分)" }; int cw[] = { 210, 440, 180, 100 };
    for (int i = 0; i < 4; i++) { LVCOLUMNW c = {}; c.mask = LVCF_TEXT | LVCF_WIDTH; c.pszText = (LPWSTR)cn[i]; c.cx = cw[i]; ListView_InsertColumn(g_list, i, &c); }
    Btn(0, L"從本機 Thunderbird 讀取", 16, 522, 240, ID_READ); Btn(0, L"匯出成 XML", 264, 522, 160, ID_EXPORT);
    Btn(0, L"載入 XML", 432, 522, 160, ID_LOAD); Btn(0, L"寫入至本機 Thunderbird", 600, 522, 240, ID_WRITE);

    // 頁籤 1：排程
    Chk(1, L"啟用排程（啟用後按關閉鈕會縮到系統匣繼續待命）", 16, 124, 700, ID_S_ON);
    Lbl(1, L"頻率", 16, 170, 110, kCap1); { HWND c = Cbo(1, 130, 168, 140, ID_S_FREQ); SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)L"每日"); SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)L"每週"); }
    Lbl(1, L"星期", 300, 170, 70, kCap1); { HWND c = Cbo(1, 374, 168, 130, ID_S_DAY); for (auto d : kDayName) SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)d); }
    Lbl(1, L"時間", 16, 214, 110, kCap1);
    { HWND c = Mk(1, DATETIMEPICK_CLASSW, L"", WS_TABSTOP | DTS_TIMEFORMAT | DTS_UPDOWN, 130, 212, 140, 28, ID_S_TIME); DateTime_SetFormat(c, L"HH:mm"); }
    Lbl(1, L"工作", 16, 258, 110, kCap1);
    { HWND c = Cbo(1, 130, 256, 620, ID_S_TASK); SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)L"匯出：讀取本機 Thunderbird 存成 CardDAVConfig.xml");
      SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)L"匯入：把 CardDAVConfig.xml 寫入 Thunderbird"); }
    Chk(1, L"匯入時覆寫現有設定（未勾選且目標已有設定時，排程會中止）", 130, 302, 760, ID_S_OVER);
    Lbl(1, L"下次執行", 16, 348, 110, kCap1); { HWND c = Lbl(1, L"", 130, 348, 700, kPurple, 24, ID_S_NEXT); (void)c; }
    Btn(1, L"儲存排程", 130, 392, 160, ID_S_SAVE); Btn(1, L"立即執行一次", 298, 392, 180, ID_S_RUN);
    Chk(1, L"隨 Windows 開機自動啟動（啟動後直接隱藏至系統匣）", 16, 450, 800, ID_S_AUTO);
    Lbl(1, L"排程使用「通訊錄」頁所選的 Thunderbird 設定檔；要完全結束程式，請在系統匣圖示按右鍵選「離開」。", 16, 494, 940, kGray, 48);

    // 頁籤 2：郵件帳號（POP3 + SMTP）
    g_mailSetting = true; MailCfg mc = DefaultMail();
    Lbl(2, L"使用者名稱", 16, 124, 150, kCap2); { HWND e = Edt(2, 190, 122, 300, ID_M_USER); SetWindowTextW(e, mc.user.c_str()); }
    Lbl(2, L"電子郵件地址", 16, 164, 150, kCap2); { HWND e = Edt(2, 190, 162, 380, ID_M_MAIL); SetWindowTextW(e, mc.email.c_str()); }
    Lbl(2, L"收信伺服器（POP3）", 16, 212, 400, kHead0);
    Lbl(2, L"伺服器名稱", 16, 244, 150, kCap2); { HWND e = Edt(2, 190, 242, 300, ID_M_POPHOST); SetWindowTextW(e, mc.popHost.c_str()); }
    Lbl(2, L"Port", 510, 244, 50, kCap2); { HWND e = Edt(2, 566, 242, 90, ID_M_POPPORT); SetWindowTextW(e, std::to_wstring(mc.popPort).c_str()); }
    Lbl(2, L"連線安全性", 16, 284, 150, kCap2); Cbo(2, 190, 282, 160, ID_M_POPSEC);
    Lbl(2, L"寄信伺服器（SMTP）", 16, 332, 400, kHead0);
    Lbl(2, L"伺服器名稱", 16, 364, 150, kCap2); { HWND e = Edt(2, 190, 362, 300, ID_M_SMTPHOST); SetWindowTextW(e, mc.smtpHost.c_str()); }
    Lbl(2, L"Port", 510, 364, 50, kCap2); { HWND e = Edt(2, 566, 362, 90, ID_M_SMTPPORT); SetWindowTextW(e, std::to_wstring(mc.smtpPort).c_str()); }
    Lbl(2, L"連線安全性", 16, 404, 150, kCap2); Cbo(2, 190, 402, 160, ID_M_SMTPSEC);
    for (int id : { ID_M_POPSEC, ID_M_SMTPSEC }) { HWND c = GetDlgItem(g_wnd, id); SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)L"SSL/TLS"); SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)L"STARTTLS"); SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)L"無"); }
    SendDlgItemMessageW(g_wnd, ID_M_POPSEC, CB_SETCURSEL, 0, 0); SendDlgItemMessageW(g_wnd, ID_M_SMTPSEC, CB_SETCURSEL, 1, 0);
    Lbl(2, L"郵件儲存本機目錄", 16, 452, 170, kCap2); { HWND e = Edt(2, 190, 450, 640, ID_M_DIR, ES_READONLY); SetWindowTextW(e, MailDir(mc.user).c_str()); }
    Btn(2, L"寫入郵件帳號至 Thunderbird", 190, 500, 280, ID_M_WRITE);
    Lbl(2, L"驗證方式：普通密碼；密碼不寫入，首次收信時 Thunderbird 會詢問。目錄固定為 D:\\Thunderbird-MailBOX\\WRAP-使用者名稱。", 490, 496, 470, kGray, 48);
    g_mailSetting = false;

    Lbl(-1, L"記錄", 16, 566, 100, kHead0);
    Mk(-1, WC_EDITW, L"", ES_MULTILINE | ES_READONLY | WS_VSCROLL | ES_AUTOVSCROLL, 16, 594, 948, 186, ID_LOG, WS_EX_CLIENTEDGE);

    EnumChildWindows(g_wnd, [](HWND h, LPARAM) -> BOOL { if (GetDlgCtrlID(h) != ID_TITLE) SendMessageW(h, WM_SETFONT, (WPARAM)g_font, TRUE); return TRUE; }, 0);

    auto profs = FindProfiles();
    for (auto& p : profs) SendDlgItemMessageW(g_wnd, ID_PROFILE, CB_ADDSTRING, 0, (LPARAM)p.c_str());
    int idx = -1; wstring saved = RegGetStr(L"Profile");
    if (!saved.empty()) idx = (int)SendDlgItemMessageW(g_wnd, ID_PROFILE, CB_FINDSTRINGEXACT, -1, (LPARAM)saved.c_str());
    if (idx < 0 && !profs.empty()) idx = PickDefault(profs);
    if (idx >= 0) SendDlgItemMessageW(g_wnd, ID_PROFILE, CB_SETCURSEL, idx, 0);
    RefreshStatus();
    SchedToUi(LoadSched());
    ShowPage(0);
    if (Exists(ConfigPath())) LoadXml(ConfigPath(), true);   // 啟動自動載入
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == g_msgTaskbar && g_msgTaskbar) { g_trayAdded = false; if (LoadSched().on || g_startHidden || !IsWindowVisible(h)) TrayAdd(); return 0; }
    switch (m) {
    case WM_CREATE: g_wnd = h; CreateUi(); SetTimer(h, TIMER_SCHED, 20000, nullptr); return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        if (g_logo) {
            Gdiplus::Graphics g(dc); g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
            float bw = (float)g_logo->GetWidth(), bh = (float)g_logo->GetHeight(), s = min(56.f / bw, 56.f / bh);
            g.DrawImage(g_logo, 16.f, 8.f, bw * s, bh * s);   // 等比縮放
        }
        EndPaint(h, &ps); return 0;
    }
    case WM_CTLCOLORSTATIC: {
        auto it = g_lblColor.find((HWND)l);
        if (it != g_lblColor.end()) { SetTextColor((HDC)w, it->second); SetBkMode((HDC)w, TRANSPARENT); return (LRESULT)GetSysColorBrush(COLOR_BTNFACE); }
        break;
    }
    case WM_DRAWITEM: {
        DRAWITEMSTRUCT* d = (DRAWITEMSTRUCT*)l;
        bool down = (d->itemState & ODS_SELECTED) != 0, focus = (d->itemState & ODS_FOCUS) != 0;
        if (d->CtlType == ODT_TAB) {   // 頁籤：每個頁籤一個顏色，選取時實心、未選取時淡色
            static const wchar_t* names[] = { L"通訊錄", L"排程與自動啟動", L"郵件帳號" };
            COLORREF c = kTabCol[d->itemID % 3];
            HBRUSH br = CreateSolidBrush(down ? c : Shade(c, 95)); FillRect(d->hDC, &d->rcItem, br); DeleteObject(br);
            SetBkMode(d->hDC, TRANSPARENT); SetTextColor(d->hDC, down ? RGB(255, 255, 255) : Shade(c, -70));
            HGDIOBJ of = SelectObject(d->hDC, g_font); RECT r = d->rcItem;
            DrawTextW(d->hDC, names[d->itemID % 3], -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE); SelectObject(d->hDC, of);
            return TRUE;
        }
        if (d->CtlType != ODT_BUTTON) break;
        COLORREF c;   // 按鈕：依功能上色
        switch (d->CtlID) {
        case ID_READ: case ID_S_SAVE: c = kBlue; break;
        case ID_EXPORT: c = kGreen; break;
        case ID_LOAD: case ID_S_RUN: c = kOrange; break;
        case ID_WRITE: case ID_M_WRITE: c = kRed; break;
        default: c = kGray;
        }
        HBRUSH br = CreateSolidBrush(down ? Shade(c, -30) : c); FillRect(d->hDC, &d->rcItem, br); DeleteObject(br);
        HBRUSH fr = CreateSolidBrush(Shade(c, -50)); FrameRect(d->hDC, &d->rcItem, fr); DeleteObject(fr);
        wchar_t t[128]; GetWindowTextW(d->hwndItem, t, 128);
        SetBkMode(d->hDC, TRANSPARENT); SetTextColor(d->hDC, RGB(255, 255, 255));
        HGDIOBJ of = SelectObject(d->hDC, g_font);
        RECT r = d->rcItem; if (down) OffsetRect(&r, 1, 1);
        DrawTextW(d->hDC, t, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(d->hDC, of);
        if (focus) { RECT f = d->rcItem; InflateRect(&f, -3, -3); DrawFocusRect(d->hDC, &f); }
        return TRUE;
    }
    case WM_COMMAND: {
        int id = LOWORD(w), ev = HIWORD(w);
        if ((id == ID_M_USER || id == ID_M_POPHOST) && ev == EN_CHANGE && !g_mailSetting) { UpdateMailDerived(); return 0; }
        if (id == ID_M_MAIL && ev == EN_CHANGE && !g_mailSetting) { g_emailAuto = false; return 0; }
        if (id == ID_PROFILE && ev == CBN_SELCHANGE) { RefreshStatus(); return 0; }
        if (id == ID_S_FREQ && ev == CBN_SELCHANGE) { EnableWindow(GetDlgItem(h, ID_S_DAY), SendDlgItemMessageW(h, ID_S_FREQ, CB_GETCURSEL, 0, 0) == 1); return 0; }
        if (ev != BN_CLICKED) return 0;
        switch (id) {
        case ID_BROWSE: ActionBrowse(); break;
        case ID_READ: ActionRead(); break;
        case ID_EXPORT: ExportXml(); break;
        case ID_LOAD: ActionLoad(); break;
        case ID_WRITE: ActionWrite(); break;
        case ID_M_WRITE: ActionMail(); break;
        case ID_S_SAVE: ActionSaveSched(); break;
        case ID_S_RUN: { ActionSaveSched(); RunScheduled(SchedFromUi()); break; }
        case ID_S_AUTO: AutoStartSet(SendDlgItemMessageW(h, ID_S_AUTO, BM_GETCHECK, 0, 0) == BST_CHECKED); Log(AutoStartGet() ? L"已設定開機自動啟動。" : L"已取消開機自動啟動。"); break;
        case MENU_SHOW: ShowMain(); break;
        case MENU_RUN: { Sched s = LoadSched(); RunScheduled(s); break; }
        case MENU_EXIT: g_quit = true; DestroyWindow(h); break;
        }
        return 0;
    }
    case WM_NOTIFY: {
        NMHDR* n = (NMHDR*)l;
        if (n->idFrom == ID_TAB && n->code == TCN_SELCHANGE) ShowPage(TabCtrl_GetCurSel(g_tab));
        return 0;
    }
    case WM_TIMER: if (w == TIMER_SCHED) SchedTick(); return 0;
    case WM_TRAY:
        if (LOWORD(l) == WM_LBUTTONDBLCLK) ShowMain();
        else if (LOWORD(l) == WM_RBUTTONUP) {
            HMENU mn = CreatePopupMenu();
            AppendMenuW(mn, MF_STRING, MENU_SHOW, L"顯示視窗"); AppendMenuW(mn, MF_STRING, MENU_RUN, L"立即執行排程工作");
            AppendMenuW(mn, MF_SEPARATOR, 0, nullptr); AppendMenuW(mn, MF_STRING, MENU_EXIT, L"離開");
            POINT pt; GetCursorPos(&pt); SetForegroundWindow(h);
            TrackPopupMenu(mn, TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, nullptr); PostMessageW(h, WM_NULL, 0, 0); DestroyMenu(mn);
        }
        return 0;
    case WM_SHOWMAIN: ShowMain(); return 0;
    case WM_CLOSE:   // 排程啟用時：縮到系統匣繼續待命
        if (!g_quit && LoadSched().on) {
            ShowWindow(h, SW_HIDE); TrayAdd();
            if (!g_tipShown) { TrayBalloon(L"Thunderbird CardDAV 工具", L"排程啟用中，程式已縮到系統匣繼續待命。"); g_tipShown = true; }
            return 0;
        }
        DestroyWindow(h); return 0;
    case WM_DESTROY:
        KillTimer(h, TIMER_SCHED); TrayDel(); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// ============================ 命令列模式 ============================
// 用法：CardDavTool.exe /import [XML路徑] [/profile 設定檔資料夾] [/y]
//       CardDavTool.exe /export [/profile 設定檔資料夾]
//       CardDavTool.exe /tray     （GUI，啟動後直接隱藏到系統匣）
//   不給 XML 路徑：用 exe 同目錄的 CardDAVConfig.xml；不給 /profile：用 profiles.ini 的預設 Profile
//   /y：目標已有 CardDAV 時直接覆寫（沿用原識別碼）；不給則中止
// 結束碼：0 成功 1 參數錯誤 2 XML 無效或無資料 3 找不到 Profile 4 Thunderbird 執行中 5 已有設定且未加 /y 6 寫入失敗
static void CliOut(const wstring& s) {
    HANDLE o = GetStdHandle(STD_OUTPUT_HANDLE); if (!o || o == INVALID_HANDLE_VALUE) return;
    wstring t = s + L"\r\n"; DWORD n = 0;
    if (GetConsoleMode(o, &n)) WriteConsoleW(o, t.c_str(), (DWORD)t.size(), &n, nullptr);
    else { string u = WideToUtf8(t); WriteFile(o, u.data(), (DWORD)u.size(), &n, nullptr); }   // 導向檔案/管線時輸出 UTF-8
}
static int RunCli(int argc, wchar_t** argv) {
    const wchar_t* usage = L"用法：CardDavTool.exe /import [XML路徑] [/profile 設定檔資料夾] [/y]  或  /export [/profile 設定檔資料夾]  或  /mail [/user 名稱] [/email 地址] [/profile 設定檔資料夾]";
    wstring xml, profile, cuser, cemail; bool yes = false, imp = false, exp = false, mail = false;
    for (int i = 1; i < argc; i++) {
        wstring a = argv[i]; size_t k = 0; while (k < a.size() && (a[k] == L'/' || a[k] == L'-')) k++;
        wstring o = Lower(a.substr(k));
        if (k == 0) { xml = a; continue; }
        if (o == L"import") imp = true;
        else if (o == L"export") exp = true;
        else if (o == L"mail") mail = true;
        else if (o == L"user" && i + 1 < argc) cuser = argv[++i];
        else if (o == L"email" && i + 1 < argc) cemail = argv[++i];
        else if (o == L"y" || o == L"yes") yes = true;
        else if (o == L"profile" && i + 1 < argc) profile = argv[++i];
        else if (o == L"xml" && i + 1 < argc) xml = argv[++i];
        else { CliOut(usage); return 1; }
    }
    if (mail) {
        if (imp || exp) { CliOut(usage); return 1; }
        MailCfg c = DefaultMail(); if (!cuser.empty()) { c.user = cuser; c.email = cuser + L"@" + MailDomain(c.popHost); } if (!cemail.empty()) c.email = cemail;
        if (profile.empty()) profile = DefaultProfile();
        while (!profile.empty() && profile.back() == L'\\') profile.pop_back();
        vector<wstring> lines;
        if (profile.empty() || !LoadPrefs(profile, lines)) { CliOut(L"錯誤：找不到 Thunderbird Profile（prefs.js）。請先手動執行 Thunderbird 一次以產生 Profile。"); return 3; }
        if (TbRunning()) { CliOut(L"錯誤：thunderbird.exe 正在執行，請先關閉。"); return 4; }
        wstring bak, err = ApplyMail(profile, c, bak);
        if (!err.empty()) { CliOut(L"錯誤：" + err); return 6; }
        CliOut(L"已備份：" + bak); CliOut(L"已寫入郵件帳號 " + c.email + L"；郵件目錄 " + MailDir(c.user)); return 0;
    }
    if (imp == exp) { CliOut(usage); return 1; }
    wstring msg; int rc = imp ? TaskImport(xml, profile, yes, msg) : TaskExport(profile, msg);
    CliOut(rc == 0 ? msg : L"錯誤：" + msg);
    return rc;
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int show) {
    {   // 有命令列參數就走 CLI（/tray 除外），不開視窗
        int argc = 0; wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv && argc == 2 && _wcsicmp(argv[1], L"/tray") == 0) g_startHidden = true;
        else if (argv && argc > 1) {
            HANDLE so = GetStdHandle(STD_OUTPUT_HANDLE);   // 已被導向（檔案/管線）就直接用；否則附加到父主控台
            if (!so || so == INVALID_HANDLE_VALUE || GetFileType(so) == FILE_TYPE_UNKNOWN) AttachConsole(ATTACH_PARENT_PROCESS);
            int rc = RunCli(argc, argv); LocalFree(argv); return rc;
        }
        if (argv) LocalFree(argv);
    }
    // 單一執行個體：已在執行就叫出既有視窗（避免排程重複執行）
    HANDLE mtx = CreateMutexW(nullptr, TRUE, L"Local\\CardDavTool_Singleton");
    if (GetLastError() == ERROR_ALREADY_EXISTS) { HWND ex = FindWindowW(kWndClass, nullptr); if (ex && !g_startHidden) PostMessageW(ex, WM_SHOWMAIN, 0, 0); return 0; }

    g_inst = inst;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX ic = { sizeof(ic), ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES | ICC_TAB_CLASSES | ICC_DATE_CLASSES }; InitCommonControlsEx(&ic);
    Gdiplus::GdiplusStartupInput gi; ULONG_PTR tok; Gdiplus::GdiplusStartup(&tok, &gi, nullptr);
    LoadLogo();

    NONCLIENTMETRICSW ncm = { sizeof(ncm) }; SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0);
    LOGFONTW lf = ncm.lfMessageFont; lf.lfHeight = -14; lf.lfWeight = FW_NORMAL; g_font = CreateFontIndirectW(&lf);   // 全域 14px
    LOGFONTW big = lf; big.lfHeight = -26; big.lfWeight = FW_BOLD; g_fontBig = CreateFontIndirectW(&big);
    g_msgTaskbar = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc = { sizeof(wc) }; wc.lpfnWndProc = WndProc; wc.hInstance = inst; wc.lpszClassName = kWndClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW); wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(IDI_ICON1)); wc.hIconSm = wc.hIcon;   // 標題列/工作列圖示
    RegisterClassExW(&wc);

    RECT rc = { 0, 0, 980, 796 }; DWORD st = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    AdjustWindowRect(&rc, st, FALSE);
    HWND hw = CreateWindowExW(WS_EX_CONTROLPARENT, kWndClass, L"Thunderbird CardDAV 匯出／匯入工具  v" APP_VERSION_W, st, CW_USEDEFAULT, CW_USEDEFAULT,
                              rc.right - rc.left, rc.bottom - rc.top, nullptr, nullptr, inst, nullptr);
    if (g_startHidden) { TrayAdd(); ShowWindow(hw, SW_HIDE); }
    else { ShowWindow(hw, show); UpdateWindow(hw); }
    CheckEnv(!g_startHidden);   // 啟動時自動檢查環境

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (IsDialogMessageW(hw, &msg)) continue;
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
    delete g_logo; if (g_logoStream) g_logoStream->Release();
    Gdiplus::GdiplusShutdown(tok);
    CoUninitialize();
    if (mtx) CloseHandle(mtx);
    return (int)msg.wParam;
}
