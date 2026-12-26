#include <juce_audio_utils/juce_audio_utils.h>
#include "Dsp.h"
#include "BinaryData.h"

enum { PITCH, FORM, BAL, LINK, TONE, SHIFT, WET, GAIN, QUAL, ON, NB };
struct Fx { const char* id; const char* name; const char* b; const char* c; float da, db, dc; };
enum { DELAY, REVERB, CHORUS, SAT, DIST, FLANGER, PHASER, WIDTH, RING, VOCODER, NFX };
static const Fx FX[NFX] = {
 {"dly","Delay","Tiempo","Feedback",.35f,.4f,.35f}, {"rev","Reverb","Sala",nullptr,.3f,.6f,0},
 {"cho","Chorus","Rate","Depth",.5f,.25f,.3f},      {"sat","Saturacion","Drive",nullptr,.6f,.35f,0},
 {"dis","Distorsion","Drive",nullptr,.5f,.4f,0},    {"fla","Flanger","Rate","Feedback",.5f,.15f,.6f},
 {"pha","Phaser","Rate","Feedback",.5f,.2f,.5f},    {"wid","Ancho estereo","Ancho",nullptr,1,.75f,0},
 {"rng","Ring Mod","Frecuencia",nullptr,.6f,.2f,0}, {"voc","Vocoder","Portadora",nullptr,1,.3f,0}};

struct Preset { const char* name; int pitch, formant, fx, tone; };
#define B(x) (1 << x)
static const Preset MODES[12] = {
 {"Natural",0,0,0,0}, {"Rapido",5,3,0,30}, {"Juego",7,5,B(CHORUS),40}, {"Tubo",0,0,B(FLANGER),20},
 {"Monstruo",-9,-7,B(SAT)|B(REVERB),10}, {"Robot",0,0,B(RING)|B(FLANGER),40}, {"Demonio",-12,-6,B(DIST)|B(CHORUS)|B(REVERB),10},
 {"Gigante",-7,-12,B(REVERB),0}, {"Alien",6,-5,B(PHASER)|B(RING),40}, {"Chipmunk",12,10,0,30},
 {"Vocoder",0,0,B(VOCODER),30}, {"Cristal",12,4,B(CHORUS)|B(REVERB)|B(DELAY),80}};
static const Preset PR[24] = {
 {"Natural",0,0,0,0}, {"Deep Voice",-5,-4,0,10}, {"Female Voice",5,4,0,30}, {"Male Voice",-4,-3,0,10},
 {"Monster",-9,-7,B(SAT)|B(REVERB),10}, {"Demon",-12,-6,B(DIST)|B(CHORUS)|B(REVERB),10}, {"Robot",0,0,B(RING)|B(FLANGER),40},
 {"Alien",6,-5,B(PHASER)|B(RING),40}, {"Giant",-7,-12,B(REVERB),0}, {"Chipmunk",12,10,0,30}, {"Crystal",12,4,B(CHORUS)|B(REVERB),80},
 {"Vocal Trap",-2,-2,B(DELAY)|B(REVERB),40}, {"Rap Voice",-2,-1,B(SAT),40}, {"Reggaeton",1,0,B(DELAY)|B(CHORUS)|B(SAT),50},
 {"R&B",0,-1,B(REVERB)|B(CHORUS),30}, {"Pop",1,1,B(REVERB)|B(WIDTH),55}, {"Telephone",0,0,B(DIST),100}, {"Radio",0,0,B(SAT),90},
 {"Tube",0,0,B(FLANGER),20}, {"Epic",-3,-4,B(REVERB)|B(DELAY)|B(WIDTH),30}, {"Horror",-8,3,B(FLANGER)|B(REVERB),10},
 {"Cinematic",-5,-5,B(REVERB)|B(CHORUS),20}, {"Hard Shift",24,0,0,30}, {"Ultimate",-3,-2,B(SAT)|B(REVERB)|B(WIDTH),50}};

