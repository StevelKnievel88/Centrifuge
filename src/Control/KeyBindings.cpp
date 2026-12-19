#include "KeyBindings.h"
#include "Actions.h"
#include "../App/AppSettings.h"

namespace orbit
{

KeyBindings& KeyBindings::get()
{
    static KeyBindings k;
    return k;
}

KeyBindings::KeyBindings() { load(); }

juce::String KeyBindings::keyId (const juce::KeyPress& k)
{
    const int code = k.getKeyCode();
    juce::String name;
    using K = juce::KeyPress;
    if (code == K::spaceKey) name = "Space";
    else if (code == K::leftKey) name = "Left";
    else if (code == K::rightKey) name = "Right";
    else if (code == K::upKey) name = "Up";
    else if (code == K::downKey) name = "Down";
    else if (code == K::returnKey) name = "Enter";
    else if (code == K::backspaceKey) name = "Backspace";
    else if (code == K::deleteKey) name = "Delete";
    else if (code == K::insertKey) name = "Insert";
    else if (code == K::homeKey) name = "Home";
    else if (code == K::endKey) name = "End";
    else if (code == K::pageUpKey) name = "PageUp";
    else if (code == K::pageDownKey) name = "PageDown";
    else if (code == K::tabKey || code == K::escapeKey) return {};
    else if (code >= K::F1Key && code <= K::F12Key) name = "F" + juce::String (code - K::F1Key + 1);
    else if (code >= K::numberPad0 && code <= K::numberPad9) name = "Num" + juce::String (code - K::numberPad0);
    else if (code > 32 && code < 127)
    {
        auto c = (juce::juce_wchar) code;
        // shifted digits arrive as their symbols on some systems: keep the key, not the symbol (US and UK layouts)
        static const juce::String shifted = ")!@#$%^&*(", shiftedUk (juce::CharPointer_UTF8 (")!\"\xc2\xa3$%^&*("));
        if (const int i = shifted.indexOfChar (c); i >= 0) c = (juce::juce_wchar) ('0' + i);
        else if (const int j = shiftedUk.indexOfChar (c); j >= 0) c = (juce::juce_wchar) ('0' + j);
        name = juce::String::charToString (juce::CharacterFunctions::toUpperCase (c));
    }
    else return {};

    juce::String mods;
    if (k.getModifiers().isCtrlDown() || k.getModifiers().isCommandDown()) mods << "Ctrl+";
    if (k.getModifiers().isAltDown()) mods << "Alt+";
    if (k.getModifiers().isShiftDown()) mods << "Shift+";
    return mods + name;
}

bool KeyBindings::reserved (const juce::String& key)
{
    return key == "F1" || key == "F2" || key == "F3" || key == "F4" || key == "F5" || key == "Ctrl+F";
}

juce::String KeyBindings::actionFor (const juce::String& key) const
{
    auto it = keys.find (key);
    return it != keys.end() ? it->second : juce::String();
}

juce::String KeyBindings::keyFor (const juce::String& action) const
{
    for (auto& [k, a] : keys) if (a == action) return k;
    return {};
}

juce::String KeyBindings::bind (const juce::String& action, const juce::String& key)
{
    if (key.isEmpty() || reserved (key)) return {};
    const auto previous = actionFor (key);
    for (auto it = keys.begin(); it != keys.end();)
        it = it->second == action ? keys.erase (it) : std::next (it);
    keys[key] = action;
    save();
    return previous == action ? juce::String() : previous;
}

void KeyBindings::clear (const juce::String& action)
{
    for (auto it = keys.begin(); it != keys.end();)
        it = it->second == action ? keys.erase (it) : std::next (it);
    save();
}

void KeyBindings::resetToDefaults()
{
    keys = defaults();
    save();
}

std::map<juce::String, juce::String> KeyBindings::defaults()
{
    std::map<juce::String, juce::String> m;
    // deck 1 under the left hand, deck 2 under the right (rekordbox's layout), Space / Shift+Space play
    struct Side { const char* deck; const char* play; const char* play2; const char* cue; const char* sync; const char* loop; const char* reloop;
                  const char* jumpBack; const char* jumpFwd; const char* addMarker; const char* prevMarker; const char* nextMarker;
                  const char* bendDown; const char* bendUp; const char* hot[4]; };
    const Side sides[2] = {
        { "d1", "Space", "Z", "A", "S", "D", "F", "Q", "W", "E", "R", "T", "X", "C", { "1", "2", "3", "4" } },
        { "d2", "Shift+Space", "N", "H", "J", "K", "L", "Y", "U", "I", "O", "P", "M", ",", { "6", "7", "8", "9" } } };
    for (auto& s : sides)
    {
        const juce::String p = juce::String (s.deck) + ".";
        m[s.play] = p + "play";
        m[s.play2] = p + "play";
        m[s.cue] = p + "cue";
        m[s.sync] = p + "sync";
        m[juce::String ("Shift+") + s.sync] = p + "master";
        m[s.loop] = p + "loop.toggle";
        m[s.reloop] = p + "loop.reloop";
        m[juce::String ("Shift+") + s.loop] = p + "loopsize.halve";
        m[juce::String ("Shift+") + s.reloop] = p + "loopsize.double";
        m[s.jumpBack] = p + "beatjump.back.4";
        m[s.jumpFwd] = p + "beatjump.fwd.4";
        m[s.addMarker] = p + "locator.add";
        m[s.prevMarker] = p + "callprev";
        m[s.nextMarker] = p + "callnext";
        m[s.bendDown] = p + "bend.down";
        m[s.bendUp] = p + "bend.up";
        for (int h = 0; h < 4; ++h)
        {
            m[s.hot[h]] = p + "hotcue." + juce::String (h + 1);                              // A..D
            m[juce::String ("Shift+") + s.hot[h]] = p + "hotcue." + juce::String (h + 5);     // E..H
            m[juce::String ("Ctrl+Shift+") + s.hot[h]] = p + "hotcue." + juce::String (h + 1) + ".delete";
        }
    }
    m["Shift+Left"] = "browse.load1";
    m["Shift+Right"] = "browse.load2";
    // only keep actions this build has
    for (auto it = m.begin(); it != m.end();)
        it = findAction (it->second) == nullptr ? m.erase (it) : std::next (it);
    return m;
}

void KeyBindings::load()
{
    const auto f = AppSettings::folder().getChildFile ("keyboard.json");
    keys.clear();
    if (auto* o = juce::JSON::parse (f).getDynamicObject())
    {
        for (auto& p : o->getProperties())
            if (findAction (p.value.toString()) != nullptr) keys[p.name.toString()] = p.value.toString();
        return;
    }
    keys = defaults();
}

void KeyBindings::save() const
{
    auto* o = new juce::DynamicObject();
    for (auto& [k, a] : keys) o->setProperty (k, a);
    AppSettings::folder().getChildFile ("keyboard.json").replaceWithText (juce::JSON::toString (juce::var (o)));
}

} // namespace orbit
