// TAKE: item search text, matching, and click targets.
//
// Copyright (C) Omer Faruk ARPA and POEFixer contributors.
// Licensed under the GNU General Public License v3.0 (see LICENSE).
#include "WithdrawPlanner.h"

#include "CopyText.h"
#include "ItemClasses.h"
#include "PanelDetector.h"

#include <algorithm>
#include <cstring>

namespace QuickStashGame {

const char* AggregatedLabel(int key) {
    switch (key) {
        case kAggItemRarity:           return "Item Rarity";
        case kAggPackSize:             return "Monster Pack Size";
        case kAggMonsterRarity:        return "Monster Rarity";
        case kAggMonsterEffectiveness: return "Monster Effectiveness";
        case kAggWaystoneDropChance:   return "Waystone Drop Chance";
        default:                       return nullptr;
    }
}

ModLanguage ResolveModLanguage(const PluginSDK::Context* ctx, int setting, GameLanguage labelLanguage) {
    GameLanguage host = GameLanguage::Auto;
    if (ctx) {
        const PluginSDK::GameLanguageInfo info = ctx->Lang.GameLanguage();
        if (info.known) host = GameLanguageFromCsdName(info.csdName);
    }
    const GameLanguage effective = EffectiveGameLanguage(setting, host, labelLanguage);
    ModLanguage language;
    language.hostName = GameLanguageHostName(effective);
    if (ctx && language.Localized())
        language.corrupted = ctx->Lang.GameString("ItemPopupCorrupted", GameLanguageGameCode(effective));
    return language;
}

std::string BuildNameSearchText(const PluginSDK::InventoryItem& item) {
    std::string s;
    s.reserve(item.BaseTypeName.size() + item.UniqueName.size() + 1);
    s += item.BaseTypeName;
    s += '\n';
    s += item.UniqueName;
    return s;
}

std::string BuildClassSearchText(const std::string& metadataPath, const ModLanguage& language) {
    std::string s;
    if (const ItemClassText* cls = FindItemClass(metadataPath))
        AppendItemClass(s, *cls, language.Localized() ? ItemClassLanguageColumn(language.hostName) : -1);
    return s;
}

std::string BuildDirectNameText(const PluginSDK::Context* ctx, const PluginSDK::InventoryItem& item) {
    std::string s;
    if (!ctx || !item.Address) return s;
    const std::string base = ctx->Inventory.ReadItemBaseTypeName(item.Address);
    if (base.empty()) return s;  // no item there; a name proves nothing (see the header)
    if (base != item.BaseTypeName) {
        s += '\n';
        s += base;
    }
    const std::string unique = ctx->Inventory.ReadItemUniqueName(item.Address);
    if (!unique.empty() && unique != item.UniqueName) {
        s += '\n';
        s += unique;
    }
    return s;
}

std::string BuildFactText(const PluginSDK::InventoryItem& item, const PluginSDK::ItemMods* mods,
                          const ModLanguage& language) {
    ItemFacts facts;
    if (const ItemClassText* cls = FindItemClass(item.Path)) facts.classId = ItemClassId(*cls);
    facts.waystoneTier = ParseWaystoneTier(item.Path);
    if (mods && mods->Valid) {
        facts.modsRead = true;
        facts.rarity = mods->Rarity;
        facts.itemLevel = mods->ItemLevel;
        facts.requiredLevel = mods->RequiredLevel;
        facts.identified = mods->IsIdentified;
    }
    std::string s;
    AppendFactLines(s, facts, language.Localized() ? ItemClassLanguageColumn(language.hostName) : -1);
    if (mods && mods->Valid && mods->IsCorrupted) AppendCorrupted(s, language);
    return s;
}

ModTextResult BuildModText(const PluginSDK::Context* ctx, const PluginSDK::InventoryItem& item,
                           const PluginSDK::ItemMods& mods, const ModLanguage& language) {
    ModTextResult r;
    if (!ctx || !item.Address) return r;
    const bool localized = language.Localized();
    std::string& s = r.text;
    const std::vector<PluginSDK::Mod>* groups[] = {
        &mods.ImplicitMods, &mods.ExplicitMods, &mods.EnchantMods, &mods.HellscapeMods, &mods.CrucibleMods};
    for (const auto* g : groups) {
        for (const auto& m : *g) {
            // Mod.Name is a stat id, not display text, and stays out: with it short
            // searches match items the game does not highlight.
            if (!m.AffixName.empty()) { s += '\n'; s += m.AffixName; }
            if (m.StatKey.empty()) continue;
            const std::string line = ctx->Inventory.FormatStat(m.StatKey, m.Value0, m.Value1);
            if (!line.empty()) { s += '\n'; s += line; }
            if (localized) {
                bool pending = false;
                const std::string loc = ctx->Inventory.FormatStatLocalized(m.StatKey, m.Value0, m.Value1,
                                                                           language.hostName, &pending);
                if (pending) r.pending = true;
                if (!loc.empty() && loc != line) { s += '\n'; s += loc; }
            }
        }
    }
    for (const auto& kv : ctx->Inventory.ReadItemAggregatedStats(item.Address)) {
        if (kv.second == 0) continue;
        if (const char* lbl = AggregatedLabel(kv.first)) {
            s += '\n';
            s += lbl;
            // In a non-English game, also the line the game itself shows for the stat.
            const char* statId = AggregatedStatId(kv.first);
            if (localized && statId) {
                bool pending = false;
                const std::string loc = ctx->Inventory.FormatStatLocalized(
                    statId, static_cast<float>(kv.second), 0.0f, language.hostName, &pending);
                if (pending) r.pending = true;
                if (!loc.empty()) { s += '\n'; s += loc; }
            }
        }
    }
    return r;
}

namespace {

long long MsBetween(ItemTextCache::Clock::time_point from, ItemTextCache::Clock::time_point to) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(to - from).count();
}

} // namespace

