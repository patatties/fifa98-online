// vfs.c - game files for FIFA98.exe (single-exe and patch builds); included by fifa98net.c.
//
// FIFA98.exe (mod/launcher) puts only the programs in a temporary run folder and starts the game
// there with these environment variables:
//   FIFA98_PAK    path of FIFA98.exe (the archive, see pak.h)
//   FIFA98_RUN    the run folder (the game's own folder as far as it knows)
//   FIFA98_SAVES  Documents\My Games\FIFA 98 (USER folder: names, options, saves; plus anything written)
//   FIFA98_DATA   patch build: the player's FIFA 98 folder with the original data
// We hook the game's file functions. A path inside the run folder is looked up in this order:
//   1. the saves folder (USER\... always lives there; everything the game writes goes there)
//   2. a real file in the run folder (extracted programs and configs)
//   3. the archive: raw files are read straight from FIFA98.exe; diffs are applied in memory
//   4. the player's FIFA 98 folder (patch build)
// Nothing is written anywhere else, so the game folder stays untouched.

#include "pak.h"
#include <shlwapi.h>

#define VBASE 0x7E000000u               // fake handles: VBASE + index * 4
#define VMAX  256

enum { VO_FREE, VO_REGION, VO_MEM, VO_MAP, VO_FIND };
typedef struct {
    int type;
    uint64_t off; uint32_t size; uint8_t *mem;   // REGION: data at off in the pak; MEM: buffer
    uint32_t pos;
    int find_next; char find_spec[MAX_PATH];     // FIND (only FindFirstFileA is imported by the game)
} vobj;

static struct {
    int on;
    CRITICAL_SECTION cs;
    char run[MAX_PATH], run_short[MAX_PATH], saves[MAX_PATH], data[MAX_PATH];
    size_t run_len, run_short_len;
    HANDLE pak, pakmap;
    pak_footer ft;
    pak_entry *ent; const char **name; int *order; uint8_t **diffmem; int n;
    vobj obj[VMAX];
    struct { void *ret, *base; } views[64];
} V;

static int vf_exists(const char *p) { return GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES; }

static int vf_read_pak(uint64_t off, void *buf, DWORD n)
{
    OVERLAPPED ov = { 0 }; ov.Offset = (DWORD)off; ov.OffsetHigh = (DWORD)(off >> 32);
    DWORD got = 0;
    return ReadFile(V.pak, buf, n, &got, &ov) && got == n;
}

static void vf_mkdirs(const char *path)        // creates the parent folders of path
{
    char p[MAX_PATH]; snprintf(p, sizeof p, "%s", path);
    for (char *s = p + 3; *s; s++) if (*s == '\\') { *s = 0; CreateDirectoryA(p, NULL); *s = '\\'; }
}

static int vf_cmp(const void *a, const void *b) { return strcmp(V.name[*(const int *)a], V.name[*(const int *)b]); }

static int vf_find_entry(const char *rel)
{
    int lo = 0, hi = V.n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2, c = strcmp(V.name[V.order[mid]], rel);
        if (!c) return V.order[mid];
        if (c < 0) lo = mid + 1; else hi = mid - 1;
    }
    return -1;
}

static int vf_dir_in_pak(const char *rel)
{
    size_t n = strlen(rel);
    if (!n) return 1;
    for (int i = 0; i < V.n; i++) if (!strncmp(V.name[i], rel, n) && V.name[i][n] == '\\') return 1;
    return 0;
}

// path -> relative lower-case path if it is inside the run folder
static int vf_rel(const char *in, char *rel)
{
    char full[MAX_PATH];
    if (!in || !GetFullPathNameA(in, sizeof full, full, NULL)) return 0;
    const char *r;
    if (!_strnicmp(full, V.run, V.run_len)) r = full + V.run_len;
    else if (V.run_short_len && !_strnicmp(full, V.run_short, V.run_short_len)) r = full + V.run_short_len;
    else return 0;
    if (*r == '\\') r++;
    size_t k = 0;
    for (; r[k] && k < MAX_PATH - 1; k++) rel[k] = r[k] == '/' ? '\\' : (char)tolower((unsigned char)r[k]);
    rel[k] = 0;
    while (k && rel[k - 1] == '\\') rel[--k] = 0;
    return 1;
}

