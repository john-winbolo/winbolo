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

/*********************************************************
 *Name:          Overview Map
 *Filename:      overview_map.c
 *Purpose:
 *  Keeps an OverviewMap in step with the sim. Every update
 *  works out which squares the player can see right now -
 *  the block their tank could scroll over plus a block round
 *  each item they can view through - and rewrites those
 *  squares from the current map. Squares that have dropped
 *  out of that set keep the tile they last carried, so what
 *  the player has walked past stays as they left it.
 *
 *  Which items those are is the server's business: each of
 *  pillboxes, bases and allied tanks is on a visibility
 *  policy, and the client is told what they are. A category
 *  set to always gives every item of its kind the player
 *  could watch a block; key gives one block, on whatever the
 *  player is watching this moment, and takes the block round
 *  their own tank away while they watch it - one view at a
 *  time, the way the classic screen leaves the tank behind
 *  for as long as the player is in an item view; decay gives
 *  a block to the items the player has driven near recently,
 *  fading out as each clock runs down; and off gives none.
 *  The server culls the data itself on the same rules - these
 *  blocks only say what the client is allowed to draw with
 *  what it has been sent.
 *
 *  Two kinds of square are rewritten wherever they are,
 *  because the status panels report both live and a frozen
 *  square would leave the map contradicting them: the one a
 *  pillbox has just been lifted from, and every base's. A
 *  base square is its alliance and nothing else. The lifted
 *  pill's square goes back to the ground that was under the
 *  pillbox when the square was last seen, which the memory
 *  notes for the purpose, so taking a pillbox off shows
 *  nothing that has happened there since.
 *
 *  Dying closes the block round the tank rather than
 *  holding it: the player watches their own explosion, and
 *  then the fog comes back over the wreck at the moment the
 *  classic main view cuts to static. That is what stops a
 *  dead player watching the square that killed them, which
 *  the classic view has always denied them. The static that
 *  goes with it comes at the end of the wait instead - the
 *  map goes dark, and the snow is the last thing before the
 *  respawn.
 *
 *  The memory opens seeded: when a map lands, every square
 *  is stamped once from it in the remembered (not-live)
 *  style, so the whole map reads dimmed from the first
 *  frame - the terrain is in the map file every client
 *  holds, so the picture gives nothing away - and only the
 *  live regions brighten over it. From then on a seeded
 *  square behaves exactly like a walked-past one: it holds
 *  what it was stamped with until it goes live, so terrain
 *  changes on ground the player cannot see stay invisible.
 *********************************************************/

#include "global.h"
#include "overview_map.h"
#include "bases.h"
#include "game_sim.h"
#include "pillbox.h"
#include "players.h"
#include "sight.h"
#include "tilenum.h"
#include "viewport.h"

/* Every block this file builds round the tank is at most SIGHT_MAX_SIDE on a
 * side, so one SIGHT_MASK_BYTES buffer always holds its mask: the only two
 * halves in play are OVERVIEW_TANK_HALF for Expanded and OVERVIEW_CLASSIC_HALF
 * for Classic, and the wider of the two is what SIGHT_MAX_HALF is sized from.
 * overviewStampRect indexes that buffer by the block's own width, so a block
 * wider than this would run off the end of it. */
BOLO_STATIC_ASSERT(2 * OVERVIEW_TANK_HALF + 1 <= SIGHT_MAX_SIDE,
                   tank_block_fits_the_sight_mask);
BOLO_STATIC_ASSERT(2 * OVERVIEW_CLASSIC_HALF + 1 <= SIGHT_MAX_SIDE,
                   classic_block_fits_the_sight_mask);

bool overviewWindowFollowsView(OverviewWindow w) {
  /* None is asked this because the server still builds a block for it: the
   * client never draws one, so the narrow block is the right answer - the
   * least to keep live for a window nothing is going to show. Only Expanded
   * asks for the wide one. */
  return w != overviewWindowExpanded;
}

/* Brings an inclusive rect back inside the map. Shared so a block placed by
 * its corner is trimmed exactly the way one built round a centre is. */
static void overviewRectTrimToMap(OverviewRect *r) {
  if (r->left < 0) {
    r->left = 0;
  }
  if (r->top < 0) {
    r->top = 0;
  }
  if (r->right > MAP_ARRAY_SIZE - 1) {
    r->right = MAP_ARRAY_SIZE - 1;
  }
  if (r->bottom > MAP_ARRAY_SIZE - 1) {
    r->bottom = MAP_ARRAY_SIZE - 1;
  }
}

/* An inclusive square block centred on (cx,cy), trimmed to the map, live
 * outright. The centre and half-width are ints so a block over the top or left
 * edge clamps instead of wrapping through zero. Zeroed first so the whole
 * object is written: the frontend compares stored rects byte for byte to
 * decide it can reuse a fog mask, and padding it never sees would otherwise
 * report a change on a tick where nothing moved. */
static OverviewRect overviewRectAround(int cx, int cy, int half) {
  OverviewRect r; /* Rect to return */

  memset(&r, 0, sizeof(r));
  r.alpha = 255;
  r.originX = (BYTE)cx;
  r.originY = (BYTE)cy;
  r.left = cx - half;
  r.top = cy - half;
  r.right = cx + half;
  r.bottom = cy + half;
  overviewRectTrimToMap(&r);
  return r;
}

/* The block of squares round the player's own tank, which is the one thing the
 * overview window picks between. Expanded is the whole scroll envelope centred
 * on the tank, the block the map has always drawn.
 *
 * Classic is the classic window's own 15x15 placed where that view is sitting:
 * it keeps scrolling whether or not it is on screen, so its first visible
 * square says where the player is looking, and autoscroll and the scroll keys
 * move the block by moving it. With no reading to place it from - a dead tank,
 * or an item view just left - the same 15x15 goes round the tank instead. The
 * rect comes out live outright either way, so it is the same kind of rect the
 * tank has always had. */
