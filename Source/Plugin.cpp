#include "PbPlugin.h"
#include "PbLayout.h"
#include "TapeDsp.h"
#include "PbDisplays.h"

using namespace juce;

/** Anzeige (7b, §6.11): links der Frequenzgang, rechts das VU-Meter am Ausgang (250 px), 10 px Abstand.
    Durchsichtig auf der Platte; Hell/Dunkel und pc bekommt der Frequenzgang (pb::Display) vom Editor, das VU-Meter
    zeichnet mit dem LookAndFeel des Fensters. */
class TapeDisplay : public Component, private pb::i18n::Listener
{
public:
    TapeDisplay (std::unique_ptr<pb::ResponseDisplay> r, std::function<float()> outputDbfs, float demoDbfs)
        : response (std::move (r)),
          // Kit-VU (pb::VuPanel) am Ausgang; im Editor-Bild fester Ausschlag statt Messwert
          vu ("label.vuOutput", pb::VuPanel::Source::dbfs,
              demoDbfs > -100.0f ? std::function<float()> ([demoDbfs] { return demoDbfs; }) : std::move (outputDbfs))
    {
        pb::setTooltipKey (vu.getMeter(), "tip.vu");
        if (demoDbfs > -100.0f)
            vu.setValue (demoDbfs);
        addAndMakeVisible (*response);
        addAndMakeVisible (vu);
    }

    void resized() override
    {
        auto r = getLocalBounds();
        vu.setBounds (r.removeFromRight (250));
        r.removeFromRight (10);
        response->setBounds (r);
    }

private:
    void languageChanged() override { vu.updateTexts(); }

    std::unique_ptr<pb::ResponseDisplay> response;
    pb::VuPanel vu;
};

/** FH Tape: Bandmaschine für den Master - Geschwindigkeit mit passendem Frequenzgang und Head-Bump, Sättigung und
    sanfte Bandkompression (pegelausgeglichen), Bias, Harmonics, Emphasis, optional dezentes Wow/Flutter. */
class TapeProcessor : public pb::Processor
{
public:
    TapeProcessor() : pb::Processor (createLayout()) {}

    static pb::Layout createLayout()
    {
        pb::Layout layout;
        layout.add (pb::choiceParam ("speed", "param.speed", { "choice.speed.7_5", "15 ips", "30 ips" }, 1));
        layout.add (pb::floatParam ("drive", "param.drive", 0.0f, 18.0f, 3.0f, "dB", 0.0f, 1));
        layout.add (pb::floatParam ("bias", "param.bias", -100.0f, 100.0f, 0.0f, "%", 0.0f, 0));
        layout.add (pb::percentParam ("harmonics", "param.harmonics", 0.3f));
        layout.add (pb::dbParam ("lowEmph", "param.lowEmph", -6.0f, 6.0f, 0.0f));
        layout.add (pb::dbParam ("highEmph", "param.highEmph", -6.0f, 6.0f, 0.0f));
        layout.add (pb::percentParam ("wow", "param.wow", 0.0f));
        layout.add (pb::percentParam ("mix", "param.mix", 1.0f));
        layout.add (pb::dbParam ("output", "param.output", -12.0f, 12.0f, 0.0f));
        return layout;
    }

    StringArray getEditorParameters() const override
    {
        return { "speed", "drive", "bias", "harmonics", "lowEmph", "highEmph", "wow", "mix", "output" };
    }
    Point<int> getEditorSize() const override { return { 980, 430 }; }
    Colour getPluginColour() const override { return Colour (0xFFFF7A45); }   // Schema 7b: Tape

    /** Werks-Presets fürs Mastering: je Kategorie von zurückhaltend bis kräftig. Nur Abweichungen vom Standard
        (15 ips, Drive 3 dB, Bias 0, Harmonics 30 %, Emphasis 0, Wow 0, Mix 100 %). */
    std::vector<pb::Preset> getFactoryPresets() const override
    {
        return {
            { "category.master", "preset.cleanTape",     { { "drive", 2 }, { "harmonics", 20 } } },
            { "category.master", "preset.hiFi30",        { { "speed", 2 }, { "drive", 4 }, { "harmonics", 15 } } },
            { "category.master", "preset.warmGlue",      { { "drive", 7 }, { "harmonics", 35 }, { "bias", -10 } } },
            { "category.master", "preset.lowEndWeight",  { { "speed", 0 }, { "drive", 5 }, { "highEmph", 1.5f } } },
            { "category.master", "preset.denseMaster",   { { "drive", 11 }, { "harmonics", 45 }, { "mix", 80 }, { "output", -0.5f } } },

            { "category.bus", "preset.drumBusTape",      { { "drive", 9 }, { "harmonics", 50 }, { "lowEmph", 1.5f }, { "output", -1 } } },
            { "category.bus", "preset.parallelTape",     { { "drive", 15 }, { "harmonics", 60 }, { "mix", 40 } } },

            { "category.character", "preset.brightUnderbias", { { "bias", -50 }, { "drive", 5 }, { "highEmph", 1 } } },
            { "category.character", "preset.darkOverbias",    { { "bias", 60 }, { "drive", 4 }, { "harmonics", 40 }, { "lowEmph", 1 } } },
            { "category.character", "preset.vintageWobble",   { { "speed", 0 }, { "drive", 6 }, { "wow", 35 }, { "bias", 20 }, { "highEmph", -1 } } },
        };
    }

    std::unique_ptr<Component> createDisplay() override
    {
        auto response = std::make_unique<pb::ResponseDisplay> (
            [this] { const auto s = settings(); return String ((int) s.speed) + "/" + String (s.bias) + "/" + String (s.lowEmphDb) + "/"
                                                       + String (s.highEmphDb) + "/" + String (s.mix) + "/" + String (s.outputDb) + "/"
                                                       + String (displayRate()); },
            [this] (double hz) { return TapeDsp::responseDb (settings(), hz, displayRate()); },
            12.0f, 3.0f,
            [this] { return std::vector<double> { TapeDsp::speedShape (settings().speed).bumpHz }; });   // Griff am Head-Bump

        // VU am Ausgang (Spitzenpegel des Rahmens; die Nadel mittelt mit 300 ms). PB_DEMO: fester Ausschlag fürs Bild
        const float demo = SystemStats::getEnvironmentVariable ("PB_DEMO", {}).isNotEmpty() ? -19.0f : -200.0f;
        return std::make_unique<TapeDisplay> (std::move (response),
                                              [this] { return Decibels::gainToDecibels (getAndResetOutputPeak(), -100.0f); }, demo);
    }

    void prepareDsp (double newSampleRate, int maxBlockSize, int numChannels) override
    {
        dsp.prepare (newSampleRate, maxBlockSize, numChannels);
    }

    void resetDsp() override { dsp.reset(); }

    void processDsp (AudioBuffer<float>& buffer) override
    {
        dsp.process (buffer, settings());
        setDspLatency (dsp.getLatencySamples());
    }

private:
    TapeDsp::Settings settings() const
    {
        TapeDsp::Settings s;
        s.speed = (TapeDsp::Speed) jlimit (0, 2, (int) param ("speed"));
        s.driveDb = param ("drive");
        s.bias = param ("bias") / 100.0f;
        s.harmonics = param ("harmonics");
        s.lowEmphDb = param ("lowEmph");
        s.highEmphDb = param ("highEmph");
        s.wow = param ("wow");
        s.mix = param ("mix");
        s.outputDb = param ("output");
        return s;
    }

    double displayRate() const { return jmax (44100.0, getProcessingSampleRate()); }

    TapeDsp dsp;
};

AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new TapeProcessor(); }
