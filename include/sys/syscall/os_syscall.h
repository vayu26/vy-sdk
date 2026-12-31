#ifndef OS_SYSCALL_H
#define OS_SYSCALL_H

#include <stdint.h>

/* Light-weight stand-ins for the kernel's vy_defs.h macros — avoid pulling
 * the kernel stdlib chain (time.h, limits.h) so this header is also includable
 * from wasi-sdk freestanding wasm guests that build with -nostdlib. The host
 * side picks up kernel/stdlib/common.h elsewhere; the redefinitions here are
 * guarded so they don't conflict. */
#ifndef __PACKED__
#define __PACKED__ __attribute__((__packed__))
#endif
#ifndef VY_ASSERT_STRUCT_SIZE
#define VY_ASSERT_STRUCT_SIZE(x, y)     _Static_assert(sizeof(x) == y, "invalid struct " #x)
#endif
#ifndef VY_ASSERT_STRUCT_SIZE_LTE
#define VY_ASSERT_STRUCT_SIZE_LTE(x, y) _Static_assert(sizeof(x) <= y, "invalid struct " #x)
#endif

/*===========================================================================*/
/* Shared Syscall ABI                                                        */
/*                                                                           */
/* This header is the single source of truth for the wire format between     */
/* guest code (WebAssembly) and the kernel-side dispatcher. The guest writes */
/* to the 32-byte os_syscall_t buffer at a known offset in its linear memory */
/* (published via the __vy_syscall_buf_offset export), then calls the single */
/* imported nullary function `vy.syscall`. The kernel-side shim routes to    */
/* vy_wasm_syscall_dispatch in sys/syscall.                                  */
/*===========================================================================*/

/* --- The API's level ------------------------------------------------------
 *
 * One number for all an app may call: it goes up when something is added that an app may want to rely on, and nothing
 * an app of an older level uses is ever taken away or changed. An app says the lowest level it runs on in its manifest
 * (VY_APP_API_MIN); a system below it does not start the app, and says so -- a call a system does not know would stop
 * the app in the middle. Each addition from level 2 on says its level where it is defined.
 *   1  the first public SDK. */
#define VY_API_LEVEL 1u

/* --- Capability bitmask -------------------------------------------------- */

#define VY_CAP_NONE      0x00000000u
#define VY_CAP_LOG       0x00000001u
#define VY_CAP_TIMER     0x00000002u
#define VY_CAP_NET       0x00000004u
#define VY_CAP_FS        0x00000008u
#define VY_CAP_GUI       0x00000010u
#define VY_CAP_SENSORS   0x00000020u
#define VY_CAP_LOCATION  0x00000040u
#define VY_CAP_TIME      0x00000200u
#define VY_CAP_RAND      0x00000400u
#define VY_CAP_AUDIO     0x00000800u
#define VY_CAP_POWER     0x00001000u   /* the battery's state and wake locks (PWR group) */
#define VY_CAP_MIC       0x00002000u   /* the microphone (MIC group): asked before an app's first launch with it */
#define VY_CAP_ALARM     0x00004000u   /* times the app is woken at (BASIC.alarm): granted unless the user says no */
#define VY_CAP_FS_READ   0x00008000u   /* every file on the memory card seen and read (FS ops in VY_FS_SCOPE_CARD): asked first */
#define VY_CAP_FS_CARD   0x00010000u   /* files anywhere on the memory card made, changed, moved, removed: asked first */
#define VY_CAP_BT        0x00020000u   /* Bluetooth: devices near by found and used, being one (BT group): asked first */

/* Capability tiers (the dispatcher, the blob loader, sys/ui's policy):
 * BASELINE — what an app of a type that needs it has without asking; a call
 *            missing one is a manifest/policy bug, so it traps.
 * SOFT     — what the user may decline; a call without it fails with an error
 *            code the app can handle (VY_NET_ERR_PERM, VY_AUDIO_E_NOPERM) and
 *            the app keeps running.
 * HARD     — never granted to third-party apps; a blob that requires one is
 *            refused at load unless the host grants it. */
#define VY_CAP_BASELINE  (VY_CAP_LOG | VY_CAP_TIMER | VY_CAP_GUI | VY_CAP_TIME | VY_CAP_RAND)
#define VY_CAP_HEADLESS  (VY_CAP_LOG | VY_CAP_TIMER | VY_CAP_TIME | VY_CAP_RAND)   /* an app without a screen: it gets no GUI, and is refused when it declares it */
#define VY_CAP_SOFT      (VY_CAP_NET | VY_CAP_AUDIO | VY_CAP_FS | VY_CAP_SENSORS | VY_CAP_LOCATION | VY_CAP_POWER | \
                          VY_CAP_MIC | VY_CAP_ALARM | VY_CAP_FS_READ | VY_CAP_FS_CARD | VY_CAP_BT)

/* --- Groups -------------------------------------------------------------- */

typedef enum{
  VY_SYSCALL_GROUP_BEGIN = 0,
  VY_SYSCALL_GROUP_BASIC = 1,
  VY_SYSCALL_GROUP_GUI   = 2,
  VY_SYSCALL_GROUP_FS    = 3,
  VY_SYSCALL_GROUP_NET   = 4,
  VY_SYSCALL_GROUP_LOC   = 5,
  VY_SYSCALL_GROUP_SNS   = 6,
  VY_SYSCALL_GROUP_AUDIO = 9,
  VY_SYSCALL_GROUP_PWR   = 10,
  VY_SYSCALL_GROUP_MIC   = 11,
  /* 12: kept for the MEDIA group (the system's codec modules, work in progress) */
  VY_SYSCALL_GROUP_RTC   = 13,
  VY_SYSCALL_GROUP_SPEECH = 14,   /* the system's voice: an app's text read aloud */
  VY_SYSCALL_GROUP_BT    = 15,    /* Bluetooth: its operations and structures in os_syscall_bt.h */
  VY_SYSCALL_GROUP_SHELL = 16,    /* the text shell's streams, an app's arguments: os_syscall_shell.h */
  VY_SYSCALL_GROUP_END
} vy_syscall_group_id_t;

/* --- Operations (BASIC group) -------------------------------------------- */
/* Request ops (guest → kernel). */
#define VY_SC_BASIC_LOG_WRITE       0x0001u
#define VY_SC_BASIC_TIMER_SUB       0x0002u
#define VY_SC_BASIC_TIME_NOW        0x0003u  /* monotonic ms since boot */
#define VY_SC_BASIC_TIME_WALL       0x0004u  /* wall-clock ms since epoch */
#define VY_SC_BASIC_RAND_U32        0x0005u  /* non-cryptographic u32 */
#define VY_SC_BASIC_FORMAT          0x0006u  /* vsnprintf on the host (LVGL's builtin engine) */
#define VY_SC_BASIC_STORE_GET       0x0007u  /* the app's own small key-value storage: read  */
#define VY_SC_BASIC_STORE_PUT       0x0008u  /* ... write (len 0 deletes); VY_CAP_FS (soft) */
#define VY_SC_BASIC_ALARM           0x0009u  /* a time the app is woken at: set, cancel, read (sc_alarm_t); VY_CAP_ALARM
                                              * (soft). Only on a system that says VY_TIME_FEAT_ALARM (sc_time_ext_t):
                                              * elsewhere the op is unknown and the call a trap */
#define VY_SC_BASIC_SYS_LINE        0x000Au  /* sc_sys_line_t: a line the system says of itself -- its board, its build, its network */
#define VY_SC_BASIC_UNSUBSCRIBE     0x00FFu

/* Event ops (kernel → guest via event_handler). High bit set so guests can
 * tell event dispatches apart from requests they might see echoed back. */
#define VY_EV_BASIC_TIMER_FIRED     0x1001u
#define VY_EV_BASIC_ALARM           0x1002u  /* an alarm's time came (ev_alarm_t) */

/* --- Operations (GUI group) ---------------------------------------------- */
/* Request ops (guest → kernel). */
/* GUI.render_frame: hand off the guest-built clay_lite_context_t to the
 * kernel for end_layout / diff / render. The kernel resolves all guest
 * offsets to host pointers (memory, build_stack, scroll_list, fling_node,
 * every text_run.text), runs the host-side passes via a host-registered
 * render callback, then reverse-resolves before returning. */
#define VY_SC_GUI_RENDER_FRAME      0x0001u

/* GUI.register_ctx: guest publishes the linear-memory offset of its
 * clay_lite_context_t once at startup. The host caches it so it can drive
 * input (set_screen_size / set_input) into the same context BEFORE each
 * subsequent build, instead of forcing the guest to do hit-testing. */
#define VY_SC_GUI_REGISTER_CTX      0x0002u

/* GUI.measure_text: guest asks the host to measure a span of text against
 * the host-registered font, returning width (or ascent_px when query=
 * VY_GUI_MEASURE_HEIGHT). Used by guest-side clay_lite layout (measure_end
 * or full end_layout) to correctly wrap text without the guest needing
 * its own font binary. Host bounds-checks text_off+length against guest
 * memory; out-of-range or no-registered-font returns 0. */
#define VY_SC_GUI_MEASURE_TEXT      0x0003u
#define VY_GUI_MEASURE_WIDTH        0u
#define VY_GUI_MEASURE_HEIGHT       1u  /* font ascent_px; text_off/length unused */
#define VY_GUI_MEASURE_DESCENT      2u  /* font descent_px; text_off/length unused */
#define VY_GUI_MEASURE_CAP_HEIGHT   3u  /* cap-height_px (uppercase letter
                                         * top-of-glyph above baseline);
                                         * text_off/length unused. Drives
                                         * geometric vertical centering of
                                         * digits / uppercase / FA icons. */

/* GUI.tree_build (VYR guests): instantiate a FRAGMENT — a const descriptor
 * table (vy_gui_tdesc_t[count], the "XML resource" plane; may live in a
 * .vyasset-stripped blob window) — directly into the guest's shared vyr pool,
 * HOST-side. Layouts are pooled (vyr_layout_t[lay_count]); per-instance
 * parameterization rides an args array (vy_gui_targ_t[arg_n]) referenced by
 * descriptors flagged VYR_TF_TEXT_ARG / VYR_TF_STYLE_ARG. The host writes
 * each created node's handle into out_off (vyr_handle_t[count], guest RAM).
 * One-shot construction: the guest ships data, not code. */
#define VY_SC_GUI_TREE_BUILD        0x0004u

/* GUI.solve (VYR guests): run the host layout solve NOW, mid-tick, instead of
 * waiting for the post-tick pipeline.
 *
 * Why a client would need this: an engine whose widgets read their own geometry
 * (to measure text against their width, to decide which rows are visible, to
 * place a popup) cannot wait until after its tick to learn where the solver put
 * them. It mutates, asks for a solve, reads the result, and may mutate again —
 * the same converge-until-stable loop a self-contained engine runs internally,
 * except the solve happens on the host over the shared pool.
 *
 * The host writes the ids of every node whose box actually moved into the
 * ctx's changed list, so the client mirrors O(changed) nodes rather than
 * re-walking its whole tree. Overflowing that list is not an error: the
 * overflow flag means "re-scan", which is strictly slower, never wrong.
 *
 * Calls are budgeted per tick; exceeding the budget returns an error rather
 * than letting a client loop forever inside one frame. */
#define VY_SC_GUI_SOLVE             0x0007u

/* GUI.slice (VYR guests): hand the host a batch of retained, node-relative
 * draw-IR fragments, one per (node, phase).
 *
 * This is what lets a client keep its own drawing code while still getting a
 * retained engine's cost profile: it renders a node's appearance ONCE into a
 * slice, and the host then composites that slice for every move, scroll,
 * restack or overlapping repaint without the client running any drawing code
 * again. Only a genuine change of appearance costs a new slice.
 *
 * The host validates and COPIES the ops, so nothing in the steady-state render
 * path reads guest memory. See kernel/gui/retained/vyr_slice.h for the wire
 * format and the per-record status codes. */
#define VY_SC_GUI_SLICE             0x0011u

/* GUI.viewport: guest requests a viewport-mode change (fullscreen takeover
 * of the whole display vs the shell-assigned content region). The shell's
 * registered callback grants or denies — policy stays host-side (typically:
 * foreground app only). On grant the guest receives VY_EV_GUI_RESIZE before
 * its next FRAME_TICK; the reply always carries the viewport in effect
 * AFTER the call, so the guest can size immediately without waiting. */
#define VY_SC_GUI_VIEWPORT          0x0005u
#define VY_GUI_VIEWPORT_CONTENT     0u   /* shell-assigned content region */
#define VY_GUI_VIEWPORT_FULLSCREEN  1u   /* whole display, chrome hidden */
/* Ask only (VY_GUI_VP_GLASS; a shell that answers it says VY_GUI_VPF_GLASS in every vp.flags -- one that does not
 * would take the mode for CONTENT): nothing changes, any app may ask. The reply is the viewport in effect and, after
 * it, `glass`: on a round glass the circle's centre from the viewport's top-left corner and its diameter, in the
 * app's units -- what an app lays out along the glass's edge by (dia 0: not a round glass). Asked again at each
 * VY_EV_GUI_RESIZE: the centre moves with the viewport. */
#define VY_GUI_VIEWPORT_GLASS       2u

/* GUI.ime: foreground guest summons / dismisses the system IME (text-field
 * focus / blur). The shell's callback owns the policy (foreground app only;
 * the IME guest itself and background slots are denied) and reconfigures
 * its regions on a grant — the requesting guest then sees the shrunken /
 * restored content viewport via the normal VY_EV_GUI_RESIZE machinery.
 * The navbar's manual IME toggle remains an independent path. */
#define VY_SC_GUI_IME               0x0006u

/* GUI.submit (DRAW-mode guests): guest hands the host a buffer of neutral
 * draw-IR ops to replay. (ring_off, ring_len) span lives in the guest's linear
 * memory; the host decodes via vy_draw_replay. Issued once per frame from the
 * guest's flush (e.g. LVGL's flush_cb, post lv_timer_handler). See
 * kernel/gui/draw_ir/vy_draw_ir.h for the IR opcode set. */
#define VY_SC_GUI_SUBMIT        0x0010u

/* GUI.font_open: guest asks the host to resolve a font name at a specific
 * LVGL pixel size. Host returns the metrics LVGL widgets need (line_height,
 * base_line, ascent, descent, cap_height) plus the `internal_size_px` the
 * host wants for subsequent glyph queries / OP_GLYPH renders.
 *
 * Why two sizes:
 *  - `size_px` is the nominal em ("size_px=14" means em is 14 px); the guest's
 *    DRAW engine translates its own size convention to this em before opening.
 *  - `internal_size_px` is what gui_font_ttf wants for rasterization in
 *    its existing scale convention (size_px / hhea_height). The host
 *    converts once at open time so all subsequent traffic uses the
 *    internal size directly — no per-call translation.
 *
 * Font registry lives in the GUEST: each lv_font_t stores internal_size_px
 * in user_data. The host stays stateless across calls. */
#define VY_SC_GUI_FONT_OPEN         0x0020u

/* GUI.font_glyph_dsc: per-codepoint advance + bbox at `internal_size_px`.
 * Replaces VY_SC_GUI_MEASURE_TEXT's WIDTH path for font use. The host
 * queries gui_font_ttf at the given internal size and returns metrics
 * the guest's lv_font_t `get_glyph_dsc` callback can hand to LVGL. */
#define VY_SC_GUI_FONT_GLYPH_DSC    0x0021u

/* GUI.text: LVGL 9.3's text measurement — lv_text_get_size, lv_text_get_next_line,
 * lv_text_get_width[_with_flags] — answered by the host against the host font
 * (kernel/gui/draw_ir/vy_lvtext.h), so a guest whose fonts are all host fonts
 * needs no line breaker of its own. The text is read through an explicit
 * length (never past txt_len, never past VY_GUI_TEXT_MAX_BYTES), every call
 * gets a work allowance proportional to its text, and all of a guest tick's
 * calls share one allowance; a refusal is a status, never a trap. */
#define VY_SC_GUI_TEXT              0x0022u

/* GUI.geom: LVGL geometry that is pure arithmetic — where an object's
 * scrollbars go given its scroll extents and scrollbar style (the arithmetic of
 * lv_obj_get_scrollbar_area) — answered by the host (kernel/gui/draw_ir/
 * vy_lvgeom.h). The guest supplies every input from its own objects; the
 * request holds plain numbers, nothing to resolve. */
#define VY_SC_GUI_GEOM              0x0023u

/* GUI.emit_key: IME guests use this to push a key/text event into the
 * focused-app's input queue. The host re-routes the event onto the next
 * FRAME_TICK delivered to whichever app the launcher considers the
 * input target (typically the previously-focused text-input app).
 *
 * For T9 multitap: the IME emits one BACKSPACE key event then one new
 * text/key event to replace the in-flight character — receivers don't
 * need to know about T9 cycling state, they just see a stream of edits. */
#define VY_SC_GUI_EMIT_KEY          0x0040u

/* GUI.asset_read: copy a slice of one of the guest's OWN v7 blob assets
 * (flash-resident, read-only, outside linear memory) into the guest's linear
 * memory so guest CPU code can parse it — the streaming primitive for data a
 * guest processes itself (level geometry, meshes, animation, collision), NOT
 * for render resources (textures/PCM are referenced by asset ID in the draw/
 * synth ops and sampled host-side, never copied). The host bounds-checks the
 * source slice [src_off,src_off+len) against the asset's size and the dest
 * [dst_off,dst_off+len) against WRITABLE guest memory (rejects the RO span and
 * the stripped-asset window). Reply: bytes copied, or <0. */
#define VY_SC_GUI_ASSET_READ        0x0050u

/* GUI.image: a PNG or JPEG in the guest's memory (any colour type / depth /
 * interlace; baseline or extended sequential JPEG) decoded by the host
 * (kernel/image/vy_img.h) -- OP_INFO answers its kind and size; OP_DECODE
 * writes it straight into a window of a pixel surface in the guest's own
 * memory (a canvas, a tile atlas), the image's top-left at (x, y) -- either
 * may be negative -- clipped to the surface and to the clip rect, every other
 * surface byte untouched. The format is the draw-IR's: VY_DRAW_IMG_CF_RGB565
 * (alpha over bg) or VY_DRAW_IMG_CF_ARGB8888 (straight alpha), so the surface
 * goes to BLIT_IMG as it is. The host checks the file's span against readable
 * guest memory and the surface's whole extent ((h-1)*stride + w*bpp) against
 * WRITABLE guest memory (not the RO span, not the asset window), and refuses
 * a file overlapping the surface. Images over VY_GUI_IMAGE_MAX_DIM a side are
 * refused (the decode runs on the guest's turn). See sc_gui_image_t. */
#define VY_SC_GUI_IMAGE             0x0060u

