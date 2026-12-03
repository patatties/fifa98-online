# FIFA 98 (Road to World Cup 98) – to-do

Goal: FIFA 98 runs on modern Windows from one portable folder, and multiplayer works
**in-game** over **LAN** and **Steam** (invite friends, no port forwarding). Modem, serial
and raw IPX go away.

Rules: change only files inside the game folder (no registry, no installed shims).
Do not commit EA game files (the `.gitignore` whitelists our own files only).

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
- [ ] Map the game's network layer: transport abstraction around `openpacketconnection`, `win\ipx.c` (`ipxopensocket`, `WINIPXSend`, `WINIPXRecv`, `WINIPXFlush`), serial/modem code (`comm/modems.cfg`)
- [ ] Find the network menu (which transport options exist, where the menu text lives: exe or `FEPACK`/`COMMON` data)
- [ ] Packet format/size limits (`openpacketconnection - PACKETSIZE IS GREATER THAN TRANSPORT LAYER'S MAXIMUM`), max players, how host/join and player discovery work over IPX
- [ ] Native 32-bit toolchain without installing anything system-wide (llvm-mingw portable or similar)
- [ ] Steam: 32-bit `steam_api.dll`, AppID 480 (Spacewar), flat API via `GetProcAddress` (no SDK headers needed)

### Build
- [ ] Our own `fifa98net.dll`, loaded by the exe (extend the entry stub), replacing the IPX transport functions
- [ ] LAN transport: UDP broadcast discovery + direct UDP
- [ ] Steam transport: lobby (friends-only), invite via Steam overlay / friends list, join via invite, P2P over `ISteamNetworkingMessages` (Steam relay)
- [ ] Menu: replace IPX/Modem/Serial with "LAN" and "Steam"; remove modem/serial code paths
- [ ] Remove ipxwrapper (`wsock32.dll`, `ipxwrapper.dll`, `dpwsockx.dll`, `ipxconfig.exe`, `dplay-setup.exe`, ini/log) once our transport works

### Test
- [ ] LAN: two instances on one PC (windowed), then two PCs
- [ ] Steam: two PCs with different Steam accounts (needs a friend/second account)
- [ ] Full match over each transport without desync

## Loose ends
- [ ] Game speed check: the old shim had `EmulateSlowCPU` (not reproduced; check the game doesn't run too fast)
- [ ] Clean up unused files: `dsound.dll.off`, `dsound.ini*` (IndirectSound), `Fifartwc_safe.exe` (unknown origin), `_backup_*` folders
- [ ] Player name lives in `USER/network.dat` (currently "Siljo") – set from Steam name?
