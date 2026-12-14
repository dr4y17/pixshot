#define COBJMACROS
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <commdlg.h>
#include <shobjidl.h>
#include <mmsystem.h>
#include <dwmapi.h>
#include <wincodec.h>
#include <stdio.h>
#include <math.h>
#include "app.h"
#include "gfx.h"
#include "img.h"
#include "editor.h"

#define WM_TRAY    (WM_APP + 1)
#define WM_SAVED   (WM_APP + 2)
#define WM_GIFDONE (WM_APP + 3)
#define WM_SHOWME  (WM_APP + 4)
#define WM_THUMBS  (WM_APP + 5)
#define TIMER_FRAME 1
#define TIMER_CAP   2
#define TIMER_OVL   3
#define TIMER_TOAST 4
#define TIMER_REC   5

HWND g_hwnd;
static HINSTANCE hinst;
static uint32_t *fbpx; static HBITMAP fbbmp; static HDC fbdc;
static int scale = 1, curH = WIN_H0;
static LARGE_INTEGER qpf, qp0;
static double lastT;
static wchar_t iniPath[MAX_PATH];
static NOTIFYICONDATAW nid;
static UINT taskbarCreated;
static int wasVisible, pendingMode = -1;

#define LOGMAX 4000
static wchar_t *logs[LOGMAX]; static int logN, logHead;
static CRITICAL_SECTION logCs, histCs;
static HANDLE cout; static int cliMode;
static void cprint(const wchar_t *fmt, ...);
void log_add(const wchar_t *tag, const wchar_t *fmt, ...) {
    wchar_t m[400], l[480];
    va_list ap; va_start(ap, fmt); vswprintf(m, 400, fmt, ap); va_end(ap);
    SYSTEMTIME st; GetLocalTime(&st);
    swprintf(l, 480, L"[%02d:%02d:%02d] [%ls] %ls", st.wHour, st.wMinute, st.wSecond, tag, m);
    EnterCriticalSection(&logCs);
    int i = (logHead + logN) % LOGMAX;
    if (logN == LOGMAX) { free(logs[logHead]); logHead = (logHead + 1) % LOGMAX; i = (logHead + logN - 1) % LOGMAX; } else logN++;
    logs[i] = _wcsdup(l);
    LeaveCriticalSection(&logCs);
}
int log_count(void) { return logN; }
const wchar_t *log_line(int i) { return logs[(logHead + i) % LOGMAX]; }
static double now_s(void) { LARGE_INTEGER q; QueryPerformanceCounter(&q); return (double)(q.QuadPart - qp0.QuadPart) / qpf.QuadPart; }

static void default_dir(wchar_t *o) {
    PWSTR p = NULL;
    if (SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_Pictures, 0, NULL, &p)) && p) { swprintf(o, 520, L"%ls\\PixShot", p); CoTaskMemFree(p); }
    else { GetModuleFileNameW(NULL, o, 520); wchar_t *s = wcsrchr(o, L'\\'); if (s) wcscpy(s, L"\\Shots"); }
}
static int geti(const wchar_t *k, int def) { return GetPrivateProfileIntW(L"pixshot", k, def, iniPath); }
static void load_settings(void) {
    GetModuleFileNameW(NULL, iniPath, MAX_PATH);
    wchar_t *d = wcsrchr(iniPath, L'.'); if (d) wcscpy(d, L".ini");
    int pl = PRIMARYLANGID(GetUserDefaultUILanguage()), def = pl == LANG_RUSSIAN ? 0 : pl == LANG_CHINESE ? 2 : 1;
    A.sound = geti(L"sound", 1);
    A.lang = geti(L"lang", def); if (A.lang < 0 || A.lang > 2) A.lang = def;
    A.copyAfter = geti(L"copy", 1); A.saveAfter = geti(L"save", 1);
    if (!A.copyAfter && !A.saveAfter) A.copyAfter = 1;
    A.cursor = geti(L"cursor", 1); A.toTray = geti(L"tray", 1); A.autostart = geti(L"autostart", 0);
    A.hotkey = geti(L"hotkey", -1);
    A.hkMod = geti(L"hkmod", 0); A.hkVk = geti(L"hkvk", 0);
    A.delay = geti(L"delay", 0);
    if (A.delay != 0 && A.delay != 3 && A.delay != 5 && A.delay != 10) A.delay = 0;
    GetPrivateProfileStringW(L"pixshot", L"dir", L"", A.saveDir, 520, iniPath);
    if (!A.saveDir[0]) default_dir(A.saveDir);
}
static void puti(const wchar_t *k, int v) { wchar_t s[16]; swprintf(s, 16, L"%d", v); WritePrivateProfileStringW(L"pixshot", k, s, iniPath); }
void plat_save_settings(void) {
    puti(L"sound", A.sound); puti(L"lang", A.lang); puti(L"copy", A.copyAfter); puti(L"save", A.saveAfter);
    puti(L"cursor", A.cursor); puti(L"tray", A.toTray); puti(L"autostart", A.autostart); puti(L"hotkey", A.hotkey); puti(L"delay", A.delay);
    puti(L"hkmod", A.hkMod); puti(L"hkvk", A.hkVk);
    WritePrivateProfileStringW(L"pixshot", L"dir", A.saveDir, iniPath);
}