static void overviewTankBlock(const OverviewViewInputs *in, BYTE tankMX,
                              BYTE tankMY, OverviewRect *out) {
  if (overviewWindowFollowsView(in->window) == FALSE) {
    *out = overviewRectAround((int)tankMX, (int)tankMY, OVERVIEW_TANK_HALF);
    return;
  }
  if (in->viewValid == FALSE) {
    *out = overviewRectAround((int)tankMX, (int)tankMY, OVERVIEW_CLASSIC_HALF);
    return;
  }

  memset(out, 0, sizeof(*out));
  out->alpha = 255;
  /* The window is placed by the classic view and looked out of by the tank, so
   * unlike every other block its origin is nowhere near its centre. */
  out->originX = tankMX;
  out->originY = tankMY;
  out->left = (int)in->viewLeft;
  out->top = (int)in->viewTop;
  out->right = out->left + 2 * OVERVIEW_CLASSIC_HALF;
  out->bottom = out->top + 2 * OVERVIEW_CLASSIC_HALF;
  overviewRectTrimToMap(out);
}

/* Rewrites every square of an inclusive rect from the current sim state.
 * Apart from overviewMapReset, this and overviewClearPillSquare below are the
 * only writers of the tiles of the player's map memory - nothing else may
 * touch them, or the memory stops being a record of what was seen. (The 3D
 * views and previews fill OverviewMaps of their own.)
 * Returns TRUE if any byte came out different.
 *
 * A live rect grants sight along with the ground. Both bits come from the
 * mask this rect is stamped with, so what the caller passes decides them.
 *
 * vis is the rect's sight mask - one byte per square, indexed over this rect
 * the way sight.h describes - and NULL for a rect nothing blocks sight in. A
 * square the mask calls hidden is not rewritten at all: it holds the tile and
 * the mine it last showed, which is the whole of what the player remembers of
 * ground they cannot see into, and carries OVERVIEW_F_HIDDEN in place of the
 * live and sight bits so nothing moving on it is drawn and the fog stays over
 * it.
 *
 * A square showing a pillbox also has the ground under it written to
 * OverviewMap::under, and every other square written there gets
 * OVERVIEW_UNSEEN, so a pillbox that has moved off leaves nothing behind.
 *
 * A square written as a pillbox also has the ground under it noted, in
 * OverviewMap::ground. The pillbox covers that ground, so the tile alone
 * would leave nothing to go back to when the pillbox leaves; see
 * overviewClearPillSquare.
 *
 * The two notes are taken together and are not the same thing. ground is the
 * tile the square shows to this player without the pillbox, so a base there
 * comes out as the base in its owner's colour, and it is left alone on squares
 * with no pillbox. under is the terrain alone, base or no base, which is what
 * the 3D view stands a pillbox on, and it is the same thing every frontend that
 * fills a map memory of its own writes there. */
static bool overviewStampRect(OverviewMap *om, struct GameSim *sim, BYTE me,
                              const OverviewRect *r, bool setLive,
                              const BYTE *vis) {
  bool changed;  /* Did any byte move */
  bool isMine;   /* Mine visible on this square */
  bool underMine; /* Mine on the ground under a pillbox; not kept */
  BYTE tileNum;  /* Tile the square shows now */
  BYTE underNum; /* Tile the ground under a pillbox on it shows */
  BYTE liveBits; /* What being inside this rect is worth, the same everywhere */
  BYTE flagBits; /* Flags the square carries now */
  int stride;    /* Squares across the rect, which is the mask's row length */
  int x;         /* Looping variable */
  int y;         /* Looping variable */

  liveBits = 0;
  if (setLive == TRUE) {
    liveBits = (BYTE)(OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT);
  }
  stride = r->right - r->left + 1;

  changed = FALSE;
  for (x = r->left; x <= r->right; x++) {
    for (y = r->top; y <= r->bottom; y++) {
      if (vis != NULL && vis[(y - r->top) * stride + (x - r->left)] == 0) {
        flagBits = (BYTE)(OVERVIEW_F_HIDDEN |
                          (om->flags[x][y] & OVERVIEW_F_MINE));
        if (om->flags[x][y] != flagBits) {
          om->flags[x][y] = flagBits;
          changed = TRUE;
        }
        continue;
      }

      isMine = FALSE;
      tileNum = viewportCalcSquarePure(sim, me, (BYTE)x, (BYTE)y, &isMine);
      flagBits = (BYTE)(liveBits | (isMine == TRUE ? OVERVIEW_F_MINE : 0));
      /* What the map has under a pillbox, for the 3D view to stand it on.
         There are only ever a few pillbox squares, so the extra working out
         costs next to nothing. */
      underNum = OVERVIEW_UNSEEN;
      if (pillsIsPillTile(tileNum) == TRUE) {
        underNum = viewportCalcGroundPure(sim, (BYTE)x, (BYTE)y, &underMine);
      }
      if (om->under[x][y] != underNum) {
        om->under[x][y] = underNum;
        changed = TRUE;
      }

      if (om->tile[x][y] == OVERVIEW_UNSEEN && tileNum != OVERVIEW_UNSEEN) {
        om->seenCount++;
      }
      if (om->tile[x][y] != tileNum) {
        om->tile[x][y] = tileNum;
        changed = TRUE;
      }
      if (om->flags[x][y] != flagBits) {
        om->flags[x][y] = flagBits;
        changed = TRUE;
      }
      if (pillsIsPillTile(tileNum) == TRUE) {
        underMine = FALSE;
        om->ground[x][y] = viewportCalcSquareGround(sim, me, (BYTE)x, (BYTE)y,
                                                    &underMine);
      }
    }
  }
  return changed;
}

