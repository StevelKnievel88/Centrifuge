#include "GridMoreMenu.h"
#include "DeckPanel.h"
#include "ButtonStyles.h"
#include "TrackMarks.h"
#include "../App/Features.h"
#include "Theme.h"
#include "../Audio/MusicalKey.h"
#include "../Control/Actions.h"
#include "StemControl.h"

namespace orbit
{

namespace
{
    juce::String formatTime (double sec, bool tenths = true)
    {
        const bool neg = sec < 0;
        sec = std::abs (sec);
        const int m = (int) (sec / 60.0);
        const double s = sec - m * 60.0;
        auto str = juce::String (m) + ":" + (tenths ? juce::String (s, 1).paddedLeft ('0', 4) : juce::String ((int) s).paddedLeft ('0', 2));
        return neg ? "-" + str : str;
    }

    // every chip painted this frame (so a button with your own colours can be painted again in them)
    std::vector<DeckPanel::ChipDrawn>* chipLog = nullptr;

    void chip (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& text, bool lit, juce::Colour litColour)
    {
        paintChipState (g, r, text, litColour, lit ? ButtonStyle::on : ButtonStyle::off, nullptr);
        if (chipLog != nullptr) chipLog->push_back ({ r, text, lit, litColour, {} });
    }

    /** A button with an icon instead of text: the icon is drawn in what would be the text colour. */
    void iconChip (juce::Graphics& g, juce::Rectangle<float> r, bool lit, juce::Colour litColour,
                   std::function<void (juce::Graphics&, juce::Colour)> icon)
    {
        paintChipState (g, r, {}, litColour, lit ? ButtonStyle::on : ButtonStyle::off, nullptr);
        icon (g, lit ? litColour : psyched::Colours::chipInk);
        if (chipLog != nullptr) chipLog->push_back ({ r, {}, lit, litColour, std::move (icon) });
    }
}

DeckPanel::DeckPanel (int d, AudioEngine& e, ActionRouter& r) : deck (d), engine (e), router (r)
{
    setOpaque (true);
    startTimerHz (20);
}

void DeckPanel::resized()
{
    auto r = getLocalBounds().toFloat().reduced (10.0f, 8.0f);
    rowInfo = r.removeFromTop (38.0f);
    rowStatus = r.removeFromTop (26.0f);
    r.removeFromTop (6.0f);
    // the overview gives way first, so the transport row keeps at least 30 px
    // (the bar grid's strip comes on top of the overview's own height: the deck is that much taller)
    const float fixed = 6.0f + 8.0f + 26.0f + 6.0f + 22.0f + 6.0f + 30.0f + gridStripH + 1.0f;
    // (drag the line under the overview to set its height: both decks follow)
    // (a height you've dragged it to: the deck itself grows to fit - see heightFor)
    const float autoH = juce::jlimit (22.0f, 56.0f, juce::jmin ((r.getHeight() - gridStripH - 1.0f) * 0.36f, r.getHeight() - fixed));
    rowOverview = r.removeFromTop ((overviewHeightPref > 0.0f ? juce::jlimit (22.0f, juce::jmax (22.0f, r.getHeight() - fixed), overviewHeightPref) : autoH)
                                   + gridStripH + 1.0f);
    r.removeFromTop (8.0f);
    rowPads = r.removeFromTop (26.0f);
    r.removeFromTop (6.0f);
    rowJump = r.removeFromTop (22.0f);
    r.removeFromTop (6.0f);
    rowControls = r;
    overviewWidth = 0;
    repaint();
}

void DeckPanel::timerCallback()
{
    const auto& st = engine.deck (deck).state();
    const int s = st.trackSerial.load();
    if (s != serial)
    {
        serial = s;
        track = s != 0 ? engine.deck (deck).getLoadedTrack() : nullptr;
        overviewWidth = 0;
        loadingText = {};
        repaint();
        return;
    }
    if (const int ver = st.trackDataVersion.load(); ver != dataVersion)
    {
        dataVersion = ver;
        if (s != 0) track = engine.deck (deck).getLoadedTrack();
    }

    // Repaint only when something visible changed.
    juce::uint64 h = 1469598103934665603ull;
    auto mix = [&h] (double v) { h ^= (juce::uint64) std::llround (v * 100.0); h *= 1099511628211ull; };
    mix (std::floor (st.positionSec.load() * 10.0)); mix (st.bpm.load()); mix (st.playing.load()); mix (st.sync.load());
    mix (st.master.load()); mix (st.keyLock.load()); mix (st.quantize.load()); mix (st.loopActive.load());
    mix (st.displayRatio.load() * 100.0); mix (st.stemsReady.load()); mix (std::floor (st.stemsProgress.load() * 100.0f));
    mix (router.isStemCtlFilterMode (deck));
    mix (st.cuePointSec.load()); mix (st.endWarning.load() ? std::floor (juce::Time::getMillisecondCounter() / 400.0) : 0.0);
    for (size_t i = 0; i < 8; ++i) mix (st.hotStart[i].load());
    for (size_t i = 0; i < 4; ++i) mix (st.stemGain[i].load() * 100.0f);
    mix (st.keyShift.load()); mix (st.keyLock.load());
    mix (st.numLocators.load()); mix (st.numSkips.load()); mix (st.skipsOn.load()); mix (st.skipPendingFrom.load()); mix (st.cueEdits.load());
    for (size_t i = 0; i < 8; ++i) mix ((double) st.hotColour[i].load());
    mix (st.trackDataVersion.load());
    if (editor != nullptr) { mix (editor->editsRekordbox (deck)); mix (editor->editsCentrifuge (deck)); mix (editor->versionsDiffer (deck)); }
    mix (gridMode); mix (router.getLoopBeats (deck)); mix (st.autoLoopLocator.load()); mix (st.cyclesLeft.load());
    for (size_t i = 0; i < 8; ++i) mix (st.hotEnd[i].load());
    mix (Theme::deckColour (deck).getARGB()); mix (MusicalKey::camelotDisplay().load());
    mix (router.getPitchRangePercent (deck));
    mix (editView); mix (st.playSegment.load());
    if (editor != nullptr) { mix ((double) (editor->activeEdit (deck).hashCode() & 0xffff)); mix (editor->activeEditModified (deck)); mix (editor->hasEdits (deck)); }
    if (auto* n = noteShowing (st.positionSec.load())) mix (n->timeSec + 7.0 + std::floor (st.positionSec.load() * 10.0));
    for (size_t i = 0; i < 4; ++i) mix (st.stemFilter[i].load());
    mix (st.stemResonance.load());
    mix (heldAction.hashCode()); mix (ButtonStyles::get().getVersion()); mix (st.reversing.load()); mix (st.searchDir.load()); mix (scrubDrag);
    mix (st.brakeSeconds.load()); mix (st.brakeBeats.load()); mix (st.brakeOn.load()); mix (st.startOn.load()); mix (juce::Time::getMillisecondCounterHiRes() < flashUntil);
    for (int k = 0; k < 4; ++k) { mix (router.getJumpSlotBeats (deck, k)); mix ((double) router.getJumpSlotColour (deck, k)); }
    mix (overviewGrid); mix (st.stemsReady.load() && st.stemsProgress.load() < 0.999f ? std::floor (st.stemsProgress.load() * 400.0f) : -1.0);
    if (h != lastHash) { lastHash = h; repaint(); }
}

void DeckPanel::paint (juce::Graphics& g)
{
    const auto col = Theme::deckColour (deck);
    g.fillAll (Theme::bg);
    psyched::paintPanel (g, getLocalBounds().toFloat(), col);
    regions.clear();
    chipsDrawn.clear();
    chipLog = &chipsDrawn;

    const auto& st = engine.deck (deck).state();
    const bool loaded = track != nullptr;

    // --- Info row ------------------------------------------------------------
    {
        auto r = rowInfo;
        auto badge = r.removeFromLeft (30.0f).withSizeKeepingCentre (28.0f, 28.0f);
        g.setColour (col);
        g.fillRect (badge);
        g.setColour (psyched::Colours::onSolid);
        g.setFont (Theme::display (15.0f, true));
        g.drawText (juce::String (deck + 1), badge, juce::Justification::centred);
        regions.push_back ({ badge, "deckcolour", 5 });
        r.removeFromLeft (10.0f);

        auto bpmArea = r.removeFromRight (110.0f);
        g.setColour (st.master.load() ? Theme::accent : Theme::text);
        g.setFont (Theme::mono (26.0f, true));
        const double bpm = st.bpm.load();
        auto bpmNumber = bpmArea.removeFromTop (28.0f);
        g.drawText (loaded && bpm > 0 ? juce::String (bpm, 2) : "--.--", bpmNumber, juce::Justification::centredRight);
        g.setColour (Theme::textDim);
        g.setFont (psyched::Fonts::label());
        g.drawText ("BPM", bpmArea, juce::Justification::topRight);
        // the key section sits level with the BPM figures
        const float keyMid = bpmNumber.getCentreY();
        auto level = [keyMid] (juce::Rectangle<float> b) { return b.withSizeKeepingCentre (b.getWidth(), 22.0f).withCentre ({ b.getCentreX(), keyMid }); };

        if (loaded && track->info.key.isNotEmpty())
        {
            // [-] [key +n] [+] [KEY SYNC]
            const auto p = "d" + juce::String (deck + 1) + ".";
            const int shift = st.keyShift.load();
            auto syncChip = level (r.removeFromRight (40.0f).withSizeKeepingCentre (38.0f, 22.0f));
            chip (g, syncChip, "K.SYNC", router.ledState (*findAction (p + "key.sync")), Theme::good.darker (0.2f));
            regions.push_back ({ syncChip, p + "key.sync", 0 });
            r.removeFromRight (4.0f);

            auto plus = level (r.removeFromRight (18.0f).withSizeKeepingCentre (18.0f, 22.0f));
            auto keyChip = level (r.removeFromRight (76.0f).withSizeKeepingCentre (74.0f, 22.0f));   // one size for every key, shifted or not
            auto minus = level (r.removeFromRight (18.0f).withSizeKeepingCentre (18.0f, 22.0f));
            chip (g, minus, "-", false, Theme::good);
            chip (g, plus, "+", false, Theme::good);
            regions.push_back ({ minus, p + "key.down", 0 });
            regions.push_back ({ plus, p + "key.up", 0 });

            // the key: a box like the other buttons (click = back to the track's own key)
            auto keyText = MusicalKey::display (router.effectiveKeyText (deck));
            if (shift != 0) keyText << "  " << (shift > 0 ? "+" : "") << shift;
            chip (g, keyChip, juce::String::charToString (keepCase) + keyText, true, shift != 0 ? Theme::warn : Theme::good);
            regions.push_back ({ keyChip, p + "key.reset", 0 });
            r.removeFromRight (6.0f);
        }

        if (loaded)
        {
            if (! track->info.colour.isTransparent())
            {
                g.setColour (track->info.colour);
                g.fillRect (r.removeFromLeft (3.0f).reduced (0.0f, 4.0f));
                r.removeFromLeft (7.0f);
            }
            // title above artist, like PREP (swap them in Settings > DECKS)
            auto top = r.removeFromTop (r.getHeight() * 0.56f);
            auto bottom = r;
            auto paintName = [&g] (juce::Rectangle<float> b, const juce::String& t, bool main, bool upper)
            {
                g.setColour (main ? Theme::text : Theme::textDim);
                float h = main ? 21.0f : 16.0f;
                g.setFont (Theme::font (h, main));
                // shrink a little before cutting off long names
                while (h > 12.0f && Theme::font (h, main).getStringWidthFloat (t) > b.getWidth()) { h -= 1.0f; g.setFont (Theme::font (h, main)); }
                g.drawText (t, b, upper ? juce::Justification::bottomLeft : juce::Justification::topLeft, true);
            };
            paintName (artistFirst ? bottom : top, track->info.title, true, ! artistFirst);
            paintName (artistFirst ? top : bottom, track->info.artist, false, artistFirst);
        }
        else
        {
            g.setColour (Theme::textFaint);
            g.setFont (Theme::font (15.0f));
            g.drawText (loadingText.isNotEmpty() ? loadingText : juce::String ("No track loaded"), r, juce::Justification::centredLeft);
        }
    }

    // --- Status row ------------------------------------------------------------
    {
        auto r = rowStatus;
        updateFold();
        // Times follow the edited view: how far into the track as it plays, and how long is really left
        fold.reference = fold.toDisplay (st.positionSec.load(), st.playSegment.load());
        const double pos = fold.reference, len = fold.displayLength (st.lengthSec.load());
        // (as tall as the buttons beside them)
        g.setFont (Theme::mono (21.0f, true));
        g.setColour (Theme::text);
        g.drawText (loaded ? formatTime (pos) : "0:00.0", r.removeFromLeft (88.0f), juce::Justification::centredLeft);
        const bool warn = st.endWarning.load() && (juce::Time::getMillisecondCounter() / 400) % 2 == 0;
        g.setColour (warn ? Theme::bad : Theme::textDim);
        g.drawText (loaded ? formatTime (-(len - pos)) : "-0:00.0", r.removeFromLeft (98.0f), juce::Justification::centredLeft);

        // (The phase meter for both decks is in the top bar.)

        // Tempo + range on the right (under the BPM)
        const double pct = (st.displayRatio.load() - 1.0) * 100.0;
        auto tempo = r.removeFromRight (r.getWidth() < 560.0f ? 80.0f : 100.0f);
        g.setColour (Theme::text);
        g.setFont (Theme::font (14.0f, true));
        auto pctArea = tempo.removeFromTop (16.0f);
        g.drawText ((pct >= 0 ? "+" : "") + juce::String (pct, 2) + "%", pctArea, juce::Justification::centredRight);
        regions.push_back ({ pctArea, "tempo.drag", 6 });   // drag up / down to change the tempo, double-click resets
        // Catch-up: holding a tempo (just became master, or sync just off) - show where the slider points so it can
        // be moved up to meet the playing %, when it takes over. Flashes while the slider is away from the tempo.
        if (st.pickup.load())
        {
            const double fp = st.faderTargetPct.load();
            auto cue = tempo.removeFromTop (13.0f);
            g.setColour ((std::abs (fp - pct) < 0.1 ? Theme::accent : Theme::warn).withAlpha (0.9f));
            g.setFont (Theme::font (10.5f, true));
            g.drawText ("slider " + juce::String (fp >= 0 ? "+" : "") + juce::String (fp, 1) + "%", cue, juce::Justification::centredRight);
        }
        g.setColour (Theme::textDim);
        g.setFont (Theme::font (10.5f));
        const int range = router.getPitchRangePercent (deck);
        const auto rangeText = range >= 100 ? juce::String ("WIDE") : juce::String::charToString (0xb1) + juce::String (range) + "%";
        g.drawText (rangeText, tempo, juce::Justification::centredRight);
        const float rw = psyched::Fonts::label().getStringWidthFloat (rangeText) + 12.0f;
        regions.push_back ({ tempo.withLeft (tempo.getRight() - rw), "d" + juce::String (deck + 1) + ".pitchrange", 0 });   // click: 6 / 10 / 16 % / wide

        // From the right: vinyl speed (lined up with the right of the key buttons above), then QUANTIZE / VINYL / SLIP / REV,
        // then MASTER / SYNC / MT; EDITED and the edit version take the room left on the left
        const auto p = juce::String ("d") + juce::String (deck + 1) + ".";
        const float keyRight = rowInfo.getRight() - 111.0f;
        r = r.withRight (juce::jmin (r.getRight(), keyRight));
        const bool tight = r.getWidth() < 760.0f;
        // the gaps between the three groups: wide (40) when there's room, narrower before anything gets squeezed
        const float needed = (50.0f + 54.0f + (tight ? 84.0f : 98.0f)) + (32.0f + (st.slipping.load() ? 60.0f : 36.0f) + (tight ? 42.0f : 50.0f) + (tight ? 44.0f : 62.0f))
                           + (26.0f + (tight ? 36.0f : 40.0f) + (tight ? 48.0f : 52.0f)) + 6.0f + 66.0f + 140.0f;
        const float groupGap = juce::jlimit (6.0f, 40.0f, (r.getWidth() - needed) / 2.0f);
        auto addChip = [&] (const juce::String& label, bool lit, juce::Colour c, const juce::String& action, float w)
        {
            auto cr = r.removeFromRight (w).reduced (2.0f, 3.0f);
            chip (g, cr, label, lit, c);
            regions.push_back ({ cr, action, 0 });
        };
        {
            // vinyl speed: brake (stop) / start (click for the choices), how slow (a knob, drag up / down), and the
            // button that locks it to beats (1/4 beat - 2 bars)
            const auto vc = Theme::warn.withRotatedHue (0.08f);
            const double beats = st.brakeBeats.load();
            auto sync = r.removeFromRight (50.0f).reduced (2.0f, 3.0f);   // one size, whatever it shows
            chip (g, sync, beats > 0.0 ? jumpSizeText (beats) : juce::String ("BEAT"), beats > 0.0, vc);
            regions.push_back ({ sync, "brakesync", 14 });
            r.removeFromRight (6.0f);
            auto knob = r.removeFromRight (42.0f);
            r.removeFromRight (6.0f);
            paintVinylSpeedKnob (g, knob, st, vc);
            regions.push_back ({ knob, "brakeknob", 13 });
            const bool b = st.brakeOn.load(), s2 = st.startOn.load();
            const juce::String t = b && s2 ? "BRAKE + START" : b ? "BRAKE" : s2 ? "START" : "INSTANT";
            auto cr = r.removeFromRight (tight ? 84.0f : 98.0f).reduced (2.0f, 3.0f);
            chip (g, cr, t, b || s2, vc);
            regions.push_back ({ cr, "vinylspeed", 10 });
        }
        r.removeFromRight (groupGap);
        addChip ("REV", st.reversing.load(), Theme::bad, p + "reverse", 32.0f);   // backwards while held
        addChip (st.slipping.load() ? "SLIPPING" : "SLIP", st.slip.load(), Theme::sync.brighter (0.2f), p + "slip", st.slipping.load() ? 60.0f : 36.0f);
        addChip (st.vinylMode.load() ? "VINYL" : "CDJ", st.vinylMode.load(), juce::Colour (0xff2f4dff), p + "jog.vinyl", tight ? 42.0f : 50.0f);
        addChip (tight ? "QUANT" : "QUANTIZE", st.quantize.load(), Theme::bad.withSaturation (0.6f), p + "quantize", tight ? 44.0f : 62.0f);
        r.removeFromRight (groupGap);
        addChip ("MT", st.keyLock.load(), Theme::warn, p + "keylock", 26.0f);
        addChip ("SYNC", st.sync.load(), col, p + "sync", tight ? 36.0f : 40.0f);
        addChip ("MASTER", st.master.load(), Theme::accent, p + "master", tight ? 48.0f : 52.0f);
        r.removeFromRight (6.0f);

        // Edit targets: R = rekordbox copy, C = Centrifuge version (both lit = edit both)
        if (! Features::rekordboxCopy && r.getWidth() >= 62.0f)   // (a very narrow deck leaves them out)
        {
            // Edited view on / off, and which edit version is playing (room for the version's name)
            r.removeFromLeft (4.0f);
            auto ev = r.removeFromLeft (58.0f).reduced (1.0f, 3.0f);
            chip (g, ev, "EDITED", editView, Theme::sync);
            regions.push_back ({ ev, p + "editview", 0 });
            if (loaded && editor != nullptr)
            {
                r.removeFromLeft (4.0f);
                auto name = editor->activeEdit (deck);
                const bool any = editor->hasEdits (deck);
                juce::String text = name.isNotEmpty() ? name : (any ? juce::String ("UNSAVED EDITS") : juce::String ("ORIGINAL"));
                if (name.isNotEmpty() && editor->activeEditModified (deck)) text << " *";
                // The longest wording that fits the space left: "EDIT: name", "name", then "EDIT"
                const float room = juce::jmax (36.0f, juce::jmin (r.getWidth(), 330.0f));
                juce::String shown;
                for (auto cand : { "EDIT: " + text, text, juce::String ("EDIT") })
                    if (psyched::Fonts::label().getStringWidthFloat (cand.toUpperCase()) + 22.0f <= room) { shown = cand; break; }
                if (shown.isEmpty()) shown = "EDIT";
                const float w = juce::jmin (room, juce::jmax (juce::jmin (room, 140.0f), psyched::Fonts::label().getStringWidthFloat (shown.toUpperCase()) + 22.0f));
                auto vc = r.removeFromLeft (w).reduced (1.0f, 3.0f);
                chip (g, vc, shown, name.isNotEmpty() || any, Theme::sync.brighter (0.3f));
                regions.push_back ({ vc, p + "editver", 0 });
            }
        }
        else if (Features::rekordboxCopy)
        {
            r.removeFromLeft (10.0f);
            const bool er = editor != nullptr && editor->editsRekordbox (deck), ec = editor != nullptr && editor->editsCentrifuge (deck);
            auto rc = r.removeFromLeft (24.0f).reduced (1.0f, 3.0f);
            chip (g, rc, "R", er, juce::Colour (0xff4fa3ff));
            regions.push_back ({ rc, p + "edit.r", 0 });
            auto cc = r.removeFromLeft (24.0f).reduced (1.0f, 3.0f);
            chip (g, cc, "C", ec, Theme::accent);
            regions.push_back ({ cc, p + "edit.c", 0 });
        }
    }

    // --- Overview --------------------------------------------------------------
    {
        auto r = rowOverview;
        // the bar grid in a black strip along the top (always there; the deck is that much taller); stem separation
        // progress in a strip underneath (against the track and playhead)
        auto progress = r.removeFromBottom (4.0f);
        r.removeFromBottom (1.0f);
        if (loaded && st.stemsReady.load() && st.stemsProgress.load() < 0.999f)
        {
            updateFold();
            paintStemProgressStrip (g, progress, st.stemsProgress.load(), st.lengthSec.load(), &fold, col);
            g.setColour (col);
            g.setFont (psyched::Fonts::label (9.5f));
        }
        g.setColour (Theme::waveBg);
        g.fillRect (r);
        regions.push_back ({ r, {}, 1 });

        if (loaded && track->waveform != nullptr)
        {
            const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
            const int pw = (int) std::lround (r.getWidth() * scale);
            // the waveform sits between the bar strip along the top (grid on) and the phrase strip along the bottom
            const float barStrip = gridStripH;
            const float phraseStrip = ! phraseBarsShown (track->phrases) ? 0.0f : overviewStripHeight (r.getHeight());
            const auto waveArea = r.withTrimmedTop (barStrip > 0.0f ? barStrip + 1.0f : 0.0f)
                                   .withTrimmedBottom (phraseStrip > 0.0f ? phraseStrip + 1.0f : 0.0f);
            const int phh = (int) std::lround (waveArea.getHeight() * scale);
            updateFold();
            // phrases: a tint behind, and / or the waveform in their colours (Settings > WAVEFORMS)
            const auto& pv = PhraseView::get();
            std::shared_ptr<const PhraseTint> phraseTint;
            if ((pv.tint || pv.wave) && ! track->phrases.empty())
                phraseTint = PhraseTint::build (track->phrases, st.lengthSec.load(), &fold);
            const juce::int64 phraseKey = (phraseTint != nullptr && pv.wave ? phraseTint->hash : 0) ^ pv.bits();
            if (phraseTint != nullptr && pv.tint)
            {
                const double dl = juce::jmax (0.001, fold.displayLength (st.lengthSec.load()));
                phraseTint->paintBackground (g, waveArea, [&] (double d) { return r.getX() + (float) (d / dl) * r.getWidth(); }, 0.22f);
            }
            if (overviewWidth != pw || overview.isNull() || renderedFold != fold.version || overview.getHeight() != juce::jmax (1, phh)
                || renderedPhraseKey != phraseKey)
            {
                overviewWidth = pw;
                renderedFold = fold.version;
                renderedPhraseKey = phraseKey;
                const auto wdStyle = overviewStyle == 2 ? WaveformData::Style::rgb
                                   : overviewStyle == 3 ? WaveformData::Style::blue : WaveformData::Style::threeBand;
                auto wd = wdStyle == WaveformData::Style::blue ? track->waveformForSingleColour() : track->waveformInStyle (wdStyle);
                StripOptions o;
                o.overview = true;
                o.shape = overviewHalf ? StripOptions::halfUp : StripOptions::full;
                o.tint = overviewStyle == 3 ? singleColour : juce::Colour();
                o.fold = &fold;
                o.entriesPerSecond = wd->entriesPerSecond;
                if (pv.wave) o.phraseTint = phraseTint;
                const double entries = fold.isEmpty() ? (double) wd->size() : fold.displayLength (wd->lengthSeconds()) * wd->entriesPerSecond;
                overview = renderWaveformStrip (*wd, 0.0, entries / juce::jmax (1, pw), pw, juce::jmax (1, phh), o);
            }
            g.drawImage (overview, waveArea);

            const double len = st.lengthSec.load();
            if (len > 0.0)
            {
                const double dlen = juce::jmax (0.001, fold.displayLength (len));
                fold.reference = fold.toDisplay (st.positionSec.load(), st.playSegment.load());
                auto xOf = [&] (double sec) { return r.getX() + (float) juce::jlimit (0.0, 1.0, fold.toDisplay (sec) / dlen) * r.getWidth(); };
                const float px = r.getX() + (float) juce::jlimit (0.0, 1.0, fold.reference / dlen) * r.getWidth();

                g.setColour (juce::Colours::black.withAlpha (0.28f));
                g.fillRect (juce::Rectangle<float> (r.getX(), r.getY(), px - r.getX(), r.getHeight()));

                const double lpIn = st.loopInSec.load(), lpOut = st.loopOutSec.load(), lpPos = st.positionSec.load();
                if (st.loopActive.load() && Deck::isLoopSet (lpIn) && lpOut > lpIn && lpPos >= lpIn - 0.005 && lpPos <= lpOut + 0.005)
                    paintEngagedLoop (g, r, xOf (lpIn), xOf (lpOut));

                // Skipped sections shaded; then every mark (shared with PREP and the browser preview)
                if (fold.isEmpty())
                    for (int i = 0; i < juce::jmin (st.numSkips.load(), Deck::maxSkips); ++i)
                    {
                        const float x0 = xOf (st.skipFrom[(size_t) i].load()), x1 = xOf (st.skipTo[(size_t) i].load());
                        if (x1 <= x0) continue;
                        g.setColour (juce::Colours::black.withAlpha (st.skipsOn.load() ? 0.62f : 0.35f));
                        g.fillRect (juce::Rectangle<float>::leftTopRightBottom (x0, r.getY(), x1, r.getBottom()));
                    }
                paintOverviewGrid (g, r, track->grid, len, &fold, ! phraseBarsShown (track->phrases) ? 0.0f : overviewStripHeight (r.getHeight()), gridStripH, &track->phrases);
                if (viewWindow)
                {
                    // the part the scrolling waveform shows
                    const auto [vis, ph] = viewWindow();
                    auto xOfD = [&] (double d) { return r.getX() + (float) (d / dlen) * r.getWidth(); };
                    paintOverviewViewBox (g, r, xOfD (fold.reference - vis * ph), xOfD (fold.reference + vis * (1.0 - ph)), col, ! track->phrases.empty(), gridStripH, 1);
                }
                paintOverviewMarks (g, r, TrackMarks::fromDeck (st, shownPhraseBars (track->phrases), track.get()), false, &fold);
                if (viewWindow)
                {
                    const auto [vis, ph] = viewWindow();
                    auto xOfD = [&] (double d) { return r.getX() + (float) (d / dlen) * r.getWidth(); };
                    paintOverviewViewBox (g, r, xOfD (fold.reference - vis * ph), xOfD (fold.reference + vis * (1.0 - ph)), col, true, 0.0f, 2);
                }
                if (st.stemsReady.load() && st.stemsProgress.load() < 0.999f)
                {
                    auto lab = juce::Rectangle<float> (r.getRight() - 112.0f, r.getBottom() - 13.0f, 112.0f, 13.0f);
                    g.setColour (juce::Colours::black.withAlpha (0.75f));
                    g.fillRect (lab);
                    g.setColour (col);
                    g.setFont (psyched::Fonts::label (9.0f));
                    g.drawText ("SEPARATING " + juce::String (juce::roundToInt (st.stemsProgress.load() * 100.0f)) + "%", lab, juce::Justification::centred);
                }

                g.setColour (Theme::accent);
                g.fillRect (xOf (st.cuePointSec.load()) - 0.5f, r.getY(), 1.0f, r.getHeight());
                g.setColour (juce::Colours::white);
                g.fillRect (px - 1.0f, r.getY() - 2.0f, 2.0f, r.getHeight() + 4.0f);
            }
        }
    }

    // --- GRID / CUES switch: left of the pads, it names what it switches to ------
    auto padsRow = rowPads;
    {
        auto gb = padsRow.removeFromLeft (48.0f);
        padsRow.removeFromLeft (6.0f);
        chip (g, gb, gridMode ? "CUES" : "GRID", true, gridMode ? Theme::accent : Theme::warn);
        regions.push_back ({ gb, "d" + juce::String (deck + 1) + ".grid.mode", 0 });
    }

    // --- Beat grid editor (replaces the pads while GRID is on) -------------------
    if (gridMode)
    {
        auto r = padsRow;
        const auto p = juce::String ("d") + juce::String (deck + 1) + ".grid.";
        struct B { const char* label; const char* action; float w; };
        const B buttons[] = { { "<10ms", "shift.back10", 1.0f }, { "<1ms", "shift.back1", 1.0f }, { "1ms>", "shift.fwd1", 1.0f },
                              { "10ms>", "shift.fwd10", 1.0f }, { "PHRASE DOWNBEAT", "phrasedownbeat", 2.3f }, { "DOWNBEAT", "downbeat", 1.4f },
                              { "-0.1", "bpm.down", 0.9f }, { "-.01", "bpm.downfine", 0.9f }, { "BPM", "", 1.6f },
                              { "+.01", "bpm.upfine", 0.9f }, { "+0.1", "bpm.up", 0.9f }, { "/2", "halve", 0.7f },
                              { "x2", "double", 0.7f }, { "TAP", "tap", 0.9f }, { "MORE", "more", 1.0f }, { "UNDO", "undo", 1.0f }, { "RESET", "reset", 1.0f } };
        float total = 0.0f;
        for (auto& b : buttons) total += b.w;
        const float gap = 3.0f, unit = (r.getWidth() - gap * 16.0f) / total;
        float x = r.getX();
        for (auto& b : buttons)
        {
            auto br = juce::Rectangle<float> (x, r.getY(), unit * b.w, r.getHeight());
            x += unit * b.w + gap;
            if (juce::String (b.action).isEmpty())
            {
                const double bpm = editor != nullptr ? editor->currentBpm (deck) : 0.0;
                chip (g, br, bpm > 0 ? juce::String (bpm, 2) : juce::String ("BPM"), true, Theme::warn.withAlpha (0.8f));
                regions.push_back ({ br, "setbpm", 4 });
                continue;
            }
            chip (g, br, b.label, false, Theme::warn);
            regions.push_back ({ br, p + b.action, 0 });
        }
    }
    else
    // --- Hot cue pads ------------------------------------------------------------
    {
        auto r = padsRow;
        const float w = (r.getWidth() - 7 * 5.0f) / 8.0f;
        for (int i = 0; i < 8; ++i)
        {
            auto pad = juce::Rectangle<float> (r.getX() + i * (w + 5.0f), r.getY(), w, r.getHeight());
            const bool set = st.hotStart[(size_t) i].load() >= 0.0;
            const auto c = juce::Colour (st.hotColour[(size_t) i].load());
            if (set)
            {
                // a 2 px outline in the cue's colour, a 2 px black line inside it, then the colour
                g.setColour (c.brighter (0.3f));
                g.fillRect (pad);
                g.setColour (juce::Colours::black);
                g.fillRect (pad.reduced (2.0f));
                g.setColour (c.withAlpha (0.9f));
                g.fillRect (pad.reduced (4.0f));
            }
            else
            {
                g.setColour (Theme::panelHi);
                g.fillRect (pad);
                g.setColour (Theme::line);
                g.drawRect (pad.reduced (0.5f), 1.0f);
            }
            g.setColour (set ? juce::Colours::black : Theme::textFaint);
            g.setFont (Theme::font (12.0f, true));
            auto label = juce::String::charToString ((juce::juce_wchar) ('A' + i));
            if (set && st.hotEnd[(size_t) i].load() > st.hotStart[(size_t) i].load())
                drawLoopIcon (g, pad.removeFromLeft (pad.getHeight()).reduced (6.0f), juce::Colours::black, 1.4f);   // hot loop
            if (set && editor != nullptr)
                if (auto name = editor->cueName (deck, true, i); name.isNotEmpty()) label << "  " << name;
            g.drawText (label, pad.reduced (4.0f, 0.0f), juce::Justification::centred, true);
            regions.push_back ({ pad, "d" + juce::String (deck + 1) + ".hotcue." + juce::String (i + 1), 3 });
        }
    }

    // --- Jump row: beat jumps | loop | previous / next marker | notes --------------------------
    auto triButton = [&g] (juce::Rectangle<float> b, bool left, juce::Colour c, bool held)
    {
        // shaped like the beat jump buttons: an outlined triangle, the shape gives the direction
        auto t = b.reduced (2.0f, 1.0f);
        juce::Path tri;
        if (left) tri.addTriangle (t.getRight(), t.getY(), t.getRight(), t.getBottom(), t.getX(), t.getCentreY());
        else      tri.addTriangle (t.getX(), t.getY(), t.getX(), t.getBottom(), t.getRight(), t.getCentreY());
        g.setColour (c.withAlpha (held ? 0.7f : 0.28f));
        g.fillPath (tri);
        g.setColour (c);
        g.strokePath (tri, juce::PathStrokeType (1.2f));
    };
    {
        auto r = rowJump;
        const auto pp = juce::String ("d") + juce::String (deck + 1) + ".";
        const auto p = pp + "beatjump.";
        psyched::paintLabel (g, "Jump", r.removeFromLeft (36.0f), juce::Justification::centredLeft);
        static const int slotIds[4] = { 1, 4, 8, 16 };   // the actions keep their first sizes as names (mappings stay put)
        // the jumps get what the loop, marker and a short notes box leave
        const float gw = juce::jlimit (70.0f, 110.0f, (r.getWidth() - (14.0f + 176.0f + 14.0f + 96.0f + 14.0f + 70.0f) - 3 * 8.0f) / 4.0f);
        for (int k = 0; k < 4; ++k)
        {
            auto grp = r.removeFromLeft (gw);
            if (k < 3) r.removeFromLeft (8.0f);
            auto back = grp.removeFromLeft (18.0f);
            auto fwd = grp.removeFromRight (18.0f);
            const auto slotCol = router.getJumpSlotColour (deck, k) != 0 ? juce::Colour (router.getJumpSlotColour (deck, k)) : Theme::sync;
            triButton (back, true, slotCol, false);
            triButton (fwd, false, slotCol, false);
            // the size in a box: click to change it, right-click for the box's colours (right-click an arrow: the
            // arrows' colour, which the pads they're mapped to follow)
            auto box = grp.reduced (2.0f, 0.0f);
            chip (g, box, jumpSizeText (router.getJumpSlotBeats (deck, k)), router.getJumpSlotColour (deck, k) != 0, slotCol);
            regions.push_back ({ back, p + "back." + juce::String (slotIds[k]), 0 });
            regions.push_back ({ fwd, p + "fwd." + juce::String (slotIds[k]), 0 });
            regions.push_back ({ box, "jumpslot." + juce::String (k), 11 });
        }

        // Loop: [<] halves the size (and a running loop), [size] sets / removes the loop, [>] doubles; IN, OUT, RELOOP / EXIT
        r.removeFromLeft (14.0f);
        paintSectionDivider (g, r.getX() - 7.0f, r);
        {
            const double lb = router.getLoopBeats (deck);
            const auto sizeText = lb >= 1.0 ? juce::String ((int) std::lround (lb)) : "1/" + juce::String ((int) std::lround (1.0 / lb));
            auto lessBtn = r.removeFromLeft (22.0f);
            auto sizeBtn = r.removeFromLeft (44.0f).reduced (1.0f, 0.0f);
            auto moreBtn = r.removeFromLeft (22.0f);
            chip (g, lessBtn, "<", false, Theme::accent);
            chip (g, sizeBtn, sizeText, st.loopActive.load(), Theme::accent);
            chip (g, moreBtn, ">", false, Theme::accent);
            regions.push_back ({ lessBtn, pp + "loopsize.halve", 0 });
            regions.push_back ({ sizeBtn, pp + "loop.toggle", 0 });
            regions.push_back ({ moreBtn, pp + "loopsize.double", 0 });
            r.removeFromLeft (4.0f);
            auto inBtn = r.removeFromLeft (26.0f);
            auto outBtn = r.removeFromLeft (32.0f).reduced (1.0f, 0.0f);
            auto reBtn = r.removeFromLeft (26.0f);
            const bool hasLoop = Deck::isLoopSet (st.loopInSec.load()) && st.loopOutSec.load() > st.loopInSec.load();
            chip (g, inBtn, "IN", Deck::isLoopSet (st.loopInSec.load()) && ! hasLoop, Theme::accent);
            chip (g, outBtn, "OUT", st.loopActive.load(), Theme::accent);
            chip (g, reBtn, "RE", hasLoop && st.loopActive.load(), Theme::accent);
            regions.push_back ({ inBtn, pp + "loop.in", 0 });
            regions.push_back ({ outBtn, pp + "loop.out", 0 });
            regions.push_back ({ reBtn, pp + "loop.reloop", 0 });
        }

        // previous / next marker (hot cues and locators), when stopped
        r.removeFromLeft (14.0f);
        paintSectionDivider (g, r.getX() - 7.0f, r);
        {
            const bool canCall = loaded && ! st.playing.load();
            const auto mc = canCall ? Theme::bad : Theme::textFaint;
            auto prev = r.removeFromLeft (22.0f);
            psyched::paintLabel (g, "Marker", r.removeFromLeft (52.0f), juce::Justification::centred, Theme::textDim, 10.5f);
            auto next = r.removeFromLeft (22.0f);
            triButton (prev, true, canCall ? arrowColour (pp + "callprev", mc) : mc, heldAction == pp + "callprev");
            triButton (next, false, canCall ? arrowColour (pp + "callnext", mc) : mc, heldAction == pp + "callnext");
            regions.push_back ({ prev, pp + "callprev", 0 });
            regions.push_back ({ next, pp + "callnext", 0 });
        }
        r.removeFromLeft (14.0f);
        paintSectionDivider (g, r.getX() - 7.0f, r);
        paintNotesBox (g, r);
    }

    // --- Transport + stems: CUE PLAY | track skip, search | stem control switch, resonance, stems -----------
    {
        auto r = rowControls;
        const auto p = juce::String ("d") + juce::String (deck + 1) + ".";
        auto vfit = [] (juce::Rectangle<float> b) { return b.withSizeKeepingCentre (b.getWidth(), juce::jmin (b.getHeight(), 24.0f)); };

        // CUE and PLAY: rectangles like the other buttons
        auto cue = r.removeFromLeft (58.0f).reduced (0.0f, 2.0f);
        const bool atCue = loaded && ! st.playing.load();
        chip (g, cue, "CUE", atCue, Theme::accent);
        regions.push_back ({ cue, p + "cue", 0 });

        r.removeFromLeft (6.0f);
        auto play = r.removeFromLeft (58.0f).reduced (0.0f, 2.0f);
        const bool playing = st.playing.load();
        {
            juce::Path icon;
            const auto c = play.getCentre();
            if (playing)
            {
                icon.addRectangle (c.x - 6.0f, c.y - 7.0f, 4.0f, 14.0f);
                icon.addRectangle (c.x + 2.0f, c.y - 7.0f, 4.0f, 14.0f);
            }
            else
                icon.addTriangle (c.x - 5.0f, c.y - 8.0f, c.x - 5.0f, c.y + 8.0f, c.x + 8.0f, c.y);
            iconChip (g, play, playing, Theme::good, [icon] (juce::Graphics& gg, juce::Colour ic) { gg.setColour (ic); gg.fillPath (icon); });
        }
        regions.push_back ({ play, p + "play", 0 });

        // track skip (previous / next track in the list), search (fast through the track while held)
        r.removeFromLeft (14.0f);
        paintSectionDivider (g, r.getX() - 7.0f, r);
        {
            auto icon = [this, &g] (juce::Rectangle<float> b, int dir, bool bar, bool lit, juce::Colour c)
            {
                auto t = b.reduced (b.getWidth() * 0.22f, b.getHeight() * 0.28f);
                const float w = t.getWidth() / (bar ? 2.6f : 2.0f);
                juce::Path pth;
                for (int k = 0; k < 2; ++k)
                {
                    const float x0 = dir > 0 ? t.getX() + k * w : t.getRight() - k * w;
                    pth.addTriangle (x0, t.getY(), x0, t.getBottom(), x0 + dir * w, t.getCentreY());
                }
                if (bar) pth.addRectangle (dir > 0 ? juce::Rectangle<float> (t.getRight() - 1.6f, t.getY(), 1.6f, t.getHeight())
                                                   : juce::Rectangle<float> (t.getX(), t.getY(), 1.6f, t.getHeight()));
                iconChip (g, b, lit, c, [pth] (juce::Graphics& gg, juce::Colour ic) { gg.setColour (ic); gg.fillPath (pth); });
            };
            // as tall as CUE and PLAY
            auto tPrev = r.removeFromLeft (30.0f).reduced (0.0f, 2.0f); r.removeFromLeft (2.0f);
            auto tNext = r.removeFromLeft (30.0f).reduced (0.0f, 2.0f); r.removeFromLeft (6.0f);
            auto sBack = r.removeFromLeft (30.0f).reduced (0.0f, 2.0f); r.removeFromLeft (2.0f);
            auto sFwd = r.removeFromLeft (30.0f).reduced (0.0f, 2.0f);
            icon (tPrev, -1, true, false, Theme::text);
            icon (tNext, 1, true, false, Theme::text);
            icon (sBack, -1, false, st.searchDir.load() < 0, Theme::sync);
            icon (sFwd, 1, false, st.searchDir.load() > 0, Theme::sync);
            regions.push_back ({ tPrev, p + "track.prev", 0 });
            regions.push_back ({ tNext, p + "track.next", 0 });
            regions.push_back ({ sBack, p + "search.back", 0 });
            regions.push_back ({ sFwd, p + "search.fwd", 0 });
        }

        // Stems: the VOLUME / FILTER switch for the mapped knobs, the filters' resonance knob, then each stem's volume over its filter
        r.removeFromLeft (14.0f);
        paintSectionDivider (g, r.getX() - 7.0f, r);
        {
            auto modeBtn = vfit (r.removeFromLeft (46.0f));
            const bool filt = router.isStemCtlFilterMode (deck);
            chip (g, modeBtn, filt ? "FILTER" : "VOLUME", filt, Theme::sync);
            regions.push_back ({ modeBtn, p + "stemctl.mode", 0 });
        }
        r.removeFromLeft (6.0f);
        resoArea = r.removeFromLeft (juce::jmin (34.0f, r.getHeight())).reduced (1.0f);
        {
            // greyed while the stem controls are on VOLUME (the resonance is the filters')
            juce::Graphics::ScopedSaveState ss (g);
            if (! router.isStemCtlFilterMode (deck)) g.setOpacity (0.35f);
            paintResonanceKnob (g, resoArea, st.stemResonance.load(),
                                router.isStemCtlFilterMode (deck) ? styledColour ("stemreso", Theme::sync) : Theme::textFaint);
        }
        regions.push_back ({ resoArea, p + "stem.resonance", 8 });
        r.removeFromLeft (6.0f);
        const bool ready = st.stemsReady.load();
        const float sw = (r.getWidth() - 3 * 6.0f) / 4.0f;
        for (int s = 0; s < 4; ++s)
        {
            auto b = juce::Rectangle<float> (r.getX() + s * (sw + 6.0f), r.getY() + 1.0f, sw, r.getHeight() - 2.0f);
            juce::Rectangle<float> bar, filterBar;
            paintStemControl (g, b, s, st.stemGain[(size_t) s].load(), st.stemFilter[(size_t) s].load(), ready, bar, filterBar,
                              router.isStemCtlFilterMode (deck) ? 1 : 2);
            regions.push_back ({ bar, p + "stem." + juce::String (s + 1) + ".mute", 2 });
            regions.push_back ({ filterBar, p + "stem." + juce::String (s + 1) + ".filter", 9 });
        }
    }

    chipLog = nullptr;
    const bool flashing = juce::Time::getMillisecondCounterHiRes() < flashUntil;
    // buttons with your own colours (right-click a button), and buttons being pressed (their PRESSED look)
    for (auto& rg : regions)
        if (rg.kind == 0 || rg.kind == 14 || rg.kind == 11)
        {
            auto* s = ButtonStyles::get().find (rg.action);
            const bool pressed = (flashing && rg.action == flashAction) || rg.action == heldAction;
            if (s == nullptr && ! pressed) continue;
            for (auto& c : chipsDrawn)
                if (c.r == rg.r)
                {
                    const int stt = pressed ? ButtonStyle::pressed : c.lit ? ButtonStyle::on : ButtonStyle::off;
                    paintChipState (g, c.r, c.text, c.colour, stt, s);
                    if (c.icon)
                        c.icon (g, s != nullptr && s->isSet (stt, ButtonStyle::text) ? s->get (stt, ButtonStyle::text)
                                                                                     : stt != ButtonStyle::off ? c.colour : psyched::Colours::chipInk);
                    break;
                }
        }
}

void DeckPanel::setBrake (double seconds, double beats)
{
    auto& dk = engine.deck (deck);
    // each mode keeps its own setting: the free time is remembered here while the brake is locked to beats
    if (beats <= 0.0) savedBrakeSeconds = seconds;
    else savedBrakeBeats = beats;
    dk.post (Deck::Cmd::vinylTime, seconds, 0);
    dk.post (Deck::Cmd::brakeBeats, beats);
    // turning the knob up from instant switches the brake on; all the way down, off
    const bool on = seconds > 0.0 || beats > 0.0;
    if (on != dk.state().brakeOn.load()) dk.post (Deck::Cmd::vinylBrakeSet, on ? 1.0 : 0.0, 0);
    if (onBrakeChanged) onBrakeChanged (deck, seconds, beats);
    repaint();
}

juce::String DeckPanel::jumpSizeText (double beats)
{
    if (beats < 1.0) return "1/" + juce::String ((int) std::lround (1.0 / beats)) + " BEAT";
    if (beats < 4.0 || std::fmod (beats, 4.0) != 0.0) return juce::String ((int) beats) + (beats == 1.0 ? " BEAT" : " BEATS");
    const int bars = (int) (beats / 4.0);
    return juce::String (bars) + (bars == 1 ? " BAR" : " BARS");
}

void DeckPanel::showJumpSlotMenu (int slot, juce::Rectangle<float> area, bool colour)
{
    const auto screen = localAreaToGlobal (area.toNearestInt());
    juce::Component::SafePointer<DeckPanel> safe (this);
    auto changed = [safe, slot] (double beats, juce::uint32 c)
    {
        if (safe == nullptr) return;
        safe->router.setJumpSlotBeats (safe->deck, slot, beats);
        safe->router.setJumpSlotColour (safe->deck, slot, c);
        if (safe->onJumpSlotChanged) safe->onJumpSlotChanged (safe->deck, slot, beats, c);
        safe->repaint();
    };
    const double beats = router.getJumpSlotBeats (deck, slot);
    const auto c = router.getJumpSlotColour (deck, slot);
    juce::PopupMenu m;
    if (! colour)
    {
        m.addSectionHeader ("Beat jump " + juce::String (slot + 1) + " - how far");
        const double sizes[] = { 0.125, 0.25, 0.5, 1, 2, 4, 8, 16, 32, 64, 128 };
        for (int i = 0; i < 11; ++i) m.addItem (1 + i, jumpSizeText (sizes[i]), true, std::abs (sizes[i] - beats) < 1.0e-6);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (screen),
                         [changed, c] (int r) { const double s[] = { 0.125, 0.25, 0.5, 1, 2, 4, 8, 16, 32, 64, 128 }; if (r >= 1 && r <= 11) changed (s[r - 1], c); });
        return;
    }
    m.addSectionHeader ("Beat jump " + juce::String (slot + 1) + " colour (and the pads it's mapped to)");
    m.addItem (200, "Default", true, c == 0);
    m.addSeparator();
    const auto current = c != 0 ? juce::Colour (c) : Theme::sync;
    addCueColourItems (m, 100, current);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (screen),
                     [changed, beats, screen, current] (int r)
    {
        if (r == 200) { changed (beats, 0); return; }
        handleCueColourMenu (r, 100, screen, current, [changed, beats] (juce::Colour col) { changed (beats, col.getARGB()); });
    });
}

