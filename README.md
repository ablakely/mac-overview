# MacOverview

MacOverview is a planned, optional Linux desktop application inspired by Mission Control and Spaces. Its first target is i3 under Xorg, with native Linux integration and compatibility with Picom. It does not replace the window manager or compositor and does not require Apple hardware or a custom kernel.

## Project status

The repository bootstrap provides project instructions, a roadmap, a GTK application shell, bounded i3 IPC request framing, incremental decoding, asynchronous GIO message I/O and Unix-domain socket connection, plus bounded GET_TREE and GET_WORKSPACES JSON parsers. Forty-nine synthetic cases cover bounded native-endian request encoding, incremental/coalesced frame decoding, asynchronous Unix-socket connect, bounded retry backoff, serialized request/reply queries, message reads/writes, subscription acknowledgments, cancellable continuous event dispatch, reconnect/resubscribe after a denied subscription and unexpected event-stream loss, nested tiling/floating trees, workspace visibility/focus and output association, rectangle/percentage geometry, malformed data, and structural limits including the maximum supported nesting depth. A coordinated i3 session fetches an initial tree/workspace snapshot after event subscription and resynchronizes after invalidating events or event-stream recovery. The GTK shell provides bounded case-folded filtering across workspace names and window titles, up to twelve keyboard-accessible Focus actions per workspace using validated con_id commands, and reports workspace focus/output indicators. A successful workspace switch or window-focus action closes MacOverview after the i3 reply; rejected actions leave the overview open and report the error. Focus requests quote and escape names, reject control characters, and surface i3 command failures. The UI renders layout-only workspace miniatures from a tested geometry-normalization module and documents arrow-key/pointer workspace selection; it does not capture window pixels. Synthetic layout tests cover miniature hit testing, including overlap precedence for floating windows. The GTK UI has a workspace destination selector and per-window Move actions that send the selected positive container ID through the bounded i3 API. It excludes MacOverview itself from Move choices, preventing the overview from moving itself when it owns focus. Miniature drag/drop also uses the bounded API. Geometry tests validate miniature hit selection and overlap precedence. Controlled Xvfb+i3 input checks exercised create, current-workspace rename, pointer workspace selection, per-window Focus, and Move of a synthetic Xlib client. Controlled Xvfb+i3 input also successfully dragged the synthetic Probe Window miniature to another workspace. Touchpad dragging and live Picom behavior remain unqualified. A successful selection closes the overview; failed i3 actions leave it open for error display. A tested memory-only preview cache model tracks live/cached/placeholder state, caps snapshots at 16 MiB each and 64 MiB/256 entries total, rejects captures for hidden windows, and invalidates on resize or window-ID generation change; no X capture path uses it yet. Workspace search text is capped at 16 KiB, names are case-folded, and search queries are capped at 512 bytes. A read-only X11 probe reports Composite/Damage extension versions and the per-screen compositor selection owner; a pure capability test does not open an X display. The optional XCB helper uses checked Composite requests without redirecting windows or installing a process-global X error handler. It requires a viewable window, tries the client and then its immediate i3 frame, and returns a client crop offset when Picom redirects only that frame. A private Xvfb+i3+Picom qualification verified unredirected failure, visible frame naming and cross-connection pixmap access, hidden-window rejection, and visible XDamage notifications with coalescing and acknowledgement. The helper uses synchronous checked requests and is not suitable for the GTK render callback. The helper is not connected to GTK rendering and does not upload or cache pixels. Touchégg and animation remain roadmap items. A three-second GTK4 Broadway smoke run with a stub i3 socket confirms startup and widget construction; it emitted one Broadway frame-timing warning. An optional `tests/run-i3-xvfb-smoke.sh` qualification script launches a disposable Xvfb server, isolated i3 runtime, and MacOverview, then confirms the app window appears in that i3 tree. When `xdotool` is available, the script also verifies Escape dismissal in the private i3 tree. Separate controlled Xvfb+i3 input checks exercised workspace creation, current-workspace rename, pointer selection, and per-window Focus against a synthetic Xlib client. Move, drag/drop, touchpad input, Picom previews, gestures, and animation remain unqualified.

## Design boundaries

- Run as the logged-in user; never require root.
- Treat i3 IPC as the source of workspace and tiling state.
- Preserve existing i3 layouts and surface failed i3 commands.
- Use XComposite/XDamage only as optional preview providers; cooperate with Picom and never map hidden windows to capture them.
- Hidden-workspace previews are cached snapshots or placeholders, not live windows.
- Touchégg may trigger overview actions; smooth finger-follow transitions need another qualified input provider.
- Never require or wake a discrete GPU. Measure performance on the active rendering adapter.
- Keep idle CPU use low and support cancellation and reduced motion.

See [ROADMAP.md](ROADMAP.md) for staged implementation and qualification criteria.

## Build and test

An initial Arch VCS package definition is provided in `PKGBUILD`. Meson stages the executable at `/usr/bin/mac-overview` and installs the desktop entry under `/usr/share/applications`; `makepkg --cleanbuild --noconfirm` fetched the public GitHub source URL at `0c2da6f6356a3dc42a699d86774146a39a1d86d0`, passed all eight Meson tests, and created package archives. Metadata and archive inspection confirmed the executable, desktop entry, and MIT license. A disposable `fakeroot pacman --root` test installed v1, upgraded to v233, and removed the package; an unmanaged sentinel survived and package-owned files were removed. `-Udd` bypassed dependencies unavailable in that isolated root. No host package database or filesystem was modified.

Required build dependencies: C compiler, Meson, Ninja, GTK 4, GLib/GIO, gio-unix, and json-glib development files. Optional X11, XComposite, XDamage, XCB, XCB-Composite, and XCB-Damage development files enable the read-only preview-capability probe and checked visible-pixmap/damage helpers; the GTK application does not depend on them. The isolated UI smoke additionally needs Xvfb, i3, i3-msg, Python 3, and GNU/coreutils `timeout`. The optional compositor qualification needs Xvfb, i3, Picom, XCB-Composite, and XCB-Damage development files; run `sh tests/run-composite-xvfb.sh build/tests/test-preview-composite-x11` to exercise only synthetic clients in a private display.

```sh
meson setup build
meson compile -C build
meson test -C build
```

The Meson tests use synthetic protocol bytes and do not connect to the user's i3 session or capture desktop windows. To run the optional isolated UI smoke after building, use `sh tests/run-i3-xvfb-smoke.sh build/mac-overview`; it clears inherited i3/D-Bus session addresses and uses a private runtime directory.

## License

MIT. See [LICENSE](LICENSE).
