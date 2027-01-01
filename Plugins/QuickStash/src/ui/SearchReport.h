// The text report's pieces that need no SDK and no ImGui, so the tests build them: one captured text
// on one line with its bytes, and what the report says about the game's search field.
//
// Copyright (C) Omer Faruk ARPA and POEFixer contributors.
// Licensed under the GNU General Public License v3.0 (see LICENSE).
#pragma once

#include "../game/PoeHighlight.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <string>

namespace QuickStashUi {

inline bool IsValidUtf8(const std::string& s) {
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) { ++i; continue; }
        size_t len = 0;
        unsigned int cp = 0;
        if (c >= 0xC2 && c <= 0xDF)      { len = 2; cp = c & 0x1Fu; }
        else if (c >= 0xE0 && c <= 0xEF) { len = 3; cp = c & 0x0Fu; }
        else if (c >= 0xF0 && c <= 0xF4) { len = 4; cp = c & 0x07u; }
        else return false;
        if (len > n - i) return false;
        for (size_t k = 1; k < len; ++k) {
            const unsigned char cc = static_cast<unsigned char>(s[i + k]);
            if ((cc & 0xC0u) != 0x80u) return false;
            cp = (cp << 6) | (cc & 0x3Fu);
        }
        if (len == 3 && (cp < 0x800u || (cp >= 0xD800u && cp <= 0xDFFFu))) return false;
        if (len == 4 && (cp < 0x10000u || cp > 0x10FFFFu)) return false;
        i += len;
    }
    return true;
}

inline const char* EncodingClass(const std::string& s) {
    if (s.empty()) return "empty";
    bool high = false, question = false;
    for (const char ch : s) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c >= 0x80) high = true;
        else if (c == '?') question = true;
    }
    if (!high) return question ? "ascii+?" : "ascii";
    if (!IsValidUtf8(s)) return "not-utf8";
    return question ? "utf8+?" : "utf8";
}

inline std::string HexBytes(const std::string& s, size_t maxBytes) {
    static const char kHex[] = "0123456789ABCDEF";
    const size_t n = std::min(s.size(), maxBytes);
    std::string out;
    out.reserve(n * 3 + 4);
    for (size_t i = 0; i < n; ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (i) out += ' ';
        out += kHex[c >> 4];
        out += kHex[c & 0x0F];
    }
    if (s.size() > n) out += " ...";
    return out;
}

inline std::string OneLine(const std::string& s, size_t maxBytes) {
    if (!IsValidUtf8(s)) return "(not utf8, see hex)";
    std::string out;
    out.reserve(std::min(s.size(), maxBytes) + 4);
    bool first = true;
    for (char ch : s) {
        if (ch == '\n' || ch == '\r') {
            if (!first && !out.empty() && out.back() != '|') out += '|';
            continue;
        }
        out += ch;
        first = false;
    }
    if (!out.empty() && out.back() == '|') out.pop_back();
    if (out.size() > maxBytes) {
        size_t cut = maxBytes;
        while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0u) == 0x80u) --cut;
        out.resize(cut);
        out += " ...";
    }
    return out;
}

inline void AppendField(std::string& r, const char* label, const std::string& value, size_t maxText) {
    r += "  ";
    r += label;
    r += " [";
    r += EncodingClass(value);
    r += "] \"";
    r += OneLine(value, maxText);
    r += '"';
    if (!value.empty()) {
        r += " hex: ";
        r += HexBytes(value, 48);
    }
    r += '\n';
}

// The search label, the field, every text at their height with its distance from the label, and how
// far the walk got: enough to see from the report alone why TAKE is hidden.
inline void AppendSearchReport(std::string& r, const QuickStashGame::UiCapture& ui) {
    using Place = QuickStashGame::RowText::Place;
    constexpr size_t kMaxRow = 40;
    const QuickStashGame::PoeHighlight& poe = ui.poe;
    char buf[160];
    r += "Search label: ";
    if (poe.labelNode < 0) {
        r += "not found (in this game language: \"" + OneLine(ui.gameLabel, 80) + "\")\n";
    } else {
        std::snprintf(buf, sizeof(buf), " at %.0f,%.0f, language: ", poe.x, poe.y);
        r += "\"" + OneLine(ui.labelText, 80) + "\"" + buf +
             QuickStashGame::GameLanguageLabel(static_cast<int>(poe.language)) + "\n";
    }
    r += "Search field: ";
    switch (poe.field) {
        case QuickStashGame::SearchField::Typed: r += "has a text\n"; break;
        case QuickStashGame::SearchField::Empty: r += "empty\n"; break;
        case QuickStashGame::SearchField::Unreadable: r += std::string("not readable (") + poe.why + ")\n"; break;
    }
    AppendField(r, "filter", poe.filter, 160);
    if (poe.labelNode >= 0) {
        r += "Texts in the label's row, right and down from it in pixels: " + std::to_string(ui.row.size()) + "\n";
        for (size_t i = 0; i < ui.row.size() && i < kMaxRow; ++i) {
            const QuickStashGame::RowText& t = ui.row[i];
            std::snprintf(buf, sizeof(buf), "%+.0f,%+.0f %s", t.dx, t.dy,
                          t.place == Place::Field ? "in the field"
                          : t.place == Place::Row ? "in the search row, not used"
                                                  : "elsewhere, not used");
            AppendField(r, buf, t.text.text, 80);
        }
    }
    r += "UI elements walked: " + std::to_string(poe.nodesVisited) +
         (ui.budgetEnded ? ", stopped at the limit (elements were left out)" : ", all of them") + "; texts: " +
         std::to_string(ui.textCount) + "\n";
}

} // namespace QuickStashUi
