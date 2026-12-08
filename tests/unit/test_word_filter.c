/*
 * Copyright (c) 1998-2026 John Morrison.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The offensive word filter (src/bolo/word_filter.c, word_filter.h).
 *
 *   word_filter_whole_words   - a term is hidden as a whole word, whatever
 *       its case, and left alone inside a longer word; each character
 *       becomes one '*' and a space inside a phrase is kept.
 *   word_filter_languages     - a term is hidden only while a language whose
 *       list it is on is in use, and is left shown in a language where it is
 *       an ordinary word.
 *   word_filter_unspaced      - a Chinese, Japanese or Korean term is hidden
 *       anywhere in the text.
 *   word_filter_setting       - off shows the text as given; the copy form
 *       truncates at a character boundary; malformed and long text is safe.
 *   word_filter_table_sorted_and_folded - the generated table is what the
 *       binary search needs: strictly ascending by byte and already folded.
 *   word_filter_game_text_unchanged - no translation of the game's own text,
 *       and no bot name, is changed by the filter in its own language.
 *   word_filter_message_window - a chat line is filtered as it enters the
 *       message window, and the line a brain reads is not.
 *
 * The setting and the language are process-wide, so every test puts them
 * back to on and English before it returns.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "global.h"
#include "messages.h"
#include "word_filter.h"
#include "test_harness.h"

#ifndef WB_REPO_ROOT_DIR
#define WB_REPO_ROOT_DIR "."
#endif

static void wfReset(void) {
    wordFilterSetEnabled(1);
    wordFilterSetLanguage("en");
}

/* Mask `in` and compare with `want`. Returns 1 when it matches. */
static int wfMasksTo(const char *in, const char *want) {
    char buf[512];
    snprintf(buf, sizeof(buf), "%s", in);
    wordFilterMaskInPlace(buf);
    if (strcmp(buf, want) != 0) {
        fprintf(stderr, "  \"%s\" gave \"%s\", wanted \"%s\"\n", in, buf, want);
        return 0;
    }
    return 1;
}

int run_word_filter_whole_words(void) {
    char buf[64];

    wfReset();
    UT_ASSERT_MSG(wfMasksTo("you ass", "you ***"), "a whole word");
    UT_ASSERT_MSG(wfMasksTo("ass", "***"), "the whole text");
    UT_ASSERT_MSG(wfMasksTo("ASS", "***") && wfMasksTo("AsS", "***"), "any case");
    UT_ASSERT_MSG(wfMasksTo("class", "class"), "not at the end of a word");
    UT_ASSERT_MSG(wfMasksTo("assist", "assist"), "not at the start of a word");
    UT_ASSERT_MSG(wfMasksTo("classes", "classes"), "not in the middle of a word");
    UT_ASSERT_MSG(wfMasksTo("scunthorpe", "scunthorpe"), "a town is not hidden");
    UT_ASSERT_MSG(wfMasksTo("ass123", "ass123"), "a digit is part of the word");
    UT_ASSERT_MSG(wfMasksTo("ass!", "***!") && wfMasksTo("(ass)", "(***)") &&
                  wfMasksTo("ass,ass", "***,***"), "punctuation ends a word");
    UT_ASSERT_MSG(wfMasksTo("bad_ass_name", "bad_***_name"), "so does an underscore");
    UT_ASSERT_MSG(wfMasksTo("blow job", "**** ***"), "a phrase, its space kept");
    UT_ASSERT_MSG(wfMasksTo("shit happens", "**** happens"), "at the start");
    UT_ASSERT_MSG(wfMasksTo("oh shit", "oh ****"), "at the end");
    /* "shit" and "shitty" are both on the list: the longer one is taken, so
     * no letters are left over. */
    UT_ASSERT_MSG(wfMasksTo("shitty", "******"), "the longest term wins");
    /* Fullwidth letters are the same letters. */
    UT_ASSERT_MSG(wfMasksTo("\xEF\xBD\x81\xEF\xBD\x93\xEF\xBD\x93", "***"),
                  "fullwidth letters fold to ASCII");

    snprintf(buf, sizeof(buf), "%s", "a clean line");
    UT_ASSERT_MSG(wordFilterMaskInPlace(buf) == 0, "nothing hidden returns 0");
    UT_ASSERT_MSG(strcmp(buf, "a clean line") == 0, "and the text is as given");
    snprintf(buf, sizeof(buf), "%s", "you ass");
    UT_ASSERT_MSG(wordFilterMaskInPlace(buf) == 1, "something hidden returns 1");
    UT_ASSERT_MSG(wordFilterMaskInPlace(NULL) == 0, "NULL is ignored");
    buf[0] = '\0';
    UT_ASSERT_MSG(wordFilterMaskInPlace(buf) == 0 && buf[0] == '\0', "empty text");

    wfReset();
    return 0;
}

