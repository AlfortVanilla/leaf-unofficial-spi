/* axleafu - Leaf 作品の書庫を開く Susie 書庫プラグイン（非公式）
   対応: KCAP / LAC / LEAFPACK / .a / ホワイトアルバム（1998）・こみっくパーティー（1999）の .pak /
   まじかる☆アンティークの .Pak / こみっくパーティーDCE の .ar1 */
#include "common.h"

#define PLUGIN_NAME "axleafu - Leaf archive plug-in (unofficial) ver 0.2"
#define WPLUGIN_NAME L"axleafu - Leaf archive plug-in (unofficial) ver 0.2"

enum { F_NONE, F_KCAP, F_LAC, F_LEAFPACK, F_A, F_WA1, F_MA, F_AR1 };
static const char *const METHOD[] = { "", "KCAP", "LAC", "LEAFPACK", "LEAF_A", "WA1PAK", "MAPAK", "AR10" };

typedef struct {
    char name[200];
    u64 off;          /* 書庫の先頭からの位置 */
    u32 size;         /* 書庫の中の大きさ */
    u32 usize;        /* 取り出したときの大きさ（Susie はこの大きさでデータを扱う） */
    u8 packed;
    u8 hidden;        /* WA1 の .c16 と .msk（対の .grp に合わせて出すので一覧に出さない） */
    int pal;          /* WA1 の .grp と対になる .c16 の番号（なければ -1） */
    int msk;          /* WA1 の .grp と対になる .msk の番号 + 1（なければ 0） */
    int sub;          /* AR1: 何枚も入った .cz1 から取り出す 1 枚の番号（1 から。0 ならファイル全体） */
} Entry;

typedef struct {
    int fmt;
    int n;
    Entry *e;
    u8 key[64];
    int keylen;
    LONG ref;   /* 使用中の数（キャッシュが持つ分を含む） */
} Archive;

static void free_archive(Archive *a) {
    if (a) { free(a->e); free(a); }
}

static Archive *new_archive(int fmt, int n) {
    Archive *a = (Archive *)calloc(1, sizeof(Archive));
    if (!a) return NULL;
    a->fmt = fmt; a->n = n;
    a->e = (Entry *)calloc(n > 0 ? n : 1, sizeof(Entry));
    if (!a->e) { free(a); return NULL; }
    return a;
}

static void copy_name(char *dst, const u8 *src, int maxlen) {
    int i;
    for (i = 0; i < maxlen && i < 199 && src[i]; i++) dst[i] = (char)src[i];
    dst[i] = 0;
}

/* ---- 形式の判定（先頭 2KB と全体の大きさから） ---- */
#define MA_MAGIC 0x9DEDC40Au

static int detect(const u8 *h, size_t n, u64 total) {
    if (n >= 8 && memcmp(h, "KCAP", 4) == 0) return F_KCAP;
    if (n >= 8 && memcmp(h, "LAC\0", 4) == 0) return F_LAC;
    if (n >= 10 && memcmp(h, "LEAFPACK", 8) == 0) return F_LEAFPACK;
    if (n >= 20 && memcmp(h, "ar10", 4) == 0 && rd32(h + 4) > 0 && rd32(h + 8) > 13 && rd32(h + 8) < total) return F_AR1;
    if (n >= 4 && rd16(h) == 0xAF1E && rd16(h + 2) > 0) return F_A;
    if (n >= 32 && rd32(h + 4) == MA_MAGIC && rd16(h + 0x1C) > 0 &&
        32 + 32 * (u64)rd16(h + 0x1C) <= total) return F_MA;
    if (n >= 32) {
        u32 cnt = rd32(h), i;
        if (cnt > 0 && cnt < 0x100000 && 4 + 28 * (u64)cnt <= total) {
            /* 先頭に空き（大きさ 0 の件）が並ぶ書庫がある（こみっくパーティー、初音のないしょ！！の HBYH.PAK）。
               空きは飛ばし、最初の中身の位置が索引の直後であることと、名前で確かめる */
            u32 k = 0;
            while (k + 1 < cnt && 4 + 28 * (k + 2) <= n && !rd32(h + 20 + 28 * k)) k++;
            if (rd32(h + 28 * k + 28) != 4 + 28 * cnt || !rd32(h + 20 + 28 * k)) return F_NONE;
            for (i = 0; i < 16 && h[4 + 28 * k + i]; i++)
                if (h[4 + 28 * k + i] < 0x20) return F_NONE;
            if (i > 0) return F_WA1;
        }
    }
    return F_NONE;
}

