package ro.cobrabm.fexdroid;

// Isolate the GoW3 EGL probe from the launcher's rendering thread.
final class MaliRenderer {
    private MaliRenderer() {}
    static boolean present() {
        return new java.io.File("/dev/mali0").exists() &&
               !new java.io.File("/dev/kgsl-3d0").exists();
    }
    static String query() {
        java.util.concurrent.FutureTask<String> result =
            new java.util.concurrent.FutureTask<>(MaliRenderer::maliRenderer);
        new Thread(result, "MaliRenderer").start();
        try {
            return result.get(3, java.util.concurrent.TimeUnit.SECONDS);
        } catch (InterruptedException ex) {
            Thread.currentThread().interrupt();
        } catch (java.util.concurrent.ExecutionException | java.util.concurrent.TimeoutException ex) {
            result.cancel(true);
        }
        return "";
    }
    private static String maliRenderer() {
        android.opengl.EGLDisplay d=android.opengl.EGL14.eglGetDisplay(android.opengl.EGL14.EGL_DEFAULT_DISPLAY);
        if (d==android.opengl.EGL14.EGL_NO_DISPLAY) return "";
        int[] version=new int[2];
        if (!android.opengl.EGL14.eglInitialize(d,version,0,version,1)) return "";
        android.opengl.EGLContext ctx=android.opengl.EGL14.EGL_NO_CONTEXT;
        android.opengl.EGLSurface surface=android.opengl.EGL14.EGL_NO_SURFACE;
        try {
            int[] configAttrs={android.opengl.EGL14.EGL_RENDERABLE_TYPE,
                android.opengl.EGL14.EGL_OPENGL_ES2_BIT,
                android.opengl.EGL14.EGL_SURFACE_TYPE,android.opengl.EGL14.EGL_PBUFFER_BIT,
                android.opengl.EGL14.EGL_NONE};
            android.opengl.EGLConfig[] configs=new android.opengl.EGLConfig[1];
            int[] count=new int[1];
            if (!android.opengl.EGL14.eglChooseConfig(d,configAttrs,0,configs,0,1,count,0) ||
                count[0]<1 || configs[0]==null) return "";
            int[] ctxAttrs={android.opengl.EGL14.EGL_CONTEXT_CLIENT_VERSION,2,
                            android.opengl.EGL14.EGL_NONE};
            ctx=android.opengl.EGL14.eglCreateContext(d,configs[0],
                android.opengl.EGL14.EGL_NO_CONTEXT,ctxAttrs,0);
            int[] surfaceAttrs={android.opengl.EGL14.EGL_WIDTH,1,
                                android.opengl.EGL14.EGL_HEIGHT,1,android.opengl.EGL14.EGL_NONE};
            surface=android.opengl.EGL14.eglCreatePbufferSurface(d,configs[0],surfaceAttrs,0);
            if (ctx==android.opengl.EGL14.EGL_NO_CONTEXT ||
                surface==android.opengl.EGL14.EGL_NO_SURFACE ||
                !android.opengl.EGL14.eglMakeCurrent(d,surface,surface,ctx)) return "";
            String name=android.opengl.GLES20.glGetString(android.opengl.GLES20.GL_RENDERER);
            return name==null ? "" : name;
        } catch (RuntimeException ex) {
            return "";
        } finally {
            android.opengl.EGL14.eglMakeCurrent(d,android.opengl.EGL14.EGL_NO_SURFACE,
                android.opengl.EGL14.EGL_NO_SURFACE,android.opengl.EGL14.EGL_NO_CONTEXT);
            if (surface!=android.opengl.EGL14.EGL_NO_SURFACE) android.opengl.EGL14.eglDestroySurface(d,surface);
            if (ctx!=android.opengl.EGL14.EGL_NO_CONTEXT) android.opengl.EGL14.eglDestroyContext(d,ctx);
            android.opengl.EGL14.eglTerminate(d);
        }
    }
}
