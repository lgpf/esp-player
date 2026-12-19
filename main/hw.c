// Hardware da ES3C28P: LCD ILI9341V (SPI), toque FT6336G (I2C), microSD (SDIO),
// audio ES8311 + amplificador (I2S), luz de fundo, botao no IO21, sono profundo.
#include <math.h>
#include <string.h>
#include "app.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_sleep.h"
#include "esp_heap_caps.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "driver/ledc.h"
#include "driver/sdmmc_host.h"
#include "driver/rtc_io.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_rom_sys.h"

static const char *TAG = "hw";

// ---- pinos (LCDwiki ES3C28P) ----
#define PIN_LCD_CS   10
#define PIN_LCD_DC   46
#define PIN_LCD_SCK  12
#define PIN_LCD_MOSI 11
#define PIN_LCD_MISO 13
#define PIN_LCD_BL   45
#define PIN_I2C_SDA  16
#define PIN_I2C_SCL  15
#define PIN_TP_RST   18
#define PIN_TP_INT   17
#define PIN_PA_EN    1     // baixo = liga
#define PIN_MCLK     4
#define PIN_BCLK     5
#define PIN_DOUT     8
#define PIN_LRCK     7
#define PIN_DIN      6
#define PIN_SD_CLK   38
#define PIN_SD_CMD   40
#define PIN_SD_D0    39
#define PIN_SD_D1    41
#define PIN_SD_D2    48
#define PIN_SD_D3    47
#define PIN_BUTTON   21

uint16_t *fb;
char hwinfo[4][48];
int64_t now_ms(void) { return esp_timer_get_time() / 1000; }

// =========================== LCD ===========================
static spi_device_handle_t lcd;
#define LINES 24
static uint16_t *dma[2];

static void lcd_cmd(uint8_t c, const uint8_t *d, int n)
{
    spi_transaction_t t = {0};
    gpio_set_level(PIN_LCD_DC, 0);
    t.length = 8; t.tx_buffer = &c;
    spi_device_polling_transmit(lcd, &t);
    if (n) {
        gpio_set_level(PIN_LCD_DC, 1);
        memset(&t, 0, sizeof t);
        t.length = 8 * n; t.tx_buffer = d;
        spi_device_polling_transmit(lcd, &t);
    }
}

void lcd_backlight(int pct)
{
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, pct * 255 / 100);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

