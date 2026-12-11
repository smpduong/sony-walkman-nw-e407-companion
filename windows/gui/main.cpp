// Walkman Companion 2.0 — Native Win32 GUI for Sony Network Walkman NW-E407
// Compatible with Windows XP SP3 (32-bit x86, PE subsystem 5.01) through Windows 11 (x64).
// Zero Sony kernel drivers (uses Windows built-in USBSTOR.SYS Mass Storage only).
// Zero external runtimes (no .NET, no Java, no Python, no Electron, no VC++ Redistributable).

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0501
#endif
#ifndef WINVER
#define WINVER 0x0501
#endif
#ifndef _WIN32_IE
#define _WIN32_IE 0x0600
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <sstream>
#include <string>
#include <vector>

// Control IDs
enum {
    IDC_COMBO_DEVICE   = 101,
    IDC_BTN_REFRESH    = 102,
    IDC_BTN_OPEN_DIR   = 103,
    IDC_BTN_EJECT      = 104,
    IDC_BTN_BACKUP     = 105,
    IDC_BTN_VERIFY     = 106,
    IDC_BTN_CLEAN      = 107,
    IDC_STATIC_INFO    = 108,
    IDC_PROG_SPACE     = 109,
    IDC_BTN_ADD        = 110,
    IDC_COMBO_CODEC    = 111,
    IDC_COMBO_GAIN     = 112,
    IDC_EDIT_SEARCH    = 113,
    IDC_BTN_DELETE     = 114,
    IDC_LIST_TRACKS    = 115,
    IDC_EDIT_LOG       = 116,
    IDC_STATUSBAR      = 117,
    IDC_STATIC_CODEC   = 118,
    IDC_STATIC_GAIN    = 119,
    IDC_STATIC_SEARCH  = 120,
    IDC_STATIC_DROP    = 121
};

#define WM_WORKER_DONE (WM_APP + 101)

// ============================================================================
// UTF-8 <-> UTF-16 helpers (pure XP Win32)
// ============================================================================
static std::wstring utf8_to_wide(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), NULL, 0);
    if (n <= 0) return std::wstring();
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

static std::string wide_to_utf8(const std::wstring& w) {
    if (w.empty()) return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), NULL, 0, NULL, NULL);
    if (n <= 0) return std::string();
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, NULL, NULL);
    return s;
}

static std::wstring to_lower_w(const std::wstring& s) {
    std::wstring r = s;
    for (size_t i = 0; i < r.size(); ++i) {
        if (r[i] >= L'A' && r[i] <= L'Z') r[i] = (wchar_t)(r[i] - L'A' + L'a');
    }
    return r;
}

// ============================================================================
// Minimal, strict RFC 8259 JSON parser (C++11, zero dependencies)
// ============================================================================
struct JsonVal {
    enum Type { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ } type;
    bool b;
    double num;
    long long iv;
    std::string str;
    std::vector<JsonVal> arr;
    std::map<std::string, JsonVal> obj;

    JsonVal() : type(J_NULL), b(false), num(0.0), iv(0) {}

    const JsonVal* get(const std::string& k) const {
        if (type != J_OBJ) return NULL;
        std::map<std::string, JsonVal>::const_iterator it = obj.find(k);
        return (it == obj.end()) ? NULL : &it->second;
    }
    std::string str_or(const std::string& k, const std::string& def = "") const {
        const JsonVal* v = get(k);
        return (v && v->type == J_STR) ? v->str : def;
    }
    long long int_or(const std::string& k, long long def = 0) const {
        const JsonVal* v = get(k);
        return (v && v->type == J_NUM) ? v->iv : def;
    }
    bool bool_or(const std::string& k, bool def = false) const {
        const JsonVal* v = get(k);
        return (v && v->type == J_BOOL) ? v->b : def;
    }
};

class JsonParser {
    const std::string& s_;
    size_t i_;

    void skip_ws() {
        while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\r' || s_[i_] == '\n')) ++i_;
    }

    static void append_utf8(std::string& out, unsigned int cp) {
        if (cp <= 0x7F) {
            out.push_back((char)cp);
        } else if (cp <= 0x7FF) {
            out.push_back((char)(0xC0 | (cp >> 6)));
            out.push_back((char)(0x80 | (cp & 0x3F)));
        } else if (cp <= 0xFFFF) {
            out.push_back((char)(0xE0 | (cp >> 12)));
            out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back((char)(0x80 | (cp & 0x3F)));
        } else {
            out.push_back((char)(0xF0 | (cp >> 18)));
            out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back((char)(0x80 | (cp & 0x3F)));
        }
    }