static juce::AudioProcessorValueTreeState::ParameterLayout layout() {
    juce::AudioProcessorValueTreeState::ParameterLayout l;
    auto num = [&] (const juce::String& id, float lo, float hi, float def, float step = 0.0f) {
        l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID {id, 1}, id, juce::NormalisableRange<float> (lo, hi, step), def)); };
    num ("pitch",-24,24,0); num ("formant",-24,24,0); num ("balance",0,100,100); num ("link",0,100,100); num ("tone",0,100,0);
    num ("shift",-12,12,0); num ("wet",0,100,100); num ("gain",-24,24,0); num ("quality",0,2,0,1); num ("on",0,1,1,1);
    for (auto& f : FX) { juce::String s (f.id); num (s + "on",0,1,0,1); num (s + "a",0,1,f.da); num (s + "b",0,1,f.db); num (s + "c",0,1,f.dc); }
    return l;
}

struct Processor : juce::AudioProcessor {
    juce::AudioProcessorValueTreeState state {*this, nullptr, "DVC", layout()};
    std::atomic<float>* p[NB]; std::atomic<float>* f[NFX][4];
    std::atomic<float> inLv {0}, outLv {0};
    std::array<std::atomic<float>, 2048> scope {}; std::atomic<int> scopePos {0};
    Tuner tuner; int program = 0;
    juce::Reverb reverb; juce::dsp::Chorus<float> chorus, flanger; juce::dsp::Phaser<float> phaser;
    std::vector<float> delay[2]; int dpos = 0; double ringPh = 0, carPh = 0;
    juce::IIRFilter tilt[2], modF[16], carF[16]; float env[16] {};

