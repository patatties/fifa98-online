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
//   --update-only           update (patch build), then exit: 0 up to date/updated, 1 failed, 2 updates off
//   -host lan|steam         straight to a hosted game's lobby (-who all|friends: who may join over Steam)
//   -join lan:<ip>          straight into the lobby of the game at that address
//   -join steam:<id>        ... of a Steam host (account id or lobby id, SteamID64)
//   -name <name>            player name for this session

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#include <winhttp.h>
#include <stdio.h>
#include <stdarg.h>
#include "../net/pak.h"

static char g_self[MAX_PATH], g_dir[MAX_PATH], g_run[MAX_PATH], g_saves[MAX_PATH];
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
    char orig[MAX_PATH]; snprintf(orig, sizeof orig, "%s\\%s", g_dir, g_name[i]);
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

// ---------------------------------------------------------------- self-update (patch build)
// Every start asks GitHub for the latest release. A newer FIFA98.exe is downloaded next to this one,
// checked (it must carry a game archive), swapped in (a running exe may be renamed) and started with
// the same command line. Offline or no write access: the game just starts. "-noupdate" skips it.

#define STR2(x) #x
#define STR(x) STR2(x)
#ifdef FIFA98_VERSION_RAW
#define FIFA98_VERSION STR(FIFA98_VERSION_RAW)   // from mod/VERSION (build.ps1)
#else
#define FIFA98_VERSION "0.0.0"
#endif
#define UPDATE_API L"/repos/patatties/fifa98-online/releases/latest"

