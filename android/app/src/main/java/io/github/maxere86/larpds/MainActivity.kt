package io.github.maxere86.larpds

import android.app.Application
import android.Manifest
import android.content.Intent
import android.content.pm.PackageManager
import android.content.pm.ShortcutInfo
import android.content.pm.ShortcutManager
import android.graphics.BitmapFactory
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.drawable.Icon as IconoAndroid
import android.net.Uri
import android.provider.OpenableColumns
import android.os.Bundle
import android.util.LruCache
import android.view.KeyEvent
import android.view.MotionEvent
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.activity.viewModels
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.border
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.FilterQuality
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.focus.focusProperties
import androidx.compose.ui.input.InputMode
import androidx.compose.ui.platform.LocalInputModeManager
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import java.text.DateFormat
import java.text.Normalizer
import java.util.Date
import kotlin.math.roundToInt

class Modelo(app: Application) : AndroidViewModel(app) {
    val ajustes = Ajustes(app)
    val biblioteca = Biblioteca(app, ajustes)
    var juegos by mutableStateOf(emptyList<Juego>())
    var buscando by mutableStateOf(false)
    var carpeta by mutableStateOf(ajustes.carpeta)
    var perdida by mutableStateOf(false)
    /** Cambia cuando llega la portada de un código, para volver a dibujarla. */
    val portadas = mutableStateMapOf<String, Int>()
    var jugadas by mutableIntStateOf(0)
    val imagenes = object : LruCache<String, Pair<Bitmap, Boolean>>(24 shl 20) {
        override fun sizeOf(k: String, v: Pair<Bitmap, Boolean>) = v.first.byteCount
    }
    private var descarga: Job? = null

    init {
        viewModelScope.launch {
            juegos = withContext(Dispatchers.IO) { biblioteca.guardada() }
            recargar()
        }
    }

    fun elegir(uri: Uri) {
        val permiso = Intent.FLAG_GRANT_READ_URI_PERMISSION
        val resolver = getApplication<Application>().contentResolver
        resolver.takePersistableUriPermission(uri, permiso)
        carpeta?.takeIf { it != uri }?.let { vieja -> try { resolver.releasePersistableUriPermission(vieja, permiso) } catch (_: SecurityException) {} }
        ajustes.carpeta = uri
        carpeta = uri
        recargar()
    }

    fun recargar() {
        val c = carpeta ?: return
        if (buscando) return
        buscando = true
        viewModelScope.launch {
            try {
                juegos = withContext(Dispatchers.IO) { biblioteca.buscar(c) }
                perdida = false
            } catch (_: Exception) {
                perdida = true
            }
            buscando = false
            descargarPortadas()
        }
    }

    fun descargarPortadas() {
        if (!ajustes.portadas || descarga?.isActive == true) return
        val lista = juegos
        descarga = viewModelScope.launch(Dispatchers.IO) {
            biblioteca.descargarPortadas(lista) { codigo ->
                lista.filter { it.portada == codigo }.forEach { imagenes.remove(it.uri) }
                launch(Dispatchers.Main) { portadas[codigo] = (portadas[codigo] ?: 0) + 1 }
            }
        }
    }

    // ---------------------------------------------------------------- Instalar .cia
    var instalando by mutableStateOf<String?>(null)
    var avance by mutableFloatStateOf(0f)
    var informe by mutableStateOf<String?>(null)

    fun instalar(archivos: List<Uri>) {
        if (archivos.isEmpty() || instalando != null) return
        val app = getApplication<Application>()
        instalando = ""
        viewModelScope.launch {
            val mirar = launch { while (true) { avance = Motor.instalado(); delay(150) } }
            val lineas = mutableListOf<String>()
            val cambiados = mutableSetOf<String>()
            for (uri in archivos) {
                val nombre = withContext(Dispatchers.IO) { Cia.nombre(app, uri) }
                instalando = nombre
                val (id, que) = withContext(Dispatchers.IO) { Cia.instalar(app, ajustes, uri) }
                lineas += "$nombre: ${app.getString(que)}"
                if (id != null && que in Cia.bien) cambiados += id.takeLast(8)
            }
            mirar.cancel()
            // Lo que se guardó al salir es del juego sin esto: cargarlo ahora podría colgarlo.
            juegos.filter { it.n3ds && it.id3ds.takeLast(8) in cambiados }.forEach { apartarEstado(it) }
            while (buscando) delay(100)
            recargar()
            instalando = null
            informe = lineas.joinToString("\n\n")
        }
    }

    private fun apartarEstado(j: Juego) {
        val e = ajustes.estadoAuto(j.archivo)
        if (e.exists()) e.renameTo(File(e.path + ".anterior"))
    }

    /** Quita el programa; la partida, que está en otra carpeta, se queda. */
    fun desinstalar(j: Juego) {
        if (!j.instalado) return
        Cia.carpeta(ajustes, Cia.JUEGO, j.id3ds).deleteRecursively()
        apartarEstado(j)
        recargar()
    }

    // ---------------------------------------------------------------- Versión nueva de la app
    var novedad by mutableStateOf<Novedad?>(null)
    var bajando by mutableStateOf(false)
    var bajado by mutableFloatStateOf(0f)
    private var mirado = false

    /** `pedido`: desde Ajustes, y entonces también se dice que no hay nada nuevo o que no se pudo mirar. */
    fun buscarNovedad(pedido: Boolean) {
        if (!pedido && (mirado || !ajustes.novedades)) return
        mirado = true
        viewModelScope.launch {
            val r = withContext(Dispatchers.IO) { runCatching { Novedad.buscar() } }
            val n = r.getOrNull()
            when {
                n != null -> if (pedido || n.version != ajustes.omitida) novedad = n
                pedido -> avisar(if (r.isSuccess) R.string.novedad_ninguna else R.string.novedad_sin_red)
            }
        }
    }