/* ---- 索引の読み込み ---- */
static Archive *load_kcap(Src *s) {
    u8 h[0x40]; int count, ver = -1, esz, i; u64 idx = 8; u8 *tab; Archive *a;
    if (!src_read(s, 0, h, sizeof h)) return NULL;
    count = (int)rd32(h + 4);
    if (count > 0 && count < 0x40000) {
        if ((u32)count * 0x20 + 8 == rd32(h + 0x20)) ver = 0;
        else if ((u32)count * 0x24 + 8 == rd32(h + 0x24)) ver = 1;
    }
    if (ver < 0) {
        int c2 = (int)rd32(h + 8), c3 = (int)rd32(h + 12);
        if (c2 > 0 && c2 < 0x40000 && (u32)c2 * 0x24 + 0xC == rd32(h + 0x28)) { ver = 1; count = c2; idx = 0xC; }
        else if (c3 > 0 && c3 < 0x40000 && (u32)c3 * 0x2C + 0x10 == rd32(h + 0x34)) { ver = 2; count = c3; idx = 0x10; }
    }
    if (ver < 0) return NULL;
    esz = ver == 0 ? 0x20 : ver == 1 ? 0x24 : 0x2C;
    tab = (u8 *)malloc((size_t)count * esz);
    if (!tab) return NULL;
    if (!src_read(s, idx, tab, (size_t)count * esz) || !(a = new_archive(F_KCAP, 0))) { free(tab); return NULL; }
    free(a->e);
    a->e = (Entry *)calloc(count, sizeof(Entry));
    if (!a->e) { free(a); free(tab); return NULL; }
    for (i = 0; i < count; i++) {
        const u8 *e = tab + (size_t)i * esz; Entry *t = &a->e[a->n];
        if (ver == 0) { copy_name(t->name, e, 0x18); t->off = rd32(e + 0x18); t->size = rd32(e + 0x1C); t->packed = 1; }
        else if (ver == 1) { t->packed = rd32(e) != 0; copy_name(t->name, e + 4, 0x18); t->off = rd32(e + 0x1C); t->size = rd32(e + 0x20); }
        else { t->packed = rd32(e) != 0; copy_name(t->name, e + 4, 0x18); t->off = rd32(e + 0x24); t->size = rd32(e + 0x28); }
        if (t->size == 0) continue;
        t->pal = -1; a->n++;
    }
    free(tab);
    return a;
}

static Archive *load_lac(Src *s) {
    u8 h[8], *tab; u32 n, i; Archive *a;
    if (!src_read(s, 0, h, 8)) return NULL;
    n = rd32(h + 4);
    if (n == 0 || n > 0x200000) return NULL;
    tab = (u8 *)malloc((size_t)n * 40);
    if (!tab) return NULL;
    if (!src_read(s, 8, tab, (size_t)n * 40) || !(a = new_archive(F_LAC, (int)n))) { free(tab); return NULL; }
    for (i = 0; i < n; i++) {
        const u8 *e = tab + (size_t)i * 40; Entry *t = &a->e[i]; int l;
        for (l = 0; l < 0x1F && e[l]; l++) t->name[l] = (char)(e[l] ^ 0xFF);
        t->name[l] = 0;
        t->packed = e[0x1F] != 0;
        t->size = rd32(e + 0x20); t->off = rd32(e + 0x24); t->pal = -1;
    }
    free(tab);
    return a;
}

/* LEAFPACK: 全バイトから key[i % 鍵長] を引く。索引の「0 のはずの欄」から鍵を推定し、
   位置が 10 から始まって連続しているかで確かめる */
static void lp_dec(u8 *b, size_t n, const u8 *key, int L, size_t start) {
    size_t i;
    for (i = 0; i < n; i++) b[i] = (u8)(b[i] - key[(start + i) % L]);
}

static Archive *load_leafpack(Src *s) {
    u8 h[10], *idx, *work, best_key[64]; u32 (*votes)[256]; u32 n, i; int L, best_ok = -1, best_len = 1; u64 isz; Archive *a;
    static const int zero_cols[] = { 0x0B, 0x13, 0x14, 0x15, 0x16, 0x17, 0x0F };
    if (!src_read(s, 0, h, 10)) return NULL;
    n = rd16(h + 8);
    isz = (u64)n * 0x18;
    if (n == 0 || isz > s->size) return NULL;
    idx = (u8 *)malloc((size_t)isz); work = (u8 *)malloc((size_t)isz);
    if (!idx || !work || !src_read(s, s->size - isz, idx, (size_t)isz)) { free(idx); free(work); return NULL; }
    memset(best_key, 0, sizeof best_key);
    votes = (u32 (*)[256])malloc(sizeof(u32) * 40 * 256);
    if (!votes) { free(idx); free(work); return NULL; }
    for (L = 1; L <= 40; L++) {
        u8 key[64]; int ncol = s->size < (1u << 24) ? 7 : 6, ok = 0, c, j;
        u32 prev = 0; int have_prev = 0;
        memset(votes, 0, sizeof(u32) * 40 * 256);
        for (i = 0; i < n; i++)
            for (c = 0; c < ncol; c++) {
                size_t p = (size_t)i * 0x18 + zero_cols[c];
                votes[p % L][idx[p]]++;
            }
        for (j = 0; j < L; j++) {
            int v, bv = 0; u32 bc = 0;
            for (v = 0; v < 256; v++) if (votes[j][v] > bc) { bc = votes[j][v]; bv = v; }
            key[j] = (u8)bv;
        }
        memcpy(work, idx, (size_t)isz);
        lp_dec(work, (size_t)isz, key, L, 0);
        for (i = 0; i < n; i++) {
            u32 off = rd32(work + (size_t)i * 0x18 + 0x0C), sz = rd32(work + (size_t)i * 0x18 + 0x10);
            if ((i == 0 && off == 10) || (have_prev && off == prev)) ok++;
            prev = off + sz; have_prev = 1;
        }
        if (ok > best_ok) { best_ok = ok; best_len = L; memcpy(best_key, key, L); }
        if ((u64)ok * 10 >= (u64)n * 9) break;
    }
    free(votes);
    /* 位置がほとんどつながらなければ別の形式（鍵の推定に失敗） */
    if ((u64)best_ok * 2 < n) { free(idx); free(work); return NULL; }
    a = new_archive(F_LEAFPACK, (int)n);
    if (a) {
        memcpy(a->key, best_key, best_len); a->keylen = best_len;
        memcpy(work, idx, (size_t)isz);
        lp_dec(work, (size_t)isz, best_key, best_len, 0);
        for (i = 0; i < n; i++) {
            const u8 *e = work + (size_t)i * 0x18; Entry *t = &a->e[i]; int k, l = 0, m;
            for (m = 8; m > 0 && (e[m - 1] == ' ' || e[m - 1] == 0); m--) ;
            for (k = 0; k < m; k++) t->name[l++] = (char)e[k];
            for (m = 3; m > 0 && (e[8 + m - 1] == ' ' || e[8 + m - 1] == 0); m--) ;
            if (m > 0) { t->name[l++] = '.'; for (k = 0; k < m; k++) t->name[l++] = (char)e[8 + k]; }
            t->name[l] = 0;
            t->off = rd32(e + 0x0C); t->size = rd32(e + 0x10); t->pal = -1;
        }
    }
    free(idx); free(work);
    return a;
}

