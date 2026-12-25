// Item search for TAKE: case folding and query parsing.
//
// Copyright (C) Omer Faruk ARPA and POEFixer contributors.
// Licensed under the GNU General Public License v3.0 (see LICENSE).
#include "TextMatch.h"

#include <Windows.h>

#include <array>
#include <atomic>

namespace QuickStashGame {
namespace {

std::string AsciiLower(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

bool IsSpace(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

// UTF-16 of a UTF-8 text; "" when it is empty, too long or (with MB_ERR_INVALID_CHARS) not valid.
std::wstring ToWide(std::string_view utf8, DWORD flags) {
    if (utf8.empty() || utf8.size() > 0x7FFFFFFF) return {};
    const int srcLen = static_cast<int>(utf8.size());
    const int len = ::MultiByteToWideChar(CP_UTF8, flags, utf8.data(), srcLen, nullptr, 0);
    if (len <= 0) return {};
    std::wstring wide(static_cast<size_t>(len), L'\0');
    ::MultiByteToWideChar(CP_UTF8, flags, utf8.data(), srcLen, wide.data(), len);
    return wide;
}

// A lower-case letter without its accent. Latin letters by Unicode's own decomposition, and the
// Cyrillic yo; a letter with no plain form (o with a stroke, ae, the sharp s) stays.
wchar_t WithoutAccent(wchar_t c) {
    constexpr wchar_t kFirst = 0x00C0, kLast = 0x024F;   // Latin-1 letters, Latin Extended-A and -B
    if (c == 0x0451) return 0x0435;
    if (c < kFirst || c > kLast) return c;
    static const std::array<wchar_t, kLast - kFirst + 1> plain = [] {
        std::array<wchar_t, kLast - kFirst + 1> t{};
        for (size_t i = 0; i < t.size(); ++i) {
            const wchar_t letter = static_cast<wchar_t>(kFirst + i);
            wchar_t parts[8] = {};
            const int n = ::FoldStringW(MAP_COMPOSITE, &letter, 1, parts, 8);
            const bool latin = n > 1 && parts[0] >= L'a' && parts[0] <= L'z';
            t[i] = latin ? parts[0] : letter;
        }
        return t;
    }();
    return plain[static_cast<size_t>(c - kFirst)];
}

// Lower case, then without accents: one UTF-16 unit for each, so positions stay.
bool FoldWide(std::wstring& s) {
    if (s.empty()) return true;
    const int len = static_cast<int>(s.size());
    if (::LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, s.c_str(), len, s.data(), len, nullptr, nullptr, 0) != len)
        return false;
    for (wchar_t& c : s) c = WithoutAccent(c);
    return true;
}

} // namespace

std::string FoldCase(std::string_view utf8) {
    bool ascii = true;
    for (char c : utf8) {
        if (static_cast<unsigned char>(c) >= 0x80) { ascii = false; break; }
    }
    if (ascii) return AsciiLower(utf8);

    std::wstring wide = ToWide(utf8, MB_ERR_INVALID_CHARS);
    if (wide.empty() || !FoldWide(wide)) return AsciiLower(utf8);

    const int wideLen = static_cast<int>(wide.size());
    const int outLen = ::WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), wideLen, nullptr, 0, nullptr, nullptr);
    if (outLen <= 0) return AsciiLower(utf8);
    std::string out(static_cast<size_t>(outLen), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), wideLen, out.data(), outLen, nullptr, nullptr);
    return out;
}

bool SearchQuery::HasRegexSyntax(std::string_view token) {
    for (char c : token) {
        switch (c) {
            case '.': case '*': case '+': case '?': case '[': case ']':
            case '(': case ')': case '{': case '}': case '^': case '$': case '\\':
                return true;
            default:
                break;
        }
    }
    return false;
}

namespace {

std::string TrimSpaces(std::string_view s) {
    size_t a = 0, b = s.size();
    while (a < b && IsSpace(s[a])) ++a;
    while (b > a && IsSpace(s[b - 1])) --b;
    return std::string(s.substr(a, b - a));
}

std::string EscapeRegex(std::string_view s) {
    std::string out;
    for (char c : s) {
        switch (c) {
            case '.': case '*': case '+': case '?': case '[': case ']': case '(': case ')': case '{':
            case '}': case '^': case '$': case '\\': case '|': case '/':
                out += '\\';
                break;
            default:
                break;
        }
        out += c;
    }
    return out;
}

// A regular expression over folded lines, in UTF-16 so that '.', '?', '{n}' and [..] take whole
// characters. Its letters outside ASCII are folded like the lines; ASCII stays as typed, because
// the case of an escape is its meaning (\S and \s differ) and icase covers the letters. nullptr when
// it is not a valid expression.
std::shared_ptr<const FoldedRegex> MakeRegex(const std::string& pattern) {
    std::wstring wide = ToWide(pattern, MB_ERR_INVALID_CHARS);
    std::wstring folded = wide;
    if (wide.empty() || !FoldWide(folded)) return nullptr;
    for (size_t i = 0; i < wide.size(); ++i)
        if (wide[i] >= 0x80) wide[i] = folded[i];
    try {
        return std::make_shared<const FoldedRegex>(
            wide, std::regex_constants::ECMAScript | std::regex_constants::icase | std::regex_constants::nosubs);
    } catch (const std::regex_error&) {
        return nullptr;
    }
}

template <typename Char>
std::vector<std::basic_string_view<Char>> SplitLines(std::basic_string_view<Char> text) {
    std::vector<std::basic_string_view<Char>> lines;
    for (size_t pos = 0; pos <= text.size();) {
        size_t end = text.find(static_cast<Char>('\n'), pos);
        if (end == text.npos) end = text.size();
        if (end > pos) lines.push_back(text.substr(pos, end - pos));
        pos = end + 1;
    }
    return lines;
}

bool AllDigits(std::string_view s) {
    if (s.empty()) return false;
    for (char c : s)
        if (c < '0' || c > '9') return false;
    return true;
}

} // namespace

