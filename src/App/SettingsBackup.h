#pragma once
#include <juce_core/juce_core.h>
#include "AppSettings.h"

namespace orbit
{

/** Settings backups, imports and resets. Nothing here ever touches the library (library.db, cues.json, user lists,
    key opinions, list orders, stems, recordings, analysis). Every file it handles lives in %APPDATA%\Centrifuge. */
namespace SettingsBackup
{
    /** How the app looks and behaves. */
    inline juce::StringArray settingsFiles() { return { "settings.json", "button-styles.json", "keyboard-view.json" }; }

    /** Your own things: palettes, phrase names, keyboard keys, the controller mapping. */
    inline juce::StringArray userFiles()
    {
        juce::StringArray f { "saved-colours.json", "button-colours.json", "tag-colours.json", "palettes.json", "phrase-presets.json",
                              "keyboard.json", "mapping.json" };
        for (auto& p : AppSettings::folder().findChildFiles (juce::File::findFiles, false, "palette-*.json")) f.add (p.getFileName());
        return f;
    }

    enum class What { settings = 1, user = 2, everything = 3 };

    /** A file's text for a backup: settings.json without the Google sign-in (never copied out of this computer). */
    inline juce::String backupText (const juce::File& f)
    {
        auto text = f.loadFileAsString();
        if (f.getFileName() != "settings.json") return text;
        auto v = juce::JSON::parse (text);
        if (auto* o = v.getDynamicObject())
            for (auto* k : { "driveClientSecret", "driveRefreshToken", "driveClientId", "driveFolderId", "driveAccount" }) o->removeProperty (k);
        return juce::JSON::toString (v, true);
    }

    /** Writes a backup file: a JSON bundle of those files' contents. */
    inline bool exportTo (const juce::File& target, What what, juce::String& error)
    {
        juce::StringArray names;
        if (((int) what & 1) != 0) names.addArray (settingsFiles());
        if (((int) what & 2) != 0) names.addArray (userFiles());
        auto* files = new juce::DynamicObject();
        for (auto& n : names)
        {
            auto f = AppSettings::folder().getChildFile (n);
            if (f.existsAsFile()) files->setProperty (n, backupText (f));
        }
        auto* o = new juce::DynamicObject();
        o->setProperty ("centrifugeBackup", 1);
        o->setProperty ("what", what == What::settings ? "settings" : what == What::user ? "user" : "everything");
        o->setProperty ("saved", juce::Time::getCurrentTime().toISO8601 (true));
        o->setProperty ("files", juce::var (files));
        if (! target.replaceWithText (juce::JSON::toString (juce::var (o), false))) { error = "Couldn't write " + target.getFullPathName(); return false; }
        return true;
    }

    /** Reads a backup back in (the files it holds replace the ones here). Returns what it held, or empty on failure. */
    inline juce::String importFrom (const juce::File& source, juce::String& error)
    {
        const auto v = juce::JSON::parse (source);
        if (! v.hasProperty ("centrifugeBackup") || ! v["files"].isObject()) { error = "That isn't a Centrifuge settings backup."; return {}; }
        const auto allowed = [&] { auto a = settingsFiles(); a.addArray (userFiles()); return a; }();
        for (auto& p : v["files"].getDynamicObject()->getProperties())
        {
            const auto name = p.name.toString();
            // only the known files, by name only (no folders)
            if (name.containsAnyOf ("/\\:") || ! (allowed.contains (name) || name.matchesWildcard ("palette-*.json", true))) continue;
            auto text = p.value.toString();
            if (name == "settings.json")
            {
                // keep this computer's Google sign-in (backups never carry it)
                auto incoming = juce::JSON::parse (text);
                const auto here = juce::JSON::parse (AppSettings::folder().getChildFile ("settings.json"));
                if (auto* o = incoming.getDynamicObject())
                    for (auto* k : { "driveClientSecret", "driveRefreshToken", "driveClientId", "driveFolderId", "driveAccount" })
                        if (here.hasProperty (k)) o->setProperty (k, here[k]);
                text = juce::JSON::toString (incoming, true);
            }
            AppSettings::folder().getChildFile (name).replaceWithText (text);
        }
        return v["what"].toString();
    }

    /** All settings back to how they come, keeping the library's own (where the rekordbox library and USB exports are,
        the stems folder), the audio device and the recordings folder. */
    inline void resetSettings (AppSettings& s)
    {
        AppSettings d;
        d.rekordboxDbPath = s.rekordboxDbPath;
        d.rekordboxDbKey = s.rekordboxDbKey;
        d.usbRoots = s.usbRoots;
        d.audioDeviceState = s.audioDeviceState;
        d.recordFolder = s.recordFolder;
        d.lamePath = s.lamePath;
        d.stemCachePath = s.stemCachePath;
        d.driveRefreshToken = s.driveRefreshToken;
        d.driveClientId = s.driveClientId;
        d.driveClientSecret = s.driveClientSecret;
        d.driveFolderId = s.driveFolderId;
        d.driveAccount = s.driveAccount;
        d.driveLastBackup = s.driveLastBackup;
        s = d;
    }

    /** Factory reset: settings (and button colours, the keyboard page's layout) back to how they come; with
        removeUserData, your palettes, phrase names, keys and controller mapping go too. Never the library. */
    inline void factoryReset (AppSettings& s, bool removeUserData)
    {
        resetSettings (s);
        s.save();
        for (auto& n : { "button-styles.json", "keyboard-view.json" }) AppSettings::folder().getChildFile (n).deleteFile();
        if (removeUserData)
            for (auto& n : userFiles()) AppSettings::folder().getChildFile (n).deleteFile();
    }
}

} // namespace orbit