static BYTE wavOk[44 + 22050], wavErr[44 + 22050], wavShut[44 + 22050];
static void wav_hdr(BYTE *w, int len) {
    memcpy(w, "RIFF", 4); *(DWORD *)(w + 4) = 36 + len; memcpy(w + 8, "WAVEfmt ", 8);
    *(DWORD *)(w + 16) = 16; *(WORD *)(w + 20) = 1; *(WORD *)(w + 22) = 1; *(DWORD *)(w + 24) = 22050; *(DWORD *)(w + 28) = 22050;
    *(WORD *)(w + 32) = 1; *(WORD *)(w + 34) = 8; memcpy(w + 36, "data", 4); *(DWORD *)(w + 40) = len;
}
static void synth(BYTE *w, const float *notes, int n, float dur) {
    int rate = 22050, len = 0;
    BYTE *d = w + 44;
    for (int k = 0; k < n; k++) {
        int ns = (int)(rate * dur);
        for (int i = 0; i < ns && len < 22050; i++, len++) {
            float t = (float)i / rate, env = 1.0f - (float)i / ns;
            int sq = fmodf(t * notes[k], 1.0f) < 0.5f ? 1 : -1;
            d[len] = (BYTE)(128 + sq * 34 * env * env);
        }
    }
    wav_hdr(w, len);
}
static void synth_shutter(BYTE *w) {
    BYTE *d = w + 44; int len = 0; uint32_t r = 12345;
    for (int k = 0; k < 2; k++) {
        int ns = k ? 2600 : 1500;
        for (int i = 0; i < ns; i++, len++) {
            r = r * 1103515245u + 12345u;
            float env = 1.0f - (float)i / ns; env *= env * env;
            float nz = ((r >> 16) & 255) / 128.0f - 1.0f;
            d[len] = (BYTE)(128 + nz * 70 * env);
        }
        for (int i = 0; i < 1400 && !k; i++, len++) d[len] = 128;
    }
    wav_hdr(w, len);
}
void plat_beep(int kind) {
    if (!A.sound || cliMode) return;
    PlaySoundW((LPCWSTR)(kind == 1 ? wavOk : kind == 3 ? wavShut : wavErr), NULL, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}


static const UINT HK_MOD[HK_COUNT][3] = {
    {0, MOD_SHIFT, MOD_CONTROL},
    {MOD_ALT | MOD_SHIFT, MOD_ALT | MOD_SHIFT, MOD_ALT | MOD_SHIFT},
    {MOD_CONTROL | MOD_ALT, MOD_CONTROL | MOD_ALT, MOD_CONTROL | MOD_ALT},
};
static const UINT HK_VK[HK_COUNT][3] = {
    {VK_SNAPSHOT, VK_SNAPSHOT, VK_SNAPSHOT},
    {'S', 'F', 'G'},
    {'S', 'F', 'G'},
};
static int snipping_prtsc(void) {
    DWORD v = 0, n = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Keyboard", L"PrintScreenKeyForSnippingEnabled", RRF_RT_REG_DWORD, NULL, &v, &n)) return 0;
    return v == 1;
}
static int hk_combo(int idx, UINT *mod, UINT *vk) {
    if (idx >= 0 && idx < HK_COUNT) { for (int m = 0; m < 3; m++) { mod[m] = HK_MOD[idx][m]; vk[m] = HK_VK[idx][m]; } return 3; }
    if (idx != HK_CUSTOM || !A.hkVk) return 0;
    static const UINT extra[3] = {MOD_SHIFT, MOD_CONTROL, MOD_ALT};
    mod[0] = (UINT)A.hkMod; vk[0] = (UINT)A.hkVk;
    int n = 1;
    for (int k = 0; k < 3 && n < 3; k++) if (!(A.hkMod & extra[k])) { mod[n] = A.hkMod | extra[k]; vk[n] = A.hkVk; n++; }
    return n;
}
static int hk_valid(UINT mod, UINT vk) {
    if (!vk || vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_LWIN || vk == VK_RWIN) return 0;
    if (vk == VK_LSHIFT || vk == VK_RSHIFT || vk == VK_LCONTROL || vk == VK_RCONTROL || vk == VK_LMENU || vk == VK_RMENU) return 0;
    if (mod & (MOD_CONTROL | MOD_ALT | MOD_WIN)) return 1;
    if (vk >= VK_F1 && vk <= VK_F24) return 1;
    if (vk == VK_SNAPSHOT || vk == VK_PAUSE || vk == VK_SCROLL) return 1;
    return 0;
}
static void key_name(UINT vk, wchar_t *o, int n) {
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) { swprintf(o, n, L"%c", (wchar_t)vk); return; }
    if (vk >= VK_F1 && vk <= VK_F24) { swprintf(o, n, L"F%u", vk - VK_F1 + 1); return; }
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) { swprintf(o, n, L"NUM%u", vk - VK_NUMPAD0); return; }
    static const struct { UINT vk; const wchar_t *s; } K[] = {
        {VK_SNAPSHOT, L"PRTSC"}, {VK_PAUSE, L"PAUSE"}, {VK_SCROLL, L"SCRLK"}, {VK_INSERT, L"INS"}, {VK_DELETE, L"DEL"},
        {VK_HOME, L"HOME"}, {VK_END, L"END"}, {VK_PRIOR, L"PGUP"}, {VK_NEXT, L"PGDN"}, {VK_SPACE, L"SPACE"},
        {VK_RETURN, L"ENTER"}, {VK_TAB, L"TAB"}, {VK_BACK, L"BKSP"}, {VK_UP, L"UP"}, {VK_DOWN, L"DOWN"},
        {VK_LEFT, L"LEFT"}, {VK_RIGHT, L"RIGHT"}, {VK_OEM_3, L"`"}, {VK_OEM_MINUS, L"-"}, {VK_OEM_PLUS, L"="},
        {VK_OEM_4, L"["}, {VK_OEM_6, L"]"}, {VK_OEM_1, L";"}, {VK_OEM_7, L"'"}, {VK_OEM_COMMA, L","},
        {VK_OEM_PERIOD, L"."}, {VK_OEM_2, L"/"}, {VK_OEM_5, L"\\"}, {VK_MULTIPLY, L"NUM*"}, {VK_ADD, L"NUM+"},
        {VK_SUBTRACT, L"NUM-"}, {VK_DIVIDE, L"NUM/"}, {VK_DECIMAL, L"NUM."},
    };
    for (unsigned i = 0; i < sizeof K / sizeof *K; i++) if (K[i].vk == vk) { wcsncpy(o, K[i].s, n); return; }
    swprintf(o, n, L"KEY%u", vk);
}
const wchar_t *hk_custom_name(int mode) {
    static wchar_t buf[3][48];
    UINT mod[3] = {0}, vk[3] = {0};
    int n = hk_combo(HK_CUSTOM, mod, vk);
    if (mode < 0 || mode > 2 || mode >= n) return L"-";
    wchar_t k[16]; key_name(vk[mode], k, 16);
    swprintf(buf[mode], 48, L"%ls%ls%ls%ls%ls", mod[mode] & MOD_WIN ? L"WIN+" : L"", mod[mode] & MOD_CONTROL ? L"CTRL+" : L"",
             mod[mode] & MOD_ALT ? L"ALT+" : L"", mod[mode] & MOD_SHIFT ? L"SHIFT+" : L"", k);
    return buf[mode];
}
static int hk_register(int idx) {
    for (int m = 0; m < 3; m++) UnregisterHotKey(g_hwnd, 100 + m);
    if (idx == HK_PRTSC && snipping_prtsc()) { log_add(L"KEY", L"PrtScn opens the Windows Snipping Tool (Settings > Accessibility > Keyboard)"); return 0; }
    UINT mod[3], vk[3];
    int n = hk_combo(idx, mod, vk);
    if (!n) return 0;
    int ok = 1;
    for (int m = 0; m < n; m++) if (!RegisterHotKey(g_hwnd, 100 + m, mod[m] | MOD_NOREPEAT, vk[m])) ok = 0;
    if (!ok) for (int m = 0; m < 3; m++) UnregisterHotKey(g_hwnd, 100 + m);
    return ok;
}
void plat_set_hotkey(int idx) {
    A.hotkey = idx;
    A.hotkeyOk = hk_register(idx);
    log_add(L"KEY", L"Hotkeys %ls / %ls / %ls: %ls", hotkey_name(idx, 0), hotkey_name(idx, 1), hotkey_name(idx, 2), A.hotkeyOk ? L"ok" : L"in use");
}
void plat_hk_record(int on) {
    A.hkRec = on;
    if (on) { for (int m = 0; m < 3; m++) UnregisterHotKey(g_hwnd, 100 + m); SetForegroundWindow(g_hwnd); SetFocus(g_hwnd); }
    else plat_set_hotkey(A.hotkey);
}
static int hk_capture(UINT vk) {
    if (vk == VK_ESCAPE) { plat_hk_record(0); return 1; }
    UINT mod = (GetKeyState(VK_CONTROL) < 0 ? MOD_CONTROL : 0) | (GetKeyState(VK_MENU) < 0 ? MOD_ALT : 0) |
               (GetKeyState(VK_SHIFT) < 0 ? MOD_SHIFT : 0) | ((GetKeyState(VK_LWIN) < 0 || GetKeyState(VK_RWIN) < 0) ? MOD_WIN : 0);
    if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU || vk == VK_LWIN || vk == VK_RWIN || (vk >= VK_LSHIFT && vk <= VK_RMENU)) return 1;
    if (!hk_valid(mod, vk)) { ui_set_status(ST_WARN, L"%ls", T(S_HK_BAD)); plat_beep(2); return 1; }
    int om = A.hkMod, ov = A.hkVk, oh = A.hotkey;
    A.hkMod = (int)mod; A.hkVk = (int)vk; A.hkRec = 0;
    plat_set_hotkey(HK_CUSTOM);
    if (!A.hotkeyOk) {
        ui_set_status(ST_ERR, L"%ls: %ls", T(S_HK_TAKEN), hk_custom_name(0));
        plat_beep(2);
        A.hkMod = om; A.hkVk = ov; plat_set_hotkey(oh);
        return 1;
    }
    plat_save_settings();
    ui_set_status(ST_OK, L"%ls: %ls", T(S_HK_SET), hk_custom_name(0));
    plat_beep(1);
    if (nid.cbSize) { swprintf(nid.szTip, 128, L"PixShot · %ls", hotkey_name(A.hotkey, CAP_REGION)); Shell_NotifyIconW(NIM_MODIFY, &nid); }
    return 1;
}
static void hk_init(void) {
    if (A.hotkey == HK_CUSTOM && A.hkVk) { plat_set_hotkey(HK_CUSTOM); if (A.hotkeyOk) return; }
    if (A.hotkey >= 0 && A.hotkey < HK_COUNT) { plat_set_hotkey(A.hotkey); if (A.hotkeyOk) return; }
    for (int i = 0; i < HK_COUNT; i++) { plat_set_hotkey(i); if (A.hotkeyOk) return; }
    plat_set_hotkey(0);
}

void plat_set_autostart(int on) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_SET_VALUE, &k)) return;
    if (on) {
        wchar_t exe[MAX_PATH], v[MAX_PATH + 16]; GetModuleFileNameW(NULL, exe, MAX_PATH);
        swprintf(v, MAX_PATH + 16, L"\"%ls\" --tray", exe);
        RegSetValueExW(k, L"PixShot", 0, REG_SZ, (const BYTE *)v, (DWORD)(wcslen(v) + 1) * 2);
    } else RegDeleteValueW(k, L"PixShot");
    RegCloseKey(k);
    log_add(L"APP", L"Start with Windows: %ls", on ? L"on" : L"off");
}

void plat_minimize(void) { ShowWindow(g_hwnd, SW_MINIMIZE); }
static void tray_add(void);
static int toastShown;
void plat_close(void) {
    if (A.toTray && !cliMode) {
        ShowWindow(g_hwnd, SW_HIDE);
        if (!toastShown) { toastShown = 1; ui_set_status(ST_INFO, L"%ls", T(S_ST_TRAY)); }
        return;
    }
    if (A.rec == REC_ON) plat_stop_record();
    DestroyWindow(g_hwnd);
}
static void show_main(void) {
    ShowWindow(g_hwnd, SW_SHOW);
    if (IsIconic(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE);
    SetForegroundWindow(g_hwnd);
}
void plat_open_dir(const wchar_t *dir) { SHCreateDirectoryExW(NULL, dir, NULL); ShellExecuteW(g_hwnd, L"open", dir, NULL, NULL, SW_SHOWNORMAL); }
void plat_open_file(const wchar_t *path) { ShellExecuteW(g_hwnd, L"open", path, NULL, NULL, SW_SHOWNORMAL); }
void plat_show_file(const wchar_t *path) {
    wchar_t a[600]; swprintf(a, 600, L"/select,\"%ls\"", path);
    ShellExecuteW(g_hwnd, L"open", L"explorer.exe", a, NULL, SW_SHOWNORMAL);
}
void plat_pick_dir(void) {
    IFileOpenDialog *d;
    if (FAILED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&d))) return;
    IFileOpenDialog_SetOptions(d, FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
    if (SUCCEEDED(IFileOpenDialog_Show(d, g_hwnd))) {
        IShellItem *it;
        if (SUCCEEDED(IFileOpenDialog_GetResult(d, &it))) {
            PWSTR p;
            if (SUCCEEDED(IShellItem_GetDisplayName(it, SIGDN_FILESYSPATH, &p))) { wcsncpy(A.saveDir, p, 519); CoTaskMemFree(p); plat_save_settings(); log_add(L"APP", L"Folder: %ls", A.saveDir); }
            IShellItem_Release(it);
        }
    }
    IFileOpenDialog_Release(d);
}
void plat_open_log(void) {
    wchar_t p[MAX_PATH]; GetTempPathW(MAX_PATH, p); wcscat(p, L"pixshot.log");
    FILE *f = _wfopen(p, L"wt, ccs=UTF-8");
    if (!f) return;
    EnterCriticalSection(&logCs);
    for (int i = 0; i < logN; i++) fwprintf(f, L"%ls\n", log_line(i));
    LeaveCriticalSection(&logCs);
    fclose(f);
    ShellExecuteW(g_hwnd, L"open", p, NULL, NULL, SW_SHOWNORMAL);
}

