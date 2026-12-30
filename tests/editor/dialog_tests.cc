// SPDX-FileCopyrightText: 2026 Yuma Kakei <yumasansansan@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// This file is part of ADLplug-Next. The SPDX lines name its copyright holder
// and its license, in the machine-readable form of the REUSE specification: the
// GNU General Public License, version 3 or any later version
// (LICENSES/GPL-3.0-or-later.txt).
//
// The dialogs of the editor, driven as a person drives them: the resampling, a
// new program, the names of a program and its bank, and the pictures of the
// algorithms that the help shows. The first tests have each on its own, with no
// window around it, and look at what it shows and what it hands back. The last
// ones open each from the editor itself, in a window, beside a processor that
// plays, and look at what has reached the processor.
//
// The controls are found as a person finds them, by the label beside them, and
// not by a name that only the code knows, so a label that stands beside another
// field than its own fails here too.
//
// The program links the plugin's own code, the library that its VST3, its LV2
// and the standalone program are made of (tests/CMakeLists.txt). That is built
// without JUCE's modal loops, so that nothing in it waits for an event but the
// message loop itself. The main thread runs that loop here, as it does in a
// host, and the script of a test runs on a thread beside it, which has the
// message thread do each step and waits for what comes of it.

#include "../unit/test.h"
#include "JuceHeader.h"
#include "adl/chip_settings.h"
#include "adl/instrument.h"
#include "bank_manager.h"
#include "parameter_block.h"
#include "plugin_processor.h"
#include "resampling_settings.h"
#include "ui/components/algorithm_component.h"
#include "ui/components/new_program_editor.h"
#include "ui/components/program_name_editor.h"
#include "ui/components/resampling_editor.h"
#include "ui/look_and_feel.h"
#include "ui/main_component.h"
#include "utility/name_field.h"
#if defined(ADLPLUG_OPL3)
#include "opl3/ui/components/algorithm_help.h"
#include "opl3/ui/components/algorithms.h"
#else
#include "opn2/ui/components/algorithm_help.h"
#include "opn2/ui/components/algorithms.h"
#endif
#if defined(JUCE_LINUX)
#include "../../tools/render/x_errors.h"
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace resample = mp::resample;

#if defined(JUCE_MAC)
namespace juce {
// Makes the application object of macOS, which the message loop is one of. JUCE
// begins its own applications with this, and declares it in no header.
void initialiseNSApplication();
}
#endif

