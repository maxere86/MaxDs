package io.github.maxere86.larpds

import android.util.Xml
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import org.xmlpull.v1.XmlPullParser
import java.io.File
import java.io.IOException
import java.io.RandomAccessFile
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.charset.Charset
import java.util.zip.CRC32

/** Un truco Action Replay. `grupo` = null: lo escribió la persona; si no, la carpeta de la lista importada. */
data class Truco(val nombre: String, val codigo: String, val encendido: Boolean = false, val grupo: String? = null, val detalle: String = "")

object Trucos {
    /** Los escritos a mano y los encendidos de la lista. */
    fun leer(f: File): List<Truco> = try {
        val a = JSONArray(f.readText())
        List(a.length()) { a.getJSONObject(it) }.map {
            Truco(it.getString("nombre"), it.getString("codigo"), it.getBoolean("encendido"), if (it.isNull("grupo")) null else it.getString("grupo"))
        }
    } catch (_: Exception) { emptyList() }

    fun guardar(f: File, trucos: List<Truco>) {
        val tmp = File(f.path + ".tmp")
        tmp.writeText(JSONArray(trucos.filter { it.grupo == null || it.encendido }.map {
            JSONObject().put("nombre", it.nombre).put("codigo", it.codigo).put("encendido", it.encendido).put("grupo", it.grupo ?: JSONObject.NULL)
        }).toString(1))
        tmp.renameTo(f)
    }

    fun encendidos(f: File): Array<String> = leer(f).filter { it.encendido }.map { it.codigo }.toTypedArray()

    /** Deja el código en líneas "XXXXXXXX YYYYYYYY", o null si no lo es. */
    fun arreglar(texto: String): String? {
        val hex = texto.filterNot { it.isWhitespace() || it in ":-+" }
        if (hex.isEmpty() || hex.length % 16 != 0 || !hex.all { it in '0'..'9' || it in 'a'..'f' || it in 'A'..'F' }) return null
        return hex.uppercase().chunked(16).joinToString("\n") { it.take(8) + " " + it.drop(8) }
    }

    // ---------------------------------------------------------------- Lista importada (usrcheat.dat o XML)
    fun esLista(f: File): Boolean = try {
        val inicio = f.inputStream().use { s -> ByteArray(4096).let { b -> val n = s.read(b); String(b, 0, maxOf(n, 0), Charsets.ISO_8859_1) } }
        inicio.startsWith(MARCA) || "<codelist" in inicio
    } catch (_: IOException) { false }

    /** Los trucos de un juego. Se prefieren los de su misma versión (suma de la cabecera). */
    fun deLista(lista: File, cabecera: ByteArray): List<Truco> {
        val codigo = String(cabecera, 0x0C, 4, Charsets.ISO_8859_1)
        // La suma es un CRC-32 sin invertir al final.
        val suma = CRC32().apply { update(cabecera, 0, 0x200) }.value.inv() and 0xFFFFFFFFL
        val inicio = lista.inputStream().use { s -> ByteArray(MARCA.length).also { s.read(it) } }
        return if (String(inicio, Charsets.ISO_8859_1) == MARCA) deDat(lista, codigo, suma) else deXml(lista, codigo, suma)
    }

    private const val MARCA = "R4 CheatCode"

    private fun deDat(lista: File, codigo: String, suma: Long): List<Truco> = RandomAccessFile(lista, "r").use { f ->
        val cab = ByteArray(0x100).also { f.readFully(it) }
        val letras: Charset = when ((cab[0x4C].toInt() and 255) or ((cab[0x4D].toInt() and 255) shl 8)) {
            0x53D5 -> Charset.forName("GBK"); 0x53F5 -> Charset.forName("Big5"); 0x5375 -> Charset.forName("Shift_JIS")
            else -> Charsets.UTF_8
        }
        // Índice: código, suma y posición de cada juego; acaba en una entrada a cero.
        class Entrada(val codigo: String, val suma: Long, val pos: Long)
        val entradas = mutableListOf<Entrada>()
        val e = ByteArray(16)
        while (true) {
            f.readFully(e)
            val b = ByteBuffer.wrap(e).order(ByteOrder.LITTLE_ENDIAN)
            val pos = b.getInt(8).toLong() and 0xFFFFFFFFL
            if (pos == 0L) break
            entradas += Entrada(String(e, 0, 4, Charsets.ISO_8859_1), b.getInt(4).toLong() and 0xFFFFFFFFL, pos)
        }
        val mios = entradas.filter { it.codigo == codigo }
        val mio = mios.find { it.suma == suma } ?: mios.firstOrNull() ?: return emptyList()
        val fin = entradas.filter { it.pos > mio.pos }.minOfOrNull { it.pos } ?: f.length()
        val datos = ByteArray((fin - mio.pos).coerceAtMost(8L shl 20).toInt())
        f.seek(mio.pos)
        f.readFully(datos)
        leerJuego(ByteBuffer.wrap(datos).order(ByteOrder.LITTLE_ENDIAN), letras)
    }

