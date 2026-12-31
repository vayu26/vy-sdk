/* vy_gui_abi.h — the engine-agnostic GUI guest<->host contract (the "SDK boundary").
 *
 * A guest GUI app picks ONE submission mode and emits the standard IR for it;
 * the host stays agnostic of the guest's GUI engine and dispatches purely on the
 * declared kind (a handler registry), so a new engine is a registered handler,
 * never a special case. Three planes:
 *
 *  1. CONTROL PLANE (os_syscall.h) — register, input, submit, text/font:
 *       - GUI register (sc_gui_register_ctx_t): the guest declares its kind
 *         (VY_GUI_GUEST_DRAW | _CLV3 | _VYR) and receives the viewport.
 *       - VY_EV_GUI_FRAME_TICK (ev_gui_frame_tick_t): per-frame input + time,
 *         delivered to the guest's event_handler.
 *       - VY_SC_GUI_SUBMIT (sc_gui_submit_t): a DRAW-mode guest flushes its
 *         draw-IR ring. SCENE-mode guests do NOT submit — the host renders
 *         their shared ctx post frame-tick (zero per-frame syscall).
 *       - VY_SC_GUI_MEASURE_TEXT / FONT_OPEN / FONT_GLYPH_DSC: text metrics.
 *
 *  2. DRAW IR — Tier 1 (vy_draw_ir.h) — the engine-neutral raster op vocabulary
 *     a DRAW-mode guest emits, versioned by vy_draw_stream_hdr_t per stream. The
 *     host replays it agnostic of the producer (vy_draw_replay). LVGL is one
 *     such producer today; any engine that can lower to these ops is a DRAW
 *     guest. Use this mode when the engine's layout runs in the guest.
 *
 *  3. SCENE IR — Tier 0 (the handoff contract) — a SCENE-mode guest shares a POD
 *     scene tree with the host via a ctx offset and lets the HOST run the
 *     layout+emit+render engine over it. The contract a scene engine implements:
 *       - the shared ctx + nodes use layout-stable { ptr; u32; u64 } unions so
 *         the struct is byte-identical across wasm32 (guest) and host64;
 *       - register with ctx_off pointing at that ctx;
 *       - host resolve()s guest offsets -> host pointers, runs the engine
 *         (writes the framebuffer), then unresolve()s back to offsets.
 *     Engines today: clv3 (immediate; rebuild + snapshot-diff) and vyr (retained;
 *     dirty-lists). Host-side layout => backend-flat across guest speed tiers.
 *
 * VERSIONING: VY_GUI_ABI_VERSION (os_syscall.h) gates the control-plane structs;
 * the draw IR carries VY_DRAW_IR_VERSION in every stream. An SDK build pins the
 * control-plane ABI it was written against with VY_GUI_ABI_REQUIRE(n).
 */
#ifndef VY_GUI_ABI_H
#define VY_GUI_ABI_H

#include "sys/syscall/os_syscall.h"           /* control plane: syscalls/events + VY_GUI_* */
#include "kernel/gui/draw_ir/vy_draw_ir.h"    /* Tier 1: the neutral draw-IR op vocabulary  */

/* Compile-time ABI floor for SDK consumers: errors if the headers are OLDER
 * than the ABI the guest was written for. Every ABI step is additive (new
 * fields in formerly-zero bytes, new opt-in events), so a guest written for n
 * builds against any later version. Place at file scope, e.g.
 * VY_GUI_ABI_REQUIRE(3); */
#define VY_GUI_ABI_REQUIRE(n) \
  _Static_assert((n) <= VY_GUI_ABI_VERSION, \
                 "vy_gui control-plane ABI older than this guest needs — see vy_gui_abi.h")

#endif /* VY_GUI_ABI_H */
