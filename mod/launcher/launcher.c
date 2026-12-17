// FIFA98.exe - starts FIFA: Road to World Cup 98 with the mod.
//
// Single-exe build: the whole game is inside this exe. Patch build: put this exe next to the
// original fifartwc.exe; the installation is used read-only and stays untouched.
// The launcher writes only the programs (exe, dlls, configs: a few MB) to a temporary run folder,
// starts the game there and removes the folder afterwards. fifa98net.dll (in the game) reads all
// other files straight from this exe or from the FIFA 98 folder (mod/net/vfs.c). Saves, options
// and the log go to Documents\My Games\FIFA 98 (logs in its "logs" folder).
//
// Command line (for players and for launchers such as TwoFly; see README "Command line"):
//   -window                 play in a window
//   -noupdate               no update check at this start
//   --update-only           update, then exit: 0 up to date/updated, 1 failed, 2 updates off
//   -host lan|steam         straight to a hosted game's lobby (-who all|friends|private: who may join over Steam)
//   -join lan:<ip>          straight into the lobby of the game at that address
//   -join steam:<id>        ... of a Steam host (account id or lobby id, SteamID64)
//   -name <name>            player name for this session

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <stdio.h>
#include <stdarg.h>
#include <ctype.h>
#include "../net/pak.h"

static char g_self[MAX_PATH], g_dir[MAX_PATH], g_base[MAX_PATH], g_run[MAX_PATH], g_saves[MAX_PATH];
static HANDLE g_pak;
static pak_footer g_ft;
static pak_entry *g_ent;
static char **g_name;

static int g_update_only;                // --update-only: no windows, no message boxes, exit code
static FILE *g_ulog;
static void ulog(const char *fmt, ...);

static void die(const char *fmt, ...)
{
    char msg[1024]; va_list ap; va_start(ap, fmt); vsnprintf(msg, sizeof msg, fmt, ap); va_end(ap);
    if (g_update_only) { ulog("update failed: %s", msg); ExitProcess(1); }
    MessageBoxA(NULL, msg, "FIFA 98", MB_ICONERROR | MB_OK);
    ExitProcess(1);
}

static int read_at(uint64_t off, void *buf, DWORD n)
{
    OVERLAPPED ov = { 0 }; ov.Offset = (DWORD)off; ov.OffsetHigh = (DWORD)(off >> 32);
    DWORD got = 0;
    return ReadFile(g_pak, buf, n, &got, &ov) && got == n;
}

static uint8_t *read_file(const char *path, DWORD *size)
{
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return NULL;
    DWORD n = GetFileSize(f, NULL), got = 0;
    uint8_t *b = malloc(n ? n : 1);
    ReadFile(f, b, n, &got, NULL); CloseHandle(f);
    *size = got;
    return b;
}

static void mkdirs(const char *path)
{
    char p[MAX_PATH]; snprintf(p, sizeof p, "%s", path);
    for (char *s = p + 3; *s; s++) if (*s == '\\') { *s = 0; CreateDirectoryA(p, NULL); *s = '\\'; }
}

static void write_file(const char *path, const void *b, DWORD n)
{
    mkdirs(path);
    HANDLE f = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) die("Cannot write %s (error %lu).", path, GetLastError());
    DWORD w; WriteFile(f, b, n, &w, NULL); CloseHandle(f);
}

static void delete_tree(const char *dir)
{
    char pat[MAX_PATH]; snprintf(pat, sizeof pat, "%s\\*", dir);
    WIN32_FIND_DATAA fd; HANDLE h = FindFirstFileA(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
            char p[MAX_PATH]; snprintf(p, sizeof p, "%s\\%s", dir, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) delete_tree(p);
            else { SetFileAttributesA(p, FILE_ATTRIBUTE_NORMAL); DeleteFileA(p); }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryA(dir);
}

// run folders of earlier sessions that were not cleaned up (crash, power loss)
static void clean_old_runs(const char *temp)
{
    char pat[MAX_PATH]; snprintf(pat, sizeof pat, "%sFIFA98-run-*", temp);
    WIN32_FIND_DATAA fd; HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        DWORD pid = strtoul(fd.cFileName + 11, NULL, 10);
        HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, pid);
        if (p) { DWORD alive = WaitForSingleObject(p, 0) == WAIT_TIMEOUT; CloseHandle(p); if (alive) continue; }
        char d[MAX_PATH]; snprintf(d, sizeof d, "%s%s", temp, fd.cFileName);
        delete_tree(d);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
}

