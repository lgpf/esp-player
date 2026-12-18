// ESP-PLAYER - player de MP3 e radio estilo anos 90 para ESP32-S3 (placa ES3C28P)
#include <string.h>
#include "app.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "esp_heap_caps.h"

static void ui_task(void *arg)
{
    for (;;) {
        int64_t t0 = now_ms();
        ui_frame();
        int dt = now_ms() - t0;
        vTaskDelay(pdMS_TO_TICKS(dt < 40 ? 40 - dt : 1));    // 25 quadros/s: sobra CPU para audio e voz
    }
}

void app_main(void)
{
    bool sd = sd_mount();
    config_load();                      // sem cartao fica com os padroes
    button_init();                      // depois da config: BOTAO_TERRA
    lcd_init();
    touch_init();
    audio_init();
    ui_init();
    if (sd) {
        char p[PATHLEN];
        snprintf(p, sizeof p, "/sd%s", cfg.pasta);
        playlist_scan(p);
        if (!ntracks) playlist_scan("/sd");
    } else {
        playlist_scan("/sd/nada");
        msg("CARTAO MICROSD NAO ENCONTRADO", 600);
    }
    player_start();
    voice_start();
    if (ntracks) {
        int pos = 0, idx = cfg.ao_ligar_continuar ? state_restore(&pos) : -1;
        if (idx >= 0) {                        // continua de onde parou
            if (pos > 2) P.seek_req = pos - 2;
            player_play(idx);
        } else if (!cfg.ao_ligar_continuar) player_play(0);   // AO_LIGAR=TUDO: toca do inicio
        // CONTINUAR sem estado salvo (cartao novo): nao toca nada, a lista abre no inicio

    }
    if (xTaskCreatePinnedToCore(ui_task, "ui", 12 * 1024, NULL, 5, NULL, 0) != pdPASS) {
        ESP_LOGE("main", "sem RAM interna para a tela: tentando na PSRAM");
        xTaskCreatePinnedToCoreWithCaps(ui_task, "ui", 12 * 1024, NULL, 5, NULL, 0, MALLOC_CAP_SPIRAM);
    }
}
