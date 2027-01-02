// SPDX-FileCopyrightText: 2027 Yuma Kakei <yumasansansan@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "opm/core/opm_core.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace adlplug::opm {

class Player {
public:
    static constexpr std::size_t voices = 8;

    explicit Player(std::uint32_t master_clock = Core::default_master_clock,
                    EmulatorCore emulator = EmulatorCore::ymfm,
                    ChipModel model = ChipModel::ym2151_opm)
        : core_(master_clock, emulator, model),
          emulator_(emulator),
          model_(model) {}

    void select(EmulatorCore emulator, ChipModel model);
    void reset();
    void play_midi(const std::uint8_t *message, std::size_t size);
    void generate(std::int32_t *left, std::int32_t *right, std::size_t frames);
    void generate(double *left, double *right, std::size_t frames);
    [[nodiscard]] std::uint32_t native_sample_rate() const
        { return core_.native_sample_rate(); }
    [[nodiscard]] bool consume_write_queue_overflow()
        { return core_.consume_write_queue_overflow(); }

private:
    struct Voice {
        std::uint64_t age = 0;
        std::uint8_t channel = 0;
        std::uint8_t note = 0;
        bool active = false;
    };

    void write_register(std::uint8_t address, std::uint8_t value);
    void note_on(std::uint8_t channel, std::uint8_t note, std::uint8_t velocity);
    void note_off(std::uint8_t channel, std::uint8_t note);
    void all_notes_off(std::uint8_t channel);
    void all_sound_off();
    void key_off(std::size_t voice);

    Core core_;
    EmulatorCore emulator_;
    ChipModel model_;
    std::array<Voice, voices> voices_{};
    std::uint64_t age_ = 0;
};

} // namespace adlplug::opm
