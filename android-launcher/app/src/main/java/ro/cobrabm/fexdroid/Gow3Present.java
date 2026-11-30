// Adapted from Bloodborne-Android 2e472653. Used only by the experimental Bionic launch path.
package ro.cobrabm.fexdroid;

import android.view.Surface;
import android.view.SurfaceHolder;

/**
 * The Bionic game process's frame path (tools/android/present/gow3_present_proto.h): libgow3present.so
 * listens on a unix socket, receives AHardwareBuffers from the game and shows them on the
 * SurfaceView with an ASurfaceControl. The game stays connected while the surface comes and goes:
 * with no surface its frames are dropped, with a new one they show again.
 */
public final class Gow3Present {
    // Load exactly one matching JNI presenter, before the first native call.
    private static boolean initialized;
    public static synchronized void initialize(android.content.Context context) {
        if (initialized) return;
        System.loadLibrary(GpuDriverManager.useMaliRuntime(context) ?
            "gow3present_mali" : "gow3present");
        initialized=true;
    }
    private static native String nativeStart(String socketPath);
    private static native void nativeSetSurface(Surface surface);
    private static native long nativeFrames();
    private static native void nativeSetFullscreen(boolean enabled);
    private static native void nativeSetFramePacing(int target, int refresh);
    private static native void nativeShutdown();

    private static int lastTarget, lastRefresh;
    public static synchronized void updateFramePacing(int target, int refresh) {
        if (!initialized || target<1 || refresh<1 || (lastTarget==target && lastRefresh==refresh)) return;
        nativeSetFramePacing(target,refresh);
        lastTarget=target; lastRefresh=refresh;
    }

    private static SurfaceHolder.Callback callback;
    private static SurfaceHolder attached;

    /** Listens on socketPath (once) and shows the game on this surface until it is destroyed. */
    public static synchronized String start(SurfaceHolder holder, String socketPath) {
        return start(holder, socketPath, false);
    }

    public static synchronized String start(SurfaceHolder holder, String socketPath, boolean fullscreen) {
        if (!initialized) throw new IllegalStateException("Presenter not initialized");
        nativeSetFullscreen(fullscreen);
        String result = nativeStart(socketPath);
        used = true;
        if (!result.equals("present running")) return result;
        if (attached != null && callback != null) attached.removeCallback(callback);
        attached = holder;
        callback = new SurfaceHolder.Callback() {
            @Override public void surfaceCreated(SurfaceHolder h) { setSurface(h.getSurface()); }
            @Override public void surfaceChanged(SurfaceHolder h, int format, int w, int height) {}
            // The game keeps running: its frames are dropped until a surface is back.
            @Override public void surfaceDestroyed(SurfaceHolder h) { setSurface(null); }
        };
        holder.addCallback(callback);
        setSurface(holder.getSurface().isValid() ? holder.getSurface() : null);
        return "bridge running: bionic present on " + socketPath;
    }

    /** Apply window mode to the renderer even if the game process stays alive. */
    public static synchronized void updateFullscreen(boolean enabled) {
        if (initialized) nativeSetFullscreen(enabled);
    }

    private static synchronized void setSurface(Surface surface) { nativeSetSurface(surface); }

    /** Frames the game has presented to the app so far. */
    public static synchronized long frames() { return initialized ? nativeFrames() : 0; }

    private static volatile boolean used;
    /** frames() for the status poll: 0 until the Bionic path was started. */
    public static long framesIfLoaded() { return used ? nativeFrames() : 0; }

    /** Ends the listener and the display (the app is closing). */
    public static synchronized void stop() { if (initialized) nativeShutdown(); used=false; }
}
