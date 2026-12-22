// Multijugador local de DS: cada jugador es otra ventana (otro proceso) de larpDs+ con su propia
// consola y su propia partida. Las consolas se conectan solas por el "inalámbrico" que simula
// el núcleo de DS (cores/melonds_libretro/local_mp.cpp).
//
// Cada ventana reserva su número de jugador con un mutex con nombre de Windows; si se abre
// larpDs+ dos veces sin más, la segunda ventana pasa a ser el jugador 2 (así nunca escriben las
// dos en la misma partida).
#include "main_window.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>

#include "archive.h"
#include "tr.h"

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

constexpr int kMaxPlayers = 4;

#ifdef _WIN32
std::wstring mutex_name(int player) { return L"Local\\MaxDs_jugador_" + std::to_wstring(player); }

bool player_in_use(int player) {
    HANDLE h = OpenMutexW(SYNCHRONIZE, FALSE, mutex_name(player).c_str());
    if (!h) return false;
    CloseHandle(h);
    return true;
}
#endif

} // namespace

QString MainWindow::player_prefix() const {
    return opts_.player > 1 ? QString(T("Jugador %1 · ")).arg(opts_.player) : QString();
}

void MainWindow::claim_player_number() {
#ifdef _WIN32
    for (int p = opts_.player; p <= kMaxPlayers; ++p) {
        HANDLE h = CreateMutexW(nullptr, FALSE, mutex_name(p).c_str());
        if (h && GetLastError() != ERROR_ALREADY_EXISTS) {
            player_mutex_ = h; // se suelta solo al cerrar el programa
            opts_.player = p;
            return;
        }
        if (h) CloseHandle(h);
    }
    // Más de 4 ventanas: esta se queda sin inalámbrico propio (usa el número pedido).
#endif
}

void MainWindow::open_player_window() {
    int next = 0;
#ifdef _WIN32
    for (int p = 1; p <= kMaxPlayers && !next; ++p)
        if (p != opts_.player && !player_in_use(p)) next = p;
#endif
    if (!next) {
        QMessageBox::information(this, T("Inalámbrico local"), T("Ya hay 4 jugadores abiertos."));
        return;
    }

    bool ds_now = session_.active() && session_.core_name() == "melonDS" && !current_game_.isEmpty();
    QMessageBox box(this);
    box.setWindowTitle(T("Inalámbrico local"));
    box.setIcon(QMessageBox::Information);
    box.setText(QString(T("Se abrirá otra ventana de larpDs+ como <b>jugador %1</b>.")).arg(next));
    box.setInformativeText(QString(T(
        "Las dos consolas se conectan como si estuvieran una al lado de la otra: en cada juego entra en "
        "el modo inalámbrico o de juego local (por ejemplo, el Salón Unión del Centro Pokémon).\n\n"
        "Cada jugador usa su propia partida: la del jugador %1 se guarda como «… (jugador %1).sav». "
        "Puedes copiar ahí otra partida con Archivo → Partida guardada → Importar partida.")).arg(next));
    QPushButton* same = ds_now ? box.addButton(T("Mismo juego"), QMessageBox::AcceptRole) : nullptr;
    QPushButton* other = box.addButton(T("Elegir juego…"), QMessageBox::ActionRole);
    box.addButton(T("Cancelar"), QMessageBox::RejectRole);
    box.exec();

    QString game;
    if (same && box.clickedButton() == same) {
        game = current_game_;
    } else if (box.clickedButton() == other) {
        QStringList exts;
        for (const auto& c : cores_)
            if (c.console == "DS") for (const auto& e : c.extensions) exts << "*." + QString::fromStdString(e);
        exts << Archive::patterns();
        game = QFileDialog::getOpenFileName(this, T("Juego del otro jugador"), games_folder(),
                                            QString(T("Juegos de DS (%1)")).arg(exts.join(' ')));
        if (game.isEmpty()) return;
    } else {
        return;
    }
    QStringList args{"--jugador", QString::number(next), QDir::toNativeSeparators(game)};
    if (!QProcess::startDetached(QCoreApplication::applicationFilePath(), args, QCoreApplication::applicationDirPath()))
        QMessageBox::warning(this, T("Inalámbrico local"), T("No se pudo abrir la otra ventana."));
}
