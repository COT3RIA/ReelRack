#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_video/juce_video.h>
#include "Recorder.h"
#include "Capture.h"
#include "Themes.h"

namespace
{
    constexpr int kWidth = 1080, kHeight = 1920;
    constexpr int kScreenH = 1152, kCamH = 768; // 3/5 and 2/5
    constexpr int kCamFileW = 1280, kCamFileH = 720; // camera / video file in "two files" mode

    void copyBGRA (const uint8_t* source, juce::Image& target, int top, int width, int height)
    {
        juce::Image::BitmapData data (target, juce::Image::BitmapData::readWrite);
        for (int y = 0; y < height; ++y)
        {
            auto* out = data.getLinePointer (top + y);
            const auto* in = source + (size_t) y * (size_t) width * 4;
            for (int x = 0; x < width; ++x, out += data.pixelStride, in += 4)
            {
                out[0] = in[0]; out[1] = in[1]; out[2] = in[2];
            }
        }
    }

    juce::File outputFolder()
    {
        return juce::File::getSpecialLocation (juce::File::userMoviesDirectory).getChildFile ("COTERIA ReelRec");
    }

    // Both layouts use the same local timestamp. Ignore the current take and AVI continuation parts.
    juce::File latestRecording (const juce::File& root, const juce::File& busy)
    {
        juce::File latest;
        juce::String newest;
        const auto exports = root.getChildFile ("Exports");
        for (const auto& clip : exports.findChildFiles (juce::File::findFiles, false, "ReelRec 20*-*-* *"))
        {
            if (! clip.hasFileExtension ("mp4;avi") || clip.withFileExtension (".avi") == busy)
                continue;
            const auto stamp = clip.getFileNameWithoutExtension().substring (8);
            if (stamp.contains ("_part") || stamp.compareNatural (newest) <= 0 || clip.getSize() == 0)
                continue;
            latest = clip;
            newest = stamp;
        }

        for (const auto& dir : root.getChildFile ("Sessions").findChildFiles (juce::File::findDirectories, false, "20*-*-* *"))
        {
            const auto stamp = dir.getFileName();
            if (stamp.compareNatural (newest) <= 0 || dir.getChildFile ("Screen.avi") == busy)
                continue;
            if (dir.getChildFile ("Screen.mp4").getSize() == 0 && dir.getChildFile ("Screen.avi").getSize() == 0)
                continue;
            latest = dir;
            newest = stamp;
        }
        return latest;
    }
}

// Where FFmpeg lives: the installer puts it next to the plugin data, Homebrew copies are used as a fallback
static juce::String ffmpegPath()
{
   #if JUCE_WINDOWS
    const juce::File installed ("C:\\ffmpeg\\bin\\ffmpeg.exe");
    return installed.existsAsFile() ? installed.getFullPathName() : juce::String ("ffmpeg");
   #else
    for (auto* candidate : { "/Library/Application Support/COTERIA/ReelRec/ffmpeg", "/opt/homebrew/bin/ffmpeg", "/usr/local/bin/ffmpeg" })
    {
        const juce::File file (candidate);
        if (file.existsAsFile()) return file.getFullPathName();
    }
    return "ffmpeg";
   #endif
}

// Windows Media Foundation and macOS AVFoundation cannot play GIF, so FFmpeg turns it into a small MP4 once
static juce::File gifToVideo (const juce::File& gif)
{
    auto folder = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                      #if JUCE_MAC
                       .getChildFile ("Application Support")
                      #endif
                       .getChildFile ("ReelRec");
    folder.createDirectory();
    auto mp4 = folder.getChildFile (gif.getFileNameWithoutExtension() + "_"
                   + juce::String::toHexString (gif.getFullPathName().hashCode64()
                                                + gif.getLastModificationTime().toMilliseconds()) + ".mp4");
    if (mp4.getSize() > 0) return mp4;

    juce::StringArray command { ffmpegPath(),
                                "-y", "-loglevel", "error", "-nostdin", "-i", gif.getFullPathName(),
                                "-vf", "scale=720:-2:flags=lanczos", "-c:v", "libx264", "-pix_fmt", "yuv420p",
                                "-an", mp4.getFullPathName() };
    juce::ChildProcess process;
    if (process.start (command))
    {
        process.readAllProcessOutput();
        process.waitForProcessToFinish (30000);
        if (process.getExitCode() == 0 && mp4.getSize() > 0) return mp4;
    }
    mp4.deleteFile();
    return {};
}

// Turns the recorded AVI into MP4 with FFmpeg; the AVI stays if that fails
class Converter : public juce::Thread
{
public:
    Converter() : juce::Thread ("ReelRec mp4") {}
    ~Converter() override { stopThread (-1); }

    void convert (const juce::File& aviFile, const juce::File& secondAvi = {})
    {
        stopThread (-1);
        sources.clear();
        sources.add (aviFile);
        if (secondAvi != juce::File()) sources.add (secondAvi);
        result = 0;
        startThread();
    }
    std::atomic<int> result { 0 }; // 1 = mp4 ready, 2 = avi kept

