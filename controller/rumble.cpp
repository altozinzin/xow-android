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

#include "rumble.h"
#include "../utils/log.h"

#include <cmath>
#include <algorithm>

using std::chrono::milliseconds;
using std::chrono::microseconds;
using std::chrono::duration_cast;

// How often the motors are recomputed while something is going on
#define RUMBLE_TICK milliseconds(5)

// The firmware drops rumble packets that follow each other too closely
#define RUMBLE_MIN_INTERVAL milliseconds(10)

// Small changes are grouped to avoid flooding the radio link
#define RUMBLE_MIN_STEP 3
#define RUMBLE_SETTLE_TIME milliseconds(100)

// Running motors are refreshed now and then in case a packet got lost
#define RUMBLE_KEEPALIVE std::chrono::seconds(30)

// Smoothing: longest pause inside an on/off pattern and number of cycles
// averaged. Moonlight uses a 20 ms period, so pauses never exceed 20 ms there
#define SMOOTH_OFF_CUT milliseconds(30)
#define SMOOTH_CYCLES 4

// Longest delay between an effect's upload and its start in the same step
#define SMOOTH_UPLOAD_WINDOW milliseconds(15)

// Maximum motor power understood by the controller
#define MOTOR_MAX 100

namespace
{
    uint16_t clampLevel(uint32_t value)
    {
        return value > 0xffff ? 0xffff : static_cast<uint16_t>(value);
    }

    uint8_t toPower(uint32_t level)
    {
        return static_cast<uint8_t>((level * MOTOR_MAX + 0x7fff) / 0xffff);
    }

    uint8_t maxPower(uint8_t a, uint8_t b)
    {
        return a > b ? a : b;
    }

    int largestStep(const Rumble::Motors &a, const Rumble::Motors &b)
    {
        int steps[] = {
            std::abs(a.left - b.left),
            std::abs(a.right - b.right),
            std::abs(a.leftTrigger - b.leftTrigger),
            std::abs(a.rightTrigger - b.rightTrigger),
        };

        return *std::max_element(std::begin(steps), std::end(steps));
    }

    bool zeroCrossed(const Rumble::Motors &a, const Rumble::Motors &b)
    {
        return (!a.left != !b.left) || (!a.right != !b.right) ||
            (!a.leftTrigger != !b.leftTrigger) ||
            (!a.rightTrigger != !b.rightTrigger);
    }
}

uint16_t Rumble::Smoother::update(
    Clock::time_point now,
    uint16_t newLevel,
    Clock::time_point cycleStart
) {
    // Shortening a running effect can produce a stop point in the past
    if (now < updatedAt)
    {
        now = updatedAt;
    }

    updatedAt = now;

    if (newLevel > 0 && level == 0)
    {
        // A pulse that follows a short pause continues an on/off pattern
        if (riseKnown && fallKnown && now - fellAt < SMOOTH_OFF_CUT)
        {
            // Android uploads the effect before playing it, and only counts
            // the step's duration once the upload returns: measuring up to the
            // upload leaves that delay out and gives the requested period
            Clock::time_point end = cycleStart > fellAt && cycleStart <= now ?
                cycleStart :
                now;
            int64_t period = duration_cast<microseconds>(end - risenAt).count();
            int64_t on = duration_cast<microseconds>(fellAt - risenAt).count();

            if (period > 0 && on >= 0 && on <= period)
            {
                ratios.push_back(static_cast<uint32_t>(on * 1000 / period));

                if (ratios.size() > SMOOTH_CYCLES)
                {
                    ratios.pop_front();
                }

                pulsing = true;
            }
        }

        else
        {
            pulsing = false;
            ratios.clear();
        }

        risenAt = now;
        riseKnown = true;
    }

    else if (newLevel == 0 && level > 0)
    {
        fellAt = now;
        fallKnown = true;
    }

    if (newLevel > 0)
    {
        pulseLevel = newLevel;
    }

    level = newLevel;

    // The pause got too long for an on/off pattern: really stopped
    if (pulsing && level == 0 && now - fellAt >= SMOOTH_OFF_CUT)
    {
        pulsing = false;
        ratios.clear();
    }

    if (!pulsing)
    {
        // Plain vibrations pass through, they start and stop right away
        return level;
    }

    uint32_t total = 0;

    for (uint32_t ratio : ratios)
    {
        total += ratio;
    }

    uint32_t ratio = total / static_cast<uint32_t>(ratios.size());

    return clampLevel(static_cast<uint32_t>(pulseLevel) * ratio / 1000);
}

bool Rumble::Smoother::isIdle() const
{
    // While pulsing, the end of the pattern must be detected
    return !pulsing;
}

Rumble::Rumble(
    SendMotors sendMotors,
    Settings settings
) : sendMotors(sendMotors), settings(settings) {}

Rumble::~Rumble()
{
    stop();
}

void Rumble::start()
{
    std::lock_guard<std::mutex> lock(mutex);

    if (thread.joinable())
    {
        return;
    }

    stopThread = false;
    thread = std::thread(&Rumble::run, this);
}

