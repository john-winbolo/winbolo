/*
 * platform_dialogs.c - Cross-platform file dialogs
 *
 * Copyright (c) 1998-2026 John Morrison.
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * Windows implementation uses Win32 common dialogs.
 * Other platforms can use SDL dialogs or zenity/kdialog.
 */

#include "platform_dialogs.h"
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <limits.h>
#include <wchar.h>
#include "../lv_utf8_path.h"
#endif
#include <SDL3/SDL.h>
#include "../../gui/sdl3/native_dialog.h"

static int g_initialized = 0;

/* The viewer's window: the dialogs are owned by it, and it is looked after
   while they are open (native_dialog.h). NULL until the viewer has one; the
   focused window is used then. */
static SDL_Window *g_dialog_window = NULL;

int lv_platform_dialogs_init(void) {
    g_initialized = 1;
    return 1;
}

void lv_platform_dialogs_shutdown(void) {
    g_initialized = 0;
    g_dialog_window = NULL;
}

void lv_platform_dialogs_set_window(void *window) {
    g_dialog_window = (SDL_Window *)window;
}

#ifdef _WIN32

/* The window a dialog is owned by, as Windows knows it. An owned dialog
   stays in front of its window, full screen or not. */
static HWND dlg_owner(SDL_Window *window) {
    if (window == NULL) return NULL;
    return (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(window),
                                        SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
}

/* The dialogs are the UTF-16 ones (GetOpenFileNameW, GetSaveFileNameW): the
 * text that goes in is UTF-8 and the path that comes back is UTF-8, so a
 * name with a letter outside the system's code page is shown right and
 * comes back whole. The caller opens the path with lvFopenUtf8. */

/* Text for a dialog as UTF-16. It is UTF-8; text that is not good UTF-8 (a
 * map's name out of an old log can be in any code page) is read in the
 * system's code page, as the dialogs read all text before. False, with out
 * empty, for no text and for text that does not go in. */
static int dlg_to_wide(const char *text, WCHAR *out, size_t out_count) {
    if (out == NULL || out_count == 0) return 0;
    out[0] = L'\0';
    if (text == NULL) return 0;
    if (lvUtf8ToWide(text, out, out_count)) return 1;
    if (out_count <= (size_t)INT_MAX &&
        MultiByteToWideChar(CP_ACP, 0, text, -1, out, (int)out_count) > 0) {
        return 1;
    }
    out[0] = L'\0';
    return 0;
}

/* The filter of a Windows dialog: "Name\0*.ext\0\0". False when the two do
 * not go in; the dialog then shows every file. */
static int build_filter_string(WCHAR *filter, size_t filter_count,
                               const char *name, const char *ext) {
    size_t name_len;
    if (filter_count < 4) return 0;
    memset(filter, 0, filter_count * sizeof(WCHAR));
    /* Room is kept for the two ends after the extension. */
    if (!dlg_to_wide(name, filter, filter_count - 3)) return 0;
    name_len = wcslen(filter);
    if (!dlg_to_wide(ext, filter + name_len + 1, filter_count - name_len - 2)) {
        memset(filter, 0, filter_count * sizeof(WCHAR));
        return 0;
    }
    return 1;
}

/* The open dialog (save 0) or the save dialog. */
static int win_file_dialog(int save,
                           const char *title,
                           const char *filter_name,
                           const char *filter_ext,
                           const char *default_ext,
                           const char *default_name,
                           char *out_path,
                           size_t out_size,
                           const char *initial_dir) {
    OPENFILENAMEW ofn;
    WCHAR filter[256];
    WCHAR wtitle[256];
    WCHAR wext[32];
    WCHAR wdir[LV_UTF8_PATH_WIDE_MAX];
    WCHAR wpath[LV_UTF8_PATH_WIDE_MAX];
    BOOL chosen;
    SDL_Window *window;
    NativeDialogScope scope;

    if (!g_initialized) return PLATFORM_DIALOG_ERROR;
    if (out_path == NULL || out_size == 0) return PLATFORM_DIALOG_ERROR;

    window = g_dialog_window ? g_dialog_window : nativeDialogFocusWindow();
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = dlg_owner(window);
    ofn.hInstance = NULL;

    ofn.lpstrFilter = build_filter_string(filter, sizeof(filter) / sizeof(filter[0]),
                                          filter_name, filter_ext) ? filter : NULL;
    ofn.lpstrCustomFilter = NULL;
    ofn.nFilterIndex = 1;

    /* The name offered. One that does not go in is not offered. The caller
       can offer it in the buffer the path comes back in (Save Map does):
       it is read here, before that buffer is written. */
    if (!save || !dlg_to_wide(default_name, wpath, LV_UTF8_PATH_WIDE_MAX)) {
        wpath[0] = L'\0';
    }
    ofn.lpstrFile = wpath;
    ofn.nMaxFile = LV_UTF8_PATH_WIDE_MAX;

    ofn.lpstrFileTitle = NULL;
    ofn.nMaxFileTitle = 0;
    ofn.lpstrInitialDir = dlg_to_wide(initial_dir, wdir, LV_UTF8_PATH_WIDE_MAX) ? wdir : NULL;
    ofn.lpstrTitle = dlg_to_wide(title, wtitle, sizeof(wtitle) / sizeof(wtitle[0]))
                         ? wtitle : NULL;
    ofn.lpstrDefExt = dlg_to_wide(default_ext, wext, sizeof(wext) / sizeof(wext[0]))
                          ? wext : NULL;
    scope = nativeDialogBegin(window, save ? "save file" : "open file");
    if (save) {
        ofn.Flags = OFN_HIDEREADONLY | OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
        chosen = GetSaveFileNameW(&ofn);
    } else {
        ofn.Flags = OFN_HIDEREADONLY | OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
        chosen = GetOpenFileNameW(&ofn);
    }
    nativeDialogEnd(&scope);
    if (!chosen) {
        out_path[0] = '\0';
        return PLATFORM_DIALOG_CANCEL;
    }
    wpath[LV_UTF8_PATH_WIDE_MAX - 1] = L'\0';
    if (!lvWideToUtf8(wpath, out_path, out_size)) {
        /* The path does not go in the caller's buffer. Part of a path is
           the path of another file, so none is given. */
        return PLATFORM_DIALOG_ERROR;
    }
    return PLATFORM_DIALOG_OK;
}

int lv_platform_dialog_open_file(const char* title,
                              const char* filter_name,
                              const char* filter_ext,
                              const char* default_ext,
                              char* out_path,
                              size_t out_size,
                              const char* initial_dir) {
    return win_file_dialog(0, title, filter_name, filter_ext, default_ext, NULL,
                           out_path, out_size, initial_dir);
}

int lv_platform_dialog_save_file(const char* title,
                              const char* filter_name,
                              const char* filter_ext,
                              const char* default_ext,
                              const char* default_name,
                              char* out_path,
                              size_t out_size,
                              const char* initial_dir) {
    return win_file_dialog(1, title, filter_name, filter_ext, default_ext, default_name,
                           out_path, out_size, initial_dir);
}

/* MessageBoxA owned by the viewer's window, looked after while it is up. */
static int win_message_box(const char *title, const char *message, UINT type) {
    SDL_Window *window = g_dialog_window ? g_dialog_window : nativeDialogFocusWindow();
    NativeDialogScope scope = nativeDialogBegin(window, "message box");
    int result = MessageBoxA(dlg_owner(window), message, title, type);
    nativeDialogEnd(&scope);
    return result;
}

int lv_platform_dialog_message(const char* title, const char* message) {
    win_message_box(title, message, MB_OK | MB_ICONINFORMATION);
    return 1;
}

int lv_platform_dialog_error(const char* title, const char* message) {
    win_message_box(title, message, MB_OK | MB_ICONERROR);
    return 1;
}

int lv_platform_dialog_question(const char* title, const char* message) {
    int result = win_message_box(title, message, MB_YESNO | MB_ICONQUESTION);
    if (result == IDYES) return 1;
    if (result == IDNO) return 0;
    return -1;
}

#else /* Non-Windows platforms */

#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include "../lv_shell_quote.h"

/* Try to run a command via popen and read one line of output.
 * Returns 1 if a non-empty line was read, 0 otherwise. The command is a
 * dialog of its own (zenity, kdialog, osascript), looked after like the
 * others while it is up. */
static int run_popen_dialog(const char *cmd, char *out_path, size_t out_size) {
    NativeDialogScope scope = nativeDialogBegin(g_dialog_window, "file dialog program");
    FILE *f = popen(cmd, "r");
    if (!f) {
        nativeDialogEnd(&scope);
        return 0;
    }
    char *r = fgets(out_path, (int)out_size, f);
    int status = pclose(f);
    nativeDialogEnd(&scope);
    if (!r || status != 0) {
        out_path[0] = '\0';
        return 0;
    }
    /* Strip trailing newline */
    size_t len = strlen(out_path);
    if (len > 0 && out_path[len - 1] == '\n') out_path[len - 1] = '\0';
    return out_path[0] != '\0';
}

/* Check if a command is available on PATH */
static int command_exists(const char *cmd) {
    char buf[256];
    snprintf(buf, sizeof(buf), "command -v %s >/dev/null 2>&1", cmd);
    return system(buf) == 0;
}

/* The command builders below put each piece of text into the command
 * through lvShellQuote (and, for osascript, lvAppleScriptQuote first), so
 * that a name such as O'Brien, or one holding $(...) or a backquote, is
 * only text to the shell. Each gives false when the command does not fit
 * in the buffer; the caller then does not run it. */

/* Quoted text: a piece of up to LV_DIALOG_TEXT_MAX bytes can grow four
 * times (each ' becomes '\''), plus the quotes. */
#define LV_DIALOG_TEXT_MAX 1024
#define LV_DIALOG_QUOTED_MAX (LV_DIALOG_TEXT_MAX * 4 + 3)
#define LV_DIALOG_CMD_MAX (LV_DIALOG_QUOTED_MAX * 3 + 256)

static int fits(int written, size_t buf_size) {
    return written >= 0 && (size_t)written < buf_size;
}

/* Build a zenity open-file command */
static int build_zenity_open_cmd(char *buf, size_t buf_size,
                                 const char *title, const char *filter_ext) {
    char qtitle[LV_DIALOG_QUOTED_MAX], qfilter[LV_DIALOG_QUOTED_MAX];
    if (!lvShellQuote(qtitle, sizeof(qtitle), title) ||
        !lvShellQuote(qfilter, sizeof(qfilter), filter_ext)) return 0;
    /* filter_ext comes in as "*.WBV" — zenity wants the bare pattern */
    return fits(snprintf(buf, buf_size,
                         "zenity --file-selection --title=%s --file-filter=%s 2>/dev/null",
                         qtitle, qfilter), buf_size);
}

/* Build a zenity save-file command */
static int build_zenity_save_cmd(char *buf, size_t buf_size,
                                 const char *title, const char *default_name) {
    char qtitle[LV_DIALOG_QUOTED_MAX], qname[LV_DIALOG_QUOTED_MAX];
    if (!lvShellQuote(qtitle, sizeof(qtitle), title)) return 0;
    if (default_name && default_name[0]) {
        if (!lvShellQuote(qname, sizeof(qname), default_name)) return 0;
        return fits(snprintf(buf, buf_size,
                             "zenity --file-selection --save --confirm-overwrite"
                             " --title=%s --filename=%s 2>/dev/null",
                             qtitle, qname), buf_size);
    }
    return fits(snprintf(buf, buf_size,
                         "zenity --file-selection --save --confirm-overwrite"
                         " --title=%s 2>/dev/null",
                         qtitle), buf_size);
}

/* Build a kdialog open-file command */
static int build_kdialog_open_cmd(char *buf, size_t buf_size,
                                  const char *title, const char *filter_ext) {
    char qtitle[LV_DIALOG_QUOTED_MAX], qfilter[LV_DIALOG_QUOTED_MAX];
    if (!lvShellQuote(qtitle, sizeof(qtitle), title) ||
        !lvShellQuote(qfilter, sizeof(qfilter), filter_ext)) return 0;
    return fits(snprintf(buf, buf_size,
                         "kdialog --getopenfilename . %s --title %s 2>/dev/null",
                         qfilter, qtitle), buf_size);
}

/* Build a kdialog save-file command */
static int build_kdialog_save_cmd(char *buf, size_t buf_size,
                                  const char *title, const char *filter_ext,
                                  const char *default_name) {
    char qtitle[LV_DIALOG_QUOTED_MAX], qfilter[LV_DIALOG_QUOTED_MAX];
    char qname[LV_DIALOG_QUOTED_MAX];
    if (!lvShellQuote(qtitle, sizeof(qtitle), title) ||
        !lvShellQuote(qfilter, sizeof(qfilter), filter_ext)) return 0;
    if (default_name && default_name[0]) {
        /* The name is kdialog's start path, an argument of its own: a name
           that starts with '-' would be read as an option. */
        if (!lvShellQuoteFileArg(qname, sizeof(qname), default_name)) return 0;
        return fits(snprintf(buf, buf_size,
                             "kdialog --getsavefilename %s %s --title %s 2>/dev/null",
                             qname, qfilter, qtitle), buf_size);
    }
    return fits(snprintf(buf, buf_size,
                         "kdialog --getsavefilename . %s --title %s 2>/dev/null",
                         qfilter, qtitle), buf_size);
}

#ifdef __APPLE__
/* Strip "*.ext" glob prefix and lowercase — osascript wants bare extension e.g. "wbv" */
static void strip_glob_ext(const char *filter_ext, char *out, size_t size) {
    const char *p = filter_ext;
    while (*p == '*' || *p == '.') p++;
    size_t i = 0;
    while (*p && i < size - 1) {
        out[i++] = (char)tolower((unsigned char)*p++);
    }
    out[i] = '\0';
}

/* Run an AppleScript: the script is one shell word after -e. */
static int build_osascript_cmd(char *buf, size_t buf_size, const char *script) {
    char qscript[LV_DIALOG_QUOTED_MAX * 2];
    if (!lvShellQuote(qscript, sizeof(qscript), script)) return 0;
    return fits(snprintf(buf, buf_size, "osascript -e %s 2>/dev/null", qscript),
                buf_size);
}

static int build_osascript_open_cmd(char *buf, size_t buf_size,
                                    const char *title, const char *filter_ext) {
    char ext[32];
    char aext[LV_DIALOG_QUOTED_MAX], atitle[LV_DIALOG_QUOTED_MAX];
    char script[LV_DIALOG_QUOTED_MAX * 2];
    strip_glob_ext(filter_ext, ext, sizeof(ext));
    if (!lvAppleScriptQuote(aext, sizeof(aext), ext) ||
        !lvAppleScriptQuote(atitle, sizeof(atitle), title)) return 0;
    if (!fits(snprintf(script, sizeof(script),
                       "POSIX path of (choose file of type {%s} with prompt %s)",
                       aext, atitle), sizeof(script))) return 0;
    return build_osascript_cmd(buf, buf_size, script);
}

static int build_osascript_save_cmd(char *buf, size_t buf_size,
                                    const char *title, const char *default_name) {
    char atitle[LV_DIALOG_QUOTED_MAX], aname[LV_DIALOG_QUOTED_MAX];
    char script[LV_DIALOG_QUOTED_MAX * 2];
    if (!lvAppleScriptQuote(atitle, sizeof(atitle), title)) return 0;
    if (default_name && default_name[0]) {
        if (!lvAppleScriptQuote(aname, sizeof(aname), default_name)) return 0;
        if (!fits(snprintf(script, sizeof(script),
                           "POSIX path of (choose file name default name %s with prompt %s)",
                           aname, atitle), sizeof(script))) return 0;
    } else {
        if (!fits(snprintf(script, sizeof(script),
                           "POSIX path of (choose file name with prompt %s)",
                           atitle), sizeof(script))) return 0;
    }
    return build_osascript_cmd(buf, buf_size, script);
}
#endif /* __APPLE__ */

/* SDL3 async dialog fallback */
typedef struct {
    char *out_path;
    size_t out_size;
    int result;
    volatile int done;
} DialogState;

static void SDLCALL open_file_callback(void *userdata,
                                       const char * const *filelist,
                                       int filter_index) {
    (void)filter_index;
    DialogState *state = (DialogState *)userdata;
    if (filelist && filelist[0]) {
        strncpy(state->out_path, filelist[0], state->out_size - 1);
        state->out_path[state->out_size - 1] = '\0';
        state->result = PLATFORM_DIALOG_OK;
    } else {
        state->out_path[0] = '\0';
        state->result = PLATFORM_DIALOG_CANCEL;
    }
    state->done = 1;
}

static void SDLCALL save_file_callback(void *userdata,
                                       const char * const *filelist,
                                       int filter_index) {
    (void)filter_index;
    DialogState *state = (DialogState *)userdata;
    if (filelist && filelist[0]) {
        strncpy(state->out_path, filelist[0], state->out_size - 1);
        state->out_path[state->out_size - 1] = '\0';
        state->result = PLATFORM_DIALOG_OK;
    } else {
        state->out_path[0] = '\0';
        state->result = PLATFORM_DIALOG_CANCEL;
    }
    state->done = 1;
}

static int sdl_open_file(const char *filter_name, const char *filter_ext,
                         char *out_path, size_t out_size) {
    DialogState state = { out_path, out_size, PLATFORM_DIALOG_CANCEL, 0 };
    SDL_DialogFileFilter filters[] = {
        { filter_name, filter_ext },
        { NULL, NULL }
    };
    nativeDialogShowOpenFile(open_file_callback, &state, g_dialog_window, filters, 1, NULL, false);
    while (!state.done) {
        SDL_Event e;
        SDL_WaitEventTimeout(&e, 100);
    }
    return state.result;
}

static int sdl_save_file(const char *filter_name, const char *filter_ext,
                         char *out_path, size_t out_size) {
    DialogState state = { out_path, out_size, PLATFORM_DIALOG_CANCEL, 0 };
    SDL_DialogFileFilter filters[] = {
        { filter_name, filter_ext },
        { NULL, NULL }
    };
    nativeDialogShowSaveFile(save_file_callback, &state, g_dialog_window, filters, 1, NULL);
    while (!state.done) {
        SDL_Event e;
        SDL_WaitEventTimeout(&e, 100);
    }
    return state.result;
}

int lv_platform_dialog_open_file(const char* title,
                              const char* filter_name,
                              const char* filter_ext,
                              const char* default_ext,
                              char* out_path,
                              size_t out_size,
                              const char* initial_dir) {
    (void)default_ext; (void)initial_dir;
    if (!g_initialized) return PLATFORM_DIALOG_ERROR;

    static char cmd[LV_DIALOG_CMD_MAX];

#ifdef __APPLE__
    if (build_osascript_open_cmd(cmd, sizeof(cmd), title, filter_ext) &&
        run_popen_dialog(cmd, out_path, out_size))
        return PLATFORM_DIALOG_OK;
    return PLATFORM_DIALOG_CANCEL;
#else
    if (command_exists("zenity")) {
        if (build_zenity_open_cmd(cmd, sizeof(cmd), title, filter_ext) &&
            run_popen_dialog(cmd, out_path, out_size))
            return PLATFORM_DIALOG_OK;
        /* zenity ran but user cancelled */
        return PLATFORM_DIALOG_CANCEL;
    }

    if (command_exists("kdialog")) {
        if (build_kdialog_open_cmd(cmd, sizeof(cmd), title, filter_ext) &&
            run_popen_dialog(cmd, out_path, out_size))
            return PLATFORM_DIALOG_OK;
        return PLATFORM_DIALOG_CANCEL;
    }

    /* Last resort: SDL3 portal-based dialog */
    return sdl_open_file(filter_name, filter_ext, out_path, out_size);
#endif
}

int lv_platform_dialog_save_file(const char* title,
                              const char* filter_name,
                              const char* filter_ext,
                              const char* default_ext,
                              const char* default_name,
                              char* out_path,
                              size_t out_size,
                              const char* initial_dir) {
    (void)default_ext; (void)initial_dir;
    if (!g_initialized) return PLATFORM_DIALOG_ERROR;

    if (default_name == out_path) {
        /* The caller offers the name in the buffer the path comes back
           in (Save Map does): it is there already, and strncpy onto
           itself is not allowed. */
        out_path[out_size - 1] = '\0';
    } else if (default_name) {
        strncpy(out_path, default_name, out_size - 1);
        out_path[out_size - 1] = '\0';
    } else {
        out_path[0] = '\0';
    }

    static char cmd[LV_DIALOG_CMD_MAX];

#ifdef __APPLE__
    if (build_osascript_save_cmd(cmd, sizeof(cmd), title, out_path[0] ? out_path : default_name) &&
        run_popen_dialog(cmd, out_path, out_size))
        return PLATFORM_DIALOG_OK;
    return PLATFORM_DIALOG_CANCEL;
#else
    if (command_exists("zenity")) {
        if (build_zenity_save_cmd(cmd, sizeof(cmd), title, out_path[0] ? out_path : default_name) &&
            run_popen_dialog(cmd, out_path, out_size))
            return PLATFORM_DIALOG_OK;
        return PLATFORM_DIALOG_CANCEL;
    }

    if (command_exists("kdialog")) {
        if (build_kdialog_save_cmd(cmd, sizeof(cmd), title, filter_ext,
                                   out_path[0] ? out_path : default_name) &&
            run_popen_dialog(cmd, out_path, out_size))
            return PLATFORM_DIALOG_OK;
        return PLATFORM_DIALOG_CANCEL;
    }

    /* Last resort: SDL3 portal-based dialog */
    return sdl_save_file(filter_name, filter_ext, out_path, out_size);
#endif
}

int lv_platform_dialog_message(const char* title, const char* message) {
    nativeDialogShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, title, message, g_dialog_window);
    return 1;
}

int lv_platform_dialog_error(const char* title, const char* message) {
    nativeDialogShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, message, g_dialog_window);
    return 1;
}

int lv_platform_dialog_question(const char* title, const char* message) {
    const SDL_MessageBoxButtonData buttons[] = {
        { SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Yes" },
        { SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "No"  },
    };
    const SDL_MessageBoxData data = {
        SDL_MESSAGEBOX_INFORMATION, g_dialog_window,
        title, message,
        2, buttons, NULL
    };
    int button_id = -1;
    nativeDialogShowMessageBox(&data, &button_id);
    return button_id;
}

#endif /* _WIN32 */