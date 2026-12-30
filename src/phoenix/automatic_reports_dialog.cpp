// SPDX-FileCopyrightText: Copyright 2026 PhoenixEmu Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QCheckBox>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include "frontend_common/automatic_report.h"
#include "frontend_common/bug_report_upload.h"
#include "phoenix/automatic_reports_dialog.h"
#include "phoenix/bug_report_privacy.h"
#include "phoenix/sent_reports.h"
#include "qt_common/config/uisettings.h"

namespace {

QString Text(const nlohmann::json& object, const char* key) {
    return QString::fromStdString(object.value(key, std::string{}));
}

QString Joined(QStringList parts, const QString& separator) {
    parts.removeAll(QString{});
    return parts.join(separator);
}

QLabel* MakeText(const QString& text, bool wrap = true) {
    auto* const label = new QLabel(text);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(wrap);
    return label;
}

} // namespace

AutomaticReportsQuestion::AutomaticReportsQuestion(QWidget* window) : QDialog(window) {
    setObjectName(QStringLiteral("AutomaticReportsQuestion"));
    setWindowTitle(tr("Help fix PhoenixEmu automatically?"));
    setWindowModality(Qt::WindowModal);
    resize(540, 360);

    auto* const root = new QVBoxLayout(this);
    root->setContentsMargins(24, 22, 24, 22);
    root->setSpacing(12);

    auto* const heading = new QLabel(tr("Help fix PhoenixEmu automatically?"));
    QFont heading_font = heading->font();
    heading_font.setPointSizeF(heading_font.pointSizeF() * 1.5);
    heading_font.setBold(true);
    heading->setFont(heading_font);
    root->addWidget(heading);

    auto* const body = MakeText(
        tr("PhoenixEmu is still improving fast, and every game breaks in its own way. When "
           "something goes wrong, such as a game that crashes or won't start, PhoenixEmu can send "
           "us a small anonymized report. Reports show us what to fix first and help our tools "
           "start on a fix sooner."));
    root->addWidget(body);

    auto* const facts = MakeText(
        tr("What's sent:\n"
           "\u2022 what went wrong and where in PhoenixEmu's code\n"
           "\u2022 the game and version\n"
           "\u2022 the PhoenixEmu settings that affect games, if you changed them\n"
           "\u2022 your processor, memory size, graphics card, driver and system type\n"
           "\u2022 how much PC and graphics memory was used and left, and how much more was "
           "refused\n"
           "\u2022 if graphics can't start: the error's name and the number of graphics cards\n\n"
           "Never included: your name, PC user name, file paths, screenshots, save files or "
           "accounts. We don't store your IP address."));
    root->addWidget(facts);
    root->addStretch();

    auto* const note = new QLabel(
        tr("You can change this or see sent reports any time in Settings \u2192 Debug \u2192 Bug "
           "Reports. <a href=\"privacy\">Privacy</a>"));
    note->setWordWrap(true);
    note->setTextFormat(Qt::RichText);
    note->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    connect(note, &QLabel::linkActivated, this, [this] { BugReportPrivacyDialog::Open(this); });
    root->addWidget(note);

    auto* const answers = new QHBoxLayout;
    auto* const turn_on = new QPushButton(tr("Turn on (recommended)"));
    auto* const not_now = new QPushButton(tr("Not now"));
    for (QPushButton* const button : {turn_on, not_now}) {
        button->setAutoDefault(false);
        button->setDefault(false);
        button->setFocusPolicy(Qt::NoFocus);
    }
    answers->addWidget(turn_on);
    answers->addWidget(not_now);
    answers->addStretch();
    root->addLayout(answers);

    connect(turn_on, &QPushButton::clicked, this, [this] { done(Accepted); });
    connect(not_now, &QPushButton::clicked, this, [this] { done(Rejected); });

    setFocusPolicy(Qt::StrongFocus);
    setFocus();
}

