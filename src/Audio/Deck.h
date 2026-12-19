#pragma once
#include "TrackAudio.h"
#include "BeatGrid.h"
#include "WaveformData.h"
#include <atomic>
#include <memory>

namespace orbit
{

/** Everything about a track that a deck needs, bundled so it can be swapped in one go. */
struct LoadedTrack : public juce::ReferenceCountedObject
{
    using Ptr = juce::ReferenceCountedObjectPtr<LoadedTrack>;

    TrackInfo info;
    TrackAudio::Ptr audio;
    BeatGrid grid;
    std::vector<CuePoint> memoryCues;
    std::array<CuePoint, 8> hotCues {};
    std::array<bool, 8> hotCueSet {};
    WaveformData::Ptr waveform;          // 3-band (rekordbox analysis, or our own)
    WaveformDetail::Ptr detail;          // fine detail for zooming in
    AnlzWaveforms anlzWave;              // raw rekordbox waveforms, to draw in any style
    int serial = 0;

    // memoryCues / hotCues above hold the locators and hot cues as loaded (Centrifuge's own edits if any,
    // otherwise rekordbox's). Skips are Centrifuge-only. The deck holds the live, editable copies.
    std::vector<std::pair<double, double>> skips;
    std::vector<Phrase> phrases;         // shown under the waveform (rekordbox's analysis, or your own edit)
    std::vector<StemLocator> stemLocs;   // stem locators, sorted (fade lengths worked out from the grid)
    std::vector<NoteLocator> notes;      // note locators, sorted
    std::vector<double> arrangement;     // section rearrange: phrase starts in play order (empty = as the track goes)
    /** The order the track plays in (phrase repeats / rearrange). Empty = straight through. */
    std::vector<PlaySegment> playMap;
    juce::String cueKey;                 // identifies the track in Centrifuge's cue store
    double cueShift = 0.0;               // MP3 offset applied to all cue times (removed again when saving)

    /** The track's waveform in the requested style (message thread; cached). */
    WaveformData::Ptr waveformInStyle (WaveformData::Style s)
    {
        if (s == WaveformData::Style::threeBand || waveform == nullptr) return waveform;
        auto& slot = styled[(size_t) s];
        if (slot == nullptr)
        {
            if (anlzWave.numDetailEntries() > 0) slot = WaveformData::fromAnlz (anlzWave, s);
            if ((slot == nullptr || slot->style != s) && waveform->style == WaveformData::Style::threeBand)
                slot = WaveformData::deriveFrom3Band (*waveform, s);
            if (slot == nullptr) slot = waveform;
        }
        return slot;
    }
    std::array<WaveformData::Ptr, 3> styled;

    /** For single-colour drawing: the 3-band analysis when there is one (the colour is shaded by each band up the
        waveform, bass darkest), otherwise the single-colour data. */
    WaveformData::Ptr waveformForSingleColour()
    {
        if (waveform != nullptr && waveform->style == WaveformData::Style::threeBand) return waveform;
        return waveformInStyle (WaveformData::Style::blue);
    }
};

/** One playback deck. All `process` work happens on the audio thread; controls arrive through a
    lock-free command queue so MIDI and UI never block audio. */
class Deck
{
public:
    static constexpr double noLoop = -1.0e9;
    /** A loop point that's set (loop points may be negative: a loop can start before the audio does). */
    static bool isLoopSet (double v) noexcept { return v > -1.0e8; }

public:
    static constexpr double secondsPerRevolution = 60.0 / (100.0 / 3.0); // 33 1/3 rpm
    explicit Deck (int index);
    ~Deck();

    int getIndex() const noexcept { return index; }

