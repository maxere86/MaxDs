package io.github.maxere86.larpds

import android.annotation.SuppressLint
import android.content.Context
import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import android.net.wifi.WifiManager
import android.os.Build
import android.provider.Settings
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.net.Inet4Address
import java.net.NetworkInterface

/** Juego inalámbrico con otros móviles de la misma red Wi-Fi (cpp/cerca.cpp). */
object Cerca {
    init { System.loadLibrary("melonds_libretro") }

    const val NADA = 0
    const val UNIENDOSE = 1
    const val LISTA = 2
    const val RECHAZADA = 3
    const val PERDIDA = 4

    class Partida(val direccion: String, val nombre: String, val juego: String, val jugadores: Int, val maximo: Int)
    class Jugador(val nombre: String, val yo: Boolean)
    class Estado(val fase: Int, val jugadores: List<Jugador>)

    private external fun crear(red: Long, nombre: ByteArray, juego: ByteArray): Boolean
    private external fun buscar(red: Long): Boolean
    private external fun unirse(red: Long, direccion: ByteArray, nombre: ByteArray): Boolean
    private external fun cerrar()
    private external fun partidas(): ByteArray
    private external fun estado(): ByteArray

    private var seguros: List<() -> Unit> = emptyList() // para devolver lo que se le pidió al Wi-Fi

    /** Con quién se está conectado, aunque el juego aún no esté abierto. */
    val conectado get() = mirar().fase == LISTA

    fun crear(ctx: Context, nombre: String, juego: String) = despertarWifi(ctx) { crear(red(ctx), nombre.toByteArray(), juego.toByteArray()) }
    fun buscar(ctx: Context) = despertarWifi(ctx) { buscar(red(ctx)) }
    fun unirse(ctx: Context, direccion: String, nombre: String) = despertarWifi(ctx) { unirse(red(ctx), direccion.trim().toByteArray(), nombre.toByteArray()) }

    @Synchronized
    fun terminar() { cerrar(); dormir() }

    /** Deja que el Wi-Fi vuelva a ahorrar batería. */
    @Synchronized
    fun dormir() { seguros.forEach { it() }; seguros = emptyList() }

    fun encontradas(): List<Partida> = String(partidas()).lines().mapNotNull { l ->
        val c = l.split('\t')
        if (c.size == 5) Partida(c[0], c[1], c[2], c[3].toInt(), c[4].toInt()) else null
    }

    fun mirar(): Estado {
        val l = String(estado()).lines()
        return Estado(l[0].toInt(), l.drop(1).filter { it.isNotEmpty() }.map { Jugador(it.drop(1), it[0] == '*') })
    }

    /** Que el Wi-Fi no se duerma entre paquetes ni descarte la búsqueda. */
    @Synchronized
    fun despertarWifi(ctx: Context, hacer: () -> Boolean): Boolean {
        if (seguros.isEmpty()) try {
            val wifi = ctx.applicationContext.getSystemService(WifiManager::class.java)
            @Suppress("DEPRECATION")
            val modo = if (Build.VERSION.SDK_INT >= 29) WifiManager.WIFI_MODE_FULL_LOW_LATENCY else WifiManager.WIFI_MODE_FULL_HIGH_PERF
            val despierto = wifi.createWifiLock(modo, "larpDs").apply { setReferenceCounted(false); acquire() }
            val todos = wifi.createMulticastLock("larpDs").apply { setReferenceCounted(false); acquire() }
            seguros = listOf({ if (despierto.isHeld) despierto.release() }, { if (todos.isHeld) todos.release() })
        } catch (_: Exception) { } // sin Wi-Fi en el aparato: se intenta igual
        return hacer()
    }

    /** El Wi-Fi, por si el móvil prefiere los datos porque esa red no tiene internet. 0 = la que toque (punto de acceso). */
    @Suppress("DEPRECATION")
    private fun red(ctx: Context): Long {
        val c = ctx.getSystemService(ConnectivityManager::class.java)
        return c.allNetworks.find {
            val n = c.getNetworkCapabilities(it)
            n != null && n.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) && !n.hasTransport(NetworkCapabilities.TRANSPORT_VPN)
        }?.networkHandle ?: 0
    }

    /** Las direcciones de este móvil en su red, por si la búsqueda no lo encuentra. */
    fun direcciones(): List<String> = try {
        NetworkInterface.getNetworkInterfaces().toList().filter { it.isUp && !it.isLoopback && it.supportsMulticast() && !it.isPointToPoint }
            .filterNot { it.name.startsWith("rmnet") || it.name.startsWith("ccmni") } // los datos móviles
            .flatMap { it.inetAddresses.toList() }.filterIsInstance<Inet4Address>().filter { it.isSiteLocalAddress }.mapNotNull { it.hostAddress }
    } catch (_: Exception) { emptyList() }

    @SuppressLint("HardwareIds")
    fun nombrePropio(ctx: Context, a: Ajustes): String =
        a.apodo.ifEmpty { Settings.Global.getString(ctx.contentResolver, "device_name") ?: Build.MODEL }
}

