#include "esp_attr.h"
// Radio pela internet: WiFi, lista radios.m3u, radio-browser.info, stream HTTP/HTTPS com ICY,
// buffer em PSRAM e decodificacao MP3 (minimp3) ou AAC (helix). A saida e a mesma das MP3.
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <strings.h>
#include "esp_log.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "nvs_flash.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "cJSON.h"
#include "freertos/task.h"
#include "minimp3.h"
#include "aacdec.h"
#include "app.h"          // por ultimo: define W e H

#define MAXST 128
station_t *stations;
int nstations;
static int nfav;                 // estacoes vindas do radios.m3u (as primeiras da lista)
radio_t RS = { .cur = -1 };
volatile bool radio_active;

// ======================= buffer circular (rede -> decodificador) =======================
#define RB_SIZE (256 * 1024)
static uint8_t *rb;
static volatile uint32_t rb_w, rb_r;           // contadores absolutos (um produtor, um consumidor)
static uint32_t rb_used(void) { return rb_w - rb_r; }
static void rb_clear(void) { rb_r = rb_w; }
static int rb_put(const uint8_t *d, int n)
{
    int k = RB_SIZE - rb_used(); if (n > k) n = k;
    for (int i = 0; i < n; i++) rb[(rb_w + i) % RB_SIZE] = d[i];
    rb_w += n;
    return n;
}
static int rb_get(uint8_t *d, int n)
{
    int k = rb_used(); if (n > k) n = k;
    for (int i = 0; i < n; i++) d[i] = rb[(rb_r + i) % RB_SIZE];
    rb_r += n;
    return n;
}

// ======================= lista radios.m3u =======================
static char m3u_path[110];

static void parse_extinf(const char *l, station_t *s)
{
    memset(s, 0, sizeof *s);
    const char *g = strstr(l, "group-title=\"");
    if (g) { g += 13; int i = 0; while (*g && *g != '"' && i < 31) s->group[i++] = *g++; }
    const char *p = strstr(l, "geo=\"");
    if (p && sscanf(p + 5, "%f,%f", &s->lat, &s->lon) == 2) s->has_geo = true;
    const char *c = NULL;                       // nome: depois da ultima virgula fora de aspas
    bool q = false;
    for (const char *k = l; *k; k++) { if (*k == '"') q = !q; else if (*k == ',' && !q) c = k; }
    if (c) snprintf(s->name, sizeof s->name, "%s", c + 1);
    for (char *e = s->name + strlen(s->name); e > s->name && (e[-1] == '\r' || e[-1] == '\n' || e[-1] == ' '); ) *--e = 0;
}

void radio_load_list(void)
{
    if (!stations) stations = heap_caps_calloc(MAXST, sizeof(station_t), MALLOC_CAP_SPIRAM);
    if (!rb) rb = heap_caps_malloc(RB_SIZE, MALLOC_CAP_SPIRAM);
    nstations = nfav = 0;
    snprintf(m3u_path, sizeof m3u_path, "/sd%s", cfg.radio_lista);
    FILE *f = fopen(m3u_path, "r");
    if (!f) return;
    char line[300]; station_t cur; bool have = false;
    while (fgets(line, sizeof line, f) && nstations < MAXST) {
        char *s = line; while (*s == ' ' || *s == '\t') s++;
        char *e = s + strlen(s); while (e > s && (e[-1] == '\r' || e[-1] == '\n' || e[-1] == ' ')) *--e = 0;
        if (!strncmp(s, "#EXTINF", 7)) { parse_extinf(s, &cur); have = true; continue; }
        if (!*s || *s == '#' || *s == ';') continue;
        if (!have) { memset(&cur, 0, sizeof cur); snprintf(cur.name, sizeof cur.name, "%s", s); }
        snprintf(cur.url, sizeof cur.url, "%s", s);
        if (!cur.group[0]) strcpy(cur.group, "Favoritas");
        if (!cur.name[0]) snprintf(cur.name, sizeof cur.name, "%s", s);
        stations[nstations++] = cur;
        have = false;
    }
    fclose(f);
    nfav = nstations;
}