    fun actualizar(actividad: MainActivity) {
        val n = novedad ?: return
        bajando = true
        bajado = 0f
        viewModelScope.launch {
            try {
                withContext(Dispatchers.IO) {
                    val apk = n.descargar(actividad) { bajado = it; bajando }
                    n.instalar(actividad, apk) { estado -> avisar(if (estado == android.content.pm.PackageInstaller.STATUS_FAILURE_ABORTED) R.string.novedad_cancelada else R.string.novedad_fallo) }
                }
                novedad = null
            } catch (_: InterruptedException) { // la persona pulsó Cancelar
            } catch (_: Exception) { avisar(R.string.novedad_fallo) }
            bajando = false
        }
    }

    private fun avisar(t: Int) = Toast.makeText(getApplication(), t, Toast.LENGTH_LONG).show()

    fun recientes() = juegos.map { it to ajustes.jugado(it.uri) }.filter { it.second > 0 }.sortedByDescending { it.second }.map { it.first }
}

class MainActivity : ComponentActivity() {
    private val m by viewModels<Modelo>()

    override fun onCreate(guardado: Bundle?) {
        enableEdgeToEdge()
        super.onCreate(guardado)
        setContent { Tema { Surface(Modifier.fillMaxSize(), color = MaterialTheme.colorScheme.background) { App(m) } } }
        if (guardado == null) abrirAtajo(intent)
        m.buscarNovedad(false)
    }

    override fun onNewIntent(i: Intent) { super.onNewIntent(i); abrirAtajo(i) }

    /** Un juego puesto en la pantalla de inicio. */
    private fun abrirAtajo(i: Intent) {
        val uri = i.getStringExtra("juego") ?: return
        i.removeExtra("juego")
        val j = m.biblioteca.guardada().find { it.uri == uri }
        if (j != null) JuegoActivity.abrir(this, j) else Toast.makeText(this, R.string.error_permiso, Toast.LENGTH_LONG).show()
    }

    // Al configurar el mando, el próximo botón que se pulse es para esa pantalla.
    private var captura: ((Int) -> Unit)? = null
    private val gatillos = Gatillos { tecla, si -> if (si) captura?.invoke(tecla) }

    fun capturar(quien: ((Int) -> Unit)?) { captura = quien }

    override fun dispatchKeyEvent(e: KeyEvent): Boolean {
        val quien = captura
        if (quien == null || !Mapa.esMando(e.source)) return super.dispatchKeyEvent(e)
        if (e.action == KeyEvent.ACTION_DOWN && e.repeatCount == 0) quien(e.keyCode)
        return true
    }

    override fun dispatchGenericMotionEvent(e: MotionEvent): Boolean {
        if (captura != null && Mapa.esMando(e.source)) gatillos.mirar(e)
        return super.dispatchGenericMotionEvent(e)
    }

    override fun onResume() {
        super.onResume()
        m.jugadas++ // al volver de un juego, «Recientes» cambia
    }
}

@Composable
private fun App(m: Modelo) {
    var pestana by rememberSaveable { mutableIntStateOf(0) }
    var opciones by remember { mutableStateOf<Juego?>(null) }
    var cerrado by remember { mutableStateOf<Juego?>(null) }
    var trucos by remember { mutableStateOf<Juego?>(null) }
    var cerca by remember { mutableStateOf<Juego?>(null) }
    var configurarMando by remember { mutableStateOf(false) }
    val ctx = LocalContext.current
    val elegir = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { it?.let(m::elegir) }
    var explicarCia by remember { mutableStateOf(false) }
    val elegirCia = rememberLauncherForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) { m.instalar(it) }
    val jugar: (Juego) -> Unit = {
        // Si la última vez se cerró solo nada más abrirlo, se ofrece el modo compatible.
        if (m.ajustes.abriendo == it.uri && !m.ajustes.compatible) cerrado = it else JuegoActivity.abrir(ctx, it)
    }

    Avisos(m)
    if (m.carpeta == null) { Bienvenida { elegir.launch(null) }; return }

    Scaffold(bottomBar = {
        NavigationBar {
            listOf(R.string.juegos to R.drawable.ic_juegos, R.string.recientes to R.drawable.ic_recientes, R.string.ajustes to R.drawable.ic_ajustes)
                .forEachIndexed { i, (texto, icono) ->
                    NavigationBarItem(pestana == i, { pestana = i }, { Icon(painterResource(icono), null) }, label = { Text(stringResource(texto)) })
                }
        }
    }) { hueco ->
        Box(Modifier.padding(hueco).consumeWindowInsets(hueco)) {
            when (pestana) {
                0 -> Juegos(m, { elegir.launch(null) }, jugar) { opciones = it }
                1 -> {
                    val lista = remember(m.jugadas, m.juegos) { m.recientes() }
                    Column {
                        Titulo(stringResource(R.string.recientes))
                        if (lista.isEmpty()) Vacio(stringResource(R.string.sin_recientes)) else Cuadricula(m, lista, jugar) { opciones = it }
                    }
                }
                else -> PantallaAjustes(m, { configurarMando = true }, { explicarCia = true }) { elegir.launch(m.carpeta) }
            }
        }
    }
    opciones?.let { Opciones(m, it, { j -> trucos = j }, { j -> cerca = j }, { explicarCia = true }) { opciones = null } }
    if (explicarCia) AlertDialog({ explicarCia = false }, { TextButton({ explicarCia = false; elegirCia.launch(arrayOf("*/*")) }) { Text(stringResource(R.string.cia_elegir)) } },
        dismissButton = { TextButton({ explicarCia = false }) { Text(stringResource(R.string.cancelar)) } },
        title = { Text(stringResource(R.string.cia)) }, text = { Text(stringResource(R.string.cia_explicacion)) })
    trucos?.let { PantallaTrucos(m.ajustes, it) { trucos = null } }
    cerca?.let { PantallaCerca(m.ajustes, it) { cerca = null } }
    if (configurarMando) PantallaMando(m.ajustes, { configurarMando = false }, (ctx as MainActivity)::capturar)
    cerrado?.let { j ->
        fun abrir(compatible: Boolean) { cerrado = null; m.ajustes.abriendo = null; JuegoActivity.abrir(ctx, j, compatible = compatible) }
        AlertDialog({ cerrado = null }, { TextButton({ abrir(true) }) { Text(stringResource(R.string.abrir_compatible)) } },
            dismissButton = { TextButton({ abrir(false) }) { Text(stringResource(R.string.abrir_normal)) } },
            title = { Text(stringResource(R.string.cerrado_titulo)) }, text = { Text(stringResource(R.string.cerrado_detalle)) })
    }
}

