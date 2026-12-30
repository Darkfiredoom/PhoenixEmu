// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2014 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include <filesystem>
#include <QElapsedTimer>
#include <QMainWindow>
#include <QPointer>
#include <QMessageBox>
#include <QFutureWatcher>
#include <QPushButton>
#include <QTimer>
#include <QTranslator>
#include <qaction.h>

#include "common/common_types.h"
#include "common/recommended_settings.h"
#include "common/nextendo.h"
#include "common/nextendo_game_catalog.h"
#include "common/settings_enums.h"
#include "core/file_sys/nup_writer.h"
#include "frontend_common/content_manager.h"
#include "input_common/drivers/tas_input.h"
#include "qt_common/config/qt_config.h"
#include "qt_common/qt_common.h"
#include "qt_common/util/game.h"
#include "frontend_common/pkmod.h"
#include "phoenix/compatibility_report.h"
#include "phoenix/hotkeys.h"
#include "phoenix/user_data_migration.h"

#ifdef __unix__
#include <csignal>
#include <QDBusObjectPath>
#include <QSocketNotifier>
#include <QVariant>
#include <QtDBus/QDBusInterface>
#endif

#ifdef ENABLE_UPDATE_CHECKER
#include <QFuture>
#include <QFutureWatcher>
#include "frontend_common/update_checker.h"
#endif

class QtConfig;
class BugReporter;
class EmuThread;
class GameList;
class GImageInfo;
class GRenderWindow;
class LoadingScreen;
class OverlayDialog;
class ControllerDialog;
class QLabel;
class MultiplayerState;
class QPushButton;
class QProgressDialog;
class NupProgressDialog;
class ShaderWarmDialog;
class NxTools;
class QSlider;
class QHBoxLayout;
class WaitTreeWidget;
class PerformanceOverlay;
class QuickMenuOverlay;
#ifdef HAS_RESHADE
class ConfigurePostProcessing;
#endif
enum class GameListOpenTarget;
enum class DumpRomFSTarget;
class GameListPlaceholder;

class AmiiboLibraryDialog;
class CustomizePanel;
class GameDetailsPanel;
class QtAmiiboSettingsDialog;
class QtControllerSelectorDialog;
class QtProfileSelectionDialog;
class QtSoftwareKeyboardDialog;
class QtNXWebEngineView;

namespace VideoCore {
enum class FrameGenState : u8;
class ShaderNotify;
}
namespace Core {
enum class SystemResultStatus : u32;
} // namespace Core

namespace Core::Frontend {
struct CabinetParameters;
struct ControllerParameters;
struct InlineAppearParameters;
struct InlineTextParameters;
struct KeyboardInitializeParameters;
struct ProfileSelectParameters;
} // namespace Core::Frontend

namespace DiscordRPC {
class DiscordInterface;
}

namespace PlayTime {
class PlayTimeManager;
}

namespace FileSys {
class ContentProvider;
class ManualContentProvider;
class VfsFilesystem;
} // namespace FileSys

namespace InputCommon {
class InputSubsystem;
}

namespace Service::AM {
struct FrontendAppletParameters;
enum class AppletId : u32;
// this causes errors on debian -> enum class AppletProgramId : u64;
} // namespace Service::AM

namespace Service::AM::Frontend {
enum class SwkbdResult : u32;
enum class SwkbdTextCheckResult : u32;
enum class SwkbdReplyType : u32;
enum class WebExitReason : u32;
} // namespace Service::AM::Frontend

namespace Service::NFC {
class NfcDevice;
} // namespace Service::NFC

namespace Service::NFP {
enum class CabinetMode : u8;
} // namespace Service::NFP

namespace Ui {
class MainWindow;
}

enum class EmulatedDirectoryTarget {
    NAND,
    SDMC,
};

namespace VkDeviceInfo {
class Record;
}

class StatusBarPillButton : public QPushButton {
    Q_OBJECT
public:
    using QPushButton::QPushButton;

protected:
    void paintEvent(QPaintEvent* event) override;
};

