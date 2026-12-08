#include "appearance.hpp"
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSlider>
#include <QVBoxLayout>
#include <cmath>

namespace {
QColor mix(const QColor &first, const QColor &second, double amount) {
    const auto blend = [amount](int x, int y) { return qRound(x * (1 - amount) + y * amount); };
    return QColor(blend(first.red(), second.red()), blend(first.green(), second.green()),
                  blend(first.blue(), second.blue()));
}
double toLinear(double channel) {
    return channel <= 0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4);
}
QString legibleOver(const QColor &color) {
    const double luminance = 0.2126 * toLinear(color.redF()) + 0.7152 * toLinear(color.greenF()) +
                             0.0722 * toLinear(color.blueF());
    return luminance > 0.179 ? "#000000" : "#ffffff";
}
QColor savedColor(const QSettings &settings, const QString &key, const QColor &fallback) {
    const auto value = parseAppearanceColor(settings.value(key).toString());
    return value.isValid() ? value : fallback;
}
}

QColor parseAppearanceColor(QString input) {
    static const QRegularExpression hex("^[0-9a-fA-F]{6}\\z");
    input = input.trimmed();
    if (input.startsWith('#')) input.remove(0, 1);
    return hex.match(input).hasMatch() ? QColor("#" + input) : QColor();
}

Appearance loadAppearance() {
    QSettings s;
    Appearance a;
    // Preserve existing colors when upgrading from the old theme presets.
    const auto old = s.value("appearance/theme").toString();
    if (old == "ice") a = {QColor("#0e151d"), QColor("#ebf7fc"), QColor("#8dd6fa"), 100};
    else if (old == "burgundy") a = {QColor("#1b1117"), QColor("#fff0f3"), QColor("#a73c62"), 100};
    else if (old == "mono") a = {QColor("#171717"), QColor("#f5f5f5"), QColor("#e1e1e1"), 100};
    a.background = savedColor(s, "appearance/background", a.background);
    a.text = savedColor(s, "appearance/text", a.text);
    a.accent = savedColor(s, "appearance/accent", a.accent);
    a.opacity = qBound(40, s.value("appearance/opacity", 100).toInt(), 100);
    return a;
}

void saveAppearance(const Appearance &a) {
    QSettings s;
    s.setValue("appearance/background", a.background.name());
    s.setValue("appearance/text", a.text.name());
    s.setValue("appearance/accent", a.accent.name());
    s.setValue("appearance/opacity", qBound(40, a.opacity, 100));
}

QString appearanceStyle(const Appearance &a) {
    const auto bg = a.background;
    const auto fg = a.text;
    const auto accent = a.accent;
    const auto stage = mix(bg, QColor("#000000"), 0.48);
    const auto surface = mix(bg, fg, 0.08);
    const auto line = mix(bg, fg, 0.22);
    const auto muted = mix(bg, fg, 0.75);
    const auto hover = legibleOver(accent) == "#000000" ? accent.darker(108).name()
                                                        : accent.lighter(112).name();
    return QString(R"(
        QMainWindow, QWidget { background:%1; color:%2; font-size:%3px; }
        QLabel#brand { font-size:%4px; font-weight:700; }
        QLabel#accountState, QLabel#mutedText { color:%5; }
        QLabel#panelHeading { font-size:%6px; font-weight:700; padding:3px 0; }
        QLabel#eyebrow { color:%5; font-size:%7px; font-weight:700; padding-top:9px; }
        QLabel#nowPlaying { font-size:%8px; font-weight:700; }
        QLabel#stageTitle { font-size:%9px; font-weight:700; }
        QWidget#playerEmpty, QStackedWidget#playerStage { background:%10; }
        QWidget#playerEmpty QLabel { background:transparent; }
        QSplitter::handle { background:%11; width:1px; }
        QPushButton#watchButton { background:%12; border-color:%12; color:%13; font-weight:700; }
        QPushButton#watchButton:hover { background:%14; }
        QLineEdit, QPlainTextEdit, QListWidget, QTreeWidget, QPushButton, QToolButton, QComboBox, QSpinBox {
            background:%15; border:1px solid %11; border-radius:5px; padding:%16px;
        }
        QPushButton:hover { border-color:%12; }
        QPushButton:checked, QListWidget::item:selected, QTreeWidget::item:selected { background:%12; color:%13; }
        QPushButton:disabled { color:%5; }
        QLineEdit:focus, QPushButton:focus, QComboBox:focus, QSpinBox:focus { border-color:%12; }
        QListWidget::item { padding:%16px 4px; }
        QTreeWidget#discoveryResults { alternate-background-color:%1; }
        QTreeWidget#discoveryResults::item { padding:%16px 4px; }
        QHeaderView::section { background:%15; color:%2; border:0; border-bottom:1px solid %11; padding:%16px; }

        QCheckBox { spacing:7px; }
    )").arg(bg.name(), fg.name(), "13", "24", muted.name(), "16", "10", "22", "19",
             stage.name(), line.name(), accent.name(), legibleOver(accent), hover,
             surface.name(), "6");
}

