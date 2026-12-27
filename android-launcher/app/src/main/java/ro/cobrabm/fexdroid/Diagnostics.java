package ro.cobrabm.fexdroid;

import android.content.Context;
import android.os.Build;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.Date;

public final class Diagnostics {
    private Diagnostics() {}
    public static File directory(Context context) {
        File dir=new File(context.getFilesDir(),"diagnostics/logs");
        dir.mkdirs();
        return dir;
    }
    public static synchronized void record(Context c,String message) {
        try {
            File dir=directory(c), log=new File(dir,"launcher.log");
            if (log.length()>524288) log.renameTo(new File(dir,"launcher.previous.log"));
            try (PrintWriter out=new PrintWriter(new OutputStreamWriter(
                    new FileOutputStream(log,true),StandardCharsets.UTF_8))) {
                out.println(new Date()+"  "+message);
            }
        } catch (Exception ex) { android.util.Log.e("GOW2018","log",ex); }
    }
    // R17 placed GPU files in the replaceable runtime instead of the ZIP root.
    // Move the directory atomically before the runtime upgrade. Keep it distinct
    // from the new capture, so collecting the same scene preserves both sets.
    public static synchronized void recoverCapture(Context context) {
        File src = new File(context.getFilesDir(),"gow3port/logs/gpu-capture");
        if (!new File(src,"passes.txt").isFile()) return;
        File dest = new File(directory(context),"gpu-capture-r17");
        if (!dest.exists()) {
            boolean ok = src.renameTo(dest);
            record(context,"R17 GPU capture recovery="+ok);
        }
    }
    public static void start(Context context) {
        recoverCapture(context);
        Context c=context.getApplicationContext();
        String version="unknown";
        try { version=c.getPackageManager().getPackageInfo(c.getPackageName(),0).versionName; }
        catch (android.content.pm.PackageManager.NameNotFoundException ignored) {}
        record(c,"GOW 2018 · "+version+"  Android "+Build.VERSION.SDK_INT+" "+Build.MANUFACTURER+" "+Build.MODEL);
        try {
            File old=new File(c.getFilesDir(),"gow3port/logs/android-game.log");
            File saved=new File(directory(c),"first-build.log");
            if (old.isFile() && !saved.exists()) java.nio.file.Files.copy(old.toPath(),saved.toPath());
            if (Build.VERSION.SDK_INT>=30) {
                android.app.ActivityManager am=c.getSystemService(android.app.ActivityManager.class);
                for (android.app.ApplicationExitInfo info:am.getHistoricalProcessExitReasons(c.getPackageName(),0,3))
                    record(c,"Previous exit "+info.getTimestamp()+" reason="+info.getReason()+" status="+info.getStatus());
            }
        } catch (Exception ex) { record(c,ex.toString()); }
    }
    public static void exportState(Context c) {
        if (Build.VERSION.SDK_INT<30) return;
        try {
            android.app.ActivityManager am=c.getSystemService(android.app.ActivityManager.class);
            android.app.ActivityManager.MemoryInfo memory=new android.app.ActivityManager.MemoryInfo();
            am.getMemoryInfo(memory);
            record(c,"Export pid="+android.os.Process.myPid()+" lowMemory="+memory.lowMemory+
                    " availableMiB="+(memory.availMem>>20)+" thresholdMiB="+(memory.threshold>>20));
            for (android.app.ApplicationExitInfo info:am.getHistoricalProcessExitReasons(c.getPackageName(),0,5))
                record(c,"Historical exit timestamp="+info.getTimestamp()+" pid="+info.getPid()+
                       " reason="+info.getReason()+" status="+info.getStatus()+
                       " rssKiB="+info.getRss()+" pssKiB="+info.getPss());
        } catch (Exception ex) { record(c,"Exit history unavailable: "+ex); }
    }
    public static File offlineLog(Context context) {
        return new File(directory(context),"pipeline-precompile.log");
    }
    public static synchronized File nextRun(Context context) {
        File dir=directory(context), now=new File(dir,"android-game.log");
        if (now.isFile()) now.renameTo(new File(dir,"previous-game.log"));
        return now;
    }
}