/* Event ops (kernel → guest via event_handler). */
/* GUI.frame_tick: kernel asks the guest to build one frame's tree.
 * The kernel writes ev_gui_frame_tick_t into arg_buff (input state, screen
 * size, time delta, etc.); the guest builds the tree and issues a
 * VY_SC_GUI_RENDER_FRAME syscall before returning from event_handler. */
#define VY_EV_GUI_FRAME_TICK        0x1001u

/* GUI.resize: kernel notifies the guest that its viewport changed. Fired
 * BEFORE the next FRAME_TICK whenever the host detects a size change
 * (e.g. an LVGL guest moving between strips in a launcher). Carries
 * ev_gui_resize_t — the guest should call lv_display_set_resolution (or
 * its clv3 equivalent) before continuing layout. */
#define VY_EV_GUI_RESIZE            0x1002u
/* GUI.touch (ABI 4): the guest's contacts (ev_gui_touch_t) -- every finger
 * the shell gave this app, none of anyone else's (a finger on the keyboard, a
 * bar or the game pad never appears here) -- sent before FRAME_TICK on the
 * frames where they CHANGED (a press, a move, a lift, a cancel; nothing on a
 * still frame), only to a guest that registered with
 * VY_GUI_REGF_WANT_MULTITOUCH. FRAME_TICK always carries the first two
 * contacts (pointer_* + touch2_*): an engine that needs no more than two
 * does not opt in (each event is a sandbox entry). */
#define VY_EV_GUI_TOUCH             0x1003u
/* GUI.damage: areas of the guest's viewport the host painted over (an overlay
 * that left, a slide that uncovered it) and the guest must repaint, as
 * ev_gui_damage_t. Sent before FRAME_TICK, only to a guest that registered
 * with VY_GUI_REGF_WANT_DAMAGE; any other guest gets FRAME_TICK.full_redraw
 * instead. Additive: no ABI version change. */
#define VY_EV_GUI_DAMAGE            0x1004u
/* GUI lifecycle (additive; only to a guest that registered with
 * VY_GUI_REGF_WANT_LIFECYCLE). A slide between the running apps (the shell's
 * deck): SLIDE_BEGIN to both cards once the slide's direction is known,
 * SLIDE_END to both when it is over, committed or eased back, then FOREGROUND
 * to the app in front and BACKGROUND or PAUSED to the other card. During a
 * slide only the card whose part on the screen grows gets FRAME_TICKs (a full
 * redraw into a viewport of unchanged size, part of it off the screen); the
 * other gets none. FOREGROUND / BACKGROUND / PAUSED also follow every other
 * change of the app in front (a launch, a resume, home, a close). BACKGROUND:
 * events can still come (its background policy allows them); PAUSED: none
 * until FOREGROUND. Each carries ev_gui_slide_t (zeroed outside a slide). */
#define VY_EV_GUI_SLIDE_BEGIN       0x1005u
#define VY_EV_GUI_SLIDE_END         0x1006u
#define VY_EV_GUI_FOREGROUND        0x1007u
#define VY_EV_GUI_BACKGROUND        0x1008u
#define VY_EV_GUI_PAUSED            0x1009u
#define VY_EV_GUI_IMAGE             0x100Au   /* ev_gui_image_t: a picture's decode ended (GUI.image PIX_DECODE) */
#define VY_GUI_SLIDE_MOVING         0u    /* the card that moves (the top one going, the bottom one coming) */
#define VY_GUI_SLIDE_STILL          1u    /* the card that stays (uncovered, or covered)                  */

/* --- Operations (AUDIO group) --------------------------------------------- */
/* Zero-syscall steady state: the guest registers a PCM ring + mailbox that
 * live in its OWN linear memory (static BSS — memory.grow is not supported
 * for audio storage), then just writes samples and bumps the mailbox `wr`
 * index. The host audio fill callback (ISR / foreign-thread context) reads
 * the ring directly, publishing `rd` back. One exclusive stream system-wide:
 * a new REGISTER detaches the previous owner (last-register-wins). */

/* AUDIO.register: attach the calling guest's ring as THE audio source.
 * Reply: actual_rate (synthesize at this rate, it may differ from the
 * request) + result. Fails soft — see sc_audio_register_t.result. */
#define VY_SC_AUDIO_REGISTER        0x0001u

/* AUDIO.unregister: detach if the caller is the current owner. */
#define VY_SC_AUDIO_UNREGISTER      0x0002u

/* AUDIO.ctrl: volume/mute. Rare control-plane traffic — kept as a syscall
 * (not mailbox flags) because codec register writes must run in main-loop
 * context, never in the fill path. */
#define VY_SC_AUDIO_CTRL            0x0003u

/* Event (host -> the stream's owner): the PCM ring holds less than the mark the app set in its mailbox
 * (vy_audio_shm_t.low_mark). Sent once each time the ring falls under the mark, to a stream registered with
 * VY_AUDIO_REGF_LOW_EV: the app tops the ring up from its event handler, with no frame tick -- which is how it
 * keeps playing while the display sleeps. Payload: ev_audio_low_t. */
#define VY_EV_AUDIO_LOW             0x1001u

/* --- Operations (SNS group): sensors -------------------------------------- */
/* Polled: the app enables a sensor type at a rate, then reads the latest sample (typically once a frame).
 * INFO needs no permission (it only says what exists); ENABLE and READ need VY_CAP_SENSORS, a soft capability
 * (declined: VY_SNS_E_PERM, the app keeps running). Data flows only while the app is in front; otherwise READ
 * answers VY_SNS_E_PAUSED and the request stays, resuming when the app returns. A system built without sensors
 * answers VY_SNS_E_NODEV to every op, so one app binary runs everywhere. ENABLE and READ address the first
 * sensor of a type; INFO lists every one. Types, units and axes: VY_SNS_TYPE_LIST below. */
#define VY_SC_SNS_INFO              0x0001u  /* sc_sns_info_t: the index-th sensor               */
#define VY_SC_SNS_ENABLE            0x0002u  /* sc_sns_enable_t: a type on at hz (0 = off)        */
#define VY_SC_SNS_READ              0x0003u  /* sc_sns_read_t: the latest sample of a type        */
/* ... and each chip's own sensors (VY_SNS_PER_CHIP; a system without them answers VY_SNS_E_NODEV, as one without
 * sensors does): ENABLE and READ reach the first chip of a type, these the index-th sensor of INFO's list -- the
 * second thermometer of a board with three. */
#define VY_SC_SNS_ENABLE_AT         0x0004u  /* sc_sns_enable_at_t: the index-th sensor on at hz  */
#define VY_SC_SNS_READ_AT           0x0005u  /* sc_sns_read_at_t: its latest sample               */
#define VY_SC_SNS_CHIP              0x0006u  /* sc_sns_chip_t: the chip it is a sensor of         */

/* --- Operations (LOC group): where the device is --------------------------- */
/* Needs VY_CAP_LOCATION, a soft capability the user is asked for (declined: VY_LOC_E_PERM, the app keeps running).
 * One answer, the system's latest fix, from whichever source has one: the network's guess from the device's IP
 * address (the shell asks when the network comes up: a city, about 5 km), later a GPS. An app asks again when it
 * wants a newer one (the call is cheap: no request leaves the device for it). A system without the service
 * (VY_SVC_LOCATION off) answers VY_LOC_E_NOSYS -- it never traps. */
#define VY_SC_LOC_GET               0x0001u  /* sc_loc_t: the latest fix                          */

/* --- Operations (PWR group): the battery and wake locks -------------------- */
/* Both need VY_CAP_POWER, a soft capability (declined: VY_PWR_E_PERM, the app keeps running). Apps read the state
 * and hold wake locks; they get no actions (power off, restart and charging stay the shell's). A system built
 * without the power service answers VY_PWR_E_NODEV, so one app binary runs everywhere. */
#define VY_SC_PWR_INFO              0x0001u  /* sc_pwr_info_t: the battery's state, read only     */
#define VY_SC_PWR_WAKELOCK          0x0002u  /* sc_pwr_wakelock_t: a lock taken or given back      */

/* --- Operations (MIC group): the microphone ------------------------------- */
/* Both need VY_CAP_MIC, a soft capability the shell asks for before the app's first launch with it declared
 * (declined: VY_MIC_E_PERM, no audio moved, the app keeps running). One capture at a time on the device. OPEN hands
 * the host a ring and a mailbox (vy_mic_shm_t) in the app's own memory, both static (BSS: never memory.grow): at each
 * frame edge the host copies what the microphone heard into the ring while the app is in front -- in the background
 * the capture pauses (state PAUSED, nothing written, the microphone released) -- and the app reads it with no
 * syscall. CLOSE gives it back; so do the app's close, trap and stop, and the permission revoked (state STOPPED). A
 * system without a microphone, or built without capture, answers VY_MIC_E_NODEV: one app binary runs everywhere. */
#define VY_SC_MIC_OPEN              0x0001u  /* sc_mic_open_t: the capture opened into the app's ring */
#define VY_SC_MIC_CLOSE             0x0002u  /* sc_mic_close_t: the capture given back               */

/* --- Operations (RTC group): WebRTC connections (audio calls) ------------- */
/* The kernel keeps the connection -- ICE, DTLS, the SRTP keys, the RTP header, RTCP -- and the app the media: it
 * hands encoded audio frames in and takes encoded frames out through two rings of fixed-size slots (vy_rtc_slot_t +
 * payload) in its own memory, static (never memory.grow), with no syscall in steady state; codec, jitter buffer and
 * playout are its own. OPEN takes the rings, a mailbox (vy_rtc_shm_t), a buffer for the local description and the ICE
 * servers. OFFER / ANSWER gather candidates and write the local description into that buffer -- one complete
 * description (non-trickle), announced by VY_EV_RTC_DESC; REMOTE hands the peer's description in. State changes come
 * as VY_EV_RTC_STATE, received media as VY_EV_RTC_MEDIA (once a batch: read the ring to its end). The SIG ops seal
 * and open the app's signaling messages with a key derived from a secret both ends share and held here, so a public
 * relay carries ciphertext and cannot alter the DTLS fingerprints in the descriptions. Needs VY_CAP_NET. CLOSE ends
 * the call; so do the app's close, trap, stop and the permission revoked. A system built without it answers
 * VY_RTC_E_NOSYS: one app binary runs everywhere. */
#define VY_SC_RTC_OPEN              0x0001u  /* sc_rtc_open_t: a connection on the app's rings          */
#define VY_SC_RTC_OFFER             0x0002u  /* sc_rtc_op_t: gather, then write our offer               */
#define VY_SC_RTC_ANSWER            0x0003u  /* sc_rtc_op_t: gather, then write our answer (after REMOTE took an offer) */
#define VY_SC_RTC_REMOTE            0x0004u  /* sc_rtc_op_t: the peer's description (txt)               */
#define VY_SC_RTC_CLOSE             0x0005u  /* sc_rtc_op_t: the connection ended                       */
#define VY_SC_RTC_SIG_KEY           0x0006u  /* sc_rtc_sig_t: in = the shared secret; out = the topic name (text) */
#define VY_SC_RTC_SIG_SEAL          0x0007u  /* sc_rtc_sig_t: in = a message; out = nonce | ciphertext | tag */
#define VY_SC_RTC_SIG_OPEN          0x0008u  /* sc_rtc_sig_t: in = nonce | ciphertext | tag; out = the message */

/* --- Operations (SPEECH group): the system's voice ------------------------- */
/* An app has text read aloud by the system's offline voice (kernel/tts, through sys/syscall/vy_tts_play.c): the host
 * renders it and plays it over whatever sounds -- the app's own audio ducked meanwhile --, so an app carries no voice
 * and no engine. All need VY_CAP_AUDIO, a soft capability (declined: VY_SPEECH_E_PERM, the app keeps running). One
 * app at a time holds the voice: OPEN from the app in front takes it (the holder before sees VY_SPEECH_ST_LOST); from
 * an app behind, while another holds it, it answers VY_SPEECH_E_BUSY. OPEN hands the host a mailbox (vy_speech_shm_t)
 * in the app's own memory, static (BSS: never memory.grow), which the host keeps up to date with no syscall. SAY
 * hands over a chunk of text (UTF-8, up to the text_max bytes OPEN answered): the host copies it, says it a sentence
 * at a time and names the sentence's bytes in the mailbox. One more chunk may wait behind the one being said and is
 * begun with no gap; VY_EV_SPEECH_UPDATE (why ROOM) asks for the one after. The shell's own read aloud comes first:
 * the app's text is held meanwhile (state HELD) and its sentence begins again. CTRL pauses, resumes, stops and sets
 * the pace; CLOSE gives the voice back, as do the app's close, trap and stop, and the permission revoked. A system
 * without the voice answers VY_SPEECH_E_NOSYS: one app binary runs everywhere. */
#define VY_SC_SPEECH_OPEN           0x0001u  /* sc_speech_open_t: the voice taken, the mailbox handed over */
#define VY_SC_SPEECH_SAY            0x0002u  /* sc_speech_say_t: a chunk of text to say                   */
#define VY_SC_SPEECH_CTRL           0x0003u  /* sc_speech_ctrl_t: pause, resume, stop, the pace           */
#define VY_SC_SPEECH_CLOSE          0x0004u  /* sc_speech_close_t: the voice given back                   */

/* --- Operations (FS group): an app's own files on the memory card --------- */
/* An app keeps files of its own on the memory card, in a directory the system makes for it (by the app's name) that
 * no other app's calls reach: a book saved to be read with no network, a recording. All need VY_CAP_FS, a soft
 * capability (declined: VY_FS_E_PERM, the app keeps running). Names are short: up to 8 of a-z 0-9 _ - and an
 * extension of up to 3 ("b1661.txt"). Nothing waits on the card: a call answers at once -- VY_FS_OK means begun --
 * and its outcome comes as VY_EV_FS_DONE; one call of an app's may be in flight (another meanwhile: VY_FS_E_BUSY;
 * a call that needs nothing of the card is over when it returns, its event still to come). OPEN for
 * writing begins a new file: one of that name is replaced when the new one is closed, and not before. WRITE adds
 * bytes at its end; CLOSE makes it the card's -- a file never closed (the app closed or trapped, the power lost)
 * leaves nothing behind, and the file it would have replaced stays. OPEN for reading, then READ from any offset.
 * Data crosses through a buffer of the host's, up to the `max` bytes INFO answers a call. REMOVE deletes; LIST names
 * the files, one a call; INFO says what the app's files take and what room the card has. A name is open once at a
 * time. Without a card: VY_FS_E_NODEV; a system without the service: VY_FS_E_NOSYS (one app binary runs
 * everywhere). */
#define VY_SC_FS_OPEN               0x0001u  /* sc_fs_open_t: a file opened to read, or begun            */
#define VY_SC_FS_READ               0x0002u  /* sc_fs_rw_t: bytes from an offset                         */
#define VY_SC_FS_WRITE              0x0003u  /* sc_fs_rw_t: bytes added at the end                       */
#define VY_SC_FS_CLOSE              0x0004u  /* sc_fs_close_t: let go; a file being written is kept, or dropped */
#define VY_SC_FS_REMOVE             0x0005u  /* sc_fs_name_t: a file deleted                             */
#define VY_SC_FS_LIST               0x0006u  /* sc_fs_list_t: the next file's name and size              */
#define VY_SC_FS_INFO               0x0007u  /* sc_fs_info_t: what the app's files take, the card's room */
/* By path (VY_FS_FEAT_PATHS in INFO's `feat`; on a system without them they answer VY_FS_E_NOSYS, never trap). A
 * path is UTF-8, from the scope's top: "/", "/Music/Artist/01 Song.mp3" -- long names, as a computer gave them,
 * found in any case. The scope says whose files: VY_FS_SCOPE_APP the app's own directory (VY_CAP_FS);
 * VY_FS_SCOPE_CARD the whole card (VY_CAP_FS_READ, which the user is asked for), less the system's directory of the
 * apps' own files, which is not there for anyone. All take sc_fs_path_t; the outcome comes as VY_EV_FS_DONE. */
#define VY_SC_FS_STAT               0x0010u  /* what a path is: size, date, attributes                    */
#define VY_SC_FS_READDIR            0x0011u  /* a directory's entries, packed (vy_fs_dirent_t), from a cursor */
#define VY_SC_FS_MKDIR              0x0012u  /* a directory made (VY_FS_FEAT_WRITE)                        */
#define VY_SC_FS_UNLINK             0x0013u  /* a file, or a directory with nothing in it, removed         */
#define VY_SC_FS_RENAME             0x0014u  /* moved to the path in buf_off / buf_len (the same directory: renamed) */
#define VY_SC_FS_OPENP              0x0015u  /* a file opened to read (`flags` VY_FS_O_READ), or begun (VY_FS_O_WRITE, `arg` its
                                              * length if known): READ, WRITE, CLOSE as OPEN's               */
#define VY_SC_FS_CARD               0x0016u  /* the card: its size, its room, its name                    */
/* Open with (VY_FS_FEAT_OPEN): */
#define VY_SC_FS_SEND               0x0017u  /* sc_fs_path_t: the file at the path (VY_FS_SCOPE_CARD or _DOCS) handed to
                                              * the app that opens its kind, which the shell launches (or brings to
                                              * the front); NOAPP: no app opens it. The event: VY_FS_OK               */
#define VY_SC_FS_ARG                0x0018u  /* sc_fs_path_t: the file handed to this app, once: its card path into
                                              * buf (NUL-terminated), `arg` its size; NOENT: none (again: taken).
                                              * Answers at once, no event; then OPENP in VY_FS_SCOPE_GRANT reads it  */
/* (0x0019 REFRESH, 0x001A SPLICE: kept for calls to come)
 * Long writes (VY_FS_FEAT_SYNC), on a file being written (a handle of OPEN or OPENP with VY_FS_O_WRITE): */
#define VY_SC_FS_SYNC               0x001Bu  /* sc_fs_close_t: the file made the card's as far as it is, and kept open
                                              * for more (one of its name replaced at the first) -- a cut from here
                                              * leaves it at least this long; its CLOSE is a last SYNC            */
#define VY_SC_FS_PWRITE             0x001Cu  /* sc_fs_rw_t: bytes it already has changed, from `off` (off + len within
                                              * what was written; a header filled in at the end)                  */
/*
 * The calls that change the card need, in VY_FS_SCOPE_CARD, VY_CAP_FS_CARD (asked); in VY_FS_SCOPE_APP and
 * VY_FS_SCOPE_DOCS, VY_CAP_FS. A
 * name made is a long name (up to 120 UTF-16 units; not " * / : < > ? \ |, nor a space or a dot at its end: NAME);
 * one there already in any case: EXIST. The card's own directories /vy_apps and /stt are not to be changed (ROFS).
 * A file begun by path replaces one of its name at its close, as OPEN's. */

