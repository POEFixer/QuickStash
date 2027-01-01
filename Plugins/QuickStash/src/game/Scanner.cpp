// Background reader for Quick Stash.
//
// Copyright (C) Omer Faruk ARPA and POEFixer contributors.
// Licensed under the GNU General Public License v3.0 (see LICENSE).
#include "Scanner.h"

#include "CopyText.h"
#include "ItemClasses.h"
#include "PanelDetector.h"
#include "PoeHighlight.h"
#include "TransferPlanner.h"

#include <Windows.h>

#include <exception>

namespace QuickStashGame {
namespace {

using Clock = std::chrono::steady_clock;

constexpr int kScanRequestMs     = 150;  // a fresh host inventory read at most this often
constexpr int kScanAnswerMs      = 40;   // the host's own thread answers a request within about this long
constexpr int kConfirmDelayMs    = 20;   // pass interval while a TAKE run waits for its tab
constexpr int kOpenPanelDelayMs  = 150;  // pass interval while the backpack is open
constexpr int kPendingDelayMs    = 50;   // while TAKE item texts are still being read
constexpr int kClosedDelayMs     = 250;  // backpack closed
constexpr int kIdleDelayMs       = 300;  // not in game / game in the background
constexpr int kHighlightReuseMs  = 300;  // reuse the search box read during fast passes
constexpr uint32_t kFaultBackoff = 10;   // consecutive faults before slowing down

long long MsSince(Clock::time_point t, Clock::time_point now) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(now - t).count();
}

// The clock of an inventory reading's ScanStamp (see TabReading in RunRules.h).
uint64_t SteadyMs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
}

// The guild stash tab that is selected; unknown when the panel is closed, the host cannot tell, or
// it is older than the call.
GuildTab ReadGuildTab(const PluginSDK::Context* ctx) {
    const PluginSDK::StashTabList tabs = ctx->Game.EnumerateStashTabs(PluginSDK::StashDomain::Guild);
    for (const PluginSDK::StashTab& tab : tabs.Tabs)
        if (tab.IsActive == 1) return GuildTab{tab.Index, tab.Name};
    return {};
}

} // namespace

void Scanner::Start(const PluginSDK::Context* ctx) {
    Stop();
    m_ctx = ctx;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stop = false;
        m_wake = true;
        m_latest = std::make_shared<const ScanSnapshot>();
    }
    m_seq = 0;
    m_nextDelayMs = 0;
    m_lastAreaCounter = 0;
    m_modLanguage = ModLanguage();
    m_modLanguageSet = false;
    m_run.store(RunKind::None, std::memory_order_relaxed);   // a disable may have cut a run short
    m_confirmRun.store(0, std::memory_order_relaxed);
    m_lastScanRequest = {};
    m_requested = false;
    m_guildOpen = false;
    m_askedForRun = 0;
    m_guildAskedMs = 0;
    m_guildBefore = GuildTab();
    m_textCache.Clear();
    m_query = SearchQuery();
    m_queryColumn = -2;
    m_gameHighlight.Reset();
    m_highlight.Reset();
    m_lastHighlight = PoeHighlight();
    m_lastHighlightOk = false;
    m_lastPassPending = false;
    m_faults.store(0, std::memory_order_relaxed);
    m_thread = std::thread([this] { Run(); });
}

void Scanner::Stop() {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stop = true;
    }
    m_cv.notify_all();
    if (m_thread.joinable()) m_thread.join();
    std::lock_guard<std::mutex> lock(m_mutex);
    m_latest = std::make_shared<const ScanSnapshot>();
}

std::shared_ptr<const ScanSnapshot> Scanner::Latest() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_latest;
}

void Scanner::SetOptions(bool takeEnabled, bool readMods, int languageSetting, bool useGameHighlight) {
    m_takeEnabled.store(takeEnabled, std::memory_order_relaxed);
    m_readMods.store(readMods, std::memory_order_relaxed);
    m_languageSetting.store(languageSetting, std::memory_order_relaxed);
    m_useGameHighlight.store(useGameHighlight, std::memory_order_relaxed);
}

