# MacOverview

MacOverview is an optional Linux desktop application inspired by Mission Control and Spaces. Its first target is i3 under Xorg, with native Linux integration and compatibility with Picom. It does not replace the window manager or compositor and does not require Apple hardware or a custom kernel.

## Project status

The GTK 4 application reads bounded i3 workspace/tree state, reconnects and resynchronizes through separate event/request streams, and supports workspace navigation, filtering, create/rename, window focus/move, and miniature drag/drop. Layout miniatures preserve normalized tiling and floating geometry. Window open/close transitions use a 180 ms GTK frame-clock fade and respect `gtk-enable-animations`; the single-instance `mac-overview --toggle` command supports optional Touchégg `RUN_COMMAND` bindings. The integration guide is installed under `/usr/share/doc/mac-overview`.

When X11, XComposite, XDamage, and XCB dependencies are available, the GTK app asynchronously captures only visible workspace clients through Picom's existing named pixmaps. It copies pixels into application-owned RGBA buffers and downsamples them to at most 256x144 on a worker, keeping resampling away from the GTK input and animation loop. It displays live snapshots in workspace miniatures and retains snapshots as cached when their workspace is hidden. Capture and conversion work is limited to four concurrent jobs and 128 retained rendered surfaces. XDamage NonEmpty events acknowledge and trigger bounded asynchronous recapture for visible clients. StructureNotify resize events invalidate old surfaces and capture the new client size. XCB event processing handles up to 32 events per dispatch and yields through the GLib idle queue when more remain. Snapshots may be stale between damage events or if the compositor/provider cannot capture them. Without optional preview dependencies, the geometry-only application remains available.

Fifty-seven synthetic cases across ten Meson test executables pass in normal, ASan/UBSan, and GCC `-fanalyzer` builds. Private Xvfb+i3+Picom fixtures cover compositor capture, damage acknowledgement, resize refresh, no capture while a source workspace is hidden, refresh after it becomes visible again, and the full visible capture-to-GTK drawing callback path. These tests use disposable synthetic clients, not the active desktop. The package uses standard `/usr` paths and has been tested for install, upgrade, and removal in a disposable root. The frame-clock fade, close-transition cancellation, and Touchégg toggle command pass isolated Xvfb+i3 checks in normal, ASan/UBSan, and GCC analyzer builds. The private Picom preview fixture passes in all three builds, including GTK cached-thumbnail drawing on hidden workspaces. Real Touchégg delivery, Retina/Intel Iris Pro frame pacing, and sustained high-motion throughput remain unqualified.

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
The separate real-panel and Touchégg procedure is documented in [docs/retina-qualification.md](docs/retina-qualification.md); it requires owner authorization before touching the active desktop.

## Build and test

An initial Arch VCS package definition is provided in `PKGBUILD`. Meson stages the executable at `/usr/bin/mac-overview` and installs the desktop entry under `/usr/share/applications`; `makepkg --cleanbuild --noconfirm` fetched the public GitHub source URL at `0c2da6f6356a3dc42a699d86774146a39a1d86d0`, passed all eight Meson tests, and created package archives. Metadata and archive inspection confirmed the executable, desktop entry, and MIT license. A disposable `fakeroot pacman --root` test installed v254, upgraded to v255, and removed the package; an unmanaged sentinel survived the upgrade/removal and package-owned files were removed. `-Udd` bypassed dependencies unavailable in that isolated root. No host package database or filesystem was modified.

Required build dependencies: C compiler, Meson, Ninja, GTK 4, GLib/GIO, gio-unix, and json-glib development files. Optional X11, XComposite, XDamage, XCB, XCB-Composite, and XCB-Damage development files enable visible GTK preview capture; without them the geometry-only application still builds. A synthetic pkg-config fixture hid optional XCB-Damage; the application still compiled and all seven remaining Meson tests passed. The isolated UI and preview smoke tests additionally need Xvfb, i3, i3-msg, Picom for previews, Python 3, and GNU/coreutils `timeout`; optional `xdotool` and `xclip` enable command-rejection and Escape input checks. The optional compositor qualification needs Xvfb, i3, Picom, XCB-Composite, and XCB-Damage development files; run `sh tests/run-composite-xvfb.sh build/tests/test-preview-composite-x11` to exercise only synthetic clients, or `sh tests/run-preview-stress-xvfb.sh build/mac-overview build/tests/test-preview-composite-x11` to exercise an eight-window queue and XDamage burst. Both create only disposable synthetic clients in private X servers.

```sh
meson setup build
meson compile -C build
meson test -C build
```

The Meson tests use synthetic protocol bytes and do not connect to the user's i3 session or capture desktop windows. To run the optional isolated UI smoke after building, use `sh tests/run-i3-xvfb-smoke.sh build/mac-overview`; it clears inherited i3/D-Bus session addresses and uses a private runtime directory.

## License

MIT. See [LICENSE](LICENSE).