int run_word_filter_languages(void) {
    unsigned int gen;

    wfReset();
    /* "con" is on the French list, and is "with" in Spanish and Italian. */
    UT_ASSERT_MSG(wfMasksTo("con", "con"), "French term, English in use");
    wordFilterSetLanguage("es");
    UT_ASSERT_MSG(wfMasksTo("con el mapa", "con el mapa"), "French term, Spanish in use");
    wordFilterSetLanguage("fr");
    UT_ASSERT_MSG(wfMasksTo("quel con", "quel ***"), "French term, French in use");
    /* The English list is in use whatever the language. */
    UT_ASSERT_MSG(wfMasksTo("oh shit", "oh ****"), "English term, French in use");

    /* "slut" is on the English list and is "end" in Swedish; "negro" is on
     * it and is "black" in Spanish, Portuguese and Italian. */
    wordFilterSetLanguage("sv");
    UT_ASSERT_MSG(wfMasksTo("spelet slut", "spelet slut"), "left shown in Swedish");
    UT_ASSERT_MSG(wfMasksTo("negro", "*****"), "the Spanish exemption is not Swedish's");
    wordFilterSetLanguage("es");
    UT_ASSERT_MSG(wfMasksTo("negro", "negro"), "left shown in Spanish");
    UT_ASSERT_MSG(wfMasksTo("slut", "****"), "the Swedish exemption is not Spanish's");
    wordFilterSetLanguage("pt-BR");
    UT_ASSERT_MSG(wfMasksTo("negro", "negro"), "pt-BR is Portuguese");
    wordFilterSetLanguage("it");
    UT_ASSERT_MSG(wfMasksTo("negro", "negro"), "left shown in Italian");

    /* Russian, and Ukrainian, which uses the Russian list. Upper case
     * Cyrillic folds. "блядь" */
    wordFilterSetLanguage("en");
    UT_ASSERT_MSG(wfMasksTo("\xD0\xB1\xD0\xBB\xD1\x8F\xD0\xB4\xD1\x8C",
                            "\xD0\xB1\xD0\xBB\xD1\x8F\xD0\xB4\xD1\x8C"),
                  "Russian term, English in use");
    wordFilterSetLanguage("ru");
    UT_ASSERT_MSG(wfMasksTo("\xD0\xB1\xD0\xBB\xD1\x8F\xD0\xB4\xD1\x8C", "*****"),
                  "Russian term, Russian in use");
    UT_ASSERT_MSG(wfMasksTo("\xD0\x91\xD0\x9B\xD0\xAF\xD0\x94\xD0\xAC", "*****"),
                  "in upper case");
    wordFilterSetLanguage("uk");
    UT_ASSERT_MSG(wfMasksTo("\xD0\xB1\xD0\xBB\xD1\x8F\xD0\xB4\xD1\x8C", "*****"),
                  "Russian term, Ukrainian in use");

    /* German sharp s and Polish, by file name as lang.c passes it. */
    wordFilterSetLanguage("de.txt");
    UT_ASSERT_MSG(wfMasksTo("Schei\xC3\x9F" "e", "*******"), "German, from de.txt");
    wordFilterSetLanguage("PL");
    UT_ASSERT_MSG(wfMasksTo("kurwa", "*****"), "the code's case is ignored");

    /* Nothing, or a language with no list, leaves English. */
    wordFilterSetLanguage(NULL);
    UT_ASSERT_MSG(wfMasksTo("kurwa con", "kurwa con") && wfMasksTo("ass", "***"),
                  "NULL is English only");
    wordFilterSetLanguage("xx");
    UT_ASSERT_MSG(wfMasksTo("kurwa con", "kurwa con") && wfMasksTo("ass", "***"),
                  "an unknown code is English only");

    gen = wordFilterGeneration();
    wordFilterSetLanguage("fr");
    UT_ASSERT_MSG(wordFilterGeneration() != gen, "a language change is counted");
    gen = wordFilterGeneration();
    wordFilterSetEnabled(0);
    UT_ASSERT_MSG(wordFilterGeneration() != gen, "a setting change is counted");

    wfReset();
    return 0;
}

