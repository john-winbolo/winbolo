/*
 * Copyright (c) 1998-2026 John Morrison.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 */

/*********************************************************
*Name:          Lang
*Filename:      lang.c
*Author:        John Morrison
*Purpose:
*  Cross-platform string table (English built-in) plus an
*  optional runtime override table loaded from data/lang/<code>.txt.
*  The static langTable[] below remains the source of truth
*  for English; non-English builds layer overrides on top.
*********************************************************/

#include "../lang.h"
#include "../../common/wb_log.h"
#include "../../bolo/public/word_filter.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__IPHONEOS__)
#include <dirent.h>
#endif

static char langFileName[FILENAME_MAX];

typedef struct { unsigned int id; const char *text; } LangEntry;

static const LangEntry langTable[] = {
    {154,  "TCP/IP"},
    {157,  "OK"},
    {158,  "Quit"},
    {161,  "English (Default)"},
    {162,  "Author: "},
    {163,  "John Morrison"},
    {166,  "Notes: "},
    {167,  "None."},
    {168,  "Note: Missing translations are shown in English."},
    {169,  "About WinBolo"},
    {171,  "Alliance Request"},
    {172,  "Accept"},
    {173,  "Reject"},
    {174,  "{player} requests alliance. Accept?"},
    {179,  "Yes"},
    {180,  "No"},
    {185,  "Game Info"},
    {186,  "Map: "},
    {187,  "Players: {number}"},
    {188,  "Game Type: "},
    {189,  "Hidden Mines: "},
    {191,  "Time Limit:"},
    {193,  "Cancel"},
    {194,  "Game Setup"},
    {195,  "Choose map"},
    {198,  "Open Game (pre-armed)"},
    {199,  "Tournament (free ammo early)"},
    {200,  "Strict Tournament (no free ammo)"},
    {201,  "Allow Hidden Mines"},
    {204,  "Game Password"},
    {205,  "minutes"},
    {206,  "seconds"},
    {207,  "Game start delay"},
    {208,  "Game time limit"},
    {210,  "About {number} minute(s)"},
    {211,  "Open"},
    {212,  "Tournament"},
    {213,  "Strict Tournament"},
    {214,  "Yes (Advantage)"},
    {215,  "Me"},
    {216,  "Key Setup"},
    {218,  "Drive Tank"},
    {220,  "Gun Range"},
    {221,  "Weapons"},
    {222,  "Views"},
    {223,  "Scroll"},
    {226,  "Auto Slowdown"},
    {227,  "Auto Hide Gunsight"},
    {228,  "Faster"},
    {229,  "Slower"},
    {230,  "Turn Left"},
    {231,  "Turn Right"},
    {232,  "Increase"},
    {233,  "Decrease"},
    {234,  "Shoot"},
    {235,  "Lay Mine"},
    {236,  "Tank View"},
    {237,  "Pill View"},
    {2003, "Base View"},
    {2004, "Allied Tank View"},
    {1993, "Map Zoom (hold)"},
    {2005, "Map Follow (toggle)"},
    {2006, "Map Zoom In"},
    {2007, "Map Zoom Out"},
    {238,  "Up"},
    {240,  "Down"},
    {241,  "Left"},
    {242,  "Right"},
    {258,  "Send"},
    {259,  "All Players"},
    {260,  "All Allies"},
    {261,  "All Nearby"},
    {262,  "Selected Players"},
    {263,  "Sending message to {number} player"},
    {264,  "Sending message to {number} players"},
    {265,  "Network Info"},
    {268,  "Server ping: {number} ms"},
    {270,  "Status:"},
    {271,  "Net errors: {number}  \xC2\xB7  {number2} resync"},
    {272,  "Password Required"},
    {273,  "This game requires a password:"},
    {275,  "Enter the new player name for your tank:"},
    {276,  "Tracker Config"},
    {277,  "Use Tracker"},
    {278,  "Tracker Address:"},
    {279,  "Tracker Port:"},
    {280,  "System Info"},
    {281,  "CPU Usage:"},
    {282,  "Sim Modeling:"},
    {283,  "Network:"},
    {286,  "Total:"},
    {289,  "To join a game over the internet, enter the name or IP address of the computer running the game and its UDP port."},
    {290,  "Join"},
    {291,  "Rejoin"},
    {292,  "New"},
    {293,  "Tracker Setup"},
    {294,  "Remember player name"},
    {295,  "Machine Name (or IP address):"},
    {296,  "UDP port of Bolo on that machine:"},
    {297,  "UDP port for Bolo on this machine:"},
    {298,  "Your player name for the game:"},
    {299,  "Click \"New\" to begin a game"},
    {300,  "Click \"Join\" to join an existing game"},
    {301,  "Click \"Rejoin\" to rejoin a game and get back what you owned"},
    {302,  "The server port and your port are the same"},
    {303,  "Something isn't correct here..."},
    {348,  "LAN Game Finder"},
    {349,  "Tracker Game Finder"},
    {350,  "Could not join the game"},
    {383,  "The time limit has run out. The game has ended."},
    {384,  "Could not save the map. The disk may be full."},
    {414,  "You cannot build until your new man parachutes in"},
    {415,  "You cannot build that there"},
    {416,  "You don't have the trees you require to build that"},
    {417,  "You have no pillbox to place"},
    {418,  "You have no mines to place"},
    {419,  "The man cannot build on a tank"},
    {420,  "There is no tree to farm there"},
    {430,  "That pillbox does not need repairing"},
    {431,  "The man cannot build on a mine. It would kill him."},
    {432,  "Online Assistant"},
    {433,  "Newswire"},
    {434,  "Brain"},
    {435,  "\"{other}\" has handed control over to \"{player}\""},
    {436,  "Network Server"},
    {437,  "This Computer"},
    {438,  "{player} captured a Neutral Base"},
    {439,  "{player} captured a Neutral Pillbox"},
    {440,  "{player} just stole pillbox from {other}"},
    {441,  "{player} just stole base from {other}"},
    {442,  "{player} just lost their builder"},
    {443,  "{player} just saved map file"},
    {444,  "{player} has quit game"},
    {445,  "The time limit has run out. The game is over."},
    {446,  "Tank Sunk in Deep Sea"},
    {447,  "Could not look up the tracker's hostname. The game will not be sent to the tracker."},
    {448,  "No response from the game.\nCheck that:\n1. The address and port are correct.\n2. No firewall is blocking UDP.\n3. Your WinBolo version is the same as the game's."},
    {449,  "This game is full"},
    {450,  "Could not connect to the server. Wait a few seconds and try again, or try a different server."},
    {451,  "The password is incorrect"},
    {452,  "Your player name is in use. Choose another and try again"},
    {453,  "This game is not accepting new players"},
    {454,  "Connected to the game but could not join. Your player name may be taken. Try again with a different name"},
    {455,  "Joining"},
    {456,  "OK"},
    {457,  "Failed"},
    {458,  "You have lost your connection to the server.\nSwitching to single player mode"},
    {459,  "Send Message"},
    {462,  "Could not open the help file."},
    {464,  "Missing skin images and sounds are replaced with the built-in ones."},
    {465,  "The man cannot build under your boat"},
    {467,  "The server could not prepare the map data. Try again"},

    /* System Info panel additions */
    {482,  "Frame Rate:"},
    {483,  "Graphics:"},
    {484,  "AI Tanks:"},
    {4045, "Hosted Server:"},
    {4046, "CPU used by the server this game hosts: network, simulation and computer players' brains. Not included in Total."},

    /* Network Info panel additions */
    {485,  "Server:"},
    {486,  "This game:"},
    {487,  "Ping: min {number} / avg {number2} / max {number3} ms"},
    {488,  "KB/s In:"},
    {489,  "KB/s Out:"},
    {490,  "Packets/sec: {number} in / {number2} out"},
    {491,  "KB/sec: {string1} in / {string2} out"},

    /* Game Info panel additions */
    {492,  "Copy Seed"},
    {493,  "AI Tanks:"},
    {494,  "Full Advantage"},
    {495,  "Unlimited"},

    /* Players panel */
    {496,  "Players"},
    {497,  "All"},
    {498,  "None"},
    {499,  "Allies"},
    {500,  "Nearby"},
    {501,  "Leave Alliance"},
    {502,  "Request Alliance"},
    {503,  "Allow New Players"},

    /* About modal */
    {504,  "WinBolo v1.0.1.7"},
    {505,  "Copyright 1998-2008 John Morrison"},
    {506,  "Bolo Copyright 1987-1995 Stuart Cheshire"},

    /* Join Game confirmation modal */
    {507,  "Join Game?"},
    {508,  "Leave current game and join server?"},
    {509,  "Join"},

    /* Change Player Name modal */
    {510,  "Change Player Name"},

    /* Key Setup modal additions */
    {511,  "(none)"},
    {512,  "Press a key..."},
    {513,  "Press a key to assign, or click Cancel."},
    {514,  "Change"},
    {515,  "Action"},
    {516,  "Key"},
    {517,  "Quick Keys"},
    {518,  "Tree"},
    {519,  "Road"},
    {520,  "Wall"},
    {521,  "Pillbox"},
    {522,  "Mine"},

    /* Settings panel */
    {523,  "Settings"},
    {524,  "Player"},
    {525,  "Player Name:"},
    {526,  "Apply"},
    {527,  "Set Keys..."},
    {528,  "Display"},
    {529,  "Window Size:"},
    {530,  "Relative Steering"},
    {531,  "When off, joystick points the tank directly.\nWhen on, joystick turns left/right relative to tank."},
    {532,  "Tablet UI Mode"},
    {533,  "Labels"},
    {534,  "Message Names:"},
    {535,  "Tank Labels:"},
    {536,  "Sound"},
    {537,  "Messages"},
    {538,  "Game"},

    /* Menu bar */
    {539,  "File"},
    {540,  "New"},
    {541,  "Save Map"},
    {1987, "Map Overview"},
    {1990, "Full Screen"},
    {542,  "Exit"},
    {543,  "Edit"},
    {545,  "Window Size"},
    {546,  "Normal"},
    {547,  "Double"},
    {548,  "Triple"},
    {549,  "Quad"},
    {550,  "Custom (Resizable)"},
    {551,  "Requires {number}x{number2} - exceeds display"},
    {552,  "Smooth Scrolling"},
    {553,  "Automatic Scrolling"},
    {554,  "Show Gunsight"},
    {555,  "Message Sender Names"},
    {556,  "Tank Labels"},
    {557,  "None"},
    {558,  "Short"},
    {559,  "Long"},
    {560,  "Don't label own tank"},
    {561,  "Pillbox Labels"},
    {562,  "Refuelling Base Labels"},
    {564,  "Device:"},
    {565,  "Desktop"},
    {566,  "WinBolo"},
    {567,  "Set Keys"},
    {568,  "Sound Effects"},
    {569,  "Background Sound"},
    {570,  "Sound Keepalive"},
    {571,  "Newswire Messages"},
    {572,  "Assistant Messages"},
    {573,  "AI Brain Messages"},
    {574,  "Network Status Messages"},
    {575,  "Network Debug Messages"},
    {4060, "Hide Offensive Words"},
    {576,  "Settings..."},
    {577,  "Players"},
    {578,  "Send Message"},
    {579,  "Select All"},
    {580,  "Select None"},
    {581,  "Select Allies"},
    {582,  "Select Nearby Tanks"},
    {583,  "Brains"},
    {584,  "Manual"},
    {585,  "Help"},
    {586,  "About"},
    {587,  "Leave Game"},
    {588,  "(no settings)"},
    {589,  "Brain Settings"},

    /* Map overview pop-out */
    {1988, "following"},
    {1989, "free"},
    {2756, "free ({string1} to follow)"},

    {590,  "Tutorial"},
    {591,  "Play Tutorial"},
    {592,  "Show on main menu"},
    {593,  "Crash Reporting"},
    {594,  "Enable Crash Reporting"},
    {595,  "Send crash reports to the WinBolo developers"},
    {596,  "Changes take effect on next launch."},
    {597,  "Close"},
    {598,  "WinBolo - Settings"},
    {599,  "WinBolo - Key Setup"},
    {600,  "WinBolo - Game Lobby"},
    {601,  "Unknown"},
    {602,  "Yes (Full)"},
    {603,  "Hidden"},
    {604,  "Visible"},
    {605,  "Downloading map..."},
    {1946, "Waiting for server..."},
    {606,  "Map preview unavailable"},
    {607,  "Pillboxes:"},
    {608,  "Bases:"},
    {609,  "Starts:"},
    {610,  "Skip Map"},
    {611,  "Cancel Skip"},
    {612,  "{number}/{number2} votes to skip"},
    {613,  "Chat"},
    {1497, "General"},
    {1498, "Team"},
    {1499, "N"},
    {1500, "NE"},
    {1501, "E"},
    {1502, "SE"},
    {1503, "S"},
    {1504, "SW"},
    {1505, "W"},
    {1506, "NW"},
    {1507, "C"},
    {1508, "Unassigned"},
    {1509, "(open)"},
    {1510, "{player} joined {string1}."},
    {1511, "{player} left {string1}."},
    {1512, "Start #{number}\nClick to choose; right-click to assign to someone else"},
    {1513, "Start #{number}\nClick to choose this start"},
    {1514, "Start #{number} - {player}\nDrag to move; right-click to assign to someone else"},
    {1515, "Start #{number} - {player}"},
    {1516, "you"},
    {1517, "Swap this start with:"},
    {1518, "Assign start to:"},
    {1519, "(slot)"},
    {1520, "AI player"},
    {1521, "Windows"},
    {1522, "Linux"},
    {1523, "macOS"},
    {1524, "iOS"},
    {1525, "Android"},
    {1526, "Steam Deck"},
    {1527, "Web"},
    {1528, "{string1} — Supporter"},
    {1529, "Verified WinBolo.net account"},
    {1530, "Steam account linked"},
    {1531, "Playing via Steam"},
    {614,  "Ready"},
    {615,  "Unready"},
    {616,  "Balance Teams"},
    {617,  "Apply Balance"},
    {618,  "Dismiss"},
    {619,  "Leave"},
    {620,  "Leave Game?"},
    {621,  "Are you sure you want to leave this game?"},
    {622,  "{player} [Bot]"},
    {623,  "{player} (You)"},
    {624,  "Starting in {number}..."},
    {625,  "You have lost your connection to the server."},
    {626,  "Me"},
    {627,  "Player"},
    {628,  "Ping"},
    {629,  "Team"},
    {630,  "Ready"},
    {631,  "Slot"},
    {632,  "Player Name"},
    {633,  "Action"},
    {634,  "Add Bot"},
    {635,  "Remove"},
    {636,  "Map"},
    {637,  "Game:"},
    {638,  "Mines:"},
    {639,  "AI:"},
    {640,  "Time:"},
    {642,  "{number}h {string1}m {string2}s"},
    {643,  "{number}m {string1}s"},
    {644,  "{number}s"},
    {645,  "Map:"},
    {646,  "WinBolo - Game Setup"},
    {647,  "Select a map:"},
    {648,  "Back"},
    {649,  "Bases: {number}  Starts: {number2}"},
    {650,  "Pillboxes: {number}"},
    {651,  "Change Map"},
    {652,  "Game Type"},
    {653,  "Open Game"},
    {654,  "Hidden Mines"},
    {655,  "AI Computer Players"},
    {656,  "Allow"},
    {657,  "Advantage"},
    {658,  "Full Map"},
    {659,  "Time Limit"},
    {660,  "Team Setup"},
    {661,  "Number of AI players:"},
    {662,  "No brains found"},
    {663,  "Brain"},
    {664,  "You"},
    {665,  "Bot {number}"},
    {666,  "No computer tanks"},
    {667,  "Allow computer tanks"},
    {668,  "Allow with advantage"},
    {669,  "Allow with full map"},
    {670,  "No preview"},
    {671,  "Start Game"},
    {672,  "Strict"},
    {673,  "WinBolo - UDP (Internet) Setup"},
    {674,  "Error"},
    {675,  "WinBolo - {string1}"},
    {676,  "Refresh"},
    {677,  "Loading games list{string1}"},
    {678,  "Click Refresh to load games..."},
    {679,  "Click Refresh to scan..."},
    {680,  "Games loaded."},
    {681,  "No games found."},
    {682,  "Search failed."},
    {683,  "Searching..."},
    {684,  "Server"},
    {685,  "Map"},
    {686,  "Players"},
    {687,  "Type"},
    {688,  "AI"},
    {689,  "Bases"},
    {690,  "Pills"},
    {691,  "Ping"},
    {692,  "Filter:"},
    {693,  "All Types"},
    {694,  "Unlocked Only"},
    {695,  "All Lobby"},
    {696,  "In Lobby"},
    {697,  "Starting"},
    {698,  "Status: {string1}  |  {number} servers  |  Pinging {number2}..."},
    {699,  "Status: {string1}  |  {number} servers"},
    {700,  "New Game"},
    {701,  "Player Name"},
    {702,  "Manual"},
    {703,  "Server is running a different version of WinBolo."},
    {704,  "You must set a player name first."},
    {706,  "Adv"},
    {707,  "Full"},
    {708,  "WinBolo - Log Browser"},
    {725,  "Rating"},
    {731,  "Rating: {string1}/10 ({number})"},
    {734,  "Comments ({number}):"},
    {735,  "No comments yet."},
    {736,  "Add Comment:"},
    {737,  "Write a comment..."},
    {738,  "Post"},
    {739,  "Comment posted!"},
    {740,  "Loading details..."},
    {741,  "Downloading..."},
    {743,  "Log file is not available for this game."},
    {747,  "Open File..."},
    {749,  "Network error"},
    {753,  "Select a game to view its details"},
    {756,  "WinBolo Log Files"},
    {1863, "My Games"},
    {1865, "You don't have any recorded games yet."},
    /* Game Logs (imgui_wbn_browser.cpp). */
    {4120, "Game Logs"},
    {4121, "Find a game"},
    {4122, "My games"},
    {4123, "On this device"},
    {4124, "Games where"},
    {4125, "Add condition"},
    {4126, "Add"},
    {4127, "Clear all"},
    {4128, "A search can have at most 8 conditions."},
    {4129, "Remove this condition"},
    {4130, "Sort"},
    {4131, "Sort: {string1}"},
    {4132, "Newest first"},
    {4133, "Oldest first"},
    {4134, "Longest"},
    {4135, "Top rated"},
    {4136, "{number} games"},
    {4137, "1 game"},
    {4138, "{number}–{number2} shown"},
    {4139, "Times are UTC"},
    {4140, "First"},
    {4141, "Previous"},
    {4142, "Next"},
    {4143, "Last"},
    {4144, "Page {number} of {number2}"},
    {4145, "Only the first {number} games can be shown. To see the others, add a condition such as a date range."},
    {4146, "There are no games on this page."},
    {4147, "Searching WinBolo.net..."},
    {4148, "No games match these conditions."},
    {4149, "No games were found."},
    {4150, "Only rated games can match a rating condition."},
    {4151, "Remove “{string1}”"},
    {4152, "Could not connect to WinBolo.net."},
    {4153, "The search did not run. Your conditions have not changed."},
    {4154, "(HTTP {number})"},
    {4155, "WinBolo.net could not run this search:"},
    {4156, "Too many searches in a short time."},
    {4157, "Searching again in {number} seconds."},
    {4158, "Search is not available. Try again in a minute."},
    {4159, "Try again"},
    {4160, "Games on this device"},
    {4161, "Sign in to WinBolo.net to list the games you played."},
    {4162, "Games you played, newest first. To add conditions, use Find a game."},
    {4163, "+{number} without an account"},
    {4164, "and {number} without an account"},
    {4165, "not rated"},
    {4166, "{number} players"},
    {4167, "1 player"},
    {4168, "{number} min"},
    {4169, "{number} h {number2} min"},
    {4170, "How long the server was running. The playing time of this game is not known."},
    {4171, "This game"},
    {4172, "Who else played"},
    {4173, "Players in the games on this page"},
    {4174, "No players on this page have a WinBolo.net account."},
    {4175, "Find games this player played in"},
    {4176, "{string1} game"},
    {4177, "{string1} out of 10"},
    {4178, "({number} ratings)"},
    {4179, "(1 rating)"},
    {4180, "{number} downloads"},
    {4181, "1 download"},
    {4182, "Players"},
    {4183, "Comments ({number})"},
    {4184, "The comment could not be posted."},
    {4185, "Watch"},
    {4186, "Save a copy"},
    {4187, "Website"},
    {4188, "Copy link"},
    {4189, "Add a comment"},
    {4190, "Link copied."},
    {4191, "Saved a copy."},
    {4192, "The copy could not be saved."},
    {4193, "The replay could not be downloaded."},
    {4194, "Game {number} of {number2}"},
    {4195, "Copy search link"},
    {4196, "Open search on website"},
    {4197, "Paste search link"},
    {4198, "The clipboard does not contain a WinBolo.net search link."},
    {4199, "Search link loaded."},
    {4200, "Search link loaded. {number} of its conditions could not be used."},
    {4201, "Add a condition"},
    {4202, "Change a condition"},
    {4203, "A tick marks a field already in the search."},
    {4204, "Remove condition"},
    {4205, "Apply"},
    {4206, "Map"},
    {4207, "Players"},
    {4208, "Total players"},
    {4209, "Date played"},
    {4210, "Game type"},
    {4211, "Has a replay"},
    {4212, "Length"},
    {4213, "Rating"},
    {4214, "Is exactly"},
    {4215, "Name contains"},
    {4216, "Include all of"},
    {4217, "Include any of"},
    {4218, "Do not include"},
    {4219, "Exactly"},
    {4220, "At least"},
    {4221, "At most"},
    {4222, "On"},
    {4223, "On or after"},
    {4224, "On or before"},
    {4225, "Is"},
    {4226, "Is not"},
    {4227, "Map is"},
    {4228, "Map name contains"},
    {4229, "Players include all of"},
    {4230, "Players include any of"},
    {4231, "Players do not include"},
    {4232, "Total players is"},
    {4233, "Total players is at least"},
    {4234, "Total players is at most"},
    {4235, "Played on"},
    {4236, "Played on or after"},
    {4237, "Played on or before"},
    {4238, "Game type is"},
    {4239, "Game type is not"},
    {4240, "Has a replay"},
    {4241, "Lasted at least"},
    {4242, "Lasted at most"},
    {4243, "Rating at least"},
    {4244, "yes"},
    {4245, "no"},
    {4246, "Open"},
    {4247, "Tournament"},
    {4248, "Strict tournament"},
    {4249, "Scripted"},
    {4250, "Map name"},
    {4251, "Player name"},
    {4252, "Add"},
    {4253, "Players"},
    {4254, "Minutes"},
    {4255, "Rating out of 10"},
    {4256, "Year"},
    {4257, "Month"},
    {4258, "Day"},
    {4259, "Today"},
    {4260, "7 days ago"},
    {4261, "30 days ago"},
    {4262, "Games played on a map with exactly this name."},
    {4263, "Games on every map whose name contains this text. Type at least two letters."},
    {4264, "Only players with a WinBolo.net account are recorded. You can't search for guests or computer tanks."},
    {4265, "Counts everyone who played, with or without an account. Computer tanks are not counted."},
    {4266, "Days are in UTC, and a game counts on the day it ended."},
    {4267, "How long the server was running. This can be longer than the playing time."},
    {4268, "Only games somebody has rated."},
    {4269, "Choose up to three types."},
    {4270, "Open game"},
    {4271, "Add condition"},
    {4272, "Sort"},
    {4273, "Page"},
    {4274, "Close"},
    {4275, "Press"},
    {4276, "Previous / next game"},
    {4277, "Back to list"},
    {4278, "Name contains"},
    {4279, "Refresh"},
    {4280, "Delete"},
    {4281, "Delete this recording?"},
    {4282, "{string1} will be deleted from this device."},
    {4283, "WinBolo.net game {string1}"},
    {4284, "Downloaded from WinBolo.net"},
    {4285, "Recorded on this device"},
    {4286, "No recordings on this device yet."},
    {4287, "No recordings have that in their name."},
    {4288, "Jan"},
    {4289, "Feb"},
    {4290, "Mar"},
    {4291, "Apr"},
    {4292, "May"},
    {4293, "Jun"},
    {4294, "Jul"},
    {4295, "Aug"},
    {4296, "Sep"},
    {4297, "Oct"},
    {4298, "Nov"},
    {4299, "Dec"},
    {4300, "Players with an account"},
    {4301, "Players with an account is"},
    {4302, "Players with an account is at least"},
    {4303, "Players with an account is at most"},
    {4304, "Counts only players with a WinBolo.net account. Use it with Total players to find games where some players had no account."},
    {4305, "Delete all {number}"},
    {4306, "Delete all {number} shown"},
    {4307, "Delete these recordings?"},
    {4308, "All {number} recordings will be deleted from this device."},
    {4309, "The {number} recordings with \"{string1}\" in their name will be deleted from this device. Other recordings are not deleted."},
    {4310, "Delete all"},
    /* Lobby "Last round" panel — between-rounds scoreboard + awards. */
    {1899, "Last round"},
    {1900, "Name"},
    {1901, "Kills"},
    {1902, "Deaths"},
    {1903, "Base"},
    {1904, "Pill"},
    {1905, "Damage"},
    {1874, "Builds"},
    {1947, "Awards"},
    {1876, "(empty)"},
    {1877, "{string1} killed {string2} the most times"},
    {1878, "Most Kills"},
    {1879, "Most Deaths"},
    {1880, "Best K/D"},
    {1881, "Most Base Captures"},
    {1882, "Most Pillbox Captures"},
    {1883, "Nemesis"},
    {1884, "Demolition"},
    {1885, "Sharpshooter"},
    {1886, "Warmonger"},
    {1887, "Survivor"},
    {1888, "Engineer"},
    {1889, "Sapper"},
    {1890, "Fish Food"},
    {1891, "LGM Hunter"},
    {1892, "Cannon Fodder"},
    {1893, "Lumberjack"},
    {1894, "Wasteful"},
    {1895, "Biggest Fumble"},
    {1896, "Last round"},
    {1897, "Builder Kills"},
    {1898, "Builder Deaths"},
    /* Lobby "Last round" panel — the round's highlight clips. */
    {1922, "Highlights"},
    {1923, "No highlights this round"},
    {1924, "{string1} ({player})"},
    {1925, "{string1} ({player} vs {other})"},
    {1926, "Team wipe: {number} down ({player})"},
    {1927, "Steal ({player} from {other})"},
    {1928, "LGM sweep: {number} down ({player})"},
    {1929, "Fumble: {number} pills dropped ({player})"},
    {1930, "Drowned with {number} pills ({player})"},
    {1931, "Drowned ({player})"},
    {1932, "Front collapse: {number} tiles taken ({player})"},
    {1933, "Front collapse: {number} tiles taken"},
    {1934, "Turning point: {number} tiles swung ({player})"},
    {1935, "Turning point: {number} tiles swung"},
    {1936, "Highlight"},
    {1944, "Pill sweep: {number} grabbed ({player})"},
    {1945, "All-out action: {number} events"},
    /* Lobby "Last round" panel — the reel's delivery state. */
    {1938, "Requesting the replay from the server..."},
    {1939, "Downloading replay... {number}%"},
    {1940, "This server does not send replays"},
    {1941, "No replay available for this round"},
    {1942, "The round was too long to send"},
    /* Lobby "Last round" panel — the reel's button that opens the Log Viewer. */
    {2910, "Open this round in the Log Viewer in a new window"},
    {2911, "There is no log of this round to open"},
    {2912, "Could not find the Log Viewer in the WinBolo folder"},
    {2913, "Could not save a copy of the round's log for the Log Viewer"},
    {2914, "Could not start the Log Viewer"},
    {2916, "Log Viewer started"},
    /* Lobby "Last round" panel — the reel's view switch and automatic camera button. */
    {4800, "3D"},
    {4801, "2D"},
    {4802, "Show the replay in 3D. Drag to move, right-drag to turn, and use the wheel to zoom. Zooming out past the furthest point looks straight down, and one more step shows the 2D map. After clicking the picture, the arrow keys move, + and - zoom, and Page Up and Page Down tilt."},
    {4803, "Show the replay as the 2D map. Drag to move and use the wheel to zoom. After clicking the picture, the arrow keys move."},
    {4804, "Automatic camera"},
    {3952, "Move the camera automatically"},
    {3953, "The camera is moving automatically. To move it yourself, click this button, or drag or turn the wheel over the picture."},
    {757,  "WinBolo - Set Player Name"},
    {758,  "Your player name is set by WinBolo.net."},
    {759,  "Enter your player name."},
    {760,  "The player name can't be blank"},
    {761,  "Names can't begin with '*'"},
    {762,  "That name is already in use by another player."},
    {763,  "WinBolo - Skin Selection"},
    {764,  "No Skin (Default)"},
    {765,  "N/A"},
    {766,  "Select a skin:"},
    {767,  "Name:"},
    {768,  "Author:"},
    {769,  "Notes:"},
    {770,  "Could not load the skin file"},
    {771,  "WinBolo - Tracker Config"},
    {772,  "Invalid port number."},
    {773,  "Checking WinBolo.net..."},
    {774,  "WinBolo.net:"},
    {775,  "Signed in"},
    {776,  "(expires {string1})"},
    {777,  "Sign out of WinBolo.net"},
    {778,  "Not signed in"},
    {779,  "Sign in to WinBolo.net"},
    {780,  "Sign in to WinBolo.net"},
    {781,  "Sign in to WinBolo.net to track your rank and stats, and take part in the community forums."},
    {782,  "Username:"},
    {783,  "Password:"},
    {784,  "Signing in..."},
    {785,  "Sign in"},
    {786,  "Enter your username and password."},
    {1943, "WinBolo.net accounts can only be changed from the main menu, not during a game."},
    {787,  "WinBolo - Game Selection"},
    {788,  "Single Player"},
    {789,  "Local"},
    {790,  "Map Editor"},
    {791,  "Log Viewer"},
    {792,  "Internet"},
    {2735, "Practice"},
    {793,  "Everard Island (Built-in)"},
    {794,  "Load a Map"},
    {795,  "Load from Device..."},
    {796,  "Generate Random Map"},
    {797,  "Random Map"},
    {798,  "Click Generate to preview"},
    {799,  "No preview available"},
    {800,  "Pillboxes: {number}  Bases: {number2}  Starts: {number3}"},
    {801,  "Map Files"},
    {802,  "All Files"},
    {803,  "Status"},
    {804,  "Kills: {number}  Deaths: {number2}"},
    {805,  "Tank Resources"},
    {806,  "Shells"},
    {807,  "Mines"},
    {808,  "Armour"},
    {809,  "Trees"},
    {810,  "Pillboxes"},
    {811,  "Bases"},
    {812,  "Tanks"},
    {813,  "Pill {number}"},
    {814,  "Base {number}"},
    {815,  "Tank {number}"},
    {816,  "Msg"},
    {817,  "Ply"},
    {818,  "Set"},
    {819,  "Set Player Name"},

    /* Map editor validation */
    {820,  "Too many bases: {number} (max {number2})"},
    {821,  "Too many pillboxes: {number} (max {number2})"},
    {822,  "Too many starts: {number} (max {number2})"},
    {823,  "Base #{number} at ({number2},{number3}): on non-traversable terrain"},
    {824,  "Base #{number} at ({number2},{number3}): in mine border zone"},
    {825,  "Pillbox #{number} at ({number2},{number3}): on non-traversable terrain"},
    {826,  "Pillbox #{number} at ({number2},{number3}): in mine border zone"},
    {827,  "Start #{number} at ({number2},{number3}): must be on deep sea"},
    {828,  "Start #{number} at ({number2},{number3}): in mine border zone"},
    {829,  "No start positions placed. The map can't be played."},
    {830,  "Only 1 start position. The map is single player only."},
    {831,  "Base #{number} and Base #{number2} overlap at ({number3},{number4})"},
    {832,  "Pillbox #{number} and Pillbox #{number2} overlap at ({number3},{number4})"},
    {833,  "Base #{number} and Pillbox #{number2} overlap at ({number3},{number4})"},
    {834,  "Start #{number} and Start #{number2} overlap at ({number3},{number4})"},
    {835,  "Start #{number} and Base #{number2} overlap at ({number3},{number4})"},
    {836,  "Start #{number} and Pillbox #{number2} overlap at ({number3},{number4})"},

    /* Map editor menu bar */
    {837,  "Open..."},
    {838,  "Recent Files"},
    {839,  "Save"},
    {840,  "Save As..."},
    {841,  "Export as PNG..."},
    {842,  "Return to Menu"},
    {843,  "Undo"},
    {844,  "Redo"},
    {845,  "Cut"},
    {846,  "Copy"},
    {847,  "Paste"},
    {848,  "Map"},
    {849,  "Random Map..."},
    {850,  "Text..."},
    {851,  "Import Image..."},
    {852,  "Validate"},
    {853,  "Mirror Horizontal {string1}"},
    {854,  "Mirror Vertical {string1}"},
    {855,  "Rotate 90\xC2\xB0 CW {string1}"},
    {856,  "Rotate 180\xC2\xB0 {string1}"},
    {857,  "(selection)"},
    {858,  "(full map)"},
    {859,  "Options"},
    {860,  "Center Map"},
    {861,  "Point Start Points"},
    {862,  "Show Grid"},
    {863,  "Show Mines"},
    {864,  "Show Pillbox Ranges"},
    {865,  "Window"},

    /* Map editor windows */
    {866,  "Terrain"},
    {867,  "Tools"},
    {868,  "Inspector"},
    {869,  "Objects"},
    {870,  "Overview"},
    {871,  "Statistics"},
    {872,  "Stamp Library"},

    /* Map editor terrain palette */
    {873,  "Deep Sea"},
    {874,  "Grass"},
    {875,  "Forest"},
    {876,  "Road"},
    {877,  "Building"},
    {878,  "Half Building"},
    {879,  "River"},
    {880,  "Swamp"},
    {881,  "Crater"},
    {882,  "Rubble"},
    {883,  "Boat"},
    {884,  "Mine Tool"},
    {885,  "Checkered"},
    {886,  "Full"},
    {887,  "Random"},
    {888,  "Clear Mines"},

    /* Map editor drawing tools */
    {889,  "Pencil"},
    {890,  "Line"},
    {891,  "Rectangle"},
    {892,  "Filled Rectangle"},
    {893,  "Oval"},
    {894,  "Filled Oval"},
    {895,  "Selection"},
    {896,  "Fill"},
    {897,  "Maze"},
    {898,  "Generate"},
    {899,  "Wand"},
    {900,  "Text"},
    {901,  "Stamp text onto the map"},
    {902,  "Brush"},
    {903,  "Square"},
    {904,  "Circle"},
    {905,  "Base"},
    {906,  "Pillbox"},
    {907,  "Start"},

    /* Map editor status bar */
    {908,  "Tile: {number}, {number2}"},
    {909,  "Tile: --"},
    {910,  "Zoom: {string1}"},
    {911,  "Modified"},

    /* Map editor modals */
    {912,  "Unsaved Changes"},
    {913,  "The map has unsaved changes.\nDo you want to save before continuing?"},
    {914,  "Go To Coordinates"},
    {915,  "X"},
    {916,  "Y"},

    /* Map editor inspector */
    {917,  "No object selected"},
    {918,  "Base #{number}"},
    {919,  "Pillbox #{number}"},
    {920,  "Start #{number}"},
    {921,  "Position: ({number}, {number2})"},
    {922,  "Owner"},
    {923,  "Armour"},
    {924,  "Speed"},
    {925,  "Direction"},
    {926,  "Neutral"},
    {927,  "Player {number}"},

    /* Map editor object list */
    {928,  "Bases ({number}/{number2})"},
    {929,  "Pillboxes ({number}/{number2})"},
    {930,  "Starts ({number}/{number2})"},
    {931,  "#{number}  ({number2}, {number3})  {string1}"},
    {932,  "#{number}  ({number2}, {number3})  {string1}  Armour: {number4}"},
    {933,  "#{number}  ({number2}, {number3})  Dir: {string1}"},

    /* Map editor validation panel */
    {934,  "Validation"},
    {935,  "No issues"},
    {936,  "{number} error(s)"},
    {937,  "0 errors"},
    {938,  "{number} warning(s)"},
    {939,  "0 warnings"},
    {940,  "Validation Errors"},
    {941,  "Map has {number} error(s). Fix them before saving."},

    /* Map editor generate dialog */
    {942,  "Generate Random Map"},
    {943,  "Generate Random Area"},
    {944,  "Scope: Selection ({number},{number2})-({number3},{number4})"},
    {945,  "Scope: Full map ({number},{number2})-({number3},{number4})"},

    /* Map editor text tool dialog */
    {946,  "Text Tool"},
    {947,  "Text:"},
    {948,  "Built-in"},
    {949,  "System Font"},
    {950,  "Font Size"},
    {951,  "Style"},
    {952,  "Small (5x7)"},
    {953,  "Medium (10x14)"},
    {954,  "Large (15x21)"},
    {955,  "XL (20x28)"},
    {956,  "Regular"},
    {957,  "Bold"},
    {958,  "Italic"},
    {959,  "Bold Italic"},
    {960,  "Font Family"},
    {961,  "{string1} (bundled)"},
    {962,  "Size (px)"},
    {963,  "No fonts found. Add .ttf files to data/fonts/"},
    {964,  "Text Terrain"},
    {965,  "Edge Terrain"},
    {966,  "Background"},
    {967,  "Preview ({number}x{number2} tiles):"},
    {968,  "Text too large (max 256x256 tiles) or font error"},
    {969,  "Generate"},

    /* Map editor maze settings */
    {970,  "Maze Settings"},
    {971,  "Region: ({number},{number2})-({number3},{number4})  {string1}"},
    {972,  "Drag on map to generate"},
    {973,  "Algorithm"},
    {974,  "Labyrinth"},
    {975,  "Open"},
    {976,  "Wall"},
    {977,  "Corridor"},
    {978,  "Entries"},
    {979,  "Rooms"},
    {980,  "Wall Terrain"},
    {981,  "Corridor Terrain"},
    {982,  "Generate Settings"},

    /* Map editor statistics panel */
    {983,  "Terrain Distribution"},
    {984,  "{string1}: {number} / {number2}"},
    {985,  "Mines: {number} ({string1}% land)"},
    {986,  "Spatial Analysis"},
    {987,  "Land coverage: {string1}%"},
    {988,  "Largest landmass: {string1}%"},
    {989,  "Base spacing: {string1} tiles"},
    {990,  "Pill spacing: {string1} tiles"},
    {991,  "Symmetry: {string1} ({string2}%)"},
    {992,  "Mirror-H:   {string1}%"},
    {993,  "Mirror-V:   {string1}%"},
    {994,  "4-corner:   {string1}%"},
    {995,  "Rotate-180: {string1}%"},
    {996,  "(out of date: click Refresh Spatial)"},
    {997,  "Refresh Spatial"},
    {998,  "Starts"},
    {999,  "Half-Building"},

    /* Map editor image import */
    {1000, "Import Image"},
    {1001, "File:"},
    {1002, "(none)"},
    {1003, "Browse..."},
    {1004, "Source: {number}x{number2} pixels"},
    {1005, "Preview:"},
    {1006, "Scale Mode:"},
    {1007, "Fit selection"},
    {1008, "Fit playable"},
    {1009, "Output: {number} x {number2} tiles"},
    {1010, "Colors:"},
    {1011, "Re-detect"},
    {1012, "Color Mapping"},
    {1013, "Import"},

    /* Map editor stamp library */
    {1014, "Bundled Stamps"},
    {1015, "User Stamps"},
    {1016, "No user stamps yet."},
    {1017, "Use \"Save Clipboard...\" to create one."},
    {1018, "Delete"},
    {1019, "Save Clipboard..."},
    {1020, "Copy a selection first (Ctrl+C)"},
    {1021, "Import..."},
    {1022, "Untitled"},
    {1023, "Save Stamp"},
    {1024, "Enter a name for this stamp:"},
    {1025, "Name"},
    {1026, "Save"},

    /* Map editor export PNG */
    {1027, "Export as PNG"},
    {1028, "Preview"},
    {1029, "Mode:"},
    {1030, "Full resolution (4096x4096)"},
    {1031, "Preview size:"},
    {1032, "Options:"},
    {1033, "Show objects"},
    {1034, "Show mines"},
    {1035, "Show grid (full mode only)"},
    {1036, "Export..."},

    /* Map generator panel */
    {1037, "Locked: Randomize values does not change it"},
    {1038, "Unlocked: Randomize values changes it"},
    {1039, "Generator"},
    {1040, "Tournament"},
    {1041, "Natural"},
    {1042, "Maze"},
    {1043, "Fractal"},
    {1044, "Seed"},
    {1045, "Randomize values"},
    {1046, "Symmetry"},
    {1047, "4-Corner Mirror"},
    {1048, "Mirror Horizontal"},
    {1049, "Mirror Vertical"},
    {1050, "Rotate 180\xC2\xB0"},
    {1051, "Rotate 90\xC2\xB0"},
    {1052, "Land Mass %"},
    {1053, "Roughness"},
    {1054, "Low"},
    {1055, "Medium"},
    {1056, "High"},
    {1057, "Include Roads"},
    {1058, "Map Style"},
    {1059, "Ocean"},
    {1060, "Continent"},
    {1061, "Islands"},
    {1062, "Archipelago"},
    {1063, "Inland"},
    {1064, "Terrain Mix (% land share):"},
    {1065, "Grass %"},
    {1066, "Forest %"},
    {1067, "Building %"},
    {1068, "Swamp %"},
    {1069, "River %"},
    {1070, "Boat %"},
    {1071, "Remaining grass: {number}%"},
    {1072, "Mine Density %"},
    {1073, "River Count"},
    {1074, "City Count"},
    {1075, "Maze Count"},
    {1076, "Wall Thickness"},
    {1077, "Corridor Width"},
    {1078, "City Rooms"},
    {1079, "Land Coverage %"},
    {1080, "Detail Passes"},
    {1081, "Coast Jaggedness"},
    {1082, "Terrain Layers"},
    {1083, "Rivers"},
    {1084, "Lakes"},

    /* Log viewer sim-replay messages */
    {1085, "{player} joined the game."},
    {1086, "{string1} has joined game"},
    {1087, "{player} just requested alliance with {other}"},
    {1088, "{player} just accepted alliance with {other}"},
    {1089, "{player} just left alliance"},
    {1090, "Message to all from {player}: {string1}"},
    {1091, "Message from {player} to {other}: {string1}"},
    {1092, "Server Message: {string1}"},
    {1093, "{player} has died"},
    {1094, "{player} just killed player {other}"},
    {1095, "{player} just rejoined game."},
    {1096, "{player} is leaving game."},
    {1097, "Lobby opened."},
    {1098, "Game started."},
    {1099, "{player} is ready."},
    {1100, "{player} is no longer ready."},
    {1101, "{player} left their team."},
    {1102, "{player} joined team {number}."},
    {1103, "Countdown started."},
    {1104, "Countdown cancelled."},
    {1105, "{player} voted to skip map."},
    {1106, "Map skipped. New map: {string1}"},
    {1107, "Team balance applied."},

    /* Log viewer main menu */
    {1108, "Open"},
    {1109, "Action"},
    {1110, "Play"},
    {1111, "Pause"},
    {1112, "Stop"},
    {1113, "Fast Forward"},
    {1114, "Rewind"},
    {1115, "Mode"},
    {1116, "Information"},
    {1117, "Select Team"},
    {1118, "Use Team Colours"},
    {1119, "Tank Centred"},
    {1120, "DNS Lookups"},
    {1121, "Team Colours"},
    {1122, "Windows"},
    {1123, "Controls"},
    {1124, "Events"},
    {1125, "Game Information"},
    {1126, "Item Information"},
    {1127, "Reset Window Positions"},
    {2871, "Right sidebar"},
    {2872, "Reset Window Positions into Dock"},
    {2873, "All events"},
    {2874, "Pillbox captured"},
    {2875, "Pillbox stolen"},
    {2876, "Base captured"},
    {2877, "Base stolen"},
    {2878, "Builder lost"},
    {2879, "Tank killed"},
    {2880, "Players and teams"},
    {2881, "Chat and pings"},
    {2882, "Game and server"},
    {2883, "Highlights"},
    {2884, "Now"},
    {2885, "HUD"},
    {2886, "{string1} - owner: {string2}"},
    {2887, "{string1} - {string2}"},
    {2888, "{string1} ({string2})"},
    {2889, "Dead"},
    {2890, "View of {string1}"},
    {2891, "All teams"},
    {2892, "own"},
    {2917, "allied"},
    {2918, "hostile"},
    {2893, "vs"},
    {2894, "+ {number} more"},
    {2895, "{number} Bot"},
    {2896, "{number} Bots"},
    {2897, "log"},
    {2898, "Could not find the WinBolo game beside the Log Viewer"},
    {2899, "Error Saving Map File"},
    {2900, "Could not make the folder for the map file"},
    {2901, "Could not start the WinBolo game"},
    {2902, "Error Saving Log File"},
    {2903, "Save Log File..."},
    {2904, "Could not read the log file. It may have been moved or deleted since it was opened."},
    {2800, "{string1} [{string2}]"},
    {2801, "Open map at this time in single player"},
    {2802, "Start a single-player game on the map as it is at this time. You play the selected player's side: that player's and their allies' pillboxes and bases are yours, and your tank starts at that player's tank. With no player selected, nothing is yours."},
    {2803, "Save log file to disk..."},
    {2804, "Left sidebar"},
    {2805, "Top sidebar"},
    {2806, "Bottom sidebar"},
    {2807, "Drag a panel here"},
    {2820, "Overview"},
    {2821, "Total"},
    {2822, "{string1} +{number}"},
    {2823, "Tank"},
    {2824, "Click a tank on the map or in the HUD panel to select it. Double-click a tank on the map to see the game as its player sees it; double-click it again to go back to all teams"},
    {2825, "{string1}: {number} / {number2}"},
    {2826, "Builder: in tank"},
    {2827, "Builder: out"},
    {2828, "Builder: dead"},
    {2829, "Pillboxes carried: {number}"},
    {2830, "This recording does not hold tank resources"},
    {2831, "Tank Armour and Shells Bars"},
    {2832, "Show two bars over each tank: armour on top, shells below"},
    {3110, "Lag: {number} ms round trip, screen {number2} ms behind"},
    {3111, "Lag: none recorded for this player yet"},
    {3112, "Round-trip time in ms for 30 seconds each side of the playhead (the bold line in the middle). Top of the graph: {number} ms. Click to move the playhead to a time"},
    {3113, "See what this player saw"},
    {3114, "Draw other tanks, builders and shells where this player's screen showed them, as far back as the server's rewind for this player. Draw pillboxes and the map one round trip back. This player's own tank stays where it is now"},
    {3115, "{string1}'s screen, {number} ms behind"},
    {3116, "{string1}'s screen: no history for this time yet, the present is shown"},
    {3117, "Turn off"},
    {3118, "{string1}, {number} ms round trip"},
    {3119, "See What the Selected Player Saw"},
    {3120, "Draw the round as the selected tank's player saw it. Needs a recording with lag records"},
    /* Log viewer Tank panel: the line beside the empty base bars */
    {3480, "No base near"},
    {3121, "Lag: a bot, screen {number} ms behind"},
    /* The Tank panel's lag graph: the time and tick under the mouse
       (string1 the time, number the tick), a time with no record, and the
       value beside the playhead line (number the round trip, ms). */
    {3122, "{string1}, tick {number}"},
    {3123, "No lag record for this time"},
    {3124, "{number} ms"},
    /* The viewer's server timing (log_OverrunStats) in the Game Info panel. */
    {3130, "Server timing"},
    {3131, "Recorded at {string1} of the round"},
    {3132, "Recorded at the round end, {string1} of the round"},
    {3133, "Tick: last {string1} ms, EWMA {string2} ms, peak {string3} ms"},
    {3134, "Over budget: {number} ticks (budget {number2} ms)"},
    {3135, "Simulation: last {string1} ms, EWMA {string2} ms"},
    {3136, "Bot pool: {number} workers, {number2} active bots, target {string1} ms a bot"},
    {3137, "Bot pool: single thread, {number} active bots, target {string1} ms a bot"},
    {3138, "Brain: last {string1} ms, EWMA {string2} ms, peak {string3} ms"},
    {3139, "Bot prep: last {string1} ms, EWMA {string2} ms"},
    {3140, "Overruns: {number} of {number2} thinks ({string1}%)"},
    {3141, "Bot"},
    {3142, "Last ms"},
    {3143, "Peak ms"},
    {3144, "Overruns"},
    {3145, "No record yet. The server writes the first one at 0:30 of the round"},
    {3146, "Player {number}"},
    /* Log viewer Controls panel: what each button does, for its tooltip. {string1} of the two jumps is a number of seconds ("2.5", "12"); KEY_FMT puts a button's shortcut key after its name. */
    {2833, "Back {string1} seconds"},
    {2834, "Forward {string1} seconds"},
    {2835, "{string1} ({string2})"},
    {2836, "Jump to live"},
    /* Log viewer: the X at the end of a panel's name line */
    {2837, "Deselect tank"},
    {2838, "Back to all teams"},
    /* Log viewer: the option of a sidebar (2839 is not used) */
    {2840, "Make empty sidebar space transparent"},
    /* Log viewer: the event markers over the seek bar of the Controls panel */
    {2841, "Overlay events"},
    {2842, "Show a marker over the seek bar for each event of the ticked kinds"},
    {2843, "{string1} events"},
    {2844, "+{string1} more"},
    /* Log viewer: the builder marker over each tank (Options), and the time left on the Tank panel's builder line */
    {2845, "Tank Builder Status"},
    {2846, "Show over each tank an arrow toward its builder when he is out of the tank, and a parachute with the time until a new builder reaches the tank when he is dead"},
    {2847, "Builder: dead, back in {string1}"},
    /* Log viewer: the filter of the Events panel, a list of ticked kinds */
    {2848, "{string1} of {string2} events"},
    {2849, "No events of the selected kinds"},
    {2850, "Show only the events of the ticked kinds"},
    {2851, "Map zoom. 100% is the game's own size. Change it with + and -, the mouse wheel, or Options > Zoom"},
    {2852, "Animate Rewind and Fast Forward"},
    {2853, "Animate Seek"},
    {3481, "Tank: Base Resources"},
    {3482, "Tank: Lag Indicators"},
    /* Log viewer: the number of each pillbox on the map (Options), the list of pillbox numbers in a tooltip, and the Events panel's lines for a pillbox taken */
    {2866, "Pillbox Numbers"},
    {2867, "Show each pillbox's number beside it on the map, as numbered in the game's pillbox list"},
    {2868, "Numbers: {string1}"},
    {3483, "Base Numbers"},
    {3484, "Show each base's number beside it on the map, as numbered in the game's base list"},
    {2869, "{player} captured Neutral Pillbox {number}"},
    {2870, "{player} just stole pillbox {number} from {other}"},
    {3470, "Hit Boxes"},
    {3471, "Show over each tank the circle a shell must reach to hit it, and over each builder out of his tank the area an explosion must be in to kill him: a mine, a tank's explosion, or a shell that bursts on open ground. A shell that bursts on forest, a boat, the shore or a bridge kills only a builder on that square. A dot that pulses from blue to purple marks the exact centre of each explosion on the tick it explodes, and the exact place of each builder out of his tank. When a shell explodes near a builder who is out, the Server Check shows for about a second what the server tested: the kill area of the rule, the place it tested him at (an orange dot), his place now (an orange ring), a line from the explosion to the tested place, and the result, for example \"LIVES 147 > 144 (rewind 2)\". For a recording made before the server wrote these checks, the viewer shows an estimate, and the label ends in \"estimate\"."},

    /* Log viewer dialogs */
    {1128, "Assign colours to each player team:"},
    {1129, "Player {number}:"},
    {1130, "Neutral:"},
    {1131, "WinBolo Log Viewer"},
    {1132, "Version: {string1}"},
    {1133, "This program is free software; you can redistribute it\nand/or modify it under the terms of the GNU General\nPublic License as published by the Free Software Foundation."},
    {1134, "Website:"},

    /* Log viewer team colour names */
    {1135, "Grey"},
    {1136, "Khaki"},
    {1137, "Green"},
    {1138, "Pink"},
    {1139, "Yellow"},
    {1140, "Light Blue"},
    {1141, "Orange"},
    {1142, "Light Purple"},
    {1143, "Aqua"},
    {1144, "Light Green"},
    {1145, "Light Grey"},
    {1146, "Red"},
    {1147, "Blue"},
    {1148, "Brown"},
    {1149, "Light Pink"},
    {1150, "Pale Green"},
    {1151, "Purple"},

    /* Log viewer game info panel */
    {1152, "{number} second(s)"},
    {1153, "Map Name: {string1}"},
    {1154, "Game Type: {string1}"},
    {1155, "Hidden Mines: {string1}"},
    {1156, "Computer Tanks: {string1}"},
    {1157, "Time Limit: {string1}"},
    {1158, "Start Delay: {string1}"},
    {1159, "WinBolo.net Key:"},
    {1160, "Start Time: {string1}"},

    /* Log viewer item info panel */
    {1161, "{string1} ({number})"},
    {1162, "X: {number}, Y: {number2}"},
    {1163, "No item selected"},
    {1164, "Location: {string1}"},
    {1165, "Owner: {string1}"},
    {1166, "Armour: {number}"},
    {1167, "Shells: {number}"},
    {1168, "Mines: {number}"},
    {1169, "In Tank: {string1}"},
    {1170, "Centre on Map"},

    /* Log viewer playback controls */
    {1171, "<< Rew"},
    {1172, "Play >"},
    {1173, "Fwd >>"},
    {1174, "Speed:"},
    {1175, "{string1} / {string2}"},
    {1176, "-{string1} remaining"},
    {1177, "No log loaded"},

    /* Log viewer events panel */
    {1178, "Copy"},
    {1179, "Copy All"},
    {1180, "Clear All"},
    {1181, "Auto Scroll"},

    /* Log viewer end-of-log marker */
    {1182, "End of Log File Reached"},

    /* Log viewer progress window while a log opens */
    {2775, "Opening log"},
    {2776, "Unpacking"},
    {2777, "Reading"},
    {2778, "Indexing"},

    /* iOS Settings panel */
    {1183, "Zoom"},
    {1184, "Performance"},
    {1185, "FPS: {number}"},

    /* iOS disconnect-to-menu */
    {1186, "You have lost your connection to the server.\nReturning to menu."},

    /* Language picker (Settings → Display) */
    {1187, "Language:"},
    {1188, "Existing message-log entries won't change language until they're regenerated."},

    /* Hosted multiplayer / NAT traversal */
    {1189, "Requires port forwarding for non-LAN players to join. (Coming: automatic NAT setup.)"},
    {1190, "Failed to load map from server"},
    {1191, "Error starting server"},
    {1192, "Checking server reachability..."},
    {1193, "Server accessible"},
    {1194, "Server unreachable"},
    {1195, "Opening a port with UPnP / NAT-PMP and checking that the tracker can connect to this server. This usually takes under 30 seconds."},
    {1196, "Port forwarded with UPnP/NAT-PMP at {string1}:{number}. Players can connect directly."},
    {1197, "Could not forward a port, but NAT traversal is on: players connect through the tracker. This works on most home networks. Players behind symmetric NAT or carrier-grade NAT may not be able to connect."},
    {1198, "Symmetric NAT found. Players can't connect to you, even with NAT traversal. To host, forward UDP port {number} on your router to this computer."},
    {1199, "Could not open a port with UPnP/NAT-PMP, and the tracker could not connect to this server. To host, forward UDP port {number} on your router to this computer."},
    {1200, "Server Reachability"},
    {1201, "Test connectivity"},
    {1202, "Testing..."},
    {1203, "Reachable from internet"},
    {1204, "No reply from tracker"},
    {1205, "Network"},
    {1206, "Settings take effect on the next hosted game."},
    {1207, "Use UPnP / NAT-PMP for automatic port forwarding"},
    {1208, "Use NAT traversal (hole-punching) via tracker"},
    {4492, "Automatic port forwarding"},
    {4493, "NAT traversal"},
    {1209, "Player name is empty."},
    {1210, "Player name contains disallowed characters."},
    {1211, "Player name mixes incompatible scripts."},
    {1212, "Player name cannot start with '*'."},
    {1213, "Player name cannot end with '-unverified'."},
    {1215, "{player} was renamed because {other} joined verified"},
    {1216, "That player name belongs to a verified player. Choose another."},
    {1217, "That player name is in use by another verified player. Choose another."},
    {1218, "Incorrect password"},
    {1219, "Game is locked"},
    {1220, "Server full"},
    {1221, "Name in use, and the server has no temporary names left to rename its holder"},
    {1222, "Invalid player name"},
    {1223, "WinBolo.net verification failed: {string1}"},
    {1224, "{player} has been server kicked."},

    /* Log viewer comments panel */
    {1225, "Comments"},
    {1226, "Sign in to WinBolo.net in WinBolo to post a comment"},
    {1227, "Open a log with a WinBolo.net key to view comments"},

    /* Log viewer File menu — open log from WinBolo.net */
    {1228, "Open from WinBolo.net..."},

    /* Log viewer zoom menu */
    {1229, "Zoom"},
    {1230, "Zoom In"},
    {1231, "Zoom Out"},

    /* System Info panel — server-side bot/sim telemetry labels */
    {1232, "Server"},
    {1233, "Bot pool"},
    {1234, "Tick"},
    {1235, "Brain"},
    {1236, "Simulation"},
    {1237, "Bot prep"},
    {1238, "Brain overruns"},
    /* The header over each host's bot rows */
    {3185, "Server:"},
    {3186, "Bot Host {string1}:"},

    /* System Info panel — the Memory block */
    {2779, "Memory"},
    {2780, "Resident"},
    {2781, "Peak"},
    {2782, "Private"},
    {2783, "Virtual"},
    {2784, "Lua heap"},
    {2785, "Bots"},
    {2786, "Bot"},
    {2787, "Server lists"},
    {2788, "Bot lists"},
    {2789, "Explosions"},
    {2790, "Tank explosions"},
    {2791, "Shells"},
    {2792, "Mine explosions"},
    {2793, "Flood fill"},
    {2794, "Building"},
    {2795, "Rubble"},
    {2796, "Swamp"},
    {2797, "Grass"},

    /* System Info panel — the Graphics card block */
    {4498, "Graphics card"},
    {4499, "Video memory (3D view)"},
    {4500, "Video memory the 3D view has asked for: ground, models, skin images, shadow maps, render targets and effects. It leaves out the driver's own overhead, the 2D side (the classic view, the menus and this window) and the extra copies the driver makes of buffers rewritten while in use, so the card holds at least this much for the 3D view. Peak is the highest since WinBolo started. Open the row to see the parts."},
    {4501, "Ground"},
    {4502, "Models"},
    {4503, "Skin images"},
    {4504, "Shadow maps"},
    {4505, "Render targets"},
    {4506, "Effects"},
    {4507, "Uploads in progress"},
    {4508, "Other"},
    {4509, "VRAM MB"},
    {4510, "Drawing (CPU):"},
    {4511, "Processor time spent drawing each frame: the game view, the 3D view's processor work, the panels, windows and menus, and sending it all to the graphics card. Graphics card time is not included; it shows as the wait below."},
    {4512, "Waiting on graphics card:"},
    {4513, "Average time per frame the processor waits for the graphics card to finish and show the frame, and its share of each second, measured as the 3D benchmark's Wait ms is. With vsync on it includes waiting for the screen's next refresh, so a high figure then does not mean the card is busy. Not counted in the Total above."},
    {4514, "3D engine use (this game):"},
    {4515, "How busy the graphics card's 3D engine was with WinBolo's work over the last second, as the system reports it: on Windows the figure Task Manager's GPU column shows for WinBolo, on Linux the graphics driver's own count. Other programs' work is not in it."},
    {4516, "Graphics card busy (whole card):"},
    {4517, "How busy the whole graphics card was over the last second, every program's work together, as its driver reports it. This driver does not report a figure for WinBolo alone."},
    {4518, "Video memory (this game):"},
    {4519, "Graphics card memory WinBolo uses, as the system reports it: the 2D side, the 3D view and the driver's data for them. The budget is how much WinBolo can use before the system moves some of it out. On a graphics card that shares the computer's memory (the Steam Deck, most laptops) this can be small, and the Shared memory row shows the rest."},
    {4520, "Shared memory (this game):"},
    {4521, "Computer memory the graphics card uses for WinBolo, as the system reports it, with its budget when the system reports one."},
    {4522, "budget"},
    {4523, "Video memory in use (whole card):"},
    {4524, "The graphics card's memory in use by every program together, and how much it has, as its driver reports it."},
    {4525, "Card:"},
    {4526, "The graphics card the figures below are for, as the system names it."},
    {4527, " (a guess: could not tell which card the game draws with)"},
    {2905, "Scenario Text"},
    {2907, "Background opacity"},
    {2908, "Text opacity"},
    {2919, "Push to talk: hold the microphone button on the game screen"},
    {2920, "Your files"},
    {2921, "Maps that come with WinBolo"},
    {2922, "Nothing here yet. Files you save, and files you put in WinBolo's folder in the Files app, show up here."},
    {2923, "Name"},
    {2924, "A file with this name exists. Saving replaces it."},
    {2925, "Recordings"},
    {2926, "No recordings yet. Single-player rounds are recorded here, and .wbv files put in the WinBolo folder in the Files app are listed here too."},
    {2927, "Copy to Files"},
    {2928, "Copied to the WinBolo folder in the Files app."},
    {2929, "This recording could not be opened."},
    {2930, "Last single-player round"},
    {2931, "The recording could not be copied to the Files app."},
    {2932, "Connecting to {string1}..."},
    {2933, "Getting game details from the server..."},
    {2934, "Joining the game..."},
    {2935, "Could not read that recording."},
    {2936, "{string1} is in the WinBolo folder in the Files app."},
    {2937, "{string1} could not be saved."},
    {2938, "The map fills the screen and the controls are drawn over it.\nOff keeps the game view square, with the controls beside it.\nRemembered for next time."},
    {2939, "How much of the map shows through the builder tools\nin full screen. 0% is solid, and the slider stops\nat 90%."},
    {2940, "How much of the map shows through the tank, pillbox and\nbase grids and the stock bars in full screen. 0% is solid,\nand the slider stops at 90%."},
    {2941, "The map fills the screen, with the status, build and newswire\npanels over it, and the touch controls when you play by touch.\nOff shows the classic screen. Remembered for next time."},
    {2942, "This device is on mobile data.\nOther players usually can't connect to a game\nhosted on mobile data. Use Wi-Fi if you can.\n\nHost anyway?"},

    /* The recap's GIF gallery, and the GIF length beside the replay's GIF
     * button. */
    {2943, "Your GIFs"},
    {2944, "No GIFs yet. Make one with Save clip in the Make a GIF window, or with the GIF button on a clip."},
    {2945, "Copy to clipboard"},
    {2947, "Copied."},
    {2948, "The GIF could not be copied."},
    {2949, "This GIF could not be opened."},
    {2950, "Map: {string1}"},
    {2951, "Players: {string1}"},
    {2952, "No details were saved with this GIF."},
    {2953, "GIF length in seconds.\nYou can also drag either end of the bright part of the zoomed timeline."},
    {2954, "Opening the GIF..."},
    {2955, "This GIF is too large to show here. You can still copy it."},

    {2957, "Famous map maker style"},
    {2958, "Size"},
    {2959, "Full"},
    {2960, "Side of the playable square in tiles. Full uses the whole area."},
    {2961, "Preset"},
    {2962, "Maps in the style of a classic Bolo map maker. A preset sets the controls below; you can change any of them after."},
    {2963, "Outline"},
    {2964, "Box"},
    {2965, "Octagon"},
    {2966, "Round"},
    {2967, "Diamond"},
    {2968, "Cross"},
    {2969, "Clover"},
    {2970, "Island"},
    {2971, "Varied"},
    {2972, "None"},
    {2973, "Mirror"},
    {2974, "Half Turn"},
    {2975, "Mirror Both Ways"},
    {2976, "Quarter Turns"},
    {2977, "Water %"},
    {2978, "Road %"},
    {2979, "Islands"},
    {2980, "Detail"},
    {2981, "Berserkir"},
    {2982, "Sluggo Tournament"},
    {2983, "Sluggo Slugdeath"},
    {2984, "Sluggo Slugfest"},
    {2985, "Sluggo Adventurous"},
    {2986, "Sluggo Symmetric"},
    {2987, "Sluggo Stoogefest"},
    {2988, "Black Lightning"},
    {2989, "Black Lightning Islands"},
    {2990, "Deathhand"},
    {2991, "Megawatt TC"},
    {2992, "Megawatt Islands"},
    {2993, "Nature Mosh Pit"},
    {2994, "Palpatine"},
    {2995, "Chew Toy"},
    {2996, "Lock all"},
    {2997, "Unlock all"},
    {2999, "Map values"},
    {3000, "{string1} style"},
    {3001, "Randomize style"},
    {3003, "The seed makes no other choices for this map maker."},
    {3004, "From seed"},
    {3005, "Road layout"},
    {3006, "Cross"},
    {3007, "Diagonals"},
    {3008, "Cross and diagonals"},
    {3009, "Cross and ring"},
    {3010, "Diagonals and ring"},
    {3011, "Ring"},
    {3012, "Shape"},
    {3013, "Corner cut"},
    {3014, "Pod centre"},
    {3015, "Coast"},
    {3016, "Forest rim"},
    {3017, "Grass to the coast"},
    {3018, "Maze yard"},
    {3019, "None"},
    {3020, "Building walls"},
    {3021, "Forest walls"},
    {3022, "The lines of road across the land. From seed: the seed picks one of the layouts in this list."},
    {3023, "The width of the land against its height, x 100. 100 is square; more is wider. From seed: the seed picks a value in this range."},
    {3024, "How much of each corner the octagon cuts off. A larger value cuts a smaller corner. From seed: the seed picks a value in this range."},
    {3025, "The terrain in the middle of each ring pod. From seed: the seed picks one."},
    {3026, "A band of forest round the coast, or grass to the water. From seed: the seed picks one."},
    {3027, "A yard of maze walls on one island, if a place for it is found. From seed: the seed picks one."},
    {3028, "Rim walls"},
    {3029, "No walls"},
    {3030, "Building wall on each axis"},
    {3031, "Middle"},
    {3032, "Open"},
    {3033, "Diagonal pieces"},
    {3034, "Centre clump"},
    {3035, "Diagonal pieces and centre clump"},
    {3036, "A wall of buildings across the forest rim on each axis, which cuts the rim into four pieces. From seed: the seed picks one."},
    {3037, "Buildings near the middle of the floor: short pieces at 45 degrees, a clump at the centre, or both. From seed: the seed picks one."},

    {3038, "Share"},
    {3039, "No recordings yet. Single-player rounds are recorded here, and .wbv recordings opened from another app are listed here too."},
    {3040, "{string1} saved. Choose an app to share it with."},
    {3041, "Nothing here yet. Maps you save, here or from a game, show up here."},
    {3042, "Whether a shell that hits a tank sets off a mine on that square. Off is the default. On, as in WinBolo 2.1, a shot at a tank can set off mines it has just laid under or behind it. A shell that hits a pillbox, a base or the ground, or reaches the end of its range, sets off a mine either way."},

    {3150, "Show the GIF controls"},

    /* The Log Viewer's Bot Hosts window */
    {3860, "Bot Hosts"},
    {3861, "No Bot Host data in this replay (record with -record-bothost-data)"},
    {3862, "Server"},
    {3863, "{string1} (player {number})"},
    {3864, "{string1} (listed Bot Host)"},
    {3865, "Bot Host {number}"},
    {3866, "Overrun rate (top of the graph: {string1}%)"},
    {3867, "Free CPU %"},
    {3868, "Bot CPU %"},
    {3869, "Bots"},
    {3870, "Limit"},
    {3871, "Overrun trigger"},
    {3872, "Bot moved"},
    {3873, "Limit lowered"},
    {3874, "Limit raised"},
    {3875, "Raise refused"},
    {3876, "Placement refused"},
    {3877, "Decision {number}"},
    {3878, "At {string1}"},
    {3879, "Reason: {string1}"},
    {3880, "Predicted free CPU: {string1}"},
    {3881, "One-bot cost: {string1}"},
    {3882, "Free CPU average: {string1}"},
    {3883, "Lowest clean free CPU: {string1}"},
    {3884, "Highest bad free CPU: {string1}"},
    {3885, "Limit: {string1} before, {string2} after"},
    {3886, "Bad probes: {number} of {number2}"},
    {3887, "Bot: player {number}"},
    {3888, "To: {string1}"},
    {3889, "not known"},
    {3890, "none"},
    {3891, "Overrun rate: {string1}% ({number} of {number2} thinks)"},
    {3892, "Bad probe"},
    {3893, "Free CPU: {string1}, bot CPU: {string2}"},
    {3894, "Bots: {number}, slots: {number2}, limit: {string1}"},
    {3895, "Would move (moving turned off)"},
    {3899, "Server max bots"},
    {3901, "Set by -botcapacity on the server"},
    {3902, "No limit"},
    {3903, "CPU test running"},
    {3904, "How many bots the server runs in its own process. Set by the server's CPU test."},
    {3905, "{string1}: same computer as the server"},
    {3906, "{string1}: same computer as {string2}"},
    {3931, "Bots move between hosts based on lag and free CPU."},
    {3933, "Max bots"},
    {3934, "Bots may play weaker"},
    {3935, "The most of the server's bots this computer runs. The server starts with fewer and adds bots while this computer has free CPU. Saved on this computer. 0 runs no bots here."},
    {3936, "The most bots this player's computer runs. Only that player can change it."},
    {3937, "The most bots this Bot Host runs. Set by --slots-max on the Bot Host."},
    /* The Log Viewer's Bot Hosts window: the overrun move */
    {3915, "No better host"},
    {3916, "Rate over the window: {string1}"},
    {3938, "Dynamic raise"},
    {3939, "New game: limit reset to the starting value"},
    {3940, "New game: limit kept from the last game"},
    {4713, "Bot placed on a host"},
    {4714, "Bot moved by the spread"},
    {3941, "Dynamic slots: start {string1}, ceiling {number}"},
    {3917, "Source rate: {string1}, target rate: {string2}"},
    {3918, "Rule: {string1}, moves so far (m): {number}"},
    {3919, "Stay: {string1}, needs: {string2}"},
    {3920, "normal"},
    {3921, "emergency"},
    {3922, "trial"},
    {3943, "The server is running {string1} bots but has room for only {string2}. Bots might play worse."},
    {3944, "The map's scenario does not allow new teams"},
    {3947, "Bot Host max bots"},
    {3948, "The most bots from a server this computer runs while you play on it. Dynamic: the number changes with the CPU available. 0: no bots, and the Bot Host does not start. Same setting as Max bots in the lobby."},
    {3949, "Dynamic"},
    {3925, "Player {number}"},
    {3926, "Bot Host"},
    /* The Log Viewer's Chat panel */
    {3100, "Chat"},
    {3101, "No chat messages yet."},
    {3102, "(team)"},
    {3103, "(to {player})"},
    {3104, "Spectator {number}"},
    {3153, "Show this file in its folder"},
    {3154, "The folder could not be opened."},
    {3155, "Delete"},
    {3156, "Delete this GIF? It cannot be undone."},
    {3157, "The GIF could not be deleted."},
    {3163, "Clips"},
    {3164, "No GIFs yet. Turn on Recording Mode in the Action menu, then use Save clip in the Make a GIF window to make one from the map."},
    {3361, "Recording Mode"},
    {3362, "Show the Make a GIF window (Preview clip, Save clip and the GIF's length), the GIF's start and end on the timeline, and a crop frame for the part of the map to record"},

    {3151, "-size needs a width and a height in pixels, such as -size 1920x1080. The window opened at its default size."},
    {3152, "Could not make the window {string1} pixels as set by -size. It is {string2} pixels; the display may be too small."},
    {1467, "Controller"},
    {1468, "Press a button or pull a trigger..."},
    {1469, "Fire"},
    {1470, "Lay Mine"},
    {1471, "Build"},
    {1472, "Cycle View"},
    {1473, "Decrease Gunsight"},
    {1474, "Increase Gunsight"},
    {1475, "Previous Build Type"},
    {1476, "Next Build Type"},
    {1477, "Toggle Build Cursor"},
    {1478, "Quick Chat"},
    {1479, "Quick menu"},
    {1480, "Status Overlay"},

    /* Controller Mode pref + connect prompt */
    {1481, "Controller Mode"},
    {1482, "Off"},
    {1483, "On"},
    {1484, "Auto"},
    {1485, "Ask when controller connected"},
    {1486, "Controller detected"},
    {1487, "A gamepad has been connected."},
    {1488, "Switch to Controller Mode?"},
    {1489, "(Hides the menu bar. Start opens a pause menu for controllers.\nChange this in Settings.)"},
    {1490, "Not now"},
    {1491, "Don't ask again"},
    {1492, "Keyboard"},
    {1493, "Gray letterbox bars"},
    {1494, "Reconciles: {number}/s, err avg {string1}px, max {string2}px, smoothing {string3}px"},
    {1495, "Your map is out of sync with the server. Rejoin the game."},
    {1496, "bot limit reached"},

    /* macOS native menu — App / File / Window menu items mirrored by
     * src/gui/sdl3/platform/mac_menubar.mm. Not referenced by the
     * in-window menu. */
    {1239, "About WinBolo"},
    {1240, "Preferences…"},
    {1241, "Services"},
    {1242, "Hide WinBolo"},
    {1243, "Hide Others"},
    {1244, "Show All"},
    {1245, "Quit WinBolo"},
    {1246, "Window"},
    {1247, "Minimize"},
    {1248, "Zoom"},
    {1249, "Enter Full Screen"},
    {1250, "Bring All to Front"},
    {1251, "Find Internet Game…"},
    {1252, "Find LAN Game…"},
    {1253, "Join by Address…"},
    {1254, "Open Map Editor"},
    {1255, "Open Log Viewer"},

    /* macOS Log Viewer app-menu items — mirrored by
     * src/logviewer/platform/mac_menubar.mm in the standalone Log
     * Viewer.app only. */
    {1256, "About Log Viewer"},
    {1257, "Hide Log Viewer"},
    {1258, "Quit Log Viewer"},

    /* macOS Map Editor app-menu items — surfaced only by the standalone
     * MapEditor.app via src/mapeditor/platform/mac_menubar.mm. */
    {1259, "Hide Map Editor"},
    {1260, "Quit Map Editor"},

    /* Settings → Network: WinBolo.net news auto-show toggle. */
    {1261, "Show news from WinBolo.net on startup"},
    {4494, "News on startup"},

    /* News popup + welcome News button strings. */
    {1262, "News"},
    {1263, "News"},
    {1264, "WinBolo News"},
    {1265, "WinBolo can show new posts from WinBolo.net when the game starts. It checks WinBolo.net once at startup and opens this window only when there is a new post."},
    {1266, "Change this in Settings > Network."},
    {1267, "Show news"},
    {1268, "Don't show"},
    {1269, "Loading…"},
    {1270, "Don't show news on startup"},
    {1271, "Comments: {number}"},

    /* Welcome screen full screen button. The label names where the button
     * takes you, so it is picked from the window's current state. */
    {1991, "Switch to Classic"},
    {1992, "Switch to Full Screen"},

    {1272, "You have been kicked from the server."},
    {1273, "Choose Map"},
    {1274, "Server Maps"},
    {1275, "Local Maps"},
    {1276, "Upload"},
    {1277, "Generate"},
    {1278, "WinBolo.net Maps"},
    {1279, "You've previewed a different map."},
    {1280, "What would you like to do?"},
    {1281, "Use This Map"},
    {1282, "Revert and Close"},
    {1283, "Keep picking"},
    {1284, "Cancel"},
    {1285, "Another upload is in progress."},
    {1286, "Uploads disabled on this server."},
    {1287, "Server map library is full."},
    {1288, "Too many uploads. Wait a moment and try again."},
    {1289, "Upload rejected by server."},
    {1290, "Download failed"},
    {1291, "Bad response from WinBolo.net"},
    {1292, "Network error fetching map"},
    {1293, "WinBolo.net returned HTTP error {number}"},
    {1294, "Map download failed"},
    {1295, "Map is larger than the 64KB upload limit"},
    {1296, "Out of memory queuing upload"},
    {1297, "Bad search response from WinBolo.net"},
    {1298, "Now"},
    {1299, "During game"},
    {1300, "Let new players join while the lobby is open"},
    {1301, "Let new players join after the game starts"},
    {1302, "In ranked games, new players can't join after the game starts."},
    {1303, "Ranked game"},
    {1304, "Locked by the server admin."},
    {1305, "Only the host or an admin can change Ranked game."},
    {1306, "Remove every bot from the lobby before\nturning on Ranked game. Ranked games are humans only."},
    {1307, "Ranked games have no bots and use the Tournament\ngame type, not Open Game. Changing this sets\nevery player to not ready."},
    {1308, "Team {number}"},
    {1309, "· 1 player"},
    {1310, "· {number} players"},
    {1311, "1 bot"},
    {1312, "bots"},
    {1313, "Join"},
    {1314, "Move to Team {number}"},
    {1315, "Bot Naming:"},
    {1316, "Add Bot"},
    {1317, "Add a bot to Team {number}, named from the selected pool"},
    {1318, "Remove Team {number} and its bots"},
    {1319, "Drag onto a team to move"},
    {1320, "HOST"},
    {1321, "ADMIN"},
    {1322, "BOT"},
    {1323, "READY"},
    {1324, "NOT READY"},
    {1325, "Configure bot"},
    {1326, "Remove bot"},
    {1327, "Kick player"},
    {1328, "Add Team"},
    {1329, "Unassigned ({number}):"},
    {1330, "Kick \"{player}\"?"},
    {1331, "Name (override)"},
    {1332, "Reroll"},
    {1333, "Pick a new random name from the team's pool"},
    {1334, "Codebase"},
    {1335, "(none)"},
    {1336, "Difficulty"},
    {1337, "Easy"},
    {1338, "Normal"},
    {1339, "Hard"},
    {1340, "Personality"},
    {1341, "Aggressive"},
    {1342, "Defensive"},
    {1343, "Sniper"},
    {1344, "Done"},
    /* 2172: 2164 went to STR_DLGPLAYERS_SELECT on main — see lang.h. */
    {2172, "Medium"},

    /* Bot difficulty — tagline then description, per difficulty. The
       lobby colours everything up to the first full stop by difficulty,
       so start the tagline with the difficulty word in your language and
       end that word with a full stop. The words themselves are free. */
    {2165, "Easy. Captures pillboxes and bases, works with allied bots, and plays predictably."},
    {2166, "Medium. Captures pillboxes and bases with its allied bots and keeps attacking when it is ahead."},
    {2167, "Hard. Captures pillboxes and bases aggressively and attacks targets together with allied bots."},
    {2168, "Captures enemy pillboxes and bases and defends its own. Tells allied bots its target so they don't chase the same one. Plays cautiously and avoids big risks. For new players, or for a relaxed game."},
    {2169, "Captures enemy pillboxes and bases and defends its own. Tells allied bots its target so they can attack it together. Joins group attacks and keeps attacking when ahead, but picks its fights, refuels, and retreats when losing. For players who know the game."},
    {2170, "Captures enemy pillboxes and bases, attacking key targets together with allied bots, keeping its own pillboxes alive and refuelling when low. Leads group attacks, keeps attacking once it starts, and rebuilds lost pillboxes under fire when its team is ahead. For players who want a hard opponent."},

    /* Bot AiConfig: the Mode dropdown's label. The mode names themselves
       come from the brain's own modes.txt, so they are data, not strings. */
    {2171, "Mode"},

    /* Title of the docs dialog a bot's announce line in team chat opens.
       {string1} is the brain's name, so "GoalHunter commands". */
    {2214, "{string1} commands"},
    /* A general Copy button: the docs dialog puts its whole body on the
       clipboard with it. */
    {2215, "Copy"},
    /* Balance from WBN */
    {1345, "Balance from WinBolo.net"},
    {1346, "Balance teams from WinBolo.net"},
    {1347, "Replaces every team in the lobby with two teams balanced by skill, from WinBolo.net. The change is immediate."},
    {1348, "There is 1 bot in the lobby. Choose whether to include it in the balanced teams or remove it."},
    {1349, "There are {number} bots in the lobby. Choose whether to include them in the balanced teams or remove them."},
    {1350, "Bots included"},
    {1351, "Humans only"},
    {1352, "Balance"},
    {1353, "Only the host or an admin can balance\nteams from WinBolo.net."},
    {1354, "Balancing needs at least two connected players."},
    {1355, "Split the lobby into two teams balanced by skill,\nusing WinBolo.net. The current teams are replaced\nas soon as WinBolo.net replies"},
    {1356, "Contacting WinBolo.net…"},
    {1357, "Teams balanced"},
    {1358, "No reply from WinBolo.net"},
    /* Reject toast */
    {1359, "rejected"},
    {1360, "host-only action"},
    {1361, "setting locked by server"},
    {1362, "invalid request"},
    {1363, "\xe2\x9a\xa0 Lobby change rejected: {string1}"},
    /* Lock badge fallback */
    {1364, "[locked]"},
    /* Ranked shape tooltip */
    {1365, "Ranked games require exactly two teams with equal\nsizes: 1v1, 2v2, or 3v3 human players.\n(Currently {number} {string1}, sizes {number2} vs {number3}.)"},
    {1366, "team"},
    {1367, "teams"},
    {1368, "Game settings"},
    {1369, "The host has allowed all players to change game settings."},
    {1370, "Game Type"},
    {1371, "Computer Players"},
    {1372, "No computer tanks"},
    {1373, "Allow computer tanks"},
    {1374, "Allow with advantage"},
    {1375, "Allow with full advantage"},
    {1376, "Other"},
    {1377, "Allow all players to change settings"},
    {1378, "When on, every connected player can change lobby\nsettings, including the map, bots and teams."},
    {1379, "min"},
    {1380, "Password"},
    {1381, "When on, new players must enter the\npassword to join. Players already connected\nare not affected."},
    {1382, "Single player"},
    {1383, "Internet"},
    {1384, "Test in progress"},
    /* Lobby visibility block */
    {1994, "Visibility"},
    {1995, "Pill View"},
    {1996, "Base View"},
    {1997, "Allied Tank View"},
    {1998, "Always"},
    {1999, "Key"},
    {2000, "Decay"},
    {2001, "Off"},
    {2002, "secs"},
    {2008, "Classic mode"},
    {2009, "- Pill View is set to Key; Base View and Allied Tank View are set to Off.\n- See allies in trees and Line of sight are turned off.\n- Overview window is set to None, so there is no Map Overview and no Full Screen map.\n- These can't be changed while Classic mode is on.\n- Turning it off keeps these values."},
    {2010, "The server has the map overview turned off."},
    {2011, "See allies in trees"},
    {2012, "Allied tanks won't be hidden by trees."},
    {2154, "Overview window"},
    {2155, "Classic: a Map Overview window, or a Full Screen map you can play in.\nIn both, you scroll to see around your tank.\n\nExpanded: like Classic, but shows all 29x29 squares centred on your tank"},
    {2156, "Line of sight"},
    {2157, "- Buildings hide the ground behind them.\n- Two squares of trees in a row hide what is behind them.\n- Trees within two squares of you never hide anything.\n- Off is the classic rule. Classic mode turns it off."},
    {2158, "Expanded"},
    {2159, "Classic"},
    {2173, "Classic"},
    {2174, "The standard Bolo view only.\nNo Map Overview, no Full Screen map, no Base View or Allied Tank View."},
    {2175, "Classic with overview"},
    {2176, "Like Classic, plus a Map Overview window or a Full Screen map you can play in.\nIn both, you scroll to see around your tank."},
    {2177, "Expanded"},
    {2178, "Like Classic with overview, but shows all 29x29 squares centred on your tank.\nScrolling moves the whole map, and Pill View is always on."},
    {2179, "Max view"},
    {2180, "Like Expanded, plus Base View and Allied Tank View always on, and allies shown in trees."},
    {2181, "Line of sight"},
    {2182, "Like Max view, with Line of sight on:\nbuildings, and two squares of trees in a row, hide what is behind them."},
    {2183, "Custom"},
    {2184, "Your own settings. Changing any setting selects this row."},
    {2185, "Details"},
    {2186, "- Open a table of what each preset lets you see.\n- The last row shows each setting on its own."},
    {2187, "- The server has locked one or more visibility settings.\n- Presets can't be used while they are locked."},
    {2188, "Pills"},
    {2189, "Bases"},
    {2190, "Allies"},
    {2191, "Overview"},
    {2192, "- Always: on the map overview all the time.\n- Key: only while you look at it with its view key.\n- Decay: for the set number of seconds after one of your tanks was last near it.\n- Off: never."},
    {2193, "None"},
    {2194, "This server does not report its visibility settings."},
    {2195, "Expanded (full 29x29 view around tank)"},
    /* Lobby "Other" column — the host switch for smart pings */
    {2203, "Allow smart pings"},
    /* Settings > Display & Sound > Full Screen */
    {2013, "Full Screen"},
    {2014, "Newswire transparency"},
    {2015, "Default 30%. How much of the map shows through the\nnewswire at the bottom of the Full Screen view.\n0% is solid; the most is 90%."},
    {2016, "Auto-hide the newswire"},
    {2017, "On by default. Hides the newswire when no new message\nhas arrived for a while, and shows it again on the\nnext message. Off keeps it on screen the whole game."},
    {2018, "Builder tools transparency"},
    {2019, "Default 0%. How much of the map shows through the\nbuilder tools down the left of the Full Screen view.\n0% is solid; the most is 90%."},
    {2020, "Status panel transparency"},
    {2021, "Default 0%. How much of the map shows through the\nstatus panel down the right of the Full Screen view:\nthe LGM, kills and deaths, the base, pillbox and tank\nrows, and the stock bars. 0% is solid; the most is 90%."},
    {2022, "Fill the whole screen instead of using a window.\nSaved for next time."},

    /* Settings > Display > Frame rate: the two choices that are words, and
       the help line */
    {4047, "Match display"},
    {4048, "Unlimited"},
    {4049, "30 uses less power and leaves more time for computer players in a game you host. Unlimited uses a whole CPU core."},

    /* Item view caption — the corner label and the full screen map's
     * caption both come through sdl3DrawGetItemViewLabel. */
    {2023, "Pillbox View"},
    {2024, "Base View"},
    {2025, "Allied Tank View"},
    {2026, "Allied Tank View \xE2\x80\x94 {player}"},

    /* Server browser visibility tag. Short by design: the tag packs the
     * whole rule set onto one line of the detail pane. */
    {2027, "Views:"},
    {2028, "Classic"},
    {2029, "Allies in trees"},

    /* Lobby team start side: the header's Start: selector, the row cell's
     * sea state and the start dropdown's two actions. 2113: {string1} =
     * side name, {number} = starts the side offers, {number2} = team
     * members, {number3} = members left to start at sea. 2115: {string1}
     * = side name. */
    {2102, "Start:"},
    {2103, "Any"},
    {2104, "North"},
    {2105, "East"},
    {2106, "South"},
    {2107, "West"},
    {2108, "Sea"},
    {2109, "Team side"},
    {2110, "Auto"},
    {2111, "Unassign"},
    {2112, "(off-side)"},
    {2113, "{string1}: {number} starts for {number2} players — {number3} will start at sea.\nChanging a side picks new starts for every player."},
    {2114, "Every start this team can use is taken, so this player\nwill start at sea beside a teammate's start."},
    {2115, "Off-side: this start is not on {string1}, the team's side.\nThe host chose it for this player."},

    /* Map-preview compass, shown to the host when exactly two teams have
     * members. Hovering an axis of the rose offers to put both teams on
     * it, or, when they are already on it, to clear both back to Any.
     * {string1} = the axis, "N/S" or "E/W"; {player} / {other} = the two
     * team names; {string2} / {string3} = the side each would take. */
    {2124, "Set the two teams to {string1}\n{player} starts {string2}, {other} starts {string3}"},
    {2125, "Teams set to {string1}. Click to go back to custom starts."},
    /* Map-preview start-picker tooltips over a start the viewer's own
     * team side rejects: 2116 for a player who cannot take it, 2117 for
     * the host, who still can. {number} = start; 2117: {string1} = the
     * host's team. */
    {2116, "Start #{number}\nNot on your team's side"},
    {2117, "Start #{number}\nNot on {string1}'s side"},

    /* Map-preview start-picker tooltips over a start somebody else holds
     * that the viewer may join (LOBBY_SHARED_STARTS): 2127 for a player,
     * 2128 for the host, who can still drag and assign. {number} = start;
     * {player} = the holder, or every holder comma-joined. */
    {2127, "Start #{number} - {player}\nClick to start here too"},
    {2128, "Start #{number} - {player}\nClick to start here too; drag to move; right-click to assign to someone else"},
    {1388, "Choose Map"},

    /* Pre-flight version-mismatch error (client-side, surfaced by the
     * direct-connect / rejoin entry). */
    {1389, "Server is version {string1}, you have {string2} \xE2\x80\x94 please update."},

    /* In-game votes — back-to-lobby and surrender. */
    {1390, "Vote: Return to lobby"},
    {1391, "Vote: Surrender"},
    {1392, " (Draw)"},
    {1393, "Available once the game is running."},
    {1394, "Pick a team before voting to surrender."},
    {1395, "Surrender is only available when exactly two teams\nwith human players remain."},

    {1396, "{player} started a vote to return to lobby."},
    {1397, "{player} started a vote to surrender."},
    {1398, "{player} voted yes."},
    {1399, "{player} voted no."},
    {1400, "Vote passed."},
    {1401, "Vote failed."},

    {1402, "Volume"},
    {1403, "Mute"},
    {1404, "Returning to lobby"},

    /* Reject toast — BAD_STATE generic reason */
    {1405, "not allowed right now"},
    /* Balance status pill — WBN failure (server-side) */
    {1406, "WinBolo.net could not balance the teams"},
    /* Net Info — inbound snapshot loss for the last 1-second window */
    {1407, "Packet loss: {number}% ({number2}/{number3} this sec, {number4} game total)"},

    /* WinBolo.net 1v1 ladder position in the account status block */
    {1408, "#{number} of {number2}"},
    {1409, "Unranked"},

    /* My Stats dialog — per-mode WinBolo.net play stats */
    {1410, "My Stats"},
    {1411, "WinBolo.net Stats"},
    {1412, "No stats available yet."},
    {1413, "Open"},
    {1414, "Tournament"},
    {1415, "Strict"},
    {1416, "Games:"},
    {1417, "Bases:"},
    {1418, "Pillboxes:"},
    {1419, "Tanks:"},
    {1420, "Score (ELO):"},
    {1421, "Wins:"},
    {1422, "Losses:"},
    {1423, "Rank:"},

    /* First-run online onboarding wizard */
    {1424, "Welcome to WinBolo Online"},
    {1425, "Account"},
    {1426, "Sign in to your WinBolo.net account, or continue without one."},
    {1427, "Player Name"},
    {1428, "Choose the name other players will see."},
    {1429, "Keys"},
    {1430, "Set up your controls. You can change these later in Settings."},
    {1431, "Next"},
    {1432, "Skip"},
    {1433, "Finish"},

    /* WinBolo.net browser signup link */
    {1434, "No account? Create one"},

    /* WinBolo.net Steam-auth status suffix */
    {1435, "via Steam"},

    /* In-client Steam signup form (login popup) */
    {1436, "Create a WinBolo.net account"},
    {1437, "optional"},
    {1438, "Create account with Steam"},
    {1439, "That username is already taken."},
    {1440, "That email address is already registered."},
    {1441, "This Steam account already has a WinBolo.net account. Use Sign in with Steam."},
    {1442, "Too many sign-up attempts. Try again later."},
    {1443, "That username can't be used. Choose another."},
    {1444, "That username is too long."},
    {1445, "Enter a username."},
    {1446, "That email address isn't valid."},
    {1447, "Could not create your account. Try again."},

    /* Column headers for the My Stats table */
    {1448, "Rank"},
    {1449, "Rating"},
    {1450, "Games"},
    {1451, "W/L"},
    {1452, "Bases"},
    {1453, "Pills"},
    {1454, "Tanks"},

    /* In-client Steam sign-in (existing account) + popup section labels */
    {1455, "Sign in with Steam"},
    {1456, "or sign in with a password"},
    {1457, "Have a password account? Link your Steam account at [winbolo.net](https://www.winbolo.net/playermodify)."},
    {1458, "No WinBolo.net account is linked to this Steam account. Create one below."},
    {1459, "Create a standalone account in your browser"},
    {4050, "Delete your account on WinBolo.net"},
    {1460, "Email:"},
    {1461, "or"},
    {1462, "Steam could not verify your account. Try again."},
    {1463, "Sign in to WinBolo.net"},
    {1464, "Make host"},
    {1465, "Make \"{player}\" the host?"},
    {1466, "{player} is now the host"},

    /* BEGIN generated country names — tools/gen_countries.py; do not hand-edit. */
    {1532, "Andorra"},
    {1533, "United Arab Emirates"},
    {1534, "Afghanistan"},
    {1535, "Antigua and Barbuda"},
    {1536, "Anguilla"},
    {1537, "Albania"},
    {1538, "Armenia"},
    {1539, "Angola"},
    {1540, "Antarctica"},
    {1541, "Argentina"},
    {1542, "American Samoa"},
    {1543, "Austria"},
    {1544, "Australia"},
    {1545, "Aruba"},
    {1546, "Aland Islands"},
    {1547, "Azerbaijan"},
    {1548, "Bosnia and Herzegovina"},
    {1549, "Barbados"},
    {1550, "Bangladesh"},
    {1551, "Belgium"},
    {1552, "Burkina Faso"},
    {1553, "Bulgaria"},
    {1554, "Bahrain"},
    {1555, "Burundi"},
    {1556, "Benin"},
    {1557, "Saint Barthélemy"},
    {1558, "Bermuda"},
    {1559, "Brunei Darussalam"},
    {1560, "Bolivia"},
    {1561, "Bonaire, Sint Eustatius and Saba"},
    {1562, "Brazil"},
    {1563, "Bahamas"},
    {1564, "Bhutan"},
    {1565, "Bouvet Island"},
    {1566, "Botswana"},
    {1567, "Belarus"},
    {1568, "Belize"},
    {1569, "Canada"},
    {1570, "Cocos (Keeling) Islands"},
    {1571, "Democratic Republic of the Congo"},
    {1572, "Central African Republic"},
    {1573, "Republic of the Congo"},
    {1574, "Switzerland"},
    {1575, "Côte d'Ivoire"},
    {1576, "Cook Islands"},
    {1577, "Chile"},
    {1578, "Cameroon"},
    {1579, "China"},
    {1580, "Colombia"},
    {1581, "Clipperton Island"},
    {1582, "Costa Rica"},
    {1583, "Cuba"},
    {1584, "Cabo Verde"},
    {1585, "Curaçao"},
    {1586, "Christmas Island"},
    {1587, "Cyprus"},
    {1588, "Czech Republic"},
    {1589, "Germany"},
    {1590, "Diego Garcia"},
    {1591, "Djibouti"},
    {1592, "Denmark"},
    {1593, "Dominica"},
    {1594, "Dominican Republic"},
    {1595, "Algeria"},
    {1596, "Ecuador"},
    {1597, "Estonia"},
    {1598, "Egypt"},
    {1599, "Western Sahara"},
    {1600, "Eritrea"},
    {1601, "Spain"},
    {1602, "Ethiopia"},
    {1603, "Europe"},
    {1604, "Finland"},
    {1605, "Fiji"},
    {1606, "Falkland Islands"},
    {1607, "Federated States of Micronesia"},
    {1608, "Faroe Islands"},
    {1609, "France"},
    {1610, "Gabon"},
    {1611, "United Kingdom"},
    {1612, "Grenada"},
    {1613, "Georgia"},
    {1614, "French Guiana"},
    {1615, "Guernsey"},
    {1616, "Ghana"},
    {1617, "Gibraltar"},
    {1618, "Greenland"},
    {1619, "Gambia"},
    {1620, "Guinea"},
    {1621, "Guadeloupe"},
    {1622, "Equatorial Guinea"},
    {1623, "Greece"},
    {1624, "South Georgia and the South Sandwich Islands"},
    {1625, "Guatemala"},
    {1626, "Guam"},
    {1627, "Guinea-Bissau"},
    {1628, "Guyana"},
    {1629, "Hong Kong"},
    {1630, "Heard Island and McDonald Islands"},
    {1631, "Honduras"},
    {1632, "Croatia"},
    {1633, "Haiti"},
    {1634, "Hungary"},
    {1635, "Canary Islands"},
    {1636, "Indonesia"},
    {1637, "Ireland"},
    {1638, "Israel"},
    {1639, "Isle of Man"},
    {1640, "India"},
    {1641, "British Indian Ocean Territory"},
    {1642, "Iraq"},
    {1643, "Iran"},
    {1644, "Iceland"},
    {1645, "Italy"},
    {1646, "Jersey"},
    {1647, "Jamaica"},
    {1648, "Jordan"},
    {1649, "Japan"},
    {1650, "Kenya"},
    {1651, "Kyrgyzstan"},
    {1652, "Cambodia"},
    {1653, "Kiribati"},
    {1654, "Comoros"},
    {1655, "Saint Kitts and Nevis"},
    {1656, "North Korea"},
    {1657, "South Korea"},
    {1658, "Kuwait"},
    {1659, "Cayman Islands"},
    {1660, "Kazakhstan"},
    {1661, "Laos"},
    {1662, "Lebanon"},
    {1663, "Saint Lucia"},
    {1664, "Liechtenstein"},
    {1665, "Sri Lanka"},
    {1666, "Liberia"},
    {1667, "Lesotho"},
    {1668, "Lithuania"},
    {1669, "Luxembourg"},
    {1670, "Latvia"},
    {1671, "Libya"},
    {1672, "Morocco"},
    {1673, "Monaco"},
    {1674, "Moldova"},
    {1675, "Montenegro"},
    {1676, "Saint Martin"},
    {1677, "Madagascar"},
    {1678, "Marshall Islands"},
    {1679, "North Macedonia"},
    {1680, "Mali"},
    {1681, "Myanmar"},
    {1682, "Mongolia"},
    {1683, "Macau"},
    {1684, "Northern Mariana Islands"},
    {1685, "Martinique"},
    {1686, "Mauritania"},
    {1687, "Montserrat"},
    {1688, "Malta"},
    {1689, "Mauritius"},
    {1690, "Maldives"},
    {1691, "Malawi"},
    {1692, "Mexico"},
    {1693, "Malaysia"},
    {1694, "Mozambique"},
    {1695, "Namibia"},
    {1696, "New Caledonia"},
    {1697, "Niger"},
    {1698, "Norfolk Island"},
    {1699, "Nigeria"},
    {1700, "Nicaragua"},
    {1701, "Netherlands"},
    {1702, "Norway"},
    {1703, "Nepal"},
    {1704, "Nauru"},
    {1705, "Niue"},
    {1706, "New Zealand"},
    {1707, "Oman"},
    {1708, "Panama"},
    {1709, "Pacific Community"},
    {1710, "Peru"},
    {1711, "French Polynesia"},
    {1712, "Papua New Guinea"},
    {1713, "Philippines"},
    {1714, "Pakistan"},
    {1715, "Poland"},
    {1716, "Saint Pierre and Miquelon"},
    {1717, "Pitcairn"},
    {1718, "Puerto Rico"},
    {1719, "State of Palestine"},
    {1720, "Portugal"},
    {1721, "Palau"},
    {1722, "Paraguay"},
    {1723, "Qatar"},
    {1724, "Réunion"},
    {1725, "Romania"},
    {1726, "Serbia"},
    {1727, "Russia"},
    {1728, "Rwanda"},
    {1729, "Saudi Arabia"},
    {1730, "Solomon Islands"},
    {1731, "Seychelles"},
    {1732, "Sudan"},
    {1733, "Sweden"},
    {1734, "Singapore"},
    {1735, "Saint Helena, Ascension and Tristan da Cunha"},
    {1736, "Slovenia"},
    {1737, "Svalbard and Jan Mayen"},
    {1738, "Slovakia"},
    {1739, "Sierra Leone"},
    {1740, "San Marino"},
    {1741, "Senegal"},
    {1742, "Somalia"},
    {1743, "Suriname"},
    {1744, "South Sudan"},
    {1745, "Sao Tome and Principe"},
    {1746, "El Salvador"},
    {1747, "Sint Maarten"},
    {1748, "Syria"},
    {1749, "Eswatini"},
    {1750, "Turks and Caicos Islands"},
    {1751, "Chad"},
    {1752, "French Southern Territories"},
    {1753, "Togo"},
    {1754, "Thailand"},
    {1755, "Tajikistan"},
    {1756, "Tokelau"},
    {1757, "Timor-Leste"},
    {1758, "Turkmenistan"},
    {1759, "Tunisia"},
    {1760, "Tonga"},
    {1761, "Türkiye"},
    {1762, "Trinidad and Tobago"},
    {1763, "Tuvalu"},
    {1764, "Taiwan"},
    {1765, "Tanzania"},
    {1766, "Ukraine"},
    {1767, "Uganda"},
    {1768, "United States Minor Outlying Islands"},
    {1769, "United Nations"},
    {1770, "United States of America"},
    {1771, "Uruguay"},
    {1772, "Uzbekistan"},
    {1773, "Holy See"},
    {1774, "Saint Vincent and the Grenadines"},
    {1775, "Venezuela"},
    {1776, "Virgin Islands (British)"},
    {1777, "Virgin Islands (U.S.)"},
    {1778, "Vietnam"},
    {1779, "Vanuatu"},
    {1780, "Wallis and Futuna"},
    {1781, "Samoa"},
    {1782, "Kosovo"},
    {1783, "Unknown"},
    {1784, "Yemen"},
    {1785, "Mayotte"},
    {1786, "South Africa"},
    {1787, "Zambia"},
    {1788, "Zimbabwe"},
/* END generated country names */

    /* About modal — credits & links */
    {1789, "Additional 2.0 programming by Andrew Roth"},
    {1790, "Third Party Notices"},
    {1791, "Authors"},
    {1792, "Forums"},
    {1793, "In game"},
    {1794, "Ver"},
    {1795, "+AI"},
    {1796, "+Mines"},
    {1797, "No new players"},
    {1798, "Password required"},
    {1799, "Auto-locks on game start"},
    {1800, "Spectate"},
    {1801, "Auto-refresh"},
    {1802, "Lobby"},
    {1803, "In Game"},
    {1814, "Select a server"},
    {1815, "Preview unavailable"},
    {1816, "Click to enlarge"},
    {1817, "({number} AI players)"},
    {1818, "WinBolo.net players:"},
    {1819, "Locked/Full"},
    {1820, "No response"},
    {1821, "rnd"},
    {1822, "Tourn"},
    {1804, "Controller Disconnected"},
    {1805, "Gamepad disconnected. Reconnect it or use the keyboard and mouse."},
    {1806, "Continue with keyboard and mouse"},
    {1807, "Respond in the Players menu"},
    {1808, "Respond in the Players menu"},
    {1809, "Select   B Backspace   LB Shift   RB ?123   Start Done"},
    {1810, "Bksp"},
    {1811, "Shift"},
    {1812, "Space"},
    {1813, "Enter"},
    {1823, "UI Scale"},
    {1824, "Auto"},
    {1825, "Small"},
    {1826, "Medium"},
    {1827, "Large"},
    {1828, "Alliances are disabled in ranked games."},
    {1829, "Enlarge"},
    {2736, "Sign in to join"},
    {1844, "Display & Sound"},
    {1845, "Game/HUD"},
    {1846, "Session"},
    {1906, "Hosting"},
    {1907, "Port"},
    {1908, "Allow Spectators"},
    {4061, "Allow guests from the web client"},
    {4062, "On by default. Players who are not signed in to WinBolo.net can join your Internet games from the web client. WinBolo.net checks this setting when they join."},
    {4311, "Pauses per player"},
    {4312, "How many times each player can pause a game you host. Default 2. The lobby starts with this number and you can change it there. None: players can't pause."},
    {1909, "Max Spectators"},
    {1910, "Map Uploads"},
    {1911, "Off"},
    {1912, "Allow"},
    {1913, "Save to disk"},
    {1914, "Upload Directory"},
    {1915, "Max Files"},
    {1916, "Max Storage (MB)"},
    {1917, "Enable Logging"},
    {1919, "Log Directory"},
    {1920, "Changes apply to the next game you host."},
    {4613, "Greyed-out settings can't be changed while you host this game."},
    {1937, "Send Replays to Players"},
    /* Voice row of the Hosting tab: what the hosted server does with the
     * voice its clients send it. 2123 is the tooltip on the combo. */
    {2119, "Voice Chat"},
    {2120, "On"},
    {2121, "Off"},
    {2122, "Proximity"},
    {2123, "Default On. Off: players can't hear each other's voice chat. Proximity is not built yet and works the same as On."},
    /* Shown to a connected client whose server was started with voice off,
     * where the controls below it reach nothing. */
    {2126, "This server has voice turned off"},
    {1847, "Currently: {string1}"},
    {1848, "Spectators ({number}):"},
    {3438, "{string1}: {string2}, {number} bots running, up to {number2}"},
    {3430, "connected"},
    {3431, "syncing {number}%"},
    {3432, "ready"},
    {3433, "too slow, not used this game"},
    {3434, "Bot Host syncing {number}%"},
    {3435, "uploading recordings {number}%, {number2} of {number3} bots"},
    {3436, "not recording: low disk space"},
    {3437, "merging recordings"},
    {3942, "uploading recordings {number}%, {number2} of {number3} bots, {string1} left"},
    {4715, "Runs its installed {string1}: a different version from the server's."},
    {4716, "Runs its installed {string1}: the server's brain is not installed."},
    {4717, "Can run up to {number} bots at full strength"},
    {4718, "Dynamic ({number})"},
    {4719, "The number of bots changes with the free CPU"},
    {4721, "Keep CPU free"},
    {4722, "Default 25%. Bots are added only while this much CPU is free. Higher: smoother game, fewer bots. Lower: more bots."},
    {4723, "Computers that run this game's bots."},
    {4760, "Total max bots: {number}"},
    {3601, "This computer now runs {number} of the server's bots for this game"},
    {3927, "Run this server's own bot code?"},
    {3928, "This server can send its own bot code to this computer and run some of its bots here. This code is not part of WinBolo. It runs in a sandbox, but the sandbox cannot stop every attack. Click Yes only if you trust this server. If you click No, this computer runs none of the server's bots and you play as usual. You are asked each time you join this server."},
    {3929, "Yes, run its code"},
    {3930, "No"},
    {1866, "[Spectator] {string1}"},
    {1849, "Leave spectating?"},
    {1850, "Lobby"},
    {1851, "Live"},
    {1852, "Game Over"},
    {1853, "WinBolo - Spectating {string1}:{number} Map: {string2}{string3}"},
    {1854, "{player} joined as spectator"},
    {1855, "{player} left spectating"},
    {1856, "[spectator] {number}: {string1}"},
    {1857, "Spectating begins in {number}"},
    {1858, "Connecting..."},
    {1859, "Connection lost"},
    {1860, "Spectating begins now"},
    {1861, "WinBolo - Spectating {string1}:{number}{string3}"},
    {2915, "Leave spectating"},

    /* Menu item to re-open a closed in-game vote widget. */
    {1862, "Show: {string1}"},

    /* Web client — join code / connect error dialogs */
    {1867, "You must be signed in to WinBolo.net to join this game."},
    {1868, "This game is not accepting new players."},
    {1869, "That game link is no longer valid."},
    {1870, "This game is full."},
    {1871, "Could not connect to the server to get a join code."},
    {1872, "Could not connect to the server."},
    {1873, "Could not join the game (the server did not respond, or your invite link has already been used or expired)."},
    {4063, "You are not signed in to WinBolo.net. Sign in, or choose a name and play as a guest."},
    {4064, "Guest name"},
    {4065, "Play as guest"},
    {4066, "That name cannot be used. Choose another."},
    {4067, "That name is taken or reserved. Choose another."},
    {4068, "This game does not allow guests. Sign in to WinBolo.net to join it."},
    {4069, "Guest play is busy right now. Try again shortly."},
    {4070, "Guest names can be at most 32 characters."},
    {4071, "Join cancelled."},

    /* Blocked players: the Settings tab and the players panel's row actions. */
    {4072, "Blocked players"},
    {4073, "You don't see or hear a blocked player's chat, voice or pings in any game. Set one to Allowed to show it again. A WinBolo.net name is matched by account; an unverified name is matched by name only."},
    {4074, "Chat"},
    {4075, "Voice"},
    {4076, "Pings"},
    {4077, "Blocked"},
    {4078, "Allowed"},
    {4079, "Remove"},
    {4080, "WinBolo.net"},
    {4081, "unverified name"},
    {4082, "You have not blocked anyone."},
    {4083, "Add by WinBolo.net name"},
    {4084, "Player name"},
    {4085, "Add"},
    {4086, "That is not a valid player name."},
    {4087, "The list is full. Remove someone to add another."},
    {4088, "Recently played with"},
    {4089, "Players from your games are listed here until you quit, so you can block them after they leave."},
    {4090, "Block"},
    {4091, "Unblock"},
    {4092, "Could not read all of your saved blocked players. When you next change this list, the old file is saved as MuteList.json.bad."},
    {4093, "This player was not signed in to WinBolo.net. Matched by name only, never by a WinBolo.net account with the same name."},
    {4094, "Scores"},
    {4095, "(you)"},
    {4100, "Hide pings"},
    {4101, "Show pings"},
    {4102, "Volume"},
    {4103, "More"},
    {4107, "Allied with you"},
    {4108, "Not allied with you"},
    {4109, "Mute this player's chat, voice and pings in every game"},
    {4110, "Open / press"},
    {4111, "Close row"},
    {4112, "Select for alliance"},
    {4113, "Ping"},
    {4117, "Chat shown — click to mute this player's chat"},
    {4118, "Chat muted — click to unmute this player's chat"},
    {4119, "Block, unblock or report this player"},

    /* Report: the button beside Block, and the reason choice it opens */
    {4600, "Report"},
    {4601, "Open the WinBolo.net report form in your browser, with this player and game filled in"},
    {4602, "Report {player}"},
    {4603, "What is the problem? You can add details in the report form that opens in your browser."},
    {4604, "Chat"},
    {4605, "Voice"},
    {4606, "Name"},
    {4607, "Cheating"},
    {4608, "Other"},
    {4609, "Report form opened in your browser."},
    {4610, "The report form could not be opened. You can report this player at www.winbolo.net/report."},
    {4611, "You can also block this player to mute their chat, voice and pings."},
    {4612, "This player is blocked."},

    /* soundSetup: none of the sound effects could be loaded. */
    {2118, "Error loading sound effects"},

    /* Log viewer Options item: present the round on a game-relative clock. */
    {1921, "Hide Lobby"},

    /* The Settings dialog's Skin tab */
    {1948, "Skin"},
    {1949, "Default"},
    {1950, "Built-in"},
    {1951, "User"},
    {1952, "Workshop"},
    {1953, "Downloading..."},
    {1954, "Open skins folder"},
    {1955, "Browse Workshop"},
    {1956, "Publish to Workshop..."},
    {1957, "Tile detail"},
    {1958, "Classic"},
    {1959, "Match to zoom"},
    {1960, "High detail"},
    {1961, "Animation smoothness"},
    {1962, "Classic"},
    {1963, "Match pixelation"},
    {1964, "Smooth"},
    {1965, "Smooth shells"},
    {1966, "Texture filter"},
    {1967, "Nearest"},
    {1968, "Linear"},
    {1969, "Pixel art"},
    {1970, "This skin has art at one size only, so all three settings show the same tiles."},
    {1971, "Most visible on rotated sprites and smooth sub-pixel motion. It does not change the tiles above, which the interface draws."},
    {1972, "Publish this skin to the Steam Workshop"},
    {1973, "Title"},
    {1974, "Description"},
    {1975, "Update the item this skin came from"},
    {1976, "Publish as a new item"},
    {1977, "Publish"},
    {1978, "Uploading..."},
    {1979, "Published to the Workshop."},
    {1980, "Could not publish. Check that Steam is running, then try again."},
    {1981, "Accept the Workshop legal agreement on the item's page, or nobody else can see the item."},
    {1982, "Open item page"},
    {1983, "Only a skin in your own skins folder can be published. The built-in art, Workshop skins and skins that did not load cannot be."},
    {1984, "This skin has finer art for only some sprites, so Match to zoom shows the same tiles as Classic. High detail uses the finer art where it exists."},
    {1985, "Recommended filter:"},
    {1986, "(recommended)"},
    {2334, "Fog of war style"},
    {2335, "How ground you can't see is drawn. This changes only your own screen, not what the server sends."},
    {2336, "Grey"},
    {2337, "Ground you can't see is shaded grey, so it looks lighter than ground you can see."},
    {2338, "Darker"},
    {2339, "Ground you can't see is darkened. Roads are already black, so a road under fog looks the same as a road you can see."},
    {2340, "Darker with fog edge"},
    {2341, "The default. Darker, plus a faint band along the fogged side of the fog edge on all ground, so the edge also shows on roads, which are black."},
    {2342, "None"},
    {2343, "No shading, so remembered ground looks the same as ground you can see. The server decides which tanks and shells are drawn, not this setting."},
    {2344, "Note: This changes only your own screen. It does not turn off fog of war in the game setup. Tanks and shells still disappear under fog."},

    /* Voice section of the Display/Sound settings tab */
    {2030, "Voice"},
    {2031, "Test microphone"},
    {2032, "Mic gain"},
    {2033, "Input level"},
    {2034, "Enable voice"},
    {2035, "Mode"},
    {2036, "Off"},
    {2037, "Push to talk"},
    {2038, "Open mic"},
    {2039, "Push-to-talk key"},
    {2040, "Transmitting"},
    {2041, "Not transmitting"},
    {2042, "Voice volume"},

    /* Key setup — push to talk binding */
    {2043, "Push to talk"},

    /* Players panel — microphone state icon */
    {2044, "Talking — click to mute"},
    {2045, "Has a microphone — click to mute"},
    {2046, "Their microphone is off — click to mute"},
    {2047, "No microphone — click to mute"},
    {2048, "Muted by you — click to unmute"},
    {2049, "Your microphone — click to mute"},
    {2050, "You have no microphone"},
    {2051, "Your microphone is off — click to unmute"},

    /* Voice settings — tank-label microphone icons */
    {2052, "Show microphone icons over tanks"},
    {4495, "Microphone icons on tanks"},

    /* Voice settings — acoustic echo cancellation */
    {2053, "Echo cancellation"},

    /* Voice settings — microphone test progress */
    {2054, "Recording..."},
    {2055, "Playing back..."},

    /* Voice settings — echo canceller could not be created */
    {2056, "Unavailable on this system"},

    /* Voice settings — the platform cancels echo itself, so Speex does not */
    {2057, "Handled by the system"},

    /* Players menu — open the players panel */
    {2058, "Players Panel"},

    /* Key setup — self-mute binding */
    {2059, "Mute microphone"},

    /* Key setup — pause game binding */
    {4007, "Pause Game"},

    /* WinBolo menu — pause and resume a single player game */
    {4008, "Pause Game"},
    {4009, "Resume Game"},

    /* WinBolo menu — the same item in a network game where the server lets
       players pause */
    {4036, "Pause Game ({number} left)"},
    {4037, "Pause Game (in {number} s)"},
    {4038, "Resume Game (in {number} s)"},

    /* Game view — the note shown while the player has paused a single player
       game, and its button that resumes it */
    {4010, "Paused"},
    {4011, "Resume"},

    /* Game view — the note shown while the server has paused the whole game
       or its AI players, on a player's screen and a spectator's */
    {4012, "Game paused"},
    {4013, "AI players paused"},
    {4030, "Waiting for a player"},

    /* Game view — the same note for a player's pause of a network game */
    {4039, "Game paused by {player}"},
    {4040, "Time left {string1}"},
    {4041, "{player} has {number} pauses left"},
    {4042, "{player} has 1 pause left"},
    {4043, "Game resumes in {number}"},
    {4044, "Resume ({number} s)"},

    /* Voice settings — which microphone and which speakers voice uses */
    {2060, "Microphone"},
    {2061, "Playback device"},
    {2062, "System default"},

    /* Players panel — per-player playback volume slider */
    {2090, "Voice chat volume"},

    /* Players panel — per-player smart-ping mute toggle */
    {2162, "Pings shown — click to hide this player's pings"},
    {2163, "Pings hidden — click to show this player's pings"},

    /* Players panel — label in front of the selection buttons */
    {2164, "Select:"},

    /* Lobby — the local player's voice sub-row */
    {2095, "Your microphone and voice settings"},
    {2096, "Voice is turned off"},

    /* Lobby chat — said once when somebody else is heard and voice is off here */
    {2153, "Someone is using voice chat. Your voice chat is off. Turn it on with the cog beside your name."},

    /* Players panel — a player muted here who is talking anyway */
    {2097, "Muted by you, and talking — click to unmute"},

    /* Sound settings — the three volumes, of which "Voice volume" is 2042 */
    {2100, "Master volume"},
    {2101, "Effects volume"},

    /* Smart ping: newswire lines, slice names, and the key-setup chord
       vocabulary. */
    {2129, "{player}: Ping!"},
    {2130, "{player}: Caution!"},
    {2131, "{player}: Assist me!"},
    {2132, "{player}: Attack!"},
    {2133, "{player}: On my way!"},
    {2134, "{player}: Bot command"},
    {2135, "Ping"},
    {2136, "Caution"},
    {2137, "Assist Me"},
    {2138, "Attack"},
    {2139, "On My Way"},
    {2140, "Bot Command"},
    {2141, "Smart Ping"},
    {2142, "Smart Ping Alternate Keys"},
    {2143, "Press a key or mouse button"},
    {2144, "Ctrl"},
    {2145, "Alt"},
    {2146, "Shift"},
    {2147, "Left Mouse"},
    {2148, "Middle Mouse"},
    {2149, "Right Mouse"},
    {2150, "Mouse 4"},
    {2151, "Mouse 5"},
    {2152, "Smart Ping Alternate Keys 2"},
    {2196, "Scenario"},
    {2197, "Run map scripts when hosting"},
    {2198, "Scenario:"},
    {2199, "Scripts off"},
    {2200, "Reload script"},
    {2201, "That setting is fixed by the map's scenario"},
    {2202, "Too soon; try again in a moment"},
    {2204, "Choose"},
    {2205, "Mods"},
    {2206, "None. The map runs its own scenario, if it has one."},
    {2207, "Getting the list from the server..."},
    {2208, "This server has no mods or scenarios you can add."},
    {2209, "This scenario only works on the {string1} map."},
    {2210, "Up to {number} players"},
    {2211, "{number} bot seats"},
    {2212, "Mod: {string2} (on {string1})"},
    {2216, "Mod Directory"},
    {2217, "unchanged"},
    {2218, "{string1}x faster"},
    {2219, "{string1}x slower"},
    {2220, "{string1}x as many"},
    {2221, "{string1}x fewer"},
    {2222, "twice as many"},
    {2223, "half as many"},
    {2224, "on"},
    {2225, "off"},
    {2226, "Return to main menu"},
    {2227, "Map view"},
    {2228, "Use simplified view when zoomed out"},
    {4496, "Simplified view zoomed out"},
    {2229, "On by default. When zoomed out past 1x, draw each square as one colour, with simple markers for tanks, pillboxes and bases, instead of shrunken sprites."},
    {2230, "Only map overview"},
    {2231, "Off by default. Turn on to use the simplified view only in the Map Overview window; the Full Screen map then shows sprites at every zoom."},
    {2232, "Scenario"},
    {2233, "Save the map first. The script is saved next to the map file."},
    {2234, "Save Script"},
    {2235, "Reload"},
    {2236, "unsaved changes"},
    {2237, "Script loaded"},
    {2238, "No script beside this map yet"},
    {2239, "Script saved"},
    {2240, "The script could not be read"},
    {2241, "The script could not be written"},
    {2242, "The script is larger than 1 MB and was not opened"},
    {2243, "The script on disk was not opened, so it will not be overwritten"},
    {2244, "Script"},
    {2245, "Metadata"},
    {2246, "Lobby"},
    {2247, "Rules"},
    {2248, "Name"},
    {2249, "Description"},
    {2250, "Scenario API version"},
    {2251, "Game type"},
    {2252, "None — the round plays strict tournament"},
    {2253, "Built for this map"},
    {2254, "Untick to make this scenario a mod. A mod runs on any map and has no tags or regions."},
    {2255, "At round start, raise pillbox and base stocks to the limits these rules set"},
    {2256, "Max players"},
    {2257, "0 uses the server's player limit"},
    {2258, "The host can add more teams"},
    {2259, "Team"},
    {2260, "Team number"},
    {2261, "Bots"},
    {2262, "Max bots"},
    {2263, "Fielded"},
    {2264, "Brain"},
    {2265, "Enter a brain name, not a path. The server uses its own brain with this name"},
    {2266, "Init table"},
    {2267, "Key"},
    {2268, "Value"},
    {2269, "Add Pair"},
    {2270, "No room for another pair"},
    {2271, "Add Team"},
    {2272, "Remove Team"},
    {2273, "No room for another team"},
    {2274, "This template has no teams"},
    {2275, "Remove"},
    {2276, "classic"},
    {2277, "No rules set. The scenario uses the classic rules"},
    {2278, "Add Rule"},
    {2279, "Filter"},
    {2280, "No room for another rule"},
    {2281, "Validate"},
    {2282, "Issues"},
    {2283, "No problems found"},
    {2284, "Tags are checked against the map when the round starts, not here"},
    {2285, "More problems were found than this list can show"},
    {2286, "Scenario Calls"},
    {2287, "Pack into Map"},
    {2288, "Save as Mod…"},
    {2289, "Save the map first. A packed scenario is stored in the map file"},
    {2290, "Packed into the map. If a script file is next to the map, a server uses that file instead"},
    {2291, "Mod saved"},
    {2292, "Nothing saved: the script has problems. The Script view lists them"},
    {2293, "Nothing saved: the forms don't match the script's own table"},
    {2294, "Could not save the scenario"},
    {2295, "Script read from the scenario packed into this map"},
    {2296, "The scenario packed into this map could not be read"},
    {2297, "The map's packed scenario was saved unchanged. Use Pack into Map to save changes made in the forms."},
    {2298, "The map was saved, but its packed scenario could not be saved"},
    {2299, "Tags"},
    {2300, "Pillboxes"},
    {2301, "Bases"},
    {2302, "Starts"},
    {2303, "This map has none"},
    {2304, "Add Tag"},
    {2305, "Tag"},
    {2306, "No room for another tag on this one"},
    {2307, "Pill {number} at {number2},{number3}"},
    {2308, "Base {number} at {number2},{number3}"},
    {2309, "Start {number} at {number2},{number3}"},
    {2310, "Regions"},
    {2311, "No regions drawn on this map"},
    {2312, "Name"},
    {2313, "Add Region"},
    {2314, "Set from Selection"},
    {2315, "Select a rectangle on the map with the selection tool first"},
    {2316, "No room for another region"},
    {2317, "X"},
    {2318, "Y"},
    {2319, "W"},
    {2320, "H"},
    {2321, "Regions show on the map while this view is open"},
    {2322, "Save as Mod leaves out {number} tags and {number2} regions, because a mod can run on any map"},
    {2323, "Read the script file next to the map again, including one created after the map was opened. Unsaved edits are lost"},
    {2324, "The script changed after this check, so line numbers may be wrong"},
    {2325, "Team numbers run 1 to {number}"},
    {2326, "Another team in this template has this number"},
    {2327, "Score"},
    {2328, "Rules"},
    {2330, "Rule"},
    {2331, "Classic"},
    {2332, "Scenario"},
    {2333, "Change"},
    {2345, "The longest gunsight range."},
    {2346, "Speed a tank gains each tick while the accelerate key is held."},
    {2347, "Speed a tank loses each tick while it is above the terrain's speed limit."},
    {2348, "Speed a tank loses each tick while the slow key is held."},
    {2349, "Speed a tank loses each tick when auto-slowdown is on and no key is held."},
    {2350, "Speed a tank needs before it moves one step."},
    {2351, "The fastest a tank may drive on a road."},
    {2352, "The fastest a tank may drive on grass."},
    {2353, "The fastest a tank may drive through forest."},
    {2354, "The fastest a tank may drive through a river, and the speed at or below which it wades."},
    {2355, "The fastest a tank may drive through swamp."},
    {2356, "The fastest a tank may drive through a crater."},
    {2357, "The fastest a tank may drive over rubble."},
    {2358, "The fastest a boat carries a tank, and the speed it leaves the boat with."},
    {2359, "The fastest a tank may drive on deep sea."},
    {2360, "The fastest a tank may drive over a base it is allowed onto."},
    {2361, "How fast a tank turns on a road."},
    {2362, "How fast a tank turns on grass."},
    {2363, "How fast a tank turns in forest."},
    {2364, "How fast a tank turns in a river."},
    {2365, "How fast a tank turns in swamp."},
    {2366, "How fast a tank turns in a crater."},
    {2367, "How fast a tank turns on rubble."},
    {2368, "How fast a tank turns while it is on a boat."},
    {2369, "How fast a tank turns on deep sea."},
    {2370, "How fast a tank turns on a base it is allowed onto."},
    {2371, "Ticks a shell flies for each unit of gunsight range."},
    {2372, "How far a shell travels each tick."},
    {2373, "How far ahead of the tank a shell starts, counted in ticks of its own travel."},
    {2374, "Ticks the builder spends at the square doing a job."},
    {2375, "Trees the builder spends to lay a road."},
    {2376, "Trees the builder spends to put up a wall."},
    {2377, "Trees the builder spends to repair a damaged wall."},
    {2378, "Trees one unit of pillbox repair costs."},
    {2379, "Trees the builder spends to build a boat."},
    {2380, "Trees the builder spends to place a pillbox the tank is carrying."},
    {2381, "Mines the builder spends to lay a mine."},
    {2382, "Units of pillbox repair the builder carries in one trip."},
    {2383, "Trees the builder brings back from one square of forest."},
    {2384, "How far the builder travels each tick while he parachutes in."},
    {2385, "The most armour a pillbox holds, and what a newly built one starts with."},
    {2386, "Ticks between shots from a pillbox nobody has hit."},
    {2387, "The fewest ticks between shots a pillbox can reach after being angered."},
    {2388, "Ticks a pillbox waits after being angered before its time between shots goes back up by one tick."},
    {2389, "Armour a pillbox gains from one unit of repair."},
    {2390, "How far away a pillbox can target a tank."},
    {2391, "The most armour a base holds."},
    {2392, "The most shells a base holds."},
    {2393, "The most mines a base holds."},
    {2394, "The armour at or below which a tank captures a base by driving onto it."},
    {2395, "The armour a base has to be above before an enemy shell can hit it."},
    {2396, "Armour a base never gives out."},
    {2397, "Shells a base never gives out."},
    {2398, "Mines a base never gives out."},
    {2399, "Armour a tank gets from a base at each refuel."},
    {2400, "Shells a tank gets from a base at each refuel."},
    {2401, "Mines a tank gets from a base at each refuel."},
    {2402, "Ticks between one armour refuel from a base and the next."},
    {2403, "Ticks between one shell refuel from a base and the next."},
    {2404, "Ticks between one mine refuel from a base and the next."},
    {2405, "Ticks between a base adding one armour, one shell and one mine to its own stock."},
    {2406, "Shell hits a wall takes before it turns to rubble."},
    {2407, "Shell hits rubble takes before it turns to river."},
    {2408, "Shell hits grass takes before it turns to swamp."},
    {2409, "Shell hits swamp takes before it turns to river."},
    {2410, "Ticks between a mine being set off and it exploding."},
    {2411, "Shells and mines a dying tank has to be carrying to make a big explosion."},
    {2412, "Ticks before the best square found so far grows its tree."},
    {2413, "Ticks before the first tree of a round grows."},
    {2414, "What forest counts for in a square's tree growing score."},
    {2415, "What grass counts for in a square's tree growing score."},
    {2416, "What a river counts for in a square's tree growing score."},
    {2417, "What a boat counts for in a square's tree growing score."},
    {2418, "What deep sea counts for in a square's tree growing score."},
    {2419, "What swamp counts for in a square's tree growing score."},
    {2420, "What rubble counts for in a square's tree growing score."},
    {2421, "What a wall counts for in a square's tree growing score."},
    {2422, "What a damaged wall counts for in a square's tree growing score."},
    {2423, "What a crater counts for in a square's tree growing score."},
    {2424, "What a road counts for in a square's tree growing score; a pill or base square counts the same."},
    {2425, "What a laid mine adds to a square's tree growing score, on top of the terrain under it."},
    {2426, "{string1} to {string2}"},
    {2427, "{string1} and up"},
    {2428, "{string1}, at most {string2}"},
    {2429, "Add"},
    {2430, "range"},
    {2431, "Select a rule to see what it does"},
    {2622, "Overridden by {string1}, which sets {string2}"},
    {2623, "What this mod implements:"},
    {2624, "Mods/Scenario is turned off on this server, so this script's rules do not apply."},
    {2625, "What this scenario implements:"},
    {2626, "Method"},
    {2627, "Type"},
    {2628, "High-level overview"},
    {2629, "Event"},
    {2630, "Query"},
    {2631, "Trigger"},
    {2632, "New value"},
    {2633, "This server runs scenario scripts with the full Lua library and no limits."},
    {2681, "{string1} \xC2\xB7 1 mod"},
    {2682, "{string1} \xC2\xB7 {number} mods"},
    {2683, "Scripts"},
    {2684, "map"},
    {2685, "server"},
    {2686, "tick {number}: {string1} \xE2\x86\x92 {string2}"},
    {2687, "Scores"},
    {2688, "Slot {number}"},
    {2689, "{string1}{string2}{string3}"},
    {2690, "[{player}] {string1}{string2}{string3}"},
    {2691, "declared regions"},
    /* The bot docs dialog while the server's copy of the brain's
       commands.txt is still arriving, and when it never came. */
    {2692, "Getting the commands from the server..."},
    {2693, "Could not get these commands from the server. Close this window and open it again to retry."},
    {2435, "Runs once before the round's first tick, after the scenario's rules are applied. Use it to set up the map."},
    {2436, "Runs on the round's first tick, once the tanks exist and the player list is final."},
    {2437, "Runs every frame, 50 times a second; the tick number it gets goes up by 2 each time."},
    {2438, "The round has just ended, for any reason."},
    {2439, "A lobby seat changed."},
    {2440, "A player joined the game."},
    {2441, "A player left the game."},
    {2442, "A seat moved to another team."},
    {2443, "A player said something."},
    {2444, "A seat put a smart ping on the map, including a ping from a seated bot."},
    {2445, "A seat's tank spawned, the first time or on a respawn."},
    {2446, "A tank was destroyed; the victim is the subject and the killer is what happened to it."},
    {2447, "A builder was killed; the square is where he died, before the respawn moves him."},
    {2448, "A builder finished his flight back and landed on a square."},
    {2449, "A base changed hands."},
    {2450, "A base became neutral. Only a script clearing the base does this; an owner leaving does not."},
    {2451, "A pillbox's owner changed, including to no owner."},
    {2452, "A carried pillbox was put on the map, by a builder placing it or by a destroyed tank dropping it."},
    {2453, "A pillbox was taken off the map into a tank."},
    {2454, "A pillbox was destroyed."},
    {2455, "A builder finished a job on a square; a pill job here is always a repair."},
    {2456, "A mine was laid on a square."},
    {2457, "A mine exploded on a square."},
    {2458, "A tank moved into a named region."},
    {2459, "A tank moved out of a named region, or lost its place on the map."},
    {2460, "Whether a seat may be on a team no other seat is on."},
    {2461, "Whether the round may end on one side owning every base."},
    {2462, "Whether a dead tank may respawn; called on the last tick of its wait."},
    {2463, "Whether a builder order may go ahead, as the player gave it."},
    {2464, "Whether a seat may take a pillbox or a base."},
    {2465, "Whether a newswire line is shown; the event happens either way."},
    {2466, "Whether a tank, a builder or a pillbox may be destroyed."},
    {2467, "Which start a seat uses; called at a spawn, a respawn or a teleport that names no start."},
    {2468, "What a spawning tank gets, unless the op that spawned it named a loadout."},
    {2469, "What a hit on a tank is worth; called on every hit."},
    {2470, "Functions"},
    {2471, "Go to"},
    {2472, "in this script, line {number}"},
    {2473, "returns {string1}"},
    {2474, "Go to a definition"},
    {2475, "This script defines none of them yet."},
    {2476, "{string1}  line {number}"},
    {2477, "defined with a colon, so self is the first argument and the other arguments move one place"},
    {2478, "defined {number} times; only the last one runs"},
    {2479, "out of range —"},
    {2480, "Triggers"},
    {2481, "No triggers. Only the script runs"},
    {2482, "Runs on"},
    {2483, "{number} tests, {number2} actions"},
    {2484, "Add Trigger"},
    {2485, "No room for another trigger"},
    {2486, "How far off its centre a mine still hurts, in world units."},
    {2487, "When a mine would do more damage than the tank's armour left, the damage is cut by 1/this number. A bigger number is harsher."},
    {2488, "Shells a tank in a river loses each time."},
    {2489, "Mines a tank in a river loses each time."},
    {2490, "Distance beyond which a tank in trees can't be seen."},
    {2491, "How close a shell must come to a tank to hit it."},
    {2492, "How close two tanks come before they push each other apart."},
    {2493, "If two tanks are further apart than this left to right, a push moves them left or right; otherwise up or down."},
    {2494, "How far one push moves a tank."},
    {2495, "The most pushes tried in a tick."},
    {2496, "A bump shrinks by 1/2 to the power of this number each tick, so a bigger number fades more slowly."},
    {2497, "How close a tank's centre must be to a pillbox to pick it up."},
    {2498, "How far from the bank a tank on a boat is kept."},
    {2499, "World units a knocked tank slides."},
    {2500, "How a tank comes off a wall it hits: 0 slides along it, 1 glides free."},
    {2501, "The fastest the builder may walk on a road."},
    {2502, "The fastest the builder may walk on grass."},
    {2503, "The fastest the builder may walk through forest."},
    {2504, "The fastest the builder may walk through a river."},
    {2505, "The fastest the builder may walk through swamp."},
    {2506, "The fastest the builder may walk through a crater."},
    {2507, "The fastest the builder may walk over rubble."},
    {2508, "The fastest the builder may walk over a boat."},
    {2509, "The fastest the builder may walk on deep sea."},
    {2510, "The fastest the builder may walk over a base."},
    {2511, "How near his goal the builder has to be to count as arrived."},
    {2512, "How near the tank the builder has to be to count as back."},
    {2513, "Removed, does nothing."},
    {2514, "How far out the builder steps to board a boat."},
    {2515, "How far the builder steps coming back off a boat."},
    {2516, "Armour one shell takes off a pillbox."},
    {2517, "What a pillbox's time between shots is divided by each time it is angered, down to pill_attack_min_ticks."},
    {2518, "How far the shell a pillbox fires flies."},
    {2519, "How near a base has to be for shooting it to anger a pillbox."},
    {2520, "How many tries a pillbox makes to aim ahead of a moving tank."},
    {2521, "How near a base has to be before its stock can be read."},
    {2522, "How near a player's tank has to be to an enemy base before the server sends that base's real armour."},
    {2523, "Damage a dying tank's explosion does to a pillbox."},
    {2524, "How long the wreck of a tank travels."},
    {2525, "World units a wreck moves each step."},
    {2526, "Ticks between a wreck's steps."},
    {2527, "Half the width of a wreck's collision box."},
    {2528, "Half the height of a wreck's collision box."},
    {2529, "How near a tank counts as too near to spawn."},
    {2530, "How near a pillbox counts as too near to spawn."},
    {2531, "How near a base counts as too near to spawn."},
    {2532, "How far a scattered spawn has to be from any other live tank."},
    {2533, "How far out the search for a scattered spawn goes."},
    {2534, "The share of bases still neutral below which a player's own base is preferred."},
    {2535, "How near a sound has to be to be played as a near one, in map squares."},
    {2536, "How far away a sound can be heard, in map squares."},
    {2537, "How long water takes to flood a square."},
    {2538, "What the weighted draw for tree growth starts and resets from."},
    {2539, "Ticks a tank waits between shots."},
    {2540, "The most shells a tank can hold."},
    {2541, "The most mines a tank can hold."},
    {2542, "The most trees a tank can hold."},
    {2543, "The most armour a tank can hold, and its armour when it respawns."},
    {2544, "Ticks before a destroyed tank respawns."},
    {2545, "Ticks a tank can stay in a river before it loses shells and mines."},
    {2546, "Armour a shell takes off the tank or base it hits."},
    {2547, "Armour a mine takes off the tank that sets it off."},
    {2548, "Ticks a tank stays visible in the trees after firing."},
    {2549, "The shortest gunsight range."},
    {2550, "Tests"},
    {2551, "No tests, so this trigger runs every time its hook runs"},
    {2552, "Add Test"},
    {2553, "No room for another test"},
    {2554, "This hook has no fields to test"},
    {2555, "Field"},
    {2556, "Is"},
    {2557, "Value"},
    {2558, "Use the value from the event"},
    {2559, "Nothing on this map is tagged yet"},
    {2560, "No regions named yet"},
    {2561, "No teams are set in the Lobby view"},
    {2562, "Actions"},
    {2563, "No actions, so this trigger does nothing"},
    {2564, "Add Action"},
    {2565, "No room for another action"},
    {2566, "Do"},
    {2567, "Add argument"},
    {2568, "Remove argument"},
    {2569, "Function"},
    {2570, "Runs a function this script defines"},
    {2571, "This script defines no functions yet"},
    {2572, "Number"},
    {2573, "Text"},
    {2574, "Only one argument in an action can hold long text, and another argument already does"},
    {2575, "How near a tank has to be for pillboxes to use the old pill-massage aiming instead of the normal aiming. 0 turns it off; 384 is a square and a half. Not used while pill_aim_mac is on."},
    {2576, "Which tank headings get the old pill-massage aiming: the largest absolute cosine between the tank's heading and the line to the pillbox. 1 includes every heading; 0 includes only a tank moving exactly sideways. Not used when pill_massage_range is 0 or pill_aim_mac is on."},
    {2577, "defined as a local, so it is never called"},
    {2578, "defined on a table other than scenario, so it is never called"},
    {2579, "What it may decide"},
    {2580, "Scenario — can end the round and set the winner"},
    {2581, "Mod — changes how the game plays, not who wins"},
    {2582, "A mod can't set the game type, change the clock, keep its own score or end the round, so those options are not shown while this is set to Mod. Built for this map, below, is a separate setting: it says which map the file was written for."},
    {2583, "The server sets the game type for a mod"},
    {2584, "{string1} is not available while this file is set to Mod, because it decides how the round ends."},
    {2585, "Server Settings"},
    {2586, "Mods:"},
    {2587, "none"},
    {2588, "{number} active:"},
    {2589, "Filter by name"},
    {2590, "Nothing here matches that name."},
    {2591, "Details"},
    {2592, "About {string1}"},
    {2593, "This server offers"},
    {2594, "This round runs"},
    {2595, "Add to this round"},
    {2596, "Remove from this round"},
    {2597, "Load earlier"},
    {2598, "Load later"},
    {2599, "To change scenario, choose a different map"},
    {2600, "Already in this round"},
    {2601, "Nothing added. The map plays as it is."},
    {2602, "Replaces {string1}. A round can run only one scenario"},
    {2603, "This round has the most scripts it can run."},
    {2604, "Mod"},
    {2605, "Scenario"},
    {2606, "All"},
    {2607, "Only mods"},
    {2608, "Only scenarios"},
    {2609, "Mods/Scenario Enabled"},
    {2610, "Add, remove and order the scenario and mods"},
    {2611, "Load and run order: higher in the list has priority."},
    {2612, "Every mod and scenario on this server is already in this round."},
    {2613, "({number})"},
    {2614, "These mods run this round, in this order:"},
    {2615, "Mods/Scenario Enabled is off. These are chosen for this round but will not run:"},
    {2616, "No mods are loaded for this round."},
    {2617, "(switched off, will not run)"},
    {2618, "Scenario Panel"},
    {2634, "Scripts from Players"},
    {2635, "Allow this session"},
    {2636, "Allow and keep"},
    {2637, "Script Upload Directory"},
    {2638, "server"},
    {2639, "uploaded"},
    {2640, "on this computer"},
    {2641, "Send to server"},
    {2642, "Only the host or an admin can send scripts."},
    {2643, "This server doesn't accept scripts."},
    {2644, "The server already has a script with this name."},
    {2645, "The server could not save the file."},
    {2646, "The package's manifest could not be read."},
    {2647, "The script could not be loaded: error on line {number}."},
    {2648, "The script has no scenario table."},
    {2649, "The script needs API version {number}; this server has API version {number2}."},
    {2650, "The script has a kind this server does not support."},
    {2651, "The script is bound to a map. Send the map instead."},
    {2652, "Let players copy this server's scripts"},
    {4497, "Players may copy scripts"},
    {2653, "Players can save a copy of this server's mods and scenarios to their own Mods folder."},
    {2654, "Save a copy to your Mods folder"},
    {2655, "Spectators can't copy scripts."},
    {2656, "This server doesn't share its scripts."},
    {2657, "A copy is already being downloaded."},
    {2658, "Your Mods folder already has a file with this name."},
    {2659, "The server no longer has this file."},
    {2660, "This file is too large to copy."},
    {2661, "Could not get the file from the server. Try again."},
    {2662, "The copy could not be saved to your Mods folder."},
    {2663, "Settings:"},
    {2664, "Only the host can change these."},
    {2665, "This server cannot change script settings, so the defaults apply."},
    {2666, "{number} (default)"},
    {2667, "Workshop item #{string1}, published by {string2}"},
    {2668, "Workshop"},
    {2669, "Subscribed"},
    {2670, "Publish"},
    {2671, "Installed"},
    {2672, "Open in Workshop"},
    {2673, "Update"},
    {2674, "Map"},
    {2675, "Item #{string1}"},
    {2676, "You are not subscribed to any mods, scenarios or maps."},
    {2677, "Nothing to publish yet. Put a mod or scenario in your Mods folder, or pack a scenario into a map."},
    {2678, "Publish this mod or scenario to the Steam Workshop"},
    {2679, "Update the item this file came from"},
    {2680, "Workshop"},
    {2694, "Positional sound"},
    {2695, "Sounds play from the side of the screen they happen on."},
    {2696, "Not usable"},
    {2697, "Whether one player may ally with another."},
    {2698, "The most pillbox shells that can be in the air at one tank. A pillbox whose nearest target already has this many coming does not fire, and reloads. Only used while pill_shell_cap is on."},
    {2699, "Whether to limit the pillbox shells in the air at one tank to pill_max_shells_at_tank. Off: every pillbox fires at its nearest target however many shells are already on the way."},
    {2700, "How pill_base_defend_range is measured. 0 is a square, taken on each axis with its edge included, the WinBolo rule. 1 is a circle, taken as a radius with its edge left out, the Mac Bolo rule."},
    {2701, "No reply from the server. Try the upload again."},
    {2702, "Extra push step at zero armour, added to tank_slide_step in proportion to the armour missing before the hit. Only read while tank_slide_mac is on."},
    {2703, "Whether a shell hit pushes a tank the Mac Bolo way. On, the push grows as armour falls, by tank_slide_armour_bonus, and tank_slide_step and tank_bump_decay_shift are read per 40 ms, in a slide that moves every tick. Off is the WinBolo push, the same at every armour level."},
    {2704, "A tank took a shell or a mine, with the armour it actually lost."},
    {2705, "Whether a shell may hit the tank or pillbox it has reached."},
    {2706, "What a hit on a pillbox is worth; called on every shell and explosion that hits it."},
    {2707, "On"},
    {2708, "Off"},
    {2709, "On (default)"},
    {2710, "Off (default)"},
    {2711, "Whether pillboxes use Mac Bolo aiming: they aim far ahead of a moving, unblocked tank within about one square, and do not aim ahead of a stopped or blocked tank. Overrides pill_massage_range, pill_massage_cosine and pill_aim_iterations."},
    {2712, "Whether tanks use Mac Bolo's direction-dependent sprite boxes and pixel nudges against walls, live pills and hostile bases. Allows closer passes beside a pill for pill massage."},
    {2713, "Mods"},
    {2714, "+{number} mods"},
    {2715, "Scenarios only"},
    {2716, "Show only maps that include a scenario script"},
    {2717, "No maps with a scenario here"},
    {2718, "Scenarios only does not work with a server-wide search: the search results do not show which maps have a scenario."},
    {2719, "List"},
    {2720, "Grid"},
    {2721, "List view"},
    {2722, "Grid view"},
    {2723, "Search..."},
    {2724, "Clear search"},
    {2725, "Search subfolders"},
    {2726, "Created at"},
    {2727, "Show each file's modification time in a second column"},
    {2728, "Name"},
    {2729, "Created"},
    {2730, "Remove the star"},
    {2731, "Star to keep at the top of the list"},
    {2732, "Restore default size (Esc)"},
    {2733, "Maximize"},
    {2734, "Loading preview..."},
    {2738, "Needs bots allowed: this script adds bots"},
    {2740, "Info Overlay"},
    {2741, "Pop out"},
    {2742, "Pop in"},
    {2743, "Close {string1}?"},
    {2744, "Turn it back on from {string1} > {string2}."},
    {2750, "Licence"},
    {2751, "Free software under the GNU GPL v3 or later. No warranty."},
    {2752, "File not found."},
    {2753, "Setting"},
    {2754, "Value"},
    {2755, "Rules:"},
    {2757, "Voice now goes to everyone in the game"},
    {2758, "Voice now goes to your allies only"},
    {2759, "{string1} (default)"},
    {2760, "Whether a tank with no boat can drive on deep sea without drowning. Off: deep sea drowns a tank with no boat, as in the classic game. A tank on deep sea with no boat when this is turned off drowns on the next tick."},
    {2761, "This scenario comes with the map. To remove it, choose a different map."},
    {2763, "Server name"},
    {2764, "The game finder shows this name instead of your address. Up to 32 letters (fewer with accented letters or other scripts). Leave it empty to show your address."},
    {2765, "Description"},
    {2766, "The game finder shows this when a player hovers over or selects your game. Up to 200 letters (fewer with accented letters or other scripts)."},
    {2798, "Spectator Delay (seconds)"},
    {2799, "Default 30. Spectators see the game this many seconds late, so they can't tell players where everyone is. 0 shows it live. Up to 600."},
    {2767, "Address"},
    {2768, "The server always runs this script. It cannot be removed."},
    {2769, "The server always runs the scenario that is in this round"},
    {2770, "The server sets this list. It cannot be changed."},
    {2771, "by {string1} · updated {string2}"},
    {2772, "unknown"},
    {2773, "The server's operator sets this value. It can't be changed here."},
    {2774, "Who a tank's death is credited to; called at every death. A drowning is credited to the victim unless a script names the tank that sank it."},
    {2811, "the build buttons"},
    {3400, "the forward button"},
    {3401, "the back button"},
    {3402, "the left button"},
    {3403, "the right button"},
    {3404, "the fire button"},
    {3405, "the mine button"},
    {3406, "the scroll up button"},
    {3407, "the scroll down button"},
    {3408, "the scroll left button"},
    {3409, "the scroll right button"},
    {3410, "the accept button"},
    {3411, "the build cursor button"},
    {3412, "the build button"},
    {3413, "the next tool button"},
    {3414, "the range up button"},
    {3415, "the range down button"},
    {3416, "the fire button"},
    {3417, "the + button"},
    {3418, "the - button"},
    {3419, "Preview clip: plays the clip here and makes no file"},
    {3420, "Stop the preview"},
    {3421, "Save clip: makes the GIF file"},
    {3422, "Cancel: leave recording mode and make no GIF"},
    {3423, "The GIF, with 10 seconds of the game before it and after it.\nDrag an end of the bright part to make the GIF longer or shorter.\nDrag the grip in its middle to move the GIF to an earlier or a later time.\nClick or drag anywhere else to go to that time. The GIF stays where it is."},
    {3424, "Make a GIF"},
    {3425, "Drag to move the GIF earlier or later without changing its length"},
    {3426, "This game"},
    {3427, "Earlier games"},
    {3428, "Whether a builder on a dead pillbox's square moves at the speed of the terrain under it. Off is the default, as in Mac Bolo: the square is as fast as road whatever the pillbox stands on, and a builder can walk onto it even on water. On, as in WinBolo 2.1, a dead pillbox on swamp, crater, rubble or forest is slow to reach, and one on water stops him unless it is the square he is going to."},
#ifdef WINBOLO_HEIGHTS
    {3955, "How much speed a slope costs. A tank or a builder loses this percent of its speed for each unit the ground rises over the next square, down to a quarter of its speed, and gains half as much going downhill, up to a quarter more. A wall is 8 units tall. 0 is the default, where the height of the ground changes nothing."},
    {3956, "The tallest step a tank or a builder can cross. Where the ground of two neighbouring squares differs by more than this many units, neither can cross between them, as if a wall stood there. A wall is 8 units tall. 0 is the default, where no step blocks anything."},
    {3957, "Whether the ground hides what is behind it. Off is the default: the height of the ground has no say in what a player sees. On, a square is hidden when higher ground stands between it and the player, so a ridge hides the far side of itself, and a player on high ground sees over buildings and pillboxes lower down. It works with the lobby's line of sight setting on or off. On a flat map it changes nothing."},
#endif
    {3490, "Measuring this computer's speed. Bots can be added in a moment."},
    {3491, "This computer can run {number} of these bots at full strength."},
    {3492, "The server is measuring its speed. Bots can be added in a moment."},
    {3493, "The server can run {number} of these bots at full strength."},
    {3429, "This server can be reached over IPv6 only, at [{string1}]:{number}. No port forwarding is needed for IPv6. Players without IPv6 cannot join."},
    {3478, "The area of open ground round an explosion that kills a builder. 0, \"Half-square circle\", is the old WinBolo rule: a circle of radius 128, half a square, edge included. 1, \"Mac Bolo box\", is the Mac Bolo rule: a box that reaches under 128 from the explosion on each axis, so it reaches further on a diagonal. 2, \"Mac Bolo equivalent area circle\", is the default: a circle of radius 144, about the same area as the box. An explosion on a building, a half building, a pillbox or a base still kills only a builder on that square. Every shape also stops at pill_range: a builder further than pill_range from the explosion is safe."},
    {3945, "A player named {player} left this game {string1} seconds ago. Rejoin as that player?\n\nYou rejoin on the same team, and the pillboxes and bases you owned that are still neutral are yours again."},
    {3946, "Join as new"},
    {3960, "LIVES"},
    {3961, "DIES"},
    {3962, "HOST REFUSED"},
    {3963, "NOT TESTED"},
    {3964, "{string1} {number} > {number2}"},
    {3965, "{string1} {number} <= {number2}"},
    {3966, "{string1} {number} >= {number2}"},
    {3967, "{string1} {number} < {number2}"},
    {3968, "{string1} off square"},
    {3969, "{string1} on square"},
    {3970, "(rewind {number})"},
    {3971, "estimate"},
    /* The lag view's notice that the view moved back in forward play. */
    {3972, "View moved back {number} ms"},
    {3973, "View moved back {number} ms: {string1}'s lag {number2} -> {number3} ms behind (round trip {number4} -> {string2} ms)"},
    {3974, "Recording snapshot: game time moved {number} ms in {number2} ms of playback (tick {number3} to {number4})"},
    {3990, "Server overrun: tick {number} took {number2} ms ("},
    {3991, "network in {number}"},
    {3992, "lock wait {number}"},
    {3993, "bots {number}"},
    {3994, "sim {number}"},
    {3995, "scenario {number}"},
    {3996, "recording {number}"},
    {3997, "network out {number}"},
    {3998, "other {number}"},
    {3999, "; started late, {number} ms after the frame before ({number2} ms between them)"},
    {4000, "Hide overruns under 30 ms"},
    {4001, "Server overruns"},
    {4002, ", "},
    {4003, ")"},
    /* The Log Viewer's lines for a pause of the AI players or of the game
       that began (log_Pause) or ended (log_Resume). */
    {4014, "Game paused by {player}"},
    {4015, "AI players paused by {player}"},
    {4016, "Game paused from the server console"},
    {4017, "AI players paused from the server console"},
    {4018, "Game paused: waiting for a player"},
    {4019, "Game paused (single player)"},
    {4020, "Game paused"},
    {4021, "AI players paused"},
    {4022, "Game resumed by {player} after {string1}"},
    {4023, "AI players resumed by {player} after {string1}"},
    {4024, "Game resumed from the server console after {string1}"},
    {4025, "AI players resumed from the server console after {string1}"},
    {4026, "Game resumed after {string1}: a player joined"},
    {4027, "Game resumed after {string1} (single player)"},
    {4028, "Game resumed after {string1}"},
    {4029, "AI players resumed after {string1}"},
    {4034, "Game resumed after {string1} (pause time limit)"},
    {4035, "Game resumed after {string1} (the player who paused left)"},
    {4004, "Whether pillboxes start the game at the fire rate the map file gives them. Off is the default: every pillbox starts at the normal rate, pill_attack_ticks. On, a pillbox the map starts heated fires faster than normal at the start of the game and cools down from there. The lobby's Pillboxes start heated option does the same for one game."},
    {4005, "Pillboxes start heated"},
    {4006, "Some pillboxes on this map start heated: they fire faster until they cool down. Ticked, they start heated. Unticked, every pillbox starts at its normal rate."},
    /* Lobby — the Pauses per player setting, also shown by the Log Viewer */
    {4031, "Pauses per player"},
    {4032, "None"},
    {4033, "How many times each player may pause the game for everyone in one game. None means players cannot pause it."},
    {4438, "Show the map in 3D"},
    {4439, "Show the flat map"},
    {4345, "Drag to turn the model; click to stop or start the turning"},
    {4346, "This skin has no 3D models or colours of its own: the 3D view keeps its own look."},
    {4615, "2D"},
    {4616, "3D"},
    {4617, "2D + 3D"},
    {4342, "Reset"},
    {4343, "Show the whole map again. Right-drag to turn and tilt, drag to move, wheel to zoom"},
    {4344, "The 3D map needs the GPU renderer, which WinBolo was started without."},
    {4356, "The 3D view cannot be drawn with this graphics driver."},
    {4805, "Flags on tanks"},
    {4806, "On by default: each tank flies its player's country flag on its aerial, or the bot chip for a bot. Off, or when a player's country is unknown, the tank flies a pennant in its team colour."},
    {4353, "Wind in the trees and grass"},
    {4354, "On by default: trees, grass, reeds and flowers sway in the wind. Off: they stay still. Flags move either way. Quality settings do not change it. Also applies in the Log Viewer."},
    {4355, "Skin"},
    {4807, "3D Renderer"},
    {4808, "View"},
    {4809, "Camera"},
    {4810, "Markers"},
    {4811, "Sky and effects"},
    {4812, "Benchmark"},
    {4059, "Draws the same 3D scene of {string1} once for each combination you tick and measures the frame rate. Your skin, quality and VSync settings are restored afterwards."},
    {4357, "Resolution"},
    {4358, "Skin"},
    {4359, "Quality"},
    {4360, "Window ({string1})"},
    {4361, "Low"},
    {4362, "Medium"},
    {4363, "High"},
    {4364, "Ultra"},
    {4365, "Quick (about 10 s each)"},
    {4366, "Full (about 25 s each)"},
    {4367, "1 run, about {string1}"},
    {4368, "{number} runs, about {string1}"},
    {4369, "1 minute"},
    {4370, "{number} minutes"},
    {4371, "Run"},
    {4372, "Not while a game is in progress."},
    {4627, "Only available in Settings on the main menu."},
    {4373, "The 3D view is not available on this computer."},
    {4374, "Turn the 3D view on and restart WinBolo to run it."},
    {4375, "Tick at least one box in each group."},
    {4376, "Too many runs: no more than {number} at a time."},
    {4377, "Run {number} of {number2}: {number3}x{number4}, {string1}, {string2} \xe2\x80\x94 {string3}"},
    {4378, "{number} s left"},
    {4379, "getting ready"},
    {4380, "Esc / B to stop"},
    {4381, "Average fps"},
    {4382, "1% low fps"},
    {4383, "Min fps"},
    {4384, "Max fps"},
    {4385, "Median ms"},
    {4386, "CPU ms"},
    {4387, "Wait ms"},
    {4388, "Triangles"},
    {4389, "Draws"},
    {4390, "Ready s"},
    {4391, "Error"},
    {4392, "Frame rates use the time between finished frames, with VSync off, over the measured part of each run (not the warm-up). Average fps: frames drawn over that time. Min and Max fps: the single slowest and fastest frame, so one stray frame sets them. 1% low: the average of the slowest 1% of frames, which one stray frame moves much less. CPU ms: the 3D view's CPU time per frame. Wait ms: time each frame waited to be shown; this is not GPU time, which cannot be measured here. Ready s: time to load the run's skin, quality and scene. VRAM MB: the most video memory the 3D view requested during the run, by its own count, as shown in the Video memory (3D view) row of the System Info window; the driver uses more than this."},
    {4393, "Copy"},
    {4394, "Save"},
    {4395, "Copied to the clipboard."},
    {4396, "Saved to:"},
    {4397, "The results could not be saved."},
    {4398, "Stopped after {number} of {number2} runs."},
    {4399, "WinBolo 3D benchmark"},
    {4400, "GPU"},
    {4401, "OS"},
    {4402, "Build"},
    {4403, "Scene"},
    {4404, "Length"},
    {4405, "Date"},
    {4406, "{string1}, static scene (no shells or explosions)"},
    {4407, "{string1}: {string2} s warm-up, {number} s measured"},
    {4408, "stopped"},
    {4409, "the skin could not be opened"},
    {4410, "the scene's map could not be read"},
    {4411, "the 3D view could not be made"},
    {4412, "not ready in time"},
    {4413, "the 3D view stopped drawing"},
    {4414, "Window"},
    {4415, "Show WinBolo"},
    {4416, "Windowed"},
    {4417, "Full screen"},
    {4418, "Full screen at a chosen resolution"},
    {4419, "Takes effect when you press Apply, and is saved for next time. Alt+Enter and the Full Screen menu items switch between windowed and the full screen mode chosen here; in a game, full screen shows the full screen map."},
    {4420, "Resolution"},
    {4421, " (desktop)"},
    {4422, "Apply"},
    {4423, "WinBolo runs in a window you can move and size."},
    {4424, "Fills the screen at the desktop resolution, as a borderless window. Switching to other windows is quick."},
    {4425, "Changes the monitor's resolution and refresh rate while WinBolo is full screen. Switching to another window restores the desktop resolution and minimises WinBolo."},
    {4426, "This desktop does not let programs change the monitor's resolution: WinBolo draws at this size and the desktop scales it to fill the screen."},
    {4427, "Not available: the display lists no resolutions."},
    {4428, "Not available: this Wayland desktop supports only its current resolution."},
    {4429, "Not available: Steam's gamescope sets the size WinBolo is drawn at."},
    {4430, "Not available on macOS: a different resolution would cover the menu bar, which holds WinBolo's menus."},
    {4431, "Keep this display mode?"},
    {4432, "Reverting to the previous display mode in {number} s."},
    {4433, "Keep"},
    {4434, "Revert"},
    {4435, "Benchmark..."},
    {4436, "Measures how fast this computer draws the 3D view, at the sizes, skins and qualities you choose."},
    {4437, "Last run, {number}x{number2}: Avg {string1} \xc2\xb7 Min {string2} \xc2\xb7 Max {string3} fps"},
    {4323, "Preparing the 3D view"},
    {4324, "Making the graphics pipelines"},
    {4325, "Reading the skin's models"},
    {4326, "Reading the skin's images"},
    {4327, "Building the ground"},
    {4556, "3D view"},
    {4557, "This server does not allow the 3D view."},
    {4558, "The 3D view is not available: {string1}."},
    {4559, "The 3D view is not available: it could not be made ({string1})."},
    {4560, "The 3D view is not available: its shaders could not be made ({string1})."},
    {4561, "The 3D view is not available: WebGPU would not build its pipelines."},
    {4562, "The 3D view stopped: the graphics device was lost ({string1}). Press the 3D view key to try again."},
    {4440, "Custom"},
    {4441, "Low to Ultra set every value under Quality details. Custom lets you set each value, starting from the level that was selected."},
    {4442, "Quality details"},
    {4443, "Set by the quality above. Choose Custom to change them."},
    {4444, "Anti-aliasing"},
    {4445, "Post-processing"},
    {4446, "Shadows"},
    {4447, "Bloom and glow"},
    {4448, "Corner shading"},
    {4449, "Trees and ground cover"},
    {4450, "Water"},
    {4451, "Lighting, surfaces and water"},
    {4452, "Effects"},
    {4453, "Pillbox smoke"},
    {4454, "Ambient life"},
    {4455, "Smooths jagged edges by drawing each pixel several times. Each step up uses more graphics memory and time."},
    {4456, "Effects drawn after the scene: glow, corner shading, clouds, the blur and line for ground out of sight, and focus blur. Off is much faster."},
    {4457, "Shadows on the ground from tanks, buildings and trees. Higher levels are sharper and use a larger shadow map."},
    {4458, "Bright objects glow. Medium blurs the glow twice. High adds shafts of sunlight and a wider glow; the wider glow needs Lighting, surfaces and water on."},
    {4459, "Darkens creases and corners where things meet the ground. Detailed samples more points round each pixel and is slower."},
    {4460, "How far out trees are drawn whole and grass and small plants are drawn at all, and whether the spare trees are kept."},
    {4461, "Swell: boats and mines in the water move with the swell. The moving water surface is set by Lighting, surfaces and water."},
    {4462, "Adds detailed lighting on solid objects, model surface maps, light from explosions, moving water with surf at the shore, air colour and darkened picture corners."},
    {4463, "Amount of explosions, dust, smoke and splashes. Full adds soft smoke, base flags that lower as a base is lost, craters that flood and grass that tanks push aside."},
    {4464, "Smoke from badly damaged pillboxes in sight: None, small rising puffs, or a tall column of smoke."},
    {4465, "Animals and details with no effect on the game: birds flying up from forests, gulls over the sea, ducks on rivers, bubbles in swamps, and thick reeds along marsh water."},
    {4466, "Off"},
    {4467, "On"},
    {4468, "Low"},
    {4469, "Medium"},
    {4470, "High"},
    {4471, "Basic"},
    {4472, "Detailed"},
    {4473, "Flat"},
    {4474, "Swell"},
    {4475, "Full"},
    {4476, "None"},
    {4477, "Puffs"},
    {4478, "Column"},
    {4479, "{number}x"},
    {4480, "Not available on this graphics card."},
    {4481, "Changing this rebuilds the 3D view, which takes a moment."},
    {4482, "Needs Post-processing, under Quality details."},
    {4483, "Tank motion effects"},
    {4484, "On by default: tanks rock as they drive and stop, shudder when hit, swing their aerials and puff exhaust. Off: tanks stay still. Quality settings do not change it."},
    {4485, "On by default: the camera shakes when an explosion goes off near your tank. Quality settings do not change it."},
    {4486, "Needs Effects above Low, under Quality details."},
    {4487, "Needs Ultra or Custom quality."},
    {4620, "Skin's values"},
    {4621, "Use the skin's values"},
    {4622, "Set only the values listed. Choosing a skin does not change them"},
    {4623, "dim out of sight {number}%"},
    {4624, "Skin's recommended values:"},
    {4488, "Using your current custom settings"},
    {4489, "Custom quality"},
    {4490, "{string1} ({number}x)"},
    {4491, "This graphics card cannot draw {number}x, so {number2}x is used."},
    {4528, "Choose for me"},
    {4529, "Test this computer for about ten seconds, then set the highest of Low, Medium, High and Ultra that runs smoothly at this window size (never Custom)"},
    {4530, "Not available in network games: the check pauses the game for about ten seconds. Use it in a single player game or in Settings on the main menu."},
    {4531, "This will replace your Custom quality settings with one of the standard levels."},
    {4532, "Yes, choose for me"},
    {4533, "No, keep {string1}"},
    {4534, "Choose 3D quality for this computer?"},
    {4535, "WinBolo will play a short recorded battle up to three times to find the highest quality your graphics card can run smoothly. This takes about 10 seconds."},
    {4536, "You won't be asked again. Use 'Choose for me' in Settings to run this later."},
    {4537, "Checking 3D quality…"},
    {4538, "This computer ran {string1} at {number} frames a second."},
    {4539, "The check was stopped. Your quality is still {string1}."},
    {4540, "The check could not be run. Your quality is still {string1}."},
    {4541, "Last check: {string1}, about {number} frames a second at {number2}x{number3}"},
    {4542, "3D quality check"},
    {4543, "{string1}, about {number} fps at {number2}x{number3}"},
    {4544, "not run"},
    {4545, "The 3D view is not available here."},
    {4347, "Your game is paused during the check and resumes afterwards."},
    {4348, "You can change the quality yourself at any time in Settings, on the {string1} tab."},
    {4349, "Run {number} of {number2}. Press Esc to stop."},
    {4350, "3D quality set to {string1}"},
    {4351, "3D quality not changed"},
    {4352, "Undo"},
    {4546, "Frame time graph"},
    {4547, "Shows a small graph of frame times over the game, one bar per frame for the last few seconds. {string1} turns it on and off."},
    {4548, "Frame time graph on / off"},
    {4549, "{string1} ms   worst {string2} ms   1% low {string3} fps"},
    {4550, "drawing"},
    {4551, "waiting"},
    {4552, "Frames"},
    {4553, "The run's frames from first to last: the taller the bar, the slower the frame. Slowest frame {string1} ms."},
    {4554, "Photo Mode"},
    {4555, "Photo mode on / off"},
    {4625, "WASD or arrows move (Shift faster) \xc2\xb7 Q E turn \xc2\xb7 R F or wheel raise, lower \xc2\xb7 {string1} {string2} tilt \xc2\xb7 Right-drag turn and tilt \xc2\xb7 Left-drag move \xc2\xb7 Z X lens \xc2\xb7 Home start \xc2\xb7 M markers \xc2\xb7 F9 save \xc2\xb7 H hide \xc2\xb7 {string3} or Esc leave"},
    {4626, "Left stick move \xc2\xb7 Right stick turn and tilt \xc2\xb7 LB RB lower, raise \xc2\xb7 Triggers lens \xc2\xb7 L3 faster \xc2\xb7 Y start \xc2\xb7 A save \xc2\xb7 Back hide \xc2\xb7 B leave"},
    {4313, "The game goes on and the camera stays with your tank \xc2\xb7 F9 save \xc2\xb7 H hide \xc2\xb7 {string1} or Esc leave"},
    {4314, "The game goes on and the camera stays with your tank \xc2\xb7 A save \xc2\xb7 Back hide \xc2\xb7 B leave"},
    {4315, "Saved {string1}"},
    {4316, "The picture could not be saved: {string1}"},
    {4317, "The last picture is still being saved."},
    {4318, "Photo mode needs a game in progress."},
    {4319, "Photo mode needs the 3D view."},
    {4320, "Photo mode needs your tank on the map."},
    {4321, "Photo mode is not available in network games."},
    {4322, "Photo mode. F9 saves a picture, Shift+F9 one twice the size. H hides this line. F8 or Esc leaves."},
    {4328, "Recorded game"},
    {4329, "Scenery only"},
    {4330, "A recorded game with tanks, shells, explosions, mines and flooding, played at its own speed. Every run plays the same part of the game for the same time, so a faster computer draws more frames of it."},
    {4331, "A flight over {string1} with no tanks, shells or explosions. Every run lasts the same time."},
    {4332, "Plays the same recorded game once for each combination you tick and measures the frame rate. Your skin, quality and VSync settings are restored afterwards."},
    {4333, "{string1}, recorded game from {string2} s to {string3} s"},
    {4334, "{string1}: {number} frames warm-up, {number2} frames measured, {number3} ms of the game a frame"},
    {4335, "{string1}, static scene (no shells or explosions), in place of the recorded game: {string2}"},
    {4336, "The recorded game could not be played ({string1}), so these runs drew the scenery only."},
    {4337, "its file is missing"},
    {4338, "this version cannot read its file"},
    {4339, "another replay is open"},
    {4340, "({string1})"},
    {4341, "Benchmark recording"},
    {4053, "{number} bots run on this Bot Host now and the other places have no room for them. Remove bots first to set fewer than {number2}."},
    {4054, "{number} bots run on this Bot Host now and the other places have room for only {number3} of them. Remove bots first to set fewer than {number2}."},
    {4056, "Too many bots run there now, and the other places have no room for them"},
    {4761, "no Bot Host has room for another bot, and this server runs no bots itself"},
    {4762, "{player} left the game: no Bot Host can run it, and this server runs no bots itself."},
    {4057, "Less capacity: bots play a little weaker (tiers 7-9)."},
    {4058, "Limited capacity: bots play much weaker (tier 6 and lower)."},
    {4700, "Bot Hosts: {number} ({string1})"},
    {4701, "server"},
    {4702, "Bot Hosts"},
    {4703, "Bot Host addresses"},
    {4704, "Bot Hosts on other computers that can run the bots in games you host. Enter ip[:port] entries separated by commas, for example 192.168.0.130,192.168.0.58:27510. The port is the Bot Host's listen port (27510 if left out). Your game asks these Bot Hosts for free slots when it starts, after each game and when a player joins an empty lobby. Empty: no Bot Hosts. Applies to the next game you host."},
    {4705, "Not used:"},
    {4706, "Bot Host brains"},
    {4707, "Official: no brain files are sent. Each Bot Host runs the brain installed on its own computer, and the lobby shows when it differs from this computer's. Custom: Bot Hosts download this computer's brain files."},
    {4708, "Official"},
    {4709, "Custom"},
    {4710, "This build of WinBolo runs only official brains on Bot Hosts, so Custom is not available."},
    {4711, "Bot Host key"},
    {4712, "Optional, up to 64 characters. A Bot Host that sends this key can run the bots in games you host. If Bot Host addresses are also set, a listed Bot Host must also send the key. With a key and no addresses, any Bot Host with the key can join, but none is asked for free slots. Empty: no key."},
    {2810, "Whether a pillbox may pick a tank as its target."},
    {2862, "1 pillbox"},
    {2863, "{number} pillboxes"},
    {2864, "1 base"},
    {2865, "{number} bases"},
    {4628, "Turn the 3D view on in Settings, 3D Renderer, then restart WinBolo to use it."},
    {4629, "Restart WinBolo to use the 3D view."},
    {4631, "The picture could not be saved to {string1}"},
    {4632, "3D View"},
    {4633, "Save Picture of 3D Scene"},
    {4634, "(no key)"},
    {4635, "{string1}: back to the classic view"},
    {4642, "{string1} goes back to the classic view"},
    {4649, "3D view on / off"},
    {4650, "3D camera towards top-down"},
    {4651, "3D camera towards chase"},
    {4652, "3D camera towards straight above"},
    {4653, "3D camera towards behind the tank"},
    {4654, "A GIF is made from the 2D view"},
    {4655, "{string1} Hz"},
    {4656, "3D quality"},
    {4657, "Enable 3D Renderer"},
    {4658, "Shows the game in 3D with a camera that follows your tank. {string1} turns it on and off, on the menu, in the lobby and in a game. {string2} and {string3} move the camera between behind the tank and straight above it. The map's zoom keys, or Ctrl with the mouse wheel, move it nearer or further; past the furthest point it moves up to the view from above."},
    {4659, "The arrow keys move the camera off the tank. Right-drag to look round, middle-drag to move the camera, and Shift+middle-drag to raise or lower it; it stays there as your tank drives and turns. {string1} or Home move it back to the tank. {string2} moves the camera high above your tank looking straight down; press it again to return to the previous view."},
    {4660, "Restart WinBolo to use the 3D view."},
    {4661, "Classic tiles on the 3D ground"},
    {4662, "Off by default: the 3D ground is painted. On: each square uses its tile from the classic view."},
    {4663, "Faint grid on the ground"},
    {4664, "On by default: a faint line along the edges of the map's squares, to help judge distance."},
    {4667, "Corner map size"},
    {4668, "Size of the small classic map on the left of the 3D view, up to a third of the window's shorter side. You can also resize it by dragging the grip at its top right corner. The mouse wheel zooms it, dragging moves it, and a double click centres it on your tank."},
    {4669, "Camera when a game opens"},
    {4670, "Where I left it"},
    {4671, "Behind the tank"},
    {4672, "Straight above"},
    {4675, "Camera heading"},
    {4676, "How the camera behind your tank chooses its direction. Follow Aim (default): always straight behind where the tank aims. Bubble: the camera stays still while the tank moves inside an invisible area round it. When the tank drives slowly against the edge, the area and camera move with it; driving towards the camera also zooms out a little until you drive forward again. When the tank drives fast through the edge, the camera quickly swings round behind the tank. If you look round or move the camera and leave it there, the camera stays on your tank and turns with its aim until Home or the follow key moves it back. Manual: the camera stays on your tank but never turns with it. Drag with the right mouse button to turn it and tilt it; it stays where you leave it, through a respawn too. Home or the follow key turns it back to behind the tank."},
    {4677, "Follow Aim"},
    {4678, "Bubble"},
    {4679, "Smooth the camera's turns"},
    {4680, "How long the camera behind your tank takes to turn when the tank turns. Default 0: it turns with the tank at once. Higher: it starts and stops smoothly, and the view turns after the tank."},
    {4681, "Angle from high up"},
    {4682, "How steeply the camera looks down when zoomed fully out. Default 90: straight down. Lower values tilt the view, with north still at the top."},
    {4683, "Camera shakes at explosions"},
    {4684, "Armour bar over my tank"},
    {4685, "Marker over my builder"},
    {4686, "Stock bars over the nearest base"},
    {4687, "On by default: shells, mines and armour, each with its icon, over the base shown in the status panel: the nearest neutral or allied base in reach."},
    {4688, "Armour bars over pillboxes"},
    {4689, "On by default: a bar over each pillbox in sight showing its remaining armour (the classic view shows this in how the pillbox is drawn)."},
    {4690, "Light beams over bases"},
    {4691, "On by default: a thin column of light over each base near your tank, in the base's colour: yellow for neutral, green for yours or an ally's, red for an enemy's. It shows over walls and fades as the camera rises. Also applies in the Log Viewer and the enlarged 3D map preview."},
    {4692, "Clouds"},
    {4693, "On by default: small clouds drift over the map, seen from above with their shadows on the ground when the camera is high. Also applies in the Log Viewer."},
    {4694, "Clouds overhead"},
    {4695, "On by default: when the camera is lower than the clouds, shows them in the sky above the map. They cast no shadows. Also applies in the Log Viewer."},
    {4696, "Smoke from my tank when damaged"},
    {4697, "On by default: your tank trails smoke once it has lost a quarter of its armour, thicker and darker as its armour drops. Other tanks do not smoke in a game."},
    {4698, "Ground out of sight and focus"},
    {4699, "Dim ground out of sight"},
    {4813, "How much ground your side cannot see now is darkened, greyed and given a cooler tint. Default 100%: the original look. 0%: full colour, as if in sight."},
    {4814, "Blur ground out of sight"},
    {4815, "How much ground your side cannot see now is blurred; ground in sight stays sharp. Default 0%: no blur."},
    {4816, "Line round what is in sight"},
    {4817, "Off by default: a thin light line on the ground along the edge of what your side can see now."},
    {4818, "Focus blur"},
    {4819, "Blur that makes the map look like a model photographed close up: at the top and bottom of the picture when the camera is high; by how much nearer or further than your tank a place is; in a band across the ground through your tank; or by distance only with the camera low behind the tank."},
    {4820, "Top and bottom of the picture"},
    {4821, "By distance from the tank"},
    {4822, "Band across the ground"},
    {4823, "By distance, close in only"},
    {4824, "Focus blur strength"},
    {4825, "Strength of the focus blur. Default 100%: full strength. 0%: no blur."},
    {4826, "blur out of sight {number}%"},
    {4827, "focus blur {string1}"},
    {4828, "3D view top-down on / off"},
    {4829, "{string1}: top-down and back"},
    {4830, "{string1} switches to a top-down view and back"},
    {4831, "3D View Top-Down"},
    {4832, "strength {number}%"},
    {4833, "3D Camera Follows Tank"},
    {4834, "3D Quality"},
    {4835, "3D Smoke from Damaged Tanks"},
    {4836, "Damaged tanks trail smoke, thicker and darker as their recorded armour drops. Not at Low quality."},
    {4837, "Save Picture at Twice the Size"},
    {4838, "Saved a {number} x {number2} picture to {string1}"},
    {4839, "3D view ({string1})"},
    {4840, "Drag: move the camera   Right drag: turn it\nWheel, + and -: nearer, further, then to top-down and the 2D map\nPage Up/Down: chase to top-down\nClick a tank: follow it   F4: follow / free camera"},
    {4841, "The main camera controls are on the mouse. Drag with the right button to turn the camera round your tank, and hold {string1} and use the wheel to zoom. The camera stays where you put it as you drive, until you move it again. Without {string1}, the wheel moves the gunsight, as in the classic view."},
    {4842, "The main camera controls are on the mouse. Drag with the right button to turn the camera round your tank, and the wheel zooms it. The camera stays where you put it as you drive, until you move it again."},
    {4843, "On the keyboard, {string1} and {string2} tilt the camera, and the arrow keys move it off the tank; {string3} or Home bring it back."},
    {4844, "On the keyboard, {string1} and {string2} tilt the camera, and the scroll keys move it off the tank; {string3} or Home bring it back."},
    {4845, "Right drag: turn the camera; {string1}+wheel: zoom"},
    {4846, "Right drag: turn the camera; wheel: zoom"},
    {4847, "{string1}, {string2}: tilt; arrows: move; {string3}, Home: back"},
    {4848, "{string1}, {string2}: tilt; scroll keys: move; {string3}, Home: back"},
    {4849, "Manual"},
    {4850, "How the camera behind your tank chooses its direction. Follow Aim (default): always straight behind where the tank aims. Bubble: the camera stays still while the tank moves inside an invisible area round it. When the tank drives slowly against the edge, the area and camera move with it; driving towards the camera also zooms out a little until you drive forward again. When the tank drives fast through the edge, the camera quickly swings round behind the tank. If you look round or move the camera and leave it there, the camera stays on your tank and turns with its aim until Home or the follow key moves it back."},
    {4851, "How the round went, stage by stage, and what to try next time."},
    {4852, "Post-Game Coach"},
    {4853, "The round"},
    {4856, "How each stage went"},
    {4857, "Watch"},
    {4859, "Post-Game Coach"},
    {4860, "After a Tournament or Strict Tournament game between two sides, the Last round panel in the lobby has a Post-Game Coach button. It shows how the round went and what to try next time."},
    {4861, "Opening"},
    {4862, "Pillbox war"},
    {4863, "Bases closed off"},
    {4864, "Your pillboxes"},
    {4865, "Their pillboxes"},
    {4866, "Pill line broken"},
    {4867, "Your spike"},
    {4870, "You won"},
    {4873, "You lost"},
    {4874, "No winner"},
    {4875, "At the first fight: bases you {number}, them {number3}; pillboxes you {number2}, them {number4}"},
    {4876, "No pillbox changed sides in this round."},
    {4879, "Your pill line formed at {string1}. Theirs formed at {string2}."},
    {4880, "Your pill line formed at {string1}. They never had one."},
    {4881, "Their pill line formed at {string1}. You never had one."},
    {4882, "Neither side had a pill line."},
    {4883, "They broke your pill line at {string1}."},
    {4884, "You broke their pill line at {string1}."},
    {4885, "Neither pill line was broken."},
    {4886, "Over the round you took {number} of their pillboxes and they took {number2} of yours."},
    {4890, "From {string1} their pillboxes covered most of your bases. Bases you owned: {number}. Safe to refill at: {number2}."},
    {4891, "From {string1} your pillboxes covered most of their bases. Bases they owned: {number}. Safe to refill at: {number2}."},
    {4892, "Neither side was closed off."},
    {4895, "Your spikes"},
    {4896, "A spike is a pillbox put down in reach of an enemy base."},
    {4897, "Your side put down no spikes this round."},
    {4898, "Time"},
    {4899, "Where"},
    {4900, "Support"},
    {4901, "What happened"},
    {4902, "Beside base"},
    {4903, "Near base"},
    {4904, "Alone"},
    {4905, "Supported"},
    {4906, "Stood"},
    {4907, "Lost after {string1}"},
    {4908, "Retaken after {string1}"},
    {4909, "Shot down after {string1}"},
    {4912, "Your team"},
    {4913, "Player"},
    {4914, "Pills taken"},
    {4915, "Pills placed"},
    {4916, "Tanks lost"},
    {4957, "Your share of the pillboxes that changed sides"},
    {4958, "Your dead pillboxes that they kept"},
    {4959, "Pillboxes you placed under fire with none of yours close"},
    {4960, "Time with two safe bases or fewer"},
    {4963, "{number} of {number2}"},
    {4964, "None this round"},
    {4967, "See the numbers"},
    {4968, "Coach"},
    {4969, "Back"},
    {4970, "Next"},
    {4971, "{number}/{number2}"},
    {4975, "What went well"},
    {4977, "Nothing big to fix this round."},
    {4979, "Keep your pill line tight"},
    {4980, "Your {number} line pillboxes were too far apart to cover each other."},
    {4982, "Defend your pill line"},
    {4983, "They had more tanks there in the last minute."},
    {4984, "Your line was left with no tanks on it."},
    {4985, "When they head for it, drop everything and go."},
    {4986, "Keep a safe base behind your line"},
    {4987, "No safe base nearby, so every refill was a long drive."},
    {4988, "Only one safe base nearby."},
    {4989, "Keep enemy pillboxes away from it."},
    {4990, "Build a pill line"},
    {4991, "They had one. You never did."},
    {4992, "Put two or more pillboxes together between your bases and theirs."},
    {4993, "Get your dead pillboxes back"},
    {4994, "They kept {number2} of the {number} they shot down."},
    {4995, "When one is under fire, go and repair it or pick it up."},
    {4996, "Keep your bases open"},
    {4997, "Their pillboxes covered most of your bases. Only {number2} of {number} were safe."},
    {4998, "Kill and pick up any enemy pillbox near your bases."},
    {4999, "Grab more at the start"},
    {5000, "By the first fight they held {number2} bases and pillboxes. You held {number}."},
    {5002, "Broke their pill line"},
    {5003, "Your pill line was never broken"},
    {5004, "Got back {number2} of {number} dead pillboxes"},
    {5005, "Closed off their bases"},
    {5006, "Took {number} pillboxes, lost {number2}"},
    {5007, "Even or ahead after the opening"},
    {5008, "Your spike stood for {string2}"},
    {5009, "They kept all {number} they shot down."},
    {5010, "FIX"},
    {5011, "Try:"},
    {5012, "Replay"},
    {5013, "where winners land"},
    {5014, "better"},
    {5015, "Mind the water"},
    {5016, "You drowned."},
    {5017, "Stay on your boat in deep water."},
    {5018, "Refuel before you attack"},
    {5019, "You drove at a pillbox with {number} armour left, and it killed you."},
    {5020, "On 15 armour or less, go back to a base first."},
    {5021, "Attack one pillbox at a time"},
    {5022, "{number} pillboxes could hit you when you died."},
    {5023, "Come in from a side where only one can reach you."},
    {5024, "Don't take hits for nothing"},
    {5025, "Pillboxes hit you {number} times before you died. You never hit one back."},
    {5026, "Shoot it or get out of its range."},
    {5027, "Leave when your armour is low"},
    {5028, "You stayed in a pillbox's range for {number} seconds on 10 armour or less."},
    {5029, "Drive out, refuel and come back."},
    {5030, "Go for a pillbox sooner"},
    {5031, "Your first hit on a pillbox took {string2}."},
    {5032, "You didn't hit a pillbox all round."},
    {5033, "It happened {number} times. This was the worst, at {string2}."},
    {5034, "It happened at {string2}."},
    {5035, "Shot down {number} pillboxes in one attack"},
    {5036, "Your side picked up {number2} of the {number} pillboxes you shot down"},
    {5037, "Took {number2} pillboxes from them"},
    {5038, "Stayed alive for {string2}"},
    {5039, "Hit your first pillbox after {string2}"},
    {5040, "Team advice"},
    {5041, "Nothing big to fix in your own play this round."},
    {5042, "It happened {number} times. This was the first, at {string2}."},
    {5043, "Your side picked up all {number} pillboxes you shot down"},
    {5044, "Open a recording to see how each player did."},
    {5045, "This recording doesn't have the details the coach needs. Older ones often don't."},
    {5046, "The coach only works with Tournament and Strict Tournament games. This was another kind."},
    {5047, "The coach only works with games between two teams."},
    {5048, "This round was too short to say anything about."},
    {5049, "The coach can't find a round in this recording."},
    {5050, "This recording doesn't say how much armour tanks had, so the two checks on low armour are left out."},
    {4724, "This tool works in the flat view: press {string1} to go back to it"},
    {4725, "This tool works in the flat view"},
    {4726, "The 3D view needs the GPU renderer."},
    {4727, "The 3D view needs the GPU renderer, which could not be started here or was turned off with WINBOLO_GPU_RENDERER=0."},
    {4728, "The 3D view could not be started on this graphics device."},
    {4729, "3D Preview"},
    {4730, "Height: {number}"},
    {4731, "This map has ground heights. They are not shown here and are saved with the map."},
    {4732, "This map was not saved: its ground heights are too uneven.\nCompressed, they are too large for a game to send to a player.\nSmooth the hills with the Smooth brush and save again."},
    {4733, "this browser has no WebGPU"},
    {4734, "WebGPU could not be started"},
    {4735, "the browser offered no graphics adapter"},
    {4736, "the browser did not provide a graphics device"},
    {4737, "the page's canvas cannot draw with WebGPU"},
    {4738, "the graphics device was lost"},
    {4739, "the graphics device cannot filter 32-bit float textures"},
    {4740, "the graphics device could not be set up"},
    {4741, "reported by the browser"},
    {4742, "frames could not be handed to it"},
#ifdef WINBOLO_HEIGHTS
    {4743, "Show Heights Only"},
    {4744, "Height"},
    {4745, "Raise"},
    {4746, "Raise the ground a unit under the brush (hold or drag for more)"},
    {4747, "Lower"},
    {4748, "Lower the ground a unit under the brush (hold or drag for more)"},
    {4749, "Smooth"},
    {4750, "Even the ground out under the brush: each square moves to the average of itself and the squares around it (hold or drag for more)"},
    {4751, "Flatten"},
    {4752, "Set the ground under the brush to the height of the square first clicked"},
    {4753, "Hills"},
    {4754, "Raises hills on the land: 0 is flat ground, 5 gives hills four or five walls high. Hills only change the game when the hill rules are on."},
    {4755, "{string1}, Hills {number}"},
#endif
};

