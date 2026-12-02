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


/*********************************************************
*Name:          Bolo Shim
*Filename:      bolo_shim.c
*Purpose:
*  Standalone-LogViewer adapter that satisfies the bolo
*  symbols referenced by the src/gui/sdl3 files it links
*  (mapview.c, tank_label.c, sdl3draw_status.c), where no
*  bolo_static supplies them. The web viewer's source glob
*  takes this file in as well.
*
*  Four parts:
*
*  Part 1 - playersScreenAllience, answered from the
*  viewer's own players (lv_playersScreenAllience).
*
*  Part 2 - abort()-bodied stubs for the bolo functions
*  mapview.c references but no viewer calls: the map and
*  mine accessors of mapViewDrawTiles, and the sim reads of
*  mapViewCalcSquare / mapViewBuildTileBuffer /
*  mapViewRenderCentered. They exist only to satisfy the
*  linker.
*
*  Part 3 - the tank label's icon hooks and the
*  render-thread test sdl3draw_status.c makes.
*
*  Part 4 - utilGetDir, which mapViewDrawTanks calls, with
*  the body of the game's.
*
*  The tank, builder and shell lists and the tile joining
*  are the game's own: these targets compile
*  src/bolo/screentank.c, screenlgm.c, screenbullet.c and
*  screencalc.c.
*
*  This file MUST NOT enter the WinBolo target, which has
*  bolo_static: it would collide with src/bolo's
*  definitions of the same symbols.
*********************************************************/

#include "lv_global.h"
#include "backend.h"
#include "lv_pillbox.h"
#include "lv_bases.h"
#include "lv_bolo_map.h"
#include "lv_players.h"

#include <stdlib.h>  /* abort */


/* ====================================================================
 * Part 1 - the game's players function, answered by the viewer.
 * ==================================================================== */

/* mapview.c (shared with main game) calls the main-game
 * playersScreenAllience(); forward to the LogViewer's lv_
 * equivalent which uses module-globals for plrs/selfPlayer. */
tankAlliance playersScreenAllience(players *plrs, BYTE selfPlayer,
                                   BYTE playerNum) {
  (void)plrs;
  (void)selfPlayer;
  return lv_playersScreenAllience(playerNum);
}


/* ====================================================================
 * Part 2 — abort stubs (linker-only).
 *
 * Never called at runtime. mapViewDrawTiles and
 * mapView{Centered,BuildTileBuffer,CalcSquare} are not invoked from
 * the logviewer; abort() makes any future accidental call obvious.
 *
 * Forward-declared opaque types so the stubs don't drag server_sim.h
 * (and its bolo internal closure) into the LogViewer's type universe.
 * The linker resolves these by symbol name; type compatibility with
 * the real declarations in server_sim.h isn't required at link time.
 * ==================================================================== */

struct ServerSim;
struct TankRenderInfo;
struct ShellRender;
struct ExplosionRender;
struct LgmRender;
struct TankExplosionRender;

BYTE screenGetPos(screen *value, BYTE xValue, BYTE yValue) {
  (void)value; (void)xValue; (void)yValue;
  abort();
}

bool screenIsMine(screenMines *value, BYTE xValue, BYTE yValue) {
  (void)value; (void)xValue; (void)yValue;
  abort();
}

bool serverSimBaseExistsAt(const struct ServerSim *sim, BYTE x, BYTE y) {
  (void)sim; (void)x; (void)y;
  abort();
}

baseAlliance serverSimBaseGetAllianceAt(struct ServerSim *sim, BYTE x, BYTE y, BYTE viewPlayer) {
  (void)sim; (void)x; (void)y; (void)viewPlayer;
  abort();
}

bool serverSimBaseAmOwnerAt(struct ServerSim *sim, BYTE player, BYTE x, BYTE y) {
  (void)sim; (void)player; (void)x; (void)y;
  abort();
}

bool serverSimPillExistsAt(const struct ServerSim *sim, BYTE x, BYTE y) {
  (void)sim; (void)x; (void)y;
  abort();
}

BYTE serverSimPillGetScreenHealthAt(struct ServerSim *sim, BYTE x, BYTE y, BYTE viewPlayer) {
  (void)sim; (void)x; (void)y; (void)viewPlayer;
  abort();
}

BYTE serverSimGetMapTerrain(const struct ServerSim *sim, BYTE x, BYTE y) {
  (void)sim; (void)x; (void)y;
  abort();
}

bool serverSimMapIsMine(const struct ServerSim *sim, BYTE x, BYTE y) {
  (void)sim; (void)x; (void)y;
  abort();
}

bool serverSimMineExistsAt(struct ServerSim *sim, BYTE x, BYTE y) {
  (void)sim; (void)x; (void)y;
  abort();
}

bool serverSimGetTankRender(struct ServerSim *sim, BYTE i,
                            struct TankRenderInfo *out) {
  (void)sim; (void)i; (void)out;
  abort();
}