int run_word_filter_unspaced(void) {
    wfReset();
    /* Chinese: "他妈的" with a character either side. One '*' each. */
    wordFilterSetLanguage("zh-CN");
    UT_ASSERT_MSG(wfMasksTo("\xE4\xBD\xA0\xE4\xBB\x96\xE5\xA6\x88\xE7\x9A\x84\xE5\xA5\xBD",
                            "\xE4\xBD\xA0***\xE5\xA5\xBD"),
                  "a Chinese term inside a sentence");
    wordFilterSetLanguage("zh-TW");
    UT_ASSERT_MSG(wfMasksTo("\xE5\x82\xBB\xE9\x80\xBC", "**"), "zh-TW is Chinese too");
    /* The Chinese list has the single character for "sex", which is also
     * the "-ness" of 可能性 ("possibility"). Single characters are dropped. */
    UT_ASSERT_MSG(wfMasksTo("\xE5\x8F\xAF\xE8\x83\xBD\xE6\x80\xA7",
                            "\xE5\x8F\xAF\xE8\x83\xBD\xE6\x80\xA7"),
                  "a single character is not a term");

    /* Japanese: "おっぱい" between other kana. */
    wordFilterSetLanguage("ja");
    UT_ASSERT_MSG(wfMasksTo("\xE3\x81\x82\xE3\x81\x8A\xE3\x81\xA3\xE3\x81\xB1\xE3\x81\x84\xE3\x81\xA0",
                            "\xE3\x81\x82****\xE3\x81\xA0"),
                  "a Japanese term inside a sentence");
    /* "Montenegro" in katakana ends in a term the removals file took out. */
    UT_ASSERT_MSG(wfMasksTo("\xE3\x83\xA2\xE3\x83\xB3\xE3\x83\x86\xE3\x83\x8D\xE3\x82\xB0\xE3\x83\xAD",
                            "\xE3\x83\xA2\xE3\x83\xB3\xE3\x83\x86\xE3\x83\x8D\xE3\x82\xB0\xE3\x83\xAD"),
                  "a removed term is not hidden");

    /* Korean: "씨발" with a syllable after it. */
    wordFilterSetLanguage("ko");
    UT_ASSERT_MSG(wfMasksTo("\xEC\x94\xA8\xEB\xB0\x9C\xEC\x95\xBC", "**\xEC\x95\xBC"),
                  "a Korean term with a particle on it");

    /* A Latin term next to a Chinese character is still a whole word. */
    wordFilterSetLanguage("en");
    UT_ASSERT_MSG(wfMasksTo("\xE4\xBD\xA0" "ass" "\xE5\xA5\xBD", "\xE4\xBD\xA0***\xE5\xA5\xBD"),
                  "a Latin term between Chinese characters");

    wfReset();
    return 0;
}

