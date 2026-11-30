package ro.cobrabm.fexdroid;

import android.content.Context;
import android.content.SharedPreferences;

/** Shared persistent setting; existing installs keep their action layout. */
public final class ControllerStyle {
    public static final String ACTIONS="actions", CLASSIC="classic";
    public static final String KEY="controller_style";
    public static String read(Context context) {
        return normalize(context.getSharedPreferences("gow3",Context.MODE_PRIVATE)
                .getString(KEY,ACTIONS));
    }
    static String normalize(String value) { return CLASSIC.equals(value)?CLASSIC:ACTIONS; }
    public static boolean set(Context context,String value) {
        if (!CLASSIC.equals(value) && !ACTIONS.equals(value)) return false;
        return context.getSharedPreferences("gow3",Context.MODE_PRIVATE).edit()
                .putString(KEY,value).commit();
    }
    private ControllerStyle() {}
}
