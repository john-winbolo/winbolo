/*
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

/* Operator console command parsing for the dedicated server — see
 * server_console.h. Deliberately dependency-free: only the C library and
 * the ServerConsoleOps the caller supplies, so the unit tests can drive
 * every command without a server. */

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#ifndef _WIN32
  #include <sys/select.h>
  #include <sys/time.h>
  #include <unistd.h>
#endif

#include "server_console.h"

void strlower(char *s) {
  while (*s) {
    *s = (char)tolower((unsigned char)*s);
    s++;
  }
}

void serverConsolePrintHelp(void) {
  fprintf(stderr, "Help:\n Lock - Locks the server and stops new players from joining.\n Unlock - Unlocks the server and allows new players to join.\n savemap <map file> - Save the map file to path and file <map file>\n Say <text> - Sends this message to all players in the game unless they have turned off server messages.\n Quit - Exits the server.\n Info - Provide information about the current game\n Kick - Kicks a player. Case insensitive, prefix a * for WBN players.\n Host - Transfers the host role to a player. Case insensitive.\n Status - Returns list of players who aren't locked.\n Reload - Re-reads the scenario file beside the map. Takes effect at the next round.\n Mem - Writes a memory report line: process memory, each bot's Lua heap, world list sizes.\n MemDeep - Mem plus the biggest Lua tables of each bot. Pauses the game while it walks. The walk allocates inside each bot's Lua state, so do not use it in seeded repro runs.\n Bot <n> difficulty <easy|medium|hard> - Sets bot n's difficulty, as the lobby's bot settings do.\n Bot <n> brain <index> - Gives bot n the brain at that index of the brain list.\n ClearDebug - Deletes the brain-debug recordings in debug_sessions (not the block recording now), and has each Bot Host delete its recordings of this server.\n BrainMerge <session dir> <host dir> - Merges a Bot Host's recording files into a session folder. Put a path with spaces in double quotes.\n PauseBots - Stops every bot: no brain thinks and the tanks brake to a stop. Humans and the game go on. Stays until ResumeBots; a human joining does not resume it.\n ResumeBots - Ends a PauseBots.\n PauseGame - Stops the whole game for everyone: nothing moves, and the game clock and -ticklimit stand still. Players stay connected and can chat. Stays until ResumeGame, also after a player's pause ends.\n ResumeGame - Ends a PauseGame, and ends a player's pause: the game resumes after a 3 second countdown.\n PauseStatus (or BotStatus) - Shows what is paused and for how many seconds, and for a player's pause who paused and the seconds left.\n NetImpair - Shows the network test impairment. Only WinBoloDS_netimpair.exe has it.\n NetImpair <spec> - Sets a new impairment, with the same spec as -netimpair. Keys you do not give are 0 (burst 1). Example: netimpair loss=15,lanonly=1\n NetImpair off - Stops the impairment. Queued packets go out at once.\n NetFix - Shows which packet-loss fixes are on.\n NetFix off <list> - Turns fixes off. The list is 767,768,770,771 or all, as for -netfix-off.\n NetFix on <list> - Turns fixes on again.\n");
}

/* savemap <file>: step over the command word and any whitespace, append
 * ".map" when the name doesn't already end in it, then hand the path to
 * the ops. `line` is the original-case copy of the operator's line and is
 * edited in place, so it must be a SERVER_CONSOLE_LINE-byte buffer. */
static void serverConsoleSaveMap(const ServerConsoleOps *ops, char *line) {
  char *ptr;
  int len;
  ptr = line;
  ptr += 7;

  /* Strip newline */
  len = (int) strlen(line);
  if (line[len-1] == '\n') {
    line[len-1] = '\0';
  }

  while (*ptr != '\0'  && (*ptr == '\t' || *ptr == ' ')) {
    ptr++;
  }
  if (*ptr == '\0') {
    fprintf(stderr, "Sorry, you must enter a filename for this command\n");
  } else {
    len = (int) strlen(ptr);
    {
      size_t remaining = SERVER_CONSOLE_LINE - (size_t)(ptr - line) - (size_t)len - 1;
      if (len < 4) {
        strncat(ptr, ".map", remaining);
      } else if (strcmp(ptr+len-4, ".map") != 0) {
        strncat(ptr, ".map", remaining);
      }
    }
    if (ops->saveMap(ptr) == false) {
      fprintf(stderr, "Sorry, an error occured saving the map. Is the path correct?\n");
    }
  }
}

