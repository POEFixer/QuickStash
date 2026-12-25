// Quick Stash: one-click Ctrl+click transfer between the backpack and the
// open storage panel (Transfer), and back out of the stash by the game's own
// search (TAKE).
//
// Originally created by Omer Faruk ARPA (https://github.com/omrfarukarpa/poefixer-quickstash).
// Maintained by POEFixer since October 2026.
// Licensed under the GNU General Public License v3.0 (see LICENSE).
#include "../../../POEFixer/plugin_sdk/PluginSDK.h"
#include "lang_en.generated.h"   // the embedded English: once per DLL, after PluginSDK.h

#include "Settings.h"
#include "game/PanelDetector.h"
#include "game/RunRules.h"
#include "game/Scanner.h"
#include "game/TransferPlanner.h"
#include "game/TransferState.h"
#include "ui/Diagnostics.h"
#include "ui/Overlay.h"
#include "ui/SettingsUi.h"

#include <imgui.h>
#include "../../../POEFixer/plugin_sdk/PluginUi.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// Plugin info: the host checks it before CreatePlugin; the publish tool reads it.
POEFIXER_PLUGIN_INFO(
    "QuickStash",
    "Quick Stash",
    "1.5.4",
    "Omer Faruk ARPA, POEFixer",
    "One-click Transfer from your backpack into the open stash, vendor or trade window, and TAKE from the stash by the game's own item search.")

// Fills Dear ImGui's word-wrap character classes; declared in imgui_internal.h,
// which this plugin does not otherwise need.
IMGUI_API void ImTextInitClassifiers();

namespace {

namespace I18n = PluginSDK::I18n;
using Clock = std::chrono::steady_clock;

constexpr long long kSnapshotMaxAgeMs   = 1000;  // older readings count as "nothing known"
constexpr long long kTakeStartMaxAgeMs  = 500;   // TAKE starts only from a recent selection
constexpr long long kBackpackFullMs     = 1500;  // TAKE stops after the bag stays full this long
constexpr float     kTransferGapPx      = 16.0f; // gap between the Transfer button and the grid (at scale 1)
constexpr auto      kLoadRetryEvery     = std::chrono::seconds(2);   // a settings file that could not be read
constexpr int       kLoadRetries        = 15;

constexpr const char* kTakeNotReady = "Quick Stash: TAKE ignored (the selection is being refreshed, click again)";

long long MsSince(Clock::time_point t) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t).count();
}

// The clock of TabReading::readAtMs (RunRules.h).
uint64_t SteadyMs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
}

// Binds the host's ImGui context. This DLL carries its own copy of Dear ImGui,
// whose word-wrap character classes are filled only where a font atlas is built
// (in the host's copy): without this call text wrapped by this DLL breaks in the
// middle of words. Cheap after the first call.
void BindImGui(void* context) {
    if (!context) return;
    ImGui::SetCurrentContext(static_cast<ImGuiContext*>(context));
    ImTextInitClassifiers();
}

bool Usable(const std::shared_ptr<const QuickStashGame::ScanSnapshot>& s, long long maxAgeMs = kSnapshotMaxAgeMs) {
    return s && s->active && s->seq != 0 && MsSince(s->at) <= maxAgeMs;
}

} // namespace

class QuickStashPlugin : public PluginSDK::Plugin {
public:
    ~QuickStashPlugin() override {
        m_scanner.Stop();
        m_transfer.Abort(false);
    }

    const char* GetName() const override { return "Quick Stash"; }

    bool WantsOverlay() const override { return m_active; }

    void OnEnable(bool) override {
        if (!HostCompatible()) {
            ctx()->Log.Error("Quick Stash: this POEFixer version is not compatible; the plugin stays off");
            return;
        }
        BindImGui(ctx()->ImGuiContext);
        EnsureLoaded();
        PushOptions();
        m_scanner.Start(ctx());
        auto& events = const_cast<PluginSDK::EventsService&>(ctx()->Events);
        m_frameToken = events.OnFrame([this] { OnFrameTick(); });
        ResetClickTrackers();
        m_active = true;
    }

    void OnDisable() override {
        m_active = false;
        m_transfer.Abort();
        if (m_frameToken.Valid()) {
            auto& events = const_cast<PluginSDK::EventsService&>(ctx()->Events);
            events.Unsubscribe(m_frameToken);
            m_frameToken = {};
        }
        m_scanner.Stop();
        m_capturePending = false;
        m_captureApplied = false;
        ctx()->Overlay.SetWantsOverlayInput(false);
        m_diagnostics = {};
        SaveSettings();
    }