void ItemTextCache::BeginPass(Clock::time_point now) {
    // After a pause (a run, the game's own result in use) every item counts as not seen of late.
    m_pass += m_pass != 0 && MsBetween(m_now, now) > kPauseMs ? 2 : 1;
    m_now = now;
    m_nameBudget = kMaxNameReadsPerPass;
    m_modBudget = kMaxModReadsPerPass;
    m_checkBudget = kMaxChecksPerPass;
    m_refreshBudget = kMaxRefreshesPerPass;
    m_rereadMs = 0.0;
    m_searches = 0;
    if (m_map.size() > kItemTextCacheMax) m_map.clear();
}

// Whether to read the mods of an entry with a text once more, and the budget for it.
bool ItemTextCache::TakeReread(const Entry& e) {
    if (m_modBudget <= 0 || m_rereadMs >= kMaxRereadMsPerPass) return false;
    if (e.suspect) {
        if (m_checkBudget <= 0) return false;
        --m_checkBudget;
    } else {
        const long long age = MsBetween(e.readAt, m_now);
        const bool retry = e.failures > 0 && e.failures < kMaxFailedReads && age >= kRetryFailedReadMs;
        const bool old = e.goodRead && age >= kRefreshAfterMs;
        if ((!retry && !old) || m_refreshBudget <= 0) return false;
        --m_refreshBudget;
    }
    --m_modBudget;
    return true;
}

const std::string& ItemTextCache::Text(const PluginSDK::Context* ctx, const PluginSDK::InventoryItem& item,
                                       bool readMods, const ModLanguage& language, bool& complete) {
    return Refresh(ctx, item, readMods, language, complete).combined;
}

