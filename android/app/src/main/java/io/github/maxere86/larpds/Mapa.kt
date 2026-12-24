package io.github.maxere86.larpds

import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import io.github.maxere86.larpds.R.string as textos // la acción R tapa a la clase R

/** Lo que se puede hacer con un botón del mando. `texto` = null: se enseña `nombre`. */
enum class Accion(val boton: Int, val nombre: String, val texto: Int? = null) {
    A(Boton.A, "A"), B(Boton.B, "B"), X(Boton.X, "X"), Y(Boton.Y, "Y"), L(Boton.L, "L"), R(Boton.R, "R"),
    START(Boton.START, "START"), SELECT(Boton.SELECT, "SELECT"),
    ARRIBA(Boton.ARRIBA, "", textos.arriba), ABAJO(Boton.ABAJO, "", textos.abajo),
    IZQUIERDA(Boton.IZQUIERDA, "", textos.izquierda), DERECHA(Boton.DERECHA, "", textos.derecha),
    ZL(Boton.ZL, "ZL (3DS)"), ZR(Boton.ZR, "ZR (3DS)"),
    TOCAR(Boton.R3, "", textos.accion_tocar),
    MENU(0, "", textos.menu), RAPIDO(0, "", textos.accion_rapido), PANTALLAS(0, "", textos.intercambiar),
    GUARDAR(0, "", textos.accion_guardar), CARGAR(0, "", textos.accion_cargar),
    REBOBINAR(0, "", textos.rebobinar), SOPLAR(0, "", textos.accion_soplar),
}

/** Qué hace cada botón del mando. Se guarda como "código:acción;…". */
class Mapa(private val ajustes: Ajustes) {
    var teclas: Map<Int, Accion> = leer()
        private set

    operator fun get(tecla: Int) = teclas[tecla]
    /** Mientras no se cambien los botones, en los juegos de 3DS los gatillos son ZL y ZR. */
    fun para(tecla: Int, n3ds: Boolean) = if (!n3ds || ajustes.mapa.isNotEmpty()) teclas[tecla] else when (tecla) {
        KeyEvent.KEYCODE_BUTTON_L2 -> Accion.ZL
        KeyEvent.KEYCODE_BUTTON_R2 -> Accion.ZR
        else -> teclas[tecla]
    }
    fun tecla(a: Accion) = teclas.entries.find { it.value == a }?.key

    /** Un botón hace una sola cosa y cada cosa tiene un solo botón. */
    fun poner(a: Accion, tecla: Int) {
        teclas = teclas.filter { it.key != tecla && it.value != a } + (tecla to a)
        ajustes.mapa = teclas.entries.joinToString(";") { "${it.key}:${it.value.name}" }
    }

    fun restablecer() { ajustes.mapa = ""; teclas = leer() }

    private fun leer(): Map<Int, Accion> {
        val guardado = ajustes.mapa
        if (guardado.isEmpty()) return FABRICA
        return guardado.split(';').mapNotNull { p ->
            val (t, a) = p.split(':').takeIf { it.size == 2 } ?: return@mapNotNull null
            (t.toIntOrNull() ?: return@mapNotNull null) to (Accion.entries.find { it.name == a } ?: return@mapNotNull null)
        }.toMap()
    }

