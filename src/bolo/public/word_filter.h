/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * word_filter.h
 *
 * The offensive word filter: replaces the offensive words in a line of text
 * written by another player (chat, a player name) with asterisks before the
 * line is shown.
 *
 * The filter changes only what is drawn. Text is never filtered before it is
 * sent, stored in a recording, or handed to a bot's brain, so each player's
 * own setting decides what that player sees.
 *
 * The words come from a table compiled into the binary
 * (word_filter_data.inc, built by tools/gen_word_filter.py). Nothing is
 * loaded at run time and nothing here allocates state, so every function
 * may be called from any thread once the setting has been read.
 *
 * How a word matches:
 *   - Case is ignored (ASCII, Latin-1, Latin Extended-A, Greek, Cyrillic,
 *     and fullwidth forms of ASCII).
 *   - A term in a script that puts spaces between words matches whole words
 *     only: "ass" is hidden, "class" and "assist" are not.
 *   - A term in Chinese, Japanese, Korean or Thai matches anywhere, because
 *     those scripts do not separate words.
 *   - Where two terms start at the same place the longer one wins.
 * Each character of a matched term becomes one '*'. A space inside a
 * matched phrase is kept. The result is never longer, in bytes, than the
 * text given.
 *
 * libc only: the standalone Log Viewers compile word_filter.c directly.
 */

#ifndef WORD_FILTER_H
#define WORD_FILTER_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The setting. On until told otherwise, so a front end that never reads a
 * preference still filters. */
void wordFilterSetEnabled(int enabled);
int  wordFilterIsEnabled(void);

/* The interface language, as the name of its file in data/lang without the
 * extension ("de", "pt-BR"). Each term belongs to the languages whose word
 * list it is on, and is hidden only while one of them is in use: the same
 * letters can be an insult in one language and an everyday word in another
 * ("con" in French and Spanish). The English list is always in use, and so
 * are the Arabic, Persian, Hindi and Thai ones, whose scripts no translation
 * of the game shares. NULL or an unknown code leaves only those. Ukrainian
 * uses the Russian list. */
void wordFilterSetLanguage(const char *code);

/* Changes whenever the setting or the language does. A caller that keeps
 * filtered text filters again when this is not the value it saw. */
unsigned int wordFilterGeneration(void);

/* Replaces the offensive words in text with asterisks, in place, whatever
 * the setting is. Returns 1 if anything was replaced. NULL is ignored. */
int wordFilterMaskInPlace(char *text);

/* The same, when the setting is on; does nothing when it is off. This is
 * the call for text about to be shown. */
int wordFilterApplyInPlace(char *text);

/* Copies text to out (always NUL-terminated, truncated at a character
 * boundary if outSize is too small), with the offensive words replaced when
 * the setting is on. Returns 1 if anything was replaced. For text the
 * caller may not change. */
int wordFilterApply(const char *text, char *out, size_t outSize);

/* For the unit tests: the table and the case fold the generator mirrors. */
size_t       wordFilterTermCount(void);
const char  *wordFilterTermAt(size_t index);
unsigned int wordFilterFoldCp(unsigned int cp);

#ifdef __cplusplus
}
#endif

#endif /* WORD_FILTER_H */
