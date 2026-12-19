#pragma once
#include "../App/AppSettings.h"
#include "../Audio/AudioEngine.h"
#include <juce_audio_utils/juce_audio_utils.h>

namespace orbit
{

class SettingsView : public juce::Component
{
public:
    /** stemsOnly: just the STEMS section (shown on the Stems page); otherwise everything else. */
    SettingsView (AppSettings& settings, AudioEngine& engine, std::function<void()> onChanged,
                  std::function<void()> onReloadLibrary, bool stemsOnly = false);
    int preferredHeight() const;
    ~SettingsView() override;

    void resized() override;
    void paint (juce::Graphics&) override;
    void refreshRouting();
    void refreshValues();
    /** Scrolls to a section (unfolding it), e.g. "COLOUR PALETTES". */
    void showSection (const juce::String& title);
    /** Laptop mode: the XDJ-XZ screen link's status, shown under its switch. */
    inline static std::function<juce::String()> xzScreenStatus;

    /** Actions the BACKUP AND RESET and GOOGLE DRIVE BACKUP sections hand to the app. */
    struct Hooks
    {
        std::function<void (int what)> exportSettings;   // 1 settings, 2 your things, 3 both
        std::function<void()> importSettings, resetAll, driveSignIn, driveSignOut, driveBackupNow;
        std::function<void (bool removeUserData)> factoryReset;
        std::function<juce::String()> driveStatus;
    };
    inline static Hooks hooks;

    /** Builds the page again from the settings (after a section reset). */
    void rebuild();

private:
    class Content;
    std::unique_ptr<Content> content;
    juce::Viewport viewport;
    AppSettings& settingsRef;
    AudioEngine& engineRef;
    std::function<void()> changedFn, reloadFn;
    bool stemsOnlyPage = false;
};

} // namespace orbit
