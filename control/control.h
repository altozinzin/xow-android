/*
 * Copyright (C) 2026 xow-android contributors
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 */

#pragma once

#include <cstdint>
#include <string>
#include <thread>

class Dongle;

/*
 * Local control interface (UDP, 127.0.0.1 only)
 * One text command per datagram, the answer is sent back to the sender
 *
 *   help                                      list the commands
 *   list                                      connected controllers
 *   rumble <id|all> <left> <right> [<lt> <rt> [<ms>]]
 *                                             motor power from 0 to 100
 *   stop <id|all>                             stop the direct rumble
 *   led <id|all> <mode> [<brightness>]        off, on, blink-fast, blink,
 *                                             blink-slow, fade-slow, fade-fast
 *   pair                                      enable pairing mode
 *
 * Lets apps reach all four motors, including the impulse triggers,
 * which the operating system's vibration interface can't address
 */
class ControlServer
{
public:
    ControlServer(Dongle &dongle, uint16_t port);
    ~ControlServer();

private:
    void run();
    std::string handleCommand(const std::string &command);

    Dongle &dongle;
    int socketFile = -1;
    int pipes[2] = { -1, -1 };
    std::thread thread;
};
