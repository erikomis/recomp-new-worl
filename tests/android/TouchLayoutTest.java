package io.github.gta2recomp;

/**
 * GTA2 on Android (docs/android.md): the touch overlay's layout
 * (android/app/java/io/github/gta2recomp/TouchLayout.java) on the Mac, with no
 * Android classes. tools/android/host_tests.sh compiles it beside
 * TouchLayout.java (javac --release 11) and runs it. Exit 1 at the first
 * failure, with a line that says what failed.
 */
public final class TouchLayoutTest {
    private static void fail(String why) {
        System.err.println("touch layout: FAIL, " + why);
        System.exit(1);
    }

    private static String triple(int[] c) { return c[0] + "," + c[1] + "," + c[2]; }

    public static void main(String[] args) {
        String[] names = TouchLayout.NAMES;
        String[] want = { "stick", "a", "b", "x", "y", "lb", "rb", "start", "f10" };
        if (!java.util.Arrays.equals(names, want)) fail("NAMES is " + java.util.Arrays.toString(names));

        // The table's nine triples at the owner's tablet, 3504x2190.
        int[][] exact = { { 482, 1664, 372 }, { 3022, 1927, 164 }, { 3285, 1664, 164 }, { 2759, 1664, 164 },
                          { 3022, 1402, 164 }, { 2759, 1095, 131 }, { 3285, 1095, 131 }, { 1949, 153, 110 },
                          { 1555, 153, 110 } };
        int[][] got = TouchLayout.compute(3504, 2190);
        if (got.length != names.length) fail(got.length + " controls at 3504x2190, not " + names.length);
        for (int i = 0; i < names.length; i++)
            if (!java.util.Arrays.equals(got[i], exact[i]))
                fail(names[i] + " at 3504x2190 is " + triple(got[i]) + ", not " + triple(exact[i]));

        // Every size: inside the view, apart from each other, large enough.
        int[][] sizes = { { 3504, 2190 }, { 2190, 2190 }, { 1920, 1080 }, { 1280, 800 } };
        for (int[] wh : sizes) {
            int w = wh[0], h = wh[1], s = Math.min(w, h);
            String at = " at " + w + "x" + h;
            int[][] c = TouchLayout.compute(w, h);
            for (int i = 0; i < c.length; i++) {
                int x = c[i][0], y = c[i][1], r = c[i][2];
                if (x - r < 0 || y - r < 0 || x + r > w || y + r > h)
                    fail(names[i] + at + " (" + triple(c[i]) + ") is not inside the view");
                if (TouchLayout.buttonBit(i) != 0 || names[i].equals("f10"))
                    if (2.0 * r + 1e-9 < 0.10 * s) fail(names[i] + at + " has diameter " + 2 * r + ", under 0.10s = " + 0.10 * s);
                for (int j = i + 1; j < c.length; j++) {
                    double gap = Math.hypot(c[i][0] - c[j][0], c[i][1] - c[j][1]) - c[i][2] - c[j][2];
                    if (gap < 0.015 * s)
                        fail(names[i] + " and " + names[j] + at + " are " + gap + " apart edge to edge, under 0.015s");
                }
            }
        }

        // The buttons' bits: the stage-0 pad.txt mask; none for the stick and F10.
        int[] bits = { 0, 0x1, 0x2, 0x4, 0x8, 0x200, 0x400, 0x40, 0 };
        for (int i = 0; i < bits.length; i++)
            if (TouchLayout.buttonBit(i) != bits[i])
                fail("buttonBit(" + i + ") (" + names[i] + ") is 0x" + Integer.toHexString(TouchLayout.buttonBit(i)));

        String d = TouchLayout.describe(3504, 2190, 0, 0);
        String wantD = "layout 3504x2190 at 0,0: stick=482,1664,372 a=3022,1927,164 b=3285,1664,164 x=2759,1664,164 "
                + "y=3022,1402,164 lb=2759,1095,131 rb=3285,1095,131 start=1949,153,110 f10=1555,153,110";
        if (!d.equals(wantD)) fail("describe gives '" + d + "', not '" + wantD + "'");
        // In screen coordinates: a view placed at 10,20 moves every centre, not the radii.
        String moved = TouchLayout.describe(1280, 800, 10, 20);
        int[][] small = TouchLayout.compute(1280, 800);
        String wantStick = "stick=" + (small[0][0] + 10) + "," + (small[0][1] + 20) + "," + small[0][2] + " ";
        if (!moved.startsWith("layout 1280x800 at 10,20: " + wantStick)) fail("describe at 10,20 gives '" + moved + "'");

        int[] yes = { 0x401, 0x1000010, 0x1000511 }, no = { 0x101, 0x301, 0x1002 };
        for (int s : yes) if (!TouchLayout.isGamepad(s)) fail("isGamepad(0x" + Integer.toHexString(s) + ") is false");
        for (int s : no) if (TouchLayout.isGamepad(s)) fail("isGamepad(0x" + Integer.toHexString(s) + ") is true");

        // On foot: the floating stick's zone and its anchor kept inside the lower-left.
        for (int[] wh : sizes) {
            int w = wh[0], h = wh[1];
            int[] st = TouchLayout.compute(w, h)[TouchLayout.STICK];
            if (!TouchLayout.inStickZone(w, h, st, st[0], st[1], true)) fail("the stick's own centre is not its zone at " + w + "x" + h);
            if (!TouchLayout.inStickZone(w, h, st, w * 0.40f, h * 0.9f, false)) fail("the lower-left is not the stick's at " + w + "x" + h);
            if (TouchLayout.inStickZone(w, h, st, w * 0.40f, h * 0.9f, true) && Math.hypot(w * 0.40 - st[0], h * 0.9 - st[1]) > st[2] * 1.65)
                fail("the lower-left grabs the stick with the menu open at " + w + "x" + h);
            if (TouchLayout.inStickZone(w, h, st, w * 0.9f, h * 0.9f, false)) fail("the right side grabs the stick at " + w + "x" + h);
            float[] a = TouchLayout.anchorStick(w, h, st[2], 0, 0), b = TouchLayout.anchorStick(w, h, st[2], w, h);
            for (float[] p : new float[][] { a, b })
                if (p[0] - st[2] < 0 || p[1] - st[2] < 0 || p[0] + st[2] > w || p[1] + st[2] > h || p[0] > w * 0.46f || p[1] < h * 0.30f)
                    fail("the stick anchored at " + p[0] + "," + p[1] + " leaves its corner at " + w + "x" + h);
            float[] mid = TouchLayout.anchorStick(w, h, st[2], w * 0.3f, h * 0.7f);
            if (Math.abs(mid[0] - w * 0.3f) > 0.5f || Math.abs(mid[1] - h * 0.7f) > 0.5f) fail("a thumb inside the corner moved the stick at " + w + "x" + h);
        }

        // In a car: every control inside the view and large enough; the pedals and the steering keep their round
        // buttons out (a high press on GAS never exits); each round button reachable at its centre; the slides split.
        String[] carNames = { "left", "right", "gas", "brake", "drift", "exit", "horn", "fire" };
        if (!java.util.Arrays.equals(TouchLayout.CAR_NAMES, carNames)) fail("CAR_NAMES is " + java.util.Arrays.toString(TouchLayout.CAR_NAMES));
        int[] carBits = { 0x2000, 0x4000, 0x0800, 0x1000, 0x4, 0x1, 0x8, 0x2 };
        if (!java.util.Arrays.equals(TouchLayout.CAR_BITS, carBits)) fail("CAR_BITS is " + java.util.Arrays.toString(TouchLayout.CAR_BITS));
        for (int[] wh : sizes) {
            int w = wh[0], h = wh[1], s = Math.min(w, h);
            String at = " at " + w + "x" + h;
            TouchLayout.Car c = TouchLayout.car(w, h);
            for (int i = 0; i < TouchLayout.CAR_DRIFT; i++) {
                float[] r = c.rect[i];
                if (r[0] < 0 || r[1] < 0 || r[2] > w || r[3] > h) fail(carNames[i] + at + " is not inside the view");
                if (r[2] - r[0] < 0.10 * s || r[3] - r[1] < 0.10 * s) fail(carNames[i] + at + " is under 0.10s a side");
            }
            for (int i = TouchLayout.CAR_DRIFT; i < TouchLayout.CAR_COUNT; i++) {
                int[] k = c.circle[i];
                if (k[0] - k[2] < 0 || k[1] - k[2] < 0 || k[0] + k[2] > w || k[1] + k[2] > h) fail(carNames[i] + at + " is not inside the view");
                if (2.0 * k[2] + 1e-9 < 0.10 * s) fail(carNames[i] + at + " has diameter " + 2 * k[2]);
                if (TouchLayout.carHit(c, k[0], k[1]) != i) fail(carNames[i] + at + "'s centre is " + TouchLayout.carHit(c, k[0], k[1]));
                for (int j = i + 1; j < TouchLayout.CAR_COUNT; j++) {
                    double gap = Math.hypot(k[0] - c.circle[j][0], k[1] - c.circle[j][1]) - k[2] - c.circle[j][2];
                    if (gap < 0.015 * s) fail(carNames[i] + " and " + carNames[j] + at + " are " + gap + " apart");
                }
            }
            // every point of the pedal zone and the steer zone (a 2 px grid) is the zone's
            float[][] zones = { c.pedalZone, c.steerZone };
            int[] want2 = { TouchLayout.CAR_HIT_PEDALS, TouchLayout.CAR_HIT_STEER };
            for (int z = 0; z < 2; z++)
                for (float y = zones[z][1]; y < zones[z][3]; y += 2)
                    for (float x = zones[z][0]; x < zones[z][2]; x += 2)
                        if (TouchLayout.carHit(c, x, y) != want2[z])
                            fail("a touch at " + x + "," + y + at + " in the " + (z == 0 ? "pedal" : "steer") + " zone is "
                                 + TouchLayout.carHit(c, x, y));
            // just above GAS, where EXIT's slop circle used to reach: the pedals'
            float gx = 0.5f * (c.rect[TouchLayout.CAR_GAS][0] + c.rect[TouchLayout.CAR_GAS][2]);
            if (TouchLayout.carHit(c, gx, c.rect[TouchLayout.CAR_GAS][1] - 0.03f * s) != TouchLayout.CAR_HIT_PEDALS)
                fail("a high press on GAS" + at + " is not the pedals'");
            if (TouchLayout.pedalMode(c, gx) != 1) fail("GAS's centre" + at + " is not gas");
            float bx = 0.5f * (c.rect[TouchLayout.CAR_BRAKE][0] + c.rect[TouchLayout.CAR_BRAKE][2]);
            if (TouchLayout.pedalMode(c, bx) != -1) fail("BRAKE's centre" + at + " is not brake");
            float lx = 0.5f * (c.rect[TouchLayout.CAR_LEFT][0] + c.rect[TouchLayout.CAR_LEFT][2]);
            float rx = 0.5f * (c.rect[TouchLayout.CAR_RIGHT][0] + c.rect[TouchLayout.CAR_RIGHT][2]);
            float gapMid = 0.5f * (c.rect[TouchLayout.CAR_LEFT][2] + c.rect[TouchLayout.CAR_RIGHT][0]);
            if (TouchLayout.steerDir(c, lx) != -1 || TouchLayout.steerDir(c, rx) != 1 || TouchLayout.steerDir(c, gapMid) != 0)
                fail("steering" + at + " is " + TouchLayout.steerDir(c, lx) + "/" + TouchLayout.steerDir(c, gapMid) + "/" + TouchLayout.steerDir(c, rx));
            // Open screen for the camera's drag: the upper middle in every view, and the centre too in a landscape one
            // (the activity is sensorLandscape; a near-square window, split screen, puts FIRE by the centre).
            if (TouchLayout.carHit(c, w / 2f, h / 3f) != TouchLayout.CAR_HIT_NONE) fail("the upper middle" + at + " presses a car control");
            if (w >= 1.4f * h && TouchLayout.carHit(c, w / 2f, h / 2f) != TouchLayout.CAR_HIT_NONE)
                fail("the open middle" + at + " presses a car control");
        }
        String dc = TouchLayout.describeCar(3504, 2190, 0, 0);
        if (!dc.startsWith("car layout 3504x2190 at 0,0: left=") || !dc.contains(" exit=") || !dc.contains(" fire="))
            fail("describeCar gives '" + dc + "'");

        System.out.println("touch layout: " + sizes.length + " sizes, every control inside, apart and large enough; "
                           + "the car's pedals and steering never press a round button");
    }
}