// troca a linha "rb:..." pelo endereco achado, deixando um comentario com a busca original
static void m3u_save_url(const char *rbline, const char *url)
{
    FILE *in = fopen(m3u_path, "r");
    if (!in) return;
    char tmp[120]; snprintf(tmp, sizeof tmp, "%s.tmp", m3u_path);
    FILE *out = fopen(tmp, "w");
    if (!out) { fclose(in); return; }
    char line[300];
    while (fgets(line, sizeof line, in)) {
        char t[300]; snprintf(t, sizeof t, "%s", line);
        char *e = t + strlen(t); while (e > t && (e[-1] == '\r' || e[-1] == '\n' || e[-1] == ' ')) *--e = 0;
        if (!strcmp(t, rbline)) fprintf(out, "; achado no radio-browser (%s)\n%s\n", rbline, url);
        else fputs(line, out);
    }
    fclose(in); fclose(out);
    unlink(m3u_path); rename(tmp, m3u_path);
}

// ======================= WiFi =======================
static bool wifi_started;
static void wifi_ev(void *a, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) esp_wifi_connect();
    else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        RS.wifi_ok = false;
        wifi_event_sta_disconnected_t *d = data;
        snprintf(RS.status, sizeof RS.status, "WIFI: TENTANDO DE NOVO (MOTIVO %d)", d ? d->reason : 0);
        vTaskDelay(pdMS_TO_TICKS(1500));
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = data;
        snprintf(RS.ip, sizeof RS.ip, IPSTR, IP2STR(&e->ip_info.ip));
        RS.wifi_ok = true;
        snprintf(RS.status, sizeof RS.status, "WIFI OK - %s", RS.ip);
    }
}

static void wifi_start(void)
{
    if (wifi_started) return;
    if (!cfg.ssid[0]) { strcpy(RS.status, "COLOQUE SSID E SENHA NO CONFIG.TXT"); return; }
    wifi_started = true;
    esp_err_t r = nvs_flash_init();
    if (r == ESP_ERR_NVS_NO_FREE_PAGES || r == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    esp_netif_init();
    esp_event_loop_create_default();
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t ic = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&ic);
    esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_ev, NULL);
    esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_ev, NULL);
    wifi_config_t wc = { 0 };
    snprintf((char *)wc.sta.ssid, sizeof wc.sta.ssid, "%s", cfg.ssid);
    snprintf((char *)wc.sta.password, sizeof wc.sta.password, "%s", cfg.senha);
    wc.sta.threshold.authmode = WIFI_AUTH_OPEN;
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_wifi_set_config(WIFI_IF_STA, &wc);
    esp_wifi_set_ps(WIFI_PS_NONE);                // sem economia: stream sem engasgo
    esp_wifi_start();
    snprintf(RS.status, sizeof RS.status, "CONECTANDO EM %s...", cfg.ssid);
}

static void rssi_poll(void)
{
    static int64_t t;
    if (now_ms() - t < 2000) return;
    t = now_ms();
    wifi_ap_record_t ap;
    if (RS.wifi_ok && esp_wifi_sta_get_ap_info(&ap) == ESP_OK) RS.rssi = ap.rssi;
}

static bool wifi_wait(int ms)
{
    for (int i = 0; i < ms / 100 && !RS.wifi_ok; i++) vTaskDelay(pdMS_TO_TICKS(100));
    return RS.wifi_ok;
}

// ======================= HTTP simples (API) =======================
typedef struct { char *buf; int len, max; } acc_t;
static esp_err_t acc_ev(esp_http_client_event_t *e)
{
    acc_t *a = e->user_data;
    if (e->event_id == HTTP_EVENT_ON_DATA && a) {
        int n = e->data_len; if (a->len + n > a->max - 1) n = a->max - 1 - a->len;
        if (n > 0) { memcpy(a->buf + a->len, e->data, n); a->len += n; a->buf[a->len] = 0; }
    }
    return ESP_OK;
}
static int http_get(const char *url, char *out, int max)
{
    acc_t a = { out, 0, max }; out[0] = 0;
    esp_http_client_config_t c = { .url = url, .event_handler = acc_ev, .user_data = &a, .timeout_ms = 10000,
                                   .crt_bundle_attach = esp_crt_bundle_attach, .user_agent = "PlayerAnos90-ESP32/2.0",
                                   .buffer_size = 2048, .max_redirection_count = 5 };
    esp_http_client_handle_t h = esp_http_client_init(&c);
    if (!h) return -1;
    esp_err_t r = esp_http_client_perform(h);
    int st = esp_http_client_get_status_code(h);
    ESP_LOGI("radio", "GET %s -> err %d status %d bytes %d", url, r, st, a.len);
    esp_http_client_cleanup(h);
    return r == ESP_OK && st == 200 ? a.len : -1;
}

