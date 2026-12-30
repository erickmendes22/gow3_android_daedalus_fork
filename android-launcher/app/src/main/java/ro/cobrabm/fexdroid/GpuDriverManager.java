package ro.cobrabm.fexdroid;

import android.content.Context;
import android.net.Uri;
import android.os.Build;
import com.gow3.android.R;
import org.json.JSONObject;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.*;

/** Launcher selection and launch environment for the Bionic ICD/HAL loader. */
public final class GpuDriverManager {
    private GpuDriverManager() {}
    // Only the exact GoW3 V3 package is eligible for automatic reuse after import.
    private static final String PANVK_SHA256="68d4eccc1442cb0bef08228c90127388e68bf6087898abc492c717b9a06ca61f";
    static boolean supportedCsfMali(String renderer) {
        if (renderer==null) return false;
        return java.util.regex.Pattern.compile(
            "(?i).*\\b(?:Mali|Immortalis)[- ]G(?:610|615|620|625|710|715|720|725|730|925|1[- ](?:Ultra|Premium|Pro))(?:\\b|[^0-9].*)")
            .matcher(renderer).matches();
    }
    static boolean supportedPanvkDevice(int api,String hardware,String soc,
                                        boolean kgsl,boolean mali,String renderer) {
        hardware=hardware==null ? "" : hardware.toLowerCase(Locale.ROOT);
        soc=soc==null ? "" : soc.toLowerCase(Locale.ROOT);
        return api>=35 && mali && !kgsl && !hardware.contains("exynos") &&
            !hardware.startsWith("s5e") && !soc.contains("samsung") &&
            !hardware.equals("qcom") && !soc.contains("qualcomm") && !soc.equals("qti") &&
            supportedCsfMali(renderer);
    }

    private static boolean panvk(String name,String library) {
        String tag=(name+" "+library).toLowerCase(Locale.ROOT);
        return tag.contains("panvk") || tag.contains("panfrost");
    }

    private static boolean eligible() {
        if (Build.VERSION.SDK_INT<35 || !MaliRenderer.present()) return false;
        return supportedPanvkDevice(Build.VERSION.SDK_INT,Build.HARDWARE,
            Build.SOC_MANUFACTURER,false,true,MaliRenderer.query());
    }
    private static void requirePanvk() throws IOException {
        if (!eligible()) throw new IOException("PanVK requires supported CSF Mali and Android 15+");
    }

