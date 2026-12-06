#include "TapeDsp.h"

namespace
{
    constexpr double emphLowHz = 100.0, emphHighHz = 8000.0, emphQ = 0.6;
    constexpr double biasTrebleHz = 10000.0;
    constexpr float compThreshold = 0.6f, compRatio = 1.6f;
    constexpr float tapeReference = 0.5f;   // 0 dBFS bei Drive 0 = halber Sättigungspegel (Band nicht übersteuert)
    constexpr double wowHz = 0.55, flutterHz = 6.3, flutterHz2 = 9.7;
    constexpr double baseDelayMs = 0.5, wowDepthMs = 0.15, flutterDepthMs = 0.006, driftDepthMs = 0.1;
    constexpr int ringSize = 4096, coefficientInterval = 16;

    /** Bias -1..+1 -> Höhen in dB (über-Bias dämpft, unter-Bias hellt leicht auf). */
    double biasTrebleDb (float bias) { return bias > 0.0f ? -3.0 * bias : -1.5 * bias; }

    float hermite (float xm1, float x0, float x1, float x2, float t) noexcept
    {
        const float c1 = 0.5f * (x1 - xm1);
        const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
        const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
        return ((c3 * t + c2) * t + c1) * t + x0;
    }
}

TapeDsp::SpeedShape TapeDsp::speedShape (Speed s)
{
    switch (s)
    {
        case Speed::ips7_5: return { 45.0,  2.5, 1.1, 14.0, 12000.0, 1.4 };
        case Speed::ips30:  return { 110.0, 1.2, 0.9, 22.0, 26000.0, 0.8 };
        case Speed::ips15:
        default:            return { 75.0,  1.8, 1.0, 18.0, 20000.0, 1.0 };
    }
}

void TapeDsp::Filters::configure (Speed speed, float lowEmphDb, float highEmphDb, float bias, double sr)
{
    const auto sp = speedShape (speed);
    lowEmph.set (Svf::Mode::lowShelf, emphLowHz, emphQ, lowEmphDb, sr);
    highEmph.set (Svf::Mode::highShelf, emphHighHz, emphQ, highEmphDb, sr);
    recordLoss.set (Svf::Mode::lowpass, std::fmin (sp.highLossHz, 0.45 * sr), 0.70710678, 0.0, sr);
    bump.set (Svf::Mode::peak, sp.bumpHz, sp.bumpQ, sp.bumpDb, sr);
    lowCut.set (Svf::Mode::highpass, sp.lowCutHz, 0.6, 0.0, sr);
    biasTreble.set (Svf::Mode::highShelf, biasTrebleHz, 0.6, biasTrebleDb (bias), sr);
}

void TapeDsp::Filters::reset()
{
    for (auto* f : { &lowEmph, &highEmph, &recordLoss, &bump, &lowCut, &biasTreble })
        f->reset();
}

float TapeDsp::inputGain (const Settings& s) noexcept
{
    const float biasFactor = s.bias < 0.0f ? 1.0f - 0.4f * s.bias : 1.0f - 0.25f * s.bias;
    return tapeReference * juce::Decibels::decibelsToGain (juce::jlimit (0.0f, 18.0f, s.driveDb)) * (float) speedShape (s.speed).headroom * biasFactor;
}

float TapeDsp::tapeCurve (float u, float h) noexcept
{
    // weiche Sättigung, Steigung 1 bei 0, nähert sich +-1; dazu unsymmetrischer Anteil (2. Harmonische)
    const float a = std::abs (u);
    const float s = u / std::pow (1.0f + std::pow (a, 2.5f), 0.4f);
    return s + 0.2f * juce::jlimit (0.0f, 1.0f, h) * s * s;
}

void TapeDsp::prepare (double sr, int, int)
{
    sampleRate = sr;
    for (auto* v : { &gain, &harmonicsAmount, &mix, &output, &lowEmph, &highEmph, &biasAmount })
        v->reset (sr, 0.03);
    wowAmount.reset (sr, 0.1);
    baseDelay.reset (sr, 0.1);
    attack = (float) (1.0 - std::exp (-1.0 / (0.010 * sr)));
    release = (float) (1.0 - std::exp (-1.0 / (0.200 * sr)));
    dcCoeff = (float) (1.0 - std::exp (-juce::MathConstants<double>::twoPi * 5.0 / sr));
    delaySamples = juce::roundToInt (baseDelayMs * 0.001 * sr);
    ring.setSize (2, ringSize);
    initialised = false;
    reset();
}