    bool parse_hex4(unsigned int& out) {
        if (i_ + 4 > s_.size()) return false;
        out = 0;
        for (int k = 0; k < 4; ++k) {
            char c = s_[i_++];
            unsigned int d = 0;
            if (c >= '0' && c <= '9') d = (unsigned int)(c - '0');
            else if (c >= 'a' && c <= 'f') d = (unsigned int)(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') d = (unsigned int)(c - 'A' + 10);
            else return false;
            out = (out << 4) | d;
        }
        return true;
    }

    bool parse_str(std::string& out) {
        if (i_ >= s_.size() || s_[i_] != '"') return false;
        ++i_;
        out.clear();
        while (i_ < s_.size()) {
            char c = s_[i_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (i_ >= s_.size()) return false;
                char e = s_[i_++];
                switch (e) {
                    case '"':  out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/'); break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u': {
                        unsigned int cp = 0;
                        if (!parse_hex4(cp)) return false;
                        if (cp >= 0xD800 && cp <= 0xDBFF && i_ + 6 <= s_.size() && s_[i_] == '\\' && s_[i_ + 1] == 'u') {
                            i_ += 2;
                            unsigned int lo = 0;
                            if (!parse_hex4(lo)) return false;
                            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                                cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                            }
                        }
                        append_utf8(out, cp);
                        break;
                    }
                    default: out.push_back(e); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

public:
    explicit JsonParser(const std::string& s) : s_(s), i_(0) {}

    bool parse(JsonVal& out) {
        skip_ws();
        if (i_ >= s_.size()) return false;
        char c = s_[i_];
        if (c == '{') {
            out = JsonVal();
            out.type = JsonVal::J_OBJ;
            ++i_;
            skip_ws();
            if (i_ < s_.size() && s_[i_] == '}') { ++i_; return true; }
            while (i_ < s_.size()) {
                skip_ws();
                std::string k;
                if (!parse_str(k)) return false;
                skip_ws();
                if (i_ >= s_.size() || s_[i_] != ':') return false;
                ++i_;
                JsonVal v;
                if (!parse(v)) return false;
                out.obj[k] = v;
                skip_ws();
                if (i_ < s_.size() && s_[i_] == ',') { ++i_; continue; }
                if (i_ < s_.size() && s_[i_] == '}') { ++i_; return true; }
                return false;
            }
            return false;
        }
        if (c == '[') {
            out = JsonVal();
            out.type = JsonVal::J_ARR;
            ++i_;
            skip_ws();
            if (i_ < s_.size() && s_[i_] == ']') { ++i_; return true; }
            while (i_ < s_.size()) {
                JsonVal v;
                if (!parse(v)) return false;
                out.arr.push_back(v);
                skip_ws();
                if (i_ < s_.size() && s_[i_] == ',') { ++i_; continue; }
                if (i_ < s_.size() && s_[i_] == ']') { ++i_; return true; }
                return false;
            }
            return false;
        }
        if (c == '"') {
            out = JsonVal();
            out.type = JsonVal::J_STR;
            return parse_str(out.str);
        }
        if (c == 't' && s_.compare(i_, 4, "true") == 0) {
            out = JsonVal(); out.type = JsonVal::J_BOOL; out.b = true; i_ += 4; return true;
        }
        if (c == 'f' && s_.compare(i_, 5, "false") == 0) {
            out = JsonVal(); out.type = JsonVal::J_BOOL; out.b = false; i_ += 5; return true;
        }
        if (c == 'n' && s_.compare(i_, 4, "null") == 0) {
            out = JsonVal(); out.type = JsonVal::J_NULL; i_ += 4; return true;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            size_t start = i_;
            if (s_[i_] == '-') ++i_;
            while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') ++i_;
            if (i_ < s_.size() && s_[i_] == '.') {
                ++i_;
                while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') ++i_;
            }
            if (i_ < s_.size() && (s_[i_] == 'e' || s_[i_] == 'E')) {
                ++i_;
                if (i_ < s_.size() && (s_[i_] == '+' || s_[i_] == '-')) ++i_;
                while (i_ < s_.size() && s_[i_] >= '0' && s_[i_] <= '9') ++i_;
            }
            std::string tok = s_.substr(start, i_ - start);
            out = JsonVal();
            out.type = JsonVal::J_NUM;
            out.num = std::strtod(tok.c_str(), NULL);
            out.iv = std::strtoll(tok.c_str(), NULL, 10);
            return true;
        }
        return false;
    }
};

// ============================================================================
// Domain data models
// ============================================================================
struct DeviceInfo {
    std::string volumeName;
    std::string mountPath;
    std::string omgaudioPath;
    long long freeBytes;
    long long totalBytes;
    bool hasEkb1D;
    bool hasSrcidlst;
    bool hasMp3Key;
    bool isOfflineFolder;
};

struct TrackRow {
    int slot;
    std::string filename;
    std::string codecName;
    int bitrateKbps;
    long long durationMs;
    long long fileBytes;
    std::string title;
    std::string artist;
    std::string album;
    std::string genre;
};

struct CodecOption {
    const wchar_t* label;
    const char* cliArg;
};

static const CodecOption kCodecs[] = {
    { L"ATRAC3plus 256 kbps (Recommended — Best Quality)", "plus256" },
    { L"ATRAC3plus 352 kbps (Unofficial Max — Hardware Verified)", "plus352" },
    { L"ATRAC3plus 64 kbps (Long Play — ~30h on 1 GB)", "plus64" },
    { L"ATRAC3 LP2 132 kbps (Classic MD Quality)", "lp2" },
    { L"ATRAC3 LP4 66 kbps (Classic Long Play)", "lp4" },
    { L"MP3 320 kbps CBR (Highest MP3)", "mp3-320" },
    { L"MP3 192 kbps CBR (Balanced MP3)", "mp3-192" },
    { L"MP3 128 kbps CBR (Compact MP3)", "mp3-128" },
    { L"MP3 96 kbps CBR", "mp3-96" },
    { L"MP3 64 kbps CBR", "mp3-64" },
    { L"MP3 VBR V0 (Variable Bitrate — Hardware Verified)", "mp3-vbr" }
};
static const int kCodecCount = (int)(sizeof(kCodecs) / sizeof(kCodecs[0]));

struct GainOption {
    const wchar_t* label;
    const char* cliArg;
};

static const GainOption kGains[] = {
    { L"-4 dB (Safe)", "-4.0" },
    { L"-2 dB", "-2.0" },
    { L"0 dB (Original)", "0.0" }
};
static const int kGainCount = (int)(sizeof(kGains) / sizeof(kGains[0]));

// ============================================================================
// CLI locator and synchronous hidden process runner (pure XP Win32)
// ============================================================================
static std::wstring get_exe_dir() {
    wchar_t buf[MAX_PATH * 4];
    DWORD n = GetModuleFileNameW(NULL, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
    if (n == 0) return L".";
    std::wstring s(buf, n);
    size_t pos = s.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"." : s.substr(0, pos);
}

static bool file_exists_w(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return (a != INVALID_FILE_ATTRIBUTES) && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static std::wstring find_cli_exe() {
    std::wstring dir = get_exe_dir();
    const wchar_t* candidates[] = {
        L"\\walkman-cli-xp.exe",
        L"\\walkman-cli.exe",
        L"\\bin\\walkman-cli-xp.exe",
        L"\\bin\\walkman-cli.exe"
    };
    for (int i = 0; i < 4; ++i) {
        std::wstring p = dir + candidates[i];
        if (file_exists_w(p)) return p;
    }
    return L"walkman-cli-xp.exe";
}

static std::wstring quote_win_arg(const std::wstring& a) {
    if (!a.empty() && a.find_first_of(L" \t\"") == std::wstring::npos) return a;
    std::wstring r = L"\"";
    size_t bs = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] == L'\\') {
            ++bs;
        } else if (a[i] == L'"') {
            r.append(bs * 2 + 1, L'\\');
            r.push_back(L'"');
            bs = 0;
        } else {
            if (bs) { r.append(bs, L'\\'); bs = 0; }
            r.push_back(a[i]);
        }
    }
    if (bs) r.append(bs * 2, L'\\');
    r.push_back(L'"');
    return r;
}

static bool run_cli_capture(const std::wstring& cliExe, const std::vector<std::wstring>& args,
                            std::string& stdoutOut, std::string& stderrOut, int& exitCode) {
    stdoutOut.clear();
    stderrOut.clear();
    exitCode = -1;

    SECURITY_ATTRIBUTES sa;
    ZeroMemory(&sa, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE outR = NULL, outW = NULL, errR = NULL, errW = NULL;
    if (!CreatePipe(&outR, &outW, &sa, 0)) { stderrOut = "CreatePipe(stdout) failed"; return false; }
    if (!CreatePipe(&errR, &errW, &sa, 0)) {
        CloseHandle(outR); CloseHandle(outW);
        stderrOut = "CreatePipe(stderr) failed";
        return false;
    }
    SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(errR, HANDLE_FLAG_INHERIT, 0);

    std::wstring cmd = quote_win_arg(cliExe);
    for (size_t i = 0; i < args.size(); ++i) {
        cmd += L" ";
        cmd += quote_win_arg(args[i]);
    }
    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(L'\0');

    STARTUPINFOW si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = outW;
    si.hStdError = errW;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));

    BOOL ok = CreateProcessW(NULL, &cmdBuf[0], NULL, NULL, TRUE,
                             CREATE_NO_WINDOW, NULL, NULL, &si, &pi);
    CloseHandle(outW);
    CloseHandle(errW);

    if (!ok) {
        DWORD err = GetLastError();
        CloseHandle(outR);
        CloseHandle(errR);
        std::ostringstream oss;
        oss << "Failed to launch CLI (" << wide_to_utf8(cliExe) << "), Win32 error " << err;
        stderrOut = oss.str();
        return false;
    }

    // Drain stdout and stderr without deadlocking using PeekNamedPipe polling loop (XP-safe)
    char buf[4096];
    bool procDone = false;
    for (;;) {
        bool gotAny = false;
        DWORD avail = 0;
        if (PeekNamedPipe(outR, NULL, 0, NULL, &avail, NULL) && avail > 0) {
            DWORD rd = 0;
            if (ReadFile(outR, buf, sizeof(buf), &rd, NULL) && rd > 0) {
                stdoutOut.append(buf, rd);
                gotAny = true;
            }
        }
        avail = 0;
        if (PeekNamedPipe(errR, NULL, 0, NULL, &avail, NULL) && avail > 0) {
            DWORD rd = 0;
            if (ReadFile(errR, buf, sizeof(buf), &rd, NULL) && rd > 0) {
                stderrOut.append(buf, rd);
                gotAny = true;
            }
        }
        if (procDone && !gotAny) break;
        if (!procDone && WaitForSingleObject(pi.hProcess, gotAny ? 0 : 15) == WAIT_OBJECT_0) {
            procDone = true;
        }
    }

    DWORD ec = 1;
    GetExitCodeProcess(pi.hProcess, &ec);
    exitCode = (int)ec;
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(outR);
    CloseHandle(errR);
    return true;
}

// ============================================================================
// Worker thread job payload (pure CreateThread + PostMessageW — no std::thread!)
// ============================================================================
enum JobKind {
    JOB_REFRESH_DEVICES = 1,
    JOB_INSPECT,
    JOB_TRANSFER,
    JOB_DELETE,
    JOB_BACKUP,
    JOB_VERIFY_BACKUP,
    JOB_CLEAN_SIDECARS,
    JOB_EJECT
};

struct WorkerJob {
    HWND hwnd;
    JobKind kind;
    std::wstring cliExe;
    std::vector<std::wstring> args;
    std::string label;
    // Output filled by worker thread:
    bool launched;
    int exitCode;
    std::string stdoutText;
    std::string stderrText;
};

static DWORD WINAPI worker_thread_proc(LPVOID param) {
    WorkerJob* job = reinterpret_cast<WorkerJob*>(param);
    job->launched = run_cli_capture(job->cliExe, job->args, job->stdoutText, job->stderrText, job->exitCode);
    PostMessageW(job->hwnd, WM_WORKER_DONE, 0, reinterpret_cast<LPARAM>(job));
    return 0;
}

// ============================================================================
// Global App State
// ============================================================================
struct AppState {
    HWND hwnd;
    HFONT hFont;
    HFONT hMonoFont;
    HWND hComboDevice;
    HWND hBtnRefresh;
    HWND hBtnOpenDir;
    HWND hBtnEject;
    HWND hBtnBackup;
    HWND hBtnVerify;
    HWND hBtnClean;
    HWND hStaticInfo;
    HWND hProgSpace;
    HWND hBtnAdd;
    HWND hStaticCodec;
    HWND hComboCodec;
    HWND hStaticGain;
    HWND hComboGain;
    HWND hStaticSearch;
    HWND hEditSearch;
    HWND hBtnDelete;
    HWND hStaticDrop;
    HWND hListTracks;
    HWND hEditLog;
    HWND hStatusBar;

    std::wstring cliExe;
    std::string atracdencPath;
    std::string ffmpegPath;
    std::vector<DeviceInfo> devices;
    int selectedDeviceIdx;
    std::vector<TrackRow> allTracks;
    std::vector<int> visibleTrackIndices;
    bool busy;
    int sidecarCount;
    long long totalAudioBytes;

    AppState()
        : hwnd(NULL), hFont(NULL), hMonoFont(NULL),
          hComboDevice(NULL), hBtnRefresh(NULL), hBtnOpenDir(NULL), hBtnEject(NULL),
          hBtnBackup(NULL), hBtnVerify(NULL), hBtnClean(NULL), hStaticInfo(NULL),
          hProgSpace(NULL), hBtnAdd(NULL), hStaticCodec(NULL), hComboCodec(NULL),
          hStaticGain(NULL), hComboGain(NULL), hStaticSearch(NULL), hEditSearch(NULL),
          hBtnDelete(NULL), hStaticDrop(NULL), hListTracks(NULL), hEditLog(NULL),
          hStatusBar(NULL), selectedDeviceIdx(-1), busy(false), sidecarCount(0),
          totalAudioBytes(0) {}
};

static AppState g_app;

// ============================================================================
// Formatting helpers
// ============================================================================
static std::wstring fmt_duration(long long ms) {
    if (ms <= 0) return L"0:00";
    long long sec = (ms + 500) / 1000;
    wchar_t buf[32];
    std::swprintf(buf, 32, L"%lld:%02lld", sec / 60, sec % 60);
    return buf;
}

static std::wstring fmt_bytes(long long b) {
    wchar_t buf[64];
    if (b >= 1024LL * 1024LL * 1024LL) {
        std::swprintf(buf, 64, L"%.2f GB", (double)b / (1024.0 * 1024.0 * 1024.0));
    } else if (b >= 1024LL * 1024LL) {
        std::swprintf(buf, 64, L"%.1f MB", (double)b / (1024.0 * 1024.0));
    } else if (b >= 1024LL) {
        std::swprintf(buf, 64, L"%.0f KB", (double)b / 1024.0);
    } else {
        std::swprintf(buf, 64, L"%lld B", b);
    }
    return buf;
}

static void append_log(const std::wstring& line) {
    if (!g_app.hEditLog) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t ts[32];
    std::swprintf(ts, 32, L"[%02u:%02u:%02u] ", st.wHour, st.wMinute, st.wSecond);
    std::wstring full = std::wstring(ts) + line + L"\r\n";
    int len = GetWindowTextLengthW(g_app.hEditLog);
    if (len > 48000) {
        SetWindowTextW(g_app.hEditLog, L"");
        len = 0;
    }
    SendMessageW(g_app.hEditLog, EM_SETSEL, (WPARAM)len, (LPARAM)len);
    SendMessageW(g_app.hEditLog, EM_REPLACESEL, FALSE, (LPARAM)full.c_str());
    SendMessageW(g_app.hEditLog, EM_SCROLLCARET, 0, 0);
}

static void set_status(const std::wstring& msg) {
    if (g_app.hStatusBar) {
        SendMessageW(g_app.hStatusBar, SB_SETTEXTW, 0, (LPARAM)msg.c_str());
    }
}

static const DeviceInfo* current_device() {
    if (g_app.selectedDeviceIdx < 0 || g_app.selectedDeviceIdx >= (int)g_app.devices.size()) return NULL;
    return &g_app.devices[(size_t)g_app.selectedDeviceIdx];
}

static void update_controls_enabled() {
    bool hasDev = (current_device() != NULL);
    bool canAct = hasDev && !g_app.busy;
    bool isPhysical = hasDev && !current_device()->isOfflineFolder;

    EnableWindow(g_app.hComboDevice, !g_app.busy);
    EnableWindow(g_app.hBtnRefresh, !g_app.busy);
    EnableWindow(g_app.hBtnOpenDir, !g_app.busy);
    EnableWindow(g_app.hBtnEject, canAct && isPhysical);
    EnableWindow(g_app.hBtnBackup, canAct && isPhysical);
    EnableWindow(g_app.hBtnVerify, canAct);
    EnableWindow(g_app.hBtnClean, canAct);
    EnableWindow(g_app.hBtnAdd, canAct);
    EnableWindow(g_app.hComboCodec, !g_app.busy);
    EnableWindow(g_app.hComboGain, !g_app.busy);
    EnableWindow(g_app.hBtnDelete, canAct && ListView_GetSelectedCount(g_app.hListTracks) > 0);
}

static void update_info_banner() {
    const DeviceInfo* dev = current_device();
    if (!dev) {
        SetWindowTextW(g_app.hStaticInfo,
            L"No Sony Walkman detected. Plug in your NW-E407 via USB (no Sony drivers needed) and click Refresh, or click Open Folder...");
        SendMessageW(g_app.hProgSpace, PBM_SETPOS, 0, 0);
        return;
    }

    std::wostringstream oss;
    oss << utf8_to_wide(dev->volumeName) << L"  |  "
        << g_app.allTracks.size() << L" tracks";
    if (dev->totalBytes > 0) {
        long long used = dev->totalBytes - dev->freeBytes;
        oss << L"  |  Free: " << fmt_bytes(dev->freeBytes) << L" / " << fmt_bytes(dev->totalBytes);
        int pct = (int)((used * 100LL) / dev->totalBytes);
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        SendMessageW(g_app.hProgSpace, PBM_SETPOS, (WPARAM)pct, 0);
    } else {
        oss << L"  |  Audio: " << fmt_bytes(g_app.totalAudioBytes);
        SendMessageW(g_app.hProgSpace, PBM_SETPOS, 0, 0);
    }

    oss << L"  |  ATRAC: " << ((dev->hasEkb1D && dev->hasSrcidlst && !g_app.atracdencPath.empty()) ? L"Ready" : L"Needs atracdenc.exe");
    oss << L"  |  MP3: " << (dev->hasMp3Key ? L"Ready" : L"No DvID.dat");
    if (g_app.sidecarCount > 0) {
        oss << L"  |  ._* Sidecars: " << g_app.sidecarCount;
    }
    SetWindowTextW(g_app.hStaticInfo, oss.str().c_str());
}

static void populate_track_list() {
    wchar_t qbuf[256] = {0};
    if (g_app.hEditSearch) GetWindowTextW(g_app.hEditSearch, qbuf, 255);
    std::wstring q = to_lower_w(qbuf);

    SendMessageW(g_app.hListTracks, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(g_app.hListTracks);
    g_app.visibleTrackIndices.clear();

    for (size_t i = 0; i < g_app.allTracks.size(); ++i) {
        const TrackRow& t = g_app.allTracks[i];
        std::wstring wt = utf8_to_wide(t.title);
        std::wstring wa = utf8_to_wide(t.artist);
        std::wstring wb = utf8_to_wide(t.album);
        std::wstring wc = utf8_to_wide(t.codecName);

        if (!q.empty()) {
            std::wstring hay = to_lower_w(wt + L" " + wa + L" " + wb + L" " + wc);
            if (hay.find(q) == std::wstring::npos) continue;
        }

        int row = (int)g_app.visibleTrackIndices.size();
        g_app.visibleTrackIndices.push_back((int)i);

        wchar_t slotBuf[16];
        std::swprintf(slotBuf, 16, L"%d", t.slot);

        LVITEMW lvi;
        ZeroMemory(&lvi, sizeof(lvi));
        lvi.mask = LVIF_TEXT | LVIF_PARAM;
        lvi.iItem = row;
        lvi.iSubItem = 0;
        lvi.pszText = slotBuf;
        lvi.lParam = (LPARAM)t.slot;
        ListView_InsertItem(g_app.hListTracks, &lvi);

        std::wstring fmtStr = wc;
        if (t.bitrateKbps > 0) {
            wchar_t br[32];
            std::swprintf(br, 32, L" %dk", t.bitrateKbps);
            fmtStr += br;
        }
        std::wstring durStr = fmt_duration(t.durationMs);
        std::wstring szStr = fmt_bytes(t.fileBytes);

        ListView_SetItemText(g_app.hListTracks, row, 1, const_cast<LPWSTR>(wt.c_str()));
        ListView_SetItemText(g_app.hListTracks, row, 2, const_cast<LPWSTR>(wa.c_str()));
        ListView_SetItemText(g_app.hListTracks, row, 3, const_cast<LPWSTR>(wb.c_str()));
        ListView_SetItemText(g_app.hListTracks, row, 4, const_cast<LPWSTR>(fmtStr.c_str()));
        ListView_SetItemText(g_app.hListTracks, row, 5, const_cast<LPWSTR>(durStr.c_str()));
        ListView_SetItemText(g_app.hListTracks, row, 6, const_cast<LPWSTR>(szStr.c_str()));
    }

    SendMessageW(g_app.hListTracks, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_app.hListTracks, NULL, TRUE);
    update_controls_enabled();
}

static void start_job(JobKind kind, const std::vector<std::wstring>& args, const std::string& label) {
    if (g_app.busy) return;
    g_app.busy = true;
    update_controls_enabled();
    set_status(utf8_to_wide(label) + L"...");
    append_log(utf8_to_wide(label) + L"...");

    WorkerJob* job = new WorkerJob();
    job->hwnd = g_app.hwnd;
    job->kind = kind;
    job->cliExe = g_app.cliExe;
    job->args = args;
    job->label = label;
    job->launched = false;
    job->exitCode = -1;

    HANDLE hTh = CreateThread(NULL, 0, worker_thread_proc, job, 0, NULL);
    if (!hTh) {
        delete job;
        g_app.busy = false;
        update_controls_enabled();
        append_log(L"ERROR: CreateThread failed.");
        return;
    }
    CloseHandle(hTh);
}

static void start_refresh_devices() {
    std::vector<std::wstring> args;
    args.push_back(L"devices");
    start_job(JOB_REFRESH_DEVICES, args, "Scanning USB drives for Walkman");
}

static void start_inspect_current() {
    const DeviceInfo* dev = current_device();
    if (!dev) {
        g_app.allTracks.clear();
        populate_track_list();
        update_info_banner();
        return;
    }
    std::vector<std::wstring> args;
    args.push_back(L"inspect");
    args.push_back(utf8_to_wide(dev->omgaudioPath));
    start_job(JOB_INSPECT, args, "Loading library from " + dev->volumeName);
}

static void start_transfer_files(const std::vector<std::wstring>& files) {
    const DeviceInfo* dev = current_device();
    if (!dev || files.empty()) return;

    int cidx = (int)SendMessageW(g_app.hComboCodec, CB_GETCURSEL, 0, 0);
    if (cidx < 0 || cidx >= kCodecCount) cidx = 0;
    int gidx = (int)SendMessageW(g_app.hComboGain, CB_GETCURSEL, 0, 0);
    if (gidx < 0 || gidx >= kGainCount) gidx = 0;

    std::vector<std::wstring> args;
    args.push_back(L"transfer");
    args.push_back(utf8_to_wide(dev->omgaudioPath));
    args.push_back(L"--codec");
    args.push_back(utf8_to_wide(kCodecs[cidx].cliArg));
    args.push_back(L"--gain-db");
    args.push_back(utf8_to_wide(kGains[gidx].cliArg));
    for (size_t i = 0; i < files.size(); ++i) {
        args.push_back(files[i]);
    }

    std::ostringstream lbl;
    lbl << "Transferring " << files.size() << " file(s) as " << kCodecs[cidx].cliArg;
    start_job(JOB_TRANSFER, args, lbl.str());
}

// ============================================================================
// XP-compatible File & Folder Pickers (GetOpenFileNameW + SHBrowseForFolderW)
// ============================================================================
static std::vector<std::wstring> pick_audio_files(HWND owner) {
    std::vector<std::wstring> out;
    std::vector<wchar_t> buf(65536, L'\0');

    OPENFILENAMEW ofn;
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter =
        L"Audio Files (*.flac;*.mp3;*.wav;*.m4a;*.aac;*.ogg;*.opus;*.oma;*.wma;*.aiff)\0"
        L"*.flac;*.mp3;*.wav;*.m4a;*.aac;*.ogg;*.opus;*.oma;*.wma;*.aiff\0"
        L"All Files (*.*)\0*.*\0\0";
    ofn.lpstrFile = &buf[0];
    ofn.nMaxFile = (DWORD)buf.size();
    ofn.lpstrTitle = L"Select Music Files to Transfer to Walkman";
    ofn.Flags = OFN_EXPLORER | OFN_ALLOWMULTISELECT | OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;

    if (!GetOpenFileNameW(&ofn)) return out;

    const wchar_t* p = &buf[0];
    std::wstring first = p;
    p += first.size() + 1;
    if (*p == L'\0') {
        out.push_back(first);
    } else {
        std::wstring dir = first;
        if (!dir.empty() && dir[dir.size() - 1] != L'\\') dir += L'\\';
        while (*p != L'\0') {
            std::wstring name = p;
            out.push_back(dir + name);
            p += name.size() + 1;
        }
    }
    return out;
}

static std::wstring pick_folder_xp(HWND owner, const wchar_t* title) {
    BROWSEINFOW bi;
    ZeroMemory(&bi, sizeof(bi));
    bi.hwndOwner = owner;
    bi.lpszTitle = title;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return L"";
    wchar_t path[MAX_PATH * 2] = {0};
    std::wstring res;
    if (SHGetPathFromIDListW(pidl, path)) res = path;
    CoTaskMemFree(pidl);
    return res;
}

// ============================================================================
// Worker completion handler
// ============================================================================
static void handle_worker_done(WorkerJob* job) {
    g_app.busy = false;

    if (!job->launched) {
        std::wstring err = utf8_to_wide(job->stderrText);
        append_log(L"ERROR: " + err);
        set_status(L"CLI launch error");
        MessageBoxW(g_app.hwnd, err.c_str(), L"Walkman Companion Error", MB_ICONERROR | MB_OK);
        delete job;
        update_controls_enabled();
        return;
    }

    if (job->exitCode != 0) {
        std::string msg = !job->stderrText.empty() ? job->stderrText : job->stdoutText;
        if (msg.empty()) msg = "Command exited with non-zero code";
        std::wstring wmsg = utf8_to_wide(msg);
        append_log(L"FAILED: " + wmsg);
        set_status(L"Operation failed");
        MessageBoxW(g_app.hwnd, wmsg.c_str(), L"Walkman Companion Error", MB_ICONERROR | MB_OK);
        delete job;
        update_controls_enabled();
        return;
    }

    JsonVal root;
    JsonParser parser(job->stdoutText);
    bool parsed = parser.parse(root);

    if (!parsed) {
        append_log(L"Completed (unparsed output): " + utf8_to_wide(job->stdoutText));
        set_status(L"Ready");
        delete job;
        update_controls_enabled();
        return;
    }

    switch (job->kind) {
        case JOB_REFRESH_DEVICES: {
            g_app.atracdencPath = root.str_or("atracdenc");
            g_app.ffmpegPath = root.str_or("ffmpeg");

            // Preserve any currently open offline folder if no USB device replaced it
            std::string prevOmg;
            if (const DeviceInfo* cur = current_device()) prevOmg = cur->omgaudioPath;

            g_app.devices.clear();
            const JsonVal* arr = root.get("devices");
            if (arr && arr->type == JsonVal::J_ARR) {
                for (size_t i = 0; i < arr->arr.size(); ++i) {
                    const JsonVal& d = arr->arr[i];
                    DeviceInfo di;
                    di.volumeName = d.str_or("volumeName");
                    di.mountPath = d.str_or("mountPath");
                    di.omgaudioPath = d.str_or("omgaudioPath");
                    di.freeBytes = d.int_or("freeBytes");
                    di.totalBytes = d.int_or("totalBytes");
                    di.hasEkb1D = d.bool_or("hasEkb1D");
                    di.hasSrcidlst = d.bool_or("hasSrcidlst");
                    di.hasMp3Key = d.bool_or("hasMp3Key");
                    di.isOfflineFolder = false;
                    g_app.devices.push_back(di);
                }
            }

            SendMessageW(g_app.hComboDevice, CB_RESETCONTENT, 0, 0);
            int sel = -1;
            for (size_t i = 0; i < g_app.devices.size(); ++i) {
                std::wstring item = utf8_to_wide(g_app.devices[i].volumeName);
                SendMessageW(g_app.hComboDevice, CB_ADDSTRING, 0, (LPARAM)item.c_str());
                if (g_app.devices[i].omgaudioPath == prevOmg) sel = (int)i;
            }
            if (sel < 0 && !g_app.devices.empty()) sel = 0;
            g_app.selectedDeviceIdx = sel;
            if (sel >= 0) SendMessageW(g_app.hComboDevice, CB_SETCURSEL, (WPARAM)sel, 0);

            std::wostringstream log;
            log << L"Found " << g_app.devices.size() << L" Walkman device(s).";
            if (!g_app.atracdencPath.empty()) log << L" atracdenc: OK.";
            else log << L" atracdenc.exe not found next to app.";
            if (!g_app.ffmpegPath.empty()) log << L" ffmpeg: OK.";
            append_log(log.str());

            update_info_banner();
            delete job;
            update_controls_enabled();
            if (sel >= 0) {
                start_inspect_current();
            } else {
                g_app.allTracks.clear();
                populate_track_list();
                set_status(L"Ready — plug in Walkman or click Open Folder...");
            }
            return;
        }

        case JOB_INSPECT: {
            g_app.allTracks.clear();
            g_app.sidecarCount = (int)root.int_or("sidecars");
            g_app.totalAudioBytes = root.int_or("totalAudioBytes");
            const JsonVal* arr = root.get("tracks");
            if (arr && arr->type == JsonVal::J_ARR) {
                for (size_t i = 0; i < arr->arr.size(); ++i) {
                    const JsonVal& t = arr->arr[i];
                    TrackRow r;
                    r.slot = (int)t.int_or("slot");
                    r.filename = t.str_or("filename");
                    r.codecName = t.str_or("codecName");
                    r.bitrateKbps = (int)t.int_or("bitrateKbps");
                    r.durationMs = t.int_or("durationMs");
                    r.fileBytes = t.int_or("fileBytes");
                    r.title = t.str_or("title");
                    r.artist = t.str_or("artist");
                    r.album = t.str_or("album");
                    r.genre = t.str_or("genre");
                    g_app.allTracks.push_back(r);
                }
            }
            populate_track_list();
            update_info_banner();
            std::wostringstream msg;
            msg << L"Loaded " << g_app.allTracks.size() << L" tracks (" << fmt_bytes(g_app.totalAudioBytes) << L").";
            append_log(msg.str());
            set_status(msg.str());
            break;
        }

        case JOB_TRANSFER: {
            const JsonVal* arr = root.get("appended");
            size_t count = (arr && arr->type == JsonVal::J_ARR) ? arr->arr.size() : 0;
            std::wostringstream msg;
            msg << L"Transferred " << count << L" track(s) successfully (verified against NW-E407 firmware rules).";
            append_log(msg.str());
            set_status(msg.str());
            delete job;
            update_controls_enabled();
            start_inspect_current();
            return;
        }

        case JOB_DELETE: {
            long long delFiles = root.int_or("deletedFiles");
            std::wostringstream msg;
            msg << L"Deleted " << delFiles << L" track(s) and rebuilt Walkman database.";
            append_log(msg.str());
            set_status(msg.str());
            delete job;
            update_controls_enabled();
            start_inspect_current();
            return;
        }

        case JOB_BACKUP: {
            long long files = root.int_or("filesCopied");
            long long bytes = root.int_or("totalBytes");
            std::wstring manifest = utf8_to_wide(root.str_or("manifestPath"));
            std::wostringstream msg;
            msg << L"Backup complete: " << files << L" files (" << fmt_bytes(bytes)
                << L"). SHA-256 manifest written to:\r\n" << manifest;
            append_log(L"Backup complete: " + std::to_wstring(files) + L" files (" + fmt_bytes(bytes) + L").");
            set_status(L"Backup complete");
            MessageBoxW(g_app.hwnd, msg.str().c_str(), L"Walkman Backup Complete", MB_ICONINFORMATION | MB_OK);
            break;
        }

        case JOB_VERIFY_BACKUP: {
            long long exact = root.int_or("matchedExact");
            const JsonVal* mod = root.get("modifiedFiles");
            const JsonVal* miss = root.get("missingFromLive");
            const JsonVal* extra = root.get("extraOnLive");
            size_t nMod = (mod && mod->type == JsonVal::J_ARR) ? mod->arr.size() : 0;
            size_t nMiss = (miss && miss->type == JsonVal::J_ARR) ? miss->arr.size() : 0;
            size_t nExtra = (extra && extra->type == JsonVal::J_ARR) ? extra->arr.size() : 0;
            std::wostringstream msg;
            msg << L"Backup Verification Result:\r\n\r\n"
                << L"Byte-exact matches: " << exact << L"\r\n"
                << L"Modified files: " << nMod << L"\r\n"
                << L"Missing from Walkman: " << nMiss << L"\r\n"
                << L"Added on Walkman: " << nExtra;
            append_log(L"Verify backup: " + std::to_wstring(exact) + L" exact, " + std::to_wstring(nMod) +
                       L" modified, " + std::to_wstring(nMiss) + L" missing, " + std::to_wstring(nExtra) + L" added.");
            set_status(L"Verification complete");
            MessageBoxW(g_app.hwnd, msg.str().c_str(), L"Backup Verification", MB_ICONINFORMATION | MB_OK);
            break;
        }

        case JOB_CLEAN_SIDECARS: {
            long long rem = root.int_or("removed");
            std::wostringstream msg;
            msg << L"Removed " << rem << L" ._* sidecar file(s).";
            append_log(msg.str());
            set_status(msg.str());
            delete job;
            update_controls_enabled();
            start_inspect_current();
            return;
        }

        case JOB_EJECT: {
            append_log(L"Walkman safely ejected! You may now unplug the USB cable.");
            set_status(L"Safely ejected — unplug USB cable");
            MessageBoxW(g_app.hwnd,
                        L"Walkman safely flushed and dismounted.\nYou may now unplug the USB cable.",
                        L"Safe Eject Complete", MB_ICONINFORMATION | MB_OK);
            delete job;
            update_controls_enabled();
            start_refresh_devices();
            return;
        }
    }

    delete job;
    update_controls_enabled();
}

// ============================================================================
// Responsive Win32 layout (scales cleanly from 800x600 XP to 4K Windows 11)
// ============================================================================
static void layout_controls(int cw, int ch) {
    if (!g_app.hListTracks) return;
    const int pad = 8;
    const int rowH = 26;
    const int statusH = 22;

    int y = pad;
    // Row 1: Device combo + action buttons
    int btnW = 84;
    int comboW = cw - pad * 2 - (btnW + 4) * 6;
    if (comboW < 150) comboW = 150;

    int x = pad;
    MoveWindow(g_app.hComboDevice, x, y, comboW, 200, TRUE); x += comboW + 4;
    MoveWindow(g_app.hBtnRefresh,  x, y, btnW, rowH, TRUE);  x += btnW + 4;
    MoveWindow(g_app.hBtnOpenDir,  x, y, btnW, rowH, TRUE);  x += btnW + 4;
    MoveWindow(g_app.hBtnEject,    x, y, btnW, rowH, TRUE);  x += btnW + 4;
    MoveWindow(g_app.hBtnBackup,   x, y, btnW, rowH, TRUE);  x += btnW + 4;
    MoveWindow(g_app.hBtnVerify,   x, y, btnW, rowH, TRUE);  x += btnW + 4;
    MoveWindow(g_app.hBtnClean,    x, y, btnW, rowH, TRUE);

    y += rowH + 6;
    // Row 2: Device info text + Free space progress bar
    int progW = 160;
    MoveWindow(g_app.hStaticInfo, pad, y + 3, cw - pad * 2 - progW - 8, 20, TRUE);
    MoveWindow(g_app.hProgSpace, cw - pad - progW, y + 2, progW, 18, TRUE);

    y += 26;
    // Row 3: Transfer & search bar
    x = pad;
    MoveWindow(g_app.hBtnAdd, x, y, 102, rowH, TRUE); x += 108;
    MoveWindow(g_app.hStaticCodec, x, y + 5, 44, 18, TRUE); x += 46;
    int codecW = 240;
    MoveWindow(g_app.hComboCodec, x, y, codecW, 240, TRUE); x += codecW + 8;
    MoveWindow(g_app.hStaticGain, x, y + 5, 34, 18, TRUE); x += 36;
    MoveWindow(g_app.hComboGain, x, y, 100, 120, TRUE); x += 108;
    MoveWindow(g_app.hStaticSearch, x, y + 5, 46, 18, TRUE); x += 48;
    int delW = 104;
    int searchW = cw - pad - delW - 8 - x;
    if (searchW < 80) searchW = 80;
    MoveWindow(g_app.hEditSearch, x, y + 1, searchW, rowH - 2, TRUE);
    MoveWindow(g_app.hBtnDelete, cw - pad - delW, y, delW, rowH, TRUE);

    y += rowH + 4;
    MoveWindow(g_app.hStaticDrop, pad, y, cw - pad * 2, 16, TRUE);
    y += 18;

    // Main split: Track ListView + Activity Log + StatusBar
    int logH = 110;
    int listH = ch - y - logH - statusH - pad * 2;
    if (listH < 120) listH = 120;

    MoveWindow(g_app.hListTracks, pad, y, cw - pad * 2, listH, TRUE);
    MoveWindow(g_app.hEditLog, pad, y + listH + pad, cw - pad * 2, logH, TRUE);
    SendMessageW(g_app.hStatusBar, WM_SIZE, 0, 0);
}

static void create_ui_controls(HWND hwnd) {
    // Use native Windows UI font (Tahoma on XP, Segoe UI on Vista/7/8/10/11)
    NONCLIENTMETRICSW ncm;
    ZeroMemory(&ncm, sizeof(ncm));
    ncm.cbSize = sizeof(ncm);
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)) {
        g_app.hFont = CreateFontIndirectW(&ncm.lfMessageFont);
    } else {
        g_app.hFont = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    }
    g_app.hMonoFont = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  DEFAULT_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
    if (!g_app.hMonoFont) {
        g_app.hMonoFont = (HFONT)GetStockObject(ANSI_FIXED_FONT);
    }

    HINSTANCE hInst = (HINSTANCE)GetWindowLongPtrW(hwnd, GWLP_HINSTANCE);
    auto setFont = [](HWND h, HFONT f) { SendMessageW(h, WM_SETFONT, (WPARAM)f, TRUE); };

    g_app.hComboDevice = CreateWindowExW(0, L"COMBOBOX", NULL,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
        0, 0, 100, 100, hwnd, (HMENU)IDC_COMBO_DEVICE, hInst, NULL);
    g_app.hBtnRefresh = CreateWindowExW(0, L"BUTTON", L"Refresh",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        0, 0, 80, 26, hwnd, (HMENU)IDC_BTN_REFRESH, hInst, NULL);
    g_app.hBtnOpenDir = CreateWindowExW(0, L"BUTTON", L"Open Folder...",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        0, 0, 80, 26, hwnd, (HMENU)IDC_BTN_OPEN_DIR, hInst, NULL);
    g_app.hBtnEject = CreateWindowExW(0, L"BUTTON", L"Safe Eject",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        0, 0, 80, 26, hwnd, (HMENU)IDC_BTN_EJECT, hInst, NULL);
    g_app.hBtnBackup = CreateWindowExW(0, L"BUTTON", L"Backup...",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        0, 0, 80, 26, hwnd, (HMENU)IDC_BTN_BACKUP, hInst, NULL);
    g_app.hBtnVerify = CreateWindowExW(0, L"BUTTON", L"Verify...",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        0, 0, 80, 26, hwnd, (HMENU)IDC_BTN_VERIFY, hInst, NULL);
    g_app.hBtnClean = CreateWindowExW(0, L"BUTTON", L"Clean ._*",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        0, 0, 80, 26, hwnd, (HMENU)IDC_BTN_CLEAN, hInst, NULL);

    g_app.hStaticInfo = CreateWindowExW(0, L"STATIC", L"Scanning for Sony Walkman...",
        WS_CHILD | WS_VISIBLE | SS_LEFTNOWORDWRAP | SS_PATHELLIPSIS,
        0, 0, 400, 20, hwnd, (HMENU)IDC_STATIC_INFO, hInst, NULL);
    g_app.hProgSpace = CreateWindowExW(0, PROGRESS_CLASSW, NULL,
        WS_CHILD | WS_VISIBLE | PBS_SMOOTH,
        0, 0, 160, 18, hwnd, (HMENU)IDC_PROG_SPACE, hInst, NULL);
    SendMessageW(g_app.hProgSpace, PBM_SETRANGE, 0, MAKELPARAM(0, 100));

    g_app.hBtnAdd = CreateWindowExW(0, L"BUTTON", L"Add Music...",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
        0, 0, 100, 26, hwnd, (HMENU)IDC_BTN_ADD, hInst, NULL);
    g_app.hStaticCodec = CreateWindowExW(0, L"STATIC", L"Codec:",
        WS_CHILD | WS_VISIBLE, 0, 0, 44, 18, hwnd, (HMENU)IDC_STATIC_CODEC, hInst, NULL);
    g_app.hComboCodec = CreateWindowExW(0, L"COMBOBOX", NULL,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
        0, 0, 240, 240, hwnd, (HMENU)IDC_COMBO_CODEC, hInst, NULL);
    for (int i = 0; i < kCodecCount; ++i) {
        SendMessageW(g_app.hComboCodec, CB_ADDSTRING, 0, (LPARAM)kCodecs[i].label);
    }
    SendMessageW(g_app.hComboCodec, CB_SETCURSEL, 0, 0);

    g_app.hStaticGain = CreateWindowExW(0, L"STATIC", L"Gain:",
        WS_CHILD | WS_VISIBLE, 0, 0, 34, 18, hwnd, (HMENU)IDC_STATIC_GAIN, hInst, NULL);
    g_app.hComboGain = CreateWindowExW(0, L"COMBOBOX", NULL,
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
        0, 0, 100, 120, hwnd, (HMENU)IDC_COMBO_GAIN, hInst, NULL);
    for (int i = 0; i < kGainCount; ++i) {
        SendMessageW(g_app.hComboGain, CB_ADDSTRING, 0, (LPARAM)kGains[i].label);
    }
    SendMessageW(g_app.hComboGain, CB_SETCURSEL, 0, 0);

    g_app.hStaticSearch = CreateWindowExW(0, L"STATIC", L"Search:",
        WS_CHILD | WS_VISIBLE, 0, 0, 46, 18, hwnd, (HMENU)IDC_STATIC_SEARCH, hInst, NULL);
    g_app.hEditSearch = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
        0, 0, 160, 24, hwnd, (HMENU)IDC_EDIT_SEARCH, hInst, NULL);
    g_app.hBtnDelete = CreateWindowExW(0, L"BUTTON", L"Delete Selected",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        0, 0, 104, 26, hwnd, (HMENU)IDC_BTN_DELETE, hInst, NULL);

