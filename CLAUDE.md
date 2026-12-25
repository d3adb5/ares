Read the README.md for project information.

Commit signing should be turned off for this repository before committing, when
changes are expected. The repository is public: nothing private in tracked files or commit messages.

Commit changes atomically, prefer simplicity, self-documenting code, terse
comments, and write documentation under the notes/ directory for future
reference. Also update CLAUDE.md, and keep it up to date as work is done.

The computer might be in use while changes are tested. Try not to interfere with
the desktop use. Warn the user and give him a notification plus a few seconds
(at least 45) to stop what they are doing before tests interfere with normal
use.

Ares is accessed from handhelds over Wi-Fi and the handhelds have their own
controllers.

Read notes/ for context before continuing. notes/ is local (git-ignored), so a
fresh clone lacks it and the notes cited below; machine, device and open-work
details are in notes/local-setup.md.

## Current state (keep updated)

Keep this a description of how things are; dated history goes in notes/.

### The fork

- Ares (since 2026-11-04) is a fork of Hermes: github.com/d3adb5/ares, branch `master`.
  `upstream` = Open-Pantheon/Hermes (with Hermes-KMS, hermescope = Hermes' Gamescope, libvirtualhid, the Rust
  Hestia). Ares work stays on master as its own; nothing is sent upstream as a PR.
- Version 1.0.0 (tag `v1.0.0`). VERSION is the source; scripts/bump-version.sh mirrors it. makepkg rewrites `pkgver`
  in PKGBUILD: restore it to VERSION's value before committing.
- Names: package ares, `ares.service` (Conflicts=hermes.service, same ports), /usr/bin/ares and ares-* helpers,
  ~/.config/ares (ares.conf, seeded from ~/.config/hermes on first start; options migrated by
  config::migrate_option_names), /run/ares, $XDG_RUNTIME_DIR/ares, ~/.local/state/ares, /etc/ares, /var/lib/ares,
  group ares-session, broker accounts ares-sNN, ARES_* env (apps also get HERMES_APP_*/HERMES_CLIENT_* aliases).
  The package declares conflicts=('ares-emu'): that emulator installs /usr/bin/ares too.
- Still Hermes on purpose: the wire (`server_name`, network.cpp fallback, base "Apollo", Hestia capability names
  incl. hermes_kms_isolated_sessions), Hermes-KMS and everything of it (hermes_kms_*, virtual_display_backend =
  hermes_kms, HERMES_KMS_*), ~/.config/hermes as the seed source, scripts/install.sh, container/CI release tooling,
  historic docs. Ares shows no announcement feed.
- Gamescope: package gamescope-ares (packaging/ares in the gamescope fork, /usr/lib/ares-gamescope,
  /usr/bin/gamescope-ares), `--backend ares`, `--ares-socket`, `--ares-hdr`, the ares-stream protocol.
- Local patches and why: notes/isolated-sessions/patches.md (it also maps hashes from before the history cleanups
  of 2026-10-23 and 10-25). Problems and diagnostics: notes/isolated-sessions/troubleshooting.md, cited below by
  section (§).

### Upstream

- Hermes' changes are cherry-picked, never merged (last merge: Hermes main 54659377). Naming is never hand-edited:
  scripts/ares-rebrand.sh (--resolve, rewrite, --check); `ares-rebrand: keep` marks lines that keep Hermes' name.
  Workflow, decisions that hold and the record of every commit picked or skipped: notes/upstream-sync.md.
- Reviewed up to b99a3440 (2026-12-23). Skipped as a rule: Hermes-KMS, KWin and virtual display
  work, Vulkan Video (it captures only from those), scripts/install.sh, deb/rpm and release tooling.
- src/steam_session.h (Steam keeper, warm parking, curtain feed) is part of src/process.cpp's translation unit: not a
  source of its own, included only there. Upstream picks touching the moved code are applied there by hand.
- Never resolve picks in a scratch worktree of this repo: rerere's cache is shared. Picks run with
  rerere.enabled=false. Stage files by name: `git add -A src` once swept the untracked src/mcpp-results into a pick.

### Build, install, test

- Nothing is published (the user's decision): no releases or downloadable packages; CI only tests and builds (its
  token is read-only). Don't add a release or nightly job when picking from upstream.
