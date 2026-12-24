package io.github.maxere86.larpds

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.RectF
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.View
import kotlin.math.abs
import kotlin.math.atan2
import kotlin.math.hypot
import kotlin.math.min
import kotlin.math.roundToInt

/**
 * Capa transparente sobre el juego: coloca las dos pantallas, dibuja los botones táctiles y reparte
 * los dedos entre los botones y la pantalla de abajo de la consola.
 */
class MandoTactil(ctx: Context, private val ajustes: Ajustes, private val n3ds: Boolean) : View(ctx) {
    enum class Id { CRUZ, A, B, X, Y, L, R, SELECT, START, MENU, RAPIDO, MICRO, PALANCA, C, ZL, ZR }

    private class Control(val id: Id, val etiqueta: String, val boton: Int) {
        var x = 0f; var y = 0f          // centro
        var w = 0f; var h = 0f          // tamaño de fábrica
        var escala = 1f
        val ancho get() = w * escala
        val alto get() = h * escala
        /** `margen`: los dedos no son precisos; se acepta un poco por fuera. */
        fun contiene(px: Float, py: Float, margen: Float) =
            abs(px - x) <= ancho / 2 + margen && abs(py - y) <= alto / 2 + margen
    }

    private val controles = listOf(
        Control(Id.CRUZ, "", 0),
        Control(Id.A, "A", Boton.A), Control(Id.B, "B", Boton.B), Control(Id.X, "X", Boton.X), Control(Id.Y, "Y", Boton.Y),
        Control(Id.L, "L", Boton.L), Control(Id.R, "R", Boton.R),
        Control(Id.SELECT, "SELECT", Boton.SELECT), Control(Id.START, "START", Boton.START),
        Control(Id.MENU, "", 0), Control(Id.RAPIDO, "", 0), Control(Id.MICRO, "", 0),
        Control(Id.PALANCA, "", 0), Control(Id.C, "C", 0), Control(Id.ZL, "ZL", Boton.ZL), Control(Id.ZR, "ZR", Boton.ZR), // 3DS
    )
    private operator fun get(id: Id) = controles[id.ordinal]

    var alPulsarBotones: (Int) -> Unit = {}
    var alTocarPantalla: (Int, Int) -> Unit = { _, _ -> }
    var alColocarPantallas: (FloatArray) -> Unit = {}
    var alAbrirMenu: () -> Unit = {}
    var alPulsarRapido: () -> Unit = {}
    var alSoplar: (Boolean) -> Unit = {}
    /** El botón deslizante y la palanca C de la 3DS, de -1 a 1. */
    var alMoverPalanca: (Float, Float) -> Unit = { _, _ -> }
    var alMoverC: (Float, Float) -> Unit = { _, _ -> }
    /** El botón de soplar solo sale si el micrófono está en ese modo. */
    private val conSoplar = ajustes.microfono == 1

    var rapido = false
        set(v) { field = v; invalidate() }
    /** Con un mando conectado solo queda el botón de menú. */
    var conMando = false
        set(v) { if (field != v) { field = v; soltarTodo(); invalidate() } }
    /** Botones escondidos por el usuario. Al editar se ven muy claros, para poder recuperarlos. */
    private var ocultos = ajustes.ocultos(n3ds)
    /** Avisa al editar de si el botón tocado está oculto; null si no es uno que se pueda ocultar. */
    var alElegir: (Boolean?) -> Unit = {}
    var editando = false
        set(v) { field = v; elegido = null; alElegir(null); pantallaElegida = null; soltarTodo(); if (!v) guardar(); invalidate() }

    private val arriba = RectF()
    private val abajo = RectF()
    private var margenes = android.graphics.Rect()
    private val dp = resources.displayMetrics.density
    private val horizontal get() = width > height
    private val pintura = Paint(Paint.ANTI_ALIAS_FLAG)