    Processor() : AudioProcessor (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo(), true)
                                                   .withOutput ("Out", juce::AudioChannelSet::stereo(), true)) {
        const char* ids[NB] = {"pitch","formant","balance","link","tone","shift","wet","gain","quality","on"};
        for (int i = 0; i < NB; ++i) p[i] = state.getRawParameterValue (ids[i]);
        const char* suf[4] = {"on","a","b","c"};
        for (int i = 0; i < NFX; ++i) for (int k = 0; k < 4; ++k) f[i][k] = state.getRawParameterValue (juce::String (FX[i].id) + suf[k]);
    }
    float v (int i) const { return p[i]->load(); }
    void set (const juce::String& id, float x) { auto* q = state.getParameter (id); q->setValueNotifyingHost (q->convertTo0to1 (x)); }
    bool isBusesLayoutSupported (const BusesLayout& b) const override {
        auto o = b.getMainOutputChannelSet();
        return o == b.getMainInputChannelSet() && (o == juce::AudioChannelSet::mono() || o == juce::AudioChannelSet::stereo());
    }
    void prepareToPlay (double sr, int block) override {
        tuner.prepare (sr); setLatencySamples (tuner.latency);
        juce::dsp::ProcessSpec spec {sr, (juce::uint32) juce::jmax (block, 8192), (juce::uint32) juce::jmax (1, getTotalNumOutputChannels())};
        chorus.prepare (spec); flanger.prepare (spec); phaser.prepare (spec); reverb.setSampleRate (sr); reverb.reset();
        for (auto& d : delay) d.assign ((size_t) sr, 0.f);
        dpos = 0;
        for (auto& t : tilt) { t.reset(); t.setCoefficients (juce::IIRCoefficients::makeHighPass (sr, 900.0)); }
        for (int i = 0; i < 16; ++i) {
            const double hz = 120.0 * std::pow (60.0, i / 15.0);
            modF[i].setCoefficients (juce::IIRCoefficients::makeBandPass (sr, hz, 6.0)); carF[i].setCoefficients (juce::IIRCoefficients::makeBandPass (sr, hz, 6.0));
            modF[i].reset(); carF[i].reset(); env[i] = 0;
        }
    }
    void releaseResources() override {}

    void processBlock (juce::AudioBuffer<float>& buf, juce::MidiBuffer&) override {
        juce::ScopedNoDenormals nd;
        const int len = buf.getNumSamples(), ch = juce::jmin (2, buf.getNumChannels());
        if (len == 0 || ch == 0) return;
        inLv = buf.getMagnitude (0, len);
        const bool on = v(ON) > 0.5f;
        tuner.hop = (256 << (int) v(QUAL)) * tuner.dec;
        const double ratio = on ? std::pow (2.0, juce::jlimit (-24.0f, 24.0f, v(PITCH) + v(SHIFT)) / 12.0) : 1.0;
        const float formant = on ? std::pow (2.0f, v(FORM) / 24.0f) : 1.0f;
        const float wet = on ? v(WET) * v(BAL) * 0.0001f : 0.0f;
        auto* L = buf.getWritePointer (0); auto* R = buf.getWritePointer (ch - 1);
        for (int i = 0; i < len; ++i) {
            tuner.push (L[i], R[i]);
            float l, r; tuner.pull (ratio, formant, l, r);
            const auto at = (size_t) ((tuner.n - 1 - tuner.latency) & Tuner::MASK);   // latency-aligned dry
            const float mid = 0.5f * (l + r), k = v(LINK) * 0.01f;
            l += k * (mid - l); r += k * (mid - r);
            L[i] = tuner.in[0][at] * (1 - wet) + l * wet;
            if (ch > 1) R[i] = tuner.in[1][at] * (1 - wet) + r * wet;
        }
        if (on) effects (buf, ch, len);
        buf.applyGain (juce::Decibels::decibelsToGain (v(GAIN)));
        outLv = buf.getMagnitude (0, len);
        int w = scopePos;
        for (int i = 0; i < len; ++i) { scope[(size_t) w] = L[i]; w = (w + 1) & 2047; }
        scopePos = w;
    }

    bool active (int i) const { return f[i][0]->load() > 0.5f; }
    float get (int i, int k) const { return f[i][k]->load(); }

    void effects (juce::AudioBuffer<float>& buf, int ch, int len) {
        const double sr = tuner.sr, twoPi = juce::MathConstants<double>::twoPi;
        for (int i = 0; i < len; ++i) {
            if (active (VOCODER)) {                       // 16-band channel vocoder, internal saw carrier
                const float m = buf.getSample (0, i), mix = get (VOCODER, 1);
                carPh += (60.0 + get (VOCODER, 2) * 240.0) / sr; carPh -= std::floor (carPh);
                const float car = (float) (2 * carPh - 1); float y = 0;
                for (int b = 0; b < 16; ++b) {
                    const float e = std::abs (modF[b].processSingleSampleRaw (m));
                    env[b] += (e - env[b]) * (e > env[b] ? 0.02f : 0.002f);
                    y += carF[b].processSingleSampleRaw (car) * env[b];
                }
                for (int c = 0; c < ch; ++c) buf.setSample (c, i, buf.getSample (c, i) * (1 - mix) + y * 8.0f * mix);
            }
            ringPh += (20.0 + get (RING, 2) * 600.0) / sr; ringPh -= std::floor (ringPh);
            const float mod = (float) std::sin (ringPh * twoPi);
            for (int c = 0; c < ch; ++c) {
                float x = buf.getSample (c, i);
                x += v(TONE) * 0.015f * tilt[c].processSingleSampleRaw (x);
                if (active (RING)) x *= 1.0f + get (RING, 1) * (mod - 1.0f);
                if (active (SAT))  { const float g = 1 + get (SAT, 2) * 8; x += get (SAT, 1) * (std::tanh (x * g) / std::tanh (g) * 0.7f - x); }
                if (active (DIST)) { const float g = 1 + get (DIST, 2) * 30; x += get (DIST, 1) * (juce::jlimit (-0.35f, 0.35f, x * g) - x); }
                buf.setSample (c, i, x);
            }
        }
        juce::dsp::AudioBlock<float> full (buf); auto block = full.getSubsetChannelBlock (0, (size_t) ch);
        juce::dsp::ProcessContextReplacing<float> ctx (block);
        if (active (CHORUS)) { chorus.setMix (get (CHORUS,1) * 0.8f); chorus.setRate (0.1f + get (CHORUS,2) * 4); chorus.setDepth (get (CHORUS,3)); chorus.setCentreDelay (12); chorus.setFeedback (0); chorus.process (ctx); }
        if (active (FLANGER)) { flanger.setMix (get (FLANGER,1)); flanger.setRate (get (FLANGER,2) * 3); flanger.setDepth (0.2f); flanger.setCentreDelay (3); flanger.setFeedback (get (FLANGER,3) * 0.9f); flanger.process (ctx); }
        if (active (PHASER)) { phaser.setMix (get (PHASER,1)); phaser.setRate (get (PHASER,2) * 4); phaser.setDepth (0.8f); phaser.setCentreFrequency (900); phaser.setFeedback (get (PHASER,3) * 0.9f); phaser.process (ctx); }
        const int size = (int) delay[0].size(), time = (int) ((0.03 + get (DELAY,2) * 0.9) * sr);
        for (int i = 0; i < len; ++i) {
            for (int c = 0; c < ch; ++c) {
                const float echo = delay[c][(size_t) ((dpos - time + size) % size)], x = buf.getSample (c, i);
                delay[c][(size_t) dpos] = (active (DELAY) ? x : 0.f) + echo * get (DELAY,3) * 0.85f;
                if (active (DELAY)) buf.setSample (c, i, x + echo * get (DELAY,1));
            }
            dpos = (dpos + 1) % size;
            if (ch > 1 && active (WIDTH)) {
                const float l = buf.getSample (0, i), r = buf.getSample (1, i), m = 0.5f * (l + r), s = 0.5f * (l - r) * get (WIDTH,2) * 2;
                buf.setSample (0, i, m + s); buf.setSample (1, i, m - s);
            }
        }
        if (active (REVERB)) {
            juce::Reverb::Parameters r; r.roomSize = get (REVERB,2); r.wetLevel = get (REVERB,1) * 0.5f; r.dryLevel = 0.8f; reverb.setParameters (r);
            if (ch > 1) reverb.processStereo (buf.getWritePointer (0), buf.getWritePointer (1), len);
            else reverb.processMono (buf.getWritePointer (0), len);
        }
    }

    void apply (const Preset& q) {
        set ("pitch", (float) q.pitch); set ("formant", (float) q.formant); set ("tone", (float) q.tone); set ("shift", 0);
        for (int i = 0; i < NFX; ++i) {
            juce::String s (FX[i].id);
            set (s + "on", (float) ((q.fx >> i) & 1)); set (s + "a", FX[i].da); set (s + "b", FX[i].db); set (s + "c", FX[i].dc);
        }
    }
    int getNumPrograms() override { return 24; }
    int getCurrentProgram() override { return program; }
    const juce::String getProgramName (int i) override { return juce::String (i + 1).paddedLeft ('0', 2) + ". " + PR[i].name; }
    void changeProgramName (int, const juce::String&) override {}
    void setCurrentProgram (int i) override { program = (i + 24) % 24; apply (PR[program]); }
    std::unique_ptr<juce::XmlElement> xml() { auto t = state.copyState(); t.setProperty ("program", program, nullptr); return t.createXml(); }
    void load (const juce::XmlElement& x) {
        if (! x.hasTagName (state.state.getType())) return;
        auto t = juce::ValueTree::fromXml (x); program = juce::jlimit (0, 23, (int) t.getProperty ("program", 0)); state.replaceState (t);
    }
    void getStateInformation (juce::MemoryBlock& mb) override { if (auto x = xml()) copyXmlToBinary (*x, mb); }
    void setStateInformation (const void* d, int s) override { if (auto x = getXmlFromBinary (d, s)) load (*x); }
    const juce::String getName() const override { return "DragonVozChanger"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 3.0; }
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;
};

