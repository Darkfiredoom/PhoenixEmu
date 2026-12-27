// SPDX-FileCopyrightText: Copyright 2021 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <memory>
#include "ui_configure_debug_tab.h"
#include "phoenix/automatic_reports_dialog.h"
#include "phoenix/configuration/configure_cpu_debug.h"
#include "phoenix/configuration/configure_debug.h"
#include "phoenix/configuration/configure_debug_tab.h"

ConfigureDebugTab::ConfigureDebugTab(const Core::System& system_, QWidget* parent)
    : QWidget(parent), ui{std::make_unique<Ui::ConfigureDebugTab>()},
      debug_tab{std::make_unique<ConfigureDebug>(system_, this)},
      cpu_debug_tab{std::make_unique<ConfigureCpuDebug>(system_, this)} {
    ui->setupUi(this);

    ui->tabWidget->addTab(debug_tab.get(), tr("Debug"));
    ui->tabWidget->addTab(cpu_debug_tab.get(), tr("CPU"));
    bug_reports_tab = new AutomaticReportsWidget(this);
    ui->tabWidget->addTab(bug_reports_tab, tr("Bug Reports"));

    SetConfiguration();
}

ConfigureDebugTab::~ConfigureDebugTab() = default;

void ConfigureDebugTab::ApplyConfiguration() {
    debug_tab->ApplyConfiguration();
    cpu_debug_tab->ApplyConfiguration();
}

void ConfigureDebugTab::SetCurrentIndex(int index) {
    ui->tabWidget->setCurrentIndex(index);
}

bool ConfigureDebugTab::AutomaticReportsEnabled() const {
    return bug_reports_tab && bug_reports_tab->AutomaticReportsEnabled();
}

void ConfigureDebugTab::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        RetranslateUI();
    }

    QWidget::changeEvent(event);
}

void ConfigureDebugTab::RetranslateUI() {
    ui->retranslateUi(this);
    ui->tabWidget->setTabText(2, tr("Bug Reports"));
}

void ConfigureDebugTab::SetConfiguration() {
    if (bug_reports_tab) {
        bug_reports_tab->SetConfiguration();
    }
}
