#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include <stdlib.h>
// Comandos de voz (ESP-SR): microfone do ES8311 -> 16 kHz -> AFE (WakeNet) -> MultiNet (ingles).
// Palavra de ativacao: "Hi ESP" (ou Alexa/Jarvis/Computer pelo WakeNet), ou "Winamp"/"Hi Winamp"
// reconhecida pelo proprio MultiNet (modo experimental, sem WakeNet).
#include <string.h>
#include <math.h>
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_afe_sr_models.h"
#include "esp_afe_config.h"
#include "esp_mn_iface.h"
#include "esp_mn_models.h"
#include "esp_mn_speech_commands.h"
#include "model_path.h"
#include "app.h"

static const char *TAG = "voz";
volatile int voice_state;

enum { C_WAKE = 100, C_PLAY = 1, C_STOP, C_PAUSE, C_NEXT, C_PREV, C_VUP, C_VDN, C_MUP, C_MDN, C_REP, C_SHUF,
       C_MUTE, C_UNMUTE, C_SOFF, C_SON, C_PRE1 };
static const struct { int id; const char *txt; } CMDS[] = {
    {C_PLAY, "play"}, {C_PLAY, "play music"},
    {C_STOP, "stop"}, {C_STOP, "stop music"},
    {C_PAUSE, "pause"}, {C_PAUSE, "pause music"},
    {C_NEXT, "next"}, {C_NEXT, "next song"},
    {C_PREV, "previous"}, {C_PREV, "previous song"}, {C_PREV, "go back"},
    {C_VUP, "volume up"}, {C_VUP, "volume increase"},
    {C_VDN, "volume down"}, {C_VDN, "volume decrease"},
    {C_MUP, "master up"}, {C_MUP, "master increase"},
    {C_MDN, "master down"}, {C_MDN, "master decrease"},
    {C_REP, "repeat"}, {C_REP, "repeat mode"},
    {C_SHUF, "shuffle"}, {C_SHUF, "shuffle mode"},
    {C_MUTE, "mute"}, {C_MUTE, "sound off"},
    {C_UNMUTE, "unmute"}, {C_UNMUTE, "sound on"},
    {C_SOFF, "screen off"}, {C_SOFF, "display off"}, {C_SOFF, "power off"},
    {C_SON, "screen on"}, {C_SON, "display on"}, {C_SON, "power on"}, {C_SON, "wake up"},
    {C_PRE1 + 0, "preset one"}, {C_PRE1 + 1, "preset two"}, {C_PRE1 + 2, "preset three"}, {C_PRE1 + 3, "preset four"},
    {C_PRE1 + 4, "preset five"}, {C_PRE1 + 5, "preset six"}, {C_PRE1 + 6, "preset seven"},
    // "equalizer N": mais facil de separar de "pause" que "preset N"
    {C_PRE1 + 0, "equalizer one"}, {C_PRE1 + 1, "equalizer two"}, {C_PRE1 + 2, "equalizer three"}, {C_PRE1 + 3, "equalizer four"},
    {C_PRE1 + 4, "equalizer five"}, {C_PRE1 + 5, "equalizer six"}, {C_PRE1 + 6, "equalizer seven"},
};

static esp_afe_sr_iface_t *afe;
static esp_afe_sr_data_t *afe_data;
static esp_mn_iface_t *mn;
static model_iface_data_t *mn_data;
static bool mn_wake;              // palavra de ativacao feita pelo MultiNet ("winamp")

