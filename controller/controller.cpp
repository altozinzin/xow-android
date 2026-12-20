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

#include "controller.h"
#include "../utils/log.h"
#include "../utils/config.h"

#include <cstdio>
#include <linux/input.h>

// Configuration for the compatibility mode
#define COMPATIBILITY_NAME "Microsoft X-Box 360 pad"
#define COMPATIBILITY_PID 0x028e
#define COMPATIBILITY_VERSION 0x0104

// Accessories use IDs greater than zero
#define DEVICE_ID_CONTROLLER 0
#define DEVICE_NAME "Xbox One Wireless Controller"

// Fixed version of the virtual device
// Android picks the key layout "Vendor_045e_Product_XXXX_Version_0778.kl"
// shipped with xow, so every control is mapped the same way on all systems
#define DEVICE_VERSION 0x0778

#define INPUT_STICK_FUZZ 255
#define INPUT_STICK_FLAT 4095
#define INPUT_TRIGGER_FUZZ 3
#define INPUT_TRIGGER_FLAT 63

// Trigger travel (out of 1023) for the digital trigger buttons
#define TRIGGER_PRESS 256
#define TRIGGER_RELEASE 154

// Continuous rumble: longest duration, repeated (about 10 minutes)
// The rumble engine refreshes it long before it runs out
#define RUMBLE_DURATION 0xff
#define RUMBLE_REPEAT 0xeb

#define LED_DEFAULT_BRIGHTNESS 0x14
#define LED_MAX_BRIGHTNESS 0x20

namespace
{
    Rumble::Settings loadRumbleSettings()
    {
        Rumble::Settings settings;

        settings.gainPercent = Config::getInt(CFG_RUMBLE_GAIN, 100, 0, 400);
        settings.smoothing = Config::getBool(CFG_RUMBLE_SMOOTHING, true);
        settings.triggerPercent = Config::getInt(CFG_TRIGGER_RUMBLE, 0, 0, 100);

        return settings;
    }

    std::string formatVersion(uint16_t major, uint16_t minor,
        uint16_t build, uint16_t revision)
    {
        char text[32];

        std::snprintf(text, sizeof(text), "%u.%u.%u.%u",
            major, minor, build, revision);

        return text;
    }
}

Controller::Controller(
    uint8_t id,
    SendPacket sendPacket
) : GipDevice(sendPacket),
    id(id),
    rumble(
        std::bind(&Controller::sendRumble, this, std::placeholders::_1),
        loadRumbleSettings()
    ),
    inputDevice(rumble),
    triggerButtons(Config::getBool(CFG_TRIGGER_BUTTONS, true))
{
    info.id = id;
    info.battery = "unknown";

    inputDevice.setPlayOnUpload(Config::getBool(
        CFG_RUMBLE_PLAY_ON_UPLOAD,
        RUMBLE_PLAY_ON_UPLOAD_DEFAULT
    ));
}

Controller::~Controller()
{
    rumble.stop();

    if (!setPowerMode(DEVICE_ID_CONTROLLER, POWER_OFF))
    {
        Log::error("Failed to turn off controller");
    }
}

Controller::Info Controller::getInfo()
{
    std::lock_guard<std::mutex> lock(infoMutex);

    Info copy = info;

    copy.rumble = rumble.getCurrent();

    return copy;
}

void Controller::setRumble(Rumble::Motors motors, uint32_t durationMs)
{
    rumble.setDirect(motors, durationMs);
}

bool Controller::setLed(uint8_t mode, uint8_t brightness)
{
    LedModeData ledMode = {};

    ledMode.mode = mode;
    ledMode.brightness = brightness > LED_MAX_BRIGHTNESS ?
        LED_MAX_BRIGHTNESS :
        brightness;

    return setLedMode(ledMode);
}

void Controller::deviceAnnounced(uint8_t id, const AnnounceData *announce)
{
    Log::info(
        "Controller '%d' announced, product id: %04x",
        this->id,
        announce->productId
    );
    Log::info(
        "Firmware version: %d.%d.%d.%d",
        announce->firmwareVersion.major,
        announce->firmwareVersion.minor,
        announce->firmwareVersion.build,
        announce->firmwareVersion.revision
    );
    Log::debug(
        "Hardware version: %d.%d.%d.%d",
        announce->hardwareVersion.major,
        announce->hardwareVersion.minor,
        announce->hardwareVersion.build,
        announce->hardwareVersion.revision
    );

    // Some controllers announce themselves again, the device already exists
    if (inputDevice.isCreated())
    {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(infoMutex);

        info.vendorId = announce->vendorId;
        info.productId = announce->productId;
        info.firmware = formatVersion(
            announce->firmwareVersion.major,
            announce->firmwareVersion.minor,
            announce->firmwareVersion.build,
            announce->firmwareVersion.revision
        );
    }

    try
    {
        initInput(announce);
    }

    catch (const InputException &exception)
    {
        Log::error("Controller '%d': %s", this->id, exception.what());
    }
}

