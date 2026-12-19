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
    for (auto& [k, a] : keys) if (a == action) return k.startsWith ("PREP:") ? k.substring (5) : k;
    return {};
}

const std::vector<ActionDef>& KeyBindings::prepActions()
{
    static const std::vector<ActionDef> list = []
    {
        std::vector<ActionDef> v;
        const auto B = ActionKind::button;
        auto add = [&] (const juce::String& id, const juce::String& label, const juce::String& group) { v.push_back ({ "prep." + id, label, "PREP - " + group, B, 2, false }); };
        add ("play", "Play / Pause", "Transport");
        add ("cue", "Cue", "Transport");
        add ("track.prev", "Track skip back", "Transport");
        add ("track.next", "Track skip forward", "Transport");
        add ("search.back", "Search back (while held)", "Transport");
        add ("search.fwd", "Search forward (while held)", "Transport");
        for (int h = 0; h < 8; ++h) add ("hot." + juce::String (h), "Hot cue " + juce::String::charToString ((juce::juce_wchar) ('A' + h)), "Hot cues");
        add ("loop.toggle", "Loop on / off (at the loop size)", "Loops");
        add ("loopsize.halve", "Loop size / 2", "Loops");
        add ("loopsize.double", "Loop size x 2", "Loops");
        add ("loop.in", "Loop in", "Loops");
        add ("loop.out", "Loop out", "Loops");
        add ("loop.reloop", "Reloop / exit", "Loops");
        for (auto [b, n] : { std::pair<int, const char*> { 1, "1 beat" }, { 4, "1 bar" }, { 8, "2 bars" }, { 16, "4 bars" } })
        {
            add ("jump.back." + juce::String (b), juce::String ("Beat jump back ") + n, "Loops");
            add ("jump.fwd." + juce::String (b), juce::String ("Beat jump forward ") + n, "Loops");
        }
        add ("locator.add", "Add marker", "Marking");
        add ("looploc.add", "Add loop marker", "Marking");
        add ("note.add", "Add note", "Marking");
        add ("skip.set", "Skip: set start, then end", "Marking");
        add ("mark.prev", "Previous marker", "Marking");
        add ("mark.next", "Next marker", "Marking");
        add ("nav.prev.locator", "Previous marker (markers only)", "Marking");
        add ("nav.next.locator", "Next marker (markers only)", "Marking");
        add ("grid.shift.back10", "Grid: move 10 ms earlier", "Grid");
        add ("grid.shift.back1", "Grid: move 1 ms earlier", "Grid");
        add ("grid.shift.fwd1", "Grid: move 1 ms later", "Grid");
        add ("grid.shift.fwd10", "Grid: move 10 ms later", "Grid");
        add ("grid.downbeat", "Grid: nearest beat is beat 1", "Grid");
        add ("grid.phrasedownbeat", "Grid: phrase downbeat here", "Grid");
        add ("grid.tap", "Grid: tap tempo", "Grid");
        add ("grid.undo", "Grid: undo", "Grid");
        add ("zoom.in", "Waveform zoom in", "View");
        add ("zoom.out", "Waveform zoom out", "View");
        add ("keys", "Keyboard (play over the track) on / off", "View");
        add ("editview", "Edited view on / off", "View");
        return v;
    }();
    return list;
}

const ActionDef* KeyBindings::findKeyAction (const juce::String& id)
{
    if (isPrep (id))
    {
        for (auto& a : prepActions()) if (a.id == id) return &a;
        return nullptr;
    }
    return findAction (id);
}

void KeyBindings::clearAll()
{
    keys.clear();
    save();
}

juce::String KeyBindings::bind (const juce::String& action, const juce::String& key)
{
    if (key.isEmpty() || reserved (key)) return {};
    if (isPrep (action) && ! key.startsWith ("PREP:")) return bind (action, "PREP:" + key);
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
    // PREP (while it's showing): deck 1's keys
    const std::pair<const char*, const char*> prep[] = {
        { "Space", "play" }, { "Z", "play" }, { "A", "cue" }, { "D", "loop.toggle" }, { "F", "loop.reloop" },
        { "Shift+D", "loopsize.halve" }, { "Shift+F", "loopsize.double" }, { "Q", "jump.back.4" }, { "W", "jump.fwd.4" },
        { "E", "locator.add" }, { "R", "mark.prev" }, { "T", "mark.next" }, { "G", "skip.set" }, { "Shift+E", "looploc.add" },
        { "Shift+G", "note.add" }, { "1", "hot.0" }, { "2", "hot.1" }, { "3", "hot.2" }, { "4", "hot.3" },
        { "Shift+1", "hot.4" }, { "Shift+2", "hot.5" }, { "Shift+3", "hot.6" }, { "Shift+4", "hot.7" },
        { "Up", "zoom.in" }, { "Down", "zoom.out" }, { "Left", "grid.shift.back1" }, { "Right", "grid.shift.fwd1" },
        { "Ctrl+Left", "grid.shift.back10" }, { "Ctrl+Right", "grid.shift.fwd10" }, { "B", "grid.downbeat" } };
    for (auto& [k, a] : prep) if (m.count (juce::String ("PREP:") + k) == 0) m[juce::String ("PREP:") + k] = juce::String ("prep.") + a;
    // only keep actions this build has
    for (auto it = m.begin(); it != m.end();)
        it = findKeyAction (it->second) == nullptr ? m.erase (it) : std::next (it);
    return m;
}

void KeyBindings::load()
{
    const auto f = AppSettings::folder().getChildFile ("keyboard.json");
    keys.clear();
    if (auto* o = juce::JSON::parse (f).getDynamicObject())
    {
        for (auto& p : o->getProperties())
            if (findKeyAction (p.value.toString()) != nullptr) keys[p.name.toString()] = p.value.toString();
        // 0.17.17: PREP's default keys arrive in files saved before PREP had its own
        bool anyPrep = false;
        for (auto& [k, a] : keys) anyPrep = anyPrep || k.startsWith ("PREP:");
        if (! anyPrep && ! o->hasProperty ("_prepSeen"))
            for (auto& [k, a] : defaults()) if (k.startsWith ("PREP:")) keys[k] = a;
        return;
    }
    keys = defaults();
}

void KeyBindings::save() const
{
    auto* o = new juce::DynamicObject();
    for (auto& [k, a] : keys) o->setProperty (k, a);
    o->setProperty ("_prepSeen", "1");
    AppSettings::folder().getChildFile ("keyboard.json").replaceWithText (juce::JSON::toString (juce::var (o)));
}

} // namespace orbit
