package com.gow3.android.data

import android.content.Context
import java.util.Locale

/**
 * 启动器语言设置：跟随系统 / 简体中文 / English。
 *
 * 读 `SharedPreferences`（`gow3` key `language`）得到覆盖值（`system`/`zh`/`en`），
 * 再解析出应注入 Activity 的 `Locale`。`system` 表示跟随设备系统语言，其余为固定
 * 覆盖。`MainActivity.attachBaseContext` 与 About 页语言入口都依赖它。
 */
internal object LanguageManager {
    const val PREF_NAME = "gow3"
    const val KEY_LANGUAGE = "language"
    const val FOLLOW_SYSTEM = "system"
    const val ZH = "zh"
    const val EN = "en"
    const val PT = "pt"

    /** 读取持久化的语言覆盖值；未设置时返回 [FOLLOW_SYSTEM]。 */
    const val ES = "es"
    fun read(context: Context): String = context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
        .getString(KEY_LANGUAGE, FOLLOW_SYSTEM)?.takeIf { it in setOf(PT, EN, ES, ZH) } ?: FOLLOW_SYSTEM

    /** 持久化语言覆盖值。 */
    fun set(context: Context, value: String) {
        context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
            .edit().putString(KEY_LANGUAGE, value).apply()
    }

    /** 解析当前生效的 Locale：`system` 跟随设备系统语言，其余为固定覆盖。 */
    @JvmStatic
    fun resolve(context: Context): Locale {
        val language = when (val selected = read(context)) {
            FOLLOW_SYSTEM -> android.content.res.Resources.getSystem().configuration.locales[0].language
            else -> selected
        }
        return when (language) {
            PT -> Locale("pt","BR")
            ES -> Locale("es","MX")
            ZH -> Locale.SIMPLIFIED_CHINESE
            else -> Locale.ENGLISH
        }
    }

    @JvmStatic
    fun gameLanguage(context: Context): String {
        val prefs = context.getSharedPreferences(PREF_NAME, Context.MODE_PRIVATE)
        val override = prefs.getString("game_language","auto")
        if (override in listOf("17","7","1","2","20","3","4","5","8","0","11"))
            return requireNotNull(override)
        val base = prefs.getString("game_dir",null)
        val update = prefs.getString("update_dir",null)
        return when (resolve(context).language) {
            PT -> GameSfo.portugueseLanguage(base,update)
            ES -> if (GameSfo.title(base) == "CUSA07408") "20" else "3"
            ZH -> "11"
            else -> "1"
        }
    }

}