    void SaveSettings() override {
        if (m_loaded) m_settings.Save(DirectoryPath());
        m_dirty = false;
    }

    void DrawSettings() override {
        if (!ctx()->ImGuiContext) return;
        BindImGui(ctx()->ImGuiContext);
        EnsureLoaded();
        RetryUnreadSettings();

        std::shared_ptr<const QuickStashGame::ScanSnapshot> live;
        if (m_active) live = m_scanner.Latest();
        if (QuickStashUi::DrawSettingsTab(m_settings, m_ui, live.get(), m_transfer.IsRunning())) {
            m_dirty = true;
            m_loadRetriesLeft = 0;   // the player's choice wins over a later read of the file
            PushOptions();
        }
        // Save once the edit ends (not on every frame of a slider drag).
        if (m_dirty && !ImGui::IsAnyItemActive()) SaveSettings();

        QuickStashUi::DrawDiagnosticsCard(ctx(), m_diagnostics, PluginSDK_GetInfo()->version, DirectoryPath(), live.get(),
                                          m_scanner.FaultCount(), m_settings.modLanguage);
        ImGui::Spacing();
        PluginUi::Hint("Originally created by Omer Faruk ARPA. Maintained by POEFixer. GPL-3.0.");
        ImGui::Spacing();
    }

