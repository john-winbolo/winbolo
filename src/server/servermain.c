/*
 * $Id$
 *
 * Copyright (c) 1998-2026 John Morrison.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */


#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../winbolonet/http.h"

#ifdef _WIN32
  #include <WinSock2.h>
  #include <shellapi.h>   /* CommandLineToArgvW - -name / -desc as UTF-8 */
  #include <process.h>
  #define getpid _getpid
#else
  #include <sys/time.h>
  #include <sys/types.h>
  #include <unistd.h>
  #include <signal.h>
  #include <errno.h>
  #include <SDL3/SDL.h>
  #define USING_SDL
#endif

#include "everard_map.h"

#include "bolo_rand.h"
#include "debug_file_output.h"
#include "geolookup.h"
#include "global.h"
#include "gametype.h"
#include "threads.h"
#include "../winbolonet/winbolonet_core.h"
#include "../winbolonet/winbolonet_server.h"
#include "server_sim.h"
#include "server_sim_lifecycle.h"
#include "server_sim_join.h"      /* serverSimRepickAllLobbyStarts — after -allybots / -teams move the bots */
#include "mapgen.h"
#include "log.h"
#include "transport_udp.h"
#include "bot_host_machine.h"   /* botHostDynamicForRun, the flags */
#include "bot_host_pool.h"      /* the bot pool options */
#include "transport_udp_server_internal.h"  /* infoReplyServerDescRoom */
#include "net_impair.h"   /* WB_ENABLE_NETIMPAIR master switch */
#include "bot_manager.h"
#include "brain_list.h"  /* BrainModes, brainListLoadModesForPath — -mode */
#include "bot_worker_pool.h"
#include "lobby_bot_pools.h"
#include "brain_record.h"
#include "../gui/sdl3/luabrainshandler.h"  /* luaBrainsSetProfile — shared with BrainTest */
#include "server_dedicated_log.h"
#include "server_lifecycle.h"
#include "../common/sentry_integration.h"
#include "../common/wb_log.h"
#include "../common/prefs.h"
#include "../headless/cmd_stdin.h"
#include "server_console.h"
#include "server_memreport.h"
#include "server_args.h"        /* the -mod flags and -setting */
#include "wire_limits.h"
#include "../scenario/scenario_host.h"
#include "../scenario/scenario_pack.h"
#include "../scenario_io/scenario_package.h"
#include "../scenario/scenario_validate.h"
#include "cJSON.h"
#include "cpu_speed_test.h"
#include "cpu_speed_store.h"
#include "cpu_speed_capacity.h"
#include "server_bot_capacity.h" /* the host bot capacity - -botcapacity */
#include "ds_bot_child.h"   /* the bots in a sandboxed child Bot Host */
#include "brain_capacity.h"
#include "brain_list_internal.h" /* brainListScan - -cputest's brain answers */

/* Constants previously from backend.h */
#define GAME_TICK_LENGTH 10
#ifndef GAME_NUMGAMETICKS_SEC
#define GAME_NUMGAMETICKS_SEC (1000 / 20)
#endif

/* From servermessages.c — called directly now instead of through servercore wrappers */
void serverMessageSetQuietMode(ServerSim *sim, bool modeOn);
void serverMessagesSetLogFile(ServerSim *sim, char *logFile);
void serverMessageConsoleMessage(ServerSim *sim, char *msg);

#ifndef _AITYPE_ENUM
#define _AITYPE_ENUM
typedef enum {
  aiNone,
  aiYes,
  aiYesAdvantage,
  aiFull
} aiType;
#endif

#ifndef MAX_PATH
	#define MAX_PATH 512
#endif


#include <ctype.h>
#include <time.h>

DWORD oldTick;     /* Number of ticks passed */
bool isQuiet = FALSE;
bool isNoInput = FALSE;
/* -asap: run game ticks back-to-back instead of one per SERVER_TICK_LENGTH of
 * wall clock. Nothing in a tick needs real time to pass between ticks --
 * botManagerTick joins the worker pool inside the tick -- so the only thing
 * the 20 ms timer buys a headless measurement run is wall-clock waiting.
 * Read from the tick loop and from the command loops (which shorten their
 * sleeps so they don't pace the game); set once, before any thread starts. */
bool isAsap = FALSE;
unsigned int serverTimerGameID = 1;
/* The dedicated-server replay-log state (former fileName/isLogging/
 * dontSendLog globals) is now private to server_dedicated_log.c. This TU
 * drives it via serverDedicatedLogInstall() and reads it back for the
 * teardown upload via serverDedicatedLogIsActive()/CurrentFile(). */

bool statusFile = FALSE;

time_t ticks = 0;

static ServerSim *serverSim = NULL;
static ScenarioHost *scenarioHost = NULL;

/* -finaljson destination: "" = disabled, "-" = stdout, else a file path.
 * When set, a single global game-state snapshot is written once the game
 * reaches a terminal game-over (as -ticks produces). See serverEmitFinalJson. */
static char optFinalJson[512] = "";

/* -snapjson / -snapinterval: periodic JSONL time series of the same global
 * snapshot -finaljson writes once. optSnapJson is the destination ("" =
 * disabled, "-" = stdout, else a file path opened in append mode so each
 * snapshot is one line); optSnapInterval is the period in running ticks
 * (0 = disabled). Both must be set for anything to be emitted. */
static char optSnapJson[512] = "";
static int32_t optSnapInterval = 0;

/* Shutdown handshake for the game-tick timer.
 *
 * serverGameTimer runs on a separate thread (Win32 multimedia timer or the
 * SDL timer thread). Neither timeKillEvent nor SDL_RemoveTimer joins an
 * in-flight callback, so without this a tick can still be running
 * serverInstanceTick -> serverSimBotTick -> brain think on bot lua_States
 * while the main thread frees them in serverInstanceShutdown — the
 * production shutdown use-after-free (SIGSEGV in luaH_getint).
 *
 * g_serverShuttingDown is raised first so the callback bails (and its
 * catch-up loop stops re-entering ticks); g_serverTickLock is held for the
 * whole callback body, so the shutdown path can acquire it to block until
 * any in-flight tick has fully drained. See serverQuiesceGameTimer. */
static SDL_AtomicInt g_serverShuttingDown;
static SDL_Mutex    *g_serverTickLock = NULL;

/* Tracker settings (set from command-line args, read by timer) */
static char  sTrackerAddr[FILENAME_MAX] = "";
static unsigned short sTrackerPort = 0;
static bool  sTrackerUse = FALSE;
/* The bot pool options, checked before anything is set up. */
static BotPoolServerOpts sBotPoolOpts;

#define WIND_CLASSNAME "WinBoloServ"
#define WIND_TITLE "WinBoloServ"

/* There are 60 seconds in a minute */
#define NUM_SECONDS 60 


typedef enum {
  alarmNone,
  alarmInterrupt,
  alarmLock,
  alarmUnlock
} alarmType;


alarmType alarmRaised;

#ifdef _WIN32
/* Signal handler for Windows console */
BOOL WINAPI consoleCtrlHandler(DWORD ctrlType) {
  switch (ctrlType) {
  case CTRL_C_EVENT:
  case CTRL_BREAK_EVENT:
  case CTRL_CLOSE_EVENT:
    alarmRaised = alarmInterrupt;
    return TRUE;
  default:
    return FALSE;
  }
}
#else
/* Signal handler for linux */
void
catch_alarm (int sig)
{
  switch (sig) {
  case SIGINT:
    alarmRaised = alarmInterrupt;
    break;
  case SIGUSR1:
    alarmRaised = alarmLock;
    break;
  case SIGUSR2:
    alarmRaised = alarmUnlock;
    break;
  }
}
#endif


/* The console command set itself lives in server_console.c, which parses a
 * line and calls back through ServerConsoleOps for anything that touches
 * the server. These are those callbacks: each takes the sim mutex for the
 * whole of its work, exactly as the command bodies did when they were
 * inline here. */

static void consoleOpSetLock(bool locked) {
  threadsWaitForMutex();
  transportUdpServerSetLock(serverSim, locked);
  threadsReleaseMutex();
}

static void consoleOpInfo(void) {
  threadsWaitForMutex();
  serverSimInformation(serverSim, transportUdpServerGetLock());
  threadsReleaseMutex();
}

static bool consoleOpSaveMap(const char *path) {
  bool saved;

  threadsWaitForMutex();
  transportUdpServerSendServerMessage("Server Admin saved map file.");
  saved = serverSimSaveMap(serverSim, (char *) path);
  if (saved) {
    logAddEvent(log_SaveMap, 0, 0, 0, 0, 0, NULL);
  }
  threadsReleaseMutex();
  return saved;
}

static void consoleOpSay(const char *text) {
  transportUdpServerSendServerMessage(text);
}

static void consoleOpLogSay(const char *pstr) {
  logAddEvent(log_MessageServer, 0, 0, 0, 0, 0, (char *) pstr);
}

static void consoleOpStatus(void) {
  transportUdpServerPrintStatus(statusFile);
}

static void consoleOpKick(const char *name) {
  threadsWaitForMutex();
  transportUdpServerKickPlayer(serverSim, name);
  threadsReleaseMutex();
}

static bool consoleOpSetHost(const char *name) {
  bool hostSet;

  threadsWaitForMutex();
  hostSet = transportUdpServerSetHostByName(serverSim, name);
  threadsReleaseMutex();
  return hostSet;
}

static bool consoleOpReloadScenario(char *msg, size_t msgLen) {
  char err[512];
  bool ok;

  if (scenarioHost == NULL) {
    snprintf(msg, msgLen, "No scenario is attached to this map");
    return false;
  }

  /* Under the mutex like every other console command: the bytes this
     replaces are what the round-start callback reads. */
  threadsWaitForMutex();
  ok = scenarioHostReload(scenarioHost, err, sizeof(err));
  threadsReleaseMutex();

  if (!ok) {
    snprintf(msg, msgLen, "%s", err);
    return false;
  }
  snprintf(msg, msgLen,
           "Scenario '%s': %s re-read. The new settings take effect at the "
           "next round; the round in progress keeps the ones it started with.",
           scenarioHostName(scenarioHost),
           scenarioHostScriptPath(scenarioHost));
  return true;
}

/* mem / memdeep: the report reads the bots' lua_States, which only the tick
   thread may touch, so the console only asks and the next tick answers. */
static void consoleOpMemReport(bool deep) {
  serverMemReportRequest(deep);
}

/* pausebots / resumebots / pausegame / resumegame and the status line. The
   pause state is the sim's, so both take the mutex for the whole call. */
static void consoleOpSetPause(int target, bool paused, char *msg, size_t msgLen) {
  SimPauseTarget t = (target == 1) ? SIM_PAUSE_GAME : SIM_PAUSE_BOTS;
  threadsWaitForMutex();
  bool changed = serverSimSetManualPause(serverSim, t, paused,
                                         SIM_PAUSE_WHO_CONSOLE);
  /* resumegame also ends a player's pause: its countdown starts. */
  bool countdown = (t == SIM_PAUSE_GAME && !paused) &&
                   serverSimConsoleEndPlayerPause(serverSim);
  /* Read under the same lock: a game that waits for a human player stays
     paused after its manual pause ends. */
  bool stillWaiting = serverSimIsPausedForEmpty(serverSim);
  threadsReleaseMutex();
  const char *what = (t == SIM_PAUSE_GAME) ? "game" : "AI players";
  if (paused) {
    snprintf(msg, msgLen, changed ? "Manual pause of the %s is on."
                                  : "The %s already had a manual pause.", what);
  } else if (countdown) {
    snprintf(msg, msgLen, "%sThe player's pause ends: the game resumes in "
                          "%d seconds.",
             changed ? "Manual pause of the game is off. " : "",
             SIM_TIMEOUT_COUNTDOWN_SECONDS);
  } else if (!changed) {
    snprintf(msg, msgLen, "The %s had no manual pause.", what);
  } else if (t == SIM_PAUSE_GAME && stillWaiting) {
    snprintf(msg, msgLen, "Manual pause of the game is off. The game stays "
                          "paused until a human player joins.");
  } else {
    snprintf(msg, msgLen, "Manual pause of the %s is off.", what);
  }
}

static void consoleOpPauseStatus(char *msg, size_t msgLen) {
  threadsWaitForMutex();
  serverSimFormatPauseStatus(serverSim, msg, msgLen);
  threadsReleaseMutex();
}

/* bot <n> difficulty|brain <value>: the same changes the lobby's bot popup
   makes. A brain change is applied now (an in-process bot reloads at once,
   a Bot Host seat's host is told); a difficulty change reaches the brain at
   the next round start, as it does from the lobby. */
static bool consoleOpBotSet(int player, const char *what, const char *value,
                            char *msg, size_t msgLen) {
  bool ok = false;
  threadsWaitForMutex();
  if (player < 0 || player >= MAX_TANKS ||
      !serverSimIsBot(serverSim, (BYTE)player)) {
    snprintf(msg, msgLen, "Player %d is not a bot", player);
  } else if (strcmp(what, "difficulty") == 0) {
    uint8_t level;
    const LobbyBotConfig *bc = serverSimGetBotConfig(serverSim, (BYTE)player);
    if (!botDifficultyFromName(value, &level) || bc == NULL) {
      snprintf(msg, msgLen, "Unknown difficulty '%s'", value);
    } else {
      serverSimSetBotConfig(serverSim, (BYTE)player, bc->mode, level,
                            bc->personality, NULL);
      snprintf(msg, msgLen, "Bot %d difficulty is now %s", player,
               botDifficultyName(level));
      ok = true;
    }
  } else if (strcmp(what, "brain") == 0) {
    char *end = NULL;
    long idx = strtol(value, &end, 10);
    const char *path = (end != value && idx >= 0 && idx < 255)
        ? serverSimGetBrainPathForIdx(serverSim, (uint8_t)idx) : NULL;
    if (path == NULL) {
      snprintf(msg, msgLen, "No brain at index '%s'", value);
    } else {
      serverSimSwitchBotBrain(serverSim, (BYTE)player, (uint8_t)idx);
      snprintf(msg, msgLen, "Bot %d brain is now %s", player, path);
      ok = true;
    }
  } else {
    snprintf(msg, msgLen, "Unknown bot setting '%s'", what);
  }
  threadsReleaseMutex();
  return ok;
}

/* One argument of a console line: a word, or a "quoted" run. Returns the
   rest of the line after it, or NULL when there is no argument. */
static const char *consoleNextArg(const char *p, char *out, size_t outSz) {
  size_t n = 0;
  char end = ' ';
  while (*p == ' ' || *p == '\t') p++;
  if (*p == '\0' || *p == '\n' || *p == '\r') return NULL;
  if (*p == '"') {
    end = '"';
    p++;
  }
  while (*p != '\0' && *p != '\n' && *p != '\r' && *p != end &&
         (end == '"' || *p != '\t')) {
    if (n + 1 < outSz) out[n++] = *p;
    p++;
  }
  out[n] = '\0';
  if (*p == '"') p++;
  return p;
}

/* cleardebug / brainmerge <session dir> <host dir>. cleardebug runs under
   the mutex (it reads the Bot Host table and tells the hosts). A merge
   takes the mutex only for its short reads of the recorder's state; the
   merge and the gzip run without it, so the game goes on. */
static bool consoleOpDebugCmd(const char *line, char *msg, size_t msgLen) {
  bool ok;
  if (SDL_strncasecmp(line, "cleardebug", 10) == 0) {
    threadsWaitForMutex();
    ok = transportUdpServerClearDebug(msg, msgLen);
    threadsReleaseMutex();
    return ok;
  }
  {
    char sessionDir[FILENAME_MAX];
    char hostDir[FILENAME_MAX];
    const char *p = line + 10;   /* after "brainmerge" */
    sessionDir[0] = '\0';
    hostDir[0] = '\0';
    p = consoleNextArg(p, sessionDir, sizeof(sessionDir));
    if (p != NULL) (void)consoleNextArg(p, hostDir, sizeof(hostDir));
    return transportUdpServerBrainMerge(sessionDir, hostDir, msg, msgLen);
  }
}

/* Positional, and the struct's own comment says why the newest entry goes
   last rather than beside a relative. */
static const ServerConsoleOps serverConsoleOps = {
  consoleOpSetLock,
  consoleOpInfo,
  consoleOpSaveMap,
  consoleOpSay,
  consoleOpLogSay,
  consoleOpStatus,
  consoleOpKick,
  consoleOpSetHost,
  consoleOpReloadScenario,
  consoleOpMemReport,
  consoleOpSetPause,
  consoleOpPauseStatus,
  consoleOpBotSet,
  consoleOpDebugCmd
};


#ifdef _WIN32

/* Background thread that reads lines from stdin so the main loop never blocks */
static volatile int stdinLineReady = 0;
static char stdinLine[256];

static DWORD WINAPI stdinReaderThread(LPVOID param) {
	(void)param;
	while (1) {
		if (fgets(stdinLine, sizeof(stdinLine), stdin) != NULL) {
			stdinLineReady = 1;
			/* Wait for main thread to consume the line */
			while (stdinLineReady) {
				Sleep(50);
			}
		} else {
			break;
		}
	}
	return 0;
}

void processKeys(bool isQuiet) {
	char keyBuff[256] = "\0";
	char saveBuff[256] = "\0";

	if (isQuiet == TRUE || isNoInput == TRUE) {
		while (!serverSimIsTerminalGameOver(serverSim)) {
			if (alarmRaised == alarmInterrupt) {
				break;
			}
			/* Under -asap the whole game can finish inside one of these
			 * sleeps, so poll fast enough not to add a second to the run. */
			Sleep(isAsap ? 1 : 1000);
		}
	} else {
		/* Start background thread to read stdin */
		HANDLE hThread = CreateThread(NULL, 0, stdinReaderThread, NULL, 0, NULL);
		if (hThread) {
			CloseHandle(hThread);
		}

		while (strncmp(keyBuff, "quit", 4) != 0 && !serverSimIsTerminalGameOver(serverSim)) {
			if (alarmRaised == alarmInterrupt) {
				strcpy(keyBuff, "quit");
				continue;
			}
			/* Check if the reader thread has a line ready */
			if (stdinLineReady) {
				strcpy(keyBuff, stdinLine);
				strcpy(saveBuff, stdinLine);
				strlower(keyBuff);
				stdinLineReady = 0;

				serverConsoleDispatch(&serverConsoleOps, keyBuff, saveBuff);
			} else {
				Sleep(isAsap ? 1 : 100);
			}
		}

		closeDebugFile();
	}
}

#else
/* Linux */
void processKeys(bool isQuiet) {
  char keyBuff[SERVER_CONSOLE_LINE] = "\0";
  char saveBuff[SERVER_CONSOLE_LINE] = "\0";
  bool consoleOpen = TRUE;

  if (isQuiet == TRUE || isNoInput == TRUE) {
    while (!serverSimIsTerminalGameOver(serverSim)) {
      if (alarmRaised == alarmInterrupt) {
        break;
      } else if (alarmRaised == alarmLock) {
        threadsWaitForMutex();
        transportUdpServerSetLock(serverSim, TRUE);
        threadsReleaseMutex();
        alarmRaised = alarmNone;
      } else if (alarmRaised == alarmUnlock) {
        threadsWaitForMutex();
        transportUdpServerSetLock(serverSim, FALSE);
        threadsReleaseMutex();
        alarmRaised = alarmNone;
      }
      sleep(1);
    }
  } else {
    while (strncmp(keyBuff, "quit", 4) != 0 && !serverSimIsTerminalGameOver(serverSim)) {
      serverConsoleDispatch(&serverConsoleOps, keyBuff, saveBuff);

      if (consoleOpen == TRUE) {
        switch (serverConsoleReadLine(stdin, keyBuff, sizeof(keyBuff), 1)) {
        case SERVER_CONSOLE_READ_LINE:
          strcpy(saveBuff, keyBuff);
          strlower(keyBuff);
          break;
        case SERVER_CONSOLE_READ_EOF:
          /* stdin has ended — a server put in the background without
           * -noinput, or a closed pipe. select() then reports the
           * descriptor readable for ever and the read fails without
           * touching the buffer, so the loop used to re-run whatever
           * command it read last, flat out and with no delay. Stop
           * reading and idle the way the -noinput path does. */
          WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                          "Console input has closed - no further commands "
                          "will be read. Use quit or Ctrl-C to stop the "
                          "server.");
          consoleOpen = FALSE;
          saveBuff[0] = '\0';
          break;
        case SERVER_CONSOLE_READ_TIMEOUT:
          saveBuff[0] = '\0';
          break;
        }
      } else {
        /* Console closed: idle a second at a time, the way the read's
         * timeout does, and clear the line so a command left behind by a
         * signal below runs once and not once a second. */
        sleep(1);
        keyBuff[0] = '\0';
        saveBuff[0] = '\0';
      }

      if (alarmRaised == alarmInterrupt) {
        strcpy(keyBuff, "quit");
      } else if (alarmRaised == alarmLock) {
        strcpy(keyBuff, "lock");
        alarmRaised = alarmNone;
      } else if (alarmRaised == alarmUnlock) {
        strcpy(keyBuff, "unlock");
        alarmRaised = alarmNone;
      }
    }
  }
}

#endif

/*********************************************************
 * Scripted command dispatch (-cmd-stdin).
 *
 * Reads JSON-per-line commands from FILE and dispatches at
 * each command's tick (server-side serverSimGetTick). Used by
 * the centralize test harness to drive server-originated
 * events deterministically: start_game, reapply_alliances,
 * shutdown, exit. Client-originated ops (add_bot, set_team,
 * etc.) error out — those belong on WinBoloHeadless --cmd-stdin.
 *
 * Replaces processKeys when -cmd-stdin is supplied; the two
 * are mutually exclusive (so the stdin-reader thread on
 * Windows and the select() on Linux are not contested).
 *********************************************************/
static void processCmdStdin(CmdStdin *cs) {
    while (1) {
        if (alarmRaised == alarmInterrupt) break;
        if (serverSimIsTerminalGameOver(serverSim)) {
            break;
        }

        CmdLine cmd;
        if (!cmdStdinPeek(cs, &cmd)) {
            /* EOF — keep the server running until SIGINT or game-over
             * matches the processKeys quiet path. The scenario fixture
             * is expected to supply an explicit exit/shutdown op once
             * its goldens have been written. */
#ifdef _WIN32
            Sleep(isAsap ? 1 : 50);
#else
            SDL_Delay(isAsap ? 1 : 50);
#endif
            continue;
        }

        uint32_t serverTick = serverSimGetTick(serverSim);
        /* Without the pause rule of cmdStdinLineDue, a line queued for a
         * later tick would never come due in a paused game: a resume_game,
         * an exit or a shutdown would wait for ever. */
        if (!cmdStdinLineDue(cmd.tick, serverTick,
                             serverSimIsGamePaused(serverSim))) {
#ifdef _WIN32
            Sleep(isAsap ? 0 : 10);
#else
            SDL_Delay(isAsap ? 0 : 10);
#endif
            continue;
        }

        cmdStdinConsume(cs);
        bool keepGoing = true;
        threadsWaitForMutex();
        switch (cmd.op) {
            case CMD_OP_START_GAME:
                serverSimStartGame(serverSim);
                break;
            case CMD_OP_REAPPLY_ALLIANCES:
                serverSimReapplyTeamAlliances(serverSim);
                break;
            case CMD_OP_PAUSE_BOTS:
            case CMD_OP_RESUME_BOTS:
            case CMD_OP_PAUSE_GAME:
            case CMD_OP_RESUME_GAME: {
                SimPauseTarget t = (cmd.op == CMD_OP_PAUSE_GAME ||
                                    cmd.op == CMD_OP_RESUME_GAME)
                                       ? SIM_PAUSE_GAME : SIM_PAUSE_BOTS;
                bool on = (cmd.op == CMD_OP_PAUSE_BOTS ||
                           cmd.op == CMD_OP_PAUSE_GAME);
                (void)serverSimSetManualPause(serverSim, t, on,
                                              SIM_PAUSE_WHO_CONSOLE);
                /* As the console's resumegame: a player's pause ends too. */
                if (cmd.op == CMD_OP_RESUME_GAME) {
                    (void)serverSimConsoleEndPlayerPause(serverSim);
                }
                break;
            }
            case CMD_OP_PAUSE_STATUS: {
                char line[256];
                serverSimFormatPauseStatus(serverSim, line, sizeof(line));
                fprintf(stderr, "cmd-stdin: pause status: %s\n", line);
                break;
            }
            case CMD_OP_SHUTDOWN:
            case CMD_OP_EXIT:
                /* Both paths break the main loop. The cleanup code
                 * in main() runs serverInstanceShutdown which, via
                 * transportUdpServerStop, publishes
                 * CTRL_SERVER_SHUTDOWN to connected clients. */
                keepGoing = false;
                break;
            default:
                WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER,
                                 "cmd-stdin: line %d: op '%s' not valid in WinBoloDS mode",
                                 cmd.lineNumber, cmdOpName(cmd.op));
                threadsReleaseMutex();
                /* The child's thread ends first: the exit handler of the
                 * child client reads what that thread owns. */
                dsBotChildStop();
                exit(2);
        }
        threadsReleaseMutex();
        if (!keepGoing) break;
    }
}

/* One owed tick for serverTickCatchUp. Answering the shutdown flag here is
 * what used to be the `if (...) break;` at the top of the catch-up loop, so
 * g_serverShuttingDown stays private to this file. */
static bool serverTickStep(void *ctx) {
  (void)ctx;
  if (SDL_GetAtomicInt(&g_serverShuttingDown)) {
    return false;
  }
  serverInstanceTick(serverSim);
  serverMemReportPoll(serverSim);
  serverBotCapacityPoll(serverSim);
  return true;
}

