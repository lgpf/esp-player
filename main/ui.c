// Interface estilo Winamp 2.x (porte do simulador) desenhada no framebuffer.
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <math.h>
#include <strings.h>
#include <dirent.h>
#include "app.h"
#include "esp_heap_caps.h"
#include "skin.h"

#define VERSAO "0.9.2 BETA"

// ======================= skins internas =======================
typedef struct {
    const char *name; bool light;
    uint32_t c[18]; uint32_t sp[3];
} skin_src_t;
enum { FR, HI, LO, TB1, TB2, TBT, BTN, BTNHI, BTNLO, ICON, LCD, LCDT, LCDD, SEL, PLT, PLC, PLBG, LAB };
static const skin_src_t SKS[] = {
 {"CLASSICA", 0, {0x2e3240,0x5a6177,0x14161c,0x7a6a30,0xd9bf5a,0xece6cf,0xa9aebc,0xdcdfe6,0x5d6170,0x1b1d24,0x000000,0x2bf03a,0x0c3010,0x1d2a8c,0x2bf03a,0xffffff,0x000000,0xc9cdd8},{0x1fbf2c,0xe8e02a,0xe8402a}},
 {"BASE", 1, {0xbfc3c9,0xf3f4f6,0x6e737b,0x0b2a7a,0x3b6fd8,0x0b1a44,0xd3d6db,0xffffff,0x7c8189,0x1a1d22,0x0b1a10,0x7dff8a,0x1a3a20,0x2a56c6,0x1a1d22,0x0b2a7a,0xffffff,0x262a30},{0x20b040,0xe0d020,0xe04020}},
 {"NOITE", 0, {0x121a2e,0x2c3d66,0x060910,0x123a5a,0x2fb7d6,0xd9f6ff,0x2a3a5c,0x56709f,0x0b1120,0xcdeeff,0x020610,0x43e0ff,0x0a2636,0x204a8a,0x43e0ff,0xffffff,0x020610,0x9fb6d8},{0x1d6cff,0x43e0ff,0xff4fd8}},
 {"AMBAR", 0, {0x2a2018,0x5a4632,0x120c08,0x6a3a10,0xff9a2a,0xffe2b8,0x3a2c20,0x6a5440,0x140e09,0xffb547,0x0c0702,0xffb547,0x3a2408,0x7a3a0a,0xffb547,0xffffff,0x0c0702,0xd9b98f},{0xff7a00,0xffb547,0xfff0a0}},
 {"CROMO", 1, {0xd7dade,0xffffff,0x7d838c,0x8a1a1a,0xe03a2a,0x3a0e0a,0xe8eaee,0xffffff,0x8a9098,0x202328,0x101418,0xff5a4a,0x3a1612,0xc8302a,0x202328,0xc8302a,0xf4f5f7,0x30343a},{0xff5a4a,0xffb040,0xffffff}},
 {"OCEANO", 0, {0x0f3a40,0x2a6a72,0x06191c,0x0a5a5a,0x4fe0c8,0xd8fff6,0x1d5a60,0x3f8a90,0x082426,0xd8fff6,0x021214,0x4fe0c8,0x0a3a36,0x127a72,0x4fe0c8,0xffffff,0x021214,0x9fd8d0},{0x1a8aff,0x4fe0c8,0xd8fff6}},
};
#define NSK (int)(sizeof SKS / sizeof SKS[0])
typedef struct { uint16_t c[18], cols[16]; bool light; } skin_t;
static skin_t SKT[NSK], *SK;
static int skin_idx;
static skin_t SKW;          // cores derivadas da .wsz carregada
static bool use_wsz;
static uint16_t WHITE, BLACK, GREY;

static uint16_t rgb(uint32_t h)
{
    uint16_t c = ((h >> 8) & 0xF800) | ((h >> 5) & 0x07E0) | ((h >> 3) & 0x1F);
    return (c >> 8) | (c << 8);
}
static uint32_t mix(uint32_t a, uint32_t b, float t)
{
    uint32_t r = 0;
    for (int s = 0; s < 24; s += 8) {
        int x = (a >> s) & 255, y = (b >> s) & 255;
        r |= (uint32_t)(x + (y - x) * t + 0.5f) << s;
    }
    return r;
}
#define C(n) (SK->c[n])

// ======================= desenho basico =======================
static int clx0 = 0, cly0 = 0, clx1 = W, cly1 = H;
static void clip(int x, int y, int w, int h) { clx0 = x; cly0 = y; clx1 = x + w; cly1 = y + h; }
static void noclip(void) { clx0 = cly0 = 0; clx1 = W; cly1 = H; }

static void rect(int x, int y, int w, int h, uint16_t c)
{
    int x1 = x + w, y1 = y + h;
    if (x < clx0) x = clx0; if (y < cly0) y = cly0;
    if (x1 > clx1) x1 = clx1; if (y1 > cly1) y1 = cly1;
    if (x >= x1 || y >= y1) return;
    for (int j = y; j < y1; j++) {
        uint16_t *p = fb + j * W + x;
        for (int i = x; i < x1; i++) *p++ = c;
    }
}
static inline void px(int x, int y, uint16_t c) { if (x >= clx0 && x < clx1 && y >= cly0 && y < cly1) fb[y * W + x] = c; }

static const char *FT[96];   // glifos 3x5 por linha (bits 4,2,1)
static void font_init(void)
{
    static const struct { char c; const char *g; } T[] = {
        {'A',"25755"},{'B',"65656"},{'C',"34443"},{'D',"65556"},{'E',"74647"},{'F',"74644"},{'G',"34553"},{'H',"55755"},{'I',"72227"},{'J',"11152"},
        {'K',"55655"},{'L',"44447"},{'M',"57755"},{'N',"65555"},{'O',"25552"},{'P',"65644"},{'Q',"25563"},{'R',"65655"},{'S',"34216"},{'T',"72222"},
        {'U',"55557"},{'V',"55552"},{'W',"55775"},{'X',"55255"},{'Y',"55222"},{'Z',"71247"},{'0',"75557"},{'1',"26227"},{'2',"61247"},{'3',"61216"},
        {'4',"55711"},{'5',"74616"},{'6',"34652"},{'7',"71222"},{'8',"25252"},{'9',"25316"},{' ',"00000"},{'.',"00002"},{',',"00024"},{':',"02020"},
        {'-',"00700"},{'+',"02720"},{'/',"11244"},{'(',"24442"},{')',"21112"},{'\'',"22000"},{'!',"22202"},{'?',"61202"},{'*',"05250"},{'#',"57575"},
        {'&',"25253"},{'=',"07070"},{'%',"51245"},{'<',"12421"},{'>',"42124"},{'[',"64446"},{']',"31113"},{'_',"00007"},
    };
    for (int i = 0; i < 96; i++) FT[i] = NULL;
    for (unsigned i = 0; i < sizeof T / sizeof T[0]; i++) FT[T[i].c - 32] = T[i].g;
}

// UTF-8 -> maiusculas ASCII sem acento
static void norm(const char *s, char *o, int max)
{
    static const char L1[] = "AAAAAAACEEEEIIIIDNOOOOOXOUUUUYPSAAAAAAACEEEEIIIIDNOOOOO/OUUUUYPY";
    int n = 0;
    const uint8_t *p = (const uint8_t *)s;
    while (*p && n < max - 1) {
        unsigned c = *p++;
        if (c >= 0xC0 && c < 0xE0 && (*p & 0xC0) == 0x80) { c = (c & 31) << 6 | (*p++ & 63); }
        else if (c >= 0xE0 && c < 0xF0) { int k = 0; while (k < 2 && (*p & 0xC0) == 0x80) { p++; k++; } c = '?'; }
        else if (c >= 0xF0) { int k = 0; while (k < 3 && (*p & 0xC0) == 0x80) { p++; k++; } c = '?'; }
        else if (c >= 0x80) c = '?';
        if (c >= 0xC0 && c <= 0xFF) c = L1[c - 0xC0];
        else if (c >= 0x80) c = c == 0xAA ? 'A' : c == 0xBA ? 'O' : '?';
        if (c >= 'a' && c <= 'z') c -= 32;
        if (c == '\t') c = ' ';
        o[n++] = c;
    }
    o[n] = 0;
}

static void txtn(const char *s, int x, int y, uint16_t c)   // ja normalizado
{
    for (; *s; s++, x += 4) {
        if (*s == ' ') continue;
        const char *g = (*s >= 32 && *s < 128) ? FT[*s - 32] : NULL;
        if (!g) g = FT['?' - 32];
        for (int r = 0; r < 5; r++) {
            int b = g[r] - '0';
            if (b & 4) px(x, y + r, c);
            if (b & 2) px(x + 1, y + r, c);
            if (b & 1) px(x + 2, y + r, c);
        }
    }
}
static void txt2(const char *s, int x, int y, uint16_t c)   // fonte 3x5 em dobro (6x10)
{
    char b[120]; norm(s, b, sizeof b);
    for (const char *p = b; *p; p++, x += 8) {
        const char *g = (*p > 32 && *p < 128) ? FT[*p - 32] : NULL;
        if (*p == ' ') continue;
        if (!g) g = FT['?' - 32];
        for (int r = 0; r < 5; r++) { int bb = g[r] - '0';
            for (int k = 0; k < 3; k++) if (bb & (4 >> k)) { px(x + k * 2, y + r * 2, c); px(x + k * 2 + 1, y + r * 2, c); px(x + k * 2, y + r * 2 + 1, c); px(x + k * 2 + 1, y + r * 2 + 1, c); } }
    }
}
static void txt(const char *s, int x, int y, uint16_t c) { char b[200]; norm(s, b, sizeof b); txtn(b, x, y, c); }
static int tw(const char *s) { char b[200]; norm(s, b, sizeof b); return strlen(b) * 4; }
static void txtcut(const char *s, int n, int x, int y, uint16_t c)
{
    char b[200]; norm(s, b, sizeof b);
    if ((int)strlen(b) > n && n > 1) { b[n - 1] = '.'; b[n] = 0; }
    txtn(b, x, y, c);
}
static void txtcut2(const char *s, int n, int x, int y, uint16_t c)   // fonte dobrada, cortada em n letras
{
    char b[200]; norm(s, b, sizeof b);
    if ((int)strlen(b) > n && n > 1) { b[n - 1] = '.'; b[n] = 0; }
    txt2(b, x, y, c);
}
static void fmt(int t, char *o)
{
    if (t < 0) { strcpy(o, "--:--"); return; }
    sprintf(o, "%02d:%02d", (t / 60) % 100, t % 60);
}
static int clampi(int v, int a, int b) { return v < a ? a : v > b ? b : v; }
static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }

// ======================= regioes de toque =======================
enum { EV_DOWN, EV_MOVE, EV_UP, EV_TAP };
typedef void (*hfn)(int ev, int arg, int x, int y);
typedef struct { int16_t x, y, w, h; int key; hfn fn; int arg; bool drag; } reg_t;
static reg_t R[96]; static int nR;
static int pk;               // tecla pressionada (desenho afundado)
static void reg(int x, int y, int w, int h, int key, hfn fn, int arg, bool drag)
{
    if (nR < 96) R[nR++] = (reg_t){ x, y, w, h, key, fn, arg, drag };
}

static void bev(int x, int y, int w, int h, bool down)
{
    rect(x, y, w, h, C(BTN));
    uint16_t a = down ? C(BTNLO) : C(BTNHI), b = down ? C(BTNHI) : C(BTNLO);
    rect(x, y, w, 1, a); rect(x, y, 1, h, a); rect(x, y + h - 1, w, 1, b); rect(x + w - 1, y, 1, h, b);
}
static void inset(int x, int y, int w, int h, uint16_t bg)
{
    rect(x, y, w, h, C(LO)); rect(x + 1, y + 1, w - 1, h - 1, C(HI)); rect(x + 1, y + 1, w - 2, h - 2, bg);
}
static void triR(int x, int y, int n, uint16_t c) { for (int i = 0; i < 2 * n - 1; i++) rect(x, y + i, n - abs(i - (n - 1)), 1, c); }
static void triL(int x, int y, int n, uint16_t c) { for (int i = 0; i < 2 * n - 1; i++) { int w = n - abs(i - (n - 1)); rect(x + n - w, y + i, w, 1, c); } }

enum { K_NONE, K_CLOSE, K_CL0, K_VOL = 10, K_BAL, K_EQB, K_PLB, K_POS, K_PREV, K_PLAY, K_PAUSE, K_STOP, K_NEXT, K_EJ, K_SHUF, K_REP,
       K_EQON, K_AUTO, K_PRES, K_PRE, K_B0, K_PR0 = 50, K_ADD = 70, K_REM, K_RAD, K_M0, K_SKB = 90, K_DIRB, K_TOCAR, K_TUDO, K_DIAG, K_LISTA };

static void hgo(int ev, int arg, int x, int y);
static void win(int x, int y, int w, int h, const char *title, bool closer)
{
    rect(x, y, w, h, C(FR)); rect(x, y, w, 1, C(HI)); rect(x, y, 1, h, C(HI)); rect(x, y + h - 1, w, 1, C(LO)); rect(x + w - 1, y, 1, h, C(LO));
    int t = tw(title) + 8, tx = x + (w - t) / 2;
    for (int i = 0; i < 4; i++) {
        uint16_t c = i % 2 ? C(TB1) : C(TB2);
        rect(x + 4, y + 3 + i * 2, tx - x - 6, 1, c);
        rect(tx + t + 2, y + 3 + i * 2, x + w - 16 - (tx + t + 2), 1, c);
    }
    txt(title, tx + 4, y + 4, C(TBT));
    bev(x + w - 12, y + 3, 9, 9, pk == K_CLOSE);
    for (int i = 0; i < 5; i++) { rect(x + w - 10 + i, y + 5 + i, 1, 1, C(ICON)); rect(x + w - 6 - i, y + 5 + i, 1, 1, C(ICON)); }
    if (closer) reg(x + w - 18, y, 18, 16, K_CLOSE, hgo, 0, false);
}
static void tog(int x, int y, int w, int h, const char *label, bool on, int key, hfn fn, int arg)
{
    bool d = pk == key;
    bev(x, y, w, h, d);
    rect(x + 3, y + h / 2 - 2, 3, 4, on ? C(LCDT) : C(LCDD));
    txt(label, x + 8 + d, y + h / 2 - 2 + d, C(ICON));
    reg(x, y, w, h, key, fn, arg, false);
}
static void btn(int x, int y, int w, int h, const char *label, int key, hfn fn, int arg)
{
    bool d = pk == key;
    bev(x, y, w, h, d);
    txt(label, x + (w - tw(label)) / 2 + d, y + h / 2 - 2 + d, C(ICON));
    reg(x, y, w, h, key, fn, arg, false);
}
static const uint8_t SEG[10] = {0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f};
static void dig(int x, int y, int m, uint16_t c)
{
    if (m & 1) rect(x + 2, y, 5, 2, c); if (m & 2) rect(x + 7, y + 1, 2, 5, c); if (m & 4) rect(x + 7, y + 7, 2, 5, c);
    if (m & 8) rect(x + 2, y + 11, 5, 2, c); if (m & 16) rect(x, y + 7, 2, 5, c); if (m & 32) rect(x, y + 1, 2, 5, c);
    if (m & 64) rect(x + 2, y + 6, 5, 1, c);
}