void DeckPanel::showPadMenu (int pad, juce::Rectangle<float> area)
{
    const auto& st = engine.deck (deck).state();
    if (pad < 0 || pad >= 8 || st.hotStart[(size_t) pad].load() < 0.0) return;
    const auto current = juce::Colour (st.hotColour[(size_t) pad].load());
    juce::PopupMenu menu;
    menu.addSectionHeader ("Hot cue " + juce::String::charToString ((juce::juce_wchar) ('A' + pad)));
    addCueColourItems (menu, 100, current);
    menu.addSeparator();
    menu.addSubMenu ("Move to pad", moveToPadMenu (st, pad));
    menu.addItem (2, "Rename...");
    menu.addItem (1, "Delete   (shift + click)");
    const auto screen = localAreaToGlobal (area.toNearestInt());
    juce::Component::SafePointer<DeckPanel> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (screen),
                        [safe, pad, screen, current] (int result)
    {
        if (safe == nullptr) return;
        auto& d = safe->engine.deck (safe->deck);
        auto setColour = [safe, pad] (juce::Colour c) { if (safe != nullptr) safe->engine.deck (safe->deck).post (Deck::Cmd::hotCueColour, (double) c.getARGB(), pad); };
        if (result == 1) d.post (Deck::Cmd::hotCueDelete, 0.0, pad, true);
        else if (result == 2 && safe->onRenameCue)
            safe->onRenameCue (safe->deck, true, pad, safe->editor != nullptr ? safe->editor->cueName (safe->deck, true, pad) : juce::String());
        else if (result >= 400 && result < 408 && safe->editor != nullptr) safe->editor->moveHotCue (safe->deck, pad, result - 400);
        else if (handleCueColourMenu (result, 100, screen, current, setColour)) {}
    });
}

