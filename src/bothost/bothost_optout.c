/*
 * A Bot Host's slots: Max bots, the offer, and the same-computer stop
 * (bothost_optout.h).
 */
#include <stdio.h>
#include <string.h>

#include "bothost_optout.h"

int botHostMaxParse(const char *text) {
    long v = 0;
    const char *p = text;
    if (p == NULL || *p == '\0') return BOT_HOST_MAX_AUTO;
    while (*p >= '0' && *p <= '9') {
        if (v < 1000) v = v * 10 + (*p - '0');
        p++;
    }
    if (p == text || *p != '\0') return BOT_HOST_MAX_AUTO;
    return v > BOT_HOST_MAX_TOP ? BOT_HOST_MAX_TOP : (int)v;
}

void botHostMaxFormat(int max, char *out, size_t outSize) {
    if (out == NULL || outSize == 0) return;
    if (max < 0) {
        snprintf(out, outSize, "Auto");
    } else {
        snprintf(out, outSize, "%d", max > BOT_HOST_MAX_TOP ? BOT_HOST_MAX_TOP
                                                            : max);
    }
}

int serverBotSlotsParse(const char *text) {
    /* The same text rule as Max bots, with no pick for "Auto". */
    int v = botHostMaxParse(text);
    if (v < 0) return SERVER_BOT_SLOTS_AUTO;
    return v > SERVER_BOT_SLOTS_TOP ? SERVER_BOT_SLOTS_TOP : v;
}

void serverBotSlotsFormat(int slots, char *out, size_t outSize) {
    if (out == NULL || outSize == 0) return;
    if (slots < 0) {
        snprintf(out, outSize, "Auto");
    } else {
        snprintf(out, outSize, "%d", slots > SERVER_BOT_SLOTS_TOP
                                         ? SERVER_BOT_SLOTS_TOP : slots);
    }
}

bool botHostMaxRunsHost(int max) {
    return max != 0;
}

int botHostMaxCeiling(int max, int capacity) {
    int c = max >= 0 ? max : capacity;
    if (c < 0) c = 0;
    return c > BOT_HOST_MAX_TOP ? BOT_HOST_MAX_TOP : c;
}

int botHostSlotsMaxDefault(int slotsMax, int slots, int cpus, bool keel) {
    int v = slotsMax;
    if (v <= 0) v = keel ? slots : (cpus - 1 > slots ? cpus - 1 : slots);
    if (v > BOT_HOST_MAX_TOP) v = BOT_HOST_MAX_TOP;
    return v < 0 ? 0 : v;
}

void botHostSlotsResolve(int slots, int slotsMax, int cpus, bool keel,
                         int *slotsOut, int *slotsMaxOut) {
    int ceiling;
    if (slots <= 0 && keel) slots = BOT_HOST_KEEL_SLOTS_DEFAULT;
    ceiling = botHostSlotsMaxDefault(slotsMax, slots > 0 ? slots : 1, cpus,
                                     keel);
    *slotsOut = slots > 0 ? slots : ceiling;
    *slotsMaxOut = ceiling;
}

int botHostMaxOffer(int ceiling, int start, bool hello) {
    if (ceiling < 0) ceiling = 0;
    if (hello) return ceiling;
    if (start < 0) start = 0;
    return start < ceiling ? start : ceiling;
}

int botHostAnnounceFree(int ceiling, int used) {
    int f = (ceiling > 0 ? ceiling : 0) - (used > 0 ? used : 0);
    return f > 0 ? f : 0;
}

int botHostReserveClamp(int pct) {
    if (pct < BOT_HOST_RESERVE_MIN) return BOT_HOST_RESERVE_MIN;
    if (pct > BOT_HOST_RESERVE_MAX) return BOT_HOST_RESERVE_MAX;
    /* To the nearest step, a half step going up. */
    pct = (pct + BOT_HOST_RESERVE_STEP / 2) / BOT_HOST_RESERVE_STEP *
          BOT_HOST_RESERVE_STEP;
    return pct > BOT_HOST_RESERVE_MAX ? BOT_HOST_RESERVE_MAX : pct;
}

int botHostReserveParse(const char *text) {
    long v = 0;
    const char *p = text;
    if (p == NULL || *p == '\0') return 0;
    while (*p >= '0' && *p <= '9') {
        if (v < 1000) v = v * 10 + (*p - '0');
        p++;
    }
    if (p == text || *p != '\0') return 0;
    return botHostReserveClamp((int)v);
}

void botHostRunJoin(BotHostRun *r) {
    if (r == NULL) return;
    memset(r, 0, sizeof(*r));
}

bool botHostRunSameServer(BotHostRun *r, uint8_t kind) {
    if (r == NULL || kind != BOT_HOST_RUN_SAME_SERVER_KIND) return false;
    if (r->sameServer) return false;
    r->sameServer = true;
    return true;
}

bool botHostRunStopped(const BotHostRun *r) {
    return r != NULL && r->sameServer;
}

int botHostRunSlots(const BotHostRun *r, int slots) {
    if (botHostRunStopped(r) || slots < 0) return 0;
    return slots;
}