#define LANG_TABLE_SIZE ((int)(sizeof(langTable) / sizeof(langTable[0])))

static const char *lookupString(unsigned int id) {
    int i;
    for (i = 0; i < LANG_TABLE_SIZE; i++) {
        if (langTable[i].id == id) {
            return langTable[i].text;
        }
    }
    return "";
}

/* -------------------------------------------------------
 * Generated symbolic-name -> langid table.
 * Sorted alphabetically by name; resolved with bsearch().
 * Re-run tools/dump_lang_en.py after editing lang.h or this file.
 * ------------------------------------------------------- */
#include "lang_names.inc"

/* -------------------------------------------------------
 * Runtime override table for non-English translations.
 *
 * overrideTable is a sparse array indexed by langid. NULL means
 * "no override; fall back to the static langTable[]". Strings
 * are heap-allocated (strdup-style) and freed on reload/unload.
 * ------------------------------------------------------- */
static char        **overrideTable      = NULL;
static unsigned int  overrideTableSize  = 0;
static LangFileMeta  loadedMeta         = {{0}, {0}, {0}};
static bool          loadedMetaValid    = FALSE;

static int langNameCmp(const void *a, const void *b) {
    const char          *key   = (const char *)a;
    const LangNameEntry *entry = (const LangNameEntry *)b;
    return strcmp(key, entry->name);
}

