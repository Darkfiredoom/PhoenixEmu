// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2015 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QPixmap>
#include <QPushButton>
#include <QStandardItemModel>
#include <QString>
#include <QVBoxLayout>
#include <QVector>
#include <QWidget>

#include "common/common_types.h"
#include "core/core.h"
#include "frontend_common/play_time_manager.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/game_list/model.h"
#include "qt_common/util/game.h"

class QVariantAnimation;

class GameCard;
class GameListModel;
class GameTree;
class GameGrid;
class GameListSearchField;
class ControllerNavigation;
class GameListWorker;
class GameListDir;
class GameListItemPath;
class IconSearch;
class MainWindow;
enum class AmLaunchType;
enum class StartGameType;

class GameCarousel;
class QtHomeMenuDialog;

class QAbstractItemView;
namespace Core {
class System;
}

namespace FileSys {
class ManualContentProvider;
class VfsFilesystem;
} // namespace FileSys

enum class GameListOpenTarget {
    SaveData,
    ModData,
};

enum class DumpRomFSTarget {
    Normal,
    SDMC,
};

class GameList : public QWidget {
    Q_OBJECT

public:
    /// The library's tabs: 0 every game, 1 Switch 2, 2 Switch 1.
    void SetPlatformFilter(u32 platform);
    explicit GameList(std::shared_ptr<FileSys::VfsFilesystem> vfs_,
                      FileSys::ManualContentProvider* provider_,
                      PlayTime::PlayTimeManager& play_time_manager_, Core::System& system_,
                      MainWindow* parent = nullptr);
    ~GameList() override;

    /// The current user's name on the home view.
    void SetUserName(const QString& name);
    /// How many gamepads are connected, for the home view.
    void SetControllerCount(int count);
    /// The home Library's controller chip ("Joy-Con 2 pair · 80%") and the line beside it.
    void SetControllerSummary(const QString& summary);
    void SetSystemLine(const QString& line);
    /// The home Library's search pill: focused by the filter hotkey (Ctrl+F) when it shows.
    [[nodiscard]] bool FocusLibrarySearch();

    QModelIndex GetFilterResult() const;
    /// The games in the list, not counting Favorites' copies.
    int GameCount() const;
    void ClearFilter();
    void SetFilterFocus();
    void SetFilterVisible(bool visibility);
    bool IsEmpty() const;
    bool IsPopulating() const {
        return m_populating;
    }

    void PopulateAsync(QVector<UISettings::GameDir>& game_dirs);
    void SetScanEnabled(bool enabled, bool stop_worker = true);
    void SetReportableProgramId(u64 program_id);

    void SaveInterfaceLayout();
    void LoadInterfaceLayout();

    QStandardItemModel* GetModel() const;

    /// Disables events from the emulated controller
    void UnloadController();

    void ResetViewMode();

    /// The game picked in the shown view (invalid when none).
    QModelIndex SelectedGame() const;
    /// A game's name and picture, by its title ID (empty when it is not in the list).
    [[nodiscard]] std::pair<QString, QPixmap> GameNameAndPicture(u64 program_id);
    /// Makes `image` the game's banner on the home screen (the Album's "Use as banner").
    bool SetBannerImage(u64 program_id, QImage image);
    /// The game's right-click menu at a screen position.
    void ShowGameMenu(const QModelIndex& game, const QPoint& global_pos);
    /// Adds or removes a game from Favorites.
    void ToggleFavoriteGame(u64 program_id) {
        ToggleFavorite(program_id);
    }
    /// Returns the first matching ROM file path for `program_id`, or empty if absent.
    [[nodiscard]] std::string GamePathForProgramId(u64 program_id);

public slots:
    void SetNupConversionRunning(bool running);
    void SetNxToolRunning(bool running);
    void RefreshGameDirectory();
    void RefreshExternalContent();
    void UpdateIconSizes();
    void OnPopulate();

signals:
    void ReportCompatibilityRequested(u64 program_id);
    void BootGame(const QString& game_path, StartGameType type);
    void GameChosen(const QString& game_path, const u64 title_id = 0);
    void OpenFolderRequested(u64 program_id, GameListOpenTarget target,
                             const std::string& game_path);
    void OpenTransferableShaderCacheRequested(u64 program_id);
    void ManageShaderRecipesRequested(u64 program_id);
    void PrepareShaderWarmRequested(u64 program_id, const std::string& game_path);
    void DeleteShaderWarmRequested(u64 program_id);
    void RemoveInstalledEntryRequested(u64 program_id, QtCommon::Game::InstalledEntryType type);
    void RemoveFileRequested(u64 program_id, QtCommon::Game::GameListRemoveTarget target,
                             const std::string& game_path);
    void RemovePlayTimeRequested(u64 program_id);
    void SetPlayTimeRequested(u64 program_id);
    void DumpRomFSRequested(u64 program_id, const std::string& game_path, DumpRomFSTarget target);
    void VerifyIntegrityRequested(const std::string& game_path);
    void ConvertToNupRequested(const std::string& game_path);
    void ExtractNupRequested(const std::string& game_path);
    void ExtractMusicRequested(const std::string& game_path);
    void EditNupMetadataRequested(const std::string& game_path);
    void ConvertToNxRequested(const std::string& game_path);
    void AddToNxRequested(const std::string& game_path);
    void RemoveFromNxRequested(const std::string& game_path);
    void EditNxMetadataRequested(const std::string& game_path);
    void CopyTIDRequested(u64 program_id);
    void UserMenuRequested(const QPoint& global_pos);
    void CustomizeRequested();
    /// The home Library's list button: show the games as a list.
    void ListViewRequested();
    /// The Grid/List chrome's covers, cases or cartridges button: show the games as a grid.
    void GridViewRequested();
    /// The embedded Switch 2 HOME view's Exit: back to the Home view.
    void HomeViewRequested();
    /// The home Library's settings button.
    void SettingsRequested();
    void ControllersRequested();
    void CreateShortcut(u64 program_id, const std::string& game_path,
                        const QtCommon::Game::ShortcutTarget target);
    void OpenPerGameGeneralRequested(const std::string& file);
    void ModStoreRequested(u64 program_id, const std::string& file);
    /// Add the game to Steam's library (add) or take it out.
    void SteamShortcutRequested(u64 program_id, const std::string& game_path, bool add);
    void LinkToRyujinxRequested(const u64& program_id);
    void OpenDirectory(const QString& directory);
    void AddDirectory();
    void ShowList(bool show);
    void PopulatingCompleted();
    void SaveConfig();
    /// The picked game in the shown view changed (or the view did).
    void SelectedGameChanged(const QModelIndex& game);

private slots:
    void OnTextChanged(const QString& new_text);
    void OnFilterCloseClicked();
    void OnPopulatingCompleted(const QStringList& watch_list);

private:
    void SetupViews();
    void SetupScrollAnimation();
    bool eventFilter(QObject* obj, QEvent* event) override;
    void changeEvent(QEvent*) override;