/* Copy the player-name argument of a kick / host line into dst: at most
 * dstSize-1 characters, with the trailing end-of-line removed.
 *
 * The trim has to be guarded. The argument is empty when the operator
 * typed nothing after the command word and the line carries no newline —
 * a command piped in without a final newline, or stdin at EOF — and the
 * unguarded "strip the last character" this replaces then wrote a NUL
 * one byte in front of the buffer. Trimming only an actual end-of-line
 * also keeps the last character of a name that arrives without one. */
static void serverConsoleCopyName(char *dst, size_t dstSize, const char *arg) {
  size_t len;

  snprintf(dst, dstSize, "%s", arg);
  len = strlen(dst);
  while (len > 0 && (dst[len-1] == '\n' || dst[len-1] == '\r')) {
    len--;
    dst[len] = '\0';
  }
}

void serverConsoleDispatch(const ServerConsoleOps *ops, char *keyBuff,
                           char *saveBuff) {
  char playerKick[33] = "\0";
  char playerHost[33] = "\0";

  if (strncmp(keyBuff, "help", 4) == 0) {
    serverConsolePrintHelp();
  } else if (strncmp(keyBuff, "pausebots", 9) == 0 ||
             strncmp(keyBuff, "resumebots", 10) == 0 ||
             strncmp(keyBuff, "pausegame", 9) == 0 ||
             strncmp(keyBuff, "resumegame", 10) == 0) {
    /* pause<target> or resume<target>: the target word follows the verb. */
    bool paused = (keyBuff[0] == 'p');
    int  target = (strncmp(keyBuff + (paused ? 5 : 6), "game", 4) == 0) ? 1 : 0;
    char msg[SERVER_CONSOLE_LINE];
    msg[0] = '\0';
    if (ops->setPause == NULL) {
      fprintf(stderr, "Pausing is not available on this server\n");
    } else {
      ops->setPause(target, paused, msg, sizeof(msg));
      fprintf(stderr, "%s\n", msg);
    }
  } else if (strncmp(keyBuff, "pausestatus", 11) == 0 ||
             strncmp(keyBuff, "botstatus", 9) == 0) {
    char msg[SERVER_CONSOLE_LINE];
    msg[0] = '\0';
    if (ops->pauseStatus == NULL) {
      fprintf(stderr, "Pausing is not available on this server\n");
    } else {
      ops->pauseStatus(msg, sizeof(msg));
      fprintf(stderr, "%s\n", msg);
    }
  } else if (strncmp(keyBuff, "unlock", 6) == 0) {
    ops->setLock(false);
  } else if (strncmp(keyBuff, "lock", 4) == 0) {
    ops->setLock(true);
  } else if (strncmp(keyBuff, "info", 4) == 0) {
    ops->info();
  } else if (strncmp(keyBuff, "savemap", 7) == 0) {
    serverConsoleSaveMap(ops, saveBuff);
  } else if (strncmp(keyBuff, "reload", 6) == 0) {
    /* The line is built by the implementation, which is the only side that
       knows what a scenario is; this prints it and picks the stream. */
    char msg[SERVER_CONSOLE_LINE * 2];
    msg[0] = '\0';
    if (ops->reloadScenario == NULL) {
      fprintf(stderr, "Scenario reload is not available on this server\n");
    } else if (ops->reloadScenario(msg, sizeof(msg))) {
      printf("%s\n", msg);
    } else {
      fprintf(stderr, "%s\n", msg);
    }
  } else if (strncmp(keyBuff, "say ", 4) == 0) {
    /* Read the message out of saveBuff, not keyBuff: keyBuff has been
     * lower-cased so the command word can be matched, and players were
     * being sent the flattened copy of it. */
    const char *text = saveBuff + 4;
    ops->say(text);
    {
        char pstr[256];
        int len = (int)strlen(text);
        if (len > 0 && text[len - 1] == '\n') len--;
        if (len > 255) len = 255;
        pstr[0] = (char)len;
        memcpy(pstr + 1, text, len);
        ops->logSay(pstr);
    }
  } else if (strncmp(keyBuff, "memdeep", 7) == 0 ||
             strncmp(keyBuff, "mem", 3) == 0) {
    /* memdeep is matched by the same test as mem, so tell them apart by
     * the longer word. */
    if (ops->memReport == NULL) {
      fprintf(stderr, "The memory report is not available on this server\n");
    } else {
      ops->memReport(strncmp(keyBuff, "memdeep", 7) == 0);
    }
  } else if (strncmp(keyBuff, "bot ", 4) == 0) {
    int player = -1;
    char what[16] = "";
    char value[64] = "";
    char msg[SERVER_CONSOLE_LINE];
    msg[0] = '\0';
    if (sscanf(keyBuff + 4, "%d %15s %63s", &player, what, value) != 3) {
      fprintf(stderr, "Usage: bot <n> difficulty <easy|medium|hard>, or "
                      "bot <n> brain <index>\n");
    } else if (ops->botSet == NULL) {
      fprintf(stderr, "Bot settings are not available on this server\n");
    } else if (ops->botSet(player, what, value, msg, sizeof(msg))) {
      printf("%s\n", msg);
    } else {
      fprintf(stderr, "%s\n", msg);
    }
  } else if (strncmp(keyBuff, "cleardebug", 10) == 0 ||
             strncmp(keyBuff, "brainmerge", 10) == 0) {
    char msg[SERVER_CONSOLE_LINE * 4];
    msg[0] = '\0';
    if (ops->debugCmd == NULL) {
      fprintf(stderr, "Brain-debug commands are not available on this server\n");
    } else if (ops->debugCmd(saveBuff, msg, sizeof(msg))) {
      printf("%s\n", msg);
    } else {
      fprintf(stderr, "%s\n", msg);
    }
  } else if ((strncmp(keyBuff, "netimpair", 9) == 0 &&
              !isalnum((unsigned char)keyBuff[9])) ||
             (strncmp(keyBuff, "netfix", 6) == 0 &&
              !isalnum((unsigned char)keyBuff[6]))) {
    char msg[SERVER_CONSOLE_LINE];
    msg[0] = '\0';
    if (ops->netCmd == NULL) {
      fprintf(stderr, "Network test settings are not available on this server\n");
    } else if (ops->netCmd(keyBuff, msg, sizeof(msg))) {
      printf("%s\n", msg);
    } else {
      fprintf(stderr, "%s\n", msg);
    }
  } else if(strncmp(keyBuff, "status", 6) == 0){
    ops->status();
  } else if (strncmp(keyBuff, "kick ", 5) == 0) {
    serverConsoleCopyName(playerKick, sizeof(playerKick), keyBuff+5);
    ops->kick(playerKick);
  } else if (strncmp(keyBuff, "host ", 5) == 0) {
    bool hostSet;
    serverConsoleCopyName(playerHost, sizeof(playerHost), keyBuff+5);
    hostSet = ops->setHost(playerHost);
    if (hostSet) {
      printf("Host set to %s\n", playerHost);
    } else {
      printf("No such player\n");
    }
  } else if (strncmp(keyBuff, "quit", 4) == 0) {
    /* Caller's while-condition will exit on next check */
  } else if (strncmp(keyBuff, "\n", 1) != 0 && strncmp(keyBuff, "\0", 1) != 0) {
    fprintf(stderr, "Unknown command - Type \"help\" for help\n");
  }
}

#ifndef _WIN32
ServerConsoleRead serverConsoleReadLine(FILE *stream, char *buf,
                                        size_t bufSize, int timeoutSecs) {
  fd_set fdmask;
  struct timeval timer;
  int fd;
  int ret;

  buf[0] = '\0';
  fd = fileno(stream);
  if (fd < 0) {
    return SERVER_CONSOLE_READ_EOF;
  }

  FD_ZERO(&fdmask);
  FD_SET(fd, &fdmask);
  timer.tv_sec = timeoutSecs;
  timer.tv_usec = 0;

  ret = select(fd + 1, &fdmask, NULL, NULL, &timer);
  if (ret <= 0) {
    /* Nothing to read, or the wait was interrupted by a signal — the
     * lock / unlock / interrupt handlers raise those. Either way the
     * caller should look at its alarms and come back. */
    return SERVER_CONSOLE_READ_TIMEOUT;
  }

  if (fgets(buf, (int)bufSize, stream) == NULL) {
    buf[0] = '\0';
    return SERVER_CONSOLE_READ_EOF;
  }
  return SERVER_CONSOLE_READ_LINE;
}
#endif /* !_WIN32 */
