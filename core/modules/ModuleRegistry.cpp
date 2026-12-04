#include "ModuleRegistry.h"
namespace sonicator::modules {
const std::vector<ModuleInfo>& builtInModules()
{
    static const std::vector<ModuleInfo> modules {
        {
            soundDesignId,
            "Sound Design",
            "Adds Universal Category System categories to the library: a CATEGORY column, a "
            "category filter, category: search and a row command. Off by default; categories "
            "already assigned stay in the catalog and come back when it is switched on again.",
            { "library.category" }
        },
    };
    return modules;
}
const ModuleInfo* findModule(const juce::String& id)
{
    for (const auto& module : builtInModules())
        if (module.id == id) return &module;
    return nullptr;
}
bool isEnabled(const AppSettings& settings, const juce::String& id)
{
    if (id == soundDesignId) return settings.soundDesignEnabled;
    return false;
}
void setEnabled(AppSettings& settings, const juce::String& id, bool enabled)
{
    if (id == soundDesignId) settings.soundDesignEnabled = enabled;
}
} // namespace sonicator::modules
