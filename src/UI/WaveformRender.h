#pragma once
#include "../Audio/WaveformData.h"
#include "../Audio/TimeFold.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <map>
#include "../Library/TrackInfo.h"



namespace orbit
{

/** How phrases show (Settings > WAVEFORMS), any mix of the three: bars along the bottom (as before), a faint tint
    behind the waveform, the waveform itself in its phrase's colour. */
struct PhraseView
{
    bool bars = true, tint = false, wave = false;
    static PhraseView& get() { static PhraseView v; return v; }
    int bits() const { return (bars ? 1 : 0) | (tint ? 2 : 0) | (wave ? 4 : 0); }
};

/** Each phrase's colour against the timeline as it plays (display seconds: the edited view moves and repeats them). */
struct PhraseTint
{
    std::vector<std::pair<double, juce::Colour>> starts;   // sorted; a colour runs to the next start
    double end = 0.0;
    juce::int64 hash = 0;

    juce::Colour at (double dispSec) const
    {
        if (starts.empty() || dispSec < starts.front().first || dispSec >= end) return {};
        auto it = std::upper_bound (starts.begin(), starts.end(), dispSec, [] (double v, const auto& p) { return v < p.first; });
        return std::prev (it)->second;
    }

    static std::shared_ptr<const PhraseTint> build (const std::vector<Phrase>& phrases, double sourceLength, const TimeFold* fold)
    {
        auto t = std::make_shared<PhraseTint>();
        if (phrases.empty()) return t;
        struct Sec { double a, b; juce::Colour c; };
        std::vector<Sec> secs;
        for (size_t i = 0; i < phrases.size(); ++i)
        {
            const auto& p = phrases[i];
            const double e = i + 1 < phrases.size() ? phrases[i + 1].startSec : (p.endSec > p.startSec ? p.endSec : sourceLength);
            if (e > p.startSec) secs.push_back ({ p.startSec, e, p.colour });
        }
        double endDisp = 0.0;
        if (fold == nullptr || fold->isEmpty())
        {
            for (auto& s : secs) { t->starts.push_back ({ s.a, s.c }); t->starts.push_back ({ s.b, juce::Colour() }); endDisp = juce::jmax (endDisp, s.b); }
        }
        else
            for (auto& piece : fold->pieces)
                for (auto& s : secs)
                {
                    const double a = juce::jmax (s.a, piece.src0), b = juce::jmin (s.b, piece.src1);
                    if (b <= a) continue;
                    t->starts.push_back ({ piece.disp0 + (a - piece.src0), s.c });
                    t->starts.push_back ({ piece.disp0 + (b - piece.src0), juce::Colour() });
                    endDisp = juce::jmax (endDisp, piece.disp0 + (b - piece.src0));
                }
        // starts and gaps sorted; at a tie the new phrase's colour wins over the previous one's end
        std::stable_sort (t->starts.begin(), t->starts.end(), [] (const auto& x, const auto& y)
                          { return x.first < y.first || (x.first == y.first && x.second.isTransparent() && ! y.second.isTransparent()); });
        t->end = endDisp;
        juce::int64 h = 1469598103934665603ll;
        for (auto& [s, c] : t->starts) { h ^= (juce::int64) std::llround (s * 1000.0) * 31 + (juce::int64) c.getARGB(); h *= 1099511628211ll; }
        t->hash = h;
        return t;
    }

    /** The tint behind a waveform: each phrase's stretch filled faintly in its colour. xOfDisp: display seconds -> x. */
    template <typename XOf>
    void paintBackground (juce::Graphics& g, juce::Rectangle<float> area, XOf xOfDisp, float alpha = 0.2f) const
    {
        for (size_t i = 0; i < starts.size(); ++i)
        {
            if (starts[i].second.isTransparent()) continue;
            const double e = i + 1 < starts.size() ? starts[i + 1].first : end;
            const float x0 = juce::jmax (area.getX(), xOfDisp (starts[i].first)), x1 = juce::jmin (area.getRight(), xOfDisp (e));
            if (x1 <= x0) continue;
            g.setColour (starts[i].second.withAlpha (alpha));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (x0, area.getY(), x1, area.getBottom()));
        }
    }
};


