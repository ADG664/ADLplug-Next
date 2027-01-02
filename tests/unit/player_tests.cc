// SPDX-FileCopyrightText: 2026-2027 Yuma Kakei <yumasansansan@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// This file is part of ADLplug-Next. The SPDX lines name its copyright holder
// and its license, in the machine-readable form of the REUSE specification: the
// GNU General Public License, version 3 or any later version
// (LICENSES/GPL-3.0-or-later.txt).
//
// Tests of the player, which is what the plugin gives its MIDI to.

#include "test.h"
#include "adl/instrument.h"
#include "adl/player.h"
#include "adl/wopx_file.h"
#include "resources.h"
#include "utility/pak.h"
#include "JuceHeader.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <numeric>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

// The first instrument of the first melodic bank the plugin carries, which is
// something that sounds.
bool first_instrument(Instrument &ins)
{
    Pak_File_Reader pak;
    CHECK(pak.init_with_data(Res::banks_pak.data, Res::banks_pak.size));
    std::vector<std::uint8_t> data = pak.extract(0);
    const WOPx::BankFile_Ptr file(WOPx::LoadBankFromMem(data.data(), data.size(), nullptr));
    CHECK(file != nullptr);
    if (file == nullptr)
        return false;

    std::vector<Midi_Bank> banks;
    Instrument_Global_Parameters igp;
    Midi_Bank::from_wopl(*file, banks, igp);
    CHECK(!banks.empty());
    if (banks.empty())
        return false;

    ins = banks.at(0).ins[0];
    return true;
}

// A player with that instrument on program 0 of the first melodic bank.
void set_up(Player &pl, const Instrument &ins)
{
    pl.init(44100);
    Bank_Ref bank;
    pl.ensure_get_bank(Bank_Id(0, 0, false), Player::Bank_Create, bank);
    pl.ensure_set_instrument(bank, 0, ins);
}

// The energy of the next frames the player makes, a tenth of a second unless
// told otherwise.
double energy(Player &pl, unsigned frames = 4410)
{
    std::vector<double> left(frames), right(frames);
    pl.generate(left.data(), right.data(), frames, 1);

    double sum = 0;
    for (unsigned i = 0; i < frames; ++i) {
        const double l = left[i];
        const double r = right[i];
        sum += l * l + r * r;
    }
    return sum;
}

const std::uint8_t note_on[3] {0x90, 60, 127};
const std::uint8_t channel_volume_1[3] {0xb0, 7, 1};
// Below the default of 100, and loud enough to hear on either chip.
const std::uint8_t channel_volume_90[3] {0xb0, 7, 90};

// GM System On, for any device.
const std::uint8_t gm_system_on[6] {0xf0, 0x7e, 0x7f, 0x09, 0x01, 0xf7};

}  // namespace

// A System Exclusive message that resets the synthesizer puts the controllers
// of every channel back to where they start.
ADLPLUG_TEST(sysex_gm_reset)
{
    Instrument ins;
    if (!first_instrument(ins))
        return;

    Player plain;
    set_up(plain, ins);
    plain.play_midi(note_on, 3);
    const double loud = energy(plain);
    CHECK(loud > 0);

    Player quiet_player;
    set_up(quiet_player, ins);
    quiet_player.play_midi(channel_volume_1, 3);
    quiet_player.play_midi(note_on, 3);
    const double quiet = energy(quiet_player);
    CHECK(quiet < 0.5 * loud);

    // The reset gives the channel its volume back, and the note is as loud as
    // on a player that never had the controller changed.
    Player reset_player;
    set_up(reset_player, ins);
    reset_player.play_midi(channel_volume_1, 3);
    CHECK(reset_player.play_sysex(gm_system_on, sizeof gm_system_on));
    reset_player.play_midi(note_on, 3);
    CHECK(energy(reset_player) == loud);
}

// The way the player takes a channel of the chip for a new note: its own choice
// until it is told, every mode it knows, and its own choice again for a number
// that is no mode -- which is what the plugin counts on rather than checking the
// number itself (plugin_state.cc holds a project's number to the modes there are).
ADLPLUG_TEST(channel_allocation_mode)
{
    Player pl;
    pl.init(44100);
    CHECK(pl.channel_alloc_mode() == -1);

    // The three ways the libraries know: only a channel whose sounding delay has
    // expired, the first released channel with the same instrument, and the first
    // released channel of any.
    for (int mode = 0; mode <= 2; ++mode) {
        pl.set_channel_alloc_mode(mode);
        CHECK(pl.channel_alloc_mode() == mode);
    }

    pl.set_channel_alloc_mode(3);
    CHECK(pl.channel_alloc_mode() == -1);
    pl.set_channel_alloc_mode(-2);
    CHECK(pl.channel_alloc_mode() == -1);
}

