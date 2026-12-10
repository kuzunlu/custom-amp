// Runs the C++ engine without a DAW: the theory checks, the reference recordings, CPU time, test audio.
//
//   EngineTest check [repo folder]    theory checks, settings.json against the blocks, every preset against its
//                                     reference recording in tests/reference (fails when the sound changed)
//   EngineTest record [repo folder]   records the references again (only after a change MEANT to change the sound)
//   EngineTest render <preset.json> <in.wav> <out.wav> [factorLog2] [blockSize]
//                                     the whole plugin engine; prints the CPU time
//   EngineTest make-audio [repo folder]
//                                     audio/test_di.wav (a 10 s fake guitar riff) and audio/fake_4x12.wav (a fake cab)
//
// The checks compare the engine with theory and with published data. Until 2026-11-24 a Python prototype was a
// second, independent copy of all this math (the engine matched it to -131 dB or better); these checks replace it.

#include "../Source/dsp/Engine.h"
#include "../Source/dsp/Body.h"
#include "../Source/dsp/Reed.h"
#include "../Source/dsp/Bow.h"
#include "../Source/dsp/Mouth.h"
#include "../Source/dsp/Strings.h"

#include <numeric>
#include <juce_audio_formats/juce_audio_formats.h>

#include <array>
#include <complex>
#include <iostream>
#include <set>

namespace
{
int failures = 0;

void check (bool ok, const juce::String& what)
{
    std::cout << (ok ? "  ok    " : "  FAIL  ") << what << "\n";

    if (! ok)
        ++failures;
}

const double pi = juce::MathConstants<double>::pi;

juce::var loadJson (const juce::File& file)
{
    juce::var v;
    auto result = juce::JSON::parse (file.loadFileAsString(), v);

    if (result.failed())
        throw amp::PresetError (file.getFileName() + ": " + result.getErrorMessage());

    return v;
}

std::vector<double> sine (double freq, double amplitude, double seconds, double rate)
{
    std::vector<double> x ((size_t) (seconds * rate));

    for (size_t i = 0; i < x.size(); ++i)
        x[i] = amplitude * std::sin (2 * pi * freq * (double) i / rate);

    return x;
}

// The amplitude of one frequency in the second half of y (the tests use whole numbers of cycles there).
double tone (const std::vector<double>& y, double freq, double rate)
{
    std::complex<double> sum;
    const size_t from = y.size() / 2;

    for (size_t i = from; i < y.size(); ++i)
        sum += y[i] * std::polar (1.0, -2 * pi * freq * (double) i / rate);

    return 2 * std::abs (sum) / (double) (y.size() - from);
}

// Harmonic k of the note, in % of the note.
double harmonicPercent (const std::vector<double>& y, double freq, int k, double rate)
{
    return 100 * tone (y, freq * k, rate) / tone (y, freq, rate);
}

// Plays x through a chain of blocks at `rate` (no oversampling: the rate IS the amp's rate).
std::vector<double> runChain (const juce::var& chain, std::vector<double> x, double rate)
{
    auto* preset = new juce::DynamicObject();
    preset->setProperty ("chain", chain);
    amp::Amp a (juce::var (preset), rate, rate, juce::File(), juce::File ("C:/no/such/folder/ir.wav"));
    const int block = 4096;
    a.prepare (block, block);

    for (size_t i = 0; i < x.size(); i += (size_t) block)
    {
        const int n = (int) std::min ((size_t) block, x.size() - i);
        a.processCore (x.data() + i, n);
        a.processTail (x.data() + i, n);
    }

    return x;
}

std::vector<double> runJson (const juce::String& chainJson, const std::vector<double>& x, double rate)
{
    return runChain (juce::JSON::parse (chainJson), x, rate);
}

//==============================================================================
// The published closed form of the classic tone stack (Yeh and Smith 2006): ideal source, no load.
std::complex<double> yeh (double f, double t, double m, double l, double C1, double C2, double C3,
                          double R1, double R2, double R3, double R4)
{
    const double b1 = t*C1*R1 + m*C3*R3 + l*(C1*R2 + C2*R2) + (C1*R3 + C2*R3);
    const double b2 = (t*(C1*C2*R1*R4 + C1*C3*R1*R4) - m*m*(C1*C3*R3*R3 + C2*C3*R3*R3)
                       + m*(C1*C3*R1*R3 + C1*C3*R3*R3 + C2*C3*R3*R3)
                       + l*(C1*C2*R1*R2 + C1*C2*R2*R4 + C1*C3*R2*R4)
                       + l*m*(C1*C3*R2*R3 + C2*C3*R2*R3)
                       + (C1*C2*R1*R3 + C1*C2*R3*R4 + C1*C3*R3*R4));
    const double b3 = (l*m*(C1*C2*C3*R1*R2*R3 + C1*C2*C3*R2*R3*R4)
                       - m*m*(C1*C2*C3*R1*R3*R3 + C1*C2*C3*R3*R3*R4)
                       + m*(C1*C2*C3*R1*R3*R3 + C1*C2*C3*R3*R3*R4)
                       + t*C1*C2*C3*R1*R3*R4 - t*m*C1*C2*C3*R1*R3*R4
                       + t*l*C1*C2*C3*R1*R2*R4);
    const double a1 = (C1*R1 + C1*R3 + C2*R3 + C2*R4 + C3*R4) + m*C3*R3 + l*(C1*R2 + C2*R2);
    const double a2 = (m*(C1*C3*R1*R3 - C2*C3*R3*R4 + C1*C3*R3*R3 + C2*C3*R3*R3)
                       + l*m*(C1*C3*R2*R3 + C2*C3*R2*R3)
                       - m*m*(C1*C3*R3*R3 + C2*C3*R3*R3)
                       + l*(C1*C2*R2*R4 + C1*C2*R1*R2 + C1*C3*R2*R4 + C2*C3*R2*R4)
                       + (C1*C2*R1*R4 + C1*C3*R1*R4 + C1*C2*R3*R4 + C1*C2*R1*R3 + C1*C3*R3*R4 + C2*C3*R3*R4));
    const double a3 = (l*m*(C1*C2*C3*R1*R2*R3 + C1*C2*C3*R2*R3*R4)
                       - m*m*(C1*C2*C3*R1*R3*R3 + C1*C2*C3*R3*R3*R4)
                       + m*(C1*C2*C3*R3*R3*R4 + C1*C2*C3*R1*R3*R3 - C1*C2*C3*R1*R3*R4)
                       + l*C1*C2*C3*R1*R2*R4 + C1*C2*C3*R1*R3*R4);
    const std::complex<double> s (0.0, 2 * pi * f);
    return (b1*s + b2*s*s + b3*s*s*s) / (1.0 + a1*s + a2*s*s + a3*s*s*s);
}

void toneStackChecks()
{
    std::cout << "Tone stack: the block against the published formula (Yeh and Smith 2006)\n";
    struct Style { const char* name; double C1, C2, C3, R1, R2, R3, R4; };
    const Style styles[] { { "british", 470e-12, 22e-9, 22e-9, 220e3, 1e6, 25e3, 33e3 },
                           { "american", 250e-12, 20e-9, 20e-9, 250e3, 1e6, 25e3, 56e3 } };
    const double rate = 48000.0;

    // Its impulse response, read at each frequency. The digital filter is the bilinear transform of the circuit,
    // which moves frequency f to (rate / pi) tan (pi f / rate) exactly, so the formula is read there.
    std::vector<double> impulse (1 << 17, 0.0);
    impulse[0] = 1.0;
    std::vector<double> freqs;

    for (int i = 0; i < 60; ++i)
        freqs.push_back (20.0 * std::pow (1000.0, i / 59.0));

    for (auto& p : styles)
    {
        double worst = 0.0;

        for (auto knobs : std::initializer_list<std::array<int, 3>> { { 5, 5, 5 }, { 0, 0, 0 }, { 10, 10, 10 }, { 10, 0, 3 }, { 2, 8, 10 }, { 7, 1, 0 } })
        {
            const auto chain = juce::String ("[ { \"type\": \"tonestack\", \"style\": \"") + p.name + "\", \"treble\": " + juce::String (knobs[0])
                               + ", \"mid\": " + juce::String (knobs[1]) + ", \"bass\": " + juce::String (knobs[2])
                               + ", \"treble_taper\": \"linear\", \"mid_taper\": \"linear\", \"bass_taper\": \"linear\","
                                 " \"source_ohms\": 0.001, \"load_ohms\": 1e12 } ]";
            const auto h = runJson (chain, impulse, rate);
            const double t = knobs[0] / 10.0, m = knobs[1] / 10.0, l = knobs[2] / 10.0;
            // the block puts 1 ohm in a pot turned to an end; give the formula the same tiny value
            const double tEff = t > 0.5 ? 1 - std::max (p.R1 * (1 - t), 1.0) / p.R1 : std::max (p.R1 * t, 1.0) / p.R1;
            const double mEff = std::max (p.R3 * m, 1.0) / p.R3, lEff = std::max (p.R2 * l, 1.0) / p.R2;

            for (auto f : freqs)
            {
                std::complex<double> mine;

                for (size_t n = 0; n < h.size(); ++n)
                    mine += h[n] * std::polar (1.0, -2 * pi * f * (double) n / rate);

                const double analogF = rate / pi * std::tan (pi * f / rate);
                const auto theirs = yeh (analogF, tEff, mEff, lEff, p.C1, p.C2, p.C3, p.R1, p.R2, p.R3, p.R4);
                worst = std::max (worst, std::abs (20 * std::log10 (std::abs (mine) / std::abs (theirs))));
            }
        }

        check (worst < 0.001, juce::String (p.name) + ", 6 knob settings, 20 Hz to 20 kHz: within " + juce::String (worst, 5) + " dB");
    }
}

void triodeChecks()
{
    std::cout << "Triode against tube data (12AX7, 300 V, 100k, -1.5 V)\n";
    amp::TriodeInfo info;
    amp::makeTriodeCurve ("12AX7", 300, 100e3, -1.5, info);
    check (std::abs (info.plateV - 205) < 3 && std::abs (info.plateMa - 0.95) < 0.03 && std::abs (info.gain - 61) < 1.5,
           "operating point: plate " + juce::String (info.plateV, 1) + " V, " + juce::String (info.plateMa, 3) + " mA, gain "
               + juce::String (info.gain, 1) + " (tube data: about 190-205 V, gain about 60)");

    const double rate = 384000.0;
    const auto y = runJson (R"([ { "type": "gain", "curve": "triode" } ])", sine (220, 0.5, 1.0, rate), rate);
    const double h2 = harmonicPercent (y, 220, 2, rate), h3 = harmonicPercent (y, 220, 3, rate);
    check (std::abs (h2 - 2.64) < 0.05 && std::abs (h3 - 0.126) < 0.02,
           "at 0.5 V: 2nd harmonic " + juce::String (h2, 2) + "%, 3rd " + juce::String (h3, 3) + "% (2.64% / 0.126% before, in the Python version too)");
    const auto cold = runJson (R"([ { "type": "gain", "curve": "triode", "bias_v": -2.5 } ])", sine (220, 2.0, 1.0, rate), rate);
    const double coldH2 = harmonicPercent (cold, 220, 2, rate);
    check (std::abs (coldH2 - 24) < 4, "cold bias -2.5 V at 2 V: 2nd harmonic " + juce::String (coldH2, 1) + "% (about 24%)");
}

// A cathode resistor (self bias), with and without its bypass capacitor.
void cathodeChecks()
{
    std::cout << "Triode with a cathode resistor (against a hand-traced 100 W rectifier head's DC voltages)\n";
    struct Stage { const char* name; double supply, plate, cathode, wantPlate, wantCathode; bool bypassed; };
    const Stage stages[] { { "V1A", 402, 220e3, 1.8e3, 200, 1.6, true }, { "V2A", 406, 100e3, 1.8e3, 280, 2.0, true },
                           { "V2B (cold clipper)", 406, 100e3, 39e3, 384, 5.0, false }, { "V3A", 422, 220e3, 1.8e3, 213, 1.6, true } };

    for (auto& s : stages)
    {
        amp::TriodeInfo info, other;
        amp::makeTriodeCurve ("12AX7", s.supply, s.plate, -1.5, info, s.cathode, s.bypassed);
        amp::makeTriodeCurve ("12AX7", s.supply, s.plate, -1.5, other, s.cathode, ! s.bypassed);
        std::cout << "  " << s.name << ": plate " << juce::String (info.plateV, 1) << " V, cathode " << juce::String (info.cathodeV, 2)
                  << " V, gain " << juce::String (info.gain, 1) << " (unbypassed " << juce::String (info.lowGain, 1) << "), grid current from "
                  << juce::String (info.top, 2) << " V (schematic " << s.wantPlate << " / " << s.wantCathode << ")\n";
        check (std::abs (info.plateV - other.plateV) < 1e-6 && std::abs (info.cathodeV - other.cathodeV) < 1e-9,
               juce::String (s.name) + ": the same working point with and without the bypass capacitor");
    }

    // Small signal through a bypassed stage against A (s) = A_hi (1 + s Rk C) / (1 + F + s Rk C), F = A_hi / A_lo - 1.
    const double rate = 96000.0;
    amp::TriodeInfo info;
    amp::makeTriodeCurve ("12AX7", 402, 220e3, -1.5, info, 1.8e3, true);
    const double f = info.gain / info.lowGain - 1, tau = 1.8e3 * 1e-6;
    double worst = 0.0;
    juce::String line;

    for (double hz : { 5.0, 20.0, 50.0, 88.0, 145.0, 300.0, 1000.0, 5000.0 })
    {
        const auto y = runJson (R"([ { "type": "gain", "curve": "triode", "plate_volts": true, "coupling_nf": 0, "plate_v": 402,
                                       "plate_ohms": 220000, "cathode_ohms": 1800, "cathode_uf": 1 } ])", sine (hz, 1e-3, 2.0, rate), rate);
        const std::complex<double> s (0, 2 * pi * hz * tau);
        const double want = 20 * std::log10 (info.gain * std::abs ((1.0 + s) / (1.0 + f + s)));
        const double got = 20 * std::log10 (tone (y, hz, rate) / 1e-3);
        worst = std::max (worst, std::abs (got - want));
        line << " " << juce::String (got, 2);
    }

    check (worst < 0.02, "1.8k + 1 uF (V1A), small signal, 5 Hz to 5 kHz:" + line + " dB, theory within " + juce::String (worst, 4) + " dB");
}

// Stages solved as circuits: grid current through the source resistance, a cathode follower, a long-tailed pair.
void circuitStageChecks()
{
    std::cout << "Stages as circuits (grid current, cathode follower, long-tailed pair)\n";
    amp::TriodeSpec pair;
    pair.plateV = 422;
    pair.plateOhms = 82e3;
    pair.otherPlateOhms = 90e3;
    pair.tailOhms = 470;
    pair.tailRestOhms = 14.7e3;
    pair.tapOhms = 4.7e3;
    pair.sourceOhms = 38e3;
    amp::TriodeInfo info;
    amp::makeTriodeCurve (pair, info);
    check (std::abs (info.plateV - 280) < 10 && std::abs (info.cathodeV - 48) < 2,
           "long-tailed pair (82k / 90k from 422 V, 470 + 14.7k): plate " + juce::String (info.plateV, 1) + " V, tail " + juce::String (info.cathodeV, 2)
               + " V, gain " + juce::String (info.gain, 1) + " per side (the traced schematic: 280 V, 48 V; its own circuit model 286 / 48.7)");

    amp::TriodeSpec v3a;
    v3a.plateV = 422;
    v3a.plateOhms = 220e3;
    v3a.cathodeOhms = 1800;
    v3a.bypassed = true;
    v3a.followerOhms = 100e3;
    amp::makeTriodeCurve (v3a, info);
    check (std::abs (info.followerV - 216) < 10, "V3A into a cathode follower (100k): its cathode at " + juce::String (info.followerV, 1)
                                                     + " V (schematic 216, the trace's model 220), plate " + juce::String (info.plateV, 1) + " V");

    // A pair against one triode with the same gain and a similar working point: the pair's two halves cancel most of
    // the even harmonics.
    const double rate = 96000.0;
    const auto h2 = [rate] (const juce::String& stage, double volts)
    {
        const auto y = runJson ("[ " + stage + " ]", sine (1000, volts, 0.5, rate), rate);
        return harmonicPercent (y, 1000, 2, rate);
    };
    const juce::String pairJson = R"({ "type": "gain", "curve": "triode", "plate_v": 422, "plate_ohms": 82000, "other_plate_ohms": 90000,
                                       "tail_ohms": 470, "tail_rest_ohms": 14700, "tap_ohms": 4700, "coupling_nf": 0 })";
    const juce::String oneJson = R"({ "type": "gain", "curve": "triode", "plate_v": 422, "plate_ohms": 86000, "bias_v": -1.55, "coupling_nf": 0 })";
    const double pairH2 = h2 (pairJson, 1.0), oneH2 = h2 (oneJson, 1.0);
    check (pairH2 < oneH2 / 10, "1 V at 1 kHz: 2nd harmonic of the pair " + juce::String (pairH2, 3) + "%, of one triode " + juce::String (oneH2, 3) + "%");

    // Grid current through a 470k source: 20 V past the top, the grid itself rises only a fraction of a volt.
    amp::TriodeSpec one;
    one.sourceOhms = 470e3;
    const auto c = amp::makeTriodeCurve (one, info);
    const double atTop = c (info.top), past = c (info.top + 20);
    const auto plain = amp::makeTriodeCurve ("12AX7", 300, 100e3, -1.5, info);
    std::cout << "  12AX7 at -1.5 V driven through 470k: 20 V past the top adds " << juce::String (100 * (past / atTop - 1), 1)
              << "% to the output (the simple 2% rule: " << juce::String (100 * (plain (info.top + 20) / plain (info.top) - 1), 1) << "%)\n";
}

