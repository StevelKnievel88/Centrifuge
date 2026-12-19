#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <map>

namespace orbit
{

/** Computer keyboard shortcuts: a key (with Ctrl / Alt / Shift) triggers a mappable action, like a controller button
    (pressed and released). Saved in %APPDATA%\Centrifuge\keyboard.json. The defaults follow rekordbox's layout:
    deck 1 under the left hand, deck 2 under the right. */
class KeyBindings
{
public:
    static KeyBindings& get();

    /** "Shift+Space", "Ctrl+Shift+1", "Z": how a key press is stored and shown. Empty for keys that can't be bound. */
    static juce::String keyId (const juce::KeyPress& k);

    juce::String actionFor (const juce::String& key) const;
    juce::String keyFor (const juce::String& action) const;
    /** Binds a key to an action. The key's previous action (if any) is returned and loses it; the action's old key goes. */
    juce::String bind (const juce::String& action, const juce::String& key);
    void clear (const juce::String& action);
    void resetToDefaults();
    const std::map<juce::String, juce::String>& all() const { return keys; }

    /** Keys the app keeps for itself (pages, search). */
    static bool reserved (const juce::String& key);

private:
    KeyBindings();
    void load();
    void save() const;
    static std::map<juce::String, juce::String> defaults();
    std::map<juce::String, juce::String> keys;   // key -> action
};

} // namespace orbit