    // Qué hace cada dedo: un botón, la cruceta o la pantalla táctil.
    private enum class Uso { BOTONES, CRUZ, PANTALLA, SOPLAR, PALANCA, C, NADA }
    private class Dedo(var uso: Uso, var mascara: Int = 0, var x: Float = 0f, var y: Float = 0f)
    private val dedos = HashMap<Int, Dedo>()
    private var mascara = 0
    private var elegido: Control? = null
    private var pantallaElegida: RectF? = null
    private var pantallasMovidas = false
    private var agarreX = 0f
    private var agarreY = 0f

    // ---------------------------------------------------------------- Colocación
    fun ponerMargenes(r: android.graphics.Rect) { if (r != margenes) { margenes = r; colocar() } }

    override fun onSizeChanged(w: Int, h: Int, viejoW: Int, viejoH: Int) = colocar()

    fun colocar() {
        if (width == 0 || height == 0) return
        soltarTodo()
        colocarPantallas()
        colocarBotones()
        if (ajustes.disposicion == Disposicion.PROPIA) ponerPantallasPropias()
        avisarPantallas()
        invalidate()
    }

    private fun ponerPantallasPropias() {
        val partes = ajustes.pantallas(horizontal, n3ds).split(';').map { p -> p.split(':').mapNotNull { it.toFloatOrNull() } }
        if (partes.size != 2 || partes.any { it.size != 3 }) return // en esta posición no se han movido
        for ((r, v) in listOf(arriba, abajo).zip(partes))
            r.set(v[0] * width, v[1] * height, (v[0] + v[2]) * width, v[1] * height + v[2] * width * proporcion(r))
    }

    /** Alto entre ancho. La de arriba de la 3DS es más ancha. */
    private fun proporcion(r: RectF) = if (n3ds && r === arriba) 0.6f else 0.75f
    /** Ancho de la pantalla en la consola, contando la de arriba como 1. */
    private fun anchura(r: RectF) = if (n3ds && r === abajo) 0.8f else 1f

    private fun avisarPantallas() {
        alColocarPantallas(floatArrayOf(arriba.left, arriba.top, arriba.width(), arriba.height(),
            abajo.left, abajo.top, abajo.width(), abajo.height()))
    }

    private fun colocarPantallas() {
        val principal = if (ajustes.intercambiar) abajo else arriba
        val otra = if (ajustes.intercambiar) arriba else abajo
        val x0 = margenes.left.toFloat()
        val y0 = margenes.top.toFloat()
        val w = width - x0 - margenes.right
        val h = height - y0 - margenes.bottom
        fun poner(r: RectF, x: Float, y: Float, ancho: Float) = r.set(x, y, x + ancho, y + ancho * proporcion(r))
        val altoP = proporcion(principal)
        val altoO = proporcion(otra)

        if (!horizontal) {
            // Como la consola: una encima de otra, y debajo sitio para los botones.
            if (ajustes.disposicion == Disposicion.UNA) {
                val a = min(w, h * (if (n3ds) 0.55f else 0.62f) / altoP)
                poner(principal, x0 + (w - a) / 2, y0, a)
                otra.setEmpty()
            } else {
                val hueco = 4 * dp
                // La 3DS lleva más botones: necesita más sitio debajo.
                val a = min(w, (h * (if (n3ds) 0.60f else 0.70f) - hueco) / (altoP * anchura(principal) + altoO * anchura(otra)))
                poner(principal, x0 + (w - a * anchura(principal)) / 2, y0, a * anchura(principal))
                poner(otra, x0 + (w - a * anchura(otra)) / 2, principal.bottom + hueco, a * anchura(otra))
            }
            return
        }
        when (ajustes.disposicion) {
            Disposicion.GRANDE, Disposicion.PROPIA -> {
                // La grande a la izquierda del todo; la otra arriba a la derecha, con los botones debajo.
                val hueco = 6 * dp
                val pequena = min(w * 0.34f, h * 0.58f / altoO)
                val grande = min(w - pequena - hueco, h / altoP)
                val x = x0 + (w - grande - hueco - pequena) / 2
                poner(principal, x, y0 + (h - grande * altoP) / 2, grande)
                poner(otra, x + grande + hueco, principal.top, pequena)
            }
            Disposicion.IGUALES -> {
                val hueco = 6 * dp
                val suma = anchura(principal) + anchura(otra)
                val a = min((w - hueco) / suma, h / maxOf(altoP * anchura(principal), altoO * anchura(otra)))
                val x = x0 + (w - suma * a - hueco) / 2
                poner(principal, x, y0, a * anchura(principal))
                poner(otra, principal.right + hueco, y0, a * anchura(otra))
            }
            Disposicion.UNA -> {
                val a = min(w, h / altoP)
                poner(principal, x0 + (w - a) / 2, y0 + (h - a * altoP) / 2, a)
                otra.setEmpty()
            }
        }
    }