/*********************************************************
*NAME:          serverGameTimer
*AUTHOR:        John Morrison
*CREATION DATE: 24/11/98
*LAST MODIFIED: 20/3/99
*PURPOSE:
* The Game Timer. If there are no events to prcess this
* routine is called. If the elapsed
*
*ARGUMENTS:
*
*********************************************************/
#ifdef _WIN32
void CALLBACK serverGameTimer(UINT uID, UINT uMsg, DWORD_PTR dwUser, DWORD_PTR dw1, DWORD_PTR dw2) {
  DWORD tick;
  tick = SDL_GetTicks();
#else
  Uint32 SDLCALL serverGameTimer(void *userdata, SDL_TimerID timerID, Uint32 interval) {
  (void)userdata; (void)timerID;
  DWORD tick;
  tick = SDL_GetTicks();
#endif

  /* Shutdown handshake: bail before touching the sim once teardown has
   * begun, and hold g_serverTickLock for the whole tick body so the
   * shutdown path can block on it until an in-flight tick fully drains.
   * The flag is re-checked after acquiring the lock (and inside the
   * catch-up loop) to cover the case where shutdown raced in between. */
  if (!SDL_GetAtomicInt(&g_serverShuttingDown) && g_serverTickLock != NULL) {
    SDL_LockMutex(g_serverTickLock);
    if (!SDL_GetAtomicInt(&g_serverShuttingDown) &&
        (tick - oldTick) > SERVER_TICK_LENGTH) {
      /* `ticks` is a time_t, so the burst counts into a uint32_t of its own
       * and is added on afterwards. Nothing reads the global mid-burst. */
      uint32_t ran = 0;
      (void)serverTickCatchUp(tick, &oldTick, &ran, serverTickStep, NULL);
      ticks += (time_t)ran;
    }
    SDL_UnlockMutex(g_serverTickLock);
  }
#ifdef USING_SDL
  return interval;
#endif
}

/* -asap tick driver: the serverGameTimer body with the elapsed-time gate
 * removed, on a thread of its own instead of the timer's. Same lock, same
 * shutdown handshake, same `ticks` counter -- so -ticks, -snapinterval and
 * -finaljson count exactly what they counted under the timer. */
static int SDLCALL serverAsapLoop(void *unused) {
  (void)unused;
  while (!SDL_GetAtomicInt(&g_serverShuttingDown) && g_serverTickLock != NULL) {
    SDL_LockMutex(g_serverTickLock);
    if (SDL_GetAtomicInt(&g_serverShuttingDown)) {
      SDL_UnlockMutex(g_serverTickLock);
      break;
    }
    serverInstanceTick(serverSim);
    serverMemReportPoll(serverSim);
    serverBotCapacityPoll(serverSim);
    ticks++;
    SDL_UnlockMutex(g_serverTickLock);
    /* The command loops (processKeys / processCmdStdin) and the shutdown
     * path both want g_serverTickLock or the global mutex; yield between
     * ticks so a "quit" is not starved on a single-core box. */
    SDL_Delay(0);
  }
  return 0;
}
static SDL_Thread *serverAsapThread = NULL;

/* Stop the game-tick timer and guarantee no tick callback is — or will be —
 * executing before the caller frees the sim / bot lua_States. timeKillEvent
 * and SDL_RemoveTimer only unschedule future callbacks; they do not join an
 * invocation already running on the timer thread. So we raise the shutdown
 * flag (serverGameTimer then bails and its catch-up loop stops re-entering
 * ticks), unschedule the timer, then take and release g_serverTickLock —
 * which the callback holds across its whole body — to block until any
 * in-flight tick has drained. Idempotent and safe to call once per exit
 * path. */
static void serverQuiesceGameTimer(void) {
  SDL_SetAtomicInt(&g_serverShuttingDown, 1);
  if (isAsap) {
    /* No timer was armed; join the tick thread instead. SDL_WaitThread is a
     * no-op on NULL, and the flag above makes the loop exit at its next
     * iteration boundary. */
    SDL_WaitThread(serverAsapThread, NULL);
    serverAsapThread = NULL;
  } else {
#ifdef _WIN32
    timeKillEvent(serverTimerGameID);
#else
    SDL_RemoveTimer(serverTimerGameID);
#endif
  }
  if (g_serverTickLock != NULL) {
    SDL_LockMutex(g_serverTickLock);
    SDL_UnlockMutex(g_serverTickLock);
  }
}

#define DEFAULT_TRACKER_ADDR "tracker.winbolo.com"
#define DEFAULT_TRACKER_PORT 50000

void printArgs() {
  fprintf(stderr, "Usage:\nWinBoloDS -map <Filename> -port <Port> -gametype <GameType> [options]\n\n");
  fprintf(stderr, "Map selection:\n");
  fprintf(stderr, "-map <File>   - Path and file name of the map file to open (-inbuilt can be\n");
  fprintf(stderr, "                used instead of -map to enable inbuilt map Everard Island)\n");
  fprintf(stderr, "-mapdir <Dir> - Directory of .map files for random rotation between rounds.\n");
  fprintf(stderr, "                Can be used with -map (initial map) or alone (random first map).\n");
  fprintf(stderr, "                Requires lobby mode. Invalid maps are skipped at startup.\n");
  fprintf(stderr, "-randommap    - Generate a random procedural map instead of loading a file.\n");
  fprintf(stderr, "                -randommap alone picks one of the four older types (not Map\n");
  fprintf(stderr, "                Maker) when the server starts and keeps it for every round,\n");
  fprintf(stderr, "                with a new seed each round.\n");
  fprintf(stderr, "                -randommap tournament|natural|maze|fractal — specific generator type.\n");
  fprintf(stderr, "                -randommap <seed> — reproduce a specific map from its seed.\n");
  fprintf(stderr, "                -randommap tournament <seed> — type with specific seed.\n");
  fprintf(stderr, "                -randommap maker — a map in the style of a classic map\n");
  fprintf(stderr, "                maker; the server picks one of the presets when it starts\n");
  fprintf(stderr, "                and keeps it for every round, with a new seed each round.\n");
  fprintf(stderr, "                -randommap <preset> — one Map Maker preset: berserkir,\n");
  fprintf(stderr, "                sluggo-tournament, slugdeath, slugfest, sluggo-adventurous,\n");
  fprintf(stderr, "                sluggo-symmetric, stoogefest, black-lightning, bl-islands,\n");
  fprintf(stderr, "                deathhand, megawatt-tc, megawatt-islands, mosh-pit,\n");
  fprintf(stderr, "                palpatine or chew-toy.\n");
  fprintf(stderr, "                Map name shown as 'rand_<seed>' in server info.\n");
  fprintf(stderr, "-randommapsize <N> - Side in tiles of the square of land a random map\n");
  fprintf(stderr, "                uses, from 24 to 215, or 0 for the whole map (the default).\n");
  fprintf(stderr, "                Only with -randommap.\n");
#ifdef WINBOLO_HEIGHTS
  fprintf(stderr, "-randommaphills <N> - Raise hills on a random map: 0 for flat ground (the\n");
  fprintf(stderr, "                default), 1 to 10 for lower or taller hills. Only with\n");
  fprintf(stderr, "                -randommap.\n");
#endif
  fprintf(stderr, "-moddir <Dir> - Directory of mods and scenarios this server offers on their\n");
  fprintf(stderr, "                own, independently of any map: .scenario packages and loose\n");
  fprintf(stderr, "                .lua scripts. Read on top of the mods that ship with the\n");
  fprintf(stderr, "                build, which are always offered. A directory that is not\n");
  fprintf(stderr, "                there means the server offers none of its own, which is not\n");
  fprintf(stderr, "                an error. -scenariodir is the old name for this argument.\n");
  fprintf(stderr, "-mod <Names>  - Comma-separated mods or scenarios from -moddir (or the\n");
  fprintf(stderr, "                shipped mods) to put on every game's script list. The\n");
  fprintf(stderr, "                file name, with or without .scenario.lua. On by default:\n");
  fprintf(stderr, "                the host may take one off for that game; the next lobby\n");
  fprintf(stderr, "                has it again. May be given more than once.\n");
  fprintf(stderr, "-mod-required <Names> - The same, but always on: the host cannot take\n");
  fprintf(stderr, "                these off, and may add or take off any other mod. Also\n");
  fprintf(stderr, "                locks the Mods/Scenario checkbox on.\n");
  fprintf(stderr, "-mod-locked <Names> - The script list is exactly these, read-only, as\n");
  fprintf(stderr, "                -lock mods plus the list. Cannot be given with -mod or\n");
  fprintf(stderr, "                -mod-required: the server will not start. A name given\n");
  fprintf(stderr, "                to both -mod and -mod-required keeps -mod-required. A\n");
  fprintf(stderr, "                -mod scenario gives way to a map's own scenario; a required\n");
  fprintf(stderr, "                or locked one replaces it. At most 10 scripts and one\n");
  fprintf(stderr, "                scenario; -noscenarios ignores all three. A mod from any\n");
  fprintf(stderr, "                of the three keeps the server out of ranked, which allows\n");
  fprintf(stderr, "                no scripts. -setting gives these mods' settings values.\n");
  fprintf(stderr, "-noscenarios  - Do not load the scenario script beside a map. Every map,\n");
  fprintf(stderr, "                including one committed later, plays plainly. A map that\n");
  fprintf(stderr, "                has a script says which one was not loaded.\n");
  fprintf(stderr, "-setting [<File>:]<id>=<value> - Choose a value for one of a scenario\n");
  fprintf(stderr, "                script's own settings, as the lobby host would. File is the\n");
  fprintf(stderr, "                script's name, with or without .scenario.lua, as -mod takes\n");
  fprintf(stderr, "                it, and defaults to the map's own script. Value is a\n");
  fprintf(stderr, "                number, true or false for a bool setting, or one of the\n");
  fprintf(stderr, "                words of a choice setting (quote words with spaces). May be\n");
  fprintf(stderr, "                given more than once. On a mod named by -mod the value is\n");
  fprintf(stderr, "                every new lobby's default, and the host may change it for\n");
  fprintf(stderr, "                that game. On a -mod-required or -mod-locked mod the value\n");
  fprintf(stderr, "                is locked: the host cannot change it. Settings not given\n");
  fprintf(stderr, "                stay the host's. Example:\n");
  fprintf(stderr, "                -mod-required MacBoloRules -setting MacBoloRules:pushback=false\n");
  fprintf(stderr, "-allow-unsafe-scripts - Run scenario scripts with the full Lua standard\n");
  fprintf(stderr, "                library, no memory cap, no time limits and precompiled chunks\n");
  fprintf(stderr, "                accepted. Reaches uploaded maps' scripts and -validate too;\n");
  fprintf(stderr, "                -scriptuploads off still refuses uploads. A script a player\n");
  fprintf(stderr, "                sends runs its top level the moment it lands, before any host\n");
  fprintf(stderr, "                picks it. Only for trusted content.\n");
  fprintf(stderr, "-validate <File> - Check the scenario script beside a map, or a .lua\n");
  fprintf(stderr, "                script named directly, and exit without starting a\n");
  fprintf(stderr, "                server. Each problem is printed as file:line: key:\n");
  fprintf(stderr, "                message, and each warning (a missing author or updated\n");
  fprintf(stderr, "                time, say) as file: warning: key: message. Exits 0 when\n");
  fprintf(stderr, "                the script is playable, warnings or not, 1 when not.\n");
  fprintf(stderr, "-cputest      - Run the 2 s CPU speed test (a fixed workload on one\n");
  fprintf(stderr, "                thread, then on every logical core), print one line to\n");
  fprintf(stderr, "                read and one line of JSON, and exit without starting a\n");
  fprintf(stderr, "                server. Exits 0 when every check value matched, 1 when\n");
  fprintf(stderr, "                not.\n");
  fprintf(stderr, "-pack <File>  - Write the scenario script beside a map into the map file\n");
  fprintf(stderr, "                itself and exit without starting a server. The manifest\n");
  fprintf(stderr, "                comes from the script's own scenario table, and a\n");
  fprintf(stderr, "                container already on the map is replaced. A script with\n");
  fprintf(stderr, "                problems against it is not packed. Exits 0 when the map\n");
  fprintf(stderr, "                was packed, 1 when it was not.\n");

  fprintf(stderr, "\nGame rules:\n");
  fprintf(stderr, "-gametype <T> - Specifies the game type: \"Open\" or \"Tournament\" or \"Strict\"\n");
  fprintf(stderr, "-mines <M>    - Specifies allowing hidden mines: \"yes\" for allow,\n");
  fprintf(stderr, "                \"no\" for disallow (on if not specified)\n" );
  fprintf(stderr, "-ai <AiType>  - Specifies allowing brains. Valid values are \"no\" for\n");
  fprintf(stderr, "                disallowing, \"yes\" for allowing, \"yesAdv\" for giving\n");
  fprintf(stderr, "                them an advantage, or \"yesFull\" for full map advantage.\n");
  fprintf(stderr, "                (disallowed if not specified). With \"no\", players\n");
  fprintf(stderr, "                cannot add bots in the lobby; -bots still adds its bots.\n");
  fprintf(stderr, "-delay <D>    - Specifies the start delay (in seconds) (none if not specified)\n");
  fprintf(stderr, "-limit <L>    - Specifies the game time limit (in minutes)\n");
  fprintf(stderr, "                \"0\" or any negative number for no time limit (none\n");
  fprintf(stderr, "                if not specified)\n");
  fprintf(stderr, "-password <P> - Game Password (none if not specified)\n");
  fprintf(stderr, "-name <N>     - Short server name the game finder shows instead of this\n");
  fprintf(stderr, "                server's address: up to 32 bytes of UTF-8, which is 32\n");
  fprintf(stderr, "                plain letters and fewer accented ones. Quote it if it has\n");
  fprintf(stderr, "                spaces. Without -name, [HOSTING] \"Server Name\" in the\n");
  fprintf(stderr, "                WinBolo.json in the working directory; -name \"\" sets no\n");
  fprintf(stderr, "                name and skips that file.\n");
  fprintf(stderr, "-desc <D>     - Longer server description the game finder shows beside the\n");
  fprintf(stderr, "                name: up to 200 bytes of UTF-8, less when a long scenario\n");
  fprintf(stderr, "                and many mods fill the reply. With -nolobby a note at\n");
  fprintf(stderr, "                startup says so; scripts picked later in a lobby are not\n");
  fprintf(stderr, "                checked. Without -desc, [HOSTING] \"Server Description\" in\n");
  fprintf(stderr, "                the same file; -desc \"\" sets none and skips it. Control\n");
  fprintf(stderr, "                characters are removed from both. On Windows both are read\n");
  fprintf(stderr, "                from the Unicode command line, so any letters work.\n");

  fprintf(stderr, "\nLobby & host:\n");
  fprintf(stderr, "-nolobby      - Skip lobby, start game immediately (backward-compatible mode)\n");
  fprintf(stderr, "-teamsides    - With -nolobby: put teams 1 and 2 on the start sides a\n");
  fprintf(stderr, "                lobby gives them (north/south, or east/west on a wide\n");
  fprintf(stderr, "                map). Without it, -nolobby teams have no side.\n");
  fprintf(stderr, "-autolock     - Start with auto-lock-on-game-start enabled\n");
  fprintf(stderr, "-ranked       - Start with the lobby flagged Ranked (also forces auto-lock-on-game-start)\n");
  fprintf(stderr, "-openhost     - Start with Open Host on so any connected player can edit lobby settings\n");
  fprintf(stderr, "-noguests     - Do not let players who are not signed in to WinBolo.net join\n");
  fprintf(stderr, "                from the web client as guests (they may by default).\n");
  fprintf(stderr, "                WinBolo.net enforces it when it hands out join codes; it\n");
  fprintf(stderr, "                cannot be changed from the lobby.\n");
  fprintf(stderr, "-firstjoinhost- On an empty dedicated server, promote the next joiner to host;\n");
  fprintf(stderr, "                slot re-opens when the host leaves\n");
  fprintf(stderr, "-playerpauses <N> - The number of times each human player may pause the\n");
  fprintf(stderr, "                game for everyone in one game, 0 to 3 (default 2, or 0 with\n");
  fprintf(stderr, "                -ranked; 0: players cannot pause). On a lobby server it is\n");
  fprintf(stderr, "                the starting value of the lobby's Pauses per player\n");
  fprintf(stderr, "                setting, which the host can change. Any other value is an\n");
  fprintf(stderr, "                error.\n");
  fprintf(stderr, "-lock <list>  - Comma-separated list of lobby settings to lock as read-only.\n");
  fprintf(stderr, "                Valid: gametype, ai, mines, timelimit (alias: limit),\n");
  fprintf(stderr, "                autolock, password, ranked, openhost, map, pillview,\n");
  fprintf(stderr, "                baseview, allyview, classicmode, alliesintrees,\n");
  fprintf(stderr, "                overviewwindow, lineofsight, smartpings, mods,\n");
  fprintf(stderr, "                positionalsound, mappillheat.\n");
  fprintf(stderr, "                Locking pillview, baseview, allyview, alliesintrees,\n");
  fprintf(stderr, "                overviewwindow, lineofsight or positionalsound also\n");
  fprintf(stderr, "                locks classicmode, which writes those values.\n");
  fprintf(stderr, "                e.g. -lock gametype,ranked,map\n");
  fprintf(stderr, "-maxplayers <N> - Specifies the maximum number of players that can be on this\n");
  fprintf(stderr, "                server, 1-16 (default 16). 0, a negative number or a\n");
  fprintf(stderr, "                number above 16 means 16.\n");
  fprintf(stderr, "-maxspectators <N> - Maximum number of spectator connections, 0-255\n");
  fprintf(stderr, "                (default 16, 0 disables spectating). A negative number\n");
  fprintf(stderr, "                means 16; a number above 255 means 255.\n");
  fprintf(stderr, "-specdelay <S> - Spectator view delay in seconds, 0-65535 (default 90,\n");
  fprintf(stderr, "                0 = live). A negative number means 90; a number above\n");
  fprintf(stderr, "                65535 means 65535.\n");

  fprintf(stderr, "\nVisibility (what players see of pills, bases and allied tanks):\n");
  fprintf(stderr, "-pillview <M> - Pillbox visibility: always, key (default), decay, off\n");
  fprintf(stderr, "-baseview <M> - Base visibility: always, key, decay, off (default off)\n");
  fprintf(stderr, "-allyview <M> - Allied tank visibility: always, key, decay, off (default off)\n");
  fprintf(stderr, "-pillviewdecay <S> - Seconds a pill stays visible under \"decay\"\n");
  fprintf(stderr, "                (5-600, default 30)\n");
  fprintf(stderr, "-baseviewdecay <S> - Same for bases (5-600, default 30)\n");
  fprintf(stderr, "-allyviewdecay <S> - Same for allied tanks (5-600, default 30)\n");
  fprintf(stderr, "                An unrecognised mode warns and falls back to that\n");
  fprintf(stderr, "                switch's default; a decay outside the range is\n");
  fprintf(stderr, "                clamped into it.\n");
  fprintf(stderr, "-alliesintrees- Allied tanks standing in trees are sent to their allies\n");
  fprintf(stderr, "                instead of being withheld (fog of war still applies).\n");
  fprintf(stderr, "                Off by default, and off under -classicmode.\n");
  fprintf(stderr, "-overviewwindow <M> - Map overview live block: expanded, classic (default), none\n");
  fprintf(stderr, "-lineofsight  - Buildings and stands of trees block sight inside the live\n");
  fprintf(stderr, "                block. Off by default, and off under -classicmode.\n");
  fprintf(stderr, "-positionalsound- Sounds tell each player which side they are on and\n");
  fprintf(stderr, "                roughly how far. Off by default (every sound centred),\n");
  fprintf(stderr, "                and off under -classicmode.\n");
  fprintf(stderr, "-smartpingsoff- Refuse smart pings for the whole server. Off by default,\n");
  fprintf(stderr, "                i.e. pings are allowed. Not part of -classicmode.\n");
  fprintf(stderr, "-mappillheat  - Start each pillbox at the fire rate its map gives it. Off by\n");
  fprintf(stderr, "                default: every pillbox starts at the normal rate. A host\n");
  fprintf(stderr, "                can change it for one map unless -lock mappillheat.\n");
  fprintf(stderr, "-classicmode  - Classic Bolo view: sets pillview key, baseview off and\n");
  fprintf(stderr, "                allyview off, overriding those three switches, turns\n");
  fprintf(stderr, "                allies in trees off, sets the overview window to classic\n");
  fprintf(stderr, "                with line of sight off, turns positional sound off,\n");
  fprintf(stderr, "                and stops the lobby changing them.\n");

  fprintf(stderr, "\nMap uploads (client-pushed maps in the lobby):\n");
  fprintf(stderr, "-uploadpolicy <P> - Client map-upload handling: \"off\" refuses uploads,\n");
  fprintf(stderr, "                \"allow\" plays the upload in memory and drops it on the next\n");
  fprintf(stderr, "                map change (default), \"persist\" also saves it to\n");
  fprintf(stderr, "                <map root>/Uploads/, or the -uploaddir directory.\n");
  fprintf(stderr, "-uploaddir <Dir> - Directory persisted maps are written to, used with\n");
  fprintf(stderr, "                -uploadpolicy persist (default <map root>/Uploads).\n");
  fprintf(stderr, "-uploadmaxfiles <N> - Max stored upload files in persist mode (1-255,\n");
  fprintf(stderr, "                default 64).\n");
  fprintf(stderr, "-uploadmaxstorage <MB> - Max upload storage in persist mode (1-4095 MB,\n");
  fprintf(stderr, "                default 8).\n");

  fprintf(stderr, "\nScript uploads (scripts players send in the lobby):\n");
  fprintf(stderr, "-scriptuploads <P> - Player script handling: \"off\" refuses script uploads\n");
  fprintf(stderr, "                and does not run a script carried by a map a client\n");
  fprintf(stderr, "                uploaded (those maps play plainly, and each script turned\n");
  fprintf(stderr, "                down is named) (default), \"allow\" keeps them for the\n");
  fprintf(stderr, "                session, \"persist\" keeps them for good. Scripts run on\n");
  fprintf(stderr, "                this computer, so only turn this on for players you trust.\n");
  fprintf(stderr, "-scriptuploaddir <Dir> - Directory persisted scripts are written to.\n");
  fprintf(stderr, "                (default <map root>/Uploads/Scripts).\n");
  fprintf(stderr, "-scriptuploadmaxfiles <N> - Max stored script files in persist mode\n");
  fprintf(stderr, "                (1-255, default 32).\n");
  fprintf(stderr, "-scriptuploadmaxstorage <MB> - Max script storage in persist mode\n");
  fprintf(stderr, "                (1-4095 MB, default 64).\n");
  fprintf(stderr, "-noscriptsharing - Refuse players' requests for a copy of this server's\n");
  fprintf(stderr, "                mods and scenarios. Sharing is on by default.\n");

  fprintf(stderr, "\nBots & AI:\n");
  fprintf(stderr, "-bots <N>     - Number of AI bot players to add, 0-16 (default: 0). A\n");
  fprintf(stderr, "                number above 16 means 16. The bots run the -brain\n");
  fprintf(stderr, "                brain, or the default brain (see -brain). -bots does not\n");
  fprintf(stderr, "                change -ai: with -ai no players cannot add bots in the\n");
  fprintf(stderr, "                lobby. With -ranked, -bots warns and adds no bots.\n");
  fprintf(stderr, "-botcapacity <N> - The most bots this server runs in its own process\n");
  fprintf(stderr, "                (0-16; with 0 it takes a bot only when no Bot Host can\n");
  fprintf(stderr, "                run it; -bothostsonly for never). Skips the CPU speed test.\n");
  fprintf(stderr, "                Without it the server runs the 2 s test the first time its lobby\n");
  fprintf(stderr, "                opens (once for each version; the result is stored, and\n");
  fprintf(stderr, "                WINBOLO_CPU_SPEED_FILE names the file) and asks the bot\n");
  fprintf(stderr, "                brain. A lobby \"Add Bot\" past the game's bot limit\n");
  fprintf(stderr, "                (N plus the slots of each Bot Host) still adds the\n");
  fprintf(stderr, "                bot, with a warning in the lobby; -bots and scenario\n");
  fprintf(stderr, "                bots get no warning. It locks the lobby's Server bot\n");
  fprintf(stderr, "                slots at N: no player may change it.\n");
  fprintf(stderr, "-maxbots <N>  - 1-16: another name for -botcapacity <N>, the same\n");
  fprintf(stderr, "                setting. 0, a negative number or a number above 16\n");
  fprintf(stderr, "                means no limit and sets nothing. It is NOT a limit on\n");
  fprintf(stderr, "                the bots in the game. When both are given,\n");
  fprintf(stderr, "                -botcapacity wins.\n");
  fprintf(stderr, "-brain <path> - Path to the Lua brain script for bots. Without -brain,\n");
  fprintf(stderr, "                when -ai is not \"no\" or -bots is above 0, the server\n");
  fprintf(stderr, "                uses the first of Brains/GoalHunter/init.lua,\n");
  fprintf(stderr, "                brains/GoalHunter/init.lua,\n");
  fprintf(stderr, "                data/Brains/GoalHunter/init.lua that exists. When none\n");
  fprintf(stderr, "                exists, -bots warns and adds no bots.\n");
  fprintf(stderr, "-mode <key> - Mode for the -bots bots, one of the mode keys in the\n");
  fprintf(stderr, "                brain's modes.txt (default: the brain's starting mode\n");
  fprintf(stderr, "                for the game type: in an Open game the mode modes.txt\n");
  fprintf(stderr, "                names as open_default, otherwise the first mode in the\n");
  fprintf(stderr, "                file). Handed to the brain as a 'mode=<key>'\n");
  fprintf(stderr, "                BRAIN_INIT_ARG token.\n");
  fprintf(stderr, "-difficulty <key> - Difficulty for the -bots bots: a level key from the\n");
  fprintf(stderr, "                selected mode, or easy|medium|hard (default: the mode's\n");
  fprintf(stderr, "                own default, which is hard). Handed to the brain as a\n");
  fprintf(stderr, "                'difficulty=<key>' BRAIN_INIT_ARG token; every setting\n");
  fprintf(stderr, "                plays the same way for now.\n");
  fprintf(stderr, "-bot-init <spec> - Per-bot brain paths by player id: 'range=path[arg],...'\n");
  fprintf(stderr, "                where range is 'a-b' or 'n' and the optional [arg] becomes\n");
  fprintf(stderr, "                that bot's BRAIN_INIT Lua table: ';'-separated key=value\n");
  fprintf(stderr, "                pairs, a bare word being the value '1'. Ids not listed use\n");
  fprintf(stderr, "                -brain. E.g. -bot-init 0-3=brains/A/init.lua,4=brains/B/init.lua[llm]\n");
  fprintf(stderr, "                The key 'name' is not given to the brain: it names the\n");
  fprintf(stderr, "                bot '<name> p<id>' in place of a drawn name. E.g.\n");
  fprintf(stderr, "                0-1=A/init.lua[name=HELM],2-3=A/init.lua[preset=mast;name=MAST]\n");
  fprintf(stderr, "                gives HELM p0, HELM p1, MAST p2, MAST p3.\n");
  fprintf(stderr, "-botnames <path|labels> - Bot name pools (themed name lists) for naming\n");
  fprintf(stderr, "                bots. A JSON file path, or one or more pool labels from\n");
  fprintf(stderr, "                data/bot_names.json, comma separated (case and spaces\n");
  fprintf(stderr, "                around labels do not matter): -botnames \"Classic AI\" or\n");
  fprintf(stderr, "                -botnames \"Classic AI,Famous Painters\". Each team then\n");
  fprintf(stderr, "                draws its pool only from those, for bots started with\n");
  fprintf(stderr, "                -bots and for bots added in the lobby (a player can still\n");
  fprintf(stderr, "                pick Numbered Bots by hand). -botnames list prints the\n");
  fprintf(stderr, "                labels. Default: every pool in data/bot_names.json.\n");
  fprintf(stderr, "                Bots started with -bots never get Numbered Bots names:\n");
  fprintf(stderr, "                with fewer pools than teams, teams share a pool, and a\n");
  fprintf(stderr, "                pool that runs out of names gives \"<label> 1\",\n");
  fprintf(stderr, "                \"<label> 2\" and so on.\n");
  fprintf(stderr, "-allybots [N] - Place all -bots on the same team (1-15, default 1) so\n");
  fprintf(stderr, "                they start allied. Pick the same team in the lobby to join\n");
  fprintf(stderr, "                them, or a different one to fight against them. Any other\n");
  fprintf(stderr, "                number warns and puts them on team 1.\n");
  fprintf(stderr, "-teams <spec> - Split -bots into teams. 'N' = round-robin into N teams;\n");
  fprintf(stderr, "                'a,b,c' = contiguous blocks of those sizes (first a bots ->\n");
  fprintf(stderr, "                team 1, next b -> team 2, ...); bots past the listed\n");
  fprintf(stderr, "                total are on no team. Overrides -allybots. Teams run\n");
  fprintf(stderr, "                1-15: bots that would be on team 16 warn and go on\n");
  fprintf(stderr, "                team 1.\n");
  fprintf(stderr, "-threads <N>  - Total concurrent bot-think runners including the main\n");
  fprintf(stderr, "                thread. 1 disables the worker pool. Default: logical cores.\n");
  fprintf(stderr, "-brain-debug  - Enable BRAIN_DEBUG_MODE for bots: per-bot print2_bot<N>.log\n");
  fprintf(stderr, "                (grep MSG_TX / SYNC_P6 to audit bot comms). Use a base -brain\n");
  fprintf(stderr, "                path (not opt/) so print2 calls aren't stripped. Implies\n");
  fprintf(stderr, "                -allow-unsafe-brains (needs file writes into debug_sessions/).\n");
  fprintf(stderr, "                Implies ALL debug streams; turn individual ones off with:\n");
  fprintf(stderr, "  -bd-noviz    - don't emit/record visualizer overlays (brainrec.btr stays\n");
  fprintf(stderr, "                 loadable, just without viz frames)\n");
  fprintf(stderr, "  -bd-nopool   - skip the pool-breakdown JSON capture entirely\n");
  fprintf(stderr, "  -bd-pool-format raw|json - how each pool block is recorded. raw\n");
  fprintf(stderr, "                 (default): the brain copies the values the panel needs,\n");
  fprintf(stderr, "                 and BrainTest builds the panel text when it shows the\n");
  fprintf(stderr, "                 recording (much less tick time). json: the brain builds\n");
  fprintf(stderr, "                 the finished panel JSON on every tick, as before.\n");
  fprintf(stderr, "  -bd-pool-rr  - round-robin pool capture (ONE bot per tick) instead of the\n");
  fprintf(stderr, "                 default every-bot-every-tick. Same 50 Hz either way (the JSON\n");
  fprintf(stderr, "                 builds run on the bot workers); rr records ~1/botCount the\n");
  fprintf(stderr, "                 bytes (~40 KB vs ~0.5 MB per tick at 12 bots) when session\n");
  fprintf(stderr, "                 size matters more than exact per-tick panel history.\n");
  fprintf(stderr, "  -bd-noprint2 - no print2_bot<N>.log lines\n");
  fprintf(stderr, "  -bd-nojsonl  - no brain_p<N>.jsonl / player<N>.jsonl behavior traces\n");
  fprintf(stderr, "  -bd-block-ticks N - start a new recording block every N engine ticks of\n");
  fprintf(stderr, "                 game time (default 10500 = 1:45), or after 3 min of wall\n");
  fprintf(stderr, "                 clock, whichever comes first; 0 = wall clock only. When\n");
  fprintf(stderr, "                 the game ends the blocks are renamed into one series\n");
  fprintf(stderr, "                 <ts>_1[_<label>]_part<K>of<N> (after a crash they keep\n");
  fprintf(stderr, "                 their <ts>_<N>[_<label>] names; BrainTest loads both).\n");
  fprintf(stderr, "                A braindbg_perf.log (per-250-tick phase costs + achieved Hz)\n");
  fprintf(stderr, "                is always written to the session dir for diagnosis.\n");
  fprintf(stderr, "-brain-profile-log - Profile the PRODUCTION (opt/) brain: BRAIN_PROFILE on, writes\n");
  fprintf(stderr, "                optimize.log + performance.ticks.log into debug_sessions/<TS>_<N>/\n");
  fprintf(stderr, "                alongside brainrec.btr (loadable in BrainTest). Implies recording\n");
  fprintf(stderr, "                and -allow-unsafe-brains (needs file writes into debug_sessions/);\n");
  fprintf(stderr, "                forces the opt/ brain with debug OFF for representative timings.\n");
  fprintf(stderr, "                Profile data ONLY: no print2 debug logs, no pool-viz capture\n");
  fprintf(stderr, "                (independent of -brain-debug).\n");
  fprintf(stderr, "-allow-unsafe-brains - Open the full Lua standard library for bot brains.\n");
  fprintf(stderr, "                Default OFF: brains are sandboxed (no shell/process/native code,\n");
  fprintf(stderr, "                file access confined to the brain directory). Only for trusted brains.\n");

  fprintf(stderr, "\nNetworking:\n");
  fprintf(stderr, "-port <Port>  - Port to run the server on\n");
  fprintf(stderr, "-addr <Addr>  - Specify a different address to use if avaliable\n");
  fprintf(stderr, "-tracker      - Internet tracker to notify. On by default (%s:%d).\n", DEFAULT_TRACKER_ADDR, DEFAULT_TRACKER_PORT);
  fprintf(stderr, "                -tracker <host> uses <host> with default port %d\n", DEFAULT_TRACKER_PORT);
  fprintf(stderr, "                -tracker <host:port> uses the specified host and port\n");
  fprintf(stderr, "-notracker    - do not notify any Internet tracker\n");
  fprintf(stderr, "-bothostkey <key> - let WinBoloBotHost programs that give this key\n");
  fprintf(stderr, "                run this server's bots on other machines (up to 64 characters)\n");
  fprintf(stderr, "-bothosts <ip[:port],...> - the WinBoloBotHost programs this server may use\n");
  fprintf(stderr, "                (or @file, or a file name: one entry per line, # comments).\n");
  fprintf(stderr, "                The port is the host's --listen port (default %d). The server\n", BOT_HOST_DEFAULT_LISTEN_PORT);
  fprintf(stderr, "                asks them for free slots at start, after each game and when a\n");
  fprintf(stderr, "                player joins an empty lobby. With -bothostkey too, a listed host\n");
  fprintf(stderr, "                must also give the key; without it the list alone is the proof.\n");
  fprintf(stderr, "-botpool <host[:port]> - join the bot pool of the tracker at this address\n");
  fprintf(stderr, "                (default port %d): the pool's WinBoloBotHost programs find\n", BOT_POOL_DEFAULT_PORT);
  fprintf(stderr, "                this server through the tracker and run its bots. Needs\n");
  fprintf(stderr, "                -botpoolkey. Works with -notracker, which stops only the game list.\n");
  fprintf(stderr, "-botpoolkey <key|@file> - the pool's key, %d to %d characters with no space,\n", BOT_POOL_KEY_MIN, BOT_POOL_KEY_MAX);
  fprintf(stderr, "                or a file that holds it. Without -botpool the pool is at the\n");
  fprintf(stderr, "                -tracker address.\n");
  fprintf(stderr, "-botpoolkeyid <n> - which of the tracker's pool keys this is, 1 to 255 (default 1)\n");
  fprintf(stderr, "-botpoolregion <text> - this server's region for the pool, up to %d characters\n", BOT_POOL_REGION_LEN);
  fprintf(stderr, "-noplayerbothosts - do not let each player's client run this server's bots\n");
  fprintf(stderr, "                (on by default: a joining player's client offers the bots its\n");
  fprintf(stderr, "                computer can run, and gives them back when the player leaves).\n");
  fprintf(stderr, "-bothostsonly - this server never runs bots itself: no bot brain in its process\n");
  fprintf(stderr, "                and no Bot Host child process. Bots run on players' computers\n");
  fprintf(stderr, "                or in WinBoloBotHost programs (-bothosts, -bothostkey,\n");
  fprintf(stderr, "                -botpool), which can be on this computer. It is -botcapacity 0,\n");
  fprintf(stderr, "                and -botcapacity or -maxbots above 0 with it is an error. A\n");
  fprintf(stderr, "                lobby Add Bot when no Bot Host has room is refused. A bot with\n");
  fprintf(stderr, "                no Bot Host waits with no brain, its tank braking: with no\n");
  fprintf(stderr, "                limit in the lobby, and in a running game until\n");
  fprintf(stderr, "                -bothostsonly-wait runs out, when it is dropped.\n");
  fprintf(stderr, "-bothostsonly-wait <secs> - with -bothostsonly, how long a bot with no Bot Host\n");
  fprintf(stderr, "                waits in a running game before it is dropped (0 to 3600,\n");
  fprintf(stderr, "                0 = at once; default 30). Paused time does not count.\n");
  fprintf(stderr, "-bothost-small-slots <n> - a Bot Host with n slots or fewer fills a little later (default 2)\n");
  fprintf(stderr, "-bothost-small-bias <f> - how many slots fewer such a host counts, 0 to 1 (default 0.25)\n");
  fprintf(stderr, "-bothost-lag-ref-ms <ms> - lag counted in bot placement: a host scores 1 + lag / ms times more, 0 = lag not counted (default 100)\n");
  fprintf(stderr, "-bothost-lag-max-ms <ms> - a host with more lag gets no new bots while one with less has room, 0 = no ceiling (default 300)\n");
  fprintf(stderr, "-bothost-spread-even - the old even spread: bots also move between hosts that run them well, to even out\n");
  fprintf(stderr, "                their counts and lag. Without it a bot stays where it runs well: on the server while it\n");
  fprintf(stderr, "                has slots and its overruns and free CPU are good, and only the rest go to Bot Hosts.\n");
  fprintf(stderr, "-bothost-overrun-pct <f> - the target rate: a host whose bots' overruns are over f%% of their thinks in the window gives one bot to a better host, and its limit drops to its bots - 1 for the game; 0 = the check is off (default 0.5)\n");
  fprintf(stderr, "-bothost-overrun-emergency-pct <f> - at f%% or more, a bot may move to any host below the target rate or at half the source rate, with no stay time; 0 = no emergency rule (default 5)\n");
  fprintf(stderr, "-bothost-overrun-gain <f> - a bot with m moves needs a target at most f^(m+1) x the source rate (default 0.5)\n");
  fprintf(stderr, "-bothost-overrun-stay-secs <s> - after its first move a bot stays s seconds before the next (default 30)\n");
  fprintf(stderr, "-bothost-overrun-stay-factor <f> - each further move multiplies that stay time by f (default 2)\n");
  fprintf(stderr, "-bothost-overrun-window-secs <s> - the rate is the overruns over the thinks of the last s seconds (default 30)\n");
  fprintf(stderr, "-bothost-overrun-step-secs <s> - at most one move or raise per host in this time; a host over the target rate waits s / (rate / target) between moves (default 30)\n");
  fprintf(stderr, "-bothost-overrun-step-min-secs <s> - the shortest wait between two moves off one host; s at or above the step time gives the fixed step time (default 5)\n");
  fprintf(stderr, "-bothost-free-batch <0|1> - 1: a host whose free CPU is short by n bots gives up to n bots in one step; 0: one bot a step (default 1)\n");
  fprintf(stderr, "-bothost-free-sample-secs <s> - how often the free CPU of each host machine is read (default 5)\n");
  fprintf(stderr, "-bothost-free-history-secs <s> - how much free CPU history is kept for a raise (default 300)\n");
  fprintf(stderr, "-bothost-dynamic-slots <0|1> - 1: each place (the server, each Bot Host) has a live bot limit between its\n");
  fprintf(stderr, "                start and its ceiling; it goes up while the place has free CPU, low lag and no overruns,\n");
  fprintf(stderr, "                and down by the overrun rules. 0: fixed slots. Off in a determinism run (-seed with\n");
  fprintf(stderr, "                -brain-lua-seed and -brain-no-budget-kill) (default 1)\n");
  fprintf(stderr, "-bothost-dynamic-above-limit <0|1> - 0: a live limit stops at the chosen limit (the lobby's Server\n");
  fprintf(stderr, "                bot slots or Max slots, or the brain's answer); only bots with no room under any\n");
  fprintf(stderr, "                limit go past one, to the place with the most CPU room. 1: a limit may go up to the\n");
  fprintf(stderr, "                old ceiling (-botcapacity-max, a Bot Host program's --slots-max) (default 0)\n");
  fprintf(stderr, "-botcapacity-max <N> - the server's ceiling for its own bots with dynamic slots (default -botcapacity\n");
  fprintf(stderr, "                when given, else logical CPUs - 1)\n");
  fprintf(stderr, "-bothost-client-start <N> - the bots a player's computer starts a game with; 0 = its Max slots (default 2)\n");
  fprintf(stderr, "-bothost-raise-reserve-pct <p> - the server and each Bot Host program try to keep p%% CPU free: no raise\n");
  fprintf(stderr, "                and no new bot that would take the free CPU under it; under it, one bot each step time\n");
  fprintf(stderr, "                goes to a place with room. A Bot Host's --cpu-reserve is used for that host. With no\n");
  fprintf(stderr, "                room the bots stay and may push the CPU past it (default 25)\n");
  fprintf(stderr, "-bothost-client-reserve-pct <p> - the same for a player's computer (default 25)\n");
  fprintf(stderr, "-bothost-reserve-recent-secs <s> - a place is under its reserve only when the free CPU average of\n");
  fprintf(stderr, "                its full window and of its last s seconds are both under it, so a short dip that\n");
  fprintf(stderr, "                has ended moves no bot; 0 = only the full window (default 10)\n");
  fprintf(stderr, "-bothost-raise-lag-max-ms <ms> - no raise for a host with more lag; 0 = no lag check (default 200)\n");
  fprintf(stderr, "-bothost-raise-step <N> - the most bots one raise adds (default 2)\n");
  fprintf(stderr, "-bothost-raise-after-cut-secs <s> - no raise within s seconds of a step down (default 120)\n");
  fprintf(stderr, "-bothost-carry-limit <0|1> - 1: a place's limit carries into the next game; 0: each game starts at\n");
  fprintf(stderr, "                the start (default 1)\n");
  fprintf(stderr, "-bothost-keel - the KEEL values of all the dynamic slot flags above (fixed slots, no reserve); a flag\n");
  fprintf(stderr, "                given as well still counts\n");
  fprintf(stderr, "-record-bothost-data - write the bot placement probes, free CPU readings and decisions into the round log (.wbv)\n");
  fprintf(stderr, "-bothost-enforce-server-limit <0|1> - 1: no bot is placed on the server past its own slots, and a\n");
  fprintf(stderr, "                bot past them moves to a good Bot Host with a slot. No bot is ever held: with no such\n");
  fprintf(stderr, "                host every bot runs on the server, and the players are told once that the bots may\n");
  fprintf(stderr, "                play worse. 0: the placement puts bots on the server past its slots, as before\n");
  fprintf(stderr, "                (default 1)\n");
  fprintf(stderr, "-bothost-code <official|custom> - official: no brain file goes to a Bot Host; a bot runs on a\n");
  fprintf(stderr, "                host only when the host's own install holds its brain, file for file. custom: hosts\n");
  fprintf(stderr, "                download this server's brain files (a player's built-in host built to run only\n");
  fprintf(stderr, "                official brains still takes none) (default official)\n");
  fprintf(stderr, "-bothost-stale-keys-ms <ms> - a Bot Host bot with no input for ms lets go of its keys (its tank stops\n");
  fprintf(stderr, "                turning and driving) until input comes again; 0 = off (default 500)\n");
  fprintf(stderr, "-bothost-nomove - no bot moves between the server and the Bot Hosts while a game runs: each bot is placed\n");
  fprintf(stderr, "                once and stays there (a fall-back to the server still happens). For brain-debug games.\n");
  fprintf(stderr, "-bothost-slots <name>=<n> - give Bot Host <name> (its listed name, or the player's name for a\n");
  fprintf(stderr, "                player's own host) at most n bots (0-16). It can only lower the slots the host offers,\n");
  fprintf(stderr, "                and it locks that host's lobby slot box. Give each host once; several flags are allowed.\n");
  fprintf(stderr, "                The game bot limit (lobby Add Bot) is the server's bot slots plus each Bot Host's;\n");
  fprintf(stderr, "                a host on the same computer as the server or another counted host counts 0.\n");
  fprintf(stderr, "-bots-in-process - run this server's bots in its own process, as before. By default they run in\n");
  fprintf(stderr, "                a sandboxed child WinBoloBotHost next to WinBoloDS (no network, no files past its folder\n");
  fprintf(stderr, "                and its cache). The server falls back to its own process when the child cannot run.\n");
  fprintf(stderr, "                -brain-debug, -allow-unsafe-brains, and -seed with -brain-lua-seed and\n");
  fprintf(stderr, "                -brain-no-budget-kill (all three) also keep the bots in the server's process.\n");
  fprintf(stderr, "-bothost-child-wait-ms <ms> - each tick the server waits at most ms for the moves of its child's\n");
  fprintf(stderr, "                bots; a later move takes the late-input rule. 0 = no wait, at most %d\n",
          TRANSPORT_UDP_LOCKSTEP_WAIT_MS_MAX);
  fprintf(stderr, "                (below the 20 ms tick; default %d)\n",
          TRANSPORT_UDP_LOCKSTEP_WAIT_MS_DEFAULT);
  fprintf(stderr, "-bothost-child-cache <dir> - the child's cache folder (default bothost_ds_cache in the WinBolo\n");
  fprintf(stderr, "                per-user folder). The child's log is bothost-ds-child.log in the\n");
  fprintf(stderr, "                WinBolo per-user folder, not in the cache folder\n");
  fprintf(stderr, "-upnp         - request automatic UPnP/NAT-PMP port mapping\n");
  fprintf(stderr, "-no-natpunch  - disable hole-punch keepalive (on by default with tracker)\n");
  fprintf(stderr, "-wbnhost      - WinBolo.net host to connect to (overrides preferences file).\n");
  fprintf(stderr, "                Bare hostname uses https (e.g. -wbnhost wbn.winbolo.net),\n");
  fprintf(stderr, "                or specify scheme (e.g. -wbnhost http://wbn.winbolo.net)\n");
  fprintf(stderr, "-nowinbolonet - Do not participate in winbolo.net game tracking\n");
  fprintf(stderr, "-mdns         - Advertise the game on the local network via mDNS\n");
  fprintf(stderr, "                (_winbolo._udp.local); off by default for dedicated servers\n");
  fprintf(stderr, "-voice <M>    - Voice chat forwarding: on (default), off, proximity.\n");
  fprintf(stderr, "                \"off\" drops the segments a client sends anyway rather\n");
  fprintf(stderr, "                than carrying them to anyone. \"proximity\" is not\n");
  fprintf(stderr, "                implemented and forwards the same as \"on\".\n");
  fprintf(stderr, "                An unrecognised mode warns and falls back to on.\n");
  fprintf(stderr, "-no-voice     - Alias for -voice off. Wins when both are given.\n");

  fprintf(stderr, "\nLifecycle & shutdown:\n");
  fprintf(stderr, "-autoclose    - Automatically quit the server when all human players have\n");
  fprintf(stderr, "                left the game. Bots and spectators do not count: a server\n");
  fprintf(stderr, "                with bots quits when its last human player leaves, and one\n");
  fprintf(stderr, "                that only ever had bots never quits for being empty. With\n");
  fprintf(stderr, "                -pausewhenempty it quits when the -emptyresetmins time is\n");
  fprintf(stderr, "                up instead, also with -noemptyreset.\n");
  fprintf(stderr, "-quitonwin    - Quit server when a player/alliance wins\n");
  fprintf(stderr, "-maprotate    - No-lobby map rotation: on a win or when the last human\n");
  fprintf(stderr, "                player leaves, boot all players, pick the next -mapdir map\n");
  fprintf(stderr, "                and restart a fresh round. Bots and spectators do not count.\n");
  fprintf(stderr, "                With -pausewhenempty the empty rotation waits for the\n");
  fprintf(stderr, "                -emptyresetmins time, and with -noemptyreset too there is\n");
  fprintf(stderr, "                no empty rotation: the game is paused where it stands.\n");
  fprintf(stderr, "                Never auto-quits (Ctrl-C / quit only). Implies -nolobby\n");
  fprintf(stderr, "                and requires -mapdir.\n");
  fprintf(stderr, "-noemptyreset - Disable automatic lobby reset when server is empty\n");
  fprintf(stderr, "                (enabled by default, resets after 5 minutes). With\n");
  fprintf(stderr, "                -pausewhenempty on a no-lobby server: no new game, the\n");
  fprintf(stderr, "                game is paused where it stands when the empty time is up.\n");
  fprintf(stderr, "-emptyresetmins <N> - Minutes before empty server resets to lobby, 1 or\n");
  fprintf(stderr, "                more (default: 5). 0 or a negative number keeps 5. With\n");
  fprintf(stderr, "                -pausewhenempty on a no-lobby server: how long the game\n");
  fprintf(stderr, "                runs on after the last human player leaves, before a new\n");
  fprintf(stderr, "                game starts or -autoclose quits the server.\n");
  fprintf(stderr, "-pausewhenempty - No-lobby servers only. The game starts paused and starts\n");
  fprintf(stderr, "                when the first human player joins. Empty here means no\n");
  fprintf(stderr, "                human player: bots and spectators do not count, unlike\n");
  fprintf(stderr, "                the lobby empty reset, where bots count as players.\n");
  fprintf(stderr, "                Without it, a no-lobby game starts at once and any bots\n");
  fprintf(stderr, "                play from the start. A game that is waiting does not\n");
  fprintf(stderr, "                advance, so -ticks and -ticklimit do not count down\n");
  fprintf(stderr, "                until a human player joins. After the last human player\n");
  fprintf(stderr, "                leaves, the game runs on for -emptyresetmins (default 5).\n");
  fprintf(stderr, "                A human player who joins in that time plays on in the\n");
  fprintf(stderr, "                same game. Then a new game starts and waits: on the next\n");
  fprintf(stderr, "                map with -maprotate, on the same map without it. With\n");
  fprintf(stderr, "                -autoclose (and no -maprotate) the server quits instead.\n");
  fprintf(stderr, "                With -noemptyreset the game is paused where it stands\n");
  fprintf(stderr, "                instead, unless -autoclose quits the server.\n");
  fprintf(stderr, "-ticks <N>    - Exit cleanly after N game-ticks of running play.\n");
  fprintf(stderr, "                \"0\" or omitted means unlimited (default).\n");
  fprintf(stderr, "-ticklimit <N> - End the current game (transition to GAME_OVER) after N\n");
  fprintf(stderr, "                game-ticks of running play. Unlike -ticks, the server is\n");
  fprintf(stderr, "                not asked to exit; in lobby mode the round returns to lobby.\n");
  fprintf(stderr, "-finaljson <F> - On terminal game-over (as -ticks produces), write a single\n");
  fprintf(stderr, "                JSON snapshot of the final global game state (all tanks,\n");
  fprintf(stderr, "                pillboxes, bases, winner). \"-\" writes to stdout, else a file.\n");
  fprintf(stderr, "-snapjson <F> - Append the same global snapshot periodically, one JSON object\n");
  fprintf(stderr, "                per line (JSONL), with \"reason\":\"snapshot\". Requires\n");
  fprintf(stderr, "                -snapinterval. The file is truncated at startup, and a final\n");
  fprintf(stderr, "                \"reason\":\"final\" line is appended on terminal game-over.\n");
  fprintf(stderr, "-snapinterval <N> - Emit a -snapjson snapshot every N game-ticks of running\n");
  fprintf(stderr, "                play (same tick units as -ticks). 0/omitted disables.\n");

  fprintf(stderr, "\nLogging & diagnostics:\n");
  fprintf(stderr, "-log [name]   - Create game log file. Optional [name] is a filename, or a\n");
  fprintf(stderr, "                directory (e.g. -log /tmp) to auto-name the log inside it.\n");
  fprintf(stderr, "-logfile <File> - Write all output to file instead of console.\n");
  fprintf(stderr, "-dontsendlog  - Don't upload game log to winbolo.net\n");
  fprintf(stderr, "-servelog <on|off> - Hand the last finished round's log to players who ask\n");
  fprintf(stderr, "                for it, so their post-game recap plays. Omitted, the server\n");
  fprintf(stderr, "                serves unless it is registered with winbolo.net. Needs -log.\n");
  fprintf(stderr, "-statusFile   - Each time the console command status runs, also write\n");
  fprintf(stderr, "                its list of connected players (name, slot and ping) to\n");
  fprintf(stderr, "                status.txt in the working directory.\n");
  fprintf(stderr, "-memreport [M] - Turn on the timed memory report: one line every M minutes\n");
  fprintf(stderr, "                (default %d; decimals allowed; 0 keeps it off). Off when\n", SERVER_MEMREPORT_DEFAULT_MINUTES);
  fprintf(stderr, "                not given. The line gives the process's RSS / private /\n");
  fprintf(stderr, "                virtual memory, uptime, game tick, rounds, each bot's Lua\n");
  fprintf(stderr, "                heap and its growth since the last report, and the world's\n");
  fprintf(stderr, "                object list sizes. The console commands mem and memdeep\n");
  fprintf(stderr, "                write one at once, with or without this flag.\n");
  fprintf(stderr, "-memreportdeep - Every timed memory report also walks each bot's Lua\n");
  fprintf(stderr, "                tables and lists the biggest ones. Turns the timed report\n");
  fprintf(stderr, "                on (every %d minutes unless -memreport gives M). Slow (it\n", SERVER_MEMREPORT_DEFAULT_MINUTES);
  fprintf(stderr, "                pauses the game while it walks); for chasing a leak. The\n");
  fprintf(stderr, "                walk allocates inside each bot's Lua state, so do not use\n");
  fprintf(stderr, "                it in seeded repro runs.\n");
  fprintf(stderr, "-seed <N>     - Seed the RNG with N (64-bit unsigned) for reproducible runs.\n");
  fprintf(stderr, "                Seeds the C sim stream only; see -brain-lua-seed for Lua.\n");
  fprintf(stderr, "-brain-tier <1..10> - Pin every brain's capacity tier instead of deriving it\n");
  fprintf(stderr, "                from think times. The tier normally comes from wall-clock\n");
  fprintf(stderr, "                measurements, so the same seed yields different tiers -- and\n");
  fprintf(stderr, "                a different tier is a different brain. Timing telemetry still\n");
  fprintf(stderr, "                reports real values.\n");
  fprintf(stderr, "-brain-tier-player <player>:<tier> - Test only, repeatable: pin one\n");
  fprintf(stderr, "                player's capacity tier (1..10) for the whole game, e.g.\n");
  fprintf(stderr, "                -brain-tier-player 0:7 -brain-tier-player 1:9. The player is\n");
  fprintf(stderr, "                0-based, as the server logs print it (\"bot N\"). Wins over\n");
  fprintf(stderr, "                -brain-tier and the host tier for that player.\n");
  fprintf(stderr, "-brain-lua-seed <N> - Seed each brain's Lua math.random with N + player\n");
  fprintf(stderr, "                number. Without it PUC-Lua auto-seeds per process and runs\n");
  fprintf(stderr, "                diverge from the first tick.\n");
  fprintf(stderr, "-brain-lag-ms <rtt> - Test only: in-server brains play as clients with\n");
  fprintf(stderr, "                this round trip (0..600). Snapshots and terrain reach the\n");
  fprintf(stderr, "                brain rtt/2 late, its inputs reach the server rtt/2 late,\n");
  fprintf(stderr, "                it predicts its own tank, its shots get the client rewind\n");
  fprintf(stderr, "                and info.ping_ms = rtt. 0 = no lag (the default).\n");
  fprintf(stderr, "-brain-no-budget-kill - Give each brain a 1000 ms budget so the watchdog\n");
  fprintf(stderr, "                never truncates a think. Still finite, so a hung brain is\n");
  fprintf(stderr, "                still aborted. For measurement runs; pair with -threads 1.\n");
  fprintf(stderr, "                ALSO suppresses the consecutive-crash kick, so a brain that\n");
  fprintf(stderr, "                crashes every tick stays in the game instead of being\n");
  fprintf(stderr, "                removed. Wanted for measurement (a kick is a huge fork),\n");
  fprintf(stderr, "                surprising on a live server.\n");
  fprintf(stderr, "-brain-model-clock <profile> - Measurement runs only. Does what\n");
  fprintf(stderr, "                -brain-no-budget-kill does, and the brain's clocks (clock_us,\n");
  fprintf(stderr, "                os.clock, brain.lastThinkMs, brain.targetMs) read MODEL time:\n");
  fprintf(stderr, "                the C work counts x the cost table (src/bolo/brain_cost_table.h)\n");
  fprintf(stderr, "                x the profile's speed. A seeded game is then the same game on\n");
  fprintf(stderr, "                any PC and any -threads, and the brain plans as on that host.\n");
  fprintf(stderr, "                Profiles: %s. Each is one measured machine:\n", botManagerModelClockProfiles());
  fprintf(stderr, "                strong = Ryzen 5 5600 (speed 1.0, 12 runners), medium =\n");
  fprintf(stderr, "                i5-6600 (1.27x, 4 runners), weak = i5-3317U (2.32x, 4 runners).\n");
  fprintf(stderr, "                Real CPU and wall ms go to WINBOLO_MODELCLOCK_LOG (default\n");
  fprintf(stderr, "                modelclock.log). Off by default; never for real play.\n");
  fprintf(stderr, "-brain-model-kill on|off - With -brain-model-clock only. on (the\n");
  fprintf(stderr, "                default with the model clock): kill a think when its MODEL\n");
  fprintf(stderr, "                elapsed time reaches the model brain.targetMs: the real\n");
  fprintf(stderr, "                budget kill's rule on model time, so a seeded game shows\n");
  fprintf(stderr, "                slow-host kills, the same in every run. off: no think is\n");
  fprintf(stderr, "                killed (model runs as before this option). With on,\n");
  fprintf(stderr, "                the brains run with the LuaJIT JIT off (the hook must fire).\n");
  fprintf(stderr, "-brain-sim-reserve auto|<ms> - The ms each frame's per-bot brain target\n");
  fprintf(stderr, "                keeps back for the frame's non-brain work (sim, serial,\n");
  fprintf(stderr, "                network, mutex): target = (20 - serial - reserve - 2) x\n");
  fprintf(stderr, "                runners / bots. auto (the default) measures it: env = the\n");
  fprintf(stderr, "                frame's non-brain ms, up at once, down 2%% per frame;\n");
  fprintf(stderr, "                reserve = 1.5 x env + 0.5, clamped to 1..6 ms; 6 ms for\n");
  fprintf(stderr, "                the first 50 frames of a round. With -brain-model-clock,\n");
  fprintf(stderr, "                auto is a fixed reserve per profile (1.5 x 0.3 ms x speed\n");
  fprintf(stderr, "                + 0.5, clamped to 1..6: strong 1.00, medium 1.07, weak\n");
  fprintf(stderr, "                1.54 ms). <ms> = that fixed reserve (0..20); 6 = the old\n");
  fprintf(stderr, "                fixed reserve.\n");
  fprintf(stderr, "-asap         - Run game ticks back-to-back instead of one per 20 ms of\n");
  fprintf(stderr, "                wall clock. The simulation is unchanged (same ticks, same\n");
  fprintf(stderr, "                order, same -ticks/-snapinterval counting); it just stops\n");
  fprintf(stderr, "                waiting for real time between them, so a headless\n");
  fprintf(stderr, "                measurement or golden run finishes as fast as the CPU\n");
  fprintf(stderr, "                allows. Pointless with real clients connected.\n");
#if WB_ENABLE_NETIMPAIR
  fprintf(stderr, "-netimpair <spec> - Apply network impairment to both directions for testing.\n");
  fprintf(stderr, "                spec is comma-separated keys, e.g.\n");
  fprintf(stderr, "                -netimpair delay=75,jitter=30,loss=2,burst=2\n");
  fprintf(stderr, "                (delay/jitter in ms, loss in %%, burst = drops per loss event).\n");
  fprintf(stderr, "                lanonly=1 impairs only loopback, private-LAN and\n");
  fprintf(stderr, "                link-local peers (127/8, 10/8, 172.16/12, 192.168/16,\n");
  fprintf(stderr, "                169.254/16); internet peers pass with no delay or loss.\n");
  fprintf(stderr, "                A -bothosts address, a Bot Host taken by the key and\n");
  fprintf(stderr, "                the server's own Bot Host child are never impaired.\n");
  fprintf(stderr, "                Combine with -seed for a reproducible impaired run.\n");
#endif
  fprintf(stderr, "-cmd-stdin <File> - Read commands from File, one JSON object per line,\n");
  fprintf(stderr, "                instead of the keyboard; each runs at the game tick it\n");
  fprintf(stderr, "                names. \"-\" reads standard input. For scripted tests.\n");
  fprintf(stderr, "-quiet        - No screen input or output (silent mode)\n");
  fprintf(stderr, "-noinput      - No keyboard input\n");
  fprintf(stderr, "-nocrashreporting - Send no crash reports. Only applies to builds with\n");
  fprintf(stderr, "                crash reporting. Matched with case.\n");
}


void processTrackerArg(char *argItem, char *trackerAddr, unsigned short *trackerPort) {
  char *tmp;
  tmp = strtok(argItem, ":");
  if (tmp == NULL) {
    strncpy(trackerAddr, DEFAULT_TRACKER_ADDR, FILENAME_MAX - 1);
    trackerAddr[FILENAME_MAX - 1] = '\0';
    *trackerPort = DEFAULT_TRACKER_PORT;
    return;
  }
  strncpy(trackerAddr, tmp, FILENAME_MAX - 1);
  trackerAddr[FILENAME_MAX - 1] = '\0';
  tmp = strtok(NULL, ":");
  if (tmp == NULL) { *trackerPort = DEFAULT_TRACKER_PORT; return; }
  *trackerPort = (unsigned short)atoi(tmp);
}

#define ARG_NOT_FOUND -1

/* Where serverArgsApplySetting sends what it did: the console, as the
   rest of startup says what it loaded. */
static void serverSettingArgSay(void *ctx, const char *line) {
  serverMessageConsoleMessage((ServerSim *)ctx, (char *)line);
}

/* One -setting argument, "[file:]id=value" (serverArgsApplySetting).
 * defaultFile is the map's own script, used when the argument names no
 * file. Says on the console what it did, or why it did nothing. */
static void serverApplySettingArg(ServerSim *sim, const char *arg,
                                  const char *defaultFile) {
  (void)serverArgsApplySetting(sim, arg, defaultFile, serverSettingArgSay,
                               sim);
}

/* Whether arg is the flag "-<name>", with argExist's rule: case does not
   matter. */
static bool argIsFlag(const char *arg, const char *name) {
  if (arg[0] != '-') {
    return FALSE;
  }
  arg++;
  while (*arg != '\0' && *name != '\0') {
    if (tolower((unsigned char)*arg) != tolower((unsigned char)*name)) {
      return FALSE;
    }
    arg++;
    name++;
  }
  return (*arg == '\0' && *name == '\0') ? TRUE : FALSE;
}

/* Where serverArgsApplyMods sends its warnings and notes: stderr,
   the way an unknown -lock name is warned about. */
static void serverModArgsSay(void *ctx, const char *line) {
  (void)ctx;
  WB_CONSOLE_INFO(WB_LOG_CAT_SERVER, "%s", line);
}

/* The rows -mod, -mod-required and -mod-locked recorded, one console line
 * each, so an operator reading the log sees the list every game will open
 * with. */
static void serverSayOperatorMods(ServerSim *sim) {
  char line[SERVER_SCENARIO_FILE_LEN + 64];
  int  n = serverSimGetOperatorModCount(sim);
  int  i;

  for (i = 0; i < n; i++) {
    const char *kind;

    if (serverSimGetOperatorModsLocked(sim)) {
      kind = "locked";
    } else if (serverSimGetOperatorModStrength(sim, i) ==
               SERVER_MOD_REQUIRED) {
      kind = "required";
    } else {
      kind = "on by default";
    }
    snprintf(line, sizeof(line), "Mod %s: %s", kind,
             serverSimGetOperatorModFile(sim, i));
    serverMessageConsoleMessage(sim, line);
  }
}

/* The index of the value after the flag "-<argname>", or ARG_NOT_FOUND.
   Case does not matter, as in argExist, so a flag argExist finds also has
   its value found here. */
int findArg(int numArgs, char **argv, const char *argname) {
  int returnValue; /* Value to return */
  int count;

  returnValue = ARG_NOT_FOUND;
  count = 0;
  while (returnValue == -1 && count < numArgs) {
    if (argIsFlag((char *) argv[count], argname)) {
      returnValue = count+1;
    }
    count++;
  }

  /* Make sure we don't fall off the end of the arguments */
  if (returnValue == numArgs) {
    returnValue = ARG_NOT_FOUND;
  }

  return returnValue;
}


#ifdef _WIN32
/* argv on Windows is in the ANSI code page, so most letters outside it are
 * lost (an accented letter arrives as one byte the sanitiser drops). -name
 * and -desc read their value again from the Unicode command line as UTF-8.
 * argNum is an argv index; the wide parse must give the same count, else
 * the indices may not line up. The value is cut to outSize - 1 bytes,
 * which the sanitiser later trims to a whole character. False when the
 * wide value can't be had, and the caller keeps argv's. */
static bool serverArgUtf8(int argc, int argNum, char *out, size_t outSize) {
  int     wargc = 0;
  LPWSTR *wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
  bool    ok = false;

  if (wargv == NULL) {
    return false;
  }
  if (wargc == argc && argNum >= 0 && argNum < wargc && outSize > 0) {
    int need = WideCharToMultiByte(CP_UTF8, 0, wargv[argNum], -1, NULL, 0,
                                   NULL, NULL);
    char *utf8 = need > 0 ? (char *)malloc((size_t)need) : NULL;
    if (utf8 != NULL &&
        WideCharToMultiByte(CP_UTF8, 0, wargv[argNum], -1, utf8, need,
                            NULL, NULL) == need) {
      snprintf(out, outSize, "%s", utf8);
      ok = true;
    }
    free(utf8);
  }
  LocalFree(wargv);
  return ok;
}
#endif

bool argExist(int numArgs, char **argv, char *argname) {
  bool returnValue; /* Value to return */
  char temp[255];
  char argLower[255];
  int count;

  snprintf(temp, sizeof(temp), "-%s", argname);
  strlower(temp);
  returnValue = FALSE;
  count = 0;
  while (returnValue == FALSE && count < numArgs) {
    strncpy(argLower, (char *) argv[count], sizeof(argLower) - 1);
    argLower[sizeof(argLower) - 1] = '\0';
    strlower(argLower);
    if (strcmp(argLower, temp) == 0) {
      returnValue = TRUE;
    }
    count++;
  }


  return returnValue;
}

bool processArgs(int numArgs, char **argv, char *mapName, unsigned short *port, gameType *game, bool *hiddenMines, aiType *ai, int *srtDelay, int32_t *gmeLen, char *trackerAddr, unsigned short *trackerPort, bool *trackerUse, char *password) {
  bool returnValue; /* Value to return */
  int argNum;
  char temp[255];

  returnValue = TRUE;
  
  /* Map */
  argNum = findArg(numArgs, argv, "map");
  if (argNum != ARG_NOT_FOUND) {
    strncpy(mapName, (char *) argv[argNum], 2047);
    mapName[2047] = '\0';
  } else if (argExist(numArgs, argv, "inbuilt") == TRUE) {
    strcpy(mapName, "-inbuilt");
  } else if (argExist(numArgs, argv, "randommap") == TRUE) {
    /* Build the randommap marker string.
     * Format: "-randommap" or "-randommap <type>" or "-randommap <type> <seed>"
     * or "-randommap <seed>". Store the full info for main() to parse. */
    argNum = findArg(numArgs, argv, "randommap");
    if (argNum != ARG_NOT_FOUND && argv[argNum][0] != '-') {
      /* There's a next arg that isn't another flag */
      char *arg1 = (char *)argv[argNum];
      /* Check if it's a type name or a seed */
      char lower[64];
      strncpy(lower, arg1, sizeof(lower) - 1);
      lower[sizeof(lower) - 1] = '\0';
      strlower(lower);
      if (strcmp(lower, "tournament") == 0 || strcmp(lower, "natural") == 0 ||
          strcmp(lower, "maze") == 0 || strcmp(lower, "fractal") == 0 ||
          strcmp(lower, "maker") == 0 || mapGenPresetFromKey(lower) >= 0) {
        /* Type specified — check for seed after it */
        snprintf(mapName, 2048, "-randommap %s", lower);
        if (argNum + 1 < numArgs && argv[argNum + 1][0] != '-') {
          snprintf(mapName, 2048, "-randommap %s %s", lower, (char *)argv[argNum + 1]);
        }
      } else {
        /* Assume it's a seed string */
        snprintf(mapName, 2048, "-randommap seed %s", arg1);
      }
    } else {
      strcpy(mapName, "-randommap");
    }
  } else if (argExist(numArgs, argv, "mapdir") == TRUE) {
    /* -mapdir without -map: will pick random map after directory scan */
    strcpy(mapName, "-mapdir");
  } else {
    WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER, "Missing map file");
    returnValue = FALSE;
  }
  
  /* Port */
  argNum = findArg(numArgs, argv, "port");
  if (argNum != ARG_NOT_FOUND) {
    *port = atoi((char *) argv[argNum]);
  } else {
    WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER, "Missing port Number");
    returnValue = FALSE;
  }


  /* Game type */
  argNum = findArg(numArgs, argv, "gametype");
  if (argNum != ARG_NOT_FOUND) {
    strlower((char *) argv[argNum]);
    strncpy(temp, (char *) argv[argNum], sizeof(temp) - 1);
    temp[sizeof(temp) - 1] = '\0';
    if (strcmp((char *) argv[argNum], "open") == 0) {
      *game = gameOpen;
    } else if (strcmp((char *) argv[argNum], "tournament") == 0) {
      *game = gameTournament;
    } else if (strcmp((char *) argv[argNum], "strict") == 0) {
      *game = gameStrictTournament;
    } else {
      returnValue = FALSE;
      WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER, "Error in game type parameter");
    }
  } else {
    WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER, "Missing game type parameter");
    returnValue = FALSE;
  }

  /* Option Arguments */

  /* Tracker — enabled by default using the public tracker.  Pass
     -notracker to opt out, or -tracker [host[:port]] to point at a
     different tracker. */
  if (argExist(numArgs, argv, "notracker") == TRUE) {
    *trackerUse = FALSE;
  } else {
    *trackerUse = TRUE;
    /* Default tracker unless -tracker supplies an explicit host. */
    strncpy(trackerAddr, DEFAULT_TRACKER_ADDR, FILENAME_MAX - 1);
    trackerAddr[FILENAME_MAX - 1] = '\0';
    *trackerPort = DEFAULT_TRACKER_PORT;
    if (argExist(numArgs, argv, "tracker") == TRUE) {
      argNum = findArg(numArgs, argv, "tracker");
      if (argNum != ARG_NOT_FOUND && argv[argNum][0] != '-') {
        processTrackerArg((char *) argv[argNum], trackerAddr, trackerPort);
      }
    }
  }

  /* Mines */
  argNum = findArg(numArgs, argv, "mines");
  if (argNum != ARG_NOT_FOUND) {
    strlower((char *) argv[argNum]);
    if (strcmp((char *) argv[argNum], "yes") == 0) {
      *hiddenMines = TRUE;
    } else if (strcmp((char *) argv[argNum], "no") == 0) {
      *hiddenMines = FALSE;
    } else {
      returnValue = FALSE;
      WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER, "Error in hidden mines parameter");
    }
  } else {
    *hiddenMines = TRUE;
  }

  /* Allow AI */
  argNum = findArg(numArgs, argv, "ai");
  if (argNum != ARG_NOT_FOUND) {
    strlower((char *) argv[argNum]);
    if (strcmp((char *) argv[argNum], "no") == 0) {
      *ai = aiNone;
    } else if (strcmp((char *) argv[argNum], "yes") == 0) {
      *ai = aiYes;
    } else if (strcmp((char *) argv[argNum], "yesadv") == 0) {
      *ai = aiYesAdvantage;
    } else if (strcmp((char *) argv[argNum], "yesfull") == 0) {
      *ai = aiFull;
    } else {
      returnValue = FALSE;
      WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER, "Error in ai parameter");
    }
  } else {
    *ai = aiNone;
  }

  /* Start delay */
  argNum = findArg(numArgs, argv, "delay");
  if (argNum != ARG_NOT_FOUND) {
    *srtDelay = atoi((char *) argv[argNum]);
    if (*srtDelay < 0) {
      *srtDelay = 0;
    } else if (*srtDelay > 0) {
      (*srtDelay) *= GAME_NUMGAMETICKS_SEC;
    }
  } else {
    *srtDelay = 0;
  }

  /* Time limit */
  argNum = findArg(numArgs, argv, "limit");
  if (argNum != ARG_NOT_FOUND) {
    *gmeLen = atoi((char *) argv[argNum]);
    if (*gmeLen <= 0) {
      *gmeLen = -1;
    } else if (*gmeLen > 0) {
      (*gmeLen) *= GAME_NUMGAMETICKS_SEC;
      (*gmeLen) *= NUM_SECONDS;
    }
  } else {
    *gmeLen = -1;
  }


  /* Password */
  argNum = findArg(numArgs, argv, "password");
  if (argNum != ARG_NOT_FOUND) {
    strncpy(password, (char *) argv[argNum], FILENAME_MAX - 1);
    password[FILENAME_MAX - 1] = '\0';
  } else {
    password[0] = '\0';
  }


  return returnValue;
}