static int clip_dib(const uint32_t *px, int w, int h, int stride) {
    int rb = (w * 3 + 3) & ~3;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + (size_t)rb * h);
    if (!g) return 0;
    BYTE *p = GlobalLock(g);
    BITMAPINFOHEADER bh = {sizeof bh, w, h, 1, 24, BI_RGB};
    bh.biSizeImage = rb * h;
    memcpy(p, &bh, sizeof bh);
    BYTE *d = p + sizeof bh;
    for (int y = 0; y < h; y++) {
        const uint32_t *s = px + (size_t)(h - 1 - y) * stride; BYTE *r = d + (size_t)y * rb;
        for (int x = 0; x < w; x++) { r[x * 3] = (BYTE)s[x]; r[x * 3 + 1] = (BYTE)(s[x] >> 8); r[x * 3 + 2] = (BYTE)(s[x] >> 16); }
    }
    GlobalUnlock(g);
    for (int k = 0; k < 10; k++) { if (OpenClipboard(g_hwnd)) { EmptyClipboard(); SetClipboardData(CF_DIB, g); CloseClipboard(); return 1; } Sleep(30); }
    GlobalFree(g);
    return 0;
}
static int clip_text(const wchar_t *s) {
    size_t n = (wcslen(s) + 1) * 2;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, n); if (!g) return 0;
    memcpy(GlobalLock(g), s, n); GlobalUnlock(g);
    if (!OpenClipboard(g_hwnd)) { GlobalFree(g); return 0; }
    EmptyClipboard(); SetClipboardData(CF_UNICODETEXT, g); CloseClipboard();
    return 1;
}
static int clip_file(const wchar_t *path) {
    size_t n = sizeof(DROPFILES) + (wcslen(path) + 2) * 2;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, n); if (!g) return 0;
    DROPFILES *df = GlobalLock(g); df->pFiles = sizeof(DROPFILES); df->fWide = TRUE;
    wcscpy((wchar_t *)((BYTE *)df + sizeof(DROPFILES)), path);
    GlobalUnlock(g);
    if (!OpenClipboard(g_hwnd)) { GlobalFree(g); return 0; }
    EmptyClipboard(); SetClipboardData(CF_HDROP, g); CloseClipboard();
    return 1;
}

static int write_file(const wchar_t *path, const void *d, size_t n) {
    wchar_t tmp[540]; swprintf(tmp, 540, L"%ls.part", path);
    HANDLE f = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    DWORD wr = 0; size_t off = 0; int ok = 1;
    while (off < n && ok) { DWORD c = n - off > (1u << 24) ? (1u << 24) : (DWORD)(n - off); ok = WriteFile(f, (const BYTE *)d + off, c, &wr, NULL) && wr == c; off += c; }
    CloseHandle(f);
    if (!ok || !MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING)) { DeleteFileW(tmp); return 0; }
    return 1;
}
static void unique_name(wchar_t *out, const wchar_t *ext) {
    SYSTEMTIME st; GetLocalTime(&st);
    SHCreateDirectoryExW(NULL, A.saveDir, NULL);
    for (int k = 1; k < 1000; k++) {
        if (k == 1) swprintf(out, 520, L"%ls\\PixShot_%04d-%02d-%02d_%02d-%02d-%02d.%ls", A.saveDir, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, ext);
        else swprintf(out, 520, L"%ls\\PixShot_%04d-%02d-%02d_%02d-%02d-%02d_%d.%ls", A.saveDir, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, k, ext);
        if (GetFileAttributesW(out) == INVALID_FILE_ATTRIBUTES) return;
    }
}

static void hist_add(const wchar_t *path, int w, int h, int kind, uint64_t bytes, const uint32_t *px, int stride) {
    EnterCriticalSection(&histCs);
    if (A.nhist == MAX_HIST) A.nhist--;
    memmove(&A.hist[1], &A.hist[0], sizeof(Shot) * A.nhist);
    Shot *s = &A.hist[0];
    memset(s, 0, sizeof *s);
    wcsncpy(s->path, path, 519);
    const wchar_t *b = wcsrchr(path, L'\\'); wcsncpy(s->name, b ? b + 1 : path, 127);
    s->w = w; s->h = h; s->kind = kind; s->ok = 1; s->bytes = bytes;
    if (px) { make_thumb(px, w, h, stride, s->thumb); s->thumbOk = 1; }
    A.nhist++;
    LeaveCriticalSection(&histCs);
}

typedef struct { uint32_t *px; int w, h; wchar_t path[520]; int copied; } SaveJob;
static DWORD WINAPI save_thread(void *arg) {
    SaveJob *j = arg;
    Buf b = {0};
    int ok = png_encode(j->px, j->w, j->h, j->w, &b) && write_file(j->path, b.p, b.n);
    uint64_t n = b.n; free(b.p);
    if (ok) log_add(L"SAVE", L"%ls (%dx%d, %llu bytes)", j->path, j->w, j->h, (unsigned long long)n);
    else log_add(L"ERR", L"Could not save %ls (error %lu)", j->path, GetLastError());
    PostMessageW(g_hwnd, WM_SAVED, ok, (LPARAM)j);
    return 0;
}

static Shot lastCopy;
static HWND toastWnd; static double toastT0; static int toastIdx = -1; static const wchar_t *toastTitle;
static uint32_t *toastPx; static HBITMAP toastBmp; static HDC toastDc;
#define TOAST_W 330
#define TOAST_H 84
static void toast_show(int histIdx, const wchar_t *title) {
    if (IsWindowVisible(g_hwnd) && !IsIconic(g_hwnd)) return;
    toastIdx = histIdx; toastTitle = title; toastT0 = now_s();
    POINT p; GetCursorPos(&p);
    MONITORINFO mi = {sizeof mi}; GetMonitorInfoW(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST), &mi);
    SetWindowPos(toastWnd, HWND_TOPMOST, mi.rcWork.right - TOAST_W * scale - 16, mi.rcWork.bottom - TOAST_H * scale - 16, TOAST_W * scale, TOAST_H * scale, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetTimer(toastWnd, TIMER_TOAST, 30, NULL);
    InvalidateRect(toastWnd, NULL, FALSE);
}
static void toast_paint(HDC dc) {
    double t = (now_s() - toastT0) / 3.5;
    EnterCriticalSection(&histCs);
    toast_draw(toastPx, TOAST_W, TOAST_H, t, toastIdx >= 0 && toastIdx < A.nhist ? &A.hist[toastIdx] : lastCopy.thumbOk ? &lastCopy : NULL, toastTitle ? toastTitle : L"");
    LeaveCriticalSection(&histCs);
    if (scale == 1) BitBlt(dc, 0, 0, TOAST_W, TOAST_H, toastDc, 0, 0, SRCCOPY);
    else StretchBlt(dc, 0, 0, TOAST_W * scale, TOAST_H * scale, toastDc, 0, 0, TOAST_W, TOAST_H, SRCCOPY);
}
static LRESULT CALLBACK toast_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); toast_paint(dc); EndPaint(h, &ps); return 0; }
    case WM_TIMER: {
        if (now_s() - toastT0 > 3.5) { KillTimer(h, TIMER_TOAST); ShowWindow(h, SW_HIDE); return 0; }
        HDC dc = GetDC(h); toast_paint(dc); ReleaseDC(h, dc); return 0;
    }
    case WM_MOUSEMOVE: toastT0 = now_s() - 0.2; return 0;
    case WM_LBUTTONUP: ShowWindow(h, SW_HIDE); KillTimer(h, TIMER_TOAST); if (toastIdx >= 0 && toastIdx < A.nhist) plat_open_file(A.hist[toastIdx].path); else show_main(); return 0;
    case WM_RBUTTONUP: ShowWindow(h, SW_HIDE); KillTimer(h, TIMER_TOAST); return 0;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    }
    return DefWindowProcW(h, m, w, l);
}

static void shot_finished(const uint32_t *px, int w, int h, int stride, int act) {
    lcd_set_thumb(px, w, h, stride);
    A.lastOk = 1; A.lastW = w; A.lastH = h; A.lastT = now_s(); A.lastAct = act;
}

static void output(const uint32_t *px, int w, int h, int stride, int doCopy, int doSave, const wchar_t *path) {
    int copied = 0;
    if (doCopy) { copied = clip_dib(px, w, h, stride); log_add(L"CLIP", L"%dx%d %ls", w, h, copied ? L"copied" : L"clipboard busy"); }
    shot_finished(px, w, h, stride, doSave ? 2 : 1);
    if (doSave) {
        SaveJob *j = calloc(1, sizeof *j);
        j->w = w; j->h = h; j->px = malloc(sizeof(uint32_t) * (size_t)w * h);
        for (int y = 0; y < h; y++) memcpy(j->px + (size_t)y * w, px + (size_t)y * stride, sizeof(uint32_t) * w);
        if (path) wcsncpy(j->path, path, 519); else unique_name(j->path, L"png");
        j->copied = copied;
        CloseHandle(CreateThread(NULL, 0, save_thread, j, 0, NULL));
    } else {
        ui_set_status(copied ? ST_OK : ST_ERR, L"%ls: %dX%d", copied ? T(S_ST_COPIED) : T(S_ST_ERR_SAVE), w, h);
        ui_shot_done(copied);
        if (copied) {
            memset(&lastCopy, 0, sizeof lastCopy); lastCopy.w = w; lastCopy.h = h; lastCopy.kind = K_PNG;
            make_thumb(px, w, h, stride, lastCopy.thumb); lastCopy.thumbOk = 1;
            wcscpy(lastCopy.name, T(S_ST_COPIED));
            toast_show(-1, T(S_TOAST_COPIED));
        }
    }
}

static uint32_t *scrPx; static HBITMAP scrBmp; static HDC scrDc;
static int vx, vy, vw, vh;
static int capture_screen(void) {
    vx = GetSystemMetrics(SM_XVIRTUALSCREEN); vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    vw = GetSystemMetrics(SM_CXVIRTUALSCREEN); vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (scrBmp) { DeleteObject(scrBmp); DeleteDC(scrDc); scrBmp = NULL; }
    BITMAPINFO bi = {{sizeof(BITMAPINFOHEADER), vw, -vh, 1, 32, BI_RGB}};
    scrDc = CreateCompatibleDC(NULL);
    scrBmp = CreateDIBSection(scrDc, &bi, DIB_RGB_COLORS, (void **)&scrPx, NULL, 0);
    if (!scrBmp) return 0;
    SelectObject(scrDc, scrBmp);
    HDC sdc = GetDC(NULL);
    int ok = BitBlt(scrDc, 0, 0, vw, vh, sdc, vx, vy, SRCCOPY | CAPTUREBLT);
    ReleaseDC(NULL, sdc);
    GdiFlush();
    log_add(L"CAP", L"Screen %dx%d at %d,%d%ls", vw, vh, vx, vy, ok ? L"" : L" (BitBlt failed)");
    return ok;
}

