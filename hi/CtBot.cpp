#define WINVER 0x0A00
#define _WIN32_WINNT 0x0A00
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <dwmapi.h>
#include <winhttp.h>
#include <string>
#include <utility>
#include <cstdio>
#include <cstdlib>
#include <cctype>
#include <cwctype>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "winhttp.lib")

#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

#define CLS         L"ApplicationFrameWindow"
#define CLS_MSG     L"ApplicationFrameWindowMsg"
#define WM_RESULT   (WM_APP + 1)
#define WM_RECREATE (WM_APP + 2)
#define HOTKEY_ID(i) (0x100 + (i))
enum { HK_TOGGLE = 1, HK_ASK, HK_GRAB, HK_OPACITY };

static const COLORREF C_BG     = RGB(243, 243, 243);
static const COLORREF C_HEAD   = RGB(251, 251, 251);
static const COLORREF C_CARD   = RGB(255, 255, 255);
static const COLORREF C_BORDER = RGB(224, 224, 224);
static const COLORREF C_TEXT   = RGB(26, 26, 26);
static const COLORREF C_MUTED  = RGB(96, 96, 96);
static const COLORREF C_HOVER  = RGB(233, 233, 233);
static const COLORREF C_LINE   = RGB(237, 237, 237);

// ─────────────────────────────── globals ────────────────────────────────────
static HINSTANCE g_inst;
static HWND g_hwnd, g_msg, g_q, g_a;
static HBRUSH g_brBg, g_brHead, g_brEdit, g_brBorder, g_brCard, g_brHover;
static HFONT g_font, g_fontBold, g_fontSym, g_fontIcon, g_fontSmall;
static UINT g_dpi = 96;
static RECT g_btn[4], g_lastClient{}, g_card{};
static int g_hot = -1, g_press = -1, g_statusY = 0, g_crumbY = 0, g_splitY = 0;
static bool g_drag = false, g_quitting = false;
static POINT g_from{};
static RECT g_dragRect{};
static std::wstring g_status = L"F9 grab + ask   F10 ask   F8 dock   F7 opacity";
static LONG g_req = 0;
static std::wstring g_ini;

// ─────────────────────────────── config ─────────────────────────────────────
struct Config {
    int  mode = 0;
    bool hideFromCapture = true;
    bool dockToViewport = true;
    bool requireTitleMatch = true;
    std::wstring targetTitle = L"CodeTantra";
    std::wstring targetExe;
    int  xPct = 1, yPct = 66, wPct = 30, hPct = 32;
    int  margin = 6;
    int  opacity = 255;
    int  pollMs = 100;

    std::wstring apiBase = L"https://api.openai.com/v1/chat/completions";
    std::wstring apiKey;
    std::wstring apiModel = L"gpt-4o-mini";
    std::wstring systemPrompt =
        L"Answer the exam question. Be terse. Give the final answer first, then one or two lines "
        L"of reasoning. If it is multiple choice, name the option letter and its text.";
    int  maxTokens = 900;
    int  temperatureX10 = 3;
    int  timeoutMs = 60000;
    bool autoGrab = true;

    int hkToggle = VK_F8, hkAsk = VK_F10, hkGrab = VK_F9, hkOpacity = VK_F7;

    int freeX = -1, freeY = -1, freeW = 420, freeH = 300;
};
static Config g_cfg;

static std::wstring ExeDir() {
    wchar_t p[MAX_PATH]{};
    DWORD n = GetModuleFileNameW(nullptr, p, MAX_PATH);
    if (!n) return L".";
    std::wstring s(p, n);
    size_t sl = s.find_last_of(L'\\');
    if (sl != std::wstring::npos) s.resize(sl);
    return s;
}

static std::wstring PathJoin(const std::wstring& a, const std::wstring& b) {
    if (a.empty()) return b;
    std::wstring r = a;
    if (r.back() != L'\\') r.push_back(L'\\');
    r += b;
    return r;
}

static bool FileExists(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static std::wstring Trim(const std::wstring& s) {
    size_t b = s.find_first_not_of(L" \t\r\n");
    if (b == std::wstring::npos) return L"";
    size_t e = s.find_last_not_of(L" \t\r\n");
    return s.substr(b, e - b + 1);
}

static std::string ToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

static std::wstring FromUtf8(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}

static std::wstring ClipboardText() {
    std::wstring out;
    if (!OpenClipboard(nullptr)) return out;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
        auto* p = (const wchar_t*)GlobalLock(h);
        if (p) { out = p; GlobalUnlock(h); }
    }
    CloseClipboard();
    return out;
}

static bool SetClipboardText(const std::wstring& s) {
    if (!OpenClipboard(nullptr)) return false;
    EmptyClipboard();
    size_t bytes = (s.size() + 1) * sizeof(wchar_t);
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!g) { CloseClipboard(); return false; }
    if (auto* p = GlobalLock(g)) {
        memcpy(p, s.c_str(), bytes);
        GlobalUnlock(g);
        SetClipboardData(CF_UNICODETEXT, g);
    }
    CloseClipboard();
    return true;
}

static int Sc(int v) { return MulDiv(v, (int)g_dpi, 96); }

