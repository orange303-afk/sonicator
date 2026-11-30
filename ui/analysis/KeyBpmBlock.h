#pragma once
#include "core/smart/SmartTypes.h"
#include "core/smart/TapTempo.h"
#include "ui/shell/DesignTokens.h"
#include "ui/shell/StudioControls.h"
#include <functional>
#include <juce_gui_basics/juce_gui_basics.h>

namespace sonicator
{
// The two numbers a person looks for first, shown large in the Analysis panel's free space:
// the key and the tempo, side by side, each with a small caption under it. The tempo carries the
// corrections a mis-detected value needs: x2 and /2, a tap button under them that measures the
// pulse from the clicks themselves, and a double-click on the number to type an exact value.
class KeyBpmBlock final : public juce::Component, private juce::Timer
{
public:
    KeyBpmBlock();
    // canDouble/canHalve say whether that step stays inside the range a manual tempo accepts; a
    // step that would leave it is shown disabled instead of being silently clamped by the store.
    void setValues(const juce::String& key, const juce::String& bpm,
                   bool canDouble = false, bool canHalve = false);
    // Called with 2.0 or 0.5 when a correction chip is pressed; the owner writes the manual BPM.
    std::function<void(double factor)> onScaleBpm;
    // Every tap of a running sequence reports the tempo it has measured; the owner stores it as the
    // manual BPM, so the large number follows the clicks and the next tap measures against it.
    std::function<void(double bpm)> onTapTempo;
    // A typed tempo, already checked against the manual range; the owner stores it as the override.
    std::function<void(double bpm)> onSetBpm;
    const juce::String& key() const noexcept { return keyValue; }
    const juce::String& bpm() const noexcept { return bpmValue; }
    static int preferredHeight();
    // The double-click on the tempo's number: opens the inline field over it.
    void editBpm();
    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseDoubleClick(const juce::MouseEvent&) override;

private:
    void tap();
    void timerCallback() override;
    void beginBpmEdit();
    void commitBpmEdit();
    void cancelBpmEdit();
    juce::Rectangle<int> bpmValueArea() const;
    juce::String keyValue, bpmValue;
    studio::Chip doubleBpm { "x2", true }, halveBpm { "/2", true };
    studio::Chip tapButton { "Tap BPM", true };
    juce::TextEditor bpmEditor;
    bool editingBpm = false;
    TapTempo taps;
    int64_t lastTapMs = 0;
    bool tapping = false;
    // A running sequence freezes the button's place: each tap rewrites the tempo, and the width of
    // the number must not drag the button out from under the pointer.
    int frozenTapX = -1, frozenTapWidth = 0;
};
} // namespace sonicator


