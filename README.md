# FIFA 98 Online

**FIFA: Road to World Cup 98, back on the pitch.** Play the classic on Windows 10 and 11, and play it against your
friends again: over your LAN, or over the internet with your Steam friends, straight from the game's own menus.

*FIFA: Road to World Cup 98* came out in 1997 for Windows 95. On a modern PC it stops with an out-of-memory error,
hangs in the intro, echoes its sound and only knows network play over IPX, modems and serial cables. This mod fixes
all of that. Hosting and joining a game now works like you would expect from a game today: pick a match, host it,
your friend finds it in the list and joins. No IPX tools, no port forwarding, no room codes.

> A free, unofficial fan mod. Not made or supported by Electronic Arts. You need your own copy of the game.

## What you get

**Runs on a modern PC**
- **Starts and keeps running** on Windows 10/11: the memory check that failed on PCs with more than 2 GB is fixed,
  and so is the intro that froze on multi-core processors.
- **3D graphics** through dgVoodoo (the game's 3Dfx Glide mode, drawn with Direct3D 11), sharp and in full screen,
  or in a window with `FIFA98.exe -window`. The game renders 640x480 (4:3); on 16:9, 21:9 and 32:9 screens
  dgVoodoo scales it with the aspect ratio kept (pillarboxed on ultrawide, never stretched), so the picture is
  correct but fills the screen height only.
- **Smooth at your screen's refresh:** the frame rate follows the monitor the game window is on (60 Hz, 100 Hz, 144 Hz, ...)
  instead of running uncapped at about 2000 fps. Move the window to another monitor or change the refresh rate while
  playing, and the limit follows.
- **Clean sound**: the echo and crackle of the old sound engine are gone (DSOAL / OpenAL Soft).
- **Alt+Tab and the Windows key work** again, and the mouse is free when you switch to another window.
- **Your progress stays yours:** names, options and saves live in `Documents\My Games\FIFA 98`.
- **Version at a glance:** the main menu shows the mod version in small letters (`mod v0.4.4`) next to the
  EA SPORTS logo, for troubleshooting and testing.

**Multiplayer in the game itself**
- **Main menu > Multiplayer** opens the game browser: games on your **LAN**, games of your **Steam friends** and
  **public games of everybody** who plays FIFA 98 Online show up in the same list, by themselves.
- **Open to Everyone or Friends only:** the button in the game browser decides who can find the game you host:
  every Steam player, or only your Steam friends.
- **Host Game:** choose the match type (a Friendly, for example), and your game is open. Players see it in their
  list, and you can invite friends through the Steam overlay (Shift+Tab).
- **Over the internet without port forwarding**: Steam connects you through its relay servers.
- **Two players per game**, one on each side. A full game disappears from the list until a seat is free again.
- **Lobby** with chat and the list of players; the host kicks if needed and starts the match.
- **Everyone picks his own side:** the host chooses the team on the left, his friend the team on the right.
- **One cursor per player.** In the original every PC showed the host's mouse moving around; now you only see your
  own pointer. Left the lobby by accident? The X takes the player who joined back to the game browser.
- **Football names:** every start gives you the name of a star of that time (Zidane, Bergkamp, Batistuta, Del Piero,
  Okocha, ...). Click the name in the game browser to type your own for that session.

**Menus of today**
- Modem, serial and IPX are gone; the menus speak of **Multiplayer**, **Host Game**, **Join Game**, **Lobby**,
  **Chat** and **Kick Player**, in English, Dutch, German, French, Spanish, Italian and Swedish.
- The screen title says **multiplayer**, drawn with the game's own title font.

## Installing (2 minutes)

You need the PC version of *FIFA: Road to World Cup 98*, fully installed (the mod expects the English/European
`fifartwc.exe` of 1,616,384 bytes).

**Don't have the game?** This works with the version from
[My Abandonware](https://www.myabandonware.com/download/pp5e-fifa-road-to-world-cup-98).

1. Download **FIFA98.exe** from the [Releases](https://github.com/patatties/fifa98-online/releases) page.
2. Put it in your FIFA 98 folder, **next to `fifartwc.exe`**.
3. Start **FIFA98.exe**. That's it.

Your installation stays exactly as it was: FIFA98.exe changes nothing in the game folder and does not touch the
registry. It brings its own copies of dgVoodoo, DSOAL and the Steam API, applies the mod to the game while it starts,
and cleans up after itself when you quit. To remove the mod, delete FIFA98.exe.

**FIFA98.exe updates itself.** At every start it checks for a new release here and, if there is one, takes it before the game starts. Everybody plays the same version without thinking about it. A FIFA98.exe with the whole game inside updates itself too: it downloads only the ~3 MB release (checked by SHA-256 against both the release's `checksums.txt` and GitHub's asset digest) and rebuilds itself from it, keeping the game's own files; if anything fails, the old exe stays and the game starts as it was. If the folder of FIFA98.exe cannot be written (for example Program Files), the new version is kept in `Documents\My Games\FIFA 98\cache\update` and started from there, and moved next to FIFA98.exe once the folder is writable again. Updates are off with `-noupdate` (this start), a file named `no-update` in `Documents\My Games\FIFA 98`, or `FIFA98_NOUPDATE=1`.

**Steam** is only needed for playing over the internet: have Steam running and logged in when you start the game.
Without Steam you play on your LAN. (The mod uses Steam's test app for now, so your friends see you as playing
*Spacewar*.)

### "Windows protected your PC"

The first time, Windows may show a blue **Windows protected your PC** (SmartScreen) window. That happens because the
mod is made by hobbyists and not signed with a paid certificate, so Windows does not know it yet. It is not a virus
warning. Click **More info**, then **Run anyway**. Windows remembers this, so you only do it once.

## Playing

**Hosting:** *Multiplayer*, set **Open to** (Everyone or Friends only), click *Host Game*, choose the match type, and you are in the lobby. Invite friends through the
Steam overlay (Shift+Tab) or wait until they join. Press the tick when your opponent is in.

**Joining:** *Multiplayer*, pick the game in the list and click **Join Game**. LAN games, games of Steam friends and
public games all appear there.

**In the menus of a match** the host leads (match options, starting); each player picks his own team in Team Select.

### Tips

- **Same version for everybody:** every player needs the same game and the same FIFA98.exe.
- **Play in a window:** start `FIFA98.exe -window` (for example from a shortcut).
- **Your own name** sticks for the session; the next start gives you a new star again.

### Command line

`FIFA98.exe` understands these options (for shortcuts, and for launchers such as TwoFly):

| Option | What it does |
|---|---|
| `-window` | Play in a window. |
| `-noupdate` | Skip the update check at this start. |
| `--update-only` | Update FIFA98.exe and exit, without starting the game and without any window. Works for both builds. Exit code `0`: up to date or updated; `1`: update failed (offline, bad download, no disk space); `2`: updates are off (`-noupdate`, the `no-update` file or `FIFA98_NOUPDATE=1`). The result is in `logs\update.log`. |
| `-host lan` / `-host steam` | Go straight to the lobby of a new game (Friendly) that you host. From 0.4.7, `-host lan` keeps Steam off for this run. `-host steam` still allows LAN players too. Earlier releases may advertise either choice on Steam. |
| `-who all` / `-who friends` / `-who private` | With `-host steam`: who can find the game over Steam: everyone (default), only your Steam friends, or only players you invite (an invite-only lobby that no list shows; use **Invite Friend** in the lobby). On LAN everyone in the network sees the game. |
| `-join lan:<ip>` | Go straight into the lobby of the game hosted at that address (or computer name). |
| `-join steam:<id>` | Go straight into the lobby of a Steam host: the host's SteamID64, or the Steam lobby id. |
| `-name <name>` | Your player name for this session (use quotes for a name with spaces). |

If the game to join does not answer within 20 seconds, or joining fails three times, you land in the normal game
list with every game listed, and the log says why. FIFA 98 games have no password: `-password` is accepted and
ignored. Team choice and half length are set in the game's own menus.

Examples:

```
FIFA98.exe --update-only
FIFA98.exe -host steam -who friends -name "Dennis"
FIFA98.exe -join lan:192.168.1.20
FIFA98.exe -join steam:76561197960287930
```

`Documents\My Games\FIFA 98\version.txt` holds the version of the last FIFA98.exe that started or updated.

### Something went wrong?

The mod writes its logs to `Documents\My Games\FIFA 98\logs`: `fifa98net.log` (network, Steam, errors; a second
instance on the same PC writes `fifa98net-2.log`) and `update.log`. Send `fifa98net.log` with a
short description of what happened, or [open an issue](https://github.com/patatties/fifa98-online/issues).

## Coming next

- **Xbox and PlayStation controllers** out of the box, with a sensible button layout.
- **Controller Select:** every player moves only his own controllers to his own side.
- A full multiplayer match test over Steam between two PCs.

See [goal.md](goal.md) for the goals and [to-do.md](to-do.md) for all open work.

---

## For developers

**This repo contains our original mod code plus Valve's `steam_api.dll` and FIFA 98 branding in launcher assets.** The game files of EA never go in here: the
`.gitignore` whitelists our files, and the folder you build in is the game folder itself. The original code is [MIT-licensed](LICENSE); Valve's DLL, game files and branding are **not** MIT. See [third-party notices](THIRD-PARTY-NOTICES.md) and keep their original license and copyright notices intact.

### Layout

| Path | What |
|---|---|
| `mod/patches/fifartwc.patch` | Byte patches for `fifartwc.exe` (memory check, Glide, CPU affinity, DLL loader, menu flow), applied to the original exe |
| `mod/patches/text.patch` | Modern menu texts for the `COMMON/FC*.BIN` string tables (by index, 7 languages) |
| `mod/net/fifa98net.c` | The mod DLL: LAN + Steam transport behind the game's IPX layer, SAP agent, menus (cursor owner, lobby, team sides, host flow), player names |
| `mod/net/vfs.c`, `mod/net/pak.h` | File layer of FIFA98.exe: game files from the exe or the original folder, saves in My Games |
| `mod/launcher/launcher.c` | FIFA98.exe launcher (self-update, run folder, command line) |
| `mod/VERSION`, `mod/release.ps1` | Version of the release, and the script that publishes it |
| `mod/tools/petool/` | .NET tool: disassembler (Iced), patcher, FCLG text tables, EA BIGF/RefPack/FSH, title graphic, archive packer |
| `mod/test/` | Test helpers: windowed instances, window-message input, two-instance LAN scenario |
| `goal.md`, `to-do.md` | Goals and the work list (research notes with addresses included) |

### Building

Needs the .NET SDK and the portable [llvm-mingw](https://github.com/mstorsjo/llvm-mingw/releases) (ucrt-x86_64)
unpacked to `mod\tools\llvm-mingw`. Keep an untouched copy of the original exe as `fifartwc_origineel.exe` in the game
folder, then:

```powershell
.\mod\build.ps1
```

This builds the patched exe, `fifa98net.dll`, the menu texts and title, and both releases:

- `dist\patch\FIFA98.exe`: the release (our files, plus the changes to EA's files as diffs against the originals)
- `dist\full\FIFA98.exe`: the whole game in one exe, built from your own installation, for your own use

`dist\` and `mod\build\` are not in git.

The game folder is the repo root (clone the repo into your FIFA 98 folder). Alternatively keep the repo apart and
the game in `..\work\game` next to it; the builds then go to `..\work\dist`. `$env:FIFA98_GAME` points the scripts at
any other game folder (see `mod\paths.ps1`).

### Releasing

Raise the version in `mod\VERSION`, commit, then:

```powershell
.\mod\release.ps1 -Notes "What changed"
```

This builds everything and publishes `dist\patch\FIFA98.exe` as GitHub release `v<version>`. Every player's FIFA98.exe picks it up at its next start (the update log is `Documents\My Games\FIFA 98\logs\update.log`).

After the release is on GitHub, never before it, put it on the signed update list as well:
`python C:\DEV\GamesDev\_tools\r2\updates.py publish fifa98-online`. The game asks that list first and GitHub second. Test: `mod\test\update-list-test.py`.

### How the multiplayer works

FIFA 98 has a transport registry for its network code; its menu lists the registered transports. The DLL registers
one transport (*LAN + Steam*) that reuses the game's own IPX transport, and replaces the game's Winsock imports with a
virtual IPX network: IPX packets travel as UDP on the LAN and as Steam networking messages over the internet. Game
discovery is the game's own Novell SAP protocol; a small SAP agent in the DLL answers for the host at once. The menus
of a network game are lockstep: every PC runs them on the same shared input, so changes there are decided only from
that shared input to keep every PC in step.

### Finding games from another program (LAN and Steam)

For launchers that want their own game list. The format is fixed for wire version 1.

**LAN.** Every packet is UDP. Broadcasts go to port **21398** (bound with `SO_REUSEADDR`, so a listener can share it);
answers come back by unicast to the sender's address. A packet is a 22-byte header followed by an IPX payload:

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | magic `46 39 38 4E` ("F98N") |
| 4 | 1 | wire version `01` |
| 5 | 1 | `00` |
| 6 | 6 | source node (random per game instance; pick your own, with bit `0x02` of the first byte set) |
| 12 | 2 | source IPX socket (big-endian) |
| 14 | 6 | destination node (`FF FF FF FF FF FF` = broadcast) |
| 20 | 2 | destination IPX socket (big-endian) |

Game discovery is Novell SAP on IPX socket `0x0452`, service type `0x08BE`:

- **Query:** header (destination node broadcast, destination socket `04 52`) + payload `00 01 08 BE`.
- **Answer / advert:** payload `00 02` followed by 64-byte entries: service type (2, `08 BE`), name (48, zero
  padded, as the game advertises it), network (4), node (6), IPX socket (2), hops (2). The host answers a query at
  once and also broadcasts the same advert regularly, so listening on port 21398 is enough to see LAN games.
- A full game (2 players) stops answering and drops out of every list.

**Steam.** A host creates a lobby (AppID 480 unless `steam_appid.txt` says otherwise) with lobby data
`game=fifa98-online`, `ver=<mod version>`, `host=<host SteamID64>`, `name=<player name>`, `mode=<match type>` and
`players=<n>/2`. "Everyone" makes it public (findable with a lobby list filter on `game` and `ver`); "Friends only"
makes it friends-only (visible through the friend's game info). `-join steam:<host SteamID64 or lobby id>` joins it.
