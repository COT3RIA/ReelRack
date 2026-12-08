#include <JuceHeader.h>
using namespace juce;

static String findFFmpeg()
{
   #if JUCE_WINDOWS
    for (auto p : { "C:\\ffmpeg\\bin\\ffmpeg.exe", "C:\\ffmpeg\\ffmpeg.exe" })
        if (File (p).existsAsFile()) return p;
    return "ffmpeg";
   #else
    for (auto p : { "/opt/homebrew/bin/ffmpeg", "/usr/local/bin/ffmpeg" })
        if (File (p).existsAsFile()) return p;
    return "ffmpeg";
   #endif
}

// Returns video capture devices as reported by FFmpeg
static StringArray listCameras()
{
    ChildProcess p;
    StringArray cmd { findFFmpeg(), "-hide_banner", "-list_devices", "true", "-f",
                     #if JUCE_WINDOWS
                      "dshow", "-i", "dummy" };
                     #else
                      "avfoundation", "-i", "" };
                     #endif
    StringArray result;
    if (! p.start (cmd, ChildProcess::wantStdErr)) return result;
    bool video = false;
    for (auto line : StringArray::fromLines (p.readAllProcessOutput()))
    {
       #if JUCE_WINDOWS
        if (line.contains ("(video)")) result.add (line.fromFirstOccurrenceOf ("\"", false, false).upToLastOccurrenceOf ("\"", false, false));
       #else
        if (line.contains ("video devices")) { video = true; continue; }
        if (line.contains ("audio devices")) video = false;
        if (video && ! line.contains ("Capture screen"))
            result.add (line.fromFirstOccurrenceOf ("] [", false, false).fromFirstOccurrenceOf ("] ", false, false));
       #endif
    }
    ignoreUnused (video);
    result.removeEmptyStrings();
    return result;
}

class Processor : public AudioProcessor, private Timer
{
public:
    Processor() : AudioProcessor (BusesProperties().withInput ("In", AudioChannelSet::stereo(), true)
                                                  .withOutput ("Out", AudioChannelSet::stereo(), true))
    { writerThread.startThread(); }
    ~Processor() override { stop (false); stopPreview(); }

    bool previewing = false;
    const File previewFile = File::getSpecialLocation (File::tempDirectory)
                                 .getChildFile ("reelrack_" + Uuid().toString() + ".jpg");

    void startPreview() { if (! recording) { stopPreview(); launch (true); } }
    void stopPreview()
    {
        if (! previewing) return;
        previewing = false;
        ffmpeg.kill();
        ffmpeg.waitForProcessToFinish (3000);
        previewFile.deleteFile();
        status = "Ready";
    }

    // settings
    String camera, videoPath;
    bool useVideo = false, camOnTop = false, fill = true;
    int offsetMs = 0;
    String status = "Ready";

    bool isRecording() const { return recording; }

    void start()
    {
        if (recording) return;
        stopPreview();
        launch (false);
    }

    void launch (bool previewOnly)
    {
        if (useVideo && ! File (videoPath).existsAsFile()) { status = "Choose a video file first"; return; }
        if (! useVideo && camera.isEmpty()) { status = "Choose a camera first"; return; }

        auto dir = File::getSpecialLocation (File::userMoviesDirectory).getChildFile ("ReelRack");
        dir.createDirectory();
        previewFile.deleteFile();
        auto name = Time::getCurrentTime().formatted ("%Y-%m-%d_%H-%M-%S");
        rawVideo = dir.getChildFile (name + "_video.mkv");
        wav      = dir.getChildFile (name + "_audio.wav");
        finalMp4 = dir.getChildFile (name + ".mp4");

        StringArray c { findFFmpeg(), "-y", "-loglevel", "quiet", "-nostdin" };
       #if JUCE_WINDOWS
        c.addArray ({ "-thread_queue_size", "1024", "-f", "gdigrab", "-framerate", "30", "-i", "desktop" });
        if (useVideo) c.addArray ({ "-re", "-stream_loop", "-1", "-i", videoPath });
        else          c.addArray ({ "-thread_queue_size", "1024", "-f", "dshow", "-i", "video=" + camera });
       #else
        c.addArray ({ "-thread_queue_size", "1024", "-f", "avfoundation", "-framerate", "30",
                      "-capture_cursor", "1", "-i", "Capture screen 0:none" });
        if (useVideo) c.addArray ({ "-re", "-stream_loop", "-1", "-i", videoPath });
        else          c.addArray ({ "-thread_queue_size", "1024", "-f", "avfoundation", "-framerate", "30", "-i", camera + ":none" });
       #endif

        // 1080x1920 canvas: DAW = 3/5 (1152 px), camera = 2/5 (768 px)
        auto box = [] (const String& size, bool crop)
        {
            return crop ? "scale=" + size + ":force_original_aspect_ratio=increase,crop=" + size
                        : "scale=" + size + ":force_original_aspect_ratio=decrease,pad=" + size + ":(ow-iw)/2:(oh-ih)/2";
        };
        String f = "[0:v]" + box ("1080:1152", fill) + ",fps=30,setsar=1[daw];"
                 + "[1:v]" + box ("1080:768", true) + ",fps=30,setsar=1[cam];"
                 + (camOnTop ? "[cam][daw]" : "[daw][cam]") + "vstack=inputs=2,format=yuv420p";
        // second small output feeds the preview inside the plugin window
        const String small = "scale=270:480,fps=8[p]";
        f += previewOnly ? "," + small : ",split[v][s];[s]" + small;

        c.addArray ({ "-filter_complex", f });
        if (! previewOnly)
            c.addArray ({ "-map", "[v]", "-an", "-c:v", "libx264", "-preset", "ultrafast",
                          "-crf", "20", "-flush_packets", "1", rawVideo.getFullPathName() });
        c.addArray ({ "-map", "[p]", "-f", "image2", "-update", "1", "-atomic_writing", "1",
                      "-q:v", "5", previewFile.getFullPathName() });

        // diagnostics: FFmpeg writes ffmpeg-*.log into Movies/ReelRack
        c.insert (1, "-report");
        const auto oldDir = File::getCurrentWorkingDirectory();
        dir.setAsCurrentWorkingDirectory();
        const bool started = ffmpeg.start (c, 0);
        oldDir.setAsCurrentWorkingDirectory();
        if (! started) { status = "FFmpeg not found"; return; }
        if (previewOnly) { previewing = true; status = "Preview"; return; }
        recording = true;
        waited = 0;
        status = "Starting...";
        startTimer (50);
    }