/* Takes a pillbox off one square of the memory, for a pill the player knows
 * has left it. The only writer of the memory's tiles besides overviewStampRect
 * and overviewMapReset, and it writes one thing: the base or the ground that
 * was under the pillbox when the square was last written, which
 * overviewStampRect noted at the time.
 * Returns TRUE if any byte moved.
 *
 * It reads nothing from the sim. The square may be one the player cannot see
 * into, and what the sim has there now is not theirs to be shown: a second
 * pillbox can have taken the square since the last update, and the ground can
 * have changed under the first - a scenario can write it, and a wall can go up
 * between the pickup and the next update. Either would go onto the map through
 * a sight obstruction, and the hidden-square rule would then keep it there. If
 * the square is one the player can see, the live pass that follows draws
 * whatever is on it now.
 *
 * Nothing is written unless the memory is drawing a pillbox there. The record
 * can hold a square the pill was never drawn at: the server confirms the
 * square of any pill inside the area it sends, whether or not the player has a
 * line of sight to it, so a pill put down behind a wall is known to be there
 * while the memory goes on showing the ground it last saw. Such a square has
 * nothing on it to take off.
 *
 * The square comes out with no live, sight or hidden bit, as a stamp outside
 * every block leaves it; one inside a block gets them back from that same
 * pass. It comes out with no mine either: a square showing a pillbox carries
 * none, and one laid since is no more the player's to see than the ground.
 *
 * The note of the ground under the pillbox kept for the 3D view goes as well,
 * the same as a stamp leaves it on a square with no pillbox. */
static bool overviewClearPillSquare(OverviewMap *om, BYTE x, BYTE y) {
  bool changed; /* Did any byte move */

  if (pillsIsPillTile(om->tile[x][y]) == FALSE ||
      om->ground[x][y] == OVERVIEW_UNSEEN) {
    return FALSE;
  }

  changed = FALSE;
  if (om->tile[x][y] != om->ground[x][y]) {
    om->tile[x][y] = om->ground[x][y];
    changed = TRUE;
  }
  if (om->under[x][y] != OVERVIEW_UNSEEN) {
    om->under[x][y] = OVERVIEW_UNSEEN;
    changed = TRUE;
  }
  if (om->flags[x][y] != 0) {
    om->flags[x][y] = 0;
    changed = TRUE;
  }
  return changed;
}

/* The mask for the last stamp a block gets as it stops being live, or NULL
 * when there is none to build. That stamp writes the ground as it is now, so
 * without a mask a block that is going away would show the player everything it
 * had been keeping from them on the way out - which is repeatable on purpose by
 * watching a pillbox for a tick.
 *
 * The rect is last update's, so the origin on it is where the block was
 * actually looked out of then rather than anywhere this update is reporting: a
 * tank that has really gone reads as the map origin, and a pillbox that has
 * been picked up is not on the map at all.
 *
 * Every square is marked seen first, so a block too wide for the buffer reads
 * as nothing being hidden rather than as whatever was in it. */
static const BYTE *overviewFarewellMask(const OverviewMap *om,
                                        struct GameSim *sim,
                                        const OverviewRect *r, BYTE *vis) {
  if (om->hiddenActive == FALSE) {
    return NULL;
  }
  memset(vis, 1, SIGHT_MASK_BYTES);
  sightBuildMaskRules(&sim->mp, &sim->pb, r->originX, r->originY,
                      SIGHT_SUB_CENTRE, SIGHT_SUB_CENTRE, r, vis,
                      om->sightRules);
  return vis;
}

/* TRUE when the square falls inside any of the count rects. There are never
 * more than OVERVIEW_MAX_REGIONS of them, so the walk is cheap. */
static bool overviewPointInRects(const OverviewRect *r, int count, int x,
                                 int y) {
  int i; /* Looping variable */

  for (i = 0; i < count; i++) {
    if (x >= r[i].left && x <= r[i].right && y >= r[i].top &&
        y <= r[i].bottom) {
      return TRUE;
    }
  }
  return FALSE;
}

/* Drops OVERVIEW_F_LIVE, OVERVIEW_F_SIGHT and OVERVIEW_F_HIDDEN over a rect,
 * leaving the tiles alone. All three go together: a square that has left every
 * rect is neither live, in sight, nor inside a block it could be hidden in, and
 * dropping one without the others would leave a stale bit on it for good.
 * Squares that still fall inside one of the keep rects are left untouched: they
 * have not left the live set, and stripping the flags off them only to have
 * them put straight back would report a change on a tick where nothing moved.
 * Returns TRUE if any square that has genuinely left was carrying one of
 * them. */
static bool overviewClearLiveRect(OverviewMap *om, const OverviewRect *r,
                                  const OverviewRect *keep, int keepCount) {
  bool changed; /* Did any byte move */
  int x;        /* Looping variable */
  int y;        /* Looping variable */

  changed = FALSE;
  for (x = r->left; x <= r->right; x++) {
    for (y = r->top; y <= r->bottom; y++) {
      if (overviewPointInRects(keep, keepCount, x, y) == TRUE) {
        continue;
      }
      if ((om->flags[x][y] &
           (OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT | OVERVIEW_F_HIDDEN)) != 0) {
        om->flags[x][y] = (BYTE)(om->flags[x][y] &
                                 ~(OVERVIEW_F_LIVE | OVERVIEW_F_SIGHT |
                                   OVERVIEW_F_HIDDEN));
        changed = TRUE;
      }
    }
  }
  return changed;
}

/* TRUE when the two region sets are not the same rects in the same order.
 * Alpha counts: a region a tick further into its fade is a region the map has
 * to be redrawn for, so a tick that only moves the fade still reports a
 * change. */
static bool overviewRegionsDiffer(const OverviewRect *a, int aCount,
                                  const OverviewRect *b, int bCount) {
  int i; /* Looping variable */

  if (aCount != bCount) {
    return TRUE;
  }
  for (i = 0; i < aCount; i++) {
    if (a[i].left != b[i].left || a[i].top != b[i].top ||
        a[i].right != b[i].right || a[i].bottom != b[i].bottom ||
        a[i].alpha != b[i].alpha || a[i].originX != b[i].originX ||
        a[i].originY != b[i].originY) {
      return TRUE;
    }
  }
  return FALSE;
}