static void vf_overlay(const char *rel, char *out)
{
    const char *r = !strcmp(rel, "user") ? "" : !strncmp(rel, "user\\", 5) ? rel + 5 : rel;
    snprintf(out, MAX_PATH, "%s%s%s", V.saves, *r ? "\\" : "", r);
}

static int vf_is_user(const char *rel) { return !strcmp(rel, "user") || !strncmp(rel, "user\\", 5); }

enum { R_PASS, R_PATH, R_ENTRY };
// Decides where a path really is. write: the caller creates or changes the file.
static int vf_resolve(const char *in, int write, char *path, int *entry)
{
    char rel[MAX_PATH], ov[MAX_PATH];
    if (!V.on || !vf_rel(in, rel)) return R_PASS;
    vf_overlay(rel, ov);
    if (write || vf_is_user(rel) || vf_exists(ov)) { strcpy(path, ov); return R_PATH; }
    if (vf_exists(in)) return R_PASS;
    int e = vf_find_entry(rel);
    if (e >= 0 && V.ent[e].kind != PAK_ORIG) { *entry = e; return R_ENTRY; }
    if (V.data[0]) {
        snprintf(path, MAX_PATH, "%s\\%s", V.data, rel);
        static int shown;
        if (shown < 40 && strncmp(rel, "audio", 5) && strncmp(rel, "video", 5) && strncmp(rel, "ingame", 6)) { shown++; logf("vfs: %s from the FIFA 98 folder", rel); }
        return R_PATH;
    }
    return R_PASS;
}

// in-memory content of a PAK_DIFF entry: the player's original + our changes (cached)
static uint8_t *vf_diff_content(int e)
{
    if (V.diffmem[e]) return V.diffmem[e];
    pak_entry *pe = &V.ent[e];
    char path[MAX_PATH]; snprintf(path, sizeof path, "%s\\%s", V.data, V.name[e]);
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) { logf("vfs: %s missing in the FIFA 98 folder", V.name[e]); return NULL; }
    DWORD n = GetFileSize(f, NULL), got = 0;
    uint8_t *buf = malloc(n ? n : 1);
    ReadFile(f, buf, n, &got, NULL); CloseHandle(f);
    if ((pe->flags & PAK_REFPACK) && pak_is_refpack(buf, n)) {
        uint32_t un; uint8_t *u = pak_unrefpack(buf, n, &un); free(buf);
        if (!u) return NULL;
        buf = u; n = un;
    }
    uint32_t crc = pak_crc32(buf, n);
    if (n == pe->size && crc == pe->result_crc) { V.diffmem[e] = buf; return buf; }   // already modded
    uint8_t *d = malloc(pe->data_size ? pe->data_size : 1);
    if (n != pe->size || crc != pe->orig_crc || !vf_read_pak(pe->data_off, d, pe->data_size) || !pak_apply_diff(buf, n, d, pe->data_size)) {
        logf("vfs: %s is not the expected version, using it unchanged", V.name[e]);
        free(d); V.diffmem[e] = buf; return buf;
    }
    free(d);
    V.diffmem[e] = buf;
    return buf;
}

static HANDLE vf_new(int type)
{
    for (int i = 0; i < VMAX; i++)
        if (V.obj[i].type == VO_FREE) { memset(&V.obj[i], 0, sizeof V.obj[i]); V.obj[i].type = type; return (HANDLE)(uintptr_t)(VBASE + i * 4); }
    return INVALID_HANDLE_VALUE;
}

static vobj *vf_get(HANDLE h)
{
    uint32_t i = ((uint32_t)(uintptr_t)h - VBASE) / 4;
    if (((uint32_t)(uintptr_t)h - VBASE) % 4 || i >= VMAX || V.obj[i].type == VO_FREE) return NULL;
    return &V.obj[i];
}

static HANDLE vf_open_entry(int e)
{
    EnterCriticalSection(&V.cs);
    HANDLE h = INVALID_HANDLE_VALUE;
    if (V.ent[e].kind == PAK_RAW) {
        h = vf_new(VO_REGION);
        vobj *o = vf_get(h); if (o) { o->off = V.ent[e].data_off; o->size = V.ent[e].size; }
    } else {
        uint8_t *m = vf_diff_content(e);
        if (m) { h = vf_new(VO_MEM); vobj *o = vf_get(h); if (o) { o->mem = m; o->size = V.ent[e].size; } }
    }
    LeaveCriticalSection(&V.cs);
    if (h == INVALID_HANDLE_VALUE) SetLastError(ERROR_FILE_NOT_FOUND);
    return h;
}

