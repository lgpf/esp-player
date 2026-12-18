// Leitor de .wsz: zip (stored/deflate) + BMP 1/4/8/16/24/32 bits (com RLE8/RLE4) + viscolor/pledit.
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <ctype.h>
#include <strings.h>
#include "skin.h"
#include "esp_heap_caps.h"

#ifdef HOST
#include <zlib.h>
static bool inflate_raw(const uint8_t *src, size_t n, uint8_t *dst, size_t outn)
{
    z_stream z = {0};
    if (inflateInit2(&z, -15) != Z_OK) return false;
    z.next_in = (Bytef *)src; z.avail_in = n; z.next_out = dst; z.avail_out = outn;
    int r = inflate(&z, Z_FINISH);
    inflateEnd(&z);
    return r == Z_STREAM_END && z.total_out == outn;
}
#else
#include "miniz.h"
static bool inflate_raw(const uint8_t *src, size_t n, uint8_t *dst, size_t outn)
{
    tinfl_decompressor *d = heap_caps_malloc(sizeof(tinfl_decompressor), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!d) d = heap_caps_malloc(sizeof(tinfl_decompressor), MALLOC_CAP_SPIRAM);      // RAM interna cheia (WiFi + voz)
    if (!d) return false;
    tinfl_init(d);
    size_t in = n, out = outn;
    tinfl_status s = tinfl_decompress(d, src, &in, dst, dst, &out, TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    free(d);
    return s == TINFL_STATUS_DONE && out == outn;
}
#endif

wsz_t WZ;

static uint16_t c565(uint8_t r, uint8_t g, uint8_t b)
{
    uint16_t c = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
    return (c >> 8) | (c << 8);
}
static uint32_t rd16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

// ---------------- zip ----------------
typedef struct { const uint8_t *z; size_t n; const uint8_t *cd; int ncd; } zip_t;

static bool zip_open(zip_t *Z, const uint8_t *z, size_t n)
{
    Z->z = z; Z->n = n;
    if (n < 22) return false;
    size_t lim = n > 65557 ? n - 65557 : 0;
    for (size_t i = n - 22; i + 1 > lim; i--) {
        if (rd32(z + i) == 0x06054b50) {
            Z->ncd = rd16(z + i + 10);
            size_t off = rd32(z + i + 16);
            if (off >= n) return false;
            Z->cd = z + off;
            return true;
        }
        if (i == 0) break;
    }
    return false;
}

// procura pelo nome do arquivo (sem pasta, sem diferenciar maiusculas); devolve buffer alocado
static uint8_t *zip_get(zip_t *Z, const char *name, size_t *outn)
{
    const uint8_t *p = Z->cd, *end = Z->z + Z->n;
    for (int i = 0; i < Z->ncd && p + 46 <= end && rd32(p) == 0x02014b50; i++) {
        int meth = rd16(p + 10), nl = rd16(p + 28), el = rd16(p + 30), cl = rd16(p + 32);
        size_t csz = rd32(p + 20), usz = rd32(p + 24), lho = rd32(p + 42);
        const char *fn = (const char *)p + 46;
        const char *base = fn; for (int k = 0; k < nl; k++) if (fn[k] == '/' || fn[k] == '\\') base = fn + k + 1;
        int bl = nl - (base - fn);
        if (bl == (int)strlen(name) && !strncasecmp(base, name, bl) && lho + 30 <= Z->n) {
            const uint8_t *lh = Z->z + lho;
            if (rd32(lh) != 0x04034b50) return NULL;
            const uint8_t *data = lh + 30 + rd16(lh + 26) + rd16(lh + 28);
            if (data + csz > end || usz > 4 * 1024 * 1024) return NULL;
            uint8_t *o = heap_caps_malloc(usz + 1, MALLOC_CAP_SPIRAM);
            if (!o) return NULL;
            bool ok = meth == 0 ? (memcpy(o, data, usz), csz == usz) : meth == 8 ? inflate_raw(data, csz, o, usz) : false;
            if (!ok) { free(o); return NULL; }
            o[usz] = 0; *outn = usz;
            return o;
        }
        p += 46 + nl + el + cl;
    }
    return NULL;
}

// ---------------- bmp ----------------
static bool bmp_decode(const uint8_t *b, size_t n, img_t *im)
{
    if (n < 26 || b[0] != 'B' || b[1] != 'M') return false;
    uint32_t off = rd32(b + 10), hs = rd32(b + 14);
    int w, h, bpp, comp = 0, ncol = 0;
    if (hs == 12) { w = rd16(b + 18); h = (int16_t)rd16(b + 20); bpp = rd16(b + 24); }
    else { if (n < 54) return false; w = (int32_t)rd32(b + 18); h = (int32_t)rd32(b + 22); bpp = rd16(b + 28); comp = rd32(b + 30); ncol = rd32(b + 46); }
    bool topdown = h < 0; if (topdown) h = -h;
    if (w <= 0 || h <= 0 || w > 2048 || h > 2048 || off >= n) return false;
    int pe = hs == 12 ? 3 : 4;
    if (bpp <= 8 && !ncol) ncol = 1 << bpp;
    uint16_t pal[256] = {0};
    const uint8_t *pp = b + 14 + hs;
    for (int i = 0; i < ncol && i < 256 && pp + i * pe + 3 <= b + n; i++) pal[i] = c565(pp[i * pe + 2], pp[i * pe + 1], pp[i * pe]);
    uint16_t *px = heap_caps_calloc(w * h, 2, MALLOC_CAP_SPIRAM);
    if (!px) return false;
    const uint8_t *d = b + off, *e = b + n;
#define PUT(x, y, c) do { int _x = (x), _y = (y); if (_x >= 0 && _x < w && _y >= 0 && _y < h) px[(topdown ? _y : h - 1 - _y) * w + _x] = (c); } while (0)
    if (comp == 1 || comp == 2) {                       // RLE8 / RLE4 (linhas de baixo para cima)
        int x = 0, y = 0;
        while (d + 1 < e) {
            int a = *d++, c = *d++;
            if (a) {
                for (int k = 0; k < a; k++) PUT(x++, y, pal[comp == 1 ? c : (k & 1 ? c & 15 : c >> 4)]);
            } else if (c == 0) { x = 0; y++; }
            else if (c == 1) break;
            else if (c == 2) { if (d + 1 >= e) break; x += d[0]; y += d[1]; d += 2; }
            else {
                for (int k = 0; k < c && d < e; k++) {
                    int v = comp == 1 ? d[k] : (k & 1 ? d[k / 2] & 15 : d[k / 2] >> 4);
                    PUT(x++, y, pal[v]);
                }
                int used = comp == 1 ? c : (c + 1) / 2;
                d += (used + 1) & ~1;
            }
        }
    } else if (comp == 0 || comp == 3) {
        int stride = ((w * bpp + 31) / 32) * 4;
        for (int y = 0; y < h; y++) {
            const uint8_t *r = d + (size_t)y * stride;
            if (r + stride > e) break;
            for (int x = 0; x < w; x++) {
                uint16_t c;
                switch (bpp) {
                case 1: c = pal[(r[x >> 3] >> (7 - (x & 7))) & 1]; break;
                case 4: c = pal[(x & 1) ? r[x >> 1] & 15 : r[x >> 1] >> 4]; break;
                case 8: c = pal[r[x]]; break;
                case 16: { uint16_t v = rd16(r + x * 2);
                           if (comp == 3) c = (v >> 8) | (v << 8);                        // assume 565
                           else c = c565((v >> 7) & 0xF8, (v >> 2) & 0xF8, (v << 3) & 0xF8); break; }
                case 24: c = c565(r[x * 3 + 2], r[x * 3 + 1], r[x * 3]); break;
                case 32: c = c565(r[x * 4 + 2], r[x * 4 + 1], r[x * 4]); break;
                default: c = 0;
                }
                px[(topdown ? y : h - 1 - y) * w + x] = c;
            }
        }
    } else { free(px); return false; }
#undef PUT
    im->w = w; im->h = h; im->px = px;
    return true;
}

static void img_load(zip_t *Z, const char *name, img_t *im)
{
    size_t n; uint8_t *b = zip_get(Z, name, &n);
    memset(im, 0, sizeof *im);
    if (b) { bmp_decode(b, n, im); free(b); }
}

static const uint32_t VDEF[24] = {0x000000,0x181818,0xef3110,0xce2921,0xd65a00,0xd66600,0xd67300,0xc67b08,0xdea518,0xd6b521,0xbdde29,0x94de21,
                                  0x29ce10,0x32be10,0x39b510,0x319c08,0x298c00,0x188408,0xffffff,0xd6d6de,0xadadc6,0x8c8ca5,0x6b6b8c,0xffffff};

void wsz_free(void)
{
    img_t *a = &WZ.main;
    for (int i = 0; i < 14; i++) free(a[i].px);
    memset(&WZ, 0, sizeof WZ);
}

bool wsz_load(const char *path, char *err, int errmax)
{
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(err, errmax, "NAO ABRIU O ARQUIVO"); return false; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > 3 * 1024 * 1024) { fclose(f); snprintf(err, errmax, "ARQUIVO .WSZ GRANDE DEMAIS"); return false; }
    uint8_t *z = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    if (!z || fread(z, 1, n, f) != (size_t)n) { fclose(f); free(z); snprintf(err, errmax, "ERRO LENDO O CARTAO"); return false; }
    fclose(f);
    zip_t Z;
    if (!zip_open(&Z, z, n)) { free(z); snprintf(err, errmax, "ARQUIVO .WSZ INVALIDO"); return false; }
    wsz_free();
    static const char *NM[14] = {"main.bmp", "titlebar.bmp", "cbuttons.bmp", "text.bmp", "numbers.bmp", "nums_ex.bmp", "posbar.bmp",
                                 "volume.bmp", "balance.bmp", "shufrep.bmp", "monoster.bmp", "playpaus.bmp", "eqmain.bmp", "pledit.bmp"};
    img_t *a = &WZ.main;
    for (int i = 0; i < 14; i++) img_load(&Z, NM[i], &a[i]);
    if (!WZ.main.px) { free(z); wsz_free(); snprintf(err, errmax, "SKIN SEM MAIN.BMP"); return false; }
    if (!WZ.balance.px && WZ.volume.px) {                 // skins antigas usam o volume no balanco
        WZ.balance.w = WZ.volume.w; WZ.balance.h = WZ.volume.h;
        WZ.balance.px = heap_caps_malloc(WZ.volume.w * WZ.volume.h * 2, MALLOC_CAP_SPIRAM);
        if (WZ.balance.px) memcpy(WZ.balance.px, WZ.volume.px, WZ.volume.w * WZ.volume.h * 2);
    }
    if (WZ.eqmain.px && WZ.eqmain.h >= 313 && WZ.eqmain.w > 115) {
        for (int i = 0; i < 19; i++) WZ.eqline[i] = WZ.eqmain.px[(294 + i) * WZ.eqmain.w + 115];
        WZ.has_eqline = true;
    }
    memcpy(WZ.vc, VDEF, sizeof VDEF);
    size_t tn; char *t = (char *)zip_get(&Z, "viscolor.txt", &tn);
    if (t) {
        int k = 0;
        for (char *l = t; l && *l && k < 24; ) {
            int r, g, b;
            char *s = l; while (*s == ' ' || *s == '\t') s++;
            if (sscanf(s, "%d , %d , %d", &r, &g, &b) == 3 || sscanf(s, "%d,%d,%d", &r, &g, &b) == 3)
                WZ.vc[k++] = (r & 255) << 16 | (g & 255) << 8 | (b & 255);
            l = strchr(l, '\n'); if (l) l++;
        }
        free(t);
    }
    WZ.pl_normal = 0x00ff00; WZ.pl_current = 0xffffff; WZ.pl_normalbg = 0x000000; WZ.pl_selbg = 0x0000c6;
    t = (char *)zip_get(&Z, "pledit.txt", &tn);
    if (t) {
        for (char *l = t; l && *l; ) {
            char key[24]; int i = 0; char *s = l;
            while (*s == ' ' || *s == '\t') s++;
            while ((isalnum((unsigned char)*s)) && i < 23) key[i++] = *s++;
            key[i] = 0;
            while (*s == ' ' || *s == '=' || *s == '\t') s++;
            if (*s == '#') s++;
            unsigned v;
            if (i && sscanf(s, "%6x", &v) == 1) {
                if (!strcasecmp(key, "Normal")) WZ.pl_normal = v;
                else if (!strcasecmp(key, "Current")) WZ.pl_current = v;
                else if (!strcasecmp(key, "NormalBG")) WZ.pl_normalbg = v;
                else if (!strcasecmp(key, "SelectedBG")) WZ.pl_selbg = v;
            }
            l = strchr(l, '\n'); if (l) l++;
        }
        free(t);
    }
    free(z);
    return true;
}
