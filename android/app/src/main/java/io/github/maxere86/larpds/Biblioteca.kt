package io.github.maxere86.larpds

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.net.Uri
import android.provider.DocumentsContract
import android.provider.DocumentsContract.Document
import org.json.JSONArray
import org.json.JSONObject
import java.io.DataInputStream
import java.io.File
import java.io.FileInputStream
import java.io.IOException
import java.io.InputStream
import java.net.HttpURLConnection
import java.net.URL
import java.nio.ByteBuffer
import java.nio.channels.FileChannel
import java.util.zip.ZipInputStream

/** Un juego de la carpeta elegida. */
data class Juego(
    val uri: String,
    /** Nombre del .nds (el de dentro, si es un .zip): da nombre a la partida, igual que en el PC. */
    val archivo: String,
    val titulo: String,
    val codigo: String,
    val tamano: Long,
    val zip: Boolean,
    val n3ds: Boolean = false,
    /** Número de título de 3DS en 16 cifras hexadecimales: da nombre a la carpeta de su partida. */
    val id3ds: String = "",
) {
    /** Instalado desde un .cia. */
    val instalado get() = uri.startsWith("file:")
    /** Una misma clave de portada en DS y en 3DS es de juegos distintos. */
    val portada get() = if (n3ds && codigo.isNotEmpty()) "3ds-$codigo" else codigo
}

class Biblioteca(private val ctx: Context, private val ajustes: Ajustes) {
    private val indice = File(ctx.filesDir, "biblioteca.json")
    private val iconos = File(ctx.filesDir, "iconos").apply { mkdirs() }
    private val portadas = File(ctx.filesDir, "portadas").apply { mkdirs() }

    /** La lista de la última vez, para enseñarla al instante. */
    fun guardada(): List<Juego> = try {
        val a = JSONArray(indice.readText())
        List(a.length()) { a.getJSONObject(it) }.map {
            Juego(it.getString("uri"), it.getString("archivo"), it.getString("titulo"), it.getString("codigo"),
                it.getLong("tamano"), it.getBoolean("zip"), it.optBoolean("n3ds"), it.optString("id3ds"))
        }
    } catch (_: Exception) { emptyList() }

    /** Recorre la carpeta. Lanza una excepción si ya no hay permiso. */
    fun buscar(carpeta: Uri): List<Juego> {
        val conocidos = guardada().associateBy { it.uri }
        val juegos = mutableListOf<Juego>()
        val pendientes = ArrayDeque(listOf(DocumentsContract.getTreeDocumentId(carpeta)))
        while (pendientes.isNotEmpty()) {
            val hijos = DocumentsContract.buildChildDocumentsUriUsingTree(carpeta, pendientes.removeFirst())
            val cursor = ctx.contentResolver.query(hijos, arrayOf(Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME,
                Document.COLUMN_MIME_TYPE, Document.COLUMN_SIZE), null, null, null) ?: throw IOException("sin acceso")
            cursor.use { c ->
                while (c.moveToNext()) {
                    val id = c.getString(0)
                    val nombre = c.getString(1) ?: continue
                    if (c.getString(2) == Document.MIME_TYPE_DIR) { pendientes += id; continue }
                    val ext = nombre.substringAfterLast('.', "").lowercase()
                    if (ext != "nds" && ext != "zip" && ext !in DE_3DS) continue
                    val uri = DocumentsContract.buildDocumentUriUsingTree(carpeta, id).toString()
                    val tamano = c.getLong(3)
                    val juego = conocidos[uri]?.takeIf { it.tamano == tamano } ?: if (ext in DE_3DS) leer3ds(uri, nombre, tamano, ext) else leer(uri, nombre, tamano, ext == "zip")
                    if (juego != null) juegos += juego
                }
            }
        }
        // Los instalados desde un .cia. Todos se llaman "00000000.app": da nombre a sus archivos el número, como en Windows.
        for ((programa, id) in Cia.instalados(ajustes)) {
            val uri = Uri.fromFile(programa).toString()
            val tamano = programa.length()
            juegos += conocidos[uri]?.takeIf { it.tamano == tamano } ?: leer3ds(uri, "3DS ${id.uppercase()}.app", tamano, "app")
        }
        juegos.sortBy { it.titulo.lowercase() }
        indice.writeText(JSONArray(juegos.map {
            JSONObject().put("uri", it.uri).put("archivo", it.archivo).put("titulo", it.titulo)
                .put("codigo", it.codigo).put("tamano", it.tamano).put("zip", it.zip)
                .put("n3ds", it.n3ds).put("id3ds", it.id3ds)
        }).toString())
        return juegos
    }