namespace {

// Thrown where a test cannot go on, with the failure recorded.
struct Cannot_Go_On : std::exception {};

template <class T>
T &needed(T *pointer, const char *file, int line, const char *what)
{
    if (pointer == nullptr) {
        Test::fail(file, line, what);
        throw Cannot_Go_On{};
    }
    return *pointer;
}

// What a pointer points at, or the end of the test where it points at nothing.
#define NEED(...) needed((__VA_ARGS__), __FILE__, __LINE__, #__VA_ARGS__)

// Ends a test that would wait for ever. CTest would stop it in the end, with
// nothing said of why.
[[noreturn]] void give_up(const char *why)
{
    std::fprintf(stderr, "%s\n", why);
    std::_Exit(1);
}

// JUCE, alive for one test. On macOS a host has made the application object by
// the time that it loads a plugin, and the tests, which are the host here, make
// it too. AppKit makes one along with the first window, but there are tests that
// open none, and without the object there is no message loop to run.
class Gui {
public:
    Gui()
    {
#if defined(JUCE_LINUX)
        report_x_errors();
#elif defined(JUCE_MAC)
        initialiseNSApplication();
#endif
    }

private:
    ScopedJuceInitialiser_GUI juce_;
};

// JUCE, and the look that the editor gives its dialogs, with the fonts that the
// plugin carries rather than those a computer has: for a dialog on its own.
class Gui_With_Look : public Gui {
public:
    Gui_With_Look() { LookAndFeel::setDefaultLookAndFeel(&look_); }
    ~Gui_With_Look() { LookAndFeel::setDefaultLookAndFeel(nullptr); }
    Gui_With_Look(const Gui_With_Look &) = delete;
    Gui_With_Look &operator=(const Gui_With_Look &) = delete;

private:
    Custom_Look_And_Feel look_;
};

// Runs the script of a test beside the message loop, which the main thread, this
// one, runs until the script has ended.
template <class Script>
void beside_the_message_loop(Script script)
{
    std::atomic<bool> ended = false;
    std::thread thread([&script, &ended] {
        try {
            script();
        }
        catch (const Cannot_Go_On &) {
            std::fputs("the test cannot go on from there\n", stderr);
        }
        ended = true;
        MessageManager::getInstance()->stopDispatchLoop();
    });
    MessageManager::getInstance()->runDispatchLoop();
    // The script waits for steps that nothing would do now.
    if (!ended)
        give_up("the message loop has ended, and the script of the test has not");
    thread.join();
}

// Has the message thread run a step, and gives back what it returns. Whatever
// was posted to that thread before is done by then, such as a click, or the
// news that a text has changed.
template <class Step>
auto ui(Step step) -> decltype(step())
{
    std::packaged_task<decltype(step())()> task(std::move(step));
    std::future<decltype(step())> result = task.get_future();
    MessageManager::callAsync([posted = std::move(task)]() mutable { posted(); });
    if (result.wait_for(std::chrono::seconds(60)) != std::future_status::ready)
        give_up("the message thread has not done a step of the test within a minute");
    return result.get();
}

// Waits for something to be so, and says whether it came to be. A build with a
// sanitizer takes many times as long as another over the same step.
template <class Condition, class Meanwhile>
bool comes_true(Condition condition, Meanwhile meanwhile)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(60);
    while (!ui(condition)) {
        if (std::chrono::steady_clock::now() > end)
            return false;
        meanwhile();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return true;
}

template <class Condition>
bool comes_true(Condition condition)
{
    return comes_true(condition, [] {});
}

// --------------------------------------------------------------------------
// The controls of a dialog, as a person finds and uses them. These are for the
// message thread, as everything of a component is.

template <class T>
std::vector<T *> children_of(const Component &parent)
{
    std::vector<T *> found;
    for (Component *child : parent.getChildren()) {
        if (auto *wanted = dynamic_cast<T *>(child))
            found.push_back(wanted);
    }
    return found;
}

// The label that reads as given.
Label &label(const Component &dialog, const String &text)
{
    Label *found = nullptr;
    for (Label *candidate : children_of<Label>(dialog)) {
        if (candidate->getText() == text)
            found = candidate;
    }
    if (found == nullptr)
        std::fprintf(stderr, "no label reads \"%s\"\n", text.toRawUTF8());
    return NEED(found);
}

// The controls of a kind that stand to the right of another in its row, the
// nearest first.
template <class T>
std::vector<T *> right_of(const Component &other)
{
    const Rectangle<int> at = other.getBounds();
    std::vector<T *> found = children_of<T>(NEED(other.getParentComponent()));
    std::erase_if(found, [&at](const T *candidate) {
        const Rectangle<int> bounds = candidate->getBounds();
        return bounds.getX() < at.getRight() || !at.getVerticalRange().contains(bounds.getCentreY());
    });
    std::ranges::sort(found, {}, [](const T *candidate) { return candidate->getX(); });
    return found;
}

// The control of a kind that stands beside another, which is the nearest.
template <class T>
T &beside(const Component &other)
{
    const std::vector<T *> found = right_of<T>(other);
    return NEED(found.empty() ? nullptr : found.front());
}

// The control of a kind that stands under another: the nearest below it that
// begins where it begins.
template <class T>
T &under(const Component &other)
{
    const Rectangle<int> at = other.getBounds();
    T *nearest = nullptr;
    for (T *candidate : children_of<T>(NEED(other.getParentComponent()))) {
        const Rectangle<int> bounds = candidate->getBounds();
        if (bounds.getY() >= at.getBottom() && bounds.getX() == at.getX() &&
            (nearest == nullptr || bounds.getY() < nearest->getY()))
            nearest = candidate;
    }
    return NEED(nearest);
}

TextEditor &field(const Component &dialog, const String &name)
{
    return beside<TextEditor>(label(dialog, name));
}

ComboBox &list(const Component &dialog, const String &name)
{
    return beside<ComboBox>(label(dialog, name));
}

// The button that reads as given, whether it is one to press or one to tick.
Button &button(const Component &dialog, const String &text)
{
    Button *found = nullptr;
    for (Button *candidate : children_of<Button>(dialog)) {
        if (candidate->getButtonText() == text)
            found = candidate;
    }
    if (found == nullptr)
        std::fprintf(stderr, "no button reads \"%s\"\n", text.toRawUTF8());
    return NEED(found);
}

// Types over what a field holds.
void type(TextEditor &field, const String &text)
{
    field.selectAll();
    field.insertTextAtCaret(text);
}

// Picks the entry of a list that reads as given.
void pick(ComboBox &list, const String &text)
{
    int index = -1;
    for (int i = 0; i < list.getNumItems(); ++i) {
        if (list.getItemText(i) == text)
            index = i;
    }
    if (index < 0)
        std::fprintf(stderr, "no entry reads \"%s\"\n", text.toRawUTF8());
    NEED(index < 0 ? nullptr : &list).setSelectedItemIndex(index);
}

// --------------------------------------------------------------------------
// The resampling

// A field of the resampling editor that holds a number: its label, a number to
// type there that no design has by itself, and the design with that number.
struct Number_Field {
    const char *label;
    const char *text;
    bool whole;
    void (*put)(resample::Design &design);
};

constexpr std::array<Number_Field, 12> number_fields {{
    {.label = "Attenuation (dB)", .text = "96.5", .whole = false,
     .put = [](resample::Design &design) { design.attenuation_db = 96.5; }},
    {.label = "Passband ripple (dB)", .text = "0.25", .whole = false,
     .put = [](resample::Design &design) { design.passband_ripple_db = 0.25; }},
    {.label = "Bandwidth", .text = "0.875", .whole = false,
     .put = [](resample::Design &design) { design.bandwidth = 0.875; }},
    {.label = "Taps per phase", .text = "48", .whole = true,
     .put = [](resample::Design &design) { design.taps = 48; }},
    {.label = "Max taps", .text = "123456", .whole = true,
     .put = [](resample::Design &design) { design.max_taps = 123456; }},
    {.label = "Stages", .text = "3", .whole = true,
     .put = [](resample::Design &design) { design.stages = 3; }},
    {.label = "Cepstrum", .text = "17", .whole = true,
     .put = [](resample::Design &design) { design.cepstrum = 17; }},
    {.label = "Phase floor (dB)", .text = "140.5", .whole = false,
     .put = [](resample::Design &design) { design.phase_floor_db = 140.5; }},
    {.label = "Remez max taps", .text = "1025", .whole = true,
     .put = [](resample::Design &design) { design.remez_max_taps = 1025; }},
    {.label = "Refine rounds", .text = "31", .whole = true,
     .put = [](resample::Design &design) { design.refine_rounds = 31; }},
    {.label = "Refine patience", .text = "5", .whole = true,
     .put = [](resample::Design &design) { design.refine_patience = 5; }},
    {.label = "Measure points", .text = "65536", .whole = true,
     .put = [](resample::Design &design) { design.measure_points = 65536; }},
}};

const char *const library_line = "The library's straight line, as before";
const char *const own_filter = "The plugin's own filter";

// A resampling editor on its own, and the settings it has handed over.
struct Resampling_Dialog {
    Resampling_Editor editor;
    std::vector<Resampling_Settings> applied;
    int closed = 0;

    Resampling_Dialog()
    {
        editor.on_apply = [this](const Resampling_Settings &settings) { applied.push_back(settings); };
        editor.on_close = [this] { ++closed; };
    }

    // From the script: what Apply hands over, or nothing where it refuses.
    std::optional<Resampling_Settings> apply()
    {
        ui([this] {
            applied.clear();
            button(editor, "Apply").triggerClick();
        });
        return ui([this] { return applied.size() == 1 ? std::optional(applied.front()) : std::nullopt; });
    }

    // From the script: the named setting that the editor says it shows.
    String setting()
    {
        return ui([this] { return list(editor, "Setting").getText(); });
    }

