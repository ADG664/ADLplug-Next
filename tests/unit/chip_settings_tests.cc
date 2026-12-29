// SPDX-FileCopyrightText: 2026 Yuma Kakei <yumasansansan@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// This file is part of ADLplug-Next. The SPDX lines name its copyright holder
// and its license, in the machine-readable form of the REUSE specification: the
// GNU General Public License, version 3 or any later version
// (LICENSES/GPL-3.0-or-later.txt).
//
// Tests of the chip settings, which a project holds as properties: what the
// plugin writes comes back as it went in, and what an older project does not hold
// means what it meant before there was anything to hold.

#include "test.h"
#include "adl/chip_settings.h"
#include "JuceHeader.h"

ADLPLUG_TEST(chip_settings_round_trip)
{
    Chip_Settings cs;
    cs.emulator = 3;
    cs.chip_count = 7;
    cs.chan_alloc = 2;
    cs.arpeggio = true;

    const Chip_Settings back = Chip_Settings::from_properties(cs.to_properties());
    CHECK(back.emulator == cs.emulator);
    CHECK(back.chip_count == cs.chip_count);
    CHECK(back.chan_alloc == cs.chan_alloc);
    CHECK(back.arpeggio == cs.arpeggio);
    CHECK(back == cs);
}

// General MIDI asks a synthesizer for 24 notes at once at the least, and a plugin
// that has just been opened plays that many: an OPL3 has 18 channels, and an
// OPN2 or an OPNA has 6.
ADLPLUG_TEST(chip_settings_start_with_the_notes_that_general_midi_asks_for)
{
#if defined(ADLPLUG_OPL3)
    constexpr unsigned channels = 18;
#elif defined(ADLPLUG_OPN2)
    constexpr unsigned channels = 6;
#endif
    CHECK(Chip_Settings{}.chip_count * channels >= 24u);
}

// A project saved before the way of taking a channel was a setting holds no such
// property, and the library's own choice is what it played with.
ADLPLUG_TEST(chip_settings_without_the_channel_allocation)
{
    PropertySet older;
    older.setValue("emulator", 1);
    older.setValue("chip_count", 2);

    const Chip_Settings cs = Chip_Settings::from_properties(older);
    CHECK(cs.emulator == 1u);
    CHECK(cs.chip_count == 2u);
    CHECK(cs.chan_alloc == -1);
}

// A project of ADLplug has no word of arpeggiation, and was played with it: the
// library of its day knew no other way. One of an earlier build of ADLplug-Next,
// which saved the way of taking a channel, was played without it, as a new
// plugin is.
ADLPLUG_TEST(chip_settings_without_arpeggiation)
{
    PropertySet of_adlplug;
    of_adlplug.setValue("emulator", 1);
    of_adlplug.setValue("chip_count", 2);
    CHECK(Chip_Settings::from_properties(of_adlplug).arpeggio);

    PropertySet earlier = of_adlplug;
    earlier.setValue("chan_alloc", -1);
    CHECK(!Chip_Settings::from_properties(earlier).arpeggio);

    CHECK(!Chip_Settings{}.arpeggio);
}

// A number that is no mode is kept as the project wrote it. Holding it to the
// modes there are belongs to the step that gives a player its settings
// (playable_chip_settings), so that what a project says and what a chip is told
// stay two different things.
ADLPLUG_TEST(chip_settings_keep_a_channel_allocation_that_is_no_mode)
{
    Chip_Settings cs;
    cs.chan_alloc = 9;
    CHECK(Chip_Settings::from_properties(cs.to_properties()).chan_alloc == 9);
}

// The emulators offered are every number the library gives a core, whichever of
// the cores a build has, those it leaves out by an empty name: the emulator
// parameter then has the same choices in every build, and a build with the
// default core alone, as one of CI's is, still offers more than one, which JUCE's
// AudioParameterChoice asks for.
ADLPLUG_TEST(emulator_choices_cover_every_core_number)
{
    const Emulator_Defaults &defaults = get_emulator_defaults();
#if defined(ADLPLUG_OPL3)
    CHECK(defaults.choices.size() == ADLMIDI_EMU_end);
#elif defined(ADLPLUG_OPN2)
    CHECK(defaults.choices.size() == OPNMIDI_EMU_end);
#endif
    CHECK(defaults.choices.size() > 1);
    CHECK(defaults.is_built(defaults.default_index));
}
