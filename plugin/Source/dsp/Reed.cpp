#include "Reed.h"
#include "Restring.h"

namespace amp
{

Reed::Reed (const Cfg& cfg, const BuildContext& ctx)
    : Block (cfg, { "transpose", "breath", "embouchure", "swell_s", "release_s", "bell_loss_db", "bore_tone_hz", "mix", "mute_db" })
{
    rate = ctx.rate;
    const double transpose = cfg.number ("transpose", 0.0);
    breath = cfg.number ("breath", 0.5);
    zeta = cfg.number ("embouchure", 0.3);
    const double swellS = cfg.number ("swell_s", 0.05), releaseS = cfg.number ("release_s", 2.0);
    lossDb = cfg.number ("bell_loss_db", 1.0);
    toneHz = cfg.number ("bore_tone_hz", 1500.0);
    mix = cfg.number ("mix", 1.0);

    if (std::abs (transpose) > 24)
        throw PresetError ("reed: transpose must be from -24 to 24, got " + juce::String (transpose));

    if (breath < 0 || breath > 2 || zeta <= 0 || zeta >= 1)
        throw PresetError ("reed: breath must be from 0 to 2 and embouchure above 0 and under 1");

    if (swellS <= 0 || releaseS <= 0 || lossDb <= 0 || toneHz <= 0 || toneHz >= ctx.checkRate / 2)
        throw PresetError ("reed: swell_s, release_s and bell_loss_db must be above 0 and bore_tone_hz between 0 and half the sample rate");

    if (mix < 0 || mix > 1)
        throw PresetError ("reed: mix must be from 0 to 1, got " + juce::String (mix));

    ratio = std::pow (2.0, -transpose / 12);
    muteDb = cfg.number ("mute_db", -60.0);
    player.prepare (rate, dbToGain (muteDb), 192, 2.5, true);
    every = std::max (1, juce::roundToInt (rate / 1000));
    follow = 1 - std::exp (-every / (0.01 * rate));
    swell = 1 - std::exp (-1 / (swellS * rate));
    fall = std::exp (-1 / (releaseS * rate));
    radiate = 0.25 * rate / (2 * juce::MathConstants<double>::pi * 1000);  // the change per sample, as at 1 kHz: x 0.25

    const double longest = rate / 57.0 * ratio / 4;  // a quarter of the lowest note's period (the Player's lowest is 60 Hz)
    toBell.assign ((size_t) longest + 8, 0.0);
    fromBell.assign ((size_t) longest + 8, 0.0);
}

void Reed::reset() noexcept
{
    player.reset();
    std::fill (toBell.begin(), toBell.end(), 0.0);
    std::fill (fromBell.begin(), fromBell.end(), 0.0);
    write = rampLeft = untilUpdate = 0;
    readBell = readBack = stepBell = stepBack = 0.0;
    pole = gain = smooth = level = blow = blowing = pressure = lastFlow = 0.0;
    notePeriod = followed = lastReport = 0.0;
    pending = playing = stopped = false;
    samples = shutSamples = 0;
}

double Reed::solve (double blow, double back, double zeta, double guess) noexcept
{
    // The mouthpiece pressure x: x - 2 back = flow (blow - x). The flow is at most zeta 2 / (3 sqrt 3) (at d = 1/3),
    // so x lies between min (2 back, blow) and 2 back + that; there the left side minus the right rises with x.
    const auto flow = [zeta] (double d, double& slope)
    {
        if (d >= 1)
        {
            slope = 0;
            return 0.0;
        }

        const double r = std::sqrt (std::abs (d)) + 1e-12;
        slope = d >= 0 ? zeta * ((1 - d) / (2 * r) - r) : zeta * (r + (1 - d) / (2 * r));
        return d >= 0 ? zeta * (1 - d) * r : -zeta * (1 - d) * r;
    };

    double lo = std::min (2 * back, blow), hi = 2 * back + zeta * 0.3849 + 1e-9;
    double x = juce::jlimit (lo, hi, guess);

    for (int i = 0; i < 40; ++i)
    {
        double slope = 0;
        const double g = x - 2 * back - flow (blow - x, slope), dg = 1 + slope;  // d/dx of -flow (blow - x) = slope

        (g < 0 ? lo : hi) = x;

        if (std::abs (g) < 1e-13 || hi - lo < 1e-13)
            break;

        const double next = x - g / dg;
        x = dg > 0 && next > lo && next < hi ? next : 0.5 * (lo + hi);  // Newton when it stays inside, else halve
    }

    return x;
}

double Reed::readLine (const std::vector<double>& line, double back) const noexcept
{
    const int size = (int) line.size();
    double from = write - back;
    from += from < 0 ? size : 0;
    const auto k = (int) from;
    const double frac = from - k;
    return line[(size_t) k] * (1 - frac) + line[(size_t) ((k + 1) % size)] * frac;
}

void Reed::update() noexcept
{
    followed += follow * (notePeriod - followed);
    // A quarter-wave bore: the wave's round trip (reed -> bell -> reed) is half the note's period.
    const double trip = juce::jlimit (8.0, 2.0 * ((double) toBell.size() - 4), 0.5 * followed * ratio);
    const double w = 2 * juce::MathConstants<double>::pi / trip;
    const double sustainS = 60 * trip / (rate * lossDb);  // bell_loss_db every round trip: 60 dB in this many s
    pole = tonePole (trip, rate, sustainS, toneHz);
    const double keep = std::exp (-3 * std::log (10.0) * trip / (rate * (stopped ? 0.05 : sustainS)));  // stopped: 60 dB in 50 ms
    gain = std::min (1.0, keep / lowpassLevel (w, pole));
    // (lowpassDelay is the 1-pole's delay at the loop's own frequency w; the bore sounds at half of it, close enough
    // for a 1-pole far above the note.)
    const double bell = std::max (1.0, 0.5 * trip - lowpassDelay (w, pole)), back = std::max (1.0, 0.5 * trip);

    if (readBell == 0)
    {
        readBell = bell;
        readBack = back;
        stepBell = stepBack = 0;
    }
    else
    {
        stepBell = (bell - readBell) / every;
        stepBack = (back - readBack) / every;
    }

    rampLeft = every;
}

void Reed::process (double* x, int n) noexcept
{
    const int size = (int) toBell.size();

    for (int i = 0; i < n; ++i)
    {
        const double in = x[i];

        // The player (not physics): a pick attack, then the same note twice in a row = a new note; otherwise follow.
        const bool found = player.hear (in);

        if (player.attacked())
        {
            pending = true;
            lastReport = 0.0;
        }

        if (found)
        {
            const double p = player.period();

            if (! pending)
                notePeriod = p;
            else if (lastReport > 0 && std::abs (p / lastReport - 1) < 0.03)
            {
                pending = false;
                notePeriod = followed = p;
                stopped = false;
                untilUpdate = 0;

                if (! playing)
                    readBell = 0;  // the first note: start the reads where they belong

                playing = true;
            }
            else
                lastReport = p;
        }

        if (playing && ! stopped && player.isStopped())
        {
            stopped = true;  // a hand on the strings: the breath stops, the bore is damped
            untilUpdate = 0;
        }

        // The breath follows your level: it rises in swell_s, falls no faster than release_s.
        level = std::max (std::abs (in), level * fall);
        blow = stopped || ! playing ? 0.0 : blow + swell * (level - blow);
        // Your level in dB between mute_db (no breath) and 0.5 V (`breath`): NOT physics, it stands in for the player, who
        // blows a quiet note softer but still makes it speak (linear in volts, a 0.13 V note blew 0.16 of 0.6: silent).
        blowing = blow > 0 ? breath * juce::jlimit (0.0, 1.2, (20 * std::log10 (blow) - muteDb) / (20 * std::log10 (0.5) - muteDb)) : 0.0;

        double out = 0.0;

        if (playing)
        {
            if (--untilUpdate <= 0)
            {
                untilUpdate = every;
                update();
            }

            if (rampLeft > 0)
            {
                readBell += stepBell;
                readBack += stepBack;
                --rampLeft;
            }

            // At the bell: the wave arriving, its reflection (upside down, weaker, duller), and what leaves: the air
            // flow there (arriving minus reflected), radiated as its rate of change (like a loudspeaker cone's air).
            const double arriving = readLine (toBell, readBell);
            smooth += (1 - pole) * (arriving - smooth);
            const double reflected = -gain * smooth, flow = arriving - reflected;
            out = radiate * (flow - lastFlow);
            lastFlow = flow;

            // At the reed: the wave coming back, the mouthpiece pressure solved, the new wave into the bore.
            const double back = readLine (fromBell, readBack);
            pressure = solve (blowing, back, zeta, pressure);
            ++samples;
            shutSamples += blowing - pressure >= 1 ? 1 : 0;
            toBell[(size_t) write] = pressure - back;
            fromBell[(size_t) write] = reflected;
            write = (write + 1) % size;
        }

        x[i] = (1 - mix) * in + mix * out;
    }
}

juce::String Reed::describe() const
{
    return "reed: breath " + juce::String (breath, 2) + " at 0.5 V (sounds from about 0.33, buzzes from 0.5), embouchure " + juce::String (zeta, 2);
}

} // namespace amp
