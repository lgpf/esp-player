#include "esp_attr.h"
// Configuracao, playlist, estado e decodificador MP3 (minimp3) com EQ e visualizacao.
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <math.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include "app.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/idf_additions.h"
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#include "minimp3.h"

static const char *TAG = "player";
config_t cfg;
player_t P = { .cur = -1, .seek_req = -1, .cmd_play = -1 };
track_t *tracks;
int ntracks;

// ======================= texto padrao do CONFIG.TXT =======================
extern const char config_default_start[] asm("_binary_CONFIG_TXT_start");
extern const char config_default_end[] asm("_binary_CONFIG_TXT_end");

#define CFG_PATH "/sd/CONFIG.TXT"
#define EST_PATH "/sd/ESTADO.TXT"

static void cfg_defaults(void)
{
    memset(&cfg, 0, sizeof cfg);
    strcpy(cfg.skin, "PADRAO");
    cfg.inverter_cores = 1; cfg.bgr = 1;
    cfg.brilho = 100; cfg.volume = 72; cfg.eq_ligado = 1;
    cfg.ao_ligar_continuar = 1; strcpy(cfg.pasta, "/MUSICAS");
    cfg.botao_curto_playpause = 1;
    cfg.botao_gnd_io = 14;
    cfg.diagnostico = 8;
    cfg.toque_tolerancia = 12;
    cfg.lupa = 0;
    cfg.master = 85; cfg.voz = 1; cfg.voz_ganho = 48; strcpy(cfg.voz_palavra, "HIESP");
    strcpy(cfg.radio_lista, "/RADIOS/radios.m3u");
    cfg.busca_online = 1;
}

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    return s;
}

static void cfg_set(const char *k, char *v)
{
    int n = atoi(v);
    if (!strcmp(k, "ROTACAO")) cfg.rotacao = !strncasecmp(v, "USB_DIREITA", 11);
    else if (!strcmp(k, "INVERTER_CORES")) cfg.inverter_cores = n;
    else if (!strcmp(k, "BGR")) cfg.bgr = n;
    else if (!strcmp(k, "TOQUE_INV_X")) cfg.toque_inv_x = n;
    else if (!strcmp(k, "TOQUE_INV_Y")) cfg.toque_inv_y = n;
    else if (!strcmp(k, "ESPELHAR_TELA")) cfg.espelhar = n;
    else if (!strcmp(k, "SKIN")) { strncpy(cfg.skin, v, sizeof cfg.skin - 1); }
    else if (!strcmp(k, "VISUAL")) cfg.visual = !strncasecmp(v, "OSC", 3) ? 1 : !strncasecmp(v, "NADA", 4) ? 2 : 0;
    else if (!strcmp(k, "ESCURECER")) cfg.escurecer = n;
    else if (!strcmp(k, "BRILHO")) cfg.brilho = n < 10 ? 10 : n > 100 ? 100 : n;
    else if (!strcmp(k, "VOLUME")) cfg.volume = n < 0 ? 0 : n > 100 ? 100 : n;
    else if (!strcmp(k, "BALANCO")) cfg.balanco = n < -100 ? -100 : n > 100 ? 100 : n;
    else if (!strcmp(k, "EQ_LIGADO")) cfg.eq_ligado = n;
    else if (!strcmp(k, "PREAMP")) cfg.preamp = n < -12 ? -12 : n > 12 ? 12 : n;
    else if (!strcmp(k, "EQ")) {
        char *p = v;
        for (int i = 0; i < 10 && p && *p; i++) {
            int g = atoi(p); cfg.eq[i] = g < -12 ? -12 : g > 12 ? 12 : g;
            p = strchr(p, ','); if (p) p++;
        }
    }
    else if (!strcmp(k, "SHUFFLE")) cfg.shuffle = n;
    else if (!strcmp(k, "REPEAT")) cfg.repeat = n;
    else if (!strcmp(k, "AO_LIGAR")) cfg.ao_ligar_continuar = strncasecmp(v, "TUDO", 4) != 0;
    else if (!strcmp(k, "PASTA_MUSICAS")) { strncpy(cfg.pasta, v, sizeof cfg.pasta - 1); }
    else if (!strcmp(k, "MASTER")) cfg.master = n < 0 ? 0 : n > 100 ? 100 : n;
    else if (!strcmp(k, "VOZ")) cfg.voz = n;
    else if (!strcmp(k, "VOZ_GRAVAR")) cfg.voz_gravar = n < 0 ? 0 : n > 20 ? 20 : n;
    else if (!strcmp(k, "VOZ_GANHO")) cfg.voz_ganho = n < 0 ? 0 : n > 60 ? 60 : n;   // ate 42 no codec, o resto por software
    else if (!strcmp(k, "VOZ_PALAVRA")) { int j = 0; for (; v[j] && j < 15; j++) cfg.voz_palavra[j] = toupper((unsigned char)v[j]); cfg.voz_palavra[j] = 0; }
    else if (!strcmp(k, "NIVELAR_VOLUME")) cfg.nivelar = n || !strncasecmp(v, "SIM", 3);
    else if (!strcmp(k, "SSID")) snprintf(cfg.ssid, sizeof cfg.ssid, "%s", v);
    else if (!strcmp(k, "SENHA")) snprintf(cfg.senha, sizeof cfg.senha, "%s", v);
    else if (!strcmp(k, "LISTA")) snprintf(cfg.radio_lista, sizeof cfg.radio_lista, "%s", v);
    else if (!strcmp(k, "BUSCA_ONLINE")) cfg.busca_online = n;
    else if (!strcmp(k, "LUPA")) cfg.lupa = !strncasecmp(v, "NAO", 3) ? 0 : (n < 0 ? 0 : n > 20 ? 20 : n);
    else if (!strcmp(k, "TOQUE_CAL")) {
        float c[4]; cfg.toque_cal_ok = sscanf(v, "%f,%f,%f,%f", &c[0], &c[1], &c[2], &c[3]) == 4
            && c[0] > 0.7f && c[0] < 1.4f && c[2] > 0.7f && c[2] < 1.4f && fabsf(c[1]) < 80 && fabsf(c[3]) < 80;
        if (cfg.toque_cal_ok) memcpy(cfg.toque_cal, c, sizeof c);
    }
    else if (!strcmp(k, "TOQUE_TOLERANCIA")) cfg.toque_tolerancia = n < 0 ? 0 : n > 40 ? 40 : n;
    else if (!strcmp(k, "DIAGNOSTICO")) cfg.diagnostico = !strncasecmp(v, "NAO", 3) ? -1 : !strncasecmp(v, "SEMPRE", 6) ? 0 : n;
    else if (!strcmp(k, "BOTAO_TERRA")) {
        const char *q = v; if (!strncasecmp(q, "IO", 2)) q += 2;
        int io = atoi(q);
        cfg.botao_gnd_io = (!strncasecmp(v, "GND", 3) || (io != 2 && io != 3 && io != 14)) ? -1 : io;
    }
    else if (!strcmp(k, "BOTAO_TOQUE_CURTO")) cfg.botao_curto_playpause = strncasecmp(v, "PROXIMA", 7) != 0;
}

