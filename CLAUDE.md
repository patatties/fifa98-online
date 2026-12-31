# Instructions for Claude (FIFA 98 Online)

FIFA: Road to World Cup 98 on modern Windows, with in-game multiplayer over LAN and Steam.
The user talks to you in Dutch. Answer in Dutch. Code, comments, commits and docs are in English.

**This repo is PUBLIC.** Never commit EA's game files, a full build, or personal data (Steam IDs, names from
logs or screenshots). The `.gitignore` is a whitelist.

## Workplace (C:\DEV\GamesDev\AGENTS.md)

The base rules for every game are in `C:\DEV\GamesDev\AGENTS.md`; read and follow them. They win over this file where
the two differ. This game's fixed name is `fifa-98` (see `C:\DEV\GamesDev\GAMES.md`). Work only in:

- `C:\DEV\GamesDev\fifa-98\mod\`: this repo (`patatties/fifa98-online`, not renamed for now: the v0.4.0 updaters
  look for that name).
- `C:\DEV\GamesDev\fifa-98\work\`: never in git. `work\game\` is the game install the build reads and patches
  (`fifartwc_origineel.exe`, `_original\`, EA's data); `work\dist\full` and `work\dist\patch` hold the builds.
  `mod\paths.ps1` sets these paths for every script (`$env:FIFA98_GAME` overrides the game folder).
- `C:\DEV\GamesDev\fifa-98\repack\`: empty for now; the full build still lives in this repo.
- The full build goes to `OneDrive\Games\Games\FIFA98.exe`, nowhere else. State goes to
  `Documents\My Games\FIFA 98\`.

Never create other folders for this game (no copies on `F:\`, loose in `C:\DEV\` or in OneDrive). Variants are branches.

## Start of every session

Read [goal.md](goal.md) and [to-do.md](to-do.md), then continue with the first open item.

Then check the private tracker `patatties/gamesdev-tracker` for open issues with label `game:fifa-98` or the older
label `fifa98`: `gh api "repos/patatties/gamesdev-tracker/issues?labels=game:fifa-98&state=open"` (and the same with
`fifa98`). Its README explains the workflow. Requests from TwoFly carry `from:twofly`; requests to TwoFly get
`for:twofly` (template in `C:\DEV\GamesDev\AGENTS.md` 4b).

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
- After the release is on GitHub, never before it, put it on the signed update list as well:
  `python C:\DEV\GamesDev\_tools\r2\updates.py publish fifa98-online`. The game asks that list first and GitHub second.
- Fixing old notes: change only the text (never tags, assets or the latest/pre-release state), and only what the
  commits clearly show.

## Working rules (agreed with the user)

- **to-do.md is the single list of open work.** Add every new problem or wish; mark finished items; update it in the same commit as the work.
- **Commit and push** after each piece of work.
- **After every change, rebuild both deliverables** with `mod\build.ps1`: `work\dist\full\FIFA98.exe` and `work\dist\patch\FIFA98.exe`. The user tests with them.
- **Full build** (`dist\full\FIFA98.exe`, the whole game in one exe): after every committed change, run `mod\release-full.ps1` without asking. It puts the exe in:
  - the GitHub repo `patatties/full-games`, release `fifa98`. That repo stays **private forever**;
  - `OneDrive\Games\Games\FIFA98.exe`, next to the user's other games (found through `$env:OneDriveCommercial`,
    else the personal OneDrive).

  `mod\release.ps1`, the public patch release, runs it at the end too. The full build never goes anywhere public.
  Why: the user plays this exe and takes it to LAN parties, but EA's files must not be shared publicly.
- **Standalone:** change only files inside the game folder. No registry keys, no installed shims.
- **Legal questions are the user's call.** Don't raise them again.
- **Test yourself** with the scripts in `mod\test`.
  - Announce before starting test windows. Never test while the user plays.
  - Test windows are visible and windowed, at 10% volume. They never take focus, mouse or keyboard.

## Every change: goal, test and proof

Applies to every change to this game, big or small (full text: `C:\DEV\GamesDev\AGENTS.md` §8b). Write it down before you start (in the sub-agent brief and `work\notes\<topic>.md` or the commit/PR body) and carry it out afterwards:

1. **Goal** — what observable result must demonstrably get better for the user or player (behaviour and feel, not "improve X"), and which goal of this session and of the game does it serve? State the metric that improves, what existing behaviour must not change, and what is out of scope. Add nothing the user did not ask for that cannot show why the game gets better: a new option, button or screen usually makes the game worse.
2. **Test** — the concrete check(s) with expected result (measurement, log line, screenshot, test command, exe/repack test, self-update proof or a real click sequence on the build), plus the regression test for the core the change can touch (startup, main menu, host/join, saves, updater, existing tests). "Works" or "looks good" without an observation is not a test.
3. **Proof** — run the test on the real product (not just a unit test or mock), record the result (before/after, commands, logs, screenshot paths) and judge honestly whether the game or UI got worse. Test failed or it got busier, slower or needlessly complex: do not ship — revert or redesign, and say so.

**Done = written goal + executed test + delivered proof.** Without those three a change is not done, even if it compiles and the tests are green.

## Performance: high fps, no stutter, low latency

Core requirement for every game, on Windows and on the Mac (full rule, limits and method: `C:\DEV\GamesDev\AGENTS.md` 5.5).

- Frame budget = 1000 / refresh rate of the display. p99 frame time stays inside it; no frame over 50 ms once loading is done; at most 1 picture queued.
- Never slower than the original or the previous release. When a change touches rendering, input, sound, loading, hooks or the runtime, measure before and after on the same fixed route: 1% low, p95, p99 and the longest frame, not only average fps.
- The mod picks the right settings itself; the player sets nothing. Measure the cause first, then fix it.
- Record the result in this game's `work\notes\prestaties.md`.
