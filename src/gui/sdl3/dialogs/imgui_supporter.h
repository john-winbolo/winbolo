/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*********************************************************
 * Name:          imgui_supporter.h
 * Purpose:       The Supporter section: whether the player
 *                is a Supporter, buying the Supporter item
 *                and restoring it through the store this
 *                build sells through (store.h), and what
 *                became of attaching a purchase to the
 *                signed-in WinBolo.net account. Drawn inline
 *                in whatever ImGui window is current; the
 *                Settings dialog's General panel hosts it.
 *********************************************************/

#ifndef IMGUI_SUPPORTER_H
#define IMGUI_SUPPORTER_H

#ifdef __cplusplus
extern "C" {
#endif

/* Draws the section, or nothing on a build that sells through no store
 * when the player is not a Supporter through a signed-in account. */
void imguiSupporterDrawSection(void);

#ifdef __cplusplus
}
#endif

#endif /* IMGUI_SUPPORTER_H */
