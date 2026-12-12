/* ifleafu - Leaf 作品の画像を表示する Susie 画像プラグイン（非公式）
   対応: LF2 / LFG / LCF / LGF / PX / LEAFGRP（ホワイトアルバム）/ まじかる☆アンティーク / TGA
   出力は透明度つきの 32bit DIB */
#include "common.h"

#define PLUGIN_NAME "ifleafu - Leaf image plug-in (unofficial) ver 0.1"
#define WPLUGIN_NAME L"ifleafu - Leaf image plug-in (unofficial) ver 0.1"

enum { I_NONE, I_LF2, I_LFG, I_LCF, I_LGF, I_PX, I_GRP, I_MA, I_TGA };

typedef struct {
    int w, h, x, y;
    u8 *px;           /* 上の行から、1 画素 B,G,R,A */
} Image;

/* ---- 形式の判定 ---- */
static int px_head_ok(const u8 *h, size_t n) {
    u8 d[0x20]; u32 cnt, typ;
    if (n < 8) return 0;
    if (rd32(h) < 0x20 || rd32(h) > 0x10000000) return 0;
    if (lzss_lsb(h + 4, n - 4, d, sizeof d) < sizeof d) return 0;
    cnt = rd32(d); typ = rd16(d + 0x10);
    if (cnt == 0 || cnt > 0x10000) return 0;
    if (typ == 0x40 || typ == 0x44) return 1;
    return typ == 0x0C && rd16(d + 0x12) == 32;
}

static int detect(const u8 *h, size_t n, const char *name) {
    if (n >= 0x30 && memcmp(h, "LEAF256\0", 8) == 0) return I_LF2;
    if (n >= 0x30 && memcmp(h, "LEAFCODE", 8) == 0) return I_LFG;
    if (n >= 0x18 && memcmp(h, "LEAFCFL\0", 8) == 0) return I_LCF;
    if (n >= 0x10 && memcmp(h, "LEAFGRP\0", 8) == 0) return I_GRP;
    if (n >= 12 && memcmp(h, "lgf", 3) == 0 && (h[3] == 8 || h[3] == 9 || h[3] == 24 || h[3] == 32)) return I_LGF;
    if (n >= 40 && rd32(h + 4) == 0x756DF85Fu) return I_MA;
    if (px_head_ok(h, n)) return I_PX;
    /* TGA には目印がないので、拡張子で判断する。メモリで渡されて名前がないときは見出しだけで判断する */
    if (n >= 18 && (!name || ext_is(name, "tga")) && h[1] == 0 && (h[2] == 2 || h[2] == 10) &&
        (h[16] == 0 || h[16] == 24 || h[16] == 32) && rd16(h + 12) && rd16(h + 14)) return I_TGA;
    return I_NONE;
}

static int new_image(Image *im, int w, int h) {
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384) return 0;
    im->w = w; im->h = h;
    im->px = (u8 *)calloc((size_t)w * h, 4);
    return im->px != NULL;
}

#define PIX(im, X, Y) ((im)->px + ((size_t)(Y) * (im)->w + (X)) * 4)

/* ---- 各形式 ---- */

/* LF2（LEAF256）: 位置・大きさ・データ位置、透過色番号、BGR のパレット、全バイト反転の LZSS、下の行から */
static int dec_lf2(const u8 *d, size_t n, Image *im) {
    int w = rd16(d + 12), h = rd16(d + 14), x, y; u32 doff = rd16(d + 16), nc = rd16(d + 0x16);
    u8 tr = d[0x12], pal[256][4], *ix;
    if (0x18 + nc * 3 > n || nc > 256 || !new_image(im, w, h)) return SPI_BROKEN;
    im->x = rd16(d + 8); im->y = rd16(d + 10);
    memset(pal, 0, sizeof pal);
    for (x = 0; x < (int)nc; x++) {
        pal[x][0] = d[0x18 + x * 3]; pal[x][1] = d[0x19 + x * 3]; pal[x][2] = d[0x1A + x * 3]; pal[x][3] = 255;
    }
    pal[tr][3] = 0;
    if (!(ix = (u8 *)calloc((size_t)w * h, 1))) return SPI_NO_MEMORY;
    lzss_msb(d, n, doff, ix, (size_t)w * h, 0xFF, NULL);
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            const u8 *c = pal[ix[(size_t)(h - 1 - y) * w + x]];
            u8 *p = PIX(im, x, y);
            if (c[3]) { p[0] = c[0]; p[1] = c[1]; p[2] = c[2]; p[3] = 255; }
        }
    free(ix);
    return SPI_OK;
}