    private fun colocarBotones() {
        val x0 = margenes.left.toFloat()
        val x1 = (width - margenes.right).toFloat()
        val y1 = (height - margenes.bottom).toFloat()
        val lado = min(width, height)
        val u = min(lado / 360f, 1.35f * dp) // unidad: 1/360 del lado corto, sin pasarse en tabletas
        fun poner(id: Id, x: Float, y: Float, w: Float, h: Float) = this[id].run {
            this.x = x; this.y = y; this.w = w * u; this.h = h * u; escala = 1f
        }
        fun rombo(cx: Float, cy: Float, k: Float = 1f) {
            val s = 43 * u * k
            val d = 54 * k
            poner(Id.A, cx + s, cy, d, d)
            poner(Id.B, cx, cy + s, d, d)
            poner(Id.X, cx, cy - s, d, d)
            poner(Id.Y, cx - s, cy, d, d)
        }
        if (n3ds && !horizontal) {
            val techo = maxOf(arriba.bottom, abajo.bottom)
            val v = u * min(1f, (y1 - techo) / (286 * u))       // en móviles cortos, todo un poco más junto
            fun fila(id: Id, x: Float, w: Float) = poner(id, x, techo + 24 * v, w, 36f)
            val medio = width / 2f
            fila(Id.L, x0 + 36 * u, 60f); fila(Id.ZL, x0 + 98 * u, 52f)
            fila(Id.MENU, medio - 22 * u, 40f); fila(Id.RAPIDO, medio + 22 * u, 40f)
            fila(Id.ZR, x1 - 98 * u, 52f); fila(Id.R, x1 - 36 * u, 60f)
            val k = v / u
            poner(Id.PALANCA, x0 + 76 * u, techo + 110 * v, 116 * k, 116 * k)
            poner(Id.CRUZ, x0 + 76 * u, techo + 226 * v, 104 * k, 104 * k)
            poner(Id.MICRO, medio - 6 * u, techo + 70 * v, 34f, 34f)
            rombo(x1 - 84 * u, techo + 118 * v, k)
            poner(Id.C, x1 - 150 * u, techo + 214 * v, 56 * k, 56 * k)
            poner(Id.SELECT, x1 - 122 * u, techo + 264 * v, 70f, 28 * k)
            poner(Id.START, x1 - 44 * u, techo + 264 * v, 70f, 28 * k)
        } else if (n3ds) {
            fun arribaDeTodo(id: Id, x: Float) = poner(id, x0 + x * u, margenes.top + 22 * u, 40f, 34f)
            arribaDeTodo(Id.MENU, 26f); arribaDeTodo(Id.RAPIDO, 72f); arribaDeTodo(Id.MICRO, 118f)
            poner(Id.L, x0 + 42 * u, y1 - 288 * u, 68f, 36f)
            poner(Id.ZL, x0 + 112 * u, y1 - 288 * u, 56f, 36f)
            poner(Id.PALANCA, x0 + 84 * u, y1 - 200 * u, 124f, 124f)
            poner(Id.CRUZ, x0 + 84 * u, y1 - 66 * u, 116f, 116f)
            rombo(x1 - 78 * u, y1 - 74 * u, 0.92f)
            val x = x1 - 186 * u
            poner(Id.R, x, y1 - 112 * u, 64f, 36f)
            poner(Id.ZR, x - 70 * u, y1 - 112 * u, 56f, 36f)
            poner(Id.C, x - 70 * u, y1 - 48 * u, 58f, 58f)
            poner(Id.SELECT, x, y1 - 66 * u, 68f, 28f)
            poner(Id.START, x, y1 - 28 * u, 68f, 28f)
        } else if (!horizontal) {
            val techo = maxOf(arriba.bottom, abajo.bottom)
            val fila = techo + 30 * u                           // L, menú, avance rápido y R
            val pie = y1 - 26 * u                               // SELECT y START
            val centro = min((fila + pie) / 2 + 4 * u, fila + 130 * u)
            poner(Id.L, x0 + 44 * u, fila, 72f, 38f)
            poner(Id.R, x1 - 44 * u, fila, 72f, 38f)
            poner(Id.MENU, width / 2f - 26 * u, fila, 40f, 36f)
            poner(Id.RAPIDO, width / 2f + 26 * u, fila, 40f, 36f)
            poner(Id.CRUZ, x0 + 78 * u, centro, 130f, 130f)
            poner(Id.MICRO, x0 + 174 * u, centro, 40f, 40f)
            rombo(x1 - 84 * u, centro)
            val abajoDeTodo = min(pie, centro + 108 * u)
            poner(Id.SELECT, width / 2f - 42 * u, abajoDeTodo, 74f, 30f)
            poner(Id.START, width / 2f + 42 * u, abajoDeTodo, 74f, 30f)
        } else {
            val y = y1 - 84 * u
            poner(Id.CRUZ, x0 + 88 * u, y, 142f, 142f)
            rombo(x1 - 84 * u, y)
            poner(Id.L, x0 + 46 * u, y - 118 * u, 76f, 40f)
            // R, SELECT y START, en el hueco que queda bajo la pantalla pequeña: ahí no tapan nada.
            val x = x1 - 200 * u
            poner(Id.R, x, y - 44 * u, 70f, 40f)
            poner(Id.SELECT, x, y + 8 * u, 70f, 30f)
            poner(Id.START, x, y + 50 * u, 70f, 30f)
            poner(Id.MENU, x0 + 26 * u, margenes.top + 24 * u, 40f, 36f)
            poner(Id.RAPIDO, x0 + 74 * u, margenes.top + 24 * u, 40f, 36f)
            poner(Id.MICRO, x0 + 122 * u, margenes.top + 24 * u, 40f, 36f)
        }
        for (parte in ajustes.botones(horizontal, n3ds).split(';')) {
            val v = parte.split(':')
            if (v.size != 4) continue
            val c = controles.find { it.id.name == v[0] } ?: continue
            c.x = (v[1].toFloatOrNull() ?: continue) * width
            c.y = (v[2].toFloatOrNull() ?: continue) * height
            c.escala = (v[3].toFloatOrNull() ?: continue).coerceIn(0.5f, 2f)
        }
    }