    void run() override
    {
        juce::Array<juce::File> parts;
        for (auto& source : sources)
        {
            parts.add (source);
            source.getParentDirectory().findChildFiles (parts, juce::File::findFiles, false,
                                                        source.getFileNameWithoutExtension() + "_part*.avi");
        }
        bool all = ! parts.isEmpty();

        for (auto& avi : parts)
        {
            auto mp4 = avi.withFileExtension (".mp4");
            juce::StringArray command { ffmpegPath(),
                                        "-y", "-loglevel", "error", "-nostdin", "-i", avi.getFullPathName(),
                                        "-c:v", "libx264", "-preset", "veryfast", "-crf", "20", "-pix_fmt", "yuv420p" };
            if (sources.size() == 2)
                command.add ("-an");
            else
                command.addArray (juce::StringArray { "-c:a", "aac", "-b:a", "320k" });
            command.add (mp4.getFullPathName());
            juce::ChildProcess process;
            bool ok = process.start (command);
            if (ok)
            {
                process.readAllProcessOutput();
                process.waitForProcessToFinish (10000);
                ok = process.getExitCode() == 0 && mp4.getSize() > 0;
            }
            if (ok) avi.deleteFile();
            all = all && ok;
        }
        result = all ? 1 : 2;
    }

private:
    juce::Array<juce::File> sources;
};

// Lives in the processor, so recording goes on when the plugin window is closed
class Engine : private juce::Thread, private juce::CameraDevice::Listener, private juce::Timer
{
public:
    Engine() : juce::Thread ("ReelRec composer") {}
    ~Engine() override
    {
        stopTimer();
        sync = false;
        stopRecording();
        stopThread (5000);
        closeCamera();
    }

    HostAudioCapture hostAudio;
    std::atomic<bool> useVideo { false }, camOnTop { false }, fill { true };
    std::atomic<bool> separate { false }; // record the screen and the camera as two synchronised files
    juce::String cameraName;
    int offsetMs = 0;
    juce::String status { "Ready" };
    bool editorOpen = false;
    std::atomic<bool> sync { false }, hostPlaying { false };
    std::atomic<bool> openAfterRecording { true };
    int editorWidth = 360;
    int theme = 6;
    bool pinned = false;
    int language = juce::SystemStats::getUserLanguage().startsWithIgnoreCase ("ru") ? 1 : 0;

    // screen area as fractions of the primary display
    void setArea (juce::Rectangle<double> a) { const juce::ScopedLock sl (lock); area = a; }
    juce::Rectangle<double> getArea() const  { const juce::ScopedLock sl (lock); return area; }

    void setVideoPath (const juce::String& p) { const juce::ScopedLock sl (lock); videoPath = p; }
    juce::String getVideoPath() const         { const juce::ScopedLock sl (lock); return videoPath; }
    juce::Image getPreview() const            { const juce::ScopedLock sl (lock); return preview; }
    bool isRecording() const                  { return recording; }

    juce::File lastRecording() const
    {
        return latestRecording (outputFolder(), recording || converter.isThreadRunning() ? file : juce::File());
    }

    void open()
    {
        editorOpen = true;
        if (camera == nullptr) openCamera (cameraName);
        startThread();
        startTimer (10);
    }

    void close()
    {
        editorOpen = false;
        releaseIfIdle();
    }

    void openCamera (const juce::String& name)
    {
        closeCamera();
        gotFrame = false;
        lastFrameMs = juce::Time::getMillisecondCounter();
        if (! recording) status = "Opening camera...";
        const auto names = juce::CameraDevice::getAvailableDevices();
        if (names.isEmpty()) { status = "No cameras found"; return; }
        const int index = juce::jmax (0, names.indexOf (name));
        cameraName = names[index];
        const int generation = ++openGeneration;
        juce::WeakReference<Engine> safe (this);

        juce::CameraDevice::openDeviceAsync (index,
            [safe, generation] (juce::CameraDevice* device, const juce::String& error)
            {
                std::unique_ptr<juce::CameraDevice> owned (device);
                if (safe == nullptr || generation != safe->openGeneration) return;
                if (owned == nullptr) { safe->status = "Camera error: " + error; return; }
                safe->camera = std::move (owned);
                safe->lastFrameMs = juce::Time::getMillisecondCounter();
                safe->camera->addListener (safe.get());
            },
            320, 240, 1280, 720, true);
    }

