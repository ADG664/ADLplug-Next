// SPDX-FileCopyrightText: 2026-2027 Yuma Kakei <yumasansansan@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "JuceHeader.h"
#include "ui/main_component.h"

// The layout of a touch screen, in two pages: one to play, with the controls of
// the bank and the part above a large keyboard, and one with the desktop
// interface to edit. The main component keeps its own size and positions, and
// is scaled and clipped to show the part that is wanted, without its keyboard:
// the one here spans the screen, as the background does.
class Mobile_Layout : public Component {
public:
    explicit Mobile_Layout(Main_Component &main)
        : main_(main), keyboard_(main.keyboard_state(), MidiKeyboardComponent::horizontalKeyboard)
    {
        for (TextButton *button : {&btn_play_, &btn_edit_}) {
            button->setClickingTogglesState(true);
            button->setRadioGroupId(1);
            addAndMakeVisible(button);
        }
        btn_play_.setToggleState(true, dontSendNotification);
        btn_play_.onClick = [this] { resized(); };
        btn_edit_.onClick = [this] { resized(); };
        addAndMakeVisible(strip_);
        addAndMakeVisible(keyboard_);
        keyboard_.setLowestVisibleKey(48);
    }

    // The keyboard plays the part that is selected.
    void update_channel()
    {
        keyboard_.setMidiChannel(static_cast<int>(main_.midi_channel()) + 1);
    }

    // The background of the main component, carried on to the edges of the
    // screen.
    void paint(Graphics &g) override
    {
#if defined(ADLPLUG_OPL3)
        const Colour from(0xff3f6a8b), to(0xff274c70);
#else
        const Colour from(0xff8b3f4b), to(0xff602731);
#endif
        const AffineTransform transform = main_.getTransform()
            .translated(strip_.getPosition().toFloat());
        g.addTransform(transform);
        g.setGradientFill(ColourGradient(from, 150.0f, 50.0f, to, 800.0f, 600.0f, true));
        g.fillRect(getLocalBounds().toFloat().transformedBy(transform.inverted()));
    }

    void resized() override
    {
        Rectangle<int> area = getLocalBounds();
        const bool play = btn_play_.getToggleState();

        // The part of the main component that the page shows: the bank, part
        // and volume, or all that is above its keyboard.
        const Rectangle<float> shown = play ? Rectangle<float>(8, 68, 562, 68)
                                            : Rectangle<float>(0, 0, 800, 516);
        // The editing page divides the height as the desktop layout does, with
        // a little more for the keys.
        const float share = play ? 0.4f : shown.getHeight() / 600.0f;
        const float scale = jmin(
            static_cast<float>(area.getWidth() - 2 * tab_width) / shown.getWidth(),
            static_cast<float>(area.getHeight()) * share / shown.getHeight());

        Rectangle<int> top = area.removeFromTop(roundToInt(shown.getHeight() * scale));
        strip_.setBounds(top.withSizeKeepingCentre(roundToInt(shown.getWidth() * scale),
                                                   top.getHeight()));
        strip_.addAndMakeVisible(main_);
        main_.setTransform(AffineTransform::translation(-shown.getX(), -shown.getY()).scaled(scale));

        Rectangle<int> tabs = top.removeFromLeft(tab_width);
        btn_play_.setBounds(tabs.removeFromTop(tabs.getHeight() / 2).reduced(4));
        btn_edit_.setBounds(tabs.reduced(4));

        keyboard_.setBounds(area);
        // White keys on the screen: two octaves to play, four while editing.
        keyboard_.setKeyWidth(static_cast<float>(area.getWidth()) / (play ? 15.0f : 29.0f));
        repaint();
    }

private:
    static constexpr int tab_width = 56;
    Main_Component &main_;
    TextButton btn_play_ {"Play"};
    TextButton btn_edit_ {"Edit"};
    Component strip_;
    MidiKeyboardComponent keyboard_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Mobile_Layout)
};
