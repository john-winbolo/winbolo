# Working in this repository

Before changing anything under `src/`, `brains/` or `tests/`, read
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md). It is short and it is the
rules: what code may reach the simulation and how, the exceptions, and
how each rule is checked.

Then read the one file that covers the job. The table "Where to read
next" in that document maps each kind of change to its file under
`docs/architecture/`:

| Job | File |
|---|---|
| A T1 accessor, a server event, a client→server command, a wire message | `docs/architecture/adding-a-feature.md` |
| UI text or a translation | `docs/architecture/localization.md` |
| A frontend, a `frontEnd*` callback, a platform driver, a menu or a dialog | `docs/architecture/frontends.md` |
| Sockets, addresses, discovery, reliable delivery | `docs/architecture/networking.md` |
| What terrain a client is sent or remembers | `docs/architecture/terrain.md` |
| WinBolo.net calls and link sets | `docs/architecture/winbolonet.md` |
| The sim, the scenario runtime and the hosts | `docs/architecture/scenario-internals.md` |
| A renderer file linked into the unit tests | `docs/architecture/testing.md` |
| An exception, a per-file grant, one directory's include rights | `docs/architecture/include-rules.md` |

Do not read every file. Read the rules and the one that fits.

## When a change seems to need an exception

It almost never does. Code outside `src/bolo/` that needs something from
the simulation gets a new function in `src/bolo/public/`, not an include
of an internal header and not a new grant in CMake.

## When a change adds to the docs

Follow "What belongs in these files" at the end of
`docs/ARCHITECTURE.md`. In short: write a rule, its reason and how it is
checked. Do not add lists of files or functions, counts, or a
description of how the new feature works; those go in comments beside
the code.

## Building and testing

[docs/BUILDING.md](docs/BUILDING.md) has the build. There is no CI: the
local `ctest` run is the only check. `ctest -R include_rules` runs the
include-rule checks on their own.
