// SPDX-FileCopyrightText: Copyright 2026 PhoenixEmu Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <chrono>

#include <QDateTime>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QStringList>
#include <QTimeZone>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include "phoenix/sent_reports.h"

using BugReports::Build;
using BugReports::SentReport;
using Kind = BugReports::News::Kind;

namespace {

QString Quote(const QString& text) {
    return QStringLiteral("\u201c%1\u201d").arg(text);
}

QDateTime Local(std::chrono::system_clock::time_point time) {
    return QDateTime::fromSecsSinceEpoch(std::chrono::system_clock::to_time_t(time));
}

QDate DayOf(const Build& build) {
    return QDateTime::fromSecsSinceEpoch(build.date, QTimeZone::UTC).date();
}

QString Day(const QDate& date) {
    return QLocale().toString(date, QStringLiteral("d MMM"));
}

QString Clock(const QDateTime& time) {
    return QLocale().toString(time.time(), QLocale::ShortFormat);
}

bool SameDay(const Build& a, const Build& b) {
    return a.IsNightly() && b.IsNightly() && a.tag != b.tag && a.date != 0 && b.date != 0 &&
           DayOf(a) == DayOf(b);
}

std::string AutomaticKind(const SentReport& report) {
    return report.automatic.is_object() ? report.automatic.value("kind", "") : std::string{};
}

QString Written(const SentReport& report) {
    return QString::fromStdString(report.description).simplified();
}

} // namespace

ReportNews::ReportNews(const std::string& server_, const std::filesystem::path& directory_,
                       const BugReports::Player& player, QObject* parent)
    : QObject(parent), server{server_}, directory{directory_},
      reports{BugReports::SentReports(directory_)},
      watch{{.server = server_, .directory = directory_, .player = player}, [this] {
                QMetaObject::invokeMethod(this, &ReportNews::Reload, Qt::QueuedConnection);
            }} {}

ReportNews::~ReportNews() = default;

const SentReport* ReportNews::Find(const QString& id) const {
    const auto found = std::ranges::find(reports, id.toStdString(), &SentReport::id);
    return found == reports.end() ? nullptr : &*found;
}

bool ReportNews::HasUnseen() const {
    return std::ranges::any_of(reports, &SentReport::unseen);
}

void ReportNews::Reload() {
    reports = BugReports::SentReports(directory);
    emit Changed();
}

void ReportNews::SetNightly(bool nightly) {
    if (watch.GetPlayer().nightly != nightly) {
        watch.SetNightly(nightly);
        emit Changed();
    }
}

void ReportNews::AskNow() {
    watch.AskNow();
    emit Changed();
}

void ReportNews::MarkSeen() {
    if (HasUnseen()) {
        BugReports::MarkSeen(directory);
        Reload();
    }
}

void ReportNews::StillHappens(const QString& id) {
    watch.StillHappens(id.toStdString());
    Reload();
}

void ReportNews::Delete(QWidget* over, const QString& id,
                        std::chrono::system_clock::time_point sent) {
    const QPointer<QWidget> window{over};
    const auto answer = QMessageBox::question(
        over, tr("Delete this report?"),
        tr("It goes away on this PC and on our server. You won't see what happens to the problem "
           "anymore."),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer == QMessageBox::Yes) {
        Remove(window, id, sent);
    }
}

void ReportNews::Remove(QWidget* over, const QString& id,
                        std::chrono::system_clock::time_point sent) {
    auto* const watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcher<bool>::finished, this,
            [this, watcher, id, sent, window = QPointer<QWidget>{over}] {
                watcher->deleteLater();
                if (watcher->result()) {
                    Reload();
                    return;
                }
                if (!window || !window->isVisible()) {
                    return;
                }
                const auto answer = QMessageBox::question(
                    window, tr("Not deleted yet"),
                    tr("We can't reach the report server, so the report is still there. Try again "
                       "when you're online."),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
                if (answer == QMessageBox::Yes) {
                    Remove(window, id, sent);
                }
            });
    watcher->setFuture(QtConcurrent::run(BugReports::DeleteSentReport, server, directory,
                                         id.toStdString(), sent));
}