/** Lo que sale por encima de todo: instalar un .cia y la versión nueva de la app. */
@Composable
private fun Avisos(m: Modelo) {
    val actividad = LocalContext.current as MainActivity
    m.instalando?.let { nombre ->
        // Si la pantalla se apaga, Android puede parar la instalación a medias.
        DisposableEffect(Unit) {
            val marca = android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON
            actividad.window.addFlags(marca)
            onDispose { actividad.window.clearFlags(marca) }
        }
        AlertDialog({}, {}, title = { Text(stringResource(R.string.cia_instalando)) }, text = {
            Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
                Text(nombre, maxLines = 3, overflow = TextOverflow.Ellipsis)
                LinearProgressIndicator({ m.avance }, Modifier.fillMaxWidth())
                Text(stringResource(R.string.cia_no_salgas), style = MaterialTheme.typography.bodySmall)
            }
        })
    }
    m.informe?.let { t ->
        AlertDialog({ m.informe = null }, { TextButton({ m.informe = null }) { Text(stringResource(R.string.listo)) } },
            title = { Text(stringResource(R.string.cia)) }, text = { Text(t, Modifier.verticalScroll(rememberScrollState())) })
    }
    // Android exige este permiso una vez. Se pide antes de descargar y al volver sigue solo.
    val permiso = rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) {
        if (actividad.packageManager.canRequestPackageInstalls()) m.actualizar(actividad)
    }
    fun actualizar() {
        if (actividad.packageManager.canRequestPackageInstalls()) { m.actualizar(actividad); return }
        Toast.makeText(actividad, R.string.novedad_permiso, Toast.LENGTH_LONG).show()
        permiso.launch(Intent(android.provider.Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, Uri.parse("package:${actividad.packageName}")))
    }
    val n = m.novedad ?: return
    if (m.instalando != null || m.informe != null) return
    if (m.bajando) AlertDialog({}, { TextButton({ m.bajando = false }) { Text(stringResource(R.string.cancelar)) } },
        title = { Text(stringResource(R.string.novedad_bajando, n.version)) }, text = { LinearProgressIndicator({ m.bajado }, Modifier.fillMaxWidth()) })
    else AlertDialog({ m.novedad = null }, { TextButton(::actualizar) { Text(stringResource(R.string.novedad_si)) } },
        dismissButton = {
            TextButton({ m.ajustes.omitida = n.version; m.novedad = null }) { Text(stringResource(R.string.novedad_omitir)) }
            TextButton({ m.novedad = null }) { Text(stringResource(R.string.novedad_no)) }
        },
        title = { Text(stringResource(R.string.novedad_titulo)) }, text = {
            Column(Modifier.verticalScroll(rememberScrollState())) {
                Text(stringResource(R.string.novedad_texto, n.version, BuildConfig.VERSION_NAME, (n.tamano / 1048576f).roundToInt()))
                if (n.notas.isNotBlank()) Text(n.notas, Modifier.padding(top = 12.dp), style = MaterialTheme.typography.bodySmall)
            }
        })
}

@Composable
private fun Bienvenida(elegir: () -> Unit) = Column(
    Modifier.fillMaxSize().safeDrawingPadding().verticalScroll(rememberScrollState()).padding(32.dp), Arrangement.Center, Alignment.CenterHorizontally,
) {
    Image(painterResource(R.drawable.icono_frente), null, Modifier.size(200.dp))
    Text(stringResource(R.string.app), style = MaterialTheme.typography.headlineLarge)
    Spacer(Modifier.height(16.dp))
    Text(stringResource(R.string.bienvenida), style = MaterialTheme.typography.titleMedium, textAlign = TextAlign.Center)
    Spacer(Modifier.height(8.dp))
    Text(stringResource(R.string.bienvenida_detalle), color = MaterialTheme.colorScheme.onSurfaceVariant, textAlign = TextAlign.Center)
    Spacer(Modifier.height(28.dp))
    Button(elegir) { Text(stringResource(R.string.elegir_carpeta)) }
}

@Composable
internal fun Titulo(texto: String) =
    Text(texto, Modifier.padding(start = 20.dp, end = 20.dp, top = 16.dp, bottom = 8.dp), style = MaterialTheme.typography.headlineMedium)

@Composable
internal fun Vacio(texto: String, boton: String? = null, alPulsar: () -> Unit = {}) =
    Column(Modifier.fillMaxSize().padding(32.dp), Arrangement.Center, Alignment.CenterHorizontally) {
        Text(texto, color = MaterialTheme.colorScheme.onSurfaceVariant, textAlign = TextAlign.Center)
        if (boton != null) { Spacer(Modifier.height(16.dp)); FilledTonalButton(alPulsar) { Text(boton) } }
    }

/** Para buscar sin fijarse en tildes ni mayúsculas: "pokemon" encuentra "Pokémon". */
internal fun simple(s: String) = Normalizer.normalize(s, Normalizer.Form.NFD).replace(Regex("\\p{Mn}+"), "").lowercase()