class VolumeButton : public StatusBarPillButton {
    Q_OBJECT
public:
    explicit VolumeButton(QWidget* parent = nullptr)
        : StatusBarPillButton(parent), scroll_multiplier(1) {
        connect(&scroll_timer, &QTimer::timeout, this, &VolumeButton::ResetMultiplier);
    }

signals:
    void VolumeChanged();

protected:
    void wheelEvent(QWheelEvent* event) override;

private slots:
    void ResetMultiplier();

private:
    int scroll_multiplier;
    QTimer scroll_timer;
    constexpr static int MaxMultiplier = 8;
};

class MainWindow : public QMainWindow {
    Q_OBJECT

    friend class QuickMenuOverlay;

    /// Max number of recently loaded items to keep track of
    static const int max_recent_files_item = 10;

public:
    /// The AMD FSR and frame generation status bar texts, for the performance overlay (shown
    /// in fullscreen, where the status bar is hidden).
    [[nodiscard]] QString UpscaleStatusText() const;
    [[nodiscard]] QString FrameGenStatusText() const;
    /// The frame rate that reaches the screen for a game rate: with frame generation running,
    /// the generated frames of the last status bar update are added.
    [[nodiscard]] double DisplayedFps(double game_fps) const {
        return game_fps + frame_gen_added_fps;
    }
    /// The widget the game is drawn in: the render window (its own window outside single window
    /// mode), or the middle of this window before there is one.
    [[nodiscard]] QWidget* GameSurface() const;
    /// Adds the status bar's graphics choices (upscaling filter, anti-aliasing, frame generation,
    /// docked or handheld) and the graphics settings to a menu.
    void AddQuickGraphicsMenu(QMenu& menu);
    /// The PC the recommended settings are chosen for (the GPU picked in Graphics, its video
    /// memory, the RAM), and one line that describes it.
    [[nodiscard]] Settings::HostProfile RecommendedHost(QString& host_text);

    void filterBarSetChecked(bool state);
    void UpdateUITheme();
    explicit MainWindow(bool has_broken_vulkan);
    ~MainWindow() override;

    bool DropAction(QDropEvent* event);
    void AcceptDropEvent(QDropEvent* event);
    /// Whether nothing (a boot, a dialog, closing) is in the way of OpenFile.
    [[nodiscard]] bool CanOpenFile() const;
    /// Boots a game, or loads an amiibo while one runs, from a dropped or opened file.
    void OpenFile(const QString& filename);

    std::filesystem::path GetShortcutPath(QtCommon::Game::ShortcutTarget target);

signals:

    /**
     * Signal that is emitted when a new EmuThread has been created and an emulation session is
     * about to start. At this time, the core system emulation has been initialized, and all
     * emulation handles and memory should be valid.
     */
    void EmulationStarting();

    /**
     * Signal that is emitted when emulation is about to stop. At this time, the EmuThread and core
     * system emulation handles and memory are still valid, but are about become invalid.
     */
    void EmulationStopping();

    // Signal that tells widgets to update icons to use the current theme
    void UpdateThemedIcons();

    void UpdateInstallProgress();

    void AmiiboSettingsFinished(bool is_success, const std::string& name);

    void ControllerSelectorReconfigureFinished(bool is_success);

    void ErrorDisplayFinished();

    void ProfileSelectorFinishedSelection(std::optional<Common::UUID> uuid);

    void SoftwareKeyboardSubmitNormalText(Service::AM::Frontend::SwkbdResult result,
                                          std::u16string submitted_text, bool confirmed);
    void SoftwareKeyboardSubmitInlineText(Service::AM::Frontend::SwkbdReplyType reply_type,
                                          std::u16string submitted_text, s32 cursor_position);

    void WebBrowserExtractOfflineRomFS();
    void WebBrowserClosed(Service::AM::Frontend::WebExitReason exit_reason, std::string last_url);

