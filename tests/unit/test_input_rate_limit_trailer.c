/*
 * The input rate limit must not cost a datagram its channel trailer.
 *
 * An input datagram is a count, up to INPUT_REDUNDANCY_COUNT inputs, and then
 * the channel layer's trailer: the client's acks and segments. The server
 * (serverHandleInput) finds the trailer by reading through the inputs, and it
 * admits at most INPUT_REDUNDANCY_COUNT inputs per client per server tick.
 * Once that allowance was used up it left the input loop, with the read
 * position still inside the inputs it had not read, and handed the rest of
 * them to the channel decoder as the trailer. The real trailer was never
 * read.
 *
 * It takes several datagrams drained in one server tick, which is what a
 * path that bunches them delivers. Here the server stands still while the
 * client sends six:
 *
 *   - a message is put on the server's control channel and one server tick
 *     sends it;
 *   - the client sends five datagrams before it has read that message, so
 *     none of them acks it, and between them they use up the allowance;
 *   - the client reads the message, and the sixth datagram's trailer carries
 *     the ack. The channel layer frames an ack once, so no other datagram
 *     has it;
 *   - one server tick drains all six.
 *
 * The server must have the ack after that tick. With the trailer read from
 * input bytes it does not, until its own resend timer brings another.
 *
 * Over the real transport, in lockstep on the harness's virtual clock, so
 * each datagram is drained by the server tick the script says.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>

#include "global.h"
#include "server_sim.h"
#include "server_sim_internal.h"   /* newestInputTick */
#include "client_sim.h"
#include "client_net.h"            /* clientSimNetRecordInput / SendInput / DrainSnapshots */
#include "client_connect_state.h"
#include "client_sim_internal.h"   /* ClientSim::transport */
#include "input_packet.h"
#include "netpacks.h"              /* INPUT_REDUNDANCY_COUNT */
#include "channel_mux.h"           /* CHANNEL_CONTROL */
#include "transport_udp.h"         /* test-only channel hooks */
#include "test_harness.h"
#include "loopback_harness.h"

#define RLT_CONNECT_MAX   2000  /* join + map download */
#define RLT_READY_MAX      600  /* first tank, server-side download complete */
#define RLT_SETTLE_FRAMES  100  /* the join's control replay drains */
#define RLT_UNACKED_FRAMES   5  /* datagrams sent before the message is read */

static bool rlt_connected(LoopbackHarness *h, void *user) {
    (void)user;
    return clientSimGetConnectState(h->cs) == CLIENT_CONNECT_CONNECTED;
}

static bool rlt_ready(LoopbackHarness *h, void *user) {
    BYTE mx = 0, my = 0;
    (void)user;
    return clientSimGetMyTankMapPos(h->cs, &mx, &my) == TRUE &&
           transportUdpServerTestDownloadComplete(
               (int)clientSimGetMyPlayerNum(h->cs));
}

/* One frame as a frontend sends it: the keys input goes into the redundancy
 * ring and the game input is sent, so both leave in one datagram. Returns
 * the next unused tick. */
static uint32_t rlt_feed_frame(LoopbackHarness *h, uint32_t tick) {
    InputPacket pkt;
    memset(&pkt, 0, sizeof(pkt));
    pkt.playerNum = clientSimGetMyPlayerNum(h->cs);
    pkt.tick      = tick;
    clientSimNetRecordInput(h->cs, &pkt);
    pkt.tick      = tick + 1;
    clientSimNetSendInput(h->cs, &pkt);
    return tick + 2;
}