void config_load(void)
{
    cfg_defaults();
    FILE *f = fopen(CFG_PATH, "r");
    if (!f) {
        ESP_LOGI(TAG, "CONFIG.TXT ausente: gerando um novo");
        f = fopen(CFG_PATH, "w");
        if (f) { fwrite(config_default_start, 1, config_default_end - config_default_start, f); fclose(f); }
        f = fopen(CFG_PATH, "r");
        if (!f) return;
    }
    char line[160];
    while (fgets(line, sizeof line, f)) {
        char *s = trim(line);
        if (!*s || *s == ';' || *s == '[') continue;
        bool raw = !strncmp(s, "SSID", 4) || !strncmp(s, "SENHA", 5);   // nome/senha do WiFi podem ter ';'
        char *c = raw ? NULL : strchr(s, ';'); if (c) *c = 0;
        char *eq = strchr(s, '='); if (!eq) continue;
        *eq = 0;
        cfg_set(trim(s), trim(eq + 1));
    }
    fclose(f);
}

// Grava so os valores que a tela muda, mantendo comentarios e o resto do arquivo.
static int64_t save_at;
void config_save_soon(void) { save_at = now_ms() + 2000; }

static void config_save(void)
{
    static const char *vis[] = {"ESPECTRO", "OSCILOSCOPIO", "NADA"};
    char eqs[64]; int o = 0;
    for (int i = 0; i < 10; i++) o += sprintf(eqs + o, i ? ",%d" : "%d", cfg.eq[i]);
    struct { const char *k; char v[64]; } kv[] = {
        {"SKIN"}, {"VISUAL"}, {"VOLUME"}, {"BALANCO"}, {"EQ_LIGADO"}, {"PREAMP"}, {"EQ"}, {"SHUFFLE"}, {"REPEAT"}, {"MASTER"},
        {"TOQUE_CAL"},
    };
    strcpy(kv[0].v, cfg.skin); strcpy(kv[1].v, vis[cfg.visual % 3]);
    sprintf(kv[2].v, "%d", cfg.volume); sprintf(kv[3].v, "%d", cfg.balanco);
    sprintf(kv[4].v, "%d", cfg.eq_ligado); sprintf(kv[5].v, "%d", cfg.preamp);
    strcpy(kv[6].v, eqs); sprintf(kv[7].v, "%d", cfg.shuffle); sprintf(kv[8].v, "%d", cfg.repeat); sprintf(kv[9].v, "%d", cfg.master);
    int nk = sizeof kv / sizeof kv[0];
    if (cfg.toque_cal_ok) snprintf(kv[10].v, sizeof kv[10].v, "%.4f,%.1f,%.4f,%.1f", cfg.toque_cal[0], cfg.toque_cal[1], cfg.toque_cal[2], cfg.toque_cal[3]);
    else nk--;                                                // sem calibracao: nao escreve a linha
    bool done[16] = {0};

    FILE *in = fopen(CFG_PATH, "r");
    FILE *out = fopen("/sd/CONFIG.TMP", "w");
    if (!out) { if (in) fclose(in); return; }
    char line[200];
    while (in && fgets(line, sizeof line, in)) {
        char *s = line; while (*s == ' ') s++;
        bool repl = false;
        for (int i = 0; i < nk && *s != ';' && *s != '['; i++) {
            int l = strlen(kv[i].k);
            if (!strncmp(s, kv[i].k, l) && (s[l] == '=' || s[l] == ' ')) {
                char *c = strchr(s, ';');
                fprintf(out, "%s=%s%s%s\n", kv[i].k, kv[i].v, c ? " " : "", c ? trim(c) : "");
                done[i] = repl = true; break;
            }
        }
        if (!repl) fputs(line, out);
    }
    for (int i = 0; i < nk; i++) if (!done[i]) fprintf(out, "%s=%s\n", kv[i].k, kv[i].v);
    if (in) fclose(in);
    fclose(out);
    unlink(CFG_PATH);
    rename("/sd/CONFIG.TMP", CFG_PATH);
}