    // From the script: whether one of the labels holds a text, as the one that
    // says what became of the settings does.
    bool says(const String &text)
    {
        return ui([this, &text] {
            return std::ranges::any_of(children_of<Label>(editor),
                                       [&text](const Label *l) { return l->getText().contains(text); });
        });
    }
};

// Every field hands over its own number, and nothing of the settings changes
// but that.
ADLPLUG_TEST(resampling_editor_hands_over_each_field)
{
    const Gui_With_Look gui;
    Resampling_Dialog dialog;
    const Resampling_Editor &editor = dialog.editor;

    beside_the_message_loop([&] {
        Resampling_Settings expected;
        CHECK(dialog.apply() == expected);

        for (const Number_Field &number : number_fields) {
            ui([&] { type(field(editor, number.label), number.text); });
            number.put(expected.design);
            CHECK(dialog.apply() == expected);
            CHECK(dialog.setting() == "By hand");
        }

        for (const auto method : {resample::Method::remez, resample::Method::refine, resample::Method::window}) {
            ui([&] { pick(list(editor, "Method"), resample::method_name(method)); });
            expected.design.method = method;
            CHECK(dialog.apply() == expected);
        }
        for (const auto window : {resample::Window::dolph, resample::Window::dpss, resample::Window::kaiser}) {
            ui([&] { pick(list(editor, "Window"), resample::window_name(window)); });
            expected.design.window = window;
            CHECK(dialog.apply() == expected);
        }
        for (const auto phase : {resample::Phase::minimum, resample::Phase::linear}) {
            ui([&] { pick(list(editor, "Phase"), resample::phase_name(phase)); });
            expected.design.phase = phase;
            CHECK(dialog.apply() == expected);
        }
        for (int i = 0; i < 2; ++i) {
            ui([&] { button(editor, "Verify").triggerClick(); });
            expected.design.verify = !expected.design.verify;
            CHECK(dialog.apply() == expected);
        }
        for (const char *where : {library_line, own_filter}) {
            ui([&] { pick(list(editor, "Where"), where); });
            expected.own_filter = where == own_filter;
            CHECK(dialog.apply() == expected);
        }

        CHECK(ui([&] { return dialog.closed; }) == 0);
        ui([&] { button(editor, "Close").triggerClick(); });
        CHECK(ui([&] { return dialog.closed; }) == 1);
    });
}

// A named setting fills in the fields it stands for, and leaves alone where the
// resampling is done. Its name goes as soon as a field is changed by hand, and
// comes back with the number that the setting has.
ADLPLUG_TEST(resampling_editor_fills_in_a_named_setting)
{
    const Gui_With_Look gui;
    Resampling_Dialog dialog;
    const Resampling_Editor &editor = dialog.editor;

    beside_the_message_loop([&] {
        Resampling_Settings expected;
        for (const char *where : {own_filter, library_line}) {
            ui([&] { pick(list(editor, "Where"), where); });
            expected.own_filter = where == own_filter;
            for (const char *name : resampling_preset_names) {
                ui([&] { pick(list(editor, "Setting"), name); });
                CHECK(resampling_preset(name, expected.design));
                CHECK(dialog.setting() == name);
                CHECK(dialog.apply() == expected);

                const String bandwidth = ui([&] { return field(editor, "Bandwidth").getText(); });
                ui([&] { type(field(editor, "Bandwidth"), "0.5"); });
                CHECK(dialog.setting() == "By hand");
                // A setting of no name is the one that the fields already hold.
                Resampling_Settings by_hand = expected;
                by_hand.design.bandwidth = 0.5;
                ui([&] { pick(list(editor, "Setting"), "By hand"); });
                CHECK(dialog.apply() == by_hand);
                ui([&] { type(field(editor, "Bandwidth"), bandwidth); });
                CHECK(dialog.setting() == name);
            }
        }
    });
}

// What is no number of a field's kind is refused in words that name the field,
// and nothing is handed over.
ADLPLUG_TEST(resampling_editor_refuses_what_is_no_number)
{
    const Gui_With_Look gui;
    Resampling_Dialog dialog;
    const Resampling_Editor &editor = dialog.editor;

    beside_the_message_loop([&] {
        for (const Number_Field &number : number_fields) {
            const String good = ui([&] { return field(editor, number.label).getText(); });
            std::vector<const char *> texts {"", " ", "fast", "1,5", "12 dB", "0x10", "1 2", "nan", "inf", "-inf"};
            if (number.whole)
                texts.insert(texts.end(), {"-1", "1.5", "4294967296", "1e3"});
            else
                texts.push_back("1e999");
            for (const char *text : texts) {
                ui([&] { type(field(editor, number.label), text); });
                const bool refused = !dialog.apply().has_value();
                const bool said = dialog.says(String(number.label) + " is not a number of its kind.");
                CHECK(refused);
                CHECK(said);
                if (!refused || !said)
                    std::fprintf(stderr, "  with \"%s\" in \"%s\"\n", text, number.label);
            }
            // Spaces around a number are no part of it.
            ui([&] { type(field(editor, number.label), "  " + good + " "); });
            CHECK(dialog.apply() == Resampling_Settings{});
            ui([&] { type(field(editor, number.label), good); });
        }
    });
}

// What the processor says of its settings fills the fields, unless a person has
// changed one and not applied it yet; what became of the last settings is shown
// either way.
ADLPLUG_TEST(resampling_editor_says_what_became_of_the_settings)
{
    const Gui_With_Look gui;
    Resampling_Dialog dialog;
    Resampling_Editor &editor = dialog.editor;

    beside_the_message_loop([&] {
        Resampling_Settings settings;
        for (const Number_Field &number : number_fields)
            number.put(settings.design);
        settings.design.method = resample::Method::refine;
        settings.design.window = resample::Window::dolph;
        settings.design.phase = resample::Phase::minimum;

        Resampling_Status status;
        status.active = true;
        status.chip_rate = 49716;
        status.host_rate = 48000;
        status.stopband_db = -120.5;
        status.multiplies = 96.0;
        status.coefficients = 393216;
        ui([&] { editor.set_state(settings, status); });
        for (const Number_Field &number : number_fields)
            CHECK(ui([&] { return field(editor, number.label).getText() == number.text; }));
        CHECK(dialog.setting() == "By hand");
        CHECK(dialog.says("Running, 49716 Hz to 48000 Hz: 96 multiplies a frame and channel, "
                          "393216 coefficients (3.0 MB), the stopband at -120.5 dB."));
        CHECK(!dialog.says("not applied yet"));
        CHECK(dialog.apply() == settings);

        // Changed by hand: the field stays as it is while the processor answers.
        ui([&] { type(field(editor, "Attenuation (dB)"), "77"); });
        CHECK(dialog.says("Changed here and not applied yet."));
        ui([&] { editor.set_state(Resampling_Settings{}, status); });
        CHECK(ui([&] { return field(editor, "Attenuation (dB)").getText() == "77"; }));
        CHECK(dialog.says("Changed here and not applied yet."));
        Resampling_Settings changed = settings;
        changed.design.attenuation_db = 77.0;
        CHECK(dialog.apply() == changed);

        // Applied: the next answer fills the fields again.
        status.active = false;
        settings = Resampling_Settings{};
        settings.own_filter = false;
        ui([&] { editor.set_state(settings, status); });
        CHECK(ui([&] { return list(editor, "Where").getText(); }) == library_line);
        CHECK(dialog.says("The library interpolates, 49716 Hz to 48000 Hz, as chosen."));
        CHECK(!dialog.says("not applied yet"));
        CHECK(dialog.apply() == settings);

        settings.own_filter = true;
        status.host_rate = 49716;
        ui([&] { editor.set_state(settings, status); });
        CHECK(dialog.says("The chip runs at the host's rate, 49716 Hz: there is nothing to resample."));

        status.host_rate = 44100;
        copy_name_to_field(status.why, String::fromUTF8("the ratio needs more coefficients — far more"));
        ui([&] { editor.set_state(settings, status); });
        CHECK(dialog.says(String::fromUTF8("Not running: the library interpolates instead, 49716 Hz to 44100 Hz. "
                                           "The design said: the ratio needs more coefficients — far more")));
    });
}

// --------------------------------------------------------------------------
// A new program

struct New_Program_Dialog {
    New_Program_Editor editor;
    std::vector<New_Program_Editor::Result> accepted;
    int cancelled = 0;

