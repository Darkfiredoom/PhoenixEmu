// SPDX-FileCopyrightText: Copyright 2026 PhoenixEmu Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPixmap>
#include <QPushButton>
#include <QVBoxLayout>

#include "phoenix/bug_report_dialog.h"
#include "phoenix/bug_report_privacy.h"

namespace {

constexpr int PreviewWidth = 360;
constexpr int PreviewHeight = 203;
constexpr int CardWidth = 380;
constexpr int AutoHideMs = 12000;
constexpr int MovesAgainMs = 8000;

QString MiB(u64 bytes) {
    return QString::number(static_cast<double>(bytes) / (1 << 20), 'f', 1);
}

} // namespace

BugReportDialog::BugReportDialog(Options options_, QWidget* parent)
    : QDialog(parent), options{options_} {
    setObjectName(QStringLiteral("BugReportDialog"));
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(tr("Report a Bug"));
    setModal(false);
    resize(520, 520);

    auto* const root = new QVBoxLayout(this);
    root->setContentsMargins(22, 20, 22, 20);
    root->setSpacing(12);

    auto* const heading = new QLabel(tr("Report a Bug"));
    QFont heading_font = heading->font();
    heading_font.setPointSizeF(heading_font.pointSizeF() * 1.5);
    heading_font.setBold(true);
    heading->setFont(heading_font);
    root->addWidget(heading);

    auto* const intro = new QLabel(
        tr("PhoenixEmu takes a screenshot and the logs from this moment. The game keeps running "
           "behind this window."));
    intro->setWordWrap(true);
    root->addWidget(intro);

    preview = new QLabel(tr("Taking a screenshot..."));
    preview->setAlignment(Qt::AlignCenter);
    preview->setFixedSize(PreviewWidth, PreviewHeight);
    preview->setStyleSheet(QStringLiteral("border: 1px solid palette(mid); border-radius: 6px;"));
    root->addWidget(preview, 0, Qt::AlignHCenter);

    description = new QLineEdit;
    description->setPlaceholderText(tr("What went wrong? (optional)"));
    description->setMaxLength(300);
    root->addWidget(description);

    about = new QLabel(About(options.game ? Pictures::Yes : Pictures::No));
    about->setWordWrap(true);
    root->addWidget(about);

    auto* const links = new QHBoxLayout;
    auto* const privacy = new QPushButton(tr("Privacy..."));
    privacy->setFlat(true);
    privacy->setCursor(Qt::PointingHandCursor);
    links->addWidget(privacy);
    links->addStretch();
    root->addLayout(links);
    connect(privacy, &QPushButton::clicked, this, [this] { BugReportPrivacyDialog::Open(this); });

    server_message = new QLabel;
    server_message->setWordWrap(true);
    server_message->hide();
    root->addWidget(server_message);

    auto* const row = new QHBoxLayout;
    send = new QPushButton(options.can_send ? tr("Send") : tr("Save"));
    send->setDefault(true);
    row->addWidget(send);
    save = new QPushButton(tr("Save ZIP"));
    save->setVisible(options.can_send);
    row->addWidget(save);
    auto* const cancel = new QPushButton(tr("Cancel"));
    row->addWidget(cancel);
    row->addStretch();
    size = new QLabel;
    size->setVisible(options.can_send);
    row->addWidget(size);
    root->addLayout(row);

    connect(send, &QPushButton::clicked, this, [this] { Submit(options.can_send); });
    connect(save, &QPushButton::clicked, this, [this] { Submit(false); });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);

    if (options.size_limit != 0) {
        SetSizeLimit(options.size_limit);
    }
}

void BugReportDialog::Submit(bool send_report) {
    emit Submitted(description->text().trimmed(), send_report);
    accept();
}

void BugReportDialog::SetScreenshot(const QImage& image) {
    screenshot_set = true;
    if (image.isNull()) {
        preview->hide();
        about->setText(About(Pictures::Maybe));
        return;
    }
    preview->setText({});
    preview->setPixmap(QPixmap::fromImage(image).scaled(
        PreviewWidth, PreviewHeight, Qt::KeepAspectRatio, Qt::SmoothTransformation));
}

void BugReportDialog::SetSizeLimit(u64 bytes) {
    size->setText(tr("Up to %1 MiB").arg(bytes >> 20));
}

void BugReportDialog::SetServerMessage(const QString& message) {
    server_message->setText(message);
    server_message->setVisible(!message.isEmpty());
}

