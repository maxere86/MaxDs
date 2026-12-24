package io.github.maxere86.larpds

import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.dp

/** Salas de 3DS: el inalámbrico local por red, las mismas que en Windows y Azahar (maxds_room_* en maxds_extras.cpp). */
class Sala(val fase: Int = FUERA, val propia: Boolean = false, val nombre: String = "", val plazas: Int = 0, val miembros: List<Miembro> = emptyList()) {
    class Miembro(val apodo: String, val juego: String)
    /** Lo ocurrido desde la última vez. `tipo`: "chat", "entra", "sale", "echado" o "error". */
    class Suceso(val tipo: String, val quien: String, val texto: String = "")

    companion object {
        const val FUERA = 0
        const val ENTRANDO = 1
        const val DENTRO = 2
        const val PUERTO = 24872

        fun mirar(): Pair<Sala, List<Suceso>> = leer(String(Motor.salaMirar()))

        fun leer(texto: String): Pair<Sala, List<Suceso>> {
            var fase = FUERA; var propia = false; var nombre = ""; var plazas = 0
            val miembros = ArrayList<Miembro>()
            val sucesos = ArrayList<Suceso>()
            for (l in texto.lines()) {
                val c = l.split('\t')
                val a = c.getOrElse(1) { "" }
                val b = c.getOrElse(2) { "" }
                when (c[0]) {
                    "estado" -> { fase = when (a) { "dentro" -> DENTRO; "entrando" -> ENTRANDO; else -> FUERA }; propia = b == "1" }
                    "sala" -> { nombre = a; plazas = b.toIntOrNull() ?: 0 }
                    "miembro" -> miembros += Miembro(a, b)
                    "chat" -> sucesos += Suceso("chat", a, b)
                    "aviso" -> when (a) { "1" -> "entra"; "2" -> "sale"; "3", "4" -> "echado"; else -> null }?.let { sucesos += Suceso(it, b) }
                    "error" -> sucesos += Suceso("error", "", a)
                }
            }
            return Sala(fase, propia, nombre, plazas, miembros) to sucesos
        }

        fun error(codigo: String) = when (codigo) {
            "CouldNotConnect" -> R.string.sala_error_conectar
            "WrongPassword" -> R.string.sala_error_clave
            "NameCollision" -> R.string.sala_error_apodo
            "RoomIsFull" -> R.string.sala_error_llena
            "WrongVersion" -> R.string.sala_error_version
            "ConsoleIdCollision", "MaxCollision" -> R.string.sala_error_consola
            "HostKicked", "HostBanned" -> R.string.sala_error_echado
            "LostConnection" -> R.string.sala_error_perdida
            else -> R.string.sala_error
        }

        /** "192.168.1.20" o "192.168.1.20:24872". */
        fun direccion(texto: String): Pair<String, Int>? {
            val m = Regex("([A-Za-z0-9](?:[A-Za-z0-9.-]{0,251}[A-Za-z0-9])?)(?::(\\d{1,5}))?").matchEntire(texto.trim()) ?: return null
            val puerto = m.groupValues[2].ifEmpty { "$PUERTO" }.toInt()
            return if (puerto in 1..65535) m.groupValues[1] to puerto else null
        }

        /** Lo que admiten las salas: de 4 a 20 letras sin acentos, números, espacios y . _ - */
        fun limpiar(apodo: String) = simpleConMayusculas(apodo).filter { it in 'a'..'z' || it in 'A'..'Z' || it in '0'..'9' || it in " ._-" }.take(20)
        private fun simpleConMayusculas(s: String) = java.text.Normalizer.normalize(s, java.text.Normalizer.Form.NFD).replace(Regex("\\p{Mn}+"), "")
    }
}

/** Crear una sala, entrar en una o ver en la que se está. Encima del juego, que tiene que estar abierto. */
@Composable
fun PantallaSala(
    ajustes: Ajustes, sala: Sala, chat: List<String>, fallo: Int, ocupado: Boolean, cerrar: () -> Unit, jugar: () -> Unit,
    crear: (apodo: String, nombre: String, puerto: Int, clave: String, plazas: Int) -> Unit,
    entrar: (apodo: String, direccion: String, puerto: Int, clave: String) -> Unit, decir: (String) -> Unit, salir: () -> Unit,
) {
    var publicas by remember { mutableStateOf(false) }
    var elegida by remember { mutableStateOf<SalaPublica?>(null) }
    if (publicas && sala.fase == Sala.FUERA) PantallaSalasPublicas({ publicas = false }) { elegida = it; publicas = false }
    else FormularioSala(ajustes, sala, chat, fallo, ocupado, cerrar, jugar, crear, entrar, decir, salir, elegida) { publicas = true }
}

