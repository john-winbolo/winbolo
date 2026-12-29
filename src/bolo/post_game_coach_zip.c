/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
*Name:          Post-Game Coach, from a .wbv
*Filename:      post_game_coach_zip.c
*Purpose:
*  Inflates the members coachRoundDerive reads out of the
*  bytes of a .wbv and hands them over. Reads the zip's
*  central directory itself and inflates with zlib, with no
*  state of its own, so it shares nothing with the viewer's
*  reader (src/logviewer/blocks.c), which may have the same
*  recording open on another thread.
*********************************************************/

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <zlib.h>

#include "post_game_coach.h"
#include "attribution_track.h"   /* ATTRIBUTION_TRACK_MEMBER */

/* A recording's members are far smaller than this; a directory that claims
 * more is not one to allocate for. */
#define COACH_ZIP_MEMBER_MAX (256u * 1024u * 1024u)

static uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8); }
static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* One member, inflated into a malloc'd buffer with a NUL after it. NULL when
 * the archive has no such member or it does not inflate. */
static uint8_t *zipMember(const uint8_t *z, size_t len, const char *name, size_t *outLen) {
    size_t eocd, p, nameLen = strlen(name);
    uint32_t count, i;

    *outLen = 0;
    if (z == NULL || len < 22) return NULL;
    /* The end-of-central-directory record, searched for from the back. */
    eocd = len - 22;
    for (;;) {
        if (le32(z + eocd) == 0x06054b50u) break;
        if (eocd == 0 || len - eocd > 22u + 65535u) return NULL;
        eocd--;
    }
    count = le16(z + eocd + 10);
    p = le32(z + eocd + 16);
    for (i = 0; i < count; i++) {
        uint32_t method, csize, usize, n, m, k, local;
        if (p + 46 > len || le32(z + p) != 0x02014b50u) return NULL;
        method = le16(z + p + 10);
        csize = le32(z + p + 20);
        usize = le32(z + p + 24);
        n = le16(z + p + 28);
        m = le16(z + p + 30);
        k = le16(z + p + 32);
        local = le32(z + p + 42);
        if (p + 46 + n > len) return NULL;
        if (n == nameLen && memcmp(z + p + 46, name, nameLen) == 0) {
            size_t data;
            uint8_t *out;
            if ((size_t)local + 30 > len || le32(z + local) != 0x04034b50u) return NULL;
            data = (size_t)local + 30 + le16(z + local + 26) + le16(z + local + 28);
            if (data + csize > len || usize > COACH_ZIP_MEMBER_MAX) return NULL;
            out = (uint8_t *)malloc((size_t)usize + 1);
            if (out == NULL) return NULL;
            if (method == 0) {
                if (csize != usize) {
                    free(out);
                    return NULL;
                }
                memcpy(out, z + data, usize);
            } else if (method == 8) {
                z_stream zs;
                int rc;
                memset(&zs, 0, sizeof(zs));
                if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
                    free(out);
                    return NULL;
                }
                zs.next_in = (Bytef *)(z + data);
                zs.avail_in = csize;
                zs.next_out = out;
                zs.avail_out = usize;
                rc = inflate(&zs, Z_FINISH);
                inflateEnd(&zs);
                if (rc != Z_STREAM_END || zs.total_out != usize) {
                    free(out);
                    return NULL;
                }
            } else {
                free(out);
                return NULL;
            }
            out[usize] = '\0';
            *outLen = usize;
            return out;
        }
        p += 46u + n + m + k;
    }
    return NULL;
}

bool coachRoundFromWbv(const uint8_t *wbv, size_t wbvLen,
                     const CoachOptions *opt, CoachRound *out) {
    size_t logLen = 0, trkLen = 0, rulesLen = 0;
    uint8_t *log = zipMember(wbv, wbvLen, "log.dat", &logLen);
    uint8_t *trk = zipMember(wbv, wbvLen, ATTRIBUTION_TRACK_MEMBER, &trkLen);
    uint8_t *rules = zipMember(wbv, wbvLen, "scripts.json", &rulesLen);
    bool ok = coachRoundDerive(log, logLen, trk, trkLen, (const char *)rules, opt, out);
    free(log);
    free(trk);
    free(rules);
    return ok;
}
