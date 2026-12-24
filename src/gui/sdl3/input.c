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
*Name:          Input
*Filename:      input.c
*Author:        John Morrison
*Creation Date: 16/12/98
*Last Modified:   1/5/00
*Purpose:
*  Keyboard and mouse routines (SDL3 implementation)
*  Polls SDL_GetKeyboardState() using SDL_Scancode values.
*********************************************************/

#include <SDL3/SDL.h>
#include <math.h>
#ifdef __APPLE__
#include <TargetConditionals.h>
#endif
#include "global.h"
#include "client_sim.h"
#include "client_command.h"  /* VIEW_KIND_* — which view a view key drives */
#include "client_render.h"
#include "../gamefront.h"
#include "../tiles.h"
#include "input.h"
#include "turn_tap.h"
#include "input_touch.h"
#include "input_gamepad.h"
#include "input_source.h"
#include "build_cursor.h"
#include "client_net.h"     /* clientSimNetSendPing — the debug ping */
#include "input_packet.h"   /* PING_KIND_STANDARD */
#include "sdl3imgui.h"
#include "sdl3draw.h"
#include "../ui_mode.h"
#include "../clientmutex.h"
#if defined(WINBOLO_VOICE)
#include "../voice.h"
#endif
#include "../../common/debug_switches.h"

extern bool smoothScrollingEnabled;

/* Smooth-scroll speed: game pixels advanced per key poll.
   Tile = 16 game pixels, and the keys are polled every GAME_TICK_LENGTH
   (10 ms, 100 times a second), so:
     px=4  → 25 tiles/sec
     px=6  → 37.5 tiles/sec  (default)
     px=8  → 50 tiles/sec
   Adjust to taste. inputScrollKeySquaresPerSecond works it out. */
static int smoothScrollSpeedPx = 6;

/* Sub-tile pixel accumulators for smooth scrolling (in zoomed pixels,
   matching gDragOffsetX/Y units). */
static int smoothScrollAccumX = 0;
static int smoothScrollAccumY = 0;

static BYTE scrollKeyCount = 0;

/* Item view auto-repeat: minimum wall-clock gap between advances while a key
 * is held. Each advance jumps a whole pill, base or allied tank, so these are
 * deliberately slow compared with map scrolling. Wall-clock based so they're
 * independent of how often inputGetKeys/inputScroll are polled. The view keys
 * cycle a bit faster than directional stepping. */
#define ITEMVIEW_CYCLE_INTERVAL_MS 165
#define ITEMVIEW_STEP_INTERVAL_MS  250
static Uint32 itemViewCycleMs = 0;
static Uint32 itemViewStepMs  = 0;
/* Previous physical state of each view key, for edge detection. Entering a
 * view requires a fresh key-down edge so a key still held after the player
 * hit Tank View can't immediately re-enter and trap them. */
static bool   pillViewKeyWasDown = FALSE;
static bool   baseViewKeyWasDown = FALSE;
static bool   allyViewKeyWasDown = FALSE;

/* TRUE when pill view was entered via the controller view button: that mode
 * cycles pills on each press and snaps back to tank view on the first driving
 * input (forward or turn).  Not set for keyboard-entered pill view. */
static bool s_controllerPillView = false;

/* Gunsight adjustment state — set by inputGetKeys, consumed by
 * screenBuildInputPacket via inputConsumeGunsightAdj().
 * 0 = no change, 1 = increase, 2 = decrease. */
static uint8_t lastGunsightAdj = 0;

/* Mine key state tracking.
 * SDL_GetKeyboardState can report modifier keys (LSHIFT) as
 * permanently held on some platforms.  We track via SDL events
 * instead, but also use SDL_GetKeyboardState as a fallback
 * for the very first press detection. */
static bool mineKeyEventDown = FALSE;  /* set by SDL_EVENT_KEY_DOWN/UP */
static bool mineKeyPhysicalDown = FALSE; /* tracks physical key state for edge detection */
static bool mineKeyEventsActive = FALSE; /* TRUE once we've seen any event for this key */
static TurnTapState leftTurnTap;
static TurnTapState rightTurnTap;

/*********************************************************
*NAME:          appHasFocus
*PURPOSE:
*  Returns true if keyboard focus is on one of the windows
*  the player drives the game from: the main window or the
*  Map Overview pop-out.  The Send Message pop-out and the
*  info pop-outs are not in that set, so typing in them
*  never steers the tank.
*********************************************************/
static bool appHasFocus(void) {
  return sdl3ImguiGameInputWindowHasFocus();
}

/* Keys the shortcut layer has taken, held swallowed until the player lets go.
   One bit each, indexed by scancode.

   A menu shortcut is the primary modifier and a letter, and that letter is
   usually bound to something in the game as well: Ctrl+M opens Send Message
   and M is the default Base View key, so the message window came up and the
   view jumped to a base behind it. Ctrl+S, Ctrl+Shift+G and Ctrl+1/2/3 collide
   with turn-left, pill view and the quick-build keys the same way.

   The event that ran the shortcut cannot simply be dropped, because the
   bindings are not read from events: keyDown polls SDL's keyboard state, and
   the letter is still physically down there. So the shortcut marks the key
   here and the poll reads it as up until it comes up for real. */
static bool swallowedKeys[SDL_SCANCODE_COUNT];

/* Returns non-zero if the key at the given SDL_Scancode is currently held */
static bool keyDown(int sc) {
  const bool *state = SDL_GetKeyboardState(NULL);
  if (!state || sc <= 0 || sc >= SDL_SCANCODE_COUNT) {
    return false;
  }
  if (swallowedKeys[sc]) {
    /* Cleared by the physical release, not by a timer: the player may hold
       the shortcut chord for as long as they like, and the binding comes back
       the moment the key is up. */
    if (state[sc]) return false;
    swallowedKeys[sc] = FALSE;
  }
  return state[sc];
}

void inputSwallowKeyUntilRelease(int scancode) {
  if (scancode <= 0 || scancode >= SDL_SCANCODE_COUNT) return;
  swallowedKeys[scancode] = TRUE;
}

#define KEY_DOWN(sc) keyDown(sc)

/* True while the full screen map has the scroll keys. It is the only map on
   screen there, so it is what they scroll (overviewViewHandleInput) — leaving
   them wired here as well would drag the hidden classic view off the tank and
   latch the manual-scroll override, so the player drops back to a view sitting
   somewhere they never scrolled it to. The item views are unaffected: they
   take the keys before either map sees them, and stepping between items is
   still what they do there. The gamepad stick is unaffected too: it drives
   the build cursor as well as the classic view's scroll.

   Only under an overview window whose live block is centred on the tank, where
   the classic view can sit anywhere without changing the picture. A window
   placed from that view is the other way about: dragging the hidden
   view off the tank is exactly what the player wants the keys to do, so they
   go back to the classic scroll, latching the manual override until autoscroll
   takes the block back.

   The 3D view has them under either window, in the full screen frame or in
   the classic window's play field: they move its camera (view3dMoveCamera),
   and the window is placed round the tank by the 3D view itself, which would
   put back any move the classic scroll made. All but where its picture is
   kept to the classic view's squares (sdl3DrawIsScene3dWindowed): there the
   classic scroll places the window and the picture with it, and the keys
   are the classic scroll's, as they are for the classic view.

   With the 3D view's straight down key on, the 3D view is the 2D view of
   its place drawn in 3D, and the keys go where they go for that 2D view: to
   the classic scroll in the classic window, and in the full screen layout to
   the full screen map on the terms above. */