void overviewMapReset(OverviewMap *om) {
  if (om == NULL) {
    return;
  }

  memset(om->tile, OVERVIEW_UNSEEN, sizeof(om->tile));
  memset(om->flags, 0, sizeof(om->flags));
  memset(om->under, OVERVIEW_UNSEEN, sizeof(om->under));
  memset(om->ground, OVERVIEW_UNSEEN, sizeof(om->ground));
  om->hiddenActive = FALSE;
  memset(om->live, 0, sizeof(om->live));
  om->liveCount = 0;
  memset(om->prevLive, 0, sizeof(om->prevLive));
  om->prevLiveCount = 0;
  om->tankWasLive = FALSE;
  om->lastTankMX = 0;
  om->lastTankMY = 0;
  om->haveLastTank = FALSE;
  om->lastViewLeft = 0;
  om->lastViewTop = 0;
  om->haveLastView = FALSE;
  memset(om->pillWasLive, 0, sizeof(om->pillWasLive));
  memset(om->baseWasLive, 0, sizeof(om->baseWasLive));
  memset(om->allyWasLive, 0, sizeof(om->allyWasLive));
  memset(om->pillWasInTank, 0, sizeof(om->pillWasInTank));
  memset(om->pillWasMoved, 0, sizeof(om->pillWasMoved));
  memset(om->pillHadSquare, 0, sizeof(om->pillHadSquare));
  memset(om->pillLastX, 0, sizeof(om->pillLastX));
  memset(om->pillLastY, 0, sizeof(om->pillLastY));
  om->generation = 0;
  om->seenCount = 0;
}

void overviewMapSeedAll(OverviewMap *om, struct GameSim *sim,
                        BYTE myPlayerNum) {
  OverviewRect all; /* The whole map, one stamp */

  if (om == NULL || sim == NULL) {
    return;
  }

  memset(&all, 0, sizeof(all));
  all.left = 0;
  all.top = 0;
  all.right = MAP_ARRAY_SIZE - 1;
  all.bottom = MAP_ARRAY_SIZE - 1;
  if (overviewStampRect(om, sim, myPlayerNum, &all, FALSE, NULL) == TRUE) {
    om->generation++;
  }
}

/* Where the blackout starts for a death of this kind, in ticks left on the
 * death wait — the same tick the classic main view cuts to static. A tank that
 * has drowned sinks slowly and is given longer to watch; anything else takes
 * the shell and mine figure, which is also what an unrecognised cause gets:
 * the blackout is what stops a dead player watching the square that killed
 * them, so a cause this does not know has to black out too. */
static int overviewDeathBlackoutStart(int lastDeath) {
  if (lastDeath == LAST_DEATH_BY_DEEPSEA) {
    return STATIC_ON_TICKS_DEEPSEA;
  }
  return STATIC_ON_TICKS;
}

bool overviewMapDeathBlackout(int deathWait, int lastDeath) {
  return deathWait > 0 && deathWait <= overviewDeathBlackoutStart(lastDeath);
}

/* The rules a stock server runs — the VIEW_POLICY_STOCK_* set, meaning A in
 * view_policy.h — plus the tank view, for a caller that fills the rest in
 * itself. Not a wire fallback: a reader working out what a sender that named
 * no rules meant must not come here.
 *
 * window and lineOfSight are deliberately left on the memset zero, which reads
 * as the expanded window with sight off. Sight off is the stock value; the
 * window is not, stock being OVERVIEW_WINDOW_STOCK (Classic). Classic changes
 * the tank block from the 29x29 envelope to the 15x15 placed from the classic
 * view, which would move every caller that does not set the window itself, so
 * the window stays on the wire default until that is worth doing as a change
 * of its own. */
void overviewViewInputsDefaults(OverviewViewInputs *in) {
  if (in == NULL) {
    return;
  }

  memset(in, 0, sizeof(*in));
  in->policy[viewCategoryPill] = VIEW_POLICY_STOCK_PILL;
  in->policy[viewCategoryBase] = VIEW_POLICY_STOCK_BASE;
  in->policy[viewCategoryAlly] = VIEW_POLICY_STOCK_ALLY;
  in->viewKind = VIEW_KIND_TANK;
}

/* One item's proximity clock, or 0 for a caller that keeps no clocks. */
static uint32_t overviewNearTick(const uint32_t *clocks, int idx) {
  return (clocks == NULL) ? 0u : clocks[idx];
}

bool overviewViewDecayLive(const OverviewViewInputs *in, ViewCategory cat,
                           uint32_t nearTick, BYTE *outAlpha) {
  uint32_t window;    /* Ticks a stamp stays good for */
  uint32_t fade;      /* Ticks of that window the fade takes */
  uint32_t age;       /* Ticks since the stamp */
  uint32_t remaining; /* Ticks of the window left */
  BYTE     ignored;   /* Somewhere to put the alpha a caller does not want */

  if (outAlpha == NULL) {
    outAlpha = &ignored;
  }
  *outAlpha = 255;
  if (in == NULL || nearTick == 0 || in->ticksPerSec == 0) {
    return FALSE;
  }
  window = (uint32_t)in->decaySecs[cat] * in->ticksPerSec;
  age = in->nowTick - nearTick;
  if (age > window) {
    return FALSE;
  }

  remaining = window - age;
  fade = (uint32_t)VIEW_DECAY_FADE_SECS * in->ticksPerSec;
  if (remaining < fade) {
    *outAlpha = (BYTE)((255u * remaining + fade - 1u) / fade);
  }
  return TRUE;
}

/* Whether an item of this category earns a region this update, and how bright
 * it is. qualifies is the item-view test for its kind — the policy only ever
 * takes items away from that, never adds one. index is the pill or base index
 * or the ally's player number, which viewPolicyKey compares against what the
 * player is watching. */