// ---------------- reamostragem para 16 kHz (sinc com janela, tabela polifasica) ----------------
// a tabela e calculada uma vez por taxa; por amostra de saida sao so 16 multiplicacoes em float
#define HALF 8
#define TAPS (2 * HALF)
#define PH 128                                   // fases fracionarias
static float (*kern)[TAPS]; static int kern_rate;    // tabela na PSRAM (a RAM interna e pouca)
static float *hist; static int hn;               // quadros de entrada ainda nao usados (2 canais intercalados, PSRAM)
#define HMAX 4096
static double tpos;                              // posicao da proxima saida (em amostras de entrada)
static void make_kern(int rate)
{
    double fc = 7200.0 / rate;
    for (int p = 0; p <= PH; p++) {
        double f = (double)p / PH, ws = 0;
        for (int t = 0; t < TAPS; t++) {
            double d = (t - HALF + 1) - f, x = 2 * fc * d;
            double sn = fabs(x) < 1e-9 ? 1 : sin(M_PI * x) / (M_PI * x);
            double w = fabs(d) >= HALF ? 0 : 0.5 + 0.5 * cos(M_PI * d / HALF);
            kern[p][t] = sn * w; ws += sn * w;
        }
        for (int t = 0; t < TAPS; t++) kern[p][t] /= ws;
    }
    kern_rate = rate; hn = 0; tpos = HALF;
}
// entrada estereo do ES8311: esquerdo = microfone, direito = a musica que sai no alto-falante (referencia
// do proprio codec). Saem os dois a 16 kHz, intercalados, para o cancelamento de eco (formato "MR").
static int resample(const int16_t *st, int frames, int rate, int16_t *out, int maxo)
{
    if (rate != kern_rate) make_kern(rate);
    for (int i = 0; i < frames && hn < HMAX; i++, hn++) { hist[2 * hn] = st[i * 2]; hist[2 * hn + 1] = st[i * 2 + 1]; }
    double step = rate / 16000.0;
    int n = 0;
    while (n < maxo && tpos + HALF + 1 < hn) {
        int c = (int)tpos;
        const float *k = kern[(int)((tpos - c) * PH + 0.5)], *h = hist + 2 * (c - HALF + 1);
        float a0 = 0, a1 = 0;
        for (int t = 0; t < TAPS; t++) { a0 += h[2 * t] * k[t]; a1 += h[2 * t + 1] * k[t]; }
        out[2 * n] = a0 > 32767 ? 32767 : a0 < -32768 ? -32768 : (int16_t)a0;
        out[2 * n + 1] = a1 > 32767 ? 32767 : a1 < -32768 ? -32768 : (int16_t)a1;
        n++; tpos += step;
    }
    int drop = (int)tpos - HALF; if (drop > 0) { memmove(hist, hist + 2 * drop, (hn - drop) * 2 * sizeof(float)); hn -= drop; tpos -= drop; }
    return n;
}

// ---------------- gravacao de diagnostico (VOZ_GRAVAR=segundos) ----------------
static int16_t *rec_mic, *rec_afe; static int rec_len, rec_nm, rec_na; static volatile int rec_fase;   // 1 gravando, 2 pronto, 3 salvo
static int64_t rec_ini;
static void wav_save(const char *path, const int16_t *d, int n)
{
    FILE *f = fopen(path, "wb"); if (!f) return;
    uint32_t bytes = n * 2, hdr[11] = { 0x46464952, 36 + bytes, 0x45564157, 0x20746d66, 16, 0x00010001, 16000, 32000, 0x00100002, 0x61746164, bytes };
    fwrite(hdr, 4, 11, f); fwrite(d, 2, n, f); fclose(f);
}
void voice_tick(void)
{
    static int aviso;
    if (rec_fase == 1) {
        int64_t t = now_ms();
        if (aviso == 0 && t > rec_ini - 3000) { msg("VOZ: VAI GRAVAR EM 3 SEGUNDOS...", 3); aviso = 1; }
        if (aviso == 1 && t >= rec_ini) { char m[64]; snprintf(m, sizeof m, "GRAVANDO %d S: DIGA HI ESP, PLAY, NEXT...", cfg.voz_gravar);
            msg(m, cfg.voz_gravar); aviso = 2; }
    }
    if (rec_fase != 2) return;
    msg("VOZ: SALVANDO GRAVACAO...", 2);
    wav_save("/sd/VOZ_MIC.WAV", rec_mic, rec_nm);
    wav_save("/sd/VOZ_AFE.WAV", rec_afe, rec_na);
    rec_fase = 3;
    msg("VOZ: GRAVADO VOZ_MIC.WAV E VOZ_AFE.WAV NO CARTAO", 6);
    ESP_LOGI(TAG, "gravacao salva: mic %d, afe %d amostras", rec_nm, rec_na);
}
static bool gravando(void) { return rec_fase == 1 && now_ms() >= rec_ini; }

