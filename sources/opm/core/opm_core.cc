// SPDX-FileCopyrightText: 2027 Yuma Kakei <yumasansansan@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "opm/core/opm_core.h"

namespace adlplug::opm {

namespace {

constexpr std::uint32_t nuked_clocks_per_sample = 32;
constexpr std::uint32_t chip_clocks_per_sample = 64;
constexpr std::uint8_t nuked_write_spacing = 3;
constexpr std::uint8_t nuked_register_update_clocks = 32;
constexpr std::uint8_t nuked_clocks_per_write =
    nuked_write_spacing + nuked_register_update_clocks + 1;

} // namespace

Core::Core(std::uint32_t master_clock, EmulatorCore emulator, ChipModel model)
    : master_clock_(master_clock),
      emulator_(emulator),
      model_(model),
      chip_(*this),
      opp_chip_(*this)
{
    reset();
}

void Core::select(EmulatorCore emulator, ChipModel model)
{
    if (emulator_ == emulator && model_ == model)
        return;

    emulator_ = emulator;
    model_ = model;
    reset();
}

void Core::reset()
{
    write_queue_head_ = 0;
    write_queue_size_ = 0;
    write_queue_overflowed_ = false;
    address_latch_ = 0;
    write_phase_ = 0;

    if (emulator_ == EmulatorCore::nuked_opm) {
        const std::uint32_t flags = model_ == ChipModel::ym2164_opp
            ? opm_flags_ym2164
            : opm_flags_none;
        OPM_Reset(&nuked_chip_, flags);
    } else if (model_ == ChipModel::ym2164_opp) {
        opp_chip_.reset();
    } else {
        chip_.reset();
    }
}

void Core::write_address(std::uint8_t address)
{
    if (emulator_ == EmulatorCore::nuked_opm) {
        address_latch_ = address;
    } else if (model_ == ChipModel::ym2164_opp) {
        opp_chip_.write_address(address);
    } else {
        chip_.write_address(address);
    }
}

void Core::queue_nuked_write(std::uint8_t address, std::uint8_t data)
{
    if (write_queue_size_ == write_queue_capacity) {
        write_queue_overflowed_ = true;
        return;
    }

    const std::size_t tail = (write_queue_head_ + write_queue_size_) % write_queue_capacity;
    write_queue_[tail] = {address, data};
    ++write_queue_size_;
}

void Core::write_data(std::uint8_t data)
{
    if (emulator_ == EmulatorCore::nuked_opm) {
        queue_nuked_write(address_latch_, data);
    } else if (model_ == ChipModel::ym2164_opp) {
        opp_chip_.write_data(data);
    } else {
        chip_.write_data(data);
    }
}

void Core::write(std::uint32_t offset, std::uint8_t data)
{
    if (emulator_ == EmulatorCore::nuked_opm) {
        if ((offset & 1u) == 0)
            write_address(data);
        else
            write_data(data);
    } else if (model_ == ChipModel::ym2164_opp) {
        opp_chip_.write(offset, data);
    } else {
        chip_.write(offset, data);
    }
}

std::uint8_t Core::read_status()
{
    if (emulator_ == EmulatorCore::nuked_opm)
        return OPM_Read(&nuked_chip_, 1);
    if (model_ == ChipModel::ym2164_opp)
        return opp_chip_.read_status();
    return chip_.read_status();
}

std::uint32_t Core::native_sample_rate() const
{
    if (emulator_ == EmulatorCore::nuked_opm)
        return master_clock_ / chip_clocks_per_sample;
    if (model_ == ChipModel::ym2164_opp)
        return opp_chip_.sample_rate(master_clock_);
    return chip_.sample_rate(master_clock_);
}

bool Core::consume_write_queue_overflow()
{
    const bool overflowed = write_queue_overflowed_;
    write_queue_overflowed_ = false;
    return overflowed;
}

void Core::generate_one(std::int32_t *left, std::int32_t *right)
{
    if (emulator_ == EmulatorCore::nuked_opm) {
        std::int32_t output[2]{};
        for (std::uint32_t cycle = 0; cycle < nuked_clocks_per_sample; ++cycle) {
            if (write_queue_size_ != 0) {
                const RegisterWrite &write = write_queue_[write_queue_head_];
                if (write_phase_ == 0)
                    OPM_Write(&nuked_chip_, 0, write.address);
                else if (write_phase_ == nuked_write_spacing)
                    OPM_Write(&nuked_chip_, 1, write.data);

                if (++write_phase_ == nuked_clocks_per_write) {
                    write_phase_ = 0;
                    write_queue_head_ = (write_queue_head_ + 1) % write_queue_capacity;
                    --write_queue_size_;
                }
            }
            OPM_Clock(&nuked_chip_, output, nullptr, nullptr, nullptr);
        }
        *left = output[0];
        *right = output[1];
        return;
    }

    if (model_ == ChipModel::ym2164_opp) {
        ymfm::ym2164::output_data output;
        opp_chip_.generate(&output, 1);
        *left = output.data[0];
        *right = output.data[1];
        return;
    }

    ymfm::ym2151::output_data output;
    chip_.generate(&output, 1);
    *left = output.data[0];
    *right = output.data[1];
}

void Core::generate(std::int32_t *left, std::int32_t *right, std::size_t frames)
{
    for (std::size_t i = 0; i < frames; ++i)
        generate_one(&left[i], &right[i]);
}

void Core::generate(double *left, double *right, std::size_t frames)
{
    constexpr double scale = 1.0 / 32768.0;
    for (std::size_t i = 0; i < frames; ++i) {
        std::int32_t sample_left = 0;
        std::int32_t sample_right = 0;
        generate_one(&sample_left, &sample_right);
        left[i] = sample_left * scale;
        right[i] = sample_right * scale;
    }
}

} // namespace adlplug::opm