static bool overviewOwnsScrollKeys(ClientSim *cs) {
  if (sdl3DrawIsScene3dWindowed()) return false;
  if (sdl3DrawIsScene3dStraightDown()) {
    return !sdl3DrawIsScene3dInClassic() && sdl3DrawIsOverviewInWindow() &&
           !clientSimOverviewWindowFollowsView(cs);
  }
  return sdl3DrawIsScene3d() ||
         (sdl3DrawIsOverviewInWindow() && !clientSimOverviewWindowFollowsView(cs));
}

/*********************************************************
*NAME:          inputPushToTalkPoll
*PURPOSE:
*  Tells the voice runtime whether the push-to-talk key is
*  held, once per poll of the keyboard.  Both key-reading
*  entry points call it — inputGetKeys while the player is
*  driving, inputScroll while a brain is — and both call it
*  on their early returns too, so a key still down when a
*  dialog takes the keyboard or the window loses focus
*  cannot latch the microphone open.
*
*  The lobby calls it as well, from whichever loop is running
*  the lobby: those loops read no keys otherwise, so a key
*  held as the game ended would stay held for the whole
*  lobby.  Each caller answers "am I reading input" for
*  itself — the windows and the dialogs differ — but what
*  held means stays here, said once.
*
*  An unbound key is scancode 0, which keyDown never reports
*  as held, so an unbound push-to-talk simply never
*  transmits.
*
*  The talk button of the tablet overlay counts as the key
*  in push-to-talk mode.  In open mic mode the same button
*  is the mute toggle instead; see muteMicPoll.
*
*ARGUMENTS:
*  setKeys - Structure that holds the key settings
*  active  - FALSE when this poll is not reading input
*********************************************************/
#if defined(WINBOLO_VOICE)
/* Whether the tablet overlay's talk button is held. Only the iOS and Android
 * clients show that button; a desktop or web client in the tablet layout
 * keeps its keys. */
static bool inputTalkButtonHeld(void) {
#if (defined(__APPLE__) && TARGET_OS_IOS) || defined(__ANDROID__)
  return inputTouchIsButtonHeld(TOUCH_BTN_TALK);
#else
  return false;
#endif
}
#endif

void inputPushToTalkPoll(keyItems *setKeys, bool active) {
#if defined(WINBOLO_VOICE)
  bool touchHeld = voiceGetMode() == VOICE_MODE_PTT && inputTalkButtonHeld();
  voiceSetPushToTalkHeld(active &&
                         (KEY_DOWN(setKeys->kiPushToTalk) || touchHeld));
#else
  (void)setKeys;
  (void)active;
#endif
}

/*********************************************************
*NAME:          muteMicPoll
*PURPOSE:
*  Toggles the player's own microphone on the press, once
*  per poll of the keyboard.  Unlike push to talk this is a
*  toggle, so it fires on the rising edge only — wired
*  level-triggered it would flip on every poll the key was
*  held down for.
*
*  Called from the same two key polls as
*  inputPushToTalkPoll, with the same inactive polls, so a
*  key held while a dialog owns the keyboard or the window
*  has no focus does not toggle anything, and is not still
*  down when focus returns.  It stays in-game only: the mute
*  in the lobby is a checkbox there.
*
*  In open mic mode the talk button of the tablet overlay
*  counts as the mute key, since there is nothing to hold
*  down to talk in that mode.
*
*ARGUMENTS:
*  setKeys - Structure that holds the key settings
*  active  - FALSE when this poll is not reading input
*********************************************************/
static void muteMicPoll(keyItems *setKeys, bool active) {
#if defined(WINBOLO_VOICE)
  static bool prevDown = false;
  bool touchDown = voiceGetMode() == VOICE_MODE_OPEN && inputTalkButtonHeld();
  bool down = active && (KEY_DOWN(setKeys->kiMuteMic) || touchDown);
  if (down && !prevDown) {
    voiceSetSelfMuted(!voiceIsSelfMuted());
  }
  prevDown = down;
#else
  (void)setKeys;
  (void)active;
#endif
}

/*********************************************************
*NAME:          inputSetup
*PURPOSE:
*  Sets up input systems.
*  Returns whether the operation was successful or not
*********************************************************/
bool inputSetup(void) {
  scrollKeyCount = 0;
  itemViewCycleMs = 0;
  itemViewStepMs = 0;
  smoothScrollAccumX = 0;
  smoothScrollAccumY = 0;
  buildCursorReset();
  return TRUE;
}

