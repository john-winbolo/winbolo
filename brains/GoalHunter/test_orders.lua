-- =========================================================================
-- test_orders.lua — standalone unit tests for the chat-order parser and the
-- bot-name matcher (orders.lua).  No engine, no world: pure string work.
--
-- Run from this directory with the LuaJIT built beside the game:
--   ../../build-own/_deps/luajit_src-src/src/luajit.exe test_orders.lua
-- or with any lua on PATH.
-- =========================================================================

package.path = "./?.lua;" .. package.path

-- The atan2 shim from init.lua: LuaJIT's math.atan ignores a second
-- argument, and util.aim_at needs the two-argument form.  The game always
-- runs init.lua first; this standalone test does not.
if math.atan2 then
  local _atan1, _atan2 = math.atan, math.atan2
  math.atan = function(y, x) if x == nil then return _atan1(y) else return _atan2(y, x) end end
end

local ORD = require("orders")
local C   = require("constants")
-- 2026-12-28: these two are off by default; the cases below test the rules
-- with them on.
local HUMAN_RUSH_OFF = C.ORDER_HUMAN_NEAR_SUICIDE_RUN == false
  and C.HUMAN_SHOOTING_CHARGE_NOW == false and C.SUICIDE_PACE_AHEAD_OF_HUMAN == false
C.ORDER_HUMAN_NEAR_SUICIDE_RUN = true
C.HUMAN_SHOOTING_CHARGE_NOW = true

-- THE SHIPPED DEFAULTS of the two team settings, kept before the pin below.
-- A game starts with the bots quiet ("bot chat" off) and the ATTACK markers
-- on ("bot pings" on).
local SHIPPED_BOT_CHAT_DEFAULT  = C.BOT_CHAT_DEFAULT
local SHIPPED_BOT_PINGS_DEFAULT = C.BOT_PINGS_DEFAULT
-- Most tests below read the SPOKEN goal lines (acks, "Released", "Still on
-- it."), which "bot chat off" silences.  They run with bot chat ON; the
-- sections that test the default itself put the shipped value back.
C.BOT_CHAT_DEFAULT = true

-- A roster shaped like a real lobby: one human, four bots.  Socrates and
-- Seneca share a prefix on purpose (the ambiguity case); Bruce Lee is the
-- multi-word name.
local ROSTER = {
  { pn = 1, name = "Socrates" },
  { pn = 2, name = "Seneca" },
  { pn = 3, name = "Bruce Lee" },
  { pn = 4, name = "Plato" },
}
-- `ally` is what M.all_roster puts on a player on OUR side (it reads
-- info.allies), and it is how the parser turns "attack <team mate>" down for
-- a HUMAN ally: ROSTER holds allied BOTS only.
local ALL = {
  { pn = 0, name = "Andrew", ally = true },   -- our own human
  { pn = 1, name = "Socrates", ally = true },
  { pn = 2, name = "Seneca", ally = true },
  { pn = 3, name = "Bruce Lee", ally = true },
  { pn = 4, name = "Plato", ally = true },
  { pn = 7, name = "Hannibal" },   -- an enemy tank, for `attack <tank name>`
}

local pass, fail = 0, 0
local function check(name, cond, got)
  if cond then
    pass = pass + 1
    print(string.format("  ok   %s", name))
  else
    fail = fail + 1
    print(string.format("  FAIL %s   (got %s)", name, tostring(got)))
  end
end

print("constants.lua — the team settings a game starts at")
check("bot chat starts OFF", SHIPPED_BOT_CHAT_DEFAULT == false,
      tostring(SHIPPED_BOT_CHAT_DEFAULT))
check("bot pings start ON", SHIPPED_BOT_PINGS_DEFAULT == true,
      tostring(SHIPPED_BOT_PINGS_DEFAULT))

local function P(text) return ORD.parse(text, ROSTER, ALL) end

local function shape(c)
  if not c then return "nil" end
  if c.reply then return "reply:" .. c.reply end
  if c.help then return "help" end
  if c.setting then return "set:" .. c.setting .. "=" .. tostring(c.value) end
  if c.select then return "select:" .. table.concat(c.select, ",") end
  if c.clear_select then return "clear_select" end
  local w = c.who.mode
  if c.who.n then w = w .. "[" .. c.who.n .. "]" end
  if c.who.pns then w = w .. "(" .. table.concat(c.who.pns, ",") .. ")" end
  local t = "-"
  if c.target then t = c.target.kind .. ":" .. tostring(c.target.id or c.target.pn) end
  return string.format("%s who=%s tgt=%s", c.verb, w, t)
end

print("orders.lua — parser")

check("attack 5",              shape(P("attack 5")) == "attack who=auto tgt=pill:5", shape(P("attack 5")))
check("sweep 7 (= capture)",   shape(P("sweep 7")) == "capture who=auto tgt=pill:7", shape(P("sweep 7")))
check("capture pill 7",        shape(P("capture pill 7")) == "capture who=auto tgt=pill:7", shape(P("capture pill 7")))
check("defend 5",              shape(P("defend 5")) == "defend who=auto tgt=pill:5", shape(P("defend 5")))
check("defend pill 5",         shape(P("defend pill 5")) == "defend who=auto tgt=pill:5", shape(P("defend pill 5")))
-- DEFEND TAKES A PILL: a base target is turned down, whoever it is aimed at.
check("defend base 3 rejected", shape(P("defend base 3")) == "reply:defend takes a pill", shape(P("defend base 3")))
check("all attack 7",          shape(P("all attack 7")) == "attack who=all tgt=pill:7", shape(P("all attack 7")))
-- `last` — the third who-word.  The parser only marks the line; the set of
-- bots is worked out in on_chat, which is what the runtime block below tests.
check("last attack 7",         shape(P("last attack 7")) == "attack who=last tgt=pill:7", shape(P("last attack 7")))
check("last cancel",           shape(P("last cancel")) == "cancel who=last tgt=-", shape(P("last cancel")))
check("last defend 9",         shape(P("last defend 9")) == "defend who=last tgt=pill:9", shape(P("last defend 9")))
check("LAST ATTACK 7 (case)",  shape(P("LAST ATTACK 7")) == "attack who=last tgt=pill:7", shape(P("LAST ATTACK 7")))
-- `last` names a set on its own, so it cannot share the who slot with a name.
check("socrates last attack 5 rejected",
                               shape(P("socrates last attack 5")) == "reply:last or a name, not both", shape(P("socrates last attack 5")))
check("last socrates attack 5 rejected",
                               shape(P("last socrates attack 5")) == "reply:last or a name, not both", shape(P("last socrates attack 5")))
check("last alone -> didn't understand",
                               shape(P("last")) == "reply:didn't understand", shape(P("last")))
check("nearby defend base 3 rejected", shape(P("nearby defend base 3")) == "reply:defend takes a pill", shape(P("nearby defend base 3")))
check("socrates attack 5",     shape(P("socrates attack 5")) == "attack who=names(1) tgt=pill:5", shape(P("socrates attack 5")))
check("soc attack 5 (prefix)", shape(P("soc attack 5")) == "attack who=names(1) tgt=pill:5", shape(P("soc attack 5")))
check("socrtes attack 5 (typo)", shape(P("socrtes attack 5")) == "attack who=names(1) tgt=pill:5", shape(P("socrtes attack 5")))
check("SOCRATES ATTACK 5 (case)", shape(P("SOCRATES ATTACK 5")) == "attack who=names(1) tgt=pill:5", shape(P("SOCRATES ATTACK 5")))
check("socrates plato attack 5", shape(P("socrates plato attack 5")) == "attack who=names(1,4) tgt=pill:5", shape(P("socrates plato attack 5")))
check("bruce (word of a two-word name, bare = select)",
                               shape(P("bruce")) == "select:3", shape(P("bruce")))
check("socrates plato (select set)",
                               shape(P("socrates plato")) == "select:1,4", shape(P("socrates plato")))
check("ambiguous who -> 'X or Y?'",
                               shape(P("s attack 5")) == "reply:Socrates or Seneca?", shape(P("s attack 5")))
check("ambiguous bare name -> 'X or Y?'",
                               shape(P("s")) == "reply:Socrates or Seneca?", shape(P("s")))
check("attack <enemy tank name>",
                               shape(P("attack hannibal")) == "attack who=auto tgt=tank:7", shape(P("attack hannibal")))
check("cancel",                shape(P("cancel")) == "cancel who=auto tgt=-", shape(P("cancel")))
check("cancel all",            shape(P("cancel all")) == "cancel who=auto tgt=all:nil", shape(P("cancel all")))
check("cancel socrates",       shape(P("cancel socrates")) == "cancel who=auto tgt=tank:1", shape(P("cancel socrates")))
check("retreat",               shape(P("retreat")) == "retreat who=auto tgt=-", shape(P("retreat")))
check("socrates retreat",      shape(P("socrates retreat")) == "retreat who=names(1) tgt=-", shape(P("socrates retreat")))
check("decoy -> not yet",      shape(P("decoy pill 5")) == "reply:decoy: not yet", shape(P("decoy pill 5")))
check("nevermind",             shape(P("nevermind")) == "clear_select", shape(P("nevermind")))
check("never mind",            shape(P("never mind")) == "clear_select", shape(P("never mind")))
check("!attack 5 (forced)",    shape(P("!attack 5")) == "attack who=auto tgt=pill:5", shape(P("!attack 5")))
check("!attack 5 sets forced", P("!attack 5").forced == true, tostring(P("!attack 5").forced))
check("plain chat ignored",    P("anyone got a spare pillbox over there") == nil, shape(P("anyone got a spare pillbox over there")))
check("plain chat ignored 2",  P("hello there") == nil, shape(P("hello there")))
check("an ack line is ignored", P("Got it! attack_pill #5") == nil, shape(P("Got it! attack_pill #5")))
check("an /info verb is ignored", P("/info state goal=explore") == nil, shape(P("/info state goal=explore")))
check("unknown verb, known shape -> didn't understand",
                               shape(P("all bombard 5")) == "reply:didn't understand", shape(P("all bombard 5")))
check("unknown verb after a name -> didn't understand",
                               shape(P("socrates bombard 5")) == "reply:didn't understand", shape(P("socrates bombard 5")))
check("forced nonsense -> didn't understand",
                               shape(P("!wibble")) == "reply:didn't understand", shape(P("!wibble")))
check("attack with no target -> didn't understand",
                               shape(P("attack")) == "reply:didn't understand", shape(P("attack")))

print("orders.lua — name matcher")
local function m(w)
  local pn, err, cands = ORD.match_name(w, ROSTER)
  if pn then return tostring(pn) end
  if err == "ambiguous" then return cands[1] .. "|" .. cands[2] end
  return "unknown"
end
check("exact",        m("socrates") == "1", m("socrates"))
check("case",         m("SoCrAtEs") == "1", m("SoCrAtEs"))
check("prefix",       m("plat") == "4", m("plat"))
check("word",         m("lee") == "3", m("lee"))
check("word prefix",  m("bru") == "3", m("bru"))
check("typo d=1",     m("socrtes") == "1", m("socrtes"))
check("typo d=2",     m("sokrats") == "1", m("sokrats"))
check("ambiguous",    m("s") == "Socrates|Seneca", m("s"))
check("unknown",      m("zaphod") == "unknown", m("zaphod"))
check("exact beats fuzzy", m("plato") == "4", m("plato"))

print("orders.lua — team check")
-- on_chat returns false without touching state when the sender is not an
-- ally: an enemy typing "attack 5" in all chat does nothing, no reply.
local st = { player_number = 1, tick = 0, goal = {} }
local took = ORD.on_chat(st, { pills = {}, bases = {} }, { allies = 0 },
                         9, "attack 5", 0, false, false)
check("enemy sender ignored", took == false and st.orders == nil, tostring(took))
-- A bot ally's own chatter is not read as an order unless it is forced with !
local took2 = ORD.on_chat(st, { pills = {}, bases = {} }, { allies = 0 },
                          2, "attack 5", 0, true, true)
check("bot ally chatter needs !", took2 == false, tostring(took2))

print("orders.lua — ack pools")
check("pool: philosophers", ORD.ack_pool("Socrates") == "philosophers", ORD.ack_pool("Socrates"))
check("pool: martial",      ORD.ack_pool("Bruce Lee") == "martial", ORD.ack_pool("Bruce Lee"))
check("pool: classic",      ORD.ack_pool("HAL-9000") == "classic", ORD.ack_pool("HAL-9000"))
check("pool: generals",     ORD.ack_pool("Sun Tzu") == "generals", ORD.ack_pool("Sun Tzu"))
check("pool: plain",        ORD.ack_pool("Bot-03") == "plain", ORD.ack_pool("Bot-03"))
check("pool: plain (nil)",  ORD.ack_pool(nil) == "plain", ORD.ack_pool(nil))
check("ack is from the pool", (function()
  math.randomseed(42)
  local a = ORD.ack_for("Socrates")
  for _, v in ipairs(ORD.ACKS.philosophers) do if v == a then return true end end
  return false
end)(), "?")


-- =========================================================================
-- STAGE 2 — team settings, help, and the ping rules
-- =========================================================================

print("orders.lua — focus / take")
check("focus bases",      shape(P("focus bases"))      == "set:focus=bases", shape(P("focus bases")))
check("take bases",       shape(P("take bases"))       == "set:focus=bases", shape(P("take bases")))
check("focus base",       shape(P("focus base"))       == "set:focus=bases", shape(P("focus base")))
check("focus pills",      shape(P("focus pills"))      == "set:focus=pills", shape(P("focus pills")))
check("take pills",       shape(P("take pills"))       == "set:focus=pills", shape(P("take pills")))
check("focus pill",       shape(P("focus pill"))       == "set:focus=pills", shape(P("focus pill")))
check("focus pillbox",    shape(P("focus pillbox"))    == "set:focus=pills", shape(P("focus pillbox")))
check("focus pillboxes",  shape(P("focus pillboxes"))  == "set:focus=pills", shape(P("focus pillboxes")))
check("FOCUS BASES (case)", shape(P("FOCUS BASES"))    == "set:focus=bases", shape(P("FOCUS BASES")))
check("focus off",        shape(P("focus off"))        == "set:focus=off",   shape(P("focus off")))
check("focus nonsense",   shape(P("focus wibble"))     == "reply:didn't understand", shape(P("focus wibble")))

print("orders.lua — reposition switch")
check("reposition on",    shape(P("reposition on"))    == "set:reposition=true",  shape(P("reposition on")))
check("reposition off",   shape(P("reposition off"))   == "set:reposition=false", shape(P("reposition off")))
check("repositioning on", shape(P("repositioning on")) == "set:reposition=true",  shape(P("repositioning on")))
check("reposition alone", shape(P("reposition"))       == "reply:didn't understand", shape(P("reposition")))
check("repositioning off",shape(P("repositioning off")) == "set:reposition=false", shape(P("repositioning off")))
check("repositioning alone", shape(P("repositioning"))  == "reply:didn't understand", shape(P("repositioning")))
-- A SUBJECT IN FRONT OF A SETTING is allowed and ignored: both settings are
-- team-wide, so the subject cannot mean anything and turning the line down
-- would read as a refusal.
check("socrates focus bases",  shape(P("socrates focus bases"))    == "set:focus=bases", shape(P("socrates focus bases")))
check("socrates plato focus pills",
                               shape(P("socrates plato focus pills")) == "set:focus=pills", shape(P("socrates plato focus pills")))
check("all focus off",         shape(P("all focus off"))           == "set:focus=off", shape(P("all focus off")))
check("nearby repositioning on",
                               shape(P("nearby repositioning on"))  == "set:reposition=true", shape(P("nearby repositioning on")))
check("last reposition off",   shape(P("last reposition off"))      == "set:reposition=false", shape(P("last reposition off")))
check("socrates repositioning on",
                               shape(P("socrates repositioning on")) == "set:reposition=true", shape(P("socrates repositioning on")))
check("a subject with junk after it is still nonsense",
                               shape(P("socrates focus wibble"))    == "reply:didn't understand", shape(P("socrates focus wibble")))

print("orders.lua — bot pings switch")
check("bot pings on",  shape(P("bot pings on"))  == "set:bot_pings=true",  shape(P("bot pings on")))
check("bot pings off", shape(P("bot pings off")) == "set:bot_pings=false", shape(P("bot pings off")))
check("botpings on",   shape(P("botpings on"))   == "set:bot_pings=true",  shape(P("botpings on")))
check("botpings off",  shape(P("botpings off"))  == "set:bot_pings=false", shape(P("botpings off")))
check("BOT PINGS ON (case)", shape(P("BOT PINGS ON")) == "set:bot_pings=true", shape(P("BOT PINGS ON")))
check("bot pings alone",  shape(P("bot pings")) == "reply:didn't understand", shape(P("bot pings")))
check("bot pings wibble", shape(P("bot pings wibble")) == "reply:didn't understand", shape(P("bot pings wibble")))
-- A subject in front is allowed and ignored, the same as focus: the setting
-- is team-wide, so the subject cannot mean anything.
check("socrates bot pings on",
      shape(P("socrates bot pings on")) == "set:bot_pings=true", shape(P("socrates bot pings on")))
check("all botpings off",
      shape(P("all botpings off")) == "set:bot_pings=false", shape(P("all botpings off")))

print("orders.lua — bot chat switch")
check("bot chat on",  shape(P("bot chat on"))  == "set:bot_chat=true",  shape(P("bot chat on")))
check("bot chat off", shape(P("bot chat off")) == "set:bot_chat=false", shape(P("bot chat off")))
check("botchat on",   shape(P("botchat on"))   == "set:bot_chat=true",  shape(P("botchat on")))
check("botchat off",  shape(P("botchat off"))  == "set:bot_chat=false", shape(P("botchat off")))
check("BOT CHAT OFF (case)", shape(P("BOT CHAT OFF")) == "set:bot_chat=false", shape(P("BOT CHAT OFF")))
check("bot chat alone",  shape(P("bot chat")) == "reply:didn't understand", shape(P("bot chat")))
check("bot chat wibble", shape(P("bot chat wibble")) == "reply:didn't understand", shape(P("bot chat wibble")))
check("socrates bot chat off",
      shape(P("socrates bot chat off")) == "set:bot_chat=false", shape(P("socrates bot chat off")))
check("all botchat on",
      shape(P("all botchat on")) == "set:bot_chat=true", shape(P("all botchat on")))
-- The two latches are separate words and must not be read as each other.
check("bot pings is not bot chat",
      shape(P("bot pings off")) == "set:bot_pings=false", shape(P("bot pings off")))

-- =========================================================================
-- A COUNT IS THE FOURTH WHO-WORD: "4 attack 5" = the four bots closest to
-- pill 5.  The parser only marks the number; the auction already ranks every
-- free bot by travel price to the target, so `want = N` picks the N nearest.
-- =========================================================================
print("orders.lua — a count who-word")
check("4 attack 5",     shape(P("4 attack 5")) == "attack who=count[4] tgt=pill:5", shape(P("4 attack 5")))
check("1 attack 5",     shape(P("1 attack 5")) == "attack who=count[1] tgt=pill:5", shape(P("1 attack 5")))
check("16 attack 5",    shape(P("16 attack 5")) == "attack who=count[16] tgt=pill:5", shape(P("16 attack 5")))
check("3 defend pill 9", shape(P("3 defend pill 9")) == "defend who=count[3] tgt=pill:9", shape(P("3 defend pill 9")))
check("2 capture base 3", shape(P("2 capture base 3")) == "capture who=count[2] tgt=base:3", shape(P("2 capture base 3")))
check("2 attack hannibal", shape(P("2 attack hannibal")) == "attack who=count[2] tgt=tank:7", shape(P("2 attack hannibal")))
-- Out of range is a mistake, not an order, and it is ANSWERED: the line has
-- a verb in it, so the sender is plainly talking to the bots.
check("0 attack 5 rejected",  shape(P("0 attack 5")) == "reply:didn't understand", shape(P("0 attack 5")))
check("17 attack 5 rejected", shape(P("17 attack 5")) == "reply:didn't understand", shape(P("17 attack 5")))
-- A NUMBER WITH NO VERB BEHIND IT IS ORDINARY CHAT.  Without this the gate
-- would read half the numbers people type at each other as orders.
check("'5 more shells please' is chat", P("5 more shells please") == nil, shape(P("5 more shells please")))
check("'3' alone is chat",              P("3") == nil, shape(P("3")))
check("'2 pills left' is chat",         P("2 pills left") == nil, shape(P("2 pills left")))
-- A count cannot be a name AND a count, so the count only reads when the
-- number is not a bot's name (tested against a digit-named roster below).
check("count does not shadow a real name", (function()
  local R2 = { { pn = 1, name = "4" }, { pn = 2, name = "Plato" } }
  return shape(ORD.parse("4 attack 5", R2, R2)) == "attack who=names(1) tgt=pill:5"
end)(), shape((function()
  local R2 = { { pn = 1, name = "4" }, { pn = 2, name = "Plato" } }
  return ORD.parse("4 attack 5", R2, R2)
end)()))
-- "4 attack 5" and "attack 5" are ONE job on pill 5, so they share an order
-- id: the count line grows the first order instead of opening a rival one.
check("a count shares the plain order's id",
      ORD.order_id(0, P("4 attack 5")) == ORD.order_id(0, P("attack 5")),
      tostring(ORD.order_id(0, P("4 attack 5"))))
check("a count is still a different order from `all`",
      ORD.order_id(0, P("4 attack 5")) ~= ORD.order_id(0, P("all attack 5")), "?")

-- =========================================================================
-- "closest" — THE PILL NEAREST THE SENDER.  The parser marks it; the pill
-- number is chosen in on_chat, where the sender's tile is known.
-- =========================================================================
print("orders.lua — the closest target word")
local function closest_shape(t)
  local c = P(t)
  if not c then return "nil" end
  if c.reply then return "reply:" .. c.reply end
  if not c.target then return "no target" end
  return string.format("%s %s closest=%s", c.verb, c.target.kind,
                       tostring(c.target.closest))
end
check("attack closest",       closest_shape("attack closest") == "attack pill closest=true", closest_shape("attack closest"))
check("attack closest pill",  closest_shape("attack closest pill") == "attack pill closest=true", closest_shape("attack closest pill"))
check("attack pill closest",  closest_shape("attack pill closest") == "attack pill closest=true", closest_shape("attack pill closest"))
check("capture closest",      closest_shape("capture closest") == "capture pill closest=true", closest_shape("capture closest"))
check("defend closest",       closest_shape("defend closest") == "defend pill closest=true", closest_shape("defend closest"))
check("nearest is the same word", closest_shape("attack nearest") == "attack pill closest=true", closest_shape("attack nearest"))
check("4 attack closest",     shape(P("4 attack closest")) == "attack who=count[4] tgt=pill:nil", shape(P("4 attack closest")))
check("all attack closest",   shape(P("all attack closest")) == "attack who=all tgt=pill:nil", shape(P("all attack closest")))
check("socrates attack closest",
      shape(P("socrates attack closest")) == "attack who=names(1) tgt=pill:nil", shape(P("socrates attack closest")))
-- CLOSEST IS A PILL WORD.  A base has a number on the map the same way a
-- pill does, so "closest base" is turned down in words rather than quietly
-- redirected onto a pill.
check("closest base rejected", closest_shape("attack closest base") == "reply:closest takes a pill", closest_shape("attack closest base"))
check("base closest rejected", closest_shape("attack base closest") == "reply:closest takes a pill", closest_shape("attack base closest"))
-- A bare "closest" is not an order at all: no verb, so it is ordinary chat.
check("'closest' alone is chat", P("closest") == nil, shape(P("closest")))

print("orders.lua — help")
check("help",             shape(P("help")) == "help", shape(P("help")))
check("help with junk",   shape(P("help me")) == "reply:didn't understand", shape(P("help me")))
check("help: 4 lines",    #ORD.HELP == 4, tostring(#ORD.HELP))
check("help line 1 lists the last and count who-words",
      ORD.HELP[1]:find("all|nearby|last|N|bot name", 1, true) ~= nil, ORD.HELP[1])
check("help line 1 lists the closest target",
      ORD.HELP[1]:find("closest", 1, true) ~= nil, ORD.HELP[1])
check("help line 2 lists the bot chat latch",
      ORD.HELP[2]:find("bot chat on|off", 1, true) ~= nil, ORD.HELP[2])
check("help lines fit the 128-byte chat max", (function()
  for _, l in ipairs(ORD.HELP) do if #l > 128 then return false end end
  return true
end)(), "?")
-- The game-start banner is gone: the lobby says it now, out of announce.txt.
check("no game-start banner constants",
      ORD.BANNER == nil and ORD.BANNER_REPO == nil, "?")

-- =========================================================================
-- PING RULES.  A fake world: two pills, one base, three tanks.
-- cpathfinder's Dijkstra slate is a C call that does not exist outside the
-- game, so the travel price is stubbed — the auction is not what these test.
-- =========================================================================
_G.OBJECT_TANK    = 1
_G.OBJECT_HOSTILE = 0x80
local cpf = require("cpathfinder")
cpf.smart_cost_dij_only = function() return nil end
-- No route search has finished: a go-there order's reach check
-- (ORDER_GOTO_RETARGET_UNREACHABLE) waits.  The retarget tests swap these.
cpf.dijkstra_status  = function() return false, false end
cpf.dijkstra_cost_at = function() return 1e30 end

local function W()
  return {
    pills = {
      [5] = { mx = 20, my = 20, owner = "hostile",  health = 10 },
      [7] = { mx = 40, my = 40, owner = "hostile",  health = 0  },
      [9] = { mx = 60, my = 60, owner = "friendly", health = 12 },
    },
    bases = {
      [3] = { mx = 30, my = 30, owner = "neutral"  },
      [4] = { mx = 50, my = 50, owner = "friendly" },
    },
  }
end
-- me = p1 at (10,10).  p2 is an ally bot at (12,12).  p7 is an enemy tank at
-- (14,14).  Objects never include our own tank (the engine leaves it out).
local function I(extra)
  local i = {
    tankx = 10 * 256 + 128, tanky = 10 * 256 + 128,
    player_number = 1, allies = 0x16, player_bots = 0x16,
    player_names = { [1] = "Andrew", [2] = "Socrates", [3] = "Seneca",
                     [5] = "Plato", [8] = "Hannibal" },
    man_status = 0, shells = 40, armour = 40, objects = {
      { type = 1, idnum = 2, x = 12 * 256, y = 12 * 256, info = 0 },
      { type = 1, idnum = 7, x = 14 * 256, y = 14 * 256, info = 0x80 },
    },
    events = {},
  }
  for k, v in pairs(extra or {}) do i[k] = v end
  return i
end
local function ST()
  return { player_number = 1, tick = 100, goal = {}, stuck_for = 0 }
end

print("orders.lua — ping tile matching")
local st, w, inf = ST(), W(), I()
check("exact tile: the pill",
      (ORD.resolve_ping(st, w, inf, 20, 20) or {}).class == "pill",
      tostring((ORD.resolve_ping(st, w, inf, 20, 20) or {}).class))
check("exact tile: our own tank is an ally bot",
      (ORD.resolve_ping(st, w, inf, 10, 10) or {}).pn == 1,
      tostring((ORD.resolve_ping(st, w, inf, 10, 10) or {}).pn))
check("exact tile: an ally bot",
      (ORD.resolve_ping(st, w, inf, 12, 12) or {}).class == "allybot",
      tostring((ORD.resolve_ping(st, w, inf, 12, 12) or {}).class))
check("exact tile: an enemy tank",
      (ORD.resolve_ping(st, w, inf, 14, 14) or {}).class == "enemytank",
      tostring((ORD.resolve_ping(st, w, inf, 14, 14) or {}).class))
check("open ground resolves to nothing",
      ORD.resolve_ping(st, w, inf, 100, 100) == nil, "?")
-- THE RING IS FOR TANKS ONLY (Andrew, Sep 15).  He pinged one square off a
-- pillbox to send a decoy to that square and the bot read it as defend_pill.
-- A pill and a base never move and you can put the marker right on them, so
-- beside one is not it: the ping falls through to open ground and means "go
-- there".  A TANK moves while the ping is in flight, so its ring stays.
check("ring: a neighbour of the pill is NOT the pill",
      ORD.resolve_ping(st, w, inf, 21, 20) == nil,
      tostring((ORD.resolve_ping(st, w, inf, 21, 20) or {}).class))
check("ring: a neighbour of a base is NOT the base",
      ORD.resolve_ping(st, w, inf, 31, 30) == nil,
      tostring((ORD.resolve_ping(st, w, inf, 31, 30) or {}).class))
check("ring: a neighbour of an ally bot IS that bot",
      (function()
         local h = ORD.resolve_ping(st, w, inf, 12, 11)
         return h and h.class == "allybot" and h.pn == 2 and h.exact == false
       end)(), tostring((ORD.resolve_ping(st, w, inf, 12, 11) or {}).class))
check("ring: a neighbour of an enemy tank IS that tank",
      (function()
         local h = ORD.resolve_ping(st, w, inf, 15, 14)
         return h and h.class == "enemytank" and h.pn == 7 and h.exact == false
       end)(), tostring((ORD.resolve_ping(st, w, inf, 15, 14) or {}).class))
check("exact still finds the pill",
      (ORD.resolve_ping(st, w, inf, 20, 20) or {}).exact == true, "?")
-- EXACT BEATS RING: p2's tank is at (12,12) and p1's at (10,10); a ping on
-- (11,11) sits in BOTH rings, but a ping on (12,12) must pick p2 alone.
check("exact beats ring: two tanks a tile apart",
      (function()
         local h = ORD.resolve_ping(st, w, inf, 12, 12)
         return h and h.pn == 2 and h.exact == true
       end)(), "?")
-- RING PICKS THE NEARER: from (13,13) the enemy tank at (14,14) is diagonal
-- (d=2) and the ally at (12,12) is diagonal too (d=2) -- so the tie breaks on
-- player number and the ALLY (p2) wins.  From (13,14) the enemy is
-- orthogonal (d=1) and the ally is (d=5), so the enemy wins.
check("ring tie breaks on player number",
      (function()
         local h = ORD.resolve_ping(st, w, inf, 13, 13)
         return h and h.pn == 2
       end)(), "?")
check("ring picks the nearer of two",
      (function()
         local h = ORD.resolve_ping(st, w, inf, 13, 14)
         return h and h.pn == 7 and h.class == "enemytank"
       end)(), "?")

print("orders.lua — ping verb table")
local function pv(mx, my)
  local c = ORD.ping_command(ORD.resolve_ping(st, w, inf, mx, my), mx, my)
  if not c then return "nil" end
  if c.select_pn then return "select:" .. c.select_pn end
  local t = c.target or {}
  return c.verb .. ":" .. (t.kind or "-") .. ":" .. tostring(t.id or t.pn or "-")
end
check("enemy live pill -> attack",   pv(20, 20) == "attack:pill:5",   pv(20, 20))
check("dead pill -> capture",        pv(40, 40) == "capture:pill:7",  pv(40, 40))
check("our pill -> defend",          pv(60, 60) == "defend:pill:9",   pv(60, 60))
check("neutral base -> capture",     pv(30, 30) == "capture:base:3",  pv(30, 30))
check("our base -> nothing",         pv(50, 50) == "nil",             pv(50, 50))
check("enemy tank -> attack",        pv(14, 14) == "attack:tank:7",   pv(14, 14))
check("ally bot -> select",          pv(12, 12) == "select:2",        pv(12, 12))
check("open ground -> go there",     pv(100, 99) == "goto:here:" .. (100 * 256 + 99), pv(100, 99))
-- BESIDE a pill is open ground, which is the decoy Andrew was trying to send.
check("beside a pill -> go there",   pv(21, 20) == "goto:here:" .. (21 * 256 + 20), pv(21, 20))
check("beside a base -> go there",   pv(31, 30) == "goto:here:" .. (31 * 256 + 30), pv(31, 30))
check("beside an ally bot -> select", pv(12, 11) == "select:2",       pv(12, 11))
check("beside an enemy tank -> attack", pv(15, 14) == "attack:tank:7", pv(15, 14))

print("orders.lua — ping events")
-- The engine hands the brain [sender, kind, xHi, xLo, yHi, yLo] in WORLD
-- units.  These build that shape by hand.
_G.EVENT_PING = 13
_G.PING_KIND_CAUTION = 1
_G.PING_KIND_BOT_COMMAND = 5
local function ping(kind, sender, mx, my)
  local wx, wy = mx * 256 + 128, my * 256 + 128
  return { type = 13, data = { sender, kind,
           math.floor(wx / 256), wx % 256, math.floor(wy / 256), wy % 256 } }
end

-- SELECT by ping: p1 is pinged, so p1 answers "Awaiting command".
st, w, inf = ST(), W(), I()
inf.events = { ping(5, 0, 10, 10) }
inf.allies = 0x17   -- p0 (the human) is an ally too
ORD.on_events(st, w, inf, 100)
check("select ping: selected",
      st.orders and st.orders.sel and st.orders.sel.pns[1] == 1,
      st.orders and st.orders.sel and tostring(st.orders.sel.pns[1]) or "nil")
check("select ping: answers",
      st.orders.say[1] == "Awaiting command", tostring(st.orders.say[1]))

-- An ENEMY's ping does nothing at all.
st, w, inf = ST(), W(), I()
inf.events = { ping(5, 9, 10, 10) }
ORD.on_events(st, w, inf, 100)
check("enemy ping ignored", st.orders == nil or st.orders.sel == nil, "?")

-- A bot ping on an enemy pill opens an auction, and a SECOND ping in its 3x3
-- grows the order to two bots instead of opening a second order.
st, w, inf = ST(), W(), I()
inf.allies = 0x17
inf.events = { ping(5, 0, 20, 20) }
ORD.on_events(st, w, inf, 100)
local oid = next(st.orders.auctions)
check("bot ping opens ONE auction",
      oid ~= nil and st.orders.auctions[oid].want == 1,
      oid and tostring(st.orders.auctions[oid].want) or "nil")
inf.events = { ping(5, 0, 21, 20) }
ORD.on_events(st, w, inf, 110)
check("repeat ping in the 3x3 grows the SAME order",
      st.orders.auctions[oid] ~= nil and st.orders.auctions[oid].want == 2,
      st.orders.auctions[oid] and tostring(st.orders.auctions[oid].want) or "nil")
check("repeat ping opens no second order",
      (function()
         local n = 0
         for _ in pairs(st.orders.known) do n = n + 1 end
         return n == 1
       end)(), "?")

-- CAUTION on our own tank with NO order = retreat.  With an order = cancel.
st, w, inf = ST(), W(), I()
inf.allies = 0x17
inf.events = { ping(1, 0, 10, 10) }
ORD.on_events(st, w, inf, 100)
check("caution on a bot with no order -> retreat",
      st.orders.held ~= nil and st.orders.held.kind == "take_cover",
      st.orders.held and st.orders.held.kind or "nil")
inf.events = { ping(1, 0, 10, 10) }
ORD.on_events(st, w, inf, 120)
check("caution on a bot holding an order -> cancel",
      st.orders.held == nil, "?")

-- CAUTION in the 3x3 of an order's TARGET releases the group.
st, w, inf = ST(), W(), I()
inf.allies = 0x17
st.orders = nil
-- player_names is indexed pn+1, so THIS bot (p1) is "Socrates": the order is
-- addressed straight at us, no auction.
ORD.on_chat(st, w, inf, 0, "socrates attack 5", 100, true, false)
check("a chat order addressed by name is held",
      st.orders.held ~= nil and st.orders.held.kind == "attack_pill"
      and st.orders.held.tid == 5,
      st.orders.held and st.orders.held.kind or "nil")
inf.events = { ping(1, 0, 21, 21) }
ORD.on_events(st, w, inf, 130)
check("caution near the target releases the order",
      st.orders.held == nil and st.orders.known[1] == nil, "?")

-- A CAUTION BESIDE A PILL NOBODY WAS SENT TO DOES NOTHING.  The cancel is
-- about the ORDER, not about what stands on the tile, so with no order on
-- that place the caution starts nothing and says nothing.
st, w, inf = ST(), W(), I()
inf.allies = 0x17
inf.events = { ping(1, 0, 21, 20) }
ORD.on_events(st, w, inf, 100)
check("caution beside a pill with no order does nothing",
      st.orders == nil
      or (st.orders.held == nil and #(st.orders.say or {}) == 0),
      tostring(st.orders and st.orders.held and st.orders.held.kind))

print("orders.lua — the speaking bot")
check("speaker = the lowest bot player number",
      ORD.speaker({ player_number = 1 }, I()) == 1,
      tostring(ORD.speaker({ player_number = 1 }, I())))
check("speaker is the same answer from every bot",
      ORD.speaker({ player_number = 5 }, I()) == 1,
      tostring(ORD.speaker({ player_number = 5 }, I())))

print("orders.lua — settings over chat (the runtime path)")
st, w, inf = ST(), W(), I()
inf.allies = 0x17
ORD.on_chat(st, w, inf, 0, "focus bases", 200, true, false)
check("focus bases latches", st._focus == "bases", tostring(st._focus))
check("the speaking bot confirms it",
      st.orders.say[1] == "Focus: bases.", tostring(st.orders.say[1]))
check("and puts it on the wire",
      st.orders.out[1] == "/info obf 1", tostring(st.orders.out[1]))
ORD.on_chat(st, w, inf, 0, "focus off", 210, true, false)
check("focus off clears it", st._focus == nil, tostring(st._focus))
ORD.on_chat(st, w, inf, 0, "reposition on", 220, true, false)
check("reposition on latches", st._repo_override == true, tostring(st._repo_override))
check("reposition on is not blocked",
      ORD.reposition_human_blocked(st) == false, "?")
ORD.on_chat(st, w, inf, 0, "reposition off", 230, true, false)
check("reposition off latches", st._repo_override == false, tostring(st._repo_override))
check("reposition off is blocked",
      ORD.reposition_human_blocked(st) == true, "?")
-- a late joiner latching the same values off the wire
local st2 = ST()
ORD.rx(1, "/info obf 2", 300, st2)
ORD.rx(1, "/info obp 1", 300, st2)
ORD.update(st2, W(), I({ allies = 0x17 }), 300)
check("a late bot latches focus from the verb", st2._focus == "pills", tostring(st2._focus))
check("a late bot latches reposition from the verb", st2._repo_override == true, tostring(st2._repo_override))

st, w, inf = ST(), W(), I()
inf.allies = 0x17
ORD.on_chat(st, w, inf, 0, "help", 240, true, false)
check("help answers 4 lines", #st.orders.say == 4, tostring(#st.orders.say))

-- NOTHING is said at game start any more.  The brain's announce line and its
-- docs are lobby text files now (announce.txt / commands.txt), so a bot that
-- has heard no order stays silent through its first ticks, human ally or not.
st, w, inf = ST(), W(), I()
inf.allies = 0x17   -- p0 is a human ally (player_bots has no bit 0)
ORD.update(st, w, inf, 50)
check("no game-start line with a human ally", #st.orders.say == 0,
      tostring(#st.orders.say))
ORD.update(st, w, inf, 60)
check("still silent on the next tick", #st.orders.say == 0,
      tostring(#st.orders.say))
local st3 = ST()
ORD.update(st3, W(), I({ allies = 0x16, player_bots = 0x16 }), 50)
check("no game-start line with no human ally",
      #st3.orders.say == 0, tostring(#st3.orders.say))

-- =========================================================================
-- "bot chat off" — THE SPOKEN GOAL CONFIRMATIONS, AND ONLY THOSE.
-- The latch rides its own wire verb (obh) like the other three, and a bot
-- that joins late catches it off the heartbeat.
-- =========================================================================
print("orders.lua — bot chat off (the runtime path)")
st, w, inf = ST(), W(), I()
inf.allies = 0x17
C.BOT_CHAT_DEFAULT = SHIPPED_BOT_CHAT_DEFAULT
check("bot chat is OFF before anybody says otherwise",
      ORD.bot_chat_on(st) == false, tostring(ORD.bot_chat_on(st)))
C.BOT_CHAT_DEFAULT = true
check("the test pin turns it ON for the rest of this file",
      ORD.bot_chat_on(st) == true, tostring(ORD.bot_chat_on(st)))
ORD.on_chat(st, w, inf, 0, "bot chat off", 200, true, false)
check("bot chat off latches", ORD.bot_chat_on(st) == false, tostring(ORD.bot_chat_on(st)))
-- The confirmation of the latch ITSELF is still said: a person who has just
-- turned the chat off is owed the word that it is off.
check("the speaking bot confirms the latch",
      st.orders.say[1] == "Bot chat off.", tostring(st.orders.say[1]))
check("and puts it on the wire",
      st.orders.out[1] == "/info obh 0", tostring(st.orders.out[1]))
local n_before = #st.orders.say
ORD.on_chat(st, w, inf, 0, "socrates attack 5", 210, true, false)
check("the order is still taken with chat off",
      st.orders.held ~= nil and st.orders.held.tid == 5,
      st.orders.held and tostring(st.orders.held.tid) or "nil")
check("but the ack is NOT said", #st.orders.say == n_before,
      tostring(#st.orders.say) .. " vs " .. tostring(n_before))
-- A REPLY A PERSON IS OWED IS NEVER SILENCED.
ORD.on_chat(st, w, inf, 0, "attack", 220, true, false)
check("a 'didn't understand' still comes back with chat off",
      st.orders.say[#st.orders.say] == "didn't understand",
      tostring(st.orders.say[#st.orders.say]))
ORD.on_chat(st, w, inf, 0, "help", 230, true, false)
check("help still answers with chat off",
      #st.orders.say == n_before + 5, tostring(#st.orders.say))
-- Back on, and the ack comes back with it.
st, w, inf = ST(), W(), I()
inf.allies = 0x17
ORD.on_chat(st, w, inf, 0, "bot chat off", 300, true, false)
ORD.on_chat(st, w, inf, 0, "bot chat on", 310, true, false)
check("bot chat on latches again", ORD.bot_chat_on(st) == true, tostring(ORD.bot_chat_on(st)))
local n2 = #st.orders.say
ORD.on_chat(st, w, inf, 0, "socrates attack 5", 320, true, false)
-- The solo ack waits out the claim window (ORDER_CLAIM_TIEBREAK).
ORD.update(st, w, inf, 331)
check("the ack is said again once chat is back on",
      #st.orders.say > n2, tostring(#st.orders.say) .. " vs " .. tostring(n2))
-- A late joiner latches it off the wire, exactly like focus and bot pings.
local st4 = ST()
ORD.rx(1, "/info obh 0", 400, st4)
ORD.update(st4, W(), I({ allies = 0x17 }), 400)
check("a late bot latches bot chat from the verb",
      ORD.bot_chat_on(st4) == false, tostring(ORD.bot_chat_on(st4)))

-- =========================================================================
-- A COUNT WHO-WORD AT RUNTIME: the auction is opened with want = N, and the
-- settle hands the order to the N cheapest bids.
-- =========================================================================
print("orders.lua — a count who-word (the runtime path)")
st, w, inf = ST(), W(), I()
inf.allies = 0x17
ORD.on_chat(st, w, inf, 0, "4 attack 5", 200, true, false)
local coid = next(st.orders.auctions)
check("a count opens an auction with want = N",
      coid ~= nil and st.orders.auctions[coid].want == 4,
      coid and tostring(st.orders.auctions[coid].want) or "nil")
check("a count is a GROUP order, so it settles into the group ack path",
      (function()
         ORD.update(st, w, inf, 210)
         return st.orders.held ~= nil and st.orders.held.group == true
       end)(),
      st.orders.held and tostring(st.orders.held.group) or "nil held")
-- A plain line is still one bot.
st, w, inf = ST(), W(), I()
inf.allies = 0x17
ORD.on_chat(st, w, inf, 0, "attack 5", 200, true, false)
local aoid = next(st.orders.auctions)
check("a plain order still wants one bot",
      aoid ~= nil and st.orders.auctions[aoid].want == 1,
      aoid and tostring(st.orders.auctions[aoid].want) or "nil")
-- THE COUNT LINE GROWS AN ORDER THE BOT ALREADY HOLDS, the way a repeat ping
-- does: same id, auction re-opened for the slots still empty.
ORD.update(st, w, inf, 210)
check("the plain order is held", st.orders.held ~= nil and st.orders.held.oid == aoid, "?")
ORD.on_chat(st, w, inf, 0, "3 attack 5", 220, true, false)
check("a count line re-opens the SAME order for more bots",
      st.orders.auctions[aoid] ~= nil and st.orders.auctions[aoid].want == 3,
      st.orders.auctions[aoid] and tostring(st.orders.auctions[aoid].want) or "nil")
check("and opens no second order",
      (function()
         local n = 0
         for _ in pairs(st.orders.known) do n = n + 1 end
         return n == 1
       end)(), "?")

-- =========================================================================
-- "attack closest" AT RUNTIME: the pill nearest the PERSON WHO TYPED IT.
-- p0 is the human; the fixture leaves its tank out of info.objects, which is
-- exactly the "I cannot see you" case.
-- =========================================================================
print("orders.lua — the closest target word (the runtime path)")
-- A human tank object at a tile, added to the fixture's object list.
local function with_human(mx, my)
  local i = I()
  i.allies = 0x17
  i.objects[#i.objects + 1] = { type = 1, idnum = 0, x = mx * 256, y = my * 256, info = 0 }
  return i
end
st, w, inf = ST(), W(), I()
inf.allies = 0x17
ORD.on_chat(st, w, inf, 0, "attack closest", 200, true, false)
check("with the sender out of sight the bot says so",
      st.orders.say[1] == "can't see you", tostring(st.orders.say[1]))
check("and starts nothing", st.orders.held == nil and next(st.orders.auctions) == nil, "?")
-- Pill 5 is at (20,20) and pill 7 at (40,40); the human at (19,19) is beside 5.
st, w = ST(), W()
inf = with_human(19, 19)
ORD.on_chat(st, w, inf, 0, "attack closest", 200, true, false)
ORD.update(st, w, inf, 210)
check("the sender beside pill 5 gets pill 5",
      st.orders.held ~= nil and st.orders.held.tid == 5,
      st.orders.held and tostring(st.orders.held.tid) or "nil")
-- The same line from the other side of the map gets the other pill.
st, w = ST(), W()
inf = with_human(38, 38)
ORD.on_chat(st, w, inf, 0, "attack closest", 200, true, false)
ORD.update(st, w, inf, 210)
check("the sender beside pill 7 gets pill 7",
      st.orders.held ~= nil and st.orders.held.tid == 7,
      st.orders.held and tostring(st.orders.held.tid) or "nil")
-- ATTACK NEVER PICKS ONE OF OUR OWN PILLS, even when the sender is standing
-- on it: pill 9 at (60,60) is friendly, so a human at (60,61) still gets 7.
st, w = ST(), W()
inf = with_human(60, 61)
ORD.on_chat(st, w, inf, 0, "attack closest", 200, true, false)
ORD.update(st, w, inf, 210)
check("attack closest skips our own pills",
      st.orders.held ~= nil and st.orders.held.tid == 7,
      st.orders.held and tostring(st.orders.held.tid) or "nil")
-- DEFEND LOOKS THE OTHER WAY: ours only, so the same tile gets pill 9.
st, w = ST(), W()
inf = with_human(60, 61)
ORD.on_chat(st, w, inf, 0, "defend closest", 200, true, false)
ORD.update(st, w, inf, 210)
check("defend closest takes one of OUR pills",
      st.orders.held ~= nil and st.orders.held.tid == 9,
      st.orders.held and tostring(st.orders.held.tid) or "nil")
-- THE LAST KNOWN POSITION. The human is seen on one think and gone on the
-- next; the line still resolves against where the bot last saw them.
st, w = ST(), W()
inf = with_human(19, 19)
ORD.update(st, w, inf, 200)                      -- remembers p0 at (19,19)
local gone = I()
gone.allies = 0x17                               -- p0 is not in the object list
ORD.on_chat(st, w, gone, 0, "attack closest", 210, true, false)
ORD.update(st, w, gone, 220)
check("a sender who drove out of sight still resolves",
      st.orders.held ~= nil and st.orders.held.tid == 5,
      st.orders.held and tostring(st.orders.held.tid) or "nil")
-- A COUNT AND `closest` ON ONE LINE — the README's "4 attack closest".
st, w = ST(), W()
inf = with_human(19, 19)
ORD.on_chat(st, w, inf, 0, "4 attack closest", 200, true, false)
local xoid = next(st.orders.auctions)
check("'4 attack closest' wants 4 bots on the pill beside the sender",
      xoid ~= nil and st.orders.auctions[xoid].want == 4
      and st.orders.auctions[xoid].spec.tid == 5,
      xoid and (tostring(st.orders.auctions[xoid].want) .. "/" ..
                tostring(st.orders.auctions[xoid].spec.tid)) or "nil")

-- =========================================================================
-- THREE SHOTS = GO THERE.  Three of one player's shells that run their full
-- range and land on one open square inside two seconds are an order; the
-- server spots them and injects "!goto <mx> <my>" with the SHOOTER as the
-- sender.  The parser takes that line from any ally, and only with the "!".
-- =========================================================================
print("orders.lua — three shots = go there")
local HERE = 100 * 256 + 99
check("!goto 100 99",
      shape(P("!goto 100 99")) == "goto who=ping tgt=here:" .. HERE,
      shape(P("!goto 100 99")))
check("goto without the ! is not an order",
      P("goto 100 99") == nil, shape(P("goto 100 99")))
check("!goto off the map",
      shape(P("!goto 300 4")) == "reply:didn't understand", shape(P("!goto 300 4")))
check("!goto with no square",
      shape(P("!goto")) == "reply:didn't understand", shape(P("!goto")))
check("!goto with one number",
      shape(P("!goto 40")) == "reply:didn't understand", shape(P("!goto 40")))
check("!goto with four numbers",
      shape(P("!goto 100 99 24")) == "reply:didn't understand",
      shape(P("!goto 100 99 24")))
check("!goto with a shooter tile off the map",
      shape(P("!goto 100 99 24 400")) == "reply:didn't understand",
      shape(P("!goto 100 99 24 400")))

-- The long form the SERVER sends carries the shooter's own tile, and that is
-- what the range rule reads.  The short form -- a human typing it -- has no
-- shooter tile and keeps the old rule.
check("the long form names the shooter's tile",
      P("!goto 100 99 24 25").who.from_mx == 24
      and P("!goto 100 99 24 25").who.from_my == 25,
      tostring(P("!goto 100 99 24 25").who.from_mx))
check("the long form uses the shooter's view",
      P("!goto 100 99 24 25").who.near == C.ORDER_SHOT_VIEW_TILES,
      tostring(P("!goto 100 99 24 25").who.near))
check("the short form keeps the old ten tiles",
      P("!goto 100 99").who.near == C.ORDER_NEARBY_TILES
      and P("!goto 100 99").who.from_mx == nil,
      tostring(P("!goto 100 99").who.near))
check("both forms name the same square",
      shape(P("!goto 100 99 24 25")) == "goto who=ping tgt=here:" .. HERE,
      shape(P("!goto 100 99 24 25")))

-- The id is the one a bot ping on the same square from the same sender
-- derives, so a ping and a burst of shots land on ONE order.
check("the id matches a ping on the same square",
      ORD.order_id(0, P("!goto 100 99")) ==
      ORD.order_id(0, { verb = "goto", who = { mode = "ping" },
                        target = { kind = "here", id = HERE } }), "?")

-- The ten-tile rule.  This bot sits at (10,10).
st, w, inf = ST(), W(), I()
inf.allies = 0x17
ORD.on_chat(st, w, inf, 0, "!goto 15 15", 400, true, false)
local goid = next(st.orders.auctions)
check("a three-shot order opens an auction", goid ~= nil, tostring(goid))
check("a bot within 10 tiles bids",
      goid ~= nil and type(st.orders.auctions[goid].bids[1]) == "number",
      goid and tostring(st.orders.auctions[goid].bids[1]) or "nil")

st, w, inf = ST(), W(), I()
inf.allies = 0x17
ORD.on_chat(st, w, inf, 0, "!goto 100 99", 400, true, false)
local foid = next(st.orders.auctions)
check("a bot further than 10 tiles does not bid",
      foid ~= nil and st.orders.auctions[foid].bids[1] == nil,
      foid and tostring(st.orders.auctions[foid].bids[1]) or "no auction")
check("and it says nothing about it",
      #st.orders.say == 0, tostring(#st.orders.say))

-- THE SHOOTER'S VIEW.  With a shooter tile in the line the range is measured
-- from the SHOOTER and the way a screen is -- the larger of the two axes --
-- so the bots that bid are the ones the shooter could see.  This bot sits at
-- (10,10), and the target is 90 tiles away: the old rule would have refused
-- every one of these.
st, w, inf = ST(), W(), I()
inf.allies = 0x17
ORD.on_chat(st, w, inf, 0, "!goto 100 99 24 24", 400, true, false)
local voidid = next(st.orders.auctions)
check("a bot 14 tiles from the shooter bids",
      voidid ~= nil and type(st.orders.auctions[voidid].bids[1]) == "number",
      voidid and tostring(st.orders.auctions[voidid].bids[1]) or "no auction")

st, w, inf = ST(), W(), I()
inf.allies = 0x17
ORD.on_chat(st, w, inf, 0, "!goto 100 99 25 25", 400, true, false)
local outid = next(st.orders.auctions)
check("a bot 15 tiles from the shooter does not bid",
      outid ~= nil and st.orders.auctions[outid].bids[1] == nil,
      outid and tostring(st.orders.auctions[outid].bids[1]) or "no auction")
check("and it says nothing about that either",
      #st.orders.say == 0, tostring(#st.orders.say))

-- The larger axis, not the sum: (10,10) to (24,10) is 14 across and 0 down,
-- which a screen shows and Manhattan distance would also allow, but
-- (10,10) to (24,24) is 28 by Manhattan and still one screen.
st, w, inf = ST(), W(), I()
inf.allies = 0x17
ORD.on_chat(st, w, inf, 0, "!goto 100 99 24 10", 400, true, false)
local flatid = next(st.orders.auctions)
check("a bot 14 tiles along one axis bids",
      flatid ~= nil and type(st.orders.auctions[flatid].bids[1]) == "number",
      flatid and tostring(st.orders.auctions[flatid].bids[1]) or "no auction")

-- An enemy shooting three shells orders nobody about: the sender is not an
-- ally, so on_chat never reads the line.
st, w, inf = ST(), W(), I()
local took_shot = ORD.on_chat(st, w, inf, 9, "!goto 15 15", 400, false, false)
check("an enemy's three shots are ignored",
      took_shot == false and st.orders == nil, tostring(took_shot))

-- =========================================================================
-- THE OLD OPERATOR COMMANDS.  They now need a leading "!" from everybody,
-- and they are commands.lua's, not orders.lua's. Two things have to hold:
-- orders.lua must hand a "!" line it has no verb for straight through in
-- silence (nil, not "didn't understand", which would swallow it), and a
-- bare word must not be a command any more.
-- =========================================================================
print("orders.lua — the old operator commands pass through")
local CMDS = require("commands")

for _, line in ipairs({ "!stop", "!start", "!status", "!cp:5", "!cb:all",
                        "!cb:3", "!pill:2", "!base:1", "!bpc:4", "!pp:6",
                        "!watch:7" }) do
  check(line .. " is not answered by orders.lua", P(line) == nil, shape(P(line)))
  check(line .. " is a command", CMDS.parse(line) ~= nil, "nil")
end

-- A "!" line that is neither an order nor a command still gets an answer.
check("!wibble still answered", shape(P("!wibble")) == "reply:didn't understand",
      shape(P("!wibble")))
-- And the orders themselves are untouched by the pass-through.
check("!attack 5 still an order", shape(P("!attack 5")) == "attack who=auto tgt=pill:5",
      shape(P("!attack 5")))

print("commands.lua — a bare word is ordinary chat")
for _, line in ipairs({ "stop", "start", "status", "cp:5", "cb:all", "cb:3",
                        "pill:2", "base:1", "bpc:4", "pp:6", "watch:7",
                        "  STOP  " }) do
  check("bare " .. line .. " is ignored", CMDS.parse(line) == nil, "a command")
end
-- Leading and trailing space around the "!" form is still fine.
check("'  !STOP  ' is a command",
      (CMDS.parse("  !STOP  ") or {}).cmd == "stop", "?")
check("'! cp:5' is a command",
      (CMDS.parse("! cp:5") or {}).cmd == "cp", "?")

print("orders.lua — focus pricing")
check("no focus -> x1", ORD.focus_mult({}, "attack_pill") == 1.0, "?")
check("focus bases -> pill goals pay",
      ORD.focus_mult({ _focus = "bases" }, "attack_pill") == C.FOCUS_OTHER_COST_MULT, "?")
check("focus bases -> base goals keep their price",
      ORD.focus_mult({ _focus = "bases" }, "capture_base") == 1.0, "?")
check("focus pills -> base goals pay",
      ORD.focus_mult({ _focus = "pills" }, "capture_base") == C.FOCUS_OTHER_COST_MULT, "?")
check("focus pills -> pill goals keep their price",
      ORD.focus_mult({ _focus = "pills" }, "defend_pill") == 1.0, "?")
check("focus never touches survival",
      ORD.focus_mult({ _focus = "bases" }, "take_cover") == 1.0
      and ORD.focus_mult({ _focus = "pills" }, "refuel_at_base") == 1.0, "?")
check("focus label",
      ORD.focus_label({ _focus = "bases" }) ==
        string.format("focus: x%.1f (bases)", C.FOCUS_OTHER_COST_MULT),
      ORD.focus_label({ _focus = "bases" }))

-- =========================================================================
-- THE SAME ORDER, SAID AGAIN.  The id is what decides it, and the id does
-- not carry the sender: the same words from a second human are the same job.
-- A bot that already holds the order refreshes its focus and says one short
-- line back, no more often than ORDER_REPEAT_ACK_TICKS.
-- =========================================================================
print("orders.lua — the same order said again")

check("the same line has the same id",
      ORD.order_id(0, P("!attack 5")) == ORD.order_id(0, P("!attack 5")), "?")
check("a second sender's copy has the same id",
      ORD.order_id(0, P("!attack 5")) == ORD.order_id(3, P("!attack 5")), "?")
check("another target has another id",
      ORD.order_id(0, P("!attack 5")) ~= ORD.order_id(0, P("!attack 9")), "?")
check("another who-word has another id",
      ORD.order_id(0, P("!attack 5")) ~= ORD.order_id(0, P("!all attack 5")), "?")

-- No allies, so the auction closes on the next update and this bot takes it.
st, w, inf = ST(), W(), I({ allies = 0 })
ORD.on_chat(st, w, inf, 0, "attack 5", 100, true, false)
ORD.update(st, w, inf, 101)
check("the order is taken",
      (st.orders.held or {}).kind == "attack_pill",
      tostring((st.orders.held or {}).kind))

st.orders.say = {}
ORD.on_chat(st, w, inf, 0, "attack 5", 400, true, false)
check("a repeat is answered",
      st.orders.say[1] == "Still on it. attack_pill #5",
      tostring(st.orders.say[1]))
check("once", #st.orders.say == 1, tostring(#st.orders.say))
check("and it refreshes the focus",
      st.orders.held.expiry == 400 + C.ORDER_FOCUS_TICKS,
      tostring(st.orders.held.expiry))
check("the order is not retaken",
      next(st.orders.auctions) == nil, "an auction")

st.orders.say = {}
ORD.on_chat(st, w, inf, 0, "attack 5", 400 + C.ORDER_REPEAT_ACK_TICKS - 1,
            true, false)
check("a repeat inside the window is silent", #st.orders.say == 0,
      tostring(st.orders.say[1]))

st.orders.say = {}
ORD.on_chat(st, w, inf, 0, "attack 5", 400 + C.ORDER_REPEAT_ACK_TICKS,
            true, false)
check("a repeat after the window is answered",
      st.orders.say[1] == "Still on it. attack_pill #5",
      tostring(st.orders.say[1]))

st.orders.say = {}
ORD.on_chat(st, w, inf, 3, "attack 5", 900, true, false)
check("a second sender's repeat is a repeat",
      st.orders.say[1] == "Still on it. attack_pill #5",
      tostring(st.orders.say[1]))

-- A bot that does NOT hold the order says nothing extra: while the auction
-- is still open there is no holder, so a repeat is silent.
st, w, inf = ST(), W(), I({ allies = 0 })
ORD.on_chat(st, w, inf, 0, "attack 5", 100, true, false)
ORD.on_chat(st, w, inf, 0, "attack 5", 105, true, false)
check("a repeat during the auction is silent", #st.orders.say == 0,
      tostring(st.orders.say[1]))

-- The GROUP line: two bots hold it, the lower player number answers.  This
-- bot is p1 and the other holder is p2, so this bot is the one that speaks.
st, w, inf = ST(), W(), I({ allies = 0 })
ORD.on_chat(st, w, inf, 0, "attack 5", 100, true, false)
ORD.update(st, w, inf, 101)
local oid = st.orders.held.oid
st.orders.held.tkind = "pill"
st.orders.gclaims[oid][2] = 10
st.orders.say = {}
ORD.on_chat(st, w, inf, 0, "attack 5", 400, true, false)
check("two holders answer with the count",
      st.orders.say[1] == "Still on it. 2 on pill #5",
      tostring(st.orders.say[1]))

-- The same, with a LOWER holder in the group: p0 speaks, not this bot.
st, w, inf = ST(), W(), I({ allies = 0 })
ORD.on_chat(st, w, inf, 0, "attack 5", 100, true, false)
ORD.update(st, w, inf, 101)
st.orders.gclaims[st.orders.held.oid][0] = 10
st.orders.say = {}
ORD.on_chat(st, w, inf, 0, "attack 5", 400, true, false)
check("only the lowest player number answers", #st.orders.say == 0,
      tostring(st.orders.say[1]))

-- =========================================================================
-- `last` AT RUNTIME.  p1 is this bot and its name is Socrates (player_names
-- is indexed pn+1), so a line addressed at "socrates" lands on us with no
-- auction and we become the sender's last holder.
-- =========================================================================
print("orders.lua -- the last who-word")

local function n_auctions(state)
  local n = 0
  for _ in pairs(state.orders.auctions) do n = n + 1 end
  return n
end

-- 1. AFTER A SINGLE-BOT ORDER: `last` sends that one bot, with no auction.
st, w, inf = ST(), W(), I({ allies = 0x17 })
ORD.on_chat(st, w, inf, 0, "socrates attack 5", 100, true, false)
check("setup: we hold the named order",
      st.orders.held ~= nil and st.orders.held.tid == 5,
      st.orders.held and tostring(st.orders.held.tid) or "nil")
st.orders.say = {}
ORD.on_chat(st, w, inf, 0, "last attack 7", 200, true, false)
check("last after one bot: the same bot takes the new order",
      st.orders.held ~= nil and st.orders.held.tid == 7,
      st.orders.held and tostring(st.orders.held.tid) or "nil")
check("last after one bot: no auction is opened", n_auctions(st) == 0,
      tostring(n_auctions(st)))

-- 2. AFTER A GROUP ORDER: `last` sends the whole group, and the new order is
-- a group order too (two holders, so nobody acks alone).
st, w, inf = ST(), W(), I({ allies = 0x17 })
ORD.on_chat(st, w, inf, 0, "all attack 5", 100, true, false)
local loid = st.orders.held.oid
st.orders.gclaims[loid][2] = 10          -- Seneca claimed it as well
st.orders.say = {}
ORD.on_chat(st, w, inf, 0, "last defend 9", 200, true, false)
check("last after a group: the group takes the new order",
      st.orders.held ~= nil and st.orders.held.tid == 9,
      st.orders.held and tostring(st.orders.held.tid) or "nil")
check("last after a group: it stays a group order",
      st.orders.held ~= nil and st.orders.held.group == true,
      st.orders.held and tostring(st.orders.held.group) or "nil")
check("last after a group: still no auction", n_auctions(st) == 0,
      tostring(n_auctions(st)))

-- 3. NO HISTORY: the speaking bot says so and nothing is ordered.
st, w, inf = ST(), W(), I({ allies = 0x17 })
ORD.on_chat(st, w, inf, 0, "last attack 5", 100, true, false)
check("last with no history answers 'no previous order'",
      st.orders.say[1] == "no previous order", tostring(st.orders.say[1]))
check("last with no history orders nothing",
      st.orders.held == nil and n_auctions(st) == 0, "?")

-- 4. `last cancel` releases the bot that took the last order.
st, w, inf = ST(), W(), I({ allies = 0x17 })
ORD.on_chat(st, w, inf, 0, "socrates attack 5", 100, true, false)
st.orders.say = {}
ORD.on_chat(st, w, inf, 0, "last cancel", 200, true, false)
check("last cancel releases the holder", st.orders.held == nil,
      st.orders.held and tostring(st.orders.held.tid) or "nil")
check("last cancel says Released", st.orders.say[1] == "Released",
      tostring(st.orders.say[1]))

-- 5. A BOT THAT IS NOT IN THE LAST SET KEEPS WHAT IT HOLDS.  Seneca (p2)
-- took the sender's last order, so "last cancel" is not aimed at us and our
-- own order survives it.
st, w, inf = ST(), W(), I({ allies = 0x17 })
ORD.on_chat(st, w, inf, 0, "socrates attack 5", 100, true, false)
st.orders.last_by[0] = 999               -- the sender's last order went elsewhere
st.orders.gclaims[999] = { [2] = 10 }    -- and Seneca is the one holding it
st.orders.say = {}
ORD.on_chat(st, w, inf, 0, "last cancel", 200, true, false)
check("last cancel leaves a bot outside the set alone",
      st.orders.held ~= nil and st.orders.held.tid == 5,
      st.orders.held and tostring(st.orders.held.tid) or "nil")
check("and that bot says nothing", #st.orders.say == 0,
      tostring(st.orders.say[1]))

-- 6. A LIVE SELECTION WINS over the last order: it is the newer, plainer
-- statement of "these bots".  Seneca is selected, so "last attack 7" is
-- aimed at Seneca and we keep the pill-5 order we already hold.
st, w, inf = ST(), W(), I({ allies = 0x17 })
ORD.on_chat(st, w, inf, 0, "socrates attack 5", 100, true, false)
ORD.on_chat(st, w, inf, 0, "seneca", 150, true, false)
check("setup: the selection is live",
      st.orders.sel ~= nil and st.orders.sel.pns[1] == 2,
      st.orders.sel and tostring(st.orders.sel.pns[1]) or "nil")
ORD.on_chat(st, w, inf, 0, "last attack 7", 160, true, false)
check("a live selection beats the last order",
      st.orders.held ~= nil and st.orders.held.tid == 5,
      st.orders.held and tostring(st.orders.held.tid) or "nil")

-- 7. `last` mixed with a bot name is turned down, and the speaking bot says
-- why rather than ordering either set.
st, w, inf = ST(), W(), I({ allies = 0x17 })
ORD.on_chat(st, w, inf, 0, "socrates attack 5", 100, true, false)
st.orders.say = {}
ORD.on_chat(st, w, inf, 0, "socrates last attack 7", 200, true, false)
check("last with a name is turned down",
      st.orders.say[1] == "last or a name, not both", tostring(st.orders.say[1]))
check("and nothing moves", st.orders.held.tid == 5,
      tostring(st.orders.held.tid))

-- 8. A SUBJECT IN FRONT OF A SETTING still sets it, with the usual line.
st, w, inf = ST(), W(), I({ allies = 0x17 })
ORD.on_chat(st, w, inf, 0, "all repositioning on", 200, true, false)
check("`all repositioning on` latches", st._repo_override == true,
      tostring(st._repo_override))
check("and confirms it the same way",
      st.orders.say[1] == "Repositioning on.", tostring(st.orders.say[1]))

-- =========================================================================
-- AN ORDER ENDS WHEN ITS JOB IS DONE.  Not when the 60 s focus runs out:
-- the housekeeping pass reads the world every tick and clears the slot the
-- moment the target condition is met, so goal selection starts again on the
-- next tick.  W()'s pill 5 is a live hostile pill, pill 7 a dead one and
-- pill 9 is already ours.
-- =========================================================================
print("orders.lua -- an order ends when the job is done")

-- 1. SWEEP: the pill flies our flag -> the slot clears.
st, w, inf = ST(), W(), I({ allies = 0 })
ORD.on_chat(st, w, inf, 0, "sweep 7", 100, true, false)
ORD.update(st, w, inf, 101)
check("setup: the sweep order is held",
      (st.orders.held or {}).kind == "capture_pill",
      tostring((st.orders.held or {}).kind))
w.pills[7].owner = "friendly"
st.orders.say = {}
ORD.update(st, w, inf, 102)
check("a swept pill ends the order on the next tick", st.orders.held == nil,
      st.orders.held and st.orders.held.kind or "nil")
check("and it says the line it always said",
      st.orders.say[1] == "capture_pill #7 done", tostring(st.orders.say[1]))

-- 2. SWEEP: the pill is picked up into a tank -> the slot clears.  A pill in
--    our OWN cargo reads as "allied", never "friendly", which is why the
--    owner-only test never fired for the bot that did the sweeping.
st, w, inf = ST(), W(), I({ allies = 0 })
ORD.on_chat(st, w, inf, 0, "sweep 7", 100, true, false)
ORD.update(st, w, inf, 101)
w.pills[7].in_tank = true
w.pills[7].owner   = "allied"
ORD.update(st, w, inf, 102)
check("a pill in our cargo ends the order", st.orders.held == nil,
      st.orders.held and st.orders.held.kind or "nil")

-- 3. A pill that has left the world altogether ends it too.
st, w, inf = ST(), W(), I({ allies = 0 })
ORD.on_chat(st, w, inf, 0, "sweep 7", 100, true, false)
ORD.update(st, w, inf, 101)
w.pills[7] = nil
ORD.update(st, w, inf, 102)
check("a pill that is gone ends the order", st.orders.held == nil, "?")

-- 4. ATTACK -> SWEEP, in place.  A pill shot to zero armour cannot be
--    attacked any further, so the held order becomes capture_pill on the SAME
--    pill: same order id, no second ack.
st, w, inf = ST(), W(), I({ allies = 0 })
ORD.on_chat(st, w, inf, 0, "attack 5", 100, true, false)
ORD.update(st, w, inf, 101)
check("setup: the attack order is held",
      (st.orders.held or {}).kind == "attack_pill",
      tostring((st.orders.held or {}).kind))
local conv_oid = st.orders.held.oid
st.orders.say = {}
w.pills[5].health = 0
ORD.update(st, w, inf, 102)
check("a dead pill turns attack into sweep",
      (st.orders.held or {}).kind == "capture_pill",
      tostring((st.orders.held or {}).kind))
check("the order keeps its id", (st.orders.held or {}).oid == conv_oid,
      tostring((st.orders.held or {}).oid))
check("and says nothing about it", #st.orders.say == 0,
      tostring(st.orders.say[1]))
check("a dead pill needs no shells",
      st.orders.held.needs_shells == false,
      tostring(st.orders.held.needs_shells))
w.pills[5].owner = "friendly"
ORD.update(st, w, inf, 103)
check("and the converted order ends when the pill is ours",
      st.orders.held == nil, "?")
check("under its new name",
      st.orders.say[1] == "capture_pill #5 done", tostring(st.orders.say[1]))

-- 5. A BASE: friendly owner ends it.
st, w, inf = ST(), W(), I({ allies = 0 })
ORD.on_chat(st, w, inf, 0, "capture base 3", 100, true, false)
ORD.update(st, w, inf, 101)
check("setup: the base order is held",
      (st.orders.held or {}).kind == "capture_base",
      tostring((st.orders.held or {}).kind))
w.bases[3].owner = "friendly"
ORD.update(st, w, inf, 102)
check("a captured base ends the order", st.orders.held == nil, "?")

-- 6. A NAMED TANK.  target_tile reads the live and ghost lists; when neither
--    has it the tank is dead or out of sight, and the order ends after
--    ORDER_TANK_LOST_TICKS -- not before.
st, w, inf = ST(), W(), I({ allies = 0 })
st.perc = { enemy_tanks = { { id = 7, mx = 14, my = 14 } }, ghost_tanks = {} }
ORD.on_chat(st, w, inf, 0, "attack hannibal", 100, true, false)
ORD.update(st, w, inf, 101)
check("setup: the tank order is held",
      (st.orders.held or {}).kind == "attack_tank"
      and st.orders.held.tid == 7,
      tostring((st.orders.held or {}).kind))
st.perc.enemy_tanks = {}
ORD.update(st, w, inf, 101 + C.ORDER_TANK_LOST_TICKS - 1)
check("a tank out of sight for less than the window is still the target",
      st.orders.held ~= nil, "released")
st.orders.say = {}
ORD.update(st, w, inf, 101 + C.ORDER_TANK_LOST_TICKS)
check("a tank lost for the whole window ends the order",
      st.orders.held == nil, "held")
check("and the bot says it lost the tank",
      st.orders.say[1] == "Lost Hannibal", tostring(st.orders.say[1]))

-- 7. HOLDING A SPOT IS THE JOB.  defend_pill runs to the timer even though
--    its pill is friendly from the first tick.
st, w, inf = ST(), W(), I({ allies = 0 })
ORD.on_chat(st, w, inf, 0, "defend 9", 100, true, false)
ORD.update(st, w, inf, 101)
check("setup: the defend order is held",
      (st.orders.held or {}).kind == "defend_pill",
      tostring((st.orders.held or {}).kind))
ORD.update(st, w, inf, 500)
check("a friendly pill does not end a defend order",
      st.orders.held ~= nil, "released")

-- 8. And so does take_cover: a retreat holds its spot to the timer.
st, w, inf = ST(), W(), I({ allies = 0x17 })
ORD.on_chat(st, w, inf, 0, "socrates retreat", 100, true, false)
check("setup: the retreat is held",
      (st.orders.held or {}).kind == "take_cover",
      tostring((st.orders.held or {}).kind))
ORD.update(st, w, inf, 500)
check("a retreat runs to the timer", st.orders.held ~= nil, "released")

-- =========================================================================
-- THE ACK FOR A TILE ORDER.  `retreat` runs as take_cover and "go there and
-- hold" as goto_tile, whose target id is the packed square (mx * 256 + my).
-- Printing it said "take_cover #30325", a number that means nothing to the
-- human who typed the line.  Andrew, Sep 14: say just the word.  Sep 15: the
-- word for a place order is "goto", because that is now what it runs.
-- =========================================================================
print("orders.lua -- the tile-order ack carries no number")

check("goal_label: a retreat is the bare word",
      ORD.goal_label("take_cover", 100 * 256 + 99) == "take_cover",
      ORD.goal_label("take_cover", 100 * 256 + 99))
check("goal_label: a place order says goto",
      ORD.goal_label("goto_tile", 100 * 256 + 99) == "goto",
      ORD.goal_label("goto_tile", 100 * 256 + 99))
check("goal_label: everything else keeps its number",
      ORD.goal_label("attack_pill", 5) == "attack_pill #5",
      ORD.goal_label("attack_pill", 5))
check("group_label: a retreat is the bare word",
      ORD.group_label("take_cover", "here", 100 * 256 + 99) == "take_cover",
      ORD.group_label("take_cover", "here", 100 * 256 + 99))
check("group_label: a place order says goto",
      ORD.group_label("goto_tile", "here", 100 * 256 + 99) == "goto",
      ORD.group_label("goto_tile", "here", 100 * 256 + 99))
check("group_label: everything else names the target class",
      ORD.group_label("attack_pill", "pill", 5) == "pill #5",
      ORD.group_label("attack_pill", "pill", 5))

st, w, inf = ST(), W(), I({ allies = 0x17 })
ORD.on_chat(st, w, inf, 0, "socrates retreat", 100, true, false)
-- The solo ack waits out the claim window (ORDER_CLAIM_TIEBREAK).
ORD.update(st, w, inf, 111)
check("a retreat acks with the bare word",
      st.orders.say[1] ~= nil
      and st.orders.say[1]:sub(-#" take_cover") == " take_cover"
      and st.orders.say[1]:find("#", 1, true) == nil,
      tostring(st.orders.say[1]))
-- "GO THERE AND HOLD": the tile really is in the order id, and it still must
-- not reach the chat.  A repeat of it is the one that gets the "Still on it."
-- line, because `retreat` always drops what it holds before it starts.
st, w, inf = ST(), W(), I({ allies = 0 })
ORD.on_chat(st, w, inf, 0, "!goto 15 15", 100, true, false)
ORD.update(st, w, inf, 101)
-- The solo ack waits out the claim window (ORDER_CLAIM_TIEBREAK).
ORD.update(st, w, inf, 111)
check("setup: the go-there order is held",
      (st.orders.held or {}).kind == "goto_tile",
      tostring((st.orders.held or {}).kind))
check("a go-there order acks with the bare word",
      st.orders.say[1] ~= nil
      and st.orders.say[1]:sub(-#" goto") == " goto"
      and st.orders.say[1]:find("#", 1, true) == nil,
      tostring(st.orders.say[1]))
st.orders.say = {}
ORD.on_chat(st, w, inf, 0, "!goto 15 15", 100 + C.ORDER_REPEAT_ACK_TICKS,
            true, false)
check("and the repeat line carries no number either",
      st.orders.say[1] == "Still on it. goto",
      tostring(st.orders.say[1]))

-- =========================================================================
-- A PLACE ORDER IS A HARD LOCK.  It runs as a command_goal — the slot the old
-- `!pill:N` / `!base:N` lines used — so goals.pick_goal answers it before goal
-- selection runs and the bot does nothing else while it stands.  Andrew, Sep
-- 15: "don't do anything, just go there".
-- =========================================================================
print("orders.lua -- a place order is a command goal")

st, w, inf = ST(), W(), I({ allies = 0 })
ORD.on_chat(st, w, inf, 0, "!goto 15 15", 100, true, false)
ORD.update(st, w, inf, 101)            -- the auction settles and the bot takes it
check("taking a here order sets a goto_tile command goal",
      st.command_goal ~= nil and st.command_goal.kind == "goto_tile",
      tostring(st.command_goal and st.command_goal.kind))
check("the command goal carries the ordered square, in tiles and in world units",
      st.command_goal.mx == 15 and st.command_goal.my == 15
      and st.command_goal.wx == 15 * 256 + 128
      and st.command_goal.wy == 15 * 256 + 128
      and st.command_goal.id == 0,
      string.format("(%s,%s) (%s,%s) id=%s",
        tostring(st.command_goal.mx), tostring(st.command_goal.my),
        tostring(st.command_goal.wx), tostring(st.command_goal.wy),
        tostring(st.command_goal.id)))

-- THE HOLD.  Arrival clears the command goal (goals.pick_goal does that for
-- every command goal); the next think must put it straight back, or the bot
-- hands the tick to the goal pools and drifts off the square.
st.command_goal = nil
ORD.update(st, w, inf, 200)
check("a cleared command goal is re-asserted while the order stands",
      st.command_goal ~= nil and st.command_goal.kind == "goto_tile"
      and st.command_goal.mx == 15,
      tostring(st.command_goal and st.command_goal.kind))

-- AND THE END OF THE ORDER LETS GO.  The 60 s focus runs out, the slot
-- empties, and the command goal goes with it.
ORD.update(st, w, inf, 200 + (C.ORDER_FOCUS_TICKS or 3000))
check("the order lapses",       st.orders.held == nil, "held")
check("and the command goal is cleared with it",
      st.command_goal == nil, tostring(st.command_goal and st.command_goal.kind))

-- =========================================================================
-- THE HOLD IS TEN SECONDS AFTER ARRIVAL (Andrew, Sep 15), not the rest of the
-- 60 s focus.  The focus is the TRAVEL budget; arriving swaps the clock.
-- =========================================================================
print("orders.lua -- a go-there order holds ten seconds after it arrives")

st, w, inf = ST(), W(), I({ allies = 0 })
ORD.on_chat(st, w, inf, 0, "!goto 15 15", 100, true, false)
ORD.update(st, w, inf, 101)
check("travel: the slot is not holding yet",
      st.orders.held ~= nil and st.orders.held.hold ~= true,
      tostring(st.orders.held and st.orders.held.hold))
check("travel: the hard lock is on", st.command_goal ~= nil, "nil")
check("travel: the clock is still the 60 s focus",
      st.orders.held.expiry >= 101 + (C.ORDER_FOCUS_TICKS or 3000) - 10,
      tostring(st.orders.held.expiry))
check("travel: the panel says hard",
      (function() st.tick = 101
         return ORD.panel_line(st, inf):sub(-4) == "hard" end)(),
      ORD.panel_line(st, inf))

-- The solo ack waits out the claim window (ORDER_CLAIM_TIEBREAK).
ORD.update(st, w, inf, 111)
-- ARRIVAL.  The tank is now on the square; the next think is the first one
-- that sees it.
inf.tankx, inf.tanky = 15 * 256 + 128, 15 * 256 + 128
st.orders.say = {}
ORD.update(st, w, inf, 300)
check("arrival sets the hold flag", st.orders.held.hold == true,
      tostring(st.orders.held.hold))
check("arrival says the number, once",
      #st.orders.say == 1 and st.orders.say[1] == "holding 10s",
      tostring(st.orders.say[1]))
check("arrival sets the clock to the hold knob",
      st.orders.held.expiry == 300 + (C.ORDER_GOTO_HOLD_TICKS or 500),
      tostring(st.orders.held.expiry))
check("arrival drops the hard lock so the pools can fight",
      st.command_goal == nil,
      tostring(st.command_goal and st.command_goal.kind))
check("the panel says holding",
      (function() st.tick = 300
         return ORD.panel_line(st, inf):sub(-7) == "holding" end)(),
      ORD.panel_line(st, inf))

-- The hold itself: quiet, no lock, and the order still stands.
st.orders.say = {}
ORD.update(st, w, inf, 400)
check("the hold says nothing more", #st.orders.say == 0,
      tostring(st.orders.say[1]))
check("the lock stays off through the hold", st.command_goal == nil,
      tostring(st.command_goal and st.command_goal.kind))
check("the order still stands inside the ten seconds",
      st.orders.held ~= nil and st.orders.held.hold == true, "?")

ORD.update(st, w, inf, 300 + (C.ORDER_GOTO_HOLD_TICKS or 500))
check("the hold runs out and the order ends", st.orders.held == nil, "held")
check("and it ends in silence", #st.orders.say == 0,
      tostring(st.orders.say[1]))

-- AN ORDER THAT NEVER ARRIVES still lapses on the 60 s focus, as before, and
-- that one DOES say so.
st, w, inf = ST(), W(), I({ allies = 0 })
ORD.on_chat(st, w, inf, 0, "!goto 15 15", 100, true, false)
ORD.update(st, w, inf, 101)
ORD.update(st, w, inf, 111)
st.orders.say = {}
ORD.update(st, w, inf, 101 + (C.ORDER_FOCUS_TICKS or 3000))
check("a go-there that never arrives lapses on the focus",
      st.orders.held == nil, "held")
check("and that one says so", st.orders.say[1] == "order lapsed",
      tostring(st.orders.say[1]))

-- =========================================================================
-- A DEFEND ORDER ENDS WITH THE PILL.  Andrew watched a bot ordered to defend
-- a pill stay in defend_pill after the pill was shot flat and taken, and then
-- do nothing: the order was still live, so every other strategic row was
-- still being rejected for it.
-- =========================================================================
print("orders.lua -- a defend order ends when the pill is lost")

st, w, inf = ST(), W(), I({ allies = 0x17 })
ORD.on_chat(st, w, inf, 0, "socrates defend 9", 100, true, false)
-- The solo ack waits out the claim window (ORDER_CLAIM_TIEBREAK).
ORD.update(st, w, inf, 111)
check("setup: a defend order is held",
      (st.orders.held or {}).kind == "defend_pill"
      and st.orders.held.tid == 9,
      tostring((st.orders.held or {}).kind))
st.orders.say = {}
w.pills[9].owner = "hostile"          -- the enemy took it
ORD.update(st, w, inf, 200)
check("the enemy taking the pill ends the order",
      st.orders.held == nil, "held")
check("and the bot says which pill it lost",
      st.orders.say[1] == "lost pill #9", tostring(st.orders.say[1]))

-- The same when it is only shot flat: a dead pill of ours is not a pill to
-- defend either, and the bot's own goals decide whether to go and sweep it.
st, w, inf = ST(), W(), I({ allies = 0x17 })
ORD.on_chat(st, w, inf, 0, "socrates defend 9", 100, true, false)
ORD.update(st, w, inf, 111)
st.orders.say = {}
w.pills[9].health = 0
ORD.update(st, w, inf, 200)
check("a pill shot flat ends the defend order too",
      st.orders.held == nil, "held")
check("and it says so once",
      #st.orders.say == 1 and st.orders.say[1] == "lost pill #9",
      tostring(st.orders.say[1]))
check("nothing is left holding the order slot",
      st._order == nil, tostring(st._order))

-- A CANCEL does the same, on the tick it is said.
st, w, inf = ST(), W(), I({ allies = 0 })
ORD.on_chat(st, w, inf, 0, "!goto 15 15", 100, true, false)
ORD.update(st, w, inf, 101)
check("setup: the lock is on", st.command_goal ~= nil, "nil")
ORD.on_chat(st, w, inf, 0, "cancel", 150, true, false)
check("cancel drops the order",   st.orders.held == nil, "held")
check("cancel drops the lock too", st.command_goal == nil,
      tostring(st.command_goal and st.command_goal.kind))

-- A RETREAT is NOT a place order: it stays a take_cover in the goal pools,
-- with no command goal, so the bot keeps defending itself.
st, w, inf = ST(), W(), I({ allies = 0x17 })
ORD.on_chat(st, w, inf, 0, "socrates retreat", 100, true, false)
check("a retreat is still take_cover",
      (st.orders.held or {}).kind == "take_cover",
      tostring((st.orders.held or {}).kind))
check("and a retreat sets no command goal", st.command_goal == nil,
      tostring(st.command_goal and st.command_goal.kind))

-- THE PANEL LINE.  While the lock is on the goal pools are never evaluated,
-- so the panel has to say why it is empty.
st, w, inf = ST(), W(), I({ allies = 0 })
-- (14,13) is inside ORDER_NEARBY_TILES of this bot's tank at (10,10); a
-- square further off than that is nobody's order and the slot stays empty.
ORD.on_chat(st, w, inf, 0, "!goto 14 13", 100, true, false)
ORD.update(st, w, inf, 101)
st.tick = 600
check("the panel line names the square, the sender and the lock",
      ORD.panel_line(st, inf)
        == " ORDER goto (14,13) from Andrew, 50 s left, hard",
      ORD.panel_line(st, inf))

print("orders.lua — the pings a bot places itself")

-- The queue and the drain. One ping leaves per think, because that is all the
-- think output carries, and the tile becomes the WORLD centre of the square.
st = ST()
ORD.ping(st, 3, 20, 30)
local out = ORD.out_ping(st, {})
check("a queued ping reaches the think output",
      out.ping_kind == 3 and out.ping_x == 20 * 256 + 128
      and out.ping_y == 30 * 256 + 128,
      string.format("%s %s %s", tostring(out.ping_kind), tostring(out.ping_x),
                    tostring(out.ping_y)))
check("the queue is emptied by the drain",
      ORD.out_ping(st, {}).ping_kind == nil, "?")
check("no ping queued means no ping fields",
      ORD.out_ping(ST(), {}).ping_kind == nil, "?")
check("a ping off the map is dropped", (function()
  local t = ST()
  ORD.ping(t, 3, 300, 30)
  ORD.ping(t, 3, 20, -1)
  return ORD.out_ping(t, {}).ping_kind == nil
end)(), "?")
check("only the two freshest pings are kept", (function()
  local t = ST()
  ORD.ping(t, 3, 1, 1); ORD.ping(t, 3, 2, 2); ORD.ping(t, 3, 3, 3)
  return ORD.out_ping(t, {}).ping_x == 2 * 256 + 128
end)(), "?")

-- TAKING AN ORDER places an ON MY WAY marker on the target, whatever the
-- "bot pings" setting says: the marker answers a person who just gave an
-- order. "!goto 15 15" is the plainest order with a place in it.
st, w, inf = ST(), W(), I({ allies = 0 })
ORD.on_chat(st, w, inf, 0, "!goto 15 15", 100, true, false)
ORD.update(st, w, inf, 101)
ORD.update(st, w, inf, 111)
check("setup: a go-there order is held",
      (st.orders.held or {}).kind == "goto_tile",
      tostring((st.orders.held or {}).kind))
out = ORD.out_ping(st, {})
check("taking an order places an ON MY WAY marker on the target",
      out.ping_kind == 4 and out.ping_x == 15 * 256 + 128
      and out.ping_y == 15 * 256 + 128,
      string.format("%s %s %s", tostring(out.ping_kind), tostring(out.ping_x),
                    tostring(out.ping_y)))

-- ATTACK markers ride the team setting, and it is ON until somebody says
-- otherwise.
st = ST()
check("bot pings start at the knob",
      ORD.bot_pings_on(st) == (C.BOT_PINGS_DEFAULT and true or false), "?")
check("and the knob starts them ON", ORD.bot_pings_on(st) == true,
      tostring(ORD.bot_pings_on(st)))
ORD.ping(st, 3, 1, 1)                 -- makes state.orders exist
ORD.out_ping(st, {})
st.tick = (st.tick or 0) + (C.BOT_PING_GAP_THINKS or 13)   -- the engine's ping gap
ORD.attack_ping(st, { kind = "attack_pill", target_id = 5, mx = 20, my = 20 }, 100)
check("with nobody saying anything an attack marker is placed",
      ORD.out_ping(st, {}).ping_kind == 3, "?")
st = ST()
ORD.ping(st, 3, 1, 1)
ORD.out_ping(st, {})
st.orders.bot_pings = false
st.tick = (st.tick or 0) + (C.BOT_PING_GAP_THINKS or 13)   -- the engine's ping gap
ORD.attack_ping(st, { kind = "attack_pill", target_id = 5, mx = 20, my = 20 }, 100)
check("with bot pings off no attack marker is placed",
      ORD.out_ping(st, {}).ping_kind == nil, "?")

-- With the setting on: one marker per target, and not again until
-- ORDER_PING_REPEAT_TICKS has passed.
st = ST()
ORD.ping(st, 3, 1, 1)                 -- makes state.orders exist
ORD.out_ping(st, {})
st.orders.bot_pings = true
st.tick = (st.tick or 0) + (C.BOT_PING_GAP_THINKS or 13)   -- the engine's ping gap
ORD.attack_ping(st, { kind = "attack_pill", target_id = 5, mx = 20, my = 20 }, 100)
out = ORD.out_ping(st, {})
check("with bot pings on an attack marker goes on the target",
      out.ping_kind == 3 and out.ping_x == 20 * 256 + 128, tostring(out.ping_kind))
st.tick = (st.tick or 0) + (C.BOT_PING_GAP_THINKS or 13)   -- the engine's ping gap
ORD.attack_ping(st, { kind = "attack_pill", target_id = 5, mx = 20, my = 20 },
                100 + (C.ORDER_PING_REPEAT_TICKS or 1500) - 1)
check("the same target is not marked again inside the gap",
      ORD.out_ping(st, {}).ping_kind == nil, "?")
st.tick = (st.tick or 0) + (C.BOT_PING_GAP_THINKS or 13)   -- the engine's ping gap
ORD.attack_ping(st, { kind = "attack_pill", target_id = 5, mx = 20, my = 20 },
                100 + (C.ORDER_PING_REPEAT_TICKS or 1500))
check("the same target is marked again once the gap is served",
      ORD.out_ping(st, {}).ping_kind == 3, "?")
st.tick = (st.tick or 0) + (C.BOT_PING_GAP_THINKS or 13)   -- the engine's ping gap
ORD.attack_ping(st, { kind = "attack_tank", target_id = 9, mx = 60, my = 60 },
                100 + (C.ORDER_PING_REPEAT_TICKS or 1500))
check("a different target is marked straight away",
      ORD.out_ping(st, {}).ping_x == 60 * 256 + 128, "?")
ORD.attack_ping(st, { kind = "capture_pill", target_id = 7, mx = 40, my = 40 }, 9000)
check("a goal that is not an attack is never marked",
      ORD.out_ping(st, {}).ping_kind == nil, "?")

-- THE LATCH. A late joiner catches the team's setting off its own /info verb.
st = ST()
ORD.rx(2, "/info obg 1", 100, st)
ORD.update(st, W(), I(), 101)
check("the obg latch turns bot pings on",
      ORD.bot_pings_on(st) == true, tostring(ORD.bot_pings_on(st)))
ORD.rx(2, "/info obg 0", 200, st)
ORD.update(st, W(), I(), 201)
check("the obg latch turns them off again",
      ORD.bot_pings_on(st) == false, tostring(ORD.bot_pings_on(st)))

-- A BOT'S OWN MARKER IS NEWS, NOT AN ORDER. p2 is a bot in this fixture
-- (player_bots 0x16), so its BOT_COMMAND ping must start nothing at all.
_G.EVENT_PING = 20
_G.PING_KIND_BOT_COMMAND = 5
_G.PING_KIND_CAUTION = 1
st, w, inf = ST(), W(), I({ events = {
  { type = 20, data = { 2, 5, 0, 20, 0, 20 } },   -- p2, a BOT, on the pill
} })
ORD.on_events(st, w, inf, 100)
check("a bot's BOT_COMMAND marker starts no order",
      st.orders == nil or next(st.orders.auctions or {}) == nil, "?")
st, w, inf = ST(), W(), I({ player_bots = 0, events = {
  { type = 20, data = { 2, 5, 0, 20, 0, 20 } },   -- the same, from a PERSON
} })
ORD.on_events(st, w, inf, 100)
check("the same marker from a person still starts one",
      st.orders ~= nil and next(st.orders.auctions or {}) ~= nil, "?")
_G.EVENT_PING = nil
_G.PING_KIND_BOT_COMMAND = nil
_G.PING_KIND_CAUTION = nil

-- =========================================================================
-- THE PEER REVIEW, Sep 16.  Eight findings on the Lua side; each block below
-- is one of them, and each one failed before the fix beside it.
-- =========================================================================

-- ── 1. THE OLD OPERATOR COMMANDS ARE READ FIRST ─────────────────────────
-- "!start" and "!attack:5" never reached commands.lua: the order parser got
-- there first, and its bare-name SELECT branch and its verb scan both claimed
-- a line that was never theirs.  TARS is the name that made it visible --
-- "start" is two letters from "tars", so a team with TARS on it turned
-- "!start" into a selection of TARS.
print("orders.lua -- the old operator commands are read BEFORE any order")

local TARS_ROSTER = {
  { pn = 1, name = "TARS" },
  { pn = 2, name = "Socrates" },
}
local TARS_ALL = {
  { pn = 0, name = "Andrew", ally = true },
  { pn = 1, name = "TARS", ally = true },
  { pn = 2, name = "Socrates", ally = true },
}
local function PT(text) return ORD.parse(text, TARS_ROSTER, TARS_ALL) end

check("!start is not a selection of TARS", PT("!start") == nil, shape(PT("!start")))
check("!start is still the operator command",
      (CMDS.parse("!start") or {}).cmd == "start", "?")
check("and the bare name still selects TARS",
      shape(PT("tars")) == "select:1", shape(PT("tars")))
check("!attack:5 is not an order on pill 5", PT("!attack:5") == nil,
      shape(PT("!attack:5")))
check("!attack:5 is still the operator command",
      (function()
         local c = CMDS.parse("!attack:5")
         return c and c.cmd == "attack" and c.id == 5
       end)(), "?")
check("!cp:5 is still handed through",  PT("!cp:5") == nil,  shape(PT("!cp:5")))
check("!pill:2 is still handed through", PT("!pill:2") == nil, shape(PT("!pill:2")))
check("!cb:all is still handed through", PT("!cb:all") == nil, shape(PT("!cb:all")))
-- And the ORDER that only looks like one of them is untouched: the space is
-- the whole difference between "!attack:5" and "!attack 5".
check("!attack 5 is still an order",
      shape(PT("!attack 5")) == "attack who=auto tgt=pill:5", shape(PT("!attack 5")))
check("!goto is not an operator command",
      shape(PT("!goto 100 99")) == "goto who=ping tgt=here:" .. (100 * 256 + 99),
      shape(PT("!goto 100 99")))

-- At runtime: on_chat must say "not mine" so init.lua hands the line on.
st, w, inf = ST(), W(), I({ allies = 0x17 })
check("on_chat leaves !start to commands.lua",
      ORD.on_chat(st, w, inf, 0, "!start", 100, true, false) == false, "took it")
check("on_chat leaves !attack:5 to commands.lua",
      ORD.on_chat(st, w, inf, 0, "!attack:5", 100, true, false) == false, "took it")
check("and neither one started an order",
      st.orders == nil or (st.orders.held == nil
                           and next(st.orders.auctions) == nil), "?")

-- ── 4. AN OPERATOR COMMAND IS ALLY-ONLY ─────────────────────────────────
-- init.lua called cmds.parse from OUTSIDE the ally test that guards every
-- other reader on that path, so "!stop" -- the hardest thing anybody can say
-- to a bot -- was the one line the other team could say too.  The check is
-- in the parser now, beside the parse it guards.
print("commands.lua -- only an ally may give an operator command")

check("an ally's !stop is a command",
      (CMDS.parse("!stop", true) or {}).cmd == "stop", "?")
check("an ENEMY's !stop is nothing at all",
      CMDS.parse("!stop", false) == nil, "a command")
check("an enemy's !start is nothing either",
      CMDS.parse("!start", false) == nil, "a command")
check("nor !cp:5, !cb:all or !pill:2", (function()
  for _, line in ipairs({ "!cp:5", "!cb:all", "!pill:2", "!attack:5",
                          "!base:1", "!bpc:4", "!pp:6", "!watch:7",
                          "!status" }) do
    if CMDS.parse(line, false) ~= nil then return false end
    if CMDS.parse(line, true) == nil then return false end
  end
  return true
end)(), "?")
-- nil means "the caller has already checked", which is how orders.lua asks
-- whether a line is one of these at all.
check("no third argument means the caller checked",
      (CMDS.parse("!stop") or {}).cmd == "stop", "?")

-- ── 2 + 6. CANCEL STICKS, AND A RELEASE STILL RE-BIDS ───────────────────
-- A two-bot rig.  Bot A (p1, Socrates) sits at (10,10) and bot B (p2,
-- Seneca) at (50,50); pill 5 is at (20,20), so A always wins the auction.
-- The order verbs are carried between them by hand, the way the message bus
-- would.  The question every case asks is the same one: after the order is
-- called off on A, does B pick it up?
print("orders.lua -- a cancel is a cancel, a release is a hand-back")

local function BOT(pn, mx, my)
  local s = { player_number = pn, tick = 100, goal = {}, stuck_for = 0 }
  local i = I({ allies = 0x17 })
  i.player_number = pn
  i.tankx, i.tanky = mx * 256 + 128, my * 256 + 128
  return { pn = pn, st = s, inf = i, w = W() }
end

-- One tick of the message bus: everything each bot queued reaches the other.
local function pump(a, b, tick)
  local am, bm = {}, {}
  for i, v in ipairs((a.st.orders or {}).out or {}) do am[i] = v end
  for i, v in ipairs((b.st.orders or {}).out or {}) do bm[i] = v end
  if a.st.orders then a.st.orders.out = {} end
  if b.st.orders then b.st.orders.out = {} end
  for _, m in ipairs(am) do ORD.rx(a.pn, m, tick, b.st) end
  for _, m in ipairs(bm) do ORD.rx(b.pn, m, tick, a.st) end
end

-- Give both bots the same order and let it settle on A.  Answers A, B.
local function ordered_pair()
  local a, b = BOT(1, 10, 10), BOT(2, 50, 50)
  ORD.on_chat(a.st, a.w, a.inf, 0, "attack 5", 100, true, false)
  ORD.on_chat(b.st, b.w, b.inf, 0, "attack 5", 100, true, false)
  pump(a, b, 100)                              -- the bids cross
  ORD.update(a.st, a.w, a.inf, 101)            -- A wins and claims
  ORD.update(b.st, b.w, b.inf, 101)
  pump(a, b, 101)                              -- A's claim reaches B
  ORD.update(a.st, a.w, a.inf, 102)
  ORD.update(b.st, b.w, b.inf, 102)
  return a, b
end

-- Did B pick the cancelled order up?  Two ways to see it from outside: a
-- fresh bid on that id, or the id still sitting in B's known table where the
-- next release, steal or repeat can revive it.
local function b_rebid(a, b, oid, t)
  b.st.orders.out = {}
  pump(a, b, t)
  ORD.update(b.st, b.w, b.inf, t + 1)
  ORD.update(b.st, b.w, b.inf, t + 2)
  for _, line in ipairs(b.st.orders.out) do
    if line:match("^/info obd " .. oid .. " %d") then return true end
  end
  return b.st.orders.held ~= nil or b.st.orders.known[oid] ~= nil
end

local pa, pb = ordered_pair()
check("setup: A holds the order and B knows who has it",
      pa.st.orders.held ~= nil and pa.st.orders.held.tid == 5
      and pb.st.orders.held == nil
      and pb.st.orders.claims[pa.st.orders.held.oid] ~= nil,
      tostring(pa.st.orders.held and pa.st.orders.held.tid))
local cancel_oid = pa.st.orders.held.oid
check("setup: B still remembers the order", pb.st.orders.known[cancel_oid] ~= nil, "?")

-- (a) plain `cancel`
pa, pb = ordered_pair()
local plain_oid = pa.st.orders.held.oid
ORD.on_chat(pa.st, pa.w, pa.inf, 0, "cancel", 200, true, false)
ORD.on_chat(pb.st, pb.w, pb.inf, 0, "cancel", 200, true, false)
check("plain cancel: A lets go", pa.st.orders.held == nil, "held")
check("plain cancel: B does not pick it up",
      b_rebid(pa, pb, plain_oid, 200) == false, "re-bid")

-- (b) `cancel <bot>`
pa, pb = ordered_pair()
local named_oid = pa.st.orders.held.oid
ORD.on_chat(pa.st, pa.w, pa.inf, 0, "cancel socrates", 200, true, false)
ORD.on_chat(pb.st, pb.w, pb.inf, 0, "cancel socrates", 200, true, false)
check("cancel <bot>: A lets go", pa.st.orders.held == nil, "held")
check("cancel <bot>: B does not pick it up",
      b_rebid(pa, pb, named_oid, 200) == false, "re-bid")

-- (c) `last cancel`
pa, pb = ordered_pair()
local last_oid = pa.st.orders.held.oid
ORD.on_chat(pa.st, pa.w, pa.inf, 0, "last cancel", 200, true, false)
ORD.on_chat(pb.st, pb.w, pb.inf, 0, "last cancel", 200, true, false)
check("last cancel: A lets go", pa.st.orders.held == nil, "held")
check("last cancel: B does not pick it up",
      b_rebid(pa, pb, last_oid, 200) == false, "re-bid")

-- (d) `retreat`: the old order is cancelled, not handed round the team.
pa, pb = ordered_pair()
ORD.on_chat(pa.st, pa.w, pa.inf, 0, "socrates retreat", 200, true, false)
ORD.on_chat(pb.st, pb.w, pb.inf, 0, "socrates retreat", 200, true, false)
check("retreat: A is on take_cover now",
      (pa.st.orders.held or {}).kind == "take_cover",
      tostring((pa.st.orders.held or {}).kind))
check("retreat: B does not pick the old order up",
      (function()
         pump(pa, pb, 200)
         ORD.update(pb.st, pb.w, pb.inf, 201)
         return pb.st.orders.auctions[cancel_oid] == nil
                and pb.st.orders.known[cancel_oid] == nil
       end)(), "re-bid")

-- (e) a CAUTION ping on the holding bot
_G.EVENT_PING = 13
_G.PING_KIND_CAUTION = 1
_G.PING_KIND_BOT_COMMAND = 5
local function caution(sender, mx, my)
  local wx, wy = mx * 256 + 128, my * 256 + 128
  return { type = 13, data = { sender, 1,
           math.floor(wx / 256), wx % 256, math.floor(wy / 256), wy % 256 } }
end
pa, pb = ordered_pair()
local caut_oid = pa.st.orders.held.oid
pa.inf.events = { caution(0, 10, 10) }         -- on A's own tank
pb.inf.events = { caution(0, 10, 10) }
ORD.on_events(pa.st, pa.w, pa.inf, 200)
ORD.on_events(pb.st, pb.w, pb.inf, 200)
pa.inf.events, pb.inf.events = {}, {}
check("caution on a bot: A lets go", pa.st.orders.held == nil, "held")
check("caution on a bot: B does not pick it up",
      b_rebid(pa, pb, caut_oid, 200) == false, "re-bid")
_G.EVENT_PING = nil
_G.PING_KIND_CAUTION = nil
_G.PING_KIND_BOT_COMMAND = nil

-- (f) A GO-THERE ORDER THAT FINISHED ITS HOLD.  The job is done, so no
-- second bot is sent to stand on the square after the first walked away.
local ga, gb = BOT(1, 14, 14), BOT(2, 50, 50)
ORD.on_chat(ga.st, ga.w, ga.inf, 0, "!goto 15 15", 100, true, false)
ORD.on_chat(gb.st, gb.w, gb.inf, 0, "!goto 15 15", 100, true, false)
pump(ga, gb, 100)
ORD.update(ga.st, ga.w, ga.inf, 101)
ORD.update(gb.st, gb.w, gb.inf, 101)
pump(ga, gb, 101)
ORD.update(gb.st, gb.w, gb.inf, 102)
check("setup: A holds the go-there order",
      (ga.st.orders.held or {}).kind == "goto_tile",
      tostring((ga.st.orders.held or {}).kind))
local goto_oid = ga.st.orders.held.oid
ga.inf.tankx, ga.inf.tanky = 15 * 256 + 128, 15 * 256 + 128
ORD.update(ga.st, ga.w, ga.inf, 200)           -- arrival: the hold starts
check("setup: it arrived and is holding", ga.st.orders.held.hold == true,
      tostring(ga.st.orders.held and ga.st.orders.held.hold))
ORD.update(ga.st, ga.w, ga.inf, 200 + (C.ORDER_GOTO_HOLD_TICKS or 500))
check("the hold runs out and A lets go", ga.st.orders.held == nil, "held")
pump(ga, gb, 800)
ORD.update(gb.st, gb.w, gb.inf, 801)
check("a finished hold sends nobody else to the square",
      gb.st.orders.auctions[goto_oid] == nil
      and gb.st.orders.known[goto_oid] == nil
      and gb.st.orders.held == nil, "a second bot was sent")

-- A RELEASE IS STILL A HAND-BACK.  The other half of the same rule: a bot
-- that got busy or died drops the order with obr, and the next cheapest bot
-- has to go and do it.  (keel: ORDER_NO_HAND_BACK off.)
C.ORDER_NO_HAND_BACK = false
pa, pb = ordered_pair()
local rel_oid = pa.st.orders.held.oid
ORD.release_held(pa.st, pa.inf, nil, true)     -- no `cancelled`: a hand-back
check("a hand-back puts obr on the wire",
      pa.st.orders.out[#pa.st.orders.out] == "/info obr " .. rel_oid,
      tostring(pa.st.orders.out[#pa.st.orders.out]))
pb.st.orders.out = {}
pump(pa, pb, 300)
ORD.update(pb.st, pb.w, pb.inf, 301)
check("and B bids for it", (function()
  for _, line in ipairs(pb.st.orders.out) do
    if line:match("^/info obd " .. rel_oid .. " %d") then return true end
  end
  return false
end)(), table.concat(pb.st.orders.out, " | "))
check("and B ends up holding it",
      (pb.st.orders.held or {}).oid == rel_oid,
      tostring((pb.st.orders.held or {}).oid))
C.ORDER_NO_HAND_BACK = true
-- "DON'T PASS THE ORDER BACK" (ORDER_NO_HAND_BACK, the default): the obr
-- still goes out, but nobody re-bids and nobody else is sent.
pa, pb = ordered_pair()
rel_oid = pa.st.orders.held.oid
ORD.release_held(pa.st, pa.inf, nil, true)
check("no hand-back: obr is still on the wire",
      pa.st.orders.out[#pa.st.orders.out] == "/info obr " .. rel_oid,
      tostring(pa.st.orders.out[#pa.st.orders.out]))
pb.st.orders.out = {}
pump(pa, pb, 300)
ORD.update(pb.st, pb.w, pb.inf, 301)
ORD.update(pb.st, pb.w, pb.inf, 320)
check("no hand-back: B does not bid", #pb.st.orders.out == 0
      and next(pb.st.orders.auctions) == nil,
      table.concat(pb.st.orders.out, " | "))
check("no hand-back: B does not take it", pb.st.orders.held == nil,
      tostring((pb.st.orders.held or {}).oid))
check("keel hands orders back", C.PRESETS.keel.ORDER_NO_HAND_BACK == false, "?")

-- 6. gclaims IS CLEARED, so a bot that let an order go can win it back.
-- It never was, and the settle excludes anybody gclaims still lists as a
-- holder -- so the SAME order said again found "everybody already holds it"
-- and nobody went.
print("orders.lua -- a released bot can win its own order back")
st, w, inf = ST(), W(), I({ allies = 0 })
ORD.on_chat(st, w, inf, 0, "attack 5", 100, true, false)
ORD.update(st, w, inf, 101)
local back_oid = st.orders.held.oid
check("setup: the order is held and gclaims names us",
      st.orders.gclaims[back_oid] ~= nil and st.orders.gclaims[back_oid][1] ~= nil,
      "?")
ORD.release_held(st, inf, nil, true)           -- busy: hand it back
check("letting go takes us out of gclaims",
      (st.orders.gclaims[back_oid] or {})[1] == nil,
      tostring((st.orders.gclaims[back_oid] or {})[1]))
ORD.on_chat(st, w, inf, 0, "attack 5", 200, true, false)
check("the same order again opens an auction we are in",
      st.orders.auctions[back_oid] ~= nil
      and type(st.orders.auctions[back_oid].bids[1]) == "number",
      "no bid")
ORD.update(st, w, inf, 201)
check("and the released bot wins it back",
      (st.orders.held or {}).oid == back_oid,
      tostring((st.orders.held or {}).oid))

-- PING AGAIN STILL ADDS THE NEXT CLOSEST BOT.  A holds the pinged order; the
-- second ping grows it to two and B fills the new slot.
_G.EVENT_PING = 13
_G.PING_KIND_BOT_COMMAND = 5
_G.PING_KIND_CAUTION = 1
local function bping(sender, mx, my)
  local wx, wy = mx * 256 + 128, my * 256 + 128
  return { type = 13, data = { sender, 5,
           math.floor(wx / 256), wx % 256, math.floor(wy / 256), wy % 256 } }
end
local qa, qb = BOT(1, 10, 10), BOT(2, 50, 50)
qa.inf.events, qb.inf.events = { bping(0, 20, 20) }, { bping(0, 20, 20) }
ORD.on_events(qa.st, qa.w, qa.inf, 100)
ORD.on_events(qb.st, qb.w, qb.inf, 100)
qa.inf.events, qb.inf.events = {}, {}
pump(qa, qb, 100)
ORD.update(qa.st, qa.w, qa.inf, 101)
ORD.update(qb.st, qb.w, qb.inf, 101)
pump(qa, qb, 101)
ORD.update(qb.st, qb.w, qb.inf, 102)
check("setup: the first ping puts A on it",
      qa.st.orders.held ~= nil and qb.st.orders.held == nil,
      tostring(qa.st.orders.held and qa.st.orders.held.tid))
qa.inf.events, qb.inf.events = { bping(0, 21, 20) }, { bping(0, 21, 20) }
ORD.on_events(qa.st, qa.w, qa.inf, 150)
ORD.on_events(qb.st, qb.w, qb.inf, 150)
qa.inf.events, qb.inf.events = {}, {}
pump(qa, qb, 150)
ORD.update(qa.st, qa.w, qa.inf, 151)
ORD.update(qb.st, qb.w, qb.inf, 151)
check("ping again adds the next closest bot",
      qb.st.orders.held ~= nil and qb.st.orders.held.oid == qa.st.orders.held.oid,
      tostring(qb.st.orders.held and qb.st.orders.held.oid))
-- The first holder keeps it when the added bot's claim arrives: a repeat
-- ping makes a group, and a fellow taker's claim is not a rival's.
pump(qa, qb, 151)
ORD.update(qa.st, qa.w, qa.inf, 152)
ORD.update(qb.st, qb.w, qb.inf, 152)
check("and the first holder keeps it once the new claim arrives",
      qa.st.orders.held ~= nil and qb.st.orders.held ~= nil
      and qa.st.orders.held.oid == qb.st.orders.held.oid,
      tostring(qa.st.orders.held and qa.st.orders.held.oid) .. " "
      .. tostring(qb.st.orders.held and qb.st.orders.held.oid))
-- The same when the added bot is CHEAPER than the holder was: still a group.
do
  local ha, hb = BOT(1, 10, 10), BOT(2, 50, 50)
  ha.inf.events, hb.inf.events = { bping(0, 20, 20) }, { bping(0, 20, 20) }
  ORD.on_events(ha.st, ha.w, ha.inf, 100)
  ORD.on_events(hb.st, hb.w, hb.inf, 100)
  ha.inf.events, hb.inf.events = {}, {}
  pump(ha, hb, 100)
  ORD.update(ha.st, ha.w, ha.inf, 101)
  ORD.update(hb.st, hb.w, hb.inf, 101)
  pump(ha, hb, 101)
  ORD.update(hb.st, hb.w, hb.inf, 102)
  hb.inf.tankx, hb.inf.tanky = 23 * 256 + 128, 23 * 256 + 128
  ha.inf.events, hb.inf.events = { bping(0, 21, 20) }, { bping(0, 21, 20) }
  ORD.on_events(ha.st, ha.w, ha.inf, 150)
  ORD.on_events(hb.st, hb.w, hb.inf, 150)
  ha.inf.events, hb.inf.events = {}, {}
  pump(ha, hb, 150)
  ORD.update(ha.st, ha.w, ha.inf, 151)
  ORD.update(hb.st, hb.w, hb.inf, 151)
  pump(ha, hb, 151)
  ORD.update(ha.st, ha.w, ha.inf, 152)
  ORD.update(hb.st, hb.w, hb.inf, 152)
  check("a cheaper added bot does not knock the first holder off",
        ha.st.orders.held ~= nil and hb.st.orders.held ~= nil
        and ha.st.orders.held.oid == hb.st.orders.held.oid,
        tostring(ha.st.orders.held and ha.st.orders.held.oid) .. " "
        .. tostring(hb.st.orders.held and hb.st.orders.held.oid))
end
_G.EVENT_PING = nil
_G.PING_KIND_BOT_COMMAND = nil
_G.PING_KIND_CAUTION = nil

-- ── 3. THE ORDER TABLES ARE WALKED IN oid ORDER ─────────────────────────
-- pairs() over a hash is process-seeded, so two orders settling on one tick
-- settled in a different order in two runs of one recorded game.  Every loop
-- takes the keys, sorts them and walks the array.
print("orders.lua -- two orders settling in one tick settle in oid order")

check("sorted_keys sorts", (function()
  local k = ORD.sorted_keys({ [9000] = 1, [11] = 1, [700] = 1 })
  return #k == 3 and k[1] == 11 and k[2] == 700 and k[3] == 9000
end)(), "?")
check("sorted_keys of nothing is empty",
      #ORD.sorted_keys(nil) == 0 and #ORD.sorted_keys({}) == 0, "?")

-- Two live auctions this bot is the only bidder in.  The obc lines it puts on
-- the wire as each settles are the settle order, read from outside.
local function settle_oids(first_low)
  local s, ww, ii = ST(), W(), I({ allies = 0 })
  ORD.ping(s, 3, 1, 1)                       -- makes state.orders exist
  s.orders.pings = {}
  local lo = { oid = 111111, verb = "attack", kind = "attack_pill",
               tkind = "pill", tid = 5, sender = 0, sender_name = "Andrew",
               needs_shells = true }
  local hi = { oid = 222222, verb = "defend", kind = "defend_pill",
               tkind = "pill", tid = 9, sender = 0, sender_name = "Andrew",
               needs_shells = true }
  local a1, a2 = lo, hi
  if not first_low then a1, a2 = hi, lo end   -- the other insertion order
  for _, sp in ipairs({ a1, a2 }) do
    s.orders.known[sp.oid]    = { spec = sp, tick = 100 }
    s.orders.auctions[sp.oid] = { spec = sp, open = 0, want = 1,
                                  bids = { [1] = 10 }, answered = { [1] = true } }
  end
  ORD.update(s, ww, ii, 200)
  local seen = {}
  -- The first settle takes its order (obc).  The second one finds the bot
  -- on that job (ORDER_HOLDER_KEEPS_JOB) and offers it back (obo); with the
  -- knob off it takes that one too.  Either line marks a settle.
  for _, line in ipairs(s.orders.out) do
    local id = line:match("^/info obc (%d+) ") or line:match("^/info obo (%d+)$")
    if id then seen[#seen + 1] = tonumber(id) end
  end
  return table.concat(seen, ",")
end
check("the lower oid settles first, whatever order the table was built in",
      settle_oids(true) == "111111,222222", settle_oids(true))
check("and the other insertion order settles exactly the same way",
      settle_oids(false) == settle_oids(true), settle_oids(false))

-- ── 5. A BOT THAT DIES LETS THE ORDER GO ────────────────────────────────
-- init.lua's dead-tick block returns before ORD.update runs, so nothing
-- cleared the slot: a bot killed mid-hold came back with hold still set and
-- stood parked on its RESPAWN square for the rest of it.
print("orders.lua -- a death hands the order back, and the park needs the tile")

st, w, inf = ST(), W(), I({ allies = 0 })
ORD.on_chat(st, w, inf, 0, "!goto 15 15", 100, true, false)
ORD.update(st, w, inf, 101)
inf.tankx, inf.tanky = 15 * 256 + 128, 15 * 256 + 128
ORD.update(st, w, inf, 200)
check("setup: the order is in its hold", st.orders.held.hold == true, "?")
local death_oid = st.orders.held.oid
st.orders.out = {}
check("on_death lets the order go", ORD.on_death(st, inf) == true, "nothing held")
check("the slot is empty after a death", st.orders.held == nil and st._order == nil, "held")
check("and the hard lock went with it", st.command_goal == nil,
      tostring(st.command_goal and st.command_goal.kind))
check("a death is a HAND-BACK, so obr goes out",
      st.orders.out[1] == "/info obr " .. death_oid, tostring(st.orders.out[1]))
check("a death with no order does nothing", ORD.on_death(ST(), inf) == false, "?")

-- THE PARK.  It used to ask only whether the slot said "holding".
st, w, inf = ST(), W(), I({ allies = 0 })
ORD.on_chat(st, w, inf, 0, "!goto 15 15", 100, true, false)
ORD.update(st, w, inf, 101)
check("travel: not parked yet", ORD.hold_parked(st, inf) == false, "parked")
inf.tankx, inf.tanky = 15 * 256 + 128, 15 * 256 + 128
ORD.update(st, w, inf, 200)
check("standing on the square: parked", ORD.hold_parked(st, inf) == true, "not parked")
check("one square off is still parked",
      ORD.hold_parked(st, I({ tankx = 16 * 256 + 128,
                              tanky = 14 * 256 + 128 })) == true, "not parked")
check("respawned across the map: NOT parked",
      ORD.hold_parked(st, I({ tankx = 90 * 256 + 128,
                              tanky = 90 * 256 + 128 })) == false, "parked")
check("no order at all: not parked", ORD.hold_parked(ST(), inf) == false, "parked")

-- ── 7. ATTACK NEVER TAKES AN ALLY ───────────────────────────────────────
-- "attack socrates" built a real attack_tank order on a team-mate, and the
-- bot drove at it and idled there for ten seconds.
print("orders.lua -- attack on an ally is refused")

check("attack <ally bot> is refused",
      shape(P("attack socrates")) == "reply:Socrates is on our side",
      shape(P("attack socrates")))
check("attack <ally human> is refused too",
      shape(P("attack andrew")) == "reply:Andrew is on our side",
      shape(P("attack andrew")))
check("a prefix of an ally name is refused as well",
      shape(P("attack plat")) == "reply:Plato is on our side",
      shape(P("attack plat")))
check("all attack <ally> is refused",
      shape(P("all attack plato")) == "reply:Plato is on our side",
      shape(P("all attack plato")))
check("an ENEMY tank name is still an order",
      shape(P("attack hannibal")) == "attack who=auto tgt=tank:7",
      shape(P("attack hannibal")))
check("cancel <bot> is untouched: it is aimed at an ally on purpose",
      shape(P("cancel socrates")) == "cancel who=auto tgt=tank:1",
      shape(P("cancel socrates")))
-- At runtime the speaking bot says the line and nothing is ordered.
st, w, inf = ST(), W(), I({ allies = 0x17 })
ORD.on_chat(st, w, inf, 0, "attack seneca", 100, true, false)
check("runtime: the bot says so and starts nothing",
      st.orders.say[1] == "Seneca is on our side"
      and st.orders.held == nil and next(st.orders.auctions) == nil,
      tostring(st.orders.say[1]))

-- ── 8. ORDINARY CHAT IS NEVER ANSWERED "didn't understand" ──────────────
-- The gate matched the first word with the full three-tier matcher, and its
-- edit-distance tier turned plain talk into an order shape.  With a bot
-- called Case on the team, "cause we should push" was answered.
print("orders.lua -- ordinary chat gets no answer")

local CASE_ROSTER = {
  { pn = 1, name = "Case" },
  { pn = 2, name = "Socrates" },
}
local CASE_ALL = {
  { pn = 0, name = "Andrew", ally = true },
  { pn = 1, name = "Case", ally = true },
  { pn = 2, name = "Socrates", ally = true },
}
local function PC(text) return ORD.parse(text, CASE_ROSTER, CASE_ALL) end

check("'cause we should push' is ordinary chat",
      PC("cause we should push") == nil, shape(PC("cause we should push")))
check("'we should take the middle' is ordinary chat",
      PC("we should take the middle") == nil, shape(PC("we should take the middle")))
check("'nice shot' is ordinary chat", PC("nice shot") == nil, shape(PC("nice shot")))
check("'cant believe that' is ordinary chat",
      PC("cant believe that") == nil, shape(PC("cant believe that")))
-- VERBS ARE EXACT.  A typo in the verb is not an order at all, so it is not
-- answered either -- this is the rule commands.txt now states.
check("a typo'd VERB is ordinary chat", PC("attak pill 5") == nil,
      shape(PC("attak pill 5")))
check("'sweeping the floor' is ordinary chat",
      PC("sweeping the floor") == nil, shape(PC("sweeping the floor")))
-- And everything that DOES address the bots still lands.
check("the exact name still selects", shape(PC("case")) == "select:1", shape(PC("case")))
check("a prefix of the name still selects", shape(PC("soc")) == "select:2", shape(PC("soc")))
check("the exact name with a verb is still an order",
      shape(PC("case attack 5")) == "attack who=names(1) tgt=pill:5",
      shape(PC("case attack 5")))
-- A TYPO'D NAME is still forgiven, but only inside a line that is already an
-- order: there has to be a verb, and every word in front of it has to be a
-- name or a who-word.
check("a typo'd name in front of a verb is still an order",
      shape(P("socrtes attack 5")) == "attack who=names(1) tgt=pill:5",
      shape(P("socrtes attack 5")))
check("a typo'd name with no verb behind it says nothing",
      P("socrtes") == nil, shape(P("socrtes")))
check("a typo'd name and a verb, with junk between, says nothing",
      PC("cause we should attack it") == nil, shape(PC("cause we should attack it")))
-- The "!" still forces a line through the gate, as it always did.
check("!wibble is still answered", shape(PC("!wibble")) == "reply:didn't understand",
      shape(PC("!wibble")))
check("a bot's own ack is still ignored",
      PC("Got it! attack_pill #5") == nil, shape(PC("Got it! attack_pill #5")))
-- At runtime: no reply queued at all.
st, w, inf = ST(), W(), I({ allies = 0x17 })
check("runtime: ordinary chat is not even taken",
      ORD.on_chat(st, w, inf, 0, "cause we should push", 100, true, false) == false,
      "took it")
check("runtime: and nothing is said", st.orders == nil, "?")

-- =========================================================================
-- "Bots <= 7 tiles from a human will suicide when attacking a pill (no wall
-- blockers built)" — the lobby docs' last line.
--
-- The whole of the new input is util.human_ally_near: how far the nearest
-- HUMAN team-mate is, or nil. Everything downstream of it is the line
-- attack.lua already ran for a designated pill_suicider — _is_ppt off, so no
-- shield scan, no gather_trees and no build_walls — so this is the part worth
-- pinning, and pinning it exactly.
--
-- IT CANNOT BE A ROOST ROUND. Every seat in a headless round is a bot: the
-- server stamps PLAYER_FLAG_BOT as it seats one and no scenario op clears it
-- (docs/SCENARIO_API.md, "Bots and seats"), so a round cannot put a human
-- five squares from anything. See tests/roost/README.md.
-- =========================================================================
print("util.lua — a human team-mate standing close")
local UTIL = require("util")
-- me = p1. p0 is a human ally, p2 an ally BOT, p7 an enemy: allies has bits
-- 0,1,2 and player_bots has bits 1,2, which is the shape init.lua reads.
local function HI(list)
  local i = { player_number = 1, allies = 0x07, player_bots = 0x06, objects = {} }
  for _, e in ipairs(list) do
    i.objects[#i.objects + 1] = { type = 1, idnum = e[1],
                                  x = e[2] * 256, y = e[3] * 256, info = e[4] or 0 }
  end
  return i
end
local function near(list, tiles)
  return UTIL.human_ally_near(HI(list), 100, 100, tiles)
end
check("a human ally 5 away is seen at 7",   near({ { 0, 105, 100 } }, 7) == 5,
      tostring(near({ { 0, 105, 100 } }, 7)))
check("a human ally exactly 7 away is seen", near({ { 0, 100, 93 } }, 7) == 7,
      tostring(near({ { 0, 100, 93 } }, 7)))
check("a human ally 8 away is not",          near({ { 0, 108, 100 } }, 7) == nil,
      tostring(near({ { 0, 108, 100 } }, 7)))
check("a human ally 12 away is not",         near({ { 0, 100, 112 } }, 7) == nil,
      tostring(near({ { 0, 100, 112 } }, 7)))
-- THE DISCRIMINATION THAT MATTERS. A bot team-mate is not a person watching,
-- so it must never trigger the rule -- two bots side by side keep building.
check("an ally BOT standing on top of us is not a human",
      near({ { 2, 101, 100 } }, 7) == nil, tostring(near({ { 2, 101, 100 } }, 7)))
check("an ENEMY tank close by is not a human ally",
      near({ { 7, 101, 100, 0x80 } }, 7) == nil, tostring(near({ { 7, 101, 100, 0x80 } }, 7)))
-- Chebyshev, the way a screen is measured: a diagonal at (5,5) is 5, not 10.
check("distance is Chebyshev", near({ { 0, 105, 105 } }, 7) == 5,
      tostring(near({ { 0, 105, 105 } }, 7)))
check("the NEAREST human is the answer",
      near({ { 0, 106, 100 } }, 7) == 6, tostring(near({ { 0, 106, 100 } }, 7)))
check("no objects at all is nil", near({}, 7) == nil, tostring(near({}, 7)))
-- 0 tiles is the knob's OFF value and must short-circuit, whatever is there.
check("0 tiles turns the whole question off",
      near({ { 0, 100, 100 } }, 0) == nil, tostring(near({ { 0, 100, 100 } }, 0)))
check("keel ships it off",
      C.PRESETS.keel.ORDER_HUMAN_NEAR_SUICIDE_TILES == 0,
      tostring(C.PRESETS.keel.ORDER_HUMAN_NEAR_SUICIDE_TILES))
check("the live value is the 7 the docs promise",
      C.ORDER_HUMAN_NEAR_SUICIDE_TILES == 7,
      tostring(C.ORDER_HUMAN_NEAR_SUICIDE_TILES))

-- =========================================================================
-- PING SUICIDE RUN.  A bot-command ping on an enemy pill, then an ATTACK
-- ping from the same person on the same pill inside
-- PING_SUICIDE_WINDOW_TICKS (50 thinks = 1 s), sends every bot on that pill
-- at it until the tank or the pill dies.  One bot, p1 at (10,10); pill 5 at
-- (20,20).  Think ticks: 50 a second.
-- =========================================================================
print("orders.lua -- ping suicide run")
_G.EVENT_PING = 13
_G.PING_KIND_CAUTION = 1
_G.PING_KIND_BOT_COMMAND = 5
_G.PING_KIND_ATTACK = 3
local GOALS  = require("goals")
local ATTACK = require("attack")

-- A lone bot takes a bot-command order on pill 5 at t=100.  The auction has
-- nobody else to hear from, so a few updates settle it.
local function sbot()
  local b = BOT(1, 10, 10)
  b.inf.events = { ping(5, 0, 20, 20) }
  ORD.on_events(b.st, b.w, b.inf, 100)
  b.inf.events = {}
  return b
end
local function settle(b, from, to)
  for t = from, to do b.st.tick = t; ORD.update(b.st, b.w, b.inf, t) end
end
local function attack_ping(b, t, mx, my, sender)
  b.inf.events = { ping(3, sender or 0, mx or 20, my or 20) }
  b.st.tick = t
  ORD.on_events(b.st, b.w, b.inf, t)
  b.inf.events = {}
end
local function said(b, pat)
  for _, l in ipairs((b.st.orders or {}).say or {}) do
    if l:match(pat) then return true end
  end
  return false
end

-- =========================================================================
-- C.ORDER_OBEY_NOW: a person's order runs at once (Andrew 2026-12-28)
-- =========================================================================
do
  local function rig(sh, arm)
    local b = sbot()
    b.w.pills[5].health = 10
    b.inf.shells, b.inf.armour = sh, arm or 40
    b.st.goal = { kind = "explore", mx = 1, my = 1 }
    settle(b, 101, 115)
    return b, b.st._order
  end
  local b, o = rig(10)
  check("obey: the order asks for a goal check at once", b.st._force_replan_reason == "order_taken",
        tostring(b.st._force_replan_reason))
  check("obey: 10 shells for a 10-armour pill is enough", o and o.refuel_first == nil,
        tostring(o and o.refuel_first))
  b, o = rig(9)
  check("obey: 9 shells for a 10-armour pill refuels first", o.refuel_first == "shells", tostring(o.refuel_first))
  b.inf.shells = 12; settle(b, 116, 116)
  check("obey: a needed stop fills past the bare need", o.refuel_first == "shells" and not o.short_now,
        tostring(o.refuel_first))
  b.inf.shells = C.SHELLS_LOW; settle(b, 117, 117)
  check("obey: and ends at SHELLS_LOW", o.refuel_first == nil, tostring(o.refuel_first))
  b, o = rig(40, C.ARMOUR_LOW - 3)
  check("obey: low armour alone does not refuel first", o.refuel_first == nil, tostring(o.refuel_first))
  b, o = rig(40, C.ARMOUR_CRITICAL)
  check("obey: critical armour does", o.refuel_first == "armour", tostring(o.refuel_first))
  b, o = rig(12)
  b.st._order = o
  ORD.note_short_take(b.st, { kind = "attack_pill", target_id = 5 }, 14, 10)
  settle(b, 116, 116)
  check("obey: shells for walls in the way count too", o.refuel_first == "shells", tostring(o.refuel_first))

  b, o = rig(12)
  b.st.goal = { kind = "attack_pill", target_id = 5, mx = 20, my = 20 }
  b.inf.shells = 9; settle(b, 116, 116 + C.ORDER_SHORT_HOLD_THINKS - 1)
  check("obey: a short dip during the take is a shell in the air", o.refuel_first == nil, tostring(o.refuel_first))
  settle(b, 116 + C.ORDER_SHORT_HOLD_THINKS, 118 + C.ORDER_SHORT_HOLD_THINKS)
  check("obey: a shortage that lasts is real", o.refuel_first == "shells", tostring(o.refuel_first))

  -- the last shells are in the air and the bot took another goal
  b, o = rig(12)
  b.st.goal = { kind = "attack_pill", target_id = 5, mx = 20, my = 20, _on_target_in_flight = 4 }
  b.w.pills[5].health = 4; b.inf.shells = 0; settle(b, 116, 116)
  b.st.goal = { kind = "take_cover" }
  b.w.pills[5].health = 2; settle(b, 117, 140)
  check("obey: shells in the air count after the take goal ends", o.refuel_first == nil, tostring(o.refuel_first))
  settle(b, 118 + C.ORDER_AIR_HOLD_THINKS, 118 + C.ORDER_AIR_HOLD_THINKS)
  check("obey: and stop counting once they must have landed", o.refuel_first == "shells", tostring(o.refuel_first))

  -- the two markers: base, then target, one engine gap apart
  b, o = rig(3)
  b.st.goal = { kind = "refuel_at_base", mx = 30, my = 31 }
  local got = {}
  for t = 116, 190 do
    settle(b, t, t)
    local out = ORD.out_ping(b.st, {})
    if out.ping_kind then got[#got + 1] = { t, out.ping_x, out.ping_y } end
  end
  check("obey: refuel first places two markers, no more", #got == 2, tostring(#got))
  check("obey: the base first, then the target",
        got[2] ~= nil and got[1][2] == 30 * 256 + 128 and got[1][3] == 31 * 256 + 128
        and got[2][2] == 20 * 256 + 128 and got[2][3] == 20 * 256 + 128, "?")
  check("obey: the second waits out the engine's gap",
        got[2] ~= nil and got[2][1] - got[1][1] == C.BOT_PING_GAP_THINKS,
        got[2] and tostring(got[2][1] - got[1][1]) or "nil")

  -- pill #9 up for a reposition, goal attack_base #9: not busy
  b = BOT(1, 10, 10)
  b.st._repo_approved_pid = 9
  b.st.goal = { kind = "attack_base", target_id = 9, mx = 9, my = 9 }
  check("obey: a base with the reposition pill's number is not busy", not ORD.busy(b.st, b.inf), "?")
  b.st.goal = { kind = "capture_pill", target_id = 9, mx = 9, my = 9 }
  check("obey: the reposition itself is", select(2, ORD.busy(b.st, b.inf)) == "repositioning", "?")

  -- a handoff with no other allied bot does not wait for relief
  for _, alone in ipairs({ true, false }) do
    b = BOT(1, 10, 10)
    if alone then b.inf.player_bots = 0 end
    ORD.on_chat(b.st, b.w, b.inf, 0, "attack 5", 100, true, false)
    for t = 101, 130 do b.st.tick = t; ORD.update(b.st, b.w, b.inf, t) end
    local first = b.st.orders.held and b.st.orders.held.oid
    ORD.on_chat(b.st, b.w, b.inf, 0, "capture base 3", 130, true, false)
    for t = 131, 155 do b.st.tick = t; ORD.update(b.st, b.w, b.inf, t) end
    local h = b.st.orders.held
    check("obey: handoff alone=" .. tostring(alone), first ~= nil and h ~= nil
          and (h.oid ~= first) == alone, first, h and h.oid)
  end

  -- locks of the old goal
  b, o = rig(20)
  b.st.goal = { kind = "attack_base", target_id = 5, mx = 9, my = 9 }
  local take = { kind = "attack_pill", target_id = 5, mx = 20, my = 20 }
  check("obey: the ordered take breaks an old base lock (same id, other class)", ORD.breaks_lock(b.st, take), "?")
  check("obey: another goal does not",
        not ORD.breaks_lock(b.st, { kind = "attack_pill", target_id = 6, mx = 2, my = 2 }), "?")
  check("obey: a refuel the order does not need does not",
        not ORD.breaks_lock(b.st, { kind = "refuel_at_base", target_id = 1, mx = 2, my = 2 }), "?")
  b.st.goal = take
  check("obey: the ordered goal keeps its own locks",
        not ORD.breaks_lock(b.st, { kind = "capture_base", target_id = 6, mx = 2, my = 2 }), "?")
  o.sender = 255
  b.st.goal = { kind = "attack_base", target_id = 1, mx = 9, my = 9 }
  check("obey: a scenario hint breaks no lock", not ORD.breaks_lock(b.st, take), "?")

  C.ORDER_OBEY_NOW = false
  b, o = rig(9)
  check("obey off: no forced goal check, no stock latch",
        b.st._force_replan_reason ~= "order_taken" and o.refuel_first == nil, "?")
  C.ORDER_OBEY_NOW = true
end

-- 1. INSIDE THE WINDOW: attack ping 25 thinks (0.5 s) after the bot command.
local b = sbot()
settle(b, 101, 115)
check("suicide setup: the bot holds the attack_pill order",
      b.st.orders.held ~= nil and b.st.orders.held.kind == "attack_pill"
      and b.st.orders.held.tid == 5,
      tostring(b.st.orders.held and b.st.orders.held.kind))
attack_ping(b, 125)
check("attack ping 0.5 s after the bot command starts the run",
      b.st._suicide ~= nil and b.st._suicide.tid == 5 and b.st._suicide.sender == 0,
      tostring(b.st._suicide and b.st._suicide.tid))
check("the bot says one team-chat line for it",
      said(b, "^Suicide run on pill #5$"), table.concat(b.st.orders.say or {}, " | "))
check("a suicide bot is busy for new orders",
      select(2, ORD.busy(b.st, b.inf)) == "suicide run",
      tostring(select(2, ORD.busy(b.st, b.inf))))
check("the panel shows the run",
      ORD.panel_line(b.st, b.inf):match("SUICIDE RUN pill#5") ~= nil,
      ORD.panel_line(b.st, b.inf))
-- A second attack ping is not a second run and not a second chat line.
local nsay = #b.st.orders.say
attack_ping(b, 130)
check("a second attack ping inside the window says nothing more",
      #b.st.orders.say == nsay, tostring(#b.st.orders.say))

-- Exactly on the window edge (50 thinks = 1.0 s) still counts.
b = sbot(); settle(b, 101, 115)
attack_ping(b, 150)
check("attack ping at exactly 1.0 s still starts the run",
      b.st._suicide ~= nil, "nil")

-- 2. OUTSIDE THE WINDOW: 75 thinks = 1.5 s.
b = sbot(); settle(b, 101, 115)
attack_ping(b, 175)
check("attack ping 1.5 s after the bot command does NOT start the run",
      b.st._suicide == nil, tostring(b.st._suicide and b.st._suicide.tid))
check("and the bot keeps its ordinary order",
      b.st.orders.held ~= nil and b.st.orders.held.tid == 5, "?")
-- 51 thinks: one past the edge.
b = sbot(); settle(b, 101, 115)
attack_ping(b, 151)
check("attack ping at 1.02 s does NOT start the run", b.st._suicide == nil, "?")

-- The pair must match: same sender, same pill, bot command FIRST.
b = sbot(); settle(b, 101, 115)
attack_ping(b, 120, 20, 20, 2)          -- p2 sent the attack ping, p0 the command
check("another player's attack ping does not trigger", b.st._suicide == nil, "?")
b = sbot(); settle(b, 101, 115)
b.w.pills[6] = { mx = 25, my = 25, owner = "hostile", health = 10 }
attack_ping(b, 120, 25, 25)
check("an attack ping on a different pill does not trigger", b.st._suicide == nil, "?")
do
  local r = BOT(1, 10, 10)
  attack_ping(r, 100)
  r.inf.events = { ping(5, 0, 20, 20) }
  ORD.on_events(r.st, r.w, r.inf, 110)
  r.inf.events = {}
  settle(r, 111, 125)
  check("attack THEN bot command does not trigger (order matters)",
        r.st._suicide == nil, "?")
end
-- An attack ping on its own orders nothing.
do
  local r = BOT(1, 10, 10)
  attack_ping(r, 100)
  check("a lone attack ping orders nothing",
        r.st._suicide == nil and (r.st.orders == nil or r.st.orders.held == nil), "?")
end

-- The knob off (the keel value) turns the trigger off.
C.PING_SUICIDE_ENABLED = false
b = sbot(); settle(b, 101, 115)
attack_ping(b, 125)
check("PING_SUICIDE_ENABLED=false: no run", b.st._suicide == nil, "?")
C.PING_SUICIDE_ENABLED = true
check("keel turns the suicide run off",
      C.PRESETS.keel.PING_SUICIDE_ENABLED == false,
      tostring(C.PRESETS.keel.PING_SUICIDE_ENABLED))
check("the window is 50 thinks (1 s) live and in keel",
      C.PING_SUICIDE_WINDOW_TICKS == 50 and C.PRESETS.keel.PING_SUICIDE_WINDOW_TICKS == 50,
      tostring(C.PING_SUICIDE_WINDOW_TICKS))

-- The attack ping lands while the auction is still open: the bot that wins
-- it afterwards goes too.
b = sbot()
attack_ping(b, 104)
check("attack ping during the auction: no run yet (nobody holds it)",
      b.st._suicide == nil, "?")
settle(b, 105, 120)
check("the bot that wins the auction afterwards starts the run",
      b.st._suicide ~= nil and b.st._suicide.tid == 5,
      tostring(b.st._suicide and b.st._suicide.tid))

-- A bot already attacking pill 5 on its own choice (no order) goes too.
-- The man is out of the tank, so the bot is busy and takes no order.
do
  local r = BOT(1, 10, 10)
  r.st.goal = { kind = "attack_pill", target_id = 5, mx = 20, my = 20 }
  r.inf.man_status = 99
  r.inf.events = { ping(5, 0, 20, 20) }
  ORD.on_events(r.st, r.w, r.inf, 100)
  r.inf.events = {}
  attack_ping(r, 110)
  check("a bot already attacking the pill with no order joins the run",
        r.st._suicide ~= nil and r.st._suicide.tid == 5
        and r.st.orders.held == nil,
        tostring(r.st._suicide and r.st._suicide.tid))
end

-- 3. DURING THE RUN: no refuel, no flee, no armour or shell gate.
b = sbot(); settle(b, 101, 115); attack_ping(b, 125)
b.inf.armour, b.inf.shells = 2, 0
local g = GOALS.pick_goal(b.st, b.w, b.inf, true)
check("pick_goal at armour 2, 0 shells: the suicide goal, nothing else",
      g and g.kind == "attack_pill" and g.target_id == 5 and g._ping_suicide == true
      and g.substate == "kill_hardline",
      tostring(g and g.kind))
b.st.orders.say = {}
settle(b, 126, 200)
check("no refuel line while on the run at 0 shells",
      not said(b, "Refuelling"), table.concat(b.st.orders.say or {}, " | "))
-- The lock undoes whatever else replaced the goal this think.
for _, kind in ipairs({ "flee_pill", "refuel_at_base", "take_cover", "escape_water",
                        "rescue_lgm" }) do
  b.st.goal = { kind = kind, mx = 3, my = 3 }
  local on = ORD.suicide_lock(b.st, b.w, b.inf, 201)
  check("the lock replaces a " .. kind .. " goal with the run",
        on and b.st.goal.kind == "attack_pill" and b.st.goal._ping_suicide
        and b.st.goal.target_id == 5,
        tostring(b.st.goal.kind))
end
-- The substate machine keeps it in kill_hardline and retries a dead end.
b.st.goal.substate = "plan_position"
b.st.goal._hardline_abort = "no navigable tile beside pill"
b.st.goal._hardline_bad = { [1] = true }
ATTACK.update_attack_substate(b.st.goal, b.st, b.w, b.inf)
check("the substate machine holds kill_hardline",
      b.st.goal.kind == "attack_pill" and b.st.goal.substate == "kill_hardline",
      tostring(b.st.goal.substate))
check("a kill_hardline dead end is retried, not given up",
      b.st.goal._hardline_abort == nil and b.st.goal._hardline_bad == nil
      and b.st._suicide ~= nil, tostring(b.st.goal._hardline_abort))
check("the order does not lapse under the run",
      b.st.orders.held ~= nil and (b.st.orders.held.expiry or 0) >= 200,
      tostring(b.st.orders.held and b.st.orders.held.expiry))
b.st.orders.held.expiry = 150
settle(b, 201, 205)
check("an expired order focus is kept alive while the run stands",
      b.st.orders.held ~= nil and b.st._suicide ~= nil, "?")

-- 4. HOW IT ENDS.
-- Pill dead (armour 0): the lock ends the run and clears the goal.
b = sbot(); settle(b, 101, 115); attack_ping(b, 125)
ORD.suicide_lock(b.st, b.w, b.inf, 126)
b.w.pills[5].health = 0
local on = ORD.suicide_lock(b.st, b.w, b.inf, 127)
check("pill dead: the run ends", not on and b.st._suicide == nil, "?")
check("pill dead: the suicide goal is cleared",
      not (b.st.goal and b.st.goal._ping_suicide), tostring(b.st.goal and b.st.goal.kind))
-- Pill captured by us, pill in a tank, pill gone.
for _, case in ipairs({ { "ours",    function(p) p.owner = "friendly" end },
                        { "carried", function(p) p.in_tank = true end },
                        { "gone",    function(p, w) w.pills[5] = nil end } }) do
  b = sbot(); settle(b, 101, 115); attack_ping(b, 125)
  case[2](b.w.pills[5], b.w)
  ORD.suicide_lock(b.st, b.w, b.inf, 126)
  check("pill " .. case[1] .. ": the run ends", b.st._suicide == nil, "?")
end
-- The substate machine ends it too when the pill dies between locks.
b = sbot(); settle(b, 101, 115); attack_ping(b, 125)
ORD.suicide_lock(b.st, b.w, b.inf, 126)
b.w.pills[5].health = 0
ATTACK.update_attack_substate(b.st.goal, b.st, b.w, b.inf)
check("substate machine: pill dead clears the suicide goal",
      not (b.st.goal and b.st.goal._ping_suicide), tostring(b.st.goal and b.st.goal.kind))
-- Tank died.
b = sbot(); settle(b, 101, 115); attack_ping(b, 125)
ORD.on_death(b.st, b.inf)
check("tank died: the run ends", b.st._suicide == nil, "?")
-- The escape hatch: cancel.
b = sbot(); settle(b, 101, 115); attack_ping(b, 125)
ORD.on_chat(b.st, b.w, b.inf, 0, "cancel", 130, true, false)
check("a bare cancel from the sender ends the run", b.st._suicide == nil, "?")
b = sbot(); settle(b, 101, 115); attack_ping(b, 125)
ORD.on_chat(b.st, b.w, b.inf, 0, "cancel all", 130, true, false)
check("cancel all ends the run", b.st._suicide == nil, "?")
-- The escape hatch: caution on the bot, or on the pill.
b = sbot(); settle(b, 101, 115); attack_ping(b, 125)
b.inf.events = { ping(1, 0, 10, 10) }
ORD.on_events(b.st, b.w, b.inf, 130)
check("caution on the bot ends the run", b.st._suicide == nil, "?")
b = sbot(); settle(b, 101, 115); attack_ping(b, 125)
b.inf.events = { ping(1, 0, 20, 20) }
ORD.on_events(b.st, b.w, b.inf, 130)
check("caution on the pill ends the run", b.st._suicide == nil, "?")
-- The same caution after the run has kept its order past the 60 s focus:
-- the prune has dropped the order from o.known by then, and the caution
-- must still cancel it, not leave the bot attacking until "order lapsed".
do
  b = sbot(); settle(b, 101, 115); attack_ping(b, 125)
  local oid = b.st.orders.held and b.st.orders.held.oid
  settle(b, 3300, 3300)
  check("setup: a 64 s run still holds its order, pruned from o.known",
        b.st._suicide ~= nil and b.st.orders.held ~= nil
        and b.st.orders.held.oid == oid and b.st.orders.known[oid] == nil, "?")
  b.st.orders.say, b.st.orders.out = {}, {}
  b.inf.events = { ping(1, 0, 20, 20) }
  ORD.on_events(b.st, b.w, b.inf, 3301)
  b.inf.events = {}
  check("a late caution on the pill ends the run AND cancels the order",
        b.st._suicide == nil and b.st.orders.held == nil,
        tostring(b.st.orders.held and b.st.orders.held.kind))
  check("it says Released", said(b, "^Released$"),
        table.concat(b.st.orders.say or {}, " | "))
  check("and the cancel goes out as obx",
        (b.st.orders.out[1] or ""):match("^/info obx ") ~= nil,
        tostring(b.st.orders.out[1]))
end
-- A bot running on its own choice (no order): the caution ends the run and
-- does NOT go on to retreat it.
do
  local r = BOT(1, 10, 10)
  r.st.goal = { kind = "attack_pill", target_id = 5, mx = 20, my = 20 }
  r.inf.man_status = 99
  r.inf.events = { ping(5, 0, 20, 20) }
  ORD.on_events(r.st, r.w, r.inf, 100)
  attack_ping(r, 110)
  r.inf.man_status = 0
  r.inf.events = { ping(1, 0, 10, 10) }
  ORD.on_events(r.st, r.w, r.inf, 120)
  check("caution on an order-less runner ends the run, no retreat",
        r.st._suicide == nil and r.st.orders.held == nil,
        tostring(r.st.orders.held and r.st.orders.held.kind))
end

-- A HUMAN TEAM-MATE CLOSE BY starts the same run.  p0 is the human, p1 the
-- bot at (10,10) holding an attack_pill ORDER on pill 5, with the goal that
-- order gives it.  No ping at all.
local function hold_attack(r, tid)
  ORD.update(r.st, r.w, r.inf, 99)               -- builds r.st.orders
  r.st.orders.held = { oid = 4242, kind = "attack_pill", tid = tid or 5,
                       expiry = 1e9 }
end
local function hbot(hx, hy)
  local r = BOT(1, 10, 10)
  r.st.goal = { kind = "attack_pill", target_id = 5, mx = 20, my = 20 }
  r.inf.player_bots = 0x02
  r.inf.objects = { { type = 1, idnum = 0, x = hx * 256, y = hy * 256, info = 0 } }
  hold_attack(r)
  return r
end
-- These cases are the "near is enough" rule (ORDER_HUMAN_NEAR_NEEDS_SHOOTING
-- off, the keel value); the shooting rule has its own cases below.
C.ORDER_HUMAN_NEAR_NEEDS_SHOOTING = false
do
  local r = hbot(15, 10)
  ORD.human_near_suicide(r.st, r.w, r.inf, 100)
  check("human 5 away: the attack_pill goal becomes a suicide run",
        r.st._suicide ~= nil and r.st._suicide.tid == 5 and r.st._suicide.sender == 0,
        tostring(r.st._suicide and r.st._suicide.tid))
  ORD.suicide_lock(r.st, r.w, r.inf, 101)
  check("human-near run: the lock puts the suicide goal in",
        r.st.goal._ping_suicide == true and r.st.goal.target_id == 5, "?")
  r.inf.objects = {}
  ORD.human_near_suicide(r.st, r.w, r.inf, 102)
  ORD.suicide_lock(r.st, r.w, r.inf, 102)
  check("the human drives off: the run stands", r.st._suicide ~= nil, "?")
  ORD.on_chat(r.st, r.w, r.inf, 0, "cancel", 110, true, false)
  check("a bare cancel from that human ends the run", r.st._suicide == nil, "?")
  r.inf.objects = { { type = 1, idnum = 0, x = 15 * 256, y = 10 * 256, info = 0 } }
  r.st.goal = { kind = "attack_pill", target_id = 5, mx = 20, my = 20 }
  hold_attack(r)
  ORD.human_near_suicide(r.st, r.w, r.inf, 111)
  check("after the cancel it does not restart on the same pill", r.st._suicide == nil, "?")
  r.st.goal = { kind = "refuel" }
  ORD.human_near_suicide(r.st, r.w, r.inf, 112)
  r.st.goal = { kind = "attack_pill", target_id = 5, mx = 20, my = 20 }
  ORD.human_near_suicide(r.st, r.w, r.inf, 113)
  check("after some other goal the rule arms again", r.st._suicide ~= nil, "?")
end
do
  local r = hbot(18, 10)
  ORD.human_near_suicide(r.st, r.w, r.inf, 100)
  check("human 8 away: no run", r.st._suicide == nil, "?")
  r = hbot(11, 10)
  r.inf.player_bots = 0x03
  ORD.human_near_suicide(r.st, r.w, r.inf, 100)
  check("an ally BOT close by: no run", r.st._suicide == nil, "?")
  r = hbot(11, 10)
  r.st.goal = { kind = "defend_pill", target_id = 5, mx = 20, my = 20 }
  ORD.human_near_suicide(r.st, r.w, r.inf, 100)
  check("a human close by and a non-attack goal: no run", r.st._suicide == nil, "?")
  r = hbot(11, 10)
  r.st.orders.held = nil
  ORD.human_near_suicide(r.st, r.w, r.inf, 100)
  check("a human close by and a self-chosen attack_pill goal: no run",
        r.st._suicide == nil, "?")
  r = hbot(11, 10)
  hold_attack(r, 9)
  ORD.human_near_suicide(r.st, r.w, r.inf, 100)
  check("a human close by and an order on a different pill: no run",
        r.st._suicide == nil, "?")
  C.ORDER_HUMAN_NEAR_SUICIDE_RUN = false
  r = hbot(11, 10)
  ORD.human_near_suicide(r.st, r.w, r.inf, 100)
  check("ORDER_HUMAN_NEAR_SUICIDE_RUN=false: no run", r.st._suicide == nil, "?")
  C.ORDER_HUMAN_NEAR_SUICIDE_RUN = true
  check("keel turns the human-near run off",
        C.PRESETS.keel.ORDER_HUMAN_NEAR_SUICIDE_RUN == false, "?")
end
C.ORDER_HUMAN_NEAR_NEEDS_SHOOTING = true

-- THE HUMAN MUST BE SHOOTING AT THE PILL (ORDER_HUMAN_NEAR_NEEDS_SHOOTING,
-- 2026-10-02).  Human p0 at (14,15): 5 tiles from the bot, 8.5 tiles from
-- the centre of pill 5 at (20,20).  A shell is the human's when the engine
-- names him as its owner (ob.owner); its exact heading is ob.angle, and
-- ob.direction is the 16-point snap, which the rule must not use.
_G.OBJECT_SHOT = _G.OBJECT_SHOT or 2
local U = require("util")
local function shell_from(r, hx, hy, frac, owner)
  local pcx, pcy = 20 * 256 + 128, 20 * 256 + 128
  local sx = hx * 256 + (pcx - hx * 256) * frac
  local sy = hy * 256 + (pcy - hy * 256) * frac
  local a = U.aim_at(hx * 256, hy * 256, pcx, pcy)
  return { type = _G.OBJECT_SHOT, x = math.floor(sx), y = math.floor(sy), info = 0,
           owner = owner or 0, angle = a, life = 60,
           direction = (math.floor((a + 8) / 16) * 16) % 256 }
end
do
  check("shooting rule is on live", C.ORDER_HUMAN_NEAR_NEEDS_SHOOTING == true, "?")
  check("keel turns the shooting rule off (near is enough)",
        C.PRESETS.keel.ORDER_HUMAN_NEAR_NEEDS_SHOOTING == false, "?")
  local r = hbot(14, 15)
  ORD.note_human_shooting(r.st, r.w, r.inf, 100)
  ORD.human_near_suicide(r.st, r.w, r.inf, 100)
  check("shooting rule: a human 5 away who is not shooting: no run",
        r.st._suicide == nil, "?")
  r.inf.objects[2] = shell_from(r, 14, 15, 0.9)
  ORD.note_human_shooting(r.st, r.w, r.inf, 101)
  ORD.human_near_suicide(r.st, r.w, r.inf, 101)
  check("shooting rule: a shell from that human on the pill: the run starts",
        r.st._suicide ~= nil and r.st._suicide.sender == 0, "?")

  r = hbot(14, 15)
  r.inf.objects[2] = shell_from(r, 14, 15, 0.9)
  ORD.note_human_shooting(r.st, r.w, r.inf, 100)
  r.inf.objects[2] = nil
  ORD.human_near_suicide(r.st, r.w, r.inf, 100 + C.ORDER_HUMAN_SHOOTING_WINDOW_TICKS + 1)
  check("shooting rule: the last shot is older than the window: no run",
        r.st._suicide == nil, "?")

  -- A human shell 6 tiles out, flying across the pill line: no.
  r = hbot(14, 15)
  local sh = shell_from(r, 14, 15, 0.3)
  sh.angle = (sh.angle + 64) % 256
  r.inf.objects[2] = sh
  ORD.note_human_shooting(r.st, r.w, r.inf, 100)
  ORD.human_near_suicide(r.st, r.w, r.inf, 100)
  check("shooting rule: a human shell whose line misses the pill: no run",
        r.st._suicide == nil, "?")

  -- Human p0 at (13,17), 8.3 tiles from the pill centre, fires at it.  The
  -- shell has flown 2 tiles; the bot sits ON the line between the human and
  -- the pill (where SUICIDE_PACE_AHEAD_TILES puts it).  The shell's 16-point
  -- direction is 4 brads off; the exact angle is what counts.
  r = hbot(13, 17)
  local s8 = shell_from(r, 13, 17, 0.25)
  r.inf.tankx = math.floor(13 * 256 + (20 * 256 + 128 - 13 * 256) * 0.15)
  r.inf.tanky = math.floor(17 * 256 + (20 * 256 + 128 - 17 * 256) * 0.15)
  r.inf.objects[2] = s8
  ORD.note_human_shooting(r.st, r.w, r.inf, 100)
  ORD.human_near_suicide(r.st, r.w, r.inf, 100)
  check("shooting rule: a human shell from ~8 tiles, bot on the line: the run starts",
        r.st._suicide ~= nil and r.st._suicide.sender == 0,
        string.format("angle=%d dir=%d", s8.angle, s8.direction))

  -- Same shot, but an enemy tank sits on the shell's line between the shell
  -- and the pill: the human is shooting at the tank, not the pill.  An enemy
  -- tank beyond the pill does not take the shot.
  local function foe_at(frac)
    return { type = _G.OBJECT_TANK, info = _G.OBJECT_HOSTILE,
             x = math.floor(13 * 256 + (20 * 256 + 128 - 13 * 256) * frac),
             y = math.floor(17 * 256 + (20 * 256 + 128 - 17 * 256) * frac) }
  end
  for _, case in ipairs({ { 0.6, false, "an enemy tank on the line before the pill: no run" },
                          { 1.3, true,  "an enemy tank on the line beyond the pill: the run starts" } }) do
    r = hbot(13, 17)
    r.inf.tankx = math.floor(13 * 256 + (20 * 256 + 128 - 13 * 256) * 0.15)
    r.inf.tanky = math.floor(17 * 256 + (20 * 256 + 128 - 17 * 256) * 0.15)
    r.inf.objects[2] = shell_from(r, 13, 17, 0.25)
    r.inf.objects[3] = foe_at(case[1])
    ORD.note_human_shooting(r.st, r.w, r.inf, 100)
    ORD.human_near_suicide(r.st, r.w, r.inf, 100)
    check("shooting rule: " .. case[3], (r.st._suicide ~= nil) == case[2], "?")
  end
  -- An enemy tank before the pill but 1.5 tiles beside the line does not
  -- take the shot.  ORDER_HUMAN_SHOT_SKIP_TANK_ON_LINE=false: a tank on the
  -- line does not either.
  local function run_with_foe(foe)
    r = hbot(13, 17)
    r.inf.tankx = math.floor(13 * 256 + (20 * 256 + 128 - 13 * 256) * 0.15)
    r.inf.tanky = math.floor(17 * 256 + (20 * 256 + 128 - 17 * 256) * 0.15)
    r.inf.objects[2] = shell_from(r, 13, 17, 0.25)
    r.inf.objects[3] = foe
    ORD.note_human_shooting(r.st, r.w, r.inf, 100)
    ORD.human_near_suicide(r.st, r.w, r.inf, 100)
    return r.st._suicide ~= nil
  end
  do
    local lx, ly = 20 * 256 + 128 - 13 * 256, 20 * 256 + 128 - 17 * 256
    local len = math.sqrt(lx * lx + ly * ly)
    local f = foe_at(0.6)
    f.x = math.floor(f.x - ly / len * 384)
    f.y = math.floor(f.y + lx / len * 384)
    check("shooting rule: an enemy tank 1.5 tiles beside the line: the run starts",
          run_with_foe(f), "?")
  end
  C.ORDER_HUMAN_SHOT_SKIP_TANK_ON_LINE = false
  check("shooting rule: ORDER_HUMAN_SHOT_SKIP_TANK_ON_LINE=false: a tank on the line does not stop the run",
        run_with_foe(foe_at(0.6)), "?")
  C.ORDER_HUMAN_SHOT_SKIP_TANK_ON_LINE = true
  check("keel turns the tank-on-line skip off",
        C.PRESETS.keel.ORDER_HUMAN_SHOT_SKIP_TANK_ON_LINE == false, "?")

  -- The BOT'S OWN shell hits the pill while the human watches, facing the
  -- pill from 7.8 tiles: not the human shooting.
  r = hbot(15, 15)
  r.inf.objects[1].direction = U.aim_at(15 * 256, 15 * 256, 20 * 256 + 128, 20 * 256 + 128)
  ORD.note_human_shooting(r.st, r.w, r.inf, 100)
  r.inf.objects[2] = shell_from(r, 10, 10, 0.95, 1)     -- owner p1 = this bot
  r.w.pills[5].health = 9
  ORD.note_human_shooting(r.st, r.w, r.inf, 101)
  ORD.human_near_suicide(r.st, r.w, r.inf, 101)
  check("shooting rule: the bot's own shell hits the pill, human watching: no run",
        r.st._suicide == nil, "?")
  check("shooting rule: the bot's own hit marks no human as shooting",
        ORD.human_shooters(r.st, 5, 101) == nil, "?")

  -- An ally BOT's shell and a pill's shell on the pill: not a human.
  r = hbot(14, 15)
  r.inf.player_bots = 0x06
  r.inf.objects[2] = shell_from(r, 14, 15, 0.9, 2)
  r.inf.objects[3] = shell_from(r, 14, 15, 0.9, 255)
  ORD.note_human_shooting(r.st, r.w, r.inf, 100)
  check("shooting rule: an ally bot's or a pill's shell is not a human shot",
        ORD.human_shooters(r.st, 5, 100) == nil, "?")
end

-- ATTACK PING = CHARGE NOW (PING_ATTACK_CHARGE_NOW, 2026-10-02).  An ATTACK
-- ping on its own, on the pill the bot's attack_pill goal is after, from a
-- human team-mate.
do
  check("charge-now is on live", C.PING_ATTACK_CHARGE_NOW == true, "?")
  check("keel turns charge-now off", C.PRESETS.keel.PING_ATTACK_CHARGE_NOW == false, "?")
  local function cbot()
    local r = BOT(1, 10, 10)
    r.st.goal = { kind = "attack_pill", target_id = 5, mx = 20, my = 20 }
    return r
  end
  local r = cbot()
  attack_ping(r, 100)
  check("charge-now: an ATTACK ping on the bot's own target starts it",
        r.st._charge_now ~= nil and r.st._charge_now.tid == 5 and r.st._suicide == nil, "?")
  ORD.charge_now_check(r.st, r.w, r.inf, 101)
  check("charge-now: it stands while the goal is on that pill", r.st._charge_now ~= nil, "?")
  r.st.goal = { kind = "refuel" }
  ORD.charge_now_check(r.st, r.w, r.inf, 102)
  check("charge-now: it ends when the goal ends", r.st._charge_now == nil, "?")

  r = cbot()
  attack_ping(r, 100, 30, 30)
  check("charge-now: an ATTACK ping somewhere else: nothing", r.st._charge_now == nil, "?")

  r = cbot()
  r.st.goal = { kind = "attack_pill", target_id = 9, mx = 60, my = 60 }
  attack_ping(r, 100)
  check("charge-now: a ping on a pill that is not its target: nothing",
        r.st._charge_now == nil, "?")

  r = cbot()
  attack_ping(r, 100)
  r.inf.events = { ping(1, 0, 20, 20) }
  ORD.on_events(r.st, r.w, r.inf, 110)
  r.inf.events = {}
  check("charge-now: a caution on the pill ends it", r.st._charge_now == nil, "?")
  r = cbot()
  attack_ping(r, 100)
  r.inf.events = { ping(1, 0, 10, 10) }
  ORD.on_events(r.st, r.w, r.inf, 110)
  r.inf.events = {}
  check("charge-now: a caution on the bot ends it", r.st._charge_now == nil, "?")

  r = cbot()
  attack_ping(r, 100)
  r.w.pills[5].health = 0
  ORD.charge_now_check(r.st, r.w, r.inf, 101)
  check("charge-now: it ends when the pill dies", r.st._charge_now == nil, "?")

  r = cbot()
  attack_ping(r, 100)
  ORD.on_death(r.st, r.inf)
  check("charge-now: it ends when the tank dies", r.st._charge_now == nil, "?")

  C.PING_ATTACK_CHARGE_NOW = false
  r = cbot()
  attack_ping(r, 100)
  check("PING_ATTACK_CHARGE_NOW=false: a lone ATTACK ping does nothing",
        r.st._charge_now == nil, "?")
  C.PING_ATTACK_CHARGE_NOW = true

  -- The double ping is still the suicide run, not a charge.
  local b = sbot(); settle(b, 101, 115); attack_ping(b, 125)
  check("charge-now: bot-command + ATTACK double ping is still the suicide run",
        b.st._suicide ~= nil and b.st._charge_now == nil, "?")

  -- CHARGE NOW IGNORES SAFETY (C.CHARGE_NOW_IGNORE_SAFETY): the bot's own
  -- armour, trees and ammo no longer stop the charge.
  check("charge-now ignores safety live", C.CHARGE_NOW_IGNORE_SAFETY == true, "?")
  check("keel turns the safety waiver off",
        C.PRESETS.keel.CHARGE_NOW_IGNORE_SAFETY == false, "?")
  r = cbot()
  attack_ping(r, 100)
  r.inf.armour, r.inf.shells, r.inf.trees = 2, 0, 0
  local cg = r.st.goal
  check("charge-now: charge_now_holds while the goal is on the pill",
        GOALS.charge_now_holds(r.st) == true, "?")
  local pg = GOALS.pick_goal(r.st, r.w, r.inf, true)
  check("charge-now: pick_goal at armour 2, 0 shells keeps the attack goal",
        pg == cg, tostring(pg and pg.kind))
  local hp = C.ATTACK_PILL_UNSAFE_HP_THRESHOLD
  local low = { armour = 0 }
  check("armour floor still applies without charge-now",
        ATTACK.armour_unsafe_for_pill_take(low, hp, false, {}) ~= nil, "?")
  check("charge-now: no armour-floor abort",
        ATTACK.armour_unsafe_for_pill_take(low, hp, false, { _charge_now = true }) == nil, "?")
  C.CHARGE_NOW_IGNORE_SAFETY = false
  check("CHARGE_NOW_IGNORE_SAFETY=false: the armour floor is back",
        ATTACK.armour_unsafe_for_pill_take(low, hp, false, { _charge_now = true }) ~= nil, "?")
  C.CHARGE_NOW_IGNORE_SAFETY = true
  r.st.goal = { kind = "refuel" }
  check("charge-now: charge_now_holds is false once the goal leaves the pill",
        GOALS.charge_now_holds(r.st) == false, "?")
end

-- A HUMAN SHOOTING THE PILL = CHARGE NOW (HUMAN_SHOOTING_CHARGE_NOW,
-- 2026-10-02).  Human p0 at (26,20): 6 tiles from pill 5, 16 from the bot
-- at (10,10), so no human-near suicide run can start.  The steps are the
-- order init.lua runs them in.
do
  check("the human rush rules are off by default", HUMAN_RUSH_OFF, "?")
  check("keel turns the human-shooting charge off",
        C.PRESETS.keel.HUMAN_SHOOTING_CHARGE_NOW == false, "?")
  local function think(r, t)
    r.st.tick = t
    ORD.note_human_shooting(r.st, r.w, r.inf, t)
    if not r.st._suicide then ORD.human_near_suicide(r.st, r.w, r.inf, t) end
    if r.st._suicide then ORD.suicide_lock(r.st, r.w, r.inf, t) end
    ORD.human_shooting_charge(r.st, r.w, r.inf, t)
    ORD.charge_now_check(r.st, r.w, r.inf, t)
  end
  local function shbot()
    local r = hbot(26, 20)
    r.st.orders.held = nil                  -- a goal the bot chose itself
    return r
  end
  local r = shbot()
  think(r, 100)
  check("human-shooting: a human who is not shooting: no charge",
        r.st._charge_now == nil, "?")
  r.inf.objects[2] = shell_from(r, 26, 20, 0.9)
  think(r, 101)
  check("human-shooting: a shell from the human on the pill starts charge now (self-chosen goal)",
        r.st._charge_now ~= nil and r.st._charge_now.tid == 5
        and r.st._charge_now.sender == 0 and r.st._suicide == nil,
        tostring(r.st._charge_now and r.st._charge_now.sender))
  r.inf.objects[2] = nil
  think(r, 102)
  check("human-shooting: the charge stands while the goal is on the pill",
        r.st._charge_now ~= nil, "?")

  C.HUMAN_SHOOTING_CHARGE_NOW = false
  r = shbot()
  r.inf.objects[2] = shell_from(r, 26, 20, 0.9)
  think(r, 101)
  check("HUMAN_SHOOTING_CHARGE_NOW=false: no charge", r.st._charge_now == nil, "?")
  C.HUMAN_SHOOTING_CHARGE_NOW = true

  -- A CAUTION ping on the pill cancels it, and it does not come back on the
  -- same pill until the bot has had some other goal.
  r = shbot()
  r.inf.objects[2] = shell_from(r, 26, 20, 0.9)
  think(r, 101)
  r.inf.events = { ping(1, 0, 20, 20) }
  ORD.on_events(r.st, r.w, r.inf, 110)
  r.inf.events = {}
  check("human-shooting: a caution on the pill ends the charge", r.st._charge_now == nil, "?")
  think(r, 111)
  check("human-shooting: after the caution, still shooting: no restart",
        r.st._charge_now == nil, "?")
  r.st.goal = { kind = "none" }
  think(r, 112)
  r.st.goal = { kind = "attack_pill", target_id = 5, mx = 20, my = 20 }
  think(r, 113)
  check("human-shooting: a gap with no goal does not lift the caution",
        r.st._charge_now == nil, "?")
  r.st.goal = { kind = "refuel" }
  think(r, 114)
  r.st.goal = { kind = "attack_pill", target_id = 5, mx = 20, my = 20 }
  think(r, 115)
  check("human-shooting: after some other goal the rule arms again",
        r.st._charge_now ~= nil, "?")

  -- NO DROP-AND-REPICK LOOP.  The straight rush finds no tile beside the
  -- pill (_hardline_abort): the goal is kept and falls back to the careful
  -- way, and when the goal does drop and the same pill comes back while
  -- the human keeps shooting, the charge does not restart (one "Charging
  -- pill" line only) until CHARGE_NOW_ABORT_WAIVE_TICKS have passed.
  check("keel value of CHARGE_NOW_ABORT_WAIVE_TICKS is set",
        C.PRESETS.keel.CHARGE_NOW_ABORT_WAIVE_TICKS ~= nil, "?")
  local function n_charging(b)
    local n = 0
    for _, l in ipairs((b.st.orders or {}).say or {}) do
      if l:match("Charging pill") then n = n + 1 end
    end
    return n
  end
  r = shbot()
  r.st.orders.say = {}
  r.inf.objects[2] = shell_from(r, 26, 20, 0.9)
  think(r, 101)
  check("abort loop: the charge starts once", r.st._charge_now ~= nil and n_charging(r) == 1,
        tostring(n_charging(r)))
  local cg = r.st.goal
  cg._charge_now = true
  cg.substate = "kill_hardline"
  cg._kill_rush, cg._kill_rush_decided = true, true
  cg._hardline_abort = "no navigable tile beside pill"
  cg._hardline_bad = { [1] = true }
  r.w.pill_at = r.w.pill_at or {}
  ATTACK.update_attack_substate(cg, r.st, r.w, r.inf)
  check("abort loop: a kill_hardline dead end keeps the goal, careful way",
        r.st.goal == cg and cg.kind == "attack_pill" and cg.substate ~= "kill_hardline"
        and cg._charge_now_careful == true and cg._hardline_abort == nil
        and r.st._charge_now ~= nil,
        tostring(r.st.goal and r.st.goal.kind) .. "/" .. tostring(cg.substate))
  -- The goal drops anyway (any other reason) and the same pill comes back,
  -- over and over, with the human still shooting.
  for t = 110, 400, 10 do
    r.st.goal = { kind = "none" }
    think(r, t)
    r.st.goal = { kind = "attack_pill", target_id = 5, mx = 20, my = 20 }
    r.inf.objects[2] = shell_from(r, 26, 20, 0.9)
    think(r, t + 1)
  end
  check("abort loop: no repeated \"Charging pill\" announcements",
        n_charging(r) == 1 and r.st._charge_now == nil, tostring(n_charging(r)))
  think(r, 101 + C.CHARGE_NOW_ABORT_WAIVE_TICKS + 1)
  check("abort loop: after CHARGE_NOW_ABORT_WAIVE_TICKS it arms again",
        r.st._charge_now ~= nil and n_charging(r) == 2, tostring(n_charging(r)))
  -- A real other goal lifts the waiver early.
  r = shbot()
  r.inf.objects[2] = shell_from(r, 26, 20, 0.9)
  r.st._charge_now_abort = { tid = 5, t = 100 }
  think(r, 101)
  check("abort loop: the waiver holds the same pill", r.st._charge_now == nil, "?")
  r.st.goal = { kind = "refuel" }
  think(r, 102)
  r.st.goal = { kind = "attack_pill", target_id = 5, mx = 20, my = 20 }
  think(r, 103)
  check("abort loop: some other real goal lifts the waiver", r.st._charge_now ~= nil, "?")

  -- THE REAL THINK ORDER: the careful way drops the goal and goal selection
  -- picks the same pill again on the very next think, before
  -- charge_now_check runs (no "none" think between).  The charge record
  -- survives (same kind, same pill) and the new goal table has no
  -- _charge_now, so the charge block runs again: inside the abort window it
  -- must go the careful way, never back into kill_hardline.
  r = shbot()
  r.st.orders.say = {}
  r.inf.objects[2] = shell_from(r, 26, 20, 0.9)
  think(r, 101)
  r.w.pill_at = r.w.pill_at or {}
  local g1 = r.st.goal
  g1.substate = "plan_position"
  ATTACK.update_attack_substate(g1, r.st, r.w, r.inf)
  check("repick order: first pick with no blocker rushes (kill_hardline)",
        g1._charge_now == true and g1.substate == "kill_hardline"
        and g1._charge_now_careful == nil, tostring(g1.substate))
  g1._hardline_abort = "no navigable tile beside pill"
  g1._hardline_bad = { [1] = true }
  ATTACK.update_attack_substate(g1, r.st, r.w, r.inf)
  check("repick order: the dead end goes careful and arms the abort memory",
        g1._charge_now_careful == true and g1.substate ~= "kill_hardline"
        and r.st._charge_now_abort ~= nil and r.st._charge_now_abort.tid == 5,
        tostring(g1.substate))
  local rush_again, all_careful = false, true
  for t = 110, 400, 10 do
    -- careful way drops the goal; selection repicks pill 5 at once
    local g2 = { kind = "attack_pill", target_id = 5, mx = 20, my = 20,
                 substate = "plan_position" }
    r.st.goal = g2
    r.inf.objects[2] = shell_from(r, 26, 20, 0.9)
    think(r, t)                              -- record survives: same pill
    if r.st._charge_now == nil then all_careful = false end
    ATTACK.update_attack_substate(g2, r.st, r.w, r.inf)
    if g2.substate == "kill_hardline" or g2._kill_rush then rush_again = true end
    if not (g2._charge_now == true and g2._charge_now_careful == true) then
      all_careful = false
    end
  end
  check("repick order: inside the window every repick goes careful, never kill_hardline",
        not rush_again and all_careful, tostring(rush_again) .. "/" .. tostring(all_careful))
  check("repick order: still one \"Charging pill\" line", n_charging(r) == 1,
        tostring(n_charging(r)))
  -- Past the window the abort memory lapses and a repick may try the rush again.
  local g3 = { kind = "attack_pill", target_id = 5, mx = 20, my = 20,
               substate = "plan_position" }
  r.st.goal = g3
  think(r, 101 + C.CHARGE_NOW_ABORT_WAIVE_TICKS + 1)
  ATTACK.update_attack_substate(g3, r.st, r.w, r.inf)
  check("repick order: after CHARGE_NOW_ABORT_WAIVE_TICKS the rush is allowed again",
        r.st._charge_now_abort == nil and g3.substate == "kill_hardline"
        and g3._charge_now_careful == nil, tostring(g3.substate))

  -- Ordered + a shooting human within ORDER_HUMAN_NEAR_SUICIDE_TILES: the
  -- suicide run wins, no charge now beside it.
  r = hbot(14, 15)
  r.inf.objects[2] = shell_from(r, 14, 15, 0.9)
  think(r, 101)
  check("human-shooting: the human-near suicide run takes precedence",
        r.st._suicide ~= nil and r.st._charge_now == nil, "?")
end

-- =========================================================================
-- GO-THERE DECOY HARD HOLD (Andrew, 2026-09-24).  A bot-command ping on open
-- ground next to an enemy pill: on arrival the bot parks there as a decoy
-- and nothing it would choose for itself takes it off.  With no pill in
-- range the order ends on arrival.  One bot, p1 at (10,10).  Pill 5 (enemy,
-- alive) at (20,20).  The decoy square is (22,24): 4.5 tiles from the pill,
-- clear of every tank's ping ring.  (100,100) is open ground with no pill.
-- =========================================================================
print("orders.lua -- go-there decoy hard hold")

local function dbot(mx, my)
  local b = BOT(1, 10, 10)
  b.inf.events = { ping(5, 0, mx or 22, my or 24) }
  ORD.on_events(b.st, b.w, b.inf, 100)
  b.inf.events = {}
  settle(b, 101, 115)
  return b
end
local function arrive(b, t, mx, my)
  b.inf.tankx, b.inf.tanky = (mx or 22) * 256 + 128, (my or 24) * 256 + 128
  b.st.orders.say = {}
  b.st.tick = t
  ORD.update(b.st, b.w, b.inf, t)
end
local function lock(b, t)
  b.st.tick = t
  return ORD.decoy_lock(b.st, b.w, b.inf, t)
end
local HOLD = C.ORDER_GOTO_HOLD_TICKS or 500

check("decoy knob is on live", C.ORDER_GOTO_DECOY == true, tostring(C.ORDER_GOTO_DECOY))
check("keel turns the decoy hold off",
      C.PRESETS.keel.ORDER_GOTO_DECOY == false,
      tostring(C.PRESETS.keel.ORDER_GOTO_DECOY))
check("pill range is edist <= 8, neutral counts, ours/carried/dead do not",
      (function()
         local w = { pills = {
           [1] = { mx = 8,  my = 0, owner = "neutral",  health = 5 },   -- 8.0: in
           [2] = { mx = 6,  my = 6, owner = "hostile",  health = 5 },   -- 8.49: out
           [3] = { mx = 1,  my = 1, owner = "friendly", health = 5 },
           [4] = { mx = 1,  my = 1, owner = "hostile",  health = 5, in_tank = true },
           [5] = { mx = 1,  my = 1, owner = "hostile",  health = 0 },
           [6] = { mx = 1,  my = 1, owner = "allied",   health = 5 },
         } }
         return ORD.decoy_pills(w, 0, 0) == 1
       end)(), tostring(ORD.decoy_pills({ pills = {} }, 0, 0)))

-- 1. ARRIVAL WITH A PILL IN RANGE -> DECOY.
local d = dbot()
check("decoy setup: the ping order is a go-there, marked as a ping",
      d.st.orders.held ~= nil and d.st.orders.held.kind == "goto_tile"
      and d.st.orders.held.ping == true,
      tostring(d.st.orders.held and d.st.orders.held.kind))
arrive(d, 200)
check("arrival next to an enemy pill: decoy hold",
      d.st.orders.held ~= nil and d.st.orders.held.decoy == true
      and d.st.orders.held.hold == true, "?")
check("the decoy says the number, once",
      #d.st.orders.say == 1 and d.st.orders.say[1] == "decoying 10s",
      table.concat(d.st.orders.say, " | "))
check("the decoy clock is the hold knob",
      d.st.orders.held.expiry == 200 + HOLD, tostring(d.st.orders.held.expiry))
check("the decoy is parked on its square", ORD.hold_parked(d.st, d.inf) == true, "?")
check("the panel says decoy",
      ORD.panel_line(d.st, d.inf):sub(-5) == "decoy", ORD.panel_line(d.st, d.inf))
check("a decoy is NOT busy", ORD.busy(d.st, d.inf) == false,
      tostring(select(2, ORD.busy(d.st, d.inf))))

-- 2. ARRIVAL WITH NO PILL IN RANGE -> THE ORDER ENDS, IN SILENCE.
d = dbot(100, 100)
d.st.goal = { kind = "goto_tile", mx = 100, my = 100 }
d.st.orders.out = {}
arrive(d, 200, 100, 100)
check("no pill in range: the order ends on arrival", d.st.orders.held == nil, "held")
check("and says nothing (no holding, no order lapsed)", #d.st.orders.say == 0,
      table.concat(d.st.orders.say, " | "))
check("and it is a cancel (obx), not a hand-back",
      (function()
         for _, l in ipairs(d.st.orders.out) do
           if l:match("^/info obx ") then return true end
           if l:match("^/info obr ") then return false end
         end
         return false
       end)(), table.concat(d.st.orders.out, " | "))
check("and the travel goal is dropped for normal play",
      d.st.goal.kind == "none", tostring(d.st.goal.kind))

-- 3. THE LOCK UNDOES EVERYTHING THE BOT WOULD CHOOSE FOR ITSELF.
d = dbot(); arrive(d, 200)
for _, kind in ipairs({ "take_cover", "refuel_at_base", "escape_water", "flee_pill",
                        "flee_to_base", "rescue_lgm", "mine_crater", "kill_me_wait",
                        "attack_pill", "capture_pill", "explore", "none" }) do
  d.st.goal = { kind = kind, mx = 3, my = 3, target_id = 5 }
  local on = lock(d, 210)
  check("the decoy lock replaces a " .. kind .. " goal with the hold goal",
        on and d.st.goal.kind == "goto_tile" and d.st.goal._decoy == true
        and d.st.goal.mx == 22 and d.st.goal.my == 24,
        tostring(d.st.goal.kind))
end
-- attack_tank and kill_lgm in gun range stay; out of range, on an ally, or
-- with the tank off the square they do not.
d.st.goal = { kind = "attack_tank", target_id = 7, mx = 25, my = 26 }
check("attack_tank on an enemy in gun range is allowed",
      lock(d, 211) and d.st.goal.kind == "attack_tank", tostring(d.st.goal.kind))
d.st.goal = { kind = "kill_lgm", target_id = 3, mx = 23, my = 24 }
check("kill_lgm in gun range is allowed",
      lock(d, 212) and d.st.goal.kind == "kill_lgm", tostring(d.st.goal.kind))
d.st.goal = { kind = "attack_tank", target_id = 7, mx = 40, my = 40 }
check("attack_tank out of gun range is not (no chase)",
      lock(d, 213) and d.st.goal.kind == "goto_tile", tostring(d.st.goal.kind))
d.st.goal = { kind = "kill_lgm", target_id = 3, mx = 22, my = 34 }
check("kill_lgm out of gun range is not",
      lock(d, 214) and d.st.goal.kind == "goto_tile", tostring(d.st.goal.kind))
d.st.goal = { kind = "attack_tank", target_id = 2, mx = 23, my = 24, km_ally_pn = 2 }
check("a kill-me attack_tank on an ALLY is not",
      lock(d, 215) and d.st.goal.kind == "goto_tile", tostring(d.st.goal.kind))
d.st.perc = { enemy_tanks = { { id = 7, mx = 50, my = 50 } } }
d.st.goal = { kind = "attack_tank", target_id = 7, mx = 23, my = 24 }
check("the enemy tank's LIVE tile from perception decides the range",
      lock(d, 216) and d.st.goal.kind == "goto_tile", tostring(d.st.goal.kind))
d.st.perc = nil
d.inf.tankx, d.inf.tanky = 30 * 256 + 128, 30 * 256 + 128
d.st.goal = { kind = "attack_tank", target_id = 7, mx = 31, my = 31 }
check("off the square: the hold goal drives it back, no fight",
      lock(d, 217) and d.st.goal.kind == "goto_tile" and d.st.goal.mx == 22, "?")
d.inf.tankx, d.inf.tanky = 22 * 256 + 128, 24 * 256 + 128
-- No throttle on the square.  KEY_FASTER is a host global; fake it here.
_G.KEY_FASTER = 0x10
local k, tp = ORD.decoy_keys(d.st, d.inf, 0x11, 0x10)
check("decoy_keys takes KEY_FASTER off keys and taps", k == 0x01 and tp == 0, tostring(k))
local soft = BOT(1, 10, 10)
check("decoy_keys leaves a bot with no decoy alone",
      ORD.decoy_keys(soft.st, soft.inf, 0x11, 0) == 0x11, "?")
_G.KEY_FASTER = nil

-- 4a. THE PILLS GO DOWN -> THE DECOY ENDS, IN SILENCE.
d = dbot(); arrive(d, 200)
d.st.goal = ORD.decoy_goal(d.st.orders.held)
d.w.pills[5].health = 0
d.st.orders.say = {}
ORD.update(d.st, d.w, d.inf, 300)
check("pill dead: the decoy ends", d.st.orders.held == nil, "held")
check("pill dead: in silence", #d.st.orders.say == 0, table.concat(d.st.orders.say, " | "))
check("pill dead: the hold goal is dropped for normal play",
      d.st.goal.kind == "none", tostring(d.st.goal.kind))
for _, case in ipairs({ { "ours",    function(p) p.owner = "friendly" end },
                        { "carried", function(p) p.in_tank = true end },
                        { "gone",    function(p, w) w.pills[5] = nil end } }) do
  d = dbot(); arrive(d, 200)
  case[2](d.w.pills[5], d.w)
  local on = lock(d, 201)
  check("pill " .. case[1] .. ": the lock ends the decoy",
        not on and d.st.orders.held == nil, "held")
end
-- A pill that comes into range after arrival counts too.
d = dbot(); arrive(d, 200)
d.w.pills[6] = { mx = 27, my = 24, owner = "hostile", health = 5 }
d.w.pills[5].health = 0
ORD.update(d.st, d.w, d.inf, 250)
check("a new pill in range keeps the decoy up after the first dies",
      d.st.orders.held ~= nil and d.st.orders.held.decoy == true, "ended")
check("and the lock still stands", lock(d, 251) == true, "off")
d.w.pills[6].health = 0
ORD.update(d.st, d.w, d.inf, 260)
check("when the new pill dies too, the decoy ends", d.st.orders.held == nil, "held")

-- 4b. TEN SECONDS -> ENDS, IN SILENCE.
d = dbot(); arrive(d, 200)
ORD.update(d.st, d.w, d.inf, 200 + HOLD - 1)
check("the decoy stands one tick before the clock", d.st.orders.held ~= nil, "ended")
d.st.orders.say = {}
ORD.update(d.st, d.w, d.inf, 200 + HOLD)
check("ten seconds: the decoy ends", d.st.orders.held == nil, "held")
check("ten seconds: in silence", #d.st.orders.say == 0, table.concat(d.st.orders.say, " | "))
check("and the lock is off", lock(d, 200 + HOLD + 1) == false, "on")

-- 4c. A CAUTION PING BESIDE THE TANK, FROM ANY HUMAN ALLY.
d = dbot(); arrive(d, 200)
d.inf.events = { ping(1, 0, 23, 24) }
ORD.on_events(d.st, d.w, d.inf, 300)
d.inf.events = {}
check("caution beside the tank from the sender: released",
      d.st.orders.held == nil and d.st.orders.say[#d.st.orders.say] == "Released",
      table.concat(d.st.orders.say, " | "))
check("and no retreat on the same ping", d.st.orders.held == nil, "retreat")
d = dbot(); arrive(d, 200)
d.inf.allies = 0x1F                       -- p3 is a HUMAN ally (not in player_bots)
d.inf.events = { ping(1, 3, 21, 23) }
ORD.on_events(d.st, d.w, d.inf, 300)
d.inf.events = {}
check("caution beside the tank from a DIFFERENT human ally: released",
      d.st.orders.held == nil, "held")
d = dbot(); arrive(d, 200)
d.inf.events = { ping(1, 0, 22, 24) }
ORD.on_events(d.st, d.w, d.inf, 300)
d.inf.events = {}
check("caution ON the tank: released, no retreat", d.st.orders.held == nil, "held")
d = dbot(); arrive(d, 200)
d.inf.events = { ping(1, 0, 25, 24) }
ORD.on_events(d.st, d.w, d.inf, 300)
d.inf.events = {}
check("caution 3 tiles away does not end the decoy",
      d.st.orders.held ~= nil and d.st.orders.held.decoy == true, "ended")
d.inf.player_bots = 0x17                   -- p0 is now a bot: its pings are news
d.inf.events = { ping(1, 0, 23, 24) }
ORD.on_events(d.st, d.w, d.inf, 310)
d.inf.events = {}
check("a BOT's caution beside the tank does not end it",
      d.st.orders.held ~= nil, "ended")

-- 4d. CANCEL.
for _, line in ipairs({ "cancel", "cancel all" }) do
  d = dbot(); arrive(d, 200)
  ORD.on_chat(d.st, d.w, d.inf, 0, line, 300, true, false)
  check("'" .. line .. "' ends the decoy", d.st.orders.held == nil
        and lock(d, 301) == false, "held")
end

-- 4e. DEATH.
d = dbot(); arrive(d, 200)
local dead_oid = d.st.orders.held.oid
d.st.orders.out = {}
ORD.on_death(d.st, d.inf)
check("death ends the decoy", d.st.orders.held == nil and ORD.decoy_held(d.st) == nil, "held")
check("a decoy death CANCELS the order (obx), no hand-back to another bot",
      d.st.orders.out[1] == "/info obx " .. dead_oid, tostring(d.st.orders.out[1]))
check("and nothing parks after the respawn",
      ORD.hold_parked(d.st, d.inf) == false and lock(d, 301) == false, "parked")

-- 4f. A NEW PING OR CHAT AUCTION ELSEWHERE DOES NOT END THE DECOY
-- (ORDER_HOLDER_KEEPS_JOB).  The decoy runs to its own end; a free bot
-- would take the new order.  This bot is alone, so nobody goes, and it says
-- "All bots busy".  An order that NAMES the bot still ends the decoy.
d = dbot(); arrive(d, 200)
local old_oid = d.st.orders.held.oid
d.st.orders.say = {}
d.inf.events = { ping(5, 0, 100, 100) }
ORD.on_events(d.st, d.w, d.inf, 300)
d.inf.events = {}
settle(d, 301, 315)
check("a new ping elsewhere does not end the decoy",
      d.st.orders.held ~= nil and d.st.orders.held.oid == old_oid
      and ORD.decoy_held(d.st) ~= nil,
      tostring(d.st.orders.held and d.st.orders.held.oid))
check("and the lone decoy says all bots are busy",
      said(d, "^All bots busy$"), table.concat(d.st.orders.say, " | "))
d = dbot(); arrive(d, 200)
ORD.on_chat(d.st, d.w, d.inf, 0, "attack 5", 300, true, false)
settle(d, 301, 315)
check("a new chat order (no name) does not end the decoy",
      d.st.orders.held ~= nil and d.st.orders.held.oid == old_oid
      and ORD.decoy_held(d.st) ~= nil,
      tostring(d.st.orders.held and d.st.orders.held.kind))
d = dbot(); arrive(d, 200)
ORD.on_chat(d.st, d.w, d.inf, 0, "socrates attack 5", 300, true, false)
settle(d, 301, 315)
check("an order that NAMES the decoy bot replaces the decoy",
      d.st.orders.held ~= nil and d.st.orders.held.kind == "attack_pill",
      tostring(d.st.orders.held and d.st.orders.held.kind))
-- Keel: the auction winner leaves its decoy for the new order, as before.
C.ORDER_HOLDER_KEEPS_JOB = false
d = dbot(); arrive(d, 200)
d.inf.events = { ping(5, 0, 100, 100) }
ORD.on_events(d.st, d.w, d.inf, 300)
d.inf.events = {}
settle(d, 301, 315)
check("HOLDER_KEEPS_JOB off: a new ping order replaces the decoy",
      d.st.orders.held ~= nil and d.st.orders.held.oid ~= old_oid
      and d.st.orders.held.decoy == nil and d.st.orders.held.mx == 100,
      tostring(d.st.orders.held and d.st.orders.held.oid))
d = dbot(); arrive(d, 200)
ORD.on_chat(d.st, d.w, d.inf, 0, "attack 5", 300, true, false)
settle(d, 301, 315)
check("HOLDER_KEEPS_JOB off: a new chat order replaces the decoy",
      d.st.orders.held ~= nil and d.st.orders.held.kind == "attack_pill",
      tostring(d.st.orders.held and d.st.orders.held.kind))
C.ORDER_HOLDER_KEEPS_JOB = true

-- 5. KNOB OFF (keel) AND CHAT ORDERS: today's soft hold, unchanged.
C.ORDER_GOTO_DECOY = false
d = dbot(); arrive(d, 200)
check("ORDER_GOTO_DECOY=false: the soft hold, 'holding 10s'",
      d.st.orders.held ~= nil and d.st.orders.held.decoy == nil
      and d.st.orders.say[1] == "holding 10s",
      table.concat(d.st.orders.say, " | "))
check("ORDER_GOTO_DECOY=false: the lock does nothing",
      (function() d.st.goal = { kind = "take_cover", mx = 3, my = 3 }
         return lock(d, 201) == false and d.st.goal.kind == "take_cover" end)(), "?")
check("ORDER_GOTO_DECOY=false: the panel says holding",
      ORD.panel_line(d.st, d.inf):sub(-7) == "holding", ORD.panel_line(d.st, d.inf))
d = dbot(100, 100); arrive(d, 200, 100, 100)
check("ORDER_GOTO_DECOY=false: no pill in range still holds",
      d.st.orders.held ~= nil and d.st.orders.held.hold == true
      and d.st.orders.say[1] == "holding 10s", table.concat(d.st.orders.say, " | "))
C.ORDER_GOTO_DECOY = true
do
  -- A "!goto x y" reaches the bots within ORDER_NEARBY_TILES of the square.
  local r = BOT(1, 18, 26)
  ORD.on_chat(r.st, r.w, r.inf, 0, "!goto 22 24", 100, true, false)
  settle(r, 101, 115)
  check("chat go-there setup: the bot holds it",
        r.st.orders.held ~= nil and r.st.orders.held.kind == "goto_tile",
        tostring(r.st.orders.held and r.st.orders.held.kind))
  arrive(r, 200)
  check("a chat go-there next to a pill keeps the soft hold",
        r.st.orders.held ~= nil and r.st.orders.held.decoy == nil
        and r.st.orders.say[1] == "holding 10s", table.concat(r.st.orders.say, " | "))
end

-- =========================================================================
-- PING REPAIR BONUS.  A bot-command ping on one of OUR pills weights that
-- pill's builder-pool repair row x BUILDER_POOL_PING_PILL_BONUS (2.0) for
-- BUILDER_POOL_PING_PILL_TICKS (500), in the pool of the bot that takes the
-- order only, until the pill is dead, full, not ours, or another of our
-- pills is pinged.
-- =========================================================================
print("orders.lua / builder_pool.lua -- ping repair bonus")
local BP = require("builder_pool")
local function rping(b, t, mx, my)
  b.inf.events = { ping(5, 0, mx or 60, my or 60) }
  b.st.tick = t
  ORD.on_events(b.st, b.w, b.inf, t)
  b.inf.events = {}
end
-- Ping, then let the lone bot's auction settle so it TAKES the order.
local function rtake(b, t, mx, my)
  rping(b, t, mx, my)
  settle(b, t + 1, t + 15)
end
do
  local r = BOT(1, 10, 10)
  rping(r, 100)
  check("hearing the ping alone gives no bonus (only the taker gets it)",
        r.st._repair_ping == nil, "set")
  settle(r, 101, 115)
  local rp = r.st._repair_ping
  check("the bot that takes the defend order on our pill #9 gets the bonus",
        rp ~= nil and rp.tid == 9 and rp.sender == 0
        and r.st.orders.held ~= nil and r.st.orders.held.kind == "defend_pill",
        tostring(rp and rp.tid))
  local took = rp and (rp.until_tick - 500) or 0
  local w9, src = BP.goal_weight(r.st, { type = "repair", id = 9 })
  check("pill #9's repair row is weighted 2.0 by the ping", w9 == 2.0 and src == "ping",
        tostring(w9) .. " " .. tostring(src))
  check("another pill's row is not", BP.goal_weight(r.st, { type = "repair", id = 5 }) == 1.0, "?")
  check("a farm row is never", BP.goal_weight(r.st, { type = "farm", id = 9 }) == 1.0, "?")
  local g0 = r.st.goal
  r.st.goal = { kind = "defend_pill", target_id = 9 }
  local wb = BP.goal_weight(r.st, { type = "repair", id = 9 })
  check("goal bonus and ping on one pill: the larger (2.0), not 2.4", wb == 2.0, tostring(wb))
  r.st.goal = g0
  ORD.update(r.st, r.w, r.inf, took + 499)
  check("the bonus stands just before 10 s", r.st._repair_ping ~= nil, "ended")
  ORD.update(r.st, r.w, r.inf, took + 500)
  check("the bonus ends at 10 s", r.st._repair_ping == nil, "?")
end
do
  local r = BOT(1, 10, 10)
  rtake(r, 100)
  r.w.pills[9].health = 15
  ORD.update(r.st, r.w, r.inf, 120)
  check("the bonus ends when the pill is fully repaired", r.st._repair_ping == nil, "?")
  r = BOT(1, 10, 10)
  rtake(r, 100)
  r.w.pills[9].health = 0
  ORD.update(r.st, r.w, r.inf, 120)
  check("the bonus ends when the pill is dead", r.st._repair_ping == nil, "?")
  r = BOT(1, 10, 10)
  rtake(r, 100)
  r.w.pills[9].owner = "hostile"
  ORD.update(r.st, r.w, r.inf, 120)
  check("the bonus ends when the pill is no longer ours", r.st._repair_ping == nil, "?")
  -- A ping on another of our pills ends it, even for a bot that does not
  -- go on to take the new order.
  r = BOT(1, 10, 10)
  r.w.pills[11] = { mx = 70, my = 70, owner = "friendly", health = 5 }
  rtake(r, 100)
  check("setup: the bonus is on pill #9",
        r.st._repair_ping ~= nil and r.st._repair_ping.tid == 9, "?")
  -- These cases are the holder rules with the handoff off: a holder bids
  -- "no" or its switch cost (ORDER_HANDOFF has its own section below).
  C.ORDER_HANDOFF = false
  rping(r, 200, 70, 70)
  check("a ping on another of our pills ends the old bonus at once",
        r.st._repair_ping == nil, tostring(r.st._repair_ping and r.st._repair_ping.tid))
  settle(r, 201, 215)
  -- ORDER_NO_FREE_TAKES_LOWEST: the lone bot is the only one, so no free bot
  -- exists and it switches to #11 and takes the bonus there.
  check("no free bot: the lone defender switches to the new pill and its bonus",
        r.st.orders.held ~= nil and r.st.orders.held.tid == 11
        and r.st._repair_ping ~= nil and r.st._repair_ping.tid == 11,
        tostring(r.st.orders.held and r.st.orders.held.tid))
  -- Knob off: ORDER_HOLDER_KEEPS_JOB alone.  This bot keeps its defend order
  -- on #9, so it does not take the new one and gets no bonus on #11 either.
  C.ORDER_NO_FREE_TAKES_LOWEST = false
  r = BOT(1, 10, 10)
  r.w.pills[11] = { mx = 70, my = 70, owner = "friendly", health = 5 }
  rtake(r, 100)
  rping(r, 200, 70, 70)
  settle(r, 201, 215)
  check("a bot on a defend order keeps it on a ping on another of our pills",
        r.st.orders.held ~= nil and r.st.orders.held.tid == 9
        and r.st._repair_ping == nil,
        tostring(r.st.orders.held and r.st.orders.held.tid))
  C.ORDER_NO_FREE_TAKES_LOWEST = true
  C.ORDER_HOLDER_KEEPS_JOB = false
  r = BOT(1, 10, 10)
  r.w.pills[11] = { mx = 70, my = 70, owner = "friendly", health = 5 }
  rtake(r, 100)
  rping(r, 200, 70, 70)
  settle(r, 201, 215)
  check("HOLDER_KEEPS_JOB off: the bot takes the new order and its bonus",
        r.st._repair_ping ~= nil and r.st._repair_ping.tid == 11,
        tostring(r.st._repair_ping and r.st._repair_ping.tid))
  C.ORDER_HOLDER_KEEPS_JOB = true
  C.ORDER_HANDOFF = true
  r = BOT(1, 10, 10)
  rtake(r, 100, 20, 20)
  check("an attack ping order on an ENEMY pill gives no bonus", r.st._repair_ping == nil, "?")
  check("keel has no ping bonus", C.PRESETS.keel.BUILDER_POOL_PING_PILL_BONUS == 1.0, "?")
  C.BUILDER_POOL_PING_PILL_BONUS = 1.0
  r = BOT(1, 10, 10)
  rtake(r, 100)
  check("bonus 1.0: the row is not weighted",
        BP.goal_weight(r.st, { type = "repair", id = 9 }) == 1.0, "?")
  C.BUILDER_POOL_PING_PILL_BONUS = 2.0
end

_G.EVENT_PING = nil
_G.PING_KIND_CAUTION = nil
_G.PING_KIND_BOT_COMMAND = nil
_G.PING_KIND_ATTACK = nil

-- =========================================================================
-- ONE PING, ONE BOT (ORDER_CLAIM_TIEBREAK, 2026-09-24).  Andrew pinged "go
-- here" once and two bots both said they were coming.  Two bots that both
-- take one solo order now settle it on the crossed claims: the cheaper keeps
-- it, the other hands it over in silence and never says the ack.
-- =========================================================================
print("orders.lua -- one ping, one bot")
_G.EVENT_PING = 13
_G.PING_KIND_BOT_COMMAND = 5
_G.PING_KIND_CAUTION = 1
local function gping(b, t, mx, my)
  b.inf.events = { ping(5, 0, mx, my) }
  ORD.on_events(b.st, b.w, b.inf, t)
  b.inf.events = {}
end
-- Every bot's queued traffic reaches every other bot.
local function pumpn(bots, tick)
  local q = {}
  for i, b in ipairs(bots) do
    q[i] = {}
    for j, v in ipairs((b.st.orders or {}).out or {}) do q[i][j] = v end
    if b.st.orders then b.st.orders.out = {} end
  end
  for i, b in ipairs(bots) do
    for k, c in ipairs(bots) do
      if k ~= i then
        for _, m in ipairs(q[i]) do ORD.rx(b.pn, m, tick, c.st) end
      end
    end
  end
end
local function upd(bots, t)
  for _, b in ipairs(bots) do b.st.tick = t; ORD.update(b.st, b.w, b.inf, t) end
end
local function acks(b)
  local n = 0
  for _, l in ipairs(b.st.orders.say or {}) do
    if l:sub(-#" goto") == " goto" then n = n + 1 end
  end
  return n
end
-- A double take, made on purpose: neither bot hears the other's bid (the
-- harness has no ally slots, so each settles alone on its first update).
local function double_take()
  local a, b = BOT(1, 30, 30), BOT(2, 38, 38)     -- B is nearer (35,35)
  gping(a, 100, 35, 35); gping(b, 100, 35, 35)
  a.st.orders.out, b.st.orders.out = {}, {}      -- the bids are lost
  upd({ a, b }, 101)
  return a, b
end
do
  local a, b = double_take()
  check("setup: both bots took the one ping order",
        a.st.orders.held ~= nil and b.st.orders.held ~= nil
        and a.st.orders.held.oid == b.st.orders.held.oid, "?")
  check("setup: neither has said anything yet", acks(a) == 0 and acks(b) == 0,
        tostring(acks(a)) .. " " .. tostring(acks(b)))
  pumpn({ a, b }, 101)                           -- the claims cross
  upd({ a, b }, 103)
  check("the cheaper claim (B) keeps the order", b.st.orders.held ~= nil, "dropped")
  check("the dearer one (A) hands it over", a.st.orders.held == nil, "held")
  check("A lets go with a release, not a cancel",
        (a.st.orders.out[1] or ""):match("^/info obr ") ~= nil,
        tostring(a.st.orders.out[1]))
  check("A's hard lock goes with it",
        a.st.command_goal == nil or a.st.command_goal.kind ~= "goto_tile",
        tostring(a.st.command_goal and a.st.command_goal.kind))
  pumpn({ a, b }, 103)
  upd({ a, b }, 104)
  check("A's release re-opens nothing on B", b.st.orders.held ~= nil
        and next(b.st.orders.auctions) == nil, "?")
  a.st.orders.pings, b.st.orders.pings = {}, {}
  upd({ a, b }, 111)
  check("after the claim window only B says it is coming",
        acks(b) == 1 and acks(a) == 0,
        tostring(acks(a)) .. " " .. tostring(acks(b)))
  check("and only B puts the ON MY WAY marker down",
        #b.st.orders.pings == 1 and #a.st.orders.pings == 0,
        tostring(#a.st.orders.pings) .. " " .. tostring(#b.st.orders.pings))
  upd({ a, b }, 130)
  check("the ack is said once", acks(b) == 1, tostring(acks(b)))
end
do
  -- A cost tie goes to the lower player number, the same on both sides.
  local a, b = double_take()
  a.st.orders.held.claim_cost, b.st.orders.held.claim_cost = 7, 7
  a.st.orders.out = { "/info obc " .. a.st.orders.held.oid .. " 7" }
  b.st.orders.out = { "/info obc " .. b.st.orders.held.oid .. " 7" }
  pumpn({ a, b }, 101)
  upd({ a, b }, 103)
  check("a tie keeps the lower player number (p1)",
        a.st.orders.held ~= nil and b.st.orders.held == nil, "?")
end
do
  -- A THIRD bot sees both claims and the loser's release.  It must not
  -- re-open the order: the winner still holds it.
  local a, b = double_take()
  local c = BOT(4, 90, 90)
  gping(c, 100, 35, 35)
  c.st.orders.out = {}
  upd({ c }, 101)
  pumpn({ a, b, c }, 101)
  upd({ a, b, c }, 103)
  check("setup: only B holds it", b.st.orders.held ~= nil and a.st.orders.held == nil
        and c.st.orders.held == nil, "?")
  pumpn({ a, b, c }, 103)
  upd({ a, b, c }, 104)
  check("the third bot does not re-bid the order B still holds",
        next(c.st.orders.auctions) == nil and c.st.orders.held == nil, "?")
  local g = c.st.orders.gclaims[b.st.orders.held.oid] or {}
  check("and counts only B as its holder", g[2] ~= nil and g[1] == nil,
        tostring(g[1]) .. " " .. tostring(g[2]))
end
do
  -- The third bot hears the LOSER's claim last, so its o.claims names A.
  -- A's release must leave it naming B, the bot that still holds the
  -- order, or the steal pass has nothing to steal from.
  local a, b = double_take()
  local c = BOT(4, 90, 90)
  gping(c, 100, 35, 35)
  c.st.orders.out = {}
  upd({ c }, 101)
  local oid = a.st.orders.held.oid
  pumpn({ b, a, c }, 101)                        -- c hears B, then A
  upd({ a, b, c }, 103)
  check("setup: the third bot's o.claims names the loser",
        c.st.orders.claims[oid] ~= nil and c.st.orders.claims[oid].pn == 1,
        tostring(c.st.orders.claims[oid] and c.st.orders.claims[oid].pn))
  pumpn({ a, b, c }, 103)
  upd({ a, b, c }, 104)
  local cl = c.st.orders.claims[oid]
  check("after the loser's release o.claims names the holder (B)",
        cl ~= nil and cl.pn == 2 and cl.cost == c.st.orders.gclaims[oid][2],
        tostring(cl and cl.pn))
  -- Keel: no tiebreak, so the release clears it as before.
  C.ORDER_CLAIM_TIEBREAK = false
  local cs = { claims = { [77] = { pn = 1, cost = 9, tick = 1 } },
               gclaims = { [77] = { [1] = 9, [2] = 5 } } }
  local s = { player_number = 4, tick = 200, goal = {}, stuck_for = 0 }
  ORD.update(s, W(), I({ allies = 0x17 }), 200)   -- builds s.orders
  s.orders.claims, s.orders.gclaims = cs.claims, cs.gclaims
  ORD.rx(1, "/info obr 77", 200, s)
  ORD.update(s, W(), I({ allies = 0x17 }), 201)
  check("keel: the release just clears o.claims", s.orders.claims[77] == nil,
        tostring(s.orders.claims[77] and s.orders.claims[77].pn))
  C.ORDER_CLAIM_TIEBREAK = true
end
do
  -- C.ORDER_COST_REFRESH_TICKS: the holder sends its cost again each second,
  -- so a steal compares two costs of the same moment.  The holder starts far
  -- away and drives close; the third bot stands at `thief`.
  local saved = C.ORDER_COST_REFRESH_TICKS
  local function run(every, holder, thief, sub)
    C.ORDER_COST_REFRESH_TICKS = every
    local b, c = BOT(2, 60, 60), BOT(4, 90, 90)
    gping(b, 100, 35, 35); gping(c, 100, 35, 35)
    b.st.orders.out, c.st.orders.out = {}, {}
    upd({ b }, 101)
    pumpn({ b, c }, 101)
    upd({ b, c }, 103)
    local h = b.st.orders.held
    local first = h.claim_cost
    b.inf = BOT(2, holder, holder).inf
    c.inf = BOT(4, thief, thief).inf
    if sub then sub(b.st, h) end
    local moved = false
    for t = 104, 103 + 3 * C.ORDER_STEAL_HOLD_TICKS do
      upd({ b, c }, t); pumpn({ b, c }, t)
      moved = moved or c.st.orders.held ~= nil
    end
    C.ORDER_COST_REFRESH_TICKS = saved
    local hb = b.st.orders.held and b.st.orders.held.oid == h.oid
    local hc = c.st.orders.held and c.st.orders.held.oid == h.oid
    return (hb and "b" or "") .. (hc and "c" or ""), first, h.claim_cost, moved
  end
  -- Holder 7 squares from the target, thief 21: cheaper than the start cost.
  -- The first holder then takes it back: the order goes to and fro.
  local _, _, _, moved = run(0, 40, 50)
  check("old rule: a farther bot takes the order", moved)
  local w2, first, cost, m2 = run(50, 40, 50)
  check("the holder's cost goes down on the way", cost < first, tostring(cost) .. " " .. tostring(first))
  check("fresh cost: the closer holder keeps the order", w2 == "b" and not m2, w2)
  w2 = run(50, 60, 38)
  check("fresh cost: a closer bot still takes the order", w2 == "c", w2)
  check("off in presets", C.PRESETS.keel.ORDER_COST_REFRESH_TICKS == 0
        and C.PRESETS.mast.ORDER_COST_REFRESH_TICKS == 0)
  -- A holder that shoots the ordered pill says 0.
  local real = ORD.shooting_pill
  w2, first, cost = run(50, 60, 38, function(st)
    ORD.shooting_pill = function(s) return s == st end
  end)
  ORD.shooting_pill = real
  check("a holder that shoots its pill keeps the order", w2 == "b" and cost == 0, w2 .. " " .. tostring(cost))
end
do
  -- AN EARLY BID.  A hears the ping first and bids; the bid reaches B before
  -- B has heard the ping.  B keeps it for its own auction.
  local a, b = BOT(1, 30, 30), BOT(2, 38, 38)
  gping(a, 100, 35, 35)
  local oid = next(a.st.orders.auctions)
  pumpn({ a, b }, 100)
  upd({ b }, 100)                                -- no auction on B yet
  gping(b, 102, 35, 35)
  local au = oid and b.st.orders.auctions[oid]
  check("an early bid is kept and joins the auction",
        au ~= nil and au.answered[1] == true and au.bids[1] ~= nil, "?")
  C.ORDER_CLAIM_TIEBREAK = false
  local a2, b2 = BOT(1, 30, 30), BOT(2, 38, 38)
  gping(a2, 100, 35, 35)
  pumpn({ a2, b2 }, 100)
  upd({ b2 }, 100)
  gping(b2, 102, 35, 35)
  local au2 = oid and b2.st.orders.auctions[oid]
  check("keel: an early bid is lost", au2 ~= nil and au2.answered[1] == nil, "?")
  C.ORDER_CLAIM_TIEBREAK = true
end
do
  C.ORDER_CLAIM_TIEBREAK = false
  local a, b = double_take()
  check("keel: the ack is said on the take",
        acks(a) == 1 and acks(b) == 1, tostring(acks(a)) .. " " .. tostring(acks(b)))
  pumpn({ a, b }, 101)
  upd({ a, b }, 103)
  check("keel: both bots drop the order on the crossed claims",
        a.st.orders.held == nil and b.st.orders.held == nil, "?")
  C.ORDER_CLAIM_TIEBREAK = true
  check("keel has no tiebreak", C.PRESETS.keel.ORDER_CLAIM_TIEBREAK == false, "?")
end
do
  -- Both bots take one attack_pill ping order on pill 5 and both start the
  -- suicide run on it.  The claims cross: the loser lets the order go, and
  -- its suicide run on that pill ends with it.  The winner keeps both.
  _G.PING_KIND_ATTACK = 3
  local a, b = BOT(1, 10, 10), BOT(2, 12, 12)
  for _, x in ipairs({ a, b }) do
    x.inf.events = { ping(5, 0, 20, 20) }
    ORD.on_events(x.st, x.w, x.inf, 100)
    x.inf.events = {}
    x.st.orders.out = {}                         -- the bids are lost
  end
  upd({ a, b }, 101)
  attack_ping(a, 105); attack_ping(b, 105)
  check("setup: both bots hold the order and run at pill 5",
        a.st.orders.held ~= nil and b.st.orders.held ~= nil
        and a.st._suicide ~= nil and b.st._suicide ~= nil
        and a.st._suicide.tid == 5 and b.st._suicide.tid == 5, "?")
  pumpn({ a, b }, 106)                           -- the claims cross
  upd({ a, b }, 107)
  local keep, lose = a, b
  if a.st.orders.held == nil then keep, lose = b, a end
  check("setup: exactly one bot keeps the order",
        keep.st.orders.held ~= nil and lose.st.orders.held == nil, "?")
  check("the tiebreak loser's suicide run ends", lose.st._suicide == nil,
        tostring(lose.st._suicide and lose.st._suicide.tid))
  check("the winner's suicide run stands", keep.st._suicide ~= nil, "?")
  _G.PING_KIND_ATTACK = nil
end

-- =========================================================================
-- ONE SLOT, ONE BOT (ORDER_CLAIM_TIEBREAK, PR #389 review item 9).  A repeat
-- ping adds one slot (want 2).  When its auction times out, two bots can
-- both take that slot: three holders on a 2-bot order.  The dearest holder
-- lets go in silence, and every bot agrees on which one it is.
-- =========================================================================
-- These rigs repeat-ping a GROUND square to add a slot, which only the
-- keel ORDER_LAND_REPEAT_ADDS does (a pill ping adds a slot the same way).
C.ORDER_LAND_REPEAT_ADDS = true
print("orders.lua -- a repeat-ping slot taken twice")
local function slot_rig()
  -- A (p1) is nearest and takes the first ping.  B (p2) is nearer than C (p4).
  local a, b, c = BOT(1, 31, 31), BOT(2, 40, 40), BOT(4, 46, 46)
  local all = { a, b, c }
  for _, x in ipairs(all) do gping(x, 100, 35, 35) end
  pumpn(all, 100); upd(all, 101)
  pumpn(all, 101); upd(all, 102)
  pumpn(all, 102); upd(all, 103)
  -- The repeat ping.  Its bids are lost, so B and C each settle alone.
  for _, x in ipairs(all) do gping(x, 200, 35, 35) end
  for _, x in ipairs(all) do
    x.st.orders.out, x.st.orders.pings, x.st.orders.say = {}, {}, {}
  end
  upd(all, 201)
  return a, b, c, all
end
local function holds(x, oid)
  return x.st.orders.held ~= nil and x.st.orders.held.oid == oid
end
do
  local a, b, c, all = slot_rig()
  local oid = a.st.orders.held and a.st.orders.held.oid
  check("setup: the repeat ping made a 2-slot order",
        oid ~= nil and a.st.orders.anchors[oid].want == 2, "?")
  check("setup: A, B and C all hold it (3 holders, 2 slots)",
        holds(a, oid) and holds(b, oid) and holds(c, oid), "?")
  check("the new takers put no marker down before the claim window",
        #b.st.orders.pings == 0 and #c.st.orders.pings == 0,
        tostring(#b.st.orders.pings) .. " " .. tostring(#c.st.orders.pings))
  pumpn(all, 201)
  upd(all, 203)
  check("the dearest holder (C) lets go", not holds(c, oid), "held")
  check("A and B keep the order", holds(a, oid) and holds(b, oid), "?")
  check("C lets go with a release, not a cancel",
        (c.st.orders.out[1] or ""):match("^/info obr " .. oid .. "$") ~= nil,
        tostring(c.st.orders.out[1]))
  check("C's marker is not due any more", c.st.orders.ack_due == nil, "due")
  pumpn(all, 203)
  upd(all, 204)
  local ga, gb = a.st.orders.gclaims[oid] or {}, b.st.orders.gclaims[oid] or {}
  check("A and B both count exactly A and B as holders",
        ga[1] and ga[2] and not ga[4] and gb[1] and gb[2] and not gb[4], "?")
  check("C's release re-opens nothing", next(a.st.orders.auctions) == nil
        and next(b.st.orders.auctions) == nil and next(c.st.orders.auctions) == nil, "?")
  upd(all, 212)
  check("after the window B puts its marker down, C none",
        #b.st.orders.pings == 1 and #c.st.orders.pings == 0,
        tostring(#b.st.orders.pings) .. " " .. tostring(#c.st.orders.pings))
  check("C says nothing", #c.st.orders.say == 0, tostring(c.st.orders.say[1]))
  upd(all, 400)
  check("C does not take the order back", not holds(c, oid), "held")
end
do
  -- The claims reach the bots in the other order: the same answer.
  local a, b, c = slot_rig()
  local oid = a.st.orders.held.oid
  pumpn({ c, b, a }, 201)
  upd({ c, b, a }, 203)
  check("reversed claim order: still C lets go, A and B keep",
        holds(a, oid) and holds(b, oid) and not holds(c, oid), "?")
end
do
  -- A holder trimmed off an attack_pill order ends its suicide run on that
  -- pill, as the solo tiebreak's loser does.  The kept holder's run stands.
  local a, b, c, all = slot_rig()
  local oid = a.st.orders.held.oid
  for _, x in ipairs(all) do
    x.st.orders.held.kind, x.st.orders.held.tid = "attack_pill", 5
    x.st._suicide = { tid = 5, since = 200 }
  end
  pumpn(all, 201)
  upd(all, 203)
  check("the trimmed holder's suicide run ends",
        not holds(c, oid) and c.st._suicide == nil,
        tostring(c.st._suicide and c.st._suicide.tid))
  check("the kept holders' suicide runs stand",
        a.st._suicide ~= nil and b.st._suicide ~= nil, "?")
end
do
  -- A cost tie between the two new takers goes to the lower player number.
  local a, b, c, all = slot_rig()
  local oid = a.st.orders.held.oid
  for _, x in ipairs({ b, c }) do
    x.st.orders.held.claim_cost = 999
    x.st.orders.gclaims[oid][x.pn] = 999
    x.st.orders.out = { "/info obc " .. oid .. " 999" }
  end
  pumpn(all, 201)
  upd(all, 203)
  check("a tie on the slot keeps the lower player number (B, p2)",
        holds(a, oid) and holds(b, oid) and not holds(c, oid), "?")
end
do
  local o = { anchors = { [5] = { want = 1, names = true } },
              gclaims = { [5] = { [1] = 3, [2] = 4 } } }
  check("a selection order is not trimmed", ORD.slot_keepers(o, 5) == nil, "trimmed")
  o.anchors[5].names = nil
  local keep, n = ORD.slot_keepers(o, 5)
  check("a ping order keeps the cheapest `want`",
        keep ~= nil and #keep == 1 and keep[1] == 1 and n == 2, "?")
  C.ORDER_CLAIM_TIEBREAK = false
  check("keel: nothing is ranked", ORD.slot_keepers(o, 5) == nil, "ranked")
  C.ORDER_CLAIM_TIEBREAK = true
end
do
  -- Keel: the old behaviour exactly.  The markers go on the take, and the
  -- two new takers both keep the added slot.
  C.ORDER_CLAIM_TIEBREAK = false
  local a, b, c, all = slot_rig()
  local oid = b.st.orders.held and b.st.orders.held.oid
  check("keel: the new takers mark at once",
        #b.st.orders.pings == 1 and #c.st.orders.pings == 1,
        tostring(#b.st.orders.pings) .. " " .. tostring(#c.st.orders.pings))
  pumpn(all, 201)
  upd(all, 203)
  check("keel: B and C both keep the added slot",
        oid ~= nil and holds(b, oid) and holds(c, oid), "?")
  C.ORDER_CLAIM_TIEBREAK = true
end

-- =========================================================================
-- TWO DECOYS ON ONE SQUARE (ORDER_GOTO_DECOY, PR #389 review item 10).  A
-- repeat ping puts a second bot on a decoy square.  When one decoy's hold
-- ends (death, caution, clock) it lets go of its own share only; the
-- partner keeps decoying until its own end.  The last one out cancels.
-- =========================================================================
print("orders.lua -- two decoys on one square")
local DHOLD = C.ORDER_GOTO_HOLD_TICKS or 500
local function decoy_pair()
  -- B stops BESIDE the square (A is on it), so this rig runs on the old
  -- one-square arrival (ORDER_GOTO_ARRIVE_TILES 1, keel).
  C.ORDER_GOTO_ARRIVE_TILES = 1
  local a, b = BOT(1, 22, 30), BOT(2, 22, 34)
  local all = { a, b }
  for _, x in ipairs(all) do gping(x, 100, 22, 24) end
  pumpn(all, 100); upd(all, 101)
  pumpn(all, 101); upd(all, 102)
  for _, x in ipairs(all) do gping(x, 150, 22, 24) end
  pumpn(all, 150); upd(all, 151)
  pumpn(all, 151); upd(all, 152)
  pumpn(all, 152); upd(all, 153)
  -- A reaches the square at 210, B beside it at 220.
  a.inf.tankx, a.inf.tanky = 22 * 256 + 128, 24 * 256 + 128
  upd({ a }, 210)
  b.inf.tankx, b.inf.tanky = 23 * 256 + 128, 24 * 256 + 128
  upd({ b }, 220)
  pumpn(all, 220)
  for _, x in ipairs(all) do x.st.orders.out, x.st.orders.say = {}, {} end
  C.ORDER_GOTO_ARRIVE_TILES = 0
  return a, b, all
end
do
  local a, b, all = decoy_pair()
  local oid = a.st.orders.held and a.st.orders.held.oid
  check("setup: both bots decoy on the one order",
        oid ~= nil and ORD.decoy_held(a.st) ~= nil and ORD.decoy_held(b.st) ~= nil
        and b.st.orders.held.oid == oid, "?")
  ORD.on_death(a.st, a.inf)
  check("a decoy death with a partner: a release, not a cancel",
        a.st.orders.out[1] == "/info obr " .. tostring(oid), tostring(a.st.orders.out[1]))
  pumpn(all, 300)
  upd({ b }, 301)
  check("the partner keeps decoying", ORD.decoy_held(b.st) ~= nil
        and b.st.orders.held.oid == oid, "dropped")
  check("the partner stops counting the dead decoy",
        (b.st.orders.gclaims[oid] or {})[1] == nil, "counted")
  -- A respawns next to the square: it must not steal the order back.
  a.inf.tankx, a.inf.tanky = 22 * 256 + 128, 25 * 256 + 128
  upd({ a }, 450)
  check("the dead decoy does not steal the order back", a.st.orders.held == nil,
        tostring(a.st.orders.held and a.st.orders.held.oid))
  b.st.orders.out = {}
  upd({ b }, 220 + DHOLD)
  check("the partner's own clock ends it, as the last holder: a cancel",
        b.st.orders.held == nil and b.st.orders.out[1] == "/info obx " .. tostring(oid),
        tostring(b.st.orders.out[1]))
end
do
  -- A caution beside A's tank only (B is two squares off it).
  local a, b, all = decoy_pair()
  local oid = a.st.orders.held.oid
  for _, x in ipairs(all) do
    x.inf.events = { ping(1, 0, 21, 24) }
    ORD.on_events(x.st, x.w, x.inf, 300)
    x.inf.events = {}
  end
  check("a caution on one decoy releases it", a.st.orders.held == nil
        and a.st.orders.say[1] == "Released", tostring(a.st.orders.say[1]))
  check("with a release, not a cancel",
        a.st.orders.out[1] == "/info obr " .. oid, tostring(a.st.orders.out[1]))
  pumpn(all, 300)
  upd(all, 301)
  check("the partner keeps decoying after the caution",
        ORD.decoy_held(b.st) ~= nil, "dropped")
end
do
  -- The clock: A arrived first, so its hold ends first.
  local a, b, all = decoy_pair()
  local oid = a.st.orders.held.oid
  upd(all, 210 + DHOLD)
  check("A's clock ends A's hold", a.st.orders.held == nil, "held")
  check("with a release, not a cancel (clock)",
        a.st.orders.out[1] == "/info obr " .. oid, tostring(a.st.orders.out[1]))
  pumpn(all, 210 + DHOLD)
  upd(all, 211 + DHOLD)
  check("B holds on to the end of its own clock", ORD.decoy_held(b.st) ~= nil, "dropped")
  check("A does not take the order back", a.st.orders.held == nil, "held")
end
do
  -- A person's cancel still reaches both.
  local a, b, all = decoy_pair()
  for _, x in ipairs(all) do
    ORD.on_chat(x.st, x.w, x.inf, 0, "cancel all", 300, true, false)
  end
  check("'cancel all' still ends both decoys",
        a.st.orders.held == nil and b.st.orders.held == nil, "?")
end
do
  -- Without ORDER_NO_HAND_BACK an obr would hand the square on, so the
  -- decoy's end stays the old cancel.
  C.ORDER_NO_HAND_BACK = false
  local a, b, all = decoy_pair()
  local oid = a.st.orders.held.oid
  ORD.on_death(a.st, a.inf)
  check("no NO_HAND_BACK: a decoy death still cancels (obx)",
        a.st.orders.out[1] == "/info obx " .. oid, tostring(a.st.orders.out[1]))
  pumpn(all, 300)
  upd({ b }, 301)
  check("no NO_HAND_BACK: and the partner drops too (the old behaviour)",
        b.st.orders.held == nil, "held")
  C.ORDER_NO_HAND_BACK = true
end
C.ORDER_LAND_REPEAT_ADDS = false

-- =========================================================================
-- A NEW ORDER RETIRES EVERY OLDER ONE (ORDER_NEW_CLEARS_ALL, 2026-09-24).
-- "I'm seeing bots go back to where I said 'go here' a while ago."
-- =========================================================================
print("orders.lua -- a new order retires the older ones")
local function settle2(a, b, t)
  pumpn({ a, b }, t); upd({ a, b }, t + 1)
  pumpn({ a, b }, t + 1); upd({ a, b }, t + 2)
  pumpn({ a, b }, t + 2); upd({ a, b }, t + 3)
end
do
  -- A takes "go here" X, then a second ping Y, which A takes too.  A lets
  -- X go (obr).  B must not pick X up.  A switching orders is the keel
  -- ORDER_HOLDER_KEEPS_JOB; with it on A keeps X (see the tests below).
  C.ORDER_HOLDER_KEEPS_JOB = false
  local a, b = BOT(1, 32, 32), BOT(2, 90, 90)
  gping(a, 100, 35, 35); gping(b, 100, 35, 35)
  settle2(a, b, 100)
  local x = a.st.orders.held and a.st.orders.held.oid
  check("setup: A holds the first go-there", x ~= nil and b.st.orders.held == nil, "?")
  gping(a, 200, 38, 38); gping(b, 200, 38, 38)
  settle2(a, b, 200)
  check("setup: A took the new order", a.st.orders.held ~= nil
        and a.st.orders.held.oid ~= x, "?")
  settle2(a, b, 210)
  check("B does not go back to the old square", b.st.orders.held == nil,
        tostring(b.st.orders.held and b.st.orders.held.oid))
  check("and B has forgotten the old order", b.st.orders.known[x] == nil, "known")
  C.ORDER_NEW_CLEARS_ALL = false
  C.ORDER_NO_HAND_BACK = false
  local a2, b2 = BOT(1, 32, 32), BOT(2, 90, 90)
  gping(a2, 100, 35, 35); gping(b2, 100, 35, 35)
  settle2(a2, b2, 100)
  gping(a2, 200, 38, 38); gping(b2, 200, 38, 38)
  settle2(a2, b2, 200)
  settle2(a2, b2, 210)
  check("keel: B picks the released old order up",
        b2.st.orders.held ~= nil and b2.st.orders.held.oid == x,
        tostring(b2.st.orders.held and b2.st.orders.held.oid))
  C.ORDER_NEW_CLEARS_ALL = true
  C.ORDER_NO_HAND_BACK = true
  C.ORDER_HOLDER_KEEPS_JOB = true
end
do
  -- An order for somebody else leaves what this bot holds alone.
  local a, b = BOT(1, 32, 32), BOT(2, 90, 90)
  gping(a, 100, 35, 35); gping(b, 100, 35, 35)
  settle2(a, b, 100)
  local x = a.st.orders.held and a.st.orders.held.oid
  gping(a, 200, 86, 86); gping(b, 200, 86, 86)
  settle2(a, b, 200)
  check("setup: B took the new order", b.st.orders.held ~= nil, "?")
  check("A keeps the order it holds", a.st.orders.held ~= nil
        and a.st.orders.held.oid == x, tostring(a.st.orders.held and a.st.orders.held.oid))
  check("and still knows it", a.st.orders.known[x] ~= nil, "forgot")
end
do
  -- Scenario hints stay: a script re-sends them on its own clock.
  local a = BOT(1, 32, 32)
  gping(a, 100, 35, 35)
  local o = a.st.orders
  o.known[424242] = { spec = { oid = 424242, sender = ORD.HINT_SENDER }, tick = 100 }
  o.known[515151] = { spec = { oid = 515151, sender = 0 }, tick = 100 }
  ORD.clear_older_orders(a.st, a.inf, 999, 101)
  check("a hint order is kept", o.known[424242] ~= nil, "forgot")
  check("an older person's order is forgotten", o.known[515151] == nil, "kept")
  C.ORDER_NEW_CLEARS_ALL = false
  o.known[515151] = { spec = { oid = 515151, sender = 0 }, tick = 100 }
  ORD.clear_older_orders(a.st, a.inf, 999, 101)
  check("keel: nothing is forgotten", o.known[515151] ~= nil, "forgot")
  C.ORDER_NEW_CLEARS_ALL = true
  check("keel does not clear", C.PRESETS.keel.ORDER_NEW_CLEARS_ALL == false, "?")
end
do
  -- Two pings inside one auction window: X near A, then Y near B before
  -- either auction has settled.  Y must not forget X while X's auction is
  -- still open, so X is still taken.
  local a, b = BOT(1, 32, 32), BOT(2, 90, 90)
  gping(a, 100, 35, 35); gping(b, 100, 35, 35)
  local x = next(a.st.orders.auctions)
  gping(a, 103, 86, 86); gping(b, 103, 86, 86)
  check("an order with an open auction is not forgotten",
        x ~= nil and a.st.orders.known[x] ~= nil and a.st.orders.auctions[x] ~= nil,
        "forgot")
  settle2(a, b, 103)
  local ha = a.st.orders.held and a.st.orders.held.oid
  local hb = b.st.orders.held and b.st.orders.held.oid
  check("the first of two quick orders is still taken",
        x ~= nil and (ha == x or hb == x), tostring(ha) .. " " .. tostring(hb))
  check("and so is the second", ha ~= nil and hb ~= nil and ha ~= hb,
        tostring(ha) .. " " .. tostring(hb))
end

-- =========================================================================
-- A BOT KEEPS THE JOB A PERSON GAVE IT (ORDER_HOLDER_KEEPS_JOB, PR #393).
-- Ping one square, then another -- a tick later or a minute later -- and
-- the bot on the first stays there; a FREE bot takes the second.  With
-- nobody free, nobody goes and one bot says "All bots busy"; the order
-- waits for a bot to come free.  An order that names a bot still switches
-- it.  A repeat ping on plain ground refreshes the order and adds no bot
-- (ORDER_LAND_REPEAT_ADDS false); on a pill, base or tank it adds one.
-- =========================================================================
print("orders.lua -- a bot keeps the job a person gave it")
-- This section and the next ("no free bot") are the holder rules as they
-- stand with the HANDOFF off: a holder bids "no" (or its switch cost).  The
-- handoff (ORDER_HANDOFF) has its own section further down.
local LIVE_HANDOFF = C.ORDER_HANDOFF
C.ORDER_HANDOFF = false
check("holder knob is on live", C.ORDER_HOLDER_KEEPS_JOB == true,
      tostring(C.ORDER_HOLDER_KEEPS_JOB))
check("keel: the auction winner switches",
      C.PRESETS.keel.ORDER_HOLDER_KEEPS_JOB == false, "?")
check("land-repeat knob is off live", C.ORDER_LAND_REPEAT_ADDS == false,
      tostring(C.ORDER_LAND_REPEAT_ADDS))
check("keel: a repeat ping on ground adds a bot",
      C.PRESETS.keel.ORDER_LAND_REPEAT_ADDS == true, "?")
local function holders_of(all)
  local by = {}
  for _, b in ipairs(all) do
    local h = b.st.orders.held
    if h then
      by[h.oid] = by[h.oid] or {}
      by[h.oid][#by[h.oid] + 1] = b.pn
    end
  end
  local n, list = 0, {}
  for oid, pns in pairs(by) do
    n = n + 1
    list[#list + 1] = string.format("%d:%s", oid, table.concat(pns, ","))
  end
  return by, n, table.concat(list, " ")
end
local function said_n(all, pat)
  local n = 0
  for _, b in ipairs(all) do
    for _, l in ipairs(b.st.orders.say or {}) do
      if l:match(pat) then n = n + 1 end
    end
  end
  return n
end
-- Two pings `gap` ticks apart.  W (p1) is the nearest bot to both squares.
-- Answers the bots and the first order's id.
local function two_pings(gap, nbots)
  local w, x, y = BOT(1, 31, 31), BOT(2, 60, 60), BOT(4, 70, 70)
  local all = { w, x }
  if nbots == 3 then all[3] = y end
  for _, b in ipairs(all) do gping(b, 100, 35, 35) end
  local first = next(w.st.orders.auctions)
  pumpn(all, 100)
  local t = 100
  while t < 100 + gap - 1 do
    t = t + 1
    upd(all, t); pumpn(all, t)
  end
  for _, b in ipairs(all) do gping(b, 100 + gap, 38, 38) end
  pumpn(all, 100 + gap)
  for t2 = 101 + gap, 130 + gap do upd(all, t2); pumpn(all, t2) end
  return all, first
end
for _, case in ipairs({ { 1, 2 }, { 5, 2 }, { 1, 3 }, { 5, 3 },
                        { 40, 2 }, { 250, 2 }, { 250, 3 } }) do
  local gap, nb = case[1], case[2]
  local all, first = two_pings(gap, nb)
  local by, n, desc = holders_of(all)
  local one_each = n == 2
  for _, pns in pairs(by) do if #pns ~= 1 then one_each = false end end
  check(string.format("pings %d tick(s) apart, %d bots: two orders, one bot each",
        gap, nb), one_each, desc)
  local w = all[1]
  if gap >= 5 then
    -- W took the first order before the second came: it stays on it.
    check(string.format("pings %d ticks apart, %d bots: W stays on the first order",
          gap, nb), w.st.orders.held ~= nil and w.st.orders.held.oid == first, desc)
  else
    check(string.format("pings %d tick apart, %d bots: W holds one of them", gap, nb),
          w.st.orders.held ~= nil, "none")
  end
  check(string.format("pings %d tick(s) apart, %d bots: nobody says it is leaving",
        gap, nb), said_n(all, "^Leaving") == 0, "left")
end
do
  -- A bot on a person's job answers the next auction "no".
  local w, x = BOT(1, 31, 31), BOT(2, 60, 60)
  local all = { w, x }
  for _, b in ipairs(all) do gping(b, 100, 35, 35) end
  pumpn(all, 100); upd(all, 101); pumpn(all, 101); upd(all, 102)
  check("setup: W holds the first order", w.st.orders.held ~= nil, "none")
  w.st.orders.out = {}
  gping(w, 200, 38, 38)
  local second = next(w.st.orders.auctions)
  local no = false
  for _, m in ipairs(w.st.orders.out) do
    local v = second and m:match("^/info obd " .. second .. " (%-%d+)$")
    if v and tonumber(v) <= ORD.BID_HOLD then no = true end
  end
  check("W, on a person's job, bids no with its switch cost on a new order", no,
        table.concat(w.st.orders.out, " | "))
  -- Knob off: the plain busy "no".
  C.ORDER_NO_FREE_TAKES_LOWEST = false
  w.st.orders.out = {}
  gping(w, 300, 40, 40)
  local third = nil
  for oid in pairs(w.st.orders.auctions) do
    if oid ~= second then third = oid end
  end
  no = false
  for _, m in ipairs(w.st.orders.out) do
    if third and m == "/info obd " .. third .. " -2" then no = true end
  end
  check("NO_FREE_TAKES_LOWEST off: W bids a plain -2", no,
        table.concat(w.st.orders.out, " | "))
  C.ORDER_NO_FREE_TAKES_LOWEST = true
end
do
  -- Two pings in one auction window: W bid on both before it held either,
  -- and wins both.  It takes one and offers the other (obo, then its "no").
  local w, x = BOT(1, 31, 31), BOT(2, 60, 60)
  local all = { w, x }
  for _, b in ipairs(all) do gping(b, 100, 35, 35) end
  pumpn(all, 100)
  for _, b in ipairs(all) do gping(b, 101, 38, 38) end
  pumpn(all, 101)
  upd(all, 102)
  local took, offer, no = 0, nil, nil
  for _, m in ipairs(w.st.orders.out) do
    if m:match("^/info obc ") then took = took + 1 end
    offer = offer or m:match("^/info obo (%d+)$")
    no = no or m:match("^/info obd (%d+) %-2$")
  end
  check("W won both: it takes one and offers the other (obo)",
        took == 1 and offer ~= nil and no == offer,
        table.concat(w.st.orders.out, " | "))
  pumpn(all, 102); upd(all, 103); pumpn(all, 103); upd(all, 104)
  check("X takes the offered order",
        x.st.orders.held ~= nil and tostring(x.st.orders.held.oid) == offer,
        tostring(x.st.orders.held and x.st.orders.held.oid))
  -- Keel: W takes both in turn and leaves the first; nothing is offered.
  C.ORDER_HOLDER_KEEPS_JOB = false
  local w2, x2 = BOT(1, 31, 31), BOT(2, 60, 60)
  local all2 = { w2, x2 }
  for _, b in ipairs(all2) do gping(b, 100, 35, 35) end
  pumpn(all2, 100)
  for _, b in ipairs(all2) do gping(b, 101, 38, 38) end
  pumpn(all2, 101)
  upd(all2, 102)
  local offered = false
  for _, m in ipairs(w2.st.orders.out) do
    if m:match("^/info obo ") then offered = true end
  end
  check("HOLDER_KEEPS_JOB off: no offer, W leaves one order for the other",
        not offered and said(w2, "^Leaving"), table.concat(w2.st.orders.out, " | "))
  C.ORDER_HOLDER_KEEPS_JOB = true
end
do
  -- The same two pings, and W hears its own obo and obd, as a bot in the
  -- game does (pumpn does not hand a bot its own lines).  W opens the
  -- auction on the offered order with its own "no" in it, sends no second
  -- "no", and settles it on X's bid like the other bots.
  local w, x = BOT(1, 31, 31), BOT(2, 60, 60)
  local all = { w, x }
  for _, b in ipairs(all) do gping(b, 100, 35, 35) end
  pumpn(all, 100)
  for _, b in ipairs(all) do gping(b, 101, 38, 38) end
  pumpn(all, 101)
  upd(all, 102)
  local own, offer = {}, nil
  for i, m in ipairs(w.st.orders.out) do
    own[i] = m
    offer = offer or tonumber(m:match("^/info obo (%d+)$"))
  end
  check("setup: W offers one of the two orders", offer ~= nil, table.concat(own, " | "))
  -- X is an active ally from here on, so W's auction waits for X's answer
  -- instead of settling on the think it opens (the harness has no allies).
  local AS = require("ally_state")
  if not AS.slots[2] then AS.init() end
  AS.set_info(2, 102, {})
  pumpn(all, 102)
  for _, m in ipairs(own) do ORD.rx(w.pn, m, 102, w.st) end
  upd(all, 103)
  local again = 0
  for _, m in ipairs(w.st.orders.out) do
    if offer and m:match("^/info obd " .. offer .. " ") then again = again + 1 end
  end
  check("W, hearing its own offer, opens the auction on it",
        offer ~= nil and w.st.orders.auctions[offer] ~= nil, "no auction")
  check("W sends no second 'no' for its own offer", again == 0,
        table.concat(w.st.orders.out, " | "))
  pumpn(all, 103); upd(all, 104)
  local cl = offer and w.st.orders.claims[offer]
  check("W settles its own offer on X's bid: X is the claimant",
        cl ~= nil and cl.pn == 2, tostring(cl and cl.pn))
  check("and W has no auction left on it",
        offer ~= nil and w.st.orders.auctions[offer] == nil, "still open")
  AS.clear(2)
end
do
  -- Far apart, with the knob off: the winner still switches (keel).
  C.ORDER_HOLDER_KEEPS_JOB = false
  local all = two_pings(40, 2)
  local _, n, desc = holders_of(all)
  check("HOLDER_KEEPS_JOB off: pings far apart, W switches, one order held",
        n == 1 and all[1].st.orders.held ~= nil, desc)
  C.ORDER_HOLDER_KEEPS_JOB = true
end

-- NOBODY FREE, ORDER_NO_FREE_TAKES_LOWEST OFF (keel of that knob): nobody
-- goes.  A holds a job, B holds a job, C is dead (it hears nothing).  The
-- knob-on rule is tested further down (NO FREE BOT, THE CHEAPEST SWITCHES).
C.ORDER_NO_FREE_TAKES_LOWEST = false
local function busy_pair()
  local a, b = BOT(1, 32, 32), BOT(2, 90, 90)
  local all = { a, b }
  for _, x in ipairs(all) do gping(x, 100, 35, 35) end
  pumpn(all, 100); upd(all, 101); pumpn(all, 101); upd(all, 102); pumpn(all, 102)
  for _, x in ipairs(all) do gping(x, 200, 86, 86) end
  pumpn(all, 200); upd(all, 201); pumpn(all, 201); upd(all, 202); pumpn(all, 202)
  for _, x in ipairs(all) do x.st.orders.say = {} end
  return a, b, all
end
local function third_ping(all)
  for _, x in ipairs(all) do gping(x, 300, 70, 70) end
  local z = next(all[1].st.orders.auctions)
  pumpn(all, 300); upd(all, 301); pumpn(all, 301); upd(all, 302); pumpn(all, 302)
  return z
end
do
  local a, b, all = busy_pair()
  local x = a.st.orders.held and a.st.orders.held.oid
  local y = b.st.orders.held and b.st.orders.held.oid
  check("setup: A holds the first order, B the second",
        x ~= nil and y ~= nil and x ~= y, tostring(x) .. " " .. tostring(y))
  local z = third_ping(all)
  check("nobody free: nobody goes, A and B keep their jobs",
        z ~= nil and a.st.orders.held.oid == x and b.st.orders.held.oid == y,
        tostring(a.st.orders.held.oid) .. " " .. tostring(b.st.orders.held.oid))
  check("one bot says all bots are busy",
        said_n(all, "^All bots busy$") == 1 and said(a, "^All bots busy$"),
        table.concat(a.st.orders.say, " | ") .. " / " .. table.concat(b.st.orders.say, " | "))
  check("the order stays known",
        a.st.orders.known[z] ~= nil and b.st.orders.known[z] ~= nil, "forgot")
  -- A's job ends: A is free and takes the waiting order.
  ORD.release_held(a.st, a.inf, nil, true, true)
  upd(all, 400)
  check("a bot that comes free takes the waiting order",
        a.st.orders.held ~= nil and a.st.orders.held.oid == z,
        tostring(a.st.orders.held and a.st.orders.held.oid))
  pumpn(all, 400); upd(all, 401)
  check("B keeps its job and counts A on the waiting order",
        b.st.orders.held.oid == y and (b.st.orders.gclaims[z] or {})[1] ~= nil, "?")
  upd(all, 500)
  check("B does not take the waiting order too", b.st.orders.held.oid == y, "took")
end
do
  -- The wait is ORDER_FOCUS_TICKS long.
  local a, b, all = busy_pair()
  local z = third_ping(all)
  ORD.release_held(a.st, a.inf, nil, true, true)
  upd({ a }, 300 + (C.ORDER_FOCUS_TICKS or 3000))
  check("after ORDER_FOCUS_TICKS a freed bot does not take the waiting order",
        a.st.orders.held == nil, tostring(a.st.orders.held and a.st.orders.held.oid))
  upd({ a }, 301 + (C.ORDER_FOCUS_TICKS or 3000))
  check("and the order is forgotten", a.st.orders.known[z] == nil, "known")
end
do
  -- A chat auction gets the same answer when nobody is free.
  local a = BOT(1, 32, 32)
  gping(a, 100, 35, 35)
  upd({ a }, 101)
  a.st.orders.say = {}
  ORD.on_chat(a.st, a.w, a.inf, 0, "attack 5", 200, true, false)
  upd({ a }, 201)
  check("a lone bot on a job answers a chat order: all bots busy",
        said(a, "^All bots busy$"), table.concat(a.st.orders.say, " | "))
end
do
  -- "No" because nobody can get there is not "busy".  Two free bots, and
  -- the target is out of reach for both (travel cost nil): nobody goes and
  -- nobody says all bots are busy.
  local real = ORD.travel_cost
  ORD.travel_cost = function() return nil end
  local a, b = BOT(1, 32, 32), BOT(2, 90, 90)
  local all = { a, b }
  local z = third_ping(all)
  ORD.travel_cost = real
  check("unreachable: both bots bid -1, not busy",
        z ~= nil and a.st.orders.held == nil and b.st.orders.held == nil,
        tostring(a.st.orders.held and a.st.orders.held.oid))
  check("unreachable: nobody says all bots are busy",
        said_n(all, "^All bots busy$") == 0,
        table.concat(a.st.orders.say, " | ") .. " / " .. table.concat(b.st.orders.say, " | "))
end
do
  -- One bot cannot get there (p1), the other holds a job (p2): the busy one
  -- says it, although p1 has the lower player number.
  local u, h = BOT(1, 32, 32), BOT(2, 90, 90)
  local all = { u, h }
  for _, x in ipairs(all) do gping(x, 100, 86, 86) end
  pumpn(all, 100); upd(all, 101); pumpn(all, 101); upd(all, 102); pumpn(all, 102)
  local y = h.st.orders.held and h.st.orders.held.oid
  check("setup: p2 holds a job, p1 is free", y ~= nil and u.st.orders.held == nil,
        tostring(u.st.orders.held and u.st.orders.held.oid))
  for _, x in ipairs(all) do x.st.orders.say = {} end
  local real = ORD.travel_cost
  ORD.travel_cost = function(st, ...)
    if st == u.st then return nil end
    return real(st, ...)
  end
  local z = third_ping(all)
  ORD.travel_cost = real
  check("one unreachable, one busy: nobody goes",
        z ~= nil and u.st.orders.held == nil and h.st.orders.held.oid == y, "went")
  check("one unreachable, one busy: the busy bot says all bots are busy",
        said_n(all, "^All bots busy$") == 1 and said(h, "^All bots busy$"),
        table.concat(u.st.orders.say, " | ") .. " / " .. table.concat(h.st.orders.say, " | "))
end
do
  -- Keel: the cheaper bot leaves its job for the new order.
  C.ORDER_HOLDER_KEEPS_JOB = false
  local a, b, all = busy_pair()
  local y = b.st.orders.held and b.st.orders.held.oid
  local z = third_ping(all)
  check("HOLDER_KEEPS_JOB off: the winner leaves its job for the new order",
        b.st.orders.held ~= nil and b.st.orders.held.oid == z and z ~= y,
        tostring(b.st.orders.held and b.st.orders.held.oid))
  check("HOLDER_KEEPS_JOB off: nobody says all bots are busy",
        said_n(all, "^All bots busy$") == 0, "said")
  C.ORDER_HOLDER_KEEPS_JOB = true
end
C.ORDER_NO_FREE_TAKES_LOWEST = true

-- CHAT ORDERS.  An auction ("attack 5", a count) goes to a free bot.  An
-- order that names a bot switches it, and so do `all` and `nearby`, which
-- name every bot (or every bot near): unchanged.
local function chat_pair()
  local a, b = BOT(1, 32, 32), BOT(2, 90, 90)      -- A is nearer pill 5
  local all = { a, b }
  for _, x in ipairs(all) do gping(x, 100, 35, 35) end
  pumpn(all, 100); upd(all, 101); pumpn(all, 101); upd(all, 102); pumpn(all, 102)
  return a, b, all
end
local function chat_all(all, line, t)
  for _, x in ipairs(all) do ORD.on_chat(x.st, x.w, x.inf, 0, line, t, true, false) end
  pumpn(all, t); upd(all, t + 1); pumpn(all, t + 1); upd(all, t + 2)
end
do
  local a, b, all = chat_pair()
  local x = a.st.orders.held and a.st.orders.held.oid
  chat_all(all, "attack 5", 200)
  check("chat auction: the free bot takes it, A keeps its job",
        a.st.orders.held.oid == x and b.st.orders.held ~= nil
        and b.st.orders.held.kind == "attack_pill",
        tostring(b.st.orders.held and b.st.orders.held.kind))
  a, b, all = chat_pair()
  chat_all(all, "socrates attack 5", 200)
  check("an order that names A switches A",
        a.st.orders.held ~= nil and a.st.orders.held.kind == "attack_pill"
        and b.st.orders.held == nil, tostring(a.st.orders.held and a.st.orders.held.kind))
  a, b, all = chat_pair()
  chat_all(all, "all attack 5", 200)
  check("'all' still switches A (it names every bot)",
        a.st.orders.held ~= nil and a.st.orders.held.kind == "attack_pill"
        and b.st.orders.held ~= nil and b.st.orders.held.kind == "attack_pill", "?")
end

-- A REPEAT PING ON PLAIN GROUND REFRESHES, ON A PILL IT ADDS A BOT.
local function repeat_pair(mx, my)
  local a, b = BOT(1, 32, 32), BOT(2, 45, 45)
  local all = { a, b }
  for _, x in ipairs(all) do gping(x, 100, mx, my) end
  pumpn(all, 100); upd(all, 101); pumpn(all, 101); upd(all, 102); pumpn(all, 102)
  for _, x in ipairs(all) do x.st.orders.say, x.st.orders.out = {}, {} end
  return a, b, all
end
do
  local a, b, all = repeat_pair(35, 35)
  local x = a.st.orders.held and a.st.orders.held.oid
  check("setup: A holds the ground order, B nothing",
        x ~= nil and b.st.orders.held == nil, "?")
  for _, q in ipairs(all) do gping(q, 200, 35, 35) end
  check("a repeat ping on ground opens no auction",
        next(a.st.orders.auctions) == nil and next(b.st.orders.auctions) == nil, "opened")
  check("and the order stays a one-bot order", a.st.orders.anchors[x].want == 1,
        tostring(a.st.orders.anchors[x].want))
  check("the holder's order is refreshed",
        a.st.orders.held.expiry == 200 + (C.ORDER_FOCUS_TICKS or 3000),
        tostring(a.st.orders.held.expiry))
  check("the holder answers 'Still on it'", said(a, "^Still on it"),
        table.concat(a.st.orders.say, " | "))
  pumpn(all, 200); upd(all, 201); pumpn(all, 201); upd(all, 202)
  check("and no second bot goes", b.st.orders.held == nil,
        tostring(b.st.orders.held and b.st.orders.held.oid))
  -- Keel: the repeat adds a slot and B takes it.
  C.ORDER_LAND_REPEAT_ADDS = true
  a, b, all = repeat_pair(35, 35)
  x = a.st.orders.held and a.st.orders.held.oid
  for _, q in ipairs(all) do gping(q, 200, 35, 35) end
  pumpn(all, 200); upd(all, 201); pumpn(all, 201); upd(all, 202)
  check("LAND_REPEAT_ADDS on: a ground repeat adds B",
        b.st.orders.held ~= nil and b.st.orders.held.oid == x,
        tostring(b.st.orders.held and b.st.orders.held.oid))
  C.ORDER_LAND_REPEAT_ADDS = false
end
-- A repeat ping on ground whose order nobody holds any more sends a bot
-- again.  A takes the order, then A dies (or lets the order go).  A is back
-- but busy, so only B can answer the repeat.  `how` is "death" or "release".
local function ground_repeat_unmanned(how)
  local a, b = BOT(1, 32, 32), BOT(2, 60, 60)
  local all = { a, b }
  for _, q in ipairs(all) do gping(q, 100, 35, 35) end
  pumpn(all, 100); upd(all, 101); pumpn(all, 101); upd(all, 102); pumpn(all, 102)
  local x = a.st.orders.held and a.st.orders.held.oid
  if how == "death" then
    ORD.on_death(a.st, a.inf)
  else
    ORD.release_held(a.st, a.inf, nil, true)
  end
  pumpn(all, 150); upd(all, 151); pumpn(all, 151); upd(all, 152)
  a.st.stuck_for = 10000
  for _, q in ipairs(all) do q.st.orders.say = {} end
  for _, q in ipairs(all) do gping(q, 200, 35, 35) end
  pumpn(all, 200); upd(all, 201); pumpn(all, 201); upd(all, 202); pumpn(all, 202)
  upd(all, 215)
  return a, b, all, x
end
for _, how in ipairs({ "death", "release" }) do
  local a, b, all, x = ground_repeat_unmanned(how)
  check("setup (" .. how .. "): A held the ground order and holds it no more",
        x ~= nil and a.st.orders.held == nil,
        tostring(a.st.orders.held and a.st.orders.held.oid))
  check("a ground repeat after the holder's " .. how .. " sends B",
        b.st.orders.held ~= nil and b.st.orders.held.oid == x,
        tostring(b.st.orders.held and b.st.orders.held.oid))
  check("and the order is still a one-bot order (" .. how .. ")",
        b.st.orders.anchors[x] ~= nil and b.st.orders.anchors[x].want == 1,
        tostring(b.st.orders.anchors[x] and b.st.orders.anchors[x].want))
  check("and nobody says 'Still on it' (" .. how .. ")",
        said_n(all, "^Still on it") == 0, "said")
end
do
  -- Keel: the repeat after the holder's death adds a slot as before.
  C.ORDER_LAND_REPEAT_ADDS = true
  local _, b, _, x = ground_repeat_unmanned("death")
  check("LAND_REPEAT_ADDS on: a ground repeat after a death sends B",
        b.st.orders.held ~= nil and b.st.orders.held.oid == x,
        tostring(b.st.orders.held and b.st.orders.held.oid))
  check("LAND_REPEAT_ADDS on: and adds a slot (want 2)",
        b.st.orders.anchors[x] ~= nil and b.st.orders.anchors[x].want == 2,
        tostring(b.st.orders.anchors[x] and b.st.orders.anchors[x].want))
  C.ORDER_LAND_REPEAT_ADDS = false
end
do
  -- On a pill the repeat still adds one bot.
  local a, b, all = repeat_pair(20, 20)
  local x = a.st.orders.held and a.st.orders.held.oid
  check("setup: A holds the pill order", x ~= nil and b.st.orders.held == nil, "?")
  for _, q in ipairs(all) do gping(q, 200, 20, 20) end
  pumpn(all, 200); upd(all, 201); pumpn(all, 201); upd(all, 202)
  check("a repeat ping on a pill adds B to the same order",
        b.st.orders.held ~= nil and b.st.orders.held.oid == x
        and a.st.orders.held.oid == x, tostring(b.st.orders.held and b.st.orders.held.oid))
  check("and the pill order is a two-bot order now", a.st.orders.anchors[x].want == 2,
        tostring(a.st.orders.anchors[x].want))
end
do
  -- A decoy that is holding: a repeat ping on its square restarts the hold
  -- clock, not the 60 s travel focus.  The tank stands one square east of
  -- the square and the ping lands one square west, so it does not select
  -- the tank.
  -- One square off the square: the old one-square arrival (keel 1).
  C.ORDER_GOTO_ARRIVE_TILES = 1
  local d2 = dbot(); arrive(d2, 200, 23, 24)
  C.ORDER_GOTO_ARRIVE_TILES = 0
  d2.inf.events = { ping(5, 0, 21, 24) }
  ORD.on_events(d2.st, d2.w, d2.inf, 300)
  d2.inf.events = {}
  check("a repeat ping on a holding decoy restarts its hold clock",
        ORD.decoy_held(d2.st) ~= nil and d2.st.orders.held.expiry == 300 + HOLD,
        tostring(d2.st.orders.held and d2.st.orders.held.expiry))
  check("and opens no auction", next(d2.st.orders.auctions) == nil, "opened")
end
do
-- =========================================================================
-- NO FREE BOT, THE CHEAPEST BUSY ONE SWITCHES (ORDER_NO_FREE_TAKES_LOWEST,
-- Andrew, PR #393).  When no free bot can take a ping, the bot on a person's
-- job with the lowest cost to the new target drops its job and goes.  A tie
-- goes to the lower player number.  A decoy never goes.  A repeat ping's
-- extra slot goes to a bot NOT already on that order.
-- =========================================================================
print("orders.lua -- no free bot: the cheapest busy bot switches")
check("no-free knob is on live", C.ORDER_NO_FREE_TAKES_LOWEST == true,
      tostring(C.ORDER_NO_FREE_TAKES_LOWEST))
check("keel: nobody switches", C.PRESETS.keel.ORDER_NO_FREE_TAKES_LOWEST == false, "?")
do
  -- The wire: BID_HOLD - cost, and note_bid reads it back.
  local a = { bids = {}, answered = {} }
  ORD.note_bid(a, 3, ORD.BID_HOLD - 160)
  ORD.note_bid(a, 4, ORD.BID_BUSY)
  ORD.note_bid(a, 5, -1)
  check("switch bid: kept in a.hold with its cost, not in a.bids",
        a.hold[3] == 160 and a.bids[3] == nil and a.answered[3], tostring(a.hold[3]))
  check("switch bid: counts as busy for 'All bots busy'", a.busy[3] == true, "?")
  check("plain -2: busy, no switch cost", a.busy[4] == true and a.hold[4] == nil, "?")
  check("-1: neither busy nor a switch cost",
        (a.busy[5] == nil) and a.hold[5] == nil and a.answered[5], "?")
  check("switch bid still matches the receiver's pattern",
        ORD.rx(3, "/info obd 7 " .. (ORD.BID_HOLD - 160), 1, BOT(1, 1, 1).st) == true, "?")
end
-- Give one bot its own ping order, alone (nobody else hears it).
local function own_job(b, t, mx, my)
  gping(b, t, mx, my)
  settle(b, t + 1, t + 15)
  b.st.orders.out, b.st.orders.say = {}, {}
  return b.st.orders.held and b.st.orders.held.oid
end
-- Ping every bot at (mx,my) at t, carry the traffic and settle.
local function ping_all(all, t, mx, my)
  for _, x in ipairs(all) do gping(x, t, mx, my) end
  local z = nil
  for _, x in ipairs(all) do
    for oid in pairs(x.st.orders.auctions) do z = oid end
  end
  pumpn(all, t); upd(all, t + 1); pumpn(all, t + 1); upd(all, t + 2); pumpn(all, t + 2)
  return z
end
local function sayings(all)
  local s = {}
  for _, x in ipairs(all) do
    s[#s + 1] = "p" .. x.pn .. ": " .. table.concat(x.st.orders.say or {}, " | ")
  end
  return table.concat(s, " / ")
end
do
  -- (a) One bot on a job (A), the other busy escaping (B): A switches.
  local a, b = BOT(1, 32, 32), BOT(2, 90, 90)
  local x = own_job(a, 100, 35, 35)
  b.st.stuck_for = 10000
  local all = { a, b }
  local z = ping_all(all, 300, 70, 70)
  check("(a) one holder, no free bot: the holder takes the new ping",
        a.st.orders.held ~= nil and a.st.orders.held.oid == z and z ~= x,
        tostring(a.st.orders.held and a.st.orders.held.oid))
  check("(a) and says it left its job because no bot was free",
        said(a, "^No free bot%. Leaving goto for goto$"), sayings(all))
  check("(a) its old order is dropped (cancelled everywhere, not handed back)",
        a.st.orders.known[x] == nil and b.st.orders.known[x] == nil,
        tostring(a.st.orders.known[x]))
  check("(a) the busy bot does not go, nobody says all bots are busy",
        b.st.orders.held == nil and said_n(all, "^All bots busy$") == 0, sayings(all))
  check("(a) no order is left waiting", not (a.st.orders.known[z] or {}).unfilled
        and not (b.st.orders.known[z] or {}).unfilled, "unfilled")
end
do
  -- (b) + (f) Two holders: the cheaper one switches, and both bots name it.
  local a, b = BOT(1, 32, 32), BOT(2, 90, 90)
  local all = { a, b }
  local x = own_job(a, 100, 35, 35)
  local y = own_job(b, 100, 88, 88)
  local z = ping_all(all, 300, 70, 70)
  check("(b) two holders: the cheaper (B, 20+20 tiles) switches",
        b.st.orders.held ~= nil and b.st.orders.held.oid == z and z ~= y,
        tostring(b.st.orders.held and b.st.orders.held.oid))
  check("(b) the dearer (A) keeps its job", a.st.orders.held ~= nil
        and a.st.orders.held.oid == x, tostring(a.st.orders.held and a.st.orders.held.oid))
  check("(f) A names B as the holder of the new order",
        a.st.orders.claims[z] ~= nil and a.st.orders.claims[z].pn == 2,
        tostring(a.st.orders.claims[z] and a.st.orders.claims[z].pn))
  check("(b) only B says it is leaving", said(b, "^No free bot%. Leaving")
        and said_n(all, "^No free bot") == 1, sayings(all))
  -- Tie: A at (50,52) and B at (90,88) are both 38 tiles from (70,70).
  a, b = BOT(1, 50, 52), BOT(2, 90, 88)
  all = { a, b }
  x = own_job(a, 100, 48, 48)
  y = own_job(b, 100, 92, 92)
  check("setup: A and B price (70,70) the same",
        ORD.travel_cost(a.st, a.w, a.inf, { tkind = "here", mx = 70, my = 70 })
        == ORD.travel_cost(b.st, b.w, b.inf, { tkind = "here", mx = 70, my = 70 }), "?")
  z = ping_all(all, 300, 70, 70)
  check("(b) a tie goes to the lower player number (A)",
        a.st.orders.held ~= nil and a.st.orders.held.oid == z
        and b.st.orders.held ~= nil and b.st.orders.held.oid == y,
        tostring(a.st.orders.held and a.st.orders.held.oid))
  check("(f) on a tie B names A too",
        b.st.orders.claims[z] ~= nil and b.st.orders.claims[z].pn == 1,
        tostring(b.st.orders.claims[z] and b.st.orders.claims[z].pn))
end
do
  -- A free bot still wins over every holder, even a much cheaper holder.
  local a, b = BOT(1, 68, 68), BOT(2, 10, 10)
  local all = { a, b }
  local x = own_job(a, 100, 66, 66)
  local z = ping_all(all, 300, 70, 70)
  check("a free bot far away beats a holder next door",
        b.st.orders.held ~= nil and b.st.orders.held.oid == z
        and a.st.orders.held.oid == x, tostring(b.st.orders.held and b.st.orders.held.oid))
  check("and nobody says it is leaving", said_n(all, "^No free bot") == 0, sayings(all))
end
do
  -- (c) A decoy is never taken.  The decoy (p1) bids a plain -2.
  local d = dbot(); arrive(d, 200)
  local dx = d.st.orders.held.oid
  d.st.orders.out = {}
  local h = BOT(2, 90, 90)
  local all = { d, h }
  h.st.stuck_for = 10000              -- the other bot is busy escaping
  for _, q in ipairs(all) do gping(q, 300, 100, 100) end
  local z = next(d.st.orders.auctions)
  local plain = false
  for _, m in ipairs(d.st.orders.out) do
    if m == "/info obd " .. tostring(z) .. " -2" then plain = true end
  end
  check("(c) a decoy bids a plain -2 (no switch cost)", plain,
        table.concat(d.st.orders.out, " | "))
  pumpn(all, 300); upd(all, 301); pumpn(all, 301); upd(all, 302)
  check("(c) decoy + busy bot: nobody goes, the decoy stays",
        d.st.orders.held ~= nil and d.st.orders.held.oid == dx
        and ORD.decoy_held(d.st) ~= nil and h.st.orders.held == nil, "went")
  check("(c) one bot says all bots are busy",
        said_n(all, "^All bots busy$") == 1, sayings(all))
  check("(c) and the order waits for a free bot",
        (d.st.orders.known[z] or {}).unfilled == true, "not waiting")
  -- A decoy and a holder: the holder switches, the decoy stays.
  d = dbot(); arrive(d, 200)
  dx = d.st.orders.held.oid
  h = BOT(2, 90, 90)
  local y = own_job(h, 100, 88, 88)
  all = { d, h }
  z = ping_all(all, 300, 100, 100)
  check("decoy + holder: the holder switches although the decoy is nearer",
        h.st.orders.held ~= nil and h.st.orders.held.oid == z and z ~= y,
        tostring(h.st.orders.held and h.st.orders.held.oid))
  check("decoy + holder: the decoy stays", d.st.orders.held ~= nil
        and d.st.orders.held.oid == dx and ORD.decoy_held(d.st) ~= nil, "left")
end
do
  -- (d) A repeat ping on a pill with no free bot: a DIFFERENT holder joins.
  -- A (p1) holds pill 5.  B (p2, far) and Cc (p4, nearer) hold other jobs.
  local a, b, c = BOT(1, 18, 18), BOT(2, 90, 90), BOT(4, 70, 70)
  local all = { a, b, c }
  local p = ping_all(all, 100, 20, 20)
  check("setup: A holds the pill order",
        a.st.orders.held ~= nil and a.st.orders.held.oid == p, "?")
  -- B and Cc take other jobs only they hear.
  local y = own_job(b, 150, 92, 92)
  local w = own_job(c, 150, 72, 72)
  check("setup: B and Cc hold other jobs", y ~= nil and w ~= nil and y ~= p and w ~= p, "?")
  for _, q in ipairs(all) do q.st.orders.out, q.st.orders.say = {}, {} end
  ping_all(all, 200, 20, 20)
  check("(d) the repeat puts the cheaper other holder (Cc) on the pill",
        c.st.orders.held ~= nil and c.st.orders.held.oid == p,
        tostring(c.st.orders.held and c.st.orders.held.oid))
  check("(d) A stays on the pill and B keeps its job",
        a.st.orders.held.oid == p and b.st.orders.held ~= nil and b.st.orders.held.oid == y,
        tostring(b.st.orders.held and b.st.orders.held.oid))
  check("(d) A never says it is leaving", not said(a, "^No free bot")
        and not said(a, "^Leaving"), sayings(all))
  -- B and Cc forgot the pill order when their own pings came (a newer ping
  -- retires the orders a bot does not hold: clear_older_orders), so only A
  -- still counts itself.  What every bot must agree on is the joiner: Cc.
  check("(f) A counts A and Cc on the pill order, B counts Cc",
        (a.st.orders.gclaims[p] or {})[1] ~= nil and (a.st.orders.gclaims[p] or {})[4] ~= nil
        and (b.st.orders.gclaims[p] or {})[4] ~= nil
        and (b.st.orders.gclaims[p] or {})[2] == nil,
        (function()
           local t = {}
           for _, q in ipairs(all) do
             local l = {}
             for pn in pairs(q.st.orders.gclaims[p] or {}) do l[#l + 1] = pn end
             table.sort(l)
             t[#t + 1] = "p" .. q.pn .. "={" .. table.concat(l, ",") .. "}"
           end
           return table.concat(t, " ")
         end)())
  -- With only A on a job and the other bot busy, a repeat adds nobody.
  local a2, b2 = BOT(1, 18, 18), BOT(2, 90, 90)
  local all2 = { a2, b2 }
  local p2 = ping_all(all2, 100, 20, 20)
  b2.st.stuck_for = 10000
  for _, q in ipairs(all2) do q.st.orders.say = {} end
  ping_all(all2, 200, 20, 20)
  check("(d) only the holder itself could go: nobody is added, A holds on",
        a2.st.orders.held.oid == p2 and b2.st.orders.held == nil
        and not said(a2, "^No free bot"), sayings(all2))
end
do
  -- (e) Knob off: the two holders both keep their jobs, one says busy.
  C.ORDER_NO_FREE_TAKES_LOWEST = false
  local a, b = BOT(1, 32, 32), BOT(2, 90, 90)
  local all = { a, b }
  local x = own_job(a, 100, 35, 35)
  local y = own_job(b, 100, 88, 88)
  local z = ping_all(all, 300, 70, 70)
  check("(e) NO_FREE_TAKES_LOWEST off: nobody switches",
        a.st.orders.held.oid == x and b.st.orders.held.oid == y, "switched")
  check("(e) NO_FREE_TAKES_LOWEST off: one bot says all bots are busy",
        said_n(all, "^All bots busy$") == 1 and said_n(all, "^No free bot") == 0,
        sayings(all))
  check("(e) NO_FREE_TAKES_LOWEST off: the order waits",
        (a.st.orders.known[z] or {}).unfilled == true, "?")
  C.ORDER_NO_FREE_TAKES_LOWEST = true
  -- HOLDER_KEEPS_JOB off: the knob does nothing; the plain auction winner
  -- (the cheaper bot) switches with the old "Leaving" line.
  C.ORDER_HOLDER_KEEPS_JOB = false
  a, b = BOT(1, 32, 32), BOT(2, 90, 90)
  all = { a, b }
  x = own_job(a, 100, 35, 35)
  y = own_job(b, 100, 88, 88)
  z = ping_all(all, 300, 70, 70)
  check("(e) HOLDER_KEEPS_JOB off: plain switch, no 'No free bot' line",
        b.st.orders.held.oid == z and said(b, "^Leaving") and said_n(all, "^No free bot") == 0,
        sayings(all))
  C.ORDER_HOLDER_KEEPS_JOB = true
end
end
_G.EVENT_PING = nil
_G.PING_KIND_BOT_COMMAND = nil
_G.PING_KIND_CAUTION = nil

C.ORDER_HANDOFF = LIVE_HANDOFF

-- THE MAN BEING OUT DOES NOT MAKE A BOT BUSY (ORDER_MAN_OUT_TAKES).
print("orders.lua -- a bot with its man out still takes an order")
do
  local st2, inf2 = ST(), I({ allies = 0x17 })
  inf2.man_status = C.LGM_MOVING
  local busy = ORD.busy(st2, inf2)
  check("man out: not busy", busy == false, tostring(busy))
  ORD.on_chat(st2, W(), inf2, 0, "socrates attack 5", 100, true, false)
  check("man out: a named order is taken",
        st2.orders.held ~= nil and st2.orders.held.tid == 5,
        tostring(st2.orders.held and st2.orders.held.tid))
  C.ORDER_MAN_OUT_TAKES = false
  local b2, why = ORD.busy(ST(), inf2)
  check("keel: man out is busy", b2 == true and why == "man_out", tostring(why))
  C.ORDER_MAN_OUT_TAKES = true
  check("keel keeps man_out busy", C.PRESETS.keel.ORDER_MAN_OUT_TAKES == false, "?")
  local st3, inf3 = ST(), I({ allies = 0x17 })
  inf3.man_status = C.LGM_MOVING
  st3.goal = { kind = "capture_pill", target_id = 7 }
  st3._lgm_dispatch = { x = 40, y = 40, tick = 90 }
  local b3 = ORD.busy(st3, inf3)
  check("capturing with the man sent out: not busy", b3 == false, tostring(b3))
  C.ORDER_MAN_OUT_TAKES = false
  inf3.man_status = C.LGM_INTANK
  local b4, why4 = ORD.busy(st3, inf3)
  check("keel: capturing is busy", b4 == true and why4 == "capturing", tostring(why4))
  C.ORDER_MAN_OUT_TAKES = true
end

-- =========================================================================
-- DECOY GETAWAY (Andrew, 2026-09-24).  A decoy hold scores the squares
-- around it for a way out: a chain of up to DECOY_GETAWAY_MAX_STEPS
-- neighbouring squares, each shielded from the counted pills by a wall or
-- one of our pills, or out of their range.  It turns to face the chain's
-- first square, drives the chain after the first hit, and parks at its end.
-- The terrain and the shell trace are C calls, so they are stubbed here:
-- get_terrain reads a table (grass by default) and cpf.simulate_shot walks
-- a straight line in 16 wu steps out to 2100 wu, one entry per tile.
-- =========================================================================
print("decoy_getaway.lua -- the decoy getaway")
-- A function, not a do block: the file's top-level locals and this
-- section's together pass Lua's 200-locals-per-function limit.
;(function()
  local GA = require("decoy_getaway")
  local saved = { gt = _G.get_terrain, tm = _G.TERRAIN_MASK, mf = _G.TERRAIN_MINE_FLAG,
                  kl = _G.KEY_TURNLEFT, kr = _G.KEY_TURNRIGHT, kf = _G.KEY_FASTER,
                  sim = cpf.simulate_shot, block = GA.block }
  local TMAP = {}
  _G.TERRAIN_MASK = 0x0F
  _G.TERRAIN_MINE_FLAG = 0x40
  _G.EVENT_PING, _G.PING_KIND_CAUTION, _G.PING_KIND_BOT_COMMAND = 13, 1, 5
  -- The turn uses U.aim_at_f, which needs init.lua's two-argument math.atan
  -- (LuaJIT's own takes one); init.lua is not loaded here.
  local atan1 = math.atan
  if math.atan2 then
    math.atan = function(y, x) if x == nil then return atan1(y) end return math.atan2(y, x) end
  end
  _G.get_terrain = function(mx, my) return TMAP[my * 256 + mx] or C.T_GRASS end
  cpf.simulate_shot = function(ox, oy, tx, ty)
    local dx, dy = tx - ox, ty - oy
    local d = math.sqrt(dx * dx + dy * dy)
    local out, seen = {}, {}
    if d == 0 then return out end
    for st = 0, 2100, 16 do
      local mx = math.floor((ox + dx / d * st) / 256)
      local my = math.floor((oy + dy / d * st) / 256)
      local k = my * 256 + mx
      if not seen[k] then seen[k] = true; out[#out + 1] = { mx = mx, my = my } end
    end
    return out
  end
  local function near(a, b) return a and b and math.abs(a - b) < 1e-9 end
  local function pstr(path)
    local t = {}
    for i, c in ipairs(path or {}) do t[i] = c.mx .. "," .. c.my end
    return table.concat(t, " ")
  end

  check("getaway knob is on live, off in keel",
        C.DECOY_GETAWAY == true and C.PRESETS.keel.DECOY_GETAWAY == false, "?")
  check("getaway knobs: 5 steps, 1 hit, last x2, 50 ticks, wall 1.0 / 0.5",
        C.DECOY_GETAWAY_MAX_STEPS == 5 and C.DECOY_GETAWAY_HITS == 1
        and C.DECOY_GETAWAY_LAST_WEIGHT == 2.0 and C.DECOY_GETAWAY_RESCAN_TICKS == 50
        and C.DECOY_GETAWAY_WALL_FULL == 1.0 and C.DECOY_GETAWAY_WALL_DAMAGED == 0.5, "?")

  -- 1. THE REAL BLOCK TEST.  Spot S = (30,30).  Pill A (30,24) is north,
  -- pill B (37,30) is east.  T = (31,30) is S's east neighbour.  A wall at
  -- (31,29) is on A's line to T (A's line to S stays in column 30); B's line
  -- to T is open.  So block(A,T) = 1.0 (wall), block(B,T) = 0, safety 0.5.
  local wa = { pills = {
    [1] = { mx = 30, my = 24, owner = "hostile", health = 15 },
    [2] = { mx = 37, my = 30, owner = "hostile", health = 15 },
  } }
  TMAP[29 * 256 + 31] = C.T_BUILDING
  local P = GA.pill_set(wa, 30, 30)
  check("both pills reach the decoy square: P = {1,2}",
        #P == 2 and P[1].id == 1 and P[2].id == 2, tostring(#P))
  local b1, w1, sx1, sy1 = GA.block(wa, wa.pills[1], 31, 30)
  local b2, w2 = GA.block(wa, wa.pills[2], 31, 30)
  check("the wall stops pill A's shell: block 1.0, wall at (31,29)",
        b1 == 1.0 and w1 == "wall" and sx1 == 31 and sy1 == 29,
        tostring(b1) .. " " .. tostring(w1))
  check("pill B's shell arrives: block 0, open", b2 == 0 and w2 == "open", tostring(w2))
  local path, score, ctx = GA.search(wa, P, 30, 30, 5, false)
  local cT = ctx.cells[30 * 256 + 31]
  check("the wall-shielded neighbour is a getaway square with safety 0.5",
        cT and cT.ok == true and near(cT.s, 0.5), tostring(cT and cT.s))
  check("the overlay text for it is the same sum",
        GA.safety_txt(cT, 2) == "s = (1.000 + 0.000) / 2 = 0.500", GA.safety_txt(cT, 2))
  check("the overlay names the wall per pill",
        GA.term_txt(cT.terms[1]) == "p1 wall full @(31,29) = 1.000", GA.term_txt(cT.terms[1]))
  TMAP[29 * 256 + 31] = C.T_HALFBUILD
  check("a damaged wall blocks 0.5 (DECOY_GETAWAY_WALL_DAMAGED)",
        (GA.block(wa, wa.pills[1], 31, 30)) == 0.5, "?")
  TMAP[29 * 256 + 31] = C.T_FOREST
  check("a tree is not cover: the shell flies over it (open)",
        (select(2, GA.block(wa, wa.pills[1], 31, 30))) == "open", "?")
  TMAP[29 * 256 + 31] = nil
  local ours = { mx = 31, my = 29, owner = "friendly", health = 12 }
  wa.pills[3] = ours
  wa.pill_at = { [29 * 256 + 31] = { { pill = ours } } }
  local b3, w3, _, _, hp3 = GA.block(wa, wa.pills[1], 31, 30)
  check("our pill in the way blocks health / PILLS_MAX_HEALTH (12/15 = 0.8)",
        near(b3, 12 / C.PILLS_MAX_HEALTH) and w3 == "pill" and hp3 == 12, tostring(b3))
  ours.owner = "hostile"
  check("an enemy pill in the way is not a blocker (0)",
        (GA.block(wa, wa.pills[1], 31, 30)) == 0, "?")
  wa.pills[3], wa.pill_at = nil, nil
  check("out of range is 1.0 with no blocker needed",
        (GA.block(wa, wa.pills[1], 30, 33)) == 1.0
        and select(2, GA.block(wa, wa.pills[1], 30, 33)) == "range", "?")
  -- THE SIGNATURES (PR #510 review item 7): M.signature and
  -- M.watch_signature are flat lists of numbers now, compared with
  -- M.sig_same.  Each change below must read as a change (it did with the
  -- old strings), and nothing changed must read as the same.
  ;(function()
  local hold_pill = { mx = 33, my = 34, owner = "friendly", health = 9 }
  local ws = { pills = {
    [1] = { mx = 30, my = 24, owner = "hostile", health = 15 },
    [2] = { mx = 37, my = 30, owner = "hostile", health = 15 },
    [5] = hold_pill,
  }, pill_at = { [34 * 256 + 33] = { { pill = hold_pill } } } }
  local hs = { mx = 30, my = 30 }
  local gs = { alive = {}, path = { { mx = 31, my = 30,
    terms = { { sx = 31, sy = 29 }, { sx = 33, sy = 34 }, {} } } },
    watch = { { id = 9, sx = 32, sy = 28 }, { id = 10, sx = 33, sy = 34 } } }
  TMAP[29 * 256 + 31] = C.T_BUILDING
  TMAP[28 * 256 + 32] = C.T_BUILDING
  local saved_wb = C.DECOY_GETAWAY_WATCH_BLOCKED
  C.DECOY_GETAWAY_WATCH_BLOCKED = true
  local base = GA.signature(ws, hs, gs, 30, 30, 100)
  local wbase = GA.watch_signature(ws, gs)
  local scratch, wscratch = {}, {}
  local function sig(tx, ty) return GA.signature(ws, hs, gs, tx or 30, ty or 30, 100, scratch) end
  local function wsig() return GA.watch_signature(ws, gs, wscratch) end
  check("signature: 2 ids, 2 shield squares (the term with no square adds none)",
        base.n == 3 + 2 + 2 * 5 and base[3] == 2 and base[4] == 1 and base[5] == 2,
        tostring(base.n))
  check("signature: nothing changed reads the same",
        GA.sig_same(sig(), base) and GA.sig_same(wsig(), wbase), "?")
  check("signature: the tank moved reads as a change",
        not GA.sig_same(sig(31, 30), base) and not GA.sig_same(sig(30, 31), base), "?")
  TMAP[29 * 256 + 31] = C.T_HALFBUILD
  check("signature: a shield wall changed terrain reads as a change",
        not GA.sig_same(sig(), base), "?")
  TMAP[29 * 256 + 31] = C.T_BUILDING
  TMAP[28 * 256 + 32] = C.T_HALFBUILD
  check("watch signature: a watched wall changed terrain reads as a change",
        not GA.sig_same(wsig(), wbase) and GA.sig_same(sig(), base), "?")
  TMAP[28 * 256 + 32] = C.T_BUILDING
  hold_pill.health = 8
  check("signature: the health of a pill on a shield square changed reads as a change",
        not GA.sig_same(sig(), base) and not GA.sig_same(wsig(), wbase), "?")
  hold_pill.health = 9
  hold_pill.owner = "allied"
  check("signature: the owner of a pill on a shield square changed reads as a change",
        not GA.sig_same(sig(), base) and not GA.sig_same(wsig(), wbase), "?")
  hold_pill.owner = "friendly"
  hold_pill.health = 0
  check("signature: a pill on a shield square died reads as a change (no live pill now)",
        not GA.sig_same(sig(), base) and not GA.sig_same(wsig(), wbase), "?")
  hold_pill.health = 9
  ws.pills[2].health = 0
  check("signature: a counted pill died reads as a change",
        not GA.sig_same(sig(), base) and GA.sig_same(wsig(), wbase), "?")
  ws.pills[2].health = 15
  check("signature: all put back reads the same again (scratch reused)",
        GA.sig_same(sig(), base) and GA.sig_same(wsig(), wbase), "?")
  -- A longer fill then a shorter one into the same table: the old entries
  -- past .n are not read.
  local long = GA.signature(ws, hs, gs, 30, 30, 100, {})
  local path0 = gs.path
  gs.path = nil
  local short = GA.signature(ws, hs, gs, 30, 30, 100, long)
  check("signature: a shorter fill into a used table compares by .n",
        short == long and short.n == 5 and not GA.sig_same(short, base)
        and GA.sig_same(short, GA.signature(ws, hs, gs, 30, 30, 100)), tostring(short.n))
  gs.path = path0
  -- The id count keeps a list of ids from reading as a shield square.
  check("signature: the same numbers in another layout differ",
        not GA.sig_same({ n = 3, 1, 2, 0 }, { n = 3, 1, 2, 1 }), "?")
  C.DECOY_GETAWAY_WATCH_BLOCKED = false
  check("watch signature: watch off is empty, and the same as an empty watch",
        wsig().n == 0 and GA.sig_same(GA.watch_signature(ws, { watch = {} }), wsig()), "?")
  check("signature: nil stored signature reads as a change",
        not GA.sig_same(sig(), nil), "?")
  C.DECOY_GETAWAY_WATCH_BLOCKED = saved_wb
  TMAP[29 * 256 + 31], TMAP[28 * 256 + 32] = nil, nil
  end)()
  -- A FAILED TRACE (the C call raises, or gives nothing) is not a short
  -- shell: block 0, "error" (no cover).  goals.sea_shot_reaches says so in a
  -- 4th value; a shell that really runs out still gives nil there.
  ;(function()
  local sim0 = cpf.simulate_shot
  local G, UT0 = require("goals"), require("util")
  cpf.simulate_shot = function() error("simulate_shot failed") end
  local be, we = GA.block(wa, wa.pills[1], 31, 30)
  local r4 = select(4, G.sea_shot_reaches(wa, UT0.m2w(30), UT0.m2w(24), 31, 30))
  cpf.simulate_shot = function() return nil end
  local bn, wn0 = GA.block(wa, wa.pills[1], 31, 30)
  cpf.simulate_shot = function() return { { mx = 30, my = 24 }, { mx = 30, my = 25 } } end
  local bs, ws = GA.block(wa, wa.pills[1], 31, 30)
  local s4 = select(4, G.sea_shot_reaches(wa, UT0.m2w(30), UT0.m2w(24), 31, 30))
  cpf.simulate_shot = sim0
  check("a trace that raises: block 0, error (not 1.0 short); sea_shot_reaches 4th value true",
        be == 0 and we == "error" and r4 == true, tostring(be) .. " " .. tostring(we))
  check("a trace that gives nothing: block 0, error", bn == 0 and wn0 == "error",
        tostring(bn) .. " " .. tostring(wn0))
  check("a shell that really runs out is still 1.0 short, 4th value nil",
        bs == 1.0 and ws == "short" and s4 == nil, tostring(bs) .. " " .. tostring(ws))
  check("the error term reads 'trace error'",
        GA.term_txt({ id = 1, b = 0, why = "error" }) == "p1 trace error = 0.000",
        GA.term_txt({ id = 1, b = 0, why = "error" }))
  end)()

  -- 2. NO BLOCKER ANYWHERE: a pill right beside the square, open grass, so
  -- every square within 5 steps is in range and open.
  local wn = { pills = { [1] = { mx = 30, my = 29, owner = "hostile", health = 15 } } }
  local pn = GA.search(wn, GA.pill_set(wn, 30, 30), 30, 30, 5, false)
  check("no blocker anywhere: no chain", pn == nil, pstr(pn))
  check("no counted pill: no P, no chain",
        #GA.pill_set({ pills = {} }, 30, 30) == 0, "?")

  -- 3. THE CHAIN SCORE (C2) on made-up safety values: GA.block is replaced
  -- by a table of square -> block, and P has one pill, so safety = block.
  local SAFE = {}
  GA.block = function(world, p, mx, my)
    local v = SAFE[my * 256 + mx]
    if v then return v, "wall", mx, my - 1 end
    return 0, "open"
  end
  local P1 = { { id = 1, pill = { mx = 0, my = 0 } } }
  local wg = { pills = {} }
  local function S(list) SAFE = {}; for _, e in ipairs(list) do SAFE[e[2] * 256 + e[1]] = e[3] end end
  -- a longer chain beats a shorter weaker one: east 3 x 0.5 = 0.5+0.5+2x0.5
  -- = 2.0 against west 1 x 0.5 = 2x0.5 = 1.0.
  S({ { 49, 50, 0.5 }, { 51, 50, 0.5 }, { 52, 50, 0.5 }, { 53, 50, 0.5 } })
  local p3, s3 = GA.search(wg, P1, 50, 50, 5, false)
  check("a longer chain beats a shorter weaker one (2.0 vs 1.0)",
        pstr(p3) == "51,50 52,50 53,50" and near(s3, 2.0), pstr(p3) .. " " .. tostring(s3))
  -- one fully safe square west (2x1.0 = 2.0) against five 0.4 squares east
  -- (4x0.4 + 2x0.4 = 2.4): the long one wins ...
  S({ { 49, 50, 1.0 }, { 51, 50, 0.4 }, { 52, 50, 0.4 }, { 53, 50, 0.4 },
      { 54, 50, 0.4 }, { 55, 50, 0.4 } })
  local p4, s4 = GA.search(wg, P1, 50, 50, 5, false)
  check("C2: five 0.4 squares (2.4) beat one safe square (2.0)",
        pstr(p4) == "51,50 52,50 53,50 54,50 55,50" and near(s4, 2.4),
        pstr(p4) .. " " .. tostring(s4))
  check("the score written out is the one the code adds up",
        GA.score_terms(p4) == "0.400 + 0.400 + 0.400 + 0.400 + 2x0.400", GA.score_terms(p4))
  -- ... and five 0.3 squares (4x0.3 + 2x0.3 = 1.8) lose to it.
  S({ { 49, 50, 1.0 }, { 51, 50, 0.3 }, { 52, 50, 0.3 }, { 53, 50, 0.3 },
      { 54, 50, 0.3 }, { 55, 50, 0.3 } })
  local p5, s5 = GA.search(wg, P1, 50, 50, 5, false)
  check("C2: one safe square (2.0) beats five 0.3 squares (1.8)",
        pstr(p5) == "49,50" and near(s5, 2.0), pstr(p5) .. " " .. tostring(s5))
  -- The last square counts twice, so a weak last square is left off:
  -- 1.0 + 2x1.0 = 3.0 beats 1.0 + 1.0 + 2x0.1 = 2.2.
  S({ { 51, 50, 1.0 }, { 52, 50, 1.0 }, { 53, 50, 0.1 } })
  local p6, s6 = GA.search(wg, P1, 50, 50, 5, false)
  check("a weak last square is left off (3.0 beats 2.2)",
        pstr(p6) == "51,50 52,50" and near(s6, 3.0), pstr(p6) .. " " .. tostring(s6))
  -- 4. THE CAP: eight safe squares in a line north, the chain stops at 5.
  S({ { 50, 49, 1 }, { 50, 48, 1 }, { 50, 47, 1 }, { 50, 46, 1 },
      { 50, 45, 1 }, { 50, 44, 1 }, { 50, 43, 1 }, { 50, 42, 1 } })
  local p7, s7 = GA.search(wg, P1, 50, 50, 5, false)
  check("the chain is capped at 5 squares (1+1+1+1+2x1 = 6)",
        #p7 == 5 and pstr(p7) == "50,49 50,48 50,47 50,46 50,45" and near(s7, 6.0),
        pstr(p7))
  -- 5. NO CORNER CUT: the only getaway square is diagonal (51,49); a wall
  -- on either square beside the step refuses it.
  S({ { 51, 49, 1.0 } })
  TMAP[49 * 256 + 50] = C.T_BUILDING
  check("a diagonal step past a wall corner is refused",
        GA.search(wg, P1, 50, 50, 5, false) == nil, "?")
  TMAP[49 * 256 + 50] = nil
  TMAP[50 * 256 + 51] = C.T_HALFBUILD
  check("... on either side", GA.search(wg, P1, 50, 50, 5, false) == nil, "?")
  TMAP[50 * 256 + 51] = nil
  check("with both sides drivable the diagonal step is fine",
        pstr((GA.search(wg, P1, 50, 50, 5, false))) == "51,49", "?")
  -- Not drivable: a mine, deep sea without a boat.
  TMAP[49 * 256 + 51] = C.T_GRASS + 0x40
  check("a known mine is not drivable", GA.search(wg, P1, 50, 50, 5, false) == nil, "?")
  TMAP[49 * 256 + 51] = C.T_DEEPSEA
  check("deep sea is not drivable without a boat",
        GA.search(wg, P1, 50, 50, 5, false) == nil, "?")
  check("... and is in a boat", GA.search(wg, P1, 50, 50, 5, true) ~= nil, "?")
  TMAP[49 * 256 + 51] = nil
  -- 6. THE SAME RESULT EVERY TIME, and a tie goes to the lower first key:
  -- one 1.0 square north (50,49) and one south (50,51), two apart, so no
  -- chain joins them; north has the lower key.
  S({ { 50, 49, 1.0 }, { 50, 51, 1.0 } })
  local a1 = pstr((GA.search(wg, P1, 50, 50, 5, false)))
  local a2 = pstr((GA.search(wg, P1, 50, 50, 5, false)))
  check("a tie goes to the lower first-square key, the same twice",
        a1 == "50,49" and a2 == a1, a1 .. " / " .. a2)
  -- A tie in score goes to the SHORTER chain: 2x1.0 = 2.0 south against
  -- 0.5 + 0.5 + 2x0.5 = 2.0 north.  South (50,51) has the higher key, so
  -- only the length rule picks it.
  S({ { 50, 51, 1.0 }, { 50, 49, 0.5 }, { 50, 48, 0.5 }, { 50, 47, 0.5 } })
  local pt = GA.search(wg, P1, 50, 50, 5, false)
  check("a tie in score goes to the shorter chain", pstr(pt) == "50,51", pstr(pt))

  -- 6b. OUTWARD ONLY.  Every step goes one ring further from the start.
  -- Two 1.0 squares side by side on ring 1: a chain (51,50) -> (51,49)
  -- would score 1 + 2x1 = 3, but that step is sideways (ring 1 to ring 1),
  -- so the best is one square, 2x1 = 2, and the tie goes to the lower key.
  S({ { 51, 50, 1.0 }, { 51, 49, 1.0 } })
  local po, so = GA.search(wg, P1, 50, 50, 5, false)
  check("a sideways step (same ring) is refused",
        pstr(po) == "51,49" and near(so, 2.0), pstr(po) .. " " .. tostring(so))
  -- A backward step: (50,49) -> (50,48) -> (49,49) would be 1 + 1 + 2x1 = 4,
  -- but (49,49) is back on ring 1.  Outward only, the best is 1 + 2x1 = 3,
  -- and two ways reach (50,48): from (49,49) and from (50,49).  The DP keeps
  -- the lower first key, (49,49).
  S({ { 50, 49, 1.0 }, { 50, 48, 1.0 }, { 49, 49, 1.0 } })
  local pb, sb = GA.search(wg, P1, 50, 50, 5, false)
  check("a backward step (ring 2 to ring 1) is refused",
        #pb == 2 and near(sb, 3.0), pstr(pb) .. " " .. tostring(sb))
  check("two ways to one square: the DP keeps the lower first key",
        pstr(pb) == "49,49 50,48", pstr(pb))
  -- Only reached squares are worked out: open grass all round costs ring 1.
  GA.block = saved.block
  local wo = { pills = { [1] = { mx = 30, my = 29, owner = "hostile", health = 15 } } }
  local _, _, cto = GA.search(wo, GA.pill_set(wo, 30, 30), 30, 30, 5, false)
  check("an open field is worked out on ring 1 only (8 squares)", #cto.list == 8,
        tostring(#cto.list))
  GA.block = function(world, p, mx, my)
    local v = SAFE[my * 256 + mx]
    if v then return v, "wall", mx, my - 1 end
    return 0, "open"
  end

  -- 6c. CLOSENESS.  tile(t) = safety(t) + DECOY_GETAWAY_PROX_WEIGHT * prox,
  -- prox = max(0, 1 - d / PILL_FIRE_RANGE), d = distance to the nearest pill.
  check("closeness knob: 0.5 live, 0 in keel",
        C.DECOY_GETAWAY_PROX_WEIGHT == 0.5 and C.PRESETS.keel.DECOY_GETAWAY_PROX_WEIGHT == 0, "?")
  local PP = { { id = 1, pill = { mx = 40, my = 50 } } }
  -- Andrew's path A: t1 safety 0.5 at d = 3, t2 safety 1.0 at d = 4.
  -- (0.5 + 0.5x0.625) + 2x(1.0 + 0.5x0.5) = 0.8125 + 2.5 = 3.3125.
  S({ { 43, 50, 0.5 }, { 44, 50, 1.0 } })
  local pA, sA = GA.search(wg, PP, 42, 50, 5, false)
  check("Andrew's path A scores (0.5+0.3125) + 2x(1.0+0.25) = 3.3125",
        pstr(pA) == "43,50 44,50" and near(sA, 3.3125), pstr(pA) .. " " .. tostring(sA))
  check("the score written out uses the tile values",
        GA.score_terms(pA) == "0.812 + 2x1.250", GA.score_terms(pA))
  check("the panel shows d, prox and weight x prox",
        GA.prox_txt(pA[1]) == "prox: d=3.00, max(0, 1 - 3.00/8) = 0.625, x0.5 = 0.312"
        and GA.tile_txt(pA[1]) == "tile = 0.500 + 0.312 = 0.812",
        GA.prox_txt(pA[1]) .. " | " .. GA.tile_txt(pA[1]))
  -- Path B's squares: d = 6 gives 0.5x0.25 = 0.125; d = 8 or more gives 0.
  -- B = (0.5 + 0.125) + 2x(1.0 + 0) = 2.625 < 3.3125, so A wins.  (Its two
  -- squares cannot be neighbours on the map -- one step moves d by 1.41 at
  -- most -- so each one is checked on its own.)
  S({ { 46, 50, 0.5 } })
  local _, s6 = GA.search(wg, PP, 45, 50, 5, false)
  check("d = 6: tile 0.5 + 0.125, one square scores 2x0.625 = 1.25", near(s6, 1.25), tostring(s6))
  S({ { 48, 50, 1.0 } })
  local _, s8 = GA.search(wg, PP, 47, 50, 5, false)
  check("d = 8: no closeness, one square scores 2x1.0 = 2.0", near(s8, 2.0), tostring(s8))
  check("Andrew's example: A 3.3125 beats B (0.5+0.125) + 2x(1.0+0) = 2.625",
        sA > (0.5 + 0.125) + 2 * (1.0 + 0) + 0.5, "?")
  -- Head to head from one start (44,50), pill (40,50).  West: (43,50) 0.5
  -- d=3, (42,50) 1.0 d=2.  North-east: (44,49) 0.5 d=4.12, (45,48) 1.0 d=5.39.
  -- Weight 0: both 0.5 + 2x1.0 = 2.5, and north-east wins on its lower first
  -- key.  Weight 0.5: west is (0.5+0.3125) + 2x(1.0+0.375) = 3.5625, north-
  -- east about 3.069, so the square closer to the pill wins.
  S({ { 43, 50, 0.5 }, { 42, 50, 1.0 }, { 44, 49, 0.5 }, { 45, 48, 1.0 } })
  C.DECOY_GETAWAY_PROX_WEIGHT = 0
  local ph0, sh0 = GA.search(wg, PP, 44, 50, 5, false)
  check("weight 0: the two paths tie at 2.5, the lower first key wins",
        pstr(ph0) == "44,49 45,48" and near(sh0, 2.5), pstr(ph0) .. " " .. tostring(sh0))
  C.DECOY_GETAWAY_PROX_WEIGHT = 0.5
  local ph1, sh1 = GA.search(wg, PP, 44, 50, 5, false)
  check("weight 0.5: the path nearer the pill wins (3.5625)",
        pstr(ph1) == "43,50 42,50" and near(sh1, 3.5625), pstr(ph1) .. " " .. tostring(sh1))
  -- Closeness never makes an open square usable: the pill's own neighbour
  -- is open, so it is not a getaway square however close it is.
  S({})
  check("an open square next to the pill is still not a getaway square",
        GA.search(wg, PP, 42, 50, 5, false) == nil, "?")

  -- 7. THE HOLD, ONE HIT ONE STEP.  dbot's decoy square is (22,24) beside
  -- pill 5 (20,20).  A chain of three 1.0 squares runs south: (22,25)
  -- (22,26) (22,27).  Closeness is off here so the scores stay whole.  The
  -- blocker step is off through section 11 (open grass: it would step on
  -- every square); section 12 tests it.
  C.DECOY_GETAWAY_PROX_WEIGHT = 0
  C.DECOY_GETAWAY_BLOCKER_STEP = false
  _G.KEY_TURNLEFT, _G.KEY_TURNRIGHT, _G.KEY_FASTER = 0x04, 0x08, 0x10
  S({ { 22, 25, 1.0 }, { 22, 26, 1.0 }, { 22, 27, 1.0 } })
  local d = dbot(); arrive(d, 200)
  d.inf.direction = 64                         -- facing east
  lock(d, 201)
  local h = d.st.orders.held
  check("the scan runs as the decoy starts: chain of 3, score 1+1+2x1 = 4",
        h.ga and pstr(h.ga.path) == "22,25 22,26 22,27" and near(h.ga.score, 4.0)
        and h.ga.phase == "wait" and h.ga.used == 0, h.ga and pstr(h.ga.path))
  check("before the hit the hold goal stays on the decoy square",
        d.st.goal.kind == "goto_tile" and d.st.goal.mx == 22 and d.st.goal.my == 24
        and ORD.hold_parked(d.st, d.inf) == true, tostring(d.st.goal.mx))
  local k1, t1 = ORD.decoy_keys(d.st, d.inf, 0x11, 0x04)
  check("it turns to face the first square (south, from east: turn right), no throttle",
        k1 == 0x01 + 0x08 and t1 == 0, string.format("%x %x", k1, t1))
  d.inf.direction = 128
  local k2 = ORD.decoy_keys(d.st, d.inf, 0x05, 0)
  check("facing it: no turn key (and the other turn keys are cleared)", k2 == 0x01,
        string.format("%x", k2))
  d.st.goal = { kind = "attack_tank", target_id = 7, mx = 25, my = 26 }
  lock(d, 202)
  check("a fight in range still wins before the hit", d.st.goal.kind == "attack_tank", "?")
  check("and a fight aims on its own: no getaway turn",
        ORD.decoy_keys(d.st, d.inf, 0x05, 0) == 0x05, "?")
  d.st.goal = ORD.decoy_goal(h)
  -- HIT 1 on the decoy square.
  d.inf.armour = 35
  lock(d, 204)
  check("one armour loss: it moves, the goal is square 1",
        h.ga.phase == "move" and d.st.goal.mx == 22 and d.st.goal.my == 25
        and d.st.goal._getaway == true, tostring(h.ga.phase))
  check("moving is not parked: the throttle is left alone",
        ORD.hold_parked(d.st, d.inf) == false and ORD.decoy_keys(d.st, d.inf, 0x11, 0) == 0x11, "?")
  d.st.goal = { kind = "attack_tank", target_id = 7, mx = 23, my = 24 }
  lock(d, 205)
  check("moving: it never leaves the chain to fight",
        d.st.goal.kind == "goto_tile" and d.st.goal.my == 25, tostring(d.st.goal.kind))
  -- A hit ON THE WAY does not count.
  d.inf.armour = 30
  lock(d, 206)
  check("a hit on the way is not counted: still moving to square 1",
        h.ga.phase == "move" and d.st.goal.my == 25 and h.ga.hits == 1, tostring(h.ga.hits))
  d.inf.tankx, d.inf.tanky = 22 * 256 + 128, 25 * 256 + 128
  lock(d, 210)
  check("on square 1: it parks there (one hit, one step)",
        h.ga.phase == "wait" and h.ga.used == 1 and d.st.goal.mx == 22 and d.st.goal.my == 25
        and ORD.hold_parked(d.st, d.inf) == true, tostring(h.ga.phase) .. " " .. tostring(d.st.goal.my))
  check("the armour on arrival is the new baseline", h.ga.arm == 30 and h.ga.hits == 0,
        tostring(h.ga.arm))
  -- The overlay, drawn into a recorder: the header says the step, and each
  -- chain square's panel carries the pill terms, the closeness and the tile.
  -- draw_rec(only): only = one overlay id (nil = all six on).  Every call
  -- is recorded with the overlay id it was drawn under.
  local function draw_rec(only)
    local r = { text = {}, detail = {}, circle = 0, line = 0, rect = 0, ids = {}, lines = {} }
    local function seen(id) r.ids[id] = (r.ids[id] or 0) + 1 end
    local V = {
      is_on  = function(id)
        if only then return id == only end
        for _, x in ipairs(GA.VIZ_IDS) do if x == id then return true end end
        return false
      end,
      rect   = function(id) seen(id); r.rect = r.rect + 1 end,
      line   = function(id, x1, y1, x2, y2) seen(id); r.line = r.line + 1
                 r.lines[#r.lines + 1] = { x1, y1, x2, y2 } end,
      circle = function(id) seen(id); r.circle = r.circle + 1 end,
      text   = function(id, x, y, t) seen(id); r.text[#r.text + 1] = t end,
      detail = function(did, kind, g, label, lines) r.detail[#r.detail + 1] = { label, lines } end,
    }
    ORD.draw_getaway(V, d.st)
    return r
  end
  local function has(list, pat)
    for _, t in ipairs(list) do if t:find(pat, 1, true) then return true end end
    return false
  end
  -- The opt/ (production) copy has every viz call stripped, so it draws
  -- nothing; the overlay checks run on the source copy only.
  local gsrc = debug.getinfo(GA.draw, "S").source:gsub("^@", "")
  local gf = io.open(gsrc, "rb")
  local drawn = gf and gf:read("*a"):find("viz.text(ID", 1, true) ~= nil
  if gf then gf:close() end
  if not drawn then print("  skip overlay checks: stripped copy (" .. gsrc .. ")") end
  local r1 = drawn and draw_rec()
  if drawn then
  check("overlay header: on square #1, waiting for hit 1, then the score line",
        has(r1.text, "GETAWAY step 1/3 on square #1, waiting for hit 1 of 1")
        and has(r1.text, "score = 1.000 + 1.000 + 2x1.000 = 4.000")
        and has(r1.text, "P=1 tiles="),
        table.concat(r1.text, " | "))
  -- An overlay text is cut at OVERLAY_TEXT_MAX (128) bytes by the host.
  local longest = 0
  for _, t in ipairs(r1.text) do if #t > longest then longest = #t end end
  check("overlay: every text fits in 127 bytes", longest <= 127, tostring(longest))
  check("overlay: one panel per chain square, numbered from the decoy square",
        #r1.detail == 3 and r1.detail[2][1] == "GETAWAY #2 (22,26)", tostring(#r1.detail))
  check("overlay panel: pill term, closeness term and tile value",
        #r1.detail[2][2] == 4 and r1.detail[2][2][2]:find("^p5 ") ~= nil
        and r1.detail[2][2][3]:find("^prox: d=") ~= nil
        and r1.detail[2][2][4] == "tile = 1.000 + 0.000 = 1.000",
        table.concat(r1.detail[2][2], " | "))
  check("overlay: the pill in P is marked", r1.circle == 1 and has(r1.text, "P p5"), tostring(r1.circle))
  -- SIX OVERLAYS (category Decoy): each one draws only under its own id,
  -- and the six together draw exactly the sum of the six alone.
  ;(function()  -- own function: main is at the 200-local cap
  -- The blocker step is off in this rig; on here so its line is drawn.
  local keep_blk = C.DECOY_GETAWAY_BLOCKER_STEP
  C.DECOY_GETAWAY_BLOCKER_STEP = true
  local r1 = draw_rec()
  check("overlay: six decoy ids", #GA.VIZ_IDS == 6, tostring(#GA.VIZ_IDS))
  local sum_t, sum_l, sum_r, sum_c, sum_d = 0, 0, 0, 0, 0
  local alone = {}
  for _, id in ipairs(GA.VIZ_IDS) do
    local ra = draw_rec(id)
    alone[id] = ra
    local only_own = true
    for k in pairs(ra.ids) do if k ~= id then only_own = false end end
    check("overlay " .. id .. " alone: draws something, only under its own id",
          only_own and (ra.ids[id] or 0) > 0, tostring(ra.ids[id]))
    sum_t, sum_l, sum_r = sum_t + #ra.text, sum_l + ra.line, sum_r + ra.rect
    sum_c, sum_d = sum_c + ra.circle, sum_d + #ra.detail
  end
  check("overlay: all six on = the sum of the six alone",
        #r1.text == sum_t and r1.line == sum_l and r1.rect == sum_r
        and r1.circle == sum_c and #r1.detail == sum_d,
        string.format("%d/%d %d/%d %d/%d", #r1.text, sum_t, r1.line, sum_l, r1.rect, sum_r))
  local ch = alone.decoy_chain
  check("Decoy: chain: numbered squares, the park square, 'scan from', no score",
        has(ch.text, "#1 hit park") and has(ch.text, "#2") and has(ch.text, "scan from")
        and not has(ch.text, "score =") and not has(ch.text, "GETAWAY step"),
        table.concat(ch.text, " | "))
  local tm = alone.decoy_score_terms
  check("Decoy: score terms: the score line and one panel per chain square",
        has(tm.text, "score = 1.000 + 1.000 + 2x1.000 = 4.000") and #tm.detail == 3
        and has(tm.text, "tile = 1.000 + 0.000 = 1.000") and has(tm.text, "prox: d=")
        and has(tm.text, "x2 (last)"), table.concat(tm.text, " | "))
  local pl = alone.decoy_pill_lines
  check("Decoy: pill lines: the pill and one line per chain square",
        pl.circle == 1 and has(pl.text, "P p5") and pl.line == 3, tostring(pl.line))
  local st = alone.decoy_status
  check("Decoy: status header: the order, the step, the scan cost",
        has(st.text, "ORDER decoy (") and has(st.text, "GETAWAY step 1/3 on square #1")
        and has(st.text, "P=1 tiles=") and #st.text == 3, table.concat(st.text, " | "))
  local bl = alone.decoy_blocker_count
  check("Decoy: blocker count: the count's state line",
        has(bl.text, "| steps by: hit"), table.concat(bl.text, " | "))
  local cl = alone.decoy_scan_cells
  check("Decoy: scan cells: one text per worked-out square",
        #cl.text == #d.st.orders.held.ga.viz.cells and not has(cl.text, "score ="),
        tostring(#cl.text))
  C.DECOY_GETAWAY_BLOCKER_STEP = keep_blk
  end)()
  end
  d.inf.direction = 64
  check("parked on square 1 it turns to face square 2 (south)",
        ORD.decoy_keys(d.st, d.inf, 0x11, 0) == 0x01 + 0x08, "?")
  d.inf.direction = 128
  lock(d, 212); lock(d, 230)
  check("no new hit: it stays on square 1",
        h.ga.phase == "wait" and d.st.goal.my == 25, tostring(h.ga.phase))
  -- HIT 2, after arrival: one more square.
  d.inf.armour = 25
  lock(d, 232)
  check("a new hit after arrival: it moves to square 2",
        h.ga.phase == "move" and d.st.goal.my == 26, tostring(d.st.goal.my))
  if drawn then
    check("overlay header while moving: moving to square #2",
          has(draw_rec().text, "moving to square #2"), "?")
    ;(function()
    local mv = draw_rec("decoy_chain")
    local tl = mv.lines[#mv.lines]
    check("Decoy: chain while moving: 'MOVING to (22,26)' and a line from the tank to it",
          has(mv.text, "MOVING to (22,26)") and not has(mv.text, "park")
          and tl and tl[1] == d.inf.tankx / 256 and tl[2] == d.inf.tanky / 256
          and tl[3] == 22.5 and tl[4] == 26.5, table.concat(mv.text, " | "))
    end)()
  end
  d.inf.tanky = 26 * 256 + 128; lock(d, 238)
  check("on square 2: parked, waiting", h.ga.phase == "wait" and h.ga.used == 2
        and d.st.goal.my == 26, tostring(h.ga.phase))
  d.inf.armour = 20; lock(d, 240)
  d.inf.tanky = 27 * 256 + 128; lock(d, 246)
  check("at the end of the chain: done, parked on the last square",
        h.ga.phase == "done" and h.ga.used == 3 and d.st.goal.mx == 22 and d.st.goal.my == 27
        and ORD.hold_parked(d.st, d.inf) == true, tostring(h.ga.phase))
  d.inf.armour = 15; lock(d, 248)
  check("a hit at the end changes nothing", h.ga.phase == "done" and d.st.goal.my == 27, "?")
  check("parked at the end: no throttle, no turn",
        ORD.decoy_keys(d.st, d.inf, 0x11, 0) == 0x01, "?")
  d.st.goal = { kind = "attack_tank", target_id = 7, mx = 23, my = 30 }
  check("parked at the end: a fight in range of the tank is allowed again",
        lock(d, 249) and d.st.goal.kind == "attack_tank", tostring(d.st.goal.kind))
  d.inf.tanky = 30 * 256 + 128
  d.st.goal = { kind = "take_cover", mx = 3, my = 3 }
  lock(d, 250)
  check("pushed off the last square: the hold goal drives back to it",
        d.st.goal.kind == "goto_tile" and d.st.goal.my == 27, tostring(d.st.goal.my))
  d.inf.tanky = 27 * 256 + 128
  -- The hold's endings at the end of the chain.
  ORD.update(d.st, d.w, d.inf, 200 + HOLD - 1)
  check("the hold stands at the chain's end until the clock", d.st.orders.held ~= nil, "ended")
  ORD.update(d.st, d.w, d.inf, 200 + HOLD)
  check("the 10 s clock ends it at the chain's end", d.st.orders.held == nil, "held")
  local function at_end()
    local b = dbot(); arrive(b, 200); b.inf.direction = 128
    lock(b, 201)
    local arm = b.inf.armour
    for i, y in ipairs({ 25, 26, 27 }) do
      arm = arm - 5; b.inf.armour = arm; lock(b, 200 + 10 * i)
      b.inf.tanky = y * 256 + 128; lock(b, 205 + 10 * i)
    end
    return b
  end
  local e = at_end()
  check("at_end rig is parked at the end", e.st.orders.held.ga.phase == "done", "?")
  e.inf.events = { ping(1, 0, 23, 27) }
  ORD.on_events(e.st, e.w, e.inf, 300)
  e.inf.events = {}
  check("a caution beside the tank at the chain's end releases it",
        e.st.orders.held == nil, "held")
  e = at_end()
  e.w.pills[5].health = 0
  check("pills down ends it at the chain's end",
        lock(e, 300) == false and e.st.orders.held == nil, "held")
  e = at_end()
  ORD.on_chat(e.st, e.w, e.inf, 0, "cancel", 300, true, false)
  check("cancel ends it at the chain's end", e.st.orders.held == nil, "held")
  e = at_end()
  ORD.on_death(e.st, e.inf)
  check("death ends it at the chain's end", e.st.orders.held == nil, "held")

  -- 7b. A RESCAN WHILE PARKED ON A CHAIN SQUARE runs from that square with
  -- the steps that are left.  Parked on (22,25) after one step; a longer
  -- chain south appears and a new pill counts (the change).  The fresh scan
  -- from (22,25) has 5 - 1 = 4 steps: (22,26) .. (22,29).
  d = dbot(); arrive(d, 200); lock(d, 201)
  h = d.st.orders.held
  d.inf.armour = 35; lock(d, 202)
  d.inf.tanky = 25 * 256 + 128; lock(d, 204)
  check("rescan rig: parked on square 1", h.ga.phase == "wait" and h.ga.used == 1, "?")
  S({ { 22, 25, 1.0 }, { 22, 26, 1.0 }, { 22, 27, 1.0 }, { 22, 28, 1.0 },
      { 22, 29, 1.0 }, { 22, 30, 1.0 }, { 22, 31, 1.0 } })
  d.w.pills[6] = { mx = 26, my = 24, owner = "hostile", health = 5 }
  lock(d, 240)
  check("no rescan before the check interval", pstr(h.ga.path) == "22,25 22,26 22,27", pstr(h.ga.path))
  lock(d, 260)
  check("the rescan runs from the parked square with the steps left (4)",
        pstr(h.ga.path) == "22,26 22,27 22,28 22,29" and h.ga.viz.sx == 22
        and h.ga.viz.sy == 25 and h.ga.idx == 1 and h.ga.used == 1, pstr(h.ga.path))
  S({ { 22, 25, 1.0 }, { 22, 26, 1.0 }, { 22, 27, 1.0 } })

  -- 8. THE NEXT SQUARE STOPS BEING DRIVABLE while it moves: a fresh scan
  -- from where the tank is with the steps that are left; no chain = park.
  d = dbot(); arrive(d, 200); lock(d, 201)
  h = d.st.orders.held
  d.inf.armour = 35; lock(d, 202)
  d.inf.tanky = 25 * 256 + 128; lock(d, 203)
  d.inf.armour = 30; lock(d, 204)
  check("walled rig: moving to square 2", h.ga.phase == "move" and d.st.goal.my == 26, "?")
  TMAP[26 * 256 + 22] = C.T_BUILDING
  lock(d, 205)
  check("next square walled: fresh scan finds nothing, parks where it is",
        h.ga.phase == "done" and h.ga.park_mx == 22 and h.ga.park_my == 25
        and d.st.goal.my == 25, tostring(h.ga.phase))
  TMAP[26 * 256 + 22] = nil

  ;(function() -- own function: the main chunk is at its 200-local limit
  -- 8b. A HOLD THAT ENDS AFTER A STEP takes its hold goal with it (Sep 26).
  -- After a step the hold goal points at the chain square, not the decoy
  -- square; every hold end must still clear it (attack.clear_attack_goal:
  -- kind "none").  stepped(): parked on square 1 (22,25) after one hit.
  local function stepped()
    local b = dbot(); arrive(b, 200); lock(b, 201)
    b.inf.armour = 35; lock(b, 202)
    b.inf.tanky = 25 * 256 + 128; lock(b, 204)
    return b
  end
  local function cleared(b)
    return b.st.orders.held == nil and b.st.goal and b.st.goal.kind == "none"
  end
  local b = stepped()
  check("stepped rig: parked on square 1, the hold goal on (22,25)",
        b.st.orders.held.ga.phase == "wait" and b.st.goal.kind == "goto_tile"
        and b.st.goal.mx == 22 and b.st.goal.my == 25 and b.st.goal._decoy == true,
        tostring(b.st.goal.kind) .. " " .. tostring(b.st.goal.my))
  check("parked on the chain square: the kept goal has no _getaway mark",
        b.st.goal._getaway == nil, tostring(b.st.goal._getaway))
  check("parked with no _getaway mark: no diagonal drive from the goal",
        ORD.getaway_diagonal(b.st.goal, 21, 24, false, b.w) == nil, "?")
  ORD.update(b.st, b.w, b.inf, 200 + HOLD)
  check("the clock ends it after a step: no hold goal left",
        cleared(b), tostring(b.st.goal and b.st.goal.kind))
  b = stepped()
  ORD.on_chat(b.st, b.w, b.inf, 0, "cancel", 300, true, false)
  check("cancel after a step: no hold goal left",
        cleared(b), tostring(b.st.goal and b.st.goal.kind))
  b = stepped()
  b.w.pills[5].health = 0
  check("pills down after a step: no hold goal left",
        lock(b, 300) == false and cleared(b), tostring(b.st.goal and b.st.goal.kind))
  b = stepped()
  b.inf.events = { ping(1, 0, 23, 25) }
  ORD.on_events(b.st, b.w, b.inf, 300)
  b.inf.events = {}
  check("a caution after a step: no hold goal left",
        cleared(b), tostring(b.st.goal and b.st.goal.kind))
  b = stepped()
  ORD.on_death(b.st, b.inf)
  check("death after a step: no hold goal left",
        cleared(b), tostring(b.st.goal and b.st.goal.kind))
  -- While it drives to square 2 (the goal carries _getaway).
  b = stepped()
  b.inf.armour = 30; lock(b, 206)
  check("moving to square 2: the goal is marked _getaway",
        b.st.orders.held.ga.phase == "move" and b.st.goal.my == 26
        and b.st.goal._getaway == true, tostring(b.st.goal._getaway))
  ORD.on_chat(b.st, b.w, b.inf, 0, "cancel", 300, true, false)
  check("cancel while moving: no hold goal left",
        cleared(b), tostring(b.st.goal and b.st.goal.kind))

  -- 8c. THE MOVE TIMEOUT (Sep 26).  A move that never reaches its square
  -- parks where the tank is after DECOY_GETAWAY_MOVE_TICKS, counted from
  -- when the move began.
  local CAP = C.DECOY_GETAWAY_MOVE_TICKS or 300
  local m = dbot(); arrive(m, 200); lock(m, 201)
  local hm = m.st.orders.held
  m.inf.armour = 35; lock(m, 202)
  check("timeout rig: moving to square 1 from tick 202",
        hm.ga.phase == "move" and hm.ga.move_tick == 202 and m.st.goal.my == 25,
        tostring(hm.ga.phase))
  -- Pushed to (23,25), never on (22,25).
  m.inf.tankx, m.inf.tanky = 23 * 256 + 128, 25 * 256 + 128
  lock(m, 202 + CAP - 1)
  check("one tick before the cap: still moving",
        hm.ga.phase == "move" and m.st.goal.mx == 22 and m.st.goal.my == 25,
        tostring(hm.ga.phase))
  lock(m, 202 + CAP)
  check("at the cap: parked on the tank's square (23,25), one step used",
        hm.ga.phase == "wait" and hm.ga.park_mx == 23 and hm.ga.park_my == 25
        and hm.ga.used == 1 and m.st.goal.kind == "goto_tile"
        and m.st.goal.mx == 23 and m.st.goal.my == 25 and m.st.goal._getaway == nil
        and ORD.hold_parked(m.st, m.inf) == true,
        tostring(hm.ga.phase) .. " " .. tostring(hm.ga.park_mx) .. "," .. tostring(hm.ga.park_my))
  check("at the cap: a fresh scan from (23,25) with the steps left, new baseline",
        pstr(hm.ga.path) == "22,26 22,27" and hm.ga.idx == 1 and hm.ga.viz.sx == 23
        and hm.ga.viz.sy == 25 and hm.ga.viz.steps == 4 and hm.ga.hits == 0
        and hm.ga.arm == 35, pstr(hm.ga.path))
  m.inf.armour = 30; lock(m, 202 + CAP + 5)
  check("after the timeout a later hit counts: it moves on to (22,26)",
        hm.ga.hits == 1 and hm.ga.phase == "move" and m.st.goal.mx == 22
        and m.st.goal.my == 26 and hm.ga.move_tick == 202 + CAP + 5,
        tostring(hm.ga.hits) .. " " .. tostring(hm.ga.phase))
  -- A tank that never left the square it began on: no step used.
  m = dbot(); arrive(m, 200); lock(m, 201)
  hm = m.st.orders.held
  m.inf.armour = 35; lock(m, 202)
  lock(m, 202 + CAP)
  check("never left its square: parked there at the cap, no step used",
        hm.ga.phase == "wait" and hm.ga.used == 0 and hm.ga.park_mx == 22
        and hm.ga.park_my == 24 and pstr(hm.ga.path) == "22,25 22,26 22,27",
        tostring(hm.ga.phase) .. " " .. tostring(hm.ga.used))
  m.inf.armour = 30; lock(m, 202 + CAP + 1)
  check("never left its square: a later hit moves it again",
        hm.ga.phase == "move" and hm.ga.hits == 1 and m.st.goal.my == 25,
        tostring(hm.ga.phase))
  -- No chain from where it stopped: done, parked there.
  m = dbot(); arrive(m, 200); lock(m, 201)
  hm = m.st.orders.held
  m.inf.armour = 35; lock(m, 202)
  m.inf.tankx, m.inf.tanky = 23 * 256 + 128, 25 * 256 + 128
  S({})
  lock(m, 202 + CAP)
  S({ { 22, 25, 1.0 }, { 22, 26, 1.0 }, { 22, 27, 1.0 } })
  check("at the cap with no chain from there: done, parked on (23,25)",
        hm.ga.phase == "done" and hm.ga.park_mx == 23 and hm.ga.park_my == 25
        and m.st.goal.mx == 23 and m.st.goal.my == 25, tostring(hm.ga.phase))
  -- A normal move that arrives is not cut off, and each move has its own
  -- start: arrive one tick before the cap, then a new move later.
  m = dbot(); arrive(m, 200); lock(m, 201)
  hm = m.st.orders.held
  m.inf.armour = 35; lock(m, 202)
  m.inf.tanky = 25 * 256 + 128; lock(m, 202 + CAP - 1)
  check("arrives one tick before the cap: parked on square 1",
        hm.ga.phase == "wait" and hm.ga.used == 1 and hm.ga.park_my == 25, tostring(hm.ga.phase))
  lock(m, 202 + 2 * CAP)
  check("arrived: no timeout later (still parked on square 1)",
        hm.ga.phase == "wait" and hm.ga.used == 1 and hm.ga.park_my == 25
        and m.st.goal.my == 25, tostring(hm.ga.phase))
  m.inf.armour = 30; lock(m, 202 + 2 * CAP + 1)
  lock(m, 202 + 2 * CAP + 2)
  check("a second move counts from its own start, not the first move's",
        hm.ga.phase == "move" and hm.ga.move_tick == 202 + 2 * CAP + 1
        and m.st.goal.my == 26, tostring(hm.ga.phase))
  end)()

  -- 9. NO CHAIN: today's hold, and a hit changes nothing.
  S({})
  d = dbot(); arrive(d, 200); d.inf.direction = 64; lock(d, 201)
  h = d.st.orders.held
  check("no chain: the scan says so", h.ga and h.ga.path == nil, "?")
  d.inf.armour = 30; lock(d, 202)
  check("no chain: a hit changes nothing (parked on the decoy square)",
        h.ga.phase == "wait" and d.st.goal.mx == 22 and d.st.goal.my == 24
        and ORD.hold_parked(d.st, d.inf) == true, tostring(h.ga.phase))
  check("no chain: the keys are today's (no turn, no throttle)",
        ORD.decoy_keys(d.st, d.inf, 0x11, 0) == 0x01, "?")
  -- NO CHAIN, THEN A CHAIN: the hit taken with no way out is spent.  A
  -- chain south appears and a new pill counts (the change); the rescan at
  -- the check interval finds the chain.  It does not move on the old hit:
  -- a new baseline, and the next hit moves it.
  S({ { 22, 25, 1.0 }, { 22, 26, 1.0 }, { 22, 27, 1.0 } })
  d.w.pills[6] = { mx = 26, my = 24, owner = "hostile", health = 5 }
  lock(d, 252)
  check("no chain -> a chain: the old hit is spent, it stays (new baseline, 0 hits)",
        pstr(h.ga.path) == "22,25 22,26 22,27" and h.ga.phase == "wait"
        and h.ga.hits == 0 and h.ga.arm == 30 and d.st.goal.my == 24,
        pstr(h.ga.path) .. " " .. tostring(h.ga.phase) .. " " .. tostring(h.ga.hits))
  d.inf.armour = 25; lock(d, 253)
  check("no chain -> a chain: a fresh hit moves it to square 1",
        h.ga.phase == "move" and d.st.goal.my == 25, tostring(h.ga.phase))
  d.w.pills[6] = nil
  S({})

  ;(function() -- own function: the main chunk is at its 200-local limit
  -- 9b. A WALL BETWEEN A COUNTED PILL AND THE DECOY SQUARE IS SHOT AWAY
  -- (recorded game 20261005_232149, bot4).  A wall at (21,22) stops pill
  -- 5's shell to (22,24) (the line crosses row 22 inside column 21), so P
  -- is empty and there is no chain.  THE BLOCKED WATCH sees the wall go and
  -- rescans at the next check; A HIT WITH NO CHAIN rescans at once and the
  -- chain it finds keeps that hit, so the bot steps in the same think.
  -- THE SHIELDED CHAIN is off here (it would plan a chain behind the wall).
  C.DECOY_GETAWAY_SHIELDED_CHAIN = false
  check("blocked watch + hit rescan knobs: on live, off in keel",
        C.DECOY_GETAWAY_WATCH_BLOCKED == true and C.PRESETS.keel.DECOY_GETAWAY_WATCH_BLOCKED == false
        and C.DECOY_GETAWAY_HIT_RESCAN == true and C.PRESETS.keel.DECOY_GETAWAY_HIT_RESCAN == false, "?")
  local WK = 22 * 256 + 21
  local function walled()
    TMAP[WK] = C.T_BUILDING
    S({ { 22, 25, 1.0 }, { 22, 26, 1.0 }, { 22, 27, 1.0 } })
    local b = dbot(); arrive(b, 200); b.inf.direction = 64; b.inf.armour = 40; lock(b, 201)
    return b, b.st.orders.held
  end
  local b, hb = walled()
  local P0, bl0 = GA.pill_set(b.w, 22, 24)
  check("the wall stops pill 5: P empty, pill 5 blocked at (21,22), no chain",
        #P0 == 0 and #bl0 == 1 and bl0[1].id == 5 and bl0[1].sx == 21 and bl0[1].sy == 22
        and hb.ga.path == nil, tostring(#P0) .. " " .. tostring(bl0[1] and bl0[1].sx))
  check("the scan keeps the stop square to watch",
        #hb.ga.watch == 1 and hb.ga.watch[1].sx == 21 and hb.ga.watch[1].sy == 22, "?")
  -- THE FAST BLOCKED WATCH (DECOY_GETAWAY_WATCH_TICKS 1, keel 50): the
  -- watched square is read every think, so the scan comes on the first
  -- think after the wall goes (bot4: wall down t=1956, scan t=1957).
  check("fast blocked watch knob: 1 live, 50 in keel",
        C.DECOY_GETAWAY_WATCH_TICKS == 1 and C.PRESETS.keel.DECOY_GETAWAY_WATCH_TICKS == 50, "?")
  lock(b, 220)
  check("wall up: the watch check does not rescan (no change, no trace)",
        hb.ga.path == nil and hb.ga.scan_tick == 201 and hb.ga.wcheck == 220, "?")
  TMAP[WK] = nil
  lock(b, 221)
  check("wall gone: the fast watch rescans on the next think, chain found, waits for a fresh hit",
        pstr(hb.ga.path) == "22,25 22,26 22,27" and hb.ga.scan_tick == 221
        and hb.ga.viz.why == "watch" and hb.ga.phase == "wait" and hb.ga.hits == 0,
        pstr(hb.ga.path))
  C.DECOY_GETAWAY_WATCH_TICKS = 50
  b, hb = walled()
  TMAP[WK] = nil
  lock(b, 250)
  check("WATCH_TICKS=50 (keel): wall gone, no rescan before the check interval", hb.ga.path == nil, "?")
  lock(b, 251)
  check("WATCH_TICKS=50 (keel): the blocked watch rescans at the check, chain found, waits for a fresh hit",
        pstr(hb.ga.path) == "22,25 22,26 22,27" and hb.ga.scan_tick == 251
        and hb.ga.phase == "wait" and hb.ga.hits == 0, pstr(hb.ga.path))
  C.DECOY_GETAWAY_WATCH_TICKS = 1
  C.DECOY_GETAWAY_WATCH_BLOCKED = false
  b, hb = walled()
  TMAP[WK] = nil
  lock(b, 251)
  check("DECOY_GETAWAY_WATCH_BLOCKED=false: the wall going is not seen", hb.ga.path == nil, "?")
  C.DECOY_GETAWAY_WATCH_BLOCKED = true
  b, hb = walled()
  TMAP[WK] = nil
  b.inf.armour = 35; lock(b, 210)
  check("a hit with no chain rescans at once: chain found, the hit kept, it moves",
        pstr(hb.ga.path) == "22,25 22,26 22,27" and hb.ga.scan_tick == 210
        and hb.ga.phase == "move" and b.st.goal.my == 25, tostring(hb.ga.phase))
  b, hb = walled()
  b.inf.armour = 35; lock(b, 210)
  check("a hit with no chain and the wall still up: rescan, still no chain, parked",
        hb.ga.path == nil and hb.ga.scan_tick == 210 and hb.ga.phase == "wait"
        and b.st.goal.my == 24, tostring(hb.ga.phase))
  C.DECOY_GETAWAY_HIT_RESCAN = false
  C.DECOY_GETAWAY_WATCH_TICKS = 50
  b, hb = walled()
  TMAP[WK] = nil
  b.inf.armour = 35; lock(b, 210)
  check("DECOY_GETAWAY_HIT_RESCAN=false: the hit does not rescan", hb.ga.path == nil
        and hb.ga.scan_tick == 201, "?")
  C.DECOY_GETAWAY_WATCH_TICKS = 1
  b, hb = walled()
  TMAP[WK] = nil
  b.inf.armour = 35; lock(b, 210)
  check("HIT_RESCAN=false, fast watch: the watch scan finds the chain, the hit is spent",
        pstr(hb.ga.path) == "22,25 22,26 22,27" and hb.ga.scan_tick == 210
        and hb.ga.viz.why == "watch" and hb.ga.phase == "wait" and hb.ga.hits == 0, tostring(hb.ga.phase))
  C.DECOY_GETAWAY_HIT_RESCAN = true
  C.DECOY_GETAWAY_SHIELDED_CHAIN = true
  TMAP[WK] = nil
  S({})
  end)()

  ;(function() -- own function: the main chunk is at its 200-local limit
  -- 9c. THE RECENTLY DEAD PILL (recorded game 20261006_002825, bot2).  A
  -- pill that died DECOY_GETAWAY_DEAD_PILL_TICKS ago or less still counts
  -- for the getaway (its shells are in flight); orders.decoy_pills does not
  -- change.  Pill 5 (20,20) is blocked by a wall at (21,22); pill 6 (26,24)
  -- by a wall at (24,24) and keeps the hold.  Pill 5 dies and its wall goes
  -- on the same think.
  C.DECOY_GETAWAY_SHIELDED_CHAIN = false   -- as in 9b
  check("dead pill knob: 40 live, 0 in keel",
        C.DECOY_GETAWAY_DEAD_PILL_TICKS == 40 and C.PRESETS.keel.DECOY_GETAWAY_DEAD_PILL_TICKS == 0, "?")
  local WK5, WK6 = 22 * 256 + 21, 24 * 256 + 24
  local function setup()
    TMAP[WK5], TMAP[WK6] = C.T_BUILDING, C.T_BUILDING
    S({ { 22, 25, 1.0 }, { 22, 26, 1.0 }, { 22, 27, 1.0 } })
    local b = dbot()
    b.w.pills[6] = { mx = 26, my = 24, owner = "hostile", health = 5 }
    arrive(b, 200); b.inf.direction = 64; b.inf.armour = 40; lock(b, 201)
    lock(b, 204)
    return b, b.st.orders.held
  end
  local b, hb = setup()
  check("dead pill setup: both pills blocked, no chain, pill 5 last seen alive at 204",
        hb.ga.path == nil and #hb.ga.watch == 2 and hb.ga.alive[5] == 204, "?")
  b.w.pills[5].health = 0
  TMAP[WK5] = nil
  lock(b, 205)
  check("pill 5 dead 1 tick: the watch scan keeps it in P (dead 1), chain found",
        pstr(hb.ga.path) == "22,25 22,26 22,27" and hb.ga.scan_tick == 205
        and #hb.ga.viz.P == 1 and hb.ga.viz.P[1].id == 5 and hb.ga.viz.P[1].dead == 1,
        pstr(hb.ga.path))
  check("orders.decoy_pills does not count the dead pill", ORD.decoy_pills(b.w, 22, 24) == 1, "?")
  b.inf.armour = 35; lock(b, 210)
  check("pill 5 dead: a hit from its shell in flight moves the bot",
        hb.ga.phase == "move" and b.st.goal.my == 25, tostring(hb.ga.phase))
  local P1 = GA.pill_set(b.w, 22, 24, hb.ga.alive, 244)
  local P2 = GA.pill_set(b.w, 22, 24, hb.ga.alive, 245)
  check("dead age 40 counts, dead age 41 does not",
        #P1 == 1 and P1[1].dead == 40 and #P2 == 0, tostring(#P1) .. " " .. tostring(#P2))
  check("no alive record (no now): a dead pill does not count", #GA.pill_set(b.w, 22, 24) == 0, "?")
  check("dead_age: nil alive, false too old, the age when it counts",
        GA.dead_age(6, b.w.pills[6], hb.ga.alive, 245) == nil
        and GA.dead_age(5, b.w.pills[5], hb.ga.alive, 245) == false
        and GA.dead_age(5, b.w.pills[5], hb.ga.alive, 221) == 17, "?")
  C.DECOY_GETAWAY_DEAD_PILL_TICKS = 0
  b, hb = setup()
  b.w.pills[5].health = 0
  TMAP[WK5] = nil
  lock(b, 205)
  check("DEAD_PILL_TICKS=0 (keel): the dead pill drops at once, P empty, no chain",
        hb.ga.path == nil and hb.ga.scan_tick == 205 and #hb.ga.viz.P == 0, pstr(hb.ga.path))
  C.DECOY_GETAWAY_DEAD_PILL_TICKS = 40
  C.DECOY_GETAWAY_SHIELDED_CHAIN = true
  TMAP[WK5], TMAP[WK6] = nil, nil
  S({})
  end)()

  -- 10. A RESCAN AFTER A PILL DIES.  Two pills: 5 (20,20) and 6 (26,24).
  -- North (22,23) is shielded from pill 5 only, south (22,25) from pill 6
  -- only: 0.5 each, a tie, north wins on the lower key.  Pill 5 dies: north
  -- is open to pill 6 (0) and south is 1.0, so the rescan picks south --
  -- but not before DECOY_GETAWAY_RESCAN_TICKS.
  GA.block = function(world, p, mx, my)
    if p.mx == 20 and mx == 22 and my == 23 then return 1.0, "wall", 22, 22 end
    if p.mx == 26 and mx == 22 and my == 25 then return 1.0, "wall", 23, 25 end
    return 0, "open"
  end
  d = dbot()
  d.w.pills[6] = { mx = 26, my = 24, owner = "hostile", health = 5 }
  arrive(d, 200); lock(d, 201)
  h = d.st.orders.held
  check("two pills: north and south tie at 0.5, north wins",
        pstr(h.ga.path) == "22,23" and near(h.ga.score, 1.0), pstr(h.ga.path))
  local first_scan = h.ga.scan_tick
  lock(d, 251)
  check("nothing changed: no rescan at the next check", h.ga.scan_tick == first_scan, "?")
  d.w.pills[5].health = 0
  lock(d, 261)
  check("pill 5 dies: no rescan before the check interval",
        pstr(h.ga.path) == "22,23", pstr(h.ga.path))
  lock(d, 301)
  check("pill 5 dies: the rescan picks south (shielded from pill 6)",
        pstr(h.ga.path) == "22,25" and near(h.ga.score, 2.0) and h.ga.scan_tick == 301,
        pstr(h.ga.path))
  d.inf.direction = 64
  check("and the turn follows the new first square",
        ORD.decoy_keys(d.st, d.inf, 0, 0) == 0x08, "?")

  -- 11. KNOB OFF (keel): today's hold exactly.
  S({ { 22, 25, 1.0 }, { 22, 26, 1.0 }, { 22, 27, 1.0 } })
  GA.block = function(world, p, mx, my)
    local v = SAFE[my * 256 + mx]
    if v then return v, "wall", mx, my - 1 end
    return 0, "open"
  end
  C.DECOY_GETAWAY = false
  d = dbot(); arrive(d, 200); d.inf.direction = 64; lock(d, 201)
  h = d.st.orders.held
  check("DECOY_GETAWAY=false: no scan", h.ga == nil, "?")
  d.inf.armour = 30; lock(d, 202)
  check("DECOY_GETAWAY=false: a hit changes nothing",
        d.st.goal.mx == 22 and d.st.goal.my == 24 and ORD.hold_parked(d.st, d.inf) == true, "?")
  check("DECOY_GETAWAY=false: keys are today's (throttle off, no turn)",
        ORD.decoy_keys(d.st, d.inf, 0x11, 0) == 0x01, "?")
  C.DECOY_GETAWAY = true
  C.DECOY_GETAWAY_PROX_WEIGHT = 0.5
  C.DECOY_GETAWAY_BLOCKER_STEP = true

  ;(function() -- own function: the main chunk is at its 200-local limit
  -- 12. THE BLOCKER STEP (Andrew, Sep 24: "2 or less shots left", "count
  -- hits", "we don't need to count until it's the last blocker").  dbot's
  -- chain (22,25) (22,26) (22,27), pill 5 at (20,20).  Parked on a chain
  -- square, the closest counted pill's shell line to the tank's square is
  -- walked.  2 or more blockers: it holds, no count.  One (the last): a
  -- wall first seen full is 5 less the hits counted on it, one first seen
  -- damaged is 1, our pill is ceil(armour / damage); shots left <=
  -- DECOY_GETAWAY_BLOCKER_SHOTS (2) moves the tank on without a hit.  None:
  -- it moves.  The line tiles are the mock trace's own, so the blockers below
  -- sit on the line the code walks.
  C.DECOY_GETAWAY_BLOCKER_STEP_FIRST = false   -- the first step by a hit (12c tests it on)
  check("blocker step knobs: on live, off in keel, step at <= 2 shots, wall life 4, pill damage 1",
        C.DECOY_GETAWAY_BLOCKER_STEP == true and C.PRESETS.keel.DECOY_GETAWAY_BLOCKER_STEP == false
        and C.DECOY_GETAWAY_BLOCKER_SHOTS == 2 and C.PRESETS.keel.DECOY_GETAWAY_BLOCKER_SHOTS == 2
        and C.DECOY_GETAWAY_WALL_LIFE == 4 and C.DECOY_GETAWAY_PILL_SHELL_DAMAGE == 1
        and C.DECOY_GETAWAY_BLOCKER_MIN == nil, "?")
  check("shots left: full wall 5, damaged wall 1 (hidden life: the smallest), pill = its armour",
        GA.shots_left("wall") == 5 and GA.shots_left("wall_damaged") == 1
        and GA.shots_left("pill", { health = 15 }) == 15 and GA.shots_left("pill", { health = 2 }) == 2, "?")
  C.DECOY_GETAWAY_PROX_WEIGHT = 0
  S({ { 22, 25, 1.0 }, { 22, 26, 1.0 }, { 22, 27, 1.0 } })
  -- The line tiles from pill 5 to (22,25), without the pill's and the tank's
  -- squares; only rows 21..23 are used (the decoy square (22,24) stays
  -- clear).
  local line = {}
  local UT = require("util")
  for _, st in ipairs(cpf.simulate_shot(UT.m2w(20), UT.m2w(20), UT.m2w(22), UT.m2w(25))) do
    if st.my >= 21 and st.my <= 23 then line[#line + 1] = st end
  end
  check("blocker rig: the line from pill 5 to (22,25) has >= 3 tiles in rows 21..23",
        #line >= 3, tostring(#line))
  local W1, W2, W3 = line[1], line[2], line[3]
  local function K(w) return w.my * 256 + w.mx end
  local function clear() TMAP[K(W1)], TMAP[K(W2)], TMAP[K(W3)] = nil, nil, nil end
  -- Parked on square 1 after the first hit.  The blockers go up after the
  -- scan (they would shield the decoy square too, and the scan's P would be
  -- empty).
  local function on_sq1(t0)
    clear()
    local b = dbot(); arrive(b, t0); lock(b, t0 + 1)
    b.inf.armour = b.inf.armour - 5; lock(b, t0 + 2)           -- hit 1: the first step
    b.inf.tanky = 25 * 256 + 128; lock(b, t0 + 4)              -- arrives on square 1
    return b, b.st.orders.held
  end
  local function moved(hb, b) return hb.ga.phase == "move" and b.st.goal.my == 26 and hb.ga.hits == 0 end
  local function held(hb) return hb.ga.phase == "wait" and hb.ga.used == 1 end

  -- THE HIT LEDGER: a wall-hit sound on a wall's square is one shell
  -- stopped on it (M.hear).  The test sets the two globals braincore.c
  -- gives a live brain.
  EVENT_SOUND = EVENT_SOUND or 8
  SND_SHOT_BUILDING_NEAR = SND_SHOT_BUILDING_NEAR or 4
  -- pos: the lobby's positional sound option (info.gameinfo); on unless
  -- false is given.  The bot hears only the pan and band (M.hear): the
  -- event carries what the server sends every player, the pan (a signed
  -- byte) and the band from the tank (world.heard_square gives the same
  -- numbers as soundPickOffer), or no event out of range.
  local function hit(b, w, t, pos)
    b.inf.gameinfo = { positional_sound = pos ~= false }
    local pan, band = require("world").heard_square(b.inf, w.mx, w.my)
    b.inf.events = pan and { { type = EVENT_SOUND, data = { SND_SHOT_BUILDING_NEAR, pan % 256, band, 0xFF } } } or {}
    lock(b, t)
    b.inf.events, b.inf.gameinfo = nil, nil
  end
  local function lastb(hb) return hb.ga.blk and hb.ga.blk.list and hb.ga.blk.list[1] end

  -- A FULL WALL, the last blocker: building_life + 1 - 0 shots (the rule;
  -- 5 - 0 = 5 at the classic 4), it holds.
  local FULL = C.DECOY_GETAWAY_WALL_LIFE + 1
  local b, hb = on_sq1(200)
  check("blocker rig: parked on square 1 after the hit, trigger hit",
        held(hb) and hb.ga.trigs[1] == "hit", tostring(hb.ga.phase))
  TMAP[K(W1)] = C.T_BUILDING
  lock(b, 205); lock(b, 206)
  check("a full wall: building_life + 1 = 5 shots, 5 - 0 = 5 > 2, it holds",
        FULL == 5 and held(hb) and hb.ga.blk and hb.ga.blk.shots == FULL and hb.ga.blk.id == 5 and hb.ga.blk.why == "last"
        and #hb.ga.blk.list == 1 and lastb(hb).kind == "wall" and lastb(hb).start == FULL and lastb(hb).hits == 0,
        tostring(hb.ga.blk and hb.ga.blk.shots))
  if drawn then
    local rb = { text = {} }
    ORD.draw_getaway({ is_on = function() return true end, rect = function() end,
                       line = function() end, circle = function() end,
                       text = function(id, x, y, t) rb.text[#rb.text + 1] = t end,
                       detail = function() end }, b.st)
    local lng = 0
    for _, t in ipairs(rb.text) do if #t > lng then lng = #t end end
    check("overlay: the closest pill, the last blocker's count, the triggers, and its box",
          has(rb.text, "closest p5 (20,20) last blocker 5-0=5 shots, step at <=2 | steps by: hit")
          and has(rb.text, "5-0=5 shots") and lng <= 127,
          table.concat(rb.text, " | "))
  end
  -- The first shell makes it a damaged wall.  No sound reached the brain
  -- here: the full-to-damaged change is hit 1 on its own.
  TMAP[K(W1)] = C.T_HALFBUILD
  lock(b, 207)
  check("a full wall with 1 hit counted (the damaged change): 5 - 1 = 4 shots, it holds",
        held(hb) and hb.ga.blk.shots == 4 and lastb(hb).hits == 1, tostring(hb.ga.blk.shots))
  hit(b, W1, 208)
  check("hit 2 (a wall-hit sound on its square): 5 - 2 = 3 shots, it holds",
        held(hb) and hb.ga.blk.shots == 3 and lastb(hb).hits == 2, tostring(hb.ga.blk.shots))
  hit(b, { mx = W1.mx + 5, my = W1.my }, 209)
  check("a wall-hit sound on another square is not counted",
        held(hb) and hb.ga.blk.shots == 3, tostring(hb.ga.blk.shots))
  hit(b, W1, 210)
  check("a full wall with 3 hits counted: 5 - 3 = 2 shots <= 2, it moves without a hit",
        moved(hb, b) and hb.ga.blk.shots == 2 and hb.ga.trigs[2] == "blk"
        and GA.blk_txt(hb.ga.blk) == string.format("last(%d,%d)5-3=2", W1.mx, W1.my),
        tostring(hb.ga.phase) .. " " .. tostring(hb.ga.blk and hb.ga.blk.shots))
  lock(b, 211)
  check("moving: no blocker count is kept (the overlay shows none)", hb.ga.blk == nil, "?")
  b.inf.tanky = 26 * 256 + 128; lock(b, 212)
  check("the blocker step keeps the arrival rule: parked on square 2 first, a new ledger",
        hb.ga.phase == "wait" and hb.ga.used == 2 and next(hb.ga.led) == nil, tostring(hb.ga.phase))

  -- THE SOUND AND THE DAMAGED CHANGE IN ONE THINK: one hit, not two.
  b, hb = on_sq1(250)
  TMAP[K(W1)] = C.T_BUILDING
  lock(b, 255)
  TMAP[K(W1)] = C.T_HALFBUILD
  hit(b, W1, 256)
  check("the first shell's sound and its damaged change are 1 hit: 4 shots",
        held(hb) and hb.ga.blk.shots == 4 and lastb(hb).hits == 1, tostring(hb.ga.blk.shots))

  -- POSITIONAL SOUND OFF: a human hears only near or far, centred.  A
  -- wall-hit 5 squares east of the last wall is near too, so it is heard as
  -- that wall's hit; with the option on its pan differs and it is not.
  b, hb = on_sq1(260)
  TMAP[K(W1)] = C.T_BUILDING
  lock(b, 265)
  hit(b, { mx = W1.mx + 5, my = W1.my }, 266, true)
  check("positional sound on: a wall-hit 5 squares east has another pan, not counted",
        held(hb) and hb.ga.blk.shots == 5 and lastb(hb).hits == 0, tostring(hb.ga.blk.shots))
  hit(b, { mx = W1.mx + 5, my = W1.my }, 267, false)
  check("positional sound off: the same sound is near and centred, 1 hit: 4 shots",
        held(hb) and hb.ga.blk.shots == 4 and lastb(hb).hits == 1, tostring(hb.ga.blk.shots))

  -- A LEDGER WALL THAT IS GONE (round 6 nit 3): two ledger walls side by
  -- side give the same pan and band (pan 0 at 0 and 1 square east, band
  -- 10), so a hit is not counted while both stand.  The think one is seen
  -- gone it still counts (the shell can be the one that took it); after
  -- that only the standing wall counts, so its hit is counted.  Seen
  -- standing again (rebuilt), the gone wall gets a new entry.
  do
    local WA, WB = { mx = 100, my = 90 }, { mx = 101, my = 90 }
    local inf = { tankx = 100 * 256 + 128, tanky = 100 * 256 + 128,
                  gameinfo = { positional_sound = true } }
    local pan, band = require("world").heard_square(inf, WA.mx, WA.my)
    local pb, bb = require("world").heard_square(inf, WB.mx, WB.my)
    local ev = { { type = EVENT_SOUND, data = { SND_SHOT_BUILDING_NEAR, pan % 256, band, 0xFF } } }
    local led = {}
    TMAP[K(WA)], TMAP[K(WB)] = C.T_BUILDING, C.T_BUILDING
    GA.led_entry(led, { mx = WA.mx, my = WA.my, kind = "wall" })
    GA.led_entry(led, { mx = WB.mx, my = WB.my, kind = "wall" })
    check("gone rig: both walls give pan 0 band 10", pan == 0 and pb == 0 and band == 10 and bb == 10,
          tostring(pan) .. " " .. tostring(pb) .. " " .. tostring(band) .. " " .. tostring(bb))
    local n1 = GA.hear(led, ev, 1, inf)
    check("both walls stand: the hit is shared, none counted", n1 == 0, tostring(n1))
    TMAP[K(WB)] = C.T_RUBBLE
    local n2 = GA.hear(led, ev, 2, inf)
    check("the think wall B is seen gone: it still counts, none counted", n2 == 0
          and led[K(WB)].gone_t == 2, tostring(n2))
    local n3 = GA.hear(led, ev, 3, inf)
    check("after that: only wall A stands, its hit is counted", n3 == 1 and led[K(WA)].hits == 1
          and led[K(WB)].hits == 0, tostring(n3))
    TMAP[K(WB)] = C.T_BUILDING
    -- Rebuilt and seen by M.hear before M.led_entry (round 7 nit 1): it is
    -- a candidate again, so the hit is shared again and none is counted.
    local oldB = led[K(WB)]
    local n4 = GA.hear(led, ev, 4, inf)
    check("wall B rebuilt, seen by hear: a new entry, a candidate again, none counted",
          n4 == 0 and led[K(WB)] ~= oldB and led[K(WB)].gone_t == nil and led[K(WB)].hits == 0
          and led[K(WB)].park == "wall" and led[K(WA)].hits == 1, tostring(n4))
    local e = GA.led_entry(led, { mx = WB.mx, my = WB.my, kind = "wall" })
    check("wall B rebuilt: a new entry, standing", e.gone_t == nil and e.hits == 0 and led[K(WB)] == e, "?")
    -- Gone again, then rebuilt damaged: the new entry is a damaged wall.
    TMAP[K(WB)] = C.T_RUBBLE
    GA.hear(led, {}, 5, inf)
    TMAP[K(WB)] = C.T_HALFBUILD
    GA.hear(led, {}, 6, inf)
    local eb = led[K(WB)]
    check("wall B rebuilt damaged: a new entry, park wall_damaged, 1 shot",
          eb.gone_t == nil and eb.park == "wall_damaged" and eb.start == 1 and eb.dmg_seen == true, "?")
    TMAP[K(WA)], TMAP[K(WB)] = nil, nil
  end

  -- A HIT IN THE THINK THE WALL BECOMES THE LAST BLOCKER: the ledger entry
  -- is made before the sounds are heard, so the hit counts: 5 - 1 = 4.
  b, hb = on_sq1(270)
  TMAP[K(W1)] = C.T_BUILDING
  hit(b, W1, 275)
  check("a hit in the first think of the last wall counts: 5 - 1 = 4 shots",
        held(hb) and hb.ga.blk.shots == 4 and lastb(hb).hits == 1
        and hb.ga.led[K(W1)] and #hb.ga.led[K(W1)].ticks == 1, tostring(hb.ga.blk.shots))

  -- A WALL ALREADY DAMAGED when the count starts: its life is unknown, so it
  -- keeps 1 (the worst case).  It moves at once.
  b, hb = on_sq1(300)
  TMAP[K(W1)] = C.T_HALFBUILD
  lock(b, 305)
  check("a wall already damaged when the count starts counts 1: it moves",
        moved(hb, b) and hb.ga.blk.shots == 1 and lastb(hb).park == "wall_damaged"
        and GA.blk_txt(hb.ga.blk) == string.format("last(%d,%d)dmg=1", W1.mx, W1.my),
        tostring(hb.ga.blk.shots))

  -- A WALL THAT IS GONE (rubble or grass) counts 0: no blocker left, it moves.
  b, hb = on_sq1(320)
  TMAP[K(W1)] = C.T_BUILDING
  lock(b, 325)
  TMAP[K(W1)] = C.T_RUBBLE
  lock(b, 326)
  check("a wall that is gone counts 0: no blocker left, it moves",
        moved(hb, b) and hb.ga.blk.shots == 0 and hb.ga.blk.why == "open", tostring(hb.ga.blk.shots))

  -- TWO WALLS: only the LAST one is counted (the one nearer the pill takes
  -- the shells first).  While both stand it holds with no count; hits on the
  -- first wall are not the last wall's.
  b, hb = on_sq1(340)
  TMAP[K(W1)], TMAP[K(W2)] = C.T_BUILDING, C.T_BUILDING
  lock(b, 345)
  check("two walls: 2 blockers, waiting, no count, it holds",
        held(hb) and hb.ga.blk.shots == nil and hb.ga.blk.why == "wait" and #hb.ga.blk.list == 2
        and GA.blk_txt(hb.ga.blk) == "2 blockers, waiting", tostring(hb.ga.blk.why))
  TMAP[K(W1)] = C.T_HALFBUILD
  hit(b, W1, 346); hit(b, W1, 347); hit(b, W1, 348); hit(b, W1, 349)
  check("two walls: 4 hits on the first wall, still waiting, nothing in the ledger",
        held(hb) and hb.ga.blk.why == "wait" and next(hb.ga.led) == nil, tostring(hb.ga.blk.why))
  TMAP[K(W1)] = C.T_RUBBLE
  lock(b, 350)
  check("two walls: the first is gone, the last wall is full: 5 - 0 = 5, it holds",
        held(hb) and hb.ga.blk.why == "last" and hb.ga.blk.shots == 5
        and lastb(hb).mx == W2.mx and lastb(hb).my == W2.my, tostring(hb.ga.blk.shots))
  TMAP[K(W2)] = C.T_HALFBUILD
  hit(b, W2, 351)
  hit(b, W2, 352)
  check("two walls: the last wall has 2 hits (the change + a sound, then a sound): 5 - 2 = 3, it holds",
        held(hb) and hb.ga.blk.shots == 3, tostring(hb.ga.blk.shots))
  hit(b, W2, 353)
  check("two walls: the last wall has 3 hits: 5 - 3 = 2, it moves",
        moved(hb, b) and hb.ga.blk.shots == 2 and hb.ga.trigs[2] == "blk", tostring(hb.ga.blk.shots))
  -- A full wall and a damaged wall behind it: when the full one goes, the
  -- damaged one is the last and counts 1.  It moves.
  b, hb = on_sq1(360)
  TMAP[K(W1)], TMAP[K(W2)] = C.T_BUILDING, C.T_HALFBUILD
  lock(b, 365)
  check("a full wall and a damaged wall: waiting, it holds", held(hb) and hb.ga.blk.why == "wait",
        tostring(hb.ga.blk.why))
  TMAP[K(W1)] = nil
  lock(b, 366)
  check("the full wall is gone: the last wall was damaged when the count started, 1, it moves",
        moved(hb, b) and hb.ga.blk.shots == 1, tostring(hb.ga.blk.shots))
  -- A wall and our pill: 2 blockers, waiting.
  b, hb = on_sq1(380)
  TMAP[K(W1)] = C.T_BUILDING
  b.w.pills[8] = { mx = W3.mx, my = W3.my, owner = "friendly", health = 1 }
  b.w.pill_at = { [K(W3)] = { { pill = b.w.pills[8] } } }
  lock(b, 385)
  check("a wall and our pill (armour 1): 2 blockers, waiting, it holds",
        held(hb) and hb.ga.blk.why == "wait", tostring(hb.ga.blk.why))
  b.w.pills[8], b.w.pill_at = nil, nil

  -- NO BLOCKER (a forest only): 0 shots left, it moves.
  b, hb = on_sq1(400)
  TMAP[K(W1)] = C.T_FOREST
  lock(b, 405)
  check("no blocker (a forest only): 0 shots left, it moves",
        moved(hb, b) and hb.ga.blk.shots == 0 and #hb.ga.blk.list == 0, tostring(hb.ga.phase))

  -- OUR PILL on the line: its armour is its shots left.
  b, hb = on_sq1(500)
  b.w.pills[8] = { mx = W3.mx, my = W3.my, owner = "friendly", health = 15 }
  b.w.pill_at = { [K(W3)] = { { pill = b.w.pills[8] } } }
  lock(b, 505)
  check("our pill with armour 15: 15 shots left, it holds",
        held(hb) and hb.ga.blk.shots == 15 and hb.ga.blk.list[1].kind == "pill", tostring(hb.ga.blk.shots))
  b.w.pills[8].health = 3; lock(b, 506)
  check("our pill with armour 3: 3 shots left, it holds", held(hb) and hb.ga.blk.shots == 3,
        tostring(hb.ga.blk.shots))
  C.DECOY_GETAWAY_PILL_SHELL_DAMAGE = 2; lock(b, 507)
  check("PILL_SHELL_DAMAGE 2: armour 3 is ceil(3/2) = 2 shots, it moves",
        moved(hb, b) and hb.ga.blk.shots == 2, tostring(hb.ga.blk.shots))
  C.DECOY_GETAWAY_PILL_SHELL_DAMAGE = 1
  b, hb = on_sq1(520)
  b.w.pills[8] = { mx = W3.mx, my = W3.my, owner = "allied", health = 2 }
  b.w.pill_at = { [K(W3)] = { { pill = b.w.pills[8] } } }
  lock(b, 525)
  check("an ally's pill with armour 2: 2 shots left, it moves",
        moved(hb, b) and hb.ga.blk.shots == 2, tostring(hb.ga.blk.shots))
  b.w.pills[8], b.w.pill_at = nil, nil

  -- WALL_LIFE: a building_life of 1 (the live rule, through
  -- live_physics.apply) makes a full wall 2 shots.
  local LPW = require("live_physics")
  LPW.apply({ rules = { building_life = 1 } })
  check("WALL_LIFE from the rule: building_life 1 gives wall life 1", C.DECOY_GETAWAY_WALL_LIFE == 1,
        tostring(C.DECOY_GETAWAY_WALL_LIFE))
  b, hb = on_sq1(540)
  TMAP[K(W1)] = C.T_BUILDING
  lock(b, 545)
  check("WALL_LIFE 1: a full wall is 2 shots, it moves", moved(hb, b) and hb.ga.blk.shots == 2,
        tostring(hb.ga.blk.shots))
  LPW.apply({ rules = {} })
  check("WALL_LIFE: no building_life sent falls back to 4", C.DECOY_GETAWAY_WALL_LIFE == 4,
        tostring(C.DECOY_GETAWAY_WALL_LIFE))

  -- THE CLOSEST PILL ONLY.  A full wall on pill 5's line (d = 5.39, 5
  -- shots); pill 6 at (22,32) (d = 7, in range) has an open line.  Only pill
  -- 5 counts: it holds.  With pill 6 at (22,29) (d = 4, now the closest) it
  -- moves.  Checked every think here (BLOCKER_CHECK_EVERY 1): a pill that
  -- becomes the closest is seen on the next check only (section 12d).
  local keep_every = C.DECOY_GETAWAY_BLOCKER_CHECK_EVERY
  C.DECOY_GETAWAY_BLOCKER_CHECK_EVERY = 1
  b, hb = on_sq1(600)
  TMAP[K(W1)] = C.T_BUILDING
  b.w.pills[6] = { mx = 22, my = 32, owner = "hostile", health = 5 }
  lock(b, 605)
  check("two pills: the far pill's open line is ignored, the closest (p5, 5 shots) holds it",
        held(hb) and hb.ga.blk.id == 5 and hb.ga.blk.shots == 5,
        tostring(hb.ga.blk.id) .. " " .. tostring(hb.ga.blk.shots))
  b.w.pills[6].my = 29
  lock(b, 606)
  check("two pills: pill 6 is now the closest, its line is open (0 shots): it moves",
        moved(hb, b) and hb.ga.blk.id == 6 and hb.ga.blk.shots == 0
        and hb.ga.trigs[2] == "blk", tostring(hb.ga.blk.id))
  b.w.pills[6] = nil
  C.DECOY_GETAWAY_BLOCKER_CHECK_EVERY = keep_every
  clear()

  -- KNOCKED OFF THE PARK SQUARE (Andrew, Sep 24: "It should stay counting
  -- even if it got pushed off and head to the next spot").  The line, the
  -- last blocker and the ledger stay the PARK square's (blk.tx/ty, and the
  -- same wall and ledger table), not the knock square's.
  b, hb = on_sq1(650)
  TMAP[K(W3)] = C.T_BUILDING
  lock(b, 655)
  -- (21,25): its own line from pill 5 misses W3, so the old rule (the
  -- count from the tank's square) would see no blocker and move at once.
  local kx, ky = 21, 25
  local _, _, kwhy = GA.blockers(b.w, b.w.pills[5], kx, ky, {})
  check("knock rig: the knock square's own line is open (the old rule would move)",
        kwhy == "open", tostring(kwhy))
  local led0 = hb.ga.led
  b.inf.tankx, b.inf.tanky = kx * 256 + 100, ky * 256 + 140
  lock(b, 656)
  check("knocked off square 1: the count stays on square 1's line (full wall, 5 - 0 = 5), it holds",
        held(hb) and hb.ga.blk.why == "last" and hb.ga.blk.shots == 5
        and hb.ga.blk.tx == 22 and hb.ga.blk.ty == 25 and hb.ga.blk.off == true
        and lastb(hb).mx == W3.mx and lastb(hb).my == W3.my and hb.ga.led == led0
        and b.st.goal.mx == 22 and b.st.goal.my == 25,
        tostring(hb.ga.blk.why) .. " " .. tostring(hb.ga.blk.shots))
  TMAP[K(W3)] = C.T_HALFBUILD
  lock(b, 657)
  hit(b, W3, 658)
  check("knocked off: hits on square 1's wall still count (the change, then a sound = 2): 3 shots, it holds",
        held(hb) and hb.ga.blk.shots == 3 and lastb(hb).hits == 2, tostring(hb.ga.blk.shots))
  if drawn then
    local rb = { text = {}, lines = 0 }
    ORD.draw_getaway({ is_on = function() return true end, rect = function() end,
                       line = function() rb.lines = rb.lines + 1 end, circle = function() end,
                       text = function(id, x, y, t) rb.text[#rb.text + 1] = t end,
                       detail = function() end }, b.st)
    local dx, dy = kx * 256 + 100 - (22 * 256 + 128), ky * 256 + 140 - (25 * 256 + 128)
    check("overlay knocked off: the count is square 1's, plus the tank-off-park label",
          has(rb.text, "closest p5 (20,20) last blocker 5-2=3 shots, step at <=2 | steps by: hit")
          and has(rb.text, string.format("tank off park (%d,%d wu)", dx, dy)),
          table.concat(rb.text, " | "))
  end
  hit(b, W3, 659)
  check("knocked off: hit 3 on square 1's wall: 5 - 3 = 2, it moves to square 2 from where it is",
        moved(hb, b) and hb.ga.trigs[2] == "blk" and hb.ga.blk.shots == 2
        and hb.ga.blk.tx == 22 and hb.ga.blk.ty == 25, tostring(hb.ga.phase))
  lock(b, 660)
  check("moving from the knock square: the goal is square 2, not square 1",
        hb.ga.phase == "move" and b.st.goal.mx == 22 and b.st.goal.my == 26, tostring(b.st.goal.my))
  b.inf.tankx, b.inf.tanky = 22 * 256 + 128, 26 * 256 + 128
  lock(b, 661)
  check("knocked off, then on square 2: parked there, a new ledger",
        hb.ga.phase == "wait" and hb.ga.used == 2 and next(hb.ga.led) == nil, tostring(hb.ga.phase))

  -- Knocked off with no count left to fire: it holds, and the hold goal is
  -- still square 1 (it drives back).  A hit while off still moves it.
  b, hb = on_sq1(670)
  TMAP[K(W3)] = C.T_BUILDING
  lock(b, 675)
  b.inf.tankx, b.inf.tanky = kx * 256 + 128, ky * 256 + 128
  lock(b, 676); lock(b, 677)
  check("knocked off, full wall: holds, goal square 1",
        held(hb) and hb.ga.blk.shots == 5 and b.st.goal.mx == 22 and b.st.goal.my == 25,
        tostring(hb.ga.phase))
  b.inf.tankx, b.inf.tanky = 22 * 256 + 128, 25 * 256 + 128
  lock(b, 678)
  check("back on square 1: the count and the ledger go on, off = false",
        held(hb) and hb.ga.blk.shots == 5 and hb.ga.blk.off == false, tostring(hb.ga.phase))
  b.inf.tankx, b.inf.tanky = kx * 256 + 128, ky * 256 + 128
  lock(b, 679)
  b.inf.armour = b.inf.armour - 5; lock(b, 680)
  check("knocked off: a hit still moves it, trigger hit, goal square 2",
        hb.ga.phase == "move" and hb.ga.trigs[2] == "hit" and b.st.goal.my == 26, tostring(hb.ga.phase))
  -- Knocked onto the NEXT square with no trigger: not an arrival (it only
  -- counts in the move phase), still parked on square 1.
  b, hb = on_sq1(690)
  TMAP[K(W3)] = C.T_BUILDING
  lock(b, 692)
  b.inf.tankx, b.inf.tanky = 22 * 256 + 128, 26 * 256 + 128
  lock(b, 693); lock(b, 694)
  check("knocked onto square 2 with no trigger: still parked on square 1, goal square 1",
        held(hb) and hb.ga.park_my == 25 and b.st.goal.my == 25 and hb.ga.blk.ty == 25,
        tostring(hb.ga.phase))
  clear()

  -- THE DECOY SQUARE with DECOY_GETAWAY_BLOCKER_STEP_FIRST off: no blocker
  -- step there.  0 shots, no hit: it stays.
  b = dbot(); arrive(b, 700); lock(b, 701)
  hb = b.st.orders.held
  lock(b, 702); lock(b, 720); lock(b, 740)
  check("BLOCKER_STEP_FIRST=false: on the decoy square 0 shots left does not move it (the first step waits for a hit)",
        hb.ga.phase == "wait" and hb.ga.used == 0 and hb.ga.blk == nil
        and b.st.goal.my == 24, tostring(hb.ga.phase))
  b.inf.armour = b.inf.armour - 5; lock(b, 741)
  check("and the first hit still moves it, trigger hit",
        hb.ga.phase == "move" and hb.ga.trigs[1] == "hit", tostring(hb.ga.phase))

  -- A SHELL THAT RUNS OUT before the tank's square: no count, no step.
  local sim = cpf.simulate_shot
  b, hb = on_sq1(800)
  cpf.simulate_shot = function() return { { mx = 20, my = 20 }, { mx = 20, my = 21 } } end
  lock(b, 805)
  cpf.simulate_shot = sim
  check("shell short: no count, it holds", held(hb) and hb.ga.blk ~= nil
        and hb.ga.blk.shots == nil, tostring(hb.ga.phase))

  -- KNOB OFF (keel): 0 shots left on square 1, no hit: it holds (hits only).
  C.DECOY_GETAWAY_BLOCKER_STEP = false
  b, hb = on_sq1(900)
  lock(b, 905); lock(b, 930)
  check("DECOY_GETAWAY_BLOCKER_STEP=false: 0 shots left does not move it",
        held(hb) and hb.ga.blk == nil, tostring(hb.ga.phase))
  b.inf.armour = b.inf.armour - 5; lock(b, 931)
  check("DECOY_GETAWAY_BLOCKER_STEP=false: a hit moves it",
        hb.ga.phase == "move" and hb.ga.trigs[2] == "hit", tostring(hb.ga.phase))
  C.DECOY_GETAWAY_BLOCKER_STEP = true

  -- THE DIAGONAL STEP (DECOY_GETAWAY_DIAGONAL): while a getaway moves, a
  -- diagonal next square is driven straight at (steering.cpf_path_to asks
  -- orders.getaway_diagonal); only then, and only past drivable sides.
  ;(function()  -- own function: main is at the 200-local cap
  check("DECOY_GETAWAY_DIAGONAL: live on, keel off",
        C.DECOY_GETAWAY_DIAGONAL == true and C.PRESETS.keel.DECOY_GETAWAY_DIAGONAL == false, "?")
  local hm = { mx = 20, my = 25, decoy = true,
               ga = { phase = "move", idx = 1, path = { { mx = 21, my = 24 } } } }
  local gm = ORD.decoy_goal(hm)
  local nx, ny = ORD.getaway_diagonal(gm, 20, 25, false)
  check("diagonal: a moving getaway goes straight to the diagonal square",
        gm._getaway == true and nx == 21 and ny == 24, tostring(nx) .. "," .. tostring(ny))
  check("diagonal: from an orthogonal neighbour or two away, no change",
        ORD.getaway_diagonal(gm, 21, 25, false) == nil
        and ORD.getaway_diagonal(gm, 19, 26, false) == nil, "?")
  check("diagonal: not in a boat", ORD.getaway_diagonal(gm, 20, 25, true) == nil, "?")
  TMAP[24 * 256 + 20] = C.T_BUILDING
  check("diagonal: a wall on a side square still blocks it (corner)",
        ORD.getaway_diagonal(gm, 20, 25, false) == nil, "?")
  TMAP[24 * 256 + 20] = nil
  TMAP[25 * 256 + 21] = C.T_HALFBUILD
  check("diagonal: a half wall on the other side square blocks it",
        ORD.getaway_diagonal(gm, 20, 25, false) == nil, "?")
  TMAP[25 * 256 + 21] = C.T_DEEPSEA
  check("diagonal: deep sea on a side square blocks it",
        ORD.getaway_diagonal(gm, 20, 25, false) == nil, "?")
  TMAP[25 * 256 + 21] = C.T_FOREST
  check("diagonal: a tree on a side square does not block it",
        ORD.getaway_diagonal(gm, 20, 25, false) == 21, "?")
  TMAP[25 * 256 + 21] = nil
  -- The side squares also pass the chain search's own test (M.passable):
  -- a known mine or a live pill on one blocks the straight drive.
  TMAP[24 * 256 + 20] = C.T_GRASS + _G.TERRAIN_MINE_FLAG
  check("diagonal: a known mine on a side square blocks it",
        ORD.getaway_diagonal(gm, 20, 25, false, { pills = {} }) == nil
        and ORD.getaway_diagonal(gm, 20, 25, false) == nil, "?")
  TMAP[24 * 256 + 20] = nil
  local wp = { pills = { [9] = { mx = 21, my = 25, owner = "friendly", health = 5 } } }
  wp.pill_at = { [25 * 256 + 21] = { { pill = wp.pills[9] } } }
  check("diagonal: a live pill on a side square blocks it (world given)",
        ORD.getaway_diagonal(gm, 20, 25, false, wp) == nil, "?")
  wp.pills[9].health = 0
  check("diagonal: a dead pill there does not",
        ORD.getaway_diagonal(gm, 20, 25, false, wp) == 21, "?")
  local hw = { mx = 20, my = 25, decoy = true,
               ga = { phase = "wait", idx = 1, park_mx = 20, park_my = 25,
                      path = { { mx = 21, my = 24 } } } }
  check("diagonal: a parked getaway (wait) is not changed",
        ORD.getaway_diagonal(ORD.decoy_goal(hw), 20, 25, false) == nil, "?")
  check("diagonal: any other goal is not changed",
        ORD.getaway_diagonal({ kind = "goto_tile", mx = 21, my = 24 }, 20, 25, false) == nil
        and ORD.getaway_diagonal({ kind = "attack_pill", mx = 21, my = 24, _decoy = true },
                                 20, 25, false) == nil, "?")
  C.DECOY_GETAWAY_DIAGONAL = false
  check("DECOY_GETAWAY_DIAGONAL=false (keel): the old route (no change)",
        ORD.getaway_diagonal(gm, 20, 25, false) == nil, "?")
  C.DECOY_GETAWAY_DIAGONAL = true
  end)()
  C.DECOY_GETAWAY_PROX_WEIGHT = 0.5
  C.DECOY_GETAWAY_BLOCKER_STEP_FIRST = true
  end)()

  ;(function() -- own function: the main chunk is at its 200-local limit
  -- 12c. THE BLOCKER STEP ON THE DECOY SQUARE, THE SHIELDED CHAIN, STAY THE
  -- CLOSEST (Andrew, Oct 6; recorded game 20261006_011834, bot0).  The
  -- worked example: decoy square (126,112), pill 12 (neutral, health 9) at
  -- (126,117), a wall at (126,113) on its line, a wall row y=113 x=120..125
  -- that shields row 112 to the west, and a human team-mate (seat 0) at
  -- (129,110).  The real block() and shell trace (no mock).
  check("decoy-square blocker step, shielded chain, stay closest: on live, off in keel",
        C.DECOY_GETAWAY_BLOCKER_STEP_FIRST == true and C.PRESETS.keel.DECOY_GETAWAY_BLOCKER_STEP_FIRST == false
        and C.DECOY_GETAWAY_SHIELDED_CHAIN == true and C.PRESETS.keel.DECOY_GETAWAY_SHIELDED_CHAIN == false
        and C.DECOY_GETAWAY_STAY_CLOSEST == true and C.PRESETS.keel.DECOY_GETAWAY_STAY_CLOSEST == false, "?")
  GA.block = saved.block
  EVENT_SOUND = EVENT_SOUND or 8
  SND_SHOT_BUILDING_NEAR = SND_SHOT_BUILDING_NEAR or 4
  local LW = 113 * 256 + 126
  local function terrain(line_wall)
    TMAP[LW] = line_wall
    for x = 120, 125 do TMAP[113 * 256 + x] = C.T_BUILDING end
  end
  local function clear()
    TMAP[LW] = nil
    for x = 120, 125 do TMAP[113 * 256 + x] = nil end
  end
  local function human(b, mx, my, pn)
    b.inf.objects[#b.inf.objects + 1] =
      { type = 1, idnum = pn or 0, x = mx * 256 + 128, y = my * 256 + 128, info = 0 }
  end
  local function rig(line_wall, hx, hy, pn)
    terrain(line_wall)
    local b = dbot(126, 112)
    b.w.pills[12] = { mx = 126, my = 117, owner = "neutral", health = 9 }
    if hx then human(b, hx, hy, pn) end
    arrive(b, 200, 126, 112); b.inf.direction = 64; b.inf.armour = 40; lock(b, 201)
    return b, b.st.orders.held
  end
  local function sound(b, t)
    -- The server's form: the pan and band of (126, 113) from the tank.
    local pan, band = require("world").heard_square(b.inf, 126, 113)
    b.inf.events = pan and { { type = EVENT_SOUND, data = { SND_SHOT_BUILDING_NEAR, pan % 256, band, 0xFF } } } or {}
    lock(b, t)
    b.inf.events = nil
  end

  -- THE SHIELDED CHAIN: P is empty (the wall stops the shell), Ps = [12],
  -- and the chain runs west behind the wall row, (125,112) first.
  local b, hb = rig(C.T_BUILDING, 129, 110)
  check("worked example: a decoy hold", hb and hb.decoy == true and hb.ga ~= nil, "?")
  local P0, bl0 = GA.pill_set(b.w, 126, 112)
  check("worked example: P empty, pill 12 blocked at the wall (126,113)",
        #P0 == 0 and #bl0 == 1 and bl0[1].id == 12 and bl0[1].sx == 126 and bl0[1].sy == 113,
        tostring(#P0) .. " " .. tostring(bl0[1] and bl0[1].sx) .. "," .. tostring(bl0[1] and bl0[1].sy))
  local Ps = GA.shielded_set(b.w, bl0)
  check("shielded set: pill 12 (behind a wall)", #Ps == 1 and Ps[1].id == 12 and Ps[1].shielded == true, "?")
  check("worked example: the shielded chain, (125,112) first",
        hb.ga.viz.shielded == true and #hb.ga.viz.P == 1 and hb.ga.viz.P[1].id == 12
        and hb.ga.path and hb.ga.path[1].mx == 125 and hb.ga.path[1].my == 112,
        pstr(hb.ga.path))
  check("worked example: (125,112) is shielded by the wall row (1.0 from (125,113))",
        hb.ga.path and hb.ga.path[1].terms[1].b == 1.0 and hb.ga.path[1].terms[1].sx == 125
        and hb.ga.path[1].terms[1].sy == 113, "?")
  -- STAY THE CLOSEST: the human is 7.62 from the pill; (125,112) is 5.10.
  local lim = GA.human_limits(hb.ga.viz.P, GA.humans(b.inf))
  check("stay closest: the human at (129,110) is 7.62 from pill 12",
        lim[12] and near(lim[12].d, math.sqrt(58)) and lim[12].pn == 0,
        tostring(lim[12] and lim[12].d))
  local all_closer = hb.ga.path ~= nil
  for _, c in ipairs(hb.ga.path or {}) do
    if math.sqrt((c.mx - 126) ^ 2 + (c.my - 117) ^ 2) >= math.sqrt(58) then all_closer = false end
  end
  check("stay closest: every chain square is closer to the pill than 7.62 ((125,112) 5.10 kept)",
        all_closer, pstr(hb.ga.path))
  -- THE BLOCKER STEP ON THE DECOY SQUARE: a full wall, 5 - 0 = 5 shots, it
  -- holds; three wall hits heard, 5 - 3 = 2 <= 2: it steps to (125,112)
  -- before the wall falls, with no hit.
  check("decoy square, full wall: 5 shots, it holds",
        hb.ga.phase == "wait" and hb.ga.used == 0 and hb.ga.blk and hb.ga.blk.shots == 5
        and hb.ga.blk.id == 12 and hb.ga.blk.tx == 126 and hb.ga.blk.ty == 112,
        tostring(hb.ga.blk and hb.ga.blk.shots))
  sound(b, 202); sound(b, 203)
  check("decoy square, two hits heard: 5 - 2 = 3 shots, it holds",
        hb.ga.phase == "wait" and hb.ga.blk.shots == 3, tostring(hb.ga.blk and hb.ga.blk.shots))
  sound(b, 204)
  check("decoy square, three hits heard: 5 - 3 = 2 shots, it steps to (125,112), trigger blk",
        hb.ga.phase == "move" and hb.ga.trigs[1] == "blk" and b.st.goal.mx == 125 and b.st.goal.my == 112
        and b.inf.armour == 40, tostring(hb.ga.phase))
  -- A damaged wall from the start: dmg = 1 shot, it steps at once.
  b, hb = rig(C.T_HALFBUILD, 129, 110)
  check("decoy square, damaged wall: 1 shot, it steps at once to (125,112)",
        hb.ga.phase == "move" and hb.ga.trigs[1] == "blk" and hb.ga.path[1].mx == 125,
        tostring(hb.ga.phase))
  -- An open line on the decoy square (no wall at (126,113)): no blocker,
  -- shots 0, but the decoy square still waits for the first hit.
  b, hb = rig(nil, 129, 110)
  check("decoy square, open line: a chain, no blocker, it waits for the first hit",
        hb.ga.path ~= nil and hb.ga.phase == "wait" and hb.ga.blk and hb.ga.blk.why == "open"
        and hb.ga.blk.shots == 0, tostring(hb.ga.phase) .. " " .. tostring(hb.ga.blk and hb.ga.blk.why))
  b.inf.armour = 35; lock(b, 202)
  check("decoy square, open line: a hit moves it", hb.ga.phase == "move"
        and hb.ga.trigs[1] == "hit", tostring(hb.ga.phase))
  -- BLOCKER_STEP_FIRST off: the chain is there but it waits for a hit.
  C.DECOY_GETAWAY_BLOCKER_STEP_FIRST = false
  b, hb = rig(C.T_HALFBUILD, 129, 110)
  check("BLOCKER_STEP_FIRST=false: a chain, but it waits on the decoy square",
        hb.ga.path ~= nil and hb.ga.phase == "wait" and hb.ga.blk == nil, tostring(hb.ga.phase))
  b.inf.armour = 35; lock(b, 202)
  check("BLOCKER_STEP_FIRST=false: a hit moves it", hb.ga.phase == "move"
        and hb.ga.trigs[1] == "hit", tostring(hb.ga.phase))
  C.DECOY_GETAWAY_BLOCKER_STEP_FIRST = true
  -- SHIELDED_CHAIN off: P empty, no chain, nothing to step to.
  C.DECOY_GETAWAY_SHIELDED_CHAIN = false
  b, hb = rig(C.T_HALFBUILD, 129, 110)
  check("SHIELDED_CHAIN=false: P empty, no chain, it stays",
        hb.ga.path == nil and hb.ga.phase == "wait" and hb.ga.viz.shielded == false, tostring(hb.ga.phase))
  C.DECOY_GETAWAY_SHIELDED_CHAIN = true
  -- A pill whose shell runs out (no stop square) is not shielded P.
  check("shielded set: a shell short (no stop square) is not shielded P",
        #GA.shielded_set(b.w, { { id = 12 } }) == 0, "?")
  -- STAY THE CLOSEST turns squares down: a human at (129,113), 5.00 from
  -- the pill.  (125,112) is 5.10: not used.
  b, hb = rig(C.T_BUILDING, 129, 113)
  local first_ok = hb.ga.path and hb.ga.path[1].mx == 125 and hb.ga.path[1].my == 112
  check("stay closest: a human 5.00 from the pill: (125,112) (5.10) is not used",
        not first_ok, pstr(hb.ga.path))
  local c1 = nil
  for _, c in ipairs(hb.ga.viz.cells or {}) do if c.mx == 125 and c.my == 112 then c1 = c end end
  check("stay closest: (125,112) is turned down as human_closer, 5.10 >= 5.00",
        c1 and c1.ok == false and c1.why == "human_closer" and near(c1.hfail.hd, 5.0)
        and near(c1.hfail.d, math.sqrt(26)), tostring(c1 and c1.why))
  C.DECOY_GETAWAY_STAY_CLOSEST = false
  b, hb = rig(C.T_BUILDING, 129, 113)
  check("STAY_CLOSEST=false: humans are not looked at, (125,112) first",
        hb.ga.path and hb.ga.path[1].mx == 125 and hb.ga.path[1].my == 112, pstr(hb.ga.path))
  C.DECOY_GETAWAY_STAY_CLOSEST = true
  -- A human more than PILL_FIRE_RANGE from the pill does not count.
  b, hb = rig(C.T_BUILDING, 135, 112)
  check("stay closest: a human 10.30 from the pill (out of range) does not count",
        hb.ga.path and hb.ga.path[1].mx == 125 and next(GA.human_limits(hb.ga.viz.P, GA.humans(b.inf))) == nil,
        pstr(hb.ga.path))
  -- A bot team-mate is not a human; HUMAN_DECOY_TEST_HUMANS makes it one.
  b, hb = rig(C.T_BUILDING, 129, 113, 4)
  check("stay closest: a bot team-mate (seat 4) is not a human", #GA.humans(b.inf) == 0
        and hb.ga.path and hb.ga.path[1].mx == 125, pstr(hb.ga.path))
  C.HUMAN_DECOY_TEST_HUMANS = 0x10
  b, hb = rig(C.T_BUILDING, 129, 113, 4)
  check("stay closest: HUMAN_DECOY_TEST_HUMANS seat 4 counts as human, (125,112) not used",
        #GA.humans(b.inf) == 1 and not (hb.ga.path and hb.ga.path[1].mx == 125 and hb.ga.path[1].my == 112),
        pstr(hb.ga.path))
  C.HUMAN_DECOY_TEST_HUMANS = 0

  -- 12d. THE BLOCKER CHECK CADENCE (DECOY_GETAWAY_BLOCKER_CHECK_EVERY, Oct
  -- 14, PR #510 review item 4).  The closest pill and its trace (M.blockers)
  -- run every Nth think, staggered by player number; the sounds and the
  -- ledger count still run every think.  The worked example rig: pill 12,
  -- a full wall (126,113) on its line, 5 shots, it holds.  BOT(1, ..) is
  -- player 1, so with N = 4 its due thinks are t % 4 == 3.
  check("blocker check cadence: 4 live, 1 (every think) in keel",
        C.DECOY_GETAWAY_BLOCKER_CHECK_EVERY == 4
        and C.PRESETS.keel.DECOY_GETAWAY_BLOCKER_CHECK_EVERY == 1, "?")
  local keep_every = C.DECOY_GETAWAY_BLOCKER_CHECK_EVERY
  local real_blockers, traces = GA.blockers, 0
  GA.blockers = function(...) traces = traces + 1; return real_blockers(...) end
  local function thinks(b, t0, t1) for t = t0, t1 do lock(b, t) end end
  -- N = 1: a trace every think (the old rule).
  C.DECOY_GETAWAY_BLOCKER_CHECK_EVERY = 1
  b, hb = rig(C.T_BUILDING)
  traces = 0
  thinks(b, 202, 213)
  check("cadence 1: a trace every think (12 in 12 thinks), reason every",
        traces == 12 and hb.ga.phase == "wait" and hb.ga.bc.chk == "every"
        and hb.ga.blk.shots == 5 and hb.ga.blk.age == 0, tostring(traces))
  -- N = 4: a still bot traces once in 4 thinks, on its due thinks.
  C.DECOY_GETAWAY_BLOCKER_CHECK_EVERY = 4
  b, hb = rig(C.T_BUILDING)
  check("cadence 4: the first think of the hold checks at once (no result yet)",
        hb.ga.bc and hb.ga.bc.chk == "none" and hb.ga.bc.t == 201 and hb.ga.blk.shots == 5,
        tostring(hb.ga.bc and hb.ga.bc.chk))
  traces = 0
  local due = {}
  for t = 202, 213 do
    local n0 = traces
    lock(b, t)
    if traces > n0 then due[#due + 1] = t end
  end
  check("cadence 4: 3 traces in 12 thinks, at t = 203, 207, 211 ((t + 1) % 4 == 0)",
        traces == 3 and due[1] == 203 and due[2] == 207 and due[3] == 211
        and hb.ga.bc.chk == "due" and hb.ga.phase == "wait" and hb.ga.blk.shots == 5,
        tostring(traces) .. " " .. table.concat(due, ","))
  check("cadence 4: the overlay's blk is rebuilt every think, with the result's age",
        hb.ga.blk.age == 2 and hb.ga.blk.id == 12, tostring(hb.ga.blk.age))
  -- A HIT ON A THINK WITH NO CHECK: heard, counted, shots drop at once.
  b, hb = rig(C.T_BUILDING)
  traces = 0
  sound(b, 202)
  check("cadence 4: a wall hit on a think with no check counts at once: 5 - 1 = 4",
        traces == 0 and hb.ga.blk.shots == 4 and hb.ga.blk.age == 1, tostring(hb.ga.blk.shots))
  sound(b, 204); sound(b, 205)
  check("cadence 4: three hits (one check at 203 between): 5 - 3 = 2, it steps (trigger blk)",
        traces == 1 and hb.ga.phase == "move" and hb.ga.trigs[1] == "blk", tostring(hb.ga.phase))
  -- FORCED CHECKS on a think that is not due.
  b, hb = rig(C.T_BUILDING)
  traces = 0
  TMAP[LW] = C.T_HALFBUILD
  lock(b, 202)
  check("cadence 4: the wall on the line is damaged: checked at once (blocker), dmg 5 - 1 = 4",
        traces == 1 and hb.ga.bc.chk == "blocker" and hb.ga.blk.shots == 4, tostring(hb.ga.bc.chk))
  -- A pill that dies or turns ours ends the decoy hold itself (orders),
  -- so these are asked of M.blk_recheck on the hold's own result at t=202
  -- (not due for player 1).
  b, hb = rig(C.T_BUILDING)
  local function rc() return GA.blk_recheck(b.w, hb.ga, hb.ga.bc, 126, 112, 202, 4, 1) end
  check("cadence 4: nothing changed at t=202: the result is used (no check)", rc() == nil, tostring(rc()))
  b.w.pills[12].health = 0
  check("cadence 4: the pill dies: checked at once (pill_alive)", rc() == "pill_alive", tostring(rc()))
  b.w.pills[12].health = 9
  b.w.pills[12].in_tank = true
  check("cadence 4: the pill is picked up: checked at once (pill_alive)", rc() == "pill_alive", tostring(rc()))
  b.w.pills[12].in_tank = nil
  b.w.pills[12].owner = "allied"
  check("cadence 4: the pill is an ally's now: checked at once (pill_owner)", rc() == "pill_owner", tostring(rc()))
  b.w.pills[12].owner = "neutral"
  b.w.pills[12].my = 118
  check("cadence 4: the pill moved: checked at once (pill_moved)", rc() == "pill_moved", tostring(rc()))
  b.w.pills[12].my = 117
  local p12 = b.w.pills[12]
  b.w.pills[12] = nil
  check("cadence 4: the pill is gone from the table: checked at once (pill_gone)", rc() == "pill_gone", tostring(rc()))
  b.w.pills[12] = p12
  TMAP[LW] = nil
  check("cadence 4: the wall on the line is knocked down: checked at once (blocker)", rc() == "blocker", tostring(rc()))
  TMAP[LW] = C.T_BUILDING
  -- An integrated owner change that keeps the hold (neutral -> hostile).
  b, hb = rig(C.T_BUILDING)
  traces = 0
  b.w.pills[12].owner = "hostile"
  lock(b, 202)
  check("cadence 4: the pill changes owner in the hold: checked at once (pill_owner)",
        traces == 1 and hb.ga.bc.chk == "pill_owner", tostring(hb.ga.bc.chk))
  -- The park square changed, and a result left from a skipped stretch.
  local bc0 = { kx = 126, ky = 112, t = 200 }
  check("cadence 4: a new park square checks at once (park)",
        GA.blk_recheck(b.w, hb.ga, bc0, 125, 112, 201, 4, 1) == "park", "?")
  check("cadence 4: a result 4 thinks old checks at once (stale)",
        GA.blk_recheck(b.w, hb.ga, bc0, 126, 112, 204, 4, 1) == "stale", "?")
  check("cadence 4: no result checks at once (none); cadence 1 always (every)",
        GA.blk_recheck(b.w, hb.ga, nil, 126, 112, 201, 4, 1) == "none"
        and GA.blk_recheck(b.w, hb.ga, bc0, 126, 112, 201, 1, 1) == "every", "?")
  -- A STEP: the first think on the new square checks at once.
  b, hb = rig(C.T_BUILDING)
  sound(b, 202); sound(b, 204); sound(b, 205)
  b.inf.tankx, b.inf.tanky = 125 * 256 + 128, 112 * 256 + 128
  lock(b, 206)
  local arrived_wait = hb.ga.phase == "wait" and hb.ga.park_mx == 125 and hb.ga.bc == nil
  traces = 0
  lock(b, 208)
  check("cadence 4: parked on (125,112) after the step: no result kept, the next think checks at once",
        arrived_wait and (hb.ga.phase ~= "wait" or (traces == 1 and hb.ga.bc.chk == "none"
        and hb.ga.bc.kx == 125)), tostring(hb.ga.phase) .. " " .. tostring(hb.ga.bc and hb.ga.bc.chk))
  -- THE STAGGER: player 1 checks at t % 4 == 3, player 2 at t % 4 == 2.
  local function due_ticks(pn)
    local out = {}
    for t = 201, 204 do
      if GA.blk_recheck({ pills = {} }, { alive = {} }, { kx = 0, ky = 0, t = 200 },
                        0, 0, t, 4, pn) == "due" then out[#out + 1] = t end
    end
    return table.concat(out, ",")
  end
  check("cadence 4: the stagger: player 1 is due at 203, player 2 at 202, player 3 at 201",
        due_ticks(1) == "203" and due_ticks(2) == "202" and due_ticks(3) == "201",
        due_ticks(1) .. " " .. due_ticks(2) .. " " .. due_ticks(3))
  b, hb = rig(C.T_BUILDING)
  b.st.player_number = 2
  traces = 0
  local due2 = {}
  for t = 202, 209 do
    local n0 = traces
    lock(b, t)
    if traces > n0 then due2[#due2 + 1] = t end
  end
  check("cadence 4: a bot of player 2 traces on 202 and 206, not player 1's 203 and 207",
        table.concat(due2, ",") == "202,206", table.concat(due2, ","))
  GA.blockers = real_blockers
  C.DECOY_GETAWAY_BLOCKER_CHECK_EVERY = keep_every
  clear()
  end)()

  GA.block = saved.block
  cpf.simulate_shot = saved.sim
  _G.get_terrain, _G.TERRAIN_MASK, _G.TERRAIN_MINE_FLAG = saved.gt, saved.tm, saved.mf
  _G.KEY_TURNLEFT, _G.KEY_TURNRIGHT, _G.KEY_FASTER = saved.kl, saved.kr, saved.kf
  _G.EVENT_PING, _G.PING_KIND_CAUTION, _G.PING_KIND_BOT_COMMAND = nil, nil, nil
  math.atan = atan1
end)()

-- A SCENARIO HINT TO A BUSY BOT.  Nobody gave it, so nobody is owed the
-- "Busy" (ORDER_HINT_BUSY_SILENT); a person's order still gets one.
do
  print("orders.lua — a busy bot refuses a scenario hint in silence")
  local saved = C.ORDER_HINT_BUSY_SILENT
  local function busy_lines(silent)
    C.ORDER_HINT_BUSY_SILENT = silent
    local st, w, inf = ST(), W(), I()
    st._suicide = { tid = 3, since = 50 }
    ORD.on_scenario_hint(st, w, inf, { verb = "goto", x = "40", y = "40" }, 100)
    local n = 0
    for _, line in ipairs((st.orders and st.orders.say) or {}) do
      if line:find("Busy", 1, true) then n = n + 1 end
    end
    return n
  end
  local quiet = busy_lines(true)
  check("a busy bot says nothing to a scenario hint", quiet == 0, tostring(quiet))
  local keel = busy_lines(false)
  check("ORDER_HINT_BUSY_SILENT=false (keel): it says Busy", keel == 1, tostring(keel))
  C.ORDER_HINT_BUSY_SILENT = saved
end

-- THE "release" SCENARIO HINT (ORDER_RELEASE_HINT).  It ends the order the bot
-- holds -- the slot, the go-there lock, the hold phase, a patrol -- gives no
-- new one, says nothing, and asks for a full replan.  Knob off (keel): an
-- unknown verb, ignored.
do
  print("orders.lua — the release hint ends the held order and gives no new one")
  local saved = C.ORDER_RELEASE_HINT
  local function held_bot()
    local st, w, inf = ST(), W(), I()
    ORD.on_scenario_hint(st, w, inf, { verb = "goto", x = "40", y = "40" }, 100)
    ORD.update(st, w, inf, 101)
    return st, w, inf
  end
  local function lines(st)
    return #((st.orders and st.orders.say) or {})
  end

  C.ORDER_RELEASE_HINT = true
  local st, w, inf = held_bot()
  local had = st.orders.held ~= nil and st._order ~= nil
              and st.command_goal ~= nil and st.command_goal.kind == "goto_tile"
  check("release: the bot holds the goto before it", had,
        tostring(st.orders.held) .. " " .. tostring(st.command_goal))
  local oid = st.orders.held and st.orders.held.oid
  local n0 = lines(st)
  local r = ORD.on_scenario_hint(st, w, inf, { verb = "release" }, 120)
  check("release: answered true", r == true, tostring(r))
  check("release: the held order is gone", st.orders.held == nil, "held")
  check("release: the published order is gone", st._order == nil, "order")
  check("release: the go-there lock is off", st.command_goal == nil, tostring(st.command_goal))
  check("release: the order is forgotten (cancelled, not handed back)",
        oid ~= nil and st.orders.known[oid] == nil, tostring(oid))
  local obx = false
  for _, m in ipairs(st.orders.out or {}) do
    if m == string.format("/info obx %d", oid or -1) then obx = true end
  end
  check("release: an obx goes out, so no other bot picks it up", obx, "no obx")
  check("release: a full replan is asked for",
        st._force_replan_reason == "order_release", tostring(st._force_replan_reason))
  check("release: the bot says nothing", lines(st) == n0, tostring(lines(st) - n0))
  ORD.update(st, w, inf, 121)
  check("release: no new order next think", st.orders.held == nil and st._order == nil, "held")

  -- In the HOLD PHASE (arrived, the lock already off, steering parked).
  st, w, inf = held_bot()
  st.orders.held.hold = true
  st.orders.held.arrived = true
  ORD.on_scenario_hint(st, w, inf, { verb = "release" }, 120)
  check("release: a hold phase ends with the slot", st.orders.held == nil and st._order == nil, "held")

  -- A PATROL is a standing hint: it would raise its next leg, so it ends too.
  st, w, inf = ST(), W(), I()
  ORD.on_scenario_hint(st, w, inf,
                       { verb = "patrol", x1 = "40", y1 = "40", x2 = "50", y2 = "50" }, 100)
  ORD.on_scenario_hint(st, w, inf, { verb = "release" }, 110)
  ORD.hint_update(st, w, inf, 111)
  check("release: a patrol ends and raises no leg",
        st.orders.hint_patrol == nil and st.orders.held == nil, tostring(st.orders.hint_patrol))

  -- An AVOID is a keep-out, not an order, and stays.
  st, w, inf = ST(), W(), I()
  ORD.on_scenario_hint(st, w, inf, { verb = "avoid", x = "90", y = "90", w = "3", h = "3" }, 100)
  ORD.on_scenario_hint(st, w, inf, { verb = "release" }, 110)
  check("release: an avoid stays", st.orders.hint_avoid ~= nil, "gone")

  -- A HANDOFF the bot was waiting on ends too (review, 2026-10-15): the new
  -- order is offered on (obo, obd busy) and handoff_step does not take it.
  st, w, inf = held_bot()
  st.orders.handoff = { new_oid = 4242, old_oid = st.orders.held.oid, since = 110,
                        spec = { oid = 4242, kind = "goto_tile", mx = 60, my = 60 } }
  st.orders.out = {}
  ORD.on_scenario_hint(st, w, inf, { verb = "release" }, 120)
  local obo, obd = false, false
  for _, m in ipairs(st.orders.out or {}) do
    if m == "/info obo 4242" then obo = true end
    if m == string.format("/info obd 4242 %d", ORD.BID_BUSY) then obd = true end
  end
  check("release: a pending handoff is cleared", st.orders.handoff == nil, "handoff")
  check("release: the handoff's new order is offered on (obo + obd busy)",
        obo and obd, tostring(obo) .. "/" .. tostring(obd))
  ORD.update(st, w, inf, 121)
  check("release: with a handoff, still no new order next think",
        st.orders.held == nil and st._order == nil, "held")
  -- A handoff alone (nothing held) is still a release that forces a replan.
  st, w, inf = ST(), W(), I()
  ORD.update(st, w, inf, 100)
  st.orders.handoff = { new_oid = 4243, old_oid = 1, since = 100,
                        spec = { oid = 4243, kind = "goto_tile", mx = 60, my = 60 } }
  ORD.on_scenario_hint(st, w, inf, { verb = "release" }, 110)
  check("release: a handoff alone is cleared and a replan is asked for",
        st.orders.handoff == nil and st._force_replan_reason == "order_release",
        tostring(st._force_replan_reason))

  -- Nothing held: answered, but no replan is forced.
  st, w, inf = ST(), W(), I()
  r = ORD.on_scenario_hint(st, w, inf, { verb = "release" }, 110)
  check("release: a free bot: true, no replan forced",
        r == true and st._force_replan_reason == nil, tostring(st._force_replan_reason))

  -- KEEL: the verb is unknown, the order stays.
  C.ORDER_RELEASE_HINT = false
  st, w, inf = held_bot()
  oid = st.orders.held and st.orders.held.oid
  r = ORD.on_scenario_hint(st, w, inf, { verb = "release" }, 120)
  check("ORDER_RELEASE_HINT=false (keel): ignored, the order stays",
        r == false and st.orders.held ~= nil and st.orders.held.oid == oid
        and st._force_replan_reason == nil, tostring(r))
  check("keel preset carries ORDER_RELEASE_HINT = false",
        C.PRESETS.keel.ORDER_RELEASE_HINT == false, tostring(C.PRESETS.keel.ORDER_RELEASE_HINT))
  C.ORDER_RELEASE_HINT = saved
end

-- THE "attack" HINT TAKES `pill = N` (ORDER_HINT_ATTACK_PILL).  N is the
-- script's 1-based pillbox number; the order is attack_pill on the brain's
-- pill N - 1, the order "attack pill <N - 1>" in chat gives.  Knob off
-- (keel): the key is not read.  `player` works as before either way.
do
  print("orders.lua — the attack hint with pill = N is an attack_pill order")
  local saved = C.ORDER_HINT_ATTACK_PILL
  local function hint(t)
    local st, w, inf = ST(), W(), I()
    local r = ORD.on_scenario_hint(st, w, inf, t, 100)
    ORD.update(st, w, inf, 101)
    return r, st, w, inf
  end
  local function chat_held(line)
    local st, w, inf = ST(), W(), I()
    inf.allies = 0x17
    -- player_names is indexed pn+1, so this bot (p1) is "Socrates": the
    -- order is addressed straight at it, no auction.
    ORD.on_chat(st, w, inf, 0, "socrates " .. line, 100, true, false)
    return st.orders.held
  end

  C.ORDER_HINT_ATTACK_PILL = true
  -- Script pill 6 is the brain's pill 5 (hostile, alive).
  local r, st = hint({ verb = "attack", pill = "6" })
  local h = st.orders.held
  check("attack pill: answered true", r == true, tostring(r))
  check("attack pill: holds attack_pill on brain pill 5 (script pill 6)",
        h ~= nil and h.kind == "attack_pill" and h.tid == 5,
        h and (tostring(h.kind) .. "#" .. tostring(h.tid)) or "nil")
  check("attack pill: published as the live order",
        st._order ~= nil and st._order.kind == "attack_pill" and st._order.tid == 5,
        tostring(st._order and st._order.kind))
  check("attack pill: it needs shells", h ~= nil and h.needs_shells == true,
        tostring(h and h.needs_shells))
  check("attack pill: no go-there lock", st.command_goal == nil, tostring(st.command_goal))
  -- The same order a person gets with "attack pill 5".
  local ch = chat_held("attack pill 5")
  check("attack pill: same kind and pill as chat \"attack pill 5\"",
        ch ~= nil and h ~= nil and ch.kind == h.kind and ch.tid == h.tid,
        ch and (tostring(ch.kind) .. "#" .. tostring(ch.tid)) or "nil")
  -- A number reaches the brain as text, but a Lua number is read the same.
  r, st = hint({ verb = "attack", pill = 6 })
  check("attack pill: a number value works too",
        st.orders.held ~= nil and st.orders.held.tid == 5, "nil")
  -- A dead pill is picked up, as in chat (script 8 = brain 7, health 0).
  r, st = hint({ verb = "attack", pill = "8" })
  check("attack pill: a dead pill becomes capture_pill, as in chat",
        st.orders.held ~= nil and st.orders.held.kind == "capture_pill"
        and st.orders.held.tid == 7, tostring(st.orders.held and st.orders.held.kind))
  -- A pill the bot does not know, or a bad number: no order.
  r, st = hint({ verb = "attack", pill = "40" })
  check("attack pill: an unknown pill gives no order",
        r == false and st.orders.held == nil, tostring(r))
  r, st = hint({ verb = "attack", pill = "0" })
  check("attack pill: pill 0 (not a script number) gives no order",
        r == false and st.orders.held == nil, tostring(r))
  r, st = hint({ verb = "attack", pill = "x", player = "7" })
  check("attack pill: a bad pill does not fall back to player",
        r == false and st.orders.held == nil, tostring(r))
  -- Only a whole number from 1 to 16 (review, 2026-10-15).
  r, st = hint({ verb = "attack", pill = "6.7" })
  check("attack pill: \"6.7\" is not floored to 6, no order",
        r == false and st.orders.held == nil, tostring(r))
  r, st = hint({ verb = "attack", pill = "17" })
  check("attack pill: 17 (past the 16 pills) gives no order",
        r == false and st.orders.held == nil, tostring(r))
  r, st = hint({ verb = "attack", pill = "-2" })
  check("attack pill: a negative number gives no order",
        r == false and st.orders.held == nil, tostring(r))
  r, st = hint({ verb = "attack", pill = "6.0" })
  check("attack pill: \"6.0\" is a whole number, brain pill 5",
        st.orders.held ~= nil and st.orders.held.tid == 5, tostring(r))
  -- A hint that builds no order leaves a running patrol as it was.
  do
    local st2, w2, inf2 = ST(), W(), I()
    ORD.on_scenario_hint(st2, w2, inf2,
                         { verb = "patrol", x1 = "40", y1 = "40", x2 = "50", y2 = "50" }, 100)
    local pat = st2.orders.hint_patrol
    local r2 = ORD.on_scenario_hint(st2, w2, inf2, { verb = "attack", pill = "40" }, 110)
    check("attack pill: an unknown pill leaves a patrol running",
          r2 == false and st2.orders.hint_patrol ~= nil and st2.orders.hint_patrol == pat,
          tostring(st2.orders.hint_patrol))
    r2 = ORD.on_scenario_hint(st2, w2, inf2, { verb = "attack", pill = "6" }, 120)
    check("attack pill: a good pill order ends the patrol",
          r2 == true and st2.orders.hint_patrol == nil, tostring(st2.orders.hint_patrol))
  end
  -- The same hint again refreshes the focus, not a new order.
  do
    local st2, w2, inf2 = ST(), W(), I()
    ORD.on_scenario_hint(st2, w2, inf2, { verb = "attack", pill = "6" }, 100)
    ORD.update(st2, w2, inf2, 101)
    local oid = st2.orders.held and st2.orders.held.oid
    local exp0 = st2.orders.held and st2.orders.held.expiry
    ORD.on_scenario_hint(st2, w2, inf2, { verb = "attack", pill = "6" }, 900)
    check("attack pill: a repeat refreshes the focus on the same order",
          st2.orders.held ~= nil and st2.orders.held.oid == oid
          and st2.orders.held.expiry == 900 + (C.ORDER_FOCUS_TICKS or 3000)
          and exp0 ~= st2.orders.held.expiry, tostring(st2.orders.held and st2.orders.held.expiry))
  end
  -- The player key is unchanged.
  r, st = hint({ verb = "attack", player = "7" })
  check("attack player: still attack_tank on that seat",
        st.orders.held ~= nil and st.orders.held.kind == "attack_tank"
        and st.orders.held.tid == 7, tostring(st.orders.held and st.orders.held.kind))

  -- KEEL: the pill key is not read.
  C.ORDER_HINT_ATTACK_PILL = false
  r, st = hint({ verb = "attack", pill = "6" })
  check("ORDER_HINT_ATTACK_PILL=false (keel): attack with only pill is ignored",
        r == false and st.orders.held == nil, tostring(r))
  r, st = hint({ verb = "attack", pill = "6", player = "7" })
  check("ORDER_HINT_ATTACK_PILL=false (keel): pill ignored, player used",
        st.orders.held ~= nil and st.orders.held.kind == "attack_tank"
        and st.orders.held.tid == 7, tostring(st.orders.held and st.orders.held.kind))
  check("keel preset carries ORDER_HINT_ATTACK_PILL = false",
        C.PRESETS.keel.ORDER_HINT_ATTACK_PILL == false,
        tostring(C.PRESETS.keel.ORDER_HINT_ATTACK_PILL))
  C.ORDER_HINT_ATTACK_PILL = saved
end

-- A FORCED "attack" HINT (ORDER_HINT_FORCE): `force = true` marks the held
-- attack_pill order, and attack.lua's M.order_forced reads it for that pill
-- only.  No force, or the knob off (keel): the order is not forced.
do
  print("orders.lua — the attack hint with force = true is a forced order")
  local saved_p, saved_f = C.ORDER_HINT_ATTACK_PILL, C.ORDER_HINT_FORCE
  C.ORDER_HINT_ATTACK_PILL = true
  local function hint(t, now)
    local st, w, inf = ST(), W(), I()
    ORD.on_scenario_hint(st, w, inf, t, now or 100)
    ORD.update(st, w, inf, (now or 100) + 1)
    return st, w, inf
  end
  C.ORDER_HINT_FORCE = true
  local st, w, inf = hint({ verb = "attack", pill = "6", force = "true" })
  local h = st.orders.held
  check("force: the held order is forced",
        h ~= nil and h.kind == "attack_pill" and h.tid == 5 and h.force == true,
        tostring(h and h.force))
  check("force: order_forced on the ordered pill",
        ATTACK.order_forced(st, { kind = "attack_pill", target_id = 5 }) == true, "false")
  check("force: not on another pill",
        ATTACK.order_forced(st, { kind = "attack_pill", target_id = 4 }) == false, "true")
  -- A repeat without force takes the force off.
  ORD.on_scenario_hint(st, w, inf, { verb = "attack", pill = "6" }, 300)
  check("force: a repeat without force ends it",
        st.orders.held ~= nil and not st.orders.held.force
        and ATTACK.order_forced(st, { kind = "attack_pill", target_id = 5 }) == false,
        tostring(st.orders.held and st.orders.held.force))
  st = hint({ verb = "attack", pill = "6" })
  check("force: no key, not forced",
        st.orders.held ~= nil and not st.orders.held.force, "forced")
  st = hint({ verb = "attack", player = "7", force = "true" })
  check("force: an attack on a tank is never forced",
        st.orders.held ~= nil and not st.orders.held.force, "forced")
  -- The armour floor is waived for a forced take, as for CHARGE NOW.
  local low = { armour = 0 }
  local hp = C.ATTACK_PILL_UNSAFE_HP_THRESHOLD
  check("force: armour floor waived on a forced take",
        ATTACK.armour_unsafe_for_pill_take(low, hp, false, { _order_forced = true }) == nil, "?")
  check("force: armour floor still applies to a take that is not forced",
        ATTACK.armour_unsafe_for_pill_take(low, hp, false, {}) ~= nil, "?")
  -- KEEL: the key is not read.
  C.ORDER_HINT_FORCE = false
  st = hint({ verb = "attack", pill = "6", force = "true" })
  check("ORDER_HINT_FORCE=false (keel): force is ignored",
        st.orders.held ~= nil and not st.orders.held.force
        and ATTACK.order_forced(st, { kind = "attack_pill", target_id = 5 }) == false, "forced")
  check("keel preset carries ORDER_HINT_FORCE = false",
        C.PRESETS.keel.ORDER_HINT_FORCE == false, tostring(C.PRESETS.keel.ORDER_HINT_FORCE))
  C.ORDER_HINT_ATTACK_PILL, C.ORDER_HINT_FORCE = saved_p, saved_f
end

-- THE obq LONG FORM IS RANGE-CHECKED (PR #510 review item 5).  A field out
-- of range drops the whole line: answered true, nothing queued.
do
  print("orders.lua — an obq long form with a field out of range is dropped")
  local saved = C.ORDER_HANDOFF_MAX_HOPS
  C.ORDER_HANDOFF_MAX_HOPS = 3
  local function rx(line)
    local st = ST()
    local ok = ORD.rx(2, line, 500, st)
    local q = (st.orders and st.orders.rx) or {}
    return ok, #q, q[1]
  end
  local r, n, e = rx("/info obq 1234 2 6 1234 1")
  check("obq long: a good line is queued as a relief",
        r == true and n == 1 and e.relief == true and e.hop == 2 and e.mask == 6
        and e.root == 1234 and e.asker == 1, tostring(n))
  r, n, e = rx("/info obq 1234 4 6 1234 1")
  check("obq long: hop at the cap + 1 (4 with 3 hops) is good", r == true and n == 1, tostring(n))
  r, n, e = rx("/info obq 0 1 1 0 0")
  check("obq long: oid and root 0 are good (a hash can be 0)", r == true and n == 1, tostring(n))
  local bad = {
    { "hop 0",                "/info obq 1234 0 6 1234 1" },
    { "hop past the cap + 1", "/info obq 1234 5 6 1234 1" },
    { "mask 0",               "/info obq 1234 2 0 1234 1" },
    { "mask bit 16",          "/info obq 1234 2 65536 1234 1" },
    { "root past any oid",    "/info obq 1234 2 6 16777213 1" },
    { "asker 16",             "/info obq 1234 2 6 1234 16" },
  }
  for _, b in ipairs(bad) do
    r, n = rx(b[2])
    check("obq long: " .. b[1] .. ": answered true, nothing queued",
          r == true and n == 0, tostring(r) .. " " .. tostring(n))
  end
  C.ORDER_HANDOFF_MAX_HOPS = 0
  r, n = rx("/info obq 1234 2 6 1234 1")
  check("obq long: hops off (keel 0): hop 2 is dropped", r == true and n == 0, tostring(n))
  r, n, e = rx("/info obq 1234")
  check("obq bare: still read as hop 1 from the sender",
        r == true and n == 1 and e.hop == 1 and e.asker == 2 and e.root == 1234, tostring(n))
  C.ORDER_HANDOFF_MAX_HOPS = saved
end

-- =========================================================================
-- BOT ORDER BIDS (2026-10-04, branch bot-order-bids).  Three changes:
--   1. a go-there order arrives on the square itself (ORDER_GOTO_ARRIVE_*)
--   2. the bid counts a refuel stop and an active fight (ORDER_BID_*)
--   3. shooting a pill is busy, and a holder can hand its job off
--      (ORDER_HANDOFF*)
-- =========================================================================
do
  _G.EVENT_PING, _G.PING_KIND_CAUTION, _G.PING_KIND_BOT_COMMAND = 13, 1, 5
  local K = C.PRESETS.keel

  print("orders.lua -- bot order bids: the knobs")
  local knobs = {
    { "ORDER_GOTO_ARRIVE_TILES",          0,    1 },
    { "ORDER_GOTO_ARRIVE_FALLBACK_TICKS", 100,  0 },
    { "ORDER_GOTO_ARRIVE_BLOCKED_RING",   true, false },
    { "ORDER_GOTO_FALLBACK_STALL",        true, false },
    { "ORDER_GOTO_RETARGET_UNREACHABLE",  true, false },
    { "GOTO_FAST_ARRIVE",                 false, false },
    { "ORDER_GOTO_BLOCKED_RELEASE",       true, false },
    { "STUCK_COLLAPSE_ACCUM",             true, false },
    { "STUCK_EXEMPT_REPOSITION_SHOOT",    true, false },
    { "STUCK_COLLAPSE_NEEDS_CLIP",        true, false },
    { "STUCK_COLLAPSE_BRAKE",             true, false },
    { "ORDER_BID_STOP_AWARE",             true, false },
    { "ORDER_BID_REFUEL_STOP_COST",       30,   0 },
    { "ORDER_BID_ENGAGED_COST",           30,   0 },
    { "ORDER_HANDOFF",                    true, false },
    { "ORDER_HANDOFF_PENALTY",            15,   0 },
    { "ORDER_HANDOFF_WAIT_TICKS",         100,  0 },
  }
  for _, k in ipairs(knobs) do
    check(k[1] .. " live = " .. tostring(k[2]), C[k[1]] == k[2], tostring(C[k[1]]))
    check(k[1] .. " keel = " .. tostring(k[3]), K[k[1]] == k[3], tostring(K[k[1]]))
  end

  -- ── 1. ARRIVAL IS THE SQUARE ───────────────────────────────────────────
  -- dbot's go-there is (22,24), in range of hostile pill 5, so arrival
  -- starts the decoy hold (h.arrived, h.hold).
  print("orders.lua -- bot order bids: a go-there order arrives on the square")
  local function arrived(b) local h = b.st.orders.held return h and h.arrived ~= nil end
  local b = dbot()
  arrive(b, 200, 23, 24)
  check("one square off: not arrived yet (ARRIVE_TILES 0)", not arrived(b), "arrived")
  arrive(b, 299, 23, 24)
  check("one square off for 99 ticks: still not arrived", not arrived(b), "arrived")
  arrive(b, 300, 23, 24)
  check("one square off for 100 ticks: the fallback arrives", arrived(b), "no")
  check("and the hold starts as on any arrival",
        b.st.orders.held.hold == true and said(b, "^decoying"),
        table.concat(b.st.orders.say or {}, " | "))
  b = dbot()
  arrive(b, 200, 22, 24)
  check("on the square: arrived at once", arrived(b), "no")
  b = dbot()
  arrive(b, 200, 23, 23)
  arrive(b, 250, 26, 24)
  check("leaving the one-square ring resets the timer",
        b.st.orders.held.near_since == nil, tostring(b.st.orders.held.near_since))
  arrive(b, 260, 23, 25)
  arrive(b, 340, 23, 25)
  check("back in the ring: the timer starts again (80 ticks, not arrived)",
        not arrived(b), "arrived")
  arrive(b, 360, 23, 25)
  check("back in the ring: 100 ticks after re-entry it arrives", arrived(b), "no")
  C.ORDER_GOTO_ARRIVE_FALLBACK_TICKS = 0
  b = dbot()
  arrive(b, 200, 23, 24); arrive(b, 400, 23, 24)
  check("fallback 0: one square off never arrives", not arrived(b), "arrived")
  C.ORDER_GOTO_ARRIVE_TILES, C.ORDER_GOTO_ARRIVE_FALLBACK_TICKS = 1, 0
  b = dbot()
  arrive(b, 200, 23, 24)
  check("keel (1, 0): one square off arrives at once", arrived(b), "no")
  C.ORDER_GOTO_ARRIVE_TILES, C.ORDER_GOTO_ARRIVE_FALLBACK_TICKS = 0, 100

  -- ── 1b. A BLOCKED SQUARE ARRIVES FROM THE RING (2026-10-14, Andrew) ────
  -- PR #510 review item 1: PillboxTag sends hunters onto a tank's square.
  -- In the one-square ring, a tank, a pill or a wall on the square means
  -- arrival at once.  The tank stands at (23,24), one square east of (22,24).
  print("orders.lua -- bot order bids: a blocked square arrives from the ring")
  local function tank_on(bb, pn, mx, my)
    table.insert(bb.inf.objects, { type = _G.OBJECT_TANK, idnum = pn,
      x = mx * 256 + 128, y = my * 256 + 128, info = 0x80 })
  end
  local function ended(bb) return bb.st.orders.held == nil end
  local sv_gt, sv_tm = _G.get_terrain, _G.TERRAIN_MASK
  local TMAP = {}
  _G.TERRAIN_MASK = 0x0F
  _G.get_terrain = function(mx, my) return TMAP[my * 256 + mx] or C.T_GRASS end
  b = dbot(); tank_on(b, 7, 22, 24)
  arrive(b, 200, 23, 24)
  check("ring + an enemy tank on the square: arrives at once and the order is over", ended(b), "held")
  b = dbot(); tank_on(b, 2, 22, 24)
  arrive(b, 200, 23, 24)
  check("ring + an ally tank on the square: arrives at once and the order is over", ended(b), "held")
  b = dbot(); tank_on(b, 1, 22, 24)
  arrive(b, 200, 23, 24)
  check("ring + an object with this bot's own number: not arrived", not arrived(b), "arrived")
  b = dbot(); b.w.pills[11] = { mx = 22, my = 24, owner = "friendly", health = 12 }
  arrive(b, 200, 23, 24)
  check("ring + a pill on the square: arrives at once and the order is over", ended(b), "held")
  b = dbot(); b.w.pills[11] = { mx = 22, my = 24, owner = "friendly", health = 12, in_tank = true }
  arrive(b, 200, 23, 24)
  check("ring + a carried pill (no square): not arrived", not arrived(b), "arrived")
  TMAP[24 * 256 + 22] = C.T_BUILDING
  b = dbot(); arrive(b, 200, 23, 24)
  check("ring + a wall on the square: arrives at once and the order is over", ended(b), "held")
  TMAP[24 * 256 + 22] = C.T_HALFBUILD
  b = dbot(); arrive(b, 200, 23, 24)
  check("ring + a damaged wall on the square: arrives at once and the order is over", ended(b), "held")
  TMAP[24 * 256 + 22] = nil
  b = dbot(); arrive(b, 200, 23, 24)
  check("ring + open grass: not arrived (timer only)", not arrived(b), "arrived")
  arrive(b, 299, 23, 24)
  check("ring + open grass for 99 ticks: still not arrived", not arrived(b), "arrived")
  arrive(b, 300, 23, 24)
  check("ring + open grass for 100 ticks: the fallback arrives", arrived(b), "no")
  b = dbot(); tank_on(b, 7, 22, 24)
  arrive(b, 200, 24, 24)
  check("two squares off with a tank on the square: not arrived", not arrived(b), "arrived")
  -- ORDER_GOTO_BLOCKED_RELEASE (2026-10-15, Andrew: "if it's blocked, just
  -- say you're there and move on to the next goal").  A blocked arrival
  -- ends the order on the same think: no hold, no "holding"/"decoying"
  -- line, and the go-there travel goal is cleared.  Keel false: the
  -- blocked arrival holds beside the square as before.
  b = dbot(); tank_on(b, 7, 22, 24)
  b.st.goal = { kind = "goto_tile", mx = 22, my = 24 }
  arrive(b, 200, 23, 24)
  check("blocked release: no hold is said",
        not said(b, "^decoying") and not said(b, "^holding"),
        table.concat(b.st.orders.say or {}, " | "))
  check("blocked release: the go-there goal is cleared",
        b.st.goal == nil or b.st.goal.kind ~= "goto_tile", tostring(b.st.goal and b.st.goal.kind))
  C.ORDER_GOTO_BLOCKED_RELEASE = false
  b = dbot(); tank_on(b, 7, 22, 24)
  arrive(b, 200, 23, 24)
  check("release knob off: a blocked arrival holds beside the square",
        arrived(b) and b.st.orders.held.hold == true and said(b, "^decoying"),
        table.concat(b.st.orders.say or {}, " | "))
  C.ORDER_GOTO_BLOCKED_RELEASE = true
  C.ORDER_GOTO_ARRIVE_BLOCKED_RING = false
  b = dbot(); tank_on(b, 7, 22, 24)
  arrive(b, 200, 23, 24)
  check("knob off: ring + tank on the square does not arrive at once",
        not arrived(b), "arrived")
  arrive(b, 300, 23, 24)
  check("knob off: the old fallback timer still arrives", arrived(b), "no")
  C.ORDER_GOTO_ARRIVE_BLOCKED_RING = true
  _G.get_terrain, _G.TERRAIN_MASK = sv_gt, sv_tm

  do
  -- ── 1c. THE FALLBACK COUNTS ONLY TICKS WITHOUT PROGRESS (2026-10-15) ───
  -- The square is (22,24); its centre is x = 22*256+128.  The tank sits in
  -- the ring on (23,24) at sub-square positions: wx is its world x.
  print("orders.lua -- bot order bids: the fallback counts only ticks without progress")
  local function at(bb, t, wx)
    bb.inf.tankx, bb.inf.tanky = wx, 24 * 256 + 128
    bb.st.orders.say = {}
    bb.st.tick = t
    ORD.update(bb.st, bb.w, bb.inf, t)
  end
  local FAR, MID, NEAR = 23 * 256 + 200, 23 * 256 + 128, 23 * 256 + 40
  b = dbot()
  at(b, 200, MID); at(b, 290, NEAR)
  at(b, 300, NEAR)
  check("closer at 290: the timer restarts, not arrived at 300", not arrived(b), "arrived")
  at(b, 389, NEAR)
  check("no progress since 290: not arrived at 389", not arrived(b), "arrived")
  at(b, 390, NEAR)
  check("no progress since 290: arrives at 390", arrived(b), "no")
  b = dbot()
  at(b, 200, MID); at(b, 250, FAR); at(b, 300, MID)
  check("back and forth beside the square (no new closest): arrives at 300",
        arrived(b), "no")
  C.ORDER_GOTO_FALLBACK_STALL = false
  b = dbot()
  at(b, 200, MID); at(b, 290, NEAR); at(b, 300, NEAR)
  check("knob off: the timer runs from the first think in the ring", arrived(b), "no")
  C.ORDER_GOTO_FALLBACK_STALL = true

  end
  do
  -- ── 1d. NO ROUTE TO THE SQUARE: THE NEAREST SQUARE THAT HAS ONE ─────────
  -- Stub route search: slate 2 is a finished KIND_NORMAL slate started on
  -- land at (10,10) at tick STARTED; COST holds the squares it reached.  The
  -- tank stands on (30,30), which the slate reaches unless a test says not.
  print("orders.lua -- bot order bids: an unreachable square is swapped for the nearest reachable one")
  -- The search reads the terrain (ORDER_GOTO_DRY_LAND): grass everywhere.
  local sv_gt1, sv_tm1 = _G.get_terrain, _G.TERRAIN_MASK
  _G.get_terrain = function() return C.T_GRASS end
  _G.TERRAIN_MASK = _G.TERRAIN_MASK or 0x0f
  local sv_st, sv_ca = cpf.dijkstra_status, cpf.dijkstra_cost_at
  local COST, SRC, SB, DONE, STARTED = {}, { 10, 10 }, 0, true, 150
  cpf.dijkstra_status = function(sl)
    if sl ~= 2 then return false, false end
    return false, DONE, cpf.KIND_NORMAL, STARTED, STARTED, 0, 0, SRC[1], SRC[2], SB, 1.0
  end
  cpf.dijkstra_cost_at = function(sl, x, y)
    return (sl == 2 and COST[y * 256 + x]) or 1e30
  end
  local function reset(t)
    COST, SRC, SB, DONE, STARTED = { [30 * 256 + 30] = 60 }, { 10, 10 }, 0, true, 150
    for k, v in pairs(t or {}) do COST[k] = v end
  end
  local function tgt(bb) local h = bb.st.orders.held return h.mx .. "," .. h.my end
  -- (22,24) reached: nothing changes, and the check is done.
  reset({ [24 * 256 + 22] = 40 })
  b = dbot(); arrive(b, 200, 30, 30)
  check("square reached: the order keeps (22,24)", tgt(b) == "22,24", tgt(b))
  check("square reached: checked once", b.st.orders.held.reach_checked == true, "no")
  -- (22,24) not reached; ring 1 has (21,24) cost 50 and (23,25) cost 30;
  -- ring 2 has (20,24) cost 1.  The nearest ring wins, then the cheaper.
  reset({ [24 * 256 + 21] = 50, [25 * 256 + 23] = 30, [24 * 256 + 20] = 1 })
  b = dbot(); arrive(b, 200, 30, 30)
  check("no route: the order moves to (23,25), nearest ring then cheapest",
        tgt(b) == "23,25", tgt(b))
  check("no route: the asked square is kept",
        b.st.orders.held.asked_mx == 22 and b.st.orders.held.asked_my == 24, "?")
  check("no route: the travel lock points at the new square",
        b.st.goal.kind == "goto_tile" and b.st.goal.mx == 23 and b.st.goal.my == 25
        and b.st.command_goal.mx == 23 and b.st.command_goal.my == 25,
        tostring(b.st.goal.mx) .. "," .. tostring(b.st.goal.my))
  COST[25 * 256 + 23] = nil
  arrive(b, 210, 30, 30)
  check("checked once: a later change in the search does not move it again",
        tgt(b) == "23,25", tgt(b))
  arrive(b, 220, 23, 25)
  check("on the new square: arrived", b.st.orders.held.arrived ~= nil, "no")
  -- The slate's own source square reads as unreached; it counts as reached.
  reset(); SRC = { 22, 24 }
  b = dbot(); arrive(b, 200, 30, 30)
  check("the square is the search's source: kept", tgt(b) == "22,24", tgt(b))
  -- No finished slate in this mode: wait, ask again on the next think.
  reset({ [25 * 256 + 23] = 30 }); SB = 1
  b = dbot(); arrive(b, 200, 30, 30)
  check("slate started afloat, tank on land: not checked yet",
        tgt(b) == "22,24" and not b.st.orders.held.reach_checked, tgt(b))
  SB = 0; DONE = false
  arrive(b, 210, 30, 30)
  check("slate still running: not checked yet",
        tgt(b) == "22,24" and not b.st.orders.held.reach_checked, tgt(b))
  DONE = true
  arrive(b, 220, 30, 30)
  check("slate finished: the order moves", tgt(b) == "23,25", tgt(b))
  -- A slate started before the order may not have a map change the script
  -- made: wait for a newer one.
  reset({ [25 * 256 + 23] = 30 }); STARTED = 0
  b = dbot(); arrive(b, 200, 30, 30)
  check("slate started before the order: not checked yet",
        tgt(b) == "22,24" and not b.st.orders.held.reach_checked, tgt(b))
  STARTED = b.st.orders.held.since
  arrive(b, 210, 30, 30)
  check("slate started on the order's tick: the order moves", tgt(b) == "23,25", tgt(b))
  -- A slate that does not reach the tank's own square is from other ground
  -- (the tank was moved, or it is from before a death): it is not used.
  reset({ [25 * 256 + 23] = 30 }); COST[30 * 256 + 30] = nil; SRC = { 5, 5 }
  b = dbot(); arrive(b, 200, 30, 30)
  check("slate does not reach the tank: not checked yet",
        tgt(b) == "22,24" and not b.st.orders.held.reach_checked, tgt(b))
  SRC = { 30, 30 }
  arrive(b, 210, 30, 30)
  check("slate started on the tank's square: used, the order moves",
        tgt(b) == "23,25", tgt(b))
  -- Only the long slates (2 and 3) are read: a short slate is land-only
  -- for a tank on land, and a square across water reads as no route there.
  reset({ [25 * 256 + 23] = 30 })
  local sv_st2, sv_ca2 = cpf.dijkstra_status, cpf.dijkstra_cost_at
  cpf.dijkstra_status = function(sl)
    if sl ~= 0 then return false, false end
    return false, true, cpf.KIND_NORMAL, STARTED, STARTED, 0, 0, SRC[1], SRC[2], SB, 1.0
  end
  cpf.dijkstra_cost_at = function(sl, x, y)
    return (sl == 0 and COST[y * 256 + x]) or 1e30
  end
  b = dbot(); arrive(b, 200, 30, 30)
  check("only a short slate has finished: not checked yet",
        tgt(b) == "22,24" and not b.st.orders.held.reach_checked, tgt(b))
  cpf.dijkstra_status, cpf.dijkstra_cost_at = sv_st2, sv_ca2
  C.ORDER_GOTO_RETARGET_UNREACHABLE = false
  reset({ [25 * 256 + 23] = 30 })
  b = dbot(); arrive(b, 200, 30, 30)
  check("knob off: the order keeps its square", tgt(b) == "22,24", tgt(b))
  C.ORDER_GOTO_RETARGET_UNREACHABLE = true
  cpf.dijkstra_status, cpf.dijkstra_cost_at = sv_st, sv_ca
  _G.get_terrain, _G.TERRAIN_MASK = sv_gt1, sv_tm1
  end

  -- ── 2. THE BID COUNTS A REFUEL STOP AND A FIGHT ─────────────────────────
  -- Me at (10,10).  Friendly base #4 at (50,50).  Target (20,70).  The cost
  -- functions fall back to Manhattan x 4 here (no slate, no terrain).
  --   path      = (10+60)*4 = 280
  --   to_base   = (40+40)*4 = 320
  --   from_base = (30+20)*4 = 200
  --   detour    = 320 + 200 - 280 = 240, fill 30: total = 550
  -- These numbers are Manhattan: C.RANGE_EUCLID off for this section; the
  -- knob-on numbers are checked at its end.
  print("orders.lua -- bot order bids: the bid counts a refuel stop and a fight")
  local sv_range_euclid = C.RANGE_EUCLID
  C.RANGE_EUCLID = false
  local spec = { kind = "goto_tile", tkind = "here", mx = 20, my = 70, needs_shells = true }
  local function bid(extra, goal, sp)
    local st, w, inf = ST(), W(), I(extra)
    st.goal = goal or {}
    return ORD.bid_cost(st, w, inf, sp or spec)
  end
  local c, t = bid()
  check("full tank: the bid is the path (280)", c == 280 and t.detour == 0
        and t.fill == 0 and t.engaged == 0 and t.stop == nil, ORD.bid_terms_str(t))
  c, t = bid({ shells = 5 })
  check("low shells, order needs shells: a stop at base #4",
        t.stop == "shells" and t.base == 4, ORD.bid_terms_str(t))
  if t.est == "mdist" then
    check("low shells: path 280 + detour 240 + fill 30 = 550",
          c == 550 and t.to_base == 320 and t.from_base == 200 and t.detour == 240
          and t.fill == 30, ORD.bid_terms_str(t))
  end
  check("total = path + detour + fill + engaged",
        t.total == t.path + t.detour + t.fill + t.engaged and c == t.total, ORD.bid_terms_str(t))
  check("detour = to_base + from_base - path",
        t.detour == t.to_base + t.from_base - t.path, ORD.bid_terms_str(t))
  do
    -- The base -> target leg is an estimate; a real path dearer than both
    -- legs together must not make the stop pay the bot.
    local sv_tc = ORD.travel_cost
    ORD.travel_cost = function() return 1000 end
    local c2, t2 = bid({ shells = 5 })
    ORD.travel_cost = sv_tc
    check("a stop never costs less than no stop: detour floored at 0",
          t2.stop == "shells" and t2.detour == 0 and c2 == 1000 + t2.fill,
          ORD.bid_terms_str(t2))
  end
  local s = ORD.bid_terms_str(t)
  check("the log terms show every term",
        s:find("path=280", 1, true) and s:find("refuel=shells", 1, true)
        and s:find("base#4", 1, true) and s:find("to_base=", 1, true)
        and s:find("from_base=", 1, true) and s:find("detour=", 1, true)
        and s:find("fill=30", 1, true) and s:find("total=" .. c, 1, true), s)
  local nosh = { kind = "goto_tile", tkind = "here", mx = 20, my = 70 }
  c, t = bid({ shells = 5 }, nil, nosh)
  check("low shells, order needs none (ORDER_REFUEL_SKIP_NO_SHELLS): no stop",
        c == 280 and t.stop == nil, ORD.bid_terms_str(t))
  -- The bare-need rule (ORDER_OBEY_NOW) is tested in its own block below.
  C.ORDER_OBEY_NOW = false
  C.ORDER_REFUEL_SKIP_NO_SHELLS = false
  c, t = bid({ shells = 5 }, nil, nosh)
  check("SKIP_NO_SHELLS off: low shells always stop", t.stop == "shells", ORD.bid_terms_str(t))
  C.ORDER_REFUEL_SKIP_NO_SHELLS = true
  c, t = bid({ armour = C.ARMOUR_LOW }, nil, nosh)
  check("armour at ARMOUR_LOW: a stop, even for an order that needs no shells",
        t.stop == "armour" and t.base == 4 and c > 280, ORD.bid_terms_str(t))
  c, t = bid({ armour = C.ARMOUR_LOW + 1 }, nil, nosh)
  check("armour above ARMOUR_LOW: no stop", t.stop == nil and c == 280, ORD.bid_terms_str(t))
  C.ORDER_OBEY_NOW = true
  c, t = bid({ armour = C.ARMOUR_LOW }, nil, nosh)
  check("OBEY_NOW: armour at ARMOUR_LOW is no reason to stop", t.stop == nil and c == 280, ORD.bid_terms_str(t))
  c, t = bid({ armour = C.ARMOUR_CRITICAL }, nil, nosh)
  check("OBEY_NOW: armour at ARMOUR_CRITICAL stops", t.stop == "armour", ORD.bid_terms_str(t))
  do
    local st, w, inf = ST(), W(), I({ shells = 5 })
    w.bases[4].owner = "neutral"
    c, t = ORD.bid_cost(st, w, inf, spec)
    check("no friendly base: the stop is marked, nothing added",
          t.stop == "shells,nobase" and c == 280 and t.detour == 0 and t.fill == 0,
          ORD.bid_terms_str(t))
    w = W()
    w.bases[4].obs_tick, w.bases[4].obs_shells, w.bases[4].obs_armour = 50, 0, 0
    c, t = ORD.bid_cost(st, w, inf, spec)
    check("a base seen empty is skipped", t.stop == "shells,nobase", ORD.bid_terms_str(t))
  end
  do
    -- THE REFUEL GOAL'S BASE RULES (U.refuel_base_verdict).  The stop's
    -- reason is the one resource we need.  ST() is at tick 100; a base seen
    -- at tick 50 is fresh (50 < REFUEL_OBS_STALE).  Base #4: to_base = 320.
    local function seen(st_tick, sh, arm, obs_tick, why_extra, sp)
      local st, w, inf = ST(), W(), I(why_extra or { shells = 5 })
      st.tick = st_tick
      w.bases[4].obs_tick, w.bases[4].obs_shells, w.bases[4].obs_armour = obs_tick or 50, sh, arm
      return ORD.bid_cost(st, w, inf, sp or spec)
    end
    c, t = seen(100, 0, 40)
    check("shells stop: a base seen with 0 shells but armour is skipped (empty)",
          t.stop == "shells,nobase", ORD.bid_terms_str(t))
    c, t = seen(1000, 0, 40)
    check("shells stop: 0 shells is skipped even when the sighting is old",
          t.stop == "shells,nobase", ORD.bid_terms_str(t))
    c, t = seen(100, 0, 40, nil, { armour = C.ARMOUR_CRITICAL }, nosh)
    check("armour stop: a base with armour but 0 shells is used, no markup",
          t.stop == "armour" and t.base == 4 and t.to_base == 320, ORD.bid_terms_str(t))
    c, t = seen(100, 1, 40)
    check("shells stop: a fresh 1-shell base is skipped (low_stock)",
          t.stop == "shells,nobase", ORD.bid_terms_str(t))
    c, t = seen(100, C.REFUEL_MIN_STOCK - 1, 40)
    check("shells stop: a fresh base just under REFUEL_MIN_STOCK is skipped",
          t.stop == "shells,nobase", ORD.bid_terms_str(t))
    c, t = seen(100, C.REFUEL_MIN_STOCK, 40)
    check("shells stop: a fresh base at REFUEL_MIN_STOCK is used, no markup",
          t.stop == "shells" and t.base == 4 and t.to_base == 320, ORD.bid_terms_str(t))
    c, t = seen(100, 14, 40)
    check("shells stop: a fresh 14-shell base is used, no markup",
          t.stop == "shells" and t.base == 4 and t.to_base == 320, ORD.bid_terms_str(t))
    c, t = seen(100, 40, 1)
    check("shells stop: low armour at the base does not matter (no skip, no markup)",
          t.stop == "shells" and t.base == 4 and t.to_base == 320, ORD.bid_terms_str(t))
    c, t = seen(100, 40, 1, nil, { armour = C.ARMOUR_CRITICAL }, nosh)
    check("armour stop: a fresh 1-armour base is skipped (low_stock)",
          t.stop == "armour,nobase", ORD.bid_terms_str(t))
    c, t = seen(50 + C.REFUEL_OBS_STALE, 1, 40)
    check("shells stop: a 1-shell sighting REFUEL_OBS_STALE old is used, no markup",
          t.stop == "shells" and t.base == 4 and t.to_base == 320, ORD.bid_terms_str(t))
    c, t = seen(49 + C.REFUEL_OBS_STALE, 1, 40)
    check("shells stop: one tick younger, it is still skipped",
          t.stop == "shells,nobase", ORD.bid_terms_str(t))
    -- Tick 0: low_stock waits for now > 0, the markup does not, the same as
    -- the refuel goal.  The one way the markup shows with a single need.
    c, t = seen(0, 1, 40, 0)
    check("tick 0: a 1-shell base is not skipped but costs x REFUEL_LOW_SHELLS_MULT",
          t.stop == "shells" and t.base == 4
          and math.abs(t.to_base - 320 * C.REFUEL_LOW_SHELLS_MULT) < 1e-6, ORD.bid_terms_str(t))
    -- Two friendly bases: the nearer one is skipped, the farther one wins.
    local st, w, inf = ST(), W(), I({ shells = 5 })
    w.bases[6] = { mx = 10, my = 40, owner = "friendly" }
    c, t = ORD.bid_cost(st, w, inf, spec)
    check("two bases: the nearer base #6 is the stop (to_base 120)",
          t.base == 6 and t.to_base == 120, ORD.bid_terms_str(t))
    w.bases[6].obs_tick, w.bases[6].obs_shells, w.bases[6].obs_armour = 50, 2, 40
    c, t = ORD.bid_cost(st, w, inf, spec)
    check("two bases: a fresh 2-shell #6 is skipped, the stop is #4",
          t.base == 4 and t.to_base == 320, ORD.bid_terms_str(t))
  end
  c, t = bid(nil, { kind = "attack_tank" })
  check("fighting a tank: + 30", c == 310 and t.engaged == 30, ORD.bid_terms_str(t))
  check("the log terms show engaged", ORD.bid_terms_str(t):find("engaged=30", 1, true), ORD.bid_terms_str(t))
  c, t = bid(nil, { kind = "kill_lgm" })
  check("hunting a builder: + 30", c == 310 and t.engaged == 30, ORD.bid_terms_str(t))
  c, t = bid(nil, { kind = "attack_pill" })
  check("a pill is not a fight with a tank: + 0", c == 280 and t.engaged == 0, ORD.bid_terms_str(t))
  c, t = bid({ shells = 5 }, { kind = "attack_tank" })
  check("both: path + detour + fill + engaged",
        c == t.path + t.detour + 30 + 30 and t.engaged == 30 and t.fill == 30, ORD.bid_terms_str(t))
  C.ORDER_BID_STOP_AWARE = false
  c, t = bid({ shells = 5, armour = 1 }, { kind = "attack_tank" })
  check("ORDER_BID_STOP_AWARE=false (keel): the bid is the path only",
        c == 280 and t.stop == nil and t.engaged == 0, ORD.bid_terms_str(t))
  C.ORDER_BID_STOP_AWARE = true
  C.ORDER_BID_REFUEL_STOP_COST, C.ORDER_BID_ENGAGED_COST = 0, 0
  c, t = bid({ shells = 5 }, { kind = "attack_tank" })
  check("keel costs (0, 0): the detour stays, fill and engaged are 0",
        t.fill == 0 and t.engaged == 0 and c == t.path + t.detour, ORD.bid_terms_str(t))
  C.ORDER_BID_REFUEL_STOP_COST, C.ORDER_BID_ENGAGED_COST = 30, 30

  -- The auction with it, on an order that needs shells: a ping on hostile
  -- pill 5 at (20,20).  A at (15,15) is near but low on shells; B at (45,20)
  -- is full.  A: path (5+5)*4 = 40, stop at base #4 (50,50): to_base
  -- (35+35)*4 = 280 + from_base (30+30)*4 = 240 + fill 30 = 550.
  -- B: path 25*4 = 100.  B wins; with the knob off A wins on 40.
  local function stop_race()
    local a, bb = BOT(1, 15, 15), BOT(2, 45, 20)
    a.inf.shells = 5
    local all = { a, bb }
    for _, x in ipairs(all) do gping(x, 300, 20, 20) end
    pumpn(all, 300)
    for tt = 301, 315 do upd(all, tt); pumpn(all, tt) end
    return a, bb
  end
  local ra, rb = stop_race()
  check("setup: the ping is a pill attack (needs shells)",
        rb.st.orders.held and rb.st.orders.held.needs_shells == true,
        tostring(rb.st.orders.held and rb.st.orders.held.kind))
  check("low-shells near bot vs full far bot: the full bot wins",
        rb.st.orders.held ~= nil and ra.st.orders.held == nil,
        tostring(ra.st.orders.held and ra.st.orders.held.oid))
  C.ORDER_BID_STOP_AWARE = false
  ra, rb = stop_race()
  check("keel: the near bot wins on path alone",
        ra.st.orders.held ~= nil and rb.st.orders.held == nil,
        tostring(rb.st.orders.held and rb.st.orders.held.oid))
  C.ORDER_BID_STOP_AWARE = true
  -- C.RANGE_EUCLID on: the fallback is straight line x 4.
  --   path      = sqrt(10^2 + 60^2) x 4 = 243.3
  --   to_base   = sqrt(40^2 + 40^2) x 4 = 226.3
  --   from_base = sqrt(30^2 + 20^2) x 4 = 144.2
  --   detour    = 226.3 + 144.2 - 243.3 = 127.2, fill 30
  C.RANGE_EUCLID = true
  do
    local function near(a, b) return a and math.abs(a - b) < 0.05 end
    local c3, t3 = bid()
    check("RANGE_EUCLID on, full tank: the bid is the straight-line path (243.3)",
          near(c3, 243.31) and t3.detour == 0, ORD.bid_terms_str(t3))
    c3, t3 = bid({ shells = 5 })
    if t3.est == "mdist" then
      check("RANGE_EUCLID on, low shells: 243.3 + detour 127.2 + fill 30 = 400.5",
            near(t3.to_base, 226.27) and near(t3.from_base, 144.22)
            and near(t3.detour, 127.18) and t3.fill == 30 and near(c3, 400.49),
            ORD.bid_terms_str(t3))
    end
  end
  C.RANGE_EUCLID = sv_range_euclid

  -- ── 3a. SHOOTING A PILL IS BUSY ────────────────────────────────────────
  print("orders.lua -- bot order bids: a bot shooting a pill is busy")
  local SHOOT = { "kill_hardline", "charge", "engage", "swerve", "shoot_pill", "heat_pill" }
  local SETUP = { "select_pill", "plan_position", "gather_trees", "approach",
                  "build_walls", "blitz_wait", "aim", "detree", "in_range_creep",
                  "loiter", "post_engage", "rush" }
  local inf = I()
  for _, sub in ipairs(SHOOT) do
    local st = ST(); st.goal = { kind = "attack_pill", substate = sub }
    local bz, why = ORD.busy(st, inf)
    check("attack_pill/" .. sub .. ": Busy (taking pill)", bz and why == "taking pill", tostring(why))
  end
  for _, sub in ipairs(SETUP) do
    local st = ST(); st.goal = { kind = "attack_pill", substate = sub }
    local bz, why = ORD.busy(st, inf)
    check("attack_pill/" .. sub .. ": not busy for a pill", why ~= "taking pill", tostring(why))
  end
  do
    local st = ST(); st.goal = { kind = "attack_base", substate = "engage" }
    local _, why = ORD.busy(st, inf)
    check("engage on a base is not a pill take", why ~= "taking pill", tostring(why))
    st.goal = { kind = "attack_pill", substate = "engage" }
    _, why = ORD.busy(st, inf, true)
    check("a caution retreat is never refused for a pill take", why ~= "taking pill", tostring(why))
    C.ORDER_HANDOFF = false
    _, why = ORD.busy(st, inf)
    check("ORDER_HANDOFF=false (keel): shooting a pill is not busy", why ~= "taking pill", tostring(why))
    C.ORDER_HANDOFF = true
  end

  -- ── 3b. THE HANDOFF ────────────────────────────────────────────────────
  -- A at (32,32) holds a person's go-there X at (35,35).  B is free and far
  -- at (90,90).  A new go-there Z comes at (30,40): A bids (2+8)*4 + 15 = 55,
  -- B bids (60+50)*4 = 440.  A wins Z, asks for relief on X, B takes X.
  print("orders.lua -- bot order bids: a holder hands its job off")
  local function run(all, from, to)
    for tt = from, to do upd(all, tt); pumpn(all, tt) end
  end
  local function held(x) return x.st.orders.held and x.st.orders.held.oid end
  -- Copies of the no-free-bot section's helpers (they are local to it).
  local function own_job(q, t0, mx, my)
    gping(q, t0, mx, my)
    settle(q, t0 + 1, t0 + 15)
    q.st.orders.out, q.st.orders.say = {}, {}
    return q.st.orders.held and q.st.orders.held.oid
  end
  local function ping_all(al, t0, mx, my)
    for _, q in ipairs(al) do gping(q, t0, mx, my) end
    local zz = nil
    for _, q in ipairs(al) do for oid in pairs(q.st.orders.auctions) do zz = oid end end
    pumpn(al, t0); upd(al, t0 + 1); pumpn(al, t0 + 1); upd(al, t0 + 2); pumpn(al, t0 + 2)
    return zz
  end
  local function sayings(al)
    local out = {}
    for _, q in ipairs(al) do
      out[#out + 1] = "p" .. q.pn .. ": " .. table.concat(q.st.orders.say or {}, " | ")
    end
    return table.concat(out, " / ")
  end
  -- The handoff lines only ("Leaving", "Going to", "Covering"): the acks
  -- pick a random word.
  local function leaves(al)
    local out = {}
    for _, q in ipairs(al) do
      for _, l in ipairs(q.st.orders.say or {}) do
        if l:find("Leaving", 1, true) or l:find("^Going to") or l:find("^Covering") then
          out[#out + 1] = "p" .. q.pn .. ": " .. l
        end
      end
    end
    return table.concat(out, " / ")
  end
  local function rig(bx, by)
    local a, bb = BOT(1, 32, 32), BOT(2, bx or 90, by or 90)
    local all = { a, bb }
    local x = ping_all(all, 100, 35, 35)
    run(all, 103, 120)
    for _, q in ipairs(all) do q.st.orders.say = {} end
    return a, bb, all, x
  end
  local function new_ping(all, t, mx, my)
    for _, q in ipairs(all) do gping(q, t, mx or 30, my or 40) end
    local z = nil
    for _, q in ipairs(all) do for oid in pairs(q.st.orders.auctions) do z = oid end end
    pumpn(all, t)
    return z
  end
  local a, bb, all, x = rig()
  check("setup: A holds X, B is free", held(a) == x and held(bb) == nil, tostring(held(a)))
  local z = new_ping(all, 300)
  local abid = nil
  for _, m in ipairs(all[1].st.orders.out or {}) do abid = abid or m end
  run(all, 301, 301)
  check("A bid a normal bid + 15 and won: it asks for relief on X",
        a.st.orders.handoff ~= nil and a.st.orders.handoff.new_oid == z
        and a.st.orders.handoff.old_oid == x, tostring(a.st.orders.handoff))
  check("while it waits A still holds X", held(a) == x, tostring(held(a)))
  check("B names A the winner of Z", bb.st.orders.claims[z] and bb.st.orders.claims[z].pn == 1,
        tostring(bb.st.orders.claims[z] and bb.st.orders.claims[z].pn))
  run(all, 302, 340)
  check("B takes X (the relief)", held(bb) == x, tostring(held(bb)))
  check("A takes Z once B claimed X", held(a) == z and a.st.orders.handoff == nil, tostring(held(a)))
  check("A says 'Going to goto, need cover on goto' and nothing more",
        said(a, "^Going to goto, need cover on goto$") and not said(a, "Leaving")
        and #a.st.orders.say == 1, sayings(all))
  check("B says 'Covering goto for <A>' and no ack",
        said(bb, "^Covering goto for %S+$") and #bb.st.orders.say == 1, sayings(all))
  check("every order has one holder: X = B, Z = A",
        a.st.orders.claims[x] and a.st.orders.claims[x].pn == 2
        and bb.st.orders.claims[z] and bb.st.orders.claims[z].pn == 1,
        tostring(a.st.orders.claims[x] and a.st.orders.claims[x].pn))
  check("nobody says All bots busy", said_n(all, "^All bots busy$") == 0, sayings(all))
  run(all, 341, 400)
  check("it stays settled", held(bb) == x and held(a) == z, tostring(held(bb)) .. "/" .. tostring(held(a)))

  -- Determinism: the same rig twice gives the same lines.
  local function trace()
    local a2, b2, all2 = rig()
    local z2 = new_ping(all2, 300)
    run(all2, 301, 400)
    return leaves(all2) .. "#" .. tostring(held(a2)) .. "#" .. tostring(held(b2)), z2
  end
  local t1 = trace()
  local t2 = trace()
  check("the handoff is the same on every run", t1 == t2, t1 .. " ~= " .. t2)

  -- A long job: A's order on pill 5 is older than ORDER_FOCUS_TICKS, so B
  -- forgot it (o.retired keeps it).  B never takes it on its own, but a
  -- relief brings it back and B takes it.
  do
    local a6, b6 = BOT(1, 32, 32), BOT(2, 90, 90)
    local al = { a6, b6 }
    local xo = ping_all(al, 100, 20, 20)
    run(al, 103, 120)
    -- Age B's copy past ORDER_FOCUS_TICKS (an order's own clock would end it
    -- first in this rig), then let the prune run.
    local FOC = 0
    b6.st.orders.known[xo].tick = 130 - (C.ORDER_FOCUS_TICKS or 3000) - 1
    -- A group order: the bot count must outlive the retire.
    b6.st.orders.known[xo].want = 2
    run(al, 131, 140)
    check("old job: B has forgotten A's pill order, and keeps it retired",
          held(a6) == xo and b6.st.orders.known[xo] == nil
          and b6.st.orders.retired and b6.st.orders.retired[xo] ~= nil
          and held(b6) == nil, tostring(b6.st.orders.known[xo]))
    check("old job: the retired entry keeps the order's want",
          b6.st.orders.retired and b6.st.orders.retired[xo]
          and b6.st.orders.retired[xo].want == 2,
          tostring(b6.st.orders.retired and b6.st.orders.retired[xo]
                   and b6.st.orders.retired[xo].want))
    local zo = new_ping(al, 300 + FOC)
    run(al, 301 + FOC, 340 + FOC)
    check("old job: the relief brings it back, B takes it, A takes Z",
          held(b6) == xo and held(a6) == zo, tostring(held(b6)) .. "/" .. tostring(held(a6)))
    check("old job: the order comes back with its want",
          b6.st.orders.known[xo] and (b6.st.orders.known[xo].want or 1) >= 2,
          tostring(b6.st.orders.known[xo] and b6.st.orders.known[xo].want))
    check("old job: the retired entry is gone",
          not (b6.st.orders.retired and b6.st.orders.retired[xo]), "kept")
  end
  do
    local K0 = C.ORDER_HANDOFF
    C.ORDER_HANDOFF = false
    local a6, b6 = BOT(1, 32, 32), BOT(2, 90, 90)
    local al = { a6, b6 }
    local xo = ping_all(al, 100, 20, 20)
    run(al, 103, 120)
    new_ping(al, 300)
    run(al, 301, 320)
    check("ORDER_HANDOFF=false (keel): nothing is retired",
          b6.st.orders.retired == nil or b6.st.orders.retired[xo] == nil, "retired")
    C.ORDER_HANDOFF = K0
  end

  -- Timeout: B is busy escaping, so nobody relieves A.
  a, bb, all, x = rig()
  bb.st.stuck_for = 10000
  z = new_ping(all, 300)
  run(all, 301, 395)
  check("no relief yet: A still holds X and waits", held(a) == x and a.st.orders.handoff ~= nil,
        tostring(held(a)))
  check("no relief: nobody says All bots busy", said_n(all, "^All bots busy$") == 0, sayings(all))
  run(all, 396, 420)
  check("100 ticks with no relief: A takes Z", held(a) == z and a.st.orders.handoff == nil,
        tostring(held(a)))
  check("and says 'No cover. Leaving goto for goto', no ack",
        said(a, "^No cover%. Leaving goto for goto$") and #a.st.orders.say == 2, sayings(all))
  check("X is dropped everywhere", a.st.orders.known[x] == nil and bb.st.orders.known[x] == nil,
        tostring(bb.st.orders.known[x]))

  -- Z is cancelled while A waits: A keeps X and claims it again.
  a, bb, all, x = rig(); bb.st.stuck_for = 10000
  z = new_ping(all, 300); run(all, 301, 320)
  check("setup: A is waiting on Z", a.st.orders.handoff ~= nil, "no handoff")
  ORD.rx(0, "/info obx " .. z, 321, a.st); ORD.rx(0, "/info obx " .. z, 321, bb.st)
  a.st.orders.out = {}
  run(all, 322, 330)
  check("Z cancelled: A keeps X, no handoff", held(a) == x and a.st.orders.handoff == nil,
        tostring(held(a)))
  check("B still names A the holder of X",
        bb.st.orders.gclaims[x] and bb.st.orders.gclaims[x][1] ~= nil, "?")

  -- X is cancelled while A waits: A takes Z at once.
  a, bb, all, x = rig(); bb.st.stuck_for = 10000
  z = new_ping(all, 300); run(all, 301, 320)
  ORD.rx(0, "/info obx " .. x, 321, a.st); ORD.rx(0, "/info obx " .. x, 321, bb.st)
  run(all, 322, 325)
  check("X cancelled: A takes Z at once", held(a) == z and a.st.orders.handoff == nil,
        tostring(held(a)))

  -- Another bot claims Z while A waits: A keeps X.
  a, bb, all, x = rig(); bb.st.stuck_for = 10000
  z = new_ping(all, 300); run(all, 301, 320)
  ORD.rx(3, "/info obc " .. z .. " 10", 321, a.st)
  run(all, 322, 330)
  check("another bot claimed Z: A keeps X", held(a) == x and a.st.orders.handoff == nil,
        tostring(held(a)))

  -- 2026-10-14 (PR #510 review item 2): Z IS FOR SEVERAL BOTS.  The other
  -- winners' claims on Z fill the other slots; they are not rivals.  The
  -- handoff reads Z's slot count (here the ping anchor: a 4-slot ping).
  print("orders.lua -- bot order bids: a handoff onto an order for several bots")
  check("a one-bot Z: the handoff keeps want 1", (function()
          local a0, _, al0 = rig(); al0[2].st.stuck_for = 10000
          new_ping(al0, 300); run(al0, 301, 305)
          return a0.st.orders.handoff ~= nil and a0.st.orders.handoff.want == 1
        end)(), "?")
  local function claims_on(q, oid, pns, t)
    for _, pn in ipairs(pns) do ORD.rx(pn, "/info obc " .. oid .. " 10", t, q.st) end
  end
  local function out_has(q, line)
    for _, m in ipairs(q.st.orders.out or {}) do if m == line then return true end end
    return false
  end
  -- (a) 4 slots, 3 other claims: A keeps waiting, then goes on the relief.
  a, bb, all, x = rig(); bb.st.stuck_for = 10000
  z = new_ping(all, 300); run(all, 301, 320)
  a.st.orders.anchors[z].want = 4
  claims_on(a, z, { 3, 4, 5 }, 321)
  run(all, 322, 330)
  check("4-slot Z, 3 other claims: A still waits on Z and holds X",
        held(a) == x and a.st.orders.handoff ~= nil
        and a.st.orders.handoff.new_oid == z, tostring(held(a)))
  ORD.rx(2, "/info obc " .. x .. " 10", 331, a.st)
  run(all, 332, 335)
  check("4-slot Z, 3 other claims: the relief comes and A takes Z",
        held(a) == z and a.st.orders.handoff == nil, tostring(held(a)))
  -- (b) The relief and the other claims land in the same pass.
  a, bb, all, x = rig(); bb.st.stuck_for = 10000
  z = new_ping(all, 300); run(all, 301, 320)
  a.st.orders.anchors[z].want = 4
  claims_on(a, z, { 3, 4, 5 }, 321)
  ORD.rx(2, "/info obc " .. x .. " 10", 321, a.st)
  upd({ a }, 322)
  check("relief in the same pass, Z has a free slot: A takes Z (not nothing)",
        held(a) == z and a.st.orders.handoff == nil, tostring(held(a)))
  -- (c) Every slot full of other bots: A gives Z up and keeps X (as before).
  a, bb, all, x = rig(); bb.st.stuck_for = 10000
  z = new_ping(all, 300); run(all, 301, 320)
  a.st.orders.anchors[z].want = 4
  a.st.orders.out = {}
  claims_on(a, z, { 3, 4, 5, 6 }, 321)
  upd({ a }, 322)
  check("4-slot Z full of other bots: A keeps X, no handoff",
        held(a) == x and a.st.orders.handoff == nil, tostring(held(a)))
  check("and Z is not offered on (no free slot)", not out_has(a, "/info obo " .. z),
        table.concat(a.st.orders.out, " | "))
  -- (d) A gives Z up with a free slot (busy at the timeout): Z is offered on
  -- (obo), with no obr beside it.
  a, bb, all, x = rig(); bb.st.stuck_for = 10000
  z = new_ping(all, 300); run(all, 301, 320)
  a.st.orders.anchors[z].want = 4
  claims_on(a, z, { 3, 4 }, 321)
  run(all, 322, 395)
  local seen_obo, seen_obr = false, false
  for tt = 396, 420 do
    -- Shooting a pill (busy); ORD.update puts the order's goal back each
    -- think, so the goal is set again before each one.
    a.st.goal = { kind = "attack_pill", substate = "engage" }
    a.st.orders.out = {}
    upd({ a }, tt)
    seen_obo = seen_obo or out_has(a, "/info obo " .. z)
    seen_obr = seen_obr or out_has(a, "/info obr " .. z)
  end
  check("busy at the timeout with a free slot on Z: A keeps X",
        held(a) == x and a.st.orders.handoff == nil, tostring(held(a)))
  check("and offers Z on (obo), no obr", seen_obo and not seen_obr,
        tostring(seen_obo) .. " " .. tostring(seen_obr))
  -- The same as a chained reliever that promised Z: still one obo, no obr.
  a, bb, all, x = rig(); bb.st.stuck_for = 10000
  z = new_ping(all, 300); run(all, 301, 320)
  a.st.orders.anchors[z].want = 4
  a.st.orders.handoff.promised = true
  a.st.orders.gclaims[z] = a.st.orders.gclaims[z] or {}
  a.st.orders.gclaims[z][1] = 55
  claims_on(a, z, { 3, 4 }, 321)
  run(all, 322, 395)
  seen_obo, seen_obr = false, false
  for tt = 396, 420 do
    a.st.goal = { kind = "attack_pill", substate = "engage" }
    a.st.orders.out = {}
    upd({ a }, tt)
    seen_obo = seen_obo or out_has(a, "/info obo " .. z)
    seen_obr = seen_obr or out_has(a, "/info obr " .. z)
  end
  check("a promised Z, busy at the timeout: obo, no obr, A keeps X",
        seen_obo and not seen_obr and held(a) == x
        and a.st.orders.gclaims[z][1] == nil,
        tostring(seen_obo) .. " " .. tostring(seen_obr) .. " " .. tostring(held(a)))
  -- A count line keeps its slot count on the known record, so an offer of
  -- it re-opens the auction for every slot.
  do
    local q = BOT(1, 10, 10)
    ORD.on_chat(q.st, q.w, q.inf, 0, "4 attack 5", 100, true, false)
    local kw = nil
    for _, kk in pairs(q.st.orders.known) do kw = kw or kk.want end
    check("a count line ('4 attack 5') keeps want 4 on the known record", kw == 4, tostring(kw))
  end

  -- A dies while it waits: Z is offered on.
  a, bb, all, x = rig(); bb.st.stuck_for = 10000
  z = new_ping(all, 300); run(all, 301, 320)
  a.st.orders.out = {}
  ORD.on_death(a.st, a.inf)
  local offered = false
  for _, m in ipairs(a.st.orders.out) do if m == "/info obo " .. z then offered = true end end
  check("A died while waiting: Z is offered on (obo)", offered and a.st.orders.handoff == nil,
        table.concat(a.st.orders.out, " | "))

  -- A is shooting a pill: it answers Busy and B takes Z.
  a, bb, all, x = rig()
  a.st.goal = { kind = "attack_pill", substate = "engage" }
  z = new_ping(all, 300)
  run(all, 301, 320)
  check("A shooting a pill: B takes Z, A keeps X, no handoff",
        held(bb) == z and held(a) == x and a.st.orders.handoff == nil, tostring(held(bb)))

  -- A free bot at the same price beats a holder (the 15 penalty).
  do
    local h, f = BOT(1, 32, 32), BOT(2, 28, 44)       -- f: (2+4)*4 = 24 < 40+15
    local al = { h, f }
    f.st.stuck_for = 10000
    local xo = ping_all(al, 100, 35, 35)
    run(al, 103, 120)
    f.st.stuck_for = 0
    local zo = new_ping(al, 300)
    run(al, 301, 330)
    check("free bot at 24 beats the holder at 40 + 15", held(f) == zo and held(h) == xo,
          tostring(held(f)))
  end

  -- A holder never answers a relief: C holds its own job, so X goes unrelieved.
  -- (Single hop, ORDER_HANDOFF_MAX_HOPS 0: the chain is tested below.)
  local HOPS0 = C.ORDER_HANDOFF_MAX_HOPS
  C.ORDER_HANDOFF_MAX_HOPS = 0
  do
    local a3, c3 = BOT(1, 32, 32), BOT(2, 90, 90)
    local al = { a3, c3 }
    local xo = ping_all(al, 100, 35, 35)
    run(al, 103, 120)
    local yo = own_job(c3, 130, 88, 88)
    run(al, 146, 160)
    for _, q in ipairs(al) do q.st.orders.say = {} end
    local zo = new_ping(al, 300)
    run(al, 301, 330)
    check("relief: the other holder (C) does not take X", held(c3) == yo, tostring(held(c3)))
    run(al, 331, 420)
    check("relief answered only by holders: A times out onto Z", held(a3) == zo
          and said(a3, "^No cover%. Leaving") and held(c3) == yo, sayings(al))
  end
  C.ORDER_HANDOFF_MAX_HOPS = HOPS0

  -- Two handoffs at once.  A (32,32) holds X, C (72,72) holds Y, B free far
  -- at (10,90).  Z1 at (30,40) and Z2 at (70,80) come together.  B can take
  -- only one relief; the other holder times out.  Every order ends with one
  -- holder, and the run is the same each time.
  local function two()
    local a4, c4, b4 = BOT(1, 32, 32), BOT(2, 72, 72), BOT(3, 10, 90)
    local al = { a4, c4, b4 }
    b4.st.stuck_for = 10000
    local xo = ping_all(al, 100, 35, 35); run(al, 103, 115)
    local yo = ping_all(al, 120, 75, 75); run(al, 123, 140)
    b4.st.stuck_for = 0
    for _, q in ipairs(al) do q.st.orders.say = {} end
    for _, q in ipairs(al) do gping(q, 300, 30, 40); gping(q, 300, 70, 80) end
    local z1o, z2o = nil, nil
    for oid, au in pairs(a4.st.orders.auctions) do
      if au.spec.mx == 30 then z1o = oid else z2o = oid end
    end
    pumpn(al, 300)
    run(al, 301, 450)
    return a4, c4, b4, al, xo, yo, z1o, z2o
  end
  local a4, c4, b4, al4, xo, yo, z1, z2 = two()
  check("two handoffs: setup gave A X and C Y", xo and yo and xo ~= yo, "?")
  check("two handoffs: A ends on Z1, C on Z2", held(a4) == z1 and held(c4) == z2,
        tostring(held(a4)) .. "/" .. tostring(held(c4)))
  check("two handoffs: B ends on exactly one of X, Y", held(b4) == xo or held(b4) == yo,
        tostring(held(b4)))
  check("two handoffs: exactly one 'No cover'", said_n(al4, "^No cover") == 1, sayings(al4))
  local function holders(oid)
    local n = 0
    for _, q in ipairs(al4) do if held(q) == oid then n = n + 1 end end
    return n
  end
  check("two handoffs: Z1 and Z2 have one holder each", holders(z1) == 1 and holders(z2) == 1, "?")
  local s1 = leaves(al4) .. "#" .. tostring(held(b4))
  local _, _, b5, al5 = two()
  local s2 = leaves(al5) .. "#" .. tostring(held(b5))
  check("two handoffs: the same on every run", s1 == s2, s1 .. " ~= " .. s2)

  ;(function()   -- own function: the main chunk is at its 200-local cap
  -- ── 3c. CHAINED HANDOFFS (ORDER_HANDOFF_MAX_HOPS) ──────────────────────
  -- A (30,30) holds X at (62,32), next to B.  B (60,30) holds Y at (92,32),
  -- next to C.  C (90,30) is free.  A new go-there Z comes at (28,32), next
  -- to A.  A wins Z (4*4 + 15), asks cover on X (hop 1).  B wins X with a
  -- handoff bid (4*4 + 15 against C's 30*4), promises X, asks cover on Y
  -- (hop 2, mask A|B).  C wins Y (16).  A goes on B's promise, B goes on
  -- C's claim.  Each bot that takes a job sends its "on my way" marker.
  print("orders.lua -- bot order bids: chained handoffs")
  check("ORDER_HANDOFF_MAX_HOPS live 3", C.ORDER_HANDOFF_MAX_HOPS == 3,
        tostring(C.ORDER_HANDOFF_MAX_HOPS))
  check("ORDER_HANDOFF_MAX_HOPS keel 0", C.PRESETS.keel.ORDER_HANDOFF_MAX_HOPS == 0,
        tostring(C.PRESETS.keel.ORDER_HANDOFF_MAX_HOPS))
  local AS = require("ally_state")
  if not AS.slots[2] then AS.init() end
  local marks = {}
  local real_ping = ORD.ping
  ORD.ping = function(st, kind, mx, my)
    marks[#marks + 1] = string.format("p%d:%d@%d,%d", st.player_number, kind, mx, my)
    return real_ping(st, kind, mx, my)
  end
  local function chain_rig()
    local ca, cb, cc = BOT(1, 30, 30), BOT(2, 60, 30), BOT(3, 90, 30)
    local al = { ca, cb, cc }
    cb.st.stuck_for, cc.st.stuck_for = 10000, 10000
    local xo = ping_all(al, 100, 62, 32); run(al, 103, 115)
    cb.st.stuck_for = 0
    local yo = ping_all(al, 120, 92, 32); run(al, 123, 140)
    cc.st.stuck_for = 0
    for _, q in ipairs(al) do q.st.orders.say = {}; q.st.orders.out = {} end
    -- All three are active allies from here on, so an auction waits for
    -- every answer (the harness has no allies: it would settle each bot on
    -- its own bid, and two bots would both win the same relief).
    for pn = 1, 3 do AS.set_info(pn, 299, {}) end
    return ca, cb, cc, al, xo, yo
  end
  local ca, cb, cc, cal, cxo, cyo = chain_rig()
  check("chain: setup A holds X, B holds Y, C free",
        held(ca) == cxo and held(cb) == cyo and held(cc) == nil,
        tostring(held(ca)) .. "/" .. tostring(held(cb)) .. "/" .. tostring(held(cc)))
  marks = {}
  local czo = new_ping(cal, 300, 28, 32)
  upd(cal, 301)
  local saw_q = false
  for _, m in ipairs(ca.st.orders.out or {}) do
    if m == string.format("/info obq %d 1 2 %d 1", cxo, czo) then saw_q = true end
  end
  pumpn(cal, 301)
  check("chain: A won Z and asks cover on X (hop 1, mask A)",
        ca.st.orders.handoff and ca.st.orders.handoff.new_oid == czo
        and ca.st.orders.handoff.hop == 1 and ca.st.orders.handoff.mask == 2,
        tostring(ca.st.orders.handoff and ca.st.orders.handoff.mask))
  local saw_b = false
  for tt = 302, 320 do
    upd(cal, tt); pumpn(cal, tt)
    local hf = cb.st.orders.handoff
    if hf and not saw_b then
      saw_b = hf.new_oid == cxo and hf.old_oid == cyo and hf.hop == 2
              and hf.mask == 6 and hf.asker == 1
    end
  end
  check("chain: B promised X and asked cover on Y (hop 2, mask A|B, asker A)", saw_b, "?")
  run(cal, 321, 360)
  check("chain: A on Z, B on X, C on Y",
        held(ca) == czo and held(cb) == cxo and held(cc) == cyo,
        tostring(held(ca)) .. "/" .. tostring(held(cb)) .. "/" .. tostring(held(cc)))
  check("chain: no handoff left waiting",
        not ca.st.orders.handoff and not cb.st.orders.handoff and not cc.st.orders.handoff, "?")
  check("chain: A said 'Going to goto, need cover on goto' only",
        said(ca, "^Going to goto, need cover on goto$") and #ca.st.orders.say == 1,
        sayings(cal))
  check("chain: B said 'Covering goto for <A>, need cover on goto' only",
        said(cb, "^Covering goto for %S+, need cover on goto$") and #cb.st.orders.say == 1,
        sayings(cal))
  check("chain: C said 'Covering goto for <B>' only",
        said(cc, "^Covering goto for %S+$") and #cc.st.orders.say == 1, sayings(cal))
  local function marked(pn, mx, my)
    for _, m in ipairs(marks) do
      if m == string.format("p%d:%d@%d,%d", pn, _G.PING_KIND_ON_MY_WAY or 4, mx, my) then
        return true
      end
    end
    return false
  end
  check("chain: each bot marked its new job (A Z, B X, C Y)",
        marked(1, 28, 32) and marked(2, 62, 32) and marked(3, 92, 32), table.concat(marks, " "))
  check("chain: nobody says All bots busy or No cover",
        said_n(cal, "^All bots busy$") == 0 and said_n(cal, "No cover") == 0, sayings(cal))
  check("chain: every order has exactly one holder", (function()
          for _, oid in ipairs({ czo, cxo, cyo }) do
            local n = 0
            for _, q in ipairs(cal) do if held(q) == oid then n = n + 1 end end
            if n ~= 1 then return false end
          end
          return true
        end)(), "?")
  run(cal, 361, 500)
  check("chain: it stays settled",
        held(ca) == czo and held(cb) == cxo and held(cc) == cyo, "moved")
  local function chain_trace()
    local ta, tb, tc, tal = chain_rig()
    new_ping(tal, 300, 28, 32)
    run(tal, 301, 400)
    return leaves(tal) .. "#" .. tostring(held(ta)) .. tostring(held(tb)) .. tostring(held(tc))
  end
  local ct1, ct2 = chain_trace(), chain_trace()
  check("chain: the same on every run", ct1 == ct2, ct1 .. " ~= " .. ct2)

  -- Nobody covers B's job: B waits ORDER_HANDOFF_WAIT_TICKS, then drops Y
  -- and goes to X anyway.  A already left on the promise.
  ca, cb, cc, cal, cxo, cyo = chain_rig()
  cc.st.stuck_for = 10000
  czo = new_ping(cal, 300, 28, 32)
  run(cal, 301, 330)
  check("chain, no cover: A left on B's promise", held(ca) == czo, tostring(held(ca)))
  check("chain, no cover: B still on Y, waiting", held(cb) == cyo and cb.st.orders.handoff ~= nil,
        tostring(held(cb)))
  run(cal, 331, 450)
  check("chain, no cover: B goes to X and drops Y",
        held(cb) == cxo and cb.st.orders.handoff == nil
        and ca.st.orders.known[cyo] == nil and cc.st.orders.known[cyo] == nil,
        tostring(held(cb)))
  check("chain, no cover: B said 'No cover. Leaving goto for goto'",
        said(cb, "^No cover%. Leaving goto for goto$"), sayings(cal))

  -- B dies while it waits: X is offered on (obo X).
  ca, cb, cc, cal, cxo, cyo = chain_rig()
  cc.st.stuck_for = 10000
  czo = new_ping(cal, 300, 28, 32)
  run(cal, 301, 330)
  cb.st.orders.out = {}
  ORD.on_death(cb.st, cb.inf)
  local cof = false
  for _, m in ipairs(cb.st.orders.out) do if m == "/info obo " .. cxo then cof = true end end
  check("chain: B died while waiting, X is offered on", cof and cb.st.orders.handoff == nil,
        table.concat(cb.st.orders.out, " | "))

  -- X cancelled while B waits on its own relief: B keeps Y and claims it again.
  ca, cb, cc, cal, cxo, cyo = chain_rig()
  cc.st.stuck_for = 10000
  czo = new_ping(cal, 300, 28, 32)
  run(cal, 301, 330)
  for _, q in ipairs(cal) do ORD.rx(0, "/info obx " .. cxo, 331, q.st) end
  run(cal, 332, 340)
  check("chain: X cancelled, B keeps Y, A stays on Z",
        held(cb) == cyo and cb.st.orders.handoff == nil and held(ca) == czo,
        tostring(held(cb)) .. "/" .. tostring(held(ca)))

  -- THE LOOP GUARD and THE HOP LIMIT, on the wire.  B holds Y and knows X.
  -- A relief on X is answered by B with a handoff bid only when B is not in
  -- the mask and the hop count is below the limit.
  local function relief_answer(hop, mask, free)
    local la, lb, lc, lal, lxo = chain_rig()
    if free then
      ORD.rx(0, "/info obx " .. held(lb), 150, lb.st)
      run({ lb }, 151, 160)
    end
    lb.st.orders.out = {}
    ORD.rx(1, string.format("/info obq %d %d %d %d 1", lxo, hop, mask, lxo), 300, lb.st)
    upd({ lb }, 300)
    for _, m in ipairs(lb.st.orders.out) do
      local o2, b2 = m:match("^/info obd (%d+) (%-?%d+)$")
      if o2 and tonumber(o2) == lxo then return tonumber(b2) end
    end
    return nil
  end
  local bb1 = relief_answer(1, 2)
  check("loop guard: holder B not in the chain, hop 1: a handoff bid",
        bb1 and bb1 > 0, tostring(bb1))
  local bb2 = relief_answer(1, 2 + 4)
  check("loop guard: B already in the chain answers no", bb2 == ORD.BID_BUSY, tostring(bb2))
  local bb3 = relief_answer(1, 2 + 4, true)
  check("loop guard: B free but in the chain still answers no", bb3 == ORD.BID_BUSY,
        tostring(bb3))
  local bb4 = relief_answer(2, 2 + 8)
  check("hop limit: hop 2 < 3, holder B bids", bb4 and bb4 > 0, tostring(bb4))
  local bb5 = relief_answer(3, 2 + 8)
  check("hop limit: hop 3 = max, holder B answers no", bb5 == ORD.BID_BUSY, tostring(bb5))
  local bb6 = relief_answer(3, 2 + 8, true)
  check("hop limit: hop 3 = max, a FREE bot still bids", bb6 and bb6 > 0, tostring(bb6))
  C.ORDER_HANDOFF_MAX_HOPS = 0
  local bb7 = relief_answer(1, 2)
  check("ORDER_HANDOFF_MAX_HOPS=0 (keel): a holder answers every relief no",
        bb7 == ORD.BID_BUSY, tostring(bb7))
  -- Keel: the chain rig runs single hop, B keeps Y and A times out.
  ca, cb, cc, cal, cxo, cyo = chain_rig()
  czo = new_ping(cal, 300, 28, 32)
  local keel_q = false
  for tt = 301, 450 do
    upd(cal, tt)
    for _, q in ipairs(cal) do
      for _, l in ipairs(q.st.orders.out or {}) do
        if l:find("^/info obq %d+ ") then keel_q = true end
      end
    end
    pumpn(cal, tt)
  end
  check("ORDER_HANDOFF_MAX_HOPS=0 (keel): B keeps Y, C covers X, A on Z",
        held(cb) == cyo and held(cc) == cxo and held(ca) == czo,
        tostring(held(ca)) .. "/" .. tostring(held(cb)) .. "/" .. tostring(held(cc)))
  check("ORDER_HANDOFF_MAX_HOPS=0 (keel): the relief is the bare 'obq OLD'", not keel_q, "long form")
  C.ORDER_HANDOFF_MAX_HOPS = 3
  ORD.ping = real_ping
  check("chain: A sent 'obq X 1 2 Z 1'", saw_q, "?")
  for pn = 1, 3 do AS.clear(pn) end
  end)()

  -- Keel: the holder bids the switch marker, and the far free bot takes Z.
  C.ORDER_HANDOFF = false
  a, bb, all, x = rig()
  z = new_ping(all, 300)
  run(all, 301, 330)
  check("ORDER_HANDOFF=false (keel): the free bot takes Z, A keeps X",
        held(bb) == z and held(a) == x and a.st.orders.handoff == nil, tostring(held(bb)))
  C.ORDER_HANDOFF = true
  C.ORDER_HANDOFF_PENALTY = 0
  do
    local st = BOT(1, 32, 32)
    local al = { st }
    local xo = own_job(st, 100, 35, 35)
    -- (32,32) -> (30,40): Manhattan 10 x 4 = 40 with C.RANGE_EUCLID off,
    -- straight line sqrt(68) x 4 = 32.98 with it on.
    local sv_re = C.RANGE_EUCLID
    C.RANGE_EUCLID = false
    local c0, t0 = ORD.handoff_bid(st.st, st.w, st.inf,
                                   { kind = "goto_tile", tkind = "here", mx = 30, my = 40 })
    check("penalty 0: the handoff bid is the plain bid", c0 == 40 and t0.hand == 0, tostring(c0))
    C.RANGE_EUCLID = true
    c0, t0 = ORD.handoff_bid(st.st, st.w, st.inf,
                             { kind = "goto_tile", tkind = "here", mx = 30, my = 40 })
    check("RANGE_EUCLID on, penalty 0: the handoff bid is the straight-line plain bid",
          math.abs(c0 - 4 * math.sqrt(68)) < 1e-6 and t0.hand == 0, tostring(c0))
    C.RANGE_EUCLID = sv_re
  end
  C.ORDER_HANDOFF_PENALTY = 15

  _G.EVENT_PING, _G.PING_KIND_CAUTION, _G.PING_KIND_BOT_COMMAND = nil, nil, nil
end

-- =========================================================================
-- "capture" ON A LIVE PILL THAT IS ALREADY OURS IS TURNED DOWN at parse
-- time: no order, one "already ours" line from the speaking bot only.  A dead
-- pill of ours is still a capture_pill (pick it up).  Fixture: pill 9 is
-- friendly with 12 armour; pill 7 is dead.
-- =========================================================================
print("orders.lua — capture on our own live pill")
do
  local wq = W()
  local k, ns, tid, err = ORD.goal_kind({ verb = "capture", target = { kind = "pill", id = 9 } }, wq, I())
  check("capture on our live pill: no kind", k == nil, tostring(k))
  check("capture on our live pill: the reply line",
        err == "pill #9 is already ours", tostring(err))
  wq.pills[9].health = 0
  k, ns, tid, err = ORD.goal_kind({ verb = "capture", target = { kind = "pill", id = 9 } }, wq, I())
  check("capture on our DEAD pill is still a pickup",
        k == "capture_pill" and ns == false and tid == 9 and err == nil,
        tostring(k) .. "/" .. tostring(ns) .. "/" .. tostring(err))
  k, ns, tid, err = ORD.goal_kind({ verb = "capture", target = { kind = "pill", id = 5 } }, W(), I())
  check("capture on an enemy live pill is unchanged",
        k == "capture_pill" and ns == true and tid == 5 and err == nil,
        tostring(k) .. "/" .. tostring(ns) .. "/" .. tostring(err))

  -- The runtime path: the speaker (p1, lowest bot) says it; no auction, no
  -- order held, nothing known.
  local sq, iq = ST(), I()
  iq.allies = 0x17
  ORD.on_chat(sq, W(), iq, 0, "capture pill 9", 200, true, false)
  ORD.update(sq, W(), iq, 210)
  check("the speaker answers 'pill #9 is already ours'",
        sq.orders.say[#sq.orders.say] == "pill #9 is already ours",
        tostring(sq.orders.say[#sq.orders.say]))
  check("and no auction starts and no order is held",
        next(sq.orders.auctions) == nil and sq.orders.held == nil
        and next(sq.orders.known) == nil, "?")
  -- Another bot on the team (p2) hears the same line and says nothing.
  local s2, i2 = ST(), I({ player_number = 2 })
  s2.player_number = 2
  i2.allies = 0x17
  ORD.on_chat(s2, W(), i2, 0, "capture pill 9", 200, true, false)
  check("a bot that is not the speaker stays quiet",
        #(s2.orders.say or {}) == 0, tostring(#(s2.orders.say or {})))
  check("and starts nothing either",
        next(s2.orders.auctions) == nil and s2.orders.held == nil, "?")
end

-- THE HUMAN IS DECOYING FOR US (HUMAN_DECOY_AWARE, 2026-10-05).  Bot p1 at
-- (10,10), 14.1 tiles from pill 5 at (20,20), on attack_pill 5.  Human p0 at
-- (15,15): 7.1 tiles from the pill (in its range) and closer to it than the
-- bot.  decoy_getaway.block is stubbed (its trace has its own tests below the
-- getaway section); the stub answers HD_B, HD_WHY.
print("orders.lua -- the human is decoying for us")
do
  local GA = require("decoy_getaway")
  local saved_block = GA.block
  local saved_ns, saved_aware = C.ORDER_HUMAN_NEAR_NEEDS_SHOOTING, C.HUMAN_DECOY_AWARE
  local saved_hsc = C.HUMAN_SHOOTING_CHARGE_NOW
  local saved_ev = { _G.EVENT_PING, _G.PING_KIND_CAUTION, _G.PING_KIND_BOT_COMMAND, _G.PING_KIND_ATTACK }
  _G.EVENT_PING, _G.PING_KIND_CAUTION, _G.PING_KIND_BOT_COMMAND, _G.PING_KIND_ATTACK = 13, 1, 5, 3
  local HD_B, HD_WHY = 1.0, "wall"
  local block_calls = 0
  GA.block = function() block_calls = block_calls + 1; return HD_B, HD_WHY end
  local function dbot(hx, hy, bx, by)
    local r = BOT(1, bx or 10, by or 10)
    r.st.goal = { kind = "attack_pill", target_id = 5, mx = 20, my = 20 }
    r.inf.player_bots = 0x02
    r.inf.objects = { { type = 1, idnum = 0, x = (hx or 15) * 256 + 128,
                        y = (hy or 15) * 256 + 128, info = 0 } }
    return r
  end
  local function chk(r, t) r.st.tick = t; ORD.human_decoy_check(r.st, r.w, r.inf, t) end
  local function flag(r) return r.st._human_decoy end

  check("human-decoy is on live", C.HUMAN_DECOY_AWARE == true, "?")
  check("keel turns human-decoy off", C.PRESETS.keel.HUMAN_DECOY_AWARE == false, "?")
  check("keel lists every human-decoy knob at its value",
        C.PRESETS.keel.HUMAN_DECOY_MIN_BLOCK == 0.5 and C.PRESETS.keel.HUMAN_DECOY_HOLD_TICKS == 150
        and C.PRESETS.keel.HUMAN_DECOY_MIN_TILES == 5 and C.PRESETS.keel.HUMAN_DECOY_SPACING_COST == 10
        and C.PRESETS.keel.HUMAN_DECOY_BEHIND_COST == 20 and C.PRESETS.keel.HUMAN_DECOY_BEHIND_MARGIN == 0.5
        and C.PRESETS.keel.HUMAN_DECOY_REPICK_TICKS == 50, "?")
  -- 2026-10-14 (PR #510 review item 3).
  check("item 3 knobs live: projected, MIN_TILES 1.5, one re-pick, ally rule on",
        C.HUMAN_DECOY_PROJECTED == true and C.HUMAN_DECOY_MIN_TILES == 1.5 and C.PRESETS.mast.HUMAN_DECOY_MIN_TILES == 2
        and C.HUMAN_DECOY_REPICK_MAX == 1 and C.STANDOFF_AVOID_HUMAN_TILES == 1
        and C.STANDOFF_AVOID_ALLY_BOT == true and C.HUMAN_DECOY_SPACING_COST == 10, "?")
  check("item 3 knobs keel: straight distance, no limit, no ally rule",
        C.PRESETS.keel.HUMAN_DECOY_PROJECTED == false and C.PRESETS.keel.HUMAN_DECOY_REPICK_MAX == 0
        and C.PRESETS.keel.STANDOFF_AVOID_HUMAN_TILES == 0
        and C.PRESETS.keel.STANDOFF_AVOID_ALLY_BOT == false, "?")

  -- DETECTION
  local r = dbot()
  chk(r, 100)
  check("detect: a human behind a wall, closer to the pill: the flag is set",
        flag(r) ~= nil and flag(r).tid == 5 and flag(r).pn == 0 and flag(r).why == "wall", "?")
  check("detect: it says so once (goal chat)", said(r, "^Staying wide of Andrew on pill #5$"),
        table.concat(r.st.orders and r.st.orders.say or {}, " | "))
  HD_B, HD_WHY = 0, "open"
  r = dbot(); chk(r, 100)
  check("detect: no blocker (open): no flag", flag(r) == nil, "?")
  HD_B, HD_WHY = 1.0, "range"
  r = dbot(); chk(r, 100)
  check("detect: block reason range: no flag", flag(r) == nil, "?")
  HD_B, HD_WHY = 1.0, "short"
  r = dbot(); chk(r, 100)
  check("detect: block reason short: no flag", flag(r) == nil, "?")
  HD_B, HD_WHY = 0, "enemy_pill"
  r = dbot(); chk(r, 100)
  check("detect: an enemy pill in the way: no flag", flag(r) == nil, "?")
  HD_B, HD_WHY = 0.5, "wall_damaged"
  r = dbot(); chk(r, 100)
  check("detect: a damaged wall at 0.5 (= MIN_BLOCK) counts", flag(r) ~= nil, "?")
  HD_B, HD_WHY = 0.4, "pill"
  r = dbot(); chk(r, 100)
  check("detect: our pill at 0.4 (< MIN_BLOCK): no flag", flag(r) == nil, "?")
  HD_B, HD_WHY = 0.8, "pill"
  r = dbot(); chk(r, 100)
  check("detect: our pill at 0.8 counts", flag(r) ~= nil and flag(r).why == "pill", "?")
  HD_B, HD_WHY = 1.0, "wall"
  r = dbot(15, 15, 17, 17); chk(r, 100)
  check("detect: the human farther from the pill than us: no flag", flag(r) == nil, "?")
  r = dbot(10, 11, 5, 5); chk(r, 100)
  check("detect: the human out of the pill's range: no flag", flag(r) == nil, "?")
  r = dbot(); r.st.goal = { kind = "defend_pill", target_id = 5, mx = 20, my = 20 }; chk(r, 100)
  check("detect: the bot not on attack_pill: no flag", flag(r) == nil, "?")
  -- 2026-10-14: AN ALLY BOT DECOYS TOO (HUMAN_DECOY_ALLY_BOTS).
  check("ally-bot decoy: on live, keel off",
        C.HUMAN_DECOY_ALLY_BOTS == true and C.PRESETS.keel.HUMAN_DECOY_ALLY_BOTS == false, "?")
  r = dbot(); r.inf.player_bots = 0x03; chk(r, 100)
  check("detect: an ally bot behind a wall, closer to the pill: the flag is set (bot)",
        flag(r) ~= nil and flag(r).pn == 0 and flag(r).bot == true, "?")
  check("detect: an ally bot decoy gets no \"Staying wide of\" chat line",
        not said(r, "^Staying wide of"),
        table.concat(r.st.orders and r.st.orders.say or {}, " | "))
  r = dbot(15, 15, 17, 17); r.inf.player_bots = 0x03; chk(r, 100)
  check("detect: an ally bot farther from the pill than us: no flag", flag(r) == nil, "?")
  r = dbot(15, 15, 15, 15); r.inf.player_bots = 0x03; chk(r, 100)
  check("detect: an ally bot exactly as close as us: no flag (strictly closer)", flag(r) == nil, "?")
  C.HUMAN_DECOY_ALLY_BOTS = false
  r = dbot(); r.inf.player_bots = 0x03; chk(r, 100)
  check("detect: knob off: an ally bot is not a decoy", flag(r) == nil, "?")
  C.HUMAN_DECOY_TEST_HUMANS = 0x01
  r = dbot(); r.inf.player_bots = 0x03; chk(r, 100)
  check("detect: the gate's test seam reads seat 0 as human",
        flag(r) ~= nil and flag(r).pn == 0 and not flag(r).bot, "?")
  C.HUMAN_DECOY_TEST_HUMANS = 0
  C.HUMAN_DECOY_ALLY_BOTS = true
  r = dbot(); chk(r, 100)
  check("detect: a human decoy is not marked bot", flag(r) ~= nil and flag(r).bot == false, "?")
  -- The decoy bot counts as a human for the standoff ring (and the
  -- stopped-ally re-pick); another ally bot stays a bot.
  r = dbot(); r.inf.player_bots = 0x13   -- allies 0x17: seats 0, 1, 2, 4
  r.inf.objects[2] = { type = 1, idnum = 4, x = 30 * 256 + 128, y = 30 * 256 + 128, info = 0 }
  chk(r, 100)
  do
    local hum = {}
    for _, a in ipairs(ATTACK.standoff_allies(r.inf, r.st) or {}) do hum[a.pn] = a.human end
    check("ally-bot decoy: the decoy bot is a human in the standoff ally list, the other bot not",
          flag(r) ~= nil and flag(r).pn == 0 and hum[0] == true and hum[4] == false,
          tostring(hum[0]) .. "/" .. tostring(hum[4]))
    hum = {}
    for _, a in ipairs(ATTACK.standoff_allies(r.inf) or {}) do hum[a.pn] = a.human end
    check("ally-bot decoy: with no state both are bots", hum[0] == false and hum[4] == false,
          tostring(hum[0]) .. "/" .. tostring(hum[4]))
  end

  -- 2026-10-14: NO OWN BLOCKERS ON A DECOY PILL (HUMAN_DECOY_NO_BLOCKERS).
  check("no-blockers: on live, keel off",
        C.HUMAN_DECOY_NO_BLOCKERS == true and C.PRESETS.keel.HUMAN_DECOY_NO_BLOCKERS == false, "?")
  r = dbot(); r.inf.player_bots = 0x03; chk(r, 100)
  do
    local g = r.st.goal
    g._is_ppt = true
    check("no-blockers: PPT skip clears _is_ppt on the decoy pill",
          ATTACK.hd_ppt_skip(r.st, g, 20, 20, 15) == true and g._is_ppt == false
          and g._shield_scan_pending == nil, tostring(g._is_ppt))
    local nb, why = ATTACK.hd_wall_commit(r.st, g, true, "x", 3)
    check("no-blockers: wall commit clears needs_build", nb == false and why == "decoy: no own blockers",
          tostring(nb) .. " " .. tostring(why))
    local og = { kind = "attack_pill", target_id = 9, _is_ppt = true }
    nb, why = ATTACK.hd_wall_commit(r.st, og, true, "x", 3)
    check("no-blockers: another pill: unchanged",
          ATTACK.hd_ppt_skip(r.st, og, 1, 1, 15) == false and og._is_ppt == true and nb == true and why == "x", "?")
    C.HUMAN_DECOY_NO_BLOCKERS = false
    g._is_ppt = true
    nb, why = ATTACK.hd_wall_commit(r.st, g, true, "x", 3)
    check("no-blockers: knob off: _is_ppt and needs_build unchanged",
          ATTACK.hd_ppt_skip(r.st, g, 20, 20, 15) == false and g._is_ppt == true
          and nb == true and why == "x", tostring(nb))
    C.HUMAN_DECOY_NO_BLOCKERS = true
    r.st._human_decoy = nil
    g._is_ppt = true
    nb = ATTACK.hd_wall_commit(r.st, g, true, "x", 3)
    check("no-blockers: no decoy flag: unchanged",
          ATTACK.hd_ppt_skip(r.st, g, 20, 20, 15) == false and g._is_ppt == true and nb == true, "?")
  end
  r = dbot(); r.inf.objects[1].info = 0x80; chk(r, 100)
  check("detect: an enemy tank there: no flag", flag(r) == nil, "?")
  -- Two humans: the one closest to the pill is its target.
  r = dbot(); r.inf.objects[2] = { type = 1, idnum = 4, x = 17 * 256 + 128, y = 17 * 256 + 128, info = 0 }
  r.inf.player_bots = 0x02
  chk(r, 100)
  check("detect: two humans: the one closest to the pill is the one",
        flag(r) ~= nil and flag(r).pn == 4, tostring(flag(r) and flag(r).pn))

  -- HOLD AND CLEAR
  r = dbot(); chk(r, 100)
  HD_B, HD_WHY = 0, "open"
  chk(r, 101)
  check("hold: one think without the tests keeps the flag", flag(r) ~= nil, "?")
  r.inf.objects[1].x = 16 * 256 + 128
  chk(r, 120)
  check("hold: the human's latest seen position is kept", flag(r) and flag(r).hx == 16 * 256 + 128,
        tostring(flag(r) and flag(r).hx))
  chk(r, 100 + C.HUMAN_DECOY_HOLD_TICKS)
  check("hold: still set at exactly HOLD_TICKS", flag(r) ~= nil, "?")
  chk(r, 101 + C.HUMAN_DECOY_HOLD_TICKS)
  check("hold: gone after HOLD_TICKS", flag(r) == nil, "?")
  HD_B, HD_WHY = 1.0, "wall"
  r = dbot(); chk(r, 100)
  r.st.goal = { kind = "refuel" }; chk(r, 101)
  check("clear: another goal drops it at once", flag(r) == nil, "?")
  r = dbot(); chk(r, 100)
  r.st.goal = { kind = "none" }; HD_B, HD_WHY = 0, "open"; chk(r, 101)
  check("clear: 'none' (the gap between goals) keeps it", flag(r) ~= nil, "?")
  HD_B, HD_WHY = 1.0, "wall"
  r = dbot(); chk(r, 100)
  r.st.goal = { kind = "attack_pill", target_id = 9, mx = 60, my = 60 }; chk(r, 101)
  check("clear: attack_pill on another pill drops it", flag(r) == nil or flag(r).tid ~= 5, "?")
  r = dbot(); chk(r, 100)
  r.w.pills[5].health = 0; chk(r, 101)
  check("clear: the pill dies: dropped", flag(r) == nil, "?")
  r = dbot(); chk(r, 100)
  r.w.pills[5].owner = "friendly"; chk(r, 101)
  check("clear: the pill is ours: dropped", flag(r) == nil, "?")
  r = dbot(); chk(r, 100)
  ORD.on_death(r.st, r.inf)
  check("clear: the tank dies: dropped", flag(r) == nil, "?")

  -- NO RUSH: the human-near suicide run.  The human at (15,15) is 5 tiles
  -- from the bot (inside ORDER_HUMAN_NEAR_SUICIDE_TILES) and the bot holds
  -- an attack order on pill 5.
  C.ORDER_HUMAN_NEAR_NEEDS_SHOOTING = false
  local function hnbot()
    local b = dbot()
    hold_attack(b)
    return b
  end
  HD_B, HD_WHY = 0, "open"
  r = hnbot(); chk(r, 100); ORD.human_near_suicide(r.st, r.w, r.inf, 100)
  check("no rush: control -- no blocker, the human-near run starts",
        r.st._suicide ~= nil and r.st._suicide.human_near == true, "?")
  HD_B, HD_WHY = 1.0, "wall"
  r = hnbot(); chk(r, 100); ORD.human_near_suicide(r.st, r.w, r.inf, 100)
  check("no rush: flag set -- no human-near run", r.st._suicide == nil, "?")
  -- A run that was already going ends when the flag sets.
  HD_B, HD_WHY = 0, "open"
  r = hnbot(); chk(r, 100); ORD.human_near_suicide(r.st, r.w, r.inf, 100)
  ORD.suicide_lock(r.st, r.w, r.inf, 100)
  HD_B, HD_WHY = 1.0, "wall"
  r.st.goal.substate = "kill_hardline"
  chk(r, 101)
  check("no rush: a running human-near run ends when the flag sets",
        r.st._suicide == nil and not (r.st.goal and r.st.goal._ping_suicide), "?")
  check("no rush: the flag outlives the cleared goal ('none' gap)", flag(r) ~= nil, "?")
  ORD.human_near_suicide(r.st, r.w, r.inf, 102)
  r.st.goal = { kind = "attack_pill", target_id = 5, mx = 20, my = 20 }
  chk(r, 103); ORD.human_near_suicide(r.st, r.w, r.inf, 103)
  check("no rush: and it does not restart while the flag stands", r.st._suicide == nil, "?")

  -- THE PERSON'S OWN ORDER: bot command + attack ping on the pill still
  -- starts the run with the flag set, and the flag does not end it.
  do
    local b = sbot(); settle(b, 101, 115)
    b.st.goal = { kind = "attack_pill", target_id = 5, mx = 20, my = 20 }
    b.inf.player_bots = 0x02
    b.inf.objects = { { type = 1, idnum = 0, x = 15 * 256 + 128, y = 15 * 256 + 128, info = 0 } }
    chk(b, 120)
    check("person's order: setup -- the flag stands", flag(b) ~= nil, "?")
    attack_ping(b, 125)
    check("person's order: the double ping still starts the run", b.st._suicide ~= nil, "?")
    chk(b, 126)
    check("person's order: the flag does not end that run", b.st._suicide ~= nil, "?")
  end

  -- NO RUSH: charge now, from the attack ping and from a human shooting.
  r = dbot(); chk(r, 100)
  attack_ping(r, 101)
  check("no rush: flag set -- an ATTACK ping starts no charge", r.st._charge_now == nil, "?")
  C.HUMAN_SHOOTING_CHARGE_NOW = true
  r = dbot(); chk(r, 100)
  r.st._human_shot = { tid = 5, by = { [0] = 100 } }
  ORD.human_shooting_charge(r.st, r.w, r.inf, 100)
  check("no rush: flag set -- a human shooting starts no charge", r.st._charge_now == nil, "?")
  HD_B, HD_WHY = 0, "open"
  r = dbot(); chk(r, 100)
  attack_ping(r, 101)
  check("no rush: control -- no flag, the ATTACK ping charges", r.st._charge_now ~= nil, "?")
  r.st.goal._charge_now = true
  r.st.goal.substate = "kill_hardline"
  HD_B, HD_WHY = 1.0, "wall"
  chk(r, 102)
  check("no rush: a running charge in the straight rush ends and the goal drops",
        r.st._charge_now == nil and r.st.goal.kind ~= "attack_pill", tostring(r.st.goal.kind))

  -- THE STANDOFF COSTS (attack.human_decoy_cost).  Human at tile float
  -- (15.5,15.5) (object 15*256+128), pill centre (20.5,20.5).  Spot (16.5,15.5):
  --   d_sh = 1, space = 10 * (5 - 1) = 40
  --   d_sp = sqrt(4^2 + 5^2) = 6.403, d_hp = sqrt(5^2 + 5^2) = 7.071
  --   behind = 20 * ((7.071 + 0.5) - 6.403) = 23.36
  -- These are the straight-distance values (HUMAN_DECOY_PROJECTED false,
  -- MIN_TILES 5, as KEEL); the projected ones are tested below.
  local sv_proj, sv_min = C.HUMAN_DECOY_PROJECTED, C.HUMAN_DECOY_MIN_TILES
  C.HUMAN_DECOY_PROJECTED, C.HUMAN_DECOY_MIN_TILES = false, 5
  r = dbot(); chk(r, 100)
  local hc, hs, hb = ATTACK.human_decoy_cost(r.st, 20, 20, 16.5, 15.5)
  check("cost: space term", hs and math.abs(hs - 40) < 1e-6, tostring(hs))
  check("cost: behind term", hb and math.abs(hb - 20 * (math.sqrt(50) + 0.5 - math.sqrt(41))) < 1e-6, tostring(hb))
  check("cost: the sum", hc and math.abs(hc - hs - hb) < 1e-9, tostring(hc))
  local fc, fs, fb = ATTACK.human_decoy_cost(r.st, 20, 20, 27.5, 27.5)
  check("cost: a spot far from the human and farther from the pill: 0",
        fc == 0 and fs == 0 and fb == 0, tostring(fc))
  check("cost: another pill: nil", ATTACK.human_decoy_cost(r.st, 40, 40, 16.5, 15.5) == nil, "?")
  check("cost: the breakdown text adds up",
        ATTACK.human_decoy_txt(hc, hs, hb, 1, math.sqrt(41), math.sqrt(50)):match("^hd 63%.4 = space 40%.0 ") ~= nil,
        ATTACK.human_decoy_txt(hc, hs, hb, 1, math.sqrt(41), math.sqrt(50)))
  C.HUMAN_DECOY_PROJECTED, C.HUMAN_DECOY_MIN_TILES = sv_proj, sv_min

  -- 2026-10-14 (Andrew, PR #510 review item 3): projected distance, one
  -- re-pick per standoff, and no standoff on an ally.  A function, not a
  -- do block: the locals limit.
  ;(function()
    local P = ATTACK.hd_proj_dist
    -- These cases were written for 2 tiles (HUMAN_DECOY_MIN_TILES is 1.5
    -- since Dec 8 2026); pin 2 here, restore at the end.
    local sv_min_tiles = C.HUMAN_DECOY_MIN_TILES
    C.HUMAN_DECOY_MIN_TILES = 2
    -- Pill (20,20), centre (20.5,20.5), R = PILL_FIRE_RANGE = 8.
    check("proj: same angle, different radius: 0",
          math.abs(P(20, 20, 23.5, 20.5, 27.5, 20.5)) < 1e-9, tostring(P(20, 20, 23.5, 20.5, 27.5, 20.5)))
    check("proj: 90 degrees apart: 2*8*sin(45) = 11.314",
          math.abs(P(20, 20, 23.5, 20.5, 20.5, 25.5) - 16 * math.sin(math.pi / 4)) < 1e-9,
          tostring(P(20, 20, 23.5, 20.5, 20.5, 25.5)))
    check("proj: 60 degrees apart: chord = R = 8",
          math.abs(P(20, 20, 22.5, 20.5, 20.5 + 6 * math.cos(math.pi / 3), 20.5 + 6 * math.sin(math.pi / 3)) - 8) < 1e-9, "?")
    check("proj: 180 degrees apart: 2R = 16",
          math.abs(P(20, 20, 21.5, 20.5, 15.5, 20.5) - 16) < 1e-9, "?")
    check("proj: the angle wraps (350 and 10 degrees: 20 apart)",
          math.abs(P(20, 20, 20.5 + math.cos(math.rad(350)), 20.5 + math.sin(math.rad(350)),
                     20.5 + 5 * math.cos(math.rad(10)), 20.5 + 5 * math.sin(math.rad(10)))
                   - 16 * math.sin(math.rad(10))) < 1e-9, "?")

    -- The cost reads the projected distance.  Human (15.5,15.5) is at 225
    -- degrees round the pill.  Spot (12.5,12.5) is on his line, farther
    -- out: projected 0, space = 10 * (2 - 0) = 20 (straight it is 4.24).
    local r = dbot(); chk(r, 100)
    local hc, hs, hb, dsh = ATTACK.human_decoy_cost(r.st, 20, 20, 12.5, 12.5)
    check("proj cost: a spot behind the human on his line: d 0, space 20",
          dsh and math.abs(dsh) < 1e-9 and math.abs(hs - 20) < 1e-9, tostring(hs))
    -- Spot (16.5,15.5): angle 231.3 deg, 6.34 deg off: d = 16 sin(3.17 deg).
    local dexp = 16 * math.sin((math.atan2(-5, -4) - math.atan2(-5, -5)) / 2)
    hc, hs, hb, dsh = ATTACK.human_decoy_cost(r.st, 20, 20, 16.5, 15.5)
    check("proj cost: a spot beside him: the chord", dsh and math.abs(dsh - math.abs(dexp)) < 1e-9,
          tostring(dsh) .. " v " .. tostring(dexp))
    check("proj cost: space = 10 * (2 - chord)", math.abs(hs - 10 * (2 - math.abs(dexp))) < 1e-9, tostring(hs))
    C.HUMAN_DECOY_PROJECTED = false
    hc, hs, hb, dsh = ATTACK.human_decoy_cost(r.st, 20, 20, 12.5, 12.5)
    check("proj cost: knob off: the straight distance", math.abs(dsh - math.sqrt(18)) < 1e-9, tostring(dsh))
    C.HUMAN_DECOY_PROJECTED = true

    -- THE RE-PICK.  The bot heads for (16.5,15.5), 0.89 projected tiles
    -- from the human.  Spot B (25.5,15.5) is 90 degrees round: far.
    -- These test the trigger itself, so the own-tank range gate
    -- (HUMAN_DECOY_REPICK_SELF_GATE; our tank is at (10,10), 8.5 tiles from
    -- the spot) is off here.  The gate has its own tests below.
    local sv_self_gate = C.HUMAN_DECOY_REPICK_SELF_GATE
    C.HUMAN_DECOY_REPICK_SELF_GATE = false
    local function rbot(spots)
      local b = dbot(); chk(b, 100)
      local g = b.st.goal
      g.substate = "approach"
      g.standoff_mx, g.standoff_my, g.standoff_fx, g.standoff_fy = 16, 15, 16.5, 15.5
      g.scan_spots = spots
      return b, g
    end
    local near = { mx = 16, my = 15, cx = 16.5, cy = 15.5, has_los = true }
    local far  = { mx = 25, my = 15, cx = 25.5, cy = 15.5, has_los = true }
    local near2 = { mx = 14, my = 16, cx = 14.5, cy = 16.5, has_los = true }
    local function step(b, g, t) b.st.tick = t; chk(b, t); ATTACK._human_decoy_repick(b.st, g, b.w, b.inf) end
    -- A human standing still beside the bot's arc: one re-pick, then it
    -- keeps its spot and goes on (no loop).
    local b, g = rbot({ near, far })
    step(b, g, 200)
    check("re-pick: the human beside the spot: a re-pick, with the hard rule",
          g.substate == "plan_position" and g._hd_hard == true and g._hd_repicks == 1, tostring(g.substate))
    -- plan_position picks B; the human then walks beside B and stands there.
    g.standoff_mx, g.standoff_my, g.standoff_fx, g.standoff_fy = 25, 15, 25.5, 15.5
    g.scan_spots = { near, far }
    ATTACK._standoff_picked(b.st, g, b.inf)
    g.substate = "approach"
    check("re-pick: the re-pick's own spot keeps the count, the hard rule ends",
          g._hd_repicks == 1 and g._hd_hard == nil, tostring(g._hd_repicks))
    b.inf.objects[1].x, b.inf.objects[1].y = 24 * 256 + 128, 15 * 256 + 128
    local n_re = 0
    for t = 300, 1300, 10 do
      step(b, g, t)
      if g.substate ~= "approach" then n_re = n_re + 1; g.substate = "approach"; g.scan_spots = { near, far } end
    end
    check("re-pick: the human now stands still beside the new spot: no second re-pick (no loop)",
          n_re == 0 and g._hd_repicks == 1, tostring(n_re))
    -- A new standoff from another cause starts the count again.
    ATTACK._standoff_picked(b.st, g, b.inf)
    check("re-pick: a new standoff from another cause: the count starts again", g._hd_repicks == nil, "?")
    -- KEEL (no limit): the same human re-picks every REPICK_TICKS.
    C.HUMAN_DECOY_REPICK_MAX = 0
    b, g = rbot({ near, far })
    b.inf.objects[1].x, b.inf.objects[1].y = 15 * 256 + 128, 15 * 256 + 128
    n_re = 0
    for t = 200, 700, 10 do
      step(b, g, t)
      if g.substate ~= "approach" then n_re = n_re + 1; g.substate = "approach"; g.scan_spots = { near, far } end
    end
    check("re-pick: REPICK_MAX 0 (keel): a re-pick every REPICK_TICKS, no hard rule",
          n_re == 11 and g._hd_hard == nil, tostring(n_re))
    C.HUMAN_DECOY_REPICK_MAX = 1
    -- No spot outside 2 projected tiles: keep the spot, the re-pick is used.
    b, g = rbot({ near, near2 })
    step(b, g, 200)
    check("re-pick: no spot outside the rule: the bot keeps its spot",
          g.substate == "approach" and g.standoff_fx == 16.5 and g._hd_hard == nil
          and g._hd_repicks == 1, tostring(g.substate))
    step(b, g, 300)
    check("re-pick: and it does not try again", g.substate == "approach", tostring(g.substate))
    -- Straight distance with KEEL values: far (27.5,13.5) is > 5 straight.
    C.HUMAN_DECOY_PROJECTED, C.HUMAN_DECOY_MIN_TILES = false, 5
    b, g = rbot({ near, far })
    g.standoff_fx, g.standoff_fy = 19.5, 15.5   -- 4 tiles straight
    step(b, g, 200)
    check("re-pick: projected off: 4 straight tiles < 5 re-picks (old rule)",
          g.substate == "plan_position", tostring(g.substate))
    C.HUMAN_DECOY_PROJECTED, C.HUMAN_DECOY_MIN_TILES = true, 2
    b, g = rbot({ near, far })
    g.standoff_fx, g.standoff_fy = 12.5, 12.5   -- his line, 4.24 straight, 0 projected
    step(b, g, 200)
    check("re-pick: projected on: a spot behind him on his line re-picks",
          g.substate == "plan_position", tostring(g.substate))
    b, g = rbot({ near, far })
    g.standoff_fx, g.standoff_fy = 27.5, 13.5
    step(b, g, 200)
    check("re-pick: projected on: a spot 90 degrees round does not", g.substate == "approach", tostring(g.substate))
    C.HUMAN_DECOY_REPICK_SELF_GATE = sv_self_gate

    -- THE OWN-TANK RANGE GATE (Andrew Dec 8 2026, g06 bot1 t=3930).  The
    -- human is 0.89 projected tiles from the spot (16.5,15.5), so the
    -- re-pick wants to fire.  It waits while our tank is more than
    -- HUMAN_DECOY_REPICK_SELF_RANGE (5) tiles from the spot.
    ;(function()
      check("self gate: on live, range 5; mast and keel off",
            C.HUMAN_DECOY_REPICK_SELF_GATE == true and C.HUMAN_DECOY_REPICK_SELF_RANGE == 5
            and C.PRESETS.mast.HUMAN_DECOY_REPICK_SELF_GATE == false
            and C.PRESETS.keel.HUMAN_DECOY_REPICK_SELF_GATE == false, "?")
      local function at(bb, fx, fy)
        bb.inf.tankx, bb.inf.tanky = math.floor(fx * 256), math.floor(fy * 256)
      end
      -- Far: tank (10.5,10.5), 8.6 tiles off.  No re-pick, nothing counted.
      local bb, gg = rbot({ near, far })
      at(bb, 10.5, 10.5)
      step(bb, gg, 200)
      check("self gate: our tank 8.6 tiles off: no re-pick, nothing counted",
            gg.substate == "approach" and gg._hd_repicks == nil and gg._hd_hard == nil
            and bb.st._human_decoy.repick_t == nil, tostring(gg.substate))
      -- Just outside: 5.1 tiles straight east of the spot.
      at(bb, 21.6, 15.5)
      step(bb, gg, 210)
      check("self gate: 5.1 tiles off: still no re-pick", gg.substate == "approach", tostring(gg.substate))
      -- Near: 4.9 tiles off, the next think: the re-pick as before.
      at(bb, 21.4, 15.5)
      step(bb, gg, 220)
      check("self gate: 4.9 tiles off: the re-pick, with the hard rule",
            gg.substate == "plan_position" and gg._hd_hard == true and gg._hd_repicks == 1,
            tostring(gg.substate))
      -- Gate off: far away re-picks at once, as before.
      C.HUMAN_DECOY_REPICK_SELF_GATE = false
      bb, gg = rbot({ near, far })
      at(bb, 10.5, 10.5)
      step(bb, gg, 200)
      check("self gate off: 8.6 tiles off: the re-pick, as before",
            gg.substate == "plan_position" and gg._hd_repicks == 1, tostring(gg.substate))
      C.HUMAN_DECOY_REPICK_SELF_GATE = sv_self_gate
    end)()

    -- THE HARD RULE IN THE BLITZ PICK.  Spot near (best score) and far.
    local sv_margin = C.BLITZ_SPOT_LOS_MARGIN
    C.BLITZ_SPOT_LOS_MARGIN = 0
    -- C.STANDOFF_NO_WATER reads the terrain under each spot: grass map.
    local sv_gt0, sv_tm0 = _G.get_terrain, _G.TERRAIN_MASK
    _G.get_terrain = function() return C.T_GRASS end
    _G.TERRAIN_MASK = 0x0F
    local function bspots()
      return {
        { mx = 12, my = 12, cx = 12.5, cy = 12.5, has_los = true, total_score = 0, aim_wx = 5248, aim_wy = 5248 },
        { mx = 27, my = 13, cx = 27.5, cy = 13.5, has_los = true, total_score = 100, aim_wx = 5248, aim_wy = 5248 },
      }
    end
    b, g = rbot({})
    local mx = ATTACK._blitz_pick_from_scan(bspots(), b.st, 10, 10, nil, 20, 20, b.w, nil)
    check("blitz pick: no hard rule: the near spot (best score)", mx == 12, tostring(mx))
    g._hd_hard = true
    mx = ATTACK._blitz_pick_from_scan(bspots(), b.st, 10, 10, nil, 20, 20, b.w, nil)
    check("blitz pick: the hard rule: the far spot", mx == 27, tostring(mx))
    local only = bspots(); only[2] = nil
    mx = ATTACK._blitz_pick_from_scan(only, b.st, 10, 10, nil, 20, 20, b.w, nil)
    check("blitz pick: the hard rule with no other spot: as before", mx == 12, tostring(mx))
    g._hd_hard = nil

    -- THE ALLY RULE.  No decoy flag (dropped by hand here).
    -- Spots A (12,12) best, B (27,13).
    b.st._human_decoy = nil
    local function with_obj(o) b.inf.objects = { o } end
    local function tank(pn, mx2, my2, info2)
      return { type = 1, idnum = pn, x = mx2 * 256 + 128, y = my2 * 256 + 128, info = info2 or 0 }
    end
    with_obj(tank(0, 13, 13))   -- a human one square off A (diagonal)
    mx = ATTACK._blitz_pick_from_scan(bspots(), b.st, 10, 10, nil, 20, 20, b.w, b.inf)
    check("ally rule: a human next to A (one square, diagonal): B", mx == 27, tostring(mx))
    with_obj(tank(0, 14, 12))   -- two squares off
    mx = ATTACK._blitz_pick_from_scan(bspots(), b.st, 10, 10, nil, 20, 20, b.w, b.inf)
    check("ally rule: a human two squares off A: A", mx == 12, tostring(mx))
    with_obj(tank(2, 12, 12))   -- p2 made an ally bot (player_bots 0x04)
    b.inf.player_bots = 0x04
    mx = ATTACK._blitz_pick_from_scan(bspots(), b.st, 10, 10, nil, 20, 20, b.w, b.inf)
    check("ally rule: an ally bot on A's square: B", mx == 27, tostring(mx))
    with_obj(tank(2, 13, 12))
    mx = ATTACK._blitz_pick_from_scan(bspots(), b.st, 10, 10, nil, 20, 20, b.w, b.inf)
    check("ally rule: an ally bot next to A (not on it): A", mx == 12, tostring(mx))
    with_obj(tank(7, 12, 12, 0x80))
    mx = ATTACK._blitz_pick_from_scan(bspots(), b.st, 10, 10, nil, 20, 20, b.w, b.inf)
    check("ally rule: an enemy on A's square: A (no rule)", mx == 12, tostring(mx))
    b.inf.objects = { tank(0, 12, 12), tank(4, 27, 13) }
    b.inf.player_bots = 0x02
    mx = ATTACK._blitz_pick_from_scan(bspots(), b.st, 10, 10, nil, 20, 20, b.w, b.inf)
    check("ally rule: humans on both spots: as before (A)", mx == 12, tostring(mx))
    C.STANDOFF_AVOID_HUMAN_TILES, C.STANDOFF_AVOID_ALLY_BOT = 0, false
    with_obj(tank(0, 12, 12))
    mx = ATTACK._blitz_pick_from_scan(bspots(), b.st, 10, 10, nil, 20, 20, b.w, b.inf)
    check("ally rule: keel (both off): a human on A: A", mx == 12 and ATTACK.standoff_allies(b.inf) == nil, tostring(mx))
    C.STANDOFF_AVOID_HUMAN_TILES, C.STANDOFF_AVOID_ALLY_BOT = 1, true
    C.BLITZ_SPOT_LOS_MARGIN = sv_margin
    _G.get_terrain, _G.TERRAIN_MASK = sv_gt0, sv_tm0

    -- THE ALLY RULE IN THE TANK STANDOFF.  Grass everywhere; cost = the
    -- Manhattan distance from our tank at (10,10).  Enemy at (30,10), R 7:
    -- the cheapest ring square is (23,10).
    local sv_gt, sv_tm, sv_dij, sv_sh = _G.get_terrain, _G.TERRAIN_MASK, cpf.smart_cost_dij_only, cpf.dijkstra_shells_at
    _G.get_terrain = function() return C.T_GRASS end
    _G.TERRAIN_MASK = 0x0F
    cpf.smart_cost_dij_only = function(_, mx2, my2) return math.abs(mx2 - 10) + math.abs(my2 - 10) end
    cpf.dijkstra_shells_at = function() return 40 end
    local et = { mx = 30, my = 10 }
    b.inf.objects = {}
    local tx, ty = ATTACK.evaluate_tank_standoff(et, 10, 10, b.inf, b.w, b.st)
    check("tank standoff: no ally: (23,10)", tx == 23 and ty == 10, string.format("%s,%s", tostring(tx), tostring(ty)))
    b.inf.objects = { tank(0, 23, 10) }
    tx, ty = ATTACK.evaluate_tank_standoff(et, 10, 10, b.inf, b.w, b.st)
    check("tank standoff: a human on (23,10): a square off his ring",
          tx and (math.abs(tx - 23) > 1 or math.abs(ty - 10) > 1), string.format("%s,%s", tostring(tx), tostring(ty)))
    b.inf.player_bots = 0x03
    tx, ty = ATTACK.evaluate_tank_standoff(et, 10, 10, b.inf, b.w, b.st)
    check("tank standoff: an ally bot on (23,10): the next square, (24,9) or (24,11)",
          tx == 24 and (ty == 9 or ty == 11), string.format("%s,%s", tostring(tx), tostring(ty)))
    b.inf.player_bots = 0x02
    b.inf.objects = { tank(7, 23, 10, 0x80) }
    tx, ty = ATTACK.evaluate_tank_standoff(et, 10, 10, b.inf, b.w, b.st)
    check("tank standoff: an enemy on (23,10): (23,10)", tx == 23 and ty == 10, "?")
    _G.get_terrain, _G.TERRAIN_MASK, cpf.smart_cost_dij_only, cpf.dijkstra_shells_at = sv_gt, sv_tm, sv_dij, sv_sh

    -- THE ALLY RE-PICK (no decoy flag).  Spot (30,30); a human stops next
    -- to it after the pick.
    local function abot()
      local a = dbot()
      a.st._human_decoy = nil
      local ag = a.st.goal
      ag.substate = "approach"
      ag.standoff_mx, ag.standoff_my, ag.standoff_fx, ag.standoff_fy = 30, 30, 30.5, 30.5
      a.inf.objects = {}
      ATTACK._standoff_picked(a.st, ag, a.inf)
      return a, ag
    end
    local a, ag = abot()
    a.inf.objects = { tank(0, 31, 30) }
    ATTACK._ally_spot_repick(a.st, ag, a.inf)
    check("ally re-pick: the first sight is not a stop", ag.substate == "approach", tostring(ag.substate))
    ATTACK._ally_spot_repick(a.st, ag, a.inf)
    check("ally re-pick: the same position again: a re-pick", ag.substate == "plan_position", tostring(ag.substate))
    ag.standoff_mx, ag.standoff_my = 40, 40
    ATTACK._standoff_picked(a.st, ag, a.inf)
    ag.substate = "approach"
    a.inf.objects = { tank(0, 41, 40) }
    for _ = 1, 5 do ATTACK._ally_spot_repick(a.st, ag, a.inf) end
    check("ally re-pick: one per standoff", ag.substate == "approach", tostring(ag.substate))
    a, ag = abot()
    for i2 = 1, 5 do
      a.inf.objects = { tank(0, 31, 30) }
      a.inf.objects[1].x = a.inf.objects[1].x + i2 * 10
      ATTACK._ally_spot_repick(a.st, ag, a.inf)
    end
    check("ally re-pick: a human moving through: no re-pick", ag.substate == "approach", tostring(ag.substate))
    a, ag = abot()
    a.inf.objects = { tank(0, 31, 30) }
    ATTACK._standoff_picked(a.st, ag, a.inf)   -- he was there at the pick
    for _ = 1, 5 do ATTACK._ally_spot_repick(a.st, ag, a.inf) end
    check("ally re-pick: a human already there at the pick: no re-pick", ag.substate == "approach", tostring(ag.substate))
    a, ag = abot()
    C.STANDOFF_AVOID_HUMAN_TILES = 0
    a.inf.objects = { tank(0, 31, 30) }
    for _ = 1, 5 do ATTACK._ally_spot_repick(a.st, ag, a.inf) end
    check("ally re-pick: keel (0): never", ag.substate == "approach", tostring(ag.substate))
    C.STANDOFF_AVOID_HUMAN_TILES = 1
    C.HUMAN_DECOY_MIN_TILES = sv_min_tiles
  end)()

  -- KEEL: master off, nothing is touched and nothing is read.
  C.HUMAN_DECOY_AWARE = false
  block_calls = 0
  r = dbot(); chk(r, 100)
  check("keel: no flag, no block trace", flag(r) == nil and block_calls == 0, tostring(block_calls))
  r = hnbot(); chk(r, 100); ORD.human_near_suicide(r.st, r.w, r.inf, 100)
  check("keel: the human-near run starts as before, unmarked",
        r.st._suicide ~= nil and r.st._suicide.human_near == nil, "?")
  check("keel: the cost is nil", ATTACK.human_decoy_cost(r.st, 20, 20, 16.5, 15.5) == nil, "?")

  GA.block = saved_block
  C.ORDER_HUMAN_NEAR_NEEDS_SHOOTING, C.HUMAN_DECOY_AWARE = saved_ns, saved_aware
  C.HUMAN_SHOOTING_CHARGE_NOW = saved_hsc
  _G.EVENT_PING, _G.PING_KIND_CAUTION, _G.PING_KIND_BOT_COMMAND, _G.PING_KIND_ATTACK =
    saved_ev[1], saved_ev[2], saved_ev[3], saved_ev[4]
end

-- ─────────────────────────────────────────────────────────────────────────
-- FIGHT_COST_MULT: a script's multiplier on attack_tank, kill_lgm and
-- take_cover (Pillbox Tag sets it on its hunters while the prize stands as a
-- fort).
-- ─────────────────────────────────────────────────────────────────────────
print("\n== FIGHT_COST_MULT ==")
do
  local G = require("goals")
  local saved_m, saved_on = C.FIGHT_COST_MULT, C.FIGHT_COST_MULT_ENABLED
  local well = { armour = 40 }
  local crit = { armour = C.ARMOUR_CRITICAL }
  local KINDS = { "attack_tank", "kill_lgm", "take_cover" }
  local function g(kind, extra)
    local t = { kind = kind, mx = 10, my = 10 }
    for k, v in pairs(extra or {}) do t[k] = v end
    return t
  end
  -- true when every one of the three kinds gets `want`; else false and the
  -- first kind that did not.
  local function each(inf, want, extra, cost)
    for _, k in ipairs(KINDS) do
      if G.fight_cost_mult(inf, g(k, extra), cost) ~= want then return false, k end
    end
    return true, "-"
  end

  check("default: FIGHT_COST_MULT is 1 and the knob is on",
        C.FIGHT_COST_MULT == 1.0 and C.FIGHT_COST_MULT_ENABLED == true,
        tostring(C.FIGHT_COST_MULT) .. "/" .. tostring(C.FIGHT_COST_MULT_ENABLED))
  check("default: a number, so cfg=FIGHT_COST_MULT=10 is taken",
        type(C.FIGHT_COST_MULT) == "number", type(C.FIGHT_COST_MULT))
  check("keel turns the knob off", C.PRESETS.keel.FIGHT_COST_MULT_ENABLED == false, "?")
  check("not set: attack_tank, kill_lgm, take_cover x1", each(well, 1.0))

  C.FIGHT_COST_MULT = 4
  check("set 4: attack_tank, kill_lgm, take_cover x4", each(well, 4))

  C.FIGHT_COST_MULT = 10
  check("set 10: attack_tank x10", G.fight_cost_mult(well, g("attack_tank")) == 10,
        tostring(G.fight_cost_mult(well, g("attack_tank"))))
  check("set 10: kill_lgm x10", G.fight_cost_mult(well, g("kill_lgm")) == 10,
        tostring(G.fight_cost_mult(well, g("kill_lgm"))))
  check("set 10: take_cover x10", G.fight_cost_mult(well, g("take_cover")) == 10,
        tostring(G.fight_cost_mult(well, g("take_cover"))))
  check("set 10: take_cover with a real cost x10",
        G.fight_cost_mult(well, g("take_cover"), 42.5) == 10, "?")
  local others = { "attack_pill", "capture_pill", "defend_pill", "refuel_at_base",
                   "flee_to_base", "capture_base", "goto", "escape" }
  local all_one = true
  for _, k in ipairs(others) do
    if G.fight_cost_mult(well, g(k)) ~= 1.0 then all_one = false end
  end
  check("set 10: every other kind x1 (attack_pill, refuel, ...)", all_one, "?")
  check("set 10: an ordered row x1 (all three kinds)", each(well, 1.0, { _ordered = true }))
  check("set 10: the kill-me delivery row x1",
        G.fight_cost_mult(well, g("attack_tank", { km_ally_pn = 3 })) == 1.0, "?")
  check("set 10: armour at ARMOUR_CRITICAL x1 (fights back or hides at the normal price)",
        each(crit, 1.0))
  check("set 10: armour one above ARMOUR_CRITICAL x10",
        each({ armour = C.ARMOUR_CRITICAL + 1 }, 10))
  check("set 10: no goal x1", G.fight_cost_mult(well, nil) == 1.0, "?")
  check("set 10: take_cover reject sentinel (TAKE_COVER_REJECT_COST) x1",
        G.fight_cost_mult(well, g("take_cover"), C.TAKE_COVER_REJECT_COST) == 1.0, "?")
  check("set 10: a 1e30 display sentinel x1 (all three kinds)", each(well, 1.0, nil, 1e30))
  check("set 10: half the sentinel is still a score, x10",
        G.fight_cost_mult(well, g("take_cover"), C.TAKE_COVER_REJECT_COST * 0.5) == 10, "?")

  C.FIGHT_COST_MULT_ENABLED = C.PRESETS.keel.FIGHT_COST_MULT_ENABLED
  check("keel: set 10 is ignored, all three kinds x1", each(well, 1.0))
  C.FIGHT_COST_MULT_ENABLED = true

  -- A bad value from a script counts as 1 (review, 2026-10-15).
  local bad = { { "0", 0 }, { "-3", -3 }, { "0.5", 0.5 }, { "inf", math.huge },
                { "nan", 0 / 0 } }
  for _, b in ipairs(bad) do
    C.FIGHT_COST_MULT = b[2]
    check("set " .. b[1] .. ": counts as 1, all three kinds x1", each(well, 1.0))
  end
  C.FIGHT_COST_MULT = 1.5
  check("set 1.5: a value above 1 is used, x1.5", each(well, 1.5))

  C.FIGHT_COST_MULT = 1
  check("reset to 1: all three kinds x1 again", each(well, 1.0))

  C.FIGHT_COST_MULT, C.FIGHT_COST_MULT_ENABLED = saved_m, saved_on
end

-- ─────────────────────────────────────────────────────────────────────────
-- FIGHT_COST_MULT is round-scoped: a NEW brain never takes it from its
-- start-up init table. Every round starts every bot on a fresh brain built
-- from the last table the script handed it, so a hunter that ended a round
-- at x10 must start the next one at 1. This runs init.lua's real chunk-load
-- code (the BRAIN_INIT flatten and the cfg= parse) against a FRESH copy of
-- constants.lua, the way a new VM sees it, and stops it at the first module
-- after the parse.
-- ─────────────────────────────────────────────────────────────────────────
print("\n== FIGHT_COST_MULT is round-scoped ==")
do
  local saved_init, saved_arg = rawget(_G, "BRAIN_INIT"), rawget(_G, "BRAIN_INIT_ARG")
  local STOP = {}
  -- A fresh brain's start: answers the fresh constants table it wrote into,
  -- and whether the chunk ran as far as the first require after the parse.
  local function new_brain(init_tbl, arg)
    local freshC = dofile("constants.lua")
    rawset(_G, "BRAIN_INIT", init_tbl)
    rawset(_G, "BRAIN_INIT_ARG", arg)
    local chunk = assert(loadfile("init.lua"))
    local env = setmetatable({
      require = function(m)
        if m == "constants" then return freshC end
        if m == "bitcompat" then return require(m) end
        error(STOP)
      end,
    }, { __index = _G, __newindex = _G })
    setfenv(chunk, env)
    local ok, err = pcall(chunk)
    rawset(_G, "BRAIN_INIT", saved_init)
    rawset(_G, "BRAIN_INIT_ARG", saved_arg)
    return freshC, (not ok and err == STOP)
  end

  check("FIGHT_COST_MULT is on the round-scoped list",
        type(C.CFG_RUNTIME_ONLY) == "table" and C.CFG_RUNTIME_ONLY.FIGHT_COST_MULT == true, "?")

  local fc, reached = new_brain({ cfg = "FIGHT_COST_MULT=10" }, nil)
  check("new round: the start-up table's cfg was parsed", reached, tostring(reached))
  check("new round: a start-up table at x10 starts the brain at 1",
        fc.FIGHT_COST_MULT == 1.0, tostring(fc.FIGHT_COST_MULT))

  fc, reached = new_brain({ cfg = "FIGHT_COST_MULT=10",
                            cfg2 = "0;cfg=TANK_COMBAT_BASE_COST=31" }, nil)
  check("new round: another cfg= in the same table still lands",
        reached and fc.TANK_COMBAT_BASE_COST == 31, tostring(fc.TANK_COMBAT_BASE_COST))
  check("new round: and FIGHT_COST_MULT beside it stays at 1",
        fc.FIGHT_COST_MULT == 1.0, tostring(fc.FIGHT_COST_MULT))

  fc, reached = new_brain(nil, "cfg=FIGHT_COST_MULT=10")
  check("new brain: a start-up init arg at x10 starts at 1 too",
        reached and fc.FIGHT_COST_MULT == 1.0, tostring(fc.FIGHT_COST_MULT))

  fc, reached = new_brain({ cfg = "FIGHT_COST_MULT=10" }, nil)
  check("new round: the knob itself stays on (only the value is dropped)",
        fc.FIGHT_COST_MULT_ENABLED == true, tostring(fc.FIGHT_COST_MULT_ENABLED))

  check("the shared constants were not touched by the fresh brains",
        C.FIGHT_COST_MULT == 1.0, tostring(C.FIGHT_COST_MULT))
end

-- ─────────────────────────────────────────────────────────────────────────
-- REPAIR_FRIENDLY_FIRE_REJECT_TICKS (2026-11-01): how long a friendly shell
-- near our pill blocks its repair. Default 50 (1 s), KEEL 400 (8 s). Runs
-- init.lua's real chunk-load parse against a fresh constants.lua, as above.
-- ─────────────────────────────────────────────────────────────────────────
print("\n== REPAIR_FRIENDLY_FIRE_REJECT_TICKS knob ==")
do
  local saved_init, saved_arg = rawget(_G, "BRAIN_INIT"), rawget(_G, "BRAIN_INIT_ARG")
  local STOP = {}
  local function new_brain(arg)
    local freshC = dofile("constants.lua")
    rawset(_G, "BRAIN_INIT", nil)
    rawset(_G, "BRAIN_INIT_ARG", arg)
    local chunk = assert(loadfile("init.lua"))
    local env = setmetatable({
      require = function(m)
        if m == "constants" then return freshC end
        if m == "bitcompat" then return require(m) end
        error(STOP)
      end,
    }, { __index = _G, __newindex = _G })
    setfenv(chunk, env)
    local ok, err = pcall(chunk)
    rawset(_G, "BRAIN_INIT", saved_init)
    rawset(_G, "BRAIN_INIT_ARG", saved_arg)
    return freshC, (not ok and err == STOP)
  end

  check("default is 50 ticks (1 s)",
        C.REPAIR_FRIENDLY_FIRE_REJECT_TICKS == 50, tostring(C.REPAIR_FRIENDLY_FIRE_REJECT_TICKS))
  check("PRESETS.keel lists 400",
        C.PRESETS.keel.REPAIR_FRIENDLY_FIRE_REJECT_TICKS == 400,
        tostring(C.PRESETS.keel.REPAIR_FRIENDLY_FIRE_REJECT_TICKS))

  local fc, reached = new_brain(nil)
  check("no tokens: a new brain has 50",
        reached and fc.REPAIR_FRIENDLY_FIRE_REJECT_TICKS == 50,
        tostring(fc.REPAIR_FRIENDLY_FIRE_REJECT_TICKS))

  fc, reached = new_brain("cfg=REPAIR_FRIENDLY_FIRE_REJECT_TICKS=125")
  check("cfg=REPAIR_FRIENDLY_FIRE_REJECT_TICKS=125 sets 125",
        reached and fc.REPAIR_FRIENDLY_FIRE_REJECT_TICKS == 125,
        tostring(fc.REPAIR_FRIENDLY_FIRE_REJECT_TICKS))

  fc, reached = new_brain("preset=keel")
  check("preset=keel gives 400",
        reached and fc.REPAIR_FRIENDLY_FIRE_REJECT_TICKS == 400,
        tostring(fc.REPAIR_FRIENDLY_FIRE_REJECT_TICKS))

  fc, reached = new_brain("cfg=REPAIR_FRIENDLY_FIRE_REJECT_TICKS=10;preset=keel")
  check("cfg= beats preset=keel whatever the order",
        reached and fc.REPAIR_FRIENDLY_FIRE_REJECT_TICKS == 10,
        tostring(fc.REPAIR_FRIENDLY_FIRE_REJECT_TICKS))

  check("the shared constants were not touched by the fresh brains",
        C.REPAIR_FRIENDLY_FIRE_REJECT_TICKS == 50, tostring(C.REPAIR_FRIENDLY_FIRE_REJECT_TICKS))
end

-- ─────────────────────────────────────────────────────────────────────────
-- ORDER_NEAR_DEAD_PILL_CAPTURE (K): under an order, capture_pill for a dead
-- pill within ORDER_NEAR_DEAD_PILL_RADIUS squares of the tank is not given
-- the "order" reject, and wins the hold phase as a fight does.
-- ─────────────────────────────────────────────────────────────────────────
print("\n== ORDER_NEAR_DEAD_PILL_CAPTURE ==")
do
  local G = require("goals")
  local saved_on, saved_r = C.ORDER_NEAR_DEAD_PILL_CAPTURE, C.ORDER_NEAR_DEAD_PILL_RADIUS
  -- The tank is on (10,10) (I()).
  local function w_with(p) return { pills = { [0] = p } } end
  local function cap() return { kind = "capture_pill", target_id = 0, mx = 0, my = 0 } end
  local inf = I()

  check("default: the knob is on, radius 2",
        C.ORDER_NEAR_DEAD_PILL_CAPTURE == true and C.ORDER_NEAR_DEAD_PILL_RADIUS == 2,
        tostring(C.ORDER_NEAR_DEAD_PILL_CAPTURE) .. "/" .. tostring(C.ORDER_NEAR_DEAD_PILL_RADIUS))
  check("keel preset carries ORDER_NEAR_DEAD_PILL_CAPTURE = false",
        C.PRESETS.keel.ORDER_NEAR_DEAD_PILL_CAPTURE == false,
        tostring(C.PRESETS.keel.ORDER_NEAR_DEAD_PILL_CAPTURE))

  C.ORDER_NEAR_DEAD_PILL_CAPTURE = true
  check("on: a dead pill one square away is let through",
        G.order_near_dead_pill(w_with({ mx = 11, my = 10, health = 0, owner = "hostile" }), inf, cap()) == true, "false")
  check("on: our own team's dead pill two squares away (diagonal) too",
        G.order_near_dead_pill(w_with({ mx = 12, my = 8, health = 0, owner = "friendly" }), inf, cap()) == true, "false")
  check("on: a dead pill three squares away is still rejected",
        G.order_near_dead_pill(w_with({ mx = 13, my = 10, health = 0, owner = "hostile" }), inf, cap()) == false, "true")
  check("on: a live pill beside the tank is still rejected",
        G.order_near_dead_pill(w_with({ mx = 11, my = 10, health = 3, owner = "hostile" }), inf, cap()) == false, "true")
  check("on: a carried pill is still rejected",
        G.order_near_dead_pill(w_with({ mx = 10, my = 10, health = 0, in_tank = true }), inf, cap()) == false, "true")
  check("on: a row that is not capture_pill is still rejected",
        G.order_near_dead_pill(w_with({ mx = 11, my = 10, health = 0 }), inf,
                               { kind = "attack_pill", target_id = 0 }) == false, "true")
  check("on: a pill the world does not know is still rejected",
        G.order_near_dead_pill({ pills = {} }, inf, cap()) == false, "true")
  C.ORDER_NEAR_DEAD_PILL_RADIUS = 3
  check("radius 3: the dead pill three squares away is let through",
        G.order_near_dead_pill(w_with({ mx = 13, my = 10, health = 0 }), inf, cap()) == true, "false")
  C.ORDER_NEAR_DEAD_PILL_RADIUS = 2

  C.ORDER_NEAR_DEAD_PILL_CAPTURE = false
  check("off (keel): the dead pill beside the tank is rejected, as before",
        G.order_near_dead_pill(w_with({ mx = 11, my = 10, health = 0 }), inf, cap()) == false, "true")
  C.ORDER_NEAR_DEAD_PILL_CAPTURE, C.ORDER_NEAR_DEAD_PILL_RADIUS = saved_on, saved_r
end

-- ─────────────────────────────────────────────────────────────────────────
-- ORDER_HINT_HOLD_EXPIRY_FIX (L): the same hint again in the hold phase sets
-- the hold clock (ORDER_GOTO_HOLD_TICKS), not the 60 s focus.
-- ─────────────────────────────────────────────────────────────────────────
print("\n== ORDER_HINT_HOLD_EXPIRY_FIX ==")
do
  local saved = C.ORDER_HINT_HOLD_EXPIRY_FIX
  local HOLD  = C.ORDER_GOTO_HOLD_TICKS or 500
  local FOCUS = C.ORDER_FOCUS_TICKS or 3000
  local function refreshed(hold)
    local st, w, inf = ST(), W(), I()
    ORD.on_scenario_hint(st, w, inf, { verb = "goto", x = "40", y = "40" }, 100)
    ORD.update(st, w, inf, 101)
    local h = st.orders.held
    if not h then return nil end
    if hold then h.hold = true; h.arrived = 101 end
    ORD.on_scenario_hint(st, w, inf, { verb = "goto", x = "40", y = "40" }, 200)
    return st.orders.held == h and h.expiry or nil
  end

  check("keel preset carries ORDER_HINT_HOLD_EXPIRY_FIX = false",
        C.PRESETS.keel.ORDER_HINT_HOLD_EXPIRY_FIX == false,
        tostring(C.PRESETS.keel.ORDER_HINT_HOLD_EXPIRY_FIX))
  C.ORDER_HINT_HOLD_EXPIRY_FIX = true
  local e = refreshed(true)
  check("on: a repeated hint in the hold phase sets the hold clock",
        e == 200 + HOLD, tostring(e))
  e = refreshed(false)
  check("on: a repeated hint while travelling still sets the focus",
        e == 200 + FOCUS, tostring(e))
  C.ORDER_HINT_HOLD_EXPIRY_FIX = false
  e = refreshed(true)
  check("off (keel): a repeated hint in the hold phase sets the focus, as before",
        e == 200 + FOCUS, tostring(e))
  C.ORDER_HINT_HOLD_EXPIRY_FIX = saved
end

-- ─────────────────────────────────────────────────────────────────────────
-- PILL_DANGER_MULT: a script's multiplier on every pill's danger stamp
-- (Pillbox Tag sets 0.01 on every bot).
-- ─────────────────────────────────────────────────────────────────────────
print("\n== PILL_DANGER_MULT ==")
do
  check("default: PILL_DANGER_MULT is 1.0", C.PILL_DANGER_MULT == 1.0, tostring(C.PILL_DANGER_MULT))
  check("a number, so cfg=PILL_DANGER_MULT=0.01 is taken",
        type(C.PILL_DANGER_MULT) == "number", type(C.PILL_DANGER_MULT))
  check("keel preset carries PILL_DANGER_MULT = 1.0",
        C.PRESETS.keel.PILL_DANGER_MULT == 1.0, tostring(C.PRESETS.keel.PILL_DANGER_MULT))
end

-- ─────────────────────────────────────────────────────────────────────────
-- FINISH_RUN: a forced attack order on a pill with FINISH_RUN_MAX_ARMOUR
-- armour or less rides kill_hardline (attack.lua M.finish_run_update).
-- ─────────────────────────────────────────────────────────────────────────
print("\n== FINISH_RUN ==")
do
  local saved_on, saved_cap = C.FINISH_RUN, C.FINISH_RUN_MAX_ARMOUR
  local saved_retry = C.FINISH_RUN_RETRY_TICKS
  check("default: FINISH_RUN_RETRY_TICKS is 25", C.FINISH_RUN_RETRY_TICKS == 25,
        tostring(C.FINISH_RUN_RETRY_TICKS))
  check("keel preset carries FINISH_RUN_RETRY_TICKS = 0",
        C.PRESETS.keel.FINISH_RUN_RETRY_TICKS == 0,
        tostring(C.PRESETS.keel.FINISH_RUN_RETRY_TICKS))
  check("default: FINISH_RUN is on", C.FINISH_RUN == true, tostring(C.FINISH_RUN))
  check("default: FINISH_RUN_MAX_ARMOUR is 4", C.FINISH_RUN_MAX_ARMOUR == 4,
        tostring(C.FINISH_RUN_MAX_ARMOUR))
  check("keel preset carries FINISH_RUN = false",
        C.PRESETS.keel.FINISH_RUN == false, tostring(C.PRESETS.keel.FINISH_RUN))
  local function mk(hp, forced)
    local goal = { kind = "attack_pill", target_id = 0, mx = 10, my = 10,
                   substate = "plan_position" }
    local state = { tick = 100, goal = goal,
                    _order = forced and { force = true, kind = "attack_pill", tid = 0 } or nil }
    local world = { pills = { [0] = { health = hp, mx = 10, my = 10, owner = "hostile" } } }
    return goal, state, world
  end
  C.FINISH_RUN, C.FINISH_RUN_MAX_ARMOUR = true, 4
  local g, st, w = mk(3, true)
  local r = ATTACK.finish_run_update(g, st, w, {}, 100)
  check("forced order, armour 3: enters", r == true and g._finish_run == true
        and g.substate == "kill_hardline", tostring(g.substate))
  C.FINISH_RUN_RETRY_TICKS = 0
  g._hardline_abort = "no navigable tile beside pill"
  g._hardline_bad = { [1] = true }
  r = ATTACK.finish_run_update(g, st, w, {}, 101)
  check("retry 0 (keel), no square beside the pill: memory wiped, run goes on",
        r == true and g._finish_run and g._hardline_abort == nil and g._hardline_bad == nil,
        tostring(g._hardline_abort))
  C.FINISH_RUN_RETRY_TICKS = 25
  g._hardline_abort = "no navigable tile beside pill"
  g._hardline_bad = { [1] = true }
  r = ATTACK.finish_run_update(g, st, w, {}, 101)
  check("retry 25, no square beside the pill: back to plan_position",
        r == true and not g._finish_run and g.substate == "plan_position"
        and g._hardline_abort == nil and g._fr_retry_at == 126, tostring(g.substate))
  r = ATTACK.finish_run_update(g, st, w, {}, 125)
  check("retry 25: no new run before the wait is over",
        r == false and not g._finish_run, tostring(r))
  r = ATTACK.finish_run_update(g, st, w, {}, 126)
  check("retry 25: the run starts again when the wait is over",
        r == true and g._finish_run and g.substate == "kill_hardline", tostring(g.substate))
  w.pills[0].health = 6
  r = ATTACK.finish_run_update(g, st, w, {}, 102)
  check("armour over the cap: exits to plan_position",
        r == true and not g._finish_run and g.substate == "plan_position", tostring(g.substate))
  g, st, w = mk(5, true)
  r = ATTACK.finish_run_update(g, st, w, {}, 100)
  check("armour 5: no finish run", r == false and not g._finish_run, tostring(r))
  g, st, w = mk(3, false)
  r = ATTACK.finish_run_update(g, st, w, {}, 100)
  check("not a forced order: no finish run", r == false and not g._finish_run, tostring(r))
  g, st, w = mk(0, true)
  r = ATTACK.finish_run_update(g, st, w, {}, 100)
  check("dead pill: no finish run", r == false and not g._finish_run, tostring(r))
  C.FINISH_RUN = false
  g, st, w = mk(3, true)
  r = ATTACK.finish_run_update(g, st, w, {}, 100)
  check("off (keel): no finish run", r == false and not g._finish_run, tostring(r))
  C.FINISH_RUN, C.FINISH_RUN_MAX_ARMOUR = saved_on, saved_cap
  C.FINISH_RUN_RETRY_TICKS = saved_retry
end

-- ─────────────────────────────────────────────────────────────────────────
-- ORDER_SKIPS_WARMUP and ORDER_GOAL_KIND_FIX (review of PR #510,
-- finding 1).  On (live): a held order skips warm-up and special_mode_goal,
-- and the order's goal kind follows the target.  Off (keel): the old
-- behaviour, checked here one change at a time.
-- ─────────────────────────────────────────────────────────────────────────
print("\n== ORDER_SKIPS_WARMUP / ORDER_GOAL_KIND_FIX ==")
do
  local G = require("goals")
  local saved_skip, saved_fix = C.ORDER_SKIPS_WARMUP, C.ORDER_GOAL_KIND_FIX
  check("ORDER_SKIPS_WARMUP live = true", C.ORDER_SKIPS_WARMUP == true, tostring(C.ORDER_SKIPS_WARMUP))
  check("ORDER_SKIPS_WARMUP keel = false", C.PRESETS.keel.ORDER_SKIPS_WARMUP == false,
        tostring(C.PRESETS.keel.ORDER_SKIPS_WARMUP))
  check("ORDER_GOAL_KIND_FIX live = true", C.ORDER_GOAL_KIND_FIX == true, tostring(C.ORDER_GOAL_KIND_FIX))
  check("ORDER_GOAL_KIND_FIX keel = false", C.PRESETS.keel.ORDER_GOAL_KIND_FIX == false,
        tostring(C.PRESETS.keel.ORDER_GOAL_KIND_FIX))

  -- (a) "capture pill 5" on live hostile pill 5.
  local st, w, inf = ST(), W(), I()
  local og = G.order_goal(st, w, inf, { kind = "capture_pill", tid = 5 })
  check("fix on: capture order on a live enemy pill becomes attack_pill",
        og and og.kind == "attack_pill", tostring(og and og.kind))
  C.ORDER_GOAL_KIND_FIX = false
  og = G.order_goal(st, w, inf, { kind = "capture_pill", tid = 5 })
  check("fix off (keel): it stays capture_pill",
        og and og.kind == "capture_pill", tostring(og and og.kind))
  C.ORDER_GOAL_KIND_FIX = true

  -- (b) base orders: a live hostile base and the neutral base 3.
  w.bases[6] = { mx = 70, my = 70, owner = "hostile", health = 9 }
  og = G.order_goal(st, w, inf, { kind = "capture_base", tid = 6 })
  check("fix on: capture order on a live hostile base becomes attack_base",
        og and og.kind == "attack_base", tostring(og and og.kind))
  og = G.order_goal(st, w, inf, { kind = "attack_base", tid = 3 })
  check("fix on: attack order on a neutral base becomes capture_base",
        og and og.kind == "capture_base", tostring(og and og.kind))
  C.ORDER_GOAL_KIND_FIX = false
  og = G.order_goal(st, w, inf, { kind = "capture_base", tid = 6 })
  check("fix off (keel): capture_base on a live hostile base is kept",
        og and og.kind == "capture_base", tostring(og and og.kind))
  og = G.order_goal(st, w, inf, { kind = "attack_base", tid = 3 })
  check("fix off (keel): attack_base on a neutral base is kept",
        og and og.kind == "attack_base", tostring(og and og.kind))
  C.ORDER_GOAL_KIND_FIX = true

  -- (d) "capture pill 9" on our own live pill 9.
  local k, ns, tid, err = ORD.goal_kind({ verb = "capture", target = { kind = "pill", id = 9 } }, W(), I())
  check("fix on: capture on our live pill is turned down",
        k == nil and err == "pill #9 is already ours", tostring(err))
  C.ORDER_GOAL_KIND_FIX = false
  k, ns, tid, err = ORD.goal_kind({ verb = "capture", target = { kind = "pill", id = 9 } }, W(), I())
  check("fix off (keel): capture on our live pill is a capture_pill order",
        k == "capture_pill" and ns == true and tid == 9 and err == nil,
        tostring(k) .. "/" .. tostring(ns) .. "/" .. tostring(err))
  C.ORDER_GOAL_KIND_FIX = true

  -- (c) pick_goal with a held order on pill 5.  warm_ready and
  -- special_mode_goal are stubbed.  Goal selection's first call is
  -- clock_us(); the stub counts it and stops pick_goal there (pcall), so
  -- gs_calls says whether goal selection was reached.
  local saved_warm, saved_sm = G.warm_ready, G.special_mode_goal
  local saved_clock = rawget(_G, "clock_us")
  local gs_calls = 0
  rawset(_G, "clock_us", function() gs_calls = gs_calls + 1; error("stop: goal selection") end)
  local sm_calls = 0
  local SM = { kind = "special_mode_sentinel", mx = 0, my = 0 }
  G.special_mode_goal = function() sm_calls = sm_calls + 1; return SM end
  local WC = { kind = "capture_pill", target_id = 7, mx = 40, my = 40 }
  local function pg_bot()
    local b = BOT(1, 10, 10)
    b.st._order = { kind = "attack_pill", tkind = "pill", tid = 5 }
    b.st.pool_cache = { [4] = { goal = WC, cost = 1 } }
    b.st.auto_explore = false
    return b
  end
  local function run_pg(b)
    gs_calls = 0
    local ok, g = pcall(G.pick_goal, b.st, b.w, b.inf, true)
    return ok and g or nil
  end

  -- Not warm: the cheap capture_pill from pool_cache[4] is the warm-up pick.
  G.warm_ready = function() return false end
  local g = run_pg(pg_bot())
  check("skip on, not warm: no warm-up pick, goal selection runs",
        g ~= WC and gs_calls == 1, tostring(g and g.kind) .. "/" .. gs_calls)
  C.ORDER_SKIPS_WARMUP = false
  g = run_pg(pg_bot())
  check("skip off (keel), not warm: the held order waits (warm-up pick)",
        g == WC and gs_calls == 0, tostring(g and g.kind) .. "/" .. gs_calls)
  C.ORDER_SKIPS_WARMUP = true

  -- Warm: special_mode_goal is skipped with an order held.
  G.warm_ready = function() return true end
  sm_calls = 0
  g = run_pg(pg_bot())
  check("skip on, warm: special_mode_goal is not asked, goal selection runs",
        sm_calls == 0 and g ~= SM and gs_calls == 1, tostring(sm_calls) .. "/" .. gs_calls)
  C.ORDER_SKIPS_WARMUP = false
  sm_calls = 0
  g = run_pg(pg_bot())
  check("skip off (keel), warm: special_mode_goal runs and wins",
        sm_calls == 1 and g == SM, tostring(sm_calls) .. "/" .. tostring(g and g.kind))
  C.ORDER_SKIPS_WARMUP = true

  G.warm_ready, G.special_mode_goal = saved_warm, saved_sm
  rawset(_G, "clock_us", saved_clock)
  C.ORDER_SKIPS_WARMUP, C.ORDER_GOAL_KIND_FIX = saved_skip, saved_fix
end

-- =========================================================================
-- STUCK LOOKAHEAD COLLAPSE (PR #593).  Two knobs, both keel false:
--   STUCK_COLLAPSE_NEEDS_CLIP  the collapse to the tank's own square fires
--                              only when the next step is blocked
--                              (steering._next_step_blocked)
--   STUCK_COLLAPSE_BRAKE       while collapsed, slow to ORBIT_BRAKE_SPEED
--                              (the "collapse_brake" throttle branch)
-- The terrain is a table (grass by default) and the path search is stubbed.
-- =========================================================================
;(function()
  print("steering.lua -- stuck lookahead collapse: next_step_blocked")
  local ST = require("steering")
  local UT = require("util")
  local saved = { gt = _G.get_terrain, tm = _G.TERRAIN_MASK,
                  kl = _G.KEY_TURNLEFT, kr = _G.KEY_TURNRIGHT,
                  kf = _G.KEY_FASTER, ks = _G.KEY_SLOWER, ksh = _G.KEY_SHOOT,
                  pt = cpf.path_to, tp = cpf.trace_path, ps = cpf.predict_stop,
                  clip = C.STUCK_COLLAPSE_NEEDS_CLIP, brake = C.STUCK_COLLAPSE_BRAKE,
                  lstep = C.STUCK_COLLAPSE_L_STEP }
  local TMAP = {}
  _G.TERRAIN_MASK = 0x0F
  _G.get_terrain = function(mx, my) return TMAP[my * 256 + mx] or C.T_GRASS end
  local function wc(m) return m * 256 + 128 end
  local function inf(tx, ty, objs)
    return { tankx = tx, tanky = ty, objects = objs or {}, player_number = 0 }
  end
  local function nsb(world, info, nx, ny)
    return ST._next_step_blocked(world, info, bit.rshift(info.tankx, 8),
                                 bit.rshift(info.tanky, 8), nx, ny)
  end
  local W0 = { pill_at = {} }
  local centre = inf(wc(30), wc(30))

  -- Each row: name, terrain {key -> type}, world, info, step x, step y,
  -- expected.  The tank is on (30,30) unless the row says otherwise.
  local function pill_w(health)
    return { pill_at = { [30 * 256 + 31] = { { pill = { health = health } } } } }
  end
  local tank_on_step = { { type = _G.OBJECT_TANK, idnum = 5, x = wc(31), y = wc(30) } }
  local own_on_step  = { { type = _G.OBJECT_TANK, idnum = 0, x = wc(31), y = wc(30) } }
  local rows = {
    { "open grass step: not blocked", {}, W0, centre, 31, 30, false },
    { "own square: blocked (old collapse)", {}, W0, centre, 30, 30, true },
    { "building step: blocked", { [30 * 256 + 31] = C.T_BUILDING }, W0, centre, 31, 30, true },
    { "half building step: blocked", { [30 * 256 + 31] = C.T_HALFBUILD }, W0, centre, 31, 30, true },
    { "deep sea step: blocked", { [30 * 256 + 31] = C.T_DEEPSEA }, W0, centre, 31, 30, true },
    { "step off the map: blocked", {}, W0, inf(wc(0), wc(30)), -1, 30, true },
    { "live pillbox on step: blocked", {}, pill_w(5), centre, 31, 30, true },
    { "dead pillbox on step: not blocked", {}, pill_w(0), centre, 31, 30, false },
    { "no world table: pillbox test skipped", {}, nil, centre, 31, 30, false },
    { "another tank on step: blocked", {}, W0, inf(wc(30), wc(30), tank_on_step), 31, 30, true },
    { "own tank in the list: not blocked", {}, W0, inf(wc(30), wc(30), own_on_step), 31, 30, false },
    { "diagonal, both corners open: not blocked", {}, W0, centre, 31, 31, false },
    { "diagonal, x corner a building: blocked", { [30 * 256 + 31] = C.T_BUILDING }, W0, centre, 31, 31, true },
    { "diagonal, y corner a building: blocked", { [31 * 256 + 30] = C.T_BUILDING }, W0, centre, 31, 31, true },
    -- The sweep walks U.bresenham, which leaves out both end squares, so a
    -- one-square step has no square to sweep (as the code is now).
    { "side sweep: one-square step, off centre south, wall south of step: not blocked",
      { [31 * 256 + 31] = C.T_BUILDING }, W0, inf(wc(30), wc(30) + 100), 31, 30, false },
    { "side sweep: two-square step, off centre south, wall south of mid square: blocked",
      { [31 * 256 + 31] = C.T_BUILDING }, W0, inf(wc(30), wc(30) + 100), 32, 30, true },
    { "side sweep: two-square step, centred, wall south of mid square: not blocked",
      { [31 * 256 + 31] = C.T_BUILDING }, W0, centre, 32, 30, false },
    { "side sweep: centred, wall south of step: not blocked",
      { [31 * 256 + 31] = C.T_BUILDING }, W0, centre, 31, 30, false },
    { "side sweep: off centre north, wall south of step: not blocked",
      { [31 * 256 + 31] = C.T_BUILDING }, W0, inf(wc(30), wc(30) - 100), 31, 30, false },
    -- River is drivable: a step between land and river is open.  Deep sea
    -- stays blocked (the row above, and from a river square below).
    { "edge: grass to river: not blocked", { [30 * 256 + 31] = C.T_RIVER }, W0, centre, 31, 30, false },
    { "edge: river to grass: not blocked", { [30 * 256 + 30] = C.T_RIVER }, W0, centre, 31, 30, false },
    { "edge: river to deep sea: blocked",
      { [30 * 256 + 30] = C.T_RIVER, [30 * 256 + 31] = C.T_DEEPSEA }, W0, centre, 31, 30, true },
    { "edge: river to river: not blocked",
      { [30 * 256 + 30] = C.T_RIVER, [30 * 256 + 31] = C.T_RIVER }, W0, centre, 31, 30, false },
  }
  for _, r in ipairs(rows) do
    for key in pairs(TMAP) do TMAP[key] = nil end
    for key, v in pairs(r[2]) do TMAP[key] = v end
    local got = nsb(r[3], r[4], r[5], r[6])
    check(r[1], got == r[7], tostring(got))
  end
  for key in pairs(TMAP) do TMAP[key] = nil end

  -- The collapse_brake throttle branch, through steering.steer.
  -- A capture_base drive east along y=30 (plow-through, so the old code
  -- holds KEY_FASTER on its own square).  The path's next step is (31,30);
  -- another tank on it makes the step blocked.  The stuck window opened
  -- `ago` thinks back: 40 is past STUCK_LOOKAHEAD_COLLAPSE_TICKS (30) and
  -- short of STUCK_TICKS (100), so only the collapse can fire.
  print("steering.lua -- stuck lookahead collapse: the collapse_brake throttle")
  _G.KEY_TURNLEFT, _G.KEY_TURNRIGHT, _G.KEY_FASTER, _G.KEY_SLOWER, _G.KEY_SHOOT =
    0x04, 0x08, 0x10, 0x20, 0x01
  local FAST, SLOW = 0x10, 0x20
  local CHAIN = { 30, 30, 31, 30, 32, 30, 33, 30 }
  cpf.path_to      = function() return 1, 31, 30 end
  cpf.trace_path   = function() return CHAIN end
  cpf.predict_stop = function(x, y) return x, y end
  local TICK = 1000
  -- o: clip, brake (the knobs), speed, off (world units east of the square's
  -- centre), ago, blocker (a tank on the step), stale (a _collapse_tick left
  -- from the think before).  Returns keys, collapsed this think, target is
  -- the own square.
  local function drive(o)
    C.STUCK_COLLAPSE_NEEDS_CLIP, C.STUCK_COLLAPSE_BRAKE = o.clip, o.brake
    local tx, ty = wc(30) + (o.off or 0), wc(30)
    local objs = o.blocker
      and { { type = _G.OBJECT_TANK, idnum = 5, x = wc(31), y = wc(30) } } or {}
    local info = { tankx = tx, tanky = ty, speed = o.speed, direction = 64,
                   tank_angle = 64, objects = objs, player_number = 0,
                   inboat = false, armor = 40, shells = 40, mines = 0, trees = 0 }
    local d = math.max(math.abs(tx - wc(31)), math.abs(ty - wc(30)))
    local goal = { kind = "capture_base", mx = 40, my = 30, wx = wc(40), wy = wc(30) }
    local state = { tick = TICK, builder = {}, goal = goal,
                    pf = { status = "done", next_mx = 31, next_my = 30, path_chain = CHAIN },
                    stuck_progress = { best_d = d, next_mx = 31, next_my = 30,
                                       since = TICK - o.ago, acc_best = d,
                                       acc_since = TICK - o.ago, final_step = false },
                    _collapse_tick = o.stale and (TICK - 1) or nil }
    local keys = ST.steer(state, { pill_at = {}, pills = {}, bases = {} }, info, goal)
    local own = state._steer_lx == 30 and state._steer_ly == 30
    return keys, (state._collapse_tick == TICK) and own, own
  end
  local function has(k, b) return bit.band(k, b) ~= 0 end
  local function ks(k) return string.format("0x%02x", k) end

  local k_on, fired_on   = drive{ clip = true, brake = true, speed = 30, ago = 40, blocker = true }
  local k_off, fired_off = drive{ clip = true, brake = false, speed = 30, ago = 40, blocker = true }
  check("blocked step, window 40: the collapse fires (brake on)", fired_on, tostring(fired_on))
  check("blocked step, window 40: the collapse fires (brake off)", fired_off, tostring(fired_off))
  check("brake on, collapsed, speed 30: KEY_SLOWER, no KEY_FASTER",
        has(k_on, SLOW) and not has(k_on, FAST), ks(k_on))
  check("brake off, collapsed, speed 30: old plow, KEY_FASTER, no KEY_SLOWER",
        has(k_off, FAST) and not has(k_off, SLOW), ks(k_off))
  local k = drive{ clip = true, brake = true, speed = C.ORBIT_BRAKE_SPEED, ago = 40, blocker = true }
  check("brake on, collapsed, at ORBIT_BRAKE_SPEED: no throttle key",
        not has(k, SLOW) and not has(k, FAST), ks(k))
  k = drive{ clip = true, brake = true, speed = 0, ago = 40, blocker = true }
  check("brake on, collapsed, standstill on the centre: no throttle key",
        not has(k, FAST) and not has(k, SLOW), ks(k))
  k = drive{ clip = true, brake = true, speed = 0, off = 100, ago = 40, blocker = true }
  check("brake on, collapsed, standstill off the centre: KEY_FASTER",
        has(k, FAST) and not has(k, SLOW), ks(k))
  k = drive{ clip = true, brake = false, speed = 0, ago = 40, blocker = true }
  check("brake off, collapsed, standstill on the centre: old KEY_FASTER",
        has(k, FAST), ks(k))

  -- Not collapsed this think: the brake knob changes nothing.
  local function same(name, o)
    o.brake = true
    local a, fa, owna = drive(o)
    o.brake = false
    local b = drive(o)
    check(name, a == b and not fa and not owna, ks(a) .. " vs " .. ks(b))
  end
  same("window 5 (no collapse): brake on keys = brake off keys",
       { clip = true, speed = 30, ago = 5, blocker = true })
  same("stale _collapse_tick from the last think: brake on keys = brake off keys",
       { clip = true, speed = 30, ago = 5, blocker = true, stale = true })
  same("open step, NEEDS_CLIP on: no collapse, brake on keys = brake off keys",
       { clip = true, speed = 30, ago = 40, blocker = false })

  -- Keel (both knobs off): the open step still collapses, at plow speed.
  local kk, fk = drive{ clip = false, brake = false, speed = 30, ago = 40, blocker = false }
  check("keel: open step, window 40: the collapse fires (old code)", fk, tostring(fk))
  check("keel: collapsed: KEY_FASTER, no KEY_SLOWER (old plow)",
        has(kk, FAST) and not has(kk, SLOW), ks(kk))

  -- C.STUCK_COLLAPSE_L_STEP (2026-12-15, REFIT sfbox): a diagonal step with
  -- one blocked corner square.  The collapse aims at the open corner square,
  -- not the tank's own square.  The case of hvm15 g04 p1: base 0 north-west,
  -- our live pill 0 on the south corner square, the east corner square open.
  print("steering.lua -- stuck lookahead collapse: STUCK_COLLAPSE_L_STEP")
  check("L-step knob default on", C.STUCK_COLLAPSE_L_STEP == true, tostring(C.STUCK_COLLAPSE_L_STEP))
  check("L-step knob keel false", C.PRESETS.keel.STUCK_COLLAPSE_L_STEP == false)
  check("L-step knob mast false", C.PRESETS.mast.STUCK_COLLAPSE_L_STEP == false)
  local LC = ST._l_step_corner
  local function pill_at(x, y)
    return { pill_at = { [y * 256 + x] = { { pill = { health = 5 } } } } }
  end
  local lrows = {
    -- name, terrain, world, step x, step y, want x, want y (nil = none)
    { "straight step: none", {}, W0, 31, 30, nil, nil },
    { "own square: none", {}, W0, 30, 30, nil, nil },
    { "two-square diagonal: none", { [30 * 256 + 31] = C.T_BUILDING }, W0, 32, 32, nil, nil },
    { "diagonal, both corners open: none", {}, W0, 31, 31, nil, nil },
    { "diagonal, both corners blocked: none",
      { [30 * 256 + 31] = C.T_BUILDING, [31 * 256 + 30] = C.T_BUILDING }, W0, 31, 31, nil, nil },
    { "diagonal, next square blocked: none", { [31 * 256 + 31] = C.T_BUILDING,
      [30 * 256 + 31] = C.T_BUILDING }, W0, 31, 31, nil, nil },
    { "diagonal, x corner a building: the y corner", { [30 * 256 + 31] = C.T_BUILDING }, W0, 31, 31, 30, 31 },
    { "diagonal, y corner a building: the x corner", { [31 * 256 + 30] = C.T_BUILDING }, W0, 31, 31, 31, 30 },
    { "diagonal north-west, live pill south (hvm15 g04): the north corner",
      {}, pill_at(29, 30), 29, 29, 30, 29 },
    { "diagonal, dead pill on a corner: none", {},
      { pill_at = { [30 * 256 + 31] = { { pill = { health = 0 } } } } }, 31, 31, nil, nil },
  }
  for _, r in ipairs(lrows) do
    for key in pairs(TMAP) do TMAP[key] = nil end
    for key, v in pairs(r[2]) do TMAP[key] = v end
    local cx, cy = LC(r[3], centre, 30, 30, r[4], r[5])
    check(r[1], cx == r[6] and cy == r[7], tostring(cx) .. "," .. tostring(cy))
  end
  for key in pairs(TMAP) do TMAP[key] = nil end

  -- Through steering.steer: a refuel drive to (29,29) from (30,30), our live
  -- pill on (29,30).  The stuck window is 40 thinks old, so the collapse
  -- fires.  Knob on: the target is the north corner (30,29).  Knob off: the
  -- tank's own square (30,30), as before.
  local DCHAIN = { 30, 30, 29, 29 }
  cpf.path_to      = function() return 1, 29, 29 end
  cpf.trace_path   = function() return DCHAIN end
  local function ldrive(on)
    C.STUCK_COLLAPSE_NEEDS_CLIP, C.STUCK_COLLAPSE_BRAKE, C.STUCK_COLLAPSE_L_STEP = true, true, on
    local tx, ty = wc(30) + 112, wc(30) - 100
    local info = { tankx = tx, tanky = ty, speed = 8, direction = 224,
                   tank_angle = 224, objects = {}, player_number = 0,
                   inboat = false, armor = 40, shells = 10, mines = 0, trees = 0 }
    local d = math.max(math.abs(tx - wc(29)), math.abs(ty - wc(29)))
    local goal = { kind = "refuel_at_base", mx = 29, my = 29, wx = wc(29), wy = wc(29) }
    local w = pill_at(29, 30)
    w.pills, w.bases = {}, {}
    local state = { tick = TICK, builder = {}, goal = goal,
                    pf = { status = "done", next_mx = 29, next_my = 29, path_chain = DCHAIN },
                    stuck_progress = { best_d = d, next_mx = 29, next_my = 29,
                                       since = TICK - 40, acc_best = d,
                                       acc_since = TICK - 40, final_step = true } }
    ST.steer(state, w, info, goal)
    return state._steer_lx, state._steer_ly, state._collapse_tick == TICK
  end
  local lx, ly, col = ldrive(true)
  check("L-step on: the collapse aims at the open corner (30,29)", lx == 30 and ly == 29,
        tostring(lx) .. "," .. tostring(ly))
  check("L-step on: no own-square brake (_collapse_tick not set)", not col, tostring(col))
  lx, ly, col = ldrive(false)
  check("L-step off (MAST): the collapse aims at the own square (30,30)", lx == 30 and ly == 30,
        tostring(lx) .. "," .. tostring(ly))
  check("L-step off (MAST): own-square brake set", col, tostring(col))
  C.STUCK_COLLAPSE_L_STEP = saved.lstep

  _G.get_terrain, _G.TERRAIN_MASK = saved.gt, saved.tm
  _G.KEY_TURNLEFT, _G.KEY_TURNRIGHT, _G.KEY_FASTER, _G.KEY_SLOWER, _G.KEY_SHOOT =
    saved.kl, saved.kr, saved.kf, saved.ks, saved.ksh
  cpf.path_to, cpf.trace_path, cpf.predict_stop = saved.pt, saved.tp, saved.ps
  C.STUCK_COLLAPSE_NEEDS_CLIP, C.STUCK_COLLAPSE_BRAKE = saved.clip, saved.brake
  UT.reset()
end)()

-- ── KILL_HARDLINE_RECHECK ───────────────────────────────────────────────
-- plan_position tests the kill_hardline gate once. With the knob on, a take
-- in approach / aim / in_range_* tests it again each think, so a tank that
-- planned from far off rushes the 1-HP pill once it is in range.
print("attack.lua -- KILL_HARDLINE_RECHECK")
do
  local saved = C.KILL_HARDLINE_RECHECK
  local function rig(tmx, sub)
    local r = BOT(1, tmx, 20)
    local p = r.w.pills[5]
    p.health, p.anger = 1, 0
    r.w.pill_at = { [20 * 256 + 20] = { { id = 5, pill = p } } }
    r.st.tick = 500
    local g = { kind = "attack_pill", target_id = 5, mx = 20, my = 20, substate = sub,
                _kill_rush_decided = true,
                standoff_mx = 14, standoff_my = 20, standoff_fx = 14.5, standoff_fy = 20.5 }
    r.st.goal = g
    return r, g
  end
  -- A case that does not switch runs on into code that needs the engine
  -- (cpf_simulate_shot); the re-check comes before it, so only the substate
  -- it leaves counts.
  local function step(g, r) pcall(ATTACK.update_attack_substate, g, r.st, r.w, r.inf) end
  check("knob default on", C.KILL_HARDLINE_RECHECK == true, tostring(C.KILL_HARDLINE_RECHECK))
  check("knob keel false", C.PRESETS.keel.KILL_HARDLINE_RECHECK == false)
  check("knob mast false", C.PRESETS.mast.KILL_HARDLINE_RECHECK == false)
  C.KILL_HARDLINE_RECHECK = true
  for _, sub in ipairs({ "approach", "aim", "in_range_position", "in_range_aim_pre",
                         "in_range_aim", "in_range_aim_finetune" }) do
    local r, g = rig(15, sub)
    ATTACK.update_attack_substate(g, r.st, r.w, r.inf)
    check("knob on, " .. sub .. ", 1-HP calm pill 5 squares off: kill_hardline",
          g.substate == "kill_hardline" and g._kill_rush == true, tostring(g.substate))
  end
  local r, g = rig(15, "build_walls")
  step(g, r)
  check("knob on, build_walls: no switch", g.substate ~= "kill_hardline", tostring(g.substate))
  r, g = rig(5, "approach")                     -- 15 squares off > HARDLINE_ENGAGE_RANGE
  step(g, r)
  check("knob on, out of HARDLINE_ENGAGE_RANGE: no switch", g.substate ~= "kill_hardline", tostring(g.substate))
  r, g = rig(15, "approach")
  r.w.pills[5].anger = 0.9
  step(g, r)
  check("knob on, angry pill: no switch", g.substate ~= "kill_hardline", tostring(g.substate))
  r, g = rig(15, "approach")
  r.inf.armour = 2
  step(g, r)
  check("knob on, armour below ATTACK_RUSH_MIN_ARMOUR: no switch", g.substate ~= "kill_hardline", tostring(g.substate))
  r, g = rig(15, "approach")
  g._charge_now_careful = true
  step(g, r)
  check("knob on, fell back from kill_hardline (careful): no switch", g.substate ~= "kill_hardline", tostring(g.substate))
  r, g = rig(15, "approach")
  r.w.pills[5].health = 4
  step(g, r)
  check("knob on, pill at 4 HP: no switch", g.substate ~= "kill_hardline", tostring(g.substate))
  C.KILL_HARDLINE_RECHECK = false
  r, g = rig(15, "approach")
  step(g, r)
  check("knob off: decided once, approach stays", g.substate ~= "kill_hardline", tostring(g.substate))
  C.KILL_HARDLINE_RECHECK = saved
end

print(string.format("\n%d passed, %d failed", pass, fail))
os.exit(fail == 0 and 0 or 1)