/* --- Operations (NET group) ---------------------------------------------- */
/* Guest-owned-buffer sockets. The guest provides, in its OWN linear memory, an
 * rx ring, a tx ring and a vy_net_shm_t control block; the host keeps only
 * connection STATE in a slot table and returns a small generation-stamped
 * handle. Steady-state data flow is zero-syscall: the guest reads/writes its
 * rings; the host's net pump drains tx + the recv path fills rx, and readiness
 * is delivered as a VY_EV_NET_EVENT through the guest's event_handler (never
 * polled). v1: UDP (datagram slot rings) + TCP client (reserved here, byte
 * rings, landed with the engine refactor). */
#define VY_SC_NET_OPEN              0x0001u  /* alloc slot + bind rings → handle */
#define VY_SC_NET_BIND             0x0002u  /* set local addr/port */
#define VY_SC_NET_CONNECT          0x0003u  /* TCP connect / UDP default peer */
#define VY_SC_NET_CLOSE            0x0004u  /* graceful close + free slot */
#define VY_SC_NET_SEND             0x0005u  /* send ONE datagram by offset (no tx ring) */
#define VY_SC_NET_RESOLVE          0x0020u  /* a host name -> an address, answered later as
                                             * VY_EV_NET_RESOLVED (sc_net_resolve_t)      */
/* reserved (defined, not yet dispatched): */

/* Event op (kernel → guest via the notification pump). The payload names the
 * socket whose readiness/state changed; the guest re-reads its shm + drains the
 * ring(s). Edges coalesce host-side (one wakeup per socket per loop edge). */
#define VY_EV_NET_EVENT            0x1001u
/* A RESOLVE's answer (ev_net_resolved_t): the request's tag and the address,
 * or the error. One per accepted request, never for a refused one. */
#define VY_EV_NET_RESOLVED         0x1002u

/* Socket protocol + address family (guest-visible; host maps to vy_ip_addr_t). */
#define VY_NET_SOCK_TCP            1u
#define VY_NET_SOCK_UDP            2u
#define VY_NET_AF_INET             4u   /* matches vy_ip_addr_t.version */
#define VY_NET_AF_INET6            6u

/* Readiness/state event bits (ev_net_event_t.events; also shm.events). */
#define VY_NET_EV_READABLE         0x01u
#define VY_NET_EV_WRITABLE         0x02u
#define VY_NET_EV_CONNECTED        0x04u
#define VY_NET_EV_EOF              0x08u
#define VY_NET_EV_ERROR            0x10u

/* Socket state (shm.state). */
#define VY_NET_ST_CLOSED           0u
#define VY_NET_ST_OPEN             1u   /* UDP: bound/ready */
#define VY_NET_ST_CONNECTING       2u   /* TCP: handshake in flight */
#define VY_NET_ST_CONNECTED        3u   /* TCP: established */
#define VY_NET_ST_CLOSING          4u
#define VY_NET_ST_ERROR            5u

/* Slot payload bytes. Sized to hold a full DTLS wire record in place — MTU plaintext (1200) +
 * the framing prefix (VY_NET_DTLS_TXOFF) + the 1.3 inner-type/tag suffix — so the kernel seals
 * the guest's tx-slot plaintext IN PLACE (zero-copy) and a received datagram fits the rx slot. */
#define VY_NET_DGRAM_MAX           1280u
/* DTLS zero-copy TX: the guest writes plaintext at this offset in a tx slot's payload; the kernel
 * seals in place, right-aligning the record header into the reserved prefix. = VY_DTLS_HDR_MAX. */
#define VY_NET_DTLS_TXOFF          21u

/* --- 64-byte shared buffer ----------------------------------------------- */

typedef struct{
  union{
    uint32_t val;
    struct{
      uint8_t  group_id;   /* vy_syscall_group_id_t */
      uint8_t  reserved;
      uint16_t oper_id;    /* Per-group operation id */
    } __PACKED__;
  } hdr;
  uint8_t arg_buff[60];    /* Per-op request/reply layout */
} __PACKED__ os_syscall_t;

VY_ASSERT_STRUCT_SIZE(os_syscall_t, 64);

/* --- Per-op request/reply layouts ---------------------------------------- */

/* BASIC.log_write request (bytes [4..11]) / reply (bytes [12..15]). At most
 * VY_LOG_WRITE_MAX bytes of one call are printed; result says how many. */
#define VY_LOG_WRITE_MAX 512u
typedef struct{
  uint32_t buf_off;    /* offset into linear memory of the message bytes */
  uint32_t len;        /* message length in bytes */
  int32_t  result;     /* kernel writes: bytes written, or negative error */
} __PACKED__ sc_log_write_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_log_write_t, 28);

/* BASIC.sys_line: what the system says of itself, a line of text at a time into the app's buffer (NUL-terminated,
 * cut to fit) -- what Settings > About shows, for an app that shows it too. A section's lines are fixed: index i is
 * always the same thing, "" where this device does not know it. The reply is the line's length (>= 0), or
 * VY_SYS_E_ARG past the section's last line, VY_SYS_E_PERM (the network's lines want VY_CAP_NET: its name tells
 * where the device is), VY_SYS_E_NOSYS on a system without the answers (VY_APP_SYS_LINES off, or older: it leaves
 * the request as it was). */
#define VY_SYS_SEC_DEVICE  1u   /* 0 the board, 1 the chip ("ESP32-S3, 2 x Xtensa LX7, 240 MHz"), 2 its memory */
#define VY_SYS_SEC_SYSTEM  2u   /* 0 the build ("Built Dec 23 2026, commit 1a2b3c4")                          */
#define VY_SYS_SEC_NET     3u   /* 0 the link ("Connected to <name>", "Wi-Fi is off", ...), 1 its strength    */
#define VY_SYS_E_NOSYS   (-1)
#define VY_SYS_E_PERM    (-2)
#define VY_SYS_E_ARG     (-3)
typedef struct{
  uint8_t  section;        /* request: VY_SYS_SEC_*                       */
  uint8_t  index;          /* request: the line, 0 ..                     */
  uint16_t buf_len;        /* request: the buffer's size                  */
  uint32_t buf_off;        /* request: where the line goes                */
  int32_t  result;         /* reply: its length, or VY_SYS_E_*            */
} __PACKED__ sc_sys_line_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_sys_line_t, 28);

/* BASIC.timer_sub request: period_ms + flags. Reply: sub_handle. */
#define VY_SUB_FLAG_ONESHOT   0x0u
#define VY_SUB_FLAG_REPEAT    0x1u

typedef struct{
  uint32_t period_ms;
  uint32_t flags;       /* VY_SUB_FLAG_* */
  int32_t  sub_handle;  /* kernel writes: >0 handle, ≤0 error code */
} __PACKED__ sc_timer_sub_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_timer_sub_t, 28);

/* BASIC.unsubscribe request: sub_handle. Reply: result. */
typedef struct{
  int32_t sub_handle;
  int32_t result;       /* 0 = removed, <0 = error (e.g. unknown handle) */
} __PACKED__ sc_unsubscribe_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_unsubscribe_t, 28);

/* BASIC.timer_fired event payload written into arg_buff when event_handler
 * is invoked for a fired timer. */
typedef struct{
  int32_t  sub_handle;
  uint32_t missed_ticks;  /* coalesced; 0 for normal delivery */
} __PACKED__ ev_timer_fired_t;

VY_ASSERT_STRUCT_SIZE_LTE(ev_timer_fired_t, 28);

/* BASIC.time_now / time_wall: no input args; reply is a 64-bit ms count. */
typedef struct{
  uint64_t time_ms;
} __PACKED__ sc_time_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_time_t, 28);

/* BASIC.time_wall, asked for more: the same call with `ext` set to VY_TIME_EXT_ASK. A system that knows the
 * question answers VY_TIME_EXT_OK there and fills what follows; one that does not leaves `ext` as it was (it wrote
 * time_ms only), so an app can ask anywhere: no new op, nothing to trap on.
 *   time_ms  as before: the wall clock, UTC ms since 1970 -- or, while the clock is not set, whatever the platform
 *            counts (on a board: the time since it started). VY_TIME_F_SET says which.
 *   tz_min   the user's zone: local time = UTC + tz_min minutes. A fixed offset: the system knows no daylight
 *            saving rules (the user moves the zone).
 *   gen      a count that moves each time the clock is set or corrected: an app that shows the time compares it
 *            (and tz_min, flags) to notice a jump. */
typedef struct{
  uint64_t time_ms;
  uint32_t ext;            /* in: VY_TIME_EXT_ASK; out: VY_TIME_EXT_OK when the rest is filled */
  int32_t  tz_min;
  uint8_t  flags;          /* VY_TIME_F_*    */
  uint8_t  feat;           /* VY_TIME_FEAT_* */
  uint16_t _pad;
  uint32_t gen;
} __PACKED__ sc_time_ext_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_time_ext_t, 28);

#define VY_TIME_EXT_ASK    0x3F454D54u   /* "TME?" */
#define VY_TIME_EXT_OK     0x21454D54u   /* "TME!" */
#define VY_TIME_F_SET      0x01u   /* the wall clock is set (the network, by hand, the board's clock chip)   */
#define VY_TIME_F_24H      0x02u   /* the user reads the time on 24 hours (else 12, am / pm)                 */
#define VY_TIME_FEAT_ALARM 0x01u   /* this system has BASIC.alarm                                            */
#define VY_TIME_FEAT_SHELL 0x02u   /* ... the SHELL group (os_syscall_shell.h): an app may have arguments    */

/* BASIC.alarm: times the app is woken at. The system keeps them -- through the app being closed and through a
 * restart -- and when one's time comes sends the app VY_EV_BASIC_ALARM (ev_alarm_t); the alarm is then gone (one
 * that repeats is set again by the app). With VY_ALARM_F_SHOW the system first wakes the display, opens the app if
 * it is not open, and puts it in front; without it the event comes when the app is running, at once or the next
 * time it is opened. While the system is powered off nothing happens: an alarm that came due meanwhile is
 * delivered after the start, VY_ALARM_F_LATE set (as is any delivered more than a minute after its time).
 * An app keeps at most VY_ALARM_PER_APP, each under a number of its own choosing (`id`: SET replaces the alarm of
 * the same id). Times are UTC ms since 1970; nothing comes due while the wall clock is not set. */
#define VY_ALARM_SET       1u   /* id, at_ms, flags                                   -> 0                     */
#define VY_ALARM_CANCEL    2u   /* id                                                 -> 0, VY_ALARM_E_NONE    */
#define VY_ALARM_CLEAR     3u   /* every alarm of the app                             -> how many there were   */
#define VY_ALARM_GET       4u   /* id -> at_ms, flags                                 -> 0, VY_ALARM_E_NONE    */
#define VY_ALARM_F_SHOW    0x01u   /* wake the display, open the app, put it in front                         */
#define VY_ALARM_F_LATE    0x80u   /* (the event) delivered more than a minute after its time                 */
#define VY_ALARM_PER_APP   8u
#define VY_ALARM_E_NOSYS   (-1)   /* this system keeps no alarms                         */
#define VY_ALARM_E_PERM    (-2)   /* the app may not (VY_CAP_ALARM), or the user said no */
#define VY_ALARM_E_INVAL   (-3)   /* an op or a flag it does not know                    */
#define VY_ALARM_E_FULL    (-4)   /* the app, or the system, keeps as many as it can     */
#define VY_ALARM_E_NONE    (-5)   /* no alarm of that id                                 */

typedef struct{
  uint8_t  op;             /* VY_ALARM_SET ..    */
  uint8_t  flags;          /* VY_ALARM_F_SHOW    */
  uint16_t id;
  int32_t  result;
  uint64_t at_ms;
} __PACKED__ sc_alarm_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_alarm_t, 28);

typedef struct{
  uint16_t id;
  uint8_t  flags;          /* as set, and VY_ALARM_F_LATE      */
  uint8_t  _pad;
  uint32_t late_s;         /* seconds after its time           */
  uint64_t at_ms;          /* its time                         */
} __PACKED__ ev_alarm_t;

VY_ASSERT_STRUCT_SIZE_LTE(ev_alarm_t, 28);

/* BASIC.rand_u32: no input args; reply is a uint32_t. */
typedef struct{
  uint32_t value;
} __PACKED__ sc_rand_u32_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_rand_u32_t, 28);

/* BASIC.format: vsnprintf(buf, count, fmt, va) with the guest's own va_list
 * (wasm32 C ABI) — LVGL 9.3's builtin formatter, floats off, so the bytes are
 * the ones the guest's copy would write. buf_off == 0 counts only. The buffer
 * must be writable guest RAM; a bad one traps. result = the length the output
 * needs, excluding the terminator (snprintf's return). */
typedef struct{
  uint32_t buf_off;
  uint32_t count;
  uint32_t fmt_off;
  uint32_t va_off;         /* the va_list itself: guest address of the next argument */
  int32_t  result;
} __PACKED__ sc_basic_format_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_basic_format_t, 28);

/* BASIC.store_get / store_put: an app's own key-value storage, kept by the
 * shell under the app's identity (no app reaches another's), persistent where
 * the device has flash for it. Keys are 1..VY_STORE_KEY_MAX printable ASCII
 * bytes (0x21..0x7E); a value is 1..VY_STORE_VAL_MAX bytes. GET copies at most
 * buf_len bytes (a larger buffer is fine) and answers the value's whole length
 * (a 0-length buffer asks the size), or VY_STORE_E_NONE; PUT stores buf_len bytes (0 deletes) and
 * answers 0. Each app has a quota (keys, bytes) and a write rate the shell
 * enforces; a value written is visible to the next GET at once and reaches
 * flash shortly after (on the app's close at the latest). */
#define VY_STORE_KEY_MAX   15u
#define VY_STORE_VAL_MAX   2040u   /* a flash record (kvdb's 2048) less the store's seq */
#define VY_STORE_E_NONE    (-1)   /* no such key                         */
#define VY_STORE_E_PERM    (-2)   /* the app may not store (VY_CAP_FS)   */
#define VY_STORE_E_INVAL   (-3)   /* bad key or length                   */
#define VY_STORE_E_FULL    (-4)   /* over the app's quota                */
#define VY_STORE_E_BUSY    (-5)   /* over the write rate: try later      */
#define VY_STORE_E_NOSTORE (-6)   /* this host keeps no app storage      */
typedef struct{
  uint32_t key_off;
  uint32_t buf_off;
  uint32_t buf_len;
  uint8_t  key_len;
  uint8_t  _pad[3];
  int32_t  result;
} __PACKED__ sc_store_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_store_t, 28);

/* GUI.render_frame request: ctx_off is the guest-relative offset of the
 * built clay_lite_context_t in linear memory. Reply: result (0 = success,
 * <0 = error from the host render callback). */
typedef struct{
  uint32_t ctx_off;
  int32_t  result;
} __PACKED__ sc_gui_render_frame_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_gui_render_frame_t, 28);

/* GUI guest kinds — discriminates how the host interprets ctx_off and what
 * it should write back on register. CLV3 guests publish a clay_lite_context_t
 * via ctx_off; the host stamps screen_width/screen_height directly into that
 * struct each frame (existing path).  LVGL guests don't have a host-visible
 * context; they read the initial viewport from the reply's viewport_w/h
 * fields and receive subsequent resizes via VY_EV_GUI_RESIZE. */
/* Control-plane ABI version — gates the GUI syscall/event structs + the
 * guest-kind contract below. Bump on any breaking change. The draw IR is
 * versioned independently in every stream (vy_draw_ir.h VY_DRAW_IR_VERSION). */
#define VY_GUI_ABI_VERSION 4u   /* 3: + VY_SC_GUI_VIEWPORT + VY_SC_GUI_IME
                                 * 4: + viewport shape info (vy_gui_vp_info_t) in the register /
                                 *    viewport replies and the resize event, the second touch
                                 *    contact in FRAME_TICK, VY_EV_GUI_TOUCH (opt-in) */

#define VY_GUI_GUEST_CLV3  0u
#define VY_GUI_GUEST_DRAW  1u
#define VY_GUI_GUEST_VYR   2u   /* vyr retained-mode: ctx_off points at the guest's vyr_ctx_t.
                                 * No per-frame render syscall — the guest mutates the shared
                                 * pool + dirty lists in its frame-tick and returns; the host
                                 * inspects the dirty state and runs layout/emit/render. */
#define VY_GUI_GUEST_VLV   3u   /* LVGL's API over a flat model (kernel/gui/vlv/vlv_model.h):
                                 * ctx_off points at the guest's vlv_ctx_t, whose first member is
                                 * a vyr_ctx_t. As VYR, plus the host resolves styles, derives
                                 * layout inputs and paints every object with its class painter. */

/* GUI.register_ctx request: issued once from guest_entry to publish the
 * guest's display kind and obtain the current viewport dimensions.
 *
 *   guest_kind == VY_GUI_GUEST_CLV3: ctx_off MUST point at the guest's
 *     clay_lite_context_t; the host records the offset and writes
 *     screen_w/h into that context (existing behaviour).
 *   guest_kind == VY_GUI_GUEST_DRAW: ctx_off is reserved (set to 0);
 *     the host fills viewport_w/h on reply so the guest can size its
 *     lv_display_t correctly.
 *
 * On reply the host always fills viewport_w/h (regardless of kind), so
 * future clv3 guests can opt into reading them too if they ever want to
 * avoid the clay_lite_context_t round-trip for sizing. */
/* Viewport shape info (ABI 4), in the register_ctx and viewport replies and the
 * resize event. A host that does not fill it leaves it zero (flags without
 * VY_GUI_VPF_VALID). safe_* are insets in pixels from the viewport's edges to
 * the part of it the glass shows whole (round glass, rounded corners); a
 * guest that keeps its content inside them is never clipped by the glass.
 * scale_q8 is the host's dp -> px scale (256 = 1.0) for sizing touch targets
 * and text. shape describes the glass, not the viewport. */
typedef struct{
  uint8_t  shape;          /* VY_GUI_SHAPE_*      */
  uint8_t  flags;          /* VY_GUI_VPF_*        */
  uint8_t  safe_l, safe_t, safe_r, safe_b;
  uint16_t scale_q8;
} __PACKED__ vy_gui_vp_info_t;

