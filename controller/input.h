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

#include "../utils/reader.h"

#include <array>
#include <bitset>
#include <cstdint>
#include <thread>
#include <string>
#include <stdexcept>
#include <linux/uinput.h>

// Number of force feedback effects a program can upload at the same time
#define INPUT_MAX_FF_EFFECTS 16

/*
 * Receives force feedback requests from the operating system
 * Called from the input device's event thread
 */
class FeedbackListener
{
public:
    virtual ~FeedbackListener() = default;

    virtual void effectUploaded(const ff_effect &effect) = 0;
    virtual void effectErased(int16_t id) = 0;
    virtual void effectPlayed(int16_t id, int32_t count) = 0;
    virtual void gainChanged(uint16_t gain) = 0;
};

/*
 * User mode input device (uinput)
 * Forwards force feedback requests to a listener
 */
class InputDevice
{
public:
    struct AxisConfig
    {
        int32_t minimum, maximum;
        int32_t fuzz, flat;
    };

    struct DeviceConfig
    {
        uint16_t vendorId, productId;
        uint16_t version;
        std::string physicalPath;
    };

    InputDevice(FeedbackListener &listener);
    virtual ~InputDevice();

    void addKey(uint16_t code);
    void addAxis(uint16_t code, AxisConfig config);
    void addFeedback(uint16_t code);
    void create(std::string name, DeviceConfig config);

    inline bool isCreated() const
    {
        return created;
    }

    /*
     * Plays every effect as soon as it is uploaded and refuses to keep it,
     * so programs never own an effect on the device. Matches how Android
     * vibrates input devices (upload, then play at once, for each step) and
     * avoids a kernel hang on removal (see the destructor).
     */
    inline void setPlayOnUpload(bool enabled)
    {
        playOnUpload = enabled;
    }

    /*
     * Only changes are passed on: the controller repeats its whole state
     * in every packet and some kernels don't drop repeated values
     */
    inline void setKey(uint16_t key, bool pressed)
    {
        if (key >= KEY_CNT || keyStates[key] == pressed)
        {
            return;
        }

        keyStates[key] = pressed;
        emitCode(EV_KEY, key, pressed);
        changed = true;
    }

    inline void setAxis(uint16_t abs, int32_t value)
    {
        if (abs >= ABS_CNT || (axisKnown[abs] && axisValues[abs] == value))
        {
            return;
        }

        axisKnown[abs] = true;
        axisValues[abs] = value;
        emitCode(EV_ABS, abs, value);
        changed = true;
    }

    inline void report()
    {
        if (!changed)
        {
            return;
        }

        emitCode(EV_SYN, SYN_REPORT, 0);
        changed = false;
    }

private:
    void readEvents();
    void emitCode(
        uint16_t type,
        uint16_t code,
        int32_t value
    );

    void handleFeedbackUpload(uint32_t id);
    void handleFeedbackErase(uint32_t id);
    void handleEvent(input_event event);

    int file;
    bool created = false;
    bool playOnUpload = false;

    // Last reported state
    std::bitset<KEY_CNT> keyStates;
    std::bitset<ABS_CNT> axisKnown;
    std::array<int32_t, ABS_CNT> axisValues = {};
    bool changed = false;
    InterruptibleReader eventReader;
    std::thread eventThread;

    FeedbackListener &listener;
};

class InputException : public std::runtime_error
{
public:
    InputException(std::string message);
};
