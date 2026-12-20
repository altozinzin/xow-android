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

#include "input.h"

#include <array>
#include <chrono>
#include <deque>
#include <mutex>
#include <thread>
#include <atomic>
#include <functional>
#include <condition_variable>

/*
 * Drives the four motors of the controller:
 *   - left (strong, low frequency) and right (weak, high frequency) grips
 *   - left and right impulse triggers
 *
 * Sources, combined per motor (the strongest wins):
 *   - force feedback effects from the operating system (FF_RUMBLE)
 *   - direct requests from the local control interface
 *
 * Effect timing (delay, length, repeat count) is handled here,
 * not by the controller, so long or endless effects keep running
 */
class Rumble : public FeedbackListener
{
public:
    using Clock = std::chrono::steady_clock;

    // Power of each motor, from 0 to 100
    struct Motors
    {
        uint8_t left, right;
        uint8_t leftTrigger, rightTrigger;

        bool operator==(const Motors &other) const
        {
            return left == other.left && right == other.right &&
                leftTrigger == other.leftTrigger &&
                rightTrigger == other.rightTrigger;
        }

        bool operator!=(const Motors &other) const
        {
            return !(*this == other);
        }

        bool isOff() const
        {
            return !left && !right && !leftTrigger && !rightTrigger;
        }
    };

    struct Settings
    {
        // Multiplies every effect (100 = unchanged)
        uint32_t gainPercent = 100;

        // Turns short on/off vibration patterns into a steady intensity
        bool smoothing = true;

        // Share of the grip motors copied to the trigger motors
        uint32_t triggerPercent = 0;
    };

    using SendMotors = std::function<bool(const Motors &motors)>;

    Rumble(SendMotors sendMotors, Settings settings);
    ~Rumble();

    void start();
    void stop();

    /* Direct control, duration of zero means "until changed" */
    void setDirect(Motors motors, uint32_t durationMs);

    Motors getCurrent();

    /* FeedbackListener */
    void effectUploaded(const ff_effect &effect) override;
    void effectErased(int16_t id) override;
    void effectPlayed(int16_t id, int32_t count) override;
    void gainChanged(uint16_t gain) override;

private:
    struct Effect
    {
        bool used = false;
        ff_effect effect = {};

        bool playing = false;
        int32_t remaining = 0;
        Clock::time_point startAt, stopAt;
    };

    /*
     * Android 10 and older can't set the strength of an input device's vibrator
     * Apps like Moonlight fake it by switching the vibration on and off every 20 ms
     * This filter recovers the intended strength from the on/off ratio:
     * after each complete on/off cycle, power = level x (on time / period)
     */
    class Smoother
    {
    public:
        // cycleStart: when the program asked for this pulse (see effectUploaded)
        uint16_t update(
            Clock::time_point now,
            uint16_t level,
            Clock::time_point cycleStart
        );
        bool isIdle() const;

    private:
        uint16_t level = 0;
        uint16_t pulseLevel = 0;
        bool pulsing = false;
        bool riseKnown = false, fallKnown = false;
        Clock::time_point risenAt, fellAt, updatedAt;

        // Ratios of the last few cycles (0 to 1000)
        std::deque<uint32_t> ratios;
    };

    void run();
    void advanceEffects(Clock::time_point now);
    Motors computeMotors(Clock::time_point now);

    SendMotors sendMotors;
    Settings settings;

    std::mutex mutex;
    std::condition_variable condition;
    std::thread thread;
    bool stopThread = false;

    std::array<Effect, INPUT_MAX_FF_EFFECTS> effects;
    uint16_t gain = 0xffff;

    Motors direct = {};
    bool directTimed = false;
    Clock::time_point directUntil;

    std::array<Smoother, 4> smoothers;

    // Last effect upload, the start of an Android vibration step
    Clock::time_point uploadedAt;

    Motors sent = {};
    Clock::time_point sentAt;
};
