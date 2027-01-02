// SPDX-FileCopyrightText: 2027 Yuma Kakei <yumasansansan@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "opm/opm_plugin_processor.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace {

constexpr const char *volume_parameter_id = "master_volume";
constexpr const char *core_model_parameter_id = "core_model";

struct CoreModel {
    adlplug::opm::EmulatorCore emulator;
    adlplug::opm::ChipModel model;
};

constexpr std::array<CoreModel, 4> core_models = {{
    {adlplug::opm::EmulatorCore::ymfm, adlplug::opm::ChipModel::ym2151_opm},
    {adlplug::opm::EmulatorCore::ymfm, adlplug::opm::ChipModel::ym2164_opp},
    {adlplug::opm::EmulatorCore::nuked_opm, adlplug::opm::ChipModel::ym2151_opm},
    {adlplug::opm::EmulatorCore::nuked_opm, adlplug::opm::ChipModel::ym2164_opp}
}};

std::size_t selected_core_model(const std::atomic<float> *parameter)
{
    const auto selected = static_cast<long>(std::lround(parameter->load(std::memory_order_relaxed)));
    return static_cast<std::size_t>(std::clamp<long>(
        selected, 0, static_cast<long>(core_models.size() - 1)));
}

} // namespace

OpmPluginProcessor::OpmPluginProcessor()
    : AudioProcessor(BusesProperties().withOutput(
          "Output", juce::AudioChannelSet::stereo(), true)),
      parameters_(*this, nullptr, "OPMplug", create_parameter_layout())
{
    volume_ = parameters_.getRawParameterValue(volume_parameter_id);
    core_model_ = parameters_.getRawParameterValue(core_model_parameter_id);
}

juce::AudioProcessorValueTreeState::ParameterLayout
OpmPluginProcessor::create_parameter_layout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{volume_parameter_id, 1}, "Master Volume",
        juce::NormalisableRange<float>{0.0f, 1.0f}, 0.8f));
    layout.add(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{core_model_parameter_id, 1}, "Core / Chip",
        juce::StringArray{
            "YMFM: YM2151 (OPM)",
            "YMFM: YM2164 (OPP)",
            "Nuked-OPM: YM2151 (OPM)",
            "Nuked-OPM: YM2164 (OPP)"
        }, 0));
    return layout;
}

void OpmPluginProcessor::prepareToPlay(double sample_rate, int maximum_block_size)
{
    const auto host_rate = static_cast<unsigned>(std::llround(sample_rate));
    maximum_block_size_ = static_cast<unsigned>(std::max(1, maximum_block_size));
    for (auto &channel : scratch_)
        channel.assign(maximum_block_size_, 0.0);

    const unsigned native_rate = adlplug::opm::Core::default_master_clock / 64;
    mp::resample::Design design;
    std::string why;
    resampler_.unprepare();
    const bool designed = mp::resample::design_from_name("good", design);
    const bool resampled = designed && host_rate != native_rate &&
        resampler_.prepare(native_rate, host_rate, maximum_block_size_, design, why);

    const std::uint32_t clock = resampled || host_rate == native_rate
        ? adlplug::opm::Core::default_master_clock
        : static_cast<std::uint32_t>(host_rate * 64u);
    const CoreModel selected = core_models[selected_core_model(core_model_)];
    player_ = std::make_unique<adlplug::opm::Player>(
        clock, selected.emulator, selected.model);
}

void OpmPluginProcessor::releaseResources()
{
    player_.reset();
    resampler_.unprepare();
    for (auto &channel : scratch_)
        channel.clear();
    maximum_block_size_ = 0;
}

bool OpmPluginProcessor::isBusesLayoutSupported(const BusesLayout &layouts) const
{
    return layouts.getMainInputChannelSet().isDisabled() &&
           layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

template <class Sample>
void OpmPluginProcessor::process_audio(juce::AudioBuffer<Sample> &buffer,
                                      juce::MidiBuffer &midi)
{
    const juce::ScopedNoDenormals no_denormals;
    if (!player_ || maximum_block_size_ == 0 || buffer.getNumChannels() < 2) {
        clear_audio(buffer, midi);
        return;
    }

    const CoreModel selected = core_models[selected_core_model(core_model_)];
    player_->select(selected.emulator, selected.model);

    auto *left = buffer.getWritePointer(0);
    auto *right = buffer.getWritePointer(1);
    const unsigned frames = static_cast<unsigned>(buffer.getNumSamples());
    const double gain = static_cast<double>(volume_->load(std::memory_order_relaxed));

    auto render = [&](unsigned start, unsigned count) {
        unsigned done = 0;
        while (done < count) {
            const unsigned chunk = std::min(maximum_block_size_, count - done);
            resampler_.pull(scratch_[0].data(), scratch_[1].data(), chunk,
                [this](double *l, double *r, unsigned n) {
                    player_->generate(l, r, n);
                });
            for (unsigned i = 0; i < chunk; ++i) {
                left[start + done + i] = static_cast<Sample>(scratch_[0][i] * gain);
                right[start + done + i] = static_cast<Sample>(scratch_[1][i] * gain);
            }
            done += chunk;
        }
    };

    Midi_Input_Source::Buffer_Cursor cursor {.current = midi.begin(), .end = midi.end()};
    Midi_Input_Source source(cursor);
    unsigned position = 0;
    Midi_Input_Message message;
    while ((message = source.get_next_event())) {
        const unsigned event_frame = static_cast<unsigned>(
            std::clamp(message.time, static_cast<int>(position), static_cast<int>(frames)));
        render(position, event_frame - position);
        player_->play_midi(message.data, message.size);
        position = event_frame;
    }
    render(position, frames - position);
    midi.clear();
    if (player_->consume_write_queue_overflow())
        juce::Logger::writeToLog("OPMplug: Nuked-OPM register write queue overflowed");
}

template <class Sample>
void OpmPluginProcessor::clear_audio(juce::AudioBuffer<Sample> &buffer, juce::MidiBuffer &midi)
{
    buffer.clear();
    midi.clear();
}

void OpmPluginProcessor::processBlock(juce::AudioBuffer<float> &buffer, juce::MidiBuffer &midi)
{
    process_audio(buffer, midi);
}

void OpmPluginProcessor::processBlock(juce::AudioBuffer<double> &buffer, juce::MidiBuffer &midi)
{
    process_audio(buffer, midi);
}

void OpmPluginProcessor::processBlockBypassed(juce::AudioBuffer<float> &buffer,
                                              juce::MidiBuffer &midi)
{
    clear_audio(buffer, midi);
}

void OpmPluginProcessor::processBlockBypassed(juce::AudioBuffer<double> &buffer,
                                              juce::MidiBuffer &midi)
{
    clear_audio(buffer, midi);
}

void OpmPluginProcessor::getStateInformation(juce::MemoryBlock &data)
{
    if (const auto xml = parameters_.copyState().createXml())
        copyXmlToBinary(*xml, data);
}

void OpmPluginProcessor::setStateInformation(const void *data, int size)
{
    if (const auto xml = getXmlFromBinary(data, size)) {
        if (xml->hasTagName(parameters_.state.getType()))
            parameters_.replaceState(juce::ValueTree::fromXml(*xml));
    }
}

juce::AudioProcessor *JUCE_CALLTYPE createPluginFilter()
{
    return new OpmPluginProcessor();
}