    // Size of the screen-only file: the shape of the selected area, long side 1920, even numbers (H.264 needs them)
    juce::Point<int> screenFileSize() const
    {
        if (fill.load()) return { kWidth * 1920 / kScreenH, 1920 };
        double displayAspect = 16.0 / 9.0;
        if (auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
            if (display->totalArea.getHeight() > 0)
                displayAspect = (double) display->totalArea.getWidth() / (double) display->totalArea.getHeight();

        const auto a = getArea();
        const double aspect = juce::jlimit (0.25, 4.0, (a.getWidth() * displayAspect) / juce::jmax (0.01, a.getHeight()));
        int w = 1920, h = 1920;
        if (aspect >= 1.0) h = juce::roundToInt (1920.0 / aspect); else w = juce::roundToInt (1920.0 * aspect);
        return { juce::jmax (2, w & ~1), juce::jmax (2, h & ~1) };
    }

    void startRecording()
    {
        if (recording) return;
        if (converter.isThreadRunning()) { status = "Wait, saving the previous video"; return; }
        if (hostAudio.getSampleRate() <= 0.0) { status = "No DAW audio yet, press Play once"; return; }

        poll(); // Finish any pending notification before replacing the previous file path.
        const auto stamp = juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H-%M-%S");
        const bool twoFiles = separate.load();
        auto folder = outputFolder().getChildFile (twoFiles ? "Sessions" : "Exports");
        if (twoFiles)
            folder = folder.getNonexistentChildFile (stamp, "", true);
        if (folder.createDirectory().failed()) { status = "Cannot create recording folder"; return; }
        if (twoFiles)
            file = folder.getChildFile ("Screen.avi");
        else
        {
            const auto base = "ReelRec " + stamp;
            file = folder.getChildFile (base + ".avi");
            for (int i = 2; file.exists() || file.withFileExtension (".mp4").exists(); ++i)
                file = folder.getChildFile (base + " (" + juce::String (i) + ").avi");
        }
        fileCam = twoFiles ? folder.getChildFile ("Camera.avi") : juce::File();

        AudioSettings audio;
        audio.source = AudioSettings::Source::host;
        audio.host = &hostAudio;
        audio.offsetMs = offsetMs;

        auto next = std::make_unique<AvRecorder>();
        const auto size = screenFileSize();
        const auto error = twoFiles ? next->start (AvRecorder::Mode::aviWithAudio, file, size.x, size.y, audio,
                                                   fileCam, kCamFileW, kCamFileH)
                                    : next->start (AvRecorder::Mode::aviWithAudio, file, kWidth, kHeight, audio);
        if (error.isNotEmpty()) { status = error; return; }
        recW = size.x;
        recH = size.y;
        recSeparate = twoFiles;

        {
            const juce::ScopedLock sl (lock);
            recorder = std::move (next);
            ++session; // makes "My video" start from the beginning
        }
        byTransport = false;
        recording = true;
        status = "REC";
        startThread();
    }

    void stopRecording()
    {
        if (! recording) return;
        recording = false;
        std::unique_ptr<AvRecorder> finished;
        {
            const juce::ScopedLock sl (lock);
            finished = std::move (recorder);
        }
        finished->stop();
        const bool failed = finished->hasFailed();
        if (! failed) converter.convert (file, recSeparate ? fileCam : juce::File());
        status = failed ? "Write error (disk full?)" : "Making MP4...";
        releaseIfIdle();
    }

    void poll()
    {
        if (const int r = converter.result.exchange (0))
        {
            status = recSeparate ? "Saved to Sessions" : "Saved to Exports";
            if (r != 1) status = recSeparate ? "AVI in Sessions (FFmpeg failed)" : "AVI in Exports (FFmpeg failed)";
            if (openAfterRecording.load())
                file.getParentDirectory().startAsProcess();
        }
    }

private:
    void releaseIfIdle()
    {
        if (! editorOpen && ! recording && ! sync) { stopThread (5000); closeCamera(); }
    }

    void timerCallback() override
    {
        const bool playing = hostPlaying;
        if (sync && playing && ! wasPlaying && ! recording)
        {
            startRecording();
            byTransport = recording.load();
        }
        else if (! playing && wasPlaying && recording && byTransport)
        {
            stopRecording();
        }
        wasPlaying = playing;
        poll();

        if (gotFrame && status == "Opening camera...") status = "Ready";

        // reconnect a webcam that stopped sending frames
        const auto silent = juce::Time::getMillisecondCounter() - lastFrameMs.load();
        if (! useVideo && (editorOpen || recording || sync) && silent > (gotFrame ? 4000u : 20000u)) // slow cameras need time for the first frame
            openCamera (cameraName);
    }

    void closeCamera()
    {
        ++openGeneration;
        if (camera != nullptr)
        {
            camera->removeListener (this);
            camera.reset();
        }
        const juce::ScopedLock sl (lock);
        cameraFrame = {};
    }

    void imageReceived (const juce::Image& image) override
    {
        auto copy = image.createCopy();
        lastFrameMs = juce::Time::getMillisecondCounter();
        gotFrame = true;
        const juce::ScopedLock sl (lock);
        cameraFrame = copy;
    }

    void run() override
    {
        cap::Screen screen;
        std::unique_ptr<cap::Video> video;
        juce::String openedPath;
        juce::Image videoFrame;
        std::vector<uint8_t> pixels;
        double videoStart = 0.0;

        int seenSession = session;

        while (! threadShouldExit())
        {
            const double began = juce::Time::getMillisecondCounterHiRes();
            const int current = session;
            if (current != seenSession)
            {
                seenSession = current;
                video.reset();
                openedPath = {};
            }
            juce::Image canvas (juce::Image::RGB, kWidth, kHeight, true, juce::SoftwareImageType());
            const bool onTop = camOnTop;
            const int screenY = onTop ? kCamH : 0, camY = onTop ? 0 : kScreenH;

            const auto part = getArea();
            if (! screen.permitted())
            {
                if (! recording) status = "Allow Screen Recording for your DAW in System Settings";
            }
            else if (status == "Allow Screen Recording for your DAW in System Settings")
                status = "Ready";
            juce::Image screenImage, cameraImage;
            const bool twoFiles = recording && recSeparate;
            if (twoFiles)
            {
                // Capture once, so the file and preview share the exact same pixels and crop.
                const int sw = recW, sh = recH;
                screenImage = juce::Image (juce::Image::RGB, sw, sh, true, juce::SoftwareImageType());
                if (const auto* grabbed = screen.grab (sw, sh, fill, part.getX(), part.getY(), part.getWidth(), part.getHeight()))
                    copyBGRA (grabbed, screenImage, 0, sw, sh);
                juce::Graphics g (canvas);
                g.drawImageWithin (screenImage, 0, screenY, kWidth, kScreenH, juce::RectanglePlacement::centred);
            }
            else if (const auto* grabbed = screen.grab (kWidth, kScreenH, fill, part.getX(), part.getY(), part.getWidth(), part.getHeight()))
                copyBGRA (grabbed, canvas, screenY, kWidth, kScreenH);

            juce::Image source;

            if (useVideo)
            {
                const auto path = getVideoPath();
                if (path != openedPath)
                {
                    video.reset();
                    videoFrame = {};
                    openedPath = path;
                    if (path.isNotEmpty())
                        video = std::make_unique<cap::Video> (path.toStdString());
                    videoStart = began;
                }

                int w = 0, h = 0;
                if (video != nullptr && video->read (recording ? (began - videoStart) / 1000.0 : 0.0, pixels, w, h))
                {
                    videoFrame = juce::Image (juce::Image::RGB, w, h, false, juce::SoftwareImageType());
                    copyBGRA (pixels.data(), videoFrame, 0, w, h);
                }
                source = videoFrame;
            }
            else
            {
                const juce::ScopedLock sl (lock);
                source = cameraFrame;
            }

            if (source.isValid())
            {
                juce::Graphics g (canvas);
                g.reduceClipRegion (0, camY, kWidth, kCamH);
                g.drawImage (source, juce::Rectangle<float> (0.0f, (float) camY, (float) kWidth, (float) kCamH),
                             juce::RectanglePlacement (juce::RectanglePlacement::fillDestination));
            }

            if (twoFiles)
            {
                cameraImage = juce::Image (juce::Image::RGB, kCamFileW, kCamFileH, true, juce::SoftwareImageType());
                if (source.isValid())
                {
                    juce::Graphics g (cameraImage);
                    g.drawImage (source, juce::Rectangle<float> (0.0f, 0.0f, (float) kCamFileW, (float) kCamFileH),
                                 juce::RectanglePlacement (juce::RectanglePlacement::centred));
                }
            }

            {
                const juce::ScopedLock sl (lock);
                preview = canvas;
                if (recorder != nullptr && current == session)
                {
                    if (recSeparate)
                    {
                        if (screenImage.isValid() && cameraImage.isValid())
                        {
                            recorder->pushFrame (screenImage, cameraImage);
                        }
                    }
                    else
                        recorder->pushFrame (canvas);
                }
            }

            const int spent = (int) (juce::Time::getMillisecondCounterHiRes() - began);
            wait (juce::jmax (2, 33 - spent));
        }
    }

    mutable juce::CriticalSection lock;
    std::unique_ptr<juce::CameraDevice> camera;
    std::unique_ptr<AvRecorder> recorder;
    juce::Image cameraFrame, preview;
    juce::String videoPath;
    juce::File file, fileCam;
    Converter converter;
    std::atomic<bool> recording { false }, recSeparate { false };
    std::atomic<int> recW { 1920 }, recH { 1080 };
    std::atomic<int> session { 0 };
    std::atomic<juce::uint32> lastFrameMs { 0 };
    std::atomic<bool> gotFrame { false };
    juce::Rectangle<double> area { 0.0, 0.0, 1.0, 1.0 };
    bool byTransport = false, wasPlaying = false;
    int openGeneration = 0;

    JUCE_DECLARE_WEAK_REFERENCEABLE (Engine)
};

class Processor : public juce::AudioProcessor
{
public:
    Processor() : AudioProcessor (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo(), true)
                                                   .withOutput ("Out", juce::AudioChannelSet::stereo(), true)) {}
    Engine engine;