// The parts added for the 60s British EL84 amp: its treble and bass circuit, the Cut control, cathode bias.
void voxPartsChecks()
{
    std::cout << "The vox tone circuit, Cut, cathode-biased power tubes\n";
    const double rate = 96000.0;
    const auto at = [rate] (const juce::String& block, double hz)
    {
        return 20 * std::log10 (tone (runJson ("[ " + block + " ]", sine (hz, 1.0, 0.5, rate), rate), hz, rate));
    };
    const auto vox = [] (int treble, int bass)
    {
        return R"({ "type": "tonestack", "style": "vox", "source_ohms": 500, "load_ohms": 440000, "treble": )" + juce::String (treble)
               + ", \"bass\": " + juce::String (bass) + " }";
    };
    const double bassUp = at (vox (5, 10), 100) - at (vox (5, 0), 100), trebleUp = at (vox (10, 5), 5000) - at (vox (0, 5), 5000);
    check (bassUp > 3 && trebleUp > 3, "vox: bass 0 -> 10 at 100 Hz " + juce::String (bassUp, 1) + " dB, treble 0 -> 10 at 5 kHz "
                                           + juce::String (trebleUp, 1) + " dB");
    const auto cut = [] (int c) { return R"({ "type": "tonestack", "style": "vox_cut", "source_ohms": 45000, "load_ohms": 220000, "cut": )" + juce::String (c) + " }"; };
    const double cutHigh = at (cut (10), 5000) - at (cut (0), 5000), cutLow = at (cut (10), 200) - at (cut (0), 200);
    check (cutHigh < -6 && std::abs (cutLow) < 1, "Cut 0 -> 10: " + juce::String (cutHigh, 1) + " dB at 5 kHz, " + juce::String (cutLow, 2) + " dB at 200 Hz");

    // Cathode bias: four EL84 on 47 ohm settle where Vk = 47 ohm x their current at a bias of -Vk.
    auto* preset = new juce::DynamicObject();
    preset->setProperty ("chain", juce::JSON::parse (R"([ { "type": "power", "id": "pa", "tube": "EL84", "plate_v": 320, "cathode_ohms": 47,
                                                         "cathode_uf": 250, "raa_ohms": 4000, "pairs": 2, "coupling_nf": 0 } ])"));
    amp::Amp a (juce::var (preset), rate, rate, juce::File(), juce::File ("C:/no/such/folder/ir.wav"));
    const auto line = a.core[0]->describe();
    const double vk = line.fromFirstOccurrenceOf ("cathode ", false, false).getDoubleValue();
    const double current = 4 * amp::pentodeCurrent ("EL84", -vk, 320 - vk, 320 - vk);
    check (std::abs (vk - 47 * current) < 0.03, "4x EL84 on 47 ohm at 320 V: the cathode at " + juce::String (vk, 2) + " V = 47 ohm x "
                                                    + juce::String (1000 * current, 1) + " mA (the 1971 drawing: 10 V; screen current left out)");

    // Breathing: a small 1 kHz tone, then 0.3 s loud, then small again: right after, the gain is lower (the capacitor has
    // charged, the bias is colder); it comes back with about Rk C (47 ohm x 250 uF = 12 ms, slower with the tubes' feedback).
    std::vector<double> x ((size_t) (1.2 * rate));

    for (size_t i = 0; i < x.size(); ++i)
    {
        const double t = (double) i / rate;
        x[i] = (t > 0.3 && t < 0.6 ? 9.0 : 0.5) * std::sin (2 * pi * 1000 * t);
    }

    const auto y = runJson (R"([ { "type": "power", "tube": "EL84", "plate_v": 320, "cathode_ohms": 47, "cathode_uf": 250, "raa_ohms": 4000,
                                    "pairs": 2, "coupling_nf": 0 } ])", x, rate);
    const auto level = [&y, rate] (double from)
    {
        std::complex<double> sum;
        const size_t a = (size_t) (from * rate), n = (size_t) (0.005 * rate);

        for (size_t i = a; i < a + n; ++i)
            sum += y[i] * std::polar (1.0, -2 * pi * 1000 * (double) i / rate);

        return 20 * std::log10 (2 * std::abs (sum) / (double) n);
    };
    const double before = level (0.25), right = level (0.601), later = level (1.1);
    check (right < before - 0.2 && std::abs (later - before) < 0.1,
           "after 0.3 s loud the small tone is " + juce::String (right - before, 2) + " dB (colder bias), 0.5 s later "
               + juce::String (later - before, 3) + " dB (back)");
}

// The parts added for the rectifier-style preset: invert, the modern tone stack, the bright gain pot.
void rectifierPartsChecks()
{
    std::cout << "Invert, the modern tone stack and the bright gain pot\n";
    const double rate = 96000.0;
    const auto x = sine (220, 0.8, 0.2, rate);
    const auto up = runJson (R"([ { "type": "gain", "curve": "triode", "plate_volts": true } ])", x, rate);
    const auto down = runJson (R"([ { "type": "gain", "curve": "triode", "plate_volts": true, "invert": true } ])", x, rate);
    double most = 0.0;

    for (size_t i = 0; i < up.size(); ++i)
        most = std::max (most, std::abs (up[i] + down[i]));

    check (most == 0.0, "an inverted triode stage is exactly the upright one upside down");
    juce::String why;

    try { runJson (R"([ { "type": "feedback", "chain": [ { "type": "gain", "invert": true } ] } ])", x, rate); }
    catch (const std::exception& e) { why = e.what(); }

    check (why.contains ("can not invert"), "an inverting stage is refused inside a feedback loop");

    // The modern stack with its presence branch cut off (R5 = 1e15 ohm) is the american circuit with the same parts.
    std::vector<double> click (8192, 0.0);
    click[0] = 1.0;
    const auto cut = runJson (R"([ { "type": "tonestack", "style": "modern", "parts": { "R5": 1e15 } } ])", click, rate);
    const auto plain = runJson (R"([ { "type": "tonestack", "style": "american", "parts": { "C1": 680e-12, "R1": 220e3, "R4": 47e3 } } ])", click, rate);
    double diff = 0.0, peak = 0.0;

    for (size_t i = 0; i < cut.size(); ++i)
    {
        diff = std::max (diff, std::abs (cut[i] - plain[i]));
        peak = std::max (peak, std::abs (plain[i]));
    }

    check (diff / peak < 1e-6, "modern with its presence branch cut = the american circuit with 680p / 220k / 47k ("
                                   + juce::String (juce::roundToInt (20 * std::log10 (diff / peak + 1e-300))) + " dB apart)");

    const auto levelAt = [rate] (const juce::String& block, double hz)
    {
        return 20 * std::log10 (tone (runJson ("[ " + block + " ]", sine (hz, 1.0, 0.5, rate), rate), hz, rate));
    };
    juce::String presence;

    for (double hz : { 1000.0, 3000.0, 6000.0 })
        presence << " " << juce::String (levelAt (R"({ "type": "tonestack", "style": "modern", "presence": 10 })", hz)
                                         - levelAt (R"({ "type": "tonestack", "style": "modern", "presence": 0 })", hz), 1);

    std::cout << "  presence 10 against 0 at 1 / 3 / 6 kHz:" << presence << " dB\n";
    juce::String bright;
    double last = 1e9;
    bool falls = true;

    for (int volume : { 2, 4, 6, 8, 10 })
    {
        const auto block = R"({ "type": "tonestack", "style": "bright_gain", "source_ohms": 58000, "load_ohms": 1e9, "volume": )" + juce::String (volume) + " }";
        const double low = levelAt (block, 100), boost = levelAt (block, 2000) - low;
        bright << " " << volume << ": " << juce::String (low, 1) << " / " << (boost >= 0 ? "+" : "") << juce::String (boost, 1);
        falls = falls && boost < last;
        last = boost;
    }

    check (falls, "bright gain pot (level at 100 Hz / 2 kHz above it, dB):" + bright + ": the boost falls as the gain goes up");
}

void feedbackChecks()
{
    std::cout << "Feedback loop against its equation\n";
    const double rate = 192000.0;
    const auto loopGain = [rate] (const juce::String& amount, const juce::String& path, const juce::String& inner, double freq, double level)
    {
        const auto y = runJson ("[ { \"type\": \"feedback\", \"amount\": " + amount + ", \"path\": " + path + ", \"chain\": " + inner + " } ]",
                                 sine (freq, level, 0.5, rate), rate);
        return tone (y, freq, rate) / level;
    };
    const juce::String ten = R"([ { "type": "eq", "level_db": 20 } ])";  // a clean 10x gain

    for (double f : { 200.0, 1000.0, 5000.0 })
    {
        const double g = loopGain ("0.1", "[]", ten, f, 0.01);
        check (std::abs (g - 5.0) < 0.005, "gain 10, amount 0.1 at " + juce::String (f, 0) + " Hz: " + juce::String (g, 4) + " (theory 10 / (1 + 10 x 0.1) = 5)");
    }

    const auto shelf = amp::Biquad::make ("highshelf", 3000, rate, 0.707, -12, rate);

    for (double f : { 200.0, 8000.0 })
    {
        const auto z = std::polar (1.0, 2 * pi * f / rate);
        const auto h = (shelf.b0 + shelf.b1 / z + shelf.b2 / (z * z)) / (1.0 + shelf.a1 / z + shelf.a2 / (z * z));
        const double theory = std::abs (10.0 / (1.0 + 10.0 * 0.1 * h));
        const double g = loopGain ("0.1", R"([ { "kind": "highshelf", "freq": 3000, "gain_db": -12 } ])", ten, f, 0.01);
        check (std::abs (g - theory) < 0.01 * theory, "with a -12 dB shelf in the path at " + juce::String (f, 0) + " Hz: "
                                                          + juce::String (g, 3) + " (theory " + juce::String (theory, 3) + ")");
    }

    // Loop gain 63: a loop with a 1-sample delay would oscillate; the solver must not.
    const double strong = loopGain ("2.0", "[]", R"([ { "type": "gain", "drive_db": 30, "curve": "hard" } ])", 220, 0.1);
    const double strongTheory = std::pow (10.0, 30 / 20.0) / (1 + 2 * std::pow (10.0, 30 / 20.0));
    check (std::isfinite (strong) && std::abs (strong - strongTheory) < 0.01 * strongTheory,
           "loop gain 63 is stable: " + juce::String (strong, 4) + " (theory " + juce::String (strongTheory, 4) + ")");

    for (auto [amount, theory] : { std::pair { "-0.25", 4.0 }, std::pair { "-0.4", 10.0 } })
    {
        const double g = loopGain (amount, "[]", R"([ { "type": "eq", "level_db": 6.020599913279624 } ])", 1000, 0.01);
        check (std::abs (g - theory) < 0.002 * theory, juce::String ("positive feedback, gain 2, amount ") + amount + ": "
                                                           + juce::String (g, 4) + " (theory " + juce::String (theory, 1) + ")");
    }
}

void couplingChecks()
{
    std::cout << "Coupling capacitor: a 1st-order high-pass at 1 / (2 pi R C)\n";
    // 1 nF into 994718 ohm = a 160.00 Hz corner. A tiny signal keeps the hard curve straight (only the filter acts).
    const double rate = 96000.0, level = 0.001;
    const juce::String stage = R"([ { "type": "gain", "curve": "hard", "coupling_nf": 1, "grid_ohms": 994718.394 } ])";

    for (auto [f, theory] : { std::pair { 160.0, -3.0103 }, std::pair { 16.0, 20 * std::log10 (16 / std::sqrt (16.0 * 16 + 160.0 * 160)) } })
    {
        const double db = 20 * std::log10 (tone (runJson (stage, sine (f, level, 1.0, rate), rate), f, rate) / level);
        check (std::abs (db - theory) < 0.02, "at " + juce::String (f, 0) + " Hz: " + juce::String (db, 3) + " dB (theory "
                                                  + juce::String (theory, 3) + " dB; a 2nd-order filter would be -40 dB at 16 Hz)");
    }
}

void preampSupplyChecks()
{
    std::cout << "Preamp on the power supply: follows it through a 100 ms filter, and clips lower by that share\n";
    const double rate = 96000.0;
    const int block = 96;  // 1 ms
    auto* preset = new juce::DynamicObject();
    // v1 DC-coupled: a coupling capacitor would tilt the clipped wave, and its peak would no longer be the clip level.
    preset->setProperty ("chain", juce::JSON::parse (R"([ { "type": "gain", "id": "v1", "curve": "hard", "level_db": 32.0412, "coupling_nf": 0 },
        { "type": "power", "id": "pa", "tube": "EL34", "plate_v": 450, "bias_v": -45, "raa_ohms": 3400, "supply_ohms": 250,
          "supply_uf": 47, "preamp_targets": [ "v1" ], "preamp_filter_ms": 100 } ])"));
    amp::Amp a (juce::var (preset), rate, rate, juce::File(), juce::File ("C:/no/such/folder/ir.wav"));
    a.prepare (block, block);
    amp::Gain* v1 = nullptr;
    amp::Power* pa = nullptr;

    for (auto* b : amp::flatten (a.core))
    {
        v1 = v1 != nullptr ? v1 : dynamic_cast<amp::Gain*> (b);
        pa = pa != nullptr ? pa : dynamic_cast<amp::Power*> (b);
    }

    // 0.5 s of a loud 110 Hz note (v1 clips at +-1 x 40 = 40 V into the pair), then 0.6 s of silence.
    auto x = sine (110, 2.0, 1.1, rate);
    std::fill (x.begin() + (int) (0.5 * rate), x.end(), 0.0);
    std::vector<float> v1Out;
    v1->probe = &v1Out;
    std::vector<double> supply, preamp;  // at the end of every 1 ms

    for (size_t i = 0; i < x.size(); i += block)
    {
        a.processCore (x.data() + i, block);
        supply.push_back (pa->supplyRatio());
        preamp.push_back (pa->preampHeadroom);
    }

    // At the end of the loud part (5 time constants in) it equals the supply's average over the last 100 ms.
    double average = 0.0;

    for (int ms = 400; ms < 500; ++ms)
        average += supply[(size_t) ms] / 100;

    check (std::abs (preamp[499] - average) < 0.003 && preamp[499] < 0.97,
           "after 0.5 s loud: preamp supply " + juce::String (preamp[499], 4) + ", the main supply's average " + juce::String (average, 4));

    // v1 clips at +-h: its peak over the last 100 ms of the loud part is 40 V x its supply share.
    float peak = 0.0f;

    for (size_t i = (size_t) (0.4 * rate); i < (size_t) (0.5 * rate); ++i)
        peak = std::max (peak, std::abs (v1Out[i]));

    check (std::abs (peak / 40.0 - preamp[449]) < 0.01, "v1 clips lower by that share: peak " + juce::String (peak, 2) + " V = 40 V x "
                                                            + juce::String (peak / 40.0, 4));

    // After the supply is back (50 ms after the note: its own recovery is about 9 ms), the preamp's drop shrinks to
    // e^-1 in 100 ms.
    const double before = 1 - preamp[549], after = 1 - preamp[649], ratio = after / before;
    check (supply[549] > 0.999 && std::abs (ratio - std::exp (-1.0)) < 0.05 * std::exp (-1.0),
           "it recovers through the 100 ms filter: " + juce::String (ratio, 3) + " of its drop is left after 100 ms (theory e^-1 = 0.368)");
}

void biasShiftChecks()
{
    std::cout << "Bias shift recovers through the coupling capacitor: C x R\n";
    const double rate = 96000.0;

    for (auto [settings, theoryMs, what] : { std::tuple { R"("coupling_nf": 10, "grid_ohms": 1000000)", 10.0, "10 nF into 1 Mohm" },
                                            std::tuple { "", 22.0, "the default 22 nF into 1 Mohm" },
                                            std::tuple { R"("coupling_nf": 10, "shift_release_ms": 5)", 5.0, "shift_release_ms 5 (overrides C x R)" },
                                            std::tuple { R"("coupling_nf": 0)", 50.0, "DC-coupled (no capacitor: 50 ms)" } })
    {
        auto* preset = new juce::DynamicObject();
        const juce::String extra (settings);
        preset->setProperty ("chain", juce::JSON::parse (R"([ { "type": "gain", "curve": "hard", "bias_shift": 1)"
                                                         + (extra.isNotEmpty() ? ", " + extra : juce::String()) + " } ]"));
        amp::Amp a (juce::var (preset), rate, rate, juce::File(), juce::File ("C:/no/such/folder/ir.wav"));
        a.prepare (1, 1);
        amp::Gain* g = dynamic_cast<amp::Gain*> (amp::flatten (a.core)[0]);

        // A hard 0.2 s burst charges the capacitor; then silence: the shift must fall to e^-1 in one time constant.
        auto x = sine (220, 3.0, 0.6, rate);
        std::fill (x.begin() + (int) (0.2 * rate), x.end(), 0.0);
        std::vector<double> shift;

        for (size_t i = 0; i < x.size(); ++i)
        {
            a.processCore (x.data() + i, 1);
            shift.push_back (g->biasShift());
        }

        const size_t from = (size_t) (0.201 * rate), to = from + (size_t) (theoryMs * 0.001 * rate);  // 1 ms after the burst
        const double ratio = shift[to] / shift[from];
        check (shift[from] < -0.01 && std::abs (ratio - std::exp (-1.0)) < 0.002,
               juce::String (what) + ": after " + juce::String (theoryMs, 0) + " ms " + juce::String (ratio, 4) + " of the shift is left (theory e^-1 = 0.3679)");
    }
}

void transformerChecks()
{
    std::cout << "Output transformer: a 1st-order bass roll-off, and a core that saturates on loud low notes\n";
    const double rate = 96000.0;
    const auto pair = [rate] (double satHz, double freq, double level)
    {
        const auto chain = R"([ { "type": "power", "tube": "EL34", "plate_v": 450, "bias_v": -45, "raa_ohms": 3400, "coupling_nf": 0, "transformer_sat_hz": )"
                           + juce::String (satHz) + " } ]";
        return runJson (chain, sine (freq, level, 1.0, rate), rate);
    };
    const auto db = [] (double a, double b) { return 20 * std::log10 (a / b); };

    // A small signal (the pair is almost straight): 10 Hz against 1 kHz = the 10 Hz corner of a 1st-order high-pass.
    const double corner = db (tone (pair (0, 10, 1.0), 10, rate), tone (pair (0, 1000, 1.0), 1000, rate));
    check (std::abs (corner + 3.0103) < 0.02, "small signal at the 10 Hz corner: " + juce::String (corner, 3) + " dB (theory -3.010 dB)");

    // The pair below clipping (20 V), a core that saturates at 90 Hz: a 40 Hz note at that level fills it. A 400 Hz
    // note at the same level and a quiet 40 Hz note do not change; the loud 40 Hz note loses bass, gains odd harmonics.
    // (With the pair clipping hard as well, their 3rd harmonics partly cancel: 40 V at 40 Hz, core at 40 Hz: 7.9% -> 3.0%.
    // Clipping flattens the peaks, the core bends the wave a quarter cycle later, around the zero crossings.)
    const auto high = db (tone (pair (90, 400, 20.0), 400, rate), tone (pair (0, 400, 20.0), 400, rate));
    const auto quiet = db (tone (pair (90, 40, 2.0), 40, rate), tone (pair (0, 40, 2.0), 40, rate));
    const auto loudSat = pair (90, 40, 20.0), loud = pair (0, 40, 20.0);
    const auto low = db (tone (loudSat, 40, rate), tone (loud, 40, rate));
    const double third = harmonicPercent (loudSat, 40, 3, rate), thirdBefore = harmonicPercent (loud, 40, 3, rate);
    check (std::abs (high) < 0.05 && std::abs (quiet) < 0.1 && low < -0.5 && third > thirdBefore + 5,
           "core full at 40 Hz: 400 Hz " + juce::String (high, 3) + " dB, quiet 40 Hz " + juce::String (quiet, 3)
               + " dB, 40 Hz " + juce::String (low, 2) + " dB with its 3rd harmonic " + juce::String (thirdBefore, 1) + "% -> "
               + juce::String (third, 1) + "%");
}

