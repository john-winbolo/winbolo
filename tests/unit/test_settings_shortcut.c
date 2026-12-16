/*
 * The Settings key (settings_shortcut.h): Ctrl+comma, Cmd+comma on Apple.
 *
 * The primary modifier on its own opens Settings, from either side of the
 * keyboard. Any other modifier with it does not (AltGr on Windows arrives as
 * Ctrl+Alt), nor does the other platform's modifier, a key repeat, a press
 * while a text box has the caret, or one while key setup is waiting for a key.
 * Lock keys are not read.
 */

#include "test_harness.h"

#include "settings_shortcut.h"

/* Every rule, for one platform's primary modifier and the other's. */
static int checkPlatform(SDL_Keymod primary, SDL_Keymod other) {
    SDL_Keymod left  = (SDL_Keymod)(primary & (SDL_KMOD_LCTRL | SDL_KMOD_LGUI));
    SDL_Keymod right = (SDL_Keymod)(primary & (SDL_KMOD_RCTRL | SDL_KMOD_RGUI));

    /* The primary modifier on its own, either side. */
    UT_ASSERT(settingsShortcutMatchesWith(primary, true, left,  false, false, false));
    UT_ASSERT(settingsShortcutMatchesWith(primary, true, right, false, false, false));

    /* Not another key, and not the comma alone. */
    UT_ASSERT(!settingsShortcutMatchesWith(primary, false, left, false, false, false));
    UT_ASSERT(!settingsShortcutMatchesWith(primary, true, SDL_KMOD_NONE, false, false, false));

    /* The other platform's modifier does not stand in for it, alone or
       added to it. */
    UT_ASSERT(!settingsShortcutMatchesWith(primary, true, other, false, false, false));
    UT_ASSERT(!settingsShortcutMatchesWith(primary, true,
                                           (SDL_Keymod)(left | other), false, false, false));

    /* Shift, Alt (and so AltGr as Ctrl+Alt) and the AltGr level keys stop it. */
    UT_ASSERT(!settingsShortcutMatchesWith(primary, true,
                                           (SDL_Keymod)(left | SDL_KMOD_LSHIFT), false, false, false));
    UT_ASSERT(!settingsShortcutMatchesWith(primary, true,
                                           (SDL_Keymod)(left | SDL_KMOD_RALT), false, false, false));
    UT_ASSERT(!settingsShortcutMatchesWith(primary, true,
                                           (SDL_Keymod)(left | SDL_KMOD_MODE), false, false, false));
    UT_ASSERT(!settingsShortcutMatchesWith(primary, true,
                                           (SDL_Keymod)(left | SDL_KMOD_LEVEL5), false, false, false));

    /* Caps Lock, Num Lock and Scroll Lock are not read. */
    UT_ASSERT(settingsShortcutMatchesWith(primary, true,
                                          (SDL_Keymod)(left | SDL_KMOD_CAPS | SDL_KMOD_NUM |
                                                       SDL_KMOD_SCROLL),
                                          false, false, false));

    /* A repeat, a text box with the caret, key setup waiting for a key. */
    UT_ASSERT(!settingsShortcutMatchesWith(primary, true, left, true,  false, false));
    UT_ASSERT(!settingsShortcutMatchesWith(primary, true, left, false, true,  false));
    UT_ASSERT(!settingsShortcutMatchesWith(primary, true, left, false, false, true));
    return 0;
}

int run_settings_shortcut(void) {
    /* Windows, Linux and the rest: Ctrl. */
    if (checkPlatform(SDL_KMOD_CTRL, SDL_KMOD_GUI) != 0) return 1;
    /* macOS and iOS: Cmd. */
    if (checkPlatform(SDL_KMOD_GUI, SDL_KMOD_CTRL) != 0) return 1;

    /* This build's modifier and label agree with each other. */
#ifdef __APPLE__
    UT_ASSERT(SETTINGS_SHORTCUT_MOD == SDL_KMOD_GUI);
    UT_ASSERT(SDL_strcmp(SETTINGS_SHORTCUT_LABEL, "Cmd+,") == 0);
#else
    UT_ASSERT(SETTINGS_SHORTCUT_MOD == SDL_KMOD_CTRL);
    UT_ASSERT(SDL_strcmp(SETTINGS_SHORTCUT_LABEL, "Ctrl+,") == 0);
#endif
    UT_ASSERT(settingsShortcutMatches(true, SETTINGS_SHORTCUT_MOD, false, false, false));
    return 0;
}
