# Bot Hosts

A Bot Host runs some of a server's bots outside the server's own process.
The server sends each bot's game state to the Bot Host, the bot's Lua brain
thinks there, and the Bot Host sends the bot's keys back. There are three
kinds:

- the `WinBoloBotHost` program, run by a server owner on another computer
  (or the same one) and listed in the server's `-bothosts`;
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
| `--servers <list>` | `ADDR[:PORT],...`, `@file` or a file name | none (required) | The servers this host offers its slots to. A file has one entry per line, with `#` comments. The port is the server's game port (default `27500`). |
| `--listen <port>` | `1` to `65535` | `27510` | The UDP port for the servers' queries and invites. List it in the server's `-bothosts`. |
| `--slots <N>` | `1` to `16` | `4` | The most bots this host runs, for all servers together. With a server that has dynamic slots, the bots it starts a game with. |
| `--slots-max <N>` | `1` to `16` | `--slots` or logical CPUs - 1, the larger | With dynamic slots, the most bots the server may raise this host to. Never less than `--slots`. |
| `--cpu-reserve <P>` | `0` to `100` | `25` | The free CPU percent this host tries to keep: the server gives it no raise and no new bot that would take it under P. The bots may still push the CPU past it when no other place has room. |
| `--keel` | none | off | `--slots-max` equal to `--slots` and `--cpu-reserve 0` (fixed slots). An option given as well still counts. |
| `--threads <N>` | number | one per CPU core | Brain threads. A number below 0 counts as `0`, the default. |
| `--key <key>` | up to 64 characters | none | The servers' `-bothostkey`, when they have one. |
| `--name <name>` | text | `Bot Host` | The name server owners and players see. |
| `--cachedir <dir>` | folder | `bothost_cache` next to the program | Where the servers' brain files are kept. |
| `--record-min-free-gb <N>` | number | `50` | Records the bots of a `-brain-debug` server only while the cache's disk has N GB free. |
| `--budget-legacy <on\|off>` | `on`, `off`, `1`, `0` | `off` | `on`: the old think budget, where the recorder's work and the server's 6 ms reserve come off each bot's budget. |
| `--help`, `-h` | none | | Prints the options and exits. |

`--server` and `--port` are gone: the program stops with a message that
names `--servers`.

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

Test modes, for the unit tests, run no host:

| Option | Value | What it does |
|---|---|---|
| `--test-alloc-mb <N>` | MiB | Takes N MiB of memory in pieces: `alloc ok` (exit 0) or `alloc failed at M` (exit 4). |
| `--test-sleep-ms <N>` | ms | Waits N ms, then exits 0. |
| `--test-read <path>` | file | Reads a file: `read ok` (exit 0) or `read denied`. |
| `--test-write <path>` | file | Writes a file: `write ok` (exit 0) or `write denied`. |
| `--test-net <ip> <port>` | address, port | Sends a datagram with a socket of its own: `net sent` (exit 0) or `net denied`. |
| `--test-relay <ip> <port>` | address, port | Sends `ping` through the relay and waits for `pong`: `relay ok` (exit 0) or `relay none`. |
| `--test-salt` | none | Reads `ask <salt>` lines until `end`. For each it writes `saltask <salt>` and reads the next line as the game's `saltanswer`. |
| `--test-seccomp` | none | Linux: tries the calls the seccomp filter must refuse and prints one line for each. Elsewhere prints `seccomp none`. |

A refused test exits with code 6.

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

These two options are for tests of a player who changes Max slots during
a game.

| Option | Value | Default | What it does |
|---|---|---|---|
| `--bothost-max-zero-at-tick <N>` | game tick | not set | At game tick N, sets this computer's Max slots to 0. The server takes this computer's bots back. |
| `--bothost-max-auto-at-tick <N>` | game tick | not set | At game tick N, sets Max slots to the brain's answer again. This computer offers its slots again. |

## The WinBolo client's command line

| Option | Value | Default | What it does |
|---|---|---|---|
| `-bothost-record` | none | off | Lets this computer's Bot Host record the brains of the bots it runs, for a `-brain-debug` server to fetch. Without it nothing is recorded on a player's computer, whatever the server asks. `--bothost-record` is read the same. |

## The client's [BOT HOST] keys

The `WinBolo` client reads these keys from the `[BOT HOST]` section of its
config file once, when it starts.

| Key | Value | Default | What it does |
|---|---|---|---|
| `Run As Child Process` | `Yes`, `No` | `Yes` | `No` (or `0`): the Bot Host runs on a thread of the game, not as a `WinBoloBotHost` child process. |
| `Child Memory Limit MiB` | number | `4096` | The child's memory limit. `0`: none. A number that cannot be read, or below 0, gives the default. |
| `Child CPU Limit Percent` | `0` to `100` | `75` | The child's CPU cap, as a percent of the whole computer. `0` or `100`: none. A number above 100 counts as 100. Windows only. |
| `Child File Sandbox` | `Yes`, `No` | `Yes` | `No` (or `0`): the child runs with no file sandbox and with its own network. With `Yes`, when the sandbox cannot start this computer runs no bots. |

A player's child that cannot start, or that ends by itself too often, means
the player's computer takes no bots for that game. The game does not run
the server's brains in its own process in its place, because the brain code
is the server's, not the player's. Only `Run As Child Process` = `No` and
`Child File Sandbox` = `No` (or the two `WinBoloHeadless` options) run
brains with no operating system sandbox.

## The operating system sandbox and limits

| System | Limits | File sandbox |
|---|---|---|
| Windows | A job object: one process only, a memory limit and a CPU rate cap. The child starts at below normal priority with no console window. | An AppContainer with no capabilities, given read or write on the folders it needs. |
| Linux | `RLIMIT_AS`, nice +10, and the child is killed when its parent ends. | Landlock (read on the folders it needs, read and write on the cache folder), no new privileges, and a seccomp filter that refuses `socket()`, `io_uring`, `ptrace` and signals to other programs. Without Landlock the child does not start. |
| macOS | `RLIMIT_AS` (macOS does not apply it well), nice +10. | A sandbox profile of the same folders and no network, entered at the start of the child. |

On every system the child ends when its stdin pipe from the game closes.

## Environment variables

| Variable | Read by | What it does |
|---|---|---|
| `WINBOLO_DS_TICK_STATS` | `WinBoloDS` | Any value other than empty or `0`: the server times each running tick and its wait for the moves of its Bot Host child, and prints the mean, the 95th percentile and the longest at the end. A test aid, to compare the child with `-bots-in-process`. |
| `WINBOLO_BOTHOST_CHILD_LOG` | `WinBolo`, `WinBoloHeadless`, `WinBoloDS` | The file the Bot Host child writes its log to. Without it a player's child writes `bothost-child.log` in the WinBolo per-user folder (the three runs before it are kept as `.1`, `.2` and `.3`), and the server's child writes `bothost-ds-child.log` in the same folder. Neither log is in a cache folder, which the child may write. |
| `WINBOLO_BOTHOST_INSTALL_DIR` | `WinBoloBotHost`, and the parent of a child | The host's own brain folder, which it reads brains from and never writes. `none`: no install folder. Without it the host uses `Brains` or `brains` next to its program. For a sandboxed child, the parent also lets the child read this folder. |