void speakerChecks()
{
    std::cout << "Speaker load: the power tubes drive a speaker's impedance\n";
    const double rate = 192000.0;
    const auto pair = [rate] (const juce::String& speaker, double freq, double amount)
    {
        const juce::String power = R"({ "type": "power", "tube": "EL34", "plate_v": 450, "bias_v": -45, "raa_ohms": 3400, "coupling_nf": 0)"
                                   + (speaker.isNotEmpty() ? ", " + speaker : juce::String()) + " }";
        const auto chain = amount > 0 ? R"([ { "type": "feedback", "amount": )" + juce::String (amount) + R"(, "chain": [ )" + power + " ] } ]"
                                      : "[ " + power + " ]";
        return tone (runJson (chain, sine (freq, 1.0, 1.0, rate), rate), freq, rate);
    };
    const auto db = [] (double v) { return 20 * std::log10 (v); };

    // Small signal, no feedback: with the speaker against without = |z || k| / |1 || k| (k = 2 rp / raa).
    const double k = 2 * 15e3 / 3400, re = 0.8, w0 = 2 * pi * 100, q = 3, rm = 5 - re, le = re / (2 * pi * 1500);
    const auto theory = [&] (double f)
    {
        const std::complex<double> s (0.0, 2 * pi * f);
        const auto z = re + le * s + rm * (w0 / q) * s / (s * s + (w0 / q) * s + w0 * w0);
        return db (std::abs (z * (k + 1) / (k + z)));
    };
    const juce::String speaker = R"("speaker_hz": 100)";
    juce::String measured, expected;
    double worst = 0.0;

    for (double f : { 50.0, 100.0, 400.0, 1000.0, 5000.0 })
    {
        const double got = db (pair (speaker, f, 0) / pair ({}, f, 0));
        worst = std::max (worst, std::abs (got - theory (f)));
        measured << juce::String (got, 2) << " ";
        expected << juce::String (theory (f), 2) << " ";
    }

    check (worst < 0.05, "no feedback, small signal at 50 100 400 1000 5000 Hz: " + measured + "dB (theory " + expected.trim() + ")");

    // The coil's inductance with the eddy-current loss across it: z = Re + (Le s || Rle) + the cone, levelling off at 3.6.
    const double rle = 3.6 - re;
    const auto limited = [&] (double f)
    {
        const std::complex<double> s (0.0, 2 * pi * f);
        const auto z = re + le * s * rle / (rle + le * s) + rm * (w0 / q) * s / (s * s + (w0 / q) * s + w0 * w0);
        return db (std::abs (z * (k + 1) / (k + z)));
    };
    measured.clear();
    expected.clear();
    worst = 0.0;

    for (double f : { 100.0, 1000.0, 5000.0, 10000.0, 20000.0 })
    {
        const double got = db (pair (speaker + R"(, "speaker_top": 3.6)", f, 0) / pair ({}, f, 0));
        worst = std::max (worst, std::abs (got - limited (f)));
        measured << juce::String (got, 2) << " ";
        expected << juce::String (limited (f), 2) << " ";
    }

    check (worst < 0.05, "speaker_top 3.6, small signal at 100 1k 5k 10k 20k Hz: " + measured + "dB (theory " + expected.trim()
                             + "; without the limit 20 kHz is " + juce::String (theory (20000), 2) + ")");

    // With negative feedback (the speaker inside the loop, as in a real amp) the bump and the treble rise shrink.
    const auto bump = [&] (double amount, double f) { return db (pair (speaker, f, amount) / pair ({}, f, amount)) - db (pair (speaker, 1000, amount) / pair ({}, 1000, amount)); };
    const double open100 = bump (0, 100), loop100 = bump (1, 100), open5k = bump (0, 5000), loop5k = bump (1, 5000);
    check (loop100 > 0.5 && loop100 < open100 - 3 && loop5k < open5k - 3,
           "with feedback (amount 1) against 1 kHz: 100 Hz +" + juce::String (open100, 1) + " dB -> +" + juce::String (loop100, 1)
               + " dB, 5 kHz +" + juce::String (open5k, 1) + " -> +" + juce::String (loop5k, 1) + " dB");
}

void tremoloChecks()
{
    std::cout << "Bias tremolo: an oscillator on both power grids\n";
    const double rate = 96000.0;
    const auto pair = [rate] (const juce::String& extra, const std::vector<double>& x)
    {
        return runJson (R"([ { "type": "power", "tube": "EL34", "plate_v": 450, "bias_v": -45, "raa_ohms": 3400, "coupling_nf": 0, )"
                            R"("tremolo_hz": 4, "tremolo_v": 5)" + extra + " } ]", x, rate);
    };

    // A small 1 kHz tone: its level where the oscillator is highest (bias -40 V) against lowest (-50 V). Small signal: the
    // pair's gain is the two tubes' transconductance at that bias, so theory = gm (-40 V) / gm (-50 V).
    const auto y = pair ("", sine (1000, 1.0, 1.0, rate));
    const auto levelAt = [&y, rate] (double t)
    {
        const std::vector<double> part (y.begin() + (int) ((t - 0.0025) * rate), y.begin() + (int) ((t + 0.0025) * rate));
        return tone (part, 1000, rate);
    };
    const auto gm = [] (double grid) { return amp::pentodeCurrent ("EL34", grid + 0.01, 450, 450) - amp::pentodeCurrent ("EL34", grid - 0.01, 450, 450); };
    const double swing = 20 * std::log10 (levelAt (0.3125) / levelAt (0.4375)), theory = 20 * std::log10 (gm (-40) / gm (-50));

    // Silence in: a matched pair cancels the oscillator; 10% mismatch lets some through (the thump of real ones).
    const std::vector<double> silence ((size_t) rate, 0.0);
    const auto rms = [rate] (const std::vector<double>& v)
    {
        double sum = 0;

        for (size_t i = (size_t) (0.5 * rate); i < v.size(); ++i)
            sum += v[i] * v[i];

        return std::sqrt (sum / (double) (v.size() - (size_t) (0.5 * rate)));
    };
    const double matched = rms (pair ("", silence)), mismatched = rms (pair (R"(, "mismatch": 0.1)", silence));
    check (std::abs (swing - theory) < 0.3 && matched < 1e-9 && mismatched > 1e-3,
           "5 V at 4 Hz on an EL34 pair, a small 1 kHz tone: " + juce::String (swing, 2) + " dB between the hottest and coldest bias (theory "
               + juce::String (theory, 2) + "); silence in: a matched pair " + juce::String (matched, 12) + " V rms out, 10% mismatch "
               + juce::String (1000 * mismatched, 1) + " mV (the thump)");
}

// A slowly dying note (harmonics fall faster), like a plucked string: 0.3 V peak.
std::vector<double> dyingNote (double freq, double seconds, double rate)
{
    std::vector<double> x ((size_t) (seconds * rate), 0.0);
    double peak = 0.0;

    for (size_t i = 0; i < x.size(); ++i)
    {
        const double t = (double) i / rate;

        for (int k = 1; k <= 8; ++k)
            x[i] += std::sin (2 * pi * freq * k * t) / k * std::exp (-t * (0.6 + 0.4 * k));

        peak = std::max (peak, std::abs (x[i]));
    }

    for (auto& v : x)
        v *= 0.3 / peak;

    return x;
}

void roomChecks (const juce::File& root)
{
    std::cout << "Room (acoustic feedback)\n";
    const double rate = 48000.0;
    amp::BuildContext ctx;
    ctx.rate = ctx.checkRate = rate;

    // The pitch tracker finds the note.
    for (double f : { 82.41, 110.0, 329.63 })
    {
        amp::Room room (amp::Cfg (juce::JSON::parse ("{ \"type\": \"room\" }"), "room"), ctx);
        auto x = sine (f, 0.3, 0.5, rate);

        for (size_t i = 0; i < x.size(); i += (size_t) room.maxChunk())
        {
            const int n = (int) std::min ((size_t) room.maxChunk(), x.size() - i);
            room.addFeedback (x.data() + i, n);
            std::vector<double> silence ((size_t) n, 0.0);
            room.hear (silence.data(), n);
        }

        check (std::abs (room.noteHz() / f - 1) < 0.005, "the pitch tracker finds " + juce::String (f, 2) + " Hz: " + juce::String (room.noteHz(), 2) + " Hz");
    }

    // The sound reaches the string after distance / 343 m/s, pushing it by volume / distance.
    {
        amp::Room room (amp::Cfg (juce::JSON::parse (R"({ "type": "room", "distance_m": 0.686, "volume_db": -20 })"), "room"), ctx);
        std::vector<float> pushes;
        auto x = sine (110, 0.3, 1.0, rate);
        const size_t click = (size_t) (0.5 * rate);

        for (size_t i = 0; i < x.size(); i += (size_t) room.maxChunk())
        {
            const int n = (int) std::min ((size_t) room.maxChunk(), x.size() - i);

            if (i == click)
                room.probe = &pushes;  // from the click on

            room.addFeedback (x.data() + i, n);
            std::vector<double> out ((size_t) n, 0.0);

            if (i == click)
                out[0] = 1.0;  // a click leaves the speaker

            room.hear (out.data(), n);
        }

        size_t first = 0;

        while (first < pushes.size() && std::abs (pushes[first]) < 1e-9f)
            ++first;

        const double expected = 0.686 / 343.0 * rate;
        check (first < pushes.size() && (double) first == std::round (expected) && std::abs (pushes[first] - 0.1 / 0.686) < 1e-6,
               "a click reaches the string after " + juce::String ((int) first) + " samples (0.686 m / 343 m/s = " + juce::String (expected, 1)
                   + "), pushing it by " + juce::String (first < pushes.size() ? pushes[first] : 0.0f, 4) + " (-20 dB / 0.686 m = 0.1458)");
    }

    // The whole loop, the clean preset with a room at -20 dB: a dying note sustains, in tune, until it is muted.
    const auto render = [&root, rate] (bool withRoom, double sustain = 3.0)
    {
        auto preset = loadJson (root.getChildFile ("presets/clean.json"));
        preset.getDynamicObject()->removeProperty ("panel");

        if (withRoom)
            preset["chain"].getArray()->add (juce::JSON::parse (R"({ "type": "room", "distance_m": 0.5, "volume_db": -20, "sustain_s": )"
                                                                + juce::String (sustain) + " }"));

        amp::Engine::Options options;
        options.preset = preset;
        options.presetFolder = root.getChildFile ("presets");
        options.irOverride = juce::File ("C:/no/such/folder/ir.wav");
        options.sampleRate = rate;
        options.maxBlock = 256;
        amp::Engine engine (options);
        auto x = dyingNote (110, 5.5, rate);
        std::fill (x.begin() + (int) (4.0 * rate), x.end(), 0.0);  // a hand on the strings at 4 s

        for (size_t i = 0; i < x.size(); i += 256)
            engine.process (x.data() + i, (int) std::min ((size_t) 256, x.size() - i));

        return x;
    };
    const auto level = [rate] (const std::vector<double>& y, double from, double to)
    {
        double sum = 0.0;

        for (size_t i = (size_t) (from * rate); i < (size_t) (to * rate); ++i)
            sum += y[i] * y[i];

        return 10 * std::log10 (sum / ((to - from) * rate) + 1e-30);
    };
    const auto dry = render (false), wet = render (true);
    const double dryFall = level (dry, 3.4, 3.6) - level (dry, 0.9, 1.1), wetFall = level (wet, 3.4, 3.6) - level (wet, 0.9, 1.1);
    const double afterMute = level (wet, 4.3, 4.5) - level (wet, 3.4, 3.6);

    // Its pitch: the strongest frequency near the note while it sustains (0.01 Hz steps). The rest of the loop (amp,
    // cab, air) adds phase, so the loop settles a little beside the string's resonance peak. A string that rings longer
    // has a sharper resonance (half-power width (1 - g) f / pi, g = what it keeps per period), so it is pulled less.
    // (Measured: 3 s string +0.68 Hz, width 0.73; 10 s string +0.29 Hz, width 0.22: the pull is not bounded by the
    // width, which only holds while the loop's extra phase stays under 45 degrees.)
    const auto pitch = [rate] (const std::vector<double>& y)
    {
        std::vector<double> held (y.begin() + (int) (2.0 * rate), y.begin() + (int) (4.0 * rate));
        double best = 0.0, bestHz = 0.0;

        for (double f = 108.0; f <= 112.0; f += 0.01)
            if (const double a = tone (held, f, rate); a > best)
            {
                best = a;
                bestHz = f;
            }

        return bestHz;
    };
    const auto width = [rate] (double sustain) { return (1 - std::pow (10.0, -3.0 / (110.0 * sustain))) * 110.0 / pi; };
    const double pulled3 = pitch (wet) - 110.0, pulled10 = pitch (render (true, 10.0)) - 110.0;

    check (dryFall < -15 && std::abs (wetFall) < 3, "a dying note sustains: from 1 s to 3.5 s " + juce::String (dryFall, 1) + " dB without the room, "
                                                        + juce::String (wetFall, 1) + " dB with it");
    check (std::abs (pulled3) < 1.1 && std::abs (pulled10) < std::abs (pulled3),
           "the feedback stays near the note (under 1%), and a longer-ringing string is pulled less: " + juce::String (pulled3, 2)
               + " Hz with a 3 s string (resonance width +-" + juce::String (width (3.0), 2) + "), " + juce::String (pulled10, 2)
               + " Hz with a 10 s string (+-" + juce::String (width (10.0), 2) + ")");
    check (afterMute < -100, "a hand on the strings stops it: " + juce::String (afterMute, 0) + " dB 0.3 s after");

    // A real guitar: the note fades by itself into hum (-50 dBV, above mute_db) and no hand ever shows in the input, so
    // only feedback_s can stop the feedback (before it, the plugin fed back forever).
    const auto hummed = [&root, rate] (const juce::String& room)
    {
        auto preset = loadJson (root.getChildFile ("presets/clean.json"));
        preset.getDynamicObject()->removeProperty ("panel");

        if (room.isNotEmpty())
            preset["chain"].getArray()->add (juce::JSON::parse (R"({ "type": "room", "distance_m": 0.5, "volume_db": -20)" + room + " }"));

        amp::Engine::Options options;
        options.preset = preset;
        options.presetFolder = root.getChildFile ("presets");
        options.irOverride = juce::File ("C:/no/such/folder/ir.wav");
        options.sampleRate = rate;
        options.maxBlock = 256;
        amp::Engine engine (options);
        auto x = dyingNote (110, 8.0, rate);

        for (size_t i = 0; i < x.size(); ++i)
            x[i] += 0.00316 * std::sin (2 * pi * 50 * (double) i / rate);

        for (size_t i = 0; i < x.size(); i += 256)
            engine.process (x.data() + i, (int) std::min ((size_t) 256, x.size() - i));

        return x;
    };
    const auto noRoom = hummed ({}), endless = hummed (R"(, "feedback_s": 60)"), twoSeconds = hummed (R"(, "feedback_s": 2)");
    const double endlessUp = level (endless, 7.5, 8.0) - level (noRoom, 7.5, 8.0), heldUp = level (twoSeconds, 1.6, 1.9) - level (noRoom, 1.6, 1.9);
    const double stopped = level (twoSeconds, 2.3, 2.5) - level (noRoom, 2.3, 2.5);
    check (endlessUp > 20 && heldUp > 10 && std::abs (stopped) < 1,
           "a note fading into hum: feedback_s 60 still feeds back after 7.5 s (" + juce::String (endlessUp, 1) + " dB above the amp alone); "
               + "feedback_s 2: " + juce::String (heldUp, 1) + " dB above it at 1.6 s, " + juce::String (stopped, 2) + " dB from it at 2.3 s (stopped)");

    // Bloom to the octave (harmonic 2, the string touched at its middle): at 0.4 m on the clean preset it only blooms
    // when find_spot moves the sound's arrival into step; and the same playing gives the same result every time.
    const auto bloom = [&root, rate] (bool spot)
    {
        auto preset = loadJson (root.getChildFile ("presets/clean.json"));
        preset.getDynamicObject()->removeProperty ("panel");
        preset["chain"].getArray()->add (juce::JSON::parse (juce::String (R"({ "type": "room", "distance_m": 0.4, "volume_db": -20, "harmonic": 2, "find_spot": )")
                                                            + (spot ? "true" : "false") + " }"));
        amp::Engine::Options options;
        options.preset = preset;
        options.presetFolder = root.getChildFile ("presets");
        options.irOverride = juce::File ("C:/no/such/folder/ir.wav");
        options.sampleRate = rate;
        options.maxBlock = 256;
        amp::Engine engine (options);
        auto x = dyingNote (110, 4.0, rate);

        for (size_t i = 0; i < x.size(); i += 256)
            engine.process (x.data() + i, (int) std::min ((size_t) 256, x.size() - i));

        return x;
    };
    const auto octaveOverNote = [rate] (const std::vector<double>& y)
    {
        const std::vector<double> late (y.begin() + (int) (2.75 * rate), y.begin() + (int) (3.25 * rate));
        return 20 * std::log10 (tone (late, 220.0, rate) / tone (late, 110.0, rate));
    };
    const auto fixedSpot = bloom (false), spot = bloom (true), again = bloom (true);
    check (octaveOverNote (fixedSpot) < 0 && octaveOverNote (spot) > 10 && spot == again,
           "bloom to the octave at 0.4 m: at 3 s the octave is " + juce::String (octaveOverNote (fixedSpot), 1) + " dB against the note without "
               + "find_spot, " + juce::String (octaveOverNote (spot), 1) + " dB with it; two runs are the same sample for sample");

    // listen "sidechain": the room effect in front of ANOTHER amp (here the clean preset, a second engine), whose output
    // comes back to the sidechain one 64-sample block late, as in a DAW. Without the sidechain the guitar passes unchanged.
    const auto throughAnother = [&root, rate] (bool connected)
    {
        auto effect = loadJson (root.getChildFile ("presets/effect_room_for_another_amp.json"));
        effect.getDynamicObject()->removeProperty ("panel");
        effect["chain"][0].getDynamicObject()->setProperty ("volume_db", -20);
        auto clean = loadJson (root.getChildFile ("presets/clean.json"));
        clean.getDynamicObject()->removeProperty ("panel");
        amp::Engine::Options options;
        options.presetFolder = root.getChildFile ("presets");
        options.irOverride = juce::File ("C:/no/such/folder/ir.wav");
        options.sampleRate = rate;
        options.maxBlock = 256;
        options.preset = effect;
        amp::Engine room (options);
        options.preset = clean;
        amp::Engine other (options);
        options.preset = juce::JSON::parse (R"({ "name": "nothing", "auto_level": false, "chain": [] })");
        amp::Engine nothing (options);  // the plugin with no blocks: the guitar through the oversampling only
        auto x = dyingNote (110, 4.0, rate);
        auto guitar = x;
        std::vector<double> side (64, 0.0);
        bool unchanged = true;

        for (size_t i = 0; i < x.size(); i += 64)
        {
            const int n = (int) std::min ((size_t) 64, x.size() - i);
            room.process (x.data() + i, n, connected ? side.data() : nullptr);
            nothing.process (guitar.data() + i, n);

            for (int k = 0; k < n; ++k)
                unchanged = unchanged && x[i + (size_t) k] == guitar[i + (size_t) k];

            other.process (x.data() + i, n);  // the other amp plays what the room effect put out
            std::copy (x.begin() + (int) i, x.begin() + (int) i + n, side.begin());  // ... and it reaches the sidechain next block
        }

        return std::make_pair (x, unchanged);
    };
    const auto [alone, passes] = throughAnother (false);
    const auto [looped, changed] = throughAnother (true);
    const double aloneFall = level (alone, 2.4, 2.6) - level (alone, 0.9, 1.1), loopedFall = level (looped, 2.4, 2.6) - level (looped, 0.9, 1.1);
    check (passes && ! changed && aloneFall < -10 && std::abs (loopedFall) < 3,
           "the room through another amp (its output at the sidechain, one block late): from 1 s to 2.5 s the note falls "
               + juce::String (aloneFall, 1) + " dB with nothing at the sidechain (the guitar passes unchanged), " + juce::String (loopedFall, 1)
               + " dB with it");
}