    void prepareToPlay (double rate, int) override { engine.hostAudio.setSampleRate (rate); }
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override
    {
        return l.getMainInputChannelSet() == juce::AudioChannelSet::stereo()
            && l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
    }
    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        if (auto* head = getPlayHead())
            if (auto position = head->getPosition())
                engine.hostPlaying = position->getIsPlaying();
        engine.hostAudio.push (buffer);
    }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "ReelRec"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& m) override
    {
        juce::XmlElement x ("ReelRec");
        x.setAttribute ("camera", engine.cameraName);
        x.setAttribute ("video", engine.getVideoPath());
        x.setAttribute ("useVideo", engine.useVideo.load());
        x.setAttribute ("camOnTop", engine.camOnTop.load());
        x.setAttribute ("fill", engine.fill.load());
        x.setAttribute ("separate", engine.separate.load());
        x.setAttribute ("offset", engine.offsetMs);
        const auto a = engine.getArea();
        x.setAttribute ("ax", a.getX());     x.setAttribute ("ay", a.getY());
        x.setAttribute ("aw", a.getWidth()); x.setAttribute ("ah", a.getHeight());
        x.setAttribute ("sync", engine.sync.load());
        x.setAttribute ("openAfterRecording", engine.openAfterRecording.load());
        x.setAttribute ("size", engine.editorWidth);
        x.setAttribute ("theme", engine.theme);
        x.setAttribute ("pinned", engine.pinned);
        x.setAttribute ("lang", engine.language);
        copyXmlToBinary (x, m);
    }
    void setStateInformation (const void* d, int n) override
    {
        if (auto x = getXmlFromBinary (d, n))
        {
            engine.cameraName = x->getStringAttribute ("camera");
            engine.setVideoPath (x->getStringAttribute ("video"));
            engine.useVideo = x->getBoolAttribute ("useVideo");
            engine.camOnTop = x->getBoolAttribute ("camOnTop");
            engine.fill = x->getBoolAttribute ("fill", true);
            engine.separate = x->getBoolAttribute ("separate", false);
            engine.offsetMs = x->getIntAttribute ("offset");
            engine.setArea ({ x->getDoubleAttribute ("ax"), x->getDoubleAttribute ("ay"),
                              x->getDoubleAttribute ("aw", 1.0), x->getDoubleAttribute ("ah", 1.0) });
            engine.sync = x->getBoolAttribute ("sync");
            engine.openAfterRecording = x->getBoolAttribute ("openAfterRecording", true);
            engine.theme = juce::jlimit (0, 6, x->getIntAttribute ("theme", 6));
            engine.pinned = x->getBoolAttribute ("pinned", false);
            engine.language = juce::jlimit (0, 1, x->getIntAttribute ("lang", engine.language));
            engine.editorWidth = juce::jlimit (270, 720, x->getIntAttribute ("size", 360));
        }
    }
};

