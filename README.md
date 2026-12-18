# ESP-PLAYER

Player de MP3 e rádio online com cara de anos 90 — inspirado no Winamp 2 — para a placa
**ES3C28P** (ESP32-S3 com tela touch IPS de 2,8", alto-falante, microfone e microSD).

> **Status: beta.** Funciona no dia a dia; o case 3D ainda está sendo desenhado.

![Telas](docs/telas.png)

## O que ele faz

- **MP3 do cartão microSD**: playlist com milhares de faixas, tags ID3 (v1/v2.2/v2.3/v2.4),
  navegação por pastas (Artista → Álbum → Faixa) com linhas grandes para o dedo,
  shuffle, repeat, retoma a música e a posição ao ligar.
- **Rádio pela internet (WiFi)**: lista de favoritas em `.m3u`, globo com as estações,
  "Mais ouvidas" do Brasil pelo [radio-browser.info](https://www.radio-browser.info),
  MP3 e AAC/AAC+, título da música (ICY), https com volta para http.
- **Skins clássicas do Winamp 2 (`.wsz`)**: é só copiar para `/SKINS` no cartão.
- **Equalizador de 10 bandas** com presets, espectro/osciloscópio, nivelador automático de volume.
- **Comandos de voz** (em inglês) depois de "Hi E-S-P": play, pause, next, previous,
  volume up/down, equalizer one…seven, mute, screen off/on e outros — com cancelamento de eco
  (com a música alta, fale mais perto do microfone).
- **Feito para dedo**: tolerância de toque, lupa 3x para toques ambíguos e **calibração do toque**
  (letra **A** da barrinha O A I D V).
- **Tudo configurável** num `CONFIG.TXT` comentado na raiz do cartão.

## Hardware

| Item | Detalhe |
|---|---|
| Placa | ES3C28P (ESP32-S3 N16R8: 16 MB flash, 8 MB PSRAM octal) — [lcdwiki](https://www.lcdwiki.com/2.8inch_ESP32-S3_Display) |
| Tela | 2,8" IPS 240×320 ILI9341V + toque capacitivo FT6336 |
| Áudio | codec ES8311 + amplificador FM8002E (1,5 W / 8 Ω), microfone MEMS |
| Alto-falante | 8 Ω 2 W de caixinha, conector 1,25 mm 2 pinos |
| Botão (opcional) | entre IO21 e IO14 (o conector não tem GND; o IO14 vira o "terra") |

O modelo 3D da placa com todos os conectores (STL, conferido na placa real) está em [`case/`](case/), para quem quiser desenhar o próprio case.

![Placa](docs/placa_vistas.png)

## Gravar o firmware

Baixe o `.bin` da página [Releases](../../releases) e grave **no endereço 0x0**
(o arquivo já tem tudo: bootloader, tabela de partições, programa e modelos de voz).

**Pelo navegador (Chrome/Edge), sem instalar nada:**
1. Abra o [ESP Tool](https://espressif.github.io/esptool-js/) e clique **Connect** (escolha a porta da placa).
2. Em **Flash Address** coloque `0x0`, escolha o `.bin` e clique **Program**.
3. Quando terminar, aperte **RESET** na placa.

**Pelo terminal (Python):**
```
pip install esptool
python -m esptool --chip esp32s3 -p COM5 -b 921600 write_flash 0x0 esp-player-vX.Y.bin
```
Troque `COM5` pela porta da sua placa. Se não conectar: segure **BOOT**, aperte e solte **RESET**,
solte **BOOT** e tente de novo.

> Dica: antes da primeira gravação, faça um backup do firmware de fábrica:
> `python -m esptool --chip esp32s3 -p COM5 -b 921600 read_flash 0 0x1000000 es3c28p_original.bin`

## Preparar o cartão microSD

Formate em **FAT32** e copie a pasta [`cartao/`](cartao/) para a raiz:

```
CONFIG.TXT          configuracoes (comentadas, editaveis no PC)
MUSICAS/            seus MP3: Artista/Album/faixa.mp3
RADIOS/radios.m3u   radios favoritas
SKINS/              skins .wsz (opcional)
```

No `CONFIG.TXT`, coloque o nome e a senha da sua rede WiFi (2,4 GHz) em `SSID=` e `SENHA=`
para usar o rádio. Todo o resto já vem com valores bons.

## Uso rápido

- **Tela principal**: toque no **PL** para a playlist; arraste para o lado para trocar de tela.
- **Barrinha O A I D V**: **O** skins · **A** calibrar o toque · **I** informação da faixa ·
  **D** rádio · **V** visualização.
- **Playlist**: **PASTAS** (ou **LIST OPTS** nas skins) alterna entre a lista e as pastas;
  a barra lateral pula direto para qualquer ponto da lista.
- **Voz**: diga "Hi E-S-P" (soletrado em inglês: *rai i-es-pi*), espere a música abaixar e diga
  o comando. A lista completa está no `CONFIG.TXT`.

## Compilar

Requer [ESP-IDF **v5.3.2**](https://docs.espressif.com/projects/esp-idf/en/v5.3.2/esp32s3/get-started/).
A biblioteca de voz ([esp-sr](https://github.com/espressif/esp-sr) 2.0.0) é baixada sozinha
do registro da Espressif no primeiro build.

```
idf.py set-target esp32s3
idf.py build
```

Para gerar um `.bin` único para gravar em 0x0:
```
esptool.py --chip esp32s3 merge_bin -o esp-player.bin --flash_mode dio --flash_freq 80m --flash_size 16MB \
  0x0 build/bootloader/bootloader.bin 0x8000 build/partition_table/partition-table.bin \
  0x10000 build/esp-player.bin 0x610000 build/srmodels/srmodels.bin
```
> A flash desta placa **não aceita modo QIO** — use sempre `--flash_mode dio`.

## Créditos

- [ESP-IDF](https://github.com/espressif/esp-idf) e [esp_codec_dev](https://github.com/espressif/esp-adf/tree/master/components/esp_codec_dev) — Espressif (Apache-2.0)
- [ESP-SR](https://github.com/espressif/esp-sr) — reconhecimento de voz da Espressif (licença própria: uso em chips Espressif)
- [minimp3](https://github.com/lieff/minimp3) — lieff (CC0)
- Decodificador HE-AAC [Helix](https://github.com/pschatzmann/arduino-libhelix) — RealNetworks (RPSL), via pschatzmann (GPL-3.0)
- [cJSON](https://github.com/DaveGamble/cJSON) — Dave Gamble (MIT)
- Rádios: [radio-browser.info](https://www.radio-browser.info) (lista comunitária e aberta)
- Visual inspirado no **Winamp 2** (Nullsoft). Winamp é marca dos seus donos; este projeto não tem
  relação com eles e **não inclui** skins nem arte do Winamp.

## Licença

[GPL-3.0](LICENSE). Os componentes de terceiros mantêm as suas licenças (veja Créditos).
O decodificador AAC pode estar sujeito a licenciamento de patentes para uso comercial.