QString BugReportDialog::About(Pictures pictures) const {
    QString contents = tr("logs with folder and mod names, the names of your mods' files, your "
                          "settings, your PC's hardware, and what PhoenixEmu was doing, with "
                          "recent crashes");
    if (pictures == Pictures::Yes) {
        contents = tr("the screenshot, the game's images and shaders from this frame, %1")
                       .arg(contents);
    } else if (pictures == Pictures::Maybe) {
        contents = tr("the game's images and shaders if it still shows a frame, %1").arg(contents);
    }
    return options.can_send
               ? tr("This sends a ZIP with %1. It isn't anonymous. Only PhoenixEmu maintainers can "
                    "open it.")
                     .arg(contents)
               : tr("This saves a ZIP on this PC with %1. It isn't anonymous, so send it only to "
                    "the PhoenixEmu maintainers.")
                     .arg(contents);
}

BugReportCard::BugReportCard(QWidget* window_) : QWidget(window_), window{window_} {
    setObjectName(QStringLiteral("BugReportCard"));
    setAttribute(Qt::WA_StyledBackground, true);
    setStyleSheet(QStringLiteral(
        "#BugReportCard { background: palette(window); border: 1px solid palette(mid); "
        "border-radius: 10px; } #BugReportCard QLabel { background: transparent; border: none; }"));
    setFixedWidth(CardWidth);
    hide();

    auto* const root = new QVBoxLayout(this);
    root->setContentsMargins(16, 14, 16, 14);
    root->setSpacing(8);

    title_label = new QLabel;
    QFont title_font = title_label->font();
    title_font.setBold(true);
    title_label->setFont(title_font);
    title_label->setWordWrap(true);
    root->addWidget(title_label);

    text_label = new QLabel;
    text_label->setWordWrap(true);
    root->addWidget(text_label);

    id_label = new QLabel;
    id_label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    id_label->setWordWrap(true);
    root->addWidget(id_label);

    auto* const actions = new QHBoxLayout;
    actions->setSpacing(6);
    const auto make = [&](const QString& text) {
        auto* const button = new QPushButton(text);
        button->hide();
        actions->addWidget(button);
        return button;
    };
    retry = make(tr("Try again"));
    open_folder = make(tr("Open folder"));
    view = make(tr("View report"));
    report = make(tr("Report a bug"));
    cancel = make(tr("Cancel"));
    still_happens = make(tr("Still happens"));
    see_reports = make(tr("See reports"));
    ok = make(tr("OK"));
    settings = make(tr("Change in Settings"));
    actions->addStretch();
    close = make(tr("Close"));
    root->addLayout(actions);

    connect(retry, &QPushButton::clicked, this, &BugReportCard::RetryRequested);
    connect(open_folder, &QPushButton::clicked, this, &BugReportCard::OpenFolderRequested);
    connect(view, &QPushButton::clicked, this, &BugReportCard::ViewRequested);
    connect(report, &QPushButton::clicked, this, &BugReportCard::ReportRequested);
    connect(cancel, &QPushButton::clicked, this, &BugReportCard::CancelRequested);
    connect(still_happens, &QPushButton::clicked, this, &BugReportCard::StillHappensRequested);
    connect(see_reports, &QPushButton::clicked, this, &BugReportCard::SeeReportsRequested);
    connect(ok, &QPushButton::clicked, close, &QPushButton::click);
    connect(settings, &QPushButton::clicked, this, [this] {
        close->click();
        emit SettingsRequested();
    });
    connect(close, &QPushButton::clicked, this, [this] {
        if (kind == Kind::Fixed) {
            emit FixedClosed();
        } else if (kind == Kind::Notice) {
            emit NoticeRead();
        }
        Hide();
    });

    hide_timer.setSingleShot(true);
    connect(&hide_timer, &QTimer::timeout, this, [this] {
        if (kind != Kind::Stuck && kind != Kind::Fixed && kind != Kind::Notice) {
            Hide();
        }
    });

    window->installEventFilter(this);
}

bool BugReportCard::eventFilter(QObject* watched, QEvent* event) {
    if (watched == window && event->type() == QEvent::Resize && isVisible()) {
        Place();
    }
    return QWidget::eventFilter(watched, event);
}

void BugReportCard::Place() {
    adjustSize();
    const int x = std::max(0, window->width() - width() - 18);
    const int y = std::max(0, window->height() - height() - 48);
    move(x, y);
    raise();
}

void BugReportCard::Hide() {
    hide_timer.stop();
    QWidget::hide();
}

