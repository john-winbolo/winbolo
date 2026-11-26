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
 *Name:          Client State
 *Filename:      client_state.h
 *Author:        John Morrison
 *Purpose:
 *  Client-side prediction and server reconciliation.
 *  Stores an input history ring buffer so unacknowledged
 *  inputs can be replayed after a server correction.
 *********************************************************/

#ifndef CLIENT_STATE_H
#define CLIENT_STATE_H

#include "global.h"
#include "input_packet.h"
#include "tank.h"
#include "bolo_map.h"
#include "bases.h"
#include "pillbox.h"
#include "shells.h"
#include "starts.h"

struct GameSim;

/* Ring buffer size — must be a power of 2 */
#define CLIENT_INPUT_HISTORY_SIZE 256

typedef struct {
    InputPacket history[CLIENT_INPUT_HISTORY_SIZE];
    uint32_t oldestUnacked;   /* Oldest tick not yet confirmed by server */
    uint32_t newestInput;     /* Most recent tick recorded */
    uint32_t serverLastProcessedInput; /* hdr->lastProcessedInput from the most
                                        * recent snapshot apply. The producer
                                        * renumbers past this when its counter
                                        * falls behind (clientBuildInputPacket),
                                        * because the server consumes tick
                                        * numbers when it substitutes for a
                                        * starved stream. Zeroed with the rest
                                        * of the connection state by
                                        * clientStateCreate; refreshed on every
                                        * snapshot. */
    uint32_t lastAppliedServerTick; /* hdr->serverTick of the most recent applied
                                     * snapshot. */
    uint32_t prevAppliedServerTick; /* hdr->serverTick of the second-newest applied
                                     * snapshot — the frame interp actually displays
                                     * (curr is one behind the newest). Stays 0 until
                                     * two snapshots have been applied. Stamped onto
                                     * outgoing inputs as viewTick for exact lag
                                     * compensation. Zeroed with the rest of the
                                     * connection state by clientStateCreate. */
    /* The part of a world unit a tank under tank_free_steering holds on
     * each axis (tankGetTravelFrac) after each input in history was
     * applied, in the same slots. No snapshot carries it, so a replay
     * starts from what this client held after the input the snapshot
     * acknowledges. Without it a replay would start the tank's travel along
     * its facing a fraction of a unit away from the server's, and the two
     * would move their odd unit on different ticks. */
    int16_t travelFracXAfter[CLIENT_INPUT_HISTORY_SIZE];
    int16_t travelFracYAfter[CLIENT_INPUT_HISTORY_SIZE];
    bool initialized;
    bool hasPredictedTank;    /* TRUE once we own a separate predicted tank */
} ClientState;

/*********************************************************
 *NAME:          clientStateCreate
 *PURPOSE:
 *  Initializes the client state for prediction.
 *
 *ARGUMENTS:
 *  cs - Pointer to ClientState to initialize
 *********************************************************/
void clientStateCreate(ClientState *cs);

/*********************************************************
 *NAME:          clientStateDestroy
 *PURPOSE:
 *  Cleans up client state.
 *
 *ARGUMENTS:
 *  cs - Pointer to ClientState to destroy
 *********************************************************/
void clientStateDestroy(ClientState *cs);

/*********************************************************
 *NAME:          clientStateRecordInput
 *PURPOSE:
 *  Records an InputPacket in the history ring buffer.
 *
 *ARGUMENTS:
 *  cs  - Pointer to ClientState
 *  pkt - The InputPacket to record
 *********************************************************/
void clientStateRecordInput(ClientState *cs, const InputPacket *pkt);

/*********************************************************
 *NAME:          clientStateTankUpdate
 *PURPOSE:
 *  Runs tankUpdate (shoot=FALSE) on the predicted tank with
 *  the auto-slowdown that pkt carries, as the server does,
 *  then restores the tank's own auto-slowdown setting.
 *  Every predicted or replayed game tick goes through here.
 *
 *ARGUMENTS:
 *  sim           - Pointer to GameSim
 *  predictedTank - Pointer to the predicted tank
 *  tb            - The tank buttons for this tick
 *  inBrain       - TRUE if a brain is running
 *  pkt           - The InputPacket being applied
 *********************************************************/
void clientStateTankUpdate(struct GameSim *sim, tank *predictedTank, tankButton tb,
                           bool inBrain, const InputPacket *pkt);

/*********************************************************
 *NAME:          clientStatePredictTick
 *PURPOSE:
 *  Applies the current input to the predicted tank using
 *  the same physics as the server (tankTurn/tankUpdate).
 *
 *ARGUMENTS:
 *  cs            - Pointer to ClientState
 *  pkt           - The InputPacket being applied
 *  predictedTank - Pointer to the predicted tank
 *  sim           - Pointer to GameSim
 *  isKeysTick    - TRUE for keys-only tick (tankTurn),
 *                  FALSE for full game tick (tankUpdate)
 *  inBrain       - TRUE if a brain is running
 *********************************************************/
void clientStatePredictTick(struct ClientSim *csim, ClientState *cs, const InputPacket *pkt,
                            tank *predictedTank, struct GameSim *sim,
                            bool isKeysTick, bool inBrain);

/*********************************************************
 *NAME:          clientStateNoteTravelFrac
 *PURPOSE:
 *  Records the part of a unit the predicted tank holds
 *  under tank_free_steering as it stands after the input
 *  with this tick was applied, predicted or replayed.
 *  Nothing is recorded for a tick history does not hold.
 *
 *NAME:          clientStateRestoreTravelFrac
 *PURPOSE:
 *  Puts the predicted tank's part of a unit back to what
 *  was recorded for this tick, before inputs after it are
 *  replayed. Leaves the tank alone when history no longer
 *  holds the tick.
 *
 *ARGUMENTS:
 *  cs            - Pointer to ClientState
 *  tick          - The input's tick
 *  predictedTank - Pointer to the predicted tank
 *********************************************************/
void clientStateNoteTravelFrac(ClientState *cs, uint32_t tick, tank *predictedTank);
void clientStateRestoreTravelFrac(const ClientState *cs, uint32_t tick, tank *predictedTank);

#endif /* CLIENT_STATE_H */