static Rc capWins[512]; static int nCapWins;
static Rc capMons[16]; static int nCapMons;
static HWND ovl;
static BOOL CALLBACK enum_win(HWND h, LPARAM l) {
    (void)l;
    if (nCapWins >= 512 || !IsWindowVisible(h) || IsIconic(h) || h == g_hwnd || h == ovl || h == toastWnd) return TRUE;
    int cloaked = 0; DwmGetWindowAttribute(h, 14, &cloaked, sizeof cloaked);
    if (cloaked) return TRUE;
    wchar_t cls[64]; GetClassNameW(h, cls, 64);
    if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW")) return TRUE;
    RECT r;
    if (FAILED(DwmGetWindowAttribute(h, 9, &r, sizeof r))) GetWindowRect(h, &r);
    if (r.right - r.left < 8 || r.bottom - r.top < 8) return TRUE;
    LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
    if ((ex & WS_EX_TRANSPARENT) && (ex & WS_EX_LAYERED)) return TRUE;
    Rc c = {r.left - vx, r.top - vy, r.right - r.left, r.bottom - r.top};
    if (c.x < 0) { c.w += c.x; c.x = 0; } if (c.y < 0) { c.h += c.y; c.y = 0; }
    if (c.x + c.w > vw) c.w = vw - c.x; if (c.y + c.h > vh) c.h = vh - c.y;
    if (c.w > 4 && c.h > 4) capWins[nCapWins++] = c;
    return TRUE;
}
static BOOL CALLBACK enum_mon(HMONITOR m, HDC d, LPRECT r, LPARAM l) {
    (void)m; (void)d; (void)l;
    if (nCapMons < 16) capMons[nCapMons++] = (Rc){r->left - vx, r->top - vy, r->right - r->left, r->bottom - r->top};
    return TRUE;
}

static int ovlMode;
static uint32_t *ovlPx; static HBITMAP ovlBmp; static HDC ovlDc;
static void overlay_render(HDC dc) {
    Img v = {ovlPx, vw, vh};
    ed_frame(&v, now_s());
    BitBlt(dc, 0, 0, vw, vh, ovlDc, 0, 0, SRCCOPY);
}
static void overlay_paint(void) { if (ovl) InvalidateRect(ovl, NULL, FALSE); }
static void overlay_close(void) {
    if (!ovl) return;
    KillTimer(ovl, TIMER_OVL);
    DestroyWindow(ovl); ovl = NULL;
    ed_end();
    if (ovlBmp) { DeleteObject(ovlBmp); DeleteDC(ovlDc); ovlBmp = NULL; }
}
static void restore_main(void) { if (wasVisible) { ShowWindow(g_hwnd, SW_SHOWNOACTIVATE); wasVisible = 0; } }

static void pin_create(const uint32_t *px, int w, int h, int stride, int x, int y);
static void rec_start(int x, int y, int w, int h);

static void overlay_result(void) {
    int st = ed_state();
    if (st == ED_RUN) return;
    Rc r; ed_selection(&r);
    Img *im = ed_image();
    const uint32_t *base = im->px + (size_t)r.y * im->w + r.x;
    int stride = im->w;
    ShowWindow(ovl, SW_HIDE);
    switch (st) {
    case ED_CANCEL: log_add(L"CAP", L"Cancelled"); ui_set_status(ST_WARN, L"%ls", T(S_ST_CANCEL)); break;
    case ED_DONE: plat_beep(3); output(base, r.w, r.h, stride, A.copyAfter, A.saveAfter, NULL); break;
    case ED_COPY: plat_beep(3); output(base, r.w, r.h, stride, 1, 0, NULL); break;
    case ED_SAVE: plat_beep(3); output(base, r.w, r.h, stride, 0, 1, NULL); break;
    case ED_SAVEAS: {
        wchar_t fn[520]; unique_name(fn, L"png");
        wchar_t *b = wcsrchr(fn, L'\\'); wchar_t name[260]; wcscpy(name, b ? b + 1 : fn);
        OPENFILENAMEW of = {sizeof of};
        of.hwndOwner = NULL; of.lpstrFilter = L"PNG\0*.png\0"; of.lpstrFile = name; of.nMaxFile = 260; of.lpstrDefExt = L"png";
        of.lpstrInitialDir = A.saveDir; of.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
        if (GetSaveFileNameW(&of)) output(base, r.w, r.h, stride, 0, 1, name);
        else ui_set_status(ST_WARN, L"%ls", T(S_ST_CANCEL));
        break;
    }
    case ED_PIN: pin_create(base, r.w, r.h, stride, r.x + vx, r.y + vy); log_add(L"PIN", L"%dx%d", r.w, r.h); break;
    case ED_REC: rec_start(r.x + vx, r.y + vy, r.w, r.h); break;
    }
    overlay_close();
    if (st != ED_REC) restore_main();
}

static LRESULT CALLBACK ovl_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_MOUSEMOVE: ed_mouse_move(GET_X_LPARAM(l), GET_Y_LPARAM(l)); overlay_paint(); return 0;
    case WM_LBUTTONDOWN: SetCapture(h); ed_mouse_down(GET_X_LPARAM(l), GET_Y_LPARAM(l), 0); overlay_paint(); overlay_result(); return 0;
    case WM_LBUTTONUP: ReleaseCapture(); ed_mouse_up(GET_X_LPARAM(l), GET_Y_LPARAM(l)); overlay_paint(); overlay_result(); return 0;
    case WM_LBUTTONDBLCLK: ed_dblclick(GET_X_LPARAM(l), GET_Y_LPARAM(l)); overlay_result(); return 0;
    case WM_RBUTTONDOWN: ed_mouse_down(GET_X_LPARAM(l), GET_Y_LPARAM(l), 1); overlay_paint(); overlay_result(); return 0;
    case WM_MOUSEWHEEL: ed_wheel(GET_WHEEL_DELTA_WPARAM(w)); overlay_paint(); return 0;
    case WM_KEYDOWN: case WM_SYSKEYDOWN: {
        ed_key((int)w, GetKeyState(VK_CONTROL) < 0, GetKeyState(VK_SHIFT) < 0);
        uint32_t c;
        if (ed_take_color(&c)) { wchar_t s[16]; swprintf(s, 16, L"#%06X", c); clip_text(s); log_add(L"CLIP", L"Color %ls", s); }
        overlay_paint(); overlay_result(); return 0;
    }
    case WM_CHAR: ed_char((unsigned)w); overlay_paint(); return 0;
    case WM_SETCURSOR: {
        static const LPCWSTR cur[] = {IDC_CROSS, IDC_ARROW, IDC_SIZEALL, IDC_SIZENWSE, IDC_SIZENESW, IDC_SIZEWE, IDC_SIZENS, IDC_IBEAM, IDC_HAND};
        SetCursor(LoadCursor(NULL, cur[ed_cursor()])); return TRUE;
    }
    case WM_TIMER: overlay_paint(); return 0;
    case WM_PAINT: { PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); if (ovl == h) overlay_render(dc); EndPaint(h, &ps); return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_CLOSE: return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static void do_capture(int mode) {
    if (!capture_screen()) { ui_set_status(ST_ERR, L"%ls", T(S_LCD_ERR)); restore_main(); return; }
    if (mode == CAP_FULL) {
        POINT p; GetCursorPos(&p);
        MONITORINFO mi = {sizeof mi}; GetMonitorInfoW(MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST), &mi);
        RECT r = mi.rcMonitor;
        plat_beep(3);
        output(scrPx + (size_t)(r.top - vy) * vw + (r.left - vx), r.right - r.left, r.bottom - r.top, vw, A.copyAfter, A.saveAfter, NULL);
        restore_main();
        return;
    }
    nCapWins = 0; nCapMons = 0;
    EnumWindows(enum_win, 0);
    EnumDisplayMonitors(NULL, NULL, enum_mon, 0);
    BITMAPINFO bi = {{sizeof(BITMAPINFOHEADER), vw, -vh, 1, 32, BI_RGB}};
    ovlDc = CreateCompatibleDC(NULL);
    ovlBmp = CreateDIBSection(ovlDc, &bi, DIB_RGB_COLORS, (void **)&ovlPx, NULL, 0);
    SelectObject(ovlDc, ovlBmp);
    typedef UINT (WINAPI *GDFS)(void);
    GDFS gdfs = (GDFS)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForSystem");
    int us = gdfs ? (int)((gdfs() + 48) / 96) : 1;
    Img s = {scrPx, vw, vh};
    ed_begin(&s, capWins, nCapWins, capMons, nCapMons, mode == CAP_GIF, us);
    ovlMode = mode;
    ovl = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"PixshotOverlay", L"PixShot", WS_POPUP, vx, vy, vw, vh, NULL, NULL, hinst, NULL);
    POINT p; GetCursorPos(&p); ed_mouse_move(p.x - vx, p.y - vy);
    { HDC dc = GetDC(ovl); Img v = {ovlPx, vw, vh}; ed_frame(&v, now_s()); ReleaseDC(ovl, dc); }
    ShowWindow(ovl, SW_SHOW);
    UpdateWindow(ovl);
    SetForegroundWindow(ovl);
    SetFocus(ovl);
    SetTimer(ovl, TIMER_OVL, 33, NULL);
    log_add(L"CAP", L"%ls: %d windows, %d monitors", mode == CAP_GIF ? L"GIF area" : L"Region", nCapWins, nCapMons);
}

void plat_capture(int mode) {
    if (ovl || A.rec != REC_OFF) return;
    if (mode == CAP_GIF && A.rec == REC_ON) { plat_stop_record(); return; }
    wasVisible = IsWindowVisible(g_hwnd) && !IsIconic(g_hwnd);
    if (toastWnd) ShowWindow(toastWnd, SW_HIDE);
    pendingMode = mode;
    if (A.delay > 0) {
        A.cdEnd = now_s() + A.delay; A.cdMode = mode;
        SetTimer(g_hwnd, TIMER_CAP, (UINT)(A.delay * 1000), NULL);
        log_add(L"CAP", L"Delay %d s", A.delay);
        return;
    }
    if (wasVisible) { ShowWindow(g_hwnd, SW_HIDE); SetTimer(g_hwnd, TIMER_CAP, 180, NULL); }
    else { pendingMode = -1; do_capture(mode); }
}

