package io.github.maxere86.larpds

import android.os.Build
import android.view.Surface
import androidx.annotation.Keep
import java.net.HttpURLConnection
import java.net.URL
import java.util.concurrent.Executors

/** Órdenes al motor nativo (cpp/motor.cpp). Sin juego abierto no hacen nada. */
object Motor {
    init { System.loadLibrary("larpds") }

    /** Abre un juego en pausa. Devuelve "" o el motivo del fallo. Tarda: no llamar desde la interfaz. */
    external fun abrir(fd: Int, nombre: String, sistema: String, partidas: String, opciones: Array<String>): String
    external fun cerrar()
    /** Instala un .cia sin abrir ningún juego. Tarda. 0 = bien; lo demás, en [Cia.instalar]. */
    external fun instalar(fd: Int, sistema: String, partidas: String, opciones: Array<String>): Int
    /** Cuánto lleva [instalar], de 0 a 1. */
    external fun instalado(): Float
    external fun superficie(superficie: Surface?)
    /** Posición de cada pantalla en píxeles: x, y, ancho, alto de la de arriba y de la de abajo. */
    external fun pantallas(rects: FloatArray)
    /** Filtro de imagen: ver [Filtro]. */
    external fun filtro(n: Int)
    external fun botones(mascara: Int)
    /** Posición en la pantalla táctil, en píxeles de la consola (256x192 o 320x240), o x = -1 al soltar. */
    external fun tactil(x: Int, y: Int)
    /** Stick derecho de un mando: mueve el cursor táctil (DS) o es la palanca C (3DS). */
    external fun cursor(x: Float, y: Float)
    /** El botón deslizante de la 3DS, de -1 a 1; y crece hacia abajo. */
    external fun palanca(x: Float, y: Float)
    external fun volumen(v: Float)
    /** 1 = normal, 0 = sin límite. */
    external fun velocidad(v: Float)
    external fun pausa(si: Boolean)
    external fun reiniciar()
    /** El propio programa ha pedido cerrarse: ya no hay nada que mostrar ni que guardar. */
    external fun cerrado(): Boolean
    external fun guardarEstado(ruta: String): Boolean
    external fun cargarEstado(ruta: String): Boolean
    external fun ritmo(): Float
    /** Mientras se pulsa el botón de soplar. */
    external fun soplar(si: Boolean)
    /** Los códigos de los trucos encendidos; sustituyen a los de antes. */
    external fun trucos(codigos: Array<String>)
    /** Las dos pantallas, una encima de otra, en 256x384 (DS) o 400x480 (3DS). */
    external fun captura(): IntArray?
    external fun fondo(imagen: IntArray, ancho: Int, alto: Int)
    /** Hace cuántos segundos fue cada momento al que se puede volver, del más viejo al más nuevo. */
    external fun momentos(): IntArray
    /** 128x192. */
    external fun imagenMomento(i: Int): IntArray?
    external fun volverA(i: Int): Boolean
    private external fun respuesta(id: Int, estado: Int, cuerpo: ByteArray)
    /** Lista de logros del juego en JSON. */
    external fun logros(): ByteArray
    // Salas de 3DS, con un juego abierto. Crear y entrar no esperan: el resultado se ve en salaMirar. Ver [Sala].
    external fun salaCrear(apodo: String, nombre: String, puerto: Int, clave: String, plazas: Int): Boolean
    external fun salaEntrar(apodo: String, direccion: String, puerto: Int, clave: String): Boolean
    external fun salaSalir()
    external fun salaDecir(mensaje: String)
    external fun salaMirar(): ByteArray

    // ---------------------------------------------------------------- Lo que pide el motor, desde su propio hilo
    var alLogro: ((tipo: Int, titulo: String, texto: String, imagen: String) -> Unit)? = null
    var alVibrarCartucho: (() -> Unit)? = null
    private val red = Executors.newFixedThreadPool(3)
    val agente = "larpDsPlus/${BuildConfig.VERSION_NAME} (Android ${Build.VERSION.RELEASE}) rcheevos/12.2"

    @Keep @JvmStatic
    fun alPedir(id: Int, url: ByteArray, datos: ByteArray, tipo: ByteArray) {
        red.execute {
            val (estado, cuerpo) = try { pedir(String(url), datos, String(tipo)) } catch (_: Exception) { 0 to ByteArray(0) }
            respuesta(id, estado, cuerpo)
        }
    }

    fun pedir(url: String, datos: ByteArray, tipo: String): Pair<Int, ByteArray> {
        val con = URL(url).openConnection() as HttpURLConnection
        try {
            con.connectTimeout = 15_000
            con.readTimeout = 30_000
            con.setRequestProperty("User-Agent", agente)
            if (datos.isNotEmpty()) {
                con.doOutput = true
                con.setRequestProperty("Content-Type", tipo.ifEmpty { "application/x-www-form-urlencoded" })
                con.outputStream.use { it.write(datos) }
            }
            val estado = con.responseCode
            return estado to ((if (estado < 400) con.inputStream else con.errorStream)?.use { it.readBytes() } ?: ByteArray(0))
        } finally { con.disconnect() }
    }

    @Keep @JvmStatic
    fun alAvisar(tipo: Int, titulo: ByteArray, texto: ByteArray, imagen: ByteArray) { alLogro?.invoke(tipo, String(titulo), String(texto), String(imagen)) }

    @Keep @JvmStatic
    fun alVibrar() { alVibrarCartucho?.invoke() }
}

/** Botones, con el bit que usa libretro para cada uno. */
object Boton {
    const val B = 1 shl 0
    const val Y = 1 shl 1
    const val SELECT = 1 shl 2
    const val START = 1 shl 3
    const val ARRIBA = 1 shl 4
    const val ABAJO = 1 shl 5
    const val IZQUIERDA = 1 shl 6
    const val DERECHA = 1 shl 7
    const val A = 1 shl 8
    const val X = 1 shl 9
    const val L = 1 shl 10
    const val R = 1 shl 11
    const val ZL = 1 shl 12
    const val ZR = 1 shl 13
    const val R3 = 1 shl 15
}