void Scanner::SetDisplaySize(float w, float h) {
    m_displayW.store(w, std::memory_order_relaxed);
    m_displayH.store(h, std::memory_order_relaxed);
}

void Scanner::BeginRun(bool take, bool confirmTab) {
    const bool confirm = take && confirmTab;
    if (confirm && ++m_confirmRuns == 0) m_confirmRuns = 1;   // 0 is "none"
    m_confirmRun.store(confirm ? m_confirmRuns : 0, std::memory_order_relaxed);
    m_run.store(take ? RunKind::Take : RunKind::Transfer, std::memory_order_relaxed);
    if (confirm) Wake();
}

void Scanner::TabConfirmed() {
    m_confirmRun.store(0, std::memory_order_relaxed);
}

void Scanner::EndRun() {
    m_confirmRun.store(0, std::memory_order_relaxed);
    m_run.store(RunKind::None, std::memory_order_relaxed);
    Wake();
}

void Scanner::Wake() {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_wake = true;
    }
    m_cv.notify_all();
}

void Scanner::Publish(std::shared_ptr<ScanSnapshot> snap) {
    snap->seq = ++m_seq;
    snap->at = Clock::now();
    snap->textCacheSize = m_textCache.Size();
    std::shared_ptr<const ScanSnapshot> frozen = std::move(snap);
    std::lock_guard<std::mutex> lock(m_mutex);
    m_latest = std::move(frozen);
}

void Scanner::PublishInactive() {
    // A fresh one every pass keeps the age shown in Diagnostics meaningful.
    Publish(std::make_shared<ScanSnapshot>());
}

// The next host reading may be asked for at `at`. A run that waits for its tab asks at once, one time.
bool Scanner::ScanDue(Clock::time_point at) const {
    const uint32_t waiting = m_confirmRun.load(std::memory_order_relaxed);
    if (waiting != 0 && waiting != m_askedForRun) return true;
    return m_lastScanRequest.time_since_epoch().count() == 0 || MsSince(m_lastScanRequest, at) >= kScanRequestMs;
}

void Scanner::Run() {
    uint32_t consecutive = 0;
    bool reported = false;
    for (;;) {
        // The host reads the inventories on its own thread, so a pass is two steps: ask, and
        // kScanAnswerMs later take the answer. Taken at once it would be the previous answer.
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            int delay = m_nextDelayMs;
            const int ask = delay - kScanAnswerMs;
            if (ask > 0 && ScanDue(Clock::now() + std::chrono::milliseconds(ask))) delay = ask;
            m_cv.wait_for(lock, std::chrono::milliseconds(delay), [this] { return m_stop || m_wake; });
            if (m_stop) break;
            m_wake = false;
        }
        m_requested = false;
        GuardedSeh(this, &Scanner::RequestCpp);
        if (m_requested) {
            const int answer = m_confirmRun.load(std::memory_order_relaxed) != 0 ? kConfirmDelayMs : kScanAnswerMs;
            std::unique_lock<std::mutex> lock(m_mutex);
            if (m_cv.wait_for(lock, std::chrono::milliseconds(answer), [this] { return m_stop; })) break;
        }
        if (GuardedSeh(this, &Scanner::PassCpp) != 0) {
            m_faults.fetch_add(1, std::memory_order_relaxed);
            ++consecutive;
            m_textCache.Clear();
            m_gameHighlight.Reset();
            m_highlight.Reset();
            if (consecutive >= kFaultBackoff) {
                if (!reported && m_ctx) {
                    m_ctx->Log.Error("Quick Stash: the background reader keeps failing; retrying every 2 s");
                    reported = true;
                }
                m_nextDelayMs = 2000;
            } else {
                m_nextDelayMs = kClosedDelayMs;
            }
            try { PublishInactive(); } catch (...) {}
        } else {
            consecutive = 0;
        }
    }
}

int Scanner::GuardedSeh(Scanner* self, void (Scanner::*step)()) {
    __try {
        (self->*step)();
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 1;
    }
}

