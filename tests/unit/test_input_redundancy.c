/*
 * Input-redundancy invariants.
 *
 * Each client input rides in INPUT_REDUNDANCY_COUNT consecutive packets
 * so a short loss burst no longer starves the server's per-player input
 * queue. The client-side packing loop (buildInputPacket) is static
 * inside transport_udp_client.c, so this exercises the reachable
 * invariants instead:
 *
 *   1. the constants that size the redundancy window are consistent
 *      (count, power-of-two queue, ring big enough to hold a window),
 *   2. a fully-populated InputPacket survives the wire roundtrip and a
 *      full redundancy window fits inside one UDP datagram,
 *   3. the sim discards redundant duplicate ticks as stale rather than
 *      re-applying them, while still advancing to the newest tick,
 *   4. the UDP intake, which keeps the redundant copies of a queued input
 *      out of the queue, still admits an input numbered below the one
 *      before it,
 *   5. and a mine on that lower-numbered input is still taken up when the
 *      pair waits behind a part-filled jitter buffer until the stall wait
 *      runs out,
 *   6. a build order still reaches the queue after a burst of lost packets
 *      with the jitter buffer at its deepest: the copies the later packets
 *      carry must not fill the queue ahead of it,
 *   7. inputs waiting behind a part-filled jitter buffer are applied when
 *      the stall wait runs out, not passed by substitutes and dropped,
 *   8. a stale input with nothing to take does not hide the mine on a
 *      lower-numbered input dequeued after it,
 *   9. and a build order on an input that reuses the tick number of one
 *      already applied with fire held is still carried out.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>

#include "global.h"
#include "server_sim.h"
#include "server_sim_internal.h"     /* SERVER_INPUT_QUEUE_SIZE, internal field access */
#include "input_packet.h"
#include "netpacks.h"                /* INPUT_REDUNDANCY_COUNT, PACKET_HEADER_SIZE */
#include "transport_udp_internal.h"  /* CLIENT_INPUT_RING_SIZE, UDP_MAX_SEND, pack/unpack */
#include "game_sim.h"                /* GameSim.tanks[] */
#include "tank.h"                    /* tankSetMines / tankGetMines */
#include "lgm.h"                     /* struct lgmObj, LGM_* builder states */
#include "bolo_map.h"                /* mapGetPos */
#include "pillbox.h"                 /* pillsExistPos */
#include "bases.h"                   /* basesExistPos */
#include "mines.h"                   /* minesExistPos */
#include "client_sim.h"
#include "client_net.h"              /* clientSimNetRecordInput / SendInput */
#include "client_connect_state.h"
#include "test_harness.h"
#include "loopback_harness.h"

/* The redundancy window must fit the queue/ring it flows through. */
static int check_constants(void) {
    UT_ASSERT(INPUT_REDUNDANCY_COUNT == 8);
    UT_ASSERT(SERVER_INPUT_QUEUE_SIZE == 16);
    /* Power of two — the enqueue/consume paths mask with & (SIZE - 1). */
    UT_ASSERT((SERVER_INPUT_QUEUE_SIZE & (SERVER_INPUT_QUEUE_SIZE - 1)) == 0);
    /* The client ring must hold a full redundancy window. */
    UT_ASSERT(CLIENT_INPUT_RING_SIZE >= INPUT_REDUNDANCY_COUNT);
    return 0;
}

/* A fully-populated InputPacket survives pack/unpack, and a full window
 * of INPUT_REDUNDANCY_COUNT packets fits in one UDP datagram. */
static int check_wire_roundtrip(void) {
    InputPacket in, out;
    uint8_t buf[INPUT_PACKET_WIRE_SIZE];
    int packed;

    memset(&in, 0, sizeof(in));
    in.tick            = 0x01020304u;
    in.playerNum       = 0x11;
    in.buttons         = 0x22;
    in.actions         = 0x33;
    in.buildAction     = 0x44;
    in.buildX          = 0x55;
    in.buildY          = 0x66;
    in.flags           = 0x77;
    in.mapEventAck     = 0x1A1B1C1Du;
    in.pingMs          = 0xBEEF;
    in.viewTick        = 0x12345678u;

    packed = packInputPacket(buf, &in);
    UT_ASSERT(packed == INPUT_PACKET_WIRE_SIZE);

    memset(&out, 0, sizeof(out));
    unpackInputPacket(buf, &out);

    UT_ASSERT(out.tick == in.tick);
    UT_ASSERT(out.playerNum == in.playerNum);
    UT_ASSERT(out.buttons == in.buttons);
    UT_ASSERT(out.actions == in.actions);
    UT_ASSERT(out.buildAction == in.buildAction);
    UT_ASSERT(out.buildX == in.buildX);
    UT_ASSERT(out.buildY == in.buildY);
    UT_ASSERT(out.flags == in.flags);
    UT_ASSERT(out.mapEventAck == in.mapEventAck);
    UT_ASSERT(out.pingMs == in.pingMs);
    UT_ASSERT(out.viewTick == in.viewTick);

    /* Header + 1 count byte + a full redundancy window of packed inputs. */
    UT_ASSERT(PACKET_HEADER_SIZE + 1 + INPUT_REDUNDANCY_COUNT * packed
              <= UDP_MAX_SEND);
    return 0;
}