static void *ps_malloc(size_t n) { void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM); return p ? p : malloc(n); }

static const char *API[] = { "https://de1.api.radio-browser.info", "https://fi1.api.radio-browser.info", "https://all.api.radio-browser.info" };
static int api_get(const char *path, char *out, int max)
{
    char url[300];
    for (int i = 0; i < 3; i++) {
        snprintf(url, sizeof url, "%s%s", API[i], path);
        int n = http_get(url, out, max);
        if (n > 0) return n;
    }
    return -1;
}

static void urlenc(const char *s, char *o, int max)
{
    int n = 0;
    for (; *s && n < max - 4; s++) {
        unsigned char c = *s;
        if (isalnum(c) || c == '-' || c == '_' || c == '.') o[n++] = c;
        else n += sprintf(o + n, "%%%02X", c);
    }
    o[n] = 0;
}

// compara sem acento e sem maiusculas ("Florianopolis" acha "Florianópolis")
static void fold(const char *s, char *o, int max)
{
    static const char L1[] = "aaaaaaaceeeeiiiidnooooo/ouuuuypy";
    int n = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p && n < max - 1) {
        unsigned c = *p++;
        if (c >= 0xC0 && c < 0xE0 && (*p & 0xC0) == 0x80) { c = (c & 31) << 6 | (*p++ & 63); if (c >= 0xC0 && c <= 0xFF) c = L1[(c - 0xC0) & 31]; else c = '?'; }
        else if (c >= 0x80) { while ((*p & 0xC0) == 0x80) p++; c = '?'; }
        o[n++] = tolower(c);
    }
    o[n] = 0;
}

static bool codec_ok(const char *c, bool hls)
{
    return !hls && c && (!strcasecmp(c, "MP3") || !strcasecmp(c, "AAC") || !strcasecmp(c, "AAC+"));
}

// "rb:Nome|Cidade" -> endereco do stream
// Busca em etapas: nome completo; depois cada palavra do nome (so Brasil); depois a cidade.
// Pontua: cidade no nome/estado/tags (+100), cada palavra do nome que aparece (+30), Brasil (+20), votos (ate +10).
typedef struct { int score; char url[200]; float lat, lon; bool geo; } pick_t;
static bool api_reached;
static void rb_consider(const char *path, const char *fc, char words[][32], int nw, pick_t *best)
{
    int max = 256 * 1024;
    char *buf = ps_malloc(max);
    if (!buf) return;
    int n = api_get(path, buf, max);
    if (n > 0) {
        api_reached = true;
        cJSON *arr = cJSON_Parse(buf), *it;
        cJSON_ArrayForEach(it, arr) {
            const char *codec = cJSON_GetStringValue(cJSON_GetObjectItem(it, "codec"));
            cJSON *hls = cJSON_GetObjectItem(it, "hls");
            const char *u = cJSON_GetStringValue(cJSON_GetObjectItem(it, "url_resolved"));
            if (!u || !*u) u = cJSON_GetStringValue(cJSON_GetObjectItem(it, "url"));
            if (!u || !codec_ok(codec, hls && hls->valueint) || strlen(u) >= sizeof best->url) continue;
            char hay[400], fh[400], fn[128];
            const char *nm = cJSON_GetStringValue(cJSON_GetObjectItem(it, "name")) ?: "";
            snprintf(hay, sizeof hay, "%s %s %s", nm, cJSON_GetStringValue(cJSON_GetObjectItem(it, "state")) ?: "",
                     cJSON_GetStringValue(cJSON_GetObjectItem(it, "tags")) ?: "");
            fold(hay, fh, sizeof fh); fold(nm, fn, sizeof fn);
            int score = 0, wm = 0;
            if (fc[0] && strstr(fh, fc)) score += 100;
            for (int w = 0; w < nw; w++) if (strstr(fn, words[w])) { score += 30; wm++; }
            const char *cc = cJSON_GetStringValue(cJSON_GetObjectItem(it, "countrycode"));
            if (cc && !strcasecmp(cc, "BR")) score += 20;
            cJSON *v = cJSON_GetObjectItem(it, "votes"); if (v) score += v->valueint > 50 ? 10 : v->valueint / 5;
            if (score < 100 && wm < 2) continue;              // precisa bater a cidade ou 2 palavras do nome
            if (score > best->score) {
                best->score = score; snprintf(best->url, sizeof best->url, "%s", u);
                cJSON *la = cJSON_GetObjectItem(it, "geo_lat"), *lo = cJSON_GetObjectItem(it, "geo_long");
                best->geo = la && lo && cJSON_IsNumber(la) && cJSON_IsNumber(lo);
                if (best->geo) { best->lat = la->valuedouble; best->lon = lo->valuedouble; }
                ESP_LOGI("radio", "candidata %d: %s -> %s", score, nm, u);
            }
        }
        cJSON_Delete(arr);
    }
    free(buf);
}

