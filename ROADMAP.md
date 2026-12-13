# MacOverview roadmap

## Mission and scope

MacOverview is an optional, unprivileged X11 application inspired by Mission Control and Spaces, initially for i3. It organizes workspace navigation and previews without replacing i3 or Picom. It should also run on ordinary non-Apple Linux systems.

The first visible milestone is an overview of i3 workspaces and their tiling structure, with keyboard and pointer navigation. Previews and animation are optional providers; missing preview access must never prevent workspace navigation.

## Current state

The repository contains a GTK 4 application shell, bounded i3 IPC request encoding, incremental/coalesced frame decoding, asynchronous GIO message reads/writes and Unix-domain connection, plus bounded JSON parsers for GET_TREE and GET_WORKSPACES. The tree parser retains positive runtime IDs, type, name, layout, focus and visibility flags, optional percentage and rectangle geometry, and separate tiling/floating children; workspace IDs and logical numbers are range-checked, percentage and rectangle values are validated, and payload, nesting, and node count are bounded. The workspace parser retains IDs, logical numbers (including named workspace `-1`), names, output association, visibility, focus, urgency, and optional rectangle geometry; payload and item count are bounded. One request/reply query may run on a control stream at a time. Event frame classification and an asynchronous subscription request/acknowledgment helper are implemented for workspace, output, window, shutdown, and tick events. The cancellable async event reader dispatches events until stopped, EOF, or protocol error. The event session supervises its separate Unix socket, requests workspace/output/window/shutdown/tick events, and reconnects/resubscribes with exponential delays from 250 ms to a 30 s cap. Session callbacks and stop/free operations belong on the captured context. The event supervisor exposes READY/OFFLINE transitions, and a coordinator owns startup/recovery across separate event and request streams. It fetches GET_TREE and GET_WORKSPACES after subscription, coalesces workspace/output/window/shutdown invalidations, rejects snapshots raced by later events, and resynchronizes after event loss/reconnect. Thirty-eight synthetic cases cover protocol encoding/stream behavior, private Unix socket connection, bounded retry backoff, asynchronous message reads/writes, serialized request/reply queries, rejection of concurrent queries on one stream, event-frame classification, async subscription success/denial, cancellable continuous event dispatch, automatic reconnect/resubscribe after subscription rejection and unexpected socket loss, nested layouts, multi-output workspaces, preserved node geometry, malformed data, resource limits, and maximum tree depth. Normal, ASan/UBSan, and `-Wall -Wextra -Werror -fanalyzer` builds and tests pass. A coordinated workspace session now waits for event subscription readiness, connects a separate request stream, fetches GET_TREE then GET_WORKSPACES, coalesces workspace/output/window/shutdown changes, and discards snapshots invalidated while a fetch is in flight. Event loss closes/cancels the request side and marks the session offline; recovery triggers a fresh snapshot. A private-socket coordinator fixture verifies event invalidation, a raced snapshot refresh, event-stream loss, reconnection/resubscription, and a new tree/workspace snapshot on the replacement connection. The GTK application asynchronously obtains the socket path through `i3 --get-socketpath`, displays workspace focus/output indicators, clears stale rows while offline, and switches to a row selected by pointer or keyboard through a bounded RUN_COMMAND request. A standalone layout module converts i3 absolute geometry into normalized, clipped workspace-relative rectangles, with equal-slot fallback when geometry is absent; floating nodes are retained and cell count is capped. Synthetic tests cover absolute geometry, floating nodes, fallback layout, clipping, and limits. The GTK shell renders these layout-only miniatures from the model; it does not capture window pixels. Workspace names are UTF-8 checked, quoted and escaped; control characters and oversized inputs are rejected. Command replies must contain one successful result, and rejections are surfaced. A private fixture verifies quotes and command separators stay inside the workspace argument and that i3 rejection reaches the caller. The GUI was compiled but not launched; visual behavior and live i3 geometry integration remain unqualified. The GTK offers a destination selector and Move action for the focused container. The library validates positive runtime IDs, safely quotes the destination, and surfaces i3 errors; synthetic fixtures verify escaping and invalid-ID rejection. Drag/drop window movement is not wired into the GTK interface. Pixel previews, gesture binding, and animation remain unimplemented.