    void SigInterrupt();
    void sizeChanged(const QSize& size);
    void positionChanged(const QPoint& pos);
    void statsUpdated(const Core::PerfStatsResults& results,
                      const VideoCore::ShaderNotify& shaders);

public slots:
    void OnLoadComplete();
    void OnExecuteProgram(std::size_t program_index);
    void OnExit();
    void OnSaveConfig();
    void AmiiboSettingsShowDialog(const Core::Frontend::CabinetParameters& parameters,
                                  std::shared_ptr<Service::NFC::NfcDevice> nfp_device);
    void AmiiboSettingsRequestExit();
    void ControllerSelectorReconfigureControllers(
        const Core::Frontend::ControllerParameters& parameters);
    void ControllerSelectorRequestExit();
    void SoftwareKeyboardInitialize(
        bool is_inline, Core::Frontend::KeyboardInitializeParameters initialize_parameters);
    void SoftwareKeyboardShowNormal();
    void SoftwareKeyboardShowTextCheck(
        Service::AM::Frontend::SwkbdTextCheckResult text_check_result,
        std::u16string text_check_message);
    void SoftwareKeyboardShowInline(Core::Frontend::InlineAppearParameters appear_parameters);
    void SoftwareKeyboardHideInline();
    void SoftwareKeyboardInlineTextChanged(Core::Frontend::InlineTextParameters text_parameters);
    void SoftwareKeyboardExit();
    void ErrorDisplayDisplayError(QString error_code, QString error_text);
    void ErrorDisplayRequestExit();
    void ProfileSelectorSelectProfile(const Core::Frontend::ProfileSelectParameters& parameters);
    void ProfileSelectorRequestExit();
    void WebBrowserOpenWebPage(const std::string& main_url, const std::string& additional_args,
                               bool is_local);
    void WebBrowserRequestExit();
    void OnAppFocusStateChanged(Qt::ApplicationState state);
    void OnTasStateChanged();

private:
    /// Updates an action's shortcut and text to reflect an updated hotkey from the hotkey registry.
    void LinkActionShortcut(QAction* action, const QString& action_name,
                            const bool tas_allowed = false);

    void InitializeWidgets();
    void InitializeDebugWidgets();
    void InitializeRecentFileMenuActions();

    void SetDefaultUIGeometry();
    void RestoreUIState();

    void ConnectWidgetEvents();
    void ConnectMenuEvents();
    /// The Customize menu (theme, accent and background colours, button shape).
    void SetupCustomizeMenu();
    /// Opens or closes the Customize panel beside the game list.
    void ToggleCustomizePanel();
    /// Makes a newly connected Switch 2 controller Player 1 when Player 1 is on the keyboard.
    void AutoAssignSwitch2Controller();
    std::string switch2_assigned; ///< The Switch 2 controller made Player 1, by its ids
    /// Shows the game details beside the games when they apply, hides them otherwise.
    void UpdateGameDetailsPanel();
    /// The User menu (menu bar and the home view's user button): pick the current user.
    void SetupUserMenu();
    void FillUserMenu(QMenu* menu);
    void SwitchUser(int index);
    void UpdateHomeUserName();
    void ApplyCustomization();
    void UpdateMenuState();

    void SetupPrepareForSleep();

    void PreventOSSleep();
    void AllowOSSleep();

    bool LoadROM(const QString& filename, Service::AM::FrontendAppletParameters params);
    void UpdateBugReportGame(u64 program_id);
    void OnStartupBugReports();
    void BootGame(const QString& filename, Service::AM::FrontendAppletParameters params,
                  StartGameType with_config = StartGameType::Normal);
    void BootGameFromList(const QString& filename, StartGameType with_config);
    void ShutdownGame();
    /// warn_player: tell the player to restart (Stop, not closing PhoenixEmu).
    void TerminateEmulationThread();
    /// After an update, shows the new build's changes from PHOENIXEMU.md once.
    void ShowWhatsNew();

    void SetDiscordEnabled(bool state);
    void LoadAmiibo(const QString& filename);

