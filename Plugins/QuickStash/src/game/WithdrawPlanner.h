// TAKE: which items of the open tab match the search, and where they are.
//
// Copyright (C) Omer Faruk ARPA and POEFixer contributors.
// Licensed under the GNU General Public License v3.0 (see LICENSE).
#pragma once

#include "GameHighlight.h"
#include "Languages.h"
#include "TextMatch.h"
#include "TransferPlanner.h"
#include "../../../../POEFixer/plugin_sdk/PluginSDK.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace QuickStashGame {

struct ScreenRect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
};

inline ScreenPoint RectCenter(const ScreenRect& r) {
    return ScreenPoint{static_cast<int>(r.x + r.w * 0.5f + 0.5f), static_cast<int>(r.y + r.h * 0.5f + 0.5f)};
}

// Item reads per pass. While items are unread the worker repeats the pass sooner, so a full tab is
// covered within a few hundred milliseconds.
inline constexpr int    kMaxNameReadsPerPass = 200;
inline constexpr int    kMaxModReadsPerPass  = 120;
inline constexpr size_t kItemTextCacheMax    = 4000;

// Mod reads made once more, inside kMaxModReadsPerPass: an item that may be another one by now, and
// an old or a failed reading.
inline constexpr int    kMaxChecksPerPass    = 40;
inline constexpr int    kMaxRefreshesPerPass = 10;
inline constexpr double kMaxRereadMsPerPass  = 15.0;
inline constexpr int    kRefreshAfterMs      = 20000;  // currency used on an item keeps its address and path
inline constexpr int    kRetryFailedReadMs   = 2000;
inline constexpr int    kMaxFailedReads      = 3;      // in a row; some items have no mods data at all
inline constexpr int    kPauseMs             = 1000;   // longer between two passes: items may have changed

// Waystone "final from map" stats that carry no mod line of their own: runtime stat ids (Stats.dat
// row + 1) of the Ids AggregatedStatId names, here of PoE2 1.0.1 (23.12.2026 unpack). They move with
// every patch: re-derive each by its Id (tools/plugin_stat_ids/check.py holds them to the table).
inline constexpr int kAggItemRarity           = 8103;
inline constexpr int kAggPackSize             = 8104;
inline constexpr int kAggMonsterRarity        = 8105;
inline constexpr int kAggMonsterEffectiveness = 8106;
inline constexpr int kAggWaystoneDropChance   = 8107;

const char* AggregatedLabel(int key);

// The Stats.dat Id of an aggregated stat (FormatStatLocalized words it in the game language);
// nullptr for any other key.
inline const char* AggregatedStatId(int key) {
    switch (key) {
        case kAggItemRarity:           return "map_item_drop_rarity_+%_final_from_map";
        case kAggPackSize:             return "map_pack_size_+%_final_from_map";
        case kAggMonsterRarity:
            return "map_number_of_magic_and_rare_packs_+%_final_and_rare_monster_modifiers_chance_+%_final_from_map";
        case kAggMonsterEffectiveness: return "map_monster_potency_+%_final_from_map";
        case kAggWaystoneDropChance:   return "map_map_item_drop_chance_+%_final_from_map";
        default:                       return nullptr;
    }
}

// The game language item text is searchable in besides English.
struct ModLanguage {
    const char* hostName = nullptr;  // FormatStatLocalized's name; nullptr or "English": English only
    std::string corrupted;           // the game's "Corrupted" in that language (ItemPopupCorrupted), "" = none

    bool Localized() const {
        return hostName && *hostName && std::string_view(hostName) != "English";
    }
    bool operator==(const ModLanguage& o) const {
        return std::string_view(hostName ? hostName : "") == std::string_view(o.hostName ? o.hostName : "") &&
               corrupted == o.corrupted;
    }
};

// EffectiveGameLanguage for `setting` (a GameLanguage), the host's game language and `labelLanguage`,
// with the game's own "Corrupted" in that language.
ModLanguage ResolveModLanguage(const PluginSDK::Context* ctx, int setting, GameLanguage labelLanguage);

// A "Corrupted" line for the English search, plus the game's own word when it is another one.
inline void AppendCorrupted(std::string& s, const ModLanguage& language) {
    s += "\nCorrupted";
    if (!language.corrupted.empty() && language.corrupted != "Corrupted") {
        s += '\n';
        s += language.corrupted;
    }
}

// Base type and unique name as the inventory listing gives them.
std::string BuildNameSearchText(const PluginSDK::InventoryItem& item);

// AppendItemClass for a metadata path, in English plus `language`; "" for a path the class table does
// not know.
std::string BuildClassSearchText(const std::string& metadataPath, const ModLanguage& language);

// The host's names for the item's address where they differ from the listing's, as '\n'-led lines (a
// host whose listing names are not localized). No proof that the item still exists: for an item on
// screen hosts since desktop 415 answer from the listing itself.
std::string BuildDirectNameText(const PluginSDK::Context* ctx, const PluginSDK::InventoryItem& item);

