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
