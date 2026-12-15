# MacOverview roadmap

## Direct preview pointer focus (2026-12-15, local)

- A completed primary click on a workspace miniature now hit-tests the active
  layout presentation and asynchronously focuses the selected original i3
  container. The overview closes only after i3 confirms the focus request; a
  stale target or command error leaves the overview open with a status message.
- The click handler waits for release so a primary-button drag can still be
  recognized by GTK's drag source. Self-window containers remain excluded.
  Expanded tabbed/stacked cells and layout-preserving cells share the same
  hit-test geometry used for drawing and drag selection.
- Full builds and all 10 Meson test executables pass in normal, ASan/UBSan, and
  GCC analyzer configurations. Existing geometry tests cover the selection IDs;
  the Xvfb UI interaction smoke cannot run because Xvfb is unavailable. Native
  pointer behavior and physical hover/focus reports remain unqualified.

## Exposé-style tabbed and stacked preview mode (2026-12-15, local)

- Added an optional `Expand tabbed and stacked windows` control. In this mode,
  children of i3 tabbed/stacked containers receive separate preview cells in a
  compact grid. Nested splits are laid out inside their expanded parent cell.
  The default layout-preserving mode remains unchanged.
- Click and drag hit-testing uses the same expanded geometry, so selection still
  targets the original i3 container IDs. The renderer does not edit the i3 tree,
  activate hidden children, or capture them by switching workspaces; unavailable
  inactive-window images remain cached or placeholders.
- Synthetic layout tests cover tabbed and stacked parents, nested split children,
  unique hit targets, and source-tree immutability. Focused tests pass 4/4 and
  complete suites pass 10/10 in normal, ASan/UBSan, and GCC analyzer builds. The
  application compiles in all three configurations. The isolated Xvfb+i3 smoke
  returned skip 77 because Xvfb is unavailable.
- No active Xorg/i3/Picom/Touchégg session was used. The new GTK toggle and its
  visual behavior remain unqualified until a disposable X server is available;
  physical hover and preview quality remain owner-recheck items.

## Restored checkout requalification (2026-12-15)

- Restored the authorized `codex/visible-preview-capture` branch at `cbbdcb3`
  because no local MacOverview checkout existed. The normal build and complete
  serial suite pass (10/10). ASan/UBSan and GCC `-fanalyzer -Werror` builds and
  complete suites also pass (10/10 each).
- The classic-mode Xvfb+i3 toggle smoke was attempted with scratch directed to
  the ignored build tree, but exited with the harness's skip code 77 before
  starting because `Xvfb` is unavailable. No cached Xvfb package, Xephyr, or
  dummy Xorg driver is available on this host. The active Xorg session was not
  used. This does not resolve the previously recorded sanitizer/analyzer
  toggle stall or qualify the UI integration on this checkout host.
- Owner-reported hover flicker and terminal preview distortion still require a
  later owner recheck on the accelerated desktop. Do not change the active
  Xorg, i3, Picom, or Touchégg session.
- Next: run the classic/overlay and Spaces-button interaction smoke when a
  disposable Xvfb server is available; keep physical hover, Retina quality,
  Touchégg recognition and 60 Hz claims open.

## Output-grouped Spaces navigation strip (2026-12-15)

- Added a horizontally scrolling Spaces strip above the workspace previews,
  grouped into panels by i3 output. Selecting a workspace button calls the
  existing asynchronous i3 workspace-focus path. The existing
  layout-preserving preview cards and classic mode remain available.
- Buttons are keyed by workspace name and retained across unrelated i3 tree
  updates; labels, focus styling, and order are reconciled in place. Removed
  workspaces are dropped, and disconnect clears both presentations. This
  avoids rebuilding the new strip for focus-only changes.
- The existing case-insensitive workspace/window search now filters the strip
  as well as the preview cards, using the same bounded per-workspace text model.
  Reconciliation refreshes each button's search text without replacing the
  button instance. Clearing search keeps buttons visible even when i3 has not
  supplied a matching tree node, so workspace navigation does not depend on
  preview data.
- Normal, ASan/UBSan, and GCC analyzer builds and complete suites pass 10/10
  each. The isolated Xvfb+i3 smoke exits with skip code 77 because Xvfb is
  unavailable on this host. The strip's real pointer interaction and screen
  presentation are therefore compile-qualified, not visually qualified.
- Output groups and buttons are retained by output/name across snapshots,
  including moving a workspace between outputs. This does not yet provide
  separate monitor-specific overview surfaces or cross-monitor window movement.
  Owner-reported physical hover flicker and terminal preview quality remain
  unverified; the active desktop was not used.

## Output-grouped Spaces reconciliation smoke (2026-12-15)

- Added an opt-in reconciliation diagnostic and a private Broadway/fake-i3
  smoke that supplies three workspaces on two outputs, then delivers a focus
  update on one output. The smoke asserts both output panels and all three
  workspace buttons are created from the initial snapshot, and the next
  snapshot creates no new panels or buttons while retaining the existing
  widgets.
- Corrected the fake tree fixture to model i3 visibility per output. The
  non-focused workspace on `eDP-1` is hidden while `3:tools` remains visible
  on `DP-1`; global focus does not incorrectly hide another output's active
  workspace.
- The Broadway smoke passes in normal, ASan/UBSan, and GCC analyzer builds.
  Complete Meson suites pass 10/10 in normal, ASan/UBSan, and GCC analyzer
  builds. Script syntax checks and `git diff --check` pass. The test uses a
  private session bus, loopback-only Broadway server, private synthetic i3
  socket, and a nonexistent X display; it does not exercise X11, Picom, mouse
  interaction, or Retina/Intel frame pacing.
- This proves widget retention for the tested focus snapshot transition; it
  does not establish that the owner's reported hover flicker is fixed. Next:
  qualify pointer interaction and classic/overlay transitions on disposable
  Xvfb when available, then revisit the physical hover and preview reports
  only with the owner. No active desktop session was used.

