// Reads the game's "Highlight Items" search box from the UI tree.
//
// Copyright (C) Omer Faruk ARPA and POEFixer contributors.
// Licensed under the GNU General Public License v3.0 (see LICENSE).
#include "PoeHighlight.h"

#include "TextMatch.h"
#include "../../../../POEFixer/plugin_sdk/PluginSDK.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace QuickStashGame {
namespace {

struct Anchor {
    const char*  text;
    GameLanguage language;
};

// The label left of the box in every client language (UTF-8).
const Anchor kAnchors[] = {
    {"Highlight Items", GameLanguage::English},
    {"Highlight Item", GameLanguage::English},
    {"\xec\x95\x84\xec\x9d\xb4\xed\x85\x9c \xea\xb0\x95\xec\xa1\xb0\xed\x95\x98\xea\xb8\xb0", GameLanguage::Korean},
    {"\xec\x95\x84\xec\x9d\xb4\xed\x85\x9c \xea\xb0\x95\xec\xa1\xb0", GameLanguage::Korean},
    {"\xe7\xaa\x81\xe9\xa1\xaf\xe9\xa0\x85\xe7\x9b\xae", GameLanguage::TraditionalChinese},
    {"\xe9\x86\x92\xe7\x9b\xae\xe6\x8f\x90\xe7\xa4\xba\xe9\x81\x93\xe5\x85\xb7", GameLanguage::TraditionalChinese},
    {"\xe7\xaa\x81\xe9\xa1\xaf\xe9\x81\x93\xe5\x85\xb7", GameLanguage::TraditionalChinese},
    {"\xe9\x86\x92\xe7\x9b\xae\xe6\x8f\x90\xe7\xa4\xba\xe9\xa0\x85\xe7\x9b\xae", GameLanguage::TraditionalChinese},
    {"\xe9\xab\x98\xe4\xba\xae\xe7\x89\xa9\xe5\x93\x81", GameLanguage::SimplifiedChinese},
    {"\xe7\xaa\x81\xe5\x87\xba\xe6\x98\xbe\xe7\xa4\xba\xe7\x89\xa9\xe5\x93\x81", GameLanguage::SimplifiedChinese},
    {"\xe9\xab\x98\xe4\xba\xae\xe6\x98\xbe\xe7\xa4\xba\xe7\x89\xa9\xe5\x93\x81", GameLanguage::SimplifiedChinese},
    {"\xd0\x9f\xd0\xbe\xd0\xb4\xd1\x81\xd0\xb2\xd0\xb5\xd1\x82\xd0\xb8\xd1\x82\xd1\x8c \xd0\xb2\xd0\xb5\xd1\x89\xd0\xb8", GameLanguage::Russian},
    {"\xd0\x9f\xd0\xbe\xd0\xb4\xd1\x81\xd0\xb2\xd0\xb5\xd1\x82\xd0\xba\xd0\xb0 \xd0\xbf\xd1\x80\xd0\xb5\xd0\xb4\xd0\xbc\xd0\xb5\xd1\x82\xd0\xbe\xd0\xb2", GameLanguage::Russian},
    {"\xd0\x9f\xd0\xbe\xd0\xb4\xd1\x81\xd0\xb2\xd0\xb5\xd1\x82\xd0\xb8\xd1\x82\xd1\x8c \xd0\xbf\xd1\x80\xd0\xb5\xd0\xb4\xd0\xbc\xd0\xb5\xd1\x82\xd1\x8b", GameLanguage::Russian},
    {"Gegenst\xc3\xa4nde hervorheben", GameLanguage::German},
    {"Gegenstand hervorheben", GameLanguage::German},
    {"Mettre les objets en surbrillance", GameLanguage::French},
    {"Mettre en surbrillance", GameLanguage::French},
    {"Objets en surbrillance", GameLanguage::French},
    {"Resaltar objetos", GameLanguage::Spanish},
    {"Resaltar objeto", GameLanguage::Spanish},
    {"Destacar Itens", GameLanguage::Portuguese},
    {"Destacar Item", GameLanguage::Portuguese},
    {"\xe3\x82\xa2\xe3\x82\xa4\xe3\x83\x86\xe3\x83\xa0\xe3\x82\x92\xe3\x83\x8f\xe3\x82\xa4\xe3\x83\xa9\xe3\x82\xa4\xe3\x83\x88", GameLanguage::Japanese},
    {"\xe3\x82\xa2\xe3\x82\xa4\xe3\x83\x86\xe3\x83\xa0\xe3\x81\xae\xe3\x83\x8f\xe3\x82\xa4\xe3\x83\xa9\xe3\x82\xa4\xe3\x83\x88", GameLanguage::Japanese},
    {"\xe0\xb9\x80\xe0\xb8\x99\xe0\xb9\x89\xe0\xb8\x99\xe0\xb9\x84\xe0\xb8\xad\xe0\xb9\x80\xe0\xb8\x97\xe0\xb8\xa1", GameLanguage::Thai},
};

// Starts of the empty-box hint per language.
const char* const kPlaceholderPrefixes[] = {
    "Type keywords",
    "\xed\x82\xa4\xec\x9b\x8c\xeb\x93\x9c",
    "\xea\xb2\x80\xec\x83\x89\xec\x96\xb4",
    "\xec\x95\x84\xec\x9d\xb4\xed\x85\x9c\xec\x9d\x84 \xea\xb0\x95\xec\xa1\xb0",
    "\xec\x95\x84\xec\x9d\xb4\xed\x85\x9c \xea\xb0\x95\xec\xa1\xb0",
    "\xe9\x97\x9c\xe9\x8d\xb5\xe5\xad\x97",
    "\xe5\x85\xb3\xe9\x94\xae\xe5\xad\x97",
    "\xd0\x92\xd0\xb2\xd0\xb5\xd0\xb4\xd0\xb8\xd1\x82\xd0\xb5",
    "Schlagw\xc3\xb6rt",
    "Schlagworte",
    "Saisir",
    "Saisissez",
    "Escribe",
    "Digite",
    "\xe3\x82\xad\xe3\x83\xbc\xe3\x83\xaf\xe3\x83\xbc\xe3\x83\x89",
    "\xe0\xb8\x84\xe0\xb8\xb3\xe0\xb8\x84\xe0\xb9\x89\xe0\xb8\x99\xe0\xb8\xab\xe0\xb8\xb2",
    "\xe0\xb8\x9e\xe0\xb8\xb4\xe0\xb8\xa1\xe0\xb8\x9e\xe0\xb9\x8c",
};

// Words the empty-box hint contains anywhere.
const char* const kPlaceholderWords[] = {
    "mots-cl\xc3\xa9s",
    "mots-cles",
    "palabras clave",
    "palavras-chave",
    "\xd0\xba\xd0\xbb\xd1\x8e\xd1\x87\xd0\xb5\xd0\xb2\xd1\x8b\xd0\xb5 \xd1\x81\xd0\xbb\xd0\xbe\xd0\xb2\xd0\xb0",
    "\xe9\x97\x9c\xe9\x8d\xb5\xe5\xad\x97",
    "\xe5\x85\xb3\xe9\x94\xae\xe5\xad\x97",
    "\xed\x82\xa4\xec\x9b\x8c\xeb\x93\x9c",
};

// Internal identifiers a label may carry instead of its translated text.
const char* const kAnchorIds[] = {"highlightitems", "item_highlight", "stash_search"};

struct FoldedTables {
    std::vector<std::pair<std::string, GameLanguage>> anchors;
    std::vector<std::string> prefixes;
    std::vector<std::string> words;
};

const FoldedTables& Tables() {
    static const FoldedTables tables = [] {
        FoldedTables t;
        for (const Anchor& a : kAnchors) t.anchors.emplace_back(FoldCase(a.text), a.language);
        for (const char* p : kPlaceholderPrefixes) t.prefixes.push_back(FoldCase(p));
        for (const char* w : kPlaceholderWords) t.words.push_back(FoldCase(w));
        return t;
    }();
    return tables;
}

constexpr int   kMaxVisited   = 6000;
constexpr int   kMaxDepth     = 32;
constexpr size_t kLongTextBytes = 128;    // from here on only one-line texts count (a search may be this long)
constexpr size_t kMaxTextBytes  = 4096;   // above the longest text the host hands over (1000 UTF-16 units)
constexpr int   kPanelLevels  = 2;        // the remembered panel is this far above the label
constexpr float kRowHeight    = 20.0f;   // diagnostics: texts this close to the label's height are listed

// Tooltips and descriptions are the other long texts, and they have line breaks: leaving them out
// spares their screen positions.
bool MayBeSearchText(const std::string& t) {
    if (t.empty() || t.size() >= kMaxTextBytes) return false;
    return t.size() < kLongTextBytes || t.find('\n') == std::string::npos;
}

// Everything visible below `start`, an element `startDepth` levels below the game UI's root.
UiWalk WalkUi(const PluginSDK::Context* ctx, uintptr_t start, int startDepth) {
    struct Open {
        uintptr_t element;
        int       depth;
        int       parent;
    };
    UiWalk walk;
    if (!ctx || !start) return walk;
    std::vector<Open> stack;
    stack.reserve(256);
    stack.push_back(Open{start, startDepth, -1});
    while (!stack.empty() && walk.nodes.size() < static_cast<size_t>(kMaxVisited)) {
        const Open at = stack.back();
        stack.pop_back();
        const int node = static_cast<int>(walk.nodes.size());
        walk.nodes.push_back(UiWalk::Node{at.element, at.parent, false, false});
        if (at.depth > kMaxDepth) continue;
        if (!ctx->Ui.IsVisible(at.element)) continue;
        walk.nodes.back().visible = true;
        // GetStringId would return the same localized string: one read per element is enough.
        std::string t = ctx->Ui.GetText(at.element);
        float x = 0.0f, y = 0.0f, w = 0.0f, h = 0.0f;
        if (MayBeSearchText(t) && ctx->Ui.ComputeScreenRect(at.element, x, y, w, h))
            walk.texts.push_back(UiText{std::move(t), x, y, node});
        else
            walk.nodes.back().unreadText = !t.empty();
        for (const uintptr_t c : ctx->Ui.GetChildren(at.element))
            if (c) stack.push_back(Open{c, at.depth + 1, node});
    }
    walk.budgetEnded = !stack.empty();
    return walk;
}

// The game's own label in the game language the host knows ("" on an older host).
HostAnchor ReadHostAnchor(const PluginSDK::Context* ctx) {
    const PluginSDK::GameLanguageInfo info = ctx->Lang.GameLanguage();
    return MakeHostAnchor(ctx->Lang.GameString("StashPanelSearchLabel"),
                          info.known ? GameLanguageFromCsdName(info.csdName) : GameLanguage::Auto);
}

// The way from the root to the panel the search row lies in, kPanelLevels above the label. Empty when
// that is the root itself.
std::vector<uintptr_t> PanelPath(const UiWalk& walk, int label) {
    const std::vector<int> path = walk.PathTo(label);
    if (path.size() < static_cast<size_t>(kPanelLevels) + 2) return {};
    std::vector<uintptr_t> out;
    out.reserve(path.size() - kPanelLevels);
    for (size_t i = 0; i + kPanelLevels < path.size(); ++i)
        out.push_back(walk.nodes[static_cast<size_t>(path[i])].element);
    return out;
}

int ParentOf(const UiWalk& walk, int node) {
    return node >= 0 ? walk.nodes[static_cast<size_t>(node)].parent : -1;
}

// An element of a box beside the label. The box itself is left out: it is a shorter object than the
// place its text would be read from, so what comes back is not its own.
bool InFieldBox(const UiWalk& walk, int label, int node) {
    const int row = ParentOf(walk, label), box = ParentOf(walk, node);
    return row >= 0 && box >= 0 && box != label && ParentOf(walk, box) == row &&
           walk.nodes[static_cast<size_t>(node)].visible;
}

bool HasFieldBox(const UiWalk& walk, int label) {
    for (size_t n = 0; n < walk.nodes.size(); ++n)
        if (InFieldBox(walk, label, static_cast<int>(n))) return true;
    return false;
}

// The first matching text with a field beside it, else the first matching one: the label's words typed
// into the field are no label.
template <typename Match>
const UiText* FindLabel(const UiWalk& walk, Match matches) {
    const UiText* first = nullptr;
    for (const auto& t : walk.texts) {
        if (!matches(t.text)) continue;
        if (HasFieldBox(walk, t.node)) return &t;
        if (!first) first = &t;
    }
    return first;
}

} // namespace