    bool SelectAndSetCurrentUser(const Core::Frontend::ProfileSelectParameters& parameters);

    /**
     * Stores the filename in the recently loaded files list.
     * The new filename is stored at the beginning of the recently loaded files list.
     * After inserting the new entry, duplicates are removed meaning that if
     * this was inserted from \a OnMenuRecentFile(), the entry will be put on top
     * and remove from its previous position.
     *
     * Finally, this function calls \a UpdateRecentFiles() to update the UI.
     *
     * @param filename the filename to store
     */
    void StoreRecentFile(const QString& filename);

    /**
     * Updates the recent files menu.
     * Menu entries are rebuilt from the configuration file.
     * If there is no entry in the menu, the menu is greyed out.
     */
    void UpdateRecentFiles();

    /**
     * If the emulation is running,
     * asks the user if he really want to close the emulator
     *
     * @return true if the user confirmed
     */
    bool ConfirmClose();
    bool ConfirmChangeGame();
    bool ConfirmForceLockedExit();
    void RequestGameExit();
    void changeEvent(QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void moveEvent(QMoveEvent* event) override;

    std::string CreateTASFramesString(
        std::array<size_t, InputCommon::TasInput::PLAYER_NUMBER> frames) const;

#ifdef __unix__
    void SetupSigInterrupts();
    static void HandleSigInterrupt(int, siginfo_t*, void*);
    void OnSigInterruptNotifierActivated();
#endif
    void SetGamemodeEnabled(bool state);

    Service::AM::FrontendAppletParameters ApplicationAppletParameters();
    Service::AM::FrontendAppletParameters LibraryAppletParameters(u64 program_id,
                                                                  Service::AM::AppletId applet_id);

private slots:
    void OnStartGame();
    void OnRestartGame();
    void OnPauseGame();
    void OnPauseContinueGame();
    void OnStopGame();
    void OnPrepareForSleep(bool prepare_sleep);
    void OnMenuReportCompatibility();
    void OnOpenModsPage();
    void OnOpenUserHandbook();

    /// Called whenever a user selects a game in the game list widget.
    void OnGameListLoadFile(QString game_path, u64 program_id);
    void OnGameListOpenFolder(u64 program_id, GameListOpenTarget target,
                              const std::string& game_path);
    void OnGameListRemoveInstalledEntry(u64 program_id, QtCommon::Game::InstalledEntryType type);
    void OnGameListRemoveFile(u64 program_id, QtCommon::Game::GameListRemoveTarget target,
                              const std::string& game_path);
    void OnGameListRemovePlayTimeData(u64 program_id);
    void OnGameListSetPlayTime(u64 program_id);
    void OnGameListDumpRomFS(u64 program_id, const std::string& game_path, DumpRomFSTarget target);
    void OnGameListVerifyIntegrity(const std::string& game_path);
    void OnGameListConvertToNup(const std::string& game_path);
    void OnGameListPrepareShaderWarm(u64 program_id, const std::string& game_path);
    void OnGameListDeleteShaderWarm(u64 program_id);
    void PrepareShaderPrecache(u64 title_id, const std::filesystem::path& game_path);
    void OnGameListExtractNup(const std::string& game_path);
    void OnGameListEditNupMetadata(const std::string& game_path);
    void OnGameListExtractMusic(const std::string& game_path);
    void OnGameListCopyTID(u64 program_id);
    void OnGameListCreateShortcut(u64 program_id, const std::string& game_path,
                                  const QtCommon::Game::ShortcutTarget target);
    void OnGameListOpenDirectory(const QString& directory);
    void OnGameListAddDirectory();
    void OnGameListShowList(bool show);
    void OnGameListOpenPerGameProperties(const std::string& file);
    void OnGameListSteamShortcut(u64 program_id, const std::string& game_path, bool add);
    void OnLinkToRyujinx(const u64& program_id);
    void OnMenuLoadFile();
    void OnMenuLoadFolder();
    void IncrementInstallProgress();
    void OnMenuInstallToNAND();
    void OnMenuRecentFile();
    void OnConfigure();
    void OnConfigureTas();
    void OnDecreaseVolume();
    void OnIncreaseVolume();
    void OnMute();
    void OnTasStartStop();
    void OnTasRecord();
    void OnTasReset();
    void OnToggleGraphicsAPI();
    void OnToggleDockedMode();
    void OnToggleQuickMenu();
    void OnToggleGpuAccuracy();
    void OnToggleAdaptingFilter();
    void OnConfigurePerGame();
    void OnLoadAmiibo();
    void OnOpenRootDataFolder();
    void OnOpenNANDFolder();
    void OnOpenSDMCFolder();
    void OnOpenModFolder();
    void OnOpenLogFolder();
    void OnVerifyInstalledContents();
    void OnInstallFirmware();
    void OnInstallFirmwareFromZIP();
    void OnInstallDecryptionKeys();
    void OnEngineGuide();
    void OnAbout();
    void OnEdenDependencies();
    void OfferRecommendedSettings();
    /// Once on a Steam Deck short of memory: the UMA frame buffer and swap size to change.
    void OfferSteamDeckTips();
    void OnApplyRecommendedSettings();
    void OnRestorePreviousSettings();
    void OnDataDialog();
    void OnOpenModStore();
    /// Lichii's Mod Store, for a game (initial_title_id) or all; true when something changed.
    bool OpenModStore(QWidget* parent, u64 initial_title_id, const std::string& file_name);
    void OnSaveSyncDialog();
    void OnShaderRecipeDialog();
    void OnAlbumDialog();
    void OnModManagerDialog(u64 program_id = 0);
    void OnQuickSleepResume();
    void OnManualCheckForUpdates();
    void OnToggleFilterBar();
    void OnToggleStatusBar();
    void OnTogglePerfOverlay();
#ifdef HAS_RESHADE
    void OnPostProcessingShaders();
#endif
    void OnGameListRefresh();
    void InitializeHotkeys();
    void ToggleFullscreen();
    bool UsingExclusiveFullscreen();
    void ShowFullscreen();
    void HideFullscreen();
    void ToggleWindowMode();
    void ResetWindowSize(u32 width, u32 height);
    void ResetWindowSize720();
    void ResetWindowSize900();
    void ResetWindowSize1080();

    void SetGameListMode(Settings::GameListMode mode);
    void SetGridView();
    void SetTreeView();
    void SetCarouselView();
    void SetSwitch2View();

    void CheckIconSize();
    void ToggleShowGameName();

    void LaunchHomeMenu();
    void LaunchSwitch2HomeMenu();
    void LaunchCustomHomeMenu();
    void LaunchFirmwareApplet(u64 program_id, std::optional<Service::NFP::CabinetMode> mode);
    void OnCreateHomeMenuDesktopShortcut();
    void OnCreateHomeMenuApplicationMenuShortcut();
    void OnCaptureScreenshot();
    /// Tools > Capture Glitch (Ctrl+G): saves what is on screen, a full dump of the frame and,
    /// with AMD frame generation, its inputs and the frame it made, to log/glitch/<time>/.
    void OnCaptureGlitch();
    /// Checks for decryption keys; `prompt` asks to install them when they are missing.
    void OnCheckFirmwareDecryption(bool prompt = true);
#ifdef __unix__
    void OnCheckGraphicsBackend();
#endif
    void OnLanguageChanged(const QString& locale);
    void OnMouseActivity();
    bool OnShutdownBegin();
    void OnShutdownBeginDialog();
    void OnEmulationStopped();
    void OnEmulationStopTimeExpired();
    void OnEmulationStopTimeout();

#ifdef ENABLE_UPDATE_CHECKER
    void OnEmulatorUpdateAvailable();
#endif
    void KeepNextendoSessionAlive();
    // When a game boots with online play on: says why nextendo.network refuses it, if it does.
    void CheckNextendoOnlineStatus();
    // When a game boots with online play on: says when the signed game catalogue doesn't accept
    // its version.
    void CheckNextendoGameVersion(u64 title_id, std::string version);
    // While a game runs: refreshes the friend list the friend service reads and sends presence.
    void UpdateNextendoSocial();
    // Pulls the Nextendo nickname and picture into the current user. Not while a game runs, as
    // the guest reads the profile.
    void SyncNextendoProfile(bool force);

private:
    void OnGameListNxTool(const std::string& game_path, void (NxTools::*tool)(const std::string&));
    void OnGameListEditNxMetadata(const std::string& game_path);
    void RemovePlayTimeData(u64 program_id);
    bool SelectRomFSDumpTarget(const FileSys::ContentProvider&, u64 program_id,
                               u64* selected_title_id, u8* selected_content_record_type);
    ContentManager::InstallResult InstallNCA(const QString& filename);
    void UpdateWindowTitle(std::string_view title_name = {}, std::string_view title_version = {},
                           std::string_view gpu_vendor = {});
    void OnApplicationChanged(u64 program_id);
    void UpdateDockedButton();
    void UpdateAPIText();
    void UpdateFilterText();
    void UpdateAAText();
    void UpdatePostShaderText();
    void UpdateFrameGenButton();
    void UpdateUpscaleButton();
    void UpdateVolumeUI();
    void UpdateStatusBar();
    void UpdateSessionTimer();
    void UpdateGPUAccuracyButton();
    void SetStatusDetails(bool shown);
    void UpdateStatusButtons();
    void UpdateUISettings();
    void UpdateInputDrivers();
    void HideMouseCursor();
    void ShowMouseCursor();
    void OpenURL(const QUrl& url);
    void LoadTranslation();
    void OpenPerGameConfiguration(u64 title_id, const std::string& file_name);
    bool CheckFirmwarePresence();
    void SetFirmwareVersion();
    void SetFPSSuffix();
    /**
     * Open (or not) the right confirm dialog based on current setting and game exit lock
     * @returns true if the player confirmed or the settings do no require it
     */
    bool ConfirmShutdownGame();

    QString GetTasStateDescription() const;
    bool CreateShortcutMessagesGUI(QWidget* parent, int imsg, const QString& game_title);

    /**
     * Mimic the behavior of QMessageBox::question but link controller navigation to the dialog
     * The only difference is that it returns a boolean.
     *
     * @returns true if buttons contains QMessageBox::Yes and the user clicks on the "Yes" button.
     */
    bool question(QWidget* parent, const QString& title, const QString& text,
                  QMessageBox::StandardButtons buttons =
                      QMessageBox::StandardButtons(QMessageBox::Yes | QMessageBox::No),
                  QMessageBox::StandardButton defaultButton = QMessageBox::NoButton);

    std::unique_ptr<Ui::MainWindow> ui;

    std::unique_ptr<DiscordRPC::DiscordInterface> discord_rpc;
    std::unique_ptr<PlayTime::PlayTimeManager> play_time_manager;
    std::shared_ptr<InputCommon::InputSubsystem> input_subsystem;

#ifdef ENABLE_UPDATE_CHECKER
    QFuture<UpdateChecker::CheckResult> update_future;
    QFutureWatcher<UpdateChecker::CheckResult> update_watcher;
#endif

    MultiplayerState* multiplayer_state = nullptr;
    bool use_recommended_mkw_settings = false;
    bool asked_recommended_mkw_settings = false;
    bool use_recommended_pokopia_settings = false;
    bool asked_recommended_pokopia_settings = false;
    bool use_recommended_hyrule_warriors_settings = false;
    bool asked_recommended_hyrule_warriors_settings = false;
    bool use_recommended_yoshi_settings = false;
    bool asked_recommended_yoshi_settings = false;
    bool use_recommended_splatoon_raiders_settings = false;
    bool asked_recommended_splatoon_raiders_settings = false;
    bool is_quick_sleeping = false;
    int pre_sleep_volume = 100;

    // PkMod native plugin loader (loads/unloads DLLs per game session)
    PkMod::PkModLoader pkmod_loader_;

    GRenderWindow* render_window = nullptr;
    GameList* game_list = nullptr;
    LoadingScreen* loading_screen = nullptr;
    QTimer shutdown_timer;
    QTimer emu_terminate_timer;
    bool shutdown_game_in_progress{};
    QTimer nextendo_session_timer;
    QFutureWatcher<Common::Nextendo::SignOutReason> nextendo_session_watcher;
    QFutureWatcher<std::optional<Common::Nextendo::OnlineStatus>> nextendo_status_watcher;
    // The profile nextendo_status_watcher checks.
    Common::UUID nextendo_status_profile;
    QFutureWatcher<std::optional<Common::Nextendo::GameCatalog>> nextendo_catalog_watcher;
    std::optional<std::pair<u64, std::string>> nextendo_version_check;
    QTimer nextendo_social_timer;
    QFutureWatcher<void> nextendo_social_watcher;
    QFutureWatcher<std::optional<Common::Nextendo::ProfilePull>> nextendo_profile_watcher;
    Common::UUID nextendo_profile_user;
    // A forced pull that has to wait for the game to stop or for the running pull.
    bool nextendo_profile_force{};
    OverlayDialog* shutdown_dialog{};
    PerformanceOverlay* perf_overlay = nullptr;
    QuickMenuOverlay* quick_menu_overlay = nullptr;
#ifdef HAS_RESHADE
    ConfigurePostProcessing* post_processing_dialog = nullptr;
#endif

    GameListPlaceholder* game_list_placeholder = nullptr;

    std::vector<VkDeviceInfo::Record> vk_device_records;

    // Status bar elements
    QLabel* message_label = nullptr;
    QLabel* shader_building_label = nullptr;
    QLabel* res_scale_label = nullptr;
    QLabel* emu_speed_label = nullptr;
    QLabel* game_fps_label = nullptr;
    QLabel* session_timer_label = nullptr;
    QPushButton* in_game_menu_button = nullptr;
    /// Tools > Capture Glitch (made in InitializeHotkeys, added to Tools in ConnectMenuEvents).
    QAction* action_capture_glitch = nullptr;
    QLabel* emu_frametime_label = nullptr;
    QLabel* tas_label = nullptr;
    QLabel* firmware_label = nullptr;
    QPushButton* gpu_accuracy_button = nullptr;
    QPushButton* renderer_status_button = nullptr;
    /// One button for the graphics choices the status bar used to show as six buttons.
    QPushButton* graphics_menu_button = nullptr;
    /// DETAILS: build 11's graphics buttons back on the bar (kept in `legacy_status_holder`
    /// while off) and the FSR button with its sizes.
    QPushButton* status_details_button = nullptr;
    QWidget* legacy_status_holder = nullptr;
    QPushButton* refresh_button = nullptr;
    QPushButton* dock_status_button = nullptr;
    QPushButton* filter_status_button = nullptr;
    QPushButton* aa_status_button = nullptr;
    QPushButton* post_shader_status_button = nullptr;
    QPushButton* frame_gen_status_button = nullptr;
    VideoCore::FrameGenState frame_gen_state{};
    QString frame_gen_idle_tag;
    QString frame_gen_idle_reason;
    u64 frame_gen_frames = 0;
    bool frame_gen_generating = false;
    /// Frames per second frame generation added in the last status bar update.
    double frame_gen_added_fps = 0.0;
    /// When frame_gen_frames was read, for the generated frames per second in the status bar.
    std::chrono::steady_clock::time_point frame_gen_sampled{};
    QPushButton* upscale_status_button = nullptr;
    QString upscale_name;        ///< "FSR 4.1.2"
    QString upscale_sizes;       ///< "960x540 to 1920x1080"
    QString upscale_idle_tag;    ///< Why it isn't upscaling, short
    QString upscale_idle_reason; ///< and in full
    u64 upscale_frames = 0;
    bool upscale_running = false;
    VolumeButton* volume_button = nullptr;
    QWidget* volume_popup = nullptr;
    QSlider* volume_slider = nullptr;
    QTimer status_bar_update_timer;
    QElapsedTimer session_timer;

    // Stores what suffix to add to the FPS counter, e.g. Unlocked.
    QString m_fpsSuffix{};

    UserDataMigrator user_data_migrator;
    std::unique_ptr<QtConfig> config;

    // Whether emulation is currently running in phoenix.
    bool emulation_running = false;
    /// "Fullscreen when a game starts" as set during a game, until the game stops.
    std::optional<bool> next_start_fullscreen;
    std::optional<CompatibilityReporting::Session> report_session;
    std::unique_ptr<BugReporter> bug_reporter;
    std::string last_launch_failure_reason;
    bool boot_in_progress = false;
    bool close_pending = false;
    // The path to the game currently running
    QString current_game_path;
    // Whether a user was set on the command line (skips UserSelector if it's forced to show up)
    bool user_flag_cmd_line = false;

    bool auto_paused = false;
    bool auto_muted = false;
#ifdef __APPLE__
    u32 sleep_assertion_id = 0;
#endif
    QTimer mouse_hide_timer;
    QTimer update_input_timer;

    QString startup_icon_theme;

    QActionGroup* game_size_actions;

    // Debugger panes
    ControllerDialog* controller_dialog = nullptr;

    QAction* actions_recent_files[max_recent_files_item];

    // stores default icon theme search paths for the platform
    QStringList default_theme_paths;

    HotkeyRegistry hotkey_registry;

    QTranslator translator;

    // Install progress dialog
    QProgressDialog* install_progress = nullptr;
    NupProgressDialog* nup_progress = nullptr;
    QFutureWatcher<FileSys::Nup::PackResult> nup_watcher;
    std::shared_ptr<std::atomic_bool> nup_cancel;
    bool nup_running{};
    QPointer<ShaderWarmDialog> shader_warm_dialog;
    NxTools* nx_tools = nullptr;
    bool nx_metadata_write_in_progress = false;
    bool mod_store_open = false; ///< The Mod Store is up: no game starts meanwhile
    std::string nup_source_path;

    // Last game booted, used for multi-process apps
    QString last_filename_booted;

    // Applets
    QtAmiiboSettingsDialog* cabinet_applet = nullptr;
    QtControllerSelectorDialog* controller_applet = nullptr;
    QtProfileSelectionDialog* profile_select_applet = nullptr;
    QDialog* error_applet = nullptr;
    QtSoftwareKeyboardDialog* software_keyboard = nullptr;
    QtNXWebEngineView* web_applet = nullptr;

    AmiiboLibraryDialog* amiibo_library = nullptr;
    CustomizePanel* customize_panel = nullptr;
    GameDetailsPanel* game_details_panel = nullptr;
    bool steam_launch = false; ///< Started from Steam: fullscreen, quit when the game stops
    /// The "Are you sure you want to close?" box while it is open (ConfirmClose).
    QPointer<QMessageBox> close_question;
    /// The Configure page OnConfigure opens on next (5 is Controls), then back to the first.
    int configure_start_page = 0;
    /// Counts the connected gamepads for the home view.
    QTimer controller_count_timer;

    // True if load file select is visible
    bool is_load_file_select_active{};

    // True if TAS recording dialog is visible
    bool is_tas_recording_dialog_active{};

#ifdef __unix__
    QSocketNotifier* sig_interrupt_notifier;
    static std::array<int, 3> sig_interrupt_fds;
#endif

    std::filesystem::path GetEdenCommand();

    void CreateShortcut(const std::string& game_path, const u64 program_id,
                        const std::string& game_title, QtCommon::Game::ShortcutTarget target,
                        std::string arguments, const bool needs_title);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
};