@Composable
private fun Juegos(m: Modelo, elegir: () -> Unit, jugar: (Juego) -> Unit, opciones: (Juego) -> Unit) = Column {
    var texto by rememberSaveable { mutableStateOf("") }
    Row(Modifier.padding(start = 16.dp, end = 4.dp, top = 12.dp, bottom = 8.dp), verticalAlignment = Alignment.CenterVertically) {
        // Con un mando, Android le daría el foco al abrir la app y saldría el teclado: solo al tocarlo.
        val modo = LocalInputModeManager.current
        TextField(texto, { texto = it }, Modifier.weight(1f).focusProperties { canFocus = modo.inputMode == InputMode.Touch }, singleLine = true, shape = RoundedCornerShape(28.dp),
            placeholder = { Text(stringResource(R.string.buscar)) }, leadingIcon = { Icon(painterResource(R.drawable.ic_buscar), null) },
            colors = TextFieldDefaults.colors(
                focusedIndicatorColor = androidx.compose.ui.graphics.Color.Transparent,
                unfocusedIndicatorColor = androidx.compose.ui.graphics.Color.Transparent))
        IconButton(m::recargar, enabled = !m.buscando) { Icon(painterResource(R.drawable.ic_recargar), stringResource(R.string.recargar)) }
    }
    if (m.buscando) LinearProgressIndicator(Modifier.fillMaxWidth())
    // Con juegos de las dos consolas, se puede ver solo una.
    var consola by rememberSaveable { mutableIntStateOf(0) }
    val mezcla = remember(m.juegos) { m.juegos.any { it.n3ds } && m.juegos.any { !it.n3ds } }
    if (mezcla) Row(Modifier.padding(horizontal = 16.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        listOf(stringResource(R.string.todos), "DS", "3DS").forEachIndexed { i, s -> FilterChip(consola == i, { consola = i }, { Text(s) }) }
    }
    val lista = remember(texto, m.juegos, consola, mezcla) {
        val t = simple(texto.trim())
        m.juegos.filter { !mezcla || consola == 0 || it.n3ds == (consola == 2) }.filter { t.isEmpty() || t in simple(it.titulo) || t in simple(it.archivo) }
    }
    when {
        m.perdida -> Vacio(stringResource(R.string.carpeta_perdida), stringResource(R.string.elegir_carpeta), elegir)
        m.juegos.isEmpty() -> if (!m.buscando) Vacio(stringResource(R.string.sin_juegos), stringResource(R.string.elegir_carpeta), elegir)
        lista.isEmpty() -> Vacio(stringResource(R.string.sin_resultados))
        else -> Cuadricula(m, lista, jugar, opciones)
    }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun Cuadricula(m: Modelo, juegos: List<Juego>, jugar: (Juego) -> Unit, opciones: (Juego) -> Unit) =
    LazyVerticalGrid(GridCells.Adaptive(108.dp), Modifier.fillMaxSize(), contentPadding = PaddingValues(16.dp),
        horizontalArrangement = Arrangement.spacedBy(14.dp), verticalArrangement = Arrangement.spacedBy(18.dp)) {
        items(juegos, key = { it.uri }) { j ->
            Column(Modifier.clip(RoundedCornerShape(14.dp)).combinedClickable(onLongClick = { opciones(j) }) { jugar(j) }) {
                Portada(m, j, Modifier.fillMaxWidth().aspectRatio(1.1f))
                Text(j.titulo, Modifier.padding(horizontal = 4.dp, vertical = 6.dp), maxLines = 2, minLines = 2,
                    overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.labelLarge)
            }
        }
    }

@Composable
private fun Portada(m: Modelo, j: Juego, mod: Modifier) {
    val version = m.portadas[j.portada] ?: 0
    val imagen by produceState(m.imagenes[j.uri], j.uri, version) {
        value = m.imagenes[j.uri] ?: withContext(Dispatchers.IO) { m.biblioteca.imagen(j) }?.also { m.imagenes.put(j.uri, it) }
    }
    Box(mod.clip(RoundedCornerShape(14.dp)).background(MaterialTheme.colorScheme.surfaceContainerHigh), Alignment.Center) {
        val (bmp, portada) = imagen ?: return@Box
        if (portada) Image(bmp.asImageBitmap(), null, Modifier.fillMaxSize(), contentScale = ContentScale.Crop)
        // El icono del juego es de 32x32 (48x48 en 3DS): ampliado con los píxeles nítidos.
        else Image(bmp.asImageBitmap(), null, Modifier.fillMaxSize(0.7f), contentScale = ContentScale.Fit, filterQuality = FilterQuality.None)
    }
}

// -------------------------------------------------------------------- Opciones de un juego (dejar el dedo pulsado)
@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun Opciones(m: Modelo, j: Juego, trucos: (Juego) -> Unit, cerca: (Juego) -> Unit, cia: () -> Unit, cerrar: () -> Unit) {
    val ctx = LocalContext.current
    val a = m.ajustes
    val partida = if (j.n3ds) a.partida3ds(j) else a.partida(j.archivo)
    val hayPartida = if (j.n3ds) Partida3ds.hay(partida) else partida.exists()
    var preguntar by remember { mutableStateOf(false) }
    var quitar by remember { mutableStateOf(false) }
    val versiones by produceState<Cia.Versiones?>(null, j.uri) { value = withContext(Dispatchers.IO) { Cia.versiones(ctx, a, m.biblioteca, j) } }
    fun avisar(t: Int) = Toast.makeText(ctx, t, Toast.LENGTH_SHORT).show()

    val exportar = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument(if (j.n3ds) "application/zip" else "application/octet-stream")) { uri ->
        if (uri != null) {
            avisar(try {
                ctx.contentResolver.openOutputStream(uri, "wt")!!.use { s -> if (j.n3ds) Partida3ds.exportar(partida, s) else partida.inputStream().use { it.copyTo(s) } }
                R.string.exportada
            } catch (_: Exception) { R.string.fallo_archivo })
            cerrar()
        }
    }
    val importar = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) {
            avisar(if (j.n3ds) try {
                if (Partida3ds.importar(ctx.contentResolver.openInputStream(uri)!!, partida)) { a.estadoAuto(j.archivo).delete(); R.string.importada }
                else R.string.partida3ds_invalida
            } catch (_: Exception) { R.string.fallo_archivo } else try {
                // Las partidas de DS llegan como mucho a 8 MB (32 MB las NAND, muy raras).
                val datos = ctx.contentResolver.openInputStream(uri)!!.use { s ->
                    val salida = java.io.ByteArrayOutputStream()
                    val b = ByteArray(1 shl 16)
                    while (salida.size() <= 33 shl 20) { val n = s.read(b); if (n < 0) break; salida.write(b, 0, n) }
                    salida.toByteArray()
                }
                if (datos.size < 512 || datos.size > 33 shl 20) R.string.sav_invalido
                else {
                    val tmp = File(partida.path + ".tmp")
                    tmp.writeBytes(datos)
                    val listo = !partida.exists() || partida.renameTo(File(partida.path + ".anterior"))
                    // El estado de la última vez es de la partida vieja: ya no vale.
                    if (listo && tmp.renameTo(partida)) { a.estadoAuto(j.archivo).delete(); R.string.importada } else R.string.fallo_archivo
                }
            } catch (_: Exception) { R.string.fallo_archivo })
            cerrar()
        }
    }

    ModalBottomSheet(cerrar, sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)) {
        Column(Modifier.verticalScroll(rememberScrollState()).padding(bottom = 16.dp)) {
            Row(Modifier.padding(horizontal = 20.dp), verticalAlignment = Alignment.CenterVertically) {
                Portada(m, j, Modifier.width(76.dp).aspectRatio(1.1f))
                Spacer(Modifier.width(16.dp))
                Column {
                    Text(j.titulo, style = MaterialTheme.typography.titleLarge, maxLines = 2, overflow = TextOverflow.Ellipsis)
                    val fecha = a.jugado(j.uri).takeIf { it > 0 }?.let { " · " + DateFormat.getDateInstance(DateFormat.MEDIUM).format(Date(it)) } ?: ""
                    Text("${(j.tamano / 1048576f).roundToInt()} MB$fecha", color = MaterialTheme.colorScheme.onSurfaceVariant)
                    versiones?.let { v ->
                        @Composable fun linea(t: Int, q: String) = Text(stringResource(t, q), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                        v.juego?.let { linea(R.string.version_juego, it) }
                        if (j.n3ds && j.id3ds.isNotEmpty()) {
                            linea(R.string.version_actualizacion, v.actualizacion ?: stringResource(R.string.version_no))
                            linea(R.string.version_dlc, v.dlc ?: stringResource(R.string.version_no))
                        }
                    }
                }
            }
            val sigue = a.estadoAuto(j.archivo).exists()
            Button({ cerrar(); JuegoActivity.abrir(ctx, j) }, Modifier.fillMaxWidth().padding(20.dp)) {
                Text(stringResource(if (sigue) R.string.continuar else R.string.jugar))
            }
            if (sigue) Fila(stringResource(R.string.desde_cero), stringResource(R.string.desde_cero_detalle)) { cerrar(); JuegoActivity.abrir(ctx, j, desdeCero = true) }
            if (!j.n3ds) Fila(stringResource(R.string.cerca), stringResource(R.string.cerca_fila)) { cerrar(); cerca(j) }
            else Fila(stringResource(R.string.salas), stringResource(R.string.salas_fila)) { cerrar(); JuegoActivity.abrir(ctx, j, sala = true) }
            Fila(stringResource(R.string.trucos)) { cerrar(); trucos(j) }
            // Sin su número de título (juego cifrado o comprimido) no se sabe cuál es su carpeta.
            if (!j.n3ds || j.id3ds.isNotEmpty()) Fila(stringResource(if (j.n3ds) R.string.exportar3ds else R.string.exportar)) {
                if (hayPartida) exportar.launch(if (j.n3ds) "${sinExtension(j.archivo)}.zip" else partida.name) else avisar(R.string.sin_partida)
            }
            if (!j.n3ds || j.id3ds.isNotEmpty()) Fila(stringResource(if (j.n3ds) R.string.importar3ds else R.string.importar)) { if (hayPartida) preguntar = true else importar.launch(arrayOf("*/*")) }
            if (!j.n3ds) RanuraGba(a, j)
            if (j.n3ds) Fila(stringResource(R.string.cia_para_juego)) { cerrar(); cia() }
            if (j.instalado) Fila(stringResource(R.string.desinstalar), stringResource(R.string.desinstalar_detalle)) { quitar = true }
            Fila(stringResource(R.string.atajo)) { cerrar(); if (!ponerAtajo(ctx, j, m.biblioteca.imagen(j)?.first)) avisar(R.string.atajo_fallo) }
        }
    }
    if (quitar) AlertDialog({ quitar = false }, { TextButton({ quitar = false; cerrar(); m.desinstalar(j) }) { Text(stringResource(R.string.desinstalar)) } },
        dismissButton = { TextButton({ quitar = false }) { Text(stringResource(R.string.cancelar)) } },
        title = { Text(j.titulo) }, text = { Text(stringResource(R.string.desinstalar_aviso)) })
    if (preguntar) AlertDialog({ preguntar = false },
        { TextButton({ preguntar = false; importar.launch(arrayOf("*/*")) }) { Text(stringResource(R.string.reemplazar)) } },
        dismissButton = { TextButton({ preguntar = false }) { Text(stringResource(R.string.cancelar)) } },
        title = { Text(stringResource(R.string.importar_titulo)) }, text = { Text(stringResource(if (j.n3ds) R.string.importar_aviso_3ds else R.string.importar_aviso)) })
}

