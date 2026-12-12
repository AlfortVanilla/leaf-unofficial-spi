/* 共通の定義（Susie プラグイン仕様の構造体、読み込みヘルパー、LZ 展開） */
#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;

static u16 rd16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static u32 rd32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }

/* Susie プラグイン仕様の構造体。64bit 版（.sph）は TORO 氏の 64bit 拡張仕様に合わせる */
#pragma pack(push, 1)
typedef struct {
    long left, top;
    long width, height;
    WORD x_density, y_density;
    short colorDepth;
#ifdef _WIN64
    char dummy[2];
#endif
    HLOCAL hInfo;
} SpiPictureInfo;

typedef struct {
    unsigned char method[8];
    ULONG_PTR position;
    ULONG_PTR compsize;
    ULONG_PTR filesize;
    ULONG_PTR timestamp;
    char path[200];
    char filename[200];
    unsigned long crc;
#ifdef _WIN64
    char dummy[4];
#endif
} SpiFileInfo;
#pragma pack(pop)

typedef int (CALLBACK *SpiProgress)(int nNum, int nDenom, LONG_PTR lData);

enum {
    SPI_OK = 0, SPI_NO_FUNCTION = -1, SPI_ABORT = 1, SPI_NOT_SUPPORT = 2, SPI_BROKEN = 3,
    SPI_NO_MEMORY = 4, SPI_MEMORY = 5, SPI_FILE_READ = 6, SPI_WINDOW = 7, SPI_OTHER = 8,
    SPI_FILE_WRITE = 9, SPI_END_OF_FILE = 10
};

static int set_info(char *buf, int buflen, const char *s) {
    int n = lstrlenA(s);
    if (buflen <= 0) return 0;
    if (n >= buflen) n = buflen - 1;
    memcpy(buf, s, n); buf[n] = 0;
    return n;
}

/* IsSupported の dw は 0xFFFF 以下ならファイルハンドル、それ以外は先頭 2KB のメモリ */
static size_t read_head(void *dw, u8 *head, size_t n) {
    if (((ULONG_PTR)dw & ~(ULONG_PTR)0xFFFF) == 0) {
        DWORD got = 0;
        if (!ReadFile((HANDLE)dw, head, (DWORD)n, &got, NULL)) return 0;
        return got;
    }
    memcpy(head, dw, n);
    return n;
}

static int ext_is(const char *name, const char *ext) {
    const char *dot = name ? strrchr(name, '.') : NULL;
    return dot && lstrcmpiA(dot + 1, ext) == 0;
}

/* 入力（ファイルかメモリ）。ファイルのときは base が書庫の始まり */
typedef struct {
    HANDLE h;
    const u8 *mem;
    u64 base, size;
} Src;

static int src_open(Src *s, LPCSTR buf, LONG_PTR len, unsigned flag) {
    memset(s, 0, sizeof *s);
    s->h = INVALID_HANDLE_VALUE;
    if ((flag & 7) == 0) {
        LARGE_INTEGER sz;
        s->h = CreateFileA(buf, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, NULL);
        if (s->h == INVALID_HANDLE_VALUE) return 0;
        if (!GetFileSizeEx(s->h, &sz)) { CloseHandle(s->h); s->h = INVALID_HANDLE_VALUE; return 0; }
        s->base = (u64)len;
        s->size = (u64)sz.QuadPart > (u64)len ? (u64)sz.QuadPart - (u64)len : 0;
    } else {
        s->mem = (const u8 *)buf;
        s->size = (u64)len;
    }
    return 1;
}

static int src_read(Src *s, u64 off, void *dst, size_t n) {
    if (off > s->size || n > s->size - off) return 0;
    if (s->mem) { memcpy(dst, s->mem + off, n); return 1; }
    {
        LARGE_INTEGER li; u8 *d = (u8 *)dst;
        li.QuadPart = (LONGLONG)(s->base + off);
        if (!SetFilePointerEx(s->h, li, NULL, FILE_BEGIN)) return 0;
        while (n > 0) {
            DWORD want = n > 0x40000000 ? 0x40000000 : (DWORD)n, got = 0;
            if (!ReadFile(s->h, d, want, &got, NULL) || got != want) return 0;
            d += got; n -= got;
        }
    }
    return 1;
}

static void src_close(Src *s) {
    if (s->h != INVALID_HANDLE_VALUE) CloseHandle(s->h);
    s->h = INVALID_HANDLE_VALUE;
}

/* ファイル全体（または base 以降）をメモリに読む */
static u8 *src_read_all(Src *s, size_t *n) {
    u8 *p;
    if (s->size > 0x40000000) return NULL;
    *n = (size_t)s->size;
    p = (u8 *)malloc(*n ? *n : 1);
    if (p && !src_read(s, 0, p, *n)) { free(p); p = NULL; }
    return p;
}

/* LZSS：フラグは下位ビットから（1 = そのまま）、参照は lo + (hi & 0xF0) << 4、長さ (hi & 15) + 3、
   4096 バイトの窓、書き込み位置の初期値 0xFEE。戻り値は書いたバイト数 */
static size_t lzss_lsb(const u8 *s, size_t n, u8 *o, size_t osz) {
    u8 win[4096]; u32 wp = 0xFEE; size_t p = 0, op = 0;
    memset(win, 0, sizeof win);
    while (p < n && op < osz) {
        u32 f = s[p++]; int b;
        for (b = 0; b < 8; b++, f >>= 1) {
            if (p >= n || op >= osz) break;
            if (f & 1) {
                u8 c = s[p++]; o[op++] = c; win[wp] = c; wp = (wp + 1) & 0xFFF;
            } else {
                u32 off, ln, k;
                if (p + 1 >= n) { p = n; break; }
                off = s[p] | ((s[p + 1] & 0xF0) << 4); ln = (s[p + 1] & 15) + 3; p += 2;
                for (k = 0; k < ln && op < osz; k++) {
                    u8 c = win[(off + k) & 0xFFF]; o[op++] = c; win[wp] = c; wp = (wp + 1) & 0xFFF;
                }
            }
        }
    }
    return op;
}

/* LZSS：フラグは上位ビットから、全バイトを x で XOR、参照は 16bit 値 v（位置 v >> 4、長さ (v & 15) + 3）。
   map を渡すと、そのまま出すバイトを表で置き換える */
static size_t lzss_msb(const u8 *s, size_t n, size_t p, u8 *o, size_t osz, u8 x, const u8 *map) {
    u8 win[4096]; u32 wp = 0xFEE; size_t op = 0;
    memset(win, 0, sizeof win);
    while (p < n && op < osz) {
        u32 f = s[p++] ^ x; int b;
        for (b = 7; b >= 0; b--) {
            if (p >= n || op >= osz) break;
            if ((f >> b) & 1) {
                u8 c = s[p++] ^ x;
                if (map) c = map[c];
                o[op++] = c; win[wp] = c; wp = (wp + 1) & 0xFFF;
            } else {
                u32 v, off, ln, k;
                if (p + 1 >= n) { p = n; break; }
                v = (u32)(s[p] ^ x) | (u32)(s[p + 1] ^ x) << 8; p += 2;
                off = v >> 4; ln = (v & 15) + 3;
                for (k = 0; k < ln && op < osz; k++) {
                    u8 c = win[(off + k) & 0xFFF]; o[op++] = c; win[wp] = c; wp = (wp + 1) & 0xFFF;
                }
            }
        }
    }
    return op;
}