std::string TrimAscii(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && static_cast<unsigned char>(s[start]) <= ' ') ++start;
    size_t end = s.size();
    while (end > start && static_cast<unsigned char>(s[end - 1]) <= ' ') --end;
    return s.substr(start, end - start);
}

HostAnchor MakeHostAnchor(const std::string& label, GameLanguage language) {
    HostAnchor a;
    a.folded = FoldCase(TrimAscii(label));
    a.language = language;
    return a;
}

int MatchHighlightAnchor(const std::string& raw, const HostAnchor& host) {
    const std::string s = FoldCase(TrimAscii(raw));
    if (s.empty()) return -1;
    if (!host.folded.empty() && s == host.folded) return static_cast<int>(host.language);
    for (const auto& [text, lang] : Tables().anchors)
        if (s == text) return static_cast<int>(lang);
    return -1;
}

bool IsPlaceholderText(const std::string& raw) {
    const std::string s = FoldCase(TrimAscii(raw));
    if (s.empty()) return false;
    for (const auto& p : Tables().prefixes)
        if (s.compare(0, p.size(), p) == 0) return true;
    for (const auto& w : Tables().words)
        if (s.find(w) != std::string::npos) return true;
    return false;
}

std::vector<int> UiWalk::PathTo(int node) const {
    std::vector<int> path;
    for (int n = node; n >= 0; n = nodes[static_cast<size_t>(n)].parent) path.push_back(n);
    std::reverse(path.begin(), path.end());
    return path;
}

