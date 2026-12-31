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
 *Name:          Client Snapshot
 *Filename:      client_snapshot.c
 *Purpose:
 *  Client-network glue: applies a server snapshot to the
 *  ClientSim each tick (state diff + reliable event switch)
 *  and packages local input into the InputPacket sent back
 *  upstream. Runs for both human and bot clients; the event
 *  switch fires Steam stats, achievements, and newswire
 *  messages (newswire path debounced via
 *  basesEnqueueCaptureMessage).
 *
 *  Contents:
 *    clientBuildInputPacket  - pack keys/build into an InputPacket
 *                              (public — declared in client_net.h)
 *    clientApplySnapshot     - apply a server snapshot to the ClientSim
 *                              (internal — declared in client_snapshot.h);
 *                              the local-tank first-snapshot branch is
 *                              where the viewport finalisation (centre +
 *                              mine-view clear + recalc) fires, once per
 *                              game life, so frontends don't orchestrate it.
 *
 *  Companion file: brain_data.c (Lua-brain data shaping).
 *********************************************************/

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <math.h>
#include <SDL3/SDL.h>

#include "../common/wb_log.h"
#include "global.h"
#include "bolo_map.h"
#include "pillbox.h"
#include "bases.h"
#include "starts.h"
#include "tank.h"
#include "tank_diagonal_snap.h"
#include "shells.h"
#include "rubble.h"
#include "explosions.h"
#include "screenbullet.h"
#include "frontend.h"
#include "ping_sounds.h"
#include "../gui/lang.h"
#include "sounddist.h"
#include "messages.h"
#include "grass.h"
#include "swamp.h"
#include "building.h"
#include "tilenum.h"
#include "tankexp.h"
#include "scroll.h"
#include "lgm.h"
#include "log.h"
#include "floodfill.h"
#include "minesexp.h"
#include "treegrow.h"
#include "mines.h"
#include "labels.h"
#include "players.h"
#include "screenbrainmap.h"
#include "client_snapshot.h"
#include "control_event.h"
#include "client_state.h"
#include "interpolation.h"
#include "util.h"
#include "client_sim.h"
#include "client_sim_internal.h"
#include "client_net.h"
#include "server_sim.h"
#include "../steam/steam_wrapper.h"

/* The newswire line a received ping posts ("{player}: Attack!"), per
 * PING_KIND_*. The sim knows lang ids — every message it raises is one — but
 * it must not reach into src/gui for a drawing table, so the ids live here and
 * the pie menu's copy (pingKindMessageId, src/gui/ping_kinds.h) stays with the
 * colours and icons it belongs to.
 *
 * Designated indices with no declared size: the array is exactly as long as
 * the highest kind listed, so a kind added to input_packet.h and forgotten
 * here leaves it short and the check below fails the build. Nothing can drift
 * silently in either direction. */
static const langid kPingMessageIds[] = {
    [PING_KIND_STANDARD]    = MESSAGE_PING_STANDARD,
    [PING_KIND_CAUTION]     = MESSAGE_PING_CAUTION,
    [PING_KIND_ASSIST]      = MESSAGE_PING_ASSIST,
    [PING_KIND_ATTACK]      = MESSAGE_PING_ATTACK,
    [PING_KIND_ON_MY_WAY]   = MESSAGE_PING_ON_MY_WAY,
    [PING_KIND_BOT_COMMAND] = MESSAGE_PING_BOT_COMMAND
};
BOLO_STATIC_ASSERT(sizeof(kPingMessageIds) / sizeof(kPingMessageIds[0])
                       == PING_KIND_COUNT,
                   every_ping_kind_needs_a_newswire_line);

/* A kind this build does not know falls back to the plain ping line, the same
 * clamp pingKindMessageId makes — a ping from a newer build reaching an older
 * one should still say something. */
static langid clientPingMessageId(uint8_t kind) {
  if (kind >= PING_KIND_COUNT) kind = PING_KIND_STANDARD;
  return kPingMessageIds[kind];
}

/* Does this received ping also post a newswire line? A person's ping does,
 * every kind. A bot's ping does only when it is ON MY WAY: that one answers
 * an order a person just gave, so the person is owed the line. Every other
 * bot ping is a marker the bot placed for itself (GoalHunter marks each new
 * attack goal), and a line for each of those filled the newswire with the
 * bots' goals. The marker itself is still drawn either way. */
static bool clientPingPostsNewswire(players *plrs, uint8_t sender,
                                    uint8_t kind) {
  if (!playersIsBot(plrs, sender)) return true;
  return kind == PING_KIND_ON_MY_WAY;
}

/*********************************************************
*NAME:          clientBuildInputPacket
*PURPOSE:
*  Builds an InputPacket from the current input state.
*  Handles both keyboard input and brain input.
*********************************************************/
void clientBuildInputPacket(ClientSim *csPtr, InputPacket *pkt, tankButton tb, bool isShoot, bool isMine, bool isBrain, bool isGameTick, BYTE playerNum, uint32_t tick) {
  memset(pkt, 0, sizeof(InputPacket));
  pkt->tick = tick;
  pkt->playerNum = playerNum;

  /* If our local tank doesn't exist yet, leave the packet otherwise empty.
   * This is the brief window between CTRL_GAME_PHASE_RUNNING flipping
   * inLobby=false on the client and the first tank-bearing snapshot
   * arriving — over UDP loopback that's a multi-tick gap, and the frontend
   * may have already entered windowRunGameTick before MY_TANK is populated.
   * Sending an empty input keeps the server's pingMs / ack piggyback
   * channel alive without dereferencing a NULL tank in any of the
   * autoslowdown / brain-keys / build-action paths below. */
  if (MY_TANK(csPtr) == NULL) {
    return;
  }

  /* Universal producer rule (every frontend, transport, and bot builds here):
   * never fall permanently behind the server's consumption. Once a slot's
   * stream is established the server consumes one tick number per starved
   * half-step — it substitutes the held buttons and advances lastProcessedInput
   * (server_sim.c stall-advance). A producer whose counter has paused or
   * under-supplies (headless/gym feed one input per net tick while the server
   * runs two half-steps; the wasm client drops its sim backlog after a tab
   * background; a GUI hitch that doesn't catch up) would otherwise emit tick
   * numbers the server has already passed, and every such input would arrive
   * stale forever. Two populations arrive here and they are answered
   * separately, selected on whether the transport has measured a round trip.
   * Both give the packet the parity matching the input's INTENT (isGameTick:
   * even = game, odd = keys), taken from the parameter, never derived from the
   * stale tick.
   *
   *   projectionPingMs > 0 — a networked client whose counter fell behind
   *     after a hitch. Its packet is half a round trip old on arrival, so it
   *     jumps past lastProcessedInput by the round trip in half-steps plus a
   *     margin — where the server will be when the packet lands — and keeps
   *     that jump as inputTickOffset, which every later packet adds. The
   *     stream catches up in one round trip instead of one snapshot, because
   *     the jump is adopted once rather than recomputed against a
   *     lastProcessedInput that only moves when a snapshot arrives.
   *
   *   projectionPingMs == 0 — a producer on the local transport (headless,
   *     the gym, an in-process host), which supplies one input per net tick
   *     while the server runs two half-steps. It is not behind after a hitch,
   *     it under-supplies structurally, so this fires in perfect conditions.
   *     It takes the next tick number the server has not processed and stores
   *     nothing: there is no flight time to cover, and pushing the packet
   *     further out would only park it in the queue ahead of its half-step.
   *
   * Prediction, the input history, and the send all consume this same packet,
   * so they pick up the new number automatically, and the producer's counter
   * keeps running on wall time — none of the five producers change. When a
   * networked producer keeps pace (normal desktop/UDP, where the client
   * predicts ahead of the ack) tick + offset > lastProcessedInput and that
   * branch is a no-op. */
  {
    uint32_t lpi = csPtr->clientState.serverLastProcessedInput;
    if (csPtr->projectionPingMs == 0) {
      if (pkt->tick <= lpi) {
        uint32_t renum = lpi + 1;
        /* game tick wants an even number, keys tick an odd one */
        if (((renum % 2) == 0) != isGameTick) {
          renum++;
        }
        pkt->tick = renum;
      }
    } else {
      uint32_t want = tick + csPtr->inputTickOffset;
      if (want <= lpi) {
        uint32_t rttHalfSteps = (uint32_t)(csPtr->projectionPingMs / 10);
        uint32_t target;
        if (rttHalfSteps > CLIENT_INPUT_JUMP_MAX_RTT_HALFSTEPS) {
          rttHalfSteps = CLIENT_INPUT_JUMP_MAX_RTT_HALFSTEPS;
        }
        target = lpi + rttHalfSteps + CLIENT_INPUT_JUMP_MARGIN_HALFSTEPS;
        /* game tick wants an even number, keys tick an odd one */
        if (((target % 2) == 0) != isGameTick) {
          target++;
        }
        csPtr->inputTickOffset = target - tick;
        want = target;
      }
      pkt->tick = want;
    }
  }

  /* Pack autoslowdown state into flags (sent every packet so server stays in sync) */
  if (tankGetAutoSlowdown(&MY_TANK(csPtr))) {
    pkt->flags |= INPUT_FLAG_AUTOSLOW;
  }

  if (isBrain) {
    /* Translate brain keys to tankButton + shoot, same as screenTranslateBrainButtons
     * but without the side effects (gunsight, mine laying, etc.) that the brain
     * handles through the InputPacket instead */
    uint32_t *holdKeys = clientSimGetBrainHoldKeys(csPtr);
    uint32_t *tapKeys = clientSimGetBrainTapKeys(csPtr);
    unsigned long temp = *holdKeys;

    /* Handle tap keys for movement */
    if (testkey(*tapKeys, KEY_faster))    { setkey(temp, KEY_faster); }
    if (testkey(*tapKeys, KEY_slower))    { setkey(temp, KEY_slower); }
    if (testkey(*tapKeys, KEY_turnleft))  { setkey(temp, KEY_turnleft); }
    if (testkey(*tapKeys, KEY_turnright)) { setkey(temp, KEY_turnright); }

    /* Build button bitmask from brain keys */
    if (testkey(temp, KEY_faster))    { pkt->buttons |= INPUT_BTN_ACCEL; }
    if (testkey(temp, KEY_slower))    { pkt->buttons |= INPUT_BTN_DECEL; }
    if (testkey(temp, KEY_turnleft))  { pkt->buttons |= INPUT_BTN_LEFT; }
    if (testkey(temp, KEY_turnright)) { pkt->buttons |= INPUT_BTN_RIGHT; }

    /* Fire action — only on game ticks */
    if (isGameTick) {
      if (testkey(*tapKeys, KEY_shoot) || testkey(*holdKeys, KEY_shoot)) {
        pkt->actions |= INPUT_ACTION_FIRE;
      }
    }

    /* Mine laying */
    if (testkey(*tapKeys, KEY_dropmine) || testkey(*holdKeys, KEY_dropmine)) {
      pkt->actions |= INPUT_ACTION_LAY_MINE;
    }

    /* Gunsight adjustment (bits 2-3 of flags) */
    if (testkey(*tapKeys, KEY_morerange) || testkey(*holdKeys, KEY_morerange)) {
      pkt->flags |= (1 << INPUT_FLAG_GUNSIGHT_SHIFT);  /* increase */
    } else if (testkey(*tapKeys, KEY_lessrange) || testkey(*holdKeys, KEY_lessrange)) {
      pkt->flags |= (2 << INPUT_FLAG_GUNSIGHT_SHIFT);  /* decrease */
    }

    /* Build action from brain (1-based: 0=none, 1=BsTrees, ...).
     * Only consume on game ticks — the server ignores buildAction on keys ticks. */
    BuildInfo *buildInfo = *clientSimGetBrainBuildInfo(csPtr);
    if (isGameTick && buildInfo != NULL && buildInfo->action != 0) {
      pkt->buildAction = buildInfo->action;
      pkt->buildX = buildInfo->x;
      pkt->buildY = buildInfo->y;
      buildInfo->action = 0;  /* consume the request */
    }

    /* Client-side display actions (pill/tank view toggle) */
    if (testkey(*tapKeys, KEY_TankView) || testkey(*holdKeys, KEY_TankView)) {
      viewportSetTankView(&csPtr->viewport);
      clientSimCenterTank(csPtr);
    }
    if (testkey(*tapKeys, KEY_PillView) || testkey(*holdKeys, KEY_PillView)) {
      /* No pill-policy test here, unlike the human input path in input.c: a
       * brain that asks for pill view while the category is viewPolicyOff
       * moves its own camera and learns nothing by it, because the server
       * grants no rect for a category it has turned off. Cosmetic only. */
      clientSimPillView(csPtr, 0, 0);
    }

    /* Clear tap keys after reading — preserve shoot tap on non-game ticks
     * so it fires on the next game tick (matches screenTranslateBrainButtons) */
    {
      uint32_t preserved = 0;
      if (!isGameTick && testkey(*tapKeys, KEY_shoot)) {
        setkey(preserved, KEY_shoot);
      }
      *tapKeys = preserved;
    }
  } else {
    /* Keyboard input: convert tankButton enum to bitmask */
    switch (tb) {
      case TLEFTACCEL:  pkt->buttons = INPUT_BTN_LEFT | INPUT_BTN_ACCEL; break;
      case TRIGHTACCEL: pkt->buttons = INPUT_BTN_RIGHT | INPUT_BTN_ACCEL; break;
      case TLEFTDECEL:  pkt->buttons = INPUT_BTN_LEFT | INPUT_BTN_DECEL; break;
      case TRIGHTDECEL: pkt->buttons = INPUT_BTN_RIGHT | INPUT_BTN_DECEL; break;
      case TLEFT:       pkt->buttons = INPUT_BTN_LEFT; break;
      case TRIGHT:      pkt->buttons = INPUT_BTN_RIGHT; break;
      case TACCEL:      pkt->buttons = INPUT_BTN_ACCEL; break;
      case TDECEL:      pkt->buttons = INPUT_BTN_DECEL; break;
      default:          pkt->buttons = 0; break;
    }

    /* Fire action — only on game ticks */
    if (isGameTick && isShoot) {
      pkt->actions |= INPUT_ACTION_FIRE;
    }

    /* Mine laying */
    if (isMine) {
      pkt->actions |= INPUT_ACTION_LAY_MINE;
    }
  }

  /* Pending human-player build request (from screenManMove).
   * Only consume on game ticks — the server ignores buildAction on keys ticks. */
  if (!isBrain && isGameTick && csPtr->pendingBuildAction != 0) {
    pkt->buildAction = csPtr->pendingBuildAction;
    pkt->buildX = csPtr->pendingBuildX;
    pkt->buildY = csPtr->pendingBuildY;
    csPtr->pendingBuildAction = 0;
    csPtr->pendingBuildX = 0;
    csPtr->pendingBuildY = 0;
  }
}