namespace {

// A plain tone that holds for as long as its key is down. The operators that are
// heard all make the same sine, so that they make one together.
Instrument plain_tone(int multiple)
{
    Instrument ins;
    ins.blank(false);
    ins.delay_on_ms = 40000;
    ins.delay_off_ms = 10;
#if defined(ADLPLUG_OPL3)
    ins.con12(true);
    for (unsigned op = 0; op < 4; ++op) {
        ins.attack(op, 0);  // the knobs of the OPL3 turn the way of the sound
        ins.decay(op, 15);
        ins.sustain(op, 15);
        ins.release(op, 0);
        ins.level(op, 63);
        ins.fmul(op, multiple);
        ins.sus(op, true);
    }
#elif defined(ADLPLUG_OPN2)
    ins.algorithm(7);
    for (unsigned op = 0; op < 4; ++op) {
        ins.attack(op, 31);
        ins.release(op, 15);
        ins.level(op, 100);
        ins.fmul(op, multiple);
    }
#endif
    return ins;
}

// How many notes of one voice a chip plays at once.
#if defined(ADLPLUG_OPL3)
constexpr unsigned channels_of_a_chip = 18;
#elif defined(ADLPLUG_OPN2)
constexpr unsigned channels_of_a_chip = 6;
#endif

// Two notes of one instrument, two octaves apart unless told otherwise, on a chip
// that has every other channel taken by notes of another instrument at no volume.
// The sostenuto pedal can go down between the two.
void two_notes_on_a_full_chip(Player &pl, bool arpeggio, bool pedal = false, unsigned second = 84)
{
    pl.init(44100);
    CHECK(pl.set_num_chips(1));
    pl.set_arpeggio(arpeggio);
    CHECK(pl.arpeggio() == arpeggio);
    Bank_Ref bank;
    pl.ensure_get_bank(Bank_Id(0, 0, false), Player::Bank_Create, bank);
    pl.ensure_set_instrument(bank, 0, plain_tone(1));
    pl.ensure_set_instrument(bank, 1, plain_tone(2));

    const auto play = [&pl](std::uint8_t status, unsigned data, std::uint8_t value) {
        const std::uint8_t message[3] {status, static_cast<std::uint8_t>(data), value};
        pl.play_midi(message, (status >> 4) == 0xc ? 2 : 3);
    };
    play(0xc1, 1, 0);
    play(0xb1, 7, 0);
    for (unsigned i = 0; i + 1 < channels_of_a_chip; ++i)
        play(0x91, 40 + i, 127);
    play(0x90, 60, 127);
    if (pedal)
        play(0xb0, 66, 127);
    play(0x90, second, 127);
}

// What is heard of the two in two seconds, by the time between one point where
// the sound rises through nought and the next: how often it is that of the lower
// note and how often that of the higher, and how often one follows the other.
struct Heard {
    unsigned lower = 0, higher = 0, turns = 0;
};
Heard listen(Player &pl, unsigned frames_at_once)
{
    const unsigned frames = 88200;
    std::vector<double> left(frames), right(frames);
    for (unsigned at = 0; at < frames; at += frames_at_once)
        pl.generate(&left[at], &right[at], std::min(frames_at_once, frames - at), 1);

    Heard heard;
    int last = 0;
    unsigned risen = 0;
    // From a tenth of a second on, when a note that was cut off is gone.
    for (unsigned i = 4410; i < frames; ++i) {
        if (!(left[i - 1] < 0 && left[i] >= 0))
            continue;
        const unsigned between = i - risen;
        risen = i;
        // 168 samples for the lower note and 42 for the higher; what is in
        // between is where one gives way to the other.
        const int now = between > 150 && between < 190 ? 1 : between > 30 && between < 60 ? 2 : 0;
        if (now == 0)
            continue;
        ++(now == 1 ? heard.lower : heard.higher);
        heard.turns += last != 0 && last != now ? 1u : 0u;
        last = now;
    }
    return heard;
}

}  // namespace

// When no channel of the chip is free, a new note takes that of another and cuts
// it off, and with arpeggiation the two share it where they are of the same
// instrument, turn by turn.
ADLPLUG_TEST(arpeggiation_shares_a_channel)
{
    Player cutting;
    two_notes_on_a_full_chip(cutting, false);
    const Heard one = listen(cutting, 256);
    CHECK(one.lower == 0 && one.higher > 1000 && one.turns == 0);

    // A turn is three steps of 256 samples at 48000 Hz, 62.5 a second, however
    // many samples are asked for at a time: a host's buffers are not to change
    // what a project sounds like.
    for (const unsigned frames_at_once : {32u, 64u, 256u, 512u}) {
        Player sharing;
        two_notes_on_a_full_chip(sharing, true);
        const Heard both = listen(sharing, frames_at_once);
        CHECK(both.lower > 100 && both.higher > 400);
        CHECK(both.turns >= 115 && both.turns <= 122);
        if (both.turns < 115 || both.turns > 122)
            std::fprintf(stderr, "%u samples at a time: %u turns, %u and %u\n", frames_at_once, both.turns,
                         both.lower, both.higher);
    }
}

// So they do when the first is one that the sostenuto pedal took and whose key is
// still down. The library used to cut it off, as it does a note whose key is up and
// that a pedal holds: of that one it has too little left to play it in turns.
ADLPLUG_TEST(arpeggiation_shares_the_channel_of_a_note_the_sostenuto_pedal_took)
{
    Player sharing;
    two_notes_on_a_full_chip(sharing, true, true);
    const Heard both = listen(sharing, 256);
    CHECK(both.lower > 100 && both.higher > 400);
    CHECK(both.turns >= 115 && both.turns <= 122);
}

namespace {

// The loudest sample of the next `frames` frames.
double loudest(Player &pl, unsigned frames)
{
    std::vector<double> left(frames), right(frames);
    for (unsigned at = 0; at < frames; at += 512)
        pl.generate(&left[at], &right[at], std::min(512u, frames - at), 1);
    double most = 0;
    for (unsigned i = 0; i < frames; ++i)
        most = std::max({most, std::fabs(left[i]), std::fabs(right[i])});
    return most;
}

void play(Player &pl, std::uint8_t status, std::uint8_t data, std::uint8_t value = 0)
{
    const std::uint8_t message[3] {status, data, value};
    pl.play_midi(message, (status >> 4) == 0xc ? 2 : 3);
}

}  // namespace