bool SearchQuery::ParseFilter(const std::string& body, const SearchFilters& filters, std::vector<Alternative>& out) {
    // The game: ^[ ]*(?:<aliases>)[ ]*:[ ]*(?:[0-9]+|\[.*\])[ ]*$, case-insensitive. A number becomes
    // the whole line "<label>: <n>"; a [bracketed] value the regular expression "<label>: [..]".
    const size_t colon = body.find(':');
    if (colon == std::string::npos) return false;
    const std::string alias = FoldCase(TrimSpaces(std::string_view(body).substr(0, colon)));
    const std::string value = TrimSpaces(std::string_view(body).substr(colon + 1));
    const bool number = AllDigits(value);
    const bool bracket = value.size() >= 2 && value.front() == '[' && value.back() == ']';
    if (alias.empty() || (!number && !bracket)) return false;
    for (const SearchFilter* filter : {&filters.itemLevel, &filters.waystoneTier}) {
        bool named = false;
        for (const std::string& a : filter->aliases)
            if (!a.empty() && FoldCase(a) == alias) { named = true; break; }
        if (!named) continue;
        for (const std::string& label : filter->labels) {
            if (label.empty()) continue;
            const std::string line = FoldCase(label) + ": ";
            if (number) {
                out.push_back(Alternative{line + value, true, nullptr});
            } else if (auto re = MakeRegex(EscapeRegex(line) + value)) {
                out.push_back(Alternative{std::string(), false, std::move(re)});
            }   // else not a valid expression: no alternative from this label
        }
        return true;   // the first filter whose alias the token names decides, as in the game
    }
    return false;
}

uint64_t SearchQuery::NextId() {
    static std::atomic<uint64_t> last{0};
    return last.fetch_add(1, std::memory_order_relaxed) + 1;
}

SearchQuery::SearchQuery(const std::string& raw, const SearchFilters* filters)
    : m_raw(raw), m_rawEmpty(TrimSpaces(raw).empty()) {
    // Split into terms at whitespace outside double quotes; quotes only group.
    std::vector<std::string> tokens;
    std::string current;
    bool inQuotes = false;
    bool any = false;
    for (char c : raw) {
        if (c == '"') { inQuotes = !inQuotes; any = true; continue; }
        if (!inQuotes && IsSpace(c)) {
            if (any && !current.empty()) tokens.push_back(current);
            current.clear();
            any = false;
            continue;
        }
        current.push_back(c);
        any = true;
    }
    if (any && !current.empty()) tokens.push_back(current);

    for (std::string& token : tokens) {
        Term term;
        size_t start = 0;
        while (start < token.size() && token[start] == '!') {
            term.negate = !term.negate;
            ++start;
        }
        const std::string body = token.substr(start);
        if (body.empty()) continue;

        if (filters && ParseFilter(body, *filters, term.alternatives)) {
            // A filter that yields no line (no label in any language) matches nothing; keep the term so
            // it still narrows the search instead of disappearing.
            if (term.alternatives.empty()) term.alternatives.push_back(Alternative{std::string("\n"), true, nullptr});
        } else if (HasRegexSyntax(body)) {
            if (auto re = MakeRegex(body))
                term.alternatives.push_back(Alternative{std::string(), false, std::move(re)});
            else   // not a valid expression: match the text literally instead
                term.alternatives.push_back(Alternative{FoldCase(body), false, nullptr});
        } else {
            size_t pos = 0;
            while (pos <= body.size()) {
                const size_t bar = body.find('|', pos);
                const std::string part = body.substr(pos, bar == std::string::npos ? std::string::npos : bar - pos);
                if (!part.empty()) term.alternatives.push_back(Alternative{FoldCase(part), false, nullptr});
                if (bar == std::string::npos) break;
                pos = bar + 1;
            }
        }
        for (const Alternative& alt : term.alternatives) m_hasRegex = m_hasRegex || alt.re != nullptr;
        if (!term.alternatives.empty()) m_terms.push_back(std::move(term));
    }
}

bool SearchQuery::Matches(const std::string& foldedHaystack) const {
    if (m_terms.empty()) return m_rawEmpty;
    // One line at a time, like the game: empty lines never match.
    const std::vector<std::string_view> lines = SplitLines(std::string_view(foldedHaystack));
    const std::wstring wide = m_hasRegex ? ToWide(foldedHaystack, 0) : std::wstring();
    const std::vector<std::wstring_view> wideLines = SplitLines(std::wstring_view(wide));
    const auto matches = [&](const Alternative& alt) {
        if (alt.re) {
            for (const std::wstring_view line : wideLines) {
                try {
                    if (std::regex_search(line.data(), line.data() + line.size(), *alt.re)) return true;
                } catch (const std::regex_error&) {
                    // e.g. complexity limit on a pathological pattern: this line does not match
                }
            }
            return false;
        }
        for (const std::string_view line : lines)
            if (alt.wholeLine ? line == alt.literal : line.find(alt.literal) != std::string_view::npos) return true;
        return false;
    };
    for (const Term& term : m_terms) {
        bool hit = false;
        for (const Alternative& alt : term.alternatives)
            if (matches(alt)) { hit = true; break; }
        if (hit == term.negate) return false;
    }
    return true;
}

} // namespace QuickStashGame