static bool resolve_rb(station_t *s)
{
    char q[100] = "", city[60] = "", enc[200], path[300];
    const char *b = s->url + 3, *bar = strchr(b, '|');
    if (bar) { snprintf(q, sizeof q, "%.*s", (int)(bar - b), b); snprintf(city, sizeof city, "%s", bar + 1); }
    else snprintf(q, sizeof q, "%s", b);
    char fc[60]; fold(city, fc, sizeof fc);
    // palavras do nome (sem numeros e sem palavras genericas)
    char words[8][32]; int nw = 0;
    { char fq[100]; fold(q, fq, sizeof fq);
      for (char *t = strtok(fq, " -_.,/"); t && nw < 8; t = strtok(NULL, " -_.,/")) {
          bool num = true; for (char *k = t; *k; k++) if (!isdigit((unsigned char)*k)) num = false;
          if (num || strlen(t) < 3 || !strcmp(t, "radio") || !strcmp(t, "fm") || !strcmp(t, "am")) continue;
          snprintf(words[nw++], 32, "%s", t);
      } }
    pick_t best = { .score = -1 };
    api_reached = false;
    urlenc(q, enc, sizeof enc);
    snprintf(path, sizeof path, "/json/stations/search?name=%s&hidebroken=true&order=votes&reverse=true&limit=40", enc);
    rb_consider(path, fc, words, nw, &best);
    for (int w = 0; w < nw && best.score < 150; w++) {
        urlenc(words[w], enc, sizeof enc);
        snprintf(path, sizeof path, "/json/stations/search?name=%s&countrycode=BR&hidebroken=true&order=votes&reverse=true&limit=60", enc);
        rb_consider(path, fc, words, nw, &best);
    }
    if (best.score < 100 && fc[0]) {
        urlenc(city, enc, sizeof enc);
        snprintf(path, sizeof path, "/json/stations/search?name=%s&countrycode=BR&hidebroken=true&order=votes&reverse=true&limit=60", enc);
        rb_consider(path, fc, words, nw, &best);
    }
    if (best.score < 0) return false;
    char rbline[220]; snprintf(rbline, sizeof rbline, "%s", s->url);
    snprintf(s->url, sizeof s->url, "%s", best.url);
    if (!s->has_geo && best.geo) { s->lat = best.lat; s->lon = best.lon; s->has_geo = true; }
    m3u_save_url(rbline, best.url);
    return true;
}

