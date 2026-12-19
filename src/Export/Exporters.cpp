#include "Exporters.h"
#include "AnlzWriter.h"
#include "PdbWriter.h"
#include "XzStems.h"
#include "../Library/RekordboxColours.h"
#include <map>

namespace orbit
{

namespace
{
    int trackColourId (juce::Colour c)
    {
        if (c.isTransparent()) return 0;
        int best = 0, bestD = std::numeric_limits<int>::max();
        for (int i = 1; i <= 8; ++i)
        {
            const int d = colourDistance (c, rekordboxTrackColour (i));
            if (d < bestD) { bestD = d; best = i; }
        }
        return best;
    }

    double versionBpm (const ExportItem& it)
    {
        if (! it.version.beats.empty() && it.version.beats.front().bpm > 0.0f) return it.version.beats.front().bpm;
        return it.info.bpm;
    }

    juce::String fileUrl (const juce::File& f)
    {
        auto path = f.getFullPathName().replaceCharacter ('\\', '/');
        juce::String out;
        const auto utf8 = path.toStdString();
        for (unsigned char c : utf8)
        {
            if (juce::CharacterFunctions::isLetterOrDigit ((juce::juce_wchar) c) || juce::String ("/:-_.~").containsChar ((juce::juce_wchar) c))
                out << (char) c;
            else
                out << "%" << juce::String::toHexString ((int) c).paddedLeft ('0', 2).toUpperCase();
        }
        if (! out.startsWith ("/")) out = "/" + out;
        return "file://localhost" + out;
    }

    juce::String kindFor (const juce::File& f)
    {
        const auto e = f.getFileExtension().toLowerCase();
        if (e == ".mp3") return "MP3 File";
        if (e == ".wav") return "WAV File";
        if (e == ".flac") return "FLAC File";
        if (e == ".aif" || e == ".aiff") return "AIFF File";
        if (e == ".m4a" || e == ".aac" || e == ".mp4") return "M4A File";
        return "Audio File";
    }

    juce::String safeName (juce::String s, const juce::String& fallback)
    {
        s = juce::File::createLegalFileName (s.trim()).trimCharactersAtEnd (". ");
        return s.isEmpty() ? fallback : s.substring (0, 80);
    }
}

//==============================================================================
const std::vector<ExportChoices::Element>& ExportChoices::elements()
{
    static const std::vector<Element> e {
        { "hotcues", "Hot cues", true, { "keep", "to:memory", "skip" }, { "Keep as is", "Convert to memory cues", "Don't export" } },
        { "hotloops", "Hot loops", true, { "keep", "to:hotcue", "to:memoryloop", "to:memory", "skip" },
          { "Keep as is", "Convert to hot cues (start point)", "Convert to memory loops", "Convert to memory cues", "Don't export" } },
        { "markers", "Markers (memory cues)", true, { "keep", "to:hotcue", "skip" }, { "Keep as is", "Convert to hot cues (free pads)", "Don't export" } },
        { "loopmarkers", "Loop markers (memory loops)", true, { "keep", "to:memory", "to:hotloop", "skip" },
          { "Keep as is", "Convert to memory cues", "Convert to hot loops (free pads)", "Don't export" } },
        { "activeloops", "Active loops", false, { "to:memoryloop", "to:memory", "to:hotloop", "to:hotcue", "skip" },
          { "Convert to memory loops", "Convert to memory cues", "Convert to hot loops (free pads)", "Convert to hot cues (free pads)", "Don't export" } },
        { "cycleloops", "Cycle loops", false, { "to:memoryloop", "to:memory", "to:hotloop", "to:hotcue", "skip" },
          { "Convert to memory loops", "Convert to memory cues", "Convert to hot loops (free pads)", "Convert to hot cues (free pads)", "Don't export" } },
        { "skips", "Skips", false, { "skip", "to:memory", "to:memory2" },
          { "Don't export", "Convert to a memory cue at the start", "Convert to memory cues at start and end" } },
        { "stemmarkers", "Stem markers", false, { "skip", "to:memory" }, { "Don't export", "Convert to memory cues" } },
        { "notes", "Notes", false, { "to:memory", "skip" }, { "Convert to memory cues (named with the note)", "Don't export" } },
        { "grid", "Beat grid", true, { "keep", "skip" }, { "Keep as is", "Don't export" } },
        { "key", "Key", true, { "keep", "skip" }, { "Keep as is", "Don't export" } },
        { "trackcolour", "Track colours", true, { "keep", "skip" }, { "Keep (nearest rekordbox colour)", "Don't export" } },
        { "rating", "Ratings", true, { "keep", "skip" }, { "Keep as is", "Don't export" } },
        { "comments", "Comments", true, { "keep", "skip" }, { "Keep as is", "Don't export" } },
        { "tags", "Tags", false, { "to:comment", "skip" }, { "Convert: added to the comments (#tag)", "Don't export" } } };
    return e;
}

juce::String ExportChoices::get (const juce::String& id) const
{
    if (auto it = chosen.find (id); it != chosen.end()) return it->second;
    for (auto& e : elements()) if (id == e.id) return e.options.front();
    return "keep";
}

juce::var ExportChoices::toVar() const
{
    auto* o = new juce::DynamicObject();
    for (auto& [k, v] : chosen) o->setProperty (k, v);
    return juce::var (o);
}

ExportChoices ExportChoices::fromVar (const juce::var& v)
{
    ExportChoices c;
    if (auto* o = v.getDynamicObject())
        for (auto& p : o->getProperties()) c.chosen[p.name.toString()] = p.value.toString();
    return c;
}

juce::File ExportChoices::file()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Centrifuge").getChildFile ("export-choices.json");
}