Chosen project license: MIT, matching the MacControl owner's existing macfand license and attribution.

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
- Maintain separate request and event sockets; handle events arriving around replies.
- Resynchronize after reconnect and i3 restart.
- Add synthetic fixtures for split/tabbed/stacked layouts, floating windows, scratchpad, multiple outputs, invalid JSON, truncated replies, and reordered events.

### 2. Safe navigation and actions

- [x] Show workspaces and current visibility from coordinated i3 state.
- [x] Search/filter workspace names and window titles with bounded case-folded text.
- [x] Render layout-only workspace miniatures from i3 geometry without taking window pixels.
- [x] Add keyboard/pointer row activation to focus an existing workspace using validated RUN_COMMAND; quote names safely and surface command failures.
- [x] Rebuild state from i3 events and after event-socket recovery instead of optimistically changing the model.
- [x] Add a validated container-move API with bounded IDs, escaped workspace names, and surfaced command errors.
- [x] Add a GTK destination selector and Move action for the focused container; reject same-workspace moves and surface i3 errors.
- [x] Add tested miniature-coordinate hit testing that selects the topmost floating leaf over tiled content; reject out-of-bounds and non-finite coordinates.
- [x] Add GTK drag/drop from a miniature leaf to another workspace row, using bounded runtime node IDs and rejecting stale or same-workspace targets.
- [x] Add validated workspace create/focus and current-workspace rename commands with escaped names and surfaced i3 errors.
- [x] Add up to twelve keyboard-accessible Focus buttons per workspace using positive con_id commands.
- [x] Add GTK name entry, Create, and Rename current actions backed by the async session API.
- [ ] Exercise pointer dragging, touchpad dragging, create, rename, and rejection against a controlled i3/Xorg session.
- [x] Cover initial snapshot, event invalidation, reconnect resynchronization, quoted workspace commands, con_id focus and move commands, and command rejection with synthetic IPC fixtures.
- Synthetic IPC tests validate focus, move, create, and rename commands; GTK drag/drop and Focus button interactions are compile-tested only. Live i3/Xorg interaction remains unqualified and requires an isolated test session.

### 3. Preview provider

- [x] Add an optional read-only X11 probe for Composite/Damage extensions and the per-screen compositor selection owner; it performs no redirection or capture.
- [ ] Qualify naming pixmaps only for visible windows and handle asynchronous X errors without changing redirection ownership.
- [x] Add a bounded memory-only snapshot cache model with live/cached/placeholder states, hidden-capture rejection, 16 MiB per-snapshot and 64 MiB/256-entry total limits, resize invalidation, and window-ID generation invalidation.
- [ ] Connect the model to an XComposite provider only after compositor ownership and visible-window behavior are qualified.
- Detect whether visible windows can be named through XComposite while Picom is active.
- Use XDamage for visible-window updates and coalesce damage.
- Copy captures into application-owned cache before unmap; label them cached and stale.
- Invalidate on close, XID reuse, remap, resize, visual changes, and i3 restart.
- Fall back to app icons or neutral placeholders. Never map hidden windows or change workspace to obtain pixels.

### 4. Rendering and interaction

- Compare GTK-native drawing with OpenGL composition using representative layouts and Retina-sized outputs.
- Measure frame-time percentiles, missed 16.67 ms deadlines, input-to-present latency, startup cost, memory, and idle CPU with Picom enabled and disabled.
- Target 60 Hz on Intel Iris Pro only as an unqualified target until measured.
- Support animated entry/exit, cancellation, reduced motion, keyboard navigation, and pointer selection.
- Touchégg actions can trigger overview transitions; finger-follow interaction requires a separate qualified continuous-input provider.

### 5. Packaging and integration

- Add standard Linux packaging after dependencies and install paths stabilize.
- Keep Xorg/i3 optional dependencies explicit; do not require Apple hardware or a custom kernel.
- mac-applet may expose preferences later, but MacOverview remains independently usable.
- Preserve user Touchégg configuration and detect gesture conflicts; never rewrite it silently.

## Qualification boundaries

- Synthetic tests do not qualify behavior with a live i3 session, Picom, XComposite, Touchégg, or Retina display.
- Hidden-workspace live previews are not promised.
- Smooth 60 Hz, low idle use, and finger tracking remain measured goals, not implemented or qualified claims.
- Do not wake a runtime-suspended Radeon for rendering.