    private var movido = false

    private fun guardar() {
        if (pantallasMovidas) {
            pantallasMovidas = false
            ajustes.guardarPantallas(horizontal, n3ds, listOf(arriba, abajo).joinToString(";") { "${it.left / width}:${it.top / height}:${it.width() / width}" })
            ajustes.disposicion = Disposicion.PROPIA
        }
        if (!movido) return
        movido = false
        ajustes.guardarBotones(horizontal, n3ds, controles.joinToString(";") { "${it.id}:${it.x / width}:${it.y / height}:${it.escala}" })
    }

    fun restablecer() {
        movido = false
        pantallasMovidas = false
        elegido = null
        pantallaElegida = null
        alElegir(null)
        ocultos = emptySet()
        ajustes.guardarOcultos(n3ds, ocultos)
        ajustes.guardarBotones(horizontal, n3ds, "")
        ajustes.guardarPantallas(horizontal, n3ds, "")
        if (ajustes.disposicion == Disposicion.PROPIA) ajustes.disposicion = Disposicion.GRANDE
        colocar()
    }

    fun escalarElegido(paso: Float) {
        pantallaElegida?.let { r ->
            val ancho = (r.width() * (1 + paso)).coerceIn(width * 0.15f, min(width.toFloat(), height / proporcion(r)))
            moverPantalla(r, r.centerX() - ancho / 2, r.centerY() - ancho * proporcion(r) / 2, ancho)
            return
        }
        val c = elegido ?: return
        c.escala = (c.escala + paso).coerceIn(0.5f, 2f)
        movido = true
        invalidate()
    }