typedef struct Pin { HWND h; HBITMAP bmp; HDC dc; uint32_t *px; int w, h0; double zoom; } Pin;
static void pin_resize(Pin *p, double z, int ax, int ay) {
    RECT r; GetWindowRect(p->h, &r);
    int ow = r.right - r.left, oh = r.bottom - r.top;
    if (z < 0.1) z = 0.1; if (z > 4) z = 4;
    int nw = (int)(p->w * z) + 4, nh = (int)(p->h0 * z) + 4;
    int nx = ax - (int)((double)(ax - r.left) * nw / ow), ny = ay - (int)((double)(ay - r.top) * nh / oh);
    p->zoom = z;
    SetWindowPos(p->h, NULL, nx, ny, nw, nh, SWP_NOZORDER | SWP_NOACTIVATE);
    InvalidateRect(p->h, NULL, FALSE);
}
static LRESULT CALLBACK pin_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    Pin *p = (Pin *)GetWindowLongPtrW(h, GWLP_USERDATA);
    switch (m) {
    case WM_NCHITTEST: return HTCAPTION;
    case WM_NCLBUTTONDBLCLK: DestroyWindow(h); return 0;
    case WM_NCRBUTTONUP: {
        HMENU mn = CreatePopupMenu();
        AppendMenuW(mn, MF_STRING, 1, T(S_ACT_COPY));
        AppendMenuW(mn, MF_STRING, 2, T(S_ACT_SAVE));
        AppendMenuW(mn, MF_STRING, 4, L"100%");
        AppendMenuW(mn, MF_SEPARATOR, 0, NULL);
        AppendMenuW(mn, MF_STRING, 3, T(S_ACT_CLOSE));
        SetForegroundWindow(h);
        int c = TrackPopupMenu(mn, TPM_RETURNCMD | TPM_RIGHTBUTTON, GET_X_LPARAM(l), GET_Y_LPARAM(l), 0, h, NULL);
        DestroyMenu(mn);
        if (c == 1) { if (clip_dib(p->px, p->w, p->h0, p->w)) ui_set_status(ST_OK, L"%ls", T(S_ST_COPIED)); }
        else if (c == 2) output(p->px, p->w, p->h0, p->w, 0, 1, NULL);
        else if (c == 3) DestroyWindow(h);
        else if (c == 4) { RECT r; GetWindowRect(h, &r); pin_resize(p, 1.0, r.left, r.top); }
        return 0;
    }
    case WM_MOUSEWHEEL: { int d = GET_WHEEL_DELTA_WPARAM(w); pin_resize(p, p->zoom * (d > 0 ? 1.12 : 1 / 1.12), GET_X_LPARAM(l), GET_Y_LPARAM(l)); return 0; }
    case WM_KEYDOWN:
        if (w == VK_ESCAPE) DestroyWindow(h);
        else if (w == 'C' && GetKeyState(VK_CONTROL) < 0) clip_dib(p->px, p->w, p->h0, p->w);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        RECT r; GetClientRect(h, &r);
        HBRUSH br = CreateSolidBrush(RGB(0xFF, 0x8A, 0x1E));
        FrameRect(dc, &r, br); InflateRect(&r, -1, -1); FrameRect(dc, &r, br); DeleteObject(br);
        SetStretchBltMode(dc, p->zoom < 1 ? HALFTONE : COLORONCOLOR); SetBrushOrgEx(dc, 0, 0, NULL);
        StretchBlt(dc, 2, 2, r.right - r.left - 2, r.bottom - r.top - 2, p->dc, 0, 0, p->w, p->h0, SRCCOPY);
        EndPaint(h, &ps); return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_DESTROY: if (p) { DeleteObject(p->bmp); DeleteDC(p->dc); free(p); SetWindowLongPtrW(h, GWLP_USERDATA, 0); } return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
static void pin_create(const uint32_t *px, int w, int h, int stride, int x, int y) {
    Pin *p = calloc(1, sizeof *p);
    p->w = w; p->h0 = h; p->zoom = 1;
    BITMAPINFO bi = {{sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB}};
    p->dc = CreateCompatibleDC(NULL);
    p->bmp = CreateDIBSection(p->dc, &bi, DIB_RGB_COLORS, (void **)&p->px, NULL, 0);
    SelectObject(p->dc, p->bmp);
    for (int j = 0; j < h; j++) memcpy(p->px + (size_t)j * w, px + (size_t)j * stride, sizeof(uint32_t) * w);
    p->h = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"PixshotPin", L"PixShot pin", WS_POPUP, x - 2, y - 2, w + 4, h + 4, NULL, NULL, hinst, NULL);
    SetWindowLongPtrW(p->h, GWLP_USERDATA, (LONG_PTR)p);
    ShowWindow(p->h, SW_SHOW);
    SetForegroundWindow(p->h);
}

typedef struct { uint32_t *px; double t; } Frame;
#define QMAX 600
static Frame q[QMAX]; static volatile LONG qHead, qTail;
static CRITICAL_SECTION qCs; static HANDLE qEv;
static volatile int recStop;
static int rx, ry, rw, rh;
static HWND recBar, recBorder[4];
static HANDLE capTh, encTh;
static wchar_t gifPath[520];
static uint32_t *recBarPx; static HBITMAP recBarBmp; static HDC recBarDc; static int recBarW, recBarH = 36, recHover;
static double recT0abs;

static DWORD WINAPI rec_capture(void *arg) {
    (void)arg;
    timeBeginPeriod(1);
    BITMAPINFO bi = {{sizeof(BITMAPINFOHEADER), rw, -rh, 1, 32, BI_RGB}};
    HDC mdc = CreateCompatibleDC(NULL); uint32_t *bp;
    HBITMAP bmp = CreateDIBSection(mdc, &bi, DIB_RGB_COLORS, (void **)&bp, NULL, 0);
    SelectObject(mdc, bmp);
    double next = now_s(), period = 1.0 / 15;
    while (!recStop) {
        double t = now_s();
        if (t - recT0abs > 120) { PostMessageW(g_hwnd, WM_COMMAND, 9001, 0); break; }
        HDC sdc = GetDC(NULL);
        BitBlt(mdc, 0, 0, rw, rh, sdc, rx, ry, SRCCOPY | CAPTUREBLT);
        ReleaseDC(NULL, sdc);
        if (A.cursor) {
            CURSORINFO ci = {sizeof ci};
            if (GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING)) {
                ICONINFO ii;
                if (GetIconInfo(ci.hCursor, &ii)) {
                    DrawIconEx(mdc, ci.ptScreenPos.x - rx - (int)ii.xHotspot, ci.ptScreenPos.y - ry - (int)ii.yHotspot, ci.hCursor, 0, 0, 0, NULL, DI_NORMAL);
                    if (ii.hbmMask) DeleteObject(ii.hbmMask);
                    if (ii.hbmColor) DeleteObject(ii.hbmColor);
                }
            }
        }
        GdiFlush();
        EnterCriticalSection(&qCs);
        LONG n = qTail - qHead;
        if (n < QMAX && (double)n * rw * rh * 4 < 700.0 * 1024 * 1024) {
            Frame *f = &q[qTail % QMAX];
            f->px = malloc(sizeof(uint32_t) * (size_t)rw * rh);
            if (f->px) { memcpy(f->px, bp, sizeof(uint32_t) * (size_t)rw * rh); f->t = t; qTail++; A.recFrames++; }
        }
        LeaveCriticalSection(&qCs);
        SetEvent(qEv);
        next += period;
        double sl = next - now_s();
        if (sl < -period) next = now_s();
        else if (sl > 0) Sleep((DWORD)(sl * 1000));
    }
    DeleteObject(bmp); DeleteDC(mdc);
    timeEndPeriod(1);
    return 0;
}
static DWORD WINAPI rec_encode(void *arg) {
    (void)arg;
    Buf out = {0};
    GifEnc *g = gif_begin(rw, rh, &out);
    Frame pend = {0}; int havePend = 0; double carry = 0;
    uint32_t *first = NULL;
    for (;;) {
        Frame f = {0}; int got = 0;
        EnterCriticalSection(&qCs);
        if (qHead < qTail) { f = q[qHead % QMAX]; qHead++; got = 1; }
        int done = recStop && qHead >= qTail && capTh == NULL;
        if (A.rec == REC_ENC) { A.encTotal = A.recFrames; A.encDone = A.recFrames - (qTail - qHead); }
        LeaveCriticalSection(&qCs);
        if (!got) {
            if (done) break;
            WaitForSingleObject(qEv, 100);
            continue;
        }
        if (havePend) {
            double d = (f.t - pend.t) * 100 + carry;
            int cs = (int)lround(d); if (cs < 2) cs = 2;
            carry = d - cs;
            gif_frame(g, pend.px, rw, cs);
            if (!first) first = pend.px; else free(pend.px);
        }
        pend = f; havePend = 1;
    }
    if (havePend) { gif_frame(g, pend.px, rw, 7); if (!first) first = pend.px; else free(pend.px); }
    gif_end(g);
    int ok = write_file(gifPath, out.p, out.n);
    uint64_t n = out.n;
    free(out.p);
    if (ok) {
        log_add(L"GIF", L"%ls (%dx%d, %d frames, %llu bytes)", gifPath, rw, rh, A.recFrames, (unsigned long long)n);
        hist_add(gifPath, rw, rh, K_GIF, n, first, rw);
        if (first) lcd_set_thumb(first, rw, rh, rw);
    } else log_add(L"ERR", L"Could not write %ls", gifPath);
    free(first);
    PostMessageW(g_hwnd, WM_GIFDONE, ok, 0);
    return 0;
}

