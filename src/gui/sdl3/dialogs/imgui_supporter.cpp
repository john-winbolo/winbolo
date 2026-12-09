/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          imgui_supporter.cpp
 * Purpose:       The Supporter section (see imgui_supporter.h).
 *
 *   What the section says follows the rule gameFrontIsSupporter
 *   applies: signed out, this device's store purchase decides;
 *   signed in to WinBolo.net, only the account does, and a
 *   purchase on this device is attached to the account by the
 *   frame pump in gamefront.c (the first account to claim it
 *   keeps it). No text here names a store, and nothing says
 *   which stores the account bought through.
 *********************************************************/

#include <SDL3/SDL.h>

#include "imgui.h"
#include "imgui_dialog_utils.h"   /* imguiHandOnHover */
#include "imgui_supporter.h"
#include "../../../store/store.h"

extern "C" {
#include "../../gamefront.h"
#include "../../lang.h"
#include "../../../winbolonet/wbn_supporter.h"
}

/* How long the outcome of a finished purchase or restore stays under the
 * buttons once the section has shown it. */
#define SUPPORTER_RESULT_SHOW_MS 20000u

/* Supporter gold, as the WinBolo.net shield and the players panel tint it. */
static const ImVec4 kSupporterGold(1.0f, 214.0f / 255.0f, 51.0f / 255.0f, 1.0f);

/* The outcome taken from the store, kept after the store's own status is
 * cleared: a string id (0 for none) and when it was taken. */
static int    s_resultStr = 0;
static Uint64 s_resultAtMs = 0;

/* Takes a finished purchase or restore from the store, keeps the line it
 * shows, and clears the store's status. A cancel shows nothing. */
static void supporterTakeStoreResult(void) {
    StoreStatus status = storeStatus();
    StoreOp op = storeStatusOp();
    int str = 0;

    switch (status) {
    case STORE_STATUS_SUCCEEDED:
        str = (op == STORE_OP_RESTORE) ? STR_SUPPORTER_RESTORED
                                       : STR_SUPPORTER_BOUGHT;
        break;
    case STORE_STATUS_FAILED:
        str = (op == STORE_OP_RESTORE) ? STR_SUPPORTER_RESTORE_NONE
                                       : STR_SUPPORTER_BUY_FAILED;
        break;
    case STORE_STATUS_CANCELLED:
        str = 0;
        break;
    case STORE_STATUS_IDLE:
    case STORE_STATUS_IN_PROGRESS:
    default:
        return;
    }
    s_resultStr = str;
    s_resultAtMs = SDL_GetTicks();
    storeClearStatus();
}

extern "C" void imguiSupporterDrawSection(void) {
    StorePlatform platform = storePlatform();
    bool signedIn = gameFrontGetWinbolonetUse();
    bool supporter = gameFrontIsSupporter();

    if (platform == STORE_PLATFORM_NONE && !(signedIn && supporter)) {
        return;
    }

    /* Read before the buttons below can start anything, so a restore that
     * ends inside storeBeginRestore is first seen by the frame pump, which
     * attaches it to the account, and shown here on the next frame. */
    supporterTakeStoreResult();

    ImGui::SeparatorText(langGetText(STR_SUPPORTER_HEADING));

    if (supporter) {
        ImGui::PushStyleColor(ImGuiCol_Text, kSupporterGold);
        ImGui::TextWrapped("%s", langGetText(STR_SUPPORTER_THANKS));
        ImGui::PopStyleColor();
    } else {
        ImGui::TextWrapped("%s", langGetText(STR_SUPPORTER_NOT_YET));
    }

    if (platform != STORE_PLATFORM_NONE) {
        bool busy = (storeStatus() == STORE_STATUS_IN_PROGRESS);
        /* Offered whenever this store has not sold the item to this player,
         * even to an account that is already a Supporter through a purchase
         * made elsewhere: buying again here is allowed. */
        bool showBuy = storeCanBuy() && !storeSupporterOwned();
        bool showRestore = storeCanRestore();

        if (busy) ImGui::BeginDisabled();
        if (showBuy) {
            const char *price = storePriceText();
            char label[192];
            if (price != NULL && price[0] != '\0') {
                MessageArgs args = {};
                SDL_strlcpy(args.string1, price, sizeof(args.string1));
                SDL_snprintf(label, sizeof(label), "%s##supporterBuy",
                             langGetTextFmt(STR_SUPPORTER_BUY_PRICE_FMT, &args));
            } else {
                /* With no price the purchase happens on the store's own page,
                 * which is all storeBeginPurchase opens on such a store. */
                SDL_snprintf(label, sizeof(label), "%s##supporterBuy",
                             langGetText(platform == STORE_PLATFORM_STEAM
                                             ? STR_SUPPORTER_OPEN_STORE
                                             : STR_SUPPORTER_BUY));
            }
            if (ImGui::Button(label)) {
                if (storeBeginPurchase()) s_resultStr = 0;
            }
            imguiHandOnHover();
        }
        if (showRestore) {
            if (showBuy) ImGui::SameLine();
            char label[128];
            SDL_snprintf(label, sizeof(label), "%s##supporterRestore",
                         langGetText(STR_SUPPORTER_RESTORE));
            if (ImGui::Button(label)) {
                if (storeBeginRestore()) s_resultStr = 0;
            }
            imguiHandOnHover();
        }
        if (busy) ImGui::EndDisabled();

        if (busy) {
            ImGui::TextDisabled("%s",
                langGetText(storeStatusOp() == STORE_OP_RESTORE
                                ? STR_SUPPORTER_RESTORING
                                : STR_SUPPORTER_BUYING));
        } else if (s_resultStr != 0) {
            if (SDL_GetTicks() - s_resultAtMs < SUPPORTER_RESULT_SHOW_MS) {
                ImGui::TextWrapped("%s", langGetText(s_resultStr));
            } else {
                s_resultStr = 0;
            }
        }
    }

    if (signedIn) {
        bool inFlight = false;
        WbnClaimResult claim = gameFrontGetSupporterClaimResult(&inFlight);
        if (inFlight) {
            ImGui::TextDisabled("%s", langGetText(STR_SUPPORTER_ATTACHING));
        } else if (claim == WBN_CLAIM_CLAIMED_BY_OTHER && !supporter) {
            ImGui::TextWrapped("%s", langGetText(STR_SUPPORTER_OTHER_ACCOUNT));
        }
    }
}
