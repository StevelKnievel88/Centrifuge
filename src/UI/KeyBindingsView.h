#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "../Control/KeyBindings.h"
#include "../Control/Actions.h"
#include "Theme.h"
#include "PsychedSkin.h"
#include "../App/AppSettings.h"
#include <set>

namespace orbit
{

/** Settings > KEYBOARD SHORTCUTS: every button action with its key. Click a row, then press a key (Esc cancels,
    Backspace / Delete clears it). */
class KeyBindingsView : public juce::Component
{
public:
    KeyBindingsView()
    {
        setWantsKeyboardFocus (true);
        addAndMakeVisible (reset);
        addAndMakeVisible (clearAll);
        // both ask first: click again to confirm (any other click cancels)
        reset.onClick = [this]
        {
            if (! confirmReset) { confirmReset = true; confirmClear = false; updateButtons(); return; }
            KeyBindings::get().resetToDefaults(); message = "Back to the default keys"; capturing = {}; confirmReset = false; updateButtons(); repaint();
        };
        clearAll.onClick = [this]
        {
            if (! confirmClear) { confirmClear = true; confirmReset = false; updateButtons(); return; }
            KeyBindings::get().clearAll(); message = "All keys cleared (the factory ones too)"; capturing = {}; confirmClear = false; updateButtons(); repaint();
        };
        loadFolded();
        rebuild();
    }

    /** Called when a category opens or closes (the view's height changes). */
    std::function<void()> onHeightChanged;

    int preferredHeight() const { return topRoom + (int) visible.size() * rowH + 8; }

    void resized() override
    {
        reset.setBounds (getWidth() - 170, 4, 166, 24);
        clearAll.setBounds (getWidth() - 170 - 6 - 150, 4, 150, 24);
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (12.5f));
        g.drawText (message.isNotEmpty() ? message : juce::String ("Click a row, then press the key (with Ctrl / Alt / Shift if you like). Esc cancels, Backspace clears. "
                                                                   "F1-F5 and Ctrl+F stay the app's own."),
                    juce::Rectangle<int> (4, 4, getWidth() - 340, 24), juce::Justification::centredLeft, true);
        auto& kb = KeyBindings::get();
        for (int i = 0; i < (int) visible.size(); ++i)
        {
            const auto& r = rows[(size_t) visible[(size_t) i]];
            auto b = rowBounds (i);
            if (r.action == nullptr)
            {
                // a category: click to open / close; the arrow shows which, the count how many keys it has
                const bool open = folded.count (r.group) == 0;
                if (i == hover) { g.setColour (Theme::accent.withAlpha (0.06f)); g.fillRect (b); }
                auto arrow = b.removeFromLeft (16).toFloat().withSizeKeepingCentre (8.0f, 8.0f).translated (2.0f, 2.0f);
                juce::Path p;
                if (open) p.addTriangle (arrow.getX(), arrow.getY(), arrow.getRight(), arrow.getY(), arrow.getCentreX(), arrow.getBottom());
                else      p.addTriangle (arrow.getX(), arrow.getY(), arrow.getX(), arrow.getBottom(), arrow.getRight(), arrow.getCentreY());
                g.setColour (Theme::accent);
                g.fillPath (p);
                int n = 0, bound = 0;
                for (auto& o : rows) if (o.action != nullptr && o.group == r.group) { ++n; if (kb.keyFor (o.action->id).isNotEmpty()) ++bound; }
                psyched::paintLabel (g, r.group.toUpperCase() + "   " + juce::String (bound) + " / " + juce::String (n) + " keys",
                                     b.toFloat().withTrimmedTop (4.0f), juce::Justification::centredLeft, Theme::accent, 10.0f);
                continue;
            }
            const bool cap = capturing == r.action->id;
            if (cap || i == hover)
            {
                g.setColour (Theme::accent.withAlpha (cap ? 0.16f : 0.06f));
                g.fillRect (b);
            }
            auto keyArea = b.removeFromRight (190).reduced (2, 2).toFloat();
            g.setColour (Theme::text.withAlpha (0.9f));
            g.setFont (Theme::font (13.0f));
            g.drawText (r.action->label, b.withTrimmedLeft (12), juce::Justification::centredLeft, true);
            const auto key = kb.keyFor (r.action->id);
            g.setColour (cap ? Theme::accent : key.isNotEmpty() ? Theme::line.brighter (0.4f) : Theme::line);
            g.drawRect (keyArea, 1.0f);
            g.setColour (cap ? Theme::accent : key.isNotEmpty() ? Theme::text : Theme::textDim.withAlpha (0.5f));
            g.setFont (psyched::Fonts::value (12.0f));
            g.drawText (cap ? juce::String ("press a key...") : key.isNotEmpty() ? key : juce::String ("-"), keyArea, juce::Justification::centred, false);
        }
    }

