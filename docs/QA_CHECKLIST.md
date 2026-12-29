# RTS QA Checklist

Use this checklist for the manual pass that complements the headless smoke test.
Record failures in `DEVELOPMENT_LOG.md` with the exact build, command path, and
short reproduction steps.

## Startup

- Build `RTS` with the CLion-bundled CMake path.
- Launch `cmake-build-debug\RTS.exe` from the repository root.
- Confirm the game reaches the lobby without missing DLL, data, or asset errors.

## Core Match Flow

- Start a normal game from the lobby.
- Select one unit, box-select several units, and clear selection by clicking empty terrain.
- Press F1 and click the button above the minimap; confirm they take turns among the idle workers and the button goes away when all work.
- Press F2 and confirm it selects every army unit, but no workers.
- Select the town hall and right-click gold; confirm a flag with a dashed line appears, also on the minimap, and that the next worker mines right away.
- Right-click walkable terrain and confirm selected units move without obvious path stalls.
- Right-click an enemy and confirm attack orders continue until the target dies.
- Use attack-move, patrol, stop, and hold-position commands on combat units.
- Select workers and gather gold/mana; confirm carrying, drop-off, and HUD resource deltas.
- Send all four starting workers to one gold mine: three mine it, the fourth takes the mine next to it, and nobody stands idle. On a map with a single mine the rest wait at it and take turns.
- Stand three warriors side by side between a gold mine and the town hall, idle and then on hold: the workers walk through them without slowing down, and the warriors stay in place.
- Scout a computer player whose base has a single gold mine: all of its workers stay there and take turns, and none crosses the map.
- Place a valid building, try an invalid blocked placement, and confirm the feedback path is clear.
- Train units from a building, cancel at least one queued item, and confirm resource/food changes.
- Fight until at least one unit and one building die; confirm corpse/dead state does not keep blocking commands.
- Play until victory or defeat and confirm the result overlay/input lock appears.

## Visibility And Navigation

- Toggle the F3 debug overlay and confirm tick/hash text updates.
- Move player units into unexplored terrain and confirm fog of war reveals and re-hides correctly.
- Use camera pan/zoom and verify world input still maps to the clicked location.
- Use the minimap for camera movement and world orders, including during fogged areas.

- Let units fight out of view and confirm the alarm (sound, text, minimap ping), then press Space to go there.

## Save And Replay

- Press F5 during a live match, then F9, and confirm the match restores to the saved snapshot.
- After load, issue at least one move, gather, build, train, and attack command.
- Open the menu with Esc, save and load from it, and confirm the match stands still while it is open.
- Press Pause during a fight and confirm nothing moves (units, arrows, animations) while the camera does.
- Surrender from the menu, leave to the lobby and confirm a replay file is created under AppData.
- Open the replay browser, load the newest replay, and confirm live gameplay input is ignored.
- Let a replay reach the end and confirm it freezes on the final frame instead of becoming controllable.
- Watch the log for replay hash divergence messages.

## Regression Notes

- If a check fails, capture the latest commit hash, the map path, the command used, and the first visible bad behavior.
- Prefer one focused fix per failure so the next automated or manual pass can isolate regressions.
