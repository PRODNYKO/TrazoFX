#include <juce_audio_utils/juce_audio_utils.h>
#include <array>
#include "Engine.h"
using trazo::Region;

static const char* const kNames[] = { "REVERSE", "STUTTER", "TAPE STOP", "PHONE", "THROW" };
static const juce::uint32 kCol[] = { 0xff4aa8e8, 0xfff2d04b, 0xfff28ab2, 0xff6ed39a, 0xfff0523d };
static constexpr int kBins = 32, kPeaks = 1024 * 32; // 256 compases

class TrazoProcessor : public juce::AudioProcessor
{
public:
    TrazoProcessor() : AudioProcessor (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo())
                                                        .withOutput ("Out", juce::AudioChannelSet::stereo()))
    { for (auto& p : peaks) p = 0.0f; }

    void prepareToPlay (double sr, int) override { engine.prepare (sr); rate = sr; }
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& l) const override
    { return l.getMainInputChannelSet() == juce::AudioChannelSet::stereo() && l.getMainOutputChannelSet() == juce::AudioChannelSet::stereo(); }

    void processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&) override
    {
        juce::ScopedNoDenormals nd;
        double bpm = manualBpm.load(), ppq = 0; bool playing = false;
        if (auto* h = getPlayHead())
            if (auto pos = h->getPosition())
            {
                bpm = pos->getBpm().orFallback (bpm);
                ppq = pos->getPpqPosition().orFallback (0.0);
                playing = pos->getIsPlaying();
            }
        if (playing)
            for (int i = 0; i < b.getNumSamples(); ++i)
            {
                const int bin = (int) ((ppq + i * bpm / (60.0 * rate)) * kBins);
                if (bin < 0 || bin >= kPeaks) continue;
                const float v = std::abs (b.getSample (0, i));
                peaks[(size_t) bin] = bin == lastBin ? std::max (peaks[(size_t) bin].load(), v) : v;
                lastBin = bin;
            }
        {   // el hilo de audio nunca espera a la interfaz
            const juce::SpinLock::ScopedTryLockType tl (lock);
            if (tl.isLocked()) { local = shared; localCount = count; }
        }
        engine.process (b.getArrayOfWritePointers(), b.getNumSamples(), ppq, bpm, playing, local.data(), localCount);
        playhead = playing ? ppq : -1.0;
    }

    std::vector<Region> getRegions()
    { const juce::SpinLock::ScopedLockType sl (lock); return { shared.begin(), shared.begin() + count }; }
    void setRegions (const std::vector<Region>& v)
    {
        const juce::SpinLock::ScopedLockType sl (lock);
        count = juce::jmin ((int) v.size(), trazo::kMaxRegions);
        std::copy_n (v.begin(), count, shared.begin());
    }

    void getStateInformation (juce::MemoryBlock& d) override
    {
        juce::MemoryOutputStream s (d, false);
        s.writeInt (0x545a3032); s.writeFloat (manualBpm);
        for (auto& r : getRegions()) { s.writeDouble (r.start); s.writeDouble (r.end); s.writeInt (r.fx); s.writeFloat (r.amount); for (float v : r.p) s.writeFloat (v); }
    }
    void setStateInformation (const void* data, int n) override
    {
        juce::MemoryInputStream s (data, (size_t) n, false);
        std::vector<Region> v;
        const bool v2 = s.readInt() == 0x545a3032;
        if (v2) manualBpm = s.readFloat(); else s.setPosition (0);
        while (s.getNumBytesRemaining() >= 24)
        {
            Region r; r.start = s.readDouble(); r.end = s.readDouble(); r.fx = juce::jlimit (0, trazo::NumFx - 1, s.readInt()); r.amount = s.readFloat();
            setDefaults (r.p, r.fx);
            if (v2) for (float& x : r.p) x = s.readFloat();
            v.push_back (r);
        }
        setRegions (v);
    }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "TrazoFX"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 6.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    std::array<std::atomic<float>, kPeaks> peaks;
    std::atomic<double> playhead { -1.0 };
    std::atomic<float> manualBpm { 120.0f };
    bool captured (const Region& r) const { return engine.swell.isCaptured (r.start, r.end); }

private:
    trazo::Engine engine;
    std::array<Region, trazo::kMaxRegions> shared {}, local {};
    int count = 0, localCount = 0, lastBin = -1;
    double rate = 48000;
    juce::SpinLock lock;
};

class TrazoEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit TrazoEditor (TrazoProcessor& p) : AudioProcessorEditor (p), proc (p)
    {
        for (int i = 0; i < trazo::NumFx; ++i)
        {
            auto& b = tools[i];
            b.setButtonText (kNames[i]);
            b.setColour (juce::TextButton::buttonOnColourId, juce::Colour (kCol[i]).darker());
            b.setClickingTogglesState (true); b.setRadioGroupId (1);
            b.onClick = [this, i] { fx = i; selected = -1; showKnobs(); };
            addAndMakeVisible (b);
        }
        tools[0].setToggleState (true, juce::dontSendNotification);
        undo.onClick = [this] { if (! history.empty()) { proc.setRegions (history.back()); history.pop_back(); selected = -1; showKnobs(); } };
        addAndMakeVisible (undo);
        for (int i = 0; i < 8; ++i)
        {
            auto& k = knob[i];
            k.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
            k.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 70, 18);
            addAndMakeVisible (k); addAndMakeVisible (label[i]);
            label[i].setJustificationType (juce::Justification::centred);
            if (i == 7) continue;
            k.onDragStart = [this] { history.push_back (proc.getRegions()); };
            k.onValueChange = [this, i]
            {
                const auto& d = kKnobs[shownFx][i];
                auto v = proc.getRegions();
                if (selected < 0 || selected >= (int) v.size()) return;
                auto& r = v[(size_t) selected];
                (d.idx < 0 ? r.amount : r.p[d.idx]) = (float) knob[i].getValue();
                proc.setRegions (v);
            };
        }
        label[7].setText ("BPM sin host", juce::dontSendNotification);
        knob[7].setRange (40, 240, 0.1); knob[7].setValue (p.manualBpm.load(), juce::dontSendNotification);
        knob[7].onValueChange = [this] { proc.manualBpm = (float) knob[7].getValue(); };
        setSize (900, 520);
        showKnobs();
        startTimerHz (30);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xff161618));
        g.setColour (juce::Colour (0xff232327)); g.fillRoundedRectangle (area.toFloat(), 8.0f);
        g.reduceClipRegion (area);
        for (double b = std::floor (first); b < first + span; b += 1.0)
        {
            g.setColour (juce::Colours::white.withAlpha (std::fmod (b, 4.0) == 0 ? 0.25f : 0.08f));
            g.fillRect (xOf (b), (float) area.getY(), 1.0f, (float) area.getHeight());
        }
        const double pos = proc.playhead.load();
        g.setColour (juce::Colours::white);
        g.setFont (14.0f);
        g.drawText ("Vista desde compas " + juce::String ((int) (first / 4.0) + 1)
                      + (pos >= 0 ? "  |  sonando: compas " + juce::String ((int) (pos / 4.0) + 1) : juce::String ("  |  detenido")),
                    area.reduced (10, 6), juce::Justification::topLeft);
        if (selected >= 0 && selected < (int) proc.getRegions().size() && proc.getRegions()[(size_t) selected].fx == trazo::Reverse)
            g.drawText (proc.captured (proc.getRegions()[(size_t) selected]) ? "REVERSE: silaba capturada" : "REVERSE: reproduci la region una vez para capturarla",
                        area.reduced (10, 26), juce::Justification::topLeft);
        const float mid = area.getY() + 110.0f;
        g.setColour (juce::Colours::lightgrey);
        for (int x = 0; x < area.getWidth(); ++x)
        {
            const int bin = (int) (beatOf ((float) (area.getX() + x)) * kBins);
            if (bin >= 0 && bin < kPeaks) { const float h = juce::jmin (1.0f, proc.peaks[(size_t) bin].load()) * 100.0f; g.fillRect ((float) (area.getX() + x), mid - h, 1.0f, h * 2 + 1); }
        }
        const auto v = proc.getRegions();
        for (int i = 0; i < (int) v.size(); ++i)
        {
            const auto& r = v[(size_t) i];
            const juce::Rectangle<float> box (xOf (r.start), laneY (r.fx), xOf (r.end) - xOf (r.start), 22.0f);
            g.setColour (juce::Colour (kCol[r.fx]).withAlpha (0.18f));
            g.fillRect (box.getX(), (float) area.getY(), box.getWidth(), 220.0f);
            g.setColour (juce::Colour (kCol[r.fx]).withMultipliedAlpha (0.35f + 0.65f * r.amount));
            g.fillRoundedRectangle (box, 4.0f);
            if (i == selected) { g.setColour (juce::Colours::white); g.drawRoundedRectangle (box, 4.0f, 2.0f); }
        }
        const double ph = proc.playhead.load();
        if (ph >= 0) { g.setColour (juce::Colours::white); g.fillRect (xOf (ph), (float) area.getY(), 2.0f, (float) area.getHeight()); }
    }

    void resized() override
    {
        for (int i = 0; i < trazo::NumFx; ++i) tools[i].setBounds (16 + i * 120, 12, 112, 30);
        undo.setBounds (getWidth() - 106, 12, 90, 30);
        area = { 16, 54, getWidth() - 32, 350 };
        for (int i = 0; i < 8; ++i) { label[i].setBounds (16 + i * 108, 410, 108, 18); knob[i].setBounds (16 + i * 108, 430, 108, 80); }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        drag = 0;
        if (! area.contains (e.getPosition())) return;
        auto v = proc.getRegions();
        selected = -1;
        for (int i = 0; i < (int) v.size(); ++i)
        {
            const auto& r = v[(size_t) i];
            if (e.position.y >= laneY (r.fx) && e.position.y < laneY (r.fx) + 22 && e.position.x >= xOf (r.start) - 4 && e.position.x <= xOf (r.end) + 4) selected = i;
        }
        history.push_back (v);
        if (selected >= 0)
        {
            auto& r = v[(size_t) selected];
            if (e.mods.isRightButtonDown()) { v.erase (v.begin() + selected); selected = -1; proc.setRegions (v); showKnobs(); return; }
            drag = std::abs (e.position.x - xOf (r.start)) < 7 ? 2 : std::abs (e.position.x - xOf (r.end)) < 7 ? 3 : 1;
            anchor = beatOf (e.position.x); original = r;
        }
        else if (! e.mods.isRightButtonDown() && (int) v.size() < trazo::kMaxRegions)
        {
            const double s = snap (beatOf (e.position.x), e);
            Region n { s, s + 0.25, fx, 1.0f }; setDefaults (n.p, fx); v.push_back (n);
            selected = (int) v.size() - 1; drag = 4; anchor = s; proc.setRegions (v);
        }
    }
    void showKnobs()
    {
        const auto v = proc.getRegions();
        const bool has = selected >= 0 && selected < (int) v.size();
        shownFx = has ? v[(size_t) selected].fx : fx;
        for (int i = 0; i < 7; ++i)
        {
            const auto& d = kKnobs[shownFx][i];
            knob[i].setVisible (has && d.name); label[i].setVisible (has && d.name);
            if (! d.name) continue;
            label[i].setText (d.name, juce::dontSendNotification);
            const bool isDiv = juce::String (d.name) == "DIVISION"; const int f = shownFx;
            knob[i].textFromValueFunction = [isDiv, f] (double x) { return isDiv ? juce::String (f == trazo::Throw ? kThrowName[(int) x] : kStutName[(int) x]) : juce::String (x, 2); };
            knob[i].setRange (d.lo, d.hi, d.step);
            if (has) knob[i].setValue (d.idx < 0 ? v[(size_t) selected].amount : v[(size_t) selected].p[d.idx], juce::dontSendNotification);
            knob[i].updateText();
        }
    }
    void mouseUp (const juce::MouseEvent&) override { drag = 0; showKnobs(); }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        auto v = proc.getRegions();
        if (drag == 0 || selected < 0 || selected >= (int) v.size()) return;
        auto& r = v[(size_t) selected];
        const double now = snap (beatOf (e.position.x), e);
        if (drag == 1) { const double s = juce::jmax (0.0, snap (original.start + beatOf (e.position.x) - anchor, e)); r.start = s; r.end = s + original.end - original.start; }
        if (drag == 2) r.start = juce::jlimit (0.0, r.end - 0.0625, now);
        if (drag == 3) r.end = juce::jmax (r.start + 0.0625, now);
        if (drag == 4) { r.start = juce::jmax (0.0, juce::jmin (anchor, now)); r.end = juce::jmax (anchor, now, r.start + 0.0625); }
        proc.setRegions (v);
    }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (e.mods.isCtrlDown()) span = juce::jlimit (2.0, 64.0, span * (w.deltaY > 0 ? 0.8 : 1.25));
        else first = juce::jlimit (0.0, 1024.0 - span, first - w.deltaY * span * 0.5);
    }

private:
    float xOf (double b) const { return (float) (area.getX() + (b - first) / span * area.getWidth()); }
    double beatOf (float x) const { return first + (x - area.getX()) / area.getWidth() * span; }
    float laneY (int f) const { return (float) (area.getY() + 224 + f * 25); }
    static double snap (double b, const juce::MouseEvent& e) { return e.mods.isShiftDown() ? b : std::round (b * 4.0) / 4.0; }
    void timerCallback() override // la vista sigue a la reproduccion
    {
        const double ph = proc.playhead.load();
        if (ph >= 0 && drag == 0 && (ph < first || ph >= first + span))
            first = juce::jlimit (0.0, 1024.0 - span, std::floor (ph / span) * span);
        repaint();
    }

    TrazoProcessor& proc;
    juce::TextButton tools[trazo::NumFx], undo { "DESHACER" };
    juce::Slider knob[8];
    juce::Label label[8];
    int shownFx = 0;
    juce::Rectangle<int> area;
    std::vector<std::vector<Region>> history;
    Region original;
    double first = 0, span = 8, anchor = 0;
    int fx = 0, selected = -1, drag = 0;
};

juce::AudioProcessorEditor* TrazoProcessor::createEditor() { return new TrazoEditor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new TrazoProcessor(); }
