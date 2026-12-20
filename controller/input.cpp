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

#include "input.h"
#include "../utils/log.h"

#include <cerrno>
#include <cstring>
#include <unistd.h>
#include <fcntl.h>

InputDevice::InputDevice(
    FeedbackListener &listener
) : listener(listener)
{
    file = open("/dev/uinput", O_RDWR | O_NONBLOCK);

    if (file < 0)
    {
        throw InputException("Error opening device");
    }
}

InputDevice::~InputDevice()
{
    // Wait for event thread to shut down
    if (eventThread.joinable())
    {
        eventReader.interrupt();
        eventThread.join();
    }

    /*
     * Removing a device makes the kernel erase the force feedback effects
     * programs still own. Before Linux 4.15 ("Input: uinput - avoid FF flush
     * when destroying device") each erase is a request to this program that
     * can't be answered during the removal: UI_DEV_DESTROY never returns, and
     * on some boxes (Allwinner H313, Linux 4.9) the whole system freezes.
     * With play-on-upload (default on Android) no effect is ever owned, so
     * the removal has nothing to erase.
     */
    if (created && ioctl(file, UI_DEV_DESTROY) < 0)
    {
        Log::error("Error destroying device: %s", strerror(errno));
    }

    if (close(file) < 0)
    {
        Log::error("Error closing device: %s", strerror(errno));
    }
}

void InputDevice::addKey(uint16_t code)
{
    if (
        ioctl(file, UI_SET_EVBIT, EV_KEY) < 0 ||
        ioctl(file, UI_SET_KEYBIT, code) < 0
    ) {
        throw InputException("Error adding key code");
    }
}

void InputDevice::addAxis(uint16_t code, AxisConfig config)
{
    if (
        ioctl(file, UI_SET_EVBIT, EV_ABS) < 0 ||
        ioctl(file, UI_SET_ABSBIT, code) < 0
    ) {
        throw InputException("Error adding axis code");
    }

    uinput_abs_setup setup = {};

    setup.code = code;
    setup.absinfo.minimum = config.minimum;
    setup.absinfo.maximum = config.maximum;
    setup.absinfo.fuzz = config.fuzz;
    setup.absinfo.flat = config.flat;

    if (ioctl(file, UI_ABS_SETUP, &setup) < 0)
    {
        throw InputException("Error setting up axis");
    }
}

void InputDevice::addFeedback(uint16_t code)
{
    if (
        ioctl(file, UI_SET_EVBIT, EV_FF) < 0 ||
        ioctl(file, UI_SET_FFBIT, code) < 0
    ) {
        throw InputException("Error adding feedback code");
    }
}

void InputDevice::create(std::string name, DeviceConfig config)
{
    uinput_setup setup = {};

    setup.id.bustype = BUS_USB;
    setup.id.vendor = config.vendorId;
    setup.id.product = config.productId;
    setup.id.version = config.version;
    setup.ff_effects_max = INPUT_MAX_FF_EFFECTS;

    // Keep the terminating null character
    name.copy(setup.name, sizeof(setup.name) - 1);

    // The physical path lets programs tell controllers apart
    if (
        !config.physicalPath.empty() &&
        ioctl(file, UI_SET_PHYS, config.physicalPath.c_str()) < 0
    ) {
        Log::error("Error setting physical path: %s", strerror(errno));
    }

    if (
        ioctl(file, UI_DEV_SETUP, &setup) < 0 ||
        ioctl(file, UI_DEV_CREATE) < 0
    ) {
        throw InputException("Error creating device");
    }

    created = true;

    eventReader.prepare(file);
    eventThread = std::thread(&InputDevice::readEvents, this);
}

void InputDevice::readEvents()
{
    input_event event = {};

    while (eventReader.read(&event, sizeof(event)))
    {
        handleEvent(event);
    }
}

void InputDevice::emitCode(
    uint16_t type,
    uint16_t code,
    int32_t value
) {
    input_event event = {};

    event.type = type;
    event.code = code;
    event.value = value;

    if (write(file, &event, sizeof(event)) != sizeof(event))
    {
        throw InputException("Error emitting key");
    }
}