void DeckPanel::showDeckColourMenu (juce::Rectangle<float> area)
{
    const auto current = Theme::deckColour (deck);
    juce::PopupMenu menu;
    menu.addSectionHeader ("Deck " + juce::String (deck + 1) + " colour");
    menu.addItem (200, "Default (" + juce::String (deck == 0 ? "cyan" : "pink") + ")");
    menu.addSeparator();
    addCueColourItems (menu, 100, current);
    const auto screen = localAreaToGlobal (area.toNearestInt());
    juce::Component::SafePointer<DeckPanel> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (screen),
                        [safe, screen, current] (int result)
    {
        if (safe == nullptr || safe->onDeckColour == nullptr) return;
        auto set = [safe] (juce::Colour c) { if (safe != nullptr && safe->onDeckColour) safe->onDeckColour (safe->deck, c); };
        if (result == 200) set (safe->deck == 0 ? psyched::Colours::cyan : psyched::Colours::pink);
        else if (handleCueColourMenu (result, 100, screen, current, set)) {}
    });
}

void DeckPanel::paintVinylSpeedKnob (juce::Graphics& g, juce::Rectangle<float> area, const Deck::Published& st, juce::Colour c)
{
    // Like the XZ's VINYL SPEED ADJUST: a black knob with a pointer, tick lines round it (in beats mode, one for
    // each step), and the two slope icons either side - a sheer drop (instant) on the left, a slope (slow) on the right
    const double beats = st.brakeBeats.load();
    const float v = beats > 0.0 ? (float) (std::log2 (beats / 0.25) / 4.0) : (float) juce::jlimit (0.0, 1.0, st.brakeSeconds.load() / 3.0);
    auto iconL = area.removeFromLeft (8.0f), iconR = area.removeFromRight (8.0f);
    const float d = juce::jmin (area.getWidth(), area.getHeight());
    auto knob = area.withSizeKeepingCentre (d, d);
    const float a0 = -juce::MathConstants<float>::pi * 0.75f, a1 = juce::MathConstants<float>::pi * 0.75f;
    const auto kc = knob.getCentre();
    const float outer = d * 0.5f, kr = outer - 3.0f;
    const int ticks = beats > 0.0 ? 5 : 11;
    for (int k = 0; k < ticks; ++k)
    {
        const float a = a0 + (a1 - a0) * (float) k / (float) (ticks - 1);
        const bool reached = beats > 0.0 && k <= (int) std::lround (v * 4.0f);
        g.setColour (reached ? c : Theme::textDim);
        g.drawLine (kc.x + (kr + 0.5f) * std::sin (a), kc.y - (kr + 0.5f) * std::cos (a),
                    kc.x + outer * std::sin (a), kc.y - outer * std::cos (a), 1.0f);
    }
    g.setColour (juce::Colours::black);
    g.fillEllipse (knob.withSizeKeepingCentre (kr * 2.0f, kr * 2.0f));
    g.setColour (Theme::line);
    g.drawEllipse (knob.withSizeKeepingCentre (kr * 2.0f, kr * 2.0f), 1.0f);
    const float a = a0 + (a1 - a0) * juce::jlimit (0.0f, 1.0f, v);
    g.setColour (c);
    g.drawLine (kc.x, kc.y, kc.x + (kr - 0.5f) * std::sin (a), kc.y - (kr - 0.5f) * std::cos (a), 1.8f);

    // the icons, low down either side
    auto icon = [&] (juce::Rectangle<float> r, bool slope)
    {
        r = r.withSizeKeepingCentre (6.0f, 7.0f).withY (knob.getBottom() - 8.0f);
        juce::Path p;
        p.startNewSubPath (r.getX(), r.getY());
        if (slope) { p.lineTo (r.getX() + 1.0f, r.getY()); p.lineTo (r.getRight() - 1.0f, r.getBottom()); p.lineTo (r.getRight(), r.getBottom()); }
        else       { p.lineTo (r.getX() + 1.5f, r.getY()); p.lineTo (r.getX() + 1.5f, r.getBottom()); p.lineTo (r.getRight(), r.getBottom()); }
        g.setColour (Theme::textDim);
        g.strokePath (p, juce::PathStrokeType (1.0f));
    };
    icon (iconL, false);
    icon (iconR, true);
}