bool AutomaticReportsQuestion::Ask(QWidget* window) {
    AutomaticReportsQuestion question(window);
    return question.exec() == Accepted;
}

AutomaticReportView::AutomaticReportView(const nlohmann::json& report, const QString& title,
                                         const QString& id, QWidget* parent)
    : QDialog(parent) {
    setObjectName(QStringLiteral("AutomaticReportView"));
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowModality(Qt::WindowModal);
    setWindowTitle(id.isEmpty() ? tr("Automatic report") : tr("Report %1").arg(id));
    resize(560, 420);

    auto* const root = new QVBoxLayout(this);
    root->setContentsMargins(20, 18, 20, 18);
    root->setSpacing(12);

    auto* const rows = new QGridLayout;
    rows->setHorizontalSpacing(18);
    rows->setVerticalSpacing(8);
    rows->setColumnStretch(1, 1);
    const auto add = [&](const QString& name, const QString& value) {
        if (value.isEmpty()) {
            return;
        }
        const int row = rows->rowCount();
        rows->addWidget(MakeText(name, false), row, 0, Qt::AlignTop);
        rows->addWidget(MakeText(value), row, 1, Qt::AlignTop);
    };
    const auto none = nlohmann::json::object();
    const auto part = [&](const char* key) -> const nlohmann::json& {
        const auto found = report.find(key);
        return found != report.end() && found->is_object() ? *found : none;
    };
    const auto& failure = part("failure");
    const QString kind = Text(report, "kind");
    const QString code = Text(failure, "code");
    const QString thread = Text(failure, "thread");
    QString problem = kind == QStringLiteral("device_lost")
                          ? tr("The graphics driver stopped working")
                      : kind == QStringLiteral("out_of_memory")
                          ? tr("The graphics driver ran out of memory")
                      : kind == QStringLiteral("launch_failed")
                          ? tr("The game didn't start (%1)").arg(code)
                          : tr("Crash %1").arg(code);
    if (!thread.isEmpty()) {
        problem = tr("%1 on thread %2", "%1 is a problem such as a crash").arg(problem, thread);
    }
    add(tr("Problem"), problem);
    const auto frames = failure.value("frames", nlohmann::json::array());
    QString where = Text(failure, "where");
    if (!frames.empty()) {
        const auto& top = frames.front();
        where = Joined({where, QStringLiteral("%1+%2").arg(Text(top, "module"), Text(top, "offset"))},
                       QStringLiteral(", "));
        if (frames.size() > 1) {
            where = tr("%1 and %n more", "%1 is a place in PhoenixEmu's code",
                       static_cast<int>(frames.size() - 1))
                        .arg(where);
        }
    }
    add(tr("Where"), where);
    const auto& game = part("game");
    if (!game.empty()) {
        add(tr("Game"), Joined({title.isEmpty() ? Text(game, "program_id") : title,
                                Text(game, "version")},
                               QStringLiteral(" ")));
    }
    add(QStringLiteral("PhoenixEmu"),
        tr("%1, changed settings: %2", "%1 is a build, %2 a number")
            .arg(Text(part("build"), "tag"))
            .arg(part("settings").size()));
    const auto& hardware = part("hardware");
    const QString driver = Text(hardware, "gpu_driver");
    add(tr("Graphics"), Joined({Text(hardware, "gpu"),
                                driver.isEmpty() ? QString{} : tr("driver %1").arg(driver)},
                               QStringLiteral(", ")));
    add(tr("System"), Joined({Text(part("platform"), "os_version"), Text(hardware, "cpu"),
                              tr("%1 GB of memory").arg(hardware.value("memory_gib", 0))},
                             QStringLiteral(", ")));
    root->addLayout(rows);

    auto* const all = new QPlainTextEdit(QString::fromStdString(report.dump(2)));
    all->setReadOnly(true);
    all->setLineWrapMode(QPlainTextEdit::NoWrap);
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    all->setFont(mono);
    all->setFixedHeight(200);
    all->hide();
    root->addWidget(all, 1);
    status = MakeText({});
    status->hide();
    root->addWidget(status);

    auto* const actions = new QHBoxLayout;
    remove = new QPushButton(id.isEmpty() ? tr("Don't send") : tr("Delete report"));
    auto* const details = new QPushButton(tr("Show everything"));
    auto* const close = new QPushButton(tr("Close"));
    actions->addWidget(remove);
    actions->addWidget(details);
    actions->addStretch();
    actions->addWidget(close);
    root->addLayout(actions);

    connect(remove, &QPushButton::clicked, this, [this] {
        remove->setEnabled(false);
        emit DeleteRequested();
    });
    connect(details, &QPushButton::clicked, this, [this, all, details] {
        all->setVisible(all->isHidden());
        details->setText(all->isHidden() ? tr("Show everything") : tr("Show less"));
        adjustSize();
    });
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
}