/* One pillbox's armour, capped to what this client's table says a pillbox
 * can hold. The two places a pill's armour arrives — the per-pill event and
 * the snapshot's pill array — both write the server's byte straight into the
 * record, and the sim's own load paths cap it (pillsSetPill, and the
 * re-clamp a new rules table runs), so these have to as well or a record
 * lands above the cap and stays there until something else touches it. */
static BYTE clientPillArmourToRules(const ClientSim *csPtr, BYTE armour) {
  int32_t cap = csPtr->sim.rules.pill_max_armour;

  if (cap < 0) {
    return 0;
  }
  if ((int32_t)armour > cap) {
    return (BYTE)cap;
  }
  return armour;
}

/* Bounds-checked live-scoreboard row. Slot bytes arrive off the wire and
 * an owner field can legitimately hold NEUTRAL, so nothing indexes
 * liveStats without passing through here. */
static ClientPlayerStats *liveStatsSlot(ClientSim *csPtr, BYTE slot) {
  if (slot >= MAX_TANKS) return NULL;
  return &csPtr->liveStats[slot];
}

/*********************************************************
*NAME:          clientBaseArmourArrived
*PURPOSE:
*  Settles base-death prediction for one base against
*  authoritative armour from the server — a full sync or an
*  EVENT_BASE_STOCK — given the last input tick the server had
*  processed when that armour was taken.
*
*  The stamp survives only while both hold: the server has not
*  yet processed the stamped tick, and one more hit would still
*  drop the armour to base_capture_armour. Armour from before the
*  hit therefore leaves a live prediction alone (a full sync or
*  a stock update for an earlier shell used to wipe it, and the
*  shell that armed it was gone, so nothing put it back); armour
*  from at or after the tick that still reads alive means the
*  prediction was wrong and takes it back; a dead or refuelled
*  base has nothing left to predict.
*
*  A landing that could not arm the stamp because the mirror was
*  still an earlier hit behind is armed here instead: if the
*  armour now says one more hit kills, and the server had not
*  reached the tick our latest shell landed on, that landing is
*  the hit that kills it. Two of our shells in flight on a short
*  reload used to under-predict for exactly this reason.
*
*ARGUMENTS:
*  csPtr           - ClientSim to apply to
*  idx             - Zero-based base index
*  armour          - Authoritative armour for that base
*  serverInputTick - hdr->lastProcessedInput of the snapshot
*                    that carried it
*********************************************************/
void clientBaseArmourArrived(ClientSim *csPtr, BYTE idx, BYTE armour,
                             uint32_t serverInputTick) {
  bool oneHitKills;
  uint32_t stamp, hit;

  if (idx >= MAX_BASES) {
    return;
  }
  stamp = csPtr->sim.basePredictedDeadTick[idx];
  hit = csPtr->sim.basePredictedHitTick[idx];
  oneHitKills = armour > csPtr->sim.rules.base_capture_armour &&
                (int)armour - csPtr->sim.rules.shell_damage <=
                    csPtr->sim.rules.base_capture_armour;

  if (!oneHitKills) {
    /* Dead already (the real rule makes it drivable), or high enough that
     * the hit we predicted off cannot have been the killing one. */
    stamp = 0;
  } else {
    if (stamp != 0 && serverInputTick >= stamp) {
      /* The server ran the stamped tick and the base is still standing. */
      stamp = 0;
    }
    if (stamp == 0 && hit != 0 && serverInputTick < hit) {
      /* Our latest landing is still ahead of this armour, and it kills. */
      stamp = hit;
    }
  }
  if (hit != 0 && serverInputTick >= hit) {
    /* Whatever that landing did is in the authoritative state now. */
    hit = 0;
  }
  csPtr->sim.basePredictedDeadTick[idx] = stamp;
  csPtr->sim.basePredictedHitTick[idx] = hit;
}

/*********************************************************
*NAME:          clientApplyBaseStock
*PURPOSE:
*  Applies one authoritative EVENT_BASE_STOCK — armour, shells
*  and mines — and the two things that hang off the armour
*  landing: it settles any base-death prediction we were running
*  for that base (clientBaseArmourArrived), and arms the
*  enlarged-clamp window if the base just became drivable under
*  us.
*
*  Shared by the transport's reliable drain (through
*  clientSimApplyGameEvents) and the early pass in
*  clientApplySnapshot, which has to run this before the local
*  tank's reconciliation replay rather than after it. The
*  snapshot path applies it exactly once: the early pass takes
*  it, and the later event pass skips the type.
*
*ARGUMENTS:
*  csPtr - ClientSim to apply to
*  ev    - The event; data is [baseIndex, armour, shells, mines]
*********************************************************/
static void clientApplyBaseStock(ClientSim *csPtr, const GameEvent *ev) {
  BYTE idx = ev->data[0];
  BYTE oldArmour, newArmour;

  if (idx >= MAX_BASES || csPtr->sim.bs == NULL) {
    return;
  }
  oldArmour = (*csPtr->sim.bs).item[idx].armour;
  newArmour = ev->data[1];
  (*csPtr->sim.bs).item[idx].armour = newArmour;
  (*csPtr->sim.bs).item[idx].shells = ev->data[2];
  (*csPtr->sim.bs).item[idx].mines  = ev->data[3];

  /* An event carries no tick of its own; the snapshot it rode in on was
   * built after it, so that snapshot's last-processed input is the latest
   * the event's armour can date from. Using it can only keep a prediction
   * that the event would have been entitled to clear, never the reverse. */
  clientBaseArmourArrived(csPtr, idx, newArmour,
                          csPtr->clientState.serverLastProcessedInput);

  /* If an adjacent base just became drivable (armour fell to the
   * capturable threshold), arm the enlarged-clamp window so the
   * high-RTT catch-up onto the now-passable tile glides rather than
   * snapping. Restricted to a base within one tile of the local tank
   * so it stays a special case, not a global clamp raise. */
  if (oldArmour > csPtr->sim.rules.base_capture_armour &&
      newArmour <= csPtr->sim.rules.base_capture_armour &&
      MY_TANK(csPtr) != NULL) {
    int tankMX = tankGetMX(&MY_TANK(csPtr));
    int tankMY = tankGetMY(&MY_TANK(csPtr));
    int baseX = (*csPtr->sim.bs).item[idx].x;
    int baseY = (*csPtr->sim.bs).item[idx].y;
    if (abs(tankMX - baseX) <= 1 && abs(tankMY - baseY) <= 1) {
      csPtr->basePassableSmoothSnapshots = CLIENT_BASE_UNBLOCK_SMOOTH_SNAPSHOTS;
    }
  }
}

/*********************************************************
*NAME:          clientSimApplyGameEvents
*PURPOSE:
*  Buffers reliable game events for brain consumption and
*  applies their effect/sim side effects (sounds, explosions,
*  tank fireballs, kills, captures, map changes, mine reveals).
*  Shared by the snapshot apply path and the client transport's
*  reliable-channel drain, so it carries no snapshot-frame state.
*ARGUMENTS:
*  csPtr      - ClientSim to apply the events to
*  events     - Decoded game events (may be NULL)
*  eventCount - Number of events in `events`
*  playerNum  - Local player's slot
*********************************************************/
static void clientApplyGameEventsInner(ClientSim *csPtr,
                                       const GameEvent *events,
                                       int eventCount, BYTE playerNum,
                                       bool baseStockApplied);

void clientSimApplyGameEvents(ClientSim *csPtr, const GameEvent *events,
                              int eventCount, BYTE playerNum) {
  clientApplyGameEventsInner(csPtr, events, eventCount, playerNum, false);
}

/* baseStockApplied: the caller has already put EVENT_BASE_STOCK through
 * clientApplyBaseStock — clientApplySnapshot does, ahead of the tank
 * replay — so the type is skipped here rather than applied a second time. */