/* Enqueue one input tick for slot 0 the way an arriving packet would. */
static void apply_tick(ServerSim *sim, uint32_t tick) {
    InputPacket pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.tick = tick;
    pkt.playerNum = 0;
    serverSimApplyInput(sim, &pkt);
}

/* Feed overlapping redundancy windows: each frame carries two fresh
 * ticks plus a duplicate of an already-applied tick (the overlap a
 * redundant retransmit produces). serverSimTick consumes two inputs per
 * call, so the 16-deep queue never overflows. The duplicate must be
 * discarded as stale; the newest fresh tick must still be reached. */
static int check_sim_dedup(void) {
    ServerSim *sim = ut_make_running_sim("Redundant");
    uint32_t newestTick = 0;
    int iter;

    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim returned NULL");

    /* 24 frames stays well under the per-second (100 sub-tick) [netstat]
     * reset that would zero statDroppedStaleInputs mid-test. */
    for (iter = 0; iter < 24; iter++) {
        uint32_t base = (uint32_t)iter * 2;  /* last frame's newest fresh tick */
        apply_tick(sim, base);               /* stale duplicate (already applied) */
        apply_tick(sim, base + 1);           /* fresh */
        apply_tick(sim, base + 2);           /* fresh */
        newestTick = base + 2;
        serverSimTick(sim);                  /* two half-steps consume two inputs */
    }

    /* Sample now, with no draining: the two-fresh-per-frame cadence keeps
     * the stream in lockstep, so the last frame leaves lastProcessedInput
     * exactly at the newest fresh tick. Empty drain frames would not help —
     * under stall-advance an idle frame substitutes the held buttons and
     * advances lastProcessedInput past newestTick (correct, but no longer
     * equal to it). */
    UT_ASSERT_MSG(sim->lastProcessedInput[0] == newestTick,
                  "lastProcessedInput=%u expected newest=%u",
                  (unsigned)sim->lastProcessedInput[0], (unsigned)newestTick);
    UT_ASSERT_MSG(sim->statDroppedStaleInputs[0] > 0,
                  "expected redundant duplicates to be dropped as stale, got %u",
                  (unsigned)sim->statDroppedStaleInputs[0]);

    serverSimDestroy(sim);
    return 0;
}

#define OOO_CONNECT_MAX      2000  /* join + map download */
#define OOO_TANK_MAX          600  /* first tank-bearing snapshot */
#define OOO_ESTABLISH_FRAMES   20  /* fills the jitter buffer and settles it */
#define OOO_SETTLE_FRAMES      20  /* the pair's own redundancy window, and more */

static bool ooo_connected(LoopbackHarness *h, void *user) {
    (void)user;
    return clientSimGetConnectState(h->cs) == CLIENT_CONNECT_CONNECTED;
}

static bool ooo_have_tank(LoopbackHarness *h, void *user) {
    BYTE mx = 0, my = 0;
    (void)user;
    return clientSimGetMyTankMapPos(h->cs, &mx, &my) == TRUE;
}

/* One frame as a frontend sends it: the keys input goes into the redundancy
 * ring and the game input is sent, so both leave in one datagram, keys
 * first. */
static void ooo_feed_frame_build(LoopbackHarness *h, uint32_t keysTick,
                                 uint32_t gameTick, uint8_t gameActions,
                                 uint8_t buildAction, uint8_t buildX,
                                 uint8_t buildY) {
    InputPacket pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.playerNum   = clientSimGetMyPlayerNum(h->cs);
    pkt.tick        = keysTick;
    clientSimNetRecordInput(h->cs, &pkt);
    pkt.tick        = gameTick;
    pkt.actions     = gameActions;
    pkt.buildAction = buildAction;
    pkt.buildX      = buildX;
    pkt.buildY      = buildY;
    clientSimNetSendInput(h->cs, &pkt);
}

static void ooo_feed_frame(LoopbackHarness *h, uint32_t keysTick,
                           uint32_t gameTick, uint8_t gameActions) {
    ooo_feed_frame_build(h, keysTick, gameTick, gameActions, 0, 0, 0);
}

/* A client that has fallen behind with no measured ping numbers its inputs
 * off the server's last processed tick (clientBuildInputPacket), keeping a
 * keys input odd and a game input even. When that tick is odd the keys input
 * gets the number two past it and the game input after it the number one
 * past it: with 13 processed, the pair goes out as 15 then 14. Intake has to
 * queue the 14 although a newer tick is already queued. The 15 is applied
 * first, so the 14 is stale when it is dequeued, and that is where a mine or
 * build order on it is carried onto the next input. An intake that drops the
 * 14 as old loses the order.
 *
 * Over the real transport, so the datagram goes through serverHandleInput.
 * The inputs are hand-numbered: the pair is the wire sequence the client
 * produces, without having to put a client into that state. */