// "mais votadas" de um pais, adicionadas depois das favoritas
static volatile bool want_top;
static int top_n;
int radio_fetch_top(const char *countrycode, int limit)
{
    char path[200];
    snprintf(path, sizeof path, "/json/stations/bycountrycodeexact/%s?order=votes&reverse=true&hidebroken=true&limit=%d", countrycode, limit);
    int max = 320 * 1024;
    char *buf = ps_malloc(max);
    if (!buf) return -1;
    int n = api_get(path, buf, max), added = 0;
    if (n > 0) {
        cJSON *arr = cJSON_Parse(buf), *it;
        int base = nfav;
        cJSON_ArrayForEach(it, arr) {
            if (base + added >= MAXST) break;
            const char *codec = cJSON_GetStringValue(cJSON_GetObjectItem(it, "codec"));
            cJSON *hls = cJSON_GetObjectItem(it, "hls");
            const char *u = cJSON_GetStringValue(cJSON_GetObjectItem(it, "url_resolved"));
            const char *nm = cJSON_GetStringValue(cJSON_GetObjectItem(it, "name"));
            if (!u || !nm || !codec_ok(codec, hls && hls->valueint) || strlen(u) >= sizeof stations[0].url) continue;
            station_t *s = &stations[base + added];
            memset(s, 0, sizeof *s);
            char nn[64]; snprintf(nn, sizeof nn, "%s", nm);
            for (char *e = nn + strlen(nn); e > nn && e[-1] == ' '; ) *--e = 0;
            char *k = nn; while (*k == ' ' || *k == '\t' || *k == '\n') k++;
            snprintf(s->name, sizeof s->name, "%s", k);
            snprintf(s->url, sizeof s->url, "%s", u);
            snprintf(s->place, sizeof s->place, "%s", cJSON_GetStringValue(cJSON_GetObjectItem(it, "state")) ?: "");
            strcpy(s->group, "Mais ouvidas (online)");
            cJSON *la = cJSON_GetObjectItem(it, "geo_lat"), *lo = cJSON_GetObjectItem(it, "geo_long");
            if (la && lo && cJSON_IsNumber(la) && cJSON_IsNumber(lo)) { s->lat = la->valuedouble; s->lon = lo->valuedouble; s->has_geo = true; }
            added++;
        }
        cJSON_Delete(arr);
        nstations = base + added;
    }
    free(buf);
    return n > 0 ? added : -1;
}

// ======================= stream =======================
static volatile int req_play = -1;
static volatile bool req_stop, net_busy;
static int icy_metaint;
static char ctype[48];
enum { C_MP3, C_AAC };
static volatile int codec;

static esp_err_t st_ev(esp_http_client_event_t *e)
{
    if (e->event_id == HTTP_EVENT_ON_HEADER) {
        if (!strcasecmp(e->header_key, "icy-metaint")) icy_metaint = atoi(e->header_value);
        else if (!strcasecmp(e->header_key, "content-type")) snprintf(ctype, sizeof ctype, "%s", e->header_value);
        else if (!strcasecmp(e->header_key, "icy-br")) RS.kbps = atoi(e->header_value);
    }
    return ESP_OK;
}

static void set_title_from_meta(const char *m)
{
    const char *p = strstr(m, "StreamTitle='");
    if (!p) return;
    p += 13;
    const char *e = strstr(p, "';");
    if (!e) e = p + strlen(p);
    int n = e - p; if (n > (int)sizeof RS.title - 1) n = sizeof RS.title - 1;
    char t[128]; memcpy(t, p, n); t[n] = 0;
    if (t[0]) strcpy(RS.title, t);
}

// procura uma URL de stream dentro de um .m3u/.pls
static bool playlist_url(const char *body, char *out, int max)
{
    const char *p = body;
    while (*p) {
        const char *l = p; const char *e = strchr(p, '\n'); int n = e ? e - p : (int)strlen(p);
        char line[256]; if (n > 255) n = 255; memcpy(line, l, n); line[n] = 0;
        char *s = line; if (!strncasecmp(s, "File", 4)) { char *q = strchr(s, '='); if (q) s = q + 1; }
        while (*s == ' ') s++;
        char *z = s + strlen(s); while (z > s && (z[-1] == '\r' || z[-1] == ' ')) *--z = 0;
        if (!strncasecmp(s, "http", 4)) { snprintf(out, max, "%s", s); return true; }
        if (!e) break; p = e + 1;
    }
    return false;
}