int run_input_rate_limit_keeps_trailer(void) {
    LoopbackHarness h;
    Transport *ct;
    static const uint8_t kMsg[] = "rate-limit-trailer";
    uint32_t t = 1, lastTick, newest;
    uint32_t baseSrvAck = 0, baseCliExp = 0, srvAck = 0, cliExp = 0;
    int slot, i;

    UT_ASSERT_MSG(loopbackHarnessStart(&h, "RateLimit", /*lobbyMode*/ false,
                                       /*impairSpec*/ NULL, /*seed*/ 0x7A11u),
                  "harness start (rate limit trailer) failed");
    loopbackHarnessUseVirtualClock(&h, true);
    if (loopbackHarnessPumpUntil(&h, RLT_CONNECT_MAX, rlt_connected, NULL) < 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("client never reached CONNECTED within %d pumps", RLT_CONNECT_MAX);
    }
    if (loopbackHarnessPumpUntil(&h, RLT_READY_MAX, rlt_ready, NULL) < 0) {
        loopbackHarnessStop(&h);
        UT_FAIL("no tank, or the server never saw the download complete, "
                "within %d pumps", RLT_READY_MAX);
    }
    slot = (int)clientSimGetMyPlayerNum(h.cs);
    ct   = &h.cs->transport;

    /* Establish the input stream and let the join's control replay drain, so
     * the control channel is quiet when it is baselined. */
    for (i = 0; i < RLT_SETTLE_FRAMES; i++) {
        t = rlt_feed_frame(&h, t);
        loopbackHarnessPump(&h);
    }
    transportUdpServerChannelTestStats(slot, CHANNEL_CONTROL, NULL, &baseSrvAck, NULL);
    transportUdpClientChannelTestStats(ct, CHANNEL_CONTROL, &baseCliExp, NULL, NULL);

    /* The message, and the one server tick that sends it. The client's tick
     * in that pump runs first, so it has not read the message yet. The
     * payload need not decode as a control event: the client skips it and
     * still acks it. */
    if (!transportUdpServerChannelTestSend(slot, CHANNEL_CONTROL, kMsg,
                                           (uint16_t)sizeof(kMsg))) {
        loopbackHarnessStop(&h);
        UT_FAIL("test channel send rejected");
    }
    t = rlt_feed_frame(&h, t);
    loopbackHarnessPump(&h);
    transportUdpServerChannelTestStats(slot, CHANNEL_CONTROL, NULL, &srvAck, NULL);
    transportUdpClientChannelTestStats(ct, CHANNEL_CONTROL, &cliExp, NULL, NULL);
    if (cliExp != baseCliExp || srvAck != baseSrvAck) {
        loopbackHarnessStop(&h);
        UT_FAIL("the control channel moved before the script got to it "
                "(client expectedSeq %u/base %u, server ackedSeq %u/base %u), "
                "so nothing was tested", (unsigned)cliExp, (unsigned)baseCliExp,
                (unsigned)srvAck, (unsigned)baseSrvAck);
    }

    /* The server stands still. Five datagrams go out with the message still
     * unread, so none acks it. */
    for (i = 0; i < RLT_UNACKED_FRAMES; i++) {
        t = rlt_feed_frame(&h, t);
    }

    /* The client reads the message, as a frame's render pass does between
     * ticks, and the next datagram's trailer carries the ack. This read is
     * made outside a pump, so it asks for the lockstep wait itself: the
     * loopback path can still be delivering the datagram the server's tick
     * sent, and a read that came before it found nothing. */
    transportUdpClientTestExpectRx(ct, transportUdpServerWireSentCount());
    clientSimNetDrainSnapshots(h.cs);
    transportUdpClientChannelTestStats(ct, CHANNEL_CONTROL, &cliExp, NULL, NULL);
    if (cliExp == baseCliExp) {
        loopbackHarnessStop(&h);
        UT_FAIL("the client did not read the control message (expectedSeq "
                "still %u), so nothing was tested", (unsigned)cliExp);
    }
    t = rlt_feed_frame(&h, t);
    lastTick = t - 1;

    /* One server tick drains all six. */
    loopbackHarnessPump(&h);
    transportUdpServerChannelTestStats(slot, CHANNEL_CONTROL, NULL, &srvAck, NULL);
    newest = h.sim->newestInputTick[slot];
    loopbackHarnessStop(&h);

    /* The newest input sent was refused: the allowance ran out in or before
     * the datagram that carried the ack. */
    UT_ASSERT_MSG(newest < lastTick,
                  "the rate limit was not reached (newest input tick admitted "
                  "%u, last sent %u), so nothing was tested",
                  (unsigned)newest, (unsigned)lastTick);
    UT_ASSERT_MSG(srvAck > baseSrvAck,
                  "the ack in the datagram that met the rate limit was not "
                  "taken (server ackedSeq %u, base %u): its trailer was read "
                  "from the inputs left unread",
                  (unsigned)srvAck, (unsigned)baseSrvAck);
    return 0;
}
