// SPDX-FileCopyrightText: 2027 Yuma Kakei <yumasansansan@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "opm/core/opm_player.h"
#include "utility/chip_resampler.h"
#include "utility/midi.h"
#include "JuceHeader.h"

#include <array>
#include <atomic>
#include <memory>
#include <vector>

class OpmPluginProcessor final : public juce::AudioProcessor {
public:
    OpmPluginProcessor();

    void prepareToPlay(double sample_rate, int maximum_block_size) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout &layouts) const override;
    void processBlock(juce::AudioBuffer<float> &buffer, juce::MidiBuffer &midi)
        [[clang::nonblocking]] override;
    void processBlock(juce::AudioBuffer<double> &buffer, juce::MidiBuffer &midi)
        [[clang::nonblocking]] override;
    void processBlockBypassed(juce::AudioBuffer<float> &buffer, juce::MidiBuffer &midi)
        [[clang::nonblocking]] override;
    void processBlockBypassed(juce::AudioBuffer<double> &buffer, juce::MidiBuffer &midi)
        [[clang::nonblocking]] override;
    bool supportsDoublePrecisionProcessing() const override { return true; }
    juce::AudioProcessorEditor *createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    const juce::String getName() const override { return "OPMplug-Next"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 4.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String &) override {}
    void getStateInformation(juce::MemoryBlock &data) override;
    void setStateInformation(const void *data, int size) override;

private:
    template <class Sample>
    void process_audio(juce::AudioBuffer<Sample> &buffer, juce::MidiBuffer &midi)
        [[clang::nonblocking]];
    template <class Sample>
    void clear_audio(juce::AudioBuffer<Sample> &buffer, juce::MidiBuffer &midi)
        [[clang::nonblocking]];

    static juce::AudioProcessorValueTreeState::ParameterLayout create_parameter_layout();

    juce::AudioProcessorValueTreeState parameters_;
    std::atomic<float> *volume_ = nullptr;
    std::atomic<float> *core_model_ = nullptr;
    std::unique_ptr<adlplug::opm::Player> player_;
    Chip_Resampler resampler_;
    std::array<std::vector<double>, 2> scratch_;
    unsigned maximum_block_size_ = 0;
};