// ======================= estado (musica e posicao) =======================
static int64_t state_saved_at;
static void state_save(void)
{
    int c = P.cur;
    if (c < 0 || c >= ntracks) return;
    FILE *f = fopen(EST_PATH, "w");
    if (!f) return;
    fprintf(f, "; Gerado pelo player: ultima musica e posicao (segundos)\nFAIXA=%s\nPOSICAO=%d\n", tracks[c].path + 3, (int)P.pos);
    fclose(f);
    state_saved_at = now_ms();
}

void config_save_now(void) { save_at = 0; config_save(); }
void config_flush(void) { if (save_at) { save_at = 0; config_save(); } }

void config_tick(void)
{
    if (save_at && now_ms() > save_at) { save_at = 0; config_save(); }
    if (P.state == ST_PLAY && now_ms() - state_saved_at > 15000) state_save();
}

// le ESTADO.TXT e devolve o indice e a posicao (ou -1)
int state_restore(int *pos)
{
    FILE *f = fopen(EST_PATH, "r");
    if (!f) return -1;
    char line[PATHLEN + 16], path[PATHLEN] = ""; int p = 0;
    while (fgets(line, sizeof line, f)) {
        char *s = trim(line);
        if (!strncmp(s, "FAIXA=", 6)) snprintf(path, sizeof path, "/sd%s", s + 6);
        else if (!strncmp(s, "POSICAO=", 8)) p = atoi(s + 8);
    }
    fclose(f);
    for (int i = 0; i < ntracks; i++) if (!strcmp(tracks[i].path, path)) { *pos = p; return i; }
    return -1;
}

// ======================= playlist =======================
static char *arena; static size_t arena_used, arena_size;
static SemaphoreHandle_t arena_lock;
static volatile bool scanning;
static volatile int scan_gen;
static char *adup_unlocked(const char *s);
static char *adup(const char *s)
{
    if (!arena_lock) arena_lock = xSemaphoreCreateMutex();
    xSemaphoreTake(arena_lock, portMAX_DELAY);
    char *r = adup_unlocked(s);
    xSemaphoreGive(arena_lock);
    return r;
}
// nomes em blocos de 128 KB na PSRAM, criados so quando precisa (os ponteiros nunca mudam)
#define ABLK (128 * 1024)
#define AMAX 48
static char *ablk[AMAX]; static int acur;
static char *adup_unlocked(const char *s)
{
    size_t n = strlen(s) + 1;
    if (n > ABLK) return NULL;
    if (!arena || arena_used + n > arena_size) {
        if (arena) acur++;
        if (acur >= AMAX) { acur = AMAX - 1; return NULL; }
        if (!ablk[acur]) ablk[acur] = heap_caps_malloc(ABLK, MALLOC_CAP_SPIRAM);
        if (!ablk[acur]) return NULL;
        arena = ablk[acur]; arena_size = ABLK; arena_used = 0;
    }
    char *d = arena + arena_used; memcpy(d, s, n); arena_used += n;
    return d;
}

void playlist_clear(void)
{
    if (!arena_lock) arena_lock = xSemaphoreCreateMutex();
    xSemaphoreTake(arena_lock, portMAX_DELAY);
    ntracks = 0; arena_used = 0; acur = 0; arena = ablk[0]; arena_size = arena ? ABLK : 0;
    xSemaphoreGive(arena_lock);
}

static int cmpname(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }

static bool is_mp3(const char *n)
{
    size_t l = strlen(n);
    return l > 4 && !strcasecmp(n + l - 4, ".mp3") && n[0] != '.';
}

// nome legivel: tira a extensao e troca _ por espaco
static void nice_name(const char *fn, char *out, int max)
{
    snprintf(out, max, "%s", fn);
    char *d = strrchr(out, '.'); if (d) *d = 0;
    for (char *p = out; *p; p++) if (*p == '_') *p = ' ';
}

int list_dir(const char *dir, char ***names_out, bool **isdir_out); // usado pela tela de pastas

int list_dir(const char *dir, char ***names_out, bool **isdir_out)
{
    DIR *d = opendir(dir);
    if (!d) return -1;
    int cap = 64, n = 0;
    char **names = malloc(cap * sizeof(char *));
    bool *isd = malloc(cap);
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        bool dd = e->d_type == DT_DIR;
        if (!dd && !is_mp3(e->d_name)) continue;
        if (!strcasecmp(e->d_name, "System Volume Information")) continue;
        if (n == cap) { cap *= 2; names = realloc(names, cap * sizeof(char *)); isd = realloc(isd, cap); }
        size_t l = strlen(e->d_name) + 2;
        names[n] = malloc(l);
        names[n][0] = dd ? 0 : 1;                // pastas primeiro na ordenacao
        strcpy(names[n] + 1, e->d_name);
        n++;
    }
    closedir(d);
    // ordena: pastas primeiro, depois arquivos, cada grupo em ordem alfabetica
    for (int i = 0; i < n; i++) names[i][0] += 'A';
    qsort(names, n, sizeof(char *), cmpname);
    for (int i = 0; i < n; i++) { isd[i] = names[i][0] == 'A'; memmove(names[i], names[i] + 1, strlen(names[i])); }
    *names_out = names; *isdir_out = isd;
    return n;
}

void list_free(char **names, bool *isd, int n)
{
    for (int i = 0; i < n; i++) free(names[i]);
    free(names); free(isd);
}

