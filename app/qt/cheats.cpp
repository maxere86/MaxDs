#include "tr.h"
#include "cheats.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSplitter>
#include <QTextStream>
#include <QVBoxLayout>

// ==================================================================== Archivo

bool normalize_cheat_code(const QString& text, QString& out, QString& error) {
    static const QRegularExpression sep("[\\s+,;]+");
    static const QRegularExpression hex8("^[0-9A-Fa-f]{8}$");
    QStringList words = text.split(sep, Qt::SkipEmptyParts);
    if (words.isEmpty()) { error = T("El código está vacío."); return false; }
    for (const QString& w : words) {
        if (!hex8.match(w).hasMatch()) {
            error = QString(T("«%1» no es válido: cada parte debe tener 8 cifras hexadecimales (0-9, A-F).")).arg(w);
            return false;
        }
    }
    if (words.size() % 2 != 0) { error = T("Falta la segunda mitad de la última línea (van de dos en dos)."); return false; }
    QStringList lines;
    for (int i = 0; i < words.size(); i += 2) lines << words[i].toUpper() + ' ' + words[i + 1].toUpper();
    out = lines.join('\n');
    return true;
}

QList<CheatEntry> read_cheat_file(const QString& path) {
    QList<CheatEntry> result;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return result;
    static const QRegularExpression pair("^([0-9A-Fa-f]{8})\\s+([0-9A-Fa-f]{8})$");
    static const QRegularExpression melon_code("^CODE\\s+([01])\\s*(.*)$");
    QTextStream in(&f);
    CheatEntry* cur = nullptr;
    auto start = [&](const QString& name, bool enabled) {
        result.append({name.trimmed().isEmpty() ? QString(T("Truco %1")).arg(result.size() + 1) : name.trimmed(), enabled, {}});
        cur = &result.last();
    };
    while (!in.atEnd()) {
        QString line = in.readLine().trimmed();
        if (line.isEmpty()) continue;
        if (line.startsWith('[') && line.endsWith(']')) { start(line.mid(1, line.size() - 2), false); continue; }
        auto m = melon_code.match(line);                     // formato de melonDS (.mch)
        if (m.hasMatch()) { start(m.captured(2), m.captured(1) == "1"); continue; }
        if (line.startsWith("CAT ")) continue;
        if (line == "*citra_enabled" || line == "*activado") { if (cur) cur->enabled = true; continue; }
        if (line.startsWith('*')) continue;                  // comentarios
        auto p = pair.match(line);
        if (p.hasMatch()) {
            if (!cur) start({}, false);
            if (!cur->code.isEmpty()) cur->code += '\n';
            cur->code += p.captured(1).toUpper() + ' ' + p.captured(2).toUpper();
        }
    }
    result.erase(std::remove_if(result.begin(), result.end(), [](const CheatEntry& c) { return c.code.isEmpty(); }),
                 result.end());
    return result;
}

bool write_cheat_file(const QString& path, const QList<CheatEntry>& cheats) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    if (cheats.isEmpty()) { // nada que guardar: no dejar archivos vacíos
        QFile::remove(path);
        return true;
    }
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
    QTextStream out(&f);
    for (const CheatEntry& c : cheats) {
        out << '[' << c.name << "]\n";
        if (c.enabled) out << "*activado\n";
        out << c.code << "\n\n";
    }
    return f.commit();
}

// ==================================================================== Ventana

CheatsDialog::CheatsDialog(const QList<CheatEntry>& cheats, const QString& console, const QString& game,
                           QWidget* parent)
    : QDialog(parent), editor_(new CheatsEditor(cheats, console, true)) {
    setWindowTitle(T("Trucos - ") + game);
    resize(760, 460);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(T("Guardar"));
    connect(buttons, &QDialogButtonBox::accepted, this, &CheatsDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    editor_->layout()->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(editor_, 1);
    layout->addWidget(buttons);
}

void CheatsDialog::accept() {
    if (editor_->validate()) QDialog::accept();
}

CheatsEditor::CheatsEditor(const QList<CheatEntry>& cheats, const QString& console, bool start_new, QWidget* parent)
    : QWidget(parent), cheats_(cheats) {
    list_ = new QListWidget;
    list_->setMinimumWidth(240);
    auto* add = new QPushButton(T("Nuevo"));
    remove_ = new QPushButton(T("Borrar"));
    auto* import = new QPushButton(T("Importar…"));
    import->setToolTip(T("Leer trucos de un archivo de melonDS (.mch) o de Azahar/Citra (.txt)"));
    auto* left_buttons = new QHBoxLayout;
    left_buttons->addWidget(add);
    left_buttons->addWidget(remove_);
    left_buttons->addWidget(import);
    auto* left = new QVBoxLayout;
    left->setContentsMargins(0, 0, 0, 0);
    left->addWidget(list_, 1);
    left->addLayout(left_buttons);
    auto* left_w = new QWidget;
    left_w->setLayout(left);

    name_ = new QLineEdit;
    name_->setPlaceholderText(T("Nombre del truco"));
    code_ = new QPlainTextEdit;
    code_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    code_->setPlaceholderText(T("XXXXXXXX YYYYYYYY\nXXXXXXXX YYYYYYYY\n…"));
    auto* hint = new QLabel(console == "3DS"
        ? T("Códigos <b>Gateway</b> para 3DS. Pega cada línea como «XXXXXXXX YYYYYYYY».")
        : T("Códigos <b>Action Replay</b> para DS. Pega cada línea como «XXXXXXXX YYYYYYYY»."));
    hint->setWordWrap(true);
    status_ = new QLabel;
    status_->setStyleSheet("color: #ff8080;");
    status_->setWordWrap(true);
    auto* right = new QVBoxLayout;
    right->setContentsMargins(0, 0, 0, 0);
    right->addWidget(hint);
    right->addWidget(name_);
    right->addWidget(code_, 1);
    right->addWidget(status_);
    auto* right_w = new QWidget;
    right_w->setLayout(right);

    auto* split = new QSplitter;
    split->addWidget(left_w);
    split->addWidget(right_w);
    split->setStretchFactor(1, 1);

    auto* note = new QLabel(T("Marca la casilla para activar un truco. Algunos trucos pueden colgar el juego "
                            "o estropear la partida: guarda un estado antes de probarlos."));
    note->setWordWrap(true);
    note->setStyleSheet("color: palette(placeholder-text);");
    for (QPushButton* b : {add, remove_, import}) b->setAutoDefault(false); // Intro no debe pulsarlos

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(split, 1);
    layout->addWidget(note);

    connect(add, &QPushButton::clicked, this, &CheatsEditor::add_cheat);
    connect(remove_, &QPushButton::clicked, this, &CheatsEditor::remove_cheat);
    connect(import, &QPushButton::clicked, this, &CheatsEditor::import_file);
    connect(list_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (loading_) return;
        store_current();
        current_ = row;
        show_current();
    });
    connect(list_, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        if (loading_) return;
        int row = list_->row(item);
        if (row >= 0 && row < cheats_.size()) cheats_[row].enabled = item->checkState() == Qt::Checked;
    });
    connect(name_, &QLineEdit::textEdited, this, [this](const QString& text) {
        if (current_ >= 0 && current_ < cheats_.size()) {
            cheats_[current_].name = text;
            loading_ = true;
            list_->item(current_)->setText(text.isEmpty() ? T("(sin nombre)") : text);
            loading_ = false;
        }
    });

    rebuild_list(cheats_.isEmpty() ? -1 : 0);
    if (cheats_.isEmpty() && start_new) add_cheat();
}

