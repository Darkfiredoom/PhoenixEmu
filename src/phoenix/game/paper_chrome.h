// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QModelIndex>
#include <QObject>
#include <QPoint>
#include <QString>
#include <vector>

#include "common/common_types.h"

class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;
class QWidget;

/// The Paper UI's chrome: the buttons the Home Library shows (search, Add games, settings,
/// user, view buttons, the picked game's Play/Game settings/menu, controllers and music),
/// for the Grid and List views. It emits the same requests the Home view does so GameList
/// wires them to the same actions.
class PaperChrome : public QObject {
    Q_OBJECT

public:
    enum class Mode { Grid, List };

    /// Room the host view keeps clear above and below its viewport for the chrome.
    static constexpr int TopInset = 94;
    static constexpr int BottomInset = 52;

    PaperChrome(QWidget* host, Mode mode, QObject* parent = nullptr);

    void SetUserName(const QString& name);
    void SetControllerCount(int count);
    void SetControllerSummary(const QString& summary);
    void SetSystemLine(const QString& line);
    void SetSelectedGame(const QModelIndex& game);
    void SetSearchText(const QString& text);
    [[nodiscard]] QString SearchText() const;
    bool FocusSearch();
    void SetTopY(int y);
    void Relayout();
    void UpdateMusicButton();
    void UpdateStyleChecked();

    [[nodiscard]] QWidget* Host() const { return m_host; }
    [[nodiscard]] QPushButton* ControllersButton() const { return m_controllersButton; }
    [[nodiscard]] const QString& SystemLine() const { return m_systemLine; }

signals:
    void AddDirectoryRequested();
    void UserMenuRequested(const QPoint& global_pos);
    void CustomizeRequested();
    void ControllersRequested();
    void GameSettingsRequested(const QModelIndex& game);
    void GameMenuRequested(const QModelIndex& game, const QPoint& global_pos);
    void ListViewRequested();
    void GridViewRequested();
    void SettingsRequested();
    void SearchTextChanged(const QString& text);
    void PlayRequested(const QModelIndex& game);
    void CardStyleChanged();

private:
    void Build();
    void RefreshTheme();
    void UpdateControllersText();

    QWidget* m_host = nullptr;
    Mode m_mode = Mode::Grid;
    int m_topY = 18;
    u32 m_themeGeneration{UINT32_MAX};
    QPushButton* m_addButton = nullptr;
    QPushButton* m_userButton = nullptr;
    QPushButton* m_customizeButton = nullptr;
    QPushButton* m_controllersButton = nullptr;
    QPushButton* m_playButton = nullptr;
    QPushButton* m_settingsButton = nullptr;
    QPushButton* m_moreButton = nullptr;
    QPushButton* m_gearButton = nullptr;
    QPushButton* m_musicButton = nullptr;
    QLineEdit* m_searchEdit = nullptr;
    QLabel* m_searchKey = nullptr;
    QLabel* m_systemLabel = nullptr;
    QSlider* m_volumeSlider = nullptr;
    std::vector<QPushButton*> m_viewButtons;
    QString m_controllerSummary;
    QString m_systemLine;
    int m_controllerCount = -1;
    QModelIndex m_selectedGame;
    bool m_hasSelection = false;
};