    New_Program_Dialog()
    {
        editor.on_ok = [this](const New_Program_Editor::Result &result) { accepted.push_back(result); };
        editor.on_cancel = [this] { ++cancelled; };
    }

    // The bank is two numbers with a colon between them.
    TextEditor &bank_msb() { return field(editor, "Bank"); }
    TextEditor &bank_lsb() { return field(editor, ":"); }
    TextEditor &program() { return field(editor, "Program"); }
    ComboBox &kind() { return list(editor, "Program"); }

    // From the script: whether OK hands over a program, and that one.
    bool gives(const Bank_Id &bank, unsigned program)
    {
        ui([this] {
            accepted.clear();
            button(editor, "OK").triggerClick();
        });
        return ui([&] {
            return accepted.size() == 1 && accepted.front().bank == bank && accepted.front().pgm == program;
        });
    }
};

// The box with a message that is open over everything else, if one is.
AlertWindow *message_box()
{
    return dynamic_cast<AlertWindow *>(Component::getCurrentlyModalComponent());
}

ADLPLUG_TEST(new_program_editor_hands_over_a_program)
{
    const Gui_With_Look gui;
    New_Program_Dialog dialog;

    beside_the_message_loop([&] {
        // As it opens, and with the program that the editor has it begin with.
        CHECK(dialog.gives(Bank_Id(0, 0, false), 0));
        ui([&] { dialog.editor.set_current(Bank_Id(5, 60, true), 35); });
        CHECK(ui([&] { return dialog.bank_msb().getText(); }) == "005");
        CHECK(ui([&] { return dialog.bank_lsb().getText(); }) == "060");
        CHECK(ui([&] { return dialog.program().getText(); }) == "035");
        CHECK(ui([&] { return dialog.kind().getText(); }) == "Percussive");
        CHECK(dialog.gives(Bank_Id(5, 60, true), 35));

        ui([&] {
            type(dialog.bank_msb(), "127");
            type(dialog.bank_lsb(), "0");
            type(dialog.program(), " 12 ");
            pick(dialog.kind(), "Melodic");
        });
        CHECK(dialog.gives(Bank_Id(127, 0, false), 12));
        ui([&] { type(dialog.program(), "127"); });
        CHECK(dialog.gives(Bank_Id(127, 0, false), 127));

        CHECK(ui([&] { return dialog.cancelled; }) == 0);
        ui([&] { button(dialog.editor, "Cancel").triggerClick(); });
        CHECK(ui([&] { return dialog.cancelled; }) == 1);
    });
}

// A number that is none from 0 to 127 is refused, with a box that says so, in
// any of the three fields.
ADLPLUG_TEST(new_program_editor_refuses_other_numbers)
{
    const Gui_With_Look gui;
    New_Program_Dialog dialog;

    beside_the_message_loop([&] {
        const std::array<TextEditor &(New_Program_Dialog::*)(), 3> fields {
            &New_Program_Dialog::bank_msb, &New_Program_Dialog::bank_lsb, &New_Program_Dialog::program};
        for (const auto &which : fields) {
            for (const char *text : {"", "128", "-1", "+1", "1.5", "0x10", "12a", "1 2", "4294967297"}) {
                ui([&] {
                    dialog.accepted.clear();
                    type((dialog.*which)(), text);
                    button(dialog.editor, "OK").triggerClick();
                });
                const bool refused = comes_true([] { return message_box() != nullptr; });
                CHECK(refused);
                if (!refused)
                    std::fprintf(stderr, "  with \"%s\"\n", text);
                ui([&] {
                    AlertWindow &box = NEED(message_box());
                    CHECK(box.getName() == "Invalid value");
                    CHECK(dialog.accepted.empty());
                    box.triggerButtonClick(TRANS("OK"));
                });
                CHECK(comes_true([] { return message_box() == nullptr; }));
            }
            ui([&] { type((dialog.*which)(), "7"); });
        }
        CHECK(dialog.gives(Bank_Id(7, 7, false), 7));
    });
}

// --------------------------------------------------------------------------
// The names of a program and its bank

ADLPLUG_TEST(program_name_editor_hands_over_the_names)
{
    const Gui_With_Look gui;
    Program_Name_Editor editor;
    std::vector<Program_Name_Editor::Result> accepted;
    int cancelled = 0;
    editor.on_ok = [&accepted](const Program_Name_Editor::Result &result) { accepted.push_back(result); };
    editor.on_cancel = [&cancelled] { ++cancelled; };

    // The identifier stands beside the label, and the name under that.
    const auto name_of = [&editor](const char *what) -> TextEditor & {
        return under<TextEditor>(field(editor, what));
    };

    beside_the_message_loop([&] {
        const auto gives = [&](const Bank_Id &bank, unsigned program, const String &bank_name, const String &name) {
            ui([&] {
                accepted.clear();
                button(editor, "OK").triggerClick();
            });
            return ui([&] {
                return accepted.size() == 1 && accepted.front().bank == bank && accepted.front().pgm == program &&
                       accepted.front().bank_name == bank_name && accepted.front().pgm_name == name;
            });
        };

        ui([&] { editor.set_program(Bank_Id(1, 23, false), 4, "A bank", "A program"); });
        CHECK(ui([&] { return field(editor, "Bank").getText(); }) == "001:023");
        CHECK(ui([&] { return field(editor, "Program").getText(); }) == "M004");
        CHECK(ui([&] { return field(editor, "Bank").isReadOnly() && field(editor, "Program").isReadOnly(); }));
        CHECK(gives(Bank_Id(1, 23, false), 4, "A bank", "A program"));

        const String bank_name = String::fromUTF8("音色集");
        const String name = String::fromUTF8("Flügel № 2");
        ui([&] {
            type(name_of("Bank"), bank_name);
            type(name_of("Program"), name);
        });
        CHECK(gives(Bank_Id(1, 23, false), 4, bank_name, name));
        ui([&] {
            type(name_of("Bank"), {});
            type(name_of("Program"), {});
        });
        CHECK(gives(Bank_Id(1, 23, false), 4, {}, {}));

        // Where a program has no name, the field shows the one that General MIDI
        // has for its number, or GS and XG for a program of one of their banks.
        const auto shown_when_empty = [&](const Bank_Id &bank, unsigned program) {
            return ui([&] {
                editor.set_program(bank, program, {}, {});
                return name_of("Program").getTextToShowWhenEmpty();
            });
        };
        CHECK(shown_when_empty(Bank_Id(0, 0, false), 0) == "Acoustic Grand Piano");
        CHECK(shown_when_empty(Bank_Id(0, 0, false), 0x26) == "Synth Bass 1");
        CHECK(shown_when_empty(Bank_Id(1, 0, false), 0x26) == "Synth Bass 101");
        CHECK(shown_when_empty(Bank_Id(0, 0, true), 0x26) == "Acoustic Snare");
        CHECK(shown_when_empty(Bank_Id(1, 0, true), 0x26) == "Acoustic Snare");
        CHECK(ui([&] { return field(editor, "Program").getText(); }) == "P038");

        CHECK(ui([&] { return cancelled; }) == 0);
        ui([&] { button(editor, "Cancel").triggerClick(); });
        CHECK(ui([&] { return cancelled; }) == 1);
    });
}

// --------------------------------------------------------------------------
// The pictures of the algorithms

// The algorithms in the order in which the help adds their pictures, and the
// size of a character of theirs.
#if defined(ADLPLUG_OPL3)
constexpr std::array<const char16_t *, 6> algorithms {
    Algorithms::algorithm_2fm, Algorithms::algorithm_2am, Algorithms::algorithm_4fmfm,
    Algorithms::algorithm_4amfm, Algorithms::algorithm_4fmam, Algorithms::algorithm_4amam};
constexpr int cell_size = 24;
#else
constexpr std::array<const char16_t *, 8> algorithms {
    Algorithms::algorithm_0, Algorithms::algorithm_1, Algorithms::algorithm_4, Algorithms::algorithm_5,
    Algorithms::algorithm_6, Algorithms::algorithm_7, Algorithms::algorithm_2, Algorithms::algorithm_3};
constexpr int cell_size = 18;
#endif

// The ways out of a character's cell that a line drawn by it takes.
struct Ways {
    bool left, right, up, down;
};

std::optional<Ways> ways_of(char16_t character)
{
    switch (character) {
    case u' ': return Ways{.left = false, .right = false, .up = false, .down = false};
    case u'─': return Ways{.left = true, .right = true, .up = false, .down = false};
    case u'│': return Ways{.left = false, .right = false, .up = true, .down = true};
    case u'┌': return Ways{.left = false, .right = true, .up = false, .down = true};
    case u'┐': return Ways{.left = true, .right = false, .up = false, .down = true};
    case u'└': return Ways{.left = false, .right = true, .up = true, .down = false};
    case u'┘': return Ways{.left = true, .right = false, .up = true, .down = false};
    case u'├': return Ways{.left = false, .right = true, .up = true, .down = true};
    case u'┤': return Ways{.left = true, .right = false, .up = true, .down = true};
    case u'┬': return Ways{.left = true, .right = true, .up = false, .down = true};
    case u'┴': return Ways{.left = true, .right = true, .up = true, .down = false};
    case u'┼': return Ways{.left = true, .right = true, .up = true, .down = true};
    default: return std::nullopt;  // an operator, which is a box with its number
    }
}

// A component as it paints itself, in an image of the program's own memory: a
// native image may be one of the graphics card's.
Image picture_of(Component &component)
{
    Image image(Image::ARGB, component.getWidth(), component.getHeight(), true, SoftwareImageType{});
    Graphics g(image);
    component.paintEntireComponent(g, true);
    return image;
}

// Whether a picture shows what the text of an algorithm says, character by
// character: a line leaves a cell where the character's does and nowhere else,
// and an operator is a filled box with something written in it.
void check_picture(Component &component, std::u16string_view algorithm, int cell)
{
    const Image image = picture_of(component);
    // Something is drawn in the nine pixels around a point: a line down the
    // middle of a cell can lie between two of them.
    const auto drawn = [&image](int x, int y) {
        bool any = false;
        for (int i = 0; i < 9; ++i)
            any = any || image.getPixelAt(x - 1 + i % 3, y - 1 + i / 3).getAlpha() != 0;
        return any;
    };

    int x = 0, y = 0, wrong = 0;
    for (const char16_t character : algorithm) {
        if (character == u'\n') {
            x = 0;
            y += cell;
            continue;
        }
        const Rectangle<int> at(x, y, cell, cell);
        x += cell;
        // Blanks may lie outside of what the component shows, and nothing else.
        if (!component.getLocalBounds().contains(at)) {
            wrong += character != u' ' ? 1 : 0;
            continue;
        }
        if (const std::optional<Ways> ways = ways_of(character)) {
            // Halfway from the middle of the cell to each side of it, which is
            // away from the frame around the picture.
            const int quarter = cell / 4;
            wrong += drawn(at.getX() + quarter, at.getCentreY()) != ways->left ? 1 : 0;
            wrong += drawn(at.getRight() - quarter, at.getCentreY()) != ways->right ? 1 : 0;
            wrong += drawn(at.getCentreX(), at.getY() + quarter) != ways->up ? 1 : 0;
            wrong += drawn(at.getCentreX(), at.getBottom() - quarter) != ways->down ? 1 : 0;
        }
        else {
            const Colour box(0x42, 0xa2, 0xc8);
            wrong += image.getPixelAt(at.getX() + 3, at.getCentreY()) != box ? 1 : 0;
            wrong += image.getPixelAt(at.getRight() - 4, at.getCentreY()) != box ? 1 : 0;
            const Rectangle<int> middle = at.reduced(cell / 3);
            bool written = false;
            for (int i = 0; i < middle.getWidth() * middle.getHeight(); ++i) {
                const Colour pixel = image.getPixelAt(middle.getX() + i % middle.getWidth(),
                                                      middle.getY() + i / middle.getWidth());
                written = written || pixel.getBrightness() < box.getBrightness() - 0.2f;
            }
            wrong += written ? 0 : 1;
        }
    }
    CHECK(wrong == 0);
}

// The help shows every algorithm whole, each as its text has it, and a picture
// follows the size it is given.
ADLPLUG_TEST(algorithm_help_draws_every_algorithm)
{
    const Gui_With_Look gui;
    Algorithm_Help help;
    CHECK(help.getWidth() > 0 && help.getHeight() > 0);

    const std::vector<Algorithm_Component *> pictures = children_of<Algorithm_Component>(help);
    CHECK(pictures.size() == algorithms.size());
    for (std::size_t i = 0; i < std::min(pictures.size(), algorithms.size()); ++i) {
        CHECK(help.getLocalBounds().contains(pictures[i]->getBounds()));
        check_picture(*pictures[i], algorithms[i], cell_size);
    }

    for (const char16_t *algorithm : algorithms) {
        Algorithm_Component picture(algorithm);
        // The first is the size that a picture has by itself.
        for (const int cell : {24, 40}) {
            picture.scale(cell);
            picture.setSize(cell * 10, cell * 10);
            check_picture(picture, algorithm, cell);
        }
    }

    // One with no algorithm draws nothing, its frame included.
    Algorithm_Component none(nullptr);
    none.setSize(50, 50);
    const Image image = picture_of(none);
    CHECK(image.getPixelAt(0, 0).getAlpha() == 0 && image.getPixelAt(25, 25).getAlpha() == 0);

    // The names over the pictures.
    const Image whole = picture_of(help);
    for (const Algorithm_Component *picture : pictures) {
        bool named = false;
        for (int y = picture->getY() - 24; y < picture->getY() - 4; ++y) {
            for (int x = picture->getX(); x < picture->getRight(); ++x)
                named = named || whole.getPixelAt(x, y).getAlpha() > 128;
        }
        CHECK(named);
    }
}

// --------------------------------------------------------------------------
// The dialogs as the editor opens them

// The plugin as a host has it open: its processor prepared, and its editor in a
// window. The processor reads what the editor sends, and answers it, while it is
// asked for audio, which the thread of the script does here.
class Open_Plugin {
public:
    static constexpr double rate = 48000.0;
    static constexpr int frames = 512;