void applyAppearance(QWidget *window, const Appearance &a) {
    window->setStyleSheet(appearanceStyle(a));
    window->setWindowOpacity(qBound(40, a.opacity, 100) / 100.0);
}

void openAppearance(QWidget *window) {
    const Appearance original = loadAppearance();
    Appearance draft = original;
    QDialog dialog(window);
    dialog.setWindowTitle("Appearance");
    dialog.setMinimumWidth(355);
    auto *column = new QVBoxLayout(&dialog);
    auto *form = new QFormLayout;
    column->addLayout(form);
    const auto addColor = [form](const QString &label, const QColor &color) {
        auto *field = new QLineEdit(color.name());
        field->setMaxLength(7);
        field->setPlaceholderText("#RRGGBB");
        form->addRow(label, field);
        return field;
    };
    auto *background = addColor("&Background", draft.background);
    auto *text = addColor("&Text", draft.text);
    auto *accent = addColor("&Accent", draft.accent);
    auto *opacity = new QSlider(Qt::Horizontal);
    opacity->setRange(40, 100);
    opacity->setValue(draft.opacity);
    opacity->setAccessibleName("Window opacity");
    auto *opacityLabel = new QLabel;
    auto *opacityRow = new QHBoxLayout;
    opacityRow->addWidget(opacity, 1);
    opacityRow->addWidget(opacityLabel);
    form->addRow("&Window opacity", opacityRow);

    auto *guide = new QLabel("Use six-digit hex colors, like #8DD6FA. Opacity applies to the whole window.");
    guide->setWordWrap(true);
    column->addWidget(guide);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel |
                                         QDialogButtonBox::RestoreDefaults);
    column->addWidget(buttons);
    const auto preview = [&] {
        const auto bg = parseAppearanceColor(background->text());
        const auto fg = parseAppearanceColor(text->text());
        const auto hi = parseAppearanceColor(accent->text());
        const bool valid = bg.isValid() && fg.isValid() && hi.isValid();
        buttons->button(QDialogButtonBox::Save)->setEnabled(valid);
        guide->setText(valid ? "Use six-digit hex colors, like #8DD6FA. Opacity applies to the whole window."
                             : "Enter a six-digit hex color in every field.");
        opacityLabel->setText(QString::number(opacity->value()) + "%");
        if (bg.isValid()) draft.background = bg;
        if (fg.isValid()) draft.text = fg;
        if (hi.isValid()) draft.accent = hi;
        draft.opacity = opacity->value();
        applyAppearance(window, draft);
    };
    for (auto *field : {background, text, accent})
        QObject::connect(field, &QLineEdit::textChanged, &dialog, preview);
    QObject::connect(opacity, &QSlider::valueChanged, &dialog, preview);
    QObject::connect(buttons->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, &dialog, [&] {
        const Appearance defaults;
        background->setText(defaults.background.name());
        text->setText(defaults.text.name());
        accent->setText(defaults.accent.name());
        opacity->setValue(defaults.opacity);
        preview();
    });
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    preview();
    if (dialog.exec() == QDialog::Accepted) saveAppearance(draft);
    else applyAppearance(window, original);
}