static void recbar_paint(void) {
    if (!recBar) return;
    recbar_draw(recBarPx, recBarW, recBarH, now_s() - recT0abs, recHover);
    HDC dc = GetDC(recBar);
    if (scale == 1) BitBlt(dc, 0, 0, recBarW, recBarH, recBarDc, 0, 0, SRCCOPY);
    else StretchBlt(dc, 0, 0, recBarW * scale, recBarH * scale, recBarDc, 0, 0, recBarW, recBarH, SRCCOPY);
    ReleaseDC(recBar, dc);
}
static LRESULT CALLBACK recbar_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_NCHITTEST: {
        POINT p = {GET_X_LPARAM(l), GET_Y_LPARAM(l)}; ScreenToClient(h, &p);
        int bw = g_textw(T(S_REC_STOP), 2) + 34;
        return p.x / scale >= recBarW - bw - 6 ? HTCLIENT : HTCAPTION;
    }
    case WM_MOUSEMOVE: { TRACKMOUSEEVENT te = {sizeof te, TME_LEAVE, h, 0}; TrackMouseEvent(&te); recHover = 1; return 0; }
    case WM_MOUSELEAVE: recHover = 0; return 0;
    case WM_LBUTTONUP: plat_stop_record(); return 0;
    case WM_SETCURSOR: SetCursor(LoadCursor(NULL, LOWORD(l) == HTCLIENT ? IDC_HAND : IDC_SIZEALL)); return TRUE;
    case WM_TIMER: recbar_paint(); return 0;
    case WM_PAINT: { PAINTSTRUCT ps; BeginPaint(h, &ps); EndPaint(h, &ps); recbar_paint(); return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    }
    return DefWindowProcW(h, m, w, l);
}
static LRESULT CALLBACK border_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_PAINT) {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        RECT r; GetClientRect(h, &r);
        HBRUSH b = CreateSolidBrush(RGB(0xFF, 0x4B, 0x3A)); FillRect(dc, &r, b); DeleteObject(b);
        EndPaint(h, &ps); return 0;
    }
    if (m == WM_NCHITTEST) return HTTRANSPARENT;
    return DefWindowProcW(h, m, w, l);
}
static void exclude_capture(HWND h) {
    typedef BOOL (WINAPI *SWDA)(HWND, DWORD);
    SWDA f = (SWDA)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowDisplayAffinity");
    if (f) f(h, 0x11);
}
static void rec_start(int x, int y, int w, int h) {
    if (w < 16) w = 16; if (h < 16) h = 16;
    if (x + w > vx + vw) w = vx + vw - x; if (y + h > vy + vh) h = vy + vh - y;
    rx = x; ry = y; rw = w; rh = h;
    A.recW = w; A.recH = h; A.recFrames = 0; A.encDone = A.encTotal = 0;
    unique_name(gifPath, L"gif");
    recStop = 0; qHead = qTail = 0;
    recT0abs = now_s(); A.recT0 = recT0abs;
    A.rec = REC_ON;
    int b = 2 * scale;
    RECT rs[4] = {{x - b, y - b, x + w + b, y}, {x - b, y + h, x + w + b, y + h + b}, {x - b, y, x, y + h}, {x + w, y, x + w + b, y + h}};
    for (int i = 0; i < 4; i++) {
        recBorder[i] = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_LAYERED | WS_EX_TRANSPARENT, L"PixshotBorder", L"", WS_POPUP,
                                       rs[i].left, rs[i].top, rs[i].right - rs[i].left, rs[i].bottom - rs[i].top, NULL, NULL, hinst, NULL);
        SetLayeredWindowAttributes(recBorder[i], 0, 230, LWA_ALPHA);
        exclude_capture(recBorder[i]);
        ShowWindow(recBorder[i], SW_SHOWNOACTIVATE);
    }
    recBarW = recbar_width();
    if (!recBarBmp) {
        BITMAPINFO bi = {{sizeof(BITMAPINFOHEADER), 600, -recBarH, 1, 32, BI_RGB}};
        recBarDc = CreateCompatibleDC(NULL);
        recBarBmp = CreateDIBSection(recBarDc, &bi, DIB_RGB_COLORS, (void **)&recBarPx, NULL, 0);
        SelectObject(recBarDc, recBarBmp);
    }
    if (recBarW > 600) recBarW = 600;
    int bx = x + w - recBarW * scale, by = y + h + 8 * scale;
    MONITORINFO mi = {sizeof mi}; POINT c = {x + w / 2, y + h / 2}; GetMonitorInfoW(MonitorFromPoint(c, MONITOR_DEFAULTTONEAREST), &mi);
    if (by + recBarH * scale > mi.rcWork.bottom) by = y - recBarH * scale - 8 * scale;
    if (by < mi.rcWork.top) by = y + 8 * scale;
    if (bx < mi.rcWork.left) bx = mi.rcWork.left + 8;
    recBar = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"PixshotRecBar", L"PixShot REC", WS_POPUP,
                             bx, by, recBarW * scale, recBarH * scale, NULL, NULL, hinst, NULL);
    exclude_capture(recBar);
    ShowWindow(recBar, SW_SHOWNOACTIVATE);
    SetTimer(recBar, TIMER_REC, 100, NULL);
    capTh = CreateThread(NULL, 0, rec_capture, NULL, 0, NULL);
    encTh = CreateThread(NULL, 0, rec_encode, NULL, 0, NULL);
    SetThreadPriority(capTh, THREAD_PRIORITY_ABOVE_NORMAL);
    ui_set_status(ST_WARN, L"%ls · %dX%d · %ls: %ls", T(S_ST_REC), w, h, T(S_REC_STOP), hotkey_name(A.hotkey, CAP_GIF));
    log_add(L"GIF", L"Recording %dx%d at %d,%d", w, h, x, y);
    plat_beep(1);
}
void plat_stop_record(void) {
    if (A.rec != REC_ON) return;
    recStop = 1;
    WaitForSingleObject(capTh, 3000); CloseHandle(capTh);
    EnterCriticalSection(&qCs); capTh = NULL; LeaveCriticalSection(&qCs);
    SetEvent(qEv);
    A.rec = REC_ENC;
    A.encTotal = A.recFrames;
    for (int i = 0; i < 4; i++) { DestroyWindow(recBorder[i]); recBorder[i] = NULL; }
    if (recBar) { DestroyWindow(recBar); recBar = NULL; }
    ui_set_status(ST_WARN, L"%ls", T(S_ST_ENC));
    log_add(L"GIF", L"Stopped: %d frames, %.1f s", A.recFrames, now_s() - recT0abs);
    restore_main();
}

static int wic_load_f(IWICImagingFactory *wic, const wchar_t *path, uint32_t **px, int *w, int *h) {
    if (!wic) return 0;
    IWICBitmapDecoder *dec = NULL; IWICBitmapFrameDecode *fr = NULL; IWICFormatConverter *cv = NULL;
    int ok = 0;
    if (SUCCEEDED(IWICImagingFactory_CreateDecoderFromFilename(wic, path, NULL, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) &&
        SUCCEEDED(IWICBitmapDecoder_GetFrame(dec, 0, &fr)) &&
        SUCCEEDED(IWICImagingFactory_CreateFormatConverter(wic, &cv)) &&
        SUCCEEDED(IWICFormatConverter_Initialize(cv, (IWICBitmapSource *)fr, &GUID_WICPixelFormat32bppBGR, WICBitmapDitherTypeNone, NULL, 0, WICBitmapPaletteTypeCustom))) {
        UINT uw, uh; IWICFormatConverter_GetSize(cv, &uw, &uh);
        *px = malloc(sizeof(uint32_t) * (size_t)uw * uh);
        if (*px && SUCCEEDED(IWICFormatConverter_CopyPixels(cv, NULL, uw * 4, uw * uh * 4, (BYTE *)*px))) { *w = (int)uw; *h = (int)uh; ok = 1; }
        else { free(*px); *px = NULL; }
    }
    if (cv) IWICFormatConverter_Release(cv);
    if (fr) IWICBitmapFrameDecode_Release(fr);
    if (dec) IWICBitmapDecoder_Release(dec);
    return ok;
}
static IWICImagingFactory *wicMain;
static int wic_load(const wchar_t *path, uint32_t **px, int *w, int *h) {
    if (!wicMain && FAILED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&wicMain))) return 0;
    return wic_load_f(wicMain, path, px, w, h);
}
void plat_copy_shot(int i) {
    uint32_t *px; int w, h;
    if (i < 0 || i >= A.nhist) return;
    if (wic_load(A.hist[i].path, &px, &w, &h)) {
        int ok = clip_dib(px, w, h, w); free(px);
        ui_set_status(ok ? ST_OK : ST_ERR, L"%ls: %ls", ok ? T(S_ST_COPIED) : T(S_ST_ERR_SAVE), A.hist[i].name);
    }
}
static DWORD WINAPI scan_thread(void *arg) {
    (void)arg;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    IWICImagingFactory *wic = NULL;
    CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&wic);
    wchar_t pat[600]; swprintf(pat, 600, L"%ls\\PixShot_*", A.saveDir);
    WIN32_FIND_DATAW fd; HANDLE f = FindFirstFileW(pat, &fd);
    static wchar_t names[256][128]; static uint64_t sizes[256]; int n = 0;
    if (f != INVALID_HANDLE_VALUE) {
        do {
            const wchar_t *e = wcsrchr(fd.cFileName, L'.');
            if (!e || (_wcsicmp(e, L".png") && _wcsicmp(e, L".gif"))) continue;
            if (n < 256) { wcsncpy(names[n], fd.cFileName, 127); sizes[n] = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow; n++; }
        } while (FindNextFileW(f, &fd));
        FindClose(f);
    }
    for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) if (wcscmp(names[j], names[i]) > 0) {
        wchar_t t[128]; wcscpy(t, names[i]); wcscpy(names[i], names[j]); wcscpy(names[j], t);
        uint64_t s = sizes[i]; sizes[i] = sizes[j]; sizes[j] = s;
    }
    if (n > MAX_HIST) n = MAX_HIST;
    for (int i = n - 1; i >= 0; i--) {
        wchar_t p[600]; swprintf(p, 600, L"%ls\\%ls", A.saveDir, names[i]);
        const wchar_t *e = wcsrchr(names[i], L'.');
        uint32_t *px = NULL; int w = 0, h = 0;
        wic_load_f(wic, p, &px, &w, &h);
        EnterCriticalSection(&histCs);
        int dup = 0; for (int k = 0; k < A.nhist; k++) if (!_wcsicmp(A.hist[k].path, p)) dup = 1;
        LeaveCriticalSection(&histCs);
        if (!dup) hist_add(p, w, h, !_wcsicmp(e, L".gif") ? K_GIF : K_PNG, sizes[i], px, w);
        free(px);
    }
    if (wic) IWICImagingFactory_Release(wic);
    CoUninitialize();
    log_add(L"APP", L"History: %d files in %ls", n, A.saveDir);
    return 0;
}

