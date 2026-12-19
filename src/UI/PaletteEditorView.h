#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "ColourPicker.h"
#include "Theme.h"

namespace orbit
{

/** Settings > COLOUR PALETTES: pick a palette, then add, recolour, rename, reorder or delete its colours.
    Make palettes of your own (they show in every colour menu), rename or delete them. */
class PaletteEditorView : public juce::Component
{
public:
    PaletteEditorView()
    {
        for (auto* b : { &newP, &renameP, &deleteP }) addAndMakeVisible (b);
        addAndMakeVisible (choose);
        addAndMakeVisible (viewport);
        viewport.setViewedComponent (&grid, false);
        viewport.setScrollBarsShown (true, false);
        grid.owner = this;
        choose.onChange = [this] { current = juce::jmax (0, choose.getSelectedItemIndex()); refresh(); };
        newP.onClick = [this]
        {
            ask ("New palette", "My palette", [this] (juce::String name)
            {
                SavedColours::create (name);
                current = (int) SavedColours::all().size() - 1;
                refresh();
            });
        };
        renameP.onClick = [this]
        {
            auto* p = palette();
            if (p == nullptr || ! p->isCustom()) return;
            ask ("Rename palette", p->title, [this, p] (juce::String name) { p->rename (name); refresh(); });
        };
        deleteP.onClick = [this]
        {
            auto* p = palette();
            if (p == nullptr || ! p->isCustom()) return;
            confirming = ! confirming;
            if (! confirming) { SavedColours::destroy (p); current = 0; }
            refresh();
        };
        refresh();
    }

    static constexpr int preferredHeight = 300;

    void resized() override
    {
        auto r = getLocalBounds();
        auto top = r.removeFromTop (28);
        choose.setBounds (top.removeFromLeft (260));
        top.removeFromLeft (8);
        for (auto* b : { &newP, &renameP, &deleteP }) { b->setBounds (top.removeFromLeft (130)); top.removeFromLeft (6); }
        r.removeFromTop (8);
        viewport.setBounds (r);
        layoutGrid();
    }

    void refresh()
    {
        const auto libs = SavedColours::all();
        current = juce::jlimit (0, (int) libs.size() - 1, current);
        choose.clear (juce::dontSendNotification);
        for (int i = 0; i < (int) libs.size(); ++i) choose.addItem (libs[(size_t) i]->title + (libs[(size_t) i]->isCustom() ? "" : "  (built in)"), i + 1);
        choose.setSelectedItemIndex (current, juce::dontSendNotification);
        const bool own = palette() != nullptr && palette()->isCustom();
        renameP.setEnabled (own);
        deleteP.setEnabled (own);
        deleteP.setButtonText (confirming ? "SURE? CLICK AGAIN" : "DELETE PALETTE");
        layoutGrid();
        grid.repaint();
    }

private:
    SavedColours* palette() const
    {
        const auto libs = SavedColours::all();
        return current >= 0 && current < (int) libs.size() ? libs[(size_t) current] : nullptr;
    }

    static constexpr int cellW = 150, cellH = 34, gap = 6;

    void layoutGrid()
    {
        const int cols = juce::jmax (1, (viewport.getWidth() - 12) / (cellW + gap));
        const int n = palette() != nullptr ? (int) palette()->list().size() + 1 : 1;
        grid.setSize (juce::jmax (1, viewport.getWidth() - 10), ((n + cols - 1) / cols) * (cellH + gap) + 4);
        grid.cols = cols;
    }

    void ask (const juce::String& title, const juce::String& text, std::function<void (juce::String)> done)
    {
        auto* w = new juce::AlertWindow (title, {}, juce::MessageBoxIconType::NoIcon);
        w->addTextEditor ("t", text);
        w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
        w->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        w->enterModalState (true, juce::ModalCallbackFunction::create ([w, done] (int r)
        {
            if (r == 1 && w->getTextEditorContents ("t").trim().isNotEmpty()) done (w->getTextEditorContents ("t").trim());
        }), true);
    }

