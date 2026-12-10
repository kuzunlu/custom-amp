# custom-amp

A guitar amp built from a few blocks (EQ, gain stage, sag, feedback, cab IR) that can go in any order,
so it can copy any amp. The idea: every amp is EQ and clipping, plus power supply sag and a feedback loop.

**The product:** a C++ JUCE plugin (VST3 + standalone app) for live playing, in `plugin/`. The user's goal: the
plugin as fast and plain as possible, and behaving as correctly as possible (they want to LEARN what affects what).

**There is no Python any more (removed 2026-11-24, the user's call: "it's just a weight").** A Python prototype
(`ampsim/`) was a second, independent copy of the math; C++ matched it to -131 dB or better for every block before it
was deleted (see git history for it and its tests). Its checks were replaced by `EngineTest check`: theory and
datasheet checks ported to C++, a settings.json check, and reference recordings of every preset (`tests/reference/`).
When this file says "(Python: ...)" or "checked in Python", it is history: the number was measured there.

## Commands

C++ (JUCE 9.0.5 as a git submodule in `libs/JUCE`, same commit as stream-bridge; Build Tools 18 is installed):

```
build.bat                                                   # plugin (VST3 + standalone) + test programs, into build/
build.bat --target EngineTest                               # only one target
build\EngineTest_artefacts\Release\EngineTest.exe check .    # theory, settings.json, every preset vs its reference recording
build\EngineTest_artefacts\Release\EngineTest.exe record .   # record the references again (ONLY after a change meant to change the sound)
build\EngineTest_artefacts\Release\EngineTest.exe make-audio .   # audio/test_di.wav (10 s fake riff) + audio/fake_4x12.wav
build\EngineTest_artefacts\Release\EngineTest.exe render presets/crunch.json audio/test_di.wav out/c.wav   # + CPU time
build\EngineTest_artefacts\Release\EngineTest.exe levels presets/brit_800.json 110 0.5   # each block's highest/lowest output, B+
build\PluginTest_artefacts\Release\PluginTest.exe           # plugin like a DAW: presets, file watching, state, editor
check.bat                                                   # EVERY check: build, EngineTest check, PluginTest (~5 min)
```

Run `check.bat` before pushing: GitHub only builds release tags. Clone with `git submodule update --init` to get JUCE.
`.wav` files are not in git (`.gitignore`); `make-audio` makes them again (its riff uses juce::Random, so it is not
the same riff the CPU numbers below were first measured with; it is the same kind of riff).
`C:\Python314\python.exe` (NumPy, Pillow, OpenCV) is still on this machine for one-off measuring in the scratchpad,
never in the project.

**Reference recordings** (`tests/reference/<preset>.f32`, raw float32): the first 0.3 s of the level riff through the
whole engine (48 kHz, 8x, fixed level 1, always the built-in test cab). `check` fails above -100 dB from them. A change
that is NOT meant to change the sound must pass untouched; one that IS meant to: run `record`, and say so in the
commit. (Checked: a 0.1 dB change of brit_800's master shows as -43 dB, so it fails.)

## Layout

- `presets/*.json`: one file = one amp; `tests/presets/*.json`: test-only presets for parts no built-in preset uses
- `shared/settings.json`: help text for every setting (see below)
- `plugin/Source/dsp/`: the engine: `Blocks` (all blocks), `Curves` (clipping curves, triode and pentode models, the
  push-pull pair), `Filters` (biquads, general IIR), `Circuit` (resistor/capacitor netlist -> digital filter, used by
  the tone stack), `Convolver` (cab IR) and `Engine` (`Amp` = linked blocks, `Engine` = oversampling + auto level)
- `plugin/Source/PluginProcessor.*`, `PluginEditor.*`: the plugin; `PanelView` (front panel), `Panel` (reads/edits the
  panel list), `ChainView` + `Inspector` (chain editor), `SignalView` (each block's waveform or spectrum);
  `plugin/tests/`: `EngineTest` (engine checks, references, CPU, test audio), `PluginTest` and `panel_cases.json`
- `tests/reference/`: the reference recordings
- `CMakeLists.txt`, `build.bat`, `check.bat`: like stream-bridge's

## How the blocks work (keep these rules)

- **Gain**: pre filters -> drive -> `curve(x + bias) - curve(bias)` at 8x -> post filters -> level.
  The stage STARTS with its COUPLING CAPACITOR into its own grid resistor (`coupling_nf`, `grid_ohms`; default 22 nF
  into 1 Mohm = 7.2 Hz; `inputCoupling` puts a 1st-order high-pass at 1/(2 pi R C) in front of the pre filters).
  The same capacitor is what bias shift charges, so the shift recovers in C x R (22 ms by default; a 1 nF tight
  stage 1 ms) unless `shift_release_ms` is set (no fixed default any more; DC-coupled = 50 ms). The power block has
  the same input network (default 22 nF into 220k = 33 Hz, 4.8 ms). `coupling_nf: 0` = DC-coupled. History: until
  2026-11-24 a made-up 2nd-order 10 Hz high-pass ended every stage (two of those in a loop turn the phase 180 degrees
  at 10 Hz: that made kt88_james ring); then until 2026-11-26 the capacitor ended each stage, unrelated to the bias
  shift's separately guessed release. Real amps: every coupling capacitor and a transformer's low end are 1st order,
  so filters have `highpass1`/`lowpass1` (bilinear, corner exact; no q or gain_db: an error); the plain
  `highpass`/`lowpass` (2nd order, RBJ) stay for the simple presets and tone shaping. Amp-style presets: their old
  80-250 Hz high-passes in front of tight stages became capacitors (0.64-2 nF into 1 Mohm), power-tube high-passes
  capacitors into 220k (21.9 nF = brit_800's 33 Hz: 4.8 ms, its old guess was 5 ms; us_blackface_clean's 7 Hz:
  22.7 ms, old guess 22 ms), and the guessed releases were removed; the cathode follower's INPUT is DC-coupled
  (coupling_nf 0), so clipping's DC shift moves its working point; the tone stack's capacitors block it. Checked
  (EngineTest): 1 nF into 994718 ohm = -3.010 dB at 160 Hz and -20.043 dB at 16 Hz; after a hard burst the shift is
  at 0.3679 (e^-1) after exactly C x R (10 nF x 1 Mohm, the default 22 nF, an explicit 5 ms, DC-coupled 50 ms).
  Every preset dies away in silence; DC while playing -147 dB or less (crunch), so the output needs no DC filter.
- **Curves**: `soft`, `tube`, `diode`, `hard` (fixed shapes in `Curve`), plus
  `custom` and `triode` built in `Curves.cpp` from their settings (a setting
  for one curve used with another curve is an error). `triode`: Koren 1996 model + plate resistor load
  line, solved by bisection into a table at start-up; input = grid swing in volts around `bias_v`;
  output = plate swing / small-signal gain, flipped upright (real stages invert; we do not).
  Grid current above 0 V: slope 2% after a 0.1 V soft corner (`gridSlope`, `gridKneeV` in Curves.h).
  Each curve has a `top` (where the top starts clipping); bias shift starts there.
  `plate_volts: true` multiplies the output by the stage's real gain (output = plate swing in volts), so
  the next stage's `drive_db` is just the pot or divider between the tubes, as on a schematic.
- **us_modern_high_gain REBUILT 2026-12-01** from a hand-traced schematic of the 2-channel rectifier head (red channel,
  modern mode; github.com/HxCGuy/AmpDualRect, whose README and DualRect.h list every part; not the maker's own drawing),
  every stage as its circuit: self-biased stages with the traced plate resistors and supplies (220k on V1A and V3A), the 39k
  unbypassed cold clipper (V2B), V3A + its DC-coupled cathode follower solved together, the long-tailed pair, each grid's
  source resistance from the trace (V2A 607k at gain 6, V2B 337k, V3A 295k, the pair 38k at master -28 dB) with the real grid
  current, the coupling capacitors' bias shift worked out from their own R and C (bias_shift 1 everywhere, the attack = the
  charging path's R C; V2A's 20 nF sees about 1/40 of its grid current through the pot: 500 ms), every tube stage inverted,
  the bright gain pot as a circuit, the modern stack with presence, NO global feedback (the old preset had 0.025 with
  presence in the loop: wrong for modern mode), the speaker load (the trace model's: 90 Hz, 4.25 x, Q 3.9, rise 2.3 kHz,
  levelling off at 3.6 x), 4 x 6L6GC at 460 V / -51 V into 1900 ohm (our model idles them at 29 mA; the trace's 34 mA), 47 nF
  into 220k + 36k, silicon 75 ohm / 110 uF. Panel: Gate, Gain (the pot), Bass, Middle, Treble, Presence, Master, Rectifier
  (0-22 V). Its notes list what is from the trace, worked out, guessed and not modelled (the lit LDRs in series with the
  bypass capacitors: the trace's 150 ohm is itself a guess, about 0.4-0.7 dB per stage; screen resistors and current).
  At 0.5 V and 110 Hz: V3A + follower +116 / -152 V (the follower clamps V3A's rise; V3A alone reached +203), the pair +73 /
  -70 V (one triode had +101 / -129). On the riff, against the old guessed preset (auto level, dB of the whole): lows 40-120
  Hz -2.8 (was -13.1), 1.5-4 kHz -15.9 (-4.7), 4-10 kHz -23.8 (-16.3): far bassier, mostly the speaker bump with no feedback
  (without the speaker load: lows -7.1); the old preset's 150 / 200 Hz "tight" high-passes were guesses the trace does not
  have. The TIGHT mod (V1A 470 nF, coupling 2.2 nF) moves it little (lows -0.3, 1.5-4 kHz +1.9 dB). Demos 94-99 in
  out/examples (old, rebuilt, tube rectifier, + spongy, gain 3, TIGHT).
- **Amp-style presets, ALL REBUILT 2026-12-10 from their real circuits** (the user: "do the 1 [the other presets] and
  then use your imagination to build various amplifiers"): signal in volts all the way (DI peak 0.5 V = a guitar), every
  stage as its circuit (self bias, real followers, long-tailed pairs, real grid current through each grid's source
  resistance, bias shifts from each capacitor's R and C, every tube stage inverted, the passive networks between stages as
  tone-stack circuits), and each preset's notes say what is from the source, worked out, guessed, set like a tech would
  (power tube bias: where the drawing's voltage runs our model's tubes over their rating, the bias is set for about 70%),
  and not modelled. Sources and how close our DC points came:
  `brit_800` = the 2203 (100 W now; the 2204 is the same preamp with two EL34s) from a netlist typed in from the maker's
  drawings with a SPICE DC point (github.com/CatastrophicCoder/ampsim2, docs/CIRCUIT.md): V1a 298 / 2.53 V (SPICE 298.3 /
  2.527), V1b 355 / 3.72 (354.75 / 3.717), V2a 233 / 1.41 (232.6 / 1.414), its follower 233.2 (233.14), the phase inverter 273
  / 45.24 (272.6 / 45.25); its drawing's bias (-46.4 V) idles our EL34s at 59 mA (29 W, over 25 W; that project's EL34 fit:
  28.8 mA), so -52 V = 35 mA. `brit_plexi` = the July 1970 drawing of the 100 W Super Lead (values from LiveWDF pull
  request 99) + Rob Robinette's wiring (the 5k presence pot in the tail): jumpered channels as a split, each path its
  volume + 470k mixer solved with the other mixer as its load (superposition); no master; it still saturates the power
  stage at 0.05 V with both volumes at 7 (the open question stays: it needs a real recording). `us_blackface_clean` = the
  AB763 Twin Reverb's Normal channel (Robinette's DIYLC layout: its labels read as PDF text with a ToUnicode decoder in
  the scratchpad): -52 V bias from the layout (28 mA, 13 W: Fender-cool), 12AT7 pair with 22k tail and the 820 / 100 ohm
  feedback; Volume -30 dB (at -22 dB a 0.5 V note saturated it). `us_hotrod_lead` = the SLO-100's overdrive channel from
  ampbooks' and Robinette's stage-by-stage texts (the effects loop's -40.1 dB send and recovery stage included); stage 5
  biases at 1.67 V (ampbooks 1.75), stage 4 at 188 / 1.40 V (ampbooks 177.5 / 1.5); its power section is the most guessed
  (B+, bias, presence/depth values not published). `brit_top_boost` = the AC30 Top Boost from the maker's own scans (1974
  SC/V/1313 and the 1971 sheet, read as images): 500 pF into the TB volume, the TB stage unbypassed, the vox circuit, Cut,
  four EL84 on 47 ohm + 250 uF cathode bias: our cathode 10.6 V at idle (the 1971 sheet: 'quiescent 10 V'), 49 mA each, 324
  V HT (1965 sheet: 320 V), about 35 W. `german_high_gain` stays a DESIGN (no schematic), now from the same real parts.
  A phase inverter inside a feedback loop is the long-tailed pair (`tail_ohms`); the feedback `amount` is the divider at
  the tail (feed into shunt, or into the presence pot) times 2 / the transformer's turns ratio / (|bias_v| / vmax): our
  power block's output is in units where full output = |bias_v|. Phase inverters do NOT invert (a pair's output polarity
  is arbitrary, and gain blocks in loops can not). Check the levels with `EngineTest levels` when changing one.
  PluginTest finds brit_800's blocks by place (v1a, gain_pot, v1b, peaker, v2a, tone 5, master 6, nfb 7, ir 8).
- **Power** (push-pull): grid A = `bias + sa + x`, grid B = `bias + sb - x`; each current from Koren's
  pentode model (`PENTODES`: kg1/kp FITTED to each datasheet's class A point, which they match exactly;
  my remembered Koren numbers for EL34/6L6 were 3-12% off). **Output transformer** (before the post filters): its
  winding is an inductor across the load and its core holds only so much flux (volts x time). Flux lambda' = out,
  out = y - w m(lambda), w = 2 pi `transformer_low_hz` (default 10), m = lambda (1 + (lambda / lambdaSat)^4) (the
  magnetizing current, twice the linear one at lambdaSat), lambdaSat = |bias_v| / (2 pi `transformer_sat_hz`) (a
  full-power note at that frequency just reaches it; 0 = never saturates, the default). One backward-Euler step per
  sample (stable however hard it saturates); out = the flux's change; in a loop the committed try's y moves the flux.
  Checked (EngineTest): small signal at the 10 Hz corner -3.008 dB (theory -3.010); core full at 40 Hz (20 V into an
  EL34 pair, sat 90 Hz): 400 Hz and a quiet 40 Hz unchanged, a loud 40 Hz -0.95 dB with 3rd harmonic 3.7% -> 17.2%.
  With the pair ALSO clipping hard their 3rd harmonics partly cancel (40 V, sat 40 Hz: 7.9% -> 3.0%): clipping flattens
  the peaks, the core bends the wave a quarter cycle later. Presets: sat 40 Hz (50 W, 40 W), 30 Hz (100 W), 70 Hz
  (EL84): GUESSES from the amp's size. Presets keep their own post `highpass1` (50-70 Hz) for the rest of the low end.
  Output = (Raa/4)(IA - IB), soft-limited at
  `plate_v * (Raa/4) / (Raa/4 + rsat)`. `rsat` was worked back from known amp outputs (EL34 pair 50 W
  etc.), so the output-power check is a consistency check, not independent proof. Sag scales the supply:
  `I(vg, h*Vs) = h**1.35 * I(vg/h, Vs)` (Koren's model allows this exactly). Each grid has its own bias
  shift. Full output is scaled to |bias_v|. Default bias -45 V: -35/-38 V ran an EL34 at 450 V far
  above its 25 W limit in this model.
  KT88 (JJ sheet: 250/250/-15 V, 140 mA, 11.5 mA/V, mu 8) and 6550 (250/250/-14 V, 140 mA, 11 mA/V; mu 8.2 because
  with 8 this model can not reach 11 mA/V at 140 mA) were fitted the same way; their `rsat` comes from the
  Svetlana sheets' fixed-bias rows: 100 W at 560 V into 4.5k (KT88), 100 W at 600 V into 5k (6550C).
  Safe bias (70% of max plate heat, screen = plate): KT88 at 560 V -66 V, 6550 at 600 V -76 V.
  **Parallel pairs** (`pairs` 1-4, a whole number; settings.json `"step": 1` makes the inspector slider whole): each
  side's current x pairs, rsat / pairs. Into raa / pairs every tube works as in one pair: the SAME output (checked:
  0 apart) and pairs x the power (2 EL34 pairs into 1.7k = 95.9 W = 2.0000 x one into 3.4k); the supply feeds pairs x
  the current, so it sags more (170 ohm: 1.67 x as far, B+ 424 vs 406 V). german_high_gain, us_hotrod_lead,
  us_modern_high_gain (100 W originals) use 2 pairs into half their old raa.
  **Rectifier supply (C++ only, `supply_ohms` > 0, `supply_uf`):** the real cause of sag. A filter capacitor C
  charged through R (rectifier + transformer winding), drained by the pair's current `draw = h^1.35 (IA + IB)` (from
  `PushPull::shape`). Each sample, exactly: V moves towards `V0 - I R` with time constant R C (`stepSupply`);
  `plate_v` is the voltage at idle (V0 = plate_v + idle current x R). Its headroom `V / plate_v` multiplies the sag
  block's (`setHeadroom`), one sample late (the supply is an RC of milliseconds, so that does not matter); inside a
  loop the committed try's current is used. 0 ohm (default) = bit-identical to before. Not modelled: screen current, the mains ripple, a tube
  rectifier's drop growing slower than the current, the preamp's supply. Checked (PluginTest): EL34 pair, 450 V,
  250 ohm, 47 uF, 40 V then 10 V at 110 Hz: B+ 450 -> 401 V loud, 446 V soft; peak 47.1 V vs 49.5 V without; it
  recovers in 9.2 ms = R C / (1 + g R) = 9.14 ms, g = 1.14 mA/V (the tubes take more current as the voltage comes
  back, like a resistor across C: worked out with the (then still present) Python tube model). In brit_800 (sag block replaced by 250 ohm):
  450 -> about 375 V when played hard, and it jumps back up while v2a blocks after the loud part.
  **Preamp on the same supply** (`preamp_targets`, `preamp_filter_ms`, default 100 ms): the gain stages listed there
  get `supplyHeadroom` = a 1-pole low-pass of `supplyV / plate_v` (the decoupling filters; the preamp's own current is
  left out) and clip at `h x curve(x / h)` like sag targets. They can be ANYWHERE (usually before the power block):
  they read the value as it was (a block earlier; with a 100 ms filter that does not matter). This is the "sag before
  the sag block" that Python's whole-file design blocked. Checked (EngineTest): after 0.5 s loud the preamp share is
  0.8766 vs the supply's average 0.8762; a hard-clip target's peak = 40 V x 0.8774; after the supply is back, 0.368 of
  the preamp's drop is left after 100 ms (theory e^-1). The 7 amp-style presets list ALL their gain stages (preamp,
  cathode follower, phase inverter) with 100 ms (a guess). CPU: about the same (A/B run, alternating: brit_800 -1%,
  brit_plexi +1%, us_modern_high_gain +13%).
  The 7 amp-style presets use it INSTEAD of their old sag block (which only targeted `pa`), with GUESSED values (each
  preset's notes say so): silicon 80 ohm / 50 uF (brit_800, brit_plexi), silicon stiff 60 / 100 (german_high_gain,
  us_hotrod_lead), GZ34 170 / 70 (us_blackface_clean), GZ34 170 / 32 (brit_top_boost), two 5U4G 200 / 47
  (us_modern_high_gain). The simple presets (clean, crunch, high_gain) keep their sag block (no push-pull pair).
  **Speaker load** (`speaker_hz` > 0, 2026-11-30, the user picked it from a list of ideas): the tubes drive a speaker's
  impedance instead of a plain resistor. Thiele-Small's electrical side, z = Z / nominal: Re (0.8, fixed: a guess, an
  8 ohm speaker measures about 6.4 ohm) + Le s (`speaker_rise_hz`: Le s = Re there) + the cone's resonance as a parallel
  R, L, C (`speaker_hz`, `speaker_peak` = z at resonance, `speaker_q`). The tubes are current sources (Koren's pentode
  model: current from the grid only) with their plate resistance across the load: swing x (z || k) / (1 || k), k = 2 rp
  / raa (rp / pairs), so z = 1 gives the old output exactly. The filter (`Iir`, bilinear at the core rate, `bilinear()`
  in Circuit.cpp, which `digitalFilter` uses too) sits between `PushPull::difference` and
  `PushPull::limit` (shape split in two, bit-identical), so the supply still limits the voltage (a high impedance clips
  sooner). In a loop it uses peek/commit and its b0 joins `maxSlope` (about 6.5 at 192 kHz; the presets' 8 kHz post
  low-passes keep the product small). rp: from the datasheets at 250 V class A, the points the models were fitted to
  (looked up 2026-11-30: EL34 15k JJ/EHX, 6L6GC 22.5k Ei-RC/Bugera, EL84 38k Philips, 6V6GT 50k RCA, 6550 12k Tung-Sol;
  KT88 12k from Wikipedia's table only; first remembered 6V6GT 52k and 6550 15k: wrong). The sheets give more at higher
  plate voltages (6L6GC 33k at 350 V, 6550 27k at 450 V), and the presets run at 400-500 V, so the real effect is
  likely a little stronger. Koren's model itself gives about 320k for an EL34 at 450 V (its atan knee is flat there). Not modelled: class AB (one tube alone sees half the load and only its own rp), the transformer's leakage. (The
  coil's levelling off in the treble: `speaker_top`, see below.) Checked (EngineTest, 192
  kHz, EL34 pair, 100 Hz / peak 5 / Q 3 / rise 1500): small signal 2.60 11.01 -1.29 -0.79 8.69 dB at 50 100 400 1000
  5000 Hz (theory 2.60 11.01 -1.29 -0.79 8.67); with feedback (amount 1) 100 Hz against 1 kHz +11.8 -> +3.7 dB, 5 kHz
  +9.5 -> +4.0. `tests/presets/speaker_load.json` (brit_top_boost with it) has a reference recording. No built-in preset
  uses it yet (their sound is unchanged). On the riff (auto level, so only the balance): brit_top_boost low +0.8 / mid
  -1.8 / high -1.0 dB, brit_800 +0.9 / -1.9 / -2.1 (both play the power tubes into clipping, where the supply sets the
  voltage, so far less than the small-signal +11 dB). CPU: brit_800 9.7 -> 10.5%, brit_top_boost the same.
  **Tube rectifier and mains** (2026-12-01): `rectifier_drop_v` (the drop at 100 mA; 0 = silicon) = Child's law, drop k
  I^(2/3): the capacitor charges with the i that solves R i + k i^(2/3) = V0 - V (only one way; Newton on c = i^(1/3),
  started at or below its upper bound sqrt (dv / k), so it can not run away: a first version started at 1e-3 and the first
  sample jumped to 1.21 x plate_v), one explicit step per sample (the RC is milliseconds). plate_v stays the idle voltage
  WITH SILICON, so the tube rectifier sits lower already at idle, like flipping the real switch. `mains` (0.5-1.2, Bold 1,
  Spongy about 0.82 = 95 of 117 V from the maker's manual) scales the no-load voltage AND the bias (the bias supply is on
  the same transformer). The supply starts settled (a fixed-point at build), and with either set the supply runs even
  without supply_ohms. Off = bit-identical. Measured (the rebuilt preset, 110 Hz at 0.5 V; idle -> loud average): silicon
  460 -> 428 V; 2 x 5U4G (22 V) 442 -> 379 V; spongy 378 -> 353; both 362 -> 311 V (the trace's model: about 370 / 325 V at
  full drive); the power block's output peak 49.7 / 43.5 / 33.0 / 28.8 V. Its idle drop (18 V) is less than the trace's
  30 V: the screens' and preamp's current are not drawn from this supply here. `EngineTest levels` prints the supply.
  **Bias tremolo** (`tremolo_hz` > 0, `tremolo_v` peak volts, 2026-11-30): a sine added to BOTH grids (`trem`, with sa
  and sb in shape/difference and in the grid-current shift; `nextTremolo` per sample: in process, or in beginSample inside a
  loop). The pair cancels it (common mode) but the gain follows the bias, so the sound pulses; crossover, current draw and
  sag pulse with it. Off = bit-identical (every reference -300 dB). `maxSlope` takes the steepest of the pair at bias +-
  tremolo_v and +-half (`unlimited (x, common)`). Checked (EngineTest): EL34 pair, -45 V, 5 V at 4 Hz, a small 1 kHz tone:
  7.38 dB between the hottest and coldest bias (theory gm (-40) / gm (-50) from the tube model: 7.39); silence in: a matched
  pair 0 V out, 10% mismatch 77.9 mV (the thump real ones have). `tests/presets/bias_tremolo.json` (us_blackface_clean, 5 Hz,
  10 V) has a reference recording. Measured on a held A2 through that preset, pulse per cycle (2.0 dB without tremolo: the
  note's own fade): 10 V 4.0 dB, its feedback loop off 7.9; 20 V 8.7 / 15.6: negative feedback evens out gain changes, so
  it roughly halves the depth in dB. No built-in preset uses it.
- **Bias shift** (in gain): `g = drive*x/h + bias`; the curve gets `g + s`. When `g + s > 1` (past the top of
  the curve; really `g + s > top`), `s` drops by `bias_shift * attack * (g + s - 1)`; every sample it also drifts back to 0 with the
  release time. `s` is worked out per sample, in `process` and in the loop's `peek`/`commitTried`.
  This is a memory effect: EQ + clipping alone can not do it.
- **Sag**: listens where it sits (sound passes through unchanged). Envelope with attack/release, then
  `headroom = 1 - amount * tanh(env * sens)`. Targets clip as `h * curve(x / h + bias)`, so quiet
  sound is not changed. Targets must come AFTER the sag block (a target before it would need a loop).
- **Feedback**: inner chain gets `input - amount * path(output)`. **There is no delay in the loop.**
  Each sample is found by solving the loop equation (`solve_falling`, Illinois method). Do not "simplify"
  this to a 1-sample delay: that oscillates when loop gain is above 1, and real amps run 2-10.
  Filters have `tick(v, commit=False)` to try a value without moving on. Only `eq`, `tonestack`, `gain` and
  `power` can go inside. `amount` must be >= 0 and every inner block must rise with its input (first filter
  coefficient b0 > 0), or the solver can find a wrong answer.
  Positive feedback = a NEGATIVE `amount`. The loop equation has exactly one answer only while the loop can never
  gain 1 or more within one sample, so the block checks |amount| x first_gain(path) x the product of every inner
  block's `max_slope()` < 1 (else an error naming the value). `max_slope` = the product of the filters' b0 x drive
  x level x the steepest point of the curve (`steepest()`: 200001 points on -100..100)
  or, for power, of `unlimited` (the pair without its soft limit at full supply: sag and the limit only flatten
  it). The loop runs at the core rate, so the b0s and the value depend a little on the Quality setting.
- **Tonestack**: the classic passive circuit as a netlist, solved by `Circuit.cpp` (nodal analysis ->
  H(s) polynomials via FFT on a circle -> bilinear transform -> `IIR`). The MID POT IS A 3-TERMINAL POT:
  bass pot -> mid pot top, mid pot bottom -> ground, C3 -> mid pot wiper. Wiring it as a variable resistor
  was wrong by up to 78 dB against the published formula (Yeh & Smith 2006). Default tapers: treble and
  mid linear, bass log (all-log made "all at 5" far too dark). New tone circuits = a new netlist.
  Each style names its circuit (`CIRCUITS`): `british`/`american`/`top_boost` = "fmv", `james` = a passive
  Baxandall (designed here: 10:1 ratios, log pots, flat within 0.8 dB at 5/5). `top_boost` = fmv without a mid pot
  (`fixed` mid 10 with R3 = 10k: that 10k is a guess), 50p/22n/22n/100k/1M log pots from published summaries.
  A knob or taper the style does not have is an error. settings.json: `style.circuits`, `parts.names` per
  circuit, `styles` on mid/mid_taper; the inspector hides what the style lacks and a style change removes it.
  brit_top_boost uses it (treble 8, bass 3: the eq it replaced was brighter at 6/4).
- **Cathode resistor, bypass capacitor, invert** (2026-12-01, for the rectifier-style rebuild; the user: "lean on the dual
  rectifier tone"): triode `cathode_ohms` = self bias (the grid at 0 V; `bias_v` is then refused). Without `cathode_uf` the
  resistor is IN the table (`makeCathodeCurve`: per grid voltage, halving on the current I with vk = I Rk, both tube
  voltages falling with it), so the stage's gain and clipping are the degenerated ones; the table runs to plateV Rk / (Rp +
  Rk) + 30 V, because the cathode follows the grid up (a 39k cold clipper conducts grid current only from 82 V). With
  `cathode_uf`: the table is the fixed-bias tube at the self-bias point (supply minus the cathode voltage), and the
  capacitor is a state in the gain block: vk moves towards K y per sample (one sample late, exact for y held) with time
  constant Rk C, K = gain / lowGain - 1 (the exact unbypassed gain, so (mu + 1) not mu); the tube sees g + shift - vk, and
  the coupling-cap bias shift sees g - vk. Loud playing charges it (colder for a moment). Off = bit-identical. `invert`
  (any curve): level x -1. Real stages invert; the built-in presets made before do NOT (one stage alone sounds the same,
  but in a chain of uneven stages it decides which half each clips: the rebuilt rectifier preset inverts every tube
  stage, so the cold clipper clips the same half V2A flattens). Refused inside a feedback loop (the solver needs rising
  blocks). Changing the older amp-style presets to invert would change their sound: not done, an open idea.
  Checked (EngineTest): DC points against the hand-traced 2-channel rectifier head (V1A 220k/402 V/1.8k: 209.3 V, 1.58 V,
  schematic 200 / 1.6; V2A 100k/406/1.8k 283.9 / 2.20 vs 280 / 2; V2B 100k/406/39k unbypassed 393.7 / 4.80 vs 384 / 5,
  gain 2.2; V3A 220k/422/1.8k 219.3 / 1.66 vs 213 / 1.6; the trace's own circuit model got 209/1.6, 284/2.2, 394/4.8,
  219/1.7); the same DC point with and without the capacitor; 1.8k + 1 uF small signal 5 Hz-5 kHz against A_hi (1 + s Rk
  C) / (1 + F + s Rk C) within 0.015 dB; inverted = minus upright sample for sample; refused in a loop.
- **A stage as its circuit** (2026-12-01, the user: "consider every schematic shared and knowledge we have... imitate the
  real thing as much as you can"): `TriodeSpec` / `makeTriodeCurve (spec, info)`; with none of these set, the old table
  (bit-identical). `source_ohms`: the grid driven through that resistance with a REAL 12AX7 grid current (Dempwolf and
  Zoelzer, DAFx-11, Table 1, tube RSD-1: Ig = 6.177e-4 (ln (1 + e^(9.901 Vgk)) / 9.901)^1.314; their Ig0 left out, it is
  there "due to stability reasons"; used for every triode, measured on 12AX7s only) instead of the 2% rule (through 470k
  the two agree: 20 V past the top adds 34.8% vs 34.5%). `follower_ohms` (+ `follower_v`): a DC-coupled cathode follower
  solved WITH the stage: the plate node (V3A's current + the follower's grid current) and the follower's cathode (its
  current + grid current through its resistor); output = the follower's cathode. `tail_ohms` + `tail_rest_ohms` +
  `other_plate_ohms` + `tap_ohms`: a long-tailed pair, both triodes sharing one current (cathodes K -> tail_ohms -> M ->
  tail_rest_ohms -> ground, both grids return to M, the other grid AC-held tap_ohms above ground); output = half the plates'
  difference; its `top` (where grid current starts) is solved, because the cathodes rise about half as much as the grid.
  Solver: `solveRising` (Newton inside a bracket, halving as fall-back), currents in mA, every table point started from its
  neighbour's answer (table built from 0 outwards). BUG found while checking: the table function kept references to lambdas
  and variables of an if-block that had ended (dangling): the same input gave different outputs (c (0) = 2.1 instead of 0,
  the pair's H2 3.7%). Now the warm-start state lives at function scope and everything else is captured by value. Checked
  (EngineTest): pair (82k / 90k from 422 V, 470 + 14.7k, tap 4.7k) plates 286.2 V, tail 48.72 V (trace schematic 280 / 48,
  its own model 286 / 48.7), gain 26.1 per side; 1 V at 1 kHz: H2 0.147% against 2.73% for one triode (symmetric pair, equal
  plates and tap 0: 0.16%); V3A into a 100k follower: its cathode 220.2 V (schematic 216, the trace's model 220). Tables of
  these stages take longer to build (the rebuilt preset about 0.55 s, cached after).
  **Speaker treble limit** `speaker_top` (2026-12-01): the coil's inductance with the magnet's eddy-current loss across it
  (Le s || Rle, Rle = speaker_top - 0.8): the impedance levels off at speaker_top x nominal. 0 = the old pure inductor
  (bit-identical). Checked: 3.6 at 100 / 1k / 5k / 10k / 20k Hz: 11.01 -0.12 7.07 8.48 8.93 dB (theory the same within 0.01;
  without the limit 20 kHz is +17.3).
- **More circuit parts (2026-12-10, for the rebuilds):** tonestack styles `peaker_gain` / `peaker` (circuit `volume_peaker`:
  coupling C1, R1 to ground, the series "treble peaker" R4 || C4, the pot R2 with bright C2 (fixed at 10 in `peaker`: R2 is
  then the grid leak), R3 || C5 to the grid, R5 and C3 from the grid to ground; a part at 0 is left out). A follower after an
  UNBYPASSED stage (the 2203's V2a): the plate node is solved inside the cathode-current solve (only then: the rectifier
  preset's cold clipper is unchanged). Feedback `presence` (0-10) with `feed_ohms`, `shunt_ohms`, `presence_nf`,
  `presence_pot_ohms` and `presence_wiring`: "shunt" (2203: Z = R || (Rp + 1/sC)) or "tail" (old Marshall: the pot from
  the feedback point to ground carrying the tail current, the capacitor from its wiper: Z = Rt + Rb || 1/sC), each one
  first-order filter at the front of the path, normalized to 0 Hz. Style `vox` (the AC30's circuit: the BASS pot is a real
  pot from the treble pot's bottom to ground, wiper to the second 22 nF and the 10k; most bass with the wiper at the ground
  end; the older `top_boost` style wired it as a rheostat: not like the drawings, kept for compatibility) and `vox_cut`
  (knob `cut`: a 250k audio pot as a rheostat + 4.7 nF between the grid lines; half-circuit R / 2 and 2C). Power
  `cathode_ohms` / `cathode_uf` (cathode bias; `bias_v` then refused): vk0 solved at build (vk = Rk x all tubes' plate
  current at -vk, plates and screens minus vk), then per sample vk -> Rk x draw with Rk C, its change added to both grids
  like the tremolo (`cath`); off = + 0.0 (bit-identical); screen current left out (so a little hot). Checked (EngineTest
  `voxPartsChecks`): vox bass 0 -> 10 at 100 Hz +15.5 dB, treble at 5 kHz +13.1; Cut 0 -> 10 -18.7 dB at 5 kHz, +0.9 at 200 Hz;
  4x EL84 on 47 ohm at 320 V: 10.03 V = 47 x 213.2 mA (the 1971 drawing: 10 V); after 0.3 s loud a small tone -0.42 dB, back
  after 0.5 s. A first vox version had the bass pot backwards (-15.5 dB): the check caught it.
- **Original amps** (2026-12-10, `presets/original_*.json`, "Original: ...": designed here, every value a design choice,
  each with a MEASURED claim in its notes; `originals_test.py` in the scratchpad rendered sines through them, no cab):
  Octave Mirror (a push-push frequency doubler: two 12AU7s driven in antiphase, outputs added, so f (u) + f (-u) is even
  and every odd harmonic cancels: with the plain path off the octave is the strongest, the note -36 dB; a Fundamental knob
  blends it back; the shared plate load is not modelled), Starved Choir (90 V preamp, 190 V EL84s on cathode bias, a
  5Y3-like rectifier and 16 uF: sags to 82%), Little Iron (6V6 pair, no feedback, a core full below 180 Hz and an 8 inch
  speaker, a -20 dB divider before the phase inverter: harmonics' share at 0.05 / 0.2 / 0.5 V for a low E 17 / 38 / 38%, for 330 Hz 0.2 / 3.7 / 19%: the distortion follows the pitch; without the divider every soft note was 26%),
  Swell Engine (4x KT88 on 180 ohm with 1000 uF, tube rectifiers, mains 0.88: a quiet tone after a loud burst -12.1 dB,
  back in 0.3 s; Breath = the capacitor), Differential Violin (three 12AX7 long-tailed pairs as the preamp: 3rd harmonic
  -15.7 dB, 2nd -33.8; played very hard the 27k tails make them clip a little lopsided). Demos 100-116 in out/examples
  (each rebuilt amp OLD / REBUILT, then the originals).
- **Extreme amps** (2026-12-10, `presets/extreme_*.json`, the user: "presets that are extreme like extremely tight,
  extremely bright clear, girthy low end and such"): one quality each, designed from real parts, measured with
  `extreme_test.py` / `sustain.py` in the scratchpad against brit_800, german_high_gain and us_modern_high_gain: Tight
  (40-120 Hz -23.8 dB of the riff with the cab; 800-style -9.2), Glass (1.2% harmonics at 0.5 V, no compression), Girth
  (40-120 Hz -2.0 dB, the most), Clear Gain (split-band: a clean low band through a gently driven pair, the high band through
  two hard-driven pairs, summed; a major third's "mud", the energy that is no harmonic of either note, 29.9% at 37.7%
  harmonics, German 44.9% at 38.5%: 0.79 mud per distortion against 1.17; its first version, pairs with pre- and
  de-emphasis, was no clearer per distortion (1.41) and was replaced; the price: low notes stay dynamic), Wall (six stages,
  two cold clippers, rectifier sag: a note fading 45 dB over 3 s comes out -0.1 dB; German -10.9). A "how soon does a quiet
  note recover after a loud chug" test showed 0 dB for every high-gain preset (they are all saturated): not a useful test.
- **Tone stack styles `modern` and `bright_gain`** (2026-12-01): `modern` = circuit `fmv_presence`: fmv with the trace's
  red-channel values (680p, 20n, 20n, 220k, 1M, 25k, 47k) plus the PRESENCE network from the treble wiper to ground (R5
  22k, C4 3n, R6 25k x presence, linear, no taper setting): in modern mode the amp has no global feedback, so presence is in
  the preamp. Presence 10 against 0: +0.6 / +3.0 / +3.8 dB at 1 / 3 / 6 kHz. Checked: with R5 = 1e15 it equals american
  with 680p / 220k / 47k (-201 dB). `bright_gain` = circuit `volume` (one knob, `volume`, audio taper): NOT a tone stack, the
  gain pot between V1A and V2A: coupling C1 20n, R1 2M2 to ground, the 1M pot R2 with the bright cap C2 1n across its top
  half, the grid stopper R3 470k and V2A's input capacitance C3 125p (20p + Miller); `source_ohms` = V1A's output
  resistance (58k). The bright boost (2 kHz over 100 Hz) falls with the knob: +16.2 / +13.9 / +9.6 / +3.8 / -2.2 dB at 2 /
  4 / 6 / 8 / 10 (100 Hz at -34.8 ... -0.8 dB): an eq with a fixed shelf can not do that. settings.json: treble / bass and
  their tapers got `styles` lists (bright_gain has neither); the settings check now plays a setting only some styles have
  with the first of them when the default style lacks it.
- **Split**: every path gets the same input; outputs are added (`sign * level` per path). Any block can go in
  a path. Every block has `children()`; `flatten()` walks into feedback loops and split paths, so sag
  targets and unique ids work everywhere. `buildChain` lives in `Blocks.cpp` (Split needs it).
- **Gate**: level = biggest |x| in the last 20 ms (sliding max). Do not use a fast-falling peak follower:
  it dips between the peaks of a low note (low E = 12 ms per cycle) and the gate chatters.
  Opens above threshold, closes below threshold - hysteresis after `hold`; gain moves with attack/release.
  With `apply_after`, the gain goes to that block's `after_gain` (applied in `run_blocks`); the gate's
  own position passes the sound unchanged. Not allowed on a block inside a feedback loop.
- **Room** (acoustic feedback, `Room.h/.cpp`, 2026-11-26): the LAST block (after the cab; anywhere else is an
  error). `Amp` takes it off the chain; `Engine::process` runs the loop around the whole amp in pieces no longer than
  the sound's travel time (`maxChunk` = min(delay, 64)): `addFeedback` (input += string motion) -> the amp ->
  `hear` (output into the air delay line). Air: delay = distance / 343 m/s, push = `volume_db` (level at 1 m,
  relative to the plugin's normal -20 dBFS output) / distance. String: a resonator one period long (fractional read),
  per-period gain from `sustain_s` (-60 dB), a 1-pole low-pass at `string_tone_hz` in the loop (its phase delay is
  taken off the read length, or the string rings flat: 29 cents at 110 Hz / 1 kHz). NOT physics, standing in for
  the player: a YIN pitch tracker on the clean input (about 12 kHz, every 10 ms, 60 Hz-1 kHz, one note) sets the
  period; MUTED when the input falls to a tenth within about 10 ms or stays below `mute_db` (dBV): then no push
  reaches the pickup and the string dies in 50 ms (with the push still on, a muted string howled at high volume).
  The level measurement runs with the room off. Checked (EngineTest): tracker 82.41 / 110.00 / 329.70 Hz for 82.41 /
  110 / 329.63; a click arrives after 96 samples at 0.686 m (= 96.0) with push 0.1458 (-20 dB / 0.686 m); clean
  preset + room -20 dB: a dying note goes 0.1 dB from 1 s to 3.5 s (-21.8 dB without), the feedback sits 0.68 Hz from
  the note with a 3 s string and 0.29 Hz with a 10 s one (the loop's extra phase pulls it along the string's
  resonance; a sharper resonance is pulled less), a mute: -185 dB after 0.3 s. Tried (brit_800, -40 dB): it blooms
  into the octave at 0.2-0.5 m, squeals at a high harmonic (2770 Hz) at 0.8 m, stays on the note at 1.2-2 m. With
  `brightness` (an earlier version: a weak per-period low-pass) brit_800 bloomed into its 17th-22nd harmonic.
  `tests/presets/room_feedback.json` (clean + room) has a reference recording. No built-in preset uses it yet.
  **Feedback time** (`feedback_s`, default 6 s, 60 = never stops; 2026-11-27, the user's choice after "lots of infinite
  feedback" when they first played it): the string also counts as muted `feedback_s` after the last pick attack
  (`Player::attacked`). Needed because the feedback lives only in the plugin: the real string is not shaken, so it fades
  slowly into the guitar's hum (often above mute_db's -60 dBV) and neither mute rule ever fired. Measured (a note fading
  into -50 dBV hum, clean + room): it fed back forever (62 dB above the amp alone after 7.5 s); with 2 s it is 28 dB
  above at 1.6 s and 0.00 dB from the amp alone at 2.3 s (EngineTest). Default `volume_db` is now -40 (-20 made the
  clean amp 15 dB louder than normal; once it howls, -20 to 0 sound about the same: the loop is at the amp's limit).
  **Bloom to a harmonic** (2026-11-26, the user asked why notes in recordings "turn into a harmonic" and whether that
  can be recreated: it is feedback blooming, and it is deterministic). `harmonic` k (1-8): the string as if touched
  lightly at 1/k (a natural harmonic): its resonator is one period of k x the note long, so only that harmonic and its
  multiples ring. `find_spot` (NOT physics, stands in for the player stepping until it blooms): at k x the note it
  compares the push with the string's own ringing (30 ms averages of both against a phasor) and moves the sound's
  arrival (`extra` samples, within one period of that harmonic) towards in step, in about 100 ms; off = the old
  integer-delay path, bit-identical. Measured (brit_800 + room, 110 Hz note, strongest frequency at 3 s, 12 distances
  0.2-2 m): -40 dB: harmonic 2 blooms to 220 at 6/12 distances, with find_spot 9/12 (the rest too far: the push falls
  with distance); harmonic 3 3/12 -> 9/12. -35 dB: harmonic 2 + find_spot 11/12; without it mostly high squeals.
  The squeals at 2-3.3 kHz are the DIRECT path (the push reaches the pickup a little off the string's modes; a darker
  string_tone_hz did NOT stop them, it made them worse): a broadband loop through a bright high-gain amp, like a real
  rig's microphonic squeal. Checked (EngineTest): clean + room at 0.4 m, -20 dB, harmonic 2: at 3 s the octave is
  -34.0 dB against the note without find_spot and +38.9 dB with it; two runs are equal sample for sample.
  **Through another amp** (`listen: "sidechain"`, 2026-11-30, the user's idea: "the plugin will have a sidechain channel...
  the normal input is going to be my guitar"): the plugin has a second input bus "Sidechain" (stereo, off until the DAW
  routes something there; `isBusesLayoutSupported`: off, mono or stereo). The guitar is the MAIN bus only now
  (`getMainBusNumInputChannels`: with the total, a turned-on sidechain was averaged into the guitar). `Engine::process`
  takes the sidechain (mono average, as it comes, no Input knob) and such a room's `hear` gets it instead of the amp's
  output (nullptr = silence: the guitar passes, apart from the oversampling). The DAW's loop adds its own delay (often one
  block) on top of distance_m. Preset `effect_room_for_another_amp` (only the room, auto level off). Not done: the
  standalone app can not turn the bus on (a real amp miked back in would need it); the warm-up of a new engine hears no
  sidechain. Checked: EngineTest (the clean preset as the other amp, its output back one 64-sample block late): from 1 s
  to 2.5 s a dying note falls -13.1 dB with nothing at the sidechain, 0.0 dB with it; with nothing it equals an empty
  chain sample for sample. PluginTest: the bus turns on (4 inputs), a loud noise at the sidechain does not reach an amp
  without a room, and the effect feeds back through a tanh "amp" one block later.
- **Strings** (sympathetic strings, `Strings.h/.cpp`, 2026-11-26): anywhere in a chain (not in a feedback loop).
  One resonator per note in `notes` (a `text-list`: names like F#3 or Hz; default a guitar's open strings E2-E4):
  v = coupling x input + gain x lowpass(v one period ago); output = input + mix x all strings. The 1-pole low-pass at
  `string_tone_hz` delays and lowers the note a little, so the read is shortened by its phase delay and the gain
  divided by its level at the note: each string rings at its note and falls 60 dB in `sustain_s` there. Pure physics
  (nothing tracks the player). Checked (EngineTest): note names (A4 440, C4 261.63, F#4 369.99, Bb2 116.54; H2, A,
  E#x, "" refused); an A2 string rings at 110.005 Hz and falls 30.0 dB in 2 s (sustain 4 s), and 7.5 dB in 0.5 s
  after a note stops (theory 7.5); at its own note it answers 24.9 dB louder than a semitone higher.
  `tests/presets/strings_drone.json` (a D drone before the clean chain) has a reference recording.
  **It could gain energy until 2026-11-27**: the gain makes up the low-pass's loss at the note, but the low-pass passes
  0 Hz untouched, so a high string's loop gain at 0 Hz was keep / |lp(note)| > 1 (E4 with the defaults at 384 kHz: 1.008,
  +23 dB per second at 0 Hz, also after the input stopped; instrument_bowed_sitar's D4 1.009). Now a string whose note
  the low-pass cuts by more than sqrt(keep) gets its own gentler pole (|lp(note)| = sqrt(keep): 0 Hz dies in 2 x
  sustain_s, the note still in sustain_s; E4: its pole 2000 -> 4547 Hz). Not 1 as in restring: the strings are fed all
  the time, and a loop gain of 1 adds up any DC offset forever. Checked (EngineTest): the default strings at 384 kHz with
  a 1 mV offset and a click fall 31.5 dB from 1.5 to 5.5 s (+93.2 dB without the fix). References recorded again:
  strings_drone, instrument_bowed_sitar.
- **Player** (`Player.h/.cpp`, 2026-11-26): the part that stands in for the guitarist, shared by room and restring:
  YIN pitch tracker, muted / `isStopped` (input to a tenth within ~10 ms), `attacked` (the 100 ms peak follower jumps
  above twice its 20 ms-late copy + mute level; armed again near it). Room: window 512, every 10 ms, the OLDEST part
  of the memory (bit-identical to before it was moved out of Room). Restring: `recent` (the newest samples against
  older ones), window 192, every 2.5 ms. The tracker copies its ring into a straight array once per look: the two
  `%` per read had made restring cost 7.5% of a core (10.8 -> 3.6% for the whole test preset, results bit-identical).
- **Restring** (`Restring.h/.cpp`, 2026-11-26, "impossible strings"): a virtual string played by the DI, anywhere in a
  chain (meant first; not in a feedback loop). Two voices: a pick attack, then the tracker finding the same note twice
  in a row (within 3%), plucks the other voice (the old one stops: 60 dB in 50 ms, off after 0.3 s). The pluck fills
  the line with the DI's last period (ending at its last upward zero crossing, so no jump), stretched to the string's
  length, and runs the filters over 25 ms of it first (no start-up click). Loop: line (linear read) -> 16 first-order
  all-passes (stiffness) -> 1-pole low-pass -> gain. The low-pass is set PER NOTE so harmonics at `string_tone_hz`
  fall 10x as fast as the note per SECOND (quadratic in the pole; the loss grows with f^2 below it). The strings and
  room blocks use a fixed 1-pole per round trip instead: that also detunes the upper harmonics (a 1 kHz note's 9th
  48 cents sharp with a 3 kHz pole) and is far too strong for high notes; this one: harmonics 2-10 within 0.08 cents.
  `stretch_cents` -> B ((r^2 - 1) / (100 - r^2), r = 2^(c/1200): the 10th harmonic c cents above 10 x the note); the
  all-pass coefficient is a least-squares fit over the first 20 harmonics up to 2.5 kHz (41-point scan + golden
  section), done only at the pluck.
  Fit quality measured in Python before writing it (110 Hz, M = 16): 5 / 20 / 50 / 200 cents -> worst 0.6 / 4 / 13 /
  46 cents off a stiff string; positive coefficients do NOT undo the low-pass's detuning at 384 kHz (the all-pass is
  flat there). Read = period - all-passes' and low-pass's phase delay at the note.
  **Vibrato, bends, hammer-ons, the pluck bend = TENSION** (2026-11-26, the user asked what happens to vibrato): the
  string is designed at the pluck in its OWN steps (length, filters, stiffness, read all fixed); every 1 ms `speed` =
  its length / the wanted period (the note through a 10 ms smoothing x transpose x the bend bend_semitones
  e^(-age / bend_s)) ramps there, the voice runs that many of its steps per output sample (`tick`) and the output is
  read between them (4-point Catmull-Rom). The whole string's wave speed changes, as with a tension change. Before,
  the READ moved (the length changed at one point): each 1 ms step squeezed the waveform there and nothing smooths a
  free string, so the squeezes went round and added up: measured (DI 110 Hz, +-30 cents at 5.5 Hz) 101% depth with
  7.6 cents of wobble of its own, an octave down 116% and 14.5 cents. Now 92.9% / 93.1% (theory 93.3%: the 10 ms
  smoothing keeps 94.5% at 5.5 Hz, the tracker's 16 ms window 98.7%), 24 ms late, 0.52 / 1.35 cents not following
  (`vibratoFollow`, the phase slope over 5 ms: over 0.5 ms the tool's own noise doubled the numbers, more so at 55 Hz).
  The bow follows the LENGTH (its stick-slip rebuilds the waveform each period): 93.6%, 20.5 ms, 1.40 cents (the
  stick-slip timing jitters a little: its limit is 3). The room: 89%, 41 ms (its slower tracker).
  Checked (EngineTest, 96 kHz): latency 30.0 / 22.5 / 15.0 ms at 82 / 110 / 330 Hz (50 ms with the room's tracker);
  110.005 Hz; transpose 7 / -12 / 24: 164.82 / 55.002 / 440.02 Hz; stretch 5 / 20 / 50: 10th harmonic 5.3 / 22.2 /
  57.3 cents sharp, harmonics 2-10 within 0.28 / 2.2 / 7.3 cents of the stiff string's; sustain 20 s: -1.50 dB in 0.5 s,
  the 10th at string_tone_hz -15.2 (-15); bend 1 semitone / 0.5 s: 60.8 36.7 13.6 cents (60.7 36.8 13.5); a hammer-on
  followed 110 -> 123.48 Hz; a new pluck at D3 146.834 Hz, the old string -76 dB; a hand stop: silence 0.35 s after;
  a DI with no 3rd harmonic: the string's 2nd -6.00 (-6.02), 3rd -61 dB, 4th -12.05 (-12.04).
  `tests/presets/restring_bass.json` (an octave down, slightly stiff, a small bend, before the clean chain) has a
  reference recording (recorded again for the tension change). X-ray removes it like strings.
  **Loop gain at most 1** (2026-11-26, found while building the bow): the per-note 1-pole is 1 at 0 Hz and the gain makes
  up its loss at the note, so the loop gain at 0 Hz was m / |lp(note)|; with string_tone_hz under about 3 x the note
  (or more cut than a 1-pole can give) that was above 1 and the string GAINED energy (a bowed string blew up to 1e14).
  `tonePole` now cuts the note no further than m (sustain_s wins, the highs fade less) and both blocks clamp the gain
  at 1. Checked: string_tone_hz 200 at a 110 Hz note, sustain 60 s: -1.00 dB per s, nothing grows; restring_bass's
  reference unchanged (-300 dB).
- **Bow** (`Bow.h/.cpp`, 2026-11-26, the bowed guitar): the DI bows a virtual string (McIntyre, Schumacher and Woodhouse
  1983). Two delay lines meet at the bow: bow -> nut -> bow ((1 - bow_position) x period) and bow -> bridge -> bow
  (bow_position x period, with the bridge's loss and the per-note 1-pole, read shortened by its phase delay). Each
  sample, the friction exactly (`Bow::friction`): hv = bow speed - the speed the two arriving waves give; stuck while
  |hv| <= mu_s F / 2Z (the string takes the bow's speed); else slipping, mu = mu_d + (mu_s - mu_d) v0 / (v0 + |slip|),
  v0 = 0.1 m/s, Z = 0.3 kg/s (fixed): a quadratic; two answers = it keeps slipping (hysteresis), none = it catches.
  The DI: a peak follower falling in release_s, the bow rising to it in swell_s; bow speed AND force scale with it
  (at 0.5 V = the settings), so dynamics keep the regime (both of Schelleng's limits grow with bow speed). Note from
  the Player like restring (one string, no voices: a new note just changes the length; a hand stop lifts the bow and
  damps the string, 60 dB in 50 ms). Output = the wave at the bridge x 0.5 bow_position / bow_speed (about 0.5 V).
  **The loss is per round trip** (`bridge_loss_db`, default 0.55 = 1 s at 110 Hz), NOT per second: measured, a per
  second loss gave a 55 Hz string 3-5 slips per period at every force (each trip lost less, so Raman's extra waves
  lived on), and the same loss per trip (sustain 2 s there) clean at 0.9-1.8 N within 0.8 cents. Real bowed strings
  lose most at the bridge, a share per reflection, so this is also the physics.
  Checked (EngineTest, 96 kHz, 110 Hz at 0.5 V): Schelleng's most force 2 Z v / (beta (mu_s - mu_d)): bow at 0.12
  clean at 1.0 and 1.4-1.9 N (theory under 2.0; between, the start decides, Guettler), stuck 0.877 at 1.5 N (theory
  0.88); at 0.2 clean at 0.9-1.1 N (theory under 1.2), stuck 0.800 (0.80); 0.5 N: 2.01 slips per period (surface
  sound); -0.54 cents at 1.5 N, flatter near the limit; half the level -6.29 dB (-6.02); after a fast-fading pluck
  -2.17 dB in 0.5 s (release 2 s: -2.17); a hand stop -404 dB after 0.35 s; hammer-on 109.97 -> 123.39 Hz; transpose
  -12 54.98 Hz. NOT shown by the data (tried, the check removed): "the least force grows with the losses". Demos
  (measured): 0.4 N -> its strongest frequency is the octave; 3.5 N -> 102 Hz and noisy (spectral flatness 0.11 vs 0).
  `tests/presets/bow_low.json` (an octave down before the clean chain) has a reference recording. CPU: about 0.2%.
- **Mouth** (`Mouth.h/.cpp`, 2026-11-26, the talking guitar / talk box): a vocal tract, a Kelly-Lochbaum tube (Kelly and
  Lochbaum 1962). Sections as long as sound travels in `delay` = round(rate / 96 kHz) samples (0.357 cm), count =
  round(length / that) (48 for 17.15 cm at 96 and 384 kHz); one delay line per section and direction, a joint scatters
  pressure waves with r = (A1 - A2) / (A1 + A2); glottis reflects 0.95, lips -0.9 (what passes, (1 + r) f,
  differentiated = the radiation), each section pass x 0.9998 (walls). The vowels: ln A(x) = sum c_n cos(n pi x / L),
  n = 1..6, FITTED in the scratchpad (Python, damped least squares, the same discrete tube solved per frequency with 2 x 2
  chain matrices; a sample-by-sample Python loop was far too slow) to Peterson and Barney's (1952) F1-F3 for men (who'd
  300 870 2240, hawed 570 840 2410, father 730 1090 2440, head 530 1840 2480, heed 270 2290 3010): NOT measured tract
  shapes; area ratios 3-48 (real tracts reach about 50). A first try with glottis 0.8 / lips -0.85 / walls 0.9995 gave
  F1 bandwidths up to 1000 Hz ("ah" and "oh" could not be fitted); now a plain tube's are 58 Hz. `vowel` 0-4 (oo oh ah
  eh ee) blends neighbouring shapes; `follow` adds follow x level / the loudest of the last ~3 s (level: 5 ms up,
  follow_ms down), reshaped every 1 ms. Each vowel's gain is set at build so a 110 Hz sawtooth keeps its level (blended
  in dB between vowels): NOT physics. With these simple lips (-0.9 at any opening) "oo" came out 12 dB louder than "ah",
  the wrong way round (a wide open mouth radiates more; in speech "ah" is the loudest vowel), and the talking guitar
  missed the auto level by 5.5 dB (the level then depended on how far follow had opened the mouth). The real fix is a
  radiation load that depends on the lip area (Flanagan's R and L in parallel); it would also move the formants, so
  the vowels would need fitting again. X-ray removes it.
  Checked (EngineTest): a plain 17.15 cm tube 502 / 1500 / 2500 Hz (theory c (2k - 1) / 4L: 500 1500 2500); the five
  vowels within 0.4% of Peterson and Barney at 96 AND 384 kHz (the same numbers: at 384 kHz the tube is H(z^4), its
  images above 90 kHz go in the oversampler's filter); 12 cm: every formant x 17.15/12.15 within 0.1%; follow 2 from oo:
  1.99 loud, 0.24 at 20 dB softer (0.2). Demos (riff, each vowel fixed): the loudest band is 200-450 Hz for oo,
  600-900 Hz for oh/ah, 1700-2400 Hz for eh/ee. CPU: 2.8% at 8x (talking guitar 5.4% vs the same amp without it 2.6%).
  **The chime** (2026-11-27, the user: "the most original thing we have done... as if the strings are glass... it
  chimes"; KEEP IT, new lips only as options). Measured (a click through "ah"): above about 3 kHz the tube rings like a
  plain pipe, resonances every ~990 Hz (c / 2L) up to 19.5 kHz, each ~55 Hz wide (40 ms of ringing) and louder by 6 dB per
  octave (the differentiated radiation): +25 dB at 19.5 kHz against F1. A real mouth damps them. New settings, defaults =
  the old sound sample for sample (talking guitar and talk box references -300 dB): `lip_reflection` (0.9; 0.97: the
  10.5 kHz resonance 32 Hz wide, rings 69 ms), `lip_radiation_hz` (0 = off; what the lips send back goes through a
  1-pole low-pass, the rest leaves: a stand-in for Flanagan's radiation load; 3000: 554 Hz wide, 4 ms, 8.3 dB quieter, and
  ah's formants move up to 8.8%: the vowels were fitted without it), `tune` (a note or Hz instead of length_cm: L =
  c / 2f; until 2026-11-30 whole 0.36 cm sections, B5 21 cents flat; now whole sections plus the rest of the round trip at
  the glottis, whole samples and a 1st-order Thiran all-pass for the fraction (0.5-1.5 samples), only when tune is set: a
  plain tube 1.0 cent off over ten resonances from 5 kHz; the vowel ah 7.6 cents flat, its shape bends the high
  resonances (physics: a tube whose width changes is not a plain pipe; it moves with the vowel). No preset uses tune).
  The talking guitar and talk box panels got a Glass knob (lip_reflection 0.8-0.99). **mouthChecks were not in
  `EngineTest check` until 2026-11-27** (only `EngineTest mouth`/`bow` ran them), so releases skipped them; now they run.
  **Overtone singer** (`shapes: "overtone"`, 2026-11-27): five more shapes, each ONE narrow resonance far above the rest
  (F2 and F3 pulled together, as on throat singers: Bloothooft et al. 1992, Adachi and Yamada 1999), at 1222, 1572,
  1962, 2354, 2746 Hz; `vowel` moves it. Fitting formant POSITIONS (F2/F3 6% apart) did not make one peak stand out (the
  merged peak stayed 2-9 dB under the chime ladder at 3-5 kHz, even with the new lips); so they were SEARCHED in the
  scratchpad (`overtone2.py`: a simple evolution search over the 6 numbers, area ratio under 50, score = height above
  everything else 150 Hz-5 kHz, each shape starting from and kept near the one before so blends glide) with
  lip_reflection 0.97 and lip_radiation_hz 2500 (nearly closed lips); they need those lips (the preset sets them).
  Checked (EngineTest, 96 and 384 kHz): 0-4 in half steps 1231 1368* 1572 1745* 1961 2154* 2353 2544* 2741 Hz (* =
  blend, always between), at least 9.1 dB above everything else. Preset `instrument_overtone_singer` (the talking
  guitar's crunch amp, no cab; Whistle = vowel).
  **Follow glides (10 ms)** (2026-11-27): after a reset "the loudest lately" is the first note itself, so follow pointed
  to the far end at once and the shape jumped there: a burst at the start (talking guitar demo 13.6 dB above the riff's
  99.9% level; `mouthStartCheck`: 17.6 dB over the loudest later moment, then 0.9). `glide_ms` (default 10; 0 = jump). Talking guitar and talk box references
  recorded again.
  **A moving mouth burst: SOLVED 2026-11-30.** A 220 Hz sine, follow from a reset, against every fixed shape 0-4 in 0.1
  steps (`mouthMovingCheck`): overtone follow 4 was +28.7 dB, vowels follow 2 +9.4. Found by switching each suspect off
  (temporary switches, measured in the scratchpad; overtone / vowels): power-normalized joints +21.3 / +7.2, without the
  per-shape level +28.7 / +5.5, without the radiation's differentiation +9.3 / -1.6, with the reflections moving a step
  per sample instead of jumping once per ms -1.8 / +2.5. The cause: each 1 ms jump of the shape was a click, and the
  lips' radiation (6 dB per octave) made the clicks loud. Now, while follow moves it, each reshape's reflections and
  level are reached a step per sample (`reflectStep`, `gainStep`); a shape standing still is untouched (the chime and
  every reference without follow: -300 dB). Checked: -1.8 / +2.2 dB; the talking guitar's first note -3.0 dB under its
  later peaks (0.9 above before); glide_ms 0 9.6 dB (17.6 before). Talking guitar and talk box references recorded again
  (the riff's balance in five bands moved by the same 6.5 dB in all, i.e. only the demo files' levels differed).
  Pressure joints kept (normalized ones added little once the steps were smooth: -1.8 / +0.7).
  **`EngineTest render` now runs with denormals off (`ScopedNoDenormals`, as the plugin's processBlock)**: without it
  the talking guitar measured 10-15% (tiny dying numbers in the tube; it changed with the vowel). Older CPU numbers in
  this file came from render without it, so some may be a little high.
- **Body** (`Body.h/.cpp`, 2026-11-27, "sounds like the mouth's chime": the guitar shakes a solid object): modal
  synthesis, anywhere in a chain (not in a loop). One band-pass resonator per mode (y = b0 (x - x2) + a1 y1 + a2 y2), all
  modes up to 16 kHz (at most 64), the lowest at `note`. Patterns from each shape's equations (`Body::modeRatios`):
  glass = a thin ring's bending modes n (n^2 - 1) / sqrt (n^2 + 1) (Rayleigh), bar = free bar (roots of cos x cosh x = 1,
  squared), membrane = Bessel zeros (std::cyl_bessel_j, bisection), plate = simply supported, sides 1 : sqrt 2,
  (m^2 + 2 n^2) / 3; bell = NOT derived: a tuned church bell's partials (1, 2, 2.4, 3, 4, 5, 5.33, 6, 8 x the hum, from
  Rossing). T60 = decay_s x (lowest / f)^high_damping. Each mode's peak = coupling / (1 - g) (g = kept per period, the
  same meaning as the strings block). Without `strike`/`listen` every mode is driven and heard equally (NOT physics).
  **Spots** (2026-11-30): `strike` and `listen` (0-1, default null; one set = the other the same spot) weight each mode by
  its shape at both (`Body::modePatterns` keeps each mode's numbers, `shapeAt`, `spotWeight`; mean square 1 over the
  object, so an average spot is about as loud as before). Bar: the free bar's mode cosh + cos - s (sinh + sin), written
  with e^-b so high modes do not cancel; membrane: J_m (j r) at angle 0 (the cos one of each pair), r from the centre;
  plate: 2 sin (m pi p) sin (n pi p) on the diagonal; glass: cos (2 pi n (listen - strike)) (a ring's modes are pairs, so
  only the distance counts); bell: refused. Checked (EngineTest): the bar's first 6 +-2 at both ends, mean square 1 within
  1e-6, modes 1 and 2 orthogonal; the drum's first 5 mean square 1; a click (dB against every mode equally): a bar struck
  in its middle mode 2 -61, mode 1 +2.3; at 0.2242 (mode 1's node) mode 1 -66; a drum's centre: the first off-centre
  mode's weight exactly 0 (measured levels there pick up the close neighbours); a glass heard a quarter turn away n = 3
  -66, n = 2 0.00 (turned over). `tests/presets/body_spots.json` (the metal bar at 0.5, heard at 0.1) has a reference.
  Checked (EngineTest): the patterns against published numbers within 1e-4 (bar 2.7565 5.4039 8.9330, membrane 1.5934
  2.1355 2.2954 2.6531, glass 2.8284 5.4233 8.7706); a click into a glass at A5 rings at 880.0 / 2489.0 Hz, falls 20.0 dB
  per s (-20) and 57.1 (-56.6) for the second mode; a held A5 answers 3.83 x (theory 3.83). Presets (effects, auto level
  off, coupling -30: at the default -40 the object was 11 dB under the guitar): wine glass (A5), church bell (C4),
  drum head (A2), metal bar (C6). CPU 0.4% (1.8% for the drum head's many modes).
- **Reed** (`Reed.h/.cpp`, 2026-11-30, the user: "very unique sounds like guitar synth"): the DI blows a clarinet. A single
  reed on a cylindrical bore (McIntyre, Schumacher and Woodhouse 1983; Kergomard's dimensionless reed): pressures in
  units of the reed's closing pressure; flow = zeta (1 - d) sqrt |d| sign d (d = blowing - mouthpiece pressure, 0 once
  d >= 1: shut), zeta = `embouchure`; in the bore flow = outgoing - incoming wave, so every sample x - 2 back = flow
  (blow - x) is SOLVED (`Reed::solve`: safe Newton inside [min (2 back, blow), 2 back + 0.385 zeta]; one answer for
  zeta < 1). Bore: two delay lines like the bow's, the round trip half the note's period (quarter wave), the bell
  reflection upside down with `bell_loss_db` per trip and the per-note 1-pole (`bore_tone_hz`). Out: the bell's air flow
  (arriving - reflected) radiated as its rate of change (+6 dB/oct; the first version used the bell's PRESSURE, arriving +
  reflected, whose lows nearly cancel: about 30 dB too little fundamental). The player (NOT physics, like the bow's):
  pitch tracker, swell/release level, and the breath = `breath` x the level in dB between mute_db and 0.5 V (linear in
  volts, a 0.13 V note blew 0.16 of 0.6: under the threshold, silent). Checked (EngineTest `reed`, 96 kHz, a held 110 Hz
  at 0.5 V): starts to sound at breath 0.38 (lossless theory 1/3; losses raise it), to beat at 0.50 (theory 1/2); plays
  109.88 Hz (-1.9 cents); harmonics 2-5 -18 -6 -21 -17 dB (odd above their even neighbours; a lossless cylinder has
  none). A held A2 through the clarinet preset: harmonics falling (9th -36, 21st -74 dB). Like the bow, it waits through
  chords (the one-note tracker): the test riff's opening chord is silent in both. CPU: the clarinet preset 3.8% at 8x.
- **Instrument presets** (2026-11-26, `presets/instrument_*.json`, named "Instrument: ..." so they sort together): bass
  (restring -12, soft drive, eq), cello (bow -12, a GUESSED body eq: broad bumps, not a body model), bowed sitar drone
  (bow near the bridge + D drone strings), bell strings (restring +12, stretch 400 cents), talking guitar (the crunch
  amp WITHOUT its cab, as a talk box takes the amp's output, then mouth with follow 2 from oo). Each has its own panel
  and notes saying what is physics and what is a guess; each has a reference recording; PluginTest: -21.0 / -19.0 /
  -19.3 / -20.6 dBFS at the auto level.
  **More instruments** (2026-11-30, from the existing blocks, demos 70-81 in out/examples): singing cello (bow -12 ->
  mouth, oo to ah with follow 2), bowed bell (bow -> body bell C4), string choir (strings -> mouth oh/ah), gamelan guitar
  (restring +12 stiff -> body bar C5 struck near its end), throat-singing bass (restring -12 -> soft drive -> overtone
  mouth, follow 3), alien glass voice (mouth tuned E6, lip_reflection 0.985, follow -3 -> body glass E5). With the reed:
  clarinet (breath 0.6), bass clarinet (-12, bell 900 Hz), honking reed (embouchure 0.55, bell 3 kHz -> soft drive 14 dB
  -> mid peak). Each has a reference recording and its own panel.
- **Effects without an amp** (2026-11-27, `presets/effect_*.json`, "Effect: ..."): strings, restring (octave down), bow,
  talk box (mouth, meant AFTER another amp: an eq gives back the 11 dB the tube took off a crunch amp's sound). The
  preset key `"auto_level": false` = no output gain at all (makeup 1, also over a kept level), so an effect leaves the
  guitar's level for the amp after it; the status says "auto level off". (The user noticed the plugin changed the level
  with no blocks: the auto level did, -2.95 dB on the test DI; the oversampling adds 6 samples and a -53 dB difference.)
  PluginTest: an empty chain with auto_level off = the input within 0.01 dB; strings/restring/bow within 6 dB of the
  guitar (-14.8 / -15.7 / -17.7 vs -17.1 dBFS: effect_strings uses mix_db -18, at 0 dB its halo was 15.5 dB louder).
  The gated presets (german_high_gain, us_hotrod_lead, us_modern_high_gain) have a **Gate** knob first (-80..-30 dB;
  their -55 dB = 5): a guitar with -50 dBV hum kept the gate open and us_modern_high_gain played the hum at -19.3 dBFS,
  as loud as playing.
- **X-ray listening** (2026-11-26): hear only what one block adds. A TWIN engine runs beside the amp on the same
  input: the same preset with that block switched off (`CustomAmpProcessor::twinPreset`: gain/power `linear: true`,
  sag/feedback amount 0, eq/tonestack/gate/ir/room/strings left out; a split can not; the panel is dropped), built on
  its own `twinBuilder` at the amp's own output level (`fixedLevel` = the amp's makeup; if a load re-measures the amp,
  `twinStale` rebuilds it). Listen modes: normal, only what it adds (amp minus twin), without it (the twin). The audio
  thread copies the input for the twin before the amp overwrites it; a new twin fades in over 30 ms; `catchUp` plays
  either engine what arrived after its warm-up. Edits rebuild the twin (`setPresetText` -> `requestTwinBuild`); a
  block that is gone stops X-ray. UI: right-click a block's name in the chain editor; the header button shows what you
  hear. `linear` (gain: the curve becomes the straight line through the working point, `Curve::Kind::line`, no bias
  shift; power: small-signal gain, no crossover/shift/transformer saturation, constant current so no sag). Checked:
  EngineTest: quiet playing the twin is 0.000% from the real 12AX7 and EL34 pair, at 0.5 V the triode 2.64% H2 and its
  twin 0; PluginTest: X-ray of an eq that changes nothing = -180 dB (the two line up sample for sample); of an 18 dB
  tube stage "only what it adds" +2.7 dB against the amp (its linear twin is +6.9 dB: what clipping adds is mostly the
  peaks it cuts); stop = the amp again (0.000 dB); a split refuses. Costs a second amp's CPU while on.
- **Presets**: every unknown setting name is an error (`check_keys`), so typos never pass silently.
- **Front panel** (`panel`, top-level preset key, at most 8 knobs): `{label, block, setting, range}`. `block` = an id
  (found anywhere: main chain, feedback chains, split paths); `setting` = a NUMBER setting from `settings.json`, or a
  dot path into a band list or split paths (`path.0.gain_db`, `bands.1.gain_db`, `paths.0.level_db`); `range` = the
  values at knob 0 and 10 (may run backwards: Presence `[0, -12]`), default = the setting's min/max in settings.json.
  It does not change the sound. `Panel.cpp` reads and checks it; `plugin/tests/panel_cases.json` holds the cases
  whose exact error messages PluginTest checks.
  Built-in presets: signal-flow order (Gain, Bass, Middle, Treble, Presence, Master); gain `drive_db` knobs use
  `[0, 40]`, level knobs `[-40, 0]`, eq-band tone knobs `[-12, 12]`.

## shared/settings.json: the one place for help text

Every setting has: label, type, unit, min/max (plugin knob range), default, `short` (one line) and
`tooltip` (detailed). The plugin shows these as hover tooltips. **When you add, rename or change the
default of a setting, update this file in the same change.** Names, choices and defaults must match the code:
`EngineTest check` compares them (the names from each block's "Allowed:" error, every default by playing a block
with and without it, every choice by building it).
Write the text in plain, simple English (the user is not a native English speaker).

## Checks done so far (redo them after changing the DSP)

Most of these were Python tests (deleted 2026-11-24; see git history). The ones `EngineTest check` still runs on the
C++ engine: the tone stack against Yeh and Smith (0.00034 dB), the 12AX7 operating point and harmonics (204.7 V,
0.953 mA, gain 60.9; H2 2.64%, H3 0.126%; cold -2.5 V at 2 V: 24.0%), the feedback equation (5.0000; shelf 5.003 /
8.051; loop gain 63: 0.4922; positive 4.0000 / 10.0000), the six datasheet points exactly, output power (47.9 / 45.1 /
17.1 / 22.0 / 100.0 / 100.0 W), even-harmonic cancelling (0.0000%, 0.95% at 10% mismatch). The rest are history:

- Oversampling: hard clip of a 4.5 kHz tone, fold-back noise 21 dB below the harmonics at 1x, 62 dB at 8x.
- Chunked oversampling equals one-piece processing (difference ~1e-15).
- Sag on a loud burst: headroom 0.91 -> 0.54 in ~20 ms, back in ~600 ms; quiet sound unchanged.
- Feedback, linear inner gain 10, amount 0.1: closed-loop gain 5.000 at 200 Hz, 1 kHz and 5 kHz.
  With a -12 dB high shelf in the path: matches the exact theory (5.00 at 200 Hz, 8.05 at 8 kHz).
- Feedback at the same output level: distortion 0.83% with feedback vs 3.99% without.
- Feedback with loop gain 63 stays stable and matches theory.
- Feedback with amount 0 equals a plain gain stage (only the first/last 1 ms of a file differ).
- Feedback speed: ~1 s of work per 1 s of audio (4x).
- Bias shift 1.0, tube curve, 220 Hz: loud part (amplitude 3) then soft (0.8). Soft note 0-40 ms after:
  level 0.47 vs 0.72 alone, 2nd harmonic 15.6% vs 3.1%; back to normal after ~100 ms.
  Loop (tick) vs normal (process): 0.08% apart (the loop tracks the shift at the higher rate).
- Split: two empty paths = 2x input, one inverted = exact silence, nested split with feedback matches theory
  (1.9988), sag reaches a gain inside a path.
- Gate: hiss -70 dB, note -23 dB, threshold -50: hiss -> -150 dB, note unchanged, opens in 0.3 ms.
  High-gain amp: gate placed after the amp leaves hiss at -11.5 dB (never closes); gate at the input with
  apply_after the last stage: -79 dB. Fading note with hiss -70, threshold -55: hysteresis 0 = 4-8 state
  changes (chatter), 3 = 2 (clean), 6 = 1 (never closes: closing point under the hiss peaks).
- Tonestack: circuit solver vs the Yeh & Smith closed form, 12 knob settings x 2 styles: within 0.0003 dB.
  Digital vs analog: 0.01 dB up to 10 kHz at 48 kHz. All knobs at 5: mid dip at ~700 Hz (british, -4.7 dB)
  and ~760 Hz (american, -6.9 dB). b0 > 0 for all tested settings of every style at 48 and 192 kHz.
  James at 5/5: flat within 0.8 dB (40 Hz-8 kHz); bass/treble beyond +-12 dB; top_boost = the fmv netlist at mid 10.
- Triode 12AX7, 300 V, 100k, -1.5 V: plate 205 V, 0.95 mA, gain 61 (real tube data: ~190-205 V, ~60).
  At 0.5 V: 2.6% 2nd / 0.1% 3rd harmonic. Cold bias -2.5 V at 2 V: 24% 2nd harmonic.
  Bias shift on a triode starts at grid current (1.2 V peak: none, 1.8 V: yes).
- Power: datasheet points hit exactly (EL34 100 mA 11 mA/V, 6L6GC 72/6, EL84 48/11.3, 6V6GT 45/4.1).
  Max output: EL34 pair 48 W, 6L6GC 45 W, EL84 17 W, 6V6GT 22 W, KT88 and 6550 100 W (their sheets). Matched pair: 0.00% 2nd harmonic;
  10% mismatch: 0.95%. EL34 450 V, 10 V drive: bias -38 V 0.24%, -45 V 1.61% (crossover).
  Bias shift 0.5: soft note after a loud part 5.4% vs 3.1% alone, normal again after ~250 ms.
- After any change: every preset must still equal its reference recording when the change should not affect it
  (`EngineTest check`; today: -300 dB, identical).

C++ checks:
- C++ against Python (`tools/cpp_check.py`, until 2026-11-24), 1 s of the test DI, all 10 presets: core at 384 kHz (no oversampling on either side)
  -159 to -210 dB below the output peak (-159 = the feedback solver's 1e-10 tolerance); tail (cab IR) -137 dB
  (the `float` FFT in the convolver).
  It also ran `tests/presets/` (test-only presets for parts no built-in preset uses): KT88 + james -131 dB,
  6550 + top_boost + positive feedback -180 dB. The james circuit alone is -132 dB: a 4th-order filter at 384 kHz
  is very sensitive to the last digits of its coefficients (not a wiring difference: that would be near 0 dB), and it
  makes last-digit differences in its input about 67 dB bigger.
  A preset whose loop RINGS can not be compared: tiny differences grow with the ringing (about 3 dB per 100 ms).
  kt88_james had feedback 0.05 and rang at 10 Hz on its own after 1 s (35 V rms in silence, Python the same): the two
  10 Hz high-passes in its loop (each a 2nd-order filter) turn the phase by 180 degrees at 10 Hz. It rings from 0.04
  up, so it now uses 0.02. Every built-in preset goes quiet (about 3e-11) after the input stops.
- Full plugin engine vs Python with its own per-stage oversampling (history), 220 Hz at 0.05/0.2/0.5 V, no cab: harmonics'
  share within 0.2 points on every preset at 8x and 4x; low/mid/high balance of the riff within 1%.
- CPU (10 s riff, 48 kHz, 8x, 256-sample blocks): 2.6-8.7% of one core (feedback presets 5.7-8.7%; they were
  10-13.8% before the faster solver of 2026-11-24, then 6.8-9.8% before the divides came out of the loop).
  brit_800 without its loop: 4.3%; with the feedback amount at 0 the loop still costs its 2 tries per sample. Build time
  36-216 ms. Latency 6 samples at 8x (0.13 ms at 48 kHz), 4 samples at 2x.
- Cab IR level: the 48 kHz test IR gives 1 kHz at 9.48 dB in 44.1/48/96 kHz sessions (before the
  `ir_rate / rate` fix: 8.76 / 9.48 / 15.50 dB). C++ vs Python tail at 96 and 44.1 kHz: -143 / -137 dB.
- `PluginTest`: all built-in presets come out at -20 +/- 0.3 dBFS; a typo in a watched preset file shows the error
  and keeps the old amp playing; fixing the file reloads it; quality, saved state and the editor work; all 120
  blocks/paths of the built-in presets open in the inspector; moving the treble slider changes the preset and
  keeps the level; Save as writes the change. Undo: a drag of 6 slider moves is one step (fails with the merge
  window at 0 ms), the selection and the slider come back, a preset load comes back with its level, a new edit
  clears redo, undo to an old file version is marked edited. Copy/paste: duplicating the feedback loop gives
  nfb_2/pi_2/pa_2 and still builds, paste = same block, cut + undo, paste with nothing selected goes at the end,
  id rules (inner sag targets follow, outside targets stay, nfb_2 -> nfb_3, block/path mix-ups refused). The test
  saves and restores the clipboard text. A gain stage pasted at the end lands before the cab IR and builds; a sag
  can not be pasted into the feedback loop; duplicating `pi` inside it gives `pi_3`. Front panel: the 19 shared
  cases give their exact errors; every built-in preset has its own panel and builds; brit_800's knobs show
  the preset (Gain 7.00 = -12 dB of -40..0, Master 5.75); moving knob parameters from the DAW writes master 0 dB and
  presence -12 dB (backwards range) with the level kept; 5 knob moves 150 ms apart are one undo step; a preset without
  a panel gets 4 guessed knobs that work; Put on the front panel adds ids, stops at 8; a wrong panel shows
  "panel knob 1: no block has the id 'v2'". (PluginTest prints every line at once, so a crash shows where it was.)
- Click test (two plugins, the same plucked note in real time, one gets an edit you can not hear): biggest
  difference -57 dB below the peak. Without warm-up and fade: -0.8 dB (a full click); warm-up alone: -27 dB.
  (A first version of this test, "biggest step between samples" under a steady note, passed even without
  warm-up: always check that a test fails when the thing it tests is switched off.)
- `PluginTest --snapshot <folder>` saves pictures of the window (used for the walkthrough page), and of the signal
  view of brit_800 (220 Hz sine at 0.1 and 0.5 V, time and spectrum; 110 Hz loud-then-soft).
- Signal view (PluginTest): brit_800 gives 14 strips (input, 12 blocks with the loop's two indented, and "supply of
  pa"); the input sine is 0.500 V with H2 at 1e-6; the supply strip is B+ / plate_v (0.5 V sine: 443 -> 436 V with its
  80 ohm silicon supply); the loop's power block is recorded at the core rate; a click selects the block; one 12AX7
  stage (300 V, 100k, -1.5 V) at 0.5 V shows H2 2.64% and H3 0.126% = the old Python version's numbers; a broken
  preset shows its error. What it showed about brit_800: even a 0.1 V sine comes out of v2a as a square wave, and its
  OLD sag block sat at 0.85 (fully down) for any playing level, so it never "breathed": that is why the presets now
  use the rectifier supply. PluginTest finds brit_800's blocks by place (nfb = 9th block): a change to brit_800's
  chain needs those places changed too.


## The C++ plugin (keep these rules)

- **The math was checked against a Python copy** (until 2026-11-24) and is now checked against theory and the
  reference recordings. `numpyArange` copies NumPy's `arange` exactly: the tube tables were first made with NumPy,
  and keeping its grid keeps the sound the same. Keep the error messages exact: `panel_cases.json` and the
  settings check read them.
- **Oversampling:** the plugin oversamples the WHOLE amp once (JUCE `Oversampling<double>`, polyphase IIR,
  integer latency) instead of per gain stage. Blocks ignore their own `oversample` setting in the plugin.
  The Quality knob (2x/4x/8x) is for 44.1/48 kHz; at 88.2/96 kHz it uses half, at 176.4/192 kHz a quarter,
  so the amp always runs at about the same rate. All filter state is `double`.
- **Core and tail:** `tailStart()` cuts the chain at the first `ir` of the run of `ir`/`eq` blocks at the end.
  Everything before runs oversampled ("core"), the rest at the normal rate ("tail"). So in the plugin an `ir`
  block must be at the end and not inside split/feedback; a gate's `apply_after` can not name a tail block.
- **Cab IR:** own zero-latency convolver (`Convolver`: first 128 taps direct, the rest FFT in 128-sample
  blocks), NOT `juce::dsp::Convolution` (it loads on its own thread, so tests and the auto level would
  not be repeatable). IR resampling copies `resample_fft` (Bluestein DFT for any length), then multiplies by
  `ir_rate / rate` (both versions), so a cab is equally loud at every session rate. IR file paths:
  absolute, next to the preset, one folder up, or the current folder; not found -> built-in fake 4x12
  (`makeFakeCabIr`; `EngineTest make-audio` writes the same one to audio/) with a note in the status. "Load IR" replaces every ir file.
- **Auto level:** after building, the engine plays a short fake riff (0.5 V peak) TWICE and sets its output so the
  second time averages -20 dBFS, then resets. (Once from silence was untypical for blocks that remember: the talking
  guitar's follow opened every attack to "ah" and it came out 5.8 dB quieter while playing; 2026-11-26.) Amp-style presets put out tens of volts, so this is needed.
- **Threads:** engines are built on a background thread (`Builder`), handed to the audio thread through
  `pendingEngine`, and the old one comes back through `retiredEngine` to be deleted on the message thread.
  Nothing is allocated or freed on the audio thread. A failed build keeps the old engine playing and shows the
  error. `prepareToPlay` builds synchronously. A preset loaded from a file is reloaded when the file changes.
- Input is the average of the input channels (mono amp), output goes to all channels. Non-finite output
  resets the engine (should never happen).
- `COMPANY_NAME "Kursat"` and `PLUGIN_MANUFACTURER_CODE Kurs` are the same as stream-bridge (Ableton groups
  plugins by maker). Never change `PLUGIN_CODE Camp`: saved DAW projects find the plugin by it.
- Plugin knobs (Input, Output, Quality) have their help text in the `plugin` section of `shared/settings.json`.
- **Editing in the window:** click a block (or a split path) in the chain (`ChainView`); the `Inspector` shows
  every setting of that block from `settings.json` (set ones bright, defaults dim, `x` = back to default), with
  a control per type (number = slider with the doc's range and `scale: log`, choice, toggle, text, id list,
  band list = one line per band, tone stack parts typed like `470p`/`33k`). Only the settings of the chosen
  `curve` are shown; changing the curve removes the other curve's settings. Unknown keys (typos) are listed so
  they can be removed. Buttons: up, down, remove, add after, add inside (feedback/path), add path.
  The editor edits its parsed copy of the preset in place (`juce::var` arrays and objects are shared), then
  sends it as text (`setEditedPreset`). Rebuilding the chain view or inspector is always done later
  (`AsyncUpdater`): the click that asked for it may come from a component that the rebuild deletes.
- **Edits keep the output level** (only a preset load, a new IR or the Level button measure it again), so you
  hear what an edit does to the volume. In-window edits make the source `edited:...`: the file is no longer
  watched until **Save as...** (`saveEditedPreset`), and Reload goes back to the saved version.
- **Undo/redo** lives in the processor (survives closing the window; cleared when a DAW project loads): every
  `setPresetText` (load, reload, file change, edit) pushes {source, text, level}; undo restores the level too.
  Undoing to a `file:` step whose text is no longer the file makes it `edited:` (or the watcher would replace it).
  The editor merges small edits (no inspector rebuild) to the same block within 0.8 s into one step (a slider
  drag). After undo or a reload, the editor finds the selected list's place in the new preset (`findList` /
  `followPath`) and keeps the selection if the block type there is the same.
- **Copy/paste:** the system clipboard holds the block (or split path) as JSON text, so it works between plugin
  instances and with text editors. Paste goes after the selection (no selection: end of the main chain), through
  `makePastedItem`: a block only into a chain, a path only after a path; ids that are taken get a number
  (`v2` -> `v2_2`, `v2_2` -> `v2_3`), and `targets`/`apply_after` inside the pasted item follow the new names
  (references to blocks outside it stay). Keys: Ctrl+C/X/V/D, Delete (removes without copying).
  Windows lets one program at a time open the clipboard and JUCE tries once; other programs (clipboard history)
  read every new copy at once. So copy waits 20 ms and checks (up to 5 times), and paste falls back to the
  plugin's own last copy when the clipboard has no block. (Before this, the copy test failed 2 runs out of 3.)
  Some program on the user's PC sometimes holds the clipboard open for minutes (10 of 10 opens failed, also for
  PowerShell); then PluginTest's copy test prints "skip" with that reason instead of failing (it checks with
  `OpenClipboard` whether ANY program could open it). A copy bug still fails whenever the clipboard is free.
- **Drag and drop** (2026-11-27, the user found adding/removing blocks hard): drag a block's (or split path's) NAME in
  the chain to move it; `ChainView` keeps a drop place (`Slot`) above every block and path and at the end of every list
  (of an empty loop or path: under its name), draws a line at the nearest one (between places at the same height the
  mouse's x picks the depth: further left = the outer list) and scrolls near the edges. `BlockPalette` above the chain:
  a chip per block type (drag into the chain = add there, click = add at the end, like "Add block...") and Remove (drop a
  block on it). The editor is the `DragAndDropContainer`; the rules are `placeProblem` (a path only among paths, only
  eq/tonestack/gain/power into a loop, nothing into itself) and `moveItem` (index counted before the move). Checked
  (PluginTest, through `ChainView::dropAt` at a block's name: a real mouse drag is JUCE's own code): v1a above divider,
  the same place = nothing, ir or the loop itself into the loop refused, master into the loop between pi and pa (builds),
  a new gate at the start (selected), a new sag into the loop refused, undo. The block types (settings.json
  `common.type.choices`, also the "Add block..." menu) were missing restring, bow and mouth until then.
- **Where new blocks go:** "Add block..." and paste with nothing selected go at `endInsertIndex`: before the
  cab (`amp::tailStart`), since only eq/ir can follow it; an eq or ir goes at the very end. Inside a feedback
  loop (`isLoopChain`), "Add after..." offers only eq/tonestack/gain/power and paste refuses other blocks.
- **Feedback solver (same answer as the plain search within 1e-10, much faster):** `solveFallingFast` first guesses
  from the last three answers (3y1 - 3y2 + y3), then jumps with the slope the last sample ended with (Newton with an
  old slope, at most 2 jumps), else falls back to the plain bracketing search. 2.48 tries per sample on brit_800
  (was about 5). The answer is always the LAST value tried, so `commitTried()` moves every filter and tube on from
  what its last `peek()` remembered (`triedIn/triedOut`, `triedG`, `triedU`) instead of running the loop again:
  bit-identical output. Keep that rule if the solver changes.
  Inside a loop every step waits for the one before, and a divide takes 3-4 times as long as a multiply. So the
  tries only multiply: the tables keep `1 / step` (`tablePerVolt`, `perVolt`), `gridClamp` multiplies by `1 / gridKneeV`,
  the gain stage works out `drive / h` once per sample (`beginSample`), and the power pair works out everything that
  depends on the sag headroom only when it changes (`PushPull::supply`). 12-18% less CPU on the feedback presets; the
  results move only in the last digit. (Measured and NOT kept: `fa * (1 / slope)` in the solver, continuing the last
  two slopes for the first jump, a looser tolerance: 1e-8 saved only 3-8%.)
- **Swapping engines without a click:** the new engine is warmed up with the last 0.25 s of input (a history
  ring the audio thread writes), keeps catching up on the builder thread until less than one block is missing,
  the audio thread plays it the last few samples just before the swap, then old and new cross-fade over 30 ms.
  Triode tables are cached (they took most of the build time).
- **Front panel** (`PanelView`, shown first; "Edit chain" switches, the processor remembers the view): the preset's
  `panel` knobs, or guessed ones without it (the first main-chain tone stack's bass/mid/treble, the last main-chain
  eq's level as Master; guessed knobs point at blocks by place, so they need no ids). The knobs are 8 plugin
  parameters `knob_1..knob_8` (0-10, the DAW only sees "Knob N"). The processor polls them in its 100 ms timer
  (`applyKnobChanges`): a knob more than 0.01 from where the preset puts it is written into the preset as an edit
  (level kept, undo, click-free swap); moves of the same knob within 0.8 s are one undo step. Every preset change
  (`updatePanel`) moves the parameters to the preset's values. A wrong panel is a preset error (checked in
  `buildEngine` after the engine). Right-click a number slider or band slider in the inspector:
  "Put on the front panel" (`MenuSlider`); a guessed panel is first written into the preset (blocks get ids like
  `tonestack`). Right-click a knob: rename (or double-click its name), remove, show in the chain editor.
  The block keys (Ctrl+C/X/V/D, Delete) only work in the chain editor.
- **Meters and tuner** (`MeterView`, in the header between the knobs and the status box, 2026-11-26): In (after
  the Input knob: what the amp gets, 0 dB = 1 V) and Out (what leaves the plugin) as peak bars falling 20 dB/s, a clip
  light each held 2 s (In: the RAW interface input reached full scale; Out: the output did; a click clears them); a
  tuner (the note at the amp's input, cents, a needle, green within 3 cents); CPU = the share of each block's real
  time `processBlock` needed (smoothed; it rises when the PC is busy, which is what matters for dropouts). The audio
  thread writes `CustomAmpProcessor::Meters` (atomics: peaks raised with compare-exchange, read and set back to 0 by
  the editor 30 times a second). The tuner is an `amp::Player` (the room's settings) on the input, run only while a
  MeterView is showing (`tunerOn`). Checked (PluginTest): A2 +10 cents at 0.5 V -> "A2 10.02 cents", In -6.02 dB;
  full scale -> clip; silence -> no note; tuner off -> it does not run; CPU on brit_800 8.9% with the tuner, 9.4%
  without (no measurable cost; a first run showed 23-29%: the PC was busy).
- **Signal view** (`SignalView`, "Signals" in the chain editor; the processor remembers it): for LEARNING what each
  block does. It never touches the sound: on its own thread it builds its own `Engine` (output level fixed at 1, same
  rate and oversampling as the plugin) from the editor's preset TEXT (a `juce::var` is not safe to share across
  threads), plays a test signal (sine, plucked note, power chord, loud-then-soft, or the last 0.6 s of real input),
  and records every block's output through `Block::probe` (`runBlocks` adds each buffer; inside a feedback loop the
  answer of each sample, from `Feedback::tried`). Sag records its headroom, a gate with apply_after its gain
  (`probeValues`). Strips follow `flatten()` order (block, then the blocks inside it) = the preset walked the same way.
  Sine: 0.5 s run-up so it has settled; notes start from silence. Time view: min/max per pixel column. Frequency
  view: 0.171 s (2^16 samples at 384 kHz), Blackman-Harris window, dB of a sine's peak volts; for a sine the summary
  gives THD and H2-H4. Harmonic levels ADD the power of the bins around k x the note: the highest bin alone was up to
  0.8 dB off (220 Hz falls between bins, 440 Hz on one), which showed 2.84% instead of the true 2.64%.
  Running it costs nothing while it is hidden (it runs when shown); the probes cost the audio path one pointer check
  per block and one store per loop try.
  **Curve view** (2026-11-26): each block's output against its INPUT over the time span (`Block::probeIn`, recorded
  before `process` in `runBlocks`; inside a loop the input of the answer, `Feedback::triedIn`). Not for the input,
  sag, gate, supply and room strips. Checked (PluginTest): a hard clip x4 without coupling = clip (4 x input) to 6e-8
  over 65664 pairs; pi inside brit_800's loop has its 65664 inputs. What it shows on brit_800 at 0.5 V: v1a an ellipse
  (its filters' phase), v1b a one-sided clipping curve, v2a two paths (bias shift memory), master a straight line.
  **Response view** (2026-11-30, the user picked it from a list of ideas): "Response" plays a sweep (exponential,
  10 Hz to 21.6 kHz (0.45 x the rate) in 0.5 s, then 0.35 s of silence; the signal "Sweep") at the Peak level, and every
  strip shows its frequency response by Farina's method (`SweepAnalysis`, one per sample rate: the recording convolved
  with the sweep's inverse, the linear impulse response found within 30 ms after the inverse's length, a window from 5
  ms before to 300 ms after it, its spectrum averaged over 1/24 octave on 400 log points 20 Hz-20 kHz, divided by the
  sweep's own). The harmonics a clipping block makes land earlier (the 2nd 50 ms) and are left out, so a clipping block
  shows its best straight-line version AT that level (they are what the Frequency view shows). White: the block alone
  (its output's response from the amp's input minus its input's: works inside loops too); grey: input to here; both
  against their own 1 kHz, the summary gives the real gains. Checked (PluginTest): a +6 dB peak eq 6.00 at 1 kHz and 0.03
  at 50 Hz, a lowpass1 -3.01 at its corner, the two in a row 5.03 at 1 kHz (6 - 0.97), a hard clip x4 at 0.5 V 7.73 dB
  (12.04 unclipped) and flat within 0.02 dB 40 Hz-15 kHz (a clipper without memory: if the harmonics leaked, it would not
  be). Runs on the view's own thread: two FFTs of 2^19 per strip at 8x (not timed).
  **A/B** ("Keep as A", `keepAsA`): copies the strips; each strip draws its A (orange) behind the new signal (white) on
  one scale, in all three views, with A's first summary line under its own. A strip's A = the kept strip with the
  same name without its number ("gain  g1") and indent, the same how-many-th of that name (`heldFor`). Checked
  (PluginTest): an eq inserted before g1 and g1's drive changed: g1 (now block 2) finds its A (peak 1.000 V) under the
  new one (0.500 V); the new eq has none; dropping A clears it.

## Releases (option B chosen: the JUCE plugin)

**Releases are made on this PC (2026-11-26, the user's choice: no GitHub Actions minutes):**
`powershell -ExecutionPolicy Bypass -File release.ps1 -Version 0.2.0`. It refuses unless main is clean and equal to
origin/main, the tag is new (here and on GitHub) and `gh` is logged in; tags `v<Version>` locally FIRST (the plugin's
version comes from `git describe` at configure time), runs check.bat (on failure the tag is removed), builds the
installer (`ISCC /DAppVersion=<Version>`) and the two zips into `build\release\`, asks "yes", then pushes the tag and
runs `gh release create <tag> <files> --verify-tag` with the same notes the workflow used. Tools (winget, pinned):
Inno Setup 6.7.3 (`JRSoftware.InnoSetup`, installed per user: `%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe`) and
GitHub CLI 2.106.0 (`GitHub.cli`, `C:\Program Files\GitHub CLI\gh.exe`); the user runs `gh auth login` once (never
read their token). Tested: it stops with "gh is not logged in" and on a bad version; ISCC built a 5.2 MB installer.
A locked Windows clipboard (another program holding it; 20 of 20 opens failed on 2026-11-26) fails PluginTest's
copy test, which then blocks a release until the clipboard is free.

The old way, still there for a manual run, like the user's `github.com/kuzunlu/stream-bridge`:
- `.github/workflows/build.yml` on `windows-latest`: ONLY "Run workflow" on the Actions page builds (the tag trigger was
  removed, or `release.ps1`'s tag push would also build there and try to publish the same release again): `build.bat`,
  `PluginTest`, the installer, and for a tag ref `gh release create`.
  Actions are pinned by commit SHA (the same ones as stream-bridge). The repo is private: a release is only
  visible to people with access, and Actions minutes come from the user's allowance (Windows counts double).
- `installer/CustomAmp.iss` (Inno Setup 6, installed in CI with `choco install innosetup`; not installed on
  this machine), built with `ISCC /DAppVersion=<tag without v>`, output in `build/installer/`. Fixed `AppId`
  `42251C65-E078-4E35-A11F-D050236631F0` (never change it). Installs the VST3 into `{commoncf64}\VST3`, the
  standalone app into `{autopf}\Custom Amp` (Start menu entry), and the presets as editable files into
  `{commondocs}\Custom Amp\Presets` (Public Documents: writable by every user; never overwritten by an
  update, kept on uninstall). **Open...** starts in that folder when the current preset is a built-in one.
- Version from `git describe --tags --match "v[0-9]*"` (CMake sets `CUSTOM_AMP_VERSION`, shown at the end of
  the status box); `dev` / `v0.0.0` when there is no tag.
- `.gitattributes` keeps `.bat` files CRLF (cmd misreads `goto` labels with LF).
- Pushing the tag is the publishing step: always ask the user first.

## Status

Pushed to `github.com/kuzunlu/custom-amp` (branch `main`). Releases: tags `v0.1.0` and `v0.1.1` pushed on 2026-11-23
(the build before it passed on GitHub; the user checks the Actions page, `gh` is not installed here).
Done (also room, strings, restring, bow, mouth, instrument presets, meters, X-ray): eq, gain (curves soft/tube/diode/hard/custom/triode, bias shift, `plate_volts`), tonestack (from part
values; styles british, american, top_boost, james), power (push-pull EL34/6L6GC/EL84/6V6GT/KT88/6550), sag,
feedback (also positive), split, gate, ir, rectifier supply on the power block;
simple presets (clean, crunch, high_gain) and 7 amp-style presets (see README).
C++ plugin: the engine (all blocks), VST3 + standalone, preset menu (built-in presets) + open/watch a preset
file, Load IR, Input/Output/Quality, status box, chain view + inspector to edit every setting and add/move/remove
blocks, Save as, Level, undo/redo, copy/paste/duplicate, front panel (8 automatable knobs), click-free engine swaps,
signal view (every block's waveform or spectrum for a test signal). Checked (see above). Not yet tried in a real DAW by the user.
Next ideas: compare the amp-style presets with recordings of real amps (the Plexi-style one does not clean up
when played softly, see its notes); sag targets before the sag block (real amps: the power stage's current
sags the preamp supply too). Python's whole-file design was what blocked it; in C++ it can be done by letting
earlier blocks use the supply of the block (or sample) before.
The fake DI uses a triangle pluck shape plus a pickup low-pass. A white-noise pluck was far too bright
(half its energy above 2 kHz) and made the presets look wrong.
The user often can not listen to the output, so report measured numbers, not only "it sounds right".