void Controller::statusReceived(uint8_t id, const StatusData *status)
{
    const std::string levels[] = { "empty", "low", "medium", "full" };
    const std::string types[] = { "charging", "alkaline", "nimh", "unknown" };

    uint8_t type = status->batteryType;
    uint8_t level = status->batteryLevel;

    if (type == batteryType && level == batteryLevel)
    {
        return;
    }

    std::string text = type == BATT_TYPE_CHARGING ?
        "charging" :
        levels[level] + " (" + types[type] + ")";

    Log::info("Controller '%d' battery: %s", this->id, text.c_str());

    std::lock_guard<std::mutex> lock(infoMutex);

    info.battery = text;
    batteryType = type;
    batteryLevel = level;
}

void Controller::guideButtonPressed(const GuideButtonData *button)
{
    if (!inputDevice.isCreated())
    {
        return;
    }

    inputDevice.setKey(BTN_MODE, button->pressed);
    inputDevice.report();
}

void Controller::serialNumberReceived(const SerialData *serial)
{
    std::string number(
        serial->serialNumber,
        sizeof(serial->serialNumber)
    );

    // Drop the padding
    number = number.c_str();

    Log::info("Controller '%d' serial number: %s", id, number.c_str());

    std::lock_guard<std::mutex> lock(infoMutex);

    info.serial = number;
}

void Controller::updateTriggerButton(
    uint16_t key,
    uint16_t value,
    bool &pressed
) {
    // Hysteresis avoids flickering around the threshold
    bool now = pressed ? value >= TRIGGER_RELEASE : value >= TRIGGER_PRESS;

    if (now != pressed)
    {
        pressed = now;
        inputDevice.setKey(key, pressed);
    }
}

void Controller::inputReceived(const InputData *input)
{
    // Input can arrive before the device exists or after its creation failed
    if (!inputDevice.isCreated())
    {
        return;
    }

    inputDevice.setKey(BTN_START, input->buttons.start);
    inputDevice.setKey(BTN_SELECT, input->buttons.select);
    inputDevice.setKey(BTN_A, input->buttons.a);
    inputDevice.setKey(BTN_B, input->buttons.b);
    inputDevice.setKey(BTN_X, input->buttons.x);
    inputDevice.setKey(BTN_Y, input->buttons.y);
    inputDevice.setKey(BTN_TL, input->buttons.bumperLeft);
    inputDevice.setKey(BTN_TR, input->buttons.bumperRight);
    inputDevice.setKey(BTN_THUMBL, input->buttons.stickLeft);
    inputDevice.setKey(BTN_THUMBR, input->buttons.stickRight);
    inputDevice.setAxis(ABS_X, input->stickLeftX);
    inputDevice.setAxis(ABS_RX, input->stickRightX);
    inputDevice.setAxis(ABS_Y, ~input->stickLeftY);
    inputDevice.setAxis(ABS_RY, ~input->stickRightY);
    inputDevice.setAxis(ABS_Z, input->triggerLeft);
    inputDevice.setAxis(ABS_RZ, input->triggerRight);
    inputDevice.setAxis(
        ABS_HAT0X,
        input->buttons.dpadRight - input->buttons.dpadLeft
    );
    inputDevice.setAxis(
        ABS_HAT0Y,
        input->buttons.dpadDown - input->buttons.dpadUp
    );

    if (triggerButtons)
    {
        updateTriggerButton(BTN_TL2, input->triggerLeft, leftTriggerPressed);
        updateTriggerButton(BTN_TR2, input->triggerRight, rightTriggerPressed);
    }

    inputDevice.report();
}