/* LFG（LEAFCODE）: 16 色（4bit ずつのパレット）、ビット並べ替え表つき LZSS、横並びか縦並び */
static const u8 LFG_MAP[256] = {
    0, 1, 16, 17, 2, 3, 18, 19, 32, 33, 48, 49, 34, 35, 50, 51, 4, 5, 20, 21, 6, 7, 22, 23, 36, 37, 52, 53, 38, 39, 54, 55,
    64, 65, 80, 81, 66, 67, 82, 83, 96, 97, 112, 113, 98, 99, 114, 115, 68, 69, 84, 85, 70, 71, 86, 87, 100, 101, 116, 117, 102, 103, 118, 119,
    8, 9, 24, 25, 10, 11, 26, 27, 40, 41, 56, 57, 42, 43, 58, 59, 12, 13, 28, 29, 14, 15, 30, 31, 44, 45, 60, 61, 46, 47, 62, 63,
    72, 73, 88, 89, 74, 75, 90, 91, 104, 105, 120, 121, 106, 107, 122, 123, 76, 77, 92, 93, 78, 79, 94, 95, 108, 109, 124, 125, 110, 111, 126, 127,
    128, 129, 144, 145, 130, 131, 146, 147, 160, 161, 176, 177, 162, 163, 178, 179, 132, 133, 148, 149, 134, 135, 150, 151, 164, 165, 180, 181, 166, 167, 182, 183,
    192, 193, 208, 209, 194, 195, 210, 211, 224, 225, 240, 241, 226, 227, 242, 243, 196, 197, 212, 213, 198, 199, 214, 215, 228, 229, 244, 245, 230, 231, 246, 247,
    136, 137, 152, 153, 138, 139, 154, 155, 168, 169, 184, 185, 170, 171, 186, 187, 140, 141, 156, 157, 142, 143, 158, 159, 172, 173, 188, 189, 174, 175, 190, 191,
    200, 201, 216, 217, 202, 203, 218, 219, 232, 233, 248, 249, 234, 235, 250, 251, 204, 205, 220, 221, 206, 207, 222, 223, 236, 237, 252, 253, 238, 239, 254, 255
};

static int dec_lfg(const u8 *d, size_t n, Image *im) {
    u8 pal[16][3], v[48], *lin, *buf; int i, x0, y0, w, h, stride, x, y; u8 flag, trans; u32 size;
    for (i = 0; i < 24; i++) { v[i * 2] = d[8 + i] >> 4; v[i * 2 + 1] = d[8 + i] & 15; }
    for (i = 0; i < 16; i++) { pal[i][0] = v[i * 3] * 17; pal[i][1] = v[i * 3 + 1] * 17; pal[i][2] = v[i * 3 + 2] * 17; }
    x0 = rd16(d + 0x20) * 8; y0 = rd16(d + 0x22);
    w = (rd16(d + 0x24) + 1) * 8 - x0; h = rd16(d + 0x26) + 1 - y0;
    flag = d[0x28]; trans = d[0x29]; size = rd32(d + 0x2C);
    stride = w / 2;
    if (w <= 0 || h <= 0 || !new_image(im, w, h)) return SPI_BROKEN;
    im->x = x0; im->y = y0;
    if (size > (u32)stride * h) size = (u32)stride * h;
    lin = (u8 *)calloc(size ? size : 1, 1); buf = (u8 *)calloc((size_t)stride * h, 1);
    if (!lin || !buf) { free(lin); free(buf); return SPI_NO_MEMORY; }
    lzss_msb(d, n, 0x30, lin, size, 0, LFG_MAP);
    for (i = 0; i < (int)size; i++) {
        if (flag == 1) buf[i] = lin[i];
        else buf[(size_t)(i % h) * stride + i / h] = lin[i];   /* 縦に並ぶ */
    }
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            u8 b = buf[(size_t)y * stride + x / 2], c = (x & 1) ? (b & 15) : (b >> 4), *p = PIX(im, x, y);
            if (c == trans) continue;
            p[0] = pal[c][2]; p[1] = pal[c][1]; p[2] = pal[c][0]; p[3] = 255;
        }
    free(lin); free(buf);
    return SPI_OK;
}

