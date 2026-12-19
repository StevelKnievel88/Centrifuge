#pragma once
#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include "AppSettings.h"
#include "SettingsBackup.h"
#include "../Library/CentrifugeLibrary.h"

namespace orbit
{

/** The Centrifuge library as one file (a zip): for exporting it to take elsewhere / back it up, and reading it back
    in. Changes that replace files the running app has open (a restored library, imported settings, a factory reset)
    are staged in a "pending" folder and made at the next start, before anything is loaded. */
namespace LibraryBackup
{
    /** The library's files (besides library.db, which is snapshotted). */
    inline juce::StringArray libraryFiles() { return { "cues.json", "user-lists.json", "key-opinions.json", "list-orders.json" }; }

    inline juce::File pendingFolder() { return AppSettings::folder().getChildFile ("pending"); }

    /** Writes a .centrifuge zip: the library (and with withSettings, the settings and your palettes / names / keys). */
    inline bool makeZip (const juce::File& target, const CentrifugeLibrary& library, bool withSettings, juce::String& error)
    {
        auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("centrifuge-backup-" + juce::String (juce::Random::getSystemRandom().nextInt64()));
        tmp.createDirectory();
        juce::ZipFile::Builder zip;
        if (! library.snapshotTo (tmp.getChildFile ("library.db"))) { error = "Couldn't read the library database"; tmp.deleteRecursively(); return false; }
        zip.addFile (tmp.getChildFile ("library.db"), 9, "library/library.db");
        for (auto& n : libraryFiles())
            if (auto f = AppSettings::folder().getChildFile (n); f.existsAsFile()) zip.addFile (f, 9, "library/" + n);
        if (withSettings)
        {
            auto names = SettingsBackup::settingsFiles();
            names.addArray (SettingsBackup::userFiles());
            for (auto& n : names)
                if (auto f = AppSettings::folder().getChildFile (n); f.existsAsFile())
                {
                    auto copy = tmp.getChildFile (n);
                    copy.replaceWithText (SettingsBackup::backupText (f));   // (no Google sign-in in it)
                    zip.addFile (copy, 9, "settings/" + n);
                }
        }
        auto manifest = tmp.getChildFile ("centrifuge.json");
        manifest.replaceWithText (juce::JSON::toString (juce::var (new juce::DynamicObject()), true));
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("centrifugeLibrary", 1);
            o->setProperty ("app", JUCE_APPLICATION_VERSION_STRING);
            o->setProperty ("saved", juce::Time::getCurrentTime().toISO8601 (true));
            o->setProperty ("tracks", library.size());
            manifest.replaceWithText (juce::JSON::toString (juce::var (o), true));
        }
        zip.addFile (manifest, 9, "centrifuge.json");
        target.deleteFile();
        bool ok = false;
        {
            juce::FileOutputStream out (target);
            ok = out.openedOk() && zip.writeToStream (out, nullptr);
        }
        tmp.deleteRecursively();
        if (! ok) error = "Couldn't write " + target.getFullPathName();
        return ok;
    }

    /** Stages a .centrifuge zip to replace the library (and settings, if it has them) at the next start. */
    inline bool stageRestore (const juce::File& zipFile, juce::String& error, bool& hasSettings)
    {
        juce::ZipFile zip (zipFile);
        if (zip.getIndexOfFileName ("centrifuge.json") < 0 || zip.getIndexOfFileName ("library/library.db") < 0)
        {
            error = "That isn't a Centrifuge library file.";
            return false;
        }
        auto pending = pendingFolder();
        pending.deleteRecursively();
        pending.createDirectory();
        hasSettings = false;
        for (int i = 0; i < zip.getNumEntries(); ++i)
        {
            const auto name = zip.getEntry (i)->filename;
            const bool lib = name.startsWith ("library/"), set = name.startsWith ("settings/");
            if (! lib && ! set) continue;
            const auto leaf = name.fromFirstOccurrenceOf ("/", false, false);
            if (leaf.containsAnyOf ("/\\:") || leaf.isEmpty()) continue;
            hasSettings = hasSettings || set;
            std::unique_ptr<juce::InputStream> in (zip.createStreamForEntry (i));
            if (in == nullptr) continue;
            juce::FileOutputStream out (pending.getChildFile (leaf));
            if (! out.openedOk()) { error = "Couldn't stage " + leaf; return false; }
            out.writeFromInputStream (*in, -1);
        }
        return true;
    }