static Archive *load_a(Src *s) {
    u8 h[4], *tab; u32 n, i; Archive *a; u64 base;
    if (!src_read(s, 0, h, 4)) return NULL;
    n = rd16(h + 2); base = 4 + (u64)n * 32;
    tab = (u8 *)malloc((size_t)n * 32);
    if (!tab) return NULL;
    if (!src_read(s, 4, tab, (size_t)n * 32) || !(a = new_archive(F_A, (int)n))) { free(tab); return NULL; }
    for (i = 0; i < n; i++) {
        const u8 *e = tab + (size_t)i * 32; Entry *t = &a->e[i];
        copy_name(t->name, e, 23);
        t->size = rd32(e + 24); t->off = base + rd32(e + 28); t->pal = -1;
    }
    free(tab);
    return a;
}

static Archive *load_wa1(Src *s) {
    u8 h[4], *tab; u32 n, i; int j; Archive *a;
    if (!src_read(s, 0, h, 4)) return NULL;
    n = rd32(h);
    tab = (u8 *)malloc((size_t)n * 28);
    if (!tab) return NULL;
    if (!src_read(s, 4, tab, (size_t)n * 28) || !(a = new_archive(F_WA1, 0))) { free(tab); return NULL; }
    free(a->e);
    a->e = (Entry *)calloc(n, sizeof(Entry));
    if (!a->e) { free(a); free(tab); return NULL; }
    for (i = 0; i < n; i++) {
        const u8 *e = tab + (size_t)i * 28; Entry *t = &a->e[a->n];
        if (rd32(e + 16) == 0) continue;
        copy_name(t->name, e, 16);
        t->size = rd32(e + 16); t->packed = rd32(e + 20) != 0; t->off = rd32(e + 24); t->pal = -1;
        a->n++;
    }
    free(tab);
    /* 絵（.grp）と色の表（.c16）が同じ名前で並んでいれば組み合わせる。
       同じ名前が重複していることがあるので、.grp より前で一番近い .c16 を対にする */
    for (j = 0; j < a->n; j++) {
        Entry *g = &a->e[j]; int k, best = -1; size_t sl;
        if (!ext_is(g->name, "grp")) continue;
        sl = strrchr(g->name, '.') - g->name;
        for (k = 0; k < a->n; k++) {
            Entry *c = &a->e[k];
            if (!ext_is(c->name, "c16") || (size_t)(strrchr(c->name, '.') - c->name) != sl ||
                _strnicmp(c->name, g->name, sl) != 0) continue;
            c->hidden = 1;
            if (best < 0 || (k < j && (best > j || k > best))) best = k;
        }
        g->pal = best;
        if (best < 0) continue;
        /* こみっくパーティー（1999）の透明度（.msk）。.grp より後ろで一番近いものを対にする */
        for (k = 0; k < a->n; k++) {
            Entry *c = &a->e[k];
            if (!ext_is(c->name, "msk") || (size_t)(strrchr(c->name, '.') - c->name) != sl ||
                _strnicmp(c->name, g->name, sl) != 0) continue;
            c->hidden = 1;
            if (!g->msk || (k > j && g->msk - 1 < j)) g->msk = k + 1;
        }
    }
    return a;
}

/* AR1（こみっくパーティーDCE）: "ar10" + 件数 u32 + データ部の始まり u32、続いて索引。
   索引: 1 バイト k、件ごとに 名前\0 + 位置 u32（データ部の始まりから）
   各件: 大きさ u32、(鍵長 ^ k) u8、鍵、鍵を繰り返して XOR した中身 */
