// Reads the game's own "Highlight Items" search box from the UI tree: where
// it is (the TAKE button sits above it) and what the player typed.
//
// Copyright (C) Omer Faruk ARPA and POEFixer contributors.
// Licensed under the GNU General Public License v3.0 (see LICENSE).
#pragma once

#include "Languages.h"

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

namespace PluginSDK { struct Context; }

namespace QuickStashGame {

std::string TrimAscii(const std::string& s);

// The search box label as the game itself words it in the game language the host knows
// (ClientStrings StashPanelSearchLabel, desktop 371+): matched before the built-in
// spellings, so a client whose label is none of them is still found.
struct HostAnchor {
    std::string  folded;                          // FoldCase'd label; empty = none
    GameLanguage language = GameLanguage::Auto;   // the host's game language
};

HostAnchor MakeHostAnchor(const std::string& label, GameLanguage language);

// The language of a localized "Highlight Items" label, or -1 when `raw` is
// not such a label.
int MatchHighlightAnchor(const std::string& raw, const HostAnchor& host = {});

// True for the grey hint the box shows while it is empty ("Type keywords...").
bool IsPlaceholderText(const std::string& raw);

struct UiText {
    std::string text;
    float x = 0.0f;
    float y = 0.0f;
    int   node = -1;   // the element's place in the walk that found it
};

// One walk over visible UI elements: every element looked at with the one it was reached from.
struct UiWalk {
    struct Node {
        uintptr_t element = 0;
        int       parent = -1;          // index in `nodes`; -1 = where the walk began
        bool      visible = false;
        bool      unreadText = false;   // it has a text that is not in `texts`: too long, or no place on screen
    };
    std::vector<Node>   nodes;
    std::vector<UiText> texts;
    bool                budgetEnded = false;   // elements were left when the limit was reached

    std::vector<int> PathTo(int node) const;   // from the start of the walk down to `node`
};

// What the search field beside the label holds.
enum class SearchField {
    Unreadable,   // no label, no field beside it, a text that cannot be read, or several texts
    Empty,
    Typed,
};

struct PoeHighlight {
    std::string  filter;                 // trimmed search text ("" = take the whole tab)
    bool         found = false;          // TAKE may go by `filter`
    SearchField  field = SearchField::Unreadable;
    const char*  why = "";               // why the field is Unreadable (English, diagnostics)
    float        x = 0.0f;               // label's top-left, client pixels
    float        y = 0.0f;
    GameLanguage language = GameLanguage::Auto;  // from the label's spelling
    int          labelNode = -1;         // the label's place in the walk; -1 = no label
    int          nodesVisited = 0;
};

// Finds the label and reads the search field beside it. The search row holds the label and a box, and
// the box holds the field: only a text of an element in that box counts, wherever on the screen any
// other text stands (names of hideout people lie behind the stash window, in a narrow window the gold
// amount is at the same height). Since game version 1.0 an empty field has no text at all: then
// nothing is found and TAKE stays hidden, because a failed read looks the same. Only the grey hint
// proves an empty field, and then the whole tab is taken.
PoeHighlight SelectHighlight(const UiWalk& walk, const HostAnchor& host = {});

// SelectHighlight over the visible game UI (at most 6000 elements), several times a second. Once the
// field is read it keeps the way to the panel around it (never a text or a text element), and the
// next reads walk only that panel: what is typed, an emptied field and a second text in it are seen
// at once, a field somewhere else as soon as the panel is hidden or no longer holds a readable one,
// and the whole UI is looked at again every kFullWalkMs. One instance per thread; Reset() on an area
// change and when the stash closes.
class HighlightReader {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr int kFullWalkMs = 2000;

    PoeHighlight Read(const PluginSDK::Context* ctx, Clock::time_point now);
    void Reset() { m_path.clear(); }

private:
    std::vector<uintptr_t> m_path;     // the game UI's root ... the panel; empty = walk everything
    Clock::time_point m_fullWalkAt{};
};

// A text at the label's height or in its search row, with its distance from the label.
struct RowText {
    enum class Place { Field, Row, Elsewhere };   // in the search field, beside it in the row, not in the row
    UiText text;
    float  dx = 0.0f;
    float  dy = 0.0f;
    Place  place = Place::Elsewhere;
};

// One walk over the whole visible UI for the diagnostics.
struct UiCapture {
    PoeHighlight         poe;
    std::string          labelText;       // the label as the game shows it
    std::string          gameLabel;       // the label the host knows for the game's language ("" = unknown)
    std::vector<RowText> row;             // the search row's own texts first, then by distance
    std::vector<UiText>  texts;           // the label and its row, then the others up to the asked number
    size_t               textCount = 0;   // all texts of the walk
    bool                 budgetEnded = false;
};

UiCapture CaptureUi(const PluginSDK::Context* ctx, size_t maxTexts);

} // namespace QuickStashGame