#include <time.h>

/*********************************************************
*NAME:          serverEmitFinalJson
*PURPOSE:
*  Write a single JSON snapshot of the authoritative global
*  game state to `dest` ("-" = stdout, else a file path).
*
*  Unlike the headless client's per-tick --log-state (which is
*  player-centric: fog-of-war viewport around "self"), the
*  dedicated server has no ClientSim/brain view, so this is a
*  global snapshot: every connected tank, every pillbox, every
*  base, plus the winner (if any). Emitted once at end-of-game
*  for -finaljson, and repeatedly for -snapjson (append mode,
*  one object per line = JSONL).
*
*ARGUMENTS:
*  sim    - The server sim (must still hold final state).
*  dest   - "-" for stdout, otherwise a file path.
*  reason - Short machine tag for why the game ended.
*  append - FALSE truncates the file (the -finaljson contract,
*           unchanged); TRUE appends one line (-snapjson).
*********************************************************/
static void serverEmitFinalJson(ServerSim *sim, const char *dest,
                                const char *reason, bool append) {
  cJSON *root;
  cJSON *tanks;
  cJSON *pills;
  cJSON *bases;
  char winMsg[512];
  BYTE i;
  BYTE count;
  char *out;
  FILE *f;

  if (sim == NULL || dest == NULL || dest[0] == '\0') {
    return;
  }

  root = cJSON_CreateObject();
  if (root == NULL) {
    return;
  }

  cJSON_AddNumberToObject(root, "tick", (double)serverSimGetTick(sim));
  cJSON_AddStringToObject(root, "reason", reason);

  /* Winner: serverSimBuildWinMessage populates winMsg and returns TRUE only
   * when a single alliance won. A tick/time-limit end has no winner. */
  if (serverSimBuildWinMessage(sim, winMsg, sizeof(winMsg))) {
    cJSON_AddStringToObject(root, "winner", winMsg);
  } else {
    cJSON_AddNullToObject(root, "winner");
  }

  /* Tanks — one entry per connected player slot. owner/alliance is not
   * meaningful without a "self", so we report raw player index + identity,
   * score and (when a live tank exists) position. */
  tanks = cJSON_AddArrayToObject(root, "tanks");
  for (i = 0; i < MAX_TANKS; i++) {
    TankInfo ti;
    cJSON *t;
    if (!serverSimGetTankInfo(sim, i, &ti)) {
      continue;
    }
    /* Kills come from serverSimGetPlayerKills, NOT ti.kills: TankInfo.kills
     * reads tank->numKills, which only tankAddKill writes, and tankAddKill
     * is called solely from the client snapshot path (client_snapshot.c,
     * EVENT_TANK_KILLED for the local player). A dedicated server has no
     * client, so ti.kills is permanently 0 here. Deaths are credited
     * server-side, so ti.deaths is left alone. */
    t = cJSON_CreateObject();
    cJSON_AddNumberToObject(t, "player", (double)i);
    cJSON_AddStringToObject(t, "name", ti.name);
    cJSON_AddBoolToObject(t, "alive", ti.alive);
    cJSON_AddNumberToObject(t, "kills",
                            (double)serverSimGetPlayerKills(sim, i));
    cJSON_AddNumberToObject(t, "deaths", (double)ti.deaths);
    /* Per-cause split of the same death count, so a bench can tell a
     * drowning from a shell without replaying the game. The five entries
     * sum to "deaths". */
    {
      uint32_t causes[DEATH_CAUSE_NUM];
      cJSON *dc = cJSON_AddObjectToObject(t, "deaths_by");
      serverSimGetDeathCauses(sim, i, causes);
      if (dc != NULL) {
        /* "drowned" stays the TOTAL number of drownings so readers written
         * before the split keep working; "drowned_unforced" is the subset
         * of those in which no shell came near the tank in the last second
         * (the bot drove itself in).  Summing every key would therefore
         * double-count -- the independent causes are drowned + shell_tank +
         * shell_pill + mine + other, and those sum to "deaths". */
        cJSON_AddNumberToObject(dc, "drowned",
                                (double)(causes[DEATH_CAUSE_DROWNED] +
                                         causes[DEATH_CAUSE_DROWNED_UNFORCED]));
        cJSON_AddNumberToObject(dc, "drowned_unforced",
                                (double)causes[DEATH_CAUSE_DROWNED_UNFORCED]);
        cJSON_AddNumberToObject(dc, "shell_tank",
                                (double)causes[DEATH_CAUSE_SHELL_TANK]);
        cJSON_AddNumberToObject(dc, "shell_pill",
                                (double)causes[DEATH_CAUSE_SHELL_PILL]);
        cJSON_AddNumberToObject(dc, "mine",
                                (double)causes[DEATH_CAUSE_MINE]);
        cJSON_AddNumberToObject(dc, "other",
                                (double)causes[DEATH_CAUSE_OTHER]);
      }
    }
    if (ti.has_tank) {
      cJSON_AddNumberToObject(t, "x", (double)ti.world_x / 256.0);
      cJSON_AddNumberToObject(t, "y", (double)ti.world_y / 256.0);
      cJSON_AddNumberToObject(t, "tx", (double)(ti.world_x >> 8));
      cJSON_AddNumberToObject(t, "ty", (double)(ti.world_y >> 8));
      cJSON_AddNumberToObject(t, "dir", (double)ti.dir);
      cJSON_AddBoolToObject(t, "on_boat", ti.on_boat);
    }
    cJSON_AddItemToArray(tanks, t);
  }

  /* Pillboxes — 255 owner means neutral. */
  pills = cJSON_AddArrayToObject(root, "pillboxes");
  count = serverSimGetPillCount(sim);
  for (i = 1; i <= count; i++) {
    BYTE px, py, powner, parmour;
    bool pinTank;
    cJSON *p;
    if (!serverSimGetPill(sim, i, &px, &py, &powner, &parmour, &pinTank)) {
      continue;
    }
    p = cJSON_CreateObject();
    cJSON_AddNumberToObject(p, "tx", (double)px);
    cJSON_AddNumberToObject(p, "ty", (double)py);
    cJSON_AddNumberToObject(p, "owner", (double)powner);
    cJSON_AddNumberToObject(p, "armor", (double)parmour);
    cJSON_AddBoolToObject(p, "in_tank", pinTank);
    cJSON_AddItemToArray(pills, p);
  }

  /* Bases — 255 owner means neutral. */
  bases = cJSON_AddArrayToObject(root, "bases");
  count = serverSimGetBaseCount(sim);
  for (i = 1; i <= count; i++) {
    BYTE bx, by, bowner;
    BYTE bshells, bmines, barmour;
    cJSON *b;
    if (!serverSimGetBase(sim, i, &bx, &by, &bowner)) {
      continue;
    }
    serverSimGetBaseStats(sim, i, &bshells, &bmines, &barmour);
    b = cJSON_CreateObject();
    cJSON_AddNumberToObject(b, "tx", (double)bx);
    cJSON_AddNumberToObject(b, "ty", (double)by);
    cJSON_AddNumberToObject(b, "owner", (double)bowner);
    cJSON_AddNumberToObject(b, "armor", (double)barmour);
    cJSON_AddNumberToObject(b, "shells", (double)bshells);
    cJSON_AddNumberToObject(b, "mines", (double)bmines);
    cJSON_AddItemToArray(bases, b);
  }

  out = cJSON_PrintUnformatted(root);
  cJSON_Delete(root);
  if (out == NULL) {
    return;
  }

  if (strcmp(dest, "-") == 0) {
    f = stdout;
  } else {
    f = fopen(dest, append ? "a" : "w");
    if (f == NULL) {
      WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER, "Error: cannot open %s file '%s'",
                       append ? "-snapjson" : "-finaljson", dest);
      cJSON_free(out);
      return;
    }
  }

  fprintf(f, "%s\n", out);
  fflush(f);
  if (f != stdout) {
    fclose(f);
  }
  cJSON_free(out);
}