static bool stream_once(const char *url0)
{
    char url[256]; snprintf(url, sizeof url, "%s", url0);
    for (int hop = 0; hop < 4; hop++) {
        icy_metaint = 0; ctype[0] = 0;
        esp_http_client_config_t c = { .url = url, .event_handler = st_ev, .timeout_ms = 8000, .buffer_size = 4096,
                                       .crt_bundle_attach = esp_crt_bundle_attach, .user_agent = "PlayerAnos90-ESP32/2.0",
                                       .disable_auto_redirect = false, .max_redirection_count = 5 };
        esp_http_client_handle_t h = esp_http_client_init(&c);
        if (!h) return false;
        esp_http_client_set_header(h, "Icy-MetaData", "1");
        esp_http_client_set_header(h, "Accept", "*/*");
        RS.state = R_CONNECT; strcpy(RS.status, "CONECTANDO NA RADIO...");
        int st = 0; esp_err_t oe = ESP_OK;
        ESP_LOGI("radio", "abrindo %s", url);
        for (int red = 0; red < 5; red++) {
            if ((oe = esp_http_client_open(h, 0)) != ESP_OK) { st = -1; break; }
            esp_http_client_fetch_headers(h);
            st = esp_http_client_get_status_code(h);
            if (st == 301 || st == 302 || st == 303 || st == 307 || st == 308) { esp_http_client_set_redirection(h); esp_http_client_close(h); continue; }
            break;
        }
        ESP_LOGI("radio", "open=%s status=%d tipo=%s metaint=%d", esp_err_to_name(oe), st, ctype, icy_metaint);
        if (st != 200) {
            esp_http_client_cleanup(h);
            if (st < 0 && !strncmp(url, "https://", 8)) {       // muitas radios tambem atendem sem https
                char u2[256]; snprintf(u2, sizeof u2, "http://%s", url + 8); snprintf(url, sizeof url, "%s", u2);
                ESP_LOGI("radio", "tentando sem https: %s", url);
                continue;
            }
            const char *host = strstr(url, "://"); host = host ? host + 3 : url;
            if (st < 0) snprintf(RS.status, sizeof RS.status, "SEM RESPOSTA (%s) %.24s", oe == ESP_ERR_HTTP_CONNECT ? "CONEXAO" : esp_err_to_name(oe), host);
            else snprintf(RS.status, sizeof RS.status, "RADIO RESPONDEU ERRO %d", st);
            return false;
        }
        // playlist (.m3u/.pls) no lugar do audio
        bool pl = strcasestr(ctype, "mpegurl") || strcasestr(ctype, "scpls") || strcasestr(ctype, "x-pls");
        if (pl) {
            char body[2048]; int n = esp_http_client_read(h, body, sizeof body - 1); body[n > 0 ? n : 0] = 0;
            esp_http_client_cleanup(h);
            if (!playlist_url(body, url, sizeof url)) { strcpy(RS.status, "PLAYLIST SEM ENDERECO"); return false; }
            continue;
        }
        codec = (strcasestr(ctype, "aac") || strcasestr(ctype, "mp4a")) ? C_AAC : C_MP3;
        strcpy(RS.codec, codec == C_AAC ? "AAC" : "MP3");
        rb_clear();
        RS.state = R_BUFFER; strcpy(RS.status, "CARREGANDO...");
        static uint8_t tmp[4096];
        int until_meta = icy_metaint, meta_left = -1, mlen = 0;
        static char meta[600];
        int64_t last_data = now_ms();
        bool sniffed = false;
        while (!req_stop && req_play < 0) {
            if (RB_SIZE - rb_used() < (int)sizeof tmp) { vTaskDelay(pdMS_TO_TICKS(20)); continue; }
            int n = esp_http_client_read(h, (char *)tmp, sizeof tmp);
            if (n <= 0) {
                if (now_ms() - last_data > 6000 || n < 0) { strcpy(RS.status, "A RADIO PAROU DE MANDAR DADOS"); break; }
                vTaskDelay(pdMS_TO_TICKS(20)); continue;
            }
            last_data = now_ms();
            rssi_poll();
            int i = 0;
            while (i < n) {
                if (meta_left >= 0) {                       // dentro do bloco de metadados
                    if (meta_left == 0) { meta_left = -1; until_meta = icy_metaint; continue; }
                    if (mlen < (int)sizeof meta - 1) meta[mlen++] = tmp[i];
                    i++; if (--meta_left == 0) { meta[mlen] = 0; set_title_from_meta(meta); meta_left = -1; until_meta = icy_metaint; }
                    continue;
                }
                if (icy_metaint && until_meta == 0) { meta_left = tmp[i++] * 16; mlen = 0; if (meta_left == 0) { meta_left = -1; until_meta = icy_metaint; } continue; }
                int k = n - i; if (icy_metaint && k > until_meta) k = until_meta;
                if (!sniffed && k >= 2) {                   // tipo errado no cabecalho? olha o primeiro quadro
                    sniffed = true;
                    for (int j = i; j + 1 < i + k; j++) if (tmp[j] == 0xFF && (tmp[j + 1] & 0xE0) == 0xE0) {
                        bool adts = (tmp[j + 1] & 0xF6) == 0xF0;
                        if (adts && codec != C_AAC) { codec = C_AAC; strcpy(RS.codec, "AAC"); }
                        break;
                    }
                }
                rb_put(tmp + i, k); i += k;
                if (icy_metaint) until_meta -= k;
            }
            int pct = rb_used() * 100 / (64 * 1024); RS.buf_pct = pct > 100 ? 100 : pct;
            if (RS.state == R_BUFFER && rb_used() >= 48 * 1024) { RS.state = R_PLAY; strcpy(RS.status, "TOCANDO"); }
        }
        esp_http_client_cleanup(h);
        return req_stop || req_play >= 0;
    }
    strcpy(RS.status, "REDIRECIONAMENTO DEMAIS");
    return false;
}