    /** Stages a settings backup file (SettingsBackup bundle) for the next start. */
    inline bool stageSettingsImport (const juce::File& backup, juce::String& error)
    {
        const auto v = juce::JSON::parse (backup);
        if (! v.hasProperty ("centrifugeBackup")) { error = "That isn't a Centrifuge settings backup."; return false; }
        auto pending = pendingFolder();
        pending.createDirectory();
        return pending.getChildFile ("settings-import.json").replaceWithText (juce::JSON::toString (v));
    }

    /** Stages a factory reset for the next start. */
    inline void stageFactoryReset (bool removeUserData)
    {
        auto pending = pendingFolder();
        pending.createDirectory();
        pending.getChildFile ("factory-reset.txt").replaceWithText (removeUserData ? "all" : "settings");
    }

    /** At start, before anything is loaded: makes the staged changes. */
    inline void applyPending()
    {
        auto pending = pendingFolder();
        if (! pending.isDirectory()) return;
        auto dir = AppSettings::folder();
        // a factory reset first (never the library)
        if (auto f = pending.getChildFile ("factory-reset.txt"); f.existsAsFile())
        {
            AppSettings s;
            s.load();
            SettingsBackup::factoryReset (s, f.loadFileAsString().trim() == "all");
            f.deleteFile();
        }
        // a restored library: the database (its WAL files go: they belong to the old one) and the library's files
        if (auto db = pending.getChildFile ("library.db"); db.existsAsFile())
        {
            auto old = dir.getChildFile ("library.db");
            old.copyFileTo (dir.getChildFile ("library.db.before-restore"));
            dir.getChildFile ("library.db-wal").deleteFile();
            dir.getChildFile ("library.db-shm").deleteFile();
            db.moveFileTo (old);
        }
        for (auto& f : pending.findChildFiles (juce::File::findFiles, false, "*.json"))
        {
            if (f.getFileName() == "settings-import.json")
            {
                juce::String err;
                SettingsBackup::importFrom (f, err);
                f.deleteFile();
                continue;
            }
            if (f.getFileName() == "settings.json")
            {
                // a restored settings.json keeps this computer's Google sign-in
                auto incoming = juce::JSON::parse (f);
                const auto here = juce::JSON::parse (dir.getChildFile ("settings.json"));
                if (auto* o = incoming.getDynamicObject())
                    for (auto* k : { "driveClientSecret", "driveRefreshToken", "driveClientId", "driveFolderId", "driveAccount" })
                        if (here.hasProperty (k)) o->setProperty (k, here[k]);
                dir.getChildFile ("settings.json").replaceWithText (juce::JSON::toString (incoming, true));
                f.deleteFile();
                continue;
            }
            f.moveFileTo (dir.getChildFile (f.getFileName()));
        }
        pending.deleteRecursively();
    }

    /** Starts Centrifuge again (after staging changes): a new copy starts a moment after this one has gone. */
    inline void restartSoon()
    {
        const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
       #if JUCE_WINDOWS
        juce::ChildProcess p;
        p.start (juce::StringArray { "powershell", "-NoProfile", "-WindowStyle", "Hidden", "-Command",
                                      "Start-Sleep -Seconds 2; Start-Process -FilePath '" + exe.getFullPathName().replace ("'", "''") + "'" }, 0);
       #else
        exe.startAsProcess();
       #endif
        juce::JUCEApplicationBase::quit();
    }
}

} // namespace orbit