void linearTwinChecks()
{
    std::cout << "Linear twins (what X-ray listening subtracts)\n";
    const double rate = 384000.0;
    const juce::String triode = R"({ "type": "gain", "curve": "triode", "plate_volts": true)";
    const juce::String pair = R"({ "type": "power", "tube": "EL34", "plate_v": 450, "bias_v": -45, "transformer_sat_hz": 40)";
    const auto run = [rate] (const juce::String& block, bool linear, double level)
    {
        return runJson ("[ " + block + (linear ? ", \"linear\": true }" : " }") + " ]", sine (220, level, 1.0, rate), rate);
    };
    const auto quiet = [&] (const juce::String& block, double level)
    {
        return std::abs (tone (run (block, true, level), 220, rate) / tone (run (block, false, level), 220, rate) - 1);
    };
    const double triodeQuiet = quiet (triode, 0.01), pairQuiet = quiet (pair, 0.1);
    const double loud = harmonicPercent (run (triode, false, 0.5), 220, 2, rate), loudTwin = harmonicPercent (run (triode, true, 0.5), 220, 2, rate);
    check (triodeQuiet < 0.001 && pairQuiet < 0.001 && std::abs (loud - 2.64) < 0.05 && loudTwin < 1e-6,
           "quiet playing: the twin is " + juce::String (100 * triodeQuiet, 3) + "% (12AX7) and " + juce::String (100 * pairQuiet, 3)
               + "% (EL34 pair) from the real stage; at 0.5 V the triode makes " + juce::String (loud, 2) + "% 2nd harmonic, its twin "
               + juce::String (loudTwin, 6) + "%");
}

void bodyChecks()
{
    std::cout << "Body (modal synthesis: glass, bar, membrane, plate, bell)\n";

    // The mode patterns from the equations, against published values: the free bar's (x_k / x_1)^2 with x = 4.7300,
    // 7.8532, 10.9956, 14.1372; the membrane's Bessel zeros 2.4048, 3.8317, 5.1356, 5.5201, 6.3802; a thin ring's
    // n (n^2 - 1) / sqrt (n^2 + 1).
    const auto near = [] (const std::vector<double>& got, std::initializer_list<double> want)
    {
        size_t k = 0;

        for (double w : want)
            if (k >= got.size() || std::abs (got[k++] / w - 1) > 1e-4)
                return false;

        return true;
    };
    const auto list = [] (const std::vector<double>& r, int count)
    {
        juce::String s;

        for (int k = 0; k < count && k < (int) r.size(); ++k)
            s << juce::String (r[(size_t) k], 4) << " ";

        return s;
    };
    const auto bar = amp::Body::modeRatios ("bar", 20), drum = amp::Body::modeRatios ("membrane", 3),
               glass = amp::Body::modeRatios ("glass", 10), plate = amp::Body::modeRatios ("plate", 5);
    check (near (bar, { 1, 7.8532 * 7.8532 / (4.7300 * 4.7300), 10.9956 * 10.9956 / (4.7300 * 4.7300), 14.1372 * 14.1372 / (4.7300 * 4.7300) })
               && near (drum, { 1, 3.8317 / 2.4048, 5.1356 / 2.4048, 5.5201 / 2.4048, 6.3802 / 2.4048 })
               && near (glass, { 1, 2.8284, 5.4233, 8.7706 }) && near (plate, { 1, 2, 3, 11.0 / 3, 4 }),
           "mode patterns: bar " + list (bar, 4) + "(2.7565 5.4039 8.9330); membrane " + list (drum, 5) + "(1.5934 2.1355 2.2954 2.6531); glass "
               + list (glass, 4) + "(2.8284 5.4233 8.7706); plate " + list (plate, 5));

    // A click into a glass at A5 (880 Hz), ring time 3 s, high damping 1: it rings at its modes; the lowest falls
    // 20 dB per second (60 dB in 3 s), the second (2.83 x as high) 2.83 x as fast.
    const double rate = 96000.0;
    std::vector<double> click ((size_t) (3.0 * rate), 0.0);
    click[0] = 1.0;
    auto rung = runJson (R"([ { "type": "body", "object": "glass", "note": "A5" } ])", click, rate);
    rung[0] -= 1.0;  // only the glass
    const auto window = [&rung, rate] (double from, double to) { return std::vector<double> (rung.begin() + (int) (from * rate), rung.begin() + (int) (to * rate)); };
    const auto strongest = [rate] (const std::vector<double>& y, double lo, double hi)
    {
        double best = 0, at = lo;

        for (double f = lo; f <= hi; f += 0.5)
            if (const double a = tone (y, f, rate); a > best)
            {
                best = a;
                at = f;
            }

        return at;
    };
    const auto early = window (0.0, 1.0);
    const double first = strongest (early, 800, 960), second = strongest (early, 2300, 2700);
    const double fall1 = 20 * std::log10 (tone (window (1.5, 2.0), 880, rate) / tone (window (0.5, 1.0), 880, rate));
    const double fall2 = 20 * std::log10 (tone (window (1.0, 1.25), 880 * 2.8284, rate) / tone (window (0.75, 1.0), 880 * 2.8284, rate));
    check (std::abs (first - 880) < 1 && std::abs (second / (880 * 2.8284) - 1) < 0.001 && std::abs (fall1 + 20) < 0.5
               && std::abs (fall2 / 0.25 + 20 * 2.8284) < 1.5,
           "a click into a glass at A5: it rings at " + juce::String (first, 1) + " and " + juce::String (second, 1) + " Hz (880, 2489); the lowest falls "
               + juce::String (fall1, 1) + " dB per s (-20), the second " + juce::String (fall2 / 0.25, 1) + " dB per s (-56.6)");

    // A note right on the lowest mode, held until it has settled: the glass answers coupling / (1 - g), g = what that
    // mode keeps per period (-40 dB, 880 Hz, 3 s: 0.01 / (1 - 10^(-3 / 2640)) = 3.83 x the note).
    auto held = sine (880, 0.1, 12.0, rate);
    const auto in = held;
    held = runJson (R"([ { "type": "body", "object": "glass", "note": "A5" } ])", held, rate);

    for (size_t i = 0; i < held.size(); ++i)
        held[i] -= in[i];

    const double answer = tone (held, 880, rate) / 0.1, theory = 0.01 / (1 - std::pow (10.0, -3.0 / (880 * 3.0)));
    check (std::abs (answer / theory - 1) < 0.03, "a held A5 into it: the glass answers " + juce::String (answer, 2) + " x the note ("
                                                      + juce::String (theory, 2) + ")");

    // strike and listen: the mode shapes. A free bar's: +-2 at both ends, mean square 1, modes 1 and 2 orthogonal; a
    // drum's: mean square 1 over the drum (numerically, 4000 steps).
    {
        const auto barModes = amp::Body::modePatterns ("bar", 40), drumModes = amp::Body::modePatterns ("membrane", 3);
        double worst = 0, cross = 0;

        for (size_t k = 0; k < 6; ++k)
        {
            double square = 0;

            for (int i = 0; i < 4000; ++i)
            {
                const double x = (i + 0.5) / 4000;
                square += std::pow (amp::Body::shapeAt ("bar", barModes[k], x), 2) / 4000;

                if (k == 0)
                    cross += amp::Body::shapeAt ("bar", barModes[0], x) * amp::Body::shapeAt ("bar", barModes[1], x) / 4000;
            }

            worst = std::max ({ worst, std::abs (square - 1), std::abs (std::abs (amp::Body::shapeAt ("bar", barModes[k], 0)) - 2),
                                std::abs (std::abs (amp::Body::shapeAt ("bar", barModes[k], 1)) - 2) });
        }

        double drumWorst = 0;

        for (size_t k = 0; k < 5; ++k)
        {
            double square = 0;  // over the drum's area pi: the radial part x r dr, x 2 pi (m = 0) or pi (cos^2, m > 0)

            for (int i = 0; i < 4000; ++i)
            {
                const double r = (i + 0.5) / 4000;
                square += std::pow (amp::Body::shapeAt ("membrane", drumModes[k], r), 2) * r / 4000 * (drumModes[k].m == 0 ? 2.0 : 1.0);
            }

            drumWorst = std::max (drumWorst, std::abs (square - 1));
        }

        check (worst < 1e-3 && std::abs (cross) < 1e-3 && drumWorst < 1e-3,
               "mode shapes: the bar's first 6 +-2 at both ends and mean square 1 (worst " + juce::String (worst, 6) + "), modes 1 and 2 orthogonal ("
                   + juce::String (cross, 6) + "); the drum's first 5 mean square 1 (worst " + juce::String (drumWorst, 6) + ")");
    }

    // A click: each mode's level with spots against without (every mode equally). On a node it is gone.
    {
        const auto level = [&click, rate] (const juce::String& json, double hz)
        {
            auto y = runJson ("[ { \"type\": \"body\", " + json + " } ]", click, rate);
            return tone (std::vector<double> (y.begin() + (int) (0.05 * rate), y.begin() + (int) (0.5 * rate)), hz, rate);
        };
        const auto change = [&level] (const juce::String& base, const juce::String& spots, double hz)
        {
            return 20 * std::log10 (level (base + ", " + spots, hz) / level (base, hz));
        };
        const juce::String bar = R"("object": "bar", "note": "C6")",
                           glass = R"("object": "glass", "note": "A5")";
        const double barMiddle2 = change (bar, R"("strike": 0.5, "listen": 0.1)", 1046.5 * 2.7565);
        const double barMiddle1 = change (bar, R"("strike": 0.5, "listen": 0.1)", 1046.5);
        const double barNode1 = change (bar, R"("strike": 0.2242, "listen": 0.1)", 1046.5);
        // (The drum's modes lie close together, so a level at one picks up its neighbours: its weight is checked instead.)
        const auto drumModes = amp::Body::modePatterns ("membrane", 3);
        const double drumCentre = amp::Body::spotWeight ("membrane", drumModes[1], 0.0, 0.5), drumRound = amp::Body::spotWeight ("membrane", drumModes[0], 0.0, 0.5);
        const double glassQuarter3 = change (glass, R"("strike": 0, "listen": 0.25)", 880 * 2.8284);
        const double glassQuarter2 = change (glass, R"("strike": 0, "listen": 0.25)", 880);
        check (barMiddle2 < -60 && barMiddle1 > -20 && barNode1 < -40 && drumCentre == 0 && drumModes[1].m == 1 && drumRound != 0 && glassQuarter3 < -60 && std::abs (glassQuarter2) < 0.1,
               "spots (dB against every mode equally): a bar struck in its middle: mode 2 " + juce::String (juce::roundToInt (barMiddle2)) + ", mode 1 "
                   + juce::String (barMiddle1, 1) + "; struck at 0.2242 (mode 1's node) mode 1 " + juce::String (juce::roundToInt (barNode1))
                   + "; a drum struck in its centre: the first off-centre mode's weight " + juce::String (drumCentre) + " (the round one's " + juce::String (drumRound, 2) + ")"
                   + "; a glass heard a quarter turn away: n = 3 " + juce::String (juce::roundToInt (glassQuarter3)) + ", n = 2 " + juce::String (glassQuarter2, 2)
                   + " (turned over)");
    }
}

void stringsChecks()
{
    std::cout << "Sympathetic strings\n";
    bool namesOk = true;

    for (auto [name, hz] : { std::pair { "A4", 440.0 }, std::pair { "C4", 261.6256 }, std::pair { "F#4", 369.9944 }, std::pair { "Bb2", 116.5409 } })
        namesOk = namesOk && std::abs (amp::SympatheticStrings::noteHz (name) - hz) < 0.001;

    int refused = 0;

    for (auto* bad : { "H2", "A", "E#x", "" })
    {
        try { amp::SympatheticStrings::noteHz (bad); }
        catch (const amp::PresetError&) { ++refused; }
    }

    check (namesOk && refused == 4, "note names: A4 440, C4 261.63, F#4 369.99, Bb2 116.54 Hz; H2, A, E#x and an empty name are refused");

    // One string at A2, struck by a click: it rings at its note and falls 60 dB in sustain_s.
    const double rate = 96000.0;
    const juce::String a2 = R"([ { "type": "strings", "notes": [ "A2" ], "sustain_s": 4 } ])";
    std::vector<double> click ((size_t) (4.0 * rate), 0.0);
    click[0] = 1.0;
    auto rung = runJson (a2, click, rate);
    rung[0] -= 1.0;  // the strings' own sound: the output without the click that came in
    const auto window = [&rung, rate] (double from, double to) { return std::vector<double> (rung.begin() + (int) (from * rate), rung.begin() + (int) (to * rate)); };
    double best = 0.0, bestHz = 0.0;
    const auto held = window (0.5, 2.5);

    for (double f = 108.0; f <= 112.0; f += 0.005)
        if (const double a = tone (held, f, rate); a > best)
        {
            best = a;
            bestHz = f;
        }

    const double fall = 20 * std::log10 (tone (window (3.0, 3.5), 110.0, rate) / tone (window (1.0, 1.5), 110.0, rate));
    check (std::abs (bestHz - 110.0) < 0.05 && std::abs (fall + 30.0) < 1.5,
           "an A2 string rings at " + juce::String (bestHz, 3) + " Hz (110) and falls " + juce::String (fall, 1) + " dB in 2 s (60 dB in 4 s: -30)");

    // A string can not gain energy: the six default strings at 384 kHz (where the E4 string's loop gain at 0 Hz was 1.008
    // and it grew 23 dB per second), fed a constant 1 mV (a DC offset) and a click, then nothing: the output dies away.
    {
        const double fast = 384000.0;
        std::vector<double> x ((size_t) (6.0 * fast), 0.0);
        std::fill (x.begin(), x.begin() + (int) (1.0 * fast), 0.001);
        x[0] = 1.0;
        const auto y = runJson (R"([ { "type": "strings" } ])", x, fast);
        const auto rms = [&y, fast] (double from, double to)
        {
            double sum = 0.0;

            for (size_t i = (size_t) (from * fast); i < (size_t) (to * fast); ++i)
                sum += y[i] * y[i];

            return 10 * std::log10 (sum / ((to - from) * fast) + 1e-300);
        };
        const double fall = rms (5.5, 6.0) - rms (1.5, 2.0);
        check (fall < -20, "the default strings never gain energy (384 kHz, a DC offset and a click): " + juce::String (fall, 1) + " dB from 1.5 s to 5.5 s");
    }

    // It only takes up its own note: played at A2 it answers far louder than a semitone higher (A#2).
    const auto answer = [&a2, rate] (double f)
    {
        const auto x = sine (f, 0.1, 1.0, rate);
        auto y = runJson (a2, x, rate);
        double sum = 0.0;

        for (size_t i = (size_t) (0.8 * rate); i < x.size(); ++i)
            sum += (y[i] - x[i]) * (y[i] - x[i]);

        return 10 * std::log10 (sum);
    };
    const double fits = answer (110.0), misses = answer (116.5409);
    check (fits - misses > 20, "played at its note it answers " + juce::String (fits - misses, 1) + " dB louder than a semitone higher");

    // After the note stops it rings on: -7.5 dB after 0.5 s (60 dB in 4 s).
    auto note = sine (110.0, 0.1, 2.0, rate);
    std::fill (note.begin() + (int) (1.0 * rate), note.end(), 0.0);
    const auto out = runJson (a2, note, rate);
    const auto level = [&out, rate] (double t) { return tone (std::vector<double> (out.begin() + (int) (t * rate), out.begin() + (int) ((t + 0.1) * rate)), 110.0, rate); };
    const double after = 20 * std::log10 (level (1.5) / level (1.0));
    check (std::abs (after + 7.5) < 1.0, "after the note stops it rings on: " + juce::String (after, 1) + " dB in 0.5 s (theory -7.5)");
}

// The frequency of the strongest peak between lo and hi Hz in y[from..to) s (Hann window, then a golden-section search).
double peakHz (const std::vector<double>& y, double from, double to, double lo, double hi, double rate)
{
    const auto a = (size_t) (from * rate), b = std::min (y.size(), (size_t) (to * rate));
    const auto size = [&] (double f)
    {
        std::complex<double> sum;

        for (size_t i = a; i < b; ++i)
            sum += y[i] * (0.5 - 0.5 * std::cos (2 * pi * (double) (i - a) / (double) (b - a))) * std::polar (1.0, -2 * pi * f * (double) i / rate);

        return std::abs (sum);
    };
    double best = lo, bestSize = -1;

    for (int k = 0; k <= 200; ++k)
        if (const double f = lo + (hi - lo) * k / 200, m = size (f); m > bestSize)
        {
            bestSize = m;
            best = f;
        }

    double l = best - (hi - lo) / 200, h = best + (hi - lo) / 200;
    const double golden = (std::sqrt (5.0) - 1) / 2;

    for (int k = 0; k < 40; ++k)
    {
        const double c = h - golden * (h - l), d = l + golden * (h - l);

        if (size (c) > size (d))
            h = d;
        else
            l = c;
    }

    return 0.5 * (l + h);
}