// copy-on-write: the game changes a file that exists only in the run folder, pak or game folder
static void vf_copy_to_overlay(const char *in, const char *ov)
{
    char src[MAX_PATH]; int e = -1;
    int r = vf_resolve(in, 0, src, &e);
    if (r == R_PATH && !_stricmp(src, ov)) return;
    vf_mkdirs(ov);
    if (r == R_PASS) { if (vf_exists(in)) CopyFileA(in, ov, TRUE); return; }
    if (r == R_PATH) { if (vf_exists(src)) CopyFileA(src, ov, TRUE); return; }
    HANDLE h = vf_open_entry(e); vobj *o = vf_get(h); if (!o) return;
    uint8_t *buf = malloc(o->size ? o->size : 1);
    if (o->type == VO_MEM) memcpy(buf, o->mem, o->size); else vf_read_pak(o->off, buf, o->size);
    FILE *f = fopen(ov, "wb"); if (f) { fwrite(buf, 1, o->size, f); fclose(f); }
    free(buf); o->type = VO_FREE;
}

// ---- hooks

static HANDLE WINAPI vf_CreateFileA(LPCSTR name, DWORD acc, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD fl, HANDLE tmpl)
{
    int write = (acc & (GENERIC_WRITE | FILE_WRITE_DATA | FILE_APPEND_DATA)) || disp == CREATE_ALWAYS || disp == CREATE_NEW || disp == TRUNCATE_EXISTING;
    char path[MAX_PATH]; int e = -1;
    int r = vf_resolve(name, write, path, &e);
    if (r == R_PATH && write) {
        vf_mkdirs(path);
        if (!vf_exists(path) && (disp == OPEN_EXISTING || disp == OPEN_ALWAYS)) vf_copy_to_overlay(name, path);
    }
    if (r == R_ENTRY) return vf_open_entry(e);
    return CreateFileA(r == R_PATH ? path : name, acc, share, sa, disp, fl, tmpl);
}

static BOOL WINAPI vf_ReadFile(HANDLE h, LPVOID buf, DWORD n, LPDWORD got, LPOVERLAPPED ov)
{
    vobj *o = vf_get(h);
    if (!o) return ReadFile(h, buf, n, got, ov);
    uint32_t pos = ov ? ov->Offset : o->pos;
    DWORD k = pos >= o->size ? 0 : (o->size - pos < n ? o->size - pos : n);
    if (o->type == VO_MEM) memcpy(buf, o->mem + pos, k);
    else if (k && !vf_read_pak(o->off + pos, buf, k)) { if (got) *got = 0; return FALSE; }
    if (!ov) o->pos = pos + k;
    else {                                  // asynchronous read: report it as completed at once
        ov->Internal = 0; ov->InternalHigh = k;
        if (ov->hEvent) SetEvent(ov->hEvent);
    }
    if (got) *got = k;
    return TRUE;
}

static BOOL WINAPI vf_GetOverlappedResult(HANDLE h, LPOVERLAPPED ov, LPDWORD n, BOOL wait)
{
    if (!vf_get(h)) return GetOverlappedResult(h, ov, n, wait);
    *n = (DWORD)ov->InternalHigh;
    return TRUE;
}

static DWORD WINAPI vf_SetFilePointer(HANDLE h, LONG dist, PLONG high, DWORD method)
{
    vobj *o = vf_get(h);
    if (!o) return SetFilePointer(h, dist, high, method);
    int64_t base = method == FILE_BEGIN ? 0 : method == FILE_CURRENT ? o->pos : o->size;
    int64_t d = high ? ((int64_t)*high << 32) | (uint32_t)dist : dist;
    int64_t np = base + d;
    if (np < 0) { SetLastError(ERROR_NEGATIVE_SEEK); return INVALID_SET_FILE_POINTER; }
    o->pos = (uint32_t)np;
    if (high) *high = 0;
    return o->pos;
}

static DWORD WINAPI vf_GetFileSize(HANDLE h, LPDWORD high)
{
    vobj *o = vf_get(h);
    if (!o) return GetFileSize(h, high);
    if (high) *high = 0;
    return o->size;
}