    companion object {
        // Por posición, como en Windows: el botón de abajo del mando es la B de la DS.
        private val FABRICA = mapOf(
            KeyEvent.KEYCODE_BUTTON_A to Accion.B, KeyEvent.KEYCODE_BUTTON_B to Accion.A,
            KeyEvent.KEYCODE_BUTTON_X to Accion.Y, KeyEvent.KEYCODE_BUTTON_Y to Accion.X,
            KeyEvent.KEYCODE_BUTTON_L1 to Accion.L, KeyEvent.KEYCODE_BUTTON_R1 to Accion.R,
            KeyEvent.KEYCODE_BUTTON_START to Accion.START, KeyEvent.KEYCODE_BUTTON_SELECT to Accion.SELECT,
            KeyEvent.KEYCODE_DPAD_UP to Accion.ARRIBA, KeyEvent.KEYCODE_DPAD_DOWN to Accion.ABAJO,
            KeyEvent.KEYCODE_DPAD_LEFT to Accion.IZQUIERDA, KeyEvent.KEYCODE_DPAD_RIGHT to Accion.DERECHA,
            KeyEvent.KEYCODE_BUTTON_THUMBR to Accion.TOCAR, KeyEvent.KEYCODE_BUTTON_R2 to Accion.RAPIDO,
            KeyEvent.KEYCODE_BUTTON_L2 to Accion.REBOBINAR, KeyEvent.KEYCODE_BUTTON_MODE to Accion.MENU,
            KeyEvent.KEYCODE_BUTTON_THUMBL to Accion.PANTALLAS,
        )

        fun esMando(fuente: Int) = fuente and InputDevice.SOURCE_GAMEPAD == InputDevice.SOURCE_GAMEPAD ||
            fuente and InputDevice.SOURCE_JOYSTICK == InputDevice.SOURCE_JOYSTICK

        fun nombre(tecla: Int) = KeyEvent.keyCodeToString(tecla).removePrefix("KEYCODE_").removePrefix("BUTTON_").replace('_', ' ')
    }
}

/** Muchos mandos mandan L2 y R2 como ejes y no como botones: aquí se convierten. */
class Gatillos(private val alCambiar: (tecla: Int, pulsado: Boolean) -> Unit) {
    private val puestos = booleanArrayOf(false, false)
    fun mirar(e: MotionEvent) {
        mirar(0, KeyEvent.KEYCODE_BUTTON_L2, maxOf(e.getAxisValue(MotionEvent.AXIS_LTRIGGER), e.getAxisValue(MotionEvent.AXIS_BRAKE)))
        mirar(1, KeyEvent.KEYCODE_BUTTON_R2, maxOf(e.getAxisValue(MotionEvent.AXIS_RTRIGGER), e.getAxisValue(MotionEvent.AXIS_GAS)))
    }
    private fun mirar(i: Int, tecla: Int, v: Float) {
        val si = if (puestos[i]) v > 0.35f else v > 0.55f
        if (si != puestos[i]) { puestos[i] = si; alCambiar(tecla, si) }
    }
}

/** Pantalla para elegir los botones. `capturar` recibe quién se queda con el próximo botón que se pulse. */
@Composable
fun PantallaMando(ajustes: Ajustes, cerrar: () -> Unit, capturar: (((Int) -> Unit)?) -> Unit) {
    val mapa = remember { Mapa(ajustes) }
    var esperando by remember { mutableStateOf<Accion?>(null) }
    var version by remember { mutableIntStateOf(0) }
    DisposableEffect(Unit) { onDispose { capturar(null) } }
    fun esperar(a: Accion?) {
        esperando = a
        capturar(if (a == null) null else { tecla -> mapa.poner(a, tecla); version++; esperar(null) })
    }
    PantallaEntera(stringResource(R.string.mando), cerrar) {
        Column(Modifier.verticalScroll(rememberScrollState())) {
            Text(stringResource(R.string.mando_ayuda), Modifier.padding(horizontal = 20.dp, vertical = 8.dp), color = MaterialTheme.colorScheme.onSurfaceVariant)
            key(version) {
                for (a in Accion.entries) {
                    val puesto = mapa.tecla(a)?.let(Mapa::nombre) ?: "—"
                    Fila(a.texto?.let { stringResource(it) } ?: a.nombre, null, {
                        Text(if (esperando == a) stringResource(R.string.pulsa_boton) else puesto, color = MaterialTheme.colorScheme.primary)
                    }) { esperar(if (esperando == a) null else a) }
                }
            }
            TextButton({ esperar(null); mapa.restablecer(); version++ }, Modifier.padding(12.dp)) { Text(stringResource(R.string.restablecer)) }
        }
    }
}
