#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_dsp/juce_dsp.h>
#include "BinaryData.h"
using namespace juce;

struct Preset { String name; int cat; float ratio, fm, saw, a, d, s, r, oct; };
static const StringArray cats { "Pianos", "Bell & Keys", "Plucks", "Pads", "Basses", "Synths" };
static std::vector<Preset> makePresets() {
    const char* names[] = {
        "Roa Piano Dream|Trap RnB Piano|Boricua Piano|Dei V Style Keys|Omar Courts Keys|Romantic Piano|Melodic Grand|Night Vibes Piano|Trap Piano Chill|R&B Piano Flow|Dark Piano|Emotional Piano",
        "Crystal Bells|Dream Bells|Dark Bells|Angel Bells|Romantic Keys|Ambient Keys|Space Bells|Pluck Bells",
        "Latin Pluck|Soft Pluck|Dream Pluck|Dark Pluck|Tropical Pluck|Emotional Pluck|Space Pluck",
        "Angel Pad|Dark Atmosphere|Dream Pad|Ambient Pad|Romantic Pad|Space Pad|Analog Pad",
        "Deep 808|Smooth Bass|Melodic Bass|Dark 808|RnB Sub|Distorted 808",
        "Analog Lead|Modern Lead|Ambient Synth|Retro Synth|Dream Synth|Space Synth" };
    //                  ratio  fm    saw    a     d     s     r    oct
    const float b[6][8] { {1.f,  1.6f, 0.05f, .004f, 1.8f, .12f, .45f, 0}, {3.5f, 2.2f, 0.f, .002f, 2.4f, 0.f, 1.2f, 0},
        {2.f, 1.8f, .35f, .002f, .35f, 0.f, .25f, 0}, {1.f, .4f, .65f, .6f, 1.5f, .8f, 1.8f, 0},
        {.5f, .7f, 0.f, .004f, 2.f, .5f, .2f, -1}, {1.f, .5f, .85f, .01f, .4f, .7f, .3f, 0} };
    std::vector<Preset> out;
    for (int c = 0; c < 6; ++c) {
        auto n = StringArray::fromTokens(names[c], "|", "");
        for (int i = 0; i < n.size(); ++i) {
            const float v = (float) ((i * 5) % n.size()) / (float) n.size(); // variación por preset
            out.push_back({ n[i], c, b[c][0], b[c][1] * (.55f + v), jlimit(0.f, 1.f, b[c][2] + .15f * v),
                            b[c][3], b[c][4] * (.7f + .6f * v), b[c][5], b[c][6] * (.8f + .5f * v), b[c][7] });
        }
    }
    return out;
}
static const std::vector<Preset> presets = makePresets();

struct Shared { std::atomic<float>* preset{}; std::atomic<float>* ambient{}; };
struct Sound : SynthesiserSound { bool appliesToNote(int) override { return true; } bool appliesToChannel(int) override { return true; } };

struct Voice : SynthesiserVoice {
    Shared& sh; ADSR env; Preset p = presets[0];
    double ph = 0, ph2 = 0, mph = 0, lfo = 0, inc = 0; float vel = 0, bright = 1, bend = 1, mod = 0;
    Voice(Shared& s) : sh(s) {}
    bool canPlaySound(SynthesiserSound*) override { return true; }
    void startNote(int note, float v, SynthesiserSound*, int wheel) override {
        p = presets[(size_t) jlimit(0, (int) presets.size() - 1, (int) *sh.preset)];
        vel = v; bright = 1; ph = ph2 = mph = 0;
        inc = MidiMessage::getMidiNoteInHertz(note) * std::pow(2.0, p.oct) / getSampleRate();
        pitchWheelMoved(wheel);
        env.setSampleRate(getSampleRate());
        env.setParameters({ p.a, p.d, p.s, p.r * (1.f + 2.f * sh.ambient->load()) });
        env.noteOn();
    }
    void stopNote(float, bool tail) override { if (tail) env.noteOff(); else { env.reset(); clearCurrentNote(); } }
    void pitchWheelMoved(int w) override { bend = std::pow(2.f, (w - 8192) / 8192.f * 2.f / 12.f); }
    void controllerMoved(int cc, int v) override { if (cc == 1) mod = v / 127.f; }
    static double saw(double t, double dt) { // PolyBLEP
        double y = 2 * t - 1;
        if (t < dt) { t /= dt; y -= t + t - t * t - 1; } else if (t > 1 - dt) { t = (t - 1) / dt; y -= t * t + t + t + 1; }
        return y;
    }
    void renderNextBlock(AudioBuffer<float>& out, int start, int num) override {
        if (! isVoiceActive()) return;
        const double tau = MathConstants<double>::twoPi, det = .002 + .008 * sh.ambient->load();
        for (int i = start; i < start + num; ++i) {
            lfo += 5.5 / getSampleRate(); lfo -= std::floor(lfo);
            const double f = inc * bend * (1 + mod * .012 * std::sin(tau * lfo));
            const double tone = std::sin(tau * ph + p.fm * bright * std::sin(tau * mph));
            const double saws = .5 * (saw(ph, f) + saw(ph2, f * (1 + det)));
            const float s = (float) (tone * (1 - p.saw) + saws * p.saw) * env.getNextSample() * vel * .22f;
            for (int c = 0; c < out.getNumChannels(); ++c) out.addSample(c, i, s);
            ph += f; ph -= std::floor(ph); ph2 += f * (1 + det); ph2 -= std::floor(ph2);
            mph += f * p.ratio; mph -= std::floor(mph);
            bright *= 1.f - (float) (1.5 / getSampleRate());
            if (! env.isActive()) { clearCurrentNote(); break; }
        }
    }
};