// A key struck again before it is let go sounds twice, so a MIDI channel can hold
// several notes of one key. Arpeggiation, which ends a note that shares a channel
// of the chip once its sound is over, took the first of them, wherever that one
// played, and tried again for ever: this test did not come to its end, and a host
// did not either.
ADLPLUG_TEST(arpeggiation_ends_a_key_struck_again)
{
    Player pl;
    pl.init(44100);
    CHECK(pl.set_num_chips(1));
    pl.set_arpeggio(true);
    Bank_Ref bank;
    pl.ensure_get_bank(Bank_Id(0, 0, false), Player::Bank_Create, bank);
    // The sound of the first is over after a tenth of a second, as far as the
    // library knows, and that of the second never is.
    Instrument brief = plain_tone(1);
    brief.delay_on_ms = 100;
    pl.ensure_set_instrument(bank, 0, brief);
    pl.ensure_set_instrument(bank, 1, plain_tone(2));

    // The key sounds on a channel of its own, and others take all but one of the
    // rest. Then it is struck again and has the last one, which another key comes
    // to share.
    play(pl, 0xc0, 1);
    play(pl, 0x90, 60, 127);
    play(pl, 0xc1, 1);
    for (unsigned i = 0; i + 2 < channels_of_a_chip; ++i)
        play(pl, 0x91, static_cast<std::uint8_t>(40 + i), 127);
    play(pl, 0xc0, 0);
    play(pl, 0x90, 60, 127);
    CHECK(loudest(pl, 1024) > 0.01);
    play(pl, 0x90, 84, 127);
    CHECK(loudest(pl, 44100) > 0.01);

    play(pl, 0x80, 60, 0);
    play(pl, 0x80, 60, 0);
    play(pl, 0x80, 84, 0);
    for (unsigned i = 0; i + 2 < channels_of_a_chip; ++i)
        play(pl, 0x81, static_cast<std::uint8_t>(40 + i), 0);
    loudest(pl, 4410);
    CHECK(loudest(pl, 4410) < 0.001);
}

// On a full chip, a key struck again comes to share the channel with itself. The
// library has one record of the two there, which used to go with the first that was
// let go. The second fell silent, and the next move of the pitch wheel had it sound
// again, and nothing ended it any more.
ADLPLUG_TEST(a_key_sharing_a_channel_with_itself_sounds_until_it_is_let_go_twice)
{
    Player pl;
    two_notes_on_a_full_chip(pl, true, false, 60);
    CHECK(loudest(pl, 4410) > 0.01);
    play(pl, 0x80, 60, 0);
    loudest(pl, 4410);
    CHECK(loudest(pl, 4410) > 0.01);
    play(pl, 0xe0, 0, 96);
    CHECK(loudest(pl, 4410) > 0.01);
    play(pl, 0x80, 60, 0);
    // The notes at no volume are faint rather than silent.
    for (unsigned i = 0; i + 1 < channels_of_a_chip; ++i)
        play(pl, 0x81, static_cast<std::uint8_t>(40 + i), 0);
    loudest(pl, 4410);
    CHECK(loudest(pl, 4410) < 0.001);
}

// When a note of another instrument takes such a channel, the library moves what it
// finds there to a channel that plays the same instrument, or ends it where there is
// none: the two notes of the key together, either way.
ADLPLUG_TEST(a_key_sharing_a_channel_with_itself_moves_and_ends_as_one)
{
    // Every channel has a note of one instrument. The lowest key is struck again and
    // shares the channel it has, which the other instrument takes, and it moves in
    // with the next key.
    Player moving;
    moving.init(44100);
    CHECK(moving.set_num_chips(1));
    moving.set_arpeggio(true);
    Bank_Ref bank;
    moving.ensure_get_bank(Bank_Id(0, 0, false), Player::Bank_Create, bank);
    moving.ensure_set_instrument(bank, 0, plain_tone(1));
    moving.ensure_set_instrument(bank, 1, plain_tone(2));
    for (unsigned i = 0; i < channels_of_a_chip; ++i)
        play(moving, 0x90, static_cast<std::uint8_t>(40 + i), 127);
    play(moving, 0x90, 40, 127);
    play(moving, 0xc1, 1);
    play(moving, 0x91, 72, 127);
    CHECK(loudest(moving, 4410) > 0.01);
    // That one ends, and the wheel moves while the key is down twice.
    play(moving, 0x81, 72, 0);
    loudest(moving, 4410);
    play(moving, 0xe0, 0, 96);
    play(moving, 0x80, 40, 0);
    for (unsigned i = 0; i < channels_of_a_chip; ++i)
        play(moving, 0x80, static_cast<std::uint8_t>(40 + i), 0);
    loudest(moving, 4410);
    CHECK(loudest(moving, 4410) < 0.001);

    // No other channel plays the instrument of the key, whose sound is over sooner
    // than that of the others, so that its channel is the one to be taken. The new
    // note has it alone, and is heard without a turn of the other.
    Player ending;
    ending.init(44100);
    CHECK(ending.set_num_chips(1));
    ending.set_arpeggio(true);
    ending.ensure_get_bank(Bank_Id(0, 0, false), Player::Bank_Create, bank);
    Instrument sooner = plain_tone(1);
    sooner.delay_on_ms = 30000;
    ending.ensure_set_instrument(bank, 0, sooner);
    ending.ensure_set_instrument(bank, 1, plain_tone(2));
    ending.ensure_set_instrument(bank, 2, plain_tone(1));
    play(ending, 0xc1, 1);
    play(ending, 0xb1, 7, 0);
    play(ending, 0xc2, 2);
    play(ending, 0x90, 60, 127);
    for (unsigned i = 0; i + 1 < channels_of_a_chip; ++i)
        play(ending, 0x91, static_cast<std::uint8_t>(40 + i), 127);
    play(ending, 0x90, 60, 127);
    play(ending, 0x92, 84, 127);
    const Heard alone = listen(ending, 256);
    CHECK(alone.lower == 0 && alone.higher > 1000 && alone.turns == 0);
}

