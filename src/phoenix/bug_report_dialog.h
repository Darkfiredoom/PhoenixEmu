// SPDX-FileCopyrightText: Copyright 2026 PhoenixEmu Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDialog>
#include <QImage>
#include <QString>
#include <QTimer>
#include <QWidget>

#include "common/common_types.h"

class QLabel;
class QLineEdit;
class QPushButton;

/// Help → Report a Bug and Ctrl+F12: the screenshot, one optional line of text and Send, or Save
/// in a build without a report server. The game goes on behind it.
class BugReportDialog final : public QDialog {
    Q_OBJECT

public:
    struct Options {
        bool can_send{};
        /// Whether a game is loaded, so the report has pictures of it
        bool game{};
        /// The largest ZIP that would be sent
        u64 size_limit{};
    };

    BugReportDialog(Options options, QWidget* parent);

    /// A null image says that there is no screenshot.
    void SetScreenshot(const QImage& image);
    void SetSizeLimit(u64 bytes);
    /// A line from the server, such as why reports wait. Shown as plain text.
    void SetServerMessage(const QString& message);

signals:
    /// Send, or save a ZIP to share by hand.
    void Submitted(const QString& description, bool send);

private:
    enum class Pictures { No, Maybe, Yes };

    QString About(Pictures pictures) const;
    void Submit(bool send);

    Options options;
    QLabel* preview{};
    QLineEdit* description{};
    QLabel* about{};
    QLabel* server_message{};
    QLabel* size{};
    QPushButton* send{};
    QPushButton* save{};
    bool screenshot_set{};
};

/// The small card that follows a report. It never takes the focus from the game.
class BugReportCard final : public QWidget {
    Q_OBJECT

public:
    explicit BugReportCard(QWidget* window);

    void ShowPreparing();
    /// Updates the card, and shows it only when `open`.
    void ShowSending(const QString& id, u64 sent, u64 bytes, bool open);
    void ShowWaiting(const QString& id, bool offline);
    void ShowSent(const QString& id);
    void ShowSaved(const QString& text);
    void ShowCancelled();
    void ShowFailed(const QString& text, bool can_retry);
    /// An automatic report that goes in a few seconds.
    void ShowReporting(const QString& what_happened, int seconds);
    void ShowReported(const QString& what_was_reported, const QString& id);

    /// Whether it shows a report that is not finished.
    bool IsBusy() const;
    /// The game shows nothing new. Nothing is sent.
    void ShowStuck(const QString& heading, const QString& body);
    /// Takes the place of ShowStuck if the player hasn't closed it.
    void ShowMovesAgain(const QString& heading, const QString& body);
    void HideStuck();
    /// The fixes that came with an update. Stays until the player closes it.
    void ShowFixed(const QString& title, const QString& body);
    void ShowThanks(const QString& body);
    bool IsAboutFixes() const;
    /// Tells a player who said yes earlier that reports now have memory and graphics numbers. Stays
    /// until the player closes it.
    void ShowNotice();
    bool IsNotice() const;

signals:
    void CancelRequested();
    void RetryRequested();
    void OpenFolderRequested();
    void ViewRequested();
    void ReportRequested();
    void FixedClosed();
    void StillHappensRequested();
    void SeeReportsRequested();
    void NoticeRead();
    void SettingsRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    enum class Kind {
        Preparing,
        Sending,
        Waiting,
        Sent,
        Saved,
        Cancelled,
        Failed,
        Reporting,
        Reported,
        Stuck,
        MovesAgain,
        Fixed,
        Thanks,
        Notice,
    };

    void Present(Kind kind, const QString& title, const QString& text, const QString& id);
    void Place();
    void Hide();

    QWidget* window;
    Kind kind{Kind::Preparing};
    QLabel* title_label{};
    QLabel* text_label{};
    QLabel* id_label{};
    QPushButton* retry{};
    QPushButton* open_folder{};
    QPushButton* view{};
    QPushButton* report{};
    QPushButton* cancel{};
    QPushButton* still_happens{};
    QPushButton* see_reports{};
    QPushButton* ok{};
    QPushButton* settings{};
    QPushButton* close{};
    QTimer hide_timer;
};