## Mission and scope

MacOverview is an optional, unprivileged X11 interaction layer inspired by Mission Control and Spaces, initially for i3. **Keep i3, i3.** MacOverview preserves i3's tree, configuration, assignments, keyboard shortcuts and `i3-msg` behavior, and works normally when closed. It is not a replacement window manager, dock, or desktop environment, and should also run on ordinary non-Apple Linux systems.

The first visible milestone is an overview of i3 workspaces and their tiling structure, with keyboard and pointer navigation. Previews are optional; missing preview access must never prevent workspace navigation. Entry and exit now use an optional GTK frame-clock fade.

The vertical workspace manager remains available as a classic/diagnostic
presentation. The product direction is a floating or fullscreen Mission
Control overlay with a horizontal Spaces strip, large previews, one-handed
pointer navigation, animated entry/exit and window expansion/collapse, drag
and drop, workspace menus, search, and optional application-grouped Exposé.
Opening it must not alter the i3 tree to capture or display windows. Tabbed and
stacked containers should have both layout-preserving and expanded-window
preview modes; selecting a preview focuses its existing container. Hidden
windows must never be mapped or cycled solely for capture.

On multiple monitors, provide independent overview surfaces and workspace
strips grouped by i3 output, coordinated transitions, cross-output movement,
and recovery from vertical layouts, mixed DPI/resolution, and hotplug. i3 stays
authoritative for ownership. Per-workspace tiling/floating/hybrid/tabbed/stacked
policies are exploratory and must not silently override existing i3 rules. Any
persistent policy helper would be an optional user-session component with
separately documented ownership. No dock is planned; Spotlight-like search
should build on the owner's Rofi setup.

Appearance settings should be documented and suitable for future MacApplet
integration: light/dark, Aqua-inspired and modern macOS-inspired styles,
optional Aero-like effects, accent color, dimming, transparency/blur, rounded
previews, shadows, easing/duration, and reduced motion. Effects remain
optional, with an opaque low-cost mode and no Radeon dependency.

## Current state

The repository has a GTK 4 shell, bounded i3 IPC request/event handling, separate event and request streams, reconnect/resynchronization, and bounded GET_TREE/GET_WORKSPACES parsers. The GTK interface lists workspaces, searches workspace names and window titles, renders layout-only miniatures, exposes keyboard-accessible Focus actions for up to 12 windows per workspace, switches workspaces, moves an explicitly selected window by destination selector or drag/drop, and creates or renames workspaces through validated i3 commands. Move actions exclude MacOverview itself. Successful workspace selection, window focus, and workspace creation close the overview after the i3 reply; failures leave it open. Escape dismisses the overview. A 180 ms frame-clock fade respects GTK's `gtk-enable-animations` setting. Single-instance `--toggle` is suitable for optional Touchégg `RUN_COMMAND` bindings; the Xvfb+i3 smoke verifies dismiss and reopen using a private D-Bus session.

The geometry model normalizes and clips i3 rectangles, preserves floating leaves, falls back to equal slots when geometry is missing, and caps rendered cells. The hit-test helper chooses overlapping floating leaves and rejects invalid coordinates. The memory-only preview cache marks snapshots live/cached/placeholder, rejects hidden-window captures, caps each snapshot at 24 MiB and the total cache at 64 MiB/256 entries, invalidates stale pixels on resize or window-ID generation change, and rejects late updates from older generations so they cannot replace newer snapshots. A read-only optional X11 probe detects Composite/Damage extension support and the per-screen compositor-selection owner. A checked XCB helper rejects non-viewable windows, tries the client and immediate i3 frame without requesting redirection, and returns the client crop offset. An asynchronous provider performs bounded visible capture on a worker with a private XCB connection and returns owned RGBA bytes to the caller main context; the private compositor fixture verifies visible capture success and hidden-window rejection. Private Xvfb+i3+Picom tests confirmed that the client XID can return BadMatch while its viewable frame pixmap is nameable, that the pixmap can be queried on another X connection, and that hidden windows are rejected. A checked XDamage helper negotiates the extension version before issuing damage requests, watches only viewable windows with NonEmpty reporting, acknowledges watches with checked requests, queues watch destruction without a blocking round trip, and drains at most 32 XCB events per GLib dispatch. Synthetic private Xvfb+i3+Picom tests verified initial notification, event coalescing before acknowledgement, delivery after acknowledgement, and hidden-window rejection. Normal, ASan/UBSan, and GCC -fanalyzer builds compiled and passed all nine Meson test executables; the XComposite/XDamage fixture passed in normal and ASan/UBSan builds. A bounded synchronous capture helper reads a visible client crop from the named pixmap, selects the client or frame visual, converts supported TrueColor visuals up to depth 24 to caller-owned tightly packed opaque RGBA8 bytes, caps dimensions at 8192 and source/output buffers at 24 MiB, and fails on unsupported visuals or stale crop geometry. Synthetic Picom tests assert actual dimensions and an exact known red pixel. Normal, ASan/UBSan, and analyzer builds compile the helper; normal, sanitizer, and analyzer private-display compositor fixtures pass. A small optional provider helper stores visible captures in the bounded preview cache; the private fixture verifies the snapshot survives a transition to hidden/cached state. A new asynchronous provider opens its own XCB connection on a GTask worker and returns caller-owned RGBA bytes through the originating main context. Its cache-aware completion helper checks the current XID/generation, stores valid captures, marks a completion cached if the source has since become hidden, and rejects stale generations. Private Picom fixtures exercise visible storage, hidden-state retention, and stale-result rejection. GTK now asynchronously requests captures for visible-workspace windows only, displays copied live snapshots in workspace miniatures, and keeps hidden-workspace content as cached captures. A private Xvfb+i3+Picom UI test verifies the full capture-to-GTK draw callback path renders a live thumbnail. The UI permits at most four capture jobs at once, downsamples surfaces to 256x144, and retains at most 128 rendered surfaces (about 18 MiB at the per-surface maximum). XDamage NonEmpty notifications acknowledge and trigger bounded asynchronous recapture for visible clients; StructureNotify size changes invalidate the old image and trigger a fresh capture. Each GLib callback drains at most 32 XCB events and schedules an idle continuation if more remain. The private Picom UI fixture verifies damage and resize each reach a new GTK cache update, confirms no capture occurs while the source workspace is hidden, and confirms refresh after returning to it. The normal UI fixture also verifies cached hidden-workspace drawing. Normal, ASan/UBSan, and analyzer cached-thumbnail UI coverage passes. Animation frame pacing is measured on synthetic Cairo Xvfb but remains below 60 Hz; sustained high-motion capture throughput is unmeasured.