static void Log(const std::wstring& line) {
    std::wstring p = PathJoin(ExeDir(), L"panel.log");
    HANDLE f = CreateFileW(p.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t pre[64]{};
    wsprintfW(pre, L"[%02d:%02d:%02d] ", st.wHour, st.wMinute, st.wSecond);
    std::string a = ToUtf8(std::wstring(pre) + line + L"\r\n");
    DWORD w = 0;
    SetFilePointer(f, 0, nullptr, FILE_END);
    WriteFile(f, a.data(), (DWORD)a.size(), &w, nullptr);
    CloseHandle(f);
}

static int KeyFromName(const std::wstring& s, int def) {
    if (s.size() >= 2 && (s[0] == L'F' || s[0] == L'f')) {
        int n = _wtoi(s.c_str() + 1);
        if (n >= 1 && n <= 24) return VK_F1 + n - 1;
    }
    if (!_wcsicmp(s.c_str(), L"none")) return 0;
    if (s.size() == 1) {
        wchar_t ch = (wchar_t)towupper(s[0]);
        if ((ch >= L'A' && ch <= L'Z') || (ch >= L'0' && ch <= L'9')) return ch;
    }
    return def;
}

static std::wstring KeyToName(int vk) {
    if (vk >= VK_F1 && vk <= VK_F24) {
        wchar_t b[8]{};
        wsprintfW(b, L"F%d", vk - VK_F1 + 1);
        return b;
    }
    if (!vk) return L"none";
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::wstring(1, (wchar_t)vk);
    return L"none";
}

static void SaveConfig() {
    if (g_ini.empty()) return;
    auto S = [&](const wchar_t* s, const wchar_t* k, const std::wstring& v) {
        WritePrivateProfileStringW(s, k, v.c_str(), g_ini.c_str());
    };
    auto I = [&](const wchar_t* s, const wchar_t* k, int v) {
        wchar_t b[32]{};
        wsprintfW(b, L"%d", v);
        WritePrivateProfileStringW(s, k, b, g_ini.c_str());
    };
    const Config& c = g_cfg;
    I(L"window", L"mode", c.mode);
    I(L"window", L"hide_from_capture", c.hideFromCapture ? 1 : 0);
    I(L"window", L"dock_to_viewport", c.dockToViewport ? 1 : 0);
    I(L"window", L"require_title_match", c.requireTitleMatch ? 1 : 0);
    S(L"window", L"target_title", c.targetTitle);
    S(L"window", L"target_exe", c.targetExe);
    I(L"window", L"panel_x_pct", c.xPct);
    I(L"window", L"panel_y_pct", c.yPct);
    I(L"window", L"panel_w_pct", c.wPct);
    I(L"window", L"panel_h_pct", c.hPct);
    I(L"window", L"margin", c.margin);
    I(L"window", L"opacity", c.opacity);
    I(L"window", L"poll_ms", c.pollMs);
    I(L"window", L"free_x", c.freeX);
    I(L"window", L"free_y", c.freeY);
    I(L"window", L"free_w", c.freeW);
    I(L"window", L"free_h", c.freeH);
    S(L"api", L"api_base", c.apiBase);
    S(L"api", L"api_key", c.apiKey);
    S(L"api", L"api_model", c.apiModel);
    S(L"api", L"system_prompt", c.systemPrompt);
    I(L"api", L"max_tokens", c.maxTokens);
    I(L"api", L"temperature_x10", c.temperatureX10);
    I(L"api", L"timeout_ms", c.timeoutMs);
    I(L"api", L"auto_grab", c.autoGrab ? 1 : 0);
    S(L"keys", L"toggle_dock", KeyToName(c.hkToggle));
    S(L"keys", L"ask", KeyToName(c.hkAsk));
    S(L"keys", L"grab_ask", KeyToName(c.hkGrab));
    S(L"keys", L"opacity", KeyToName(c.hkOpacity));
}

static void LoadConfig() {
    g_ini = PathJoin(ExeDir(), L"panel.ini");
    bool fresh = !FileExists(g_ini);

    auto S = [&](const wchar_t* s, const wchar_t* k, const std::wstring& d) {
        wchar_t b[4096]{};
        GetPrivateProfileStringW(s, k, d.c_str(), b, 4096, g_ini.c_str());
        return std::wstring(b);
    };
    auto I = [&](const wchar_t* s, const wchar_t* k, int d) {
        return (int)GetPrivateProfileIntW(s, k, d, g_ini.c_str());
    };

    Config& c = g_cfg;
    c.mode = I(L"window", L"mode", 0);
    c.hideFromCapture = I(L"window", L"hide_from_capture", 1) != 0;
    c.dockToViewport = I(L"window", L"dock_to_viewport", 1) != 0;
    c.requireTitleMatch = I(L"window", L"require_title_match", 1) != 0;
    c.targetTitle = S(L"window", L"target_title", L"CodeTantra");
    c.targetExe = Trim(S(L"window", L"target_exe", L""));
    c.xPct = I(L"window", L"panel_x_pct", 1);
    c.yPct = I(L"window", L"panel_y_pct", 66);
    c.wPct = I(L"window", L"panel_w_pct", 30);
    c.hPct = I(L"window", L"panel_h_pct", 32);
    c.margin = I(L"window", L"margin", 6);
    c.opacity = I(L"window", L"opacity", 255);
    c.pollMs = I(L"window", L"poll_ms", 100);
    c.freeX = I(L"window", L"free_x", -1);
    c.freeY = I(L"window", L"free_y", -1);
    c.freeW = I(L"window", L"free_w", 420);
    c.freeH = I(L"window", L"free_h", 300);
    c.apiBase = S(L"api", L"api_base", c.apiBase);
    c.apiKey = Trim(S(L"api", L"api_key", L""));
    c.apiModel = S(L"api", L"api_model", c.apiModel);
    c.systemPrompt = S(L"api", L"system_prompt", c.systemPrompt);
    c.maxTokens = I(L"api", L"max_tokens", 900);
    c.temperatureX10 = I(L"api", L"temperature_x10", 3);
    c.timeoutMs = I(L"api", L"timeout_ms", 60000);
    c.autoGrab = I(L"api", L"auto_grab", 1) != 0;
    c.hkToggle = KeyFromName(S(L"keys", L"toggle_dock", L"F8"), VK_F8);
    c.hkAsk = KeyFromName(S(L"keys", L"ask", L"F10"), VK_F10);
    c.hkGrab = KeyFromName(S(L"keys", L"grab_ask", L"F9"), VK_F9);
    c.hkOpacity = KeyFromName(S(L"keys", L"opacity", L"F7"), VK_F7);

    if (c.pollMs < 40) c.pollMs = 40;
    if (c.pollMs > 500) c.pollMs = 500;
    if (c.mode < 0 || c.mode > 2) c.mode = 0;
    if (c.opacity < 60) c.opacity = 60;
    if (c.opacity > 255) c.opacity = 255;
    if (c.freeW < 260) c.freeW = 260;
    if (c.freeH < 200) c.freeH = 200;
    if (c.xPct < 0) c.xPct = 0;
    if (c.yPct < 0) c.yPct = 0;
    if (c.wPct < 10) c.wPct = 10;
    if (c.hPct < 10) c.hPct = 10;

    if (fresh) SaveConfig();
}

// ─────────────────────────────── json ───────────────────────────────────────
static void AppendEscaped(std::string& o, const std::string& s) {
    for (unsigned char c : s) {
        switch (c) {
        case '"':  o += "\\\""; break;
        case '\\': o += "\\\\"; break;
        case '\n': o += "\\n";  break;
        case '\r': o += "\\r";  break;
        case '\t': o += "\\t";  break;
        default:
            if (c < 0x20) { char b[8]{}; sprintf_s(b, "\\u%04x", c); o += b; }
            else o.push_back((char)c);
        }
    }
}

static std::string JsonEscape(const std::wstring& s) {
    std::string o;
    o.reserve(s.size() + 16);
    AppendEscaped(o, ToUtf8(s));
    return o;
}

static bool ReadJsonString(const std::string& b, size_t& i, std::string& out) {
    if (i >= b.size() || b[i] != '"') return false;
    ++i;
    out.clear();
    while (i < b.size()) {
        char c = b[i++];
        if (c == '"') return true;
        if (c != '\\') { out.push_back(c); continue; }
        if (i >= b.size()) return false;
        char e = b[i++];
        switch (e) {
        case 'n': out.push_back('\n'); break;
        case 'r': out.push_back('\r'); break;
        case 't': out.push_back('\t'); break;
        case 'b': out.push_back('\b'); break;
        case 'f': out.push_back('\f'); break;
        case '/': out.push_back('/');  break;
        case '"': out.push_back('"');  break;
        case '\\': out.push_back('\\'); break;
        case 'u': {
            if (i + 4 > b.size()) return false;
            unsigned cp = 0;
            for (int k = 0; k < 4; ++k) {
                char h = b[i++];
                cp <<= 4;
                if (h >= '0' && h <= '9') cp |= (unsigned)(h - '0');
                else if (h >= 'a' && h <= 'f') cp |= (unsigned)(h - 'a' + 10);
                else if (h >= 'A' && h <= 'F') cp |= (unsigned)(h - 'A' + 10);
                else return false;
            }
            if (cp >= 0xD800 && cp <= 0xDBFF && i + 6 <= b.size() &&
                b[i] == '\\' && b[i + 1] == 'u') {
                size_t save = i;
                i += 2;
                unsigned lo = 0;
                bool ok = true;
                for (int k = 0; k < 4; ++k) {
                    char h = b[i++];
                    lo <<= 4;
                    if (h >= '0' && h <= '9') lo |= (unsigned)(h - '0');
                    else if (h >= 'a' && h <= 'f') lo |= (unsigned)(h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F') lo |= (unsigned)(h - 'A' + 10);
                    else { ok = false; break; }
                }
                if (ok && lo >= 0xDC00 && lo <= 0xDFFF) {
                    unsigned full = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
                    wchar_t w[2]{ (wchar_t)full, 0 };
                    out += ToUtf8(std::wstring(w, 2));
                } else {
                    i = save;
                    out += ToUtf8(std::wstring(1, (wchar_t)cp));
                }
            } else {
                out += ToUtf8(std::wstring(1, (wchar_t)cp));
            }
            break;
        }
        default: out.push_back(e);
        }
    }
    return false;
}

static bool FindField(const std::string& b, const char* field, std::string& out) {
    std::string pat = std::string("\"") + field + "\"";
    size_t p = b.find(pat);
    while (p != std::string::npos) {
        size_t i = p + pat.size();
        while (i < b.size() && isspace((unsigned char)b[i])) ++i;
        if (i < b.size() && b[i] == ':') {
            ++i;
            while (i < b.size() && isspace((unsigned char)b[i])) ++i;
            if (i < b.size() && b[i] == '"') return ReadJsonString(b, i, out);
            size_t e = i;
            while (e < b.size() && b[e] != ',' && b[e] != '}' && b[e] != ']') ++e;
            out = b.substr(i, e - i);
            return true;
        }
        p = b.find(pat, p + 1);
    }
    return false;
}

// ─────────────────────────────── api ────────────────────────────────────────
struct ApiResult { bool ok; std::wstring text; };

static std::string BuildBody(const std::wstring& q) {
    const Config& c = g_cfg;
    char t[16]{};
    sprintf_s(t, "%.1f", c.temperatureX10 / 10.0);
    std::string b;
    b.reserve(q.size() * 3 + 512);
    b += "{\"model\":\"" + JsonEscape(c.apiModel) + "\"";
    b += ",\"max_tokens\":" + std::to_string(c.maxTokens);
    b += ",\"temperature\":" + std::string(t);
    b += ",\"messages\":[{\"role\":\"system\",\"content\":\"" + JsonEscape(c.systemPrompt) + "\"}";
    b += ",{\"role\":\"user\",\"content\":\"" + JsonEscape(q) + "\"}]}";
    return b;
}

static ApiResult ApiAsk(const std::wstring& question) {
    ApiResult r{ false, L"" };
    const Config& c = g_cfg;

    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256]{}, path[4096]{}, extra[1024]{};
    uc.lpszHostName = host;     uc.dwHostNameLength = _countof(host) - 1;
    uc.lpszUrlPath = path;      uc.dwUrlPathLength = _countof(path) - 1;
    uc.lpszExtraInfo = extra;   uc.dwExtraInfoLength = _countof(extra) - 1;

    if (!WinHttpCrackUrl(c.apiBase.c_str(), 0, 0, &uc)) { r.text = L"invalid api_base"; return r; }
    if (uc.nPort == 0) { r.text = L"api_base has no port"; return r; }
    bool secure = uc.nScheme == INTERNET_SCHEME_HTTPS;
    std::wstring fullPath = std::wstring(path) + extra;
    if (fullPath.empty()) fullPath = L"/";

    HINTERNET ses = WinHttpOpen(L"panel/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) { r.text = L"WinHttpOpen failed"; return r; }
    WinHttpSetTimeouts(ses, c.timeoutMs, c.timeoutMs, c.timeoutMs, c.timeoutMs);

    HINTERNET con = WinHttpConnect(ses, host, uc.nPort, 0);
    if (!con) { WinHttpCloseHandle(ses); r.text = L"connect failed"; return r; }

    HINTERNET req = WinHttpOpenRequest(con, L"POST", fullPath.c_str(), nullptr,
                                       WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                       secure ? WINHTTP_FLAG_SECURE : 0);
    if (!req) {
        WinHttpCloseHandle(con);
        WinHttpCloseHandle(ses);
        r.text = L"open request failed";
        return r;
    }

    std::wstring hdrs = L"Content-Type: application/json\r\n";
    if (!c.apiKey.empty()) hdrs += L"Authorization: Bearer " + c.apiKey + L"\r\n";
    WinHttpAddRequestHeaders(req, hdrs.c_str(), (DWORD)hdrs.size(),
                             WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);

    std::string body = BuildBody(question);
    if (!WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, (LPVOID)body.data(),
                            (DWORD)body.size(), (DWORD)body.size(), 0) ||
        !WinHttpReceiveResponse(req, nullptr)) {
        r.text = L"network error";
        WinHttpCloseHandle(req); WinHttpCloseHandle(con); WinHttpCloseHandle(ses);
        return r;
    }

    std::string raw;
    raw.reserve(16384);
    DWORD avail = 0;
    while (WinHttpQueryDataAvailable(req, &avail) && avail) {
        size_t at = raw.size();
        raw.resize(at + avail);
        DWORD got = 0;
        if (!WinHttpReadData(req, raw.data() + at, avail, &got) || !got) { raw.resize(at); break; }
        raw.resize(at + got);
        if (raw.size() > 4u * 1024 * 1024) break;
    }

    DWORD code = 0, len = sizeof(code);
    WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &code, &len, WINHTTP_NO_HEADER_INDEX);

    WinHttpCloseHandle(req); WinHttpCloseHandle(con); WinHttpCloseHandle(ses);

    if (code == 200) {
        std::string content;
        if (FindField(raw, "content", content) && !content.empty()) {
            r.ok = true;
            r.text = FromUtf8(content);
        } else {
            r.text = L"no content in response";
        }
        return r;
    }

    std::string msg;
    if (FindField(raw, "message", msg) && !msg.empty())
        r.text = L"HTTP " + std::to_wstring(code) + L": " + FromUtf8(msg);
    else
        r.text = L"HTTP " + std::to_wstring(code);
    return r;
}