// ======================= estado da interface =======================
enum { SC_MAIN, SC_PL, SC_SKINS, SC_RADIO, SC_DIR, SC_DIAG, SC_CAL };
static int screen = SC_DIAG, bottom_eq = 1, remain, presets, auto_eq;
static float pl_scroll, sk_scroll, dir_scroll, mq;
static int sel;
static float seekP = -1;
static float peaks[18], barsv[18];
static int64_t last_touch, diag_until;
static bool dimmed;
static int diag_tx = -1, diag_ty = -1;
// pastas
static char dir_path[PATHLEN] = "/sd";
static char **dir_names; static bool *dir_isd; static int dir_n = -1;
static int dir_sel;                // linha marcada nas pastas (conta as linhas fixas do topo)
static int dir_vis = 8;            // linhas visiveis (8 no visual padrao, 7 na skin)
static bool dir_skin(void);
// regra de selecao: musica tocando ou em pausa fica marcada; sem nada tocando, marca o 1o item visivel
static bool ativo(void) { return (P.state == ST_PLAY || P.state == ST_PAUSE) && P.cur >= 0 && P.cur < ntracks; }
// radios favoritas
// skins .wsz no cartao
static char wsz_names[32][64]; static int nwsz = -1;

static void go(int s);
static void hgo(int ev, int arg, int x, int y) { if (ev == EV_TAP) go(SC_MAIN); }

static int pl_vis;
static void show_cur(void)
{
    int vis = pl_vis > 0 ? pl_vis : 16;
    if (P.cur < pl_scroll) pl_scroll = P.cur;
    else if (P.cur >= pl_scroll + vis) pl_scroll = P.cur - vis + 1;
    pl_scroll = clampf(pl_scroll, 0, ntracks > vis ? ntracks - vis : 0);
}

static void dir_load(const char *path)
{
    if (dir_n >= 0) list_free(dir_names, dir_isd, dir_n);
    snprintf(dir_path, sizeof dir_path, "%s", path);
    dir_n = list_dir(dir_path, &dir_names, &dir_isd);
    if (dir_n < 0) { dir_n = 0; dir_names = NULL; dir_isd = NULL; }
    dir_scroll = 0; dir_sel = 0;
}

static int cmpstr(const void *a, const void *b);
static void load_wsz(void)
{
    nwsz = 0;
    DIR *dd = opendir("/sd/SKINS");
    if (!dd) return;
    struct dirent *e;
    while ((e = readdir(dd)) && nwsz < 32) {
        size_t l = strlen(e->d_name);
        if (l > 4 && !strcasecmp(e->d_name + l - 4, ".wsz")) snprintf(wsz_names[nwsz++], 64, "%s", e->d_name);
    }
    closedir(dd);
    qsort(wsz_names, nwsz, sizeof wsz_names[0], cmpstr);
}

static int clut_menu;
static void h_clut(int ev, int i, int x, int y);
static void draw_clut_menu(void)
{
    static const char *L[5] = {"O  SKINS", "A  CALIBRAR TOQUE", "I  INFO DA FAIXA", "D  RADIO", "V  VISUALIZADOR"};
    skin_t *keep = SK; SK = &SKT[0];
    reg(0, 0, W, H, 0, h_clut, -2, false);                 // tocar fora fecha
    int X = 50, Y = 14, w = 220, h = 212;
    win(X, Y, w, h, "MENU", false);
    for (int i = 0; i < 5; i++) {
        int y = Y + 20 + i * 38; bool d = pk == K_CL0 + 1 + i;
        bev(X + 8, y, w - 16, 34, d);
        txt2(L[i], X + 20 + d, y + 12 + d, C(ICON));
        reg(X + 8, y, w - 16, 34, K_CL0 + 1 + i, h_clut, i, false);
    }
    SK = keep;
}

static bool at_root(void);
// linhas fixas no topo: ".. VOLTAR" (fora do topo) e, na skin, "TOCAR TUDO"/"TOCAR ESTA PASTA"
enum { DR_VOLTAR = -1, DR_TOCAR = -2 };
static int dir_pre(void) { return (at_root() ? 0 : 1) + (dir_skin() ? 1 : 0); }
static int dir_row(int i)           // >= 0: indice em dir_names; < 0: linha fixa
{
    if (!at_root()) { if (i == 0) return DR_VOLTAR; i--; }
    if (dir_skin()) { if (i == 0) return DR_TOCAR; i--; }
    return i;
}
static void dir_open(void)          // abre as pastas na pasta da musica atual, com ela marcada
{
    if (ativo()) {
        char p[PATHLEN]; snprintf(p, sizeof p, "%s", tracks[P.cur].path);
        char *b = strrchr(p, '/');
        if (b) {
            *b = 0; const char *nome = b + 1;
            if (strcmp(dir_path, p) || dir_n < 0) dir_load(p);
            int off = dir_pre();
            for (int k = 0; k < dir_n; k++) if (!strcmp(dir_names[k], nome)) {
                int n = dir_n + off; dir_sel = k + off;
                dir_scroll = clampf(dir_sel - dir_vis / 2, 0, n > dir_vis ? n - dir_vis : 0);   // no meio da tela
                break;
            }
            return;
        }
    }
    if (dir_n < 0) {
        char p[PATHLEN]; snprintf(p, sizeof p, "/sd%s", cfg.pasta);
        dir_load(p);
        if (!dir_n) dir_load("/sd");
    }
    if (!ativo()) dir_sel = (int)dir_scroll;
}
static int64_t troca_ate;          // logo depois de trocar de tela, toques sao ignorados (nada "passa" para a nova)
static void go(int s)
{
    if (s != screen) troca_ate = now_ms() + 400;
    if (screen == SC_RADIO && s != SC_RADIO) radio_stop();   // saiu da tela de radio: volta para as MP3
    screen = s; presets = 0; clut_menu = 0;
    if (s == SC_PL) {                                   // musica atual marcada e visivel; sem nada, o 1o visivel
        if (ativo()) { sel = P.cur; show_cur(); } else sel = (int)pl_scroll;
    }
    if (s == SC_DIR) dir_open();
    if (s == SC_RADIO) radio_init();
    if (s == SC_SKINS && nwsz < 0) load_wsz();
}

static void set_skin(int i)
{
    if (use_wsz) { use_wsz = false; wsz_free(); }
    skin_idx = i; SK = &SKT[i];
    snprintf(cfg.skin, sizeof cfg.skin, "%s", i == 0 ? "PADRAO" : SKS[i].name);
}

static struct { bool on; int cx, cy, lx, ly; int64_t t; } L;   // lupa
// ======================= calibracao do toque (letra A) =======================
// 5 alvos (cantos e centro); o dedo toca como no dia a dia e o player ajusta x = a*x+b, y = c*y+d
static const int CALX[5] = {40, 280, 280, 40, 160}, CALY[5] = {40, 40, 200, 200, 120};
static struct { int step; float mx[5], my[5]; float sx, sy; int ns; bool down; int64_t ult; int px, py; } CAL;
static void cal_start(void)
{
    memset(&CAL, 0, sizeof CAL); CAL.px = -1; CAL.ult = now_ms();
    touch_raw = true; L.on = false;
    go(SC_CAL);
}
static void cal_fim(bool ok, const char *m)
{
    touch_raw = false;
    go(SC_MAIN); msg(m, ok ? 5 : 4);
}
static bool cal_fit(const float *m, const int *t, float *a, float *b)
{
    float mm = 0, mt = 0, v = 0, c = 0;
    for (int i = 0; i < 5; i++) { mm += m[i]; mt += t[i]; }
    mm /= 5; mt /= 5;
    for (int i = 0; i < 5; i++) { v += (m[i] - mm) * (m[i] - mm); c += (m[i] - mm) * (t[i] - mt); }
    if (v < 100) return false;
    *a = c / v; *b = mt - *a * mm;
    return *a > 0.7f && *a < 1.4f && fabsf(*b) < 80;
}
static void cal_touch(bool d, int x, int y)
{
    int64_t t = now_ms();
    if (t < troca_ate) return;
    if (d) { if (!CAL.down) { CAL.down = true; CAL.sx = CAL.sy = 0; CAL.ns = 0; } CAL.sx += x; CAL.sy += y; CAL.ns++; CAL.ult = t; return; }
    if (!CAL.down) { if (t - CAL.ult > 20000) cal_fim(false, "CALIBRACAO CANCELADA (SEM TOQUE)"); return; }
    CAL.down = false;
    CAL.mx[CAL.step] = CAL.sx / CAL.ns; CAL.my[CAL.step] = CAL.sy / CAL.ns;      // media durante o toque
    CAL.px = (int)CAL.mx[CAL.step]; CAL.py = (int)CAL.my[CAL.step];
    troca_ate = t + 300;                                                       // evita repique
    if (++CAL.step < 5) return;
    float c[4];
    if (!cal_fit(CAL.mx, CALX, &c[0], &c[1]) || !cal_fit(CAL.my, CALY, &c[2], &c[3])) { cal_fim(false, "CALIBRACAO ESTRANHA: TOQUE NO A E REPITA"); return; }
    memcpy(cfg.toque_cal, c, sizeof c); cfg.toque_cal_ok = true;
    config_save_now();
    char m[64]; snprintf(m, sizeof m, "TOQUE CALIBRADO: X %+d PX, Y %+d PX", (int)lroundf(c[0] * 160 + c[1] - 160), (int)lroundf(c[2] * 120 + c[3] - 120));
    cal_fim(true, m);
}
static void draw_cal(void)
{
    SK = &SKT[0];
    rect(0, 0, W, H, BLACK);
    int cx = CALX[CAL.step < 5 ? CAL.step : 4], cy = CALY[CAL.step < 5 ? CAL.step : 4];
    uint16_t am = rgb(0xffe060), ve = rgb(0xff4040);
    for (int a = 0; a < 360; a += 3) { float r = a * (float)M_PI / 180; px(cx + (int)lroundf(12 * cosf(r)), cy + (int)lroundf(12 * sinf(r)), am); px(cx + (int)lroundf(4 * cosf(r)), cy + (int)lroundf(4 * sinf(r)), am); }
    rect(cx - 18, cy, 37, 1, am); rect(cx, cy - 18, 1, 37, am);
    if (CAL.px >= 0) { rect(CAL.px - 2, CAL.py - 2, 5, 5, ve); }              // onde o ultimo toque caiu (sem correcao)
    int ty = CAL.step == 4 ? 62 : 96;
    char m[48]; snprintf(m, sizeof m, "CALIBRAR TOQUE  (%d DE 5)", CAL.step + 1);
    txt2(m, 160 - (int)strlen(m) * 4, ty, WHITE);
    txt("TOQUE NO CENTRO DO ALVO AMARELO", 160 - tw("TOQUE NO CENTRO DO ALVO AMARELO") / 2, ty + 18, WHITE);
    txt("COM O DEDO, DO JEITO QUE VOCE USA NO DIA A DIA", 160 - tw("COM O DEDO, DO JEITO QUE VOCE USA NO DIA A DIA") / 2, ty + 28, GREY);
    txt("PONTO VERMELHO = ONDE O TOQUE ANTERIOR CAIU", 160 - tw("PONTO VERMELHO = ONDE O TOQUE ANTERIOR CAIU") / 2, ty + 38, GREY);
}

// ======================= tela principal =======================
static void h_clut(int ev, int i, int x, int y)
{
    if (ev != EV_TAP) return;
    if (i < 0) { clut_menu = i == -1; return; }      // -1 abre o menu, -2 fecha
    clut_menu = 0;
    if (i == 0) go(SC_SKINS);
    else if (i == 1) cal_start();                    // "A": calibrar o toque (era o Bluetooth)
    else if (i == 2) {
        if (P.cur < 0 || !ntracks) msg("SEM FAIXA", 2);
        else { char b[64]; snprintf(b, sizeof b, "FAIXA %d/%d - %d KBPS %d KHZ %s", P.cur + 1, ntracks, P.kbps, P.khz, P.channels == 1 ? "MONO" : "ESTEREO"); msg(b, 3.5); }
    }
    else if (i == 3) go(SC_RADIO);
    else { static const char *v[] = {"VISUAL: ESPECTRO", "VISUAL: OSCILOSCOPIO", "VISUAL: DESLIGADO"}; cfg.visual = (cfg.visual + 1) % 3; config_save_soon(); msg(v[cfg.visual], 1.5); }
}
static void h_time(int ev, int a, int x, int y) { if (ev == EV_TAP) { remain = !remain; msg(remain ? "TEMPO RESTANTE" : "TEMPO DECORRIDO", 1.2); } }
static int vol_span = 54;
static void h_vol(int ev, int vx, int x, int y)
{
    if (ev == EV_DOWN || ev == EV_MOVE) {
        cfg.volume = clampi((x - vx - 7) * 100 / vol_span, 0, 100);
        char b[32]; sprintf(b, "VOLUME: %d%%", cfg.volume); msg(b, 1.2);
    }
    if (ev == EV_UP) config_save_soon();
}
static void h_bal(int ev, int bx, int x, int y)
{
    if (ev == EV_DOWN || ev == EV_MOVE) {
        int b = clampi(((x - bx - 7) * 200 / 24) - 100, -100, 100);
        if (abs(b) < 15) b = 0;
        cfg.balanco = b;
        char m[48];
        if (!b) strcpy(m, "BALANCO: CENTRO"); else sprintf(m, "BALANCO: %d%% %s", abs(b), b < 0 ? "ESQUERDA" : "DIREITA");
        msg(m, 1.2);
    }
    if (ev == EV_UP) config_save_soon();
}
static void h_tog(int ev, int which, int x, int y)
{
    if (ev != EV_TAP) return;
    switch (which) {
    case K_EQB: bottom_eq = !bottom_eq; break;
    case K_PLB: go(SC_PL); break;
    case K_SHUF: cfg.shuffle = !cfg.shuffle; config_save_soon(); msg(cfg.shuffle ? "SHUFFLE LIGADO" : "SHUFFLE DESLIGADO", 1.2); break;
    case K_REP: cfg.repeat = !cfg.repeat; config_save_soon(); msg(cfg.repeat ? "REPETIR PLAYLIST" : "SEM REPETICAO", 1.2); break;
    case K_EQON: cfg.eq_ligado = !cfg.eq_ligado; P.eq_dirty = true; config_save_soon(); msg(cfg.eq_ligado ? "EQUALIZADOR LIGADO" : "EQUALIZADOR DESLIGADO", 1.2); break;
    case K_AUTO: auto_eq = !auto_eq; msg(auto_eq ? "AUTO: AINDA NAO FAZ NADA NO POC 1" : "AUTO DESLIGADO", 2); break;
    case K_PRES: presets = !presets; break;
    case K_EJ: go(SC_DIR); break;
    case K_DIAG: diag_until = INT64_MAX; screen = SC_DIAG; break;
    }
}
static void h_transport(int ev, int k, int x, int y)
{
    if (ev != EV_TAP) return;
    if (k == K_PREV) player_prev();
    else if (k == K_PLAY) player_play(-1);
    else if (k == K_PAUSE) player_pause_toggle();
    else if (k == K_STOP) player_stop();
    else if (k == K_NEXT) player_next();
}
extern bool lupa_confirm;
static void h_pos(int ev, int px0, int x, int y)
{
    if (P.cur < 0) return;
    int dur = tracks[P.cur].dur;
    if (dur <= 0) return;
    // protecao: toque rapido nao muda a posicao; precisa segurar ou arrastar
    static int64_t t0; static int x0;
    if (ev == EV_DOWN) { t0 = now_ms(); x0 = x; seekP = -1; }
    if (ev == EV_DOWN && lupa_confirm) seekP = clampf((x - px0 - 14) / 219.0f, 0, 1);   // escolhido pela lupa: vale
    if (ev == EV_MOVE && (now_ms() - t0 > 250 || abs(x - x0) > 4)) {
        seekP = clampf((x - px0 - 14) / 219.0f, 0, 1);
        char a[8], b[8], m[32]; fmt(seekP * dur, a); fmt(dur, b); sprintf(m, "POSICAO: %s/%s", a, b); msg(m, 1);
    }
    if (ev == EV_UP) {
        if (seekP >= 0) player_seek(seekP * dur);
        else msg("SEGURE E ARRASTE PARA MUDAR A POSICAO", 2);
        seekP = -1;
    }
}