bool ItemTextCache::Matches(const PluginSDK::Context* ctx, const PluginSDK::InventoryItem& item, bool readMods,
                            const ModLanguage& language, const SearchQuery& query, bool& complete) {
    Entry& e = Refresh(ctx, item, readMods, language, complete);
    if (e.judgedFor != query.Id()) {
        ++m_searches;
        e.matched = query.Matches(e.combined);
        e.judgedFor = query.Id();
    }
    return e.matched;
}

ItemTextCache::Entry& ItemTextCache::Refresh(const PluginSDK::Context* ctx, const PluginSDK::InventoryItem& item,
                                             bool readMods, const ModLanguage& language, bool& complete) {
    const std::string_view languageName = language.hostName ? language.hostName : "";
    Entry& e = m_map[item.Address];
    if (e.seenPass == 0 || e.path != item.Path || e.language != languageName) {
        e = Entry{};
        e.path = item.Path;
        e.language = languageName;
        e.classFolded = FoldCase(BuildClassSearchText(item.Path, language));
        // What the class alone settles needs no mods read (CopyText.h).
        const ItemClassText* cls = FindItemClass(item.Path);
        e.factsFromRead = !cls || FactsNeedModsRead(ItemClassId(*cls));
        e.modsFromRead = !cls || !ClassWithoutMods(ItemClassId(*cls));
        e.factsFolded = FoldCase(BuildFactText(item, nullptr, language));
    } else if (e.seenPass + 1 < m_pass || e.slotX != item.SlotX || e.slotY != item.SlotY) {
        e.suspect = true;
    }
    e.seenPass = m_pass;
    e.slotX = item.SlotX;
    e.slotY = item.SlotY;
    const std::string source = BuildNameSearchText(item);
    if (e.listSource != source) {
        e.listSource = source;
        e.listFolded = FoldCase(source);
        e.combinedValid = false;
    }
    complete = true;
    // One mods read serves the copy text lines (rarity, item level, requirement; always) and the
    // mod lines (only with "Search item mods too").
    const bool wantMods = readMods && e.modsFromRead;
    bool refreshed = false;
    if (e.factsFromRead || wantMods) {
        const bool unread = (e.factsFromRead && !e.factsRead) || (wantMods && !e.modsRead);
        bool read = false;
        if (!unread) {
            read = TakeReread(e);
        } else if (m_modBudget > 0) {
            --m_modBudget;
            read = true;
        } else {
            complete = false;
        }
        if (read) {
            const auto started = Clock::now();
            // ReadItemMods is the live check: it answers nothing for an address that is no item any
            // more. The item level tells a reading from one that found no mods data, an item the game
            // was just updating for example.
            PluginSDK::ItemMods mods{};
            if (ctx && item.Address) mods = ctx->Inventory.ReadItemMods(item.Address);
            const bool good = mods.Valid && mods.ItemLevel > 0;
            // A failed reading replaces nothing and holds nothing up: the item is searched by what is
            // known until a later one succeeds.
            if (good && e.factsFromRead) e.factsFolded = FoldCase(BuildFactText(item, &mods, language));
            e.factsRead = true;
            if (wantMods) {
                bool pending = false;
                if (good) {
                    const ModTextResult modText = BuildModText(ctx, item, mods, language);
                    e.modsFolded = FoldCase(modText.text);
                    pending = modText.pending;
                }
                e.modsRead = !pending;  // localized text still loading: read again next pass
                if (pending) complete = false;
            }
            e.combinedValid = e.combinedValid && !good;
            refreshed = good && e.goodRead;
            e.goodRead = e.goodRead || good;
            e.failures = good ? 0 : e.failures + 1;
            e.suspect = false;
            e.readAt = m_now;
            if (!unread) m_rereadMs += std::chrono::duration<double, std::milli>(Clock::now() - started).count();
        }
    }
    if (!e.namesRead || refreshed) {
        if (m_nameBudget > 0) {
            --m_nameBudget;
            e.namesFolded = FoldCase(BuildDirectNameText(ctx, item));
            e.namesRead = true;
            e.combinedValid = false;
        } else if (!e.namesRead) {
            complete = false;
        }
    }
    const bool withMods = readMods && !e.modsFolded.empty();
    if (!e.combinedValid || e.combinedMods != withMods) {
        e.combined = e.listFolded;
        e.combined += e.classFolded;
        e.combined += e.factsFolded;
        e.combined += e.namesFolded;
        if (withMods) e.combined += e.modsFolded;
        e.combinedMods = withMods;
        e.combinedValid = true;
        e.judgedFor = 0;
    }
    return e;
}

