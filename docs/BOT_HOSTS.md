# Bot Hosts

A Bot Host runs some of a server's bots outside the server's own process.
The server sends each bot's game state to the Bot Host, the bot's Lua brain
thinks there, and the Bot Host sends the bot's keys back. There are three
kinds:

- the `WinBoloBotHost` program, run by a server owner on another computer
  (or the same one) and listed in the server's `-bothosts`, or in the same
  [bot pool](#bot-pool) as the server;
- the Bot Host built into each player's client (`WinBolo` and
  `WinBoloHeadless`), which offers the bots the player's computer can run;
- the dedicated server's own child: `WinBoloDS` starts a sandboxed
  `WinBoloBotHost` next to itself and runs its own bots in it.

The built-in Bot Host of a client and the server's own child run as a
child process of `WinBoloBotHost` (`--embed-child`) by default. The child
runs its brains in the Lua sandbox and in an operating system sandbox: it
can read only the program's folder and the system's libraries, write only
its cache folder, and has no network (its datagrams go through the parent,
to the game's server only). Its memory is limited (4096 MiB by default), and
on Windows its CPU is capped (75% of the whole computer by default). A brain
that crashes or hangs stops only the child.

The server's options for Bot Hosts are in
[SERVER_OPTIONS.md](SERVER_OPTIONS.md#bot-hosts). Every Bot Host must be
built from the same version as the server.

## WinBoloBotHost

```bash
./WinBoloBotHost --servers 192.0.2.10:27500 --key secret --slots 4
```

| Option | Value | Default | What it does |
|---|---|---|---|
| `--servers <list>` | `ADDR[:PORT],...`, `@file` or a file name | none (required without `--pool`) | The servers this host offers its slots to. A file has one entry per line, with `#` comments. The port is the server's game port (default `27500`). |
| `--listen <port>` | `1` to `65535` | `27510` | The UDP port for the servers' queries and invites. List it in the server's `-bothosts`. |
| `--slots <N>` | `1` to `16` | `--slots-max` | The most bots this host runs, for all servers together. With a server that has dynamic slots, the bots it starts a game with. Left out, a server with dynamic slots may place bots up to the ceiling from the start, as long as each keeps the free CPU above `--cpu-reserve`; a computer with 4 or fewer logical CPUs then runs fewer than 4 bots. |
| `--slots-max <N>` | `1` to `16` | logical CPUs - 1, or `--slots` when that is larger | With dynamic slots, the most bots the server may raise this host to. Never less than `--slots`. |
| `--cpu-reserve <P>` | `0` to `100` | `25` | The free CPU percent this host tries to keep: the server gives it no raise and no new bot that would take it under P. The bots may still push the CPU past it when no other place has room. |
| `--threads <N>` | number | one per CPU core | Brain threads. A number below 0 counts as `0`, the default. |
| `--key <key>` | up to 64 characters | none | The servers' `-bothostkey`, when they have one. |
| `--pool <host[:port]>` | a name or IPv4 address | none | The tracker of a bot pool (default port `50000`). The host registers there and offers its slots to the pool's servers as well as to `--servers`. Needs `--pool-key`. See [Bot pool](#bot-pool). |
| `--pool-key <key\|@file>` | 16 to 64 characters with no space, or a file that holds the key | none | The pool's key. Use `@file` to keep the key out of the process list. |
| `--pool-key-id <N>` | `1` to `255` | `1` | Which of the tracker's pool keys `--pool-key` is. |
| `--region <text>` | up to 8 characters | none | Where this host is, for the tracker's pool page. It decides nothing. |
| `--pool-code <official\|custom>` | `official`, `custom` | `official` | `official`: for a pool server this host runs only the brains of its own install and downloads nothing. When the server is `-bothost-code official` too, that may be another version of its default brain (see [Official brains only](#official-brains-only)); for a `custom` server the brain must be the same, file for file. `custom`: it also downloads a pool server's brain files, as for a `--servers` entry. Servers named in `--servers` are not changed by it. |
| `--name <name>` | text | `Bot Host` | The name server owners and players see. |
| `--cachedir <dir>` | folder | `bothost_cache` next to the program | Where the servers' brain files are kept. |
| `--record` | none | off | Lets a `-brain-debug` server record the bots this host runs for it. Without it this host records nothing, whatever the server asks. See [Recordings](#recordings). |
| `--record-min-free-gb <N>` | number | `50` | With `--record`: records only while the cache's disk has N GB free. |
| `--budget-legacy <on\|off>` | `on`, `off`, `1`, `0` | `off` | `on`: the old think budget, where the recorder's work and the server's 6 ms reserve come off each bot's budget. |
| `--quiet` | none | off | Prints no event lines on stderr, only errors (an option error, a port that cannot be used). With `WINBOLO_LOG` set the lines still go to the log file; without it they are recorded nowhere. |
| `--interactive` | none | off | Reads commands from stdin, one per line. See [Commands](#commands). |
| `--help`, `-h` | none | | Prints the options and exits. |

`--server` and `--port` are gone: the program stops with a message that
names `--servers`.

### Commands

With `--interactive` the host reads commands from stdin, one per line. Case
does not count, and spaces at either end of a line are not read. The
answers go to stdout, with `--quiet` too. An empty line does nothing; any
other line that is not a command gets one line that says so. Without
`--interactive` the host does not read stdin, so it can run with stdin
closed, as a service does.

| Command | What it does |
|---|---|
| `info` | Prints the host's state now, one item a line. |
| `help` | Lists the commands. |
| `quit` | Stops the host as Ctrl+C does: each server is told the host is leaving, and the exit code is `0`. |

At the end of stdin the host stops reading and runs on; Ctrl+C or a
`SIGTERM` still stops it. A host started with stdin closed (not
`/dev/null`) reads no commands, and says so on stderr unless `--quiet`
is set. When the reader of
its stdout has gone, the host runs on and its answers are lost.

Do not start a host with `--interactive` in the background of a terminal
(`WinBoloBotHost --interactive ... &`): the shell stops a background
program when it reads the terminal. Run it in the foreground, give it a
pipe for stdin, or leave `--interactive` out.

The lines of `info`:

| Line | What it shows |
|---|---|
| `Bot Host:` | The host's `--name`. |
| `Running for:` | The time since the host started. |
| `Listening on:` | The `--listen` port. |
| `Slots used:` | The bots this host runs now, for all servers, and the most it may run. |
| `Slots free:` | The free slots the host announces. |
| `Slots:` | `--slots`, and the most with dynamic slots, `--slots-max`. |
| `Server:` | One line for each server: its address, its state (connected with its ping, connecting, not connected and waiting for an invite, refused, or a name that does not resolve), `dynamic slots` when the server has them, where it came from (`--servers` or the bot pool), and the bots this host runs for it. `Server: none` when there is none. |
| `CPU of the bots:` | The part of this machine's CPU the bots use. |
| `Free CPU:` | The free CPU of the whole machine, read every 5 s. |
| `Keep CPU free:` | `--cpu-reserve`. |
| `CPU per bot, measured:` | One bot's part of this machine's CPU, from the bots that ran. |
| `CPU per bot, full budget:` | One bot's part of this machine's CPU when it uses its whole think budget. |
| `Bot pool:` | `off`, or the tracker's address, whether the host is registered, and the servers the tracker lists. |
| `Brain recordings:` | `off`, or the folder they go to, as the line at the start says. |

A value that is not measured yet is `unknown`.

A host announces its free slots to the servers (and to the bot pool) as
`--slots-max` less the bots it runs for all servers, and gives `--slots-max`
as its slots. A server invites no host that announces 0 free, so a host
whose `--slots` one server fills is still invited by another while it has
room up to `--slots-max`. Each server with dynamic slots starts the host at `--slots`
bots of its own, so a host that serves two servers can run twice `--slots`
bots (at most `--slots-max`) before either has raised its limit. The free
CPU check still applies to each bot placed.

### The child mode

`WinBoloBotHost` started with `--embed-child`, or with one of the
`--test-*` options, is a child of a game or of `WinBoloDS`, not a host for
a server owner. The game or the server starts it with these options; a
person does not give them. The ticket comes on stdin, never as an option.

| Option | Value | What it does |
|---|---|---|
| `--embed-child` | none | Runs as the built-in Bot Host of the game that started it. |
| `--server <addr>` | address | The game's server. |
| `--port <N>` | port | The server's game port. |
| `--player <N>` | number | The player whose computer runs the child. |
| `--brain <name>` | brain name | The server's brain. |
| `--name <name>` | text | The name the server shows for this host. |
| `--cachedir <dir>` | folder | The cache folder: received brains, recordings and `print2` logs. |
| `--slots <N>` | number | The slots offered to the server. |
| `--official-only` | none | Runs only the brains of the official install. |
| `--record` | none | Lets the host record its bots when the server asks. |
| `--record-min-free-gb <N>` | number | Records only while the cache's disk has N GB free. |
| `--cpu-speed-file <path>` | file | The stored CPU speed test result to read. |
| `--exit-on-stdin-close` | none | Ends when the stdin pipe from the game closes. |
| `--ds-child` | none | The dedicated server's own child: it joins with the server's secret in place of a player's ticket, takes the server's brain code with no question, and has no player's limits on init tokens or on seeing the whole map. Its brains still run in both sandboxes. |
| `--lockstep` | none | The brains think once for each new snapshot from the server, not on a 20 ms timer. |
| `--threads <N>` | number | The server's `-threads`, passed on. |
| `--brain-lua-seed <N>` | number | The server's `-brain-lua-seed`, passed on. |
| `--brain-no-budget-kill` | none | The server's `-brain-no-budget-kill`, passed on. |
| `--brain-tier <N>` | number | The server's `-brain-tier`, passed on. |
| `--sandbox` | none | The child checks that it is in its operating system sandbox (macOS: it enters the sandbox itself) and ends with exit code 5 when it is not. Its sockets then go through the relay. |
| `--sandbox-read <dir>` | folder | A folder the sandbox lets the child read. May be given more than once. |
| `--sandbox-file <file>` | file | A file the sandbox lets the child read. May be given more than once. |
| `--sandbox-write <dir>` | folder | A folder the sandbox lets the child read and write. May be given more than once. |
| `--relay <in> <out>` | two pipes | The relay pipes that carry the child's datagrams (handles on Windows, fds 3 and 4 elsewhere). |
| `--allow-unsafe-brains` | none | Refused: the child always runs its brains in the Lua sandbox. `-allow-unsafe-brains` is refused the same way. |

The `--test-*` options, for the unit tests, run no host; they are in
[tests/README.md](../tests/README.md#the-bot-host-childs-test-modes).

## WinBoloHeadless

These options set where the built-in Bot Host of `WinBoloHeadless` runs.
They match the client's `[BOT HOST]` keys below.

| Option | Value | Default | What it does |
|---|---|---|---|
| `--bothost-inproc` | none | off | Runs this computer's Bot Host on a thread of this program, not as a `WinBoloBotHost` child process. |
| `--bothost-mem-mb <N>` | MiB | `4096` | The child's memory limit. `0`: none. |
| `--bothost-cpu-pct <N>` | `0` to `100` | `75` | The child's CPU cap, as a percent of the whole computer. `0` or `100`: none. A number outside 0 to 100 is moved to the nearest end. Windows only. |
| `--bothost-no-sandbox` | none | off | Runs the child with no file sandbox and with its own network. Without it the child runs in the sandbox, and when the sandbox cannot start this computer runs no bots. |

These options set what the built-in Bot Host of `WinBoloHeadless` offers
and keeps.

| Option | Value | Default | What it does |
|---|---|---|---|
| `--no-bothost` | none | off | This computer runs none of the server's bots. |
| `--bothost-slots <N>` | number | the brain's own capacity answer for this computer | Offers the server N bot slots. |
| `--bothost-cache <DIR>` | folder | `bothost_cache` beside the program | Where this computer's Bot Host keeps the brain files a server sends. |
| `--bothost-record` | none | off | Lets this computer's Bot Host record the bots it runs when a `-brain-debug` server asks. Without it this computer records nothing. `-bothost-record` is read the same. |

These two options are for tests of a player who changes Max bots during
a game.

| Option | Value | Default | What it does |
|---|---|---|---|
| `--bothost-max-zero-at-tick <N>` | game tick | not set | At game tick N, sets this computer's Max bots to 0. The server takes this computer's bots back. |
| `--bothost-max-auto-at-tick <N>` | game tick | not set | At game tick N, sets Max bots to the brain's answer again. This computer offers its slots again. |

## The WinBolo client's command line

| Option | Value | Default | What it does |
|---|---|---|---|
| `-bothost-record` | none | off | Lets this computer's Bot Host record the brains of the bots it runs, for a `-brain-debug` server to fetch. Without it nothing is recorded on a player's computer, whatever the server asks. `--bothost-record` is read the same. |

## The client's [BOT HOST] keys

The `WinBolo` client reads these keys from the `[BOT HOST]` section of its
config file. It reads the four child keys, `Max Slots` and `Keep CPU Free`
once, when it starts, and the two bot slots keys each time this computer starts a game
server (a hosted game or single player).

| Key | Value | Default | What it does |
|---|---|---|---|
| `Run As Child Process` | `Yes`, `No` | `Yes` | `No` (or `0`): the Bot Host runs on a thread of the game, not as a `WinBoloBotHost` child process. |
| `Child Memory Limit MiB` | number | `4096` | The child's memory limit. `0`: none. A number that cannot be read, or below 0, gives the default. |
| `Child CPU Limit Percent` | `0` to `100` | `75` | The child's CPU cap, as a percent of the whole computer. `0` or `100`: none. A number above 100 counts as 100. Windows only. |
| `Child File Sandbox` | `Yes`, `No` | `Yes` | `No` (or `0`): the child runs with no file sandbox and with its own network. With `Yes`, when the sandbox cannot start this computer runs no bots. |
| `Max Slots` | `Auto`, `0` to `16` | `Auto` | This computer's Max bots: the most of a server's bots its Bot Host offers to run. `Auto`: the brain's capacity answer. `0`: this computer runs no bots. A number above 16 counts as 16; any other text is `Auto`. The lobby's Max bots box on the player's own row and the Bot Host max bots setting in Settings write it; both show `Auto` as Dynamic. |
| `Keep CPU Free` | `5` to `75` | none | The CPU percent this computer keeps free: a server adds bots to its Bot Host only while that much stays free. Rounded to a step of 5. A missing key, or text that is not a number, leaves the value to the server (its `-bothost-client-reserve-pct`). In a game this computer hosts, it is the free CPU the server keeps for its own bots, 25 when the key is missing. The lobby's Keep CPU free box writes it. |
| `Server Bot Slots` | `Auto`, `0` to `16` | `Auto` | The lobby's Server max bots that the player last set in a game this computer hosted. The next hosted game's lobby starts with it. `Auto`: the CPU speed test's answer. A number above 16 counts as 16; any other text is `Auto`. A pick on another computer's server is not saved. |
| `Single Player Bot Slots` | `Auto`, `0` to `16` | `Auto` | The same, for single player, where the value only sets when the lobby warns. |

## The client's [HOSTING] keys

A game hosted from the client takes Bot Hosts as a dedicated server does.
On Windows, macOS and Linux it also runs the CPU speed test when its lobby
opens and no result is stored, as a dedicated server does, and the lobby
warns when Server max bots goes past the result.
The client keeps the settings of its Hosting tab in these keys of the
`[HOSTING]` section, reads them when it starts and writes them when they
change. Each hosted game applies them when it starts. The `[HOSTING]`
section is never sent to WinBolo.net, so the key stays on this computer.

| Key | Value | Default | What it does |
|---|---|---|---|
| `Bot Hosts` | `ADDR[:PORT],...` | empty | The server's `-bothosts`: the `WinBoloBotHost` programs that may run the hosted game's bots. The port is the Bot Host's listen port (`27510` when it is left out). Empty: no Bot Hosts. A list that cannot be read is not used, and stderr says why. |
| `Bot Host Key` | up to 64 characters | empty | The server's `-bothostkey`. Empty: none. |
| `Bot Host Code` | `Official`, `Custom` | `Official` | The server's `-bothost-code`. `Custom` (in any case) is custom; any other text is official. A client built with `WINBOLO_BOTHOST_OFFICIAL_ONLY` always uses official, and stderr says so when the key is `Custom`. |

A hosted game takes the players' own Bot Hosts, as a dedicated server
does without `-noplayerbothosts`: the client of each player who joins
offers its computer for that game's bots, up to that player's Max bots.
The host's own client runs no bots through its Bot Host, because it is on
the server's computer; the hosted server runs its own bots itself.

A player's child that cannot start, or that ends by itself too often, means
the player's computer takes no bots for that game. The game does not run
the server's brains in its own process in its place, because the brain code
is the server's, not the player's. Only `Run As Child Process` = `No` and
`Child File Sandbox` = `No` (or the two `WinBoloHeadless` options) run
brains with no operating system sandbox.

## When the server's own child ends

The dedicated server's child (`WinBoloDS`) is started again 2 s after it
ends by itself: a crash, a memory limit, a hang, or a bot loop that stopped
(see below). The server also drops the child when it sends nothing for 5 s;
a child that still runs joins again by itself, and one that has not done so
30 s later is ended by the server, which counts as a crash. In each case:

- The child's bots keep their seats, names and scores, but get no brain in
  the server's process. The server brakes their tanks: they do not drive,
  fire, lay mines or build. Not at a round start either. The server's
  `info` command shows them as "held".
- Each such bot goes at once to the restarted child, or to another Bot
  Host that may run it and has room for it, even while it carries a pillbox
  or its builder is out. Another Bot Host has room as for any other bot: a
  bot fewer than its live limit (dynamic slots), and not closed by its free
  CPU check. The restarted child takes its own bots back up to the slots it
  offers.
- Until the child is linked again and holds the brain files (or, when it is
  lost for the game, until the next game), no bot moves to the server's
  process. A bot that leaves any other Bot Host meanwhile (its player left,
  the server moved it, its connection ended, the brain files changed) waits
  with no brain in the same way, and a bot on a Bot Host that a scenario
  takes off the field keeps no brain for its next fielding. A host over its
  slots keeps its bot until the child or another host has room.
- A bot that has waited 60 s for a Bot Host leaves the game, as a client
  that is gone does, and the server prints one line. Only the time in a
  running game counts: not the lobby, the countdown, a pause of the game
  or a pause of the AI players.
- If the child ends by itself more than 3 times in one game, or cannot start
  or join again after a crash, the bots still held leave the game at once.
  Bots already on another Bot Host keep playing. The child is started again
  at the next game, or when the server goes back to the lobby.
- The bots that left by either rule come back once, at the same time: when
  the server goes back to the lobby, or, with `-nolobby -maprotate`, when
  the next map starts. Each has its name, brain, team, mode, difficulty and
  the rest of its settings, in its old slot if that is free, else in another
  free slot. It has the init table it was added with (`-bot-init`), not
  orders a scenario gave it for the game it left. With no free slot, or
  when another player or bot has its name now, it stays out, and the server
  prints one line. It never takes a player's slot. A bot that a player, the
  operator or a scenario removed does not come back. A scenario's own bot
  seat does not leave: it goes back to an empty seat the scenario fills
  again. A server that goes back to the lobby empty, after its last player
  left, drops every bot and these with them.

A child that cannot start at all (see
[SERVER_OPTIONS.md](SERVER_OPTIONS.md#bot-hosts)) still leaves the bots in
the server's process, as does `-bots-in-process`. When the server gives its
child up later (it ended for a reason that is not a crash, such as a
refusal or a sandbox failure), the bots still waiting get their brains in
the server's process too. One limit stays: the server loads a bot's
brain once in its own process when the bot is created, before a host first
takes it. That includes a bot that comes back by the rules above and a
scenario seat that is fielded again.

The child also watches its own bot loop. Its status lines to the server come
from another thread than the bots', so a brain that never returns from a
think did not stop them. When the bot loop makes no progress for 20 s of the
child's own running time, the child writes one line to its log and ends with
exit code 7, which counts as a crash. A player's child does the same.

## The operating system sandbox and limits

| System | Limits | File sandbox |
|---|---|---|
| Windows | A job object: one process only, a memory limit and a CPU rate cap. The child starts at below normal priority with no console window. | An AppContainer with no capabilities, given read or write on the folders it needs. |
| Linux | `RLIMIT_AS`, nice +10, and the child is killed when its parent ends. | Landlock (read on the folders it needs, read and write on the cache folder), no new privileges, and a seccomp filter that refuses `socket()`, `io_uring`, `ptrace` and signals to other programs. Without Landlock the child does not start. |
| macOS | `RLIMIT_AS` (macOS does not apply it well), nice +10. | A sandbox profile of the same folders and no network, entered at the start of the child. |

On every system the child ends when its stdin pipe from the game closes.

On Linux and macOS no file the child writes can grow past 4 GiB
(`RLIMIT_FSIZE`, set in `src/bothost_child/bothost_child_posix.c`): a write
past it fails, and the child does not end. The limit is for each file, not
for the total the child writes. 4 GiB holds every file a host uses: a brain
file from a server (at most 64 MiB), a `print2` log and a recording. On
Windows the child has no file size limit.

## Bot pool

A bot pool is a group of dedicated servers and `WinBoloBotHost` programs
that find each other through a tracker. Each member is given the tracker's
address and the pool's key, and nothing else: no server lists its hosts
(`-bothosts`) and no host lists its servers (`--servers`). A member added
later is found by the others within about 15 seconds.

The tracker must have the pool turned on with the same key (see the README
of the [tracker](https://github.com/john-winbolo/tracker)). The key is 16 to 64 characters with no space. Make one
with:

```bash
openssl rand -hex 32 > pool.key
chmod 600 pool.key
```

Copy the file to every member by a safe way. Four servers and two hosts:

```bash
# On each of the four server computers
./WinBoloDS -port 27500 -botpool tracker.example.org -botpoolkey @pool.key -botpoolregion eu

# On each of the two Bot Host computers
./WinBoloBotHost --pool tracker.example.org --pool-key @pool.key --region eu --name vps-london
```

What to know:

- **The same WinBolo version everywhere.** A server does not invite a host
  whose version differs from its own, and writes that to its log once for
  each such host. Update all members of a pool together.
- **The same key everywhere.** The tracker can hold several keys, each with
  its id (`-botpoolkeyid`, `--pool-key-id`), and lists all servers to all
  hosts. But a server takes only the hosts that have its own key, so a host
  and a server with different keys never connect. To change the key, add the
  new one to the tracker and then move all members to it together.
- **The key never goes over the network.** A member proves it holds the
  key to the tracker, and a host proves it to each server it joins, with a
  value computed from the key that is good for that one join from that one
  address. A pool server takes a join with a right proof from any address.
  A host never sends the pool key or its `--key` to a server it knows only
  from the pool. A server that is in `--servers` and in the pool gets the
  pool's proof, not `--key`.
- **The tracker only introduces.** No game traffic goes through it. When
  it stops, the hosts keep the servers they know, no bot moves, and the
  servers and hosts register again when it is back. A server that leaves
  the tracker's list while a host is connected to it keeps that host until
  the server ends the connection.
- **Two hosts behind one public address, or on one computer, need
  different `--listen` ports.** The tracker keeps one host for each address
  and listen port: a second host with the same pair takes the place of the
  first. A pool host needs no port forwarding: it sends to the tracker and
  to the servers first, and they answer.
- **A member on the tracker's own computer needs the tracker's public name
  or address**, not `127.0.0.1` or `localhost`. The tracker lists a server
  at the address its packets come from, and hosts on other computers cannot
  reach a local or Docker address.
- **Official brains by default.** With `--pool-code official` a host runs a
  pool server's bots only with the brains of its own install and takes no
  brain file from the server. Its version of the server's default brain may
  differ from the server's (see
  [Official brains only](#official-brains-only)). `--pool-code custom` lets
  pool servers send their brain files (the server needs
  `-bothost-code custom` as well).
  Whoever holds the key can then run brain code on the host inside the
  [sandbox](#the-operating-system-sandbox-and-limits), so give the key only
  to people you trust with that.
- **A member that cannot register says so once in its log and keeps
  trying.** "Does not answer" means the tracker's address or UDP port is
  wrong, or no packet gets through. "Does not take the registration" means
  the pool key is not the tracker's.
- **A refused join waits 5 minutes.** When a pool server refuses a host's
  join (a different key, for example), the host does not try that server
  again for 5 minutes, or until the server restarts.
- **Limits.** A host serves at most 16 servers, those of `--servers`
  included, and logs when the pool has more. A server has 8 places for Bot
  Hosts, shared by its own Bot Host child, the players' Bot Hosts and the
  `WinBoloBotHost` programs. One place is kept for the child, and the pool's
  hosts leave 2 for the players' Bot Hosts (none with `-noplayerbothosts`),
  so a server with the default options takes at most 5 hosts of the pool.
- `--servers`, `--key`, `-bothostkey` and `-bothosts` can be used together
  with the pool.
- The pool is for `WinBoloDS` and `WinBoloBotHost` only. A game hosted from
  the WinBolo client, a player's built-in Bot Host and the child mode never
  register with a pool.

The server's options are in
[SERVER_OPTIONS.md](SERVER_OPTIONS.md#bot-pool).

## Security

These rules keep a server from running code of its own choice on a
player's computer through the Bot Host inside the player's client. They
are in `src/bolo/internal/bot_host_guard.h`.

### Official brains only

- A client built with `WINBOLO_BOTHOST_OFFICIAL_ONLY` (a CMake option, `ON`
  by default; see [BUILDING.md](BUILDING.md#bot-hosts)) runs only the
  brains installed with the game in its Bot Host. The host takes no brain
  file from a server. With `-bothost-code custom` on the server it runs a
  bot only when the server's brain is the same, file for file (checked with
  SHA-256), as the brain in its own install; while no bot names a brain yet
  (a lobby with no bot), it offers slots when any of the server's brains is
  the same as its install. When the bots' brain changes later (the first bot
  is added, or another brain is picked), the server tells the player's host,
  which works out its slots again without a restart. With `official` it may also
  run its own installed brain for a bot of the server's default brain (see
  `-bothost-code` below). The game passes the
  rule to its child (`--official-only`). The `WinBoloBotHost` program run
  by a server owner is never built with the rule: the server's
  `-bothost-code` says what it may take, and for a server it knows only
  from a [bot pool](#bot-pool), its own `--pool-code` too.
- The build also checks the install itself. The SHA-256 of each brain file
  the build ships goes into a table inside the program: `brain_shipped_table.h`,
  written at build time by `cmake/brain_shipped_table.cmake`. Before its
  Bot Host runs a bot, a client built with the option checks the files in
  its `Brains` folder against that table. A brain with a file that was
  changed, added or removed after the build is not run, and one line in the
  log names the file. See
  [How a brain or scenario becomes official](#how-a-brain-or-scenario-becomes-official).
- The server's `-bothost-code official|custom` (`official` by default; for
  a game hosted from the client, the `Bot Host Code` key above):
  `official` sends no brain file to any Bot Host; each host runs the brains
  of its own install. A bot of the server's default brain runs on a host
  with the host's copy of that brain, also when the copy is a different
  version, or with the host's own default brain when that brain is not
  installed there. The lobby shows a line under the host's name in both
  cases. A bot that was given another brain (in the lobby, by a scenario or
  by `-bot-init`) runs on a host only when the host's install holds that
  brain, file for file; otherwise it stays on the server. The server's own
  Bot Host child always needs the brain file for file.
  `custom` lets the hosts download the server's brain files. A player's
  built-in host built with `WINBOLO_BOTHOST_OFFICIAL_ONLY` still takes
  none.
- A client built with the option `OFF` asks the player first when a server
  in `custom` mode sends brain files that are not the same as the install.
  The lobby shows "Run this server's own bot code?", with the text "This
  server wants to send its own bot code to this computer and run some of
  its bots here. This code is not the code installed with WinBolo. It runs
  in a sandbox, but the sandbox cannot stop every attack. Click Yes only if
  you trust this server." and the buttons "Yes, run its code" and "No".
  Until the player clicks Yes the host takes no file, runs nothing and
  offers the server no slot. No: this computer runs none of the server's
  bots for this join. The player is asked again on each join.

### Init tokens

On a player's built-in host that runs official brains only (the client's
build, or the server's `-bothost-code official`), a bot runs only when
every init token it is given is on this list. The list is in
`src/bolo/internal/bot_host_guard.h` and is checked by
`src/bolo/bot_host_guard.c`; `brains/GoalHunter/init.lua` reads each token.
Spaces in a token are ignored, and tokens are split on `;` and `,`.

```
mode=<key> difficulty=<key> preset=<name>   [A-Za-z0-9_], 1..31
survivor horde normal ammoless noammo suicider nosuicider noblitz
blitzonly noclaimdead                         (bare words)
portfolio=N/N/N[/N]                           each 0..100
blitz=default  blitz=N[/N]                    each 1..16
blitzsuiciders=N                              0..16
refuel=X                                      0 < X <= 10, digits and '.'
peace=N[/N...]                                each 0..15
```

Everything else is refused: `cfg=` and every other key. In a scenario's
init table every key must be a plain name (letters, digits and `_`). A bot
with a token that is not on the list does not run on that host; it runs on
the server or on another host.

### Bots that see the whole map

`WINBOLO_BOTHOST_ALLOW_FULL_MAP` (a CMake option, `ON` by default): a Bot
Host tells the server that it takes bots that see the whole map, and a
player's built-in host runs them. The player's computer then receives the
whole map for those bots, so a modified client could read it. `OFF`: a bot
that sees the whole map never runs on a player's computer. The server puts
such a bot on a player's host only when the host said it takes one, so a
host built before the option, or with it `OFF`, never gets one.

### Recordings

A Bot Host records the bots it runs for a `-brain-debug` server only when
its owner agreed to it: `--record` for the `WinBoloBotHost` program, and
`-bothost-record` for a player's game (`WinBoloHeadless`:
`--bothost-record`). Without it nothing is recorded on that computer,
whatever the server asks. The server takes a
recording upload only for a block it opened to that host, and merges only
the files of bots it put on that host.

A host that takes no brain file from a `-brain-debug` server runs none of
its bots, so there is nothing to record. For a server of the
[bot pool](#bot-pool), recording needs `--pool-code custom` on the host and
`-bothost-code custom` on the server as well as `--record`.

### How a brain or scenario becomes official

Merge it into main, and the next release ships it. A client runs bots only
with brain files that its own build shipped. Init tokens that a scenario
passes to bots must be on the list in [Init tokens](#init-tokens).

There is no other step. The build finds each brain on its own: every folder
under `brains/` that holds an `init.lua` or an `opt/init.lua` is copied
into the game's `Brains/` folder, and the SHA-256 of each of its files goes
into a table inside the program (`cmake/brain_folders.cmake`,
`cmake/brain_shipped_table.cmake`). A client built with
`WINBOLO_BOTHOST_OFFICIAL_ONLY` checks its `Brains/` folder against that
table before its Bot Host runs a bot. A brain file that was changed, added
or removed after the build is not run, and one line in the log names it.
An older client that does not have a new brain runs none of its bots: the
server runs those bots itself, or on a Bot Host that has the brain.

## Environment variables

| Variable | Read by | What it does |
|---|---|---|
| `WINBOLO_DS_TICK_STATS` | `WinBoloDS` | Any value other than empty or `0`: the server times each running tick and its wait for the moves of its Bot Host child, and prints the mean, the 95th percentile and the longest at the end. A test aid, to compare the child with `-bots-in-process`. |
| `WINBOLO_BOTHOST_CHILD_LOG` | `WinBolo`, `WinBoloHeadless`, `WinBoloDS` | The file the Bot Host child writes its log to. Without it a player's child writes `bothost-child.log` in the WinBolo per-user folder (the three runs before it are kept as `.1`, `.2` and `.3`), and the server's child writes `bothost-ds-child.log` in the same folder. Neither log is in a cache folder, which the child may write. |
| `WINBOLO_BOTHOST_INSTALL_DIR` | `WinBoloBotHost`, and the parent of a child | The host's own brain folder, which it reads brains from and never writes. `none`: no install folder. Without it the host uses `Brains` or `brains` next to its program. For a sandboxed child, the parent also lets the child read this folder. |
| `WINBOLO_BOTHOST_RUN_DIR` | `WinBolo`, `WinBoloHeadless`, `WinBoloDS` | Windows only. When the sandbox cannot be given read on the program's own folder (Program Files, Steam), the parent copies `WinBoloBotHost`, its DLLs and its brains to another folder and starts the child from the copy. This names that folder. Without it the folder is `%LOCALAPPDATA%\WinBolo\BotHostRun-<hash>`, one for each install. For the tests. |
| `WINBOLO_BOTHOST_SYNC_V1` | `WinBoloBotHost`, and the Bot Host inside a client | `1`: the host does not tell the server, when it connects, that it takes the packed brain sync. The server then waits a moment for that message and uses the old brain sync, as with a host built before the packed sync. A test aid. |

## Brain capacity

A brain may give `brain.capacity(machine, measured)`: how many bots of this
brain the computer can run at full strength. The engine asks it once, when
the brain is first loaded and before `brain.open`. The answer is kept by
brain name (the brain's folder) and `brain.version` (a string or number
field on the brain's table; "" when the brain has none), so later loads of
the same brain and version do not ask again. A new CPU speed test result
with other numbers clears the kept answers.

```lua
function brain.capacity(machine, measured)
  -- machine.cpu_name        "AMD Ryzen 5 5600 6-Core Processor", or ""
  -- machine.logical_cores   12
  -- machine.physical_cores  6
  -- machine.speed_1t        CPU speed test, 1 thread (iterations/s); 0 = not measured
  -- machine.speed_all       CPU speed test, all cores at once; 0 = not measured
  -- machine.scaling         speed_all / speed_1t; 0 = not measured
  -- machine.worker_threads  the bot worker pool's threads
  -- machine.on_battery      true on battery; false when not, or not known
  -- machine.version         the WinBolo version, "2.2.1"
  --
  -- measured is always nil: the engine does not measure think times yet.
  return 5
end
```

- No `capacity` function, an error, or an answer that is not a number (nil
  included): the default, logical cores - 1, at least 1.
- A number is rounded down and clamped to 0..16.
- The brain's code for this question runs in protected calls, with at most
  2 s and 256 MiB of memory. A brain that runs longer or takes more gets the
  default.
- A brain may also give `brain.capacity_bands(machine, measured)`. Its
  second result is the top of a "less capacity" band: up to that many bots
  the bots play a little weaker. It is asked only when `brain.capacity`
  gave a number, and a value below that number counts as that number.
- The answer is advice. It does not change how many bots start. What the
  lobby's Add Bot does with it is in [Add Bot in the lobby](#add-bot-in-the-lobby).
- The CPU speed test (`WinBoloDS -cputest`, `WinBoloHeadless --cputest`, or
  the client's first game lobby for each new version) gives `speed_1t` and
  `speed_all`. It is stored per version in `cpu_speed.json` in the WinBolo
  per-user folder; the `WINBOLO_CPU_SPEED_FILE` environment variable puts it
  somewhere else. Until a result is stored, both are 0.
- `WinBoloDS -cputest` prints each brain's answer after the test.
  `WinBoloHeadless --cputest` runs and stores the same test, without the
  answers.
- In the client, the test runs in the background (low priority threads)
  when a game lobby first opens after each new version. If the game starts
  or the player leaves first, it stops and stores nothing, and the next
  lobby runs it again. It writes a start line and a result line to the log
  (the `client` category of `WINBOLO_LOG`).
- A brain written in C gives the same answer through
  `brainCapacityRegisterC(name, fn)` with
  `int fn(const BrainMachineInfo *, const BrainMeasured *)`
  (src/bolo/public/brain_capacity.h); a negative return means "use the
  default". It is asked only when the Lua table has no `capacity`.

GoalHunter's answer (brains/GoalHunter/capacity.lua) is
`floor(physical_cores * (speed_1t / C.CAPACITY_REF_1T) * C.CAPACITY_K)`,
clamped to 1..16, with `CAPACITY_REF_1T = 25000` and `CAPACITY_K = 1.5` in
constants.lua. With no speed test result it returns nil (the default).

## The dedicated server's bot slots

`WinBoloDS` works out how many bots it can run in its own process: its bot
slots. The options are in
[SERVER_OPTIONS.md](SERVER_OPTIONS.md#bots-and-brains) (`-botcapacity`,
`-maxbots`, `-cputest`).

1. When the server starts, it reads a stored CPU speed test result for this
   version. With none, the first time its lobby opens it runs the 2 s test
   on low priority threads. The tick and the network do not wait for it. A
   finished test is stored. If the game starts first, the test stops,
   stores nothing, and the next lobby tries again.
2. It then asks its bot brain (`-brain`, or the default) for its `capacity`
   answer, on a worker thread. A brain that does not load gives the default
   answer.
3. `-botcapacity N` sets the number and runs no test. It also locks the
   lobby's Server max bots at N: the row is read-only for every player
   (mouse-over "Set by -botcapacity on the server"), and the server refuses
   a change.

One line on stderr gives the result:
`Bot capacity: 3 bots of GoalHunter (CPU speed test, stored result)`,
`... measured now`, or `Bot capacity: override 3 (-botcapacity)`.

The lobby's Server max bots (in Server Settings, 0 to 16) sets how many
bots the server runs in its own process: its slots in the bot placement and
its part of the game bot limit. The default is the number above (the
recommended value). A higher value is taken; the lobby shows a warning.
Players who may change the other settings may change it, in the lobby and
while a game runs. A lower value is refused when it is below the bots the
server runs less the room the Bot Hosts have for them. The bots of the
server's own child Bot Host count as the server's here, and so do the
bots waiting for a Bot Host while that child is away; the child's room
does not count as room. During a game a
lower value moves only bots that may move, and none with `-bothost-nomove`.

`tests/ds_bot_capacity_test.py` tests these steps; see
[tests/README.md](../tests/README.md).

### Add Bot in the lobby

- Add Bot past a bot limit is not refused: the lobby shows a warning and
  the bot is added.
- In single player, and in a game this client hosts, the lobby warns once
  the bots reach the brain's capacity answer for the brain it would add (or
  the lobby's Server max bots, in single player).
- In a game on a dedicated server, the server's own number is used: its bot
  slots, or the [game bot limit](#game-bot-limit-and-bot-hosts-on-one-computer)
  when it takes Bot Hosts. The warning is on the Server max bots box. A
  server that sends no number gives no warning.
- While the CPU speed test runs, every Add Bot request is refused, until a
  player sets the Server max bots.
- `-bots N` at start-up, scenario bots and headless bots are not limited.

## Where the dedicated server places its bots

This placement runs while the server takes Bot Hosts. By default a bot stays
where it runs well. A layout that is uneven but good stays as it is. Each
option's value and default is in
[SERVER_OPTIONS.md](SERVER_OPTIONS.md#bot-hosts); below, P is
`-bothost-overrun-pct`, T is `-bothost-overrun-step-secs`, S is
`-bothost-overrun-step-min-secs` and Y is `-bothost-overrun-stay-secs`.

- A place (the server, or a Bot Host) is good while its overrun rate is
  below P% (or not known yet), its free CPU passes the free CPU check for
  the bots it has (or is not known yet), and its free CPU is not under its
  CPU reserve. In the lobby every place counts as good.
- New bots start on the server and stay there while the server is good and
  has slots. Only the bots it cannot take go to Bot Hosts.
- A bot moves only when its place must give it:
  - over its slots: a host with more bots than its slots gives one; the
    server itself does so only while a Bot Host has room;
  - bad: its overrun rate is P% or more, its free CPU is too low, or its
    free CPU is under its reserve. It gives one bot to a good place, then
    waits before the next, since its numbers need time to show the move.
    For a bad rate the wait is T / (rate / P) seconds, never below S;
    after the bot leaves, the rate is measured from the thinks since then.
    For the other reasons the wait is T seconds.
  - free CPU batch (`-bothost-free-batch 1`): when the free CPU numbers
    show the place is short by n bots (each bot that leaves adds one bot's
    cost to its free CPU average, until the free CPU check passes for the
    bots left), it gives up to n bots in one step. They go by the rule
    below (the server first, then the good Bot Hosts in the order of their
    score). Each target takes the least of its free slots, the bots its
    free CPU has room for and the bots left of the batch, then no more of
    that batch. A target's room: with its free CPU average F and one bot's
    cost c, the k-th bot after the first is checked with F - k c, and the
    room is the bots that pass in turn. A target with no free CPU reading
    or no one-bot cost takes 1. No target goes past its slots, the server
    neither. The batch stops when no good place is left. The place's limit
    then drops to its bots less the bots given. A batch needs free CPU
    numbers that show the last bot that left (no bot left within T
    seconds). A bad reading with no clean reading at all cannot count the
    bots: one bot. `-bothost-free-batch 0` gives one bot a step.
- When a Bot Host leaves during a game, its bots go back to the server at
  once, and from there to another Bot Host with a slot when the server is
  over its own slots. They go one at a time, a few seconds apart, and a bot
  that carries a pillbox or has its builder out waits until it does not. A
  bot that came back this way more than 3 times in one
  game stays on the server to the next game.
- The place a bot goes to: the server first, while it is good and below its
  slots; else the Bot Host with the best score (see the even spread below
  for the score).
- No quick way back: a bot that left a place by a placement decision (a
  place, a spread move or an overrun move) does not go back there for Y
  seconds. Of the bots that may move, the first that did not just come from
  the target goes. A forced move takes that bot only when no other one can
  go. The overrun move keeps this rule too, except by its emergency rule.
- Lag between Bot Hosts: a Bot Host gives a bot to another Bot Host with
  much less lag. Both lags must be known; the target's 1 + lag / R must be
  at most 67% of the source's, and the target's score for one more bot at
  most 67% of the source's score now; the target must be good and have
  room. So a Bot Host that joins a game in progress, or comes back to it,
  takes bots from a host with much more lag. The server is never the source
  or the target of this rule, and the counts alone move nothing.
  `-bothost-lag-ref-ms 0` turns it off with the other lag rules.
- `-bothost-spread-even` brings back the even spread (below). The rule of
  no quick way back still holds.
- The decision records and the console give the reason: "the server is
  over its slots" or "the Bot Host it leaves is over its slots" (the place
  the bot leaves, not the one it goes to),
  "overrun rate", "low free CPU", "low free CPU, batch" (a bot of a free CPU
  batch, and the cut that follows it), "lower lag" or "the spread" (the
  even spread). The console gives the severity (rate / P) and the wait for
  a bad rate, and for a batch the shortage, the bots given and how many
  each target took.

### The server's own bot slots

With `-bothost-enforce-server-limit 1` (the default) the placement puts no
bot on the server past its own slots, and a bot of a server over its slots
(they went down, a bot was added, or a Bot Host's bots came back) moves to a
good Bot Host with a slot. No bot is ever held for lack of a slot: with no
such host, every bot runs on the server, as without Bot Hosts. At the step
the server goes over its slots, the players and the spectators see one
newswire line: "The server is running 6 bots but has room for only 3. Bots
might play worse." The game log records the same line. It comes again only
after the server was back to its slots or under. While the server's own Bot
Host child is linked, the server's process is not held to its slots: a bot
the child does not run thinks in the server's process.

With `-bothost-enforce-server-limit 0` the placement puts bots on the server
past its slots.

`-botcapacity 0` leaves the bots to the Bot Hosts while they have room, but
the server still runs a bot itself when none has. `-bothostsonly` is the
option for never: the server never runs bots itself. They run on players'
computers or in `WinBoloBotHost` programs, which can be on the same computer
as the server.

To run several servers on one computer without them competing for its CPU,
start each server with `-bothostsonly` and `-bothosts 127.0.0.1` (or a
`-bothostkey`), and run one `WinBoloBotHost` there that names them all in
`--servers`. Only that program then runs bots on the computer: at most its
`--slots` for all the servers together, or its `--slots-max` when the
servers have dynamic slots.

- No bot brain is built in the server's process, and the server starts no
  Bot Host child. A `WinBoloBotHost` program can join by any of
  `-bothosts`, `-bothostkey` and `-botpool`. A player's own Bot Host on the
  server's computer still gets 0 slots, as without the option.
- It is `-botcapacity 0`: no CPU speed test, the lobby's Server max bots
  locked at 0, and dynamic slots never raise the server's limit
  (`-botcapacity-max` above 0 is set to 0, with a note). The server stops
  at start with an error when `-botcapacity` or `-maxbots` above 0 is given
  with it.
- A lobby Add Bot when no Bot Host would take the bot is refused, and no
  seat is taken; the lobby says "no Bot Host has room for another bot, and
  this server runs no bots itself". The room is counted as the placement
  places: a host that may run the lobby's brain with the lobby's AI
  setting (an official-only host's install must hold the brain, and a bot
  that sees the whole map goes to a player's computer only when it takes
  one), that does not sit out the game for late brain files, with its slots
  as the lobby fills them (with dynamic slots, the bots it may take past
  its chosen limit too). A host still getting the brain files counts. The
  bots already waiting for a host count against the room.
- `-bots` and scenario bots are not refused as an Add Bot is: they are
  added, wait for a Bot Host, and in a running game are dropped after
  `-bothostsonly-wait` seconds if none has taken them. On a server with no
  lobby (`-nolobby`) the game runs from the start, so each `-bots` bot that
  no Bot Host takes in its first `-bothostsonly-wait` seconds is dropped.
- A bot with no Bot Host waits as the bots of a lost child do (above): it
  keeps its seat and its tank, has no brain, and its tank brakes, until a
  Bot Host that may run it and has room takes it. `-bots`, scenario bots
  and a lobby Add Bot start that way, and so does a bot that leaves its
  host by any way: the host left or timed out, refused it or did not
  connect it, offers 0 slots (a player set Max bots 0), the server moved it
  for overruns, its connection ended or could not be registered, or the
  brain files changed. One whose connection could not be registered is
  offered again after 5 s.
- In the lobby a waiting bot waits with no limit. In a running game a bot
  that no Bot Host has taken after `-bothostsonly-wait` seconds (default 30)
  is dropped from the game, as a bot removed in the lobby is: it does not
  come back at the next game. The time starts when the bot begins to wait,
  or at the game start for a bot waiting then, and counts only a running
  game: not a pause of the game or of the AI players. A Bot Host that takes
  the bot ends its wait; if it comes back it waits from the start again.
  With `-bothostsonly-wait 0` a waiting bot is dropped at once in a running
  game. The console prints
  `[bothost] bot N "name" dropped: no Bot Host took it within S s and -bothostsonly is set (<reason>)`
  and the players see "name left the game: no Bot Host can run it, and this
  server runs no bots itself." A scenario's own bot seat goes back to an
  empty seat the scenario fills again.
- The console prints a line when the number of bots waiting for a Bot Host
  changes, and one line at start with the wait time. When no Bot Host can
  join at all (`-noplayerbothosts` and no `-bothostkey`, `-bothosts` or
  `-botpool`), the server prints a warning at start.

### The even spread and lag

With `-bothost-spread-even` the server spreads its bots over its own process
and the Bot Hosts so that each is about equally full. The lag to each host
also counts. R is `-bothost-lag-ref-ms` and L is `-bothost-lag-max-ms`.

- A host's score is (bots + 1) / effective slots x (1 + lag / R). A host
  with `-bothost-small-slots` slots or fewer counts `-bothost-small-bias`
  slots fewer. A new bot goes to the lowest score. The lag is the server's
  round trip to the host's player (a player's own host) or to the host,
  smoothed over about 10 s. The server's own process has lag 0. A lag not
  known counts R.
- A host with more lag than L takes no new bots while a host with lag L or
  less has room.
- A bot moves to another place only when its score there is at least 33%
  lower than its score now, so small changes in lag move no bots.
- R = 0 turns all the lag rules off. L = 0: no ceiling.

## Bot overruns on a host

The server also watches how often each host's bots overrun their think
time. The server's own process counts as a host too. Each option's value and
default is in [SERVER_OPTIONS.md](SERVER_OPTIONS.md#bot-hosts); below, P is
`-bothost-overrun-pct`, E is `-bothost-overrun-emergency-pct`, G is
`-bothost-overrun-gain`, Y is `-bothost-overrun-stay-secs`, F is
`-bothost-overrun-stay-factor`, W is `-bothost-overrun-window-secs`, T is
`-bothost-overrun-step-secs`, S is `-bothost-overrun-step-min-secs` and H is
`-bothost-free-history-secs`.

- Once a second each host is probed: its bots' new overruns and new thinks.
  A Bot Host counts a think as an overrun when it takes more than 1.5 times
  the per-bot target. A bot's bind (its connection joining and loading the
  map), a brain build and a bot's first think slow the whole host for a
  moment, for the bots of every server on it, so a Bot Host counts no
  overrun from the start of such a setup until 2 s after the last one. A
  bind is a setup for its first 5 s only: a connection that does not join
  is cleared after 30 s, and overruns are counted while it waits. A server
  is then not charged a bad reading for another server's setup on a host
  they share. Steady load is no setup: a player's computer whose game
  stalls its bots still has overruns and bad readings, and gets no more
  bots. The host's rate is the sum of its overruns over the sum of its
  thinks in the last W seconds. The rate is known only when the host had
  bots in each second of a full window. A host with no bots has no rate.
- When a host's rate is over P%, one bot may move to a better host. For a
  bot with m overrun moves in this game, a normal move needs all of these:
  the target's rate is known and below P% (or the target has no bots: a
  trial); the target's rate is at most the source rate x G^(m+1); the bot
  stayed at least Y x F^(m-1) seconds since its last overrun move (no stay
  rule while m = 0); and the target passes its free CPU check and has room.
- At a rate of E% or more the emergency rule applies: the target must be
  below P%, or at most half the source rate, or have no bots. The gain and
  stay rules do not apply. The free CPU check and room still do.
- Of the bots, the one with the fewest overrun moves goes first, then the
  one that stayed longest. The target is the one with the lowest rate, then
  the lowest lag, then the most slots. A target with no bots comes after
  every target with a rate. Lag only breaks ties: the lag ceiling does not
  stop an overrun move.
- A move adds 1 to m. A forced fall-back (a Bot Host left or failed) does
  not.
- After a move the source host's limit becomes its bot count minus 1, never
  more than the limit it had: a place that runs more bots than its limit
  (the server with `-botcapacity 0` running bots no host has room for) keeps
  its limit. A bot that carries a pillbox or has its builder out does not
  move. The probes start again after each move.
- The wait between two moves off one host scales with how far its rate is
  over P: the severity is rate / P, and the wait is T / severity, never
  below S and never above T. With T = 30, S = 5 and P = 0.5: 0.5% waits
  30 s, 1% 15 s, 2.5% 6 s, 3% or more 5 s. After a move (or a raise) the
  rate is known from the probes since that change once there are S of them
  with at least 250 thinks (5 s of one bot), so a short wait judges on a
  short window. At a game start the first rate still needs a full window.
  S at or above T gives a fixed step of T seconds and a full window after
  each move.
- When every other host is about as bad, no bot moves. The console says
  "no better host" at most once each T seconds per host.
- The server stays the last fall-back. A lowered server limit only moves
  bots off when another host has room.
- Each Bot Host reads the free CPU of its whole computer every 5 s and sends
  only the percent. The server reads its own. The server keeps H seconds of
  readings per host: free %, bot count, and clean or bad (bad: the overrun
  rate of those seconds is over P%).
- Each new bot on a host also needs free CPU room: a host may take its
  first bot; after that a new reading must count the newest bot before the
  next one goes there. A bot that would take the predicted free CPU under
  the host's CPU reserve does not go there. With no free CPU data only the
  slots count.
- A raise (at most one each T seconds) gives a lowered limit back:
  - With dynamic slots (`-bothost-dynamic-slots 1`, the default): the
    window has no overruns over P%; the free CPU and one bot's cost are
    known; one more bot keeps the free CPU above the reserve; the host's lag
    is at most `-bothost-raise-lag-max-ms`; and no step down came within
    `-bothost-raise-after-cut-secs`. The limit then goes up by as many bots
    as keep the reserve, at most `-bothost-raise-step`. With
    `-bothost-carry-limit 1` the limit carries into the next game.
  - With `-bothost-dynamic-slots 0`: the limit goes up by 1 when the rate is
    not over P%; one bot's cost (the host's bot CPU / its bots) is known; a
    clean reading had free CPU at or below the predicted free CPU (the free
    CPU average minus one bot's cost); and the predicted free CPU is above
    the free CPU of every bad reading. With no free CPU data there is no
    raise. A lowered limit lasts one game: a new game clears it.
- The game bot limit counts each host's live limit.
- `-record-bothost-data` writes each probe, each reading and each decision
  with its numbers into the game log (.wbv). A game hosted from the client
  uses the "Record Bot Host Data" setting in the [SETTINGS] section of the
  preferences file. The Log Viewer shows them in its Bot Hosts window.
- The console shows each step with the host, the overrun rate, the new
  limit and the free CPU numbers.

## No bot moves during a game

`-bothost-nomove` is for brain-debug games: each bot stays on one computer
for the whole game.

- At start the server prints "Bot moves during the game are off
  (-bothost-nomove)".
- In the lobby the placement works as without the option: the spread, the
  free CPU check, listed Bot Hosts (`-bothosts`) and the players' hosts.
- While the game runs, a bot is placed once. A bot there at the game start,
  or one added during the game, may go from the server to a host only in
  its first 10 s, and only when it was not on a host before in this game. No
  bot moves after that: no spread move, no lag move and no overrun move.
- A fall-back still happens. A bot whose host leaves, times out, loses the
  bot's connection, changes its brain files or offers fewer slots (a player
  who sets Max bots to 0, for example) goes back to the server and stays
  there.
- The probes and the free CPU readings still run, and `-record-bothost-data`
  still records them. When the overrun check would move a bot, the console
  says "would move (moves off)" with the numbers, and the game log gets a
  "would move" decision. The Log Viewer shows it as a marker.
- The next lobby (or the next game) places normally again.

## Game bot limit and Bot Hosts on one computer

The lobby's game bot limit is the server's bot slots plus the slots of each
Bot Host that runs bots ([Add Bot in the lobby](#add-bot-in-the-lobby)
says what Add Bot does past it). A host that offers 0 slots, a host that
does not yet hold all of the server's brain files, and a host on the same
computer as the server or as another counted host count 0. The server's own
Bot Host child runs on the server's own slots.

- The server finds hosts on one computer in two ways:
  - The address: a loopback address (127.x.x.x), or one of the server's own
    interface addresses. A shared public address is never proof.
  - The machine token: each computer has a random 32-byte id file,
    `machine_id` (Windows `C:\ProgramData\WinBolo`, macOS
    `/Users/Shared/WinBolo`, Linux `/var/lib/winbolo` when writable, else
    the user data folder; `WINBOLO_MACHINE_ID_DIR` sets another folder).
    For each lobby, each game and each host join, the server sends a new
    16-byte salt. Each host answers SHA-256(id || salt). The id never leaves
    the computer. A host answers each salt once only (it keeps the last 64
    in `machine_salts`, beside the id), and at most one a second. Two salts
    go out at least 1.5 s apart: one asked for sooner (a second host joins
    at once) waits, and a host that joined meanwhile gets no bot until it
    has answered. No answer in 5 s counts as another computer.
- A player's own host on the server's computer gets 0 slots. A
  `WinBoloBotHost` program there keeps its slots. Of hosts on one other computer, the first-joined
  host that offers slots keeps them, and the others get 0. When it leaves,
  the next one takes over.
- A host that joins gets no bot until its group is known: at once when its
  address or token shows the server's computer, else when all hosts answer
  or the 5 s wait ends.
- The lobby row says "<name>: same computer as the server (0 slots)" or
  "<name>: same computer as <other> (0 slots)".
- The server console prints one line per group, with each member and how
  it was found, and a "game bot limit:" line when the limit changes.

## Bot Host slot limits

The slots a Bot Host offers can only be lowered from the server's side:

- A player's own host: the lobby's Max bots box on that player's row. Only
  that player can change it. 0 runs no bot on that computer.
- A `WinBoloBotHost` program: its own `--slots` and `--slots-max`. Players
  cannot change it from the lobby.
- `-bothost-slots <name>=N` on the server (once per host; several are
  allowed) lowers the host with that listed name or player name to at most
  N. It locks that host's slots, and the server refuses a change. Bad input
  prints "-bothost-slots: <reason>; ignored".
- The placement, the free CPU check, the overrun check and the game bot
  limit use the lower number. During a game a lower number moves only bots
  that may move, and none with `-bothost-nomove`.
- `WinBoloHeadless` has `--bothost-slots N` (see above).
