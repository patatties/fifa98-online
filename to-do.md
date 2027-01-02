# FIFA 98 (Road to World Cup 98) – to-do

Goal: FIFA 98 runs on modern Windows from one portable folder, and multiplayer works
**in-game** over **LAN** and **Steam** (invite friends, no port forwarding). Modem, serial
and raw IPX go away.

Rules: change only files inside the game folder (no registry, no installed shims).
Do not commit EA game files (the `.gitignore` whitelists our own files only).

## Pending verification

- [ ] 0.4.7: verify direct LAN Friendly hosting and a guest joining on the packaged game. The offline host-privacy test checks DLL loading and visibility flags, not lobby entry.

## Done

- [x] Memory check fixed in the exe (GlobalMemoryStatus overflow at >2 GB RAM → "initmem - INSUFFICIENT MEMORY")
- [x] 3D card check forced to Voodoo → Glide via dgVoodoo, no registry key needed
- [x] Single-CPU affinity via an entry-point stub in the exe (intro videos deadlocked on multi-core)
- [x] dgVoodoo 2.87.6 incl. `DDraw.dll`/`D3DImm.dll`, `FullScreenMode = true` → stays fullscreen
- [x] Sound: DSOAL r648 (`dsound.dll` + `dsoal-aldrv.dll` + `alsoft.ini`) fixes the echo/clipping of the game's WRITEPRIMARY mixer
- [x] All exe patches documented in `mod/patches/fifartwc.patch`, rebuilt by `mod/build.ps1` (verified byte-identical)
- [x] Old siljo-planet host/join scripts moved to `_backup_siljo/`
- [x] Private GitHub repo

## To do – multiplayer in-game (Steam + LAN)

### Research
- [x] Network layer mapped. Transport registry: descriptors at `006134B0[]`, state blocks at `00613490[]`, count `0055D34C`.
      IPX descriptor at `0055D354`: name, 16-byte GUID, then Watcom-convention function table
      (+14 init/WSAStartup, +18 shutdown, +1C open `004B3A78`, +20 close, +28 advertise (SAP host thread `00513230`),
      +2C stop advertising, +30 query games (SAP query `00512DD0`), +4C data ready, +50 send `004B3E54`, +54 recv `004B3F8C`, ...).
      IPX registers once in `004B4180`, called from network menu init `00437957`. openpacketconnection picks the transport by GUID.
- [x] Menu: the protocol list is built from the registry (`getnetservices` → `SERVICELIST`, currently only "IPX");
      found games go into `GAMELIST` (max 32). Menu screens are `FEPACK/MODNET.ALL`, `MN*.ALL`; texts in `COMMON/FC*.BIN`.
- [x] Winsock use: only AF_IPX datagram sockets (`socket/bind/getsockname/setsockopt/ioctlsocket/sendto/recvfrom/select/closesocket`),
      import thunks at `0053E9B6..0053EA1C`, IAT `0053F5DC..0053F60C`. Discovery = Novell SAP (socket `0x452`, service type `0x8BE`).
      Receive buffer `0x11C` bytes.
- [x] Toolchain: llvm-mingw 20261202 portable in `mod/tools/llvm-mingw` (gitignored)
- [x] Steam: local 32-bit `steam_api.dll` (2026) exports the flat API incl. `ISteamNetworkingMessages`, Matchmaking v009, ManualDispatch

