# Instructions for Claude (FIFA 98 Online)

FIFA: Road to World Cup 98 on modern Windows, with in-game multiplayer over LAN and Steam.
The user talks to you in Dutch. Answer in Dutch. Code, comments, commits and docs are in English.

**This repo is PUBLIC.** Never commit EA's game files, a full build, or personal data (Steam IDs, names from
logs or screenshots). The `.gitignore` is a whitelist.

## Start of every session

Read [goal.md](goal.md) and [to-do.md](to-do.md), then continue with the first open item.

Then check the private tracker `patatties/gamesdev-tracker` for open issues with label `fifa98`:
`gh api "repos/patatties/gamesdev-tracker/issues?labels=fifa98&state=open"`. Its README explains the workflow.

## Requests from other projects (gamesdev-tracker)

All tasks for Peter's games, including requests from other projects such as the TwoFly launcher (label `twofly`),
are issues in `patatties/gamesdev-tracker`, one label per game. Ours is `fifa98`.

- Pick up every open `fifa98` issue the usual way: add it to `to-do.md`, build, test, commit, push.
- Release it through `mod\release.ps1` (the release step; it also runs `mod\release-full.ps1`).
- Then close the issue with a short comment on what now works: the exact switch names, an example command line,
  the version it shipped in, and anything that differs from the request. Partly done: say what is done and what is
  left, and leave it open. Questions for the requesting project go in a comment on the issue.
- Never paste personal data in the tracker (Steam IDs, names from logs or screenshots), even though it is private.

Why: requests between projects stay internal, and the requesting project's agent reads the closing comment to
update its side (TwoFly's game profiles follow what the games document there).

## Release notes (gamesdev-tracker #22)

TwoFly shows each GitHub release's notes as **What's new** on the game's card, as plain text. So for every release:

- English, and it starts with what changed for the player, grouped as `New:`, `Changed:`, `Fixed:` with one short
  `- ` line per change. No Markdown headings, bold, pictures or links that the reader must open.
- Build details, commit hashes and install steps come after that, or go in the README.
- Pass the notes with `-NotesFile` (or `-Notes`) to `mod\release.ps1`; it refuses a release without notes.
- Fixing old notes: change only the text (never tags, assets or the latest/pre-release state), and only what the
  commits clearly show.

## Working rules (agreed with the user)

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
