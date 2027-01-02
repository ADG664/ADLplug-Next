// SPDX-FileCopyrightText: 2027 Yuma Kakei <yumasansansan@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "opm/core/opm_player.h"

#include <algorithm>

namespace adlplug::opm {

namespace {

constexpr std::array<std::uint8_t, 12> key_code_by_semitone = {
    0, 1, 2, 3, 4, 5, 6, 8, 9, 10, 11, 12
};
constexpr std::array<std::uint8_t, 4> operator_offsets = {0, 8, 16, 24};

} // namespace

void Player::select(EmulatorCore emulator, ChipModel model)
{
    if (emulator_ == emulator && model_ == model)
        return;

    emulator_ = emulator;
    model_ = model;
    core_.select(emulator, model);
    voices_.fill({});
    age_ = 0;
}

void Player::reset()
{
    core_.reset();
    voices_.fill({});
    age_ = 0;
}

void Player::write_register(std::uint8_t address, std::uint8_t value)
{
    core_.write_address(address);
    core_.write_data(value);
}

void Player::key_off(std::size_t voice)
{
    write_register(0x08, static_cast<std::uint8_t>(voice));
    voices_[voice].active = false;
}

void Player::note_on(std::uint8_t channel, std::uint8_t note, std::uint8_t velocity)
{
    const auto free_voice = std::find_if(voices_.begin(), voices_.end(),
        [](const Voice &voice) { return !voice.active; });
    const std::size_t index = free_voice == voices_.end()
        ? static_cast<std::size_t>(std::min_element(voices_.begin(), voices_.end(),
              [](const Voice &a, const Voice &b) { return a.age < b.age; }) - voices_.begin())
        : static_cast<std::size_t>(free_voice - voices_.begin());

    Voice &voice = voices_[index];
    if (voice.active)
        key_off(index);

    const unsigned bounded_note = std::clamp<unsigned>(note, 12, 107);
    const std::uint8_t key_code = static_cast<std::uint8_t>(
        (((bounded_note / 12) - 1) << 4) | key_code_by_semitone[bounded_note % 12]);
    write_register(static_cast<std::uint8_t>(0x20 + index), 0xc7);
    write_register(static_cast<std::uint8_t>(0x28 + index), key_code);
    write_register(static_cast<std::uint8_t>(0x30 + index), 0x00);

    const std::uint8_t attenuation = static_cast<std::uint8_t>(
        ((127u - velocity) * 103u) / 127u);
    for (const std::uint8_t offset : operator_offsets) {
        write_register(static_cast<std::uint8_t>(0x40 + offset + index), 0x01);
        write_register(static_cast<std::uint8_t>(0x60 + offset + index),
                       static_cast<std::uint8_t>(std::min(127u, 24u + attenuation)));
        write_register(static_cast<std::uint8_t>(0x80 + offset + index), 0x1f);
        write_register(static_cast<std::uint8_t>(0xa0 + offset + index), 0x08);
        write_register(static_cast<std::uint8_t>(0xc0 + offset + index), 0x08);
        write_register(static_cast<std::uint8_t>(0xe0 + offset + index), 0x4f);
    }

    voice.channel = channel;
    voice.note = note;
    voice.age = age_++;
    voice.active = true;
    write_register(0x08, static_cast<std::uint8_t>(0x78 | index));
}

void Player::note_off(std::uint8_t channel, std::uint8_t note)
{
    std::size_t oldest = voices;
    for (std::size_t i = 0; i < voices_.size(); ++i) {
        const Voice &voice = voices_[i];
        if (voice.active && voice.channel == channel && voice.note == note &&
            (oldest == voices || voice.age < voices_[oldest].age))
            oldest = i;
    }
    if (oldest != voices)
        key_off(oldest);
}

void Player::all_notes_off(std::uint8_t channel)
{
    for (std::size_t i = 0; i < voices_.size(); ++i) {
        if (voices_[i].active && voices_[i].channel == channel)
            key_off(i);
    }
}

void Player::all_sound_off()
{
    reset();
}

void Player::play_midi(const std::uint8_t *message, std::size_t size)
{
    if (message == nullptr || size == 0)
        return;

    const std::uint8_t status = message[0];
    if (status == 0xff) {
        reset();
        return;
    }

    const std::uint8_t command = status & 0xf0;
    const std::uint8_t channel = status & 0x0f;
    if (command == 0xb0 && size >= 3) {
        if (message[1] == 120)
            all_sound_off();
        else if (message[1] == 123)
            all_notes_off(channel);
        return;
    }
    if (size < 3)
        return;

    const std::uint8_t note = message[1] & 0x7f;
    const std::uint8_t velocity = message[2] & 0x7f;
    if (command == 0x90 && velocity != 0)
        note_on(channel, note, velocity);
    else if (command == 0x80 || command == 0x90)
        note_off(channel, note);
}

void Player::generate(std::int32_t *left, std::int32_t *right, std::size_t frames)
{
    core_.generate(left, right, frames);
}

void Player::generate(double *left, double *right, std::size_t frames)
{
    core_.generate(left, right, frames);
}

} // namespace adlplug::opm