    void cellClicked (int i, juce::Rectangle<int> screen)
    {
        auto* p = palette();
        if (p == nullptr) return;
        juce::Component::SafePointer<PaletteEditorView> safe (this);
        auto editColour = [safe, p, screen] (int k)
        {
            if (k < 0 || k >= (int) p->list().size()) return;
            ColourPickerBubble::show (screen, p->list()[(size_t) k].colour, [safe, p, k] (juce::Colour c)
            {
                if (k < (int) p->list().size()) { p->list()[(size_t) k].colour = c.withAlpha (1.0f); p->save(); }
                if (safe != nullptr) safe->grid.repaint();
            }, *p);
        };
        if (i >= (int) p->list().size())
        {
            // + ADD: a new colour, then the picker to set it
            p->add ("New colour", juce::Colours::white);
            refresh();
            editColour ((int) p->list().size() - 1);
            return;
        }
        juce::PopupMenu m;
        m.addSectionHeader (p->list()[(size_t) i].name);
        m.addItem (1, "Change colour...");
        m.addItem (2, "Rename...");
        m.addItem (3, "Move earlier", i > 0);
        m.addItem (4, "Move later", i + 1 < (int) p->list().size());
        m.addSeparator();
        m.addItem (5, "Delete");
        m.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (screen), [safe, p, i, editColour] (int r)
        {
            if (safe == nullptr || r == 0) return;
            if (r == 1) editColour (i);
            else if (r == 2)
                safe->ask ("Rename colour", p->list()[(size_t) i].name, [safe, p, i] (juce::String name)
                {
                    if (i < (int) p->list().size()) { p->list()[(size_t) i].name = name; p->save(); }
                    if (safe != nullptr) safe->grid.repaint();
                });
            else if (r == 3) p->move (i, -1);
            else if (r == 4) p->move (i, 1);
            else if (r == 5) p->remove (i);
            safe->refresh();
        });
    }

    struct Grid : public juce::Component
    {
        PaletteEditorView* owner = nullptr;
        int cols = 1;
        juce::Rectangle<int> cell (int i) const { return { 2 + (i % cols) * (cellW + gap), 2 + (i / cols) * (cellH + gap), cellW, cellH }; }
        void paint (juce::Graphics& g) override
        {
            auto* p = owner->palette();
            if (p == nullptr) return;
            const auto& l = p->list();
            for (int i = 0; i <= (int) l.size(); ++i)
            {
                auto c = cell (i).toFloat();
                g.setColour (Theme::line);
                g.drawRect (c, 1.0f);
                if (i == (int) l.size())
                {
                    g.setColour (Theme::accent);
                    g.setFont (Theme::font (13.0f, true));
                    g.drawText ("+ ADD COLOUR", c, juce::Justification::centred);
                    continue;
                }
                auto sw = c.reduced (4.0f).removeFromLeft (26.0f);
                g.setColour (l[(size_t) i].colour);
                g.fillRect (sw);
                g.setColour (Theme::text);
                g.setFont (Theme::font (12.5f));
                g.drawText (l[(size_t) i].name, c.withTrimmedLeft (36.0f).reduced (2.0f, 0.0f), juce::Justification::centredLeft, true);
            }
            if (l.empty())
            {
                g.setColour (Theme::textDim);
                g.setFont (Theme::font (12.5f));
                g.drawText ("No colours yet: + ADD COLOUR, or save one from any colour picker with +", cell (0).translated (cellW + gap, 0).withWidth (480),
                            juce::Justification::centredLeft, true);
            }
        }
        void mouseDown (const juce::MouseEvent& e) override
        {
            auto* p = owner->palette();
            if (p == nullptr) return;
            for (int i = 0; i <= (int) p->list().size(); ++i)
                if (cell (i).contains (e.getPosition())) { owner->cellClicked (i, localAreaToGlobal (cell (i))); return; }
        }
    };

    juce::ComboBox choose;
    juce::TextButton newP { "NEW PALETTE" }, renameP { "RENAME PALETTE" }, deleteP { "DELETE PALETTE" };
    juce::Viewport viewport;
    Grid grid;
    int current = 0;
    bool confirming = false;
};

} // namespace orbit
