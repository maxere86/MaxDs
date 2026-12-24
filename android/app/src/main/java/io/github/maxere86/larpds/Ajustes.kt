package io.github.maxere86.larpds

import android.content.Context
import android.net.Uri
import java.io.File
import java.util.Locale

/** Ajustes y carpetas de la app. */
class Ajustes(private val ctx: Context) {
    private val p = ctx.getSharedPreferences("ajustes", Context.MODE_PRIVATE)

    var carpeta: Uri?
        get() = p.getString("carpeta", null)?.let(Uri::parse)
        set(v) = p.edit().putString("carpeta", v?.toString()).apply()
    var volumen: Float
        get() = p.getFloat("volumen", 1f)
        set(v) = p.edit().putFloat("volumen", v).apply()
    var filtro: Filtro
        get() = Filtro.entries.getOrElse(p.getInt("filtro", if (p.getBoolean("suavizar", false)) 1 else 0)) { Filtro.NITIDO }
        set(v) = p.edit().putInt("filtro", v.ordinal).apply()
    /** Cuántas veces más grande se dibuja el 3D. 1 = como la consola. */
    var resolucion: Int
        get() = p.getInt("resolucion", 1)
        set(v) = p.edit().putInt("resolucion", v).apply()
    var resolucion3ds: Int
        get() = p.getInt("resolucion3ds", 2)
        set(v) = p.edit().putInt("resolucion3ds", v).apply()
    /** New 3DS: más potente y con ZL, ZR y la palanca C. */
    var new3ds: Boolean
        get() = p.getBoolean("new3ds", true)
        set(v) = p.edit().putBoolean("new3ds", v).apply()
    /** 0 = apagado, 1 = soplar con un botón, 2 = el del móvil. */
    var microfono: Int
        get() = p.getInt("microfono", 1)
        set(v) = p.edit().putInt("microfono", v).apply()
    var rebobinar: Boolean
        get() = p.getBoolean("rebobinar", true)
        set(v) = p.edit().putBoolean("rebobinar", v).apply()
    var verFps: Boolean
        get() = p.getBoolean("fps", false)
        set(v) = p.edit().putBoolean("fps", v).apply()
    /** Rendimiento sostenido: menos potencia máxima a cambio de calentarse menos. */
    var fresco: Boolean
        get() = p.getBoolean("fresco", false)
        set(v) = p.edit().putBoolean("fresco", v).apply()
    /** DNS del servidor que sustituye a Nintendo WFC; vacío = sin internet. */
    var internet: String
        get() = p.getString("internet", "")!!
        set(v) = p.edit().putString("internet", v).apply()
    /** Datos del dueño de la consola, que algunos juegos usan. Vacío o -1 = los de fábrica. */
    var apodo: String
        get() = p.getString("apodo", "")!!
        set(v) = p.edit().putString("apodo", v).apply()
    var cumple: String
        get() = p.getString("cumple", "")!!
        set(v) = p.edit().putString("cumple", v).apply()
    var color: Int
        get() = p.getInt("color", -1)
        set(v) = p.edit().putInt("color", v).apply()
    /** Salas de 3DS: lo último que se escribió (las contraseñas no se guardan). */
    var salaApodo: String
        get() = p.getString("sala_apodo", "")!!
        set(v) = p.edit().putString("sala_apodo", v).apply()
    var salaDireccion: String
        get() = p.getString("sala_direccion", "")!!
        set(v) = p.edit().putString("sala_direccion", v).apply()
    var salaNombre: String
        get() = p.getString("sala_nombre", "")!!
        set(v) = p.edit().putString("sala_nombre", v).apply()
    /** Botones del mando cambiados: ver [Mapa]. */
    var mapa: String
        get() = p.getString("mapa", "")!!
        set(v) = p.edit().putString("mapa", v).apply()
    /** RetroAchievements: usuario y ficha de acceso (la contraseña no se guarda). */
    var logrosUsuario: String
        get() = p.getString("logros_usuario", "")!!
        set(v) = p.edit().putString("logros_usuario", v).apply()
    var logrosFicha: String
        get() = p.getString("logros_ficha", "")!!
        set(v) = p.edit().putString("logros_ficha", v).apply()
    /** 0 = sin límite. */
    var rapido: Int
        get() = p.getInt("rapido", 2)
        set(v) = p.edit().putInt("rapido", v).apply()
    var opacidad: Float
        get() = p.getFloat("opacidad", 0.6f)
        set(v) = p.edit().putFloat("opacidad", v).apply()
    var vibrar: Boolean
        get() = p.getBoolean("vibrar", true)
        set(v) = p.edit().putBoolean("vibrar", v).apply()
    var portadas: Boolean
        get() = p.getBoolean("portadas", true)
        set(v) = p.edit().putBoolean("portadas", v).apply()
    /** Mirar al abrir si hay una versión nueva de la app, y la que se dijo que no. */
    var novedades: Boolean
        get() = p.getBoolean("novedades", true)
        set(v) = p.edit().putBoolean("novedades", v).apply()
    var omitida: String
        get() = p.getString("omitida", "")!!
        set(v) = p.edit().putString("omitida", v).apply()
    var compatible: Boolean
        get() = p.getBoolean("compatible", false)
        set(v) = p.edit().putBoolean("compatible", v).apply()
    /** Nombre del idioma tal como lo espera el núcleo (melonds_idioma). */
    var idioma: String
        get() = p.getString("idioma", null) ?: when (Locale.getDefault().language) {
            "en" -> "inglés"; "fr" -> "francés"; "de" -> "alemán"; "it" -> "italiano"; "ja" -> "japonés"
            else -> "español"
        }
        set(v) = p.edit().putString("idioma", v).apply()