    void DrawUI() override {
        if (!m_active) return;
        BindImGui(ctx()->ImGuiContext);
        m_drewThisFrame = true;
        const ImGuiIO& io = ImGui::GetIO();
        m_scanner.SetDisplaySize(io.DisplaySize.x, io.DisplaySize.y);

        if (!ctx()->Game.IsInGame() || !ctx()->Game.IsForeground()) {
            ReleaseOverlayInput();
            return;
        }

        if (m_transfer.IsRunning()) {
            ReleaseOverlayInput();
            const int total = m_transfer.ProgressTotal();
            const std::string done = std::to_string(std::min(m_transfer.ProgressIndex(), total));
            const std::string all = std::to_string(total);
            const std::string line =
                m_transfer.IsWithdrawMode()
                    ? I18n::TrF("progress_taking", { { "done", done }, { "total", all } })
                    : I18n::TrF("progress_transferring", { { "done", done }, { "total", all } });
            QuickStashOverlay::DrawProgress(ImGui::GetBackgroundDrawList(), m_progressPos, m_progressMetrics,
                                            line.c_str(), m_transfer.ProgressIndex(), total,
                                            m_settings.cancelOnRightClick ? I18n::Tr("progress_cancel_hint") : nullptr);
            return;
        }

        const auto snap = m_scanner.Latest();
        if (!Usable(snap) || !snap->hasBackpack || !snap->backpack.Grid.Valid || snap->backpack.Grid.CellSize <= 0.0f) {
            ReleaseOverlayInput();
            return;
        }
        const PluginSDK::Inventory& bp = snap->backpack;
        const QuickStashOverlay::Metrics m = QuickStashOverlay::MakeMetrics(bp.Grid.CellSize, m_settings.OverlayScale());
        // No run beside the menu, and none while POEFixer's own automation drives the mouse.
        const bool blocked = ctx()->Game.IsMenuVisible() || ctx()->Game.IsHostAutomationActive();

        const int transferCount = QuickStashGame::CountTransferable(bp, m_settings);
        char transferCountText[16];
        std::snprintf(transferCountText, sizeof(transferCountText), "%d", transferCount);
        QuickStashOverlay::ButtonLook tlook;
        tlook.label = I18n::Tr("button_transfer");
        tlook.secondary = transferCountText;
        tlook.enabled = !blocked && transferCount > 0;
        const ImVec2 tpos(bp.Grid.GridScreenX + m_settings.buttonOffsetX,
                          bp.Grid.GridScreenY - m.height - std::round(kTransferGapPx * m.scale) + m_settings.buttonOffsetY);

        const bool showTake = m_settings.showTakeButton && snap->stash.open && snap->takeScanned && snap->highlightFound;
        const int takeCount = static_cast<int>(snap->takeRects.size());
        const std::string takeLabel =
            snap->stash.isGuild ? I18n::TrF("button_take_guild", { { "count", std::to_string(takeCount) } })
                                : I18n::TrF("button_take", { { "count", std::to_string(takeCount) } });
        char takeQty[24] = "";
        if (snap->takePending) std::snprintf(takeQty, sizeof(takeQty), "...");
        else if (takeCount > 0 && snap->takeQty != takeCount) std::snprintf(takeQty, sizeof(takeQty), "x%d", snap->takeQty);
        QuickStashOverlay::ButtonLook wlook;
        wlook.label = takeLabel.c_str();
        wlook.secondary = takeQty;
        wlook.enabled = !blocked && takeCount > 0 && !snap->takePending;
        const ImVec2 wpos(snap->highlightX, snap->highlightY - m.height - m.gap);

        if (showTake && m_settings.showHighlights)
            QuickStashOverlay::DrawSelection(ImGui::GetBackgroundDrawList(), snap->takeRects,
                                             m_settings.highlightColor.data(), m);

        const auto tres = QuickStashOverlay::DrawButton("##qsTransferButton", tpos, m, tlook);
        QuickStashOverlay::ButtonResult wres;
        if (showTake) wres = QuickStashOverlay::DrawButton("##qsTakeButton", wpos, m, wlook);

        // Capture the mouse over our buttons so the click does not reach the game.
        const ImVec2 mouse = io.MousePos;
        const bool overTransfer = QuickStashOverlay::HitRect(mouse, tres.p0, tres.p1);
        const bool overTake = showTake && QuickStashOverlay::HitRect(mouse, wres.p0, wres.p1);
        m_capturePending = overTransfer || overTake;
        ctx()->Overlay.SetWantsOverlayInput(m_capturePending || m_captureApplied);

        bool transferActivated = tres.clicked;
        bool takeActivated = showTake && wres.clicked;

        // Click-through overlay mode: ImGui may not see the press, so watch the
        // raw button too, but only where no other overlay window covers ours.
        const bool overlayMode = ctx()->Game.IsOverlayMode();
        const bool otherWindow = io.WantCaptureMouse;
        const bool hwTransfer = m_transferClick.Update(
            overlayMode && tlook.enabled && (tres.windowHovered || !otherWindow), tres.p0, tres.p1);
        const bool hwTake = m_takeClick.Update(
            overlayMode && showTake && wlook.enabled && (wres.windowHovered || !otherWindow), wres.p0, wres.p1);
        if (!transferActivated && !takeActivated) {
            if (hwTransfer) transferActivated = true;
            else if (hwTake) takeActivated = true;
        }

        if (transferActivated) {
            ReleaseOverlayInput();
            if (m_transfer.Start(ctx(), m_settings, bp)) BeginRun(tpos, m, {});
        } else if (takeActivated) {
            ReleaseOverlayInput();
            StartTake(*snap, wpos, m);
        }
    }

private:
    void EnsureLoaded() {
        if (m_loaded) return;
        const QuickStashConfig::LoadResult r = m_settings.Load(DirectoryPath());
        m_loaded = true;
        if (r == QuickStashConfig::LoadResult::Unreadable) {
            m_loadRetriesLeft = kLoadRetries;
            m_loadRetryAt = Clock::now() + kLoadRetryEvery;
            ctx()->Log.Warn("Quick Stash: config/settings.json could not be read; it is read again shortly. Until then "
                            "defaults are used, and the file is left alone unless you change a setting.");
        } else if (r == QuickStashConfig::LoadResult::Unparsable) {
            WarnDamagedSettings();
        }
    }

    void WarnDamagedSettings() {
        ctx()->Log.Warn("Quick Stash: config/settings.json is damaged; defaults are used and the file is left "
                        "alone until you change a setting (a copy was kept as settings.json.corrupt).");
    }

    // A settings file that was locked at the start (a backup, an antivirus scan) is read again a few
    // times, as long as the player has changed nothing.
    void RetryUnreadSettings() {
        if (m_loadRetriesLeft <= 0) return;
        const auto now = Clock::now();
        if (now < m_loadRetryAt) return;
        m_loadRetryAt = now + kLoadRetryEvery;
        --m_loadRetriesLeft;
        QuickStashConfig::Settings again;
        const QuickStashConfig::LoadResult r = again.Load(DirectoryPath());
        if (r == QuickStashConfig::LoadResult::Unreadable) {
            if (m_loadRetriesLeft == 0)
                ctx()->Log.Warn("Quick Stash: config/settings.json is still unreadable; it is replaced only if you "
                                "change a setting (it is kept as settings.json.unreadable then).");
            return;
        }
        m_loadRetriesLeft = 0;
        m_settings = std::move(again);
        PushOptions();
        if (r == QuickStashConfig::LoadResult::Unparsable) WarnDamagedSettings();
        else ctx()->Log.Info("Quick Stash: config/settings.json read on a later attempt");
    }