// The amplitude at f in y[from..to) s (Hann window).
double levelAt (const std::vector<double>& y, double f, double from, double to, double rate)
{
    const auto a = (size_t) (from * rate), b = std::min (y.size(), (size_t) (to * rate));
    std::complex<double> sum;
    double weights = 0;

    for (size_t i = a; i < b; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2 * pi * (double) (i - a) / (double) (b - a));
        sum += y[i] * w * std::polar (1.0, -2 * pi * f * (double) i / rate);
        weights += w;
    }

    return 2 * std::abs (sum) / weights;
}

double cents (double f, double reference) { return 1200 * std::log2 (f / reference); }

// A plucked note: harmonics with these amplitudes, dying away in `decay` s (to 1/e).
std::vector<double> plucked (double f, std::initializer_list<double> harmonics, double seconds, double decay, double rate, double peak = 0.3)
{
    std::vector<double> x ((size_t) (seconds * rate));

    for (size_t i = 0; i < x.size(); ++i)
    {
        const double t = (double) i / rate;
        double v = 0;
        int k = 1;

        for (double h : harmonics)
            v += h * std::sin (2 * pi * k++ * f * t);

        x[i] = peak * std::exp (-t / decay) * v;
    }

    return x;
}

// A note with vibrato: f Hz, +-depthCents at 5.5 Hz from 0.8 s on, dying away in 3 s (a guitar's finger vibrato).
std::vector<double> vibratoNote (double f, double depthCents, double rate)
{
    std::vector<double> x ((size_t) (2.5 * rate));
    double phase = 0;

    for (size_t i = 0; i < x.size(); ++i)
    {
        const double t = (double) i / rate, c = t > 0.8 ? depthCents * std::sin (2 * pi * 5.5 * (t - 0.8)) : 0.0;
        phase += 2 * pi * f * std::pow (2.0, c / 1200) / rate;
        x[i] = 0.4 * std::exp (-t / 3) * (std::sin (phase) + 0.5 * std::sin (2 * phase) + 0.3 * std::sin (3 * phase));
    }

    return x;
}

// How y's pitch around f0 follows x's (around fx) from 1.0 to 2.2 s: depth (share of x's), how late (ms), and how much
// of y's pitch curve does not follow x's (cents rms). The pitch: mixed down by its note, averaged twice over one
// period of y's note (that removes every harmonic of both when fx is a whole multiple of f0), the slope of the phase.
void vibratoFollow (const std::vector<double>& y, double f0, const std::vector<double>& x, double fx, double rate,
                    double& depth, double& lateMs, double& rest)
{
    const auto n = (size_t) std::round (rate / f0);  // both averaged over y's period: the same smoothing of both curves
    const auto curve = [rate, n] (const std::vector<double>& s, double f)
    {
        std::vector<std::complex<double>> z (s.size());

        for (size_t i = 0; i < s.size(); ++i)
            z[i] = s[i] * std::polar (1.0, -2 * pi * f * (double) i / rate);

        const auto average = [n] (const std::vector<std::complex<double>>& in)
        {
            std::vector<std::complex<double>> out (in.size());
            std::complex<double> sum;

            for (size_t i = 0; i < in.size(); ++i)
            {
                sum += in[i] - (i >= n ? in[i - n] : 0.0);
                out[i] = sum / (double) n;
            }

            return out;
        };
        const auto b = average (average (z));

        // Every 0.5 ms, the phase's slope over the 5 ms around it.
        const size_t step = (size_t) std::round (0.0005 * rate), span = 10 * step;
        std::vector<double> c (s.size() / step);

        for (size_t k = span; k + span < c.size(); ++k)
            c[k] = 1200 * std::log2 ((f + std::arg (b[k * step + span / 2] * std::conj (b[k * step - span / 2])) / (2 * pi) * rate / (double) span) / f);

        return c;
    };
    const auto cy = curve (y, f0), cx = curve (x, fx);
    const double perStep = std::round (0.0005 * rate) / rate;
    const auto from = (size_t) (1.0 / perStep), to = (size_t) (2.2 / perStep);
    const auto mean = [] (const std::vector<double>& c, size_t a, size_t b) { double m = 0; for (size_t i = a; i < b; ++i) m += c[i]; return m / (double) (b - a); };
    const double mx = mean (cx, from, to);
    size_t best = 0;
    double bestDot = -1e300;

    for (size_t lag = 0; lag < (size_t) (0.06 / perStep); ++lag)
    {
        const double my = mean (cy, from + lag, to + lag);
        double dot = 0;

        for (size_t i = from; i < to; ++i)
            dot += (cx[i] - mx) * (cy[i + lag] - my);

        if (dot > bestDot)
        {
            bestDot = dot;
            best = lag;
        }
    }

    const double my = mean (cy, from + best, to + best);
    double sxx = 0, syy = 0;

    for (size_t i = from; i < to; ++i)
    {
        sxx += (cx[i] - mx) * (cx[i] - mx);
        syy += (cy[i + best] - my) * (cy[i + best] - my);
    }

    depth = std::sqrt (syy / sxx);
    lateMs = 1000.0 * (double) best * perStep;
    double left = 0;

    for (size_t i = from; i < to; ++i)
    {
        const double e = (cy[i + best] - my) - depth * (cx[i] - mx);
        left += e * e;
    }

    rest = std::sqrt (left / (double) (to - from));
}

void restringChecks()
{
    std::cout << "Restring (a virtual string played by the DI)\n";
    const double rate = 96000.0;
    const auto run = [rate] (const juce::String& settings, const std::vector<double>& x)
    {
        return runJson ("[ { \"type\": \"restring\"" + settings + " } ]", x, rate);
    };
    const auto start = [] (const std::vector<double>& y)
    {
        size_t i = 0;

        while (i < y.size() && std::abs (y[i]) < 1e-9)
            ++i;

        return i;
    };

    // Plucked at 110 Hz: the new string starts some ms after the pick and rings at the note, its harmonics in tune.
    const std::initializer_list<double> rich { 1, 0.5, 0.33, 0.25, 0.2, 0.17, 0.14, 0.12, 0.11, 0.1 };
    const auto note = plucked (110, rich, 3.0, 1.0, rate);
    const auto same = run ("", note);
    const double latency = 1000.0 * (double) start (same) / rate;
    const double f1 = peakHz (same, 0.5, 2.5, 105, 115, rate);
    double worst = 0;

    for (int n = 2; n <= 10; ++n)
        worst = std::max (worst, std::abs (cents (peakHz (same, 0.5, 2.5, n * f1 - 5, n * f1 + 5, rate), n * f1)));

    juce::String latencies;
    double slowest = 0;

    for (double f : { 82.41, 110.0, 329.63 })
    {
        const double ms = f == 110.0 ? latency : 1000.0 * (double) start (run ("", plucked (f, rich, 0.3, 1.0, rate))) / rate;
        slowest = std::max (slowest, ms);
        latencies << juce::String (ms, 1) << " ";
    }

    check (slowest < 35, "a pick attack plucks the new string after " + latencies + "ms (82, 110, 330 Hz: the tracker finds the note twice)");
    check (std::abs (cents (f1, 110)) < 0.5 && worst < 2, "it rings at " + juce::String (f1, 3) + " Hz (110), harmonics 2-10 within "
                                                              + juce::String (worst, 2) + " cents of n x the note");

    for (auto [semis, hz] : { std::pair { 7.0, 164.8138 }, std::pair { -12.0, 55.0 }, std::pair { 24.0, 440.0 } })
    {
        const auto y = run (", \"transpose\": " + juce::String (semis), note);
        const double f = peakHz (y, 0.5, 2.5, hz * 0.97, hz * 1.03, rate);
        check (std::abs (cents (f, hz)) < 0.5, "transpose " + juce::String (semis, 0) + ": " + juce::String (f, 3) + " Hz (" + juce::String (hz, 2) + ")");
    }

    // Stiff: the 10th harmonic stretch_cents sharp, the others as a stiff string's sqrt(1 + B n^2).
    for (double c : { 5.0, 20.0, 50.0 })
    {
        const auto y = run (", \"stretch_cents\": " + juce::String (c), note);
        const double r2 = std::pow (2.0, 2 * c / 1200), B = (r2 - 1) / (100 - r2);
        const double g1 = peakHz (y, 0.5, 2.5, 105, 115, rate);
        double off = 0, tenth = 0;

        for (int n = 2; n <= 10; ++n)
        {
            const double stretch = std::sqrt ((1 + B * n * n) / (1 + B)), want = n * g1 * stretch;
            const double got = peakHz (y, 0.5, 2.5, want - 6, want + 6, rate);
            off = std::max (off, std::abs (cents (got, want)));
            tenth = n == 10 ? cents (got, 10 * g1) : tenth;
        }

        check (std::abs (cents (g1, 110)) < 0.5 && off < 0.3 * c + 1,
               "stretch " + juce::String (c, 0) + " cents: note " + juce::String (g1, 3) + " Hz, 10th harmonic " + juce::String (tenth, 1)
                   + " cents sharp, harmonics 2-10 within " + juce::String (off, 2) + " cents of a stiff string's (B = " + juce::String (B, 6) + ")");
    }

    // Sustain 20 s: the note falls 1.5 dB in 0.5 s while the guitar's note fades much faster (4.3 dB); harmonics at
    // string_tone_hz (here the 10th, 1100 Hz) fall 10 times as fast (15 dB).
    {
        const auto y = run (", \"sustain_s\": 20, \"string_tone_hz\": 1100", note);
        const double fall1 = 20 * std::log10 (levelAt (y, 110, 1.0, 1.1, rate) / levelAt (y, 110, 0.5, 0.6, rate));
        const double fall10 = 20 * std::log10 (levelAt (y, 1100, 1.0, 1.1, rate) / levelAt (y, 1100, 0.5, 0.6, rate));
        check (std::abs (fall1 + 1.5) < 0.2 && std::abs (fall10 + 15) < 1,
               "sustain 20 s: the note falls " + juce::String (fall1, 2) + " dB in 0.5 s (-1.5), its 10th harmonic at string_tone_hz "
                   + juce::String (fall10, 1) + " dB (-15)");
    }

    // The pluck bend: 1 semitone gliding back in 0.5 s: 100 e^(-t / 0.5) cents sharp t after the pluck.
    {
        const auto y = run (", \"bend_semitones\": 1, \"bend_s\": 0.5, \"sustain_s\": 20", note);
        const double t0 = (double) start (y) / rate;
        juce::String got;
        double off = 0;

        for (double t : { 0.25, 0.5, 1.0 })
        {
            const double c = cents (peakHz (y, t0 + t - 0.03, t0 + t + 0.03, 100, 125, rate), 110);
            off = std::max (off, std::abs (c - 100 * std::exp (-t / 0.5)));
            got << juce::String (c, 1) << " ";
        }

        check (off < 3, "pluck bend 1 semitone, 0.5 s: " + got + "cents sharp after 0.25 / 0.5 / 1 s (60.7 36.8 13.5)");
    }

    // It follows the note while it rings: 110 Hz going on into 123.47 Hz (B2) with no new attack (a hammer-on).
    {
        std::vector<double> x ((size_t) (2.0 * rate));
        double phase = 0;

        for (size_t i = 0; i < x.size(); ++i)
        {
            phase += 2 * pi * (i < x.size() / 2 ? 110.0 : 123.4708) / rate;
            x[i] = 0.3 * std::sin (phase);
        }

        const auto y = run ("", x);
        const double before = peakHz (y, 0.5, 0.95, 100, 130, rate), after = peakHz (y, 1.3, 1.95, 100, 130, rate);
        check (std::abs (cents (before, 110)) < 1 && std::abs (cents (after, 123.4708)) < 1,
               "a hammer-on: it follows from " + juce::String (before, 2) + " to " + juce::String (after, 2) + " Hz (110, 123.47)");
    }

    // A new pick attack, a new note: a new string at D3, and the old one is stopped by the pick.
    {
        auto x = plucked (110, rich, 2.0, 1.0, rate, 0.1);
        const auto second = plucked (146.8324, rich, 1.0, 1.0, rate, 0.3);
        std::copy (second.begin(), second.end(), x.begin() + (int) rate);
        const auto y = run (", \"sustain_s\": 20", x);
        const double f = peakHz (y, 1.3, 1.95, 140, 155, rate);
        const double old = 20 * std::log10 (levelAt (y, 110, 1.4, 1.9, rate) / levelAt (y, 110, 0.4, 0.9, rate));
        check (std::abs (cents (f, 146.8324)) < 0.5 && old < -60,
               "a new pluck at D3: " + juce::String (f, 3) + " Hz (146.83), the old string " + juce::String (old, 0) + " dB");
    }

    // A hand on the strings stops it: the input stops dead, the string is gone 0.35 s later. A note that only
    // fades rings on (see sustain).
    {
        auto x = plucked (110, rich, 1.0, 1.0, rate);
        std::fill (x.begin() + (int) (0.5 * rate), x.end(), 0.0);
        const auto y = run (", \"sustain_s\": 20", x);
        double rest = 0;

        for (size_t i = (size_t) (0.85 * rate); i < y.size(); ++i)
            rest = std::max (rest, std::abs (y[i]));

        const double ringing = levelAt (y, 110, 0.3, 0.45, rate);
        check (rest < 1e-12 * ringing, "a hand on the strings stops it: " + juce::String (20 * std::log10 (std::max (rest, 1e-300) / ringing), 0)
                                           + " dB 0.35 s after");
    }

    // The pluck carries the DI's own harmonics over (where it was picked): a DI without a 3rd harmonic gives a string
    // without one, 5 semitones up; the 2nd stays 6 dB under the note.
    {
        const auto x = plucked (110, { 1, 0.5, 0, 0.25, 0.2 }, 1.5, 1.0, rate);
        const auto y = run (", \"transpose\": 5, \"sustain_s\": 60, \"string_tone_hz\": 10000", x);
        const double t0 = (double) start (y) / rate, f = 110 * std::pow (2.0, 5 / 12.0);
        const auto h = [&] (int k) { return 20 * std::log10 (levelAt (y, k * f, t0 + 0.02, t0 + 0.2, rate) / levelAt (y, f, t0 + 0.02, t0 + 0.2, rate)); };
        check (std::abs (h (2) + 6.02) < 0.5 && h (3) < -40 && std::abs (h (4) + 12.04) < 0.5,
               "the DI's own harmonics carry over: 2nd " + juce::String (h (2), 2) + " dB (-6.02), 3rd " + juce::String (h (3), 0)
                   + " dB (none), 4th " + juce::String (h (4), 2) + " dB (-12.04)");
    }

    // string_tone_hz under about 3 x the note asks for more than a 1-pole can do without gaining energy at 0 Hz (it
    // did: the loop grew without end). Then sustain_s wins: a 60 s string falls 1.0 dB per second and nothing grows.
    {
        const auto y = run (", \"sustain_s\": 60, \"string_tone_hz\": 200", note);
        const double fall = 20 * std::log10 (levelAt (y, 110, 2.0, 2.5, rate) / levelAt (y, 110, 1.0, 1.5, rate));
        double early = 0, late = 0;

        for (size_t i = (size_t) (0.5 * rate); i < y.size(); ++i)
            (i < (size_t) (1.0 * rate) ? early : late) = std::max (i < (size_t) (1.0 * rate) ? early : late, std::abs (y[i]));

        check (std::abs (fall + 1.0) < 0.1 && late < early, "string_tone_hz 200 at a 110 Hz note: the note falls " + juce::String (fall, 2)
                                                                + " dB per s (sustain 60 s: -1.0), the last 2 s peak " + juce::String (late / early, 3) + " x the 0.5-1 s peak");
    }

    // Vibrato (+-30 cents at 5.5 Hz) is a change of the string's tension: its whole pitch follows, nothing else wobbles.
    // Theory for the depth: the 10 ms smoothing keeps 94.5% at 5.5 Hz, the tracker's 16 ms window 98.7%: 93.3%.
    // (Moving the read instead gave 101% / 116% an octave down, with 7.6 / 14.5 cents of wobble of its own.)
    {
        const auto x = vibratoNote (110, 30, rate);
        juce::String got;
        bool ok = true;

        for (double semis : { 0.0, -12.0 })
        {
            double depth = 0, late = 0, rest = 0;
            vibratoFollow (run (", \"transpose\": " + juce::String (semis, 0), x), 110 * std::pow (2.0, semis / 12), x, 110, rate, depth, late, rest);
            ok = ok && std::abs (depth - 0.933) < 0.02 && rest < 1.5;
            got << "transpose " << juce::String (semis, 0) << ": " << juce::String (100 * depth, 1) << "%, " << juce::String (late, 1) << " ms late, "
                << juce::String (rest, 2) << " cents not following; ";
        }

        check (ok, "vibrato as tension: " + got + "(theory 93.3%)");
    }
}

// Runs one bow block on x and gives its output; `counts` gets its stick/slip counters over the second half.
std::vector<double> bowRun (const juce::String& settings, std::vector<double> x, double rate, std::array<long long, 3>* counts = nullptr)
{
    amp::BuildContext ctx;
    ctx.rate = ctx.checkRate = rate;
    amp::Bow b (amp::Cfg (juce::JSON::parse ("{ \"type\": \"bow\"" + settings + " }"), "bow"), ctx);
    b.prepare (4096);
    b.reset();
    const size_t half = x.size() / 2;
    std::array<long long, 3> at {};

    for (size_t i = 0; i < x.size(); i += 4096)
    {
        const size_t n = std::min ((size_t) 4096, x.size() - i);

        if (i <= half && half < i + n)
        {
            b.process (x.data() + i, (int) (half - i));
            at = { b.samples, b.stuckSamples, b.slips };
            b.process (x.data() + half, (int) (i + n - half));
            continue;
        }

        b.process (x.data() + i, (int) n);
    }

    if (counts != nullptr)
        *counts = { b.samples - at[0], b.stuckSamples - at[1], b.slips - at[2] };

    return x;
}