#define VY_GUI_SHAPE_RECT      0u
#define VY_GUI_SHAPE_ROUNDED   1u   /* rectangle with corners the glass cuts off */
#define VY_GUI_SHAPE_ROUND     2u   /* circle inscribed in the display           */
#define VY_GUI_VPF_VALID       0x01u   /* the host filled this block           */
#define VY_GUI_VPF_FULLSCREEN  0x02u   /* the viewport is the whole display     */
#define VY_GUI_VPF_MULTITOUCH  0x04u   /* VY_EV_GUI_TOUCH will be sent          */
#define VY_GUI_VPF_DAMAGE      0x08u   /* VY_EV_GUI_DAMAGE will be sent         */
#define VY_GUI_VPF_LIFECYCLE   0x10u   /* the lifecycle events will be sent     */
/* The shell's theme, for an app that wants to look like it: with VY_GUI_VPF_THEME the shell says which (a system
 * without the bit says nothing: the app keeps its own look); VY_GUI_VPF_DARK: dark, else light. When the theme
 * changes the app is sent its viewport again (VY_EV_GUI_RESIZE, the size as it was) with the new bits. */
#define VY_GUI_VPF_THEME       0x20u
#define VY_GUI_VPF_DARK        0x40u
#define VY_GUI_VPF_GLASS       0x80u   /* GUI.viewport answers VY_GUI_VIEWPORT_GLASS */
typedef struct{
  int16_t  cx, cy;         /* the circle's centre, from the viewport's top-left corner */
  uint16_t dia;            /* its diameter (0: the glass is not round)                 */
  uint16_t _rsvd;
} __PACKED__ vy_gui_glass_t;

/* register_ctx request flags (ABI 4; 0 = the defaults every older guest gets). */
#define VY_GUI_REGF_WANT_FULL_SHAPE  0x01u  /* round glass: give me the whole square, I
                                             * honour the safe insets (default: the band
                                             * between the round display's caps) */
#define VY_GUI_REGF_WANT_MULTITOUCH  0x02u  /* send VY_EV_GUI_TOUCH                       */
#define VY_GUI_REGF_WANT_DAMAGE      0x04u  /* send VY_EV_GUI_DAMAGE, not full_redraw, for
                                             * what the host painted over                */
#define VY_GUI_REGF_WANT_LIFECYCLE   0x08u  /* send VY_EV_GUI_SLIDE_* / FOREGROUND /
                                             * BACKGROUND / PAUSED                        */

/* GUI lifecycle events' payload (VY_EV_GUI_SLIDE_BEGIN .. VY_EV_GUI_PAUSED). */
typedef struct{
  uint8_t role;        /* VY_GUI_SLIDE_MOVING / VY_GUI_SLIDE_STILL (the slide events) */
  int8_t  dir;         /* +1: the top card goes right; -1: the bottom card comes in from the right */
  uint8_t committed;   /* SLIDE_END: 1 the slide switched the app in front, 0 it eased back */
  uint8_t _pad;
} __PACKED__ ev_gui_slide_t;

typedef struct sc_gui_register_ctx_s{
  uint32_t ctx_off;
  uint8_t  guest_kind;     /* VY_GUI_GUEST_* */
  uint8_t  req_flags;      /* VY_GUI_REGF_* (ABI 4; was padding, so 0 before) */
  uint8_t  _pad[2];
  /* reply: */
  int16_t  viewport_w;
  int16_t  viewport_h;
  int32_t  result;
  vy_gui_vp_info_t vp;     /* ABI 4 */
} __PACKED__ sc_gui_register_ctx_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_gui_register_ctx_t, 28);

/* GUI.viewport request (see VY_SC_GUI_VIEWPORT above). result: 0 = granted,
 * negative = denied / no shell registered. viewport_w/h reflect the mode in
 * effect after the call either way. */
typedef struct sc_gui_viewport_s{
  uint8_t  mode;           /* VY_GUI_VIEWPORT_* */
  uint8_t  _pad[3];
  /* reply: */
  int32_t  result;
  int16_t  viewport_w;
  int16_t  viewport_h;
  vy_gui_vp_info_t vp;     /* ABI 4 */
  vy_gui_glass_t glass;    /* VY_GUI_VIEWPORT_GLASS's reply only */
} __PACKED__ sc_gui_viewport_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_gui_viewport_t, 28);

/* GUI.ime request (see VY_SC_GUI_IME above). result: 0 = granted, negative =
 * denied / no shell / no IME available. ime_h = the IME strip height in
 * effect after the call (0 when closed) — informational; the authoritative
 * content size arrives via VY_EV_GUI_RESIZE. */
typedef struct sc_gui_ime_s{
  uint8_t  open;           /* 1 = summon, 0 = dismiss */
  uint8_t  _pad[3];
  /* reply: */
  int32_t  result;
  int16_t  ime_h;
} __PACKED__ sc_gui_ime_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_gui_ime_t, 28);

/* GUI.measure_text request: guest hands the host a (text_off, length,
 * font_size) tuple and a query selector; host writes the measured value
 * into `result`. query=WIDTH treats text_off as a guest pointer to the
 * UTF-8 bytes; query=HEIGHT ignores text_off/length and returns the
 * font's ascent_px for the given size. */
typedef struct{
  uint32_t text_off;       /* guest-relative offset of text bytes */
  uint16_t length;         /* byte count (UTF-8) */
  uint8_t  font_size;      /* physical pixels */
  uint8_t  query;          /* VY_GUI_MEASURE_WIDTH or VY_GUI_MEASURE_HEIGHT */
  int16_t  result;         /* host writes: width or ascent_px (0 on error) */
} __PACKED__ sc_gui_measure_text_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_gui_measure_text_t, 28);

/* GUI.submit request (DRAW-mode guests): (ring_off, ring_len) is the byte span
 * in linear memory holding the engine-neutral draw-IR stream (vy_draw_ir.h) to
 * decode. Host writes ops_decoded back into the reply slot so the guest can
 * correlate. SCENE-mode guests (clv3/vyr) do not submit — the host renders
 * their shared ctx post-return (zero per-frame syscall).
 *
 * Multiple submits per frame are supported (the guest auto-flushes when its IR
 * ring fills up). Host accumulates ops across calls; the OP_FRAME_END sentinel
 * in the IR stream marks the final flush. */
typedef struct{
  uint32_t ring_off;       /* guest-relative offset of the IR ring */
  uint32_t ring_len;       /* byte count to decode */
  int32_t  ops_decoded;    /* host writes: ops decoded, <0 = error */
} __PACKED__ sc_gui_submit_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_gui_submit_t, 28);

/* GUI.solve — the ctx is the one the guest already registered, so there is
 * nothing to pass but the options. `changed` is echoed for convenience; the
 * authoritative list lives in the ctx the host just wrote. */
typedef struct sc_gui_solve_s{
  uint32_t flags;          /* bit0: solve everything, not just the dirty set */
  int32_t  result;         /* host writes: changed-node count, or <0 error */
} __PACKED__ sc_gui_solve_t;
VY_ASSERT_STRUCT_SIZE_LTE(sc_gui_solve_t, 16);

#define VY_GUI_SOLVE_FORCE_ALL   0x1u
#define VY_GUI_SOLVE_RENDER      0x2u  /* vlv: LVGL's refresh — render the frame now, from the tick */
#define VY_GUI_SOLVE_E_NOT_VYR   (-1)  /* caller is not a vyr guest with a ctx */
#define VY_GUI_SOLVE_E_BUDGET    (-2)  /* too many solves in one tick */
#define VY_GUI_SOLVE_E_INVALID   (-3)  /* ctx failed validation */
#define VY_GUI_SOLVE_E_BUSY      (-4)  /* re-entered while the host holds the ctx */

/* GUI.slice — one batch buffer, optionally with room for per-record status. */
typedef struct sc_gui_slice_s{
  uint32_t buf_off;        /* guest offset of the batch */
  uint32_t buf_len;        /* its byte length */
  uint32_t status_off;     /* optional guest offset of a uint8_t[count]; 0 = none */
  uint32_t flags;          /* bit0: drop every stored slice first */
  int32_t  result;         /* host writes: records accepted, or <0 error */
} __PACKED__ sc_gui_slice_t;
VY_ASSERT_STRUCT_SIZE_LTE(sc_gui_slice_t, 32);

#define VY_GUI_SLICE_RESET       0x1u
#define VY_GUI_SLICE_E_NOT_VYR   (-1)
#define VY_GUI_SLICE_E_RANGE     (-5)  /* batch buffer not inside guest memory */
#define VY_GUI_SLICE_E_FORMAT    (-6)  /* bad magic / count / length */
#define VY_GUI_SLICE_E_NOSTORE   (-7)  /* host has no slice store for this guest */

/* Wire format for VY_SC_GUI_SLICE. The batch is a header followed by `count`
 * records, each of which is a fixed header immediately followed by `len` bytes
 * of node-relative draw IR. Everything is 4-byte aligned so a 32-bit guest and
 * a 64-bit host agree on the layout without packing pragmas. */
#define VY_GUI_SLICE_MAGIC     0x314C5356u   /* 'VSL1' */
#define VY_GUI_SLICE_MAX_RECS  1024u
#define VY_GUI_SLICE_MAX_BYTES (64u * 1024u) /* per record */
#define VY_GUI_SLICE_BATCH_MAX (256u * 1024u)

typedef struct {
  uint32_t magic;
  uint32_t count;
  uint32_t total_len;   /* must equal the submitted buffer length */
  uint32_t _rsvd;       /* 0 */
} vy_gui_slice_hdr_t;

/* Per-record flags. */
#define VY_GUI_SLICEF_COVERS 0x01u  /* paints its whole box opaquely */
#define VY_GUI_SLICEF_CLEAR  0x02u  /* drop this (node, phase); len must be 0 */

typedef struct {
  uint16_t node;            /* pool slot id */
  uint16_t generation;      /* must match pool[node].generation */
  uint8_t  phase;           /* VYR_SLICE_MAIN | VYR_SLICE_POST */
  uint8_t  flags;           /* VY_GUI_SLICEF_* */
  uint16_t cover_r;         /* with COVERS: corner radius of the opaque area —
                             * the node box rounded by this much, LVGL's
                             * lv_area_is_in; 0 = the whole box */
  int16_t  bl, bt, br, bb;  /* op bounding box, relative to the node origin */
  uint32_t len;             /* bytes of IR that follow; multiple of 4 */
} vy_gui_slice_rec_t;

/* Per-record outcome, optionally written back to the client. Reporting per
 * record rather than failing the batch means one bad slice cannot silently
 * discard the good ones submitted alongside it. */
enum {
  VY_GUI_SLICE_OK = 0,
  VY_GUI_SLICE_E_NODE,     /* slot out of range or not in use */
  VY_GUI_SLICE_E_GEN,      /* slot was recycled since the client drew it */
  VY_GUI_SLICE_E_LEN,      /* length not 4-aligned or over the cap */
  VY_GUI_SLICE_E_OPS,      /* ops failed validation */
  VY_GUI_SLICE_E_NOSPACE,  /* arena full; the previous slice is kept */
  VY_GUI_SLICE_E_PHASE,    /* phase out of range */
  VY_GUI_SLICE_E_BOUNDS,   /* nonsensical bounding box */
};


/* GUI.asset_read request/reply (see VY_SC_GUI_ASSET_READ). Copies
 * asset[asset_id] bytes [src_off, src_off+len) into guest linear memory at
 * dst_off. Both ranges are bounds-checked host-side; result = bytes copied
 * (== len) on success, or <0 on bad id / out-of-range / non-writable dest. */
typedef struct{
  uint32_t asset_id;       /* v7 blob asset directory index */
  uint32_t src_off;        /* byte offset within the asset to copy from */
  uint32_t len;            /* byte count */
  uint32_t dst_off;        /* guest linear-memory destination offset (writable) */
  int32_t  result;         /* host writes: bytes copied, or <0 */
} __PACKED__ sc_gui_asset_read_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_gui_asset_read_t, 28);

/* GUI.image request/reply (see VY_SC_GUI_IMAGE). */
#define VY_GUI_IMAGE_OP_INFO     0u
#define VY_GUI_IMAGE_OP_DECODE   1u
/* Pictures the host holds for the app (VY_DRAW_VIEW): drawn with draw-IR OP_BLIT_VIEW by their handle (`pix`), at the
 * glass's own pixels. A system without them answers VY_GUI_IMAGE_E_ARG (never traps). Up to VY_GUI_PIX_MAX an app;
 * all freed when it closes or traps.
 *   PIX_NEW     a picture surf_w x surf_h of `cf`, black: result = its handle (> 0), also in `pix`
 *   PIX_FREE    `pix` let go (a decode into it stopped)
 *   PIX_WRITE   the app's pixels (surf_off / surf_stride / surf_w x surf_h, of the picture's `cf`) into `pix` at (x, y)
 *   PIX_DECODE  the file open on the app's FS handle `fs_handle` (opened to read: OPEN or OPENP), decoded into a new
 *               picture at the smallest reduction (1/1, 1/2, 1/4, 1/8) that is still at least surf_w x surf_h (0 0:
 *               its size); result = the picture's handle at once -- read from the card and decoded a little at a time,
 *               the loop never waiting -- then VY_EV_GUI_IMAGE says it is ready (or why not). The app may close its
 *               file once the event comes (the host has read it). One file call of the app's in flight: its FS calls
 *               answer BUSY while the file is being read.
 *   PIX_INFO    `pix`: img_w x img_h its size; result 0 ready, 1 being decoded, or the decode's VY_GUI_IMAGE_E_*
 *   PIX_DECODE_INTO  as PIX_DECODE, but into a box of the app's picture `pix` (a grid's thumbnails in one picture):
 *               the box at (x, y), surf_w x surf_h; clip_x VY_GUI_PIX_INTO_FILL (the box filled, the picture cropped
 *               to its shape, centred) or VY_GUI_PIX_INTO_FIT (the whole picture inside it, centred, `bg` around);
 *               each box pixel the average of the picture's under it. result = a ticket (> 0, a picture's handle
 *               that holds nothing of its own: it counts among the app's pictures until its event; PIX_FREE stops
 *               it) -- VY_EV_GUI_IMAGE's `pix`, with w x h the part of the box the picture covers. Nothing outside
 *               the box is touched.
 *   PIX_SCALE   result = the glass pixels one of the app's units covers, q8 (256: one; an app in dp on a glass the
 *               shell scales: more) -- what a picture's size is reckoned in to show it 1:1; img_w = the glass's
 *               pixels per inch (0: not known) -- what a ruler is drawn by; img_h = VY_GUI_PIX_SCALE_DEVPX when the
 *               shell takes draw-IR BLIT_IMG's VY_DRAW_BLIT_FLAG_DEVICE_PX (an image at the glass's own pixels).
 *               Answered with or without pictures (VY_DRAW_VIEW).
 *   PIX_DECODE_MEM  (VY_PIX_DECODE_MEM) the encoded file in the app's memory (src_off / src_len, as DECODE takes it)
 *               decoded, in the call, into a new picture of `cf` at its own size, `bg` under what is transparent:
 *               no pixels of it pass through the app's memory. surf_stride = the most bytes of pixels the picture
 *               may hold (0: no limit of the app's): one wider than that holds a row of fails VY_GUI_IMAGE_E_SIZE,
 *               one taller is cut at the bottom to the rows that fit. result = its handle (> 0), also in `pix`,
 *               img_w x img_h the picture's size; a JPEG cut short is a picture all the same (what it had, the rest
 *               grey). A system without the op answers VY_GUI_IMAGE_E_ARG. */
#define VY_GUI_IMAGE_OP_PIX_NEW    2u
#define VY_GUI_IMAGE_OP_PIX_FREE   3u
#define VY_GUI_IMAGE_OP_PIX_WRITE  4u
#define VY_GUI_IMAGE_OP_PIX_DECODE 5u
#define VY_GUI_IMAGE_OP_PIX_INFO   6u
#define VY_GUI_IMAGE_OP_PIX_DECODE_INTO 7u
#define VY_GUI_IMAGE_OP_PIX_SCALE  8u
#define VY_GUI_IMAGE_OP_PIX_DECODE_MEM 9u
#define VY_GUI_PIX_SCALE_DEVPX     1u   /* PIX_SCALE's img_h: BLIT_IMG takes VY_DRAW_BLIT_FLAG_DEVICE_PX */
#define VY_GUI_PIX_INTO_FILL       0
#define VY_GUI_PIX_INTO_FIT        1
#define VY_GUI_PIX_MAX             8u
#define VY_GUI_IMAGE_KIND_PNG    1u
#define VY_GUI_IMAGE_KIND_JPEG   2u
#define VY_GUI_IMAGE_E_FORMAT  (-1)   /* neither PNG nor JPEG, or nothing of it readable */
#define VY_GUI_IMAGE_E_CORRUPT (-2)   /* malformed / truncated (a JPEG's missing part is grey) */
#define VY_GUI_IMAGE_E_UNSUP   (-3)   /* arithmetic / lossless / 12-bit / CMYK JPEG */
#define VY_GUI_IMAGE_E_SIZE    (-4)   /* larger than VY_GUI_IMAGE_MAX_DIM */
#define VY_GUI_IMAGE_E_NOMEM   (-5)   /* the host's work memory */
#define VY_GUI_IMAGE_E_ARG     (-6)   /* bad op / format / alignment, file and surface overlap */
#define VY_GUI_IMAGE_MAX_DIM   2048u
typedef struct sc_gui_image_s{
  uint32_t src_off, src_len;   /* the encoded file */
  uint32_t surf_off;           /* DECODE: the surface's first pixel (2-aligned RGB565, 4-aligned ARGB8888) */
  uint32_t surf_stride;        /* bytes from one row to the next */
  uint16_t surf_w, surf_h;     /* pixels */
  int16_t  x, y;               /* where the image's top-left pixel lands on the surface */
  int16_t  clip_x, clip_y;     /* the clip, surface coordinates; clip_w or clip_h 0: the whole surface */
  int16_t  clip_w, clip_h;
  uint32_t bg;                 /* 0xRRGGBB under transparent pixels (RGB565) */
  uint8_t  op;                 /* VY_GUI_IMAGE_OP_* */
  uint8_t  cf;                 /* VY_DRAW_IMG_CF_RGB565 or VY_DRAW_IMG_CF_ARGB8888 */
  uint8_t  _pad[2];
  /* reply */
  int32_t  result;             /* 0 or VY_GUI_IMAGE_E_* */
  uint16_t img_w, img_h;
  uint8_t  kind;               /* VY_GUI_IMAGE_KIND_* */
  uint8_t  alpha;              /* the image has transparency */
  uint8_t  _pad2[2];
  /* pictures (op >= VY_GUI_IMAGE_OP_PIX_NEW) */
  uint32_t pix;                /* the picture's handle (PIX_NEW, PIX_DECODE: reply) */
  int32_t  fs_handle;          /* PIX_DECODE: the app's FS handle on the file (and surf_w x surf_h: the size it is
                                * wanted at least) */
} __PACKED__ sc_gui_image_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_gui_image_t, 60);

/* A picture's decode ended: `result` 0 (the picture is ready, w x h; the file was img_w x img_h) or a
 * VY_GUI_IMAGE_E_* (a JPEG cut short: VY_GUI_IMAGE_E_CORRUPT, what it had decoded, the rest grey). */