    void PushOptions() {
        m_scanner.SetOptions(m_settings.showTakeButton, m_settings.readMods, m_settings.modLanguage,
                             m_settings.useGameHighlight);
    }

    void ResetClickTrackers() {
        m_transferClick.Reset();
        m_takeClick.Reset();
    }

    void ReleaseOverlayInput() {
        ResetClickTrackers();
        m_capturePending = false;
        ctx()->Overlay.SetWantsOverlayInput(false);
    }

    void StartTake(const QuickStashGame::ScanSnapshot& snap, ImVec2 pos, const QuickStashOverlay::Metrics& m) {
        if (snap.takeRects.empty() || snap.takePending) return;
        if (MsSince(snap.at) > kTakeStartMaxAgeMs) {
            ctx()->Log.Info(kTakeNotReady);
            return;
        }
        std::vector<QuickStashGame::ScreenPoint> points;
        points.reserve(snap.takeRects.size());
        for (const auto& r : snap.takeRects) points.push_back(QuickStashGame::RectCenter(r));
        const bool confirmTab = m_settings.verifyPanelsOpen;
        if (m_transfer.StartWithdraw(ctx(), m_settings, std::move(points), confirmTab))
            BeginRun(pos, m, QuickStashGame::TakeTab{snap.stash.id, snap.stash.address, {}});
    }

    void BeginRun(ImVec2 pos, const QuickStashOverlay::Metrics& m, const QuickStashGame::TakeTab& tab) {
        m_progressPos = pos;
        m_progressMetrics = m;
        m_runArea = ctx()->Game.GetAreaChangeCounter();
        m_takeTab = tab;
        m_pressedAtMs = SteadyMs();
        m_stashMissStreak = 0;
        m_lastCheckedSeq = 0;
        m_fullSince = {};
        m_fullStashCount = -1;
        m_capturePending = false;
        m_captureApplied = false;
        ctx()->Overlay.SetWantsOverlayInput(false);
        m_scanner.BeginRun(m_transfer.IsWithdrawMode(), m_transfer.IsHeldForTab());
    }

    void AbortRun(const char* why, bool restoreCursor) {
        if (why) ctx()->Log.Info(why);
        m_transfer.Abort(restoreCursor);
        m_scanner.EndRun();
    }

    // Before the first click of a TAKE: is the tab its positions belong to still the open one? The
    // clicks wait for a reading taken after the press. False when the run was stopped.
    bool ConfirmTakeRun(const std::shared_ptr<const QuickStashGame::ScanSnapshot>& snap) {
        const auto verdict = snap && snap->active
                                 ? QuickStashGame::ConfirmTakeTab(m_takeTab, m_pressedAtMs, snap->stash)
                                 : QuickStashGame::TabVerdict::Wait;
        if (verdict == QuickStashGame::TabVerdict::Same) {
            m_takeTab.guild = snap->stash.guild;
            m_transfer.ReleaseHold();
            m_scanner.TabConfirmed();
            return true;
        }
        if (verdict == QuickStashGame::TabVerdict::Wait &&
            static_cast<long long>(SteadyMs() - m_pressedAtMs) < QuickStashGame::kTakeConfirmMaxMs)
            return true;
        AbortRun(kTakeNotReady, true);
        return false;
    }