static void net_task(void *arg)
{
    for (;;) {
        if (want_top) {
            want_top = false;
            if (wifi_wait(15000)) {
                strcpy(RS.status, "BUSCANDO AS MAIS OUVIDAS...");
                int n = radio_fetch_top("BR", 60);
                if (n < 0) strcpy(RS.status, "NAO CONSEGUI FALAR COM O RADIO-BROWSER");
                else { top_n = n; snprintf(RS.status, sizeof RS.status, "%d RADIOS ONLINE ADICIONADAS", n); }
            }
        }
        int idx = req_play;
        if (idx < 0) { rssi_poll(); vTaskDelay(pdMS_TO_TICKS(50)); continue; }
        req_play = -1; req_stop = false; net_busy = true;
        RS.cur = idx; RS.title[0] = 0; RS.kbps = 0; RS.codec[0] = 0;
        station_t *s = &stations[idx];
        RS.state = R_WIFI; strcpy(RS.status, "ESPERANDO O WIFI...");
        if (!wifi_wait(20000)) { RS.state = R_ERROR; strcpy(RS.status, cfg.ssid[0] ? "WIFI NAO CONECTOU - CONFIRA SSID/SENHA" : "COLOQUE SSID E SENHA NO CONFIG.TXT"); net_busy = false; continue; }
        if (!strncmp(s->url, "rb:", 3)) {
            RS.state = R_RESOLVE; strcpy(RS.status, "PROCURANDO NO RADIO-BROWSER...");
            if (!resolve_rb(s)) {
                RS.state = R_ERROR;
                strcpy(RS.status, api_reached ? "NAO ACHEI ESSA RADIO NO RADIO-BROWSER" : "SEM ACESSO AO RADIO-BROWSER (INTERNET/HTTPS)");
                net_busy = false; continue;
            }
        }
        for (int tries = 0; tries < 3 && !req_stop && req_play < 0; tries++) {
            if (stream_once(s->url)) break;
            if (req_stop || req_play >= 0) break;
            RS.state = R_ERROR;
            vTaskDelay(pdMS_TO_TICKS(1500));
        }
        if (RS.state != R_ERROR || req_stop) RS.state = req_play >= 0 ? R_CONNECT : R_OFF;
        if (req_stop) { RS.state = R_OFF; RS.cur = -1; }
        rb_clear();
        net_busy = false;
    }
}

// ======================= decodificacao (chamada pela tarefa de audio) =======================
EXT_RAM_BSS_ATTR static mp3dec_t rdec;
static HAACDecoder aac;
static uint8_t *din; static int dfill;
EXT_RAM_BSS_ATTR static int16_t rpcm[4096];
static int last_codec = -1;