// passa-altas Butterworth de 4a ordem em 150 Hz (16 kHz): tira o zumbido de 60 Hz e os graves
// que fazem o detector achar que ha fala o tempo todo. Aplicado igual no mic e na referencia (AEC).
typedef struct { float b0, b1, b2, a1, a2, z1[2], z2[2]; } hp_t;
static hp_t hp[2];
static void hp_init(void)
{
    const float Q[2] = {0.5412f, 1.3066f}, w = 2 * (float)M_PI * 150 / 16000;
    for (int s = 0; s < 2; s++) {
        float al = sinf(w) / (2 * Q[s]), c = cosf(w), a0 = 1 + al;
        hp[s].b0 = (1 + c) / 2 / a0; hp[s].b1 = -(1 + c) / a0; hp[s].b2 = (1 + c) / 2 / a0;
        hp[s].a1 = -2 * c / a0; hp[s].a2 = (1 - al) / a0;
        hp[s].z1[0] = hp[s].z1[1] = hp[s].z2[0] = hp[s].z2[1] = 0;
    }
}
static void hp_run(int16_t *d, int frames)          // d intercalado: [mic, ref]
{
    for (int i = 0; i < frames; i++) for (int ch = 0; ch < 2; ch++) {
        float x = d[2 * i + ch];
        for (int s = 0; s < 2; s++) {
            hp_t *h = &hp[s];
            float y = h->b0 * x + h->z1[ch];
            h->z1[ch] = h->b1 * x - h->a1 * y + h->z2[ch];
            h->z2[ch] = h->b2 * x - h->a2 * y;
            x = y;
        }
        d[2 * i + ch] = x > 32767 ? 32767 : x < -32768 ? -32768 : (int16_t)x;
    }
}