    // ---- Pantallas
    var intercambiar: Boolean
        get() = p.getBoolean("intercambiar", false)
        set(v) = p.edit().putBoolean("intercambiar", v).apply()
    var disposicion: Disposicion
        get() = Disposicion.entries.getOrElse(p.getInt("disposicion", 0)) { Disposicion.GRANDE }
        set(v) = p.edit().putInt("disposicion", v.ordinal).apply()

    /** Botones colocados a mano: "id:x:y:escala;…" con x, y de 0 a 1. Vacío = los de fábrica. */
    fun botones(horizontal: Boolean, n3ds: Boolean): String = p.getString(sitio("botones", horizontal, n3ds), "")!!
    fun guardarBotones(horizontal: Boolean, n3ds: Boolean, v: String) = p.edit().putString(sitio("botones", horizontal, n3ds), v).apply()
    private fun sitio(que: String, horizontal: Boolean, n3ds: Boolean) = que + (if (horizontal) "_h" else "_v") + if (n3ds) "_3ds" else ""

    /** Botones táctiles que no se quieren ver, en vertical y en horizontal. */
    fun ocultos(n3ds: Boolean): Set<String> = p.getString(if (n3ds) "ocultos_3ds" else "ocultos", "")!!.split(';').filter { it.isNotEmpty() }.toSet()
    fun guardarOcultos(n3ds: Boolean, v: Set<String>) = p.edit().putString(if (n3ds) "ocultos_3ds" else "ocultos", v.joinToString(";")).apply()

    /** Pantallas colocadas a mano: "x:y:ancho;x:y:ancho" (arriba; abajo), en partes del ancho y alto. Vacío = ninguna. */
    fun pantallas(horizontal: Boolean, n3ds: Boolean): String = p.getString(sitio("pantallas", horizontal, n3ds), "")!!
    fun guardarPantallas(horizontal: Boolean, n3ds: Boolean, v: String) = p.edit().putString(sitio("pantallas", horizontal, n3ds), v).apply()

    // ---- Ranura de GBA de cada juego: "", "vibracion", "memoria" o la ruta de un .gba
    fun gba(nombre: String): String = p.getString("gba/$nombre", "")!!
    fun ponerGba(nombre: String, v: String) = p.edit().putString("gba/$nombre", v).apply()

    // ---- Cierres inesperados: queda apuntado el juego que se está abriendo
    var abriendo: String?
        get() = p.getString("abriendo", null)
        set(v) { p.edit().putString("abriendo", v).commit() } // ya mismo: puede cerrarse en un instante

    fun jugado(uri: String) = p.getLong("jugado/$uri", 0)
    fun marcarJugado(uri: String) = p.edit().putLong("jugado/$uri", System.currentTimeMillis()).apply()