Fifty-six synthetic cases across nine Meson test executables pass in normal builds, ASan/UBSan builds, and GCC -Wall -Wextra -Werror -fanalyzer builds. Private Unix-socket fixtures cover reconnect, invalidation, command escaping/rejection, and node focus; search/cache/X11 tests use synthetic inputs. The GUI compiles and survives a three-second GTK4 Broadway smoke run with a stub i3 socket; Broadway emitted a duplicate frame-timing warning. An optional isolated Xvfb+i3 smoke script now starts a disposable WM and verifies that MacOverview registers in its i3 tree. This host run used Cairo and emitted a Mesa DRI3-unavailable warning because Xvfb is unaccelerated. Controlled Xvfb+i3 input checks exercised workspace creation, current-workspace rename, pointer selection, and per-window Focus against a synthetic Xlib client. Controlled Xvfb+i3 input also successfully dragged the synthetic Probe Window miniature to another workspace. The i3 tree parser preserves validated 32-bit X11 client window IDs through layout cells for the optional provider; GTK preview integration is exercised against a private synthetic display; invalid negative, oversized, and non-integer IDs are rejected. In i3 JSON, `id` is the i3 container ID used by i3 commands, while `window` is the optional X11 Window ID used by X11 preview providers. The model keeps these values separate: X11 IDs must never be sent as `con_id`, and container IDs must never be passed to X11 APIs. Missing or null `window` values mean no X11 client ID is available for capture. Touchpad hardware and sustained high-motion preview throughput remain unqualified.

The private animation benchmark now sends Escape to the synthetic overview window and records the key-handler-to-first-GDK-after-paint interval. This is not physical input-to-present latency or compositor scanout. With synthetic 2880x1800 Cairo Xvfb, normal, ASan/UBSan, and analyzer builds pass all 9/9 Meson tests and the animation UI matrix with Picom disabled and enabled. The benchmark covers entry/exit reversal, Escape close, and reduced motion. Escape handler-to-after-paint samples were 0.50–0.99 ms; the animation runs generally observed 33–67 ms frame intervals and missed 16.67 ms deadlines. Adding Picom did not establish 60 Hz. Idle CPU sampled 0.00–0.50% with 0.50 percentage-point resolution; RSS was about 212 MiB normal/analyzer and 449 MiB under ASan. These figures describe the test process and Cairo virtual display only. GSK GL and Vulkan selections also ran on 2880x1800 software Xvfb: GL measured 33–83 ms median intervals and up to 133 ms maximum, with 270 MiB RSS; Vulkan measured 50–67 ms medians, up to 133 ms maximum, and about 275 MiB RSS. Picom did not improve GL measurements. Neither virtual renderer demonstrates a 60 Hz advantage or predicts Iris Pro performance. The compositor's D-Bus shutdown printed a benign “connection to the bus can't be made” message after the assertions passed. No active display or touchpad device was accessed; native Retina/Iris Pro and Touchégg qualification remain open.

## Architecture

- C with GTK 4 and GLib; Meson/Ninja build.
- i3 IPC over its documented Unix socket. Bound frame sizes, parse replies separately from events, keep event and request/reply connections independent, and resynchronize with GET_TREE after reconnect or restart.
- Preserve the full i3 tree, including split, tabbed, stacked, floating, scratchpad, output, and workspace structure.
- XComposite/XDamage is an optional pixel provider. Cooperate with Picom, do not take over its redirection, and never map hidden windows for capture.
- Copy valid visible captures into application-owned cache for hidden workspaces; represent unavailable content with explicit cached or placeholder state.
- Keep workspace model, IPC, preview provider, animation scheduling, and GTK presentation separate.
- GTK 4 is the initial native shell. The production thumbnail renderer remains undecided until a GTK-native canvas and explicit OpenGL composition prototype are measured on the active Xorg renderer.

## Milestones

### 0. Repository and protocol foundation

- Add project instructions, roadmap, license, GTK shell, Meson build, and i3 IPC frame decoder.
- [x] Test valid, incomplete, oversized, and malformed frames, bounded native-endian request encoding, fragmented input, and coalesced frames with synthetic bytes.
- No live session integration or feature claims.

### 1. i3 state model

- [x] Add bounded GET_TREE JSON parser preserving hierarchy, runtime IDs, node type/name/layout, focus/visibility flags, tiling children, and floating children.
- [x] Bound payload bytes, nesting depth, and parsed node count; add synthetic nested-layout and malformed-input tests.
- [x] Implement bounded GET_WORKSPACES parsing with validated IDs, logical numbers (including named workspace `-1`), names, output association, visibility, and focus fields.
- Preserve the hierarchy and runtime IDs.
- [x] Maintain separate request and event sockets; handle events arriving around replies.
- [x] Resynchronize after reconnect and i3 restart.
- Add synthetic fixtures for split/tabbed/stacked layouts, floating windows, scratchpad, multiple outputs, invalid JSON, truncated replies, and reordered events.

### 2. Safe navigation and actions