ExportChoices ExportChoices::load() { return fromVar (juce::JSON::parse (file())); }
void ExportChoices::save() const { file().replaceWithText (juce::JSON::toString (toVar())); }

TrackVersion versionForRekordbox (const TrackVersion& full, TrackInfo& info, const ExportChoices& ch, const juce::StringArray& tags)
{
    TrackVersion r;
    r.beats = ch.get ("grid") == "skip" ? std::vector<Beat>() : full.beats;
    r.phrases = full.phrases;

    std::vector<CuePoint> hotWanted, memWanted;   // hot cues to place (fixed pads first, then free ones), memory cues
    std::array<bool, 8> padTaken {};
    auto asMemory = [&] (CuePoint c, bool loop) { c.type = CuePoint::Type::memory; c.hotIndex = -1; if (! loop) c.endSec = -1.0; c.loopMode = 0; memWanted.push_back (c); };
    auto asHot = [&] (CuePoint c, bool loop) { c.type = CuePoint::Type::hot; c.hotIndex = -1; if (! loop) c.endSec = -1.0; c.loopMode = 0; hotWanted.push_back (c); };
    auto route = [&] (const CuePoint& c, const juce::String& opt)
    {
        if (opt == "to:memory") asMemory (c, false);
        else if (opt == "to:memoryloop") asMemory (c, true);
        else if (opt == "to:hotcue") asHot (c, false);
        else if (opt == "to:hotloop") asHot (c, true);
    };

    // hot cues and hot loops: kept on their own pads
    for (size_t i = 0; i < 8; ++i)
        if (const auto& h = full.hot[i])
        {
            const auto opt = ch.get (h->isLoop() ? "hotloops" : "hotcues");
            if (opt == "keep") { auto c = *h; c.loopMode = 0; r.hot[i] = c; padTaken[i] = true; }
            else route (*h, opt);
        }
    // markers and loop markers (ordinary, active, cycle)
    for (auto& m : full.memory)
    {
        const auto id = ! m.isLoop() ? "markers" : m.loopMode == 1 ? "activeloops" : m.loopMode == 2 ? "cycleloops" : "loopmarkers";
        const auto opt = ch.get (id);
        if (opt == "keep") asMemory (m, m.isLoop());
        else route (m, opt);
    }
    // Centrifuge's own: skips, stem markers, notes
    {
        const auto opt = ch.get ("skips");
        for (auto& k : full.skips)
        {
            if (opt == "skip") break;
            CuePoint c; c.startSec = k.first; c.comment = "Skip"; c.colour = juce::Colour (0xff38d9ff);
            asMemory (c, false);
            if (opt == "to:memory2") { c.startSec = k.second; c.comment = "Skip end"; asMemory (c, false); }
        }
    }
    if (ch.get ("stemmarkers") == "to:memory")
        for (auto& s : full.stemLocs) { CuePoint c; c.startSec = s.timeSec; c.comment = "Stems"; c.colour = juce::Colour (0xff7dffd6); asMemory (c, false); }
    if (ch.get ("notes") == "to:memory")
        for (auto& n : full.notes) { CuePoint c; c.startSec = n.timeSec; c.comment = n.text; c.colour = n.colour; asMemory (c, false); }

    // hot cues into the free pads, in time order
    std::sort (hotWanted.begin(), hotWanted.end(), [] (auto& a, auto& b) { return a.startSec < b.startSec; });
    for (auto& c : hotWanted)
        for (int p = 0; p < 8; ++p)
            if (! padTaken[(size_t) p]) { c.hotIndex = p; r.hot[(size_t) p] = c; padTaken[(size_t) p] = true; break; }
    std::sort (memWanted.begin(), memWanted.end(), [] (auto& a, auto& b) { return a.startSec < b.startSec; });
    r.memory = memWanted;

    // the track
    if (ch.get ("key") == "skip") info.key = {};
    if (ch.get ("trackcolour") == "skip") info.colour = {};
    if (ch.get ("rating") == "skip") info.rating = 0;
    if (ch.get ("comments") == "skip") info.comment = {};
    if (ch.get ("tags") == "to:comment" && ! tags.isEmpty())
    {
        juce::StringArray hashes;
        for (auto& t : tags) hashes.add ("#" + t.fromLastOccurrenceOf ("/", false, false).removeCharacters (" "));
        info.comment = (info.comment.isNotEmpty() ? info.comment + " " : juce::String()) + hashes.joinIntoString (" ");
    }
    // colours snapped to rekordbox's, memory cues within rekordbox's limit
    return r.limitedForRekordbox();
}

