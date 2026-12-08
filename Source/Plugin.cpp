#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_video/juce_video.h>
#include "Recorder.h"
#include "WinCapture.h"

namespace
{
    constexpr int kWidth = 1080, kHeight = 1920;
    constexpr int kScreenH = 1152, kCamH = 768; // 3/5 and 2/5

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
        return juce::File::getSpecialLocation (juce::File::userMoviesDirectory).getChildFile ("ReelRack");
    }
}

// Turns the recorded AVI into MP4 with FFmpeg; the AVI stays if that fails
class Converter : public juce::Thread
{
public:
    Converter() : juce::Thread ("ReelRack mp4") {}
    ~Converter() override { stopThread (-1); }

    void convert (const juce::File& aviFile) { stopThread (-1); source = aviFile; result = 0; startThread(); }
    std::atomic<int> result { 0 }; // 1 = mp4 ready, 2 = avi kept

    void run() override
    {
        juce::Array<juce::File> parts;
        source.getParentDirectory().findChildFiles (parts, juce::File::findFiles, false,
                                                    source.getFileNameWithoutExtension() + "*.avi");
        bool all = ! parts.isEmpty();
        juce::File ffmpeg ("C:\\ffmpeg\\bin\\ffmpeg.exe");

        for (auto& avi : parts)
        {
            auto mp4 = avi.withFileExtension (".mp4");
            juce::StringArray command { ffmpeg.existsAsFile() ? ffmpeg.getFullPathName() : juce::String ("ffmpeg"),
                                        "-y", "-loglevel", "error", "-nostdin", "-i", avi.getFullPathName(),
                                        "-c:v", "libx264", "-preset", "veryfast", "-crf", "20", "-pix_fmt", "yuv420p",
                                        "-c:a", "aac", "-b:a", "320k", mp4.getFullPathName() };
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
    juce::File source;
};

// Lives in the processor, so recording goes on when the plugin window is closed
class Engine : private juce::Thread, private juce::CameraDevice::Listener
{
public:
    Engine() : juce::Thread ("ReelRack composer") {}
    ~Engine() override
    {
        stopRecording();
        stopThread (5000);
        closeCamera();
    }

    HostAudioCapture hostAudio;
    std::atomic<bool> useVideo { false }, camOnTop { false }, fill { true };
    juce::String cameraName;
    int offsetMs = 0;
    juce::String status { "Ready" };
    bool editorOpen = false;

    void setVideoPath (const juce::String& p) { const juce::ScopedLock sl (lock); videoPath = p; }
    juce::String getVideoPath() const         { const juce::ScopedLock sl (lock); return videoPath; }
    juce::Image getPreview() const            { const juce::ScopedLock sl (lock); return preview; }
    bool isRecording() const                  { return recording; }

    void open()
    {
        editorOpen = true;
        if (camera == nullptr) openCamera (cameraName);
        startThread();
    }

    void close()
    {
        editorOpen = false;
        if (! recording) { stopThread (5000); closeCamera(); }
    }

    void openCamera (const juce::String& name)
    {
        closeCamera();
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
                safe->camera->addListener (safe.get());
            },
            320, 240, 1280, 720, true);
    }

    void startRecording()
    {
        if (recording) return;
        if (converter.isThreadRunning()) { status = "Wait, saving the previous video"; return; }
        if (hostAudio.getSampleRate() <= 0.0) { status = "No DAW audio yet, press Play once"; return; }

        auto folder = outputFolder();
        folder.createDirectory();
        file = folder.getChildFile (juce::Time::getCurrentTime().formatted ("%Y-%m-%d_%H-%M-%S") + ".avi");

        AudioSettings audio;
        audio.source = AudioSettings::Source::host;
        audio.host = &hostAudio;
        audio.offsetMs = offsetMs;

        auto next = std::make_unique<AvRecorder>();
        const auto error = next->start (AvRecorder::Mode::aviWithAudio, file, kWidth, kHeight, audio);
        if (error.isNotEmpty()) { status = error; return; }

        {
            const juce::ScopedLock sl (lock);
            recorder = std::move (next);
            if (preview.isValid()) recorder->pushFrame (preview);
        }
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
        const bool failed = finished->hasFailed();
        finished->stop();
        converter.convert (file);
        status = failed ? "Write error (disk full?)" : "Making MP4...";
        if (! editorOpen) { stopThread (5000); closeCamera(); }
    }

