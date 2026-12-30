// SPDX-FileCopyrightText: 2026 Yuma Kakei <yumasansansan@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// This file is part of ADLplug-Next. The SPDX lines name its copyright holder
// and its license, in the machine-readable form of the REUSE specification: the
// GNU General Public License, version 3 or any later version
// (LICENSES/GPL-3.0-or-later.txt).
//
// The message loop of the editor's tests on macOS.

#pragma once
#include <atomic>

// Runs the message loop of the main thread, which calls it, until `ended` is so.
void run_message_loop_until(const std::atomic<bool> &ended);