/*********************************************************
*NAME:          serverSnapshotTick
*PURPOSE:
*  serverSimSetSnapshotHook callback: appends one -snapjson
*  line every -snapinterval running ticks. Called from inside
*  the sim step (game-timer thread) before that step does any
*  work, so the state written is settled, not half-applied.
*  Read-only with respect to the sim.
*********************************************************/
static void serverSnapshotTick(ServerSim *sim) {
  serverEmitFinalJson(sim, optSnapJson, "snapshot", TRUE);
}

/* The lower-case word -pillview / -baseview / -allyview accept for a
 * policy. Only used to tell the operator what an unrecognised word fell
 * back to, so the message names the same value the parse below does
 * rather than a second copy of it. */
static const char *viewPolicyArgWord(ViewPolicy policy) {
  return (policy == viewPolicyAlways) ? "always"
       : (policy == viewPolicyKey)    ? "key"
       : (policy == viewPolicyDecay)  ? "decay"
                                      : "off";
}

/* Same for -overviewwindow. */
static const char *overviewWindowArgWord(OverviewWindow window) {
  return (window == overviewWindowNone)    ? "none"
       : (window == overviewWindowClassic) ? "classic"
                                           : "expanded";
}

/* One map's scenario script, checked and reported, for -validate. Returns
   what the process exits with: 0 for a map that is playable, 1 for one that is
   not. Nothing else in the server is running by the time this is called, and
   nothing it does starts anything. */
static int validateMapAndReport(char *mapPath) {
  ServerSim *sim = NULL;
  ScnValidateResult *result;
  char script[SCN_SCRIPT_PATH_MAX];
  bool ok;
  bool direct;
  size_t pathLen;
  uint16_t i;

#ifdef USING_SDL
  /* The sim builds its locks through SDL. Nothing here needs a subsystem. */
  if (!SDL_Init(0)) {
    fprintf(stderr, "Error starting SDL - %s\n", SDL_GetError());
    return 1;
  }
#endif
  /* The debug file the server opens is a server's; a check writes nothing to
     it. */
  setWriteToDebugFileStream(-1);

  /* A .lua is a script named directly, a mod out of a scripts directory
     say, and is checked as that directory checks it: with no map, so the
     one check that reads a map is left out. Anything else is a map. */
  pathLen = strlen(mapPath);
  direct = pathLen > 4 && SDL_strcasecmp(mapPath + pathLen - 4, ".lua") == 0;

  /* What the issues are printed against. A path with no room for a script
     name is reported against the map's own name. */
  if (direct) {
    snprintf(script, sizeof(script), "%s", mapPath);
  } else if (scnScriptPath(mapPath, script, sizeof(script)) == FALSE) {
    snprintf(script, sizeof(script), "%s", mapPath);
  }

  if (!direct) {
    sim = serverSimCreate(mapPath, gameOpen, FALSE, 0, -1);
    if (sim == NULL) {
      fprintf(stderr, "%s: the map could not be loaded\n", mapPath);
      return 1;
    }
  }

  /* On the heap rather than the stack: a result carries the whole manifest and
     the issue list with it, which is more than this frame should hold. */
  result = (ScnValidateResult *)malloc(sizeof(*result));
  if (result == NULL) {
    fprintf(stderr, "%s: out of memory reading the script\n", mapPath);
    if (sim != NULL) serverSimDestroy(sim);
    return 1;
  }

  ok = direct ? scenarioValidateScript(NULL, mapPath, result)
              : scenarioValidateMap(sim, mapPath, result);

  for (i = 0; i < result->count; i++) {
    const ScnValidateIssue *issue = &result->issues[i];
    if (issue->line > 0) {
      fprintf(stderr, "%s:%d: %s: %s\n", script, issue->line, issue->key,
              issue->message);
    } else {
      fprintf(stderr, "%s: %s: %s\n", script, issue->key, issue->message);
    }
  }

  /* After the problems and apart from them: a warning stops nothing, so it
     moves neither the summary below nor the exit code. */
  for (i = 0; i < result->warnCount; i++) {
    fprintf(stderr, "%s: warning: %s: %s\n", script, result->warnings[i].key,
            result->warnings[i].message);
  }

  if (result->haveManifest == FALSE && result->count == 0) {
    fprintf(stderr, direct ? "%s: no such script\n"
                           : "%s: no scenario script beside it\n", mapPath);
  } else if (ok == TRUE) {
    fprintf(stderr, "%s: no problems\n", script);
  } else if (result->dropped > 0) {
    fprintf(stderr, "%s: %u problems, and %u more than the list holds\n",
            script, (unsigned)result->count, (unsigned)result->dropped);
  } else {
    fprintf(stderr, "%s: %u problem%s\n", script, (unsigned)result->count,
            (result->count == 1) ? "" : "s");
  }

  /* A script named directly and nothing read from it is a path that names
     no script, a typo say, and a check of a mod by its path must not pass
     on one. A map with no script beside it is still a plain map, and 0. */
  if (direct && result->haveManifest == FALSE && result->count == 0) {
    ok = false;
  }

  free(result);
  if (sim != NULL) serverSimDestroy(sim);
  return (ok == TRUE) ? 0 : 1;
}

/* How many bytes of the container -pack just wrote, read back off the file so
   the line below says what landed rather than what was meant to. 0 when the
   file cannot be read again, which is not a reason to call a pack that
   succeeded a failure. */
static size_t packedContainerLen(char *mapPath) {
  FILE *fp;
  long size;
  uint8_t *buf;
  size_t got;
  const uint8_t *chunk = NULL;
  size_t chunkLen = 0;

  fp = fopen(mapPath, "rb");
  if (fp == NULL) {
    return 0;
  }
  if (fseek(fp, 0, SEEK_END) != 0 || (size = ftell(fp)) <= 0 ||
      fseek(fp, 0, SEEK_SET) != 0) {
    fclose(fp);
    return 0;
  }
  buf = (uint8_t *)malloc((size_t)size);
  if (buf == NULL) {
    fclose(fp);
    return 0;
  }
  got = fread(buf, 1, (size_t)size, fp);
  fclose(fp);
  if (got != (size_t)size ||
      scnPackageFindInMap(buf, got, &chunk, &chunkLen) == FALSE) {
    chunkLen = 0;
  }
  free(buf);
  return chunkLen;
}

/* One map's scenario written into the map, for -pack. Returns what the process
   exits with: 0 for a map that was packed, 1 for one that was not. Nothing
   else in the server is running by the time this is called, and nothing it
   does starts anything. */
static int packMapAndReport(char *mapPath) {
  char err[512];
  size_t containerLen;

#ifdef USING_SDL
  /* The sim the pack reads the map through builds its locks through SDL.
     Nothing here needs a subsystem. */
  if (!SDL_Init(0)) {
    fprintf(stderr, "Error starting SDL - %s\n", SDL_GetError());
    return 1;
  }
#endif
  /* The debug file the server opens is a server's; a pack writes nothing to
     it. */
  setWriteToDebugFileStream(-1);

  err[0] = '\0';
  if (scnPackMap(mapPath, err, sizeof(err)) == FALSE) {
    fprintf(stderr, "%s\n",
            (err[0] != '\0') ? err : "the map could not be packed");
    return 1;
  }

  containerLen = packedContainerLen(mapPath);
  if (containerLen > 0) {
    fprintf(stderr, "%s: packed, %lu bytes of scenario on the end of it\n",
            mapPath, (unsigned long)containerLen);
  } else {
    fprintf(stderr, "%s: packed\n", mapPath);
  }
  return 0;
}

/* After the CPU speed test: each brain this server can run, with its
   capacity answer (how many bots of it this machine can run at full
   strength), one line each on stdout. The default answer comes first, for a
   brain that gives none. */
static void cpuSpeedPrintBrainCapacities(void) {
  static BrainList list;
  static char paths[BRAIN_LIST_MAX][BRAIN_LIST_PATH_LEN];
  BrainMachineInfo machine;
  int i;

  brainCapacityGetMachine(&machine);
  printf("Brain capacity: default (a brain with no capacity function) %d "
         "bots\n", brainCapacityDefault(&machine));
  brainListScan(&list, paths);
  for (i = 0; i < list.count; i++) {
    int cap = luaBrainQueryCapacity(paths[i], list.entries[i].name);
    if (cap == BRAIN_CAPACITY_UNKNOWN) {
      printf("Brain capacity: %s did not load\n", list.entries[i].name);
    } else {
      printf("Brain capacity: %s %d bots\n", list.entries[i].name, cap);
    }
  }
  if (list.count == 0) {
    printf("Brain capacity: no brains found\n");
  }
  fflush(stdout);
}

/* The CPU speed test, for -cputest: the line to read and the JSON line go to
   stdout. Returns what the process exits with: 0 when every CRC matched, 1
   when one did not or the test could not run. */
static int cpuSpeedTestAndReport(void) {
  CpuSpeedResult result;
  char line[1024];
  bool ran;

#ifdef USING_SDL
  /* The test makes its threads through SDL. Nothing here needs a subsystem. */
  if (!SDL_Init(0)) {
    fprintf(stderr, "Error starting SDL - %s\n", SDL_GetError());
    return 1;
  }
#endif
  ran = cpuSpeedTestRun(NULL, &result);
  cpuSpeedFormatLine(&result, line, sizeof(line));
  printf("%s\n", line);
  cpuSpeedFormatJson(&result, line, sizeof(line));
  printf("%s\n", line);
  fflush(stdout);
  if (ran == false) {
    fprintf(stderr, "The CPU speed test could not run to the end\n");
  }
  if (ran && result.crcOk) {
    char path[1024];
    if (cpuSpeedStoreSave(WINBOLO_VERSION, CPU_SPEED_CONTEXT_CPUTEST,
                          &result) &&
        cpuSpeedStorePath(path, sizeof(path))) {
      fprintf(stderr, "Stored in %s\n", path);
    } else {
      fprintf(stderr, "The result could not be stored\n");
    }
    brainCapacitySetMachineFromTest(result.cpuName, result.logicalCores,
                                    result.physicalCores, result.speed1t,
                                    result.speedAll);
    cpuSpeedPrintBrainCapacities();
  }
  return (ran && result.crcOk) ? 0 : 1;
}

int main(int argc, char **argv) {
  bolo_srand((uint64_t)time(NULL) ^ (uint64_t)getpid());
  {
    int seedArg = findArg(argc, argv, "seed");
    if (seedArg != ARG_NOT_FOUND) {
      bolo_srand(strtoull((char *)argv[seedArg], NULL, 0));
    }
  }
  sentryInit("WinBoloDS", argc, argv);
  atexit(sentryClose);
  wb_log_init("WinBolo", "WinBoloDS", "winbolods.log");
  atexit(wb_log_shutdown);

  /* -allow-unsafe-scripts: scenario scripts run with the full Lua library and
     no memory or time limits, uploaded maps' scripts included. Set ahead of
     -validate and -pack below, because the check they make boots a state as
     well and reads the same switch. Said loudly, as -allow-unsafe-brains is. */
  if ((argExist(argc, argv, "allow-unsafe-scripts") == TRUE) ||
      (argExist(argc, argv, "-allow-unsafe-scripts") == TRUE)) {
    scenarioHostSetUnsafeScripts(true);
    WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                    "Note: -allow-unsafe-scripts — scenario scripts, including those "
                    "in uploaded maps, now run with the full Lua library and no memory "
                    "or time limits. Only run a server this way with content you "
                    "trust.");
  }

  /* -cputest runs the CPU speed test and exits. Like -validate and -pack it
     is answered ahead of everything a server start needs. */
  if (argExist(argc, argv, "cputest") == TRUE) {
    return cpuSpeedTestAndReport();
  }

  /* A result an earlier -cputest (or an earlier lobby) stored for this
     version gives Brain.capacity its speed_1t and speed_all. With none
     stored they stay 0 until the server's own lobby test finishes
     (server_bot_capacity.c). */
  (void)cpuSpeedApplyStoredToBrains(WINBOLO_VERSION);

  /* -validate <map> checks a map's scenario script and exits, and -pack <map>
     writes that script into the map file and exits. Both are answered here,
     ahead of the argument checks a server start needs, so a map can be checked
     or packed without a port and a game type to go with it — and before any of
     the network, the tracker, mDNS or a window is brought up. */
  {
    int validateArg = findArg(argc, argv, "validate");
    int packArg = findArg(argc, argv, "pack");
    if (validateArg != ARG_NOT_FOUND) {
      return validateMapAndReport((char *) argv[validateArg]);
    }
    if (packArg != ARG_NOT_FOUND) {
      return packMapAndReport((char *) argv[packArg]);
    }
  }

#ifdef _WIN32
  // Show the console w/o activation if we were started hidden by WinBolo.exe
  HWND hConsoleWnd = GetConsoleWindow();
  if (hConsoleWnd != NULL) {
    ShowWindow(hConsoleWnd, SW_SHOWNOACTIVATE);
  }