static void feed_task(void *arg)
{
    int chunk = afe->get_feed_chunksize(afe_data);
    hp_init();
    int16_t *in = heap_caps_malloc(512 * 4, MALLOC_CAP_SPIRAM);
    int16_t *acc = heap_caps_malloc((chunk + 1024) * 2 * 2, MALLOC_CAP_SPIRAM);   // 2 canais: mic + referencia
    int an = 0;
    for (;;) {
        int rate = mic_read(in, 512);
        if (!rate) {                               // microfone indisponivel: espera, nao ocupa o processador
            static int64_t avisou;
            if (now_ms() - avisou > 5000) { ESP_LOGW(TAG, "microfone sem dados"); avisou = now_ms(); }
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        if (cfg.voz_ganho > 42) {                  // ganho extra por software (VOZ_GANHO acima de 42 dB)
            float g = powf(10.0f, (cfg.voz_ganho - 42) / 20.0f);
            for (int i = 0; i < 512; i++) { float v = in[2 * i] * g; in[2 * i] = v > 32767 ? 32767 : v < -32768 ? -32768 : (int16_t)v; }
        }
        {   // diagnostico: nivel do microfone a cada 3 s, por canal
            static double sl, sr; static int cnt, pk; static int64_t t0;
            for (int i = 0; i < 512; i++) { int a = in[2 * i], b = in[2 * i + 1]; sl += (double)a * a; sr += (double)b * b;
                if (abs(a) > pk) pk = abs(a); if (abs(b) > pk) pk = abs(b); }
            cnt += 512;
            if (now_ms() - t0 > 3000) {
                ESP_LOGI(TAG, "mic: E %.0f dB, D %.0f dB, pico %d (taxa %d, estado %d) - fale para E ficar entre -30 e -15",
                         10 * log10(sl / cnt / 1073741824.0 + 1e-12), 10 * log10(sr / cnt / 1073741824.0 + 1e-12), pk, rate, voice_state);
                sl = sr = 0; cnt = pk = 0; t0 = now_ms();
            }
        }
        int novos = resample(in, 512, rate, acc + 2 * an, chunk + 1024 - an);   // acc tem 2 canais por quadro
        hp_run(acc + 2 * an, novos);
        an += novos;
        while (an >= chunk) {
            if (gravando()) for (int i = 0; i < chunk && rec_nm < rec_len; i++) rec_mic[rec_nm++] = acc[2 * i];   // mic a 16 kHz, antes do AFE
            afe->feed(afe_data, acc);
            memmove(acc, acc + 2 * chunk, (an - chunk) * 4); an -= chunk;
        }
    }
}

static void act(int id)
{
    char m[48];
    switch (id) {
    case C_PLAY: player_play(-1); msg("VOZ: PLAY", 1.5); break;
    case C_STOP: player_stop(); msg("VOZ: STOP", 1.5); break;
    case C_PAUSE: if (P.state == ST_PLAY) player_pause_toggle(); msg("VOZ: PAUSE", 1.5); break;
    case C_NEXT: player_next(); msg("VOZ: NEXT", 1.5); break;
    case C_PREV: player_prev(); msg("VOZ: PREVIOUS", 1.5); break;
    case C_VUP: case C_VDN:
        cfg.volume += id == C_VUP ? 10 : -10; if (cfg.volume > 100) cfg.volume = 100; if (cfg.volume < 0) cfg.volume = 0;
        config_save_soon(); sprintf(m, "VOZ: VOLUME %d%%", cfg.volume); msg(m, 1.5); break;
    case C_MUP: case C_MDN:
        cfg.master += id == C_MUP ? 5 : -5; if (cfg.master > 100) cfg.master = 100; if (cfg.master < 0) cfg.master = 0;
        audio_set_master(cfg.master); config_save_soon(); sprintf(m, "VOZ: MASTER %d%%", cfg.master); msg(m, 1.5); break;
    case C_REP: cfg.repeat = !cfg.repeat; config_save_soon(); msg(cfg.repeat ? "VOZ: REPEAT ON" : "VOZ: REPEAT OFF", 1.5); break;
    case C_MUTE: muted = true; msg("VOZ: MUTE", 2); break;
    case C_UNMUTE: muted = false; msg("VOZ: SOM DE VOLTA", 2); break;
    case C_SOFF: ui_screen(false); break;
    case C_SON: ui_screen(true); msg("VOZ: TELA LIGADA", 1.5); break;
    case C_SHUF: cfg.shuffle = !cfg.shuffle; config_save_soon(); msg(cfg.shuffle ? "VOZ: SHUFFLE ON" : "VOZ: SHUFFLE OFF", 1.5); break;
    default: if (id >= C_PRE1 && id < C_PRE1 + 7) ui_preset(id - C_PRE1);
    }
}

static void listen_start(void)
{
    voice_state = 2;
    duck_target = 0.15f;
    msg("WINAMP OUVINDO... FALE O COMANDO", 6);
    mn->clean(mn_data);
}
static void listen_end(void)
{
    voice_state = 1;
    duck_target = 1.0f;
    if (!mn_wake) afe->enable_wakenet(afe_data);
}

static void detect_task(void *arg)
{
    int64_t listen_until = 0;
    for (;;) {
        afe_fetch_result_t *r = afe->fetch(afe_data);
        if (!r || r->ret_value == ESP_FAIL) continue;
        if (gravando()) {                                   // saida do AFE (o que o detector ouve)
            int ns = r->data_size / 2;
            for (int i = 0; i < ns && rec_na < rec_len; i++) rec_afe[rec_na++] = r->data[i];
            if (rec_na >= rec_len && rec_nm >= rec_len) rec_fase = 2;
        }
        {   // diagnostico: volume que o AFE ve (ja sem a musica) e quanto disso parece fala
            static int64_t tv; static int vad_on, nb; static float vs;
            if (r->vad_state == VAD_SPEECH) vad_on++;
            vs += r->data_volume; nb++;
            if (now_ms() - tv > 3000) { ESP_LOGI(TAG, "afe: fala em %d de %d blocos", vad_on, nb); (void)vs;
                vad_on = nb = 0; vs = 0; tv = now_ms(); }
        }
        if (!mn_wake && voice_state == 1 && r->wakeup_state == WAKENET_DETECTED) {
            afe->disable_wakenet(afe_data);
            listen_start(); listen_until = now_ms() + 6000;
            continue;
        }
        if (voice_state != 2 && !mn_wake) continue;
        // modo "Winamp": o MultiNet so roda quando ha fala (ou ate 2 s depois), para poupar o processador
        static int64_t falou; static bool parado;
        if (r->vad_state == VAD_SPEECH) falou = now_ms();
        if (mn_wake && voice_state != 2 && now_ms() - falou > 2000) {
            if (!parado) { mn->clean(mn_data); parado = true; }
            continue;
        }
        parado = false;
        esp_mn_state_t st = mn->detect(mn_data, r->data);
        if (st == ESP_MN_STATE_DETECTED) {
            esp_mn_results_t *res = mn->get_results(mn_data);
            int id = res->num > 0 ? res->command_id[0] : -1;
            ESP_LOGI(TAG, "reconhecido id=%d '%s' prob=%.2f", id, res->string, res->num > 0 ? res->prob[0] : 0);
            if (id == C_WAKE) { listen_start(); listen_until = now_ms() + 6000; continue; }
            if (voice_state == 2) { act(id); listen_end(); }
            mn->clean(mn_data);
        } else if (st == ESP_MN_STATE_TIMEOUT) {
            mn->clean(mn_data);
        }
        if (voice_state == 2 && now_ms() > listen_until) { msg("VOZ: NAO ENTENDI", 1.5); listen_end(); mn->clean(mn_data); }
    }
}

// diagnostico: uso de CPU por tarefa a cada 10 s (so as que passam de 2%)
static void cpu_task(void *arg)
{
    static TaskStatus_t a[40]; static struct { TaskHandle_t h; uint32_t t; } prev[40]; int np = 0; uint32_t ptot = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(10000));
        uint32_t tot; int n = uxTaskGetSystemState(a, 40, &tot);
        uint32_t dt = tot - ptot; if (!ptot || !dt) { ptot = tot; goto guarda; }
        char line[256]; int o = 0;
        for (int i = 0; i < n; i++) {
            uint32_t was = 0; for (int j = 0; j < np; j++) if (prev[j].h == a[i].xHandle) was = prev[j].t;
            int pct = (int)((uint64_t)(a[i].ulRunTimeCounter - was) * 100 / dt);   // % de um nucleo
            if (pct >= 2 && o < 220) o += snprintf(line + o, sizeof line - o, " %s=%d%%", a[i].pcTaskName, pct);
        }
        static uint32_t eng0;
        uint32_t eng = som_engasgos;
        ESP_LOGI(TAG, "cpu:%s | som: %u engasgos em 10 s (pior %u ms)", line, (unsigned)(eng - eng0), (unsigned)som_pior_ms);
        eng0 = eng; som_pior_ms = 0;
        ptot = tot;
    guarda:
        np = n; for (int i = 0; i < n; i++) { prev[i].h = a[i].xHandle; prev[i].t = a[i].ulRunTimeCounter; }
    }
}