/*
 * 32-bit programs on a 64-bit kernel (like Android with a 32-bit userland):
 * struct ff_effect holds a pointer, so struct uinput_ff_upload is 96 bytes
 * here and 104 bytes in the kernel, and the ioctl numbers differ.
 * Kernels before Linux 5.2 don't translate these numbers (fixed upstream by
 * "Input: uinput - add compat ioctl number translation for UI_*_FF_UPLOAD"),
 * so the upload fails with EINVAL and the program that asked for the effect
 * stays blocked for 30 seconds (Android's whole input stack on this kind of box).
 * Their handler does read the 32-bit layout for 32-bit callers, so passing
 * the 64-bit numbers with our own structure works.
 */
#define UI_BEGIN_FF_UPLOAD_64 _IOC(_IOC_READ | _IOC_WRITE, UINPUT_IOCTL_BASE, 200, 104)
#define UI_END_FF_UPLOAD_64 _IOC(_IOC_WRITE, UINPUT_IOCTL_BASE, 201, 104)

namespace
{
    // Set once the translated numbers turned out to be needed
    bool useUpload64 = false;

    int uploadIoctl(int file, unsigned long native, unsigned long wide,
        uinput_ff_upload *upload)
    {
        if (!useUpload64)
        {
            int result = ioctl(file, native, upload);

            if (result >= 0 || errno != EINVAL || sizeof(void*) != 4)
            {
                return result;
            }
        }

        int result = ioctl(file, wide, upload);

        if (result >= 0 && !useUpload64)
        {
            Log::info("Using 64-bit kernel numbers for force feedback uploads");
            useUpload64 = true;
        }

        return result;
    }
}

void InputDevice::handleFeedbackUpload(uint32_t id)
{
    uinput_ff_upload upload = {};

    upload.request_id = id;

    if (
        uploadIoctl(
            file,
            UI_BEGIN_FF_UPLOAD,
            UI_BEGIN_FF_UPLOAD_64,
            &upload
        ) < 0
    ) {
        Log::error(
            "Error beginning feedback upload: %s",
            strerror(errno)
        );

        // Answer anyway, so the requesting program isn't left waiting
        upload = {};
        upload.request_id = id;
        upload.retval = -EINVAL;
        uploadIoctl(file, UI_END_FF_UPLOAD, UI_END_FF_UPLOAD_64, &upload);

        return;
    }

    // The kernel has already assigned a valid ID to the effect
    listener.effectUploaded(upload.effect);
    upload.retval = 0;

    if (playOnUpload)
    {
        // A length of zero means forever: never start what can't be stopped
        if (upload.effect.replay.length > 0)
        {
            listener.effectPlayed(upload.effect.id, 1);
        }

        // The upload fails for the program, which keeps no effect
        upload.retval = -ENOSPC;
    }

    if (
        uploadIoctl(
            file,
            UI_END_FF_UPLOAD,
            UI_END_FF_UPLOAD_64,
            &upload
        ) < 0
    ) {
        Log::error(
            "Error ending feedback upload: %s",
            strerror(errno)
        );
    }
}

void InputDevice::handleFeedbackErase(uint32_t id)
{
    uinput_ff_erase erase = {};

    erase.request_id = id;

    if (ioctl(file, UI_BEGIN_FF_ERASE, &erase) < 0)
    {
        Log::error(
            "Error beginning feedback erase: %s",
            strerror(errno)
        );

        return;
    }

    listener.effectErased(static_cast<int16_t>(erase.effect_id));
    erase.retval = 0;

    if (ioctl(file, UI_END_FF_ERASE, &erase) < 0)
    {
        Log::error(
            "Error ending feedback erase: %s",
            strerror(errno)
        );
    }
}

void InputDevice::handleEvent(input_event event)
{
    if (event.type == EV_UINPUT)
    {
        if (event.code == UI_FF_UPLOAD)
        {
            handleFeedbackUpload(event.value);
        }

        else if (event.code == UI_FF_ERASE)
        {
            handleFeedbackErase(event.value);
        }
    }

    else if (event.type == EV_FF)
    {
        if (event.code == FF_GAIN)
        {
            // Gain varies between 0 and 0xffff
            listener.gainChanged(static_cast<uint16_t>(event.value));
        }

        // Effect IDs are smaller than the maximum number of effects
        // A value of zero stops the effect, others give the play count
        else if (event.code < INPUT_MAX_FF_EFFECTS)
        {
            listener.effectPlayed(
                static_cast<int16_t>(event.code),
                event.value
            );
        }
    }
}

InputException::InputException(
    std::string message
) : std::runtime_error(message + ": " + strerror(errno)) {}