void ReportNews::Forget(const QString& id) {
    BugReports::ForgetSentReport(directory, id.toStdString());
    Reload();
}

std::vector<SentReport> ReportNews::Fixed() const {
    return BugReports::FixedReports(directory, Player());
}

void ReportNews::CloseFixed() {
    BugReports::CloseFixed(directory, Player());
    Reload();
}

namespace ReportText {

QString BuildName(const Build& build, bool with_time) {
    if (const u64 number = build.Number()) {
        return ReportNews::tr("build %1").arg(number);
    }
    if (build.date == 0) {
        return ReportNews::tr("nightly %1")
            .arg(QString::fromStdString(build.tag).section(QLatin1Char('-'), 1));
    }
    const QString day = Day(DayOf(build));
    return with_time
               ? ReportNews::tr("nightly %1, %2 UTC")
                     .arg(day, Clock(QDateTime::fromSecsSinceEpoch(build.date, QTimeZone::UTC)))
               : ReportNews::tr("nightly %1").arg(day);
}

Status StatusOf(const SentReport& report, const BugReports::Player& player, bool offline) {
    const auto tr = [](const char* text) { return ReportNews::tr(text); };
    const BugReports::News news = report.Tell(player);
    const bool same_day = SameDay(news.build, player.running);
    const QString build = news.build.tag.empty() ? QString{} : BuildName(news.build, same_day);
    switch (news.kind) {
    case Kind::Sent:
        return {tr("Sent"), tr("No news yet")};
    case Kind::Received:
        return {tr("Received"), tr("Nobody has looked at it yet")};
    case Kind::InProgress:
        return {tr("In progress"), tr("Someone is working on it")};
    case Kind::FixComing:
        return {player.nightly ? tr("Should be fixed in the next nightly")
                               : tr("Should be fixed in the next release"),
                tr("Not out yet")};
    case Kind::FixOut:
        return {tr("Should be fixed in %1").arg(build),
                player.running.tag.empty() ? tr("You have a test build")
                                           : tr("You have %1").arg(BuildName(player.running, same_day))};
    case Kind::FixInstalled:
        return {tr("Should be fixed in your version"),
                tr("The fix came with %1").arg(BuildName(news.build))};
    case Kind::StillHappens:
        return {tr("You said it still happens"),
                report.still_happens_told ? tr("In %1. We can see that now").arg(build)
                : offline                 ? tr("PhoenixEmu tells us when you're back online")
                                          : tr("PhoenixEmu is telling us now")};
    case Kind::NotFixed:
        return {tr("Not fixed yet"),
                build.isEmpty() ? tr("It came back in a newer version")
                                : tr("It came back in %1").arg(build)};
    case Kind::Answered:
        return {tr("Answered"), QString::fromStdString(news.answer).simplified()};
    case Kind::Closed:
        return {tr("Closed"), tr("We looked at it and don't plan a change")};
    case Kind::Expired:
        return {tr("No longer on our server"), tr("We delete every report after 90 days")};
    case Kind::Deleted:
        return {tr("No longer on our server"), tr("It was deleted there")};
    }
    return {};
}

QString Game(const SentReport& report) {
    return report.game.empty() ? QStringLiteral("PhoenixEmu") : QString::fromStdString(report.game);
}

QString What(const SentReport& report) {
    if (report.automatic.is_null()) {
        const QString text = Written(report);
        return text.isEmpty() ? ReportNews::tr("You reported a bug") : Quote(text);
    }
    const std::string kind = AutomaticKind(report);
    return kind == "launch_failed"   ? ReportNews::tr("Didn't start")
           : kind == "device_lost"   ? ReportNews::tr("Graphics driver stopped")
           : kind == "out_of_memory" ? ReportNews::tr("Out of graphics memory")
                                     : ReportNews::tr("Crashed");
}

QString Line(const SentReport& report) {
    const QString day = Day(Local(report.sent).date());
    if (report.automatic.is_null()) {
        return ReportNews::tr("%1, %2, %3", "a game, what the player wrote, a day")
            .arg(Game(report), What(report), day);
    }
    return AutomaticKind(report) == "launch_failed"
               ? ReportNews::tr("%1 didn't start, %2", "a game, a day").arg(Game(report), day)
               : ReportNews::tr("%1 crashed, %2", "a game, a day").arg(Game(report), day);
}

QString FixedTitle(const std::vector<SentReport>& reports) {
    return reports.size() == 1 ? ReportNews::tr("Should be fixed now")
                               : ReportNews::tr("%1 problems should be fixed now")
                                     .arg(static_cast<qulonglong>(reports.size()));
}

QString FixedText(const std::vector<SentReport>& reports) {
    if (reports.size() != 1) {
        return ReportNews::tr("You reported these. This version should fix them.");
    }
    const SentReport& report = reports.front();
    if (report.automatic.is_null()) {
        const QString text = Written(report);
        return text.isEmpty() || text.size() > 80
                   ? ReportNews::tr("The problem you reported in %1 should be fixed in this "
                                    "version.")
                         .arg(Game(report))
                   : ReportNews::tr("You reported %1 in %2. That should be fixed in this version.",
                                    "what the player wrote, a game")
                         .arg(Quote(text), Game(report));
    }
    return AutomaticKind(report) == "launch_failed"
               ? ReportNews::tr("%1 didn't start for you. That should be fixed in this version.")
                     .arg(Game(report))
               : ReportNews::tr("The crash you reported in %1 should be fixed in this version.")
                     .arg(Game(report));
}

QString HelpMore(const ReportNews&) {
    return ReportNews::tr("To help more, use Report a Bug under Help when you see it.");
}

} // namespace ReportText