- [x] Show workspaces and current visibility from coordinated i3 state.
- [x] Search/filter workspace names and window titles with bounded case-folded text.
- [x] Render layout-only workspace miniatures from i3 geometry without taking window pixels.
- [x] Add keyboard/pointer row activation to focus an existing workspace using validated RUN_COMMAND; quote names safely and surface command failures.
- [x] Rebuild state from i3 events and after event-socket recovery instead of optimistically changing the model.
- [x] Add a validated container-move API with bounded IDs, escaped workspace names, and surfaced command errors.
- [x] Add a workspace destination selector with per-window Move actions using positive container IDs; reject stale and same-workspace moves and surface i3 errors. Exclude MacOverview itself so application focus cannot cause an accidental self-move.
- [x] Add tested miniature-coordinate hit testing that selects the topmost floating leaf over tiled content; reject out-of-bounds and non-finite coordinates.
- [x] Add GTK drag/drop from a miniature leaf to another workspace row, using bounded runtime node IDs and rejecting stale or same-workspace targets.
- [x] Add validated workspace create/focus and current-workspace rename commands with escaped names and surfaced i3 errors.
- [x] Add up to twelve keyboard-accessible Focus buttons per workspace using positive con_id commands.
- [x] Add GTK name entry, Create, and Rename current actions backed by the async session API.
- [x] Dismiss MacOverview after successful workspace/window selection or creation; retain the window on action failure so the error is visible.
- [x] Bind Escape to dismiss the overview and verify it in the isolated Xvfb+i3 smoke when xdotool is available.
- [x] Exercise workspace creation, current-workspace rename, pointer workspace selection, per-window Focus, explicit-source Move, and miniature drag/drop with xdotool in disposable Xvfb+i3 against a synthetic Xlib client.
- [ ] Exercise pointer/touchpad drag and drop, Move, command rejection, and keyboard navigation against a controlled i3/Xorg session.
- [x] Add `tests/run-i3-xvfb-smoke.sh` and verify app startup/window registration and Escape dismissal against a disposable Xvfb+i3 instance; it does not access the active desktop.
- [x] Cover initial snapshot, event invalidation, reconnect resynchronization, quoted workspace commands, con_id focus and move commands, and command rejection with synthetic IPC fixtures.
Synthetic IPC tests validate focus, move, create, and rename commands. Controlled GTK checks cover create, rename, workspace selection, Focus, explicit-source Move, and drag/drop of a synthetic Xlib client. Workspace selection switched to the target and removed the overview window from i3 GET_TREE. Touchpad drag and live compositor behavior remain unqualified.

### 3. Preview provider

- [x] Add an optional read-only X11 probe for Composite/Damage extensions and the per-screen compositor selection owner; it performs no redirection or capture.
- [x] Add a checked XCB helper that requires viewable client/frame windows, tolerates client BadMatch by trying the immediate frame, returns crop offsets, and never changes redirection ownership.
- [x] Add a bounded memory-only snapshot cache model with live/cached/placeholder states, hidden-capture rejection, 24 MiB per-snapshot and 64 MiB/256-entry total limits, resize invalidation, and window-ID generation invalidation.
- [x] Connect visible workspace miniatures to the optional XComposite provider after compositor ownership and visible-window behavior are qualified; retain hidden captures as cached snapshots and cap GTK surface memory.
- [x] Verify unredirected failure, Picom frame pixmap naming, cross-connection pixmap access, hidden-window rejection, and bounded RGBA pixel capture with synthetic Xvfb+i3 clients. The test emitted no pixels to the host desktop.
- [x] Add a checked visible-window XDamage watch using NonEmpty reports, explicit acknowledgement, and cleanup; verify event coalescing with a synthetic Picom client.
- [x] Copy a bounded visible client crop into application-owned RGBA8 bytes and the bounded preview cache; test actual dimensions, color, and cached visibility transition under normal, ASan/UBSan, and GCC analyzer builds.
- [x] Render bounded asynchronous visible-window captures in GTK workspace miniatures; qualify the capture-to-render path in private Xvfb+i3+Picom.
- [x] Use acknowledged XDamage NonEmpty notifications to refresh visible thumbnails without polling; coalesce while a capture is in flight and keep XCB event dispatch bounded.
- Copy captures into application-owned cache before unmap; label them cached and stale.
- [x] Invalidate after destroyed windows leave the i3 tree and on client resize; refresh when a window returns to a visible workspace.
- [x] Handle i3 restart generation boundaries explicitly: cancel old capture work, invalidate cached pixels/watch state, advance preview generations, and recapture from the synchronized snapshot after reconnect. XDamage remains the source of visible visual-change updates.
- Fall back to app icons or neutral placeholders. Never map hidden windows or change workspace to obtain pixels. The UI test changes the current workspace only as a user action to verify that hidden sources remain untouched and are recaptured after returning.

### 4. Rendering and interaction

- Compare GTK-native drawing with OpenGL composition using representative layouts and Retina-sized outputs.
- [x] Add opt-in frame-clock interval metrics and a repeatable 2880x1800 Xvfb benchmark with Picom enabled or disabled; record frame counts, interval percentiles, maximum interval, and intervals above 16.67 ms.
- [x] Add opt-in window-map/entry-complete startup timings, animation-request-to-first-frame-callback delay, and two-second idle CPU/RSS sampling to the private Xvfb benchmark. These are process and callback metrics, not input-to-present or scanout latency.
- Measure input-to-present latency, startup cost, memory, and idle CPU with Picom enabled and disabled.
- Target 60 Hz on Intel Iris Pro only as an unqualified target until measured.
- [x] Add frame-clock entry/exit fades with smoothstep easing and honor GTK's `gtk-enable-animations` reduced-motion setting.
- [x] Add single-instance `mac-overview --toggle` for external launchers and optional Touchégg command bindings.
- [x] Document a non-invasive Touchégg three-finger-up binding; preserve the owner's existing horizontal workspace gestures and never rewrite configuration.
- [x] Verify transition cancellation, frame pacing, and reduced-motion behavior in a private Xvfb UI fixture. A reversed close reports a completed entry but no completed exit; a subsequent close reports exit. Private `xsettingsd` with `Gtk/EnableAnimations=0` suppresses both animations and closes immediately.
- Touchégg command actions run at the configured recognition threshold; finger-follow interaction requires a separate continuous-input provider.
- Measure frame-time percentiles, missed 16.67 ms deadlines, input-to-present latency, idle CPU, and memory with Picom enabled and disabled at native Retina resolution before qualification.