- `makepkg -sf` at the repo root; the user installs (`sudo pacman -U`) and restarts `ares.service`. Never pass
  `-C`/`-c`: the PKGBUILD builds in $startdir, so makepkg's $srcdir is the repo's `src/` and `-C` deletes the
  sources (`git restore src` recovers). A stale mcpp tree after a reset fails ninja (RefreshDyndepDependents
  assertion): delete target/x86_64-linux-gnu/<hash>.
- Tests: build with `mcpp test --no-run --no-programs --offline -p ares-host --features tray,xtest
  --message-format json` (MCPP_HOME, MCPP_TOOLCHAIN, PATH as in PKGBUILD's _mcpp_environment); the binary is
  `.launch.argv[0]`. Run it with notes/run-tests-sandboxed.sh <binary> (bwrap: private /dev, /tmp, network, Xvfb,
  throwaway HOME: the tests write under appdata() and a first run seeds it from the real config). Web UI: `bun test` and `bun run typecheck` in src_assets/common/assets/web.
- Never run AudioTest on the desktop: it captures from the desktop's PipeWire and can wedge WirePlumber.
- A build without file capabilities (pkg/ares/usr/bin/ares by hand, service stopped) still streams isolated
  sessions: no private /dev, no gamepads. Real tests go through makepkg and pacman -U.
- Latency bench: notes/ab-latency.sh (ABBA) and tools/latency/ (tracked; never commit credentials or a config copy).
  Never give the bench a kept Steam: a leftover one loops the SteamKeeper. Results: docs/latency-measurements.md.
- Don't restart Ares while the user is streaming; test beside a live session with headless Gamescope. GPU tests
  slow the desktop (same GPU): notify 45 s ahead.

### How sessions run

- Every launch is isolated unless the app has `host-session`; default `isolation_method = gamescope_stream`: one
  Gamescope per session streaming to Ares over a socket, no card, seat or virtual display (the client's
  virtual_display flag is only Athena's "isolated session" switch). notes/isolated-sessions/README.md,
  minimal-setup.md. The Hermes-KMS code
  path is the fallback for a session account or a Gamescope without the backend. Per app: `isolation-method`,
  `gamescope-steam-mode`, `gamescope-args`; Ares logs the full command. There is no `none` method, by the user's
  decision.
- Clients: Athena (Android) and Athena-DE (desktop). Latency: stock SurfaceFlinger lead and Athena's "keep" pacing;
  iGPU encode and PyroWave not worth it. notes/isolated-sessions/latency.md, docs/latency-measurements.md.
- Devices: a session gets a private /dev (mount namespace, no userns) mirroring only its own devices, its own
  /sys/class/hidraw, and /dev/snd hidden; needs cap_sys_admin,cap_mknod,cap_sys_chroot+p. Steam Input pads are
  matched by the /dev their uinput holders see (§36). Per app `isolate-devices`, `isolate-sound`,
  `stop-desktop-steam`. notes/isolated-sessions/input-isolation.md.
- Audio and microphone: each session runs its own pipewire + wireplumber in its runtime dir; the sink and the client
  mic live there and the host server sees nothing. The mic (`stream_mic = enabled`, UDP base+12, Apollo format) is
  an Audio/Source fed from a 30-80 ms jitter buffer (~35 ms). notes/isolated-sessions/audio.md, microphone.md. Test
  app "Mic Test" (notes tools/mictest.c).
- Same-user sessions get their own dbus-daemon at $XDG_RUNTIME_DIR/bus (Steam's runtime needs a session bus, §35).
  discord-ipc-N is linked into the session for Rich Presence (§30). Steam's leaked /dev/shm segments are swept at
  session stop and startup.
- Steam: Ares adds `-e --xwayland-count 2` when the app's program is `steam` (overlay, §15), and holds X lock files
  so Steam's games land on Gamescope's Xwaylands (§33). A desktop Steam outside the sessions is stopped before a
  launch; Ares tells its own apart by started_by_ares(), not by mount namespace.
- Steam library: apps.json `"steam-library": "installed"|"all"` on the Steam entry lists one app per game (stable
  UUIDs, `<SteamAppId>` in /applist, capsule art); `steam-library-keep-running` (default true) keeps that Steam warm
  while Ares runs; a game a client left running is every client's running app. Athena writes .art files for Cocoon
  and deletes those of games no longer listed. notes/isolated-sessions/steam-library.md.
- HDR runs on the Gamescope stream; the client's panel luminance flows Athena -> Ares (src/client_hdr.h) ->
  Gamescope; games need GAMESCOPE_PATCHED_EDID_FILE, which Ares sets. notes/isolated-sessions/hdr.md, §38-39.
- Stream pause: a client showing nothing asks Ares to stop video and audio (notes/stream-pause.md).
- Stream curtain: a Steam game entry's stream is blank until the game's window (decided per frame in the capture,
  `steam-library-hide-steam-timeout` 7 s after the client's first picture); clients are told by control message
  0x7A01 (src/stream_curtain.h; notes/isolated-sessions/steam-library.md "The curtain per frame").
- Stream protocol version (src/ares_protocol.h, semantic, apart from Ares' own): `ares.protocol` in the capabilities
  reply; clients send theirs as the launch parameter `aresProtocol` (only logged). A change on the wire between Ares
  and its clients bumps it here and in Athena, in docs/CONTRACTS.md of d3adb5/retroid-client: MINOR for an addition
  older peers ignore, MAJOR otherwise. session/prepare takes no unknown key: never add one there.
- Controllers: per-app `gamepad` is ignored by isolated sessions (the global option applies, §17). No connect-time
  mouse nudge in isolated sessions (`isolated_ignore_mouse_wiggle`, §18). Pitch >> yaw on a natively portrait
  handheld: Steam gyro "Player Space" (§26).
- Opt-in stream settings, all off by default: stream_thread_priority (rtkit), gamescope_stream_poll events,
  minimum_fps_target -1, adaptive_fec, gamescope_stream_hdr_efc, vsync_double_buffer, keep_running, the logind
  inhibitors.

### Per game

- Games asking IsOverlayEnabled (invites) need the Steam launch option `SteamOS=1 %command%`, per game (the
  user's call; Ares sets nothing; -steamos3 rejected). §40.
- Pad input reaching the game under the Steam overlay: enable Steam Input for the controller type (§16).
- Gyro in a non-Steam game: Steam Input's virtual pad has no sensors. Turn Steam Input off for that game alone, so
  SDL3 reads the Switch Pro's session hidraw node (§44); the launch option `GAMESCOPE_UNFOCUS_UNDER_STEAM=1
  %command%` parks its X focus while Steam's menu has the keyboard (§45).
- MonoGame 3.8.5 Vulkan games loop swapchain recreation in Gamescope and leak VRAM until Xorg dies (§14):
  `ENABLE_GAMESCOPE_WSI=0` or the OpenGL build (§14a).
- Cemu from Steam: launch options `GDK_BACKEND=x11 %command%` (§27); the working pad is Steam's virtual pad, and
  Cemu saves controller0.xml only when Input Settings is closed (§28).
- Big Picture starting focused on the search bar is fixed in gamescope-ares (`steam_hover_nudge`, 6a1e904d; §21).

### Shelved or dropped

- Switch 2 Pro Controller (`gamepad = switch2`, branch `switch2-pro`) and the UHID Switch Pro with IMU (branch
  `switch-pro-uhid`): shelved 2026-12-11. Steam keeps the libusb pad's exclusive claim, so Steam-Input-off games
  get nothing; the user rejected making Steam ignore it. Don't retry unless SDL reads Switch 2 pads over hidraw.
  notes/switch2-pro-handoff-2026-12-11.md.
- Voice or soft-keyboard text through Gamescope's input method: dropped in the 2026-10-23 cleanup, never tested;
  code on `isolated-gamescope-pre-cleanup` (notes/isolated-sessions/voice-text-input.md).
- KDE Plasma nested in Gamescope ("KDE Plasma", "Steam + Desktop", "Plasma Bigscreen"; plasma.md): built in
  2026-10 on a Hermes-KMS card, not re-verified on the Gamescope stream.

## Open work

Ares has no issue tracker in this repository: where its open work is kept, and how to work on it, is in
notes/local-setup.md. Don't start handoff or "next session" files.

Ares follows upstream (cherry-picks only): keep our changes in own files with small hooks.
