package ro.cobrabm.fexdroid;

/** The UI exposes two selectors. Keep one atomic preset for warmup and gameplay. */
public final class Resolution2018 {
    private Resolution2018() {}
    public static String output(String raw) {
        if (raw == null) return "720p";
        switch (raw) {
            case "640x360": case "360p": return "360p";
            case "960x540": case "540p": return "540p";
            case "native": case "1080p": case "1920x1080":
            case "fsr1080p": case "fsr1080q": case "gsr1080q": case "gsr1080p": return "native";
            default: return "720p";
        }
    }
    public static String quality(String raw) {
        if ("gsr720q".equals(raw) || "gsr1080q".equals(raw) ||
            "fsr720q".equals(raw) || "fsr1080q".equals(raw)) return "q";
        if ("gsr720p".equals(raw) || "gsr1080p".equals(raw) ||
            "fsr720p".equals(raw) || "fsr1080p".equals(raw)) return "p";
        return "off";
    }
    public static String dimensions(String raw) {
        String out=output(raw),preset=quality(raw);
        boolean full="native".equals(out);
        String target=full?"1920×1080":"540p".equals(out)?"960×540":"360p".equals(out)?"640×360":"1280×720";
        if ("off".equals(preset)) return target;
        String input="q".equals(preset)?(full?"1280×720":"960×540"):(full?"960×540":"640×360");
        return input+" → "+target;
    }
    public static int[] presets(String output) {
        if ("720p".equals(output)) return new int[]{com.gow3.android.R.string.param_option_off,
            com.gow3.android.R.string.gow_gsr720q,com.gow3.android.R.string.gow_gsr720p};
        if ("native".equals(output)) return new int[]{com.gow3.android.R.string.param_option_off,
            com.gow3.android.R.string.gow_gsr1080q,com.gow3.android.R.string.gow_gsr1080p};
        return new int[]{com.gow3.android.R.string.param_option_off};
    }
    public static String encode(String output, String quality) {
        if (!"q".equals(quality) && !"p".equals(quality)) return output;
        if ("720p".equals(output)) return "gsr720"+quality;
        if ("native".equals(output)) return "gsr1080"+quality;
        return output;
    }
}