static void clientApplyGameEventsInner(ClientSim *csPtr,
                                       const GameEvent *events,
                                       int eventCount, BYTE playerNum,
                                       bool baseStockApplied) {
  int i;
  bool isHuman = !csPtr->isBot;
  bool steamStatsUpdated = false;

  /* Buffer events for brain consumption (accumulate across syncs;
   * reset happens when the brain consumes them in brainDataMakeInfo) */
  if (events != NULL) {
    for (i = 0; i < eventCount; i++) {
      switch (events[i].type) {
      case EVENT_SOUND:
      case EVENT_SOUND_SHOOT:
      case EVENT_SOUND_TANK_HIT:
      case EVENT_PILL_CAPTURED:
      case EVENT_BASE_CAPTURED:
      case EVENT_TANK_KILLED:
      case EVENT_LGM_LOST:
      case EVENT_PLAYER_LEAVE:
      case EVENT_PILL_UPDATE:
      case EVENT_BASE_UPDATE:
      case EVENT_BASE_STOCK:
      case EVENT_EXPLOSION:
      case EVENT_PING:
      case EVENT_MINE_VISIBLE:
      case EVENT_LGM_LANDED:
        if (csPtr->brainEventCount < MAX_BRAIN_EVENTS) {
          csPtr->brainEvents[csPtr->brainEventCount++] = events[i];
        }
        break;
      case EVENT_ASSISTANT_MSG:
        if (events[i].data[0] == playerNum) {
          csPtr->brainLastAssistMsg = events[i].data[1];
        }
        if (csPtr->brainEventCount < MAX_BRAIN_EVENTS) {
          csPtr->brainEvents[csPtr->brainEventCount++] = events[i];
        }
        break;
      default:
        break;
      }
    }
  }

  /* The early own shell blast (early_blast.h): the server explosions of
   * this batch an early blast already drew are found first, so a shell hit
   * sound that comes before its explosion in the batch is left unplayed
   * too. Nothing is found for a bot. */
  bool earlyHidden[EARLY_BLAST_EVENTS_MAX];
  if (events != NULL) {
    for (i = 0; i < eventCount && i < EARLY_BLAST_EVENTS_MAX; i++) {
      earlyHidden[i] = (events[i].type == EVENT_EXPLOSION) &&
                       clientSimEarlyBlastClaimExplosion(csPtr,
                           events[i].data[0], events[i].data[1],
                           events[i].data[2], events[i].data[3]);
    }
  }

  /* Process game events (MAP_CHANGE, SOUND — all reliable) */
  if (events != NULL) {
    for (i = 0; i < eventCount; i++) {
      switch (events[i].type) {
      case EVENT_MAP_CHANGE:
        /* data: [mx, my, newTerrain] */
        if (csPtr->sim.mp != NULL) {
          /* A square that comes back without a mine has lost it: take it off
           * the seen-mines list too, before mapSetPos reads that list for the
           * brain's map. Nothing else on a client removes one. */
          if (events[i].data[2] < MINE_START || events[i].data[2] > MINE_END) {
            minesRemoveItem(&csPtr->sim.mns, events[i].data[0], events[i].data[1]);
          }
          mapSetPos(&csPtr->sim, &csPtr->sim.mp, events[i].data[0], events[i].data[1],
                    events[i].data[2], FALSE, TRUE);
          clientSimRecalc(csPtr);
        }
        break;
      case EVENT_SOUND:
        /* data: [soundId, pan, dist, sourcePlayer] — play the variant dist
         * picks, panned by pan. The server measured the sound against this
         * recipient's tank and dropped anything out of earshot, so there is
         * no range test left here. Sounds are server-authoritative (isPredicting
         * suppresses prediction-side sounds). Bubbles and tank-sink are
         * restricted to the local player: they're tied to the player's own
         * boat/drown event and would otherwise play whenever any remote tank
         * within distance went into water. The server drops those too; keeping
         * the check here also covers a replay. */
        if (isHuman) {
          sndEffects sid = (sndEffects)events[i].data[0];
          bool selfOnly = (sid == bubbles || sid == tankSinkNear || sid == tankSinkFar);
          uint8_t early = EARLY_BLAST_SOUND_NONE;
          if (sid == shotBuildingNear || sid == shotBuildingFar) {
            early = EARLY_BLAST_SOUND_BUILDING;
          } else if (sid == shotTreeNear || sid == shotTreeFar) {
            early = EARLY_BLAST_SOUND_TREE;
          }
          if (early != EARLY_BLAST_SOUND_NONE &&
              clientSimEarlyBlastClaimSound(csPtr, early, (int8_t)events[i].data[1],
                                            events[i].data[2])) {
            break;  /* an early blast played it (early_blast.h) */
          }
          if (!selfOnly || events[i].data[3] == csPtr->myPlayerNum) {
            clientSoundDist(&csPtr->sim, sid, (int8_t)events[i].data[1], events[i].data[2]);
          }
        }
        break;
      case EVENT_SOUND_SHOOT:
        /* data: [soundId, pan, dist, firingPlayer] — skip own shots (client plays shootSelf via prediction) */
        if (isHuman && events[i].data[3] != csPtr->myPlayerNum) {
          clientSoundDist(&csPtr->sim, shootNear, (int8_t)events[i].data[1], events[i].data[2]);
        }
        break;
      case EVENT_SOUND_TANK_HIT:
        /* data: [soundId, pan, dist, hitPlayer] */
        if (isHuman) {
          if (events[i].data[3] == csPtr->myPlayerNum) {
            frontEndPlaySound(csPtr, hitTankSelf);
          } else if (clientSimEarlyBlastClaimSound(csPtr, EARLY_BLAST_SOUND_TANK,
                                                   (int8_t)events[i].data[1],
                                                   events[i].data[2])) {
            /* An early blast played it (early_blast.h). */
          } else {
            clientSoundDist(&csPtr->sim, hitTankNear, (int8_t)events[i].data[1], events[i].data[2]);
          }
        }
        break;
      case EVENT_EXPLOSION:
        /* data: [mx, my, px, py] — create explosion locally */
        if (i < EARLY_BLAST_EVENTS_MAX && earlyHidden[i]) {
          break;  /* an early blast drew it (early_blast.h) */
        }
        explosionsAddItem(&csPtr->sim.expl,
                           events[i].data[0], events[i].data[1],
                           events[i].data[2], events[i].data[3],
                           EXPLOSION_START);
        break;
      case EVENT_TK_EXPLOSION: {
        /* data: [xHi, xLo, yHi, yLo, angle, length, explodeType, creator]
         * Spawn the fireball locally; tkExplosionUpdate animates it. */
        WORLD tkX = (WORLD)(((uint16_t)events[i].data[0] << 8) | events[i].data[1]);
        WORLD tkY = (WORLD)(((uint16_t)events[i].data[2] << 8) | events[i].data[3]);
        TURNTYPE tkAngle = (TURNTYPE)events[i].data[4];
        BYTE tkLength = events[i].data[5];
        BYTE tkType = events[i].data[6];
        BYTE tkCreator = events[i].data[7];
        tkExplosionAddItemFromSnapshot(&csPtr->sim, tkX, tkY, tkAngle,
                                       tkLength, tkType, tkCreator);
        break;
      }
      case EVENT_BASE_CAPTURED:
        /* data: [newOwner, previousOwner, index, quiet] */
        /* A base going neutral is published as the same event with no new
         * owner. Nothing here is about losing a base — the line, the
         * scoreboard credit, the Steam stat and the first-capture latch all
         * belong to whoever took it — so the client leaves a neutralisation
         * alone, as it did when the server did not publish one at all. The
         * owner itself arrives on EVENT_BASE_UPDATE and the periodic sync. */
        if (events[i].data[0] == NEUTRAL) {
          break;
        }
        /* Live scoreboard: counted for every slot. */
        {
          ClientPlayerStats *ownerRow = liveStatsSlot(csPtr, events[i].data[0]);
          if (ownerRow != NULL) ownerRow->baseCaptures++;
        }
        /* data[3] is the announce policy's answer. A quiet capture never
         * enters the debounce queue at all, so there is nothing left there
         * to pop on a later tick; a line already pending from an earlier,
         * announced capture is that capture's line and still comes out. */
        if (isHuman && events[i].data[3] == 0) {
          basesEnqueueCaptureMessage(&csPtr->sim, csPtr,
                                     events[i].data[0], events[i].data[1]);
        }
        /* Steam stat: base captures (human only — bots run this same path) */
        if (isHuman && events[i].data[0] == playerNum) {
          if (events[i].data[1] == NEUTRAL) {
            steam_increment_stat("STAT_BASES_CAPTURED_NEUTRAL", 1);
            steamStatsUpdated = true;
          } else if (playersIsAllie(&csPtr->sim.plyrs, playerNum, events[i].data[1]) == FALSE) {
            steam_increment_stat("STAT_BASES_CAPTURED_ENEMY", 1);
            steamStatsUpdated = true;
          }
        }
        /* Steam achievement: first base capture (networked, non-allied) */
        if (isHuman &&
            csPtr->networkGameType != netSingle &&
            csPtr->hasAnyBaseCaptured == false &&
            events[i].data[0] == playerNum &&
            events[i].data[1] != NEUTRAL &&
            playersIsAllie(&csPtr->sim.plyrs, playerNum, events[i].data[1]) == FALSE) {
          steam_set_achievement("ACH_FIRST_BASE");
          steamStatsUpdated = true;
        }
        csPtr->hasAnyBaseCaptured = true;
        break;
      case EVENT_PILL_CAPTURED:
        /* data: [newOwner, previousOwner, index, quiet] */
        /* A pillbox going neutral is left alone for the same reason the base
         * above is: every line and counter here belongs to whoever took it.
         * The owner arrives on EVENT_PILL_UPDATE and the periodic sync. */
        if (events[i].data[0] == NEUTRAL) {
          break;
        }
        /* Live scoreboard: counted for every slot. */
        {
          ClientPlayerStats *ownerRow = liveStatsSlot(csPtr, events[i].data[0]);
          if (ownerRow != NULL) ownerRow->pillCaptures++;
        }
        /* data[3] is the announce policy's answer; the scoreboard, the Steam
         * stat and the achievement latch below are not lines and run either
         * way. This is now the only site that writes a pill-capture line —
         * pillsSetPillOwner writes none. */
        if (isHuman && events[i].data[3] == 0) {
          BYTE newOwner = events[i].data[0];
          BYTE prevOwner = events[i].data[1];
          bool suppressAllied = (prevOwner != NEUTRAL &&
              playersIsAllie(&csPtr->sim.plyrs, newOwner, prevOwner) == TRUE);
          if (!suppressAllied) {
            MessageArgs args;
            memset(&args, 0, sizeof(args));
            playersMakeMessageName(csPtr, &csPtr->sim.plyrs, csPtr->myPlayerNum, newOwner, args.playerName);
            args.playerFlags = playersGetAccountFlags(&csPtr->sim.plyrs, newOwner);
            playersGetCountryCode(&csPtr->sim.plyrs, newOwner, args.playerCountry);
            if (prevOwner != NEUTRAL) {
              playersGetPlayerName(&csPtr->sim.plyrs, prevOwner, args.otherName,
                                   sizeof(args.otherName), FALSE);
              args.otherFlags = playersGetAccountFlags(&csPtr->sim.plyrs, prevOwner);
              playersGetCountryCode(&csPtr->sim.plyrs, prevOwner, args.otherCountry);
              csPtr->sim.callbacks.messageAdd(csPtr->sim.callbacks.ctx, newsWireMessage, MESSAGE_NEWSWIRE, MESSAGE_STOLE_PILL, &args);
            } else {
              csPtr->sim.callbacks.messageAdd(csPtr->sim.callbacks.ctx, newsWireMessage, MESSAGE_NEWSWIRE, MESSAGE_CAPTURE_PILL, &args);
            }
          }
        }
        /* Steam stat: pill captures (human only — bots run this same path) */
        if (isHuman && events[i].data[0] == playerNum) {
          if (events[i].data[1] == NEUTRAL) {
            steam_increment_stat("STAT_PILLS_CAPTURED_NEUTRAL", 1);
            steamStatsUpdated = true;
          } else if (playersIsAllie(&csPtr->sim.plyrs, playerNum, events[i].data[1]) == FALSE) {
            steam_increment_stat("STAT_PILLS_CAPTURED_ENEMY", 1);
            steamStatsUpdated = true;
          }
        }
        /* Steam achievement: first pill capture (networked, non-allied) */
        if (isHuman &&
            csPtr->networkGameType != netSingle &&
            csPtr->hasAnyPillCaptured == false &&
            events[i].data[0] == playerNum &&
            events[i].data[1] != NEUTRAL &&
            playersIsAllie(&csPtr->sim.plyrs, playerNum, events[i].data[1]) == FALSE) {
          steam_set_achievement("ACH_FIRST_PILL");
          steamStatsUpdated = true;
        }
        csPtr->hasAnyPillCaptured = true;
        break;
      case EVENT_PILL_UPDATE:
        /* data: [pillIndex, x, y, owner, pillFlags, armour] */
        {
          BYTE idx = events[i].data[0];
          if (idx < MAX_PILLS && csPtr->sim.pb != NULL) {
            /* A scenario can CREATE a pill mid-round (game.add_pill), so this
             * event can name an index past the count our map gave us — this is
             * the carrier that delivers a new pill, on the tick it is made.
             * Adopt the index: the fields below fill the record, and until
             * numPills covers it the pill may as well not exist, because
             * drawing, collision, the pickup probe and the brains all iterate
             * to numPills. Zero what we adopt first — reload, coolDown and
             * justSeen are not on the wire. */
            if (idx >= pillsGetNumPills(&csPtr->sim.pb)) {
              BYTE k;
              /* Only item[idx] is filled by the writes below, so every index
               * BETWEEN the old count and idx is a gap we were never sent. A
               * zeroed record is NOT inert: x=0, y=0, inTank=FALSE and a
               * confirmed position make pillsExistPos(0,0) true, so the map
               * corner goes solid for movement, shells and the builder, a dead
               * pill owned by slot 0 is drawn there, and pillsGetBrainPillsInRect
               * hands it to every brain allied with slot 0 regardless of view
               * rect. Park each gap in the "off the map" state instead — in-tank
               * with no carrier, which every world, draw and brain path skips —
               * and let the next pill list fill in the real record.
               *
               * Gaps are reachable because EVENT_PILL_UPDATE is best-effort: a
               * created pill goes in-tank immediately and its snapshot never
               * changes again, so no second event for that index is ever
               * generated. Lose that one datagram and the NEXT created pill is
               * the first the client hears of, one index further on. */
              for (k = pillsGetNumPills(&csPtr->sim.pb); k <= idx; k++) {
                memset(&(*csPtr->sim.pb).item[k], 0,
                       sizeof((*csPtr->sim.pb).item[k]));
                if (k != idx) {
                  (*csPtr->sim.pb).item[k].owner  = NEUTRAL;
                  (*csPtr->sim.pb).item[k].inTank = TRUE;
                }
              }
              pillsSetNumPills(&csPtr->sim.pb, (BYTE)(idx + 1));
            }
            /* What the update says about the pill's square: the two position
             * bits decide it, and the server sets them for this recipient. */
            pillsUpdatePosState(&csPtr->sim.pb, idx,
                                pillPosCurrentFromByte(events[i].data[4]),
                                pillPosLeftFromByte(events[i].data[4]),
                                pillInTankFromByte(events[i].data[4]));
            /* The square is written as sent — for a pill we cannot see it is
             * the one the server has us holding, which is what the checksum is
             * taken over. The bit says whether the pill is on it now. */
            (*csPtr->sim.pb).item[idx].x      = events[i].data[1];
            (*csPtr->sim.pb).item[idx].y      = events[i].data[2];
            (*csPtr->sim.pb).item[idx].owner  = events[i].data[3];
            /* Capped as the sim's own load path caps it. The byte is what a
               server said, and this client's table says what a pillbox can
               hold; an armour above the cap would outlive the re-clamp a new
               table runs and draw against a scale it is off the end of. */
            (*csPtr->sim.pb).item[idx].armour =
                clientPillArmourToRules(csPtr, events[i].data[5]);
            (*csPtr->sim.pb).item[idx].inTank = pillInTankFromByte(events[i].data[4]) ? TRUE : FALSE;
          }
        }
        break;
      case EVENT_BASE_UPDATE:
        /* data: [baseIndex, owner] */
        {
          BYTE idx = events[i].data[0];
          if (idx < MAX_BASES && csPtr->sim.bs != NULL) {
            (*csPtr->sim.bs).item[idx].owner = events[i].data[1];
          }
        }
        break;
      case EVENT_BASE_STOCK:
        if (!baseStockApplied) {
          clientApplyBaseStock(csPtr, &events[i]);
        }
        break;
      case EVENT_PLAYER_LEAVE:
        /* Intentionally no player removal here. Removal rides the reliable
         * CTRL_PLAYER_LEAVE control event (client_sim_control.c), which is
         * delivered immediately and carries identity. This snapshot
         * game-event is slot-only and accumulates in sim->events while no
         * snapshots flow (e.g. the whole lobby); by the time it is flushed
         * at game start the slot may have been reused by a new player, so
         * acting on it would wrongly remove the new occupant (rendering it
         * as "???") and emit a bogus "<name> has left". The event is still
         * consumed for bot brain input (the other switch above). A bot's
         * order status is dropped here all the same: if the seat has
         * changed hands, the new bot sends its own again soon. */
        clientSimClearBotOrderStatus(csPtr, events[i].data[0]);
        break;
      case EVENT_BOT_ORDER_STATUS:
        /* How a bot is getting on with an order this player gave it. */
        clientSimStoreBotOrderStatus(csPtr, events[i].data, playerNum);
        break;
      case EVENT_BOT_ORDER_ROUTE:
        clientSimStoreBotOrderRoute(csPtr, events[i].data, playerNum);
        break;
      case EVENT_SERVER_MSG:
        /* data: [msgId] — server status message (human only) */
        if (isHuman) {
          switch (events[i].data[0]) {
          case SERVER_MSG_GAME_LOCKED:
            clientSimNetStatusMessage(csPtr, "This game is now locked to new players (server lock)");
            break;
          case SERVER_MSG_GAME_UNLOCKED:
            clientSimNetStatusMessage(csPtr, "This game is now unlocked to new players (server unlock)");
            break;
          }
        }
        break;
      case EVENT_LGM_LOST:
        /* data: [victim, killer, quiet] — builder killed, broadcast newswire */
        /* Live scoreboard: counted for every slot. Killing your own LGM
         * credits no lgmKills, matching the Steam branch below. */
        {
          ClientPlayerStats *victimRow = liveStatsSlot(csPtr, events[i].data[0]);
          if (victimRow != NULL) victimRow->lgmDeaths++;
          if (events[i].data[1] != events[i].data[0]) {
            ClientPlayerStats *killerRow = liveStatsSlot(csPtr, events[i].data[1]);
            if (killerRow != NULL) killerRow->lgmKills++;
          }
        }
        /* data[2] is the announce policy's answer. */
        if (isHuman && events[i].data[2] == 0) {
          MessageArgs args;
          memset(&args, 0, sizeof(args));
          playersGetPlayerName(&csPtr->sim.plyrs, events[i].data[0],
                               args.playerName, sizeof(args.playerName), FALSE);
          args.playerFlags = playersGetAccountFlags(&csPtr->sim.plyrs, events[i].data[0]);
          playersGetCountryCode(&csPtr->sim.plyrs, events[i].data[0], args.playerCountry);
          csPtr->sim.callbacks.messageAdd(csPtr->sim.callbacks.ctx, newsWireMessage, MESSAGE_NEWSWIRE, MESSAGE_LGM_DEAD, &args);
        }
        /* Steam stats: LGM losses and kills (human only — bots run this same path) */
        if (isHuman && events[i].data[0] == playerNum) {
          steam_increment_stat("STAT_LGM_LOSSES", 1);
          steamStatsUpdated = true;
          csPtr->myLgmLossesThisGame++;
        }
        if (isHuman && events[i].data[1] == playerNum && events[i].data[0] != playerNum) {
          /* No stats for killing your own LGM */
          steam_increment_stat("STAT_LGM_KILLS", 1);
          steamStatsUpdated = true;
        }
        break;
      case EVENT_ASSISTANT_MSG:
        /* data: [targetPlayer, msgId] — player-specific assistant message */
        if (isHuman && events[i].data[0] == playerNum) {
          langid assistLangId = 0;
          switch (events[i].data[1]) {
          case ASSIST_MSG_MAN_DEAD:          assistLangId = LGM_MAN_DEAD; break;
          case ASSIST_MSG_NO_TREE:           assistLangId = LGM_NO_TREE; break;
          case ASSIST_MSG_NO_BUILD:          assistLangId = LGM_NO_BUILD; break;
          case ASSIST_MSG_NO_BUILD_BOAT:     assistLangId = LGM_NO_BUILD_UNDER_BOAT; break;
          case ASSIST_MSG_INSUFFICIENT_TREES: assistLangId = LGM_INSUFFICIENT_TREES; break;
          case ASSIST_MSG_BUILDTANK:         assistLangId = LGM_BUILDTANK; break;
          case ASSIST_MSG_PILL_NO_REPAIR:    assistLangId = LGM_PILL_NO_NEED_REPAIR; break;
          case ASSIST_MSG_NO_PILLS:          assistLangId = LGM_NO_PILLS; break;
          case ASSIST_MSG_INSUFFICIENT_MINES: assistLangId = LGM_INSUFFICIENT_MINES; break;
          case ASSIST_MSG_PILL_ON_MINE:      assistLangId = LGM_PILL_NO_BUILD_ON_MINE; break;
          case ASSIST_MSG_TANK_SUNK:         assistLangId = MESSAGE_TANKSUNK; break;
          }
          if (assistLangId != 0) {
            csPtr->sim.callbacks.messageAdd(csPtr->sim.callbacks.ctx, assistantMessage, MESSAGE_ASSISTANT, assistLangId, NULL);
          }
        }
        break;
      case EVENT_TANK_KILLED:
        /* data: [killer, killed, deathCause, carriedPills] */
        /* Live scoreboard: counted for every slot. A self-kill is a death
         * with no kill credited, matching the server's PlayerRoundStats. */
        {
          ClientPlayerStats *killedRow = liveStatsSlot(csPtr, events[i].data[1]);
          if (killedRow != NULL) killedRow->deaths++;
          if (events[i].data[0] != events[i].data[1]) {
            ClientPlayerStats *killerRow = liveStatsSlot(csPtr, events[i].data[0]);
            if (killerRow != NULL) killerRow->kills++;
          }
        }
        if (events[i].data[0] == playerNum && events[i].data[0] != events[i].data[1]) {
          tankAddKill(&csPtr->sim, &MY_TANK(csPtr));
          /* Steam stat: human only — bots run this same path. */
          if (isHuman) {
            steam_increment_stat("STAT_TANK_KILLS", 1);
            steamStatsUpdated = true;
          }
        }
        if (isHuman && events[i].data[1] == playerNum) {
          csPtr->myDeathsThisGame++;
          /* Steam achievements: drown */
          if (events[i].data[2] == LAST_DEATH_BY_DEEPSEA) {
            steam_set_achievement("ACH_DROWN");
            if (events[i].data[3] > 0) {
              steam_set_achievement("ACH_DROWN_WITH_PILLS");
            }
            steamStatsUpdated = true;
          }
          /* Rapid death tracking (ACH_RAPID_DEATH) */
          {
            uint32_t now = (uint32_t)SDL_GetTicks();
            csPtr->deathTimestamps[csPtr->deathTimestampIdx] = now;
            csPtr->deathTimestampIdx = (csPtr->deathTimestampIdx + 1) % 10;
            /* Check if 10 deaths within 45 seconds */
            uint32_t oldest = csPtr->deathTimestamps[csPtr->deathTimestampIdx];
            if (oldest != 0) {
              uint32_t newest = csPtr->deathTimestamps[(csPtr->deathTimestampIdx + 9) % 10];
              if (newest - oldest < 45000) {
                steam_set_achievement("ACH_RAPID_DEATH");
                steamStatsUpdated = true;
              }
            }
          }
        }
        break;
      case EVENT_MINE_VISIBLE:
        /* data: [mx, my, sourcePlayer] — reveal mine at position */
        minesAddItem(&csPtr->sim.mns, events[i].data[0], events[i].data[1]);
        clientSimRecalc(csPtr);
        break;
      case EVENT_PING: {
        /* data: [sender, kind, xHi, xLo, yHi, yLo] — a teammate's smart
           ping. The server has already decided this client is entitled to
           see it (including the sender's own copy) and rate-limited the
           sender, so the only thing left to do here is a render backstop:
           cap how many of one sender's pings this client will actually draw,
           using the same 5s/30s windows as the server limiter, so a peer or
           server flooding pings cannot bury the view. Held in a ring the GUI
           overlay draws from; bots get it through the brain event buffer above
           and act on it themselves. */
        uint8_t  sender = events[i].data[0];
        uint8_t  kind = events[i].data[1];
        uint16_t px = (uint16_t)((events[i].data[2] << 8) | events[i].data[3]);
        uint16_t py = (uint16_t)((events[i].data[4] << 8) | events[i].data[5]);
        uint32_t nowMs = SDL_GetTicks();
        /* The local player's own pings are exempt: it must always see its own,
           and the server already capped how many it could have sent. */
        if (sender < MAX_TANKS && sender != playerNum) {
          int c5 = 0, c30 = 0, j;
          /* Deliberately looser than the server: the server enforces the real
             cap in sim ticks, and this backstop only catches a flooding peer
             or server. It counts in wall-clock ms, so each window is shortened
             by PING_SPAM_CLIENT_SLACK_MS — otherwise jitter on a ping the
             server accepted at a window edge could make the client drop a
             server-approved ping, which the sender would never see go missing.
             See input_packet.h. */
          uint32_t w5  = (uint32_t)PING_SPAM_WINDOW_5S_SECONDS  * 1000u
                         - PING_SPAM_CLIENT_SLACK_MS;
          uint32_t w30 = (uint32_t)PING_SPAM_WINDOW_30S_SECONDS * 1000u
                         - PING_SPAM_CLIENT_SLACK_MS;
          for (j = 0; j < PING_SPAM_MAX_30S; j++) {
            uint32_t st = csPtr->pingRenderMs[sender][j];
            uint32_t age;
            if (st == 0 || nowMs < st) continue;
            age = nowMs - st;
            if (age < w30) c30++;
            if (age < w5)  c5++;
          }
          if (c5 >= PING_SPAM_MAX_5S || c30 >= PING_SPAM_MAX_30S) {
            break;  /* drop: no marker, no sound, no newswire line */
          }
          csPtr->pingRenderMs[sender][csPtr->pingRenderIdx[sender]] = nowMs;
          csPtr->pingRenderIdx[sender] =
              (uint8_t)((csPtr->pingRenderIdx[sender] + 1) % PING_SPAM_MAX_30S);
        }
        clientSimAddPing(csPtr, sender, kind, px, py, nowMs);
        if (isHuman) {
          if (clientPingPostsNewswire(&csPtr->sim.plyrs, sender, kind)) {
            MessageArgs args;
            memset(&args, 0, sizeof(args));
            playersGetPlayerName(&csPtr->sim.plyrs, events[i].data[0],
                                 args.playerName, sizeof(args.playerName), FALSE);
            args.playerFlags = playersGetAccountFlags(&csPtr->sim.plyrs, events[i].data[0]);
            playersGetCountryCode(&csPtr->sim.plyrs, events[i].data[0], args.playerCountry);
            csPtr->sim.callbacks.messageAdd(csPtr->sim.callbacks.ctx,
                                            newsWireMessage, MESSAGE_NEWSWIRE,
                                            clientPingMessageId(kind), &args);
          }
          /* And its sound, out through the same seam the lobby sounds use:
             the frontend owns every audio decision from here on, including
             whether this kind has a sound of its own or plays the default
             one. It pans by the pinged square's east-west offset from this
             player's own tank, but it is not distance-attenuated — a ping is
             a message, not something happening on the map — and the sender's
             own copy plays too, as the confirmation that the ping went out. A
             replay does not reach this code at all: the log viewer keeps its
             own ping ring and plays nothing for it. px is in world units,
             256 to a map square. */
          clientSoundPing(&csPtr->sim, csPtr->myPlayerNum, pingSoundEffect(kind),
                          (BYTE)(px >> 8));
        }
        break;
      }
      default:
        break;
      }
    }
  }

  if (steamStatsUpdated) {
    steam_store_stats();
  }
}

