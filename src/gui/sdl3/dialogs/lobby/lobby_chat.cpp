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
 * Name:          lobby_chat.cpp
 * Purpose:       The lobby's chat. The screen rect of the
 *                chat block, which the map-chooser scrim
 *                punches its hole over, plus the
 *                refocus-after-send and nav-highlight
 *                flags. The history renderer, which turns
 *                an "@mm:ss" token in a line into a link
 *                that seeks the reel; selecting its text
 *                is lobby_chat_select. The input + Send row.
 *                And the helper that appends the reel's
 *                position into the chat box.
 *********************************************************/

#include <cfloat>  /* FLT_MIN — the "fill the width" size for a child widget */
#include <cstdio>  /* snprintf — formats the "@mm:ss " token */

#include <SDL3/SDL.h>

#include "imgui.h"
#include "imgui_internal.h"  /* window DC.NavHideHighlightOneFrame, NavCursorVisible */
#include "lobby_internal.h"
#include "lobby_chat_select.h"  /* the history's selection and Copy menu */
#include "dialog_footer.h"  /* WBUI::DialogFooter — the docs dialog Close */
extern "C" {
#include "client_sim.h"
#include "client_command.h"  /* CHAT_DEST_IS_TEAM */
#include "../../../lang.h"
#include "../../../sound.h"
#include "../../../gamefront.h"  /* gameFrontGetServerSim — whether the server is in this process */
#include "../../../../server/threads.h"  /* threadsWaitForMutex / Release — the in-process read runs on the render thread */
#include "server_sim.h"   /* serverSimGetBrainDocs — the in-process read */
#include "brain_list.h"   /* BRAIN_DOCS_Z_MAX */
#include "word_filter.h"  /* the chat history is drawn filtered */
}

/* Chat state shared between the chat panel and the map chooser.
 *
 * blockMin/blockMax are the screen-space rect of the lobby's chat
 * block, captured each frame so the map-chooser scrim can punch a hole
 * over it. We deliberately leave the chat reachable while the chooser
 * is open so players can keep talking while picking / generating a map,
 * but everything else behind the chooser was getting accidental clicks;
 * the scrim windows below (renderChooserScrim) darken + absorb input
 * over the non-chat area. ImVec2(0,0) on both means "no chat rect yet".
 *
 * refocusFrames/hideNav drive the refocus-after-send and nav-highlight
 * suppression in lobbyRenderChatInputAndSend. */
typedef struct LobbyChatState {
    ImVec2 blockMin;
    ImVec2 blockMax;
    int    refocusFrames;
    bool   hideNav;
} LobbyChatState;

static LobbyChatState   s_chat                   = {};

/* Core captures the chat block's screen rect each frame; the chooser scrim
 * reads it back to punch its hole. */
ImVec2 *lobbyChatBlockMin(void) {
    return &s_chat.blockMin;
}

ImVec2 *lobbyChatBlockMax(void) {
    return &s_chat.blockMax;
}

/* Drop the chat rect, the pending refocus / nav-suppression flags and the
 * history's selection on lobby teardown, so a session left mid-send does not
 * carry a focus grab or a stale hole position into the next one. */
void lobbyChatReset(void) {
    s_chat = LobbyChatState{};
    lobbyChatSelectReset();
    lobbyChatDocsReset();
}

/* ----------------------------------------------------------------------
 * A bot's announce line, and the docs behind it
 *
 * A brain may ship two texts (brain_list.h): announce.txt, which the lobby
 * drops into TEAM chat as a line from the bot when one running that brain
 * joins your team, and commands.txt, the long docs that line opens.
 *
 * The chat history is one flat, newline-separated blob with no per-line
 * record, so there is nowhere to hang "this line is a link". Instead the
 * inserter REGISTERS the exact text it appended and the renderer matches that
 * text back out of the blob at a line boundary. An announce text has blank
 * lines in it, so a registration covers a BLOCK of lines, not one line.
 *
 * Matching on the text rather than on a marker character keeps the blob
 * ordinary: it still reaches the clipboard, the plain renderer and the mobile
 * path as the words the player read.
 * ------------------------------------------------------------------- */

#define LOBBY_CHAT_DOCS_MAX   8      /* registered blocks in one lobby */
#define LOBBY_CHAT_DOCS_TEXT  LOBBY_CHAT_DOCS_LINE_MAX
#define LOBBY_CHAT_DOCS_NAME  64

