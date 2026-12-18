// Skins classicas do Winamp 2.x (.wsz = zip com BMPs) lidas do cartao.
#pragma once
#include <stdint.h>
#include <stdbool.h>

typedef struct { int w, h; uint16_t *px; } img_t;   // RGB565 com bytes trocados (como o framebuffer)

typedef struct {
    img_t main, titlebar, cbuttons, text, numbers, nums_ex, posbar, volume, balance,
          shufrep, monoster, playpaus, eqmain, pledit;
    uint32_t vc[24];                  // viscolor.txt (RGB)
    uint32_t pl_normal, pl_current, pl_normalbg, pl_selbg;   // pledit.txt
    uint16_t eqline[19];              // cores da curva do EQ (eqmain.bmp, coluna 115)
    bool has_eqline;
} wsz_t;

extern wsz_t WZ;
bool wsz_load(const char *path, char *err, int errmax);
void wsz_free(void);