    private fun leer(uri: String, nombre: String, tamano: Long, zip: Boolean): Juego? = try {
        ctx.contentResolver.openInputStream(Uri.parse(uri))!!.buffered().use { entrada ->
            if (zip) {
                val z = ZipInputStream(entrada)
                val dentro = entradaNds(z) ?: return null // un .zip de otra cosa
                leerCabecera(uri, dentro, tamano, true, z)
            } else leerCabecera(uri, nombre, tamano, false, entrada)
        }
    } catch (_: Exception) {
        if (zip) null else Juego(uri, nombre, sinExtension(nombre), "", tamano, false)
    }

    /** Código, título e icono que trae el propio juego (igual que app/rom_info.cpp en Windows). */
    private fun leerCabecera(uri: String, archivo: String, tamano: Long, zip: Boolean, entrada: InputStream): Juego {
        val d = DataInputStream(entrada)
        val cab = ByteArray(0x200).also { d.readFully(it) }
        val codigo = String(cab, 0x0C, 4, Charsets.US_ASCII).takeIf { c -> c.all { it in 'A'..'Z' || it in '0'..'9' } } ?: ""
        var titulo = sinExtension(archivo)
        val pos = u32(cab, 0x68)
        if (pos >= 0x200) try {
            var falta = pos - 0x200
            while (falta > 0) {
                val n = d.skip(falta)
                if (n > 0) falta -= n else { d.readByte(); falta-- }
            }
            val b = ByteArray(0x840).also { d.readFully(it) }
            val lineas = (textoBanner(b, 0x740).ifEmpty { textoBanner(b, 0x340) }).lines().map { it.trim() }.filter { it.isNotEmpty() }
            // El nombre viene en una o dos líneas y la última es la compañía.
            if (lineas.isNotEmpty()) titulo = if (lineas.size >= 3) "${lineas[0]} ${lineas[1]}" else lineas[0]
            guardarIcono(b, archivoIcono(uri))
        } catch (_: IOException) { }
        return Juego(uri, archivo, titulo, codigo, tamano, zip)
    }

    /** Lo mismo con un juego de 3DS. Cifrado o comprimido no trae nada legible: queda el nombre del archivo. */
    private fun leer3ds(uri: String, nombre: String, tamano: Long, ext: String): Juego {
        val juego = Juego(uri, nombre, sinExtension(nombre), "", tamano, zip = false, n3ds = true)
        return try {
            ctx.contentResolver.openFileDescriptor(Uri.parse(uri), "r")!!.use { fd ->
                FileInputStream(fd.fileDescriptor).channel.use { leerNcch(it, juego, ext) }
            }
        } catch (_: Exception) { juego }
    }

    private fun trozo(c: FileChannel, pos: Long, largo: Int): ByteArray {
        val b = ByteBuffer.allocate(largo)
        while (b.hasRemaining()) if (c.read(b, pos + b.position()) < 0) throw IOException("corto")
        return b.array()
    }

    private fun leerNcch(c: FileChannel, juego: Juego, ext: String): Juego {
        fun marca(b: ByteArray, m: String) = String(b, 0x100, 4, Charsets.ISO_8859_1) == m
        var base = 0L
        var h = trozo(c, 0, 0x200)
        if (ext == "3dsx") {
            val pos = u32(h, 0x20)
            return if (u16(h, 4) <= 0x20 || pos == 0L) juego else juego.copy(titulo = leerSmdh(trozo(c, pos, SMDH), juego.uri) ?: juego.titulo)
        }
        if (marca(h, "NCSD")) { // un cartucho: el juego es su primera partición
            base = u32(h, 0x120) * (0x200L shl h[0x18E].toInt())
            h = trozo(c, base, 0x200)
        }
        if (!marca(h, "NCCH")) return juego
        val id = "%08x%08x".format(u32(h, 0x11C), u32(h, 0x118))
        val producto = String(h, 0x150, 16, Charsets.ISO_8859_1).substringBefore('\u0000') // CTR-P-AJRE
        val con = juego.copy(id3ds = id, codigo = if (producto.length >= 10 && (producto.startsWith("CTR-") || producto.startsWith("KTR-"))) producto.substring(6, 10) else "")
        val exefs = base + u32(h, 0x1A0) * (0x200L shl h[0x18E].toInt())
        val indice = trozo(c, exefs, 0xA0)
        for (i in 0 until 10) if (String(indice, i * 16, 8, Charsets.ISO_8859_1).trimEnd('\u0000') == "icon")
            return con.copy(titulo = leerSmdh(trozo(c, exefs + 0x200 + u32(indice, i * 16 + 8), SMDH), juego.uri) ?: juego.titulo)
        return con
    }