    fun ocultarElegido() {
        val id = elegido?.id?.takeIf { it != Id.MENU }?.name ?: return
        ocultos = if (id in ocultos) ocultos - id else ocultos + id
        ajustes.guardarOcultos(n3ds, ocultos)
        alElegir(id in ocultos)
        invalidate()
    }

    private fun moverPantalla(r: RectF, x: Float, y: Float, ancho: Float) {
        val alto = ancho * proporcion(r)
        val x0 = x.coerceIn(0f, maxOf(0f, width - ancho))
        val y0 = y.coerceIn(0f, maxOf(0f, height - alto))
        r.set(x0, y0, x0 + ancho, y0 + alto)
        pantallasMovidas = true
        avisarPantallas()
        invalidate()
    }

    // ---------------------------------------------------------------- Dedos
    fun enPantallaTactil(x: Float, y: Float) = abajo.contains(x, y)
    private fun visible(c: Control) = (!conMando || c.id == Id.MENU) && (c.id != Id.MICRO || conSoplar) && (editando || c.id.name !in ocultos) && when (c.id) {
        Id.PALANCA -> n3ds
        Id.C, Id.ZL, Id.ZR -> n3ds && ajustes.new3ds
        else -> true
    }
    private fun controlEn(x: Float, y: Float, margen: Float) =
        controles.filter { visible(it) && it.contiene(x, y, margen) }.minByOrNull { hypot(x - it.x, y - it.y) }