### 5. Packaging and integration

- [x] Add initial Arch VCS PKGBUILD and native desktop entry using standard /usr paths.
- [x] Build with makepkg against a local Git source mirror; inspect package metadata and staged executable, desktop entry, and license paths.
- [x] Validate makepkg source retrieval from the public URL; all eight Meson tests pass and package metadata/archive contents were inspected.
- [x] Install and remove the package in a disposable `fakeroot pacman --root` under `/tmp`; verify the executable and desktop entry are removed. No host files or package database were touched; dependencies were skipped inside the empty root with `-Udd`.
- [x] Upgrade v254 to v255 and remove it in a disposable `fakeroot pacman --root`; confirm an unmanaged sentinel survives and package-owned files are removed. Dependencies were skipped inside the isolated root, and no host files or package database were touched. The package contains no user configuration.
- [x] Keep Xorg/i3 as optional runtime integration; do not require Apple hardware or a custom kernel.
- [x] Keep X11, XComposite, XDamage, XCB, XCB-Composite, and XCB-Damage development dependencies optional for preview helpers; the application remains independent of them. A pkg-config fixture with XCB-Damage unavailable confirmed the application build and all seven non-compositor Meson tests still pass.
- mac-applet may expose preferences later, but MacOverview remains independently usable.
- Preserve user Touchégg configuration and detect gesture conflicts; never rewrite it silently.

## Qualification boundaries

- Synthetic protocol tests do not qualify behavior on a user's i3 session, Picom setup, Touchégg, or Retina display. Private Xvfb+i3+Picom tests qualify visible client pixmap capture, XDamage notification and coalescing, and the GTK capture-to-cache refresh path with synthetic clients.
- Hidden-workspace live previews are not promised.
- The 180 ms frame-clock fades and GTK reduced-motion preference are implemented, but animation frame pacing and user-perceived smoothness are unqualified.

## GTK renderer comparison (2026-12-13)

- Ran the existing 2880x1800 animation benchmark with `GSK_RENDERER=gl` in a
  disposable Xvfb/i3 session, with Picom both disabled and enabled. Both runs
  completed transition reversal, Escape dismissal, and reduced-motion checks.
- With Picom disabled, transition medians ranged from 33.3 to 66.7 ms, maximum
  observed frame interval was 133.3 ms, and 2–4 sampled intervals per transition
  exceeded 16.67 ms. With Picom enabled, medians ranged from 33.3 to 83.3 ms,
  with a 116.7 ms maximum. Sampled idle CPU was below 0.5% resolution; RSS was
  approximately 270 MiB.
- The benchmark does not identify or qualify a physical GPU; Xvfb's GL path is
  software/virtual rendering in this environment. These numbers show no 60 Hz
  result and cannot predict Iris Pro behavior. Do not select a renderer based
  on this run; measure on the authorized Retina session before choosing a
  production canvas/backend.
- Repeated with `GSK_RENDERER=vulkan`: 50–67 ms median transition intervals,
  133.3 ms maximum observed interval, and approximately 275 MiB RSS. Transition
  reversal, Escape dismissal, and reduced-motion checks passed. This is also an
  Xvfb result and is not evidence of hardware Vulkan support or performance.
- Touchégg integration is documented and has a single-instance toggle command; touchpad delivery remains unqualified. Smooth 60 Hz, low idle use, and finger tracking remain measured goals.
- Do not wake a runtime-suspended Radeon for rendering.

## Progress update (2026-12-13)

Published checkpoints: preview capture at GitHub `main` `e4ea461f78c220bb6b97da30e831ff8892d2da52`, followed by animation and Touchégg support at `cc68e428496aeb29ce2f495fc3f763106d5b0d9e`. The latest source tree matches local commit `219ffb3cc4286dc5c2404931fdd32840fbdc0db5`. Current implementation adds reversible 180 ms entry/exit fades, honoring GTK's `gtk-enable-animations`, plus single-instance `--toggle` and an optional Touchégg three-finger-up `RUN_COMMAND` example. `tests/run-i3-xvfb-smoke.sh` passed in normal, ASan/UBSan, and GCC analyzer builds, including close cancellation, dismissal, re-open, invalid input retention, and Escape dismissal.

The cached-thumbnail UI fixture now keeps both workspace rows visible on a private 1440x1800 Xvfb screen. It passes in normal, ASan/UBSan, and analyzer builds and verifies GTK actually draws a cached hidden-workspace thumbnail, performs no hidden pixel recapture after the source repaints, and refreshes after the source returns visible. The visibility reconciliation now queues GTK miniature redraws when a preview changes between live and cached state. The full Meson matrix passes 9/9 executables in normal, ASan/UBSan, and analyzer configurations; the optional XCB-Damage-disabled build passes 7/7. Staged installation places the executable, desktop file, and Touchégg guide under `/usr` using `DESTDIR`.

The private preview UI fixture now restarts i3 on its fixed test IPC socket after proving hidden-workspace behavior. It verifies the reconnect invalidates cached preview generations and triggers a fresh capture while preserving synthetic clients. Normal, ASan/UBSan, and analyzer Xvfb+i3+Picom runs passed. These synthetic checks do not qualify live Picom/Touchégg behavior or native Retina frame pacing.

Physical Touchégg delivery and native animation frame pacing remain unqualified. The Xvfb display uses Cairo and cannot qualify Retina/Intel Iris Pro performance, sustained high-motion throughput, or 60 Hz deadlines. Next: measure input-to-present latency, startup cost, idle CPU, and memory in isolated fixtures, then schedule real-panel qualification separately.

