# Dedicated server options

Every command-line option of the dedicated server, `WinBoloDS` (`WinBoloDS.exe`
on Windows). Running the server without its required options prints a
shorter form of this list to stderr, from `printArgs()` in
`src/server/servermain.c`. Where that text and the code that reads the
options differ, this document describes what the code does.

Option names are matched without regard to case: `-MapDir` is `-mapdir`. An
option is a single word that starts with one dash. An option that takes a
value reads the next word on the command line, so a value with spaces in it
must be quoted.

## Contents

- [Required options](#required-options)
- [Examples](#examples)
- [Map and game type](#map-and-game-type)
- [Game rules and server name](#game-rules-and-server-name)
- [Lobby and host](#lobby-and-host)
- [Visibility](#visibility)
- [Scenarios and mods](#scenarios-and-mods)
- [Map uploads](#map-uploads)
- [Script uploads](#script-uploads)
- [Network and ports](#network-and-ports)
- [Bots and brains](#bots-and-brains)
- [Bot Hosts](#bot-hosts)
- [Bot names](#bot-names)
- [Teams](#teams)
- [Brain debugging and profiling](#brain-debugging-and-profiling)
- [Map rotation and shutdown](#map-rotation-and-shutdown)
- [Pausing the game or the AI players](#pausing-the-game-or-the-ai-players)
- [Logging and recording](#logging-and-recording)
- [Testing and debug options](#testing-and-debug-options)

---

## Required options

A server needs three things: a map, a port and a game type.

| Option | Value | What it does |
|---|---|---|
| `-map <File>` | path to a `.map` file | The map to play. Instead of `-map` you can give `-inbuilt`, `-randommap` or `-mapdir` (see [Map and game type](#map-and-game-type)). |
| `-port <Port>` | UDP port number | The port the server listens on. `-port 0` lets the operating system choose a free port; the server prints the port it got. |
| `-gametype <T>` | `open`, `tournament` or `strict` | The game type. Any other word is an error and the server does not start. |

When one of the three is missing, or a value is wrong, the server prints
`Error in command line parameters`, then the option list, and exits.

Two options do not start a server and so need none of the three:
[`-validate`](#scenarios-and-mods) and [`-pack`](#scenarios-and-mods).

## Examples

A server on the built-in map:

```bash
./build/WinBoloDS -inbuilt -port 27500 -gametype open
```

A tournament server that picks a random map from a directory for each game,
with a name in the game finder, a password, and a recording of each game in
the existing directory `logs`:

```bash
./build/WinBoloDS -mapdir maps -port 27500 -gametype tournament \
    -name "Friday Night" -password secret -log logs
```

A server with eight bots split into two teams of four, with no Internet
tracker:

```bash
./build/WinBoloDS -inbuilt -port 27500 -gametype open \
    -bots 8 -teams 4,4 -notracker
```

## Map and game type

The first game's map comes from one source. When more than one is given, the
first of `-map`, `-inbuilt`, `-randommap`, `-mapdir` in that order wins.
`-mapdir` given beside `-map` still supplies the maps for the games after
the first.

| Option | Value | Default | What it does |
|---|---|---|---|
| `-map <File>` | path | none | Loads this map file. A scenario script beside the map is loaded with it (see [Scenarios and mods](#scenarios-and-mods)). |
| `-inbuilt` | none | off | Plays the built-in map, Everard Island, instead of a map file. |
| `-mapdir <Dir>` | directory | none | A directory of `.map` files. The server checks every file when it starts and leaves out the ones that are not valid maps. After each game the lobby moves to a map picked at random from the list. With `-map` the first game plays that map; without it the first map is picked at random from the directory. Needs the lobby: with `-nolobby` the server does not start, unless `-maprotate` is given. |
| `-randommap [type] [seed]` | see below | off | Generates a map instead of loading one. The map name shown in the server information is `rand_<seed>`. |
| `-randommapsize <N>` | `0`, or `24` to `215` | `0` | The side, in map squares, of the square of land a random map uses. `0` uses the whole map. Any other value, or no value, is an error. Only with `-randommap`; with any other map source the server does not start. |
| `-gametype <T>` | `open`, `tournament`, `strict` | none (required) | The game type. A scenario script that names its own game type replaces it for that game. |

The forms of `-randommap`:

- `-randommap` on its own picks one of the generators `tournament`,
  `natural`, `maze` and `fractal` when the server starts, and uses that
  generator for every game, with a new seed each game.
- `-randommap tournament`, `natural`, `maze` or `fractal` uses that
  generator.
- `-randommap maker` picks one of the Map Maker presets when the server
  starts and keeps it for every game, with a new seed each game.
- `-randommap <preset>` uses one Map Maker preset: `berserkir`,
  `sluggo-tournament`, `slugdeath`, `slugfest`, `sluggo-adventurous`,
  `sluggo-symmetric`, `stoogefest`, `black-lightning`, `bl-islands`,
  `deathhand`, `megawatt-tc`, `megawatt-islands`, `mosh-pit`, `palpatine`
  or `chew-toy`.
- `-randommap <seed>` makes the map a seed describes. The server prints the
  seed of every map it generates (`Generated random map with seed: ...`), so
  a map can be made again. A seed that is not valid stops the server.
- `-randommap <type> <seed>` gives a generator or preset and a seed.

A word after `-randommap` that is not a generator or preset name is read as
a seed. Tournament maps always get 16 bases, 16 pillboxes and 16 starts.

## Game rules and server name

| Option | Value | Default | What it does |
|---|---|---|---|
| `-mines <M>` | `yes` or `no` | `yes` | Whether hidden mines are allowed. Any other word stops the server. |
| `-ai <AiType>` | `no`, `yes`, `yesAdv`, `yesFull` | `no` | Whether computer tanks (bots and brains) are allowed: `yes` allows them, `yesAdv` gives them an advantage, `yesFull` gives them knowledge of the whole map. With `no`, players cannot add bots in the lobby, but `-bots` still adds its bots. Any other word stops the server. See also [Bots and brains](#bots-and-brains). |
| `-delay <D>` | seconds | `0` | Delay before the game starts. A negative number is read as `0`. |
| `-limit <L>` | minutes | no limit | Time limit of the game. `0` or a negative number means no time limit. |
| `-password <P>` | text | none | Password players must give to join. |
| `-name <N>` | text | from `WinBolo.json` | Short server name the game finder shows in place of the server's address. Up to 32 bytes of UTF-8 (32 plain letters, fewer accented ones). Without `-name`, the server reads `"Server Name"` in the `[HOSTING]` section of `WinBolo.json` in the working directory. `-name ""` sets no name and does not read the file. |
| `-desc <D>` | text | from `WinBolo.json` | Longer description the game finder shows beside the name. Up to 200 bytes of UTF-8, less when a long scenario name and many mods fill the reply packet; the server prints a note at startup when the description does not fit. Without `-desc`, the server reads `"Server Description"` in the same file. `-desc ""` sets none. |

Control characters are removed from the name and the description. On
Windows both are read from the Unicode command line, so letters outside the
system code page work.

## Lobby and host

By default the server opens a lobby: players join, the host chooses the
settings, and the game starts from the lobby. After each game the server
returns to the lobby.

| Option | Value | Default | What it does |
|---|---|---|---|
| `-nolobby` | none | off | No lobby: the game starts as soon as the server is up. Turns off the empty-server reset to the lobby. With `-pausewhenempty`, `-emptyresetmins` and `-noemptyreset` still say what happens after the last human player leaves (see `-pausewhenempty`). |
| `-autolock` | none | off | The lobby starts with "lock the game when it starts" turned on. A player who joined from the web client and leaves a locked game cannot rejoin it. |
| `-ranked` | none | off | The lobby starts flagged Ranked. Also turns on `-autolock`. A ranked game allows no scripts, so with `-mod`, `-mod-required` or `-mod-locked` the server prints a warning and the lobby is not ranked. A ranked game has no bots: `-bots` is ignored, with a warning. |
| `-openhost` | none | off | The lobby starts with Open Host on, so any connected player can change lobby settings. |
| `-noguests` | none | off | Stops players who are not signed in to WinBolo.net joining from the web client as guests; they may by default. The server only tells WinBolo.net; WinBolo.net refuses guest join codes for a server that does not allow guests, and a ranked game never takes guests. Needs WinBolo.net. It is not a lobby setting and cannot be changed while the server runs. |
| `-firstjoinhost` | none | off | On an empty server the next player to join becomes host. When the host leaves, the next player to join takes the place. |
| `-playerpauses <N>` | `0` to `3` | `2`, or `0` with `-ranked` | The number of times each human player may pause the game for everyone in one game. `0` means players cannot pause. On a lobby server it is the starting value of the lobby's Pauses per player setting: the host can change it, and an emptied lobby goes back to it. A number outside `0` to `3`, or no number, stops the server at startup with an error. |
| `-lock <list>` | comma-separated names | none | Lobby settings no one can change, the host included. The names are `gametype`, `ai`, `mines`, `timelimit` (or `limit`), `autolock`, `password`, `ranked`, `openhost`, `map`, `pillview`, `baseview`, `allyview`, `classicmode`, `alliesintrees`, `overviewwindow`, `lineofsight`, `smartpings`, `mods`, `positionalsound`, `mappillheat`. An unknown name prints a warning and is skipped. Locking `pillview`, `baseview`, `allyview`, `alliesintrees`, `overviewwindow`, `lineofsight` or `positionalsound` also locks `classicmode`, because classic mode writes those values. Example: `-lock gametype,ranked,map`. |
| `-maxplayers <N>` | `1` to `16` | `16` | Most players on the server at once. `0`, a negative number or a number above 16 means 16. |
| `-maxspectators <N>` | `0` to `255` | `16` | Most spectator connections. `0` turns spectating off. A negative number means 16; a number above 255 means 255. |
| `-specdelay <S>` | seconds, `0` to `65535` | `90` | How far behind the game spectators see it. `0` shows it live. A negative number means 90. |

## Visibility

What players see of pillboxes, bases and allied tanks. All of these are
lobby settings; the options set the value the lobby starts with.

| Option | Value | Default | What it does |
|---|---|---|---|
| `-pillview <M>` | `always`, `key`, `decay`, `off` | `key` | When a player sees pillboxes. |
| `-baseview <M>` | `always`, `key`, `decay`, `off` | `off` | The same for bases. |
| `-allyview <M>` | `always`, `key`, `decay`, `off` | `off` | The same for allied tanks. |
| `-pillviewdecay <S>` | seconds, `5` to `600` | `30` | How long a pillbox stays visible under `decay`. |
| `-baseviewdecay <S>` | seconds, `5` to `600` | `30` | The same for bases. |
| `-allyviewdecay <S>` | seconds, `5` to `600` | `30` | The same for allied tanks. |
| `-alliesintrees` | none | off | Allied tanks standing in trees are sent to their allies instead of being held back. Fog of war still applies. |
| `-overviewwindow <M>` | `expanded`, `classic`, `none` | `classic` | Which block of squares the map overview keeps up to date. |
| `-lineofsight` | none | off | Buildings and stands of trees block sight inside the overview's live block. |
| `-positionalsound` | none | off | Sounds tell each player which side they came from and roughly how far away they are. Off means every sound is centred. |
| `-smartpingsoff` | none | off | The server refuses smart pings. Not changed by `-classicmode`. |
| `-mappillheat` | none | off | Every game starts each pillbox at the fire rate its map gives it. Off means every pillbox starts at the normal rate, whatever the map says. A host can still change it in the lobby for one map, and a map change puts it back to this. `-lock mappillheat` stops a host changing it. |
| `-classicmode` | none | off | Classic Bolo view: `-pillview key`, `-baseview off`, `-allyview off`, allies in trees off, overview window `classic`, line of sight off and positional sound off, in place of whatever those options say. The lobby cannot change them while classic mode is on. |

An unknown mode word prints a warning and uses that option's default. A
decay value outside 5 to 600 prints a warning and is moved to the nearest
end of the range.

## Scenarios and mods

The scenario API document describes scenarios, mods and the script list in
detail: [SCENARIO_API.md](SCENARIO_API.md). The options are:

| Option | Value | Default | What it does |
|---|---|---|---|
| `-moddir <Dir>` | directory | `data/scenarios` | Directory of `.scenario` packages and loose `.lua` scripts this server offers, read on top of the mods that ship with the build. A directory that does not exist means the server offers none of its own, which is not an error. `-scenariodir` is the old name and still works; `-moddir` wins when both are given. See [Mods](SCENARIO_API.md#mods). |
| `-mod <Names>` | comma-separated names | none | Mods or scenarios from `-moddir` or the shipped mods to put on every game's script list. A name is the file name, with or without `.scenario.lua`. The host may take one off for a game; the next lobby has it again. May be given more than once. A `-mod` scenario gives way to a map's own scenario. |
| `-mod-required <Names>` | comma-separated names | none | The same, but the host cannot take these off. Also locks the Mods/Scenario checkbox on. A required scenario replaces a map's own scenario. A name given to both `-mod` and `-mod-required` is required. |
| `-mod-locked <Names>` | comma-separated names | none | The script list is exactly these and no one can change it: the same as `-lock mods` plus a fixed list. Cannot be given with `-mod` or `-mod-required`; the server does not start. |
| `-setting [<File>:]<id>=<value>` | see text | none | Chooses a value for one of a scenario script's own settings, as the lobby host would. See below. May be given more than once. |
| `-noscenarios` | none | off | Loads no scenario script beside any map; every map plays plainly. A map that has a script prints which one was not loaded. `-mod`, `-mod-required` and `-mod-locked` are ignored, with a warning. |
| `-allow-unsafe-scripts` | none | off | Scenario scripts run with the full Lua standard library, no memory limit, no time limits, and precompiled chunks accepted. This also applies to scripts in uploaded maps and to `-validate`. `-scriptuploads off` still refuses uploads. Only for content you trust. |
| `-validate <File>` | map or `.lua` file | none | Checks the scenario script beside a map, or a `.lua` script named directly, and exits without starting a server. Prints each problem and each warning; exits 0 when the script is playable, 1 when not. |
| `-pack <File>` | map file | none | Writes the scenario script beside a map into the map file and exits without starting a server. Exits 0 when the map was packed, 1 when not. See [Packaging](SCENARIO_API.md#packaging). |

All three mod options together take at most 10 scripts and one scenario. A
mod from any of them keeps the server out of ranked games.

`-setting` takes `<File>:<id>=<value>`, or `<id>=<value>` for the map's own
script. `<File>` is the script's name as `-mod` takes it. `<value>` is a
number, `true` or `false` for a true/false setting, or one of the words of a
choice setting (quote words with spaces). On a `-mod` mod the value is the
default of every new lobby and the host may change it. On a `-mod-required`
or `-mod-locked` mod the value is locked. Settings not given stay the
host's. See [Settings](SCENARIO_API.md#settings). Example:

```bash
./build/WinBoloDS -inbuilt -port 27500 -gametype open \
    -mod-required MacBoloRules -setting MacBoloRules:pushback=false
```

## Map uploads

Maps that players send from the lobby. See [Uploads](SCENARIO_API.md#uploads).

| Option | Value | Default | What it does |
|---|---|---|---|
| `-uploadpolicy <P>` | `off`, `allow`, `persist` | `allow` | `off` refuses uploads. `allow` plays an uploaded map from memory and drops it at the next map change. `persist` also saves it to disk. An unknown word prints a warning and uses `allow`. |
| `-uploaddir <Dir>` | directory | `<map root>/Uploads` | Where `persist` saves maps. |
| `-uploadmaxfiles <N>` | `1` to `255` | `64` | Most saved map files under `persist`. A value outside the range is moved to the nearest end, with a warning. |
| `-uploadmaxstorage <MB>` | `1` to `4095` | `8` | Most disk space, in megabytes, for saved maps under `persist`. A value outside the range is moved to the nearest end, with a warning. |

## Script uploads

Scripts that players send from the lobby. Scripts run on the server's
computer, so turn this on only for players you trust.

| Option | Value | Default | What it does |
|---|---|---|---|
| `-scriptuploads <P>` | `off`, `allow`, `persist` | `off` | `off` refuses script uploads and does not run a script carried in a map a player uploaded (the map plays plainly, and each script turned down is named). `allow` keeps uploaded scripts until the server stops. `persist` keeps them on disk. An unknown word prints a warning and uses `off`. |
| `-scriptuploaddir <Dir>` | directory | `<map root>/Uploads/Scripts` | Where `persist` saves scripts. |
| `-scriptuploadmaxfiles <N>` | `1` to `255` | `32` | Most saved script files under `persist`. |
| `-scriptuploadmaxstorage <MB>` | `1` to `4095` | `64` | Most disk space, in megabytes, for saved scripts under `persist`. |
| `-noscriptsharing` | none | off | Refuses players' requests for a copy of this server's mods and scenarios. |

## Network and ports

| Option | Value | Default | What it does |
|---|---|---|---|
| `-port <Port>` | UDP port | none (required) | See [Required options](#required-options). |
| `-addr <Address>` | IPv4 or IPv6 address | none | Address the server binds to and reports, for a computer with more than one address. The server does not start when the address cannot be used, for example an IPv6 address on a computer with no IPv6. |
| `-tracker [<host>[:<port>]]` | host name, optional port | `tracker.winbolo.com:50000` | The Internet tracker the server reports to. The tracker is used by default; `-tracker` on its own changes nothing. `-tracker <host>` uses port 50000. |
| `-notracker` | none | off | Reports to no tracker. Wins over `-tracker`. |
| `-upnp` | none | off | Asks the router for a port mapping with UPnP or NAT-PMP. |
| `-no-natpunch` | none | off | Turns off the keepalive the server sends to the tracker so that players behind NAT can reach it. The keepalive is only sent when the tracker is used. |
| `-wbnhost <Host>` | host name or URL | from `WinBolo.json` | The WinBolo.net host. A bare host name uses https (`-wbnhost wbn.winbolo.net`); give the scheme to use another (`-wbnhost http://wbn.winbolo.net`). |
| `-nowinbolonet` | none | off | Takes no part in WinBolo.net game tracking. |
| `-mdns` | none | off | Advertises the game on the local network with mDNS (`_winbolo._udp.local`). |
| `-voice <M>` | `on`, `off`, `proximity` | `on` | Voice chat forwarding. `off` drops the voice data a client sends instead of passing it on. `proximity` is not implemented and works the same as `on`. An unknown word prints a warning and uses `on`. |
| `-no-voice` | none | off | The same as `-voice off`. Wins when both are given. `--no-voice` also works. |

## Bots and brains

Bots are computer tanks run by a Lua brain on the server. A bot needs a
brain. `-bots` adds its bots whatever `-ai` says, but the lobby only lets
players add bots when `-ai` is not `no`. `-bots` does not change `-ai`.

| Option | Value | Default | What it does |
|---|---|---|---|
| `-bots <N>` | `0` to `16` | `0` | Number of bots the server adds when it starts. They run the `-brain` brain, or the default brain (see below). A number above 16 means 16. `-botcapacity` and `-maxbots` do not limit it. A bot with no team from `-allybots` or `-teams` gets its team from the lobby's join rule when it is created, the same as a bot added in the lobby. On a ranked server (`-ranked`) the server prints `Warning: -bots <N> ignored: a ranked game has no bots` and adds none. |
| `-botcapacity <N>` | `0` to `16` | from the CPU test | The most bots the server runs in its own process (its bot slots). With `0` the server takes a bot only when no Bot Host can run it: while none is connected or has room, or when a Bot Host leaves; `-nolocalbots` (see [Bot Hosts](#bot-hosts)) is the option for never. Skips the CPU speed test. Without it the server runs the 2 s test the first time its lobby opens (once for each version; the result is stored, and `WINBOLO_CPU_SPEED_FILE` names the file) and asks the bot brain. Players see a warning when Add Bot goes past it, but it does not stop them; only while the CPU speed test runs does the server refuse Add Bot. `-bots` and scenario bots are not capped. It locks the lobby's Server max bots at N. When the server's Bot Host child runs (see [Bot Hosts](#bot-hosts)), the child takes these slots, and the server's own process keeps only the slots the child does not take. With Bot Hosts, bots past the server's slots go to a host with room (see [Bot Hosts](#bot-hosts)). |
| `-maxbots <N>` | `1` to `16` | none | Another name for `-botcapacity <N>`: the same setting. `0`, a negative number or a number above 16 means no limit: it sets nothing, the server prints a note, and the CPU speed test decides as without the option. Use `-botcapacity 0` to leave the bots to the Bot Hosts while they have room. It is not a limit on the bots in the game. When both are given, `-botcapacity` wins, and a note says so. |
| `-botcapacity-max <N>` | `0` to `16` | `-botcapacity` when given, else logical CPUs - 1 | With dynamic slots (`-bothost-dynamic-slots 1`), the server's ceiling for its own bots. |
| `-cputest` | none | off | Runs the 2 s CPU speed test (a fixed workload on one thread, then on every logical core), prints one line to read and one line of JSON, and exits without starting a server. Exits 0 when every check value matched, 1 when not. |
| `-brain <path>` | path to a brain's `init.lua` | see below | The brain every bot runs. |
| `-mode <key>` | a mode key from the brain's `modes.txt` | see below | Mode for the `-bots` bots. Passed to the brain as a `mode=<key>` token. A key the brain does not declare, or no value, prints a warning and uses the default. |
| `-difficulty <key>` | a level key of the mode, or `easy`, `medium`, `hard` | the mode's own default | Difficulty for the `-bots` bots. Passed to the brain as a `difficulty=<key>` token. A word that is not a level of the mode prints a warning and uses the default. |
| `-bot-init <spec>` | `range=path[arg],...` | none | A different brain for some player ids. `range` is `a-b` or `n`; the optional `[arg]` becomes that bot's `BRAIN_INIT` Lua table, as `;`-separated `key=value` pairs, where a bare word means the value `1`. Ids not listed use `-brain`. A spec that cannot be read prints a warning and every bot uses `-brain`. Example: `-bot-init 0-3=brains/A/init.lua,4=brains/B/init.lua[llm]`. |
| `-threads <N>` | number | number of logical cores | Number of bot-think runners, the main thread included. `1` turns the worker pool off. |
| `-allow-unsafe-brains` | none | off | Opens the full Lua standard library for brains. By default brains run in a sandbox: no shell, no processes, no native code, and file access only inside the brain's directory. Only for brains you trust. `--allow-unsafe-brains` also works. |

Without `-brain`, the server uses the first of these files that exists,
relative to the working directory: `Brains/GoalHunter/init.lua`,
`brains/GoalHunter/init.lua`, `data/Brains/GoalHunter/init.lua`, and prints
`Auto-discovered brain: <path>`. It looks for them when `-ai` is not `no` or
`-bots` is above 0. With `-ai no` (the default), no `-brain` and no `-bots`,
the server has no brain. When `-bots` asks for bots and none of the files
exists, the server prints
`Warning: -bots specified but no -brain path given, and no default brain (Brains/GoalHunter/init.lua) was found; no bots added. Use -brain <path> to name one`
and adds no bots.

Without `-mode`, the bots use the brain's starting mode for the game type:
in an open game that is the mode the brain's `modes.txt` names as
`open_default`, otherwise the first mode in that file. The game type is the one the game is actually played under,
so a scenario that names its own game type decides it.

`-mode`, `-difficulty`, `-bot-init`, `-allow-unsafe-brains`, the options
under [Teams](#teams) and the options under
[Brain debugging and profiling](#brain-debugging-and-profiling) only take
effect when the server has a brain, given with `-brain` or found as above.

## Bot Hosts

A Bot Host runs some of the server's bots on another computer: a
`WinBoloBotHost` program, or the Bot Host built into each player's client.
The server places each bot on itself or on a host with room, and moves bots
when a place is slow. A player's client offers the bots its computer can
run, and gives them back when the player leaves; a player turns it off with
Max bots 0.

[BOT_HOSTS.md](BOT_HOSTS.md) lists the options of `WinBoloBotHost`, the
Bot Host options of `WinBoloHeadless`, the client's `[BOT HOST]` keys, the
sandbox on each system and the environment variables.

| Option | Value | Default | What it does |
|---|---|---|---|
| `-bothostkey <key>` | up to 64 characters | none | Lets `WinBoloBotHost` programs that give this key run this server's bots. |
| `-bothosts <ip[:port],...>` | a list, `@file` or a file name | none | The `WinBoloBotHost` programs this server may use. A file has one entry per line, with `#` comments. The port is the host's `--listen` port. The server asks them for free slots at start, after each game and when a player joins an empty lobby. With `-bothostkey` too, a listed host must also give the key; without it the list alone is the proof. IPv4 only. |
| `-botpool <host[:port]>` | a name or IPv4 address | none | Joins the bot pool of the tracker at this address (default port `50000`). Needs `-botpoolkey`. See [Bot pool](#bot-pool). |
| `-botpoolkey <key\|@file>` | 16 to 64 characters with no space, or a file that holds the key | none | The pool's key. Without `-botpool` the pool is at the `-tracker` address. |
| `-botpoolkeyid <n>` | `1` to `255` | `1` | Which of the tracker's pool keys `-botpoolkey` is. |
| `-botpoolregion <text>` | up to 8 characters | none | Where this server is, for the tracker's pool page. It decides nothing. |
| `-noplayerbothosts` | none | off | Does not let players' clients run this server's bots. |
| `-nolocalbots` | none | off | Never runs a bot on this computer: no bot brain in the server's process and no Bot Host child. Bots run only on Bot Hosts on other computers (`-botpool`, `-bothosts`, players' Bot Hosts); a Bot Host found on this computer gets 0 slots, a listed host too. It is `-botcapacity 0` (no CPU speed test, Server max bots locked at 0, dynamic slots never raise the server's limit; `-botcapacity-max` above 0 is set to 0 with a note), and `-botcapacity` or `-maxbots` above 0 with it stops the server at start with an error. A lobby Add Bot when no Bot Host would take the bot is refused ("no Bot Host has room for another bot, and this server runs no bots itself"); the room is counted as the placement places (the host may run the lobby's brain, does not sit out the game, and has a slot as the lobby fills them). `-bots` and scenario bots are not refused: they wait, and in a running game are dropped after `-nolocalbots-wait` seconds if no Bot Host has taken them; with `-nolobby` that is each `-bots` bot no Bot Host takes in the first `-nolocalbots-wait` seconds of the game. A bot with no Bot Host (`-bots` and scenario bots at the start, a bot whose Bot Host leaves, times out, refuses it or gives it back for any other reason) waits with no brain, its tank braking, until a Bot Host with room takes it: with no limit in the lobby, and in a running game for `-nolocalbots-wait` seconds, after which it is dropped from the game with the console line `[bothost] bot N "name" dropped: no Bot Host took it within S s and -nolocalbots is set (<reason>)` and a newswire line for the players. The server prints one line at start when it is on, and a warning when no Bot Host can join (`-noplayerbothosts` and no `-bothostkey`, `-bothosts` or `-botpool`). See [The server's own bot slots](BOT_HOSTS.md#the-servers-own-bot-slots). |
| `-nolocalbots-wait <secs>` | `0` to `3600` | `30` | With `-nolocalbots`, how long a bot with no Bot Host waits in a running game before the server drops it. The time starts when the bot begins to wait, or at the game start for a bot waiting then; a pause of the game or of the AI players does not count, and in the lobby a bot waits with no limit. `0` drops a waiting bot at once in a running game. Any other value stops the server at start with an error. Without `-nolocalbots` it does nothing, and a note says so. |
| `-bothost-slots <name>=<n>` | `0` to `16` | none | Gives Bot Host `<name>` (its listed name, or the player's name for a player's own host) at most n bots. It can only lower the slots the host offers, and it locks that host's lobby slot box. Give each host once; several flags are allowed. The game bot limit (lobby Add Bot) is the server's bot slots plus each Bot Host's; a host on the same computer as the server or as another counted host counts 0. |
| `-bothost-code <official\|custom>` | `official`, `custom` | `official` | `official`: no brain file goes to a Bot Host, and each host runs the brains of its own install. For a bot of the server's default brain that may be a different version, or the host's default brain when that brain is not installed there; the lobby shows it. A bot given another brain runs on a host only when the host's install holds that brain, file for file. `custom`: hosts download this server's brain files (a player's built-in host built to run only official brains still takes none). |
| `-bothost-enforce-server-limit <0\|1>` | `0`, `1` | `1` | `1`: no bot is placed on the server past its own slots, and a bot past them moves to a good Bot Host with a slot. `0`: the placement puts bots on the server past its slots. The rule, the players' warning and the server's own Bot Host child are in [The server's own bot slots](BOT_HOSTS.md#the-servers-own-bot-slots). |
| `-bothost-stale-keys-ms <ms>` | number | `500` | A Bot Host bot that gets no input for this long lets go of its keys (its tank stops turning and driving) until input comes again. `0` turns it off. |
| `-bothost-nomove` | none | off | No bot moves between the server and the Bot Hosts while a game runs: each bot is placed once and stays there. A fall-back to the server still happens. For brain-debug games. |
| `-bothost-spread-even` | none | off | The old even spread: bots also move between hosts that run them well, to even out their counts and lag. Without it a bot stays where it runs well, and only the rest go to Bot Hosts. |
| `-bothost-small-slots <n>` | number | `2` | A Bot Host with n slots or fewer fills a little later. |
| `-bothost-small-bias <f>` | `0` to `1` | `0.25` | How many slots fewer such a host counts. |
| `-bothost-lag-ref-ms <ms>` | number | `100` | Lag counted in bot placement: a host scores 1 + lag / ms times more. `0`: lag is not counted. |
| `-bothost-lag-max-ms <ms>` | number | `300` | A host with more lag gets no new bots while one with less has room. `0`: no ceiling. |
| `-bothost-overrun-pct <f>` | percent | `0.5` | The target rate: a host whose bots overrun more than f% of their thinks in the window gives one bot to a better host, and its limit drops to its bots - 1 for the game. `0` turns the check off. |
| `-bothost-overrun-emergency-pct <f>` | percent | `5` | At f% or more, a bot may move to any host below the target rate or at half the source rate, with no stay time. `0`: no emergency rule. |
| `-bothost-overrun-gain <f>` | number | `0.5` | A bot with m moves needs a target at most f^(m+1) times the source rate. |
| `-bothost-overrun-stay-secs <s>` | seconds | `30` | After its first move a bot stays s seconds before the next. |
| `-bothost-overrun-stay-factor <f>` | number | `2` | Each further move multiplies that stay time by f. |
| `-bothost-overrun-window-secs <s>` | seconds | `30` | The rate is the overruns over the thinks of the last s seconds. |
| `-bothost-overrun-step-secs <s>` | seconds | `30` | At most one move or raise per host in this time. A host over the target rate waits s / (rate / target) between moves. |
| `-bothost-overrun-step-min-secs <s>` | seconds | `5` | The shortest wait between two moves off one host. A value at or above the step time gives the fixed step time. |
| `-bothost-free-batch <0\|1>` | `0`, `1` | `1` | `1`: a host whose free CPU is short by n bots gives up to n bots in one step. `0`: one bot a step. |
| `-bothost-free-sample-secs <s>` | seconds | `5` | How often the free CPU of each host computer is read. |
| `-bothost-free-history-secs <s>` | seconds | `300` | How much free CPU history is kept for a raise. |
| `-bothost-dynamic-slots <0\|1>` | `0`, `1` | `1` | `1`: each place (the server, each Bot Host) has a live bot limit between its start and its ceiling. It goes up while the place has free CPU, low lag and no overruns, and down by the overrun rules. `0`: fixed slots. Off in a determinism run (`-seed` with `-brain-lua-seed` and `-brain-no-budget-kill`). |
| `-bothost-dynamic-above-limit <0\|1>` | `0`, `1` | `0` | `0`: a live limit stops at the chosen limit (the lobby's Server max bots or Max bots, or the brain's answer); only bots with no room under any limit go past one, to the place with the most CPU room. `1`: a limit may go up to the old ceiling (`-botcapacity-max`, a Bot Host program's `--slots-max`). |
| `-bothost-client-start <N>` | `0` to `16` | `2` | The bots a player's computer starts a game with. `0`: its Max bots. |
| `-bothost-raise-reserve-pct <p>` | percent | `25` | The server and each Bot Host program try to keep p% CPU free: no raise and no new bot that would take the free CPU under it; under it, one bot each step time goes to a place with room. A Bot Host's `--cpu-reserve` is used for that host. With no room the bots stay and may push the CPU past it. |
| `-bothost-client-reserve-pct <p>` | percent | `25` | The same for a player's computer. A player who picked a Keep CPU free value in the lobby uses that value instead. |
| `-bothost-reserve-recent-secs <s>` | seconds | `10` | A place is under its reserve only when the free CPU average of its full window and of its last s seconds are both under it, so a short dip that has ended moves no bot. `0`: only the full window. |
| `-bothost-raise-lag-max-ms <ms>` | number | `200` | No raise for a host with more lag. `0`: no lag check. |
| `-bothost-raise-step <N>` | number | `2` | The most bots one raise adds. |
| `-bothost-raise-after-cut-secs <s>` | seconds | `120` | No raise within s seconds of a step down. |
| `-bothost-carry-limit <0\|1>` | `0`, `1` | `1` | `1`: a place's limit carries into the next game. `0`: each game starts at the start. |
| `-bothost-keel` | none | off | The KEEL values of all the dynamic slot options above (fixed slots, no reserve). An option given as well still counts. |
| `-record-bothost-data` | none | off | Writes the bot placement probes, free CPU readings and decisions into the round log (`.wbv`). |
| `-bots-in-process` | none | off | Runs this server's bots in its own process, as before the Bot Host child existed. Without it they run in a sandboxed child `WinBoloBotHost` (see below). |
| `-bothost-child-wait-ms <ms>` | number | `15` | Each tick the server waits at most this long for the moves of its child's bots. A move that comes later is handled by the late-input rule. `0`: no wait. At most `18`, below the 20 ms tick: a number above it counts as `18`, and a number below 0 counts as `0`. |
| `-bothost-child-cache <dir>` | folder | `bothost_ds_cache` in the WinBolo per-user folder | The child's cache folder. The server makes the folder when it is missing. The child's log is not in this folder: it is `bothost-ds-child.log` in the WinBolo per-user folder, unless `WINBOLO_BOTHOST_CHILD_LOG` is set. |

### Bot pool

With `-botpool` and `-botpoolkey` the server registers with a tracker's
bot pool. The `WinBoloBotHost` programs of the pool learn this server's
address from the tracker and offer it their slots; the server needs no
`-bothosts` list and no `-bothostkey`.

```bash
./WinBoloDS -port 27500 -botpool tracker.example.org -botpoolkey @pool.key -botpoolregion eu
```

- `-botpoolkey` with no `-botpool` uses the `-tracker` address and port.
  `-notracker` stops only the game list reports: with `-botpool` the server
  still joins the pool. `-botpoolkey` with `-notracker` and no `-botpool`
  is an error, as there is no address.
- A wrong value (a key that is too short, a region that is too long,
  `-botpool` with no key) stops the server at start with a message.
- The server registers from its game port, so the tracker lists the
  address and port that players use. It tells the tracker every 15 seconds
  whether it wants hosts, and leaves the pool when it shuts down.

Only `WinBoloDS` has these options. [BOT_HOSTS.md](BOT_HOSTS.md#bot-pool)
says how to make the key, how a host proves it, how many hosts a server
takes, and what happens while the tracker is down.

### The server's Bot Host child

By default the dedicated server runs its bots in a child `WinBoloBotHost`
that it starts itself, next to `WinBoloDS`. The child runs in the same
operating system sandbox, Lua sandbox and limits as a player's child; see
[BOT_HOSTS.md](BOT_HOSTS.md). The child joins the server from
the same computer with a secret the server made. The server counts it as its
own process: its lag is 0, and the server's bot slots go to it. Each tick
the server waits up to `-bothost-child-wait-ms` for the moves of the child's
bots, and the child's bots think once for each snapshot.

These options keep the bots in the server's own process, and the server
prints one line that says why:

- `-bots-in-process`;
- `-brain-debug` (the recording is made in the server's process);
- `-allow-unsafe-brains` or `-brain-profile-log` (the child runs brains only
  in the Lua sandbox);
- `-seed`, `-brain-lua-seed` and `-brain-no-budget-kill`, all three
  together: a game with the child does not repeat, because the bots move to
  the child at a tick that changes from run to run.

When the child cannot start (no `WinBoloBotHost` beside the server, no
Landlock on Linux, a failed start, a child that does not match the server,
the server refused it, or it did not join within 30 s), the server runs its
bots in its own process for the rest of its run, and prints why. When the
child ends by itself, the server starts it again after 2 s, and its bots
wait with no brain; after 3 such restarts in one game, or 60 s of waiting
in a running game, those bots leave the game, and the child and those bots
come back at the next game. See
[BOT_HOSTS.md](BOT_HOSTS.md#when-the-servers-own-child-ends).

Every Bot Host must be built from the same version as the server: the Bot
Host packets and control messages change between versions.

## Bot names

Bots get their names from the themed pools in `data/bot_names.json`. To use
only some of them, give `-botnames` one or more pool labels, comma separated
(case and spaces around each label do not matter). Bots that the server
starts with `-bots`, and bots that players add in the lobby, then get names
only from those pools. One exception: a player can still pick the "Numbered
Bots" pool for a team by hand.

```bash
./build/WinBoloDS -inbuilt -port 27500 -gametype open -bots 4 -botnames "Classic AI"
./build/WinBoloDS -inbuilt -port 27500 -gametype open -bots 8 -teams 2 -botnames "Famous Painters, Planes"
```

| Option | Value | Default | What it does |
|---|---|---|---|
| `-botnames <path\|labels>` | a JSON file, pool labels, or `list` | every pool in `data/bot_names.json` | Which name pools bots draw from. |

- `-botnames list` (or `-botnames ?`) prints the labels and uses every pool.
- A value that is an existing file, or that looks like a path (it has `/` or
  `\` in it, or ends in `.json`), is loaded as your own pool file in the same
  format instead. A file that cannot be loaded prints a warning and the
  server uses its built-in names.
- A label that matches no pool prints a warning that lists the pools. When
  no label matches, every pool is used.
- `-botnames` followed by another option, with no value, prints a warning
  and uses every pool.

Bots the server starts with `-bots` never get the numbered names
("Bot-01"). Each team of bots gets a themed pool of its own while there are
pools no other team holds. With more teams than pools, teams share a pool.
A pool that runs out of names gives "<label> 1", "<label> 2" and so on. The
pool a team gets is stored on the team, so the lobby's "Bot naming" label
and its Add Bot button use the same pool. Bots on no team share one pool
picked at random. Picking the names does not use the game's random
numbers, so it does not change a game started with `-seed`.

## Teams

These place the `-bots` bots on teams when the server starts. Bots on the
same team start allied.

| Option | Value | Default | What it does |
|---|---|---|---|
| `-allybots [N]` | team number | `1` | Puts every `-bots` bot on team N, so they start allied. A player joins them by picking the same team in the lobby, or fights them from a different one. A number outside 1 to 15 prints `Warning: -allybots team must be 1-15 (got '<N>'); putting the bots on team 1` and uses team 1. |
| `-teams <spec>` | `N` or `a,b,c` | none | Splits the `-bots` bots into teams. `N` deals them out in turn to N teams (bot 1 to team 1, bot 2 to team 2, and so on). `a,b,c` makes teams of those sizes in order: the first `a` bots on team 1, the next `b` on team 2, and so on; bots past the total are on no team. Replaces `-allybots`, with a warning. A size below 1 prints a warning and `-teams` is ignored. `-teams 1` puts no bot on a team. A bot that would go on team 16 goes on team 1, with a warning (see below). |

Team numbers run from 1 to 15. A team number of 16 or more, from
`-allybots 16` or the 16th team of `-teams`, becomes team 1, and the server
prints a warning saying so. For `-teams` the warning is printed only when a
bot really reaches team 16: `-teams 16` with 16 bots prints
`Warning: -teams 16: teams run 1-15; the bot that would be on team 16 goes on team 1`,
and a 16th block of `-teams a,b,c` that gets bots prints
`Warning: -teams <spec>: teams run 1-15; the bots in block 16 go on team 1`.

## Brain debugging and profiling

For working on brains. These write files into `debug_sessions/` in the
working directory, which needs file writes outside the brain's directory, so
each turns on `-allow-unsafe-brains` and prints a note saying so. Each also
works with two dashes (`--brain-debug`).

| Option | Value | Default | What it does |
|---|---|---|---|
| `-brain-debug` | none | off | Turns on `BRAIN_DEBUG_MODE` for every bot. Each bot writes `print2_bot<N>.log` (search for `MSG_TX` and `SYNC_P6` to check what bots send each other), and a `brainrec.btr` recording is written that BrainTest can load. Every game gets its own `debug_sessions/<time>_<N>/` directory for each block of its recording (N is the block number). A finished block (the next block opened, or the server shut down) holds its logs compressed: `print2_bot<N>.log.zst` in place of each `print2_bot<N>.log`, and a `.jsonl.gz` file in place of each `.jsonl` trace. Use a base `-brain` path, not `opt/`: the `print2` calls are removed from the `opt/` brain, so a path with an `opt/` part is changed to the base path. `-braindebug` is the old name. |
| `-bd-noviz` | none | off | With `-brain-debug`: does not record visualiser overlays. |
| `-bd-nopool` | none | off | With `-brain-debug`: does not capture the pool breakdown. |
| `-bd-pool-rr` | none | off | With `-brain-debug`: captures the pool breakdown for one bot per tick in turn, instead of every bot every tick. The recording is about 1/(number of bots) the size. |
| `-bd-noprint2` | none | off | With `-brain-debug`: no `print2_bot<N>.log` lines. |
| `-bd-nojsonl` | none | off | With `-brain-debug`: no `brain_p<N>.jsonl` or `player<N>.jsonl` traces. |
| `-brain-profile-log` | none | off | Profiles the `opt/` brain that ships: writes `optimize.log` and `performance.ticks.log` beside a `brainrec.btr` in `debug_sessions/<time>_<N>/`. Debug mode stays off, and no `print2` logs or pool breakdown are written. When the `-brain` path has no `opt/` part, the server uses the `opt/` copy beside it if there is one. Wins over `-brain-debug` when both are given. `-profile-log` is the old name. |

With `-brain-debug`, a `braindebug_perf.log` (time spent in each phase every
250 ticks, and the tick rate achieved) is always written to the session
directory.

## Map rotation and shutdown

| Option | Value | Default | What it does |
|---|---|---|---|
| `-autoclose` | none | off | The server quits when all human players have left the game. Bots and spectators do not count: a server with bots quits when its last human player leaves, and a server that only ever had bots never quits for being empty. With `-pausewhenempty` the server quits when the `-emptyresetmins` time is up instead, also with `-noemptyreset`, and a human player who joins in that time keeps it open. With `-maprotate` the server does not quit; it starts a new game instead. |
| `-quitonwin` | none | off | The server quits when a player or alliance wins. |
| `-maprotate` | none | off | No-lobby map rotation: when a player or alliance wins, or the last human player leaves, every player is disconnected, the next `-mapdir` map is loaded and a new game starts. Bots and spectators do not count as players here: a server that only ever had bots never rotates for being empty. With `-pausewhenempty` the rotation for an empty server waits for the `-emptyresetmins` time, and with `-noemptyreset` too there is no rotation for an empty server: the game is paused where it stands. The server never quits by itself; stop it with Ctrl-C or the `quit` command. Turns on `-nolobby`, and needs `-mapdir`: without it the server does not start. |
| `-noemptyreset` | none | off | Turns off the reset of an empty server to the lobby. With `-pausewhenempty` on a no-lobby server: no new game starts when the empty time is up; the game is paused where it stands. `-autoclose` still quits the server then. |
| `-emptyresetmins <N>` | minutes | `5` | How long the server must be empty before it resets to the lobby. `0` or a negative number keeps the default. With `-pausewhenempty` on a no-lobby server: how long the game runs on after the last human player leaves, before a new game starts or `-autoclose` quits the server. |
| `-pausewhenempty` | none | off | No-lobby servers only. The game starts paused and starts when the first human player joins. Empty here means no human player: bots and spectators do not count, unlike the lobby empty reset, where bots count as players. Without it, a no-lobby game starts at once and any bots play from the start. A game that is waiting does not advance, so `-ticks` and `-ticklimit` do not count down until a human player joins. After the last human player leaves, the game runs on for `-emptyresetmins` (default 5 minutes). A human player who joins in that time plays on in the same game, and the time starts again when they leave. When the time is up a new game starts and waits for a human player: on the next `-mapdir` map with `-maprotate`, on the same map without it. With `-autoclose` (and no `-maprotate`) the server quits instead. With `-noemptyreset` there is no new game: the game is paused where it stands and goes on when a human player joins, unless `-autoclose` quits the server. On a lobby server it does nothing, because the lobby already waits for players. |
| `-ticks <N>` | game ticks | `0` (no limit) | The server exits after N game ticks of play. A game tick is 20 ms, 50 a second. |
| `-ticklimit <N>` | game ticks | `0` (no limit) | Ends the game after N game ticks of play, but does not exit. With a lobby, the server returns to the lobby. |
| `-finaljson <F>` | file, or `-` | none | When the game reaches its final end (as `-ticks` makes it do), writes one JSON snapshot of the final state of the game (every tank, pillbox and base, and the winner). `-` writes it to stdout. Nothing is written when the server is stopped by hand. |
| `-snapjson <F>` | file, or `-` | none | Writes the same snapshot every `-snapinterval` ticks, one JSON object per line, with `"reason":"snapshot"`. The file is emptied when the server starts, and a last line with `"reason":"final"` is added at the same final end. Without a positive `-snapinterval` the server prints a warning and writes nothing. |
| `-snapinterval <N>` | game ticks | `0` (off) | How often `-snapjson` writes a snapshot. |

## Pausing the game or the AI players

These are commands typed at the server console while the server runs, not
command-line options. A manual pause comes only from the server's own
console or its own `-cmd-stdin`, and no player can end one.

Each human player with a tank may pause the whole game twice in one game.
`-playerpauses` or the lobby's Pauses per player setting changes that
number, and at none players cannot pause. A server started with `-ranked`
starts at none. A player who leaves and joins again has every pause again, and
so does a new game. A player's pause lasts at most 2 minutes. The
player who paused may resume at any time, and any other human player after
30 seconds. When the pause ends, by a resume, the time limit or the player
who paused leaving, a 3 second countdown runs with the game still paused,
and then the game resumes. For 60 seconds after that nobody may pause.
Nobody may pause in the lobby, in the start countdown, at game over or
while the game is already paused. `resumegame` also ends a player's pause:
its countdown starts at once. A `pausegame` during a player's pause holds
the game after the player's pause ends, until `resumegame`.
Players can start and answer a vote to go back to the lobby or to
surrender while the game is paused, and a vote still fails
after 60 seconds. A vote that passes in a pause runs the usual 7 second
countdown with the game still paused and then ends the game and returns
to the lobby without resuming; a player's pause ends with the game, and a
`pausegame` pause stays on until `resumegame`.

| Console command | `-cmd-stdin` op | What it does |
|---|---|---|
| `pausebots` / `resumebots` | `pause_bots` / `resume_bots` | Stops or restarts every bot. The bots' tanks brake to a stop; human players and the game go on. This includes bots whose brains run on a Bot Host: no brain thinks there either, and their chat and team messages are dropped until the resume. |
| `pausegame` / `resumegame` | `pause_game` / `resume_game` | Stops or restarts the whole game for everyone. Nothing moves, and the game clock and `-ticklimit` stand still. Players stay connected and can chat. |
| `pausestatus` (or `botstatus`) | `pause_status` | Shows what is paused, why, and for how many seconds. |

A manual pause stays on until the matching resume command. A human who
joins does not end it. A manual pause also stays on over a game end, a map
change and a return to the lobby: the next game starts paused. A manual
game pause stops the return to the lobby when the last human leaves,
because that return is part of the game tick. Bots count as players for
the lobby empty-server reset, so a paused bot game does not reset.
`-autoclose` and the `-maprotate` empty rotation count human players
only. Players and spectators see a note on the screen while a pause is
on.

With `-pausewhenempty` (see [Map rotation and
shutdown](#map-rotation-and-shutdown)) a manual game pause still holds the
game after a human joins: the game starts when the manual pause is also
off. `pausestatus` shows the game as `paused (no human players, N s)`
while it waits, or `paused (manual + no human players, N s)` when a manual
pause is on too, and ends with `pause when empty: on` or `off`.

With `-cmd-stdin`, a paused game's tick stands still, so every queued line
runs at once, in file order. Put a `resume_game` line first if a later line
needs game time. The same holds for `WinBoloHeadless --server --cmd-stdin`
once the server has told it the game is paused. `WinBoloHeadless` itself
refuses the four pause ops in both of its modes, and takes `pause_status`
only with `--fast`. Its `player_pause` and `player_resume` ops send its own
player's pause and resume, under the rules above, and are taken only with
`--server`. `WinBoloDS -cmd-stdin` refuses them, as it refuses every op a
player sends.

## Logging and recording

| Option | Value | Default | What it does |
|---|---|---|---|
| `-log [name]` | file or directory | off | Records each game to a `.wbv` file that the Log Viewer plays back. `name` is a file name, or an existing directory to make a file in with an automatic name (the time and the map name). `.wbv` is added to a file name that does not end in it. Without `name`, the file gets an automatic name in the working directory. When the server is registered with WinBolo.net, the recording is uploaded there when the server stops. The format is described in [replay-format.md](replay-format.md). |
| `-dontsendlog` | none | off | Does not upload the `-log` recording to WinBolo.net. |
| `-servelog <on\|off>` | `on` or `off` | see text | Whether players who ask get the recording of the last finished game, so their game summary can play it. Without the option the server sends it unless it is registered with WinBolo.net. Only with `-log`. Any other word prints a warning and keeps the default. |
| `-logfile <File>` | file | none | Writes the console output to this file instead of the console. |
| `-statusFile` | none | off | The console command `status` also writes its list of connected players (name, slot and ping) to `status.txt` in the working directory. |
| `-memreport [M]` | minutes, decimals allowed | off; `10` when given without M | Prints a memory report every M minutes: the process's memory use, uptime, game tick, number of games, each bot's Lua memory and its growth since the last report, and the sizes of the game's object lists. `0` keeps it off. A negative or unusable number prints a warning and uses 10. The console commands `mem` and `memdeep` print one report at once, with or without this option. |
| `-memreportdeep` | none | off | Each timed memory report also walks each bot's Lua tables and lists the largest. Turns the timed report on, every 10 minutes unless `-memreport` gives M. Slow: the game pauses during the walk. The walk uses memory inside each bot's Lua state, so do not use it in runs that must repeat exactly. |

The server's own diagnostic log, `winbolods.log`, is set with the
`WINBOLO_LOG` environment variable, not with an option. See
[logging.md](logging.md).

## Testing and debug options

For tests, measurement runs and repeatable games. None of these is needed on
a server for players.

| Option | Value | Default | What it does |
|---|---|---|---|
| `-seed <N>` | 64-bit unsigned number | from the clock | Seeds the game's random numbers, for runs that repeat. Hexadecimal with `0x` works. Does not seed the brains' Lua random numbers; see `-brain-lua-seed`. With `-brain-lua-seed` and `-brain-no-budget-kill` as well, the bots stay in the server's process instead of the Bot Host child, and dynamic slots are off. |
| `-brain-lua-seed <N>` | number | none | Seeds each brain's Lua `math.random` with N plus the player number. Without it each run's brains draw different numbers from the first tick. |
| `-brain-tier <1..10>` | `1` to `10` | from think times | Fixes every brain's capacity tier instead of deriving it from measured think times. A different tier makes the brain play differently, so measured tiers make two runs with the same seed differ. A number outside 1 to 10 stops the server. |
| `-brain-no-budget-kill` | none | off | Gives each brain a 1000 ms budget, so the watchdog does not cut a think short. A brain that hangs is still stopped. Also stops the server removing a brain that crashes on many ticks in a row. For measurement runs; use with `-threads 1`. |
| `-asap` | none | off | Runs game ticks one after another without waiting 20 ms between them. The game itself is unchanged. For headless runs; do not use with players connected. Add `-bots-in-process` when two runs must match: otherwise the bots move to the Bot Host child at a tick that depends on how fast the child starts. |
| `-netimpair <spec>` | `key=value,...` | none | Adds delay, jitter and loss to the network in both directions: `-netimpair delay=75,jitter=30,loss=2,burst=2` (delay and jitter in ms, loss in percent, burst is packets dropped per loss). `lanonly=1` applies it only to loopback, private and link-local addresses, and then not to a Bot Host on the `-bothosts` list (any port of its address), a Bot Host taken by `-bothostkey`, or the server's own Bot Host child, nor to the bots they run; a player's built-in Bot Host and its bots keep the lag, as that player does. Without `lanonly=1` every peer gets it, Bot Hosts too. Use with `-seed` for a repeatable run. Only in the test build of the server library (`WB_ENABLE_NETIMPAIR`); the `WinBoloDS` that ships neither lists nor reads it. |
| `-cmd-stdin <File>` | file, or `-` for stdin | none | Reads commands, one JSON object per line, from the file instead of the keyboard, each run at the game tick it names. Used by the baseline tests; see [tests/README.md](../tests/README.md). |
| `-quiet` | none | off | No keyboard input and no console output. |
| `-noinput` | none | off | No keyboard input. |
| `-nocrashreporting` | none | off | Sends no crash reports. Only in builds with crash reporting; matched with case. |