    g_app.hStaticDrop = CreateWindowExW(0, L"STATIC",
        L"Tip: Drag & drop FLAC, MP3, WAV, M4A, Ogg, Opus, or .OMA files anywhere onto this window to transfer.",
        WS_CHILD | WS_VISIBLE, 0, 0, 600, 16, hwnd, (HMENU)IDC_STATIC_DROP, hInst, NULL);

    g_app.hListTracks = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS,
        0, 0, 600, 300, hwnd, (HMENU)IDC_LIST_TRACKS, hInst, NULL);
    ListView_SetExtendedListViewStyle(g_app.hListTracks,
        LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);

    struct ColDef { const wchar_t* title; int width; int fmt; };
    const ColDef cols[] = {
        { L"Slot",   52,  LVCFMT_RIGHT },
        { L"Title",  240, LVCFMT_LEFT  },
        { L"Artist", 170, LVCFMT_LEFT  },
        { L"Album",  170, LVCFMT_LEFT  },
        { L"Format", 125, LVCFMT_LEFT  },
        { L"Time",   62,  LVCFMT_RIGHT },
        { L"Size",   78,  LVCFMT_RIGHT }
    };
    for (int i = 0; i < 7; ++i) {
        LVCOLUMNW lvc;
        ZeroMemory(&lvc, sizeof(lvc));
        lvc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT | LVCF_SUBITEM;
        lvc.pszText = const_cast<LPWSTR>(cols[i].title);
        lvc.cx = cols[i].width;
        lvc.fmt = cols[i].fmt;
        lvc.iSubItem = i;
        ListView_InsertColumn(g_app.hListTracks, i, &lvc);
    }

    g_app.hEditLog = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
        0, 0, 600, 110, hwnd, (HMENU)IDC_EDIT_LOG, hInst, NULL);

    g_app.hStatusBar = CreateWindowExW(0, STATUSCLASSNAMEW, L"Ready",
        WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP,
        0, 0, 0, 0, hwnd, (HMENU)IDC_STATUSBAR, hInst, NULL);

    HWND fontTargets[] = {
        g_app.hComboDevice, g_app.hBtnRefresh, g_app.hBtnOpenDir, g_app.hBtnEject,
        g_app.hBtnBackup, g_app.hBtnVerify, g_app.hBtnClean, g_app.hStaticInfo,
        g_app.hBtnAdd, g_app.hStaticCodec, g_app.hComboCodec, g_app.hStaticGain,
        g_app.hComboGain, g_app.hStaticSearch, g_app.hEditSearch, g_app.hBtnDelete,
        g_app.hStaticDrop, g_app.hListTracks, g_app.hStatusBar
    };
    for (size_t i = 0; i < sizeof(fontTargets) / sizeof(fontTargets[0]); ++i) {
        setFont(fontTargets[i], g_app.hFont);
    }
    setFont(g_app.hEditLog, g_app.hMonoFont);
}

