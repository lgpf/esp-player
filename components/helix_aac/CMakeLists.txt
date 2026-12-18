file(GLOB SRCS "*.c")
idf_component_register(SRCS ${SRCS} INCLUDE_DIRS "." REQUIRES esp_psram heap)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -w -DUSE_DEFAULT_STDLIB)