private fun ponerAtajo(ctx: android.content.Context, j: Juego, imagen: Bitmap?): Boolean {
    val gestor = ctx.getSystemService(ShortcutManager::class.java)
    if (gestor?.isRequestPinShortcutSupported != true) return false
    val icono = if (imagen == null) IconoAndroid.createWithResource(ctx, R.mipmap.icono) else {
        // El centro de la portada. Android recorta el icono y solo enseña los 2/3 de en medio.
        val lado = minOf(imagen.width, imagen.height)
        val x = (imagen.width - lado) / 2
        val y = (imagen.height - lado) / 2
        val b = Bitmap.createBitmap(324, 324, Bitmap.Config.ARGB_8888)
        val c = Canvas(b)
        c.drawColor(0xFF23232B.toInt())
        c.drawBitmap(imagen, android.graphics.Rect(x, y, x + lado, y + lado), android.graphics.Rect(48, 48, 276, 276),
            android.graphics.Paint(if (imagen.width > 64) android.graphics.Paint.FILTER_BITMAP_FLAG else 0))
        IconoAndroid.createWithAdaptiveBitmap(b)
    }
    val intent = Intent(ctx, MainActivity::class.java).setAction(Intent.ACTION_VIEW).putExtra("juego", j.uri)
    return gestor.requestPinShortcut(ShortcutInfo.Builder(ctx, j.uri).setShortLabel(j.titulo).setIcon(icono).setIntent(intent).build(), null)
}