/** How a waveform strip is drawn. */
struct StripOptions
{
    enum Shape { full = 0, halfUp = 1, halfDown = 2 };
    int shape = full;
    bool overview = false;
    juce::Colour tint;                          // set: single-colour waveform in this colour
    const WaveformDetail* detail = nullptr;     // fine detail used when zoomed in
    const TimeFold* fold = nullptr;             // skipped sections folded out (entries are then display entries)
    double entriesPerSecond = 150.0;            // of the data being drawn (needed for the fold)
    float hollow = 0.0f;                        // stems: this much of each column hidden from the centre out (high-pass)
    bool outline = false;                       // stems: just the edge of the waveform (turned fully down)
    std::shared_ptr<const PhraseTint> phraseTint;   // set: each column in its phrase's colour (columns outside phrases as usual)
};

/** Renders waveform columns straight into pixels (software image), rekordbox style. */
juce::Image renderWaveformStrip (const WaveformData& w, double firstEntry, double entriesPerPixel,
                                 int width, int height, const StripOptions& options);

/** Renders one stem's waveform in a single colour (columns beyond `validEntries` are left empty). */
juce::Image renderStemStrip (const StemWaveform& w, int stem, juce::Colour colour, int validEntries,
                             double firstEntry, double entriesPerPixel, int width, int height, const StripOptions& options);

/** Caches pre-rendered tiles of a scrolling waveform so each frame is just a couple of image blits. */
class WaveformTileCache
{
public:
    static constexpr int tileWidth = 512;
    using Renderer = std::function<juce::Image (double firstEntry, double entriesPerPixel, int width, int height)>;

    /** Returns true if the cache had to be cleared (new waveform, zoom, size, style or fold). */
    bool configure (const void* key, juce::int64 styleKey, double entriesPerSecond, double lengthSeconds,
                    double pixelsPerSecond, int height, float pixelScale, Renderer renderer);

    /** For data that grows (stems being separated): tiles drawn before their data existed get redrawn. */
    void setValidEntries (int n) { validEntries = n; }

    /** Draws the waveform so that time `centreTime` lands at x = `playheadX` within `area`. */
    void draw (juce::Graphics& g, juce::Rectangle<int> area, double centreTime, float playheadX, float opacity = 1.0f);

private:
    struct Tile { juce::Image image; int validAtRender = 0; juce::uint32 lastUsed = 0; };
    const juce::Image& tile (int index);

    const void* key = nullptr;
    juce::int64 style = -1;
    double eps = 150.0, length = 0.0, pps = 0.0;
    int h = 0;
    float scale = 1.0f;
    int validEntries = std::numeric_limits<int>::max();
    Renderer render;
    std::map<int, Tile> tiles;
    juce::uint32 useCounter = 0;
};

/** Smooths the deck position between audio callbacks so scrolling looks fluid. */
struct PositionSmoother
{
    double shown = 0.0, lastRaw = -1.0, lastTime = 0.0;

    double update (double raw, bool playing, double rate, double nowSec)
    {
        const double dt = lastTime > 0.0 ? juce::jlimit (0.0, 0.1, nowSec - lastTime) : 0.0;
        lastTime = nowSec;
        if (! playing || lastRaw < 0.0)
        {
            shown = raw;
        }
        else
        {
            double predicted = shown + dt * rate;
            const double err = raw - predicted;
            if (std::abs (err) > 0.2) predicted = raw;  // a jump
            else predicted += err * 0.12;               // gently follow the audio clock
            shown = predicted;
        }
        lastRaw = raw;
        return shown;
    }
};

} // namespace orbit