void Rumble::stop()
{
    {
        std::lock_guard<std::mutex> lock(mutex);

        stopThread = true;
    }

    condition.notify_one();

    if (thread.joinable())
    {
        thread.join();
    }

    // Don't leave the motors running
    if (!sent.isOff())
    {
        sent = {};
        sendMotors(sent);
    }
}

void Rumble::setDirect(Motors motors, uint32_t durationMs)
{
    {
        std::lock_guard<std::mutex> lock(mutex);

        direct.left = std::min<uint8_t>(motors.left, MOTOR_MAX);
        direct.right = std::min<uint8_t>(motors.right, MOTOR_MAX);
        direct.leftTrigger = std::min<uint8_t>(motors.leftTrigger, MOTOR_MAX);
        direct.rightTrigger = std::min<uint8_t>(motors.rightTrigger, MOTOR_MAX);
        directTimed = durationMs > 0 && !direct.isOff();
        directUntil = Clock::now() + milliseconds(durationMs);
    }

    condition.notify_one();
}

Rumble::Motors Rumble::getCurrent()
{
    std::lock_guard<std::mutex> lock(mutex);

    return sent;
}

void Rumble::effectUploaded(const ff_effect &uploaded)
{
    if (uploaded.id < 0 || uploaded.id >= INPUT_MAX_FF_EFFECTS)
    {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(mutex);
        Clock::time_point now = Clock::now();

        advanceEffects(now);
        uploadedAt = now;

        Effect &slot = effects[uploaded.id];

        slot.used = true;
        slot.effect = uploaded;

        // Updating a running effect keeps its timing, only the length can change
        if (slot.playing && now >= slot.startAt)
        {
            slot.stopAt = slot.startAt + milliseconds(uploaded.replay.length);
        }

        Log::debug(
            "Effect %d uploaded: strong %d, weak %d, length %d ms, delay %d ms",
            uploaded.id,
            uploaded.u.rumble.strong_magnitude,
            uploaded.u.rumble.weak_magnitude,
            uploaded.replay.length,
            uploaded.replay.delay
        );
    }

    condition.notify_one();
}

void Rumble::effectErased(int16_t id)
{
    if (id < 0 || id >= INPUT_MAX_FF_EFFECTS)
    {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(mutex);

        advanceEffects(Clock::now());
        effects[id] = Effect();
    }

    condition.notify_one();
}

void Rumble::effectPlayed(int16_t id, int32_t count)
{
    if (id < 0 || id >= INPUT_MAX_FF_EFFECTS)
    {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(mutex);
        Clock::time_point now = Clock::now();

        advanceEffects(now);

        Effect &slot = effects[id];

        if (!slot.used)
        {
            return;
        }

        if (count <= 0)
        {
            slot.playing = false;
        }

        else
        {
            slot.playing = true;
            slot.remaining = count;
            slot.startAt = now + milliseconds(slot.effect.replay.delay);
            slot.stopAt = slot.startAt + milliseconds(slot.effect.replay.length);
        }

        // Record the change at its exact time, even very short pulses count
        computeMotors(now);
    }

    condition.notify_one();
}

void Rumble::gainChanged(uint16_t newGain)
{
    {
        std::lock_guard<std::mutex> lock(mutex);

        advanceEffects(Clock::now());
        gain = newGain;
    }

    condition.notify_one();
}

void Rumble::advanceEffects(Clock::time_point now)
{
    // Handle start and stop points in order, feeding the smoothing filter
    // with their exact times instead of the time this function runs at
    while (true)
    {
        bool found = false;
        Clock::time_point next = now;

        for (Effect &slot : effects)
        {
            if (!slot.playing)
            {
                continue;
            }

            if (slot.startAt > now)
            {
                continue;
            }

            // A length of zero means the effect never ends
            if (slot.effect.replay.length == 0)
            {
                continue;
            }

            if (slot.stopAt <= next)
            {
                next = slot.stopAt;
                found = true;
            }
        }

        if (!found)
        {
            break;
        }

        for (Effect &slot : effects)
        {
            if (
                !slot.playing ||
                slot.effect.replay.length == 0 ||
                slot.stopAt != next
            ) {
                continue;
            }

            slot.remaining--;

            if (slot.remaining > 0)
            {
                slot.startAt = next + milliseconds(slot.effect.replay.delay);
                slot.stopAt = slot.startAt +
                    milliseconds(slot.effect.replay.length);
            }

            else
            {
                slot.playing = false;
            }
        }

        computeMotors(next);
    }
}