using SA = juce::AudioProcessorValueTreeState::SliderAttachment;
struct Look : juce::LookAndFeel_V4 {
    void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float t, float a0, float a1, juce::Slider&) override {
        auto r = juce::Rectangle<int> (x, y, w, h).toFloat().reduced (8);
        const auto c = r.getCentre(); const float a = a0 + t * (a1 - a0), rad = r.getWidth() / 2;
        g.setGradientFill ({juce::Colours::white, r.getX(), r.getY(), juce::Colour (0xff6d717c), r.getRight(), r.getBottom(), false});
        g.fillEllipse (r.reduced (7));
        juce::Path arc; arc.addCentredArc (c.x, c.y, rad, rad, 0, a0, a, true);
        g.setColour (juce::Colour (0xff1e90ff).interpolatedWith (juce::Colour (0xffff2436), t)); g.strokePath (arc, juce::PathStrokeType (7));
        g.setColour (juce::Colours::black);
        g.drawLine ({c.getPointOnCircumference (rad * 0.35f, a), c.getPointOnCircumference (rad - 9, a)}, rad * 0.09f);
    }
};

struct FxPanel : juce::Component {
    juce::ToggleButton on[NFX]; juce::Slider s[NFX][3];
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> ba[NFX]; std::unique_ptr<SA> sa[NFX][3];
    FxPanel (Processor& p) {
        const char* suf[3] = {"a","b","c"};
        for (int i = 0; i < NFX; ++i) {
            juce::String id (FX[i].id);
            on[i].setButtonText (FX[i].name); on[i].setBounds (15, 45 + i * 50, 160, 34); addAndMakeVisible (on[i]);
            ba[i] = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (p.state, id + "on", on[i]);
            const char* label[3] = {"Mix", FX[i].b, FX[i].c};
            for (int k = 0; k < 3; ++k) {
                if (label[k] == nullptr || (i == WIDTH && k == 0)) continue;
                s[i][k].setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
                s[i][k].setBounds (180 + k * 190, 52 + i * 50, 180, 28); s[i][k].setTitle (label[k]); addAndMakeVisible (s[i][k]);
                sa[i][k] = std::make_unique<SA> (p.state, id + suf[k], s[i][k]);
            }
        }
        setBounds (20, 180, 760, 555);
    }
    void paint (juce::Graphics& g) override {
        g.fillAll (juce::Colour (0xf20a0c16)); g.setColour (juce::Colours::white); g.setFont (juce::Font (juce::FontOptions (13.0f)));
        for (int i = 0; i < NFX; ++i)
            for (int k = 0; k < 3; ++k)
                if (s[i][k].getParentComponent() != nullptr)
                    g.drawText (s[i][k].getTitle(), s[i][k].getX() + 8, s[i][k].getY() - 14, 150, 14, juce::Justification::left);
    }
};

