package io.github.maxere86.larpds

import android.content.Context
import android.net.Uri
import android.provider.OpenableColumns
import java.io.File
import java.io.FileInputStream
import java.io.IOException
import java.nio.ByteBuffer
import java.nio.channels.FileChannel

/** Archivos .cia (juegos, actualizaciones y DLC de 3DS) y lo que ya hay instalado. Lo mismo que app/library.cpp en Windows. */
object Cia {
    const val JUEGO = "00040000"
    const val ACTUALIZACION = "0004000e"
    const val DLC = "0004008c"

    private fun trozo(c: FileChannel, pos: Long, largo: Int): ByteArray {
        val b = ByteBuffer.allocate(largo)
        while (b.hasRemaining()) if (c.read(b, pos + b.position()) < 0) throw IOException("corto")
        return b.array()
    }
    private fun le16(b: ByteArray, i: Int) = (b[i].toInt() and 255) or ((b[i + 1].toInt() and 255) shl 8)
    private fun le32(b: ByteArray, i: Int) = le16(b, i).toLong() or (le16(b, i + 2).toLong() shl 16)
    private fun be16(b: ByteArray, i: Int) = ((b[i].toInt() and 255) shl 8) or (b[i + 1].toInt() and 255)
    /** Tamaño de la firma del .tmd según su tipo: RSA-4096, RSA-2048 o ECDSA. */
    private fun firma(tipo: Byte) = when ((tipo.toInt() and 255) % 3) { 0 -> 0x240; 1 -> 0x140; else -> 0x80 }

    /** Número de título de un .cia en 16 cifras, o null si no lo es. */
    fun titulo(c: FileChannel): String? = try {
        val h = trozo(c, 0, 0x20)
        fun hueco(n: Long) = (n + 63) and 63L.inv()
        val tmd = hueco(le32(h, 0)) + hueco(le32(h, 8)) + hueco(le32(h, 12)) // cabecera, certificados y ticket
        trozo(c, tmd + firma(trozo(c, tmd, 4)[3]) + 0x4C, 8).joinToString("") { "%02x".format(it) }.takeIf { it.startsWith("0004") }
    } catch (_: Exception) { null }

    // ---------------------------------------------------------------- Lo instalado
    private class Tmd(val version: Int, val contenidos: List<Pair<String, Int>>)

    /** Vale el .tmd de número más alto, como en Azahar. */
    private fun tmd(carpeta: File): Tmd? = try {
        carpeta.listFiles { f -> f.extension.equals("tmd", true) }?.maxByOrNull { it.name }?.readBytes()?.let { d ->
            val p = firma(d[3])
            Tmd(be16(d, p + 0x9C), (0 until be16(d, p + 0x9E)).map { p + 0x9C4 + it * 0x30 }.filter { it + 0x30 <= d.size }
                .map { o -> (0..3).joinToString("") { "%02x".format(d[o + it]) } + ".app" to be16(d, o + 4) })
        }
    } catch (_: Exception) { null }

    fun carpeta(a: Ajustes, tipo: String, id: String) = File(a.titulos3ds, "$tipo/${id.takeLast(8).lowercase()}/content")

    /** El programa de cada juego instalado, con su número. */
    fun instalados(a: Ajustes): List<Pair<File, String>> = File(a.titulos3ds, JUEGO).listFiles().orEmpty().mapNotNull { d ->
        val dir = File(d, "content")
        val programa = tmd(dir)?.contenidos?.firstOrNull { it.second == 0 }?.first ?: return@mapNotNull null
        File(dir, programa).takeIf { it.isFile }?.let { it to JUEGO + d.name }
    }

    class Versiones(val juego: String?, val actualizacion: String?, val dlc: String?)

    private fun numero(v: Int) = "${v shr 10}.${v shr 4 and 63}.${v and 15} (v$v)"