void bowChecks()
{
    std::cout << "Bow (a virtual string bowed by the DI)" << std::endl;
    const double rate = 96000.0;
    const auto steady = [rate] (double f, double volts, double seconds)
    {
        std::vector<double> x ((size_t) (seconds * rate));

        for (size_t i = 0; i < x.size(); ++i)
            x[i] = volts * std::sin (2 * pi * f * (double) i / rate);

        return x;
    };
    const auto note = steady (110, 0.5, 2.0);
    const auto motion = [&] (const juce::String& settings, double& stuck)
    {
        std::array<long long, 3> c {};
        bowRun (settings, note, rate, &c);
        stuck = (double) c[1] / (double) c[0];
        return (double) c[2] / ((double) c[0] / rate * 110);  // slips per period
    };

    // Schelleng (1973): one clean slip per period (Helmholtz motion) only between a least and a most bow force. The
    // most: 2 Z v / (bow position (mu_s - mu_d)) = 2 x 0.3 x 0.2 / (0.5 x bow position): 2.0 N at 0.12, 1.2 N at 0.2;
    // the least grows with the losses. In the middle of that window it is stuck for 1 - bow position of each period
    // (the corner needs bow position x the period to go from the bow to the bridge and back).
    double highest = 0;

    for (double beta : { 0.12, 0.2 })
    {
        const double most = 2 * 0.3 * 0.2 / (beta * 0.5);
        juce::String window;
        double lowest = 0, top = 0;

        for (double force = 0.1; force < 2 * most; force += 0.1)
        {
            double stuck = 0;

            if (std::abs (motion (", \"bow_position\": " + juce::String (beta) + ", \"bow_force_n\": " + juce::String (force, 1), stuck) - 1) < 0.02)
            {
                lowest = lowest == 0 ? force : lowest;
                top = force;
                window << juce::String (force, 1) << " ";
            }
        }

        double stuck = 0;
        const double middle = std::round ((lowest + top) / 2 * 10) / 10;
        const double slips = motion (", \"bow_position\": " + juce::String (beta) + ", \"bow_force_n\": " + juce::String (middle, 1), stuck);
        check (top < 1.2 * most && top > 0.7 * most && std::abs (slips - 1) < 0.02 && std::abs (stuck - (1 - beta)) < 0.01,
               "bow at " + juce::String (beta) + ": clean Helmholtz motion at " + window + "N (Schelleng: under " + juce::String (most, 1)
                   + " N); at " + juce::String (middle, 1) + " N stuck " + juce::String (stuck, 3) + " of each period (1 - bow position = "
                   + juce::String (1 - beta, 2) + ")");
        highest = beta == 0.12 ? top : highest;
    }

    // Too little force: the bow can not hold the string through a whole period and slips again (Schelleng's least
    // force: the "surface sound", whistling at the harmonics).
    double weakStuck = 0;
    const double weak = motion (", \"bow_force_n\": 0.5", weakStuck);
    check (weak > 1.5, "too little force (0.5 N): " + juce::String (weak, 2) + " slips per period (the surface sound)");

    // At the note; a little flat at high force (the friction holds on to the string a little too long each period).
    {
        const auto at = [&] (double force) { return cents (peakHz (bowRun (", \"bow_force_n\": " + juce::String (force), note, rate), 1.0, 2.0, 100, 120, rate), 110); };
        const double normal = at (1.5), hard = at (highest);
        check (std::abs (normal) < 3 && hard < normal, "it plays the note: " + juce::String (normal, 2) + " cents at 1.5 N, "
                                                           + juce::String (hard, 2) + " cents at " + juce::String (highest, 1) + " N (flatter when pressed harder)");
    }

    // The bow follows your level: half the level = half the bow speed and force = half the sound (Helmholtz: the
    // string's speed jumps by bow speed / bow position).
    {
        const auto loud = bowRun ("", note, rate), soft = bowRun ("", steady (110, 0.25, 2.0), rate);
        const double drop = 20 * std::log10 (levelAt (soft, 110, 1.0, 2.0, rate) / levelAt (loud, 110, 1.0, 2.0, rate));
        check (std::abs (drop + 6.02) < 0.3, "half the playing level: " + juce::String (drop, 2) + " dB (-6.02)");
    }

    // A plucked note that fades fast keeps being bowed: the bow slows down in release_s (2 s): -2.17 dB in 0.5 s.
    {
        auto x = plucked (110, { 1, 0.5, 0.3 }, 2.0, 0.1, rate, 0.5);
        const auto y = bowRun ("", x, rate);
        const double fall = 20 * std::log10 (levelAt (y, 110, 1.5, 1.6, rate) / levelAt (y, 110, 1.0, 1.1, rate));
        const double guitar = 20 * std::log10 (std::exp (-0.5 / 0.1));
        check (std::abs (fall + 2.17) < 0.3, "after a pluck it goes on: " + juce::String (fall, 2) + " dB in 0.5 s (bow release 2 s: -2.17; the guitar's note "
                                                 + juce::String (guitar, 1) + " dB)");
    }

    // A hand on the strings lifts the bow and stops the string.
    {
        auto x = note;
        std::fill (x.begin() + (int) (1.0 * rate), x.end(), 0.0);
        const auto y = bowRun ("", x, rate);
        double rest = 0;

        for (size_t i = (size_t) (1.35 * rate); i < y.size(); ++i)
            rest = std::max (rest, std::abs (y[i]));

        check (rest < 1e-12 * levelAt (y, 110, 0.5, 0.9, rate), "a hand on the strings stops it: "
                                                                    + juce::String (20 * std::log10 (std::max (rest, 1e-300) / levelAt (y, 110, 0.5, 0.9, rate)), 0) + " dB 0.35 s after");
    }

    // It follows a hammer-on (no new attack), and transpose moves the string.
    {
        std::vector<double> x ((size_t) (2.0 * rate));
        double phase = 0;

        for (size_t i = 0; i < x.size(); ++i)
        {
            phase += 2 * pi * (i < x.size() / 2 ? 110.0 : 123.4708) / rate;
            x[i] = 0.5 * std::sin (phase);
        }

        const auto y = bowRun ("", x, rate), low = bowRun (", \"transpose\": -12", note, rate);
        const double before = peakHz (y, 0.5, 0.95, 100, 130, rate), after = peakHz (y, 1.3, 1.95, 100, 130, rate), octave = peakHz (low, 1.0, 2.0, 50, 60, rate);
        check (std::abs (cents (before, 110)) < 3 && std::abs (cents (after, 123.4708)) < 3 && std::abs (cents (octave, 55)) < 1,
               "a hammer-on: " + juce::String (before, 2) + " -> " + juce::String (after, 2) + " Hz (110, 123.47); transpose -12: " + juce::String (octave, 2) + " Hz (55)");
    }

    // Vibrato: the bow follows the note's length as restring follows its tension (theory for the depth 93.3%).
    {
        const auto x = vibratoNote (110, 30, rate);
        double depth = 0, late = 0, rest = 0;
        vibratoFollow (bowRun ("", x, rate), 110, x, 110, rate, depth, late, rest);
        check (std::abs (depth - 0.933) < 0.02 && rest < 3, "vibrato: " + juce::String (100 * depth, 1) + "% of it (theory 93.3%), "
                                                                + juce::String (late, 1) + " ms late, " + juce::String (rest, 2)
                                                                + " cents not following (the stick-slip timing jitters a little)");
    }
}

// The first three formants of a mouth block: the peaks of its impulse response's spectrum above 150 Hz.
std::vector<double> mouthFormants (const juce::String& settings, double rate, const amp::Mouth::Shape* shape = nullptr)
{
    amp::BuildContext ctx;
    ctx.rate = ctx.checkRate = rate;
    amp::Mouth m (amp::Cfg (juce::JSON::parse ("{ \"type\": \"mouth\"" + settings + " }"), "mouth"), ctx, shape);
    std::vector<double> h ((size_t) (0.25 * rate), 0.0);
    h[0] = 1.0;
    m.process (h.data(), (int) h.size());
    const auto size = [&h, rate] (double f)
    {
        std::complex<double> sum;
        const auto turn = std::polar (1.0, -2 * pi * f / rate);
        std::complex<double> w (1.0, 0.0);

        for (size_t i = 0; i < h.size(); ++i, w *= turn)
            sum += h[i] * w;

        return std::abs (sum);
    };
    std::vector<double> f, s;

    for (double hz = 100; hz < 4500; hz += 2)
    {
        f.push_back (hz);
        s.push_back (size (hz));
    }

    std::vector<double> peaks;

    for (size_t i = 1; i + 1 < s.size() && peaks.size() < 3; ++i)
        if (f[i] > 150 && s[i] > s[i - 1] && s[i] > s[i + 1])
            peaks.push_back (f[i]);

    return peaks;
}

// The strongest resonance of the mouth between lo and hi Hz (impulse response, 96 kHz, 1 Hz steps): its frequency,
// its -3 dB width (capped at 600 Hz) and its level in dB.
std::array<double, 3> mouthPeak (const juce::String& settings, double lo, double hi)
{
    const double rate = 96000.0;
    amp::BuildContext ctx;
    ctx.rate = ctx.checkRate = rate;
    amp::Mouth m (amp::Cfg (juce::JSON::parse ("{ \"type\": \"mouth\"" + settings + " }"), "mouth"), ctx);
    std::vector<double> h ((size_t) (0.5 * rate), 0.0);
    h[0] = 1.0;
    m.process (h.data(), (int) h.size());
    const auto size = [&h, rate] (double f)
    {
        std::complex<double> sum;
        const auto turn = std::polar (1.0, -2 * pi * f / rate);
        std::complex<double> w (1.0, 0.0);

        for (size_t i = 0; i < h.size(); ++i, w *= turn)
            sum += h[i] * w;

        return std::abs (sum);
    };
    double best = lo, top = 0;

    for (double f = lo; f <= hi; f += 1)
        if (const double a = size (f); a > top)
        {
            top = a;
            best = f;
        }

    double below = best, above = best;

    while (best - below < 600 && size (below) > top / std::sqrt (2.0))
        below -= 1;

    while (above - best < 600 && size (above) > top / std::sqrt (2.0))
        above += 1;

    return { best, above - below, 20 * std::log10 (top) };
}

void mouthChecks()
{
    std::cout << "Mouth (a vocal tract: Kelly-Lochbaum tube)" << std::endl;

    // A plain tube, closed at the glottis and open at the lips: resonances at (2k - 1) c / 4L.
    const amp::Mouth::Shape plain {};
    const auto tube = mouthFormants ("", 96000.0, &plain);
    const double L = 48 * 343.0 / 96000.0;
    bool tubeOk = tube.size() == 3;

    for (size_t k = 0; tubeOk && k < 3; ++k)
        tubeOk = std::abs (tube[k] / (343.0 * (2 * (double) k + 1) / (4 * L)) - 1) < 0.01;

    check (tubeOk, "a plain 17.15 cm tube: " + juce::String (tube.size() > 2 ? tube[0] : 0, 0) + " " + juce::String (tube.size() > 2 ? tube[1] : 0, 0) + " "
                       + juce::String (tube.size() > 2 ? tube[2] : 0, 0) + " Hz (theory c (2k - 1) / 4L: 500 1500 2500)");

    // The five vowels against Peterson and Barney (1952), men, at 96 kHz (one sample per section, as fitted) and at
    // 384 kHz (four).
    const std::array<std::array<double, 3>, 5> targets { { { 300, 870, 2240 }, { 570, 840, 2410 }, { 730, 1090, 2440 },
                                                           { 530, 1840, 2480 }, { 270, 2290, 3010 } } };
    const char* names[] = { "oo", "oh", "ah", "eh", "ee" };

    for (double rate : { 96000.0, 384000.0 })
    {
        juce::String got;
        double worst = 0;

        for (int v = 0; v < 5; ++v)
        {
            const auto p = mouthFormants (", \"vowel\": " + juce::String (v), rate);
            got << names[v] << " ";

            for (size_t k = 0; k < 3; ++k)
            {
                const double hz = k < p.size() ? p[k] : 0;
                worst = std::max (worst, std::abs (hz / targets[(size_t) v][k] - 1));
                got << juce::String (hz, 0) << (k < 2 ? "/" : "  ");
            }
        }

        check (worst < 0.02, juce::String (rate / 1000, 0) + " kHz: " + got + "(worst " + juce::String (100 * worst, 1) + "% off Peterson and Barney)");
    }

    // A shorter tract (a child's): every formant up by the same ratio.
    {
        const auto adult = mouthFormants ("", 96000.0), child = mouthFormants (", \"length_cm\": 12", 96000.0);
        const double want = 48.0 / 34;  // sections: 17.15 cm vs 12.15 cm
        double worst = 0;

        for (size_t k = 0; k < 3 && k < adult.size() && k < child.size(); ++k)
            worst = std::max (worst, std::abs (child[k] / adult[k] / want - 1));

        check (child.size() == 3 && worst < 0.02, "ah, 12 cm: " + juce::String (child.size() > 2 ? child[0] : 0, 0) + "/" + juce::String (child.size() > 2 ? child[1] : 0, 0)
                                                      + "/" + juce::String (child.size() > 2 ? child[2] : 0, 0) + " Hz, every formant x 17.15/12.15 within "
                                                      + juce::String (100 * worst, 1) + "%");
    }

    // follow 2 from "oo": a loud note moves it to "ah", as it fades it goes back.
    {
        amp::BuildContext ctx;
        ctx.rate = ctx.checkRate = 96000.0;
        amp::Mouth m (amp::Cfg (juce::JSON::parse (R"({ "type": "mouth", "vowel": 0, "follow": 2 })"), "mouth"), ctx);
        m.reset();
        auto x = sine (220, 0.5, 1.0, 96000.0);

        for (size_t i = (size_t) (0.5 * 96000); i < x.size(); ++i)
            x[i] *= 0.1;  // 20 dB softer

        m.process (x.data(), (int) (0.4 * 96000));
        const double loud = m.vowelNow();
        m.process (x.data() + (int) (0.4 * 96000), (int) (0.6 * 96000));
        const double soft = m.vowelNow();
        check (std::abs (loud - 2) < 0.1 && std::abs (soft - 0.2) < 0.1, "follow 2 from oo: " + juce::String (loud, 2) + " while loud (ah = 2), "
                                                                              + juce::String (soft, 2) + " 20 dB softer (0.2)");
    }

    // The chime: the high resonances (here the one near 10.5 kHz of "ah") against the vowel's second formant. The more
    // the lips send back, the narrower (longer ringing) they are; letting the highs out (lip_radiation_hz) damps them.
    {
        const auto f2 = mouthPeak ("", 1000, 1200);
        const auto as = [&f2] (const std::array<double, 3>& p)
        {
            return juce::String (p[0], 0) + " Hz " + juce::String (p[1], 0) + " Hz wide (rings " + juce::String (juce::roundToInt (2200 / p[1])) + " ms), "
                   + juce::String (p[2] - f2[2], 1) + " dB";
        };
        const auto now = mouthPeak ("", 10000, 11000), glass = mouthPeak (R"(, "lip_reflection": 0.97)", 10000, 11000),
                   real = mouthPeak (R"(, "lip_radiation_hz": 3000)", 10000, 11000);
        check (now[1] < 70 && glass[1] < 0.7 * now[1] && real[1] > 3 * now[1] && real[2] < now[2] - 6,
               "the high resonance near 10.5 kHz: as it was " + as (now) + "; lip_reflection 0.97 " + as (glass) + "; lip_radiation_hz 3000 " + as (real)
                   + " (levels against F2)");

        // How far the vowel's formants move with the new lips (the vowels were fitted with the old ones).
        const auto ah = mouthFormants ("", 96000.0), radiating = mouthFormants (R"(, "lip_radiation_hz": 3000)", 96000.0);
        double moved = 0;

        for (size_t k = 0; k < 3 && k < ah.size() && k < radiating.size(); ++k)
            moved = std::max (moved, std::abs (radiating[k] / ah[k] - 1));

        check (radiating.size() == 3 && moved < 0.1, "ah with lip_radiation_hz 3000: " + juce::String (radiating.size() > 2 ? radiating[0] : 0, 0) + "/"
                                                         + juce::String (radiating.size() > 2 ? radiating[1] : 0, 0) + "/"
                                                         + juce::String (radiating.size() > 2 ? radiating[2] : 0, 0) + " Hz, at most "
                                                         + juce::String (100 * moved, 1) + "% from the fitted formants");
    }

    // shapes "overtone": at every position one peak, at its frequency, far above everything else from 150 Hz to 5 kHz;
    // halfway between two positions the peak lies between theirs. At 96 kHz (as searched) and 384 kHz (the plugin at 8x).
    for (double rate : { 96000.0, 384000.0 })
    {
        const int order = rate > 100000 ? 19 : 17;  // 1.4 s of impulse response
        const int n = 1 << order;
        juce::String got;
        bool ok = true;
        double lowest = 1e9, previous = 0;

        for (double position = 0; position <= 4.001; position += 0.5)
        {
            amp::BuildContext ctx;
            ctx.rate = ctx.checkRate = rate;
            amp::Mouth m (amp::Cfg (juce::JSON::parse (R"({ "type": "mouth", "shapes": "overtone", "lip_reflection": 0.97, "lip_radiation_hz": 2500, "vowel": )"
                                                       + juce::String (position) + " }"), "mouth"), ctx);
            std::vector<double> h ((size_t) n, 0.0);
            h[0] = 1.0;
            m.process (h.data(), n);
            std::vector<float> data ((size_t) (2 * n), 0.0f);

            for (int i = 0; i < n; ++i)
                data[(size_t) i] = (float) h[(size_t) i];

            juce::dsp::FFT (order).performFrequencyOnlyForwardTransform (data.data());
            const double binHz = rate / n;
            const auto db = [&data] (int k) { return 20 * std::log10 (data[(size_t) k] + 1e-20); };
            int top = (int) (1000 / binHz);

            for (int k = top; k < (int) (3200 / binHz); ++k)
                if (db (k) > db (top))
                    top = k;

            double rest = -1e9;

            for (int k = (int) (150 / binHz); k < (int) (5000 / binHz); ++k)
                if (std::abs (k - top) > 0.12 * top)
                    rest = std::max (rest, db (k));

            const double hz = top * binHz, above = db (top) - rest;
            const bool whole = position == std::floor (position);
            const double want[] = { 1222, 1572, 1962, 2354, 2746 };
            lowest = std::min (lowest, above);
            ok = ok && above > 8 && hz > previous && (! whole || std::abs (hz / want[(int) position] - 1) < 0.01);
            previous = hz;
            got << juce::roundToInt (hz) << (whole ? "" : "*") << " ";
        }

        check (ok, juce::String (rate / 1000, 0) + " kHz, overtone shapes 0 to 4 in half steps (* = a blend): the whistle at " + got
                       + "Hz, at least " + juce::String (lowest, 1) + " dB above everything else from 150 Hz to 5 kHz");
    }

    // tune: the spacing of the high resonances is the note (B5 = 987.77 Hz): ten of them from about 5 kHz, so the 1 Hz
    // steps of the peak search are a tenth of a step in the spacing.
    {
        const auto a = mouthPeak (R"(, "tune": "B5")", 4500, 5500);
        const auto b = mouthPeak (R"(, "tune": "B5")", a[0] + 10 * 987.77 - 400, a[0] + 10 * 987.77 + 400);
        const auto c = mouthPeak (R"(, "tune": "987.77")", 4500, 5500);
        int refused = 0;

        for (auto* bad : { R"({ "type": "mouth", "tune": "B5", "length_cm": 17 })", R"({ "type": "mouth", "tune": "C4" })", R"({ "type": "mouth", "tune": "X" })" })
        {
            try
            {
                amp::BuildContext ctx;
                ctx.rate = ctx.checkRate = 96000.0;
                amp::Mouth m (amp::Cfg (juce::JSON::parse (bad), "mouth"), ctx);
            }
            catch (const amp::PresetError&) { ++refused; }
        }

        const double spacing = (b[0] - a[0]) / 10;

        // The same with a plain tube (no vowel shape): the length itself. The vowel bends the high resonances a little
        // (a tube whose width changes along it is not a plain pipe), so "ah" lands a few cents off.
        double plainSpacing = 0.0;
        {
            amp::BuildContext ctx;
            ctx.rate = ctx.checkRate = 96000.0;
            const amp::Mouth::Shape plain {};
            amp::Mouth m (amp::Cfg (juce::JSON::parse (R"({ "type": "mouth", "tune": "B5" })"), "mouth"), ctx, &plain);
            std::vector<double> h ((size_t) (0.5 * 96000), 0.0);
            h[0] = 1.0;
            m.process (h.data(), (int) h.size());
            const auto peak = [&h] (double lo, double hi)
            {
                double best = lo, top = 0;

                for (double f = lo; f <= hi; f += 0.5)
                {
                    std::complex<double> sum, w (1.0, 0.0);
                    const auto turn = std::polar (1.0, -2 * pi * f / 96000.0);

                    for (size_t i = 0; i < h.size(); ++i, w *= turn)
                        sum += h[i] * w;

                    if (std::abs (sum) > top)
                    {
                        top = std::abs (sum);
                        best = f;
                    }
                }

                return best;
            };
            const double p1 = peak (4500, 5500), p2 = peak (p1 + 10 * 987.77 - 400, p1 + 10 * 987.77 + 400);
            plainSpacing = (p2 - p1) / 10;
        }

        const auto cents = [] (double hz) { return 1200 * std::log2 (hz / 987.77); };
        check (std::abs (cents (plainSpacing)) < 2 && std::abs (cents (spacing)) < 15 && c[0] == a[0] && refused == 3,
               "tune B5: a plain tube's high resonances " + juce::String (plainSpacing, 1) + " Hz apart (987.77: " + juce::String (cents (plainSpacing), 1)
                   + " cents), the vowel ah's " + juce::String (spacing, 1) + " (" + juce::String (cents (spacing), 1)
                   + " cents: its shape bends them); \"987.77\" the same; tune with length_cm, C4 (too low) and X refused");
    }
}

