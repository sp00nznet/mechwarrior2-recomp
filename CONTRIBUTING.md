# Contributing

Issues and pull requests are welcome. Two rules:

- **Nothing from the game.** No disc images, game files, unpacked or rebased
  executables, catalogs or lifted C (`game/`, `work/`, `src/recomp/gen/` are
  ignored for this reason). Check `git status` before you commit.
- **No commercial tools.** Everything here runs on pcrecomp and free tools; a
  change must not need IDA or anything like it.

Run the game only through the recompiled host (`build\mw2recomp.exe --run`),
never the original executables.