int run_word_filter_setting(void) {
    char buf[64];
    char small[6];
    char big[2048];
    char bad[32];
    size_t i;

    wfReset();
    UT_ASSERT_MSG(wordFilterIsEnabled() == 1, "on to begin with");

    snprintf(buf, sizeof(buf), "%s", "you ass");
    UT_ASSERT_MSG(wordFilterApplyInPlace(buf) == 1 && strcmp(buf, "you ***") == 0,
                  "on: hidden");
    wordFilterSetEnabled(0);
    UT_ASSERT_MSG(wordFilterIsEnabled() == 0, "turned off");
    snprintf(buf, sizeof(buf), "%s", "you ass");
    UT_ASSERT_MSG(wordFilterApplyInPlace(buf) == 0 && strcmp(buf, "you ass") == 0,
                  "off: shown as given");
    UT_ASSERT_MSG(wordFilterApply("you ass", buf, sizeof(buf)) == 0 &&
                  strcmp(buf, "you ass") == 0, "off: the copy is the text");
    /* The mask itself ignores the setting. */
    snprintf(buf, sizeof(buf), "%s", "you ass");
    UT_ASSERT_MSG(wordFilterMaskInPlace(buf) == 1, "the mask does not read the setting");
    wordFilterSetEnabled(1);

    UT_ASSERT_MSG(wordFilterApply("you ass", buf, sizeof(buf)) == 1 &&
                  strcmp(buf, "you ***") == 0, "on: the copy is filtered");
    UT_ASSERT_MSG(wordFilterApply(NULL, buf, sizeof(buf)) == 0 && buf[0] == '\0',
                  "NULL text is an empty copy");
    /* "abcdé" is 6 bytes and a 6-byte buffer holds 5 and the NUL. The cut
     * must not leave the first half of the "é". */
    UT_ASSERT_MSG(wordFilterApply("abcd\xC3\xA9", small, sizeof(small)) == 0 &&
                  strcmp(small, "abcd") == 0, "truncated before a split character");

    /* Malformed UTF-8: a lone continuation byte, a lead byte at the end. */
    memcpy(bad, "ass \x80 ass \xE3", 11);
    bad[11] = '\0';
    UT_ASSERT_MSG(wordFilterMaskInPlace(bad) == 1, "malformed text is still filtered");
    UT_ASSERT_MSG(memcmp(bad, "*** \x80 *** \xE3", 12) == 0, "its odd bytes kept");

    /* Overlong forms of U+0000, in two, three and four bytes, straight after
     * a term. Each is malformed: the term is hidden, the bytes are kept, and
     * the search does not take one for the end of a term (a read past the
     * table's string, which only an AddressSanitizer build reports). */
    memcpy(bad, "ass\xC0\x80", 6);
    UT_ASSERT_MSG(wordFilterMaskInPlace(bad) == 1 && memcmp(bad, "***\xC0\x80", 6) == 0,
                  "a two-byte overlong zero after a term");
    memcpy(bad, "shit\xE0\x80\x80xyz", 11);
    UT_ASSERT_MSG(wordFilterMaskInPlace(bad) == 1 &&
                  memcmp(bad, "****\xE0\x80\x80xyz", 11) == 0,
                  "a three-byte overlong zero after a term");
    memcpy(bad, "ass\xF0\x80\x80\x80 ass", 12);
    UT_ASSERT_MSG(wordFilterMaskInPlace(bad) == 1 &&
                  memcmp(bad, "***\xF0\x80\x80\x80 ***", 12) == 0,
                  "a four-byte overlong zero after a term");
    /* An overlong letter is not that letter. */
    memcpy(bad, "\xC1\xA1ss", 5);
    UT_ASSERT_MSG(wordFilterMaskInPlace(bad) == 0 && memcmp(bad, "\xC1\xA1ss", 5) == 0,
                  "an overlong letter is left as it is");

    /* Longer than the stack buffers: the heap path. */
    for (i = 0; i + 8 < sizeof(big); i += 8) {
        memcpy(big + i, "ass and ", 8);
    }
    big[i] = '\0';
    UT_ASSERT_MSG(wordFilterMaskInPlace(big) == 1, "a long line is filtered");
    UT_ASSERT_MSG(strncmp(big, "*** and *** and ", 16) == 0 && strstr(big, "ass") == NULL,
                  "all of it");
    UT_ASSERT_MSG(strlen(big) == i, "and the same length");

    wfReset();
    return 0;
}

/* Decodes one codepoint at *p, advancing it. Returns 0xFFFFFFFF on a
 * malformed sequence. */
