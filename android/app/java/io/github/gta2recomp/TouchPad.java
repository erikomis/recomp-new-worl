package io.github.gta2recomp;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.hardware.input.InputManager;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.util.Log;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;

import org.libsdl.app.SDLActivity;

/**
 * GTA2 on Android (docs/android.md): the touch controls, drawn over the game.
 * Their state goes by JNI to src/android/gta2_android_touch.c, which presents
 * it as an SDL virtual gamepad, "GTA2 touch": the game's gta_pad.c reads it as
 * it reads a physical pad (A the vehicle, B attack, X jump/brake, Y special,
 * the shoulders the weapons, Start Esc, the stick the arrows). F10 is a key
 * (SDL's virtual pad has no touchpad button), sent as KEYCODE_F10.
 *
 * Where the controls sit is TouchLayout's (a share of the short side, so the
 * layout scales with the screen). A physical gamepad hides the overlay: the
 * pad goes neutral, then is detached 200 ms later, so gta_pad.c reads the
 * neutral state before the pad goes and finds the physical one; when the last
 * gamepad goes, the overlay comes back and the pad is attached again.
 *
 * The pattern is resistance-recomp's TouchPad.java (MIT, Copyright (c) 2026
 * Erik Martins), cut down to GTA2's controls.
 */
public class TouchPad extends View implements InputManager.InputDeviceListener {
    static native void nativeAttach();
    static native void nativeDetach();
    static native void nativeState(int buttons, int lx, int ly);
    static native void nativeLog(String line);

    /** A button tapped shorter than this is held this long, so the game's pad pump (once a frame) sees it. */
    static final int MIN_HOLD_MS = 150;
    static final int DETACH_DELAY_MS = 200;
    static final float BUTTON_SLOP = 1.25f, STICK_SLOP = 1.5f;

    private final int n = TouchLayout.NAMES.length;
    private int[][] layout = new int[n][3];
    private final int[] owner = new int[n];             // the pointer id holding each control, -1 if none
    private final long[] downAt = new long[n];
    private final Runnable[] lingerEnd = new Runnable[n];
    private int linger;                                  // buttons let go early, held until MIN_HOLD_MS
    private int lx, ly;                                  // the stick, -32768..32767, y down
    private boolean hidden, checked;
    private int sentButtons = -1, sentLx, sentLy;

    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint text = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint outline = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Handler ui = new Handler(Looper.getMainLooper());
    private final Runnable detachLater = new Runnable() {
        @Override public void run() { nativeDetach(); }
    };

    public TouchPad(Context c) {
        super(c);
        java.util.Arrays.fill(owner, -1);
        text.setTextAlign(Paint.Align.CENTER);
        text.setColor(Color.argb(0xE0, 255, 255, 255));
        outline.setTextAlign(Paint.Align.CENTER);
        outline.setStyle(Paint.Style.STROKE);
        outline.setColor(Color.argb(0xA0, 0, 0, 0));
        for (int i = 0; i < n; i++) {
            final int k = i;
            lingerEnd[i] = new Runnable() {
                @Override public void run() { linger &= ~TouchLayout.buttonBit(k); send(); invalidate(); }
            };
        }
    }

    // ---- gamepads -----------------------------------------------------------

    /** The name of a connected gamepad (not a virtual device), or null. */
    private static String connectedGamepad() {
        for (int id : InputDevice.getDeviceIds()) {
            InputDevice d = InputDevice.getDevice(id);
            if (d != null && !d.isVirtual() && TouchLayout.isGamepad(d.getSources())) return d.getName();
        }
        return null;
    }

    /** Hides the overlay while a gamepad is connected, shows it when none is. Runs at creation and on each device change. */
    void checkDevices() {
        String pad = connectedGamepad();
        Log.i("GTA2touch", "input devices changed: " + (pad == null ? "no gamepad" : "gamepad " + pad)
                + (checked ? (hidden ? ", overlay hidden" : ", overlay shown") : ", first look"));
        boolean hide = pad != null;
        if (checked && hide == hidden) return;
        checked = true;
        hidden = hide;
        // The view stays VISIBLE and only stops drawing and taking touches: a view over SDL's SurfaceView that
        // turns VISIBLE after the window's transparent region was gathered is never composited (seen on the tablet).
        if (hide) {
            nativeLog("hidden: a gamepad is connected (" + pad + ")");
            releaseAll();                                // nativeState(0, 0, 0)
            ui.removeCallbacks(detachLater);
            ui.postDelayed(detachLater, DETACH_DELAY_MS);
        } else {
            nativeLog("shown: no gamepad connected");
            ui.removeCallbacks(detachLater);
            nativeAttach();
            sentButtons = -1;
            send();
        }
        invalidate();
    }

    @Override public void onInputDeviceAdded(int id) { checkDevices(); }
    @Override public void onInputDeviceRemoved(int id) { checkDevices(); }
    @Override public void onInputDeviceChanged(int id) { checkDevices(); }

    /** The activity went to the background: nothing stays held. */
    void onPause() { releaseAll(); }

    // ---- layout ---------------------------------------------------------------

    @Override
    protected void onSizeChanged(int w, int h, int ow, int oh) {
        layout = TouchLayout.compute(w, h);
        releaseAll();
        text.setTextSize(0.035f * Math.min(w, h));
        outline.setTextSize(text.getTextSize());
        outline.setStrokeWidth(text.getTextSize() * 0.12f);
        final int fw = w, fh = h;
        post(new Runnable() {                            // once placed: the log has screen coordinates
            @Override public void run() {
                int[] at = new int[2];
                getLocationOnScreen(at);
                nativeLog(TouchLayout.describe(fw, fh, at[0], at[1]));
            }
        });
    }

    // ---- drawing --------------------------------------------------------------

