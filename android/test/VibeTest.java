/*
 * Copyright (C) 2026 xow-android contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Test tool: drives a game controller's vibrator through Android's own input
 * service (InputManagerService -> EventHub -> uinput -> xow), the call that
 * InputDevice.getVibrator().vibrate() makes for games and Moonlight.
 * A shell process has no app context to build a Vibrator object, so the
 * service is called directly. Runs from the shell with app_process:
 *
 *   CLASSPATH=/data/local/tmp/vibetest.dex app_process /system/bin VibeTest list
 *   ... VibeTest pwm <amplitude 1-255> <seconds>   Moonlight's pattern on Android 10
 *   ... VibeTest oneshot <milliseconds>            plain vibration
 *   ... VibeTest cancel
 */

import android.os.Binder;
import android.os.IBinder;
import android.view.InputDevice;

import java.lang.reflect.Method;

public class VibeTest {
    private static InputDevice findController() {
        for (int id : InputDevice.getDeviceIds()) {
            InputDevice device = InputDevice.getDevice(id);

            if (device != null && device.getName().contains("Xbox")
                    && (device.getSources() & InputDevice.SOURCE_GAMEPAD) != 0) {
                return device;
            }
        }

        return null;
    }

    // IInputManager from the "input" service (hidden API, reached by reflection)
    private static Object inputManager() throws Exception {
        Class<?> serviceManager = Class.forName("android.os.ServiceManager");
        IBinder binder = (IBinder) serviceManager.getMethod("getService", String.class)
                .invoke(null, "input");
        Class<?> stub = Class.forName("android.hardware.input.IInputManager$Stub");

        return stub.getMethod("asInterface", IBinder.class).invoke(null, binder);
    }

    private static void vibrate(Object manager, int device, long[] pattern, int repeat,
            IBinder token) throws Exception {
        Method method = manager.getClass().getMethod("vibrate",
                int.class, long[].class, int.class, IBinder.class);
        method.invoke(manager, device, pattern, repeat, token);
    }

    private static void cancel(Object manager, int device, IBinder token) throws Exception {
        Method method = manager.getClass().getMethod("cancelVibrate", int.class, IBinder.class);
        method.invoke(manager, device, token);
    }

    public static void main(String[] args) throws Exception {
        String mode = args.length > 0 ? args[0] : "list";

        if (mode.equals("list")) {
            for (int id : InputDevice.getDeviceIds()) {
                InputDevice device = InputDevice.getDevice(id);

                if (device == null) {
                    continue;
                }

                System.out.printf("%d %s vendor=%04x product=%04x gamepad=%b%n",
                        id, device.getName(), device.getVendorId(), device.getProductId(),
                        (device.getSources() & InputDevice.SOURCE_GAMEPAD) != 0);
            }

            return;
        }

        InputDevice controller = findController();

        if (controller == null) {
            System.out.println("no Xbox controller found");
            System.exit(1);
        }

        Object manager = inputManager();
        IBinder token = new Binder();
        int device = controller.getId();

        System.out.println("controller: " + controller.getName());

        switch (mode) {
            case "pwm": {
                // Same computation as Moonlight's rumbleSingleVibrator()
                int amplitude = Integer.parseInt(args[1]);
                long seconds = Long.parseLong(args[2]);
                long period = 20;
                long on = (long) ((amplitude / 255.0) * period);
                long off = period - on;

                System.out.printf("pattern: %d ms on, %d ms off, for %d s%n", on, off, seconds);
                vibrate(manager, device, new long[] { 0, on, off }, 0, token);
                Thread.sleep(seconds * 1000);
                cancel(manager, device, token);
                break;
            }

            case "oneshot": {
                long length = Long.parseLong(args[1]);

                vibrate(manager, device, new long[] { 0, length }, -1, token);
                Thread.sleep(length + 200);
                break;
            }

            case "cancel":
                cancel(manager, device, token);
                break;

            default:
                System.out.println("unknown mode: " + mode);
                System.exit(1);
        }
    }
}