typedef struct LobbyChatDocsBlock {
    char text[LOBBY_CHAT_DOCS_TEXT];   /* exactly what was appended */
    int  len;
    int  brainIdx;                     /* whose commands.txt it opens */
    char brainName[LOBBY_CHAT_DOCS_NAME];  /* what the dialog is titled after */
} LobbyChatDocsBlock;

typedef struct LobbyChatDocsState {
    LobbyChatDocsBlock blocks[LOBBY_CHAT_DOCS_MAX];
    int                count;
    /* A click lands inside the chat child window, and OpenPopup only
     * reaches a modal begun at its own id scope, so the click sets a flag
     * that lobbyChatDocsRenderModal consumes at the lobby's own scope.
     * openIdx is -1 when no dialog is up. */
    bool               wantOpen;
    bool               open;     /* a dialog is up; openIdx names its brain */
    int                openIdx;
    char               openName[LOBBY_CHAT_DOCS_NAME];
} LobbyChatDocsState;

static LobbyChatDocsState s_docs = {};

void lobbyChatDocsReset(void) {
    s_docs = LobbyChatDocsState{};
}

int lobbyChatDocsCount(void) {
    return s_docs.count;
}

/* Remember that `text` — the whole appended block, "<bot>: <announce>", with
 * no trailing newline — is the clickable opener for brainIdx's docs. The same
 * text registered twice is ignored, so a second bot on the same brain, or a
 * re-entered lobby, cannot stack duplicates. */
void lobbyChatDocsRegister(int brainIdx, const char *brainName,
                           const char *text) {
    LobbyChatDocsBlock *b;
    size_t n;
    int i;

    if (text == NULL || text[0] == '\0') return;
    n = SDL_strlen(text);
    if (n >= LOBBY_CHAT_DOCS_TEXT) return;
    for (i = 0; i < s_docs.count; i++) {
        if (SDL_strcmp(s_docs.blocks[i].text, text) == 0) return;
    }
    if (s_docs.count >= LOBBY_CHAT_DOCS_MAX) return;

    b = &s_docs.blocks[s_docs.count++];
    SDL_strlcpy(b->text, text, sizeof(b->text));
    b->len      = (int)n;
    b->brainIdx = brainIdx;
    SDL_strlcpy(b->brainName, brainName != NULL ? brainName : "",
                sizeof(b->brainName));
}

/* Does a registered block start exactly at p? The match must end on a line
 * boundary, so a block is never found inside a longer line somebody typed.
 * Returns the block, with *outEnd one past its last character. */
static const LobbyChatDocsBlock *lobbyChatDocsMatch(const char *p,
                                                    const char **outEnd) {
    int i;
    for (i = 0; i < s_docs.count; i++) {
        const LobbyChatDocsBlock *b = &s_docs.blocks[i];
        if (SDL_strncmp(p, b->text, (size_t)b->len) != 0) continue;
        if (p[b->len] != '\0' && p[b->len] != '\n') continue;
        if (outEnd != NULL) *outEnd = p + b->len;
        return b;
    }
    return NULL;
}

/* Draw one announce block as a link: link-coloured, wrapped text sitting on
 * an invisible button that covers the whole wrapped rect.
 *
 * TextLink is not used here, though it is what the timestamp link below uses.
 * TextLink lays a line out with SameLine and so never wraps, and an announce
 * text runs to several hundred characters over two paragraphs. The hover
 * affordance is therefore the hand cursor plus a brighter colour rather than
 * an underline: a block wrapped over many rows has no one baseline to
 * underline. The InvisibleButton also makes the block something a controller
 * can move onto, which a plain text run would not be. */