    @Override
    protected void onDraw(Canvas c) {
        if (hidden) return;
        int pressed = buttons();
        for (int i = 0; i < n; i++) {
            int x = layout[i][0], y = layout[i][1], r = layout[i][2];
            boolean down = i == TouchLayout.STICK ? owner[i] >= 0
                    : i == TouchLayout.F10 ? owner[i] >= 0 : (pressed & TouchLayout.buttonBit(i)) != 0;
            fill.setColor(Color.argb(Math.round(255 * (i == TouchLayout.STICK || !down ? 0.35f : 0.6f)), 255, 255, 255));
            c.drawCircle(x, y, r, fill);
            if (i == TouchLayout.STICK) {                // the knob, where the thumb pushes it
                fill.setColor(Color.argb(Math.round(255 * (down ? 0.6f : 0.35f)), 255, 255, 255));
                c.drawCircle(x + lx / 32767f * r, y + ly / 32767f * r, r * 0.4f, fill);
                continue;
            }
            String label = TouchLayout.LABELS[i];
            float size = text.getTextSize();
            // Above the button; inside it when there is no room above (Esc and F10 at the top edge).
            float ty = y - r - size * 0.4f >= size ? y - r - size * 0.4f : y + size * 0.35f;
            c.drawText(label, x, ty, outline);
            c.drawText(label, x, ty, text);
        }
    }

    // ---- touch ----------------------------------------------------------------

    /** The control whose hit area holds (x, y), the nearest if two do; -1 for none. */
    private int hit(float x, float y) {
        int best = -1;
        double bestShare = Double.MAX_VALUE;
        for (int i = 0; i < n; i++) {
            double slop = i == TouchLayout.STICK ? STICK_SLOP : BUTTON_SLOP;
            double share = Math.hypot(x - layout[i][0], y - layout[i][1]) / (layout[i][2] * slop);
            if (share <= 1 && share < bestShare) { best = i; bestShare = share; }
        }
        return best;
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        if (hidden) return false;
        int action = e.getActionMasked();
        int idx = e.getActionIndex();
        switch (action) {
            case MotionEvent.ACTION_DOWN:
            case MotionEvent.ACTION_POINTER_DOWN: {
                int c = hit(e.getX(idx), e.getY(idx));
                if (c < 0) {
                    if (action == MotionEvent.ACTION_DOWN) return false;   // SDL's view takes it: the mouse, the F10 menu
                    break;
                }
                press(c, e.getPointerId(idx), e.getX(idx), e.getY(idx));
                break;
            }
            case MotionEvent.ACTION_MOVE:
                for (int i = 0; i < e.getPointerCount(); i++)
                    if (e.getPointerId(i) == owner[TouchLayout.STICK]) stick(e.getX(i), e.getY(i));
                break;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_POINTER_UP:
                release(e.getPointerId(idx));
                break;
            case MotionEvent.ACTION_CANCEL:
                releaseAll();
                break;
            default:
                break;
        }
        send();
        invalidate();
        return true;
    }

    private void press(int c, int pid, float x, float y) {
        if (owner[c] >= 0) return;                       // another finger has it
        owner[c] = pid;
        downAt[c] = SystemClock.uptimeMillis();
        if (c == TouchLayout.STICK) {
            stick(x, y);
        } else if (c == TouchLayout.F10) {
            SDLActivity.onNativeKeyDown(KeyEvent.KEYCODE_F10);
            nativeLog("F10");
        } else {
            ui.removeCallbacks(lingerEnd[c]);
            linger &= ~TouchLayout.buttonBit(c);
        }
    }

    private void release(int pid) {
        for (int c = 0; c < n; c++) {
            if (owner[c] != pid) continue;
            owner[c] = -1;
            if (c == TouchLayout.STICK) {
                lx = ly = 0;
            } else if (c == TouchLayout.F10) {
                SDLActivity.onNativeKeyUp(KeyEvent.KEYCODE_F10);
            } else {
                long held = SystemClock.uptimeMillis() - downAt[c];
                if (held < MIN_HOLD_MS) {
                    linger |= TouchLayout.buttonBit(c);
                    ui.postDelayed(lingerEnd[c], MIN_HOLD_MS - held);
                }
            }
        }
    }

    /** The stick: the offset from its centre over r, clamped to the unit circle, times 32767. */
    private void stick(float x, float y) {
        int[] s = layout[TouchLayout.STICK];
        double nx = (x - s[0]) / (double) s[2], ny = (y - s[1]) / (double) s[2];
        double m = Math.hypot(nx, ny);
        if (m > 1) { nx /= m; ny /= m; }
        lx = (int) Math.round(nx * 32767);
        ly = (int) Math.round(ny * 32767);
    }

    /** Every finger let go and nothing lingering: the pad neutral, sent whatever was sent before. */
    private void releaseAll() {
        if (owner[TouchLayout.F10] >= 0) SDLActivity.onNativeKeyUp(KeyEvent.KEYCODE_F10);
        java.util.Arrays.fill(owner, -1);
        for (Runnable r : lingerEnd) ui.removeCallbacks(r);
        linger = 0;
        lx = ly = 0;
        sentButtons = 0;
        sentLx = sentLy = 0;
        nativeState(0, 0, 0);
        invalidate();
    }

    /** The buttons held now: by a finger, or lingering after a short tap. */
    private int buttons() {
        int b = linger;
        for (int c = 0; c < n; c++) if (owner[c] >= 0) b |= TouchLayout.buttonBit(c);
        return b;
    }

    private void send() {
        if (hidden) return;
        int b = buttons();
        if (b == sentButtons && lx == sentLx && ly == sentLy) return;
        sentButtons = b;
        sentLx = lx;
        sentLy = ly;
        nativeState(b, lx, ly);
    }
}