/*********************************************************
*NAME:          itemViewInputStep
*PURPOSE:
*  Handles the three view keys (pillbox, base and allied
*  tank): each enters its own view and, held, cycles through
*  the items of that kind. While in any of them the scroll
*  keys step to the nearest item in the pressed direction.
*  Both auto-repeat while a key is held, with the first
*  action firing immediately and subsequent ones held to
*  ITEMVIEW_STEP_INTERVAL_MS so it doesn't race through the
*  items. A category the server has turned off is inert: its
*  key does nothing. Returns TRUE if in an item view after
*  processing (caller then suppresses map scrolling).
*********************************************************/
static bool itemViewInputStep(ClientSim *cs, keyItems *setKeys) {
  Uint32 now = SDL_GetTicks();
  /* One row per view key: the scancode it is bound to, the view it drives,
   * the visibility category the server can turn off, the call that enters or
   * cycles that view, and where its held state lives. */
  const struct {
    int          scancode;
    uint8_t      kind;
    ViewCategory category;
    void       (*enterView)(ClientSim *, int, int);
    bool        *wasDown;
  } viewKeys[] = {
    { setKeys->kiPillView, VIEW_KIND_PILL, viewCategoryPill,
      clientSimPillView, &pillViewKeyWasDown },
    { setKeys->kiBaseView, VIEW_KIND_BASE, viewCategoryBase,
      clientSimBaseView, &baseViewKeyWasDown },
    { setKeys->kiAllyView, VIEW_KIND_ALLY, viewCategoryAlly,
      clientSimAllyView, &allyViewKeyWasDown },
  };
  bool anyViewKeyDown = FALSE;
  int i;

  /* View keys. While already in that key's own view, holding it auto-cycles
   * through the items on the cadence (a fresh press also steps immediately).
   * When NOT in that view, only a fresh key-down edge enters — a key still
   * held after the player pressed Tank View must not re-enter, otherwise the
   * held key fights the exit and traps them there until the item goes away.
   * A press while in another item view switches kind. Exit is the Tank View
   * key (handled elsewhere). */
  for (i = 0; i < (int)(sizeof(viewKeys) / sizeof(viewKeys[0])); i++) {
    if (clientSimGetViewPolicy(cs, viewKeys[i].category) == viewPolicyOff) {
      *viewKeys[i].wasDown = FALSE;
      continue;
    }
    bool keyIsDown = KEY_DOWN(viewKeys[i].scancode);
    bool keyEdge = keyIsDown && !*viewKeys[i].wasDown;
    *viewKeys[i].wasDown = keyIsDown;
    if (!keyIsDown) {
      continue;
    }
    anyViewKeyDown = TRUE;
    if (clientSimGetViewKind(cs) == viewKeys[i].kind) {
      if (keyEdge || itemViewCycleMs == 0 ||
          (now - itemViewCycleMs) >= ITEMVIEW_CYCLE_INTERVAL_MS) {
        itemViewCycleMs = now;
        viewKeys[i].enterView(cs, 0, 0);
      }
    } else if (keyEdge) {
      itemViewCycleMs = now;
      viewKeys[i].enterView(cs, 0, 0);
    }
  }
  /* One cycle timer for all three: pressing a different key is always an
     edge, so it starts its own cadence. Rearm once no view key is held. */
  if (!anyViewKeyDown) {
    itemViewCycleMs = 0;
  }

  bool inView = clientSimIsInItemView(cs);

  /* Scroll-based item stepping is disabled in build mode: the stick / scroll
   * then drives the build cursor instead, and shouldn't also jump items.
   * (Building is a tank-view activity; this only matters in the edge case of
   * being in an item view with build mode on.) */
  bool buildActive = buildCursorIsActive();

  /* Gamepad right stick steps items too while in an item view (its normal map
     scroll is suppressed here). */
  bool padUp = false, padDown = false, padLeft = false, padRight = false;
  if (inView && !buildActive && inputGamepadIsConnected()) {
    float gdx = 0.0f, gdy = 0.0f;
    if (inputGamepadGetScrollDirection(&gdx, &gdy)) {
      const float th = 0.5f;
      padRight = gdx >  th; padLeft = gdx < -th;
      padDown  = gdy >  th; padUp   = gdy < -th;
    }
  }

  /* Directional item stepping — only in an item view (and not while
   * building), on the slower step cadence. Read from inView, so it follows
   * the view the keys above just left us in. */
  bool stepUp    = inView && !buildActive && (KEY_DOWN(setKeys->kiScrollUp)    || padUp);
  bool stepDown  = inView && !buildActive && (KEY_DOWN(setKeys->kiScrollDown)  || padDown);
  bool stepLeft  = inView && !buildActive && (KEY_DOWN(setKeys->kiScrollLeft)  || padLeft);
  bool stepRight = inView && !buildActive && (KEY_DOWN(setKeys->kiScrollRight) || padRight);
  if (!stepUp && !stepDown && !stepLeft && !stepRight) {
    itemViewStepMs = 0;
  } else if (itemViewStepMs == 0 ||
             (now - itemViewStepMs) >= ITEMVIEW_STEP_INTERVAL_MS) {
    itemViewStepMs = now;
    if (stepUp)    { clientRenderFrame(cs, up); }
    if (stepDown)  { clientRenderFrame(cs, down); }
    if (stepLeft)  { clientRenderFrame(cs, left); }
    if (stepRight) { clientRenderFrame(cs, right); }
  }

  return clientSimIsInItemView(cs);
}

/*********************************************************
*NAME:          smoothScrollAccumulate
*PURPOSE:
*  Pure accumulator: feeds pixel deltas (in zoomed pixels)
*  into the smooth-scroll sub-tile accumulator. Commits
*  whole-tile crossings to the engine via clientRenderFrame
*  and pushes the remainder to sdl3DrawSetDragOffset for
*  sub-tile rendering.
*
*  When called with dx=dy=0 and no key/stick was held,
*  snaps the accumulator to the nearest tile boundary so
*  the view comes to rest cleanly.
*********************************************************/
static void smoothScrollAccumulate(ClientSim *cs, int dx, int dy) {
  int zoom = sdl3DrawGetZoomFactor();
  if (zoom < 1) zoom = 1;
  int tileW = TILE_SIZE_X * zoom;
  int tileH = TILE_SIZE_Y * zoom;

  if (dx == 0 && dy == 0) {
    if (smoothScrollAccumX != 0 || smoothScrollAccumY != 0) {
      if (smoothScrollAccumX >  tileW / 2) clientRenderFrame(cs, right);
      if (smoothScrollAccumX < -tileW / 2) clientRenderFrame(cs, left);
      if (smoothScrollAccumY >  tileH / 2) clientRenderFrame(cs, down);
      if (smoothScrollAccumY < -tileH / 2) clientRenderFrame(cs, up);
      smoothScrollAccumX = 0;
      smoothScrollAccumY = 0;
      sdl3DrawSetDragOffset(0, 0);
    }
    return;
  }

  /* Don't ramp a sub-tile drag into an edge we can't actually cross
   * (manualScrollKeepsTankOnScreen would block the whole-tile commit).
   * Zero the blocked axis so the view rests instead of sliding-and-
   * snapping against the edge. dx/dy here are already in zoomed pixels
   * (smoothScrollTick multiplied by the step), so no extra scaling. */
  if (dx > 0 && !clientRenderCanScroll(cs, right)) { dx = 0; smoothScrollAccumX = 0; }
  if (dx < 0 && !clientRenderCanScroll(cs, left))  { dx = 0; smoothScrollAccumX = 0; }
  if (dy > 0 && !clientRenderCanScroll(cs, down))  { dy = 0; smoothScrollAccumY = 0; }
  if (dy < 0 && !clientRenderCanScroll(cs, up))    { dy = 0; smoothScrollAccumY = 0; }

  smoothScrollAccumX += dx;
  smoothScrollAccumY += dy;

  while (smoothScrollAccumX >= tileW)  { clientRenderFrame(cs, right); smoothScrollAccumX -= tileW; }
  while (smoothScrollAccumX <= -tileW) { clientRenderFrame(cs, left);  smoothScrollAccumX += tileW; }
  while (smoothScrollAccumY >= tileH)  { clientRenderFrame(cs, down);  smoothScrollAccumY -= tileH; }
  while (smoothScrollAccumY <= -tileH) { clientRenderFrame(cs, up);    smoothScrollAccumY += tileH; }

  sdl3DrawSetDragOffset(smoothScrollAccumX, smoothScrollAccumY);
}

/*********************************************************
*NAME:          smoothScrollGetStepPx
*PURPOSE:
*  Returns the per-frame zoomed pixel step for one unit
*  of input (keyboard direction or full-deflection stick).
*********************************************************/
static int smoothScrollGetStepPx(void) {
  int zoom = sdl3DrawGetZoomFactor();
  if (zoom < 1) zoom = 1;
  int stepZoomed = smoothScrollSpeedPx * zoom;
  if (stepZoomed < 1) stepZoomed = 1;
  return stepZoomed;
}

/* The keys are polled once a GAME_TICK_LENGTH, on the keys and the game
   halves of the frontend's tick alike (clientFrontRunTickStep). */
float inputScrollKeySquaresPerSecond(void) {
  const float polls = 1000.0f / (float)GAME_TICK_LENGTH;
  if (!smoothScrollingEnabled) {
    return polls / (float)INPUT_SCROLL_WAIT_TIME;
  }
  /* The step and the square are both in zoomed pixels, so the zoom goes out. */
  return polls * (float)smoothScrollSpeedPx / (float)TILE_SIZE_X;
}

