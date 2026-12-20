package com.anu.notify

import android.content.Context

data class AppDef(val label: String, val pkgs: List<String>, val default: Boolean)

object Prefs {
    val APPS = listOf(
        AppDef("WhatsApp", listOf("com.whatsapp", "com.whatsapp.w4b"), true),
        AppDef("Instagram", listOf("com.instagram.android"), true),
        AppDef("Telegram", listOf("org.telegram.messenger", "org.telegram.messenger.web"), false),
        AppDef("Messenger", listOf("com.facebook.orca"), false),
        AppDef("Snapchat", listOf("com.snapchat.android"), false),
        AppDef("Gmail", listOf("com.google.android.gm"), false),
        AppDef("SMS", listOf("com.google.android.apps.messaging", "com.samsung.android.messaging", "com.android.mms"), true)
    )

    private fun sp(c: Context) = c.getSharedPreferences("anu", Context.MODE_PRIVATE)

    fun enabled(c: Context, a: AppDef) = sp(c).getBoolean("app_" + a.label, a.default)
    fun setEnabled(c: Context, a: AppDef, on: Boolean) = sp(c).edit().putBoolean("app_" + a.label, on).apply()

    fun callAlert(c: Context) = sp(c).getBoolean("call", true)
    fun setCallAlert(c: Context, on: Boolean) = sp(c).edit().putBoolean("call", on).apply()

    fun labelFor(c: Context, pkg: String): String? {
        val a = APPS.firstOrNull { pkg in it.pkgs } ?: return null
        return if (enabled(c, a)) a.label else null
    }
}