/* Start a loopback game for the out-of-order cases: connect, wait for the
 * tank, give it mines and establish the input stream. *t is left at the next
 * unused keys tick. Returns nonzero, with the harness stopped, on failure. */
static int ooo_start(LoopbackHarness *h, const char *name, uint32_t seed,
                     bool lockstep, ServerSim **simOut, GameSim **gsOut,
                     BYTE *slotOut, uint32_t *t) {
    ServerSim *sim;
    GameSim *gs;
    BYTE slot;
    int frame;

    UT_ASSERT_MSG(loopbackHarnessStart(h, name, /*lobbyMode*/ false,
                                       /*impairSpec*/ NULL, seed),
                  "harness start (out-of-order input) failed");
    if (lockstep) {
        loopbackHarnessUseVirtualClock(h, true);
    }
    if (loopbackHarnessPumpUntil(h, OOO_CONNECT_MAX, ooo_connected, NULL) < 0) {
        loopbackHarnessStop(h);
        UT_FAIL("client never reached CONNECTED within %d pumps", OOO_CONNECT_MAX);
    }
    if (loopbackHarnessPumpUntil(h, OOO_TANK_MAX, ooo_have_tank, NULL) < 0) {
        loopbackHarnessStop(h);
        UT_FAIL("client never got a tank within %d pumps", OOO_TANK_MAX);
    }

    sim  = h->sim;
    slot = clientSimGetMyPlayerNum(h->cs);
    gs   = serverSimGetGameSim(sim);
    if (gs == NULL || slot >= MAX_TANKS || gs->tanks[slot] == NULL) {
        loopbackHarnessStop(h);
        UT_FAIL("the server has no tank for slot %u", (unsigned)slot);
    }
    tankSetMines(gs, &gs->tanks[slot], 40);

    /* Establish the stream: keys on the odd tick, game on the even one. */
    *t = 1;
    for (frame = 0; frame < OOO_ESTABLISH_FRAMES; frame++) {
        ooo_feed_frame(h, *t, *t + 1, 0);
        *t += 2;
        loopbackHarnessPump(h);
    }
    if (sim->lastProcessedInput[slot] == 0 ||
        sim->lastActionAppliedTick[slot] != 0) {
        uint32_t lpi = sim->lastProcessedInput[slot];
        uint32_t marker = sim->lastActionAppliedTick[slot];
        loopbackHarnessStop(h);
        UT_FAIL("stream not established cleanly (lastProcessedInput %u, "
                "action marker %u)", (unsigned)lpi, (unsigned)marker);
    }
    *simOut  = sim;
    *gsOut   = gs;
    *slotOut = slot;
    return 0;
}

static int check_udp_intake_out_of_order(void) {
    LoopbackHarness h;
    ServerSim *sim;
    GameSim *gs;
    BYTE slot, minesBefore, minesAfter;
    uint32_t t = 1, mineTick, marker;
    uint8_t pending;
    int frame;

    if (ooo_start(&h, "OutOfOrder", 0x1514u, /*lockstep*/ false,
                  &sim, &gs, &slot, &t) != 0) {
        return 1;
    }

    /* The pair: the keys input numbered above the game input that follows
     * it, and the mine on the game input. */
    mineTick    = t + 1;
    minesBefore = tankGetMines(&gs->tanks[slot]);
    ooo_feed_frame(&h, t + 2, mineTick, INPUT_ACTION_LAY_MINE);
    t += 4;
    loopbackHarnessPump(&h);

    /* Carry on in order. The pair rides in the next three datagrams too, so
     * this also runs its redundant copies past the intake. */
    for (frame = 0; frame < OOO_SETTLE_FRAMES; frame++) {
        ooo_feed_frame(&h, t, t + 1, 0);
        t += 2;
        loopbackHarnessPump(&h);
    }

    marker     = sim->lastActionAppliedTick[slot];
    pending    = sim->pendingHarvestActions[slot];
    minesAfter = tankGetMines(&gs->tanks[slot]);
    loopbackHarnessStop(&h);

    /* The action marker only moves when a one-shot is executed or harvested,
     * and the mine is the only one this run commands. Still at zero, the
     * input that carried it never reached the queue. */
    UT_ASSERT_MSG(marker >= mineTick,
                  "the mine on tick %u, sent after tick %u, was never taken "
                  "up (action marker %u)", (unsigned)mineTick,
                  (unsigned)(mineTick + 1), (unsigned)marker);
    UT_ASSERT_MSG((pending & INPUT_ACTION_LAY_MINE) == 0,
                  "the harvested mine was never carried onto an input");
    /* Whether the tile lets a mine be laid is the map's business; that the
     * redundant copies did not lay a second one is this case's. */
    UT_ASSERT_MSG((BYTE)(minesBefore - minesAfter) <= 1,
                  "mine inventory dropped by more than one: %u -> %u",
                  (unsigned)minesBefore, (unsigned)minesAfter);
    return 0;
}