/* LCF（LEAFCFL）: 全バイト反転の LZSS、下の行から 1 画素ずつ 不透明度 A（0 でなければ B,G,R が続く） */
static int dec_lcf(const u8 *d, size_t n, Image *im) {
    int w = rd16(d + 12), h = rd16(d + 14), x, y; u32 size = rd32(d + 0x14); size_t i = 0, got; u8 *o;
    if (!new_image(im, w, h)) return SPI_BROKEN;
    im->x = rd16(d + 8); im->y = rd16(d + 10);
    if (size > (u32)w * h * 4 + 16) size = (u32)w * h * 4 + 16;
    if (!(o = (u8 *)malloc(size ? size : 1))) return SPI_NO_MEMORY;
    got = lzss_msb(d, n, 0x18, o, size, 0xFF, NULL);
    for (y = h - 1; y >= 0; y--)
        for (x = 0; x < w; x++) {
            u8 a, *p;
            if (i >= got) goto done;
            a = o[i++];
            if (!a) continue;
            if (i + 3 > got) goto done;
            p = PIX(im, x, y);
            p[0] = o[i]; p[1] = o[i + 1]; p[2] = o[i + 2]; p[3] = a; i += 3;
        }
done:
    free(o);
    return SPI_OK;
}

/* LGF: "lgf" + ビット数、幅・高さ、12 バイト目から（32bit は BGRA、24bit は BGR、8bit は BGRx のパレット＋番号、
   9 はパレットの 4 バイト目が不透明度） */
static int dec_lgf(const u8 *d, size_t n, Image *im) {
    int bpp = d[3], w = rd16(d + 4), h = rd16(d + 6), x, y, anyalpha = 0; size_t need;
    need = 12 + (bpp <= 9 ? 1024 + (size_t)w * h : (size_t)w * h * (bpp / 8));
    if (need > n || !new_image(im, w, h)) return SPI_BROKEN;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            u8 *p = PIX(im, x, y); size_t k = (size_t)y * w + x; const u8 *s;
            if (bpp == 32) { s = d + 12 + k * 4; p[0] = s[0]; p[1] = s[1]; p[2] = s[2]; p[3] = s[3]; anyalpha |= s[3]; }
            else if (bpp == 24) { s = d + 12 + k * 3; p[0] = s[0]; p[1] = s[1]; p[2] = s[2]; p[3] = 255; }
            else { s = d + 12 + (size_t)d[12 + 1024 + k] * 4; p[0] = s[0]; p[1] = s[1]; p[2] = s[2]; p[3] = bpp == 9 ? s[3] : 255; }
        }
    if (bpp == 32 && !anyalpha)
        for (x = 0; x < w * h; x++) im->px[x * 4 + 3] = 255;
    return SPI_OK;
}