    //==========================================================================
    // Commands (any thread)
    enum class Cmd
    {
        load, attachStems, play, pause, playToggle, cue, hotCue, hotCueDelete, memoryCuePrev, memoryCueNext,
        setPitchFader, setPitchRange, pitchBend, tempoReset,
        jogTouch, jogTurn, setVinylMode,
        loopIn, loopOut, reloopExit, beatLoop, loopHalve, loopDouble, loopOff,
        beatJump, syncToggle, syncSet, masterSet, keyLockToggle, keyLockSet, quantizeToggle, seekFraction, seekSeconds,
        stemGain, stemMuteToggle, stemSolo, stemReset, eject, shift, keyShiftBy, keyShiftSet,
        quantizeSet, hotCueColour, hotLoopScale,
        locatorAdd, locatorDelete, locatorDeleteNearest, locatorColour,
        skipIn, skipOut, skipSet, skipAdd, skipDelete, skipDeleteNearest, skipsToggle, skipsSet,
        locatorLoopMode,  // index = locator, value = mode (0 normal, 1 active, 2 cycle), value2 = cycles
        locatorLoopScale, // index = loop locator, value = 0.5 halves / 2 doubles its length (in beats with a grid)
        locatorLoopAdd,   // value = start, value2 = end: a loop locator (orange)
        swapTrackData,  // same audio, new grid / cues (ptr = LoadedTrack*); playback carries on
        stemMode,       // index = stem (-1 = all four), value = 0 VOL, 1 FILTER (the bipolar control: left low-pass, right high-pass)
        vinylTime,      // index 0 brake, 1 start, 2 release after a scratch: value = seconds (0 = instant)
        vinylBrakeSet,  // index 0 brake (stop), 1 start: value 1 on / 0 off
        throwSet,       // backspin / throw: value = speed needed to count as a throw (0 = off)
        slipToggle, slipSet,
        gainSet,        // value = gain (1 = unity), for auto gain
        stemFilter,     // index = stem, value 0..1: left of 0.5 closes a low-pass, right a high-pass (0.5 = open)
        stemResonance,  // value 0..1: how much the stem filters ring
        reverse,        // momentary: down = plays backwards, up = forwards again
        search,         // value -1 / +1 while a search button is held (fast through the track), 0 = let go
        scrub,          // value = encoder clicks: moves through the track like the platter, audibly
        brakeBeats,     // value = beats the brake takes to stop (0 = its time in seconds instead)
        scrubHold       // down: holds the track like a hand on the platter (any mode); up: lets it go
    };

    static constexpr int maxLocators = 32;
    static constexpr int maxSkips = 16;

    struct Command
    {
        Cmd cmd;
        double value = 0.0;   // generic numeric argument
        int index = 0;        // hot cue / stem index, etc.
        bool down = true;     // button pressed (true) or released (false)
        void* ptr = nullptr;  // LoadedTrack* / StemAudio* (kept alive by ReleasePool)
        int serial = 0;
        double value2 = 0.0;  // second argument (e.g. skip end)
    };

    void post (const Command& c);
    void post (Cmd cmd, double value = 0.0, int idx = 0, bool down = true) { post (Command { cmd, value, idx, down, nullptr, 0, 0.0 }); }
    void post2 (Cmd cmd, double value, double value2) { post (Command { cmd, value, 0, true, nullptr, 0, value2 }); }

    //==========================================================================
    // Audio thread
    void prepare (double deviceSampleRate, int maxBlockSize);

    /** Applies queued commands. Called by the engine before process(). */
    void handleCommands();

    /** Renders `n` frames (overwrites the output). `syncRatio` > 0 forces the tempo (sync), and
        `phaseNudge` is a small rate correction to stay beat-aligned with the master. */
    void process (float* outL, float* outR, int n);

    // Sync support (audio thread only)
    bool wantsSync() const noexcept { return syncOn; }
    bool isPlayingNow() const noexcept { return playing || scratching; }
    double heardPositionSec() const noexcept;
    double currentBpm() const noexcept;        // effective BPM at the current position including tempo
    double baseBpmAtPosition() const noexcept; // track BPM at the current position (no tempo)
    double beatPositionNow() const noexcept;   // continuous beat number at heard position
    const BeatGrid* grid() const noexcept { return track != nullptr ? &track->grid : nullptr; }
    void setSyncTarget (double ratio, double phaseErrorBeats, bool snapPhase);
    void clearSyncTarget() noexcept { syncRatio = 0.0; }
    /** The tempo ratio without the momentary phase nudge: the synced ratio, or the deck's own tempo. */
    double cleanRatio() const noexcept { return (syncOn && syncRatio > 0.0) ? syncRatio : tempoRatio; }
    bool takeSyncSnapRequest() noexcept { const bool r = syncSnapRequested; syncSnapRequested = false; return r; }
    bool takeMasterRequest() noexcept { const bool r = masterRequested; masterRequested = false; return r; }
    void setIsMaster (bool m) noexcept { pub.master = m; }
    bool isMaster() const noexcept { return pub.master.load(); }
    /** Called when this deck takes over as master. If it was following another deck (synced), it holds the tempo
        it was playing and waits for the pitch slider to be moved up to it before the slider takes over - so the
        beat doesn't jump to wherever the (unused) slider happened to sit. */
    void onBecameMaster() noexcept
    {
        if (syncOn)
        {
            heldRatio = cleanRatio();   // exactly the master's tempo it was following (not the phase nudge on top)
            pitchPickup = true;
            syncOn = false;
            syncRatio = 0.0;
            phaseNudge = 0.0;
        }
    }
    bool hasTrack() const noexcept { return track != nullptr; }
    void setJogResolution (double ticksPerRev) noexcept { ticksPerRevolution = juce::jmax (16.0, ticksPerRev); }

