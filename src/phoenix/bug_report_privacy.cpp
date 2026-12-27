// SPDX-FileCopyrightText: Copyright 2026 PhoenixEmu Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QLabel>
#include <QScrollArea>
#include <QVBoxLayout>

#include "phoenix/bug_report_privacy.h"

namespace {

constexpr const char PrivacyText[] = R"MD(# Privacy of bug reports

PhoenixEmu has two kinds of reports: the ones you make with **Ctrl+F12** or **Help → Report a Bug**, and small automatic ones that are off until you turn them on.

## Automatic reports

PhoenixEmu asks once whether it may send these. You can change your answer in **Settings → Debug → Bug Reports → Send automatic reports**. With a yes, PhoenixEmu sends a small report when a game crashes, the graphics driver fails or a game doesn't start. A card gives you 8 seconds to stop it.

It holds:

- what went wrong, and where in the code of PhoenixEmu, the system or the graphics driver
- the game's ID and version, and the PhoenixEmu build
- the PhoenixEmu settings that affect games, if you changed them
- your processor, memory size, graphics card, driver and system
- the date, without the time. The server also keeps when the report arrived

It never holds your name, your PC's user name, file paths, screenshots, logs, save files or accounts, and it has no ID of you or your PC.

You can read and delete each one that was sent in **Settings → Debug → Bug Reports → Sent reports**. PhoenixEmu keeps the last 50 reports there.

The rest of this page is about the reports you make yourself, except where it says all reports.

## You decide what is sent

PhoenixEmu sends a report you make only after you press **Send**. When the panel opens, it asks the server how large a report may be, and that request holds only PhoenixEmu's version. You can save the ZIP on your PC instead. Some builds can only save.

## What is in a report

- the text you type
- if a game is running: a screenshot, the game's images and shaders from that moment, and which shaders PhoenixEmu could not run and why
- PhoenixEmu's logs, also from the last time you used it, with the names of folders, game files and mods
- the names and sizes of the files in the mods you turned on. People choose these names, so they can say anything. The files themselves are not included
- your settings, and your PC's hardware and system
- what PhoenixEmu was doing, how busy your graphics card was, how long frames waited for your screen, and recent crashes

## A report is not anonymous

PhoenixEmu removes your PC's user name, your PhoenixEmu and profile names, room chat, and your Web Service and Multiplayer settings. It can miss something, a name can be visible in the screenshot, and the text you type is sent as it is. Your saves and keys are not included.

## Why we ask for it

To find and fix problems in PhoenixEmu.

## Who can see it

This is the same for all reports.

- PhoenixEmu's maintainers run the report server or Discord channel that this build sends to. Only PhoenixEmu's maintainers can read the reports.
- Reports go through the service that carries them (Cloudflare for the report server, or Discord for a webhook), which sees your IP address. The report server doesn't store your address.
- A maintainer can send a summary of a problem to an AI coding service. It has the game, the PhoenixEmu build, the graphics card and driver, the system, the crash line and its call stack, each report's ID and time, and the first 300 characters you typed. It doesn't have the ZIP, the screenshot, your settings or the rest of the log. If the summary isn't enough, a maintainer can also give an AI tool parts of the report.

## How long we keep it

Every report is deleted 90 days after it arrives. If the server runs out of space, the oldest ZIPs are deleted sooner. Your text and a short summary then stay until the 90 days are over. A summary that was already sent to an AI coding service is not deleted with the report.

## How you see what happened to a report

This is the same for all reports.

**Settings → Debug → Bug Reports → Sent reports** shows what happened to each report you sent. For that, PhoenixEmu asks the report server when it starts, at most once a day, and when you open the list.

PhoenixEmu asks about each report on its own. It sends the report's ID, the random key it made for that one report, and your PhoenixEmu version. There is no ID of you or your PC. The server doesn't keep a record of these questions. As with sending, the service that carries the report sees your IP address.

PhoenixEmu keeps these keys on your PC for your last 50 reports, both the automatic ones and the ones you make with Ctrl+F12. When you delete a report, its key goes too and PhoenixEmu stops asking.

**Still happens** sends the same three things, and that the problem isn't fixed for you. Nothing else is sent.

## How to delete a report

While a report is being sent, **Cancel** stops it and asks the server to delete what arrived. After that, you can delete your last 50 reports yourself in **Settings → Debug → Bug Reports → Sent reports**. That removes them from your PC and from the report server. For older ones, contact us with the report ID, which looks like LR-XXXX-XXXX.

## Your rights

Sending a report is your choice. You can ask us for a copy of your report or to delete it. You can also complain to your data protection authority.

## Contact

PhoenixEmu: [github.com/Darkfiredoom/PhoenixEmu](https://github.com/Darkfiredoom/PhoenixEmu)
)MD";

} // namespace

BugReportPrivacyDialog::BugReportPrivacyDialog(QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("BugReportPrivacyDialog"));
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowModality(Qt::WindowModal);
    setWindowTitle(tr("Privacy of bug reports"));
    resize(640, 720);

    auto* const root = new QVBoxLayout(this);
    auto* const scroll = new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    root->addWidget(scroll);

    auto* const label = new QLabel(QString::fromUtf8(PrivacyText));
    label->setTextFormat(Qt::MarkdownText);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextBrowserInteraction);
    label->setOpenExternalLinks(true);
    label->setContentsMargins(18, 14, 18, 14);
    scroll->setWidget(label);
}

void BugReportPrivacyDialog::Open(QWidget* parent) {
    auto* const dialog = new BugReportPrivacyDialog(parent);
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}
