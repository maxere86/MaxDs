package io.github.maxere86.larpds

import java.io.File
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.util.zip.ZipEntry
import java.util.zip.ZipException
import java.util.zip.ZipInputStream
import java.util.zip.ZipOutputStream

/** La partida de un juego de 3DS es una carpeta ("00000001" y su ficha): se pasa de un sitio a otro en un .zip. */
object Partida3ds {
    fun hay(carpeta: File) = File(carpeta, "00000001").walkTopDown().any { it.isFile }

    fun exportar(carpeta: File, salida: OutputStream) = ZipOutputStream(salida).use { z ->
        carpeta.walkTopDown().filter { it.isFile }.forEach { f ->
            z.putNextEntry(ZipEntry(f.relativeTo(carpeta).invariantSeparatorsPath).apply { time = f.lastModified() })
            f.inputStream().use { it.copyTo(z) }
            z.closeEntry()
        }
    }

    /**
     * Sirve lo que sale de [exportar] y también un .zip hecho en el PC con la carpeta del juego, esté a la altura que esté.
     * Devuelve false si el .zip no tiene una partida; la de antes queda en "data.anterior".
     */
    fun importar(entrada: InputStream, carpeta: File): Boolean {
        val nueva = File(carpeta.path + ".tmp")
        nueva.deleteRecursively()
        var total = 0L
        try {
            ZipInputStream(entrada.buffered()).use { z ->
                while (true) {
                    val e = z.nextEntry ?: break
                    val partes = e.name.replace('\\', '/').split('/').filter { it.isNotEmpty() && it != "." }
                    val desde = partes.indexOfFirst { it == "00000001" || it == "00000001.metadata" }
                    if (e.isDirectory || desde < 0 || ".." in partes) continue
                    val f = File(nueva, partes.drop(desde).joinToString("/"))
                    f.parentFile!!.mkdirs()
                    f.outputStream().use { s ->
                        val b = ByteArray(1 shl 16)
                        while (true) {
                            val n = z.read(b)
                            if (n < 0) break
                            total += n
                            if (total > 512L shl 20) throw IOException("demasiado grande")
                            s.write(b, 0, n)
                        }
                    }
                }
            }
        } catch (_: ZipException) { nueva.deleteRecursively(); return false
        } catch (e: IOException) { nueva.deleteRecursively(); throw e }
        if (!hay(nueva)) { nueva.deleteRecursively(); return false }
        if (carpeta.exists()) {
            val vieja = File(carpeta.path + ".anterior")
            vieja.deleteRecursively()
            if (!carpeta.renameTo(vieja)) throw IOException("no se pudo apartar")
        }
        if (!nueva.renameTo(carpeta)) throw IOException("no se pudo poner")
        return true
    }
}