    // ---- Carpetas. Las partidas van a Android/data/…/files, que se ve al conectar el móvil al PC.
    private val base: File get() = ctx.getExternalFilesDir(null) ?: ctx.filesDir
    val sistema: File get() = File(base, "sistema").apply { mkdirs() }
    val partidas: File get() = File(base, "partidas").apply { mkdirs() }
    fun partida(nombre: String) = File(partidas, "${sinExtension(nombre)}.sav")
    /** La partida de un juego de 3DS es una carpeta, con la misma estructura que en Windows (saves/Azahar). */
    val titulos3ds: File get() = File(partidas, "Azahar/sdmc/Nintendo 3DS/$CEROS/$CEROS/title")
    fun partida3ds(j: Juego) = File(titulos3ds, "${j.id3ds.take(8)}/${j.id3ds.drop(8)}/data")
    /** Cuándo guardó por última vez dentro del juego; 0 si nunca. */
    fun ultimaPartida(j: Juego) = if (!j.n3ds) partida(j.archivo).lastModified()
        else partida3ds(j).walkTopDown().filter { it.isFile }.maxOfOrNull { it.lastModified() } ?: 0
    private fun estado(nombre: String, tipo: String) =
        File(File(base, "estados").apply { mkdirs() }, "${sinExtension(nombre)}.$tipo.estado")
    /** El que se guarda solo al salir. */
    fun estadoAuto(nombre: String) = estado(nombre, "auto")
    fun estadoManual(nombre: String, hueco: Int = 1) = estado(nombre, hueco.toString())
    /** La miniatura de un estado. */
    fun miniatura(estado: File) = File(estado.path + ".png")
    fun trucos(nombre: String) = File(File(base, "trucos").apply { mkdirs() }, "${sinExtension(nombre)}.json")
    val listaTrucos: File get() = File(ctx.filesDir, "lista-trucos")
    val fondo: File get() = File(ctx.filesDir, "fondo.jpg")
    val juegosGba: File get() = File(base, "gba").apply { mkdirs() }
    fun partidaGba(rom: File) = File(File(partidas, "GBA").apply { mkdirs() }, "${sinExtension(rom.name)}.sav")

    /** Lo que se le pasa al motor al abrir un juego: clave, valor, clave, valor… */
    fun opciones(j: Juego, compatible: Boolean, cerca: Boolean): Array<String> =
        (if (j.n3ds) opciones3ds(compatible) else opcionesDs(j.archivo, compatible, cerca)).flatMap { listOf(it.key, it.value) }.toTypedArray()

    fun opcionesInstalar(): Array<String> = opciones3ds(false).flatMap { listOf(it.key, it.value) }.toTypedArray()

    private fun opciones3ds(compatible: Boolean) = mapOf(
        "consola" to "3ds",
        "citra_graphics_api" to "OpenGL",
        "citra_resolution_factor" to (if (compatible) 1 else resolucion3ds).toString(),
        "citra_is_new_3ds" to if (new3ds) "New 3DS" else "Old 3DS",
        "citra_language_value" to when (idioma) {
            "inglés" -> "English"; "francés" -> "French"; "alemán" -> "German"; "italiano" -> "Italian"; "japonés" -> "Japanese"
            else -> "Spanish"
        },
        "citra_analog_function" to "c_stick",
        "citra_enable_mouse_touchscreen" to "disabled",
        "citra_enable_motion" to "disabled",
        "citra_input_type" to if (microfono == 0) "none" else "frontend",
        "microfono" to microfono.toString(),
        "rebobinar" to "no", // cada momento ocuparía demasiado
    )

    private fun opcionesDs(nombre: String, compatible: Boolean, cerca: Boolean) = buildMap {
        put("melonds_idioma", idioma)
        put("melonds_resolucion", (if (compatible) 1 else resolucion).toString())
        put("maxds_jit", if (compatible) "no" else "si")
        put("maxds_dns", internet)
        put("maxds_gba_rom", gba(nombre))
        put("maxds_apodo", apodo)
        put("maxds_cumple", cumple)
        if (color >= 0) put("maxds_color", color.toString())
        put("microfono", microfono.toString())
        put("rebobinar", if (rebobinar && !cerca) "si" else "no")
        if (logrosFicha.isNotEmpty()) put("logros", "$logrosUsuario\n$logrosFicha\n${BuildConfig.SERVIDOR_LOGROS}")
    }
}

private val CEROS = "0".repeat(32)

enum class Disposicion { GRANDE, IGUALES, UNA, PROPIA }

/** En el orden de cpp/filtros.cpp. */
enum class Filtro(val nombre: String?) {
    NITIDO(null), SUAVE(null), XBR("xBR 2x"), HQ2X("HQ2x"), HQ4X("HQ4x"), QUILEZ("Quilez"), LCD(null), LINEAS(null)
}

fun sinExtension(nombre: String): String = nombre.substringBeforeLast('.', nombre)
