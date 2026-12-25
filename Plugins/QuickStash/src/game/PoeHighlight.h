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
    int   node = -1;   // the element's place in the walk that found it (HighlightReader)
};

struct PoeHighlight {
    std::string  filter;                 // trimmed search text ("" = take the whole tab)
    bool         found = false;          // box located and its text read unambiguously
    float        x = 0.0f;               // label's top-left, client pixels
    float        y = 0.0f;
    GameLanguage language = GameLanguage::Auto;  // from the label's spelling
    int          nodesVisited = 0;
};

// Chooses the label and the search text among the visible UI texts. The text
// nearest to the right of the label on its row is the search; several
// different texts there, or text plus the empty-box hint, leave the result
// not found (TAKE then stays hidden rather than guessing). `usedNodes`: UiText::node
// of the label (first), the search text and the hints.
PoeHighlight SelectHighlight(const std::vector<UiText>& texts, const HostAnchor& host = {},
                             std::vector<int>* usedNodes = nullptr);

// Walks the visible game UI (at most 6000 elements) and applies SelectHighlight.
PoeHighlight ReadPoeHighlight(const PluginSDK::Context* ctx);

// ReadPoeHighlight for a caller that asks several times a second. Once the box is found it keeps
// the way to the panel around it (never a text or a text element), and the next reads walk only
// that panel: what is typed, the empty box's hint and a second text beside it are seen at once, a
// box somewhere else as soon as the panel is hidden or no longer holds a readable box, and the
// whole UI is looked at again every kFullWalkMs. One instance per thread; Reset() on an area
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

// The texts ReadPoeHighlight looks at (diagnostics), at most `maxTexts`.
std::vector<UiText> CollectUiTexts(const PluginSDK::Context* ctx, size_t maxTexts, int* visited = nullptr);

} // namespace QuickStashGame