// The first note after a reset, through the talking guitar preset (follow 2): "the loudest lately" is that note itself,
// so follow points to the far end at once. The mouth glides there (10 ms); when it jumped, the tube gave a burst at the
// very start, 14 dB above the rest of the riff in a demo. Its first 30 ms against the loudest moment after it.
void mouthStartCheck (const juce::File& root)
{
    // The first 30 ms peak against the loudest moment after it, with the mouth's glide_ms set (-1 = the preset's own).
    auto startRatio = [&] (double glideMs)
    {
        auto preset = loadJson (root.getChildFile ("presets/instrument_talking_guitar.json"));
        preset.getDynamicObject()->removeProperty ("panel");

        if (glideMs >= 0)
            for (auto& b : *preset["chain"].getArray())
                if (b["type"] == "mouth")
                    b.getDynamicObject()->setProperty ("glide_ms", glideMs);

        amp::Engine::Options options;
        options.preset = preset;
        options.presetFolder = root.getChildFile ("presets");
        options.sampleRate = 48000.0;
        options.maxBlock = 256;
        amp::Engine engine (options);
        auto x = amp::makeLevelRiff (48000.0);

        for (size_t i = 0; i < x.size(); i += 256)
            engine.process (x.data() + i, (int) std::min ((size_t) 256, x.size() - i));

        double start = 0, after = 0;

        for (size_t i = 0; i < x.size(); ++i)
            (i < (size_t) (0.03 * 48000) ? start : after) = std::max (i < (size_t) (0.03 * 48000) ? start : after, std::abs (x[i]));

        return start / after;
    };

    const double glides = startRatio (-1), jumps = startRatio (0);
    check (glides < 1.5, "the talking guitar's first note after a reset: its first 30 ms peak " + juce::String (20 * std::log10 (glides), 1)
                             + " dB against the loudest moment after it (a jumping mouth gave a burst above everything)");
    check (jumps > 3, "with glide_ms 0 (the old jump) the burst is back: " + juce::String (20 * std::log10 (jumps), 1) + " dB");
}

// Reed: a held 110 Hz note at 0.5 V (so the breath is the `breath` setting) blows the clarinet. Theory (a lossless
// cylinder, Kergomard): it starts to sound at 1/3 of the closing pressure and starts to beat (shut every cycle) at 1/2;
// it sounds at the note, with mostly odd harmonics.
void reedChecks()
{
    std::cout << "Reed (a clarinet: a single reed on a cylindrical bore)\n";
    const double rate = 96000.0;
    amp::BuildContext ctx;
    ctx.rate = ctx.checkRate = rate;
    struct Run { std::vector<double> y; double shut; };
    const auto blowAt = [&] (double breath)
    {
        amp::Reed reed (amp::Cfg (juce::JSON::parse ("{ \"type\": \"reed\", \"breath\": " + juce::String (breath) + " }"), "reed"), ctx);
        auto y = sine (110, 0.5, 2.0, rate);
        reed.process (y.data(), (int) y.size());
        return Run { std::vector<double> (y.begin() + (int) rate, y.end()), reed.samples > 0 ? (double) reed.shutSamples / (double) reed.samples : 0.0 };
    };
    const auto rms = [] (const std::vector<double>& v)
    {
        double sum = 0;

        for (auto a : v)
            sum += a * a;

        return std::sqrt (sum / (double) v.size());
    };

    double sounds = 0, beats = 0;

    for (int k = 25; k <= 70 && (sounds == 0 || beats == 0); ++k)
    {
        const auto run = blowAt (k / 100.0);

        if (sounds == 0 && rms (run.y) > 1e-3)
            sounds = k / 100.0;

        if (beats == 0 && run.shut > 0)
            beats = k / 100.0;
    }

    const auto played = blowAt (0.45);
    double best = 0, at = 0;

    for (double f = 100; f <= 120; f += 0.02)
        if (const double a = tone (played.y, f, rate); a > best)
        {
            best = a;
            at = f;
        }

    const double h2 = 20 * std::log10 (tone (played.y, 2 * at, rate) / best), h3 = 20 * std::log10 (tone (played.y, 3 * at, rate) / best);
    const double h4 = 20 * std::log10 (tone (played.y, 4 * at, rate) / best), h5 = 20 * std::log10 (tone (played.y, 5 * at, rate) / best);
    check (sounds > 0.33 && sounds < 0.45 && beats >= 0.5 && beats < 0.65 && std::abs (1200 * std::log2 (at / 110)) < 30 && h3 > h2 + 6 && h5 > h4 + 3,
           "starts to sound at breath " + juce::String (sounds, 2) + " (lossless theory 1/3), to beat at " + juce::String (beats, 2)
               + " (1/2); breath 0.45: it plays " + juce::String (at, 2) + " Hz (" + juce::String (1200 * std::log2 (at / 110), 1)
               + " cents), harmonics 2-5 " + juce::String (juce::roundToInt (h2)) + " " + juce::String (juce::roundToInt (h3)) + " " + juce::String (juce::roundToInt (h4)) + " " + juce::String (juce::roundToInt (h5))
               + " dB against the note (each odd one above its even neighbours; a lossless cylinder has no even ones)");
}

// A moving mouth must not burst: a 220 Hz sine (0.5) with follow from a reset (the shape glides from vowel 0 to the far
// end in about 30 ms) against EVERY fixed shape 0-4 in 0.1 steps. Jumping to each new shape once per ms made a click each
// time, and the lips' radiation (6 dB per octave) made them loud: overtone shapes +28.7 dB, vowels +9.4.
void mouthMovingCheck()
{
    const double rate = 96000.0;
    amp::BuildContext ctx;
    ctx.rate = ctx.checkRate = rate;
    const auto x = sine (220, 0.5, 0.5, rate);
    const auto peak = [&] (const juce::String& json)
    {
        amp::Mouth m (amp::Cfg (juce::JSON::parse (json), "mouth"), ctx);
        auto y = x;
        m.process (y.data(), (int) y.size());
        double top = 0;

        for (auto v : y)
            top = std::max (top, std::abs (v));

        return top;
    };
    juce::String got;
    bool ok = true;

    for (auto [base, follow, most] : { std::tuple { R"("shapes": "overtone", "lip_reflection": 0.97, "lip_radiation_hz": 2500)", 4, 1.0 },
                                       std::tuple { R"("shapes": "vowels")", 2, 4.0 } })
    {
        double fixed = 0;

        for (int v = 0; v <= 40; ++v)
            fixed = std::max (fixed, peak ("{ \"type\": \"mouth\", " + juce::String (base) + ", \"vowel\": " + juce::String (v / 10.0) + " }"));

        const double burst = 20 * std::log10 (peak ("{ \"type\": \"mouth\", " + juce::String (base) + ", \"vowel\": 0, \"follow\": "
                                                    + juce::String (follow) + " }") / fixed);
        ok = ok && burst < most;
        got << juce::String (base).upToFirstOccurrenceOf (",", false, false).fromFirstOccurrenceOf (": ", false, false).unquoted()
            << " follow " << follow << ": " << juce::String (burst, 1) << " dB  ";
    }

    check (ok, "a moving mouth against every shape standing still (a 220 Hz sine, follow from a reset): " + got.trim());
}

void powerChecks()
{
    std::cout << "Power tubes against their datasheets\n";
    struct Point { const char* tube; double grid, ma, maPerV; };

    for (auto& p : { Point { "EL34", -13.5, 100, 11.0 }, Point { "6L6GC", -14.0, 72, 6.0 }, Point { "EL84", -7.3, 48, 11.3 },
                     Point { "6V6GT", -12.5, 45, 4.1 }, Point { "KT88", -15.0, 140, 11.5 }, Point { "6550", -14.0, 140, 11.0 } })
    {
        const double i = 1000 * amp::pentodeCurrent (p.tube, p.grid, 250, 250);
        const double gm = (amp::pentodeCurrent (p.tube, p.grid + 1e-3, 250, 250) - amp::pentodeCurrent (p.tube, p.grid - 1e-3, 250, 250)) / 2e-3 * 1000;
        check (std::abs (i - p.ma) < 0.005 * p.ma && std::abs (gm - p.maPerV) < 0.01 * p.maPerV,
               juce::String (p.tube) + " at 250 V, " + juce::String (p.grid, 1) + " V: " + juce::String (i, 1) + " mA, "
                   + juce::String (gm, 2) + " mA/V (sheet: " + juce::String (p.ma, 0) + " mA, " + juce::String (p.maPerV, 1) + " mA/V)");
    }

    struct Rated { const char* tube; double plateV, screenV, bias, raa, watts; };

    for (auto& a : { Rated { "EL34", 450, 450, -38, 3400, 48 }, Rated { "6L6GC", 460, 460, -50, 4200, 45 }, Rated { "EL84", 320, 320, -10, 8000, 17 },
                     Rated { "6V6GT", 420, 420, -35, 8000, 22 }, Rated { "KT88", 560, 300, -45, 4500, 100 }, Rated { "6550", 600, 300, -55, 5000, 100 } })
    {
        const auto pair = amp::PushPull::make (a.tube, a.plateV, a.screenV, a.bias, a.raa, 0.0);
        check (std::abs (pair.maxWatts - a.watts) < 2, juce::String (a.tube) + " pair: about " + juce::String (pair.maxWatts, 1)
                                                           + " W (known: " + juce::String (a.watts, 0) + " W)");
    }

    // Two pairs into half the load: each tube works as in one pair, so twice the power and the same sound; the supply
    // feeds twice the current, so it sags about twice as far (a bit less: a lower supply lowers the current too).
    {
        const auto one = amp::PushPull::make ("EL34", 450, 450, -38, 3400, 0.0, 1), two = amp::PushPull::make ("EL34", 450, 450, -38, 1700, 0.0, 2);
        const double fast = 96000.0;
        const auto run = [fast] (const juce::String& power, double& lowestSupply)
        {
            auto* preset = new juce::DynamicObject();
            preset->setProperty ("chain", juce::JSON::parse ("[ " + power + " ]"));
            amp::Amp a (juce::var (preset), fast, fast, juce::File(), juce::File ("C:/no/such/folder/ir.wav"));
            a.prepare (4096, 4096);
            auto x = sine (110, 30.0, 0.5, fast);
            lowestSupply = 1.0;
            amp::Power* pa = nullptr;

            for (auto* b : amp::flatten (a.core))
                pa = pa != nullptr ? pa : dynamic_cast<amp::Power*> (b);

            for (size_t i = 0; i < x.size(); i += 96)
            {
                a.processCore (x.data() + i, 96);
                lowestSupply = std::min (lowestSupply, pa->supplyRatio());
            }

            return x;
        };
        double unused = 0, dropOne = 0, dropTwo = 0;
        const auto yOne = run (R"({ "type": "power", "tube": "EL34", "plate_v": 450, "bias_v": -38, "raa_ohms": 3400 })", unused);
        const auto yTwo = run (R"({ "type": "power", "tube": "EL34", "plate_v": 450, "bias_v": -38, "raa_ohms": 1700, "pairs": 2 })", unused);
        double worst = 0.0, peak = 0.0;

        for (size_t i = 0; i < yOne.size(); ++i)
        {
            worst = std::max (worst, std::abs (yOne[i] - yTwo[i]));
            peak = std::max (peak, std::abs (yOne[i]));
        }

        run (R"({ "type": "power", "tube": "EL34", "plate_v": 450, "bias_v": -38, "raa_ohms": 3400, "supply_ohms": 170 })", dropOne);
        run (R"({ "type": "power", "tube": "EL34", "plate_v": 450, "bias_v": -38, "raa_ohms": 1700, "pairs": 2, "supply_ohms": 170 })", dropTwo);
        const double ratio = (1 - dropTwo) / (1 - dropOne);
        check (std::abs (two.maxWatts / one.maxWatts - 2.0) < 1e-9 && worst < 1e-9 * peak && ratio > 1.6 && ratio <= 2.0,
               "two EL34 pairs into 1.7k: " + juce::String (two.maxWatts, 1) + " W = " + juce::String (two.maxWatts / one.maxWatts, 4)
                   + " x one pair into 3.4k, the same sound (" + juce::String (worst / peak, 12) + " apart), and a 170 ohm supply sags "
                   + juce::String (ratio, 2) + " x as far (B+ " + juce::String (juce::roundToInt (450 * dropOne)) + " V vs "
                   + juce::String (juce::roundToInt (450 * dropTwo)) + " V)");
    }

    const double rate = 384000.0;
    double second[2] {};

    for (int k = 0; k < 2; ++k)
    {
        const auto y = runJson (juce::String (R"([ { "type": "power", "tube": "EL34", "plate_v": 450, "bias_v": -38, "raa_ohms": 3400, "mismatch": )")
                                     + (k == 0 ? "0" : "0.1") + " } ]",
                                 sine (220, 30, 1.0, rate), rate);
        second[k] = harmonicPercent (y, 220, 2, rate);
    }

    check (second[0] < 0.01 && std::abs (second[1] - 0.95) < 0.25, "push-pull cancels even harmonics: 2nd " + juce::String (second[0], 4)
                                                                       + "% matched, " + juce::String (second[1], 2) + "% with 10% mismatch (about 0.95%)");
}

//==============================================================================
// A setting's choices in settings.json: a list, or an object of {choice: description}.
std::vector<juce::var> choiceValues (const juce::var& choices)
{
    std::vector<juce::var> values;

    if (auto* list = choices.getArray())
        values.assign (list->begin(), list->end());
    else if (auto* named = choices.getDynamicObject())
        for (auto& p : named->getProperties())
            values.push_back (p.name.toString());

    return values;
}

// settings.json (the help text the plugin shows) must describe the blocks as they are.
void settingsChecks (const juce::File& root)
{
    std::cout << "shared/settings.json against the blocks\n";
    const auto doc = loadJson (root.getChildFile ("shared/settings.json"))["blocks"];
    const auto signal = [] {
        // a note dying away from 1 V, so gates open and close and sag and bias shift move
        auto x = sine (220, 1.0, 1.0, 96000.0);

        for (size_t i = 0; i < x.size(); ++i)
            x[i] *= std::exp (-8.0 * (double) i / 96000.0);

        return x;
    }();
    const auto required = [] (const juce::String& type)
    {
        if (type == "ir") return juce::JSON::parse (R"({ "file": "no_such_file.wav" })");
        if (type == "split") return juce::JSON::parse (R"({ "paths": [ {} ] })");
        return juce::JSON::parse ("{}");
    };
    const auto block = [&required] (const juce::String& type, std::initializer_list<std::pair<juce::String, juce::var>> extra)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("type", type);

        const auto needed = required (type);  // kept alive while its properties are copied

        for (auto& p : needed.getDynamicObject()->getProperties())
            o->setProperty (p.name, p.value);

        for (auto& [k, v] : extra)
            o->setProperty (juce::Identifier (k), v);

        return juce::var (o);
    };
    const auto problem = [&signal] (const juce::var& cfg) -> juce::String
    {
        try { runChain (juce::var (juce::Array<juce::var> { cfg }), signal, 96000.0); }
        catch (const std::exception& e) { return e.what(); }
        return {};
    };

    for (auto& entry : doc.getDynamicObject()->getProperties())
    {
        const auto type = entry.name.toString();
        const auto settings = entry.value["settings"].getDynamicObject()->getProperties();

        // The names: the block's error for an unknown setting lists every name it takes.
        const auto message = problem (block (type, { { "not_a_setting", 1 } }));
        std::set<juce::String> taken, documented { "type", "id" };

        for (auto& name : juce::StringArray::fromTokens (message.fromFirstOccurrenceOf ("Allowed: ", false, false), ", ", ""))
            if (name.trim().isNotEmpty())
                taken.insert (name.trim());

        for (auto& s : settings)
            documented.insert (s.name.toString());

        juce::StringArray onlyBlock, onlyDoc;

        for (auto& n : taken)
            if (documented.count (n) == 0)
                onlyBlock.add (n);

        for (auto& n : documented)
            if (taken.count (n) == 0)
                onlyDoc.add (n);

        check (taken == documented, type + ": settings.json has the same setting names as the block"
                                        + (taken == documented ? juce::String() : " (only in the block: " + onlyBlock.joinIntoString (", ")
                                                                                       + "; only in settings.json: " + onlyDoc.joinIntoString (", ") + ")"));

        // The defaults: a block given every documented default plays exactly like one given nothing
        // (settings that belong to one curve are checked with that curve).
        std::map<juce::String, std::vector<std::pair<juce::String, juce::var>>> groups { { {}, {} } };

        // (and settings only some styles have, when the default style lacks them, with the first of those styles)
        const auto defaultStyle = doc[type.toRawUTF8()]["settings"]["style"]["default"];

        for (auto& s : settings)
            if (! s.value["default"].isVoid() && s.value["type"] != "block-list" && ! required (type).hasProperty (s.name))
            {
                const auto* styles = s.value["styles"].getArray();
                const bool otherStyle = styles != nullptr && ! styles->contains (defaultStyle);
                groups[otherStyle ? "style " + (*styles)[0].toString() : s.value["curve"].toString()].push_back ({ s.name.toString(), s.value["default"] });
            }

        for (auto& [curve, values] : groups)
        {
            auto with = block (type, {}), without = block (type, {});

            if (curve.isNotEmpty())
                for (auto* cfg : { &with, &without })
                    cfg->getDynamicObject()->setProperty (curve.startsWith ("style ") ? "style" : "curve",
                                                          curve.startsWith ("style ") ? curve.substring (6) : curve);

            for (auto& [k, v] : values)
                with.getDynamicObject()->setProperty (juce::Identifier (k), v);

            juce::String why;
            bool same = false;

            try
            {
                same = runChain (juce::var (juce::Array<juce::var> { with }), signal, 96000.0)
                       == runChain (juce::var (juce::Array<juce::var> { without }), signal, 96000.0);
            }
            catch (const std::exception& e) { why = e.what(); }

            check (same, type + (curve.isNotEmpty() ? " (curve " + curve + ")" : juce::String()) + ": the documented defaults are the block's own"
                             + (why.isNotEmpty() ? ": " + why : juce::String()));
        }

        // Every documented choice works.
        int choicesTried = 0;
        juce::StringArray broken;

        for (auto& s : settings)
            for (auto& choice : choiceValues (s.value["choices"]))
            {
                auto cfg = block (type, { { s.name.toString(), choice } });

                if (s.value["curve"].toString().isNotEmpty())
                    cfg.getDynamicObject()->setProperty ("curve", s.value["curve"]);

                ++choicesTried;

                if (const auto why = problem (cfg); why.isNotEmpty())
                    broken.add (s.name.toString() + " = " + choice.toString() + ": " + why);
            }

        if (choicesTried > 0)
            check (broken.isEmpty(), type + ": all " + juce::String (choicesTried) + " documented choices work"
                                         + (broken.isEmpty() ? juce::String() : " (" + broken.joinIntoString ("; ") + ")"));
    }

    const auto names = [] (const juce::var& choices)
    {
        juce::StringArray a;

        for (auto& v : choiceValues (choices))
            a.add (v.toString());

        a.sort (false);
        return a;
    };
    auto triodes = amp::triodeNames(), pentodes = amp::pentodeNames();
    triodes.sort (false);
    pentodes.sort (false);
    check (names (doc["gain"]["settings"]["tube"]["choices"]) == triodes && names (doc["power"]["settings"]["tube"]["choices"]) == pentodes,
           "the tube lists are the same as the code's");
}