static bool overviewItemLive(const OverviewViewInputs *in, ViewCategory cat,
                             bool qualifies, uint8_t kind, BYTE index,
                             const uint32_t *clocks, BYTE *outAlpha) {
  *outAlpha = 255;
  if (in == NULL || qualifies == FALSE) {
    return FALSE;
  }

  switch (in->policy[cat]) {
  case viewPolicyAlways:
    return TRUE;
  case viewPolicyKey:
    return in->viewKind == kind && in->viewTarget == index;
  case viewPolicyDecay:
    return overviewViewDecayLive(in, cat, overviewNearTick(clocks, (int)index),
                                 outAlpha);
  default: /* viewPolicyOff, and anything this client does not know */
    return FALSE;
  }
}

/* The three per-category predicates the build and the farewell replay share.
 * Both have to reach the same answer for the same item, or a stale rect would
 * be paired with the wrong region. */
static bool overviewPillLive(struct GameSim *sim, BYTE myPlayerNum,
                             const OverviewViewInputs *in, BYTE i,
                             BYTE *outAlpha) {
  bool canView = pillsCanView(sim, &sim->pb, i, myPlayerNum);

  if (pillsIsActive(&sim->pb, (BYTE)(i + 1)) == FALSE) {
    return FALSE;
  }
  return overviewItemLive(in, viewCategoryPill, canView, VIEW_KIND_PILL, i,
                          in == NULL ? NULL : in->pillNearTick, outAlpha);
}

static bool overviewBaseLive(struct GameSim *sim, BYTE myPlayerNum,
                             const OverviewViewInputs *in, BYTE i,
                             BYTE *outAlpha) {
  bool canView = basesCanView(sim, &sim->bs, i, myPlayerNum);

  if (basesIsActive(&sim->bs, (BYTE)(i + 1)) == FALSE) {
    return FALSE;
  }
  return overviewItemLive(in, viewCategoryBase, canView, VIEW_KIND_BASE, i,
                          in == NULL ? NULL : in->baseNearTick, outAlpha);
}

/* playersCanAllyView answers for sim->viewPlayer, which is the local player on
 * a client. Our own slot is turned away here as well, so a caller whose
 * viewPlayer has not been set still never watches itself. */
static bool overviewAllyLive(struct GameSim *sim, BYTE myPlayerNum,
                             const OverviewViewInputs *in, BYTE t,
                             BYTE *outAlpha) {
  bool canView;

  *outAlpha = 255;
  if (in == NULL || t == myPlayerNum) {
    return FALSE;
  }
  canView = playersCanAllyView(sim, in->allyViewable, t);
  return overviewItemLive(in, viewCategoryAlly, canView, VIEW_KIND_ALLY, t,
                          in->allyNearTick, outAlpha);
}

/* Whether the player is watching an item through a category on viewPolicyKey
 * and that item still earns its block. Key is one view at a time: while this
 * holds, the block round the player's own tank is not built either, so the map
 * shows the one thing being watched and nothing else — the same single screen
 * the classic view gives them while they are in an item view. This is the map
 * choosing what to draw, not what it has: the server sends the recipient's own
 * tank screen whatever it is watching, because the client predicts its tank
 * against that ground. The three predicates each turn an out-of-range target
 * away, so the watched index needs no checking here. */
static bool overviewKeyViewLive(struct GameSim *sim, BYTE myPlayerNum,
                                const OverviewViewInputs *in) {
  BYTE alpha; /* Where the predicates report brightness; unwanted here */

  if (in == NULL) {
    return FALSE;
  }

  switch (in->viewKind) {
  case VIEW_KIND_PILL:
    return in->policy[viewCategoryPill] == viewPolicyKey &&
           overviewPillLive(sim, myPlayerNum, in, in->viewTarget, &alpha);
  case VIEW_KIND_BASE:
    return in->policy[viewCategoryBase] == viewPolicyKey &&
           overviewBaseLive(sim, myPlayerNum, in, in->viewTarget, &alpha);
  case VIEW_KIND_ALLY:
    return in->policy[viewCategoryAlly] == viewPolicyKey &&
           overviewAllyLive(sim, myPlayerNum, in, in->viewTarget, &alpha);
  default:
    return FALSE; /* the tank view, and a kind this client does not know */
  }
}

int overviewMapBuildRegions(struct GameSim *sim, BYTE myPlayerNum,
                            const OverviewViewInputs *in,
                            const OverviewRect *tankRect, OverviewRect *out,
                            int maxOut) {
  int count;     /* Rects written so far */
  bool keyView;  /* Is the player watching an item that closes the tank's own
                    block */
  BYTE alpha;    /* How bright the item under test is */
  BYTE numPills; /* Pills on the map */
  BYTE numBases; /* Bases on the map */
  BYTE i;        /* Looping variable */

  count = 0;
  if (sim == NULL || in == NULL || out == NULL || maxOut <= 0) {
    return 0;
  }

  /* Watching an item closes the block round the tank. */
  keyView = overviewKeyViewLive(sim, myPlayerNum, in);

  if (tankRect != NULL && count < maxOut && keyView == FALSE) {
    out[count] = *tankRect;
    count++;
  }

  numPills = pillsGetNumPills(&sim->pb);
  for (i = 0; i < numPills && count < maxOut; i++) {
    if (overviewPillLive(sim, myPlayerNum, in, i, &alpha) == TRUE) {
      out[count] = overviewRectAround((int)sim->pb->item[i].x,
                                      (int)sim->pb->item[i].y,
                                      OVERVIEW_PILL_HALF);
      out[count].alpha = alpha;
      count++;
    }
  }

  numBases = basesGetNumBases(&sim->bs);
  for (i = 0; i < numBases && count < maxOut; i++) {
    if (overviewBaseLive(sim, myPlayerNum, in, i, &alpha) == TRUE) {
      out[count] = overviewRectAround((int)sim->bs->item[i].x,
                                      (int)sim->bs->item[i].y,
                                      OVERVIEW_PILL_HALF);
      out[count].alpha = alpha;
      count++;
    }
  }

  /* An allied tank is watched at the square it was last seen on, which is the
   * one the ally view centres on — the client holds no tank object for anybody
   * but itself, so the players struct is the only position there is.
   *
   * The block is the watched-item size, not the tank one. An item view cannot
   * be scrolled — the pan keys step to the next item rather than moving the
   * picture — so watching an ally shows exactly the 15x15 around them, the
   * same as a pillbox or a base. The wider block is the player's own tank's,
   * because that is the one view the classic screen can be scrolled around. */
  for (i = 0; i < MAX_TANKS && count < maxOut; i++) {
    if (overviewAllyLive(sim, myPlayerNum, in, i, &alpha) == TRUE) {
      out[count] = overviewRectAround((int)sim->plyrs->item[i].mapX,
                                      (int)sim->plyrs->item[i].mapY,
                                      OVERVIEW_PILL_HALF);
      out[count].alpha = alpha;
      count++;
    }
  }

  return count;
}

