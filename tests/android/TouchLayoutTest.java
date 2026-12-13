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

        System.out.println("touch layout: " + sizes.length + " sizes, every control inside, apart and large enough");
    }
}
