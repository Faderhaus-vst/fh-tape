#pragma once

#include <cmath>
#include <complex>

/** Zustandsvariablen-Filter 2. Ordnung (TPT/Trapez, nach A. Simper).
    Alle Typen teilen denselben Kern - Frequenz, Güte und Typ dürfen sich pro Sample ändern, ohne zu knacken.
    response() liefert den exakten Frequenzgang dieser Einstellung (gleiche Formeln wie die Verarbeitung). */
struct Svf
{
    enum class Mode { lowpass, highpass, bandpass, notch, allpass, peak, lowShelf, highShelf };

    void set (Mode mode, double hz, double q, double gainDb, double sampleRate) noexcept
    {
        constexpr double pi = 3.14159265358979323846;
        hz = std::fmin (std::fmax (hz, 1.0), 0.49 * sampleRate);
        q = std::fmax (q, 0.025);
        const double A = std::pow (10.0, gainDb / 40.0);

        g = std::tan (pi * hz / sampleRate);
        k = 1.0 / q;
        m0 = 0.0; m1 = 0.0; m2 = 0.0;

        switch (mode)
        {
            case Mode::lowpass:   m2 = 1.0; break;
            case Mode::highpass:  m0 = 1.0; m1 = -k; m2 = -1.0; break;
            case Mode::bandpass:  m1 = k; break;                                  // Spitze 0 dB
            case Mode::notch:     m0 = 1.0; m1 = -k; break;
            case Mode::allpass:   m0 = 1.0; m1 = -2.0 * k; break;
            case Mode::peak:      k = 1.0 / (q * A); m0 = 1.0; m1 = k * (A * A - 1.0); break;
            case Mode::lowShelf:  g /= std::sqrt (A); m0 = 1.0; m1 = k * (A - 1.0); m2 = A * A - 1.0; break;
            case Mode::highShelf: g *= std::sqrt (A); m0 = A * A; m1 = k * (1.0 - A) * A; m2 = 1.0 - A * A; break;
        }

        a1 = 1.0 / (1.0 + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }

    void reset() noexcept { ic1 = ic2 = 0.0; }

    float process (float input) noexcept
    {
        const double v0 = input;
        const double v3 = v0 - ic2;
        const double v1 = a1 * ic1 + a2 * v3;
        const double v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0 * v1 - ic1;
        ic2 = 2.0 * v2 - ic2;
        return (float) (m0 * v0 + m1 * v1 + m2 * v2);
    }

    /** Komplexer Frequenzgang bei 'hz' (exakt, über die Bilinear-Transformation). */
    std::complex<double> response (double hz, double sampleRate) const noexcept
    {
        constexpr double pi = 3.14159265358979323846;
        const std::complex<double> s (0.0, std::tan (pi * std::fmin (hz, 0.4999 * sampleRate) / sampleRate) / g);
        const auto d = s * s + k * s + 1.0;
        return m0 + m1 * (s / d) + m2 * (1.0 / d);
    }

private:
    double g = 0.0, k = 1.0, a1 = 1.0, a2 = 0.0, a3 = 0.0;
    double m0 = 1.0, m1 = 0.0, m2 = 0.0;
    double ic1 = 0.0, ic2 = 0.0;
};
