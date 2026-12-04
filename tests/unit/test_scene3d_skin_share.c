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
 * One Scene3dSkin for every view of a skin
 * (scene3d_skin_share.c): views given the same key hold
 * one skin, read through the provider the first gave; the
 * others' contexts are handed back at once; the built-in
 * models are one skin whatever the key; key 0 with a
 * provider is a skin of its own; the last let go of is
 * kept until another skin's share is made; and a skin
 * hands its provider's context back when it is done with
 * it (Scene3dSkinProvider.drop).
 *********************************************************/

#include <stdlib.h>
#include <string.h>

#include "test_harness.h"
#include "scene3d/scene3d_mesh.h"
#include "scene3d/scene3d_skin.h"
#include "scene3d/scene3d_skin_share.h"

/* A provider context that counts the times it is asked for a file and the
 * times it is handed back. */
typedef struct ShareCtx {
    int fetched;
    int dropped;
} ShareCtx;

static bool shareFetch(void *ctx, const char *name, uint8_t **data,
                       size_t *size) {
    (void)name;
    (void)data;
    (void)size;
    ((ShareCtx *)ctx)->fetched++;
    return false;
}

static void shareDrop(void *ctx) {
    ((ShareCtx *)ctx)->dropped++;
}

static Scene3dSkinProvider providerOf(ShareCtx *ctx) {
    Scene3dSkinProvider p;
    memset(&p, 0, sizeof(p));
    p.fetch = shareFetch;
    p.drop = shareDrop;
    p.ctx = ctx;
    return p;
}

/* Views given the same key share a skin made with the first provider, and
 * the later ones' contexts are dropped at once; another key is another
 * skin; key 0 is a skin of its own each time; no provider is the built-in
 * models' one skin whatever the key. */
int run_scene3d_skin_share_keys(void) {
    ShareCtx first, second, third, own;
    Scene3dSkinProvider p;
    Scene3dSkinShare *a = NULL, *b = NULL, *c = NULL, *d = NULL;
    Scene3dSkinShare *e = NULL, *f = NULL;
    Scene3dMesh m;
    int rc = 0;

    scene3dSkinShareForgetKept();
    memset(&first, 0, sizeof(first));
    memset(&second, 0, sizeof(second));
    memset(&third, 0, sizeof(third));
    memset(&own, 0, sizeof(own));
    scene3dMeshInit(&m);

    p = providerOf(&first);
    a = scene3dSkinShareHold(41, &p);
    p = providerOf(&second);
    b = scene3dSkinShareHold(41, &p);
    UT_CHECK(a != NULL && a == b);
    UT_CHECK(scene3dSkinShareSkin(a) == scene3dSkinShareSkin(b));
    UT_CHECK(scene3dSkinShareHolders(a) == 2);
    UT_CHECK(first.dropped == 0 && second.dropped == 1);
    /* Files are read through the first provider. */
    UT_CHECK(scene3dSkinBuild(scene3dSkinShareSkin(b), &m, SCENE3D_MODEL_TANK,
                              0, NULL) == SCENE3D_SKIN_BUILT_IN);
    UT_CHECK(first.fetched > 0 && second.fetched == 0);

    p = providerOf(&third);
    c = scene3dSkinShareHold(42, &p);
    UT_CHECK(c != NULL && c != a);
    UT_CHECK(scene3dSkinShareSkin(c) != scene3dSkinShareSkin(a));
    UT_CHECK(third.dropped == 0);

    p = providerOf(&own);
    d = scene3dSkinShareHold(0, &p);
    UT_CHECK(d != NULL && d != a && d != c);
    UT_CHECK(scene3dSkinHasProvider(scene3dSkinShareSkin(d)));

    e = scene3dSkinShareHold(0, NULL);
    f = scene3dSkinShareHold(7, NULL);
    UT_CHECK(e != NULL && e == f);
    UT_CHECK(!scene3dSkinHasProvider(scene3dSkinShareSkin(e)));
    UT_CHECK(e != a && e != c && e != d);

    /* A share of its own goes with its holder, handing its ctx back. */
    scene3dSkinShareLetGo(d);
    d = NULL;
    UT_CHECK(own.dropped == 1);

done:
    scene3dMeshFree(&m);
    scene3dSkinShareLetGo(a);
    scene3dSkinShareLetGo(b);
    scene3dSkinShareLetGo(c);
    scene3dSkinShareLetGo(d);
    scene3dSkinShareLetGo(e);
    scene3dSkinShareLetGo(f);
    scene3dSkinShareForgetKept();
    return rc;
}

