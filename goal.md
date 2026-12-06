# FIFA 98 – goals

What this project is for. Every change should serve one of these goals; `to-do.md` lists the concrete work.

## Main goals

1. **Runs on modern Windows from one portable folder.** Put `FIFA98.exe` next to the original game, start it, play.
   No installer, no registry keys, no compatibility shims outside the folder.
2. **Multiplayer inside the game's own menus.** LAN and Steam appear as choices in FIFA 98's
   original *Network Protocol* menu; hosting, finding and joining a game all happen through the
   game's own screens (Initiate / Join Network Game). No external launcher, room codes or batch files.
   - **LAN:** games on the local network are found automatically.
   - **Steam:** play with Steam friends over the internet without port forwarding
     (friends-only lobby, invite/join via Steam, traffic over the Steam relay).
3. **Old network options removed.** Modem, serial and raw IPX are replaced by LAN and Steam.
4. **Play feels like the original.** Correct speed, sound and image; full matches without desync.

## Ground rules

- Change only files inside the game folder (see the retro-games rule: no registry, no system-wide installs).
- EA game files never go into git; the repo holds only our own work (`.gitignore` whitelist).
- Every exe change is reproducible: `mod/patches/fifartwc.patch` + `mod/build.ps1` from the original exe.
- Self-testing with screenshots is allowed; announce before starting game windows.

## How we get there (design decisions)

- The exe has a transport registry (`006134B0`, count `0055D34C`, up to 8 entries); the menu builds
  its protocol list from it (`getnetservices`). We add our own transports **"LAN"** and **"Steam"**
  there, so they show up in the original menu automatically.
- Both reuse the game's existing IPX transport logic (game discovery via SAP, game list, packets).
  Our `fifa98net.dll` replaces the game's Winsock imports with a virtual IPX network:
  UDP for LAN, `ISteamNetworkingMessages` for Steam. This replaces ipxwrapper.
- Steam uses the flat `steam_api.dll` (32-bit) via `GetProcAddress`, AppID 480 (Spacewar) for testing.
- Toolchain: portable llvm-mingw in `mod/tools/llvm-mingw` (not in git).