/* PX（ToHeart2・天使のいない１２月など）: 全体が LZSS。種類 0x40/0x44 は差分つきの行データ、0x0C はブロック分割 */
static int dec_px(const u8 *raw, size_t rn, Image *im) {
    u32 us = rd32(raw), typ; size_t n; u8 *d; int err = SPI_BROKEN;
    if (us > 0x20000000 || !(d = (u8 *)malloc(us ? us : 1))) return SPI_NO_MEMORY;
    n = lzss_lsb(raw + 4, rn - 4, d, us);
    if (n < 0x20) { free(d); return SPI_BROKEN; }
    typ = rd16(d + 0x10);
    if (typ == 0x40 || typ == 0x44) {
        u32 cnt = rd32(d), base = 0x20 + cnt * 4; size_t off, p; int w, h; u32 dst = 0;
        if (base + 4 > n) goto out;
        off = (size_t)base + rd32(d + 0x20);
        if (off + 0x20 > n || rd16(d + off + 16) != 4 || rd16(d + off + 18) != 0x20) goto out;
        w = (int)rd32(d + off); h = (int)rd32(d + off + 4);
        if (!new_image(im, w, h)) goto out;
        im->x = (int)rd32(d + off + 8); im->y = (int)rd32(d + off + 12);
        p = off + 0x20;
        while (p + 4 <= n) {
            int nxt = (int)rd32(d + p); u32 cntp, k, row, col; p += 4;
            if (nxt == -1) break;
            if (nxt < 0 || nxt > 0xFFFFFF) continue;
            dst += (u32)nxt / 4;
            p += 4;
            if (p + 4 > n) break;
            cntp = rd32(d + p); p += 4;
            row = dst / 1024; col = dst % 1024;
            for (k = 0; k < cntp && p + 4 <= n; k++, p += 4) {
                u8 b = d[p], g = d[p + 1], r = d[p + 2], a = d[p + 3];
                u8 A = a == 0 ? 255 : (u8)(((a << 1) | (r >> 7)) - 1);
                if (col + k < (u32)w && row < (u32)h) { u8 *q = PIX(im, col + k, row); q[0] = b; q[1] = g; q[2] = r; q[3] = A; }
            }
            dst += cntp;
        }
        err = SPI_OK;
    } else if (typ == 0x0C) {
        int cnt = (int)rd32(d), bs = (int)rd32(d + 4), W = rd16(d + 0x14), H = rd16(d + 0x16);
        int bw = rd16(d + 0x1C), bh = rd16(d + 0x1E), nb = bw * bh, i = 0, bx, by, y;
        size_t data_pos = 0x20 + (size_t)cnt * nb * 2, blen = 2 + (size_t)(bs + 2) * (bs + 2) * 4;
        if (rd16(d + 0x12) != 32 || 0x20 + (size_t)nb * 2 > n || !new_image(im, W, H)) goto out;
        for (by = 0; by < bh; by++)
            for (bx = 0; bx < bw; bx++) {
                u32 num = rd16(d + 0x20 + (size_t)i++ * 2); size_t p; int bw2, bh2;
                if (!num) continue;
                p = data_pos + (num - 1) * blen;
                if (p + 2 > n) continue;
                bw2 = d[p] - 2; bh2 = d[p + 1] - 2; p += 2;
                for (y = 0; y < bh2; y++, p += (size_t)(bw2 + 2) * 4) {
                    int yy = by * bs + y, xx = bx * bs, ww = bw2;
                    if (yy >= H || p + (size_t)ww * 4 > n) break;
                    if (xx + ww > W) ww = W - xx;
                    if (ww > 0) memcpy(PIX(im, xx, yy), d + p, (size_t)ww * 4);
                }
            }
        err = SPI_OK;
    } else err = SPI_NOT_SUPPORT;
out:
    free(d);
    return err;
}

/* LEAFGRP（axleafu がホワイトアルバムの .grp と .c16 を合わせたもの。AXLFPAK2 の出力と同じ並び）:
   "LEAFGRP\0" + u32 + 色数 u16 + (番号, B, G, R) × 色数 + 幅 u16 + 高さ u16 + 8bit 画素（上の行から）。
   パレットにない番号は透明 */
static int dec_grp(const u8 *d, size_t n, Image *im) {
    u32 nc = rd16(d + 12), i; size_t o = 14 + (size_t)nc * 4; u8 pal[256][4]; int w, h, k;
    if (o + 4 > n) return SPI_BROKEN;
    memset(pal, 0, sizeof pal);
    for (i = 0; i < nc; i++) {
        const u8 *e = d + 14 + i * 4;
        pal[e[0]][0] = e[1]; pal[e[0]][1] = e[2]; pal[e[0]][2] = e[3]; pal[e[0]][3] = 255;
    }
    w = rd16(d + o); h = rd16(d + o + 2); o += 4;
    if (o + (size_t)w * h > n || !new_image(im, w, h)) return SPI_BROKEN;
    for (k = 0; k < w * h; k++) memcpy(im->px + (size_t)k * 4, pal[d[o + k]], 4);
    return SPI_OK;
}

/* まじかる☆アンティーク（axleafu で展開したもの）: 40 バイトの見出し、RGB555（下の行から）、
   続いて 36 バイトの見出しとアルファ（上の行から） */
static int dec_ma(const u8 *d, size_t n, Image *im) {
    int bpp = rd16(d + 26), w = rd16(d + 36), h = rd16(d + 38), x, y; size_t q;
    if (bpp != 16) return SPI_NOT_SUPPORT;
    q = 40 + (size_t)w * h * 2;
    if (q > n || !new_image(im, w, h)) return SPI_BROKEN;
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            u32 v = rd16(d + 40 + ((size_t)(h - 1 - y) * w + x) * 2); u8 *p = PIX(im, x, y);
            p[2] = (u8)(((v >> 10) & 31) * 255 / 31); p[1] = (u8)(((v >> 5) & 31) * 255 / 31); p[0] = (u8)((v & 31) * 255 / 31);
            p[3] = 255;
        }
    if (q + 36 + (size_t)w * h <= n && rd32(d + q + 4) == 0xA60DC503u)
        for (x = 0; x < w * h; x++) im->px[(size_t)x * 4 + 3] = d[q + 36 + x];
    return SPI_OK;
}