#endif

  gameType game;
  unsigned short port;
  bool hiddenMines;
  int srtDelay;
  int32_t gmeLen;
  char pass[FILENAME_MAX]; /* Password */
  char mapName[2048];
  /* The map file a scenario script would sit beside, for the two start
     paths that have one. -inbuilt and -randommap have no file on disk, so
     they carry no scenario. */
  char scenarioMapPath[2048] = "";
  aiType ai; /* Should we allow ai */
  /* Tracker stuff */
  char trackerAddr[FILENAME_MAX];
  unsigned short trackerPort;
  bool trackerUse;
  char *useAddr;
  char debugFileName[2048];
  int maxPlayers;
  int botCapacityOverride = -1; /* -botcapacity N, or -1 for none */
  /* -bothostsonly: the server never runs bots itself. */
  bool noLocalBots = argExist(argc, argv, "bothostsonly") == TRUE;
  int maxSpectators = 16;
  int specDelay = 90;
  char key[WINBOLONET_KEY_LEN]; /* WBN Key */

  strcpy(debugFileName,"server_test.txt");

  /* Debugging file stuff */
  setWriteToDebugFileStream(-1);
  setFileName(debugFileName);
  if (openDebugFile() == -1) {
    setWriteToDebugFileStream(-1);
  }

  isQuiet = FALSE;
  isNoInput = FALSE;
  maxPlayers = 0;

  alarmRaised = alarmNone;
#ifdef _WIN32
  /* Set up console ctrl handler */
  SetConsoleCtrlHandler(consoleCtrlHandler, TRUE);
#else
  /* Set up signal handler */
  signal(SIGINT, catch_alarm);
  signal(SIGUSR1, catch_alarm);
  signal(SIGUSR2, catch_alarm);
#endif

  if (processArgs(argc, argv, mapName, &port, &game, &hiddenMines, &ai, &srtDelay, &gmeLen, trackerAddr, &trackerPort, &trackerUse, pass) == FALSE) {
    WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER, "Error in command line parameters");
    printArgs();
    exit(0);
  }

  /* -mod-locked asks for a list nobody edits; -mod and -mod-required ask for
     one a host edits around fixed rows. Both at once is a mistake in the
     command line, not something to guess at, so the server does not start.
     Checked here, before the sim, the sockets and the tracker are set up,
     so there is nothing to close. Not under -noscenarios, which ignores all
     three flags and says so further down. */
  if (argExist(argc, argv, "noscenarios") != TRUE &&
      serverArgsModConflict(argc, (const char *const *)argv)) {
    WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER, "%s", SERVER_MOD_ARGS_CONFLICT_TEXT);
    exit(1);
  }

  /* -randommapsize sizes only a random map. With -map, -inbuilt or no
     map at all it would be ignored, so say so and stop. */
  if (argExist(argc, argv, "randommapsize") == TRUE &&
      strncmp(mapName, "-randommap", 10) != 0) {
    WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER,
                     "Error: -randommapsize works only with -randommap");
    exit(1);
  }

#ifndef WINBOLO_HEIGHTS
  /* This build has no ground heights, so it has no hills to raise. Said
     here rather than left unread, which would start a flat map without a
     word. */
  if (argExist(argc, argv, "randommaphills") == TRUE) {
    fprintf(stderr, "Error: -randommaphills is not in this build, which has no ground heights\n");
    exit(1);
  }
#endif

  /* The bot pool options. A bad value is a mistake in the command line,
     and a server that started without its pool would look as if it worked,
     so it does not start. The key is never printed. */
  {
    static const char *const names[4] = {
      "botpool", "botpoolkey", "botpoolkeyid", "botpoolregion" };
    const char *vals[4];
    char err[256];
    int i;
    for (i = 0; i < 4; i++) {
      int argNum = findArg(argc, argv, names[i]);
      vals[i] = argNum != ARG_NOT_FOUND ? (const char *)argv[argNum] : NULL;
      if (vals[i] == NULL && argExist(argc, argv, (char *)names[i]) == TRUE) {
        WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER,
                         "Error: -%s needs a value", names[i]);
        exit(1);
      }
    }
    if (!botPoolServerOptsCheck(vals[0], vals[1], vals[2], vals[3],
                                trackerUse, trackerAddr, trackerPort,
                                &sBotPoolOpts, err, sizeof(err))) {
      WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER, "Error: %s", err);
      exit(1);
    }
  }

  /* Copy tracker settings to file-scope globals for the timer */
  sTrackerUse = trackerUse;
  if (trackerUse) {
    strncpy(sTrackerAddr, trackerAddr, FILENAME_MAX - 1);
    sTrackerAddr[FILENAME_MAX - 1] = '\0';
    sTrackerPort = trackerPort;
  }

  if (argExist(argc, argv, "quiet") == TRUE) {
    isQuiet = TRUE;
  }
  isNoInput = argExist(argc, argv, "noinput");
  isAsap = (argExist(argc, argv, "asap") == TRUE);

  if (argExist(argc, argv, "maxplayers") == TRUE) {
    maxPlayers = atoi((char *) argv[findArg(argc, argv, "maxplayers")]);
    if (maxPlayers < 0 || maxPlayers > MAX_TANKS) {
      maxPlayers = 0;
    }
  }

  /* -botcapacity N: the host bot capacity by hand, and no CPU speed test.
   * -maxbots N is another name for it: the same setting, not a limit on
   * the bots in the game. -botcapacity wins when both are given.
   * -maxbots 0, a negative number or a number above 16 means no limit, as
   * it always did: it sets nothing, so an old command line with
   * -maxbots 0 does not turn the server's own bots off. capName is the
   * name the messages below print. */
  {
  char *capName = NULL;
  if (argExist(argc, argv, "botcapacity") == TRUE) {
    capName = "botcapacity";
    if (argExist(argc, argv, "maxbots") == TRUE) {
      WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                      "Note: -maxbots is another name for -botcapacity; "
                      "both given, using -botcapacity");
    }
  } else if (argExist(argc, argv, "maxbots") == TRUE) {
    /* The alias takes only what brainCapacityParseOverride takes from 1 to
     * 16. Anything else (0, a negative number, a number above 16, or text
     * that is not a number) sets nothing, with this one note: an old
     * command line still starts the server. */
    int mbArg = findArg(argc, argv, "maxbots");
    const char *mbText = mbArg != ARG_NOT_FOUND ? (char *) argv[mbArg] : "";
    bool mbClamped = false;
    int mb = brainCapacityParseOverride(mbText, &mbClamped);
    if (mb == BRAIN_CAPACITY_UNKNOWN || mb == 0 || mbClamped) {
      WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                      "Note: -maxbots %s sets nothing: only 1 to %d sets the "
                      "host bot capacity, and any other value means no "
                      "limit, as it always did (use -botcapacity 0 for no "
                      "bots in the server's own process)",
                      mbText, BRAIN_CAPACITY_MAX);
    } else {
      capName = "maxbots";
    }
  }
  if (capName != NULL) {
    int capArg = findArg(argc, argv, capName);
    bool capClamped = false;
    botCapacityOverride = BRAIN_CAPACITY_UNKNOWN;
    if (capArg != ARG_NOT_FOUND) {
      botCapacityOverride =
          brainCapacityParseOverride((char *) argv[capArg], &capClamped);
    }
    if (botCapacityOverride == BRAIN_CAPACITY_UNKNOWN) {
      WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER,
                       "Error: -%s needs a whole number from 0 to %d",
                       capName, BRAIN_CAPACITY_MAX);
      return 1;
    }
    if (capClamped) {
      WB_CONSOLE_INFO(WB_LOG_CAT_SERVER, "Note: -%s is at most %d; using %d",
                      capName, BRAIN_CAPACITY_MAX, BRAIN_CAPACITY_MAX);
    }
  }
  }

  /* -bothostsonly: the server never runs bots itself. It is -botcapacity 0
   * (no CPU speed test, the lobby shows Server max bots: 0), and a
   * -botcapacity or -maxbots above 0 is refused. The bot manager builds no
   * brain in this process, and the Bot Host placement gives the server no
   * bot. */
  if (noLocalBots) {
    uint32_t waitMs = BOT_NO_LOCAL_WAIT_DEFAULT_MS;
    int waitArg = findArg(argc, argv, "bothostsonly-wait");
    if (!serverArgsNoLocalBotsCapacity(botCapacityOverride,
                                       &botCapacityOverride)) {
      WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER,
                       "%s", SERVER_NO_LOCAL_BOTS_CONFLICT_TEXT);
      return 1;
    }
    if (argExist(argc, argv, "bothostsonly-wait") == TRUE &&
        (waitArg == ARG_NOT_FOUND ||
         !serverArgsNoLocalBotsWait(argv[waitArg], &waitMs))) {
      WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER,
                       "Error: -bothostsonly-wait needs a whole number of "
                       "seconds from 0 to %d",
                       SERVER_NO_LOCAL_BOTS_WAIT_MAX_SECS);
      return 1;
    }
    botManagerSetNoLocalBrains(true);
    botManagerSetNoLocalWaitMs(waitMs);
    transportUdpServerSetNoLocalBots(true);
    WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                    "-bothostsonly: this server never runs bots itself; they "
                    "run on players' computers or in WinBoloBotHost programs, "
                    "which can be on this computer. In a running game a bot "
                    "that no Bot Host takes within %u s is dropped",
                    (unsigned)(waitMs / 1000u));
  } else if (argExist(argc, argv, "bothostsonly-wait") == TRUE) {
    WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                    "Note: -bothostsonly-wait does nothing without "
                    "-bothostsonly");
  }

  if (argExist(argc, argv, "maxspectators") == TRUE) {
    maxSpectators = atoi((char *) argv[findArg(argc, argv, "maxspectators")]);
    /* 0 is valid (= spectating disabled). Negative resets to the default.
     * Spectators aren't tank-bounded, so there is no MAX_TANKS ceiling;
     * clamp at 255 since the field is a BYTE. */
    if (maxSpectators < 0) {
      maxSpectators = 16;
    } else if (maxSpectators > 255) {
      maxSpectators = 255;
    }
  }

  if (argExist(argc, argv, "specdelay") == TRUE) {
    specDelay = atoi((char *) argv[findArg(argc, argv, "specdelay")]);
    /* 0 is valid (= live, no floor). Negative resets to the default.
     * Clamp at 65535 since specDelaySeconds is a uint16_t. */
    if (specDelay < 0) {
      specDelay = 90;
    } else if (specDelay > 65535) {
      specDelay = 65535;
    }
  }

#ifdef USING_SDL
  /* SDL_Init logs an INFO version/app banner on the SYSTEM category. Treat it
     as debug detail: suppress it unless SYSTEM logging is at debug/trace. */
  SDL_LogPriority sysPrio = SDL_GetLogPriority(SDL_LOG_CATEGORY_SYSTEM);
  bool sysQuieted = (sysPrio > SDL_LOG_PRIORITY_DEBUG);
  if (sysQuieted) {
    SDL_SetLogPriority(SDL_LOG_CATEGORY_SYSTEM, SDL_LOG_PRIORITY_WARN);
  }
  if (!SDL_Init(0)) {
    WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER,
                     "Error starting SDL - %s", SDL_GetError());
    exit(0);
  }
  if (sysQuieted) {
    SDL_SetLogPriority(SDL_LOG_CATEGORY_SYSTEM, sysPrio);
  }
#endif
  /* IP-to-country geolocation (IPinfo Lite). Resolve the database relative to
     the executable directory so the server works regardless of the CWD it was
     launched from; fall back to the CWD-relative path if that fails. */
  bool geoLookupOk = FALSE;
#ifdef USING_SDL
  {
    const char *basePath = SDL_GetBasePath();
    if (basePath != NULL) {
      char mmdbPath[FILENAME_MAX];
      snprintf(mmdbPath, sizeof(mmdbPath), "%sdata/ipinfo_lite.mmdb",
               basePath);
      geoLookupOk = geoLookupCreate(mmdbPath);
    }
  }
#endif
  if (geoLookupOk == FALSE) {
    geoLookupOk = geoLookupCreate("data/ipinfo_lite.mmdb");
  }

  /* Create server simulation */
  if (strncmp(mapName, "-randommap", 10) == 0) {
    MapGenConfig cfg;
    bool hasFixedSeed = false;

    /* Parse the marker string */
    char typeStr[32] = "";
    char seedStr[64] = "";
    /* mapName is "-randommap" or "-randommap <type>" or "-randommap <type> <seed>"
       or "-randommap seed <seed>" */
    if (strlen(mapName) > 11) {
      sscanf(mapName + 11, "%31s %63s", typeStr, seedStr);
    }

    if (strcmp(typeStr, "seed") == 0) {
      /* "-randommap seed <seed>" — seed is in seedStr */
      cfg = mapGenDefaultConfig(MAPGEN_TOURNAMENT);
      if (!mapGenSeedToConfig(seedStr, &cfg)) {
        WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER,
                         "Error: -randommap seed '%s' is not a valid map seed", seedStr);
#ifdef USING_SDL
        SDL_Quit();
#endif
        return 1;
      }
      hasFixedSeed = true;
    } else if (typeStr[0] != '\0') {
      /* Type specified */
      int genType = MAPGEN_TOURNAMENT;
      if (strcmp(typeStr, "natural") == 0) genType = MAPGEN_NATURAL;
      else if (strcmp(typeStr, "maze") == 0) genType = MAPGEN_MAZE;
      else if (strcmp(typeStr, "fractal") == 0) genType = MAPGEN_FRACTAL;
      else if (strcmp(typeStr, "maker") == 0) genType = MAPGEN_MAKER;
      cfg = mapGenDefaultConfig(genType);
      if (genType == MAPGEN_MAKER) {
        /* "maker" alone: the server picks one of the presets */
        mapGenApplyPreset((int)bolo_rand_below((uint32_t)mapGenPresetCount()), &cfg);
      } else if (mapGenPresetFromKey(typeStr) >= 0) {
        mapGenApplyPreset(mapGenPresetFromKey(typeStr), &cfg);
      }

      if (seedStr[0] != '\0') {
        /* Type + seed */
        if (!mapGenSeedToConfig(seedStr, &cfg)) {
          WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER,
                           "Error: -randommap %s: '%s' is not a valid map seed",
                           typeStr, seedStr);
#ifdef USING_SDL
          SDL_Quit();
#endif
          return 1;
        }
        hasFixedSeed = true;
      }
    } else {
      /* Plain "-randommap" — fully random */
      int types[] = { MAPGEN_TOURNAMENT, MAPGEN_NATURAL, MAPGEN_MAZE, MAPGEN_FRACTAL };
      cfg = mapGenDefaultConfig(types[bolo_rand_below(4)]);
    }

    /* Force tournament maps to max objects */
    if (cfg.genType == MAPGEN_TOURNAMENT) {
      cfg.bases = 16;
      cfg.pills = 16;
      cfg.starts = 16;
    }

    /* -randommapsize overrides the size from the preset or the seed */
    int randomMapSize = -1;
    {
      /* argExist, not findArg, so that -randommapsize with no value
         after it is an error too. */
      if (argExist(argc, argv, "randommapsize") == TRUE) {
        int sizeArg = findArg(argc, argv, "randommapsize");
        const char *text = sizeArg != ARG_NOT_FOUND ? argv[sizeArg] : "";
        char *end = NULL;
        long v = strtol(text, &end, 10);
        if (end == text || *end != '\0' ||
            (v != MAPGEN_SIZE_FULL && (v < MAPGEN_SIZE_MIN || v > MAPGEN_SIZE_MAX))) {
          WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER,
                           "Error: -randommapsize must be %d (the whole map) or from %d to %d, not '%s'",
                           MAPGEN_SIZE_FULL, MAPGEN_SIZE_MIN, MAPGEN_SIZE_MAX, text);
#ifdef USING_SDL
          SDL_Quit();
#endif
          return 1;
        }
        randomMapSize = (int)v;
      }
    }
    if (randomMapSize >= 0) {
      cfg.size = randomMapSize;
      mapGenClampConfig(&cfg);
    }

#ifdef WINBOLO_HEIGHTS
    /* -randommaphills raises hills on the generated map */
    if (argExist(argc, argv, "randommaphills") == TRUE) {
      int hillsArg = findArg(argc, argv, "randommaphills");
      const char *text = hillsArg != ARG_NOT_FOUND ? argv[hillsArg] : "";
      char *end = NULL;
      long v = strtol(text, &end, 10);
      if (end == text || *end != '\0' || v < 0 || v > MAPGEN_HILLS_MAX) {
        fprintf(stderr, "Error: -randommaphills must be from 0 to %d, not '%s'\n",
                MAPGEN_HILLS_MAX, text);
#ifdef USING_SDL
        SDL_Quit();
#endif
        return 1;
      }
      cfg.hills = (int)v;
    }
#endif

    /* Generate a random seed if none was provided */
    if (!hasFixedSeed) {
      cfg.seed = (uint32_t)time(NULL) ^ ((uint32_t)clock() << 16);
      if (cfg.seed == 0) cfg.seed = 1;
    }

    /* Set region to full playable area */
    cfg.x1 = 21; cfg.y1 = 21;
    cfg.x2 = 235; cfg.y2 = 235;

    serverSim = serverSimCreateRandomMap(&cfg, game, hiddenMines, srtDelay, gmeLen);
    if (serverSim == NULL) {
      WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER, "Error generating random map");
#ifdef USING_SDL
      SDL_Quit();
#endif
      return 0;
    }

    /* Log the seed so admins can reproduce this map */
    {
      char seedBuf[64];
      char msg[128];
      mapGenConfigToSeed(&cfg, seedBuf, sizeof(seedBuf));
      snprintf(msg, sizeof(msg), "Generated random map with seed: %s", seedBuf);
      serverMessageConsoleMessage(serverSim, msg);
    }

    /* Store config for between-round regeneration */
    serverSimEnableRandomMap(serverSim, &cfg, hasFixedSeed);

  } else if (strcmp(mapName, "-inbuilt") == 0) {
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4305)
#endif
    BYTE emap[6000] = E_MAP;
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    serverSim = serverSimCreateCompressed(emap, E_MAP_LEN, "Everard Island", game, hiddenMines, srtDelay, gmeLen);
    if (serverSim == NULL) {
      WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER,
                       "Error starting server simulation (inbuilt map)");
#ifdef USING_SDL
      SDL_Quit();
