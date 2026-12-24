package io.github.maxere86.larpds

import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL

/** Una sala de la lista pública. La misma lista y las mismas reglas que lobby_dialog.cpp en Windows. */
class SalaPublica(val nombre: String, val detalle: String, val juego: String, val direccion: String, val dentro: Int, val plazas: Int, val clave: Boolean, val busca: String) {
    val llena get() = dentro >= plazas

    companion object {
        private const val VERSION_RED = 4 // Network::network_version de Azahar: con otra no se puede entrar
        private const val MAXIMO = 4 shl 20

        /** Solo pide la lista: no envía nada de la persona ni publica sus salas. */
        fun pedir(): List<SalaPublica> {
            val con = URL("${BuildConfig.LISTA_SALAS}/lobby").openConnection() as HttpURLConnection
            con.connectTimeout = 10_000
            con.readTimeout = 10_000
            con.setRequestProperty("User-Agent", "larpDs")
            try {
                if (con.responseCode != 200) throw IOException("lista: ${con.responseCode}")
                val datos = ByteArrayOutputStream()
                con.inputStream.use { e ->
                    val trozo = ByteArray(16384)
                    while (true) {
                        val n = e.read(trozo)
                        if (n < 0) break
                        datos.write(trozo, 0, n)
                        if (datos.size() > MAXIMO) throw IOException("lista demasiado grande")
                    }
                }
                return leer(datos.toString("UTF-8"))
            } finally { con.disconnect() }
        }

        fun leer(texto: String): List<SalaPublica> {
            val lista = JSONObject(texto).getJSONArray("rooms")
            return (0 until lista.length()).mapNotNull { i ->
                val o = lista.optJSONObject(i) ?: return@mapNotNull null
                fun campo(n: String, max: Int) = o.optString(n).replace(Regex("\\s+"), " ").trim().take(max)
                val direccion = "${o.optString("address")}:${o.optInt("port")}"
                if (o.optInt("netVersion") != VERSION_RED || Sala.direccion(direccion) == null) return@mapNotNull null
                val gente = o.optJSONArray("players")
                val juegos = (0 until (gente?.length() ?: 0)).joinToString(" ") { gente?.optJSONObject(it)?.optString("gameName").orEmpty() }
                val nombre = campo("name", 100); val detalle = campo("description", 300); val juego = campo("preferredGameName", 80)
                SalaPublica(nombre, detalle, juego, direccion, gente?.length() ?: 0, o.optInt("maxPlayers"), o.optBoolean("hasPassword"), plano("$nombre $detalle $juego $juegos"))
            }.sortedByDescending { it.dentro }
        }

        fun plano(s: String) = java.text.Normalizer.normalize(s, java.text.Normalizer.Form.NFD).replace(Regex("\\p{Mn}+"), "").lowercase()
    }
}

@Composable
fun PantallaSalasPublicas(cerrar: () -> Unit, elegir: (SalaPublica) -> Unit) = PantallaEntera(stringResource(R.string.publicas), cerrar) {
    var salas by remember { mutableStateOf<List<SalaPublica>?>(null) }
    var falla by remember { mutableStateOf(false) }
    var vez by remember { mutableIntStateOf(0) }
    var pidiendo by remember { mutableStateOf(true) }
    var texto by remember { mutableStateOf("") }
    var sinClave by remember { mutableStateOf(false) }
    var conGente by remember { mutableStateOf(false) }
    LaunchedEffect(vez) {
        pidiendo = true
        val r = withContext(Dispatchers.IO) { runCatching { SalaPublica.pedir() } }
        falla = r.isFailure
        r.onSuccess { salas = it }
        pidiendo = false
    }
    val palabras = SalaPublica.plano(texto).split(' ').filter { it.isNotEmpty() }
    val vistas = salas.orEmpty().filter { s -> !(sinClave && s.clave) && !(conGente && s.dentro == 0) && palabras.all { it in s.busca } }

    LazyColumn(Modifier.fillMaxSize(), contentPadding = PaddingValues(horizontal = 20.dp, vertical = 8.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
        item {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedTextField(texto, { texto = it }, Modifier.fillMaxWidth(), singleLine = true, label = { Text(stringResource(R.string.publicas_buscar)) })
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    FilterChip(sinClave, { sinClave = !sinClave }, { Text(stringResource(R.string.publicas_sin_clave)) })
                    FilterChip(conGente, { conGente = !conGente }, { Text(stringResource(R.string.publicas_con_gente)) })
                }
                Row(verticalAlignment = Alignment.CenterVertically) {
                    if (pidiendo) CircularProgressIndicator(Modifier.padding(end = 12.dp).size(22.dp), strokeWidth = 2.dp)
                    Text(stringResource(when { pidiendo -> R.string.publicas_pidiendo; falla -> R.string.publicas_falla; else -> R.string.publicas_cuantas }, vistas.size),
                        Modifier.weight(1f), color = if (falla && !pidiendo) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurface)
                    TextButton({ vez++ }, enabled = !pidiendo) { Text(stringResource(R.string.publicas_actualizar)) }
                }
                Text(stringResource(R.string.publicas_aviso), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
        items(vistas) { s ->
            Card({ elegir(s) }, Modifier.fillMaxWidth(), enabled = !s.llena) {
                Column(Modifier.padding(14.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                    Text(s.nombre, style = MaterialTheme.typography.titleSmall, maxLines = 2, overflow = TextOverflow.Ellipsis)
                    if (s.juego.isNotEmpty()) Text(s.juego, style = MaterialTheme.typography.bodyMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    val gente = stringResource(if (s.llena) R.string.publicas_llena else R.string.publicas_dentro, s.dentro, s.plazas)
                    Text(if (s.clave) "$gente · ${stringResource(R.string.publicas_clave)}" else gente, style = MaterialTheme.typography.bodySmall)
                }
            }
        }
    }
}
