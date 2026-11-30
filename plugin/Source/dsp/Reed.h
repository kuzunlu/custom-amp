#pragma once

#include "Blocks.h"
#include "Player.h"

namespace amp
{

// Reed: your playing blows a clarinet. Your level is the blowing pressure (rising in swell_s, falling no faster than
// release_s, like the bow's; in dB from mute_db = none to 0.5 V = `breath`), your note sets the bore's length (it follows slides and new notes), a hand on the strings
// stops it.
//
// The physics (McIntyre, Schumacher and Woodhouse 1983; the dimensionless reed of Kergomard): a single reed on a
// cylindrical bore. Pressures are in units of the pressure that shuts the reed. The air through the gap between reed and
// mouthpiece follows Bernoulli, and the gap closes as the pressure across it grows:
//   flow = zeta (1 - d) sqrt (|d|) sign (d), d = blowing pressure - the pressure in the mouthpiece; 0 once d >= 1 (shut),
// zeta = `embouchure` (how far the lips let the reed open). In the bore, flow = the wave going in minus the wave coming
// back (in units of the bore's wave impedance), so every sample the pressure is SOLVED (a safe Newton search: for zeta
// under 1 there is one answer). The bore: closed at the reed, open at the bell, where the wave comes back upside down,
// a little weaker (bell_loss_db per round trip) and duller (the per-note 1-pole of restring, bore_tone_hz): it sounds
// at a quarter wavelength, so mostly ODD harmonics (the clarinet's hollow tone). Theory for a lossless bore: it starts
// to sound at a blowing pressure of 1/3 and the reed starts to beat (slap shut every cycle: the buzz) at 1/2.
// Out: the air flow at the bell (the wave arriving minus its reflection) radiated as its rate of change (6 dB per octave
// up, as from any small opening), about 0.5 V at full breath.
class Reed final : public Block
{
public:
    Reed (const Cfg& cfg, const BuildContext& ctx);

    void process (double* x, int n) noexcept override;
    void reset() noexcept override;
    juce::String describe() const override;

    // The mouthpiece's pressure for a blowing pressure and the wave coming back (both in units of the closing pressure).
    static double solve (double blow, double back, double zeta, double guess) noexcept;

    double blowNow() const noexcept { return blowing; }  // for the checks
    long long samples = 0, shutSamples = 0;              // for the checks: samples played, of them with the reed shut

private:
    double readLine (const std::vector<double>& line, double back) const noexcept;
    void update() noexcept;

    double rate = 48000, ratio = 1, breath = 0.5, zeta = 0.3, lossDb = 1.0, toneHz = 1500, mix = 1, muteDb = -60;
    double swell = 0, fall = 0, level = 0, blow = 0, blowing = 0, pressure = 0;
    Player player;
    std::vector<double> toBell, fromBell;
    int write = 0;
    double readBell = 0, readBack = 0, stepBell = 0, stepBack = 0;
    int rampLeft = 0, every = 48, untilUpdate = 0;
    double pole = 0, gain = 0, smooth = 0, radiate = 1, lastFlow = 0;
    double notePeriod = 0, followed = 0, follow = 0, lastReport = 0;
    bool pending = false, playing = false, stopped = false;
};

} // namespace amp