static void open_pak(void)
{
    g_pak = CreateFileA(g_self, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (g_pak == INVALID_HANDLE_VALUE) die("Cannot read %s.", g_self);
    LARGE_INTEGER sz; GetFileSizeEx(g_pak, &sz);
    if (!read_at(sz.QuadPart - sizeof g_ft, &g_ft, sizeof g_ft) || memcmp(g_ft.magic, PAK_MAGIC, 8))
        die("FIFA98.exe is damaged (no game archive inside).");
    g_ent = malloc(g_ft.count * sizeof *g_ent);
    g_name = malloc(g_ft.count * sizeof *g_name);
    if (!read_at(g_ft.entries, g_ent, g_ft.count * sizeof *g_ent)) die("FIFA98.exe is damaged.");
    for (uint32_t i = 0; i < g_ft.count; i++) {
        g_name[i] = calloc(1, g_ent[i].name_len + 1);
        read_at(g_ent[i].name_off, g_name[i], g_ent[i].name_len);
    }
}

// the bytes of an entry that goes to the run folder
static uint8_t *entry_bytes(uint32_t i, DWORD *n)
{
    pak_entry *e = &g_ent[i];
    // EA files of a patch build are read from the game folder (g_base: g_dir, or the real game
    // folder passed by an older exe that started this one from My Games\FIFA 98\cache\update)
    char orig[MAX_PATH]; snprintf(orig, sizeof orig, "%s\\%s", g_base, g_name[i]);
    if (e->kind == PAK_RAW) {
        uint8_t *b = malloc(e->size ? e->size : 1);
        if (!read_at(e->data_off, b, e->size)) die("FIFA98.exe is damaged (%s).", g_name[i]);
        *n = e->size; return b;
    }
    uint8_t *b = read_file(orig, n);
    if (!b) die("%s was not found.\n\nPut FIFA98.exe in your FIFA: Road to World Cup 98 folder (next to fifartwc.exe).", orig);
    if (e->kind == PAK_ORIG) return b;
    uint32_t crc = pak_crc32(b, *n);
    if (*n == e->size && crc == e->result_crc) return b;
    if (*n != e->size || crc != e->orig_crc)
        die("%s is a version this mod does not know.\n\nThe mod needs FIFA: Road to World Cup 98 with fifartwc.exe of %u bytes.", g_name[i], e->size);
    uint8_t *d = malloc(e->data_size ? e->data_size : 1);
    if (!read_at(e->data_off, d, e->data_size) || !pak_apply_diff(b, *n, d, e->data_size)) die("FIFA98.exe is damaged (%s).", g_name[i]);
    free(d);
    return b;
}

// ---------------------------------------------------------------- self-update
// Every start asks GitHub for the latest public release: the patch FIFA98.exe (~3 MB, only our own
// work, no EA files). A newer one is downloaded and checked: GitHub's SHA-256 digest of the asset, the
// archive footer and the CRC of every file in it.
//  - Patch build: the download *is* the new FIFA98.exe.
//  - Full build (the whole game in one exe): a new exe is written next to this one from the new launcher,
//    our new files from the download, the EA files from this exe, and the EA files we change rebuilt from
//    their originals (kept inside the full exe as _original\...) plus the new diffs. Only ~3 MB is
//    downloaded; the EA files never come from the internet.
// Then <exe> -> <exe>.old, <exe>.new -> <exe> (a running exe may be renamed; on failure the old exe is put
// back) and the new exe starts with the same command line and FIFA98_SELFUPDATED=1, so one start never
// updates twice. Offline, slow (2.5 s), no write access, no disk space: the game starts as it is.
// Off: -noupdate, a file "no-update" in Documents\My Games\FIFA 98, or FIFA98_NOUPDATE=1.
// Test: FIFA98_UPDATE_URL = the URL of a releases/latest JSON (http allowed): mod\test\update-test.ps1.

#define STR2(x) #x
#define STR(x) STR2(x)
#ifdef FIFA98_VERSION_RAW
#define FIFA98_VERSION STR(FIFA98_VERSION_RAW)   // from mod/VERSION (build.ps1)
#else
#define FIFA98_VERSION "0.0.0"
#endif
#define UPDATE_API L"https://api.github.com/repos/patatties/fifa98-online/releases/latest"

static void ulog(const char *fmt, ...)
{
    if (!g_ulog) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(g_ulog, "%04d-%02d-%02d %02d:%02d:%02d ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    va_list ap; va_start(ap, fmt); vfprintf(g_ulog, fmt, ap); va_end(ap);
    fputc('\n', g_ulog); fflush(g_ulog);
}

// GET an http(s) URL; returns malloc'ed body (0-terminated) or NULL
static uint8_t *https_get(const wchar_t *url, DWORD *size, DWORD timeout_ms)
{
    URL_COMPONENTSW uc = { sizeof uc };
    wchar_t host[256], path[2048];
    uc.lpszHostName = host; uc.dwHostNameLength = 256; uc.lpszUrlPath = path; uc.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(url, 0, 0, &uc)) return NULL;
    uint8_t *body = NULL; DWORD len = 0, cap = 0;
    HINTERNET s = WinHttpOpen(L"FIFA98-Online-Updater", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, NULL, NULL, 0);
    if (!s) return NULL;
    WinHttpSetTimeouts(s, timeout_ms, timeout_ms, timeout_ms, timeout_ms * 4);
    HINTERNET c = WinHttpConnect(s, host, uc.nPort, 0);
    HINTERNET r = NULL;
    if (c) r = WinHttpOpenRequest(c, L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                  uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    DWORD status = 0, sl = sizeof status;
    if (r && WinHttpSendRequest(r, L"Accept: application/vnd.github+json\r\n", (DWORD)-1, NULL, 0, 0, 0) && WinHttpReceiveResponse(r, NULL) &&
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, NULL, &status, &sl, NULL) && status == 200) {
        for (;;) {
            DWORD avail = 0, got = 0;
            if (!WinHttpQueryDataAvailable(r, &avail) || !avail) break;
            if (len + avail + 1 > cap) { cap = (len + avail + 1) * 2; body = realloc(body, cap); }
            if (!WinHttpReadData(r, body + len, avail, &got) || !got) break;
            len += got;
        }
        if (!body) body = malloc(1);
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    if (body) { body[len] = 0; *size = len; }
    return body;
}

static int version_cmp(const char *a, const char *b)   // "1.2.3" (a leading 'v' is ignored)
{
    if (*a == 'v') a++;
    if (*b == 'v') b++;
    for (int i = 0; i < 3; i++) {
        long x = strtol(a, (char **)&a, 10), y = strtol(b, (char **)&b, 10);
        if (x != y) return x < y ? -1 : 1;
        if (*a == '.') a++;
        if (*b == '.') b++;
    }
    return 0;
}

// value of "key":"..." in a JSON text (first match after `from`)
static int json_str(const char *from, const char *key, char *out, size_t n)
{
    char pat[64]; snprintf(pat, sizeof pat, "\"%s\":", key);
    const char *p = strstr(from, pat);
    if (!p) return 0;
    p += strlen(pat); while (*p == ' ') p++;
    if (*p++ != '"') return 0;
    size_t k = 0; while (*p && *p != '"' && k + 1 < n) out[k++] = *p++;
    out[k] = 0;
    return 1;
}

static int sha256_hex(const uint8_t *p, DWORD n, char out[65])
{
    BCRYPT_ALG_HANDLE a; BCRYPT_HASH_HANDLE h; uint8_t d[32]; int ok = 0;
    if (BCryptOpenAlgorithmProvider(&a, BCRYPT_SHA256_ALGORITHM, NULL, 0) != 0) return 0;
    if (BCryptCreateHash(a, &h, NULL, 0, NULL, 0, 0) == 0) {
        ok = BCryptHashData(h, (PUCHAR)p, n, 0) == 0 && BCryptFinishHash(h, d, 32, 0) == 0;
        BCryptDestroyHash(h);
    }
    BCryptCloseAlgorithmProvider(a, 0);
    for (int i = 0; i < 32; i++) sprintf(out + 2 * i, "%02x", d[i]);
    return ok;
}

// a small "updating" note while the download and the rewrite run; never takes focus
static DWORD g_busy_tid;
static DWORD WINAPI busy_thread(LPVOID arg)
{
    void **a = arg;
    int w = 380, h = 64, sx = GetSystemMetrics(SM_CXSCREEN), sy = GetSystemMetrics(SM_CYSCREEN);
    HWND win = CreateWindowExA(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, "STATIC", (const char *)a[0],
                               WS_POPUP | WS_BORDER | SS_CENTER | SS_CENTERIMAGE, (sx - w) / 2, (sy - h) / 2, w, h, NULL, NULL, NULL, NULL);
    if (win) { SendMessageA(win, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), 0); ShowWindow(win, SW_SHOWNOACTIVATE); }
    MSG m; PeekMessageA(&m, NULL, 0, 0, PM_NOREMOVE);       // the thread's queue exists now
    SetEvent((HANDLE)a[1]);
    while (GetMessageA(&m, NULL, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageA(&m); }
    if (win) DestroyWindow(win);
    return 0;
}

static void busy(const char *text)
{
    if (g_update_only || g_busy_tid) return;
    static char t[160]; snprintf(t, sizeof t, "%s", text);
    void *a[2] = { t, CreateEventA(NULL, TRUE, FALSE, NULL) };
    HANDLE th = CreateThread(NULL, 0, busy_thread, a, 0, &g_busy_tid);
    if (th) { WaitForSingleObject(a[1], 3000); CloseHandle(th); } else g_busy_tid = 0;
    CloseHandle(a[1]);
}

static void busy_end(void)
{
    if (g_busy_tid) PostThreadMessageA(g_busy_tid, WM_QUIT, 0, 0);
    g_busy_tid = 0;
}

enum { UPD_CURRENT, UPD_FAILED, UPD_OFF, UPD_UPDATED };
static char g_new_version[32];

// the latest release: tag, download URL and SHA-256 digest of FIFA98.exe, plus the URL of
// checksums.txt from the same release; 0 = no (usable) answer
static int latest_release(char *tag, char *url, char *sha, char *csum_url, size_t csum_n)
{
    wchar_t api[1024] = UPDATE_API;
    char env[1024];
    if (GetEnvironmentVariableA("FIFA98_UPDATE_URL", env, sizeof env)) MultiByteToWideChar(CP_UTF8, 0, env, -1, api, 1024);
    DWORD n = 0;
    char *json = (char *)https_get(api, &n, 2500);
    if (!json) { ulog("update check: no answer (offline?), version %s", FIFA98_VERSION); return 0; }
    tag[0] = url[0] = sha[0] = csum_url[0] = 0;
    json_str(json, "tag_name", tag, 32);
    char v[64], d[96];
    for (const char *p = strstr(json, "\"name\":"); p; p = strstr(p + 1, "\"name\":")) {
        if (!json_str(p, "name", v, sizeof v)) continue;
        if (!strcmp(v, "FIFA98.exe") && !url[0]) {
            json_str(p, "browser_download_url", url, 1024);
            if (json_str(p, "digest", d, sizeof d) && !_strnicmp(d, "sha256:", 7)) snprintf(sha, 65, "%s", d + 7);
        } else if (!_stricmp(v, "checksums.txt") && !csum_url[0]) {
            json_str(p, "browser_download_url", csum_url, csum_n);
        }
    }
    free(json);
    if (!tag[0]) { ulog("update check: unexpected answer, version %s", FIFA98_VERSION); return 0; }
    return 1;
}

// downloads checksums.txt of the release and returns the SHA-256 listed for asset_name
static int fetch_checksums(const char *url, const char *asset_name, char out[65])
{
    wchar_t wurl[1024]; MultiByteToWideChar(CP_UTF8, 0, url, -1, wurl, 1024);
    DWORD n = 0;
    char *t = (char *)https_get(wurl, &n, 6000);
    if (!t) { ulog("checksums.txt: download failed"); return 0; }
    if (n > 65536) { ulog("checksums.txt: too large (%lu bytes)", (unsigned long)n); free(t); return 0; }
    out[0] = 0;
    for (char *line = t; line && *line; ) {
        char *next = strchr(line, '\n'); if (next) *next++ = 0;
        char *s = line; while (*s == ' ' || *s == '\t') s++;
        int hex = 1;
        for (int i = 0; i < 64; i++) if (!isxdigit((unsigned char)s[i])) { hex = 0; break; }
        if (hex) {
            char *f = s + 64; while (*f == ' ' || *f == '\t') f++;
            if (*f == '*') f++;
            char *e = f; while (*e && *e != '\r' && *e != '\n' && *e != ' ' && *e != '\t') e++;
            size_t fl = (size_t)(e - f), al = strlen(asset_name);
            if (fl == al && !_strnicmp(f, asset_name, fl)) {
                for (int i = 0; i < 64; i++) out[i] = (char)tolower((unsigned char)s[i]);
                out[64] = 0;
                break;
            }
        }
        line = next;
    }
    free(t);
    if (!out[0]) { ulog("checksums.txt: no entry for %s", asset_name); return 0; }
    return 1;
}

// downloads the patch FIFA98.exe of a release and checks it against the release digest and
// checksums.txt; returns it (malloc'ed) or NULL
static uint8_t *download_patch(const char *url, const char *sha, const char *csum_sha, DWORD *n)
{
    wchar_t wurl[1024]; MultiByteToWideChar(CP_UTF8, 0, url, -1, wurl, 1024);
    uint8_t *x = https_get(wurl, n, 15000);
    if (!x || *n < 4096 || *n > 64u << 20) { ulog("download failed (%lu bytes)", x ? (unsigned long)*n : 0ul); free(x); return NULL; }
    char h[65];
    if (!sha[0]) { ulog("the release gives no SHA-256 for FIFA98.exe: not used"); free(x); return NULL; }
    if (!sha256_hex(x, *n, h) || _stricmp(h, sha)) { ulog("SHA-256 does not match the release digest (got %s, release says %s): not used", h, sha); free(x); return NULL; }
    if (!csum_sha[0]) { ulog("checksums.txt gives no SHA-256 for FIFA98.exe: not used"); free(x); return NULL; }
    if (_stricmp(h, csum_sha)) { ulog("SHA-256 does not match checksums.txt (got %s, checksums.txt says %s): not used", h, csum_sha); free(x); return NULL; }
    ulog("download matches the release digest and checksums.txt (%s)", h);
    pak_footer ft; memcpy(&ft, x + *n - sizeof ft, sizeof ft);
    if (memcmp(ft.magic, PAK_MAGIC, 8) || ft.mode != PAK_PATCH || ft.count > 100000 ||
        ft.entries + (uint64_t)ft.count * sizeof(pak_entry) > *n - sizeof ft) { ulog("the download is not a FIFA98.exe"); free(x); return NULL; }
    const pak_entry *e = (const pak_entry *)(x + ft.entries);
    for (uint32_t i = 0; i < ft.count; i++) {
        if ((uint64_t)e[i].name_off + e[i].name_len > ft.entries || e[i].data_off + e[i].data_size > ft.entries ||
            (e[i].kind == PAK_RAW && (e[i].size != e[i].data_size || pak_crc32(x + e[i].data_off, e[i].data_size) != e[i].result_crc))) {
            ulog("the download is damaged (file %u)", i); free(x); return NULL;
        }
    }
    return x;
}

// ---------------------------------------------------------------- read-only fallback
// When the folder of FIFA98.exe cannot be written (Program Files, a read-only share, ...), a new
// version is staged in Documents\My Games\FIFA 98\cache\update\<version>\FIFA98.exe. This exe (or the
// next start of the old one) starts that cached exe; a patch build gets FIFA98_BASEDIR so it still
// reads the game files from the folder of the original exe. Once the folder is writable again the
// cached exe is swapped in next to the old one and the cache is cleaned up.

static int path_under(const char *path, const char *dir)
{
    size_t n = strlen(dir);
    return !_strnicmp(path, dir, n) && (path[n] == '\\' || path[n] == '/');
}

static void update_cache_root(char *out, size_t n)
{
    snprintf(out, n, "%s\\cache\\update", g_saves);
}

static void clean_update_cache(void)
{
    char d[MAX_PATH]; update_cache_root(d, sizeof d);
    if (GetFileAttributesA(d) != INVALID_FILE_ATTRIBUTES) delete_tree(d);
}

static int valid_pak_file(const char *path)
{
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER sz; int ok = 0;
    if (GetFileSizeEx(f, &sz) && sz.QuadPart > (LONGLONG)sizeof(pak_footer)) {
        pak_footer ft; DWORD got = 0;
        uint64_t off = (uint64_t)sz.QuadPart - sizeof ft;
        OVERLAPPED ov = { 0 }; ov.Offset = (DWORD)off; ov.OffsetHigh = (DWORD)(off >> 32);
        if (ReadFile(f, &ft, sizeof ft, &got, &ov) && got == sizeof ft && !memcmp(ft.magic, PAK_MAGIC, 8) &&
            (ft.mode == PAK_PATCH || ft.mode == PAK_FULL) && ft.count <= 100000 &&
            ft.entries + (uint64_t)ft.count * sizeof(pak_entry) <= off)
            ok = 1;
    }
    CloseHandle(f);
    return ok;
}

// newest cached update that is newer than this exe: version, path and tag ("v0.4.4")
static int find_cached_update(char *ver, size_t vn, char *path, size_t pn, char *tag, size_t tn)
{
    char pat[MAX_PATH]; snprintf(pat, sizeof pat, "%s\\cache\\update\\*", g_saves);
    WIN32_FIND_DATAA fd; HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int found = 0;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
        const char *v = fd.cFileName; if (*v == 'v' || *v == 'V') v++;
        if (!isdigit((unsigned char)*v) || version_cmp(v, FIFA98_VERSION) <= 0) continue;
        if (found && version_cmp(v, ver) <= 0) continue;
        char p[MAX_PATH]; snprintf(p, sizeof p, "%s\\cache\\update\\%s\\FIFA98.exe", g_saves, fd.cFileName);
        if (!_stricmp(p, g_self) || !valid_pak_file(p)) continue;   // never start ourselves
        snprintf(ver, vn, "%s", v); snprintf(path, pn, "%s", p); snprintf(tag, tn, "v%s", v);
        found = 1;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return found;
}

// starts the cached exe with the same command line; exits this process on success
static int launch_cached(const char *cached, const char *tag, LPSTR cmd, int wait)
{
    char line[MAX_PATH * 2 + 1024];
    snprintf(line, sizeof line, "\"%s\" %s", cached, cmd ? cmd : "");
    if (g_ft.mode == PAK_PATCH) SetEnvironmentVariableA("FIFA98_BASEDIR", g_dir);
    char cdir[MAX_PATH]; snprintf(cdir, sizeof cdir, "%s", cached);
    char *sl = strrchr(cdir, '\\'); if (sl) *sl = 0;
    STARTUPINFOA si = { sizeof si }; PROCESS_INFORMATION pi;
    if (!CreateProcessA(cached, line, NULL, NULL, FALSE, 0, NULL, cdir, &si, &pi)) {
        ulog("could not start cached update %s (error %lu)", cached, GetLastError());
        if (g_ft.mode == PAK_PATCH) SetEnvironmentVariableA("FIFA98_BASEDIR", NULL);
        return 0;
    }
    if (wait) {
        WaitForSingleObject(pi.hProcess, INFINITE);
        DWORD ec = 1; GetExitCodeProcess(pi.hProcess, &ec);
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        ulog("cached update %s finished (--update-only: exit %lu)", tag, ec);
        if (g_ulog) fclose(g_ulog);
        ExitProcess(ec);
    }
    ulog("started cached update %s from %s", tag, cached);
    if (g_ulog) fclose(g_ulog);
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    ExitProcess(0);
    return 1;
}

// <exe>.new -> <exe>, then the new exe starts (or, with --update-only, we are done)
static int swap_in(const char *neu, const char *tag, LPSTR cmd)
{
    char old[MAX_PATH]; snprintf(old, sizeof old, "%s.old", g_self);
    if (!MoveFileExA(g_self, old, MOVEFILE_REPLACE_EXISTING) || !MoveFileExA(neu, g_self, MOVEFILE_REPLACE_EXISTING)) {
        ulog("could not swap in the new version (error %lu)", GetLastError());
        if (GetFileAttributesA(g_self) == INVALID_FILE_ATTRIBUTES) MoveFileA(old, g_self);
        DeleteFileA(neu);
        return UPD_FAILED;
    }
    {   // the update is in place next to the original exe: cached copies are no longer needed
        char cache[MAX_PATH]; update_cache_root(cache, sizeof cache);
        if (!path_under(g_self, cache)) clean_update_cache();
    }
    snprintf(g_new_version, sizeof g_new_version, "%s", tag[0] == 'v' ? tag + 1 : tag);
    busy_end();
    if (g_update_only) { ulog("updated to %s", tag); return UPD_UPDATED; }
    char line[MAX_PATH * 2 + 1024]; snprintf(line, sizeof line, "\"%s\" %s", g_self, cmd ? cmd : "");
    SetEnvironmentVariableA("FIFA98_SELFUPDATED", "1");
    STARTUPINFOA si = { sizeof si }; PROCESS_INFORMATION pi;
    if (CreateProcessA(g_self, line, NULL, NULL, FALSE, 0, NULL, g_dir, &si, &pi)) {
        ulog("started %s", tag);
        if (g_ulog) fclose(g_ulog);
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        ExitProcess(0);
    }
    SetEnvironmentVariableA("FIFA98_SELFUPDATED", NULL);
    ulog("could not start the new version (error %lu)", GetLastError());
    return UPD_UPDATED;
}

// copies the cached exe next to this one and swaps it in; 0 when the folder does not allow it
static int promote_cached(const char *cached, const char *tag, LPSTR cmd)
{
    char neu[MAX_PATH]; snprintf(neu, sizeof neu, "%s.new", g_self);
    HANDLE in = CreateFileA(cached, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (in == INVALID_HANDLE_VALUE) return 0;
    HANDLE out = CreateFileA(neu, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    int ok = out != INVALID_HANDLE_VALUE;
    if (ok) {
        uint8_t *buf = malloc(1 << 20); DWORD got = 0, w = 0; LARGE_INTEGER total = { 0 };
        for (;;) {
            if (!ReadFile(in, buf, 1 << 20, &got, NULL)) { ok = 0; break; }
            if (!got) break;
            if (!WriteFile(out, buf, got, &w, NULL) || w != got) { ok = 0; break; }
            total.QuadPart += got;
        }
        if (ok && total.QuadPart < 4096) ok = 0;
        free(buf);
        CloseHandle(out);
    }
    CloseHandle(in);
    if (!ok) { if (out != INVALID_HANDLE_VALUE) DeleteFileA(neu); return 0; }
    CloseHandle(g_pak); g_pak = INVALID_HANDLE_VALUE;
    return swap_in(neu, tag, cmd);
}

// ---- full build: write the new exe from this one + the downloaded patch exe

typedef struct { HANDLE f; uint64_t pos; int ok; } wout;
static void wput(wout *o, const void *p, DWORD n)
{
    DWORD w = 0;
    if (o->ok && n && (!WriteFile(o->f, p, n, &w, NULL) || w != n)) o->ok = 0;
    o->pos += n;
}

static int full_find(const char *name)
{
    for (uint32_t i = 0; i < g_ft.count; i++) if (!strcmp(g_name[i], name)) return (int)i;
    return -1;
}

static uint8_t *full_read(int i, DWORD *n)            // a RAW entry of this exe
{
    if (i < 0 || g_ent[i].kind != PAK_RAW) return NULL;
    uint8_t *b = malloc(g_ent[i].data_size ? g_ent[i].data_size : 1);
    if (!read_at(g_ent[i].data_off, b, g_ent[i].data_size)) { free(b); return NULL; }
    *n = g_ent[i].data_size;
    return b;
}

// the new content of one file of the patch exe: our file itself, or an EA file with the new changes
static uint8_t *new_content(const uint8_t *px, const pak_entry *pe, const char *name, DWORD *n)
{
    if (pe->kind == PAK_RAW) {
        uint8_t *b = malloc(pe->data_size ? pe->data_size : 1);
        memcpy(b, px + pe->data_off, pe->data_size); *n = pe->data_size;
        return b;
    }
    // DIFF: the untouched original that this exe keeps as _original\<name>, unpacked like the patch build does
    char on[MAX_PATH]; snprintf(on, sizeof on, "_original\\%s", name);
    DWORD bn = 0; uint8_t *b = full_read(full_find(on), &bn);
    if (b && (pe->flags & PAK_REFPACK) && pak_is_refpack(b, bn)) {
        uint32_t un = 0; uint8_t *u = pak_unrefpack(b, bn, &un); free(b); b = u; bn = u ? un : 0;
    }
    if (b && (bn != pe->size || pak_crc32(b, bn) != pe->orig_crc)) { free(b); b = NULL; }
    if (!b) {   // no original kept (older full build): the current file, if the new changes cover the old ones
        b = full_read(full_find(name), &bn);
        if (b && bn == pe->size && pak_crc32(b, bn) == pe->result_crc) { *n = bn; return b; }
        if (b && bn != pe->size) { free(b); b = NULL; }
    }
    if (!b || !pak_apply_diff(b, bn, px + pe->data_off, pe->data_size) || pak_crc32(b, bn) != pe->result_crc) {
        ulog("cannot rebuild %s from this exe", name); free(b); return NULL;
    }
    *n = bn;
    return b;
}

static int full_rewrite(const uint8_t *px, DWORD pn, const char *neu)
{
    pak_footer pf; memcpy(&pf, px + pn - sizeof pf, sizeof pf);
    const pak_entry *pe = (const pak_entry *)(px + pf.entries);
    uint64_t pe_end = pf.entries;                      // the launcher: everything before the archive
    char **pnm = calloc(pf.count ? pf.count : 1, sizeof *pnm);
    char *used = calloc(pf.count ? pf.count : 1, 1);
    for (uint32_t k = 0; k < pf.count; k++) {
        if (pe[k].name_off < pe_end) pe_end = pe[k].name_off;
        if (pe[k].data_off < pe_end) pe_end = pe[k].data_off;
        pnm[k] = calloc(1, pe[k].name_len + 1); memcpy(pnm[k], px + pe[k].name_off, pe[k].name_len);
    }
    uint32_t cap = g_ft.count + pf.count, cnt = 0;
    pak_entry *oe = calloc(cap, sizeof *oe);
    const char **onm = calloc(cap, sizeof *onm);
    uint8_t *buf = malloc(1 << 20);

    HANDLE f = CreateFileA(neu, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    wout o = { f, 0, f != INVALID_HANDLE_VALUE };
    if (!o.ok) ulog("cannot write %s (error %lu)", neu, GetLastError());
    wput(&o, px, (DWORD)pe_end);

    // this exe's files in their order: replaced where the download has a new version, else copied
    for (uint32_t i = 0; i < g_ft.count && o.ok; i++) {
        int k = -1;
        for (uint32_t j = 0; j < pf.count; j++) if (!strcmp(pnm[j], g_name[i])) { k = (int)j; break; }
        pak_entry e = g_ent[i];
        if (e.kind != PAK_RAW) { ulog("this exe is not a full build (%s)", g_name[i]); o.ok = 0; break; }
        if (k >= 0) used[k] = 1;
        if (k >= 0 && pe[k].kind != PAK_ORIG) {
            DWORD n; uint8_t *b = new_content(px, &pe[k], pnm[k], &n);
            if (!b) { o.ok = 0; break; }
            e.flags = pe[k].flags & PAK_EXTRACT; e.data_size = e.size = n; e.result_crc = pak_crc32(b, n);
            e.data_off = o.pos; wput(&o, b, n); free(b);
        } else {                                       // an EA file (or one of ours that did not change)
            uint64_t src = e.data_off; uint32_t left = e.data_size;
            e.data_off = o.pos;
            while (left && o.ok) {
                DWORD c = left < (1u << 20) ? left : (1u << 20);
                if (!read_at(src, buf, c)) { ulog("cannot read this exe (%s)", g_name[i]); o.ok = 0; break; }
                wput(&o, buf, c); src += c; left -= c;
            }
        }
        oe[cnt] = e; onm[cnt++] = g_name[i];
    }
    // new files of ours
    for (uint32_t k = 0; k < pf.count && o.ok; k++) {
        if (used[k]) continue;
        if (pe[k].kind == PAK_ORIG) { ulog("%s is not in this exe", pnm[k]); o.ok = 0; break; }
        DWORD n; uint8_t *b = new_content(px, &pe[k], pnm[k], &n);
        if (!b) { o.ok = 0; break; }
        pak_entry e = { 0 };
        e.kind = PAK_RAW; e.flags = pe[k].flags & PAK_EXTRACT; e.data_size = e.size = n; e.result_crc = pak_crc32(b, n);
        e.data_off = o.pos; wput(&o, b, n); free(b);
        oe[cnt] = e; onm[cnt++] = pnm[k];
    }
    // names, entries, footer
    for (uint32_t j = 0; j < cnt && o.ok; j++) {
        oe[j].name_off = (uint32_t)o.pos; oe[j].name_len = (uint16_t)strlen(onm[j]);
        wput(&o, onm[j], oe[j].name_len);
    }
    pak_footer nf; memcpy(nf.magic, PAK_MAGIC, 8); nf.entries = o.pos; nf.count = cnt; nf.mode = PAK_FULL;
    wput(&o, oe, cnt * sizeof *oe);
    wput(&o, &nf, sizeof nf);
    if (f != INVALID_HANDLE_VALUE) { if (o.ok && !FlushFileBuffers(f)) o.ok = 0; CloseHandle(f); }
    if (!o.ok) { if (f != INVALID_HANDLE_VALUE) ulog("writing the new exe failed (disk full?)"); DeleteFileA(neu); }
    else ulog("new exe written: %u files, %llu MB", cnt, (unsigned long long)(o.pos >> 20));
    for (uint32_t k = 0; k < pf.count; k++) free(pnm[k]);
    free(pnm); free(used); free(oe); free(onm); free(buf);
    return o.ok;
}

static int self_update(LPSTR cmd, int noupdate)
{
    char old[MAX_PATH], neu[MAX_PATH];
    snprintf(old, sizeof old, "%s.old", g_self); snprintf(neu, sizeof neu, "%s.new", g_self);
    for (int k = 0; k < 10 && GetFileAttributesA(old) != INVALID_FILE_ATTRIBUTES && !DeleteFileA(old); k++) Sleep(200);
    DeleteFileA(neu);
    const char *kind = g_ft.mode == PAK_PATCH ? "patch" : "full";

    char v[16], nf[MAX_PATH]; snprintf(nf, sizeof nf, "%s\\no-update", g_saves);
    if (GetEnvironmentVariableA("FIFA98_SELFUPDATED", v, sizeof v)) {   // loop protection
        SetEnvironmentVariableA("FIFA98_SELFUPDATED", NULL);
        ulog("started after the update, version %s (%s build)", FIFA98_VERSION, kind);
        return UPD_CURRENT;
    }
    const char *off = noupdate ? "-noupdate" : GetFileAttributesA(nf) != INVALID_FILE_ATTRIBUTES ? "no-update file in My Games\\FIFA 98" :
                      GetEnvironmentVariableA("FIFA98_NOUPDATE", v, sizeof v) && strcmp(v, "0") ? "FIFA98_NOUPDATE" : NULL;
    if (off) { ulog("updates off (%s), version %s (%s build)", off, FIFA98_VERSION, kind); return UPD_OFF; }

    char tag[32], url[1024], sha[65], csum_url[512];
    if (!latest_release(tag, url, sha, csum_url, sizeof csum_url)) return UPD_FAILED;
    if (version_cmp(tag, FIFA98_VERSION) <= 0) { ulog("up to date (%s, latest %s, %s build)", FIFA98_VERSION, tag, kind); return UPD_CURRENT; }
    if (!url[0]) { ulog("release %s has no FIFA98.exe", tag); return UPD_FAILED; }
    if (!csum_url[0]) { ulog("release %s has no checksums.txt: not updating", tag); return UPD_FAILED; }
    char csum_sha[65];
    if (!fetch_checksums(csum_url, "FIFA98.exe", csum_sha)) return UPD_FAILED;

    ulog("updating %s -> %s (%s build)", FIFA98_VERSION, tag, kind);
    char note[96]; snprintf(note, sizeof note, "FIFA 98 Online: updating to %s ...", tag);
    busy(note);
    DWORD n = 0;
    uint8_t *px = download_patch(url, sha, csum_sha, &n);
    if (!px) { busy_end(); return UPD_FAILED; }
    int ok, staged = 0;
    const char *vtag = tag[0] == 'v' ? tag + 1 : tag;
    char cpath[MAX_PATH]; snprintf(cpath, sizeof cpath, "%s\\cache\\update\\%s\\FIFA98.exe", g_saves, vtag);
    if (g_ft.mode == PAK_PATCH) {
        HANDLE f = CreateFileA(neu, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        DWORD w = 0;
        ok = f != INVALID_HANDLE_VALUE && WriteFile(f, px, n, &w, NULL) && w == n;
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        if (!ok) {   // read-only folder: stage in My Games\FIFA 98\cache\update\<version>
            DWORD err = GetLastError();
            DeleteFileA(neu);
            mkdirs(cpath);
            f = CreateFileA(cpath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
            w = 0;
            ok = f != INVALID_HANDLE_VALUE && WriteFile(f, px, n, &w, NULL) && w == n;
            if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
            if (ok) { staged = 1; ulog("cannot write next to FIFA98.exe (error %lu): staged in %s", err, cpath); }
            else { ulog("cannot write next to FIFA98.exe (error %lu) or to %s (error %lu)", err, cpath, GetLastError()); DeleteFileA(cpath); }
        }
    } else {
        ok = full_rewrite(px, n, neu);
        if (!ok) {   // read-only folder: build the new full exe in My Games\FIFA 98\cache\update\<version>
            mkdirs(cpath);
            ok = full_rewrite(px, n, cpath);
            if (ok) { staged = 1; ulog("staged full update in %s", cpath); }
        }
    }
    free(px);
    if (!ok) { busy_end(); return UPD_FAILED; }
    if (staged) {
        busy_end();
        if (g_update_only) {
            snprintf(g_new_version, sizeof g_new_version, "%s", vtag);
            ulog("staged update %s in %s (FIFA98.exe folder is read-only)", tag, cpath);
            return UPD_UPDATED;
        }
        ulog("starting staged update %s from %s", tag, cpath);
        if (launch_cached(cpath, tag, cmd, 0)) return UPD_UPDATED;   // exits on success
        return UPD_FAILED;
    }
    CloseHandle(g_pak); g_pak = INVALID_HANDLE_VALUE;   // the exe is renamed now
    int r = swap_in(neu, tag, cmd);
    busy_end();
    return r;
}

// ---------------------------------------------------------------- command line

// next token of a command line ("quoted text" allowed); returns NULL at the end
static const char *next_arg(const char *s, char *out, size_t n, const char **start)
{
    while (*s == ' ' || *s == '\t') s++;
    if (!*s) return NULL;
    if (start) *start = s;
    size_t k = 0; int q = 0;
    for (; *s && (q || (*s != ' ' && *s != '\t')); s++) {
        if (*s == '"') { q = !q; continue; }
        if (k + 1 < n) out[k++] = *s;
    }
    out[k] = 0;
    return s;
}

static int is_opt(const char *a, const char *name)    // "-name" or "--name"
{
    if (a[0] == '-' && a[1] == '-') a++;
    return !_stricmp(a, name);
}

// set "Key = value" in a small config text (line based); returns the (re)allocated buffer
static char *conf_set_value(char *t, DWORD *n, const char *key, const char *val)
{
    size_t klen = strlen(key), vlen = strlen(val);
    char *p = t;
    while (p && *p) {
        char *line = p;
        while (*line == ' ' || *line == '\t') line++;
        if (!_strnicmp(line, key, klen) && (line[klen] == ' ' || line[klen] == '\t' || line[klen] == '=')) {
            char *q = line + klen;
            while (*q == ' ' || *q == '\t') q++;
            if (*q == '=') {
                q++;
                while (*q == ' ' || *q == '\t') q++;
                char *e = q; while (*e && *e != '\r' && *e != '\n') e++;
                size_t oldlen = (size_t)(e - q);
                if (oldlen != vlen || memcmp(q, val, vlen)) {
                    size_t off = (size_t)(q - t), tail = *n - (size_t)(e - t);
                    char *nt = realloc(t, *n - oldlen + vlen + 1);
                    if (!nt) return t;
                    memmove(nt + off + vlen, nt + off + oldlen, tail + 1);
                    memcpy(nt + off, val, vlen);
                    *n = (DWORD)(*n - oldlen + vlen);
                    return nt;
                }
                return t;
            }
        }
        p = strchr(p, '\n');
        if (p) p++;
    }
    return t;
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    (void)inst; (void)prev; (void)show;
    GetModuleFileNameA(NULL, g_self, sizeof g_self);
    snprintf(g_dir, sizeof g_dir, "%s", g_self);
    *strrchr(g_dir, '\\') = 0;
    // EA files of a patch build live in g_dir; when this exe was started from the update cache,
    // the older exe next to the game passed that folder in FIFA98_BASEDIR
    snprintf(g_base, sizeof g_base, "%s", g_dir);
    { char bd[MAX_PATH]; DWORD ba;
      if (GetEnvironmentVariableA("FIFA98_BASEDIR", bd, sizeof bd) && bd[0] &&
          (ba = GetFileAttributesA(bd)) != INVALID_FILE_ATTRIBUTES && (ba & FILE_ATTRIBUTE_DIRECTORY))
          snprintf(g_base, sizeof g_base, "%s", bd); }
    open_pak();

    char docs[MAX_PATH];
    // test hook: FIFA98_DOCS redirects Documents to an isolated folder (mod\test\update-test.ps1)
    if (!(GetEnvironmentVariableA("FIFA98_DOCS", docs, sizeof docs) && docs[0]))
        if (SHGetFolderPathA(NULL, CSIDL_PERSONAL | CSIDL_FLAG_CREATE, NULL, 0, docs) != S_OK) die("Cannot find the Documents folder.");
    snprintf(g_saves, sizeof g_saves, "%s\\My Games\\FIFA 98", docs);
    char logs[MAX_PATH]; snprintf(logs, sizeof logs, "%s\\logs", g_saves);
    char probe[MAX_PATH]; snprintf(probe, sizeof probe, "%s\\x", logs); mkdirs(probe);

    // launcher options are taken out; the rest goes to the game
    char args[1024] = "", a[256];
    int windowed = 0, noupdate = 0;
    const char *host = NULL, *join = NULL, *who = NULL, *name = NULL;
    static char v_host[64], v_join[128], v_who[16], v_name[128];
    for (const char *s = cmd ? cmd : "", *at; (s = next_arg(s, a, sizeof a, &at)); ) {
        char *val = NULL; size_t vn = 0;
        if (is_opt(a, "-window")) windowed = 1;
        else if (is_opt(a, "-noupdate")) noupdate = 1;
        else if (is_opt(a, "-update-only")) g_update_only = 1;
        else if (is_opt(a, "-host")) { val = v_host; vn = sizeof v_host; host = v_host; }
        else if (is_opt(a, "-join")) { val = v_join; vn = sizeof v_join; join = v_join; }
        else if (is_opt(a, "-who")) { val = v_who; vn = sizeof v_who; who = v_who; }
        else if (is_opt(a, "-name")) { val = v_name; vn = sizeof v_name; name = v_name; }
        else if (is_opt(a, "-password")) { static char pw[128]; val = pw; vn = sizeof pw; }   // FIFA 98 games have no password: ignored, never logged
        else if (strlen(args) + (s - at) + 2 < sizeof args) { strncat(args, at, s - at); strcat(args, " "); }
        if (val) {
            const char *t = next_arg(s, val, vn, NULL);
            if (t && val[0] != '-') s = t; else val[0] = 0;   // a missing value: the option is ignored
        }
    }

    // version.txt: the version of this FIFA98.exe (read by launchers such as TwoFly)
    char vf[MAX_PATH]; snprintf(vf, sizeof vf, "%s\\version.txt", g_saves);
    FILE *vfile;

    char lp[MAX_PATH]; snprintf(lp, sizeof lp, "%s\\update.log", logs);
    // both builds update themselves (see self_update)
    g_ulog = fopen(lp, "a");
    int r;
    char cver[32], ctag[32], cpath[MAX_PATH];
    if (find_cached_update(cver, sizeof cver, cpath, sizeof cpath, ctag, sizeof ctag)) {
        ulog("cached update %s found at %s (this exe is %s)", cver, cpath, FIFA98_VERSION);
        int pr = promote_cached(cpath, ctag, cmd);   // folder writable again: put it in place
        if (pr == UPD_UPDATED) {
            r = UPD_UPDATED;                         // --update-only path; normal start already relaunched
        } else {
            if (g_pak == INVALID_HANDLE_VALUE) open_pak();
            ulog("using cached update %s (FIFA98.exe folder is read-only)", cver);
            launch_cached(cpath, ctag, cmd, g_update_only);   // exits on success (waits for --update-only)
            r = self_update(cmd, noupdate);                    // only reached when the cached exe cannot start
        }
    } else r = self_update(cmd, noupdate);
    if (g_update_only) {
        if ((vfile = fopen(vf, "w"))) { fprintf(vfile, "%s\n", r == UPD_UPDATED ? g_new_version : FIFA98_VERSION); fclose(vfile); }
        ulog("--update-only: exit %d", r == UPD_UPDATED ? 0 : r);
        if (g_ulog) fclose(g_ulog);
        return r == UPD_UPDATED ? 0 : r;
    }
    if (g_ulog) { fclose(g_ulog); g_ulog = NULL; }
    if (g_pak == INVALID_HANDLE_VALUE) open_pak();   // swapped in, but the new exe did not start: use it here
    if ((vfile = fopen(vf, "w"))) { fprintf(vfile, "%s\n", FIFA98_VERSION); fclose(vfile); }

    char temp[MAX_PATH]; GetTempPathA(sizeof temp, temp);
    clean_old_runs(temp);
    snprintf(g_run, sizeof g_run, "%sFIFA98-run-%lu", temp, GetCurrentProcessId());
    CreateDirectoryA(g_run, NULL);

    for (uint32_t i = 0; i < g_ft.count; i++) {
        if (!(g_ent[i].flags & PAK_EXTRACT)) continue;
        DWORD n; uint8_t *b = entry_bytes(i, &n);
        char p[MAX_PATH]; snprintf(p, sizeof p, "%s\\%s", g_run, g_name[i]);
        write_file(p, b, n);
        free(b);
    }
    CloseHandle(g_pak);

    // dgVoodoo.conf in the run folder: "-window" sets FullScreenMode = false. FPSLimit stays 0:
    // the dynamic pacer in fifa98net.dll is the frame limiter (it follows the refresh of the monitor
    // under the game window, including a refresh change while playing; a static dgVoodoo FPSLimit
    // cannot follow that). Test hook FIFA98_DGV_FPS=<hz> writes FPSLimit, to measure dgVoodoo's own limiter.
    if (windowed || GetEnvironmentVariableA("FIFA98_DGV_FPS", 0, 0)) {
        char conf[MAX_PATH]; snprintf(conf, sizeof conf, "%s\\dgVoodoo.conf", g_run);
        DWORD n; uint8_t *b = read_file(conf, &n);
        if (b) {
            char *t = realloc(b, n + 2); t[n] = 0;
            if (windowed) t = conf_set_value(t, &n, "FullScreenMode", "false");
            char ov[32];
            if (GetEnvironmentVariableA("FIFA98_DGV_FPS", ov, sizeof ov) && ov[0]) t = conf_set_value(t, &n, "FPSLimit", ov);
            write_file(conf, t, n);
            free(t);
        }
    }

    SetEnvironmentVariableA("FIFA98_PAK", g_self);
    SetEnvironmentVariableA("FIFA98_RUN", g_run);
    SetEnvironmentVariableA("FIFA98_SAVES", g_saves);
    SetEnvironmentVariableA("FIFA98_DATA", g_ft.mode == PAK_PATCH ? g_base : NULL);
    SetEnvironmentVariableA("FIFA98_LOGS", logs);
    // -host / -join / -who / -name: carried out by fifa98net.dll in the game's own menus
    SetEnvironmentVariableA("FIFA98_HOST", host && *host ? host : NULL);
    SetEnvironmentVariableA("FIFA98_JOIN", join && *join ? join : NULL);
    SetEnvironmentVariableA("FIFA98_WHO", who && *who ? who : NULL);
    SetEnvironmentVariableA("FIFA98_NAME", name && *name ? name : NULL);

    char exe[MAX_PATH], line[MAX_PATH + sizeof args + 8];
    snprintf(exe, sizeof exe, "%s\\fifartwc.exe", g_run);
    snprintf(line, sizeof line, "\"%s\" %s", exe, args);
    STARTUPINFOA si = { sizeof si }; PROCESS_INFORMATION pi;
    if (!CreateProcessA(exe, line, NULL, NULL, FALSE, 0, NULL, g_run, &si, &pi)) {
        DWORD err = GetLastError(); delete_tree(g_run);
        die("Could not start the game (error %lu).", err);
    }
    CloseHandle(pi.hThread);
    WaitForSingleObject(pi.hProcess, INFINITE);
    CloseHandle(pi.hProcess);
    for (int k = 0; k < 20; k++) {          // files may stay locked for a moment after exit
        delete_tree(g_run);
        if (GetFileAttributesA(g_run) == INVALID_FILE_ATTRIBUTES) break;
        Sleep(250);
    }
    return 0;
}