    private fun leerJuego(b: ByteBuffer, letras: Charset): List<Truco> {
        fun cadena(): String {
            val ini = b.position()
            while (b.get() != 0.toByte()) Unit
            return String(b.array(), ini, b.position() - 1 - ini, letras)
        }
        fun alinear(ini: Int) = b.position(ini + (b.position() - ini + 3) / 4 * 4)
        val salida = mutableListOf<Truco>()
        val ini = b.position()
        cadena()
        alinear(ini)
        val total = b.getShort().toInt() and 0xFFFF
        b.position(b.position() + 2 + 32) // indicadores y código maestro
        var leidos = 0
        fun truco(grupo: String) {
            leidos++
            val p = b.position()
            val nombre = cadena()
            val detalle = cadena()
            alinear(p)
            val palabras = List(b.getInt()) { "%08X".format(b.getInt()) }
            arreglar(palabras.joinToString(""))?.let { if (nombre.isNotBlank()) salida += Truco(nombre.trim(), it, false, grupo, detalle.trim()) }
        }
        try {
            while (leidos < total) {
                val cuantos = b.getShort().toInt() and 0xFFFF
                val tipo = b.getShort().toInt() and 0xF000
                if (tipo == 0x1000) {
                    leidos++
                    val p = b.position()
                    val carpeta = cadena()
                    cadena()
                    alinear(p)
                    repeat(cuantos) { b.getInt(); truco(carpeta.trim()) }
                } else truco("")
            }
        } catch (_: RuntimeException) { } // entrada cortada: vale lo leído
        return salida
    }

    private fun deXml(lista: File, codigo: String, suma: Long): List<Truco> = lista.inputStream().buffered().use { entrada ->
        val x = Xml.newPullParser()
        x.setInput(entrada, null)
        var otros = emptyList<Truco>()
        var juego = mutableListOf<Truco>()
        var mio = false
        var exacto = false
        var carpeta = ""
        var nombre = ""
        var detalle = ""
        var codigos = ""
        val pila = ArrayDeque<String>()
        while (x.next() != XmlPullParser.END_DOCUMENT) when (x.eventType) {
            XmlPullParser.START_TAG -> {
                pila.addLast(x.name)
                when (x.name) {
                    "game" -> { juego = mutableListOf(); mio = false; exacto = false; carpeta = "" }
                    "folder" -> carpeta = ""
                    "cheat" -> { nombre = ""; detalle = ""; codigos = "" }
                }
            }
            XmlPullParser.TEXT -> {
                val texto = x.text.trim()
                val padre = pila.getOrNull(pila.size - 2)
                if (texto.isNotEmpty()) when (pila.last()) {
                    "gameid" -> { mio = texto.startsWith(codigo); exacto = mio && texto.substringAfter(' ', "").toLongOrNull(16) == suma }
                    "name" -> if (padre == "folder") carpeta = texto else if (padre == "cheat") nombre = texto
                    "note" -> if (padre == "cheat") detalle = texto
                    "codes" -> codigos += texto
                }
            }
            XmlPullParser.END_TAG -> {
                if (pila.isNotEmpty()) pila.removeLast()
                when (x.name) {
                    "cheat" -> if (mio) arreglar(codigos)?.let { juego += Truco(nombre, it, false, carpeta, detalle) }
                    "folder" -> carpeta = ""
                    "game" -> { if (exacto) return juego; if (mio && otros.isEmpty()) otros = juego }
                }
            }
        }
        otros
    }
}

