package io.github.maxere86.larpds

import android.content.Context
import android.content.Intent
import android.content.pm.ActivityInfo
import android.content.res.Configuration
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Rect
import android.hardware.input.InputManager
import android.media.AudioAttributes
import android.media.AudioFocusRequest
import android.media.AudioManager
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.PowerManager
import android.os.VibrationEffect
import android.os.Vibrator
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.View
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.view.WindowManager
import android.widget.FrameLayout
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.OnBackPressedCallback
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import kotlinx.coroutines.delay
import java.util.concurrent.Executors
import kotlin.math.roundToInt
import kotlin.math.abs

class JuegoActivity : ComponentActivity(), SurfaceHolder.Callback {
    private enum class Fase { ABRIENDO, JUGANDO, MENU, EDITANDO, ERROR }
    private enum class Panel { TRUCOS, GUARDAR, CARGAR, REBOBINAR, LOGROS, SALA }
    private class Aviso(val titulo: String, val texto: String, val imagen: String)

    private lateinit var ajustes: Ajustes
    private lateinit var juego: Juego
    private lateinit var mando: MandoTactil
    private lateinit var imagen: SurfaceView
    private var fase by mutableStateOf(Fase.ABRIENDO)
    private var error by mutableIntStateOf(0)
    private var panel by mutableStateOf<Panel?>(null)   // encima del menú
    private var aviso by mutableStateOf<Aviso?>(null)    // de los logros
    private var disposicion by mutableStateOf(Disposicion.GRANDE)

    private var cerca = false           // jugando con otros móviles (Cerca.kt)
    private var conmigo by mutableStateOf(emptyList<String>())

    private var sala by mutableStateOf(Sala()) // de 3DS (Salas.kt)
    private val chat = mutableStateListOf<String>()
    private var falloSala by mutableIntStateOf(0)
    private var ordenSala by mutableStateOf(false) // creando, entrando o saliendo
    /** Con otros jugadores la consola no se puede parar, acelerar ni volver atrás. */
    private val acompanado get() = cerca || sala.fase == Sala.DENTRO

    private var ocultoElegido by mutableStateOf<Boolean?>(null) // el botón tocado al editar

    private var listo = false           // el motor tiene el juego abierto
    private var visible = false         // la actividad está delante
    private var ventana = false         // hay dónde dibujar
    private var rects: FloatArray? = null
    private lateinit var mapa: Mapa
    private val pulsadas = HashMap<Int, Accion>() // teclas de un mando de verdad
    private val gatillos = Gatillos { tecla, si -> if (fase == Fase.JUGANDO || !si) tecla(tecla, si) }
    private var ultimoMando = -1        // de qué aparato llegó lo último
    private var ejes = 0                // su cruceta y su stick
    private var tactiles = 0
    private val reloj = Handler(Looper.getMainLooper())
    private val sinCierres = Runnable { ajustes.abriendo = null }

    override fun onCreate(guardado: Bundle?) {
        super.onCreate(guardado)
        ajustes = Ajustes(this)
        juego = Juego(intent.getStringExtra("uri")!!, intent.getStringExtra("archivo")!!, intent.getStringExtra("titulo")!!,
            intent.getStringExtra("codigo") ?: "", intent.getLongExtra("tamano", 0), intent.getBooleanExtra("zip", false),
            intent.getBooleanExtra("n3ds", false), intent.getStringExtra("id3ds") ?: "")
        cerca = intent.getBooleanExtra("cerca", false) && Cerca.conectado
        disposicion = ajustes.disposicion
        mapa = Mapa(ajustes)
        volumeControlStream = AudioManager.STREAM_MUSIC
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)