/* TGA（無圧縮と RLE、24/32bit）。Leaf の TGA はビット数などが 0 のことがあるので補う */
static int dec_tga(const u8 *d, size_t n, Image *im) {
    int w = rd16(d + 12), h = rd16(d + 14), bpp = d[16] ? d[16] : 32, desc = d[17], B, top, x, y;
    size_t p = 18 + d[0] + (size_t)rd16(d + 5) * ((d[7] + 7) / 8), k = 0, total;
    if (bpp == 32 && (desc & 15) == 0) desc |= 8;
    B = bpp / 8; top = (desc & 0x20) != 0;
    if ((bpp != 24 && bpp != 32) || !new_image(im, w, h)) return SPI_BROKEN;
    total = (size_t)w * h;
#define TGA_PUT(src) do { u8 *q_; y = (int)(k / w); x = (int)(k % w); q_ = PIX(im, x, top ? y : h - 1 - y); \
        q_[0] = (src)[0]; q_[1] = (src)[1]; q_[2] = (src)[2]; q_[3] = B == 4 ? (src)[3] : 255; k++; } while (0)
    while (k < total && p < n) {
        if (d[2] == 10) {
            u8 c = d[p++]; size_t cnt = (size_t)(c & 0x7F) + 1;
            if (c & 0x80) {
                if (p + B > n) break;
                while (cnt-- > 0 && k < total) TGA_PUT(d + p);
                p += B;
            } else {
                while (cnt-- > 0 && k < total && p + B <= n) { TGA_PUT(d + p); p += B; }
            }
        } else {
            if (p + B > n) break;
            TGA_PUT(d + p); p += B;
        }
    }
#undef TGA_PUT
    return SPI_OK;
}

static int decode(const u8 *d, size_t n, const char *name, Image *im) {
    memset(im, 0, sizeof *im);
    switch (detect(d, n, name)) {
    case I_LF2: return dec_lf2(d, n, im);
    case I_LFG: return dec_lfg(d, n, im);
    case I_LCF: return dec_lcf(d, n, im);
    case I_LGF: return dec_lgf(d, n, im);
    case I_PX: return dec_px(d, n, im);
    case I_GRP: return dec_grp(d, n, im);
    case I_MA: return dec_ma(d, n, im);
    case I_TGA: return dec_tga(d, n, im);
    }
    return SPI_NOT_SUPPORT;
}

static int load(LPCSTR buf, LONG_PTR len, unsigned flag, Image *im) {
    Src s; u8 *d; size_t n; int err;
    if (!src_open(&s, buf, len, flag)) return SPI_FILE_READ;
    if (s.mem) { d = (u8 *)s.mem; n = (size_t)s.size; }
    else if (!(d = src_read_all(&s, &n))) { src_close(&s); return SPI_FILE_READ; }
    err = decode(d, n, (flag & 7) == 0 ? buf : NULL, im);
    if (!s.mem) free(d);
    src_close(&s);
    if (err) { free(im->px); im->px = NULL; return err; }
    /* 完全に透明な画素は白にそろえる（透明度を使わないビューアーで、元データの見えないはずの色が出ないように） */
    {
        size_t k, cnt = (size_t)im->w * im->h;
        for (k = 0; k < cnt; k++)
            if (im->px[k * 4 + 3] == 0) { im->px[k * 4] = im->px[k * 4 + 1] = im->px[k * 4 + 2] = 255; }
    }
    return SPI_OK;
}

