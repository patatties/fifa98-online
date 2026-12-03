// pak.h - the FIFA98.exe archive ("pak"), shared by the launcher and fifa98net.dll.
//
// FIFA98.exe = launcher PE + pak appended at the end:
//   [file data ...][name strings][entries][footer]
// footer (24 bytes): "F98PAK01", u64 entries offset, u32 entry count, u32 mode (PAK_FULL / PAK_PATCH)
// All offsets are from the start of FIFA98.exe.
//
// Entry kinds:
//   PAK_RAW   the file itself (our own files; in a full build also every game file)
//   PAK_DIFF  same-size byte changes to the player's original file (patch build: exe, texts, title),
//             data = runs of [u32 offset][u32 length][bytes]; checked by CRC before and after
//   PAK_ORIG  "take the player's original file" (patch build: EA binaries the launcher must copy)
// Flag PAK_EXTRACT: the launcher puts this file in the run folder (exe, dlls, configs);
// everything else is served to the game by fifa98net.dll straight from the pak or the game folder.
// Flag PAK_REFPACK: the original is RefPack-compressed; the diff applies to the unpacked bytes.

#pragma once
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

#define PAK_MAGIC   "F98PAK01"
#define PAK_FULL    0
#define PAK_PATCH   1
enum { PAK_RAW = 0, PAK_DIFF = 1, PAK_ORIG = 2 };
#define PAK_EXTRACT 1
#define PAK_REFPACK 2

#pragma pack(push, 1)
typedef struct {
    uint32_t name_off;      // offset of the name (relative path, lower case, '\\'), from file start
    uint16_t name_len;
    uint8_t kind, flags;
    uint64_t data_off;
    uint32_t data_size;     // bytes in the pak
    uint32_t size;          // resulting file size
    uint32_t orig_crc;      // DIFF: CRC32 of the original (unpacked) file
    uint32_t result_crc;    // CRC32 of the resulting file
} pak_entry;

typedef struct { char magic[8]; uint64_t entries; uint32_t count, mode; } pak_footer;
#pragma pack(pop)

static inline uint32_t pak_crc32(const uint8_t *p, size_t n)
{
    static uint32_t tab[256];
    if (!tab[1]) for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; tab[i] = c; }
    uint32_t c = 0xFFFFFFFFu;
    while (n--) c = tab[(c ^ *p++) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

static inline int pak_is_refpack(const uint8_t *s, size_t n) { return n > 5 && s[1] == 0xFB && (s[0] & 0x3E) == 0x10; }

// EA RefPack (QFS) decompression; returns malloc'ed buffer or NULL
static inline uint8_t *pak_unrefpack(const uint8_t *s, size_t n, uint32_t *out_size)
{
    size_t i = 2; int big = s[0] & 0x80, szlen = big ? 4 : 3;
    if (s[0] & 0x01) i += szlen;
    uint32_t size = 0; for (int k = 0; k < szlen; k++) size = size << 8 | s[i++];
    uint8_t *o = malloc(size ? size : 1); if (!o) return NULL;
    uint32_t op = 0;
    while (i < n) {
        uint32_t b0 = s[i], plain, len = 0, off = 0;
        if (b0 < 0x80) { uint32_t b1 = s[i + 1]; i += 2; plain = b0 & 3; len = ((b0 & 0x1C) >> 2) + 3; off = ((b0 & 0x60) << 3) + b1 + 1; }
        else if (b0 < 0xC0) { uint32_t b1 = s[i + 1], b2 = s[i + 2]; i += 3; plain = b1 >> 6; len = (b0 & 0x3F) + 4; off = ((b1 & 0x3F) << 8) + b2 + 1; }
        else if (b0 < 0xE0) { uint32_t b1 = s[i + 1], b2 = s[i + 2], b3 = s[i + 3]; i += 4; plain = b0 & 3; len = ((b0 & 0x0C) << 6) + b3 + 5; off = ((b0 & 0x10) << 12) + (b1 << 8) + b2 + 1; }
        else if (b0 < 0xFC) { i++; plain = ((b0 & 0x1F) << 2) + 4; }
        else { i++; plain = b0 & 3; if (op + plain > size) break; memcpy(o + op, s + i, plain); op += plain; break; }
        if (op + plain + len > size || off > op + plain) { free(o); return NULL; }
        memcpy(o + op, s + i, plain); i += plain; op += plain;
        for (uint32_t k = 0; k < len; k++, op++) o[op] = o[op - off];
    }
    *out_size = op;
    return o;
}

// Applies a PAK_DIFF to buf (size bytes) in place
static inline int pak_apply_diff(uint8_t *buf, uint32_t size, const uint8_t *d, uint32_t n)
{
    uint32_t p = 0;
    while (p + 8 <= n) {
        uint32_t off, len; memcpy(&off, d + p, 4); memcpy(&len, d + p + 4, 4); p += 8;
        if (off + len > size || p + len > n) return 0;
        memcpy(buf + off, d + p, len); p += len;
    }
    return 1;
}