const DeckPanel::Region* DeckPanel::regionAt (juce::Point<float> p) const
{
    for (auto& r : regions)
        if (r.r.contains (p))
            return &r;
    return nullptr;
}

void DeckPanel::press (const juce::String& id, bool down)
{
    if (down)
    {
        // the button flashes as it's pressed
        flashAction = id;
        flashUntil = juce::Time::getMillisecondCounterHiRes() + 160.0;
        repaint();
    }
    ActionValue v;
    v.down = down;
    router.perform (id, v);
}

void DeckPanel::updateFold()
{
    const auto& st = engine.deck (deck).state();
    std::vector<std::pair<double, double>> sk, map;
    const bool on = editView && st.skipsOn.load() && track != nullptr;
    if (on)
    {
        for (int i = 0; i < juce::jmin (st.numSkips.load(), Deck::maxSkips); ++i)
            sk.push_back ({ st.skipFrom[(size_t) i].load(), st.skipTo[(size_t) i].load() });
        for (auto& s : track->playMap) map.push_back ({ s.start, s.end });
    }
    if (on == foldOnKey && sk == foldSkipKey && map == foldMapKey) return;
    foldOnKey = on; foldSkipKey = sk; foldMapKey = map;
    fold.set (map, sk, track != nullptr && track->audio != nullptr ? track->audio->lengthSeconds() : 1.0e6);
}