PoeHighlight SelectHighlight(const UiWalk& walk, const HostAnchor& host) {
    PoeHighlight r;
    const UiText* label = FindLabel(walk, [&](const std::string& t) { return MatchHighlightAnchor(t, host) >= 0; });
    if (label) {
        r.language = static_cast<GameLanguage>(MatchHighlightAnchor(label->text, host));
    } else {
        label = FindLabel(walk, [](const std::string& t) {
            const std::string folded = FoldCase(t);
            for (const char* id : kAnchorIds)
                if (folded.find(id) != std::string::npos) return true;
            return false;
        });
    }
    if (!label) {
        r.why = "no label";
        return r;
    }
    r.x = label->x;
    r.y = label->y;
    r.labelNode = label->node;

    bool field = false, unread = false;
    for (size_t n = 0; n < walk.nodes.size(); ++n) {
        if (!InFieldBox(walk, label->node, static_cast<int>(n))) continue;
        field = true;
        unread = unread || walk.nodes[n].unreadText;
    }
    const UiText* value = nullptr;
    bool hint = false, several = false;
    for (const auto& t : walk.texts) {
        if (!InFieldBox(walk, label->node, t.node) || TrimAscii(t.text).empty()) continue;
        if (IsPlaceholderText(t.text)) {
            hint = true;
            continue;
        }
        if (value && value->text != t.text) several = true;
        value = &t;
    }
    if (!field) {
        r.why = "no field beside the label";
    } else if (unread) {
        r.why = "the field's text cannot be read";
    } else if (several || (hint && value)) {
        r.why = "several texts in the field";
    } else {
        r.field = value ? SearchField::Typed : SearchField::Empty;
        r.found = value || hint;
        if (value) r.filter = TrimAscii(value->text);
    }
    return r;
}