The new benchmark emits opt-in GDK frame-clock metrics and ran on a synthetic 2880x1800 Cairo Xvfb display with Picom off and on. Each transition delivered five GTK updates; observed interval medians were about 33–50 ms, with maxima about 67–83 ms and three intervals over 16.67 ms. Xvfb reported no DRI3 device, so these are a fixture baseline only and do not qualify the Iris Pro panel path. The current harness covers animation frame intervals, not input-to-present latency, startup cost, memory, or idle CPU. Physical Touchégg delivery and native Retina performance remain outstanding.

The 2880x1800 benchmark also passed in ASan/UBSan and GCC analyzer builds. Across the synthetic runs, entry and exit transitions produced five to six frame updates, interval medians of 33–50 ms, and maxima of 50–83 ms. Cairo Xvfb is below the 60 Hz target in this setup; no hardware performance claim is made.

The animation benchmark reverses an in-progress close and checks that a fresh entry completes without a completed-exit metric, then checks a full exit. A private `xsettingsd` with `Gtk/EnableAnimations=0` suppresses entry/exit metrics and closes without a fade. The Xvfb fixture passed with Picom disabled and enabled in normal, ASan/UBSan, and GCC analyzer builds after verifying the official Arch Xvfb package signature and extracting only its binary under `/tmp`; no package was installed on the host. It records window-map and entry-complete startup timings, request-to-first-frame-callback latency, and two-second idle CPU/RSS observations. Across both Picom settings, map time was 282–454 ms, entry completion 457–629 ms, request-to-first-callback 48 µs–30.6 ms (depending on transition/build), idle CPU reported 0.00% with 0.50 percentage-point sampling resolution, and RSS ranged from 212 MiB to 449 MiB (ASan overhead). Frame intervals were 33–67 ms, with missed 16.67 ms deadlines; Picom did not bring the Cairo Xvfb path to 60 Hz. These are synthetic process/frame-callback observations only; they do not measure X input-to-present, compositor scanout, or native Retina/Iris Pro performance. `sh -n` and each normal, ASan/UBSan, and analyzer Meson suite pass 9/9. No active display or Touchégg device was accessed.

## Owner-reported CrackBook usability trial (2026-12-13)

- The owner launched the current build on the active desktop. Reported success:
  startup, i3 IPC, workspaces on both monitors, nested horizontal/vertical
  layouts, titles and visible-window thumbnails, and correct internal Retina
  and external Dell workspace identity.
- Reported usability issues: it opens as an ordinary tiled window; hover
  flickers UI elements; terminal thumbnails are stretched and pixelated; the
  overview includes itself; the vertical workspace list reads as a developer
  utility rather than Mission Control. Flicker and image distortion causes are
  unconfirmed; widget reconciliation, texture conversion and crop/stride are
  hypotheses to investigate, not established causes.
- Reported environment: Xorg, i3, Picom v13 revision `d87a5ba` with GLX,
  hardware-accelerated Intel Iris Pro P5200/Mesa Crocus EGL, and available
  GLX/Present/RandR/Shape/Sync extensions. The owner uses an existing
  Touchégg three-finger workspace gesture. Devilspie/Devilspie2 are absent and
  must not become dependencies. Preserve the live desktop and compositor
  configuration.
- Corrective order: floating overlay that leaves i3 layout untouched; stable
  widget identities and incremental workspace reconciliation; inspect i3
  focus-event feedback; correct thumbnail aspect ratio and verify stride,
  pixel format, crop and alpha; bounded adaptive thumbnail resolution; exclude
  MacOverview's own windows; retain scroll and pointer state through updates.
- Future presentation must remain optional alongside the classic manager and
  keep i3 as the sole window/workspace owner. Hover-flicker fixes are not
  physically qualified until the owner confirms the observed behavior is gone.

## Follow-up preview and animation qualification (2026-12-13)

- Re-ran `tests/run-preview-ui-xvfb.sh` on the latest branch using a disposable 1440x1800 Xvfb+i3+Picom display. It passed visible capture, XDamage-triggered recapture, cached drawing for a hidden workspace without hidden capture, and refresh after returning to the visible workspace.

## Overlay and preview correction checkpoint (2026-12-14)

- The application now offers a default undecorated floating presentation and
  `--classic` tiled presentation. An isolated Xvfb+i3 integration run passed
  startup and verified each expected i3 container mode. The owner-reported
  live desktop mode has not yet been rechecked.
- The app excludes its own X window ID from preview capture requests, layout
  painting, and focus controls. On focus-only i3 snapshots with an unchanged
  structural tree, workspace rows are retained and updated in place; the
  synthetic focus fixture confirmed the incremental path. This is evidence of
  widget preservation, not proof that the owner's observed hover flicker is
  fixed.
- The workspace layout renderer now contains captured thumbnails within each
  i3 layout cell while preserving the image aspect ratio. A unit test verifies
  a 4:3 preview is letterboxed in a 2:1 cell. Source capture still validates
  X11 image dimensions, scanline padding, pixel depth, visual masks, and crop
  bounds before producing RGBA bytes. The physical terminal distortion report
  requires rechecking on the owner's accelerated desktop.
- The isolated Xvfb+i3 smoke suite passed in both overlay and classic modes,
  including focus-only reconciliation, `--toggle` dismiss/reopen, rejection of
  an oversized workspace command, and Escape dismissal. Xvfb uses Cairo
  software rendering and does not qualify Picom/Intel animation performance,
  Retina image quality, or physical input behavior.
- Re-ran `tests/run-animation-benchmark-xvfb.sh` at synthetic 2880x1800 with Picom disabled and enabled. Entry/exit frame intervals remained 33–67 ms, with missed 16.67 ms deadlines; Escape handler-to-GDK-after-paint measured 532 µs without Picom and 605 µs with Picom. Startup-to-entry was 515 ms/455 ms and two-second idle CPU rounded to 0.00% at 0.50 percentage-point resolution; RSS was about 213 MiB in both runs.
- This confirms the GTK callback can respond quickly after Escape, while the Cairo Xvfb renderer misses the 60 Hz target. It does not measure physical input, compositor presentation, or Iris Pro scanout. No live desktop, Touchégg device, or GPU power state was accessed.
- Next: investigate a native accelerated composition path and benchmark it with synthetic displays where a real GL renderer is available; keep the CrackBook Retina/Iris Pro result explicitly unqualified until a reviewed physical measurement procedure is authorized.