    void poll()
    {
        if (const int r = converter.result.exchange (0))
        {
            status = r == 1 ? "Saved MP4 to Videos/ReelRack" : "Saved AVI to Videos/ReelRack (FFmpeg failed)";
            outputFolder().startAsProcess();
        }
    }

private:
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
        const juce::ScopedLock sl (lock);
        cameraFrame = copy;
    }

    void run() override
    {
        win::Screen screen;
        std::unique_ptr<win::Video> video;
        juce::String openedPath;
        juce::Image videoFrame;
        std::vector<uint8_t> pixels;
        double videoStart = 0.0;

        while (! threadShouldExit())
        {
            const double began = juce::Time::getMillisecondCounterHiRes();
            juce::Image canvas (juce::Image::RGB, kWidth, kHeight, true, juce::SoftwareImageType());
            const bool onTop = camOnTop;
            const int screenY = onTop ? kCamH : 0, camY = onTop ? 0 : kScreenH;

            if (const auto* grabbed = screen.grab (kWidth, kScreenH, fill))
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
                        video = std::make_unique<win::Video> (std::wstring (path.toWideCharPointer()));
                    videoStart = began;
                }

                int w = 0, h = 0;
                if (video != nullptr && video->read ((began - videoStart) / 1000.0, pixels, w, h))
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

            {
                const juce::ScopedLock sl (lock);
                preview = canvas;
                if (recorder != nullptr) recorder->pushFrame (canvas);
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
    juce::File file;
    Converter converter;
    std::atomic<bool> recording { false };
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
    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override { engine.hostAudio.push (buffer); }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "ReelRack"; }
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
        juce::XmlElement x ("ReelRack");
        x.setAttribute ("camera", engine.cameraName);
        x.setAttribute ("video", engine.getVideoPath());
        x.setAttribute ("useVideo", engine.useVideo.load());
        x.setAttribute ("camOnTop", engine.camOnTop.load());
        x.setAttribute ("fill", engine.fill.load());
        x.setAttribute ("offset", engine.offsetMs);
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
            engine.offsetMs = x->getIntAttribute ("offset");
        }
    }
};

class Editor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit Editor (Processor& p) : AudioProcessorEditor (p), engine (p.engine)
    {
        for (auto* c : std::initializer_list<juce::Component*> { &source, &cameras, &choose, &position, &fill,
                                                               &offsetLabel, &offset, &record, &status })
            addAndMakeVisible (c);

        source.addItemList ({ "Webcam", "My video" }, 1);
        source.setSelectedId (engine.useVideo ? 2 : 1, juce::dontSendNotification);
        source.onChange = [this] { engine.useVideo = source.getSelectedId() == 2; };

        engine.open();
        cameras.addItemList (juce::CameraDevice::getAvailableDevices(), 1);
        cameras.setText (engine.cameraName, juce::dontSendNotification);
        cameras.onChange = [this] { engine.openCamera (cameras.getText()); };

        choose.onClick = [this]
        {
            chooser = std::make_unique<juce::FileChooser> ("Video", juce::File(), "*.mp4;*.mov;*.wmv;*.avi");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                [this] (const juce::FileChooser& fc)
                {
                    if (fc.getResult().existsAsFile())
                    {
                        engine.setVideoPath (fc.getResult().getFullPathName());
                        source.setSelectedId (2);
                    }
                });
        };

        position.addItemList ({ "Camera at bottom", "Camera on top" }, 1);
        position.setSelectedId (engine.camOnTop ? 2 : 1, juce::dontSendNotification);
        position.onChange = [this] { engine.camOnTop = position.getSelectedId() == 2; };

        fill.setToggleState (engine.fill, juce::dontSendNotification);
        fill.onClick = [this] { engine.fill = fill.getToggleState(); };

        offsetLabel.setText ("Audio offset, ms", juce::dontSendNotification);
        offset.setRange (-2000, 2000, 10);
        offset.setValue (engine.offsetMs, juce::dontSendNotification);
        offset.onValueChange = [this] { engine.offsetMs = (int) offset.getValue(); };

        record.onClick = [this] { engine.isRecording() ? engine.stopRecording() : engine.startRecording(); };
        status.setJustificationType (juce::Justification::centred);

        setSize (660, 520);
        startTimerHz (20);
    }

    ~Editor() override { stopTimer(); engine.close(); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff17171c));
        g.setColour (juce::Colours::black);
        g.fillRect (previewArea);
        const auto image = engine.getPreview();
        if (image.isValid())
            g.drawImage (image, previewArea.toFloat());
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (16);
        previewArea = r.removeFromRight (275).withSizeKeepingCentre (270, 480);
        r.removeFromRight (12);
        for (auto* c : std::initializer_list<juce::Component*> { &source, &cameras, &choose, &position, &fill, &offsetLabel, &offset })
            c->setBounds (r.removeFromTop (34).reduced (0, 3));
        record.setBounds (r.removeFromTop (54).reduced (0, 6));
        status.setBounds (r);
    }

private:
    void timerCallback() override
    {
        engine.poll();
        record.setButtonText (engine.isRecording() ? "STOP" : "RECORD");
        status.setText (engine.status, juce::dontSendNotification);
        repaint (previewArea);
    }

    Engine& engine;
    juce::ComboBox source, cameras, position;
    juce::TextButton choose { "Choose video file..." }, record { "RECORD" };
    juce::ToggleButton fill { "Crop screen to fill the frame" };
    juce::Slider offset { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
    juce::Label offsetLabel, status;
    juce::Rectangle<int> previewArea;
    std::unique_ptr<juce::FileChooser> chooser;
};

juce::AudioProcessorEditor* Processor::createEditor() { return new Editor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Processor(); }