/*********************************************************
*NAME:          smoothScrollTick
*PURPOSE:
*  Sums keyboard and gamepad scroll contributions and feeds
*  a single (dx, dy) into smoothScrollAccumulate per call.
*  Unifying the two prevents the keyboard path's snap-to-tile
*  branch from clearing a sub-tile accumulator that the
*  gamepad path is still building up.
*********************************************************/
static void smoothScrollTick(ClientSim *cs, keyItems *setKeys) {
  int dx = 0, dy = 0;
  int step = smoothScrollGetStepPx();

  /* Keyboard contribution (dx/dy in {-1, 0, +1}).  Only when smooth
     scrolling is enabled — with it off the caller drives the scroll keys
     through the legacy step-scroll path instead, so feeding them here too
     would double-scroll.  The gamepad stick below is analog and always
     uses this smooth path regardless of the preference. */
  if (smoothScrollingEnabled && !overviewOwnsScrollKeys(cs)) {
    if (KEY_DOWN(setKeys->kiScrollLeft))  dx -= 1;
    if (KEY_DOWN(setKeys->kiScrollRight)) dx += 1;
    if (KEY_DOWN(setKeys->kiScrollUp))    dy -= 1;
    if (KEY_DOWN(setKeys->kiScrollDown))  dy += 1;
    dx *= step;
    dy *= step;
  }

  /* Gamepad contribution (right stick, normalised).  When the free
     build cursor is active the right stick steers the cursor instead
     of scrolling — buildCursorTick handles its own camera follow, so
     the scroll path gets no contribution from the stick that frame. */
  if (inputGamepadIsConnected()) {
    float fdx = 0.0f, fdy = 0.0f;
    if (inputGamepadGetScrollDirection(&fdx, &fdy)) {
      /* getScrollDirection returns the raw reach-scaled vector; apply the
         relevant sensitivity here — build-cursor sensitivity while the cursor
         is active, map-scroll sensitivity otherwise — so the two are tuned
         independently. */
      bool buildActive = buildCursorIsActive();
      float sens = buildActive ? g_gamepadBuildCursorSensitivity
                               : g_gamepadScrollSensitivity;
      int gx = (int)(fdx * (float)step * sens);
      int gy = (int)(fdy * (float)step * sens);
      /* Min 1px nudge so deadzone-grazing input still moves. */
      if (gx == 0 && fdx >  0.0f) gx =  1;
      if (gx == 0 && fdx <  0.0f) gx = -1;
      if (gy == 0 && fdy >  0.0f) gy =  1;
      if (gy == 0 && fdy <  0.0f) gy = -1;
      if (buildActive) {
        /* Build cursor is a reticle, always analog. */
        buildCursorTick(cs, gx, gy);
      } else if (smoothScrollingEnabled) {
        /* Smooth map scroll. */
        dx += gx;
        dy += gy;
      } else {
        /* Smooth Scrolling off: the right stick steps whole tiles like the
           legacy keyboard scroll (rate-limited), respecting the preference
           rather than always gliding. */
        static BYTE padScrollCount = 0;
        padScrollCount++;
        if (padScrollCount >= INPUT_SCROLL_WAIT_TIME) {
          padScrollCount = 0;
          const float th = 0.4f;
          bool scrolled = FALSE;
          if (fdx >  th) { clientRenderFrame(cs, right); scrolled = TRUE; }
          if (fdx < -th) { clientRenderFrame(cs, left);  scrolled = TRUE; }
          if (fdy >  th) { clientRenderFrame(cs, down);  scrolled = TRUE; }
          if (fdy < -th) { clientRenderFrame(cs, up);    scrolled = TRUE; }
          if (scrolled) clientSimSetAutoScrollOverride(cs, TRUE);
        }
      }
    }
  }

  /* Latch the manual-scroll override on any user scroll input.
     scrollAutoScroll honours the flag and skips its recenter pull
     until the tank's screen position reaches NO_SCROLL_EDGE, at which
     point it clears the flag and resumes tracking. */
  if (dx != 0 || dy != 0) {
    clientSimSetAutoScrollOverride(cs, TRUE);
  }

  smoothScrollAccumulate(cs, dx, dy);
}

/*********************************************************
*NAME:          inputCleanup
*PURPOSE:
*  Destroys and cleans up input systems.
*********************************************************/
void inputCleanup(void) {
}

/*********************************************************
*NAME:          inputActivate
*PURPOSE:
*  Application has just got focus. Re-acquire input.
*  No-op for SDL3.
*********************************************************/
void inputActivate(void) {
}

/*********************************************************
*NAME:          inputResetHeldKeys
*PURPOSE:
*  Drops all held-key and latched edge state. Called on a
*  window focus transition so a key released while the
*  game window was unfocused (no KEY_UP delivered) can't
*  stay "held" in the polled keyboard state and drive the
*  tank when focus returns.
*********************************************************/
void inputResetHeldKeys(void) {
  /* SDL only clears its global key array when focus leaves the app entirely
     (focus -> NULL); a move to one of our own pop-out windows leaves it
     untouched. Force it up here so a stale held key reads as released until
     it is physically pressed again. */
  SDL_ResetKeyboard();

  /* Latched edge / auto-repeat state owned by this module — SDL_ResetKeyboard
     doesn't touch these. */
  mineKeyEventDown = FALSE;
  mineKeyPhysicalDown = FALSE;
  mineKeyEventsActive = FALSE;
  turnTapReset(&leftTurnTap);
  turnTapReset(&rightTurnTap);
  /* SDL_ResetKeyboard above has already put every key up, so nothing is left
     to swallow — and a key still marked here would otherwise stay dead until
     it was pressed and released again. */
  SDL_memset(swallowedKeys, 0, sizeof(swallowedKeys));
  pillViewKeyWasDown = FALSE;
  baseViewKeyWasDown = FALSE;
  allyViewKeyWasDown = FALSE;
  s_controllerPillView = false;
  scrollKeyCount = 0;
  itemViewCycleMs = 0;
  itemViewStepMs = 0;
  smoothScrollAccumX = 0;
  smoothScrollAccumY = 0;
  lastGunsightAdj = 0;
}

/* End build-cursor mode.  When `execute` and the "exit executes the build"
   option are both set, dispatch the build at the cursor tile first (keeping
   the current build selection); then exit.  Cancel passes execute=false. */
static void buildCursorEnd(ClientSim *cs, bool execute, bool momentary) {
  /* "Only on momentary": when that sub-option is set, a normal tap-off exit
     does NOT build — only leaving a press-and-hold (momentary) session does. */
  if (execute && g_buildExitExecutes && buildCursorIsActive() &&
      (!g_buildExitExecutesMomentaryOnly || momentary)) {
    BYTE bx = 0, by = 0;
    if (buildCursorGetTile(&bx, &by)) {
      clientMutexWaitFor();
      clientSimManMoveToMap(cs, bx, by, clientSimGetCurrentBuildSelect(cs));
      clientMutexRelease();
    }
  }
  buildCursorExit();
}

#if defined(WINBOLO_DEBUG_SWITCHES)
/* A check for machines with nobody at them. WINBOLO_DEBUG_KEYS is a list of
 * "from-to:letters" items separated by commas, the times in seconds since
 * the game took its first key sample: A accelerate, D decelerate, L left,
 * R right, F fire, M lay a mine, G gunsight further, g gunsight nearer. "0-4:A,4-5.5:AL,6-20:F" drives for four
 * seconds, turns left while driving, then fires. While it is set the keyboard
 * does not move the tank. */
static Uint64 s_debugKeysStart = 0;