SentReportsDialog::SentReportsDialog(ReportNews& news_, QWidget* parent)
    : QDialog(parent), news{news_} {
    setObjectName(QStringLiteral("SentReportsDialog"));
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowModality(Qt::WindowModal);
    setWindowTitle(tr("Sent reports"));
    resize(760, 580);

    auto* const root = new QVBoxLayout(this);
    root->setContentsMargins(20, 18, 20, 18);
    root->setSpacing(10);

    auto* const heading = new QLabel(tr("Sent reports"));
    QFont heading_font = heading->font();
    heading_font.setPointSizeF(heading_font.pointSizeF() * 1.4);
    heading_font.setBold(true);
    heading->setFont(heading_font);
    root->addWidget(heading);

    auto* const intro = new QLabel(
        tr("What happened to each report sent from this PC. PhoenixEmu keeps the last 50."));
    intro->setWordWrap(true);
    root->addWidget(intro);

    status = new QLabel;
    status->setWordWrap(true);
    root->addWidget(status);

    list = new QListWidget;
    list->setAlternatingRowColors(true);
    root->addWidget(list, 1);

    details = new QPlainTextEdit;
    details->setReadOnly(true);
    details->setMaximumHeight(190);
    root->addWidget(details);

    auto* const row = new QHBoxLayout;
    check_now = new QPushButton(tr("Check now"));
    still_happens = new QPushButton(tr("Still happens"));
    remove = new QPushButton(tr("Delete report"));
    auto* const close = new QPushButton(tr("Close"));
    row->addWidget(check_now);
    row->addWidget(still_happens);
    row->addWidget(remove);
    row->addStretch();
    row->addWidget(close);
    root->addLayout(row);

    connect(check_now, &QPushButton::clicked, this, [this] {
        news.AskNow();
        status->setText(tr("Checking with the server..."));
        Refresh();
    });
    connect(still_happens, &QPushButton::clicked, this, [this] {
        if (const auto* const report = Selected(); report && !report->id.empty()) {
            news.StillHappens(QString::fromStdString(report->id));
            status->setText(tr("PhoenixEmu is telling the server now."));
            Refresh();
        }
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        if (const auto* const report = Selected()) {
            news.Delete(this, QString::fromStdString(report->id), report->sent);
        }
    });
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    connect(list, &QListWidget::currentRowChanged, this, [this] { UpdateDetails(); });
    connect(&news, &ReportNews::Changed, this, &SentReportsDialog::Refresh);

    news.MarkSeen();
    news.AskNow();
    Refresh();
}