    @SuppressLint("ClickableViewAccessibility")
    override fun onTouchEvent(e: MotionEvent): Boolean {
        if (editando) return editar(e)
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                val i = e.actionIndex
                dedos[e.getPointerId(i)] = empezar(e.getX(i), e.getY(i))
            }
            MotionEvent.ACTION_MOVE -> for (i in 0 until e.pointerCount) mover(dedos[e.getPointerId(i)] ?: continue, e.getX(i), e.getY(i))
            MotionEvent.ACTION_POINTER_UP, MotionEvent.ACTION_UP ->
                dedos.remove(e.getPointerId(e.actionIndex))?.let(::soltar)
            MotionEvent.ACTION_CANCEL -> soltarTodo()
        }
        actualizar()
        return true
    }

    private fun empezar(x: Float, y: Float): Dedo {
        // Primero lo exacto; con margen, solo donde no se esté tocando la pantalla de la consola.
        val c = controlEn(x, y, 0f) ?: if (abajo.contains(x, y)) null else controlEn(x, y, 12 * dp)
        val dedo = when {
            c?.id == Id.MENU -> { alAbrirMenu(); Dedo(Uso.NADA) }
            c?.id == Id.RAPIDO -> { tic(); alPulsarRapido(); Dedo(Uso.NADA) }
            c?.id == Id.MICRO -> { tic(); alSoplar(true); Dedo(Uso.SOPLAR) }
            c?.id == Id.CRUZ -> Dedo(Uso.CRUZ)
            c?.id == Id.PALANCA -> Dedo(Uso.PALANCA)
            c?.id == Id.C -> Dedo(Uso.C)
            c != null -> Dedo(Uso.BOTONES)
            abajo.contains(x, y) && dedos.values.none { it.uso == Uso.PANTALLA } -> Dedo(Uso.PANTALLA)
            else -> Dedo(Uso.BOTONES) // un dedo que llega deslizando a un botón también lo pulsa
        }
        mover(dedo, x, y)
        return dedo
    }

    private fun mover(d: Dedo, x: Float, y: Float) {
        when (d.uso) {
            Uso.BOTONES -> d.mascara = controlEn(x, y, 6 * dp)?.boton ?: 0
            Uso.CRUZ -> d.mascara = direccion(x, y)
            Uso.PANTALLA -> alTocarPantalla(
                ((x - abajo.left) * tactilW / abajo.width()).toInt().coerceIn(0, tactilW - 1),
                ((y - abajo.top) * tactilH / abajo.height()).toInt().coerceIn(0, tactilH - 1))
            Uso.PALANCA, Uso.C -> inclinar(d, this[if (d.uso == Uso.C) Id.C else Id.PALANCA], x, y)
            Uso.SOPLAR, Uso.NADA -> {}
        }
    }

    private val tactilW = if (n3ds) 320 else 256
    private val tactilH = if (n3ds) 240 else 192

    private fun inclinar(d: Dedo, c: Control, x: Float, y: Float) {
        // El tope llega algo antes del borde: así se alcanza sin tener que salirse.
        val dx = (x - c.x) / (c.ancho * 0.42f)
        val dy = (y - c.y) / (c.alto * 0.42f)
        val largo = maxOf(1f, hypot(dx, dy))
        d.x = dx / largo
        d.y = dy / largo
        if (d.uso == Uso.C) alMoverC(d.x, d.y) else alMoverPalanca(d.x, d.y)
        invalidate()
    }

    /** Ocho direcciones según el ángulo; el centro no pulsa nada. */
    private fun direccion(x: Float, y: Float): Int {
        val c = this[Id.CRUZ]
        val dx = x - c.x
        val dy = y - c.y
        if (hypot(dx, dy) < c.ancho * 0.10f) return 0
        val octavo = ((Math.toDegrees(atan2(dy, dx).toDouble()) + 360) / 45).roundToInt() % 8
        return OCTAVOS[octavo]
    }

    private fun actualizar() {
        val nueva = dedos.values.fold(0) { m, d -> m or d.mascara }
        if (nueva == mascara) return
        if (nueva and mascara.inv() != 0) tic()
        mascara = nueva
        alPulsarBotones(nueva)
        invalidate()
    }

    fun soltarTodo() {
        dedos.values.forEach(::soltar)
        dedos.clear()
        actualizar()
    }

    private fun soltar(d: Dedo) {
        if (d.uso == Uso.PANTALLA) alTocarPantalla(-1, 0)
        if (d.uso == Uso.SOPLAR) alSoplar(false)
        if (d.uso == Uso.PALANCA) alMoverPalanca(0f, 0f)
        if (d.uso == Uso.C) alMoverC(0f, 0f)
        invalidate()
    }

    private fun tic() {
        if (ajustes.vibrar) performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP)
    }

    private fun editar(e: MotionEvent): Boolean {
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                elegido = controlEn(e.x, e.y, 12 * dp)?.also { agarreX = it.x - e.x; agarreY = it.y - e.y }
                pantallaElegida = if (elegido != null) null else listOf(abajo, arriba).find { it.contains(e.x, e.y) }
                    ?.also { agarreX = it.left - e.x; agarreY = it.top - e.y }
                alElegir(elegido?.takeIf { it.id != Id.MENU }?.let { it.id.name in ocultos })
            }
            MotionEvent.ACTION_MOVE -> pantallaElegida?.let { moverPantalla(it, e.x + agarreX, e.y + agarreY, it.width()) } ?: elegido?.let {
                it.x = (e.x + agarreX).coerceIn(it.ancho / 2, width - it.ancho / 2)
                it.y = (e.y + agarreY).coerceIn(it.alto / 2, height - it.alto / 2)
                movido = true
            }
        }
        invalidate()
        return true
    }

    // ---------------------------------------------------------------- Dibujo
    override fun onDraw(canvas: Canvas) {
        val alfa = if (editando) 0.9f else ajustes.opacidad
        if (editando) for (r in listOf(arriba, abajo)) if (!r.isEmpty) {
            pintura.style = Paint.Style.STROKE
            pintura.strokeWidth = (if (r === pantallaElegida) 4 else 2) * dp
            pintura.color = color(if (r === pantallaElegida) MORADO else 0xFFFFFF, 0.8f)
            canvas.drawRect(r, pintura)
        }
        for (c in controles) if (visible(c)) dibujar(canvas, c, if (c.id.name in ocultos) 0.2f else alfa)
    }

    private fun color(rgb: Int, alfa: Float) = Color.argb((alfa * 255).toInt().coerceIn(0, 255), Color.red(rgb), Color.green(rgb), Color.blue(rgb))

    private fun dibujar(canvas: Canvas, c: Control, alfa: Float) {
        val pulsado = c.boton and mascara != 0 || (c.id == Id.RAPIDO && rapido) ||
            (c.id == Id.MICRO && dedos.values.any { it.uso == Uso.SOPLAR })
        val fondo = when {
            c === elegido -> MORADO
            pulsado -> MORADO
            else -> 0x3A3F4B
        }
        val r = RectF(c.x - c.ancho / 2, c.y - c.alto / 2, c.x + c.ancho / 2, c.y + c.alto / 2)
        pintura.style = Paint.Style.FILL
        if (c.id == Id.CRUZ) return dibujarCruz(canvas, c, r, alfa)
        if (c.id == Id.PALANCA || c.id == Id.C) return dibujarPalanca(canvas, c, alfa)
        val radio = min(c.ancho, c.alto) / 2
        pintura.color = color(fondo, alfa)
        canvas.drawRoundRect(r, radio, radio, pintura)
        pintura.style = Paint.Style.STROKE
        pintura.strokeWidth = 1.2f * dp
        pintura.color = color(0xFFFFFF, alfa * 0.35f)
        canvas.drawRoundRect(r, radio, radio, pintura)
        pintura.color = color(0xFFFFFF, min(1f, alfa + 0.25f))
        pintura.strokeCap = Paint.Cap.ROUND
        when (c.id) {
            Id.MENU -> {
                pintura.strokeWidth = c.alto * 0.07f
                for (i in -1..1) canvas.drawLine(c.x - c.alto * 0.22f, c.y + i * c.alto * 0.17f, c.x + c.alto * 0.22f, c.y + i * c.alto * 0.17f, pintura)
            }
            Id.RAPIDO -> {
                pintura.strokeWidth = c.alto * 0.08f
                val s = c.alto * 0.18f
                for (dx in floatArrayOf(-s * 0.9f, s * 0.3f)) {
                    canvas.drawLine(c.x + dx, c.y - s, c.x + dx + s, c.y, pintura)
                    canvas.drawLine(c.x + dx + s, c.y, c.x + dx, c.y + s, pintura)
                }
            }
            Id.MICRO -> {
                val s = c.alto * 0.11f
                pintura.strokeWidth = c.alto * 0.06f
                canvas.drawRoundRect(c.x - s, c.y - s * 2.6f, c.x + s, c.y + s * 0.6f, s, s, pintura)
                canvas.drawArc(c.x - s * 1.9f, c.y - s * 2f, c.x + s * 1.9f, c.y + s * 1.6f, 0f, 180f, false, pintura)
                canvas.drawLine(c.x, c.y + s * 1.6f, c.x, c.y + s * 2.6f, pintura)
            }
            else -> {
                pintura.style = Paint.Style.FILL
                pintura.textAlign = Paint.Align.CENTER
                pintura.isFakeBoldText = true
                pintura.textSize = if (c.etiqueta.length > 1) c.alto * 0.36f else min(c.ancho, c.alto) * 0.42f
                canvas.drawText(c.etiqueta, c.x, c.y - (pintura.ascent() + pintura.descent()) / 2, pintura)
            }
        }
    }

    private fun dibujarPalanca(canvas: Canvas, c: Control, alfa: Float) {
        val uso = if (c.id == Id.C) Uso.C else Uso.PALANCA
        val dedo = dedos.values.find { it.uso == uso }
        val radio = c.ancho / 2
        pintura.color = color(0x3A3F4B, alfa * 0.55f)
        canvas.drawCircle(c.x, c.y, radio, pintura)
        val x = c.x + (dedo?.x ?: 0f) * radio * 0.42f
        val y = c.y + (dedo?.y ?: 0f) * radio * 0.42f
        pintura.color = color(if (dedo != null || c === elegido) MORADO else 0x5A6070, alfa)
        canvas.drawCircle(x, y, radio * 0.58f, pintura)
        pintura.style = Paint.Style.STROKE
        pintura.strokeWidth = 1.2f * dp
        pintura.color = color(0xFFFFFF, alfa * 0.35f)
        canvas.drawCircle(c.x, c.y, radio, pintura)
        canvas.drawCircle(x, y, radio * 0.58f, pintura)
        if (c.etiqueta.isEmpty()) return
        pintura.style = Paint.Style.FILL
        pintura.textAlign = Paint.Align.CENTER
        pintura.isFakeBoldText = true
        pintura.color = color(0xFFFFFF, min(1f, alfa + 0.25f))
        pintura.textSize = radio * 0.6f
        canvas.drawText(c.etiqueta, x, y - (pintura.ascent() + pintura.descent()) / 2, pintura)
    }

    private fun dibujarCruz(canvas: Canvas, c: Control, r: RectF, alfa: Float) {
        val brazo = c.ancho / 6 // medio ancho del brazo
        val esquina = brazo * 0.35f
        val base = color(if (c === elegido) MORADO else 0x3A3F4B, alfa)
        // Cuatro brazos y el centro sin solaparse, para que la transparencia quede uniforme.
        val brazos = listOf(
            Boton.ARRIBA to RectF(c.x - brazo, r.top, c.x + brazo, c.y - brazo),
            Boton.ABAJO to RectF(c.x - brazo, c.y + brazo, c.x + brazo, r.bottom),
            Boton.IZQUIERDA to RectF(r.left, c.y - brazo, c.x - brazo, c.y + brazo),
            Boton.DERECHA to RectF(c.x + brazo, c.y - brazo, r.right, c.y + brazo),
        )
        pintura.color = base
        canvas.drawRect(c.x - brazo, c.y - brazo, c.x + brazo, c.y + brazo, pintura)
        for ((boton, b) in brazos) {
            pintura.style = Paint.Style.FILL
            pintura.color = if (mascara and boton != 0) color(MORADO, alfa) else base
            canvas.drawRoundRect(b, esquina, esquina, pintura)
            val px = b.centerX() + (b.centerX() - c.x) * 0.12f
            val py = b.centerY() + (b.centerY() - c.y) * 0.12f
            val largo = hypot(b.centerX() - c.x, b.centerY() - c.y)
            val ux = (b.centerX() - c.x) / largo
            val uy = (b.centerY() - c.y) / largo
            val s = brazo * 0.35f
            pintura.style = Paint.Style.STROKE
            pintura.strokeWidth = brazo * 0.14f
            pintura.strokeCap = Paint.Cap.ROUND
            pintura.color = color(0xFFFFFF, min(1f, alfa + 0.1f))
            canvas.drawLine(px + ux * s * 0.6f, py + uy * s * 0.6f, px - ux * s * 0.4f + uy * s, py - uy * s * 0.4f + ux * s, pintura)
            canvas.drawLine(px + ux * s * 0.6f, py + uy * s * 0.6f, px - ux * s * 0.4f - uy * s, py - uy * s * 0.4f - ux * s, pintura)
        }
    }

    private companion object {
        const val MORADO = 0x8F7BFF
        val OCTAVOS = intArrayOf(
            Boton.DERECHA, Boton.DERECHA or Boton.ABAJO, Boton.ABAJO, Boton.ABAJO or Boton.IZQUIERDA,
            Boton.IZQUIERDA, Boton.IZQUIERDA or Boton.ARRIBA, Boton.ARRIBA, Boton.ARRIBA or Boton.DERECHA)
    }
}