// ─────────────────────────────── dock ───────────────────────────────────────
static CRITICAL_SECTION g_cs;
static HWND g_our = nullptr, g_target = nullptr, g_host = nullptr;
static LONG_PTR g_savedStyle = 0, g_savedEx = 0;
static bool g_haveSaved = false;
static volatile LONG g_stop = 0;
static HANDLE g_thread = nullptr, g_raiser = nullptr;
static int g_mode = -1;
static ULONGLONG g_dockAt = 0;
static bool g_checked = false;
struct Lk {
    Lk() { EnterCriticalSection(&g_cs); }
    ~Lk() { LeaveCriticalSection(&g_cs); }
};
static int Mode() { return g_mode < 0 ? g_cfg.mode : g_mode; }

static bool IsElevated() {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return false;
    TOKEN_ELEVATION te{};
    DWORD cb = sizeof(te);
    bool r = false;
    if (GetTokenInformation(tok, TokenElevation, &te, cb, &cb)) r = te.TokenIsElevated != 0;
    CloseHandle(tok);
    return r;
}

static bool RelaunchElevated() {
    wchar_t exe[MAX_PATH]{};
    if (!GetModuleFileNameW(nullptr, exe, MAX_PATH)) return false;

    std::wstring dir = exe;
    size_t sl = dir.find_last_of(L'\\');
    if (sl != std::wstring::npos) dir.resize(sl);

    wchar_t helper[MAX_PATH]{};
    if (PathCombineW(helper, dir.c_str(), L"elevate.exe") && FileExists(helper)) {
        std::wstring cmd = L"\"" + std::wstring(helper) + L"\" \"" + std::wstring(exe) + L"\"";
        STARTUPINFOW si{ sizeof(si) };
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(helper, cmd.data(), nullptr, nullptr, FALSE,
                           CREATE_UNICODE_ENVIRONMENT, nullptr, dir.c_str(), &si, &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return true;
        }
    }

    std::wstring args = GetCommandLineW();
    if (!args.empty() && args[0] == L'"') {
        size_t e = args.find(L'"', 1);
        args = (e == std::wstring::npos) ? L"" : args.substr(e + 1);
    } else {
        size_t sp = args.find(L' ');
        args = (sp == std::wstring::npos) ? L"" : args.substr(sp + 1);
    }
    args = Trim(args);

    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    sei.lpVerb = L"runas";
    sei.lpFile = exe;
    sei.lpParameters = args.empty() ? nullptr : args.c_str();
    sei.lpDirectory = dir.c_str();
    sei.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&sei) != FALSE;
}