static const char *debugKeysText(void) {
  static const char *text = NULL;
  static bool read = false;
  if (!read) {
    read = true;
    text = debugSwitchGet("WINBOLO_DEBUG_KEYS");
    if (text != NULL && text[0] == '\0') text = NULL;
  }
  return text;
}

/* WINBOLO_DEBUG_DO's text (see debugKeysActions), read once. */
static const char *debugDoText(void) {
  static const char *text = NULL;
  static bool read = false;
  if (!read) {
    read = true;
    text = debugSwitchGet("WINBOLO_DEBUG_DO");
  }
  return text;
}

static bool debugKeysOn(void) {
  return debugKeysText() != NULL || debugDoText() != NULL;
}

/* The scripted keys and actions drive the tank only in a single player
   game: in a network game they do nothing and the keyboard drives it. */
static bool debugKeysAllowed(const ClientSim *cs) {
  return cs != NULL && clientSimIsSinglePlayer(cs);
}

/* The player's game, for the fire and mine keys, which are not handed it
   (gamefront.c). */
extern ClientSim *humanSim;

static double debugKeysSeconds(void) {
  if (s_debugKeysStart == 0) s_debugKeysStart = SDL_GetTicks();
  return (double)(SDL_GetTicks() - s_debugKeysStart) / 1000.0;
}

static bool debugKeysHeld(char letter) {
  const char *p = debugKeysText();
  double now;
  if (p == NULL) return false;
  now = debugKeysSeconds();
  while (*p != '\0') {
    double from = 0.0, to = 0.0;
    const char *colon = SDL_strchr(p, ':');
    const char *end = SDL_strchr(p, ',');
    if (colon == NULL) break;
    if (end == NULL) end = p + SDL_strlen(p);
    if (SDL_sscanf(p, "%lf-%lf", &from, &to) == 2 && now >= from && now < to) {
      const char *c;
      for (c = colon + 1; c < end; c++) {
        if (*c == letter) return true;
      }
    }
    p = (*end == ',') ? end + 1 : end;
  }
  return false;
}

/* WINBOLO_DEBUG_DO is a list of "time:what" items separated by semicolons, each
 * done once when the game is that many seconds old: "road@x,y", "wall@x,y",
 * "mine@x,y", "pill@x,y" and "trees@x,y" send the builder to that map square;
 * "pillview", "baseview" and "allyview" enter that item view and "tankview"
 * leaves it; "ping@x,y" sends a standard smart ping at that square. Once a
 * second it also prints where the tank is, which is how the squares for a
 * script are found. */
static void debugKeysActions(ClientSim *cs) {
  const char *text = debugDoText();
  static double lastDone = -1.0, lastPrint = -10.0;
  double now = debugKeysSeconds();
  const char *p;
  if (now - lastPrint >= 1.0) {
    BYTE tx = 0, ty = 0;
    lastPrint = now;
    if (clientSimGetMyTankMapPos(cs, &tx, &ty)) {
      fprintf(stderr, "debug keys: %.1f s tank at %d,%d heading %d%s\n", now,
              (int)tx, (int)ty, (int)clientSimGetTank256Dir(cs),
              clientSimTankIsDead(cs) ? " dead" : "");
    }
  }
  for (p = text; p != NULL && *p != '\0';) {
    double at = 0.0;
    char what[32];
    int mx = 0, my = 0;
    const char *end = SDL_strchr(p, ';');
    if (end == NULL) end = p + SDL_strlen(p);
    what[0] = '\0';
    if (SDL_sscanf(p, "%lf:%31[a-z]@%d,%d", &at, what, &mx, &my) >= 2 &&
        at > lastDone && at <= now) {
      buildSelect bs = BsTrees;
      bool build = true;
      if (SDL_strcmp(what, "road") == 0) bs = BsRoad;
      else if (SDL_strcmp(what, "wall") == 0) bs = BsBuilding;
      else if (SDL_strcmp(what, "mine") == 0) bs = BsMine;
      else if (SDL_strcmp(what, "pill") == 0) bs = BsPillbox;
      else if (SDL_strcmp(what, "trees") == 0) bs = BsTrees;
      else build = false;
      fprintf(stderr, "debug keys: %.1f s doing %s\n", now, what);
      if (build) {
        clientMutexWaitFor();
        clientSimManMoveToMap(cs, (BYTE)mx, (BYTE)my, bs);
        clientMutexRelease();
      } else if (SDL_strcmp(what, "pillview") == 0 ||
                 SDL_strcmp(what, "baseview") == 0 ||
                 SDL_strcmp(what, "allyview") == 0) {
        /* As the view keys do: nothing where the game's policy for that
           view is Off. */
        ViewCategory category = what[0] == 'p' ? viewCategoryPill
                              : what[0] == 'b' ? viewCategoryBase
                                               : viewCategoryAlly;
        if (clientSimGetViewPolicy(cs, category) == viewPolicyOff) {
          fprintf(stderr, "debug keys: %s is off in this game\n", what);
        } else if (what[0] == 'p') {
          clientSimPillView(cs, 0, 0);
        } else if (what[0] == 'b') {
          clientSimBaseView(cs, 0, 0);
        } else {
          clientSimAllyView(cs, 0, 0);
        }
      } else if (SDL_strcmp(what, "tankview") == 0) {
        clientSimTankView(cs);
      } else if (SDL_strcmp(what, "ping") == 0 && mx >= 0 && mx < 256 &&
                 my >= 0 && my < 256) {
        /* A standard smart ping on the middle of that square, sent as the
           pie menu sends one. */
        clientSimNetSendPing(cs, PING_KIND_STANDARD,
                             (uint16_t)(mx * 256 + 128),
                             (uint16_t)(my * 256 + 128));
      }
    }
    p = (*end == ';') ? end + 1 : end;
  }
  lastDone = now;
}
#endif /* WINBOLO_DEBUG_SWITCHES */

