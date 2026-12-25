package dev.bloody.watersort;

import android.app.Activity;
import android.content.pm.PackageManager;
import android.os.Bundle;
import android.view.Choreographer;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

/**
 * A full-screen surface for the game. All logic and drawing happen in native
 * code on the game thread; this class only forwards what Android tells it.
 */
public final class MainActivity extends Activity implements SurfaceHolder.Callback {
    static {
        System.loadLibrary("watersort");
    }

    // The event kinds in watersort_kit/touch.blood.
    private static final int TOUCH_DOWN = 1;
    private static final int TOUCH_MOVE = 2;
    private static final int TOUCH_UP = 3;
    private static final int KEY_DOWN = 4;
    private static final int KEY_UP = 5;
    private static final int STICK = 6;
    private static final int TOUCH_CANCEL = 7;

    private static native void nativeSurface(Surface surface, int width, int height);
    private static native void nativeInput(int kind, int code, float x, float y);
    private static native void nativeActive(boolean active);
    private static native void nativeStop();
    private static native void nativeRun(String directory, boolean tv);
    private static native void nativeVsync();

    private Thread game;
    /** The pointer id of the finger being followed, or -1. Others are ignored. */
    private int finger = -1;
    /** Surface pixels per view pixel, which touches are reported in. */
    private float scaleX = 1;
    private float scaleY = 1;
    private SurfaceView view;
    private boolean tv;
    /** Counts display refreshes, which the game thread paces itself by on a TV. */
    private final Choreographer.FrameCallback vsync = new Choreographer.FrameCallback() {
        @Override
        public void doFrame(long time) {
            nativeVsync();
            Choreographer.getInstance().postFrameCallback(this);
        }
    };

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        WindowManager.LayoutParams attributes = getWindow().getAttributes();
        attributes.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS;
        getWindow().setAttributes(attributes);

        view = new SurfaceView(this);
        view.getHolder().addCallback(this);
        // TV chips are too slow to shade 1080p. The display scales 720p up.
        tv = getPackageManager().hasSystemFeature(PackageManager.FEATURE_LEANBACK);
        if (tv) {
            view.getHolder().setFixedSize(1280, 720);
        }
        setContentView(view);

        unpackAssets();
        String directory = getFilesDir().getAbsolutePath();
        game = new Thread(null, () -> {
            nativeRun(directory, tv);
            runOnUiThread(this::finishAndRemoveTask);
        }, "game", 4 << 20);
        game.start();
    }

    /** Native code reads ordinary files, so copy the sounds and fonts out. */
    private void unpackAssets() {
        try {
            for (String name : getAssets().list("")) {
                if (!name.endsWith(".wav") && !name.endsWith(".bin")) continue;
                try (InputStream in = getAssets().open(name);
                     OutputStream out = new FileOutputStream(new File(getFilesDir(), name))) {
                    // InputStream.transferTo needs Android 13.
                    byte[] buffer = new byte[64 * 1024];
                    for (int n = in.read(buffer); n > 0; n = in.read(buffer)) out.write(buffer, 0, n);
                }
            }
        } catch (IOException e) {
            throw new IllegalStateException("cannot unpack the game files", e);
        }
    }

    @Override
    public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        WindowInsetsController bars = getWindow().getInsetsController();
        if (focused && bars != null) {
            bars.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
            bars.hide(WindowInsets.Type.systemBars());
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        nativeActive(true);
        if (tv) Choreographer.getInstance().postFrameCallback(vsync);
    }

    @Override
    protected void onPause() {
        Choreographer.getInstance().removeFrameCallback(vsync);
        nativeActive(false);
        super.onPause();
    }

    @Override
    protected void onDestroy() {
        nativeStop();
        try {
            game.join(2000);
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        }
        super.onDestroy();
        // The native side keeps global state, so the next launch needs a new process.
        System.exit(0);
    }

    @Override
    public void surfaceCreated(SurfaceHolder holder) {}

    @Override
    public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        if (view.getWidth() > 0 && view.getHeight() > 0) {
            scaleX = (float) width / view.getWidth();
            scaleY = (float) height / view.getHeight();
        }
        nativeSurface(holder.getSurface(), width, height);
    }

    @Override
    public void surfaceDestroyed(SurfaceHolder holder) {
        nativeSurface(null, 0, 0);
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        switch (event.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                finger = event.getPointerId(0);
                nativeInput(TOUCH_DOWN, 0, event.getX() * scaleX, event.getY() * scaleY);
                return true;
            case MotionEvent.ACTION_MOVE: {
                int index = event.findPointerIndex(finger);
                if (index >= 0) nativeInput(TOUCH_MOVE, 0, event.getX(index) * scaleX, event.getY(index) * scaleY);
                return true;
            }
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_POINTER_UP: {
                int index = event.getActionIndex();
                if (event.getPointerId(index) == finger) {
                    nativeInput(TOUCH_UP, 0, event.getX(index) * scaleX, event.getY(index) * scaleY);
                    finger = -1;
                }
                return true;
            }
            case MotionEvent.ACTION_CANCEL:
                finger = -1;
                nativeInput(TOUCH_CANCEL, 0, 0, 0);
                return true;
            default:
                return super.onTouchEvent(event);
        }
    }

    /** Keyboard, gamepad and the system Back button. */
    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        int code = event.getKeyCode();
        boolean ours = code == KeyEvent.KEYCODE_BACK
                || (code != KeyEvent.KEYCODE_VOLUME_UP && code != KeyEvent.KEYCODE_VOLUME_DOWN
                    && code != KeyEvent.KEYCODE_VOLUME_MUTE && code != KeyEvent.KEYCODE_POWER);
        if (!ours) return super.dispatchKeyEvent(event);
        if (event.getRepeatCount() == 0) {
            nativeInput(event.getAction() == KeyEvent.ACTION_DOWN ? KEY_DOWN : KEY_UP, code, 0, 0);
        }
        return true;
    }

    @Override
    public boolean onGenericMotionEvent(MotionEvent event) {
        if (!event.isFromSource(InputDevice.SOURCE_JOYSTICK)) return super.onGenericMotionEvent(event);
        float x = event.getAxisValue(MotionEvent.AXIS_X) + event.getAxisValue(MotionEvent.AXIS_HAT_X);
        float y = event.getAxisValue(MotionEvent.AXIS_Y) + event.getAxisValue(MotionEvent.AXIS_HAT_Y);
        nativeInput(STICK, 0, Math.max(-1, Math.min(1, x)), Math.max(-1, Math.min(1, y)));
        return true;
    }
}