        imagen = SurfaceView(this).apply { holder.addCallback(this@JuegoActivity) }
        mando = MandoTactil(this, ajustes, juego.n3ds).apply {
            alPulsarBotones = { tactiles = it; enviarBotones() }
            alTocarPantalla = { x, y -> if (listo) Motor.tactil(x, y) }
            alColocarPantallas = { rects = it; if (listo) Motor.pantallas(it) }
            alAbrirMenu = ::abrirMenu
            alPulsarRapido = ::alternarRapido
            alSoplar = { if (listo) Motor.soplar(it) }
            alMoverPalanca = { x, y -> if (listo) Motor.palanca(x, y) }
            alElegir = { ocultoElegido = it }
            alMoverC = { x, y -> if (listo) Motor.cursor(x, y) }
        }
        val capas = FrameLayout(this).apply { addView(imagen); addView(mando) }
        capas.setOnApplyWindowInsetsListener { _, insets -> mando.ponerMargenes(margenes(insets)); insets }
        setContent {
            Tema(oscuro = true) {
                Box(Modifier.fillMaxSize()) {
                    AndroidView({ capas }, Modifier.fillMaxSize())
                    Encima()
                }
            }
        }
        onBackPressedDispatcher.addCallback(this, object : OnBackPressedCallback(true) {
            override fun handleOnBackPressed() = when (fase) {
                Fase.JUGANDO -> abrirMenu()
                Fase.MENU -> if (panel != null) panel = null else seguir()
                Fase.EDITANDO -> terminarEdicion()
                else -> finish()
            }
        })
        if (ajustes.fresco && getSystemService(PowerManager::class.java).isSustainedPerformanceModeSupported)
            window.setSustainedPerformanceMode(true)
        Motor.alLogro = { tipo, titulo, texto, imagen -> runOnUiThread { avisarLogro(tipo, titulo, texto, imagen) } }
        val vibrador = getSystemService(Vibrator::class.java)
        Motor.alVibrarCartucho = { vibrador?.vibrate(VibrationEffect.createOneShot(60, VibrationEffect.DEFAULT_AMPLITUDE)) }
        getSystemService(InputManager::class.java).registerInputDeviceListener(alCambiarMandos, reloj)
        abrir(intent.getBooleanExtra("desdeCero", false), ajustes.compatible || intent.getBooleanExtra("compatible", false))
    }

    // ---------------------------------------------------------------- Abrir y cerrar
    private fun abrir(desdeCero: Boolean, compatible: Boolean) {
        ajustes.abriendo = juego.uri
        ajustes.marcarJugado(juego.uri)
        val app = applicationContext
        motor.execute {
            val fallo = try {
                val fd = Biblioteca(app, ajustes).abrir(juego)
                when (Motor.abrir(fd, juego.archivo, ajustes.sistema.path, ajustes.partidas.path, ajustes.opciones(juego, compatible, cerca))) {
                    "" -> 0
                    "nucleo" -> R.string.error_nucleo
                    "nucleo3ds" -> R.string.error_nucleo3ds
                    "grafica" -> R.string.error_grafica
                    "cifrado" -> R.string.error_cifrado
                    "invalido3ds" -> R.string.error_invalido3ds
                    "permiso" -> R.string.error_nube
                    "lectura" -> R.string.error_permiso
                    else -> R.string.error_invalido
                }
            } catch (_: ZipMalo) { R.string.error_zip
            } catch (_: Exception) { R.string.error_permiso }
            if (fallo == 0) {
                Motor.trucos(Trucos.encendidos(ajustes.trucos(juego.archivo)))
                ponerFondo()
            }
            var seguido = false
            if (fallo == 0 && !desdeCero) {
                // El estado de la última vez, salvo que la partida sea más nueva (se importó o se copió otra).
                val auto = ajustes.estadoAuto(juego.archivo)
                if (auto.exists() && auto.lastModified() >= ajustes.ultimaPartida(juego))
                    seguido = Motor.cargarEstado(auto.path)
                // Sigue siendo el punto al que volver si la app se cierra de golpe.
                if (seguido) auto.setLastModified(System.currentTimeMillis())
            }
            runOnUiThread { abierto(fallo, seguido) }
        }
    }

    private fun abierto(fallo: Int, seguido: Boolean) {
        if (isDestroyed) return // ya se salió: onDestroy dejó encargado el cierre
        if (fallo != 0) {
            ajustes.abriendo = null
            error = fallo
            fase = Fase.ERROR
            return
        }
        listo = true
        Motor.filtro(ajustes.filtro.ordinal)
        Motor.volumen(ajustes.volumen)
        rects?.let(Motor::pantallas)
        if (ventana) Motor.superficie(imagen.holder.surface)
        fase = Fase.JUGANDO
        if (seguido) avisar(R.string.continuas)
        reloj.postDelayed(sinCierres, 10_000)
        if (cerca) mirarCerca.run()
        if (juego.n3ds) { mirarSala.run(); mirarCerrado.run() }
        if (intent.getBooleanExtra("sala", false) && visible) { abrirMenu(); panel = Panel.SALA }
        actualizarPausa()
    }

    override fun onResume() {
        super.onResume()
        visible = true
        pantallaCompleta()
        actualizarPausa()
    }

    override fun onPause() {
        super.onPause()
        visible = false
        if (listo && fase == Fase.JUGANDO) abrirMenu()
        actualizarPausa()
    }

    override fun onStop() {
        super.onStop()
        reloj.removeCallbacks(sinCierres)
        ajustes.abriendo = null
        if (listo) guardarAuto()
    }

    override fun onDestroy() {
        super.onDestroy()
        listo = false
        reloj.removeCallbacksAndMessages(null)
        getSystemService(InputManager::class.java).unregisterInputDeviceListener(alCambiarMandos)
        soltarSonido()
        Motor.alLogro = null
        Motor.alVibrarCartucho = null
        motor.execute { Motor.cerrar(); if (cerca) Cerca.terminar() else if (juego.n3ds) Cerca.dormir() }
    }

    private fun ponerFondo() {
        val b = BitmapFactory.decodeFile(ajustes.fondo.path) ?: return
        val px = IntArray(b.width * b.height)
        b.getPixels(px, 0, b.width, 0, 0, b.width, b.height)
        Motor.fondo(px, b.width, b.height)
    }

    private fun guardarAuto() {
        val ruta = ajustes.estadoAuto(juego.archivo).path
        motor.execute { if (!Motor.cerrado()) Motor.guardarEstado(ruta) }
    }

    /** Algunos programas de 3DS se cierran solos, como al elegir «Salir». */
    private val mirarCerrado = object : Runnable {
        override fun run() {
            if (!Motor.cerrado()) { reloj.postDelayed(this, 500); return }
            Toast.makeText(applicationContext, R.string.juego_cerrado, Toast.LENGTH_LONG).show()
            finish()
        }
    }

    private fun actualizarPausa() {
        if (!listo) return
        // Con otros conectados, abrir el menú no para la consola: se cortaría la conexión de todos.
        val jugar = visible && (fase == Fase.JUGANDO || (acompanado && (fase == Fase.MENU || fase == Fase.EDITANDO)))
        if (jugar) pedirSonido()
        Motor.pausa(!jugar)
    }

    /** Avisa de quién entra y quién se va. */
    private val mirarCerca = object : Runnable {
        override fun run() {
            val e = Cerca.mirar()
            val ahora = e.jugadores.filter { !it.yo }.map { it.nombre }
            if (e.fase != Cerca.LISTA) {
                conmigo = emptyList()
                Toast.makeText(this@JuegoActivity, R.string.cerca_perdida, Toast.LENGTH_LONG).show()
                return
            }
            (ahora - conmigo.toSet()).forEach { Toast.makeText(this@JuegoActivity, getString(R.string.cerca_entra, it), Toast.LENGTH_SHORT).show() }
            (conmigo - ahora.toSet()).forEach { Toast.makeText(this@JuegoActivity, getString(R.string.cerca_se_va, it), Toast.LENGTH_SHORT).show() }
            conmigo = ahora
            reloj.postDelayed(this, 1000)
        }
    }

    /** Mira cómo va la sala y avisa de lo que pasa en ella. */
    private val mirarSala = object : Runnable {
        override fun run() {
            val antes = sala.fase
            val (ahora, sucesos) = Sala.mirar()
            sala = ahora
            for (s in sucesos) {
                val texto = when (s.tipo) {
                    "chat" -> "${s.quien}: ${s.texto}"
                    "entra" -> getString(R.string.sala_entra, s.quien)
                    "sale" -> getString(R.string.sala_sale, s.quien)
                    "echado" -> getString(R.string.sala_echado, s.quien)
                    else -> { falloSala = Sala.error(s.texto); getString(falloSala) }
                }
                if (s.tipo != "error") { chat += texto; if (chat.size > 200) chat.removeAt(0) }
                if (panel != Panel.SALA) Toast.makeText(this@JuegoActivity, texto, if (s.tipo == "error") Toast.LENGTH_LONG else Toast.LENGTH_SHORT).show()
            }
            if (antes != ahora.fase) {
                if (ahora.fase == Sala.DENTRO && mando.rapido) { mando.rapido = false; Motor.velocidad(1f) }
                actualizarPausa()
            }
            reloj.postDelayed(this, 500)
        }
    }

    private fun ordenarSala(fallo: Int, orden: () -> Boolean) {
        if (ordenSala || !listo) return
        ordenSala = true
        falloSala = 0
        chat.clear()
        val app = applicationContext
        motor.execute {
            val bien = Cerca.despertarWifi(app, orden)
            runOnUiThread { ordenSala = false; if (!bien) falloSala = fallo }
        }
    }

    private fun salirDeSala() {
        if (ordenSala) return
        ordenSala = true
        motor.execute { Motor.salaSalir(); Cerca.dormir(); runOnUiThread { ordenSala = false } }
    }

    // ---------------------------------------------------------------- Imagen
    override fun surfaceCreated(h: SurfaceHolder) {}
    override fun surfaceChanged(h: SurfaceHolder, formato: Int, w: Int, alto: Int) {
        ventana = true
        if (listo) Motor.superficie(h.surface)
    }
    override fun surfaceDestroyed(h: SurfaceHolder) {
        ventana = false
        if (listo) Motor.superficie(null)
    }

    private fun margenes(insets: WindowInsets): Rect {
        val r = Rect()
        if (Build.VERSION.SDK_INT >= 28) insets.displayCutout?.let {
            r.set(it.safeInsetLeft, it.safeInsetTop, it.safeInsetRight, it.safeInsetBottom)
        }
        return r
    }

    private fun pantallaCompleta() {
        if (Build.VERSION.SDK_INT >= 30) {
            window.setDecorFitsSystemWindows(false)
            window.insetsController?.run {
                hide(WindowInsets.Type.systemBars())
                systemBarsBehavior = WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
            }
        } else @Suppress("DEPRECATION") {
            window.decorView.systemUiVisibility = View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or View.SYSTEM_UI_FLAG_FULLSCREEN or
                View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or View.SYSTEM_UI_FLAG_LAYOUT_STABLE or
                View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN or View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
        }
    }

    override fun onWindowFocusChanged(foco: Boolean) {
        super.onWindowFocusChanged(foco)
        if (foco) pantallaCompleta()
    }

    // ---------------------------------------------------------------- Sonido: una llamada pausa el juego
    private val gestorSonido by lazy { getSystemService(AudioManager::class.java) }
    private var peticion: AudioFocusRequest? = null

    private fun pedirSonido() {
        if (peticion != null) return
        val p = AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
            .setAudioAttributes(AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME).build())
            .setOnAudioFocusChangeListener({ cambio ->
                if (cambio == AudioManager.AUDIOFOCUS_LOSS || cambio == AudioManager.AUDIOFOCUS_LOSS_TRANSIENT) {
                    soltarSonido()
                    if (fase == Fase.JUGANDO) abrirMenu()
                }
            }, reloj).build()
        if (gestorSonido.requestAudioFocus(p) == AudioManager.AUDIOFOCUS_REQUEST_GRANTED) peticion = p
    }

    private fun soltarSonido() {
        peticion?.let(gestorSonido::abandonAudioFocusRequest)
        peticion = null
    }

    // ---------------------------------------------------------------- Mandos
    /** Si se apaga el mando con el que se jugaba, vuelven los botones táctiles y no queda nada pulsado. */
    private val alCambiarMandos = object : InputManager.InputDeviceListener {
        override fun onInputDeviceAdded(id: Int) {}
        override fun onInputDeviceChanged(id: Int) {}
        override fun onInputDeviceRemoved(id: Int) {
            if (id != ultimoMando) return
            ultimoMando = -1
            soltarMando()
            mando.conMando = false
        }
    }

    private fun soltarMando() {
        if (listo) { Motor.soplar(false); Motor.palanca(0f, 0f); Motor.cursor(0f, 0f) }
        pulsadas.clear()
        ejes = 0
        enviarBotones()
    }

    private fun enviarBotones() { if (listo) Motor.botones(pulsadas.values.fold(tactiles or ejes) { m, a -> m or a.boton }) }

    override fun dispatchKeyEvent(e: KeyEvent): Boolean {
        if (!Mapa.esMando(e.source)) return super.dispatchKeyEvent(e)
        ultimoMando = e.deviceId
        val pulsa = e.action == KeyEvent.ACTION_DOWN
        if (!pulsa && tecla(e.keyCode, false)) return true // soltar siempre cuenta, también con el menú abierto
        if (mapa.para(e.keyCode, juego.n3ds) == Accion.MENU) {
            if (pulsa && e.repeatCount == 0) if (fase == Fase.JUGANDO) abrirMenu() else if (fase == Fase.MENU) { panel = null; seguir() }
            return true
        }
        if (fase != Fase.JUGANDO || mapa.para(e.keyCode, juego.n3ds) == null) return super.dispatchKeyEvent(e)
        if (pulsa && e.repeatCount == 0) tecla(e.keyCode, true)
        return true
    }

    private fun tecla(codigo: Int, pulsa: Boolean): Boolean {
        if (!pulsa) {
            val a = pulsadas.remove(codigo) ?: return false
            if (a == Accion.SOPLAR && listo) Motor.soplar(false)
            enviarBotones()
            return true
        }
        val a = mapa.para(codigo, juego.n3ds) ?: return false
        if (pulsadas.put(codigo, a) != null) return true // ya estaba (algunos mandos mandan L2 y R2 dos veces)
        mando.conMando = true
        when (a) {
            Accion.MENU -> abrirMenu()
            Accion.RAPIDO -> alternarRapido()
            Accion.PANTALLAS -> { ajustes.intercambiar = !ajustes.intercambiar; mando.colocar() }
            Accion.GUARDAR -> estado(1, true)
            Accion.CARGAR -> if (!acompanado) estado(1, false)
            Accion.REBOBINAR -> if (ajustes.rebobinar && !cerca && !juego.n3ds) { abrirMenu(); panel = Panel.REBOBINAR }
            Accion.SOPLAR -> if (listo) Motor.soplar(true)
            else -> enviarBotones()
        }
        return true
    }

    override fun dispatchGenericMotionEvent(e: MotionEvent): Boolean {
        if (e.source and InputDevice.SOURCE_JOYSTICK != InputDevice.SOURCE_JOYSTICK) return super.dispatchGenericMotionEvent(e)
        ultimoMando = e.deviceId
        gatillos.mirar(e)
        if (fase != Fase.JUGANDO) return super.dispatchGenericMotionEvent(e)
        // La DS no tiene stick: el izquierdo hace de cruceta. En la 3DS es el botón deslizante.
        val stickX = e.getAxisValue(MotionEvent.AXIS_X).coerceIn(-1f, 1f)
        val stickY = e.getAxisValue(MotionEvent.AXIS_Y).coerceIn(-1f, 1f)
        val x = e.getAxisValue(MotionEvent.AXIS_HAT_X).let { if (abs(it) > 0.5f || juego.n3ds) it else stickX }
        val y = e.getAxisValue(MotionEvent.AXIS_HAT_Y).let { if (abs(it) > 0.5f || juego.n3ds) it else stickY }
        if (juego.n3ds && listo) {
            val quieto = abs(stickX) < 0.12f && abs(stickY) < 0.12f
            if (!quieto) mando.conMando = true
            Motor.palanca(if (quieto) 0f else stickX, if (quieto) 0f else stickY)
        }
        var m = 0
        if (x > 0.4f) m = m or Boton.DERECHA
        if (x < -0.4f) m = m or Boton.IZQUIERDA
        if (y > 0.4f) m = m or Boton.ABAJO
        if (y < -0.4f) m = m or Boton.ARRIBA
        if (m != 0) mando.conMando = true
        if (m != ejes) { ejes = m; enviarBotones() }
        val cx = e.getAxisValue(MotionEvent.AXIS_Z).coerceIn(-1f, 1f)
        val cy = e.getAxisValue(MotionEvent.AXIS_RZ).coerceIn(-1f, 1f)
        if (abs(cx) > 0.4f || abs(cy) > 0.4f) mando.conMando = true
        if (listo) Motor.cursor(cx, cy)
        return true
    }

    override fun dispatchTouchEvent(e: MotionEvent): Boolean {
        // Tocar fuera de la pantalla de la consola devuelve los botones táctiles.
        if (e.actionMasked == MotionEvent.ACTION_DOWN && fase == Fase.JUGANDO && mando.conMando &&
            !mando.enPantallaTactil(e.x, e.y)) mando.conMando = false
        return super.dispatchTouchEvent(e)
    }

    // ---------------------------------------------------------------- Menú del juego
    private fun abrirMenu() {
        if (fase != Fase.JUGANDO) return
        mando.soltarTodo()
        soltarMando()
        fase = Fase.MENU
        actualizarPausa()
    }

    private fun seguir() { panel = null; fase = Fase.JUGANDO; actualizarPausa() }

    private fun alternarRapido() {
        if (cerca) return avisar(R.string.cerca_sin_rapido)
        if (acompanado) return avisar(R.string.sala_sin_rapido)
        mando.rapido = !mando.rapido
        if (listo) Motor.velocidad(if (mando.rapido) ajustes.rapido.toFloat() else 1f)
    }

    private fun editar() {
        // Girar la pantalla a medias mezclaría los botones de las dos posiciones.
        requestedOrientation = ActivityInfo.SCREEN_ORIENTATION_LOCKED
        mando.conMando = false
        mando.editando = true
        fase = Fase.EDITANDO
    }

    private fun terminarEdicion() {
        mando.editando = false
        disposicion = ajustes.disposicion
        requestedOrientation = ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED
        seguir()
    }

    private fun estado(hueco: Int, guardar: Boolean) {
        val archivo = ajustes.estadoManual(juego.archivo, hueco)
        motor.execute {
            val bien = if (guardar) Motor.guardarEstado(archivo.path) else Motor.cargarEstado(archivo.path)
            if (bien && guardar) Motor.captura()?.let { px ->
                try {
                    ajustes.miniatura(archivo).outputStream().use {
                        Bitmap.createBitmap(px, if (juego.n3ds) 400 else 256, if (juego.n3ds) 480 else 384, Bitmap.Config.ARGB_8888).compress(Bitmap.CompressFormat.PNG, 100, it)
                    }
                } catch (_: java.io.IOException) { }
            }
            runOnUiThread {
                if (isDestroyed) return@runOnUiThread
                avisar(when {
                    bien -> if (guardar) R.string.estado_guardado else R.string.estado_cargado
                    else -> if (guardar) R.string.estado_fallo else R.string.estado_malo
                })
                if (bien && fase == Fase.MENU) seguir()
            }
        }
    }

    private fun rebobinar(i: Int) = motor.execute {
        val bien = Motor.volverA(i)
        runOnUiThread { if (!isDestroyed) if (bien) seguir() else avisar(R.string.estado_malo) }
    }

    private fun cerrarTrucos() {
        panel = null
        motor.execute { Motor.trucos(Trucos.encendidos(ajustes.trucos(juego.archivo))) }
    }

    private val quitarAviso = Runnable { aviso = null }
    private fun avisarLogro(tipo: Int, titulo: String, texto: String, imagen: String) {
        if (isDestroyed) return
        aviso = when (tipo) {
            0 -> Aviso(titulo, getString(R.string.logros_listos, texto), imagen)
            1 -> Aviso(getString(R.string.logro_conseguido, titulo), texto, imagen)
            3 -> Aviso(titulo, getString(R.string.logros_completado), imagen)
            4 -> Aviso("RetroAchievements", texto, "")
            else -> Aviso(titulo, texto, imagen)
        }
        reloj.removeCallbacks(quitarAviso)
        reloj.postDelayed(quitarAviso, 5_000)
    }

    private fun avisar(texto: Int) = Toast.makeText(this, texto, Toast.LENGTH_SHORT).show()

    @Composable
    private fun BoxScope.Encima() {
        if (ajustes.verFps && fase == Fase.JUGANDO) {
            var ritmo by remember { mutableFloatStateOf(0f) }
            LaunchedEffect(Unit) { while (true) { delay(1000); ritmo = Motor.ritmo() } }
            Text("${ritmo.roundToInt()} FPS", Modifier.align(Alignment.TopEnd).safeDrawingPadding().background(Color(0x88000000)).padding(horizontal = 6.dp),
                color = Color.White, style = MaterialTheme.typography.labelMedium)
        }
        SegunFase()
        aviso?.let { a ->
            Card(Modifier.align(Alignment.TopCenter).safeDrawingPadding().padding(10.dp).widthIn(max = 420.dp)) {
                Row(Modifier.padding(10.dp), verticalAlignment = Alignment.CenterVertically) {
                    if (a.imagen.isNotEmpty()) Insignia(a.imagen, Modifier.padding(end = 12.dp).size(44.dp))
                    Column {
                        Text(a.titulo, style = MaterialTheme.typography.titleSmall)
                        if (a.texto.isNotEmpty()) Text(a.texto, style = MaterialTheme.typography.bodySmall)
                    }
                }
            }
        }
    }

    @Composable
    private fun BoxScope.SegunFase() = when (fase) {
        Fase.JUGANDO -> {}
        Fase.ABRIENDO -> Column(Modifier.fillMaxSize().background(Color.Black), Arrangement.Center, Alignment.CenterHorizontally) {
            CircularProgressIndicator()
            Spacer(Modifier.height(16.dp))
            Text(stringResource(R.string.abriendo), color = Color.White)
        }
        Fase.ERROR -> AlertDialog(
            onDismissRequest = ::finish,
            title = { Text(stringResource(R.string.error_titulo)) },
            text = { Text(stringResource(error)) },
            confirmButton = { TextButton(::finish) { Text(stringResource(R.string.salir)) } },
        )
        Fase.EDITANDO -> Card(Modifier.align(Alignment.TopCenter).safeDrawingPadding().padding(12.dp).widthIn(max = 460.dp)) {
            Column(Modifier.padding(12.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                Text(stringResource(R.string.editar_ayuda), style = MaterialTheme.typography.bodyMedium, textAlign = TextAlign.Center)
                // Siempre está, aunque apagado: así la tarjeta no cambia de tamaño al tocar un botón.
                TextButton(mando::ocultarElegido, enabled = ocultoElegido != null) {
                    Text(stringResource(if (ocultoElegido == true) R.string.mostrar_boton else R.string.ocultar_boton))
                }
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                    FilledTonalButton({ mando.escalarElegido(-0.1f) }) { Text("−") }
                    FilledTonalButton({ mando.escalarElegido(0.1f) }) { Text("+") }
                    TextButton(mando::restablecer) { Text(stringResource(R.string.restablecer)) }
                    Button(::terminarEdicion) { Text(stringResource(R.string.listo)) }
                }
            }
        }
        Fase.MENU -> if (panel != null) UnPanel() else Box(
            Modifier.fillMaxSize().background(Color(0x99000000))
                .clickable(remember { MutableInteractionSource() }, null, onClick = ::seguir),
            contentAlignment = Alignment.BottomCenter,
        ) { Menu() }
    }

    @Composable
    private fun UnPanel() = when (panel) {
        Panel.TRUCOS -> PantallaTrucos(ajustes, juego, ::cerrarTrucos)
        Panel.GUARDAR -> PantallaEstados(ajustes, juego, true, { panel = null }) { estado(it, true) }
        Panel.CARGAR -> PantallaEstados(ajustes, juego, false, { panel = null }) { estado(it, false) }
        Panel.REBOBINAR -> PantallaRebobinar({ panel = null }, ::rebobinar)
        Panel.LOGROS -> PantallaLogros { panel = null }
        Panel.SALA -> PantallaSala(ajustes, sala, chat, falloSala, ordenSala, { panel = null }, ::seguir,
            { apodo, nombre, puerto, clave, plazas -> ordenarSala(R.string.sala_error_crear) { Motor.salaCrear(apodo, nombre, puerto, clave, plazas) } },
            { apodo, direccion, puerto, clave -> ordenarSala(R.string.sala_error) { Motor.salaEntrar(apodo, direccion, puerto, clave) } },
            { Motor.salaDecir(it); chat += "${ajustes.salaApodo}: $it" }, // la sala no devuelve los mensajes propios
            ::salirDeSala)
        null -> {}
    }

    @Composable
    private fun Menu() = Surface(
        // El clic vacío evita que tocar el propio menú lo cierre.
        Modifier.widthIn(max = 520.dp).fillMaxWidth().clickable(remember { MutableInteractionSource() }, null) {},
        shape = RoundedCornerShape(topStart = 28.dp, topEnd = 28.dp), color = MaterialTheme.colorScheme.surfaceContainerLow,
    ) {
        Column(Modifier.verticalScroll(rememberScrollState()).navigationBarsPadding().padding(20.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp)) {
            Text(juego.titulo, style = MaterialTheme.typography.titleLarge, maxLines = 1, overflow = TextOverflow.Ellipsis)
            if (cerca) Text(if (conmigo.isEmpty()) stringResource(R.string.cerca_solo) else stringResource(R.string.cerca_con, conmigo.joinToString()),
                color = MaterialTheme.colorScheme.onSurfaceVariant)
            Button(::seguir, Modifier.fillMaxWidth()) { Text(stringResource(R.string.volver)) }
            Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                FilledTonalButton({ panel = Panel.GUARDAR }, Modifier.weight(1f)) { Text(stringResource(R.string.guardar_estado)) }
                if (!acompanado) FilledTonalButton({ panel = Panel.CARGAR }, Modifier.weight(1f)) { Text(stringResource(R.string.cargar_estado)) }
            }
            Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                if (ajustes.rebobinar && !cerca && !juego.n3ds) FilledTonalButton({ panel = Panel.REBOBINAR }, Modifier.weight(1f)) { Text(stringResource(R.string.rebobinar)) }
                FilledTonalButton({ panel = Panel.TRUCOS }, Modifier.weight(1f)) { Text(stringResource(R.string.trucos)) }
                if (ajustes.logrosFicha.isNotEmpty() && !juego.n3ds) FilledTonalButton({ panel = Panel.LOGROS }, Modifier.weight(1f)) { Text(stringResource(R.string.logros)) }
            }
            if (juego.n3ds) FilledTonalButton({ panel = Panel.SALA }, Modifier.fillMaxWidth()) {
                Text(if (sala.fase == Sala.DENTRO) stringResource(R.string.sala_en, sala.nombre, sala.miembros.size) else stringResource(R.string.salas))
            }
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                val apaisado = LocalConfiguration.current.orientation == Configuration.ORIENTATION_LANDSCAPE
                for (d in Disposicion.entries) {
                    if (!apaisado && d == Disposicion.IGUALES) continue // en vertical siempre son iguales
                    if (d == Disposicion.PROPIA && ajustes.pantallas(apaisado, juego.n3ds).isEmpty()) continue
                    val nombre = when (d) {
                        Disposicion.GRANDE -> if (apaisado) R.string.una_grande else R.string.las_dos
                        Disposicion.IGUALES -> R.string.iguales
                        Disposicion.UNA -> R.string.solo_una
                        Disposicion.PROPIA -> R.string.propia
                    }
                    val puesta = disposicion == d || (!apaisado && d == Disposicion.GRANDE && disposicion == Disposicion.IGUALES)
                    FilterChip(puesta, { disposicion = d; ajustes.disposicion = d; mando.colocar() }, { Text(stringResource(nombre)) })
                }
            }
            TextButton({ ajustes.intercambiar = !ajustes.intercambiar; mando.colocar() }) { Text(stringResource(R.string.intercambiar)) }
            TextButton(::editar) { Text(stringResource(R.string.editar)) }
            TextButton({ motor.execute { Motor.reiniciar() }; seguir() }) { Text(stringResource(R.string.desde_cero)) }
            OutlinedButton(::finish, Modifier.fillMaxWidth()) { Text(stringResource(R.string.salir)) }
        }
    }

    companion object {
        /** Las órdenes que tardan, siempre una detrás de otra (cerrar un juego antes de abrir el siguiente). */
        private val motor = Executors.newSingleThreadExecutor()

        fun abrir(ctx: Context, j: Juego, desdeCero: Boolean = false, compatible: Boolean = false, cerca: Boolean = false, sala: Boolean = false) =
            ctx.startActivity(Intent(ctx, JuegoActivity::class.java).putExtra("uri", j.uri).putExtra("archivo", j.archivo)
                .putExtra("titulo", j.titulo).putExtra("tamano", j.tamano).putExtra("zip", j.zip).putExtra("codigo", j.codigo)
                .putExtra("n3ds", j.n3ds).putExtra("id3ds", j.id3ds)
                .putExtra("desdeCero", desdeCero).putExtra("compatible", compatible).putExtra("cerca", cerca).putExtra("sala", sala))
    }
}