    /** Título e icono de 48x48. */
    private fun leerSmdh(s: ByteArray, uri: String): String? {
        if (String(s, 0, 4, Charsets.ISO_8859_1) != "SMDH") return null
        fun texto(idioma: Int, pos: Int, largo: Int) = String(s, 8 + idioma * 0x200 + pos, largo, Charsets.UTF_16LE).substringBefore('\u0000')
        fun titulo(idioma: Int) = texto(idioma, 0x80, 0x100).ifBlank { texto(idioma, 0, 0x80) }
        val px = IntArray(48 * 48)
        for (i in px.indices) { // bloques de 8x8 con los píxeles en orden "Z"
            val k = i % 64
            val x = (k and 1) or ((k shr 1) and 2) or ((k shr 2) and 4)
            val y = ((k shr 1) and 1) or ((k shr 2) and 2) or ((k shr 3) and 4)
            val bloque = i / 64
            val v = u16(s, 0x24C0 + i * 2)
            px[(bloque / 6 * 8 + y) * 48 + bloque % 6 * 8 + x] = (0xFF shl 24) or ((v shr 11) * 255 / 31 shl 16) or
                (((v shr 5) and 63) * 255 / 63 shl 8) or ((v and 31) * 255 / 31)
        }
        archivoIcono(uri).outputStream().use { Bitmap.createBitmap(px, 48, 48, Bitmap.Config.ARGB_8888).compress(Bitmap.CompressFormat.PNG, 100, it) }
        return titulo(5).ifBlank { titulo(1) }.lines().joinToString(" ") { it.trim() }.trim().ifEmpty { null } // español o inglés
    }

    private fun textoBanner(b: ByteArray, pos: Int) = String(b, pos, 0x100, Charsets.UTF_16LE).substringBefore('\u0000').trim()

    private fun guardarIcono(b: ByteArray, destino: File) {
        val paleta = IntArray(16) { i ->
            val c = u16(b, 0x220 + i * 2)
            fun canal(v: Int) = (v and 31) * 255 / 31
            if (i == 0) 0 else (0xFF shl 24) or (canal(c) shl 16) or (canal(c shr 5) shl 8) or canal(c shr 10)
        }
        val px = IntArray(32 * 32)
        for (t in 0 until 16) for (y in 0 until 8) for (x in 0 until 8) {
            val byte = b[0x20 + t * 32 + y * 4 + x / 2].toInt()
            px[((t / 4) * 8 + y) * 32 + (t % 4) * 8 + x] = paleta[(if (x and 1 == 1) byte shr 4 else byte) and 15]
        }
        val bmp = Bitmap.createBitmap(px, 32, 32, Bitmap.Config.ARGB_8888)
        destino.outputStream().use { bmp.compress(Bitmap.CompressFormat.PNG, 100, it) }
    }

    private fun archivoIcono(uri: String) = File(iconos, "${Integer.toHexString(uri.hashCode())}.png")
    private fun archivoPortada(clave: String) = File(portadas, "$clave.jpg")

    /** La portada si se tiene; si no, el icono del juego. */
    fun imagen(j: Juego): Pair<Bitmap, Boolean>? {
        if (j.codigo.isNotEmpty()) BitmapFactory.decodeFile(archivoPortada(j.portada).path)?.let { return it to true }
        return BitmapFactory.decodeFile(archivoIcono(j.uri).path)?.let { it to false }
    }

