// Frame-paced Ctrl+click runner shared by Transfer and TAKE. It never sleeps:
// each frame tick advances one phase (move cursor, settle, click, wait).
//
// Copyright (C) Omer Faruk ARPA and POEFixer contributors.
// Licensed under the GNU General Public License v3.0 (see LICENSE).
#pragma once

#include "../Settings.h"
#include "../input/Win32Input.h"
#include "TransferPlanner.h"
#include "../../../../POEFixer/plugin_sdk/PluginSDK.h"

#include <chrono>
#include <cstdio>
#include <utility>
#include <vector>

namespace QuickStashGame {

inline constexpr int kMinCompletionHoldMs = 60;
inline constexpr int kCtrlSettleMs = 50;        // Ctrl is down this long before a click
inline constexpr int kMaxCtrlPresses = 5;       // per item: then something else keeps releasing Ctrl
inline constexpr int kInventoryGoneMs = 1000;   // a run ends after this long without a backpack reading

// `Input` is QuickStashInput::Win32; the tests pass a recorded twin with its own clock.
template <typename Input>
class BasicTransferState {
public:
    BasicTransferState() = default;
    BasicTransferState(const BasicTransferState&) = delete;
    BasicTransferState& operator=(const BasicTransferState&) = delete;

    bool IsRunning() const { return m_running || m_finishing; }
    bool IsClicking() const { return m_running; }
    int  ProgressIndex() const { return m_index; }
    int  ProgressTotal() const { return ActiveQueueSize(); }
    bool IsWithdrawMode() const { return m_useScreenPoints; }

    ~BasicTransferState() {
        if (m_ctrlHeld) Input::CtrlUp();
    }

    bool Start(const PluginSDK::Context* ctx, const QuickStashConfig::Settings& settings,
               const PluginSDK::Inventory& inv) {
        if (!ctx || IsRunning()) return false;
        m_useScreenPoints = false;
        m_holdForTab = false;
        m_screenQueue.clear();
        m_queue = BuildClickQueue(inv, settings);
        return BeginRun(ctx, settings, "Quick Stash: nothing to transfer (no eligible items)",
                        "Quick Stash: transferring");
    }

    // `holdForTab`: nothing is clicked until ReleaseHold(), called once the open tab is confirmed.
    bool StartWithdraw(const PluginSDK::Context* ctx, const QuickStashConfig::Settings& settings,
                       std::vector<ScreenPoint> points, bool holdForTab) {
        if (!ctx || IsRunning()) return false;
        m_useScreenPoints = true;
        m_holdForTab = holdForTab;
        m_screenQueue = std::move(points);
        m_queue.clear();
        return BeginRun(ctx, settings, "Quick Stash: nothing to take (no matching items on screen)",
                        "Quick Stash: taking");
    }

    bool IsHeldForTab() const { return m_running && m_holdForTab; }
    void ReleaseHold() { m_holdForTab = false; }

    // Releases Ctrl and stops. `restoreCursor`: put the cursor back where the run found it; false when
    // it is no longer the run's to move (another program in front, POEFixer's own automation).
    void Abort(bool restoreCursor = true) {
        if (m_ctrlHeld) {
            Input::CtrlUp();
            m_ctrlHeld = false;
        }
        if (m_haveSavedCursor && restoreCursor)
            Input::MoveCursorScreen(m_savedCursorX, m_savedCursorY);
        m_haveSavedCursor = false;
        m_running = false;
        m_finishing = false;
        m_phase = ClickPhase::Spacing;
        m_queue.clear();
        m_screenQueue.clear();
        m_useScreenPoints = false;
        m_holdForTab = false;
        m_index = 0;
    }