#define OOO_BUFFER_TARGET   5  /* jitter buffer depth the pair waits behind */
#define OOO_EMPTY_MAX      10  /* pumps for the queue to run empty */
#define OOO_WAIT_MAX       20  /* pumps for the stall wait to run out */

/* The lowest odd tick above the server's last processed one: where a client
 * numbering off that tick puts its next keys input. */
static uint32_t ooo_next_keys_tick(const ServerSim *sim, BYTE slot) {
    uint32_t lpi = sim->lastProcessedInput[slot];
    return (lpi % 2 == 0) ? lpi + 1 : lpi + 2;
}

/* Stop sending until the queue has run empty and the buffer is refilling.
 * False if it never did. */
static bool ooo_run_queue_empty(LoopbackHarness *h, const ServerSim *sim,
                                BYTE slot) {
    int i;
    for (i = 0; i < OOO_EMPTY_MAX; i++) {
        if (sim->inputQueueHead[slot] == sim->inputQueueTail[slot] &&
            !sim->inputBufferFilled[slot]) {
            return true;
        }
        loopbackHarnessPump(h);
    }
    return false;
}

/* The same pair, but arriving while the jitter buffer is refilling with a
 * target above two. The client repeats those two tick numbers until the
 * server moves on, and every repeat is a copy the intake keeps out, so the
 * queue holds the pair and nothing else, below the target, and the buffer
 * does not fill.
 *
 * The stall wait caps the fill. When the dry run reaches it the buffer opens
 * for what it holds, so no substitute passes the pair: the keys input is
 * applied, and the game input numbered below it comes off stale with its
 * mine taken up and carried onto the next game input.
 *
 * Nothing is sent after the pair until the mine shows as pending. That is
 * what shows the wait opened the buffer: with nothing else arriving it could
 * not have filled. It also keeps the pending mine where the test can see it:
 * with a game input in the same server tick the mine would be carried on and
 * gone first. */
static int check_udp_out_of_order_behind_buffer(void) {
    LoopbackHarness h;
    ServerSim *sim;
    GameSim *gs;
    BYTE slot, minesBefore, minesAfter;
    uint32_t t = 1, keysTick, mineTick, marker, lpi, k;
    uint8_t pending, depth;
    bool harvested = false;
    int i;

    if (ooo_start(&h, "OutOfOrderBuf", 0x1516u, /*lockstep*/ true,
                  &sim, &gs, &slot, &t) != 0) {
        return 1;
    }

    /* Deepen the refilling buffer as a spell of jitter would have. */
    if (!ooo_run_queue_empty(&h, sim, slot)) {
        loopbackHarnessStop(&h);
        UT_FAIL("the input queue never ran empty within %d pumps", OOO_EMPTY_MAX);
    }
    sim->jitterTarget[slot] = OOO_BUFFER_TARGET;

    /* The pair, numbered a few ticks clear of the last processed one so a
     * substitute run before the datagram is read cannot make it stale on
     * arrival. */
    keysTick    = ooo_next_keys_tick(sim, slot) + 4;
    mineTick    = keysTick - 1;
    minesBefore = tankGetMines(&gs->tanks[slot]);
    ooo_feed_frame(&h, keysTick, mineTick, INPUT_ACTION_LAY_MINE);

    /* Nothing more is sent. The pair waits behind the buffer target until
     * the stall wait runs out and the buffer opens for it. */
    for (i = 0; i < OOO_WAIT_MAX && !harvested; i++) {
        loopbackHarnessPump(&h);
        harvested =
            (sim->pendingHarvestActions[slot] & INPUT_ACTION_LAY_MINE) != 0;
    }
    lpi    = sim->lastProcessedInput[slot];
    depth  = (uint8_t)(sim->inputQueueHead[slot] - sim->inputQueueTail[slot]);
    marker = sim->lastActionAppliedTick[slot];
    if (!harvested) {
        loopbackHarnessStop(&h);
        UT_FAIL("the pair (%u then %u) was still behind the buffer after "
                "%d pumps with the stream dry: the mine on tick %u was not "
                "taken up (lastProcessedInput %u, queue depth %u, action "
                "marker %u)", (unsigned)keysTick, (unsigned)mineTick,
                OOO_WAIT_MAX, (unsigned)mineTick, (unsigned)lpi,
                (unsigned)depth, (unsigned)marker);
    }
    /* lastProcessedInput on the keys tick itself: the keys input was applied.
     * A substitute run would have gone past it. */
    if (lpi != keysTick || marker != mineTick) {
        loopbackHarnessStop(&h);
        UT_FAIL("the mine on tick %u is pending, but lastProcessedInput is "
                "%u (expected the keys tick %u) and the action marker is %u",
                (unsigned)mineTick, (unsigned)lpi, (unsigned)keysTick,
                (unsigned)marker);
    }

    /* Back to whole frames: the first game input carries the mine. The
     * pair's copies ride in these datagrams too and must not lay another. */
    for (i = 0; i < OOO_SETTLE_FRAMES; i++) {
        k = ooo_next_keys_tick(sim, slot);
        ooo_feed_frame(&h, k, k + 1, 0);
        loopbackHarnessPump(&h);
    }

    marker     = sim->lastActionAppliedTick[slot];
    pending    = sim->pendingHarvestActions[slot];
    minesAfter = tankGetMines(&gs->tanks[slot]);
    loopbackHarnessStop(&h);

    UT_ASSERT_MSG((pending & INPUT_ACTION_LAY_MINE) == 0,
                  "the harvested mine was never carried onto a game input");
    UT_ASSERT_MSG(marker > mineTick,
                  "the action marker (%u) does not show the mine from tick %u "
                  "being carried out on a later input", (unsigned)marker,
                  (unsigned)mineTick);
    UT_ASSERT_MSG((BYTE)(minesBefore - minesAfter) <= 1,
                  "mine inventory dropped by more than one: %u -> %u",
                  (unsigned)minesBefore, (unsigned)minesAfter);
    return 0;
}