// Full-screen layer for dragging out the area to record
class AreaPicker : public juce::Component
{
public:
    AreaPicker (bool keepShape, juce::String hintText, std::function<void (juce::Rectangle<double>)> callback)
        : locked (keepShape), hint (hintText), done (std::move (callback))
    {
        setOpaque (false);
        setWantsKeyboardFocus (true);
        setMouseCursor (juce::MouseCursor::CrosshairCursor);
        if (auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
            setBounds (display->totalArea);
        addToDesktop (juce::ComponentPeer::windowIsTemporary);
        setAlwaysOnTop (true);
        setVisible (true);
        grabKeyboardFocus();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colours::black.withAlpha (0.35f));
        g.setColour (juce::Colours::white);
        g.drawRect (selection, 2);
        g.setFont (22.0f);
        g.drawText (hint, getLocalBounds().removeFromTop (80),
                    juce::Justification::centred);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        const auto start = e.getMouseDownPosition();
        int w = std::abs (e.x - start.x), h = std::abs (e.y - start.y);
        if (locked) h = w * kScreenH / kWidth; // same shape as the 3/5 slot
        selection = { e.x < start.x ? start.x - w : start.x, e.y < start.y ? start.y - h : start.y, w, h };
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        const auto s = selection.getIntersection (getLocalBounds());
        if (s.getWidth() < 50 || s.getHeight() < 50) return;
        auto screenArea = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay() != nullptr
                              ? juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()->totalArea
                              : getBounds();
        const auto global = s + getScreenPosition();
        finish ({ (global.getX() - screenArea.getX()) / (double) screenArea.getWidth(),
                  (global.getY() - screenArea.getY()) / (double) screenArea.getHeight(),
                  global.getWidth() / (double) screenArea.getWidth(),
                  global.getHeight() / (double) screenArea.getHeight() });
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key != juce::KeyPress::escapeKey) return false;
        finish ({});
        return true;
    }

private:
    // the owner deletes this component, so the callback runs later
    void finish (juce::Rectangle<double> result)
    {
        juce::MessageManager::callAsync ([callback = done, result] { callback (result); });
    }

    bool locked;
    juce::String hint;
    std::function<void (juce::Rectangle<double>)> done;
    juce::Rectangle<int> selection;
};

