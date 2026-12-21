#include "NameHeuristics.h"
#include "KeyNames.h"
#include <algorithm>
#include <cmath>
namespace sonicator {
namespace {
struct Alias { const char* canonical; const char* tokens; };
// Whole tokens only, never substrings. The drum abbreviations match the AutoTag table: a
// numeric index glued to the token ("bd07") is split off before matching, while "bdroom" stays
// one word and is not a kick.
constexpr Alias typeAliases[] = {
    { "kick", "kick|kickdrum|kik|bd|bassdrum|bdl|bdr" },
    { "snare", "snare|snr|sd|snaredrum|snrl|snrr|sdl|sdr" },
    { "rim", "rim|rimshot|sidestick" },
    { "clap", "clap|claps|handclap|clp" },
    { "snap", "snap|snaps|fingersnap" },
    { "click", "click|clicks|tick" },
    { "blip", "blip|blips|bleep" },
    { "zap", "zap|zaps|laser" },
    { "glitch", "glitch|stutter" },
    { "fill", "fill|fills|drumfill" },
    { "drum loop", "drum loop|drumloop|drum-loop|drum_loop" },
    { "hat", "hihat|hat|hats|openhat|closedhat|hh|hhl|hhr|ohh|chh|ophat|clhat|openhh|closedhh" },
    { "shaker", "shaker|shakers" },
    { "tamb", "tamb|tambourine" },
    { "cowbell", "cowbell|cbell" },
    { "bongo", "bongo|bongos" },
    { "conga", "conga|congas|tumba" },
    { "timbale", "timbale|timbales" },
    { "agogo", "agogo" },
    { "clave", "clave|claves|woodblock" },
    { "cabasa", "cabasa|guiro" },
    { "triangle", "triangle" },
    { "djembe", "djembe" },
    { "tabla", "tabla" },
    { "tom", "tom|toms" },
    { "crash", "crash|crashes" },
    { "ride", "ride|rides" },
    { "cymbal", "cymbal|splash|china" },
    { "percussion", "perc|percussion" },
    { "bass", "bass|bassline" },
    { "sub", "sub|subbass" },
    { "808", "808|808bass|808sub" },
    { "reese", "reese|reesebass" },
    { "acid", "acid|303|tb303" },
    { "lead", "lead|leads|arp|arpeggio|arps|pluck|plucks|riff|riffs" },
    { "pad", "pad|pads|atmos|atmosphere|texture|textures|ambient|ambience" },
    { "drone", "drone|drones" },
    { "keys", "keys|rhodes|wurli|wurlitzer|clav|clavinet" },
    { "piano", "piano|pianos|pno|grand|upright|klavier" },
    { "organ", "organ|organs|hammond" },
    { "synth", "synth|synths|synthesizer|polysynth|poly" },
    { "chord", "chord|chords" },
    { "stab", "stab|stabs" },
    { "guitar", "guitar|guitars|gtr" },
    { "vocal", "vocal|vocals|vox|choir|acapella" },
    { "bell", "bell|bells|chime|chimes|glockenspiel" },
    { "wobble", "wobble|wobbles|wub|wubs" },
    { "impact", "impact|impacts|boom|booms|slam|slams" },
    { "fx", "fx|sfx|effect|effects|noise|noises|sweep|sweeps" },
    { "foley", "foley" },
    { "riser", "riser|risers|uplifter|uplifters|upfilter|upfilters" },
    { "downfilter", "downfilter|downfilters|downlifter|downlifters" },
    { "drop", "drop|drops|fall|falls" },
    { "brass", "brass|trumpet|sax|saxophone|horn|horns" },
    { "strings", "string|strings|violin|cello|viola" }
};
juce::StringArray splitTokens(const juce::String& text)
{
    juce::StringArray out;
    juce::String current;
    for (auto c : text)
    {
        if (juce::CharacterFunctions::isLetterOrDigit(c) || c == '#')
            current += juce::String::charToString(c);
        else if (current.isNotEmpty())
        {
            out.add(current);
            current.clear();
        }
    }
    if (current.isNotEmpty()) out.add(current);
    return out;
}
// Splits camelCase and letter/digit runs inside a single token for Type/Compound analysis, leaving
// key signatures and BPM expressions intact in the outer token list.
juce::StringArray splitTypeSubtokens(const juce::String& token)
{
    if (token.isEmpty()) return {};
    if (token.containsChar('#')) return { token };
    juce::StringArray out;
    juce::String run;
    for (int i = 0; i < token.length(); ++i)
    {
        const auto c = token[i];
        if (! run.isEmpty())
        {
            const auto prev = run[run.length() - 1];
            const bool prevDigit = juce::CharacterFunctions::isDigit(prev);
            const bool currDigit = juce::CharacterFunctions::isDigit(c);
            const bool prevLower = juce::CharacterFunctions::isLowerCase(prev);
            const bool prevUpper = juce::CharacterFunctions::isUpperCase(prev);
            const bool currUpper = juce::CharacterFunctions::isUpperCase(c);
            const bool nextLower = (i + 1 < token.length())
                && juce::CharacterFunctions::isLowerCase(token[i + 1]);
            const bool boundary = (prevDigit != currDigit)
                || (prevLower && currUpper)
                || (prevUpper && currUpper && nextLower);
            if (boundary)
            {
                out.add(run);
                run.clear();
            }
        }
        run += juce::String::charToString(c);
    }
    if (run.isNotEmpty()) out.add(run);
    return out;
}
juce::String typeForToken(const juce::String& token)
{
    auto match = [](const juce::String& value)
    {
        for (const auto& alias : typeAliases)
            for (const auto& candidate : juce::StringArray::fromTokens(alias.tokens, "|", ""))
                if (value.equalsIgnoreCase(candidate)) return juce::String(alias.canonical);
        return juce::String();
    };
    auto exact = match(token);
    if (exact.isNotEmpty()) return exact;
    if (token.length() > 3 && token.endsWithIgnoreCase("s"))
        return match(token.dropLastCharacters(1)); // Kicks, Snares, Hats
    return {};
}
bool isNoteToken(const juce::String& token)
{
    if (token.isEmpty() || token.length() > 2) return false;
    const auto letter = juce::CharacterFunctions::toUpperCase(token[0]);
    if (letter < 'A' || letter > 'G') return false;
    return token.length() == 1 || token[1] == '#' || token[1] == 'b';
}
bool isModeWord(const juce::String& token)
{
    for (auto word : { "min", "maj", "minor", "major", "m", "dim", "aug", "maj7", "min7", "m7" })
        if (token.equalsIgnoreCase(word)) return true;
    return false;
}
bool hasModeSuffix(const juce::String& token)
{
    auto lower = token.toLowerCase();
    return lower.endsWith("min") || lower.endsWith("maj") || lower.endsWith("minor")
        || lower.endsWith("major") || lower.endsWith("maj7") || lower.endsWith("min7")
        || lower.endsWith("m7") || lower.endsWith("dim") || lower.endsWith("aug")
        || lower.endsWith("m");
}
struct TypeCompound { const char* first; const char* second; const char* canonical; };
constexpr TypeCompound compoundTypeRules[] = {
    { "bass", "drum", "kick" },
    { "kick", "drum", "kick" },
    { "snare", "drum", "snare" },
    { "sub", "bass", "sub" },
    { "reese", "bass", "reese" },
    { "acid", "bass", "acid" },
    { "drum", "fill", "fill" },
    { "drum", "loop", "drum loop" },
    { "drum", "loops", "drum loop" },
    { "open", "hat", "hat" },
    { "closed", "hat", "hat" },
    { "pedal", "hat", "hat" },
    { "synth", "bass", "bass" },
    { "synth", "lead", "lead" },
    { "synth", "pad", "pad" },
    { "synth", "stab", "stab" },
    { "synth", "chord", "chord" },
    { "guitar", "riff", "guitar" },
    { "guitar", "chord", "guitar" },
    { "bass", "riff", "bass" },
    { "piano", "chord", "piano" },
    { "vocal", "chop", "vocal" },
    { "vox", "chop", "vocal" }
};
void appendTypeCandidates(const juce::StringArray& rawTokens, const juce::String& source,
                          std::vector<SmartCandidate>& out)
{
    juce::StringArray tokens;
    for (const auto& t : rawTokens)
    {
        if (auto direct = typeForToken(t); direct.isNotEmpty())
        {
            tokens.add(t);
            continue;
        }
        const auto subs = splitTypeSubtokens(t);
        for (const auto& s : subs) tokens.add(s);
    }

    std::vector<bool> consumed((size_t) tokens.size(), false);
    std::vector<SmartCandidate> pending;
    bool hasConcreteInstrument = false;

    for (int i = 0; i + 1 < tokens.size(); ++i)
    {
        if (consumed[(size_t) i] || consumed[(size_t) (i + 1)]) continue;
        const auto first = tokens[i].toLowerCase();
        const auto second = tokens[(size_t) (i + 1)].toLowerCase();
        for (const auto& rule : compoundTypeRules)
        {
            if (first == rule.first && second == rule.second)
            {
                SmartCandidate c;
                c.field = SmartField::Type;
                c.source = source;
                c.textValue = rule.canonical;
                c.detail = tokens[i] + " " + tokens[(size_t) (i + 1)];
                pending.push_back(std::move(c));
                hasConcreteInstrument = true;
                consumed[(size_t) i] = consumed[(size_t) (i + 1)] = true;
                break;
            }
        }
    }

    for (int i = 0; i < tokens.size(); ++i)
    {
        if (consumed[(size_t) i]) continue;
        const auto& token = tokens[i];
        const auto type = typeForToken(token);
        if (type.isEmpty()) continue;
        if (type != "808") hasConcreteInstrument = true;
        SmartCandidate c;
        c.field = SmartField::Type;
        c.source = source;
        c.textValue = type;
        c.detail = token;
        pending.push_back(std::move(c));
    }

    for (auto& c : pending)
    {
        // "808" alongside a specific instrument (e.g. 808_Kick_01, 808_Bass) names the machine
        // character rather than a conflicting type; drop "808" when another instrument is present.
        if (hasConcreteInstrument && c.textValue == "808") continue;
        out.push_back(std::move(c));
    }
}
void collectTypesOnly(const juce::String& text, const juce::String& source,
                      std::vector<SmartCandidate>& out)
{
    appendTypeCandidates(splitTokens(text), source, out);
}
void collect(const juce::String& text, const juce::String& source, std::vector<SmartCandidate>& out)
{
    auto tokens = splitTokens(text);
    // "Bb Minor" is one key written as two tokens; join it before matching.
    for (int i = 0; i + 1 < tokens.size(); ++i)
        if (isNoteToken(tokens[i]) && isModeWord(tokens[(size_t) i + 1]))
        {
            tokens.set(i, tokens[i] + tokens[(size_t) i + 1]);
            tokens.remove((size_t) i + 1);
        }
    appendTypeCandidates(tokens, source, out);
    for (int i = 0; i < tokens.size(); ++i)
    {
        const auto& token = tokens[(size_t) i];
        if (token.equalsIgnoreCase("one") && i + 1 < tokens.size()
            && tokens[(size_t) i + 1].equalsIgnoreCase("shot"))
        {
            SmartCandidate c; c.field = SmartField::Structure; c.source = source;
            c.textValue = "one-shot"; c.detail = token + "-" + tokens[(size_t) i + 1];
            out.push_back(c);
        }
        if (token.equalsIgnoreCase("oneshot") || token.equalsIgnoreCase("loop")
            || token.equalsIgnoreCase("loops") || token.equalsIgnoreCase("phrase")
            || token.equalsIgnoreCase("phrases"))
        {
            SmartCandidate c; c.field = SmartField::Structure; c.source = source;
            c.textValue = token.startsWithIgnoreCase("loop") ? "loop"
                         : (token.startsWithIgnoreCase("phrase") ? "phrase" : "one-shot");
            c.detail = token; out.push_back(c);
        }
        else
        {
            for (const auto& sub : splitTypeSubtokens(token))
            {
                if (sub.equalsIgnoreCase("loop") || sub.equalsIgnoreCase("loops")
                    || sub.equalsIgnoreCase("oneshot"))
                {
                    SmartCandidate c; c.field = SmartField::Structure; c.source = source;
                    c.textValue = sub.startsWithIgnoreCase("loop") ? "loop" : "one-shot";
                    c.detail = sub; out.push_back(c);
                }
            }
        }
        // 128bpm / 128BPM
        auto lower = token.toLowerCase();
        if (lower.endsWith("bpm") && lower.length() > 3)
        {
            auto number = lower.dropLastCharacters(3);
            if (number.containsOnly("0123456789"))
            {
                const double bpm = number.getDoubleValue();
                if (bpm >= 20 && bpm <= 400)
                {
                    SmartCandidate c; c.field = SmartField::Bpm; c.source = source;
                    c.numericValue = bpm; c.detail = token; out.push_back(c);
                }
            }
        }
        // "BPM 128" or "128 bpm" with a separate token.
        if (lower == "bpm")
        {
            auto addSeparate = [&](const juce::String& number)
            {
                if (! number.containsOnly("0123456789")) return;
                const double bpm = number.getDoubleValue();
                if (bpm >= 20 && bpm <= 400)
                {
                    SmartCandidate c; c.field = SmartField::Bpm; c.source = source;
                    c.numericValue = bpm; c.detail = number + " bpm"; out.push_back(c);
                }
            };
            if (i > 0) addSeparate(tokens[(size_t) i - 1]);
            if (i + 1 < tokens.size()) addSeparate(tokens[(size_t) i + 1]);
        }
        if (lower.startsWith("key") || hasModeSuffix(token))
        {
            if (auto key = parseKeyToken(token))
            {
                SmartCandidate c; c.field = SmartField::Key; c.source = source;
                c.textValue = key->canonical; c.detail = token; out.push_back(c);
            }
        }
    }
}
} // namespace
juce::String canonicalSmartTypeToken(const juce::String& token) { return typeForToken(token); }
juce::StringArray canonicalSmartTypeNames()
{
    juce::StringArray out;
    for (const auto& alias : typeAliases) out.addIfNotAlreadyThere(alias.canonical);
    return out;
}
juce::StringArray standardSampleTypeNames()
{
    // The Type menu offers these; most match a heuristic name, and a few are labels a file name
    // cannot infer but a person can choose. Without the full list, picking "Piano" would be filed
    // as a custom type and pollute the promotion report.
    static const char* const menuNames[] = {
        "808", "Acid", "Agogo", "Arp", "Atmosphere", "Bass", "Blip", "Bongo", "Brass",
        "Chord", "Clap", "Clave", "Click", "Conga", "Cowbell", "Crash", "Cymbal",
        "Djembe", "Downfilter", "Drone", "Drop", "Drum Loop", "Foley", "FX", "Glitch", "Guitar",
        "Hat", "Impact", "Keys", "Kick", "Lead", "Pad", "Percussion", "Piano", "Pluck",
        "Reese", "Ride", "Rim", "Riser", "Shaker", "Snare", "Snap", "Stab", "Strings",
        "Sub", "Tabla", "Tamb", "Texture", "Timbale", "Tom", "Triangle", "Vocal", "Zap"
    };
    juce::StringArray out;
    for (const auto* name : menuNames) out.addIfNotAlreadyThere(juce::String(name));
    for (const auto& canonical : canonicalSmartTypeNames())
        if (! out.contains(canonical, true)) out.add(canonical);
    out.sort(true);
    return out;
}
std::vector<SmartCandidate> extractNameCandidates(const juce::String& path)
{
    std::vector<SmartCandidate> out;
    const juce::File file(path);
    collect(file.getFileNameWithoutExtension(), "filename", out);
    const auto folder = file.getParentDirectory();
    if (folder.getFileName().isNotEmpty()) collect(folder.getFileName(), "folder", out);
    // The nearest ancestor folder that names an instrument is context too, so a pack such as
    // "Best Service - XXL 800 Pads/Vol 1/01.wav" still says pad. Deeper ancestors contribute a
    // type only: their numbers and key words are not evidence about this file.
    const auto hasFolderType = [&out]
    {
        return std::any_of(out.begin(), out.end(), [](const SmartCandidate& c)
        {
            return c.field == SmartField::Type && c.source == "folder";
        });
    };
    if (! hasFolderType())
    {
        auto ancestor = folder.getParentDirectory();
        for (int depth = 0; depth < 6 && ancestor.getFullPathName().isNotEmpty(); ++depth)
        {
            std::vector<SmartCandidate> types;
            collectTypesOnly(ancestor.getFileName(), "folder", types);
            if (! types.empty())
            {
                out.insert(out.end(), types.begin(), types.end());
                break;
            }
            ancestor = ancestor.getParentDirectory();
        }
    }
    return out;
}
} // namespace sonicator