#define BURST_FRAMES      18  /* frames in the loss pattern */
#define BURST_BUILD_FRAME  6  /* the frame whose game input carries the build */

/* Is this frame's datagram one the pattern loses? Three in a row, five
 * delivered, one more lost, then a clean link. */
static bool burst_frame_is_lost(int frame) {
    return frame <= 3 || frame == 9;
}

/* A burst of lost packets with the jitter buffer at its deepest, from the
 * review of the longer stall wait. Three datagrams in a row are lost. The
 * five after them each carry the eight newest inputs, so between them they
 * deliver every input the burst held and several copies of each. The third
 * of the five has a build order on its game input, and the datagram after
 * the five is lost too, which makes those three the only ones that carry the
 * order.
 *
 * The server sits out the burst without substituting (the wait is 60 ms, a
 * burst of three is what it is sized for), so when the five arrive nothing
 * of the burst has been processed and every copy is of a tick still to come.
 * An intake that queues each of them fills the 16-slot queue with copies,
 * and the input with the build order finds no room in any of its three
 * datagrams. Intake keeps copies of a queued input out, so the queue holds
 * each input once and the order gets in.
 *
 * The action marker moves only when a one-shot is executed or harvested, and
 * the build is the only one this run commands. */
static int check_udp_loss_burst_keeps_build_order(void) {
    LoopbackHarness h;
    ServerSim *sim;
    GameSim *gs;
    BYTE slot;
    uint32_t t = 1, buildTick = 0, marker;
    uint8_t pendingBuild;
    int frame;

    if (ooo_start(&h, "LossBurst", 0x1517u, /*lockstep*/ true,
                  &sim, &gs, &slot, &t) != 0) {
        return 1;
    }
    /* As deep as a spell of jitter takes the buffer, and not about to
     * shrink back during the run. */
    sim->jitterTarget[slot]      = JITTER_BUFFER_MAX;
    sim->jitterStableTicks[slot] = 0;

    for (frame = 1; frame <= BURST_FRAMES; frame++) {
        bool lost = burst_frame_is_lost(frame);
        if (lost) {
            loopbackHarnessDropNextFromClient(&h, h.cs, PACKET_INPUT, 1);
        }
        if (frame == BURST_BUILD_FRAME) {
            buildTick = t + 1;
            ooo_feed_frame_build(&h, t, buildTick, 0, /*buildAction*/ 1,
                                 tankGetMX(&gs->tanks[slot]),
                                 tankGetMY(&gs->tanks[slot]));
        } else {
            ooo_feed_frame(&h, t, t + 1, 0);
        }
        t += 2;
        loopbackHarnessPump(&h);
        if (lost && loopbackHarnessDropNextFromClientLeft(&h, h.cs) != 0) {
            loopbackHarnessStop(&h);
            UT_FAIL("the input datagram of frame %d was not dropped", frame);
        }
    }

    marker       = sim->lastActionAppliedTick[slot];
    pendingBuild = sim->pendingHarvestBuildAction[slot];
    loopbackHarnessStop(&h);

    UT_ASSERT_MSG(marker >= buildTick,
                  "the build order on tick %u never reached the server "
                  "(action marker %u): the queue was full of copies when "
                  "each of its three datagrams arrived",
                  (unsigned)buildTick, (unsigned)marker);
    UT_ASSERT_MSG(pendingBuild == 0,
                  "the harvested build order was never carried onto an input");
    return 0;
}

static int ooo_live_shells(ServerSim *sim) {
    ShellRender shells[MAX_SNAPSHOT_SHELLS];
    return serverSimGetShellSnapshot(sim, shells, MAX_SNAPSHOT_SHELLS);
}

