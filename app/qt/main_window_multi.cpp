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
#include <QSysInfo>

#include <utility>

#include "archive.h"
#include "lan_dialog.h"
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

QString MainWindow::choose_ds_game(const QString& title) {
    QStringList exts;
    for (const auto& c : cores_)
        if (c.console == "DS") for (const auto& e : c.extensions) exts << "*." + QString::fromStdString(e);
    exts << Archive::patterns();
    return QFileDialog::getOpenFileName(this, title, games_folder(), QString(T("Juegos de DS (%1)")).arg(exts.join(' ')));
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
        game = choose_ds_game(T("Juego del otro jugador"));
        if (game.isEmpty()) return;
    } else {
        return;
    }
    QStringList args{"--jugador", QString::number(next), QDir::toNativeSeparators(game)};
    if (!QProcess::startDetached(QCoreApplication::applicationFilePath(), args, QCoreApplication::applicationDirPath()))
        QMessageBox::warning(this, T("Inalámbrico local"), T("No se pudo abrir la otra ventana."));
}

// ==================================================================== Con móviles u otros PC, por Wi-Fi

void MainWindow::open_lan() {
    static const QString kLastKey = "ds/cerca_direccion";
    LanDialog dialog(settings_.value(kLastKey).toString(), this);
    if (std::exchange(opts_.test_lan, QString()) == "buscar") QTimer::singleShot(2500, &dialog, [&dialog] {
        dialog.grab().save("ventana_cerca.png");
        dialog.test_join_first();
    });
    if (dialog.exec() != QDialog::Accepted) return;
    const bool ds_now = session_.active() && session_.core_name() == "melonDS" && !current_game_.isEmpty();
    const QString game = ds_now ? current_game_ : choose_ds_game(T("¿Con qué juego vas a jugar?"));
    if (game.isEmpty()) return;
    const QString me = QSysInfo::machineHostName();
    if (dialog.address().isEmpty()) {
        lan_request_ = "crear\t" + me + "\t" + display_title(game);
    } else {
        settings_.setValue(kLastKey, dialog.address());
        lan_request_ = "unirse\t" + dialog.address() + "\t" + me;
    }
    launch(game);
    lan_request_.clear(); // solo esta vez
}

void MainWindow::start_lan_watch() {
    lan_timer_.stop();
    lan_on_ = false;
    lan_players_.clear();
    const bool asked = !lan_request_.isEmpty() && session_.core_name() == "melonDS";
    const bool creating = lan_request_.startsWith("crear");
    lan_request_.clear();
    act_lan_leave_->setEnabled(false);
    if (!asked) return;
    if (!session_.lan_poll().starts_with("2")) {
        const QString why = creating ? T("No se pudo crear la partida: puede que ya haya otra abierta en este PC.")
                                     : T("Esa partida no contesta o ya está llena. Comprueba que los dos estáis en la misma red Wi-Fi.");
        std::fprintf(stderr, "Wi-Fi: %s\n", why.toUtf8().constData());
        if (opts_.frames <= 0) QMessageBox::warning(this, T("Jugar con un móvil u otro PC (DS)"), why);
        return;
    }
    lan_on_ = true;
    act_lan_leave_->setEnabled(true);
    rewind_.clear();
    if (creating) show_message(T("Partida creada. Cuando se unan los demás, entrad en el modo inalámbrico del juego."), 8000);
    lan_timer_.start(1000);
    poll_lan();
}

void MainWindow::poll_lan() {
    if (!lan_on_) return;
    QStringList lines = QString::fromStdString(session_.lan_poll()).split('\n', Qt::SkipEmptyParts);
    const QString state = lines.isEmpty() ? QString() : lines.takeFirst();
    if (state != "2") {
        lan_on_ = false;
        lan_timer_.stop();
        lan_players_.clear();
        act_lan_leave_->setEnabled(false);
        if (session_.active()) show_message(state == "4" ? T("Se perdió la conexión con la partida") : T("Has salido de la partida por Wi-Fi"), 5000);
        return;
    }
    QStringList now;
    for (const QString& l : lines) if (!l.startsWith('*')) now << l.mid(1);
    for (const QString& p : now) if (!lan_players_.contains(p)) {
        std::printf("Wi-Fi: entra %s\n", p.toUtf8().constData());
        show_message(QString(T("Conectado con %1. Entrad en el modo inalámbrico del juego.")).arg(p), 6000);
    }
    for (const QString& p : lan_players_) if (!now.contains(p)) show_message(QString(T("%1 se ha ido")).arg(p), 4000);
    lan_players_ = now;
}
