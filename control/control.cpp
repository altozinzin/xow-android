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

#include "control.h"
#include "../dongle/dongle.h"
#include "../utils/log.h"

#include <map>
#include <vector>
#include <functional>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <poll.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

#define CONTROL_MAX_COMMAND 256

namespace
{
    const char *HELP =
        "commands:\n"
        "  list\n"
        "  rumble <id|all> <left> <right> [<lt> <rt> [<ms>]]  (0-100)\n"
        "  stop <id|all>\n"
        "  led <id|all> <off|on|blink-fast|blink|blink-slow|fade-slow|"
        "fade-fast> [<brightness 0-32>]\n"
        "  pair\n";

    bool parsePower(const std::string &text, uint8_t &power)
    {
        char *end = nullptr;
        long value = std::strtol(text.c_str(), &end, 10);

        if (text.empty() || *end != '\0' || value < 0 || value > 100)
        {
            return false;
        }

        power = static_cast<uint8_t>(value);

        return true;
    }

    bool parseTarget(const std::string &text, int &target)
    {
        if (text == "all")
        {
            target = 0;

            return true;
        }

        char *end = nullptr;
        long value = std::strtol(text.c_str(), &end, 10);

        if (text.empty() || *end != '\0' || value < 1 || value > 255)
        {
            return false;
        }

        target = static_cast<int>(value);

        return true;
    }

    std::string formatMotors(const Rumble::Motors &motors)
    {
        char text[32];

        std::snprintf(text, sizeof(text), "%d,%d,%d,%d",
            motors.left, motors.right,
            motors.leftTrigger, motors.rightTrigger);

        return text;
    }
}

ControlServer::ControlServer(Dongle &dongle, uint16_t port) : dongle(dongle)
{
    socketFile = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);

    if (socketFile < 0)
    {
        Log::error("Control: error creating socket: %s", strerror(errno));

        return;
    }

    sockaddr_in address = {};

    // Only reachable from the device itself
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (
        bind(
            socketFile,
            reinterpret_cast<sockaddr*>(&address),
            sizeof(address)
        ) < 0
    ) {
        Log::error("Control: error binding port %d: %s", port, strerror(errno));
        close(socketFile);
        socketFile = -1;

        return;
    }

    if (pipe(pipes) < 0)
    {
        Log::error("Control: error creating pipes: %s", strerror(errno));
        close(socketFile);
        socketFile = -1;

        return;
    }

    thread = std::thread(&ControlServer::run, this);

    Log::info("Control interface listening on 127.0.0.1:%d (UDP)", port);
}

ControlServer::~ControlServer()
{
    if (thread.joinable())
    {
        char stop = 1;

        if (write(pipes[1], &stop, sizeof(stop)) != sizeof(stop))
        {
            Log::error("Control: error writing stop signal");
        }

        thread.join();
    }

    for (int file : { socketFile, pipes[0], pipes[1] })
    {
        if (file >= 0)
        {
            close(file);
        }
    }
}

void ControlServer::run()
{
    pollfd polls[2] = {};

    polls[0].fd = pipes[0];
    polls[0].events = POLLIN;
    polls[1].fd = socketFile;
    polls[1].events = POLLIN;

    char buffer[CONTROL_MAX_COMMAND + 1];

    while (true)
    {
        if (poll(polls, 2, -1) < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }

            Log::error("Control: poll failed: %s", strerror(errno));

            return;
        }

        if (polls[0].revents & POLLIN)
        {
            return;
        }

        if (!(polls[1].revents & POLLIN))
        {
            continue;
        }

        sockaddr_in sender = {};
        socklen_t senderSize = sizeof(sender);
        ssize_t size = recvfrom(
            socketFile,
            buffer,
            CONTROL_MAX_COMMAND,
            0,
            reinterpret_cast<sockaddr*>(&sender),
            &senderSize
        );

        if (size < 0)
        {
            continue;
        }

        buffer[size] = '\0';

        std::string reply = handleCommand(buffer);

        sendto(
            socketFile,
            reply.c_str(),
            reply.size(),
            0,
            reinterpret_cast<sockaddr*>(&sender),
            senderSize
        );
    }
}