/* Inputs the server already holds must not be passed by stall substitutes,
 * from the review of the intake copy test. The jitter buffer is at its
 * deepest and has run empty: the stream starts arriving a frame later than
 * it did. Two datagrams then land, four inputs, and the third is lost.
 *
 * With copies kept out of the queue the buffer counts inputs, not copies, so
 * four is short of the target of six and nothing is dequeued. The dry run
 * reaches the stall wait during the lost frame. Substituting there passes
 * ticks whose real inputs are sitting in the queue: they come off stale when
 * the buffer fills, and a shot tapped on one of them is never fired. The
 * buffer has to open when the wait runs out and apply what it holds.
 *
 * The first game input after the gap carries the shot, on that input only. */
static int check_udp_refill_applies_queued_inputs(void) {
    LoopbackHarness h;
    ServerSim *sim;
    GameSim *gs;
    BYTE slot;
    uint32_t t = 1, lpi0, lpi, fireTick;
    uint8_t depth;
    bool fired = false;
    int i;

    if (ooo_start(&h, "RefillStall", 0x1518u, /*lockstep*/ true,
                  &sim, &gs, &slot, &t) != 0) {
        return 1;
    }
    if (!ooo_run_queue_empty(&h, sim, slot)) {
        loopbackHarnessStop(&h);
        UT_FAIL("the input queue never ran empty within %d pumps", OOO_EMPTY_MAX);
    }
    sim->jitterTarget[slot]      = JITTER_BUFFER_MAX;
    sim->jitterStableTicks[slot] = 0;
    lpi0 = sim->lastProcessedInput[slot];
    if (lpi0 != t - 1 || ooo_live_shells(sim) != 0) {
        int live = ooo_live_shells(sim);
        loopbackHarnessStop(&h);
        UT_FAIL("the stream did not stop cleanly at tick %u "
                "(lastProcessedInput %u, %d live shells)",
                (unsigned)(t - 1), (unsigned)lpi0, live);
    }

    /* Two datagrams arrive: four inputs, the shot on the first game input. */
    fireTick = t + 1;
    ooo_feed_frame(&h, t, fireTick, INPUT_ACTION_FIRE);
    t += 2;
    loopbackHarnessPump(&h);
    ooo_feed_frame(&h, t, t + 1, 0);
    t += 2;
    loopbackHarnessPump(&h);
    lpi   = sim->lastProcessedInput[slot];
    depth = (uint8_t)(sim->inputQueueHead[slot] - sim->inputQueueTail[slot]);
    if (lpi != lpi0 || depth != 4) {
        loopbackHarnessStop(&h);
        UT_FAIL("the four inputs were not left waiting behind the buffer "
                "(lastProcessedInput %u, expected %u; queue depth %u), so "
                "nothing was tested", (unsigned)lpi, (unsigned)lpi0,
                (unsigned)depth);
    }

    /* The third is lost, and the dry run reaches the stall wait. */
    loopbackHarnessDropNextFromClient(&h, h.cs, PACKET_INPUT, 1);
    ooo_feed_frame(&h, t, t + 1, 0);
    t += 2;
    loopbackHarnessPump(&h);
    if (loopbackHarnessDropNextFromClientLeft(&h, h.cs) != 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("the third input datagram was not dropped");
    }
    fired = ooo_live_shells(sim) > 0;
    lpi   = sim->lastProcessedInput[slot];
    depth = (uint8_t)(sim->inputQueueHead[slot] - sim->inputQueueTail[slot]);

    /* A clean link from here. */
    for (i = 0; i < OOO_SETTLE_FRAMES; i++) {
        ooo_feed_frame(&h, t, t + 1, 0);
        t += 2;
        loopbackHarnessPump(&h);
        if (ooo_live_shells(sim) > 0) {
            fired = true;
        }
    }
    loopbackHarnessStop(&h);

    UT_ASSERT_MSG(fired,
                  "the shot on tick %u was never fired: stall substitutes "
                  "passed it while it sat in the queue (after the lost "
                  "frame: lastProcessedInput %u, queue depth %u)",
                  (unsigned)fireTick, (unsigned)lpi, (unsigned)depth);
    return 0;
}

/* Enqueue one input for slot 0 with a mine on it or not. */
static void apply_tick_actions(ServerSim *sim, uint32_t tick, uint8_t actions) {
    InputPacket pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.tick = tick;
    pkt.playerNum = 0;
    pkt.actions = actions;
    serverSimApplyInput(sim, &pkt);
}

/* A stale input with nothing to take must not hide an order on a lower-
 * numbered input dequeued after it. Straight into the sim's queue, with 12
 * processed: ticks 16, 15 and 14 in that order, the mine on 14. 16 is
 * applied, which leaves 15 and 14 stale. 15 comes off first and has no mine
 * or build to harvest. If it moved the action marker to its own tick, the
 * mine on 14 would read as already laid and be dropped. */
