/*
 * A pillbox change whose update is lost on the wire, seen from a connected
 * client over the real loopback transport.
 *
 * A pillbox change goes to a client once, on the best-effort
 * EVENT_PILL_UPDATE. When that datagram is lost, what puts the client right
 * is the pill list its snapshots carry every PILL_LIST_INTERVAL. Before the
 * list went out that often it came with the full sync alone, and the client
 * showed the pillbox as it had been for up to FULL_SYNC_INTERVAL.
 *
 * A pillbox the client holds as alive is killed on the server just after a
 * full sync, so the next one is a whole interval away, and the snapshots that
 * follow are dropped before the client reads them. The update is in one of
 * them: the client still has the pillbox alive when the last has gone. It
 * then has to have the pillbox dead within one list interval, with the slot's
 * full-sync clock where it was, so no full sync is what told it.
 *
 * On the harness's virtual clock, which runs the pump in lockstep: one
 * snapshot reaches the client per pump, so the pumps counted here are the
 * same on every run.
 *
 * run_loopback_pill_list_recovers_lost_update
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "global.h"
#include "client_sim.h"
#include "client_net.h"    /* clientSimGetConnectState */
#include "client_connect_state.h"
#include "game_sim.h"
#include "server_sim.h"            /* PILL_LIST_INTERVAL, FULL_SYNC_INTERVAL */
#include "server_sim_internal.h"   /* lastFullSyncTick, tick */
#include "pillbox.h"
#include "threads.h"
#include "transport_udp.h"         /* PACKET_STATE_SNAPSHOT */
#include "test_harness.h"
#include "loopback_harness.h"

#define CONNECT_MAX 2000   /* join + map download                          */
#define SETTLE_MAX   200   /* a few running ticks after the download        */
#define ALIVE_MAX    600   /* the client agreeing the pillbox is alive      */
#define SYNC_MAX     700   /* reaching the far side of a periodic full sync */

#define PL_PILL   0        /* the pillbox killed, as an index               */
#define PL_DROPS  10       /* snapshots lost, 200 ms of them                */

/* Pumps the client is given once snapshots arrive again. A pump is one frame
 * of two sim ticks, so a list is at most PILL_LIST_INTERVAL / 2 pumps away;
 * one more for the snapshot to cross, and one spare. */
#define PL_LIST_PUMPS (PILL_LIST_INTERVAL / 2 + 2)

static bool pl_pred_connected(LoopbackHarness *h, void *user) {
    (void)user;
    return clientSimGetConnectState(h->cs) == CLIENT_CONNECT_CONNECTED;
}

/* The armour the client holds for the pillbox, or -1 with no pillbox there. */
static int plClientArmour(LoopbackHarness *h) {
    GameSim *cl = clientSimGetGameSim(h->cs);

    if (cl == NULL || cl->pb == NULL ||
        pillsGetNumPills(&cl->pb) <= PL_PILL) {
        return -1;
    }
    return (int)(*cl->pb).item[PL_PILL].armour;
}

static bool pl_pred_client_armour(LoopbackHarness *h, void *user) {
    return plClientArmour(h) == *(int *)user;
}

/* True just after a periodic full sync went out, so the next one is a whole
 * interval away. */
static bool pl_pred_just_synced(LoopbackHarness *h, void *user) {
    BYTE slot = *(BYTE *)user;
    return h->sim->lastFullSyncTick[slot] != 0 &&
           h->sim->tick - h->sim->lastFullSyncTick[slot] <= 3;
}

int run_loopback_pill_list_recovers_lost_update(void) {
    LoopbackHarness h;
    BYTE slot;
    uint32_t syncAt;
    int alive;
    int dead = 0;
    int left;
    int seen;
    int at;
    int i;

    memset(&h, 0, sizeof(h));
    UT_ASSERT_MSG(loopbackHarnessStart(&h, "PillWatcher", false, NULL, 40763),
                  "loopback start failed");
    loopbackHarnessUseVirtualClock(&h, true);

    at = loopbackHarnessPumpUntil(&h, CONNECT_MAX, pl_pred_connected, NULL);
    if (at <= 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the client never connected");
    }
    loopbackHarnessPumpUntil(&h, SETTLE_MAX, NULL, NULL);
    slot = clientSimGetMyPlayerNum(h.cs);
    if (slot >= MAX_TANKS) {
        loopbackHarnessStop(&h);
        UT_FAIL("the client holds no slot");
    }

    /* The pillbox at full armour on both ends. Under the server's mutex, as
       the harness's own start does: the server's tick runs on this thread,
       but its recv thread does not. */
    threadsWaitForMutex();
    if (h.sim->sim.pb == NULL || pillsGetNumPills(&h.sim->sim.pb) <= PL_PILL) {
        threadsReleaseMutex();
        loopbackHarnessStop(&h);
        UT_FAIL("the server's map has no pillbox %d", PL_PILL);
    }
    alive = (int)h.sim->sim.rules.pill_max_armour;
    (*h.sim->sim.pb).item[PL_PILL].armour = (BYTE)alive;
    threadsReleaseMutex();
    if (alive <= 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the rules give a pillbox no armour");
    }
    at = loopbackHarnessPumpUntil(&h, ALIVE_MAX, pl_pred_client_armour, &alive);
    if (at <= 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the client never had pillbox %d at armour %d", PL_PILL, alive);
    }

    /* Open the window on the far side of a full sync. */
    at = loopbackHarnessPumpUntil(&h, SYNC_MAX, pl_pred_just_synced, &slot);
    if (at <= 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("no periodic full sync went out in %d pumps", SYNC_MAX);
    }
    syncAt = h.sim->lastFullSyncTick[slot];

    /* Kill the pillbox and lose the snapshots that follow. */
    threadsWaitForMutex();
    (*h.sim->sim.pb).item[PL_PILL].armour = 0;
    threadsReleaseMutex();
    loopbackHarnessDropNextToClient(&h, h.cs, PACKET_STATE_SNAPSHOT, PL_DROPS);
    for (i = 0; i < 4 * PL_DROPS &&
                loopbackHarnessDropNextLeft(&h, h.cs) > 0; i++) {
        loopbackHarnessPump(&h);
    }
    left = loopbackHarnessDropNextLeft(&h, h.cs);
    if (left > 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("%d of the %d snapshots were never there to drop", left,
                PL_DROPS);
    }
    /* The update went with them: it is sent once, and nothing else the client
       was allowed to read has said the pillbox is dead. */
    seen = plClientArmour(&h);
    if (seen != alive) {
        loopbackHarnessStop(&h);
        UT_FAIL("the client has pillbox %d at armour %d with every snapshot "
                "since the kill dropped; the update was not lost, so nothing "
                "below is tested", PL_PILL, seen);
    }

    /* Snapshots arrive again, and the next pill list has to put it right. */
    at = loopbackHarnessPumpUntil(&h, PL_LIST_PUMPS, pl_pred_client_armour,
                                  &dead);
    seen = plClientArmour(&h);
    if (at <= 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the client still has pillbox %d at armour %d, %d pumps after "
                "snapshots came back; a pill list is due every %d ticks",
                PL_PILL, seen, PL_LIST_PUMPS, PILL_LIST_INTERVAL);
    }
    if (h.sim->lastFullSyncTick[slot] != syncAt) {
        uint32_t clock = h.sim->lastFullSyncTick[slot];
        loopbackHarnessStop(&h);
        UT_FAIL("a full sync landed in the window (its clock reads %u and the "
                "window opened at %u), so the pill list is not what told the "
                "client", (unsigned)clock, (unsigned)syncAt);
    }

    loopbackHarnessStop(&h);
    return 0;
}
