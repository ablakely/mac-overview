# MacOverview development instructions

## Continuous execution

Treat ROADMAP.md as active project authorization. After each implementation, test run, or checkpoint, select the next unfinished independent task and continue. Passing tests or publishing a checkpoint is not a reason to stop. Record real evidence and unresolved limits; never claim a planned feature is implemented.

Inspect the working tree before edits and preserve owner changes. Keep changes scoped to MacOverview. Do not change i3, Picom, Touchégg, the system kernel, boot configuration, or another repository as part of development.

## Runtime and desktop safety

- Run as the logged-in user. Never require root.
- Do not replace or reconfigure i3 or Picom.
- Do not map hidden-workspace windows or switch workspaces solely to capture previews.
- Do not seize Composite redirection already owned by Picom.
- Treat unavailable pixels as cached snapshots or placeholders.
- Keep overview actions reversible; surface i3 IPC errors and reconcile state from i3 after reconnect/restart.
- Do not require Apple hardware, linux-crackbook, or a discrete GPU.
- Never wake a runtime-suspended GPU solely to render or inspect a window overview.
- Respect reduced-motion settings and make animations cancellable.

## Engineering

- Begin with bounded i3 IPC framing and synthetic protocol tests.
- Keep i3 state, X11 preview acquisition, rendering, and UI in separable modules.
- Treat window and container IDs as runtime identities; rebuild state after i3 restarts and invalidate preview resources after close, remap, resize, or ID reuse.
- Measure frame pacing, input-to-present latency, startup, and idle resource use before claiming performance qualification.
- Keep previews and animations optional so failure of a preview provider cannot prevent ordinary workspace navigation.
- Preserve the project's MIT license and Aaron Blakely attribution in redistributed copies.

## Checkpoints

Use meaningful commits on the default development branch. Before each checkpoint, run the focused tests and build. Publish only to this existing owner-provided repository; do not create other repositories.
