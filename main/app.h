// ESP-PLAYER - player de MP3 e radio estilo anos 90 para ESP32-S3 (placa ES3C28P)
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define W 320
#define H 240
#define MAXTRACKS 6000
#define PATHLEN 512

// ---------- configuracao (CONFIG.TXT) ----------
typedef struct {
    char skin[64];
    int rotacao;          // 0 = USB_ESQUERDA, 1 = USB_DIREITA
    int inverter_cores;   // INVON do ILI9341V (IPS normalmente 1)
    int bgr;              // ordem de cor
    int toque_inv_x, toque_inv_y;
    int espelhar;         // espelha a imagem (MX)
    int visual;           // 0 espectro 1 osc 2 nada
    int escurecer;        // segundos, 0 = nunca
    int brilho;           // 10..100
    int volume;           // 0..100
    int balanco;          // -100..100
    int eq_ligado;
    int preamp;
    int eq[10];
    int shuffle, repeat;
    int ao_ligar_continuar;
    char pasta[96];
    int botao_curto_playpause;
    int nivelar;          // NIVELAR_VOLUME
    int master;           // volume do codec (MASTER)
    int voz, voz_ganho;   // comandos de voz
    char voz_palavra[16];
    int voz_gravar;       // segundos gravados em VOZ_MIC.WAV / VOZ_AFE.WAV no boot (0 = nao)
    char ssid[33], senha[65];
    char radio_lista[96];
    int busca_online;
    int lupa;             // px: toque perto de 2+ botoes abre a lupa (0 = desliga)
    int toque_tolerancia; // px: toque fora de um botao gruda no mais proximo
    float toque_cal[4];   // calibracao: x = a*x + b, y = c*y + d (TOQUE_CAL)
    bool toque_cal_ok;
    int diagnostico;      // segundos na tela de diagnostico ao ligar (0 = ate tocar CONTINUAR, -1 = pula)
    int botao_gnd_io;     // pino usado como "terra" do botao (-1 = botao no GND de verdade)
} config_t;
extern config_t cfg;
void config_load(void);
void config_save_soon(void);   // grava ~2 s depois da ultima mudanca
void config_tick(void);
void config_flush(void);

// ---------- playlist ----------
typedef struct {
    char *path;      // caminho completo
    char *title;     // "Artista - Titulo" ou nome do arquivo
    int dur;         // segundos (0 = desconhecido)
    bool tagged;     // tags ja lidas
} track_t;
extern track_t *tracks;
extern int ntracks;
void playlist_scan(const char *dir);   // recursivo
extern char playlist_root[PATHLEN];
void playlist_clear(void);

// ---------- player ----------
typedef enum { ST_STOP, ST_PLAY, ST_PAUSE } pstate_t;
typedef struct {
    volatile pstate_t state;
    volatile int cur;
    volatile float pos;        // segundos
    volatile int kbps, khz, channels;
    volatile int seek_req;     // -1 nada, senao segundos
    volatile int cmd_play;     // indice pedido, -1 nada
    volatile bool eq_dirty;
    volatile float nivel_db;   // ganho atual do nivelador (dB)
    volatile uint8_t bars[18];
    volatile int8_t osc[72];
    volatile bool loading;
    char msg[64];
    volatile int64_t msg_until;
} player_t;
extern player_t P;
void player_start(void);
void player_play(int idx);
void player_pause_toggle(void);
void player_stop(void);
void player_next(void);
void player_prev(void);
void player_seek(int sec);
void msg(const char *s, float sec);
void player_stop_wait(void);
int  state_restore(int *pos);
int  list_dir(const char *dir, char ***names, bool **isdir);
void list_free(char **names, bool *isdir, int n);
void player_output(const int16_t *pcm, int ns, int ch, int rate);
extern volatile float duck_target;
extern volatile bool muted;
void ui_screen(bool on);
void ui_preset(int i);              // 0..6
void voice_start(void);
void voice_tick(void);              // chamado pela tela: grava os WAV de diagnostico
extern volatile int voice_state;    // 0 desligado, 1 esperando a palavra, 2 ouvindo comando
void level_reset(void);

// ---------- radio ----------
typedef struct {
    char name[64], place[48], group[32], url[200];
    float lat, lon;
    bool has_geo;
} station_t;
extern station_t *stations;
extern int nstations;
typedef enum { R_OFF, R_WIFI, R_RESOLVE, R_CONNECT, R_BUFFER, R_PLAY, R_ERROR } rstate_t;
typedef struct {
    volatile rstate_t state;
    volatile int cur;                // estacao tocando (-1 nenhuma)
    char title[128];                 // StreamTitle da radio
    char status[64];
    char codec[8];
    volatile int kbps, buf_pct;
    volatile bool wifi_ok;
    volatile int rssi;               // sinal do WiFi (dBm)
    char ip[20];
} radio_t;
extern radio_t RS;
extern volatile bool radio_active;
void radio_init(void);
void radio_load_list(void);
void radio_play(int idx);
void radio_stop(void);               // para o radio e volta as MP3
int  radio_fetch_top(const char *countrycode, int limit);   // mais votadas (online)

// ---------- hardware ----------
extern uint16_t *fb;                // 320x240 RGB565 (ja com bytes trocados)
void lcd_init(void);
void lcd_flush(void);
void lcd_backlight(int pct);
void touch_init(void);
bool touch_read(int *x, int *y);
extern bool touch_raw;              // true durante a calibracao: le sem corrigir
void config_save_now(void);
bool sd_mount(void);
bool audio_init(void);
int  audio_set_format(int rate, int ch);
void audio_write(const int16_t *buf, int frames);
void audio_pa(bool on);
void audio_set_master(int v);
int  mic_read(int16_t *buf, int frames);
void button_init(void);
int  button_poll(void);              // 0 nada, 1 curto, 2 longo
void go_sleep(void);
int64_t now_ms(void);
void audio_troca(void);
extern volatile uint32_t som_engasgos, som_pior_ms;   // diagnostico da saida de audio
extern char hwinfo[4][48];

// ---------- interface ----------
void ui_init(void);
void ui_frame(void);