/** Lo que hay puesto en la ranura de Game Boy Advance con este juego. */
@Composable
private fun RanuraGba(a: Ajustes, j: Juego) {
    val ctx = LocalContext.current
    var puesto by remember { mutableStateOf(a.gba(j.archivo)) }
    var eligiendo by remember { mutableStateOf(false) }
    fun poner(v: String) { puesto = v; a.ponerGba(j.archivo, v) }
    /** Copia a la app lo que se eligió y devuelve dónde quedó. */
    fun copiar(uri: Uri, destino: (String) -> File?): File? = try {
        val nombre = ctx.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { c -> if (c.moveToFirst()) c.getString(0) else null } ?: ""
        destino(File(nombre).name)?.also { f ->
            val tmp = File(f.path + ".tmp")
            ctx.contentResolver.openInputStream(uri)!!.use { s -> tmp.outputStream().use { s.copyTo(it) } }
            if (f.exists()) f.renameTo(File(f.path + ".anterior"))
            tmp.renameTo(f)
        }
    } catch (_: Exception) { null }
    val elegirJuego = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) copiar(uri) { n -> if (n.endsWith(".gba", true)) File(a.juegosGba, n) else null }?.let { poner(it.path) }
            ?: Toast.makeText(ctx, R.string.gba_malo, Toast.LENGTH_LONG).show()
    }
    val elegirPartida = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) Toast.makeText(ctx, if (copiar(uri) { n -> if (n.endsWith(".sav", true)) a.partidaGba(File(puesto)) else null } != null)
            R.string.importada else R.string.fallo_archivo, Toast.LENGTH_SHORT).show()
    }
    val conJuego = puesto.isNotEmpty() && puesto != "vibracion" && puesto != "memoria"
    Fila(stringResource(R.string.gba), when {
        puesto.isEmpty() -> stringResource(R.string.vacio)
        puesto == "vibracion" -> stringResource(R.string.gba_vibracion)
        puesto == "memoria" -> stringResource(R.string.gba_memoria)
        else -> File(puesto).name
    }) { eligiendo = true }
    if (conJuego) Fila(stringResource(R.string.gba_partida)) { elegirPartida.launch(arrayOf("*/*")) }
    if (eligiendo) AlertDialog({ eligiendo = false }, { TextButton({ eligiendo = false }) { Text(stringResource(R.string.cancelar)) } },
        title = { Text(stringResource(R.string.gba)) }, text = {
            Column {
                Text(stringResource(R.string.gba_detalle))
                Fila(stringResource(R.string.vacio)) { poner(""); eligiendo = false }
                Fila(stringResource(R.string.gba_juego)) { eligiendo = false; elegirJuego.launch(arrayOf("*/*")) }
                Fila(stringResource(R.string.gba_vibracion)) { poner("vibracion"); eligiendo = false }
                Fila(stringResource(R.string.gba_memoria)) { poner("memoria"); eligiendo = false }
            }
        })
}