static bool ProcNameOf(HWND h, std::wstring& out) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (!pid) return false;
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return false;
    wchar_t buf[MAX_PATH * 2]{};
    DWORD n = (DWORD)_countof(buf);
    BOOL ok = QueryFullProcessImageNameW(p, 0, buf, &n);
    CloseHandle(p);
    if (!ok) return false;
    std::wstring s(buf, n);
    size_t sl = s.find_last_of(L"\\/");
    out = (sl == std::wstring::npos) ? s : s.substr(sl + 1);
    return true;
}

static bool IsBrowserExe(const std::wstring& pn) {
    static const wchar_t* k[] = {
        L"chrome.exe", L"msedge.exe", L"brave.exe", L"vivaldi.exe",
        L"opera.exe", L"firefox.exe", L"librewolf.exe", L"waterfox.exe"
    };
    for (auto* e : k) if (!_wcsicmp(pn.c_str(), e)) return true;
    return false;
}

struct FindCtx {
    HWND best = nullptr;
    long long area = 0;
    const wchar_t* title = nullptr;
    const wchar_t* exe = nullptr;
    DWORD self = 0;
    bool byExe = false;
};

static BOOL CALLBACK EnumProc(HWND h, LPARAM lp) {
    auto* c = (FindCtx*)lp;
    if (!IsWindowVisible(h)) return TRUE;
    if (GetWindowLongPtrW(h, GWL_STYLE) & WS_CHILD) return TRUE;

    RECT r{};
    if (!GetWindowRect(h, &r)) return TRUE;
    long long w = r.right - r.left, ht = r.bottom - r.top;
    if (w < 320 || ht < 240) return TRUE;

    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid == c->self) return TRUE;

    wchar_t cls[64]{};
    GetClassNameW(h, cls, 64);
    if (!_wcsicmp(cls, L"Shell_TrayWnd") || !_wcsicmp(cls, L"Progman") ||
        !_wcsicmp(cls, L"WorkerW") || !_wcsicmp(cls, L"Windows.UI.Core.CoreWindow") ||
        !_wcsicmp(cls, L"XamlExplorerHostIslandWindow") ||
        !_wcsicmp(cls, L"MultitaskingViewFrame")) return TRUE;

    bool match = false;
    if (c->byExe) {
        std::wstring pn;
        if (ProcNameOf(h, pn)) {
            if (c->exe && *c->exe) match = !_wcsicmp(pn.c_str(), c->exe);
            else match = IsBrowserExe(pn);
        }
    } else if (c->title && *c->title) {
        wchar_t t[512]{};
        GetWindowTextW(h, t, 512);
        if (t[0] && StrStrIW(t, c->title)) match = true;
    }
    if (!match) return TRUE;

    long long a = w * ht;
    if (a > c->area) { c->area = a; c->best = h; }
    return TRUE;
}

static HWND FindExamWindow() {
    FindCtx c{};
    c.self = GetCurrentProcessId();
    c.title = g_cfg.targetTitle.c_str();
    EnumWindows(EnumProc, (LPARAM)&c);
    if (c.best) return c.best;
    if (g_cfg.requireTitleMatch && g_cfg.targetExe.empty()) return nullptr;

    c.best = nullptr;
    c.area = 0;
    c.byExe = true;
    c.exe = g_cfg.targetExe.c_str();
    EnumWindows(EnumProc, (LPARAM)&c);
    return c.best;
}

static void Geometry(const RECT& cr, int& x, int& y, int& w, int& h) {
    const Config& c = g_cfg;
    int cw = cr.right - cr.left, ch = cr.bottom - cr.top;
    if (cw < 120) cw = 120;
    if (ch < 120) ch = 120;
    w = cw * c.wPct / 100;
    h = ch * c.hPct / 100;
    x = cw * c.xPct / 100;
    y = ch * c.yPct / 100;
    int m = Sc(c.margin);
    if (w < Sc(200)) w = Sc(200);
    if (h < Sc(150)) h = Sc(150);
    if (x + w > cw - m) x = cw - w - m;
    if (y + h > ch - m) y = ch - h - m;
    if (x < m) x = m;
    if (y < m) y = m;
}

static bool ApplyCaptureHide(HWND hwnd) {
    if (SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE)) return true;
    return SetWindowDisplayAffinity(hwnd, WDA_MONITOR) != 0;
}

