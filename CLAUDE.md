# Instructions for Claude (FIFA 98 Online)

FIFA: Road to World Cup 98 on modern Windows, with in-game multiplayer over LAN and Steam.
The user talks to you in Dutch. Answer in Dutch. Code, comments, commits and docs are in English.

**This repo is PUBLIC.** Never commit EA's game files, a full build, or personal data (Steam IDs, names from
logs or screenshots). The `.gitignore` is a whitelist.

## Start of every session

Read [goal.md](goal.md) and [to-do.md](to-do.md), then continue with the first open item.

## Working rules (agreed with the user)

- **Work folder on the user's PCs:** all Claude work for this project lives in `OneDrive\gamesdev\fifa98-online-claude`
  (`C:\Users\patatties\OneDrive\...` on the Gaming-PC). Clones, notes, logs and scratch go there, never loose in OneDrive.

- **to-do.md is the single list of open work.** Add every new problem or wish; mark finished items; update it in the same commit as the work.
- **Commit and push** after each piece of work.
- **After every change, rebuild both deliverables** with `mod\build.ps1`: `dist\full\FIFA98.exe` and `dist\patch\FIFA98.exe`. The user tests with them.
- **Full build** (`dist\full\FIFA98.exe`, the whole game in one exe): after every committed change, run `mod\release-full.ps1` without asking. It puts the exe in:
  - the GitHub repo `patatties/full-games`, release `fifa98`. That repo stays **private forever**;
  - the user's personal OneDrive folder `Full-games` (`C:\Users\patatties\OneDrive\Full-games`).

  `mod\release.ps1`, the public patch release, runs it at the end too. The full build never goes anywhere public.
  Why: the user plays this exe and takes it to LAN parties, but EA's files must not be shared publicly.
- **Standalone:** change only files inside the game folder. No registry keys, no installed shims.
- **Legal questions are the user's call.** Don't raise them again.
- **Test yourself** with the scripts in `mod\test`.
  - Announce before starting test windows. Never test while the user plays.
  - Test windows are visible and windowed, at 10% volume. They never take focus, mouse or keyboard.
