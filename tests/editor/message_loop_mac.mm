// SPDX-FileCopyrightText: 2026 Yuma Kakei <yumasansansan@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later
//
// This file is part of ADLplug-Next. The SPDX lines name its copyright holder
// and its license, in the machine-readable form of the REUSE specification: the
// GNU General Public License, version 3 or any later version
// (LICENSES/GPL-3.0-or-later.txt).
//
// JUCE runs the message loop of macOS with [NSApp run] and ends it with
// [NSApp stop:], which is for an application whose loop is running: one that has
// a dialog on its own to test is through before it has finished launching, and
// what asks it to stop then is lost. A test like that ran for ever. So this is
// a loop of its own that takes the events one at a time, as [NSApp run] does,
// and asks after each whether it is to end.

#include "message_loop_mac.h"
#import <AppKit/AppKit.h>

void run_message_loop_until(const std::atomic<bool> &ended)
{
    @autoreleasepool {
        [NSApp finishLaunching];
    }
    while (!ended) {
        @autoreleasepool {
            // Waits a moment for an event. Meanwhile the run loop delivers the
            // messages of JUCE, which are no events.
            NSEvent *event = [NSApp nextEventMatchingMask:NSEventMaskAny
                                                untilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]
                                                   inMode:NSDefaultRunLoopMode
                                                  dequeue:YES];
            if (event != nil)
                [NSApp sendEvent:event];
        }
    }
}
