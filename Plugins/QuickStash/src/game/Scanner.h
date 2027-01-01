// Background reader: inventories, the open tab, the game's search box and
// the TAKE selection are read on a plugin-owned thread and published as an
// immutable snapshot, so the overlay frame only draws.
//
// Copyright (C) Omer Faruk ARPA and POEFixer contributors.
// Licensed under the GNU General Public License v3.0 (see LICENSE).
#pragma once

#include "GameHighlight.h"
#include "Languages.h"
#include "PoeHighlight.h"
#include "RunRules.h"
#include "TextMatch.h"
#include "WithdrawPlanner.h"
#include "../../../../POEFixer/plugin_sdk/PluginSDK.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace QuickStashGame {

struct ScanSnapshot {
    uint64_t seq = 0;
    std::chrono::steady_clock::time_point at{};
    bool active = false;               // in game, game in front, listing read

    bool hasBackpack = false;          // backpack found (its Grid.Valid = panel open)
    PluginSDK::Inventory backpack;
    int  backpackFreeCells = 0;

    TabReading stash;                  // the open storage tab
    int  stashItemCount = 0;

    bool takeScanned = false;          // search box and selection read this pass
    bool highlightFound = false;       // TAKE may go by `filter`
    SearchField searchField = SearchField::Unreadable;
    float highlightX = 0.0f;
    float highlightY = 0.0f;
    std::string filter;
    GameLanguage language = GameLanguage::Auto;
    std::vector<ScreenRect> takeRects;
    int  takeQty = 0;
    bool takePending = false;
    bool takeFromGame = false;         // the game's own highlight decided (else the plugin's search)
    int  gameItemsOnScreen = 0;        // the game's result: items on screen / with an element
    int  gameItemsWithElement = 0;
    std::string gameWhy;               // why the game's result was not used (English, diagnostics)

    // Diagnostics.
    int    uiNodesVisited = 0;
    double passMs = 0.0;
    size_t textCacheSize = 0;
};

class Scanner {
public:
    Scanner() = default;
    Scanner(const Scanner&) = delete;
    Scanner& operator=(const Scanner&) = delete;
    ~Scanner() { Stop(); }

    void Start(const PluginSDK::Context* ctx);
    void Stop();  // joins the thread; safe to call twice

    std::shared_ptr<const ScanSnapshot> Latest() const;

    // Inputs from the render thread.
    void SetOptions(bool takeEnabled, bool readMods, int languageSetting, bool useGameHighlight);
    void SetDisplaySize(float w, float h);

    // A run began: nothing is searched for TAKE until EndRun. `take`: the snapshots also name the open
    // guild tab. `confirmTab`: a host reading is asked for at once and snapshots come faster; from that
    // request on they say when the host took the reading (TabReading::dated), until TabConfirmed().
    void BeginRun(bool take, bool confirmTab);
    void TabConfirmed();
    void EndRun();

    uint32_t FaultCount() const { return m_faults.load(std::memory_order_relaxed); }

private:
    void Run();
    void Wake();
    bool ScanDue(std::chrono::steady_clock::time_point at) const;
    void RequestCpp();
    void PassCpp();
    static int GuardedSeh(Scanner* self, void (Scanner::*step)());
    void Publish(std::shared_ptr<ScanSnapshot> snap);
    void PublishInactive();

    const PluginSDK::Context* m_ctx = nullptr;
    std::thread m_thread;
    mutable std::mutex m_mutex;              // guards m_latest, m_stop, m_wake
    std::condition_variable m_cv;
    bool m_stop = false;
    bool m_wake = false;
    std::shared_ptr<const ScanSnapshot> m_latest;

    std::atomic<bool>  m_takeEnabled{true};
    std::atomic<bool>  m_readMods{true};
    std::atomic<int>   m_languageSetting{0};
    std::atomic<bool>  m_useGameHighlight{true};
    std::atomic<float> m_displayW{0.0f};
    std::atomic<float> m_displayH{0.0f};
    enum class RunKind { None, Transfer, Take };
    std::atomic<RunKind> m_run{RunKind::None};
    std::atomic<uint32_t> m_confirmRun{0};   // the run that waits for its tab; 0 = none does
    std::atomic<uint32_t> m_faults{0};
    uint32_t m_confirmRuns = 0;              // render thread: numbers the runs that wait for their tab

    // Worker-thread state.
    uint64_t m_seq = 0;
    int      m_nextDelayMs = 150;
    uint64_t m_lastAreaCounter = 0;
    ModLanguage m_modLanguage;       // the language the cached item texts were built in
    bool        m_modLanguageSet = false;
    std::chrono::steady_clock::time_point m_lastScanRequest{};
    bool     m_requested = false;           // RequestCpp asked the host for a reading
    bool     m_guildOpen = false;           // the last pass saw a guild tab
    // Set once per run, at its first request, and kept by the later ones: a host that needs longer for
    // a reading than the time between two requests would never catch up with a moving time.
    uint32_t m_askedForRun = 0;             // the run (m_confirmRun) the two below belong to
    uint64_t m_guildAskedMs = 0;            // when m_guildBefore was read
    GuildTab m_guildBefore;
    ItemTextCache m_textCache;
    SearchQuery   m_query;
    int           m_queryColumn = -2;       // the language column m_query's filters were built for
    GameHighlightReader m_gameHighlight;
    HighlightReader m_highlight;
    PoeHighlight  m_lastHighlight;
    std::chrono::steady_clock::time_point m_lastHighlightAt{};
    bool          m_lastHighlightOk = false;
    bool          m_lastPassPending = false;
};

} // namespace QuickStashGame