static void tray_add(void) {
    memset(&nid, 0, sizeof nid);
    nid.cbSize = sizeof nid; nid.hWnd = g_hwnd; nid.uID = 1;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP; nid.uCallbackMessage = WM_TRAY;
    nid.hIcon = LoadIconW(hinst, MAKEINTRESOURCEW(1));
    swprintf(nid.szTip, 128, L"PixShot · %ls", hotkey_name(A.hotkey, CAP_REGION));
    Shell_NotifyIconW(NIM_ADD, &nid);
}
static void tray_menu(void) {
    HMENU m = CreatePopupMenu();
    wchar_t s[128];
    swprintf(s, 128, L"%ls\t%ls", T(S_TRAY_SHOT), hotkey_name(A.hotkey, CAP_REGION)); AppendMenuW(m, MF_STRING, 1, s);
    swprintf(s, 128, L"%ls\t%ls", T(S_TRAY_FULL), hotkey_name(A.hotkey, CAP_FULL)); AppendMenuW(m, MF_STRING, 2, s);
    swprintf(s, 128, L"%ls\t%ls", A.rec == REC_ON ? T(S_STOP_REC) : T(S_TRAY_GIF), hotkey_name(A.hotkey, CAP_GIF)); AppendMenuW(m, MF_STRING, 3, s);
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, 4, T(S_TRAY_OPEN));
    AppendMenuW(m, MF_STRING, 6, T(S_OPEN_FOLDER));
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, 5, T(S_TRAY_EXIT));
    SetMenuDefaultItem(m, 4, FALSE);
    POINT p; GetCursorPos(&p);
    SetForegroundWindow(g_hwnd);
    int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, g_hwnd, NULL);
    DestroyMenu(m);
    if (c == 1) plat_capture(CAP_REGION);
    else if (c == 2) plat_capture(CAP_FULL);
    else if (c == 3) { if (A.rec == REC_ON) plat_stop_record(); else plat_capture(CAP_GIF); }
    else if (c == 4) show_main();
    else if (c == 6) plat_open_dir(A.saveDir);
    else if (c == 5) { A.toTray = 0; plat_close(); A.toTray = geti(L"tray", 1); }
}

static void resize_to(int h) {
    if (h == curH) return;
    curH = h;
    SetWindowPos(g_hwnd, NULL, 0, 0, WIN_W * scale, h * scale, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}
static void frame(void) {
    double t = now_s(), dt = t - lastT;
    if (dt > 0.1) dt = 0.1;
    if (dt <= 0) dt = 1.0 / 60;
    lastT = t;
    int want = WIN_H0 + (int)lround(LOGS_H * ui_logs_anim());
    if (abs(want - curH) <= 1) want = ui_logs_open() ? WIN_H0 + LOGS_H : WIN_H0;
    resize_to(want);
    g_init(fbpx, WIN_W, WIN_H0 + LOGS_H);
    EnterCriticalSection(&histCs);
    ui_frame(t, dt, curH);
    LeaveCriticalSection(&histCs);
    HDC dc = GetDC(g_hwnd);
    if (scale == 1) BitBlt(dc, 0, 0, WIN_W, curH, fbdc, 0, 0, SRCCOPY);
    else { SetStretchBltMode(dc, COLORONCOLOR); StretchBlt(dc, 0, 0, WIN_W * scale, curH * scale, fbdc, 0, 0, WIN_W, curH, SRCCOPY); }
    ReleaseDC(g_hwnd, dc);
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_NCHITTEST: {
        POINT p; p.x = GET_X_LPARAM(l); p.y = GET_Y_LPARAM(l);
        ScreenToClient(h, &p);
        EnterCriticalSection(&histCs); int id = ui_hit(p.x / scale, p.y / scale); LeaveCriticalSection(&histCs);
        return id ? HTCLIENT : HTCAPTION;
    }
    case WM_NCMOUSEMOVE: ui_mouse_move(-100, -100); return DefWindowProcW(h, m, w, l);
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) { SetCursor(LoadCursor(NULL, IDC_HAND)); return TRUE; }
        SetCursor(LoadCursor(NULL, IDC_ARROW)); return TRUE;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT te = {sizeof te, TME_LEAVE, h, 0}; TrackMouseEvent(&te);
        ui_mouse_move(GET_X_LPARAM(l) / scale, GET_Y_LPARAM(l) / scale); return 0;
    }
    case WM_MOUSELEAVE: ui_mouse_move(-100, -100); return 0;
    case WM_LBUTTONDOWN: SetCapture(h); ui_mouse_down(GET_X_LPARAM(l) / scale, GET_Y_LPARAM(l) / scale); return 0;
    case WM_LBUTTONUP: ReleaseCapture(); ui_mouse_up(GET_X_LPARAM(l) / scale, GET_Y_LPARAM(l) / scale); return 0;
    case WM_MOUSEWHEEL: {
        POINT p; p.x = GET_X_LPARAM(l); p.y = GET_Y_LPARAM(l); ScreenToClient(h, &p);
        ui_mouse_move(p.x / scale, p.y / scale);
        ui_wheel(GET_WHEEL_DELTA_WPARAM(w)); return 0;
    }
    case WM_KEYDOWN: case WM_SYSKEYDOWN:
        if (A.hkRec) { hk_capture((UINT)w); return 0; }
        if (m == WM_SYSKEYDOWN) return DefWindowProcW(h, m, w, l);
        ui_key((int)w); return 0;
    case WM_SYSCHAR: if (A.hkRec) return 0; return DefWindowProcW(h, m, w, l);
    case WM_KILLFOCUS: if (A.hkRec) plat_hk_record(0); return DefWindowProcW(h, m, w, l);
    case WM_HOTKEY: {
        int mode = (int)w - 100;
        if (mode == CAP_GIF && A.rec == REC_ON) plat_stop_record();
        else if (mode >= 0 && mode < 3) plat_capture(mode);
        return 0;
    }
    case WM_TRAY:
        if (LOWORD(l) == WM_LBUTTONUP) { if (A.rec == REC_ON) plat_stop_record(); else plat_capture(CAP_REGION); }
        else if (LOWORD(l) == WM_RBUTTONUP || LOWORD(l) == WM_CONTEXTMENU) tray_menu();
        return 0;
    case WM_SHOWME: show_main(); return 0;
    case WM_COMMAND: if (LOWORD(w) == 9001) plat_stop_record(); return 0;
    case WM_TIMER:
        if (w == TIMER_CAP) {
            KillTimer(h, TIMER_CAP);
            A.cdEnd = 0;
            int md = pendingMode; pendingMode = -1;
            if (md >= 0) {
                if (IsWindowVisible(h) && wasVisible) { ShowWindow(h, SW_HIDE); pendingMode = md; SetTimer(h, TIMER_CAP, 180, NULL); return 0; }
                do_capture(md);
            }
            return 0;
        }
        if (IsWindowVisible(h) && !IsIconic(h)) frame();
        return 0;
    case WM_SAVED: {
        SaveJob *j = (SaveJob *)l;
        int ok = (int)w;
        if (ok) {
            WIN32_FILE_ATTRIBUTE_DATA fa; uint64_t n = 0;
            if (GetFileAttributesExW(j->path, GetFileExInfoStandard, &fa)) n = ((uint64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
            hist_add(j->path, j->w, j->h, K_PNG, n, j->px, j->w);
            const wchar_t *b = wcsrchr(j->path, L'\\');
            ui_set_status(ST_OK, L"%ls: %ls", j->copied ? T(S_ST_SAVED_COPIED) : T(S_ST_SAVED), b ? b + 1 : j->path);
            ui_shot_done(1);
            toast_show(0, T(S_TOAST_SAVED));
        } else { ui_set_status(ST_ERR, L"%ls: %ls", T(S_ST_ERR_SAVE), j->path); ui_shot_done(0); }
        free(j->px); free(j);
        return 0;
    }
    case WM_GIFDONE:
        WaitForSingleObject(encTh, 5000); CloseHandle(encTh); encTh = NULL;
        A.rec = REC_OFF;
        if (w) {
            A.lastOk = 1; A.lastW = rw; A.lastH = rh; A.lastT = now_s(); A.lastAct = 2;
            if (A.copyAfter) clip_file(gifPath);
            const wchar_t *b = wcsrchr(gifPath, L'\\');
            ui_set_status(ST_OK, L"%ls: %ls", T(S_ST_GIF_SAVED), b ? b + 1 : gifPath);
            ui_shot_done(1);
            toast_show(0, T(S_TOAST_GIF));
        } else { ui_set_status(ST_ERR, L"%ls", T(S_ST_ERR_SAVE)); ui_shot_done(0); }
        return 0;
    case WM_DPICHANGED: {
        int dpi = HIWORD(w); scale = dpi / 96 < 1 ? 1 : dpi / 96;
        RECT *r = (RECT *)l;
        SetWindowPos(h, NULL, r->left, r->top, WIN_W * scale, curH * scale, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_PAINT: { PAINTSTRUCT ps; BeginPaint(h, &ps); EndPaint(h, &ps); frame(); return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_CLOSE: plat_close(); return 0;
    case WM_QUERYENDSESSION: return TRUE;
    case WM_ENDSESSION: if (w) { Shell_NotifyIconW(NIM_DELETE, &nid); } return 0;
    case WM_DESTROY:
        Shell_NotifyIconW(NIM_DELETE, &nid);
        PostQuitMessage(0); return 0;
    default:
        if (m == taskbarCreated) { tray_add(); return 0; }
    }
    return DefWindowProcW(h, m, w, l);
}

static void cprint(const wchar_t *fmt, ...) {
    wchar_t b[1024]; va_list ap; va_start(ap, fmt); int n = vswprintf(b, 1024, fmt, ap); va_end(ap);
    if (n <= 0 || !cout) return;
    char u[4096]; int k = WideCharToMultiByte(CP_UTF8, 0, b, n, u, sizeof u, NULL, NULL);
    DWORD wr; WriteFile(cout, u, k, &wr, NULL);
}
static void cli_attach(void) {
    cliMode = 1;
    cout = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!cout || cout == INVALID_HANDLE_VALUE || GetFileType(cout) == FILE_TYPE_UNKNOWN) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) cout = CreateFileW(L"CONOUT$", GENERIC_WRITE, FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    }
}
static int cli_shot(int argc, wchar_t **argv) {
    cli_attach();
    const wchar_t *out = argc > 2 ? argv[2] : L"pixshot_test.png";
    double t0 = now_s();
    if (!capture_screen()) { cprint(L"capture failed\r\n"); return 2; }
    double t1 = now_s();
    Buf b = {0};
    if (!png_encode(scrPx, vw, vh, vw, &b) || !write_file(out, b.p, b.n)) { cprint(L"save failed\r\n"); return 3; }
    cprint(L"shot %dx%d capture %.0f ms encode %.0f ms bytes %llu\r\n", vw, vh, (t1 - t0) * 1000, (now_s() - t1) * 1000, (unsigned long long)b.n);
    return 0;
}
static int cli_selftest(int argc, wchar_t **argv) {
    cli_attach();
    const wchar_t *dir = argc > 2 ? argv[2] : L".";
    int w = 1920, h = 1080;
    uint32_t *px = malloc(sizeof(uint32_t) * w * h);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) px[y * w + x] = (uint32_t)((x * 7) ^ (y * 3)) * 0x010101u + (uint32_t)(x / 64 % 2) * 0x400000;
    Img im = {px, w, h};
    Annot a = {AN_ARROW, 0xFF3B30, 1, 100, 100, 900, 500};
    an_render(&im, &im, &a, 0, 0);
    a = (Annot){AN_TEXT, 0x0A84FF, 2, 200, 700, 0, 0}; wcscpy(a.text, L"PIXSHOT TEST 123");
    an_render(&im, &im, &a, 0, 0);
    a = (Annot){AN_BLUR, 0, 1, 1000, 100, 1500, 400};
    an_render(&im, &im, &a, 0, 0);
    wchar_t p[600];
    double t0 = now_s();
    Buf b = {0}; png_encode(px, w, h, w, &b);
    double t1 = now_s();
    swprintf(p, 600, L"%ls\\selftest.png", dir); write_file(p, b.p, b.n);
    swprintf(p, 600, L"%ls\\selftest.raw", dir); write_file(p, px, sizeof(uint32_t) * w * h);
    cprint(L"png %dx%d %llu bytes %.0f ms\r\n", w, h, (unsigned long long)b.n, (t1 - t0) * 1000);
    Buf g = {0}; GifEnc *ge = gif_begin(480, 270, &g);
    uint32_t *fr = malloc(sizeof(uint32_t) * 480 * 270);
    t0 = now_s();
    for (int k = 0; k < 30; k++) {
        for (int y = 0; y < 270; y++) for (int x = 0; x < 480; x++) fr[y * 480 + x] = px[(y * 4) * w + x * 4];
        for (int y = 0; y < 40; y++) for (int x = 0; x < 40; x++) fr[(100 + y) * 480 + 10 + k * 14 + x] = 0x34C759;
        gif_frame(ge, fr, 480, 7);
    }
    gif_end(ge);
    swprintf(p, 600, L"%ls\\selftest.gif", dir); write_file(p, g.p, g.n);
    cprint(L"gif 480x270x30 %llu bytes %.0f ms\r\n", (unsigned long long)g.n, (now_s() - t0) * 1000);
    return 0;
}

