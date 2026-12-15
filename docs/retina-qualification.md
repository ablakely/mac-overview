## Direct miniature click-to-focus behavior (2026-12-15)

A completed primary click on a workspace miniature uses the active layout
presentation's hit-test geometry and requests asynchronous focus for the
original i3 container ID. The overview dismisses after successful i3 reply and
remains open on rejection. Focusing occurs on click release so GTK can still
recognize a drag. Self-window IDs are rejected. The callback compiles in normal,
ASan/UBSan, and analyzer builds; complete suites pass 10/10 in each. Xvfb is
unavailable, so the pointer callback and drag/click arbitration have not been
exercised here. No active desktop was used.

## Exposé-style tabbed and stacked preview mode (2026-12-15)

The optional `Expand tabbed and stacked windows` control uses a separate i3
layout-presentation mode. It divides tabbed/stacked children into preview cells
and uses those same cells for miniature drag hit-testing. Existing i3 container
IDs are preserved; the feature does not issue layout commands. Inactive hidden
windows are never mapped or activated for pixels; a valid cached image is shown
when available, otherwise the cell is a placeholder.

Synthetic geometry tests cover tabbed and stacked containers, nested splits,
hit targets, and unchanged source geometry. Focused tests pass 4/4 and complete
normal, ASan/UBSan, and GCC analyzer suites pass 10/10. The complete application
builds in all three configurations. The Xvfb UI smoke is currently unavailable
because Xvfb is not installed on this host. The toggle's rendering and pointer
behavior, and all physical Retina/Intel claims, remain unqualified.

# Retina, renderer, and Touchégg qualification

The owner has performed an initial usability trial on CrackBook's active
desktop and reported functional and visual results in the roadmap below. The
instrumented performance and gesture measurements in this procedure remain
future work and require owner authorization because they open/move test windows
and observe physical input/display behavior. Do not restart or reconfigure
Xorg, i3, Picom, Touchégg, DPMS, GMUX, or either GPU as part of them.

## Owner-reported initial trial (2026-12-13)

Startup, i3 IPC, workspace discovery across both monitors, nested horizontal
and vertical layouts, titles and visible-window thumbnails worked. Internal
Retina and external Dell workspaces were correctly identified. The application
was tiled as an ordinary i3 window; hover flicker, stretched/pixelated terminal
thumbnails, self-inclusion, and a development-utility visual identity were
reported. Causes are unknown and no fixes have been physically re-qualified.

The reported compositor is Picom v13 revision `d87a5ba`, GLX backend, with
Intel Iris Pro P5200 / Mesa Crocus EGL hardware acceleration. GLX, Present,
RandR, Shape and Sync are available. Touchégg already provides three-finger
workspace switching; Devilspie and Devilspie2 are absent and are not
dependencies. These are owner-reported environment details, not independently
measured in this session. Do not change the active desktop configuration.

## Isolated UI regression evidence (2026-12-14)

`tests/run-i3-xvfb-smoke.sh` passed in both `--overlay` and `--classic` startup
modes against private Xvfb, i3, and D-Bus instances. It verified that overlay
mode is represented by i3's floating container tree, classic mode stays tiled,
focus-only workspace updates preserve existing rows, `--toggle` dismisses and
reopens the application, oversized workspace input is rejected without
closing it, and Escape dismisses it. The synthetic fixture used Xvfb's Cairo
renderer. It does not qualify native Intel/Picom rendering, Retina preview
quality, physical hover flicker, or Touchégg input. No live desktop settings
were changed.

Thumbnail painting now uses a centered contain fit so the captured client
image is not stretched to the shape of its layout cell. A unit test checks the
4:3-in-2:1 fit geometry. Recheck the reported terminal preview quality on the
owner's accelerated desktop before claiming the visible defect is resolved.

Keyed workspace reconciliation also has an isolated interaction check: the
fixture creates a second i3 workspace and verifies that the original row keeps
the same GTK object identity while the new row is added. Normal, ASan/UBSan
(`detect_leaks=0`), and GCC analyzer versions pass. This validates the row
identity logic under Xvfb only; it does not establish that physical hover
flicker has stopped. The sanitizer UI harness disables LeakSanitizer because
GTK allocations reported during forced process termination are outside the
focused address/undefined-behavior check; standalone Meson tests still use the
documented sanitizer configuration.

## Preconditions

- Confirm the owner has explicitly approved a bounded test session and has
  selected a time when opening and moving test windows is acceptable.
- Confirm the qualified kernel, internal panel mode, monitor/workspace layout,
  Picom state, and renderer (`gl` or the actual automatic GTK selection).
- Confirm the Xorg and Picom logs contain no active display errors. Do not test
  DPMS, external-cable artifacts, Radeon runtime PM, or suspend/wake behavior.
- Keep the existing cooling service active. Stop the measurement if the owner
  reports heat, the desktop becomes unresponsive, or normal input/display
  behavior changes.

## Measurements

1. Record the GTK renderer and OpenGL vendor/renderer/version using read-only
   diagnostics. Confirm the application is using Intel Iris Pro before making
   an Intel performance claim; do not force a Radeon selection.
2. Use a bounded set of disposable test windows and a fixed 2880x1800 overview
   layout. Exercise entry, Escape exit, reopen, cancellation/reversal, visible
   damage refresh, workspace switching, and the reduced-motion setting.
3. Run at least ten entry/exit cycles with Picom in its normal owner-selected
   configuration. Record animation frame-clock intervals, p50/p95/max, missed
   16.67 ms deadlines, request-to-first-frame callback, and CPU/RSS sampling.
4. Separately record capture request-to-provider completion and thumbnail
   conversion durations for visible windows. Record window dimensions and
   counts. These timings do not measure compositor presentation or scanout.
5. Test the configured Touchégg gesture only after confirming it does not
   replace or conflict with the owner's existing horizontal workspace
   gestures. Record recognition-to-command and recognition-to-first-frame
   callback; do not call this finger-to-photon latency.
6. Verify Escape, pointer navigation, workspace focus, and the existing i3
   layout still work. Close MacOverview and the synthetic clients, then confirm
   the original workspace and monitor topology remain in place.

## Reporting limits and recovery

- The isolated Xvfb+i3 smoke changes the focused workspace while the overview
  remains open, waits for both i3 snapshots to reconcile, and checks that no
  GTK user row-selection callback is emitted by programmatic selection updates.
  This is synthetic evidence for the focus feedback guard; it neither proves
  physical flicker is fixed nor qualifies actual desktop input behavior.

- GTK `after-paint` and frame-clock callbacks are not proof of X Present,
  compositor commit, vblank, or panel scanout. Report them with those exact
  names. A 60 Hz physical claim needs presentation/vblank instrumentation in a
  separately reviewed follow-up.
- Keep raw samples, renderer identity, display topology, Picom version/config
  state, and test window sizes. Compare with Xvfb results only as separate
  software-rendered baselines.
- If the renderer is not hardware accelerated, the display changes state, or
  input latency disrupts normal use, close MacOverview and stop the test. Do
  not change power, GPU, compositor, or kernel settings to force a pass.
- No fan-control, SMC, kernel, boot, firmware, DPMS, or GPU power operation is
  part of this procedure.