static langid resolveName(const char *name) {
    /* Derive the element count from the array itself rather than the
     * generated K_LANG_NAME_TABLE_SIZE macro. When the macro drifted
     * above the real length (a hand-edit of the generated .inc), bsearch
     * read one element past the end of the table and faulted in strcmp on
     * the garbage slot's name pointer. tests/unit/test_lang_name_table.c
     * pins the macro against the array so the drift can't recur. */
    const LangNameEntry *hit = (const LangNameEntry *)bsearch(
        name, kLangNameTable,
        sizeof(kLangNameTable) / sizeof(kLangNameTable[0]),
        sizeof(kLangNameTable[0]), langNameCmp);
    return hit ? hit->id : 0;
}

static char *unescapeValue(const char *raw) {
    size_t len = strlen(raw);
    char *out = (char *)malloc(len + 1);
    if (!out) return NULL;
    char *w = out;
    for (size_t i = 0; i < len; i++) {
        char c = raw[i];
        if (c == '\\' && i + 1 < len) {
            char nxt = raw[i + 1];
            switch (nxt) {
                case 'n': *w++ = '\n'; i++; continue;
                case 't': *w++ = '\t'; i++; continue;
                case 'r': *w++ = '\r'; i++; continue;
                case '\\': *w++ = '\\'; i++; continue;
                case '"': *w++ = '"';  i++; continue;
                default:  break;
            }
        }
        *w++ = c;
    }
    *w = '\0';
    return out;
}