void lcd_init(void)
{
    gpio_config_t io = { .pin_bit_mask = 1ULL << PIN_LCD_DC, .mode = GPIO_MODE_OUTPUT };
    gpio_config(&io);

    ledc_timer_config_t tc = { .speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = LEDC_TIMER_8_BIT,
                               .timer_num = LEDC_TIMER_0, .freq_hz = 5000, .clk_cfg = LEDC_AUTO_CLK };
    ledc_timer_config(&tc);
    ledc_channel_config_t cc = { .gpio_num = PIN_LCD_BL, .speed_mode = LEDC_LOW_SPEED_MODE,
                                 .channel = LEDC_CHANNEL_0, .timer_sel = LEDC_TIMER_0, .duty = 0 };
    ledc_channel_config(&cc);

    spi_bus_config_t bus = { .sclk_io_num = PIN_LCD_SCK, .mosi_io_num = PIN_LCD_MOSI, .miso_io_num = PIN_LCD_MISO,
                             .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = W * LINES * 2 + 16 };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));
    spi_device_interface_config_t dev = { .clock_speed_hz = 40 * 1000 * 1000, .mode = 0,
                                          .spics_io_num = PIN_LCD_CS, .queue_size = 4 };
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &dev, &lcd));
    for (int i = 0; i < 2; i++) dma[i] = heap_caps_malloc(W * LINES * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    fb = heap_caps_calloc(W * H, 2, MALLOC_CAP_SPIRAM);

    // sequencia de inicializacao ILI9341 (reset em comum com o EN do ESP32)
    lcd_cmd(0x01, NULL, 0); vTaskDelay(pdMS_TO_TICKS(150));
    static const struct { uint8_t c, n, d[15]; } init[] = {
        {0xEF, 3, {0x03, 0x80, 0x02}},
        {0xCF, 3, {0x00, 0xC1, 0x30}},
        {0xED, 4, {0x64, 0x03, 0x12, 0x81}},
        {0xE8, 3, {0x85, 0x00, 0x78}},
        {0xCB, 5, {0x39, 0x2C, 0x00, 0x34, 0x02}},
        {0xF7, 1, {0x20}},
        {0xEA, 2, {0x00, 0x00}},
        {0xC0, 1, {0x23}},
        {0xC1, 1, {0x10}},
        {0xC5, 2, {0x3E, 0x28}},
        {0xC7, 1, {0x86}},
        {0x3A, 1, {0x55}},
        {0xB1, 2, {0x00, 0x18}},
        {0xB6, 3, {0x08, 0x82, 0x27}},
        {0xF2, 1, {0x00}},
        {0x26, 1, {0x01}},
        {0xE0, 15, {0x0F,0x31,0x2B,0x0C,0x0E,0x08,0x4E,0xF1,0x37,0x07,0x10,0x03,0x0E,0x09,0x00}},
        {0xE1, 15, {0x00,0x0E,0x14,0x03,0x11,0x07,0x31,0xC1,0x48,0x08,0x0F,0x0C,0x31,0x36,0x0F}},
    };
    for (int i = 0; i < sizeof init / sizeof init[0]; i++) lcd_cmd(init[i].c, init[i].d, init[i].n);
    // paisagem 320x240: a rotacao vem do CONFIG.TXT
    uint8_t mad = ((cfg.rotacao ? 0xE0 : 0x20) ^ (cfg.espelhar ? 0x40 : 0x00)) | (cfg.bgr ? 0x08 : 0x00);
    lcd_cmd(0x36, &mad, 1);
    lcd_cmd(cfg.inverter_cores ? 0x21 : 0x20, NULL, 0);
    lcd_cmd(0x11, NULL, 0); vTaskDelay(pdMS_TO_TICKS(120));
    lcd_cmd(0x29, NULL, 0);
    lcd_flush();
    lcd_backlight(cfg.brilho);
}

void lcd_flush(void)
{
    uint8_t ca[4] = {0, 0, (W - 1) >> 8, (W - 1) & 0xFF};
    uint8_t ra[4] = {0, 0, (H - 1) >> 8, (H - 1) & 0xFF};
    lcd_cmd(0x2A, ca, 4);
    lcd_cmd(0x2B, ra, 4);
    lcd_cmd(0x2C, NULL, 0);
    gpio_set_level(PIN_LCD_DC, 1);
    static spi_transaction_t t[2];
    int pending = 0;
    for (int y = 0, k = 0; y < H; y += LINES, k ^= 1) {
        if (pending == 2) { spi_transaction_t *r; spi_device_get_trans_result(lcd, &r, portMAX_DELAY); pending--; }
        memcpy(dma[k], fb + y * W, W * LINES * 2);
        memset(&t[k], 0, sizeof t[k]);
        t[k].length = W * LINES * 16; t[k].tx_buffer = dma[k];
        spi_device_queue_trans(lcd, &t[k], portMAX_DELAY);
        pending++;
    }
    while (pending--) { spi_transaction_t *r; spi_device_get_trans_result(lcd, &r, portMAX_DELAY); }
}

// =========================== I2C / toque ===========================
static i2c_master_bus_handle_t i2c_bus;
static i2c_master_dev_handle_t tp;
static bool tp_ok;

static void i2c_init(void)
{
    if (i2c_bus) return;
    i2c_master_bus_config_t bc = { .i2c_port = I2C_NUM_0, .sda_io_num = PIN_I2C_SDA, .scl_io_num = PIN_I2C_SCL,
                                   .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7,
                                   .flags.enable_internal_pullup = true };
    ESP_ERROR_CHECK(i2c_new_master_bus(&bc, &i2c_bus));
    // varredura para o diagnostico
    char *p = hwinfo[0]; p += sprintf(p, "I2C:");
    for (int a = 8; a < 0x78 && p < hwinfo[0] + 40; a++)
        if (i2c_master_probe(i2c_bus, a, 20) == ESP_OK) p += sprintf(p, " %02X", a);
    ESP_LOGI(TAG, "%s", hwinfo[0]);
}