void BugReportCard::Present(Kind next, const QString& title, const QString& text,
                            const QString& id) {
    kind = next;
    title_label->setText(title);
    text_label->setText(text);
    text_label->setVisible(!text.isEmpty());
    id_label->setText(id.isEmpty() ? QString{} : tr("Report ID: %1").arg(id));
    id_label->setVisible(!id.isEmpty());
    retry->hide();
    open_folder->hide();
    view->hide();
    report->hide();
    cancel->hide();
    still_happens->hide();
    see_reports->hide();
    ok->hide();
    settings->hide();
    close->hide();
    hide_timer.stop();
    adjustSize();
    Place();
    show();
    raise();
}

void BugReportCard::ShowPreparing() {
    Present(Kind::Preparing, tr("Preparing report"), tr("Collecting the screenshot and logs..."),
            {});
}

void BugReportCard::ShowSending(const QString& id, u64 sent, u64 bytes, bool open) {
    if (!open && !isVisible()) {
        kind = Kind::Sending;
        return;
    }
    QString text = bytes != 0 ? tr("Sending %1 MiB...").arg(MiB(bytes)) : tr("Sending...");
    if (bytes != 0 && sent != 0) {
        text = tr("Sending %1 of %2 MiB...").arg(MiB(sent), MiB(bytes));
    }
    Present(Kind::Sending, tr("Sending report"), text, id);
    cancel->show();
}

void BugReportCard::ShowWaiting(const QString& id, bool offline) {
    Present(Kind::Waiting, tr("Saved for later"),
            offline ? tr("No connection right now. PhoenixEmu will try again.")
                    : tr("The server is busy. PhoenixEmu will try again."),
            id);
    cancel->show();
}

void BugReportCard::ShowSent(const QString& id) {
    Present(Kind::Sent, tr("Report sent"),
            id.isEmpty() ? tr("Thank you. Your report was sent.")
                         : tr("Thank you. Your report was sent."),
            id);
    see_reports->show();
    close->show();
    hide_timer.start(AutoHideMs);
}

void BugReportCard::ShowSaved(const QString& text) {
    Present(Kind::Saved, tr("Report saved"), text, {});
    open_folder->show();
    close->show();
    hide_timer.start(AutoHideMs);
}

void BugReportCard::ShowCancelled() {
    Present(Kind::Cancelled, tr("Report cancelled"), tr("Nothing was sent."), {});
    hide_timer.start(AutoHideMs);
}

void BugReportCard::ShowFailed(const QString& text, bool can_retry) {
    Present(Kind::Failed, tr("Report not sent"), text, {});
    retry->setVisible(can_retry);
    open_folder->show();
    close->show();
}

void BugReportCard::ShowReporting(const QString& what_happened, int seconds) {
    Present(Kind::Reporting, what_happened,
            tr("Sending in %1 seconds. You can stop it.").arg(seconds), {});
    cancel->show();
    view->show();
}

void BugReportCard::ShowReported(const QString& what_was_reported, const QString& id) {
    Present(Kind::Reported, what_was_reported, tr("Thank you."), id);
    view->show();
    close->show();
    hide_timer.start(AutoHideMs);
}

bool BugReportCard::IsBusy() const {
    return kind == Kind::Preparing || kind == Kind::Sending || kind == Kind::Waiting ||
           kind == Kind::Reporting;
}

void BugReportCard::ShowStuck(const QString& heading, const QString& body) {
    Present(Kind::Stuck, heading, body, {});
    report->show();
    close->show();
}

void BugReportCard::ShowMovesAgain(const QString& heading, const QString& body) {
    Present(Kind::MovesAgain, heading, body, {});
    hide_timer.start(MovesAgainMs);
}

void BugReportCard::HideStuck() {
    if (kind == Kind::Stuck || kind == Kind::MovesAgain) {
        Hide();
    }
}

void BugReportCard::ShowFixed(const QString& title, const QString& body) {
    Present(Kind::Fixed, title, body, {});
    still_happens->show();
    see_reports->show();
    close->show();
}

void BugReportCard::ShowThanks(const QString& body) {
    Present(Kind::Thanks, tr("Thank you"), body, {});
    hide_timer.start(AutoHideMs);
}

bool BugReportCard::IsAboutFixes() const {
    return kind == Kind::Fixed || kind == Kind::Thanks;
}


void BugReportCard::ShowNotice() {
    Present(Kind::Notice, tr("Automatic reports now say more"),
            tr("When something goes wrong, they now also say how much memory was used and left, and "
               "the size of a request for more that was refused. If graphics can\u2019t start, "
               "they also say the name of the error and the number of graphics cards. They are "
               "still anonymous."),
            {});
    ok->show();
    settings->show();
}

bool BugReportCard::IsNotice() const {
    return kind == Kind::Notice;
}