const NoteLocator* DeckPanel::noteShowing (double pos) const
{
    // A note shows from a little before playback reaches it until a set time after (or until the next note).
    if (track == nullptr) return nullptr;
    const NoteLocator* found = nullptr;
    for (auto& n : track->notes)
    {
        // each note's own timing; "0" = stays until the next note
        const bool beforeNext = &n == &track->notes.back() || pos < (&n + 1)->timeSec - (&n + 1)->leadSec;
        if (pos >= n.timeSec - n.leadSec && (n.showSec <= 0.0 ? beforeNext : pos <= n.timeSec + n.showSec)) found = &n;
    }
    return found;
}

void DeckPanel::paintNotesBox (juce::Graphics& g, juce::Rectangle<float> r)
{
    // The notes box: shows only note locators, as playback comes up to them
    if (r.getWidth() < 60.0f) return;
    const auto& st = engine.deck (deck).state();
    auto* n = noteShowing (st.positionSec.load());
    g.setColour (n != nullptr ? psyched::Colours::void_ : Theme::panel);
    g.fillRect (r);
    g.setColour (n != nullptr ? n->colour : Theme::line);
    g.drawRect (r, 1.0f);
    if (n == nullptr)
    {
        psyched::paintLabel (g, "NOTES", r.reduced (8.0f, 0.0f), juce::Justification::centredLeft, Theme::textFaint, 9.0f);
        return;
    }
    g.fillRect (r.removeFromLeft (4.0f));
    r.removeFromLeft (6.0f);
    const double until = n->timeSec - st.positionSec.load();
    g.setFont (psyched::Fonts::mono (9.5f, true));
    g.drawText (until > 0.05 ? "IN " + juce::String (until, 1) + "s" : juce::String ("NOTE"), r.removeFromLeft (52.0f), juce::Justification::centredLeft);
    g.setColour (Theme::text);
    g.setFont (Theme::font (13.0f, true));
    g.drawText (n->text, r.reduced (2.0f, 0.0f), juce::Justification::centredLeft, true);
}