const SentReport* SentReportsDialog::Selected() const {
    const auto* const item = list->currentItem();
    if (!item) {
        return nullptr;
    }
    return news.Find(item->data(Qt::UserRole).toString());
}

void SentReportsDialog::Refresh() {
    const QString keep = list->currentItem() ? list->currentItem()->data(Qt::UserRole).toString()
                                             : QString{};
    list->blockSignals(true);
    list->clear();
    const auto& reports = news.Reports();
    for (const SentReport& report : reports) {
        const auto status_text = ReportText::StatusOf(report, news.Player(), news.State().offline);
        auto* const item = new QListWidgetItem(
            QStringLiteral("%1 \u2014 %2").arg(ReportText::Line(report), status_text.title));
        item->setData(Qt::UserRole, QString::fromStdString(report.id));
        item->setToolTip(status_text.detail);
        if (report.unseen) {
            QFont font = item->font();
            font.setBold(true);
            item->setFont(font);
        }
        list->addItem(item);
    }
    if (!keep.isEmpty()) {
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->data(Qt::UserRole).toString() == keep) {
                list->setCurrentRow(i);
                break;
            }
        }
    }
    if (list->currentRow() < 0 && list->count() > 0) {
        list->setCurrentRow(0);
    }
    list->blockSignals(false);

    const auto state = news.State();
    if (state.asking) {
        status->setText(tr("Checking with the server..."));
    } else if (state.offline) {
        status->setText(tr("Can't reach the report server right now."));
    } else if (reports.empty()) {
        status->setText(tr("No reports have been sent from this PC yet."));
    } else {
        status->setText({});
    }
    UpdateDetails();
}

void SentReportsDialog::UpdateDetails() {
    const auto* const report = Selected();
    const bool webhook = BugReports::IsDiscordWebhook(news.Server());
    check_now->setEnabled(!news.Server().empty() && !webhook);
    still_happens->setEnabled(report && !report->id.empty() && !webhook &&
                              report->CanStillHappen(news.Player()));
    remove->setEnabled(report != nullptr);
    if (!report) {
        details->setPlainText({});
        return;
    }
    const auto report_status = ReportText::StatusOf(*report, news.Player(), news.State().offline);
    QStringList lines;
    lines << tr("Game: %1").arg(ReportText::Game(*report));
    lines << tr("What: %1").arg(ReportText::What(*report));
    lines << tr("Sent: %1").arg(QLocale().toString(Local(report->sent), QLocale::ShortFormat));
    if (!report->build.tag.empty()) {
        lines << tr("Build: %1").arg(ReportText::BuildName(report->build));
    }
    lines << (report->id.empty() ? tr("Report ID: none (sent through a webhook)")
                                 : tr("Report ID: %1").arg(QString::fromStdString(report->id)));
    lines << tr("Status: %1").arg(report_status.title);
    if (!report_status.detail.isEmpty()) {
        lines << tr("  %1").arg(report_status.detail);
    }
    if (report->outcome && !report->outcome->answer.empty()) {
        lines << tr("Answer from the maintainers: %1")
                     .arg(QString::fromStdString(report->outcome->answer));
    }
    if (!report->description.empty()) {
        lines << tr("You wrote: %1").arg(QString::fromStdString(report->description));
    }
    if (report->automatic.is_object()) {
        lines << tr("Automatic report:") << QString::fromStdString(report->automatic.dump(2));
    }
    details->setPlainText(lines.join(QLatin1Char('\n')));
}