static int ar1_head(Src *s, u64 off, u8 k, u32 *size, u8 *key, u32 *keylen) {
    u8 h[5];
    if (!src_read(s, off, h, 5)) return 0;
    *size = rd32(h); *keylen = (u32)(h[4] ^ k);
    if (*keylen == 0 || off + 5 + *keylen + *size > s->size) return 0;
    return src_read(s, off + 5, key, *keylen);
}

static Archive *load_ar1(Src *s) {
    u8 h[12], key[256], *tab, b[8 + 16 * 64]; u32 n, start, tn, i, p = 1; Archive *a; int cap;
    if (!src_read(s, 0, h, 12)) return NULL;
    n = rd32(h + 4); start = rd32(h + 8);
    if (start <= 13 || start > s->size || start > 0x10000000 || n == 0 || n > start / 5) return NULL;
    tn = start - 12;
    tab = (u8 *)malloc(tn);
    if (!tab) return NULL;
    if (!src_read(s, 12, tab, tn) || !(a = new_archive(F_AR1, (int)n))) { free(tab); return NULL; }
    cap = (int)n; a->n = 0; a->key[0] = tab[0];
    for (i = 0; i < n; i++) {
        u32 e = p, size, kl, j, m, cnt; Entry *t;
        while (e < tn && tab[e]) e++;
        if (e + 5 > tn) break;
        t = &a->e[a->n];
        copy_name(t->name, tab + p, 199);
        t->off = (u64)start + rd32(tab + e + 1); t->pal = -1; p = e + 5;
        if (!ar1_head(s, t->off, tab[0], &size, key, &kl)) continue;
        t->size = 5 + kl + size; t->usize = size; a->n++;
        /* 立ち絵の .cz1 には、体と目・口の差分が何枚も入っている。1 枚ずつ「名前#番号.cz1」としても一覧に出す */
        if (!ext_is(t->name, "cz1") || size < 24) continue;
        m = size < sizeof b ? size : sizeof b;
        if (!src_read(s, t->off + 5 + kl, b, m)) continue;
        for (j = 0; j < m; j++) b[j] ^= key[j % kl];
        cnt = rd32(b + 4);
        if (memcmp(b, "cz10", 4) != 0 || cnt < 2 || cnt > 64 || 8 + 16 * cnt > m || lstrlenA(t->name) > 180) continue;
        if (a->n + (int)cnt + (int)(n - i) > cap) {
            Entry *ne; int nc = cap * 2 + (int)cnt;
            if (!(ne = (Entry *)realloc(a->e, sizeof(Entry) * nc))) continue;
            memset(ne + cap, 0, sizeof(Entry) * (nc - cap));
            a->e = ne; cap = nc;
        }
        for (j = 0; j < cnt; j++) {
            const Entry *src = &a->e[a->n - 1 - (int)j]; Entry *d = &a->e[a->n]; int l;
            *d = *src; d->sub = (int)j + 1; d->usize = 24 + rd32(b + 8 + 16 * j + 8);
            l = (int)(strrchr(d->name, '.') - d->name);
            wsprintfA(d->name + l, "#%u.cz1", j + 1);
            a->n++;
        }
    }
    free(tab);
    return a;
}

static Archive *load_ma(Src *s) {
    u8 h[32], *tab; u32 n, i; Archive *a; u64 base;
    if (!src_read(s, 0, h, 32)) return NULL;
    n = rd16(h + 0x1C); base = 32 + (u64)n * 32;
    tab = (u8 *)malloc((size_t)n * 32);
    if (!tab) return NULL;
    if (!src_read(s, 32, tab, (size_t)n * 32) || !(a = new_archive(F_MA, (int)n))) { free(tab); return NULL; }
    for (i = 0; i < n; i++) {
        const u8 *e = tab + (size_t)i * 32; Entry *t = &a->e[i]; int k;
        for (k = 0; k < 12; k++) {
            u8 c = (u8)((e[2 + k] << 4) | (e[2 + k] >> 4));
            if (!c) break;
            t->name[k] = (char)c;
        }
        t->name[k] = 0;
        if (!t->name[0]) wsprintfA(t->name, "_noname%u", i);
        t->off = base + rd32(e + 16); t->size = rd32(e + 24); t->pal = -1;
    }
    free(tab);
    return a;
}

static size_t ma_lz(const u8 *s, size_t n, u8 *o, size_t osz);