/*********************************************************
*NAME:          clientApplySnapshot
*PURPOSE:
*  Applies a server snapshot received over UDP transport
*  to the ClientSim. Updates tank positions (own tank via
*  reconciliation, others via interpolation), rebuilds
*  shells and explosions from snapshot data, and processes
*  game events (map changes, etc.).
*********************************************************/
void clientApplySnapshot(ClientSim *csPtr,
                              const SnapshotHeader *hdr,
                              const TankSnapshot *tanks, int tankCount,
                              const ShellSnapshot *shellSnaps, int shellCount,
                              const TkExplosionSnapshot *tkExplSnaps, int tkExplosionCount,
                              const BaseSnapshot *baseSnaps, int baseCount,
                              const PillSnapshot *pillSnaps, int pillCount,
                              const GameEvent *events, int eventCount,
                              BYTE playerNum) {
  int i;
  bool isHuman = !csPtr->isBot;
  /* Wall-clock arrival stamp for this snapshot, shared by every tank in it.
   * The render-time interpolation advances a fractional t against this. The
   * apply runs synchronously on the receive path, so this is the arrival
   * time within microseconds. */
  uint32_t arrivalMs = SDL_GetTicks();

  /* Record the server's last-processed input tick for THIS client from the
   * header. clientBuildInputPacket uses it to keep the outgoing tick number
   * ahead of the server's consumption — the server advances lastProcessedInput
   * when it substitutes for a starved stream, so a producer that under-supplies
   * or paused must jump forward rather than emit numbers the server has passed.
   * Updated unconditionally (the header's lastProcessedInput is per-client, set
   * even when our own tank ships as a hidden stub). */
  csPtr->clientState.serverLastProcessedInput = hdr->lastProcessedInput;

  /* Track a 2-deep history of applied snapshot ticks. Interp renders curr,
   * which is one behind the newest applied frame, so the displayed view is the
   * second-newest applied snapshot's serverTick. prevAppliedServerTick is
   * stamped onto outgoing inputs as viewTick and stays 0 until two snapshots
   * have been applied (then the server falls back to the ping estimate). */
  csPtr->clientState.prevAppliedServerTick =
      csPtr->clientState.lastAppliedServerTick;
  csPtr->clientState.lastAppliedServerTick = hdr->serverTick;

  /* Base state goes in before the tank loop, because the local tank's
   * reconciliation replay in that loop resolves collision against it. Applied
   * after the replay — where the rest of the game events are still applied —
   * the replay would re-derive the tank against a base the same snapshot has
   * just told us is dead, drive it back into a wall that is no longer there,
   * and hand the correction to the smoothing clamp before the window that
   * widens the clamp has been armed. */
  if (baseSnaps != NULL && csPtr->sim.bs != NULL) {
    for (i = 0; i < baseCount && i < MAX_BASES; i++) {
      (*csPtr->sim.bs).item[i].owner = baseSnaps[i].owner;
      (*csPtr->sim.bs).item[i].armour = baseSnaps[i].armour;
      (*csPtr->sim.bs).item[i].shells = baseSnaps[i].shells;
      (*csPtr->sim.bs).item[i].mines = baseSnaps[i].mines;
      /* Authoritative armour, dated by this snapshot's processed input:
       * settles the prediction rather than blindly dropping it, so a full
       * sync from just before our killing hit does not erase it. */
      clientBaseArmourArrived(csPtr, (BYTE)i, baseSnaps[i].armour,
                              hdr->lastProcessedInput);
    }
  }
  if (events != NULL) {
    for (i = 0; i < eventCount; i++) {
      if (events[i].type == EVENT_BASE_STOCK) {
        clientApplyBaseStock(csPtr, &events[i]);
      }
    }
  }

  /* Update other players via interpolation */
  csPtr->interpCtx.localPlayer = playerNum;
  for (i = 0; i < tankCount; i++) {
    BYTE pn = (BYTE)(tanks[i].playerNum & TANK_SNAPSHOT_PLAYER_MASK);

    /* Hidden stub: this slot is connected but its tank/LGM are outside our
     * viewport.  Mark the slot missing for interp and clear the players
     * struct entry so the renderer doesn't keep drawing the last in-view
     * position as a ghost. */
    if (tanks[i].playerNum & TANK_SNAPSHOT_HIDDEN_FLAG) {
      if (pn != playerNum && pn < MAX_TANKS) {
        interpMarkMissing(&csPtr->interpCtx, pn);
        if (csPtr->sim.plyrs != NULL && playersIsInUse(&csPtr->sim.plyrs, pn)) {
          playersUpdate(&csPtr->sim.plyrs, pn, 0, 0, 0, 0, 0, FALSE,
                        0, 0, 0, 0, 0);
        }
      }
      continue;
    }

    /* Update ping and client flags for all players from snapshot.
     *
     * The wire value is a raw RTT sample the server re-stamps every tick but
     * only re-measures every ~0.4s, so it is fed through the display
     * conditioner (smoothing + repaint deadband) before it reaches anything
     * player-facing — rendered raw it jitters by tens of ms. Only the
     * readout is affected: lag comp and shell projection read the raw and
     * min-over-window values on their own paths. */
    {
      uint16_t shownPing = (pn < MAX_TANKS)
                               ? pingDisplayPush(&csPtr->displayPing[pn],
                                                 tanks[i].pingMs, arrivalMs)
                               : tanks[i].pingMs;
      playersSetPing(&csPtr->sim.plyrs, pn, shownPing);
      /* Push the fresh ping into the frontend's per-slot cache too —
       * the HUD player rows read from that cache, not from the players
       * struct, and it would otherwise stay frozen at the value set by
       * the join-time frontEndSetPlayer call. */
      frontEndUpdatePlayerPing(csPtr, (playerNumbers)pn, shownPing);
    }
    {
      /* Snapshot is authoritative only for these bits — preserve any others
       * (e.g. STEAM_BUILD set once from JOIN_REQUEST, PLAYER_FLAG_BOT set at
       * bot creation) across snapshot ticks. Out-of-view (stub) tanks send
       * clientFlags=0, so bits not in this mask must be kept from the
       * existing value rather than clobbered from the wire. PLAYER_FLAG_BOT
       * must NOT go in this mask for that reason. */
      const uint8_t snapshotMask = PLAYER_FLAG_WBN_VERIFIED
                                 | PLAYER_FLAG_WBN_STEAM_LINKED
                                 | PLAYER_FLAG_SUPPORTER
                                 /* Mic status: server-broadcast per-player
                                  * state, and only for the players whose
                                  * voice reaches us. */
                                 | PLAYER_VOICE_FLAG_MASK;
      uint8_t cur = playersGetClientFlags(&csPtr->sim.plyrs, pn);
      uint8_t next = (uint8_t)((cur & ~snapshotMask) | (tanks[i].clientFlags & snapshotMask));
      playersSetClientFlags(&csPtr->sim.plyrs, pn, next);
      frontEndUpdatePlayerFlags(csPtr, (playerNumbers)pn,
                                playersGetClientType(&csPtr->sim.plyrs, pn), next);
    }
    if (tanks[i].clientFlags != 0) {
      WB_LOG_TRACE(WB_LOG_CAT_CLIENT, "[WBN] player %d clientFlags=0x%02x", pn, tanks[i].clientFlags);
    }

    if (pn == playerNum) {
      /* Own tank: first sync or reconcile */
      if (csPtr->clientState.initialized && !csPtr->clientState.hasPredictedTank && MY_TANK(csPtr) != NULL) {
        /* First snapshot — initialize predicted tank from server state */
        TURNTYPE decodedAngle = (TURNTYPE)tanks[i].angle / 256.0f;
        SPEEDTYPE decodedSpeed = (SPEEDTYPE)tanks[i].speed / 256.0f;
        tankSetWorld(&csPtr->sim, &MY_TANK(csPtr), tanks[i].worldX, tanks[i].worldY,
                     decodedAngle, FALSE);
        tankSetOnBoat(&MY_TANK(csPtr),
                      (tanks[i].tankStatus & TANK_STATUS_ON_BOAT) != 0);
        tankSetSpeed(&MY_TANK(csPtr), decodedSpeed);
        tankSetFirstLeft(&MY_TANK(csPtr), tanks[i].firstLeft);
        tankSetFirstRight(&MY_TANK(csPtr), tanks[i].firstRight);
        {
          bool destroyed = (tanks[i].tankStatus & TANK_STATUS_DESTROYED) != 0;
          tankSetArmour(&MY_TANK(csPtr), tanks[i].armour);
          tankSetDestroyed(&MY_TANK(csPtr), destroyed);
          csPtr->lastServerDestroyed = destroyed;
        }
        tankSetShells(&csPtr->sim, &MY_TANK(csPtr), tanks[i].shells);
        tankSetMines(&csPtr->sim, &MY_TANK(csPtr), tanks[i].mines);
        tankSetTrees(&csPtr->sim, &MY_TANK(csPtr), tanks[i].trees);
        tankSetGunsightLength(&MY_TANK(csPtr), tanks[i].gunsightLen);
        tankSetReload(&MY_TANK(csPtr), tanks[i].reload);
        {
          TankModifiers mods;
          mods.speed = tanks[i].modSpeedWide ? tanks[i].modSpeedWide
                                             : tanks[i].modSpeed;
          mods.accel = tanks[i].modAccel;
          mods.turn = tanks[i].modTurn;
          mods.reload = tanks[i].modReload;
          mods.dealt = tanks[i].modDealt;
          mods.taken = tanks[i].modTaken;
          tankSetModifiers(MY_TANK(csPtr), &mods);
        }
        csPtr->clientState.hasPredictedTank = TRUE;
        /* The tank just teleported onto the map from the server's chosen
         * start — a teleport snaps, so clear any stale render offset. */
        csPtr->errX = 0.0f;
        csPtr->errY = 0.0f;
        csPtr->errAngle = 0.0f;
        if (isHuman) {
          /* The local tank just became live on the map: the server's chosen
           * start has been copied into MY_TANK above, and the transport has
           * already driven map install (inline on MAP_DOWNLOAD for nolobby,
           * via the CTRL_GAME_PHASE LOBBY→RUNNING watcher for lobby) — so
           * viewport->mineView is allocated. Centre on the tank, clear the
           * per-player seen-mines tracking, and recalc the viewport. */
          BYTE count, count2;
          clientSimCenterTank(csPtr);
          for (count = 0; count < MAIN_BACK_BUFFER_SIZE_X; count++) {
            for (count2 = 0; count2 < MAIN_BACK_BUFFER_SIZE_Y; count2++) {
              (*clientSimGetMineView(csPtr))->mineItem[count][count2] = FALSE;
            }
          }
          clientSimRecalc(csPtr);
        }
      } else if (csPtr->clientState.initialized && csPtr->clientState.hasPredictedTank && MY_TANK(csPtr) != NULL) {
        /* Build a temporary tank-like state for reconciliation.
         * We use the wire snapshot data to check/correct our prediction. */
        WORLD predX, predY, servX, servY;
        TURNTYPE predAngle, servAngle;
        SPEEDTYPE decodedSpeed;
        int32_t dx, dy;

        tankGetWorld(&MY_TANK(csPtr), &predX, &predY);
        predAngle = tankGetAngle(&MY_TANK(csPtr));
        servX = tanks[i].worldX;
        servY = tanks[i].worldY;
        servAngle = (TURNTYPE)tanks[i].angle / 256.0f;
        decodedSpeed = (SPEEDTYPE)tanks[i].speed / 256.0f;

        /* Update oldest unacked based on server acknowledgment */
        csPtr->clientState.oldestUnacked = hdr->lastProcessedInput + 1;

        dx = (int32_t)predX - (int32_t)servX;
        dy = (int32_t)predY - (int32_t)servY;

        /* Compare angles in the quantized uint16 domain the wire uses
         * (angle × 256) to avoid false mismatches from float round-trip. */
        {
          bool angleMismatch = ((uint16_t)(predAngle * 256.0f) != tanks[i].angle);

          if (dx != 0 || dy != 0 || angleMismatch) {
            /* Record reconcile stats for this window. Position error in
             * pixels from the world-unit deltas (16 world units per
             * rendered pixel at base zoom); an angle-only mismatch is 0. */
            float errPx = sqrtf((float)dx * dx + (float)dy * dy) / 16.0f;
            csPtr->reconCountThisWindow++;
            csPtr->reconErrSumPx += errPx;
            if (errPx > csPtr->reconErrMaxPx) {
              csPtr->reconErrMaxPx = errPx;
            }

            /* Prediction diverged — snap to server state and replay.
             * The predicted angle is no longer restored after replay; the
             * render-only error smoothing below absorbs the sub-quantum
             * corrections that the old angle-restore band-aid hid, so the
             * honest replayed angle is kept. */
            tankSetWorld(&csPtr->sim, &MY_TANK(csPtr), servX, servY, servAngle, FALSE);
            tankSetOnBoat(&MY_TANK(csPtr),
                          (tanks[i].tankStatus & TANK_STATUS_ON_BOAT) != 0);
            tankSetSpeed(&MY_TANK(csPtr), decodedSpeed);
            tankSetFirstLeft(&MY_TANK(csPtr), tanks[i].firstLeft);
            tankSetFirstRight(&MY_TANK(csPtr), tanks[i].firstRight);
            tankSetReload(&MY_TANK(csPtr), tanks[i].reload);
            /* The replay starts from the speed the server's tank had saved
             * up towards its next move. Left at this client's newest value
             * instead, a tank slower than tank_min_move replays its moves on
             * other ticks than the server's and every snapshot shifts it a
             * tick's travel one way and then back. */
            tankSetResidualSpeed(&MY_TANK(csPtr), tanks[i].residualSpeed);

            /* Replay unacknowledged inputs (suppress sounds/side effects).
             * While the server's last CTRL_PAUSE_STATE says the whole game
             * is paused, the server drops every input, so none is replayed:
             * a replay would put the tank ahead of the server's still tank
             * by the inputs still in flight. */
            csPtr->sim.isPredicting = TRUE;
            {
              uint32_t tick;
              bool gamePaused = (csPtr->serverPauseFlags &
                                 SIM_PAUSE_FLAG_GAME) != 0;
              for (tick = csPtr->clientState.oldestUnacked;
                   !gamePaused && tick <= csPtr->clientState.newestInput; tick++) {
                uint8_t idx = tick & (CLIENT_INPUT_HISTORY_SIZE - 1);
                InputPacket *histPkt = &csPtr->clientState.history[idx];
                bool isKeysTick;
                tankButton tb = TNONE;
                bool accel, decel, left, right;

                if (histPkt->tick != tick) continue;

                /* Resolve this replayed tick against the state that applied at
                 * it: a base our own shell killed part-way through the replay
                 * stays solid for the ticks before the hit and drivable after,
                 * rather than the whole replay seeing one current answer. */
                csPtr->sim.replayTick = tick;

                isKeysTick = (tick % 2) == 1;
                accel = (histPkt->buttons & INPUT_BTN_ACCEL) != 0;
                decel = (histPkt->buttons & INPUT_BTN_DECEL) != 0;
                left  = (histPkt->buttons & INPUT_BTN_LEFT)  != 0;
                right = (histPkt->buttons & INPUT_BTN_RIGHT) != 0;
                if (accel && decel) { accel = FALSE; decel = FALSE; }
                if (left && right)  { left = FALSE;  right = FALSE; }
                if (left && accel)  tb = TLEFTACCEL;
                else if (right && accel) tb = TRIGHTACCEL;
                else if (left && decel)  tb = TLEFTDECEL;
                else if (right && decel) tb = TRIGHTDECEL;
                else if (left)  tb = TLEFT;
                else if (right) tb = TRIGHT;
                else if (accel) tb = TACCEL;
                else if (decel) tb = TDECEL;

                if (isKeysTick) {
                  BYTE bmx = tankGetMX(&MY_TANK(csPtr));
                  BYTE bmy = tankGetMY(&MY_TANK(csPtr));
                  tankTurn(&csPtr->sim, &MY_TANK(csPtr), bmx, bmy, tb);
                } else {
                  clientStateTankUpdate(&csPtr->sim, &MY_TANK(csPtr), tb, FALSE, histPkt);
                  /* Simulate fire's effect on reload during replay.
                   * tankUpdate was called with shoot=FALSE to avoid creating
                   * shells, but we must still apply the reload reset so the
                   * client doesn't think it can fire again. */
                  if ((histPkt->actions & INPUT_ACTION_FIRE) &&
                      tankGetReloadTime(&MY_TANK(csPtr)) == 0 &&
                      tankGetShells(&MY_TANK(csPtr)) > 0 &&
                      !tankIsDestroyed(&MY_TANK(csPtr))) {
                    tankSetReload(&MY_TANK(csPtr), tankReloadTicks(&csPtr->sim, MY_TANK(csPtr)));
                    tankSetShells(&csPtr->sim, &MY_TANK(csPtr), tankGetShells(&MY_TANK(csPtr)) - 1);
                  }
                }
              }
            }
            csPtr->sim.replayTick = 0;
            csPtr->sim.isPredicting = FALSE;

            /* Deposit the correction into the render-only error offset so
             * it slides instead of snapping. Read the post-replay pose
             * (after the replay loop) so the offset reflects what will
             * actually be simulated next frame; accumulate (never
             * overwrite) so back-to-back corrections compose. A correction
             * past the clamp zeroes the offset — a genuine teleport snaps. */
            {
              WORLD postX, postY;
              TURNTYPE postAngle;
              /* Use the enlarged clamp while the base-unblock window is open so
               * a >256u catch-up onto a just-drivable base tile glides instead
               * of snapping; the normal clamp applies everywhere else. */
              float posClamp = (csPtr->basePassableSmoothSnapshots > 0)
                                   ? CLIENT_ERR_POS_CLAMP_BASE_UNBLOCK
                                   : CLIENT_ERR_POS_CLAMP;
              tankGetWorld(&MY_TANK(csPtr), &postX, &postY);
              postAngle = tankGetAngle(&MY_TANK(csPtr));
              if (postX != predX || postY != predY) {
                csPtr->predCorrCount++;
                csPtr->predCorrPredX = predX;
                csPtr->predCorrPredY = predY;
                csPtr->predCorrPostX = postX;
                csPtr->predCorrPostY = postY;
              }
              clientErrSmoothAccumulate(&csPtr->errX, &csPtr->errY,
                                        &csPtr->errAngle,
                                        (float)predX - (float)postX,
                                        (float)predY - (float)postY,
                                        predAngle - postAngle,
                                        posClamp);
            }
          }
        }

        /* Detect death/respawn transitions from the server's destroyed bit
         * (not predicted state, which may already reflect the death) */
        {
          bool destroyed = (tanks[i].tankStatus & TANK_STATUS_DESTROYED) != 0;
          tankSetArmour(&MY_TANK(csPtr), tanks[i].armour);
          tankSetDestroyed(&MY_TANK(csPtr), destroyed);
          if (!csPtr->lastServerDestroyed && destroyed) {
            /* alive→dead: set death type for static screen rendering */
            tankSetLastTankDeath(&MY_TANK(csPtr), LAST_DEATH_BY_SHELL);
            tankAddDeath(&csPtr->sim, &MY_TANK(csPtr));
            /* Dying drops any item view back to the tank: the death static is
             * suppressed while watching an item, so without this you'd watch
             * the pill through your own death instead of seeing the static. */
            if (isHuman) {
              viewportSetTankView(&csPtr->viewport);
            }
            /* Death is a hard transition — drop any render offset. */
            csPtr->errX = 0.0f;
            csPtr->errY = 0.0f;
            csPtr->errAngle = 0.0f;
          }
          if (csPtr->lastServerDestroyed && !destroyed) {
            /* dead→alive: recenter view on respawn */
            csPtr->sim.inStartFind = FALSE;
            if (isHuman) {
              viewportSetTankView(&csPtr->viewport);
              clientSimCenterTank(csPtr);
            }
            /* Respawn teleports the tank — snap, don't slide. */
            csPtr->errX = 0.0f;
            csPtr->errY = 0.0f;
            csPtr->errAngle = 0.0f;
          }
          csPtr->lastServerDestroyed = destroyed;
        }

        /* Sync resources from server, then replay pending range and fire
         * inputs below, whether or not the pose needed reconciliation. */
        tankSetShells(&csPtr->sim, &MY_TANK(csPtr), tanks[i].shells);
        tankSetMines(&csPtr->sim, &MY_TANK(csPtr), tanks[i].mines);
        tankSetTrees(&csPtr->sim, &MY_TANK(csPtr), tanks[i].trees);
        tankSetGunsightLength(&MY_TANK(csPtr), tanks[i].gunsightLen);
        tankSetDeathWait(&MY_TANK(csPtr), tanks[i].deathWait);
        tankSetReload(&MY_TANK(csPtr), tanks[i].reload);
        {
          /* Every own-tank snapshot past the first lands here, whether or not
             the position check above snapped and replayed, so this and the
             first-snapshot write cover the whole stream. */
          TankModifiers mods;
          mods.speed = tanks[i].modSpeedWide ? tanks[i].modSpeedWide
                                             : tanks[i].modSpeed;
          mods.accel = tanks[i].modAccel;
          mods.turn = tanks[i].modTurn;
          mods.reload = tanks[i].modReload;
          mods.dealt = tanks[i].modDealt;
          mods.taken = tanks[i].modTaken;
          tankSetModifiers(MY_TANK(csPtr), &mods);
        }
        /* Sync boat state from server — prediction skips the boat state
         * machine (isPredicting guard in tankUpdate), so the client's
         * onBoat flag can go stale if no position mismatch triggers
         * reconciliation. Always apply the server's value. */
        tankSetOnBoat(&MY_TANK(csPtr),
                      (tanks[i].tankStatus & TANK_STATUS_ON_BOAT) != 0);

        /* Restore pending range adjustments and fire effects on top of the
         * acknowledged state. Range changes apply on both keys and game ticks;
         * fire effects only apply on game ticks. */
        {
          uint32_t tick;
          BYTE sightLen = tankGetGunsightLength(&MY_TANK(csPtr));
          for (tick = csPtr->clientState.oldestUnacked; tick <= csPtr->clientState.newestInput; tick++) {
            uint8_t idx = tick & (CLIENT_INPUT_HISTORY_SIZE - 1);
            InputPacket *histPkt = &csPtr->clientState.history[idx];
            uint8_t gsAdj;
            if (histPkt->tick != tick) continue;
            /* Replay only the range, not the auto-hide/UI side effects of
             * tankGunsightIncrease/Decrease: those already ran locally. */
            gsAdj = (histPkt->flags & INPUT_FLAG_GUNSIGHT_MASK) >> INPUT_FLAG_GUNSIGHT_SHIFT;
            if (gsAdj == 1 && sightLen < csPtr->sim.rules.gunsight_max) {
              sightLen++;
            } else if (gsAdj == 2 && sightLen > csPtr->sim.rules.gunsight_min) {
              sightLen--;
            }
            if ((tick % 2) == 1) continue; /* keys tick — no fire */
            /* Decrement reload like tankUpdate would */
            if (tankGetReloadTime(&MY_TANK(csPtr)) > 0) {
              tankSetReload(&MY_TANK(csPtr), tankGetReloadTime(&MY_TANK(csPtr)) - 1);
            }
            if ((histPkt->actions & INPUT_ACTION_FIRE) &&
                tankGetReloadTime(&MY_TANK(csPtr)) == 0 &&
                tankGetShells(&MY_TANK(csPtr)) > 0 &&
                !tankIsDestroyed(&MY_TANK(csPtr))) {
              tankSetReload(&MY_TANK(csPtr), tankReloadTicks(&csPtr->sim, MY_TANK(csPtr)));
              tankSetShells(&csPtr->sim, &MY_TANK(csPtr), tankGetShells(&MY_TANK(csPtr)) - 1);
            }
          }
          tankSetGunsightLength(&MY_TANK(csPtr), sightLen);
        }
      }
      /* Count down the base-unblock enlarged-clamp window once per local-tank
       * snapshot, regardless of whether this snapshot reconciled, so it lasts
       * a bounded number of snapshots. */
      if (csPtr->basePassableSmoothSnapshots > 0) {
        csPtr->basePassableSmoothSnapshots--;
      }
      continue;
    }

    /* Other player: feed into interpolation system */
    {
      InterpSnapshot snap;
      snap.worldX = tanks[i].worldX;
      snap.worldY = tanks[i].worldY;
      snap.angle = (TURNTYPE)tanks[i].angle / 256.0f;
      snap.speed = (SPEEDTYPE)tanks[i].speed / 256.0f;
      /* A tank in its respawn wait, or destroyed and still waiting for a
       * start, has no position worth drawing. The destroyed bit is the only
       * one of the two a non-owner can see once the wait has run out. */
      snap.onBoat = (tanks[i].tankStatus & TANK_STATUS_ON_BOAT) != 0;
      snap.alive = (tanks[i].tankStatus &
                    (TANK_STATUS_DEAD | TANK_STATUS_DESTROYED)) == 0;
      /* Tree-hidden tank whose man is still on screen: the server zeroed the
       * tank fields, so keep them out of interpolation and let the LGM below
       * ride through on its own. */
      snap.tankHidden = (tanks[i].hiddenFlags & TANK_HIDDEN_POSITION) != 0;
      snap.lgmMX = tanks[i].lgmMX;
      snap.lgmMY = tanks[i].lgmMY;
      snap.lgmPX = tanks[i].lgmPX;
      snap.lgmPY = tanks[i].lgmPY;
      snap.lgmFrame = tanks[i].lgmFrame > 0 ? tanks[i].lgmFrame - 1 : 0;
      interpUpdate(&csPtr->interpCtx, pn, &snap, hdr->serverTick, arrivalMs);

      /* Remember the square this tank was really on, and when. The hidden
       * stub above zeroes the players entry, so once a slot goes out of view
       * this is the only position left for an ally view to centre on, and
       * how long ago it was stamped is what tells that view the server has
       * stopped granting the slot's rect. */
      if (pn < MAX_TANKS) {
        csPtr->allyLastMapX[pn] = (BYTE)(tanks[i].worldX >> TANK_SHIFT_MAPSIZE);
        csPtr->allyLastMapY[pn] = (BYTE)(tanks[i].worldY >> TANK_SHIFT_MAPSIZE);
        csPtr->allySeenTick[pn] = csPtr->viewDecayTick;
      }

      /* Auto-register player if not yet known */
      if (csPtr->sim.plyrs != NULL && playersIsInUse(&csPtr->sim.plyrs, pn) == FALSE) {
        char name[FILENAME_MAX];
        sprintf(name, "Player %d", pn);
        WB_LOG_INFO(WB_LOG_CAT_CLIENT, "Auto-registering player %d from snapshot (pos=%u,%u)",
                pn, tanks[i].worldX, tanks[i].worldY);
        playersSetPlayer(csPtr, &csPtr->sim.plyrs, csPtr->myPlayerNum, pn, name, "XX",
                         0, 0, 0, 0, 0, FALSE, 0, NULL, FALSE);
      }

      /* Store speed on player struct for brain access (brain API uses * 4 scale) */
      if (csPtr->sim.plyrs != NULL) {
        (*csPtr->sim.plyrs).item[pn].speed = (uint8_t)(tanks[i].speed >> 6);
      }

      /* The display position write (interpGetPosition + playersUpdate) used
       * to happen here, once per snapshot arrival.  It now runs once per
       * render frame in clientSnapshotRenderInterp, advancing a fractional t
       * from a render clock against the prev→curr arrival timestamps stamped
       * by interpUpdate above. */
    }
  }

  /* Mark players NOT in the snapshot as missing.  With per-tick stubs the
   * server emits one entry per connected slot, so reaching here means the
   * slot is truly absent (disconnect, never-yet-seen, packet drop on first
   * snapshot).  Mask the stub flag when comparing slot indices. */
  {
    BYTE p;
    for (p = 0; p < MAX_TANKS; p++) {
      bool found = FALSE;
      if (p == playerNum) continue;
      for (i = 0; i < tankCount; i++) {
        BYTE entryPn = (BYTE)(tanks[i].playerNum & TANK_SNAPSHOT_PLAYER_MASK);
        if (entryPn == p) { found = TRUE; break; }
      }
      if (!found) {
        interpMarkMissing(&csPtr->interpCtx, p);
      }
    }
  }

  /* Store server shell snapshot data for rendering.
   * These are rendered directly to screen bullets in screenUpdate(),
   * bypassing the shells linked list (which would apply unwanted offsets).
   *
   * Humans filter out their own shells here because they're rendered via
   * the local prediction layer instead. Bots have no prediction layer
   * and rely on this snapshot for everything they shoot, so KEEP their
   * own shells — without this the brain (info.objects, BrainTest
   * shell-hitbox overlay) never sees shells fired by the bot itself. */
  if (shellSnaps != NULL) {
    int si, di = 0;
    for (si = 0; si < shellCount && di < MAX_SNAPSHOT_SHELLS; si++) {
      if (isHuman && shellSnaps[si].owner == playerNum) continue;
      csPtr->serverShellSnaps[di++] = shellSnaps[si];
    }
    csPtr->serverShellCount = di;
  }

  /* Forward-project other players' shells for human clients so incoming
   * shells render at their true present position instead of ~RTT/2 in the
   * past. Anchored to this snapshot by the local player's ping and advanced
   * per game tick until the next snapshot re-anchors. Bots keep reading the
   * raw serverShellSnaps above and get no projection layer. */
  if (isHuman) {
    clientSimRebuildProjectedShells(csPtr, csPtr->projectionPingMs);
  }

  /* Tank fireballs are spawned via EVENT_TK_EXPLOSION (handled below) and
   * simulated locally by tkExplosionUpdate — no per-tick replication. */
  (void)tkExplSnaps; (void)tkExplosionCount;

  /* Update own LGM from snapshot data */
  for (i = 0; i < tankCount; i++) {
    if (tanks[i].playerNum == playerNum && MY_LGM(csPtr) != NULL) {
      if (tanks[i].lgmFrame > 0) {
        /* LGM is out on server — lgmFrame is encoded as frame+1 (1-3),
         * so 0 means idle and >0 reliably means out */
        BYTE actualFrame = tanks[i].lgmFrame - 1;
        WORLD lgmWX = (WORLD)((tanks[i].lgmMX << 8) + (tanks[i].lgmPX << 4));
        WORLD lgmWY = (WORLD)((tanks[i].lgmMY << 8) + (tanks[i].lgmPY << 4));
        MY_LGM(csPtr)->inTank = FALSE;
        MY_LGM(csPtr)->isDead = (actualFrame == LGM_HELICOPTER_FRAME) ? TRUE : FALSE;
        MY_LGM(csPtr)->frame = actualFrame;
        lgmPutWorld(&MY_LGM(csPtr), lgmWX, lgmWY, actualFrame);
      } else {
        /* LGM is idle/in tank on server — sync client state */
        MY_LGM(csPtr)->inTank = TRUE;
        MY_LGM(csPtr)->state = LGM_STATE_IDLE;
      }
      break;
    }
  }

  /* Base snapshots were applied at the top, ahead of the tank loop. */

  /* Apply pill snapshots */
  if (pillSnaps != NULL && csPtr->sim.pb != NULL) {
    /* The map this client loaded fixes how many pills it believes in, but a
     * scenario can CREATE one mid-round (game.add_pill), so the server's count
     * runs ahead of ours. Take it: every field the wire carries for the new
     * record arrives in this same block, and until numPills covers the index
     * the pill may as well not exist — drawing, collision, the pickup probe
     * and the brains all iterate to numPills. Zero what we adopt first, since
     * reload/coolDown/justSeen are not on the wire and whatever this array
     * happened to be holding at that index is not theirs. */
    BYTE knownPills = pillsGetNumPills(&csPtr->sim.pb);
    if (pillCount > knownPills) {
      int newCount = pillCount < MAX_PILLS ? pillCount : MAX_PILLS;
      int k;
      for (k = knownPills; k < newCount; k++) {
        memset(&(*csPtr->sim.pb).item[k], 0,
               sizeof((*csPtr->sim.pb).item[k]));
      }
      pillsSetNumPills(&csPtr->sim.pb, (BYTE)newCount);
    }
    for (i = 0; i < pillCount && i < MAX_PILLS; i++) {
      /* What the pill list says about the pill's square: the two position bits
       * decide it, and the server sets them for this recipient. */
      pillsUpdatePosState(&csPtr->sim.pb, (BYTE)i,
                          pillPosCurrentFromByte(pillSnaps[i].pillFlags),
                          pillPosLeftFromByte(pillSnaps[i].pillFlags),
                          pillInTankFromByte(pillSnaps[i].pillFlags));
      /* The square is written as sent — for a pill we cannot see it is the one
       * the server has us holding, which is what the checksum is taken over.
       * The bit says whether the pill is on it now. */
      (*csPtr->sim.pb).item[i].x      = pillSnaps[i].x;
      (*csPtr->sim.pb).item[i].y      = pillSnaps[i].y;
      (*csPtr->sim.pb).item[i].owner  = pillSnaps[i].owner;
      /* Capped against this client's table, as the event path above is. */
      (*csPtr->sim.pb).item[i].armour =
          clientPillArmourToRules(csPtr, pillSnaps[i].armour);
      (*csPtr->sim.pb).item[i].inTank = pillInTankFromByte(pillSnaps[i].pillFlags) ? TRUE : FALSE;
    }
  }

  /* Store server tick for brain access */
  csPtr->lastServerTick = hdr->serverTick;

  /* Buffer brain events and apply game-event side effects (sounds,
   * explosions, kills, captures, map changes). The client transport applies
   * channel-delivered game events through the public entry point; base stock
   * is skipped here because the early pass above already applied it. */
  clientApplyGameEventsInner(csPtr, events, eventCount, playerNum, true);

  bool steamStatsUpdated = false;

  /* Player count tracking (ACH_PLAYERS_6/8/16) — human only; bots run this
   * same snapshot path and must not unlock achievements for the local user. */
  if (isHuman) {
    BYTE numPlayers = playersGetNumPlayers(&csPtr->sim.plyrs);
    if (numPlayers > csPtr->maxPlayersSeenThisGame) {
      csPtr->maxPlayersSeenThisGame = numPlayers;
      if (numPlayers >= 16) {
        steam_set_achievement("ACH_PLAYERS_16");
        steam_set_achievement("ACH_PLAYERS_8");
        steam_set_achievement("ACH_PLAYERS_6");
        steamStatsUpdated = true;
      } else if (numPlayers >= 8) {
        steam_set_achievement("ACH_PLAYERS_8");
        steam_set_achievement("ACH_PLAYERS_6");
        steamStatsUpdated = true;
      } else if (numPlayers >= 6) {
        steam_set_achievement("ACH_PLAYERS_6");
        steamStatsUpdated = true;
      }
    }
  }

  if (steamStatsUpdated) {
    steam_store_stats();
  }

  /* Check map checksum on full sync ticks — must be after EVENT_MAP_CHANGE
   * processing so the client map includes changes from this snapshot */
  if (hdr->mapChecksum != 0) {
    uint16_t clientChecksum = mapCalcChecksum(&csPtr->sim.mp, &csPtr->sim.bs, &csPtr->sim.pb);
    bool mapMatched = (clientChecksum == hdr->mapChecksum);
    if (!mapMatched) {
      WB_LOG_WARN(WB_LOG_CAT_CLIENT, "Map checksum mismatch: server=%04x client=%04x",
              hdr->mapChecksum, clientChecksum);
    }
    /* Drive map-resync recovery: the transport requests a fresh map on a
     * mismatch (debounced) and clears its backoff on a match. */
    clientSimNetReportMapChecksum(csPtr, mapMatched);
  }

  /* Invalidate tile cache after applying snapshot state (human only) */
  if (isHuman) {
    csPtr->viewport.needRecalc = TRUE;
  }

  /* Bots have no per-frame render seam to drive interpolation and rely on
   * the snapshot for other tanks' positions (the brain reads them from the
   * players struct via playersGetBrainTanksInRect).  Apply the display
   * update inline and discretely — exactly the per-arrival behaviour that
   * used to live in the tank loop above.  Human clients do this once per
   * render frame in clientSnapshotRenderInterp instead. */
  if (!isHuman) {
    clientSnapshotRenderInterp(csPtr, arrivalMs, 0.0f, /*discrete=*/true);
  }
}