    //==========================================================================
    // State published for the UI (read from any thread)
    struct Published
    {
        std::atomic<int> trackSerial { 0 };
        std::atomic<double> positionSec { 0.0 };
        std::atomic<double> lengthSec { 0.0 };
        std::atomic<double> tempoRatio { 1.0 };     // effective (pitch fader / sync)
        std::atomic<double> bpm { 0.0 };            // effective BPM
        std::atomic<double> pitchRange { 0.10 };
        std::atomic<double> cuePointSec { 0.0 };
        std::atomic<double> loopInSec { -1.0e9 }, loopOutSec { -1.0e9 };   // isLoopSet(): a loop can start before 0
        std::atomic<bool> loopActive { false };
        std::atomic<bool> playing { false }, keyLock { false }, sync { false }, master { false }, quantize { true };
        std::atomic<int> keyShift { 0 };          // semitones
        std::atomic<bool> pickup { false };         // holding tempo, waiting for the slider to catch up
        std::atomic<double> faderTargetPct { 0.0 }; // where the pitch slider currently points (for the catch-up readout)
        std::atomic<double> displayRatio { 1.0 };   // clean (un-nudged) tempo ratio, for scaling the waveform zoom to pitch
        std::atomic<bool> vinylMode { true }, jogTouched { false }, stemsReady { false };
        std::atomic<float> stemsProgress { 0.0f };   // 0..1 while separating
        std::array<std::atomic<double>, 8> hotStart, hotEnd;
        std::array<std::atomic<juce::uint32>, 8> hotColour;
        std::array<std::atomic<float>, 4> stemGain;
        std::atomic<float> peakL { 0.0f }, peakR { 0.0f };
        std::atomic<bool> endWarning { false };
        std::atomic<bool> slip { false }, slipping { false }, braking { false }, reversing { false };
        std::atomic<int> searchDir { 0 };
        std::atomic<double> brakeSeconds { 0.8 }, brakeBeats { 0.0 };
        std::atomic<bool> brakeOn { false }, startOn { false };
        std::atomic<double> slipSec { -1.0 };        // where the track would be without the slip action (-1 = none)
        std::atomic<float> gain { 1.0f };

        // Locators (memory cues) and skips
        std::atomic<int> numLocators { 0 }, numSkips { 0 };
        std::array<std::atomic<double>, maxLocators> locStart, locEnd;
        std::array<std::atomic<juce::uint32>, maxLocators> locColour;
        std::array<std::atomic<int>, maxLocators> locMode, locCycles;
        std::atomic<int> autoLoopLocator { -1 };   // locator whose active / cycle loop is running (-1 = none)
        std::atomic<int> cyclesLeft { 0 };         // passes left in a running cycle loop (counting this one)
        std::array<std::atomic<double>, maxSkips> skipFrom, skipTo;
        std::atomic<bool> skipsOn { true };          // edits on: skips, phrase order / repeats, stem locators
        std::atomic<double> skipPendingFrom { -1.0 };
        std::atomic<int> playSegment { -1 };          // which stretch of the play map is playing (-1 = none)
        std::array<std::atomic<float>, 4> stemAuto;   // stem locators' gain on each stem (1 = untouched)
        std::array<std::atomic<int>, 4> stemMode;     // (no longer used: every stem has a volume and a filter control)
        std::array<std::atomic<float>, 4> stemFilter; // each stem's filter control (0.5 = open)
        std::atomic<float> stemResonance { 0.25f };
        /** Counts edits to hot cues, locators and skips (so the app knows to save them). */
        std::atomic<int> cueEdits { 0 };
        /** Increases when the track's grid / cue data is swapped (e.g. switching rekordbox / Centrifuge version). */
        std::atomic<int> trackDataVersion { 0 };

