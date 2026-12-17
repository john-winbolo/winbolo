/*
 * Tests for the round trip a brain is told (info.ping_ms).
 *
 * A Bot Host sets ClientSim::brainPingMs every think from its bot
 * connection's measured ping (clientSimGetNetPing, the smoothed value the
 * ping display shows; bothost_main.c hostThinkJob). brain_data.c copies it
 * into BrainInfo.ping_ms, and brainCorePushInfo pushes it as info.ping_ms
 * only when it is above 0.
 *
 *   bot_host_brain_ping_push:
 *     a new ClientSim starts with brainPingMs 0 and a net ping of 0 (no
 *     PONG yet). ping_ms 0 leaves info.ping_ms unset; 137 pushes 137; a
 *     later value follows the push.
 *
 *   bot_host_brain_ping_measured:
 *     a real client connection over the loopback harness, with 50 ms of
 *     delay on each leg (a 100 ms round trip) on the harness's virtual
 *     clock. The connection measures its ping; copying it into
 *     brainPingMs as hostThinkJob does gives info.ping_ms the same value
 *     through brainDataMakeInfo, near the 100 ms round trip.
 */

#include <string.h>

#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>

#include "global.h"
#include "test_harness.h"
#include "brain.h"
#include "braincore.h"
#include "client_sim.h"
#include "client_net.h"
#include "client_sim_internal.h"
#include "brain_data.h"
#include "loopback_harness.h"

#include <stdio.h>
#include <stdlib.h>

/* Push info and read info.ping_ms. *isNil is set when the field is unset.
 * Leaves the stack as it was. */
static lua_Integer bhp_push_and_read(lua_State *L, const BrainInfo *info,
                                     int *isNil) {
    lua_Integer v;
    brainCorePushInfo(L, info);
    lua_getfield(L, -1, "ping_ms");
    *isNil = lua_isnil(L, -1);
    v = lua_tointeger(L, -1);
    lua_pop(L, 2);
    return v;
}

int run_bot_host_brain_ping_push(void) {
    static BrainInfo info;
    int isNil = 0;
    lua_State *L;
    ClientSim *cs = clientSimAlloc();

    UT_ASSERT_MSG(cs != NULL, "clientSimAlloc returned NULL");
    clientSimCreate(cs);
    UT_ASSERT_MSG(cs->brainPingMs == 0, "new ClientSim brainPingMs = %u",
                  (unsigned)cs->brainPingMs);
    UT_ASSERT_MSG(clientSimGetNetPing(cs) == 0,
                  "net ping before any PONG = %u",
                  (unsigned)clientSimGetNetPing(cs));
    clientSimDestroy(cs);

    L = luaL_newstate();
    UT_ASSERT_MSG(L != NULL, "luaL_newstate failed");
    luaL_openlibs(L);
    memset(&info, 0, sizeof(info));

    (void)bhp_push_and_read(L, &info, &isNil);
    UT_ASSERT_MSG(isNil, "ping_ms 0 was pushed");

    info.ping_ms = 137;
    UT_ASSERT_MSG(bhp_push_and_read(L, &info, &isNil) == 137 && !isNil,
                  "ping_ms 137 was not pushed");

    info.ping_ms = 240;
    UT_ASSERT_MSG(bhp_push_and_read(L, &info, &isNil) == 240,
                  "ping_ms did not follow the push");

    UT_ASSERT_MSG(lua_gettop(L) == 0, "stack not balanced: %d", lua_gettop(L));
    lua_close(L);
    return 0;
}

/* brainDataMakeInfo allocates the variable-length members; free them as
 * test_brain_removed_items.c does. */
static void bhp_free_info(BrainInfo *bi) {
    free(bi->allies);
    free(bi->player_bots);
    free(bi->base);
    free(bi->pillview);
    free(bi->viewdata);
    free(bi->events);
    if (bi->message != NULL) {
        free(bi->message->receivers);
        free(bi->message->message);
        free(bi->message);
    }
}

/* Stop once the smoothed ping has settled near the link's round trip. */
static bool bhp_ping_settled(LoopbackHarness *h, void *user) {
    (void)user;
    return h->cs != NULL && clientSimGetNetPing(h->cs) >= 90;
}

int run_bot_host_brain_ping_measured(void) {
    LoopbackHarness h;
    static BrainInfo bi;
    uint16_t ping;

    memset(&h, 0, sizeof(h));
    UT_ASSERT_MSG(loopbackHarnessStart(&h, "PingBot", false,
                                       "delay=50,jitter=0", 4242),
                  "loopback start failed");
    loopbackHarnessUseVirtualClock(&h, true);
    /* 1500 pumps = 30 s of the virtual clock: many pings. */
    loopbackHarnessPumpUntil(&h, 1500, bhp_ping_settled, NULL);
    UT_ASSERT_MSG(h.cs != NULL, "the harness produced no client");

    ping = clientSimGetNetPing(h.cs);
    UT_ASSERT_MSG(ping >= 90 && ping <= 160,
                  "measured ping %u ms, wanted near the 100 ms round trip",
                  (unsigned)ping);

    /* What hostThinkJob does before each think. */
    h.cs->brainPingMs = clientSimGetNetPing(h.cs);
    memset(&bi, 0, sizeof(bi));
    brainDataMakeInfo(h.cs, &bi, true, aiNone);
    printf("  BRAIN ping_ms=%u (net ping %u ms, link 50+50 ms)\n",
           (unsigned)bi.ping_ms, (unsigned)ping);
    UT_ASSERT_MSG(bi.ping_ms == ping, "info ping_ms %u, net ping %u",
                  (unsigned)bi.ping_ms, (unsigned)ping);
    bhp_free_info(&bi);

    loopbackHarnessStop(&h);
    return 0;
}
