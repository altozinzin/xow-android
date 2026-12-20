/*
 * Copyright (C) 2019 Medusalix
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

#include "gip.h"
#include "input.h"
#include "rumble.h"

#include <mutex>
#include <string>

/*
 * Forwards gamepad events to virtual input device
 * Passes force feedback effects to gamepad
 */
class Controller : public GipDevice
{
public:
    // Snapshot for the control interface
    struct Info
    {
        uint8_t id;
        bool ready;
        uint16_t vendorId, productId;
        std::string firmware;
        std::string serial;
        std::string battery;
        Rumble::Motors rumble;
    };

    Controller(uint8_t id, SendPacket sendPacket);
    ~Controller();

    Info getInfo();

    /* Direct control of the four motors (power from 0 to 100) */
    void setRumble(Rumble::Motors motors, uint32_t durationMs);

    /* LED mode (see LedMode) and brightness (0 to 32) */
    bool setLed(uint8_t mode, uint8_t brightness);

private:
    /* GIP events */
    void deviceAnnounced(uint8_t id, const AnnounceData *announce) override;
    void statusReceived(uint8_t id, const StatusData *status) override;
    void guideButtonPressed(const GuideButtonData *button) override;
    void serialNumberReceived(const SerialData *serial) override;
    void inputReceived(const InputData *input) override;

    /* Device initialization */
    void initInput(const AnnounceData *announce);

    /* Analog triggers reported as buttons too */
    void updateTriggerButton(uint16_t key, uint16_t value, bool &pressed);

    /* Rumble output */
    bool sendRumble(const Rumble::Motors &motors);

    const uint8_t id;

    // Declared before the input device: the device's event thread
    // feeds the rumble engine, so the device must go away first
    Rumble rumble;
    InputDevice inputDevice;

    bool triggerButtons;
    bool leftTriggerPressed = false;
    bool rightTriggerPressed = false;

    std::mutex infoMutex;
    Info info = {};
    uint8_t batteryLevel = 0xff;
    uint8_t batteryType = 0xff;
};