typedef struct {
  uint32_t pix;
  int32_t  result;
  uint16_t w, h;               /* the picture */
  uint16_t img_w, img_h;       /* the file's own size */
  uint8_t  kind;               /* VY_GUI_IMAGE_KIND_* */
  uint8_t  shift;              /* the reduction: 1 << shift */
  uint8_t  _pad[2];
} ev_gui_image_t;
VY_ASSERT_STRUCT_SIZE(ev_gui_image_t, 20);

/* GUI.font_open request/reply (see VY_SC_GUI_FONT_OPEN). All metric fields
 * are in pixels at the *LVGL convention* (size_px == em pixels). The
 * `internal_size_px` reply is the size_px the host wants the guest to
 * send in subsequent font_glyph_dsc / OP_GLYPH calls so its existing
 * rasterizer scale convention matches what LVGL just laid out for. */
typedef struct sc_gui_font_open_s{
  uint32_t name_off;       /* guest-relative offset of font name UTF-8 bytes; 0 = default */
  uint16_t name_len;
  uint16_t size_px;   /* requested em pixel size (LVGL convention) */
  /* reply: */
  int16_t  ok;             /* 1 = open succeeded, 0 = failure */
  uint16_t internal_size_px;
  int16_t  line_height;
  int16_t  base_line;
  int16_t  ascent;
  int16_t  descent;
  int16_t  cap_height;
} __PACKED__ sc_gui_font_open_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_gui_font_open_t, 28);

/* GUI.font_glyph_dsc request/reply (see VY_SC_GUI_FONT_GLYPH_DSC). */
typedef struct sc_gui_font_glyph_dsc_s{
  uint16_t internal_size_px;
  uint16_t _pad;
  uint32_t codepoint;
  /* reply: */
  int16_t  found;          /* 1 = glyph present, 0 = missing */
  int16_t  adv_w;
  int16_t  box_w;
  int16_t  box_h;
  int16_t  ofs_x;
  int16_t  ofs_y;
} __PACKED__ sc_gui_font_glyph_dsc_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_gui_font_glyph_dsc_t, 28);

/* GUI.text request/reply (see VY_SC_GUI_TEXT). */
enum {
  VY_GUI_TEXT_OP_SIZE        = 0,   /* lv_text_get_size: r0 = w, r1 = h */
  VY_GUI_TEXT_OP_NEXT_LINE   = 1,   /* lv_text_get_next_line: r0 = bytes, r1 = used width */
  VY_GUI_TEXT_OP_WIDTH       = 2,   /* lv_text_get_width: r0 = width */
  VY_GUI_TEXT_OP_WIDTH_FLAGS = 3,   /* lv_text_get_width_with_flags: r0 = width */
};
#define VY_GUI_TEXT_E_NOSVC   (-1)  /* no host text service */
#define VY_GUI_TEXT_E_RANGE   (-2)  /* the text is not in guest memory */
#define VY_GUI_TEXT_E_OP      (-3)  /* unknown op */
#define VY_GUI_TEXT_E_BUDGET  (-4)  /* the work allowance ran out: the answer is unreliable */
#define VY_GUI_TEXT_MAX_BYTES 65536u /* text past this is not read */
typedef struct sc_gui_text_s{
  uint32_t txt_off;        /* guest offset of the text */
  uint32_t txt_len;        /* bytes there: the text up to, not including, its NUL */
  uint32_t len;            /* NEXT_LINE: bytes to scan; WIDTH*: bytes to measure */
  int32_t  letter_space;
  int32_t  line_space;     /* SIZE */
  int32_t  max_width;      /* SIZE, NEXT_LINE */
  uint16_t size_px;        /* the font's internal size (FONT_OPEN's internal_size_px) */
  int16_t  line_height;    /* the font's line height (SIZE) */
  uint8_t  op;             /* VY_GUI_TEXT_OP_* */
  uint8_t  flags;          /* lv_text_flag_t */
  /* reply: */
  int16_t  status;         /* 0, or VY_GUI_TEXT_E_* (results 0 unless E_BUDGET) */
  int32_t  r0;
  int32_t  r1;
} __PACKED__ sc_gui_text_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_gui_text_t, 60);

/* GUI.geom request/reply (see VY_SC_GUI_GEOM), answered in place. */
enum {
  VY_GUI_GEOM_OP_SCROLLBAR = 0,     /* sb -> sb_out */
};
#define VY_GUI_GEOM_E_NOSVC  (-1)   /* no host geometry service */
#define VY_GUI_GEOM_E_OP     (-3)   /* unknown op */
typedef struct sc_gui_geom_s{
  uint8_t  op;
  uint8_t  _pad;
  int16_t  status;                  /* reply: 0 or VY_GUI_GEOM_E_* */
  union {
    struct {                        /* in: lv_obj_get_scrollbar_area past its early returns */
      int32_t x1, y1, x2, y2;       /* coords */
      int32_t st, sb, sl, sr;       /* scroll top/bottom/left/right */
      int16_t pad_t, pad_b, pad_l, pad_r;   /* LV_PART_SCROLLBAR */
      int16_t thickness, length, min_size, _p16;
      uint8_t mode, dir, active_dir, rtl;
    } sb;
    struct { int32_t hor[4], ver[4]; } sb_out;   /* out: x1,y1,x2,y2 each, empty = 0,0,-1,-1 */
  };
} __PACKED__ sc_gui_geom_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_gui_geom_t, 60);

/* GUI.tree_build request/reply (see VY_SC_GUI_TREE_BUILD). All offsets are
 * guest-relative; desc/lays may resolve through the Design-B asset window
 * (flash-resident tables), out must be writable guest RAM. parent is a
 * packed vyr_handle_t ((gen << 16) | id); 0xFFFFFFFF = build roots. The
 * host writes result: 0 = ok, negative = validation/build error (partial
 * subtree may remain attached, same as a guest-side buffer-full build). */
typedef struct sc_gui_tree_build_s{
  uint32_t ctx_off;             /* the guest's vyr_ctx_t (as REGISTER_CTX) */
  uint32_t desc_off;            /* vy_gui_tdesc_t[count] */
  uint32_t lays_off;            /* vyr_layout_t[lay_count] */
  uint32_t args_off;            /* vy_gui_targ_t[arg_n], 0 = none */
  uint32_t out_off;             /* vyr_handle_t[count], 0 = not wanted */
  uint32_t parent;              /* packed handle; 0xFFFFFFFF = roots */
  uint16_t count;
  uint8_t  lay_count;
  uint8_t  arg_n;
  int32_t  result;
} __PACKED__ sc_gui_tree_build_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_gui_tree_build_t, 32);

/* GUI.emit_key request/reply (see VY_SC_GUI_EMIT_KEY). IME guests fill
 * either:
 *   - text event: key_code = 0, text_len = 1..4, text = UTF-8 bytes
 *   - special event: key_code = VY_KEY_* (non-zero), text_len = 0
 *
 * is_down: 1 for the press, 0 for release. Most IMEs fire one press
 * event per tap; the host need not wait for a release to deliver the
 * effective edit.  The host writes `result` (0 = ok, negative = error).
 */
typedef struct sc_gui_emit_key_s{
  uint32_t key_code;            /* VY_KEY_* (non-zero) or 0 if text */
  char     text[5];             /* UTF-8 bytes, NUL when text_len > 0 */
  uint8_t  text_len;            /* 0 for special, 1..4 for text events */
  uint8_t  is_down;             /* 1 = press, 0 = release */
  int8_t   result;              /* 0 = delivered, negative = no target */
  uint8_t  _pad[3];
} __PACKED__ sc_gui_emit_key_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_gui_emit_key_t, 28);

/* GUI.frame_tick event payload: kernel-driven per-frame inputs the guest
 * needs to build the tree. Pointer state is mouse/touch position + button
 * state at frame-start. screen_w/h come from the host display surface. */
typedef struct{
  int16_t  pointer_x;        /* strip-local x; -1 = pointer not in strip */
  int16_t  pointer_y;        /* strip-local y; -1 = pointer not in strip */
  uint8_t  pointer_down;     /* 0 = up, 1 = down */
  union{
    struct{
      uint8_t did_render: 1;
      uint8_t did_interact: 1;
      uint8_t full_redraw: 1;
    };
    uint8_t  reserved;
  };
  int16_t  screen_w;
  int16_t  screen_h;
  uint32_t frame_index;
  uint32_t now_ms;
  float    delta_time;
  float    scroll_x;         /* wheel/trackpad horizontal delta this frame */
  float    scroll_y;         /* wheel/trackpad vertical delta this frame */
  /* Key/text input — host forwards the latest event of each kind this
   * frame (clay_lite KEY/TEXT inputs are "last write wins" so collapsing
   * a queue into one slot is semantically faithful). Guest should pass
   * these to clay_lite_route_key_input from its event_handler. */
  uint32_t key_code;         /* VY_KEY_* for special keys, 0 if none */
  uint8_t  key_is_down;      /* 1 = key was pressed, 0 = released */
  uint8_t  text_len;         /* UTF-8 byte count (0 = no text event) */
  char     text[5];          /* UTF-8 bytes, NUL-terminated when text_len > 0 */
  /* Held-key bitmap (VY_KEYBIT_*): the full set of keys currently down this
   * frame, maintained by the platform via key-down/key-up. Unlike key_code
   * (last event only) this expresses SIMULTANEOUS presses — a held key stays
   * set when another is pressed. 0 when no game keys are held. */
  uint32_t key_mask;
  /* ABI 4: the app's contacts. The shell gives each finger to what it landed
   * on, so an app sees only its own: pointer_* is its PRIMARY contact (its
   * first finger; when that lifts the pointer goes up and stays up until
   * every finger of the app is up -- a second finger never moves it),
   * touch_n = the app's contacts down (0..5), touch2_* = its second by press
   * order, valid when touch_n >= 2 or touch2_flags has RELEASE. Ids are the
   * app's own: unique while down, the same from PRESS to RELEASE (never the
   * panel's). Coordinates are viewport-local and NOT clamped: a drag may leave
   * the viewport and go negative; whether a finger is there is told by
   * touch_n, pointer_down and the flags, never by -1 (pointer_x/y are -1 only
   * with no contact and no hover). More contacts: VY_EV_GUI_TOUCH. */
  uint8_t  touch_n;
  uint8_t  touch2_id;
  uint8_t  touch2_flags;     /* VY_GUI_TOUCHF_* */
  int16_t  touch2_x;
  int16_t  touch2_y;
  /* ABI 4 (formerly zero bytes): the primary's id and flags, so a guest can
   * tell its press, lift and cancel frames without the second contact. */
  uint8_t  pointer_id;       /* 0 = no contact (a hover, or nothing)         */
  uint8_t  pointer_flags;    /* VY_GUI_TOUCHF_*                              */
} __PACKED__ ev_gui_frame_tick_t;

#define VY_GUI_TOUCHF_DOWN     0x01u
#define VY_GUI_TOUCHF_PRESS    0x02u   /* first frame of the contact */
#define VY_GUI_TOUCHF_RELEASE  0x04u   /* the frame it lifted         */
#define VY_GUI_TOUCHF_CANCEL   0x08u   /* with RELEASE: the shell took the contact (an alert
                                        * opened, the app left the front, a slide began over
                                        * it) -- a guest built before this flag sees a lift */

/* GUI.touch event payload (ABI 4): the app's contacts (see ev_gui_frame_tick_t
 * for whose they are, their ids and their coordinates). */
typedef struct{
  uint8_t id;
  uint8_t flags;             /* VY_GUI_TOUCHF_* */
  int16_t x, y;              /* viewport coordinates, not clamped */
} __PACKED__ vy_gui_touch_pt_t;

typedef struct{
  uint8_t           count;   /* entries in pt[] (down, or just lifted / cancelled) */
  uint8_t           primary; /* index of the primary contact, 0xFF = none */
  vy_gui_touch_pt_t pt[5];
} __PACKED__ ev_gui_touch_t;

VY_ASSERT_STRUCT_SIZE_LTE(ev_gui_touch_t, 60);

/* GUI.damage event payload: up to VY_GUI_DAMAGE_MAX rects in viewport
 * coordinates, clipped to the viewport. More in one frame arrive as their
 * bounding box. */
#define VY_GUI_DAMAGE_MAX 7
typedef struct{
  int16_t x, y, w, h;
} __PACKED__ vy_gui_rect_t;

typedef struct{
  uint8_t       count;   /* rects in r[] (1..VY_GUI_DAMAGE_MAX) */
  uint8_t       _pad;
  vy_gui_rect_t r[VY_GUI_DAMAGE_MAX];
} __PACKED__ ev_gui_damage_t;

VY_ASSERT_STRUCT_SIZE_LTE(ev_gui_damage_t, 60);

VY_ASSERT_STRUCT_SIZE_LTE(ev_gui_frame_tick_t, 60);

/* GUI.resize event payload: new viewport in pixels. Fired before the next
 * VY_EV_GUI_FRAME_TICK when the host detects a size change. */
typedef struct{
  int16_t viewport_w;
  int16_t viewport_h;
  vy_gui_vp_info_t vp;       /* ABI 4 */
} __PACKED__ ev_gui_resize_t;

VY_ASSERT_STRUCT_SIZE_LTE(ev_gui_resize_t, 28);

/* --- AUDIO shared mailbox + request layouts ------------------------------- */

/* Audio mailbox — lives in GUEST linear memory (static BSS), registered once
 * via AUDIO.register. SPSC contract across the guest/host boundary:
 *   wr        guest-owned producer index (free-running byte count). Guest
 *             writes PCM (or synth IR ops) into the ring, then release-
 *             stores wr.
 *   rd        host-written MIRROR of the consumer index. The host keeps its
 *             authoritative copy internally and never reads this field back
 *             (hostile-guest rule); guests read it to size their writes.
 *   underruns host: count of fills that zero-padded. Includes intentional
 *             idle (a guest that writes nothing plays silence) — it is a
 *             diagnostic, not an error signal. PCM mode only.
 *   flags     host: VY_AUDIO_SHM_F_ACTIVE while the stream is attached.
 *   play_pos  host: current synthesizer sample clock (free-running, counts
 *             frames at actual_rate). SYNTH mode only; updated once per
 *             audio block (~10-43 ms granularity). Guests schedule ops
 *             relative to this.
 *   low_mark  guest: PCM mode, with VY_AUDIO_REGF_LOW_EV -- bytes; when the
 *             unplayed bytes in the ring fall under it the host sends
 *             VY_EV_AUDIO_LOW, once per fall. 0: never. (Was reserved, zero.) */
/* NOT __PACKED__: all members are u32 so the layout is identical on both
 * sides anyway, and natural 4-alignment lets the host's __atomic ops on
 * wr/rd/play_pos compile to plain lock-free accesses (the shm_off is
 * enforced 4-aligned at register time). */
typedef struct{
  volatile uint32_t wr;
  volatile uint32_t rd;
  volatile uint32_t underruns;
  volatile uint32_t flags;
  volatile uint32_t play_pos;
  volatile uint32_t low_mark;
  uint32_t reserved[2];
} vy_audio_shm_t;

VY_ASSERT_STRUCT_SIZE(vy_audio_shm_t, 32);

#define VY_AUDIO_SHM_F_ACTIVE 0x1u

/* Stream payload mode for AUDIO.register. */
#define VY_AUDIO_MODE_PCM   0u  /* ring carries interleaved s16 PCM frames */
#define VY_AUDIO_MODE_SYNTH 1u  /* ring carries synth IR ops (vy_synth_ir.h):
                                 * the host runs a chip-style synthesizer in
                                 * the fill path; guest cost is O(events).
                                 * Ring must start with the VSIR preamble. */

/* AUDIO.register request/reply. In PCM mode the ring holds interleaved s16
 * PCM frames (mono is expanded to stereo by the host fill). In SYNTH mode
 * it is a timestamped command timeline (see kernel/peri/vy_synth_ir.h);
 * `channels` is ignored (output is always stereo). */
typedef struct{
  uint32_t sample_rate;    /* requested Hz; 48000 recommended */
  uint32_t ring_off;       /* guest offset of the ring; 2-byte aligned
                            * (4-byte aligned in SYNTH mode) */
  uint32_t ring_bytes;     /* power of two, 256 .. 1<<20 */
  uint32_t shm_off;        /* guest offset of vy_audio_shm_t; 4-byte aligned */
  uint8_t  channels;       /* 1 or 2 (PCM mode) */
  uint8_t  mode;           /* VY_AUDIO_MODE_* */
  uint8_t  flags;          /* VY_AUDIO_REGF_* (was padding: an SDK before it sent whatever the buffer held) */
  uint8_t  _pad;
  /* reply: */
  uint32_t actual_rate;    /* achieved rate — synthesize at THIS rate */
  int32_t  result;         /* 0 ok; -1 bad args/offsets; -2 reserved (was:
                            * executor with relocatable memory — wasm3 is
                            * now admitted for dev testing; audio guests
                            * must never memory.grow); -3 transport open
                            * failed; -4 bad/missing synth stream preamble
                            * (SYNTH mode); VY_AUDIO_E_NOPERM: the app has no
                            * AUDIO permission; VY_AUDIO_E_FOCUS: the app is
                            * not in the foreground (audio follows focus) */
} __PACKED__ sc_audio_register_t;

#define VY_AUDIO_E_NOPERM  (-5)
#define VY_AUDIO_E_FOCUS   (-6)

/* sc_audio_register_t.flags */
#define VY_AUDIO_REGF_SLEEP   0x01u   /* the stream plays while the display sleeps: the app feeds it from events
                                       * (a timer, the network, VY_EV_AUDIO_LOW), not from frame ticks, which stop
                                       * then. Without it a SYNTH stream is paused while the display sleeps (a held
                                       * note would sound on); a PCM stream is left to play out what it holds. */
#define VY_AUDIO_REGF_LOW_EV  0x02u   /* send VY_EV_AUDIO_LOW (PCM mode; vy_audio_shm_t.low_mark) */

/* VY_EV_AUDIO_LOW's payload. */
typedef struct{
  uint32_t avail;          /* unplayed bytes in the ring when the host looked */
  uint32_t low_mark;       /* the mark it fell under */
} __PACKED__ ev_audio_low_t;

VY_ASSERT_STRUCT_SIZE_LTE(ev_audio_low_t, 28);

VY_ASSERT_STRUCT_SIZE_LTE(sc_audio_register_t, 28);

typedef struct{
  int32_t result;          /* 0 ok; -1 caller is not the registered owner */
} __PACKED__ sc_audio_unregister_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_audio_unregister_t, 28);