void voice_start(void)
{
    ESP_LOGI(TAG, "RAM interna livre: %u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    xTaskCreatePinnedToCoreWithCaps(cpu_task, "cpu", 4 * 1024, NULL, 1, NULL, 0, MALLOC_CAP_SPIRAM);
    if (!kern) kern = heap_caps_malloc(sizeof(float) * (PH + 1) * TAPS, MALLOC_CAP_SPIRAM);
    if (!hist) hist = heap_caps_malloc(sizeof(float) * 2 * HMAX, MALLOC_CAP_SPIRAM);
    if (!kern || !hist) { msg("VOZ DESLIGADA: SEM MEMORIA", 4); return; }
    if (!cfg.voz) return;
    size_t livre = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    ESP_LOGI(TAG, "PSRAM livre antes da voz: %u KB (maior bloco %u KB)", (unsigned)(livre / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) / 1024));
    if (livre < 3 * 1024 * 1024) {   // a biblioteca de voz trava em vez de avisar se faltar memoria
        ESP_LOGE(TAG, "pouca PSRAM para a voz: desligada");
        msg("VOZ DESLIGADA: SEM MEMORIA", 4);
        return;
    }
    srmodel_list_t *models = esp_srmodel_init("model");
    if (!models) { ESP_LOGE(TAG, "sem modelos na particao 'model'"); return; }
    mn_wake = !strcmp(cfg.voz_palavra, "WINAMP") || !strcmp(cfg.voz_palavra, "HIWINAMP");
    const char *wkey = !strcmp(cfg.voz_palavra, "ALEXA") ? "alexa" : !strcmp(cfg.voz_palavra, "JARVIS") ? "jarvis" :
                       !strcmp(cfg.voz_palavra, "COMPUTER") ? "computer" : "hiesp";
    afe_config_t *ac = afe_config_init("MR", models, AFE_TYPE_SR, AFE_MODE_LOW_COST);   // microfone + referencia
    if (!ac) return;
    ac->aec_init = true;                      // tira a musica do alto-falante do sinal do microfone
    ac->aec_mode = AEC_MODE_SR_LOW_COST;
    ac->wakenet_mode = DET_MODE_95;           // mais sensivel a palavra de ativacao
    ac->wakenet_init = !mn_wake;
    if (!mn_wake) ac->wakenet_model_name = esp_srmodel_filter(models, ESP_WN_PREFIX, wkey);
    ac->afe_perferred_core = 1;
    ac->afe_perferred_priority = 8;           // acima do reconhecedor, abaixo do decodificador de musica (10)
    ac->afe_ringbuf_size = 80;
    ac->memory_alloc_mode = AFE_MEMORY_ALLOC_MORE_PSRAM;
    afe = esp_afe_handle_from_config(ac);
    afe_data = afe->create_from_config(ac);
    afe_config_free(ac);
    if (!afe_data) { ESP_LOGE(TAG, "AFE nao criou"); return; }

    char *mn_name = esp_srmodel_filter(models, ESP_MN_PREFIX, ESP_MN_ENGLISH);
    mn = esp_mn_handle_from_name(mn_name);
    mn_data = mn ? mn->create(mn_name, 6000) : NULL;
    if (!mn_data) { ESP_LOGE(TAG, "MultiNet nao criou"); msg("VOZ DESLIGADA: ERRO NO MODELO", 4); return; }
    esp_mn_commands_alloc(mn, mn_data);
    esp_mn_commands_clear();
    for (unsigned i = 0; i < sizeof CMDS / sizeof CMDS[0]; i++) esp_mn_commands_add(CMDS[i].id, CMDS[i].txt);
    if (mn_wake) {
        esp_mn_commands_add(C_WAKE, "winamp");
        esp_mn_commands_add(C_WAKE, "hi winamp");
    }
    esp_mn_error_t *err = esp_mn_commands_update();
    if (err && err->num) ESP_LOGW(TAG, "%d comandos nao aceitos", err->num);
    mn->print_active_speech_commands(mn_data);
    voice_state = 1;
    // pilhas na PSRAM: a RAM interna fica para a tela, o audio e o WiFi
    BaseType_t t1 = xTaskCreatePinnedToCoreWithCaps(feed_task, "vozin", 6 * 1024, NULL, 5, NULL, 0, MALLOC_CAP_SPIRAM);
    BaseType_t t2 = xTaskCreatePinnedToCoreWithCaps(detect_task, "vozdet", 12 * 1024, NULL, 6, NULL, 1, MALLOC_CAP_SPIRAM);
    if (t1 != pdPASS || t2 != pdPASS) { ESP_LOGE(TAG, "nao criou as tarefas da voz (%d %d)", t1, t2); msg("VOZ DESLIGADA: SEM MEMORIA", 4); }
    msg(mn_wake ? "VOZ PRONTA: DIGA HI WINAMP" : !strcmp(wkey, "hiesp") ? "VOZ PRONTA: DIGA HI ESP" :
        !strcmp(wkey, "alexa") ? "VOZ PRONTA: DIGA ALEXA" : !strcmp(wkey, "jarvis") ? "VOZ PRONTA: DIGA JARVIS" : "VOZ PRONTA: DIGA COMPUTER", 4);
    if (cfg.voz_gravar > 0) {
        rec_len = cfg.voz_gravar * 16000;
        rec_mic = heap_caps_malloc(rec_len * 2, MALLOC_CAP_SPIRAM);
        rec_afe = heap_caps_malloc(rec_len * 2, MALLOC_CAP_SPIRAM);
        if (rec_mic && rec_afe) { rec_ini = now_ms() + 12000; rec_fase = 1; }   // comeca 12 s depois do boot
    }
    ESP_LOGI(TAG, "voz pronta: palavra %s; PSRAM livre agora %u KB, RAM interna %u KB", mn_wake ? "WINAMP (multinet)" : wkey,
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
}
