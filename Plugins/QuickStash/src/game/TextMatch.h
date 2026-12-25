// Item search for TAKE: Unicode case folding and the game's "Highlight Items"
// query rules (space-separated terms that must all match, "quoted phrases",
// a leading ! to exclude, a|b alternatives, regular expressions, and the
// filters "ilvl:80" / "tier:15"). Like the game, every term is tested against
// each line of the item's text on its own.
//
// Copyright (C) Omer Faruk ARPA and POEFixer contributors.
// Licensed under the GNU General Public License v3.0 (see LICENSE).
#pragma once

#include <cstdint>
#include <memory>
#include <regex>
#include <string>
#include <string_view>
#include <vector>

namespace QuickStashGame {

// Folds UTF-8 text for comparison in any client language: lower case (Cyrillic,
// Latin with accents, Greek, ...), then without accents as the game compares
// (e for an e with an accent, the Cyrillic ye for yo; other scripts' marks and the
// Cyrillic short i stay). Text that is not valid UTF-8 is lower-cased as ASCII only.
std::string FoldCase(std::string_view utf8);

// The words of the game's search filters, in every language the search covers (English and the
// game language): a token "<alias>:<value>" whose alias is one of `aliases` becomes the line
// "<label>: <value>" for each of `labels` (a whole line for a number, a regular expression for a
// [bracketed] value), as the game rewrites "ilvl:80" into "Item Level: 80".
struct SearchFilter {
    std::vector<std::string> aliases;  // "ilvl", "item level", ...
    std::vector<std::string> labels;   // "Item Level", ...
};
struct SearchFilters {
    SearchFilter itemLevel;     // ClientStrings SearchFilterItemLevel / ItemDisplayStringItemLevel
    SearchFilter waystoneTier;  // ClientStrings SearchFilterMapTier / ItemDisplayMapTier
};

// Regular expressions over folded text. The lines and the expression's letters outside ASCII are
// lower case already, so only ASCII letters are left to compare without case. The standard traits ask
// the locale for every single letter, up to half the time of a search.
struct FoldedRegexTraits : std::regex_traits<wchar_t> {
    wchar_t translate_nocase(wchar_t c) const {
        return c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c - L'A' + L'a') : c;
    }
};
using FoldedRegex = std::basic_regex<wchar_t, FoldedRegexTraits>;

class SearchQuery {
public:
    SearchQuery() = default;
    explicit SearchQuery(const std::string& raw, const SearchFilters* filters = nullptr);

    // The search box is empty (blank): every item matches, TAKE takes the whole tab.
    bool RawEmpty() const { return m_rawEmpty; }
    // No term to test: a blank box, or a text that is none yet ("!", a lone quote).
    bool Empty() const { return m_terms.empty(); }

    // `foldedHaystack` is the item's searchable text after FoldCase, one
    // name or mod line per '\n'-separated line. A term matches when one line
    // has it; a regular expression never spans two lines and works on whole
    // characters. A typed text without a term matches nothing.
    bool Matches(const std::string& foldedHaystack) const;

    const std::string& Raw() const { return m_raw; }

    // Unique per query built (copies share it), never 0: a verdict of Matches for an unchanged text
    // holds as long as the number is the same.
    uint64_t Id() const { return m_id; }

private:
    struct Alternative {
        std::string literal;                   // folded literal text
        bool wholeLine = false;                // the literal must be the whole line (a filter number)
        std::shared_ptr<const FoldedRegex> re; // set for a regular-expression term
    };
    struct Term {
        bool negate = false;
        std::vector<Alternative> alternatives;
    };
    static bool HasRegexSyntax(std::string_view token);
    // A filter token ("ilvl:80", "tier:[1-9]"): its alternatives, or false when it is none.
    static bool ParseFilter(const std::string& body, const SearchFilters& filters, std::vector<Alternative>& out);

    static uint64_t NextId();

    uint64_t m_id = NextId();
    std::string m_raw;
    bool m_rawEmpty = true;
    bool m_hasRegex = false;   // some term needs the lines in UTF-16
    std::vector<Term> m_terms;
};

} // namespace QuickStashGame