static void lobbyRenderChatDocsBlock(const char *begin, const char *end,
                                     int lineIndex,
                                     const LobbyChatDocsBlock *blk) {
    float  wrapW = ImGui::GetContentRegionAvail().x;
    ImVec2 pos   = ImGui::GetCursorScreenPos();
    ImVec2 sz;
    ImVec4 col;
    bool   hovered;

    if (wrapW < 32.0f) wrapW = 32.0f;
    sz = ImGui::CalcTextSize(begin, end, false, wrapW);
    if (sz.y < ImGui::GetTextLineHeight()) sz.y = ImGui::GetTextLineHeight();

    ImGui::PushID(lineIndex);
    if (ImGui::InvisibleButton("##botdocs", ImVec2(wrapW, sz.y)) &&
        !lobbyChatSelectIsDragRelease()) {
        s_docs.wantOpen = true;
        s_docs.open     = true;
        s_docs.openIdx  = blk->brainIdx;
        SDL_strlcpy(s_docs.openName, blk->brainName, sizeof(s_docs.openName));
    }
    hovered = ImGui::IsItemHovered();
    ImGui::PopID();

    if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    col = ImGui::GetStyleColorVec4(ImGuiCol_TextLink);
    if (hovered) {
        col.x += (1.0f - col.x) * 0.35f;
        col.y += (1.0f - col.y) * 0.35f;
        col.z += (1.0f - col.z) * 0.35f;
    }
    lobbyChatSelectText(begin, end, pos, wrapW);
    ImGui::GetWindowDrawList()->AddText(NULL, 0.0f, pos,
                                        ImGui::GetColorU32(col),
                                        begin, end, wrapW);
}

/* Make sure brain `idx`'s commands.txt is on its way. The server sends the
 * docs only when asked (brain_list.h), so the dialog asks as it opens and
 * keeps asking each frame; clientSimLobbyBrainDocsWant leaves a brain that is
 * already asked for or held alone. A server in this process is read directly
 * instead, the way the scenario chooser reads script details: its cache
 * holds the same compressed bytes a remote server would send. That read
 * answers false while the announce for the brain has not reached this client
 * yet, and then the request goes over the network like any other. */
static void lobbyChatDocsFetch(ClientSim *cs, int idx) {
    ServerSim *sim;
    ClientBrainDocsState state = clientSimGetLobbyBrainDocsState(cs, idx);

    if (state == CLIENT_BRAIN_DOCS_READY || state == CLIENT_BRAIN_DOCS_NONE ||
        state == CLIENT_BRAIN_DOCS_FAILED) {
        return;
    }
    sim = gameFrontGetServerSim();
    if (sim != NULL) {
        static uint8_t z[BRAIN_DOCS_Z_MAX];
        const uint8_t *src = NULL;
        uint32_t gen = 0;
        uint16_t rawLen = 0, zLen = 0;
        bool     got;

        threadsWaitForMutex();
        got = serverSimGetBrainDocs(sim, idx, &gen, &rawLen, &src, &zLen) &&
              zLen <= sizeof(z);
        if (got) memcpy(z, src, zLen);
        threadsReleaseMutex();
        if (got && clientSimLobbyBrainDocsPut(cs, idx, gen, z, zLen, rawLen)) {
            return;
        }
    }
    clientSimLobbyBrainDocsWant(cs, idx, false);
}

/* The docs dialog. Call it at the lobby window's own id scope, never inside
 * the chat child: BeginPopupModal only finds a popup opened at the same
 * scope. A viewport-relative modal, the docs in a read-only text box, and a
 * DialogFooter so a controller has something focusable to leave by.
 *
 * THE BODY IS AN INPUT BOX, NOT A LABEL. It used to be a wrapped
 * TextUnformatted, which a mouse cannot select: the one thing a player wants
 * from a page of bot commands is to take a line out of it. A read-only
 * InputTextMultiline selects and copies with the usual keys and gestures and
 * still cannot be edited. InputTextMultiline has no word wrap, which is fine
 * here — commands.txt ships wrapped at about 78 columns — and a line that
 * does run long gets the horizontal scrollbar the widget brings with it.
 * The Copy button beside Close puts the whole text on the clipboard at once. */