Rumble::Motors Rumble::computeMotors(Clock::time_point now)
{
    uint32_t strong = 0, weak = 0;
    uint32_t leftTrigger = 0, rightTrigger = 0;

    for (const Effect &slot : effects)
    {
        bool running = slot.playing && now >= slot.startAt && (
            slot.effect.replay.length == 0 || now < slot.stopAt
        );

        if (!running || slot.effect.type != FF_RUMBLE)
        {
            continue;
        }

        uint16_t effectStrong = slot.effect.u.rumble.strong_magnitude;
        uint16_t effectWeak = slot.effect.u.rumble.weak_magnitude;
        uint16_t direction = slot.effect.direction;

        strong += effectStrong;
        weak += effectWeak;

        // Upstream xow behaviour, kept for compatibility:
        // effects pointing at the upper half of the controller
        // also drive the trigger motors on that side
        if (direction >= 0x4000 && direction <= 0xc000)
        {
            // Angle shifted by an eighth of a full circle
            float angle = static_cast<float>(direction) / 0xffff - 0.125f;
            float left = std::sin(2 * M_PI * angle);
            float right = std::cos(2 * M_PI * angle);
            uint16_t strongest = std::max(effectStrong, effectWeak);

            left = left > 0 ? left : 0;
            right = right < 0 ? -right : 0;

            // The trigger motors are very strong
            leftTrigger += static_cast<uint32_t>(left * strongest / 2);
            rightTrigger += static_cast<uint32_t>(right * strongest / 2);
        }
    }

    uint32_t levels[] = { strong, weak, leftTrigger, rightTrigger };

    for (size_t i = 0; i < 4; i++)
    {
        uint32_t level = clampLevel(levels[i]);

        // Gain set by the program, then the user's own setting
        level = level * gain / 0xffff;
        level = clampLevel(level * settings.gainPercent / 100);

        if (settings.smoothing)
        {
            // Only an upload just before this point belongs to the same step
            Clock::time_point cycleStart =
                now - uploadedAt < SMOOTH_UPLOAD_WINDOW ? uploadedAt : now;

            level = smoothers[i].update(
                now,
                static_cast<uint16_t>(level),
                cycleStart
            );
        }

        levels[i] = level;
    }

    Motors motors = {};

    motors.left = toPower(levels[0]);
    motors.right = toPower(levels[1]);
    motors.leftTrigger = toPower(levels[2]);
    motors.rightTrigger = toPower(levels[3]);

    if (settings.triggerPercent > 0)
    {
        motors.leftTrigger = maxPower(
            motors.leftTrigger,
            motors.left * settings.triggerPercent / 100
        );
        motors.rightTrigger = maxPower(
            motors.rightTrigger,
            motors.right * settings.triggerPercent / 100
        );
    }

    if (directTimed && now >= directUntil)
    {
        direct = {};
        directTimed = false;
    }

    motors.left = maxPower(motors.left, direct.left);
    motors.right = maxPower(motors.right, direct.right);
    motors.leftTrigger = maxPower(motors.leftTrigger, direct.leftTrigger);
    motors.rightTrigger = maxPower(motors.rightTrigger, direct.rightTrigger);

    return motors;
}

void Rumble::run()
{
    std::unique_lock<std::mutex> lock(mutex);

    while (!stopThread)
    {
        Clock::time_point now = Clock::now();

        advanceEffects(now);

        Motors motors = computeMotors(now);
        bool changed = motors != sent;
        bool pending = false;

        if (changed)
        {
            bool significant = zeroCrossed(motors, sent) ||
                largestStep(motors, sent) >= RUMBLE_MIN_STEP ||
                now - sentAt >= RUMBLE_SETTLE_TIME;

            pending = !significant || now - sentAt < RUMBLE_MIN_INTERVAL;
        }

        bool keepalive = !changed && !sent.isOff() &&
            now - sentAt >= RUMBLE_KEEPALIVE;

        if ((changed && !pending) || keepalive)
        {
            sent = motors;
            sentAt = now;

            // The USB transfer can take a moment, don't block the callers
            lock.unlock();

            if (!sendMotors(motors))
            {
                Log::error("Failed to send rumble");
            }

            lock.lock();

            continue;
        }

        // Sleep until the next point where something can change
        Clock::time_point wake = Clock::time_point::max();

        auto wakeAt = [&wake](Clock::time_point time)
        {
            wake = std::min(wake, time);
        };

        if (pending)
        {
            wakeAt(std::max(now + RUMBLE_TICK, sentAt + RUMBLE_MIN_INTERVAL));
        }

        for (const Effect &slot : effects)
        {
            if (!slot.playing)
            {
                continue;
            }

            if (slot.startAt > now)
            {
                wakeAt(slot.startAt);
            }

            else if (slot.effect.replay.length > 0)
            {
                wakeAt(slot.stopAt);
            }
        }

        for (const Smoother &smoother : smoothers)
        {
            if (!smoother.isIdle())
            {
                wakeAt(now + RUMBLE_TICK);
            }
        }

        if (directTimed)
        {
            wakeAt(directUntil);
        }

        if (!sent.isOff())
        {
            wakeAt(sentAt + RUMBLE_KEEPALIVE);
        }

        if (wake == Clock::time_point::max())
        {
            condition.wait(lock);
        }

        else
        {
            condition.wait_until(lock, wake);
        }
    }
}
