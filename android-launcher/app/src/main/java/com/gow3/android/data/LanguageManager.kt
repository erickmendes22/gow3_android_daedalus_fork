package com.gow3.android.data

import android.content.Context
import android.content.res.Resources
import java.util.Locale

/** Explicit EN/PT-BR or follow the device language, with English fallback. */
internal object LanguageManager {
    const val PREF_NAME = "gow3"
    const val KEY_LANGUAGE = "language"
    const val FOLLOW_SYSTEM = "system"
    const val ZH = "zh"
    const val EN = "en"
    const val PT = "pt"
    fun read(context: Context): String = when (
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE).getString(KEY_LANGUAGE, FOLLOW_SYSTEM)
    ) {
        PT -> PT
        EN -> EN
        FOLLOW_SYSTEM -> FOLLOW_SYSTEM
        else -> EN
    }
    fun set(context: Context, value: String) {
        if (value in listOf(FOLLOW_SYSTEM, EN, PT))
            context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
                .edit().putString(KEY_LANGUAGE, value).apply()
    }
    fun resolve(context: Context): Locale = when (read(context)) {
        PT -> Locale("pt", "BR")
        FOLLOW_SYSTEM -> if (Resources.getSystem().configuration.locales[0].language == "pt")
            Locale("pt", "BR") else Locale.ENGLISH
        else -> Locale.ENGLISH
    }
}