static AudioProcessorValueTreeState::ParameterLayout layout() {
    AudioProcessorValueTreeState::ParameterLayout l;
    auto f = [&](const char* id, float def) { l.add(std::make_unique<AudioParameterFloat>(ParameterID{id,1}, id, 0.f, 1.f, def)); };
    auto c = [&](const char* id, StringArray items, int def) { l.add(std::make_unique<AudioParameterChoice>(ParameterID{id,1}, id, items, def)); };
    auto b = [&](const char* id, bool def) { l.add(std::make_unique<AudioParameterBool>(ParameterID{id,1}, id, def)); };
    f("melody",.8f); f("harmony",.6f); f("ambient",.3f); f("reverb",.35f); f("delay",.2f); f("master",.8f);
    f("swing",.15f); f("filter",1.f); f("size",.7f); f("feedback",.35f);
    b("arp",false); b("chords",false); b("fx",true);
    c("arpMode",{"Up","Down","Up-Down","Random"},0); c("rate",{"1/4","1/8","1/16","1/32"},2);
    c("chord",{"Major","Minor","Maj7","Min7","Sus2","Sus4"},2); c("inversion",{"Root","1st","2nd","3rd"},0); c("voices",{"1","2","3","4"},3);
    StringArray n; for (auto& p : presets) n.add(p.name);
    c("preset", n, 0);
    return l;
}