UiCapture CaptureUi(const PluginSDK::Context* ctx, size_t maxTexts) {
    UiCapture c;
    if (!ctx) return c;
    UiWalk walk = WalkUi(ctx, ctx->Ui.GetGameUiRoot(), 0);
    c.poe = SelectHighlight(walk, ReadHostAnchor(ctx));
    c.poe.nodesVisited = static_cast<int>(walk.nodes.size());
    c.gameLabel = ctx->Lang.GameString("StashPanelSearchLabel");
    c.textCount = walk.texts.size();
    c.budgetEnded = walk.budgetEnded;

    const int label = c.poe.labelNode, row = ParentOf(walk, label);
    std::vector<UiText> others;
    for (auto& t : walk.texts) {
        if (label < 0) {
            others.push_back(std::move(t));
            continue;
        }
        if (t.node == label) {
            c.labelText = t.text;
            c.texts.push_back(std::move(t));
            continue;
        }
        RowText r;
        r.dx = t.x - c.poe.x;
        r.dy = t.y - c.poe.y;
        const std::vector<int> path = walk.PathTo(t.node);
        if (InFieldBox(walk, label, t.node)) r.place = RowText::Place::Field;
        else if (std::find(path.begin(), path.end(), row) != path.end()) r.place = RowText::Place::Row;
        if (r.place == RowText::Place::Elsewhere && std::fabs(r.dy) > kRowHeight) {
            others.push_back(std::move(t));
            continue;
        }
        r.text = std::move(t);
        c.row.push_back(std::move(r));
    }
    std::stable_sort(c.row.begin(), c.row.end(), [](const RowText& a, const RowText& b) {
        return a.place != b.place ? a.place < b.place : std::fabs(a.dx) < std::fabs(b.dx);
    });
    for (const RowText& r : c.row) c.texts.push_back(r.text);
    for (auto& t : others) {
        if (c.texts.size() >= maxTexts) break;
        c.texts.push_back(std::move(t));
    }
    return c;
}