static bool IsSelfOrAncestor(HWND h) {
    while (h) {
        if (h == g_our) return true;
        h = GetParent(h);
    }
    return false;
}

struct HostCtx { HWND found = nullptr; long long area = 0; };

static BOOL CALLBACK HostProc(HWND h, LPARAM lp) {
    auto* c = (HostCtx*)lp;
    wchar_t cls[64]{};
    GetClassNameW(h, cls, 64);
    if (_wcsicmp(cls, L"Chrome_RenderWidgetHostHWND")) return TRUE;
    if (!IsWindowVisible(h)) return TRUE;
    RECT r{};
    if (!GetWindowRect(h, &r)) return TRUE;
    long long a = (long long)(r.right - r.left) * (r.bottom - r.top);
    if (a > c->area) { c->area = a; c->found = h; }
    return TRUE;
}

static HWND FindRenderHost(HWND target) {
    if (!g_cfg.dockToViewport) return target;
    HostCtx c{};
    EnumChildWindows(target, HostProc, (LPARAM)&c);
    if (c.found) {
        RECT r{};
        if (GetClientRect(c.found, &r) && r.right > 200 && r.bottom > 200) return c.found;
    }
    return target;
}

static void Detach(HWND hwnd);

static bool Attach(HWND hwnd, HWND target) {
    if (!hwnd || !IsWindow(hwnd) || !target || !IsWindow(target)) return false;
    if (IsIconic(target)) return false;

    HWND host = FindRenderHost(target);
    if (!host || !IsWindow(host)) host = target;
    if (GetParent(hwnd) == host) { g_host = host; g_target = target; return true; }
    if (GetParent(hwnd)) Detach(hwnd);

    if (!g_haveSaved) {
        g_savedStyle = GetWindowLongPtrW(hwnd, GWL_STYLE);
        g_savedEx = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        g_haveSaved = true;
    }

    SetParent(hwnd, host);
    g_host = host;

    LONG_PTR st = GetWindowLongPtrW(hwnd, GWL_STYLE);
    st &= ~(LONG_PTR)(WS_POPUP | WS_CAPTION | WS_THICKFRAME | WS_SYSMENU |
                      WS_MINIMIZEBOX | WS_MAXIMIZEBOX);
    st |= WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN;
    SetWindowLongPtrW(hwnd, GWL_STYLE, st);

    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    ex &= ~(LONG_PTR)WS_EX_APPWINDOW;
    ex |= WS_EX_TOOLWINDOW;
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);

    RECT cr{};
    GetClientRect(host, &cr);
    int x, y, w, h;
    Geometry(cr, x, y, w, h);
    SetWindowPos(hwnd, HWND_TOP, x, y, w, h,
                 SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    RedrawWindow(hwnd, nullptr, nullptr,
                 RDW_INVALIDATE | RDW_FRAME | RDW_ALLCHILDREN | RDW_UPDATENOW);
    if (g_cfg.hideFromCapture) ApplyCaptureHide(hwnd);
    g_dockAt = 0;
    g_checked = false;
    Log(L"attached");
    g_target = target;
    return GetParent(hwnd) == host;
}

static void Detach(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    if (GetParent(hwnd)) {
        SetParent(hwnd, nullptr);
        if (g_haveSaved) {
            SetWindowLongPtrW(hwnd, GWL_STYLE, g_savedStyle);
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, g_savedEx);
        }
        RECT r{};
        GetWindowRect(hwnd, &r);
        SetWindowPos(hwnd, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top,
                     SWP_NOACTIVATE | SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        g_haveSaved = false;
    }
    g_target = nullptr;
    g_host = nullptr;
    g_dockAt = 0;
    g_checked = false;
    Log(L"detached");
}