struct Plugin : AudioProcessor {
    AudioProcessorValueTreeState state { *this, nullptr, "STATE", layout() };
    Shared sh; Synthesiser synth; MidiKeyboardState keys;
    Reverb reverb; dsp::StateVariableTPTFilter<float> lp; dsp::DelayLine<float> line { 768000 };
    float held[128] {}, sounding[128] {}; double clock = 0; int step = 0;
    std::atomic<float> level { 0 }; std::atomic<int> wheel { 8192 }, modw { 0 }; int lastWheel = 8192, lastMod = 0;
    Plugin() : AudioProcessor(BusesProperties().withOutput("Out", AudioChannelSet::stereo(), true)) {
        sh.preset = state.getRawParameterValue("preset"); sh.ambient = state.getRawParameterValue("ambient");
        synth.addSound(new Sound()); for (int i = 0; i < 32; ++i) synth.addVoice(new Voice(sh));
    }
    float get(const char* id) { return state.getRawParameterValue(id)->load(); }
    void prepareToPlay(double sr, int block) override {
        synth.setCurrentPlaybackSampleRate(sr); reverb.setSampleRate(sr);
        lp.prepare({ sr, (uint32) block, 2 }); line.prepare({ sr, (uint32) block, 2 }); keys.reset();
    }
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& l) const override { return l.getMainOutputChannelSet() == AudioChannelSet::stereo(); }

    void desired(float (&d)[128]) { // notas pulsadas + acordes
        static const int ch[6][4] { {0,4,7,12},{0,3,7,12},{0,4,7,11},{0,3,7,10},{0,2,7,12},{0,5,7,12} };
        const float mel = get("melody"), har = get("harmony");
        const bool on = get("chords") > .5f; const int type = (int) get("chord"), inv = (int) get("inversion"), nv = (int) get("voices") + 1;
        for (int n = 0; n < 128; ++n) if (held[n] > 0) {
            for (int k = 0; k < (on ? nv : 1); ++k) {
                const int t = n + (on ? ch[type][k] + (k < inv ? 12 : 0) : 0);
                const float v = held[n] * (k == 0 ? mel : har);
                if (t < 128) d[t] = jmax(d[t], v);
            }
        }
    }
    void sync(const float (&d)[128], MidiBuffer& out, int pos) {
        for (int n = 0; n < 128; ++n) {
            if (sounding[n] > 0 && d[n] <= 0) out.addEvent(MidiMessage::noteOff(1, n), pos);
            if (sounding[n] <= 0 && d[n] > 0) out.addEvent(MidiMessage::noteOn(1, n, d[n]), pos);
            sounding[n] = d[n];
        }
    }
    void processBlock(AudioBuffer<float>& buf, MidiBuffer& midi) override {
        ScopedNoDenormals nd; buf.clear(); const int len = buf.getNumSamples(); const double sr = getSampleRate();
        keys.processNextMidiBuffer(midi, 0, len, true);
        MidiBuffer out;
        if (int w = wheel; w != lastWheel) out.addEvent(MidiMessage::pitchWheel(1, lastWheel = w), 0);
        if (int m = modw; m != lastMod) out.addEvent(MidiMessage::controllerEvent(1, 1, lastMod = m), 0);
        double bpm = 120; if (auto* ph = getPlayHead()) if (auto pos = ph->getPosition()) bpm = pos->getBpm().orFallback(120.0);
        const bool arp = get("arp") > .5f;
        const double base = sr * 60 / bpm / (1 << (int) get("rate"));
        auto it = midi.begin();
        for (int i = 0; i < len; ++i) {
            bool changed = i == 0;
            for (; it != midi.end() && (*it).samplePosition <= i; ++it) {
                auto m = (*it).getMessage();
                if (m.isNoteOn()) held[m.getNoteNumber()] = m.getFloatVelocity();
                else if (m.isNoteOff()) held[m.getNoteNumber()] = 0;
                else { if (m.isAllNotesOff() || m.isAllSoundOff()) zeromem(held, sizeof(held)); m.setChannel(1); out.addEvent(m, i); }
                changed = true;
            }
            if (! arp) { if (changed) { float d[128] {}; desired(d); sync(d, out, i); } continue; }
            if ((clock -= 1) <= 0) {
                clock += base * (1 + (step % 2 == 0 ? 1 : -1) * get("swing") * .5);
                float d[128] {}, one[128] {}; desired(d);
                int list[128], n = 0; for (int k = 0; k < 128; ++k) if (d[k] > 0) list[n++] = k;
                if (n > 0) {
                    const int mode = (int) get("arpMode"), span = jmax(1, 2 * n - 2);
                    int x = step % n;
                    if (mode == 1) x = n - 1 - x;
                    if (mode == 2) { x = step % span; if (x >= n) x = span - x; }
                    if (mode == 3) x = Random::getSystemRandom().nextInt(n);
                    one[list[x]] = d[list[x]];
                }
                float none[128] {}; sync(none, out, i); sync(one, out, i); ++step;
            }
        }
        midi.clear();
        synth.renderNextBlock(buf, out, 0, len);
        const bool fx = get("fx") > .5f;
        dsp::AudioBlock<float> block(buf);
        if (fx) {
            lp.setCutoffFrequency((float) jmin(sr * .45, 200.0 * std::pow(90.0, (double) get("filter"))));
            lp.process(dsp::ProcessContextReplacing<float>(block));
            const float mix = get("delay"), fb = get("feedback") * .85f;
            line.setDelay((float) jmin(767000.0, sr * 45 / bpm)); // corchea con puntillo
            for (int c = 0; c < 2; ++c) for (int i = 0; i < len; ++i) {
                const float in = buf.getSample(c, i), echo = line.popSample(c);
                line.pushSample(c, in + echo * fb); buf.setSample(c, i, in + echo * mix);
            }
            Reverb::Parameters r; const float wet = get("reverb");
            r.roomSize = jmin(1.f, get("size") + .2f * get("ambient")); r.wetLevel = wet * .4f; r.dryLevel = 1 - wet * .4f; r.damping = .4f;
            reverb.setParameters(r); reverb.processStereo(buf.getWritePointer(0), buf.getWritePointer(1), len);
        }
        buf.applyGain(get("master"));
        for (int c = 0; c < 2; ++c) for (int i = 0; i < len; ++i) buf.setSample(c, i, std::tanh(buf.getSample(c, i)));
        level = buf.getMagnitude(0, len);
    }
    AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const String getName() const override { return "RoaBeats"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 5; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const String getProgramName(int) override { return {}; }
    void changeProgramName(int, const String&) override {}
    void getStateInformation(MemoryBlock& m) override { if (auto x = state.copyState().createXml()) copyXmlToBinary(*x, m); }
    void setStateInformation(const void* d, int n) override { if (auto x = getXmlFromBinary(d, n)) state.replaceState(ValueTree::fromXml(*x)); }
};