// The first step of a pass: asks the host for a fresh reading when one is due.
__declspec(noinline) void Scanner::RequestCpp() {
    try {
        const PluginSDK::Context* ctx = m_ctx;
        if (!ctx || !ctx->Game.IsInGame() || !ctx->Game.IsForeground()) return;
        const auto now = Clock::now();
        if (!ScanDue(now)) return;
        const uint32_t waiting = m_confirmRun.load(std::memory_order_relaxed);
        if (waiting != 0 && waiting != m_askedForRun) {
            // Read before the request: the same tab after the answer means no switch in between.
            m_guildBefore = m_guildOpen ? ReadGuildTab(ctx) : GuildTab();
            m_guildAskedMs = SteadyMs();
            m_askedForRun = waiting;
        }
        ctx->Inventory.Scan(-1);
        m_lastScanRequest = now;
        m_requested = true;
    } catch (...) {
    }
}

__declspec(noinline) void Scanner::PassCpp() {
    try {
        const PluginSDK::Context* ctx = m_ctx;
        if (!ctx) { m_nextDelayMs = kIdleDelayMs; return; }
        const auto t0 = Clock::now();

        if (!ctx->Game.IsInGame()) {
            m_textCache.Clear();
            m_gameHighlight.Reset();
            PublishInactive();
            m_nextDelayMs = kIdleDelayMs;
            return;
        }
        if (!ctx->Game.IsForeground()) {
            m_gameHighlight.Reset();
            PublishInactive();
            m_nextDelayMs = kIdleDelayMs;
            return;
        }

        const uint64_t area = ctx->Game.GetAreaChangeCounter();
        if (area != m_lastAreaCounter) {
            m_lastAreaCounter = area;
            m_textCache.Clear();
            m_gameHighlight.Reset();
            m_highlight.Reset();
        }

        const std::vector<PluginSDK::Inventory> all = ctx->Inventory.GetAll();

        float w = m_displayW.load(std::memory_order_relaxed);
        float h = m_displayH.load(std::memory_order_relaxed);
        if (w <= 0.0f || h <= 0.0f) {
            const PluginSDK::ScreenSize s = ctx->Game.GetScreenSize();
            w = static_cast<float>(s.Width);
            h = static_cast<float>(s.Height);
        }

        auto snap = std::make_shared<ScanSnapshot>();
        snap->active = true;
        const PluginSDK::Inventory* bp = FindMainInventory(ctx, all);
        if (bp) {
            snap->hasBackpack = true;
            snap->backpack = *bp;
            snap->backpackFreeCells = FreeCells(*bp);
        }
        const RunKind run = m_run.load(std::memory_order_relaxed);
        const uint32_t waiting = run == RunKind::Take ? m_confirmRun.load(std::memory_order_relaxed) : 0;
        const bool confirming = waiting != 0;
        if (!bp || !bp->Grid.Valid) {
            m_guildOpen = false;
            m_gameHighlight.Reset();
            m_highlight.Reset();
            snap->passMs = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
            Publish(std::move(snap));
            m_nextDelayMs = confirming ? kConfirmDelayMs : kClosedDelayMs;
            return;
        }

        const PluginSDK::Inventory* stash = FindOpenStashAny(ctx, all, bp->InventoryId, w, h);
        TabReading& tab = snap->stash;
        if (stash) {
            tab.open = true;
            tab.isGuild = IsGuildStashInventory(*stash);
            tab.id = stash->InventoryId;
            tab.address = stash->Address;
            snap->stashItemCount = static_cast<int>(stash->Items.size());
        }
        m_guildOpen = tab.isGuild;
        if (confirming && stash && waiting == m_askedForRun) {
            // One publication with its time; the listing above may come from the one before it. Before
            // this run's own request m_guildBefore is an earlier run's: such a pass says nothing.
            const PluginSDK::InventorySnapshot read = ctx->Inventory.ReadSnapshot(stash->InventoryId);
            tab.dated = true;
            // A stamp from the future is no steady-clock time: this host cannot date its readings.
            tab.datable = read.Supported && !(read.Ready && read.ScanStamp > SteadyMs());
            tab.askedAtMs = m_guildAskedMs;
            tab.guildBefore = m_guildBefore;
            if (read.Ready && TabOnScreen(read.Value, w, h)) {
                tab.readAtMs = read.ScanStamp;
                tab.address = read.Value.Address;
            }
        }
        if (run == RunKind::Take && tab.isGuild) tab.guild = ReadGuildTab(ctx);

        m_nextDelayMs = confirming ? kConfirmDelayMs : kOpenPanelDelayMs;
        if (stash && run == RunKind::None && m_takeEnabled.load(std::memory_order_relaxed)) {
            const bool reuse = m_lastHighlightOk && MsSince(m_lastHighlightAt, t0) < kHighlightReuseMs &&
                               m_lastPassPending;
            if (!reuse) {
                m_lastHighlight = m_highlight.Read(ctx, t0);
                m_lastHighlightAt = t0;
                m_lastHighlightOk = true;
            }
            const PoeHighlight& poe = m_lastHighlight;
            snap->takeScanned = true;
            snap->highlightFound = poe.found;
            snap->searchField = poe.field;
            snap->highlightX = poe.x;
            snap->highlightY = poe.y;
            snap->filter = poe.filter;
            snap->language = poe.language;
            snap->uiNodesVisited = poe.nodesVisited;
            if (poe.found) {
                ModLanguage language =
                    ResolveModLanguage(ctx, m_languageSetting.load(std::memory_order_relaxed), poe.language);
                if (!m_modLanguageSet || !(language == m_modLanguage)) {
                    m_modLanguage = std::move(language);
                    m_modLanguageSet = true;
                    m_textCache.Clear();
                }
                const int column =
                    m_modLanguage.Localized() ? ItemClassLanguageColumn(m_modLanguage.hostName) : -1;
                if (poe.filter != m_query.Raw() || column != m_queryColumn) {
                    const SearchFilters filters = MakeSearchFilters(column);
                    m_query = SearchQuery(poe.filter, &filters);
                    m_queryColumn = column;
                }
                // The game is asked about every typed text, also one that is no term yet ("!"); only a
                // blank box has no result.
                GameHighlightResult game;
                const bool tryGame = m_useGameHighlight.load(std::memory_order_relaxed) && !m_query.RawEmpty();
                if (tryGame) {
                    std::vector<uintptr_t> onScreen;
                    onScreen.reserve(stash->Items.size());
                    for (const auto& item : stash->Items)
                        if (item.Address && ResolveItemRect(*stash, item, w, h)) onScreen.push_back(item.Address);
                    game = m_gameHighlight.Read(ctx, onScreen, poe.filter, t0);
                } else {
                    m_gameHighlight.Reset();
                    game.why = m_query.RawEmpty() ? "no search text" : "turned off in the settings";
                }
                WithdrawSelection sel = SelectWithdrawTargets(ctx, *stash, w, h, m_textCache, m_query,
                                                              m_readMods.load(std::memory_order_relaxed),
                                                              m_modLanguage, tryGame ? &game : nullptr);
                snap->takeRects = std::move(sel.rects);
                snap->takeQty = sel.totalQty;
                snap->takePending = sel.pending;
                snap->takeFromGame = tryGame && game.verdict != GameVerdict::Unavailable;
                snap->gameItemsOnScreen = game.itemsOnScreen;
                snap->gameItemsWithElement = game.itemsWithElement;
                snap->gameWhy = game.why;
                // While the game decides, the search box is read afresh every pass (no reuse) at the
                // normal cadence: a stale text must never settle the game's states.
                if (sel.pending && !snap->takeFromGame) m_nextDelayMs = kPendingDelayMs;
            } else {
                m_gameHighlight.Reset();
            }
        } else {
            m_gameHighlight.Reset();   // stash closed, a run going, TAKE off: start over next time
            m_highlight.Reset();
        }
        m_lastPassPending = snap->takePending && !snap->takeFromGame;

        snap->passMs = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
        Publish(std::move(snap));
    } catch (const std::exception&) {
        m_lastHighlightOk = false;
        m_gameHighlight.Reset();
        m_highlight.Reset();
        m_nextDelayMs = kClosedDelayMs;
    } catch (...) {
        m_lastHighlightOk = false;
        m_gameHighlight.Reset();
        m_highlight.Reset();
        m_nextDelayMs = kClosedDelayMs;
    }
}

} // namespace QuickStashGame