void vis_clear(void);
bool radio_step(void)
{
    if (RS.state != R_PLAY) { dfill = 0; return false; }
    if (!din) { din = heap_caps_malloc(16384, MALLOC_CAP_SPIRAM);   // PSRAM: a RAM interna fica para WiFi e voz
        ESP_LOGI("radio", "RAM interna livre com o radio: %u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024)); }
    if (!din) { RS.state = R_ERROR; strcpy(RS.status, "SEM MEMORIA PARA O RADIO"); return false; }
    if (codec != last_codec) { last_codec = codec; dfill = 0; mp3dec_init(&rdec); if (codec == C_AAC && !aac) aac = AACInitDecoder(); }
    if (dfill < 8192) dfill += rb_get(din + dfill, 16384 - dfill);
    if (dfill < 1024) {                                       // acabou o buffer: espera encher de novo
        if (rb_used() < 4096) { RS.state = R_BUFFER; strcpy(RS.status, "CARREGANDO..."); }
        return false;
    }
    if (codec == C_MP3) {
        mp3dec_frame_info_t fi;
        int ns = mp3dec_decode_frame(&rdec, din, dfill, rpcm, &fi);
        if (!fi.frame_bytes) { dfill = 0; return false; }
        memmove(din, din + fi.frame_bytes, dfill - fi.frame_bytes); dfill -= fi.frame_bytes;
        if (!ns) return true;
        if (fi.bitrate_kbps) RS.kbps = fi.bitrate_kbps;
        P.khz = fi.hz / 1000; P.channels = fi.channels; P.kbps = RS.kbps;
        player_output(rpcm, ns, fi.channels, fi.hz);
        return true;
    }
    if (!aac) return false;
    unsigned char *p = din; int left = dfill;
    int o = AACFindSyncWord(p, left);
    if (o < 0) { dfill = 0; return false; }
    p += o; left -= o;
    int err = AACDecode(aac, &p, &left, rpcm);
    int used = dfill - left;
    if (err == ERR_AAC_INDATA_UNDERFLOW) { if (o) { memmove(din, din + o, dfill - o); dfill -= o; } return false; }
    if (err) used = o + 1;                                   // quadro ruim: pula um byte e procura de novo
    memmove(din, din + used, dfill - used); dfill -= used;
    if (err) return true;
    AACFrameInfo fi; AACGetLastFrameInfo(aac, &fi);
    if (fi.outputSamps <= 0 || fi.nChans <= 0) return true;
    if (fi.bitRate) RS.kbps = fi.bitRate / 1000;
    P.khz = fi.sampRateOut / 1000; P.channels = fi.nChans; P.kbps = RS.kbps;
    player_output(rpcm, fi.outputSamps / fi.nChans, fi.nChans, fi.sampRateOut);
    return true;
}

// ======================= controle (chamado pela interface) =======================
static int music_cur = -1, music_pos; static pstate_t music_state = ST_STOP;
static bool net_started;

void radio_init(void)
{
    static void *hooks_set;
    if (!hooks_set) { cJSON_Hooks hk = { ps_malloc, free }; cJSON_InitHooks(&hk); hooks_set = (void *)1; }
    if (!stations) radio_load_list();
    wifi_start();
    if (!net_started) { net_started = true; xTaskCreatePinnedToCore(net_task, "radio", 12 * 1024, NULL, 6, NULL, 0); }
    if (cfg.busca_online && !top_n && cfg.ssid[0]) want_top = true;
}

void radio_play(int idx)
{
    if (idx < 0 || idx >= nstations) return;
    if (!radio_active) {                       // guarda onde as MP3 estavam
        music_state = P.state; music_cur = P.cur; music_pos = (int)P.pos;
        if (P.state != ST_STOP) player_stop_wait();
        radio_active = true;
    }
    req_stop = false;
    req_play = idx;
    RS.cur = idx;
    level_reset();
}

void radio_stop(void)
{
    if (!radio_active) return;
    req_stop = true; req_play = -1;
    for (int i = 0; i < 200 && net_busy; i++) vTaskDelay(pdMS_TO_TICKS(10));
    RS.state = R_OFF; RS.cur = -1; RS.title[0] = 0;
    rb_clear(); dfill = 0;
    radio_active = false;
    vis_clear();
    if (music_cur >= 0 && music_cur < ntracks) {
        P.cur = music_cur;
        if (music_state == ST_PLAY) { P.seek_req = music_pos > 1 ? music_pos - 1 : -1; player_play(music_cur); }
        else if (music_state == ST_PAUSE) P.seek_req = music_pos > 1 ? music_pos - 1 : -1;
    }
}
