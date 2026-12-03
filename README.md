# FIFA 98 â€“ modern Windows + online mod

Mod for *FIFA: Road to World Cup 98* (PC) so it runs on Windows 10/11 from a single portable
folder, with in-game multiplayer over LAN and Steam as the goal. See [to-do.md](to-do.md).

This repository contains only our own work. The game files are not included; you need your own copy.

## What is changed in the game folder

| File | Purpose |
|---|---|
| `fifartwc.exe` | Patched exe, built from `fifartwc_origineel.exe` + `mod/patches/fifartwc.patch` |
| `Glide*.dll`, `DDraw.dll`, `D3DImm.dll`, `dgVoodoo.conf` | dgVoodoo 2.87.6 (Glide + DirectDraw â†’ Direct3D 11), fullscreen |
| `dsound.dll`, `dsoal-aldrv.dll`, `alsoft.ini` | DSOAL r648 (DirectSound â†’ OpenAL Soft) |

## Rebuild the exe

```powershell
.\mod\build.ps1
```

Needs the .NET SDK. `mod/tools/petool` is a small PE tool (disassembler via Iced, patcher).