/* DIB を作る。bits24 なら白い背景に合成した 24bit、そうでなければ透明度つきの 32bit */
static int make_dib(Image *im, int bits24, HANDLE *pHBInfo, HANDLE *pHBm) {
    HLOCAL hi, hb; BITMAPINFOHEADER *bi; u8 *bits; size_t row = bits24 ? ((size_t)im->w * 3 + 3) & ~(size_t)3 : (size_t)im->w * 4;
    int x, y;
    hi = LocalAlloc(LMEM_MOVEABLE | LMEM_ZEROINIT, sizeof(BITMAPINFOHEADER));
    hb = LocalAlloc(LMEM_MOVEABLE | LMEM_ZEROINIT, row * im->h);
    if (!hi || !hb) { if (hi) LocalFree(hi); if (hb) LocalFree(hb); return SPI_NO_MEMORY; }
    bi = (BITMAPINFOHEADER *)LocalLock(hi);
    bi->biSize = sizeof(BITMAPINFOHEADER); bi->biWidth = im->w; bi->biHeight = im->h;
    bi->biPlanes = 1; bi->biBitCount = bits24 ? 24 : 32; bi->biCompression = BI_RGB; bi->biSizeImage = (DWORD)(row * im->h);
    LocalUnlock(hi);
    bits = (u8 *)LocalLock(hb);
    for (y = 0; y < im->h; y++) {
        const u8 *s = im->px + (size_t)y * im->w * 4; u8 *d = bits + (size_t)(im->h - 1 - y) * row;
        if (!bits24) { memcpy(d, s, row); continue; }
        for (x = 0; x < im->w; x++, s += 4, d += 3) {
            u32 a = s[3];
            d[0] = (u8)((s[0] * a + 255 * (255 - a) + 127) / 255);
            d[1] = (u8)((s[1] * a + 255 * (255 - a) + 127) / 255);
            d[2] = (u8)((s[2] * a + 255 * (255 - a) + 127) / 255);
        }
    }
    LocalUnlock(hb);
    *pHBInfo = hi; *pHBm = hb;
    return SPI_OK;
}

/* ---- Susie プラグインの関数 ---- */
int WINAPI GetPluginInfo(int infono, LPSTR buf, int buflen) {
    switch (infono) {
    case 0: return set_info(buf, buflen, "00IN");
    case 1: return set_info(buf, buflen, PLUGIN_NAME);
    case 2: return set_info(buf, buflen, "*.lf2;*.lfg;*.lcf;*.lgf;*.px;*.grp;*.ma;*.tga");
    case 3: return set_info(buf, buflen, "Leaf image (LF2/LFG/LCF/LGF/PX/GRP/TGA)");
    }
    return 0;
}

int WINAPI IsSupported(LPCSTR filename, void *dw) {
    u8 h[2048]; size_t n = read_head(dw, h, sizeof h);
    return detect(h, n, filename) != I_NONE;
}

int WINAPI GetPictureInfo(LPCSTR buf, LONG_PTR len, unsigned int flag, SpiPictureInfo *lpInfo) {
    Image im; int err = load(buf, len, flag, &im);
    if (err) return err;
    memset(lpInfo, 0, sizeof *lpInfo);
    lpInfo->left = im.x; lpInfo->top = im.y; lpInfo->width = im.w; lpInfo->height = im.h;
    lpInfo->colorDepth = 32;
    free(im.px);
    return SPI_OK;
}

static int get_picture(LPCSTR buf, LONG_PTR len, unsigned int flag, HANDLE *pHBInfo, HANDLE *pHBm,
                       SpiProgress cb, LONG_PTR lData, int bits24) {
    Image im; int err;
    if (cb && cb(0, 1, lData)) return SPI_ABORT;
    if ((err = load(buf, len, flag, &im)) != 0) return err;
    err = make_dib(&im, bits24, pHBInfo, pHBm);
    free(im.px);
    if (err) return err;
    if (cb && cb(1, 1, lData)) { LocalFree(*pHBInfo); LocalFree(*pHBm); *pHBInfo = *pHBm = NULL; return SPI_ABORT; }
    return SPI_OK;
}

int WINAPI GetPicture(LPCSTR buf, LONG_PTR len, unsigned int flag, HANDLE *pHBInfo, HANDLE *pHBm,
                      SpiProgress cb, LONG_PTR lData) {
    return get_picture(buf, len, flag, pHBInfo, pHBm, cb, lData, 0);
}

/* プレビュー（縮小表示など）は、透明度を扱えないビューアーのために白い背景に合成した 24bit で返す */
int WINAPI GetPreview(LPCSTR buf, LONG_PTR len, unsigned int flag, HANDLE *pHBInfo, HANDLE *pHBm,
                      SpiProgress cb, LONG_PTR lData) {
    return get_picture(buf, len, flag, pHBInfo, pHBm, cb, lData, 1);
}

int WINAPI ConfigurationDlg(HWND parent, int fnc) {
    (void)fnc;
    MessageBoxW(parent, WPLUGIN_NAME L"\n\nLeaf 作品の画像を表示する非公式プラグインです。設定項目はありません。",
                L"ifleafu", MB_OK | MB_ICONINFORMATION);
    return SPI_OK;
}
