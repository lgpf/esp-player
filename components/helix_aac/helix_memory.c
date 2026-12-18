// alocacao do helix: PSRAM quando houver
#include <stdlib.h>
#include "utils/helix_memory.h"
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
void *helix_malloc(int size) { void *p = heap_caps_malloc(size, MALLOC_CAP_SPIRAM); return p ? p : malloc(size); }
#else
void *helix_malloc(int size) { return malloc(size); }
#endif
void helix_free(void *ptr) { free(ptr); }