    // `live` is the latest backpack reading (its grid moves with the panel).
    void Tick(const PluginSDK::Context* ctx, const PluginSDK::Inventory* live) {
        if (!ctx) return;
        if (m_finishing) {
            TickFinishing(ctx);
            return;
        }
        if (!m_running) return;

        const auto now = Input::Now();
        if (Elapsed(now, m_startedAt) > WatchdogBudgetMs()) {
            ctx->Log.Warn("Quick Stash: stopped (took longer than expected)");
            Abort();
            return;
        }
        if (m_settings.cancelOnRightClick && Input::IsRightMouseDown()) {
            ctx->Log.Info("Quick Stash: cancelled (right mouse button)");
            Abort();
            return;
        }
        const bool inventoryOpen = live && live->Grid.Valid && live->Grid.CellSize > 0.0f;
        if (inventoryOpen) {
            m_inventorySeen = now;
        } else if (m_settings.verifyPanelsOpen || Elapsed(now, m_inventorySeen) >= kInventoryGoneMs) {
            // Without "Stop when a panel closes" a short gap in the readings is waited out, never a
            // closed inventory: Ctrl would stay down while the player plays on.
            ctx->Log.Info("Quick Stash: cancelled (inventory closed)");
            Abort();
            return;
        }

        switch (m_phase) {
            case ClickPhase::Spacing: {
                if (m_holdForTab) return;
                if (Elapsed(now, m_lastClick) < m_settings.clickDelayMs) return;
                if (m_index >= ActiveQueueSize()) {
                    BeginFinishing(now);
                    return;
                }
                if (m_useScreenPoints) {
                    const auto& p = m_screenQueue[static_cast<size_t>(m_index)];
                    m_clickX = p.x;
                    m_clickY = p.y;
                } else {
                    if (!inventoryOpen) return;  // wait for the next reading
                    const auto& target = m_queue[static_cast<size_t>(m_index)];
                    m_clickX = static_cast<int>(SlotCenterX(*live, target.slotX) + 0.5f);
                    m_clickY = static_cast<int>(SlotCenterY(*live, target.slotY) + 0.5f);
                }
                if (!Input::ClientToScreenPoint(m_gameWnd, m_clickX, m_clickY)) {
                    ctx->Log.Warn("Quick Stash: game window lost, stopping");
                    Abort(false);
                    return;
                }
                Input::MoveCursorScreen(m_clickX, m_clickY);
                m_ctrlPresses = 0;
                m_phaseSince = now;
                m_phase = ClickPhase::Settling;
                return;
            }
            case ClickPhase::Settling: {
                if (Elapsed(now, m_phaseSince) < m_settings.cursorSettleMs) return;
                if (!HoldCtrl(ctx, now)) return;
                Input::LeftClickAt(m_clickX, m_clickY);
                m_phaseSince = now;
                m_phase = ClickPhase::PostClick;
                return;
            }
            case ClickPhase::PostClick: {
                if (Elapsed(now, m_phaseSince) < m_settings.postClickDelayMs) return;
                ++m_index;
                m_lastClick = now;
                m_phase = ClickPhase::Spacing;
                if (m_index >= ActiveQueueSize()) BeginFinishing(now);
                return;
            }
        }
    }

private:
    using TimePoint = std::chrono::steady_clock::time_point;
    enum class ClickPhase { Spacing, Settling, PostClick };

    // True when Ctrl is down and has been for kCtrlSettleMs: the click may go. A player who was
    // Ctrl+clicking by hand and lets go during the run clears the Ctrl sent at its start; the
    // clicks after that would pick items up onto the cursor, so it is pressed again and waited for.
    bool HoldCtrl(const PluginSDK::Context* ctx, TimePoint now) {
        if (Input::IsCtrlDown()) return Elapsed(now, m_ctrlSince) >= kCtrlSettleMs;
        if (m_ctrlPresses >= kMaxCtrlPresses) {
            ctx->Log.Warn("Quick Stash: stopped (something keeps releasing the Ctrl key; do not touch Ctrl during a run)");
            Abort();
            return false;
        }
        ++m_ctrlPresses;
        PressCtrl(now);
        return false;
    }

    void PressCtrl(TimePoint now) {
        Input::CtrlDown();
        m_ctrlHeld = true;
        m_ctrlSince = now;
    }