void DeckPanel::setStemMode (int stem, int mode)
{
    engine.deck (deck).post (Deck::Cmd::stemMode, (double) mode, stem);
    if (onStemModeChanged) onStemModeChanged (deck, stem, mode);
}

void DeckPanel::showStemModeMenu (int stem, juce::Rectangle<float> area)
{
    const auto& st = engine.deck (deck).state();
    const int cur = stem >= 0 ? st.stemMode[(size_t) stem].load() : -1;
    juce::PopupMenu m;
    const char* labels[] = { "VOL - left of centre turns it down", "FILTER - left of centre low-pass, right high-pass" };
    if (stem >= 0)
    {
        m.addSectionHeader (juce::String (stemName (stem)) + " control");
        for (int k = 0; k < 2; ++k) m.addItem (1 + k, labels[k], true, cur == k);
        m.addSeparator();
    }
    m.addSectionHeader ("All four stems on this deck");
    for (int k = 0; k < 2; ++k) m.addItem (11 + k, labels[k]);
    juce::Component::SafePointer<DeckPanel> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (localAreaToGlobal (area.toNearestInt())),
                     [safe, stem] (int r)
    {
        if (safe == nullptr || r == 0) return;
        if (r >= 11) safe->setStemMode (-1, r - 11);
        else safe->setStemMode (stem, r - 1);
    });
}