/* 各件の展開後の大きさを、データの先頭の見出しから調べる */
static void fill_usize(Src *s, Archive *a) {
    int i;
    for (i = 0; i < a->n; i++) {
        Entry *t = &a->e[i]; u8 h[28];
        if (a->fmt != F_AR1) t->usize = t->size;   /* AR1 は索引を読むときに調べてある */
        switch (a->fmt) {
        case F_KCAP: case F_WA1:
            if (t->packed && t->size > 8 && src_read(s, t->off, h, 8)) t->usize = rd32(h + 4);
            break;
        case F_LAC:
            if (t->packed && t->size > 4 && src_read(s, t->off, h, t->size >= 8 ? 8 : 4))
                t->usize = (rd32(h) == t->size && t->size > 8) ? rd32(h + 4) : rd32(h);
            break;
        case F_MA:
            {
                /* 画像は名前に拡張子がないので、中身の先頭を見て ".ma" を付ける（拡張子で振り分けるビューアーのため） */
                u8 b[36 + 64], o[8]; size_t m = t->size < sizeof b ? t->size : sizeof b; int img = 0;
                if (m >= 8 && src_read(s, t->off, b, m)) {
                    if (m >= 36 && rd32(b + 4) == 0x4F4DF6AFu) {
                        t->usize = rd32(b + 24);
                        img = ma_lz(b + 36, m - 36, o, 8) == 8 && rd32(o + 4) == 0x756DF85Fu;
                    } else if (m >= 28 && rd32(b + 4) == 0x4BAD9503u) {
                        t->usize = t->size - 20;
                        img = rd32(b + 24) == 0x756DF85Fu;
                    }
                }
                if (img && !strchr(t->name, '.') && lstrlenA(t->name) < 190) lstrcatA(t->name, ".ma");
            }
            break;
        }
    }
    if (a->fmt == F_WA1)
        for (i = 0; i < a->n; i++)
            if (a->e[i].pal >= 0) a->e[i].usize = 12 + a->e[a->e[i].pal].usize + a->e[i].usize +
                                                           (a->e[i].msk ? a->e[a->e[i].msk - 1].usize : 0);
}

static Archive *load_archive0(Src *s);
static Archive *load_archive(Src *s) {
    Archive *a = load_archive0(s);
    if (a) fill_usize(s, a);
    return a;
}

static Archive *load_archive0(Src *s) {
    u8 h[2048]; size_t n = s->size < sizeof h ? (size_t)s->size : sizeof h;
    if (!src_read(s, 0, h, n)) return NULL;
    switch (detect(h, n, s->size)) {
    case F_KCAP: return load_kcap(s);
    case F_LAC: return load_lac(s);
    case F_LEAFPACK: return load_leafpack(s);
    case F_A: return load_a(s);
    case F_WA1: return load_wa1(s);
    case F_MA: return load_ma(s);
    case F_AR1: return load_ar1(s);
    }
    return NULL;
}

/* 同じ書庫を続けて開くことが多いので、最後に読んだ索引を覚えておく */
static CRITICAL_SECTION g_lock;
static struct { char path[MAX_PATH]; LONG_PTR base; FILETIME mt; u64 size; Archive *a; } g_cache;

/* 書庫の一覧はキャッシュする。ロックは一覧の受け渡しのときだけ持ち、読み込みや展開の間は持たない
   （呼び出し側のスレッドが途中で打ち切られても、ほかの呼び出しが止まらないように） */
static void unref_archive(Archive *a) {
    if (a && InterlockedDecrement(&a->ref) == 0) free_archive(a);
}

static Archive *get_archive(LPCSTR path, LONG_PTR base, int *err) {
    Src s; Archive *a = NULL, *old = NULL; FILETIME mt;
    *err = SPI_NOT_SUPPORT;
    if (!src_open(&s, path, base, 0)) { *err = SPI_FILE_READ; return NULL; }
    GetFileTime(s.h, NULL, NULL, &mt);
    EnterCriticalSection(&g_lock);
    if (g_cache.a && g_cache.base == base && g_cache.size == s.size && CompareFileTime(&g_cache.mt, &mt) == 0 &&
        lstrcmpiA(g_cache.path, path) == 0) {
        a = g_cache.a; InterlockedIncrement(&a->ref);
    }
    LeaveCriticalSection(&g_lock);
    if (!a && (a = load_archive(&s)) != NULL) {
        a->ref = 2;   /* キャッシュの分と呼び出し側の分 */
        EnterCriticalSection(&g_lock);
        old = g_cache.a;
        g_cache.a = a; g_cache.base = base; g_cache.size = s.size; g_cache.mt = mt;
        lstrcpynA(g_cache.path, path, MAX_PATH);
        LeaveCriticalSection(&g_lock);
        unref_archive(old);
    }
    src_close(&s);
    return a;
}

/* ---- 中身の展開 ---- */

/* ホワイトアルバム（1998）の LZ: フラグは下位ビットから（1 = そのまま）、参照 lo,hi は
   長さ (lo & 15) + 3（15 なら次の 1 バイトを足す）、位置 (hi << 4) | (lo >> 4)、2048 か 4096 バイトの窓。
   参照は書き込む前の窓の内容を読む。窓の初めの値は 0xFF
   （こみっくパーティーの透明度のデータは、まだ書いていない所の 0xFF を参照する） */
/* 窓の大きさを調べる。初音のないしょ！！は 4096、ほかは 2048。
   2048 以上の位置への参照が 1 つでもあれば 4096 とみなす */