static void scan_rec(const char *dir, int depth)
{
    char **names; bool *isd;
    int n = list_dir(dir, &names, &isd);
    if (n < 0) return;
    char *path = malloc(PATHLEN), title[96];
    for (int i = 0; i < n && ntracks < MAXTRACKS; i++) {
        if (snprintf(path, PATHLEN, "%s/%s", dir, names[i]) >= PATHLEN) continue;   // caminho longo demais
        if (isd[i]) { if (depth < 6) scan_rec(path, depth + 1); continue; }
        nice_name(names[i], title, sizeof title);
        char *pp = adup(path), *tt = adup(title);
        if (!pp || !tt) break;
        tracks[ntracks++] = (track_t){ pp, tt, 0, false };
    }
    free(path);
    list_free(names, isd, n);
}

char playlist_root[PATHLEN];          // pasta que gerou a lista atual
void playlist_scan(const char *dir)
{
    snprintf(playlist_root, sizeof playlist_root, "%s", dir);
    if (!tracks) tracks = heap_caps_calloc(MAXTRACKS, sizeof(track_t), MALLOC_CAP_SPIRAM);
    scanning = true;
    playlist_clear();
    struct stat st;
    if (stat(dir, &st) == 0 && S_ISREG(st.st_mode)) {   // um arquivo so
        char t[96]; const char *b = strrchr(dir, '/');
        nice_name(b ? b + 1 : dir, t, sizeof t);
        tracks[0] = (track_t){ adup(dir), adup(t), 0, false }; ntracks = 1;
        scan_gen++; scanning = false;
        return;
    }
    scan_rec(dir, 0);
    scan_gen++; scanning = false;
    ESP_LOGI(TAG, "%d faixas em %s", ntracks, dir);
}

// ======================= mensagens =======================
void msg(const char *s, float sec)
{
    snprintf(P.msg, sizeof P.msg, "%s", s);
    P.msg_until = now_ms() + (int64_t)(sec * 1000);
}

// ======================= comandos =======================
static volatile bool want_stop, decoder_idle = true;

void player_play(int idx)
{
    if (!ntracks) { msg("NENHUMA MUSICA NO CARTAO", 3); return; }
    if (idx < 0) {                                      // botao play
        if (P.state == ST_PAUSE) { P.state = ST_PLAY; return; }
        if (P.state == ST_PLAY) { P.seek_req = 0; return; }
        idx = P.cur < 0 ? 0 : P.cur;
    }
    if (idx >= ntracks) idx = 0;
    P.cmd_play = idx;
}

void player_pause_toggle(void)
{
    if (P.state == ST_PLAY) { P.state = ST_PAUSE; state_save(); }
    else if (P.state == ST_PAUSE) P.state = ST_PLAY;
    else player_play(-1);
}

void player_stop(void)
{
    if (P.state != ST_STOP) state_save();
    want_stop = true;
    P.cmd_play = -1;
}

// espera o decodificador largar o arquivo (para trocar a playlist)
void player_stop_wait(void)
{
    player_stop();
    for (int i = 0; i < 100 && !decoder_idle; i++) vTaskDelay(pdMS_TO_TICKS(10));
}

static int pick(int dir)
{
    if (!ntracks) return -1;
    if (cfg.shuffle && ntracks > 1) {
        int r; do r = esp_random() % ntracks; while (r == P.cur);
        return r;
    }
    int i = P.cur + dir;
    if (i >= ntracks) return cfg.repeat ? 0 : -1;
    if (i < 0) return cfg.repeat ? ntracks - 1 : 0;
    return i;
}

void player_next(void)
{
    int i = pick(1);
    if (i < 0) { player_stop(); msg("FIM DA PLAYLIST", 2.5); return; }
    P.cmd_play = i;
}

void player_prev(void)
{
    if (P.state == ST_PLAY && P.pos > 3) { P.seek_req = 0; return; }
    int i = pick(-1);
    if (i >= 0) P.cmd_play = i;
}

void player_seek(int sec) { if (P.state != ST_STOP) P.seek_req = sec < 0 ? 0 : sec; }

// ======================= EQ (biquads de pico) =======================
static const float FREQS[10] = {70, 180, 320, 600, 1000, 3000, 6000, 12000, 14000, 16000};
typedef struct { float b0, b1, b2, a1, a2; bool on; } bq_t;
static bq_t bq[10];
static float zs[10][2][2];      // estado por banda e canal
static float pre_gain = 1;

static void eq_compute(int rate)
{
    for (int i = 0; i < 10; i++) {
        float g = cfg.eq_ligado ? cfg.eq[i] : 0;
        bq[i].on = g != 0 && FREQS[i] < rate * 0.45f;
        if (!bq[i].on) continue;
        float A = powf(10, g / 40), w0 = 2 * M_PI * FREQS[i] / rate, al = sinf(w0) / (2 * 1.4f), c = cosf(w0);
        float a0 = 1 + al / A;
        bq[i].b0 = (1 + al * A) / a0; bq[i].b1 = -2 * c / a0; bq[i].b2 = (1 - al * A) / a0;
        bq[i].a1 = -2 * c / a0; bq[i].a2 = (1 - al / A) / a0;
    }
    pre_gain = cfg.eq_ligado ? powf(10, cfg.preamp / 20.0f) : 1;
}

static inline float eq_run(float x, int ch)
{
    for (int i = 0; i < 10; i++) {
        if (!bq[i].on) continue;
        float *z = zs[i][ch];
        float y = bq[i].b0 * x + z[0];
        z[0] = bq[i].b1 * x - bq[i].a1 * y + z[1];
        z[1] = bq[i].b2 * x - bq[i].a2 * y;
        x = y;
    }
    return x;
}

