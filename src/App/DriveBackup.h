#pragma once
#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include <functional>

namespace orbit
{

/** Backs Centrifuge up to Google Drive through the Drive API, with your own Google Cloud OAuth client (desktop app
    type). Sign-in runs in your browser and comes back to a one-off local address (127.0.0.1); only the refresh
    token is kept (in settings.json, never in backups). Uses the drive.file scope: Centrifuge sees only the files it
    made. Everything runs on its own thread; results come back on the message thread. */
class DriveBackup : private juce::Thread
{
public:
    DriveBackup() : juce::Thread ("Drive backup") {}
    ~DriveBackup() override { stopThread (8000); }

    struct SignInResult { bool ok = false; juce::String refreshToken, account, error; };
    /** Opens the browser to sign in; done is called with the result (message thread). */
    void signIn (const juce::String& clientId, const juce::String& clientSecret, std::function<void (SignInResult)> done);

    struct UploadResult { bool ok = false; juce::String folderId, error, fileName; };
    /** Uploads `file` into the backup folder (made if needed), then keeps only the newest `keep` backups there.
        deleteAfter: the local file goes once it's up (or failed). */
    void upload (const juce::String& clientId, const juce::String& clientSecret, const juce::String& refreshToken,
                 const juce::String& folderId, const juce::File& file, int keep, bool deleteAfter, std::function<void (UploadResult)> done);

    bool isBusy() const { return isThreadRunning(); }
    juce::String getActivity() const { const juce::ScopedLock sl (lock); return activity; }

private:
    void run() override;
    void setActivity (const juce::String& s) { const juce::ScopedLock sl (lock); activity = s; }

    struct Job
    {
        enum Kind { signInJob, uploadJob } kind = signInJob;
        juce::String clientId, clientSecret, refreshToken, folderId;
        juce::File file;
        int keep = 10;
        bool deleteAfter = false;
        std::function<void (SignInResult)> signInDone;
        std::function<void (UploadResult)> uploadDone;
    };
    Job job;
    juce::CriticalSection lock;
    juce::String activity;

    void doSignIn();
    void doUpload();
    juce::String accessToken (juce::String& error);
};

} // namespace orbit
