/* Guest-side LVGL config — single source of truth baked into
 * liblvgl_guest.a (built once via cmake/lvgl_guest.cmake using wasi-sdk).
 *
 * All LVGL guest apps link the same .a, so config knobs that vary per-app
 * (heap size, asset bindings) live in libvy_lvgl_guest.a's runtime layer
 * rather than here.
 *
 * Phase 2a scope: build the lib clean with SW renderer ON (no REMOTE mode
 * exercised yet). Phase 2b flips LV_USE_DRAW_SW to 0 and adds the
 * REMOTE-mode patch via a shadow-tree copy.
 */
#ifndef LV_CONF_H
#define LV_CONF_H

#define LV_COLOR_DEPTH              32

/* LV_STDLIB_BUILTIN: let LVGL's stock lv_mem_core_builtin.c own the heap.
 * It allocates a single static buffer of LV_MEM_SIZE bytes and feeds it to
 * lv_tlsf — same TLSF impl we used to wrap by hand, just without us
 * shimming lv_mem_init / lv_malloc_core / etc.
 *
 * Why BUILTIN over CUSTOM: lv_tlsf_add_pool rejects any pool whose size
 * exceeds `1 << ceil(log2(LV_MEM_SIZE + LV_MEM_POOL_EXPAND_SIZE))` and on
 * rejection drops into wasi-sdk's printf, which costs ~tens-of-millions of
 * wasm ops before returning 0. With CUSTOM we hit that path every time we
 * passed a pool larger than LV_MEM_SIZE; with BUILTIN the pool *is*
 * LV_MEM_SIZE so the bound check always passes.
 *
 * STRING + SPRINTF stay builtin — they have no per-app sizing knobs. */
/* TEMP probe — back to CUSTOM with LV_MEM_SIZE = 1 MiB to verify the
 * printf-rejection theory: if lv_tlsf_add_pool's bound check passes when
 * pool ≤ LV_MEM_SIZE, the load should succeed cleanly. */
#define LV_USE_STDLIB_MALLOC        LV_STDLIB_CUSTOM
#define LV_USE_STDLIB_STRING        LV_STDLIB_BUILTIN
#define LV_USE_STDLIB_SPRINTF       LV_STDLIB_BUILTIN
#define LV_MEM_SIZE                 (1024u * 1024u)
#define LV_MEM_POOL_EXPAND_SIZE     0

#define LV_USE_OS                   LV_OS_NONE

/* Phase 4a: SW renderer off. The guest registers a custom lv_draw_unit_t
 * that claims every task and lowers to the IR stream. */
#define LV_USE_DRAW_SW              0
#define LV_DRAW_SW_DRAW_UNIT_CNT    1
#define LV_USE_DRAW_SW_ASM          LV_DRAW_SW_ASM_NONE
#define LV_USE_DRAW_SW_COMPLEX_GRADIENTS 0

#define LV_TICK_CUSTOM              0
#define LV_DEF_REFR_PERIOD          8

#define LV_USE_THEME_SIMPLE  0
#define LV_USE_THEME_DEFAULT 1
#define LV_USE_THEME_BASIC   0
#define LV_USE_THEME_MONO    0

#define LV_USE_VECTOR_GRAPHIC       0
#define LV_USE_3DTEXTURE            0
#define LV_USE_SVG                  0
#define LV_USE_LOTTIE               0
#define LV_USE_FREETYPE             0
#define LV_USE_THORVG_INTERNAL      0
#define LV_USE_THORVG_EXTERNAL      0
#define LV_USE_BARCODE              0
#define LV_USE_QRCODE               0

#define LV_USE_FS_FATFS             0
#define LV_USE_FS_POSIX             0
#define LV_USE_FS_STDIO             0
#define LV_USE_FS_WIN32             0
#define LV_USE_FS_LITTLEFS          0
#define LV_USE_FS_ARDUINO_ESP_LITTLEFS 0
#define LV_USE_FS_ARDUINO_SD        0
#define LV_USE_FS_UEFI              0
#define LV_USE_FS_MEMFS             0
#define LV_USE_FS_RAWFS             0

#define LV_USE_LIBPNG               0
#define LV_USE_LIBJPEG_TURBO        0
#define LV_USE_TJPGD                0
#define LV_USE_BMP                  0
#define LV_USE_BIN_DECODER          1

#define LV_USE_OBJ_NAME             0
#define LV_USE_OBJ_ID               0
#define LV_USE_LOG                  0

#define LV_USE_FONT_PLACEHOLDER     0

/* No bundled fonts — the guest supplies a host-mediated lv_font_t
 * (see guests/lvgl_smoke/lvgl_smoke.c: vy_host_default_font) whose
 * callbacks syscall the host's gui_font_ttf engine. LVGL needs
 * LV_FONT_DEFAULT to be a non-NULL pointer expression at compile
 * time; we satisfy it with a forward-declared extern symbol the
 * guest links. lv_conf.h is consumed before lv_font.h defines
 * lv_font_t, so we forward-declare the struct tag here. */