// A drum sounds for thirty milliseconds at least, however soon it is let go. When it
// was struck again in that time and let go again, the library took this for the first
// drum, which had been let go already, and the second sounded for as long as its
// instrument does.
ADLPLUG_TEST(a_drum_struck_again_at_once_ends_as_it_is_let_go)
{
    Player pl;
    pl.init(44100);
    Bank_Ref drums;
    pl.ensure_get_bank(Bank_Id(0, 0, true), Player::Bank_Create, drums);
    Instrument drum = plain_tone(1);
    drum.percussion_key_number = 60;
    pl.ensure_set_instrument(drums, 60, drum);

    for (unsigned strike = 0; strike < 2; ++strike) {
        play(pl, 0x99, 60, 127);
        play(pl, 0x89, 60, 0);
        loudest(pl, 128);
    }
    CHECK(loudest(pl, 512) > 0.01);
    loudest(pl, 4410);
    CHECK(loudest(pl, 4410) < 0.001);
}

namespace {

using Midi_Message = std::array<std::uint8_t, 3>;

// What a player makes of the messages, a tenth of a second after each of them, when
// it is given those of the sostenuto pedal and when it is not.
std::vector<double> sound_of(const std::vector<Midi_Message> &messages, bool with_the_pedal)
{
    Player pl;
    pl.init(44100);
    Bank_Ref bank;
    pl.ensure_get_bank(Bank_Id(0, 0, false), Player::Bank_Create, bank);
    pl.ensure_set_instrument(bank, 0, plain_tone(1));

    constexpr unsigned frames = 4410;
    std::vector<double> left(messages.size() * frames), right(left.size());
    std::size_t at = 0;
    for (const Midi_Message &message : messages) {
        if (with_the_pedal || message[0] != 0xb0 || message[1] != 66)
            pl.play_midi(message.data(), 3);
        pl.generate(&left[at], &right[at], frames, 1);
        at += frames;
    }
    left.insert(left.end(), right.begin(), right.end());
    return left;
}

}  // namespace

// The sostenuto pedal is for notes whose keys are let go while it is down. A note
// whose key is held sounds as it does without the pedal, while that goes down, as
// it comes up and after. The library used to end such a note as the pedal came up,
// and to keep the pitch wheel from it while the pedal was down.
ADLPLUG_TEST(the_sostenuto_pedal_leaves_a_held_key_alone)
{
    const std::vector<Midi_Message> messages {
        {0x90, 60, 127}, {0xb0, 66, 127}, {0xe0, 0, 96}, {0xb0, 66, 0},
        {0xb0, 7, 90},   {0x80, 60, 0},   {0xb0, 7, 90},
    };
    const std::vector<double> without = sound_of(messages, false);
    CHECK(*std::max_element(without.begin(), without.end()) > 0.01);
    CHECK(sound_of(messages, true) == without);

    // Nor does a reset of the controllers end it, which lets the pedal go.
    const std::vector<Midi_Message> reset {
        {0x90, 60, 127}, {0xb0, 66, 127}, {0xb0, 121, 0}, {0xb0, 7, 90}, {0x80, 60, 0}, {0xb0, 7, 90},
    };
    CHECK(sound_of(reset, true) == sound_of(reset, false));
}

// A note that the pedal had ended while its key was down sounded again with the next
// move of the pitch wheel, and nothing ended it any more: the key had no sound to
// end when it was let go.
ADLPLUG_TEST(a_key_held_through_the_sostenuto_pedal_ends_as_it_is_let_go)
{
    Player pl;
    pl.init(44100);
    Bank_Ref bank;
    pl.ensure_get_bank(Bank_Id(0, 0, false), Player::Bank_Create, bank);
    pl.ensure_set_instrument(bank, 0, plain_tone(1));

    play(pl, 0x90, 60, 127);
    play(pl, 0xb0, 66, 127);
    play(pl, 0xb0, 66, 0);
    play(pl, 0xe0, 0, 96);
    CHECK(loudest(pl, 4410) > 0.01);
    play(pl, 0x80, 60, 0);
    loudest(pl, 4410);
    CHECK(loudest(pl, 4410) < 0.001);
}

// What the pedal is for: it holds the notes whose keys were down as it went down,
// once they are let go, and none that is struck after that. When the sustain pedal
// is down as well, a note ends with the later of the two to come up.
ADLPLUG_TEST(the_sostenuto_pedal_holds_what_it_took)
{
    Player pl;
    pl.init(44100);
    Bank_Ref bank;
    pl.ensure_get_bank(Bank_Id(0, 0, false), Player::Bank_Create, bank);
    pl.ensure_set_instrument(bank, 0, plain_tone(1));
    const auto silent = [&pl] {
        loudest(pl, 4410);  // what is on its way out
        return loudest(pl, 4410) < 0.001;
    };

    play(pl, 0xb0, 66, 127);
    play(pl, 0x90, 60, 127);
    CHECK(loudest(pl, 4410) > 0.01);
    play(pl, 0x80, 60, 0);
    CHECK(silent());
    play(pl, 0xb0, 66, 0);

    play(pl, 0x90, 60, 127);
    play(pl, 0xb0, 66, 127);
    play(pl, 0x80, 60, 0);
    CHECK(!silent());
    play(pl, 0xb0, 66, 0);
    CHECK(silent());

    for (const auto &[first, second] : {std::pair<std::uint8_t, std::uint8_t> {66, 64}, {64, 66}}) {
        play(pl, 0x90, 60, 127);
        play(pl, 0xb0, 66, 127);
        play(pl, 0xb0, 64, 127);
        play(pl, 0x80, 60, 0);
        play(pl, 0xb0, first, 0);
        CHECK(!silent());
        play(pl, 0xb0, second, 0);
        CHECK(silent());
    }
}