void overviewMapUpdate(OverviewMap *om, struct GameSim *sim, BYTE myPlayerNum,
                       const OverviewViewInputs *in, bool haveTank,
                       int tankDeathWait, BYTE tankMX, BYTE tankMY) {
  bool tankLive; /* Is there a tank region this update */
  BYTE useMX;    /* Square that region is placed from */
  BYTE useMY;    /* Square that region is placed from */
  OverviewRect tankRect;   /* The region itself, once placed */
  OverviewViewInputs held; /* in, with the view a dead tank last had */
  const OverviewViewInputs *blockIn; /* Which of the two places the block */
  bool changed;  /* Did anything move this update */
  BYTE alpha;    /* Where the predicates report brightness; only whether
                    there is a region at all is wanted here */
  BYTE numPills; /* Pills on the map */
  BYTE numBases; /* Bases on the map */
  bool nowInTank;      /* Is this pill being carried this update */
  bool nowMoved;       /* Is this pill known to have left the square we hold */
  bool nowOnMap;       /* Does this pill's record mean anything this update */
  OverviewRect square; /* A single square being held current on its own */
  bool hideOn;         /* Is sight hiding squares inside the live blocks */
  const BYTE *visPtr;  /* The mask the rect being stamped is masked with */
  BYTE vis[SIGHT_MASK_BYTES]; /* One block's mask, rebuilt for each of them */
  BYTE sightUnion[MAP_ARRAY_SIZE * MAP_ARRAY_SIZE / 8]; /* Current sight bits */
  int idx;       /* Which prevLive rect the replay is up to */
  int i;         /* Looping variable */

  if (om == NULL || sim == NULL || in == NULL) {
    return;
  }

  /* Which square the tank block sits on, if there is one at all. A tank with a
   * position of its own records the square here on the way past; one that is
   * dead and still in its slot has none to give - a dead tank reads as the map
   * origin - so it holds the block on the square it last had one, and the
   * player watches their own wreck instead of the ground round it greying out
   * the moment they die. The block is held at full size for the whole wait;
   * what stops a dead player watching the square that killed them is the
   * blackout the view draws over the lot, not the block shrinking underneath
   * it. A tank that has really gone has no block at all, which is what
   * releases it and lets the farewell stamp below run.
   *
   * Where the classic view was sitting is recorded alongside the square, for
   * the same reason: a dead tank leaves that view wherever it stopped and
   * reports nothing, so the Classic window, which places the block from that
   * view, has to be handed the last readings taken while the tank was alive.
   * The block then holds where the player was looking rather than snapping to
   * the wreck.
   */
  tankLive = haveTank;
  useMX = tankMX;
  useMY = tankMY;
  blockIn = in;
  if (haveTank == TRUE) {
    om->lastTankMX = tankMX;
    om->lastTankMY = tankMY;
    om->haveLastTank = TRUE;
    if (in->viewValid == TRUE) {
      om->lastViewLeft = in->viewLeft;
      om->lastViewTop = in->viewTop;
      om->haveLastView = TRUE;
    }
  } else if (tankDeathWait > 0 && om->haveLastTank == TRUE) {
    tankLive = TRUE;
    useMX = om->lastTankMX;
    useMY = om->lastTankMY;
    held = *in;
    held.viewLeft = om->lastViewLeft;
    held.viewTop = om->lastViewTop;
    held.viewValid = om->haveLastView;
    blockIn = &held;
  }
  overviewTankBlock(blockIn, useMX, useMY, &tankRect);

  /* Watching an item under viewPolicyKey closes the block round the tank, so
   * the map shows the one thing being watched. Asked here as well so
   * tankWasLive records what was actually built and the farewell replay below
   * stays paired with the regions that produced its rects. */
  if (overviewKeyViewLive(sim, myPlayerNum, in) == TRUE) {
    tankLive = FALSE;
  }

  memcpy(om->prevLive, om->live, sizeof(om->prevLive));
  om->prevLiveCount = om->liveCount;

  om->liveCount = overviewMapBuildRegions(
      sim, myPlayerNum, in, (tankLive == TRUE) ? &tankRect : NULL, om->live,
      OVERVIEW_MAX_REGIONS);
  changed = overviewRegionsDiffer(om->live, om->liveCount, om->prevLive,
                                  om->prevLiveCount);

  /* Farewell stamp. A region that has just stopped being live gets one last
   * write from the state as it is now, so an allied pill that has died freezes
   * dead, one that has been captured freezes in the captor's colour, a base
   * that has changed hands freezes in the new one, and an ally that has died
   * or left freezes on the ground they were last standing on rather than a
   * tick stale. A decay clock running out ends a region the same way.
   * overviewMapBuildRegions emits the tank rect first when there is one, then
   * pills, bases and allied tanks each in ascending index, so walking the same
   * order over last update's owners pairs each stale rect with the region that
   * produced it. The order is contractual: position on the list is the only
   * thing tying a stale rect to its region.
   *
   * Each block takes the mask it was stamped under, so ground the player could
   * not see into stays as they last saw it on the way out as well as on the way
   * in - a pillbox's block as much as the tank's, each from the square it was
   * looked out of. om->hiddenActive is still last update's value at this point
   * - it is rewritten below, after this replay - and last update is what these
   * rects came from, so this is the flag to read. Moving that assignment above
   * here would quietly take the mask away. */
  idx = 0;
  if (om->tankWasLive == TRUE) {
    if (tankLive == FALSE && idx < om->prevLiveCount) {
      visPtr = overviewFarewellMask(om, sim, &om->prevLive[idx], vis);
      if (overviewStampRect(om, sim, myPlayerNum, &om->prevLive[idx], FALSE,
                            visPtr) == TRUE) {
        changed = TRUE;
      }
    }
    idx++;
  }
  for (i = 0; i < MAX_PILLS; i++) {
    if (om->pillWasLive[i] == FALSE) {
      continue;
    }
    if (idx < om->prevLiveCount &&
        overviewPillLive(sim, myPlayerNum, in, (BYTE)i, &alpha) == FALSE) {
      visPtr = overviewFarewellMask(om, sim, &om->prevLive[idx], vis);
      if (overviewStampRect(om, sim, myPlayerNum, &om->prevLive[idx], FALSE,
                            visPtr) == TRUE) {
        changed = TRUE;
      }
    }
    idx++;
  }
  for (i = 0; i < MAX_BASES; i++) {
    if (om->baseWasLive[i] == FALSE) {
      continue;
    }
    if (idx < om->prevLiveCount &&
        overviewBaseLive(sim, myPlayerNum, in, (BYTE)i, &alpha) == FALSE) {
      visPtr = overviewFarewellMask(om, sim, &om->prevLive[idx], vis);
      if (overviewStampRect(om, sim, myPlayerNum, &om->prevLive[idx], FALSE,
                            visPtr) == TRUE) {
        changed = TRUE;
      }
    }
    idx++;
  }
  for (i = 0; i < MAX_TANKS; i++) {
    if (om->allyWasLive[i] == FALSE) {
      continue;
    }
    if (idx < om->prevLiveCount &&
        overviewAllyLive(sim, myPlayerNum, in, (BYTE)i, &alpha) == FALSE) {
      visPtr = overviewFarewellMask(om, sim, &om->prevLive[idx], vis);
      if (overviewStampRect(om, sim, myPlayerNum, &om->prevLive[idx], FALSE,
                            visPtr) == TRUE) {
        changed = TRUE;
      }
    }
    idx++;
  }

  /* Pickup clear. A pillbox that has just been lifted into a tank leaves the
   * square it stood on, and the memory has to be told: the square is frozen,
   * so nothing else will ever rewrite it and the map would keep drawing a
   * pillbox on ground that has not had one since. Only the one square is
   * rewritten, and a pill leaves its map position behind when it is carried,
   * so that position is the square the memory is showing it at.
   *
   * This says nothing the player was not already being told - the status
   * panel draws every carried pill as in-tank, whoever is carrying it. Where
   * it is put down is a different matter, and stays hidden: the new square is
   * written only if it is one the player can see.
   *
   * The same goes for a pillbox the client has just learned is no longer on
   * the square it holds for it, without having seen it lifted: one moved
   * before this player joined, which the server reports as having left its
   * square. The memory was seeded with a pillbox there when the map landed,
   * and no pickup will ever arrive to take it off again.
   *
   * And for a pillbox whose record turns up on a different square with
   * neither of those seen first: the pickup was lost on the way, or the update
   * that carried it and the one that put it down both landed between two of
   * these updates, or a scenario moved it outright or took it off the map. The
   * record only takes a new square when the client is told where the pillbox
   * now is, and a removal is announced to everyone, so the square it held
   * before is one the player already knows it has left.
   *
   * Each of these clears a square once, when the memory may still be showing
   * the pillbox on it, and never again while it stays carried or known to have
   * left. A carried pill put down out of sight keeps the square it was lifted
   * from and becomes one known to have left it, and a pill known to have left
   * can be lifted in turn: neither is news about that square, which was
   * cleared the first time. A second clear would take off another pillbox
   * that had been seen on the square since.
   *
   * overviewClearPillSquare does the writing, and holds the rules about what
   * it may show: nothing on a square the memory is not drawing a pillbox on,
   * and nothing the sim has there now - only the ground last seen under the
   * pillbox that left. */
  numPills = pillsGetNumPills(&sim->pb);
  for (i = 0; i < MAX_PILLS; i++) {
    nowOnMap = (bool)(i < (int)numPills &&
                      pillsIsActive(&sim->pb, (BYTE)(i + 1)) != FALSE);
    nowInTank = (nowOnMap == TRUE) ? sim->pb->item[i].inTank : FALSE;
    nowMoved = (nowOnMap == TRUE)
                   ? (bool)(pillsGetPosState(&sim->pb, (BYTE)i) ==
                            PILL_SQUARE_MOVED)
                   : FALSE;
    if ((nowInTank == TRUE || nowMoved == TRUE) &&
        om->pillWasInTank[i] == FALSE && om->pillWasMoved[i] == FALSE) {
      if (overviewClearPillSquare(om, sim->pb->item[i].x,
                                  sim->pb->item[i].y) == TRUE) {
        changed = TRUE;
      }
    }
    /* Under the same rule: one that was already carried or known to have left
     * had its square cleared when that happened. A pill a scenario has taken
     * off the map leaves its square the same way one moved elsewhere does. */
    if (om->pillHadSquare[i] == TRUE && om->pillWasInTank[i] == FALSE &&
        om->pillWasMoved[i] == FALSE &&
        (nowOnMap == FALSE || sim->pb->item[i].x != om->pillLastX[i] ||
         sim->pb->item[i].y != om->pillLastY[i])) {
      if (overviewClearPillSquare(om, om->pillLastX[i], om->pillLastY[i]) ==
          TRUE) {
        changed = TRUE;
      }
    }
    om->pillWasInTank[i] = nowInTank;
    om->pillWasMoved[i] = nowMoved;
    om->pillHadSquare[i] = nowOnMap;
    if (nowOnMap == TRUE) {
      om->pillLastX[i] = sim->pb->item[i].x;
      om->pillLastY[i] = sim->pb->item[i].y;
    }
  }

  /* Ownership stamp. A base changing hands shows on the status panel the
   * moment it happens, whoever took it, so a map still drawing the old colour
   * on a square the player has walked away from is the map contradicting the
   * panel. Every base square outside the live regions is kept current
   * instead. It gives nothing else away: a base square's tile is its
   * alliance and nothing more - the per-square calculator answers from the
   * base before it looks at terrain or mines - so this says only what the
   * panel is already saying. Dead does not enter into it, because a dead base
   * draws in its owner's colour and the tile does not move.
   *
   * A base inside a live region is skipped and left to the pass below, which
   * is about to write the square anyway.
   *
   * The single-square rect is zeroed whole first: only its edges are written
   * below, and the rest of it has to be something defined rather than
   * whatever was on the stack, so a stamp that reads another field one day
   * reads a rect and not rubbish. */
  memset(&square, 0, sizeof(square));
  numBases = basesGetNumBases(&sim->bs);
  for (i = 0; i < (int)numBases; i++) {
    if (basesIsActive(&sim->bs, (BYTE)(i + 1)) == FALSE) {
      continue;
    }
    square.left = square.right = (int)sim->bs->item[i].x;
    square.top = square.bottom = (int)sim->bs->item[i].y;
    if (overviewPointInRects(om->live, om->liveCount, square.left,
                             square.top) == TRUE) {
      continue;
    }
    if (overviewStampRect(om, sim, myPlayerNum, &square, FALSE, NULL) == TRUE) {
      changed = TRUE;
    }
  }

  /* Every block is masked by what the thing it belongs to can actually see
   * from where it stands, not the tank's alone: a pillbox cannot see through
   * the building beside it any more than the player can, and a block that
   * showed the ground behind one would be a hole in the rule wherever a pill,
   * a base or an ally happened to be watching. Each block carries the square it
   * is looked out of, so this needs no idea of which region produced which
   * rect - the tank's block from the tank, and for a tank that has died and is
   * holding its block, from where it died.
   *
   * With nothing to block sight (sightRules 0) no square is masked and none
   * carries the flag. */
  om->sightRules = (BYTE)sightRulesFor(sim, (BYTE)in->lineOfSight);
  hideOn = (om->sightRules != 0 && om->liveCount > 0);
  om->hiddenActive = hideOn;

  /* Build this frame's union before stamping any live region. A blocked line
   * from one observer cannot take away another observer's clear sight. Start
   * fresh each update so a moving or departing observer leaves no stale sight.
   * One bit per map square keeps the scratch buffer to 8 KiB. */
  if (hideOn == TRUE) {
    memset(sightUnion, 0, sizeof(sightUnion));
    for (i = 0; i < om->liveCount; i++) {
      const OverviewRect *r = &om->live[i];
      int x;
      int y;
      int pos = 0;

      /* Every square seen until something says otherwise, so a block
       * sightBuildMaskRules refuses reads as nothing being hidden rather than
       * as whatever the last one left behind. No block reaches here that it can
       * refuse for width: the static assertions at the top of this file pin
       * both halves inside SIGHT_MAX_SIDE. */
      memset(vis, 1, sizeof(vis));
      sightBuildMaskRules(&sim->mp, &sim->pb, om->live[i].originX,
                          om->live[i].originY, SIGHT_SUB_CENTRE,
                          SIGHT_SUB_CENTRE, &om->live[i], vis, om->sightRules);
      for (y = r->top; y <= r->bottom; y++) {
        for (x = r->left; x <= r->right; x++, pos++) {
          int square = y * MAP_ARRAY_SIZE + x;
          if (vis[pos] != 0) {
            sightUnion[square >> 3] |= (BYTE)(1u << (square & 7));
          }
        }
      }
    }
  }

  for (i = 0; i < om->liveCount; i++) {
    visPtr = NULL;
    if (hideOn == TRUE) {
      const OverviewRect *r = &om->live[i];
      int x;
      int y;
      int pos = 0;

      for (y = r->top; y <= r->bottom; y++) {
        for (x = r->left; x <= r->right; x++, pos++) {
          int square = y * MAP_ARRAY_SIZE + x;
          vis[pos] = (BYTE)((sightUnion[square >> 3] >> (square & 7)) & 1u);
        }
      }
      visPtr = vis;
    }
    if (overviewStampRect(om, sim, myPlayerNum, &om->live[i], TRUE, visPtr) ==
        TRUE) {
      changed = TRUE;
    }
  }

  /* Stripping the stale flag comes after the stamp, and skips whatever is
   * still live, so a square that was live and stays live is never written
   * twice for no reason. Only a square that has genuinely dropped out of the
   * live set reports a change here, which is what keeps generation still on a
   * tick where nothing moved. */
  for (i = 0; i < om->prevLiveCount; i++) {
    if (overviewClearLiveRect(om, &om->prevLive[i], om->live, om->liveCount) ==
        TRUE) {
      changed = TRUE;
    }
  }

  /* What produced a region this update, for the replay above to walk next
   * time. Recorded from the same predicates the build just used, so the two
   * cannot come apart. */
  om->tankWasLive = tankLive;
  for (i = 0; i < MAX_PILLS; i++) {
    om->pillWasLive[i] = overviewPillLive(sim, myPlayerNum, in, (BYTE)i,
                                          &alpha);
  }
  for (i = 0; i < MAX_BASES; i++) {
    om->baseWasLive[i] = overviewBaseLive(sim, myPlayerNum, in, (BYTE)i,
                                          &alpha);
  }
  for (i = 0; i < MAX_TANKS; i++) {
    om->allyWasLive[i] = overviewAllyLive(sim, myPlayerNum, in, (BYTE)i,
                                          &alpha);
  }

  if (changed == TRUE) {
    om->generation++;
  }
}
