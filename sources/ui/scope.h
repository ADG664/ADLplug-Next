// SPDX-FileCopyrightText: 2027 Yuma Kakei <yumasansansan@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "JuceHeader.h"
#include "plugin_processor.h"
#include <algorithm>
#include <array>
#include <cmath>

// An oscilloscope of what the synthesizer puts out, framed as the level bars
// beside it are, and empty while there is silence, as they are. It starts the
// trace where the wave rises through zero, so that a held note stands still.
// Full scale is the height of the frame, as it is the length of a level bar.
class Scope : public Component, private Timer {
public:
    explicit Scope(const AdlplugAudioProcessor &proc) : proc_(proc)
    {
        setInterceptsMouseClicks(false, false);
        startTimerHz(30);
    }

    void paint(Graphics &g) override
    {
        const Rectangle<float> area = getLocalBounds().toFloat();
        g.setColour(Colour(0xff8e989b));
        g.drawRect(getLocalBounds(), 1);

        std::size_t start = 1;
        while (start < samples_.size() - shown && !(samples_[start - 1] < 0.0f && samples_[start] >= 0.0f))
            ++start;
        if (start >= samples_.size() - shown)
            start = samples_.size() - shown;

        float peak = 0.0f;
        for (std::size_t i = start; i < start + shown; ++i)
            peak = std::max(peak, std::abs(samples_[i]));
        if (peak < 1e-4f)
            return;

        Path path;
        for (std::size_t i = 0; i < shown; ++i) {
            const float x = area.getX() + 2.0f + (area.getWidth() - 4.0f) * static_cast<float>(i) / (shown - 1);
            const float y = area.getCentreY()
                - 0.48f * area.getHeight() * jlimit(-1.0f, 1.0f, samples_[start + i]);
            if (i == 0)
                path.startNewSubPath(x, y);
            else
                path.lineTo(x, y);
        }
        // The colour of the level bars beside it at the tip, for the louder
        // channel: they run from a hue of 210 degrees through 240 backwards,
        // from blue through green and yellow to red (vu_meter.cc).
        const float level = static_cast<float>(
            jlimit(0.0, 1.0, std::max(proc_.vu_level(0), proc_.vu_level(1))));
        g.setColour(Colour::fromHSV((210.0f - 240.0f * level) / 360.0f, 0.75f, 0.75f, 1.0f));
        g.strokePath(path, PathStrokeType(1.2f));
    }

private:
    static constexpr std::size_t shown = 1024;

    void timerCallback() override
    {
        proc_.read_scope(samples_);
        repaint();
    }

    const AdlplugAudioProcessor &proc_;
    std::array<float, AdlplugAudioProcessor::scope_size> samples_ {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Scope)
};
