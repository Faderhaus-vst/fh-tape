// Messprogramm für FH Tape - läuft im Release-CI, Release nur wenn alles grün ist.
#include "TapeDsp.h"
#include "PbTest.h"
#include <array>
#include <vector>

using namespace pbtest;
using S = TapeDsp::Settings;
using Speed = TapeDsp::Speed;

namespace
{
    constexpr double sr = 48000.0;
    const char* speedName (Speed s) { return s == Speed::ips7_5 ? "7,5 ips" : s == Speed::ips15 ? "15 ips" : "30 ips"; }

    /** Leise und ohne Obertöne: misst den linearen Frequenzgang. */
    S linear (Speed sp)
    {
        S s;
        s.speed = sp;
        s.driveDb = 0.0f;
        s.harmonics = 0.0f;
        return s;
    }

    float measureDb (const S& s, double hz, float amplitude = 0.01f)
    {
        TapeDsp dsp;
        dsp.prepare (sr, 512, 2);
        auto x = sine (hz, 2.0, sr, amplitude);
        dsp.process (x, s);
        return toDb (magnitudeAt (x, hz, sr, 0, 48000, 48000) / amplitude);
    }

    /** Grundton, H2, H3 (relativ zum Grundton) eines 1-kHz-Sinus. */
    std::array<float, 3> harmonics (const S& s, float amplitude)
    {
        TapeDsp dsp;
        dsp.prepare (sr, 512, 2);
        auto x = sine (1000.0, 1.5, sr, amplitude);
        dsp.process (x, s);
        const float f1 = magnitudeAt (x, 1000.0, sr, 0, 24000, 48000);
        return { toDb (f1 / amplitude), toDb (magnitudeAt (x, 2000.0, sr, 0, 24000, 48000) / f1),
                 toDb (magnitudeAt (x, 3000.0, sr, 0, 24000, 48000) / f1) };
    }

    /** Größte relative Abweichung der Periodendauer (gleitend über 8 Perioden) eines 1-kHz-Sinus, in Prozent. */
    float pitchDeviationPercent (const S& s)
    {
        TapeDsp dsp;
        dsp.prepare (sr, 512, 2);
        auto x = sine (1000.0, 4.0, sr, 0.1f);
        for (int start = 0; start < x.getNumSamples(); start += 512)
        {
            juce::AudioBuffer<float> view (x.getArrayOfWritePointers(), 2, start, juce::jmin (512, x.getNumSamples() - start));
            dsp.process (view, s);
        }
        std::vector<double> crossings;
        const auto* d = x.getReadPointer (0);
        for (int i = (int) sr / 2; i < x.getNumSamples(); ++i)
            if (d[i - 1] < 0.0f && d[i] >= 0.0f)
                crossings.push_back (i - 1 + d[i - 1] / (d[i - 1] - d[i]));
        if (crossings.size() < 20)
            return 100.0f;
        const double nominal = sr / 1000.0;
        double worst = 0.0;
        for (size_t i = 8; i < crossings.size(); ++i)
            worst = juce::jmax (worst, std::abs ((crossings[i] - crossings[i - 8]) / 8.0 / nominal - 1.0));
        return (float) (worst * 100.0);
    }
}