    Open_Plugin()
    {
        processor_.setRateAndBufferSizeDetails(rate, frames);
        processor_.prepareToPlay(rate, frames);
        editor_.reset(processor_.createEditorAndMakeActive());
        editor_->setTopLeftPosition(60, 60);
        editor_->addToDesktop(ComponentPeer::windowHasTitleBar);
        editor_->setVisible(true);
    }
    ~Open_Plugin()
    {
        // A host tells the processor that its editor is going.
        processor_.editorBeingDeleted(editor_.get());
        editor_.reset();
        processor_.releaseResources();
    }
    Open_Plugin(const Open_Plugin &) = delete;
    Open_Plugin &operator=(const Open_Plugin &) = delete;

    // From the script: waits, as comes_true() above, with audio asked for.
    template <class Condition>
    bool comes_true(Condition condition)
    {
        return ::comes_true(condition, [this] {
            buffer_.clear();
            midi_.clear();
            processor_.processBlock(buffer_, midi_);
        });
    }

    // The rate the chip runs at, which the settings of the chip choose.
    unsigned chip_rate() const { return chip_sample_rate(processor_.parameter_block().chip_settings()); }

    // Whether a project saved now would have arpeggiation on.
    bool arpeggio() const { return processor_.parameter_block().chip_settings().arpeggio; }