namespace {

bool GridLayoutPlausible(const PluginSDK::Inventory& inv, float displayW) {
    if (inv.TotalBoxesY < 6) return false;
    if (inv.Grid.CellSize > 0.0f && static_cast<float>(inv.TotalBoxesX) * inv.Grid.CellSize > displayW)
        return false;
    return true;
}

struct Hit {
    int slotY = 0;
    int slotX = 0;
    ScreenRect rect;
};

} // namespace

std::optional<ScreenRect> ResolveItemRect(const PluginSDK::Inventory& inv, const PluginSDK::InventoryItem& item,
                                          float displayW, float displayH) {
    if (ItemOnScreen(item, displayW, displayH))
        return ScreenRect{item.ScreenX, item.ScreenY, item.ScreenW, item.ScreenH};
    if (inv.Grid.Valid && GridOnScreen(inv, displayW, displayH) && inv.Grid.CellSize > 0.0f &&
        GridLayoutPlausible(inv, displayW)) {
        const float cell = inv.Grid.CellSize;
        const int w = std::max(item.Width, 1);
        const int h = std::max(item.Height, 1);
        ScreenRect r{inv.Grid.GridScreenX + static_cast<float>(item.SlotX) * cell,
                     inv.Grid.GridScreenY + static_cast<float>(item.SlotY) * cell,
                     static_cast<float>(w) * cell, static_cast<float>(h) * cell};
        const float cx = r.x + r.w * 0.5f, cy = r.y + r.h * 0.5f;
        if (cx < 0.0f || cy < 0.0f || cx >= displayW || cy >= displayH) return std::nullopt;
        return r;
    }
    return std::nullopt;
}

WithdrawSelection SelectWithdrawTargets(const PluginSDK::Context* ctx, const PluginSDK::Inventory& inv,
                                        float displayW, float displayH, ItemTextCache& cache,
                                        const SearchQuery& query, bool readMods, const ModLanguage& language,
                                        const GameHighlightResult* game) {
    WithdrawSelection sel;
    const bool useGame = game && game->verdict != GameVerdict::Unavailable && !query.RawEmpty();
    if (useGame && game->verdict == GameVerdict::Pending) sel.pending = true;
    if (!useGame) cache.BeginPass();
    std::vector<Hit> hits;
    hits.reserve(inv.Items.size());
    int qty = 0;
    for (const auto& item : inv.Items) {
        const auto rect = ResolveItemRect(inv, item, displayW, displayH);
        if (!rect) continue;
        if (useGame) {
            if (!game->matched.contains(item.Address)) continue;
        } else if (!query.RawEmpty()) {
            if (query.Empty()) continue;
            bool complete = true;
            const bool matched = cache.Matches(ctx, item, readMods, language, query, complete);
            if (!complete) sel.pending = true;
            if (!matched) continue;
        }
        hits.push_back(Hit{item.SlotY, item.SlotX, *rect});
        qty += item.StackCount > 0 ? item.StackCount : 1;
    }
    std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) {
        if (a.slotY != b.slotY) return a.slotY < b.slotY;
        return a.slotX < b.slotX;
    });
    sel.rects.reserve(hits.size());
    for (const auto& h : hits) sel.rects.push_back(h.rect);
    sel.totalQty = qty;
    return sel;
}

} // namespace QuickStashGame