#endif
      return 0;
    }
    serverSimSetMapName(serverSim, "Everard Island");
  } else if (strcmp(mapName, "-mapdir") == 0) {
    /* -mapdir without -map: scan the directory for valid maps, pick one at
     * random for the initial Create, then transfer the list onto the
     * created sim. */
    char **scannedFiles = NULL;
    int scannedCount = 0;
    int mdArg = findArg(argc, argv, "mapdir");
    if (serverSimScanMapDir((const char *)argv[mdArg], &scannedFiles, &scannedCount) == FALSE) {
#ifdef USING_SDL
      SDL_Quit();
#endif
      return 0;
    }
    {
      const char *chosen = scannedFiles[bolo_rand_below((uint32_t)scannedCount)];
      snprintf(scenarioMapPath, sizeof(scenarioMapPath), "%s", chosen);
      serverSim = serverSimCreate((char *)chosen, game, hiddenMines, srtDelay, gmeLen);
    }
    if (serverSim == NULL) {
      int i;
      for (i = 0; i < scannedCount; i++) SDL_free(scannedFiles[i]);
      free(scannedFiles);
      WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER, "Error starting server simulation");
#ifdef USING_SDL
      SDL_Quit();
#endif
      return 0;
    }
    serverSimInstallMapDirList(serverSim, scannedFiles, scannedCount,
                               (const char *)argv[mdArg]);
  } else {
    snprintf(scenarioMapPath, sizeof(scenarioMapPath), "%s", mapName);
    serverSim = serverSimCreate(mapName, game, hiddenMines, srtDelay, gmeLen);
    if (serverSim == NULL) {
      WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER, "Error starting server simulation");
#ifdef USING_SDL
      SDL_Quit();
#endif
      return 0;
    }
  }

  /* sim now exists — perform the init that used to happen before
   * Create (when sim was an embedded zero-struct that Create then
   * clobbered). */
  serverMessageSetQuietMode(serverSim, isQuiet ? TRUE : FALSE);
  {
    char banner[256];
    snprintf(banner, sizeof banner,
             "WinBolo Server - v%s\n"
             "Copyright 1998-2026 John Morrison\n"
             "Bolo Copyright 1987-1995 Stuart Cheshire\n"
             "Free software under the GNU GPL v3 or later. No warranty.",
             WINBOLO_DISPLAY_VERSION);
    serverMessageConsoleMessage(serverSim, banner);
  }
  if (findArg(argc, argv, "logfile") != ARG_NOT_FOUND) {
    serverMessagesSetLogFile(serverSim, (char *) argv[findArg(argc, argv, "logfile")]);
  }
  if (geoLookupOk) {
    serverMessageConsoleMessage(serverSim, "Geo lookup database loaded.\n");
  } else {
    serverMessageConsoleMessage(serverSim, "Geo lookup database not found — country codes will be XX.\n");
  }

  /* -noscenarios: run every map plainly, whatever sits beside it. Set on the
     library before the first attach, so the map commits that follow answer to
     it as well. */
  if (argExist(argc, argv, "noscenarios") == TRUE) {
    scenarioHostSetEnabled(false);
  }
  /* -scriptuploads: the narrower one. Under off a map a client sent plays
     plainly whatever it carries, and the operator's own maps are untouched.
     Resolved here rather than beside the map-upload flags below because the
     host switch has to be set before the first attach, for the same reason
     as -noscenarios; the same value goes into the instance config below. */
  const int scriptPolicyArg = findArg(argc, argv, "scriptuploads");
  const ScriptUploadPolicy scriptUploadPolicy = scriptUploadPolicyResolve(
      scriptPolicyArg != ARG_NOT_FOUND ? (char *)argv[scriptPolicyArg] : NULL);
  scenarioHostSetUploadScriptsEnabled(scriptUploadPolicy != SCRIPT_UPLOAD_OFF);
  /* And the question the map lister asks of every map it finds, so the list
     a player picks from says which maps are scripted. Registered here rather
     than at the attach below: an attach answers NULL for a map with no
     script, so a server whose own map is plain would report every scripted
     map in its directory as plain. */
  scenarioHostRegisterMapScripted(serverSim);
  /* And the read of the scenarios directory, so a client asking what this
     server offers on its own is answered. Registered in the same place and
     for the same reason: what the list holds has nothing to do with whichever
     map is loaded.

     -moddir names that directory; without it the sim's own default,
     data/scenarios, stands. Either way the mods that ship with the build are
     read behind it, so a server that names nothing still offers those. A
     directory that is not there is not an error — it means this server
     offers none of its own, which is the ordinary case.

     -scenariodir is what this argument was called before mods and scenarios
     were one directory. Still taken, so a startup script written against it
     keeps working; -moddir wins when both are given. */
  {
    int argNum = findArg(argc, argv, "moddir");
    if (argNum == ARG_NOT_FOUND) {
      argNum = findArg(argc, argv, "scenariodir");
    }
    if (argNum != ARG_NOT_FOUND) {
      serverSimSetScenarioDir(serverSim, argv[argNum]);
    }
  }
  scenarioHostRegisterScenarioLister(serverSim);

  /* -mod, -mod-required, -mod-locked: the operator's mods, on the list every
     game opens with. Read after the lister above is registered, because a
     name is resolved against the directory it lists. -mod-locked beside
     either of the others has already stopped the server at the top of main.

     The rows go on the list once here and the decision is made without
     seating anyone: the lobby is seated further down, after the startup, as
     it is for a map's own script, and a server that skipped the lobby has
     its round built inside the startup from whatever this attaches. That
     decision reads the map's own script too, so it takes the place of the
     plain attach below, which would only be detached again (and would say
     "loaded" for it a second time). From then on the list stays put — no
     lobby means no command can change it — so -nolobby plays these every
     round, and so does -maprotate, whose every map commit composes the same
     list again. A server with a lobby puts them back at each return to it
     (serverSimReturnToLobby).

     Not under -noscenarios, which turns every script off: a mod named
     beside it would only fail to load at every game, so it is said once
     here instead. */
  bool operatorModsDecided = FALSE;
  if (serverArgsModGiven(argc, (const char *const *)argv)) {
    if (argExist(argc, argv, "noscenarios") == TRUE) {
      WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                      "Warning: -noscenarios turns scripts off; -mod, -mod-required "
                      "and -mod-locked are ignored");
    } else {
      (void)serverArgsApplyMods(serverSim, argc, (const char *const *)argv,
                                serverModArgsSay, NULL);
      serverSayOperatorMods(serverSim);
      if (serverSimRecordOperatorMods(serverSim)) {
        scenarioHostDecide(serverSim, &scenarioHost, scenarioMapPath);
        operatorModsDecided = TRUE;
      }
    }
  }

  /* A scenario script beside the map, when the map came from a file and one
     is there. No script is the ordinary case and says nothing; a script
     that cannot be used says why, as does one -noscenarios turned down, and
     the server runs the map plainly. */
  if (!operatorModsDecided && scenarioMapPath[0] != '\0') {
    char scenarioErr[512];
    scenarioHost = scenarioHostAttach(serverSim, scenarioMapPath,
                                      scenarioErr, sizeof(scenarioErr));
    if (scenarioHost != NULL) {
      char line[SCN_SCRIPT_PATH_MAX + 128];
      snprintf(line, sizeof(line), "Scenario loaded: %s (from %s)",
               scenarioHostName(scenarioHost),
               scenarioHostScriptPath(scenarioHost));
      serverMessageConsoleMessage(serverSim, line);
    } else if (scenarioErr[0] != '\0') {
      serverMessageConsoleMessage(serverSim, scenarioErr);
    }
  }
  /* -setting: the values a lobby host would choose for scripts' own
     settings, for a server with no lobby to choose them in, or for the
     operator's own mods. Applied before any round starts, so on_setup
     already reads them. A value on a -mod row is also kept by the sim and
     put back at every new lobby with the row (serverSimRecordOperatorMods),
     and on a fixed row the host cannot change it. After the rows are
     recorded above, so a short name finds the operator's row first. */
  {
    const char *mapScript = "";
    int         i;

    if (scenarioHost != NULL && argExist(argc, argv, "setting") == TRUE) {
      /* The map's own script declares its settings on a row the sim is
         handed at a map commit, and none has happened yet. */
      scenarioHostPublishMapScript(serverSim, scenarioHost);
    }
    if (scenarioHost != NULL) {
      /* The map's own entry, not the scenario that decides the round: with
         -mod rows attached the host may be composed with no map script at
         all, and a bare id=value must then get "the map has no script"
         rather than land on an operator's mod. */
      const char *path = scenarioHostMapScriptPath(scenarioHost);
      const char *p;
      mapScript = path;
      for (p = path; *p != '\0'; p++) {
        if (*p == '/' || *p == '\\') mapScript = p + 1;
      }
    }
    for (i = 1; i + 1 < argc; i++) {
      if (argIsFlag(argv[i], "setting")) {
        serverApplySettingArg(serverSim, argv[i + 1], mapScript);
      }
    }
  }
  /* And from here on the sim says when a map is committed, so the scenario
     follows the map without this file knowing how. */
  scenarioHostFollowMap(serverSim, &scenarioHost);

  useAddr = NULL;
  httpSetAltIpAddress("");
  if (argExist(argc, argv, "addr") == TRUE) {
    useAddr = (char *) argv[findArg(argc, argv, "addr")];
    httpSetAltIpAddress(useAddr);
  }

  statusFile = argExist(argc, argv, "statusFile");
  /* -maprotate: no-lobby server that rotates maps forever. A win or an empty
   * server boots everyone, picks the next -mapdir map and restarts a fresh
   * round; it never auto-quits. Implies no-lobby (set below) and forces
   * quit-on-win so a win drives the round to game-over, where the lifecycle
   * intercepts it and rotates instead of shutting the process down. */
  bool mapRotate = (argExist(argc, argv, "maprotate") == TRUE);
  serverSimSetQuitOnWin(serverSim,
                        (argExist(argc, argv, "quitonwin") == TRUE) || mapRotate);
  serverSimSetAutoCloseOnEmpty(serverSim, argExist(argc, argv, "autoclose") == TRUE);
  serverSimSetMapRotate(serverSim, mapRotate);

  {
    int argNum = findArg(argc, argv, "ticks");
    if (argNum != ARG_NOT_FOUND) {
      serverSimSetTickLimit(serverSim, (int32_t)strtoul((char *)argv[argNum], NULL, 0));
    }
  }
  {
    int argNum = findArg(argc, argv, "ticklimit");
    if (argNum != ARG_NOT_FOUND) {
      serverSimSetGameTickLimit(serverSim, (int32_t)strtoul((char *)argv[argNum], NULL, 0));
    }
  }
  {
    int argNum = findArg(argc, argv, "finaljson");
    if (argNum != ARG_NOT_FOUND) {
      strncpy(optFinalJson, (char *)argv[argNum], sizeof(optFinalJson) - 1);
      optFinalJson[sizeof(optFinalJson) - 1] = '\0';
    }
  }
  {
    int argNum = findArg(argc, argv, "snapjson");
    if (argNum != ARG_NOT_FOUND) {
      strncpy(optSnapJson, (char *)argv[argNum], sizeof(optSnapJson) - 1);
      optSnapJson[sizeof(optSnapJson) - 1] = '\0';
    }
    argNum = findArg(argc, argv, "snapinterval");
    if (argNum != ARG_NOT_FOUND) {
      optSnapInterval = (int32_t)strtol((char *)argv[argNum], NULL, 0);
      if (optSnapInterval < 0) {
        optSnapInterval = 0;
      }
    }
    if (optSnapJson[0] != '\0' && optSnapInterval > 0) {
      /* Start a fresh series: the emit path appends, so an existing file
       * from a previous run would otherwise be extended. "-" is stdout. */
      if (strcmp(optSnapJson, "-") != 0) {
        FILE *snapTrunc = fopen(optSnapJson, "w");
        if (snapTrunc == NULL) {
          WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER,
                           "Error: cannot open -snapjson file '%s'",
                           optSnapJson);
          optSnapJson[0] = '\0';
        } else {
          fclose(snapTrunc);
        }
      }
      if (optSnapJson[0] != '\0') {
        serverSimSetSnapshotHook(serverSim, serverSnapshotTick,
                                 optSnapInterval);
      }
    } else if (optSnapJson[0] != '\0') {
      WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                      "Warning: -snapjson given without a positive -snapinterval; "
                      "no snapshots will be written");
      optSnapJson[0] = '\0';
    }
  }

  /* Memory report: the timed report is off unless -memreport or
   * -memreportdeep turns it on. Matched without case, like argExist. */
  {
    bool given = false;
    bool deep = (argExist(argc, argv, "memreportdeep") == TRUE);
    const char *value = NULL;
    char warn[256];
    double memMins;
    for (int i = 1; i < argc; i++) {
      if (SDL_strcasecmp((char *)argv[i], "-memreport") == 0) {
        given = true;
        value = (i + 1 < argc) ? (const char *)argv[i + 1] : NULL;
        break;
      }
    }
    memMins = serverMemReportPeriodFromArgs(given, value, deep,
                                            warn, sizeof(warn));
    if (warn[0] != '\0') {
      WB_CONSOLE_WARN(WB_LOG_CAT_SERVER, "%s", warn);
    }
    serverMemReportConfigure(memMins, deep);
  }

  /* Empty reset configuration — on by default */
  bool emptyResetEnabled = (argExist(argc, argv, "noemptyreset") == FALSE);
  /* The empty reset time, for the -pausewhenempty line below: the sim's
   * default of 5 minutes unless -emptyresetmins gives another. */
  int emptyResetMins = 5;
  {
    int argNum = findArg(argc, argv, "emptyresetmins");
    if (argNum != ARG_NOT_FOUND) {
      int mins = atoi((char *)argv[argNum]);
      if (mins > 0) {
        serverSimSetEmptyResetMinutes(serverSim, mins);
        emptyResetMins = mins;
      }
    }
  }
  /* -pausewhenempty: applied below, once -nolobby is known. */
  bool pauseWhenEmpty = (argExist(argc, argv, "pausewhenempty") == TRUE);

  /* -playerpauses <N>: how many times each human player may pause the game
   * in one game. Without it, SIM_PAUSES_PER_PLAYER_NETWORK_DEFAULT, or 0 on
   * a server started with -ranked, so a ranked game cannot be paused by a
   * player unless the operator asks for it. Set here, before
   * serverInstanceStartup, so the lobby snapshot captures it and an emptied
   * lobby goes back to it. On a lobby server it is the setting's starting
   * value. argExist, not findArg, so that -playerpauses with no number after
   * it is an error too. */
  serverSimSetPausesPerPlayer(serverSim,
      argExist(argc, argv, "ranked") == TRUE
          ? 0 : SIM_PAUSES_PER_PLAYER_NETWORK_DEFAULT);
  if (argExist(argc, argv, "playerpauses") == TRUE) {
    int pausesArg = findArg(argc, argv, "playerpauses");
    const char *text = pausesArg != ARG_NOT_FOUND ? argv[pausesArg] : "";
    char *end = NULL;
    long v = strtol(text, &end, 10);
    if (end == text || *end != '\0' || v < 0 || v > SIM_PAUSES_PER_PLAYER_MAX) {
      WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER,
                       "Error: -playerpauses must be from 0 to %d, not '%s'",
                       SIM_PAUSES_PER_PLAYER_MAX, text);
#ifdef USING_SDL
      SDL_Quit();
#endif
      return 1;
    }
    serverSimSetPausesPerPlayer(serverSim, (uint8_t)v);
  }

  /* Lobby presets — set initial values for lobby toggles the host can
   * normally flip in the UI. Only meaningful in lobby mode; if
   * -nolobby is also set, the lobby state machine is skipped and the
   * initial values just bake into the running game's settings. ranked
   * forces autolock-on-game-start inside serverInstanceStartup. */
  bool autoLockOnGameStart = (argExist(argc, argv, "autolock") == TRUE);
  bool ranked              = (argExist(argc, argv, "ranked") == TRUE);
  bool openHost            = (argExist(argc, argv, "openhost") == TRUE);
  /* Guests are allowed unless -noguests is given. It is not a lobby
   * setting: it is only reported to WinBolo.net, which decides whether a
   * logged-out web player may have a join code for this server. */
  bool allowGuests         = (argExist(argc, argv, "noguests") == FALSE);
  if (argExist(argc, argv, "firstjoinhost") == TRUE) {
    serverSimSetFirstJoinerBecomesHost(serverSim, true);
  }

  /* -lock <comma-list> — bit-OR a set of LOBBY_LOCK_* flags into the
   * server's lock mask. Locked settings are read-only from any client
   * (including host / admin / openHost); the lobby UI renders them
   * disabled with a lock badge. Plumbed end-to-end before this flag
   * existed but inert because nothing set the mask; this fixes that.
   * Valid names: gametype, ai, mines, timelimit, autolock, password,
   * ranked, openhost, map. Unknown names emit a warning and are
   * skipped (forward-compat for future locks). */
  uint32_t serverLocks = 0;
  {
    int argNum = findArg(argc, argv, "lock");
    if (argNum != ARG_NOT_FOUND) {
      const char *list = (const char *)argv[argNum];
      char tmp[256];
      strncpy(tmp, list, sizeof(tmp) - 1);
      tmp[sizeof(tmp) - 1] = '\0';
      char *saveptr = NULL;
      (void)saveptr;
      for (char *tok = strtok(tmp, ","); tok != NULL; tok = strtok(NULL, ",")) {
        /* trim + lowercase */
        while (*tok == ' ') tok++;
        char lo[64];
        int li = 0;
        for (int i = 0; tok[i] && li < 63; i++) {
          char c = tok[i];
          if (c == ' ') continue;
          if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
          lo[li++] = c;
        }
        lo[li] = '\0';
        if      (strcmp(lo, "gametype") == 0)  serverLocks |= LOBBY_LOCK_GAME_TYPE;
        else if (strcmp(lo, "ai") == 0)        serverLocks |= LOBBY_LOCK_AI_POLICY;
        else if (strcmp(lo, "mines") == 0)     serverLocks |= LOBBY_LOCK_MINES;
        else if (strcmp(lo, "timelimit") == 0 ||
                 strcmp(lo, "limit") == 0)     serverLocks |= LOBBY_LOCK_TIME_LIMIT;
        else if (strcmp(lo, "autolock") == 0)  serverLocks |= LOBBY_LOCK_AUTO_LOCK_ON_GAME;
        else if (strcmp(lo, "password") == 0)  serverLocks |= LOBBY_LOCK_PASSWORD;
        else if (strcmp(lo, "ranked") == 0)    serverLocks |= LOBBY_LOCK_RANKED;
        else if (strcmp(lo, "openhost") == 0)  serverLocks |= LOBBY_LOCK_OPEN_HOST;
        else if (strcmp(lo, "map") == 0)       serverLocks |= LOBBY_LOCK_MAP;
        else if (strcmp(lo, "pillview") == 0)  serverLocks |= LOBBY_LOCK_PILL_VIEW;
        else if (strcmp(lo, "baseview") == 0)  serverLocks |= LOBBY_LOCK_BASE_VIEW;
        else if (strcmp(lo, "allyview") == 0)  serverLocks |= LOBBY_LOCK_ALLY_VIEW;
        else if (strcmp(lo, "classicmode") == 0) serverLocks |= LOBBY_LOCK_CLASSIC_MODE;
        else if (strcmp(lo, "alliesintrees") == 0) serverLocks |= LOBBY_LOCK_ALLIES_IN_TREES;
        else if (strcmp(lo, "overviewwindow") == 0) serverLocks |= LOBBY_LOCK_OVERVIEW_WINDOW;
        else if (strcmp(lo, "lineofsight") == 0) serverLocks |= LOBBY_LOCK_LINE_OF_SIGHT;
        else if (strcmp(lo, "smartpings") == 0) serverLocks |= LOBBY_LOCK_SMART_PINGS;
        else if (strcmp(lo, "mods") == 0)      serverLocks |= LOBBY_LOCK_MODS;
        else if (strcmp(lo, "positionalsound") == 0) serverLocks |= LOBBY_LOCK_POSITIONAL_SOUND;
        else if (strcmp(lo, "mappillheat") == 0) serverLocks |= LOBBY_LOCK_PILLS_HEATED;
        else {
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                          "Warning: unknown -lock name '%s' (valid: gametype, "
                          "ai, mines, timelimit, autolock, password, ranked, "
                          "openhost, map, pillview, baseview, allyview, "
                          "classicmode, alliesintrees, overviewwindow, "
                          "lineofsight, smartpings, mods, positionalsound, "
                          "mappillheat)", lo);
        }
      }
      /* Locking any visibility setting locks classicmode too, because
       * turning classic mode on writes those same values. The sim does
       * this for us; say so here so the operator isn't surprised by a
       * locked checkbox they never named. */
      uint32_t implied = serverSimAddImpliedLocks(serverLocks);
      if (implied != serverLocks) {
        WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                        "Note: -lock of pillview / baseview / allyview / "
                        "alliesintrees / overviewwindow / lineofsight / "
                        "positionalsound also "
                        "locks classicmode, which writes those values.");
        serverLocks = implied;
      }
    }
  }
  /* And the locks the -mod flags above call for: LOBBY_LOCK_MODS for any
   * -mod-required or -mod-locked row, so the Mods/Scenario checkbox cannot
   * switch them off, and LOBBY_LOCK_SCRIPT_LIST for -mod-locked, which is
   * -lock mods plus a list nobody edits. Not a name -lock takes: the list
   * lock without the rows the operator fixed on it would only be an empty
   * list. A plain -mod locks nothing, being the host's to take off. */
  serverLocks |= serverSimOperatorModLocks(serverSim);
  /* Ranked allows no scripts, and the lobby rules take a lobby with any
     attached out of ranked, so -ranked beside operator mods does not hold.
     Said once here rather than left for the operator to find in the lobby. */
  if (ranked && serverSimGetOperatorModCount(serverSim) > 0) {
    WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                    "Warning: -ranked: the -mod, -mod-required and -mod-locked "
                    "scripts keep the server out of ranked");
  }

  /* -pillview / -baseview / -allyview and their decay values. Applied
   * straight onto the created sim rather than through
   * ServerInstanceConfig, so serverSimCreate* keeps its signature. Every
   * category is set on every run — with no switches given that writes
   * back the same defaults serverSimInit already put there. An unknown
   * mode word or an out-of-range decay warns and falls back, matching
   * -uploadpolicy / -uploadmaxfiles. */
  {
    static const struct {
      const char  *modeArg;
      const char  *decayArg;
      ViewCategory cat;
      ViewPolicy   stock;     /* meaning A in view_policy.h */
    } viewArgs[] = {
      { "pillview", "pillviewdecay", viewCategoryPill, VIEW_POLICY_STOCK_PILL },
      { "baseview", "baseviewdecay", viewCategoryBase, VIEW_POLICY_STOCK_BASE },
      { "allyview", "allyviewdecay", viewCategoryAlly, VIEW_POLICY_STOCK_ALLY },
    };
    for (int vi = 0; vi < (int)(sizeof(viewArgs) / sizeof(viewArgs[0])); vi++) {
      ViewPolicy policy = viewArgs[vi].stock;
      int secs = VIEW_DECAY_DEFAULT_SECS;
      int modeNum = findArg(argc, argv, viewArgs[vi].modeArg);
      if (modeNum != ARG_NOT_FOUND) {
        char modeStr[32];
        strncpy(modeStr, (char *)argv[modeNum], sizeof(modeStr) - 1);
        modeStr[sizeof(modeStr) - 1] = '\0';
        strlower(modeStr);
        if (strcmp(modeStr, "always") == 0) {
          policy = viewPolicyAlways;
        } else if (strcmp(modeStr, "key") == 0) {
          policy = viewPolicyKey;
        } else if (strcmp(modeStr, "decay") == 0) {
          policy = viewPolicyDecay;
        } else if (strcmp(modeStr, "off") == 0) {
          policy = viewPolicyOff;
        } else {
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER, "Unknown -%s '%s'; using %s",
                          viewArgs[vi].modeArg, modeStr,
                          viewPolicyArgWord(viewArgs[vi].stock));
          policy = viewArgs[vi].stock;
        }
      }
      int decayNum = findArg(argc, argv, viewArgs[vi].decayArg);
      if (decayNum != ARG_NOT_FOUND) {
        secs = atoi((char *)argv[decayNum]);
        if (secs < VIEW_DECAY_MIN_SECS) {
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                          "-%s %d out of range; clamping to %d",
                          viewArgs[vi].decayArg, secs, VIEW_DECAY_MIN_SECS);
          secs = VIEW_DECAY_MIN_SECS;
        } else if (secs > VIEW_DECAY_MAX_SECS) {
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                          "-%s %d out of range; clamping to %d",
                          viewArgs[vi].decayArg, secs, VIEW_DECAY_MAX_SECS);
          secs = VIEW_DECAY_MAX_SECS;
        }
      }
      serverSimSetViewPolicy(serverSim, viewArgs[vi].cat, policy,
                             (uint16_t)secs);
    }
  }

  /* -alliesintrees: send allied tanks standing in trees to their allies.
   * Applied before -classicmode so classic mode wins when both are on the
   * same command line. Only set when the flag is present — the sim
   * default is off. */
  if (argExist(argc, argv, "alliesintrees") == TRUE) {
    serverSimSetAlliesInTrees(serverSim, true);
  }

  /* -overviewwindow <M>: which block of squares the map overview keeps
   * live. An unrecognised word warns and falls back to the stock
   * window, the same as the three view switches. */
  {
    OverviewWindow window = OVERVIEW_WINDOW_STOCK;
    int windowNum = findArg(argc, argv, "overviewwindow");
    if (windowNum != ARG_NOT_FOUND) {
      char modeStr[32];
      strncpy(modeStr, (char *)argv[windowNum], sizeof(modeStr) - 1);
      modeStr[sizeof(modeStr) - 1] = '\0';
      strlower(modeStr);
      if (strcmp(modeStr, "expanded") == 0) {
        window = overviewWindowExpanded;
      } else if (strcmp(modeStr, "classic") == 0) {
        window = overviewWindowClassic;
      } else if (strcmp(modeStr, "none") == 0) {
        window = overviewWindowNone;
      } else {
        WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                        "Unknown -overviewwindow '%s'; using %s", modeStr,
                        overviewWindowArgWord(OVERVIEW_WINDOW_STOCK));
        window = OVERVIEW_WINDOW_STOCK;
      }
    }
    serverSimSetOverviewWindow(serverSim, (uint8_t)window);
  }

  /* -lineofsight: buildings and stands of trees block sight inside the
   * live block. Applied before -classicmode so classic mode wins when
   * both are on the same command line. Only set when the flag is
   * present — the sim default is off. */
  if (argExist(argc, argv, "lineofsight") == TRUE) {
    serverSimSetLineOfSight(serverSim, (uint8_t)lineOfSightBuildingsAndTrees);
  }

  /* -positionalsound: sounds carry which side they are on and a banded
   * distance. Applied before -classicmode so classic mode wins when both
   * are on the same command line. Only set when the flag is present — the
   * sim default is off. */
  if (argExist(argc, argv, "positionalsound") == TRUE) {
    serverSimSetPositionalSound(serverSim, true);
  }

  /* -smartpingsoff: the whole server refuses CMD_PING. Set here, before
   * serverInstanceStartup, so the lobby snapshot captures it — a value set
   * after that is not in originalLobbySettings and the next reset to
   * defaults would turn pings back on. Only set when the flag is present;
   * the sim default is allowed. Classic mode does not touch this: smart
   * pings are not one of the seven settings it writes. */
  if (argExist(argc, argv, "smartpingsoff") == TRUE) {
    serverSimSetSmartPingsOff(serverSim, true);
  }

  /* -mappillheat: every game starts each pillbox at the speed its map file
   * gives it. Set here for the same reason as -smartpingsoff above: the
   * lobby snapshot has to capture it, because every map change puts the
   * setting back to the snapshot's value. */
  if (argExist(argc, argv, "mappillheat") == TRUE) {
    serverSimSetPillsStartHeated(serverSim, true);
  }

  /* -classicmode: the classic Bolo view. Applied after the three view
   * switches so it wins when both are on the same command line, and
   * before serverInstanceStartup so the lobby snapshot captures it.
   * Only set when the flag is present — the sim default is off. */
  if (argExist(argc, argv, "classicmode") == TRUE) {
    serverSimSetClassicMode(serverSim, true);
  }

  /* -nolobby: skip lobby, start running immediately (backward-compatible
   * mode). serverInstanceStartup runs SetLobbyEnabled(false) + StartGame
   * from cfg.skipLobby; emptyReset is force-disabled in this mode. */
  bool skipLobby = (argExist(argc, argv, "nolobby") == TRUE) || mapRotate;
  if (skipLobby) {
    emptyResetEnabled = false;
  }
  /* -teamsides: a no-lobby start puts teams 1 and 2 on the default side
   * pair, as a lobby start does. A lobby server already does this, so the
   * flag does nothing there. */
  bool teamSidesNoLobby = (argExist(argc, argv, "teamsides") == TRUE);
  if (teamSidesNoLobby && !skipLobby) {
    fprintf(stderr, "Note: -teamsides has an effect only with -nolobby; "
                    "a lobby already gives teams 1 and 2 their sides\n");
  }
  /* The setting is read once a frame from the first frame on, so the game
   * the startup below begins is already held. A lobby server never sets
   * it. emptyResetEnabled was turned off above for a no-lobby server, so
   * -noemptyreset is read from the command line again here: with it, the
   * empty time ends in a pause where the game stands, not a new game. */
  if (pauseWhenEmpty) {
    if (skipLobby) {
      bool newGame = (argExist(argc, argv, "noemptyreset") == FALSE);
      serverSimSetPauseWhenEmpty(serverSim, true);
      serverSimSetPauseWhenEmptyNewGame(serverSim, newGame);
      bool quits = argExist(argc, argv, "autoclose") == TRUE && !mapRotate;
      WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                      "Pause when empty: the game starts when a human player "
                      "joins. %d minute%s after the last human player leaves, %s",
                      emptyResetMins, emptyResetMins == 1 ? "" : "s",
                      quits     ? "the server quits (-autoclose)."
                      : newGame ? "a new game starts and waits."
                        : "the game is paused (-noemptyreset).");
    } else {
      WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                      "-pausewhenempty does nothing on a lobby server: the lobby already waits for players.");
    }
  }

  /* -maprotate needs a -mapdir to rotate through. */
  if (mapRotate && findArg(argc, argv, "mapdir") == ARG_NOT_FOUND) {
    WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER, "Error: -maprotate requires -mapdir");
#ifdef USING_SDL
    SDL_Quit();
#endif
    return 0;
  }

  /* -mapdir: build validated map list for rotation between rounds.
   * Skip if already built (the -mapdir without -map case builds it earlier). */
  {
    int argNum = findArg(argc, argv, "mapdir");
    if (argNum != ARG_NOT_FOUND && serverSimGetMapDirFiles(serverSim) == NULL) {
      /* -mapdir normally requires lobby mode (no-lobby has no round boundary
       * to rotate at). -maprotate is the exception: it is a no-lobby mode
       * built around rotating at each round end. */
      if (skipLobby && !mapRotate) {
        WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER,
                         "Error: -mapdir requires lobby mode (incompatible with -nolobby)");
#ifdef USING_SDL
        SDL_Quit();
#endif
        return 0;
      }
      if (serverSimMapDirBuild(serverSim, (char *)argv[argNum]) == FALSE) {
#ifdef USING_SDL
        SDL_Quit();
#endif
        return 0;
      }
    }
  }

  /* Load the process-global preferences document the shared winbolonet code
   * reads through (e.g. httpCreate's [WINBOLO.NET] Host). */
  prefsInit("WinBolo.json");
  {
    int argNum = findArg(argc, argv, "wbnhost");
    if (argNum != ARG_NOT_FOUND) {
      httpSetHostOverride((char *)argv[argNum]);
    }
  }

  /* Bot count + brain path resolution. Hoisted above instCfg so cfg
   * can carry them into serverInstanceStartup; the actual bot creation
   * (botManagerAddBot loop) still runs after startup. */
  int  numBots = 0;
  char brainPath[MAX_PATH];
  brainPath[0] = '\0';
  {
    int argNum = findArg(argc, argv, "bots");
    if (argNum != ARG_NOT_FOUND) {
      numBots = atoi((char *)argv[argNum]);
      if (numBots < 0) numBots = 0;
      if (numBots > MAX_TANKS) numBots = MAX_TANKS;
    }
    argNum = findArg(argc, argv, "brain");
    if (argNum != ARG_NOT_FOUND) {
      strncpy(brainPath, (char *)argv[argNum], MAX_PATH - 1);
      brainPath[MAX_PATH - 1] = '\0';
    }

    /* Bot naming pools: a custom file via -botnames, or pool labels
     * from the shipped data/bot_names.json (-botnames "Classic AI,
     * Famous Painters"), otherwise the whole shipped file. These supply
     * the themed names for the auto-add loop below. Bot names travel on
     * the wire as strings, so a server's choice of pool is always
     * rendered correctly on every client regardless of which file the
     * client has. A file that cannot be loaded falls back to the
     * built-in names; lobbyBotPoolsLoadFromArg has the rules. */
    {
      int bnArg = findArg(argc, argv, "botnames");
      const char *bnValue = NULL;
      LobbyBotPoolLoadStats poolStats;
      bool poolsLoaded;
      if (bnArg != ARG_NOT_FOUND) {
        if (argv[bnArg][0] != '-') {
          bnValue = (const char *)argv[bnArg];
        } else {
          /* "-botnames -bots 4": the next word is a switch, not a value. */
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                          "Warning: -botnames given with no value; "
                          "using every pool");
        }
      }
      poolsLoaded = lobbyBotPoolsLoadFromArg(bnValue, NULL, stderr,
                                             &poolStats);
      if (poolsLoaded) {
        WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                        "Loaded %d bot name pool(s)", poolStats.poolsKept);
      }
      /* The sim was made further up, before these pools were loaded, so
       * the catalogue copy it took then holds the built-in pools. Take it
       * again so joiners are offered the pools loaded here. */
      serverSimRefreshBotPools(serverSim);
    }
    /* No -brain: find the default brain when AI is enabled, so lobby "Add
     * Bot" requests have a brain to use, or when -bots asks for bots. -ai
     * is left as given (serverSimStartWantsDefaultBrain). */
    if (serverSimStartWantsDefaultBrain(brainPath[0] != '\0', ai != aiNone,
                                        numBots)) {
      static const char *candidates[] = {
        "Brains/GoalHunter/init.lua",
        "brains/GoalHunter/init.lua",
        "data/Brains/GoalHunter/init.lua",
      };
      int c;
      for (c = 0; c < 3; c++) {
        FILE *f = fopen(candidates[c], "r");
        if (f) {
          fclose(f);
          strncpy(brainPath, candidates[c], MAX_PATH - 1);
          brainPath[MAX_PATH - 1] = '\0';
          WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                          "Auto-discovered brain: %s", brainPath);
          break;
        }
      }
    }
  }

  /* The bot worker pool and the per-brain overrides, before the startup
     below. A startup that skips the lobby builds the seats a scenario's
     template asks for and starts the round inside itself, so the pool has
     to be up and the overrides in place before the first brain is made.
     None of this reads the sim — the pool init takes a thread count and
     the overrides are process-wide — so early costs nothing. The -bots
     loop that adds the operator's own bots still runs after the startup. */
  {
    int threadsArg = 0;
    int argNum = findArg(argc, argv, "threads");
    if (argNum != ARG_NOT_FOUND) {
      threadsArg = atoi((char *)argv[argNum]);
    }
    /* Determinism aids for A/B measurement runs. Neither has any effect
     * unless asked for, and both are honest about what they are: the tier pin
     * changes what the brain DOES, the Lua seed changes what it draws. Timing
     * telemetry keeps reporting real measured values either way. */
    {
      int argNum = findArg(argc, argv, "brain-tier");
      if (argNum != ARG_NOT_FOUND) {
        int tier = atoi((char *)argv[argNum]);
        if (tier < 1 || tier > 10) {
          WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER,
                           "-brain-tier must be 1..10 (got %d)", tier);
          return 0;
        }
        botManagerSetBrainTierOverride(tier);
        WB_CONSOLE_INFO(WB_LOG_CAT_SERVER, "Brain capacity tier pinned to %d "
                                           "(dynamic controller disabled)", tier);
      }
      /* -brain-tier-player <player>:<tier>, repeatable (test only): pin one
       * player's tier for the whole game. Wins over -brain-tier and over the
       * host tier for that player. */
      {
        int ai;
        for (ai = 0; ai + 1 < argc; ai++) {
          int pl = -1, tr = -1;
          char extra;
          if (!argIsFlag((char *)argv[ai], "brain-tier-player")) continue;
          if (sscanf((char *)argv[ai + 1], "%d:%d%c", &pl, &tr, &extra) != 2
              || tr < 1 || tr > 10 || !botManagerSetBrainTierPlayer(pl, tr)) {
            fprintf(stderr, "-brain-tier-player must be <player 0..%d>:<tier 1..10> (got %s)\n",
                    MAX_TANKS - 1, (char *)argv[ai + 1]);
            return 0;
          }
          fprintf(stderr, "Brain capacity tier of player %d pinned to %d\n", pl, tr);
        }
      }
      argNum = findArg(argc, argv, "brain-lua-seed");
      if (argNum != ARG_NOT_FOUND) {
        long ls = strtol((char *)argv[argNum], NULL, 0);
        botManagerSetBrainLuaSeed(ls);
        WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                        "Brain math.random seeded from %ld (+ player number)", ls);
      }
      argNum = findArg(argc, argv, "brain-lag-ms");
      if (argNum != ARG_NOT_FOUND) {
        int rtt = atoi((char *)argv[argNum]);
        int down = 0, up = 0;
        if (rtt < 0 || rtt > BOT_LAG_MAX_RTT_MS) {
          fprintf(stderr, "-brain-lag-ms must be 0..%d (got %d)\n",
                  BOT_LAG_MAX_RTT_MS, rtt);
          return 0;
        }
        botManagerSetBrainLagMs(rtt);
        botLagSplitFrames(rtt, &down, &up);
        fprintf(stderr, "Brain lag: round trip %d ms = snapshots %d frame(s) "
                        "late, inputs %d frame(s) late\n", rtt, down, up);
      }
      /* NOTE: argExist prepends the "-" itself — passing the name with a
       * leading dash made it look for "--brain-no-budget-kill" and the flag
       * was silently dead (found 20260831: killbot.log full of 3ms kills in
       * runs that passed it). */
      if (argExist(argc, argv, "brain-no-budget-kill") == TRUE) {
        /* Reuses the slow-mo path: a 1000 ms budget, which no real tick
         * approaches, so the watchdog never truncates a think mid-computation
         * -- including the abort-flag polls inside the C pathfinder and
         * worldsim, which otherwise cut their results at a wall-clock-
         * dependent instruction. Still finite, so a genuinely hung brain is
         * aborted rather than hanging the server. */
        botManagerSetSlowMoDebug(1);
        WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                        "Brain budget kill disabled (1000 ms per-bot budget); "
                        "consecutive-crash kick also suppressed");
      }
      argNum = findArg(argc, argv, "brain-sim-reserve");
      if (argNum != ARG_NOT_FOUND) {
        if (!botManagerSetSimReserve((char *)argv[argNum])) {
          fprintf(stderr, "-brain-sim-reserve: expected auto or a ms value 0..20 (got '%s')\n",
                  (char *)argv[argNum]);
          return 0;
        }
        fprintf(stderr, "Brain sim reserve: %s%s\n", (char *)argv[argNum],
                strcmp((char *)argv[argNum], "auto") == 0 ? "" : " ms (fixed)");
      }
      argNum = findArg(argc, argv, "brain-model-clock");
      if (argNum != ARG_NOT_FOUND) {
        if (!botManagerSetModelClock((char *)argv[argNum])) {
          fprintf(stderr, "-brain-model-clock: unknown profile '%s' (profiles: %s)\n",
                  (char *)argv[argNum], botManagerModelClockProfiles());
          return 0;
        }
        /* The no-kill watchdog of -brain-no-budget-kill: never truncate a
         * think, no consecutive-crash kick. */
        botManagerSetSlowMoDebug(1);
        fprintf(stderr, "Brain model clock on, profile %s: the brain plans on "
                        "model time; wall-time budget kill and crash kick off\n",
                (char *)argv[argNum]);
      }
      argNum = findArg(argc, argv, "brain-model-kill");
      if (argNum != ARG_NOT_FOUND) {
        if (!botManagerSetModelKill((char *)argv[argNum])) {
          fprintf(stderr, "-brain-model-kill: expected on or off (got '%s')\n",
                  (char *)argv[argNum]);
          return 0;
        }
        if (!botManagerGetModelClockOn()) {
          fprintf(stderr, "-brain-model-kill: no effect without -brain-model-clock\n");
        }
      }
      /* The model kill needs the JIT off (the hook must fire). */
      luaBrainSetDefaultJitOff(botManagerGetModelKillOn());
      if (botManagerGetModelClockOn()) {
        fprintf(stderr, "Brain model kill %s\n",
                botManagerGetModelKillOn()
                    ? "on: a think is killed when its model time reaches the model target"
                    : "off: no think is killed");
      }
    }
    if (!botManagerInit(threadsArg)) {
      WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER, "Error initializing bot manager");
#ifdef USING_SDL
      SDL_Quit();