const Colour purple(0xff9b30ff), panel(0xee0d0816);
struct Look : LookAndFeel_V4 {
    Look() {
        setColour(ComboBox::backgroundColourId, panel); setColour(ComboBox::outlineColourId, purple.withAlpha(.6f));
        setColour(TextButton::buttonColourId, panel); setColour(TextButton::buttonOnColourId, purple);
        setColour(ListBox::backgroundColourId, Colours::transparentBlack); setColour(PopupMenu::backgroundColourId, panel);
        setColour(Slider::thumbColourId, purple); setColour(TextEditor::backgroundColourId, panel);
    }
    void drawRotarySlider(Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, Slider&) override {
        auto r = Rectangle<int>(x, y, w, h).toFloat(); const float d = jmin(r.getWidth(), r.getHeight()) - 8;
        r = r.withSizeKeepingCentre(d, d); const auto c = r.getCentre(); const float a = a0 + pos * (a1 - a0);
        g.setGradientFill(ColourGradient(Colour(0xff453a52), c.x, r.getY(), Colour(0xff08060c), c.x, r.getBottom(), false));
        g.fillEllipse(r.reduced(5));
        Path arc; arc.addCentredArc(c.x, c.y, d / 2, d / 2, 0, a0, a, true);
        g.setColour(purple.withAlpha(.3f)); g.strokePath(arc, PathStrokeType(9));
        g.setColour(purple.brighter(.3f)); g.strokePath(arc, PathStrokeType(4));
        g.setColour(Colours::white); g.drawLine({ c.getPointOnCircumference(d * .18f, a), c.getPointOnCircumference(d * .38f, a) }, 3);
    }
};
struct List : ListBoxModel {
    StringArray items; int selected = 0; std::function<void(int)> click;
    int getNumRows() override { return items.size(); }
    void paintListBoxItem(int row, Graphics& g, int w, int h, bool) override {
        if (row == selected) { g.setColour(purple.withAlpha(.8f)); g.fillRoundedRectangle(0, 0, (float) w, (float) h, 5); }
        g.setColour(Colours::white); g.setFont(16.f); g.drawText(items[row], 12, 0, w - 14, h, Justification::centredLeft);
    }
    void listBoxItemClicked(int row, const MouseEvent&) override { click(row); }
};

struct Editor : AudioProcessorEditor, Timer {
    using APVTS = AudioProcessorValueTreeState;
    Plugin& p; Look look; Component root; Image bg = ImageCache::getFromMemory(BinaryData::fondo_jpg, BinaryData::fondo_jpgSize);
    OwnedArray<Slider> sliders; OwnedArray<ComboBox> boxes; OwnedArray<ToggleButton> toggles; OwnedArray<Label> labels;
    OwnedArray<APVTS::SliderAttachment> sa; OwnedArray<APVTS::ComboBoxAttachment> ca; OwnedArray<APVTS::ButtonAttachment> ba;
    List catModel, preModel; ListBox catList { {}, &catModel }, preList { {}, &preModel }; TextEditor search;
    TextButton prev { "<" }, next { ">" }, name, save { "Guardar" }, load { "Cargar" };
    MidiKeyboardComponent kb; Slider pitch, mod, octave; std::vector<int> shown; int cat = 0; float bars[40] {};
    std::unique_ptr<FileChooser> chooser;