static int check_sim_stale_empty_input_keeps_order(void) {
    ServerSim *sim = ut_make_running_sim("StaleOrder");
    uint32_t t = 1;
    int frame;

    UT_ASSERT_MSG(sim != NULL, "ut_make_running_sim returned NULL");
    for (frame = 0; frame < 6; frame++) {
        apply_tick(sim, t++);
        apply_tick(sim, t++);
        serverSimTick(sim);
    }
    UT_ASSERT_MSG(sim->lastProcessedInput[0] == 12 &&
                  sim->lastActionAppliedTick[0] == 0,
                  "stream not established cleanly (lastProcessedInput %u, "
                  "action marker %u)", (unsigned)sim->lastProcessedInput[0],
                  (unsigned)sim->lastActionAppliedTick[0]);

    apply_tick(sim, 16);
    apply_tick(sim, 15);
    apply_tick_actions(sim, 14, INPUT_ACTION_LAY_MINE);
    serverSimTick(sim);
    UT_ASSERT_MSG(sim->lastProcessedInput[0] == 16,
                  "tick 16 was not applied (lastProcessedInput %u)",
                  (unsigned)sim->lastProcessedInput[0]);
    UT_ASSERT_MSG((sim->pendingHarvestActions[0] & INPUT_ACTION_LAY_MINE) != 0,
                  "the mine on stale tick 14 was dropped: stale tick 15, "
                  "dequeued ahead of it with nothing to harvest, moved the "
                  "action marker (now %u)",
                  (unsigned)sim->lastActionAppliedTick[0]);
    UT_ASSERT_MSG(sim->lastActionAppliedTick[0] == 14,
                  "the mine is pending but the action marker is %u",
                  (unsigned)sim->lastActionAppliedTick[0]);

    /* The next game input carries it. */
    apply_tick(sim, 17);
    apply_tick(sim, 18);
    serverSimTick(sim);
    UT_ASSERT_MSG((sim->pendingHarvestActions[0] & INPUT_ACTION_LAY_MINE) == 0,
                  "the harvested mine was never carried onto a game input");
    UT_ASSERT_MSG(sim->lastActionAppliedTick[0] == 18,
                  "the action marker (%u) does not show the mine carried out "
                  "on tick 18", (unsigned)sim->lastActionAppliedTick[0]);

    serverSimDestroy(sim);
    return 0;
}

#define REUSE_BUFFER_TARGET  3  /* jitter buffer depth the first pair waits behind */
#define REUSE_HARVEST_MAX   20  /* frames of keys inputs for the order to come off */

/* A forest square with no base, pillbox or mine on it and not under the
 * tank: a target the server accepts a tree-farming order for. */
static bool reuse_find_forest(GameSim *gs, BYTE slot, BYTE *ox, BYTE *oy) {
    BYTE tx = tankGetMX(&gs->tanks[slot]);
    BYTE ty = tankGetMY(&gs->tanks[slot]);
    int x, y;
    for (y = 2; y < 254; y++) {
        for (x = 2; x < 254; x++) {
            if ((BYTE)x == tx && (BYTE)y == ty) {
                continue;
            }
            if (mapGetPos(&gs->mp, (BYTE)x, (BYTE)y) == FOREST &&
                !basesExistPos(&gs->bs, (BYTE)x, (BYTE)y) &&
                !pillsExistPos(&gs->pb, (BYTE)x, (BYTE)y) &&
                !minesExistPos(&gs->mns, &gs->mp, (BYTE)x, (BYTE)y)) {
                *ox = (BYTE)x;
                *oy = (BYTE)y;
                return true;
            }
        }
    }
    return false;
}

/* A build order on a reused tick number, from the review of the intake copy
 * test. A client that has fallen behind with no measured ping numbers its
 * inputs off the server's last processed tick, so until that tick moves it
 * sends the same two numbers every frame. With fire held the first pair
 * waits behind a jitter buffer target of three. The next frame's game input
 * has the same number and a build order as well: a different input, so the
 * intake admits it, and that third entry opens the buffer.
 *
 * The fire-only input is applied first. The one with the order is stale when
 * it is dequeued, and that is where the order is taken up and carried onto
 * the next game input. A marker moved to that tick by the shot alone reads
 * the order as a copy of one already carried out, and it is dropped.
 *
 * After the pair only keys inputs are sent until the order shows as pending,
 * for the reason given at check_udp_out_of_order_behind_buffer.
 *
 * The order is to farm a forest square, one the server accepts. A pending
 * order is cleared when it is carried onto an input and also when it is
 * thrown away as no longer valid, so the pending slot going empty shows
 * nothing: the builder has to be sent out. */