@Composable
internal fun Fila(texto: String, detalle: String? = null, final: @Composable () -> Unit = {}, alPulsar: () -> Unit) =
    Row(Modifier.fillMaxWidth().clickable(onClick = alPulsar).padding(horizontal = 20.dp, vertical = 14.dp), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Text(texto, style = MaterialTheme.typography.bodyLarge)
            if (detalle != null) Text(detalle, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        final()
    }

// -------------------------------------------------------------------- Ajustes
@Composable
private fun PantallaAjustes(m: Modelo, mando: () -> Unit, cia: () -> Unit, elegir: () -> Unit) = Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState())) {
    val a = m.ajustes
    val ctx = LocalContext.current
    fun avisar(t: Int) = Toast.makeText(ctx, t, Toast.LENGTH_LONG).show()
    Titulo(stringResource(R.string.ajustes))

    Grupo(R.string.grupo_biblioteca)
    val carpeta = m.carpeta?.lastPathSegment?.substringAfter(':')?.ifEmpty { "/" } ?: stringResource(R.string.sin_carpeta)
    Fila(stringResource(R.string.cambiar_carpeta), carpeta, alPulsar = elegir)
    Fila(stringResource(R.string.cia), stringResource(R.string.cia_detalle), alPulsar = cia)
    Interruptor(R.string.portadas, R.string.portadas_detalle, a.portadas) { a.portadas = it; m.descargarPortadas() }

    Grupo(R.string.grupo_imagen)
    Eleccion(R.string.resolucion, R.string.resolucion_detalle, listOf(1 to stringResource(R.string.original)) + (2..8).map { it to "$it×" }, a.resolucion) { a.resolucion = it }
    Eleccion(R.string.resolucion3ds, R.string.resolucion3ds_detalle, listOf(1 to stringResource(R.string.original)) + (2..5).map { it to "$it×" }, a.resolucion3ds) { a.resolucion3ds = it }
    Eleccion(R.string.filtro, null, Filtro.entries.map { f ->
        f to (f.nombre ?: stringResource(when (f) {
            Filtro.NITIDO -> R.string.filtro_nitido; Filtro.SUAVE -> R.string.filtro_suave; Filtro.LCD -> R.string.filtro_lcd; else -> R.string.filtro_lineas
        }))
    }, a.filtro) { a.filtro = it }
    var hayFondo by remember { mutableStateOf(a.fondo.exists()) }
    val tarea = rememberCoroutineScope()
    val elegirFondo = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) tarea.launch {
            val bien = withContext(Dispatchers.IO) { guardarFondo(ctx, uri, a.fondo) }
            if (bien) hayFondo = true else avisar(R.string.fondo_malo)
        }
    }
    Fila(stringResource(R.string.fondo), stringResource(if (hayFondo) R.string.fondo_puesto else R.string.fondo_negro),
        { if (hayFondo) TextButton({ a.fondo.delete(); hayFondo = false }) { Text(stringResource(R.string.quitar)) } }) { elegirFondo.launch(arrayOf("image/*")) }

    Grupo(R.string.grupo_juego)
    Deslizador(R.string.sonido, a.volumen, 0f..1f) { a.volumen = it }
    Eleccion(R.string.rapido, null, listOf(2 to "2×", 3 to "3×", 4 to "4×", 0 to stringResource(R.string.maxima)), a.rapido) { a.rapido = it }
    Interruptor(R.string.rebobinar, R.string.rebobinar_detalle, a.rebobinar) { a.rebobinar = it }
    var microfono by remember { mutableIntStateOf(a.microfono) }
    var respuestas by remember { mutableIntStateOf(0) }
    fun ponerMicrofono(n: Int) { microfono = n; a.microfono = n }
    val permiso = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { si ->
        respuestas++ // vuelve a dibujar la elección: hasta aquí salía marcada sin tener permiso
        if (si) ponerMicrofono(2) else avisar(R.string.microfono_sin_permiso)
    }
    key(microfono, respuestas) {
        Eleccion(R.string.microfono, R.string.microfono_detalle, listOf(0 to stringResource(R.string.apagado), 1 to stringResource(R.string.microfono_boton),
            2 to stringResource(R.string.microfono_movil)), microfono) {
            if (it == 2 && ctx.checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) permiso.launch(Manifest.permission.RECORD_AUDIO)
            else ponerMicrofono(it)
        }
    }
    Interruptor(R.string.ver_fps, null, a.verFps) { a.verFps = it }
    Interruptor(R.string.fresco, R.string.fresco_detalle, a.fresco) { a.fresco = it }

    Grupo(R.string.grupo_botones)
    Deslizador(R.string.opacidad, a.opacidad, 0.1f..1f) { a.opacidad = it }
    Interruptor(R.string.vibrar, null, a.vibrar) { a.vibrar = it }
    Fila(stringResource(R.string.mando), stringResource(R.string.mando_detalle), alPulsar = mando)

    Grupo(R.string.trucos)
    var hayLista by remember { mutableStateOf(a.listaTrucos.exists()) }
    val elegirLista = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) tarea.launch {
            val bien = withContext(Dispatchers.IO) {
                try {
                    val tmp = File(a.listaTrucos.path + ".tmp")
                    ctx.contentResolver.openInputStream(uri)!!.use { s -> tmp.outputStream().use { s.copyTo(it) } }
                    if (Trucos.esLista(tmp)) tmp.renameTo(a.listaTrucos) else { tmp.delete(); false }
                } catch (_: Exception) { false }
            }
            if (bien) hayLista = true
            avisar(if (bien) R.string.trucos_importados else R.string.trucos_malos)
        }
    }
    Fila(stringResource(R.string.trucos_importar), stringResource(if (hayLista) R.string.trucos_hay_lista else R.string.trucos_importar_detalle)) { elegirLista.launch(arrayOf("*/*")) }

    Grupo(R.string.logros)
    var usuario by remember { mutableStateOf(if (a.logrosFicha.isEmpty()) "" else a.logrosUsuario) }
    var entrando by remember { mutableStateOf(false) }
    Fila("RetroAchievements", if (usuario.isEmpty()) stringResource(R.string.logros_detalle) else stringResource(R.string.logros_dentro, usuario),
        { if (usuario.isNotEmpty()) TextButton({ a.logrosFicha = ""; usuario = "" }) { Text(stringResource(R.string.salir_cuenta)) } }) { if (usuario.isEmpty()) entrando = true }
    if (entrando) EntrarLogros(a) { entrando = false; usuario = if (a.logrosFicha.isEmpty()) "" else a.logrosUsuario }

    Grupo(R.string.grupo_consola)
    Eleccion(R.string.idioma_consola, R.string.idioma_detalle, listOf("español" to "Español", "inglés" to "English", "francés" to "Français",
        "alemán" to "Deutsch", "italiano" to "Italiano", "japonés" to "日本語"), a.idioma) { a.idioma = it }
    var duenio by remember { mutableStateOf(false) }
    Fila(stringResource(R.string.duenio), stringResource(R.string.duenio_detalle)) { duenio = true }
    if (duenio) DatosDuenio(a) { duenio = false }
    // Los mismos servidores que en Windows.
    Eleccion(R.string.internet, R.string.internet_detalle, listOf("" to stringResource(R.string.apagado), "178.62.43.212" to "Pokémon Classic / Kaeru",
        "5.161.56.11" to "WiiLink", "95.217.77.181" to "Wiimmfi"), a.internet) { a.internet = it }
    Interruptor(R.string.new3ds, R.string.new3ds_detalle, a.new3ds) { a.new3ds = it }
    Interruptor(R.string.compatible, R.string.compatible_detalle, a.compatible) { a.compatible = it }

    Grupo(R.string.grupo_app)
    Fila(stringResource(R.string.novedad_buscar), BuildConfig.VERSION_NAME) { m.buscarNovedad(true) }
    Interruptor(R.string.novedad_avisar, R.string.novedad_avisar_detalle, a.novedades) { a.novedades = it }

    val version = remember { ctx.packageManager.getPackageInfo(ctx.packageName, 0).versionName ?: "" }
    Text(stringResource(R.string.version, version), Modifier.padding(20.dp), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
}

