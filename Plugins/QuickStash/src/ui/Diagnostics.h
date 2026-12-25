// The collapsed Diagnostics card: one-click capture of what the plugin sees (inventories, the open
// tab's searchable text, the game's search box, a shareable text report). It reads the game only when
// the player presses Capture. The card's texts follow the program language; the captured values and
// the text report stay as read (English labels), for bug reports.
//
// Copyright (C) Omer Faruk ARPA and POEFixer contributors.
// Licensed under the GNU General Public License v3.0 (see LICENSE).
#pragma once

#include "../game/PoeHighlight.h"
#include "../game/Scanner.h"

#include <filesystem>
#include <string>
#include <vector>

namespace PluginSDK { struct Context; }

namespace QuickStashUi {

struct DiagInventoryRow {
    int id = 0;
    std::string name;
    int total = 0;
    int screenValid = 0;
    int onScreen = 0;
    bool gridValid = false;
    bool gridOnScreen = false;
    float gridX = 0.0f;
    float gridY = 0.0f;
    float cellSize = 0.0f;
    int boxesX = 0;
    int boxesY = 0;
};

struct DiagItemRow {
    int slotX = 0;
    int slotY = 0;
    std::string baseName;
    std::string uniqueName;
    std::string path;
    std::string directBase;
    // itemClass, facts and modText hold '\n'-led lines; OneLine() joins them with '|' for display.
    std::string itemClass;  // the class lines TAKE searches ("" = not in the table)
    std::string facts;      // the copy text lines the plugin rebuilds (rarity, item level, ...)
    int gameState = -1;     // AgreedState of the item's elements (GameHighlight.h; -1: none, or no agreement)
    std::string gameText;   // the game's own search text of the item ("" = no element or not built yet)
    std::string modText;
    std::string aggregated; // "key:value " pairs
    bool corrupted = false;
};

struct DiagCapture {
    bool valid = false;
    float displayW = 0.0f;
    float displayH = 0.0f;
    int inventoryCount = 0;
    std::string backpack;
    std::string tabSummary;
    std::vector<DiagInventoryRow> inventories;
    std::vector<DiagItemRow> items;
    int filterColumn = -1;            // the language column the search filters were built for
    int gameElements = 0;             // on-screen items of the tab with a game element
    int gameItemsOnScreen = 0;
    std::string takeSource;           // whose search the last reading followed, and why (English)
    QuickStashGame::PoeHighlight poe;
    std::vector<QuickStashGame::UiText> uiTexts;
    int uiVisited = 0;
    std::string report;
};

struct DiagnosticsState {
    DiagCapture capture;
    // The last "Copy text report", worded when drawn (in the program language).
    enum class CopyStatus { None, Saved, NotSaved };
    CopyStatus copy = CopyStatus::None;
    size_t copiedBytes = 0;
};

// Reads everything once (render thread, on request only). `live`: the background reader's last
// reading, for what TAKE went by.
DiagCapture CaptureDiagnostics(const PluginSDK::Context* ctx, const char* version, float displayW, float displayH,
                               int languageSetting, const QuickStashGame::ScanSnapshot* live);

void DrawDiagnosticsCard(const PluginSDK::Context* ctx, DiagnosticsState& state, const char* version,
                         const std::filesystem::path& pluginDir, const QuickStashGame::ScanSnapshot* live,
                         uint32_t readerFaults, int languageSetting);

} // namespace QuickStashUi