void DeckPanel::showEditVersionMenu (juce::Rectangle<float> area)
{
    if (editor == nullptr || ! editor->hasTrack (deck)) return;
    const auto names = editor->editVersionNames (deck);
    const auto active = editor->activeEdit (deck);
    juce::PopupMenu m;
    m.addSectionHeader ("Edit version - what plays");
    for (int i = 0; i < (int) names.size(); ++i)
        m.addItem (10 + i, names[(size_t) i], true, names[(size_t) i] == active);
    if (names.empty()) m.addItem (-1, "(none saved yet - make them on PREP)", false);
    m.addSeparator();
    m.addItem (1, "Original (the track as recorded)", true, active.isEmpty() && ! editor->hasEdits (deck));
    juce::Component::SafePointer<DeckPanel> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withTargetScreenArea (localAreaToGlobal (area.toNearestInt())),
                     [safe] (int r)
    {
        if (safe == nullptr || safe->editor == nullptr || r == 0) return;
        if (r == 1) safe->editor->applyNoEdits (safe->deck);
        else if (r >= 10) safe->editor->applyEditVersion (safe->deck, r - 10);
    });
}

bool DeckPanel::onOverviewEdge (juce::Point<float> p) const
{
    return p.y >= rowOverview.getBottom() + 1.0f && p.y <= rowOverview.getBottom() + 8.0f && p.x >= rowOverview.getX() && p.x <= rowOverview.getRight();
}

