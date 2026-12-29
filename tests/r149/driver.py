"""Run the launcher's Java removal paths on a disposable file tree."""
import tempfile, subprocess, json, zipfile, hashlib
from pathlib import Path
root=Path(__file__).resolve().parents[2]
java=root/'android-launcher/app/src/main/java/ro/cobrabm/fexdroid'
tools=root/'tools/android/bionic'
spec=json.loads((tools/'driver.json').read_text())
archive=tools/'drivers'/spec['archive']
assert hashlib.sha256(archive.read_bytes()).hexdigest()==spec['archive_sha256']
with zipfile.ZipFile(archive) as z:
    assert json.loads(z.read('meta.json'))['packageVersion']=='GOW73-135'
    assert hashlib.sha256(z.read(spec['library'])).hexdigest()==spec['library_sha256']
with tempfile.TemporaryDirectory() as tmp:
    d=Path(tmp)
    def source(name,code):
        p=d/name
        p.parent.mkdir(exist_ok=True,parents=True)
        p.write_text(code)
    source('android/content/Context.java','''package android.content;
import java.io.*;
public class Context {
 public static int MODE_PRIVATE=0;
 public String key;
 public boolean fail;
 public File getFilesDir(){return new File("tmp");}
 public String getPackageName(){return "com.daedalus.gow2018";}
 public Context getSharedPreferences(String n,int m){return this;}
 public String getString(String n,String def){return key==null?def:key;}
 public String getString(int n){return "";}
 public Context edit(){return this;}
 public Context putString(String n,String value){if(!fail)key=value;return this;}
 public boolean commit(){return !fail;}
 public Context getContentResolver(){return this;}
 public InputStream openInputStream(android.net.Uri uri){return null;}
}''')
    source('android/net/Uri.java','package android.net; public class Uri {}')
    source('android/os/Build.java','package android.os; public class Build { public static class VERSION {public static int SDK_INT=35;} }')
    source('com/gow3/android/R.java','package com.gow3.android; public class R { public static class string {public static int gpu_driver_invalid,gpu_driver_wrong_abi,gpu_driver_newer_android;} }')
    source('org/json/JSONObject.java','package org.json; public class JSONObject { public JSONObject(String s){} public String getString(String n){return "";} public int getInt(String n){return 0;} }')
    source('Check.java','''import java.util.*;
import java.nio.file.*;
import java.io.*;
import static ro.cobrabm.fexdroid.GpuDriverManager.*;
class Check {
 public static void main(String[] args) throws Exception {
  var c=new android.content.Context();
  var base=c.getFilesDir().toPath();
  var imports=Files.createDirectories(base.resolve("gpu-drivers"));
  var runtime=Files.createDirectories(base.resolve("gow3port/arm64/drivers/gen8"));
  var sentinel=Files.writeString(runtime.resolve("default.so"),"protected");
  var a="a".repeat(64); var b="b".repeat(64); var r=args[0];
  for(var id:List.of(a,b,r)){
   var folder=Files.createDirectory(imports.resolve(id));
   Files.writeString(folder.resolve(".driver-info.properties"),"minApi=28\\nlibrary=test.so");
   Files.writeString(folder.resolve("test.so"),"sample");
  }
  assert selected(c).equals("auto");
  select(c,"custom:"+r); assert selected(c).equals("gen8");
  Files.createSymbolicLink(imports.resolve(a).resolve("link"),runtime.toAbsolutePath());
  select(c,"custom:"+b);
  remove(c,List.of(a)); assert selected(c).equals("custom:"+b) && installed(c).size()==2;
  for(String id:List.of("gen8","../gow3port","system","auto","adreno7xx")){
   try {remove(c,List.of(id));throw new AssertionError();}catch(IOException ok){}
  }
  c.fail=true;
  try {remove(c,List.of(b));throw new AssertionError();}catch(IOException ok){}
  assert installed(c).size()==2;
  c.fail=false;
  remove(c,List.of(r,b));
  assert installed(c).isEmpty() && selected(c).equals("auto");
  assert Files.readString(sentinel).equals("protected");
 }
}''')
    subprocess.run(['java','--module','jdk.compiler/com.sun.tools.javac.Main','-d',d,*d.rglob('*.java'),java/'DriverArchive.java',java/'GpuDriverManager.java'],check=True)
    subprocess.run(['java','-ea','-cp',d,'Check',spec['archive_sha256']],cwd=d,check=True)
    print('PASS R73 pin, migration, single, batch, failed preferences, invalid ids and protected files')
    run=(tools/'run-bionic.sh').read_text()
    prefix=run[:run.index('export GOW3_PRESENT_SOCKET')].replace('export PATH=/system/bin','export PATH=/usr/bin:/bin')
    post=run[run.index('companion135=0'):run.index('    if [ "$companion135" != 0 ]; then')]
    script=prefix+'\n'+post+'\nfi\necho "$turnip $profile59 $companion135 $GOW131_CACHE_ID"'
    base=d/'files/gow3port'
    chip=base/'arm64/bin/kgsl-chip-id'
    chip.parent.mkdir(parents=True)
    chip.write_text('#!/bin/sh\necho 0x44050a31\n')
    chip.chmod(0o755)
    (base/'gow3.ini').write_text('render_resolution=720p\n')
    bundled=base/'arm64/drivers/gen8'
    custom=d/'files/gpu-drivers'/spec['archive_sha256']
    for folder in [bundled,custom]:
        folder.mkdir(parents=True)
        (folder/spec['library']).write_bytes(zipfile.ZipFile(archive).read(spec['library']))
    def launch(driver,action):
        env=dict(FXD_FILES=str(d/'files'),GOW3_BIONIC_DRIVER=driver,GOW3_CUSTOM_VULKAN_DRIVER=str(custom/spec['library']))
        return subprocess.check_output(['sh','-c',script,'test',action],env=env,text=True).splitlines()[-1].split()
    for action in ['precompile','game']:
        auto=launch('auto',action)
        assert auto[:3]==['gen8','1','135'],auto
        assert auto[3]==launch('custom',action)[3]
    print('PASS Gen8 auto, R73-135 offline/game and cache identity')