    void ValidateEntry(const QModelIndex& item);

    void ToggleFavorite(u64 program_id);

    void PopupContextMenu(const QPoint& menu_location);

    /// Calls visit for every game entry (a game can be listed twice: its folder and Favorites).
    void ForEachGameItem(const std::function<void(GameListItemPath&)>& visit);
    /// Looks up pictures for listed games that have none, one at a time off the UI thread.
    void StartPictureSearch();
    /// Saves a found or picked picture and shows it on every entry of the game.
    void ApplyPicture(u64 program_id, const std::vector<u8>& png);
    void FindPictureOnline(u64 program_id);
    void ChoosePictureFile(u64 program_id);
    void ResetPicture(u64 program_id);
    /// Shows a banner (empty bytes: none) on every entry of the game.
    void ApplyBanner(u64 program_id, const std::vector<u8>& banner);
    /// Opens the game's case over the list (the Case look).
    void OpenCase(const QModelIndex& game);
    void OpenCartridge(const QModelIndex& game);
    void resizeEvent(QResizeEvent* event) override;
    void ChooseBannerFile(u64 program_id);
    void ResetBanner(u64 program_id);
    void AddGamePopup(QMenu& context_menu, u64 program_id, const std::string& path);
    void AddCustomDirPopup(QMenu& context_menu, QModelIndex selected);
    void AddPermDirPopup(QMenu& context_menu, QModelIndex selected);
    void AddFavoritesPopup(QMenu& context_menu);

    void RetranslateUI();

    friend class GameListSearchField;

    std::shared_ptr<FileSys::VfsFilesystem> vfs;
    FileSys::ManualContentProvider* provider;
    GameListSearchField* search_field = nullptr;
    MainWindow* main_window = nullptr;
    QVBoxLayout* layout = nullptr;

    GameTree* tree_view = nullptr;
    GameGrid* grid_view = nullptr;
    GameCarousel* carousel_view = nullptr;
    QtHomeMenuDialog* switch2_view = nullptr;
    GameListModel* item_model = nullptr;
    Settings::GameListMode game_list_mode;

    ControllerNavigation* controller_navigation = nullptr;

    QVariantAnimation* vertical_scroll = nullptr;
    QVariantAnimation* horizontal_scroll = nullptr;
    int vertical_scroll_target = 0;
    int horizontal_scroll_target = 0;

    const PlayTime::PlayTimeManager& play_time_manager;
    Core::System& system;

    bool m_isTreeMode = true;
    bool m_populating = false;
    bool nup_conversion_running{};
    bool nx_tool_running{};
    u64 reportable_program_id{};
    QAbstractItemView* m_currentView = nullptr;

    std::shared_ptr<std::atomic_bool> picture_cancel{std::make_shared<std::atomic_bool>(false)};
    bool picture_search_running{};
    IconSearch* picture_search = nullptr;
    class CaseViewer* case_viewer = nullptr;
    class CartridgeViewer* cartridge_viewer = nullptr;
    u64 picture_search_target{};
};

class GameListPlaceholder : public QWidget {
    Q_OBJECT
public:
    explicit GameListPlaceholder(MainWindow* parent = nullptr);
    ~GameListPlaceholder();

signals:
    void AddDirectory();

protected:
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
    void changeEvent(QEvent* event) override;
    void RetranslateUI();

    QVBoxLayout* layout = nullptr;
    QLabel* image = nullptr;
    QLabel* text = nullptr;
};
