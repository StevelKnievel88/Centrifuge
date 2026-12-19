#include "DriveBackup.h"

namespace orbit
{

namespace
{
    const char* authUrl = "https://accounts.google.com/o/oauth2/v2/auth";
    const char* tokenUrl = "https://oauth2.googleapis.com/token";
    const char* scope = "https://www.googleapis.com/auth/drive.file";

    struct Response { int status = 0; juce::String body; juce::StringPairArray headers; };

    Response request (juce::URL url, const juce::String& method, const juce::String& headers, bool paramsInBody)
    {
        Response r;
        const auto opts = juce::URL::InputStreamOptions (paramsInBody ? juce::URL::ParameterHandling::inPostData : juce::URL::ParameterHandling::inAddress)
                              .withExtraHeaders (headers)
                              .withConnectionTimeoutMs (30000)
                              .withStatusCode (&r.status)
                              .withResponseHeaders (&r.headers)
                              .withHttpRequestCmd (method.isNotEmpty() ? method : juce::String (url.getPostDataAsMemoryBlock().isEmpty() ? "GET" : "POST"));
        if (auto in = url.createInputStream (opts)) r.body = in->readEntireStreamAsString();
        return r;
    }

    juce::String formEncode (const juce::StringPairArray& p)
    {
        juce::StringArray parts;
        for (int i = 0; i < p.size(); ++i)
            parts.add (juce::URL::addEscapeChars (p.getAllKeys()[i], true) + "=" + juce::URL::addEscapeChars (p.getAllValues()[i], true));
        return parts.joinIntoString ("&");
    }

    Response postForm (const juce::String& url, const juce::StringPairArray& fields)
    {
        return request (juce::URL (url).withPOSTData (formEncode (fields)), "POST", "Content-Type: application/x-www-form-urlencoded", true);
    }