static DWORD WINAPI vf_GetFileType(HANDLE h) { return vf_get(h) ? FILE_TYPE_DISK : GetFileType(h); }

static BOOL WINAPI vf_WriteFile(HANDLE h, LPCVOID buf, DWORD n, LPDWORD done, LPOVERLAPPED ov)
{
    if (vf_get(h)) { SetLastError(ERROR_ACCESS_DENIED); return FALSE; }
    return WriteFile(h, buf, n, done, ov);
}

static BOOL WINAPI vf_CloseHandle(HANDLE h)
{
    vobj *o = vf_get(h);
    if (!o) return CloseHandle(h);
    o->type = VO_FREE;
    return TRUE;
}

static HANDLE WINAPI vf_CreateFileMappingA(HANDLE f, LPSECURITY_ATTRIBUTES sa, DWORD prot, DWORD hi, DWORD lo, LPCSTR name)
{
    vobj *o = vf_get(f);
    if (!o) return CreateFileMappingA(f, sa, prot, hi, lo, name);
    EnterCriticalSection(&V.cs);
    HANDLE m = vf_new(VO_MAP);
    vobj *mo = vf_get(m);
    if (mo) { mo->off = o->off; mo->size = o->size; mo->mem = o->type == VO_MEM ? o->mem : NULL; }
    if (mo && !mo->mem && !V.pakmap) V.pakmap = CreateFileMappingA(V.pak, NULL, PAGE_WRITECOPY, 0, 0, NULL);
    LeaveCriticalSection(&V.cs);
    return m;
}

static LPVOID WINAPI vf_MapViewOfFile(HANDLE m, DWORD acc, DWORD hi, DWORD lo, SIZE_T n)
{
    vobj *o = vf_get(m);
    if (!o) return MapViewOfFile(m, acc, hi, lo, n);
    if (o->mem) return o->mem + lo;
    uint64_t abs = o->off + lo, base = abs & ~(uint64_t)0xFFFF;
    SIZE_T len = (n ? n : o->size - lo) + (SIZE_T)(abs - base);
    uint8_t *p = MapViewOfFile(V.pakmap, FILE_MAP_COPY, (DWORD)(base >> 32), (DWORD)base, len);
    if (!p) return NULL;
    EnterCriticalSection(&V.cs);
    for (int i = 0; i < 64; i++) if (!V.views[i].ret) { V.views[i].ret = p + (abs - base); V.views[i].base = p; break; }
    LeaveCriticalSection(&V.cs);
    return p + (abs - base);
}

static BOOL WINAPI vf_UnmapViewOfFile(LPCVOID p)
{
    EnterCriticalSection(&V.cs);
    for (int i = 0; i < 64; i++)
        if (V.views[i].ret == p) { void *b = V.views[i].base; V.views[i].ret = NULL; LeaveCriticalSection(&V.cs); return UnmapViewOfFile(b); }
    LeaveCriticalSection(&V.cs);
    for (int i = 0; i < V.n; i++)                         // pointers into diff buffers: nothing to unmap
        if (V.diffmem[i] && (const uint8_t *)p >= V.diffmem[i] && (const uint8_t *)p < V.diffmem[i] + V.ent[i].size) return TRUE;
    return UnmapViewOfFile(p);
}

static DWORD WINAPI vf_GetFileAttributesA(LPCSTR name)
{
    char path[MAX_PATH], rel[MAX_PATH]; int e = -1;
    int r = vf_resolve(name, 0, path, &e);
    if (r == R_ENTRY) return FILE_ATTRIBUTE_ARCHIVE;
    DWORD a = GetFileAttributesA(r == R_PATH ? path : name);
    if (a == INVALID_FILE_ATTRIBUTES && V.on && vf_rel(name, rel) && vf_dir_in_pak(rel)) return FILE_ATTRIBUTE_DIRECTORY;
    return a;
}

static BOOL WINAPI vf_SetFileAttributesA(LPCSTR name, DWORD a)
{
    char path[MAX_PATH]; int e = -1;
    int r = vf_resolve(name, 1, path, &e);
    if (r == R_PATH) { if (!vf_exists(path)) vf_copy_to_overlay(name, path); return SetFileAttributesA(path, a); }
    return SetFileAttributesA(name, a);
}

