// SPDX-FileCopyrightText: 2026 Yuma Kakei <yumasansansan@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// This file is part of ADLplug-Next. The SPDX lines name its copyright holder
// and its license, in the machine-readable form of the REUSE specification: the
// GNU General Public License, version 3 or any later version
// (LICENSES/GPL-3.0-or-later.txt).
//
// The settings file, which all instances of a plugin share and the editor saves
// when it opens (sources/configuration.h): where it is, that what is saved in it
// is read again, and what becomes of one of an older version. These are tests
// for Linux, where a test can have the file in a directory of its own. On the
// other systems it is among the files of the person who runs the tests.

#include "../unit/test.h"
#include "JuceHeader.h"
#include "configuration.h"
#include <cstdlib>

namespace {

// Says where the settings are, in the environment. A program of tests runs one
// test, and here that is the only thread, so nothing reads the environment
// meanwhile.
void set_config_home(const String &path)
{
    // NOLINTNEXTLINE(concurrency-mt-unsafe)
    CHECK(::setenv("XDG_CONFIG_HOME", path.toRawUTF8(), 1) == 0);
}

// The settings file in the directory where a user's settings are.
File settings_in(const File &directory)
{
    return directory.getChildFile("yumakakei/" JucePlugin_Name ".conf");
}

// A directory for the settings of a test, which goes with it.
class Settings_Directory {
public:
    Settings_Directory()
    {
        CHECK(directory_.createDirectory().wasOk());
        set_config_home(directory_.getFullPathName());
    }
    ~Settings_Directory() { directory_.deleteRecursively(); }
    Settings_Directory(const Settings_Directory &) = delete;
    Settings_Directory &operator=(const Settings_Directory &) = delete;

    [[nodiscard]] File settings() const { return settings_in(directory_); }

private:
    const File directory_ = File::createTempFile({});
};

String last_directory(const Configuration &conf)
{
    return String::fromUTF8(conf.get_string("paths", "last-instrument-directory", ""));
}

}  // namespace

// Under the directory that XDG_CONFIG_HOME names, or under ~/.config where it
// names none, or a path that is not absolute.
ADLPLUG_TEST(settings_are_where_linux_keeps_them)
{
    set_config_home("/somewhere/else");
    CHECK(Configuration::user_file_path() == settings_in(File("/somewhere/else")));
    set_config_home("somewhere/else");
    CHECK(Configuration::user_file_path() == settings_in(File("~/.config")));
    set_config_home("");
    CHECK(Configuration::user_file_path() == settings_in(File("~/.config")));
}

ADLPLUG_TEST(settings_are_saved_and_read_again)
{
    const Settings_Directory directory;
    Configuration saved;
    saved.load_default();
    saved.set_string("paths", "last-instrument-directory", "/the/banks");
    CHECK(saved.save_default());
    CHECK(directory.settings().existsAsFile());

    Configuration read;
    read.load_default();
    CHECK(last_directory(read) == "/the/banks");
}

// They are kept under another name, with the version in it, and the plugin
// starts from the default ones.
ADLPLUG_TEST(settings_of_an_older_version_are_put_aside)
{
    const Settings_Directory directory;
    const File file = directory.settings();
    const String older = "configuration-version = 0\n[paths]\nlast-instrument-directory = /the/banks\n";
    CHECK(file.create().wasOk());
    CHECK(file.replaceWithText(older, false, false, "\n"));

    Configuration read;
    read.load_default();
    CHECK(last_directory(read) != "/the/banks");
    CHECK(file.withFileExtension("conf.bak0").loadFileAsString() == older);
    CHECK(file.existsAsFile());
    CHECK(!file.loadFileAsString().contains("/the/banks"));
}