void Controller::initInput(const AnnounceData *announce)
{
    LedModeData ledMode = {};

    // Dim the LED a little bit, like the original driver
    // Brightness ranges from 0x00 to 0x20
    ledMode.mode = LED_ON;
    ledMode.brightness = Config::getInt(
        CFG_LED_BRIGHTNESS,
        LED_DEFAULT_BRIGHTNESS,
        0,
        LED_MAX_BRIGHTNESS
    );

    if (!setPowerMode(DEVICE_ID_CONTROLLER, POWER_ON))
    {
        Log::error("Failed to set initial power mode");

        return;
    }

    if (!setLedMode(ledMode))
    {
        Log::error("Failed to set initial LED mode");

        return;
    }

    if (!requestSerialNumber())
    {
        Log::error("Failed to request serial number");

        return;
    }

    InputDevice::AxisConfig stickConfig = {};

    // 16 bits (signed) for the sticks
    stickConfig.minimum = -32768;
    stickConfig.maximum = 32767;
    stickConfig.fuzz = INPUT_STICK_FUZZ;
    stickConfig.flat = INPUT_STICK_FLAT;

    InputDevice::AxisConfig triggerConfig = {};

    // 10 bits (unsigned) for the triggers
    triggerConfig.minimum = 0;
    triggerConfig.maximum = 1023;
    triggerConfig.fuzz = INPUT_TRIGGER_FUZZ;
    triggerConfig.flat = INPUT_TRIGGER_FLAT;

    InputDevice::AxisConfig dpadConfig = {};

    // 1 bit for the DPAD buttons
    dpadConfig.minimum = -1;
    dpadConfig.maximum = 1;

    inputDevice.addKey(BTN_MODE);
    inputDevice.addKey(BTN_START);
    inputDevice.addKey(BTN_SELECT);
    inputDevice.addKey(BTN_A);
    inputDevice.addKey(BTN_B);
    inputDevice.addKey(BTN_X);
    inputDevice.addKey(BTN_Y);
    inputDevice.addKey(BTN_TL);
    inputDevice.addKey(BTN_TR);
    inputDevice.addKey(BTN_THUMBL);
    inputDevice.addKey(BTN_THUMBR);

    if (triggerButtons)
    {
        inputDevice.addKey(BTN_TL2);
        inputDevice.addKey(BTN_TR2);
    }

    inputDevice.addAxis(ABS_X, stickConfig);
    inputDevice.addAxis(ABS_RX, stickConfig);
    inputDevice.addAxis(ABS_Y, stickConfig);
    inputDevice.addAxis(ABS_RY, stickConfig);
    inputDevice.addAxis(ABS_Z, triggerConfig);
    inputDevice.addAxis(ABS_RZ, triggerConfig);
    inputDevice.addAxis(ABS_HAT0X, dpadConfig);
    inputDevice.addAxis(ABS_HAT0Y, dpadConfig);
    inputDevice.addFeedback(FF_RUMBLE);
    inputDevice.addFeedback(FF_GAIN);

    InputDevice::DeviceConfig deviceConfig = {};

    deviceConfig.vendorId = announce->vendorId;
    deviceConfig.physicalPath = "xow/" + std::to_string(id);

    if (Config::getBool(CFG_COMPATIBILITY, false))
    {
        // Certain games compare the gamepad's name with a hardcoded value
        // Pretending to be an Xbox 360 controller fixes these problems
        deviceConfig.productId = COMPATIBILITY_PID;
        deviceConfig.version = COMPATIBILITY_VERSION;

        inputDevice.create(COMPATIBILITY_NAME, deviceConfig);
    }

    else
    {
        deviceConfig.productId = announce->productId;
        deviceConfig.version = DEVICE_VERSION;

        inputDevice.create(DEVICE_NAME, deviceConfig);
    }

    {
        std::lock_guard<std::mutex> lock(infoMutex);

        info.ready = true;
    }

    rumble.start();
}

bool Controller::sendRumble(const Rumble::Motors &motors)
{
    RumbleData data = {};

    data.setRight = true;
    data.setLeft = true;
    data.setRightTrigger = true;
    data.setLeftTrigger = true;
    data.left = motors.left;
    data.right = motors.right;
    data.leftTrigger = motors.leftTrigger;
    data.rightTrigger = motors.rightTrigger;

    if (!motors.isOff())
    {
        data.duration = RUMBLE_DURATION;
        data.repeat = RUMBLE_REPEAT;
    }

    Log::debug(
        "Controller '%d' rumble: left %d, right %d, triggers %d/%d",
        id,
        motors.left,
        motors.right,
        motors.leftTrigger,
        motors.rightTrigger
    );

    return performRumble(data);
}
