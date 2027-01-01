// SPDX-FileCopyrightText: 2027 Yuma Kakei <yumasansansan@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "opm/core/opm_core.h"

namespace adlplug::opm {

Core::Core(std::uint32_t master_clock)
    : master_clock_(master_clock), chip_(*this)
{
    reset();
}

void Core::reset()
{
    chip_.reset();
}

void Core::write_address(std::uint8_t address)
{
    chip_.write_address(address);
}

void Core::write_data(std::uint8_t data)
{
    chip_.write_data(data);
}

void Core::write(std::uint32_t offset, std::uint8_t data)
{
    chip_.write(offset, data);
}

std::uint8_t Core::read_status()
{
    return chip_.read_status();
}

std::uint32_t Core::native_sample_rate() const
{
    return chip_.sample_rate(master_clock_);
}

void Core::generate(std::int32_t *left, std::int32_t *right, std::size_t frames)
{
    if (frames == 0)
        return;

    for (std::size_t i = 0; i < frames; ++i) {
        ymfm::ym2151::output_data output;
        chip_.generate(&output, 1);
        left[i] = output.data[0];
        right[i] = output.data[1];
    }
}

void Core::generate(double *left, double *right, std::size_t frames)
{
    constexpr double scale = 1.0 / 32768.0;
    for (std::size_t i = 0; i < frames; ++i) {
        ymfm::ym2151::output_data output;
        chip_.generate(&output, 1);
        left[i] = output.data[0] * scale;
        right[i] = output.data[1] * scale;
    }
}

} // namespace adlplug::opm
