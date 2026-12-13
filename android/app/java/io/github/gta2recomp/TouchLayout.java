package io.github.gta2recomp;

/**
 * GTA2 on Android (docs/android.md): where the touch overlay's controls sit.
 * Plain Java with no android.* class, so tests/android/TouchLayoutTest.java
 * runs it on the Mac (tools/android/host_tests.sh). TouchPad.java draws and
 * hit-tests what this computes.
 *
 * Every size is a share of s, the view's short side, so the layout scales with
 * the screen; the owner may redraw it later. Each control is {cx, cy, r} in the
 * view's pixels, rounded with Math.round:
 *
 *   stick  0.22s,      h-0.24s  0.17s     the movement stick
 *   a      w-0.22s,    h-0.12s  0.075s    Car (enter/exit the vehicle)
 *   b      w-0.10s,    h-0.24s  0.075s    Fire (attack)
 *   x      w-0.34s,    h-0.24s  0.075s    Jump (brake)
 *   y      w-0.22s,    h-0.36s  0.075s    Special
 *   lb     w-0.34s,    h-0.50s  0.06s     the previous weapon
 *   rb     w-0.10s,    h-0.50s  0.06s     the next weapon
 *   start  w/2+0.09s,  0.07s    0.05s     Esc
 *   f10    w/2-0.09s,  0.07s    0.05s     the F10 menu (a key, not a pad button)
 */
final class TouchLayout {
    static final String[] NAMES = { "stick", "a", "b", "x", "y", "lb", "rb", "start", "f10" };
    static final String[] LABELS = { "", "Car", "Fire", "Jump", "Special", "◀ Weapon", "Weapon ▶", "Esc", "F10" };
    static final int STICK = 0, F10 = 8;

    /** SOURCE_GAMEPAD and SOURCE_JOYSTICK (android.view.InputDevice), each with its class bits. */
    static final int SOURCE_GAMEPAD = 0x401, SOURCE_JOYSTICK = 0x1000010;

    /** The stage-0 pad.txt mask (src/android/gta2_android_pad.h): A 0x1, B 0x2, X 0x4, Y 0x8, START 0x40, LB 0x200, RB 0x400. */
    private static final int[] BITS = { 0, 0x1, 0x2, 0x4, 0x8, 0x200, 0x400, 0x40, 0 };

    private TouchLayout() {}

    /** {cx, cy, r} for each of NAMES in a w x h view. */
    static int[][] compute(int w, int h) {
        double s = Math.min(w, h);
        double[][] c = {
            { 0.22 * s, h - 0.24 * s, 0.17 * s },
            { w - 0.22 * s, h - 0.12 * s, 0.075 * s },
            { w - 0.10 * s, h - 0.24 * s, 0.075 * s },
            { w - 0.34 * s, h - 0.24 * s, 0.075 * s },
            { w - 0.22 * s, h - 0.36 * s, 0.075 * s },
            { w - 0.34 * s, h - 0.50 * s, 0.06 * s },
            { w - 0.10 * s, h - 0.50 * s, 0.06 * s },
            { w / 2.0 + 0.09 * s, 0.07 * s, 0.05 * s },
            { w / 2.0 - 0.09 * s, 0.07 * s, 0.05 * s },
        };
        int[][] out = new int[c.length][3];
        for (int i = 0; i < c.length; i++)
            for (int k = 0; k < 3; k++) out[i][k] = (int) Math.round(c[i][k]);
        return out;
    }

    /** The pad button control i presses: its bit in nativeState's mask; 0 for the stick and F10. */
    static int buttonBit(int i) { return i >= 0 && i < BITS.length ? BITS[i] : 0; }

    /** "layout WxH at OX,OY: stick=cx,cy,r a=... f10=...", the centres in screen coordinates (the view at OX,OY). */
    static String describe(int w, int h, int ox, int oy) {
        int[][] c = compute(w, h);
        StringBuilder b = new StringBuilder("layout ").append(w).append('x').append(h).append(" at ").append(ox)
                .append(',').append(oy).append(':');
        for (int i = 0; i < c.length; i++)
            b.append(' ').append(NAMES[i]).append('=').append(c[i][0] + ox).append(',').append(c[i][1] + oy)
                    .append(',').append(c[i][2]);
        return b.toString();
    }

    /** A device whose sources hold all of SOURCE_GAMEPAD's or all of SOURCE_JOYSTICK's bits. */
    static boolean isGamepad(int sources) {
        return (sources & SOURCE_GAMEPAD) == SOURCE_GAMEPAD || (sources & SOURCE_JOYSTICK) == SOURCE_JOYSTICK;
    }
}