    void text(const String& t, int x, int y, int w) {
        auto* l = labels.add(new Label({}, t)); l->setBounds(x, y, w, 24); l->setJustificationType(Justification::centred); root.addAndMakeVisible(l);
    }
    void knob(const String& id, const String& t, int x, int y, int size) {
        auto* s = sliders.add(new Slider(Slider::RotaryHorizontalVerticalDrag, Slider::NoTextBox));
        s->setPopupDisplayEnabled(true, false, this); s->setBounds(x, y, size, size); root.addAndMakeVisible(s);
        sa.add(new APVTS::SliderAttachment(p.state, id, *s)); text(t, x - 10, y + size - 2, size + 20);
    }
    void combo(const String& id, const String& t, int x, int y) {
        auto* c = boxes.add(new ComboBox());
        c->addItemList(static_cast<AudioParameterChoice*>(p.state.getParameter(id))->choices, 1);
        c->setBounds(x + 90, y, 160, 30); root.addAndMakeVisible(c);
        ca.add(new APVTS::ComboBoxAttachment(p.state, id, *c)); text(t, x, y + 3, 85);
    }
    void toggle(const String& id, const String& t, int x) {
        auto* b = toggles.add(new ToggleButton(t)); b->setBounds(x, 616, 200, 30); root.addAndMakeVisible(b);
        ba.add(new APVTS::ButtonAttachment(p.state, id, *b));
    }
    void select(int i) {
        auto* q = p.state.getParameter("preset"); q->setValueNotifyingHost(q->convertTo0to1((float) i));
    }
    void filter() {
        shown.clear(); preModel.items.clear(); const auto t = search.getText();
        for (int i = 0; i < (int) presets.size(); ++i)
            if (t.isEmpty() ? presets[(size_t) i].cat == cat : presets[(size_t) i].name.containsIgnoreCase(t)) { shown.push_back(i); preModel.items.add(presets[(size_t) i].name); }
        preList.updateContent(); preList.repaint();
    }
    Editor(Plugin& o) : AudioProcessorEditor(o), p(o), kb(o.keys, MidiKeyboardComponent::horizontalKeyboard) {
        setLookAndFeel(&look); addAndMakeVisible(root); root.setSize(1536, 1024);
        root.addMouseListener(this, false);
        const char* big[] { "melody", "harmony", "ambient", "reverb", "delay", "master" };
        for (int i = 0; i < 6; ++i) knob(big[i], String(big[i]).toUpperCase(), 422 + i * 158, 456, 106);
        toggle("arp", "ARP / MELODY", 330); combo("arpMode", "Mode", 325, 660); combo("rate", "Rate", 325, 705); knob("swing", "Swing", 425, 735, 62);
        toggle("chords", "CHORDS", 640); combo("chord", "Mode", 635, 660); combo("inversion", "Inversion", 635, 705); combo("voices", "Voices", 635, 750);
        toggle("fx", "FX SPACE", 930); knob("filter", "Filter", 925, 675, 75); knob("size", "Size", 1017, 675, 75); knob("feedback", "Feedback", 1109, 675, 75);
        for (Component* c : std::initializer_list<Component*> { &catList, &preList, &search, &prev, &next, &name, &save, &load, &kb, &pitch, &mod, &octave }) root.addAndMakeVisible(c);
        catModel.items = cats; catModel.click = [this](int r) { cat = catModel.selected = r; search.clear(); filter(); catList.repaint(); };
        preModel.click = [this](int r) { select(shown[(size_t) r]); };
        search.setTextToShowWhenEmpty("Buscar preset...", Colours::grey); search.onTextChange = [this] { filter(); };
        search.setBounds(28, 146, 252, 36); catList.setRowHeight(28); catList.setBounds(22, 195, 264, 170); preList.setRowHeight(26); preList.setBounds(22, 385, 264, 440);
        prev.setBounds(525, 18, 62, 50); name.setBounds(589, 18, 358, 50); next.setBounds(949, 18, 62, 50);
        save.setBounds(1233, 18, 135, 44); load.setBounds(1378, 18, 135, 44);
        const int total = (int) presets.size();
        prev.onClick = [this, total] { select(((int) p.get("preset") + total - 1) % total); };
        next.onClick = [this, total] { select(((int) p.get("preset") + 1) % total); };
        save.onClick = [this] {
            chooser = std::make_unique<FileChooser>("Guardar preset", File::getSpecialLocation(File::userDocumentsDirectory), "*.roapreset");
            chooser->launchAsync(FileBrowserComponent::saveMode | FileBrowserComponent::warnAboutOverwriting, [this](const FileChooser& f) {
                if (f.getResult() != File()) if (auto x = p.state.copyState().createXml()) x->writeTo(f.getResult().withFileExtension("roapreset")); });
        };
        load.onClick = [this] {
            chooser = std::make_unique<FileChooser>("Cargar preset", File::getSpecialLocation(File::userDocumentsDirectory), "*.roapreset");
            chooser->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectFiles, [this](const FileChooser& f) {
                if (auto x = parseXML(f.getResult())) if (x->hasTagName("STATE")) p.state.replaceState(ValueTree::fromXml(*x)); });
        };
        kb.setBounds(235, 858, 1168, 155); kb.setAvailableRange(36, 96); kb.setKeyWidth(1168.f / 36.f); kb.setLowestVisibleKey(48);
        for (auto* s : { &pitch, &mod }) { s->setSliderStyle(Slider::LinearVertical); s->setTextBoxStyle(Slider::NoTextBox, true, 0, 0); }
        pitch.setBounds(30, 865, 50, 100); pitch.setRange(0, 16383, 1); pitch.setValue(8192);
        pitch.onValueChange = [this] { p.wheel = (int) pitch.getValue(); }; pitch.onDragEnd = [this] { pitch.setValue(8192); };
        mod.setBounds(90, 865, 50, 100); mod.setRange(0, 127, 1); mod.setValue(p.modw); mod.onValueChange = [this] { p.modw = (int) mod.getValue(); };
        octave.setSliderStyle(Slider::IncDecButtons); octave.setTextBoxStyle(Slider::TextBoxLeft, true, 35, 30); octave.setRange(2, 7, 1);
        octave.onValueChange = [this] { const int o2 = (int) octave.getValue(); kb.setKeyPressBaseOctave(o2); kb.setLowestVisibleKey(jlimit(36, 60, (o2 - 1) * 12)); };
        octave.setValue(5); text("PITCH", 25, 965, 60); text("MOD", 85, 965, 60); octave.setBounds(150, 900, 80, 60); text("OCTAVE", 150, 965, 80);
        filter(); startTimerHz(30); setResizable(true, true); getConstrainer()->setFixedAspectRatio(1.5); setResizeLimits(768, 512, 1536, 1024); setSize(1152, 768);
    }
    ~Editor() override { setLookAndFeel(nullptr); }
    void mouseUp(const MouseEvent& e) override { if (e.eventComponent == &root) kb.grabKeyboardFocus(); }
    void resized() override { root.setTransform(AffineTransform::scale(getWidth() / 1536.f)); }
    void paint(Graphics& g) override {
        g.fillAll(Colour(0xff07040c)); g.addTransform(AffineTransform::scale(getWidth() / 1536.f));
        g.drawImageAt(bg, 297, 0);
        g.setColour(panel);
        for (auto r : { Rectangle<int>(15,106,278,728), {314,606,291,230}, {625,606,270,230}, {914,606,280,230}, {1212,606,306,230} }) {
            g.setColour(panel); g.fillRoundedRectangle(r.toFloat(), 12); g.setColour(purple.withAlpha(.6f)); g.drawRoundedRectangle(r.toFloat(), 12, 1.5f);
        }
        g.setColour(Colours::white); g.setFont(Font(FontOptions(48.f, Font::bold | Font::italic))); g.drawText("RoaBeats", 20, 18, 270, 60, Justification::centred);
        g.setFont(18.f); g.drawText("PRESETS", 30, 115, 200, 24, Justification::centredLeft);
        g.setColour(purple);
        for (int i = 0; i < 40; ++i) { const float h = 4 + bars[i] * 150; g.fillRoundedRectangle(1228.f + i * 7, 710 - h / 2, 3, h, 1.5f); }
        g.setFont(24.f); g.drawText("Create - Produce - Vibe", 1212, 795, 306, 30, Justification::centred);
    }
    void timerCallback() override {
        for (int i = 0; i < 39; ++i) bars[i] = bars[i + 1];
        bars[39] = jmin(1.f, p.level.load());
        const int i = (int) p.get("preset"); name.setButtonText(presets[(size_t) i].name);
        int row = -1; for (int k = 0; k < (int) shown.size(); ++k) if (shown[(size_t) k] == i) row = k;
        if (row != preModel.selected) { preModel.selected = row; preList.repaint(); }
        repaint();
    }
};
AudioProcessorEditor* Plugin::createEditor() { return new Editor(*this); }
AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new Plugin(); }