// A key that shares every channel of the chip with itself, and the sustain pedal: it
// sounds until it is let go as often as it was struck, the pedal holds it from there,
// and as the pedal comes up, every channel is free again, so that the next note cuts
// off none that is fading out.
ADLPLUG_TEST(a_key_struck_twice_gives_its_channels_back_after_the_sustain_pedal)
{
    Player pl;
    pl.init(44100);
    CHECK(pl.set_num_chips(1));
    pl.set_arpeggio(true);
    Bank_Ref bank;
    pl.ensure_get_bank(Bank_Id(0, 0, false), Player::Bank_Create, bank);
    // Its sound is over after half a minute, as far as the library knows, which
    // shares a channel while that is more than twenty seconds away, and gives a
    // new note the channel whose sound is over first.
    Instrument tone = plain_tone(1);
    tone.delay_on_ms = 30000;
    pl.ensure_set_instrument(bank, 0, tone);
    Instrument fading = plain_tone(2);
    fading.delay_off_ms = 3000;
    for (unsigned op = 0; op < 4; ++op) {
#if defined(ADLPLUG_OPL3)
        fading.release(op, 11);
#elif defined(ADLPLUG_OPN2)
        fading.release(op, 4);
#endif
    }
    pl.ensure_set_instrument(bank, 1, fading);

    // Every channel of the chip has the key once, and then once more.
    for (unsigned strike = 0; strike < 2; ++strike) {
        for (unsigned i = 0; i < channels_of_a_chip; ++i)
            play(pl, 0x90, 60, 127);
        CHECK(loudest(pl, 4410) > 0.01);
    }
    for (unsigned i = 0; i < channels_of_a_chip; ++i)
        play(pl, 0x80, 60, 0);
    loudest(pl, 4410);
    CHECK(loudest(pl, 4410) > 0.01);
    play(pl, 0xb0, 64, 127);
    for (unsigned i = 0; i < channels_of_a_chip; ++i)
        play(pl, 0x80, 60, 0);
    loudest(pl, 4410);
    CHECK(loudest(pl, 4410) > 0.01);
    play(pl, 0xb0, 64, 0);
    loudest(pl, 4410);
    CHECK(loudest(pl, 4410) < 0.001);

    // On another MIDI channel, a note that fades out, and on a third one, at no
    // volume, the note that comes after it.
    play(pl, 0xc1, 1);
    play(pl, 0x91, 72, 127);
    CHECK(loudest(pl, 4410) > 0.01);
    play(pl, 0x81, 72, 0);
    const double before = loudest(pl, 4410);
    CHECK(before > 0.01);
    play(pl, 0xb2, 7, 0);
    play(pl, 0x92, 60, 127);
    loudest(pl, 1024);  // what was on its way out already
    CHECK(loudest(pl, 4410) > before / 2);
}

namespace {

const std::uint8_t gs_reset[11] {0xf0, 0x41, 0x10, 0x42, 0x12, 0x40, 0x00, 0x7f, 0x00, 0x41, 0xf7};
const std::uint8_t xg_system_on[9] {0xf0, 0x43, 0x10, 0x4c, 0x00, 0x00, 0x7e, 0x00, 0xf7};

}  // namespace

// The resets of GM, GS and XG and All Sound Off end the notes that a pedal holds like
// any other. They used to go on, and after a reset even with the pedals up, as it had
// let go of those already. All Sound Off leaves a note no time to fade out.
ADLPLUG_TEST(resets_and_all_sound_off_end_what_a_pedal_holds)
{
    Instrument fading = plain_tone(1);
    fading.delay_off_ms = 3000;
    for (unsigned op = 0; op < 4; ++op) {
#if defined(ADLPLUG_OPL3)
        fading.release(op, 11);
#elif defined(ADLPLUG_OPN2)
        fading.release(op, 4);
#endif
    }

    for (unsigned ending = 0; ending < 4; ++ending) {
        for (const std::uint8_t pedal : {std::uint8_t {64}, std::uint8_t {66}}) {
            for (const bool let_go : {false, true}) {
                Player pl;
                pl.init(44100);
                Bank_Ref bank;
                pl.ensure_get_bank(Bank_Id(0, 0, false), Player::Bank_Create, bank);
                pl.ensure_set_instrument(bank, 0, ending == 3 ? fading : plain_tone(1));
                play(pl, 0x90, 60, 127);
                play(pl, 0xb0, pedal, 127);
                if (let_go)
                    play(pl, 0x80, 60, 0);
                loudest(pl, 4410);
                CHECK(loudest(pl, 4410) > 0.01);

                switch (ending) {
                case 0: CHECK(pl.play_sysex(gm_system_on, sizeof gm_system_on)); break;
                case 1: CHECK(pl.play_sysex(gs_reset, sizeof gs_reset)); break;
                case 2: CHECK(pl.play_sysex(xg_system_on, sizeof xg_system_on)); break;
                default: play(pl, 0xb0, 120, 0); break;
                }
                loudest(pl, 1024);  // what was on its way out already
                CHECK(loudest(pl, 4410) < 0.001);
            }
        }
    }
}

