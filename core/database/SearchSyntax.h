#pragma once
#include <juce_core/juce_core.h>
#include <vector>
namespace sonicator {
enum class SearchKind
{
    Text,             // plain substring in folded name + path
    ExactWord,        // whole-word match in quotes ("rimshot")
    ExactPhrase,      // exact phrase in quotes ("deep house")
    Glob,             // file-name mask with * and ?
    GlobOr,           // several masks written with |
    Format,           // ext:rx2 / format:wav
    TypeOrText,       // bare known type ("pad"): smart type or file-name text
    TypeOnly,         // type:pad
    KeyOrText,        // bare key/note token ("Amin", "C4"): smart key or text
    KeyOnly,          // key:Am
    GenreOnly,        // genre:house (manual or automatic genre, substring)
    NoteOnly,         // note:C4: sampler root note, excluding defaults
    TagOnly,          // tag:kick: a tag whose name contains the value
    UcsCategory,      // category:foley: a UCS category, subcategory or CatID
    NameOnly,         // name:kick: the file name only, without the path
    AnyOf,            // kick|snare: any one of several plain words
    Compare,          // bpm:120-130, dur:<2, size:>10mb: a numeric field and a range
    Starred           // star:yes / star:no: the favourites flag
};
struct SearchTerm
{
    SearchKind kind = SearchKind::Text;
    bool negated = false;
    juce::String text;        // folded or original value, depending on kind
    juce::String typeValue;   // canonical type for TypeOrText / TypeOnly
    int tonic = -1;           // 0 = C .. 11 = B for key/note terms
    int midi = -1;            // MIDI note for NoteOnly
    juce::String mode;        // major/minor when the user named one
    juce::StringArray values; // formats or masks when the term carries several alternatives
    // Compare terms carry the column they read ("bpm", "duration", "size", "rate", "channels")
    // and an inclusive range; an open end leaves one flag false.
    juce::String numberField;
    bool hasMinimum = false, hasMaximum = false;
    double minimum = 0, maximum = 0;
};
// Splits a query into terms. Plain words keep the existing "all tokens must match" behaviour.
std::vector<SearchTerm> parseSearchTerms(const juce::String& query);
// Converts a * / ? mask into a LIKE pattern with backslash escaping.
juce::String globToLike(const juce::String& mask);
} // namespace sonicator
