#pragma once
#ifndef VY_GUEST_H
#define VY_GUEST_H

/*
 * vy_guest.h — VayuOS guest SDK
 *
 * The only header a guest app needs to include.
 *
 * Host/guest contract — every guest exposes exactly:
 *   functions  : guest_entry         — called once by kernel after load
 *                event_handler       — called by kernel for each queued event
 *   global     : vy_scbuf_off        — i32 (const), points at the u32
 *                                      holding the syscall-buffer offset.
 *                                      Read by blob_extract.py at build
 *                                      time (baked into the v5 blob
 *                                      header) and by wasm3 / lean-interp
 *                                      at load time (m3_GetGlobal /
 *                                      module-export scan + dereference).
 *
 * All kernel↔guest data flows through the 32-byte buffer at the offset
 * `vy_scbuf_off` resolves to. C guests: vy_guest.h places the buffer at
 * data-segment offset 0 (so vy_scbuf_off = 0). WAT guests: emit a data
 * segment containing the offset and an exported `vy_scbuf_off` global
 * pointing at it (see guests/hello/hello.wat).
 *
 *   Guest→Kernel: fill vy_syscall_buf(), call vy_syscall()
 *   Kernel→Guest: kernel fills buffer, calls event_handler()
 */

#include "sys/syscall/vy_guest_abi.h"
#include "vm/common/vy_app_manifest.h"   /* VY_APP_MANIFEST record + vy_app_type_t */

/* ---- Buffer declaration ----------------------------------------------------
 * One definition per guest binary, allocated in BSS for both wasm32 and RV32.
 * Its linear-memory address is resolved at link time and baked into
 * vy_scbuf_off below; runtimes read that to find the buffer.
 *
 * (Earlier wasm builds carried an explicit
 * __attribute__((section(".data.vy_syscall"))) here to place the buffer at
 * the base of the data segment under --global-base=0. The current cmake
 * uses --global-base=8 and the runtimes resolve the address via the
 * exported vy_scbuf_off global, so the section pin is unnecessary — and
 * costs ~64 bytes of zero-filled data segment in every wasm guest.)
 *
 * Native (host-arch) guests skip this — there is no guest-side static buffer;
 * inst->mem is allocated by the loader and accessed via inst->mem + scbuf_off. */
#if defined(__wasm__) || defined(__riscv)
uint8_t __vy_syscall_buf[VY_SYSCALL_BUF_SIZE];
#endif

static inline void* vy_syscall_buf(void){
  return __vy_syscall_buf;
}

/* ---- syscall-buffer offset probe (wasm32 only) ----------------------------
 * Exported as global "vy_scbuf_off" — part of the host/guest contract.
 * wasm-ld emits this declaration as (a) a data segment containing the
 * literal offset value, and (b) an exported wasm global whose value is
 * the LINEAR-MEMORY ADDRESS of that data segment word. Both blob_extract.py
 * (build time) and the wasm3 / lean-interp loaders (load time) read the
 * global and dereference through linear memory to get the actual offset. */
#if defined(__wasm__)
/* C++ note: a namespace-scope `const` has INTERNAL linkage in C++, which makes
 * wasm-ld's --export-if-defined silently skip the symbol and leaves the host
 * unable to find the syscall buffer (vm_load trap=13 on the first syscall).
 * `extern` restores external linkage; harmless (and idiomatic) in C too. The attributes go on the definition:
 * `used` on the declaration alone is ignored (-Wignored-attributes). */
extern const uint32_t vy_scbuf_off;
__attribute__((visibility("default"), used))
const uint32_t vy_scbuf_off = (uint32_t)(uintptr_t)&__vy_syscall_buf;
#endif

/* ---- App manifest (auto-emitted) ------------------------------------------
 * EVERY guest carries a manifest record, so the app store always has a real
 * name + launch type — there is no generic fallback for a built guest. It is
 * emitted into a `.vy_appmanifest` data segment (vy_app_manifest_rec_t);
 * blob_extract scans it out of the wasm and bakes the fields into the v9 blob
 * header (cap_mask → required_caps); the store reads it back (blob header for
 * AOT, or by scanning the record in a raw .wasm) for naming + launch routing
 * (e.g. app_type=IME → the IME slot, never the launcher).
 *
 * Defaults: app_type GUI, name = the CMake target (the build passes
 * -DVY_APP_DEFAULT_NAME), package "", caps = the baseline (log, timers, GUI,
 * time, random), flagged as an explicit declaration. A capability the user may
 * decline (network, audio, storage, sensors, location) must be declared, or
 * the shell never grants it and its calls fail with a permission error.
 * Override any field by #defining it BEFORE including this header (the
 * CLV3_BUILD_ONLY pattern):
 *     #include "sys/syscall/os_syscall.h"   // for VY_CAP_* (only if setting caps)
 *     #define VY_APP_TYPE     VY_APP_TYPE_IME
 *     #define VY_APP_NAME     "T9 Keyboard"
 *     #define VY_APP_PACKAGE  "com.vy.t9ime"
 *     #define VY_APP_CAPS     VY_CAP_GUI
 *     #define VY_APP_VERSION  VY_APP_VER(1, 4, 2)   // a signed app is never replaced by an older one of it
 *     #include "guests/include/vy_guest.h"
 * `package` is the stable identity (rename-safe).
 *
 * What else the shell shows or does (all optional, 0 = not said):
 *     #define VY_APP_ICON_CP      0xF001                  // a symbol of the shell's font
 *     #define VY_APP_ICON_FG      VY_APP_COLOR_WHITE      // the symbol's colour
 *     #define VY_APP_ICON_BG      VY_APP_COLOR_PURPLE     // the icon's colour
 *     #define VY_APP_API_MIN      1                       // the lowest VY_API_LEVEL it runs on: older systems refuse it
 *     #define VY_APP_GUI_ABI_MIN  4                       // ... the GUI's own number (before there was a level)
 *     #define VY_APP_SHAPES       (VY_APP_SHAPE_RECT | VY_APP_SHAPE_ROUNDED)
 *     #define VY_APP_ORIENT       VY_APP_ORIENT_PORTRAIT
 *     #define VY_APP_OPTIONS      (VY_APP_MF_NO_BACKGROUND | VY_APP_MF_FULLSCREEN) */