/*********************************************************
*NAME:          inputGetKeys
*PURPOSE:
*  Gets the current Buttons that are being pressed.
*  Returns tank buttons being pressed.
*
*ARGUMENTS:
*  setKeys - Structure that holds the key settings
*  isMenu  - True if we are in a menu
*********************************************************/
tankButton inputGetKeys(ClientSim *cs, keyItems *setKeys, bool isMenu) {
  static BYTE gunsightKeyCount = 0;
  tankButton tb;
  buildSelect curSelect;

  /* A check for machines with nobody at them: WINBOLO_DEBUG_DRIVE=1 holds
     the accelerator down, so the pictures WINBOLO_DEBUG_SHOTS writes show a
     tank that is moving. WINBOLO_DEBUG_KEYS holds keys down by the clock
     instead (see debugKeysHeld). Neither acts in a network game. */
#if defined(WINBOLO_DEBUG_SWITCHES)
  {
    static int debugDrive = -1;
    if (debugDrive < 0) {
      const char *drive = debugSwitchGet("WINBOLO_DEBUG_DRIVE");
      debugDrive = (drive != NULL && SDL_strcmp(drive, "1") == 0) ? 1 : 0;
    }
    if (debugDrive == 1 && isMenu != TRUE && debugKeysAllowed(cs)) {
      return TACCEL;
    }
    if (isMenu != TRUE && debugKeysOn() && debugKeysAllowed(cs)) {
      bool fwd = debugKeysHeld('A'), back = debugKeysHeld('D');
      bool left = debugKeysHeld('L'), right = debugKeysHeld('R');
      debugKeysActions(cs);
      /* G lengthens the gunsight's range and g shortens it, a step at the
         rate the keys give. */
      {
        static BYTE debugSightCount = 0;
        if (++debugSightCount >= INPUT_GUNSIGHT_WAIT_TIME) {
          if (debugKeysHeld('G')) {
            lastGunsightAdj = 1;
            debugSightCount = 0;
          } else if (debugKeysHeld('g')) {
            lastGunsightAdj = 2;
            debugSightCount = 0;
          } else {
            debugSightCount = INPUT_GUNSIGHT_WAIT_TIME;
          }
        }
      }
      if (fwd && left) return TLEFTACCEL;
      if (fwd && right) return TRIGHTACCEL;
      if (back && left) return TLEFTDECEL;
      if (back && right) return TRIGHTDECEL;
      if (fwd) return TACCEL;
      if (back) return TDECEL;
      if (left) return TLEFT;
      if (right) return TRIGHT;
      return TNONE;
    }
  }
#endif

  if (isMenu == TRUE || sdl3ImguiWantsKeyboard() || !appHasFocus()) {
    turnTapReset(&leftTurnTap);
    turnTapReset(&rightTurnTap);
    inputPushToTalkPoll(setKeys, FALSE);
    muteMicPoll(setKeys, FALSE);
    return TNONE;
  }
  inputPushToTalkPoll(setKeys, TRUE);
  muteMicPoll(setKeys, TRUE);

  tb = TNONE;

  /* Keyboard turns come through the tap queues, so a press and release that
     both arrived since the last sample still turn once. Gamepad turning
     below is the analog stick read live each sample, with no press and
     release pair to queue, so a stick flick shorter than a frame is not
     preserved this way; the sim's visible first tick still applies to it. */
  bool turnLeft, turnRight;
  turnTapReadPair(&leftTurnTap, KEY_DOWN(setKeys->kiLeft),
                  &rightTurnTap, KEY_DOWN(setKeys->kiRight),
                  &turnLeft, &turnRight);
  if (KEY_DOWN(setKeys->kiForward) && turnRight) {
    tb = TRIGHTACCEL;
  } else if (KEY_DOWN(setKeys->kiForward) && turnLeft) {
    tb = TLEFTACCEL;
  } else if (KEY_DOWN(setKeys->kiBackward) && turnLeft) {
    tb = TLEFTDECEL;
  } else if (KEY_DOWN(setKeys->kiBackward) && turnRight) {
    tb = TRIGHTDECEL;
  } else if (KEY_DOWN(setKeys->kiForward)) {
    tb = TACCEL;
  } else if (KEY_DOWN(setKeys->kiBackward)) {
    tb = TDECEL;
  } else if (turnLeft) {
    tb = TLEFT;
  } else if (turnRight) {
    tb = TRIGHT;
  }

  /* Movement priority: keyboard -> gamepad -> touch.
     Gamepad outranks touch on devices that have both
     (e.g. Steam Deck in dock with touchscreen monitor + pad). */
  if (tb == TNONE && inputGamepadIsConnected()) {
    tb = inputGamepadGetMovement(clientSimGetTank256Dir(cs));
  }
  /* Touch: the touch layout, or the touch controls on the classic screen. */
  if (tb == TNONE && inputTouchControlsShown()) {
    inputTouchSetTankAngle(clientSimGetTank256Dir(cs));
    tb = inputTouchGetMovement();
  }

  /* Lock direction (controller, while held): drop the turn component so the
     tank keeps its heading and the stick only drives forward/back along it. */
  if (inputGamepadIsLockHeadingHeld()) {
    switch (tb) {
      case TLEFT:      case TRIGHT:      tb = TNONE;   break;
      case TLEFTACCEL: case TRIGHTACCEL: tb = TACCEL;  break;
      case TLEFTDECEL: case TRIGHTDECEL: tb = TDECEL;  break;
      default: break;
    }
  }

  /* Controller pill-view peek: the first forward/turn driving input snaps
   * back to tank view. Cleared if pill view was left by any other means. */
  if (s_controllerPillView) {
    if (!clientSimIsInPillView(cs)) {
      s_controllerPillView = false;
    } else if (tb == TACCEL || tb == TLEFT || tb == TRIGHT ||
               tb == TLEFTACCEL || tb == TRIGHTACCEL ||
               tb == TLEFTDECEL || tb == TRIGHTDECEL) {
      clientSimTankView(cs);
      s_controllerPillView = false;
    }
  }

  /* Gamepad-only actions: build-type cycle, builder confirm, view toggle. */
  if (inputGamepadIsConnected()) {
    int delta = inputGamepadGetBuildSelectChange();
    if (delta != 0) {
      clientSimCycleBuildSelect(cs, delta);
    }

    /* Build-cursor toggle gesture:
         - quick tap     -> toggle cursor mode (sticky);
         - hold >200ms   -> momentary (opt): cursor on while held, off on
                            release — "quick build, then back to autoscroll";
         - double-tap    -> (opt) build a road directly under the tank, leaving
                            the build selection and cursor position unchanged.
       Turning cursor mode OFF dispatches the build first when the "exiting
       executes the build" option is on; the Cancel binding exits without it. */
    {
      const Uint32 BC_HOLD_MS = 200;
      const Uint32 BC_DTAP_MS = 300;
      static Uint32 s_bcDownTime        = 0;
      static bool   s_bcPressed         = false;
      static bool   s_bcHeldMode        = false;
      static bool   s_bcWasOffAtPress   = false;
      static bool   s_bcModeBeforePress = false;
      static bool   s_bcDoubleTap       = false;
      static Uint32 s_bcLastReleaseTime = 0;
      static bool   s_bcTapPending      = false;

      Uint32 nowMs  = SDL_GetTicks();
      bool   bcHeld = inputGamepadIsBuildCursorToggleHeld();

      /* Cancel binding: leave build mode without building, whatever the
         exit-executes option says.  Reset the gesture state too. */
      if (inputGamepadIsBuildCancelEdge()) {
        if (buildCursorIsActive()) buildCursorExit();
        s_bcPressed = false; s_bcDoubleTap = false;
        s_bcTapPending = false; s_bcHeldMode = false;
      }

      if (inputGamepadIsBuildCursorToggleEdge()) {
        if (g_buildDoubleTapRoad && s_bcTapPending &&
            (nowMs - s_bcLastReleaseTime) <= BC_DTAP_MS) {
          /* Second tap of a double-tap: build a road under the tank.  Pass
             BsRoad explicitly so the player's current build selection is left
             alone, and don't touch the cursor position.  Undo the first tap's
             toggle so build mode ends up where it started (plain exit — not a
             build-on-exit). */
          BYTE tx = 0, ty = 0;
          if (clientSimGetMyTankMapPos(cs, &tx, &ty)) {
            clientMutexWaitFor();
            clientSimManMoveToMap(cs, tx, ty, BsRoad);
            clientMutexRelease();
          }
          if (buildCursorIsActive() != s_bcModeBeforePress) {
            buildCursorToggle(cs);
          }
          s_bcTapPending = false;
          s_bcDoubleTap  = true;
          s_bcPressed    = true;
          s_bcDownTime   = nowMs;
          s_bcHeldMode   = false;
        } else {
          /* Fresh press — toggle immediately (operate as usual). */
          s_bcModeBeforePress = buildCursorIsActive();
          s_bcWasOffAtPress   = !buildCursorIsActive();
          if (buildCursorIsActive()) {
            buildCursorEnd(cs, /*execute=*/true, /*momentary=*/false); /* tap-off: build-on-exit */
          } else {
            buildCursorToggle(cs);                  /* turn on */
          }
          s_bcPressed    = true;
          s_bcDownTime   = nowMs;
          s_bcHeldMode   = false;
          s_bcDoubleTap  = false;
          s_bcTapPending = false;
        }
      }

      /* Arm momentary mode once held past the threshold (only when enabled and
         this press turned the cursor ON). */
      if (g_buildHoldMomentary && s_bcPressed && !s_bcDoubleTap &&
          s_bcWasOffAtPress && !s_bcHeldMode &&
          (nowMs - s_bcDownTime) > BC_HOLD_MS) {
        s_bcHeldMode = true;
      }

      /* Release edge (held went false). */
      if (s_bcPressed && !bcHeld) {
        s_bcPressed = false;
        if (s_bcDoubleTap) {
          s_bcDoubleTap  = false;
          s_bcTapPending = false;
        } else if (s_bcHeldMode) {
          /* Momentary release: end build mode (build-on-exit if enabled). */
          buildCursorEnd(cs, /*execute=*/true, /*momentary=*/true);
          s_bcTapPending = false;
        } else {
          /* Quick tap: keep it sticky; remember for a possible double-tap. */
          s_bcLastReleaseTime = nowMs;
          s_bcTapPending      = true;
        }
      }
    }

    if (inputGamepadIsViewPlayersEdge()) {
      sdl3ImguiTogglePlayersPanel();
    }

    if (inputGamepadIsTankViewEdge()) {
      clientSimTankView(cs);
    }

    if (inputGamepadIsBuilderConfirmEdge()) {
      BYTE bx, by;
      if (buildCursorGetTargetTile(&bx, &by)) {
        /* Dispatch to the build cursor's stored target tile.  This works
           whether cursor mode is ON or OFF: once a target has been set (by
           the stick or the mouse) it persists, so the player can target a
           tile, turn cursor mode off, drive out of range, and still Build Now
           there. The target stays put for repeated builds at the same spot. */
        clientMutexWaitFor();
        clientSimManMoveToMap(cs, bx, by, clientSimGetCurrentBuildSelect(cs));
        clientMutexRelease();
      } else {
        /* No target set yet — fall back to the gunsight tile. */
        BYTE gsX = 0, gsY = 0;
        clientSimGetGunsightTile(cs, &gsX, &gsY);
        clientMutexWaitFor();
        clientSimManMoveToMap(cs, gsX, gsY, clientSimGetCurrentBuildSelect(cs));
        clientMutexRelease();
      }
      /* Auto-close build cursor mode after the build, if the option is set.
         Plain exit (the build already went out above — no build-on-exit). */
      if (g_buildAutoCloseOnExecute && buildCursorIsActive()) {
        buildCursorExit();
      }
    }

    if (inputGamepadIsViewToggleEdge() &&
        clientSimGetViewPolicy(cs, viewCategoryPill) != viewPolicyOff) {
      /* Enter pill view, or advance to the next pill if already in it. Unlike
       * the old toggle, repeated presses cycle pills rather than returning to
       * tank view — driving (forward/turn) does that, handled above. The
       * button is inert while the server has pill view off, matching the
       * pill view key. */
      clientSimPillView(cs, 0, 0);
      s_controllerPillView = true;
    }
  }

  /* Mine laying is now handled via InputPacket — see inputIsMineKeyPressed() */

  {
    buildSelect newSelect = BsTrees; /* init to suppress warning */
    bool wantSwitch = false;
    if (KEY_DOWN(setKeys->kiQuickTree))         { newSelect = BsTrees;    wantSwitch = true; }
    else if (KEY_DOWN(setKeys->kiQuickRoad))    { newSelect = BsRoad;     wantSwitch = true; }
    else if (KEY_DOWN(setKeys->kiQuickWall))    { newSelect = BsBuilding; wantSwitch = true; }
    else if (KEY_DOWN(setKeys->kiQuickPillbox)) { newSelect = BsPillbox;  wantSwitch = true; }
    else if (KEY_DOWN(setKeys->kiQuickMine))    { newSelect = BsMine;     wantSwitch = true; }
    if (wantSwitch) {
      curSelect = clientSimGetCurrentBuildSelect(cs);
      if (curSelect != newSelect) {
        clientSimSetCurrentBuildSelect(cs, newSelect);
      }
    }
  }

  /* An item view consumes the scroll keys (and the view keys) to step between
   * items; map scrolling is suppressed while one is active. */
  if (itemViewInputStep(cs, setKeys)) {
    smoothScrollAccumX = 0;
    smoothScrollAccumY = 0;
    sdl3DrawSetDragOffset(0, 0);
  } else {
    /* smoothScrollTick always runs so the gamepad right stick scrolls
       the map (and steers the build cursor) regardless of the keyboard
       smooth-scroll preference — the stick is analog and inherently
       smooth.  Its keyboard contribution is internally gated on
       smoothScrollingEnabled; when that is off, the scroll keys fall
       through to the legacy step-scroll below. */
    smoothScrollTick(cs, setKeys);
    if (!smoothScrollingEnabled && !overviewOwnsScrollKeys(cs)) {
      scrollKeyCount++;
      if (scrollKeyCount >= INPUT_SCROLL_WAIT_TIME) {
        scrollKeyCount = 0;
        bool scrolled = FALSE;
        if (KEY_DOWN(setKeys->kiScrollUp))    { clientRenderFrame(cs, up);    scrolled = TRUE; }
        if (KEY_DOWN(setKeys->kiScrollDown))  { clientRenderFrame(cs, down);  scrolled = TRUE; }
        if (KEY_DOWN(setKeys->kiScrollLeft))  { clientRenderFrame(cs, left);  scrolled = TRUE; }
        if (KEY_DOWN(setKeys->kiScrollRight)) { clientRenderFrame(cs, right); scrolled = TRUE; }
        if (scrolled) clientSimSetAutoScrollOverride(cs, TRUE);
      }
    }
  }

  gunsightKeyCount++;
  if (gunsightKeyCount >= INPUT_GUNSIGHT_WAIT_TIME) {
    /* Consume the gamepad edge once; merge with keyboard so a sub-rate
       gamepad press isn't dropped by the WAIT_TIME branch. */
    int padDelta = inputGamepadGetGunsightChange();
    if (KEY_DOWN(setKeys->kiGunIncrease) || padDelta > 0) {
      lastGunsightAdj = 1;  /* increase — flows through InputPacket */
      gunsightKeyCount = 0;
    } else if (KEY_DOWN(setKeys->kiGunDecrease) || padDelta < 0) {
      lastGunsightAdj = 2;  /* decrease — flows through InputPacket */
      gunsightKeyCount = 0;
    } else if (gunsightKeyCount > (INPUT_GUNSIGHT_WAIT_TIME + 1)) {
      gunsightKeyCount = INPUT_GUNSIGHT_WAIT_TIME;
    }
  }

  return tb;
}

