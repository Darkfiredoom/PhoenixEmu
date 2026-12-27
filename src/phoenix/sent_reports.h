// SPDX-FileCopyrightText: Copyright 2026 PhoenixEmu Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include <QDialog>
#include <QObject>
#include <QString>

#include "frontend_common/bug_report_upload.h"

class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QWidget;

/// The sent bug reports and what happened to them.
class ReportNews final : public QObject {
    Q_OBJECT

public:
    ReportNews(const std::string& server, const std::filesystem::path& directory,
               const BugReports::Player& player, QObject* parent);
    ~ReportNews() override;

    /// Newest first
    const std::vector<BugReports::SentReport>& Reports() const {
        return reports;
    }
    const BugReports::SentReport* Find(const QString& id) const;
    BugReports::Player Player() const {
        return watch.GetPlayer();
    }
    BugReports::OutcomeWatch::State State() const {
        return watch.GetState();
    }
    bool HasUnseen() const;
    /// Reads the reports from the disk again, such as after one was sent.
    void Reload();

    void SetNightly(bool nightly);
    void AskNow();
    void MarkSeen();
    void StillHappens(const QString& id);
    /// Asks the player first. `over` is the window for the questions.
    void Delete(QWidget* over, const QString& id,
                std::chrono::system_clock::time_point sent = {});
    /// Removes a report from the list that is no longer on the server.
    void Forget(const QString& id);

    /// The fixes that came with this build and that the player was not told about
    std::vector<BugReports::SentReport> Fixed() const;
    void CloseFixed();

    const std::string& Server() const {
        return server;
    }

signals:
    void Changed();

private:
    void Remove(QWidget* over, const QString& id,
                std::chrono::system_clock::time_point sent = {});

    const std::string server;
    const std::filesystem::path directory;
    std::vector<BugReports::SentReport> reports;
    BugReports::OutcomeWatch watch;
};

namespace ReportText {

/// "nightly 24 Dec", or with its time for two nightlies of one day, or "build 780"
QString BuildName(const BugReports::Build& build, bool with_time = false);

struct Status {
    QString title;
    QString detail;
};
Status StatusOf(const BugReports::SentReport& report, const BugReports::Player& player,
                bool offline);

QString Game(const BugReports::SentReport& report);
/// "Crashed" or what the player wrote, in quotes
QString What(const BugReports::SentReport& report);
/// "Hogwarts Legacy crashed, 23 Dec"
QString Line(const BugReports::SentReport& report);
/// The heading and text for fixes that came with this build
QString FixedTitle(const std::vector<BugReports::SentReport>& reports);
QString FixedText(const std::vector<BugReports::SentReport>& reports);
/// What to do to help more, after "Still happens"
QString HelpMore(const ReportNews& news);

} // namespace ReportText

/// Settings → Debug → Bug Reports → Sent reports: what happened to each report sent from this PC.
class SentReportsDialog final : public QDialog {
    Q_OBJECT

public:
    explicit SentReportsDialog(ReportNews& news, QWidget* parent = nullptr);

private:
    void Refresh();
    void UpdateDetails();
    const BugReports::SentReport* Selected() const;

    ReportNews& news;
    QLabel* status{};
    QListWidget* list{};
    QPlainTextEdit* details{};
    QPushButton* check_now{};
    QPushButton* still_happens{};
    QPushButton* remove{};
};