/** Los trucos de un juego, para verlos, encenderlos y escribir otros. */
@Composable
fun PantallaTrucos(ajustes: Ajustes, juego: Juego, cerrar: () -> Unit) {
    val archivo = remember { ajustes.trucos(juego.archivo) }
    val trucos = remember { mutableStateListOf<Truco>() }
    var cargando by remember { mutableStateOf(true) }
    var texto by remember { mutableStateOf("") }
    var editando by remember { mutableIntStateOf(-2) } // -1 = uno nuevo
    val ctx = LocalContext.current
    LaunchedEffect(Unit) {
        val todos = withContext(Dispatchers.IO) {
            val guardados = Trucos.leer(archivo)
            val lista = try {
                if (ajustes.listaTrucos.exists() && !juego.n3ds) Trucos.deLista(ajustes.listaTrucos, Biblioteca(ctx, ajustes).cabecera(juego)) else emptyList()
            } catch (_: Exception) { emptyList() }
            val puestos = guardados.filter { it.grupo != null }.map { it.codigo }.toSet()
            val claves = lista.map { it.codigo }.toSet()
            guardados.filter { it.grupo == null || it.codigo !in claves } + lista.map { it.copy(encendido = it.codigo in puestos) }
        }
        trucos.addAll(todos)
        cargando = false
    }
    fun guardar() = Trucos.guardar(archivo, trucos)

    PantallaEntera(stringResource(R.string.trucos), cerrar) {
        if (cargando) { LinearProgressIndicator(Modifier.fillMaxWidth()); return@PantallaEntera }
        val visibles = trucos.withIndex().filter { (_, t) -> texto.isBlank() || simple(texto.trim()) in simple(t.nombre + " " + (t.grupo ?: "")) }
        LazyColumn(Modifier.fillMaxSize(), contentPadding = PaddingValues(bottom = 24.dp)) {
            item {
                Column(Modifier.padding(horizontal = 20.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Text(stringResource(if (juego.n3ds) R.string.trucos_aviso_3ds else R.string.trucos_aviso), color = MaterialTheme.colorScheme.onSurfaceVariant)
                    FilledTonalButton({ editando = -1 }) { Text(stringResource(R.string.truco_nuevo)) }
                    if (trucos.size > 8) OutlinedTextField(texto, { texto = it }, Modifier.fillMaxWidth(), singleLine = true,
                        placeholder = { Text(stringResource(R.string.trucos_buscar)) }, leadingIcon = { Icon(painterResource(R.drawable.ic_buscar), null) })
                    if (trucos.isEmpty() && !juego.n3ds) Text(stringResource(if (ajustes.listaTrucos.exists()) R.string.trucos_sin_juego else R.string.trucos_sin_lista))
                }
            }
            itemsIndexed(visibles) { n, (i, t) ->
                val antes = visibles.getOrNull(n - 1)?.value
                if (n == 0 || antes?.grupo != t.grupo) Text(
                    when { t.grupo == null -> stringResource(R.string.trucos_mios); t.grupo.isEmpty() -> stringResource(R.string.trucos_lista); else -> t.grupo },
                    Modifier.padding(start = 20.dp, end = 20.dp, top = 18.dp), style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary)
                val cambiar = { trucos[i] = t.copy(encendido = !t.encendido); guardar() }
                Row(Modifier.fillMaxWidth().clickable { if (t.grupo == null) editando = i else cambiar() }.padding(horizontal = 20.dp, vertical = 8.dp),
                    verticalAlignment = Alignment.CenterVertically) {
                    Column(Modifier.weight(1f)) {
                        Text(t.nombre)
                        if (t.detalle.isNotEmpty()) Text(t.detalle, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                    }
                    Switch(t.encendido, { cambiar() }, Modifier.padding(start = 12.dp))
                }
            }
        }
    }
    if (editando >= -1) {
        val viejo = trucos.getOrNull(editando)
        var nombre by remember { mutableStateOf(viejo?.nombre ?: "") }
        var codigo by remember { mutableStateOf(viejo?.codigo ?: "") }
        val bueno = Trucos.arreglar(codigo)
        AlertDialog({ editando = -2 }, {
            TextButton({
                val t = Truco(nombre.trim().ifEmpty { ctx.getString(R.string.truco) }, bueno!!, viejo?.encendido ?: true)
                if (viejo == null) trucos.add(0, t) else trucos[editando] = t
                guardar()
                editando = -2
            }, enabled = bueno != null) { Text(stringResource(R.string.guardar)) }
        }, dismissButton = {
            if (viejo != null) TextButton({ trucos.removeAt(editando); guardar(); editando = -2 }) { Text(stringResource(R.string.borrar)) }
            TextButton({ editando = -2 }) { Text(stringResource(R.string.cancelar)) }
        }, title = { Text(stringResource(if (viejo == null) R.string.truco_nuevo else R.string.truco)) }, text = {
            Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                OutlinedTextField(nombre, { nombre = it }, label = { Text(stringResource(R.string.nombre)) }, singleLine = true)
                OutlinedTextField(codigo, { codigo = it }, label = { Text(stringResource(R.string.truco_codigo)) }, minLines = 4, maxLines = 8,
                    isError = codigo.isNotBlank() && bueno == null, textStyle = LocalTextStyle.current.copy(fontFamily = FontFamily.Monospace),
                    supportingText = { Text(stringResource(R.string.truco_ayuda)) })
            }
        })
    }
}