/*********************************************************
*NAME:          inputScroll
*PURPOSE:
*  Checks and does scrolling of the window
*
*ARGUMENTS:
*  setKeys - Structure that holds the key settings
*  isMenu  - True if we are in a menu
*********************************************************/
void inputScroll(ClientSim *cs, keyItems *setKeys, bool isMenu) {
  if (isMenu == TRUE || sdl3ImguiWantsKeyboard() || !appHasFocus()) {
    inputPushToTalkPoll(setKeys, FALSE);
    muteMicPoll(setKeys, FALSE);
    return;
  }
  /* This is the key-reading path while a brain drives the tank; without it
     push to talk would stop working the moment the player handed over. */
  inputPushToTalkPoll(setKeys, TRUE);
  muteMicPoll(setKeys, TRUE);

  /* An item view consumes the scroll keys (and the view keys) to step between
   * items; map scrolling is suppressed while one is active. */
  if (itemViewInputStep(cs, setKeys)) {
    smoothScrollAccumX = 0;
    smoothScrollAccumY = 0;
    sdl3DrawSetDragOffset(0, 0);
    return;
  }

  /* smoothScrollTick always runs so the gamepad right stick scrolls (and
     steers the build cursor) regardless of the keyboard smooth-scroll
     preference.  Its keyboard contribution is internally gated on
     smoothScrollingEnabled; when off, the scroll keys fall through to the
     legacy step-scroll below. */
  smoothScrollTick(cs, setKeys);
  if (smoothScrollingEnabled || overviewOwnsScrollKeys(cs)) {
    return;
  }

  scrollKeyCount++;
  if (scrollKeyCount >= INPUT_SCROLL_WAIT_TIME) {
    scrollKeyCount = 0;
    bool scrolled = FALSE;
    if (KEY_DOWN(setKeys->kiScrollUp))    { clientRenderFrame(cs, up);    scrolled = TRUE; }
    if (KEY_DOWN(setKeys->kiScrollDown))  { clientRenderFrame(cs, down);  scrolled = TRUE; }
    if (KEY_DOWN(setKeys->kiScrollLeft))  { clientRenderFrame(cs, left);  scrolled = TRUE; }
    if (KEY_DOWN(setKeys->kiScrollRight)) { clientRenderFrame(cs, right); scrolled = TRUE; }
    if (scrolled) clientSimSetAutoScrollOverride(cs, TRUE);
  }
}