    // TAKE-only checks on each new reading: stash closed or another tab, bag full.
    bool CheckTakeRun(const QuickStashGame::ScanSnapshot& snap) {
        if (snap.seq == m_lastCheckedSeq) return true;
        m_lastCheckedSeq = snap.seq;
        if (m_settings.verifyPanelsOpen) {
            const bool same = snap.active && QuickStashGame::TakeTabStillOpen(m_takeTab, snap.stash);
            m_stashMissStreak = same ? 0 : m_stashMissStreak + 1;
            if (m_stashMissStreak >= 2) {
                AbortRun("Quick Stash: TAKE stopped (stash closed or another tab opened)", true);
                return false;
            }
        }
        if (snap.active && snap.hasBackpack) {
            const auto now = Clock::now();
            if (snap.backpackFreeCells > 0) {
                m_fullSince = {};
                m_fullStashCount = -1;
            } else if (m_fullSince.time_since_epoch().count() == 0 ||
                       (snap.stash.open && snap.stashItemCount < m_fullStashCount)) {
                // Full, or still full but items keep leaving the tab (stacking): (re)start the clock.
                m_fullSince = now;
                m_fullStashCount = snap.stash.open ? snap.stashItemCount : -1;
            } else if (MsSince(m_fullSince) >= kBackpackFullMs) {
                AbortRun("Quick Stash: TAKE stopped (backpack full)", true);
                return false;
            }
        }
        return true;
    }

    void TickRun() {
        m_capturePending = false;
        m_captureApplied = false;
        ctx()->Overlay.SetWantsOverlayInput(false);

        QuickStashGame::RunSurroundings around;
        around.hostAutomation = ctx()->Game.IsHostAutomationActive();
        around.foreground = ctx()->Game.IsForeground();
        around.menuOpen = ctx()->Game.IsMenuVisible();
        around.inGame = ctx()->Game.IsInGame();
        around.areaChanged = ctx()->Game.GetAreaChangeCounter() != m_runArea;
        if (const auto stop = QuickStashGame::StopFor(around); stop != QuickStashGame::RunStop::None) {
            AbortRun(QuickStashGame::RunStopLog(stop), QuickStashGame::RestoresCursor(stop));
            return;
        }

        const auto snap = m_scanner.Latest();
        const bool usable = Usable(snap) && snap->hasBackpack;
        if (m_transfer.IsHeldForTab()) {
            if (!ConfirmTakeRun(snap)) return;
        } else if (usable && m_transfer.IsWithdrawMode() && m_transfer.IsClicking() && !CheckTakeRun(*snap)) {
            return;
        }
        m_transfer.Tick(ctx(), usable ? &snap->backpack : nullptr);
        if (!m_transfer.IsRunning()) m_scanner.EndRun();
    }

    void OnFrameTick() {
        if (!m_active) return;
        RetryUnreadSettings();
        if (m_transfer.IsRunning()) {
            TickRun();
            return;
        }

        if (!ctx()->Game.IsInGame() || !ctx()->Game.IsForeground()) {
            m_capturePending = false;
            m_captureApplied = false;
            ctx()->Overlay.SetWantsOverlayInput(false);
            return;
        }
        // Two-phase hand-over: DrawUI marks "mouse over a button" this frame;
        // the overlay input request follows it here, after the frame.
        // A frame without DrawUI (overlay hidden) drops the request.
        m_captureApplied = m_capturePending && m_drewThisFrame;
        m_drewThisFrame = false;
        ctx()->Overlay.SetWantsOverlayInput(m_captureApplied);
    }

    QuickStashConfig::Settings m_settings;
    bool m_loaded = false;
    bool m_dirty = false;
    bool m_active = false;
    int m_loadRetriesLeft = 0;             // settings.json could not be read: tries left
    Clock::time_point m_loadRetryAt{};
    QuickStashUi::SettingsUiState m_ui;
    QuickStashUi::DiagnosticsState m_diagnostics;
    QuickStashGame::Scanner m_scanner;
    QuickStashGame::TransferState m_transfer;
    QuickStashOverlay::HardwareClick m_transferClick;
    QuickStashOverlay::HardwareClick m_takeClick;
    PluginSDK::EventsService::Token m_frameToken{};
    bool m_capturePending = false;
    bool m_captureApplied = false;
    bool m_drewThisFrame = false;
    ImVec2 m_progressPos{};
    QuickStashOverlay::Metrics m_progressMetrics{};
    uint64_t m_runArea = 0;                // the area the run started in
    QuickStashGame::TakeTab m_takeTab;     // the tab a TAKE run clicks in
    uint64_t m_pressedAtMs = 0;
    int m_stashMissStreak = 0;
    uint64_t m_lastCheckedSeq = 0;
    Clock::time_point m_fullSince{};
    int m_fullStashCount = -1;
};

extern "C" PLUGIN_API PluginSDK::Plugin* CreatePlugin() { return new QuickStashPlugin(); }

extern "C" PLUGIN_API void DestroyPlugin(PluginSDK::Plugin* p) { delete p; }