int main()
{
    Report r ("FH Tape");

    // Frequenzgang je Geschwindigkeit: Messung = Kurve der Anzeige; Head-Bump und Höhen passend zur Geschwindigkeit
    float bumpHz[3] {};
    for (auto sp : { Speed::ips7_5, Speed::ips15, Speed::ips30 })
    {
        const auto s = linear (sp);
        float worst = 0.0f;
        for (double hz : { 20.0, 30.0, 50.0, 80.0, 120.0, 250.0, 1000.0, 4000.0, 8000.0, 12000.0, 16000.0, 20000.0 })
            worst = juce::jmax (worst, std::abs (measureDb (s, hz) - (float) TapeDsp::responseDb (s, hz, sr)));
        r.check (worst < 0.1f, juce::String (speedName (sp)) + ": Messung = Kurve der Anzeige (größte Abweichung " + fmt (worst, 3) + " dB)");

        const auto shape = TapeDsp::speedShape (sp);
        bumpHz[(int) sp] = (float) shape.bumpHz;
        const float bump = measureDb (s, shape.bumpHz), mid = measureDb (s, 1000.0), sub = measureDb (s, 15.0);
        r.check (bump > 0.8f && bump < 3.0f && std::abs (mid) < 0.2f && sub < bump - 2.0f,
                 juce::String (speedName (sp)) + ": Head-Bump " + fmt (bump) + " dB bei " + juce::String (shape.bumpHz, 0) + " Hz, 1 kHz "
                     + fmt (mid) + " dB, 15 Hz " + fmt (sub) + " dB");
    }
    r.check (bumpHz[0] < bumpHz[1] && bumpHz[1] < bumpHz[2], "Head-Bump wandert mit der Geschwindigkeit nach oben (45 / 75 / 110 Hz)");
    {
        const float h75 = measureDb (linear (Speed::ips7_5), 10000.0), h15 = measureDb (linear (Speed::ips15), 16000.0),
                    h30 = measureDb (linear (Speed::ips30), 16000.0), h15at10 = measureDb (linear (Speed::ips15), 10000.0);
        r.check (h75 < -1.0f && h75 > -4.0f && h15 < -0.1f && h15 > -3.0f && h30 > -1.5f && h30 > h15 && h15at10 > h75 + 0.8f,
                 "Höhen: 7,5 ips " + fmt (h75) + " dB bei 10 kHz (15 ips " + fmt (h15at10) + " dB), 15 ips " + fmt (h15) + " dB / 30 ips "
                     + fmt (h30) + " dB bei 16 kHz");
    }

    // Emphasis und Bias
    {
        S lo = linear (Speed::ips15), hi = lo, base = lo;
        lo.lowEmphDb = 6.0f;
        hi.highEmphDb = 6.0f;
        const float l = measureDb (lo, 40.0) - measureDb (base, 40.0), h = measureDb (hi, 16000.0) - measureDb (base, 16000.0);
        r.check (l > 4.5f && l < 6.5f && h > 4.5f && h < 6.5f, "Emphasis +6 dB: 40 Hz " + fmt (l) + " dB, 16 kHz " + fmt (h) + " dB");

        S over = base, under = base;
        over.bias = 1.0f;
        under.bias = -1.0f;
        const float o = measureDb (over, 15000.0) - measureDb (base, 15000.0), u = measureDb (under, 15000.0) - measureDb (base, 15000.0);
        r.check (o < -2.0f && u > 0.5f, "Bias: über +100 % dämpft 15 kHz um " + fmt (o) + " dB, unter -100 % hellt um " + fmt (u) + " dB auf");

        S cleanBias = base, dirtyBias = base;
        cleanBias.driveDb = dirtyBias.driveDb = 9.0f;
        cleanBias.bias = 1.0f;
        dirtyBias.bias = -1.0f;
        const float c3 = harmonics (cleanBias, 0.25f)[2], d3 = harmonics (dirtyBias, 0.25f)[2];
        r.check (d3 > c3 + 3.0f, "Bias: unter-Bias verzerrt mehr (H3 " + fmt (d3, 1) + " dB gegen " + fmt (c3, 1) + " dB über-Bias)");
    }

    // Sättigung: Obertöne wachsen mit Drive, Harmonics bringt die 2. Harmonische
    {
        S s = linear (Speed::ips15);
        const auto clean = harmonics (s, 0.25f);
        s.driveDb = 12.0f;
        const auto driven = harmonics (s, 0.25f);
        r.check (driven[2] > clean[2] + 10.0f && driven[2] > -50.0f && clean[1] < -100.0f,
                 "Drive 0 -> 12 dB bei -12 dBFS: H3 " + fmt (clean[2], 1) + " -> " + fmt (driven[2], 1) + " dB, H2 ohne Harmonics "
                     + fmt (clean[1], 0) + " dB");

        s.harmonics = 1.0f;
        const auto even = harmonics (s, 0.25f);
        r.check (even[1] > -40.0f && even[1] > driven[1] + 30.0f, "Harmonics 100 %: H2 " + fmt (even[1], 1) + " dB (ohne " + fmt (driven[1], 0) + " dB)");

        // Pegelausgleich: leise Signale bleiben bei jedem Drive gleich laut
        S quiet = linear (Speed::ips15);
        const float q0 = measureDb (quiet, 1000.0, 0.01f);
        quiet.driveDb = 18.0f;
        const float q18 = measureDb (quiet, 1000.0, 0.01f);
        r.check (std::abs (q18 - q0) < 1.0f, "Drive pegelausgeglichen: -40 dBFS bei Drive 0 / 18 dB: " + fmt (q0) + " / " + fmt (q18) + " dB");
    }

    // Kompression: bei Drive steigt der Ausgang weniger als der Eingang, leise bleibt linear
    {
        S s = linear (Speed::ips15);
        s.driveDb = 12.0f;
        const float loud = measureDb (s, 1000.0, 1.0f) + 0.0f, soft = measureDb (s, 1000.0, 0.1f) - 20.0f;
        const float range = (loud + 0.0f) - (soft);   // Ausgangsunterschied in dB bei 20 dB Eingangsunterschied
        S l = linear (Speed::ips15);
        const float a = measureDb (l, 1000.0, 0.003f) + toDb (0.003f), b = measureDb (l, 1000.0, 0.01f) + toDb (0.01f);
        r.check (range < 16.0f && std::abs ((b - a) - 10.46f) < 0.1f,
                 "Bandkompression: 20 dB mehr Eingang bei Drive 12 dB -> " + fmt (range, 1) + " dB mehr Ausgang; leise linear ("
                     + fmt (b - a, 2) + " dB bei 10,46 dB)");
    }

    // Mix 0: Ausgang = Eingang
    {
        S s;
        s.mix = 0.0f;
        s.driveDb = 18.0f;
        TapeDsp dsp;
        dsp.prepare (sr, 512, 2);
        auto x = noise (0.5, sr, 0.5f);
        auto ref = x;
        dsp.process (x, s);
        float diff = 0.0f;
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < x.getNumSamples(); ++i)
                diff = juce::jmax (diff, std::abs (x.getSample (ch, i) - ref.getSample (ch, i)));
        r.check (diff < 1.0e-6f, "Mix 0 %: Ausgang = Eingang");
    }

    // Latenz: 0 ohne Wow/Flutter, 0,5 ms mit (gemeldet = gemessen)
    {
        S s;
        s.mix = 0.0f;
        TapeDsp a;
        a.prepare (sr, 4096, 2);
        auto x = impulse (4096, 100);
        a.process (x, s);
        const int off = indexOfPeak (x) - 100;

        s.wow = 1.0f;
        TapeDsp b;
        b.prepare (sr, 4096, 2);
        auto y = impulse (4096, 100);
        b.process (y, s);
        const int on = indexOfPeak (y) - 100;
        r.check (a.getLatencySamples() == 0 && off == 0 && b.getLatencySamples() == 24 && std::abs (on - 24) <= 1,
                 "Latenz: ohne Wow " + juce::String (a.getLatencySamples()) + " (gemessen " + juce::String (off) + "), mit Wow "
                     + juce::String (b.getLatencySamples()) + " (gemessen " + juce::String (on) + ") Samples");

        // mit Band (Mix 100 %): Impuls bleibt an Ort und Stelle (Filter minimalphasig, Spitze bei Sample 0)
        S t;
        TapeDsp c;
        c.prepare (sr, 4096, 2);
        auto z = impulse (4096, 100);
        z.applyGain (0.25f);
        c.process (z, t);
        r.check (std::abs (indexOfPeak (z) - 100) <= 1, "Latenz mit Band, ohne Wow: Impuls bei +" + juce::String (indexOfPeak (z) - 100) + " Samples");
    }

    // Wow/Flutter: dezent - 0 % ohne Tonhöhenschwankung, 100 % unter 0,5 %
    {
        S s;
        s.wow = 0.0f;
        const float none = pitchDeviationPercent (s);
        s.wow = 1.0f;
        const float full = pitchDeviationPercent (s);
        s.wow = 0.3f;
        const float some = pitchDeviationPercent (s);
        r.check (none < 0.005f && full > 0.03f && full < 0.5f && some < full,
                 "Wow/Flutter: Tonhöhe schwankt um " + fmt (none, 4) + " % (0 %), " + fmt (some, 3) + " % (30 %), " + fmt (full, 3) + " % (100 %)");
    }

    // Stille bleibt still
    {
        S s;
        s.driveDb = 18.0f;
        s.harmonics = 1.0f;
        s.wow = 1.0f;
        s.outputDb = 12.0f;
        TapeDsp dsp;
        dsp.prepare (sr, 512, 2);
        auto x = silence (1.0, sr);
        dsp.process (x, s);
        r.check (peak (x) < 1.0e-7f, "Stille bleibt still (alles aufgedreht)");
    }

    // Keine Knackser beim Umschalten der Geschwindigkeit und beim Drehen
    {
        TapeDsp dsp;
        dsp.prepare (sr, 256, 2);
        auto x = sine (300.0, 3.0, sr, 0.25f);
        S s;
        for (int block = 0; block * 256 < x.getNumSamples(); ++block)
        {
            if (block % 25 == 12)
            {
                s.speed = (Speed) (((int) s.speed + 1) % 3);
                s.driveDb = s.driveDb > 6.0f ? 0.0f : 12.0f;
                s.bias = -s.bias + (s.bias == 0.0f ? 0.8f : 0.0f);
                s.lowEmphDb = s.lowEmphDb > 0.0f ? -6.0f : 6.0f;
                s.wow = s.wow > 0.0f ? 0.0f : 0.5f;
            }
            juce::AudioBuffer<float> view (x.getArrayOfWritePointers(), 2, block * 256, juce::jmin (256, x.getNumSamples() - block * 256));
            dsp.process (view, s);
        }
        // natürlicher größter Schritt dieses Sinus ~0,01; mit Emphasis/Bump etwas mehr
        const float worst = maxStep (x);
        r.check (worst < 0.06f && allFinite (x), "Umschalten mitten im Signal: kein Sprung (größter Schritt " + fmt (worst, 4) + ")");
    }

    // Keine ungültigen Werte: zufällige Einstellungen, lautes Rauschen, Mono, 44,1/48/96 kHz
    {
        juce::Random rng (11);
        bool finite = true;
        float loudest = 0.0f;
        for (double rate : { 44100.0, 48000.0, 96000.0 })
            for (int channels : { 1, 2 })
                for (int run = 0; run < 8; ++run)
                {
                    S s;
                    s.speed = (Speed) rng.nextInt (3);
                    s.driveDb = rng.nextFloat() * 18.0f;
                    s.bias = rng.nextFloat() * 2.0f - 1.0f;
                    s.harmonics = rng.nextFloat();
                    s.lowEmphDb = rng.nextFloat() * 12.0f - 6.0f;
                    s.highEmphDb = rng.nextFloat() * 12.0f - 6.0f;
                    s.wow = rng.nextBool() ? rng.nextFloat() : 0.0f;
                    s.mix = rng.nextFloat();
                    s.outputDb = rng.nextFloat() * 24.0f - 12.0f;
                    TapeDsp dsp;
                    dsp.prepare (rate, 512, channels);
                    auto x = noise (0.5, rate, 2.0f, channels, run + 1);
                    dsp.process (x, s);
                    finite = finite && allFinite (x);
                    loudest = juce::jmax (loudest, peak (x));
                }
        r.check (finite, "keine NaN/Inf: 48 zufällige Einstellungen, Rauschen +6 dBFS, Mono/Stereo, 44,1/48/96 kHz (lautester Wert "
                             + fmt (toDb (loudest), 1) + " dBFS)");
    }

    return r.finish();
}