    fun versiones(ctx: Context, a: Ajustes, b: Biblioteca, j: Juego): Versiones {
        val original = ctx.getString(R.string.version_original)
        if (!j.n3ds) {
            val rev = try { b.cabecera(j)[0x1E].toInt() and 255 } catch (_: Exception) { return Versiones(null, null, null) }
            return Versiones(if (rev == 0) "Rev 0 ($original)" else "Rev $rev", null, null)
        }
        var base = -1
        var mayor = -1
        try {
            ctx.contentResolver.openFileDescriptor(Uri.parse(j.uri), "r")!!.use { fd ->
                FileInputStream(fd.fileDescriptor).channel.use { c ->
                    var pos = 0L
                    var h = trozo(c, 0, 0x200)
                    if (String(h, 0x100, 4, Charsets.ISO_8859_1) == "NCSD") {
                        base = le16(trozo(c, 0x310, 2), 0)
                        pos = le32(h, 0x120) * (0x200L shl h[0x18E].toInt())
                        h = trozo(c, pos, 0x200)
                    }
                    if (String(h, 0x100, 4, Charsets.ISO_8859_1) == "NCCH" && h[0x18F].toInt() and 4 != 0 && le32(h, 0x180) != 0L)
                        mayor = le16(trozo(c, pos + 0x20E, 2), 0)
                }
            }
        } catch (_: Exception) { }
        if (j.instalado) base = tmd(carpeta(a, JUEGO, j.id3ds))?.version ?: -1
        val juego = when {
            base <= 0 && mayor > 0 -> ctx.getString(R.string.version_aproximada, mayor) // se pierde al pasar de .cia a .cci
            base == 0 -> "${numero(0)}, $original"
            base > 0 -> numero(base)
            else -> null
        }
        if (j.id3ds.isEmpty()) return Versiones(juego, null, null)
        fun puesto(dir: File, t: Tmd) = t.contenidos.filter { (n, _) -> File(dir, n).exists() || dir.listFiles().orEmpty().any { it.isDirectory && File(it, n).exists() } }
        val dirAct = carpeta(a, ACTUALIZACION, j.id3ds)
        val act = tmd(dirAct)?.takeIf { puesto(dirAct, it).isNotEmpty() }?.let { numero(it.version) }
        val dirDlc = carpeta(a, DLC, j.id3ds)
        val dlc = tmd(dirDlc)?.let { t ->
            val hay = puesto(dirDlc, t)
            if (hay.isEmpty()) null else ctx.getString(R.string.version_paquetes, hay.count { it.second != 0 }, t.contenidos.count { it.second != 0 })
        }
        return Versiones(juego, act, dlc)
    }

    // ---------------------------------------------------------------- Instalar
    fun nombre(ctx: Context, uri: Uri): String = try {
        ctx.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { if (it.moveToFirst()) it.getString(0) else null }
    } catch (_: Exception) { null } ?: uri.lastPathSegment ?: "?"

    /** Instala un .cia. Devuelve su número de título (o null) y qué pasó. El archivo original no se toca. */
    fun instalar(ctx: Context, a: Ajustes, uri: Uri): Pair<String?, Int> {
        val (id, resultado) = try {
            ctx.contentResolver.openFileDescriptor(uri, "r")!!.use { fd ->
                if (fd.statSize < 0x200) return null to R.string.error_nube
                // Sin cerrar el canal: cerraría también `fd`.
                val id = titulo(FileInputStream(fd.fileDescriptor).channel) ?: return null to R.string.cia_invalido
                if (a.partidas.usableSpace < fd.statSize + (100L shl 20)) return id to R.string.cia_espacio
                id to Motor.instalar(fd.dup().detachFd(), a.sistema.path, a.partidas.path, a.opcionesInstalar())
            }
        } catch (_: Exception) { return null to R.string.cia_abrir }
        if (resultado == -3) carpeta(a, id.take(8), id).deleteRecursively() // se dejó de poder leer: quedó a medias
        return id to when (resultado) {
            0 -> when (id.take(8)) { JUEGO -> R.string.cia_juego; ACTUALIZACION -> R.string.cia_actualizacion; DLC -> R.string.cia_dlc; else -> R.string.cia_otro }
            1, 2, -3 -> R.string.cia_abrir
            3 -> R.string.cia_cancelado
            5 -> R.string.cia_cifrado
            -1 -> R.string.error_nucleo3ds
            -2 -> R.string.cia_ocupado
            else -> R.string.cia_invalido
        }
    }
    val bien = setOf(R.string.cia_juego, R.string.cia_actualizacion, R.string.cia_dlc, R.string.cia_otro)
}
