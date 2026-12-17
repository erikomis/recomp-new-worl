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

    // ---- on foot: the floating stick ---------------------------------------------------------------

    /** A touch that grabs the stick: within STICK_SLOP of its ring, or anywhere in the lower-left (x under 0.43w,
     *  y past 0.28h) while the menu is closed. */
    static final float STICK_SLOP = 1.65f;
    static boolean inStickZone(int w, int h, int[] stick, float x, float y, boolean menuOpen) {
        if (Math.hypot(x - stick[0], y - stick[1]) <= stick[2] * STICK_SLOP) return true;
        return !menuOpen && w > 0 && h > 0 && x < w * 0.43f && y > h * 0.28f;
    }

    /** Where the stick's centre goes for a thumb landing at x, y: there, kept a ring's width inside the view's
     *  lower-left (x up to 0.46w less 0.6r, y from 0.30h). {cx, cy}. */
    static float[] anchorStick(int w, int h, int r, float x, float y) {
        float minX = r * 1.05f, maxX = Math.max(minX, w * 0.46f - r * 0.6f);
        float minY = Math.max(r * 1.05f, h * 0.30f), maxY = Math.max(minY, h - r * 1.05f);
        return new float[] { Math.max(minX, Math.min(maxX, x)), Math.max(minY, Math.min(maxY, y)) };
    }

    // ---- in a car: GTA III Mobile's driving layout ---------------------------------------------------
    //
    // Shown only in a car with the 3D view on and the "3D controls" option on "GTA III" (TouchPad.drivingHud):
    // with the option on "GTA 2", or in 2D, a car keeps the on-foot layout above. Sizes are shares of s:
    //   left, right   0.19s x 0.21s each, 0.025s apart, from 0.045s in, 0.065s up from the bottom (dpad left, right)
    //   gas           0.155s x 0.29s, 0.045s in from the right, 0.055s up (dpad up)
    //   brake         0.145s x 0.23s, 0.028s left of gas, the same bottom (dpad down)
    //   drift         r 0.068s, 0.035s left of brake (X: the handbrake)
    //   exit          r 0.066s, over gas, 0.105s above its top (A)
    //   horn, fire    r 0.058s, over brake and drift, the same row (Y, B)
    // The steer zone (left and right with a margin) and the pedal zone (brake and gas with a margin) take a thumb that
    // slides across them. A touch in a zone is the zone's, never a round button's: EXIT's slop circle reaches 0.0225s
    // into the margin over GAS, and a high press on GAS must not leave the car.

    static final String[] CAR_NAMES = { "left", "right", "gas", "brake", "drift", "exit", "horn", "fire" };
    static final int CAR_LEFT = 0, CAR_RIGHT = 1, CAR_GAS = 2, CAR_BRAKE = 3, CAR_DRIFT = 4, CAR_EXIT = 5, CAR_HORN = 6,
                     CAR_FIRE = 7, CAR_COUNT = 8;
    /** Each car control's bit in nativeState's mask: dpad left 0x2000, right 0x4000, up 0x800, down 0x1000, X, A, Y, B. */
    static final int[] CAR_BITS = { 0x2000, 0x4000, 0x0800, 0x1000, 0x4, 0x1, 0x8, 0x2 };
    /** carHit's answers besides a CAR_* round button. */
    static final int CAR_HIT_NONE = -1, CAR_HIT_STEER = 100, CAR_HIT_PEDALS = 101;
    static final float BUTTON_SLOP = 1.25f;

    /** The car layout in a w x h view: rect[i] {left, top, right, bottom} of CAR_LEFT..CAR_BRAKE; circle[i] {cx, cy, r}
     *  of CAR_DRIFT..CAR_FIRE (zeros below); the two zones; the pedals' corner radius. */
    static final class Car {
        final float[][] rect = new float[4][4];
        final int[][] circle = new int[CAR_COUNT][3];
        final float[] steerZone = new float[4], pedalZone = new float[4];
        float cornerR;
    }

    static Car car(int w, int h) {
        Car c = new Car();
        float s = Math.min(w, h);
        c.cornerR = 0.030f * s;
        float steerW = 0.19f * s, steerH = 0.21f * s, steerGap = 0.025f * s, steerLeft = 0.045f * s;
        float steerBottom = h - 0.065f * s, steerTop = steerBottom - steerH;
        set(c.rect[CAR_LEFT], steerLeft, steerTop, steerLeft + steerW, steerBottom);
        set(c.rect[CAR_RIGHT], steerLeft + steerW + steerGap, steerTop, steerLeft + 2f * steerW + steerGap, steerBottom);
        set(c.steerZone, c.rect[CAR_LEFT][0] - 0.04f * s, steerTop - 0.06f * s, c.rect[CAR_RIGHT][2] + 0.04f * s,
            steerBottom + 0.05f * s);
        float gasW = 0.155f * s, gasH = 0.29f * s, brakeW = 0.145f * s, brakeH = 0.23f * s, pedalGap = 0.028f * s;
        float pedalRight = w - 0.045f * s, pedalBottom = h - 0.055f * s;
        set(c.rect[CAR_GAS], pedalRight - gasW, pedalBottom - gasH, pedalRight, pedalBottom);
        set(c.rect[CAR_BRAKE], c.rect[CAR_GAS][0] - pedalGap - brakeW, pedalBottom - brakeH, c.rect[CAR_GAS][0] - pedalGap,
            pedalBottom);
        set(c.pedalZone, c.rect[CAR_BRAKE][0] - 0.03f * s, c.rect[CAR_GAS][1] - 0.04f * s, c.rect[CAR_GAS][2] + 0.04f * s,
            pedalBottom + 0.04f * s);
        float driftR = 0.068f * s;
        circle(c.circle[CAR_DRIFT], c.rect[CAR_BRAKE][0] - 0.035f * s - driftR, pedalBottom - driftR - 0.01f * s, driftR);
        float rowY = c.rect[CAR_GAS][1] - 0.105f * s;
        circle(c.circle[CAR_EXIT], 0.5f * (c.rect[CAR_GAS][0] + c.rect[CAR_GAS][2]), rowY, 0.066f * s);
        circle(c.circle[CAR_HORN], 0.5f * (c.rect[CAR_BRAKE][0] + c.rect[CAR_BRAKE][2]), rowY, 0.058f * s);
        circle(c.circle[CAR_FIRE], c.circle[CAR_DRIFT][0], rowY, 0.058f * s);
        return c;
    }

    private static void set(float[] r, float l, float t, float rt, float b) { r[0] = l; r[1] = t; r[2] = rt; r[3] = b; }
    private static void circle(int[] o, float cx, float cy, float r) {
        o[0] = Math.round(cx); o[1] = Math.round(cy); o[2] = Math.round(r);
    }
    static boolean inside(float[] r, float x, float y) { return x >= r[0] && x < r[2] && y >= r[1] && y < r[3]; }

    /** What a touch at x, y presses: CAR_HIT_PEDALS, CAR_HIT_STEER (zones first), the nearest round button within its
     *  slop (CAR_DRIFT..CAR_FIRE), or CAR_HIT_NONE. */
    static int carHit(Car c, float x, float y) {
        if (inside(c.pedalZone, x, y)) return CAR_HIT_PEDALS;
        if (inside(c.steerZone, x, y)) return CAR_HIT_STEER;
        int best = CAR_HIT_NONE;
        double bestShare = Double.MAX_VALUE;
        for (int i = CAR_DRIFT; i < CAR_COUNT; i++) {
            double share = Math.hypot(x - c.circle[i][0], y - c.circle[i][1]) / (c.circle[i][2] * BUTTON_SLOP);
            if (share <= 1.0 && share < bestShare) { best = i; bestShare = share; }
        }
        return best;
    }

    /** A thumb in the steer zone at x: -1 left, 1 right, 0 in the middle of the gap (a quarter of it, 4 px at least). */
    static int steerDir(Car c, float x) {
        float l = c.rect[CAR_LEFT][2], r = c.rect[CAR_RIGHT][0], mid = 0.5f * (l + r), half = Math.max(4f, 0.25f * (r - l));
        return x < mid - half ? -1 : x > mid + half ? 1 : 0;
    }

    /** A thumb in the pedal zone at x: 1 gas, -1 brake, split at the middle of the gap between them. */
    static int pedalMode(Car c, float x) {
        return x >= 0.5f * (c.rect[CAR_BRAKE][2] + c.rect[CAR_GAS][0]) ? 1 : -1;
    }

    /** "car layout WxH at OX,OY: left=l,t,r,b ... drift=cx,cy,r ...", in screen coordinates (the view at OX,OY). */
    static String describeCar(int w, int h, int ox, int oy) {
        Car c = car(w, h);
        StringBuilder b = new StringBuilder("car layout ").append(w).append('x').append(h).append(" at ").append(ox)
                .append(',').append(oy).append(':');
        for (int i = 0; i < CAR_COUNT; i++) {
            b.append(' ').append(CAR_NAMES[i]).append('=');
            if (i < CAR_DRIFT)
                b.append(Math.round(c.rect[i][0]) + ox).append(',').append(Math.round(c.rect[i][1]) + oy).append(',')
                        .append(Math.round(c.rect[i][2]) + ox).append(',').append(Math.round(c.rect[i][3]) + oy);
            else
                b.append(c.circle[i][0] + ox).append(',').append(c.circle[i][1] + oy).append(',').append(c.circle[i][2]);
        }
        return b.toString();
    }

    /** A device whose sources hold all of SOURCE_GAMEPAD's or all of SOURCE_JOYSTICK's bits. */
    static boolean isGamepad(int sources) {
        return (sources & SOURCE_GAMEPAD) == SOURCE_GAMEPAD || (sources & SOURCE_JOYSTICK) == SOURCE_JOYSTICK;
    }
}