/*********************************************************
*NAME:          clientApplyEntityChange
*PURPOSE:
*  Applies a CTRL_ENTITY_CHANGE to this client's own pill,
*  base or start list. An add writes the record at the
*  number the event names and marks that slot live; a remove
*  clears the live flag and keeps the slot, so the count and
*  every index above the removed one go on naming the same
*  item.
*
*  The wire index is 0 based and the three list modules
*  number from 1, so the number is one higher throughout.
*
*ARGUMENTS:
*  cs  - Pointer to the ClientSim
*  evt - The control event to apply
*********************************************************/
void clientApplyEntityChange(ClientSim *cs, const struct ControlEvent *evt) {
  BYTE num;        /* the item's number in its list */
  bool ok = FALSE;

  if (cs == NULL || evt == NULL) {
    return;
  }
  num = (BYTE)(evt->u.entityChange.index + 1);

  /* The number comes from the server, which is the only place item numbers
   * are decided, so an add writes the slot it names rather than choosing
   * one: the install functions take a number where the add functions report
   * one. A number past this list's count raises the count and leaves the
   * gap removed — the server only sends a number it has filled, so a gap is
   * the items this client has not been told about, not items it has. */
  switch (evt->u.entityChange.kind) {
  case ENTITY_KIND_PILL:
    if (cs->sim.pb == NULL) {
      break;
    }
    if (evt->u.entityChange.added) {
      pillbox item;
      memset(&item, 0, sizeof(item));
      item.x      = evt->u.entityChange.rec.pill.x;
      item.y      = evt->u.entityChange.rec.pill.y;
      item.owner  = evt->u.entityChange.rec.pill.owner;
      item.armour = evt->u.entityChange.rec.pill.armour;
      item.speed  = evt->u.entityChange.rec.pill.speed;
      item.inTank = evt->u.entityChange.rec.pill.inTank ? TRUE : FALSE;
      ok = pillsInstallItem(&cs->sim.pb, &item, num);
    } else {
      ok = pillsRemoveItem(&cs->sim.pb, num);
    }
    break;

  case ENTITY_KIND_BASE:
    if (cs->sim.bs == NULL) {
      break;
    }
    if (evt->u.entityChange.added) {
      base item;
      memset(&item, 0, sizeof(item));
      item.x      = evt->u.entityChange.rec.base.x;
      item.y      = evt->u.entityChange.rec.base.y;
      item.owner  = evt->u.entityChange.rec.base.owner;
      item.armour = evt->u.entityChange.rec.base.armour;
      item.shells = evt->u.entityChange.rec.base.shells;
      item.mines  = evt->u.entityChange.rec.base.mines;
      ok = basesInstallItem(&cs->sim.bs, &item, num);
    } else {
      ok = basesRemoveItem(&cs->sim.bs, num);
    }
    break;

  case ENTITY_KIND_START:
    if (cs->sim.ss == NULL) {
      break;
    }
    if (evt->u.entityChange.added) {
      start item;
      memset(&item, 0, sizeof(item));
      item.x   = evt->u.entityChange.rec.start.x;
      item.y   = evt->u.entityChange.rec.start.y;
      item.dir = evt->u.entityChange.rec.start.dir;
      ok = startsInstallItem(&cs->sim.ss, &item, num);
    } else {
      ok = startsRemoveItem(&cs->sim.ss, num);
    }
    break;

  default:
    break;
  }

  if (!ok) {
    WB_LOG_WARN(WB_LOG_CAT_CLIENT,
                "entity change not applied: kind=%u index=%u added=%u",
                (unsigned)evt->u.entityChange.kind,
                (unsigned)evt->u.entityChange.index,
                (unsigned)evt->u.entityChange.added);
    return;
  }

  /* The status panels are pushed, not polled: nothing else repaints the
   * entry for an item that has just left or arrived, so it is done here. A
   * removed pill reads as pillOffMap and a removed base as baseOffMap, and
   * the place of either is drawn empty. */
  if (evt->u.entityChange.kind == ENTITY_KIND_PILL) {
    frontEndStatusPillbox(cs, num, pillsGetAllianceNum(&cs->sim, &cs->sim.pb, num));
  } else if (evt->u.entityChange.kind == ENTITY_KIND_BASE) {
    frontEndStatusBase(cs, num, basesGetStatusNum(&cs->sim, num));
  }

  /* A pill or base appearing or leaving changes what the screen draws over
   * its square, the same way a revealed mine does. */
  clientSimRecalc(cs);
}

