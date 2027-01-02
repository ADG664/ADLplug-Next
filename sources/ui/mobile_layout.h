// SPDX-FileCopyrightText: 2026-2027 Yuma Kakei <yumasansansan@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "JuceHeader.h"
#include "ui/main_component.h"

// The layout of a touch screen, in two pages: one to play, with the controls of
// the bank and the part above a large keyboard, and one with the whole desktop
// interface to edit. The main component keeps its own size and positions, and
// is scaled, and clipped on the playing page, to show where it is wanted.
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
        addChildComponent(keyboard_);
        keyboard_.setLowestVisibleKey(48);
    }

    // The keyboard plays the part that is selected.
    void update_channel()
    {
        keyboard_.setMidiChannel(static_cast<int>(main_.midi_channel()) + 1);
    }

    void resized() override
    {
        Rectangle<int> area = getLocalBounds();
        Rectangle<int> tabs = area.removeFromLeft(tab_width);
        btn_play_.setBounds(tabs.removeFromTop(tabs.getHeight() / 2).reduced(4));
        btn_edit_.setBounds(tabs.reduced(4));

        const bool play = btn_play_.getToggleState();
        strip_.setVisible(play);
        keyboard_.setVisible(play);

        if (play) {
            // The part of the main component with the bank, part and volume.
            const Rectangle<float> shown(8, 68, 562, 68);
            const float scale = jmin(static_cast<float>(area.getWidth()) / shown.getWidth(),
                                     static_cast<float>(area.getHeight()) * 0.4f / shown.getHeight());
            const int width = roundToInt(shown.getWidth() * scale);
            strip_.setBounds(area.removeFromTop(roundToInt(shown.getHeight() * scale))
                                 .withSizeKeepingCentre(width, roundToInt(shown.getHeight() * scale)));
            strip_.addAndMakeVisible(main_);
            main_.setTransform(AffineTransform::translation(-shown.getX(), -shown.getY()).scaled(scale));

            keyboard_.setBounds(area);
            // Fifteen white keys, two octaves and one, are wide enough to touch.
            keyboard_.setKeyWidth(static_cast<float>(area.getWidth()) / 15.0f);
        }
        else {
            addAndMakeVisible(main_);
            // Fills the screen, which is wider than the layout is: it is
            // stretched sideways rather than left with empty margins.
            main_.setTransform(RectanglePlacement(RectanglePlacement::stretchToFit)
                .getTransformToFit(main_.getLocalBounds().toFloat(), area.toFloat()));
        }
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