static u32 wa1_window(const u8 *s, size_t n, size_t osz) {
    size_t p = 0, op = 0; int b;
    while (p < n && op < osz) {
        u32 f = s[p++];
        for (b = 0; b < 8 && p < n && op < osz; b++) {
            if ((f >> b) & 1) { p++; op++; }
            else {
                u32 lo;
                if (p + 1 >= n) return 2048;
                if (s[p + 1] & 0x80) return 4096;
                lo = s[p] & 15; p += 2; op += lo + 3;
                if (lo == 15 && p < n) op += s[p++];
            }
        }
    }
    return 2048;
}

static size_t wa1_lz(const u8 *s, size_t n, u8 *o, size_t osz) {
    u8 win[4096], tmp[300]; u32 wp = 0, wsz = wa1_window(s, n, osz), wm = wsz - 1; size_t p = 0, op = 0;
    u32 fill = 0;   /* 窓に書いた量。埋まるまでは、書いた範囲の終わりで先頭へ折り返す */
    memset(win, 0, sizeof win);
    while (p < n && op < osz) {
        u32 f = s[p++]; int b;
        for (b = 0; b < 8; b++) {
            if (p >= n || op >= osz) break;
            if ((f >> b) & 1) {
                u8 c = s[p++]; o[op++] = c; win[wp] = c; wp = (wp + 1) & wm;
                if (fill < wsz) fill++;
            } else {
                u32 lo, hi, ln, off, k;
                if (p + 1 >= n) { p = n; break; }
                lo = s[p]; hi = s[p + 1]; p += 2;
                ln = (lo & 15) + 3;
                if ((lo & 15) == 15 && p < n) ln += s[p++];
                off = (hi << 4) | (lo >> 4);
                for (k = 0; k < ln; k++) tmp[k] = fill ? win[(off + k) % fill] : 0;
                for (k = 0; k < ln && op < osz; k++) { o[op++] = tmp[k]; win[wp] = tmp[k]; wp = (wp + 1) & wm; if (fill < wsz) fill++; }
            }
        }
    }
    return op;
}

/* まじかる☆アンティークの LZ（1 バイト目でコードが決まる）
   00-7F: 距離 ((c & 3) << 8) | 次, 長さ (c >> 2) + 2 のコピー / 80-BF: (c & 0x3F) バイトそのまま
   C0-DF: 次のバイトを (c & 0x1F) + 2 個 / E0-FE: 0 を (c - 0xE0) + 2 個 / FF: 0 を 次 + 2 個 */
static size_t ma_lz(const u8 *s, size_t n, u8 *o, size_t osz) {
    size_t p = 0, op = 0;
#define NEXT() (p < n ? s[p++] : (p++, 0))
    while (p < n && op < osz) {
        u32 c = s[p++], k, ln;
        if (c < 0x80) {
            u32 d = NEXT() | ((c & 3) << 8);
            ln = (c >> 2) + 2;
            for (k = 0; k < ln && op < osz; k++, op++) o[op] = (d > 0 && d <= op) ? o[op - d] : 0;
        } else if (c < 0xC0) {
            ln = c & 0x3F;
            for (k = 0; k < ln && op < osz; k++) o[op++] = NEXT();
        } else if (c < 0xE0) {
            u8 v = (u8)NEXT(); ln = (c & 0x1F) + 2;
            for (k = 0; k < ln && op < osz; k++) o[op++] = v;
        } else {
            ln = c < 0xFF ? c - 0xE0 + 2 : (u32)NEXT() + 2;
            for (k = 0; k < ln && op < osz; k++) o[op++] = 0;
        }
    }
#undef NEXT
    return op;
}

static u8 *read_raw(Src *s, const Entry *t, int *err) {
    u8 *d = (u8 *)malloc(t->size ? t->size : 1);
    if (!d) { *err = SPI_NO_MEMORY; return NULL; }
    if (!src_read(s, t->off, d, t->size)) { free(d); *err = SPI_FILE_READ; return NULL; }
    return d;
}

#define MAX_OUT 0x20000000u