typedef struct{
  uint8_t volume;          /* 0..100 (75 = codec 0 dB) */
  uint8_t mute;            /* 0/1 */
  uint8_t _pad[2];
  int32_t result;          /* 0 ok; -1 caller is not the registered owner */
} __PACKED__ sc_audio_ctrl_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_audio_ctrl_t, 28);

/* ── SNS group: sensors ─────────────────────────────────────────────────── */

/* Sensor types, one line each: X(NAME, id, axes, unit). A value is an int32 of the unit. The axes are the
 * device frame of the picture the app draws: X to the right, Y up, Z out of the glass -- lying flat, face up,
 * ACCEL reads z = +1000 mg (the push against gravity). New types are appended; ids never change. */
#define VY_SNS_TYPE_LIST(X) \
  X(ACCEL, 1, 3, "mg")    /* acceleration, gravity included: milli-g               */ \
  X(GYRO,  2, 3, "mdps")  /* angular rate about each axis: milli-degrees a second  */ \
  X(MAG,   3, 3, "nT")    /* magnetic field: nanotesla                             */ \
  X(TEMP,  4, 1, "mC")    /* temperature: milli-degrees Celsius (see VY_SNS_F_DIE) */ \
  X(HUMIDITY, 5, 1, "m%RH")  /* relative humidity: thousandths of a percent         */ \
  X(PRESSURE, 6, 1, "mPa")   /* air pressure: milli-pascals (101325000 at sea level) */ \
  X(GAS,      7, 1, "ohm")   /* a gas sensor's resistance (a heated metal oxide): ohms */ \
  X(LIGHT,    8, 1, "mlx")   /* ambient light: milli-lux                             */ \
  X(PROXIMITY, 9, 1, "count") /* something near the glass: the chip's own counts of its reflected light, more = nearer */
enum {
#define VY_SNS_TYPE_ENUM_(name, id, axes, unit) VY_SNS_##name = id,
  VY_SNS_TYPE_LIST(VY_SNS_TYPE_ENUM_)
#undef VY_SNS_TYPE_ENUM_
  VY_SNS_TYPE_MAX = 15     /* ids are 1..15 */
};

/* Results (int32) and a sample's status (int8). */
#define VY_SNS_OK          0
#define VY_SNS_E_NODEV   (-1)   /* no such sensor here (or a system without sensors)        */
#define VY_SNS_E_PERM    (-2)   /* the app may not: no VY_CAP_SENSORS, or the user said no  */
#define VY_SNS_E_PAUSED  (-3)   /* the app is not in front: no data now                     */
#define VY_SNS_E_WARMING (-4)   /* starting up: no valid sample yet                         */
#define VY_SNS_E_STALE   (-5)   /* the last good sample; the sensor is not answering now     */
#define VY_SNS_E_ARG     (-6)   /* a bad type or index                                      */
#define VY_SNS_E_OFF     (-7)   /* READ of a type the app has not enabled                   */

/* Sensor flags (sc_sns_info_t.flags). */
#define VY_SNS_F_DIE   0x01u    /* TEMP: the chip's die, not the room */

/* One sample. seq counts new samples (the same seq = nothing new since the last read); t_us is when it was
 * taken (microseconds, wraps); v[0..axes-1] in the type's unit, the rest 0. */
typedef struct{
  uint8_t  type;           /* VY_SNS_* (the request's type, echoed)          */
  int8_t   status;         /* VY_SNS_OK or a VY_SNS_E_*                      */
  uint8_t  axes;
  uint8_t  _pad;
  uint32_t seq;
  uint32_t t_us;
  int32_t  v[3];
} __PACKED__ vy_sns_sample_t;

VY_ASSERT_STRUCT_SIZE(vy_sns_sample_t, 24);

/* SNS.info: the index-th sensor (0, 1, ...); VY_SNS_E_NODEV past the last. Needs no permission. */
typedef struct{
  uint8_t  index;          /* request                                                     */
  uint8_t  type;           /* reply: VY_SNS_*                                            */
  uint8_t  axes;
  uint8_t  flags;          /* VY_SNS_F_*                                                 */
  int32_t  range;          /* full scale, +-, in the type's unit                         */
  uint32_t resolution_n;   /* one count, in nano-units of the type's unit                */
  uint16_t max_hz;         /* the fastest the app may ask for                            */
  uint8_t  rot;            /* quarter turns between the panel and the app's picture (0) */
  uint8_t  _pad;
  char     name[8];        /* the chip, e.g. "QMI8658" (NUL-padded, may fill all 8)      */
  int32_t  result;         /* VY_SNS_OK or VY_SNS_E_*                                    */
} __PACKED__ sc_sns_info_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_sns_info_t, 28);

/* SNS.enable: a type on at hz (capped at max_hz and the display's frame rate), or off with hz 0. */
typedef struct{
  uint8_t  type;           /* request: VY_SNS_*                                          */
  uint8_t  _pad;
  uint16_t hz;             /* request: 0 = off                                           */
  uint16_t actual_hz;      /* reply: what it will be sampled at                          */
  uint16_t _pad2;
  int32_t  result;         /* VY_SNS_OK or VY_SNS_E_*                                    */
} __PACKED__ sc_sns_enable_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_sns_enable_t, 28);

/* SNS.read: the latest sample of a type (request: s.type); the result is s.status. */
typedef struct{
  vy_sns_sample_t s;
} __PACKED__ sc_sns_read_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_sns_read_t, 28);

/* SNS.enable_at / SNS.read_at: one sensor of INFO's list by its index (a chip's type), on at hz or off with 0, and
 * its latest sample -- in the picture's axes, calibrated, as READ's. Apart from ENABLE / READ: a type on through
 * ENABLE and the same sensor on through ENABLE_AT are two requests, each read by its own call. The index is
 * INFO's: it stays a sensor's for as long as the system runs. */
#define VY_SNS_AT_MAX 32     /* sensors an app can reach this way: INFO's first 32 */
typedef struct{
  uint8_t  index;          /* request: INFO's index                                      */
  uint8_t  _pad;
  uint16_t hz;             /* request: 0 = off                                           */
  uint16_t actual_hz;      /* reply: what it will be sampled at                          */
  uint16_t _pad2;
  int32_t  result;         /* VY_SNS_OK or VY_SNS_E_*                                    */
} __PACKED__ sc_sns_enable_at_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_sns_enable_at_t, 28);

typedef struct{
  vy_sns_sample_t s;       /* reply; the result is s.status                              */
  uint8_t  index;          /* request: INFO's index                                      */
  uint8_t  _pad[3];
} __PACKED__ sc_sns_read_at_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_sns_read_at_t, 28);

/* SNS.chip: the chip the index-th sensor is one of -- its whole name (INFO's has eight characters), where it is,
 * what else it measures, whether it is running. Needs no permission. */
#define VY_SNS_BUS_SYS   0u      /* the board's first I2C bus                                   */
#define VY_SNS_BUS_AUX   1u      /* ... its second                                              */
#define VY_SNS_BUS_NONE  0xFFu   /* on no bus (a host's simulated chip)                         */
#define VY_SNS_BUS_SOC   0xFEu   /* in the processor itself (its own temperature sensor)        */
enum { VY_SNS_CHIP_IDLE = 0,     /* standing by (nobody reads it)                               */
       VY_SNS_CHIP_STARTING,     /* being started                                               */
       VY_SNS_CHIP_ON,           /* sampling                                                    */
       VY_SNS_CHIP_LOST };       /* it stopped answering: tried again at growing intervals      */
typedef struct{
  uint8_t  index;          /* request: INFO's index                                      */
  uint8_t  chip;           /* reply: the chip's number (0, 1, ...): one chip's sensors share it */
  uint8_t  bus;            /* VY_SNS_BUS_*                                               */
  uint8_t  addr;           /* its 7-bit address on that bus (0 on none)                  */
  uint16_t types;          /* what it measures: bit n = type n (VY_SNS_*)                */
  uint8_t  state;          /* VY_SNS_CHIP_*                                              */
  uint8_t  _pad;
  char     name[16];       /* "ISM330DHCX", NUL-terminated                               */
  int32_t  result;         /* VY_SNS_OK or VY_SNS_E_NODEV                                */
} __PACKED__ sc_sns_chip_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_sns_chip_t, 28);

/* Where the device is (VY_SC_LOC_GET). */
enum { VY_LOC_SRC_NONE = 0, VY_LOC_SRC_IP = 1, VY_LOC_SRC_GNSS = 2, VY_LOC_SRC_TEST = 3 };
#define VY_LOC_OK         0
#define VY_LOC_E_NONE   (-1)   /* no fix yet (no network so far, the lookup failed)                  */
#define VY_LOC_E_PERM   (-2)   /* the app may not: no VY_CAP_LOCATION, or the user said no          */
#define VY_LOC_E_NOSYS  (-3)   /* a system without the service                                      */
typedef struct {
  int32_t  lat_e7, lon_e7;     /* degrees x 10^7 (WGS 84)                                           */
  uint32_t acc_m;              /* how far off it may be, metres                                     */
  uint32_t age_ms;             /* since it was found                                                */
  uint8_t  source;             /* VY_LOC_SRC_*                                                      */
  uint8_t  _pad[3];
  int32_t  result;             /* VY_LOC_OK or VY_LOC_E_*                                           */
} __PACKED__ sc_loc_t;
VY_ASSERT_STRUCT_SIZE(sc_loc_t, 24);

/* ── PWR group: the battery and wake locks ──────────────────────────────── */
#define VY_PWR_OK          0
#define VY_PWR_E_NODEV   (-1)   /* a system built without the power service                     */
#define VY_PWR_E_PERM    (-2)   /* the app may not: no VY_CAP_POWER, or the user said no        */
#define VY_PWR_E_ARG     (-3)   /* a bad lock kind                                              */

/* PWR.info: charge, as the kernel's VY_PWR_CHG_*; ext, as its VY_PWR_EXT_* */
#define VY_PWR_INFO_CHG_UNKNOWN      0
#define VY_PWR_INFO_CHG_DISCHARGING  1
#define VY_PWR_INFO_CHG_CHARGING     2
#define VY_PWR_INFO_CHG_FULL         3
#define VY_PWR_INFO_CHG_NOT_CHARGING 4
#define VY_PWR_INFO_EXT_UNKNOWN      0
#define VY_PWR_INFO_EXT_NO           1
#define VY_PWR_INFO_EXT_YES          2
#define VY_PWR_INFO_F_BATTERY   0x01u   /* a battery is read (else the rest is not known)            */
#define VY_PWR_INFO_F_ESTIMATED 0x02u   /* pct comes from the voltage, not a gauge                   */
#define VY_PWR_INFO_F_STALE     0x04u   /* the source stopped answering: the last values             */
#define VY_PWR_INFO_F_LOW       0x08u   /* at or under 15 %, not charging                            */
#define VY_PWR_INFO_F_CRITICAL  0x10u   /* at or under 5 %, not charging: wake locks do not count    */
#define VY_PWR_INFO_PCT_NONE    255u
#define VY_PWR_INFO_NA          (-32768)

typedef struct{
  uint16_t mv;             /* reply: the battery's voltage, 0 = not known                          */
  uint8_t  pct;            /* reply: 0-100, VY_PWR_INFO_PCT_NONE = not known                        */
  uint8_t  charge;         /* reply: VY_PWR_INFO_CHG_*                                              */
  uint8_t  ext;            /* reply: VY_PWR_INFO_EXT_*                                              */
  uint8_t  flags;          /* reply: VY_PWR_INFO_F_*                                                */
  int16_t  ma;             /* reply: + into the battery; VY_PWR_INFO_NA                             */
  int16_t  temp_dc;        /* reply: tenths of a degree C; VY_PWR_INFO_NA                           */
  int16_t  die_dc;         /* reply: a PMIC's own temperature, tenths of a degree C; VY_PWR_INFO_NA (a system
                            * before this field left it 0: an app takes 0 as not known too)                */
  int32_t  result;         /* VY_PWR_OK or VY_PWR_E_*                                               */
  /* appended (a system before them leaves them as the app set them: 0 = not known) */
  uint16_t vbus_mv;        /* reply: the outside supply's voltage where a PMIC measures it, 0 = not known */
  uint16_t vsys_mv;        /* reply: the system rail's, 0 = not known                               */
} __PACKED__ sc_pwr_info_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_pwr_info_t, 28);

/* PWR.wakelock: SCREEN -- the display neither dims nor sleeps while the app is in front (a critical battery
 * overrides it); SYSTEM -- for an app's background work: it holds off light sleep while the display is off, with
 * the app in front or behind (a critical battery overrides it too). It never keeps the display on. Playing audio
 * and network transfers need no lock: the kernel holds its own for them. Light sleep itself does not exist yet;
 * today a SYSTEM lock only shows in the sleep level and in Settings > Battery. A lock belongs to its app and goes
 * when the app closes, traps or is stopped, or loses VY_CAP_POWER.
 * CALL -- a call ringing or under way (VY_PWR_CALL_LOCK; needs VY_CAP_MIC as well as VY_CAP_POWER, else
 * VY_PWR_E_PERM): while it is held the app runs behind as it does in front, its microphone keeps capturing behind
 * and with the display asleep, and asleep the system keeps what a call needs -- no light sleep, the radio's power
 * save off, the full clock, the full frame rate. Taking it wakes the display and brings the app to the front (an
 * incoming call shows). It never keeps the display on, and a critical battery overrides it as it does the others.
 * A system without it answers VY_PWR_E_ARG (an app then falls back to SCREEN). */
#define VY_PWR_LOCK_SCREEN 1u
#define VY_PWR_LOCK_SYSTEM 2u
#define VY_PWR_LOCK_CALL   3u

typedef struct{
  uint8_t  kind;           /* request: VY_PWR_LOCK_*                                                */
  uint8_t  on;             /* request: 1 take, 0 give back                                          */
  uint8_t  held;           /* reply: the app's locks after the call, a bit (1 << kind) each         */
  uint8_t  _pad;
  int32_t  result;         /* VY_PWR_OK or VY_PWR_E_*                                               */
} __PACKED__ sc_pwr_wakelock_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_pwr_wakelock_t, 28);

/* ── MIC group: the microphone ──────────────────────────────────────────── */
#define VY_MIC_OK          0
#define VY_MIC_E_NODEV   (-1)   /* no microphone on this device, or a system built without capture  */
#define VY_MIC_E_PERM    (-2)   /* the app may not: no VY_CAP_MIC, or the user said no               */
#define VY_MIC_E_ARG     (-3)   /* a bad rate, channel count, ring or mailbox                       */
#define VY_MIC_E_BUSY    (-4)   /* the microphone is in use: the shell's tester or another app      */

/* vy_mic_shm_t.state */
#define VY_MIC_ST_RUNNING  1u   /* in front: the ring fills                                          */
#define VY_MIC_ST_PAUSED   2u   /* in the background: nothing captured, the microphone released      */
#define VY_MIC_ST_STOPPED  3u   /* the host let it go (the permission revoked): open again to resume */

/* sc_mic_open_t.flags */
#define VY_MIC_F_AEC       0x01u  /* take what the speaker plays out of the frames (echo cancellation, for calls):
                                     granted where the system has it, at up to 16 kHz -- vy_mic_shm_t.aec says so;
                                     the frames come 8 ms later */

/* The mailbox in the app's memory (4-aligned). The host writes all but rd; the app writes rd only. Bytes are s16
 * mono frames; wr and rd run free (the ring's offset is the count modulo its size). A gap in the sound -- paused and
 * resumed, the rate changed under the capture -- steps gen. */
typedef struct {
  volatile uint32_t wr;           /* host: bytes written, free-running                                */
  volatile uint32_t rd;           /* app: bytes read, free-running                                    */
  volatile uint32_t overruns;     /* host: frames dropped because the ring was full                   */
  volatile uint32_t gen;          /* host: steps at every gap                                         */
  volatile uint32_t actual_rate;  /* host: the frames a second in the ring                            */
  volatile uint32_t state;        /* host: VY_MIC_ST_*                                                */
  volatile uint16_t peak, rms;    /* host: the level of the frames the last frame edge wrote (0..32767) */
  volatile uint32_t aec;          /* host: 1 while echo cancellation runs on the frames (VY_MIC_F_AEC granted) */
} vy_mic_shm_t;

VY_ASSERT_STRUCT_SIZE(vy_mic_shm_t, 32);

typedef struct{
  uint32_t sample_rate;    /* request: wanted, 8000..48000 (the reply's actual_rate may differ)    */
  uint32_t ring_off;       /* request: the ring in the app's memory: 2-aligned, 256..65536 bytes, a power of two */
  uint32_t ring_bytes;
  uint32_t shm_off;        /* request: the vy_mic_shm_t, 4-aligned                                  */
  uint8_t  channels;       /* request: 1 (mono)                                                     */
  uint8_t  flags;          /* request: VY_MIC_F_*                                                   */
  uint8_t  _pad[2];
  int32_t  result;         /* reply: VY_MIC_OK or VY_MIC_E_*                                        */
  uint32_t actual_rate;    /* reply                                                                 */
} __PACKED__ sc_mic_open_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_mic_open_t, 28);

/* ── RTC group: WebRTC connections ──────────────────────────────────────── */
#define VY_RTC_OK            0
#define VY_RTC_E_NOSYS     (-1)   /* a system built without it                                          */
#define VY_RTC_E_PERM      (-2)   /* no VY_CAP_NET                                                      */
#define VY_RTC_E_ARG       (-3)   /* a bad ring, buffer, handle or ICE server                           */
#define VY_RTC_E_BUSY      (-4)   /* the app has a connection already, or the system's are all in use   */
#define VY_RTC_E_STATE     (-5)   /* not now (ANSWER before REMOTE took an offer, OFFER twice, ...)     */
#define VY_RTC_E_REFUSED   (-6)   /* the peer's description has nothing this side can take              */
#define VY_RTC_E_ROOM      (-7)   /* an output buffer is too small                                      */
#define VY_RTC_E_AUTH      (-8)   /* SIG_OPEN: not sealed with this key, or altered                     */
#define VY_RTC_E_NOKEY     (-9)   /* SIG_SEAL / SIG_OPEN before SIG_KEY                                 */

/* vy_rtc_shm_t.state */
#define VY_RTC_ST_NEW         0u
#define VY_RTC_ST_GATHERING   1u  /* OFFER / ANSWER: gathering candidates; VY_EV_RTC_DESC when done     */
#define VY_RTC_ST_CONNECTING  2u  /* checking the paths, then the DTLS handshake                        */
#define VY_RTC_ST_CONNECTED   3u  /* media flows                                                        */
#define VY_RTC_ST_FAILED      4u
#define VY_RTC_ST_CLOSED      5u

/* vy_rtc_shm_t.path: how this end's media leaves */
#define VY_RTC_PATH_DIRECT 1u     /* from this end's own address (host or server-reflexive)              */
#define VY_RTC_PATH_RELAY  2u     /* through this end's TURN allocation                                  */

