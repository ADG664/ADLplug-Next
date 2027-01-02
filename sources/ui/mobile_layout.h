// SPDX-FileCopyrightText: 2026-2027 Yuma Kakei <yumasansansan@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "JuceHeader.h"
#include "ui/main_component.h"
#include "ui/scope.h"
#include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>

// The settings of the audio and MIDI devices, over the whole screen, which may
// be too low for them: they scroll.
class Audio_Settings_Panel : public Component {
public:
    explicit Audio_Settings_Panel(StandalonePluginHolder &holder)
        : holder_(holder),
          selector_(holder.deviceManager, 0, 0, 2, 2, true, false, true, false)
    {
        setOpaque(true);
        selector_.setSize(520, 600);
        viewport_.setViewedComponent(&selector_, false);
        viewport_.setScrollOnDragMode(Viewport::ScrollOnDragMode::all);
        addAndMakeVisible(viewport_);
        close_.onClick = [this] {
            holder_.saveAudioDeviceState();
            setVisible(false);
        };
        addAndMakeVisible(close_);
    }

    void paint(Graphics &g) override
    {
        g.fillAll(findColour(ResizableWindow::backgroundColourId));
    }

    void resized() override
    {
        Rectangle<int> area = getLocalBounds().reduced(8);
        close_.setBounds(area.removeFromRight(96).removeFromTop(40));
        viewport_.setBounds(area.withSizeKeepingCentre(jmin(area.getWidth(), 540), area.getHeight()));
    }

private:
    StandalonePluginHolder &holder_;
    AudioDeviceSelectorComponent selector_;
    Viewport viewport_;
    TextButton close_ {"Close"};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Audio_Settings_Panel)
};

// The layout of a touch screen: the desktop interface above a keyboard which
// spans the screen. The main component keeps its own size and positions, and is
// scaled and clipped to show all that is above its own keyboard. Its background
// carries on to the edges of the screen.
class Mobile_Layout : public Component, private Timer {
public:
    Mobile_Layout(Main_Component &main, const AdlplugAudioProcessor &proc)
        : proc_(proc), main_(main), scope_(proc), keyboard_(main.keyboard_state(), MidiKeyboardComponent::horizontalKeyboard)
    {
        addAndMakeVisible(clip_);
        clip_.addAndMakeVisible(main_);
        addAndMakeVisible(keyboard_);
        keyboard_.setLowestVisibleKey(48);
        btn_audio_.onClick = [this] { show_audio_settings(); };
        addAndMakeVisible(btn_audio_);
        main_.addAndMakeVisible(scope_);
        // As wide as the box of the part below it.
        scope_.setBounds(300, 6, 146, 60);
        startTimer(2000);
    }

    // The keyboard plays the part that is selected.
    void update_channel()
    {
        keyboard_.setMidiChannel(static_cast<int>(main_.midi_channel()) + 1);
    }

    void paint(Graphics &g) override
    {
#if defined(ADLPLUG_OPL3)
        const Colour from(0xff3f6a8b), to(0xff274c70);
#else
        const Colour from(0xff8b3f4b), to(0xff602731);
#endif
        const AffineTransform transform = main_.getTransform()
            .translated(clip_.getPosition().toFloat());
        g.addTransform(transform);
        g.setGradientFill(ColourGradient(from, 150.0f, 50.0f, to, 800.0f, 600.0f, true));
        g.fillRect(getLocalBounds().toFloat().transformedBy(transform.inverted()));
    }

    void resized() override
    {
        Rectangle<int> area = getLocalBounds();
        // All of the desktop layout but its keyboard.
        const float shown_width = 800.0f, shown_height = 516.0f;
        const float scale = jmin(static_cast<float>(area.getWidth()) / shown_width,
                                 static_cast<float>(area.getHeight()) * (shown_height / 600.0f) / shown_height);

        const Rectangle<int> top = area.removeFromTop(roundToInt(shown_height * scale));
        clip_.setBounds(top.withSizeKeepingCentre(roundToInt(shown_width * scale), top.getHeight()));
        main_.setTransform(AffineTransform::scale(scale));

        btn_audio_.setBounds(8, 8, 72, 36);
        keyboard_.setBounds(area);
        // Four octaves of white keys, and one.
        keyboard_.setKeyWidth(static_cast<float>(area.getWidth()) / 29.0f);
        if (settings_)
            settings_->setBounds(getLocalBounds());
        repaint();
    }

private:
    // Android ends an app without telling it to shut down, which is when the
    // standalone would save: save as it goes instead. Reading the state holds
    // up the sound for a moment, so only while there is none.
    void timerCallback() override
    {
        if (proc_.vu_level(0) < 1e-4 && proc_.vu_level(1) < 1e-4)
            save();
    }

    static void save()
    {
        StandalonePluginHolder *holder = StandalonePluginHolder::getInstance();
        if (holder == nullptr)
            return;
        holder->savePluginState();
        holder->saveAudioDeviceState();
        if (auto *file = dynamic_cast<PropertiesFile *>(holder->settings.get()))
            file->saveIfNeeded();
    }

    void show_audio_settings()
    {
        StandalonePluginHolder *holder = StandalonePluginHolder::getInstance();
        if (holder == nullptr)
            return;
        settings_ = std::make_unique<Audio_Settings_Panel>(*holder);
        addAndMakeVisible(*settings_);
        settings_->setBounds(getLocalBounds());
    }

    const AdlplugAudioProcessor &proc_;
    Main_Component &main_;
    Scope scope_;
    Component clip_;
    MidiKeyboardComponent keyboard_;
    TextButton btn_audio_ {"Audio"};
    std::unique_ptr<Audio_Settings_Panel> settings_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Mobile_Layout)
};