    bool BeginRun(const PluginSDK::Context* ctx, const QuickStashConfig::Settings& settings,
                  const char* emptyMsg, const char* startVerb) {
        m_settings = settings;
        m_index = 0;
        m_ctrlHeld = false;
        m_finishing = false;
        m_phase = ClickPhase::Spacing;
        m_running = ActiveQueueSize() > 0;
        if (!m_running) {
            ctx->Log.Info(emptyMsg);
            return false;
        }
        m_gameWnd = ctx->Game.GetGameWindow();
        if (!Input::WindowAlive(m_gameWnd)) {
            ctx->Log.Warn("Quick Stash: game window unavailable, not starting");
            m_running = false;
            m_queue.clear();
            m_screenQueue.clear();
            return false;
        }
        m_haveSavedCursor = Input::GetCursorScreen(m_savedCursorX, m_savedCursorY);
        const auto now = Input::Now();
        m_startedAt = now;
        m_inventorySeen = now;
        PressCtrl(now);
        m_lastClick = now - std::chrono::milliseconds(m_settings.clickDelayMs) +
                      std::chrono::milliseconds(kCtrlSettleMs);
        char msg[96];
        std::snprintf(msg, sizeof(msg), "%s %d item%s", startVerb, ActiveQueueSize(),
                      ActiveQueueSize() == 1 ? "" : "s");
        ctx->Log.Info(msg);
        return true;
    }

    static long long Elapsed(TimePoint now, TimePoint since) {
        return std::chrono::duration_cast<std::chrono::milliseconds>(now - since).count();
    }

    int ActiveQueueSize() const {
        return static_cast<int>(m_useScreenPoints ? m_screenQueue.size() : m_queue.size());
    }

    long long WatchdogBudgetMs() const {
        const long long perClick = static_cast<long long>(m_settings.clickDelayMs) + m_settings.cursorSettleMs +
                                   m_settings.postClickDelayMs;
        return 5000 + perClick * static_cast<long long>(ActiveQueueSize()) * 3 + m_settings.completionHoldMs;
    }

    // Ctrl stays down a little after the last click so the game registers it.
    void BeginFinishing(TimePoint from) {
        m_running = false;
        m_finishing = true;
        int hold = m_settings.completionHoldMs > 0 ? m_settings.completionHoldMs
                                                   : m_settings.postClickDelayMs + m_settings.clickDelayMs;
        const int floor = m_settings.postClickDelayMs > kMinCompletionHoldMs ? m_settings.postClickDelayMs
                                                                             : kMinCompletionHoldMs;
        if (hold < floor) hold = floor;
        m_finishAt = from + std::chrono::milliseconds(hold);
    }

    void TickFinishing(const PluginSDK::Context* ctx) {
        if (Input::Now() < m_finishAt) return;
        ctx->Log.Info(m_useScreenPoints ? "Quick Stash: take complete" : "Quick Stash: transfer complete");
        Abort();
    }

    bool m_running = false;
    bool m_finishing = false;
    bool m_ctrlHeld = false;
    bool m_haveSavedCursor = false;
    bool m_useScreenPoints = false;
    bool m_holdForTab = false;
    int  m_index = 0;
    int  m_ctrlPresses = 0;     // Ctrl pressed again for the current item
    int  m_clickX = 0;          // the current item, screen pixels
    int  m_clickY = 0;
    int  m_savedCursorX = 0;
    int  m_savedCursorY = 0;
    HWND m_gameWnd = nullptr;
    ClickPhase m_phase = ClickPhase::Spacing;
    QuickStashConfig::Settings m_settings{};
    std::vector<ClickTarget> m_queue;
    std::vector<ScreenPoint> m_screenQueue;
    TimePoint m_startedAt{};
    TimePoint m_ctrlSince{};
    TimePoint m_inventorySeen{};
    TimePoint m_lastClick{};
    TimePoint m_phaseSince{};
    TimePoint m_finishAt{};
};

using TransferState = BasicTransferState<QuickStashInput::Win32>;

} // namespace QuickStashGame
