# GTA co-op core

The shared core of the co-op ASI plugins for the original GTA III 1.0 (`gta3-coop-asi`) and Vice City 1.0 (`gtavc-coop-asi`): the
co-op files both plugins compile (`shared/`), the patch layer and DLL core (`src/`), the build, run and scenario tools (`tools/`) and
the unit tests (`tools/nettest.sh`, no game needed). It is a git submodule at `core/` of each game repo and builds from there: clone a
game repo with `git clone --recursive`. Details: `AGENTS.md`.

## Licence

MIT, see `LICENSE`. GTA III and Vice City are Rockstar Games' property; this project contains none of their code or files.
