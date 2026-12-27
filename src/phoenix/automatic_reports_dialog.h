// SPDX-FileCopyrightText: Copyright 2026 PhoenixEmu Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>

#include <QDialog>
#include <QString>
#include <QWidget>

#include <nlohmann/json.hpp>

class QCheckBox;
class QLabel;
class QPushButton;
class ReportNews;

/// The question whether PhoenixEmu may send automatic reports. Closing it is a no.
class AutomaticReportsQuestion final : public QDialog {
    Q_OBJECT

public:
    static bool Ask(QWidget* window);

private:
    explicit AutomaticReportsQuestion(QWidget* window);
};

/// Everything an automatic report holds.
class AutomaticReportView final : public QDialog {
    Q_OBJECT

public:
    /// The title is the game's name on this PC, and the ID is empty until the report is sent.
    AutomaticReportView(const nlohmann::json& report, const QString& title, const QString& id,
                        QWidget* parent);

    /// Shows whether the server deleted the report.
    void SetDeleted(bool deleted);

signals:
    void DeleteRequested();
    void Deleted();

private:
    QPushButton* remove{};
    QLabel* status{};
};

/// Settings → Debug → Bug Reports: the automatic reports toggle, privacy and sent reports.
class AutomaticReportsWidget final : public QWidget {
    Q_OBJECT

public:
    explicit AutomaticReportsWidget(QWidget* parent = nullptr);
    ~AutomaticReportsWidget() override;

    void SetConfiguration();
    bool AutomaticReportsEnabled() const;

private:
    void OpenSentReports();

    QCheckBox* enabled{};
    QLabel* note{};
    QPushButton* privacy{};
    QPushButton* sent{};
    std::unique_ptr<ReportNews> news;
};