static BOOL WINAPI vf_DeleteFileA(LPCSTR name)
{
    char path[MAX_PATH]; int e = -1;
    return DeleteFileA(vf_resolve(name, 1, path, &e) == R_PATH ? path : name);
}

static BOOL WINAPI vf_MoveFileA(LPCSTR a, LPCSTR b)
{
    char pa[MAX_PATH], pb[MAX_PATH]; int e = -1;
    int ra = vf_resolve(a, 1, pa, &e), rb = vf_resolve(b, 1, pb, &e);
    if (rb == R_PATH) vf_mkdirs(pb);
    return MoveFileA(ra == R_PATH ? pa : a, rb == R_PATH ? pb : b);
}

static BOOL WINAPI vf_CreateDirectoryA(LPCSTR name, LPSECURITY_ATTRIBUTES sa)
{
    char path[MAX_PATH]; int e = -1;
    if (vf_resolve(name, 1, path, &e) == R_PATH) { vf_mkdirs(path); return CreateDirectoryA(path, sa); }
    return CreateDirectoryA(name, sa);
}

static HANDLE WINAPI vf_FindFirstFileA(LPCSTR pattern, LPWIN32_FIND_DATAA fd)
{
    char rel[MAX_PATH], ov[MAX_PATH];
    if (!V.on || !vf_rel(pattern, rel)) return FindFirstFileA(pattern, fd);
    if (vf_is_user(rel)) { vf_overlay(rel, ov); return FindFirstFileA(ov, fd); }
    HANDLE h = FindFirstFileA(pattern, fd);              // real files in the run folder
    if (h != INVALID_HANDLE_VALUE) return h;
    char *slash = strrchr(rel, '\\');
    size_t dl = slash ? (size_t)(slash - rel) : 0;
    const char *spec = slash ? slash + 1 : rel;
    for (int i = 0; i < V.n; i++) {
        const char *n = V.name[i];
        if (strncmp(n, rel, dl) || (dl && n[dl] != '\\') || strchr(n + dl + (dl ? 1 : 0), '\\')) continue;
        if (!PathMatchSpecA(n + dl + (dl ? 1 : 0), spec)) continue;
        memset(fd, 0, sizeof *fd);
        fd->dwFileAttributes = FILE_ATTRIBUTE_ARCHIVE;
        fd->nFileSizeLow = V.ent[i].size;
        snprintf(fd->cFileName, sizeof fd->cFileName, "%s", n + dl + (dl ? 1 : 0));
        EnterCriticalSection(&V.cs);
        HANDLE fh = vf_new(VO_FIND);
        LeaveCriticalSection(&V.cs);
        return fh;
    }
    if (V.data[0]) { char p[MAX_PATH]; snprintf(p, sizeof p, "%s\\%s", V.data, rel); return FindFirstFileA(p, fd); }
    SetLastError(ERROR_FILE_NOT_FOUND);
    return INVALID_HANDLE_VALUE;
}

static BOOL WINAPI vf_FindClose(HANDLE h)
{
    vobj *o = vf_get(h);
    if (!o) return FindClose(h);
    o->type = VO_FREE;
    return TRUE;
}

static void vf_hook_module(HMODULE m);

static HMODULE WINAPI vf_LoadLibraryA(LPCSTR name)
{
    HMODULE m = LoadLibraryA(name);
    char path[MAX_PATH];
    if (m && V.on && GetModuleFileNameA(m, path, sizeof path) && !_strnicmp(path, V.run, V.run_len)) vf_hook_module(m);
    return m;
}

static const struct { const char *name; void *fn; } VF_HOOKS[] = {
    { "CreateFileA", vf_CreateFileA }, { "ReadFile", vf_ReadFile }, { "WriteFile", vf_WriteFile },
    { "SetFilePointer", vf_SetFilePointer }, { "GetFileSize", vf_GetFileSize }, { "GetFileType", vf_GetFileType },
    { "CloseHandle", vf_CloseHandle }, { "CreateFileMappingA", vf_CreateFileMappingA },
    { "MapViewOfFile", vf_MapViewOfFile }, { "UnmapViewOfFile", vf_UnmapViewOfFile },
    { "GetFileAttributesA", vf_GetFileAttributesA }, { "SetFileAttributesA", vf_SetFileAttributesA },
    { "DeleteFileA", vf_DeleteFileA }, { "MoveFileA", vf_MoveFileA }, { "CreateDirectoryA", vf_CreateDirectoryA },
    { "FindFirstFileA", vf_FindFirstFileA }, { "FindClose", vf_FindClose }, { "LoadLibraryA", vf_LoadLibraryA },
    { "GetOverlappedResult", vf_GetOverlappedResult },
};

