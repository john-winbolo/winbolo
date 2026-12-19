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
*Name:          gui_message
*Filename:      gui_message.c
*Purpose:
*  Platform-independent message box abstraction.
*********************************************************/

#include <stdio.h>
#include "gui_message.h"
#include "../common/wb_log.h"

static gui_message_fn g_messageHandler = NULL;

void guiMessageSetHandler(gui_message_fn handler) {
  g_messageHandler = handler;
}

void guiMessageShow(const char *message, const char *title) {
  if (g_messageHandler != NULL) {
    g_messageHandler(message, title);
  } else {
    WB_CONSOLE_INFO(WB_LOG_CAT_CLIENT,
                    "[%s] %s", title ? title : "Message", message ? message : "");
  }
}