void AutomaticReportView::SetDeleted(bool deleted) {
    status->setText(deleted ? tr("Deleted from this PC and from the report server.")
                            : tr("The report could not be deleted from the server. Try again "
                                 "later."));
    status->show();
    remove->setVisible(!deleted);
    remove->setEnabled(!deleted);
    adjustSize();
    if (deleted) {
        emit Deleted();
    }
}

AutomaticReportsWidget::AutomaticReportsWidget(QWidget* parent) : QWidget(parent) {
    auto* const root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(10);

    enabled = new QCheckBox(tr("Send automatic reports when PhoenixEmu crashes or a game won't "
                               "start"));
    root->addWidget(enabled);

    note = MakeText({});
    root->addWidget(note);

    auto* const about = MakeText(
        tr("Automatic reports are small and anonymized. They hold what went wrong, the game and "
           "version, the PhoenixEmu settings that affect games, and your PC's hardware and "
           "system. They never hold your name, file paths, screenshots, logs, save files or "
           "accounts. A card gives you 8 seconds to stop each one."));
    root->addWidget(about);

    auto* const row = new QHBoxLayout;
    privacy = new QPushButton(tr("Privacy..."));
    sent = new QPushButton(tr("Sent reports..."));
    row->addWidget(privacy);
    row->addWidget(sent);
    row->addStretch();
    root->addLayout(row);
    root->addStretch();

    connect(privacy, &QPushButton::clicked, this, [this] { BugReportPrivacyDialog::Open(this); });
    connect(sent, &QPushButton::clicked, this, &AutomaticReportsWidget::OpenSentReports);

    SetConfiguration();
}

AutomaticReportsWidget::~AutomaticReportsWidget() = default;

void AutomaticReportsWidget::SetConfiguration() {
    const bool can_report = BugReports::CanReportAutomatically();
    enabled->setChecked(can_report && UISettings::values.automatic_reports.GetValue());
    enabled->setEnabled(can_report);
    if (BugReports::BuiltInServer().empty()) {
        note->setText(tr("This build has no report server, so reports are only saved on this PC."));
    } else if (!can_report) {
        note->setText(tr("Automatic reports are only sent by published builds. This build can "
                         "still save manual reports."));
    } else {
        note->setText({});
    }
    note->setVisible(!note->text().isEmpty());
}

bool AutomaticReportsWidget::AutomaticReportsEnabled() const {
    return enabled->isEnabled() && enabled->isChecked();
}

void AutomaticReportsWidget::OpenSentReports() {
    if (!news) {
        const BugReports::Player player{
            .nightly = BugReports::Channel() == "nightly",
            .running = BugReports::RunningBuild(),
        };
        news = std::make_unique<ReportNews>(BugReports::BuiltInServer(),
                                            BugReports::DefaultQueueDirectory(), player, this);
    }
    auto* const dialog = new SentReportsDialog(*news, this);
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}
