// SPDX-FileCopyrightText: 2026 Yuma Kakei <yumasansansan@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// This file is part of ADLplug-Next. The SPDX lines name its copyright holder
// and its license, in the machine-readable form of the REUSE specification: the
// GNU General Public License, version 3 or any later version
// (LICENSES/GPL-3.0-or-later.txt).
//
// ADLplug-Next's own OPL3 core (sources/opl3/core) against the low-level core
// it is drawn from, YMF262-LLE as libADLMIDI's wrapper drives it (nopl3.c):
// the same register writes at the same samples have to make the same samples,
// sample for sample, on every pass the core can take on this processor -- the
// C++ one and each written by hand that it has the instructions for. The unit
// test opl3_core_matches_low_level_core holds three sequences of random writes
// to this; here the fuzzer chooses the writes and when they come, which reaches
// what neither those sequences nor libADLMIDI write: any register in any
// order, many writes in one sample, and resets in the middle of a sound.
//
// The writes keep to what the test writes. The chip starts in OPL3 mode with
// its waveforms enabled (0x105 = 1, 0x01 = 0x20), as it does again after a
// reset here, and the test registers are left alone: a write that the input
// makes to 0x01 or 0x101 goes to 0x03 or 0x103 instead, as the test does. The
// bits of the test register reach into the chip in ways that no program plays
// with, and the core does not follow them.
//
// The input is records, and a byte the input does not reach is read as zero. A
// record is one byte, and the bits at its top say what it is:
//
//   0bdddddd  a write, after d samples (none to 63): the register is in the
//             byte that follows, of the first bank or, with b, of the second,
//             and its value in the byte after that
//   10dddddd  (d + 1) * 64 samples with no write, for an envelope to get
//             somewhere
//   11xxxxxx  a reset of both cores, as libADLMIDI's wrapper resets the
//             low-level one, with whatever writes are still queued, and the
//             chip set up again as it starts
//
// The wrapper's reset holds the chip in reset for 100 samples and runs it for
// 100 more, and the queue goes on through both: what lands while the chip is
// held is lost, and what lands after it plays in samples that no one hears.
// libADLMIDI resets a chip when it sets the chip's rate (the wrapper of each
// core resets it there: sources/opl3/core/adlmidi_chip.cc, and nopl3_set_rate),
// right after it has queued the writes that silence every channel.
//
// After the last record come 256 samples more, which the writes still queued
// land in. A run stops taking records after 4096 samples, a twelfth of a second
// of the chip, so that an input costs a fraction of a second even under the
// sanitizers, the low-level core being slow; and after 2048 writes, the length
// of the queue that both cores keep, since past that the two part ways. Where
// the queue is full, the wrapper of the low-level core writes the oldest write
// at once and runs the chip on by two cycles for it, and the core here writes
// it at once and runs nothing on, so the first sample after it differs (2100
// writes at once: 0 and 0 here, 12 and 12 there).

#include "fuzz.h"
#include "opl3/core/core.h"

#include "chips/ymf262_lle/nopl3.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <vector>

using adlplug::opl3::Core;

namespace {

constexpr int clock_rate = 14318182;
constexpr int chip_rate = 49716;
constexpr unsigned samples_max = 4096;
constexpr unsigned writes_max = 2048;
constexpr unsigned samples_after = 256;

struct Pass_Name {
    Core::Pass pass;
    const char *name;
};

constexpr std::array<Pass_Name, 7> pass_names{{
    {.pass = Core::Pass::cpp, .name = "C++"},
    {.pass = Core::Pass::avx2, .name = "AVX2"},
    {.pass = Core::Pass::avx2_vnni, .name = "AVX2 with AVX-VNNI"},
    {.pass = Core::Pass::avx512, .name = "AVX-512"},
    {.pass = Core::Pass::avx512_vnni, .name = "AVX-512 with VNNI"},
    {.pass = Core::Pass::avx512_vbmi, .name = "AVX-512 with VBMI"},
    {.pass = Core::Pass::avx512_vbmi_vnni, .name = "AVX-512 with VBMI and VNNI"},
}};

// The low-level core, made and let go of with the input.
struct Low_Level {
    void *chip = nopl3_init(clock_rate, chip_rate);
    Low_Level() = default;
    Low_Level(const Low_Level &) = delete;
    Low_Level &operator=(const Low_Level &) = delete;
    ~Low_Level() { nopl3_shutdown(chip); }
};

class Comparison {
public:
    Comparison()
    {
        for (const Pass_Name &p : pass_names) {
            if (Core::runs(p.pass))
                cores_.push_back({.core = std::make_unique<Core>(p.pass), .name = p.name});
        }
        set_up();
    }

    // What the chip is told when it starts, and again after a reset.
    void set_up()
    {
        write(0x105, 1);
        write(0x01, 0x20);
    }

    void write(unsigned address, unsigned value)
    {
        for (const Our_Core &c : cores_)
            c.core->write(static_cast<std::uint16_t>(address), static_cast<std::uint8_t>(value));
        nopl3_write_buf(low_level_.chip, static_cast<unsigned short>(address), static_cast<unsigned char>(value));
        ++written_;
    }

    // Whether so many writes more keep the run within the queue's length.
    [[nodiscard]] bool can_write(unsigned count) const { return written_ + count <= writes_max; }

    void reset()
    {
        for (const Our_Core &c : cores_)
            c.core->reset();
        nopl3_reset(low_level_.chip);
        set_up();
    }

    void generate(unsigned count)
    {
        for (unsigned n = 0; n < count; ++n) {
            short theirs[2];
            nopl3_getsample_one_native(low_level_.chip, theirs);
            for (const Our_Core &c : cores_) {
                std::int32_t ours[2];
                c.core->generate(ours);
                if (ours[0] != theirs[0] || ours[1] != theirs[1]) {
                    std::fprintf(stderr, "sample %u: the %s pass makes %d %d, the low-level core %d %d\n",
                                 generated_, c.name, static_cast<int>(ours[0]), static_cast<int>(ours[1]),
                                 static_cast<int>(theirs[0]), static_cast<int>(theirs[1]));
                    FUZZ_CHECK(ours[0] == theirs[0] && ours[1] == theirs[1]);
                }
            }
            ++generated_;
        }
    }

    [[nodiscard]] unsigned generated() const { return generated_; }

private:
    struct Our_Core {
        std::unique_ptr<Core> core;
        const char *name;
    };
    std::vector<Our_Core> cores_;
    Low_Level low_level_;
    unsigned generated_ = 0;
    unsigned written_ = 0;
};

}  // namespace

int LLVMFuzzerTestOneInput(const std::uint8_t *data, std::size_t size)
{
    const auto byte = [data, size](std::size_t i) -> unsigned { return i < size ? data[i] : 0u; };

    Comparison chips;
    std::size_t i = 0;
    while (i < size && chips.generated() < samples_max) {
        const unsigned record = byte(i++);
        // A record that writes, and a reset, which writes twice.
        if (!chips.can_write((record >> 6) == 3 ? 2 : (record >> 7) == 0 ? 1 : 0))
            break;
        switch (record >> 6) {
        case 0:
        case 1: {
            chips.generate(record & 0x3fu);
            unsigned address = ((record & 0x40u) << 2) | byte(i);
            const unsigned value = byte(i + 1);
            i += 2;
            if ((address & 0xffu) == 0x01)
                address ^= 0x02;
            chips.write(address, value);
            break;
        }
        case 2:
            chips.generate(((record & 0x3fu) + 1) * 64);
            break;
        default:
            chips.reset();
            break;
        }
    }
    chips.generate(samples_after);
    return 0;
}