    void stop (bool makeMp4 = true)
    {
        if (! recording) return;
        stopTimer();
        recording = false;
        {
            const SpinLock::ScopedLockType l (lock);
            writer.reset();
        }
        ffmpeg.kill(); // MKV stays readable after a forced stop
        ffmpeg.waitForProcessToFinish (3000);
        previewFile.deleteFile();
        if (! makeMp4 || ! wav.existsAsFile()) { status = "Stopped"; return; }

        // positive offset = sound later, negative = sound earlier
        StringArray c { findFFmpeg(), "-y", "-loglevel", "quiet", "-i", rawVideo.getFullPathName() };
        if (offsetMs >= 0) c.addArray ({ "-itsoffset", String (offsetMs / 1000.0, 3) });
        else               c.addArray ({ "-ss", String (-offsetMs / 1000.0, 3) });
        c.addArray ({ "-i", wav.getFullPathName(), "-map", "0:v", "-map", "1:a", "-c:v", "copy",
                      "-c:a", "aac", "-b:a", "320k", "-shortest", finalMp4.getFullPathName() });

        Thread::launch ([c, out = finalMp4]
        {
            ChildProcess p;
            if (p.start (c, 0) && p.waitForProcessToFinish (600000) && p.getExitCode() == 0)
                MessageManager::callAsync ([out] { out.revealToUser(); });
        });
        status = "Saving to Movies/ReelRack";
    }

    void prepareToPlay (double sr, int) override { sampleRate = sr; }
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override
    {
        return l.getMainInputChannelSet() == AudioChannelSet::stereo()
            && l.getMainOutputChannelSet() == AudioChannelSet::stereo();
    }
    void processBlock (AudioBuffer<float>& b, MidiBuffer&) override
    {
        const SpinLock::ScopedTryLockType l (lock);
        if (l.isLocked() && writer != nullptr && b.getNumChannels() >= 2)
            writer->write (b.getArrayOfReadPointers(), b.getNumSamples());
    }

    AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const String getName() const override { return "ReelRack"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const String getProgramName (int) override { return {}; }
    void changeProgramName (int, const String&) override {}

    void getStateInformation (MemoryBlock& m) override
    {
        XmlElement x ("ReelRack");
        x.setAttribute ("camera", camera);   x.setAttribute ("video", videoPath);
        x.setAttribute ("useVideo", useVideo); x.setAttribute ("camOnTop", camOnTop);
        x.setAttribute ("fill", fill);       x.setAttribute ("offset", offsetMs);
        copyXmlToBinary (x, m);
    }
    void setStateInformation (const void* d, int n) override
    {
        if (auto x = getXmlFromBinary (d, n))
        {
            camera = x->getStringAttribute ("camera");   videoPath = x->getStringAttribute ("video");
            useVideo = x->getBoolAttribute ("useVideo"); camOnTop = x->getBoolAttribute ("camOnTop");
            fill = x->getBoolAttribute ("fill", true);   offsetMs = x->getIntAttribute ("offset");
        }
    }

private:
    // audio recording begins only once FFmpeg is really writing video
    void timerCallback() override
    {
        if (! ffmpeg.isRunning())
        {
            stop (false);
            status = "FFmpeg error: check camera and screen permissions";
            return;
        }
        if (writer != nullptr) return;
        if (rawVideo.getSize() <= 0)
        {
            if (++waited > 200) { stop (false); status = "No video from FFmpeg"; }
            return;
        }
        if (auto stream = rawAudioStream())
        {
            WavAudioFormat format;
            if (auto* w = format.createWriterFor (stream.get(), sampleRate, 2, 24, {}, 0))
            {
                stream.release();
                auto threaded = std::make_unique<AudioFormatWriter::ThreadedWriter> (w, writerThread, 1 << 18);
                const SpinLock::ScopedLockType l (lock);
                writer = std::move (threaded);
                status = "REC";
            }
        }
    }
    std::unique_ptr<FileOutputStream> rawAudioStream()
    {
        wav.deleteFile();
        return wav.createOutputStream();
    }

    ChildProcess ffmpeg;
    TimeSliceThread writerThread { "wav writer" };
    std::unique_ptr<AudioFormatWriter::ThreadedWriter> writer;
    SpinLock lock;
    File rawVideo, wav, finalMp4;
    double sampleRate = 44100;
    bool recording = false;
    int waited = 0;
};

class Editor : public AudioProcessorEditor, private Timer
{
public:
    Editor (Processor& proc) : AudioProcessorEditor (proc), p (proc)
    {
        for (auto* c : std::initializer_list<Component*> { &source, &cameras, &choose, &position, &fill, &offset, &offsetLabel, &rec, &status, &previewButton })
            addAndMakeVisible (c);

        source.addItemList ({ "Webcam", "My video" }, 1);
        source.setSelectedId (p.useVideo ? 2 : 1, dontSendNotification);
        source.onChange = [this] { p.useVideo = source.getSelectedId() == 2; refresh(); };

        cameras.addItemList (listCameras(), 1);
        cameras.setTextWhenNothingSelected ("Choose camera");
        cameras.setText (p.camera, dontSendNotification);
        cameras.onChange = [this] { p.camera = cameras.getText(); refresh(); };

        choose.onClick = [this]
        {
            chooser = std::make_unique<FileChooser> ("Video", File(), "*.mp4;*.mov;*.mkv;*.webm");
            chooser->launchAsync (FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles,
                [this] (const FileChooser& fc)
                {
                    if (fc.getResult().existsAsFile())
                    {
                        p.videoPath = fc.getResult().getFullPathName();
                        source.setSelectedId (2);
                        refresh();
                    }
                });
        };

        position.addItemList ({ "Camera at bottom", "Camera on top" }, 1);
        position.setSelectedId (p.camOnTop ? 2 : 1, dontSendNotification);
        position.onChange = [this] { p.camOnTop = position.getSelectedId() == 2; refresh(); };

        fill.setToggleState (p.fill, dontSendNotification);
        fill.onClick = [this] { p.fill = fill.getToggleState(); refresh(); };
        previewButton.onClick = [this] { p.previewing ? p.stopPreview() : p.startPreview(); };

        offsetLabel.setText ("Audio offset, ms", dontSendNotification);
        offset.setRange (-2000, 2000, 10);
        offset.setValue (p.offsetMs, dontSendNotification);
        offset.onValueChange = [this] { p.offsetMs = (int) offset.getValue(); };

        rec.onClick = [this] { p.isRecording() ? p.stop() : p.start(); };
        status.setJustificationType (Justification::centred);

        setSize (660, 520);
        startTimerHz (10);
    }
    void paint (Graphics& g) override { g.fillAll (Colour (0xff17171c));
        g.setColour (Colours::black);
        g.fillRect (previewArea);
        if (image.isValid() && (p.previewing || p.isRecording()))
            g.drawImage (image, previewArea.toFloat());
        else
        {
            g.setColour (Colours::grey);
            g.drawText ("9:16 preview", previewArea, Justification::centred);
        }
    }
    void resized() override
    {
        auto r = getLocalBounds().reduced (16);
        previewArea = r.removeFromRight (275).withSizeKeepingCentre (270, 480);
        r.removeFromRight (12);
        for (auto* c : std::initializer_list<Component*> { &source, &cameras, &choose, &position, &fill, &offsetLabel, &offset, &previewButton })
            c->setBounds (r.removeFromTop (34).reduced (0, 3));
        rec.setBounds (r.removeFromTop (54).reduced (0, 6));
        status.setBounds (r);
    }
private:
    // restart the preview so that new settings are visible
    void refresh() { if (p.previewing) p.startPreview(); }

    void timerCallback() override
    {
        auto fresh = ImageFileFormat::loadFrom (p.previewFile);
        if (fresh.isValid()) image = fresh;
        if (! p.previewing && ! p.isRecording()) image = {};
        previewButton.setButtonText (p.previewing ? "Stop preview" : "Preview");
        previewButton.setEnabled (! p.isRecording());
        repaint (previewArea);
        rec.setButtonText (p.isRecording() ? "STOP" : "RECORD");
        status.setText (p.status, dontSendNotification);
    }
    Processor& p;
    TextButton previewButton { "Preview" };
    Image image;
    Rectangle<int> previewArea;
    ComboBox source, cameras, position;
    TextButton choose { "Choose video file..." }, rec { "RECORD" };
    ToggleButton fill { "Crop screen to fill the frame" };
    Slider offset { Slider::LinearHorizontal, Slider::TextBoxRight };
    Label offsetLabel, status;
    std::unique_ptr<FileChooser> chooser;
};

AudioProcessorEditor* Processor::createEditor() { return new Editor (*this); }
AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Processor(); }
