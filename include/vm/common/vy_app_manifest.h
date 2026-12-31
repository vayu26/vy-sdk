#ifndef VY_APP_MANIFEST_H
#define VY_APP_MANIFEST_H

/* vy_app_manifest — the embedded app manifest shared by three layers:
 *   - the guest SDK (guests/include/vy_guest.h) emits a record via
 *     VY_APP_MANIFEST(...),
 *   - the build (tools/blob_extract.py) scans it out of the .wasm and bakes the
 *     fields into the AOT blob header (vy_blob_hdr_t v9),
 *   - the app store (kernel/storage/vy_appstore.c) reads it back (from the blob
 *     header for a baked blob, or by scanning this record in a raw .wasm).
 *
 * It is self-contained (only <stdint.h>, attribute-packed) because the guest
 * is compiled by wasi-sdk clang with a different include set than the kernel.
 * blob_extract.py mirrors the layout/constants as a struct.unpack format.
 */

#include <stdint.h>

/* app_type — the ONE launch site a guest is routed to. This is orthogonal to
 * the GUI dispatch kind (clv3/draw/vyr = how it renders) and to exec_mode
 * (interp/AOT = how it runs); app_type is WHERE it launches. */
typedef enum {
  VY_APP_TYPE_GUI      = 0,  /* foreground app — appears in the launcher       */
  VY_APP_TYPE_IME      = 1,  /* system keyboard — IME slot only, never listed  */
  VY_APP_TYPE_SERVICE  = 2,  /* long-running background (no launch site yet)    */
  VY_APP_TYPE_HEADLESS = 3,  /* no UI (no launch site yet)                     */
} vy_app_type_t;

#define VY_APP_MANIFEST_MAGIC    0x4D415956u   /* "VYAM" LE */

/* flags bits */
#define VY_APP_MF_CAPS_EXPLICIT  0x01u   /* cap_mask is the app's exact declaration (SDK
                                          * from vy_ui on); clear = a legacy manifest
                                          * whose cap_mask 0 meant "not declared"      */
#define VY_APP_MF_ICON_ASSET     0x02u   /* v2: its icon is the asset named "icon"      */
#define VY_APP_MF_NO_BACKGROUND  0x04u   /* v2: pause it when it leaves the front (what
                                          * "Default" means for it; the user may say Run) */
#define VY_APP_MF_FULLSCREEN     0x08u   /* v2: it opens fullscreen                     */
#define VY_APP_MF_CHECKED        0x10u   /* v2: it breaks the rules on purpose (a test of
                                          * the sandbox): only an executor that checks
                                          * every access and counts its fuel runs it --
                                          * never the browser's native one (lean there),
                                          * daot's unchecked code, or a TRUSTED blob      */
