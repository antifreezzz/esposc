# Ядро синта, чистый C. Хост-сборка (host/) берёт исходники напрямую и этот файл не читает.
idf_component_register(SRCS "acid_osc.c" "acid_env.c" "acid_filter.c"
                            "acid_synth.c" "acid_lid.c" "acid_console.c" "acid_engine.c" "acid_voice.c" "acid_shape.c" "acid_router.c" "acid_sched.c" "acid_pcm.c" "acid_kick.c"
                            "acid_noise.c" "acid_drums.c" "acid_midi.c" "acid_fx.c" "acid_reverb.c" "acid_clock.c" "acid_tonal.c" "acid_seq.c" "acid_mem.c" "acid_demo.c" "acid_demo_song.c" "acid_metal_song.c" "acid_stress_song.c" "acid_bank.c" "acid_cym.c" "acid_perc.c" "acid_drive.c" "acid_link.c" "acid_custom.c" "acid_scene.c" "acid_beat.c" "acid_drummer.c" "acid_petri.c" "acid_petri_tables.c" "acid_mod.c" "acid_dseq.c" "acid_draw.c" "acid_draw_page.c" "acid_wt.c" "acid_wt_engine.c" "acid_poly_va.c" "acid_poly_ep.c" "acid_rec.c"
                       INCLUDE_DIRS "include"
                       LDFRAGMENTS "linker.lf"
                       REQUIRES plaits panel_link
                       PRIV_REQUIRES heap)
# Быстрая математика: деления на константы и обратные величины без ловушек и errno. Арифметика та же,
# младшие биты могут разойтись (плата и ПК уже расходятся из-за libm).
target_compile_options(${COMPONENT_LIB} PRIVATE -freciprocal-math -fno-math-errno -fno-trapping-math)
# -O3 в основном для флэша. В IRAM с -O3 оставляем только mix_voices_impl и планировщик.
# Остальные модули из linker.lf (fx, reverb, drums, kick, noise, cym, bank, perc) остаются -O2:
# -O3 раздул бы их в IRAM на ~18 КБ и отнял внутреннюю кучу у Wi-Fi/OTA (замер 2a: perc +6.3 КБ, cym +3.9,
# reverb +5.8, fx +1.8). Замер с -O3: stress mean 1678 -> 1452 мкс, но куча internal 53 -> 37 КБ.
set(ACID_O3_SRCS acid_synth.c acid_engine.c acid_voice.c acid_shape.c acid_router.c acid_sched.c acid_drive.c acid_mod.c
                  acid_wt_engine.c acid_poly_va.c acid_poly_ep.c)
set_source_files_properties(${ACID_O3_SRCS} PROPERTIES COMPILE_OPTIONS "-O3")
# Стенд замеров: разбивка рендера по участкам (acid_prof.h).
if(ESPOSC_STRESS OR ESPOSC_SEQ_BENCH)
    target_compile_definitions(${COMPONENT_LIB} PUBLIC ACID_PROFILE)
endif()