//==============================================================================
bool writeRekordboxXml (const juce::File& file, const std::vector<ExportItem>& items, const ExportList& playlists,
                        juce::String& error)
{
    juce::XmlElement root ("DJ_PLAYLISTS");
    root.setAttribute ("Version", "1.0.0");
    auto* product = root.createNewChildElement ("PRODUCT");
    product->setAttribute ("Name", "Centrifuge");
    product->setAttribute ("Version", JUCE_APPLICATION_VERSION_STRING);
    product->setAttribute ("Company", "Centrifuge");

    static const char* trackColours[] = { "", "0xFF007F", "0xFF0000", "0xFFA500", "0xFFFF00", "0x00FF00", "0x25FDE9", "0x0000FF", "0x660099" };

    auto* collection = root.createNewChildElement ("COLLECTION");
    collection->setAttribute ("Entries", (int) items.size());
    for (size_t i = 0; i < items.size(); ++i)
    {
        const auto& it = items[i];
        const auto& t = it.info;
        auto* tr = collection->createNewChildElement ("TRACK");
        tr->setAttribute ("TrackID", (int) i + 1);
        tr->setAttribute ("Name", t.title);
        tr->setAttribute ("Artist", t.artist);
        tr->setAttribute ("Album", t.album);
        tr->setAttribute ("Genre", t.genre);
        tr->setAttribute ("Kind", kindFor (t.file));
        tr->setAttribute ("Size", juce::String (t.file.getSize()));
        tr->setAttribute ("TotalTime", (int) std::lround (t.durationSec));
        tr->setAttribute ("AverageBpm", juce::String (versionBpm (it), 2));
        tr->setAttribute ("DateAdded", t.dateAdded.isNotEmpty() ? t.dateAdded.substring (0, 10) : juce::Time::getCurrentTime().formatted ("%Y-%m-%d"));
        tr->setAttribute ("BitRate", t.bitrate);
        tr->setAttribute ("SampleRate", t.sampleRate);
        tr->setAttribute ("Comments", t.comment);
        tr->setAttribute ("Rating", juce::jlimit (0, 5, t.rating) * 51);
        tr->setAttribute ("Location", fileUrl (t.file));
        tr->setAttribute ("Tonality", t.key);
        tr->setAttribute ("Label", t.label);
        if (const int c = trackColourId (t.colour); c > 0) tr->setAttribute ("Colour", trackColours[c]);

        // Beat grid: one TEMPO entry where the grid starts and wherever the tempo changes
        const auto& beats = it.version.beats;
        for (size_t b = 0; b < beats.size(); ++b)
            if (b == 0 || std::abs (beats[b].bpm - beats[b - 1].bpm) > 0.005f)
            {
                auto* tempo = tr->createNewChildElement ("TEMPO");
                tempo->setAttribute ("Inizio", juce::String (beats[b].timeSec, 3));
                tempo->setAttribute ("Bpm", juce::String (beats[b].bpm, 2));
                tempo->setAttribute ("Metro", "4/4");
                tempo->setAttribute ("Battito", beats[b].beatInBar);
            }

        auto mark = [&] (const CuePoint& c, int num)
        {
            auto* pm = tr->createNewChildElement ("POSITION_MARK");
            pm->setAttribute ("Name", c.comment);
            pm->setAttribute ("Type", c.isLoop() ? 4 : 0);
            pm->setAttribute ("Start", juce::String (c.startSec, 3));
            if (c.isLoop()) pm->setAttribute ("End", juce::String (c.endSec, 3));
            pm->setAttribute ("Num", num);
            if (num >= 0 && ! c.colour.isTransparent())
            {
                pm->setAttribute ("Red", c.colour.getRed());
                pm->setAttribute ("Green", c.colour.getGreen());
                pm->setAttribute ("Blue", c.colour.getBlue());
            }
        };
        for (auto& m : it.version.memory) mark (m, -1);
        for (int h = 0; h < 8; ++h)
            if (it.version.hot[(size_t) h]) mark (*it.version.hot[(size_t) h], h);
    }

    auto* pls = root.createNewChildElement ("PLAYLISTS");
    std::function<void (juce::XmlElement*, const ExportList&)> addNode = [&] (juce::XmlElement* parent, const ExportList& l)
    {
        auto* node = parent->createNewChildElement ("NODE");
        node->setAttribute ("Name", l.name);
        if (l.folder)
        {
            node->setAttribute ("Type", 0);
            node->setAttribute ("Count", (int) l.children.size());
            for (auto& c : l.children) addNode (node, c);
        }
        else
        {
            node->setAttribute ("Type", 1);
            node->setAttribute ("KeyType", 0);
            node->setAttribute ("Entries", (int) l.items.size());
            for (int i : l.items)
                node->createNewChildElement ("TRACK")->setAttribute ("Key", i + 1);
        }
    };
    auto* rootNode = pls->createNewChildElement ("NODE");
    rootNode->setAttribute ("Type", 0);
    rootNode->setAttribute ("Name", "ROOT");
    rootNode->setAttribute ("Count", (int) playlists.children.size());
    for (auto& c : playlists.children) addNode (rootNode, c);

    if (! root.writeTo (file))
    {
        error = "Couldn't write " + file.getFullPathName();
        return false;
    }
    return true;
}

