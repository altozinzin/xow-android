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

#include "config.h"
#include "log.h"

#include <map>
#include <cstdlib>
#include <cerrno>
#include <fstream>

namespace
{
    std::map<std::string, std::string> fileValues;

    std::string trim(const std::string &text)
    {
        const char *spaces = " \t\r\n";
        size_t start = text.find_first_not_of(spaces);

        if (start == std::string::npos)
        {
            return "";
        }

        size_t end = text.find_last_not_of(spaces);

        return text.substr(start, end - start + 1);
    }

    bool lookup(const std::string &key, std::string &value)
    {
        const char *env = std::getenv(key.c_str());

        if (env)
        {
            value = env;

            return true;
        }

        auto entry = fileValues.find(key);

        if (entry == fileValues.end())
        {
            return false;
        }

        value = entry->second;

        return true;
    }
}

void Config::load()
{
    const char *env = std::getenv("XOW_CONFIG");
    std::string path = env ? env : CONFIG_FILE;
    std::ifstream file(path);

    // The file is optional
    if (!file)
    {
        return;
    }

    std::string line;

    while (std::getline(file, line))
    {
        line = trim(line);

        if (line.empty() || line[0] == '#')
        {
            continue;
        }

        size_t separator = line.find('=');

        if (separator == std::string::npos)
        {
            Log::error("Ignoring invalid configuration line: %s", line.c_str());

            continue;
        }

        fileValues[trim(line.substr(0, separator))] =
            trim(line.substr(separator + 1));
    }

    Log::info("Configuration loaded from %s", path.c_str());
}

std::string Config::getString(
    const std::string &key,
    const std::string &fallback
) {
    std::string value;

    return lookup(key, value) ? value : fallback;
}

int32_t Config::getInt(
    const std::string &key,
    int32_t fallback,
    int32_t minimum,
    int32_t maximum
) {
    std::string value;

    if (!lookup(key, value) || value.empty())
    {
        return fallback;
    }

    char *end = nullptr;

    errno = 0;

    long number = std::strtol(value.c_str(), &end, 10);

    if (errno || *end != '\0' || number < minimum || number > maximum)
    {
        Log::error(
            "Invalid value '%s' for %s (allowed: %d to %d), using %d",
            value.c_str(),
            key.c_str(),
            minimum,
            maximum,
            fallback
        );

        return fallback;
    }

    return static_cast<int32_t>(number);
}

bool Config::getBool(const std::string &key, bool fallback)
{
    std::string value;

    if (!lookup(key, value))
    {
        return fallback;
    }

    // Upstream xow only checked that XOW_COMPATIBILITY exists
    // An empty value therefore still means "enabled"
    if (
        value.empty() || value == "1" || value == "yes" ||
        value == "true" || value == "on"
    ) {
        return true;
    }

    if (value == "0" || value == "no" || value == "false" || value == "off")
    {
        return false;
    }

    Log::error("Invalid boolean '%s' for %s", value.c_str(), key.c_str());

    return fallback;
}