struct ModTextResult {
    std::string text;
    bool        pending = false;  // localized text still loading on the host: ask again later
};

// AppendFactLines (CopyText.h) for the item, and "Corrupted", in English plus `language`. `mods`: the
// item's mods read; nullptr or not Valid = unread: only what its path and class tell is written.
std::string BuildFactText(const PluginSDK::InventoryItem& item, const PluginSDK::ItemMods* mods,
                          const ModLanguage& language);

// Affix names, formatted stat lines and the waystone reward stats (never Mod.Name, a stat id), as
// '\n'-led lines in English plus `language`.
ModTextResult BuildModText(const PluginSDK::Context* ctx, const PluginSDK::InventoryItem& item,
                           const PluginSDK::ItemMods& mods, const ModLanguage& language);

// Searchable text per item, folded for matching, cached by item address and
// metadata path across passes. Owned and used by one thread.
//
// Neither names an item for good: the game builds another item of the same base at a freed address,
// and currency changes the mods in place. So the mods are read again, the old text staying until
// then, when the item has another slot or was not asked for in the last pass, when its reading is
// kRefreshAfterMs old, and kRetryFailedReadMs after a failed one.
class ItemTextCache {
public:
    using Clock = std::chrono::steady_clock;

    void BeginPass(Clock::time_point now = Clock::now());
    void Clear() { m_map.clear(); }
    size_t Size() const { return m_map.size(); }

    // Folded searchable text. `complete` is false while a name or mod read for
    // this item is still waiting for this pass's budget.
    const std::string& Text(const PluginSDK::Context* ctx, const PluginSDK::InventoryItem& item,
                            bool readMods, const ModLanguage& language, bool& complete);

    // Whether `query` finds the item by that text. The search itself runs only when the text or the
    // query is another one than at the last call: a pass over an unchanged tab is a few compares.
    bool Matches(const PluginSDK::Context* ctx, const PluginSDK::InventoryItem& item, bool readMods,
                 const ModLanguage& language, const SearchQuery& query, bool& complete);
    int SearchesThisPass() const { return m_searches; }

private:
    struct Entry {
        std::string path;
        std::string language;    // ModLanguage::hostName the texts were built in
        std::string listSource;  // BaseTypeName + '\n' + UniqueName the fold was built from
        std::string listFolded;
        std::string classFolded;
        std::string factsFolded;  // the copy text lines (rarity, item level, ...)
        std::string namesFolded;
        std::string modsFolded;
        std::string combined;
        uint64_t judgedFor = 0;     // the SearchQuery (its Id) `matched` is the verdict of; 0 = none
        bool matched = false;
        bool factsFromRead = true;  // the class alone does not tell every copy text line
        bool modsFromRead = true;   // the class may have mods
        bool factsRead = false;     // read, or tried
        bool modsRead = false;
        bool namesRead = false;
        bool combinedMods = false;
        bool combinedValid = false;
        bool goodRead = false;      // some mods reading of this item succeeded
        bool suspect = false;       // may be another item than the one that was read
        int  failures = 0;          // failed mods readings in a row
        int  slotX = 0;
        int  slotY = 0;
        uint64_t seenPass = 0;      // the last pass that asked for it; 0 = new
        Clock::time_point readAt{}; // the last mods reading, good or not
    };

    Entry& Refresh(const PluginSDK::Context* ctx, const PluginSDK::InventoryItem& item, bool readMods,
                   const ModLanguage& language, bool& complete);
    bool TakeReread(const Entry& e);

    std::unordered_map<uintptr_t, Entry> m_map;
    uint64_t m_pass = 0;
    Clock::time_point m_now{};
    int m_nameBudget = 0;
    int m_modBudget = 0;
    int m_checkBudget = 0;
    int m_refreshBudget = 0;
    double m_rereadMs = 0.0;    // spent on reads made once more this pass
    int m_searches = 0;
};

// Screen rectangle of an item on the open tab: its own rect on special tabs,
// grid math on normal ones. nullopt when it is not on screen.
std::optional<ScreenRect> ResolveItemRect(const PluginSDK::Inventory& inv, const PluginSDK::InventoryItem& item,
                                          float displayW, float displayH);

struct WithdrawSelection {
    std::vector<ScreenRect> rects;   // in click order (row by row)
    int  totalQty = 0;               // stack sizes summed (1 for unstacked items)
    bool pending = false;            // some items' text not read yet: the count may still change
};

// `game`: the game's own result for the tab; used unless nullptr or Unavailable (then the plugin's
// search over ItemTextCache decides). Pending marks the selection pending. A blank search box takes
// every item on screen; a typed text without a term yet takes what the game says, else nothing.
WithdrawSelection SelectWithdrawTargets(const PluginSDK::Context* ctx, const PluginSDK::Inventory& inv,
                                        float displayW, float displayH, ItemTextCache& cache,
                                        const SearchQuery& query, bool readMods, const ModLanguage& language,
                                        const GameHighlightResult* game = nullptr);

} // namespace QuickStashGame