//==============================================================================
bool exportToUsb (const juce::File& root, const std::vector<ExportItem>& items, const ExportList& lists,
                  AudioFileLoader& loader, const ExportProgress& progress, juce::String& error, juce::String& summary,
                  const XzStemExport* xz)
{
    if (! root.isDirectory()) { error = "The export folder doesn't exist: " + root.getFullPathName(); return false; }

    auto pioneer = root.getChildFile ("PIONEER");
    auto rbDir = pioneer.getChildFile ("rekordbox");
    rbDir.createDirectory();

    // Keep the stick's previous rekordbox database
    const auto stamp = juce::Time::getCurrentTime().formatted ("%Y%m%d-%H%M%S");
    for (auto name : { "export.pdb", "exportExt.pdb" })
    {
        auto f = rbDir.getChildFile (name);
        if (f.existsAsFile())
            f.moveFileTo (rbDir.getChildFile (juce::String (name) + ".before-centrifuge-" + stamp));
    }

    std::vector<PdbWriter::Track> pdbTracks;
    auto extras = std::make_unique<juce::DynamicObject>();
    int copied = 0, skipped = 0;
    int xzWritten = 0, xzNoStems = 0, xzFailed = 0;
    std::map<juce::String, int> xzSkipped;   // reason -> count
    const auto today = juce::Time::getCurrentTime().formatted ("%Y-%m-%d");

    // Stage 1, in parallel (every core; the slow parts are copying to the stick and, for tracks rekordbox never
    // analysed, decoding the audio for the waveform): audio onto the stick and each track's analysis file.
    struct Prepared { bool ok = false, copied = false; juce::String usbPath, anlzRel; juce::File dest; };
    std::vector<Prepared> prep (items.size());
    {
        std::atomic<int> next { 0 }, finished { 0 };
        std::atomic<bool> cancelled { false }, failedAny { false };
        juce::CriticalSection errLock, dirLock;
        juce::String firstError;
        const int workers = juce::jlimit (2, 6, juce::SystemStats::getNumCpus());   // (each decode can hold a whole track in memory)
        juce::ThreadPool pool (workers);
        for (int w = 0; w < workers; ++w)
            pool.addJob ([&]
            {
                for (;;)
                {
                    const int i = next++;
                    if (i >= (int) items.size() || cancelled.load() || failedAny.load()) return;
                    const auto& it = items[(size_t) i];
                    const auto& t = it.info;
                    auto& pr = prep[(size_t) i];
                    if (! t.file.existsAsFile()) { ++finished; continue; }

                    // Audio: /Contents/Artist/Album/file (left alone when it's already there, the same size)
                    const auto artistDir = safeName (t.artist, "UnknownArtist");
                    const auto albumDir = safeName (t.album, "UnknownAlbum");
                    pr.dest = root.getChildFile ("Contents").getChildFile (artistDir).getChildFile (albumDir).getChildFile (t.file.getFileName());
                    {
                        // (folders made one at a time: two tracks making the same folder at once can trip each other up)
                        const juce::ScopedLock sl (dirLock);
                        pr.dest.getParentDirectory().createDirectory();
                    }
                    if (! pr.dest.existsAsFile() || pr.dest.getSize() != t.file.getSize())
                    {
                        if (! t.file.copyFileTo (pr.dest))
                        {
                            const juce::ScopedLock sl (errLock);
                            if (firstError.isEmpty()) firstError = "Couldn't copy " + t.file.getFullPathName();
                            failedAny = true;
                            return;
                        }
                        pr.copied = true;
                    }
                    pr.usbPath = "/Contents/" + artistDir + "/" + albumDir + "/" + t.file.getFileName();

                    // Analysis files: /PIONEER/USBANLZ/Pxxx/xxxxxxxx/ANLZ0000.DAT
                    const auto h = (juce::uint32) pr.usbPath.hashCode64();
                    pr.anlzRel = "/PIONEER/USBANLZ/P" + juce::String::toHexString ((juce::int64) (h & 0xfff)).paddedLeft ('0', 3).toUpperCase()
                               + "/" + juce::String::toHexString ((juce::int64) ((h >> 4) | 0x10000000u)).paddedLeft ('0', 8).toUpperCase() + "/ANLZ0000.DAT";
                    AnlzWriter::Input in;
                    in.version = it.version;
                    in.usbPath = pr.usbPath;
                    in.originalDat = t.anlzBase.existsAsFile() ? t.anlzBase : juce::File();
                    if (in.originalDat == juce::File())
                    {
                        juce::String loadError;
                        if (auto audio = loader.load (t.file, loadError, nullptr))
                            in.generatedWave = WaveformData::fromAudio (*audio);
                    }
                    juce::String anlzError;
                    {
                        const juce::ScopedLock sl (dirLock);
                        root.getChildFile (pr.anlzRel.substring (1)).getParentDirectory().createDirectory();
                    }
                    if (! AnlzWriter::write (root.getChildFile (pr.anlzRel.substring (1)), in, anlzError))
                    {
                        const juce::ScopedLock sl (errLock);
                        if (firstError.isEmpty()) firstError = anlzError;
                        failedAny = true;
                        return;
                    }
                    pr.ok = true;
                    ++finished;
                }
            });
        while (pool.getNumJobs() > 0)
        {
            juce::Thread::sleep (60);
            const int f = finished.load();
            const int at = juce::jlimit (0, (int) items.size() - 1, f);
            if (progress.report && ! progress.report ((float) f / (float) juce::jmax<size_t> (1, items.size()) * (xz != nullptr ? 0.5f : 0.95f),
                                                      "Copying + analysis files: " + juce::String (f) + " / " + juce::String ((int) items.size())
                                                      + "   " + items[(size_t) at].info.displayArtistTitle()))
                cancelled = true;
        }
        if (cancelled.load()) { error = "Export cancelled"; return false; }
        if (failedAny.load()) { error = firstError; return false; }
    }

    // Stage 2: the database entries (and the XZ stems), in order
    for (size_t i = 0; i < items.size(); ++i)
    {
        const auto& it = items[i];
        const auto& t = it.info;
        const auto& pr = prep[i];
        if (! pr.ok) { ++skipped; continue; }
        if (pr.copied) ++copied;
        const auto& usbPath = pr.usbPath;
        const auto& anlzRel = pr.anlzRel;
        const auto& dest = pr.dest;

        PdbWriter::Track p;
        p.id = (juce::uint32) i + 1;
        p.title = t.title;
        p.artist = t.artist;
        p.album = t.album;
        p.genre = t.genre;
        p.key = t.key;
        p.label = t.label;
        p.comment = t.comment;
        p.dateAdded = t.dateAdded.isNotEmpty() ? t.dateAdded.substring (0, 10) : today;
        p.filePath = usbPath;
        p.analyzePath = anlzRel;
        p.analyzeDate = today;
        p.sampleRate = (juce::uint32) (t.sampleRate > 0 ? t.sampleRate : 44100);
        p.fileSize = (juce::uint32) t.file.getSize();
        p.bitrate = (juce::uint32) juce::jmax (0, t.bitrate);
        p.tempo = (juce::uint32) std::lround (versionBpm (it) * 100.0);
        p.duration = (juce::uint32) std::lround (t.durationSec);
        p.colour = trackColourId (t.colour);
        p.rating = juce::jlimit (0, 5, t.rating);
        p.fileType = PdbWriter::fileTypeFor (t.file);
        pdbTracks.push_back (p);

        if (it.key.isNotEmpty())
            extras->setProperty (it.key, it.centrifuge.toVar());

        // Stems for the XDJ-XZ (Centrifuge loader). Hashed from the copy on the stick, so it must stay unchanged.
        if (xz != nullptr && xz->loadStems)
        {
            if (progress.report && ! progress.report (0.5f + 0.5f * (float) i / (float) juce::jmax<size_t> (1, items.size()), "XZ stems: " + t.displayArtistTitle()))
            {
                error = "Export cancelled";
                return false;
            }
            juce::String loadError;
            auto audio = loader.load (dest, loadError, nullptr);
            if (audio == nullptr) { ++xzFailed; continue; }
            auto stems = xz->loadStems (t, *audio);
            if (stems == nullptr) { ++xzNoStems; continue; }
            juce::String reason;
            const auto withinTrack = [&] (float f)
            {
                return ! progress.report
                    || progress.report (((float) i + f) / (float) juce::jmax<size_t> (1, items.size()), "XZ stems: " + t.displayArtistTitle());
            };
            if (! withinTrack (0.0f)) { error = "Export cancelled"; return false; }
            // Short WAV/FLAC tracks use the small in-memory layout; everything else is streamed (no 6:20 limit).
            switch (XzStems::fitsShortLayout (dest, *audio) ? XzStems::write (root, dest, *audio, *stems, reason)
                                                            : XzStems::writePaged (root, dest, *audio, *stems, reason, withinTrack))
            {
                case XzStems::Result::written: ++xzWritten; break;
                case XzStems::Result::skipped:
                    if (reason == "stopped") { error = "Export cancelled"; return false; }
                    ++xzSkipped[reason];
                    break;
                case XzStems::Result::failed:  ++xzFailed; break;
            }
        }
    }

    // Playlists (ids follow the tree order; only tracks that made it onto the stick)
    std::map<int, juce::uint32> trackIdForItem;
    for (auto& p : pdbTracks) trackIdForItem[(int) p.id - 1] = p.id;
    std::vector<PdbWriter::Playlist> pls;
    std::function<void (const ExportList&, juce::uint32)> walk = [&] (const ExportList& l, juce::uint32 parent)
    {
        juce::uint32 sort = 0;
        for (auto& c : l.children)
        {
            PdbWriter::Playlist p;
            p.id = (juce::uint32) pls.size() + 1;
            p.parent = parent;
            p.sortOrder = sort++;
            p.folder = c.folder;
            p.name = c.name;
            for (int i : c.items)
                if (auto f = trackIdForItem.find (i); f != trackIdForItem.end()) p.trackIds.push_back (f->second);
            const auto id = p.id;
            pls.push_back (p);
            if (c.folder) walk (c, id);
        }
    };
    walk (lists, 0);

    if (! PdbWriter::write (rbDir.getChildFile ("export.pdb"), pdbTracks, pls, error)) return false;

    auto cfDir = pioneer.getChildFile ("Centrifuge");
    cfDir.createDirectory();
    cfDir.getChildFile ("library.json").replaceWithText (juce::JSON::toString (juce::var (extras.release()), true));

    summary = juce::String ((int) pdbTracks.size()) + " tracks and " + juce::String ((int) pls.size()) + " playlists written ("
            + juce::String (copied) + " audio files copied)";
    if (skipped > 0) summary << ", " << skipped << " skipped (audio file not found)";
    if (xz != nullptr)
    {
        summary << ". XZ stems: " << xzWritten << " written";
        if (xzNoStems > 0) summary << ", " << xzNoStems << " not separated yet";
        for (auto& [why, count] : xzSkipped) summary << ", " << count << " " << why;
        if (xzFailed > 0) summary << ", " << xzFailed << " failed";
    }
    return true;
}

} // namespace orbit
