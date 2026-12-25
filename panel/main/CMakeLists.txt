idf_component_register(SRCS "main.c" "display.c" "fonts/bc_15.c" "fonts/bc_17.c" "fonts/bc_22.c" "fonts/bc_32.c" "fonts/bc_58.c" "link.c" "netlog.c" "pstore.c" "sys_cfg.c" "ota_mode.c" "ui.c" "ui_console.c" "ui_lid.c" "ui_custom.c" "ui_mod.c" "ui_grids.c" "ui_seq.c" "ui_dseq.c" "ui_perf.c" "petri_bench.c" "petri_task.c" "ui_petri.c" "ui_draw.c" "ui_bench.c" INCLUDE_DIRS "." LDFRAGMENTS "linker.lf" REQUIRES panel_link petri esp_driver_uart esp_driver_i2c esp_driver_ledc esp_lcd esp_timer esp_driver_gpio esp_driver_gptimer esp_partition nvs_flash app_update esp_wifi esp_netif esp_event esp_http_server lwip)
# Стенд чашки Петри: idf.py -C panel -B panel/build-bench -DPETRI_BENCH=1 ... (свой каталог сборки).
if(PETRI_BENCH)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE PETRI_BENCH)
endif()
# Стенд отклика интерфейса: idf.py -C panel -B panel/build-uibench -DUI_BENCH=1 ... (сам тапает по доку).
if(UI_BENCH)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE UI_BENCH)
endif()

# Автопроход новых окон секвенсора на реальном дисплее, без изменения паттернов.
if(SEQ_UI_BENCH)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE SEQ_UI_BENCH)
endif()