tankAlliance serverSimGetTankAllianceFor(struct ServerSim *sim,
                                         BYTE selfPlayer, BYTE tankNum) {
  (void)sim; (void)selfPlayer; (void)tankNum;
  abort();
}

int serverSimGetShellSnapshot(struct ServerSim *sim,
                              struct ShellRender *out, int cap) {
  (void)sim; (void)out; (void)cap;
  abort();
}

int serverSimGetExplosionSnapshot(struct ServerSim *sim,
                                  struct ExplosionRender *out, int cap) {
  (void)sim; (void)out; (void)cap;
  abort();
}

bool serverSimGetLgmRender(struct ServerSim *sim, BYTE i,
                           struct LgmRender *out) {
  (void)sim; (void)i; (void)out;
  abort();
}

int serverSimGetTankExplosionSnapshot(struct ServerSim *sim,
                                      struct TankExplosionRender *out, int cap) {
  (void)sim; (void)out; (void)cap;
  abort();
}


/* ====================================================================
 * Part 3 — tank-label icon hooks (linker-only, return "unavailable").
 *
 * tank_label.c (the label drawer shared with the main game) hangs a
 * country flag or AI-brain badge beside the tank name, built from
 * surfaces that live in flags.c / sdl3imgui.cpp — neither of which
 * the standalone LogViewer links. Returning NULL / false here makes
 * the drawer fall back to rendering the full "name@loc" text,
 * preserving the LogViewer's existing label appearance.
 *
 * Opaque SDL_Surface forward declaration — resolved by symbol name at
 * link time; the real signatures live in flags.h / sdl3imgui.h.
 * ==================================================================== */

struct SDL_Surface;

struct SDL_Surface *flagsGetSurface(const char countryCode[2]) {
  (void)countryCode;
  return NULL;
}

struct SDL_Surface *sdl3ImguiGetBotIconSurface(bool isAlly) {
  (void)isAlly;
  return NULL;
}

bool sdl3ImguiPlayerIsBot(unsigned char playerNum) {
  (void)playerNum;
  return false;
}

/* The viewer has no label-length setting; the bot branch never fires here
 * anyway (see sdl3ImguiPlayerIsBot above). */
bool sdl3ImguiTankLabelsLong(void) {
  return true;
}

/* The log viewer compiles tank_label.c, which asks this to pick a bot's chip.
 * There are no alliances to report when replaying a recording, and the bot
 * branch above never fires here anyway, so the red chip is the answer. */
bool sdl3ImguiPlayerIsAlly(unsigned char playerNum) {
  (void)playerNum;
  return false;
}

/* Render-thread guard, defined in the main client's sdl3draw.c but referenced
 * by the shared sdl3draw_status.c renderers. The standalone LogViewer does all
 * its drawing on the main thread, so the guard is always satisfied here. */
bool sdl3DrawOnRenderThread(void) {
  return true;
}

/* ====================================================================
 * Part 4 - utilGetDir, with the game's body.
 *
 * Not a stub: mapViewDrawTanks calls it in the Classic animation mode
 * (the default) for every tank it draws, to snap a tank facing a
 * diagonal to the diagonal pixel lattice, and the viewer's map draws its
 * tanks with mapViewDrawTanks. src/bolo/util.c cannot be compiled into
 * these targets, so the body is a copy of its utilGetDir.
 * ==================================================================== */

/*********************************************************
*NAME:          utilGetDir
*AUTHOR:        John Morrison
*CREATION DATE: 26/11/98
*LAST MODIFIED: 26/11/98
*PURPOSE:
*  Converts BRadians to 16 direction (0-16)
*
*ARGUMENTS:
*  value - The angle in brandians
*********************************************************/
BYTE utilGetDir(TURNTYPE value) {
  BYTE returnValue; /* Value to return */

  if (value <= 8) {
    returnValue = 0;
  } else if (value <= 24) {
    returnValue = 1;
  } else if (value <= 40) {
    returnValue = 2;
  } else if (value <= 56) {
    returnValue = 3;
  } else if (value <= 72) {
    returnValue = 4;
  } else if (value <= 88) {
    returnValue = 5;
  } else if (value <= 104) {
    returnValue = 6;
  } else if (value <= 120) {
    returnValue = 7;
  } else if (value <= 136) {
    returnValue = 8;
  } else if (value <= 152) {
    returnValue = 9;
  } else if (value <= 168) {
    returnValue = 10;
  } else if (value <= 184) {
    returnValue = 11;
  } else if (value <= 200) {
    returnValue = 12;
  } else if (value <= 216) {
    returnValue = 13;
  } else if (value <= 232) {
    returnValue = 14;
  } else if (value <= 248) {
    returnValue = 15;
  } else {
    returnValue = 0;
  }

  return returnValue;
}