        Published()
        {
            for (auto& v : locStart) v = -1.0;
            for (auto& v : locEnd) v = -1.0;
            for (auto& v : locColour) v = 0;
            for (auto& v : locMode) v = 0;
            for (auto& v : locCycles) v = 4;
            for (auto& v : skipFrom) v = -1.0;
            for (auto& v : skipTo) v = -1.0;
            for (auto& h : hotStart) h = -1.0;
            for (auto& h : hotEnd) h = -1.0;
            for (auto& c : hotColour) c = 0;
            for (auto& g : stemGain) g = 0.5f;   // the stem controls: centre = untouched
            for (auto& g : stemAuto) g = 1.0f;
            for (auto& m : stemMode) m = 0;
            for (auto& f : stemFilter) f = 0.5f;
        }
    };

    const Published& state() const noexcept { return pub; }

    /** Message thread: the track currently on this deck (for the UI). */
    LoadedTrack::Ptr getLoadedTrack() const;
    void setLoadedTrackForUi (LoadedTrack::Ptr t);
    /** Same track, new grid / cue data (keeps the stems). */
    void replaceLoadedTrackForUi (LoadedTrack::Ptr t) { const juce::ScopedLock sl (uiTrackLock); uiTrack = std::move (t); }
    StemAudio::Ptr getStemsForUi() const { const juce::ScopedLock sl (uiTrackLock); return uiStems; }
    void setStemsForUi (StemAudio::Ptr s) { const juce::ScopedLock sl (uiTrackLock); uiStems = std::move (s); }

private:
    void apply (const Command& c);
    void loadTrack (LoadedTrack* t);
    void jumpTo (double sec, bool quantized);
    double quantizeTime (double sec) const noexcept;
    void setHotCueAt (int idx, double sec);
    void publish();
    void startStretch();

    void readResampled (float* outL, float* outR, int n, double step);
    inline void frameAt (int64_t idx, float& l, float& r, const float* g) const noexcept;
    inline void sampleAt (double p, float& l, float& r, const float* g) const noexcept;
    void addLocator (double sec, juce::Colour colour, double endSec = -1.0, int mode = 0, int cycles = 4);
    bool loopAtPlayhead (double now) const noexcept;   // a loop is set and on (not after loop exit)
    void endAutoLoop() noexcept { autoLoc = -1; cyclesLeft = 0; }
    int nearestLocator (double sec, double within) const noexcept;
    void addSkip (double from, double to);
    void sortSkips();
    void cueEdited() noexcept { ++editCount; }

    const int index;
    double deviceRate = 44100.0;
    int maxBlock = 512;

    // Command queue
    static constexpr int queueSize = 512;
    juce::AbstractFifo fifo { queueSize };
    std::array<Command, queueSize> queue;
    juce::CriticalSection producerLock;

    // Audio-thread state
    LoadedTrack::Ptr track;
    StemAudio::Ptr stems;
    double pos = 0.0;               // read position in source frames
    double srcRate = 44100.0;
    bool playing = false;
    double cuePoint = 0.0;          // seconds
    bool cuePreview = false;
    int hotPreview = -1;
    double hotPreviewReturn = 0.0;
    double pitchFader = 0.0;        // -1..1
    double pitchRange = 0.10;
    bool pitchPickup = false;       // after sync off, wait for fader to reach current tempo
    double tempoRatio = 1.0;
    double bendRate = 0.0;          // jog pitch bend, decays
    double syncRatio = 0.0;         // > 0 when sync is driving tempo
    double phaseNudge = 0.0;
    bool syncOn = false, syncSnapRequested = false;
    bool keyLock = false, quantize = true, vinylMode = true, shiftHeld = false;
    int keyShift = 0;
    double lastTranspose = 0.0;

    // Jog / scratch
    bool jogTouched = false, scratching = false;
    double jogTicksPending = 0.0;   // accumulated since last block
    double scratchVelocity = 0.0;   // source seconds per real second
    double ticksPerRevolution = 720.0;
    bool coasting = false;          // let go of a fast spin: still following the platter until it slows down
    double sinceTickSec = 0.0;      // how long since the last jog tick
    double coastSec = 0.0;
    double throwThreshold = 0.6;    // 0 = backspin / throw off

    // Vinyl speed adjust: motor = 0..1 multiplier on the playing speed
    double motor = 1.0;
    bool braking = false;
    bool brakeOn = false, startOn = false;
    double brakeSec = 0.8, startSec = 0.4, releaseSec = 0.0, brakeBeats = 0.0;
    double releaseFrom = 0.0, releaseT = 1.0;   // after letting go of a scratch: speed blends from releaseFrom
    bool startRamp = false;
    void beginPlay() noexcept;
    void endScratch() noexcept;
    void beginStop() noexcept;

