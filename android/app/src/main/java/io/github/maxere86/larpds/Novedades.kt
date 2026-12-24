package io.github.maxere86.larpds

import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageInstaller
import android.os.Build
import org.json.JSONArray
import java.io.File
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest

/** Una versión de la app más nueva que esta, publicada en GitHub (Releases). Solo se pregunta: no se envía nada de la persona. */
class Novedad(val version: String, val notas: String, val url: String, val tamano: Long, val sha256: String) {
    companion object {
        private val NOMBRE = Regex("larpDs-android-(\\d+(?:\\.\\d+)+)\\.apk")

        fun mayor(a: String, b: String): Boolean {
            val x = a.split('.').map { it.toIntOrNull() ?: 0 }; val y = b.split('.').map { it.toIntOrNull() ?: 0 }
            for (i in 0 until maxOf(x.size, y.size)) { val d = x.getOrElse(i) { 0 } - y.getOrElse(i) { 0 }; if (d != 0) return d > 0 }
            return false
        }

        private fun conectar(url: String): HttpURLConnection {
            if (!url.startsWith("https://") && !url.startsWith("http://10.0.2.2")) throw IOException("sin cifrar")
            val con = URL(url).openConnection() as HttpURLConnection
            con.connectTimeout = 15_000
            con.readTimeout = 30_000
            con.setRequestProperty("User-Agent", "larpDs")
            if (con.responseCode != 200) { con.disconnect(); throw IOException("respuesta ${con.responseCode}") }
            return con
        }

        /** La más nueva que esta, o null. Las versiones de Windows van en la misma página: solo cuentan las que traen un .apk. */
        fun buscar(): Novedad? {
            val con = conectar("${BuildConfig.NOVEDADES}/releases?per_page=20")
            val lista = JSONArray(try { con.inputStream.use { String(it.readBytes()) } } finally { con.disconnect() })
            var mejor: Novedad? = null
            for (i in 0 until lista.length()) {
                val r = lista.getJSONObject(i)
                if (r.optBoolean("draft") || r.optBoolean("prerelease")) continue
                val archivos = r.optJSONArray("assets") ?: continue
                for (k in 0 until archivos.length()) {
                    val f = archivos.getJSONObject(k)
                    val v = NOMBRE.matchEntire(f.optString("name"))?.groupValues?.get(1) ?: continue
                    if (mayor(v, mejor?.version ?: BuildConfig.VERSION_NAME))
                        mejor = Novedad(v, r.optString("body").replace("\r", "").take(3000), f.getString("browser_download_url"), f.optLong("size"),
                            f.optString("digest").removePrefix("sha256:"))
                }
            }
            return mejor
        }
    }

    /** Descarga el .apk y comprueba que llegó entero y que es esta misma app. */
    fun descargar(ctx: Context, avance: (Float) -> Boolean): File {
        val dir = File(ctx.cacheDir, "novedad").apply { deleteRecursively(); mkdirs() }
        val apk = File(dir, "larpDs.apk")
        val suma = MessageDigest.getInstance("SHA-256")
        val con = conectar(url)
        try {
            val total = tamano.takeIf { it > 0 } ?: con.contentLengthLong
            con.inputStream.use { e -> apk.outputStream().use { s ->
                val b = ByteArray(1 shl 16)
                var van = 0L
                while (true) {
                    val n = e.read(b)
                    if (n < 0) break
                    s.write(b, 0, n); suma.update(b, 0, n); van += n
                    if (!avance(if (total > 0) van.toFloat() / total else 0f)) throw InterruptedException()
                }
                if (tamano > 0 && van != tamano) throw IOException("incompleto")
            } }
        } finally { con.disconnect() }
        if (sha256.isNotEmpty() && !sha256.equals(suma.digest().joinToString("") { "%02x".format(it) }, true)) throw IOException("no coincide")
        if (ctx.packageManager.getPackageArchiveInfo(apk.path, 0)?.packageName != ctx.packageName) throw IOException("otra app")
        return apk
    }

    /** Se lo pasa a Android, que pide permiso y solo lo acepta si lleva la misma firma. `alFallar` recibe el motivo de Android. */
    fun instalar(ctx: Context, apk: File, alFallar: (Int) -> Unit) {
        val app = ctx.applicationContext
        val aviso = "${app.packageName}.INSTALACION"
        val oyente = object : BroadcastReceiver() {
            override fun onReceive(c: Context, i: Intent) {
                val estado = i.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE)
                if (estado == PackageInstaller.STATUS_PENDING_USER_ACTION) {
                    @Suppress("DEPRECATION")
                    val pregunta = i.getParcelableExtra<Intent>(Intent.EXTRA_INTENT)
                    if (pregunta != null) ctx.startActivity(pregunta)
                    return
                }
                app.unregisterReceiver(this)
                apk.delete()
                if (estado != PackageInstaller.STATUS_SUCCESS) alFallar(estado)
            }
        }
        if (Build.VERSION.SDK_INT >= 33) app.registerReceiver(oyente, IntentFilter(aviso), Context.RECEIVER_NOT_EXPORTED)
        else @Suppress("UnspecifiedRegisterReceiverFlag") app.registerReceiver(oyente, IntentFilter(aviso))
        try {
            val gestor = app.packageManager.packageInstaller
            val id = gestor.createSession(PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL).apply { setAppPackageName(app.packageName) })
            gestor.openSession(id).use { s ->
                s.openWrite("larpDs", 0, apk.length()).use { salida -> apk.inputStream().use { it.copyTo(salida) }; s.fsync(salida) }
                val marcas = PendingIntent.FLAG_UPDATE_CURRENT or if (Build.VERSION.SDK_INT >= 31) PendingIntent.FLAG_MUTABLE else 0
                s.commit(PendingIntent.getBroadcast(app, id, Intent(aviso).setPackage(app.packageName), marcas).intentSender)
            }
        } catch (e: Exception) { app.unregisterReceiver(oyente); throw e }
    }
}