void touch_init(void)
{
    gpio_config_t io = { .pin_bit_mask = 1ULL << PIN_TP_RST, .mode = GPIO_MODE_OUTPUT };
    gpio_config(&io);
    gpio_set_level(PIN_TP_RST, 0); vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PIN_TP_RST, 1); vTaskDelay(pdMS_TO_TICKS(300));
    i2c_init();
    i2c_device_config_t dc = { .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = 0x38, .scl_speed_hz = 400000 };
    tp_ok = i2c_master_bus_add_device(i2c_bus, &dc, &tp) == ESP_OK && i2c_master_probe(i2c_bus, 0x38, 50) == ESP_OK;
    strcpy(hwinfo[3], tp_ok ? "TOQUE: FT6336 OK" : "TOQUE: NAO RESPONDE (0X38)");
}

bool touch_raw;
bool touch_read(int *x, int *y)
{
    if (!tp_ok) return false;
    uint8_t reg = 0x02, d[5];
    if (i2c_master_transmit_receive(tp, &reg, 1, d, 5, 30) != ESP_OK) return false;
    if ((d[0] & 0x0F) == 0) return false;
    int tx = ((d[1] & 0x0F) << 8) | d[2];      // nativo retrato 240 x 320
    int ty = ((d[3] & 0x0F) << 8) | d[4];
    int sx, sy;
    if (cfg.rotacao == 0) { sx = ty; sy = tx; }
    else                  { sx = 319 - ty; sy = 239 - tx; }
    if (cfg.toque_inv_x) sx = 319 - sx;
    if (cfg.toque_inv_y) sy = 239 - sy;
    if (cfg.toque_cal_ok && !touch_raw) {           // corrige o desvio medido na calibracao
        sx = (int)lroundf(cfg.toque_cal[0] * sx + cfg.toque_cal[1]);
        sy = (int)lroundf(cfg.toque_cal[2] * sy + cfg.toque_cal[3]);
    }
    if (sx < 0) sx = 0; if (sx > 319) sx = 319;
    if (sy < 0) sy = 0; if (sy > 239) sy = 239;
    *x = sx; *y = sy;
    return true;
}

// =========================== microSD ===========================
bool sd_mount(void)
{
    esp_vfs_fat_sdmmc_mount_config_t mc = { .format_if_mount_failed = false, .max_files = 6, .allocation_unit_size = 16 * 1024 };
    sdmmc_card_t *card;
    for (int width = 4; width >= 1; width -= 3) {
        sdmmc_host_t host = SDMMC_HOST_DEFAULT();
        host.max_freq_khz = SDMMC_FREQ_DEFAULT;   // 20 MHz: sobra para MP3 e e mais tolerante
        sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
        slot.width = width;
        slot.clk = PIN_SD_CLK; slot.cmd = PIN_SD_CMD; slot.d0 = PIN_SD_D0;
        if (width == 4) { slot.d1 = PIN_SD_D1; slot.d2 = PIN_SD_D2; slot.d3 = PIN_SD_D3; }
        slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
        esp_err_t e = esp_vfs_fat_sdmmc_mount("/sd", &host, &slot, &mc, &card);
        if (e == ESP_OK) {
            snprintf(hwinfo[1], 48, "SD: %lluMB %d BITS", ((uint64_t)card->csd.capacity) * card->csd.sector_size / (1024 * 1024), width);
            return true;
        }
        ESP_LOGW(TAG, "SD %d bits: %s", width, esp_err_to_name(e));
        snprintf(hwinfo[1], 48, "SD: ERRO %s", esp_err_to_name(e));
    }
    return false;
}

// =========================== audio ===========================
static i2s_chan_handle_t i2s_tx, i2s_rx;
static SemaphoreHandle_t aud_lock;
static esp_codec_dev_handle_t codec;
static int cur_rate, cur_ch;

// contador de engasgos: o DMA da saida avisa quando todos os blocos ja tocaram e nada novo chegou
static volatile uint32_t tx_vazio;
static bool tx_seco(i2s_chan_handle_t h, i2s_event_data_t *e, void *u) { tx_vazio++; return false; }
volatile uint32_t som_engasgos, som_pior_ms;