std::string ControlServer::handleCommand(const std::string &command)
{
    std::istringstream stream(command);
    std::vector<std::string> words;
    std::string word;

    while (stream >> word)
    {
        words.push_back(word);
    }

    if (words.empty() || words[0] == "help")
    {
        return HELP;
    }

    const std::string &name = words[0];

    if (name == "list" && words.size() == 1)
    {
        std::ostringstream output;

        dongle.forEachController([&output](uint8_t, Controller &controller)
        {
            Controller::Info info = controller.getInfo();
            char product[16];

            std::snprintf(product, sizeof(product), "%04x:%04x",
                info.vendorId, info.productId);

            output << static_cast<int>(info.id)
                << " ready=" << (info.ready ? 1 : 0)
                << " product=" << product
                << " firmware=" << (info.firmware.empty() ? "?" : info.firmware)
                << " serial=" << (info.serial.empty() ? "?" : info.serial)
                << " battery=" << info.battery
                << " rumble=" << formatMotors(info.rumble)
                << "\n";
        });

        std::string text = output.str();

        return text.empty() ? "no controller\n" : text;
    }

    if (name == "pair" && words.size() == 1)
    {
        Log::info("Pairing mode enabled from the control interface");

        return dongle.setPairingStatus(true) ?
            "ok\n" :
            "error: failed to enable pairing\n";
    }

    int target = 0;

    if (words.size() < 2 || !parseTarget(words[1], target))
    {
        return "error: invalid command, try 'help'\n";
    }

    // Runs an action on the selected controllers, counts the matches
    auto apply = [this, target](std::function<bool(Controller&)> action)
    {
        int matches = 0;
        bool success = true;

        dongle.forEachController(
            [&](uint8_t id, Controller &controller)
            {
                if (target == 0 || target == id)
                {
                    matches++;
                    success = action(controller) && success;
                }
            }
        );

        if (matches == 0)
        {
            return std::string("error: no such controller\n");
        }

        return std::string(success ? "ok\n" : "error: command failed\n");
    };

    if (name == "rumble" && (words.size() == 4 || words.size() == 6 ||
        words.size() == 7))
    {
        Rumble::Motors motors = {};
        long duration = 0;

        if (
            !parsePower(words[2], motors.left) ||
            !parsePower(words[3], motors.right)
        ) {
            return "error: power must be between 0 and 100\n";
        }

        if (
            words.size() >= 6 && (
                !parsePower(words[4], motors.leftTrigger) ||
                !parsePower(words[5], motors.rightTrigger)
            )
        ) {
            return "error: power must be between 0 and 100\n";
        }

        if (words.size() == 7)
        {
            char *end = nullptr;

            duration = std::strtol(words[6].c_str(), &end, 10);

            if (*end != '\0' || duration < 0 || duration > 600000)
            {
                return "error: duration must be between 0 and 600000 ms\n";
            }
        }

        return apply([&](Controller &controller)
        {
            controller.setRumble(motors, static_cast<uint32_t>(duration));

            return true;
        });
    }

    if (name == "stop" && words.size() == 2)
    {
        return apply([](Controller &controller)
        {
            controller.setRumble({}, 0);

            return true;
        });
    }

    if (name == "led" && (words.size() == 3 || words.size() == 4))
    {
        const std::map<std::string, uint8_t> modes = {
            { "off", 0x00 },
            { "on", 0x01 },
            { "blink-fast", 0x02 },
            { "blink", 0x03 },
            { "blink-slow", 0x04 },
            { "fade-slow", 0x08 },
            { "fade-fast", 0x09 },
        };

        auto mode = modes.find(words[2]);

        if (mode == modes.end())
        {
            return "error: unknown LED mode\n";
        }

        long brightness = 0x14;

        if (words.size() == 4)
        {
            char *end = nullptr;

            brightness = std::strtol(words[3].c_str(), &end, 10);

            if (*end != '\0' || brightness < 0 || brightness > 32)
            {
                return "error: brightness must be between 0 and 32\n";
            }
        }

        uint8_t value = mode->second;

        return apply([value, brightness](Controller &controller)
        {
            return controller.setLed(value, static_cast<uint8_t>(brightness));
        });
    }

    return "error: invalid command, try 'help'\n";
}