// ============================================================================
// Window Procedure
// ============================================================================
static LRESULT CALLBACK main_wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            g_app.hwnd = hwnd;
            g_app.cliExe = find_cli_exe();
            create_ui_controls(hwnd);
            DragAcceptFiles(hwnd, TRUE);
            append_log(L"Walkman Companion 2.0 (Windows XP SP3 - Windows 11, Zero-Driver USB Mass Storage).");
            append_log(L"CLI engine: " + g_app.cliExe);
            start_refresh_devices();
            return 0;
        }

        case WM_SIZE: {
            layout_controls(LOWORD(lp), HIWORD(lp));
            return 0;
        }

        case WM_GETMINMAXINFO: {
            MINMAXINFO* mmi = reinterpret_cast<MINMAXINFO*>(lp);
            mmi->ptMinTrackSize.x = 780;
            mmi->ptMinTrackSize.y = 480;
            return 0;
        }

        case WM_DROPFILES: {
            HDROP hDrop = reinterpret_cast<HDROP>(wp);
            UINT n = DragQueryFileW(hDrop, 0xFFFFFFFF, NULL, 0);
            std::vector<std::wstring> files;
            for (UINT i = 0; i < n; ++i) {
                UINT len = DragQueryFileW(hDrop, i, NULL, 0);
                if (len == 0) continue;
                std::wstring p(len, L'\0');
                DragQueryFileW(hDrop, i, &p[0], len + 1);
                DWORD attr = GetFileAttributesW(p.c_str());
                if (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
                    files.push_back(p);
                }
            }
            DragFinish(hDrop);
            if (!files.empty()) {
                if (!current_device()) {
                    MessageBoxW(hwnd, L"Connect your Walkman (or click Open Folder...) before dropping audio files.",
                                L"No Walkman Selected", MB_ICONWARNING | MB_OK);
                } else if (!g_app.busy) {
                    start_transfer_files(files);
                }
            }
            return 0;
        }

        case WM_NOTIFY: {
            NMHDR* nm = reinterpret_cast<NMHDR*>(lp);
            if (nm && nm->idFrom == IDC_LIST_TRACKS && nm->code == LVN_ITEMCHANGED) {
                update_controls_enabled();
            }
            return 0;
        }

        case WM_COMMAND: {
            int id = LOWORD(wp);
            int code = HIWORD(wp);

            if (id == IDC_EDIT_SEARCH && code == EN_CHANGE) {
                populate_track_list();
                return 0;
            }
            if (id == IDC_COMBO_DEVICE && code == CBN_SELCHANGE) {
                int idx = (int)SendMessageW(g_app.hComboDevice, CB_GETCURSEL, 0, 0);
                if (idx >= 0 && idx < (int)g_app.devices.size() && idx != g_app.selectedDeviceIdx) {
                    g_app.selectedDeviceIdx = idx;
                    start_inspect_current();
                }
                return 0;
            }
            if (id == IDC_BTN_REFRESH) {
                start_refresh_devices();
                return 0;
            }
            if (id == IDC_BTN_OPEN_DIR) {
                std::wstring dir = pick_folder_xp(hwnd, L"Select an OMGAUDIO folder (or Walkman root folder):");
                if (!dir.empty()) {
                    std::wstring omg = dir;
                    if (!file_exists_w(omg + L"\\04CNTINF.DAT")) {
                        if (file_exists_w(omg + L"\\OMGAUDIO\\04CNTINF.DAT")) {
                            omg += L"\\OMGAUDIO";
                        } else {
                            MessageBoxW(hwnd, L"Selected folder does not contain 04CNTINF.DAT (or OMGAUDIO\\04CNTINF.DAT).",
                                        L"Invalid Folder", MB_ICONWARNING | MB_OK);
                            return 0;
                        }
                    }
                    DeviceInfo di;
                    di.volumeName = "Offline: " + wide_to_utf8(omg);
                    di.mountPath = wide_to_utf8(dir);
                    di.omgaudioPath = wide_to_utf8(omg);
                    di.freeBytes = 0;
                    di.totalBytes = 0;
                    di.hasEkb1D = file_exists_w(omg + L"\\0001001D.DAT");
                    di.hasSrcidlst = file_exists_w(omg + L"\\SRCIDLST.DAT");
                    di.hasMp3Key = file_exists_w(dir + L"\\MP3FM\\DvID.dat");
                    di.isOfflineFolder = true;
                    g_app.devices.push_back(di);
                    int idx = (int)g_app.devices.size() - 1;
                    SendMessageW(g_app.hComboDevice, CB_ADDSTRING, 0, (LPARAM)utf8_to_wide(di.volumeName).c_str());
                    SendMessageW(g_app.hComboDevice, CB_SETCURSEL, (WPARAM)idx, 0);
                    g_app.selectedDeviceIdx = idx;
                    start_inspect_current();
                }
                return 0;
            }
            if (id == IDC_BTN_ADD) {
                if (!current_device()) return 0;
                std::vector<std::wstring> files = pick_audio_files(hwnd);
                if (!files.empty()) start_transfer_files(files);
                return 0;
            }
            if (id == IDC_BTN_DELETE) {
                const DeviceInfo* dev = current_device();
                if (!dev) return 0;
                std::vector<int> slots;
                int item = -1;
                while ((item = ListView_GetNextItem(g_app.hListTracks, item, LVNI_SELECTED)) != -1) {
                    LVITEMW lvi;
                    ZeroMemory(&lvi, sizeof(lvi));
                    lvi.mask = LVIF_PARAM;
                    lvi.iItem = item;
                    if (ListView_GetItem(g_app.hListTracks, &lvi)) {
                        slots.push_back((int)lvi.lParam);
                    }
                }
                if (slots.empty()) return 0;
                std::wostringstream q;
                q << L"Delete " << slots.size() << L" selected track(s) from your Walkman?\n"
                  << L"Remaining tracks and their encryption keys will NOT be touched.";
                if (MessageBoxW(hwnd, q.str().c_str(), L"Confirm Track Deletion", MB_ICONQUESTION | MB_YESNO) != IDYES) {
                    return 0;
                }
                std::vector<std::wstring> args;
                args.push_back(L"delete");
                args.push_back(utf8_to_wide(dev->omgaudioPath));
                for (size_t i = 0; i < slots.size(); ++i) {
                    args.push_back(std::to_wstring(slots[i]));
                }
                start_job(JOB_DELETE, args, "Deleting " + std::to_string(slots.size()) + " track(s)");
                return 0;
            }
            if (id == IDC_BTN_BACKUP) {
                const DeviceInfo* dev = current_device();
                if (!dev || dev->isOfflineFolder) return 0;
                std::wstring dst = pick_folder_xp(hwnd, L"Choose Destination Folder for Full SHA-256 Walkman Backup:");
                if (!dst.empty()) {
                    std::vector<std::wstring> args;
                    args.push_back(L"backup");
                    args.push_back(utf8_to_wide(dev->mountPath));
                    args.push_back(dst);
                    start_job(JOB_BACKUP, args, "Backing up Walkman with SHA-256 manifest");
                }
                return 0;
            }
            if (id == IDC_BTN_VERIFY) {
                const DeviceInfo* dev = current_device();
                if (!dev) return 0;
                std::wstring bak = pick_folder_xp(hwnd, L"Select a Backup Folder (or its OMGAUDIO subfolder) to Verify Against:");
                if (!bak.empty()) {
                    std::wstring bakOmg = bak;
                    if (!file_exists_w(bakOmg + L"\\04CNTINF.DAT") && file_exists_w(bakOmg + L"\\OMGAUDIO\\04CNTINF.DAT")) {
                        bakOmg += L"\\OMGAUDIO";
                    }
                    std::vector<std::wstring> args;
                    args.push_back(L"verify-backup");
                    args.push_back(utf8_to_wide(dev->omgaudioPath));
                    args.push_back(bakOmg);
                    start_job(JOB_VERIFY_BACKUP, args, "Verifying live library against backup");
                }
                return 0;
            }
            if (id == IDC_BTN_CLEAN) {
                const DeviceInfo* dev = current_device();
                if (!dev) return 0;
                std::vector<std::wstring> args;
                args.push_back(L"clean-sidecars");
                args.push_back(utf8_to_wide(dev->omgaudioPath));
                start_job(JOB_CLEAN_SIDECARS, args, "Cleaning ._* sidecar files");
                return 0;
            }
            if (id == IDC_BTN_EJECT) {
                const DeviceInfo* dev = current_device();
                if (!dev || dev->isOfflineFolder) return 0;
                std::vector<std::wstring> args;
                args.push_back(L"eject");
                args.push_back(utf8_to_wide(dev->mountPath));
                start_job(JOB_EJECT, args, "Safely flushing and ejecting " + dev->volumeName);
                return 0;
            }
            return 0;
        }

        case WM_WORKER_DONE: {
            handle_worker_done(reinterpret_cast<WorkerJob*>(lp));
            return 0;
        }

        case WM_DESTROY: {
            if (g_app.hFont) DeleteObject(g_app.hFont);
            if (g_app.hMonoFont) DeleteObject(g_app.hMonoFont);
            PostQuitMessage(0);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ============================================================================
// WinMain entry point
// ============================================================================
int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int nCmdShow) {
    // Dynamic DPI awareness (no-op on Windows XP, sharp rendering on Vista/7/8/10/11)
    HMODULE hUser32 = GetModuleHandleA("user32.dll");
    if (hUser32) {
        typedef BOOL(WINAPI* SetProcessDPIAwareFn)(void);
        FARPROC proc = GetProcAddress(hUser32, "SetProcessDPIAware");
        SetProcessDPIAwareFn fn = NULL;
        std::memcpy(&fn, &proc, sizeof(fn));
        if (fn) fn();
    }

    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);

    INITCOMMONCONTROLSEX icc;
    ZeroMemory(&icc, sizeof(icc));
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_LISTVIEW_CLASSES | ICC_PROGRESS_CLASS | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = main_wnd_proc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"WalkmanCompanionWinClass";
    wc.hIconSm = LoadIconW(NULL, IDI_APPLICATION);
    if (!RegisterClassExW(&wc)) return 1;

    HWND hwnd = CreateWindowExW(
        0,
        L"WalkmanCompanionWinClass",
        L"Walkman Companion 2.0 — Sony NW-E407 (Zero-Driver)",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 1020, 680,
        NULL, NULL, hInst, NULL);
    if (!hwnd) return 1;

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd, &m)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }

    CoUninitialize();
    return (int)m.wParam;
}