### Build
- [x] `fifa98net.dll` (mod/net), loaded by the entry stub; registers "LAN" in the game's transport registry
      (service table must be the game's `005701EC`) and replaces the Winsock imports with a virtual IPX network
- [x] LAN transport: UDP broadcast discovery (port 21398, SO_REUSEADDR) + direct UDP; node = random 6 bytes per instance
- [x] One combined transport "LAN + Steam" ("LAN" when Steam is not available): broadcasts go to the LAN and to Steam targets, unicasts take the route the peer was learned on
- [x] Steam backend (2026-12-03): steam_api.dll loaded at runtime (flat API, ManualDispatch), AppID 480 unless steam_appid.txt/SteamAppId; host binds SAP socket → friends-only lobby + rich presence; friends in a lobby of this app, invites ("Join game"/lobby invite) and known peers receive "find games"; traffic over `ISteamNetworkingMessages` (relay). Tested alone: init, lobby create/leave, LAN still fine. **Needs a 2nd Steam account/PC to test joining.**
- [x] steam_api.dll in git (32-bit, from Generals Zero Hour) and inside FIFA98.exe
- [x] AppID 480 ("Spacewar") stays: no own Steamworks app (user decision 2026-12-04). Friends see "Spacewar"; an invite cannot start FIFA when it is not running
- [x] ipxwrapper removed (`wsock32.dll`, `ipxwrapper.dll`, `dpwsockx.dll`, `ipxconfig.exe`, `dplay-setup.exe`, ini/log; to the Recycle Bin 2026-12-04)
- [x] Default player name = random 1998 star each start, unless the player typed a name (`USER/network.dat`, CRC16 table `55D0F0`, init FBEA; last generated name in `USER/fifa98net.ini`)
- [x] With Steam the player name is the Steam name (Windows-1252 characters only, max 20); a typed name is kept; without Steam a random star (2026-12-04)
- [x] SAP agent in the DLL answers "find games" queries for the host at once (host SAP thread is slow)
- [x] Two CPU cores while a network session is open (on one core the host stalls ~1 s and joins failed); 1 core otherwise for the intro videos. Watch for multi-core trouble in matches

### Menu (option A: modern flow in the original FIFA 98 style, chosen 2026-12-03)
Flow today: Main Menu → *Modem/Network* → (*Modem Connect* | *Network Connect*) → *Network Connect Menu*
(Games list, Machine Name, Network Protocol, Join / Initiate) → *Master-Initiate Menu* (lobby: message box, machine names, Eject, âœ“).
- [x] Main menu "Modem/Network" → "Multiplayer", straight to the game browser ("mncon"); Back → main menu (exe patch, 2026-12-03)
- [x] Texts modernised in 7 languages (`mod/patches/text.patch`, applied by build.ps1 to `_originalCOMMON`):
      Multiplayer, Find or host a game, Host Game / Join Game, Player Name, Network, Lobby, Chat, Kick Player, No games found
- [x] Modem/serial screens unreachable (old chooser "mnselect" skipped)
- [x] Title graphic "modem/network" on these screens (`FEPACK/MODNET.ALL` → `mdntitl.fsh`, RefPack/BIGF; petool `bigf` lists it)
- [x] Network button became **Open to: Everyone / Friends only** (two transports, public or friends-only Steam lobby); the browser also lists public games of everybody with the same mod version (Steam lobby list, keys game/ver/host/name) (2026-12-04)
- [x] **2 players per game** (2026-12-04): Steam lobby max 2 members, lobby data `players` = n/2, lobby not joinable (not listed) when full; on the host a full game stops answering SAP find queries (invisible on LAN too) and refuses `EA add` joins of other PCs. Player count = 1 + bits in `5C4878` (mask of the other connected PCs, set at 00436C90, cleared at 00436CB0). Tested with 3 instances (`mod/test/lan3.ps1`): C sees an empty list while A and B are in the lobby
- Note: screens are hardcoded in the exe: handlers per screen name (e.g. mnselect `00455A10`, goto = `0043F1A0(name)`), graphics in `FEPACK/*.ALL`
- [x] Lobby: while the host is alone, the Kick Player button is **Invite Friend** (text 656, old modem "Dial") and opens the Steam overlay invite dialog; Kick Player again once someone joined. Hooks: kick click `004562C0`, kick disable `004563B3` (2026-12-04)
- [x] Main menu "Match Select" → "Local Game"; player name editable in the game browser (field already existed; a typed name is kept)

### Test
- [x] LAN, two instances on one PC (2026-12-03): game found, joined, lobby "Siljo / Siljo 1", host → Match Select →
      Friendly → Team Select → Controller Select, all in sync on both. (`mod/test/lan2.ps1`, `FIFA98_MULTI=1` allows a 2nd instance)
- [x] Join reliability: 3/3 joins with SAP agent + 2 cores (`mod/test/lan2.ps1`, ~30 s per run; intros skipped with space)
- [ ] LAN: full match (needs real keyboard input per window – controller select reads the keyboard directly), then two PCs
- [ ] Steam: two PCs with different Steam accounts (needs a friend/second account)
- [ ] Full match over each transport without desync

## FIFA98.exe (single exe + patch), 2026-12-03
- [x] `dist\full\FIFA98.exe` (~273 MB, whole game inside; for own use, never in git / public) and `dist\patch\FIFA98.exe` (~3 MB, our work + diffs; put next to an original fifartwc.exe, the installation stays untouched)
- [x] Programs go to `%TEMP%\FIFA98-run-<pid>` (removed on exit, stale ones cleaned at start); all data straight from the exe / original folder via `mod/net/vfs.c`; saves + log in `Documents\My Games\FIFA 98`; `-window` plays in a window
- [x] Tested: both builds start, menus, multiplayer screen, Steam init. Not yet: a full match from the single exe
- [x] Public repo + first release **v0.1.0** (2026-12-04): https://github.com/patatties/fifa98-online/releases/tag/v0.1.0 (patch FIFA98.exe)
- [x] Patch FIFA98.exe updates itself from the latest GitHub release at every start (tested 0.0.9 -> 0.1.0); `-noupdate`; `mod/release.ps1` publishes (raise `mod/VERSION` first)
- [x] Icon for FIFA98.exe (FIFA 98 logo, v0.2.0)
- [x] SmartScreen warning for unsigned exe: explained in the README

## Multiplayer input (feedback 2026-12-03)
- [x] Alt+Tab / Windows key work again (game's WH_KEYBOARD hook not installed); cursor recentring only while the game window is active
- [x] Player name: random 1998 star at every start; a typed name holds for that session only (2026-12-04)
- Findings shared cursor: menus are lockstep; every PC sends the raw input of all its controllers in `EA dat` packets (95 bytes). The mouse is a controller: packed `x | y << 10` (10-bit fields) by the controller code `0043C9xx-0043CA72`; mouse state in `600394` (x) / `600390` (y) / `60039C` (buttons), WM_MOUSE* handlers `475830`/`475880` → `004919E4`
- [x] Step 1 (2026-12-04): only the cursor owner (host) sees the menu cursor in a network game; menu logic unchanged. Facts: per-PC input records `5E02C0` (10 bytes, index = PC), cursor owner `5E0320`, net game `5C4848`, this PC `[5C4998]+6C`, master `5C4840`; owner functions `441170`/`4411A0`; FE input loop `43EF5B`; cursor draw `4436A0`/`4436F0`
- [x] Joiner can leave the lobby: own Windows pointer there, X runs the disconnect action (`456150`) on his PC only (2026-12-04)
- [x] Team Select (`fteamsel`): host left team, joiner right team; owner function `441170` replaced (deterministic from the shared records) (2026-12-04)
- [ ] Controller Select (`fcontrol`): each PC may only move its own controllers to its own side (host left, joiner right)
- [x] New flow (user, 2026-12-04, done): Multiplayer → choose match type (Friendly) → Host Game → lobby → straight to Team Select (host left, joiner right) → Controller Select (own side only). Skip Match Select after the lobby.

## Controllers (user, 2026-12-04)
- [ ] (user checks his controllers 2026-12-05 first) Modern controllers: Xbox (XInput) and PlayStation (DualShock 4 / DualSense) work out of the box, with a sensible default button layout. The game reads joysticks via winmm (`joyGetNumDevs`, `joyGetDevCapsA`, `joyGetPosEx`): feed XInput / PlayStation (HID) pads through those
- [x] **Shared cursor** (original note, solved by step 1 + lobby + Team Select): after connecting, one player's mouse moves the menu cursor on every PC (lockstep menus share all input). Wanted: everyone controls only his own side, no remote cursor visible. Investigate how menu input is merged/sent (window proc `RegisterClassA` at `00475F1A`), then: host drives match setup, each player only his own controller/team choice, remote cursor hidden
- [x] Cursor checks done with lan2.ps1 + screenshots (2026-12-04)

## TwoFly launcher (gamesdev-tracker, 2026-12-11)
- [x] `--update-only`: update and exit, no window; exit 0 / 1 / 2 (full build or `-noupdate` = updates off); `version.txt` in My Games
- [x] Logs always in `Documents\My Games\FIFA 98\logs` (`fifa98net.log`, `fifa98net-2.log`, `update.log`), also when `fifartwc.exe` runs on its own
- [x] `-host lan|steam` (+ `-who all|friends`), `-join lan:<ip>` / `-join steam:<SteamID64 or lobby id>`, `-name <name>`: the DLL walks the game's own menus (Multiplayer, Host Game + Friendly, or the target's game + Join Game). Fallback: the normal game list after 20 s or 3 failed joins, reason in the log
- [x] README: command line and the LAN discovery packet / Steam lobby keys for other programs
- [x] Tested on the Windows PC (2026-12-11), `mod/test/cmdline.ps1` green: `--update-only` patch exit 0 / full exit 2,
  no game process; `-host lan` + `-join lan:<LAN ip>` reach the lobby by themselves in 19 s (main menu reached
  ~6 s after start, so `mainmenu` and the intro skip work; join on try 1). `-join` to an unreachable address lands
  in the game list after 20 s with the reason in the log. `mod/test/lan2.ps1` (clicked by hand) still green
- [x] Log line for `-name` showed an empty name (the game had not loaded it yet); the test now joins the adapter
  with the default route instead of the first address (could be a Hyper-V switch)
- [ ] `-join steam:` between two PCs (needs a second Steam account)
- [ ] Not done: `-password` (FIFA 98 games have no password; accepted and ignored), team choice and half length from the command line
- [x] Full build updates itself (tracker #6, 2026-12-12): at every start and with `--update-only` it downloads only the
  public patch FIFA98.exe (~3 MB, SHA-256 from GitHub's asset digest, CRC per file) and writes a new exe: new launcher,
  our new files, EA files copied from itself, patched EA files rebuilt from `_original\...` copies kept in the full exe
  + the new diffs. All-or-nothing (`.new`, swap via `.old`), restart with `FIFA98_SELFUPDATED=1` (loop protection).
  Opt-out: `-noupdate`, `no-update` file in My Games\FIFA 98, `FIFA98_NOUPDATE=1`. Small "updating" note, never focused.
  Test: `mod/test/update-test.ps1` (fake GitHub on localhost via `FIFA98_UPDATE_URL`)
- [ ] Test the full-build update on the Windows PC (`mod/test/update-test.ps1`, `mod/test/cmdline.ps1`)
- [x] `-who private`: invite-only Steam lobby (type private, no "Join game" rich presence), via Invite Friend

## Loose ends
- [x] Game speed: perfect on a modern PC (checked by the user 2026-12-04)
- [x] Unused files cleaned up (`dsound.dll.off`, `dsound.ini*`/`dsound.log`, `Fifartwc_safe.exe`, `_backup_*`; to the Recycle Bin 2026-12-04)

## Release notes for TwoFly (gamesdev-tracker #22, 2026-12-13)
- [x] Rule in CLAUDE.md + `mod/release.ps1` refuses a release without notes (English, plain text, New/Changed/Fixed, one line per change)
- [x] Notes of v0.4.0 and v0.3.0 rewritten as lists; v0.2.2 stray BOM removed (text only, tags/assets untouched)
- [x] 0.4.1 (2026-12-17): version info resource in FIFA98.exe (patch + full), twofly.json in mod and repack, repack end product copied to repack\dist, project moved to C:\DEV\GamesDev\fifa-98.
- [x] 0.4.2 (2026-12-17): small mod version in the main menu (menulogo.fsh of MAINMENU.ALL, stamped at build time by petool `stamp`); ultrawide assessed: the engine is fixed 640x480 4:3 (Glide), dgVoodoo `ScalingMode = stretched_4_3` + `KeepWindowAspectRatio = true` scales with the aspect kept and pillarboxes 21:9/32:9 — no stretch; native 21:9 rendering would need engine/UI rework and is documented as a deliberate limitation (README "What you get").
- [x] 0.4.3 (2026-12-17): frame rate limited to the refresh rate of the monitor under the game window (`fifa98net.dll` hooks the game's `_grBufferSwap@4` lookup and paces each frame with QPC; `MonitorFromWindow` + `EnumDisplaySettings` rechecked every 500 ms, so dragging to another monitor or a refresh change is followed; dgVoodoo `FPSLimit` stays 0 — its static limiter was tested and works (`FPSLimit=60` → 60.0 fps) but cannot follow). Test hooks: `FIFA98_REFRESH=<hz>` / `<saves>\refresh.txt` override, `FIFA98_FPSLOG=1` logs active fps, launcher `FIFA98_DGV_FPS=<hz>` writes dgVoodoo FPSLimit. Game logic is time-based (user confirmed game speed perfect at ~2000 fps), so pacing render frames does not change gameplay speed.
- [x] 0.4.4 (2026-12-17): read-only fallback (AGENTS 6.1): if the exe folder cannot be written, the update (patch or full build) is staged in `Documents\My Games\FIFA 98\cache\update\<version>\FIFA98.exe` and that newer exe is started now and on later starts (`FIFA98_BASEDIR` lets a cached patch exe read the game files from the original folder); once the folder is writable the cached exe is swapped in next to the original and the cache is removed. Updater also downloads and checks `checksums.txt` from the release (asset SHA-256 must match both `checksums.txt` and GitHub's digest). `release.ps1` publishes patch `FIFA98.exe` + `checksums.txt` + `twofly.json` (staged in `work\release-v<version>`). v0.4.3 landed on `main` (fast-forward from `claude/werkplek-fifa-98`). Test hook `FIFA98_DOCS` isolates Documents for tests; `update-test.ps1` covers good/bad digest, bad/missing checksums, read-only staging + cached start + promote/cleanup.