void CheatsEditor::rebuild_list(int select) {
    loading_ = true;
    list_->clear();
    for (const CheatEntry& c : cheats_) {
        auto* item = new QListWidgetItem(c.name.isEmpty() ? T("(sin nombre)") : c.name, list_);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(c.enabled ? Qt::Checked : Qt::Unchecked);
    }
    current_ = select;
    list_->setCurrentRow(select);
    loading_ = false;
    show_current();
}

void CheatsEditor::show_current() {
    bool has = current_ >= 0 && current_ < cheats_.size();
    name_->setEnabled(has);
    code_->setEnabled(has);
    remove_->setEnabled(has);
    loading_ = true;
    name_->setText(has ? cheats_[current_].name : QString());
    code_->setPlainText(has ? cheats_[current_].code : QString());
    loading_ = false;
    status_->clear();
}

void CheatsEditor::store_current() {
    if (current_ < 0 || current_ >= cheats_.size()) return;
    cheats_[current_].name = name_->text().trimmed();
    cheats_[current_].code = code_->toPlainText().trimmed();
}

void CheatsEditor::add_cheat() {
    store_current();
    cheats_.append({QString(T("Truco %1")).arg(cheats_.size() + 1), true, {}});
    rebuild_list(int(cheats_.size()) - 1);
    name_->setFocus();
    name_->selectAll();
}

void CheatsEditor::remove_cheat() {
    if (current_ < 0 || current_ >= cheats_.size()) return;
    cheats_.removeAt(current_);
    rebuild_list(std::min(current_, int(cheats_.size()) - 1));
}

void CheatsEditor::import_file() {
    QString path = QFileDialog::getOpenFileName(this, T("Importar trucos"), {},
                                                T("Trucos (*.mch *.txt);;Todos los archivos (*)"));
    if (path.isEmpty()) return;
    QList<CheatEntry> imported = read_cheat_file(path);
    if (imported.isEmpty()) {
        QMessageBox::information(this, T("Importar trucos"), T("No se encontró ningún truco en ese archivo."));
        return;
    }
    store_current();
    // Quitar un truco nuevo que se quedó vacío
    if (cheats_.size() == 1 && cheats_[0].code.isEmpty()) cheats_.clear();
    int first = int(cheats_.size());
    cheats_.append(imported);
    rebuild_list(first);
    status_->setStyleSheet("color: palette(text);");
    status_->setText(QString(T("Se importaron %1 trucos. Marca los que quieras usar.")).arg(imported.size()));
}

bool CheatsEditor::validate() {
    store_current();
    for (int i = 0; i < cheats_.size(); ++i) {
        CheatEntry& c = cheats_[i];
        if (c.code.isEmpty() && (c.name.isEmpty() || c.name.startsWith(T("Truco %1").section(QChar(0x25), 0, 0)))) { // nuevo y sin rellenar
            cheats_.removeAt(i--);
            continue;
        }
        QString out, error;
        if (!normalize_cheat_code(c.code, out, error)) {
            rebuild_list(i);
            status_->setStyleSheet("color: #ff8080;");
            status_->setText(T("Este truco tiene un error: ") + error);
            code_->setFocus();
            return false;
        }
        c.code = out;
        if (c.name.isEmpty()) c.name = QString(T("Truco %1")).arg(i + 1);
    }
    rebuild_list(cheats_.isEmpty() ? -1 : 0);
    return true;
}
