package ro.cobrabm.fexdroid;

import java.util.LinkedHashMap;
import java.util.Map;

/** fps_limit is the only user choice. Engine and presentation are derived. */
public final class FpsSelection {
    public static String selected(String limit,String legacyEngine) {
        String value="0".equals(limit)?legacyEngine:limit;
        return value!=null && value.matches("30|60|120|240")?value:"60";
    }
    public static String selected(Map<String,String> values) {
        return selected(values.get("fps_limit"),values.get("engine_fps"));
    }
    public static Map<String,String> settings(String value) {
        String target=selected(value,null);
        Map<String,String> result=new LinkedHashMap<>();
        result.put("fps_limit",target);
        result.put("engine_fps","30".equals(target)?"60":target);
        result.put("vsync","0");
        return result;
    }
    private FpsSelection() {}
}