/*********************************************************
*NAME:          clientApplyEntitySync
*PURPOSE:
*  Applies a CTRL_ENTITY_SYNC to this client's own pill,
*  base and start lists. Bit i of a mask stands for index i:
*  set puts the item at that index on the map, clear takes
*  it off. Only the live flags move — the counts are the
*  ones the compressed map installed, and a bit at or above
*  a list's count names no item and is ignored.
*
*  The records are left alone too. Every index a mask can
*  reach is one the install wrote, and taking an item off
*  the map keeps its record, so an index put back on the map
*  holds the item it always held.
*
*  The wire index is 0 based and the three list modules
*  number from 1, so the number is one higher throughout.
*
*ARGUMENTS:
*  cs  - Pointer to the ClientSim
*  evt - The control event to apply
*********************************************************/
void clientApplyEntitySync(ClientSim *cs, const struct ControlEvent *evt) {
  BYTE num;   /* the item's number in its list */
  BYTE count; /* how many numbers that list has  */

  if (cs == NULL || evt == NULL) {
    return;
  }

  if (cs->sim.pb != NULL) {
    count = pillsGetNumPills(&cs->sim.pb);
    for (num = 1; num <= count; num++) {
      bool onMap = (evt->u.entitySync.pills & (1u << (num - 1))) != 0;
      pillsSetActive(&cs->sim.pb, num, onMap);
    }
  }
  if (cs->sim.bs != NULL) {
    count = basesGetNumBases(&cs->sim.bs);
    for (num = 1; num <= count; num++) {
      bool onMap = (evt->u.entitySync.bases & (1u << (num - 1))) != 0;
      basesSetActive(&cs->sim.bs, num, onMap);
    }
  }
  if (cs->sim.ss != NULL) {
    count = startsGetNumStarts(&cs->sim.ss);
    for (num = 1; num <= count; num++) {
      bool onMap = (evt->u.entitySync.starts & (1u << (num - 1))) != 0;
      startsSetActive(&cs->sim.ss, num, onMap);
    }
  }

  /* A pill or base leaving changes what the screen draws over its square,
   * the same way one leaving on a CTRL_ENTITY_CHANGE does. */
  clientSimRecalc(cs);
}

