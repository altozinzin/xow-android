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

#include <string>
#include <cstdint>

// Default location of the optional configuration file
#ifndef CONFIG_FILE
#define CONFIG_FILE "/etc/xow.conf"
#endif

// Default of XOW_RUMBLE_PLAY_ON_UPLOAD (the Android build turns it on)
#ifndef RUMBLE_PLAY_ON_UPLOAD_DEFAULT
#define RUMBLE_PLAY_ON_UPLOAD_DEFAULT false
#endif

/*
 * Runtime settings
 * Every value can be set in the configuration file ("KEY=value" lines)
 * An environment variable with the same name takes precedence
 * The file path itself can be changed with XOW_CONFIG
 */
namespace Config
{
    void load();

    std::string getString(const std::string &key, const std::string &fallback);
    int32_t getInt(
        const std::string &key,
        int32_t fallback,
        int32_t minimum,
        int32_t maximum
    );
    bool getBool(const std::string &key, bool fallback);
}

// Names of all settings
#define CFG_COMPATIBILITY "XOW_COMPATIBILITY"
#define CFG_RUMBLE_GAIN "XOW_RUMBLE_GAIN"
#define CFG_RUMBLE_SMOOTHING "XOW_RUMBLE_SMOOTHING"
#define CFG_RUMBLE_PLAY_ON_UPLOAD "XOW_RUMBLE_PLAY_ON_UPLOAD"
#define CFG_TRIGGER_RUMBLE "XOW_TRIGGER_RUMBLE"
#define CFG_TRIGGER_BUTTONS "XOW_TRIGGER_BUTTONS"
#define CFG_LED_BRIGHTNESS "XOW_LED_BRIGHTNESS"
#define CFG_CONTROL_PORT "XOW_CONTROL_PORT"