#endif
      return 0;
    }
  }

  {
    ServerInstanceConfig instCfg;
    UploadPolicy uploadPolicy = UPLOAD_POLICY_ALLOW;
    uint8_t      uploadMaxFiles = 0;        /* 0 = leave transport default */
    uint32_t     uploadMaxStorageBytes = 0; /* 0 = leave transport default */
    const char  *uploadDir = NULL;          /* NULL = <map root>/Uploads */
    uint8_t     scriptUploadMaxFiles = 0;        /* 0 = leave transport default */
    uint32_t     scriptUploadMaxStorageBytes = 0; /* 0 = leave transport default */
    const char  *scriptUploadDir = NULL;

    {
      int policyArg = findArg(argc, argv, "uploadpolicy");
      if (policyArg != ARG_NOT_FOUND) {
        char policyStr[32];
        strncpy(policyStr, (char *)argv[policyArg], sizeof(policyStr) - 1);
        policyStr[sizeof(policyStr) - 1] = '\0';
        strlower(policyStr);
        if (strcmp(policyStr, "off") == 0) {
          uploadPolicy = UPLOAD_POLICY_OFF;
        } else if (strcmp(policyStr, "allow") == 0) {
          uploadPolicy = UPLOAD_POLICY_ALLOW;
        } else if (strcmp(policyStr, "persist") == 0) {
          uploadPolicy = UPLOAD_POLICY_PERSIST;
        } else {
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                          "Unknown -uploadpolicy '%s'; using allow", policyStr);
          uploadPolicy = UPLOAD_POLICY_ALLOW;
        }
      }
    }
    {
      int filesArg = findArg(argc, argv, "uploadmaxfiles");
      if (filesArg != ARG_NOT_FOUND) {
        int v = atoi((char *)argv[filesArg]);
        if (v < 1) {
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                          "-uploadmaxfiles %d out of range; clamping to 1", v);
          v = 1;
        } else if (v > 255) {
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                          "-uploadmaxfiles %d out of range; clamping to 255", v);
          v = 255;
        }
        uploadMaxFiles = (uint8_t)v;
      }
    }
    {
      /* 4095, not 4096: the cap is held as bytes in a uint32_t, and 4096 MB
         is 2^32, which wraps to 0 and would read as "keep the default". */
      int storageArg = findArg(argc, argv, "uploadmaxstorage");
      if (storageArg != ARG_NOT_FOUND) {
        int v = atoi((char *)argv[storageArg]);
        if (v < 1) {
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                          "-uploadmaxstorage %d out of range; clamping to 1", v);
          v = 1;
        } else if (v > 4095) {
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                          "-uploadmaxstorage %d out of range; clamping to 4095", v);
          v = 4095;
        }
        uploadMaxStorageBytes = (uint32_t)v * 1024u * 1024u;
      }
    }
    {
      int dirArg = findArg(argc, argv, "uploaddir");
      if (dirArg != ARG_NOT_FOUND) {
        uploadDir = (const char *)argv[dirArg];
      }
    }
    {
      int dirArg = findArg(argc, argv, "scriptuploaddir");
      if (dirArg != ARG_NOT_FOUND) {
        scriptUploadDir = (const char *)argv[dirArg];
      }
    }
    {
      int filesArg = findArg(argc, argv, "scriptuploadmaxfiles");
      if (filesArg != ARG_NOT_FOUND) {
        int v = atoi((char *)argv[filesArg]);
        if (v < 1) {
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                          "-scriptuploadmaxfiles %d out of range; clamping to 1", v);
          v = 1;
        } else if (v > 255) {
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                          "-scriptuploadmaxfiles %d out of range; clamping to 255", v);
          v = 255;
        }
        scriptUploadMaxFiles = (uint8_t)v;
      }
    }
    {
      /* 4095, not 4096: the cap is held as bytes in a uint32_t, and 4096 MB
         is 2^32, which wraps to 0 and would read as "keep the default". */
      int storageArg = findArg(argc, argv, "scriptuploadmaxstorage");
      if (storageArg != ARG_NOT_FOUND) {
        int v = atoi((char *)argv[storageArg]);
        if (v < 1) {
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                          "-scriptuploadmaxstorage %d out of range; clamping to 1", v);
          v = 1;
        } else if (v > 4095) {
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                          "-scriptuploadmaxstorage %d out of range; clamping to 4095", v);
          v = 4095;
        }
        scriptUploadMaxStorageBytes = (uint32_t)v * 1024u * 1024u;
      }
    }

    memset(&instCfg, 0, sizeof(instCfg));
    instCfg.udpPort             = port;
    instCfg.bindAddr            = useAddr;
    instCfg.password            = pass;
    instCfg.maxPlayers          = (BYTE)maxPlayers;
    instCfg.maxSpectators       = (BYTE)maxSpectators;
    instCfg.specDelaySeconds    = (uint16_t)specDelay;
    instCfg.acceptRemoteClients = TRUE;
    instCfg.useWbn              = (argExist(argc, argv, "nowinbolonet") == FALSE);
    instCfg.compTanks           = (BYTE)ai;
    instCfg.useTracker          = sTrackerUse;
    instCfg.trackerAddr         = sTrackerAddr;
    instCfg.trackerPort         = sTrackerPort;
    instCfg.uploadPolicy          = uploadPolicy;
    instCfg.uploadMaxFiles        = uploadMaxFiles;
    instCfg.uploadMaxStorageBytes = uploadMaxStorageBytes;
    instCfg.uploadPersistDir      = uploadDir;
    instCfg.scriptUploadPolicy          = scriptUploadPolicy;
    instCfg.scriptUploadMaxFiles        = scriptUploadMaxFiles;
    instCfg.scriptUploadMaxStorageBytes = scriptUploadMaxStorageBytes;
    instCfg.scriptUploadDir             = scriptUploadDir;
    instCfg.noScriptSharing             =
        (argExist(argc, argv, "noscriptsharing") == TRUE);
    instCfg.skipLobby           = skipLobby;
    instCfg.teamSidesNoLobby    = skipLobby && teamSidesNoLobby;
    instCfg.emptyResetEnabled   = emptyResetEnabled;
    instCfg.hasPassword         = (pass[0] != '\0');
    instCfg.botBrainPath        = (brainPath[0] != '\0') ? brainPath : NULL;
    instCfg.botAiType           = (BYTE)ai;
    instCfg.autoLockOnGameStart = autoLockOnGameStart;
    instCfg.ranked              = ranked;
    instCfg.openHost            = openHost;
    instCfg.allowGuests         = allowGuests;
    instCfg.serverLocks         = serverLocks;
    {
      bool natPunchOptOut = (argExist(argc, argv, "no-natpunch") == TRUE);
      instCfg.useNatPortmap   = (argExist(argc, argv, "upnp") == TRUE);
      instCfg.useNatKeepalive = sTrackerUse && !natPunchOptOut;
    }
    /* LAN mDNS advertising is opt-in for dedicated servers (the memset
     * above leaves it false by default); -mdns turns it on. */
    instCfg.mdnsAdvertise = (argExist(argc, argv, "mdns") == TRUE);
    /* Voice is forwarded by default (the memset above leaves the mode
     * serverVoiceOn, so no switch at all needs no code here). -voice <mode>
     * names one of the three modes; an unknown word warns and leaves it on,
     * the same shape -pillview uses. serverVoiceProximity is not
     * implemented: a server set to it forwards voice exactly as "on" does. */
    {
      int voiceNum = findArg(argc, argv, "voice");
      if (voiceNum != ARG_NOT_FOUND) {
        char voiceStr[32];
        strncpy(voiceStr, (char *)argv[voiceNum], sizeof(voiceStr) - 1);
        voiceStr[sizeof(voiceStr) - 1] = '\0';
        strlower(voiceStr);
        if (strcmp(voiceStr, "off") == 0) {
          instCfg.voiceMode = serverVoiceOff;
        } else if (strcmp(voiceStr, "on") == 0) {
          instCfg.voiceMode = serverVoiceOn;
        } else if (strcmp(voiceStr, "proximity") == 0) {
          instCfg.voiceMode = serverVoiceProximity;
        } else {
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                          "Unknown -voice '%s'; using on", voiceStr);
          instCfg.voiceMode = serverVoiceOn;
        }
      }
      /* -no-voice (either dash form) is the older spelling of -voice off.
       * Read after -voice so it wins when both are on the command line: it
       * is the narrower statement, and the one an existing script is most
       * likely to be carrying. */
      if (argExist(argc, argv, "no-voice") == TRUE ||
          argExist(argc, argv, "-no-voice") == TRUE) {
        instCfg.voiceMode = serverVoiceOff;
      }
    }
    /* -name / -desc: what the game finder shows for this server in place of
     * its address. Without the flag, the same [HOSTING] keys a client host
     * keeps in its WinBolo.json, so an operator can set them once in the
     * file instead. The sim's setters sanitise and cut both; static because
     * instCfg only points at them. */
    {
      static char serverNameBuf[256];
      static char serverDescBuf[1024];
      int nameNum = findArg(argc, argv, "name");
      int descNum = findArg(argc, argv, "desc");
      if (nameNum != ARG_NOT_FOUND) {
#ifdef _WIN32
        if (!serverArgUtf8(argc, nameNum, serverNameBuf,
                           sizeof(serverNameBuf)))
#endif
        snprintf(serverNameBuf, sizeof(serverNameBuf), "%s",
                 (char *)argv[nameNum]);
      } else {
        prefsGetString("HOSTING", "Server Name", "", serverNameBuf,
                       sizeof(serverNameBuf));
      }
      if (descNum != ARG_NOT_FOUND) {
#ifdef _WIN32
        if (!serverArgUtf8(argc, descNum, serverDescBuf,
                           sizeof(serverDescBuf)))
#endif
        snprintf(serverDescBuf, sizeof(serverDescBuf), "%s",
                 (char *)argv[descNum]);
      } else {
        prefsGetString("HOSTING", "Server Description", "", serverDescBuf,
                       sizeof(serverDescBuf));
      }
      instCfg.serverName        = serverNameBuf;
      instCfg.serverDescription = serverDescBuf;
    }
    /* A server that skips the lobby starts its round inside the startup
       below, so the scenario's own settings have to be in force before it:
       the round is built and the first tanks placed in there, and a game
       type set afterwards would never be asked for. A lobby server takes
       them further down instead, with the seating, after the startup has
       snapshotted the operator's own settings for the empty-lobby reset. */
    if (scenarioHost != NULL && skipLobby) {
      serverSimScenarioApplyLobbyRules(serverSim);
    }
    /* The overrun lines on the console at 1:00 of a round and every five
       minutes after. Only the dedicated server prints them; a game hosted
       from a client links the same tick and writes only the log record. */
    serverLifecycleSetOverrunConsolePrint(true);
    /* -asap runs the frames back-to-back with no 20 ms clock, so a frame of
       more than 20 ms is not late for anything: no log_SlowTick records. */
    serverLifecycleSetSlowTickRecord(!isAsap);
    if (serverInstanceStartup(serverSim, &instCfg) == FALSE) {
      WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER, "Error creating network transport");
      scenarioHostDetach(scenarioHost);
      serverSimDestroy(serverSim);
#ifdef USING_SDL
      SDL_Quit();
#endif
      return 0;
    }
    /* Bot Hosts: other machines that run this server's bot brains (with a
     * key or a list), and the players' own computers (unless
     * -noplayerbothosts). */
    {
      int argNum = findArg(argc, argv, "bothostkey");
      if (argNum != ARG_NOT_FOUND) {
        if (!transportUdpServerSetBotHostKey(serverSim, argv[argNum])) {
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER, "Bot Host key not used");
        }
      }
      argNum = findArg(argc, argv, "bothosts");
      if (argNum != ARG_NOT_FOUND) {
        if (!transportUdpServerSetBotHostList(serverSim, argv[argNum])) {
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER, "Bot Host list not used");
        }
      }
      /* For the -bothostsonly warning below: the options are cleared once
       * the transport has its copy. */
      bool botPoolOn = sBotPoolOpts.on;
      /* The bot pool: this server registers with the tracker, and the
       * pool's hosts may join. Only these options turn it on. */
      if (sBotPoolOpts.on) {
        if (!transportUdpServerSetBotPool(serverSim, sBotPoolOpts.host,
                                          sBotPoolOpts.port,
                                          &sBotPoolOpts.key,
                                          sBotPoolOpts.keyId,
                                          sBotPoolOpts.region)) {
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER, "Bot pool not used");
        }
        /* The transport holds its own copy. */
        memset(&sBotPoolOpts, 0, sizeof(sBotPoolOpts));
      }
      transportUdpServerSetPlayerBotHosts(
          serverSim, !argExist(argc, argv, "noplayerbothosts"));
      if (noLocalBots && argExist(argc, argv, "noplayerbothosts") &&
          findArg(argc, argv, "bothostkey") == ARG_NOT_FOUND &&
          findArg(argc, argv, "bothosts") == ARG_NOT_FOUND &&
          !botPoolOn) {
        WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                        "Warning: -bothostsonly with -noplayerbothosts and no "
                        "-bothostkey, -bothosts or -botpool: no Bot Host can "
                        "join, so no bot can run in this game");
      }
      {
        int smallSlots = -1; /* -1: the default */
        double bias = -1.0;
        int smallArg = findArg(argc, argv, "bothost-small-slots");
        int biasArg = findArg(argc, argv, "bothost-small-bias");
        if (smallArg != ARG_NOT_FOUND && smallArg < argc) {
          smallSlots = atoi(argv[smallArg]);
        }
        if (biasArg != ARG_NOT_FOUND && biasArg < argc) {
          bias = atof(argv[biasArg]);
        }
        if (smallArg != ARG_NOT_FOUND || biasArg != ARG_NOT_FOUND) {
          transportUdpServerSetBotHostPlacement(smallSlots, bias);
        }
      }
      {
        int refMs = -1, maxMs = -1; /* -1: the default */
        int refArg = findArg(argc, argv, "bothost-lag-ref-ms");
        int maxArg = findArg(argc, argv, "bothost-lag-max-ms");
        if (refArg != ARG_NOT_FOUND && refArg < argc) {
          refMs = atoi(argv[refArg]);
        }
        if (maxArg != ARG_NOT_FOUND && maxArg < argc) {
          maxMs = atoi(argv[maxArg]);
        }
        if (refArg != ARG_NOT_FOUND || maxArg != ARG_NOT_FOUND) {
          transportUdpServerSetBotHostLag(refMs, maxMs);
        }
      }
      {
        /* The overrun move of the placement; -1: the default. */
        BotHostOverrunFlags f;
        static const char *const dnames[4] = {
            "bothost-overrun-pct", "bothost-overrun-emergency-pct",
            "bothost-overrun-gain", "bothost-overrun-stay-factor"};
        static const char *const inames[7] = {
            "bothost-overrun-stay-secs", "bothost-overrun-window-secs",
            "bothost-overrun-step-secs", "bothost-free-sample-secs",
            "bothost-free-history-secs", "bothost-overrun-step-min-secs",
            "bothost-free-batch"};
        double *dvals[4];
        int *ivals[7];
        bool any = false;
        int k, a;
        f.pct = f.emergencyPct = f.gain = f.stayFactor = -1.0;
        f.staySecs = f.windowSecs = f.stepSecs = -1;
        f.freeSampleSecs = f.freeHistorySecs = -1;
        f.stepMinSecs = f.freeBatch = -1;
        dvals[0] = &f.pct;
        dvals[1] = &f.emergencyPct;
        dvals[2] = &f.gain;
        dvals[3] = &f.stayFactor;
        ivals[0] = &f.staySecs;
        ivals[1] = &f.windowSecs;
        ivals[2] = &f.stepSecs;
        ivals[3] = &f.freeSampleSecs;
        ivals[4] = &f.freeHistorySecs;
        ivals[5] = &f.stepMinSecs;
        ivals[6] = &f.freeBatch;
        for (k = 0; k < 4; k++) {
          a = findArg(argc, argv, dnames[k]);
          if (a != ARG_NOT_FOUND && a < argc) {
            *dvals[k] = atof(argv[a]);
            any = true;
          }
        }
        for (k = 0; k < 7; k++) {
          a = findArg(argc, argv, inames[k]);
          if (a != ARG_NOT_FOUND && a < argc) {
            *ivals[k] = atoi(argv[a]);
            any = true;
          }
        }
        if (any) transportUdpServerSetBotHostOverrun(&f);
      }
      {
        /* Dynamic bot slots; -1: the default. -bothost-keel gives the
         * KEEL value of each (today's fixed slots), and a flag given as
         * well still counts. */
        BotHostDynamicFlags d;
        static const char *const names[11] = {
            "bothost-dynamic-slots", "botcapacity-max",
            "bothost-client-start", "bothost-raise-reserve-pct",
            "bothost-client-reserve-pct", "bothost-raise-lag-max-ms",
            "bothost-raise-step", "bothost-raise-after-cut-secs",
            "bothost-carry-limit", "bothost-reserve-recent-secs",
            "bothost-dynamic-above-limit"};
        int *vals[11];
        int k, a;
        botHostDynamicFlagsInit(&d);
        if (argExist(argc, argv, "bothost-keel") == TRUE) {
          botHostDynamicFlagsKeel(&d);
        }
        /* -botcapacity is the server's ceiling too, unless
         * -botcapacity-max is given. */
        if (botCapacityOverride >= 0 && d.serverMax < 0) {
          d.serverMax = botCapacityOverride;
        }
        vals[0] = &d.dynamic;
        vals[1] = &d.serverMax;
        vals[2] = &d.clientStart;
        vals[3] = &d.raiseReservePct;
        vals[4] = &d.clientReservePct;
        vals[5] = &d.raiseLagMaxMs;
        vals[6] = &d.raiseStep;
        vals[7] = &d.raiseAfterCutSecs;
        vals[8] = &d.carryLimit;
        vals[9] = &d.reserveRecentSecs;
        vals[10] = &d.aboveLimit;
        for (k = 0; k < 11; k++) {
          a = findArg(argc, argv, names[k]);
          if (a != ARG_NOT_FOUND && a < argc) *vals[k] = atoi(argv[a]);
        }
        /* A determinism run (-seed with -brain-lua-seed and
         * -brain-no-budget-kill) gives one canonical game: its slots must
         * not follow the machine's free CPU. */
        {
          int run = botHostDynamicForRun(
              d.dynamic, argExist(argc, argv, "seed") == TRUE,
              argExist(argc, argv, "brain-lua-seed") == TRUE,
              argExist(argc, argv, "brain-no-budget-kill") == TRUE);
          if (run == 0 && d.dynamic != 0) {
            WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                            "[bothost] dynamic slots are off in a "
                            "determinism run");
          }
          d.dynamic = run;
        }
        if (noLocalBots) {
          /* The server's own limit stays 0, dynamic slots or not. */
          if (d.serverMax > 0) {
            WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                            "Note: -botcapacity-max is 0 with -bothostsonly; "
                            "the server runs no bot itself");
          }
          d.serverMax = 0;
        }
        transportUdpServerSetBotHostDynamic(&d);
      }
      transportUdpServerSetBotHostRecord(
          argExist(argc, argv, "record-bothost-data"));
      transportUdpServerSetBotHostNoMove(
          argExist(argc, argv, "bothost-nomove"));
      {
        int a = findArg(argc, argv, "bothost-stale-keys-ms");
        if (a != ARG_NOT_FOUND && a < argc) {
          serverSimSetBotHostStaleKeysMs(atoi(argv[a]));
        }
      }
      transportUdpServerSetBotHostSpreadEven(
          argExist(argc, argv, "bothost-spread-even"));
      {
        /* -bothost-code official|custom, official by default. */
        int a = findArg(argc, argv, "bothost-code");
        bool custom = false;
        if (a != ARG_NOT_FOUND && a < argc) {
          if (SDL_strcasecmp(argv[a], "custom") == 0) {
            custom = true;
          } else if (SDL_strcasecmp(argv[a], "official") != 0) {
            WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                            "-bothost-code: \"%s\" is not official or "
                            "custom; official is used", argv[a]);
          }
        }
        transportUdpServerSetBotHostCode(custom);
      }
      {
        /* -bothost-enforce-server-limit <0|1>, 1 by default. */
        int a = findArg(argc, argv, "bothost-enforce-server-limit");
        transportUdpServerSetBotHostEnforceServerLimit(
            a == ARG_NOT_FOUND || a >= argc || atoi(argv[a]) != 0);
      }
      {
        /* -bothost-slots name=N, once per host; several allowed. */
        int k;
        for (k = 1; k < argc; k++) {
          char err[160];
          if (!argIsFlag(argv[k], "bothost-slots")) continue;
          if (k + 1 >= argc) {
            WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                            "-bothost-slots: no name=N after it; ignored");
            break;
          }
          if (!transportUdpServerAddBotHostSlots(argv[k + 1], err,
                                                 sizeof(err))) {
            WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                            "-bothost-slots: %s; ignored", err);
          } else {
            WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                            "-bothost-slots: %s", argv[k + 1]);
          }
          k++;
        }
      }
    }
    /* Say what the finder will show, after the sanitising, so an operator
     * sees a name that came out shorter or cleaner than typed. */
    if (serverSimGetServerName(serverSim)[0] != '\0') {
      WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                      "Server name: %s", serverSimGetServerName(serverSim));
    }
    if (serverSimGetServerDescription(serverSim)[0] != '\0') {
      size_t descLen = strlen(serverSimGetServerDescription(serverSim));
      size_t descRoom = infoReplyServerDescRoom(serverSim);
      WB_CONSOLE_INFO(WB_LOG_CAT_SERVER, "Server description: %s",
                      serverSimGetServerDescription(serverSim));
      /* The reply is capped at one 1024-byte packet, and a long scenario
       * and mod list leave less room for the description. Checked against
       * the scripts this round starts with; a later pick can change it. */
      if (descLen > descRoom) {
        WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                        "Note: the game finder gets at most the first %u of the "
                        "description's %u bytes; the scenario and mod names fill "
                        "the rest of the reply.",
                        (unsigned)descRoom, (unsigned)descLen);
      }
    }

#if WB_ENABLE_NETIMPAIR
    {
      int impairArg = findArg(argc, argv, "netimpair");
      if (impairArg != ARG_NOT_FOUND && argv[impairArg][0] != '-') {
        transportUdpServerSetNetImpair((char *)argv[impairArg]);
      }
    }