#ifndef VY_APP_DEFAULT_NAME
#define VY_APP_DEFAULT_NAME ""              /* build injects -DVY_APP_DEFAULT_NAME="<target>" */
#endif
#ifndef VY_APP_TYPE
#define VY_APP_TYPE    VY_APP_TYPE_GUI
#endif
#ifndef VY_APP_NAME
#define VY_APP_NAME    VY_APP_DEFAULT_NAME
#endif
#ifndef VY_APP_PACKAGE
#define VY_APP_PACKAGE ""
#endif
#ifndef VY_APP_CAPS
#define VY_APP_CAPS    VY_APP_CAPS_BASELINE
#endif
#ifndef VY_APP_VERSION
#define VY_APP_VERSION 0                    /* not said */
#endif
#ifndef VY_APP_FLAGS
#define VY_APP_FLAGS   VY_APP_MF_CAPS_EXPLICIT
#endif
#ifndef VY_APP_OPTIONS
#define VY_APP_OPTIONS 0
#endif
#ifndef VY_APP_ICON_CP
#define VY_APP_ICON_CP 0
#endif
#ifndef VY_APP_ICON_FG
#define VY_APP_ICON_FG VY_APP_COLOR_DEFAULT
#endif
#ifndef VY_APP_ICON_BG
#define VY_APP_ICON_BG VY_APP_COLOR_DEFAULT
#endif
#ifndef VY_APP_API_MIN
#define VY_APP_API_MIN 0
#endif
#ifndef VY_APP_GUI_ABI_MIN
#define VY_APP_GUI_ABI_MIN 0
#endif
#ifndef VY_APP_SHAPES
#define VY_APP_SHAPES 0
#endif
#ifndef VY_APP_ORIENT
#define VY_APP_ORIENT VY_APP_ORIENT_ANY
#endif
/* An app that lays out in dp says so in its manifest (VY_APP_MF_GUI_DP): its
 * build passes -DVY_APP_GUI_DP=1 (cmake/lvgl_guest.cmake for stock LVGL apps,
 * guests/CMakeLists.txt's VY_GUI_DP_APPS for draw-IR apps), its source does
 * not change. A shell that scales guests then draws it at the display's
 * density; any other shell draws it as before. */
#if defined(VY_APP_GUI_DP) && VY_APP_GUI_DP
#define VY_APP__GUI_DP VY_APP_MF_GUI_DP
#else
#define VY_APP__GUI_DP 0
#endif
__attribute__((used, section(".vy_appmanifest")))
static const vy_app_manifest_rec_t __vy_app_manifest = {
  .magic    = VY_APP_MANIFEST_MAGIC,
  .version  = VY_APP_MANIFEST_VERSION,
  .app_type = (uint8_t)(VY_APP_TYPE),
  .flags    = (uint8_t)((VY_APP_FLAGS) | (VY_APP_OPTIONS) | VY_APP__GUI_DP),
  .cap_mask = (VY_APP_CAPS),
  .name     = VY_APP_NAME,
  .package  = VY_APP_PACKAGE,
  .meta     = { .icon_cp = (uint16_t)(VY_APP_ICON_CP), .icon_fg = (uint8_t)(VY_APP_ICON_FG),
                .icon_bg = (uint8_t)(VY_APP_ICON_BG), .gui_abi_min = (uint8_t)(VY_APP_GUI_ABI_MIN),
                .shapes = (uint8_t)(VY_APP_SHAPES), .orient = (uint8_t)(VY_APP_ORIENT),
                .api_min = (uint8_t)(VY_APP_API_MIN) },
  .app_version = (VY_APP_VERSION),
};

/* ---- Guest→Kernel trap mechanism ------------------------------------------
 * Fill vy_syscall_buf() before calling this; the kernel reads the buffer,
 * dispatches, and writes the reply back before returning. */
static inline void vy_syscall(void){
#if defined(__riscv)
  register long _a7 asm("a7") = 0x5946; /* 'VY' */
  asm volatile("ecall" : : "r"(_a7) : "memory");
#elif defined(__wasm__)
  /* Import is exposed to the host as `vy.syscall` — matches the runtime
   * shim (vy__syscall) that w2c2 generates for kernel-side dispatch. */
  __attribute__((import_module("vy"), import_name("syscall")))
  extern void __vy_syscall_import(void);
  __vy_syscall_import();
#endif
}

#endif /* VY_GUEST_H */

/* ── v7 blob assets ───────────────────────────────────────────────────────
 * Mark a BLIT_IMG op's source as a blob ASSET ID (generated VY_ASSET_*
 * constants from <module>.assets.h; files listed via the cmake ASSETS
 * arg).  The asset bytes live in the blob — flash on device, resolved
 * host-side via vy_vm_asset_ptr — and are NOT readable from guest code.
 * Ring emission stays guest-owned; this only stamps the op fields. */
#define VY_GUEST_BLIT_SRC_ASSET(op_ptr, asset_id) do{ \
    (op_ptr)->src_off = (asset_id);                   \
    (op_ptr)->flags  |= 0x02u; /* VY_DRAW_BLIT_FLAG_SRC_ASSET */ \
  }while(0)