static uint32_t wfTestDecode(const unsigned char **p) {
    const unsigned char *s = *p;
    uint32_t cp;
    int extra, i;
    if (s[0] < 0x80) { cp = s[0]; extra = 0; }
    else if ((s[0] & 0xE0) == 0xC0) { cp = s[0] & 0x1F; extra = 1; }
    else if ((s[0] & 0xF0) == 0xE0) { cp = s[0] & 0x0F; extra = 2; }
    else if ((s[0] & 0xF8) == 0xF0) { cp = s[0] & 0x07; extra = 3; }
    else return 0xFFFFFFFFu;
    for (i = 1; i <= extra; i++) {
        if ((s[i] & 0xC0) != 0x80) return 0xFFFFFFFFu;
        cp = (cp << 6) | (s[i] & 0x3F);
    }
    *p = s + extra + 1;
    return cp;
}

int run_word_filter_table_sorted_and_folded(void) {
    size_t count = wordFilterTermCount();
    size_t i;

    UT_ASSERT_MSG(count > 1000, "the table has the lists in it (%zu terms)", count);
    UT_ASSERT_MSG(wordFilterTermAt(count) == NULL, "past the end is NULL");
    for (i = 0; i < count; i++) {
        const char *term = wordFilterTermAt(i);
        const unsigned char *p = (const unsigned char *)term;
        UT_ASSERT_MSG(term != NULL && term[0] != '\0', "term %zu is empty", i);
        if (i > 0) {
            /* strcmp compares as unsigned char, which is the order the
             * binary search in word_filter.c narrows by. */
            UT_ASSERT_MSG(strcmp(wordFilterTermAt(i - 1), term) < 0,
                          "term %zu \"%s\" is not after the one before it", i, term);
        }
        while (*p != '\0') {
            uint32_t cp = wfTestDecode(&p);
            UT_ASSERT_MSG(cp != 0xFFFFFFFFu, "term %zu \"%s\" is not UTF-8", i, term);
            /* tools/gen_word_filter.py folds with a copy of the C fold. A
             * term the C fold would change means the two have drifted, and
             * that term could never match. */
            UT_ASSERT_MSG(wordFilterFoldCp(cp) == cp,
                          "term %zu \"%s\" is not folded (U+%04X)", i, term,
                          (unsigned)cp);
        }
    }
    return 0;
}

/* Runs every value of one data/lang file through the filter with that
 * file's language in use. Returns the number of lines changed, or -1 when
 * the file cannot be read. */
static int wfCheckLangFile(const char *code) {
    char path[1024];
    char line[8192];
    FILE *f;
    int changed = 0;

    snprintf(path, sizeof(path), "%s/data/lang/%s.txt", WB_REPO_ROOT_DIR, code);
    f = fopen(path, "rb");
    if (f == NULL) {
        fprintf(stderr, "  cannot open %s\n", path);
        return -1;
    }
    wordFilterSetLanguage(code);
    while (fgets(line, sizeof(line), f) != NULL) {
        char shown[8192];
        char *value = strchr(line, '=');
        if (line[0] == '#' || value == NULL) {
            continue;
        }
        value++;
        value[strcspn(value, "\r\n")] = '\0';
        snprintf(shown, sizeof(shown), "%s", value);
        if (wordFilterMaskInPlace(shown)) {
            fprintf(stderr, "  %s: \"%s\" became \"%s\"\n", code, value, shown);
            changed++;
        }
    }
    fclose(f);
    return changed;
}