/** Crear una partida cercana o unirse a una, antes de encender el juego. */
@Composable
fun PantallaCerca(ajustes: Ajustes, juego: Juego, cerrar: () -> Unit) {
    val ctx = LocalContext.current
    val tareas = rememberCoroutineScope()
    val nombre = remember { Cerca.nombrePropio(ctx, ajustes) }
    var estado by remember { mutableStateOf(Cerca.Estado(Cerca.NADA, emptyList())) }
    var partidas by remember { mutableStateOf(emptyList<Cerca.Partida>()) }
    var direccion by remember { mutableStateOf("") }
    var fallo by remember { mutableIntStateOf(0) }
    var creada by remember { mutableStateOf(false) }
    var ocupado by remember { mutableStateOf(true) }

    fun hacer(error: Int, orden: () -> Boolean) {
        if (ocupado) return
        ocupado = true
        fallo = 0
        tareas.launch {
            val bien = withContext(Dispatchers.IO) { orden() }
            if (!bien) { fallo = error; withContext(Dispatchers.IO) { Cerca.buscar(ctx) } }
            ocupado = false
        }
    }
    fun salir() { Thread { Cerca.terminar() }.start(); cerrar() }

    LaunchedEffect(Unit) {
        withContext(Dispatchers.IO) { Cerca.buscar(ctx) }
        ocupado = false
        while (true) {
            if (!ocupado) {
                val e = Cerca.mirar()
                if (e.fase == Cerca.RECHAZADA || e.fase == Cerca.PERDIDA) {
                    fallo = if (e.fase == Cerca.PERDIDA) R.string.cerca_perdida else R.string.cerca_rechazada
                    withContext(Dispatchers.IO) { Cerca.buscar(ctx) }
                }
                estado = Cerca.mirar()
                partidas = Cerca.encontradas()
            }
            delay(400)
        }
    }

    PantallaEntera(stringResource(R.string.cerca), ::salir) {
        Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(horizontal = 20.dp, vertical = 8.dp),
            verticalArrangement = Arrangement.spacedBy(14.dp)) {
            Text(juego.titulo, style = MaterialTheme.typography.titleMedium)
            if (fallo != 0) Text(stringResource(fallo), color = MaterialTheme.colorScheme.error)
            when (estado.fase) {
                Cerca.LISTA -> {
                    Card(Modifier.fillMaxWidth()) {
                        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                            Text(stringResource(R.string.cerca_jugadores), style = MaterialTheme.typography.titleSmall)
                            for (j in estado.jugadores) Text(if (j.yo) stringResource(R.string.cerca_yo, j.nombre) else j.nombre)
                            if (estado.jugadores.size < 2) Row(verticalAlignment = Alignment.CenterVertically) {
                                CircularProgressIndicator(Modifier.size(18.dp), strokeWidth = 2.dp)
                                Text(stringResource(R.string.cerca_esperando), Modifier.padding(start = 12.dp))
                            }
                        }
                    }
                    if (creada) {
                        val mias = remember { Cerca.direcciones() }
                        if (mias.isNotEmpty()) Text(stringResource(R.string.cerca_mi_direccion, mias.joinToString("  ")),
                            style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                    }
                    Text(stringResource(R.string.cerca_abrir_detalle))
                    Button({ cerrar(); JuegoActivity.abrir(ctx, juego, desdeCero = true, cerca = true) }, Modifier.fillMaxWidth()) { Text(stringResource(R.string.cerca_abrir)) }
                    OutlinedButton(::salir, Modifier.fillMaxWidth()) { Text(stringResource(R.string.cerca_salir)) }
                }
                Cerca.UNIENDOSE -> Row(verticalAlignment = Alignment.CenterVertically) {
                    CircularProgressIndicator(Modifier.size(22.dp), strokeWidth = 2.dp)
                    Text(stringResource(R.string.cerca_uniendose), Modifier.padding(start = 12.dp))
                }
                else -> {
                    Text(stringResource(R.string.cerca_detalle))
                    Button({ hacer(R.string.cerca_fallo) { Cerca.crear(ctx, nombre, juego.titulo) }; creada = true },
                        Modifier.fillMaxWidth(), enabled = !ocupado) { Text(stringResource(R.string.cerca_crear)) }
                    Text(stringResource(R.string.cerca_encontradas), style = MaterialTheme.typography.titleSmall)
                    for (p in partidas) Card({ creada = false; hacer(R.string.cerca_fallo) { Cerca.unirse(ctx, p.direccion, nombre) } },
                        Modifier.fillMaxWidth(), enabled = !ocupado && p.jugadores < p.maximo) {
                        Column(Modifier.padding(16.dp)) {
                            Text(p.nombre, style = MaterialTheme.typography.titleMedium)
                            Text("${p.juego} · ${p.jugadores}/${p.maximo}", color = MaterialTheme.colorScheme.onSurfaceVariant)
                        }
                    }
                    if (partidas.isEmpty()) Row(verticalAlignment = Alignment.CenterVertically) {
                        CircularProgressIndicator(Modifier.size(18.dp), strokeWidth = 2.dp)
                        Text(stringResource(R.string.cerca_buscando), Modifier.padding(start = 12.dp))
                    }
                    Row(horizontalArrangement = Arrangement.spacedBy(10.dp), verticalAlignment = Alignment.CenterVertically) {
                        OutlinedTextField(direccion, { direccion = it }, Modifier.weight(1f), singleLine = true,
                            label = { Text(stringResource(R.string.cerca_direccion)) }, keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri))
                        FilledTonalButton({ creada = false; hacer(R.string.cerca_direccion_mala) { Cerca.unirse(ctx, direccion, nombre) } },
                            enabled = !ocupado && direccion.isNotBlank()) { Text(stringResource(R.string.cerca_unirse)) }
                    }
                }
            }
        }
    }
}
