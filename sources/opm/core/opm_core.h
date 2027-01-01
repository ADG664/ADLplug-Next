// SPDX-FileCopyrightText: 2027 Yuma Kakei <yumasansansan@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "ymfm_opm.h"

#include <cstddef>
#include <cstdint>

namespace adlplug::opm {

class Core : public ymfm::ymfm_interface {
public:
    static constexpr std::uint32_t default_master_clock = 3579545;

    explicit Core(std::uint32_t master_clock = default_master_clock);

    void reset();
    void write_address(std::uint8_t address);
    void write_data(std::uint8_t data);
    void write(std::uint32_t offset, std::uint8_t data);
    [[nodiscard]] std::uint8_t read_status();
    [[nodiscard]] std::uint32_t native_sample_rate() const;
    void generate(std::int32_t *left, std::int32_t *right, std::size_t frames);
    void generate(double *left, double *right, std::size_t frames);

private:
    std::uint32_t master_clock_;
    ymfm::ym2151 chip_;
};

} // namespace adlplug::opm
