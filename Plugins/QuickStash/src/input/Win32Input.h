// The mouse and keyboard calls of a run (SendInput: the game ignores posted messages).
//
// Copyright (C) Omer Faruk ARPA and POEFixer contributors.
// Licensed under the GNU General Public License v3.0 (see LICENSE).
#pragma once

#include <Windows.h>

#include <chrono>

namespace QuickStashInput {

// The virtual desktop: every monitor together, in screen pixels.
struct VirtualScreen {
    int x = 0;
    int y = 0;
    int w = 1;
    int h = 1;
};

// A screen pixel in SendInput's absolute coordinates: 0..65535 over the whole virtual desktop.
inline POINT ToAbsolute(int x, int y, const VirtualScreen& vs) {
    const auto axis = [](int pixel, int origin, int size) {
        const int span = size > 1 ? size - 1 : 1;
        return static_cast<LONG>((static_cast<long long>(pixel - origin) * 65535 + span / 2) / span);
    };
    return POINT{axis(x, vs.x, vs.w), axis(y, vs.y, vs.h)};
}

// What TransferState asks of the system. The tests run it with a recorded twin of this struct.
struct Win32 {
    static std::chrono::steady_clock::time_point Now() { return std::chrono::steady_clock::now(); }

    static bool WindowAlive(HWND wnd) { return wnd && IsWindow(wnd); }

    static bool ClientToScreenPoint(HWND gameWnd, int& x, int& y) {
        if (!WindowAlive(gameWnd)) return false;
        POINT pt{x, y};
        if (!ClientToScreen(gameWnd, &pt)) return false;
        x = pt.x;
        y = pt.y;
        return true;
    }

    static bool GetCursorScreen(int& x, int& y) {
        POINT pt{};
        if (!GetCursorPos(&pt)) return false;
        x = pt.x;
        y = pt.y;
        return true;
    }

    static void MoveCursorScreen(int x, int y) {
        INPUT in = MouseAt(x, y, 0);
        SendInput(1, &in, sizeof(INPUT));
    }

    // Press and release at (x, y). Both events carry the target, so a hand on the mouse between the
    // earlier hover move and the click cannot send it to a neighbouring slot.
    static void LeftClickAt(int x, int y) {
        INPUT inputs[2] = {MouseAt(x, y, MOUSEEVENTF_LEFTDOWN), MouseAt(x, y, MOUSEEVENTF_LEFTUP)};
        SendInput(2, inputs, sizeof(INPUT));
    }

    static void CtrlDown() { SendCtrl(0); }
    static void CtrlUp() { SendCtrl(KEYEVENTF_KEYUP); }

    // Windows keeps one state per key: the player letting go of a Ctrl key clears a sent one too.
    static bool IsCtrlDown() { return (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0; }
    static bool IsRightMouseDown() { return (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0; }

private:
    static INPUT MouseAt(int x, int y, DWORD button) {
        const VirtualScreen vs{GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                               GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN)};
        const POINT at = ToAbsolute(x, y, vs);
        INPUT in{};
        in.type = INPUT_MOUSE;
        in.mi.dx = at.x;
        in.mi.dy = at.y;
        in.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK | button;
        return in;
    }

    static void SendCtrl(DWORD flags) {
        static const WORD scan = static_cast<WORD>(MapVirtualKey(VK_CONTROL, MAPVK_VK_TO_VSC));
        INPUT in{};
        in.type = INPUT_KEYBOARD;
        in.ki.wVk = VK_CONTROL;
        in.ki.wScan = scan;
        in.ki.dwFlags = KEYEVENTF_SCANCODE | flags;
        SendInput(1, &in, sizeof(INPUT));
    }
};

} // namespace QuickStashInput
