#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <map>
#include "Actions.h"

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
    /** Removes every key, the factory ones too. */
    void clearAll();

    /** PREP's own keys: actions "prep.<PREP button id>" with keys stored as "PREP:<key>", used while PREP is showing
        (a key with no PREP action falls through to the decks' keys). Not MIDI-mappable, so kept apart from allActions. */
    static const std::vector<ActionDef>& prepActions();
    static const ActionDef* findKeyAction (const juce::String& id);
    static bool isPrep (const juce::String& action) { return action.startsWith ("prep."); }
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