struct Content : juce::Component, juce::Timer {
    Processor& proc; Look look; FxPanel fx;
    juce::Image bg = juce::ImageCache::getFromMemory (BinaryData::bg_png, BinaryData::bg_pngSize);
    juce::Slider knob[8]; std::unique_ptr<SA> ka[8];
    juce::ComboBox presets, modes; juce::TextButton fxBtn {"EFECTOS"}, hit[13];
    std::unique_ptr<juce::FileChooser> chooser;
    juce::dsp::FFT fft {11}; std::array<float, 4096> fftData {}; float bars[120] {}; juce::uint32 lastTap = 0;

    Content (Processor& pr) : proc (pr), fx (pr) {
        const char* ids[8] = {"pitch","balance","link","formant","shift","wet","gain","tone"};
        const juce::Rectangle<int> rc[8] = {{340,295,210,210}, {948,325,130,130}, {1245,325,130,130}, {1087,572,108,108},
                                            {55,589,96,96}, {1252,828,54,148}, {1352,828,54,148}, {1220,500,80,80}};
        for (int i = 0; i < 8; ++i) {
            const bool fader = i == 5 || i == 6;
            knob[i].setSliderStyle (fader ? juce::Slider::LinearVertical : juce::Slider::RotaryHorizontalVerticalDrag);
            knob[i].setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0); knob[i].setPopupDisplayEnabled (true, false, this);
            if (! fader) knob[i].setLookAndFeel (&look);
            knob[i].setBounds (rc[i]); addAndMakeVisible (knob[i]); ka[i] = std::make_unique<SA> (proc.state, ids[i], knob[i]);
        }
        for (int i = 0; i < 24; ++i) presets.addItem (proc.getProgramName (i), i + 1);
        presets.setSelectedId (proc.program + 1, juce::dontSendNotification);
        presets.onChange = [this] { proc.setCurrentProgram (presets.getSelectedId() - 1); };
        presets.setBounds (862, 234, 170, 32); addAndMakeVisible (presets);
        for (int i = 0; i < 12; ++i) modes.addItem (MODES[i].name, i + 1);
        modes.setTextWhenNothingSelected ("Modo de voz");
        modes.onChange = [this] { if (modes.getSelectedId() > 0) proc.apply (MODES[modes.getSelectedId() - 1]); };
        modes.setBounds (815, 704, 165, 30); addAndMakeVisible (modes);
        // 0 prev, 1 next, 2 save, 3 load, 4 reset, 5-7 modes, 8-10 quality, 11 bypass, 12 delay
        const juce::Rectangle<int> h[13] = {{828,234,32,32},{1034,234,32,32},{1070,234,46,32},{1118,234,46,32},{1166,234,50,32},
            {813,532,136,46},{813,587,136,46},{813,642,136,46},{1317,558,108,44},{1317,608,108,44},{1317,656,108,44},
            {1225,235,220,32},{150,980,95,30}};
        const char* text[5] = {"<", ">", "SAVE", "LOAD", "RESET"};
        for (int i = 0; i < 13; ++i) {
            hit[i].setBounds (h[i]); addAndMakeVisible (hit[i]); hit[i].onClick = [this, i] { press (i); };
            if (i < 5) hit[i].setButtonText (text[i]); else hit[i].setAlpha (0.0f);
        }
        fxBtn.setBounds (20, 140, 120, 34); fxBtn.onClick = [this] { fx.setVisible (! fx.isVisible()); fx.toFront (false); };
        addAndMakeVisible (fxBtn); addChildComponent (fx);
        setSize (1478, 1064); startTimerHz (30);
    }
    ~Content() override { for (auto& k : knob) k.setLookAndFeel (nullptr); }

    void press (int i) {
        if (i < 2) proc.setCurrentProgram (proc.program + (i == 0 ? -1 : 1));
        else if (i == 4) proc.setCurrentProgram (proc.program);
        else if (i >= 5 && i <= 7) modes.setSelectedId (i - 3);
        else if (i >= 8 && i <= 10) proc.set ("quality", (float) (i - 8));
        else if (i == 11) proc.set ("on", proc.v (ON) > 0.5f ? 0.f : 1.f);
        else if (i == 12) proc.set ("dlyon", proc.active (DELAY) ? 0.f : 1.f);
        else {
            const bool save = i == 2;
            chooser = std::make_unique<juce::FileChooser> (save ? "Guardar preset" : "Cargar preset",
                juce::File::getSpecialLocation (juce::File::userDocumentsDirectory), "*.dragonvoz");
            chooser->launchAsync (juce::FileBrowserComponent::canSelectFiles
                | (save ? juce::FileBrowserComponent::saveMode : juce::FileBrowserComponent::openMode),
                [this, save] (const juce::FileChooser& fc) {
                    auto file = fc.getResult(); if (file == juce::File()) return;
                    if (save) { if (auto x = proc.xml()) x->writeTo (file.withFileExtension ("dragonvoz")); }
                    else if (auto x = juce::parseXML (file)) proc.load (*x);
                });
        }
    }
    // Delay pad: X = time, Y = feedback. TAP sets the time from two clicks
    void mouseDown (const juce::MouseEvent& e) override {
        if (juce::Rectangle<int> (80, 982, 62, 28).contains (e.getPosition())) {
            const auto now = juce::Time::getMillisecondCounter();
            if (now - lastTap < 930) proc.set ("dlyb", juce::jlimit (0.f, 1.f, ((now - lastTap) * 0.001f - 0.03f) / 0.9f));
            lastTap = now;
        } else mouseDrag (e);
    }
    void mouseDrag (const juce::MouseEvent& e) override {
        const juce::Rectangle<int> pad (80, 823, 162, 143);
        if (! pad.contains (e.getMouseDownPosition())) return;
        proc.set ("dlyb", juce::jlimit (0.f, 1.f, (e.x - 80) / 162.f));
        proc.set ("dlyc", juce::jlimit (0.f, 1.f, (966 - e.y) / 143.f));
    }
    void timerCallback() override {
        const int start = proc.scopePos;
        fftData.fill (0);
        for (int i = 0; i < 2048; ++i)
            fftData[(size_t) i] = proc.scope[(size_t) ((start + i) & 2047)].load() * (0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * i / 2047));
        fft.performFrequencyOnlyForwardTransform (fftData.data());
        for (int i = 0; i < 120; ++i) {
            const double hz = 20.0 * std::pow (1000.0, i / 119.0);
            const int bin = juce::jlimit (1, 1023, (int) (hz * 2048 / proc.tuner.sr));
            const float db = juce::Decibels::gainToDecibels (fftData[(size_t) bin] / 512.0f, -72.0f);
            bars[i] = juce::jmax (bars[i] * 0.8f, juce::jlimit (0.f, 1.f, (db + 72.f) / 72.f));
        }
        presets.setSelectedId (proc.program + 1, juce::dontSendNotification);
        repaint();
    }
    void paint (juce::Graphics& g) override {
        g.drawImageAt (bg, 0, 0);
        const juce::Colour blue (0xff1e90ff), red (0xffff2436), dark (0xff080a14);
        g.setColour (dark); g.fillRect (319, 814, 856, 154);
        for (int i = 0; i < 120; ++i) {
            g.setColour (blue.interpolatedWith (red, i / 119.0f));
            g.fillRect (319.0f + i * 7.13f, 968.0f - bars[i] * 150, 5.0f, bars[i] * 150);
        }
        g.fillRect (319, 815, (int) (400 * juce::jmin (1.f, proc.inLv.load())), 5);
        g.setColour (red); g.fillRect (319, 823, (int) (400 * juce::jmin (1.f, proc.outLv.load())), 5);
        g.setColour (dark); g.fillRect (80, 823, 162, 143); g.fillRect (150, 980, 95, 30);
        g.setColour (proc.active (DELAY) ? blue : juce::Colours::grey);
        g.drawRect (80, 823, 162, 143); g.fillEllipse (73 + proc.get (DELAY,2) * 162, 959 - proc.get (DELAY,3) * 143, 14, 14);
        g.setColour (juce::Colours::white); g.setFont (juce::Font (juce::FontOptions (20.0f, juce::Font::bold)));
        g.drawText (proc.active (DELAY) ? "ON" : "OFF", 150, 980, 95, 30, juce::Justification::centred);
        g.setColour (dark); g.fillRoundedRectangle (385, 528, 120, 32, 8);
        g.setColour (juce::Colours::white);
        g.drawText (juce::String (proc.v (PITCH), 1) + " st", 385, 528, 120, 32, juce::Justification::centred);
        g.drawText ("Brillo", 1210, 582, 100, 22, juce::Justification::centred);
        g.setColour (juce::Colours::yellow);
        g.drawRoundedRectangle (hit[8 + (int) proc.v (QUAL)].getBounds().toFloat(), 8, 3);
        if (proc.v (ON) < 0.5f) { g.setColour (juce::Colour (0xcc000000)); g.fillEllipse (1228, 240, 22, 22); }
    }
};

struct Editor : juce::AudioProcessorEditor {
    Content content;
    Editor (Processor& p) : AudioProcessorEditor (p), content (p) {
        addAndMakeVisible (content); setResizable (true, true); setResizeLimits (739, 532, 1478, 1064);
        getConstrainer()->setFixedAspectRatio (1478.0 / 1064.0); setSize (1108, 798);
    }
    void resized() override { content.setTransform (juce::AffineTransform::scale (getWidth() / 1478.0f)); }
};
juce::AudioProcessorEditor* Processor::createEditor() { return new Editor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Processor(); }