void DeckPanel::mouseMove (const juce::MouseEvent& e)
{
    setMouseCursor (onOverviewEdge (e.position) ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
}

void DeckPanel::mouseDown (const juce::MouseEvent& e)
{
    if (onOverviewEdge (e.position) && ! e.mods.isPopupMenu())
    {
        overviewDrag = true;
        overviewDragStart = rowOverview.getHeight() - gridStripH - 1.0f;
        return;
    }
    auto* r = regionAt (e.position);
    if (r == nullptr) return;
    if ((r->kind == 2 || r->kind == 9) && e.mods.isPopupMenu()) return;
    if (e.mods.isPopupMenu())
    {
        const auto screen = localAreaToGlobal (r->r.toNearestInt());
        // a beat jump arrow: the arrows' colour (and the pads they're mapped to)
        if (const int slot = ActionRouter::jumpSlotOf (r->action); slot >= 0 && r->kind == 0) { showJumpSlotMenu (slot, r->r, true); return; }
        if (r->kind == 12) { showDialColourMenu (this, screen, "scrub", Theme::sync, "Scrub dial colour"); return; }
        if (r->kind == 8)  { showDialColourMenu (this, screen, "stemreso", Theme::sync, "Resonance dial colour"); return; }
        if (r->kind == 7)  { showDialColourMenu (this, screen, "overviewgrid", Theme::sync, "Grid button colour"); return; }
        // the marker arrows (shapes, not boxes): their colours
        if (r->action.endsWith (".callprev") || r->action.endsWith (".callnext"))
        {
            ButtonStyleEditor::show (screen, r->action, r->action.endsWith ("prev") ? "Previous marker" : "Next marker", Theme::bad);
            return;
        }
        // right-click a button: its own colours
        if (r->kind == 0 || r->kind == 14 || r->kind == 11)
            for (auto& c : chipsDrawn)
                if (c.r == r->r)
                {
                    juce::String name = c.text.removeCharacters (juce::String::charToString (keepCase));
                    if (name.isEmpty()) if (auto* a = findAction (r->action)) name = a->label;
                    ButtonStyleEditor::show (screen, r->action, name, c.colour);
                    return;
                }
    }
    if (r->kind == 8)
    {
        // resonance knob: drag up / down, double-click back to the start value
        ActionValue av;
        if (e.getNumberOfClicks() >= 2) { av.value = 0.25; router.perform (r->action, av); return; }
        resoDrag = true;
        resoStart = engine.deck (deck).state().stemResonance.load();
        return;
    }
    if (r->kind == 9)
    {
        // filter bar: click / drag sets it, double-click opens it
        const int s = r->action.fromFirstOccurrenceOf ("stem.", false, false).getIntValue() - 1;
        ActionValue av;
        av.value = e.getNumberOfClicks() >= 2 ? 0.5 : stemFilterAt (r->r, e.position.x);
        router.perform (r->action, av);
        dragFilter = s;
        return;
    }
    if (r->kind == 2 && e.getNumberOfClicks() >= 2)
    {
        // double-click a stem: back to the centre (untouched); the first click's mute is undone
        const auto stemId = "d" + juce::String (deck + 1) + ".stem." + juce::String (r->action.fromFirstOccurrenceOf ("stem.", false, false).getIntValue());
        press (stemId + ".mute", true);
        ActionValue av;
        av.value = 0.5;
        router.perform ("d" + juce::String (deck + 1) + ".stem." + juce::String (r->action.fromFirstOccurrenceOf ("stem.", false, false).getIntValue()) + ".volume", av);
        return;
    }
    if (r->kind == 7)
    {
        if (onOverviewGridToggled) onOverviewGridToggled();
        return;
    }
    if (r->action.endsWith (".grid.more"))
    {
        auto* ed = editor;
        const int dk = deck;
        showGridMoreMenu (localAreaToGlobal (r->r.toNearestInt()), [ed, dk] (const juce::String& a) { if (ed != nullptr) ed->gridAction (dk, a); },
                          ed == nullptr || ed->cuesFollowGrid);
        return;
    }
    if (r->kind == 13)
    {
        // vinyl speed knob: drag up / down; double-click = instant
        const auto& st = engine.deck (deck).state();
        if (e.getNumberOfClicks() >= 2) { setBrake (0.0, 0.0); return; }
        brakeDrag = true;
        brakeDragStart = st.brakeBeats.load() > 0.0 ? std::log2 (st.brakeBeats.load() / 0.25) / 4.0 : st.brakeSeconds.load() / 3.0;
        return;
    }
    if (r->kind == 14)
    {
        // lock the stop to beats (or back to seconds)
        const auto& st = engine.deck (deck).state();
        // (each mode keeps its own setting: beats and free time are separate)
        if (savedBrakeSeconds < 0.0) savedBrakeSeconds = st.brakeSeconds.load();
        if (st.brakeBeats.load() > 0.0) { savedBrakeBeats = st.brakeBeats.load(); setBrake (savedBrakeSeconds, 0.0); }
        else setBrake (savedBrakeSeconds, savedBrakeBeats);
        return;
    }
    if (r->kind == 12)
    {
        scrubDrag = true;
        scrubLastX = e.position.x;
        repaint();
        return;
    }
    if (r->kind == 11)
    {
        showJumpSlotMenu (r->action.getTrailingIntValue(), r->r, false);
        return;
    }
    if (r->kind == 10)
    {
        const auto& st = engine.deck (deck).state();
        const bool b = st.brakeOn.load(), s2 = st.startOn.load();
        juce::PopupMenu m;
        m.addSectionHeader ("Vinyl speed - deck " + juce::String (deck + 1));
        m.addItem (1, "Instant start, braked stop", true, ! s2 && b);
        m.addItem (2, "Braked start, instant stop", true, s2 && ! b);
        m.addItem (3, "Both braked", true, s2 && b);
        m.addItem (4, "Both instant", true, ! s2 && ! b);
        m.addSeparator();
        m.addItem (5, "Times... (Settings > VINYL)");
        const auto area = r->r;
        m.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (area.toNearestInt())), [this] (int res)
        {
            if (res == 5) { if (onOpenSettings) onOpenSettings(); return; }
            if (res < 1 || res > 4) return;
            auto& dk = engine.deck (deck);
            dk.post (Deck::Cmd::vinylBrakeSet, (res == 1 || res == 3) ? 1.0 : 0.0, 0);
            dk.post (Deck::Cmd::vinylBrakeSet, (res == 2 || res == 3) ? 1.0 : 0.0, 1);
        });
        return;
    }
    if (e.mods.isPopupMenu() && r->kind != 3) return;

    if (r->kind == 1)
    {
        const double f = juce::jlimit (0.0, 1.0, (double) ((e.position.x - r->r.getX()) / r->r.getWidth()));
        if (fold.isEmpty()) engine.deck (deck).post (Deck::Cmd::seekFraction, f);
        else
        {
            const auto& st = engine.deck (deck).state();
            engine.deck (deck).post (Deck::Cmd::seekSeconds, fold.toSource (f * fold.displayLength (st.lengthSec.load())));
        }
        return;
    }
    if (r->action.endsWith (".editview"))
    {
        if (onEditViewToggled) onEditViewToggled (deck);
        return;
    }
    if (r->action.endsWith (".editver"))
    {
        showEditVersionMenu (r->r);
        return;
    }
    if (r->kind == 2)
    {
        dragStem = r->action.fromFirstOccurrenceOf ("stem.", false, false).getIntValue() - 1;
        return;
    }
    if (r->kind == 4)
    {
        if (onSetBpm) onSetBpm (deck);
        return;
    }
    if (r->kind == 5)
    {
        showDeckColourMenu (r->r);
        return;
    }
    if (r->kind == 6)
    {
        if (e.getNumberOfClicks() >= 2)
        {
            engine.deck (deck).post (Deck::Cmd::tempoReset);
            tempoDrag = false;
            return;
        }
        const auto& st = engine.deck (deck).state();
        tempoDrag = true;
        tempoDragStart = st.tempoRatio.load();
        return;
    }
    if (r->action.endsWith ("grid.mode"))
    {
        toggleGridMode();
        return;
    }
    if (r->kind == 3 && e.mods.isPopupMenu())
    {
        showPadMenu (r->action.fromLastOccurrenceOf (".", false, false).getIntValue() - 1, r->r);
        return;
    }

    auto action = r->action;
    if (e.mods.isShiftDown() && action.contains (".hotcue."))
        action += ".delete";
    heldAction = action;
    press (action, true);
}

void DeckPanel::mouseDrag (const juce::MouseEvent& e)
{
    if (overviewDrag)
    {
        overviewHeightPref = juce::jlimit (22.0f, 300.0f, overviewDragStart + (float) e.getDistanceFromDragStartY());
        if (onOverviewHeightChanged) onOverviewHeightChanged (overviewHeightPref, false);
        return;
    }
    if (tempoDrag)
    {
        // Up = faster, down = slower: 0.01 % per pixel (shift for 0.002 %), within the pitch range
        const auto& st = engine.deck (deck).state();
        const double perPx = e.mods.isShiftDown() ? 0.00002 : 0.0001;
        const double ratio = tempoDragStart - e.getDistanceFromDragStartY() * perPx;
        const double range = juce::jmax (0.01, st.pitchRange.load());
        engine.deck (deck).post (Deck::Cmd::setPitchFader, juce::jlimit (-1.0, 1.0, (ratio - 1.0) / range));
        return;
    }
    if (brakeDrag)
    {
        const auto& st = engine.deck (deck).state();
        const double v = juce::jlimit (0.0, 1.0, brakeDragStart - e.getDistanceFromDragStartY() / 120.0);
        if (savedBrakeSeconds < 0.0) savedBrakeSeconds = st.brakeSeconds.load();
        if (st.brakeBeats.load() > 0.0)
            setBrake (savedBrakeSeconds, 0.25 * std::pow (2.0, std::round (v * 4.0)));   // 1/4 beat .. 1 bar (4 beats)
        else
            setBrake (std::round (v * 30.0) / 10.0, 0.0);   // 0 - 3 s in 0.1 s
        return;
    }
    if (scrubDrag)
    {
        const float dx = e.position.x - scrubLastX;
        if (std::abs (dx) >= 3.0f)
        {
            ActionValue av;
            av.delta = dx / 3.0f;
            scrubLastX = e.position.x;
            router.perform ("d" + juce::String (deck + 1) + ".scrub", av);
        }
        return;
    }
    if (resoDrag)
    {
        ActionValue av;
        av.value = juce::jlimit (0.0, 1.0, (double) resoStart - e.getDistanceFromDragStartY() / 120.0);
        router.perform ("d" + juce::String (deck + 1) + ".stem.resonance", av);
        return;
    }
    if (dragFilter >= 0)
    {
        for (auto& r : regions)
            if (r.kind == 9 && r.action.contains ("stem." + juce::String (dragFilter + 1) + "."))
            {
                ActionValue av;
                av.value = stemFilterAt (r.r, e.position.x);
                router.perform (r.action, av);
            }
        return;
    }
    if (dragStem >= 0 && e.getDistanceFromDragStart() > 3)
    {
        for (auto& r : regions)
            if (r.kind == 2 && r.action.contains ("stem." + juce::String (dragStem + 1) + "."))
            {
                const double v = stemVolumeAt (r.r, e.position.x);
            {
                ActionValue av;
                av.value = v;
                router.perform ("d" + juce::String (deck + 1) + ".stem." + juce::String (dragStem + 1) + ".volume", av);
            }
            }
        return;
    }
    if (regionAt (e.getMouseDownPosition().toFloat()) != nullptr && regionAt (e.getMouseDownPosition().toFloat())->kind == 1)
        if (auto* r = regionAt (e.getMouseDownPosition().toFloat()))
            engine.deck (deck).post (Deck::Cmd::seekFraction, juce::jlimit (0.0f, 1.0f, (e.position.x - r->r.getX()) / r->r.getWidth()));
}

void DeckPanel::mouseUp (const juce::MouseEvent& e)
{
    if (overviewDrag)
    {
        overviewDrag = false;
        if (onOverviewHeightChanged) onOverviewHeightChanged (overviewHeightPref, true);
        return;
    }
    tempoDrag = false;
    resoDrag = false;
    brakeDrag = false;
    if (scrubDrag) { scrubDrag = false; repaint(); }
    dragFilter = -1;
    if (dragStem >= 0)
    {
        if (e.getDistanceFromDragStart() <= 3)
            press ("d" + juce::String (deck + 1) + ".stem." + juce::String (dragStem + 1) + ".mute", true);
        dragStem = -1;
        return;
    }
    if (heldAction.isNotEmpty())
    {
        press (heldAction, false);
        heldAction = {};
    }
}

} // namespace orbit
