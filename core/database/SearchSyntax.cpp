#include "SearchSyntax.h"
#include "core/smart/KeyNames.h"
#include "core/smart/NameHeuristics.h"
namespace sonicator {
juce::String globToLike(const juce::String& mask)
{
    juce::String out;
    for (auto c : mask)
    {
        if (c == '%' || c == '_' || c == '\\') out += "\\";
        if (c == '*') out += "%";
        else if (c == '?') out += "_";
        else out += juce::String::charToString(c);
    }
    return out;
}
namespace {
// A numeric term: "120", "120-130", "120..130", ">128", "<=90". Sizes and lengths accept a unit
// suffix ("10mb", "1.5s", "500ms", "44.1khz") so the query reads the way a person would say it.
struct Quantity
{
    bool ok = false;
    bool hasLow = false, hasHigh = false;
    double low = 0, high = 0;
};

struct Unit
{
    const char* suffix;
    double scale;
};

bool scaleOfUnit(const juce::String& text, double& value, const std::vector<Unit>& units)
{
    auto remainder = text.trim();
    // Longest suffix first: "ms" before "s", "khz" before "hz".
    for (const auto& unit : units)
    {
        const juce::String suffix(unit.suffix);
        if (! remainder.endsWithIgnoreCase(suffix)) continue;
        const auto head = remainder.dropLastCharacters(suffix.length()).trim();
        if (head.isEmpty() || ! head.containsOnly("0123456789.")) continue;
        value *= unit.scale;
        return true;
    }
    return remainder.containsOnly("0123456789.");
}

bool quantityNumber(juce::String text, double& value, const std::vector<Unit>& units)
{
    text = text.trim();
    if (text.isEmpty()) return false;
    value = text.getDoubleValue();
    return scaleOfUnit(text, value, units);
}

Quantity parseQuantity(const juce::String& text, const std::vector<Unit>& units)
{
    Quantity quantity;
    auto rest = text.trim();
    auto take = [&units](const juce::String& part, double& out)
    {
        return quantityNumber(part, out, units);
    };
    if (rest.startsWith(">=") || rest.startsWith("<="))
    {
        const bool low = rest.startsWith(">=");
        double value = 0;
        if (! take(rest.substring(2), value)) return quantity;
        quantity.hasLow = low; quantity.hasHigh = ! low;
        if (low) quantity.low = value; else quantity.high = value;
        quantity.ok = true;
        return quantity;
    }
    if (rest.startsWithChar('>') || rest.startsWithChar('<'))
    {
        const bool low = rest.startsWithChar('>');
        double value = 0;
        if (! take(rest.substring(1), value)) return quantity;
        quantity.hasLow = low; quantity.hasHigh = ! low;
        if (low) quantity.low = value; else quantity.high = value;
        quantity.ok = true;
        return quantity;
    }
    // The hyphen is a separator only where the first half is a number, so "1.5-2" reads as a range
    // and a stray "-" never swallows the token.
    for (const auto& separator : { juce::String(".."), juce::String("-") })
    {
        const int index = rest.indexOf(separator);
        if (index <= 0 || index >= rest.length() - (int) separator.length()) continue;
        double low = 0, high = 0;
        if (! take(rest.substring(0, index), low)) continue;
        if (! take(rest.substring(index + (int) separator.length()), high)) continue;
        quantity.hasLow = quantity.hasHigh = true;
        quantity.low = juce::jmin(low, high); quantity.high = juce::jmax(low, high);
        quantity.ok = true;
        return quantity;
    }
    double value = 0;
    if (! take(rest, value)) return quantity;
    quantity.hasLow = quantity.hasHigh = true;
    quantity.low = quantity.high = value;
    quantity.ok = true;
    return quantity;
}

struct NumericPrefix
{
    const char* name;
    const char* field;
    std::vector<Unit> units;
    double scale = 1.0; // applied once, after the suffix, so "10mb" and "10" agree
};

const std::vector<NumericPrefix>& numericPrefixes()
{
    const auto lengthUnits = std::vector<Unit> { { "ms", 0.001 }, { "s", 1.0 }, { "m", 60.0 } };
    // A size is written in megabytes by default, and a rate in hertz.
    const auto megabytes = 1024.0 * 1024.0;
    static const std::vector<NumericPrefix> prefixes {
        { "bpm:", "bpm", {} },
        { "dur:", "duration", lengthUnits },
        { "length:", "duration", lengthUnits },
        { "len:", "duration", lengthUnits },
        { "size:", "size", { { "kb", 1.0 / 1024.0 }, { "mb", 1.0 }, { "gb", 1024.0 } }, megabytes },
        { "rate:", "rate", { { "khz", 1000.0 }, { "hz", 1.0 } } },
        { "channels:", "channels", {} },
        { "ch:", "channels", {} },
    };
    return prefixes;
}

// Null when the token names no numeric field; that is different from a numeric field whose value
// does not read, which the caller turns back into a plain word.
const NumericPrefix* numericPrefixFor(const juce::String& lower)
{
    for (const auto& prefix : numericPrefixes())
        if (lower.startsWith(prefix.name)) return &prefix;
    return nullptr;
}

// The numeric prefixes, with the units each one understands. A bare size is megabytes and a bare
// length is seconds: the units people quote in, not bytes and milliseconds.
bool parseNumericPrefix(const juce::String& value, const NumericPrefix& prefix, SearchTerm& term)
{
    const auto quantity = parseQuantity(value, prefix.units);
    if (! quantity.ok) return false;
    term.kind = SearchKind::Compare;
    term.numberField = prefix.field;
    term.hasMinimum = quantity.hasLow;
    term.hasMaximum = quantity.hasHigh;
    term.minimum = quantity.low * prefix.scale;
    term.maximum = quantity.high * prefix.scale;
    term.text = value;
    return true;
}

std::vector<juce::String> tokenizeQuery(const juce::String& query)
{
    std::vector<juce::String> tokens;
    juce::String current;
    bool inQuotes = false;
    juce::juce_wchar quoteChar = 0;

    for (int i = 0; i < query.length(); ++i)
    {
        const auto c = query[i];
        if (! inQuotes && (c == '"' || c == '\''))
        {
            inQuotes = true;
            quoteChar = c;
            current += c;
        }
        else if (inQuotes && c == quoteChar)
        {
            inQuotes = false;
            current += c;
        }
        else if (! inQuotes && (c == ' ' || c == '\t' || c == '\r' || c == '\n'))
        {
            if (current.isNotEmpty())
            {
                tokens.push_back(current);
                current.clear();
            }
        }
        else
        {
            current += c;
        }
    }
    if (current.isNotEmpty()) tokens.push_back(current);
    return tokens;
}
} // namespace

std::vector<SearchTerm> parseSearchTerms(const juce::String& query)
{
    std::vector<SearchTerm> terms;
    for (auto raw : tokenizeQuery(query.trim()))
    {
        if (raw.isEmpty()) continue;
        bool negated = false;
        if (raw.startsWithChar('-') && raw.length() > 1)
        {
            negated = true;
            raw = raw.substring(1);
        }
        if (raw.isEmpty()) continue;

        SearchTerm term;
        term.negated = negated;

        // Quoted strings: "rimshot" -> whole word, "deep house" -> exact phrase
        if ((raw.startsWithChar('"') && raw.endsWithChar('"') && raw.length() >= 2)
            || (raw.startsWithChar('\'') && raw.endsWithChar('\'') && raw.length() >= 2))
        {
            auto inner = raw.substring(1, raw.length() - 1).trim();
            if (inner.isEmpty()) continue;
            if (inner.containsChar(' '))
                term.kind = SearchKind::ExactPhrase;
            else
                term.kind = SearchKind::ExactWord;
            term.text = inner;
            terms.push_back(std::move(term));
            continue;
        }

        const auto lower = raw.toLowerCase();
        auto formatValue = [](juce::String value)
        {
            value = value.trim().toLowerCase();
            while (value.startsWithChar('.') || value.startsWithChar('*') || value.startsWithChar('?'))
                value = value.substring(1);
            return value;
        };
        if (lower.startsWith("ext:") || lower.startsWith("format:"))
        {
            auto value = formatValue(raw.fromFirstOccurrenceOf(":", false, false));
            if (value.isEmpty()) continue;
            term.kind = SearchKind::Format;
            term.values = juce::StringArray::fromTokens(value, ",/|", "");
            if (term.values.isEmpty()) continue;
            term.text = term.values[0];
        }
        else if (lower.startsWith("type:"))
        {
            auto value = raw.fromFirstOccurrenceOf(":", false, false).trim().toLowerCase();
            if (value.isEmpty()) continue;
            const auto canonical = canonicalSmartTypeToken(value);
            term.kind = SearchKind::TypeOnly;
            term.text = canonical.isNotEmpty() ? canonical : value;
            term.typeValue = term.text;
        }
        else if (lower.startsWith("category:"))
        {
            const auto value = raw.fromFirstOccurrenceOf(":", false, false).trim();
            if (value.isEmpty()) continue;
            term.kind = SearchKind::UcsCategory;
            term.text = value;
        }
        else if (lower.startsWith("genre:"))
        {
            const auto value = raw.fromFirstOccurrenceOf(":", false, false).trim();
            if (value.isEmpty()) continue;
            term.kind = SearchKind::GenreOnly;
            term.text = value;
        }
        else if (lower.startsWith("key:"))
        {
            const auto value = raw.fromFirstOccurrenceOf(":", false, false);
            if (auto key = parseKeyValue(value))
            {
                term.kind = SearchKind::KeyOnly;
                term.tonic = key->tonic; term.mode = key->mode;
                term.text = value.toLowerCase();
            }
            else
            {
                term.kind = SearchKind::Text; term.text = raw;
            }
        }
        else if (lower.startsWith("note:"))
        {
            const auto value = raw.fromFirstOccurrenceOf(":", false, false);
            if (auto note = parseNoteName(value))
            {
                term.kind = SearchKind::NoteOnly;
                term.tonic = note->tonic; term.midi = note->midi;
                term.text = value.toLowerCase();
            }
            else
            {
                term.kind = SearchKind::Text; term.text = raw;
            }
        }
        else if (lower.startsWith("tag:"))
        {
            const auto value = raw.fromFirstOccurrenceOf(":", false, false).trim();
            if (value.isEmpty()) continue;
            term.kind = SearchKind::TagOnly;
            for (const auto& name : juce::StringArray::fromTokens(value, ",", ""))
                if (name.trim().isNotEmpty()) term.values.add(name.trim());
            if (term.values.isEmpty()) continue;
            term.text = term.values[0];
        }
        else if (lower.startsWith("name:"))
        {
            const auto value = raw.fromFirstOccurrenceOf(":", false, false).trim();
            if (value.isEmpty()) continue;
            term.kind = SearchKind::NameOnly;
            term.text = value;
        }
        else if (lower.startsWith("star:"))
        {
            const auto value = raw.fromFirstOccurrenceOf(":", false, false).trim().toLowerCase();
            if (value.isEmpty()) continue;
            const bool wantsStar = value == "yes" || value == "true" || value == "1" || value == "starred";
            const bool wantsNone = value == "no" || value == "false" || value == "0" || value == "unstarred";
            if (! wantsStar && ! wantsNone) continue;
            term.kind = SearchKind::Starred;
            term.text = wantsStar ? "1" : "0";
        }
        else if (const auto* prefix = numericPrefixFor(lower))
        {
            if (! parseNumericPrefix(raw.fromFirstOccurrenceOf(":", false, false).trim(),
                                     *prefix, term))
            {
                // A numeric prefix with an unreadable value stays a plain word, so it matches
                // nothing instead of quietly matching everything.
                term.kind = SearchKind::Text;
                term.text = raw;
            }
        }
        else if (raw.startsWithIgnoreCase("*.") && raw.containsChar('/'))
        {
            // *.rex/rx2/sf2 — the compact form used in the library UI.
            auto parts = juce::StringArray::fromTokens(raw, "/", "");
            term.kind = SearchKind::Format;
            for (int i = 0; i < parts.size(); ++i)
            {
                auto part = formatValue(parts[i]);
                if (part.isNotEmpty()) term.values.add(part);
            }
            if (term.values.isEmpty()) continue;
            term.text = term.values[0];
        }
        else if (raw.containsAnyOf("*?"))
        {
            if (raw.containsChar('|'))
            {
                auto parts = juce::StringArray::fromTokens(raw, "|", "");
                bool allMasks = parts.size() > 1;
                for (const auto& part : parts)
                    if (! part.containsAnyOf("*?")) allMasks = false;
                if (allMasks)
                {
                    term.kind = SearchKind::GlobOr; term.values = parts; term.text = parts[0];
                }
                else
                {
                    term.kind = SearchKind::Text; term.text = raw;
                }
            }
            else
            {
                term.kind = SearchKind::Glob; term.text = raw;
            }
        }
        else if (raw.containsChar('|'))
        {
            // Words joined by a bar read the way a search box reads them: either one matches.
            // Masks and prefixed fields inside the bar stay literal, so only plain words qualify.
            auto parts = juce::StringArray::fromTokens(raw, "|", "");
            bool plain = parts.size() >= 2;
            juce::StringArray words;
            for (auto part : parts)
            {
                auto word = part.trim();
                // Quotes around a part are a spelling aid, not a value: "kick"|"snare" means the
                // same pair of words as kick|snare.
                if (word.length() >= 2 && ((word.startsWithChar('"') && word.endsWithChar('"'))
                    || (word.startsWithChar('\'') && word.endsWithChar('\''))))
                    word = word.substring(1, word.length() - 1).trim();
                if (word.isEmpty() || word.containsAnyOf("*?:()")) plain = false;
                else words.add(word);
            }
            term.kind = plain ? SearchKind::AnyOf : SearchKind::Text;
            if (plain)
            {
                term.values = words;
                term.text = term.values[0];
            }
            else
            {
                term.text = raw;
            }
        }
        else if (auto type = canonicalSmartTypeToken(raw); type.isNotEmpty())
        {
            term.kind = SearchKind::TypeOrText;
            term.text = raw;
            term.typeValue = type;
        }
        else if (raw.length() >= 2)
        {
            if (auto note = parseNoteName(raw))
            {
                term.kind = SearchKind::KeyOrText;
                term.tonic = note->tonic; term.midi = note->midi;
                term.text = lower;
            }
            else if (auto key = parseKeyValue(raw))
            {
                term.kind = SearchKind::KeyOrText;
                term.tonic = key->tonic; term.mode = key->mode;
                term.text = lower;
            }
            else
            {
                term.kind = SearchKind::Text; term.text = raw;
            }
        }
        else
        {
            term.kind = SearchKind::Text; term.text = raw;
        }
        terms.push_back(std::move(term));
    }
    return terms;
}
} // namespace sonicator