static void marquee_text(char *o, int max)
{
    if (!ntracks) { snprintf(o, max, "NENHUMA MUSICA - COPIE MP3 PARA %s *** ", cfg.pasta); return; }
    int c = P.cur < 0 ? 0 : P.cur;
    char d[8]; fmt(tracks[c].dur ? tracks[c].dur : -1, d);
    snprintf(o, max, "%d. %s (%s) *** ", c + 1, tracks[c].title, d);
}

static void draw_main(int X, int Y)
{
    vol_span = 54;
    win(X, Y, 275, 116, "PLAYER", false);
    for (int i = 0; i < 5; i++) {
        int y = Y + 20 + i * 9; bool d = pk == K_CL0 + 1 + i || pk == K_CL0;
        rect(X + 9, y, 10, 9, d ? C(LO) : C(FR));
        char s[2] = {"OAIDV"[i], 0};
        txt(s, X + 12, y + 2, d || (i == 4 && cfg.visual < 2) ? C(LCDT) : C(LAB));
    }
    if (cfg.lupa > 0) for (int i = 0; i < 5; i++) reg(X + 7, Y + 20 + i * 9, 13, 9, K_CL0 + 1 + i, h_clut, i, false);   // com lupa: letras individuais
    else reg(X + 3, Y + 16, 21, 50, K_CL0, h_clut, -1, false);   // sem lupa: letras O A I D V abrem o menu grande
    inset(X + 24, Y + 18, 76, 43, C(LCD));
    bool playing = P.state != ST_STOP, live = P.state == ST_PLAY, paused = P.state == ST_PAUSE;
    if (live) triR(X + 28, Y + 27, 4, C(LCDT));
    else if (paused) { rect(X + 28, Y + 27, 2, 7, C(LCDT)); rect(X + 31, Y + 27, 2, 7, C(LCDT)); }
    else rect(X + 28, Y + 28, 5, 5, C(LCDT));
    int dur = P.cur >= 0 && ntracks ? tracks[P.cur].dur : 0;
    bool rem = remain && dur > 0;
    int t = rem ? dur - (int)P.pos : (int)P.pos; if (t < 0) t = 0;
    int ds[4] = {(t / 600) % 10, (t / 60) % 10, (t % 60) / 10, t % 10}, xs[4] = {X + 48, X + 60, X + 76, X + 88};
    bool blink = paused && (now_ms() / 500) % 2;
    for (int i = 0; i < 4; i++) { dig(xs[i], Y + 26, 0x7f, C(LCDD)); if (playing && !blink) dig(xs[i], Y + 26, SEG[ds[i]], C(LCDT)); }
    uint16_t cc = playing && !blink ? C(LCDT) : C(LCDD);
    rect(X + 72, Y + 29, 1, 2, cc); rect(X + 72, Y + 34, 1, 2, cc);
    if (rem && playing && !blink) rect(X + 39, Y + 32, 6, 1, C(LCDT));
    reg(X + 24, Y + 18, 76, 24, 0, h_time, 0, false);
    int y0 = Y + 43;
    if (cfg.visual == 0) {
        for (int b = 0; b < 18; b++) {
            float v = live ? P.bars[b] : 0;
            barsv[b] = v > barsv[b] ? v : (barsv[b] - 0.8f > 0 ? barsv[b] - 0.8f : 0);
            peaks[b] = barsv[b] >= peaks[b] ? barsv[b] : (peaks[b] - 0.22f > 0 ? peaks[b] - 0.22f : 0);
            int x = X + 27 + b * 4, h = (int)(barsv[b] + 0.5f);
            for (int r = 0; r < h && r < 16; r++) rect(x, y0 + 15 - r, 3, 1, SK->cols[r]);
            int pkk = (int)(peaks[b] + 0.5f);
            if (pkk > 0) rect(x, y0 + 15 - pkk, 3, 1, GREY);
        }
    } else if (cfg.visual == 1) {
        for (int i = 0; i < 72; i++) { int v = live ? P.osc[i] : 0; rect(X + 27 + i, clampi(y0 + 8 + v, y0, y0 + 15), 1, 1, SK->cols[9]); }
    }
    reg(X + 24, Y + 42, 76, 19, K_CL0 + 4, h_clut, 4, false);

    inset(X + 110, Y + 23, 156, 13, C(LCD));
    clip(X + 111, Y + 24, 154, 11);
    if (now_ms() < P.msg_until) txtcut(P.msg, 38, X + 113, Y + 27, C(LCDT));
    else {
        char s[200], n[200]; marquee_text(s, sizeof s); norm(s, n, sizeof n);
        int w = strlen(n) * 4;
        if (w < 150) txtn(n, X + 113, Y + 27, C(LCDT));
        else { mq += 0.7f; if (mq >= w) mq -= w; int o = (int)mq; txtn(n, X + 113 - o, Y + 27, C(LCDT)); txtn(n, X + 113 - o + w, Y + 27, C(LCDT)); }
    }
    noclip();
    char kb[8] = "", khz[8] = "";
    if (playing) { sprintf(kb, "%3d", P.kbps); sprintf(khz, "%2d", P.khz); }
    inset(X + 110, Y + 41, 19, 12, C(LCD)); txt(kb, X + 112, Y + 45, C(LCDT)); txt("KBPS", X + 132, Y + 45, C(LAB));
    inset(X + 152, Y + 41, 14, 12, C(LCD)); txt(khz, X + 155, Y + 45, C(LCDT)); txt("KHZ", X + 169, Y + 45, C(LAB));
    txt("MONO", X + 201, Y + 45, playing && P.channels == 1 ? C(LCDT) : C(LCDD));
    txt("STEREO", X + 222, Y + 45, playing && P.channels == 2 ? C(LCDT) : C(LCDD));

    int vx = X + 107, vy = Y + 58; float vol = cfg.volume / 100.0f;
    inset(vx, vy, 68, 10, C(LCD)); rect(vx + 2, vy + 3, (int)(vol * 64), 4, SK->cols[(int)(vol * 15)]);
    int th = vx + (int)(vol * 54); bev(th, vy - 1, 14, 12, pk == K_VOL); rect(th + 4, vy + 3, 6, 1, C(BTNLO)); rect(th + 4, vy + 6, 6, 1, C(BTNLO));
    reg(vx - 2, vy - 6, 72, 16, K_VOL, h_vol, vx, true);
    int bx = X + 178; float bal = cfg.balanco / 100.0f;
    inset(bx, vy, 38, 10, C(LCD)); int bw = (int)(fabsf(bal) * 16);
    rect(bal < 0 ? bx + 19 - bw : bx + 19, vy + 3, bw, 4, SK->cols[(int)(fabsf(bal) * 15)]);
    bev(bx + (int)((bal + 1) / 2 * 24), vy - 1, 14, 12, pk == K_BAL);
    reg(bx - 2, vy - 6, 42, 16, K_BAL, h_bal, bx, true);
    tog(X + 219, Y + 57, 23, 12, "EQ", bottom_eq, K_EQB, h_tog, K_EQB);
    tog(X + 243, Y + 57, 23, 12, "PL", false, K_PLB, h_tog, K_PLB);

    int px0 = X + 16, py = Y + 72; inset(px0, py, 248, 10, C(LO));
    if (dur > 0 && (playing || seekP >= 0)) {
        float f = seekP >= 0 ? seekP : clampf(P.pos / dur, 0, 1);
        bev(px0 + (int)(f * 219), py, 29, 10, pk == K_POS);
    }
    if (dur > 0) reg(px0, py, 248, 12, K_POS, h_pos, px0, true);

    int by = Y + 88; uint16_t ic = C(ICON);
    static const int bk[5] = {K_PREV, K_PLAY, K_PAUSE, K_STOP, K_NEXT}, bxs[5] = {16, 39, 62, 85, 108}, bws[5] = {23, 23, 23, 23, 22};
    for (int i = 0; i < 5; i++) {
        int x = X + bxs[i]; bool d = pk == bk[i]; int o = d, cx = x + o, cy = by + o;
        bev(x, by, bws[i], 18, d);
        if (i == 0) { rect(cx + 6, cy + 5, 2, 7, ic); triL(cx + 9, cy + 5, 4, ic); triL(cx + 13, cy + 5, 4, ic); }
        else if (i == 1) triR(cx + 9, cy + 4, 5, ic);
        else if (i == 2) { rect(cx + 7, cy + 5, 3, 8, ic); rect(cx + 12, cy + 5, 3, 8, ic); }
        else if (i == 3) rect(cx + 7, cy + 5, 8, 8, ic);
        else { triR(cx + 5, cy + 5, 4, ic); triR(cx + 9, cy + 5, 4, ic); rect(cx + 14, cy + 5, 2, 7, ic); }
        reg(x, by - 2, bws[i], 22, bk[i], h_transport, bk[i], false);
    }
    { bool d = pk == K_EJ; int o = d; bev(X + 136, by + 1, 22, 16, d);
      for (int i = 0; i < 4; i++) rect(X + 147 - i + o, by + 4 + i + o, 1 + 2 * i, 1, ic);
      rect(X + 144 + o, by + 10 + o, 7, 2, ic); reg(X + 136, by - 2, 22, 22, K_EJ, h_tog, K_EJ, false); }
    tog(X + 163, by + 1, 46, 15, "SHUFFLE", cfg.shuffle, K_SHUF, h_tog, K_SHUF);
    tog(X + 211, by + 1, 30, 15, "REP", cfg.repeat, K_REP, h_tog, K_REP);
    for (int i = 0; i < 4; i++) { static const int hh[4] = {5, 9, 7, 11}; rect(X + 250 + i * 4, by + 14 - hh[i], 3, hh[i], i == 3 ? C(TB2) : C(LAB)); }
    reg(X + 246, by, 26, 18, K_DIAG, h_tog, K_DIAG, false);
}