    // What the editor shows, all of which is in one component.
    Main_Component &shown()
    {
        const std::vector<Main_Component *> found = children_of<Main_Component>(*editor_);
        return NEED(found.empty() ? nullptr : found.front());
    }

    // The list of programs, which stands under the name of the bank, and the two
    // buttons beside it, which have pictures and no text: one for the names, and
    // one for a menu.
    ComboBox &programs()
    {
        const std::vector<TextEditor *> found = children_of<TextEditor>(shown());
        return under<ComboBox>(NEED(found.empty() ? nullptr : found.front()));
    }
    TextButton &program_button(std::size_t index)
    {
        const std::vector<TextButton *> found = right_of<TextButton>(programs());
        return NEED(index < found.size() ? found[index] : nullptr);
    }

    // The names that the processor has for a bank and one of its programs, where
    // it has an instrument there.
    struct Names {
        String bank, program;
        bool operator==(const Names &) const = default;
    };
    std::optional<Names> names(const Bank_Id &bank, unsigned program)
    {
        const std::unique_lock<std::mutex> lock = processor_.acquire_player_nonrt();
        for (const Bank_Manager::Bank_Info &info : processor_.bank_manager().bank_infos()) {
            if (info && info.id == bank && info.used.test(program))
                return Names{.bank = name_from_field(info.bank_name),
                             .program = name_from_field(info.program_name(program))};
        }
        return std::nullopt;
    }

private:
    AdlplugAudioProcessor processor_;
    std::unique_ptr<AudioProcessorEditor> editor_;
    AudioBuffer<float> buffer_ {2, frames};
    MidiBuffer midi_;
};

// Presses a button of the editor here and now, where triggerClick() posts the
// click. A menu or a box that opens over the editor closes itself as soon as it
// finds another program in front of this one, which on a computer that nobody
// sits at may be so, and the step that opens it is the one to use it.
void press(Button &button)
{
    NEED(dynamic_cast<Button::Listener *>(button.getParentComponent())).buttonClicked(&button);
}

// An entry of the menu that is open, by the name that a screen reader is told.
AccessibilityHandler &entry(const String &text)
{
    const Component &menu = NEED(Component::getCurrentlyModalComponent());
    AccessibilityHandler *found = nullptr;
    for (Component *item : menu.getChildren()) {
        AccessibilityHandler *handler = item->getAccessibilityHandler();
        if (handler != nullptr && handler->getTitle() == text)
            found = handler;
    }
    if (found == nullptr)
        std::fprintf(stderr, "no entry of the menu reads \"%s\"\n", text.toRawUTF8());
    return NEED(found);
}

// Chooses from the menu that is open.
void choose(const String &text)
{
    CHECK(entry(text).getActions().invoke(AccessibilityActionType::press));
}

// What an open dialog of the editor holds, where that is of a kind.
template <class T>
T *in_a_dialog()
{
    const Desktop &desktop = Desktop::getInstance();
    for (int i = 0; i < desktop.getNumComponents(); ++i) {
        if (const auto *dialog = dynamic_cast<DialogWindow *>(desktop.getComponent(i))) {
            if (auto *content = dynamic_cast<T *>(dialog->getContentComponent()))
                return content;
        }
    }
    return nullptr;
}

// The names go to the processor, and come back into the list of programs.
ADLPLUG_TEST(renames_a_program_and_its_bank)
{
    const Gui gui;
    Open_Plugin plugin;

    beside_the_message_loop([&] {
        const Bank_Id bank(0, 0, false);
        const Open_Plugin::Names before = ui([&] { return plugin.names(bank, 0); }).value_or(Open_Plugin::Names{});
        // The processor tells of its banks first and of their instruments after
        // that, so the list has the program before it has its name.
        const String listed = before.program.isEmpty() ? "Acoustic Grand Piano" : before.program;
        CHECK(plugin.comes_true([&] { return plugin.programs().getText() == "M000 " + listed; }));

        const Program_Name_Editor &editor = ui([&]() -> Program_Name_Editor & {
            press(plugin.program_button(0));
            return NEED(in_a_dialog<Program_Name_Editor>());
        });
        const auto name_of = [&editor](const char *what) -> TextEditor & {
            return under<TextEditor>(field(editor, what));
        };
        CHECK(ui([&] { return field(editor, "Bank").getText(); }) == "000:000");
        CHECK(ui([&] { return field(editor, "Program").getText(); }) == "M000");
        CHECK(ui([&] { return name_of("Bank").getText(); }) == before.bank);
        CHECK(ui([&] { return name_of("Program").getText(); }) == before.program);

        // Pressed again, the button leaves the dialog that is open as it is.
        ui([&] {
            press(plugin.program_button(0));
            CHECK(in_a_dialog<Program_Name_Editor>() == &editor);
        });

        const Open_Plugin::Names after {.bank = String::fromUTF8("音色集"), .program = String::fromUTF8("Flügel № 2")};
        ui([&] {
            type(name_of("Bank"), after.bank);
            type(name_of("Program"), after.program);
            button(editor, "OK").triggerClick();
        });
        CHECK(plugin.comes_true([] { return in_a_dialog<Program_Name_Editor>() == nullptr; }));
        CHECK(plugin.comes_true([&] { return plugin.names(bank, 0) == after; }));
        CHECK(plugin.comes_true([&] { return plugin.programs().getText() == "M000 " + after.program; }));

        // Cancelled, it leaves the names as they are.
        ui([&] {
            press(plugin.program_button(0));
            const Program_Name_Editor &again = NEED(in_a_dialog<Program_Name_Editor>());
            type(under<TextEditor>(field(again, "Program")), "Another");
            button(again, "Cancel").triggerClick();
        });
        CHECK(plugin.comes_true([] { return in_a_dialog<Program_Name_Editor>() == nullptr; }));
        CHECK(ui([&] { return plugin.names(bank, 0); }) == after);
    });
}

// A program that is added goes to the processor, in a bank that was not there,
// and the editor lists the bank with it.
ADLPLUG_TEST(adds_a_program)
{
    const Gui gui;
    Open_Plugin plugin;

    beside_the_message_loop([&] {
        const Bank_Id bank(9, 8, false);
        CHECK(plugin.comes_true([&] { return plugin.programs().getText().startsWith("M000 "); }));
        CHECK(!ui([&] { return plugin.names(bank, 17); }).has_value());

        const auto open = [&plugin]() -> New_Program_Editor & {
            ui([&] {
                press(plugin.program_button(1));
                choose("Add program");
            });
            CHECK(plugin.comes_true([] { return in_a_dialog<New_Program_Editor>() != nullptr; }));
            return ui([]() -> New_Program_Editor & { return NEED(in_a_dialog<New_Program_Editor>()); });
        };
        const auto fill_in = [&](const New_Program_Editor &editor, const char *then) {
            // It begins with the program that is selected.
            CHECK(ui([&] { return field(editor, "Program").getText(); }) == "000");
            CHECK(ui([&] { return list(editor, "Program").getText(); }) == "Melodic");
            ui([&] {
                type(field(editor, "Bank"), "9");
                type(field(editor, ":"), "8");
                type(field(editor, "Program"), "17");
                button(editor, then).triggerClick();
            });
            CHECK(plugin.comes_true([] { return in_a_dialog<New_Program_Editor>() == nullptr; }));
        };

        fill_in(open(), "Cancel");
        CHECK(!ui([&] { return plugin.names(bank, 17); }).has_value());
        fill_in(open(), "OK");
        CHECK(plugin.comes_true([&] { return plugin.names(bank, 17) == Open_Plugin::Names{}; }));
        CHECK(plugin.comes_true([&] {
            for (PopupMenu::MenuItemIterator banks(*plugin.programs().getRootMenu()); banks.next();) {
                const PopupMenu::Item &item = banks.getItem();
                if (item.text != "009:008 <Untitled bank>" || item.subMenu == nullptr)
                    continue;
                PopupMenu::MenuItemIterator programs(*item.subMenu);
                return programs.next() && programs.getItem().text == "M017 Percussive Organ" && !programs.next();
            }
            return false;
        }));
    });
}

// Arpeggiation is turned on and off in the menu of the chip. The tick beside it
// is what the processor says that its player does.
ADLPLUG_TEST(turns_arpeggiation_on_and_off)
{
    const Gui gui;
    Open_Plugin plugin;

    beside_the_message_loop([&] {
        const auto open_the_menu = [&plugin] { press(beside<ImageButton>(label(plugin.shown(), "Core"))); };
        const auto ticked = [&open_the_menu] {
            open_the_menu();
            const bool is = entry("Arpeggiation").getCurrentState().isChecked();
            PopupMenu::dismissAllActiveMenus();
            return is;
        };
        CHECK(!ui(ticked) && !ui([&] { return plugin.arpeggio(); }));
        for (const bool on : {true, false}) {
            ui([&] {
                open_the_menu();
                choose("Arpeggiation");
            });
            CHECK(plugin.comes_true([&] { return ticked() == on; }));
            CHECK(ui([&] { return plugin.arpeggio(); }) == on);
        }
    });
}

// The settings go to the processor, which has its worker design the filter and
// says what became of it; opened again, the dialog shows what the processor
// runs with.
ADLPLUG_TEST(sets_the_resampling)
{
    const Gui gui;
    Open_Plugin plugin;

    beside_the_message_loop([&] {
        const auto open = [&plugin]() -> Resampling_Editor & {
            ui([&] {
                press(beside<ImageButton>(label(plugin.shown(), "Core")));
                choose("Resampling...");
            });
            CHECK(plugin.comes_true([] { return in_a_dialog<Resampling_Editor>() != nullptr; }));
            return ui([]() -> Resampling_Editor & { return NEED(in_a_dialog<Resampling_Editor>()); });
        };
        const auto close = [&plugin](const Resampling_Editor &editor) {
            ui([&] { button(editor, "Close").triggerClick(); });
            CHECK(plugin.comes_true([] { return in_a_dialog<Resampling_Editor>() == nullptr; }));
        };
        const auto says = [](const Resampling_Editor &editor, const String &text) {
            return std::ranges::any_of(children_of<Label>(editor),
                                       [&text](const Label *l) { return l->getText().contains(text); });
        };
        // The rates that every answer names. The design that the plugin begins with
        // has a filter from the OPL3's rate to this host's, and needs more
        // coefficients than it may have for the OPN2's; "fast" has one for both.
        const String rates = String(plugin.chip_rate()) + " Hz to 48000 Hz";
        const String with_the_library = "The library interpolates, " + rates + ", as chosen.";
        const String with_a_filter = "Running, " + rates;
#if defined(ADLPLUG_OPL3)
        const String &at_first = with_a_filter;
#else
        const String at_first = "Not running: the library interpolates instead, " + rates;
#endif

        {
            const Resampling_Editor &editor = open();
            CHECK(plugin.comes_true([&] { return says(editor, at_first); }));
            ui([&] { pick(list(editor, "Where"), library_line); });
            ui([&] { pick(list(editor, "Setting"), "fast"); });
            ui([&] {
                CHECK(says(editor, "Changed here and not applied yet."));
                button(editor, "Apply").triggerClick();
            });
            CHECK(plugin.comes_true([&] { return says(editor, with_the_library); }));
            CHECK(ui([&] { return !says(editor, "Changed here and not applied yet."); }));
            close(editor);
        }
        {
            const Resampling_Editor &editor = open();
            CHECK(ui([&] { return list(editor, "Where").getText(); }) == library_line);
            CHECK(ui([&] { return list(editor, "Setting").getText(); }) == "fast");
            CHECK(ui([&] { return says(editor, with_the_library); }));
            ui([&] { pick(list(editor, "Where"), own_filter); });
            ui([&] { button(editor, "Apply").triggerClick(); });
            CHECK(plugin.comes_true([&] { return says(editor, with_a_filter); }));
            close(editor);
        }
        {
            const Resampling_Editor &editor = open();
            CHECK(ui([&] { return list(editor, "Where").getText(); }) == own_filter);
            CHECK(ui([&] { return list(editor, "Setting").getText(); }) == "fast");
            close(editor);
        }
    });
}

ADLPLUG_TEST(shows_the_algorithms)
{
    const Gui gui;
    Open_Plugin plugin;

    beside_the_message_loop([&] {
        ui([&] {
            press(button(plugin.shown(), "?"));
            Component &box = NEED(Component::getCurrentlyModalComponent());
            const std::vector<Algorithm_Help *> help = children_of<Algorithm_Help>(box);
            CHECK(help.size() == 1);
            CHECK(!help.empty() && help.front()->isShowing() &&
                  box.getLocalBounds().contains(help.front()->getBounds()));
            box.exitModalState(0);
        });
        CHECK(plugin.comes_true([] { return Component::getCurrentlyModalComponent() == nullptr; }));
    });
}

}  // namespace