namespace {

// Plays at random, with drums, pedals, the pitch wheel and everything else that a
// note depends on, and returns how loud the player is once it has had time to fall
// silent: after every key has been let go as often as it was struck and the pedals
// have come up, or after a reset, or after All Sound Off, whatever is still down.
double left_after_random_playing(unsigned seed, unsigned ending, unsigned emulator)
{
    std::mt19937 random(seed);
    const auto up_to = [&random](unsigned count) { return static_cast<unsigned>(random() % count); };
    const auto value = [&up_to] { return static_cast<std::uint8_t>(up_to(128)); };

    Player pl;
    pl.init(44100);
    pl.set_emulator(emulator);
    CHECK(pl.set_num_chips(1 + up_to(2)));
    pl.set_arpeggio(up_to(2) != 0);
    pl.set_channel_alloc_mode(static_cast<int>(up_to(4)) - 1);
    Bank_Ref bank, drums;
    pl.ensure_get_bank(Bank_Id(0, 0, false), Player::Bank_Create, bank);
    pl.ensure_get_bank(Bank_Id(0, 0, true), Player::Bank_Create, drums);
    constexpr std::array<std::uint16_t, 4> times {40000, 30000, 1000, 100};
    for (unsigned i = 0; i < 8; ++i) {
        Instrument ins = plain_tone(1 + static_cast<int>(i % 4));
        ins.delay_on_ms = times[i / 2];
        pl.ensure_set_instrument(bank, i, ins);
        ins.percussion_key_number = static_cast<std::uint8_t>(40 + i);
        pl.ensure_set_instrument(drums, 40 + i, ins);
    }

    const unsigned channels = 1 + up_to(4), keys = 1 + up_to(20), pace = 64u << up_to(6);
    std::array<std::array<unsigned, 128>, 16> down {};
    for (unsigned step = 0; step < 250; ++step) {
        const unsigned channel = up_to(4) == 0 ? 9 : up_to(channels);
        const auto key = static_cast<std::uint8_t>(40 + up_to(channel == 9 ? 8 : keys));
        const auto status = [channel](unsigned kind) { return static_cast<std::uint8_t>(kind | channel); };
        const std::uint8_t pedal = up_to(2) != 0 ? 127 : 0;
        switch (up_to(20)) {
        case 0: case 1: case 2: case 3: case 4: case 5:
            play(pl, status(0x90), key, static_cast<std::uint8_t>(1 + up_to(127)));
            ++down[channel][key];
            break;
        case 6: case 7: case 8: case 9:
            play(pl, status(0x80), key, 0);
            down[channel][key] -= down[channel][key] > 0 ? 1 : 0;
            break;
        case 10: play(pl, status(0xb0), 64, pedal); break;
        case 11: play(pl, status(0xb0), 66, pedal); break;
        case 12: play(pl, status(0xe0), value(), value()); break;
        case 13: play(pl, status(0xc0), static_cast<std::uint8_t>(up_to(8))); break;
        case 14: {
            constexpr std::array<std::uint8_t, 8> controllers {1, 5, 7, 10, 11, 65, 74, 84};
            play(pl, status(0xb0), controllers[up_to(8)], value());
            break;
        }
        case 15:
            if (up_to(4) == 0)
                play(pl, status(0xb0), 121, 0);
            break;
        default: loudest(pl, pace); break;
        }
    }

    if (ending == 1)
        CHECK(pl.play_sysex(gm_system_on, sizeof gm_system_on));
    for (unsigned channel = 0; channel < 16; ++channel) {
        const auto controller = static_cast<std::uint8_t>(0xb0 | channel);
        if (ending == 0) {
            for (unsigned key = 0; key < 128; ++key)
                for (; down[channel][key] > 0; --down[channel][key])
                    play(pl, static_cast<std::uint8_t>(0x80 | channel), static_cast<std::uint8_t>(key), 0);
            play(pl, controller, 64, 0);
            play(pl, controller, 66, 0);
        }
        else if (ending == 2)
            play(pl, controller, 120, 0);
    }
    loudest(pl, 4410);
    return loudest(pl, 1024);
}

}  // namespace

// Whatever was played, nothing sounds once it is over. This found each of the notes
// that went on for ever in the tests above, and would find the next one. The last two
// seeds are of performances in which a key shares a channel with itself, which is rare.
ADLPLUG_TEST(nothing_sounds_after_random_playing)
{
    // A core that is fast in a Debug build, where the build has it.
#if defined(ADLPLUG_OPL3)
    constexpr std::string_view quick {"DOSBox 0.74-r4111 OPL3"};
#elif defined(ADLPLUG_OPN2)
    constexpr std::string_view quick {"MAME YM2612"};
#endif
    const std::vector<std::string> names = Player::enumerate_emulators();
    const auto found = std::find(names.begin(), names.end(), quick);
    CHECK(found != names.end());
    const unsigned emulator = found != names.end() ? static_cast<unsigned>(found - names.begin()) : 0;

    std::vector<unsigned> seeds(40);
    std::iota(seeds.begin(), seeds.end(), 1u);
    seeds.insert(seeds.end(), {261, 441});
    for (unsigned ending = 0; ending < 3; ++ending) {
        for (const unsigned seed : seeds) {
            const double left = left_after_random_playing(seed, ending, emulator);
            CHECK(left < 0.001);
            if (!(left < 0.001))
                std::fprintf(stderr, "seed %u, ending %u: %f\n", seed, ending, left);
        }
    }
}