// ======================= equalizador =======================
static const char *FL[10] = {"70", "180", "320", "600", "1K", "3K", "6K", "12K", "14K", "16K"};
static const struct { const char *n; int8_t g[10]; } PRE[] = {
    {"Plano", {0,0,0,0,0,0,0,0,0,0}}, {"Rock", {5,3,-2,-4,-2,1,4,6,7,7}}, {"Pop", {-1,2,4,5,4,0,-1,-1,-1,-1}},
    {"Classica", {0,0,0,0,0,0,-4,-4,-4,-6}}, {"Dance", {6,5,2,0,0,-3,-4,-4,0,0}}, {"Mais graves", {7,6,5,2,0,-2,-3,-3,-3,-3}},
    {"Mais agudos", {-6,-6,-6,-2,1,6,9,9,9,10}},
};
#define NPRE (int)(sizeof PRE / sizeof PRE[0])
static int sl_y, sl_span = 52;
static void h_slider(int ev, int band, int x, int y)
{
    if (ev == EV_DOWN || ev == EV_MOVE) {
        int v = clampi((int)lroundf(12 - (y - sl_y - 5.5f) / sl_span * 24), -12, 12);
        if (band < 0) cfg.preamp = v; else cfg.eq[band] = v;
        P.eq_dirty = true;
        char m[40]; sprintf(m, "%s%s: %s%d DB", band < 0 ? "PREAMP" : FL[band], band < 0 ? "" : " HZ", v > 0 ? "+" : "", v); msg(m, 1.2);
    }
    if (ev == EV_UP) config_save_soon();
}
static void vslider(int x, int y, int val, int key, int band)
{
    inset(x + 5, y, 4, 63, C(LCD));
    int top = y + (12 - val) * 52 / 24, yc = y + 31, tc = top + 5;
    if (val) { int a = yc < tc ? yc : tc, b = yc < tc ? tc : yc; rect(x + 6, a, 2, b - a, SK->cols[abs(val) * 15 / 12]); }
    bev(x, top, 14, 11, pk == key); rect(x + 3, top + 3, 8, 1, C(BTNLO)); rect(x + 3, top + 6, 8, 1, C(BTNLO));
    reg(x - 2, y - 2, 18, 67, key, h_slider, band, true);
}
void ui_screen(bool on)
{
    dimmed = !on;
    lcd_backlight(on ? cfg.brilho : 0);
    last_touch = now_ms();
}
void ui_preset(int i)
{
    if (i < 0 || i >= NPRE) return;
    for (int k = 0; k < 10; k++) cfg.eq[k] = PRE[i].g[k];
    P.eq_dirty = true; config_save_soon();
    char m[40]; sprintf(m, "PRESET %d: %s", i + 1, PRE[i].n); msg(m, 2);
}
static void h_preset(int ev, int i, int x, int y)
{
    if (ev != EV_TAP) return;
    if (i < 0) { presets = 0; return; }
    for (int k = 0; k < 10; k++) cfg.eq[k] = PRE[i].g[k];
    presets = 0; P.eq_dirty = true; config_save_soon();
    char m[40]; sprintf(m, "PRESET: %s", PRE[i].n); msg(m, 1.5);
}
static void presets_menu(int X, int Y);
static void draw_eq(int X, int Y)
{
    sl_span = 52;
    win(X, Y, 275, 116, "EQUALIZADOR", false);
    tog(X + 14, Y + 18, 26, 12, "ON", cfg.eq_ligado, K_EQON, h_tog, K_EQON);
    tog(X + 42, Y + 18, 32, 12, "AUTO", auto_eq, K_AUTO, h_tog, K_AUTO);
    inset(X + 86, Y + 17, 113, 19, C(LCD)); rect(X + 88, Y + 26, 109, 1, C(LCDD));
    int ppx = -1, ppy = 0;
    for (int i = 0; i < 10; i++) {
        int x = X + 88 + i * 108 / 9, y = Y + 26 - cfg.eq[i] * 8 / 12;
        if (ppx >= 0) { int n = x - ppx; for (int k = 0; k <= n; k++) rect(ppx + k, ppy + (y - ppy) * k / n, 1, 1, cfg.eq_ligado ? C(LCDT) : C(LCDD)); }
        ppx = x; ppy = y;
    }
    btn(X + 217, Y + 18, 46, 12, "PRESETS", K_PRES, h_tog, K_PRES);
    txt("+12", X + 42, Y + 39, C(LAB)); txt("0", X + 50, Y + 67, C(LAB)); txt("-12", X + 42, Y + 95, C(LAB));
    sl_y = Y + 38;
    vslider(X + 21, Y + 38, cfg.preamp, K_PRE, -1); txt("PRE", X + 22, Y + 105, C(LAB));
    for (int i = 0; i < 10; i++) { int x = X + 78 + i * 18; vslider(x, Y + 38, cfg.eq[i], K_B0 + i, i); txt(FL[i], x + 7 - tw(FL[i]) / 2, Y + 105, C(LAB)); }
    presets_menu(X, Y);
}
static void presets_menu(int X, int Y)
{
    if (presets) {
        int mx = X + 152, my = Y + 31, h = NPRE * 11 + 4;
        reg(0, 0, W, H, 0, h_preset, -1, false);
        rect(mx, my, 111, h, C(LO)); rect(mx + 1, my + 1, 109, h - 2, C(FR));
        for (int i = 0; i < NPRE; i++) {
            int yy = my + 2 + i * 11;
            if (pk == K_PR0 + i) rect(mx + 2, yy, 107, 11, C(SEL));
            txt(PRE[i].n, mx + 6, yy + 3, pk == K_PR0 + i ? WHITE : C(LAB));
            reg(mx, yy, 111, 11, K_PR0 + i, h_preset, i, false);
        }
    }
}

// ======================= playlist =======================
static void row(int i, int x, int y, int w, int chars)
{
    bool cur = i == P.cur;
    if (i == sel) rect(x, y - 2, w, 11, C(SEL));
    uint16_t c = cur ? C(PLC) : (i == sel && SK->light ? WHITE : C(PLT));
    char d[8], s[160]; fmt(tracks[i].dur ? tracks[i].dur : -1, d);
    snprintf(s, sizeof s, "%d. %s", i + 1, tracks[i].title);
    txtcut(s, chars, x + 2, y, c); txt(d, x + w - 2 - tw(d), y, c);
}
static void h_row(int ev, int i, int x, int y) { if (ev == EV_TAP) { sel = i; player_play(i); } }
static void draw_mini(int X, int Y)
{
    win(X, Y, 275, 116, "PLAYLIST", false);
    inset(X + 6, Y + 16, 263, 94, C(PLBG));
    int n = ntracks, st = clampi(P.cur - 3, 0, n > 7 ? n - 7 : 0);
    for (int r = 0; r < 7 && st + r < n; r++) {
        int i = st + r, y = Y + 21 + r * 12;
        row(i, X + 8, y, 259, 55);
        reg(X + 7, y - 3, 261, 12, 0, h_row, i, false);
    }
}
static float drag_sc; static int drag_y0;
// barra de rolagem lateral: tocar num ponto pula para la, arrastar rola rapido
static struct { int top, h, thumb; } SB[2];    // 0 = playlist, 1 = pastas
static void h_sbar(int ev, int which, int x, int y)
{
    if (ev != EV_DOWN && ev != EV_MOVE) return;
    int n = which ? dir_n + dir_pre() : ntracks, vis = which ? dir_vis : pl_vis;
    if (n <= vis || SB[which].h <= SB[which].thumb) return;
    float f = clampf((y - SB[which].top - SB[which].thumb / 2.0f) / (float)(SB[which].h - SB[which].thumb), 0, 1);
    float sc = roundf(f * (n - vis));
    if (which) { dir_scroll = sc; if (!ativo()) dir_sel = (int)sc; }
    else { pl_scroll = sc; if (!ativo()) sel = (int)sc; }
}
static int pl_off = 3;
static void h_list(int ev, int top, int x, int y)
{
    int vis = pl_vis, n = ntracks;
    if (ev == EV_DOWN) { drag_sc = pl_scroll; drag_y0 = y; }
    else if (ev == EV_MOVE) { pl_scroll = clampf(drag_sc - (y - drag_y0) / 12.0f, 0, n > vis ? n - vis : 0);
        if (!ativo()) sel = (int)pl_scroll; }
    else if (ev == EV_TAP) {
        int r = (y - top - pl_off) / 12;
        if (y < top || r < 0 || r >= vis) return;              // fora das linhas visiveis: ignora
        int i = r + (int)pl_scroll; if (i >= 0 && i < n) { sel = i; player_play(i); }
    }
}
static void h_plb(int ev, int k, int x, int y)
{
    if (ev != EV_TAP) return;
    if (k == K_ADD) go(SC_DIR);
    else if (k == K_RAD) go(SC_RADIO);
    else if (k == K_REM) {
        if (sel < 0 || sel >= ntracks) return;
        if (sel == P.cur) { player_stop_wait(); P.cur = -1; }
        memmove(&tracks[sel], &tracks[sel + 1], (ntracks - sel - 1) * sizeof(track_t));
        ntracks--;
        if (P.cur > sel) P.cur--;
        if (sel >= ntracks) sel = ntracks - 1;
        if (P.cur < 0 && ntracks) P.cur = sel;
        msg("FAIXA REMOVIDA DA LISTA (O ARQUIVO FICA)", 2);
    }
    else h_transport(ev, k, x, y);
}
static void draw_pl(int X, int Y)
{
    pl_vis = 16; pl_off = 3;
    win(X, Y, 300, 232, "PLAYLIST", true);
    int LX = X + 6, top = Y + 17, vis = 16, n = ntracks;
    inset(LX, top, 280, 194, C(PLBG));
    pl_scroll = clampf(pl_scroll, 0, n > vis ? n - vis : 0);
    int sc = (int)pl_scroll;
    clip(LX + 1, top + 1, 278, 192);
    for (int r = 0; r < vis && sc + r < n; r++) row(sc + r, LX + 2, top + 5 + r * 12, 276, 62);
    if (!n) { txt("NENHUMA MUSICA ENCONTRADA", LX + 8, top + 10, C(PLT)); char m[120]; snprintf(m, sizeof m, "COPIE OS MP3 PARA %s NO CARTAO", cfg.pasta); txt(m, LX + 8, top + 22, C(PLT)); }
    noclip();
    reg(LX, top, 280, 194, 0, h_list, top, true);
    inset(X + 288, top, 8, 194, C(LO));
    SB[0].top = top; SB[0].h = 194; SB[0].thumb = n > vis ? (192 * vis / n < 14 ? 14 : 192 * vis / n) : 194;
    reg(X + 284, top, 16, 194, 0, h_sbar, 0, true);
    if (n > vis) { int th = 192 * vis / n; if (th < 14) th = 14; int ty = top + 1 + (int)((192 - th) * pl_scroll / (n - vis)); bev(X + 289, ty, 6, th, false); }
    int by = Y + 215;
    btn(X + 6, by, 32, 13, "PASTAS", K_ADD, h_plb, K_ADD);    // alterna para a navegacao por pastas
    btn(X + 40, by, 22, 13, "REM", K_REM, h_plb, K_REM);
    btn(X + 64, by, 30, 13, "RADIO", K_RAD, h_plb, K_RAD);
    uint16_t ic = C(ICON);
    static const int mk[5] = {K_PREV, K_PLAY, K_PAUSE, K_STOP, K_NEXT};
    for (int i = 0; i < 5; i++) {
        int x = X + 104 + i * 13, key = K_M0 + i; bool d = pk == key; int o = d;
        bev(x, by, 12, 13, d);
        if (i == 0) { rect(x + 3 + o, by + 4 + o, 1, 5, ic); triL(x + 5 + o, by + 4 + o, 3, ic); }
        else if (i == 1) triR(x + 5 + o, by + 4 + o, 3, ic);
        else if (i == 2) { rect(x + 4 + o, by + 4 + o, 2, 5, ic); rect(x + 7 + o, by + 4 + o, 2, 5, ic); }
        else if (i == 3) rect(x + 4 + o, by + 4 + o, 5, 5, ic);
        else { triR(x + 4 + o, by + 4 + o, 3, ic); rect(x + 8 + o, by + 4 + o, 1, 5, ic); }
        reg(x, by - 2, 12, 17, key, h_plb, mk[i], false);
    }
    char a[8], b[8], m[24]; fmt((int)P.pos, a);
    fmt(P.cur >= 0 && n ? (tracks[P.cur].dur ? tracks[P.cur].dur : -1) : -1, b);
    sprintf(m, "%s/%s", a, b);
    inset(X + 172, by, 62, 13, C(LCD)); txt(m, X + 175, by + 4, C(LCDT));
    long tot = 0; for (int i = 0; i < n; i++) tot += tracks[i].dur;
    sprintf(m, "%d ITENS", n); txt(m, X + 238, by + 1, C(LAB));
    sprintf(m, "%ld:%02ld", tot / 60, tot % 60); txt(m, X + 238, by + 8, C(LAB));
}

// ======================= pastas (botao eject) =======================
static void h_dir(int ev, int top, int x, int y);
#define DIR_ROW 23                                // linhas grandes, para o dedo
static bool at_root(void)       // o topo e a pasta de musicas do CONFIG (ou a raiz do cartao)
{
    char top[PATHLEN]; snprintf(top, sizeof top, "/sd%s", cfg.pasta);
    return !strcmp(dir_path, "/sd") || !strcasecmp(dir_path, top);
}
static void dir_up(void)
{
    char p[PATHLEN]; snprintf(p, sizeof p, "%s", dir_path);
    char *s = strrchr(p, '/');
    if (s && strlen(p) > 3) *s = 0;
    if (strlen(p) < 3) strcpy(p, "/sd");
    dir_load(p);
}
// tocar a partir das pastas: a lista completa continua; so pula para a musica (ou a 1a faixa da pasta)
static void play_dir(const char *path, const char *start_file)
{
    char top[PATHLEN]; snprintf(top, sizeof top, "/sd%s", cfg.pasta);
    size_t tl = strlen(top), pl = strlen(path);
    bool dentro = !strncasecmp(path, top, tl) && (path[tl] == 0 || path[tl] == '/');
    if (!dentro) {                                   // fora da pasta de musicas: lista so desta pasta
        player_stop_wait(); playlist_scan(path); P.cur = -1;
    } else if (strcasecmp(playlist_root, top)) {     // a lista estava reduzida: volta a ser a completa
        player_stop_wait(); playlist_scan(top); P.cur = -1;
    }
    int idx = -1;
    for (int i = 0; i < ntracks && idx < 0; i++) {
        const char *t = tracks[i].path;
        if (start_file) { if (!strcmp(t, start_file)) idx = i; }
        else if (!strncasecmp(t, path, pl) && t[pl] == '/') idx = i;
    }
    if (idx < 0) { msg("NENHUM MP3 NESTA PASTA", 2.5); return; }
    sel = idx; player_play(idx); show_cur();
    if (!start_file) { char m[64]; int n = 0; for (int i = idx; i < ntracks && !strncasecmp(tracks[i].path, path, pl) && tracks[i].path[pl] == '/'; i++) n++;
        snprintf(m, sizeof m, "%d FAIXAS NESTA PASTA", n); msg(m, 2.5); }
    go(SC_MAIN);
}
static void h_dirbtn(int ev, int k, int x, int y)
{
    if (ev != EV_TAP) return;
    if (k == K_TOCAR) play_dir(dir_path, NULL);
    else if (k == K_TUDO) { char p[PATHLEN]; snprintf(p, sizeof p, "/sd%s", cfg.pasta); play_dir(p, NULL); }
    else if (k == K_DIRB) { if (at_root()) go(SC_PL); else dir_up(); }
    else if (k == K_LISTA) go(SC_PL);
}
static void h_dir(int ev, int top, int x, int y)
{
    int vis = dir_vis, n = dir_n + dir_pre();
    if (ev == EV_DOWN) { drag_sc = dir_scroll; drag_y0 = y; }
    else if (ev == EV_MOVE) { dir_scroll = clampf(drag_sc - (y - drag_y0) / (float)DIR_ROW, 0, n > vis ? n - vis : 0);
        if (!ativo()) dir_sel = (int)dir_scroll; }
    else if (ev == EV_TAP) {
        int r = (y - top - 2) / DIR_ROW;
        if (y < top || r < 0 || r >= vis) return;              // fora das linhas visiveis: ignora
        int i = r + (int)dir_scroll;
        if (i < 0 || i >= n) return;
        dir_sel = i;
        i = dir_row(i);
        if (i == DR_VOLTAR) { dir_up(); return; }
        if (i == DR_TOCAR) { play_dir(dir_path, NULL); return; }
        char p[PATHLEN]; snprintf(p, sizeof p, "%s/%s", dir_path, dir_names[i]);
        if (dir_isd[i]) dir_load(p);
        else play_dir(dir_path, p);
    }
}
static void draw_dir(int X, int Y)
{
    win(X, Y, 300, 232, "PASTAS", true);
    char m[PATHLEN + 8]; snprintf(m, sizeof m, "%s", dir_path + 3); if (!m[0]) strcpy(m, "/");
    char t[PATHLEN]; norm(m, t, sizeof t);
    int L = strlen(t); txtn(L > 70 ? t + L - 70 : t, X + 8, Y + 19, C(LAB));
    dir_vis = 8;
    int LX = X + 6, top = Y + 27, vis = dir_vis;
    inset(LX, top, 280, 184, C(PLBG));
    bool root = at_root(); int n = dir_n + dir_pre();
    dir_scroll = clampf(dir_scroll, 0, n > vis ? n - vis : 0);
    int sc = (int)dir_scroll;
    clip(LX + 1, top + 1, 278, 182);
    for (int r = 0; r < vis && sc + r < n; r++) {
        int i = sc + r, y0 = top + 2 + r * DIR_ROW, y = y0 + 6;
        if (r) rect(LX + 3, y0 - 1, 274, 1, C(LO));                     // separador entre as linhas
        if (i == dir_sel) rect(LX + 2, y0, 276, DIR_ROW - 1, C(SEL));
        int k = dir_row(i);
        if (k == DR_VOLTAR) { txt2(".. VOLTAR", LX + 6, y, C(PLC)); continue; }
        if (dir_isd[k]) { rect(LX + 5, y + 1, 12, 9, C(TB2)); rect(LX + 5, y - 1, 5, 2, C(TB2)); txtcut2(dir_names[k], 31, LX + 22, y, C(PLC)); }
        else { char nn[96]; snprintf(nn, sizeof nn, "%s", dir_names[k]); char *d = strrchr(nn, '.'); if (d) *d = 0; txtcut2(nn, 33, LX + 6, y, C(PLT)); }
    }
    if (!n) txt("PASTA VAZIA", LX + 8, top + 8, C(PLT));
    noclip();
    reg(LX, top, 280, 184, 0, h_dir, top, true);
    inset(X + 288, top, 8, 184, C(LO));
    SB[1].top = top; SB[1].h = 184; SB[1].thumb = n > vis ? (182 * vis / n < 14 ? 14 : 182 * vis / n) : 184;
    reg(X + 284, top, 16, 184, 0, h_sbar, 1, true);
    if (n > vis) { int th = 182 * vis / n; if (th < 14) th = 14; int ty = top + 1 + (int)((182 - th) * dir_scroll / (n - vis)); bev(X + 289, ty, 6, th, false); }
    int by = Y + 215;
    if (!root) btn(X + 6, by, 50, 13, "VOLTAR", K_DIRB, h_dirbtn, K_DIRB);   // sobe um nivel
    btn(X + 60, by, 100, 13, "TOCAR ESTA PASTA", K_TOCAR, h_dirbtn, K_TOCAR);
    btn(X + 164, by, 70, 13, "TOCAR TUDO", K_TUDO, h_dirbtn, K_TUDO);
    btn(X + 238, by, 56, 13, "LISTA", K_LISTA, h_dirbtn, K_LISTA);          // volta para a lista completa
}