PoeHighlight HighlightReader::Read(const PluginSDK::Context* ctx, Clock::time_point now) {
    if (!ctx) return {};
    const HostAnchor host = ReadHostAnchor(ctx);
    const uintptr_t root = ctx->Ui.GetGameUiRoot();
    int visited = 0;

    if (!m_path.empty() && m_path.front() == root &&
        std::chrono::duration_cast<std::chrono::milliseconds>(now - m_fullWalkAt).count() < kFullWalkMs) {
        // The panel counts only while everything above it is visible: a closed one keeps its texts.
        bool shown = true;
        for (size_t i = 0; shown && i + 1 < m_path.size(); ++i, ++visited) shown = ctx->Ui.IsVisible(m_path[i]);
        if (shown) {
            const UiWalk walk = WalkUi(ctx, m_path.back(), static_cast<int>(m_path.size()) - 1);
            visited += static_cast<int>(walk.nodes.size());
            PoeHighlight r = SelectHighlight(walk, host);
            r.nodesVisited = visited;
            if (r.field != SearchField::Unreadable) return r;
        }
    }

    const UiWalk walk = WalkUi(ctx, root, 0);
    visited += static_cast<int>(walk.nodes.size());
    PoeHighlight r = SelectHighlight(walk, host);
    r.nodesVisited = visited;
    m_path = r.field != SearchField::Unreadable ? PanelPath(walk, r.labelNode) : std::vector<uintptr_t>();
    m_fullWalkAt = now;
    return r;
}

} // namespace QuickStashGame