static void clearOverrides(void) {
    if (overrideTable) {
        for (unsigned int i = 0; i < overrideTableSize; i++) {
            if (overrideTable[i]) {
                free(overrideTable[i]);
            }
        }
        free(overrideTable);
        overrideTable = NULL;
        overrideTableSize = 0;
    }
    memset(&loadedMeta, 0, sizeof(loadedMeta));
    loadedMetaValid = FALSE;
    /* No translation loaded is English: see the end of langLoadFile. */
    wordFilterSetLanguage("en");
}

static bool ensureOverrideSlot(unsigned int id) {
    if (id < overrideTableSize) return TRUE;
    unsigned int newSize = overrideTableSize ? overrideTableSize : 64;
    while (newSize <= id) newSize *= 2;
    char **grown = (char **)realloc(overrideTable, newSize * sizeof(char *));
    if (!grown) return FALSE;
    for (unsigned int i = overrideTableSize; i < newSize; i++) {
        grown[i] = NULL;
    }
    overrideTable = grown;
    overrideTableSize = newSize;
    return TRUE;
}

static void setOverride(langid id, char *value) {
    if (!ensureOverrideSlot(id)) {
        free(value);
        return;
    }
    if (overrideTable[id]) {
        free(overrideTable[id]);
    }
    overrideTable[id] = value;
}

