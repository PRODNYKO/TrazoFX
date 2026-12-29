#include <juce_audio_utils/juce_audio_utils.h>

static constexpr int kLanes = 4, kSteps = 32; // 2 compases de 4/4 en semicorcheas
static const char* const kNames[kLanes] = { "STUTTER", "REVERSE", "TAPE STOP", "THROW" };
static const juce::uint32 kColours[kLanes] = { 0xfff2d04b, 0xff4aa8e8, 0xfff28ab2, 0xfff0523d };

class TrazoProcessor : public juce::AudioProcessor
{
public:
    TrazoProcessor() : AudioProcessor (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo())
                                                        .withOutput ("Out", juce::AudioChannelSet::stereo()))
    {
        for (int i = 0; i < kLanes; ++i)
        {
            addParameter (mix[i] = new juce::AudioParameterFloat (juce::ParameterID { "mix" + juce::String (i), 1 },
                                                                  juce::String (kNames[i]) + " mix", 0.0f, 1.0f, 1.0f));
            lanes[i] = 0;
        }
    }

    void prepareToPlay (double sr, int) override
    {
        rate = sr;
        history.setSize (2, (int) (sr * 30));
        echo.setSize (2, (int) (sr * 2));
        history.clear(); echo.clear();
        write = echoWrite = 0;
        freePpq = 0;
    }
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override
    {
        return l.getMainInputChannelSet() == juce::AudioChannelSet::stereo()
            && l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
    }

    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        juce::ScopedNoDenormals noDenormals;
        double bpm = 120.0, ppq = freePpq;
        bool playing = true;
        if (auto* head = getPlayHead())
            if (auto pos = head->getPosition())
            {
                bpm = pos->getBpm().orFallback (120.0);
                if (auto p = pos->getPpqPosition()) { ppq = *p; playing = pos->getIsPlaying(); }
            }

        const double spb = rate * 60.0 / bpm; // muestras por negra
        const int size = history.getNumSamples(), echoSize = echo.getNumSamples();
        const int echoTime = juce::jlimit (1, echoSize - 1, (int) (spb * 0.75));

        for (int n = 0; n < buffer.getNumSamples(); ++n)
        {
            double beat = std::fmod (ppq + n / spb, 8.0);
            if (beat < 0) beat += 8.0;
            const int step = juce::jlimit (0, kSteps - 1, (int) (beat * 4.0));

            // para cada efecto: tiempo dentro del trazo (t) y largo del trazo (len), en muestras
            bool on[kLanes] = {}; double t[kLanes] = {}, len[kLanes] = {};
            for (int l = 0; l < kLanes; ++l)
            {
                const juce::uint32 bits = lanes[l].load();
                if (! playing || ! ((bits >> step) & 1u)) continue;
                int a = step, b = step;
                while (a > 0 && ((bits >> (a - 1)) & 1u)) --a;
                while (b < kSteps - 1 && ((bits >> (b + 1)) & 1u)) ++b;
                on[l] = true;
                t[l] = (beat - a * 0.25) * spb;
                len[l] = (b - a + 1) * 0.25 * spb;
            }

            // efectos de tiempo: si se pisan, gana tape stop, luego reverse, luego stutter
            const int fx = on[2] ? 2 : on[1] ? 1 : on[0] ? 0 : -1;
            double delay = 0, wet = 0;
            if (fx >= 0)
            {
                if (fx == 0) { const double loop = spb * 0.5; delay = t[0] - std::fmod (t[0], loop); }
                if (fx == 1) delay = 2.0 * t[1] + 1.0;
                if (fx == 2) delay = t[2] * t[2] / (2.0 * len[2]);
                const double fade = rate * 0.004;
                wet = juce::jlimit (0.0, 1.0, juce::jmin (t[fx], len[fx] - t[fx]) / fade) * mix[fx]->get();
            }
            const int back = juce::jlimit (0, size - 1, (int) delay);

            for (int ch = 0; ch < 2; ++ch)
            {
                const float dry = buffer.getSample (ch, n);
                history.setSample (ch, write, dry);
                float out = dry;
                if (fx >= 0)
                    out += (float) wet * (history.getSample (ch, (write - back + size) % size) - dry);

                const float tail = echo.getSample (ch, (echoWrite - echoTime + echoSize) % echoSize);
                echo.setSample (ch, echoWrite, (on[3] ? out * mix[3]->get() : 0.0f) + tail * 0.5f);
                buffer.setSample (ch, n, out + tail);
            }
            write = (write + 1) % size;
            echoWrite = (echoWrite + 1) % echoSize;
        }

        freePpq = ppq + buffer.getNumSamples() / spb;
        const double shown = std::fmod (ppq, 8.0);
        playhead = playing ? (float) ((shown < 0 ? shown + 8.0 : shown) / 8.0) : -1.0f;
    }

    void getStateInformation (juce::MemoryBlock& dest) override
    {
        juce::MemoryOutputStream s (dest, false);
        for (int i = 0; i < kLanes; ++i) { s.writeInt ((int) lanes[i].load()); s.writeFloat (mix[i]->get()); }
    }
    void setStateInformation (const void* data, int bytes) override
    {
        if (bytes < kLanes * 8) return;
        juce::MemoryInputStream s (data, (size_t) bytes, false);
        for (int i = 0; i < kLanes; ++i) { lanes[i] = (juce::uint32) s.readInt(); *mix[i] = s.readFloat(); }
    }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "TrazoFX"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 4.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    std::atomic<juce::uint32> lanes[kLanes];
    std::atomic<float> playhead { -1.0f };
    juce::AudioParameterFloat* mix[kLanes];

