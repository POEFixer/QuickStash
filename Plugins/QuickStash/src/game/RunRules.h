// The rules a run (Transfer or TAKE) stops by, apart from the clicks themselves: what happens around
// the game, and whether the stash tab a TAKE was started on is still the open one. Pure logic, no
// host calls, so tests/test_logic.cpp covers it.
//
// Copyright (C) Omer Faruk ARPA and POEFixer contributors.
// Licensed under the GNU General Public License v3.0 (see LICENSE).
#pragma once

#include <cstdint>
#include <string>

namespace QuickStashGame {

// ---- Stops that hold whatever the settings say --------------------------------------------------

// Read once per frame while a run is going.
struct RunSurroundings {
    bool hostAutomation = false;  // POEFixer itself drives the mouse (trade, Manual Buy, auto-stash)
    bool foreground = true;       // the game window is in front
    bool menuOpen = false;        // the POEFixer menu is open
    bool inGame = true;           // a character is in an area
    bool areaChanged = false;     // another area than the one the run started in
};

enum class RunStop { None, HostAutomation, NotInFront, MenuOpened, LeftGame, AreaChanged };

inline RunStop StopFor(const RunSurroundings& around) {
    if (around.hostAutomation) return RunStop::HostAutomation;
    if (!around.foreground) return RunStop::NotInFront;
    if (around.menuOpen) return RunStop::MenuOpened;
    if (!around.inGame) return RunStop::LeftGame;
    if (around.areaChanged) return RunStop::AreaChanged;
    return RunStop::None;
}

// The cursor goes back to where it was only while it is the player's: not in another program, and
// not under the program's own automation.
inline bool RestoresCursor(RunStop stop) {
    return stop != RunStop::HostAutomation && stop != RunStop::NotInFront;
}

// The log line of a stop (English, like every log line).
inline const char* RunStopLog(RunStop stop) {
    switch (stop) {
        case RunStop::HostAutomation: return "Quick Stash: cancelled (POEFixer's own automation started)";
        case RunStop::NotInFront:     return "Quick Stash: cancelled (game no longer in front)";
        case RunStop::MenuOpened:     return "Quick Stash: cancelled (POEFixer menu opened)";
        case RunStop::LeftGame:       return "Quick Stash: cancelled (no longer in game)";
        case RunStop::AreaChanged:    return "Quick Stash: cancelled (area changed)";
        default:                      return nullptr;
    }
}

// ---- The stash tab of a TAKE run ----------------------------------------------------------------

// The guild stash tab the game shows. Every guild tab is published under one inventory id, so the
// tab itself is told by its place in the tab list and its name.
struct GuildTab {
    int index = -1;    // -1: the host cannot tell which tab is selected
    std::string name;

    bool Known() const { return index >= 0; }
    bool operator==(const GuildTab&) const = default;
};

// True when both tabs are known and are not the same one; an unknown tab says nothing.
inline bool OtherGuildTab(const GuildTab& a, const GuildTab& b) {
    return a.Known() && b.Known() && !(a == b);
}

// The tab whose item positions a TAKE run clicks.
struct TakeTab {
    int       id = -1;        // inventory id
    uintptr_t address = 0;    // the listing's container address (guild tabs: another tab, another address)
    GuildTab  guild;          // set once the tab is confirmed; own tabs have an id each
};

// What a reading says about the open tab.
//
// The two times are compared with the press, so both are steady-clock milliseconds. For readAtMs that
// is more than the plugin SDK promises: it calls InventorySnapshot::ScanStamp an opaque token. Every
// host so far stamps a reading with the steady clock, in milliseconds, at its start. One that stamps
// it otherwise shows either as a time in the future (datable = false: the tab is told by its id
// alone) or as a TAKE that is always given up after kTakeConfirmMaxMs.
struct TabReading {
    bool      open = false;           // a storage tab with items is on screen
    int       id = -1;
    uintptr_t address = 0;
    bool      isGuild = false;
    GuildTab  guild;                  // read after the items, only during a TAKE run

    // Only while a run waits for its tab to be confirmed, from its first request on:
    bool      dated = false;          // the fields below were read, for this run
    bool      datable = false;        // the host can tell when it read a tab (older hosts cannot)
    uint64_t  readAtMs = 0;           // when it began reading this tab's items; 0 = not read yet
    uint64_t  askedAtMs = 0;          // when guildBefore was read, before the run's first request
    GuildTab  guildBefore;
};

enum class TabVerdict { Wait, Same, Other };

// A TAKE that has no answer this long after the press is given up. The host may have to end the
// reading it is in and then needs a whole one, and a full tab on a slow PC takes its time.
inline constexpr int kTakeConfirmMaxMs = 1000;

// Before the first click of a TAKE run. The positions it was started with may be a few hundred
// milliseconds older than the press, and the player may have switched the tab in between: only a
// reading that began after the press shows which tab is open now. Wait: ask again.
inline TabVerdict ConfirmTakeTab(const TakeTab& tab, uint64_t pressedAtMs, const TabReading& seen) {
    if (!seen.dated || !seen.open) return TabVerdict::Wait;
    if (seen.id != tab.id) return TabVerdict::Other;
    if (!seen.datable) return TabVerdict::Same;   // an older host: as much as can be told
    if (seen.readAtMs < pressedAtMs) return TabVerdict::Wait;
    if (seen.isGuild) {
        if (seen.readAtMs < seen.askedAtMs) return TabVerdict::Wait;   // guildBefore is older than the items
        if (tab.address != 0 && seen.address != 0 && seen.address != tab.address) return TabVerdict::Other;
        // Switched between the reading and the look at the tab list.
        if (OtherGuildTab(seen.guildBefore, seen.guild)) return TabVerdict::Other;
    }
    return TabVerdict::Same;
}

// During the run: is the confirmed tab still the open one? The container address is no evidence
// here: the game may rebuild it while items leave the tab.
inline bool TakeTabStillOpen(const TakeTab& tab, const TabReading& seen) {
    return seen.open && seen.id == tab.id && !OtherGuildTab(tab.guild, seen.guild);
}

} // namespace QuickStashGame
