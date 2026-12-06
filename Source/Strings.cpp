// FH Tape: Wörterbuch Englisch/Deutsch (Schlüssel, Englisch, Deutsch). Anleitung: FH Kit\I18N.md.
#include "PbI18n.h"

const pb::i18n::Table& pb::i18n::pluginStrings()
{
    static const Table table {
        // Parameter
        { "param.speed",     "Speed",      "Speed" },
        { "param.drive",     "Drive",      "Drive" },
        { "param.bias",      "Bias",       "Bias" },
        { "param.harmonics", "Harmonics",  "Obertöne" },
        { "param.lowEmph",   "Low Emph",   "Tiefen-Emph." },
        { "param.highEmph",  "High Emph",  "Höhen-Emph." },
        { "param.wow",       "Wow/Flutter","Wow/Flutter" },
        { "param.mix",       "Mix",        "Mix" },
        { "param.output",    "Output",     "Ausgang" },

        // Auswahl
        { "choice.speed.7_5", "7.5 ips", "7,5 ips" },

        // Anzeige
        { "label.vuOutput", "Output",                                        "Ausgang" },
        { "tip.vu",         "VU meter: output level with analog ballistics (300 ms, 0 VU = -18 dBFS)",
                            "VU-Meter: Ausgangspegel mit analoger Ballistik (300 ms, 0 VU = -18 dBFS)" },

        // Preset-Kategorien
        { "category.master",    "Master",    "Master" },
        { "category.bus",       "Bus",       "Bus" },
        { "category.character", "Character", "Charakter" },

        // Werks-Presets
        { "preset.cleanTape",       "Clean Tape",        "Sauberes Band" },
        { "preset.hiFi30",          "Hi-Fi 30 ips",      "Hi-Fi 30 ips" },
        { "preset.warmGlue",        "Warm Glue",         "Warmer Kleber" },
        { "preset.lowEndWeight",    "Low End Weight",    "Gewicht unten" },
        { "preset.denseMaster",     "Dense Master",      "Dichter Master" },
        { "preset.drumBusTape",     "Drum Bus Tape",     "Drumbus aufs Band" },
        { "preset.parallelTape",    "Parallel Tape",     "Paralleles Band" },
        { "preset.brightUnderbias", "Bright Underbias",  "Hell, wenig Bias" },
        { "preset.darkOverbias",    "Dark Overbias",     "Dunkel, viel Bias" },
        { "preset.vintageWobble",   "Vintage Wobble",    "Altes Leiern" },
    };
    return table;
}