bool audio_init(void)
{
    i2c_init();
    i2s_chan_config_t chc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chc.auto_clear = true;
    chc.dma_frame_num = 512;
    chc.dma_desc_num = 12;            // ~140 ms de folga na saida: um atraso curto da CPU nao vira engasgo
    ESP_ERROR_CHECK(i2s_new_channel(&chc, &i2s_tx, &i2s_rx));   // saida (alto-falante) e entrada (microfone)
    i2s_std_config_t sc = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(44100),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = { .mclk = PIN_MCLK, .bclk = PIN_BCLK, .ws = PIN_LRCK, .dout = PIN_DOUT, .din = PIN_DIN },
    };
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(i2s_tx, &sc));
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(i2s_rx, &sc));
    i2s_event_callbacks_t cb = { .on_send_q_ovf = tx_seco };   // a saida ficou sem dados (engasgo)
    i2s_channel_register_event_callback(i2s_tx, &cb, NULL);
    aud_lock = xSemaphoreCreateMutex();

    audio_codec_i2s_cfg_t ic = { .port = I2S_NUM_0, .tx_handle = i2s_tx, .rx_handle = i2s_rx };
    const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&ic);
    audio_codec_i2c_cfg_t cc = { .port = I2C_NUM_0, .addr = ES8311_CODEC_DEFAULT_ADDR, .bus_handle = i2c_bus };
    const audio_codec_ctrl_if_t *ctrl_if = audio_codec_new_i2c_ctrl(&cc);
    const audio_codec_gpio_if_t *gpio_if = audio_codec_new_gpio();
    es8311_codec_cfg_t ec = { .ctrl_if = ctrl_if, .gpio_if = gpio_if, .codec_mode = ESP_CODEC_DEV_WORK_MODE_BOTH,
                              .pa_pin = PIN_PA_EN, .pa_reverted = true, .use_mclk = true };
    ec.hw_gain.pa_voltage = 5.0;
    ec.hw_gain.codec_dac_voltage = 3.3;
    const audio_codec_if_t *cif = es8311_codec_new(&ec);
    if (!cif) { strcpy(hwinfo[2], "AUDIO: ES8311 NAO RESPONDE"); return false; }
    esp_codec_dev_cfg_t dc = { .dev_type = ESP_CODEC_DEV_TYPE_IN_OUT, .codec_if = cif, .data_if = data_if };
    codec = esp_codec_dev_new(&dc);
    strcpy(hwinfo[2], codec ? "AUDIO: ES8311 OK" : "AUDIO: FALHOU");
    if (codec) audio_set_format(44100, 2);
    return codec != NULL;
}

int audio_set_format(int rate, int ch)
{
    if (!codec) return -1;
    if (rate == cur_rate && ch == cur_ch) return 0;
    xSemaphoreTake(aud_lock, portMAX_DELAY);
    if (cur_rate) esp_codec_dev_close(codec);
    esp_codec_dev_sample_info_t fs = { .bits_per_sample = 16, .channel = 2, .sample_rate = rate };
    int r = esp_codec_dev_open(codec, &fs);
    esp_codec_dev_set_out_vol(codec, cfg.master);
    esp_codec_dev_set_in_gain(codec, cfg.voz_ganho > 42 ? 42 : cfg.voz_ganho);   // maximo do ES8311
    cur_rate = rate; cur_ch = ch;
    xSemaphoreGive(aud_lock);
    return r;
}

static int64_t fim;
void audio_troca(void) { fim = 0; }          // troca de faixa/busca: a pausa e esperada
void audio_write(const int16_t *buf, int frames)
{
    static uint32_t visto;
    uint32_t v = tx_vazio; int64_t t = now_ms();
    if (v != visto) {
        int gap = fim ? (int)(t - fim) : 0;
        if (fim && gap < 1500) {                 // tocando sem pausa e a saida secou: engasgo de verdade
            som_engasgos++;
            if (gap > som_pior_ms) som_pior_ms = gap;
            static int64_t ult; if (t - ult > 1000) { ult = t; ESP_LOGW(TAG, "som: engasgo (%d ms sem dados para a saida)", gap); }
        }
        visto = v;
    }
    if (!codec || esp_codec_dev_write(codec, (void *)buf, frames * 4) != ESP_CODEC_DEV_OK)
        vTaskDelay(pdMS_TO_TICKS(frames * 1000 / (cur_rate ? cur_rate : 44100) + 1));   // sem codec: mantem o ritmo
    fim = now_ms(); visto = tx_vazio;
}