    // Slip: the track carries on underneath scratches, loops, held hot cues and beat jumps
    bool slip = false, slipping = false;
    double slipSec = 0.0;
    bool slipWasPlaying = false, prevLoopActive = false;
    int slipSource = 0;              // 1 scratch, 2 loop, 3 held hot cue, 4 beat jump, 5 pause, 6 reverse
    bool reversing = false, scrubbing = false;
    int searchDir = 0;
    void slipBegin (int source) noexcept;
    void slipEnd() noexcept;
    float gainNow = 1.0f, gainTarget = 1.0f;

    // Loops (seconds)
    double loopIn = noLoop, loopOut = noLoop;   // a loop can start before the audio (and end after it), so "none" is far below 0
    bool loopActive = false;
    bool loopInPending = false;
    int autoLoc = -1;               // locator whose active / cycle loop is engaged
    int cyclesLeft = 0;             // passes left in that cycle loop
    static constexpr juce::uint32 loopColour = 0xffff8c00;   // rekordbox orange for loops

    // Hot cues (deck-local copy; set/delete happen here)
    std::array<CuePoint, 8> hot {};
    std::array<bool, 8> hotSet {};

    // Locators (memory cues), sorted by time, and skips (sorted, non-overlapping)
    struct Loc { double start = 0.0, end = -1.0; juce::uint32 colour = 0; int mode = 0; int cycles = 4; };
    std::array<Loc, maxLocators> locs {};
    int numLocs = 0;
    struct Skip { double from = 0.0, to = 0.0; };
    std::array<Skip, maxSkips> skips {};
    int numSkipsLocal = 0;
    bool skipsOn = true;
    double skipPending = -1.0;
    int editCount = 0;
    int dataVersion = 0;

    // Short cross-fade when playback jumps inside a block (loop wrap or skip)
    static constexpr int xfadeLen = 64;
    double xfPos = 0.0;
    int xfRemain = 0;
    double heldRatio = 1.0;
    bool masterRequested = false;

    // Stems
    std::array<float, 4> stemTarget { 0.5f, 0.5f, 0.5f, 0.5f };   // the stem controls: bipolar, centre = untouched
    std::array<float, 4> stemCurrent { 1, 1, 1, 1 };
    std::array<bool, 4> stemMuted { false, false, false, false };
    std::array<float, 4> stemAutoNow { 1, 1, 1, 1 };
    int playSeg = -1;                // current stretch of track->playMap
    void stemAutomationAt (double sec, std::array<float, 4>& g, std::array<int, 4>* modes = nullptr) const noexcept;
    // Stem controls as filters: what each stem's control does, and a state-variable filter per stem (stereo)
    std::array<int, 4> stemMode { 0, 0, 0, 0 };     // (unused)
    std::array<float, 4> stemFilterTarget { 0.5f, 0.5f, 0.5f, 0.5f };   // each stem's filter control: 0.5 = open
    float stemReso = 0.25f;                          // 0 = gentle, 1 = rings
    std::array<float, 4> stemLpNow { 1, 1, 1, 1 }, stemHpNow { 1, 1, 1, 1 };   // how open each stem's filters are
    struct StemFilter { float lp1L = 0, lp2L = 0, lp1R = 0, lp2R = 0, hp1L = 0, hp2L = 0, hp1R = 0, hp2R = 0; bool on = false; };
    std::array<StemFilter, 4> stemFilters;
    int64_t stemsValid = 0;

    // Key lock
    struct Stretcher;
    std::unique_ptr<Stretcher> stretch;
    bool stretchActive = false;
    std::vector<float> tmpL, tmpR;
    double stretchCarry = 0.0;
    double stretchLatencyFrames = 0.0; // in device-rate frames

    // Click suppression after jumps
    std::vector<float> fadeTailL, fadeTailR;
    int fadeTailLen = 0;
    bool audibleLast = false;    // the last block made sound (for the 2 ms fades on stop / start)
    double lastStep = 1.0;       // source frames per output frame in the last block

    Published pub;

    mutable juce::CriticalSection uiTrackLock;
    LoadedTrack::Ptr uiTrack;
    StemAudio::Ptr uiStems;

    JUCE_DECLARE_NON_COPYABLE (Deck)
};

} // namespace orbit