/* 1 件を展開して返す（*out_n に大きさ） */
static u8 *extract(Src *s, Archive *a, int idx, size_t *out_n, int *err) {
    const Entry *t = &a->e[idx];
    u8 *d = read_raw(s, t, err), *o = NULL; size_t n = t->size;
    if (!d) return NULL;
    *err = SPI_OK;
    switch (a->fmt) {
    case F_KCAP:
        if (t->packed && n > 8) {
            u32 us = rd32(d + 4);
            if (us > MAX_OUT || !(o = (u8 *)calloc(us ? us : 1, 1))) { *err = SPI_NO_MEMORY; break; }
            lzss_lsb(d + 8, n - 8, o, us); *out_n = us;
        }
        break;
    case F_LAC:
        if (t->packed && n > 4) {
            u8 *p = d; u32 us;
            if (rd32(p) == n && n > 8) { p += 4; n -= 4; }
            us = rd32(p);
            if (us > MAX_OUT || !(o = (u8 *)calloc(us ? us : 1, 1))) { *err = SPI_NO_MEMORY; break; }
            lzss_lsb(p + 4, n - 4, o, us); *out_n = us;
        }
        break;
    case F_LEAFPACK:
        lp_dec(d, n, a->key, a->keylen, 0);
        break;
    case F_WA1:
        if (t->packed && n > 8) {
            u32 us = rd32(d + 4);
            if (us > MAX_OUT || !(o = (u8 *)calloc(us ? us : 1, 1))) { *err = SPI_NO_MEMORY; break; }
            wa1_lz(d + 8, n - 8, o, us); *out_n = us;
        }
        break;
    case F_MA:
        if (n >= 36 && rd32(d + 4) == 0x4F4DF6AFu) {
            u32 us = rd32(d + 24);
            if (us > MAX_OUT || !(o = (u8 *)calloc(us ? us : 1, 1))) { *err = SPI_NO_MEMORY; break; }
            ma_lz(d + 36, n - 36, o, us); *out_n = us;
        } else if (n >= 20 && rd32(d + 4) == 0x4BAD9503u) {
            memmove(d, d + 20, n - 20); n -= 20;
        }
        break;
    case F_AR1:
        {
            size_t kl = (size_t)(d[4] ^ a->key[0]), m = n - 5 - kl, i;
            for (i = 0; i < m; i++) d[5 + kl + i] ^= d[5 + i % kl];
            memmove(d, d + 5 + kl, m); n = m;
            if (t->sub) {   /* 1 枚だけの cz10 に作り直す */
                u32 cnt = rd32(d + 4), j; size_t p = 8 + 16 * (size_t)cnt, sz;
                for (j = 0; j + 1 < (u32)t->sub; j++) p += rd32(d + 16 + 16 * j);
                sz = rd32(d + 16 + 16 * j);
                if (p > n || sz > n - p) { *err = SPI_BROKEN; break; }
                memmove(d + 8, d + 8 + 16 * j, 16); d[4] = 1; d[5] = d[6] = d[7] = 0;
                memmove(d + 24, d + p, sz); n = 24 + sz;
            }
        }
        break;
    }
    if (*err) { free(d); return NULL; }
    if (o) { free(d); return o; }
    *out_n = n;
    return d;
}

/* WA1 の .grp は対の .c16 と合わせて "LEAFGRP\0" + 種類 (u32) + c16 + grp の形で出す（ifleafu で表示できる）。
   種類 0: grp は 幅・高さ + 画素（ホワイトアルバム）
   種類 1: grp は x・y・幅・高さ + 画素（こみっくパーティー）。画素の後ろに余りがあることがある
   種類 3: 1 の後ろに、8bit の透明度（.msk、幅×高さ）が続く */
static u32 grp_kind(const u8 *g, size_t n) {
    size_t w, h;
    if (n < 8 || 4 + (size_t)rd16(g) * rd16(g + 2) == n) return 0;
    w = rd16(g + 4); h = rd16(g + 6);
    return w && h && w <= 4096 && h <= 4096 && 8 + w * h <= n;
}

static u8 *extract_entry(Src *s, Archive *a, int idx, size_t *out_n, int *err) {
    u8 *g, *c, *o, *m = NULL; size_t gn, cn, mn = 0; u32 kind;
    if (a->fmt != F_WA1 || a->e[idx].pal < 0) return extract(s, a, idx, out_n, err);
    if (!(g = extract(s, a, idx, &gn, err))) return NULL;
    if (!(c = extract(s, a, a->e[idx].pal, &cn, err))) { free(g); return NULL; }
    kind = grp_kind(g, gn);
    if (a->e[idx].msk) {
        if (!(m = extract(s, a, a->e[idx].msk - 1, &mn, err))) { free(g); free(c); return NULL; }
        if (kind && mn >= (size_t)rd16(g + 4) * rd16(g + 6)) kind = 3;
    }
    o = (u8 *)malloc(12 + cn + gn + mn);
    if (o) {
        memcpy(o, "LEAFGRP\0\0\0\0\0", 12); memcpy(o + 12, c, cn); memcpy(o + 12 + cn, g, gn);
        o[8] = (u8)kind;
        if (m) memcpy(o + 12 + cn + gn, m, mn);
        *out_n = 12 + cn + gn + mn;
    } else *err = SPI_NO_MEMORY;
    free(g); free(c); free(m);
    return o;
}

static void fill_info(SpiFileInfo *fi, const Archive *a, int i) {
    const Entry *t = &a->e[i];
    memset(fi, 0, sizeof *fi);
    memcpy(fi->method, METHOD[a->fmt], strlen(METHOD[a->fmt]));
    fi->position = (ULONG_PTR)i + 1;    /* 0 を避けるため 1 から数える */
    fi->compsize = t->size;
    fi->filesize = t->usize;
    lstrcpynA(fi->filename, t->name, 200);
}

/* ---- Susie プラグインの関数 ---- */
int WINAPI GetPluginInfo(int infono, LPSTR buf, int buflen) {
    switch (infono) {
    case 0: return set_info(buf, buflen, "00AM");
    case 1: return set_info(buf, buflen, PLUGIN_NAME);
    case 2: return set_info(buf, buflen, "*.pak;*.a;*.ar1");
    case 3: return set_info(buf, buflen, "Leaf archive (KCAP/LAC/LEAFPACK/A/WHITE ALBUM/Comic Party/Magical Antique)");
    }
    return 0;
}

