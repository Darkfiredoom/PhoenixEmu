// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QTreeView>

#include "common/common_types.h"

class GameListModel;
class PaperChrome;

class GameTree : public QTreeView {
    Q_OBJECT

public:
    explicit GameTree(QWidget* parent = nullptr);

    void SetModel(GameListModel* model);
    [[nodiscard]] PaperChrome* Chrome() const { return m_chrome; }

    QModelIndex GetFilterResult() const;
    int FilterClosedResultCount(GameListModel* model);
    void ApplyFilter(const QString& edit_filter_text, GameListModel* model);

    void SaveInterfaceLayout();
    void LoadInterfaceLayout();

    void UpdateColumnVisibility(GameListModel* model);

signals:
    void ItemExpandedChanged(const QModelIndex& item);
    void FilterResultReady(int visible, int total);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void updateGeometries() override;

private slots:
    void OnItemExpanded(const QModelIndex& item);

private:
    void ApplyPaperTheme();
    u32 m_theme_generation{UINT32_MAX};
    PaperChrome* m_chrome = nullptr;
    bool m_updating_geometries = false;
};