//==============================================================================
// Every preset against its recording: a change that is not meant to change the sound must not.
const double referenceSeconds = 0.3;

std::vector<juce::File> referencePresets (const juce::File& root)
{
    auto files = root.getChildFile ("presets").findChildFiles (juce::File::findFiles, false, "*.json");
    files.addArray (root.getChildFile ("tests/presets").findChildFiles (juce::File::findFiles, false, "*.json"));
    files.sort();
    return { files.begin(), files.end() };
}

std::vector<float> renderReference (const juce::File& presetFile)
{
    amp::Engine::Options options;
    options.preset = loadJson (presetFile);
    options.presetFolder = presetFile.getParentDirectory();
    options.irOverride = juce::File ("C:/no/such/folder/ir.wav");  // always the built-in test cab, whatever audio/ holds
    options.sampleRate = 48000.0;
    options.maxBlock = 256;
    options.factorLog2 = 3;
    options.fixedLevel = 1.0;  // the amp's own volts, no auto level
    amp::Engine engine (options);
    auto x = amp::makeLevelRiff (48000.0);
    x.resize ((size_t) (referenceSeconds * 48000.0));

    for (size_t i = 0; i < x.size(); i += 256)
        engine.process (x.data() + i, (int) std::min ((size_t) 256, x.size() - i));

    return { x.begin(), x.end() };
}

void referenceChecks (const juce::File& root)
{
    std::cout << "Every preset against its reference recording (tests/reference, " << referenceSeconds << " s of the level riff)\n";

    for (auto& file : referencePresets (root))
    {
        const auto refFile = root.getChildFile ("tests/reference/" + file.getFileNameWithoutExtension() + ".f32");
        juce::MemoryBlock data;

        if (! refFile.loadFileAsData (data))
        {
            check (false, file.getFileName() + ": no recording. Make one: EngineTest record");
            continue;
        }

        std::vector<float> ref (data.getSize() / sizeof (float));
        std::memcpy (ref.data(), data.getData(), ref.size() * sizeof (float));

        try
        {
            const auto now = renderReference (file);
            float peak = 0.0f, worst = 0.0f;

            for (size_t i = 0; i < std::min (now.size(), ref.size()); ++i)
            {
                peak = std::max (peak, std::abs (ref[i]));
                worst = std::max (worst, std::abs (now[i] - ref[i]));
            }

            const double db = juce::Decibels::gainToDecibels ((double) worst / std::max (1e-30f, peak), -300.0);
            check (now.size() == ref.size() && db < -100.0, file.getFileName() + ": " + juce::String (juce::roundToInt (db)) + " dB from its recording");
        }
        catch (const std::exception& e)
        {
            check (false, file.getFileName() + ": " + e.what());
        }
    }
}

int record (const juce::File& root)
{
    const auto folder = root.getChildFile ("tests/reference");
    folder.createDirectory();

    for (auto& file : referencePresets (root))
    {
        const auto y = renderReference (file);
        const auto out = folder.getChildFile (file.getFileNameWithoutExtension() + ".f32");
        out.replaceWithData (y.data(), y.size() * sizeof (float));
        std::cout << "recorded " << out.getFullPathName() << "\n";
    }

    return 0;
}

//==============================================================================
// Test audio: a 10 s fake guitar riff made with the Karplus-Strong plucked-string method, and the fake 4x12 cab.
void writeWav (const juce::File& file, const std::vector<double>& x)
{
    juce::AudioBuffer<float> buffer (1, (int) x.size());

    for (size_t i = 0; i < x.size(); ++i)
        buffer.setSample (0, (int) i, (float) x[i]);

    file.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
    auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (48000.0).withNumChannels (1).withBitsPerSample (24));

    if (writer == nullptr)
        throw std::runtime_error ("can not write " + file.getFullPathName().toStdString());

    writer->writeFromAudioSampleBuffer (buffer, 0, buffer.getNumSamples());
}

std::vector<double> pluck (int midi, double hold, juce::Random& rng, double decay, double bright)
{
    // One plucked string: a triangle (the string pulled aside by the pick) runs around a delay loop that slowly smooths it.
    const double rate = 48000.0, freq = 440 * std::pow (2.0, (midi - 69) / 12.0);
    const int period = std::max (2, (int) std::round (rate / freq - 0.5));
    const int n = (int) ((hold + 0.03) * rate);
    std::vector<double> y ((size_t) n + 1, 0.0);
    const double pickPoint = 0.5 - 0.4 * bright;  // nearer the bridge = more highs
    std::vector<double> burst ((size_t) period);
    double mean = 0.0;

    for (int i = 0; i < period; ++i)
    {
        const double pos = (double) i / period;
        burst[(size_t) i] = (pos < pickPoint ? pos / pickPoint : (1 - pos) / (1 - pickPoint)) + 0.25 * (rng.nextDouble() * 2 - 1);
        mean += burst[(size_t) i] / period;
    }

    for (int i = 0; i < period; ++i)
        y[(size_t) i + 1] = burst[(size_t) i] - mean;

    for (int i = period + 1; i <= n; ++i)
        y[(size_t) i] = decay * 0.5 * (y[(size_t) (i - period)] + y[(size_t) (i - period - 1)]);

    y.erase (y.begin());
    const int fade = (int) (0.03 * rate);  // the hand stops the string

    for (int i = 0; i < fade; ++i)
        y[y.size() - (size_t) fade + (size_t) i] *= 1.0 - (double) i / (fade - 1);

    return y;
}

int makeAudio (const juce::File& root)
{
    struct Style { double decay, bright, strum; };
    const Style ring { 0.998, 0.6, 0.012 }, mute { 0.93, 0.3, 0.004 }, lead { 0.997, 0.7, 0.0 };
    struct Event { double t0; std::vector<int> notes; double duration; Style style; };
    std::vector<Event> events { { 0.0, { 40, 47, 52, 56, 59, 64 }, 2.0, ring } };

    for (int i = 0; i < 4; ++i)
        events.push_back ({ 2.0 + i * 0.25, { 40, 47 }, 0.25, mute });

    events.push_back ({ 3.0, { 43, 50, 55 }, 0.5, ring });
    events.push_back ({ 3.5, { 45, 52, 57 }, 0.5, ring });

    for (int i = 0; i < 4; ++i)
        events.push_back ({ 4.0 + i * 0.25, { 40, 47 }, 0.25, mute });

    events.push_back ({ 5.0, { 50, 57, 62 }, 0.5, ring });
    events.push_back ({ 5.5, { 48, 55, 60 }, 0.5, ring });
    const int leadNotes[] { 64, 67, 69, 71, 74, 76 };

    for (int i = 0; i < 6; ++i)
        events.push_back ({ 6.0 + i * 0.25, { leadNotes[i] }, 0.25, lead });

    events.push_back ({ 7.5, { 40, 47, 52 }, 2.0, ring });

    const double rate = 48000.0;
    std::vector<double> out ((size_t) (10 * rate), 0.0);
    juce::Random rng (1);

    for (auto& e : events)
        for (size_t k = 0; k < e.notes.size(); ++k)
        {
            const double offset = (double) k * e.style.strum;
            const auto note = pluck (e.notes[k], e.duration - offset, rng, e.style.decay, e.style.bright);
            const double gain = 0.8 + 0.2 * rng.nextDouble();
            const auto start = (size_t) ((e.t0 + offset) * rate);

            for (size_t i = 0; i < note.size() && start + i < out.size(); ++i)
                out[start + i] += note[i] * gain;
        }

    // The pickup and cable: a small peak around 3.5 kHz, then the highs fall away fast.
    auto pickup = amp::Biquad::make ("lowpass", 3500, rate, 1.2, 0, rate);
    double peak = 0.0;

    for (auto& v : out)
    {
        v = pickup.tick (v);
        peak = std::max (peak, std::abs (v));
    }

    for (auto& v : out)
        v *= 0.5 / peak;  // peak at about -6 dBFS, like a real DI track

    const auto audio = root.getChildFile ("audio");
    audio.createDirectory();
    writeWav (audio.getChildFile ("test_di.wav"), out);
    writeWav (audio.getChildFile ("fake_4x12.wav"), amp::makeFakeCabIr());
    std::cout << "wrote " << audio.getChildFile ("test_di.wav").getFullPathName() << " and fake_4x12.wav\n";
    return 0;
}

//==============================================================================
int render (const juce::StringArray& args)
{
    juce::ScopedNoDenormals noDenormals;  // as the plugin's processBlock: tiny dying numbers would make the CPU time wrong
    const juce::File presetFile (args[1]);
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (juce::File (args[2])));

    if (reader == nullptr)
        throw std::runtime_error ("can not read " + args[2].toStdString() + " (make it: EngineTest make-audio)");

    juce::AudioBuffer<float> input ((int) reader->numChannels, (int) reader->lengthInSamples);
    reader->read (&input, 0, input.getNumSamples(), 0, true, true);
    std::vector<double> x ((size_t) input.getNumSamples(), 0.0);

    // The amp is mono: the average of the channels.
    for (int i = 0; i < input.getNumSamples(); ++i)
    {
        double sum = 0.0;

        for (int ch = 0; ch < input.getNumChannels(); ++ch)
            sum += (double) input.getSample (ch, i);

        x[(size_t) i] = sum / input.getNumChannels();
    }

    amp::Engine::Options options;
    options.preset = loadJson (presetFile);
    options.presetFolder = presetFile.getParentDirectory();
    options.sampleRate = reader->sampleRate;
    options.factorLog2 = args.size() > 4 ? args[4].getIntValue() : 3;
    options.maxBlock = args.size() > 5 ? args[5].getIntValue() : 256;

    const auto buildStart = juce::Time::getMillisecondCounterHiRes();
    amp::Engine engine (options);
    const auto buildMs = juce::Time::getMillisecondCounterHiRes() - buildStart;

    const auto start = juce::Time::getMillisecondCounterHiRes();

    for (size_t i = 0; i < x.size(); i += (size_t) options.maxBlock)
        engine.process (x.data() + i, (int) std::min ((size_t) options.maxBlock, x.size() - i));

    const auto ms = juce::Time::getMillisecondCounterHiRes() - start;
    const double seconds = (double) x.size() / reader->sampleRate;

    std::cout << engine.amp.name << "\n";

    for (auto& line : engine.amp.report)
        std::cout << "   " << line << "\n";

    std::cout << "   built in " << juce::roundToInt (buildMs) << " ms, latency " << engine.latencySamples()
              << " samples, output level " << juce::Decibels::gainToDecibels (engine.makeup) << " dB\n"
              << "   " << seconds << " s of audio in " << ms / 1000.0 << " s = "
              << 100.0 * ms / 1000.0 / seconds << "% of one CPU core\n";

    juce::AudioBuffer<float> output (1, (int) x.size());

    for (size_t i = 0; i < x.size(); ++i)
        output.setSample (0, (int) i, (float) x[i]);

    const juce::File outFile (args[3]);
    outFile.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (outFile);
    auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (reader->sampleRate)
                                                                              .withNumChannels (1)
                                                                              .withBitsPerSample (32)
                                                                              .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));

    if (writer == nullptr)
        throw std::runtime_error ("can not write " + args[3].toStdString());

    writer->writeFromAudioSampleBuffer (output, 0, output.getNumSamples());
    return 0;
}
}

int main (int argc, char* argv[])
{
    juce::StringArray args;

    for (int i = 1; i < argc; ++i)
        args.add (argv[i]);

    std::cout << std::unitbuf;
    const juce::File root = args.size() > 1 && args[0] != "render" ? juce::File (juce::File::getCurrentWorkingDirectory().getChildFile (args[1]))
                                                                   : juce::File::getCurrentWorkingDirectory();

    try
    {
        if (args.size() >= 1 && args[0] == "body")  // only the body checks
        {
            bodyChecks();
            return failures == 0 ? 0 : 1;
        }

        if (args.size() >= 1 && args[0] == "reed")  // only the reed checks
        {
            reedChecks();
            return failures == 0 ? 0 : 1;
        }

        if (args.size() >= 1 && args[0] == "mouth")  // only the mouth checks
        {
            mouthChecks();
            return failures == 0 ? 0 : 1;
        }

        if (args.size() >= 1 && args[0] == "bow")  // only the bow checks (quicker while working on it)
        {
            bowChecks();
            mouthChecks();
            mouthChecks();
            return failures == 0 ? 0 : 1;
        }

        if (args.size() >= 1 && args[0] == "check")
        {
            toneStackChecks();
            triodeChecks();
            cathodeChecks();
            rectifierPartsChecks();
            circuitStageChecks();
            voxPartsChecks();
            feedbackChecks();
            couplingChecks();
            powerChecks();
            preampSupplyChecks();
            transformerChecks();
            speakerChecks();
            tremoloChecks();
            biasShiftChecks();
            linearTwinChecks();
            stringsChecks();
            restringChecks();
            bowChecks();
            mouthChecks();
            mouthStartCheck (root);
            mouthMovingCheck();
            reedChecks();
            bodyChecks();
            roomChecks (root);
            settingsChecks (root);
            referenceChecks (root);
            std::cout << (failures == 0 ? "All passed\n" : juce::String (failures) + " failed\n");
            return failures == 0 ? 0 : 1;
        }

        if (args.size() >= 1 && args[0] == "record")
            return record (root);

        if (args.size() >= 1 && args[0] == "make-audio")
            return makeAudio (root);

        if (args.size() >= 4 && args[0] == "render")
            return render (args);

        if (args.size() >= 2 && args[0] == "levels")
        {
            // A sine through a preset's core at 384 kHz: each block's highest and lowest output over the last 0.3 s
            // (shows where it clips, and which side first), and what the block says about itself.
            const double rate = 384000.0, hz = args.size() >= 3 ? args[2].getDoubleValue() : 110.0;
            const double volts = args.size() >= 4 ? args[3].getDoubleValue() : 0.5;
            const auto file = juce::File::getCurrentWorkingDirectory().getChildFile (args[1]);
            amp::Amp a (loadJson (file), rate, rate, file.getParentDirectory(), juce::File ("C:/no/such/folder/ir.wav"));
            a.prepare (4096, 4096);
            const auto blocks = amp::flatten (a.core);
            std::vector<std::vector<float>> probes (blocks.size());

            std::vector<std::vector<float>> supplies (blocks.size());

            for (size_t i = 0; i < blocks.size(); ++i)
            {
                blocks[i]->probe = &probes[i];

                if (auto* power = dynamic_cast<amp::Power*> (blocks[i]))
                    power->supplyProbe = &supplies[i];
            }

            auto x = sine (hz, volts, 0.6, rate);

            for (size_t i = 0; i < x.size(); i += 4096)
                a.processCore (x.data() + i, (int) std::min ((size_t) 4096, x.size() - i));

            std::cout << "a " << hz << " Hz sine at " << volts << " V peak (highest / lowest output over the last 0.3 s):\n";

            for (size_t i = 0; i < blocks.size(); ++i)
            {
                const auto& p = probes[i];
                const auto from = p.begin() + (std::ptrdiff_t) (p.size() / 2);
                std::cout << "  " << (blocks[i]->type + " " + blocks[i]->id).paddedRight (' ', 24) << juce::String (*std::max_element (from, p.end()), 2).paddedLeft (' ', 9)
                          << juce::String (*std::min_element (from, p.end()), 2).paddedLeft (' ', 10) << "   " << blocks[i]->describe() << "\n";

                if (const auto& s = supplies[i]; ! s.empty())
                {
                    const auto half = s.begin() + (std::ptrdiff_t) (s.size() / 2);
                    std::cout << "      supply: first " << juce::String (s.front(), 4) << " of plate_v, over the last 0.3 s lowest "
                              << juce::String (*std::min_element (half, s.end()), 4) << ", average "
                              << juce::String (std::accumulate (half, s.end(), 0.0) / (double) (s.end() - half), 4) << "\n";
                }
            }

            return 0;
        }
    }
    catch (const std::exception& e)
    {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }

    std::cerr << "usage: EngineTest check|record|make-audio [repo folder]\n"
                 "       EngineTest render <preset.json> <in.wav> <out.wav> [factorLog2] [blockSize]\n";
    return 2;
}