## Keyed workspace reconciliation follow-up (2026-12-14)

- Workspace rows are now reconciled by workspace name. Removed workspaces lose
  only their own row; unchanged workspace trees retain their existing GTK row
  object and drawing area; a workspace whose i3 subtree changes gets its card
  refreshed in place. This keeps unaffected row identity, selection and pointer
  hover attached while unrelated workspaces change, and avoids clearing the
  list or explicitly resetting its scroll adjustment. Exact viewport-anchor
  preservation through row removal remains untested.
- The isolated Xvfb+i3 smoke creates a second workspace and confirms the
  original workspace row's GTK object identity is unchanged across the update.
  It also verifies focus-only updates, overlay and classic presentation,
  toggle dismissal/reopen, oversized-input rejection, and Escape dismissal.
  The full 10-test Meson suite and the Xvfb smoke pass in normal,
  ASan/UBSan (`detect_leaks=0`), and GCC analyzer builds.
- This confirms the reconciliation behavior in an Xvfb/Cairo fixture. It does
  not prove the owner-reported hover flicker is fixed, and the physical
  CrackBook desktop was not accessed. Retained rows with changed window trees
  refresh their card contents; only unaffected workspace rows are preserved.
- Next: investigate the remaining hover/focus feedback path in synthetic i3
  traces and improve horizontal Spaces presentation. Physical flicker and
  Retina thumbnail qualification remain with the owner.

## Focus feedback verification follow-up (2026-12-14)

- Added a diagnostic-only counter point at the GTK workspace row-selection
  callback and an Xvfb+i3 scenario that changes the focused i3 workspace twice
  while MacOverview is open. The scenario waits for each i3 tree snapshot to be
  reconciled, then verifies that the user-selection callback count did not
  change. This covers the existing blocked-signal focus refresh path and guards
  against programmatic focus snapshots being echoed back as IPC focus requests.
- Overlay smoke completed with exit status 0 on normal, ASan/UBSan
  (`detect_leaks=0`), and GCC analyzer builds. Classic-mode smoke completed with
  exit status 0 on normal. ASan/UBSan and analyzer classic-mode runs reached the
  focus assertion but stalled later during the GTK toggle portion of the harness;
  no assertion or sanitizer diagnostic preceded the stall. This harness behavior
  remains to investigate. Xvfb uses synthetic workspaces and Cairo/software
  rendering; it does not diagnose or resolve the owner's physical hover flicker.
- Next: isolate the sanitizer/analyzer GTK toggle stall, then move to horizontal
  Spaces presentation and appearance configuration. Physical hover and Retina
  preview quality still require owner testing on the accelerated desktop.

## Retina-sized preview capture and miniature filtering (2026-12-13)

- Increased the bounded per-snapshot and X11 source/RGBA buffer limits from 16 MiB to 24 MiB while retaining the 64 MiB aggregate cache and 8192-pixel dimension limit. This removes the previous rejection of a 2880x1800, 32-bpp window (20.7 MiB), a common fullscreen Retina-sized case.
- Moved GTK miniature conversion into `preview_surface.c`; it preserves source aspect ratio and applies bilinear filtering into a maximum 256x144 Cairo surface. Direct tests assert the 2880x1800 output bounds and dimensions, checkerboard interpolation, alpha/color channels, and rejection of a malformed byte length.
- Expanded the private Composite test to a 2880x1800 Xvfb display. It successfully captures the visible client through Picom, validates full-size async pixels and cache insertion, then exercises XDamage updates and hidden-window rejection. The GTK preview UI fixture also passes after the change.
- Normal, ASan/UBSan (`detect_leaks=0`), and GCC analyzer Meson suites each pass 10/10. The 2880x1800 Composite fixture passes in all three variants; the 1440x1800 capture-to-GTK hidden/live UI fixture passes normally.
- This qualifies only synthetic Xvfb buffers and rendering. It does not measure image quality or performance on the Retina panel/Iris Pro. Raising the cap permits larger bounded transient buffers; per-image and aggregate cache limits remain enforced. Physical display qualification and sustained high-motion capture throughput remain open.
- Next: benchmark the filtering and capture path on an actual accelerated renderer when available; the current Xvfb GL probe reports llvmpipe with acceleration disabled. Continue to keep real CrackBook panel/GPU claims unqualified until a reviewed procedure can run without disturbing the active desktop.

## Asynchronous thumbnail composition (2026-12-13)

- Full-resolution X11 capture remains in the async provider worker. Bilinear conversion from the owned RGBA snapshot to the bounded 256x144 Cairo surface now also runs in a `GTask` worker; the GTK context only installs the completed surface and queues redraws.
- Capture and conversion share the existing four-operation bound. A per-window in-flight marker stays held until conversion completes, so damage bursts cannot enqueue unlimited conversions for one window. Completed work refills the queue from the current visible-workspace set. Late conversion results are rejected by XID generation, and a dirty visible window is recaptured after conversion releases its slot.
- Added a 2880x1800 async conversion test that verifies result dimensions and completion on the originating GLib context.
- Normal, ASan/UBSan (`detect_leaks=0`), and GCC `-Wall -Wextra -Werror -fanalyzer` Meson suites pass 10/10. The private 1440x1800 Xvfb+i3+Picom GTK fixture and the 2880x1800 Composite/XDamage capture fixture pass in all three variants, exercising visible/live refresh, hidden cached drawing, and visible return. These are synthetic-window tests only.
- This keeps resampling CPU work off the input/animation loop; it does not add GPU acceleration or establish 60 Hz rendering. Cairo Xvfb still misses the 16.67 ms target, and real Iris Pro, panel, Touchégg, and compositor presentation remain unqualified.