static void ulog(const char *fmt, ...)
{
    if (!g_ulog) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(g_ulog, "%04d-%02d-%02d %02d:%02d:%02d ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    va_list ap; va_start(ap, fmt); vfprintf(g_ulog, fmt, ap); va_end(ap);
    fputc('\n', g_ulog); fflush(g_ulog);
}

// GET an https URL; returns malloc'ed body (0-terminated) or NULL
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
    if (c) r = WinHttpOpenRequest(c, L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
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

enum { UPD_CURRENT, UPD_FAILED, UPD_OFF, UPD_UPDATED };
static char g_new_version[32];

static int self_update(LPSTR cmd, int noupdate)
{
    char old[MAX_PATH]; snprintf(old, sizeof old, "%s.old", g_self);
    for (int k = 0; k < 10 && GetFileAttributesA(old) != INVALID_FILE_ATTRIBUTES && !DeleteFileA(old); k++) Sleep(200);
    if (noupdate) { ulog("updates off (-noupdate), version %s", FIFA98_VERSION); return UPD_OFF; }

    DWORD n = 0;
    char *json = (char *)https_get(L"https://api.github.com" UPDATE_API, &n, 2500);
    if (!json) { ulog("update check: no answer (offline?), version %s", FIFA98_VERSION); return UPD_FAILED; }
    char tag[32] = "", url[1024] = "";
    const char *asset = strstr(json, "\"browser_download_url\"");
    for (; asset; asset = strstr(asset + 1, "\"browser_download_url\""))
        if (json_str(asset, "browser_download_url", url, sizeof url) && strstr(url, "/FIFA98.exe")) break;
    json_str(json, "tag_name", tag, sizeof tag);
    free(json);
    if (!tag[0]) { ulog("update check: unexpected answer, version %s", FIFA98_VERSION); return UPD_FAILED; }
    if (!asset || version_cmp(tag, FIFA98_VERSION) <= 0) { ulog("up to date (%s, latest %s)", FIFA98_VERSION, tag); return UPD_CURRENT; }

    ulog("updating %s -> %s", FIFA98_VERSION, tag);
    wchar_t wurl[1024]; MultiByteToWideChar(CP_UTF8, 0, url, -1, wurl, 1024);
    uint8_t *exe = https_get(wurl, &n, 15000);
    pak_footer ft;
    if (!exe || n < 4096 || n > 64u << 20 || (memcpy(&ft, exe + n - sizeof ft, sizeof ft), memcmp(ft.magic, PAK_MAGIC, 8)) || ft.mode != PAK_PATCH) {
        ulog("download failed or not a FIFA98.exe (%lu bytes)", (unsigned long)n); free(exe); return UPD_FAILED;
    }
    char neu[MAX_PATH]; snprintf(neu, sizeof neu, "%s.new", g_self);
    HANDLE f = CreateFileA(neu, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) { ulog("cannot write next to FIFA98.exe (error %lu)", GetLastError()); free(exe); return UPD_FAILED; }
    DWORD w; WriteFile(f, exe, n, &w, NULL); CloseHandle(f); free(exe);
    if (w != n || !MoveFileExA(g_self, old, MOVEFILE_REPLACE_EXISTING) || !MoveFileExA(neu, g_self, MOVEFILE_REPLACE_EXISTING)) {
        ulog("could not swap in the new version (error %lu)", GetLastError());
        if (GetFileAttributesA(g_self) == INVALID_FILE_ATTRIBUTES) MoveFileA(old, g_self);
        DeleteFileA(neu);
        return UPD_FAILED;
    }
    snprintf(g_new_version, sizeof g_new_version, "%s", tag[0] == 'v' ? tag + 1 : tag);
    if (g_update_only) { ulog("updated to %s", tag); return UPD_UPDATED; }
    char line[MAX_PATH * 2]; snprintf(line, sizeof line, "\"%s\" %s", g_self, cmd ? cmd : "");
    STARTUPINFOA si = { sizeof si }; PROCESS_INFORMATION pi;
    if (CreateProcessA(g_self, line, NULL, NULL, FALSE, 0, NULL, g_dir, &si, &pi)) {
        ulog("started %s", tag);
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        ExitProcess(0);
    }
    ulog("could not start the new version (error %lu)", GetLastError());
    return UPD_UPDATED;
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

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    (void)inst; (void)prev; (void)show;
    GetModuleFileNameA(NULL, g_self, sizeof g_self);
    snprintf(g_dir, sizeof g_dir, "%s", g_self);
    *strrchr(g_dir, '\\') = 0;
    open_pak();

    char docs[MAX_PATH];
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
    if (g_ft.mode == PAK_PATCH) {          // only the release (patch build) updates itself
        g_ulog = fopen(lp, "a");
        CloseHandle(g_pak); g_pak = INVALID_HANDLE_VALUE;   // the exe may be renamed now
        int r = self_update(cmd, noupdate);
        if (g_update_only) {
            if ((vfile = fopen(vf, "w"))) { fprintf(vfile, "%s\n", r == UPD_UPDATED ? g_new_version : FIFA98_VERSION); fclose(vfile); }
            ulog("--update-only: exit %d", r == UPD_UPDATED ? 0 : r);
            if (g_ulog) fclose(g_ulog);
            return r == UPD_UPDATED ? 0 : r;
        }
        if (g_ulog) { fclose(g_ulog); g_ulog = NULL; }
        g_pak = CreateFileA(g_self, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    } else if (g_update_only) {            // the full build does not update itself
        g_ulog = fopen(lp, "a");
        ulog("--update-only: updates are off (full build, version %s), exit 2", FIFA98_VERSION);
        if (g_ulog) fclose(g_ulog);
        if ((vfile = fopen(vf, "w"))) { fprintf(vfile, "%s\n", FIFA98_VERSION); fclose(vfile); }
        return 2;
    }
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

    // "-window": play in a window (dgVoodoo FullScreenMode = false)
    if (windowed) {
        char conf[MAX_PATH]; snprintf(conf, sizeof conf, "%s\\dgVoodoo.conf", g_run);
        DWORD n; uint8_t *b = read_file(conf, &n);
        if (b) {
            char *t = realloc(b, n + 2); t[n] = 0;      // room for "true" -> "false"
            char *k = strstr(t, "\nFullScreenMode");     // the setting itself, at the start of a line
            if (k) k++;
            char *v = k ? strstr(k, "true") : NULL;
            if (v && !memchr(k, '\n', v - k)) { memmove(v + 5, v + 4, n - (v + 4 - t) + 1); memcpy(v, "false", 5); n += 1; }
            write_file(conf, t, n);
            free(t);
        }
    }

    SetEnvironmentVariableA("FIFA98_PAK", g_self);
    SetEnvironmentVariableA("FIFA98_RUN", g_run);
    SetEnvironmentVariableA("FIFA98_SAVES", g_saves);
    SetEnvironmentVariableA("FIFA98_DATA", g_ft.mode == PAK_PATCH ? g_dir : NULL);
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
