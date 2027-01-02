// SPDX-FileCopyrightText: 2027 Yuma Kakei <yumasansansan@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "ymfm_opm.h"
#include "opm.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace adlplug::opm {

enum class EmulatorCore : std::uint8_t {
    ymfm,
    nuked_opm
};

enum class ChipModel : std::uint8_t {
    ym2151_opm,
    ym2164_opp
};

class Core final : public ymfm::ymfm_interface {
public:
    static constexpr std::uint32_t default_master_clock = 3579545;

    explicit Core(std::uint32_t master_clock = default_master_clock,
                  EmulatorCore emulator = EmulatorCore::ymfm,
                  ChipModel model = ChipModel::ym2151_opm);

    void select(EmulatorCore emulator, ChipModel model);
    void reset();
    void write_address(std::uint8_t address);
    void write_data(std::uint8_t data);
    void write(std::uint32_t offset, std::uint8_t data);
    [[nodiscard]] std::uint8_t read_status();
    [[nodiscard]] std::uint32_t native_sample_rate() const;
    [[nodiscard]] bool consume_write_queue_overflow();
    void generate(std::int32_t *left, std::int32_t *right, std::size_t frames);
    void generate(double *left, double *right, std::size_t frames);

private:
    struct RegisterWrite {
        std::uint8_t address = 0;
        std::uint8_t data = 0;
    };

    static constexpr std::size_t write_queue_capacity = 4096;

    void generate_one(std::int32_t *left, std::int32_t *right);
    void queue_nuked_write(std::uint8_t address, std::uint8_t data);

    std::uint32_t master_clock_;
    EmulatorCore emulator_;
    ChipModel model_;
    ymfm::ym2151 chip_;
    ymfm::ym2164 opp_chip_;
    opm_t nuked_chip_{};
    std::array<RegisterWrite, write_queue_capacity> write_queue_{};
    std::size_t write_queue_head_ = 0;
    std::size_t write_queue_size_ = 0;
    bool write_queue_overflowed_ = false;
    std::uint8_t address_latch_ = 0;
    std::uint8_t write_phase_ = 0;
};

} // namespace adlplug::opm
