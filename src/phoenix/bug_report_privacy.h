// SPDX-FileCopyrightText: Copyright 2026 PhoenixEmu Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDialog>

class QWidget;

/// What a bug report holds, who sees it and how to delete it (docs/nx2/bug-report-privacy.md).
class BugReportPrivacyDialog final : public QDialog {
    Q_OBJECT

public:
    explicit BugReportPrivacyDialog(QWidget* parent = nullptr);

    /// Opens the dialog window-modal and deletes it when it closes.
    static void Open(QWidget* parent);
};