/*********************************************************
*NAME:          inputIsFireKeyPressed
*PURPOSE:
*  Returns whether the fire key is pressed
*
*ARGUMENTS:
*  setKeys - Structure that holds the key settings
*  isMenu  - TRUE if we are in a menu
*********************************************************/
bool inputIsFireKeyPressed(keyItems *setKeys, bool isMenu) {
#if defined(WINBOLO_DEBUG_SWITCHES)
  if (isMenu != TRUE && debugKeysAllowed(humanSim) && debugKeysHeld('F')) {
    return TRUE;
  }
#endif
  if (isMenu == TRUE || sdl3ImguiWantsKeyboard() || !appHasFocus()) {
    return inputTouchControlsShown() ? inputTouchIsFirePressed() : FALSE;
  }
  return KEY_DOWN(setKeys->kiShoot)
      || (inputTouchControlsShown() && inputTouchIsFirePressed())
      || (inputGamepadIsConnected() && inputGamepadIsFireHeld());
}

/*********************************************************
*NAME:          inputIsMineKeyPressed
*PURPOSE:
*  Returns TRUE while the lay-mine key is held down.
*  tankLayMine() on the server is self-limiting via
*  mapIsMine() so continuous TRUE is safe and lets the
*  player hold the key to lay mines while driving.
*
*ARGUMENTS:
*  setKeys - Structure that holds the key settings
*  isMenu  - TRUE if we are in a menu
*********************************************************/
bool inputIsMineKeyPressed(keyItems *setKeys, bool isMenu) {
#if defined(WINBOLO_DEBUG_SWITCHES)
  if (isMenu != TRUE && debugKeysAllowed(humanSim) && debugKeysHeld('M')) {
    return TRUE;
  }
#endif
  if (isMenu == TRUE || sdl3ImguiWantsKeyboard() || !appHasFocus()) {
    return inputTouchControlsShown() ? inputTouchIsMinePressed() : FALSE;
  }

  bool touchMine   = inputTouchControlsShown() ? inputTouchIsMinePressed() : false;
  bool gamepadMine = inputGamepadIsConnected() ? inputGamepadIsMineHeld() : false;
  return KEY_DOWN(setKeys->kiLayMine) || touchMine || gamepadMine;
}

/*********************************************************
*NAME:          inputButtonInput
*PURPOSE:
*  For future use when an SDL event loop replaces the
*  Win32 message loop. No-op since we poll
*  SDL_GetKeyboardState() directly.
*
*ARGUMENTS:
*  setKeys  - Structure that holds the key bindings
*  scancode - SDL_Scancode of the key
*  newState - true if pressed, false if released
*  repeat   - true for an OS auto-repeat of a held key
*  allowTurn - true while a running game can accept turn taps
*********************************************************/
void inputButtonInput(keyItems *setKeys, SDL_Scancode scancode, bool newState,
                      bool repeat, bool allowTurn) {
  /* An auto-repeat is not a new press. The suspended path of inputGetKeys
     clears the tap state every sample, so without this a turn key held
     across a menu would queue a fresh tap from its next repeat and the poll
     would insert a release into a continuous hold. */
  bool acceptTurn = allowTurn && !repeat && scancode > 0 &&
                    scancode < SDL_SCANCODE_COUNT && !swallowedKeys[scancode] &&
                    appHasFocus() && !sdl3ImguiWantsKeyboard();
  if ((int)scancode == setKeys->kiLeft) {
    turnTapEvent(&leftTurnTap, newState, acceptTurn);
  }
  if ((int)scancode == setKeys->kiRight) {
    turnTapEvent(&rightTurnTap, newState, acceptTurn);
  }
  if ((int)scancode == setKeys->kiLayMine) {
    /* Edge detection: only set mineKeyEventDown on a fresh press,
     * not on auto-repeat KEY_DOWN events */
    if (newState && !mineKeyPhysicalDown) {
      mineKeyEventDown = TRUE;
    }
    mineKeyPhysicalDown = newState;
    mineKeyEventsActive = TRUE;
  }
}

uint8_t inputConsumeGunsightAdj(void) {
  /* The on-screen gunsight buttons are a second source for the same pending
     adjustment the wheel and the gunsight keys feed through
     inputBumpGunsight, so fold them in here rather than having each caller
     read them separately. inputTouchGetGunsightChange is consuming, so only
     take it when nothing is already pending — otherwise a wheel bump and a
     button tap in the same tick would drop one of the two. */
  if (lastGunsightAdj == 0 && inputTouchControlsShown()) {
    int gs = inputTouchGetGunsightChange();
    if (gs > 0) {
      lastGunsightAdj = 1;
    } else if (gs < 0) {
      lastGunsightAdj = 2;
    }
  }
  uint8_t val = lastGunsightAdj;
  lastGunsightAdj = 0;
  return val;
}

bool inputAutoSlowdownAssist(void) {
  return inputSourceAutoSlowdown(FALSE);
}

void inputBumpGunsight(int direction) {
  if (direction > 0) {
    lastGunsightAdj = 1;
  } else if (direction < 0) {
    lastGunsightAdj = 2;
  }
}