/*********************************************************
*NAME:          clientSnapshotRenderInterp
*PURPOSE:
*  Per-render-frame display update for other players' tanks.  Computes each
*  remote tank's interpolated position from a render clock against the
*  prev→curr snapshot timeline (the work that used to run once per snapshot
*  arrival inside clientApplySnapshot) and writes it to the players struct
*  via playersUpdate.  The own tank is skipped (interp never holds the local
*  player), so the listen-server host's own tank is unaffected.
*
*ARGUMENTS:
*  cs           - Pointer to the ClientSim
*  nowMs        - Render clock (ms)
*  extraDelayMs - Adaptive extra display delay beyond the 1-snapshot base
*  discrete     - When true (render clock stressed) fall back to today's
*                 discrete t=1.0 apply
*********************************************************/
void clientSnapshotRenderInterp(ClientSim *cs, uint32_t nowMs,
                                float extraDelayMs, bool discrete) {
  BYTE pn;

  if (cs == NULL || cs->sim.plyrs == NULL) {
    return;
  }

  for (pn = 0; pn < MAX_TANKS; pn++) {
    WORLD interpX, interpY;
    TURNTYPE interpAngle;
    bool interpOnBoat;
    bool drew = FALSE;

    /* Smooth render-clock interpolation when the clock is healthy; otherwise
     * (or when there's no forward buffer yet, or the player is dead/frozen)
     * fall back to the discrete apply — interpGetPosition at t=1.0, exactly
     * today's behaviour. */
    if (!discrete) {
      drew = interpGetRenderPosition(&cs->interpCtx, pn, nowMs, extraDelayMs,
                                     &interpX, &interpY, &interpAngle,
                                     &interpOnBoat);
    }
    if (!drew) {
      drew = interpGetPosition(&cs->interpCtx, pn, 1.0f, &interpX, &interpY,
                               &interpAngle, &interpOnBoat);
    }

    if (drew) {
      BYTE lgmMX = 0, lgmMY = 0, lgmPX = 0, lgmPY = 0, lgmFrame = 0;
      BYTE frame = utilGetDir(interpAngle);
      int snapX = (int)interpX;
      int snapY = (int)interpY;
      BYTE mx, my, px, py;
      /* The position is cut down to a game pixel here; on a diagonal cut it
       * on the diagonal lattice so both axes step on the same frame. */
      tankDiagonalSnap(frame, &snapX, &snapY);
      if (snapX < 0) {
        snapX = 0;
      } else if (snapX > 0xFFFF) {
        snapX = 0xFFF0;
      }
      if (snapY < 0) {
        snapY = 0;
      } else if (snapY > 0xFFFF) {
        snapY = 0xFFF0;
      }
      mx = (BYTE)(snapX >> TANK_SHIFT_MAPSIZE);
      px = (BYTE)((snapX & 0xFF) >> TANK_SHIFT_RIGHT2);
      my = (BYTE)(snapY >> TANK_SHIFT_MAPSIZE);
      py = (BYTE)((snapY & 0xFF) >> TANK_SHIFT_RIGHT2);
      interpGetLgm(&cs->interpCtx, pn, &lgmMX, &lgmMY, &lgmPX, &lgmPY,
                   &lgmFrame);
      playersUpdate(&cs->sim.plyrs, pn, mx, my, px, py, frame, interpOnBoat,
                    lgmMX, lgmMY, lgmPX, lgmPY, lgmFrame);
      /* The same position before the snap and the pixel cut, for the
       * Smooth animation mode (clientSimSetFineTankPositions). */
      playersSetFinePosition(&cs->sim.plyrs, pn, interpX, interpY);
      playersSetFineAngle(&cs->sim.plyrs, pn, (BYTE) interpAngle);
    } else if (interpHasData(&cs->interpCtx, pn) &&
               (!interpIsAlive(&cs->interpCtx, pn) ||
                interpTankHidden(&cs->interpCtx, pn))) {
      /* Dead player, or a live one whose tank the server withheld because it
       * is standing in trees: move the tank off-screen but keep the LGM
       * visible — the LGM outlives its owner tank, and a man out on the map
       * is seen on his own terms whatever his tank is doing.  (An
       * alive-but-stale player whose interp froze keeps its last drawn
       * position; we do not move it.) */
      BYTE lgmMX = 0, lgmMY = 0, lgmPX = 0, lgmPY = 0, lgmFrame = 0;
      interpGetLgm(&cs->interpCtx, pn, &lgmMX, &lgmMY, &lgmPX, &lgmPY,
                   &lgmFrame);
      playersUpdate(&cs->sim.plyrs, pn, 0, 0, 0, 0, 0, FALSE,
                    lgmMX, lgmMY, lgmPX, lgmPY, lgmFrame);
    }
  }
}