    void mouseMove (const juce::MouseEvent& e) override { const int h = rowAt (e.y); if (h != hover) { hover = h; repaint(); } }
    void mouseExit (const juce::MouseEvent&) override { hover = -1; repaint(); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (confirmReset || confirmClear) { confirmReset = confirmClear = false; updateButtons(); }
        const int vi = rowAt (e.y);
        if (vi < 0) return;
        const auto& row = rows[(size_t) visible[(size_t) vi]];
        if (row.action == nullptr)
        {
            if (folded.count (row.group)) folded.erase (row.group); else folded.insert (row.group);
            saveFolded();
            rebuild();
            if (onHeightChanged) onHeightChanged();
            repaint();
            return;
        }
        capturing = row.action->id;
        message = "Press a key for " + row.group + ": " + row.action->label;
        grabKeyboardFocus();
        repaint();
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        if (capturing.isEmpty()) return false;
        if (k == juce::KeyPress::escapeKey) { capturing = {}; message = {}; repaint(); return true; }
        auto& kb = KeyBindings::get();
        if (k == juce::KeyPress::backspaceKey || k == juce::KeyPress::deleteKey)
        {
            kb.clear (capturing);
            message = "Key cleared";
        }
        else
        {
            const auto key = KeyBindings::keyId (k);
            if (key.isEmpty()) return true;
            if (KeyBindings::reserved (key)) { message = key + " is kept for the app (pages / search) - try another"; repaint(); return true; }
            const auto was = kb.bind (capturing, key);
            message = key + " bound" + (was.isNotEmpty() ? " (it was " + describe (was) + ")" : juce::String());
        }
        capturing = {};
        repaint();
        return true;
    }

    static juce::String describe (const juce::String& actionId)
    {
        if (auto* a = KeyBindings::findKeyAction (actionId)) return a->group + ": " + a->label;
        return actionId;
    }

private:
    struct Row { juce::String group; const ActionDef* action = nullptr; };
    std::vector<Row> rows;
    std::vector<int> visible;        // rows shown (categories, and the actions of open ones)
    std::set<juce::String> folded;   // closed categories
    bool confirmReset = false, confirmClear = false;
    juce::String capturing, message;
    int hover = -1;
    static constexpr int rowH = 22, topRoom = 34;
    juce::TextButton reset { "RESET TO DEFAULT KEYS" }, clearAll { "CLEAR ALL KEYS" };

    void updateButtons()
    {
        reset.setButtonText (confirmReset ? "SURE? CLICK AGAIN" : "RESET TO DEFAULT KEYS");
        clearAll.setButtonText (confirmClear ? "SURE? CLICK AGAIN" : "CLEAR ALL KEYS");
        message = confirmReset ? "Reset every key to the defaults? Click again to confirm."
                : confirmClear ? "Remove every key, the factory ones too? Click again to confirm." : message;
        repaint();
    }
    static juce::File foldFile() { return AppSettings::folder().getChildFile ("keyboard-view.json"); }
    void loadFolded()
    {
        folded.clear();
        if (auto* a = juce::JSON::parse (foldFile()).getArray())
            for (auto& v : *a) folded.insert (v.toString());
        else
        {
            // first time: every category closed
            for (auto& a : allActions()) if (a.kind == ActionKind::button) folded.insert (a.group);
            for (auto& a : KeyBindings::prepActions()) folded.insert (a.group);
        }
    }
    void saveFolded() const
    {
        juce::Array<juce::var> a;
        for (auto& f : folded) a.add (f);
        foldFile().replaceWithText (juce::JSON::toString (juce::var (a)));
    }

    void rebuild()
    {
        rows.clear();
        juce::String group;
        for (auto& a : allActions())
        {
            if (a.kind != ActionKind::button) continue;
            if (a.group != group) { group = a.group; rows.push_back ({ group, nullptr }); }
            rows.push_back ({ group, &a });
        }
        for (auto& a : KeyBindings::prepActions())
        {
            if (a.group != group) { group = a.group; rows.push_back ({ group, nullptr }); }
            rows.push_back ({ group, &a });
        }
        visible.clear();
        for (int i = 0; i < (int) rows.size(); ++i)
            if (rows[(size_t) i].action == nullptr || folded.count (rows[(size_t) i].group) == 0) visible.push_back (i);
    }
    juce::Rectangle<int> rowBounds (int i) const { return { 0, topRoom + i * rowH, getWidth(), rowH }; }
    int rowAt (int y) const
    {
        const int i = (y - topRoom) / rowH;
        return y >= topRoom && i >= 0 && i < (int) visible.size() ? i : -1;
    }
};

} // namespace orbit
