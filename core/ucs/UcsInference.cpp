#include "UcsInference.h"
#include "UcsCatalog.h"
#include "UcsModel.h"
#include <algorithm>
#include <map>
#include <set>
#include <vector>
namespace sonicator::ucs {
namespace {
// The inference reads words, not characters: "Footsteps-Concrete_01" is footsteps, concrete, 01.
juce::String folded(const juce::String& text)
{
    juce::String out;
    out.preallocateBytes(text.length() * 2);
    for (auto c : text) out += juce::CharacterFunctions::toLowerCase(c);
    return out;
}
std::vector<juce::String> wordsOf(const juce::String& text)
{
    std::vector<juce::String> words;
    juce::String current;
    auto flush = [&]
    {
        if (current.isNotEmpty())
        {
            words.push_back(folded(current));
            current.clear();
        }
    };
    for (int i = 0; i < text.length(); ++i)
    {
        const auto c = text[i];
        if (juce::CharacterFunctions::isLetterOrDigit(c))
        {
            // "FootstepsConcrete" and "SFX2" split on case and digit boundaries, so a compound
            // name still offers its parts as words.
            if (current.isNotEmpty())
            {
                const auto previous = current[current.length() - 1];
                const bool caseBreak = juce::CharacterFunctions::isLowerCase(previous)
                                       && juce::CharacterFunctions::isUpperCase(c);
                const bool digitBreak = juce::CharacterFunctions::isDigit(previous)
                                        != juce::CharacterFunctions::isDigit(c);
                if (caseBreak || digitBreak) flush();
            }
            current += c;
        }
        else
        {
            flush();
        }
    }
    flush();
    return words;
}
// A plural and its singular are the same word for this purpose: "footsteps" finds FOOTSTEPS.
juce::String stemmed(const juce::String& word)
{
    if (word.length() > 4 && word.endsWith("es") && juce::String("sxzh").containsChar(word[word.length() - 3]))
        return word.dropLastCharacters(2);
    if (word.length() > 3 && word.endsWithChar('s') && ! word.endsWith("ss"))
        return word.dropLastCharacters(1);
    return word;
}
std::set<juce::String> tokenSet(const juce::String& text)
{
    std::set<juce::String> out;
    for (const auto& word : wordsOf(text)) out.insert(stemmed(word));
    return out;
}
// Folder names that name a concept the UCS table files under another category. Kept small and
// explicit: a wrong alias would be written into a catalog, so nothing here is a guess.
struct CategoryAlias { const char* key; const char* category; };
const CategoryAlias folderAliases[] {
    { "impacts", "DESIGNED" }, { "impact", "DESIGNED" }, { "cinematic", "DESIGNED" },
    { "drones", "DESIGNED" }, { "drone", "DESIGNED" }, { "risers", "DESIGNED" },
    { "swoosh", "SWOOSHES" }, { "whooshes", "SWOOSHES" }, { "swishes", "SWOOSHES" },
    { "ambience", "AMBIENCE" }, { "ambient", "AMBIENCE" }, { "environment", "AMBIENCE" },
    { "environments", "AMBIENCE" }, { "distant", "AMBIENCE" }, { "nature", "AMBIENCE" },
    { "insects", "ANIMALS" }, { "birds", "BIRDS" }, { "debris", "DESTRUCTION" },
    { "destruction", "DESTRUCTION" }, { "radio", "COMMUNICATIONS" }, { "comms", "COMMUNICATIONS" },
    { "emf", "ELECTRICITY" }, { "house", "OBJECTS" }, { "household", "OBJECTS" },
    { "mechanism", "MECHANICAL" }, { "mechanisms", "MECHANICAL" }, { "mechanismnew", "MECHANICAL" },
    { "car", "VEHICLES" }, { "carengine", "VEHICLES" }, { "engine", "MOTORS" },
    { "slime", "LIQUID & MUD" }, { "spray", "WATER" }, { "horror", "DESIGNED" },
    { "noise", "DESIGNED" }, { "sfx", "DESIGNED" }, { "ui", "USER INTERFACE" },
    { "music", "MUSICAL" }, { "musical", "MUSICAL" },
};
// Words that name one subcategory but not the category around it. A house is an OBJECTS/HOUSEHOLD
// sound, but a name that says only "walk" is still a FOOTSTEPS/HUMAN recording.
struct WordAlias { const char* word; const char* catId; };
const WordAlias wordAliases[] {
    { "walk", "FEETHmn" }, { "walking", "FEETHmn" }, { "step", "FEETHmn" },
    { "steps", "FEETHmn" }, { "stride", "FEETHmn" }, { "run", "FEETHmn" },
    { "running", "FEETHmn" }, { "footsteps", "FEETHmn" },
    { "braam", "DSGNBram" }, { "braams", "DSGNBram" },
    { "riser", "DSGNRise" }, { "risers", "DSGNRise" }, { "uplifter", "DSGNRise" },
    { "whoosh", "WHSH" }, { "whooshes", "WHSH" }, { "swoosh", "WHSH" }, { "swish", "SWSH" },
    { "impact", "DSGNImpt" }, { "impacts", "DSGNImpt" }, { "slam", "DSGNImpt" },
    { "thud", "DSGNImpt" }, { "boom", "DSGNBoom" }, { "booms", "DSGNBoom" },
    { "drone", "DSGNDron" }, { "drones", "DSGNDron" },
    { "creak", "DOORCreak" }, { "creaks", "DOORCreak" },
    { "squish", "GORESqsh" }, { "squelch", "GORESqsh" },
    { "gunshot", "GUNShotg" }, { "gunshots", "GUNShotg" }, { "shotgun", "GUNShotg" },
    { "pistol", "GUNPis" }, { "handgun", "GUNPis" },
    { "thunder", "THUN" }, { "explosion", "EXPLDsgn" }, { "explosions", "EXPLDsgn" },
    { "blast", "EXPLDsgn" }, { "blasts", "EXPLDsgn" }, { "detonation", "EXPLDsgn" },
    { "applause", "CRWDApls" }, { "siren", "ALRMSirn" }, { "buzzer", "ALRMBuzr" },
    { "beep", "BEEP" }, { "beeps", "BEEP" }, { "squeak", "TOONSqk" },
    { "splash", "WATRSplsh" }, { "waterfall", "WATRFall" }, { "rain", "RAIN" },
    { "wind", "WIND" }, { "hiss", "AIRHiss" }, { "knock", "DOORKnck" },
};
double tokenWeight(int documentFrequency)
{
    // A word that names one subcategory in the whole table is a strong signal; "metal" or "impact"
    // appear in many categories and only support a decision the path already made.
    return 0.5 + 2.5 / (1.0 + (double) documentFrequency);
}
int frequencyIn(const std::map<juce::String, int>& counts, const juce::String& token)
{
    const auto found = counts.find(token);
    return found == counts.end() ? 0 : found->second;
}
struct IndexEntry
{
    const Entry* entry = nullptr;
    std::set<juce::String> categoryTokens, subTokens;
    bool misc = false;
};
struct Index
{
    std::vector<IndexEntry> entries;
    std::map<juce::String, juce::String> categoryByKey;   // normalized name -> published name
    std::map<juce::String, juce::String> folderAlias;     // normalized alias -> published name
    std::map<juce::String, juce::String> wordAlias;       // word -> CatID
    std::map<juce::String, int> categoryFrequency;        // token -> entries mentioning it
    std::map<juce::String, int> subFrequency;
    juce::String normalisedKey(const juce::String& text) const
    {
        juce::String key;
        for (auto c : text)
            if (juce::CharacterFunctions::isLetterOrDigit(c))
                key += juce::CharacterFunctions::toLowerCase(c);
        return key;
    }
    Index()
    {
        const auto& catalog = Catalog::get();
        entries.reserve(catalog.entries().size());
        for (const auto& entry : catalog.entries())
        {
            IndexEntry item;
            item.entry = &entry;
            item.categoryTokens = tokenSet(entry.category);
            item.subTokens = tokenSet(entry.subCategory);
            item.misc = entry.subCategory.equalsIgnoreCase("misc")
                        || entry.subCategory.equalsIgnoreCase("general");
            entries.push_back(std::move(item));
            categoryByKey[normalisedKey(entry.category)] = entry.category;
        }
        for (const auto& item : entries)
        {
            for (const auto& token : item.categoryTokens) ++categoryFrequency[token];
            for (const auto& token : item.subTokens)
                if (! item.misc) ++subFrequency[token];
        }
        for (const auto& alias : folderAliases) folderAlias[alias.key] = alias.category;
        for (const auto& alias : wordAliases) wordAlias[alias.word] = alias.catId;
    }
};
const Index& index()
{
    static const Index shared;
    return shared;
}
struct Scored
{
    const IndexEntry* item = nullptr;
    double score = 0.0;
    bool categoryEvidence = false, subEvidence = false;
    juce::String reason;
};
void addReason(Scored& scored, const juce::String& text)
{
    if (text.isEmpty()) return;
    scored.reason = scored.reason.isEmpty() ? text : scored.reason + ", " + text;
}
} // namespace
Suggestion inferCategory(const juce::String& filePath)
{
    const auto& data = index();
    const auto& catalog = Catalog::get();
    // A UCS name is the author's own answer and outranks everything the words could say.
    if (const auto catId = Catalog::catIdFromFileName(juce::File(filePath).getFileName());
        catId.isNotEmpty() && catalog.contains(catId))
        return { catId, 1.0, true, "UCS name" };

    juce::StringArray parts;
    parts.addTokens(filePath, "/\\", "");
    parts.removeEmptyStrings();
    if (parts.isEmpty()) return {};
    const auto fileName = parts[parts.size() - 1];
    const auto nameWords = tokenSet(juce::File(fileName).getFileNameWithoutExtension());
    juce::StringArray folders;
    for (int i = parts.size() - 2; i >= 0 && folders.size() < 5; --i)
        folders.add(parts[i]);
    const auto parentWords = folders.isEmpty() ? std::set<juce::String>() : tokenSet(folders[0]);

    juce::String pathCategory;
    for (const auto& folder : folders)
    {
        const auto key = data.normalisedKey(folder);
        if (key.isEmpty()) continue;
        if (const auto found = data.categoryByKey.find(key); found != data.categoryByKey.end())
        {
            pathCategory = found->second;
            break;
        }
        if (const auto alias = data.folderAlias.find(key); alias != data.folderAlias.end())
        {
            pathCategory = alias->second;
            break;
        }
    }

    std::vector<Scored> scored;
    scored.reserve(data.entries.size());
    for (const auto& item : data.entries)
    {
        const auto inPathCategory = pathCategory.isNotEmpty()
                                    && item.entry->category == pathCategory;
        Scored candidate;
        candidate.item = &item;
        // The path named the category: only its own entries compete, and the subcategory still has
        // to come from the name. Without a subcategory word the category's own Misc is the honest
        // answer, never an arbitrary first row of the table.
        if (pathCategory.isNotEmpty() && ! inPathCategory) continue;
        for (const auto& token : nameWords)
        {
            if (item.subTokens.count(token))
            {
                candidate.score += 2.2 * tokenWeight(frequencyIn(data.subFrequency, token));
                candidate.subEvidence = true;
                addReason(candidate, "name \"" + token + "\"");
            }
            if (item.categoryTokens.count(token))
            {
                candidate.score += 1.5 * tokenWeight(frequencyIn(data.categoryFrequency, token));
                candidate.categoryEvidence = true;
            }
            if (const auto alias = data.wordAlias.find(token);
                alias != data.wordAlias.end() && alias->second == item.entry->catId)
            {
                candidate.score += 3.0;
                candidate.subEvidence = true;
                addReason(candidate, "name \"" + token + "\"");
            }
        }
        for (const auto& token : parentWords)
        {
            if (item.subTokens.count(token))
            {
                candidate.score += 1.4 * tokenWeight(frequencyIn(data.subFrequency, token));
                candidate.subEvidence = true;
            }
            if (item.categoryTokens.count(token))
            {
                candidate.score += 1.0 * tokenWeight(frequencyIn(data.categoryFrequency, token));
                candidate.categoryEvidence = true;
            }
        }
        if (inPathCategory)
        {
            candidate.categoryEvidence = true;
            if (candidate.subEvidence)
                candidate.score += 4.5;
            else if (item.misc)
                candidate.score = 2.5;   // the category without a subcategory clue
            else
                continue;
            addReason(candidate, "folder " + pathCategory);
        }
        if (candidate.score <= 0.0 || (! candidate.subEvidence && ! inPathCategory)) continue;
        if (candidate.categoryEvidence && candidate.subEvidence) candidate.score *= 1.10;
        scored.push_back(std::move(candidate));
    }
    if (scored.empty()) return {};
    std::sort(scored.begin(), scored.end(), [](const Scored& a, const Scored& b)
    {
        return a.score > b.score;
    });
    const auto& best = scored.front();
    // A tie between two categories is not evidence: an unclassified row is better than a coin toss.
    for (size_t i = 1; i < scored.size(); ++i)
    {
        if (scored[i].item->entry->category == best.item->entry->category) continue;
        if (best.score < 2.0 || best.score < scored[i].score * 1.2) return {};
        break;
    }
    return { best.item->entry->catId, juce::jmin(1.0, best.score / 6.0),
             best.score >= 3.0, best.reason };
}
Suggestion inferCategory(const juce::String& filePath, const std::vector<float>& features)
{
    auto byText = inferCategory(filePath);
    const auto& model = AudioModel::get();
    if (! model.loaded()) return byText;
    const auto bySound = model.predict(features);
    if (! bySound) return byText;
    // Text that named the category from the path is the owner's own taxonomy; the sound only adds
    // confidence when it agrees.
    if (byText.strong) return byText;
    if (byText.catId == bySound->catId)
    {
        byText.confidence = juce::jmax(byText.confidence, (double) bySound->probability);
        byText.strong = byText.strong || bySound->probability >= 0.55f;
        byText.reason = byText.reason.isEmpty() ? juce::String("sound") : byText.reason + ", sound";
        return byText;
    }
    // A category-level answer with no subcategory clue, or no text answer at all, gives way to a
    // confident sound; a plausible text answer keeps priority below that.
    if (byText.catId.isEmpty() || bySound->probability >= 0.70f)
    {
        Suggestion byAudio;
        byAudio.catId = bySound->catId;
        byAudio.confidence = bySound->probability;
        byAudio.strong = bySound->probability >= 0.60f;
        byAudio.reason = "sound";
        return byAudio;
    }
    return byText;
}
} // namespace sonicator::ucs