// replaces the kernel32 imports of a module (by name) with the hooks above
static void vf_hook_module(HMODULE m)
{
    uint8_t *b = (uint8_t *)m;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(b + ((IMAGE_DOS_HEADER *)b)->e_lfanew);
    IMAGE_DATA_DIRECTORY dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dd.VirtualAddress) return;
    // match the already resolved IAT entries against the real addresses (works without import names,
    // e.g. for dgVoodoo's dlls, and for kernel32 functions forwarded to kernelbase)
    enum { NH = sizeof VF_HOOKS / sizeof VF_HOOKS[0] };
    static void *real[NH];
    HMODULE k32 = GetModuleHandleA("kernel32.dll");
    for (int k = 0; k < NH; k++) if (!real[k]) real[k] = (void *)GetProcAddress(k32, VF_HOOKS[k].name);
    int hooked = 0;
    for (IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)(b + dd.VirtualAddress); d->Name; d++) {
        for (void **iat = (void **)(b + d->FirstThunk); *iat; iat++)
            for (int k = 0; k < NH; k++)
                if (*iat == real[k]) { patch_bytes((uintptr_t)iat, &VF_HOOKS[k].fn, 4); hooked++; break; }
    }
    char path[MAX_PATH]; GetModuleFileNameA(m, path, sizeof path);
    logf("vfs: %d file functions of %s go through the archive", hooked, strrchr(path, '\\') ? strrchr(path, '\\') + 1 : path);
}

// Called from DllMain before the game starts. Returns 1 when running from FIFA98.exe.
static int vfs_init(void)
{
    char pakpath[MAX_PATH];
    if (!GetEnvironmentVariableA("FIFA98_PAK", pakpath, sizeof pakpath) ||
        !GetEnvironmentVariableA("FIFA98_RUN", V.run, sizeof V.run) ||
        !GetEnvironmentVariableA("FIFA98_SAVES", V.saves, sizeof V.saves)) return 0;
    if (!GetEnvironmentVariableA("FIFA98_DATA", V.data, sizeof V.data)) V.data[0] = 0;
    InitializeCriticalSection(&V.cs);
    V.run_len = strlen(V.run);
    if (GetShortPathNameA(V.run, V.run_short, sizeof V.run_short)) V.run_short_len = strlen(V.run_short);
    V.pak = CreateFileA(pakpath, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_RANDOM_ACCESS, NULL);
    if (V.pak == INVALID_HANDLE_VALUE) return 0;
    LARGE_INTEGER sz; GetFileSizeEx(V.pak, &sz);
    if (!vf_read_pak(sz.QuadPart - sizeof V.ft, &V.ft, sizeof V.ft) || memcmp(V.ft.magic, PAK_MAGIC, 8)) return 0;
    V.n = V.ft.count;
    V.ent = malloc(V.n * sizeof *V.ent); V.name = malloc(V.n * sizeof *V.name);
    V.order = malloc(V.n * sizeof *V.order); V.diffmem = calloc(V.n, sizeof *V.diffmem);
    if (!vf_read_pak(V.ft.entries, V.ent, V.n * sizeof *V.ent)) return 0;
    uint32_t first = V.ent[0].name_off;
    uint32_t len = (uint32_t)(V.ft.entries - first);
    char *names = malloc(len);
    if (!vf_read_pak(first, names, len)) return 0;
    for (int i = 0; i < V.n; i++) {
        char *s = malloc(V.ent[i].name_len + 1);
        memcpy(s, names + (V.ent[i].name_off - first), V.ent[i].name_len); s[V.ent[i].name_len] = 0;
        V.name[i] = s; V.order[i] = i;
    }
    free(names);
    qsort(V.order, V.n, sizeof *V.order, vf_cmp);
    V.on = 1;
    vf_hook_module(GetModuleHandleA(NULL));
    logf("vfs: %s build, %d files, saves in %s%s%s", V.ft.mode == PAK_FULL ? "single-exe" : "patch", V.n, V.saves,
         V.data[0] ? ", game data in " : "", V.data);
    return 1;
}