// A note goes on for as long as its key is down, on every emulator of the build
// but the low-level ones, which are a hundred times slower. By its end, what
// counts up while a note sounds, such as the LFO of the OPN2 at its fastest here,
// has gone round, in a type that may: the sanitizers see to that.
ADLPLUG_TEST(a_held_note_goes_on)
{
    const std::vector<std::string> names = Player::enumerate_emulators();
    for (unsigned emulator = 0; emulator < names.size(); ++emulator) {
        if (names[emulator].empty() || names[emulator].find("LLE") != std::string::npos)
            continue;
        Player pl;
        pl.init(44100);
        pl.set_emulator(emulator);
        CHECK(pl.emulator() == emulator);
        CHECK(pl.set_num_chips(1));
        Bank_Ref bank;
        pl.ensure_get_bank(Bank_Id(0, 0, false), Player::Bank_Create, bank);
        Instrument ins = plain_tone(1);
#if defined(ADLPLUG_OPL3)
        pl.set_deep_tremolo(true);
        pl.set_deep_vibrato(true);
        for (unsigned op = 0; op < 4; ++op) {
            ins.trem(op, true);
            ins.vib(op, true);
        }
#elif defined(ADLPLUG_OPN2)
        pl.set_lfo_enabled(true);
        pl.set_lfo_frequency(7);
        ins.ams(1);
        ins.fms(3);
        for (unsigned op = 0; op < 4; ++op)
            ins.am(op, true);
#endif
        pl.ensure_set_instrument(bank, 0, ins);

        // Half a second is longer than any turn of an LFO.
        play(pl, 0x90, 84, 127);
        const double first = loudest(pl, 22050);
        loudest(pl, 88200);
        const double last = loudest(pl, 22050);
        CHECK(first > 0.01 && last > 0.9 * first && last < 1.1 * first);
        if (!(first > 0.01 && last > 0.9 * first && last < 1.1 * first))
            std::fprintf(stderr, "%s: %f at first, %f at last\n", names[emulator].c_str(), first, last);
    }
}

// The same on the low-level emulators, which are given the highest key at fifteen
// times its frequency instead: the phase of its operators goes round as many
// times in a third of a second as that of other notes in many.
ADLPLUG_TEST(a_high_note_of_the_low_level_emulators_goes_on)
{
    const std::vector<std::string> names = Player::enumerate_emulators();
    for (unsigned emulator = 0; emulator < names.size(); ++emulator) {
        if (names[emulator].find("LLE") == std::string::npos)
            continue;
        Player pl;
        pl.init(44100);
        pl.set_emulator(emulator);
        CHECK(pl.emulator() == emulator);
        CHECK(pl.set_num_chips(1));
        Bank_Ref bank;
        pl.ensure_get_bank(Bank_Id(0, 0, false), Player::Bank_Create, bank);
        pl.ensure_set_instrument(bank, 0, plain_tone(15));
        play(pl, 0x90, 112, 127);
        const double first = loudest(pl, 4410);
        loudest(pl, 4410);
        const double last = loudest(pl, 4410);
        CHECK(first > 0.01 && last > 0.9 * first && last < 1.1 * first);
        if (!(first > 0.01 && last > 0.9 * first && last < 1.1 * first))
            std::fprintf(stderr, "%s: %f at first, %f at last\n", names[emulator].c_str(), first, last);
    }
}

namespace {

// How loud a note of 440 Hz is, held after as many others as said that were
// keyed on and off on one chip with no sample asked for.
double last_note_after(unsigned emulator, int notes)
{
    Player pl;
    pl.init(44100);
    pl.set_emulator(emulator);
    CHECK(pl.emulator() == emulator);
    CHECK(pl.set_num_chips(1));
    Bank_Ref bank;
    pl.ensure_get_bank(Bank_Id(0, 0, false), Player::Bank_Create, bank);
    pl.ensure_set_instrument(bank, 0, plain_tone(1));
    pl.ensure_set_instrument(bank, 1, plain_tone(2));

    // Each of another instrument than the one before, so that it writes all of
    // its registers.
    for (int i = 0; i < notes; ++i) {
        const auto key = static_cast<std::uint8_t>(40 + i % 40);
        const std::uint8_t program[2] {0xc0, static_cast<std::uint8_t>(i % 2)};
        const std::uint8_t on[3] {0x90, key, 127}, off[3] {0x80, key, 0};
        pl.play_midi(program, 2);
        pl.play_midi(on, 3);
        pl.play_midi(off, 3);
    }
    const std::uint8_t program[2] {0xc0, 0}, on[3] {0x90, 69, 127};
    pl.play_midi(program, 2);
    pl.play_midi(on, 3);

    // A chip takes its writes one at a time, so the note comes as late as there
    // are writes before it: a fifth of a second is more than all of them take.
    std::vector<double> left(8820), right(8820);
    pl.generate(left.data(), right.data(), 8820, 1);
    pl.generate(left.data(), right.data(), 4410, 1);
    double cosine = 0, sine = 0;
    for (unsigned i = 0; i < 4410; ++i) {
        const double angle = 2 * 3.141592653589793 * 440.0 * i / 44100.0;
        cosine += left[i] * std::cos(angle);
        sine += left[i] * std::sin(angle);
    }
    return std::hypot(cosine, sine) / 2205;
}

}  // namespace

