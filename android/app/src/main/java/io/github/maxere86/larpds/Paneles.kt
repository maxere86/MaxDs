package io.github.maxere86.larpds

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.util.LruCache
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONArray
import org.json.JSONObject
import java.net.URLEncoder
import java.text.DateFormat
import java.util.Date

const val HUECOS = 8

/** Una pantalla que ocupa toda la ventana, con su título y el botón de volver. */
@Composable
fun PantallaEntera(titulo: String, cerrar: () -> Unit, contenido: @Composable ColumnScope.() -> Unit) {
    BackHandler(onBack = cerrar)
    Surface(Modifier.fillMaxSize(), color = MaterialTheme.colorScheme.background) {
        Column(Modifier.safeDrawingPadding()) {
            Row(Modifier.padding(start = 4.dp, end = 20.dp, top = 8.dp, bottom = 8.dp), verticalAlignment = Alignment.CenterVertically) {
                IconButton(cerrar) { Icon(painterResource(R.drawable.ic_atras), stringResource(R.string.atras)) }
                Text(titulo, style = MaterialTheme.typography.headlineSmall)
            }
            contenido()
        }
    }
}

/** Los huecos para guardar estados, cada uno con su miniatura. */
@OptIn(ExperimentalFoundationApi::class)
@Composable
fun PantallaEstados(ajustes: Ajustes, juego: Juego, guardar: Boolean, cerrar: () -> Unit, elegir: (Int) -> Unit) {
    var borrar by remember { mutableIntStateOf(0) }
    var pisar by remember { mutableIntStateOf(0) }
    var version by remember { mutableIntStateOf(0) }
    PantallaEntera(stringResource(if (guardar) R.string.guardar_estado else R.string.cargar_estado), cerrar) {
        LazyVerticalGrid(GridCells.Adaptive(140.dp), contentPadding = PaddingValues(16.dp),
            horizontalArrangement = Arrangement.spacedBy(12.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            items((1..HUECOS).toList()) { n ->
                val f = ajustes.estadoManual(juego.archivo, n)
                val hay = remember(version) { f.exists() }
                val imagen by produceState<Bitmap?>(null, version) { value = withContext(Dispatchers.IO) { BitmapFactory.decodeFile(ajustes.miniatura(f).path) } }
                Column(Modifier.clip(RoundedCornerShape(14.dp)).background(MaterialTheme.colorScheme.surfaceContainerHigh)
                    .combinedClickable(enabled = hay || guardar, onLongClick = { if (hay) borrar = n }) { if (guardar && hay) pisar = n else elegir(n) },
                    horizontalAlignment = Alignment.CenterHorizontally) {
                    Box(Modifier.fillMaxWidth().aspectRatio(if (juego.n3ds) 5f / 6f else 2f / 3f).background(Color.Black), Alignment.Center) {
                        imagen?.let { Image(it.asImageBitmap(), null, Modifier.fillMaxSize()) }
                            ?: Text(n.toString(), color = Color.Gray, style = MaterialTheme.typography.displaySmall)
                    }
                    Text(if (hay) DateFormat.getDateTimeInstance(DateFormat.SHORT, DateFormat.SHORT).format(Date(f.lastModified())) else stringResource(R.string.vacio),
                        Modifier.padding(8.dp), style = MaterialTheme.typography.labelMedium)
                }
            }
        }
    }
    if (borrar > 0) Confirmar(R.string.borrar_estado, R.string.borrar, { borrar = 0 }) {
        ajustes.estadoManual(juego.archivo, borrar).let { it.delete(); ajustes.miniatura(it).delete() }
        version++
    }
    if (pisar > 0) { val n = pisar; Confirmar(R.string.pisar_estado, R.string.guardar, { pisar = 0 }) { elegir(n) } }
}

@Composable
private fun Confirmar(pregunta: Int, si: Int, cerrar: () -> Unit, hacer: () -> Unit) =
    AlertDialog(cerrar, { TextButton({ hacer(); cerrar() }) { Text(stringResource(si)) } },
        dismissButton = { TextButton(cerrar) { Text(stringResource(R.string.cancelar)) } }, text = { Text(stringResource(pregunta)) })

/** Momentos de los últimos minutos, del más nuevo al más viejo. */
@Composable
fun PantallaRebobinar(cerrar: () -> Unit, elegir: (Int) -> Unit) {
    val momentos by produceState<List<Triple<Int, Int, Bitmap>>?>(null) {
        value = withContext(Dispatchers.IO) {
            Motor.momentos().toList().mapIndexedNotNull { i, s ->
                Motor.imagenMomento(i)?.let { Triple(i, s, Bitmap.createBitmap(it, 128, 192, Bitmap.Config.ARGB_8888)) }
            }.asReversed()
        }
    }
    PantallaEntera(stringResource(R.string.rebobinar), cerrar) {
        val lista = momentos ?: return@PantallaEntera
        if (lista.isEmpty()) Text(stringResource(R.string.rebobinar_vacio), Modifier.padding(20.dp))
        LazyVerticalGrid(GridCells.Adaptive(110.dp), contentPadding = PaddingValues(16.dp),
            horizontalArrangement = Arrangement.spacedBy(12.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            items(lista) { (i, s, imagen) ->
                Column(Modifier.clip(RoundedCornerShape(14.dp)).background(MaterialTheme.colorScheme.surfaceContainerHigh).clickable { elegir(i) },
                    horizontalAlignment = Alignment.CenterHorizontally) {
                    Image(imagen.asImageBitmap(), null, Modifier.fillMaxWidth().aspectRatio(2f / 3f))
                    Text(if (s < 60) stringResource(R.string.hace_segundos, s) else stringResource(R.string.hace_minutos, s / 60, s % 60),
                        Modifier.padding(8.dp), style = MaterialTheme.typography.labelMedium)
                }
            }
        }
    }
}

// -------------------------------------------------------------------- Logros
private val insignias = LruCache<String, Bitmap>(200)

@Composable
fun Insignia(url: String, mod: Modifier) {
    val imagen by produceState(insignias[url], url) {
        if (value == null && url.isNotEmpty()) value = withContext(Dispatchers.IO) {
            try { Motor.pedir(url, ByteArray(0), "").second.let { BitmapFactory.decodeByteArray(it, 0, it.size) }?.also { insignias.put(url, it) } } catch (_: Exception) { null }
        }
    }
    Box(mod.clip(RoundedCornerShape(8.dp)).background(MaterialTheme.colorScheme.surfaceContainerHighest)) {
        imagen?.let { Image(it.asImageBitmap(), null, Modifier.fillMaxSize(), contentScale = ContentScale.Crop) }
    }
}

@Composable
fun PantallaLogros(cerrar: () -> Unit) {
    val lista = remember { JSONArray(String(Motor.logros()).ifEmpty { "[]" }).let { a -> List(a.length()) { a.getJSONObject(it) } } }
    PantallaEntera(stringResource(R.string.logros), cerrar) {
        if (lista.isEmpty()) { Text(stringResource(R.string.logros_ninguno), Modifier.padding(20.dp)); return@PantallaEntera }
        val hechos = lista.filter { it.getBoolean("ok") }
        Text(stringResource(R.string.logros_resumen, hechos.size, lista.size, hechos.sumOf { it.getInt("p") }), Modifier.padding(horizontal = 20.dp, vertical = 4.dp),
            color = MaterialTheme.colorScheme.primary)
        LazyColumn(contentPadding = PaddingValues(20.dp), verticalArrangement = Arrangement.spacedBy(14.dp)) {
            items(lista) { l ->
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Insignia(l.getString("i"), Modifier.size(52.dp))
                    Column(Modifier.padding(start = 14.dp).weight(1f)) {
                        Text(l.getString("t"), color = if (l.getBoolean("ok")) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.onSurface)
                        Text(l.getString("d"), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                        if (l.getString("m").isNotEmpty()) Text(l.getString("m"), style = MaterialTheme.typography.labelMedium)
                    }
                    Text(l.getInt("p").toString(), Modifier.padding(start = 10.dp), style = MaterialTheme.typography.labelLarge)
                }
            }
        }
    }
}

/** Entrar en RetroAchievements. La contraseña se manda una vez y no se guarda. */
@Composable
fun EntrarLogros(ajustes: Ajustes, cerrar: () -> Unit) {
    var usuario by remember { mutableStateOf("") }
    var clave by remember { mutableStateOf("") }
    var fallo by remember { mutableStateOf<String?>(null) }
    var esperando by remember { mutableStateOf(false) }
    val tarea = rememberCoroutineScope()
    val sinRed = stringResource(R.string.sin_conexion)
    fun entrar() {
        esperando = true
        fallo = null
        tarea.launch {
            val r = withContext(Dispatchers.IO) {
                try {
                    fun u(s: String) = URLEncoder.encode(s, "UTF-8")
                    val servidor = BuildConfig.SERVIDOR_LOGROS.ifEmpty { "https://retroachievements.org" }
                    JSONObject(String(Motor.pedir("$servidor/dorequest.php", "r=login2&u=${u(usuario.trim())}&p=${u(clave)}".toByteArray(), "").second))
                } catch (_: Exception) { null }
            }
            esperando = false
            if (r != null && r.optBoolean("Success")) {
                ajustes.logrosUsuario = r.optString("User", usuario.trim())
                ajustes.logrosFicha = r.getString("Token")
                cerrar()
            } else fallo = r?.optString("Error")?.ifEmpty { null } ?: sinRed
        }
    }
    AlertDialog(cerrar, { TextButton(::entrar, enabled = !esperando && usuario.isNotBlank() && clave.isNotEmpty()) { Text(stringResource(R.string.entrar)) } },
        dismissButton = { TextButton(cerrar) { Text(stringResource(R.string.cancelar)) } }, title = { Text("RetroAchievements") }, text = {
            Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Text(stringResource(R.string.logros_entrar))
                OutlinedTextField(usuario, { usuario = it }, label = { Text(stringResource(R.string.usuario)) }, singleLine = true)
                OutlinedTextField(clave, { clave = it }, label = { Text(stringResource(R.string.clave)) }, singleLine = true, visualTransformation = PasswordVisualTransformation())
                fallo?.let { Text(it, color = MaterialTheme.colorScheme.error) }
            }
        })
}