/* sc_rtc_open_t.flags */
#define VY_RTC_F_RELAY_ONLY 0x01u /* only the TURN relay candidate (needs a "turn:" server): the peer never
                                     learns this end's addresses, and media always runs through the relay */

/* sc_rtc_open_t.codecs: what the app encodes and decodes */
#define VY_RTC_CODEC_PCMU  0x01u
#define VY_RTC_CODEC_PCMA  0x02u
#define VY_RTC_CODEC_OPUS  0x04u

/* One media slot: this header, then the payload (one encoded frame). Fixed stride (sc_rtc_open_t.slot_bytes). */
typedef struct {
  uint16_t len;            /* payload bytes                                                         */
  uint8_t  pt;             /* rx: its payload type                                                  */
  uint8_t  marker;         /* tx / rx: the RTP marker (the first packet of a talk spurt)            */
  uint32_t ts;             /* tx / rx: the RTP timestamp, in the codec's clock                      */
  uint16_t seq;            /* rx: the sequence number                                               */
  uint16_t _pad;
  uint32_t arrival_ms;     /* rx: when it arrived (the host's monotonic ms)                         */
} vy_rtc_slot_t;

VY_ASSERT_STRUCT_SIZE(vy_rtc_slot_t, 16);

/* The mailbox in the app's memory (4-aligned). The app writes tx_wr and rx_rd, the host the rest. Slot counts run free
 * (a slot's index is the count modulo the ring's slots). */
typedef struct {
  volatile uint32_t tx_wr;        /* app: slots written                                               */
  volatile uint32_t tx_rd;        /* host: slots taken (sent, or dropped when the app ran a ring ahead) */
  volatile uint32_t rx_wr;        /* host: slots written                                              */
  volatile uint32_t rx_rd;        /* app: slots read                                                  */
  volatile uint32_t rx_overruns;  /* host: packets dropped on a full rx ring                          */
  volatile uint32_t state;        /* host: VY_RTC_ST_*                                                */
  volatile int32_t  send_pt;      /* host: the payload type both send (-1: none yet)                  */
  volatile uint32_t clock;        /* host: its clock rate                                             */
  char              codec[12];    /* host: its name: "PCMU", "PCMA", "opus"                           */
  volatile uint32_t desc_len;     /* host: bytes of local description in the text buffer              */
  volatile uint32_t srtp_profile; /* host: the SRTP profile agreed                                    */
  volatile uint32_t tx_packets, rx_packets;
  volatile int32_t  rx_lost;      /* host: expected - received                                        */
  volatile uint32_t rx_jitter_ms, rtt_ms, remote_lost, auth_fail;
  volatile uint32_t path;         /* host: VY_RTC_PATH_* once connected (0 before)                    */
  uint32_t          _rsv[3];
} vy_rtc_shm_t;

VY_ASSERT_STRUCT_SIZE(vy_rtc_shm_t, 96);

typedef struct{
  uint32_t shm_off;        /* request: the vy_rtc_shm_t, 4-aligned                                  */
  uint32_t txt_off;        /* request: the local description's buffer                               */
  uint32_t txt_cap;        /*          its bytes, 1024..16384                                       */
  uint32_t tx_off;         /* request: the tx ring, 4-aligned, tx_slots * slot_bytes               */
  uint32_t rx_off;         /* request: the rx ring, 4-aligned, rx_slots * slot_bytes               */
  uint16_t tx_slots, rx_slots;   /* request: 2..64 each                                             */
  uint16_t slot_bytes;     /* request: the stride, 4-aligned, 64..1280 (16 + the largest payload)   */
  uint8_t  codecs;         /* request: VY_RTC_CODEC_*                                               */
  uint8_t  flags;          /* request: VY_RTC_F_*                                                   */
  uint32_t ice_off;        /* request: the ICE servers, at most one of each, ',' or ' ' between:    */
  uint32_t ice_len;        /*   "stun:host[:port]", "turn:user:pass@host[:port][?transport=udp]"     */
                           /*   (UDP; the user may hold ':'); ice_len 0: none -- host candidates only */
  int32_t  result;         /* reply: the connection's handle (> 0) or VY_RTC_E_*                    */
} __PACKED__ sc_rtc_open_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_rtc_open_t, 60);

typedef struct{
  int32_t  handle;
  uint32_t txt_off;        /* REMOTE: the peer's description (text, need not end in NUL)            */
  uint32_t txt_len;
  int32_t  result;         /* reply: VY_RTC_OK or VY_RTC_E_*                                        */
} __PACKED__ sc_rtc_op_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_rtc_op_t, 60);

typedef struct{
  uint32_t in_off, in_len;
  uint32_t out_off, out_cap;
  uint32_t out_len;        /* reply                                                                 */
  int32_t  result;         /* reply: VY_RTC_OK or VY_RTC_E_*                                        */
} __PACKED__ sc_rtc_sig_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_rtc_sig_t, 60);

typedef struct{
  int32_t  handle;
  uint32_t state;          /* VY_RTC_ST_* (VY_EV_RTC_STATE)                                         */
  uint32_t n;              /* VY_EV_RTC_DESC: desc_len; VY_EV_RTC_MEDIA: slots waiting              */
} ev_rtc_t;

#define VY_EV_RTC_STATE    0x1001u   /* ev_rtc_t: the connection's state changed                    */
#define VY_EV_RTC_DESC     0x1002u   /* ev_rtc_t: the local description is in the text buffer       */
#define VY_EV_RTC_MEDIA    0x1003u   /* ev_rtc_t: received slots wait in the rx ring                */

typedef struct{
  int32_t  result;         /* reply: VY_MIC_OK (also when nothing was open)                        */
} __PACKED__ sc_mic_close_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_mic_close_t, 28);

/* ── SPEECH group: the system's voice ────────────────────────────────────── */
#define VY_SPEECH_OK          0
#define VY_SPEECH_E_NOSYS   (-1)   /* a system without the voice                                        */
#define VY_SPEECH_E_PERM    (-2)   /* the app may not: no VY_CAP_AUDIO, or the user said no              */
#define VY_SPEECH_E_ARG     (-3)   /* a bad mailbox, text range, id, sub-op                             */
#define VY_SPEECH_E_BUSY    (-4)   /* another app holds the voice, and this one is not in front         */
#define VY_SPEECH_E_STATE   (-5)   /* not open: never opened, closed, or the voice was taken (LOST)     */
#define VY_SPEECH_E_FULL    (-6)   /* a chunk is being said and one waits: wait for VY_SPEECH_WHY_ROOM   */
#define VY_SPEECH_E_NOMEM   (-7)   /* no memory for the engine                                          */
#define VY_SPEECH_E_NODEV   (-8)   /* no audio output to speak into (the mailbox's error)               */

/* vy_speech_shm_t.state */
#define VY_SPEECH_ST_IDLE      1u   /* open, nothing to say                                             */
#define VY_SPEECH_ST_SPEAKING  2u
#define VY_SPEECH_ST_PAUSED    3u
#define VY_SPEECH_ST_HELD      4u   /* the shell speaks: the text waits, its sentence begins again after */
#define VY_SPEECH_ST_LOST      5u   /* the voice was taken (an app in front opened it, the permission revoked): OPEN again */

/* sc_speech_open_t.caps */
#define VY_SPEECH_CAP_TRAINED  0x01u   /* the trained voice speaks (else the formant voice)             */

/* sc_speech_say_t.flags */
#define VY_SPEECH_SAY_F_FLUSH  0x01u   /* in place of everything handed over before: what is being said stops */

/* sc_speech_ctrl_t.op, .flags */
#define VY_SPEECH_CTRL_PAUSE   1u   /* nothing more is said; what is queued (~40 ms) plays out            */
#define VY_SPEECH_CTRL_RESUME  2u   /* on from where it stopped; VY_SPEECH_CTRL_F_RESTART: from the sentence's start */
#define VY_SPEECH_CTRL_STOP    3u   /* everything handed over dropped, quiet at once                     */
#define VY_SPEECH_CTRL_SPEED   4u   /* speed_q8, from the next sentence                                  */
#define VY_SPEECH_CTRL_F_RESTART 0x01u

/* speed_q8: 256 is the voice's own pace */
#define VY_SPEECH_SPEED_MIN    64u
#define VY_SPEECH_SPEED_MAX    1024u

/* ev_speech_t.why: bits */
#define VY_SPEECH_WHY_ROOM   0x01u   /* a chunk was said to its end: there is room for another            */
#define VY_SPEECH_WHY_IDLE   0x02u   /* everything handed over is said                                    */
#define VY_SPEECH_WHY_HELD   0x04u   /* held by the shell's line, or speaking again after it (the state says which) */
#define VY_SPEECH_WHY_LOST   0x08u   /* the voice was taken                                               */
#define VY_SPEECH_WHY_ERROR  0x10u   /* the mailbox's error is set: what was handed over is dropped        */

/* The mailbox in the app's memory (4-aligned). The host writes every field and reads none. */
typedef struct {
  volatile uint32_t state;      /* VY_SPEECH_ST_*                                                       */
  volatile uint32_t seq;        /* steps at every change of the fields below but cur_ms                 */
  volatile uint32_t cur_id;     /* the chunk being said: its SAY's id                                   */
  volatile uint32_t cur_off;    /* the sentence being said: its bytes within that chunk                 */
  volatile uint32_t cur_len;
  volatile uint32_t cur_ms;     /* ms of that sentence rendered so far (it sounds up to ~100 ms later)  */
  volatile uint32_t done_id;    /* the last chunk said to its end (0: none yet)                         */
  volatile uint32_t queued;     /* chunks the host holds: 0..2                                          */
  volatile uint32_t restarts;   /* sentences begun again (after the shell's line, a resume from the start) */
  volatile int32_t  error;      /* VY_SPEECH_OK, or why speech stopped (VY_SPEECH_E_NODEV)              */
  uint32_t          _rsv[2];
} vy_speech_shm_t;

VY_ASSERT_STRUCT_SIZE(vy_speech_shm_t, 48);

typedef struct{
  uint32_t shm_off;        /* request: the vy_speech_shm_t, 4-aligned                               */
  uint16_t speed_q8;       /* request: the pace (0: the voice's own)                                */
  uint8_t  flags;          /* request: 0                                                            */
  uint8_t  _pad;
  int32_t  result;         /* reply: VY_SPEECH_OK or VY_SPEECH_E_*                                  */
  uint32_t text_max;       /* reply: the bytes a SAY takes at most                                  */
  uint32_t caps;           /* reply: VY_SPEECH_CAP_*                                                */
} __PACKED__ sc_speech_open_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_speech_open_t, 60);

typedef struct{
  uint32_t text_off;       /* request: the text in the app's memory (UTF-8), copied before the call returns */
  uint32_t text_len;       /* request: its bytes, 1 ..                                              */
  uint32_t id;             /* request: the app's name for the chunk (cur_id, done_id); not 0        */
  uint8_t  flags;          /* request: VY_SPEECH_SAY_F_*                                            */
  uint8_t  _pad[3];
  int32_t  result;         /* reply                                                                 */
  uint32_t taken;          /* reply: the bytes taken -- a text longer than text_max is cut after a sentence:
                              hand the rest over as the next chunk                                  */
} __PACKED__ sc_speech_say_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_speech_say_t, 60);

typedef struct{
  uint8_t  op;             /* request: VY_SPEECH_CTRL_* (one this system does not know: VY_SPEECH_E_ARG) */
  uint8_t  flags;          /* request: VY_SPEECH_CTRL_F_*                                           */
  uint16_t speed_q8;       /* request: VY_SPEECH_CTRL_SPEED's pace                                  */
  int32_t  result;         /* reply                                                                 */
} __PACKED__ sc_speech_ctrl_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_speech_ctrl_t, 60);

typedef struct{
  int32_t  result;         /* reply: VY_SPEECH_OK (also when nothing was open)                      */
} __PACKED__ sc_speech_close_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_speech_close_t, 60);

typedef struct{
  uint32_t why;            /* VY_SPEECH_WHY_*: every reason since the last event                    */
  uint32_t state;          /* VY_SPEECH_ST_*                                                        */
  uint32_t cur_id;
  uint32_t done_id;
  uint32_t queued;
} ev_speech_t;

#define VY_EV_SPEECH_UPDATE  0x1001u   /* ev_speech_t: the voice's state for the app changed          */

/* ── FS group: an app's own files ────────────────────────────────────────── */
#define VY_FS_OK          0
#define VY_FS_E_NOSYS   (-1)   /* a system without the service                                      */
#define VY_FS_E_PERM    (-2)   /* the app may not: no VY_CAP_FS, or the user said no                */
#define VY_FS_E_ARG     (-3)   /* a bad name, range, handle, flag                                   */
#define VY_FS_E_BUSY    (-4)   /* a call of this app's is in flight; the name is open; the card is in use */
#define VY_FS_E_NODEV   (-5)   /* no card, or not one this system writes to                         */
#define VY_FS_E_NOENT   (-6)   /* no such file                                                      */
#define VY_FS_E_NOSPC   (-7)   /* the card is full, or the app has what it may have                 */
#define VY_FS_E_IO      (-8)   /* the card failed (a file being written is lost; the handle is closed) */
#define VY_FS_E_NFILE   (-9)   /* too many files open                                               */
#define VY_FS_E_NOMEM   (-10)  /* no memory for the file                                            */
#define VY_FS_E_EXIST   (-11)  /* the path is there already                                         */
#define VY_FS_E_NOTEMPTY (-12) /* a directory with something in it                                  */
#define VY_FS_E_ROFS    (-13)  /* not to be changed (the card, or this part of it)                  */
#define VY_FS_E_NOTDIR  (-14)  /* a part of the path is a file, not a directory                     */
#define VY_FS_E_ISDIR   (-15)  /* a directory where a file is wanted                                */
#define VY_FS_E_NAME    (-16)  /* not a path: not UTF-8, an empty part, "." or "..", too long, too deep */
#define VY_FS_E_NOAPP   (-17)  /* no app opens files of this kind                                   */
#define VY_FS_E_RUNS    (-18)  /* the app it is for runs and cannot take it now                     */

#define VY_FS_NAME_MAX   12u   /* "12345678.123" */
#define VY_FS_O_READ     0x01u /* sc_fs_open_t.flags: one of the two                                */
#define VY_FS_O_WRITE    0x02u
#define VY_FS_CLOSE_F_DROP 0x01u   /* sc_fs_close_t.flags: a file being written is not kept          */
#define VY_FS_LIST_F_FIRST 0x01u   /* sc_fs_list_t.flags: from the first file again                  */
#define VY_FS_SCOPE_APP   0u   /* sc_fs_path_t.scope: the app's own directory                              */
#define VY_FS_SCOPE_DOCS  1u   /* ... /Documents/<the app's name>/ on the card, made on the first call: the
                                * app's documents, seen by Files and a computer (VY_CAP_FS, as its own)    */
#define VY_FS_SCOPE_CARD  2u   /* ... the whole card (VY_CAP_FS_READ)                                      */
#define VY_FS_SCOPE_GRANT 3u   /* ... the one file handed to the app (SEND, ARG): OPENP to read it, the path
                                * not looked at (VY_CAP_FS); until another is handed or the card changes   */
#define VY_FS_PATH_MAX    1024u   /* bytes of a path at most (a part: 765, the UTF-8 of 255 UTF-16 units)  */
#define VY_FS_DEPTH_MAX   32u     /* parts of a path at most                                               */
#define VY_FS_FEAT_PATHS  0x01u   /* sc_fs_info_t.feat: STAT, READDIR, OPENP, CARD and the scopes           */
#define VY_FS_FEAT_WRITE  0x02u   /* ... MKDIR, UNLINK, RENAME, OPENP to write                               */
#define VY_FS_FEAT_SYNC   0x04u   /* ... SYNC and PWRITE on a file being written                             */
#define VY_FS_FEAT_OPEN   0x08u   /* ... SEND, ARG and VY_FS_SCOPE_GRANT: open with                          */
#define VY_FS_FEAT_BULK   0x10u   /* ... a READ may carry up to VY_FS_BULK_MAX bytes (`max` stays what a WRITE
                                   * carries: an app that does not know this reads 4096 at most, as ever)      */
#define VY_FS_BULK_MAX    32768u  /* a READ's bytes at most where VY_FS_FEAT_BULK: a file streams in fewer turns */
#define VY_FS_INFO_F_FEAT 0x01u   /* sc_fs_info_t.flags: only `max` and `feat` answered, at once -- nothing begun, no event,
                                   * nothing made on the card (a system that predates the flag begins an INFO) */
#define VY_FS_A_RDONLY    0x01u   /* vy_fs_dirent_t.attr and STAT's: as the card holds them                 */
#define VY_FS_A_HIDDEN    0x02u
#define VY_FS_A_SYSTEM    0x04u
#define VY_FS_A_DIR       0x10u
#define VY_FS_A_ARCHIVE   0x20u
#define VY_FS_D_LONG      0x01u   /* vy_fs_dirent_t.flags: the name is a long name                         */
#define VY_FS_D_BAD       0x02u   /* ... a long name was there but did not check out: the short name is given */
#define VY_FS_CARD_F_RO   0x01u   /* CARD's `count`: this system does not write to the card                 */

typedef struct{
  uint32_t name_off;       /* request: the name in the app's memory                                 */
  uint16_t name_len;       /* request: its bytes, 1 .. VY_FS_NAME_MAX                               */
  uint8_t  flags;          /* request: VY_FS_O_READ or VY_FS_O_WRITE                                */
  uint8_t  _pad;
  uint32_t size_hint;      /* request: writing: the file's length if known (room for all of it is found now), else 0 */
  int32_t  result;         /* reply: VY_FS_OK = begun (VY_EV_FS_DONE carries the handle), or VY_FS_E_* */
} __PACKED__ sc_fs_open_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_fs_open_t, 60);

typedef struct{
  int32_t  handle;         /* request                                                               */
  uint32_t off;            /* request: READ: the file's byte to read from (WRITE adds at the end: 0) */
  uint32_t buf_off;        /* request: the app's buffer -- READ: filled before the event; WRITE: copied before the call returns */
  uint32_t len;            /* request: bytes, 1 .. the max INFO answers                             */
  int32_t  result;         /* reply: VY_FS_OK = begun, or VY_FS_E_*                                 */
} __PACKED__ sc_fs_rw_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_fs_rw_t, 60);

typedef struct{
  int32_t  handle;         /* request                                                               */
  uint32_t flags;          /* request: VY_FS_CLOSE_F_*                                              */
  int32_t  result;         /* reply: VY_FS_OK = begun, or VY_FS_E_*                                 */
} __PACKED__ sc_fs_close_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_fs_close_t, 60);