/* The share let go of last is kept with no holders and taken again as it
 * was; a share of another key made later lets it go, handing its ctx back;
 * the built-in models' share is not kept; scene3dSkinShareForgetKept lets
 * the kept one go. */
int run_scene3d_skin_share_kept(void) {
    ShareCtx first, again, other;
    Scene3dSkinProvider p;
    Scene3dSkinShare *a = NULL, *b = NULL, *c = NULL, *e = NULL;
    Scene3dSkin *skin;
    int count;
    int rc = 0;

    scene3dSkinShareForgetKept();
    count = scene3dSkinShareCount();
    memset(&first, 0, sizeof(first));
    memset(&again, 0, sizeof(again));
    memset(&other, 0, sizeof(other));

    p = providerOf(&first);
    a = scene3dSkinShareHold(51, &p);
    UT_CHECK(a != NULL);
    skin = scene3dSkinShareSkin(a);
    scene3dSkinShareLetGo(a);
    a = NULL;
    /* Kept: still listed, its ctx not handed back. */
    UT_CHECK(scene3dSkinShareCount() == count + 1);
    UT_CHECK(first.dropped == 0);

    /* Taken again as it was, the new ctx not wanted. */
    p = providerOf(&again);
    a = scene3dSkinShareHold(51, &p);
    UT_CHECK(a != NULL && scene3dSkinShareSkin(a) == skin);
    UT_CHECK(scene3dSkinShareHolders(a) == 1);
    UT_CHECK(again.dropped == 1 && first.dropped == 0);
    scene3dSkinShareLetGo(a);
    a = NULL;

    /* Another skin's share lets the kept one go. */
    p = providerOf(&other);
    b = scene3dSkinShareHold(52, &p);
    UT_CHECK(b != NULL);
    UT_CHECK(first.dropped == 1);
    UT_CHECK(scene3dSkinShareCount() == count + 1);

    /* The built-in models' share is not kept, and leaves a kept one be. */
    scene3dSkinShareLetGo(b);
    b = NULL;
    e = scene3dSkinShareHold(0, NULL);
    UT_CHECK(e != NULL);
    scene3dSkinShareLetGo(e);
    e = NULL;
    UT_CHECK(other.dropped == 0);
    UT_CHECK(scene3dSkinShareCount() == count + 1);

    scene3dSkinShareForgetKept();
    UT_CHECK(other.dropped == 1);
    UT_CHECK(scene3dSkinShareCount() == count);

    /* Two holders: kept only once both have let go. */
    memset(&first, 0, sizeof(first));
    memset(&again, 0, sizeof(again));
    p = providerOf(&first);
    a = scene3dSkinShareHold(53, &p);
    p = providerOf(&again);
    c = scene3dSkinShareHold(53, &p);
    scene3dSkinShareLetGo(a);
    a = NULL;
    UT_CHECK(scene3dSkinShareHolders(c) == 1);
    scene3dSkinShareForgetKept();
    UT_CHECK(first.dropped == 0);
    scene3dSkinShareLetGo(c);
    c = NULL;
    scene3dSkinShareForgetKept();
    UT_CHECK(first.dropped == 1);

done:
    scene3dSkinShareLetGo(a);
    scene3dSkinShareLetGo(b);
    scene3dSkinShareLetGo(c);
    scene3dSkinShareLetGo(e);
    scene3dSkinShareForgetKept();
    return rc;
}

/* A brief share (a skin previewed in Settings): making it leaves both a
 * held share and a kept one as they are; a view given its key holds the same
 * skin; it goes with its last holder, handing its ctx back, and is never
 * kept; and the game's skin, kept or held, is there afterwards as it was,
 * taken again without its provider being asked for anything new. */