#endif
  }
  bool dontSendLog = argExist(argc, argv, "dontsendlog");

  /* Log file recording — configure the sim's wantLogging /
   * userLogFileName state, then register the dedicated-server log
   * subscriber. The subscriber's sync-replay opens the log on the
   * current phase (LOBBY for lobby mode, RUNNING for no-lobby). */
  if (argExist(argc, argv, "log") == TRUE) {
    int logArg = findArg(argc, argv, "log");
    char userLogFile[MAX_PATH] = {0};
    if (logArg != ARG_NOT_FOUND && argv[logArg][0] != '-') {
      strncpy(userLogFile, (char *)argv[logArg], MAX_PATH - 1);
    }
    serverSimSetWantLogging(serverSim, true);
    if (userLogFile[0] != '\0') {
      serverSimSetUserLogFileName(serverSim, userLogFile);
    }
    serverDedicatedLogInstall(serverSim, dontSendLog);
    /* -servelog on|off overrides the round-log serve policy. Left out, the
     * mode the install just reset to decides: serve unless winbolo.net is
     * running. Set after the install, which clears it. */
    {
      int serveArg = findArg(argc, argv, "servelog");
      if (serveArg != ARG_NOT_FOUND && argv[serveArg][0] != '-') {
        char serveVal[16] = {0};
        strncpy(serveVal, (char *)argv[serveArg], sizeof(serveVal) - 1);
        strlower(serveVal);
        if (strcmp(serveVal, "on") == 0) {
          serverDedicatedLogSetServeMode(ROUND_LOG_SERVE_ON);
        } else if (strcmp(serveVal, "off") == 0) {
          serverDedicatedLogSetServeMode(ROUND_LOG_SERVE_OFF);
        } else {
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                          "-servelog: expected \"on\" or \"off\", got \"%s\" - using the default",
                          serveVal);
        }
      }
    }
  }


  /* The lobby the scenario asks for. Its template reached the sim at the
     attach far above; seating it is the separate step made wherever a lobby
     is built, and a server booting on this map is one of those points — the
     two callers inside the sim are a map being committed and a lobby
     resetting once the last player leaves, and a fresh boot is neither.

     Here rather than beside the attach because a team the template fields
     with no brain of its own falls back to the server's, and that path and
     the bot AI level are written into the sim by the startup above.

     Before the operator's -bots, which take the seats above these.

     The headless makes the same call after its own player has joined: that
     binary plays as well as hosts and its player has to hold slot 0, which
     bots seated first would take. Nobody plays from here — every
     participant joins over the wire — so there is no slot to keep back.

     Not on a server that skipped the lobby: its round started inside the
     startup above, and the startup seated the template itself on the way in
     so the round could build a tank for every fielded seat. Seating again
     now would empty those seats and rebuild them inside a round already
     running, leaving the scenario's own bots with no tanks.

     A map with no scenario has no template and this seats nothing. */
  /* And the lobby's own settings, in the order a map commit does the two:
     the map change seats the template and the rules follow it. Without this
     a server booted onto a scripted map stays on the operator's game type,
     so gameTypeResolve is never asked and the game the scenario declares is
     ignored for the whole run. A server that skipped the lobby has already
     had them applied, above the startup where its round begins; the call
     here then finds the lobby on the scripted type already and changes
     nothing. */
  if (scenarioHost != NULL) {
    if (!skipLobby) {
      serverSimScenarioSeatLobby(serverSim);
    }
    serverSimScenarioApplyLobbyRules(serverSim);
  }

  /* botBrainPath + botAiType were already pushed into the sim via the
   * cfg block above; the loop below only needs to spawn the configured
   * bot count (numBots / brainPath resolved earlier). */
  {
    /* Runs whenever a brain is available — NOT gated on -bots N. The debug/
     * profile flag handling inside must also cover servers whose bots come
     * from elsewhere (hosts adding lobby bots): -brain-debug used to be
     * silently ignored without -bots. With numBots == 0 the spawn/team
     * loops below are natural no-ops. */
    /* A ranked game has no bots: turning ranked on in the lobby removes
     * them (LST_RANKED). Read from the sim, not -ranked: operator mods or
     * an attached scenario have already taken the lobby out of ranked. */
    if (numBots > 0 && serverSimGetRanked(serverSim)) {
      WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                      "Warning: -bots %d ignored: a ranked game has no "
                      "bots", numBots);
      numBots = 0;
    }
    if (brainPath[0] != '\0') {
      int i;
      /* Brain debug / profiling flags. Canonical names are -brain-debug and
       * -brain-profile-log; -braindebug and -profile-log are kept as legacy
       * aliases. Computed up front because both imply the unsafe sandbox
       * opt-out below.
       *
       * Headless server: only -brain-profile-log (file output) is meaningful.
       * There's no -profile flag here — the in-memory Y-panel it drives is a
       * BrainTest windowed feature, not something a dedicated server uses. */
      bool profileLog = (argExist(argc, argv, "brain-profile-log") == TRUE)
                     || (argExist(argc, argv, "-brain-profile-log") == TRUE)
                     || (argExist(argc, argv, "profile-log") == TRUE)
                     || (argExist(argc, argv, "-profile-log") == TRUE);
      bool brainDebug = (argExist(argc, argv, "brain-debug") == TRUE)
                     || (argExist(argc, argv, "-brain-debug") == TRUE)
                     || (argExist(argc, argv, "braindebug") == TRUE)
                     || (argExist(argc, argv, "-braindebug") == TRUE);
      /* Brains run in the restricted Lua sandbox by default. -allow-unsafe-brains
       * opens the full standard library for trusted brain authors. -brain-debug
       * and -brain-profile-log also need it: they direct the brain to write its
       * print2_bot<N>.log / optimize.log / performance.ticks.log into
       * debug_sessions/, which lives outside the brain directory the sandbox
       * jails io.open to — without the opt-out those writes are rejected and the
       * logs never appear. Set BEFORE the bots are created so each VM constructs
       * with the chosen policy. */
      bool allowUnsafeExplicit = (argExist(argc, argv, "allow-unsafe-brains") == TRUE)
                              || (argExist(argc, argv, "-allow-unsafe-brains") == TRUE);
      luaBrainsSetAllowUnsafe(allowUnsafeExplicit || profileLog || brainDebug);
      /* Make the implied sandbox opt-out loud: an operator who passed only a
       * debug/profile flag (not -allow-unsafe-brains itself) has just had the
       * brain sandbox turned OFF as a side effect, so say so explicitly. */
      if (!allowUnsafeExplicit && (profileLog || brainDebug)) {
        WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                        "Note: %s implies -allow-unsafe-brains — the Lua brain sandbox "
                        "is now OFF (brains get the full standard library, needed to "
                        "write logs into debug_sessions/). Only run trusted brains.",
                        profileLog ? "-brain-profile-log" : "-brain-debug");
      }
      /* -brain-debug: turn BRAIN_DEBUG_MODE on for every bot (set BEFORE they're
       * created so each brain constructs with debug on → un-stripped brain +
       * print2 logging). Lets you audit bot comms on a dedicated server: each
       * bot writes print2_bot<N>.log (grep MSG_TX for outbound /info traffic,
       * SYNC_P6 / process_message for what it received).
       *
       * Recording is ARMED here, but the debug_sessions/<TS>/ dir, file open,
       * and per-bot DEBUG_SESSION_DIR publish are deferred to each game's first
       * running tick (server_lifecycle.c) — so lobby time never enters the
       * timeline and every game gets its own fresh, tick-0-anchored dir.
       * BrainTest detects a loadable winbolods session by brainrec.btr. */
      if (profileLog || brainDebug) {
        /* -bd-block-ticks N: engine ticks of game time per recording block
         * (default 10,500 = 1:45); 0 = the 3-minute wall-clock cap alone. */
        int btArg = findArg(argc, argv, "bd-block-ticks");
        if (btArg == ARG_NOT_FOUND) btArg = findArg(argc, argv, "-bd-block-ticks");
        if (btArg != ARG_NOT_FOUND && btArg < argc && argv[btArg]) {
          char *end = NULL;
          long v = strtol((const char *)argv[btArg], &end, 10);
          if (end != NULL && *end == '\0' && v >= 0 && v <= 100000000L) {
            serverLifecycleSetBraindbgBlockTicks((uint32_t)v);
          } else {
            fprintf(stderr, "-bd-block-ticks: bad value '%s'; keeping %u\n",
                    (const char *)argv[btArg],
                    (unsigned)serverLifecycleGetBraindbgBlockTicks());
          }
        }
        fprintf(stderr, "-brain-debug blocks: %u engine ticks or 3 min wall clock, "
                        "whichever first (0 = wall clock only)\n",
                (unsigned)serverLifecycleGetBraindbgBlockTicks());
      }
      if (profileLog) {
        /* Profile the PRODUCTION brain. luaBrainsSetProfile is the SAME shared
         * setter BrainTest uses (luabrainshandler.c, reached via bot_manager),
         * so every brain we create sets BRAIN_PROFILE / BRAIN_PROFILE_LOG and
         * writes optimize.log + performance.ticks.log into DEBUG_SESSION_DIR.
         * Arm recording so server_lifecycle creates that session dir + a
         * brainrec.btr, giving BrainTest a loadable session with the profile
         * files beside it. Debug stays OFF and we force the opt/ brain so the
         * timings reflect what actually ships (the base brain carries print2/
         * viz overhead). */
        /* pool_viz=0: a dedicated-server profiling run wants profile data
         * ONLY — no print2 (debug stays off) and no pool-breakdown capture.
         * Leaving pool-viz off keeps the pool-string GC cost out of the
         * timings and the pool bytes out of the .btr. */
        luaBrainsSetProfile(1, 1, 0);
        brainRecordSetEnabled(true);
        {
          char optPath[MAX_PATH];
          strncpy(optPath, brainPath, MAX_PATH - 1);
          optPath[MAX_PATH - 1] = '\0';
          if (!strstr(optPath, "opt/") && !strstr(optPath, "opt\\")) {
            char *sep = strrchr(optPath, '/');
            char *bs  = strrchr(optPath, '\\');
            if (bs && (!sep || bs > sep)) sep = bs;
            if (sep && strlen(optPath) + 5 <= (size_t)MAX_PATH) {
              size_t taillen = strlen(sep + 1);
              memmove(sep + 5, sep + 1, taillen + 1);  /* +1 keeps the NUL */
              memcpy(sep + 1, "opt/", 4);
            }
          }
          FILE *tf = fopen(optPath, "r");
          if (tf) {
            fclose(tf);
            strncpy(brainPath, optPath, MAX_PATH - 1);
            brainPath[MAX_PATH - 1] = '\0';
            WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                            "-brain-profile-log: profiling opt/ brain '%s'", brainPath);
          } else {
            WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                            "-brain-profile-log: opt brain '%s' not found — profiling "
                            "base brain '%s' (timings include debug/print2 "
                            "overhead)", optPath, brainPath);
          }
        }
        WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                        "Profiling ON: BRAIN_PROFILE + optimize.log/"
                        "performance.ticks.log in debug_sessions/<TS>_<N>/; "
                        "brainrec.btr recorded for BrainTest.");
      } else if (brainDebug) {
        serverSimSetBotDefaultDebugMode(serverSim, true);
        /* Selective debug streams: -brain-debug implies ALL of viz recording,
         * pool-breakdown capture, print2 logs and jsonl traces. Each can be
         * turned off individually to keep a many-bot debug game playable —
         * the streams cost real tick time (pool JSON is a per-bot per-tick
         * Lua serialization; viz is thousands of overlay calls; print2 is
         * debug.getinfo + string building per line). */
        {
          bool bdNoViz    = (argExist(argc, argv, "bd-noviz") == TRUE)
                         || (argExist(argc, argv, "-bd-noviz") == TRUE);
          bool bdNoPool   = (argExist(argc, argv, "bd-nopool") == TRUE)
                         || (argExist(argc, argv, "-bd-nopool") == TRUE);
          bool bdPoolRR   = (argExist(argc, argv, "bd-pool-rr") == TRUE)
                         || (argExist(argc, argv, "-bd-pool-rr") == TRUE);
          bool bdNoPrint2 = (argExist(argc, argv, "bd-noprint2") == TRUE)
                         || (argExist(argc, argv, "-bd-noprint2") == TRUE);
          bool bdNoJsonl  = (argExist(argc, argv, "bd-nojsonl") == TRUE)
                         || (argExist(argc, argv, "-bd-nojsonl") == TRUE);
          /* Pool default is FULL (every bot every tick — exact panel
           * history). The JSON builds run in parallel on each bot's own
           * worker right after its think (see brainRecordPoolCaptureWanted),
           * so full capture holds 50 Hz even at 12 bots; the serial recorder
           * section only writes the prefetched bytes. -bd-pool-rr opts into
           * round-robin (one bot per tick) when session SIZE matters —
           * ~1/botCount the bytes (~0.5 MB/tick vs ~40 KB/tick at 12 bots),
           * each bot's panel data at most botCount frames stale. */
          int poolMode = bdNoPool ? 0 : (bdPoolRR ? 1 : 2);
          luaBrainsSetDebugParts(!bdNoPrint2, !bdNoPool, !bdNoViz, !bdNoJsonl);
          brainRecordSetParts(!bdNoViz, poolMode);
          {
            int fmtArg = findArg(argc, argv, "bd-pool-format");
            if (fmtArg == ARG_NOT_FOUND) fmtArg = findArg(argc, argv, "-bd-pool-format");
            int fmt = BRAINREC_POOL_FORMAT_RAW;
            if (fmtArg != ARG_NOT_FOUND && fmtArg < argc && argv[fmtArg]) {
              const char *v = (const char *)argv[fmtArg];
              if (SDL_strcasecmp(v, "json") == 0) {
                fmt = BRAINREC_POOL_FORMAT_JSON;
              } else if (SDL_strcasecmp(v, "raw") != 0) {
                WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                                "-bd-pool-format: unknown value '%s' (use raw or json); using raw", v);
              }
            }
            brainRecordSetPoolFormat(fmt);
          }
          WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                          "-brain-debug streams: viz=%s pool=%s pool_format=%s print2=%s jsonl=%s",
                          bdNoViz ? "OFF" : "on",
                          bdNoPool ? "OFF" : (bdPoolRR ? "round-robin (1 bot/tick)"
                                               : "full (every bot every tick)"),
                          (brainRecordGetPoolFormat() == BRAINREC_POOL_FORMAT_JSON) ? "json" : "raw",
                          bdNoPrint2 ? "OFF" : "on", bdNoJsonl ? "OFF" : "on");
        }
        /* print2 is stripped from the opt/ brain SOURCE, so running an opt/
         * -brain path under -braindebug yields brainrec.btr but zero
         * print2_botN.log — the exact issue the usage text warns about.
         * Auto-redirect an "opt/" (or "opt\") path segment to the base path
         * so the per-bot debug logs always appear in -braindebug. */
        {
          char *optSeg = strstr(brainPath, "opt/");
          if (!optSeg) optSeg = strstr(brainPath, "opt\\");
          if (optSeg && (optSeg == brainPath ||
                         optSeg[-1] == '/' || optSeg[-1] == '\\')) {
            /* Splice out the 4-char "opt/" (or "opt\") segment in place. */
            memmove(optSeg, optSeg + 4, strlen(optSeg + 4) + 1);
            WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                            "-brain-debug: redirected opt/ brain to base path "
                            "'%s' (print2 is stripped from opt/)", brainPath);
          }
        }
        brainRecordSetEnabled(true);   /* arm; dir + file open at game start */
        WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                        "Bot brain debug mode ON (print2 + brainrec.btr; a fresh "
                        "debug_sessions/<TS>_<N>/ per game, rolled into blocks "
                        "(_1,_2,...) and renamed <TS>_1_part<K>of<N> when the "
                        "game ends. Use a base -brain path, not opt/, so "
                        "print2 isn't stripped)");
      }
      /* 0 = no allying; 1 to MAX_TANKS - 1 = team to place bots on. Team
       * numbers stop one short of MAX_TANKS: serverSimSetTeamBatch turns
       * any higher number into team 1. */
      int allyTeam = 0;
      if (argExist(argc, argv, "allybots") == TRUE) {
        int aArg = findArg(argc, argv, "allybots");
        allyTeam = 1;
        if (aArg != ARG_NOT_FOUND && argv[aArg][0] != '-') {
          int t = atoi((char *)argv[aArg]);
          if (t >= 1 && t <= MAX_TANKS - 1) {
            allyTeam = t;
          } else {
            WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                            "Warning: -allybots team must be 1-%d (got '%s'); "
                            "putting the bots on team 1",
                            MAX_TANKS - 1, (const char *)argv[aArg]);
          }
        }
      }
      /* -teams (copied from BrainTest): "-teams 4,5,6" assigns bots to teams of
       * those sizes in contiguous blocks (first 4 bots -> team 1, next 5 -> team
       * 2, next 6 -> team 3); "-teams N" (no comma) splits bots round-robin into
       * N teams. Bots beyond the listed sizes stay FFA. Takes precedence over
       * -allybots when both are given. Assignment + alliance reapply happen after
       * the bot-add loop below. */
      int teamSizes[MAX_TANKS] = { 0 };
      int numTeamSizes = 0;
      int numTeams = 0;
      if (argExist(argc, argv, "teams") == TRUE) {
        int tArg = findArg(argc, argv, "teams");
        if (tArg != ARG_NOT_FOUND && argv[tArg][0] != '-') {
          const char *tv = (const char *)argv[tArg];
          if (strchr(tv, ',') != NULL) {
            const char *p = tv;
            while (*p && numTeamSizes < MAX_TANKS) {
              int sz = atoi(p);
              if (sz < 1) {
                WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                                "Warning: -teams: each team size must be >= 1 (got '%s'); ignoring -teams", tv);
                numTeamSizes = 0;
                break;
              }
              teamSizes[numTeamSizes++] = sz;
              const char *comma = strchr(p, ',');
              if (!comma) break;
              p = comma + 1;
            }
            numTeams = numTeamSizes;
            /* A 16th size names team MAX_TANKS, which serverSimStartBotTeams
             * turns into team 1. Only worth a warning when some bot gets
             * that far. */
            if (numTeamSizes >= MAX_TANKS) {
              int before = 0;
              for (int t = 0; t < MAX_TANKS - 1; t++) before += teamSizes[t];
              if (before < numBots) {
                WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                                "Warning: -teams %s: teams run 1-%d; the bots "
                                "in block %d go on team 1",
                                tv, MAX_TANKS - 1, MAX_TANKS);
              }
            }
          } else {
            numTeams = atoi(tv);
            if (numTeams < 0) numTeams = 0;
            if (numTeams > MAX_TANKS) numTeams = MAX_TANKS;
            /* Round-robin into MAX_TANKS teams puts the 16th bot on team
             * MAX_TANKS, which serverSimStartBotTeams turns into team 1. */
            if (numTeams >= MAX_TANKS && numBots >= MAX_TANKS) {
              WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                              "Warning: -teams %s: teams run 1-%d; the bot "
                              "that would be on team %d goes on team 1",
                              tv, MAX_TANKS - 1, MAX_TANKS);
            }
          }
        } else {
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                          "Warning: -teams given with no value; ignoring");
        }
      }
      if (numTeams > 0 && allyTeam > 0) {
        WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                        "Warning: -teams overrides -allybots");
        allyTeam = 0;
      }
      /* -mode / -difficulty: the mode and difficulty every -bots bot is
       * created with, as INDICES into the brain's own modes.txt manifest.
       * Both land in the slot's LobbyBotConfig before the brain is created,
       * so the brain sees them as "mode=<key>;difficulty=<key>"
       * BRAIN_INIT_ARG tokens. A brain with no manifest gets the
       * synthesized default mode with easy/medium/hard, so leaving both
       * flags off is the pre-manifest "hard" exactly as before. */
      BrainModes botModes;
      brainListLoadModesForPath(brainPath, &botModes);
      /* No -mode: the game type's starting mode (an Open game starts in the
       * brain's open_default, brainModesStartMode). Read from the sim, not
       * -gametype: an attached scenario has already put the sim on its own
       * type. -mode always wins. */
      uint8_t botMode = (uint8_t)brainModesStartMode(
          &botModes, serverSimGetGameType(serverSim) == gameOpen);
      if (argExist(argc, argv, "mode") == TRUE) {
        int mArg = findArg(argc, argv, "mode");
        if (mArg != ARG_NOT_FOUND && argv[mArg][0] != '-') {
          int found = brainModesFindMode(&botModes, (const char *)argv[mArg]);
          if (found < 0) {
            WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                            "Warning: -mode '%s' is not a mode this brain declares; using '%s'",
                            (const char *)argv[mArg], botModes.modes[botMode].key);
          } else {
            botMode = (uint8_t)found;
          }
        } else {
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                          "Warning: -mode given with no value; using '%s'",
                          botModes.modes[botMode].key);
        }
      }
      /* The mode's own default level — "hard" for the default mode, which
       * is what a lobby bot left alone gets. */
      uint8_t botDifficulty = (uint8_t)botModes.modes[botMode].defaultLevel;
      if (argExist(argc, argv, "difficulty") == TRUE) {
        int dArg = findArg(argc, argv, "difficulty");
        if (dArg != ARG_NOT_FOUND && argv[dArg][0] != '-') {
          /* A level key of the selected mode first; then the frozen
           * easy/medium/hard words, so an old command line keeps working
           * against a mode that happens to name its levels differently. */
          int lvl = brainModeFindLevel(&botModes.modes[botMode],
                                       (const char *)argv[dArg]);
          uint8_t legacy = 0;
          if (lvl >= 0) {
            botDifficulty = (uint8_t)lvl;
          } else if (botDifficultyFromName((const char *)argv[dArg], &legacy) &&
                     legacy < (uint8_t)botModes.modes[botMode].levelCount) {
            botDifficulty = legacy;
          } else {
            WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                            "Warning: -difficulty '%s' is not a level of mode '%s'; using '%s'",
                            (const char *)argv[dArg], botModes.modes[botMode].key,
                            botModes.modes[botMode].levels[botDifficulty].key);
          }
        } else {
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                          "Warning: -difficulty given with no value; using '%s'",
                          botModes.modes[botMode].levels[botDifficulty].key);
        }
      }
      /* -bot-init: per-player-id brain/init.lua paths (+ optional [arg]). Every
       * id defaults to the shared brainPath with an empty init table; the spec
       * overrides the ids it names. Shared parser/semantics with BrainTest. */
      BotInitSlot botInit[MAX_TANKS];
      for (i = 0; i < MAX_TANKS; i++) {
        snprintf(botInit[i].path, sizeof(botInit[i].path), "%s", brainPath);
        scnTableClear(&botInit[i].init);
        botInit[i].arg[0] = '\0';
        botInit[i].name[0] = '\0';
        botInit[i].covered = 0;
      }
      if (argExist(argc, argv, "bot-init") == TRUE) {
        int biArg = findArg(argc, argv, "bot-init");
        if (biArg != ARG_NOT_FOUND && argv[biArg][0] != '-') {
          if (!luaBrainsParseBotInitSpec((char *)argv[biArg], botInit, MAX_TANKS)) {
            WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                            "Warning: -bot-init spec rejected; using -brain '%s' for all bots",
                            brainPath);
          }
        } else {
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                          "Warning: -bot-init given with no value; ignoring");
        }
      }
      /* Draw themed names so a -bots server gets varied names instead of
       * "Bot 1..N". Each team that gets bots draws a random themed pool of
       * its own (never the generated "Numbered Bots" pool), and the pool is
       * stored on the team so the lobby's "Bot naming" label and Add Bot
       * use the same pool as these names. serverSimDrawStartBotNames has
       * the rules; its draws leave the game's random stream for a -seed
       * untouched. (numBots is clamped to MAX_TANKS above, so botNames is
       * always in bounds.) */
      char botNames[MAX_TANKS][SERVER_START_BOT_NAME_LEN];
      /* The team each bot goes on: the -allybots team, or the -teams
       * block or round-robin team, which replaces it. This one table
       * tells the naming which pool to use and tells the placement below
       * which team to put each bot on. */
      int botTeam[MAX_TANKS];
      serverSimStartBotTeams(numBots, allyTeam, teamSizes, numTeamSizes,
                             numTeams, botTeam);
      serverSimDrawStartBotNames(serverSim, numBots, botTeam, botNames);
      /* A -bot-init [name=X] replaces the drawn name with "X p<id>", so a
       * recording says which brain each tank ran (HELM p0, MAST p2). The
       * drawn names above are still drawn, so the random draws do not
       * move. */
      for (i = 0; i < numBots; i++) {
        if (botInit[i].covered && botInit[i].name[0] != '\0') {
          snprintf(botNames[i], sizeof(botNames[i]), "%s p%d",
                   botInit[i].name, i);
        }
      }
      for (i = 0; i < numBots; i++) {
        /* This bot's init table and resolved brain path go down the create
         * call, so each bot gets its own. The name was pre-picked into
         * botNames[i] above (under a bolo_rand save/restore so it stays off
         * the sim PRNG). */
        if (botInit[i].covered) {
          char initText[256];
          scnTableFormat(&botInit[i].init, initText, sizeof(initText));
          WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                          "Bot %d: -bot-init brain '%s'%s%s name '%s'", i,
                          botInit[i].path, initText[0] ? " init=" : "", initText,
                          botNames[i]);
        }
        /* Mode and difficulty have to be in the slot's config BEFORE the
         * brain is created: botManagerAddBot reads them from there to build
         * the mode= / difficulty= tokens it appends to the staged arg. */
        serverSimSetBotConfig(serverSim, (BYTE)i, botMode, botDifficulty,
                              0 /* personality: normal */, NULL);
        /* The add gives each bot the join rule's team, so a bot with no
         * -teams or -allybots team (or one past the -teams total) is on a
         * team from the start, whether it runs here or waits for a Bot Host
         * slot. -allybots and -teams then place their bots through
         * serverSimSetTeamBatch below, once the whole set is in. */
        if (!botManagerAddBot(serverSim, (BYTE)i, botInit[i].path, botNames[i], ai, game,
                              hiddenMines, SERVER_SIM_BOT_TEAM_DEFAULT,
                              &botInit[i].init)) {
          WB_CONSOLE_WARN(WB_LOG_CAT_SERVER, "Warning: failed to add bot %d", i);
        } else if (allyTeam > 0) {
          /* Shared non-zero team for every bot — server_sim's start-of-round
           * pass converts matching teamNumber into alliances, and the lobby
           * protocol already broadcasts teamNumber to clients so the lobby
           * UI shows the bots on this team. */
          serverSimSetTeamBatch(serverSim, (BYTE)i, (uint8_t)botTeam[i]);
        }
      }
      if (numBots <= 0) {
        /* No -bots requested — this pass only processed the debug/profile
         * flags above; nothing was spawned, so skip the summary prints. */
      } else if (numTeamSizes > 0) {
        /* Explicit per-team sizes: contiguous blocks. First teamSizes[0] bots
         * -> team 1, next teamSizes[1] -> team 2, etc. Bots past the listed
         * total keep the join rule's team from the add; botTeam[] holds 0
         * for them. */
        for (i = 0; i < numBots; i++) {
          if (botTeam[i] > 0) {
            serverSimSetTeamBatch(serverSim, (BYTE)i, (BYTE)botTeam[i]);
          }
        }
        serverSimReapplyTeamAlliances(serverSim);
        {
          /* The sizes first, so the line is printed in one call. */
          char sizes[MAX_TANKS * 12 + 1];
          size_t len = 0;
          sizes[0] = '\0';
          for (int t = 0; t < numTeamSizes && len < sizeof(sizes); t++) {
            len += (size_t)snprintf(sizes + len, sizeof(sizes) - len, "%s%d",
                                    t ? "," : " ", teamSizes[t]);
          }
          WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                          "Added %d bot(s) with brain '%s' (teams, sizes%s)",
                          numBots, brainPath, sizes);
        }
      } else if (numTeams >= 2) {
        for (i = 0; i < numBots; i++) {
          serverSimSetTeamBatch(serverSim, (BYTE)i, (BYTE)botTeam[i]);
        }
        serverSimReapplyTeamAlliances(serverSim);
        WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                        "Added %d bot(s) with brain '%s' (%d teams, round-robin)",
                        numBots, brainPath, numTeams);
      } else if (allyTeam > 0) {
        serverSimReapplyTeamAlliances(serverSim);
        WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                        "Added %d bot(s) with brain '%s' (allied on team %d)",
                        numBots, brainPath, allyTeam);
      } else {
        serverSimReapplyTeamAlliances(serverSim);
        WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                        "Added %d bot(s) with brain '%s' (teams by the join rule)",
                        numBots, brainPath);
      }
      /* Each bot reserved a lobby start as it was added, on its join-rule
       * team; -allybots and -teams then moved it with the batch
       * setter, which leaves that reservation where it was. Pick again for
       * the teams the bots are on now, or a team with a side starts a bot
       * on the other team's. Only a lobby server has reservations: a
       * -nolobby round is already running here and this does nothing. */
      serverSimRepickAllLobbyStarts(serverSim);
      /* -teamsides: the round started before the bots were added, so every
       * bot took a start with no team and no side. Teams 1 and 2 now have
       * their default sides, and the teams are final. Place every tank
       * again, so each team starts on its own side. The game timer has not
       * started yet, so no tick has run. */
      if (skipLobby && teamSidesNoLobby && numBots > 0) {
        serverSimReassignStarts(serverSim);
        fprintf(stderr, "-teamsides: teams 1 and 2 start on the default side "
                        "pair for this map\n");
      }
    } else if (numBots > 0) {
      WB_CONSOLE_WARN(WB_LOG_CAT_SERVER,
                      "Warning: -bots specified but no -brain path given, and "
                      "no default brain (Brains/GoalHunter/init.lua) was "
                      "found; no bots added. Use -brain <path> to name one");
    }
  }

  if (threadsCreate(TRUE) == FALSE) {
    WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER, "Error starting Thread Manager");
    threadsDestroy();
    serverInstanceShutdown(serverSim);
    scenarioHostDetach(scenarioHost);
    serverSimDestroy(serverSim);
#ifdef USING_SDL
    SDL_Quit();
#endif
    return 0;
  }
  serverMessageConsoleMessage(serverSim,"Type \"help\" for help, \"quit\" to exit.");
  /* The host bot capacity: -botcapacity, or the stored or new CPU speed test
     result, stepped from the tick. Needs the thread mutex, so after
     threadsCreate. */
  serverBotCapacityInit(serverSim, botCapacityOverride);
  /* Created before the timer starts so serverGameTimer always sees a valid
   * lock; serverQuiesceGameTimer drains the timer through it on shutdown. */
  g_serverTickLock = SDL_CreateMutex();
  oldTick = SDL_GetTicks();
  if (isAsap) {
    WB_CONSOLE_INFO(WB_LOG_CAT_SERVER, "ASAP mode: ticks run back-to-back");
    serverAsapThread = SDL_CreateThread(serverAsapLoop, "wb-asap-tick", NULL);
    if (serverAsapThread == NULL) {
      WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER,
                       "Error: -asap could not start the tick thread");
      return 0;
    }
  } else {
#ifdef _WIN32
    serverTimerGameID = timeSetEvent(SERVER_TICK_LENGTH, 10, serverGameTimer, 0, TIME_PERIODIC);
#else
    serverTimerGameID = SDL_AddTimer(SERVER_TICK_LENGTH, serverGameTimer, NULL);
#endif
  }

  /* The server's bots in a sandboxed child Bot Host (ds_bot_child.h), on
   * a thread of its own. Not with -bothostsonly: the server then never
   * runs bots itself, in its process or in a child. */
  if (!noLocalBots) {
    DsBotChildConfig dcfg;
    int a;
    memset(&dcfg, 0, sizeof(dcfg));
    dcfg.inProcess = argExist(argc, argv, "bots-in-process") == TRUE;
    dcfg.brainDebug = argExist(argc, argv, "brain-debug") == TRUE ||
                      argExist(argc, argv, "-brain-debug") == TRUE ||
                      argExist(argc, argv, "braindebug") == TRUE ||
                      argExist(argc, argv, "-braindebug") == TRUE;
    dcfg.allowUnsafe = argExist(argc, argv, "allow-unsafe-brains") == TRUE ||
                       argExist(argc, argv, "-allow-unsafe-brains") == TRUE ||
                       argExist(argc, argv, "brain-profile-log") == TRUE ||
                       argExist(argc, argv, "-brain-profile-log") == TRUE ||
                       argExist(argc, argv, "profile-log") == TRUE ||
                       argExist(argc, argv, "-profile-log") == TRUE;
    dcfg.brainPath = brainPath;
    dcfg.haveSeed = findArg(argc, argv, "seed") != ARG_NOT_FOUND;
    a = findArg(argc, argv, "threads");
    if (a != ARG_NOT_FOUND) dcfg.threads = atoi((char *)argv[a]);
    a = findArg(argc, argv, "brain-lua-seed");
    if (a != ARG_NOT_FOUND) {
      dcfg.haveLuaSeed = true;
      dcfg.luaSeed = strtol((char *)argv[a], NULL, 0);
    }
    dcfg.noBudgetKill = argExist(argc, argv, "brain-no-budget-kill") == TRUE;
    a = findArg(argc, argv, "brain-tier");
    if (a != ARG_NOT_FOUND) dcfg.brainTier = atoi((char *)argv[a]);
    dcfg.slots = botCapacityOverride > 0 ? botCapacityOverride : 0;
    a = findArg(argc, argv, "bothost-child-cache");
    if (a != ARG_NOT_FOUND) dcfg.cacheDir = (char *)argv[a];
    a = findArg(argc, argv, "bothost-child-wait-ms");
    if (a != ARG_NOT_FOUND) {
      int waitMs = atoi((char *)argv[a]);
      transportUdpServerSetLockstepWaitMs(waitMs);
      if (waitMs != transportUdpServerGetLockstepWaitMs()) {
        WB_CONSOLE_INFO(WB_LOG_CAT_SERVER,
                        "Note: -bothost-child-wait-ms is 0 to %d (below the "
                        "20 ms tick); using %d",
                        TRANSPORT_UDP_LOCKSTEP_WAIT_MS_MAX,
                        transportUdpServerGetLockstepWaitMs());
      }
    }
    dcfg.serverAddr = useAddr;
    dcfg.serverPort = port;
    dsBotChildStart(serverSim, &dcfg);
  }

  {
    CmdStdin *cmdStream = NULL;
    int cmdArg = findArg(argc, argv, "cmd-stdin");
    if (cmdArg != ARG_NOT_FOUND) {
      cmdStream = cmdStdinOpen((char *)argv[cmdArg]);
      if (cmdStream == NULL) {
        WB_CONSOLE_ERROR(WB_LOG_CAT_SERVER,
                         "Error: failed to open -cmd-stdin file '%s'",
                         (char *)argv[cmdArg]);
        /* The child's thread first, as at the normal end below: it takes
         * the server mutex and reads the sim, which this path frees. */
        dsBotChildStop();
        serverQuiesceGameTimer();
        serverBotCapacityShutdown();
        botWorkerPoolDestroy();
        threadsDestroy();
        serverInstanceShutdown(serverSim);
        scenarioHostDetach(scenarioHost);
        serverSimDestroy(serverSim);
#ifdef USING_SDL
        SDL_Quit();
#endif
        return 0;
      }
    }
    if (cmdStream != NULL) {
      processCmdStdin(cmdStream);
      cmdStdinClose(cmdStream);
    } else {
      processKeys(isQuiet);
    }
  }

  /* Drain the game-tick timer first: blocks until no serverInstanceTick is
   * (or can be) running, so the brain-think workers are provably idle before
   * anything they touch is freed. Then tear the worker pool down before the
   * lua_States it dispatches into are closed (defence in depth). */
  /* The child first: it tells the server it goes, while the tick runs. */
  dsBotChildStop();
  serverQuiesceGameTimer();
  serverBotCapacityShutdown();

  /* -finaljson: dump the final global game state once the game ended by
   * reaching a terminal game-over (what -ticks produces). Gated on the
   * terminal state so a plain SIGINT / operator quit stays silent. The
   * timer is drained above, so the sim is quiescent and still fully
   * populated here (destroy happens further down). */
  if (optFinalJson[0] != '\0' && serverSimIsTerminalGameOver(serverSim)) {
    serverEmitFinalJson(serverSim, optFinalJson, "tick_limit", FALSE);
  }
  /* -snapjson: close the series with the true final state, so the last row
   * is the terminal one rather than the last interval boundary. Same
   * terminal-only gate as -finaljson. */
  if (optSnapJson[0] != '\0' && serverSimIsTerminalGameOver(serverSim)) {
    serverEmitFinalJson(serverSim, optSnapJson, "final", TRUE);
  }
  /* Close the round log while the bots are still here: its stop hook writes
   * the round-end overrun record, with the bot pool and each bot. The timer
   * is drained above, so no tick adds to the log after this. */
  if (serverDedicatedLogIsActive() == TRUE) {
    logStop(); /* Finalize zip — must run regardless of WBN upload */
  }
  botWorkerPoolDestroy();
  brainRecordShutdown();   /* flush + close brainrec.btr (no-op if not recording) */
  threadsDestroy();

  if (serverDedicatedLogIsActive() == TRUE && winbolonetIsRunning() == TRUE && argExist(argc, argv, "dontsendlog") == FALSE) {
    winboloNetGetServerKey(key);
  } else {
    key[0] = EMPTY_CHAR;
  }

  serverInstanceShutdown(serverSim);
  if (serverDedicatedLogIsActive() == TRUE && key[0] != EMPTY_CHAR && argExist(argc, argv, "dontsendlog") == FALSE) {
    serverMessageConsoleMessage(serverSim,(char *)"Uploading log file to winbolo.net");
    httpCreate();
    httpSendLogFile(serverDedicatedLogCurrentFile(), key, FALSE);
    httpDestroy();
  }
  geoLookupDestroy();
  serverSimMapDirDestroy(serverSim);
  scenarioHostDetach(scenarioHost);
  serverSimDestroy(serverSim);
  /* -brain-debug: the bots are gone, so their log files are shut; give the
   * recorded games' blocks their part names. No-op without recording. */
  serverLifecycleBraindbgFinishPending();
  if (g_serverTickLock != NULL) {
    SDL_DestroyMutex(g_serverTickLock);
    g_serverTickLock = NULL;
  }
#ifdef _WIN32
  WSACleanup();
#endif
  return 0;
}

time_t serverMainGetTicks() {
  return ticks;
}