/* Enable the macro switches but leave the bundled .c files excluded
 * from the build (cmake/lvgl_guest.cmake). The guest defines its own
 * host-mediated lv_font_montserrat_NN instances at the matching sizes
 * (see lvgl_smoke.c). LVGL's `#if LV_FONT_MONTSERRAT_NN` checks fire,
 * the demo references the symbols, link resolves to our shims. */
#define LV_FONT_MONTSERRAT_14       1
#define LV_FONT_MONTSERRAT_16       1
/* No LV_FONT_MONTSERRAT_18: the matching lv_font_montserrat_18.c is
 * filtered out of liblvgl_guest.a (host-mediated fonts only), and turning
 * the flag on makes lv_demo_widgets.c reference the symbol — breaking
 * the link of any guest that pulls demo_widgets without re-declaring
 * the storage. Each guest that wants 18-pt provides its own
 * VY_HOST_FONT_STORAGE declaration (see lvgl_widget_demo.c).*/
#define LV_FONT_MONTSERRAT_18       1
#define LV_FONT_MONTSERRAT_20       1
#define LV_FONT_MONTSERRAT_24       1
#define LV_FONT_MONTSERRAT_26       1
#define LV_FONT_MONTSERRAT_28       1
#ifndef __ASSEMBLER__
struct _lv_font_t;
extern const struct _lv_font_t vy_host_default_font;
#endif
#define LV_FONT_DEFAULT             (&vy_host_default_font)

/* Widgets demo — drag-test for the IR coverage. Forces ARC / LINE /
 * TRIANGLE / BOX_SHADOW / LAYER paths through the host replay. */
#define LV_USE_DEMO_STRESS          1
#define LV_USE_DEMO_WIDGETS         1
#define LV_USE_DEMO_MUSIC           1
#define LV_USE_DEMO_BENCHMARK       1
#define LV_USE_DEMO_KEYPAD_AND_ENCODER 1
#define LV_USE_DEMO_RENDER          1
#define LV_USE_DEMO_STRESS          1
#define LV_USE_DEMO_VECTOR_GRAPHIC  0
#define LV_USE_DEMO_FLEX_LAYOUT     1
#define LV_USE_DEMO_TRANSFORM       1
#define LV_USE_DEMO_SCROLL          1
#define LV_USE_DEMO_EBIKE           1
#define LV_USE_DEMO_HIGH_RES        1
#define LV_USE_DEMO_SMARTWATCH      1

// #define LV_USE_SYSMON   1
#if LV_USE_SYSMON
  /** Get the idle percentage. E.g. uint32_t my_get_idle(void); */
  #define LV_SYSMON_GET_IDLE lv_os_get_idle_percent
  /** 1: Enable usage of lv_os_get_proc_idle_percent.*/
  #define LV_SYSMON_PROC_IDLE_AVAILABLE 0
  #if LV_SYSMON_PROC_IDLE_AVAILABLE
    /** Get the applications idle percentage.
     * - Requires `LV_USE_OS == LV_OS_PTHREAD` */
    #define LV_SYSMON_GET_PROC_IDLE lv_os_get_proc_idle_percent
  #endif 

  /** 1: Show CPU usage and FPS count.
   *  - Requires `LV_USE_SYSMON = 1` */
  #define LV_USE_PERF_MONITOR 1
  #if LV_USE_PERF_MONITOR
    #define LV_USE_PERF_MONITOR_POS LV_ALIGN_BOTTOM_RIGHT
    /** 0: Displays performance data on the screen; 1: Prints performance data using log. */
    #define LV_USE_PERF_MONITOR_LOG_MODE 0
  #endif

  /** 1: Show used memory and memory fragmentation.
   *     - Requires `LV_USE_STDLIB_MALLOC = LV_STDLIB_BUILTIN`
   *     - Requires `LV_USE_SYSMON = 1`*/
  #define LV_USE_MEM_MONITOR 0
  #if LV_USE_MEM_MONITOR
    #define LV_USE_MEM_MONITOR_POS LV_ALIGN_BOTTOM_LEFT
  #endif
#endif /*LV_USE_SYSMON*/

/* Tiny TTF API surface — the upstream impl is excluded from the cmake
 * glob (uses stb_truetype which we don't want in the guest). Our
 * wrapper in guests/lvgl_smoke/lvgl_smoke.c provides
 * lv_tiny_ttf_create_data / lv_tiny_ttf_set_size / lv_tiny_ttf_destroy
 * with the host-syscall backend, same exported API. */
#define LV_USE_TINY_TTF             1
#define LV_TINY_TTF_FILE_SUPPORT    0

#endif /* LV_CONF_H */