int run_scene3d_skin_share_brief(void) {
    ShareCtx game, gameAgain, preview, view;
    Scene3dSkinProvider p;
    Scene3dSkinShare *held = NULL, *brief = NULL, *byKey = NULL;
    Scene3dSkinShare *kept = NULL;
    Scene3dSkin *gameSkin;
    int count;
    int rc = 0;

    scene3dSkinShareForgetKept();
    count = scene3dSkinShareCount();
    memset(&game, 0, sizeof(game));
    memset(&gameAgain, 0, sizeof(gameAgain));
    memset(&preview, 0, sizeof(preview));
    memset(&view, 0, sizeof(view));

    /* The game holds its skin while a preview of another comes and goes. */
    p = providerOf(&game);
    held = scene3dSkinShareHold(61, &p);
    UT_CHECK(held != NULL);
    gameSkin = scene3dSkinShareSkin(held);
    p = providerOf(&preview);
    brief = scene3dSkinShareHoldBrief(62, &p);
    UT_CHECK(brief != NULL && brief != held);
    UT_CHECK(scene3dSkinShareCount() == count + 2);
    /* The view the preview draws with is given the key and holds it too;
       its own ctx is not wanted. */
    p = providerOf(&view);
    byKey = scene3dSkinShareHold(62, &p);
    UT_CHECK(byKey == brief);
    UT_CHECK(scene3dSkinShareHolders(brief) == 2);
    UT_CHECK(view.dropped == 1 && preview.dropped == 0);
    scene3dSkinShareLetGo(brief);
    brief = NULL;
    UT_CHECK(preview.dropped == 0);
    /* Its last holder goes: so does it, never kept. */
    scene3dSkinShareLetGo(byKey);
    byKey = NULL;
    UT_CHECK(preview.dropped == 1);
    UT_CHECK(scene3dSkinShareCount() == count + 1);
    UT_CHECK(scene3dSkinShareHolders(held) == 1);
    UT_CHECK(game.dropped == 0);

    /* The game's skin kept with no holder, as when the 3D view is off: a
       brief share made and let go of leaves it kept. */
    scene3dSkinShareLetGo(held);
    held = NULL;
    memset(&preview, 0, sizeof(preview));
    p = providerOf(&preview);
    brief = scene3dSkinShareHoldBrief(63, &p);
    UT_CHECK(brief != NULL);
    UT_CHECK(game.dropped == 0);
    scene3dSkinShareLetGo(brief);
    brief = NULL;
    UT_CHECK(preview.dropped == 1);
    UT_CHECK(game.dropped == 0);
    UT_CHECK(scene3dSkinShareCount() == count + 1);
    p = providerOf(&gameAgain);
    kept = scene3dSkinShareHold(61, &p);
    UT_CHECK(kept != NULL && scene3dSkinShareSkin(kept) == gameSkin);
    UT_CHECK(gameAgain.dropped == 1 && game.dropped == 0);

done:
    scene3dSkinShareLetGo(held);
    scene3dSkinShareLetGo(brief);
    scene3dSkinShareLetGo(byKey);
    scene3dSkinShareLetGo(kept);
    scene3dSkinShareForgetKept();
    return rc;
}

/* A skin hands its provider's ctx back when another provider is set and
 * when it is destroyed, and a provider with nothing to read from has its
 * ctx handed back at once. */
int run_scene3d_skin_provider_drop(void) {
    ShareCtx one, two, none;
    Scene3dSkinProvider p;
    Scene3dSkin *s = NULL;
    int rc = 0;

    memset(&one, 0, sizeof(one));
    memset(&two, 0, sizeof(two));
    memset(&none, 0, sizeof(none));
    s = scene3dSkinCreate();
    UT_CHECK(s != NULL);
    p = providerOf(&one);
    scene3dSkinSetProvider(s, &p);
    UT_CHECK(one.dropped == 0);
    p = providerOf(&two);
    scene3dSkinSetProvider(s, &p);
    UT_CHECK(one.dropped == 1 && two.dropped == 0);
    p = providerOf(&none);
    p.fetch = NULL;
    scene3dSkinSetProvider(s, &p);
    UT_CHECK(two.dropped == 1 && none.dropped == 1);
    UT_CHECK(!scene3dSkinHasProvider(s));
    p = providerOf(&one);
    scene3dSkinSetProvider(s, &p);
    scene3dSkinDestroy(s);
    s = NULL;
    UT_CHECK(one.dropped == 2);

done:
    scene3dSkinDestroy(s);
    return rc;
}
