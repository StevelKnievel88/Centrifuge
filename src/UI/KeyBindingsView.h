#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "../Control/KeyBindings.h"
#include "../Control/Actions.h"
#include "Theme.h"
#include "PsychedSkin.h"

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
        reset.onClick = [this] { KeyBindings::get().resetToDefaults(); message = "Back to the default keys"; capturing = {}; repaint(); };
        rebuild();
    }

    int preferredHeight() const { return topRoom + (int) rows.size() * rowH + 8; }

    void resized() override { reset.setBounds (getWidth() - 170, 4, 166, 24); }

    void paint (juce::Graphics& g) override
    {
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (12.5f));
        g.drawText (message.isNotEmpty() ? message : juce::String ("Click a row, then press the key (with Ctrl / Alt / Shift if you like). Esc cancels, Backspace clears. "
                                                                   "F1-F5 and Ctrl+F stay the app's own."),
                    juce::Rectangle<int> (4, 4, getWidth() - 184, 24), juce::Justification::centredLeft, true);
        auto& kb = KeyBindings::get();
        for (int i = 0; i < (int) rows.size(); ++i)
        {
            const auto& r = rows[(size_t) i];
            auto b = rowBounds (i);
            if (r.action == nullptr)
            {
                psyched::paintLabel (g, r.group.toUpperCase(), b.toFloat().withTrimmedTop (6.0f), juce::Justification::centredLeft, Theme::accent, 10.0f);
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
        const int i = rowAt (e.y);
        if (i < 0 || rows[(size_t) i].action == nullptr) return;
        capturing = rows[(size_t) i].action->id;
        message = "Press a key for " + rows[(size_t) i].group + ": " + rows[(size_t) i].action->label;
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
        if (auto* a = findAction (actionId)) return a->group + ": " + a->label;
        return actionId;
    }

private:
    struct Row { juce::String group; const ActionDef* action = nullptr; };
    std::vector<Row> rows;
    juce::String capturing, message;
    int hover = -1;
    static constexpr int rowH = 22, topRoom = 34;
    juce::TextButton reset { "RESET TO DEFAULT KEYS" };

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
    }
    juce::Rectangle<int> rowBounds (int i) const { return { 0, topRoom + i * rowH, getWidth(), rowH }; }
    int rowAt (int y) const
    {
        const int i = (y - topRoom) / rowH;
        return y >= topRoom && i >= 0 && i < (int) rows.size() ? i : -1;
    }
};

} // namespace orbit
