#include <juce_audio_utils/juce_audio_utils.h>

using APVTS = juce::AudioProcessorValueTreeState;
enum Mode { bass, electric, acoustic };

struct AnyNote : juce::SynthesiserSound {
    bool appliesToNote (int) override { return true; }
    bool appliesToChannel (int) override { return true; }
};

// One plucked string (Karplus-Strong)
struct StringVoice : juce::SynthesiserVoice {
    APVTS& p;
    std::vector<float> buf;
    int w = 0;
    float delay = 100, damp = 0.5f, gain = 0.99f, last = 0, level = 0;
    double freq = 110;
    juce::Random rng;

    StringVoice (APVTS& s) : p (s) {}
    float get (const char* id) const { return p.getRawParameterValue (id)->load(); }
    bool canPlaySound (juce::SynthesiserSound*) override { return true; }
    float gainFor (double seconds) const { return (float) std::pow (0.001, 1.0 / (freq * seconds)); }

    void startNote (int note, float velocity, juce::SynthesiserSound*, int) override
    {
        const int mode = (int) get ("mode");
        const float tone = get ("tone"), mute = get ("mute");
        freq = juce::MidiMessage::getMidiNoteInHertz (note);
        const double period = getSampleRate() / freq;

        const float baseDamp = mode == bass ? 0.55f : mode == electric ? 0.30f : 0.20f;
        damp = juce::jlimit (0.02f, 0.9f, baseDamp + (0.5f - tone) * 0.5f + mute * 0.3f);
        delay = juce::jmax (2.0f, (float) period - damp / (1.0f - damp)); // keeps tuning
        gain = gainFor (get ("sustain") * (1.0f - 0.92f * mute));

        // The pluck: filtered noise, combed according to pick position
        const int n = juce::jmax (2, (int) std::ceil (delay));
        const int offset = juce::jmax (1, (int) (n * get ("pick")));
        std::vector<float> noise ((size_t) n);
        float lp = 0, mean = 0;
        const float bright = 0.15f + 0.8f * tone * (0.4f + 0.6f * velocity);
        for (auto& x : noise) { lp += bright * (rng.nextFloat() * 2 - 1 - lp); x = lp; }

        std::fill (buf.begin(), buf.end(), 0.0f);
        for (int i = 0; i < n; ++i) {
            buf[(size_t) i] = velocity * 0.5f * (noise[(size_t) i] - noise[(size_t) ((i + n - offset) % n)]);
            mean += buf[(size_t) i] / n;
        }
        for (int i = 0; i < n; ++i) buf[(size_t) i] -= mean;

        w = n; last = 0; level = 1;
    }

    void stopNote (float, bool tail) override
    {
        if (tail) gain = juce::jmin (gain, gainFor (0.15));
        else clearCurrentNote();
    }
    void pitchWheelMoved (int) override {}
    void controllerMoved (int, int) override {}

    void renderNextBlock (juce::AudioBuffer<float>& out, int start, int num) override
    {
        if (! isVoiceActive()) return;
        const int size = (int) buf.size();
        auto* d = out.getWritePointer (0);

        for (int i = start; i < start + num; ++i) {
            float r = (float) w - delay;
            if (r < 0) r += (float) size;
            const int a = (int) r;
            const float frac = r - (float) a;
            const float x = buf[(size_t) (a % size)] * (1 - frac) + buf[(size_t) ((a + 1) % size)] * frac;

            last = x * (1 - damp) + last * damp;
            buf[(size_t) w] = last * gain;
            w = (w + 1) % size;

            d[i] += x;
            level = juce::jmax (std::abs (x), level * 0.999f);
        }
        if (level < 0.0001f) clearCurrentNote();
    }
};

struct StringBox : juce::AudioProcessor {
    APVTS params { *this, nullptr, "state", layout() };
    juce::Synthesiser synth;
    juce::IIRFilter body1, body2;

    StringBox() : AudioProcessor (BusesProperties().withOutput ("Out", juce::AudioChannelSet::stereo(), true))
    {
        synth.addSound (new AnyNote());
        for (int i = 0; i < 12; ++i) synth.addVoice (new StringVoice (params));
    }

    static APVTS::ParameterLayout layout()
    {
        APVTS::ParameterLayout l;
        l.add (std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { "mode", 1 }, "Instrument",
               juce::StringArray { "Bass", "Electric", "Acoustic" }, 0));
        auto knob = [&l] (const char* id, const char* name, float lo, float hi, float def) {
            l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, 1 }, name, lo, hi, def));
        };
        knob ("tone", "Tone", 0, 1, 0.5f);
        knob ("sustain", "Sustain (s)", 0.5f, 10, 4);
        knob ("pick", "Pick position", 0.05f, 0.5f, 0.18f);
        knob ("mute", "Palm mute", 0, 1, 0);
        knob ("drive", "Drive (electric)", 0, 1, 0.2f);
        knob ("body", "Body (acoustic)", 0, 1, 0.5f);
        knob ("volume", "Volume", 0, 1, 0.7f);
        return l;
    }

    void prepareToPlay (double sr, int) override
    {
        synth.setCurrentPlaybackSampleRate (sr);
        for (int i = 0; i < synth.getNumVoices(); ++i) // room down to 8 Hz
            static_cast<StringVoice*> (synth.getVoice (i))->buf.assign ((size_t) (sr / 8) + 8, 0.0f);
        body1.setCoefficients (juce::IIRCoefficients::makeBandPass (sr, 105, 4));
        body2.setCoefficients (juce::IIRCoefficients::makeBandPass (sr, 220, 3));
        body1.reset(); body2.reset();
    }

    void processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer& midi) override
    {
        juce::ScopedNoDenormals noDenormals;
        audio.clear();
        synth.renderNextBlock (audio, midi, 0, audio.getNumSamples());

        auto value = [this] (const char* id) { return params.getRawParameterValue (id)->load(); };
        const int mode = (int) value ("mode");
        const float drive = 1 + 15 * value ("drive"), body = value ("body"), volume = value ("volume");
        auto* d = audio.getWritePointer (0);

        for (int i = 0; i < audio.getNumSamples(); ++i) {
            float x = d[i];
            if (mode == electric) x = std::tanh (x * drive) / std::sqrt (drive);
            if (mode == acoustic) x += body * 1.5f * (body1.processSingleSampleRaw (x) + body2.processSingleSampleRaw (x));
            d[i] = std::tanh (x * volume); // safety soft clip
        }
        for (int c = 1; c < audio.getNumChannels(); ++c) audio.copyFrom (c, 0, audio, 0, 0, audio.getNumSamples());
    }

    void releaseResources() override {}
    juce::AudioProcessorEditor* createEditor() override { return new juce::GenericAudioProcessorEditor (*this); }
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "StringBox"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 2; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& data) override
    {
        if (auto xml = params.copyState().createXml()) copyXmlToBinary (*xml, data);
    }
    void setStateInformation (const void* data, int size) override
    {
        if (auto xml = getXmlFromBinary (data, size)) params.replaceState (juce::ValueTree::fromXml (*xml));
    }
};

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new StringBox(); }