static DWORD WINAPI Raiser(LPVOID) {
    for (;;) {
        if (InterlockedCompareExchange(&g_stop, 0, 0) == 1) break;
        {
            Lk l;
            if (g_our && IsWindow(g_our)) {
                if (GetParent(g_our))
                    SetWindowPos(g_our, HWND_TOP, 0, 0, 0, 0,
                                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                else
                    SetWindowPos(g_our, HWND_TOPMOST, 0, 0, 0, 0,
                                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            }
        }
        Sleep(25);
    }
    return 0;
}

static DWORD WINAPI Watch(LPVOID) {
    ULONGLONG lastScan = 0;
    for (;;) {
        if (InterlockedCompareExchange(&g_stop, 0, 0) == 1) break;
        {
            Lk l;
            if (g_our && !IsWindow(g_our)) {
                g_our = nullptr;
                g_target = nullptr;
                g_host = nullptr;
                if (g_msg) PostMessageW(g_msg, WM_RECREATE, 0, 0);
            }
            if (g_our && Mode() != 0) {
                if (g_target && !IsWindow(g_target)) {
                    bool wasDocked = GetParent(g_our) != nullptr;
                    Detach(g_our);
                    if (wasDocked) {
                        g_mode = 2;
                        Log(L"target died while docked, overlay for this session");
                    }
                }
                if (!g_target) {
                    ULONGLONG now = GetTickCount64();
                    if (now - lastScan >= 500) {
                        lastScan = now;
                        HWND t = FindExamWindow();
                        if (t && !IsIconic(t)) {
                            g_target = t;
                            if (Mode() == 1) Attach(g_our, t);
                        }
                    }
                } else if (Mode() == 1) {
                    if (!g_host || !IsWindow(g_host)) {
                        HWND t = FindExamWindow();
                        if (t) {
                            g_target = t;
                            Attach(g_our, t);
                        } else {
                            Detach(g_our);
                            g_mode = 0;
                            Log(L"host lost, overlay for this session");
                        }
                    } else if (GetParent(g_our) != g_host) {
                        Attach(g_our, g_target);
                    } else {
                        RECT cr{};
                        GetClientRect(g_host, &cr);
                        int x, y, w, h;
                        Geometry(cr, x, y, w, h);
                        RECT cur{};
                        GetWindowRect(g_our, &cur);
                        MapWindowPoints(HWND_DESKTOP, g_host, (POINT*)&cur, 2);
                        bool same = cur.left == x && cur.top == y &&
                                    cur.right - cur.left == w && cur.bottom - cur.top == h;
                        if (!same)
                            SetWindowPos(g_our, HWND_TOP, x, y, w, h,
                                         SWP_NOACTIVATE | SWP_SHOWWINDOW);
                    }
                } else if (IsIconic(g_target)) {
                    if (IsWindowVisible(g_our)) ShowWindow(g_our, SW_HIDE);
                } else {
                    RECT cr{};
                    GetClientRect(g_target, &cr);
                    int x, y, w, h;
                    Geometry(cr, x, y, w, h);
                    POINT o{ 0, 0 };
                    ClientToScreen(g_target, &o);
                    SetWindowPos(g_our, HWND_TOPMOST, o.x + x, o.y + y, w, h,
                                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
                }

                if (GetParent(g_our)) {
                    ULONGLONG now = GetTickCount64();
                    if (!g_dockAt) {
                        g_dockAt = now;
                    } else if (!g_checked && now - g_dockAt > 2000) {
                        g_checked = true;
                        RECT wr{};
                        GetWindowRect(g_our, &wr);
                        POINT pt{ (wr.left + wr.right) / 2, (wr.top + wr.bottom) / 2 };
                        if (!IsSelfOrAncestor(WindowFromPoint(pt))) {
                            Log(L"docked but occluded, falling back to overlay");
                            Detach(g_our);
                            g_mode = 0;
                        }
                    }
                }
            }
        }
        Sleep(g_cfg.pollMs);
    }
    return 0;
}

// ─────────────────────────────── ui ─────────────────────────────────────────
static int HeaderH() { return Sc(32); }

static void Status(const std::wstring& s) {
    g_status = s;
    if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
}

static std::wstring TextOf(HWND h) {
    int n = GetWindowTextLengthW(h);
    if (n <= 0) return L"";
    std::wstring s((size_t)n + 1, L'\0');
    GetWindowTextW(h, s.data(), n + 1);
    s.resize((size_t)n);
    return s;
}

static void ApplyOpacity() {
    if (!g_hwnd) return;
    LONG_PTR ex = GetWindowLongPtrW(g_hwnd, GWL_EXSTYLE);
    if (g_cfg.opacity < 255) {
        if (!(ex & WS_EX_LAYERED))
            SetWindowLongPtrW(g_hwnd, GWL_EXSTYLE, ex | WS_EX_LAYERED);
        SetLayeredWindowAttributes(g_hwnd, 0, (BYTE)g_cfg.opacity, LWA_ALPHA);
    } else if (ex & WS_EX_LAYERED) {
        SetWindowLongPtrW(g_hwnd, GWL_EXSTYLE, ex & ~(LONG_PTR)WS_EX_LAYERED);
    }
}

static HFONT MakeFont(int pt, int weight, const wchar_t* face) {
    return CreateFontW(-MulDiv(pt, (int)g_dpi, 72), 0, 0, 0, weight, 0, 0, 0,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
}

static void ApplyFonts() {
    if (g_font) { DeleteObject(g_font); g_font = nullptr; }
    if (g_fontBold) { DeleteObject(g_fontBold); g_fontBold = nullptr; }
    if (g_fontSym) { DeleteObject(g_fontSym); g_fontSym = nullptr; }
    if (g_fontIcon) { DeleteObject(g_fontIcon); g_fontIcon = nullptr; }
    if (g_fontSmall) { DeleteObject(g_fontSmall); g_fontSmall = nullptr; }
    g_font = MakeFont(9, FW_NORMAL, L"Segoe UI");
    g_fontBold = MakeFont(10, FW_SEMIBOLD, L"Segoe UI");
    g_fontSym = MakeFont(9, FW_NORMAL, L"Segoe UI Symbol");
    g_fontIcon = MakeFont(9, FW_NORMAL, L"Segoe MDL2 Assets");
    g_fontSmall = MakeFont(8, FW_NORMAL, L"Segoe UI");
    if (g_q) SendMessageW(g_q, WM_SETFONT, (WPARAM)g_font, TRUE);
    if (g_a) SendMessageW(g_a, WM_SETFONT, (WPARAM)g_font, TRUE);
}

static void Layout(HWND hwnd) {
    if (!g_q || !g_a) return;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    if (EqualRect(&rc, &g_lastClient) && g_statusY) return;
    g_lastClient = rc;

    int pad = Sc(10), hh = HeaderH(), bw = Sc(28), bh = Sc(24), gap = Sc(2);
    int x = rc.right - pad - 4 * bw - 3 * gap;
    int y = Sc(4);
    for (int i = 0; i < 4; ++i) {
        g_btn[i] = { x, y, x + bw, y + bh };
        x += bw + gap;
    }

    g_crumbY = hh + Sc(2);
    int cardTop = g_crumbY + Sc(15);
    int statusH = Sc(15);
    int bottom = rc.bottom - pad - statusH;
    if (bottom - cardTop < Sc(56)) bottom = cardTop + Sc(56);

    g_card = { pad, cardTop, rc.right - pad, bottom };
    if (g_card.right - g_card.left < Sc(60)) g_card.right = g_card.left + Sc(60);

    int in = Sc(7);
    int innerTop = cardTop + in;
    int innerBottom = bottom - in;
    int innerH = innerBottom - innerTop;
    if (innerH < Sc(28)) innerH = Sc(28);
    int qH = innerH * 42 / 100;
    int w = g_card.right - g_card.left - 2 * in;
    g_splitY = innerTop + qH + Sc(2);
    g_statusY = bottom + Sc(2);

    MoveWindow(g_q, pad + in, innerTop, w, qH, TRUE);
    MoveWindow(g_a, pad + in, g_splitY + Sc(2), w, innerH - qH - Sc(4), TRUE);
    InvalidateRect(hwnd, nullptr, TRUE);
}

static void CycleOpacity() {
    int o = g_cfg.opacity;
    o = (o == 255) ? 235 : (o == 235) ? 205 : (o == 205) ? 175 : 255;
    g_cfg.opacity = o;
    ApplyOpacity();
    Status(L"Transparency " + std::to_wstring(o));
}

static DWORD WINAPI AskThread(LPVOID param) {
    auto* pair = (std::pair<LONG, std::wstring>*)param;
    ApiResult r = ApiAsk(pair->second);
    auto* out = new std::pair<LONG, std::wstring>(pair->first, r.text);
    PostMessageW(g_msg, WM_RESULT, (WPARAM)r.ok, (LPARAM)out);
    delete pair;
    return 0;
}

static void StartAsk(bool grab) {
    if (!g_hwnd || !IsWindow(g_hwnd)) return;
    if (g_cfg.apiKey.empty() && g_cfg.apiBase.find(L"localhost") == std::wstring::npos &&
        g_cfg.apiBase.find(L"127.0.0.1") == std::wstring::npos) {
        Status(L"Set api_key in panel.ini");
        return;
    }
    if (grab && g_cfg.autoGrab) {
        std::wstring c = ClipboardText();
        if (!c.empty()) SetWindowTextW(g_q, c.c_str());
    }
    std::wstring q = Trim(TextOf(g_q));
    if (q.empty()) { Status(L"Nothing to ask"); return; }

    SetWindowTextW(g_a, L"");
    Status(L"Thinking...");
    LONG id = InterlockedIncrement(&g_req);
    auto* pair = new std::pair<LONG, std::wstring>(id, q);
    HANDLE t = CreateThread(nullptr, 0, AskThread, pair, 0, nullptr);
    if (t) CloseHandle(t);
    else { delete pair; Status(L"Thread failed"); }
}

static void RegisterHotKeys(HWND hwnd) {
    struct { int id, vk; } k[] = {
        { HK_TOGGLE, g_cfg.hkToggle }, { HK_ASK, g_cfg.hkAsk },
        { HK_GRAB, g_cfg.hkGrab }, { HK_OPACITY, g_cfg.hkOpacity }
    };
    for (auto& e : k) {
        if (!e.vk) continue;
        if (!RegisterHotKey(hwnd, HOTKEY_ID(e.id), 0, e.vk)) {
            wchar_t b[96]{};
            wsprintfW(b, L"hotkey %d (vk %d) already taken", e.id, e.vk);
            Log(b);
        }
    }
}

static void CreateEdits() {
    g_q = CreateWindowExW(0, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL |
        ES_WANTRETURN | ES_NOHIDESEL,
        0, 0, 10, 10, g_hwnd, (HMENU)101, g_inst, nullptr);
    g_a = CreateWindowExW(0, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL |
        ES_READONLY | ES_NOHIDESEL,
        0, 0, 10, 10, g_hwnd, (HMENU)102, g_inst, nullptr);
    SendMessageW(g_q, EM_SETLIMITTEXT, 60000, 0);
    SendMessageW(g_a, EM_SETLIMITTEXT, 400000, 0);
    ApplyFonts();
}

static void ToggleDock() {
    Lk l;
    if (!g_our || !IsWindow(g_our)) return;
    if (GetParent(g_our)) {
        Detach(g_our);
        int sh = GetSystemMetrics(SM_CYSCREEN);
        SetWindowPos(g_our, HWND_TOPMOST, Sc(8), sh - g_cfg.freeH - Sc(56),
                     g_cfg.freeW, g_cfg.freeH, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        SetForegroundWindow(g_our);
        FlashWindow(g_our, TRUE);
        Status(L"Overlay");
        return;
    }
    HWND t = FindExamWindow();
    if (!t) { Status(L"Exam window not found"); return; }
    g_target = t;
    Status(Attach(g_our, t) ? L"Docked" : L"Dock failed");
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_hwnd = hwnd;
        g_dpi = GetDpiForWindow(hwnd);
        if (!g_dpi) g_dpi = 96;
        return 0;

    case WM_DPICHANGED:
        g_dpi = HIWORD(wp);
        if (!g_dpi) g_dpi = 96;
        g_lastClient = RECT{};
        ApplyFonts();
        Layout(hwnd);
        return 0;

    case WM_SIZE:
        Layout(hwnd);
        return 0;

    case WM_GETMINMAXINFO: {
        auto* mm = (MINMAXINFO*)lp;
        mm->ptMinTrackSize.x = Sc(250);
        mm->ptMinTrackSize.y = Sc(200);
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC: {
        HDC dc = (HDC)wp;
        SetTextColor(dc, C_TEXT);
        SetBkColor(dc, C_CARD);
        return (LRESULT)g_brEdit;
    }

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);

        FillRect(dc, &rc, g_brBg);
        RECT hd{ 0, 0, rc.right, HeaderH() };
        FillRect(dc, &hd, g_brHead);

        SetBkMode(dc, TRANSPARENT);

        HGDIOBJ old = SelectObject(dc, g_fontIcon);
        SetTextColor(dc, C_TEXT);
        RECT gr{ Sc(10), 0, Sc(34), hd.bottom };
        DrawTextW(dc, L"\xE713", -1, &gr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, old);

        old = SelectObject(dc, g_fontBold);
        SetTextColor(dc, C_TEXT);
        RECT tr{ Sc(32), 0, rc.right - Sc(130), hd.bottom };
        DrawTextW(dc, L"Settings", -1, &tr,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(dc, old);

        const wchar_t* glyph[4] = { L"\xE8A7", L"\xE706", L"\xE8C8", L"\xE8BB" };
        old = SelectObject(dc, g_fontIcon);
        for (int i = 0; i < 4; ++i) {
            if (g_hot == i) {
                FillRect(dc, &g_btn[i], g_brHover);
            }
            SetTextColor(dc, C_TEXT);
            DrawTextW(dc, glyph[i], -1, &g_btn[i], DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        SelectObject(dc, old);

        old = SelectObject(dc, g_fontSmall);
        SetTextColor(dc, C_MUTED);
        RECT crumb{ Sc(10), g_crumbY, rc.right - Sc(10), g_crumbY + Sc(14) };
        DrawTextW(dc, L"Personalization  \u203A  Themes", -1, &crumb,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(dc, old);

        if (g_card.right > g_card.left && g_card.bottom > g_card.top) {
            HBRUSH card = g_brCard;
            HPEN pen = CreatePen(PS_SOLID, 1, C_BORDER);
            HGDIOBJ ob = SelectObject(dc, card);
            HGDIOBJ op = SelectObject(dc, pen);
            RoundRect(dc, g_card.left, g_card.top, g_card.right, g_card.bottom,
                      Sc(8), Sc(8));
            SelectObject(dc, op);
            SelectObject(dc, ob);
            DeleteObject(pen);

            if (g_splitY > g_card.top && g_splitY < g_card.bottom) {
                RECT line{ g_card.left + Sc(7), g_splitY,
                           g_card.right - Sc(7), g_splitY + 1 };
                HBRUSH lb = CreateSolidBrush(C_LINE);
                FillRect(dc, &line, lb);
                DeleteObject(lb);
            }
        }

        RECT sr{ Sc(10), g_statusY, rc.right - Sc(10), g_statusY + Sc(14) };
        SetTextColor(dc, C_MUTED);
        old = SelectObject(dc, g_fontSmall);
        DrawTextW(dc, g_status.c_str(), -1, &sr,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(dc, old);

        FrameRect(dc, &rc, g_brBorder);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_NCHITTEST: {
        LRESULT r = DefWindowProcW(hwnd, msg, wp, lp);
        if (r == HTCLIENT) {
            POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            ScreenToClient(hwnd, &p);
            if (p.y < HeaderH()) {
                for (int i = 0; i < 4; ++i)
                    if (PtInRect(&g_btn[i], p)) return HTCLIENT;
                return HTCAPTION;
            }
        }
        return r;
    }

    case WM_MOUSEMOVE: {
        POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (g_drag) {
            POINT cur{};
            GetCursorPos(&cur);
            SetWindowPos(hwnd, HWND_TOPMOST, g_dragRect.left + (cur.x - g_from.x),
                         g_dragRect.top + (cur.y - g_from.y), 0, 0,
                         SWP_NOSIZE | SWP_NOACTIVATE);
            return 0;
        }
        int hot = -1;
        for (int i = 0; i < 4; ++i)
            if (PtInRect(&g_btn[i], p)) hot = i;
        if (hot != g_hot) {
            g_hot = hot;
            RECT rc{};
            GetClientRect(hwnd, &rc);
            rc.bottom = HeaderH();
            InvalidateRect(hwnd, &rc, FALSE);
        }
        return 0;
    }

    case WM_LBUTTONDOWN: {
        POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        g_press = -1;
        for (int i = 0; i < 4; ++i)
            if (PtInRect(&g_btn[i], p)) g_press = i;
        if (g_press < 0 && p.y < HeaderH() && !GetParent(hwnd)) {
            g_drag = true;
            GetCursorPos(&g_from);
            GetWindowRect(hwnd, &g_dragRect);
            SetCapture(hwnd);
        }
        return 0;
    }

    case WM_LBUTTONUP: {
        if (g_drag) {
            g_drag = false;
            ReleaseCapture();
            RECT r{};
            GetWindowRect(hwnd, &r);
            g_cfg.freeX = r.left;
            g_cfg.freeY = r.top;
            g_cfg.freeW = r.right - r.left;
            g_cfg.freeH = r.bottom - r.top;
            SaveConfig();
            return 0;
        }
        POINT p{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        int hit = -1;
        for (int i = 0; i < 4; ++i)
            if (PtInRect(&g_btn[i], p)) hit = i;
        if (hit >= 0 && hit == g_press) {
            switch (hit) {
            case 0: ToggleDock(); break;
            case 1: CycleOpacity(); break;
            case 2:
                if (SetClipboardText(TextOf(g_a))) Status(L"Answer copied");
                break;
            case 3:
                g_quitting = true;
                DestroyWindow(hwnd);
                break;
            }
        }
        g_press = -1;
        return 0;
    }

    case WM_HOTKEY:
        switch ((int)wp - 0x100) {
        case HK_TOGGLE: ToggleDock(); break;
        case HK_ASK: StartAsk(false); break;
        case HK_GRAB: StartAsk(true); break;
        case HK_OPACITY: CycleOpacity(); break;
        }
        return 0;

    case WM_RESULT: {
        auto* p = (std::pair<LONG, std::wstring>*)lp;
        if (p) {
            if (p->first == g_req) {
                SetWindowTextW(g_a, p->second.c_str());
                Status(wp ? L"Done" : L"Error");
                SendMessageW(g_a, EM_SETSEL, 0, 0);
            }
            delete p;
        }
        return 0;
    }

    case WM_CLOSE:
        g_quitting = true;
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        for (int i = HK_TOGGLE; i <= HK_OPACITY; ++i) UnregisterHotKey(hwnd, HOTKEY_ID(i));
        if (g_quitting) {
            InterlockedExchange(&g_stop, 1);
            if (g_thread) {
                WaitForSingleObject(g_thread, 1500);
                CloseHandle(g_thread);
                g_thread = nullptr;
            }
            if (g_raiser) {
                WaitForSingleObject(g_raiser, 1000);
                CloseHandle(g_raiser);
                g_raiser = nullptr;
            }
            SaveConfig();
            PostQuitMessage(0);
        }
        return 0;

    case WM_NCDESTROY:
        g_hwnd = nullptr;
        g_q = nullptr;
        g_a = nullptr;
        if (!g_quitting && g_msg) PostMessageW(g_msg, WM_RECREATE, 0, 0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void EnsureWindow();

static LRESULT CALLBACK MsgProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_RECREATE) { EnsureWindow(); return 0; }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void EnsureWindow() {
    if (g_hwnd && IsWindow(g_hwnd)) return;

    int x = g_cfg.freeX, y = g_cfg.freeY;
    int sw = GetSystemMetrics(SM_CXSCREEN);
    int sh = GetSystemMetrics(SM_CYSCREEN);
    if (x < 0 || x > sw - Sc(80)) x = Sc(8);
    if (y < 0 || y > sh - Sc(60)) y = sh - g_cfg.freeH - Sc(56);

    g_lastClient = RECT{};
    g_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, CLS, L"Settings", WS_POPUP, x, y,
                             g_cfg.freeW, g_cfg.freeH, nullptr, nullptr, g_inst, nullptr);
    if (!g_hwnd) { Log(L"CreateWindow failed"); return; }
    Log(L"window created");

    g_dpi = GetDpiForWindow(g_hwnd);
    if (!g_dpi) g_dpi = 96;

    CreateEdits();
    ApplyOpacity();
    ApplyFonts();
    RegisterHotKeys(g_hwnd);
    Layout(g_hwnd);
    ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);
    SetWindowPos(g_hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    if (g_cfg.hideFromCapture) ApplyCaptureHide(g_hwnd);

    DWORD pref = 2;
    DwmSetWindowAttribute(g_hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &pref, sizeof(pref));

    {
        Lk l;
        g_our = g_hwnd;
    }
    if (!g_thread) {
        InterlockedExchange(&g_stop, 0);
        g_thread = CreateThread(nullptr, 0, Watch, nullptr, 0, nullptr);
        g_raiser = CreateThread(nullptr, 0, Raiser, nullptr, 0, nullptr);
    }
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int) {
    g_inst = inst;

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    InitializeCriticalSection(&g_cs);
    LoadConfig();

    Log(L"start mode=" + std::to_wstring(g_cfg.mode) +
        L" elevated=" + std::to_wstring(IsElevated() ? 1 : 0) +
        L" dir=" + ExeDir());

    if (!IsElevated()) {
        if (RelaunchElevated()) { Log(L"handed off to elevated copy"); return 0; }
        Log(L"elevation declined, continuing unelevated");
    }

    HANDLE single = CreateMutexW(nullptr, FALSE, L"Local\\SystemSettingsHost");
    if (single && GetLastError() == ERROR_ALREADY_EXISTS) {
        Log(L"another instance is running, exiting");
        return 0;
    }

    g_brBg = CreateSolidBrush(C_BG);
    g_brHead = CreateSolidBrush(C_HEAD);
    g_brEdit = CreateSolidBrush(C_CARD);
    g_brBorder = CreateSolidBrush(C_BORDER);
    g_brCard = CreateSolidBrush(C_CARD);
    g_brHover = CreateSolidBrush(C_HOVER);

    WNDCLASSEXW wc{ sizeof(wc) };
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = CLS;
    wc.style = CS_DBLCLKS;
    RegisterClassExW(&wc);

    WNDCLASSEXW wm{ sizeof(wm) };
    wm.lpfnWndProc = MsgProc;
    wm.hInstance = inst;
    wm.lpszClassName = CLS_MSG;
    RegisterClassExW(&wm);

    g_msg = CreateWindowExW(0, CLS_MSG, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst, nullptr);
    if (!g_msg) return 1;

    EnsureWindow();

    MSG m{};
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }

    InterlockedExchange(&g_stop, 1);
    if (g_thread) {
        WaitForSingleObject(g_thread, 1500);
        CloseHandle(g_thread);
    }
    if (g_raiser) {
        WaitForSingleObject(g_raiser, 1000);
        CloseHandle(g_raiser);
    }
    if (single) CloseHandle(single);
    return 0;
}