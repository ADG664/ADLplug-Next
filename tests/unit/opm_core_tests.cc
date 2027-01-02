// SPDX-FileCopyrightText: 2027 Yuma Kakei <yumasansansan@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "test.h"
#include "opm/core/opm_core.h"
#include "opm/core/opm_player.h"

#include <array>
#include <cstdint>
#include <vector>

namespace {

void write_instrument(adlplug::opm::Core &core)
{
    core.write(0, 0x20);
    core.write(1, 0xc7);

    core.write(0, 0x28);
    core.write(1, 0x4b);
    core.write(0, 0x30);
    core.write(1, 0x00);
    core.write(0, 0x38);
    core.write(1, 0x00);

    for (std::uint8_t op = 0; op < 4; ++op) {
        const std::uint8_t offset = static_cast<std::uint8_t>(op * 8);
        core.write(0, static_cast<std::uint8_t>(0x40 + offset));
        core.write(1, static_cast<std::uint8_t>(0x01));

        core.write(0, static_cast<std::uint8_t>(0x60 + offset));
        core.write(1, 0x00);

        core.write(0, static_cast<std::uint8_t>(0x80 + offset));
        core.write(1, 0x1f);

        core.write(0, static_cast<std::uint8_t>(0xa0 + offset));
        core.write(1, 0x00);

        core.write(0, static_cast<std::uint8_t>(0xc0 + offset));
        core.write(1, 0x00);

        core.write(0, static_cast<std::uint8_t>(0xe0 + offset));
        core.write(1, 0x0f);
    }
}

std::int64_t render_energy(adlplug::opm::Core &core)
{
    std::vector<std::int32_t> left(4096);
    std::vector<std::int32_t> right(4096);
    core.generate(left.data(), right.data(), left.size());

    std::int64_t energy = 0;
    for (std::size_t i = 0; i < left.size(); ++i)
        energy += static_cast<std::int64_t>(left[i]) * left[i] +
                  static_cast<std::int64_t>(right[i]) * right[i];
    return energy;
}

} // namespace

ADLPLUG_TEST(opm_core_silence_and_sound)
{
    adlplug::opm::Core core;
    CHECK(core.native_sample_rate() > 50000u);
    CHECK(render_energy(core) == 0);

    write_instrument(core);
    core.write(0, 0x08);
    core.write(1, 0x78);

    CHECK(render_energy(core) > 0);

    core.write(0, 0x08);
    core.write(1, 0x00);
    core.generate(static_cast<std::int32_t *>(nullptr),
                  static_cast<std::int32_t *>(nullptr), 0);
    core.generate(static_cast<double *>(nullptr), static_cast<double *>(nullptr), 0);
}

ADLPLUG_TEST(opm_core_double_output_is_normalized_integer_output)
{
    adlplug::opm::Core integer_core;
    adlplug::opm::Core double_core;
    write_instrument(integer_core);
    write_instrument(double_core);
    for (auto *core : {&integer_core, &double_core}) {
        core->write(0, 0x08);
        core->write(1, 0x78);
    }

    std::array<std::int32_t, 256> integer_left{}, integer_right{};
    std::array<double, 256> double_left{}, double_right{};
    integer_core.generate(integer_left.data(), integer_right.data(), integer_left.size());
    double_core.generate(double_left.data(), double_right.data(), double_left.size());

    for (std::size_t i = 0; i < integer_left.size(); ++i) {
        CHECK(double_left[i] == static_cast<double>(integer_left[i]) / 32768.0);
        CHECK(double_right[i] == static_cast<double>(integer_right[i]) / 32768.0);
    }
}

ADLPLUG_TEST(opm_ymfm_and_nuked_support_opm_and_opp)
{
    for (const auto emulator : {adlplug::opm::EmulatorCore::ymfm,
                                adlplug::opm::EmulatorCore::nuked_opm}) {
        for (const auto model : {adlplug::opm::ChipModel::ym2151_opm,
                                 adlplug::opm::ChipModel::ym2164_opp}) {
            adlplug::opm::Core core(adlplug::opm::Core::default_master_clock,
                                    emulator, model);
            CHECK(core.native_sample_rate() > 50000u);
            write_instrument(core);
            core.write(0, 0x08);
            core.write(1, 0x78);
            CHECK(render_energy(core) > 0);
        }
    }
}

ADLPLUG_TEST(opm_nuked_write_queue_overflow_is_reported)
{
    adlplug::opm::Core core(adlplug::opm::Core::default_master_clock,
                            adlplug::opm::EmulatorCore::nuked_opm);
    for (std::size_t i = 0; i < 4097; ++i) {
        core.write(0, static_cast<std::uint8_t>(i));
        core.write(1, static_cast<std::uint8_t>(i));
    }

    CHECK(core.consume_write_queue_overflow());
    CHECK(!core.consume_write_queue_overflow());
}

ADLPLUG_TEST(opm_player_plays_and_releases_midi_notes)
{
    adlplug::opm::Player player;
    const std::array<std::uint8_t, 3> note_on = {0x90, 60, 100};
    const std::array<std::uint8_t, 3> note_off = {0x80, 60, 0};
    std::array<std::int32_t, 4096> left{};
    std::array<std::int32_t, 4096> right{};

    player.play_midi(note_on.data(), note_on.size());
    player.generate(left.data(), right.data(), left.size());
    std::int64_t sounding = 0;
    for (std::size_t i = 0; i < left.size(); ++i)
        sounding += static_cast<std::int64_t>(left[i]) * left[i] +
                    static_cast<std::int64_t>(right[i]) * right[i];
    CHECK(sounding > 0);

    player.play_midi(note_off.data(), note_off.size());
    player.generate(left.data(), right.data(), left.size());
    std::int64_t released = 0;
    for (std::size_t i = 0; i < left.size(); ++i)
        released += static_cast<std::int64_t>(left[i]) * left[i] +
                    static_cast<std::int64_t>(right[i]) * right[i];
    CHECK(released < sounding);
}

ADLPLUG_TEST(opm_player_all_sound_off_resets_the_chip)
{
    adlplug::opm::Player player;
    const std::array<std::uint8_t, 3> note_on = {0x90, 69, 127};
    const std::array<std::uint8_t, 3> all_sound_off = {0xb0, 120, 0};
    std::array<std::int32_t, 256> left{};
    std::array<std::int32_t, 256> right{};

    player.play_midi(note_on.data(), note_on.size());
    player.play_midi(all_sound_off.data(), all_sound_off.size());
    player.generate(left.data(), right.data(), left.size());
    for (std::size_t i = 0; i < left.size(); ++i)
        CHECK(left[i] == 0 && right[i] == 0);
}

ADLPLUG_TEST(opm_player_bounds_notes_to_the_chip_range)
{
    adlplug::opm::Player player;
    const std::array<std::uint8_t, 3> note_below_range = {0x90, 0, 100};
    const std::array<std::uint8_t, 3> note_above_range = {0x90, 127, 100};
    const std::array<std::uint8_t, 1> incomplete_message = {0x90};
    std::array<std::int32_t, 512> left{};
    std::array<std::int32_t, 512> right{};

    player.play_midi(incomplete_message.data(), incomplete_message.size());
    player.play_midi(note_below_range.data(), note_below_range.size());
    player.play_midi(note_above_range.data(), note_above_range.size());
    player.generate(left.data(), right.data(), left.size());

    bool audible = false;
    for (std::size_t i = 0; i < left.size(); ++i)
        audible = audible || left[i] != 0 || right[i] != 0;
    CHECK(audible);
}