private:
    juce::AudioBuffer<float> history, echo;
    int write = 0, echoWrite = 0;
    double rate = 44100, freePpq = 0;
};

class TrazoEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit TrazoEditor (TrazoProcessor& p) : AudioProcessorEditor (p), proc (p)
    {
        for (int i = 0; i < kLanes; ++i)
        {
            auto& k = knobs[i];
            k.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            k.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
            k.setColour (juce::Slider::rotarySliderFillColourId, juce::Colour (kColours[i]));
            addAndMakeVisible (k);
            links[i] = std::make_unique<juce::SliderParameterAttachment> (*p.mix[i], k);
        }
        clear.onClick = [this] { for (auto& l : proc.lanes) l = 0; repaint(); };
        addAndMakeVisible (clear);
        setSize (760, 420);
        startTimerHz (30);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff1b1b1d));
        g.setColour (juce::Colours::white);
        g.setFont (22.0f);
        g.drawText ("TrazoFX", 20, 10, 200, 30, juce::Justification::centredLeft);
        const float cw = grid.getWidth() / (float) kSteps, rh = grid.getHeight() / (float) kLanes;
        for (int l = 0; l < kLanes; ++l)
        {
            for (int s = 0; s < kSteps; ++s)
            {
                const bool lit = (proc.lanes[l].load() >> s) & 1u;
                g.setColour (lit ? juce::Colour (kColours[l]) : juce::Colour ((s / 4) % 2 ? 0xff242427 : 0xff2b2b2f));
                g.fillRect (grid.getX() + s * cw + 0.5f, grid.getY() + l * rh + 2.0f, cw - 1.0f, rh - 4.0f);
            }
            g.setColour (juce::Colour (kColours[l]));
            g.setFont (13.0f);
            g.drawText (kNames[l], 20 + l * 150, 395, 100, 18, juce::Justification::centred);
        }
        const float ph = proc.playhead.load();
        if (ph >= 0) { g.setColour (juce::Colours::white); g.fillRect (grid.getX() + ph * grid.getWidth(), (float) grid.getY(), 2.0f, (float) grid.getHeight()); }
    }

    void resized() override
    {
        grid = { 20, 50, getWidth() - 40, 260 };
        for (int i = 0; i < kLanes; ++i) knobs[i].setBounds (30 + i * 150, 320, 80, 72);
        clear.setBounds (getWidth() - 110, 12, 90, 28);
    }
    void mouseDown (const juce::MouseEvent& e) override { draw (e); }
    void mouseDrag (const juce::MouseEvent& e) override { draw (e); }

private:
    void draw (const juce::MouseEvent& e) // clic izquierdo pinta, derecho borra
    {
        if (! grid.contains (e.getPosition())) return;
        const int s = juce::jmin (kSteps - 1, (e.x - grid.getX()) * kSteps / grid.getWidth());
        const int l = juce::jmin (kLanes - 1, (e.y - grid.getY()) * kLanes / grid.getHeight());
        if (e.mods.isRightButtonDown()) proc.lanes[l].fetch_and (~(1u << s));
        else                            proc.lanes[l].fetch_or (1u << s);
        repaint();
    }
    void timerCallback() override { repaint(); }

    TrazoProcessor& proc;
    juce::Rectangle<int> grid;
    juce::Slider knobs[kLanes];
    std::unique_ptr<juce::SliderParameterAttachment> links[kLanes];
    juce::TextButton clear { "BORRAR" };
};

juce::AudioProcessorEditor* TrazoProcessor::createEditor() { return new TrazoEditor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new TrazoProcessor(); }
