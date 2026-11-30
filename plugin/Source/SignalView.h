#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "ChainView.h"
#include "PluginProcessor.h"

#include <mutex>

// Shows what every block does to a test signal: its own copy of the amp plays the signal (on a background
// thread, never through the sound you hear) and records the output of each block. One strip per block in
// signal order, as a waveform (time) or as a spectrum (frequency). For sag blocks the strip is the headroom,
// for a gate with apply_after its gain.
class SignalView final : public juce::Component, private juce::AsyncUpdater
{
public:
    explicit SignalView (CustomAmpProcessor& p);
    ~SignalView() override;

    // The preset to show (the editor's copy, and the same as text). Plays the test signal through it again.
    void setPreset (const juce::var& preset, const juce::String& text);
    void setSelection (const Selection& s);
    std::function<void (const Selection&)> onSelect;

    enum class Signal { sine, pluck, chord, loudSoft, playing, sweep };
    void setSignal (Signal s, double freq, double peakV);  // also used by the test program
    void setFrequencyView (bool frequency);
    void setCurveView (bool curve);  // each block's output against its input
    void setResponseView (bool response);  // each block's frequency response (plays the sweep)
    void setTimeSpanMs (int ms);

    // One recorded signal: the input, or the output of one block.
    struct Trace
    {
        juce::String name, summary;
        Selection target;  // nothing for the input
        int indent = 0;
        bool isUnit = false;  // headroom or gain (0 to 1), not volts
        double unitVolts = 0.0;  // a power supply strip: the volts that 1 stands for (plate_v)
        double rate = 48000.0;
        std::vector<float> samples;
        std::vector<float> inputs;  // the block's input at the same moments (empty for the input, sag, gate, supply, room)
        float peak = 0.0f;
        std::vector<float> spectrumDb;  // dB of a sine's peak volts, per FFT bin
        double binHz = 1.0;
        // The response view (the sweep): dB on the response grid, from this block's input to its output ("alone"),
        // and from the amp's input to here. Real gains (a 12AX7 stage: about +35 dB); empty where there is none.
        std::vector<float> responseDb, upToHereDb;
        juce::String responseSummary;
    };

    // The response grid: responsePoints frequencies from 20 Hz to 20 kHz, evenly spaced on a log scale.
    static constexpr int responsePoints = 400;
    static double responseHz (int i);
    static double responseAt (const std::vector<float>& db, double hz);  // between grid points: the nearer one

    const std::vector<Trace>& getTraces() const { return traces; }

    // A/B: "Keep as A" keeps every strip as it is now; each strip then draws its A behind the new signal, on the same
    // scale, until it is switched off. A strip's A is the kept strip of the same block (its name without the number,
    // and the how-many-th of that name), so adding a block elsewhere does not mix them up.
    void keepAsA (bool keep);
    const Trace* heldFor (const Trace& t) const;
    juce::String getProblem() const { return problem; }
    bool isWaiting() const;  // a run is still going (for the test program)

    void resized() override;
    void paint (juce::Graphics&) override;
    void visibilityChanged() override;

private:
    struct Request
    {
        juce::String text;  // parsed again on the runner thread: the editor's juce::var is not safe to share
        amp::Engine::Options options;
        Signal signal = Signal::sine;
        double freq = 110.0, peakV = 0.5, spanSeconds = 0.02;
        std::vector<double> playing;
        int generation = 0;
    };

    struct Result
    {
        int generation = 0;
        juce::String text, problem;
        std::vector<Trace> traces;
    };

    class Runner final : public juce::Thread
    {
    public:
        explicit Runner (SignalView& v) : juce::Thread ("Custom Amp signal view"), owner (v) {}
        void request (Request r);
        void run() override;

    private:
        SignalView& owner;
        std::mutex lock;
        std::optional<Request> next;
        juce::WaitableEvent wakeUp;
    };

    class Strip;
    class Strips;

    static Result compute (const Request& r);
    void requestRun();
    void handleAsyncUpdate() override;
    void rebuildStrips();
    void signalChanged();

    CustomAmpProcessor& processor;
    juce::var preset;
    juce::String presetText;
    Selection selection;

    juce::ComboBox signalBox, spanBox;
    juce::TextButton timeButton { "Time" }, frequencyButton { "Frequency" }, curveButton { "Curve" }, responseButton { "Response" },
                     keepButton { "Keep as A" };
    juce::Slider freqSlider, levelSlider;
    juce::Label freqLabel, levelLabel, infoLabel;
    juce::Viewport viewport;
    std::unique_ptr<Strips> strips;

    bool frequencyView = false, curveView = false, responseView = false, dirty = false;
    int generation = 0, shownGeneration = 0;
    std::vector<Trace> traces, held;
    juce::String problem;

    std::mutex resultLock;
    std::optional<Result> result;
    Runner runner { *this };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SignalView)
};