class Editor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit Editor (Processor& p) : AudioProcessorEditor (p), engine (p.engine)
    {
        look.load (engine.theme);
        setLookAndFeel (&look);
        addAndMakeVisible (panel);
        for (auto* c : items())
            panel.addAndMakeVisible (c);

        themes.onChange = [this]
        {
            engine.theme = themes.getSelectedId() - 1;
            look.load (engine.theme);
            sendLookAndFeelChange();
            repaint();
        };
        record.setName ("record");

        source.onChange = [this] { engine.useVideo = source.getSelectedId() == 2; resized(); };

        engine.open();
        refreshCameras();
        cameras.onChange = [this] { engine.openCamera (cameras.getText()); };
        reload.onClick = [this] { refreshCameras(); engine.openCamera (engine.cameraName); };

        choose.onClick = [this]
        {
            chooser = std::make_unique<juce::FileChooser> ("Video", juce::File(), 
                                                           #if JUCE_WINDOWS
                                                            "*.mp4;*.mov;*.wmv;*.avi;*.gif"
                                                           #else
                                                            "*.mp4;*.mov;*.m4v;*.gif"
                                                           #endif
                                                            );
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                [this] (const juce::FileChooser& fc)
                {
                    auto picked = fc.getResult();
                    if (! picked.existsAsFile()) return;
                    if (picked.hasFileExtension ("gif"))
                    {
                        picked = gifToVideo (picked);
                        if (picked == juce::File()) { engine.status = "Could not open this GIF"; return; }
                    }
                    engine.setVideoPath (picked.getFullPathName());
                    source.setSelectedId (2);
                });
        };

        position.onChange = [this] { engine.camOnTop = position.getSelectedId() == 2; };
        recMode.onChange = [this] { engine.separate = recMode.getSelectedId() == 2; };

        selectArea.onClick = [this]
        {
            juce::Component::SafePointer<Editor> safe (this);
            picker = std::make_unique<AreaPicker> (engine.fill.load(),
                tr ("Drag to select the area. Esc = cancel", "Выделите область мышью. Esc = отмена"), [safe] (juce::Rectangle<double> result)
            {
                if (safe == nullptr) return;
                if (! result.isEmpty()) safe->engine.setArea (result);
                safe->picker.reset();
            });
        };
        fullScreen.onClick = [this] { engine.setArea ({ 0.0, 0.0, 1.0, 1.0 }); };

        fill.setToggleState (engine.fill, juce::dontSendNotification);
        fill.onClick = [this] { engine.fill = fill.getToggleState(); };

        sync.setToggleState (engine.sync, juce::dontSendNotification);
        sync.onClick = [this] { engine.sync = sync.getToggleState(); };
        openFolder.setToggleState (engine.openAfterRecording.load(), juce::dontSendNotification);
        openFolder.onClick = [this] { engine.openAfterRecording = openFolder.getToggleState(); };

        offset.setRange (-2000, 2000, 10);
        offset.setValue (engine.offsetMs, juce::dontSendNotification);
        offset.onValueChange = [this] { engine.offsetMs = (int) offset.getValue(); };

        record.onClick = [this] { engine.isRecording() ? engine.stopRecording() : engine.startRecording(); };
        folders.setName ("recordingFolders");
        folders.onClick = [this] { showFolders(); };
        status.setJustificationType (juce::Justification::centred);

        offset.setTextBoxStyle (juce::Slider::TextBoxRight, false, 44, 24);

        pin.setClickingTogglesState (true);
        pin.setToggleState (engine.pinned, juce::dontSendNotification);
        pin.onClick = [this] { engine.pinned = pin.getToggleState(); };
        lang.onClick = [this] { engine.language = 1 - engine.language; applyLanguage(); };
        buildStamp.setText (juce::String ("ReelRec 0.7.3  build ") + __DATE__ + " " + __TIME__, juce::dontSendNotification);
        buildStamp.setJustificationType (juce::Justification::centred);
        buildStamp.setFont (juce::FontOptions (10.0f));
        buildStamp.setAlpha (0.55f);
        applyLanguage();

        const int width = engine.editorWidth;
        setResizable (true, true);
        setResizeLimits (270, 480, 720, 1280);
        getConstrainer()->setFixedAspectRatio (9.0 / 16.0);
        setSize (width, width * 16 / 9);
        showUntilMs = juce::Time::getMillisecondCounter() + 3000;
        startTimerHz (30);
    }

    ~Editor() override { stopTimer(); picker.reset(); setLookAndFeel (nullptr); engine.close(); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colours::black);
        const auto image = engine.getPreview();
        if (image.isValid())
            g.drawImage (image, getLocalBounds().toFloat());

        if (engine.isRecording())
        {
            g.setColour (juce::Colours::red);
            g.fillEllipse ((float) getWidth() - 26.0f, (float) getHeight() - 26.0f, 14.0f, 14.0f);
        }
    }

    // Scale the settings panel with the preview.
    void resized() override
    {
        engine.editorWidth = getWidth();
        const float scale = (float) (getWidth() - 12) / 360.0f;
        // one shared row under the mode switch: camera + reload (webcam) or choose file (video)
        const bool videoMode = engine.useVideo;
        const int d = 14;
        panel.setBounds (0, 0, 360, 502 - d);
        panel.setTransform (juce::AffineTransform::scale (scale).translated (6.0f, 6.0f));

        lang.setBounds (16, 8, 112, 24);
        pin.setBounds (232, 8, 112, 24);
        source.setBounds (16, 36, 328, 32);
        cameras.setVisible (! videoMode);
        reload.setVisible (! videoMode);
        choose.setVisible (videoMode);
        cameras.setBounds (16, 76, 210, 32);
        reload.setBounds (232, 76, 112, 32);
        choose.setBounds (16, 76, 328, 32);
        position.setBounds (16, 116, 328, 32);
        selectArea.setBounds (16, 156, 160, 32);
        fullScreen.setBounds (184, 156, 160, 32);
        fill.setBounds (16, 202, 328, 24);
        sync.setBounds (16, 228, 328, 24);
        openFolder.setBounds (16, 254, 328, 24);
        offsetLabel.setBounds (12, 304 - d, 130, 24);
        offset.setBounds (140, 304 - d, 204, 24);
        recMode.setBounds (16, 336 - d, 328, 32);
        record.setBounds (16, 378 - d, 276, 36);
        folders.setBounds (300, 378 - d, 44, 36);
        themes.setBounds (16, 422 - d, 328, 32);
        status.setBounds (16, 456 - d, 328, 24);
        buildStamp.setBounds (16, 482 - d, 328, 16);
    }