/** Copia la imagen elegida, reducida si es enorme. */
private fun guardarFondo(ctx: android.content.Context, uri: Uri, destino: File): Boolean = try {
    val medida = BitmapFactory.Options().apply { inJustDecodeBounds = true }
    ctx.contentResolver.openInputStream(uri)!!.use { BitmapFactory.decodeStream(it, null, medida) }
    val op = BitmapFactory.Options()
    op.inSampleSize = 1
    while (maxOf(medida.outWidth, medida.outHeight) / op.inSampleSize > 3000) op.inSampleSize *= 2
    val b = ctx.contentResolver.openInputStream(uri)!!.use { BitmapFactory.decodeStream(it, null, op) }
    b != null && destino.outputStream().use { b.compress(Bitmap.CompressFormat.JPEG, 92, it) }
} catch (_: Exception) { false }

/** Los 16 colores entre los que elige el dueño de una DS. */
private val COLORES = longArrayOf(0xFF61829A, 0xFFBA4900, 0xFFFB0018, 0xFFFB8AFB, 0xFFFB9200, 0xFFF3E300, 0xFFAAFB00, 0xFF00FB00,
    0xFF00A238, 0xFF49DB8A, 0xFF30BAF3, 0xFF0059F3, 0xFF000092, 0xFF8A00D3, 0xFFD300EB, 0xFFFB0092)

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun DatosDuenio(a: Ajustes, cerrar: () -> Unit) {
    var apodo by remember { mutableStateOf(a.apodo) }
    var cumple by remember { mutableStateOf(a.cumple) }
    var color by remember { mutableIntStateOf(a.color) }
    val fecha = Regex("(\\d{1,2})/(\\d{1,2})").matchEntire(cumple)?.destructured?.let { (d, mes) -> d.toInt() in 1..31 && mes.toInt() in 1..12 } ?: cumple.isEmpty()
    AlertDialog(cerrar, { TextButton({ a.apodo = apodo.trim(); a.cumple = cumple; a.color = color; cerrar() }, enabled = fecha) { Text(stringResource(R.string.guardar)) } },
        dismissButton = { TextButton(cerrar) { Text(stringResource(R.string.cancelar)) } }, title = { Text(stringResource(R.string.duenio)) }, text = {
            Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
                OutlinedTextField(apodo, { apodo = it.take(10) }, label = { Text(stringResource(R.string.nombre)) }, singleLine = true)
                OutlinedTextField(cumple, { cumple = it.trim() }, label = { Text(stringResource(R.string.cumple)) }, singleLine = true, isError = !fecha)
                Text(stringResource(R.string.color))
                FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    COLORES.forEachIndexed { i, c ->
                        Box(Modifier.size(30.dp).clip(CircleShape).background(androidx.compose.ui.graphics.Color(c))
                            .border(if (i == color) 3.dp else 0.dp, if (i == color) MaterialTheme.colorScheme.onSurface else androidx.compose.ui.graphics.Color.Transparent, CircleShape)
                            .clickable { color = i })
                    }
                }
            }
        })
}

@Composable
internal fun Grupo(texto: Int) = Text(stringResource(texto), Modifier.padding(start = 20.dp, top = 18.dp, bottom = 4.dp),
    style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary)

@Composable
internal fun Interruptor(texto: Int, detalle: Int?, inicial: Boolean, cambiar: (Boolean) -> Unit) {
    var v by remember { mutableStateOf(inicial) }
    val poner = { n: Boolean -> v = n; cambiar(n) }
    Fila(stringResource(texto), detalle?.let { stringResource(it) }, { Switch(v, poner, Modifier.padding(start = 12.dp)) }) { poner(!v) }
}

@Composable
internal fun Deslizador(texto: Int, inicial: Float, rango: ClosedFloatingPointRange<Float>, cambiar: (Float) -> Unit) {
    var v by remember { mutableFloatStateOf(inicial) }
    Column(Modifier.padding(horizontal = 20.dp, vertical = 6.dp)) {
        Row { Text(stringResource(texto), Modifier.weight(1f)); Text("${(v * 100).roundToInt()} %", color = MaterialTheme.colorScheme.onSurfaceVariant) }
        Slider(v, { v = it }, valueRange = rango, onValueChangeFinished = { cambiar(v) })
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
internal fun <T> Eleccion(texto: Int, detalle: Int?, opciones: List<Pair<T, String>>, inicial: T, cambiar: (T) -> Unit) {
    var v by remember { mutableStateOf(inicial) }
    Column(Modifier.padding(horizontal = 20.dp, vertical = 8.dp)) {
        Text(stringResource(texto))
        if (detalle != null) Text(stringResource(detalle), style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
        FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            for ((valor, nombre) in opciones) FilterChip(v == valor, { v = valor; cambiar(valor) }, { Text(nombre) })
        }
    }
}