void lobbyChatDocsRenderModal(ClientSim *cs) {
    char        title[160];
    MessageArgs args;
    bool        open = true;
    const ImGuiStyle *st;
    const char *docs;
    size_t      docsLen;
    bool        escaped;
    int         footer;
    float       footerH;
    ImVec2      vp;

    if (s_docs.wantOpen) {
        s_docs.wantOpen = false;
        ImGui::OpenPopup("###botdocs");
        /* Opening again is the retry for docs the server did not send. */
        clientSimLobbyBrainDocsWant(cs, s_docs.openIdx, true);
    }
    if (!s_docs.open || s_docs.openIdx < 0) return;
    lobbyChatDocsFetch(cs, s_docs.openIdx);

    memset(&args, 0, sizeof(args));
    SDL_strlcpy(args.string1, s_docs.openName, sizeof(args.string1));
    SDL_snprintf(title, sizeof(title), "%s###botdocs",
                 langGetTextFmt(STR_DLGLOBBY_BOT_DOCS_TITLE, &args));

    vp = ImGui::GetMainViewport()->Size;
    ImGui::SetNextWindowSize(ImVec2(SDL_min(720.0f, vp.x * 0.85f),
                                    SDL_min(540.0f, vp.y * 0.85f)),
                             ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal(title, &open,
                                ImGuiWindowFlags_NoCollapse |
                                ImGuiWindowFlags_NoScrollbar |
                                ImGuiWindowFlags_NoScrollWithMouse)) {
        /* Not begun means it is closed — by the title-bar X, or by Escape
         * reaching the popup itself. */
        s_docs.open = false;
        return;
    }

    st      = &ImGui::GetStyle();
    footerH = st->ItemSpacing.y * 3.0f + 1.0f +
              ImGui::GetFrameHeightWithSpacing();

    /* Until the text has arrived the box says why it is empty. */
    switch (clientSimGetLobbyBrainDocsState(cs, s_docs.openIdx)) {
    case CLIENT_BRAIN_DOCS_READY:
        docs = clientSimGetLobbyBrainDocs(cs, s_docs.openIdx);
        break;
    case CLIENT_BRAIN_DOCS_WAITING:
        docs = langGetText(STR_DLGLOBBY_BOT_DOCS_LOADING);
        break;
    case CLIENT_BRAIN_DOCS_FAILED:
        docs = langGetText(STR_DLGLOBBY_BOT_DOCS_FAILED);
        break;
    default:
        docs = "";
        break;
    }
    if (docs == NULL) docs = "";
    docsLen = SDL_strlen(docs);
    /* The cast is safe under ReadOnly: ImGui never writes back through the
     * buffer, it only reads it to lay the text out and to feed the
     * clipboard. The size still has to count the terminator. */
    ImGui::InputTextMultiline("##body", const_cast<char *>(docs), docsLen + 1,
                              ImVec2(-FLT_MIN, -footerH),
                              ImGuiInputTextFlags_ReadOnly);

    /* A real Close button, not only the title-bar X: Escape inside the body
     * is eaten by ImGui's nav-cancel, so a controller (and a player who has
     * scrolled the body) needs something to leave by.
     *
     * DialogFooter's LEFT slot is its cancel slot, and Escape returns
     * FOOTER_CANCEL from it whether or not the button was clicked — so on its
     * own a footer with Copy on the left would copy when the player pressed
     * Escape. CancelKeyPressed is the same question DialogFooter asks itself,
     * asked one call earlier, which tells the two apart. */
    escaped = WBUI::CancelKeyPressed();
    footer  = WBUI::DialogFooter(langGetText(STR_COPY), langGetText(STR_CLOSE));
    if (footer == WBUI::FOOTER_CANCEL && !escaped) {
        ImGui::SetClipboardText(docs);
    } else if (footer != WBUI::FOOTER_NONE || !open) {
        s_docs.open = false;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

/* ----------------------------------------------------------------------
 * Chat history with clickable timestamps
 *
 * A chat line may name a moment in the round as "@m:ss" / "@mm:ss". The token
 * is ordinary text everywhere else — it goes over the wire, into the history
 * and into the .wbv verbatim — so a client with no reel just reads it. Only
 * the render below turns it into something to click.
 * ------------------------------------------------------------------- */

#if BOLO_LOBBY_REEL
/* Match a timestamp token at p. Returns one past its last digit and fills the
 * out-params on a match, NULL otherwise. Minutes are one or two digits,
 * seconds exactly two and under 60. A third seconds digit rejects the whole
 * candidate, so "@1:234" stays text instead of matching "@1:23" out of the
 * front of it. */
static const char *lobbyMatchChatTime(const char *p, const char *end,
                                      unsigned *outMins, unsigned *outSecs) {
    const char *q;
    unsigned    mins   = 0, secs = 0;
    int         digits = 0;

    if (p >= end || *p != '@') {
        return NULL;
    }
    q = p + 1;   /* past the '@' */
    while (q < end && digits < 2 && *q >= '0' && *q <= '9') {
        mins = mins * 10u + (unsigned)(*q - '0');
        q++;
        digits++;
    }
    if (digits == 0 || q >= end || *q != ':') {
        return NULL;
    }
    q++;
    if ((end - q) < 2 || q[0] < '0' || q[0] > '9' || q[1] < '0' || q[1] > '9') {
        return NULL;
    }
    secs = (unsigned)(q[0] - '0') * 10u + (unsigned)(q[1] - '0');
    q += 2;
    if (secs >= 60u || (q < end && *q >= '0' && *q <= '9')) {
        return NULL;
    }
    *outMins = mins;
    *outSecs = secs;
    return q;
}

static bool lobbyChatLineHasTime(const char *begin, const char *end) {
    unsigned mins = 0, secs = 0;
    for (const char *q = begin; q < end; q++) {
        if (*q == '@' && lobbyMatchChatTime(q, end, &mins, &secs) != NULL) {
            return true;
        }
    }
    return false;
}

/* Lay out one line that holds at least one token as alternating text and link
 * runs, butted together with zero-spacing SameLine so no gap is invented. Such
 * a line is not wrapped: a wrap position does not carry across SameLine, so a
 * long one clips at the panel edge rather than flowing onto a second row. That
 * is the deliberate trade for laying the line out by hand — chat is capped at
 * 128 characters, so the case is rare. TextLink takes its id from its label,
 * so the ids pushed here are what stop two identical tokens in one history
 * from sharing one. */
static void lobbyRenderChatTimeLine(const char *begin, const char *end,
                                    int lineIndex) {
    const char *p       = begin;
    int         segment = 0;

    ImGui::PushID(lineIndex);
    while (p < end) {
        const char *tok = NULL, *tokEnd = NULL, *q;
        unsigned    mins = 0, secs = 0;
        char        label[8];
        size_t      labelLen;

        for (q = p; q < end; q++) {
            if (*q != '@') {
                continue;
            }
            tokEnd = lobbyMatchChatTime(q, end, &mins, &secs);
            if (tokEnd != NULL) {
                tok = q;
                break;
            }
        }

        if (tok == NULL) {
            if (segment > 0) ImGui::SameLine(0.0f, 0.0f);
            lobbyChatSelectText(p, end, ImGui::GetCursorScreenPos(), 0.0f);
            ImGui::TextUnformatted(p, end);
            break;
        }
        if (tok > p) {
            if (segment > 0) ImGui::SameLine(0.0f, 0.0f);
            lobbyChatSelectText(p, tok, ImGui::GetCursorScreenPos(), 0.0f);
            ImGui::TextUnformatted(p, tok);
            segment++;
        }

        labelLen = (size_t)(tokEnd - tok);
        if (labelLen >= sizeof(label)) {
            labelLen = sizeof(label) - 1;
        }
        SDL_memcpy(label, tok, labelLen);
        label[labelLen] = '\0';

        if (segment > 0) ImGui::SameLine(0.0f, 0.0f);
        lobbyChatSelectText(tok, tokEnd, ImGui::GetCursorScreenPos(), 0.0f);
        ImGui::PushID(segment);
        if (ImGui::TextLink(label) && !lobbyChatSelectIsDragRelease()) {
            lvEmbedSeekToTime((mins * 60u + secs) * 1000u);
        }
        ImGui::PopID();
        segment++;

        p = tokEnd;
    }
    ImGui::PopID();
}
#endif

/* The chat history as it is shown: with the offensive word filter applied.
 * The sim's history keeps the words, because the lobby's bot-announce poll
 * searches it for the exact line it appended, and because the setting should
 * take effect on the lines already there. So the filter runs on a copy, and
 * the copy is kept until the history, the setting or the language changes:
 * the history is drawn every frame and changes a few times a minute. Two
 * copies, one each for the general and the team history. Returns blob itself
 * when the filter is off or the history is too long to copy (it never is:
 * the sim's buffers are 4096 bytes). */
static const char *lobbyChatHistoryShown(const char *blob) {
    struct Shown {
        const char  *source;
        size_t       length;
        Uint32       hash;
        unsigned int generation;
        char         text[4096];
    };
    static Shown s_shown[2];
    static int   s_next = 0;

    if (blob == NULL || !wordFilterIsEnabled()) {
        return blob;
    }
    size_t length = SDL_strlen(blob);
    if (length >= sizeof(s_shown[0].text)) {
        return blob;
    }
    Uint32 hash = 2166136261u;                      /* FNV-1a */
    for (size_t i = 0; i < length; i++) {
        hash = (hash ^ (Uint8)blob[i]) * 16777619u;
    }
    unsigned int generation = wordFilterGeneration();
    Shown *slot = NULL;
    for (int i = 0; i < 2; i++) {
        if (s_shown[i].source == blob) {
            slot = &s_shown[i];
        }
    }
    if (slot == NULL) {
        slot = &s_shown[s_next];
        s_next = (s_next + 1) % 2;
        slot->source = NULL;
    }
    if (slot->source != blob || slot->length != length || slot->hash != hash ||
        slot->generation != generation) {
        wordFilterApply(blob, slot->text, sizeof(slot->text));
        slot->source = blob;
        slot->length = length;
        slot->hash = hash;
        slot->generation = generation;
    }
    return slot->text;
}

/* A run of plain lines, wrapped at the child's right edge so a full-length
 * (128-char) message flows onto extra lines instead of running off the
 * panel. */
static void lobbyRenderChatRun(const char *begin, const char *end) {
    const ImVec2 pos = ImGui::GetCursorScreenPos();

    lobbyChatSelectText(begin, end, pos, ImGui::CalcWrapWidthForPos(pos, 0.0f));
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(begin, end);
    ImGui::PopTextWrapPos();
}

/* Draw the history text. Runs of lines with no token are batched into a single
 * wrapped TextUnformatted, so a history without one renders as the same lone
 * blob draw it always did; only a line carrying a token is split up. Zero
 * vertical item spacing is what makes the two kinds of line stack at the pitch
 * a single text block would. With no reel to seek there is nothing to link, so
 * every line takes the plain path. */
static void lobbyDrawChatHistory(const char *blob) {
    /* Two things can make a line more than text: a reel timestamp to seek
     * (desktop only, and only while the reel is embedded) and a bot's
     * announce block, which is a link to that brain's docs. Either one puts
     * the history on the per-line path; with neither it takes the single
     * blob draw it always did. */
    bool perLine = (lobbyChatDocsCount() > 0);
#if BOLO_LOBBY_REEL
    if (lvEmbedIsActive()) perLine = true;
#endif

    if (perLine) {
        const ImGuiStyle &style     = ImGui::GetStyle();
        const char       *runBegin  = NULL;
        const char       *runEnd    = NULL;
        const char       *p         = blob;
        int               lineIndex = 0;

        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,
                            ImVec2(style.ItemSpacing.x, 0.0f));
        for (;;) {
            const char *lineEnd = p;
            const char *blockEnd = NULL;
            const LobbyChatDocsBlock *blk = lobbyChatDocsMatch(p, &blockEnd);
            bool isTime;

            if (blk != NULL) {
                /* An announce block spans several lines, so its end, not this
                 * line's end, is where the walk carries on from. */
                lineEnd = blockEnd;
            } else {
                while (*lineEnd != '\0' && *lineEnd != '\n') {
                    lineEnd++;
                }
            }
#if BOLO_LOBBY_REEL
            isTime = (blk == NULL) && lobbyChatLineHasTime(p, lineEnd);
#else
            isTime = false;
#endif
            if (blk != NULL || isTime) {
                if (runBegin != NULL) {
                    lobbyRenderChatRun(runBegin, runEnd);
                    runBegin = NULL;
                }
                if (blk != NULL) {
                    lobbyRenderChatDocsBlock(p, lineEnd, lineIndex, blk);
                }
#if BOLO_LOBBY_REEL
                else {
                    lobbyRenderChatTimeLine(p, lineEnd, lineIndex);
                }
#endif
            } else {
                if (runBegin == NULL) {
                    runBegin = p;
                }
                runEnd = lineEnd;
            }
            if (*lineEnd == '\0') {
                break;
            }
            p = lineEnd + 1;
            lineIndex++;
        }
        if (runBegin != NULL) {
            lobbyRenderChatRun(runBegin, runEnd);
        }
        ImGui::PopStyleVar();
        return;
    }

    lobbyRenderChatRun(blob, blob + SDL_strlen(blob));
}

/* One chat history, the \n-separated blob the sim owns (read only — never
 * written to here), filling the scrolling child window it is called in. The
 * mouse can select and copy what is shown. The view follows new messages while
 * it is at the bottom, except while a selection is being dragged out, when the
 * drag does the scrolling. */
void lobbyRenderChatHistory(const char *blob) {
    if (blob == NULL) {
        return;
    }
    blob = lobbyChatHistoryShown(blob);

    lobbyChatSelectBegin(blob);
    lobbyDrawChatHistory(blob);
    lobbyChatSelectEnd(langGetText(STR_COPY), langGetText(STR_LV_COPY_ALL));

    if (!lobbyChatSelectIsDragging() &&
        ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 10.0f) {
        ImGui::SetScrollHereY(1.0f);
    }
}

/* Render the lobby chat InputText + Send button pair, with the
 * 2-frame refocus-after-send and nav-highlight suppression logic
 * shared between the chat tab and the in-game lobby chat panel.
 * SetKeyboardFocusHere(0) is issued before the InputText (targeting
 * the next widget) rather than SetKeyboardFocusHere(-1) after the
 * Send button (which would target Send, not the input). The 2-frame
 * counter survives ImGui's internal InputText deactivation on Enter,
 * which stomps a single-frame focus request. */
void lobbyRenderChatInputAndSend(ClientSim *cs, char *chatInput,
                                        BYTE myPlayerNum, bool hasTransport,
                                        float s, BYTE destPlayer) {
    /* A spectator may chat in the live lobby: the input is enabled and Enter/
     * Send route through the same CMD_CHAT path, which the server re-tags as
     * spectator chat. The local echo below stays player-only — a spectator owns
     * no slot to name and relies on the server's round-trip line instead. */
    const bool spectator = clientSimIsSpectator(cs);
    float btnW = 60.0f * s;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - btnW - 8.0f);
    if (s_chat.refocusFrames > 0) {
        ImGui::SetKeyboardFocusHere(0);
        s_chat.refocusFrames--;
    }
    if (s_chat.hideNav)
        ImGui::GetCurrentWindow()->DC.NavHideHighlightOneFrame = true;
    bool enterPressed = ImGui::InputText("##ChatInput", chatInput, LOBBY_CHAT_INPUT_SIZE,
                                         ImGuiInputTextFlags_EnterReturnsTrue);
    if (s_chat.hideNav) {
        ImGui::GetCurrentContext()->NavCursorVisible = false;
        if (ImGui::IsItemActive()) s_chat.hideNav = false;
    }
    ImGui::SameLine();
    bool chatEmpty = (chatInput[0] == '\0');
    if (chatEmpty) ImGui::BeginDisabled();
    bool sendClicked = ImGui::Button(langGetText(STR_DLGMSG_BUTTON), ImVec2(btnW, 0));
    if (chatEmpty) ImGui::EndDisabled();
    if ((sendClicked || enterPressed) && !chatEmpty && hasTransport) {
        clientSimNetSendChat(cs, destPlayer, chatInput);
        if (!spectator) {
            const ClientLobbySlot *mySlot = clientSimGetLobbySlot(cs, myPlayerNum);
            const char *myName = (mySlot && mySlot->connected)
                ? mySlot->playerName : langGetText(STR_DLGLOBBY_ME);
            if (CHAT_DEST_IS_TEAM(destPlayer))
                clientSimAppendLobbyTeamChat(cs, myName, chatInput);
            else
                clientSimAppendLobbyChat(cs, myName, chatInput);
            /* Emit the cue locally for our own send. The incoming-chat cue
             * (CTRL_CHAT / CTRL_SERVER_TEXT) only fires for fromPlayer != myPN,
             * so self-sends are silent without this. A spectator instead gets
             * its line (and cue) from the server's round-trip CTRL_SPECTATOR_CHAT. */
            soundPlayEffect(lobbyChatReceived);
        }
        chatInput[0] = '\0';
        s_chat.refocusFrames = 2;
        s_chat.hideNav = true;
    }
}

#if BOLO_LOBBY_REEL
/* Append the reel's position to the chat box as "@mm:ss ", then take the
 * keyboard focus the way a send does so the player types straight after it.
 * Silently does nothing when the whole token will not fit: half a token in
 * the box reads as a link nobody can follow. A round past 99 minutes writes
 * three minute digits, which lobbyMatchChatTime leaves as plain text. */
void lobbyChatInputAppendTime(uint32_t curMs) {
    unsigned secs = (unsigned)(curMs / 1000u);
    char     token[16];
    size_t   used, room;

    snprintf(token, sizeof(token), "@%02u:%02u ", secs / 60u, secs % 60u);
    used = SDL_strlen(lobbyFrameChatInput());
    room = (size_t)(LOBBY_CHAT_INPUT_SIZE - 1) - used;
    if (SDL_strlen(token) > room) {
        return;
    }
    SDL_strlcat(lobbyFrameChatInput(), token, LOBBY_CHAT_INPUT_SIZE);
    s_chat.refocusFrames = 2;
}
#endif