void TapeDsp::reset()
{
    for (auto* v : { &gain, &harmonicsAmount, &mix, &output, &lowEmph, &highEmph, &biasAmount, &wowAmount, &baseDelay })
        v->setCurrentAndTargetValue (v->getTargetValue());
    for (auto& f : filters)
    {
        f.reset();
        f.configure (speedNow, lowEmph.getCurrentValue(), highEmph.getCurrentValue(), biasAmount.getCurrentValue(), sampleRate);
    }
    envelope = 0.0f;
    dcState[0] = dcState[1] = 0.0f;
    ring.clear();
    ringPos = 0;
    wowPhase = flutterPhase = flutterPhase2 = 0.0;
    drift = driftTarget = driftStep = 0.0f;
    driftCounter = 0;
    countdown = 0;
}

void TapeDsp::process (juce::AudioBuffer<float>& buffer, const Settings& s)
{
    const bool first = ! initialised;
    initialised = true;

    const auto set = [first] (juce::SmoothedValue<float>& v, float target)
    {
        first ? v.setCurrentAndTargetValue (target) : v.setTargetValue (target);
    };
    set (gain, inputGain (s));
    set (harmonicsAmount, juce::jlimit (0.0f, 1.0f, s.harmonics));
    set (mix, juce::jlimit (0.0f, 1.0f, s.mix));
    set (output, juce::Decibels::decibelsToGain (juce::jlimit (-12.0f, 12.0f, s.outputDb)));
    set (lowEmph, juce::jlimit (-6.0f, 6.0f, s.lowEmphDb));
    set (highEmph, juce::jlimit (-6.0f, 6.0f, s.highEmphDb));
    set (biasAmount, juce::jlimit (-1.0f, 1.0f, s.bias));

    const float wow = juce::jlimit (0.0f, 1.0f, s.wow);
    set (wowAmount, wow);
    latency = wow > 0.0f ? delaySamples : 0;
    set (baseDelay, wow > 0.0f ? (float) delaySamples : 0.0f);

    const bool speedChanged = s.speed != speedNow;
    speedNow = s.speed;
    if (first || speedChanged)
        for (auto& f : filters)
            f.configure (speedNow, lowEmph.getCurrentValue(), highEmph.getCurrentValue(), biasAmount.getCurrentValue(), sampleRate);

    const int n = buffer.getNumSamples();
    const int numChannels = juce::jmin (2, buffer.getNumChannels());
    const double wowInc = juce::MathConstants<double>::twoPi * wowHz / sampleRate;
    const double flutterInc = juce::MathConstants<double>::twoPi * flutterHz / sampleRate;
    const double flutterInc2 = juce::MathConstants<double>::twoPi * flutterHz2 / sampleRate;
    const float msToSamples = (float) (0.001 * sampleRate);
    const float compExponent = -(1.0f - 1.0f / compRatio) * 0.5f;

    for (int i = 0; i < n; ++i)
    {
        // Emphasis und Bias: Filter beim Glätten alle 16 Samples nachstellen
        if (lowEmph.isSmoothing() || highEmph.isSmoothing() || biasAmount.isSmoothing())
        {
            const float le = lowEmph.getNextValue(), he = highEmph.getNextValue(), b = biasAmount.getNextValue();
            if (--countdown <= 0)
            {
                countdown = coefficientInterval;
                for (int ch = 0; ch < numChannels; ++ch)
                    filters[ch].configure (speedNow, le, he, b, sampleRate);
            }
        }
        else if (countdown > 0)
        {
            countdown = 0;
            for (int ch = 0; ch < numChannels; ++ch)
                filters[ch].configure (speedNow, lowEmph.getTargetValue(), highEmph.getTargetValue(), biasAmount.getTargetValue(), sampleRate);
        }

        const float g = gain.getNextValue(), h = harmonicsAmount.getNextValue(), m = mix.getNextValue(), out = output.getNextValue();

        // Aufnahme: Emphasis, Höhenverlust, ins Band
        float u[2] = {}, dry[2] = {};
        float level = 0.0f;
        for (int ch = 0; ch < numChannels; ++ch)
        {
            auto& f = filters[ch];
            dry[ch] = buffer.getSample (ch, i);
            u[ch] = g * f.recordLoss.process (f.highEmph.process (f.lowEmph.process (dry[ch])));
            level = juce::jmax (level, std::abs (u[ch]));
        }

        // Bandkompression: gemeinsame Hüllkurve, weiches Knie, ab ca. Bandpegel 0,5
        envelope += (level > envelope ? attack : release) * (level - envelope);
        const float ratio = envelope / compThreshold;
        const float gr = std::pow (1.0f + ratio * ratio, compExponent);

        // Wow/Flutter-Modulation (gemeinsam für beide Kanäle)
        const float amount = wowAmount.getNextValue(), base = baseDelay.getNextValue();
        float delay = base;
        if (amount > 0.0f)
        {
            if (--driftCounter <= 0)
            {
                driftCounter = juce::jmax (1, (int) (0.25 * sampleRate));
                driftTarget = random.nextFloat() * 2.0f - 1.0f;
                driftStep = (driftTarget - drift) / (float) driftCounter;
            }
            drift += driftStep;
            const float mod = (float) (wowDepthMs * std::sin (wowPhase)
                                       + flutterDepthMs * (0.7 * std::sin (flutterPhase) + 0.3 * std::sin (flutterPhase2)))
                              + (float) driftDepthMs * drift;
            delay = base + amount * mod * msToSamples;
        }
        wowPhase += wowInc;
        flutterPhase += flutterInc;
        flutterPhase2 += flutterInc2;
        if (wowPhase > juce::MathConstants<double>::twoPi) wowPhase -= juce::MathConstants<double>::twoPi;
        if (flutterPhase > juce::MathConstants<double>::twoPi) flutterPhase -= juce::MathConstants<double>::twoPi;
        if (flutterPhase2 > juce::MathConstants<double>::twoPi) flutterPhase2 -= juce::MathConstants<double>::twoPi;
        delay = juce::jlimit (0.0f, (float) (ringSize - 4), delay);

        for (int ch = 0; ch < numChannels; ++ch)
        {
            auto& f = filters[ch];
            const float v = u[ch] * gr;
            const float shaped = tapeCurve (v, h);
            // Gleichanteil der unsymmetrischen Kennlinie abziehen (nur die Abweichung vom linearen Weg wird gefiltert)
            const float bend = shaped - v;
            dcState[ch] += dcCoeff * (bend - dcState[ch]);
            float y = (v + bend - dcState[ch]) / g;

            // Wiedergabe: Head-Bump, Tiefen-Abfall, Bias-Höhen
            y = f.biasTreble.process (f.lowCut.process (f.bump.process (y)));

            // Mix mit dem Original, dann der Bandlauf (Wow/Flutter betrifft alles)
            float mixed = dry[ch] + m * (y - dry[ch]);

            auto* r = ring.getWritePointer (ch);
            r[ringPos] = mixed;
            if (delay > 0.0f)
            {
                const auto at = [&] (int back) { return r[(ringPos - back + ringSize) & (ringSize - 1)]; };
                const int k = (int) delay;
                const float t = delay - (float) k;
                if (k < 1)
                    mixed = at (0) + t * (at (1) - at (0));
                else
                    mixed = hermite (at (k - 1), at (k), at (k + 1), at (k + 2), t);
            }

            buffer.setSample (ch, i, mixed * out);
        }
        ringPos = (ringPos + 1) & (ringSize - 1);
    }

    for (auto& st : dcState)
        if (! std::isfinite (st) || std::abs (st) < 1.0e-20f)
            st = 0.0f;
    if (! std::isfinite (envelope))
        envelope = 0.0f;
}

double TapeDsp::responseDb (const Settings& s, double hz, double sr)
{
    Filters f;
    f.configure (s.speed, juce::jlimit (-6.0f, 6.0f, s.lowEmphDb), juce::jlimit (-6.0f, 6.0f, s.highEmphDb), juce::jlimit (-1.0f, 1.0f, s.bias), sr);
    const auto tape = f.lowEmph.response (hz, sr) * f.highEmph.response (hz, sr) * f.recordLoss.response (hz, sr)
                    * f.bump.response (hz, sr) * f.lowCut.response (hz, sr) * f.biasTreble.response (hz, sr);
    const double m = juce::jlimit (0.0f, 1.0f, s.mix);
    const auto h = (1.0 - m) + m * tape;
    return 20.0 * std::log10 (std::max (1.0e-9, std::abs (h))) + juce::jlimit (-12.0f, 12.0f, s.outputDb);
}
