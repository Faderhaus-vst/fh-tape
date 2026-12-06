#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include "Svf.h"

/** DSP von FH Tape: sauberer Band-Charakter für den Master.

    Kette: Emphasis (Tiefen-/Höhen-Kuhschwanz vor dem Band, treibt das Band dort stärker) -> Aufnahme-Höhenverlust
    der Geschwindigkeit -> Bandkompression (langsam, sanft, ab ca. -4 dB Bandpegel; 0 dBFS bei Drive 0 = -6 dB Bandpegel) -> Sättigung (weich, Harmonics fügt
    die unsymmetrische 2. Harmonische dazu) -> Wiedergabe: Head-Bump und Tiefen-Abfall der Geschwindigkeit, Bias-Höhen
    -> Mix mit dem Original -> optional Wow/Flutter (gemeinsam für beide Kanäle, wie ein Bandlauf) -> Ausgang.

    Drive ist pegelausgeglichen: mehr Drive = mehr Band, nicht lauter. Latenz 0; nur bei Wow/Flutter > 0 kommen
    0,5 ms Versatz dazu (getLatencySamples()). */
class TapeDsp
{
public:
    enum class Speed { ips7_5, ips15, ips30 };

    struct Settings
    {
        Speed speed = Speed::ips15;
        float driveDb = 0.0f;        // 0..+18 dB in das Band
        float bias = 0.0f;           // -1..+1 (unter: heller, mehr Verzerrung; über: dumpfer, sauberer)
        float harmonics = 0.3f;      // 0..1
        float lowEmphDb = 0.0f;      // -6..+6
        float highEmphDb = 0.0f;     // -6..+6
        float wow = 0.0f;            // 0..1 Wow/Flutter
        float mix = 1.0f;            // 0..1
        float outputDb = 0.0f;       // -12..+12
    };

    /** Eigenschaften einer Geschwindigkeit. */
    struct SpeedShape
    {
        double bumpHz, bumpDb, bumpQ, lowCutHz, highLossHz, headroom;
    };
    static SpeedShape speedShape (Speed);

    void prepare (double sampleRate, int maxBlockSize, int numChannels);
    void reset();

    void process (juce::AudioBuffer<float>&, const Settings&);

    /** Versatz durch Wow/Flutter (0, wenn aus). */
    int getLatencySamples() const noexcept { return latency; }

    /** Linearer Frequenzgang (kleine Pegel, ohne Sättigung und Wow) in dB - für Anzeige und Test. */
    static double responseDb (const Settings&, double hz, double sampleRate);

    /** Kennlinie des Bandes (ohne Kompression), Eingang in Bandeinheiten. */
    static float tapeCurve (float u, float harmonics) noexcept;

    /** Verstärkung, mit der Signal ins Band geht (Drive, Geschwindigkeit, Bias). */
    static float inputGain (const Settings&) noexcept;

private:
    struct Filters
    {
        Svf lowEmph, highEmph, recordLoss, bump, lowCut, biasTreble;
        void configure (Speed, float lowEmphDb, float highEmphDb, float bias, double sampleRate);
        void reset();
    };

    double sampleRate = 44100.0;
    Filters filters[2];
    Speed speedNow = Speed::ips15;
    bool initialised = false;
    int countdown = 0;

    juce::SmoothedValue<float> gain { 1.0f }, harmonicsAmount, mix { 1.0f }, output { 1.0f }, wowAmount, baseDelay;
    juce::SmoothedValue<float> lowEmph, highEmph, biasAmount;
    float envelope = 0.0f, attack = 0.0f, release = 0.0f;
    float dcState[2] = {}, dcCoeff = 0.0f;

    // Wow/Flutter: Ringpuffer mit Hermite-Interpolation
    juce::AudioBuffer<float> ring;
    int ringPos = 0, latency = 0, delaySamples = 0;
    double wowPhase = 0.0, flutterPhase = 0.0, flutterPhase2 = 0.0;
    float drift = 0.0f, driftTarget = 0.0f, driftStep = 0.0f;
    int driftCounter = 0;
    juce::Random random { 0x7a9e };
};
