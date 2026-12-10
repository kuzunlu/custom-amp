#include "Curves.h"

#include <functional>
#include <map>
#include <mutex>

namespace amp
{

std::vector<double> numpyArange (double start, double stop, double step)
{
    // NumPy fills arange as start + i * delta, with delta = (start + step) - start.
    const auto n = (size_t) std::ceil ((stop - start) / step);
    std::vector<double> values (n);
    const double delta = (start + step) - start;

    for (size_t i = 0; i < n; ++i)
        values[i] = i == 0 ? start : (i == 1 ? start + step : start + (double) i * delta);

    return values;
}

static double softnessToPower (double softness)
{
    return std::pow (2.0, 3 * (1 - softness));  // 0 = nearly hard corner, 1 = very soft corner
}

Curve makeCustomCurve (double top, double topSoftness, double bottom, double bottomSoftness)
{
    if (top <= 0 || bottom <= 0)
        throw PresetError ("custom curve: top and bottom must be above 0");

    if (topSoftness < 0 || topSoftness > 1)
        throw PresetError ("custom curve: top_softness must be from 0 to 1, got " + juce::String (topSoftness));

    if (bottomSoftness < 0 || bottomSoftness > 1)
        throw PresetError ("custom curve: bottom_softness must be from 0 to 1, got " + juce::String (bottomSoftness));

    Curve c;
    c.kind = Curve::Kind::custom;
    c.top = top;
    c.bottom = bottom;
    c.topPower = softnessToPower (topSoftness);
    c.bottomPower = softnessToPower (bottomSoftness);
    return c;
}

//==============================================================================
// Koren's triode model numbers (N. Koren, "Improved VT models for SPICE simulations", 1996).
struct TriodeModel { double mu, ex, kg1, kp, kvb; };

static const std::map<juce::String, TriodeModel>& triodes()
{
    static const std::map<juce::String, TriodeModel> tubes {
        { "12AX7", { 100.0, 1.4, 1060.0, 600.0, 300.0 } },
        { "12AT7", { 60.0, 1.35, 460.0, 300.0, 300.0 } },
        { "12AU7", { 21.5, 1.3, 1180.0, 84.0, 300.0 } },
    };
    return tubes;
}

juce::StringArray triodeNames() { return { "12AX7", "12AT7", "12AU7" }; }

static double korenPlateCurrent (double vp, double vg, const TriodeModel& p)
{
    const double e1 = vp / p.kp * softplus (p.kp * (1 / p.mu + vg / std::sqrt (p.kvb + vp * vp)));
    return 2 * std::pow (std::max (e1, 0.0), p.ex) / p.kg1;
}

// Plate voltage for one grid voltage: where the tube's current meets the plate resistor's load line.
static double triodePlateVoltage (double vg, const TriodeModel& p, double plateV, double plateOhms)
{
    vg = vg - (1 - gridSlope) * gridKneeV * softplus (vg / gridKneeV);
    double lo = 0.0, hi = plateV;

    for (int i = 0; i < 60; ++i)  // halve the range 60 times: far more exact than needed
    {
        const double mid = (lo + hi) / 2;

        if (mid + plateOhms * korenPlateCurrent (mid, vg, p) > plateV)
            hi = mid;
        else
            lo = mid;
    }

    return (lo + hi) / 2;
}

// The current with a cathode resistor and no bypass capacitor: the cathode rises with the current (vk = I Rk), so the
// tube sees less grid and plate voltage. vg = grid against ground. The tube's current falls as I rises (both of its
// voltages fall), so I - current (I) rises: one answer, found by halving.
static double triodeCathodeCurrent (double vg, const TriodeModel& p, double plateV, double plateOhms, double cathodeOhms)
{
    double lo = 0.0, hi = plateV / (plateOhms + cathodeOhms);

    for (int i = 0; i < 60; ++i)
    {
        const double mid = (lo + hi) / 2;
        const double vgk = vg - mid * cathodeOhms;
        const double grid = vgk - (1 - gridSlope) * gridKneeV * softplus (vgk / gridKneeV);

        if (mid > korenPlateCurrent (plateV - mid * (plateOhms + cathodeOhms), grid, p))
            hi = mid;
        else
            lo = mid;
    }

    return (lo + hi) / 2;
}

static Curve makeCathodeCurve (const TriodeModel& p, double plateV, double plateOhms, double cathodeOhms, TriodeInfo& info)
{
    const double step = 0.01;
    // The cathode follows the grid up (like a cathode follower) until the plate runs out of voltage, at about
    // plateV Rk / (Rp + Rk): the table reaches 30 V past that.
    const double top = plateV * cathodeOhms / (plateOhms + cathodeOhms) + 30.0;
    const auto grid = numpyArange (-60.0, top + step, step);
    const double i0 = triodeCathodeCurrent (0.0, p, plateV, plateOhms, cathodeOhms);
    const double dv = 1e-3;
    const double gain = (triodeCathodeCurrent (dv, p, plateV, plateOhms, cathodeOhms)
                         - triodeCathodeCurrent (-dv, p, plateV, plateOhms, cathodeOhms)) * plateOhms / (2 * dv);

    if (gain <= 0)
        throw PresetError ("triode: the tube is cut off with this cathode resistor (no gain)");

    Curve c;
    c.kind = Curve::Kind::table;
    c.tablePerVolt = 1 / step;
    c.tableLo = grid.front();
    c.table.resize (grid.size());

    for (size_t i = 0; i < grid.size(); ++i)
        c.table[i] = (triodeCathodeCurrent (grid[i], p, plateV, plateOhms, cathodeOhms) - i0) * plateOhms / gain;

    // Grid current starts where the grid reaches the cathode: vg = I (vg) Rk. vg - I (vg) Rk rises with vg (the
    // resistor's feedback keeps dI / dvg under 1 / Rk), so halving finds it.
    double lo = 0.0, hi = top;

    for (int i = 0; i < 60; ++i)
    {
        const double mid = (lo + hi) / 2;
        (mid - triodeCathodeCurrent (mid, p, plateV, plateOhms, cathodeOhms) * cathodeOhms > 0 ? hi : lo) = mid;
    }

    info.plateV = plateV - i0 * plateOhms;
    info.plateMa = i0 * 1000;
    info.gain = gain;
    info.cathodeV = i0 * cathodeOhms;
    info.lowGain = gain;
    info.top = (lo + hi) / 2;
    return c;
}

Curve makeTriodeCurve (const juce::String& tube, double plateV, double plateOhms, double biasV, TriodeInfo& info,
                       double cathodeOhms, bool bypassed)
{
    auto found = triodes().find (tube);

    if (found == triodes().end())
        throw PresetError ("unknown tube '" + tube + "'. Use one of: " + triodeNames().joinIntoString (", "));

    if (cathodeOhms < 0)
        throw PresetError ("triode cathode_ohms must be 0 (fixed bias) or more, got " + juce::String (cathodeOhms));

    if (cathodeOhms == 0 && biasV >= 0)
        throw PresetError ("triode bias_v must be below 0 (the grid sits below the cathode), got " + juce::String (biasV));

    // The table takes a few ms to work out, and the plugin rebuilds the amp on every edit, so keep the tables.
    static std::mutex cacheLock;
    static std::map<std::string, std::pair<Curve, TriodeInfo>> cache;
    const auto key = juce::String::formatted ("%s %.17g %.17g %.17g %.17g %d", tube.toRawUTF8(), plateV, plateOhms, biasV,
                                              cathodeOhms, bypassed ? 1 : 0).toStdString();

    {
        const std::lock_guard<std::mutex> lock (cacheLock);

        if (auto hit = cache.find (key); hit != cache.end())
        {
            info = hit->second.second;
            return hit->second.first;
        }
    }

    const auto& p = found->second;

    if (cathodeOhms > 0 && ! bypassed)
    {
        Curve c = makeCathodeCurve (p, plateV, plateOhms, cathodeOhms, info);
        const std::lock_guard<std::mutex> lock (cacheLock);

        if (cache.size() > 200)
            cache.clear();

        cache[key] = { c, info };
        return c;
    }

    // Bypassed: the cathode sits at the voltage its resistor gives (the grid at 0 V), so the tube works as with a fixed
    // bias of minus that, between the cathode and the plate supply.
    double cathodeV = 0.0, lowGain = 0.0;

    if (cathodeOhms > 0)
    {
        const double dv = 1e-3;
        lowGain = (triodeCathodeCurrent (dv, p, plateV, plateOhms, cathodeOhms)
                   - triodeCathodeCurrent (-dv, p, plateV, plateOhms, cathodeOhms)) * plateOhms / (2 * dv);
        cathodeV = triodeCathodeCurrent (0.0, p, plateV, plateOhms, cathodeOhms) * cathodeOhms;
        biasV = -cathodeV;
        plateV -= cathodeV;
    }

    const double step = 0.01;
    const auto grid = numpyArange (biasV - 60.0, biasV + 30.0 + step, step);
    const double v0 = triodePlateVoltage (biasV, p, plateV, plateOhms);
    const double dv = 1e-3;
    const double up = triodePlateVoltage (biasV + dv, p, plateV, plateOhms);
    const double down = triodePlateVoltage (biasV - dv, p, plateV, plateOhms);
    const double gain = (down - up) / (2 * dv);

    if (gain <= 0)
        throw PresetError ("triode: the tube is cut off at this bias (no gain). Use a bias_v closer to 0");

    Curve c;
    c.kind = Curve::Kind::table;
    c.tablePerVolt = 1 / step;
    c.tableLo = grid.front() - biasV;
    c.table.resize (grid.size());

    for (size_t i = 0; i < grid.size(); ++i)
        c.table[i] = (v0 - triodePlateVoltage (grid[i], p, plateV, plateOhms)) / gain;

    info.plateV = v0 + cathodeV;
    info.plateMa = (plateV - v0) / plateOhms * 1000;
    info.gain = gain;
    info.cathodeV = cathodeV;
    info.lowGain = cathodeOhms > 0 ? lowGain : gain;
    info.top = -biasV;

    const std::lock_guard<std::mutex> lock (cacheLock);

    if (cache.size() > 200)
        cache.clear();  // only happens after a lot of different tube settings

    cache[key] = { c, info };
    return c;
}

//==============================================================================
// The stage as a circuit (any of source_ohms, follower_ohms, tail_ohms set): the grid driven through a resistance with
// the tube's real grid current, a DC-coupled cathode follower after it, or a long-tailed pair.

// Grid current of a 12AX7: Dempwolf and Zoelzer 2011 (DAFx-11, "A physically-motivated triode model for circuit
// simulations", Table 1, the tube "RSD-1"): Ig = Gg (ln (1 + e^(Cg Vgk)) / Cg)^xi. Their constant Ig0 (8e-8 A, added "due
// to stability reasons") is left out: it would push 80 nA through every grid at rest. Measured on 12AX7s only; the
// other triodes use it too.
static double gridCurrent (double vgk)
{
    constexpr double gg = 6.177e-4, cg = 9.901, xi = 1.314;
    return gg * std::pow (softplus (cg * vgk) / cg, xi);
}

// x where a rising f (x) crosses 0, inside [lo, hi]: Newton steps (slope from a small difference) that stay inside the
// bracket, else halving. Starts from guess.
template <typename F>
static double solveRising (F&& f, double lo, double hi, double guess)
{
    double x = std::min (hi, std::max (lo, guess));

    for (int i = 0; i < 200 && hi - lo > 1e-12 * (1 + std::abs (x)); ++i)
    {
        const double fx = f (x);

        if (fx == 0)
            return x;

        (fx > 0 ? hi : lo) = x;
        const double h = 1e-7 * (1 + std::abs (x));
        const double slope = (f (x + h) - fx) / h;
        double next = slope > 0 ? x - fx / slope : (lo + hi) / 2;

        if (! (next > lo && next < hi))
            next = (lo + hi) / 2;

        if (std::abs (next - x) < 1e-13 * (1 + std::abs (x)))
            return next;

        x = next;
    }

    return x;
}

// The grid's voltage when the source (u, through sourceOhms) drives it and the grid draws current to the cathode (vk):
// u = vg + R Ig (vg - vk).
static double gridVoltage (double u, double vk, double sourceOhms)
{
    if (sourceOhms <= 0 || u - vk < -2.0)
        return u;  // below -2 V the grid current is under 1e-11 A: nothing to solve

    return solveRising ([&] (double vg) { return vg + sourceOhms * gridCurrent (vg - vk) - u; }, std::min (u, vk) - 2.0, u, u);
}

static TriodeModel modelFor (const juce::String& tube)
{
    auto found = triodes().find (tube);

    if (found == triodes().end())
        throw PresetError ("unknown tube '" + tube + "'. Use one of: " + triodeNames().joinIntoString (", "));

    return found->second;
}

Curve makeTriodeCurve (const TriodeSpec& s, TriodeInfo& info)
{
    const bool circuit = s.sourceOhms > 0 || s.followerOhms > 0 || s.tailOhms > 0;

    if (! circuit)
        return makeTriodeCurve (s.tube, s.plateV, s.plateOhms, s.biasV, info, s.cathodeOhms, s.bypassed);

    const auto p = modelFor (s.tube);

    if (s.sourceOhms < 0 || s.followerOhms < 0 || s.tailOhms < 0 || s.cathodeOhms < 0)
        throw PresetError ("triode: source_ohms, follower_ohms, tail_ohms and cathode_ohms must be 0 or more");

    if (s.tailOhms > 0 && (s.cathodeOhms > 0 || s.followerOhms > 0))
        throw PresetError ("triode: a long-tailed pair (tail_ohms) sets its own bias: leave cathode_ohms and follower_ohms out");

    if (s.tailOhms > 0 && (s.tailRestOhms <= 0 || s.otherPlateOhms <= 0 || s.tapOhms < 0 || s.tapOhms > s.tailRestOhms))
        throw PresetError ("triode: a long-tailed pair needs tail_rest_ohms and other_plate_ohms above 0, and tap_ohms from 0 to tail_rest_ohms");

    if (s.cathodeOhms == 0 && s.tailOhms == 0 && s.biasV >= 0)
        throw PresetError ("triode bias_v must be below 0 (the grid sits below the cathode), got " + juce::String (s.biasV));

    static std::mutex cacheLock;
    static std::map<std::string, std::pair<Curve, TriodeInfo>> cache;
    const auto key = juce::String::formatted ("%s %.17g %.17g %.17g %.17g %d %.17g %.17g %.17g %.17g %.17g %.17g %.17g", s.tube.toRawUTF8(),
                                              s.plateV, s.plateOhms, s.biasV, s.cathodeOhms, s.bypassed ? 1 : 0, s.sourceOhms,
                                              s.followerOhms, s.followerV, s.tailOhms, s.tailRestOhms, s.otherPlateOhms, s.tapOhms).toStdString();

    {
        const std::lock_guard<std::mutex> lock (cacheLock);

        if (auto hit = cache.find (key); hit != cache.end())
        {
            info = hit->second.second;
            return hit->second.first;
        }
    }

    const double rs = s.sourceOhms, rp = s.plateOhms, b = s.plateV;
    const double followerV = s.followerV > 0 ? s.followerV : b;
    double uLo = -60.0, uHi = 30.0, top = 0.0, gridDC = 0.0, cathodeV = 0.0, lowGain = 0.0, plateGain = 0.0;
    // The last answers: the next table point starts from them. The table function and its helpers keep these by
    // reference and everything else by value (they outlive the blocks below).
    double lastA = b / 2, lastB = 0.0, lastI = 1.0, lastK = followerV / 2;
    std::function<double (double)> out;
    const double rf = s.followerOhms * 1e-3;
    // The follower's cathode for its grid at vp: vk / Rf = its plate current + grid current.
    const auto follower = [=, &lastK] (double vp)
    {
        lastK = solveRising ([&] (double k) {
            return k / rf - 1e3 * (korenPlateCurrent (followerV - k, vp - k, p) + gridCurrent (vp - k));
        }, 0.0, followerV, lastK);
        return lastK;
    };

    if (s.tailOhms > 0)
    {
        // The long-tailed pair: the signal's grid (b) and the other grid (a) both return to M (the tail's top resistor
        // tail_ohms sits between the cathodes K and M); below M, tail_rest_ohms to ground, the other grid AC-coupled at
        // tap_ohms above ground. Currents in mA. Out = half the plates' difference (each power tube's grid swing).
        const double rt = s.tailOhms * 1e-3, rr = s.tailRestOhms * 1e-3, rtap = s.tapOhms * 1e-3;  // ohm x mA = V: kohm
        const double rpa = s.otherPlateOhms * 1e-3, rpb = rp * 1e-3;
        double ia = 0, ib = 0;
        const auto currents = [=, &lastA, &lastB] (double i, double ga, double ub, double& outIa, double& outIb)
        {
            const double vk = i * (rt + rr);
            const double gb = gridVoltage (ub, vk, rs);
            outIa = solveRising ([&] (double x) { return x - 1e3 * korenPlateCurrent (b - x * rpa - vk, ga - vk, p); }, 0.0, (b - vk) / rpa, lastA);
            outIb = solveRising ([&] (double x) { return x - 1e3 * korenPlateCurrent (b - x * rpb - vk, gb - vk, p); }, 0.0, (b - vk) / rpb, lastB);
            return outIa + outIb + 1e3 * gridCurrent (gb - vk) - i;
        };
        lastA = lastB = 1.0;
        const double i0 = solveRising ([&] (double i) { return -currents (i, i * rr, i * rr, ia, ib); }, 0.0, b / (rt + rr), 3.0);
        const double vm0 = i0 * rr;
        currents (i0, vm0, vm0, ia, ib);
        gridDC = vm0;
        cathodeV = i0 * (rt + rr);
        top = i0 * rt;
        uHi = 60.0;
        info.plateV = b - ib * rpb;
        info.plateMa = ib;
        out = [=, &lastA, &lastB, &lastI] (double u)
        {
            double a = 0, bb = 0;
            lastI = solveRising ([&] (double i) { return -currents (i, vm0 + (i - i0) * rtap, vm0 + u, a, bb); }, 0.0, b / (rt + rr), lastI);
            currents (lastI, vm0 + (lastI - i0) * rtap, vm0 + u, a, bb);
            lastA = a;
            lastB = bb;
            return (a * rpa - bb * rpb) / 2;  // falls as u rises, like a plate
        };
        lastI = i0;
        lastA = ia;
        lastB = ib;
        // The joined cathodes rise with the signal (about half of it), so the grid reaches them only further up.
        top = solveRising ([&, vm0, rr] (double u) { out (u); return vm0 + u - lastI * (rt + rr); }, 0.0, uHi, 2 * top);
        lastI = i0;
        lastA = ia;
        lastB = ib;
    }
    else if (s.cathodeOhms > 0 && ! s.bypassed)
    {
        // Unbypassed: the cathode current I (plate + grid current) sets vk = I Rk. Currents in mA.
        const double rk = s.cathodeOhms * 1e-3, rpk = rp * 1e-3;

        if (rf > 0)
        {
            // With a follower on the plate: for a cathode current I, the plate node (the tube's current + the
            // follower's grid current through the plate resistor), then I must equal that plate current + grid current.
            out = [=, &lastI, &lastA] (double u)
            {
                const auto plateFor = [&] (double vk, double vg)
                {
                    return solveRising ([&] (double vp) {
                        return vp - b + rpk * (1e3 * korenPlateCurrent (vp - vk, vg - vk, p) + 1e3 * gridCurrent (vp - follower (vp)));
                    }, vk, b, lastA);
                };
                lastI = solveRising ([&] (double i) {
                    const double vk = i * rk, vg = gridVoltage (u, vk, rs);
                    lastA = plateFor (vk, vg);
                    return i - 1e3 * (korenPlateCurrent (lastA - vk, vg - vk, p) + gridCurrent (vg - vk));
                }, 0.0, b / (rk + rpk), lastI);
                const double vk = lastI * rk, vg = gridVoltage (u, vk, rs);
                lastA = plateFor (vk, vg);
                return follower (lastA);
            };
        }
        else
        out = [=, &lastI] (double u)
        {
            lastI = solveRising ([&] (double i) {
                const double vk = i * rk, vg = gridVoltage (u, vk, rs), ig = 1e3 * gridCurrent (vg - vk);
                const double ia = i - ig;
                return ia - 1e3 * korenPlateCurrent (b - ia * rpk - vk, vg - vk, p);
            }, 0.0, b / (rk + rpk), lastI);
            const double vk = lastI * rk, vg = gridVoltage (u, vk, rs);
            return b - (lastI - 1e3 * gridCurrent (vg - vk)) * rpk;
        };
        lastI = 0.1;
        const double vp0 = out (0.0);
        cathodeV = lastI * rk;
        info.plateV = rf > 0 ? lastA : vp0;
        info.plateMa = (b - info.plateV) / rpk;

        if (rf > 0)
            info.followerV = lastK;
        uHi = b * s.cathodeOhms / (rp + s.cathodeOhms) + 30.0;
        top = solveRising ([&] (double u) { out (u); return u - lastI * rk; }, 0.0, uHi, 5.0);
        lastI = 0.1;
    }
    else
    {
        // Fixed bias, or a bypassed cathode held at its DC voltage.
        if (s.cathodeOhms > 0)
        {
            cathodeV = triodeCathodeCurrent (0.0, p, b, rp, s.cathodeOhms) * s.cathodeOhms;
            const double dv = 1e-3;
            lowGain = (triodeCathodeCurrent (dv, p, b, rp, s.cathodeOhms) - triodeCathodeCurrent (-dv, p, b, rp, s.cathodeOhms)) * rp / (2 * dv);
        }
        else
        {
            gridDC = s.biasV;
        }

        const double vk = cathodeV, rpk = rp * 1e-3;
        top = vk - gridDC;
        uHi = rs > 0 ? 60.0 : 30.0;
        out = [=, &lastA] (double u)
        {
            const double vg = gridVoltage (gridDC + u, vk, rs);
            lastA = solveRising ([&] (double vp) {
                const double load = rf > 0 ? 1e3 * gridCurrent (vp - follower (vp)) : 0.0;
                return vp - b + rpk * (1e3 * korenPlateCurrent (vp - vk, vg - vk, p) + load);
            }, vk, b, lastA);
            return rf > 0 ? follower (lastA) : lastA;
        };
        info.plateV = out (0.0);

        if (rf > 0)
        {
            info.followerV = lastK;
            info.plateV = lastA;
        }

        info.plateMa = (b - lastA) / rpk;

        if (rf > 0)
        {
            const double d = 1e-3;
            out (-d);
            const double down = lastA;
            out (d);
            plateGain = (down - lastA) / (2 * d);
            out (0.0);
        }
    }

    const double dv = 1e-3, rest = out (0.0);
    const double gain = (out (-dv) - out (dv)) / (2 * dv);

    if (gain <= 0)
        throw PresetError ("triode: the tube is cut off here (no gain)");

    const double step = 0.01;
    const auto grid = numpyArange (uLo, uHi + step, step);
    Curve c;
    c.kind = Curve::Kind::table;
    c.tablePerVolt = 1 / step;
    c.tableLo = grid.front();
    c.table.resize (grid.size());

    // From the rest point outwards, so each point starts from its neighbour's answer.
    const auto start = (size_t) std::lround (-uLo / step);
    const double keepA = lastA, keepB = lastB, keepI = lastI;

    for (size_t i = start; i < grid.size(); ++i)
        c.table[i] = (rest - out (grid[i])) / gain;

    lastA = keepA;
    lastB = keepB;
    lastI = keepI;

    for (size_t i = start; i-- > 0;)
        c.table[i] = (rest - out (grid[i])) / gain;

    info.gain = gain;
    info.cathodeV = cathodeV;
    // the bypass capacitor works on the plate's own gain: keep its ratio when a follower comes after the plate
    info.lowGain = s.cathodeOhms > 0 && s.bypassed ? lowGain * (s.followerOhms > 0 ? gain / plateGain : 1.0) : gain;
    info.top = top;

    const std::lock_guard<std::mutex> lock (cacheLock);

    if (cache.size() > 200)
        cache.clear();

    cache[key] = { c, info };
    return c;
}

//==============================================================================
// Power pentodes: Koren's pentode model, kg1 and kp fitted to each datasheet's class A point
// rsat: a fully-on tube acts like this resistance.
// rp: the plate resistance from the datasheets at 250 V, class A (the points kg1 and kp were fitted to). Koren's model
// itself gives far more (about 320k for an EL34 at 450 V), so a speaker load would act on an ideal current source.
// Used only by the speaker load. At higher plate voltages the sheets give more (6L6GC 33k at 350 V, 6550 27k at 450 V).
struct PentodeModel { double mu, kg1, kp, rsat, rp; };

static const std::map<juce::String, PentodeModel>& pentodes()
{
    static const std::map<juce::String, PentodeModel> tubes {
        { "EL34", { 11.0, 682.9, 44.0, 490.0, 15e3 } },
        { "6L6GC", { 8.7, 1603.0, 44.8, 520.0, 22.5e3 } },
        { "EL84", { 19.5, 624.0, 158.7, 450.0, 38e3 } },
        { "6V6GT", { 9.8, 2205.0, 45.0, 830.0, 50e3 } },
        { "KT88", { 8.0, 911.0, 71.9, 203.0, 12e3 } },
        { "6550", { 8.2, 938.3, 52.0, 250.0, 12e3 } },
    };
    return tubes;
}

juce::StringArray pentodeNames() { return { "EL34", "6L6GC", "EL84", "6V6GT", "KT88", "6550" }; }

static constexpr double pentodeKvb = 24.0;

static double pentodeCurrent (double vg, double screenV, double plateV, const PentodeModel& p)
{
    const double e1 = screenV / p.kp * softplus (p.kp * (1 / p.mu + vg / screenV));
    return 2 * std::pow (std::max (e1, 0.0), pentodeEx) / p.kg1 * std::atan (plateV / pentodeKvb);
}

double pentodeCurrent (const juce::String& tube, double vg, double screenV, double plateV)
{
    auto found = pentodes().find (tube);

    if (found == pentodes().end())
        throw PresetError ("unknown power tube '" + tube + "'");

    return pentodeCurrent (vg, screenV, plateV, found->second);
}

PushPull PushPull::make (const juce::String& tube, double plateV, double screenV, double biasV,
                         double raaOhms, double mismatch, int pairs)
{
    auto found = pentodes().find (tube);

    if (found == pentodes().end())
        throw PresetError ("unknown power tube '" + tube + "'. Use one of: " + pentodeNames().joinIntoString (", "));

    if (biasV >= 0)
        throw PresetError ("power bias_v must be below 0, got " + juce::String (biasV));

    if (mismatch < 0 || mismatch >= 1)
        throw PresetError ("mismatch must be from 0 up to (not including) 1, got " + juce::String (mismatch));

    if (plateV <= 0 || raaOhms <= 0)
        throw PresetError ("power plate_v and raa_ohms must be above 0");

    if (pairs < 1 || pairs > 4)
        throw PresetError ("power pairs must be from 1 to 4, got " + juce::String (pairs));

    const auto& p = found->second;
    PushPull pp;
    const auto grid = numpyArange (-400.0, 50.0 + pp.step, pp.step);
    pp.lo = grid.front();
    pp.perVolt = 1 / pp.step;
    pp.current.resize (grid.size());

    for (size_t i = 0; i < grid.size(); ++i)
        pp.current[i] = pairs * pentodeCurrent (grid[i], screenV, plateV, p);  // tubes in parallel: their currents add

    pp.bias = biasV;
    pp.quarter = raaOhms / 4;  // each half of the primary, when one tube works alone
    pp.vmax = plateV * pp.quarter / (pp.quarter + p.rsat / pairs);  // rsat (in parallel) and the load share the supply
    pp.scale = std::abs (biasV) / pp.vmax;
    pp.weaker = 1 - mismatch;
    pp.rp = p.rp / pairs;  // tubes in parallel

    const double idle = pentodeCurrent (biasV, screenV, plateV, p);
    const double peak = pentodeCurrent (0.0, screenV, plateV, p);
    const double swing = std::min (pp.vmax, pp.quarter * peak * pairs);
    pp.idleMa = idle * 1000;
    pp.idleWatts = idle * plateV;  // heat in each tube when not playing
    pp.maxWatts = swing * swing / (2 * pp.quarter);  // rough clean output power of all the tubes
    pp.pairs = pairs;
    return pp;
}

} // namespace amp