static int check_udp_reused_tick_keeps_build_order(void) {
    LoopbackHarness h;
    ServerSim *sim;
    GameSim *gs;
    BYTE slot;
    BYTE fx = 0, fy = 0;
    uint32_t t = 1, lpi0, lpi, keysTick, gameTick, k;
    uint8_t depth, pendingBuild;
    bool harvested = false, sentOut = false;
    int i;

    if (ooo_start(&h, "ReusedTick", 0x1519u, /*lockstep*/ true,
                  &sim, &gs, &slot, &t) != 0) {
        return 1;
    }
    if (!reuse_find_forest(gs, slot, &fx, &fy)) {
        loopbackHarnessStop(&h);
        UT_FAIL("no plain forest square on the map to farm");
    }
    if (gs->lgmen[slot]->isDead != FALSE ||
        gs->lgmen[slot]->action != LGM_IDLE) {
        unsigned action = (unsigned)gs->lgmen[slot]->action;
        loopbackHarnessStop(&h);
        UT_FAIL("the builder is not alive and idle to begin with (action %u)",
                action);
    }
    if (!ooo_run_queue_empty(&h, sim, slot)) {
        loopbackHarnessStop(&h);
        UT_FAIL("the input queue never ran empty within %d pumps", OOO_EMPTY_MAX);
    }
    sim->jitterTarget[slot]      = REUSE_BUFFER_TARGET;
    sim->jitterStableTicks[slot] = 0;
    lpi0 = sim->lastProcessedInput[slot];

    /* The pair with fire held, then the same numbers with the order added. */
    keysTick = ooo_next_keys_tick(sim, slot);
    gameTick = keysTick + 1;
    ooo_feed_frame(&h, keysTick, gameTick, INPUT_ACTION_FIRE);
    loopbackHarnessPump(&h);
    lpi   = sim->lastProcessedInput[slot];
    depth = (uint8_t)(sim->inputQueueHead[slot] - sim->inputQueueTail[slot]);
    if (lpi != lpi0 || depth != 2) {
        loopbackHarnessStop(&h);
        UT_FAIL("the first pair (%u, %u) was not left waiting behind the "
                "buffer (lastProcessedInput %u, expected %u; queue depth %u), "
                "so nothing was tested", (unsigned)keysTick,
                (unsigned)gameTick, (unsigned)lpi, (unsigned)lpi0,
                (unsigned)depth);
    }
    ooo_feed_frame_build(&h, keysTick, gameTick, INPUT_ACTION_FIRE,
                         /*buildAction*/ 1 /* farm trees */, fx, fy);
    loopbackHarnessPump(&h);
    lpi   = sim->lastProcessedInput[slot];
    depth = (uint8_t)(sim->inputQueueHead[slot] - sim->inputQueueTail[slot]);
    if (lpi != gameTick || depth != 1) {
        loopbackHarnessStop(&h);
        UT_FAIL("the fire-only pair was not applied with the input carrying "
                "the order left queued behind it (lastProcessedInput %u, "
                "expected %u; queue depth %u), so nothing was tested",
                (unsigned)lpi, (unsigned)gameTick, (unsigned)depth);
    }

    /* Keys inputs only until the order comes off the queue. */
    for (i = 0; i < REUSE_HARVEST_MAX && !harvested; i++) {
        k = ooo_next_keys_tick(sim, slot);
        ooo_feed_frame(&h, k, k + 2, 0);
        loopbackHarnessPump(&h);
        harvested = sim->pendingHarvestBuildAction[slot] != 0;
    }
    if (!harvested) {
        uint32_t marker = sim->lastActionAppliedTick[slot];
        loopbackHarnessStop(&h);
        UT_FAIL("the build order on tick %u was dropped: the fire-only input "
                "with the same number, applied first, made it read as "
                "already carried out (action marker %u)",
                (unsigned)gameTick, (unsigned)marker);
    }

    if (gs->lgmen[slot]->action != LGM_IDLE) {
        loopbackHarnessStop(&h);
        UT_FAIL("the builder was sent out before a game input could have "
                "carried the order");
    }

    /* Back to whole frames: the first game input carries the order, and the
     * builder sets off for the forest square. */
    for (i = 0; i < OOO_SETTLE_FRAMES; i++) {
        k = ooo_next_keys_tick(sim, slot);
        ooo_feed_frame(&h, k, k + 1, 0);
        loopbackHarnessPump(&h);
        if (gs->lgmen[slot]->action == LGM_TREE_REQUEST) {
            sentOut = true;
        }
    }
    pendingBuild = sim->pendingHarvestBuildAction[slot];
    loopbackHarnessStop(&h);

    UT_ASSERT_MSG(pendingBuild == 0,
                  "the harvested build order was never carried onto a game "
                  "input");
    UT_ASSERT_MSG(sentOut,
                  "the build order was taken up but never reached the "
                  "builder: he was not sent to farm (%u,%u)",
                  (unsigned)fx, (unsigned)fy);
    return 0;
}

int run_input_redundancy(void) {
    int rc;
    if ((rc = check_constants()) != 0) return rc;
    if ((rc = check_wire_roundtrip()) != 0) return rc;
    if ((rc = check_sim_dedup()) != 0) return rc;
    if ((rc = check_udp_intake_out_of_order()) != 0) return rc;
    if ((rc = check_udp_out_of_order_behind_buffer()) != 0) return rc;
    if ((rc = check_udp_loss_burst_keeps_build_order()) != 0) return rc;
    if ((rc = check_udp_refill_applies_queued_inputs()) != 0) return rc;
    if ((rc = check_sim_stale_empty_input_keeps_order()) != 0) return rc;
    if ((rc = check_udp_reused_tick_keeps_build_order()) != 0) return rc;
    return 0;
}