typedef struct{
  uint32_t name_off;       /* request                                                               */
  uint16_t name_len;
  uint16_t _pad;
  int32_t  result;         /* reply: VY_FS_OK = begun, or VY_FS_E_*                                 */
} __PACKED__ sc_fs_name_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_fs_name_t, 60);

typedef struct{
  uint32_t flags;          /* request: VY_FS_LIST_F_*                                               */
  int32_t  result;         /* reply: VY_FS_OK = begun, or VY_FS_E_*                                 */
} __PACKED__ sc_fs_list_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_fs_list_t, 60);

typedef struct{
  int32_t  result;         /* reply: VY_FS_OK = begun, or VY_FS_E_*                                 */
  uint32_t max;            /* reply: the bytes a READ or a WRITE carries at most (also when refused: 0 without the service) */
  uint32_t feat;           /* reply: VY_FS_FEAT_* (also when refused; 0 on a system that predates it: an app zeroes it first) */
  uint32_t flags;          /* request: VY_FS_INFO_F_*                                               */
} __PACKED__ sc_fs_info_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_fs_info_t, 60);

/* A call by path (STAT, READDIR, OPENP, CARD). */
typedef struct{
  uint16_t size;           /* request: sizeof(sc_fs_path_t), so later fields can be told from these  */
  uint8_t  scope;          /* request: VY_FS_SCOPE_*                                                 */
  uint8_t  flags;          /* request: OPENP: VY_FS_O_READ                                           */
  uint32_t path_off;       /* request: the path in the app's memory (CARD: none)                     */
  uint16_t path_len;       /* request: its bytes, 1 .. VY_FS_PATH_MAX                                */
  uint16_t _pad;
  uint32_t buf_off;        /* request: READDIR: the app's buffer, filled before the event            */
  uint32_t buf_len;        /* request: READDIR: its bytes (the max INFO answers at most)             */
  uint32_t arg;            /* request: READDIR: the cursor -- 0 the first entry, else the event's `aux` */
  int32_t  result;         /* reply: VY_FS_OK = begun, or VY_FS_E_*                                  */
} __PACKED__ sc_fs_path_t;

VY_ASSERT_STRUCT_SIZE(sc_fs_path_t, 28);

/* One entry of a READDIR, packed one after another in the app's buffer; each begins on 4 bytes. */
typedef struct{
  uint16_t rec_len;        /* the record's bytes, its name and padding with them: the next is this far on */
  uint8_t  attr;           /* VY_FS_A_*                                                              */
  uint8_t  flags;          /* VY_FS_D_*                                                              */
  uint32_t size;           /* a file's bytes                                                         */
  uint32_t mtime;          /* when it was last written: seconds since 1970-01-01 in the card's local time (0: not said) */
  uint16_t name_len;       /* the name's bytes (UTF-8), which follow -- NUL-terminated               */
  char     name[];
} __PACKED__ vy_fs_dirent_t;

/* A call's outcome. `result` by `op` (the call's operation id):
 *   OPEN    the handle (0 ..), or VY_FS_E_*; `size`: the file's length (reading)
 *   READ    the bytes read into the app's buffer (fewer at the file's end, 0 past it), or VY_FS_E_*
 *   WRITE   the bytes added, or VY_FS_E_* (VY_FS_E_IO: the file is lost and the handle closed)
 *   CLOSE   VY_FS_OK, or VY_FS_E_* (the file was not kept); the handle is closed either way
 *   REMOVE  VY_FS_OK, or VY_FS_E_*
 *   LIST    1: `name` and `size` are a file's; 0: no more
 *   INFO    VY_FS_OK: `size` = KiB the app's files take, `count` = how many, `aux` = KiB free on the card
 *           (0xFFFFFFFF: the card does not say)
 *   STAT    VY_FS_OK: `size` = bytes, `aux` = mtime (as vy_fs_dirent_t's), `count` = attr | flags << 8
 *   READDIR the records written (0 ..): `size` = their bytes, `aux` = the cursor for the next call, `count` = 1 once
 *           the directory has no more (none left out because the buffer was full)
 *   OPENP   as OPEN: the handle, `size` = the file's length (reading)
 *   MKDIR, UNLINK, RENAME   VY_FS_OK, or VY_FS_E_*
 *   CARD    VY_FS_OK: `size` = MiB the card holds, `aux` = MiB free, `count` = VY_FS_CARD_F_*, `name` = its label */
typedef struct{
  uint16_t op;
  int16_t  handle;         /* the call's handle (OPEN: the new one), -1 where none                  */
  int32_t  result;
  uint32_t size;
  uint32_t aux;
  uint16_t count;
  char     name[VY_FS_NAME_MAX + 1u];
  uint8_t  _pad;
} ev_fs_t;

VY_ASSERT_STRUCT_SIZE(ev_fs_t, 32);

#define VY_EV_FS_DONE  0x1001u   /* ev_fs_t: a call's outcome                                     */

/* --- NET shared state + per-op layouts ----------------------------------- */

/* Per-socket control block in GUEST memory (like vy_audio_shm_t): all u32,
 * 4-aligned, volatile; SPSC indices are free-running counters.
 *   UDP: the tx/rx counters count DATAGRAM SLOTS (vy_net_dgram_slot_t) — guest
 *        writes a slot + bumps tx_wr (host drains); host writes an rx slot +
 *        bumps rx_wr.
 *   TCP: the tx/rx counters count BYTES in the byte rings (engine-refactor path).
 * Host owns rx_wr + tx_rd (authoritative copy mirrored here); guest owns rx_rd
 * + tx_wr. state/events/err/rx_drops are host-written. */
typedef struct{
  volatile uint32_t rx_wr;     /* host producer (rx)  */
  volatile uint32_t rx_rd;     /* guest consumer (rx) */
  volatile uint32_t tx_wr;     /* guest producer (tx); TLS in-place tx: free-running PLAINTEXT produced */
  volatile uint32_t tx_rd;     /* host consumer (tx);  TLS in-place tx: ciphertext SEALED edge (placement base) */
  volatile uint32_t state;     /* VY_NET_ST_* */
  volatile uint32_t events;    /* sticky VY_NET_EV_* since last delivery */
  volatile int32_t  err;       /* last vy_net_err_t (0 = ok) */
  volatile uint32_t rx_drops;  /* datagrams/bytes dropped (ring full) */
  volatile uint32_t desc_wr;   /* TLS in-place rx: host producer of plaintext-span descriptors */
  volatile uint32_t desc_rd;   /* TLS in-place rx: guest consumer of plaintext-span descriptors */
  /* TLS in-place tx (the guest seals records straight in ctxt_tx): host publishes the ciphertext
   * ACKED edge (flow control vs tx_rd) + a set-once config. tx_cfg bit31 = negotiated 1.2 (prefix
   * 13 vs 5), [15:0] = max record body — published once at CONNECTED (0 until then). */
  volatile uint32_t tx_acked;  /* TLS in-place tx: host ciphertext acked edge */
  volatile uint32_t tx_cfg;    /* TLS in-place tx: (is_tls12<<31) | max_body  (set once at CONNECTED) */
} vy_net_shm_t;

VY_ASSERT_STRUCT_SIZE(vy_net_shm_t, 48);

/* One UDP datagram slot (guest memory). Fixed stride avoids ring-wrap framing;
 * the tx/rx rings are arrays of these indexed by (counter % nslots). addr holds
 * the peer IP (v4 in the first 4 bytes). */
typedef struct{
  uint16_t len;          /* payload bytes (0..VY_NET_DGRAM_MAX) */
  uint16_t port;         /* peer port */
  uint8_t  family;       /* VY_NET_AF_INET / INET6 */
  uint8_t  _pad[3];
  uint8_t  addr[16];     /* peer IP */
  uint8_t  payload[VY_NET_DGRAM_MAX];
} vy_net_dgram_slot_t;

VY_ASSERT_STRUCT_SIZE(vy_net_dgram_slot_t, 24u + VY_NET_DGRAM_MAX);

/* One TLS plaintext span in the guest rx ring (decrypted IN PLACE — zero copy). The host
 * produces these (shm.desc_wr) as it decrypts records; the guest consumes (shm.desc_rd) and
 * reads ctxt_rx[off .. off+len) — wrap-aware — directly. `off` is an absolute byte offset into
 * the rx ring; the guest never sees the header/tag/inner-type framing. */
typedef struct{
  uint32_t off;
  uint32_t len;
} vy_net_rxdesc_t;

VY_ASSERT_STRUCT_SIZE(vy_net_rxdesc_t, 8u);

/* Plaintext-span descriptor ring depth (host + guest must agree). The ring lives at the start of
 * the guest's third buffer region (the handshake reassembly area, idle once CONNECTED — phase
 * disjoint). Bounds outstanding decrypted-but-unconsumed records; real backpressure is the rx
 * ciphertext ring filling (the host stops decrypting + the TCP window closes). */
#define VY_NET_TLS_DESC_SLOTS  64u

/* ── DTLS unified single-buffer carve (guest + kernel must agree) ─────────────────────────────
 * A DTLS socket supplies ONE buffer of `size` bytes; the engine carves it deterministically. During
 * the handshake the buffer holds the (idle-app) handshake working set; at CONNECTED it reverts to
 * the app rings. The split is a pure function of (size, rx_rec, tx_rec) — both the kernel engine and
 * the guest call vy_net_dtls_carve() and get the SAME layout (recompute, TLS-style; no published
 * reply). A guest miscompute corrupts only its OWN buffer (self-DoS); the kernel uses its own carve
 * authoritatively. These floors MIRROR kernel/net/vy_dtls.h (static_assert'd in the bridge).
 *   rx_rec == 0 → sink/poll RX (single app decrypt buffer, no rx ring).
 *   tx_rec == 0 → tx-less (syscall-send, no tx ring; app TX staged in the flight area).         */
#define VY_NET_DTLS_HSX      416u    /* relocated bookkeeping (cookie+ec_pub+ec_peer+sid) */
#define VY_NET_DTLS_HS       3072u   /* hs reassembly FLOOR (grows with the buffer) */
#define VY_NET_DTLS_LEAF     1024u
#define VY_NET_DTLS_CHL      256u
#define VY_NET_DTLS_FLIGHT   2400u   /* outgoing-flight FLOOR (grows with the buffer) */
#define VY_NET_DTLS_LANDING  1280u   /* one inbound-record decrypt landing */
#define VY_NET_DTLS_APP      1536u   /* sink/poll single decrypt buffer (rx_rec==0 only) */
#define VY_NET_DTLS_RX_FLOOR (VY_NET_DTLS_HSX + VY_NET_DTLS_HS + VY_NET_DTLS_LEAF + VY_NET_DTLS_CHL)   /* 4768 */
#define VY_NET_DTLS_FL_FLOOR (VY_NET_DTLS_FLIGHT + VY_NET_DTLS_LANDING)                                 /* 3680 */
#define VY_NET_DTLS_TXFRAME  (VY_NET_DTLS_TXOFF + 17u)   /* per-tx-record framing reserve (hdr + tag/inner-type) */

typedef struct{
  uint32_t rx_off, fl_off, app_off;   /* region byte offsets within the buffer */
  uint32_t rx_area, fl_area;          /* phase-overlaid handshake/app regions */
  uint16_t rx_stride, rx_count;       /* compact rx app-record stride + depth (0 if rx_rec==0) */
  uint16_t tx_stride, tx_count;       /* compact tx app-record stride + depth (0 if tx_rec==0) */
} vy_net_dtls_carve_t;

/* Compact DTLS app record (connected ⇒ peer implicit, no addr header). rx: [len | plaintext];
 * tx: [len | framing(VY_NET_DTLS_TXOFF) | plaintext | tag+inner-type(17)] — guest writes plaintext
 * at +2+VY_NET_DTLS_TXOFF. Stride is from the carve, not sizeof. */
static inline uint32_t vy_net__align4(uint32_t n){ return (n + 3u) & ~3u; }
static inline int vy_net_dtls_carve(uint32_t size, uint16_t rx_rec, uint16_t tx_rec,
                                    vy_net_dtls_carve_t* c){
  uint32_t rxs = rx_rec ? vy_net__align4(2u + rx_rec) : 0u;
  uint32_t txs = tx_rec ? vy_net__align4(2u + VY_NET_DTLS_TXFRAME + tx_rec) : 0u;
  uint32_t app_extra = rx_rec ? 0u : VY_NET_DTLS_APP;
  uint32_t min = VY_NET_DTLS_RX_FLOOR + VY_NET_DTLS_FL_FLOOR + app_extra;
  if(!c || size < min) return 0;
  uint32_t rem = size - min, denom = rxs + txs;
  uint32_t d = denom ? rem / denom : 0u;
  uint32_t rx_area = VY_NET_DTLS_RX_FLOOR + d * rxs;
  uint32_t fl_area = VY_NET_DTLS_FL_FLOOR + d * txs;
  rx_area += rem - d * denom;                       /* leftover → rx-area slack (grows hs_cap) */
  c->rx_off = 0u; c->fl_off = rx_area; c->app_off = rx_area + fl_area;
  c->rx_area = rx_area; c->fl_area = fl_area;
  c->rx_stride = (uint16_t)rxs; c->rx_count = rxs ? (uint16_t)(rx_area / rxs) : 0u;
  c->tx_stride = (uint16_t)txs; c->tx_count = txs ? (uint16_t)(fl_area / txs) : 0u;
  return 1;
}

/* NET.open request/reply. rx/tx are guest offsets; for UDP they point at arrays
 * of vy_net_dgram_slot_t (rx_slots / tx_slots entries). shm_off → vy_net_shm_t
 * (4-aligned). handle: >0 packed (gen<<16 | idx), <0 error. */
typedef struct{
  uint8_t  proto;        /* VY_NET_SOCK_* */
  uint8_t  family;       /* VY_NET_AF_* */
  uint8_t  tls_mode;     /* 0 = plaintext, 1 = TLS client (TCP only); rx/tx stay plaintext */
  uint8_t  dtls_mode;    /* 0 = plain UDP, 1 = DTLS client (UDP only); slots stay plaintext */
  uint32_t rx_off;
  uint32_t rx_slots;
  uint32_t tx_off;
  uint32_t tx_slots;
  uint32_t shm_off;
  /* TLS only: guest-owned inner-TCP CIPHERTEXT rings (the wire side). The guest owns
   * every data buffer; keys + handshake + TCP/TLS bookkeeping stay kernel-only. */
  uint32_t ctxt_rx_off;
  uint32_t ctxt_rx_slots;
  uint32_t ctxt_tx_off;
  uint32_t ctxt_tx_slots;
  /* TLS/DTLS peer verification (optional; applied at open, before the handshake):
   *   verify_mode 0 = none, 1 = PIN (SPKI SHA-256), 2 = FINGERPRINT (cert SHA-256).
   *   fp_off     -> 32 expected hash bytes in guest memory (read at open when mode != 0).
   *   sni_off/len-> the SNI hostname string in guest memory (TLS only; copied at open,
   *                 also matched against the cert when verify_mode != 0). */
  uint8_t  verify_mode;
  uint16_t sni_len;
  uint32_t sni_off;
  uint32_t fp_off;
  int32_t  handle;       /* reply */
} __PACKED__ sc_net_open_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_net_open_t, 60);

/* NET.bind (local) / NET.connect (remote): handle + inline address. */
typedef struct{
  int32_t  handle;
  uint16_t port;
  uint8_t  family;       /* VY_NET_AF_* */
  uint8_t  _pad;
  uint8_t  addr[16];
  int32_t  result;       /* 0 ok, <0 vy_net_err_t */
} __PACKED__ sc_net_addr_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_net_addr_t, 60);

/* NET.close request/reply. */
typedef struct{
  int32_t handle;
  int32_t result;
} __PACKED__ sc_net_close_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_net_close_t, 60);

/* NET.send: hand the kernel ONE datagram payload by guest-memory offset — no tx ring.
 * DTLS: the record is sealed in place + sent to the connected peer (addr/port ignored).
 * Plain UDP: sent to addr/port (or the connected peer when family/addr are zero). The
 * payload at data_off is range-validated and read per call, so a syscall-send socket needs
 * no tx ring — it trades the ring's guest BSS for one direct host call per datagram. The
 * call is synchronous (guest suspended), so the payload is stable while the host reads it. */
typedef struct{
  int32_t  handle;
  uint32_t data_off;     /* guest-memory offset of the payload (read-validated per call) */
  uint16_t len;          /* payload bytes (0..VY_NET_DGRAM_MAX) */
  uint16_t port;         /* plain-UDP dest port (ignored for DTLS) */
  uint8_t  family;       /* plain-UDP dest family (ignored for DTLS) */
  uint8_t  _pad[3];
  uint8_t  addr[16];     /* plain-UDP dest IP (ignored for DTLS) */
  int32_t  result;       /* reply: bytes sent, or <0 */
} __PACKED__ sc_net_send_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_net_send_t, 60);

/* NET event payload (kernel → guest event_handler): which socket changed +
 * the coalesced readiness bits + last error. */
typedef struct{
  int32_t  handle;
  uint32_t events;       /* VY_NET_EV_* */
  int32_t  err;
} __PACKED__ ev_net_event_t;

VY_ASSERT_STRUCT_SIZE_LTE(ev_net_event_t, 60);

/* NET.resolve: look a host name up (the interface's resolver; a ".local" name
 * by mDNS). The guest names a tag; result 0 = accepted, the address then comes
 * as VY_EV_NET_RESOLVED with that tag (possibly before the next frame, from a
 * cache hit); result <0 = refused at once (no event follows). family: 0 or
 * VY_NET_AF_INET = A, VY_NET_AF_INET6 = AAAA. A dotted-quad literal needs no
 * lookup (the SDK answers it itself). */
typedef struct{
  uint32_t name_off;     /* guest offset of the name (no NUL needed) */
  uint16_t name_len;     /* 1..253 */
  uint8_t  family;
  uint8_t  _pad;
  uint32_t tag;          /* echoed in the answer */
  int32_t  result;       /* reply: 0 accepted, <0 vy_net_err_t */
} __PACKED__ sc_net_resolve_t;

VY_ASSERT_STRUCT_SIZE_LTE(sc_net_resolve_t, 60);

/* NET resolved payload (kernel -> guest event_handler). */
typedef struct{
  uint32_t tag;
  int32_t  err;          /* 0 = addr is valid, else vy_net_err_t (timeout, no such name) */
  uint8_t  family;       /* VY_NET_AF_* of addr */
  uint8_t  _pad[3];
  uint8_t  addr[16];     /* IPv4 in the first 4 bytes */
} __PACKED__ ev_net_resolved_t;

VY_ASSERT_STRUCT_SIZE_LTE(ev_net_resolved_t, 60);

#include "os_syscall_bt.h"   /* the BT group */
#include "os_syscall_shell.h"   /* the SHELL group */

#endif
