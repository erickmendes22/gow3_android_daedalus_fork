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
        if ("gsr720q".equals(raw) || "gsr1080q".equals(raw)) return "q";
        if ("gsr720p".equals(raw) || "gsr1080p".equals(raw)) return "p";
        if ("fsr720q".equals(raw) || "fsr1080q".equals(raw)) return "fq";
        if ("fsr720p".equals(raw) || "fsr1080p".equals(raw)) return "fp";
        if ("fsr720b".equals(raw)) return "fb";
        if ("fsr720e".equals(raw)) return "fe";
        return "off";
    }
    public static String encode(String output, String quality) {
        if ("fq".equals(quality) || "fp".equals(quality) || "fb".equals(quality) || "fe".equals(quality)) {
            if ("720p".equals(output)) return "fsr720"+quality.substring(1);
            if ("native".equals(output)) return "fp".equals(quality) ? "fsr1080p" : "fsr1080q";
        }
        if (!"q".equals(quality) && !"p".equals(quality)) return output;
        if ("720p".equals(output)) return "gsr720"+quality;
        if ("native".equals(output)) return "gsr1080"+quality;
        return output;
    }
}