## GTK renderer comparison harness (2026-12-13)

- `tests/run-animation-benchmark-xvfb.sh` accepts `MACOVERVIEW_BENCH_RENDERER=cairo|gl|vulkan` and prints the selected GTK renderer, enabling comparable synthetic runs without changing application defaults.
- Forced `gl` on synthetic 2880x1800 Xvfb with Picom produced a 50 ms median and 67 ms p95 frame interval, with 550 µs Escape-handler-to-after-paint. Startup-to-entry was 587 ms; measured two-second idle CPU rounded to 0.00% at 0.50 percentage-point sampling resolution. With Picom disabled, the median/p95 remained 50/67 ms, with one 717 ms maximum and 17.99% process CPU during its nominal idle sample, indicating the synthetic GL path is not a consistent accelerated-performance stand-in.
- Xvfb's GLX probe identifies llvmpipe with hardware acceleration disabled. These results do not qualify GL on Iris Pro; the GL renderer remains an optional measured runtime path and no renderer is selected forcibly by MacOverview.
- Next: inspect native GTK/GSK renderer selection and resource behavior on a future isolated hardware qualification run; continue using software fixtures for correctness and keep physical input/presentation claims open.

## Visible-only capture guard and targeted invalidation (2026-12-13)

- `request_preview()` now enforces visible-workspace membership at the capture boundary, so stale-generation recovery and any future caller cannot dispatch capture work for hidden clients. It emits a bounded debug request record for fixture verification.
- Thumbnail arrival, visibility-cache changes, and resize invalidation now queue redraw for the affected workspace miniature rather than walking and invalidating every drawing area. Global i3 reconnect still redraws all miniatures because its preview epoch invalidates every retained image.
- The Xvfb+i3+Picom UI fixture now distinguishes capture requests from asynchronous capture completions. It permits an already-running visible capture to complete as a cached hidden preview, and asserts a repaint while hidden does not start a new request. This corrected a timing-sensitive test that had mistaken a delayed valid completion for a hidden capture.
- Normal, ASan/UBSan (`detect_leaks=0`), and GCC analyzer Meson suites pass 10/10. The private visible/live, resize, hidden/cached, hidden repaint, and visible-return GTK fixture passes in all three variants. It confirms the tested workspace request path and stale completion behavior with synthetic clients.
- Next: inspect redraw/texture costs under synthetic damage bursts and visible multi-window load, then prepare physical Retina/Intel and Touchégg qualification as the hardware boundary; do not alter the active display session.

## Multi-window capture queue and XDamage burst (2026-12-13)

- Extended the synthetic X11 probe with `fixture-many N` for 1–32 disposable clients and added `tests/run-preview-stress-xvfb.sh`.
- The fixture maps eight visible clients on a 2880x1800 Xvfb screen: four floating 1400x880 clients plus four 640x480 clients. It waits for every thumbnail to enter cache, records the maximum in-flight count, then emits 12 repaint rounds across all clients. The bounded queue drained all eight and serviced the resulting damage refreshes with at most four capture/conversion operations in flight.
- The harness reports request-to-capture-result time and conversion completion time separately. One normal run observed 10 capture results at 87.9 ms mean / 111 ms max and 10 conversions at 0.76 ms mean / 2.2 ms max; a repeat showed higher variance. ASan/UBSan observed 10 captures at 160 ms mean / 305 ms max and conversions at 14.5 ms mean / 35.2 ms max. GCC analyzer observed 16 captures at 137 ms mean / 253 ms max and conversions at 15.3 ms mean / 31.9 ms max. These contain Xvfb, worker scheduling, compositor, and sanitizer overhead; they are not isolated hardware capture or display-present latency measurements.
- Repeated current stress runs after the final fixture geometry change: normal 16 capture results, 141 ms mean / 263 ms max, 20.4 ms mean conversion; ASan/UBSan 17 results, 173 ms mean / 276 ms max, 17.0 ms mean conversion, one coalesced in-flight XDamage event; GCC analyzer 16 results, 129 ms mean / 269 ms max, 23.1 ms mean conversion. All three stayed at four outstanding operations or fewer and completed every scheduled request. Run-to-run variation and instrumentation overhead preclude a performance claim.
- Stress fixture passed on normal, ASan/UBSan (`detect_leaks=0`), and GCC analyzer binaries. All ten Meson tests pass in normal, ASan/UBSan, and analyzer builds. This verifies bounded queueing and eventual refresh under this synthetic workload; it does not qualify sustained frame rate, native capture latency, or real GPU performance.
- The test-owned Xvfb session is software-rendered and cannot qualify Intel Iris Pro rendering, physical panel presentation, Touchégg recognition, or 60 Hz operation. `docs/retina-qualification.md` records the owner-authorized physical procedure. The active desktop was not touched.
- Next: MacOverview's remaining performance claim needs owner-authorized physical Retina/Intel and Touchégg qualification; transition to MacConnect's independent userspace architecture and preserved research while that physical gate remains pending.

## Self-window exclusion in workspace action limits (2026-12-15)

- MacOverview already excludes its own i3 window ID from thumbnail capture,
  miniature drawing, and focus/action buttons. Review found the 12-window action
  cap and “more windows” count were still calculated before applying that
  exclusion, so the app's own window could consume a visible action slot and
  distort the overflow count.
- Added a testable layout helper that counts cells excluding a selected X window
  ID. Workspace cards now continue scanning after the self window until they
  fill the 12 eligible action slots, and compute overflow from eligible cells.
  The geometry remains unchanged; this affects only the action list.
- Focused layout tests pass in normal, ASan/UBSan, and GCC analyzer builds. Full
  suites pass 10/10 in all three. Xvfb is unavailable, so pointer interaction,
  physical hover flicker, and Retina preview appearance remain unqualified.
  No active desktop or X11 session was used.