// A host may say any rate, and every emulator is told it. The low-level ones of
// the OPL scaled it in an int, which holds no more than two megahertz so: the
// sanitizers see to this one.
ADLPLUG_TEST(every_emulator_takes_a_high_rate)
{
    const std::vector<std::string> names = Player::enumerate_emulators();
    for (const unsigned rate : {192000u, 4000000u, 2147483647u}) {
        for (unsigned emulator = 0; emulator < names.size(); ++emulator) {
            if (names[emulator].empty())
                continue;
            Player pl;
            pl.init(rate);
            pl.set_emulator(emulator);
            CHECK(pl.emulator() == emulator);
            CHECK(pl.set_num_chips(1));
            std::vector<double> left(64), right(64);
            pl.generate(left.data(), right.data(), 64, 1);
            CHECK(std::all_of(left.begin(), left.end(), [](double x) { return std::isfinite(x); }));
        }
    }
}

// More register writes at once than an emulator's queue holds go to the chip in
// their order all the same, on every emulator of the build: the last note
// sounds as it does alone.
ADLPLUG_TEST(a_burst_of_notes_ends_with_its_last)
{
#if defined(ADLPLUG_OPL3)
    constexpr int notes = 400;
#elif defined(ADLPLUG_OPN2)
    constexpr int notes = 200;
#endif
    const std::vector<std::string> names = Player::enumerate_emulators();
    for (unsigned emulator = 0; emulator < names.size(); ++emulator) {
        if (names[emulator].empty())
            continue;
        const double alone = last_note_after(emulator, 0), last = last_note_after(emulator, notes);
        CHECK(alone > 0.01);
        CHECK(std::fabs(last - alone) < 0.02 * alone);
        if (!(std::fabs(last - alone) < 0.02 * alone))
            std::fprintf(stderr, "%s: %f alone, %f after the burst\n", names[emulator].c_str(), alone, last);
    }
}

// The master volume of a System Exclusive message is heard.
ADLPLUG_TEST(sysex_master_volume)
{
    Instrument ins;
    if (!first_instrument(ins))
        return;

    Player plain;
    set_up(plain, ins);
    plain.play_midi(note_on, 3);
    const double loud = energy(plain);
    CHECK(loud > 0);

    // Master volume, the fourteen bits least significant first: a quarter of
    // the way up.
    const std::uint8_t master_volume[8] {0xf0, 0x7f, 0x7f, 0x04, 0x01, 0x00, 0x20, 0xf7};
    Player softer;
    set_up(softer, ins);
    CHECK(softer.play_sysex(master_volume, sizeof master_volume));
    softer.play_midi(note_on, 3);
    const double soft = energy(softer);
    CHECK(soft > 0);
    CHECK(soft < 0.5 * loud);
}

// A System Exclusive message that cannot be used changes nothing: one that is
// not whole never reaches the library, and one for a maker the library does not
// know is turned away there.
ADLPLUG_TEST(sysex_needs_the_whole_message)
{
    Instrument ins;
    if (!first_instrument(ins))
        return;

    Player plain;
    set_up(plain, ins);
    plain.play_midi(channel_volume_90, 3);
    plain.play_midi(note_on, 3);
    const double turned_down = energy(plain);
    CHECK(turned_down > 0);

    const std::uint8_t start_only[1] {0xf0};
    const std::uint8_t without_the_end[5] {0xf0, 0x7e, 0x7f, 0x09, 0x01};
    const std::uint8_t without_the_start[5] {0x7e, 0x7f, 0x09, 0x01, 0xf7};
    // Whole, but for nobody the library knows.
    const std::uint8_t unknown_maker[4] {0xf0, 0x12, 0x00, 0xf7};

    Player player;
    set_up(player, ins);
    player.play_midi(channel_volume_90, 3);
    CHECK(!player.play_sysex(start_only, sizeof start_only));
    CHECK(!player.play_sysex(without_the_end, sizeof without_the_end));
    CHECK(!player.play_sysex(without_the_start, sizeof without_the_start));
    CHECK(!player.play_sysex(unknown_maker, sizeof unknown_maker));
    player.play_midi(note_on, 3);

    // Nothing was reset: the channel is still turned down where it was put.
    CHECK(energy(player) == turned_down);
}

// A player plays on one thread while another thread makes players, for each
// emulator a build has. What an emulator's chips share -- tables worked out from
// constants, or anything else kept once for every chip -- a chip made after the
// first must leave alone, because a chip already playing on another thread is
// reading it. That is what the plugin does -- its worker makes chips of its own
// to measure an instrument while the audio thread plays -- and what two instances
// of the plugin in one host do. It is the thread sanitizer that sees a chip that
// writes it; without it, the test sees only that every player played.
ADLPLUG_TEST(players_made_while_another_plays)
{
    Instrument ins;
    if (!first_instrument(ins))
        return;

    const std::vector<std::string> emulators = Player::enumerate_emulators();
    CHECK(!emulators.empty());
    for (unsigned emu = 0; emu < emulators.size(); ++emu) {
        // The number of an emulator the build leaves out, between two it has.
        if (emulators[emu].empty())
            continue;

        Player playing;
        set_up(playing, ins);
        playing.set_emulator(emu);
        CHECK(playing.emulator() == emu);
        playing.play_midi(note_on, 3);

        // Short blocks until the note is heard, by when the chip has read what it
        // shares: the low-level emulators are slow, and slower still under a
        // sanitizer.
        double heard = 0;
        std::thread audio([&playing, &heard] {
            for (unsigned block = 0; block < 400 && heard == 0; ++block)
                heard = energy(playing, 256);
        });
        for (unsigned made = 0; made < 3; ++made) {
            Player another;
            another.init(44100);
            another.set_emulator(emu);
        }
        audio.join();
        CHECK(heard > 0);
    }
}
