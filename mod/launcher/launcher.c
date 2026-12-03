// FIFA98.exe - starts FIFA: Road to World Cup 98 with the mod.
//
// Single-exe build: the whole game is inside this exe. Patch build: put this exe next to the
// original fifartwc.exe; the installation is used read-only and stays untouched.
// The launcher writes only the programs (exe, dlls, configs: a few MB) to a temporary run folder,
// starts the game there and removes the folder afterwards. fifa98net.dll (in the game) reads all
// other files straight from this exe or from the FIFA 98 folder (mod/net/vfs.c). Saves, options
// and the log go to Documents\My Games\FIFA 98.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdarg.h>
#include "../net/pak.h"

static char g_self[MAX_PATH], g_dir[MAX_PATH], g_run[MAX_PATH], g_saves[MAX_PATH];
static HANDLE g_pak;
static pak_footer g_ft;
static pak_entry *g_ent;
static char **g_name;

static void die(const char *fmt, ...)
{
    char msg[1024]; va_list ap; va_start(ap, fmt); vsnprintf(msg, sizeof msg, fmt, ap); va_end(ap);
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
    char probe[MAX_PATH]; snprintf(probe, sizeof probe, "%s\\x", g_saves); mkdirs(probe);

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

    // "-window": play in a window (dgVoodoo FullScreenMode = false); removed from the game's command line
    char args[MAX_PATH] = "";
    int windowed = 0;
    for (const char *s = cmd ? cmd : ""; *s; ) {
        while (*s == ' ') s++;
        const char *e = s; while (*e && *e != ' ') e++;
        if (e - s == 7 && !_strnicmp(s, "-window", 7)) windowed = 1;
        else if (e > s && strlen(args) + (e - s) + 2 < sizeof args) { strncat(args, s, e - s); strcat(args, " "); }
        s = e;
    }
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

    char exe[MAX_PATH], line[MAX_PATH * 2];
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