@Composable
private fun FormularioSala(
    ajustes: Ajustes, sala: Sala, chat: List<String>, fallo: Int, ocupado: Boolean, cerrar: () -> Unit, jugar: () -> Unit,
    crear: (apodo: String, nombre: String, puerto: Int, clave: String, plazas: Int) -> Unit,
    entrar: (apodo: String, direccion: String, puerto: Int, clave: String) -> Unit, decir: (String) -> Unit, salir: () -> Unit,
    elegida: SalaPublica?, verPublicas: () -> Unit,
) = PantallaEntera(stringResource(R.string.salas), cerrar) {
    val ctx = LocalContext.current
    var apodo by remember { mutableStateOf(ajustes.salaApodo.ifEmpty { Sala.limpiar(Cerca.nombrePropio(ctx, ajustes)).trim() }) }
    var direccion by remember { mutableStateOf(elegida?.direccion ?: ajustes.salaDireccion) }
    var claveEntrar by remember { mutableStateOf("") }
    var nombre by remember { mutableStateOf(ajustes.salaNombre) }
    var claveCrear by remember { mutableStateOf("") }
    var plazas by remember { mutableIntStateOf(4) }
    var puerto by remember { mutableStateOf("${Sala.PUERTO}") }
    var mal by remember { mutableIntStateOf(0) }
    val libre = !ocupado && sala.fase == Sala.FUERA

    fun apodoBien(): Boolean {
        apodo = apodo.trim()
        mal = if (apodo.length < 4) R.string.sala_apodo_corto else 0
        if (mal == 0) ajustes.salaApodo = apodo
        return mal == 0
    }

    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(horizontal = 20.dp, vertical = 8.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp)) {
        if (sala.fase == Sala.DENTRO) {
            Card(Modifier.fillMaxWidth()) {
                Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Text("${sala.nombre} (${sala.miembros.size}/${sala.plazas})", style = MaterialTheme.typography.titleMedium)
                    for (m in sala.miembros) Column {
                        Text(m.apodo, fontWeight = FontWeight.Medium)
                        Text(m.juego.ifEmpty { stringResource(R.string.sala_sin_juego) }, style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant)
                    }
                }
            }
            if (sala.propia) {
                val mias = remember { Cerca.direcciones() }
                val p = puerto.toIntOrNull() ?: Sala.PUERTO
                if (mias.isNotEmpty()) SelectionContainer { Text(stringResource(R.string.sala_mi_direccion, mias.joinToString("  ") { "$it:$p" })) }
            }
            Text(stringResource(R.string.sala_dentro), color = MaterialTheme.colorScheme.onSurfaceVariant)
            Button(jugar, Modifier.fillMaxWidth()) { Text(stringResource(R.string.sala_jugar)) }
            Text(stringResource(R.string.sala_chat), style = MaterialTheme.typography.titleSmall)
            for (l in chat.takeLast(30)) Text(l, style = MaterialTheme.typography.bodyMedium)
            var mensaje by remember { mutableStateOf("") }
            fun enviar() { if (mensaje.isNotBlank()) { decir(mensaje.trim()); mensaje = "" } }
            Row(horizontalArrangement = Arrangement.spacedBy(10.dp), verticalAlignment = Alignment.CenterVertically) {
                OutlinedTextField(mensaje, { mensaje = it.take(200) }, Modifier.weight(1f), singleLine = true, label = { Text(stringResource(R.string.sala_mensaje)) },
                    keyboardOptions = KeyboardOptions(imeAction = ImeAction.Send), keyboardActions = KeyboardActions(onSend = { enviar() }))
                FilledTonalButton(::enviar, enabled = mensaje.isNotBlank()) { Text(stringResource(R.string.sala_enviar)) }
            }
            OutlinedButton(salir, Modifier.fillMaxWidth(), enabled = !ocupado) { Text(stringResource(R.string.sala_salir)) }
            return@Column
        }

        Text(stringResource(R.string.salas_detalle))
        val error = if (mal != 0) mal else fallo
        if (sala.fase == Sala.ENTRANDO || ocupado) Row(verticalAlignment = Alignment.CenterVertically) {
            CircularProgressIndicator(Modifier.size(22.dp), strokeWidth = 2.dp)
            Text(stringResource(R.string.sala_conectando), Modifier.padding(start = 12.dp))
        } else if (error != 0) Text(stringResource(error), color = MaterialTheme.colorScheme.error)
        OutlinedTextField(apodo, { apodo = Sala.limpiar(it) }, Modifier.fillMaxWidth(), singleLine = true, label = { Text(stringResource(R.string.sala_apodo)) },
            supportingText = { Text(stringResource(R.string.sala_apodo_ayuda)) })

        Text(stringResource(R.string.sala_entrar_titulo), style = MaterialTheme.typography.titleMedium)
        FilledTonalButton(verPublicas, Modifier.fillMaxWidth(), enabled = libre) { Text(stringResource(R.string.publicas_ver)) }
        if (elegida != null && elegida.direccion == direccion)
            Text(stringResource(if (elegida.clave) R.string.publicas_elegida_clave else R.string.publicas_elegida, elegida.nombre), color = MaterialTheme.colorScheme.primary)
        OutlinedTextField(direccion, { direccion = it }, Modifier.fillMaxWidth(), singleLine = true, label = { Text(stringResource(R.string.sala_direccion)) },
            placeholder = { Text("192.168.1.20:${Sala.PUERTO}") }, keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri))
        Clave(claveEntrar) { claveEntrar = it }
        Button({
            if (apodoBien()) {
                val d = Sala.direccion(direccion)
                if (d == null) mal = R.string.sala_direccion_mala
                else { ajustes.salaDireccion = direccion.trim(); entrar(apodo, d.first, d.second, claveEntrar) }
            }
        }, Modifier.fillMaxWidth(), enabled = libre) { Text(stringResource(R.string.sala_entrar)) }

        HorizontalDivider(Modifier.padding(vertical = 8.dp))
        Text(stringResource(R.string.sala_crear_titulo), style = MaterialTheme.typography.titleMedium)
        Text(stringResource(R.string.sala_crear_detalle), color = MaterialTheme.colorScheme.onSurfaceVariant)
        val miSala = stringResource(R.string.sala_mia)
        OutlinedTextField(nombre, { nombre = it.take(50) }, Modifier.fillMaxWidth(), singleLine = true, label = { Text(stringResource(R.string.sala_nombre)) },
            placeholder = { Text(miSala) })
        Clave(claveCrear) { claveCrear = it }
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
            Text(stringResource(R.string.sala_plazas, plazas), Modifier.weight(1f))
            FilledTonalButton({ plazas-- }, enabled = plazas > 2) { Text("−") }
            FilledTonalButton({ plazas++ }, enabled = plazas < 16) { Text("+") }
        }
        OutlinedTextField(puerto, { puerto = it.filter(Char::isDigit).take(5) }, Modifier.fillMaxWidth(), singleLine = true,
            label = { Text(stringResource(R.string.sala_puerto)) }, keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number))
        FilledTonalButton({
            if (apodoBien()) {
                val p = puerto.toIntOrNull() ?: 0
                if (p !in 1024..65535) mal = R.string.sala_puerto_malo
                else { ajustes.salaNombre = nombre.trim(); crear(apodo, nombre.trim().ifEmpty { miSala }, p, claveCrear, plazas) }
            }
        }, Modifier.fillMaxWidth(), enabled = libre) { Text(stringResource(R.string.sala_crear)) }
        Spacer(Modifier.height(12.dp))
    }
}

@Composable
private fun Clave(valor: String, cambiar: (String) -> Unit) =
    OutlinedTextField(valor, cambiar, Modifier.fillMaxWidth(), singleLine = true, label = { Text(stringResource(R.string.sala_clave)) },
        visualTransformation = PasswordVisualTransformation(), keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password))