private:
    struct Panel : public juce::Component
    {
        explicit Panel (ThemeLook& l) : theme (l) {}
        void paint (juce::Graphics& g) override { theme.drawPanel (g, getLocalBounds().toFloat()); }
        ThemeLook& theme;
    };

    std::vector<juce::Component*> items()
    {
        return { &source, &cameras, &reload, &choose, &position, &selectArea, &fullScreen,
                 &fill, &sync, &openFolder, &offsetLabel, &offset, &recMode, &record, &folders, &themes, &status, &pin, &lang, &buildStamp };
    }

    juce::String tr (const char* en, const char* ru) const
    {
        return engine.language == 1 ? juce::String::fromUTF8 (ru) : juce::String (en);
    }

    void showFolders()
    {
        if (foldersOpen) return;
        const auto last = engine.lastRecording();
        juce::PopupMenu menu;
        menu.setLookAndFeel (&look);
        menu.addItem (1, tr ("Last recording", "Последняя запись"), last != juce::File());
        menu.addItem (2, tr ("Exports", "Готовые видео"));
        menu.addItem (3, tr ("Sessions", "Сессии"));
        menu.addItem (4, tr ("All recordings", "Все записи"));
        foldersOpen = true;
        const auto options = juce::PopupMenu::Options().withTargetComponent (folders)
            .withDeletionCheck (*this).withMinimumWidth (210).withStandardItemHeight (32);
        menu.showMenuAsync (options, [safe = juce::Component::SafePointer<Editor> (this), last] (int choice)
        {
            if (safe == nullptr) return;
            safe->foldersOpen = false;
            if (choice == 0) return;
            auto target = outputFolder();
            if (choice == 1)
            {
                if (last.existsAsFile()) { last.revealToUser(); return; }
                if (! last.isDirectory()) { safe->engine.status = "Recording not found"; return; }
                target = last;
            }
            else if (choice == 2) target = target.getChildFile ("Exports");
            else if (choice == 3) target = target.getChildFile ("Sessions");
            if (target.createDirectory().failed() || ! target.startAsProcess())
                safe->engine.status = "Cannot open recording folder";
        });
    }

    juce::String translateStatus (const juce::String& s) const
    {
        if (engine.language != 1) return s;
        static const std::pair<const char*, const char*> table[] = {
            { "Ready", "Готово" }, { "REC", "ЗАПИСЬ" }, { "Opening camera...", "Открываю камеру..." },
            { "No cameras found", "Камеры не найдены" },
            { "Wait, saving the previous video", "Подождите, сохраняется предыдущее видео" },
            { "No DAW audio yet, press Play once", "Звука DAW пока нет: один раз нажмите Play" },
            { "Write error (disk full?)", "Ошибка записи (нет места на диске?)" },
            { "Making MP4...", "Делаю MP4..." },
            { "Cannot create recording folder", "Не удалось создать папку записи" },
            { "Cannot open recording folder", "Не удалось открыть папку записей" },
            { "Recording not found", "Запись не найдена" },
            { "Saved to Sessions", "Сохранено в Sessions" },
            { "Saved to Exports", "Сохранено в Exports" },
            { "AVI in Sessions (FFmpeg failed)", "AVI в Sessions (ошибка FFmpeg)" },
            { "AVI in Exports (FFmpeg failed)", "AVI в Exports (ошибка FFmpeg)" },
            { "Allow Screen Recording for your DAW in System Settings", "Разрешите DAW запись экрана: Системные настройки, Конфиденциальность" },
            { "Could not open this GIF", "Не удалось открыть этот GIF" } };
        for (const auto& e : table)
            if (s == e.first) return juce::String::fromUTF8 (e.second);
        if (s.startsWith ("Camera error: "))
            return juce::String::fromUTF8 ("Ошибка камеры: ") + s.fromFirstOccurrenceOf (": ", false, false);
        return s;
    }

    // all captions in the chosen language; also called when the language button is pressed
    void applyLanguage()
    {
        source.clear (juce::dontSendNotification);
        source.addItem (tr ("Webcam", "Веб-камера"), 1);
        source.addItem (tr ("My video", "Моё видео"), 2);
        source.setSelectedId (engine.useVideo ? 2 : 1, juce::dontSendNotification);

        position.clear (juce::dontSendNotification);
        position.addItem (tr ("Camera at bottom", "Камера снизу"), 1);
        position.addItem (tr ("Camera on top", "Камера сверху"), 2);
        position.setSelectedId (engine.camOnTop ? 2 : 1, juce::dontSendNotification);

        recMode.clear (juce::dontSendNotification);
        recMode.addItem (tr ("One file (9:16)", "Один файл (9:16)"), 1);
        recMode.addItem (tr ("Screen + camera + WAV", "Экран + камера + WAV"), 2);
        recMode.setSelectedId (engine.separate ? 2 : 1, juce::dontSendNotification);

        themes.clear (juce::dontSendNotification);
        themes.addItemList (ThemeLook::names (engine.language), 1);
        themes.setSelectedId (engine.theme + 1, juce::dontSendNotification);

        reload.setButtonText (tr ("Reload camera", "Перезапуск"));
        choose.setButtonText (tr ("Choose video or GIF...", "Выбрать видео или GIF..."));
        selectArea.setButtonText (tr ("Select area", "Выбрать область"));
        fullScreen.setButtonText (tr ("Full screen", "Весь экран"));
        fill.setButtonText (tr ("Crop screen to fill", "Обрезать экран по рамке"));
        sync.setButtonText (tr ("Record with DAW Play", "Запись вместе с Play в DAW"));
        openFolder.setButtonText (tr ("Open folder after recording", "Открывать папку после записи"));
        folders.setTitle (tr ("Recording folders", "Папки записей"));
        folders.setTooltip (folders.getTitle());
        offsetLabel.setText (tr ("Audio offset, ms", "Сдвиг звука, мс"), juce::dontSendNotification);
        pin.setButtonText (tr ("Pin", "Закрепить"));
        lang.setButtonText (tr ("Language: EN", "Язык: RU"));
        repaint();
    }

    void refreshCameras()
    {
        cameras.clear (juce::dontSendNotification);
        cameras.addItemList (juce::CameraDevice::getAvailableDevices(), 1);
        cameras.setText (engine.cameraName, juce::dontSendNotification);
    }

    // Match CAM's overlay timing. The preview and recording indicator stay opaque.
    void updatePanel()
    {
        const auto now = juce::Time::getMillisecondCounter();
        const bool active = foldersOpen || engine.pinned || isMouseOver (true)
                            || source.isPopupActive() || cameras.isPopupActive()
                            || position.isPopupActive() || recMode.isPopupActive()
                            || themes.isPopupActive() || offset.isMouseButtonDown();

        if (active)
            showUntilMs = now + 500;

        const bool show = active || static_cast<juce::int32> (showUntilMs - now) > 0;
        const float next = show ? juce::jmin (1.0f, panelAlpha + 0.20f)
                                : juce::jmax (0.0f, panelAlpha - 0.07f);
        if (next != panelAlpha)
        {
            panelAlpha = next;
            panel.setAlpha (panelAlpha);
            panel.setVisible (panelAlpha > 0.01f);
        }
    }

    void timerCallback() override
    {
        updatePanel();
        fill.setEnabled (! engine.isRecording() || ! engine.separate.load());
        recMode.setEnabled (! engine.isRecording());
        openFolder.setToggleState (engine.openAfterRecording.load(), juce::dontSendNotification);
        record.setButtonText (engine.isRecording() ? tr ("STOP", "СТОП") : tr ("RECORD", "ЗАПИСЬ"));
        record.setToggleState (engine.isRecording(), juce::dontSendNotification);
        status.setText (translateStatus (engine.status), juce::dontSendNotification);
        repaint();
    }

    Engine& engine;
    ThemeLook look;
    Panel panel { look };
    juce::ComboBox source, cameras, position, recMode, themes;
    juce::TextButton pin { "Pin" }, lang { "Language" };
    juce::TextButton reload { "Reload camera" }, choose { "Choose video or GIF..." }, selectArea { "Select area" },
                     fullScreen { "Full screen" }, record { "RECORD" }, folders;
    juce::ToggleButton fill { "Crop screen to fill" }, sync { "Record with DAW Play" };
    juce::ToggleButton openFolder;
    juce::Slider offset { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
    juce::Label offsetLabel, status, buildStamp;
    juce::uint32 showUntilMs = 0;
    float panelAlpha = 1.0f;
    bool foldersOpen = false;
    std::unique_ptr<juce::FileChooser> chooser;
    std::unique_ptr<AreaPicker> picker;
};

juce::AudioProcessorEditor* Processor::createEditor() { return new Editor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Processor(); }