// ======================= skins =======================
static bool apply_wsz(int k);
static void h_skin(int ev, int top, int x, int y)
{
    int items = NSK + nwsz, vis = 8;
    if (ev == EV_DOWN) { drag_sc = sk_scroll; drag_y0 = y; }
    else if (ev == EV_MOVE) sk_scroll = clampf(drag_sc - (y - drag_y0) / 22.0f, 0, items > vis ? items - vis : 0);
    else if (ev == EV_TAP) {
        int r = (y - top - 2) / 22;
        if (y < top || r < 0 || r >= vis) return;              // fora das linhas visiveis: ignora
        int i = r + (int)sk_scroll;
        if (i < 0 || i >= items) return;
        if (i < NSK) { set_skin(i); config_save_soon(); char m[40]; sprintf(m, "SKIN: %s", SKS[i].name); msg(m, 1.5); }
        else apply_wsz(i - NSK);
    }
}
static void spr_t(const img_t *im, int sx, int sy, int w, int h, int dx, int dy);
static void skin_preview(int k, int px0, int py)
{
    skin_t *s = &SKT[k];
    rect(px0, py, 74, 17, s->c[LO]); rect(px0 + 1, py + 1, 72, 15, s->c[FR]);
    for (int j = 0; j < 3; j++) rect(px0 + 3, py + 3 + j * 2, 68, 1, j % 2 ? s->c[TB1] : s->c[TB2]);
    rect(px0 + 3, py + 9, 24, 6, s->c[LCD]);
    static const int hh[6] = {3, 5, 4, 6, 2, 4};
    for (int b = 0; b < 6; b++) for (int q = 0; q < hh[b]; q++) rect(px0 + 4 + b * 4, py + 14 - q, 3, 1, s->cols[q * 2]);
    for (int b = 0; b < 4; b++) { rect(px0 + 30 + b * 10, py + 9, 9, 6, s->c[BTN]); rect(px0 + 30 + b * 10, py + 9, 9, 1, s->c[BTNHI]); rect(px0 + 32 + b * 10, py + 11, 4, 2, s->c[ICON]); }
}
static void draw_skins(int X, int Y)
{
    skin_t *keep = SK; SK = &SKT[0];          // telas que o Winamp nao tinha usam sempre a skin padrao
    win(X, Y, 300, 232, "SKINS", true);
    char m[64]; sprintf(m, "INTERNAS: %d  -  PASTA /SKINS: %d ARQUIVOS .WSZ", NSK, nwsz); txt(m, X + 8, Y + 20, C(LAB));
    inset(X + 6, Y + 30, 288, 180, C(PLBG));
    int items = NSK + nwsz, vis = 8, top = Y + 30;
    sk_scroll = clampf(sk_scroll, 0, items > vis ? items - vis : 0);
    int sc = (int)sk_scroll;
    clip(X + 7, Y + 31, 286, 178);
    for (int r = 0; r < vis && sc + r < items; r++) {
        int i = sc + r, y = Y + 32 + r * 22; bool on = i == skin_idx;
        if (on) rect(X + 8, y, 284, 21, C(SEL));
        uint16_t c = on ? WHITE : C(PLT);
        if (i < NSK) {
            txt(SKS[i].name, X + 12, y + 4, c); txt("VARIACAO INTERNA", X + 12, y + 12, on ? WHITE : C(LAB));
            if (on) txt("EM USO", X + 170, y + 8, WHITE);
            skin_preview(i, X + 214, y + 2);
        } else {
            char nm[64]; snprintf(nm, sizeof nm, "%s", wsz_names[i - NSK]); char *dt = strrchr(nm, '.'); if (dt) *dt = 0;
            txtcut(nm, 40, X + 12, y + 4, c); txt("SKIN CLASSICA .WSZ", X + 12, y + 12, on ? WHITE : C(LAB));
            if (on) txt("EM USO", X + 170, y + 8, WHITE);
            if (on && WZ.main.px) spr_t(&WZ.main, 0, 0, 74, 17, X + 214, y + 2);
        }
    }
    noclip();
    reg(X + 6, Y + 30, 288, 180, 0, h_skin, top, true);
    txt("COPIE OS .WSZ PARA /SKINS NO CARTAO", X + 6, Y + 219, C(LAB));
    btn(X + 248, Y + 214, 46, 14, "VOLTAR", K_SKB, hgo, 0);
    SK = keep;
}

// ======================= radio =======================
static bool in_poly(float x, float y, const float (*p)[2], int n)
{
    bool c = false;
    for (int i = 0, j = n - 1; i < n; j = i++)
        if ((p[i][1] > y) != (p[j][1] > y) && x < (p[j][0] - p[i][0]) * (y - p[i][1]) / (p[j][1] - p[i][1]) + p[i][0]) c = !c;
    return c;
}
#define MAPW 286
#define MAPH 136
static uint16_t *mapbuf;
static void map_build(void)
{
    // poligonos completos (com o extremo leste e a Australia de verdade)
    static const float P0[][2] = {{-168,66},{-156,71},{-120,70},{-95,72},{-80,73},{-62,60},{-55,52},{-66,44},{-76,35},{-81,25},{-97,26},{-97,20},{-87,15},{-83,9},{-78,8},{-92,15},{-105,20},{-117,32},{-124,40},{-125,49},{-135,58},{-150,60},{-165,62}};
    static const float P1[][2] = {{-45,60},{-20,70},{-20,80},{-60,82},{-70,76},{-55,65}};
    static const float P2[][2] = {{-78,8},{-60,10},{-50,0},{-35,-6},{-40,-22},{-58,-38},{-66,-55},{-74,-50},{-72,-30},{-70,-18},{-80,-5}};
    static const float P3[][2] = {{-10,36},{-9,44},{-2,48},{-5,58},{8,63},{20,70},{30,70},{40,66},{40,46},{28,41},{20,40},{12,44},{3,43}};
    static const float P4[][2] = {{-5,50},{2,52},{-2,57},{-5,58},{-6,54}};
    static const float P5[][2] = {{-17,15},{-17,21},{-10,30},{-5,36},{10,37},{32,31},{35,28},{43,12},{51,12},{40,-3},{40,-15},{33,-27},{20,-35},{12,-17},{9,4},{-8,5}};
    static const float P6[][2] = {{44,-25},{50,-15},{49,-12},{44,-17}};
    static const float P7[][2] = {{40,46},{40,66},{60,70},{80,73},{110,77},{140,72},{170,70},{180,66},{160,60},{143,52},{135,43},{122,40},{121,30},{110,20},{105,10},{100,13},{98,8},{92,21},{80,15},{77,8},{72,20},{66,25},{57,25},{50,30},{56,25},{52,17},{43,13},{35,32},{36,36},{30,41}};
    static const float P8[][2] = {{130,31},{140,35},{142,42},{141,45},{139,40},{132,34}};
    static const float P9[][2] = {{95,5},{105,-6},{115,-8},{125,-9},{120,-2},{110,2},{100,2}};
    static const float PA[][2] = {{114,-22},{123,-16},{131,-12},{137,-12},{142,-11},{146,-19},{153,-26},{150,-37},{141,-38},{131,-31},{115,-34}};
    static const struct { const float (*p)[2]; int n; } PL[] = {
        {P0, 23}, {P1, 6}, {P2, 11}, {P3, 13}, {P4, 5}, {P5, 16}, {P6, 4}, {P7, 30}, {P8, 6}, {P9, 7}, {PA, 11} };
    mapbuf = heap_caps_malloc(MAPW * MAPH * 2, MALLOC_CAP_SPIRAM);
    if (!mapbuf) return;
    skin_t *k = &SKT[0];
    for (int i = 0; i < MAPW * MAPH; i++) mapbuf[i] = k->c[LCD];
    for (int y = 1; y < MAPH; y += 3) for (int x = 1; x < MAPW; x += 3) {
        float lon = x * 360.0f / MAPW - 180, lat = 84 - y * 142.0f / MAPH;
        bool land = false;
        for (unsigned q = 0; q < sizeof PL / sizeof PL[0] && !land; q++) land = in_poly(lon, lat, PL[q].p, PL[q].n);
        if (land) { mapbuf[y * MAPW + x] = k->c[LCDT]; mapbuf[y * MAPW + x + 1] = k->c[LCDT]; mapbuf[(y + 1) * MAPW + x] = k->c[LCDT]; mapbuf[(y + 1) * MAPW + x + 1] = k->c[LCDT]; }
        else mapbuf[y * MAPW + x] = k->c[LCDD];
    }
}

static int radio_tab = 1, rsel = 0;     // 0 = globo, 1 = lista
static float rl_scroll;
static int rows_n; static int16_t rows[200];

// linhas da lista: cabecalho de grupo (-1 - indice do primeiro) ou estacao (indice)
static void radio_rows(void)
{
    rows_n = 0;
    static bool used[128];
    memset(used, 0, sizeof used);
    for (int i = 0; i < nstations && rows_n < 199; i++) {
        if (used[i]) continue;
        rows[rows_n++] = -1 - i;
        for (int j = i; j < nstations && rows_n < 199; j++)
            if (!used[j] && !strcmp(stations[j].group, stations[i].group)) { used[j] = true; rows[rows_n++] = j; }
    }
}
static void pin_xy(int i, int mx, int my, int *x, int *y)
{
    *x = mx + (int)lroundf((stations[i].lon + 180) / 360 * MAPW);
    *y = my + (int)lroundf((84 - stations[i].lat) / 142 * MAPH);
    for (int k = 0; k < i; k++) {                           // pinos colados: afasta um pouco
        if (!stations[k].has_geo) continue;
        int kx = mx + (int)lroundf((stations[k].lon + 180) / 360 * MAPW), ky = my + (int)lroundf((84 - stations[k].lat) / 142 * MAPH);
        if (abs(kx - *x) < 2 && abs(ky - *y) < 2) *x += 3;
    }
}
static void h_rtab(int ev, int t, int x, int y) { if (ev == EV_TAP) radio_tab = t; }
static void h_map(int ev, int a, int x, int y)
{
    if (ev != EV_TAP) return;
    int mx = a >> 16, my = a & 0xFFFF, near[16], nn = 0;
    for (int i = 0; i < nstations && nn < 16; i++) {
        if (!stations[i].has_geo) continue;
        int px, py; pin_xy(i, mx, my, &px, &py);
        if ((px - x) * (px - x) + (py - y) * (py - y) <= 12 * 12) near[nn++] = i;
    }
    if (!nn) return;
    int k = 0; for (int i = 0; i < nn; i++) if (near[i] == rsel) k = (i + 1) % nn;   // toques seguidos alternam entre os vizinhos
    rsel = near[k];
    msg(stations[rsel].name, 1.5);
}
static void h_rlist(int ev, int top, int x, int y)
{
    int vis = 11;
    if (ev == EV_DOWN) { drag_sc = rl_scroll; drag_y0 = y; }
    else if (ev == EV_MOVE) rl_scroll = clampf(drag_sc - (y - drag_y0) / 12.0f, 0, rows_n > vis ? rows_n - vis : 0);
    else if (ev == EV_TAP) {
        int r = (y - top - 2) / 12 + (int)rl_scroll;
        if (r < 0 || r >= rows_n) return;
        if (rows[r] >= 0) { rsel = rows[r]; radio_play(rsel); }
    }
}
enum { K_RVM = 120, K_RVP, K_RPLAY, K_RTG, K_RTL };
static void h_rbtn(int ev, int k, int x, int y)
{
    if (ev != EV_TAP) return;
    if (k == K_RVM || k == K_RVP) {
        cfg.volume = clampi(cfg.volume + (k == K_RVP ? 5 : -5), 0, 100); config_save_soon();
        char m[24]; sprintf(m, "VOLUME: %d%%", cfg.volume); msg(m, 1.2);
    } else if (k == K_RPLAY) {
        if (RS.state != R_OFF && RS.state != R_ERROR && RS.cur >= 0) { radio_stop(); msg("RADIO PARADA - MP3 VOLTARAM", 2); }
        else if (nstations) radio_play(rsel);
    }
}