    public static boolean supported(Context context) { return "com.daedalus.gow2018.mali".equals(context.getPackageName()); }
    private static File root(Context context) { return new File(context.getFilesDir(),"gpu-drivers"); }
    public static String selected(Context context) {
        String saved=context.getSharedPreferences("gow3",Context.MODE_PRIVATE).getString("gpu_driver","auto");
        if ("adreno7xx".equals(saved)) return "auto";
        // An existing selection of the exact bundled package no longer
        // depends on the removable copy. Keep unrelated explicit choices.
        return "custom:1eca44a476b99fac62eaa96a7122479d845922bed57c23509fa0521e4c81b1ed".equals(saved)
            ? "gen8" : saved;
    }
    public static synchronized void select(Context context,String value) throws IOException {
        if (!supported(context)) throw new IOException("Custom drivers require the Bionic runtime");
        if (value.startsWith("custom:")) DriverArchive.read(root(context),value.substring(7),Build.VERSION.SDK_INT);
        else if (!Arrays.asList("auto","gen8","adreno7xx","system").contains(value)) throw new IOException("Invalid driver selection");
        if (!context.getSharedPreferences("gow3",Context.MODE_PRIVATE).edit().putString("gpu_driver",value).commit())
            throw new IOException("Cannot save driver selection");
    }
    public static List<DriverArchive.Installed> installed(Context context) {
        List<DriverArchive.Installed> result=new ArrayList<>(); File[] files=root(context).listFiles();
        if (files!=null) for (File file:files) if (file.isDirectory() && file.getName().matches("[0-9a-f]{64}")) {
            try { result.add(DriverArchive.read(root(context),file.getName(),Build.VERSION.SDK_INT)); }
            catch (IOException ignored) { /* Incomplete packages cannot be selected. */ }
        }
        result.sort(Comparator.comparing(d -> d.name,String.CASE_INSENSITIVE_ORDER)); return result;
    }
    public static synchronized DriverArchive.Installed importDriver(Context context,Uri uri) throws Exception {
        if (!supported(context)) throw new IOException("Custom drivers require the Bionic runtime");
        DriverArchive.Installed result;
        try (InputStream in=context.getContentResolver().openInputStream(uri)) {
            if (in==null) throw new IOException("Cannot open driver ZIP");
            result=DriverArchive.install(root(context),in,Build.VERSION.SDK_INT,file -> {
                JSONObject json=new JSONObject(new String(Files.readAllBytes(file.toPath()),StandardCharsets.UTF_8));
                String library=json.getString("libraryName");
                String name=json.optString("name",library);
                boolean arm=panvk(name,library);
                if (json.has("schemaVersion") ? json.getInt("schemaVersion")!=1 : !arm)
                    throw new IOException("Unsupported driver package schema");
                if (arm) requirePanvk();
                int minApi=arm && !json.has("minApi") ? 35 : json.getInt("minApi");
                return new DriverArchive.Metadata(arm ? name : json.getString("name"),
                    library,arm ? Math.max(35,minApi) : minApi);
            });
        }
        select(context,"custom:"+result.id); return result;
    }
    /** Delete precisely the imports that were shown in the confirmation. */
    public static synchronized void remove(Context context,List<String> ids) throws IOException {
        if (!supported(context) || ids.isEmpty()) throw new IOException("Invalid driver request");
        File store=root(context);
        Set<String> targets=new LinkedHashSet<>(ids);
        for (String id:targets) DriverArchive.read(store,id,Build.VERSION.SDK_INT);
        String active=context.getSharedPreferences("gow3",Context.MODE_PRIVATE).getString("gpu_driver","auto");
        // Commit before unlinking. Auto selects the bundled driver on Adreno.
        if (active.startsWith("custom:") && targets.contains(active.substring(7)))
            select(context,"auto");
        for (String id:targets) DriverArchive.remove(store,id);
    }
    public static String error(Context context,Exception error) {
        int message=R.string.gpu_driver_invalid;
        if (error instanceof DriverArchive.Rejected) {
            DriverArchive.Reason reason=((DriverArchive.Rejected)error).reason;
            if (reason==DriverArchive.Reason.WRONG_ABI) message=R.string.gpu_driver_wrong_abi;
            if (reason==DriverArchive.Reason.NEWER_ANDROID) message=R.string.gpu_driver_newer_android;
        }
        return context.getString(message);
    }
    private static DriverArchive.Installed bundledPanvk(Context context) throws Exception {
        File store=root(context);
        try {
            DriverArchive.Installed cached=DriverArchive.read(store,PANVK_SHA256,Build.VERSION.SDK_INT);
            DriverArchive.validateLibrary(cached.library);
            return cached;
        } catch (IOException unavailable) {
            if (new File(store,PANVK_SHA256).isDirectory()) DriverArchive.remove(store,PANVK_SHA256);
        }
        try (InputStream input=context.getAssets().open("drivers/PanVK-android-v3.2-universal-2a9358a.zip")) {
            return DriverArchive.install(store,input,Build.VERSION.SDK_INT,file -> {
                JSONObject json=new JSONObject(new String(Files.readAllBytes(file.toPath()),StandardCharsets.UTF_8));
                if (json.has("schemaVersion") && json.getInt("schemaVersion")!=1)
                    throw new IOException("Unsupported PanVK metadata");
                int api=json.has("minApi") ? Math.max(35,json.getInt("minApi")) : 35;
                return new DriverArchive.Metadata("PanVK 3.2 Mali",json.getString("libraryName"),api);
            },PANVK_SHA256);
        }
    }

    /** Explicit choices never fall back to a different driver after a load failure. */
    public static synchronized void configureEnvironment(Context context,Map<String,String> environment) throws IOException {
        String selection=selected(context);
        environment.remove("GOW3_CUSTOM_VULKAN_DRIVER"); environment.remove("GOW3_VULKAN_DRIVER");
        if ("auto".equals(selection) && eligible()) {
            try {
                DriverArchive.Installed candidate=bundledPanvk(context);
                DriverArchive.validateLibrary(candidate.library);
                environment.put("GOW3_CUSTOM_VULKAN_DRIVER",candidate.library.getAbsolutePath());
                environment.put("GOW3_BIONIC_DRIVER","custom");
                return;
            } catch (Exception damaged) {
                android.util.Log.w("GOW2018","Bundled PanVK unavailable, selecting system Vulkan",damaged);
                environment.put("GOW3_BIONIC_DRIVER","system");
                return;
            }
        }
        if (selection.startsWith("custom:")) {
            DriverArchive.Installed driver=DriverArchive.read(root(context),selection.substring(7),Build.VERSION.SDK_INT);
            if (PANVK_SHA256.equals(driver.id) || panvk(driver.name,driver.library.getName()))
                requirePanvk();
            DriverArchive.validateLibrary(driver.library);
            environment.put("GOW3_BIONIC_DRIVER","custom");
            environment.put("GOW3_CUSTOM_VULKAN_DRIVER",driver.library.getAbsolutePath());
        } else {
            if (!Arrays.asList("auto","gen8","adreno7xx","system").contains(selection)) throw new IOException("Invalid driver selection");
            environment.put("GOW3_BIONIC_DRIVER",selection);
        }
    }
}
