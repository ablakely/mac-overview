# Retina, renderer, and Touchégg qualification

This procedure is not yet authorized to run on CrackBook's active desktop. It
requires separate owner authorization because it opens test windows in a real
Xorg/i3 session and observes physical input/display behavior. Do not restart or
reconfigure Xorg, i3, Picom, Touchégg, DPMS, GMUX, or either GPU as part of it.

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