static void draw_radio(int X, int Y)
{
    skin_t *keep = SK; SK = &SKT[0];
    if (!mapbuf) map_build();
    win(X, Y, 300, 232, "RADIO", true);
    tog(X + 6, Y + 17, 46, 12, "GLOBO", radio_tab == 0, K_RTG, h_rtab, 0);
    tog(X + 54, Y + 17, 46, 12, "LISTA", radio_tab == 1, K_RTL, h_rtab, 1);
    // sinal do WiFi: verde conectado (barras pela forca do sinal), vermelho sem conexao
    {
        int lit = !RS.wifi_ok ? 4 : RS.rssi > -55 ? 4 : RS.rssi > -65 ? 3 : RS.rssi > -75 ? 2 : 1;
        uint16_t on = RS.wifi_ok ? rgb(0x30e040) : rgb(0xe03030), off = rgb(0x3a3f4a);
        int bx = X + 280, byy = Y + 28;
        for (int b = 0; b < 4; b++) rect(bx + b * 4, byy - 3 - b * 2, 3, 3 + b * 2, b < lit ? on : off);
        const char *w = !cfg.ssid[0] ? "NO WIFI (CONFIG.TXT)" : RS.wifi_ok ? "WIFI" : "NO WIFI";
        txt(w, bx - 4 - tw(w), Y + 21, RS.wifi_ok ? on : rgb(0xe03030));
    }
    if (rsel >= nstations) rsel = 0;
    int bl = (now_ms() / 400) % 2;
    if (radio_tab == 0) {
        int mx = X + 7, my = Y + 33;
        inset(X + 6, Y + 32, 288, 138, C(LCD));
        if (mapbuf) for (int j = 0; j < MAPH; j++) memcpy(fb + (my + j) * W + mx, mapbuf + j * MAPW, MAPW * 2);
        for (int i = 0; i < nstations; i++) {
            if (!stations[i].has_geo) continue;
            int px, py; pin_xy(i, mx, my, &px, &py);
            bool on = i == RS.cur && radio_active;
            rect(px - 1, py - 1, 3, 3, on ? rgb(0xffe060) : C(PLC));
            if (i == rsel && bl) { rect(px - 3, py - 3, 7, 1, C(PLC)); rect(px - 3, py + 3, 7, 1, C(PLC)); rect(px - 3, py - 3, 1, 7, C(PLC)); rect(px + 3, py - 3, 1, 7, C(PLC)); }
        }
        reg(mx, my, MAPW, MAPH, 0, h_map, (mx << 16) | my, false);
    } else {
        radio_rows();
        int top = Y + 32, vis = 11;
        inset(X + 6, top, 288, 138, C(PLBG));
        rl_scroll = clampf(rl_scroll, 0, rows_n > vis ? rows_n - vis : 0);
        int sc = (int)rl_scroll;
        clip(X + 7, top + 1, 286, 136);
        for (int r = 0; r < vis && sc + r < rows_n; r++) {
            int y = top + 4 + r * 12, k = rows[sc + r];
            if (k < 0) { txt("> ", X + 10, y, C(PLC)); txtcut(stations[-1 - k].group, 60, X + 18, y, C(PLC)); continue; }
            bool on = k == RS.cur && radio_active;
            if (k == rsel) rect(X + 8, y - 2, 284, 11, C(SEL));
            char nm[80]; snprintf(nm, sizeof nm, "%s%s", on ? "* " : "  ", stations[k].name);
            txtcut(nm, 44, X + 18, y, on ? C(PLC) : C(PLT));
            if (stations[k].place[0]) txtcut(stations[k].place, 16, X + 204, y, C(PLT));
        }
        if (!nstations) txt("NENHUMA RADIO EM /RADIOS/RADIOS.M3U", X + 12, top + 8, C(PLT));
        noclip();
        reg(X + 6, top, 288, 138, 0, h_rlist, top, true);
    }
    // informacao da estacao
    inset(X + 6, Y + 172, 288, 38, C(LCD));
    int si = radio_active && RS.cur >= 0 ? RS.cur : rsel;
    if (nstations) txtcut(stations[si].name, 70, X + 10, Y + 176, C(PLC));
    clip(X + 7, Y + 184, 286, 8);
    if (radio_active && RS.title[0]) {
        char t[200], n[200]; snprintf(t, sizeof t, "%s  ***  ", RS.title); norm(t, n, sizeof n);
        int wdt = strlen(n) * 4;
        if (wdt < 280 + 28) txtn(n, X + 10, Y + 185, C(LCDT));
        else { mq += 0.7f; if (mq >= wdt) mq -= wdt; txtn(n, X + 10 - (int)mq, Y + 185, C(LCDT)); txtn(n, X + 10 - (int)mq + wdt, Y + 185, C(LCDT)); }
    } else txtcut(radio_active || RS.state == R_ERROR || !RS.wifi_ok ? RS.status : (stations && nstations ? stations[si].group : ""), 70, X + 10, Y + 185, C(LCDT));
    noclip();
    char inf[64] = "";
    if (radio_active && RS.state == R_PLAY) snprintf(inf, sizeof inf, "%s %d KBPS %d KHZ  BUFFER %d%%", RS.codec, RS.kbps, P.khz, RS.buf_pct);
    else if (radio_active) snprintf(inf, sizeof inf, "%s", RS.status);
    if (cfg.nivelar && radio_active) { int l = strlen(inf); snprintf(inf + l, sizeof inf - l, "  NIV %+d DB", (int)lroundf(P.nivel_db)); }
    txtcut(inf, 70, X + 10, Y + 194, C(LAB));
    // botoes
    int by = Y + 213;
    btn(X + 6, by, 34, 15, "VOL-", K_RVM, h_rbtn, K_RVM);
    btn(X + 44, by, 34, 15, "VOL+", K_RVP, h_rbtn, K_RVP);
    char v[12]; sprintf(v, "%d%%", cfg.volume); txt(v, X + 84, by + 5, C(LAB));
    bool playing = RS.cur >= 0 && radio_active && RS.state != R_ERROR;
    btn(X + 112, by, 60, 15, playing ? "PARAR" : "TOCAR", K_RPLAY, h_rbtn, K_RPLAY);
    btn(X + 248, by, 46, 15, "VOLTAR", K_SKB, hgo, 0);
    SK = keep;
}

// ======================= diagnostico =======================
static void h_diag(int ev, int a, int x, int y) { if (ev == EV_TAP) { diag_until = 0; go(SC_MAIN); } }
static void draw_diag(void)
{
    SK = &SKT[0];
    rect(0, 0, W, H, BLACK);
    txt("ESP-PLAYER - " VERSAO, 8, 6, C(LCDT));
    for (int i = 0; i < 4; i++) txt(hwinfo[i], 8, 18 + i * 9, WHITE);
    char m[96]; snprintf(m, sizeof m, "MUSICAS: %d FAIXAS EM %s%s", ntracks, cfg.pasta, ntracks >= MAXTRACKS ? " (LIMITE!)" : ""); txt(m, 8, 54, WHITE);
    snprintf(m, sizeof m, "ROTACAO=%s INVERTER_CORES=%d BGR=%d", cfg.rotacao ? "USB_DIREITA" : "USB_ESQUERDA", cfg.inverter_cores, cfg.bgr); txt(m, 8, 63, GREY);
    static const uint32_t bars[4] = {0xff0000, 0x00ff00, 0x0000ff, 0xffffff};
    static const char *bn[4] = {"VERMELHO", "VERDE", "AZUL", "BRANCO"};
    for (int i = 0; i < 4; i++) { rect(8 + i * 76, 76, 72, 28, rgb(bars[i])); txt(bn[i], 8 + i * 76 + (72 - tw(bn[i])) / 2, 108, WHITE); }
    txt("SE AS CORES NAO BATEREM COM OS NOMES, TROQUE", 8, 120, GREY);
    txt("INVERTER_CORES OU BGR NO CONFIG.TXT", 8, 128, GREY);
    rect(0, 0, W, 1, GREY); rect(0, H - 1, W, 1, GREY); rect(0, 0, 1, H, GREY); rect(W - 1, 0, 1, H, GREY);
    txt("TOQUE NOS CANTOS: A CRUZ DEVE FICAR SOB O DEDO", 8, 142, WHITE);
    if (diag_tx >= 0) {
        rect(diag_tx - 8, diag_ty, 17, 1, rgb(0xffff00)); rect(diag_tx, diag_ty - 8, 1, 17, rgb(0xffff00));
        snprintf(m, sizeof m, "X=%d Y=%d", diag_tx, diag_ty); txt(m, 8, 151, rgb(0xffff00));
    }
    txt("BOTAO IO21: CURTO = PLAY/PAUSA, LONGO = DORMIR", 8, 166, GREY);
    int left = diag_until == INT64_MAX ? -1 : (int)((diag_until - now_ms()) / 1000); if (left < -1) left = 0;
    if (left >= 0) { snprintf(m, sizeof m, "CONTINUA SOZINHO EM %d S", left); txt(m, 8, 220, GREY); }
    else txt("TOQUE EM CONTINUAR PARA SAIR", 8, 220, GREY);
    btn(226, 212, 86, 20, "CONTINUAR", K_DIAG + 1, h_diag, 0);
    // toque livre no resto da tela so mostra a cruz
}

