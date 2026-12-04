#pragma once
#include "core/settings/AppSettings.h"
#include <vector>
namespace sonicator::modules {
// One module of the application: a capability area that can be switched off without touching the
// catalog. Built-in modules ship with Sonicator; installed third-party packages will be appended
// to the same list once the package loader exists, and the UI already reads this shape.
struct ModuleInfo
{
    juce::String id;            // stable identifier, never a display name
    juce::String name;          // short label for Settings
    juce::String summary;       // one sentence: what it adds and what stays when it is off
    // What the module contributes. Empty capabilities mean the module only owns settings.
    // "library.category" adds a classification field, "library.command" a row command,
    // "decoder" a readable audio format.
    juce::StringArray capabilities;
};
// The modules this build knows, in the order Settings lists them.
const std::vector<ModuleInfo>& builtInModules();
const ModuleInfo* findModule(const juce::String& id);
inline constexpr const char* soundDesignId = "sonicator.sound-design";
// Enablement is a preference, not catalog state: switching a module off hides what it added and
// never deletes a value it wrote. An unknown id reads as disabled.
bool isEnabled(const AppSettings&, const juce::String& id);
void setEnabled(AppSettings&, const juce::String& id, bool enabled);
} // namespace sonicator::modules