static int cli_shots(int argc, wchar_t **argv) {
    cli_attach();
    const wchar_t *dir = argc > 2 ? argv[2] : L".";
    int H0 = WIN_H0 + LOGS_H;
    uint32_t *px = calloc((size_t)WIN_W * H0, 4);
    ui_init(); ui_ready(); ui_tab(2);
    for (int k = 0; k < 7; k++) {
        A.lang = k < 3 ? k : 0; A.hotkeyOk = 1; A.hkRec = 0; A.hotkey = HK_ALTSHIFT;
        if (k == 3) A.hkRec = 1;
        if (k == 4) { A.hotkey = HK_CUSTOM; A.hkMod = MOD_CONTROL; A.hkVk = 'Q'; }
        if (k == 5) { A.hotkey = HK_CUSTOM; A.hkMod = MOD_CONTROL | MOD_ALT | MOD_SHIFT; A.hkVk = VK_F12; }
        if (k == 6) { A.hotkey = HK_CUSTOM; A.hkMod = MOD_CONTROL | MOD_ALT | MOD_SHIFT; A.hkVk = VK_F12; A.hotkeyOk = 0; }
        for (int f = 0; f < 4; f++) { g_init(px, WIN_W, H0); ui_frame(20.0 + f * 0.4, 0.016, WIN_H0); }
        wchar_t p[600]; swprintf(p, 600, L"%ls\\opt_%d.bmp", dir, k);
        BITMAPFILEHEADER fh = {0x4D42, (DWORD)(54 + WIN_W * WIN_H0 * 4), 0, 0, 54};
        BITMAPINFOHEADER bh = {sizeof bh, WIN_W, -WIN_H0, 1, 32, BI_RGB};
        HANDLE f = CreateFileW(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        DWORD wr; WriteFile(f, &fh, 14, &wr, NULL); WriteFile(f, &bh, 40, &wr, NULL); WriteFile(f, px, WIN_W * WIN_H0 * 4, &wr, NULL); CloseHandle(f);
    }
    cprint(L"shots ok\r\n");
    return 0;
}

static ATOM reg(const wchar_t *name, WNDPROC proc, UINT style, HCURSOR cur) {
    WNDCLASSEXW wc = {sizeof wc};
    wc.style = style; wc.lpfnWndProc = proc; wc.hInstance = hinst;
    wc.hIcon = LoadIconW(hinst, MAKEINTRESOURCEW(1)); wc.hIconSm = wc.hIcon;
    wc.hCursor = cur; wc.lpszClassName = name;
    return RegisterClassExW(&wc);
}

int WINAPI wWinMain(HINSTANCE hi, HINSTANCE hp, PWSTR cmdl, int show) {
    (void)hp; (void)cmdl;
    hinst = hi;
    InitializeCriticalSection(&logCs); InitializeCriticalSection(&histCs); InitializeCriticalSection(&qCs);
    qEv = CreateEventW(NULL, FALSE, FALSE, NULL);
    QueryPerformanceFrequency(&qpf); QueryPerformanceCounter(&qp0);
    font_init();
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    typedef BOOL (WINAPI *SDAC)(HANDLE); SDAC sdac = (SDAC)GetProcAddress(u32, "SetProcessDpiAwarenessContext");
    if (!sdac || !sdac((HANDLE)-4)) SetProcessDPIAware();
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    load_settings();
    int argc; wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc > 1 && !wcscmp(argv[1], L"--shot")) return cli_shot(argc, argv);
    if (argc > 1 && !wcscmp(argv[1], L"--selftest")) return cli_selftest(argc, argv);
    if (argc > 1 && !wcscmp(argv[1], L"--shots")) return cli_shots(argc, argv);
    int tray = argc > 1 && !wcscmp(argv[1], L"--tray");
    if (argc > 1 && argv[1][0] == L'-' && !tray) { cli_attach(); cprint(L"usage: pixshot [--tray] | --shot FILE.png | --selftest DIR\r\n"); return 1; }

    HANDLE mx = CreateMutexW(NULL, TRUE, L"PixShot.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND o = FindWindowW(L"PixshotWnd", NULL);
        if (o) { AllowSetForegroundWindow(ASFW_ANY); PostMessageW(o, WM_SHOWME, 0, 0); }
        return 0;
    }
    (void)mx;
    typedef UINT (WINAPI *GDFS)(void); GDFS gdfs = (GDFS)GetProcAddress(u32, "GetDpiForSystem");
    UINT dpi = gdfs ? gdfs() : 96;
    scale = dpi / 96 < 1 ? 1 : (int)(dpi / 96);

    ui_init();
    log_add(L"APP", L"%ls %ls started", APP_NAME, APP_VERSION);
    { static const float ok[] = {659.25f, 987.77f}, er[] = {311.13f, 207.65f};
      synth(wavOk, ok, 2, 0.07f); synth(wavErr, er, 2, 0.18f); synth_shutter(wavShut); }

    BITMAPINFO bi = {{sizeof(BITMAPINFOHEADER), WIN_W, -(WIN_H0 + LOGS_H), 1, 32, BI_RGB}};
    fbdc = CreateCompatibleDC(NULL);
    fbbmp = CreateDIBSection(fbdc, &bi, DIB_RGB_COLORS, (void **)&fbpx, NULL, 0);
    SelectObject(fbdc, fbbmp);
    BITMAPINFO tb = {{sizeof(BITMAPINFOHEADER), TOAST_W, -TOAST_H, 1, 32, BI_RGB}};
    toastDc = CreateCompatibleDC(NULL);
    toastBmp = CreateDIBSection(toastDc, &tb, DIB_RGB_COLORS, (void **)&toastPx, NULL, 0);
    SelectObject(toastDc, toastBmp);

    reg(L"PixshotWnd", wndproc, CS_DROPSHADOW, LoadCursor(NULL, IDC_ARROW));
    reg(L"PixshotOverlay", ovl_proc, CS_DBLCLKS, NULL);
    reg(L"PixshotPin", pin_proc, CS_DROPSHADOW | CS_DBLCLKS, LoadCursor(NULL, IDC_SIZEALL));
    reg(L"PixshotToast", toast_proc, CS_DROPSHADOW, LoadCursor(NULL, IDC_HAND));
    reg(L"PixshotRecBar", recbar_proc, CS_DROPSHADOW, LoadCursor(NULL, IDC_ARROW));
    reg(L"PixshotBorder", border_proc, 0, LoadCursor(NULL, IDC_ARROW));
    RECT wa; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int W = WIN_W * scale, Hh = WIN_H0 * scale;
    g_hwnd = CreateWindowExW(WS_EX_APPWINDOW, L"PixshotWnd", APP_NAME, WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU,
                             wa.left + (wa.right - wa.left - W) / 2, wa.top + (wa.bottom - wa.top - Hh - LOGS_H * scale) / 2, W, Hh, NULL, NULL, hi, NULL);
    toastWnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"PixshotToast", L"PixShot", WS_POPUP, 0, 0, TOAST_W, TOAST_H, NULL, NULL, hi, NULL);
    taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    typedef BOOL (WINAPI *CWMFE)(HWND, UINT, DWORD, void *);
    CWMFE cw = (CWMFE)GetProcAddress(u32, "ChangeWindowMessageFilterEx");
    if (cw) { cw(g_hwnd, taskbarCreated, 1, NULL); cw(g_hwnd, WM_SHOWME, 1, NULL); }
    hk_init();
    ui_ready();
    tray_add();
    if (A.autostart) plat_set_autostart(1);
    CloseHandle(CreateThread(NULL, 0, scan_thread, NULL, 0, NULL));
    timeBeginPeriod(1);
    SetTimer(g_hwnd, TIMER_FRAME, 15, NULL);
    if (!tray) ShowWindow(g_hwnd, show);
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    if (A.rec == REC_ON) plat_stop_record();
    timeEndPeriod(1);
    return 0;
}