// ======================= skins .wsz (sprites do Winamp 2.x) =======================
static void spr_t(const img_t *im, int sx, int sy, int w, int h, int dx, int dy)
{
    if (!im || !im->px || sx < 0 || sy < 0 || sx + w > im->w || sy + h > im->h) return;
    for (int j = 0; j < h; j++) {
        int y = dy + j; if (y < cly0 || y >= cly1) continue;
        const uint16_t *s = im->px + (sy + j) * im->w + sx;
        int x0 = dx, x1 = dx + w, o = 0;
        if (x0 < clx0) { o = clx0 - x0; x0 = clx0; }
        if (x1 > clx1) x1 = clx1;
        if (x0 < x1) memcpy(fb + y * W + x0, s + o, (x1 - x0) * 2);
    }
}
static const char TR0[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ\"@", TR1[] = "0123456789\x01.:()-'!_+\\/[]^&%,=$#";
static void wtxtn(const char *s, int x, int y)
{
    if (!WZ.text.px) { txtn(s, x, y + 1, C(PLT)); return; }
    for (; *s; s++, x += 5) {
        int cx = 30, cy = 0; const char *p;
        if (*s && (p = strchr(TR0, *s))) { cx = p - TR0; cy = 0; }
        else if (*s && (p = strchr(TR1, *s))) { cx = p - TR1; cy = 1; }
        else if (*s == '?') { cx = 3; cy = 2; } else if (*s == '*') { cx = 4; cy = 2; }
        spr_t(&WZ.text, cx * 5, cy * 6, 5, 6, x, y);
    }
}
static void wtxt(const char *s, int x, int y) { char b[200]; norm(s, b, sizeof b); wtxtn(b, x, y); }

static void plframe(int X, int Y, int w, int h, bool title)
{
    const img_t *P = &WZ.pledit;
    rect(X + 12, Y + 20, w - 32, h - 58, C(PLBG));
    for (int x = X + 25; x < X + w - 25; x += 25) spr_t(P, 127, 0, X + w - 25 - x < 25 ? X + w - 25 - x : 25, 20, x, Y);
    spr_t(P, 0, 0, 25, 20, X, Y); spr_t(P, 153, 0, 25, 20, X + w - 25, Y);
    if (title) spr_t(P, 26, 0, 100, 20, X + (w - 100) / 2, Y);
    for (int y = Y + 20; y < Y + h - 38; y += 29) { int hh = Y + h - 38 - y < 29 ? Y + h - 38 - y : 29; spr_t(P, 0, 42, 12, hh, X, y); spr_t(P, 31, 42, 20, hh, X + w - 20, y); }
    for (int x = X + 125; x < X + w - 150; x += 25) spr_t(P, 179, 0, X + w - 150 - x < 25 ? X + w - 150 - x : 25, 38, x, Y + h - 38);
    spr_t(P, 0, 72, 125, 38, X, Y + h - 38); spr_t(P, 126, 72, 150, 38, X + w - 150, Y + h - 38);
}

static void draw_main_wsz(int X, int Y)
{
    #define SP(im, sx, sy, w, h, dx, dy) spr_t(&WZ.im, sx, sy, w, h, X + (dx), Y + (dy))
    SP(main, 0, 0, 275, 116, 0, 0); SP(titlebar, 27, 0, 275, 14, 0, 0); SP(titlebar, 304, 0, 8, 43, 10, 22);
    if (cfg.lupa > 0) for (int i = 0; i < 5; i++) reg(X + 7, Y + 22 + i * 86 / 10, 14, 9, K_CL0 + 1 + i, h_clut, i, false);
    else reg(X + 3, Y + 16, 21, 50, K_CL0, h_clut, -1, false);   // sem lupa: letras O A I D V abrem o menu grande
    bool playing = P.state != ST_STOP, live = P.state == ST_PLAY, paused = P.state == ST_PAUSE;
    SP(playpaus, live ? 0 : paused ? 9 : 18, 0, 9, 9, 26, 28); SP(playpaus, live ? 36 : 39, 0, 3, 9, 24, 28);
    const img_t *nm = WZ.nums_ex.px ? &WZ.nums_ex : &WZ.numbers;
    int dur = P.cur >= 0 && ntracks ? tracks[P.cur].dur : 0;
    bool rem = remain && dur > 0, blink = paused && (now_ms() / 500) % 2;
    if (playing && !blink) {
        int t = rem ? dur - (int)P.pos : (int)P.pos; if (t < 0) t = 0;
        int ds[4] = {(t / 600) % 10, (t / 60) % 10, (t % 60) / 10, t % 10}, xs[4] = {48, 60, 78, 90};
        for (int i = 0; i < 4; i++) spr_t(nm, ds[i] * 9, 0, 9, 13, X + xs[i], Y + 26);
        if (rem) { if (WZ.nums_ex.px) spr_t(nm, 99, 0, 9, 13, X + 36, Y + 26); else spr_t(nm, 20, 6, 5, 1, X + 39, Y + 32); }
    }
    reg(X + 24, Y + 18, 76, 24, 0, h_time, 0, false);
    int y0 = Y + 43;
    if (cfg.visual == 0) {
        uint16_t pkc = rgb(WZ.vc[23]);
        for (int b = 0; b < 18; b++) {
            float v = live ? P.bars[b] : 0;
            barsv[b] = v > barsv[b] ? v : (barsv[b] - 0.8f > 0 ? barsv[b] - 0.8f : 0);
            peaks[b] = barsv[b] >= peaks[b] ? barsv[b] : (peaks[b] - 0.22f > 0 ? peaks[b] - 0.22f : 0);
            int x = X + 27 + b * 4, h = (int)(barsv[b] + 0.5f);
            for (int r = 0; r < h && r < 16; r++) rect(x, y0 + 15 - r, 3, 1, SK->cols[r]);
            int pkk = (int)(peaks[b] + 0.5f);
            if (pkk > 0) rect(x, y0 + 15 - pkk, 3, 1, pkc);
        }
    } else if (cfg.visual == 1) {
        uint16_t oc = rgb(WZ.vc[18]);
        for (int i = 0; i < 72; i++) { int v = live ? P.osc[i] : 0; rect(X + 27 + i, clampi(y0 + 8 + v, y0, y0 + 15), 1, 1, oc); }
    }
    reg(X + 24, Y + 42, 76, 19, K_CL0 + 4, h_clut, 4, false);

    clip(X + 111, Y + 27, 154, 6);
    if (now_ms() < P.msg_until) { char b[64]; norm(P.msg, b, sizeof b); if (strlen(b) > 31) { b[30] = '.'; b[31] = 0; } wtxtn(b, X + 111, Y + 27); }
    else {
        char s[200], n[200]; marquee_text(s, sizeof s); norm(s, n, sizeof n);
        int w = strlen(n) * 5;
        if (w < 154) wtxtn(n, X + 111, Y + 27);
        else { mq += 0.7f; if (mq >= w) mq -= w; int o = (int)mq; wtxtn(n, X + 111 - o, Y + 27); wtxtn(n, X + 111 - o + w, Y + 27); }
    }
    noclip();
    if (playing) { char kb[8], khz[8]; sprintf(kb, "%3d", P.kbps % 1000); sprintf(khz, "%2d", P.khz % 100); wtxtn(kb, X + 111, Y + 43); wtxtn(khz, X + 156, Y + 43); }
    SP(monoster, 29, playing && P.channels == 1 ? 0 : 12, 27, 12, 212, 41);
    SP(monoster, 0, playing && P.channels == 2 ? 0 : 12, 29, 12, 239, 41);

    float vol = cfg.volume / 100.0f;
    SP(volume, 0, (int)lroundf(vol * 27) * 15, 68, 13, 107, 57);
    SP(volume, pk == K_VOL ? 0 : 15, 422, 14, 11, 107 + (int)lroundf(vol * 51), 58);
    vol_span = 51; reg(X + 105, Y + 53, 72, 16, K_VOL, h_vol, X + 107, true);
    float bal = cfg.balanco / 100.0f;
    SP(balance, 9, (int)lroundf(fabsf(bal) * 27) * 15, 38, 13, 177, 57);
    SP(balance, pk == K_BAL ? 0 : 15, 422, 14, 11, 177 + (int)lroundf((bal + 1) / 2 * 24), 58);
    reg(X + 175, Y + 53, 42, 16, K_BAL, h_bal, X + 177, true);
    SP(shufrep, pk == K_EQB ? 46 : 0, bottom_eq ? 73 : 61, 23, 12, 219, 58); reg(X + 219, Y + 58, 23, 12, K_EQB, h_tog, K_EQB, false);
    SP(shufrep, pk == K_PLB ? 69 : 23, 61, 23, 12, 242, 58); reg(X + 242, Y + 58, 23, 12, K_PLB, h_tog, K_PLB, false);

    SP(posbar, 0, 0, 248, 10, 16, 72);
    if (dur > 0 && (playing || seekP >= 0)) {
        float f = seekP >= 0 ? seekP : clampf(P.pos / dur, 0, 1);
        SP(posbar, pk == K_POS ? 278 : 248, 0, 29, 10, 16 + (int)(f * 219), 72);
    }
    if (dur > 0) reg(X + 16, Y + 72, 248, 12, K_POS, h_pos, X + 16, true);

    static const int bk[5] = {K_PREV, K_PLAY, K_PAUSE, K_STOP, K_NEXT};
    for (int i = 0; i < 5; i++) {
        int w = i == 4 ? 22 : 23;
        SP(cbuttons, i * 23, pk == bk[i] ? 18 : 0, w, 18, 16 + i * 23, 88);
        reg(X + 16 + i * 23, Y + 86, w, 22, bk[i], h_transport, bk[i], false);
    }
    SP(cbuttons, 114, pk == K_EJ ? 16 : 0, 22, 16, 136, 89); reg(X + 136, Y + 86, 22, 22, K_EJ, h_tog, K_EJ, false);
    SP(shufrep, 28, (cfg.shuffle ? 30 : 0) + (pk == K_SHUF ? 15 : 0), 47, 15, 164, 89); reg(X + 164, Y + 89, 47, 15, K_SHUF, h_tog, K_SHUF, false);
    SP(shufrep, 0, (cfg.repeat ? 30 : 0) + (pk == K_REP ? 15 : 0), 28, 15, 210, 89); reg(X + 210, Y + 89, 28, 15, K_REP, h_tog, K_REP, false);
    reg(X + 246, Y + 88, 26, 18, K_DIAG, h_tog, K_DIAG, false);
    #undef SP
}

static void draw_eq_wsz(int X, int Y)
{
    if (!WZ.eqmain.px || WZ.eqmain.h < 294) { draw_eq(X, Y); return; }
    #define SP(sx, sy, w, h, dx, dy) spr_t(&WZ.eqmain, sx, sy, w, h, X + (dx), Y + (dy))
    sl_span = 51;
    SP(0, 0, 275, 116, 0, 0); SP(0, 134, 275, 14, 0, 0);
    bool on = cfg.eq_ligado, d = pk == K_EQON;
    SP(on ? (d ? 187 : 69) : (d ? 128 : 10), 119, 26, 12, 14, 18); reg(X + 14, Y + 18, 26, 12, K_EQON, h_tog, K_EQON, false);
    SP(auto_eq ? 95 : 36, 119, 32, 12, 40, 18); reg(X + 40, Y + 18, 32, 12, K_AUTO, h_tog, K_AUTO, false);
    SP(224, pk == K_PRES ? 176 : 164, 44, 12, 217, 18); reg(X + 217, Y + 18, 44, 12, K_PRES, h_tog, K_PRES, false);
    SP(0, 294, 113, 19, 86, 17);
    #define GY(v) clampi(9 - (int)lroundf((v) / 12.0f * 9), 0, 18)
    SP(0, 314, 113, 1, 86, 17 + GY(cfg.preamp));
    int ppx = -1, ppy = 0;
    for (int i = 0; i < 10; i++) {
        int x = X + 88 + (int)lroundf(i * 108 / 9.0f), y = GY(cfg.eq[i]);
        if (ppx >= 0) {
            int n = x - ppx;
            for (int k = 0; k <= n; k++) { int yy = (int)lroundf(ppy + (y - ppy) * (float)k / n); rect(ppx + k, Y + 17 + yy, 1, 1, WZ.has_eqline ? WZ.eqline[yy] : C(PLT)); }
        }
        ppx = x; ppy = y;
    }
    sl_y = Y + 38;
    for (int s = -1; s < 10; s++) {
        int x = s < 0 ? 21 : 78 + s * 18, val = s < 0 ? cfg.preamp : cfg.eq[s], key = s < 0 ? K_PRE : K_B0 + s;
        int i = (int)lroundf((val + 12) / 24.0f * 27);
        SP(13 + (i % 14) * 15, i < 14 ? 164 : 229, 14, 63, x, 38);
        SP(0, pk == key ? 176 : 164, 11, 11, x + 1, 38 + (int)lroundf((12 - val) / 24.0f * 51));
        reg(X + x - 2, Y + 36, 18, 67, key, h_slider, s, true);
    }
    #undef GY
    #undef SP
    presets_menu(X, Y);
}

static void draw_mini_wsz(int X, int Y)
{
    if (!WZ.pledit.px) { draw_mini(X, Y); return; }
    plframe(X, Y, 275, 116, true);
    int n = ntracks, st = clampi(P.cur - 1, 0, n > 4 ? n - 4 : 0);
    for (int r = 0; r < 4 && st + r < n; r++) {
        int i = st + r, y = Y + 24 + r * 14;
        row(i, X + 12, y, 243, 53);
        reg(X + 12, y - 3, 243, 14, 0, h_row, i, false);
    }
}

static void h_plw(int ev, int k, int x, int y)
{
    if (ev != EV_TAP) return;
    if (k == K_SKB) go(SC_SKINS);
    else if (k == K_EJ) go(SC_DIR);
    else h_plb(ev, k, x, y);
}
static void draw_pl_wsz(int X, int Y)
{
    int w = 300, h = 232, L = X + 12, T = Y + 20, LW = w - 32, LH = h - 58, vis = LH / 12, n = ntracks;
    plframe(X, Y, w, h, true);
    reg(X + w - 20, Y, 20, 14, K_CLOSE, hgo, 0, false);
    pl_vis = vis; pl_off = 2;
    pl_scroll = clampf(pl_scroll, 0, n > vis ? n - vis : 0);
    int sc = (int)pl_scroll;
    clip(L, T, LW, LH);
    for (int r = 0; r < vis && sc + r < n; r++) row(sc + r, L, T + 4 + r * 12, LW, (LW - 28) / 4);
    if (!n) txt("NENHUMA MUSICA ENCONTRADA", L + 6, T + 8, C(PLT));
    noclip();
    reg(L, T, LW, LH, 0, h_list, T, true);
    spr_t(&WZ.pledit, 52, 53, 8, 18, X + w - 15, T + (int)lroundf((LH - 18) * (n > vis ? pl_scroll / (n - vis) : 0)));
    SB[0].top = T; SB[0].h = LH; SB[0].thumb = 18;
    reg(X + w - 19, T, 17, LH, 0, h_sbar, 0, true);
    int by = Y + h - 30;
    static const int bk[4] = {K_ADD, K_REM, K_RAD, K_SKB};
    for (int i = 0; i < 4; i++) reg(X + 14 + i * 29, by, 22, 18, bk[i], h_plw, bk[i], false);
    reg(X + w - 48, by - 3, 30, 24, K_ADD, h_plw, K_ADD, false);        // LIST OPTS: alterna para as pastas
    int bx = X + w - 150, b0 = Y + h - 38;
    static const int mo[6] = {6, 14, 23, 31, 39, 48}, mk[6] = {K_PREV, K_PLAY, K_PAUSE, K_STOP, K_NEXT, K_EJ};
    for (int i = 0; i < 6; i++) reg(bx + mo[i], b0 + 19, 9, 14, K_M0 + i, h_plw, mk[i], false);
    long tot = 0; for (int i = 0; i < n; i++) tot += tracks[i].dur;
    char a[8], m[24];
    fmt(P.cur >= 0 && n && tracks[P.cur].dur ? tracks[P.cur].dur : -1, a);
    snprintf(m, sizeof m, "%s/%ld:%02ld", a, tot / 60 % 1000, tot % 60); wtxt(m, bx + 7, b0 + 10);
    fmt((int)P.pos, a); wtxt(a, bx + 66, b0 + 23);
}

// pastas dentro da janela da skin: LIST OPTS (e ADD) voltam para a lista
static bool dir_skin(void) { return use_wsz && WZ.pledit.px; }
static void h_dirw(int ev, int k, int x, int y)
{
    if (ev != EV_TAP) return;
    if (k == K_ADD || k == K_LISTA) go(SC_PL);
    else if (k == K_REM || k == K_EJ) return;
    else h_plw(ev, k, x, y);
}
static void draw_dir_wsz(int X, int Y)
{
    int w = 300, h = 232, L = X + 12, T = Y + 20, LW = w - 32, LH = h - 58;
    plframe(X, Y, w, h, true);
    reg(X + w - 20, Y, 20, 14, K_CLOSE, hgo, 0, false);
    char m[PATHLEN + 8], t[PATHLEN]; snprintf(m, sizeof m, "%s", dir_path + 3); if (!m[0]) strcpy(m, "/");
    norm(m, t, sizeof t); int pl = strlen(t);
    clip(L, T, LW, LH);
    txtn(pl > 66 ? t + pl - 66 : t, L + 2, T + 2, C(PLT));
    dir_vis = 7;
    int top = T + 9, vis = dir_vis, n = dir_n + dir_pre();
    dir_scroll = clampf(dir_scroll, 0, n > vis ? n - vis : 0);
    int sc = (int)dir_scroll;
    for (int r = 0; r < vis && sc + r < n; r++) {
        int i = sc + r, y0 = top + 2 + r * DIR_ROW, y = y0 + 6;
        if (i == dir_sel) rect(L, y0, LW, DIR_ROW - 1, C(SEL));
        uint16_t cp = i == dir_sel && SK->light ? WHITE : C(PLC), ct = i == dir_sel && SK->light ? WHITE : C(PLT);
        int k = dir_row(i);
        if (k == DR_VOLTAR) { txt2(".. VOLTAR", L + 4, y, cp); continue; }
        if (k == DR_TOCAR) { triR(L + 5, y, 5, cp); txt2(at_root() ? "TOCAR TUDO" : "TOCAR ESTA PASTA", L + 16, y, cp); continue; }
        if (dir_isd[k]) { rect(L + 3, y + 1, 12, 9, C(PLC)); rect(L + 3, y - 1, 5, 2, C(PLC)); txtcut2(dir_names[k], 29, L + 20, y, cp); }
        else { char nn[96]; snprintf(nn, sizeof nn, "%s", dir_names[k]); char *d = strrchr(nn, '.'); if (d) *d = 0; txtcut2(nn, 31, L + 4, y, ct); }
    }
    noclip();
    reg(L, top, LW, LH - 9, 0, h_dir, top, true);
    spr_t(&WZ.pledit, 52, 53, 8, 18, X + w - 15, T + (int)lroundf((LH - 18) * (n > vis ? dir_scroll / (n - vis) : 0)));
    SB[1].top = T; SB[1].h = LH; SB[1].thumb = 18;
    reg(X + w - 19, T, 17, LH, 0, h_sbar, 1, true);
    int by = Y + h - 30;
    static const int bk[4] = {K_ADD, K_REM, K_RAD, K_SKB};
    for (int i = 0; i < 4; i++) reg(X + 14 + i * 29, by, 22, 18, bk[i], h_dirw, bk[i], false);
    reg(X + w - 48, by - 3, 30, 24, K_LISTA, h_dirw, K_LISTA, false);     // LIST OPTS: volta para a lista
    int bx = X + w - 150, b0 = Y + h - 38;
    static const int mo[6] = {6, 14, 23, 31, 39, 48}, mk[6] = {K_PREV, K_PLAY, K_PAUSE, K_STOP, K_NEXT, K_EJ};
    for (int i = 0; i < 6; i++) reg(bx + mo[i], b0 + 19, 9, 14, K_M0 + i, h_dirw, mk[i], false);
    char a[8]; fmt((int)P.pos, a); wtxt(a, bx + 66, b0 + 23);
}

static int cmpstr(const void *a, const void *b) { return strcasecmp((const char *)a, (const char *)b); }
static bool apply_wsz(int k)
{
    char path[96], err[48];
    snprintf(path, sizeof path, "/sd/SKINS/%s", wsz_names[k]);
    if (!wsz_load(path, err, sizeof err)) { char m[64]; snprintf(m, sizeof m, "SKIN: %s", err); msg(m, 3); return false; }
    SKW = SKT[0];
    SKW.c[PLT] = rgb(WZ.pl_normal); SKW.c[PLC] = rgb(WZ.pl_current); SKW.c[PLBG] = rgb(WZ.pl_normalbg);
    SKW.c[SEL] = rgb(WZ.pl_selbg); SKW.c[LCD] = rgb(WZ.vc[0]); SKW.c[LCDT] = rgb(WZ.pl_normal); SKW.c[LAB] = SKW.c[PLT];
    for (int r = 0; r < 16; r++) SKW.cols[r] = rgb(WZ.vc[17 - r]);
    uint32_t bg = WZ.pl_normalbg;
    SKW.light = ((bg >> 16) & 255) * 0.3f + ((bg >> 8) & 255) * 0.59f + (bg & 255) * 0.11f > 140;
    use_wsz = true; skin_idx = NSK + k; SK = &SKW;
    snprintf(cfg.skin, sizeof cfg.skin, "%s", wsz_names[k]);
    config_save_soon();
    char m[64]; snprintf(m, sizeof m, "SKIN: %s", wsz_names[k]); msg(m, 2);
    return true;
}

// ======================= laco principal =======================
void ui_init(void)
{
    font_init();
    WHITE = rgb(0xffffff); BLACK = 0; GREY = rgb(0xc8c8c8);
    for (int k = 0; k < NSK; k++) {
        for (int i = 0; i < 18; i++) SKT[k].c[i] = rgb(SKS[k].c[i]);
        for (int i = 0; i < 16; i++) { float t = i / 15.0f; SKT[k].cols[i] = rgb(t < .5f ? mix(SKS[k].sp[0], SKS[k].sp[1], t * 2) : mix(SKS[k].sp[1], SKS[k].sp[2], (t - .5f) * 2)); }
        SKT[k].light = SKS[k].light;
    }
    skin_idx = 0;
    for (int k = 1; k < NSK; k++) if (!strcasecmp(cfg.skin, SKS[k].name)) skin_idx = k;
    SK = &SKT[skin_idx];
    size_t L = strlen(cfg.skin);
    if (L > 4 && !strcasecmp(cfg.skin + L - 4, ".wsz")) {
        load_wsz();
        int k = -1;
        for (int i = 0; i < nwsz; i++) if (!strcasecmp(wsz_names[i], cfg.skin)) k = i;
        if (k < 0 || !apply_wsz(k)) { set_skin(0); if (k < 0) msg("SKIN DO CONFIG.TXT NAO ESTA EM /SKINS", 4); }
    }
    screen = SC_DIAG; diag_until = cfg.diagnostico > 0 ? now_ms() + cfg.diagnostico * 1000LL : INT64_MAX;
    if (cfg.diagnostico < 0) screen = SC_MAIN;
    last_touch = now_ms();
    sel = P.cur > 0 ? P.cur : 0;
}

static struct { bool down; int x, y, sx, sy; float moved; int act; bool map; } T;

// ---- lupa: toque ambiguo abre uma lente 3x; o segundo toque escolhe ----
#define LUPA_R 60      // raio da lente na tela
#define LUPA_Z 3       // aumento
static uint16_t lupa_src[(2 * LUPA_R / LUPA_Z + 2) * (2 * LUPA_R / LUPA_Z + 2)];
bool lupa_confirm;     // usado pela barra de posicao: toque pela lupa vale como confirmado

static int rdist2(const reg_t *r, int x, int y)
{
    int dx = x < r->x ? r->x - x : x >= r->x + r->w ? x - (r->x + r->w - 1) : 0;
    int dy = y < r->y ? r->y - y : y >= r->y + r->h ? y - (r->y + r->h - 1) : 0;
    return dx * dx + dy * dy;
}
static int find_region(int x, int y)
{
    for (int i = nR - 1; i >= 0; i--) { reg_t *r = &R[i]; if (x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h) return i; }
    // tolerancia: so gruda em botoes; listas e areas grandes so valem com toque dentro delas
    int best = cfg.toque_tolerancia * cfg.toque_tolerancia + 1, act = -1;
    for (int i = nR - 1; i >= 0; i--) {
        if (R[i].w * R[i].h > 6000 || (R[i].w >= W && R[i].h >= H)) continue;
        int d2 = rdist2(&R[i], x, y); if (d2 < best) { best = d2; act = i; }
    }
    return act;
}
// quantos botoes pequenos diferentes estao a menos de LUPA px do dedo
static bool ambiguous(int x, int y)
{
    int lim = cfg.lupa * cfg.lupa, n = 0;
    int keys[8];
    for (int i = nR - 1; i >= 0 && n < 8; i--) {
        reg_t *r = &R[i];
        if (r->w * r->h > 6000 || (r->w >= W && r->h >= H)) continue;   // listas e areas grandes nao contam
        if (r->fn == h_sbar) continue;                                   // barra de rolagem tambem nao
        if (rdist2(r, x, y) > lim) continue;
        int k = r->key ? r->key : 1000 + i, dup = 0;
        for (int j = 0; j < n; j++) if (keys[j] == k) dup = 1;
        if (!dup) keys[n++] = k;
    }
    return n >= 2;
}
static void lupa_draw(void)
{
    int sr = LUPA_R / LUPA_Z, sz = 2 * sr + 1;
    for (int j = 0; j < sz; j++) for (int i = 0; i < sz; i++) {
        int sx = L.cx - sr + i, sy = L.cy - sr + j;
        lupa_src[j * sz + i] = (sx >= 0 && sx < W && sy >= 0 && sy < H) ? fb[sy * W + sx] : 0;
    }
    uint16_t edge = rgb(0xffe060), shade = 0;
    for (int dy = -LUPA_R - 3; dy <= LUPA_R + 3; dy++) {
        int y = L.ly + dy; if (y < 0 || y >= H) continue;
        for (int dx = -LUPA_R - 3; dx <= LUPA_R + 3; dx++) {
            int x = L.lx + dx; if (x < 0 || x >= W) continue;
            int r2 = dx * dx + dy * dy;
            if (r2 <= LUPA_R * LUPA_R) {
                int i = sr + (dx >= 0 ? dx / LUPA_Z : -((-dx + LUPA_Z - 1) / LUPA_Z));
                int j = sr + (dy >= 0 ? dy / LUPA_Z : -((-dy + LUPA_Z - 1) / LUPA_Z));
                if (i < 0) i = 0; if (j < 0) j = 0; if (i >= sz) i = sz - 1; if (j >= sz) j = sz - 1;
                fb[y * W + x] = lupa_src[j * sz + i];
            } else if (r2 <= (LUPA_R + 2) * (LUPA_R + 2)) fb[y * W + x] = edge;
            else if (r2 <= (LUPA_R + 3) * (LUPA_R + 3)) fb[y * W + x] = shade;
        }
    }
}
static bool lupa_map(int x, int y, int *mx, int *my)
{
    int dx = x - L.lx, dy = y - L.ly;
    if (dx * dx + dy * dy > LUPA_R * LUPA_R) return false;
    *mx = L.cx + (dx >= 0 ? dx / LUPA_Z : -((-dx + LUPA_Z - 1) / LUPA_Z));
    *my = L.cy + (dy >= 0 ? dy / LUPA_Z : -((-dy + LUPA_Z - 1) / LUPA_Z));
    return true;
}

static void dispatch_touch(void)
{
    int x, y;
    bool d = touch_read(&x, &y);
    if (d) last_touch = now_ms();
    if (d && dimmed) { dimmed = false; lcd_backlight(cfg.brilho); T.down = true; T.act = -2; return; }
    if (screen == SC_CAL) { cal_touch(d, x, y); return; }   // calibracao: toques crus, sem botoes
    if (T.act == -2) { if (!d) { T.down = false; T.act = -1; } return; }
    if (L.on && !d && !T.down && now_ms() - L.t > 5000) L.on = false;   // lupa some sozinha
    // gesto que comecou na lupa: o primeiro toque escolhe o controle (coordenada aumentada); depois a
    // lupa ja fechou e o arrasto segue o dedo 1:1 na tela real, ate o fim da barra
    static int map_rx, map_ry, map_mx, map_my;
    if (T.map && d && T.down) { x = map_mx + (x - map_rx); y = map_my + (y - map_ry); }
    if (screen == SC_DIAG && d) { diag_tx = x; diag_ty = y; if (diag_until != INT64_MAX && diag_until - now_ms() < 15000) diag_until = now_ms() + 15000; }
    if (d && !T.down && now_ms() < troca_ate) { T.down = true; T.act = -2; return; }   // toque fantasma apos trocar de tela
    if (d && !T.down) {
        T.down = true; T.moved = 0; T.act = -1; T.map = false;
        if (L.on) {
            int mx, my;
            if (!lupa_map(x, y, &mx, &my)) { L.on = false; T.act = -2; return; }   // tocou fora: fecha a lupa
            L.on = false; T.map = true; map_rx = x; map_ry = y; map_mx = mx; map_my = my; x = mx; y = my; lupa_confirm = true;
        } else if (cfg.lupa > 0 && screen != SC_DIAG && ambiguous(x, y)) {
            L.on = true; L.cx = x; L.cy = y; L.t = now_ms();
            L.lx = clampi(x, LUPA_R + 3, W - LUPA_R - 4); L.ly = clampi(y, LUPA_R + 3, H - LUPA_R - 4);
            T.act = -2; return;
        }
        T.x = T.sx = x; T.y = T.sy = y;
        T.act = find_region(x, y);
        pk = T.act >= 0 ? R[T.act].key : 0;
        if (T.act >= 0) R[T.act].fn(EV_DOWN, R[T.act].arg, x, y);
    } else if (d && T.down) {
        T.x = x; T.y = y;
        float m = hypotf(x - T.sx, y - T.sy); if (m > T.moved) T.moved = m;
        if (T.act >= 0) {
            if (R[T.act].drag) R[T.act].fn(EV_MOVE, R[T.act].arg, x, y);
            else if (T.moved > 8) pk = 0;
        }
    } else if (!d && T.down) {
        T.down = false;
        int dx = T.x - T.sx, dy = T.y - T.sy;
        reg_t *r = T.act >= 0 ? &R[T.act] : NULL;
        if (r) r->fn(EV_UP, r->arg, T.x, T.y);
        if (r && T.moved < 8) r->fn(EV_TAP, r->arg, T.x, T.y);
        else if (!T.map && (!r || !r->drag) && abs(dx) > 40 && abs(dx) > abs(dy) * 1.3f && screen != SC_DIAG) {
            if (screen == SC_MAIN && dx < 0) go(SC_PL);
            else if (screen != SC_MAIN && dx > 0) go(SC_MAIN);
        }
        pk = 0; T.act = -1; T.map = false; lupa_confirm = false;
    }
}

void ui_frame(void)
{
    // as regioes do quadro anterior valem para o toque deste quadro
    dispatch_touch();

    int b = button_poll();
    if (b == 1) { if (dimmed) { dimmed = false; lcd_backlight(cfg.brilho); } else if (cfg.botao_curto_playpause) player_pause_toggle(); else player_next(); last_touch = now_ms(); }
    if (b == 2) { player_stop_wait(); config_flush(); go_sleep(); }
    if (!dimmed && cfg.escurecer > 0 && now_ms() - last_touch > cfg.escurecer * 1000LL) { dimmed = true; lcd_backlight(8); }
    if (screen == SC_DIAG && now_ms() > diag_until) { screen = SC_MAIN; }

    // so redesenha quando precisa: com o dedo na tela 25 quadros/s; parado, menos (sobra CPU para o som e a voz)
    static int64_t prox; static int scr0 = -1;
    int64_t t = now_ms();
    int iv = (t - last_touch < 2000 || T.down || L.on || screen == SC_CAL || screen != scr0) ? 0 :
             dimmed ? 240 : screen == SC_MAIN ? 80 : 120;
    if (t < prox && iv) { config_tick(); voice_tick(); return; }
    prox = t + iv; scr0 = screen;

    nR = 0;
    rect(0, 0, W, H, BLACK);
    switch (screen) {
    case SC_MAIN:
        if (use_wsz) { draw_main_wsz(22, 4); if (bottom_eq) draw_eq_wsz(22, 120); else draw_mini_wsz(22, 120); }
        else { draw_main(22, 4); if (bottom_eq) draw_eq(22, 120); else draw_mini(22, 120); }
        if (clut_menu) draw_clut_menu();
        break;
    case SC_PL: if (use_wsz && WZ.pledit.px) draw_pl_wsz(10, 4); else draw_pl(10, 4); break;
    case SC_SKINS: draw_skins(10, 4); break;
    case SC_RADIO: draw_radio(10, 4); break;
    case SC_DIR: if (dir_skin()) draw_dir_wsz(10, 4); else { skin_t *k = SK; SK = &SKT[0]; draw_dir(10, 4); SK = k; } break;
    case SC_DIAG: draw_diag(); SK = use_wsz ? &SKW : &SKT[skin_idx]; break;
    case SC_CAL: draw_cal(); SK = use_wsz ? &SKW : &SKT[skin_idx]; break;
    }
    if (L.on) lupa_draw();
    lcd_flush();
    config_tick();
    voice_tick();
}