    juce::String errorOf (const Response& r)
    {
        const auto v = juce::JSON::parse (r.body);
        if (v["error_description"].toString().isNotEmpty()) return v["error_description"].toString();
        if (v["error"].isObject()) return v["error"]["message"].toString();
        if (v["error"].toString().isNotEmpty()) return v["error"].toString();
        return r.status == 0 ? juce::String ("No connection to Google") : "Google said " + juce::String (r.status);
    }
}

void DriveBackup::signIn (const juce::String& clientId, const juce::String& clientSecret, std::function<void (SignInResult)> done)
{
    if (isThreadRunning()) { if (done) done ({ false, {}, {}, "Busy - try again in a moment" }); return; }
    job = {};
    job.kind = Job::signInJob;
    job.clientId = clientId.trim();
    job.clientSecret = clientSecret.trim();
    job.signInDone = std::move (done);
    startThread();
}

void DriveBackup::upload (const juce::String& clientId, const juce::String& clientSecret, const juce::String& refreshToken,
                          const juce::String& folderId, const juce::File& file, int keep, bool deleteAfter, std::function<void (UploadResult)> done)
{
    if (isThreadRunning()) { if (done) done ({ false, folderId, "A backup is already running", {} }); return; }
    job = {};
    job.kind = Job::uploadJob;
    job.clientId = clientId.trim();
    job.clientSecret = clientSecret.trim();
    job.refreshToken = refreshToken;
    job.folderId = folderId;
    job.file = file;
    job.keep = juce::jmax (1, keep);
    job.deleteAfter = deleteAfter;
    job.uploadDone = std::move (done);
    startThread();
}

void DriveBackup::run()
{
    if (job.kind == Job::signInJob) doSignIn();
    else doUpload();
    setActivity ({});
}

void DriveBackup::doSignIn()
{
    SignInResult res;
    auto finish = [this, &res]
    {
        auto cb = job.signInDone;
        juce::MessageManager::callAsync ([cb, res] { if (cb) cb (res); });
    };
    if (job.clientId.isEmpty() || job.clientSecret.isEmpty()) { res.error = "Fill in the client ID and client secret first"; finish(); return; }

    // a one-off local address for Google to send the browser back to
    juce::StreamingSocket listener;
    if (! listener.createListener (0, "127.0.0.1")) { res.error = "Couldn't open a local port for the sign-in"; finish(); return; }
    const int port = listener.getBoundPort();
    const auto redirect = "http://127.0.0.1:" + juce::String (port);
    const auto state = juce::String::toHexString (juce::Random::getSystemRandom().nextInt64());

    juce::URL url (authUrl);
    url = url.withParameter ("client_id", job.clientId).withParameter ("redirect_uri", redirect).withParameter ("response_type", "code")
             .withParameter ("scope", scope).withParameter ("access_type", "offline").withParameter ("prompt", "consent")
             .withParameter ("state", state);
    juce::MessageManager::callAsync ([url] { url.launchInDefaultBrowser(); });
    setActivity ("Waiting for you to sign in in the browser...");

    // wait (up to 5 minutes) for the browser to come back with the code
    juce::String code, denied;
    const auto until = juce::Time::getMillisecondCounter() + 5u * 60u * 1000u;
    while (code.isEmpty() && denied.isEmpty() && ! threadShouldExit() && juce::Time::getMillisecondCounter() < until)
    {
        if (listener.waitUntilReady (true, 500) <= 0) continue;
        std::unique_ptr<juce::StreamingSocket> conn (listener.waitForNextConnection());
        if (conn == nullptr) continue;
        char buf[8192] = {};
        int got = 0;
        if (conn->waitUntilReady (true, 3000) > 0) got = conn->read (buf, (int) sizeof (buf) - 1, false);
        const juce::String req (juce::CharPointer_UTF8 (buf), (size_t) juce::jmax (0, got));
        const auto target = req.fromFirstOccurrenceOf ("GET ", false, false).upToFirstOccurrenceOf (" ", false, false);
        const juce::URL back ("http://127.0.0.1" + target);
        const auto names = back.getParameterNames(), values = back.getParameterValues();
        juce::String gotState;
        for (int i = 0; i < names.size(); ++i)
        {
            if (names[i] == "code") code = values[i];
            if (names[i] == "error") denied = values[i];
            if (names[i] == "state") gotState = values[i];
        }
        if (code.isNotEmpty() && gotState != state) { code = {}; denied = "The sign-in didn't match (try again)"; }
        const juce::String page = code.isNotEmpty() ? "Centrifuge is signed in to Google Drive. You can close this tab."
                                                    : denied.isNotEmpty() ? "Sign-in didn't finish: " + denied : "Waiting for Google...";
        const juce::String html = "<html><body style='font-family:sans-serif;background:#100e1c;color:#eee;padding:40px'><h2>"
                                + page + "</h2></body></html>";
        const juce::String resp = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: "
                                + juce::String ((int) html.getNumBytesAsUTF8()) + "\r\nConnection: close\r\n\r\n" + html;
        conn->write (resp.toRawUTF8(), (int) resp.getNumBytesAsUTF8());
    }
    listener.close();
    if (code.isEmpty()) { res.error = denied.isNotEmpty() ? denied : juce::String ("Sign-in timed out"); finish(); return; }

    setActivity ("Finishing the sign-in...");
    juce::StringPairArray f;
    f.set ("code", code);
    f.set ("client_id", job.clientId);
    f.set ("client_secret", job.clientSecret);
    f.set ("redirect_uri", redirect);
    f.set ("grant_type", "authorization_code");
    const auto r = postForm (tokenUrl, f);
    const auto v = juce::JSON::parse (r.body);
    res.refreshToken = v["refresh_token"].toString();
    if (r.status != 200 || res.refreshToken.isEmpty()) { res.error = errorOf (r); finish(); return; }

    // whose Drive it is (to show in Settings)
    const auto about = request (juce::URL ("https://www.googleapis.com/drive/v3/about").withParameter ("fields", "user(emailAddress)"), {},
                                "Authorization: Bearer " + v["access_token"].toString(), false);
    res.account = juce::JSON::parse (about.body)["user"]["emailAddress"].toString();
    res.ok = true;
    finish();
}

juce::String DriveBackup::accessToken (juce::String& error)
{
    juce::StringPairArray f;
    f.set ("client_id", job.clientId);
    f.set ("client_secret", job.clientSecret);
    f.set ("refresh_token", job.refreshToken);
    f.set ("grant_type", "refresh_token");
    const auto r = postForm (tokenUrl, f);
    const auto token = juce::JSON::parse (r.body)["access_token"].toString();
    if (r.status != 200 || token.isEmpty()) error = "Google sign-in: " + errorOf (r);
    return token;
}

void DriveBackup::doUpload()
{
    UploadResult res;
    res.folderId = job.folderId;
    res.fileName = job.file.getFileName();
    auto finish = [this, &res]
    {
        if (job.deleteAfter) job.file.deleteFile();
        auto cb = job.uploadDone;
        juce::MessageManager::callAsync ([cb, res] { if (cb) cb (res); });
    };
    if (job.refreshToken.isEmpty()) { res.error = "Not signed in to Google Drive"; finish(); return; }
    setActivity ("Signing in to Google...");
    juce::String err;
    const auto token = accessToken (err);
    if (token.isEmpty()) { res.error = err; finish(); return; }
    const auto auth = "Authorization: Bearer " + token;

    // the backup folder: still there? otherwise make one
    if (res.folderId.isNotEmpty())
    {
        const auto r = request (juce::URL ("https://www.googleapis.com/drive/v3/files/" + res.folderId).withParameter ("fields", "id,trashed"), {}, auth, false);
        if (r.status != 200 || (bool) juce::JSON::parse (r.body)["trashed"]) res.folderId = {};
    }
    if (res.folderId.isEmpty())
    {
        setActivity ("Making the Centrifuge Backups folder...");
        auto* meta = new juce::DynamicObject();
        meta->setProperty ("name", "Centrifuge Backups");
        meta->setProperty ("mimeType", "application/vnd.google-apps.folder");
        const auto r = request (juce::URL ("https://www.googleapis.com/drive/v3/files").withPOSTData (juce::JSON::toString (juce::var (meta))),
                                "POST", auth + "\r\nContent-Type: application/json; charset=UTF-8", true);
        res.folderId = juce::JSON::parse (r.body)["id"].toString();
        if (res.folderId.isEmpty()) { res.error = "Couldn't make the Drive folder: " + errorOf (r); finish(); return; }
    }

    // a resumable upload: the metadata first, then the file in one go
    setActivity ("Uploading " + job.file.getFileName() + "...");
    auto* meta = new juce::DynamicObject();
    meta->setProperty ("name", job.file.getFileName());
    juce::Array<juce::var> parents;
    parents.add (res.folderId);
    meta->setProperty ("parents", parents);
    const auto start = request (juce::URL ("https://www.googleapis.com/upload/drive/v3/files").withParameter ("uploadType", "resumable")
                                    .withPOSTData (juce::JSON::toString (juce::var (meta))),
                                "POST", auth + "\r\nContent-Type: application/json; charset=UTF-8\r\nX-Upload-Content-Type: application/zip"
                                        + "\r\nX-Upload-Content-Length: " + juce::String (job.file.getSize()), false);
    juce::String location;
    for (int i = 0; i < start.headers.size(); ++i)
        if (start.headers.getAllKeys()[i].equalsIgnoreCase ("location")) location = start.headers.getAllValues()[i];
    if (location.isEmpty()) { res.error = "Couldn't start the upload: " + errorOf (start); finish(); return; }
    juce::MemoryBlock data;
    if (! job.file.loadFileAsData (data)) { res.error = "Couldn't read " + job.file.getFullPathName(); finish(); return; }
    const auto put = request (juce::URL (location).withPOSTData (data), "PUT", auth + "\r\nContent-Type: application/zip", false);
    if (put.status != 200 && put.status != 201) { res.error = "Upload failed: " + errorOf (put); finish(); return; }

    // keep the newest `keep` backups
    setActivity ("Tidying old backups...");
    const auto list = request (juce::URL ("https://www.googleapis.com/drive/v3/files")
                                   .withParameter ("q", "'" + res.folderId + "' in parents and trashed = false")
                                   .withParameter ("orderBy", "createdTime desc").withParameter ("fields", "files(id,name)")
                                   .withParameter ("pageSize", "200"), {}, auth, false);
    if (auto* files = juce::JSON::parse (list.body)["files"].getArray())
        for (int i = job.keep; i < files->size(); ++i)
            request (juce::URL ("https://www.googleapis.com/drive/v3/files/" + (*files)[i]["id"].toString()), "DELETE", auth, false);
    res.ok = true;
    finish();
}

} // namespace orbit