/* Strip leading and trailing horizontal whitespace (and CR/LF) in
 * place. Returns a pointer into the original buffer. Used for the
 * KEY portion of a `key=value` line; never call it on the value side
 * — translators must be able to encode trailing spaces in values
 * (e.g. "Map Name: ") just by typing them. */
static char *trim(char *s) {
    while (*s == ' ' || *s == '\t') s++;
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' ||
                     s[n - 1] == '\r' || s[n - 1] == '\n')) {
        s[--n] = '\0';
    }
    return s;
}

static void copyMetaField(char *dst, size_t dstSize, const char *src) {
    size_t n = strlen(src);
    if (n >= dstSize) n = dstSize - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

bool langSetup(void) {
    langFileName[0] = '\0';
    return TRUE;
}

void langCleanup(void) {
    clearOverrides();
    langFileName[0] = '\0';
}

bool langLoadFile(const char *path) {
    if (!path || !*path) return FALSE;

    FILE *f = fopen(path, "rb");
    if (!f) {
        WB_LOG_WARN(WB_LOG_CAT_ASSET, "langLoadFile: could not open '%s'", path);
        clearOverrides();
        return FALSE;
    }

    /* Replace any previously-loaded translation. */
    clearOverrides();

    /* Header parsing remains active until the first body line is seen. */
    bool inHeader = TRUE;
    bool firstLine = TRUE;
    char line[8192];

    while (fgets(line, sizeof(line), f)) {
        char *p = line;

        /* Strip optional UTF-8 BOM on the first line. */
        if (firstLine) {
            firstLine = FALSE;
            if ((unsigned char)p[0] == 0xEF &&
                (unsigned char)p[1] == 0xBB &&
                (unsigned char)p[2] == 0xBF) {
                p += 3;
            }
        }

        /* Strip ONLY CR/LF from the end. Spaces and tabs are
         * significant in the value side (some labels end in a space,
         * e.g. "Map Name: "). */
        size_t lineLen = strlen(p);
        while (lineLen > 0 && (p[lineLen - 1] == '\r' ||
                               p[lineLen - 1] == '\n')) {
            p[--lineLen] = '\0';
        }

        /* Skip leading horizontal whitespace before the blank/comment
         * check so that indented "# comment" lines still count. */
        char *t = p;
        while (*t == ' ' || *t == '\t') t++;
        if (*t == '\0' || *t == '#') continue;

        char *eq = strchr(t, '=');
        if (!eq) {
            WB_LOG_WARN(WB_LOG_CAT_ASSET, "langLoadFile: skipping malformed line: %s", t);
            continue;
        }
        *eq = '\0';
        char *key = trim(t);     /* whitespace not meaningful in keys */
        char *value = eq + 1;    /* value preserved verbatim, including
                                    any leading or trailing spaces */

        if (inHeader) {
            if (strcmp(key, "name") == 0) {
                copyMetaField(loadedMeta.name, sizeof(loadedMeta.name), value);
                loadedMetaValid = TRUE;
                continue;
            }
            if (strcmp(key, "author") == 0) {
                copyMetaField(loadedMeta.author, sizeof(loadedMeta.author), value);
                loadedMetaValid = TRUE;
                continue;
            }
            if (strcmp(key, "notes") == 0) {
                copyMetaField(loadedMeta.notes, sizeof(loadedMeta.notes), value);
                loadedMetaValid = TRUE;
                continue;
            }
            /* Anything that isn't a known header key starts the body. */
            inHeader = FALSE;
        }

        langid id = resolveName(key);
        if (id == 0) {
            WB_LOG_WARN(WB_LOG_CAT_ASSET, "langLoadFile: unknown ID '%s' — skipping", key);
            continue;
        }

        if (id < overrideTableSize && overrideTable && overrideTable[id]) {
            WB_LOG_WARN(WB_LOG_CAT_ASSET, "langLoadFile: duplicate ID '%s' — last one wins", key);
        }

        char *decoded = unescapeValue(value);
        if (!decoded) {
            WB_LOG_ERROR(WB_LOG_CAT_ASSET, "langLoadFile: out of memory decoding '%s'", key);
            continue;
        }
        setOverride(id, decoded);
    }

    fclose(f);

    /* Remember which file is loaded for the language picker. */
    size_t n = strlen(path);
    if (n >= sizeof(langFileName)) n = sizeof(langFileName) - 1;
    memcpy(langFileName, path, n);
    langFileName[n] = '\0';

    /* The offensive word filter uses the word list of the language in use,
     * which is the file's name: ".../lang/pt-BR.txt" is "pt-BR". Every way
     * the language changes comes through here or through clearOverrides,
     * which puts the filter back to English. */
    {
        const char *name = path;
        const char *p;
        for (p = path; *p != '\0'; p++) {
            if (*p == '/' || *p == '\\') name = p + 1;
        }
        wordFilterSetLanguage(name);
    }

    return TRUE;
}

void langUnloadFile(void) {
    clearOverrides();
    langFileName[0] = '\0';
}

const LangFileMeta *langGetLoadedMeta(void) {
    return loadedMetaValid ? &loadedMeta : NULL;
}

void langGetFileName(char *fileName) {
    strcpy(fileName, langFileName);
}

/* -------------------------------------------------------
 * Header-only parse of a data/lang/<code>.txt: read just the
 * header lines (name=/author=/notes=) and stop at the first
 * body line. Used by the language picker so it can show the
 * translation's name without loading hundreds of override
 * strings into memory. Does NOT touch the global override
 * table. Returns TRUE if at least one header field was read.
 * ------------------------------------------------------- */
static bool readHeaderOnly(const char *path, LangFileMeta *out) {
    if (!path || !out) return FALSE;
    memset(out, 0, sizeof(*out));

    FILE *f = fopen(path, "rb");
    if (!f) return FALSE;

    bool firstLine = TRUE;
    bool gotAny    = FALSE;
    char line[1024];

    while (fgets(line, sizeof(line), f)) {
        char *p = line;

        if (firstLine) {
            firstLine = FALSE;
            if ((unsigned char)p[0] == 0xEF &&
                (unsigned char)p[1] == 0xBB &&
                (unsigned char)p[2] == 0xBF) {
                p += 3;
            }
        }

        size_t lineLen = strlen(p);
        while (lineLen > 0 && (p[lineLen - 1] == '\r' ||
                               p[lineLen - 1] == '\n')) {
            p[--lineLen] = '\0';
        }

        char *t = p;
        while (*t == ' ' || *t == '\t') t++;
        if (*t == '\0' || *t == '#') continue;

        char *eq = strchr(t, '=');
        if (!eq) continue;
        *eq = '\0';
        char *key = trim(t);
        char *value = eq + 1;

        if (strcmp(key, "name") == 0) {
            copyMetaField(out->name, sizeof(out->name), value);
            gotAny = TRUE;
            continue;
        }
        if (strcmp(key, "author") == 0) {
            copyMetaField(out->author, sizeof(out->author), value);
            gotAny = TRUE;
            continue;
        }
        if (strcmp(key, "notes") == 0) {
            copyMetaField(out->notes, sizeof(out->notes), value);
            gotAny = TRUE;
            continue;
        }
        /* First non-header key — stop. */
        break;
    }

    fclose(f);
    return gotAny;
}

static void lowercaseAscii(char *s) {
    for (; *s; s++) {
        if (*s >= 'A' && *s <= 'Z') *s = (char)(*s + ('a' - 'A'));
    }
}

/* Strip ".txt" (case-insensitive) off the end of `name`, in place. */
static void stripTxtExt(char *name) {
    size_t n = strlen(name);
    if (n >= 4) {
        char tail[5];
        tail[0] = (char)((name[n - 4] >= 'A' && name[n - 4] <= 'Z') ? name[n - 4] + 32 : name[n - 4]);
        tail[1] = (char)((name[n - 3] >= 'A' && name[n - 3] <= 'Z') ? name[n - 3] + 32 : name[n - 3]);
        tail[2] = (char)((name[n - 2] >= 'A' && name[n - 2] <= 'Z') ? name[n - 2] + 32 : name[n - 2]);
        tail[3] = (char)((name[n - 1] >= 'A' && name[n - 1] <= 'Z') ? name[n - 1] + 32 : name[n - 1]);
        tail[4] = '\0';
        if (strcmp(tail, ".txt") == 0) {
            name[n - 4] = '\0';
        }
    }
}

LangFileEntry *langPickerScan(int *outCount) {
    if (outCount) *outCount = 0;

    /* Always start with the synthetic "English (Default)" entry. The
     * static langTable[] is the English baseline, so selecting English
     * is equivalent to clearing any loaded override file. */
    int    cap   = 16;
    int    n     = 0;
    LangFileEntry *list = (LangFileEntry *)calloc((size_t)cap, sizeof(*list));
    if (!list) return NULL;

    strcpy(list[0].code, "en");
    list[0].path[0] = '\0';
    /* Use the IDs the dialog already exposes for the English defaults so
     * the picker stays consistent if a translator re-localizes them. */
    {
        const char *engName   = (const char *)lookupString(STR_DLGLANG_NAME);
        const char *engAuthor = (const char *)lookupString(STR_DLGLANG_AUTHOR);
        const char *engNotes  = (const char *)lookupString(STR_DLGLANG_NOTES);
        copyMetaField(list[0].meta.name,   sizeof(list[0].meta.name),   engName);
        copyMetaField(list[0].meta.author, sizeof(list[0].meta.author), engAuthor);
        copyMetaField(list[0].meta.notes,  sizeof(list[0].meta.notes),  engNotes);
    }
    n = 1;

    /* Per-platform directory scan. SDL_GlobDirectory doesn't see files
     * inside the iOS app bundle (verified via the bg_game pickRandomMap
     * path in gamefront.c), so iOS uses opendir/readdir directly.
     * Both branches feed the same per-entry processing below. */
    int   fileCount = 0;
    char **fileNames = NULL;
#if defined(__IPHONEOS__)
    {
        DIR *d = opendir("data/lang");
        if (d) {
            int   dcap = 16;
            char **arr = (char **)calloc((size_t)dcap, sizeof(*arr));
            if (arr) {
                struct dirent *ent;
                while ((ent = readdir(d)) != NULL) {
                    size_t nlen = strlen(ent->d_name);
                    if (nlen <= 4) continue;
                    if (strcasecmp(ent->d_name + nlen - 4, ".txt") != 0) continue;
                    if (fileCount >= dcap) {
                        int dnew = dcap * 2;
                        char **grown = (char **)realloc(arr,
                            (size_t)dnew * sizeof(*arr));
                        if (!grown) break;
                        arr = grown;
                        dcap = dnew;
                    }
                    arr[fileCount++] = SDL_strdup(ent->d_name);
                }
                fileNames = arr;
            }
            closedir(d);
        }
    }
#else
    fileNames = SDL_GlobDirectory("data/lang", "*.txt",
                                  SDL_GLOB_CASEINSENSITIVE, &fileCount);
#endif

    if (fileNames) {
        for (int i = 0; i < fileCount; i++) {
            const char *fname = fileNames[i];
            if (!fname || !*fname) continue;

            /* basename → code. Both SDL_GlobDirectory and our iOS readdir
             * pass return basenames only, so copy directly. */
            char code[32];
            size_t fnLen = strlen(fname);
            if (fnLen >= sizeof(code)) fnLen = sizeof(code) - 1;
            memcpy(code, fname, fnLen);
            code[fnLen] = '\0';
            stripTxtExt(code);
            lowercaseAscii(code);

            /* Skip the synthetic English baseline if a generated data/lang/en.txt
             * is present alongside it — they're functionally equivalent and
             * we don't want a duplicate entry in the dropdown. */
            if (strcmp(code, "en") == 0) continue;

            char path[FILENAME_MAX];
            snprintf(path, sizeof(path), "data/lang/%s", fname);

            LangFileMeta meta;
            if (!readHeaderOnly(path, &meta)) {
                /* Header missing or unreadable; still list the file with
                 * a fallback name derived from the code so the user has
                 * something to click on. */
                memset(&meta, 0, sizeof(meta));
                copyMetaField(meta.name, sizeof(meta.name), code);
            }

            if (n >= cap) {
                int newCap = cap * 2;
                LangFileEntry *grown = (LangFileEntry *)realloc(
                    list, (size_t)newCap * sizeof(*list));
                if (!grown) break;
                memset(grown + cap, 0,
                       (size_t)(newCap - cap) * sizeof(*list));
                list = grown;
                cap  = newCap;
            }

            strcpy(list[n].code, code);
            strcpy(list[n].path, path);
            list[n].meta = meta;
            n++;
        }
#if defined(__IPHONEOS__)
        for (int i = 0; i < fileCount; i++) SDL_free(fileNames[i]);
        free(fileNames);
#else
        SDL_free(fileNames);
#endif
    }

    if (outCount) *outCount = n;
    return list;
}

void langPickerFreeEntries(LangFileEntry *entries, int count) {
    (void)count;
    /* Entries are stored inline in one heap allocation; no per-entry
     * cleanup needed. */
    free(entries);
}

void langAutoDetect(char *outCode, int outSize) {
    if (outCode && outSize > 0) outCode[0] = '\0';

    int             count   = 0;
    LangFileEntry  *entries = langPickerScan(&count);
    if (!entries || count <= 1) {
        /* No translation files on disk; nothing to detect. */
        if (entries) langPickerFreeEntries(entries, count);
        return;
    }

    int             localeCount = 0;
    SDL_Locale    **locales     = SDL_GetPreferredLocales(&localeCount);
    if (!locales || localeCount <= 0) {
        if (locales) SDL_free(locales);
        langPickerFreeEntries(entries, count);
        return;
    }

    /* Walk preferred locales in order; for each, try language-COUNTRY
     * first ("pt-br"), then language alone ("pt"). First match wins. */
    for (int li = 0; li < localeCount; li++) {
        const SDL_Locale *loc = locales[li];
        if (!loc || !loc->language || !*loc->language) continue;

        char tag[64];
        if (loc->country && *loc->country) {
            snprintf(tag, sizeof(tag), "%s-%s", loc->language, loc->country);
        } else {
            snprintf(tag, sizeof(tag), "%s", loc->language);
        }
        lowercaseAscii(tag);

        /* Two passes: first the full BCP47-ish tag, then the language
         * portion alone. Skip index 0 (synthetic English baseline) on
         * matching — fresh installs whose locale is en-* fall through
         * with no override loaded, which is the correct behaviour. */
        for (int pass = 0; pass < 2; pass++) {
            const char *target = tag;
            if (pass == 1) {
                char *dash = strchr(tag, '-');
                if (!dash) continue; /* nothing to retry */
                *dash = '\0';
                target = tag;
            }

            for (int ei = 1; ei < count; ei++) {
                if (strcmp(target, entries[ei].code) == 0) {
                    if (langLoadFile(entries[ei].path)) {
                        if (outCode && outSize > 0) {
                            size_t cl = strlen(entries[ei].code);
                            if (cl >= (size_t)outSize) cl = (size_t)outSize - 1;
                            memcpy(outCode, entries[ei].code, cl);
                            outCode[cl] = '\0';
                        }
                        SDL_free(locales);
                        langPickerFreeEntries(entries, count);
                        return;
                    }
                }
            }
            /* Restore tag for pass 1 if pass 0 mutated it (it didn't,
             * so this is a no-op — but keep the structure clear). */
        }
    }

    SDL_free(locales);
    langPickerFreeEntries(entries, count);
}

char *langGetText(langid id) {
    if (overrideTable && id < overrideTableSize && overrideTable[id]) {
        return overrideTable[id];
    }
    return (char *)lookupString(id);
}

/* -------------------------------------------------------
 * langGetTextFmt — single-pass named-placeholder substitution.
 *
 * Substitutes the literal tokens {player}, {other}, {number} with
 * fields from `args`. Substitution is non-recursive: braces inside a
 * substituted value (e.g. a player name like "{ACCEL}lover") are not
 * rescanned. Output is written into one of a small ring of thread-local
 * buffers, so up to LANG_FMT_RING_BUFFERS overlapping calls (e.g.
 * `printf("%s vs %s", langGetTextFmt(...), langGetTextFmt(...))`) all
 * keep their pointers valid for the lifetime of the printf. Anything
 * past the cap is truncated cleanly.
 * ------------------------------------------------------- */

#define LANG_FMT_BUFFER_SIZE   1024
#define LANG_FMT_RING_BUFFERS  4

static THREAD_LOCAL char    g_fmtBuffers[LANG_FMT_RING_BUFFERS][LANG_FMT_BUFFER_SIZE];
static THREAD_LOCAL unsigned g_fmtBufferIdx = 0;

static void appendBounded(char *dst, size_t cap, size_t *used, const char *src,
                          size_t srcLen, bool *truncated) {
    if (*used >= cap - 1) {
        if (srcLen > 0 && truncated) *truncated = true;
        return;
    }
    size_t room = cap - 1 - *used;
    if (srcLen > room) {
        if (truncated) *truncated = true;
        srcLen = room;
    }
    memcpy(dst + *used, src, srcLen);
    *used += srcLen;
    dst[*used] = '\0';
}

void langFillString1(const char *text, const char *value, char *out,
                     size_t outLen) {
    static const char token[] = "{string1}";
    const size_t tokenLen = sizeof(token) - 1u;
    size_t used = 0;
    bool truncated = false;
    if (out == NULL || outLen == 0) return;
    out[0] = '\0';
    if (text == NULL) return;
    if (value == NULL) value = "";
    const char *p = text;
    while (*p != '\0' && !truncated) {
        if (strncmp(p, token, tokenLen) == 0) {
            appendBounded(out, outLen, &used, value, strlen(value), &truncated);
            p += tokenLen;
        } else {
            appendBounded(out, outLen, &used, p, 1, &truncated);
            p++;
        }
    }
    if (truncated) {
        /* Cut on a whole character: drop the start of a sequence whose
           last bytes did not fit. */
        size_t start = used;
        while (start > 0 && ((unsigned char)out[start - 1] & 0xC0u) == 0x80u) {
            start--;
        }
        if (start > 0) {
            unsigned char lead = (unsigned char)out[start - 1];
            size_t want = lead >= 0xF0u ? 4u : lead >= 0xE0u ? 3u
                        : lead >= 0xC0u ? 2u : 1u;
            if (want > used - (start - 1)) used = start - 1;
        }
        out[used] = '\0';
    }
}

const char *langGetTextFmt(langid id, const MessageArgs *args) {
    const char *src = langGetText(id);
    if (!args || !src) return src ? src : "";

    char *dst = g_fmtBuffers[g_fmtBufferIdx];
    g_fmtBufferIdx = (g_fmtBufferIdx + 1) % LANG_FMT_RING_BUFFERS;

    size_t used = 0;
    bool   truncated = false;
    dst[0] = '\0';

    char numberBuf[4][32];
    int  numberLen[4] = {-1, -1, -1, -1};

    const char *p = src;
    while (*p) {
        if (*p == '{') {
            const char *end = strchr(p, '}');
            if (end) {
                size_t tokLen = (size_t)(end - p - 1);
                const char *replacement = NULL;
                size_t      replLen     = 0;

                if (tokLen == 6 && memcmp(p + 1, "player", 6) == 0) {
                    replacement = args->playerName;
                    replLen     = 0;
                    while (replLen < PLAYER_NAME_LEN &&
                           args->playerName[replLen] != '\0') replLen++;
                } else if (tokLen == 5 && memcmp(p + 1, "other", 5) == 0) {
                    replacement = args->otherName;
                    replLen     = 0;
                    while (replLen < PLAYER_NAME_LEN &&
                           args->otherName[replLen] != '\0') replLen++;
                } else if (tokLen >= 6 && tokLen <= 7 &&
                           memcmp(p + 1, "number", 6) == 0) {
                    int slot = -1;
                    if (tokLen == 6) {
                        slot = 0;
                    } else {
                        char d = p[7];
                        if (d == '2') slot = 1;
                        else if (d == '3') slot = 2;
                        else if (d == '4') slot = 3;
                    }
                    if (slot >= 0) {
                        if (numberLen[slot] < 0) {
                            int v = (slot == 0) ? args->number
                                  : (slot == 1) ? args->number2
                                  : (slot == 2) ? args->number3
                                                : args->number4;
                            numberLen[slot] = snprintf(numberBuf[slot],
                                                       sizeof(numberBuf[slot]),
                                                       "%d", v);
                            if (numberLen[slot] < 0) numberLen[slot] = 0;
                        }
                        replacement = numberBuf[slot];
                        replLen     = (size_t)numberLen[slot];
                    }
                } else if (tokLen == 7 && memcmp(p + 1, "string", 6) == 0) {
                    char d = p[7];
                    const char *s = NULL;
                    if (d == '1') s = args->string1;
                    else if (d == '2') s = args->string2;
                    else if (d == '3') s = args->string3;
                    if (s) {
                        replacement = s;
                        replLen     = 0;
                        while (replLen < LANG_MSGARG_STRING_LEN &&
                               s[replLen] != '\0') replLen++;
                    }
                }

                if (replacement) {
                    appendBounded(dst, LANG_FMT_BUFFER_SIZE, &used,
                                  replacement, replLen, &truncated);
                    p = end + 1;
                    continue;
                }
            }
        }
        appendBounded(dst, LANG_FMT_BUFFER_SIZE, &used, p, 1, &truncated);
        p++;
    }

    if (truncated) {
        WB_LOG_WARN(WB_LOG_CAT_ASSET, "langGetTextFmt: id=%u rendered output exceeded "
                "LANG_FMT_BUFFER_SIZE=%d; result was clipped",
                (unsigned)id, LANG_FMT_BUFFER_SIZE);
    }

    return dst;
}
