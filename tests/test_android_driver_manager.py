"""Exercise launcher preference -> native process environment, using the production manager."""
import shutil
import zipfile
import subprocess
import tempfile
from pathlib import Path
import unittest
from test_android_driver_archive import library

ROOT=Path(__file__).resolve().parents[1]


class DriverManagerTests(unittest.TestCase):
    def test_selection_survives_runtime_upgrade_and_system_clears_custom_driver(self):
        java=shutil.which('java')
        if not java:self.skipTest('JDK required')
        with tempfile.TemporaryDirectory() as directory:
            work=Path(directory)
            driver=work/'files/gpu-drivers'/('a'*64)
            driver.mkdir(parents=True)
            (driver/'libcustom.so').write_bytes(library())
            (driver/'.driver-info.properties').write_text('name=Fixture driver\nlibrary=libcustom.so\nminApi=28\n')
            with zipfile.ZipFile(work/'panvk.zip','w') as z:
                z.writestr('meta.json','{"libraryName":"libvulkan_panfrost.so"}')
                z.writestr('libvulkan_panfrost.so',library())
            sources={
'android/util/Log.java':'package android.util; public class Log { public static void w(String s,String msg,Throwable t){} }',
'android/content/Context.java':'''package android.content;
import java.io.*; import java.util.*;
public class Context {
 public static final int MODE_PRIVATE=0;
 final File files; public final Prefs prefs=new Prefs();
 public Context(File files) { this.files=files; }
 public Context getAssets() { return this; }
 public InputStream open(String name) throws IOException { return new FileInputStream(new File(files.getParentFile(),"panvk.zip")); }
 public File getFilesDir() { return files; }
 public String getPackageName() { return "com.daedalus.gow2018.mali"; }
 public String getString(int id) { return "fixture error "+id; }
 public Prefs getSharedPreferences(String n,int mode) { return prefs; }
 public ContentResolver getContentResolver() { return new ContentResolver(); }
 public static class Prefs {
  final Map<String,String> values=new HashMap<>();
  public String getString(String k,String d) { return values.getOrDefault(k,d); }
  public Prefs edit() { return this; }
  public Prefs putString(String k,String v) { values.put(k,v); return this; }
  public boolean commit() { return true; }
 }
}''',
'android/content/ContentResolver.java':'''package android.content;
public class ContentResolver { public java.io.InputStream openInputStream(android.net.Uri uri) throws java.io.IOException { return new java.io.FileInputStream(uri.file); } }''',
'ro/cobrabm/fexdroid/MaliRenderer.java':'''package ro.cobrabm.fexdroid;
public class MaliRenderer {
 public static String renderer="Mali-G720";
 static boolean present() { return true; }
 static String query() { return renderer; }
}''',
'android/net/Uri.java':'package android.net; public class Uri { public java.io.File file; }',
'android/os/Build.java':'package android.os; public class Build { public static String HARDWARE="mt",SOC_MANUFACTURER="MediaTek"; public static class VERSION { public static int SDK_INT=35; } }',
'com/gow3/android/R.java':'package com.gow3.android; public class R { public static class string { public static final int gpu_driver_invalid=1,gpu_driver_wrong_abi=2,gpu_driver_newer_android=3; } }',
'org/json/JSONObject.java':'''package org.json; public class JSONObject {
 public boolean has(String name) { return false; }
 public String optString(String name,String fallback) { return fallback; }
 public JSONObject(String text) {} public int getInt(String name) { throw new UnsupportedOperationException(); }
 public String getString(String name) { assert name.equals("libraryName"); return "libvulkan_panfrost.so"; }
}''',
'Harness.java':'''import java.io.*; import java.util.*;
import ro.cobrabm.fexdroid.GpuDriverManager;
class Harness {
 public static void main(String[] args) throws Exception {
  File files=new File(args[0],"files"); android.content.Context context=new android.content.Context(files);
  Map<String,String> env=new HashMap<>();
  assert GpuDriverManager.selected(context).equals("auto");
  assert GpuDriverManager.installed(context).size()==1;
  String id=GpuDriverManager.installed(context).get(0).id;
  GpuDriverManager.select(context,"custom:"+id);
  GpuDriverManager.configureEnvironment(context,env);
  assert env.get("GOW3_BIONIC_DRIVER").equals("custom");
  assert new File(env.get("GOW3_CUSTOM_VULKAN_DRIVER")).isFile();
  // Runtime updates replace gow3port; imported drivers are deliberately outside it.
  File runtime=new File(files,"gow3port"); runtime.mkdirs(); assert runtime.delete();
  GpuDriverManager.configureEnvironment(context,env);
  assert env.get("GOW3_BIONIC_DRIVER").equals("custom");
  assert GpuDriverManager.selected(context).equals("custom:"+id);
  for (String mode:new String[]{"system","gen8","auto"}) {
   env.put("GOW3_VULKAN_DRIVER","old");
   GpuDriverManager.select(context,mode); GpuDriverManager.configureEnvironment(context,env);
   assert env.get("GOW3_BIONIC_DRIVER").equals(mode.equals("auto")?"system":mode);
   assert !env.containsKey("GOW3_CUSTOM_VULKAN_DRIVER") && !env.containsKey("GOW3_VULKAN_DRIVER");
  }
  GpuDriverManager.select(context,"custom:"+id);
  File fixture=GpuDriverManager.installed(context).get(0).library;
  File v3=new File(fixture.getParentFile().getParentFile(),"68d4eccc1442cb0bef08228c90127388e68bf6087898abc492c717b9a06ca61f");
  assert v3.mkdir();
  for (File f: fixture.getParentFile().listFiles())
   java.nio.file.Files.copy(f.toPath(),new File(v3,f.getName()).toPath());
  GpuDriverManager.select(context,"auto");
  for (String gpu:new String[]{"Mali-G610 MC6","Immortalis-G720","Mali-G615","Mali-G725","Mali-G925-Immortalis MC11","Immortalis-G925","Mali-G625","Mali-G1 Ultra"}) {
   ro.cobrabm.fexdroid.MaliRenderer.renderer=gpu;
   GpuDriverManager.configureEnvironment(context,env);
   assert env.get("GOW3_BIONIC_DRIVER").equals("custom");
   assert env.get("GOW3_CUSTOM_VULKAN_DRIVER").startsWith(v3.getAbsolutePath());
  }
  for (String gpu:new String[]{"Adreno 830","Mali-G78","Mali-G7200","Mali-G9250","","Mali-G57"}) {
   ro.cobrabm.fexdroid.MaliRenderer.renderer=gpu;
   GpuDriverManager.configureEnvironment(context,env);
   assert !env.containsKey("GOW3_CUSTOM_VULKAN_DRIVER");
  }
  ro.cobrabm.fexdroid.MaliRenderer.renderer="Mali-G720";
  android.os.Build.VERSION.SDK_INT=34;
  GpuDriverManager.configureEnvironment(context,env);
  assert !env.containsKey("GOW3_CUSTOM_VULKAN_DRIVER");
  android.os.Build.VERSION.SDK_INT=35;
  android.os.Build.HARDWARE="exynos";
  GpuDriverManager.configureEnvironment(context,env);
  assert !env.containsKey("GOW3_CUSTOM_VULKAN_DRIVER");
  android.os.Build.HARDWARE="mt";
  assert new File(v3,fixture.getName()).delete();
  GpuDriverManager.configureEnvironment(context,env);
  assert env.get("GOW3_BIONIC_DRIVER").equals("system");
  GpuDriverManager.select(context,"custom:"+id);
  assert fixture.delete();
  boolean failed=false;
  try { GpuDriverManager.configureEnvironment(context,env); } catch (IOException e) { failed=true; }
  assert failed; // explicit selection cannot silently use system/bundled driver
  GpuDriverManager.select(context,"system"); GpuDriverManager.configureEnvironment(context,env);
  assert env.get("GOW3_BIONIC_DRIVER").equals("system");
  assert !env.containsKey("GOW3_CUSTOM_VULKAN_DRIVER");
  android.net.Uri uri=new android.net.Uri();
  uri.file=new File(args[0],"panvk.zip");
  ro.cobrabm.fexdroid.MaliRenderer.renderer="Mali-G78";
  try { GpuDriverManager.importDriver(context,uri); throw new AssertionError(); }
  catch(IOException unsupported) { assert GpuDriverManager.selected(context).equals("system"); }
  ro.cobrabm.fexdroid.MaliRenderer.renderer="Mali-G720";
  GpuDriverManager.importDriver(context,uri);
  GpuDriverManager.configureEnvironment(context,env);
  assert env.get("GOW3_CUSTOM_VULKAN_DRIVER").endsWith("libvulkan_panfrost.so");
  assert env.get("GOW3_BIONIC_DRIVER").equals("custom");
 }
}'''}
            paths=[]
            for name,source in sources.items():
                p=work/name;p.parent.mkdir(parents=True,exist_ok=True);p.write_text(source);paths.append(str(p))
            paths += [str(ROOT/'android-launcher/app/src/main/java/ro/cobrabm/fexdroid'/name) for name in ['DriverArchive.java','GpuDriverManager.java']]
            subprocess.run([java,'-m','jdk.compiler/com.sun.tools.javac.Main','-d',str(work),*paths],check=True,text=True,capture_output=True)
            subprocess.run([java,'-ea','-cp',str(work),'Harness',str(work)],check=True,text=True,capture_output=True)