    /** Descarga de GameTDB las portadas que falten. `alLlegar` se llama con cada una. */
    fun descargarPortadas(juegos: List<Juego>, alLlegar: (String) -> Unit) {
        for (juego in juegos.filter { it.codigo.length == 4 }.distinctBy { it.portada }) {
            val clave = juego.portada
            val archivo = archivoPortada(clave)
            val falta = File(portadas, "$clave.no") // no estaba: se vuelve a mirar a los 30 días
            if (archivo.exists() || System.currentTimeMillis() - falta.lastModified() < 30L * 86_400_000) continue
            try {
                val datos = direcciones(juego.codigo, if (juego.n3ds) "3ds" else "ds").firstNotNullOfOrNull(::descargar)
                if (datos == null || BitmapFactory.decodeByteArray(datos, 0, datos.size) == null) { falta.writeText(""); continue }
                val tmp = File(portadas, "$clave.tmp")
                tmp.writeBytes(datos)
                tmp.renameTo(archivo)
                alLlegar(clave)
            } catch (_: IOException) {
                return // sin internet: ya se intentará al volver a abrir
            }
        }
    }

    private fun direcciones(codigo: String, consola: String): List<String> {
        val regiones = when (codigo[3]) {
            'E' -> listOf("US"); 'S' -> listOf("ES"); 'F' -> listOf("FR"); 'D' -> listOf("DE"); 'I' -> listOf("IT")
            'H' -> listOf("NL"); 'J' -> listOf("JA"); 'K' -> listOf("KO"); 'U' -> listOf("AU")
            'P' -> listOf("ES", "EN", "FR", "DE", "IT")
            else -> listOf("US")
        }
        return ((regiones + "EN").map { it to codigo } + ("US" to codigo.take(3) + "E")).distinct()
            .map { (region, c) -> "https://art.gametdb.com/$consola/coverM/$region/$c.jpg" }
    }

    /** null si esa portada no existe; IOException si no hay conexión. */
    private fun descargar(url: String): ByteArray? {
        val con = URL(url).openConnection() as HttpURLConnection
        con.connectTimeout = 10_000
        con.readTimeout = 15_000
        con.setRequestProperty("User-Agent", "larpDs")
        try {
            return when (con.responseCode) {
                200 -> con.inputStream.use { it.readBytes() }
                404 -> null
                else -> throw IOException("GameTDB: ${con.responseCode}")
            }
        } finally { con.disconnect() }
    }

    /** Deja el juego listo para el motor y devuelve su descriptor. */
    fun abrir(j: Juego): Int {
        val uri = Uri.parse(j.uri)
        if (!j.zip) return ctx.contentResolver.openFileDescriptor(uri, "r")!!.detachFd()
        // Comprimido: se extrae a la caché, donde solo se queda el último.
        val dir = File(ctx.cacheDir, "juego").apply { mkdirs() }
        val destino = File(dir, "${Integer.toHexString("${j.uri}/${j.tamano}".hashCode())}.nds")
        if (!destino.exists()) {
            dir.listFiles()?.forEach { it.delete() }
            val tmp = File(dir, "tmp")
            ctx.contentResolver.openInputStream(uri)!!.buffered().use { entrada ->
                val z = ZipInputStream(entrada)
                if (entradaNds(z) == null) throw ZipMalo()
                try { tmp.outputStream().use { z.copyTo(it, 1 shl 16) } } catch (e: IOException) { throw ZipMalo() }
            }
            tmp.renameTo(destino)
        }
        return FileInputStream(destino).use { android.os.ParcelFileDescriptor.dup(it.fd).detachFd() }
    }

    /** Los primeros 512 bytes del juego. */
    fun cabecera(j: Juego): ByteArray = ctx.contentResolver.openInputStream(Uri.parse(j.uri))!!.buffered().use { entrada ->
        val origen = if (j.zip) ZipInputStream(entrada).also { entradaNds(it) ?: throw ZipMalo() } else entrada
        ByteArray(0x200).also { DataInputStream(origen).readFully(it) }
    }

    private fun entradaNds(z: ZipInputStream): String? {
        while (true) {
            val e = z.nextEntry ?: return null
            if (!e.isDirectory && e.name.endsWith(".nds", true)) return e.name.substringAfterLast('/')
        }
    }

    private fun u16(b: ByteArray, i: Int) = (b[i].toInt() and 255) or ((b[i + 1].toInt() and 255) shl 8)
    private fun u32(b: ByteArray, i: Int) = u16(b, i).toLong() or (u16(b, i + 2).toLong() shl 16)
}

class ZipMalo : IOException()

/** Lo que ocupa la ficha de un juego de 3DS (nombres e iconos). */
private const val SMDH = 0x36C0
/** Los que abre el motor de 3DS; los que empiezan por z son los comprimidos de Azahar. */
private val DE_3DS = setOf("3ds", "cci", "cxi", "app", "3dsx", "zcci", "zcxi", "z3dsx")