int run_word_filter_game_text_unchanged(void) {
    /* The translations in data/lang. A new one belongs here, and its word
     * list in tools/gen_word_filter.py. */
    static const char *const codes[] = {
        "cs", "de", "en", "es", "fr", "it", "ja", "ko", "nl", "pl", "pt-BR",
        "ru", "sv", "tr", "uk", "zh-CN", "zh-TW",
    };
    char path[1024];
    char line[1024];
    FILE *f;
    size_t i;
    int changed = 0;

    wfReset();
    for (i = 0; i < sizeof(codes) / sizeof(codes[0]); i++) {
        int n = wfCheckLangFile(codes[i]);
        UT_ASSERT_MSG(n >= 0, "data/lang/%s.txt could not be read", codes[i]);
        changed += n;
    }
    /* A hit here is a false positive: add it to tools/word_filter_remove.txt
     * and run tools/gen_word_filter.py. */
    UT_ASSERT_MSG(changed == 0, "%d line(s) of the game's own text are changed by the filter",
                  changed);

    /* The names the game gives its bots, which are drawn on tank labels and
     * in chat. They are the same in every language. */
    snprintf(path, sizeof(path), "%s/data/bot_names.json", WB_REPO_ROOT_DIR);
    f = fopen(path, "rb");
    UT_ASSERT_MSG(f != NULL, "data/bot_names.json could not be read");
    for (i = 0; i < sizeof(codes) / sizeof(codes[0]); i++) {
        wordFilterSetLanguage(codes[i]);
        rewind(f);
        while (fgets(line, sizeof(line), f) != NULL) {
            char shown[1024];
            line[strcspn(line, "\r\n")] = '\0';
            snprintf(shown, sizeof(shown), "%s", line);
            if (wordFilterMaskInPlace(shown)) {
                fprintf(stderr, "  bot_names.json in %s: %s became %s\n", codes[i],
                        line, shown);
                changed++;
            }
        }
    }
    fclose(f);
    UT_ASSERT_MSG(changed == 0, "%d bot name(s) are changed by the filter", changed);

    wfReset();
    return 0;
}

/* The bottom-row codepoints waiting in the message window's queue, as text.
 * Chat here is ASCII, so one byte each. */
static void wfQueuedBottom(const MessageState *ms, char *out, size_t outSize) {
    size_t n = 0;
    int i;
    for (i = 0; i < ms->queueCount && n + 1 < outSize; i++) {
        uint32_t cp = ms->queueBottom[(ms->queueHead + i) % MESSAGE_QUEUE_CAP];
        out[n++] = (cp < 0x80) ? (char)cp : '?';
    }
    out[n] = '\0';
}

static void wfQueuedTop(const MessageState *ms, char *out, size_t outSize) {
    size_t n = 0;
    int i;
    for (i = 0; i < ms->queueCount && n + 1 < outSize; i++) {
        uint32_t cp = ms->queueTop[(ms->queueHead + i) % MESSAGE_QUEUE_CAP];
        out[n++] = (cp < 0x80) ? (char)cp : '?';
    }
    out[n] = '\0';
}

int run_word_filter_message_window(void) {
    static MessageState ms;
    char top[] = "ass@home";
    char bottom[] = "you shit";
    char queued[256];
    char inbox[BRAIN_INBOX_MSG_LEN];

    wfReset();
    messageCreate(&ms);
    clientMessageAdd(&ms, player3Message, top, bottom);

    /* What scrolls is filtered: the words typed, and the name above them. */
    wfQueuedBottom(&ms, queued, sizeof(queued));
    UT_ASSERT_MSG(strncmp(queued, "you ****", 8) == 0, "the line scrolls as \"%s\"", queued);
    wfQueuedTop(&ms, queued, sizeof(queued));
    UT_ASSERT_MSG(strncmp(queued, "***@home", 8) == 0, "the name scrolls as \"%s\"", queued);
    /* The caller's strings are not written to. */
    UT_ASSERT_MSG(strcmp(bottom, "you shit") == 0 && strcmp(top, "ass@home") == 0,
                  "the caller's text is untouched");
    /* A brain reads the line as it was sent (Pascal string: length first). */
    UT_ASSERT_MSG(messageInboxCount(&ms) == 1, "one line in the inbox");
    messageInboxPeek(&ms, 0, inbox);
    UT_ASSERT_MSG((unsigned char)inbox[0] == 8 && memcmp(inbox + 1, "you shit", 8) == 0,
                  "the inbox line is as sent");

    /* Off: what scrolls is the text as given. */
    wordFilterSetEnabled(0);
    messageReset(&ms);
    clientMessageAdd(&ms, player3Message, top, bottom);
    wfQueuedBottom(&ms, queued, sizeof(queued));
    UT_ASSERT_MSG(strncmp(queued, "you shit", 8) == 0, "off: the line scrolls as \"%s\"", queued);

    messageDestroy(&ms);
    wfReset();
    return 0;
}