// volume "master" do codec (0-100), separado do volume do player
void audio_set_master(int v)
{
    if (codec) esp_codec_dev_set_out_vol(codec, v);
}

// le o microfone: frames estereo de 16 bits na taxa atual; devolve a taxa (0 se falhou)
int mic_read(int16_t *buf, int frames)
{
    if (!codec || !cur_rate) { vTaskDelay(pdMS_TO_TICKS(20)); return 0; }
    xSemaphoreTake(aud_lock, portMAX_DELAY);
    int rate = cur_rate;
    int r = esp_codec_dev_read(codec, buf, frames * 4);
    xSemaphoreGive(aud_lock);
    return r == ESP_CODEC_DEV_OK ? rate : 0;
}

void audio_pa(bool on) { gpio_set_level(PIN_PA_EN, on ? 0 : 1); }

// =========================== botao / sono ===========================
static bool btn_ignore;
void button_init(void)
{
    // o header IO21/IO14/IO3/IO2 nao tem GND: um dos pinos vira o "terra" do botao (nivel baixo fixo)
    if (cfg.botao_gnd_io >= 0) {
        int g = cfg.botao_gnd_io;
        gpio_hold_dis(g);
        rtc_gpio_deinit(g);
        gpio_config_t og = { .pin_bit_mask = 1ULL << g, .mode = GPIO_MODE_OUTPUT };
        gpio_config(&og);
        gpio_set_level(g, 0);
    }
    // pinos livres do conector (IO2, IO3 e o IO14 quando nao e o terra do botao): entrada com pull-down,
    // nivel definido e sem forcar corrente se encostarem em algo
    uint64_t freem = (1ULL << 2) | (1ULL << 3) | (1ULL << 14);
    if (cfg.botao_gnd_io >= 0) freem &= ~(1ULL << cfg.botao_gnd_io);
    gpio_config_t fz = { .pin_bit_mask = freem, .mode = GPIO_MODE_INPUT, .pull_down_en = 1 };
    gpio_config(&fz);
    rtc_gpio_deinit(PIN_BUTTON);
    gpio_config_t io = { .pin_bit_mask = 1ULL << PIN_BUTTON, .mode = GPIO_MODE_INPUT, .pull_up_en = 1 };
    gpio_config(&io);
    esp_rom_delay_us(50);
    btn_ignore = gpio_get_level(PIN_BUTTON) == 0;   // acordou com o botao ainda apertado
}

int button_poll(void)
{
    static int64_t t0; static bool down, fired;
    bool p = gpio_get_level(PIN_BUTTON) == 0;
    if (btn_ignore) { if (!p) btn_ignore = false; return 0; }
    int64_t t = now_ms();
    if (p && !down) { down = true; fired = false; t0 = t; }
    else if (p && down && !fired && t - t0 > 1000) { fired = true; return 2; }
    else if (!p && down) { down = false; if (!fired && t - t0 > 30) return 1; }
    return 0;
}

void go_sleep(void)
{
    lcd_backlight(0);
    memset(fb, 0, W * H * 2); lcd_flush();
    audio_pa(false);
    while (gpio_get_level(PIN_BUTTON) == 0) vTaskDelay(pdMS_TO_TICKS(20));
    vTaskDelay(pdMS_TO_TICKS(100));
    if (cfg.botao_gnd_io >= 0) {           // mantem o "terra" do botao baixo durante o sono
        gpio_set_level(cfg.botao_gnd_io, 0);
        gpio_hold_en(cfg.botao_gnd_io);
        gpio_deep_sleep_hold_en();
    }
    rtc_gpio_pullup_en(PIN_BUTTON);
    rtc_gpio_pulldown_dis(PIN_BUTTON);
    esp_sleep_enable_ext0_wakeup(PIN_BUTTON, 0);
    esp_deep_sleep_start();
}