// ======================= FFT e visualizacao =======================
#define NF 256
static float vis_buf[NF]; static int vis_n;
static float fre[NF], fim[NF], win_tab[NF];
static float barsf[18];

static void fft(float *re, float *im, int n)
{
    for (int i = 1, j = 0; i < n; i++) {
        int b = n >> 1;
        for (; j & b; b >>= 1) j ^= b;
        j ^= b;
        if (i < j) { float t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (int len = 2; len <= n; len <<= 1) {
        float a = -2 * M_PI / len, wr = cosf(a), wi = sinf(a);
        for (int i = 0; i < n; i += len) {
            float cr = 1, ci = 0;
            for (int k = 0; k < len / 2; k++) {
                int p = i + k, q = p + len / 2;
                float tr = re[q] * cr - im[q] * ci, ti = re[q] * ci + im[q] * cr;
                re[q] = re[p] - tr; im[q] = im[p] - ti; re[p] += tr; im[p] += ti;
                float nr = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = nr;
            }
        }
    }
}

static void vis_update(int rate)
{
    static float lin[NF];
    for (int i = 0, k = vis_n; i < NF; i++, k = (k + 1) & (NF - 1)) lin[i] = vis_buf[k];
    for (int i = 0; i < NF; i++) { fre[i] = lin[i] * win_tab[i]; fim[i] = 0; }
    fft(fre, fim, NF);
    for (int b = 0; b < 18; b++) {
        float f0 = 60 * powf(16000.0f / 60, b / 18.0f), f1 = 60 * powf(16000.0f / 60, (b + 1) / 18.0f);
        int i0 = f0 * NF / rate, i1 = f1 * NF / rate;
        if (i1 <= i0) i1 = i0 + 1;
        float m = 0;
        for (int i = i0; i < i1 && i < NF / 2; i++) { float v = fre[i] * fre[i] + fim[i] * fim[i]; if (v > m) m = v; }
        float db = 10 * log10f(m + 1e-9f);         // amplitude normalizada: pico ~ +42 dB
        float v = (db + 4) / 36 * 16;
        if (v < 0) v = 0; if (v > 16) v = 16;
        barsf[b] = v > barsf[b] ? v : barsf[b] * 0.85f;
        P.bars[b] = (uint8_t)(barsf[b] + 0.5f);
    }
    for (int i = 0; i < 72; i++) {
        float v = lin[NF - 216 + i * 3] * 8;
        P.osc[i] = v > 7 ? 7 : v < -8 ? -8 : (int8_t)v;
    }
}

void vis_clear(void) { memset(barsf, 0, sizeof barsf); memset((void *)P.bars, 0, 18); memset((void *)P.osc, 0, 72); }

// ======================= decodificador =======================
#define INBUF 16384
static uint8_t *inb;

// ---- leitura antecipada: uma tarefa le o cartao para um anel de 256 KB na PSRAM (uns 8 s de musica).
// Assim, se o cartao demorar (gravando o CONFIG, lendo etiquetas, trocando skin), o MP3 segue tocando.
#define RB (256 * 1024)
#define RCHUNK (16 * 1024)
static uint8_t *rbuf;
static volatile uint32_t r_head, r_tail;     // contadores corridos: head = escrito, tail = consumido
static FILE *r_file; static volatile bool r_eof;
static SemaphoreHandle_t r_mtx;
static void reader_task(void *arg)
{
    for (;;) {
        bool fez = false;
        xSemaphoreTake(r_mtx, portMAX_DELAY);
        uint32_t livre = RB - (r_head - r_tail);
        if (r_file && !r_eof && livre >= RCHUNK) {
            uint32_t pos = r_head % RB, n = RCHUNK;
            if (pos + n > RB) n = RB - pos;
            int r = fread(rbuf + pos, 1, n, r_file);
            if (r > 0) { __sync_synchronize(); r_head += r; } else r_eof = true;
            fez = true;
        }
        xSemaphoreGive(r_mtx);
        if (!fez) vTaskDelay(pdMS_TO_TICKS(10));
    }
}
static void rd_set(FILE *f, long off)        // troca de arquivo ou busca: esvazia o anel
{
    xSemaphoreTake(r_mtx, portMAX_DELAY);
    r_file = f; r_eof = false; r_head = r_tail = 0;
    if (f && off >= 0) fseek(f, off, SEEK_SET);
    xSemaphoreGive(r_mtx);
}
static int rd_get(uint8_t *d, int n)          // -1 = fim do arquivo; 0 = ainda chegando
{
    uint32_t h = r_head, t = r_tail, av = h - t;
    if (!av) return r_eof && r_head == r_tail ? -1 : 0;
    __sync_synchronize();
    if (n > (int)av) n = av;
    uint32_t pos = t % RB, a = n; if (pos + a > RB) a = RB - pos;
    memcpy(d, rbuf + pos, a); if ((uint32_t)n > a) memcpy(d + a, rbuf, n - a);
    r_tail = t + n;
    return n;
}
static void fecha(FILE **f) { if (*f) { if (rbuf) rd_set(NULL, -1); fclose(*f); *f = NULL; } }
static int16_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
static int16_t outb[1152 * 2];

static void id3_text(FILE *f, int len, char *out, int max)
{
    uint8_t enc; char tmp[128];
    if (len < 2) return;
    fread(&enc, 1, 1, f); len--;
    int n = len < (int)sizeof tmp ? len : (int)sizeof tmp - 1;
    fread(tmp, 1, n, f); if (len > n) fseek(f, len - n, SEEK_CUR);
    int o = 0;
    if (enc == 1 || enc == 2) {                      // UTF-16: pega a parte baixa (latin-1)
        int i = 0, be = enc == 2;
        if (n >= 2 && (uint8_t)tmp[0] == 0xFE) { be = 1; i = 2; } else if (n >= 2 && (uint8_t)tmp[0] == 0xFF) { be = 0; i = 2; }
        for (; i + 1 < n && o < max - 3; i += 2) {
            unsigned c = be ? ((uint8_t)tmp[i] << 8 | (uint8_t)tmp[i + 1]) : ((uint8_t)tmp[i + 1] << 8 | (uint8_t)tmp[i]);
            if (!c) break;
            if (c < 0x80) out[o++] = c; else if (c < 0x800) { out[o++] = 0xC0 | c >> 6; out[o++] = 0x80 | (c & 63); } else out[o++] = '?';
        }
    } else if (enc == 3) {
        for (int i = 0; i < n && tmp[i] && o < max - 1; i++) out[o++] = tmp[i];
    } else {                                          // latin-1 -> utf-8
        for (int i = 0; i < n && tmp[i] && o < max - 2; i++) {
            uint8_t c = tmp[i];
            if (c < 0x80) out[o++] = c; else { out[o++] = 0xC0 | c >> 6; out[o++] = 0x80 | (c & 63); }
        }
    }
    out[o] = 0;
}

// ID3v1 (ultimos 128 bytes): latin-1, campos de 30 letras; '_' vira espaco
static void v1_field(const uint8_t *b, int n, char *out, int max)
{
    int o = 0;
    for (int i = 0; i < n && b[i] && o < max - 3; i++) {
        uint8_t c = b[i] == '_' ? ' ' : b[i];
        if (c < 0x80) out[o++] = c; else { out[o++] = 0xC0 | c >> 6; out[o++] = 0x80 | (c & 63); }
    }
    while (o > 0 && out[o - 1] == ' ') o--;
    out[o] = 0;
}

// le titulo/artista (ID3v2.2/2.3/2.4 e, se faltar, ID3v1); devolve o inicio do audio
static long id3_skip(FILE *f, char *title, int tmax)
{
    uint8_t h[10];
    char tit[96] = "", art[96] = "";
    long end = 0;
    fseek(f, 0, SEEK_SET);
    if (fread(h, 1, 10, f) == 10 && !memcmp(h, "ID3", 3)) {
        long size = (h[6] & 127) << 21 | (h[7] & 127) << 14 | (h[8] & 127) << 7 | (h[9] & 127);
        end = 10 + size + ((h[5] & 0x10) ? 10 : 0);
        int ver = h[3];
        if (!(h[5] & 0x40) || ver == 2) {
            long p = 10;
            int hl = ver == 2 ? 6 : 10;
            while (p + hl < 10 + size) {
                uint8_t fh[10];
                if (fread(fh, 1, hl, f) != (size_t)hl || !fh[0]) break;
                long fl;
                if (ver == 2) fl = fh[3] << 16 | fh[4] << 8 | fh[5];
                else if (ver == 4) fl = (fh[4] & 127) << 21 | (fh[5] & 127) << 14 | (fh[6] & 127) << 7 | (fh[7] & 127);
                else fl = fh[4] << 24 | fh[5] << 16 | fh[6] << 8 | fh[7];
                if (fl <= 0 || fl > size) break;
                bool t = ver == 2 ? !memcmp(fh, "TT2", 3) : !memcmp(fh, "TIT2", 4);
                bool a = ver == 2 ? !memcmp(fh, "TP1", 3) : !memcmp(fh, "TPE1", 4);
                if (t) id3_text(f, fl, tit, sizeof tit);
                else if (a) id3_text(f, fl, art, sizeof art);
                else fseek(f, fl, SEEK_CUR);
                p += hl + fl;
                if (tit[0] && art[0]) break;
            }
        }
    }
    if (!tit[0]) {
        uint8_t t[128];
        if (fseek(f, -128, SEEK_END) == 0 && fread(t, 1, 128, f) == 128 && !memcmp(t, "TAG", 3)) {
            v1_field(t + 3, 30, tit, sizeof tit);
            v1_field(t + 33, 30, art, sizeof art);
        }
    }
    if (tit[0]) snprintf(title, tmax, "%s%s%s", art, art[0] ? " - " : "", tit);
    fseek(f, end, SEEK_SET);
    return end;
}

// le as tags de toda a playlist em segundo plano (a lista vai ganhando os nomes certos)
static void tag_task(void *arg)
{
    int gen = -1, i = 0;
    char t[120];
    for (;;) {
        if (gen != scan_gen) { gen = scan_gen; i = 0; }
        if (scanning || i >= ntracks) { vTaskDelay(pdMS_TO_TICKS(500)); continue; }
        if (!tracks[i].tagged) {
            const char *path = tracks[i].path;
            FILE *f = fopen(path, "rb");
            if (f) {
                t[0] = 0;
                id3_skip(f, t, sizeof t);
                fclose(f);
                if (!scanning && gen == scan_gen && i < ntracks && tracks[i].path == path) {
                    if (t[0]) { char *n = adup(t); if (n) tracks[i].title = n; }
                    tracks[i].tagged = true;
                }
            }
            vTaskDelay(pdMS_TO_TICKS(P.state == ST_PLAY ? 40 : 1));   // tocando: le as etiquetas sem pressa
        }
        i++;
    }
}

// ======================= saida comum (MP3 e radio) =======================
// EQ -> nivelador -> visual -> volume/balanco -> limitador -> I2S
static int out_rate, out_ch;
static float lv_loud = 0.01f, lv_gain = 1.0f;
static int64_t lv_fast_until;
void level_reset(void) { lv_fast_until = now_ms() + 1500; }

volatile float duck_target = 1.0f;   // a voz abaixa a musica enquanto escuta o comando
volatile bool muted;                   // "mute" por voz
static float duck = 1.0f;
void player_output(const int16_t *pcm, int ns, int ch, int rate)
{
    duck += (duck_target - duck) * 0.25f;
    static int vol_q = -1; static float gl = 1, gr = 1;
    if (rate != out_rate || ch != out_ch || P.eq_dirty) {
        if (rate != out_rate) audio_set_format(rate, 2);
        out_rate = rate; out_ch = ch;
        eq_compute(rate); P.eq_dirty = false;
        memset(zs, 0, sizeof zs);
    }
    int q = cfg.volume * 1000 + cfg.balanco;
    if (q != vol_q) {
        vol_q = q;
        float v = cfg.volume / 100.0f; v = v * v;
        gl = v * (cfg.balanco > 0 ? 1 - cfg.balanco / 100.0f : 1);
        gr = v * (cfg.balanco < 0 ? 1 + cfg.balanco / 100.0f : 1);
    }
    float g = pre_gain, ms = 0;
    EXT_RAM_BSS_ATTR static float buf[1152 * 2 * 2];   // na PSRAM: a RAM interna e pouca
    if (ns > 2304) ns = 2304;
    for (int i = 0; i < ns; i++) {
        float l = pcm[i * ch] / 32768.0f, r = ch == 2 ? pcm[i * 2 + 1] / 32768.0f : l;
        l = eq_run(l * g, 0); r = eq_run(r * g, 1);
        buf[i * 2] = l; buf[i * 2 + 1] = r;
        ms += (l * l + r * r) * 0.5f;
    }
    float ag = 1.0f;
    if (cfg.nivelar) {
        ms /= ns;
        float dt = (float)ns / rate;
        bool fast = now_ms() < lv_fast_until;
        if (ms > 1e-5f) {                                  // ignora silencio (abaixo de -50 dBFS)
            float a = dt / (fast ? 0.5f : 3.0f); if (a > 1) a = 1;
            lv_loud += (ms - lv_loud) * a;
        }
        float tgt = sqrtf(0.016f / (lv_loud + 1e-9f));    // alvo ~ -18 dBFS RMS
        if (tgt < 0.5f) tgt = 0.5f; if (tgt > 4.0f) tgt = 4.0f;   // -6 a +12 dB
        float a = dt / (tgt < lv_gain ? 0.3f : (fast ? 0.4f : 1.5f)); if (a > 1) a = 1;
        lv_gain += (tgt - lv_gain) * a;
        ag = lv_gain;
    }
    P.nivel_db = 20 * log10f(ag);
    for (int i = 0; i < ns; i++) {
        float l = buf[i * 2] * ag, r = buf[i * 2 + 1] * ag;
        vis_buf[vis_n] = (l + r) * 0.5f; if (++vis_n == NF) vis_n = 0;
        float dm = muted ? 0 : duck;
        l *= gl * dm; r *= gr * dm;
        if (cfg.nivelar) {                                 // limitador suave
            float al = fabsf(l), ar = fabsf(r);
            if (al > 0.9f) l = copysignf(0.9f + 0.1f * tanhf((al - 0.9f) * 10), l);
            if (ar > 0.9f) r = copysignf(0.9f + 0.1f * tanhf((ar - 0.9f) * 10), r);
        }
        float ol = l * 32767, orr = r * 32767;
        outb[i * 2] = ol > 32767 ? 32767 : ol < -32768 ? -32768 : (int16_t)ol;
        outb[i * 2 + 1] = orr > 32767 ? 32767 : orr < -32768 ? -32768 : (int16_t)orr;
    }
    vis_update(rate);
    audio_write(outb, ns);
}

extern volatile bool radio_active;
bool radio_step(void);
void radio_idle(void);

static void decoder_task(void *arg)
{
    static mp3dec_t dec;
    inb = heap_caps_malloc(INBUF, MALLOC_CAP_INTERNAL);
    for (int i = 0; i < NF; i++) win_tab[i] = 0.5f - 0.5f * cosf(2 * M_PI * i / (NF - 1));
    FILE *f = NULL;
    int fill = 0, rate = 44100, ch = 2;
    long audio_start = 0, fsize = 0;
    float bytes_per_sec = 16000;
    uint64_t samples = 0;
    for (;;) {
        if (radio_active) {                          // radio: o arquivo fica fechado, o radio usa a saida
            fecha(&f);
            decoder_idle = true;
            if (!radio_step()) vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        if (want_stop) {
            want_stop = false;
            fecha(&f);
            P.state = ST_STOP; P.pos = 0; vis_clear();
        }
        int req = P.cmd_play;
        if (req >= 0) {
            P.cmd_play = -1;
            fecha(&f);
            decoder_idle = false;
            P.cur = req; P.loading = true;
            f = fopen(tracks[req].path, "rb");
            if (!f) { msg("NAO FOI POSSIVEL ABRIR O ARQUIVO", 3); P.state = ST_STOP; P.loading = false; decoder_idle = true; continue; }
            setvbuf(f, NULL, _IOFBF, 8192);
            fseek(f, 0, SEEK_END); fsize = ftell(f); fseek(f, 0, SEEK_SET);
            char t[120] = "";
            audio_start = id3_skip(f, t, sizeof t);
            if (t[0] && !tracks[req].tagged) { char *n = adup(t); if (n) tracks[req].title = n; }
            tracks[req].tagged = true;
            if (rbuf) rd_set(f, audio_start);
            audio_troca();                              // pausa da troca de faixa nao conta como engasgo
            mp3dec_init(&dec);
            fill = 0; samples = 0; P.pos = 0; P.kbps = 0;
            memset(zs, 0, sizeof zs);
            P.state = ST_PLAY; P.eq_dirty = true;
            level_reset();
            int sk = P.seek_req; P.seek_req = sk > 0 ? sk : -1;   // posicao pedida ao retomar
            if (sk == 0) P.seek_req = -1;
            bytes_per_sec = 0;
            P.loading = false;
            state_saved_at = now_ms();
        }
        if (!f || P.state != ST_PLAY) {
            decoder_idle = f == NULL;
            vTaskDelay(pdMS_TO_TICKS(15));
            if (P.state == ST_PAUSE) vis_clear();
            continue;
        }
        decoder_idle = false;
        // busca (seek)
        if (P.seek_req >= 0 && bytes_per_sec > 0) {
            int s = P.seek_req; P.seek_req = -1;
            long off = audio_start + (long)(s * bytes_per_sec);
            if (off > fsize - 1024) off = fsize - 1024;
            if (off < audio_start) off = audio_start;
            if (rbuf) rd_set(f, off); else fseek(f, off, SEEK_SET);
            fill = 0; audio_troca();
            mp3dec_init(&dec);
            samples = (uint64_t)s * rate; P.pos = s;
        }
        // enche o buffer
        if (fill < INBUF / 2) {
            if (rbuf) {
                int r = rd_get(inb + fill, INBUF - fill);
                if (r > 0) fill += r;
                else if (r == 0 && fill < 4096) { vTaskDelay(pdMS_TO_TICKS(5)); continue; }   // esperando o cartao
            } else {
                int r = fread(inb + fill, 1, INBUF - fill, f);
                if (r > 0) fill += r;
            }
        }
        if (fill == 0) {                               // fim da faixa
            fecha(&f);
            int i = pick(1);
            if (i < 0) { P.state = ST_STOP; P.pos = 0; msg("FIM DA PLAYLIST", 2.5); vis_clear(); decoder_idle = true; }
            else P.cmd_play = i;
            continue;
        }
        mp3dec_frame_info_t info;
        int ns = mp3dec_decode_frame(&dec, inb, fill, pcm, &info);
        if (info.frame_bytes == 0) { fill = 0; continue; }
        if (bytes_per_sec == 0 && ns) {
            // primeira frame: o cabecalho Xing/Info da a duracao certa em VBR
            const uint8_t *fr = inb + info.frame_offset;
            int lim = info.frame_bytes - info.frame_offset - 16;
            float dur = 0;
            for (int o = 4; o < 40 && o < lim; o++) {
                if (!memcmp(fr + o, "Xing", 4) || !memcmp(fr + o, "Info", 4)) {
                    uint32_t fl = fr[o + 4] << 24 | fr[o + 5] << 16 | fr[o + 6] << 8 | fr[o + 7];
                    if (fl & 1) {
                        uint32_t nfr = fr[o + 8] << 24 | fr[o + 9] << 16 | fr[o + 10] << 8 | fr[o + 11];
                        dur = (float)nfr * ns / info.hz;
                    }
                    break;
                }
            }
            if (dur > 1) bytes_per_sec = (fsize - audio_start) / dur;
            else if (info.bitrate_kbps) { bytes_per_sec = info.bitrate_kbps * 125.0f; dur = (fsize - audio_start) / bytes_per_sec; }
            else bytes_per_sec = 16000;
            tracks[P.cur].dur = (int)dur;
        }
        memmove(inb, inb + info.frame_bytes, fill - info.frame_bytes);
        fill -= info.frame_bytes;
        if (!ns) continue;
        if (P.seek_req >= 0 && bytes_per_sec > 0) continue;
        rate = info.hz; ch = info.channels;
        P.khz = rate / 1000; P.channels = ch;
        if (info.bitrate_kbps) P.kbps = info.bitrate_kbps;
        player_output(pcm, ns, ch, rate);
        samples += ns;
        P.pos = (float)samples / rate;
    }
}

void player_start(void)
{
    rbuf = heap_caps_malloc(RB, MALLOC_CAP_SPIRAM);
    r_mtx = xSemaphoreCreateMutex();
    if (rbuf && xTaskCreatePinnedToCore(reader_task, "leitor", 4 * 1024, NULL, 9, NULL, 1) != pdPASS &&
        xTaskCreatePinnedToCoreWithCaps(reader_task, "leitor", 4 * 1024, NULL, 9, NULL, 1, MALLOC_CAP_SPIRAM) != pdPASS) {
        heap_caps_free(rbuf); rbuf = NULL;           // sem a tarefa: le direto, como antes
    }
    ESP_LOGI("player", "leitura antecipada: %s", rbuf ? "256 KB na PSRAM" : "DESLIGADA (sem memoria)");
    xTaskCreatePinnedToCore(decoder_task, "mp3", 24 * 1024, NULL, 10, NULL, 1);
    xTaskCreatePinnedToCore(tag_task, "tags", 6 * 1024, NULL, 2, NULL, 0);
}