int WINAPI IsSupported(LPCSTR filename, void *dw) {
    u8 h[2048]; size_t n = read_head(dw, h, sizeof h); u64 total = (u64)-1;
    if (filename) {
        WIN32_FILE_ATTRIBUTE_DATA fa;
        if (GetFileAttributesExA(filename, GetFileExInfoStandard, &fa))
            total = (u64)fa.nFileSizeHigh << 32 | fa.nFileSizeLow;
    }
    return detect(h, n, total) != F_NONE;
}

int WINAPI GetArchiveInfo(LPCSTR buf, LONG_PTR len, unsigned int flag, HLOCAL *lphInf) {
    Archive *a; int err, i, k = 0, own = 0; SpiFileInfo *fi; HLOCAL hl;
    if (!lphInf) return SPI_OTHER;
    *lphInf = NULL;
    if ((flag & 7) == 0) {
        a = get_archive(buf, len, &err);
        if (!a) return err;
    } else {
        Src s;
        src_open(&s, buf, len, flag);
        a = load_archive(&s);
        if (!a) return SPI_NOT_SUPPORT;
        own = 1;
    }
    hl = LocalAlloc(LMEM_MOVEABLE | LMEM_ZEROINIT, sizeof(SpiFileInfo) * ((size_t)a->n + 1));
    if (hl) {
        fi = (SpiFileInfo *)LocalLock(hl);
        for (i = 0; i < a->n; i++) if (!a->e[i].hidden) fill_info(&fi[k++], a, i);
        LocalUnlock(hl);
        *lphInf = hl;
    }
    if (own) free_archive(a); else unref_archive(a);
    return hl ? SPI_OK : SPI_NO_MEMORY;
}

int WINAPI GetFileInfo(LPCSTR buf, LONG_PTR len, LPCSTR filename, unsigned int flag, SpiFileInfo *lpInfo) {
    Archive *a; int err, i, found = 0;
    if ((flag & 7) != 0) return SPI_NO_FUNCTION;
    if (!(a = get_archive(buf, len, &err))) return err;
    for (i = 0; i < a->n && !found; i++) {
        if (a->e[i].hidden) continue;
        if ((flag & 0x80) ? lstrcmpiA(a->e[i].name, filename) == 0 : strcmp(a->e[i].name, filename) == 0) {
            fill_info(lpInfo, a, i); found = 1;
        }
    }
    unref_archive(a);
    return found ? SPI_OK : SPI_OTHER;
}

int WINAPI GetFile(LPCSTR src, LONG_PTR len, LPSTR dest, unsigned int flag, SpiProgress cb, LONG_PTR lData) {
    Archive *a; int err, idx = (int)len - 1; Src s; u8 *data; size_t n = 0;
    if ((flag & 7) != 0) return SPI_NO_FUNCTION;   /* メモリ上の書庫からの取り出しは未対応 */
    if (((flag >> 8) & 7) > 1) return SPI_NO_FUNCTION;   /* 出力先は 0（ファイル）と 1（メモリー）だけ。ほかの値は未対応と返す */
    if (cb && cb(0, 1, lData)) return SPI_ABORT;
    if (!(a = get_archive(src, 0, &err))) return err;
    if (idx < 0 || idx >= a->n) { unref_archive(a); return SPI_OTHER; }
    if (!src_open(&s, src, 0, 0)) { unref_archive(a); return SPI_FILE_READ; }
    data = extract_entry(&s, a, idx, &n, &err);
    src_close(&s);
    if (!data) { unref_archive(a); return err; }
    if (((flag >> 8) & 7) == 1) {
        HLOCAL h = LocalAlloc(LMEM_MOVEABLE, n ? n : 1);
        if (!h) err = SPI_NO_MEMORY;
        else { memcpy(LocalLock(h), data, n); LocalUnlock(h); *(HLOCAL *)dest = h; }
    } else {
        char path[MAX_PATH * 2]; const char *base = a->e[idx].name, *p; HANDLE fh; DWORD wr = 0;
        for (p = base; *p; p = CharNextA(p)) if (*p == '\\' || *p == '/') base = p + 1;
        wsprintfA(path, "%s\\%s", dest, base);
        fh = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (fh == INVALID_HANDLE_VALUE) err = SPI_FILE_WRITE;
        else {
            if (!WriteFile(fh, data, (DWORD)n, &wr, NULL) || wr != n) err = SPI_FILE_WRITE;
            CloseHandle(fh);
        }
    }
    unref_archive(a);
    free(data);
    if (!err && cb && cb(1, 1, lData)) return SPI_ABORT;
    return err;
}

int WINAPI ConfigurationDlg(HWND parent, int fnc) {
    (void)fnc;
    MessageBoxW(parent, WPLUGIN_NAME L"\n\nLeaf 作品の書庫を開く非公式プラグインです。設定項目はありません。",
                L"axleafu", MB_OK | MB_ICONINFORMATION);
    return SPI_OK;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved) {
    (void)inst; (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) InitializeCriticalSection(&g_lock);
    else if (reason == DLL_PROCESS_DETACH) { unref_archive(g_cache.a); g_cache.a = NULL; DeleteCriticalSection(&g_lock); }
    return TRUE;
}