#define VY_APP_MF_GUI_DP         0x20u   /* v2: it lays out in dp -- its pixel is one of the
                                          * shell's dp, and the host scales what it draws to
                                          * the glass (VY_UI_GUEST_SCALE). The build says it
                                          * for an app (vy_guest.h's VY_APP_GUI_DP); clear:
                                          * framebuffer pixels, as before                 */
/* The SDK's default declaration: LOG | TIMER | GUI | TIME | RAND, the same
 * bits as VY_CAP_BASELINE in sys/syscall/os_syscall.h (self-contained here:
 * guests compile this header without the kernel's). */
#define VY_APP_CAPS_BASELINE     0x00000613u
#define VY_APP_MANIFEST_VERSION  3u   /* v3: app_version after them; v2: the meta fields (were rsvd[8], zero in v1) */
#define VY_APP_MANIFEST_MIN      100u /* a v1 or v2 record: the bytes before app_version */
#define VY_APP_MANIFEST_NAME_MAX 32
#define VY_APP_MANIFEST_PKG_MAX  48

/* v2: what the app tells the shell about itself, in the eight bytes that were
 * rsvd in v1 (a v1 record reads as "nothing said"). */
typedef struct {
  uint16_t icon_cp;      /* its symbol: a codepoint of the shell's symbol font
                          * (FontAwesome, the LV_SYMBOL_* set), 0 = none: a monogram */
  uint8_t  icon_fg;      /* VY_APP_COLOR_*: the symbol's colour (the shell draws white
                          * or near-black, whichever is nearer), 0 = whichever reads
                          * best on the icon's colour                            */
  uint8_t  icon_bg;      /* VY_APP_COLOR_*: the icon's colour, 0 = picked from the name */
  uint8_t  gui_abi_min;  /* the oldest VY_GUI_ABI_VERSION it runs on, 0 = any        */
  uint8_t  shapes;       /* VY_APP_SHAPE_* screens it is made for, 0 = any          */
  uint8_t  orient;       /* VY_APP_ORIENT_*                                         */
  uint8_t  api_min;      /* the oldest VY_API_LEVEL (sys/syscall/os_syscall.h) it runs on, 0 = not said */
} __attribute__((packed)) vy_app_meta_t;   /* 8 bytes */

/* Icon colours: a fixed palette, so a byte names one. */
enum {
  VY_APP_COLOR_DEFAULT = 0, VY_APP_COLOR_RED, VY_APP_COLOR_ORANGE, VY_APP_COLOR_AMBER, VY_APP_COLOR_GREEN,
  VY_APP_COLOR_TEAL, VY_APP_COLOR_CYAN, VY_APP_COLOR_BLUE, VY_APP_COLOR_INDIGO, VY_APP_COLOR_PURPLE,
  VY_APP_COLOR_PINK, VY_APP_COLOR_BROWN, VY_APP_COLOR_GREY, VY_APP_COLOR_SLATE, VY_APP_COLOR_BLACK,
  VY_APP_COLOR_WHITE, VY_APP_COLOR_COUNT
};
#define VY_APP_SHAPE_RECT        0x01u
#define VY_APP_SHAPE_ROUNDED     0x02u   /* rectangular glass with rounded corners */
#define VY_APP_SHAPE_ROUND       0x04u
#define VY_APP_ORIENT_ANY        0u
#define VY_APP_ORIENT_PORTRAIT   1u
#define VY_APP_ORIENT_LANDSCAPE  2u

/* v3: the app's own version, in one number that grows with it: 1.4.2. 0: it says none. */
#define VY_APP_VER(major, minor, patch) (((uint32_t)(major) & 0xFFu) << 24 | ((uint32_t)(minor) & 0xFFu) << 16 | ((uint32_t)(patch) & 0xFFFFu))
#define VY_APP_VER_MAJOR(v) ((unsigned)((v) >> 24))
#define VY_APP_VER_MINOR(v) ((unsigned)((v) >> 16 & 0xFFu))
#define VY_APP_VER_PATCH(v) ((unsigned)((v) & 0xFFFFu))

/* The record emitted into the guest's `.vy_appmanifest` data segment. Fixed
 * sizes keep the layout deterministic for struct.unpack in blob_extract; the
 * `flags`, `rsvd`, and `version` fields are headroom for future fields without
 * needing a new section. */
typedef struct {
  uint32_t magic;                              /* VY_APP_MANIFEST_MAGIC */
  uint16_t version;                            /* VY_APP_MANIFEST_VERSION */
  uint8_t  app_type;                           /* vy_app_type_t */
  uint8_t  flags;                              /* reserved capability flags */
  uint32_t cap_mask;                           /* VY_CAP_* bitmask the app declares
                                                * it needs (sys/syscall/os_syscall.h);
                                                * blob_extract bakes it into
                                                * vy_blob_hdr_t.required_caps */
  char     name[VY_APP_MANIFEST_NAME_MAX];     /* display name */
  char     package[VY_APP_MANIFEST_PKG_MAX];   /* reverse-DNS identity */
  vy_app_meta_t meta;                          /* v2 (rsvd in v1: zeros) */
  uint32_t app_version;                        /* v3 (VY_APP_VER): not there before */
} __attribute__((packed)) vy_app_manifest_rec_t;   /* 104 bytes */

_Static_assert(sizeof(vy_app_manifest_rec_t) == VY_APP_MANIFEST_MIN + 4,
               "vy_app_manifest_rec_t must match blob_extract's VY_APP_MANIFEST_FMT, and app_version after it");

#endif /* VY_APP_MANIFEST_H */
