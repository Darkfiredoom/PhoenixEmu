// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2026 citron Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

// Static Qt on macOS doesn't use Vulkan
// Other platforms do, and thus have conflicting VulkanMemoryAllocator symbols
#include "core/launch_params.h"
#if defined(QT_STATICPLUGIN) && !defined(__APPLE__) && !defined(_WIN32)
#undef VMA_IMPLEMENTATION
#endif

#include <array>
#include <cstdlib>
#include <ranges>
#include <QProcess>
#include <QSysInfo>
#include <boost/algorithm/string/split.hpp>
#include "common/fs/path_util.h"
#include "common/game_presets.h"
#include "common/settings.h"
#include "common/settings_enums.h"
#include "frontend_common/settings_generator.h"
#include "render/performance_overlay.h"
#include "render/screenshot.h"
#include "render/quick_menu_overlay.h"
#ifdef HAS_RESHADE
#include "configuration/configure_post_processing.h"
#include "video_core/post_processing/fx_preset.h"
#endif
#include "updater/update_dialog.h"

#include "common/fs/ryujinx_compat.h"
#include "main_window.h"
#include "network/network.h"
#include "qt_common/discord/discord.h"
#include "ui_main.h"

// Other Phoenix stuff //
#include "debugger/console.h"
#include "debugger/controller.h"

#include "about_dialog.h"
#include "data_dialog.h"
#include "save_recovery_dialog.h"
#include "save_sync_dialog.h"
#include "shader_recipe_dialog.h"
#include "album_dialog.h"
#include "mod_manager_dialog.h"
#include "nx2_switches_dialog.h"
#include "pipeline_visualizer_dialog.h"
#include "deps_dialog.h"
#include "install_dialog.h"

#include "bootmanager.h"
#include "loading_screen.h"
#include "qt_common/util/vk.h"
#include "ryujinx_dialog.h"
#include "set_play_time_dialog.h"
#include "util/util.h"
#include "phoenix/util/rounded_popups.h"
#include "phoenix/util/phoenix_theme.h"
#include "phoenix/util/menu_sounds.h"
#include "phoenix/util/fit_window.h"
#include "phoenix/game/game_list.h"
#include "phoenix/controllers_dialog.h"
#include "phoenix/customize_panel.h"
#include "phoenix/game_details_panel.h"
#include "phoenix/steam_shortcuts.h"
#include "phoenix/mod_store/mod_store_dialog.h"
#include "qt_common/game_list/game_list_p.h"
#include "phoenix/music_extract_dialog.h"
#include "phoenix/switch2_controllers_dialog.h"
#include "input_common/drivers/switch2.h"
#include "input_common/main.h"
#include "phoenix/nup_dialogs.h"
#include "phoenix/recommended_settings_dialog.h"
#include "phoenix/automatic_reports_dialog.h"
#include "phoenix/bug_reporter.h"
#include "phoenix/sent_reports.h"
#include "phoenix/shader_warm_dialog.h"
#include "video_core/nx2_precompile.h"
#include "video_core/nx2_stutter_trace.h"
#include "video_core/pipeline_cache_files.h"
#include "video_core/shader_warm/shader_warm_builder.h"
#ifdef LICHII_NX_TOOLS
#include "core/file_sys/registered_cache.h"
#include "phoenix/nx_tools.h"
#endif

#include "amiibo_library.h"
#include "applets/qt_amiibo_settings.h"
#include "applets/qt_controller.h"
#include "applets/qt_error.h"
#include "applets/qt_home_menu.h"
#include "applets/qt_profile_select.h"
#include "applets/qt_software_keyboard.h"
#include "applets/qt_web_browser.h"

#include "configuration/configure_dialog.h"
#include "configuration/configure_input.h"
#include "configuration/configure_network.h"
#include "configuration/configure_per_game.h"
#include "configuration/configure_tas.h"

#include "util/clickable_label.h"
#include "util/controller_navigation.h"
#include "util/overlay_dialog.h"

#include "multiplayer/state.h"

// Qt Stuff //
#define QT_NO_OPENGL

#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
#include <QStyleHints>
#endif

#include <QActionGroup>
#include <QCheckBox>
#include <QDialog>
#include <QFontDatabase>
#include <QListWidget>
#include <QTabWidget>
#include <QDialogButtonBox>
#include <QLabel>
#include <QMessageBox>
#include <QButtonGroup>
#include <QHBoxLayout>
#include <QTextBrowser>
#include <QVBoxLayout>
#include <QClipboard>
#include <QDesktopServices>
#include <QColorDialog>
#include <QPainter>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QGuiApplication>
#include <QImage>
#include <QInputDialog>
#include <QMimeData>
#include <QPalette>
#include <QProgressDialog>
#include <QScreen>
#include <QShortcut>
#include <QStatusBar>
#include <QStyleOptionButton>
#include <QStylePainter>
#include <QtConcurrentRun>

#ifdef __APPLE__
#include "util/macos_sleep.h"
#endif

// Qt Common //
#include "qt_common/config/shared_translation.h"
#include "qt_common/config/uisettings.h"

#include "qt_common/abstract/frontend.h"

#include "qt_common/qt_common.h"
#include "qt_common/qt_string_lookup.h"

#include "qt_common/util/content.h"
#include "qt_common/util/fs.h"
#include "qt_common/util/meta.h"
#include "qt_common/util/mod.h"
#include "qt_common/util/path.h"

#include "qt_common/render/emu_thread.h"

// These are wrappers to avoid the calls to CreateDirectory and CreateFile because of the Windows
// defines.
static FileSys::VirtualDir VfsFilesystemCreateDirectoryWrapper(const std::string& path,
                                                               FileSys::OpenMode mode) {
    return QtCommon::vfs->CreateDirectory(path, mode);
}

static FileSys::VirtualFile VfsDirectoryCreateFileWrapper(const FileSys::VirtualDir& dir,
                                                          const std::string& path) {
    return dir->CreateFile(path);
}

// Frontend //
#include "frontend_common/play_time_manager.h"

#ifdef ENABLE_UPDATE_CHECKER
#include "frontend_common/update_checker.h"
#include "frontend_common/update_installer.h"
#endif

// Common //
#include "common/fs/fs.h"
#include "common/logging.h"
#include "common/memory_detect.h"
#include "common/nextendo.h"
#include "common/nextendo_switch2.h"
#include "common/npln_patch_catalog.h"
#include "common/scm_rev.h"

#include <filesystem>
#include <fstream>
#include "common/scope_exit.h"
#include "common/string_util.h"

#ifdef ARCHITECTURE_x86_64
#include "common/cpu_features.h"
#endif

// Core //
#include "core/frontend/applets/general.h"
#include "core/frontend/applets/mii_edit.h"
#include "core/frontend/applets/software_keyboard.h"

#include "core/hle/kernel/k_process.h"
#include "core/hle/service/acc/nextendo_id_token.h"
#include "core/hle/service/acc/profile_manager.h"
#include "core/hle/service/am/applet_manager.h"
#include "core/hle/service/am/frontend/applet_web_browser_types.h"
#include "core/hle/service/bcat/backend/nextendo.h"

#include "core/file_sys/card_image.h"
#include "core/file_sys/common_funcs.h"
#include "core/file_sys/nup_writer.h"
#include "core/file_sys/romfs.h"
#include "core/file_sys/savedata_factory.h"
#include "core/loader/nx.h"

#include "core/tools/renderdoc.h"

#include "core/perf_stats.h"

#include "core/crypto/key_manager.h"

// Input //
#include "hid_core/frontend/emulated_controller.h"
#include "hid_core/hid_core.h"
#include "input_common/drivers/virtual_amiibo.h"

// Video Core //
#include "video_core/gpu.h"
// The status bar's shader count (vulkan_pipeline_binary_cache.h). Declared here: that header
// brings in Vulkan's X11 headers on Linux, whose macros (KeyPress, None, Bool...) break Qt's.
namespace Vulkan::PipelineBinaryCache {
[[nodiscard]] int PipelinesCompiling();
} // namespace Vulkan::PipelineBinaryCache
#include "video_core/nx2_debug_control.h"
#include "video_core/renderer_base.h"
#include "video_core/shader_notify.h"

#include <SDL3/SDL.h>

#include <boost/container/flat_set.hpp>

// Platform stuff //
#include <boost/container/flat_set.hpp>

#ifdef __APPLE__
#include <unistd.h> // for chdir
#endif

#ifdef __unix__

#include <csignal>
#include <QSocketNotifier>
#include <sys/socket.h>
#include "qt_common/gui_settings.h"

#endif

#include "qt_common/gamemode.h"

#ifdef _WIN32
#include "common/windows/timer_resolution.h"
#include "core/core_timing.h"

#include <QPlatformSurfaceEvent>
#include <QSettings>
#include <dwmapi.h>
#include <windows.h>
#ifdef _MSC_VER
#pragma comment(lib, "Dwmapi.lib")
#endif

static inline void ApplyWindowsTitleBarDarkMode(HWND hwnd, bool enabled) {
    if (!hwnd)
        return;
    BOOL val = enabled ? TRUE : FALSE;
    // 20 = Win11/21H2+
    if (SUCCEEDED(DwmSetWindowAttribute(hwnd, 20, &val, sizeof(val)))) {
        // Windows 11: the title strip in the Ember header's colours instead of Windows' grey,
        // its text gold and the frame an ember line (35, 36, 34: caption, text, border colour).
        const auto colorref = [](const QColor& color) {
            return static_cast<COLORREF>(RGB(color.red(), color.green(), color.blue()));
        };
        const COLORREF caption = enabled ? colorref(PhoenixTheme::Recolor(QColor(0x17, 0x11, 0x0C)))
                                         : 0xFFFFFFFF; // DWMWA_COLOR_DEFAULT
        const COLORREF text = enabled ? colorref(PhoenixTheme::Recolor(QColor(0xFF, 0xC8, 0x3D)))
                                      : 0xFFFFFFFF;
        const COLORREF border = enabled ? colorref(PhoenixTheme::Recolor(QColor(0x8A, 0x4A, 0x22)))
                                        : 0xFFFFFFFF;
        DwmSetWindowAttribute(hwnd, 35, &caption, sizeof(caption));
        DwmSetWindowAttribute(hwnd, 36, &text, sizeof(text));
        DwmSetWindowAttribute(hwnd, 34, &border, sizeof(border));
        return;
    }
    // 19 = pre-21H2
    DwmSetWindowAttribute(hwnd, 19, &val, sizeof(val));
}

static inline void ApplyDarkToTopLevel(QWidget* w, bool on) {
    if (!w || !w->isWindow())
        return;
    ApplyWindowsTitleBarDarkMode(reinterpret_cast<HWND>(w->winId()), on);
}

namespace {
struct TitlebarFilter final : QObject {
    bool dark;
    explicit TitlebarFilter(bool is_dark) : QObject(qApp), dark(is_dark) {}

    void setDark(bool is_dark) {
        dark = is_dark;
    }

    void onFocusChanged(QWidget*, QWidget* now) {
        if (now)
            ApplyDarkToTopLevel(now->window(), dark);
    }

    bool eventFilter(QObject* obj, QEvent* ev) override {
        if (auto* w = qobject_cast<QWidget*>(obj)) {
            switch (ev->type()) {
            case QEvent::WinIdChange:
            case QEvent::Show:
            case QEvent::ShowToParent:
            case QEvent::WindowStateChange:
            case QEvent::ZOrderChange:
                ApplyDarkToTopLevel(w, dark);
                break;
            default:
                break;
            }
        }
        return QObject::eventFilter(obj, ev);
    }
};

static TitlebarFilter* g_filter = nullptr;
static QMetaObject::Connection g_focusConn;

} // namespace

static void ApplyGlobalDarkTitlebar(bool is_dark) {
    if (!g_filter) {
        g_filter = new TitlebarFilter(is_dark);
        qApp->installEventFilter(g_filter);
        g_focusConn = QObject::connect(qApp, &QApplication::focusChanged, g_filter,
                                       &TitlebarFilter::onFocusChanged);
    } else {
        g_filter->setDark(is_dark);
    }
    for (QWidget* w : QApplication::topLevelWidgets())
        ApplyDarkToTopLevel(w, is_dark);
}

static void RemoveTitlebarFilter() {
    if (!g_filter)
        return;
    qApp->removeEventFilter(g_filter);
    QObject::disconnect(g_focusConn);
    g_filter->deleteLater();
    g_filter = nullptr;
}

#endif

#ifdef PHOENIX_CRASH_DUMPS
#include "phoenix/breakpad.h"
#endif

using namespace Common::Literals;

#include "qt_common/discord/discord.h"

#ifdef USE_DISCORD_PRESENCE
#include "qt_common/discord/discord_impl.h"
#endif

#ifdef QT_STATICPLUGIN
#include <QtPlugin>

#if defined(_WIN32) && !defined(_MSC_VER)
Q_IMPORT_PLUGIN(QWindowsIntegrationPlugin);
#elif defined(__APPLE__)
Q_IMPORT_PLUGIN(QCocoaIntegrationPlugin)
#endif

#endif

#ifdef _WIN32
#include <windows.h>
extern "C" {
// tells Nvidia and AMD drivers to use the dedicated GPU by default on laptops with switchable
// graphics
__declspec(dllexport) unsigned long NvOptimusEnablement = 0x00000001;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif

constexpr int default_mouse_hide_timeout = 2500;
constexpr int default_input_update_timeout = 1;
// Without a running game the input drivers only serve menus and hotplug.
constexpr int idle_input_update_timeout = 16;
constexpr int EmuThreadStopTimeoutMs = 30'000;

constexpr size_t CopyBufferSize = 1_MiB;

/**
 * "Callouts" are one-time instructional messages shown to the user. In the config settings, there
 * is a bitfield "callout_flags" options, used to track if a message has already been shown to the
 * user. This is 32-bits - if we have more than 32 callouts, we should retire and recycle old ones.
 */
enum class CalloutFlag : uint32_t {
    DRDDeprecation = 0x2,
};

const int MainWindow::max_recent_files_item;

namespace {

constexpr std::array<std::pair<u32, const char*>, 5> default_game_icon_sizes{
    std::make_pair(0, QT_TRANSLATE_NOOP("MainWindow", "None")),
    std::make_pair(32, QT_TRANSLATE_NOOP("MainWindow", "Small (32x32)")),
    std::make_pair(64, QT_TRANSLATE_NOOP("MainWindow", "Standard (64x64)")),
    std::make_pair(128, QT_TRANSLATE_NOOP("MainWindow", "Large (128x128)")),
    std::make_pair(256, QT_TRANSLATE_NOOP("MainWindow", "Full Size (256x256)")),
};

QString GetTranslatedGameIconSize(size_t index) {
    return QCoreApplication::translate("MainWindow", default_game_icon_sizes[index].second);
}

// After citron-nextendo's NextendoController::ApplyProfileName and WriteProfileAvatar. False when
// the picture couldn't be saved.
bool WriteNextendoProfile(Service::Account::ProfileManager& manager, const Common::UUID& user,
                          const Common::Nextendo::ProfilePull& pull) {
    Service::Account::ProfileBase profile{};
    if (!manager.GetProfileBase(user, profile)) {
        return true;
    }
    const auto username = reinterpret_cast<const char*>(profile.username.data());
    const std::string nickname =
        Common::Nextendo::ProfileNickname(pull.nickname, profile.username.size());
    if (!nickname.empty() && nickname != Common::StringFromFixedZeroTerminatedBuffer(
                                             username, profile.username.size())) {
        profile.username.fill(0);
        std::ranges::copy(nickname, profile.username.begin());
        manager.SetProfileBase(user, profile);
        manager.WriteUserSaveFile();
        LOG_INFO(Frontend, "Took the Nextendo nickname for the current user");
    }
    if (!pull.avatar) {
        return true;
    }
    QImage image;
    if (!image.loadFromData(reinterpret_cast<const uchar*>(pull.avatar->data()),
                            static_cast<int>(pull.avatar->size()))) {
        LOG_WARNING(Frontend, "nextendo.network sent a profile picture Lichii can't read");
        return true;
    }
    constexpr int size = 256;
    image = image.scaled(size, size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    image = image.copy((image.width() - size) / 2, (image.height() - size) / 2, size, size);
    const auto path = QString::fromStdString(Common::FS::PathToUTF8String(
        Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) /
        fmt::format("system/save/8000000000000010/su/avators/{}.jpg", user.FormattedString())));
    if (!QDir{}.mkpath(QFileInfo{path}.absolutePath()) || !image.save(path, "JPEG", 100)) {
        LOG_WARNING(Frontend, "Could not save the Nextendo profile picture");
        return false;
    }
    LOG_INFO(Frontend, "Took the Nextendo profile picture for the current user");
    return true;
}

} // namespace

#ifndef _WIN32
// TODO(crueter): carboxyl does this, is it needed in qml?
inline static bool isDarkMode() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    const auto scheme = QGuiApplication::styleHints()->colorScheme();
    return scheme == Qt::ColorScheme::Dark;
#else
    const QPalette defaultPalette;
    const auto text = defaultPalette.color(QPalette::WindowText);
    const auto window = defaultPalette.color(QPalette::Window);
    return text.lightness() > window.lightness();
#endif // QT_VERSION
}
#endif // _WIN32


static BugReporter::Answer AutomaticReportsAnswer() {
    return {.on = UISettings::values.automatic_reports.GetValue(),
            .knows_numbers = UISettings::values.automatic_reports_numbers_told.GetValue()};
}

MainWindow::MainWindow(bool has_broken_vulkan)
    : ui{std::make_unique<Ui::MainWindow>()},
      input_subsystem{std::make_shared<InputCommon::InputSubsystem>()}, user_data_migrator{this} {
    QtCommon::Init(this);
    // Every window and dialog fits the screen it opens on (small screens, high display scale).
    FitWindow::Install();
    // Menus, dropdown lists and tooltips: only their rounded shape, no square box behind it.
    RoundedPopups::Install();
    // Menu sounds: the hum plays while the game list shows and no game runs or loads.
    new MenuSounds(
        [this] {
            return !emulation_running && game_list != nullptr && game_list->isVisible() &&
                   !isMinimized() && (loading_screen == nullptr || !loading_screen->isVisible());
        },
        // The picked game's music: on the home screen, and while a game loads (shaders).
        [this] {
            const bool loading = loading_screen != nullptr && loading_screen->isVisible();
            const bool home = !emulation_running && game_list != nullptr &&
                              game_list->isVisible() && !isMinimized();
            return loading || home;
        },
        this);
    // PHOENIXEMU_LIST_ROMFS=<game file> (test): writes the game's RomFS files and sizes to
    // PHOENIXEMU_LIST_ROMFS_OUT, then closes (to find a game's music).
    if (const QByteArray list = qgetenv("PHOENIXEMU_LIST_ROMFS"); !list.isEmpty()) {
        QTimer::singleShot(1500, this, [this, game = QString::fromUtf8(list)] {
            const auto loader = Loader::GetLoader(
                *QtCommon::system,
                QtCommon::vfs->OpenFile(game.toStdString(), FileSys::OpenMode::Read));
            FileSys::VirtualFile image;
            if (loader) {
                loader->ReadRomFS(image);
            }
            const auto root = image ? FileSys::ExtractRomFS(image) : nullptr;
            std::string listing;
            std::function<void(const FileSys::VirtualDir&, const std::string&)> walk =
                [&](const FileSys::VirtualDir& dir, const std::string& prefix) {
                    for (const auto& file : dir->GetFiles()) {
                        listing += fmt::format("{}\t{}{}\n", file->GetSize(), prefix,
                                               file->GetName());
                    }
                    for (const auto& sub : dir->GetSubdirectories()) {
                        walk(sub, prefix + sub->GetName() + "/");
                    }
                };
            // PHOENIXEMU_ROMFS_FILE=<path in the RomFS>: that file's bytes instead.
            if (const QByteArray one = qgetenv("PHOENIXEMU_ROMFS_FILE"); root && !one.isEmpty()) {
                if (const auto file = root->GetFileRelative(one.toStdString())) {
                    const auto bytes = file->ReadAllBytes();
                    listing.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
                }
            } else if (root) {
                walk(root, "");
            }
            QFile out(QString::fromUtf8(qgetenv("PHOENIXEMU_LIST_ROMFS_OUT")));
            if (out.open(QIODevice::WriteOnly)) {
                out.write(listing.data(), static_cast<qint64>(listing.size()));
            }
            LOG_INFO(Frontend, "RomFS list: loader {}, image {}, {} bytes of listing",
                     loader != nullptr, image != nullptr, listing.size());
            close();
        });
    }
    // PHOENIXEMU_DIALOG_SHOT=<png> (test): opens Configure, saves a picture of it, closes it.
    // PHOENIXEMU_DIALOG_SHOT_OPEN=recommended opens the "Find Best Settings" question instead,
    // =properties:<game file> that game's Properties. PHOENIXEMU_DIALOG_SHOT_PAGE=<text> first
    // selects the list entry or tab with that text (a page of Configure, say "Graphics").
    if (const QByteArray shot = qgetenv("PHOENIXEMU_DIALOG_SHOT"); !shot.isEmpty()) {
        QTimer::singleShot(4000, this, [this, path = QString::fromUtf8(shot)] {
            const QString page = QString::fromUtf8(qgetenv("PHOENIXEMU_DIALOG_SHOT_PAGE"));
            if (!page.isEmpty()) {
                QTimer::singleShot(1500, this, [page] {
                    QWidget* const dialog = QApplication::activeModalWidget();
                    if (dialog == nullptr) {
                        return;
                    }
                    for (QListWidget* const list : dialog->findChildren<QListWidget*>()) {
                        const auto items = list->findItems(page, Qt::MatchFixedString);
                        if (!items.isEmpty()) {
                            list->setCurrentItem(items.front());
                        }
                    }
                    for (QTabWidget* const tabs : dialog->findChildren<QTabWidget*>()) {
                        for (int index = 0; index < tabs->count(); ++index) {
                            if (tabs->tabText(index).remove(QLatin1Char('&')) == page) {
                                tabs->setCurrentIndex(index);
                            }
                        }
                    }
                });
            }
            QTimer::singleShot(page.isEmpty() ? 2500 : 3500, this, [path] {
                if (QWidget* const dialog = QApplication::activeModalWidget()) {
                    const bool saved = dialog->grab().save(path);
                    LOG_INFO(Frontend, "Dialog shot: {}x{} at {},{} minimum {}x{} saved={}",
                             dialog->width(), dialog->height(), dialog->x(), dialog->y(),
                             dialog->minimumWidth(), dialog->minimumHeight(), saved);
                    dialog->close();
                }
            });
            const QString open = QString::fromUtf8(qgetenv("PHOENIXEMU_DIALOG_SHOT_OPEN"));
            if (open == QStringLiteral("menu")) {
                // A menu, opened over the window: its picture shows whether its corners are
                // see-through (RoundedPopups).
                ui->menu_Emulation->popup(mapToGlobal(QPoint(60, 40)));
                QTimer::singleShot(1500, this, [this, path] {
                    const bool saved = ui->menu_Emulation->grab().save(path);
                    LOG_INFO(Frontend, "Dialog shot: menu saved={} translucent={}", saved,
                             ui->menu_Emulation->testAttribute(Qt::WA_TranslucentBackground));
                    ui->menu_Emulation->close();
                    close();
                });
                return;
            }
            if (open == QStringLiteral("main")) {
                // The main window itself (game list, status bar), then close the app.
                QTimer::singleShot(1500, this, [this, path] {
                    const bool saved = grab().save(path);
                    LOG_INFO(Frontend, "Dialog shot: main window {}x{} saved={}", width(),
                             height(), saved);
                    close();
                });
                return;
            }
            if (open == QStringLiteral("recommended")) {
                OnApplyRecommendedSettings();
            } else if (open.startsWith(QStringLiteral("properties:"))) {
                OnGameListOpenPerGameProperties(open.mid(11).toStdString());
            } else {
                OnConfigure();
            }
        });
    }

    Common::FS::CreateEdenPaths();
    this->config = std::make_unique<QtConfig>();

    Common::Log::Filter filter;
    filter.ParseFilterString(Settings::values.log_filter.GetValue());
    Common::Log::SetGlobalFilter(filter);

    if (user_data_migrator.migrated) {
        // Sort-of hack whereby we only move the old dir if it's a subfolder of the user dir

        using namespace Common::FS;

        static constexpr const std::array<const EdenPath, 4> paths = {
            EdenPath::NANDDir, EdenPath::SDMCDir, EdenPath::DumpDir, EdenPath::LoadDir};

        for (const EdenPath& path : paths) {
            std::string str_path = Common::FS::GetEdenPathString(path);
            if (str_path.starts_with(user_data_migrator.selected_emu.get_user_dir())) {
                boost::replace_all(
                    str_path, user_data_migrator.selected_emu.lower_name().toStdString(), "eden");
                Common::FS::SetEdenPath(path, str_path);
            }
        }
    }

#ifdef __unix__
    SetupSigInterrupts();
#endif

    SetGamemodeEnabled(UISettings::values.enable_gamemode.GetValue());

    // Once per profile: a config saved before the redesign kept its old home layout, list mode
    // or theme, so the new screens never showed (a Steam Deck kept the old ones). They are
    // switched on once; anything the player picks afterwards stays.
    if (!UISettings::values.redesign_introduced.GetValue()) {
        UISettings::values.carousel_layout = 3; // the Library
        UISettings::values.game_list_mode = Settings::GameListMode::CarouselView;
        UISettings::values.theme = std::string("phoenix");
        UISettings::values.redesign_introduced = true;
        LOG_INFO(Frontend, "Redesign switched on for this profile: the Library home and the "
                           "PhoenixEmu theme");
    }

    UISettings::RestoreWindowState(config);

    LoadTranslation();
    FrontendCommon::GenerateSettings();

    setAcceptDrops(true);
    ui->setupUi(this);
    statusBar()->hide();

    startup_icon_theme = QIcon::themeName();
    // fallback can only be set once, colorful theme icons are okay on both light/dark
    QIcon::setFallbackThemeName(QStringLiteral("colorful"));
    QIcon::setFallbackSearchPaths(QStringList(QStringLiteral(":/icons")));

    default_theme_paths = QIcon::themeSearchPaths();
    UpdateUITheme();

    SetDiscordEnabled(UISettings::values.enable_discord_presence.GetValue());
    discord_rpc->Update();

    play_time_manager = std::make_unique<PlayTime::PlayTimeManager>();

    InitializeWidgets();
    InitializeDebugWidgets();
    InitializeRecentFileMenuActions();
    InitializeHotkeys();

    bug_reporter = std::make_unique<BugReporter>(*QtCommon::system, this, AutomaticReportsAnswer(),
                                                 BugReports::Channel() == "nightly");
    bug_reporter->may_show_news = [this] { return !emulation_running && !boot_in_progress; };
    connect(bug_reporter.get(), &BugReporter::NumbersTold, this,
            [this] { config->SaveAutomaticReportsNumbersTold(); });

    SetDefaultUIGeometry();
    RestoreUIState();

    ConnectMenuEvents();

    // Quitting is the main window's decision (closeEvent ends with quit()): with Qt's default, the
    // last visible window closing (a dialog in front of a fullscreen game, the main window hidden)
    // ended the event loop with the game still running, and tearing the window down under it
    // crashed (a Steam Deck log: "Exit chosen", then SIGSEGV with no "Shutdown:" lines).
    QApplication::setQuitOnLastWindowClosed(false);
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] {
        if (emulation_running) {
            LOG_WARNING(Frontend, "Quitting with the game still running: stopping it first");
            ShutdownGame();
        }
    });
    ConnectWidgetEvents();

    QtCommon::SetupHID();
    controller_dialog->refreshConfiguration();

    UpdateWindowTitle();

    show();
    ShowWhatsNew();
    QTimer::singleShot(0, this, &MainWindow::OnStartupBugReports);

#ifdef ENABLE_UPDATE_CHECKER
    if (UISettings::values.check_for_updates) {
        update_future = QtConcurrent::run([]() { return UpdateChecker::Check(); });
        update_watcher.connect(&update_watcher, &QFutureWatcher<QString>::finished, this,
                               &MainWindow::OnEmulatorUpdateAvailable);
        update_watcher.setFuture(update_future);
    }
#endif

    connect(&nextendo_session_watcher,
            &QFutureWatcher<Common::Nextendo::SignOutReason>::finished, this, [this] {
                QString why;
                switch (nextendo_session_watcher.result()) {
                case Common::Nextendo::SignOutReason::None:
                    return;
                case Common::Nextendo::SignOutReason::SessionExpired:
                    why = tr("Your Nextendo session expired, so Lichii signed you out.");
                    break;
                case Common::Nextendo::SignOutReason::SessionRevoked:
                    why = tr("Your session was ended on nextendo.network, so Lichii signed you "
                             "out.");
                    break;
                case Common::Nextendo::SignOutReason::MissingScope:
                    why = tr("Your Nextendo sign-in didn't allow online play, so Lichii signed "
                             "you out.");
                    break;
                }
                QMessageBox::warning(this, tr("Signed out of Nextendo"),
                                     why + QLatin1Char(' ') +
                                         tr("Sign in again in Configure > Network."));
            });
    connect(&nextendo_status_watcher,
            &QFutureWatcher<std::optional<Common::Nextendo::OnlineStatus>>::finished, this, [this] {
                // A reply for the user before a profile switch isn't this user's, and the check
                // a game booted on the new profile meanwhile waited for this one.
                if (nextendo_status_profile !=
                    Service::Account::Nextendo::CurrentProfile(*QtCommon::system)) {
                    CheckNextendoOnlineStatus();
                    return;
                }
                const auto status = nextendo_status_watcher.result();
                QString message;
                if (!Common::Nextendo::LoadAccount(nextendo_status_profile)) {
                    message = tr("Nextendo online play is on, but you aren't signed in. Sign in "
                                 "in Configure > Network.");
                } else if (status && !status->allow) {
                    LOG_WARNING(Frontend, "nextendo.network refuses online play: {}",
                                status->reason);
                    message = ConfigureNetwork::OnlineRefusal(status->reason);
                }
                if (!message.isEmpty()) {
                    statusBar()->showMessage(message, 30000);
                }
            });
    connect(&nextendo_catalog_watcher,
            &QFutureWatcher<std::optional<Common::Nextendo::GameCatalog>>::finished, this, [this] {
                const auto catalog = nextendo_catalog_watcher.result();
                const auto check = std::exchange(nextendo_version_check, std::nullopt);
                if (!check) {
                    return;
                }
                // Switch 2 titles are checked without the catalogue, which doesn't list them.
                const auto verdict = Common::Nextendo::CheckGameVersion(
                    catalog.value_or(Common::Nextendo::GameCatalog{}), check->first, check->second);
                if (!verdict || verdict->kind == Common::Nextendo::VersionVerdict::Kind::Accepted) {
                    const auto account = Common::Nextendo::LoadAccount(
                        Service::Account::Nextendo::CurrentProfile(*QtCommon::system));
                    if (account &&
                        !Common::Nextendo::MissingSwitch2Scope(check->first, *account).empty()) {
                        statusBar()->showMessage(
                            tr("This game plays online through NextRupees. Sign in to Nextendo "
                               "again in Configure > Network and allow it, then turn on Online "
                               "play on the NextRupees page of the Nextendo App."),
                            30000);
                    }
                    return;
                }
                statusBar()->showMessage(
                    verdict->kind == Common::Nextendo::VersionVerdict::Kind::Disabled
                        ? tr("Nextendo doesn't offer online play for this game right now.")
                        : tr("This version of the game can't play online on Nextendo. Update it "
                             "to %1.")
                              .arg(QString::fromStdString(verdict->recommended)),
                    30000);
            });
    connect(&nextendo_session_timer, &QTimer::timeout, this, &MainWindow::KeepNextendoSessionAlive);
    connect(&nextendo_social_timer, &QTimer::timeout, this, &MainWindow::UpdateNextendoSocial);
    connect(&nextendo_profile_watcher,
            &QFutureWatcher<std::optional<Common::Nextendo::ProfilePull>>::finished, this, [this] {
                const auto pull = nextendo_profile_watcher.result();
                // Asked for while this pull ran, for another user or a new sign-in.
                const bool pending = nextendo_profile_force;
                if (pull && Common::Nextendo::OnlinePlayActive() &&
                    Settings::values.nextendo_sync_profile.GetValue()) {
                    // A game that booted meanwhile reads the profile: write it once the game stops.
                    if (QtCommon::system->IsPoweredOn() ||
                        !WriteNextendoProfile(QtCommon::system->GetProfileManager(),
                                              nextendo_profile_user, *pull)) {
                        nextendo_profile_force = true;
                    }
                }
                if (pending) {
                    SyncNextendoProfile(false);
                }
            });

    // Setup content providers.
    QtCommon::SetupContentProviders();

    // Gen keys if necessary
    OnCheckFirmwareDecryption(false);

#ifdef __unix__
    OnCheckGraphicsBackend();
#endif

    // The config decides which NAND holds the users, so they are read again now that it is loaded.
    QtCommon::system->GetProfileManager().ResetUserSaveFile();
    SaveRecoveryDialog::Run(this);

    if (Settings::values.use_dev_keys.GetValue()) {
        Core::Crypto::KeyManager::Instance().ReloadKeys();
    }
    game_list->PopulateAsync(UISettings::values.game_dirs);

    // Set up game list mode checkboxes.
    SetGameListMode(UISettings::values.game_list_mode.GetValue());

    // make sure menubar has the arrow cursor instead of inheriting from this
    ui->menubar->setCursor(QCursor());
    statusBar()->setCursor(QCursor());

    mouse_hide_timer.setInterval(default_mouse_hide_timeout);
    connect(&mouse_hide_timer, &QTimer::timeout, this, &MainWindow::HideMouseCursor);
    connect(ui->menubar, &QMenuBar::hovered, this, &MainWindow::ShowMouseCursor);

    update_input_timer.setInterval(idle_input_update_timeout);
    connect(&update_input_timer, &QTimer::timeout, this, &MainWindow::UpdateInputDrivers);
    update_input_timer.start();

    if (has_broken_vulkan) {
        UISettings::values.has_broken_vulkan = true;

        QMessageBox::warning(this, tr("Broken Vulkan Installation Detected"),
                             tr("Vulkan initialization failed during boot."));

        renderer_status_button->setDisabled(true);
        renderer_status_button->setChecked(false);
    } else {
        VkDeviceInfo::PopulateRecords(vk_device_records, this->window()->windowHandle());
    }

    // On macOS, SDL video would pump AppKit events alongside Qt and disrupt native menus.
#if !defined(_WIN32) && !defined(__APPLE__)
    SDL_InitSubSystem(SDL_INIT_VIDEO);

    // Set a screensaver inhibition reason string. Currently passed to DBus by SDL and visible to
    // the user through their desktop environment.
    //: TRANSLATORS: This string is shown to the user to explain why PhoenixEmu needs to prevent the
    //: computer from sleeping
    QByteArray wakelock_reason = tr("Running a game").toUtf8();
    SDL_SetHint(SDL_HINT_SCREENSAVER_INHIBIT_ACTIVITY_NAME, wakelock_reason.data());

    // SDL disables the screen saver by default, and setting the hint
    // SDL_HINT_VIDEO_ALLOW_SCREENSAVER doesn't seem to work, so we just enable the screen saver
    // for now.
    SDL_EnableScreenSaver();
#endif

    SetupPrepareForSleep();

    // Some moron added a race condition to the status bar
    // so now we have to make this completely unnecessary call
    // to prevent the UI from blowing up.
    UpdateUITheme();

    std::optional<Core::LaunchParams> launch;
    if (QStringList args = QApplication::arguments(); args.size() >= 2) {
        QList<QByteArray> qba{};
        for (auto const& e : args)
            qba.push_back(e.toUtf8());
        std::vector<char*> args_cstr{};
        for (auto& e : qba)
            args_cstr.push_back(e.data());

        launch =
            Core::ParseLaunchParams(*QtCommon::system, args_cstr.size(), args_cstr.data(), nullptr);
    }

    // Once FixProfiles has read the configured NAND and -u may have picked another user.
    Common::Nextendo::MigrateAccountFile(
        Service::Account::Nextendo::CurrentProfile(*QtCommon::system));
    // A default user made for an unreadable profiles.dat would make every account an orphan.
    auto& profile_manager = QtCommon::system->GetProfileManager();
    auto orphans =
        profile_manager.UserSaveFileRead()
            ? Common::Nextendo::OrphanAccounts(profile_manager.FindExistingProfileUUIDs())
            : std::vector<Common::UUID>{};
    std::erase_if(orphans, [kept = Settings::values.nextendo_kept_accounts.GetValue()](
                               const Common::UUID& profile) {
        return kept.find(profile.FormattedString()) != std::string::npos;
    });
    if (!orphans.empty()) {
        const auto answer = QMessageBox::question(
            this, tr("Nextendo Sign-ins"),
            tr("Lichii found Nextendo sign-ins for %n profile(s) this NAND doesn't have. Profiles "
               "deleted in an older build left theirs behind.\n\nRemove and sign out those "
               "sign-ins? Keep them if the profiles are in another NAND folder.",
               "", static_cast<int>(orphans.size())));
        if (answer == QMessageBox::Yes) {
            for (const auto& profile : orphans) {
                const auto account = Common::Nextendo::LoadAccount(profile);
                Common::Nextendo::ClearAccount(profile);
                if (account && !account->refresh_token.empty()) {
                    void(QtConcurrent::run(
                        [client_id = Settings::values.nextendo_client_id.GetValue(),
                         token = account->refresh_token] {
                            Common::Nextendo::RevokeToken(client_id, token);
                        }));
                }
            }
        } else {
            std::string kept = Settings::values.nextendo_kept_accounts.GetValue();
            for (const auto& profile : orphans) {
                kept += fmt::format("{}{}", kept.empty() ? "" : ",", profile.FormattedString());
            }
            Settings::values.nextendo_kept_accounts = kept;
        }
    }
    nextendo_session_timer.start(std::chrono::minutes{2});
    KeepNextendoSessionAlive();

    if (launch) {
        const auto& lp = *launch;

        // Steam sets SteamGameId for every game it starts, non-Steam games included: entries
        // made before --steam existed behave the same.
        const char* const steam_game = std::getenv("SteamGameId");
        steam_launch = !lp.filepath.empty() &&
                       (lp.from_steam || (steam_game != nullptr && *steam_game != '\0'));
        if (steam_launch) {
            LOG_INFO(Frontend, "Started from Steam: the game fullscreen, quitting when it stops");
        }
        // Override fullscreen setting if gamepath or argument is provided
        if (!lp.filepath.empty() || lp.fullscreen) {
            ui->action_Fullscreen->setChecked(lp.fullscreen || steam_launch);
        }

        if (!lp.filepath.empty()) {
            BootGame(QString::fromStdString(lp.filepath), ApplicationAppletParameters());
        } else if (lp.launch_setup) {
            LaunchFirmwareApplet(u64(Service::AM::AppletProgramId::Starter), std::nullopt);
        } else if (lp.launch_qlaunch) {
            LaunchHomeMenu();
        } else if (lp.launch_hlaunch) {
            std::filesystem::path const sd_dir =
                Common::FS::GetEdenPathString(Common::FS::EdenPath::SDMCDir);
            auto const hbl_path = (sd_dir / "atmosphere" / "hbl.nsp").string();
            BootGame(
                QString::fromStdString(hbl_path),
                LibraryAppletParameters(0x010000000000100Dull, Service::AM::AppletId::QLaunch));
        }
    }

    // Once the window is up and no game was started with it; else when that game stops.
    QTimer::singleShot(0, this, &MainWindow::OfferRecommendedSettings);
}

MainWindow::~MainWindow() {
    if (bug_reporter) {
        bug_reporter->Close();
    }
    if (nup_cancel) {
        nup_cancel->store(true);
    }
    nup_watcher.waitForFinished();
#ifdef __APPLE__
    AllowOSSleep();
#endif

    // will get automatically deleted otherwise
    if (render_window->parent() == nullptr) {
        delete render_window;
    }

#ifdef __unix__
    ::close(sig_interrupt_fds[0]);
    ::close(sig_interrupt_fds[1]);
#endif
}

void MainWindow::AmiiboSettingsShowDialog(const Core::Frontend::CabinetParameters& parameters,
                                          std::shared_ptr<Service::NFC::NfcDevice> nfp_device) {
    cabinet_applet =
        new QtAmiiboSettingsDialog(this, parameters, input_subsystem.get(), nfp_device);
    SCOPE_EXIT {
        cabinet_applet->deleteLater();
        cabinet_applet = nullptr;
    };

    cabinet_applet->setWindowFlags(Qt::Dialog | Qt::CustomizeWindowHint | Qt::WindowStaysOnTopHint |
                                   Qt::WindowTitleHint | Qt::WindowSystemMenuHint);
    cabinet_applet->setWindowModality(Qt::WindowModal);

    if (cabinet_applet->exec() == QDialog::Rejected) {
        emit AmiiboSettingsFinished(false, {});
        return;
    }

    emit AmiiboSettingsFinished(true, cabinet_applet->GetName());
}

void MainWindow::AmiiboSettingsRequestExit() {
    if (cabinet_applet) {
        cabinet_applet->reject();
    }
}

void MainWindow::ControllerSelectorReconfigureControllers(
    const Core::Frontend::ControllerParameters& parameters) {
    controller_applet =
        new QtControllerSelectorDialog(this, parameters, input_subsystem.get(), *QtCommon::system);
    SCOPE_EXIT {
        controller_applet->deleteLater();
        controller_applet = nullptr;
    };

    controller_applet->setWindowFlags(Qt::Dialog | Qt::CustomizeWindowHint |
                                      Qt::WindowStaysOnTopHint | Qt::WindowTitleHint |
                                      Qt::WindowSystemMenuHint);
    controller_applet->setWindowModality(Qt::WindowModal);
    bool is_success = controller_applet->exec() != QDialog::Rejected;

    // Don't forget to apply settings.
    QtCommon::system->HIDCore().DisableAllControllerConfiguration();
    QtCommon::system->ApplySettings();
    config->SaveAllValues();

    UpdateStatusButtons();

    emit ControllerSelectorReconfigureFinished(is_success);
}

void MainWindow::ControllerSelectorRequestExit() {
    if (controller_applet) {
        controller_applet->reject();
    }
}

void MainWindow::ProfileSelectorSelectProfile(
    const Core::Frontend::ProfileSelectParameters& parameters) {
    profile_select_applet = new QtProfileSelectionDialog(*QtCommon::system, this, parameters);
    SCOPE_EXIT {
        profile_select_applet->deleteLater();
        profile_select_applet = nullptr;
    };

    profile_select_applet->setWindowFlags(Qt::Dialog | Qt::CustomizeWindowHint |
                                          Qt::WindowStaysOnTopHint | Qt::WindowTitleHint |
                                          Qt::WindowSystemMenuHint | Qt::WindowCloseButtonHint);
    profile_select_applet->setWindowModality(Qt::WindowModal);
    if (profile_select_applet->exec() == QDialog::Rejected) {
        emit ProfileSelectorFinishedSelection(std::nullopt);
        return;
    }

    const auto uuid = QtCommon::system->GetProfileManager().GetUser(
        static_cast<std::size_t>(profile_select_applet->GetIndex()));
    if (!uuid.has_value()) {
        emit ProfileSelectorFinishedSelection(std::nullopt);
        return;
    }

    emit ProfileSelectorFinishedSelection(uuid);
}

void MainWindow::ProfileSelectorRequestExit() {
    if (profile_select_applet) {
        profile_select_applet->reject();
    }
}

void MainWindow::SoftwareKeyboardInitialize(
    bool is_inline, Core::Frontend::KeyboardInitializeParameters initialize_parameters) {
    if (software_keyboard) {
        LOG_ERROR(Frontend, "The software keyboard is already initialized!");
        return;
    }

    software_keyboard = new QtSoftwareKeyboardDialog(render_window, *QtCommon::system, is_inline,
                                                     std::move(initialize_parameters));

    if (is_inline) {
        connect(
            software_keyboard, &QtSoftwareKeyboardDialog::SubmitInlineText, this,
            [this](Service::AM::Frontend::SwkbdReplyType reply_type, std::u16string submitted_text,
                   s32 cursor_position) {
                emit SoftwareKeyboardSubmitInlineText(reply_type, submitted_text, cursor_position);
            },
            Qt::QueuedConnection);
    } else {
        connect(
            software_keyboard, &QtSoftwareKeyboardDialog::SubmitNormalText, this,
            [this](Service::AM::Frontend::SwkbdResult result, std::u16string submitted_text,
                   bool confirmed) {
                emit SoftwareKeyboardSubmitNormalText(result, submitted_text, confirmed);
            },
            Qt::QueuedConnection);
    }
}

void MainWindow::SoftwareKeyboardShowNormal() {
    if (!software_keyboard) {
        LOG_ERROR(Frontend, "The software keyboard is not initialized!");
        return;
    }

    const auto& layout = render_window->GetFramebufferLayout();

    const auto x = layout.screen.left;
    const auto y = layout.screen.top;
    const auto w = layout.screen.GetWidth();
    const auto h = layout.screen.GetHeight();
    const auto scale_ratio = devicePixelRatioF();

    software_keyboard->ShowNormalKeyboard(render_window->mapToGlobal(QPoint(x, y) / scale_ratio),
                                          QSize(w, h) / scale_ratio);
}

void MainWindow::SoftwareKeyboardShowTextCheck(
    Service::AM::Frontend::SwkbdTextCheckResult text_check_result,
    std::u16string text_check_message) {
    if (!software_keyboard) {
        LOG_ERROR(Frontend, "The software keyboard is not initialized!");
        return;
    }

    software_keyboard->ShowTextCheckDialog(text_check_result, text_check_message);
}

void MainWindow::SoftwareKeyboardShowInline(
    Core::Frontend::InlineAppearParameters appear_parameters) {
    if (!software_keyboard) {
        LOG_ERROR(Frontend, "The software keyboard is not initialized!");
        return;
    }

    const auto& layout = render_window->GetFramebufferLayout();

    const auto x =
        static_cast<int>(layout.screen.left + (0.5f * layout.screen.GetWidth() *
                                               ((2.0f * appear_parameters.key_top_translate_x) +
                                                (1.0f - appear_parameters.key_top_scale_x))));
    const auto y =
        static_cast<int>(layout.screen.top + (layout.screen.GetHeight() *
                                              ((2.0f * appear_parameters.key_top_translate_y) +
                                               (1.0f - appear_parameters.key_top_scale_y))));
    const auto w = static_cast<int>(layout.screen.GetWidth() * appear_parameters.key_top_scale_x);
    const auto h = static_cast<int>(layout.screen.GetHeight() * appear_parameters.key_top_scale_y);
    const auto scale_ratio = devicePixelRatioF();

    software_keyboard->ShowInlineKeyboard(std::move(appear_parameters),
                                          render_window->mapToGlobal(QPoint(x, y) / scale_ratio),
                                          QSize(w, h) / scale_ratio);
}

void MainWindow::SoftwareKeyboardHideInline() {
    if (!software_keyboard) {
        LOG_ERROR(Frontend, "The software keyboard is not initialized!");
        return;
    }

    software_keyboard->HideInlineKeyboard();
}

void MainWindow::SoftwareKeyboardInlineTextChanged(
    Core::Frontend::InlineTextParameters text_parameters) {
    if (!software_keyboard) {
        LOG_ERROR(Frontend, "The software keyboard is not initialized!");
        return;
    }

    software_keyboard->InlineTextChanged(std::move(text_parameters));
}

void MainWindow::SoftwareKeyboardExit() {
    if (!software_keyboard) {
        return;
    }

    software_keyboard->ExitKeyboard();

    software_keyboard = nullptr;
}

void MainWindow::WebBrowserOpenWebPage(const std::string& main_url,
                                       const std::string& additional_args, bool is_local) {
#ifdef PHOENIX_USE_QT_WEB_ENGINE

    // Raw input breaks with the web applet, Disable web applets if enabled
    if (Settings::values.disable_web_applet || Settings::values.enable_raw_input) {
        emit WebBrowserClosed(Service::AM::Frontend::WebExitReason::WindowClosed,
                              "http://localhost/");
        return;
    }

    web_applet = new QtNXWebEngineView(this, *QtCommon::system, input_subsystem.get());

    ui->action_Pause->setEnabled(false);
    ui->action_Restart->setEnabled(false);
    ui->action_Stop->setEnabled(false);

    {
        QProgressDialog loading_progress(this);
        loading_progress.setLabelText(tr("Loading Web Applet..."));
        loading_progress.setRange(0, 3);
        loading_progress.setValue(0);

        if (is_local && !Common::FS::Exists(main_url)) {
            loading_progress.show();

            auto future = QtConcurrent::run([this] { emit WebBrowserExtractOfflineRomFS(); });

            while (!future.isFinished()) {
                QCoreApplication::processEvents();

                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }

        loading_progress.setValue(1);

        if (is_local) {
            web_applet->LoadLocalWebPage(main_url, additional_args);
        } else {
            web_applet->LoadExternalWebPage(main_url, additional_args);
        }

        if (render_window->IsLoadingComplete()) {
            render_window->hide();
        }

        const auto& layout = render_window->GetFramebufferLayout();
        const auto scale_ratio = devicePixelRatioF();
        web_applet->resize(layout.screen.GetWidth() / scale_ratio,
                           layout.screen.GetHeight() / scale_ratio);
        web_applet->move(layout.screen.left / scale_ratio,
                         (layout.screen.top / scale_ratio) + menuBar()->height());
        web_applet->setZoomFactor(static_cast<qreal>(layout.screen.GetWidth() / scale_ratio) /
                                  static_cast<qreal>(Layout::ScreenUndocked::Width));

        web_applet->setFocus();
        web_applet->show();

        loading_progress.setValue(2);

        QCoreApplication::processEvents();

        loading_progress.setValue(3);
    }

    bool exit_check = false;

    // TODO (Morph): Remove this
    QAction* exit_action = new QAction(tr("Disable Web Applet"), this);
    connect(exit_action, &QAction::triggered, this, [this] {
        const auto result = QMessageBox::warning(
            this, tr("Disable Web Applet"),
            tr("Disabling the web applet can lead to undefined behavior and should only be used "
               "with Super Mario 3D All-Stars. Are you sure you want to disable the web "
               "applet?\n(This can be re-enabled in the Debug settings.)"),
            QMessageBox::Yes | QMessageBox::No);
        if (result == QMessageBox::Yes) {
            Settings::values.disable_web_applet = true;
            web_applet->SetFinished(true);
        }
    });
    ui->menubar->addAction(exit_action);

    while (!web_applet->IsFinished()) {
        QCoreApplication::processEvents();

        if (!exit_check) {
            web_applet->page()->runJavaScript(
                QStringLiteral("end_applet;"), [&](const QVariant& variant) {
                    exit_check = false;
                    if (variant.toBool()) {
                        web_applet->SetFinished(true);
                        web_applet->SetExitReason(
                            Service::AM::Frontend::WebExitReason::EndButtonPressed);
                    }
                });

            exit_check = true;
        }

        if (web_applet->GetCurrentURL().contains(QStringLiteral("localhost"))) {
            if (!web_applet->IsFinished()) {
                web_applet->SetFinished(true);
                web_applet->SetExitReason(Service::AM::Frontend::WebExitReason::CallbackURL);
            }

            web_applet->SetLastURL(web_applet->GetCurrentURL().toStdString());
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    const auto exit_reason = web_applet->GetExitReason();
    const auto last_url = web_applet->GetLastURL();

    web_applet->hide();

    render_window->setFocus();

    if (render_window->IsLoadingComplete()) {
        render_window->show();
    }

    ui->action_Pause->setEnabled(true);
    ui->action_Restart->setEnabled(true);
    ui->action_Stop->setEnabled(true);

    ui->menubar->removeAction(exit_action);

    QCoreApplication::processEvents();

    emit WebBrowserClosed(exit_reason, last_url);

#else

    // Utilize the same fallback as the default web browser applet.
    emit WebBrowserClosed(Service::AM::Frontend::WebExitReason::WindowClosed, "http://localhost/");

#endif
}

void MainWindow::WebBrowserRequestExit() {
#ifdef PHOENIX_USE_QT_WEB_ENGINE
    if (web_applet) {
        web_applet->SetExitReason(Service::AM::Frontend::WebExitReason::ExitRequested);
        web_applet->SetFinished(true);
    }
#endif
}

void MainWindow::InitializeWidgets() {
    render_window = new GRenderWindow(this, input_subsystem);
    render_window->hide();

    game_list = new GameList(QtCommon::vfs, QtCommon::provider.get(), *play_time_manager,
                             *QtCommon::system, this);
    ui->horizontalLayout->addWidget(game_list);

    game_list_placeholder = new GameListPlaceholder(this);
    ui->horizontalLayout->addWidget(game_list_placeholder);
    game_list_placeholder->setVisible(false);

    loading_screen = new LoadingScreen(this);
    loading_screen->hide();
    ui->horizontalLayout->addWidget(loading_screen);
    connect(loading_screen, &LoadingScreen::Hidden, this, [&] {
        loading_screen->Clear();
        if (emulation_running) {
            render_window->show();
            render_window->setFocus();
        }
    });
    connect(loading_screen, &LoadingScreen::CancelRequested, this, [this] {
        if (!emulation_running || shutdown_game_in_progress || shutdown_dialog) {
            return;
        }
        play_time_manager->Stop();
        if (OnShutdownBegin()) {
            OnShutdownBeginDialog();
        } else {
            OnEmulationStopped();
        }
    });

    multiplayer_state = new MultiplayerState(this, game_list->GetModel(), ui->action_Leave_Room,
                                             ui->action_Show_Room, *QtCommon::system);
    multiplayer_state->setVisible(false);

    // Create status bar
    message_label = new QLabel();
    // Configured separately for left alignment
    message_label->setFrameStyle(QFrame::NoFrame);
    message_label->setContentsMargins(4, 0, 4, 0);
    message_label->setAlignment(Qt::AlignLeft);
    statusBar()->addPermanentWidget(message_label, 1);

    shader_building_label = new QLabel();
    shader_building_label->setToolTip(tr("The amount of shaders currently being built"));
    res_scale_label = new QLabel();
    res_scale_label->setToolTip(tr("The current selected resolution scaling multiplier."));
    emu_speed_label = new QLabel();
    emu_speed_label->setToolTip(
        tr("Current emulation speed. Values higher or lower than 100% "
           "indicate emulation is running faster or slower than a Switch."));
    game_fps_label = new QLabel();
    game_fps_label->setToolTip(tr("How many frames per second the game is currently displaying. "
                                  "This will vary from game to game and scene to scene."));
    session_timer_label = new QLabel();
    session_timer_label->setToolTip(tr("Elapsed time since the game started, including pauses."));
    emu_frametime_label = new QLabel();
    emu_frametime_label->setToolTip(
        tr("Time taken to emulate a Switch frame, not counting framelimiting or v-sync. For "
           "full-speed emulation this should be at most 16.67 ms."));

    for (auto& label : {shader_building_label, res_scale_label, emu_speed_label, game_fps_label,
                        session_timer_label, emu_frametime_label}) {
        label->setVisible(false);
        label->setFrameStyle(QFrame::NoFrame);
        label->setContentsMargins(4, 0, 4, 0);
        statusBar()->addPermanentWidget(label);
    }

    game_fps_label->setObjectName(QStringLiteral("InGameFpsLabel"));
    // In a game: a pill that opens the quick menu (as F10 does).
    in_game_menu_button = new QPushButton(tr("☰  Menu"));
    in_game_menu_button->setObjectName(QStringLiteral("InGameMenuButton"));
    in_game_menu_button->setCursor(Qt::PointingHandCursor);
    in_game_menu_button->setFocusPolicy(Qt::NoFocus);
    in_game_menu_button->setVisible(false);
    connect(in_game_menu_button, &QPushButton::clicked, this, &MainWindow::OnToggleQuickMenu);
    statusBar()->addPermanentWidget(in_game_menu_button);

    firmware_label = new QLabel();
    firmware_label->setObjectName(QStringLiteral("FirmwareLabel"));
    firmware_label->setVisible(false);
    firmware_label->setContentsMargins(4, 0, 4, 0);
    firmware_label->setFocusPolicy(Qt::NoFocus);
    statusBar()->addPermanentWidget(firmware_label);

    statusBar()->addPermanentWidget(multiplayer_state->GetStatusText(), 0);
    statusBar()->addPermanentWidget(multiplayer_state->GetStatusIcon(), 0);

    tas_label = new QLabel();
    tas_label->setObjectName(QStringLiteral("TASlabel"));
    tas_label->setFocusPolicy(Qt::NoFocus);
    statusBar()->insertPermanentWidget(0, tas_label);

    volume_popup = new QWidget(this);
    volume_popup->setWindowFlags(Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint | Qt::Popup);
    volume_popup->setLayout(new QVBoxLayout());
    volume_popup->setMinimumWidth(200);

    volume_slider = new QSlider(Qt::Horizontal);
    volume_slider->setObjectName(QStringLiteral("volume_slider"));
    volume_slider->setMaximum(200);
    volume_slider->setPageStep(5);
    volume_popup->layout()->addWidget(volume_slider);

    volume_button = new VolumeButton();
    volume_button->setObjectName(QStringLiteral("TogglableStatusBarButton"));
    volume_button->setFocusPolicy(Qt::NoFocus);
    volume_button->setCheckable(true);
    UpdateVolumeUI();
    connect(volume_slider, &QSlider::valueChanged, this, [this](int percentage) {
        Settings::values.audio_muted = false;
        const auto volume = static_cast<u8>(percentage);
        Settings::values.volume.SetValue(volume);
        UpdateVolumeUI();
    });
    connect(volume_button, &QPushButton::clicked, this, [&] {
        UpdateVolumeUI();
        volume_popup->setVisible(!volume_popup->isVisible());
        QRect rect = volume_button->geometry();
        QPoint bottomLeft = statusBar()->mapToGlobal(rect.topLeft());
        bottomLeft.setY(bottomLeft.y() - volume_popup->geometry().height());
        volume_popup->setGeometry(QRect(bottomLeft, QSize(rect.width(), rect.height())));
    });
    volume_button->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(volume_button, &QPushButton::customContextMenuRequested,
            [this](const QPoint& menu_location) {
                QMenu context_menu;
                context_menu.addAction(
                    Settings::values.audio_muted ? tr("Unmute") : tr("Mute"), [this] {
                        Settings::values.audio_muted = !Settings::values.audio_muted;
                        UpdateVolumeUI();
                    });

                context_menu.addAction(tr("Reset Volume"), [this] {
                    Settings::values.volume.SetValue(100);
                    UpdateVolumeUI();
                });

                context_menu.exec(volume_button->mapToGlobal(menu_location));
                volume_button->repaint();
            });
    connect(volume_button, &VolumeButton::VolumeChanged, this, &MainWindow::UpdateVolumeUI);

    statusBar()->insertPermanentWidget(0, volume_button);

    frame_gen_status_button = new StatusBarPillButton();
    frame_gen_status_button->setObjectName(QStringLiteral("TogglableStatusBarButton"));
    frame_gen_status_button->setFocusPolicy(Qt::NoFocus);
    frame_gen_status_button->setCheckable(true);
    connect(frame_gen_status_button, &QPushButton::clicked, this, [this] {
        Settings::values.frame_gen.SetValue(!Settings::values.frame_gen.GetValue());
        UpdateFrameGenButton();
    });
    UpdateFrameGenButton();
    frame_gen_status_button->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(frame_gen_status_button, &QPushButton::customContextMenuRequested,
            [this](const QPoint& menu_location) {
                QMenu context_menu;
                for (auto const& [type, text] : ConfigurationShared::frame_gen_type_texts_map) {
                    context_menu.addAction(text, [this, type] {
                        Settings::values.frame_gen_type.SetValue(type);
                        Settings::values.frame_gen.SetValue(true);
                        UpdateFrameGenButton();
                    });
                }
                context_menu.exec(frame_gen_status_button->mapToGlobal(menu_location));
                frame_gen_status_button->repaint();
            });
    statusBar()->insertPermanentWidget(0, frame_gen_status_button);

    // AMD FSR (the game-specific upscaler): whether it runs, which version and at what sizes.
    upscale_status_button = new StatusBarPillButton();
    upscale_status_button->setObjectName(QStringLiteral("TogglableStatusBarButton"));
    upscale_status_button->setFocusPolicy(Qt::NoFocus);
    upscale_status_button->setCheckable(true);
    connect(upscale_status_button, &QPushButton::clicked, this, [this] {
        // One switch for every game: a game with an upscaler of its own gets AMD FSR in its
        // place, any other gets FSR 1 as the scaling filter.
        using Settings::ScalingFilter;
        static ScalingFilter filter_before = ScalingFilter::ScaleForce;
        const ScalingFilter filter = Settings::values.scaling_filter.GetValue();
        const bool spatial = filter == ScalingFilter::Fsr || filter == ScalingFilter::Fsr3;
        const bool temporal = Settings::values.amd_fsr4.GetValue();
        const auto set_spatial = [&](bool on) {
            if (on && !spatial) {
                filter_before = filter;
                Settings::values.scaling_filter.SetValue(ScalingFilter::Fsr);
            } else if (!on && spatial) {
                Settings::values.scaling_filter.SetValue(filter_before);
            }
        };
        if (emulation_running && temporal && !upscale_running && !spatial) {
            // On, but this game has nothing for AMD FSR to replace.
            set_spatial(true);
        } else {
            const bool on = !(temporal || spatial);
            Settings::values.amd_fsr4.SetValue(on);
            set_spatial(on);
        }
        OnSaveConfig();
        UpdateFilterText();
    });
    UpdateUpscaleButton();
    statusBar()->insertPermanentWidget(0, upscale_status_button);

#ifdef HAS_RESHADE
    post_shader_status_button = new StatusBarPillButton();
    post_shader_status_button->setObjectName(QStringLiteral("TogglableStatusBarButton"));
    post_shader_status_button->setFocusPolicy(Qt::NoFocus);
    post_shader_status_button->setCheckable(true);
    connect(post_shader_status_button, &QPushButton::clicked, this, [this] {
        const bool enabled = Settings::values.post_shader_enabled.GetValue();
        Settings::values.post_shader_enabled.SetValue(!enabled);
        UpdatePostShaderText();
    });
    UpdatePostShaderText();
    post_shader_status_button->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(post_shader_status_button, &QPushButton::customContextMenuRequested,
            [this](const QPoint& menu_location) {
                QMenu context_menu;

                for (auto const& preset : VideoCore::GetFxPresetCatalog()) {
                    context_menu.addAction(QString::fromStdString(preset.name),
                                           [this, name = preset.name] {
                                               VideoCore::ApplyFxPreset(name);
                                               Settings::values.post_shader_enabled.SetValue(true);
                                               UpdatePostShaderText();
                                           });
                }

                context_menu.addSeparator();
                context_menu.addAction(tr("Configure Effects..."), this,
                                       &MainWindow::OnPostProcessingShaders);

                context_menu.exec(post_shader_status_button->mapToGlobal(menu_location));
                post_shader_status_button->repaint();
            });
    statusBar()->insertPermanentWidget(0, post_shader_status_button);
#endif

    // setup AA button
    aa_status_button = new StatusBarPillButton();
    aa_status_button->setObjectName(QStringLiteral("TogglableStatusBarButton"));
    aa_status_button->setFocusPolicy(Qt::NoFocus);
    connect(aa_status_button, &QPushButton::clicked, [&] {
        auto aa_mode = Settings::values.anti_aliasing.GetValue();
        aa_mode = Settings::AntiAliasing(u32(aa_mode) + 1);
        if (u32(aa_mode) > u32(Settings::EnumMetadata<Settings::AntiAliasing>::GetLast()))
            aa_mode = Settings::EnumMetadata<Settings::AntiAliasing>::GetFirst();
        Settings::values.anti_aliasing.SetValue(aa_mode);
        aa_status_button->setChecked(true);
        UpdateAAText();
    });
    UpdateAAText();
    aa_status_button->setCheckable(true);
    aa_status_button->setChecked(true);
    aa_status_button->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(aa_status_button, &QPushButton::customContextMenuRequested,
            [this](const QPoint& menu_location) {
                QMenu context_menu;
                for (auto const& aa_text_pair : ConfigurationShared::anti_aliasing_texts_map) {
                    context_menu.addAction(aa_text_pair.second, [this, aa_text_pair] {
                        Settings::values.anti_aliasing.SetValue(aa_text_pair.first);
                        UpdateAAText();
                    });
                }
                context_menu.exec(aa_status_button->mapToGlobal(menu_location));
                aa_status_button->repaint();
            });
    statusBar()->insertPermanentWidget(0, aa_status_button);

    // Setup Filter button
    filter_status_button = new StatusBarPillButton();
    filter_status_button->setObjectName(QStringLiteral("TogglableStatusBarButton"));
    filter_status_button->setFocusPolicy(Qt::NoFocus);
    connect(filter_status_button, &QPushButton::clicked, this, &MainWindow::OnToggleAdaptingFilter);
    UpdateFilterText();
    filter_status_button->setCheckable(true);
    filter_status_button->setChecked(true);
    filter_status_button->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(filter_status_button, &QPushButton::customContextMenuRequested,
            [this](const QPoint& menu_location) {
                QMenu context_menu;
                for (auto const& filter_text_pair : ConfigurationShared::scaling_filter_texts_map) {
                    context_menu.addAction(filter_text_pair.second, [this, filter_text_pair] {
                        Settings::values.scaling_filter.SetValue(filter_text_pair.first);
                        UpdateFilterText();
                    });
                }
                context_menu.exec(filter_status_button->mapToGlobal(menu_location));
                filter_status_button->repaint();
            });
    statusBar()->insertPermanentWidget(0, filter_status_button);

    // Setup Dock button
    dock_status_button = new StatusBarPillButton();
    dock_status_button->setObjectName(QStringLiteral("DockingStatusBarButton"));
    dock_status_button->setFocusPolicy(Qt::NoFocus);
    connect(dock_status_button, &QPushButton::clicked, this, &MainWindow::OnToggleDockedMode);
    dock_status_button->setCheckable(true);
    UpdateDockedButton();
    dock_status_button->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(dock_status_button, &QPushButton::customContextMenuRequested,
            [this](const QPoint& menu_location) {
                QMenu context_menu;

                for (auto const& pair : ConfigurationShared::use_docked_mode_texts_map) {
                    context_menu.addAction(pair.second, [this, &pair] {
                        if (pair.first != Settings::values.use_docked_mode.GetValue()) {
                            OnToggleDockedMode();
                        }
                    });
                }
                context_menu.exec(dock_status_button->mapToGlobal(menu_location));
                dock_status_button->repaint();
            });
    statusBar()->insertPermanentWidget(0, dock_status_button);

    // Setup GPU Accuracy button
    gpu_accuracy_button = new StatusBarPillButton();
    gpu_accuracy_button->setObjectName(QStringLiteral("GPUStatusBarButton"));
    gpu_accuracy_button->setCheckable(true);
    gpu_accuracy_button->setFocusPolicy(Qt::NoFocus);
    connect(gpu_accuracy_button, &QPushButton::clicked, this, &MainWindow::OnToggleGpuAccuracy);
    UpdateGPUAccuracyButton();
    gpu_accuracy_button->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(gpu_accuracy_button, &QPushButton::customContextMenuRequested,
            [this](const QPoint& menu_location) {
                QMenu context_menu;

                for (auto const& gpu_accuracy_pair : ConfigurationShared::gpu_accuracy_texts_map) {
                    context_menu.addAction(gpu_accuracy_pair.second, [this, gpu_accuracy_pair] {
                        Settings::values.gpu_accuracy.SetValue(gpu_accuracy_pair.first);
                        UpdateGPUAccuracyButton();
                    });
                }
                context_menu.exec(gpu_accuracy_button->mapToGlobal(menu_location));
                gpu_accuracy_button->repaint();
            });
    statusBar()->insertPermanentWidget(0, gpu_accuracy_button);

    // Setup Renderer API button
    renderer_status_button = new StatusBarPillButton();
    renderer_status_button->setObjectName(QStringLiteral("RendererStatusBarButton"));
    renderer_status_button->setCheckable(true);
    renderer_status_button->setFocusPolicy(Qt::NoFocus);
    connect(renderer_status_button, &QPushButton::clicked, this, &MainWindow::OnToggleGraphicsAPI);
    UpdateAPIText();
    renderer_status_button->setCheckable(true);
    renderer_status_button->setChecked(Settings::values.renderer_backend.GetValue() ==
                                       Settings::RendererBackend::Vulkan);
    renderer_status_button->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(renderer_status_button, &QPushButton::customContextMenuRequested,
            [this](const QPoint& menu_location) {
                QMenu context_menu;

                for (auto const& renderer_backend_pair :
                     ConfigurationShared::renderer_backend_texts_map) {
                    if (renderer_backend_pair.first == Settings::RendererBackend::Null) {
                        continue;
                    }
                    context_menu.addAction(
                        renderer_backend_pair.second, [this, renderer_backend_pair] {
                            Settings::values.renderer_backend.SetValue(renderer_backend_pair.first);
                            UpdateAPIText();
                        });
                }
                context_menu.exec(renderer_status_button->mapToGlobal(menu_location));
                renderer_status_button->repaint();
            });
    statusBar()->insertPermanentWidget(0, renderer_status_button);

    // Setup Refresh Button
    refresh_button = new StatusBarPillButton();
    refresh_button->setIcon(QIcon::fromTheme(QStringLiteral("view-refresh")));
    refresh_button->setObjectName(QStringLiteral("RefreshButton"));
    refresh_button->setFocusPolicy(Qt::NoFocus);
    connect(refresh_button, &QPushButton::clicked, this, &MainWindow::OnGameListRefresh);

    statusBar()->insertPermanentWidget(0, refresh_button);

    // The six graphics buttons took a third of the bar, and in a 1300 pixel window every button
    // was cut off ("ULKAN", "AST", "ILINEAR"). They live on in a hidden holder, so the code that
    // updates them is unchanged, and one GRAPHICS button opens the same choices as a menu.
    {
        auto* const holder = new QWidget(this);
        legacy_status_holder = holder;
        holder->setObjectName(QStringLiteral("LegacyStatusButtons"));
        holder->hide();
        for (QPushButton* const button : {
                 renderer_status_button, gpu_accuracy_button, dock_status_button,
                 filter_status_button, aa_status_button,
#ifdef HAS_RESHADE
                 post_shader_status_button,
#endif
             }) {
            if (button != nullptr) {
                statusBar()->removeWidget(button);
                button->setParent(holder);
            }
        }
        graphics_menu_button = new StatusBarPillButton(tr("GRAPHICS"));
        graphics_menu_button->setObjectName(QStringLiteral("TogglableStatusBarButton"));
        graphics_menu_button->setFocusPolicy(Qt::NoFocus);
        graphics_menu_button->setCheckable(true);
        graphics_menu_button->setChecked(true);
        graphics_menu_button->setToolTip(
            tr("Upscaling filter, anti-aliasing, frame generation, docked or handheld, GPU "
               "accuracy and the graphics settings."));
        connect(graphics_menu_button, &QPushButton::clicked, this, [this] {
            graphics_menu_button->setChecked(true);
            QMenu menu;
            QMenu* const accuracy = menu.addMenu(tr("GPU Accuracy"));
            auto* const levels = new QActionGroup(accuracy);
            for (const auto& [choice, text] : ConfigurationShared::gpu_accuracy_texts_map) {
                QAction* const action = accuracy->addAction(text, [this, level = choice] {
                    Settings::values.gpu_accuracy.SetValue(level);
                    UpdateGPUAccuracyButton();
                });
                action->setCheckable(true);
                action->setChecked(Settings::values.gpu_accuracy.GetValue() == choice);
                levels->addAction(action);
            }
            AddQuickGraphicsMenu(menu);
            // Above the button, as the bar is at the bottom of the window.
            const QSize size = menu.sizeHint();
            menu.exec(graphics_menu_button->mapToGlobal(QPoint{0, -size.height()}));
        });
        statusBar()->insertPermanentWidget(1, graphics_menu_button);

        // DETAILS: the six buttons back on the bar, as in build 11, and the FSR sizes.
        status_details_button = new StatusBarPillButton(tr("DETAILS"));
        status_details_button->setObjectName(QStringLiteral("TogglableStatusBarButton"));
        status_details_button->setFocusPolicy(Qt::NoFocus);
        status_details_button->setCheckable(true);
        status_details_button->setToolTip(
            tr("Show the renderer, GPU accuracy, docked or handheld, filter, anti-aliasing and "
               "the FSR render and output sizes on this bar, as in build 11."));
        connect(status_details_button, &QPushButton::toggled, this,
                [this](bool shown) { SetStatusDetails(shown); });
        statusBar()->insertPermanentWidget(2, status_details_button);
        for (QPushButton* const button : {graphics_menu_button, status_details_button}) {
            button->ensurePolished();
            button->setMinimumWidth(button->sizeHint().width());
        }
        if (UISettings::values.show_status_details.GetValue()) {
            status_details_button->setChecked(true);
        }
    }

    statusBar()->setVisible(true);
    setStyleSheet(QStringLiteral("QStatusBar::item{border: none;}"));
}

void MainWindow::InitializeDebugWidgets() {
    QMenu* debug_menu = ui->menu_View_Debugging;

    controller_dialog = new ControllerDialog(QtCommon::system->HIDCore(), input_subsystem, this);
    controller_dialog->hide();
    debug_menu->addAction(controller_dialog->toggleViewAction());
}

void MainWindow::InitializeRecentFileMenuActions() {
    for (int i = 0; i < max_recent_files_item; ++i) {
        actions_recent_files[i] = new QAction(this);
        actions_recent_files[i]->setVisible(false);
        connect(actions_recent_files[i], &QAction::triggered, this, &MainWindow::OnMenuRecentFile);

        ui->menu_recent_files->addAction(actions_recent_files[i]);
    }
    ui->menu_recent_files->addSeparator();
    QAction* action_clear_recent_files = new QAction(this);
    action_clear_recent_files->setText(tr("&Clear Recent Files"));
    connect(action_clear_recent_files, &QAction::triggered, this, [this] {
        UISettings::values.recent_files.clear();
        UpdateRecentFiles();
    });
    ui->menu_recent_files->addAction(action_clear_recent_files);

    UpdateRecentFiles();
}

void MainWindow::LinkActionShortcut(QAction* action, const QString& action_name,
                                    const bool tas_allowed) {
    static const auto main_window = std::string("Main Window");
    action->setShortcut(hotkey_registry.GetKeySequence(main_window, action_name.toStdString()));
    action->setShortcutContext(
        hotkey_registry.GetShortcutContext(main_window, action_name.toStdString()));
    action->setAutoRepeat(false);

    this->addAction(action);

    auto* controller =
        QtCommon::system->HIDCore().GetEmulatedController(Core::HID::NpadIdType::Player1);
    const auto* controller_hotkey =
        hotkey_registry.GetControllerHotkey(main_window, action_name.toStdString(), controller);
    connect(
        controller_hotkey, &ControllerShortcut::Activated, this,
        [action, tas_allowed, this] {
            auto [tas_status, current_tas_frame, total_tas_frames] =
                input_subsystem->GetTas()->GetStatus();
            if (tas_allowed || tas_status == InputCommon::TasInput::TasState::Stopped) {
                action->trigger();
            }
        },
        Qt::QueuedConnection);
}

void MainWindow::InitializeHotkeys() {
    hotkey_registry.LoadHotkeys();

    LinkActionShortcut(ui->action_Load_File, QStringLiteral("Load File"));
    LinkActionShortcut(ui->action_Load_Amiibo, QStringLiteral("Amiibo Library"));
    LinkActionShortcut(ui->action_Exit, QStringLiteral("Exit Eglantine"));
    LinkActionShortcut(ui->action_Restart, QStringLiteral("Restart Emulation"));
    LinkActionShortcut(ui->action_Pause, QStringLiteral("Continue/Pause Emulation"));
    LinkActionShortcut(ui->action_Stop, QStringLiteral("Stop Emulation"));
    LinkActionShortcut(ui->action_Show_Filter_Bar, QStringLiteral("Toggle Filter Bar"));
    LinkActionShortcut(ui->action_Show_Status_Bar, QStringLiteral("Toggle Status Bar"));
    LinkActionShortcut(ui->action_Show_Performance_Overlay,
                       QStringLiteral("Toggle Performance Overlay"));
    LinkActionShortcut(ui->action_Fullscreen, QStringLiteral("Fullscreen"));
    LinkActionShortcut(ui->action_Capture_Screenshot, QStringLiteral("Capture Screenshot"));
    if (action_capture_glitch == nullptr) {
        action_capture_glitch = new QAction(tr("Capture Glitch"), this);
        action_capture_glitch->setToolTip(
            tr("Saves what is on screen right now, for finding graphics glitches"));
        connect(action_capture_glitch, &QAction::triggered, this, &MainWindow::OnCaptureGlitch);
    }
    LinkActionShortcut(action_capture_glitch, QStringLiteral("Capture Glitch"));
    LinkActionShortcut(ui->action_TAS_Start, QStringLiteral("TAS Start/Stop"), true);
    LinkActionShortcut(ui->action_TAS_Record, QStringLiteral("TAS Record"), true);
    LinkActionShortcut(ui->action_TAS_Reset, QStringLiteral("TAS Reset"), true);
    LinkActionShortcut(ui->action_View_Lobby, QStringLiteral("Browse Public Game Lobby"));
    LinkActionShortcut(ui->action_Start_Room, QStringLiteral("Create Room"));
    LinkActionShortcut(ui->action_Connect_To_Room, QStringLiteral("Direct Connect to Room"));
    LinkActionShortcut(ui->action_Show_Room, QStringLiteral("Show Current Room"));
    LinkActionShortcut(ui->action_Leave_Room, QStringLiteral("Leave Room"));
    LinkActionShortcut(ui->action_Configure, QStringLiteral("Configure"));
    LinkActionShortcut(ui->action_Configure_Current_Game, QStringLiteral("Configure Current Game"));

    static const QString main_window = QStringLiteral("Main Window");
    const auto connect_shortcut = [&]<typename Fn>(const QString& action_name, const Fn& function) {
        const auto* hotkey =
            hotkey_registry.GetHotkey(main_window.toStdString(), action_name.toStdString(), this);
        auto* controller =
            QtCommon::system->HIDCore().GetEmulatedController(Core::HID::NpadIdType::Player1);
        const auto* controller_hotkey = hotkey_registry.GetControllerHotkey(
            main_window.toStdString(), action_name.toStdString(), controller);
        connect(hotkey, &QShortcut::activated, this, function);
        connect(controller_hotkey, &ControllerShortcut::Activated, this, function,
                Qt::QueuedConnection);
    };

    connect_shortcut(QStringLiteral("Exit Fullscreen"), [&] {
        if (emulation_running && ui->action_Fullscreen->isChecked()) {
            ui->action_Fullscreen->setChecked(false);
            ToggleFullscreen();
        }
    });
    connect_shortcut(QStringLiteral("Change Adapting Filter"), &MainWindow::OnToggleAdaptingFilter);
    connect_shortcut(QStringLiteral("Change Docked Mode"), &MainWindow::OnToggleDockedMode);
    connect_shortcut(QStringLiteral("Change GPU Mode"), &MainWindow::OnToggleGpuAccuracy);
    connect_shortcut(QStringLiteral("Audio Mute/Unmute"), &MainWindow::OnMute);
    connect_shortcut(QStringLiteral("Audio Volume Down"), &MainWindow::OnDecreaseVolume);
    connect_shortcut(QStringLiteral("Audio Volume Up"), &MainWindow::OnIncreaseVolume);

    connect_shortcut(QStringLiteral("Toggle Framerate Limit"), [this] {
        Settings::ToggleStandardMode();
        SetFPSSuffix();
    });

    connect_shortcut(QStringLiteral("Toggle Turbo Speed"), [this] {
        Settings::ToggleTurboMode();
        SetFPSSuffix();
    });

    connect_shortcut(QStringLiteral("Toggle Slow Speed"), [this] {
        Settings::ToggleSlowMode();
        SetFPSSuffix();
    });

    connect_shortcut(QStringLiteral("Toggle Renderdoc Capture"), [] {
        if (Settings::values.enable_renderdoc_hotkey) {
            QtCommon::system->GetRenderdocAPI().ToggleCapture();
        }
    });
    connect_shortcut(QStringLiteral("Toggle Mouse Panning"), [&] {
        Settings::values.mouse_panning = !Settings::values.mouse_panning;
        if (Settings::values.mouse_panning) {
            render_window->installEventFilter(render_window);
            render_window->setAttribute(Qt::WA_Hover, true);
        }
    });
}

void MainWindow::SetDefaultUIGeometry() {
    // geometry: 53% of the window contents are in the upper screen half, 47% in the lower half
    const QRect screenRect = QGuiApplication::primaryScreen()->geometry();

    const int w = screenRect.width() * 2 / 3;
    const int h = screenRect.height() * 2 / 3;
    const int x = (screenRect.x() + screenRect.width()) / 2 - w / 2;
    const int y = (screenRect.y() + screenRect.height()) / 2 - h * 53 / 100;

    setGeometry(x, y, w, h);
}

void MainWindow::RestoreUIState() {
    setWindowFlags(windowFlags() & ~Qt::FramelessWindowHint);
    restoreGeometry(UISettings::values.geometry);
    // Work-around because the games list isn't supposed to be full screen
    if (isFullScreen()) {
        showNormal();
    }
    restoreState(UISettings::values.state);
    render_window->setWindowFlags(render_window->windowFlags() & ~Qt::FramelessWindowHint);
    render_window->restoreGeometry(UISettings::values.renderwindow_geometry);

    game_list->LoadInterfaceLayout();

    ui->action_Single_Window_Mode->setChecked(UISettings::values.single_window_mode.GetValue());
    ToggleWindowMode();

    ui->action_Fullscreen->setChecked(UISettings::values.fullscreen.GetValue());
    ui->action_Preserve_Window_Size->setChecked(UISettings::values.preserve_window_size.GetValue());

    ui->action_Enable_Overlay_Applet->setChecked(Settings::values.enable_overlay.GetValue());

    ui->action_Show_Filter_Bar->setChecked(UISettings::values.show_filter_bar.GetValue());
    game_list->SetFilterVisible(ui->action_Show_Filter_Bar->isChecked());

    ui->action_Show_Status_Bar->setChecked(UISettings::values.show_status_bar.GetValue());
    statusBar()->setVisible(ui->action_Show_Status_Bar->isChecked());

    ui->action_Show_Performance_Overlay->setChecked(
        UISettings::values.show_perf_overlay.GetValue());
    if (perf_overlay)
        perf_overlay->setVisible(ui->action_Show_Performance_Overlay->isChecked());
    Debugger::ToggleConsole();
}

void MainWindow::OnAppFocusStateChanged(Qt::ApplicationState state) {
    if (state != Qt::ApplicationHidden && state != Qt::ApplicationInactive &&
        state != Qt::ApplicationActive) {
        LOG_DEBUG(Frontend, "ApplicationState unusual flag: {} ", state);
    }
    if (!emulation_running) {
        return;
    }
    if (UISettings::values.pause_when_in_background) {
        if (QtCommon::emu_thread->IsRunning() &&
            (state & (Qt::ApplicationHidden | Qt::ApplicationInactive))) {
            auto_paused = true;
            OnPauseGame();
        } else if (!QtCommon::emu_thread->IsRunning() && auto_paused &&
                   (state & Qt::ApplicationActive)) {
            auto_paused = false;
            OnStartGame();
        }
    }
    if (UISettings::values.mute_when_in_background) {
        if (!Settings::values.audio_muted &&
            (state & (Qt::ApplicationHidden | Qt::ApplicationInactive))) {
            Settings::values.audio_muted = true;
            auto_muted = true;
        } else if (auto_muted && (state & Qt::ApplicationActive)) {
            Settings::values.audio_muted = false;
            auto_muted = false;
        }
        UpdateVolumeUI();
    }
}

void MainWindow::ConnectWidgetEvents() {
    connect(game_list, &GameList::ReportCompatibilityRequested, this, [this](u64 program_id) {
        if (!report_session || report_session->program_id != program_id || emulation_running ||
            boot_in_progress || close_pending) {
            return;
        }
        CompatibilityReporting::Dialog dialog(*report_session, this);
        dialog.exec();
    });
    connect(game_list, &GameList::BootGame, this, &MainWindow::BootGameFromList);
    connect(game_list, &GameList::GameChosen, this, &MainWindow::OnGameListLoadFile);
    connect(game_list, &GameList::OpenDirectory, this, &MainWindow::OnGameListOpenDirectory);
    connect(game_list, &GameList::OpenFolderRequested, this, &MainWindow::OnGameListOpenFolder);
    connect(game_list, &GameList::OpenTransferableShaderCacheRequested, this,
            [this](u64 program_id) { QtCommon::Path::OpenShaderCache(program_id, this); });
    connect(game_list, &GameList::ManageShaderRecipesRequested, this, [this](u64 program_id) {
        ShaderRecipeDialog dialog(program_id, this);
        connect(&dialog, &ShaderRecipeDialog::PrecompileRequested, this, [this](u64 target_id) {
            const std::string path = game_list->GamePathForProgramId(target_id);
            if (!path.empty()) {
                OnGameListPrepareShaderWarm(target_id, path);
            } else {
                QMessageBox::information(this, tr("Precache Shaders"),
                                         tr("Could not locate this game in the current game list."));
            }
        });
        dialog.exec();
    });
    connect(game_list, &GameList::RemoveInstalledEntryRequested, this,
            &MainWindow::OnGameListRemoveInstalledEntry);
    connect(game_list, &GameList::RemoveFileRequested, this, &MainWindow::OnGameListRemoveFile);
    connect(game_list, &GameList::RemovePlayTimeRequested, this,
            &MainWindow::OnGameListRemovePlayTimeData);
    connect(game_list, &GameList::SetPlayTimeRequested, this, &MainWindow::OnGameListSetPlayTime);
    connect(game_list, &GameList::DumpRomFSRequested, this, &MainWindow::OnGameListDumpRomFS);
    connect(game_list, &GameList::VerifyIntegrityRequested, this,
            &MainWindow::OnGameListVerifyIntegrity);
    connect(game_list, &GameList::ConvertToNupRequested, this,
            &MainWindow::OnGameListConvertToNup);
    connect(game_list, &GameList::PrepareShaderWarmRequested, this,
            &MainWindow::OnGameListPrepareShaderWarm);
    connect(game_list, &GameList::DeleteShaderWarmRequested, this,
            &MainWindow::OnGameListDeleteShaderWarm);
    connect(game_list, &GameList::ExtractNupRequested, this, &MainWindow::OnGameListExtractNup);
    connect(game_list, &GameList::ExtractMusicRequested, this, &MainWindow::OnGameListExtractMusic);
    connect(game_list, &GameList::EditNupMetadataRequested, this,
            &MainWindow::OnGameListEditNupMetadata);
#ifdef LICHII_NX_TOOLS
    nx_tools = new NxTools(QtCommon::vfs, this);
    connect(nx_tools, &NxTools::RunningChanged, game_list, &GameList::SetNxToolRunning);
    connect(nx_tools, &NxTools::ArchivesChanged, this, &MainWindow::OnGameListRefresh);
    connect(nx_tools, &NxTools::MetadataWriteFinished, this, [this] {
        nx_metadata_write_in_progress = false;
        if (!close_pending) {
            QtCommon::Game::ResetMetadata(false);
            game_list->SetScanEnabled(true);
            game_list->PopulateAsync(UISettings::values.game_dirs);
        }
    });
    connect(game_list, &GameList::ConvertToNxRequested, this,
            [this](const std::string& path) { OnGameListNxTool(path, &NxTools::ConvertToNx); });
    connect(game_list, &GameList::AddToNxRequested, this,
            [this](const std::string& path) { OnGameListNxTool(path, &NxTools::AddToNx); });
    connect(game_list, &GameList::RemoveFromNxRequested, this,
            [this](const std::string& path) { OnGameListNxTool(path, &NxTools::RemoveFromNx); });
    connect(game_list, &GameList::EditNxMetadataRequested, this,
            &MainWindow::OnGameListEditNxMetadata);
#endif
    connect(game_list, &GameList::CopyTIDRequested, this, &MainWindow::OnGameListCopyTID);
    connect(game_list, &GameList::CreateShortcut, this, &MainWindow::OnGameListCreateShortcut);
    connect(game_list, &GameList::SteamShortcutRequested, this,
            &MainWindow::OnGameListSteamShortcut);
    connect(game_list, &GameList::AddDirectory, this, &MainWindow::OnGameListAddDirectory);
    connect(game_list_placeholder, &GameListPlaceholder::AddDirectory, this,
            &MainWindow::OnGameListAddDirectory);
    connect(game_list, &GameList::ShowList, this, &MainWindow::OnGameListShowList);
    connect(game_list, &GameList::PopulatingCompleted,
            [this] { multiplayer_state->UpdateGameList(game_list->GetModel()); });
    connect(game_list, &GameList::SaveConfig, this, &MainWindow::OnSaveConfig);

    connect(game_list, &GameList::OpenPerGameGeneralRequested, this,
            &MainWindow::OnGameListOpenPerGameProperties);
    connect(game_list, &GameList::ModStoreRequested, this,
            [this](u64 program_id, const std::string& file) {
                if (OpenModStore(this, program_id, file)) {
                    game_list->RefreshGameDirectory();
                }
            });

    // The picked game's details beside the home view and the grid.
    {
        GameDetailsPanel::Actions actions;
        actions.play = [this](const QString& path, u64 program_id) {
            OnGameListLoadFile(path, program_id);
        };
        actions.properties = [this](const QString& path) {
            OnGameListOpenPerGameProperties(path.toStdString());
        };
        actions.toggle_favorite = [this](u64 program_id) {
            game_list->ToggleFavoriteGame(program_id);
            OnSaveConfig();
        };
        actions.is_favorite = [](u64 program_id) {
            return UISettings::values.favorited_ids.contains(program_id);
        };
        actions.precompile_shaders = [this](u64 program_id, const QString& path) {
            OnGameListPrepareShaderWarm(program_id, path.toStdString());
        };
        actions.more = [this](const QModelIndex& game, const QPoint& global_pos) {
            game_list->ShowGameMenu(game, global_pos);
            if (game_details_panel != nullptr) {
                game_details_panel->Refresh();
            }
        };
        actions.addons_changed = [this] {
            OnSaveConfig();
            game_list->RefreshGameDirectory();
        };
        game_details_panel =
            new GameDetailsPanel(*QtCommon::system, *play_time_manager, std::move(actions), this);
        game_details_panel->hide();
        ui->horizontalLayout->addWidget(game_details_panel);
        connect(game_details_panel, &GameDetailsPanel::CloseRequested, this, [this] {
            // Closed stays closed: each pick reopened it, popping up at every click. The
            // Customize panel's "Game details" switch brings it back.
            UISettings::values.show_game_details = false;
            config->SaveAllValues();
            UpdateGameDetailsPanel();
        });
        connect(game_list, &GameList::SelectedGameChanged, this, [this](const QModelIndex& game) {
            game_details_panel->SetGame(game);
            UpdateGameDetailsPanel();
        });
        connect(game_list, &GameList::PopulatingCompleted, this, [this] {
            game_details_panel->SetGame(game_list->SelectedGame());
            UpdateGameDetailsPanel();
        });
    }
    connect(game_list, &GameList::LinkToRyujinxRequested, this, &MainWindow::OnLinkToRyujinx);

    connect(this, &MainWindow::UpdateInstallProgress, this, &MainWindow::IncrementInstallProgress);

    // Software Keyboard Applet
    connect(this, &MainWindow::EmulationStarting, this, &MainWindow::SoftwareKeyboardExit);
    connect(this, &MainWindow::EmulationStopping, this, &MainWindow::SoftwareKeyboardExit);

    connect(&status_bar_update_timer, &QTimer::timeout, this, &MainWindow::UpdateStatusBar);

    connect(this, &MainWindow::UpdateThemedIcons, multiplayer_state,
            &MultiplayerState::UpdateThemedIcons);
}

void MainWindow::SetupCustomizeMenu() {
    // One item in the menu bar, before Help: every choice is on the panel it opens.
    auto* const action = new QAction(tr("&Customize"), this);
    menuBar()->insertAction(ui->menu_Help->menuAction(), action);
    connect(action, &QAction::triggered, this, &MainWindow::ToggleCustomizePanel);
    connect(game_list, &GameList::CustomizeRequested, this, &MainWindow::ToggleCustomizePanel);
    connect(game_list, &GameList::ListViewRequested, this,
            [this] { SetGameListMode(Settings::GameListMode::TreeView); });
    connect(game_list, &GameList::GridViewRequested, this,
            [this] { SetGameListMode(Settings::GameListMode::GridView); });
    connect(game_list, &GameList::HomeViewRequested, this,
            [this] { SetGameListMode(Settings::GameListMode::CarouselView); });
    connect(game_list, &GameList::SettingsRequested, this, &MainWindow::OnConfigure);


    // The home view's controller chip and window (after Jinra's Home).
    connect(game_list, &GameList::ControllersRequested, this, [this] {
        ControllersDialog dialog{input_subsystem.get(), [this] {
                                     configure_start_page = 4; // Controls
                                     OnConfigure();
                                 },
                                 this};
        dialog.exec();
    });
    controller_count_timer.setInterval(1000);
    connect(&controller_count_timer, &QTimer::timeout, this, [this] {
        if (emulation_running || !game_list->isVisible()) {
            return;
        }
        const int pads =
            static_cast<int>(ControllersDialog::ConnectedPads(input_subsystem.get()).size());
        game_list->SetControllerCount(pads);
        // The Library's chip: Switch 2 controllers by name with their battery, else a count.
        QString summary;
        if (const auto* const switch2 = input_subsystem->GetSwitch2Controllers()) {
            using Kind = InputCommon::Switch2Controllers::Kind;
            const auto status = switch2->GetStatus();
            bool left = false;
            bool right = false;
            int battery = -1;
            for (const auto& controller : status) {
                left = left || controller.kind == Kind::JoyconLeft;
                right = right || controller.kind == Kind::JoyconRight;
                if (controller.battery_percent >= 0) {
                    battery = battery < 0 ? controller.battery_percent
                                          : (std::min)(battery, controller.battery_percent);
                }
            }
            if (!status.empty()) {
                summary = left && right ? tr("Joy-Con 2 pair")
                                        : QString::fromStdString(
                                              InputCommon::Switch2Controllers::KindName(status.front().kind));
                summary += tr("  ·  Player 1");
                if (battery >= 0) {
                    summary += QStringLiteral("  ·  %1%").arg(battery);
                }
            }
        }
        if (summary.isEmpty()) {
            summary = pads == 0   ? tr("No controllers")
                      : pads == 1 ? tr("1 controller  ·  Player 1")
                                  : tr("%1 controllers").arg(pads);
        }
        game_list->SetControllerSummary(summary);
        {
            // The line beside the Library's controller chip: the renderer and the graphics card.
            QString line = QStringLiteral("PhoenixEmu");
            line += Settings::values.renderer_backend.GetValue() == Settings::RendererBackend::Vulkan
                        ? QStringLiteral("  ·  Vulkan")
                        : QStringLiteral("  ·  OpenGL");
            if (!vk_device_records.empty()) {
                const size_t index = (std::min)(
                    static_cast<size_t>(Settings::values.vulkan_device.GetValue(true)),
                    vk_device_records.size() - 1);
                QString gpu = QString::fromStdString(vk_device_records[index].name);
                gpu.remove(QStringLiteral("NVIDIA GeForce ")).remove(QStringLiteral("NVIDIA "));
                gpu.remove(QStringLiteral("AMD Radeon ")).remove(QStringLiteral("(TM)"));
                line += QStringLiteral("  ·  ") + gpu.trimmed();
            }
            game_list->SetSystemLine(line);
        }
        AutoAssignSwitch2Controller();
    });
    controller_count_timer.start();
}

void MainWindow::AutoAssignSwitch2Controller() {
    if (auto* const switch2 = input_subsystem->GetSwitch2Controllers()) {
        switch2->SetMouseEnabled(UISettings::values.switch2_mouse.GetValue());
    }
    // A Switch 2 controller paired over Bluetooth is played with at once: it becomes Player 1
    // when Player 1 is on the keyboard, or on a Switch 2 controller that has gone. A pair of
    // Joy-Con 2 is preferred, then a Pro or GameCube controller, then a single Joy-Con.
    std::vector<Common::ParamPackage> found;
    for (const auto& device : input_subsystem->GetInputDevices()) {
        if (device.Get("engine", "") == "switch2") {
            found.push_back(device);
        }
    }
    using Kind = InputCommon::Switch2Controllers::Kind;
    const auto rank = [](const Common::ParamPackage& device) {
        switch (static_cast<Kind>(device.Get("pad", 0))) {
        case Kind::Dual:
            return 3;
        case Kind::Pro:
        case Kind::GameCube:
            return 2;
        default:
            return 1;
        }
    };
    std::ranges::sort(found, [&](const auto& a, const auto& b) { return rank(a) > rank(b); });
    const auto key_of = [](const Common::ParamPackage& device) {
        return device.Get("guid", "") + device.Get("guid2", "") + device.Get("port", "0");
    };
    if (found.empty()) {
        switch2_assigned.clear();
        return;
    }
    const std::string best = key_of(found.front());
    if (best == switch2_assigned) {
        return;
    }
    auto* const p1 = QtCommon::system->HIDCore().GetEmulatedController(Core::HID::NpadIdType::Player1);
    const std::string current_engine = p1->GetButtonParam(Settings::NativeButton::A).Get("engine", "");
    const bool replaceable = current_engine == "keyboard" || current_engine.empty() ||
                             (current_engine == "switch2" && !switch2_assigned.empty());
    if (!replaceable || (emulation_running && current_engine != "switch2")) {
        return; // the player chose another controller, or a game is using the keyboard
    }
    const Common::ParamPackage& device = found.front();
    p1->EnableConfiguration();
    for (const auto& [index, param] : input_subsystem->GetButtonMappingForDevice(device)) {
        p1->SetButtonParam(index, param);
    }
    for (const auto& [index, param] : input_subsystem->GetAnalogMappingForDevice(device)) {
        p1->SetStickParam(index, param);
    }
    for (const auto& [index, param] : input_subsystem->GetMotionMappingForDevice(device)) {
        p1->SetMotionParam(index, param);
    }
    Core::HID::NpadStyleIndex style = Core::HID::NpadStyleIndex::Fullkey;
    switch (static_cast<Kind>(device.Get("pad", 0))) {
    case Kind::Dual:
        style = Core::HID::NpadStyleIndex::JoyconDual;
        break;
    case Kind::JoyconLeft:
        style = Core::HID::NpadStyleIndex::JoyconLeft;
        break;
    case Kind::JoyconRight:
        style = Core::HID::NpadStyleIndex::JoyconRight;
        break;
    case Kind::GameCube:
        style = Core::HID::NpadStyleIndex::GameCube;
        break;
    default:
        break;
    }
    if (!emulation_running) {
        p1->SetNpadStyleIndex(style);
    }
    p1->Connect(true);
    p1->SaveCurrentConfig();
    p1->DisableConfiguration();
    config->SaveAllValues();
    switch2_assigned = best;
    const QString name = QString::fromStdString(device.Get("display", "Switch 2 controller"));
    statusBar()->showMessage(tr("%1 is now Player 1").arg(name), 6000);
    LOG_INFO(Frontend, "Switch 2 controllers: {} assigned to Player 1",
             device.Get("display", ""));
}

void MainWindow::ToggleCustomizePanel() {
    if (customize_panel == nullptr) {
        customize_panel = new CustomizePanel(
            [this](bool restyle) {
                if (restyle) {
                    ApplyCustomization();
                    return;
                }
                for (QWidget* const child : game_list->findChildren<QWidget*>()) {
                    child->update();
                }
                UpdateGameDetailsPanel();
                UpdateMenuState();
            },
            [this](Settings::GameListMode mode) { SetGameListMode(mode); },
            [this](u32 size) {
                // As View > Game Icon Size does.
                UISettings::values.game_icon_size.SetValue(size);
                CheckIconSize();
                game_list->UpdateIconSizes();
                game_list->RefreshGameDirectory();
            },
            this);
        connect(customize_panel, &CustomizePanel::CaseArtFolderChanged, this,
                [this] { game_list->RefreshGameDirectory(); });
        connect(customize_panel, &CustomizePanel::OpenHomeMenuRequested, this,
                &MainWindow::LaunchSwitch2HomeMenu);
        connect(customize_panel, &CustomizePanel::CloseRequested, this, [this] {
            customize_panel->hide();
            UpdateGameDetailsPanel();
        });
        ui->horizontalLayout->addWidget(customize_panel);
        customize_panel->hide();
    }
    if (customize_panel->isVisible()) {
        customize_panel->hide();
        UpdateGameDetailsPanel();
        return;
    }
    customize_panel->Refresh();
    customize_panel->setVisible(!emulation_running);
    UpdateGameDetailsPanel();
}

void MainWindow::UpdateGameDetailsPanel() {
    if (game_details_panel == nullptr) {
        return;
    }
    // The list view has its own columns; the Customize panel takes the same place.
    const auto mode = UISettings::values.game_list_mode.GetValue();
    const bool show = UISettings::values.show_game_details.GetValue() &&
                      !emulation_running && game_list->isVisible() &&
                      mode != Settings::GameListMode::TreeView &&
                      mode != Settings::GameListMode::Switch2View &&
                      (customize_panel == nullptr || !customize_panel->isVisible()) &&
                      game_list->SelectedGame().isValid();
    game_details_panel->setVisible(show);
}

void MainWindow::ApplyCustomization() {
    UpdateUITheme();
    // The parts PhoenixEmu draws itself redraw with the new colours (PhoenixTheme::Generation).
    for (QWidget* const widget : QApplication::topLevelWidgets()) {
        widget->update();
    }
    if (game_list != nullptr) {
        for (QWidget* const child : game_list->findChildren<QWidget*>()) {
            child->update();
        }
    }
}

void MainWindow::SetupUserMenu() {
    auto* const menu = new QMenu(tr("&User"), this);
    menuBar()->insertMenu(ui->menu_Help->menuAction(), menu);
    connect(menu, &QMenu::aboutToShow, this, [this, menu] { FillUserMenu(menu); });
    connect(game_list, &GameList::UserMenuRequested, this, [this](const QPoint& global_pos) {
        QMenu popup(this);
        FillUserMenu(&popup);
        popup.exec(global_pos);
    });
    UpdateHomeUserName();
}

namespace {
QString ProfileName(const Service::Account::ProfileManager& manager, std::size_t index) {
    const auto uuid = manager.GetUser(index);
    Service::Account::ProfileBase profile{};
    if (!uuid || !manager.GetProfileBase(*uuid, profile)) {
        return {};
    }
    return QString::fromStdString(Common::StringFromFixedZeroTerminatedBuffer(
        reinterpret_cast<const char*>(profile.username.data()), profile.username.size()));
}
} // namespace

void MainWindow::FillUserMenu(QMenu* menu) {
    menu->clear();
    const auto& manager = QtCommon::system->GetProfileManager();
    const auto current = static_cast<std::size_t>(Settings::values.current_user.GetValue());
    // A game keeps the user it started with.
    if (emulation_running) {
        menu->addAction(tr("Stop the game to switch users"))->setEnabled(false);
        menu->addSeparator();
    }
    auto* const group = new QActionGroup(menu);
    for (std::size_t i = 0; i < manager.GetUserCount(); ++i) {
        QString name = ProfileName(manager, i);
        if (name.isEmpty()) {
            name = tr("User %1").arg(i + 1);
        }
        auto* const action = menu->addAction(name);
        action->setCheckable(true);
        action->setChecked(i == current);
        action->setEnabled(!emulation_running);
        group->addAction(action);
        connect(action, &QAction::triggered, this,
                [this, i] { SwitchUser(static_cast<int>(i)); });
    }
    menu->addSeparator();
    // The name on the home screen, changed in one step (it is saved in the profile file).
    auto* const rename = menu->addAction(tr("Rename..."));
    rename->setEnabled(!emulation_running && manager.UserExistsIndex(current));
    connect(rename, &QAction::triggered, this, [this, current] {
        auto& profiles = QtCommon::system->GetProfileManager();
        const auto uuid = profiles.GetUser(current);
        Service::Account::ProfileBase profile{};
        if (!uuid || !profiles.GetProfileBase(*uuid, profile)) {
            return;
        }
        bool ok = false;
        const QString name = QInputDialog::getText(
            this, tr("Rename"), tr("Your name:"), QLineEdit::Normal,
            ProfileName(profiles, current), &ok).trimmed();
        if (!ok || name.isEmpty()) {
            return;
        }
        QString fitted = name; // whole characters only, in the 32 bytes a Switch name has
        while (fitted.toUtf8().size() > static_cast<qsizetype>(profile.username.size())) {
            fitted.chop(1);
        }
        const QByteArray utf8 = fitted.toUtf8();
        profile.username.fill(0);
        std::copy(utf8.begin(), utf8.end(), profile.username.begin());
        profiles.SetProfileBase(*uuid, profile);
        profiles.WriteUserSaveFile();
        UpdateHomeUserName();
    });
    connect(menu->addAction(tr("Manage Users...")), &QAction::triggered, this, [this] {
        OnConfigure();
        UpdateHomeUserName();
    });
}

void MainWindow::SwitchUser(int index) {
    if (emulation_running ||
        !QtCommon::system->GetProfileManager().UserExistsIndex(static_cast<std::size_t>(index))) {
        return;
    }
    Settings::values.current_user = index;
    config->SaveAllValues();
    LOG_INFO(Frontend, "Switched to user {}", index);
    UpdateHomeUserName();
}

void MainWindow::UpdateHomeUserName() {
    const auto& manager = QtCommon::system->GetProfileManager();
    QString name = ProfileName(manager, static_cast<std::size_t>(
                                            Settings::values.current_user.GetValue()));
    if (name.isEmpty() && manager.GetUserCount() > 0) {
        name = tr("User %1").arg(Settings::values.current_user.GetValue() + 1);
    }
    game_list->SetUserName(name);
}

void MainWindow::ConnectMenuEvents() {
    // The flame and the PHOENIX wordmark at the left of the top bar (the Ember header, style.qss).
    {
        auto* const brand = new QWidget(menuBar());
        brand->setObjectName(QStringLiteral("PhoenixMenuBrand"));
        auto* const row = new QHBoxLayout(brand);
        row->setContentsMargins(10, 0, 4, 0);
        row->setSpacing(7);
        auto* const flame = new QLabel(brand);
        const qreal dpr = devicePixelRatioF();
        QPixmap icon = windowIcon().pixmap(QSize(18, 18), dpr);
        flame->setPixmap(icon);
        flame->setFixedSize(18, 18);
        auto* const word = new QLabel(QStringLiteral("PHOENIX"), brand);
        word->setObjectName(QStringLiteral("PhoenixMenuBrandText"));
        QFont word_font = word->font();
        word_font.setLetterSpacing(QFont::AbsoluteSpacing, 2.0);
        word->setFont(word_font);
        row->addWidget(flame);
        row->addWidget(word);
        menuBar()->setCornerWidget(brand, Qt::TopLeftCorner);

        // The seam under the bar, burning from ember red to gold and fading out: a strip of its
        // own, since a style sheet border can't be a gradient.
        auto* const seam = new QWidget(menuBar());
        seam->setObjectName(QStringLiteral("PhoenixMenuSeam"));
        seam->setAttribute(Qt::WA_TransparentForMouseEvents);
        seam->setAttribute(Qt::WA_StyledBackground);
        const auto place_seam = [seam, bar = menuBar()] {
            seam->setGeometry(0, bar->height() - 2, bar->width(), 2);
            seam->raise();
        };
        struct SeamFollower : QObject {
            std::function<void()> place;
            bool eventFilter(QObject* watched, QEvent* event) override {
                if (event->type() == QEvent::Resize || event->type() == QEvent::Show) {
                    place();
                }
                return QObject::eventFilter(watched, event);
            }
        };
        auto* const follower = new SeamFollower;
        follower->setParent(seam);
        follower->place = place_seam;
        menuBar()->installEventFilter(follower);
        place_seam();

        // The library's tabs at the bar's right: every game, Switch 2 games, Switch 1 games.
        auto* const tabs = new QWidget(menuBar());
        tabs->setObjectName(QStringLiteral("PhoenixLibraryTabs"));
        tabs->setAttribute(Qt::WA_StyledBackground);
        auto* const tab_row = new QHBoxLayout(tabs);
        tab_row->setContentsMargins(3, 3, 3, 3);
        tab_row->setSpacing(2);
        auto* const tab_group = new QButtonGroup(tabs);
        tab_group->setExclusive(true);
        const QStringList names{tr("All"), tr("Switch 2"), tr("Switch 1")};
        for (int i = 0; i < names.size(); ++i) {
            auto* const tab = new QPushButton(names[i], tabs);
            tab->setObjectName(QStringLiteral("PhoenixLibraryTab"));
            tab->setCheckable(true);
            tab->setCursor(Qt::PointingHandCursor);
            tab->setFocusPolicy(Qt::NoFocus);
            tab->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            tab->setChecked(static_cast<u32>(i) == UISettings::values.library_platform.GetValue());
            tab_group->addButton(tab, i);
            tab_row->addWidget(tab);
        }
        connect(tab_group, &QButtonGroup::idClicked, this,
                [this](int id) { game_list->SetPlatformFilter(static_cast<u32>(id)); });
        auto* const corner = new QWidget(menuBar());
        auto* const corner_row = new QHBoxLayout(corner);
        corner_row->setContentsMargins(0, 1, 10, 3);
        tabs->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        corner_row->addStretch(1);
        corner_row->addWidget(tabs);
        menuBar()->setCornerWidget(corner, Qt::TopRightCorner);
    }
    SetupCustomizeMenu();
    SetupUserMenu();
    const auto connect_menu = [&]<typename Fn>(QAction* action, const Fn& event_fn) {
        connect(action, &QAction::triggered, this, event_fn);
        // Add actions to this window so that hiding menus in fullscreen won't disable them
        addAction(action);
        // Add actions to the render window so that they work outside of single window mode
        render_window->addAction(action);
    };

    // File
    connect_menu(ui->action_Load_File, &MainWindow::OnMenuLoadFile);
    connect_menu(ui->action_Load_Folder, &MainWindow::OnMenuLoadFolder);
    connect_menu(ui->action_Install_File_NAND, &MainWindow::OnMenuInstallToNAND);
    {
        // Adding a game folder from any game list view (the home view has no list row for it).
        auto* const add_folder = new QAction(tr("Add Game Folder..."), this);
        ui->menu_File->insertAction(ui->menu_File->actions().value(0), add_folder);
        connect(add_folder, &QAction::triggered, this, &MainWindow::OnGameListAddDirectory);
    }
    connect_menu(ui->action_Exit, [this] {
        LOG_INFO(Frontend, "Exit chosen (menu or hotkey)");
        // A close already waits on "Are you sure?" (one the system asked for, behind a
        // fullscreen game): Exit is the answer. Calling close() again would do nothing, as Qt
        // counts the first close as still in progress.
        if (close_question != nullptr) {
            close_question->done(QMessageBox::Yes);
            return;
        }
        close();
    });
    connect_menu(ui->action_Load_Amiibo, &MainWindow::OnLoadAmiibo);

    // Emulation
    connect_menu(ui->action_Pause, &MainWindow::OnPauseContinueGame);
    connect_menu(ui->action_Stop, &MainWindow::OnStopGame);
    connect_menu(ui->action_Open_Mods_Page, &MainWindow::OnOpenModsPage);
    connect_menu(ui->action_Open_UserHandbook, &MainWindow::OnOpenUserHandbook);
    connect_menu(ui->action_Restart, &MainWindow::OnRestartGame);
    connect_menu(ui->action_Configure, &MainWindow::OnConfigure);
    // Configure > System > Profiles can change the user too (after OnConfigure's dialog closes).
    connect(ui->action_Configure, &QAction::triggered, this, &MainWindow::UpdateHomeUserName);
    connect_menu(ui->action_Configure_Current_Game, &MainWindow::OnConfigurePerGame);
    {
        auto* const action_quick_menu = new QAction(tr("Quick Settings Menu (F10)"), this);
        action_quick_menu->setShortcut(QKeySequence(Qt::Key_F10));
        ui->menu_Emulation->addAction(action_quick_menu);
        connect_menu(action_quick_menu, &MainWindow::OnToggleQuickMenu);
    }
    {
        auto* const action_quick_sleep = new QAction(tr("Quick Sleep & Resume (Switch Mode)"), this);
        action_quick_sleep->setShortcuts({QKeySequence(Qt::Key_Pause), QKeySequence(Qt::Key_F9)});
        ui->menu_Emulation->addAction(action_quick_sleep);
        connect_menu(action_quick_sleep, &MainWindow::OnQuickSleepResume);
    }
    {
        auto* const action_toggle_music = new QAction(tr("Toggle Home Screen Music (F8)"), this);
        action_toggle_music->setShortcut(QKeySequence(Qt::Key_F8));
        addAction(action_toggle_music);
        connect(action_toggle_music, &QAction::triggered, this, [this] {
            const bool now = !UISettings::values.menu_game_music.GetValue();
            UISettings::values.menu_game_music = now;
            statusBar()->showMessage(now ? tr("Home Screen Music: Enabled") : tr("Home Screen Music: Disabled/Muted"), 3000);
        });
    }

    // View
    connect_menu(ui->action_Fullscreen, &MainWindow::ToggleFullscreen);
    connect_menu(ui->action_Single_Window_Mode, &MainWindow::ToggleWindowMode);
    connect_menu(ui->action_Show_Filter_Bar, &MainWindow::OnToggleFilterBar);
    connect_menu(ui->action_Show_Status_Bar, &MainWindow::OnToggleStatusBar);
    connect_menu(ui->action_Show_Performance_Overlay, &MainWindow::OnTogglePerfOverlay);
#ifdef HAS_RESHADE
    connect_menu(ui->action_Post_Processing_Shaders, &MainWindow::OnPostProcessingShaders);
#else
    ui->action_Post_Processing_Shaders->setVisible(false);
#endif

    connect(ui->action_Preserve_Window_Size, &QAction::triggered, this, [this](bool enabled) {
        UISettings::values.preserve_window_size = enabled;
        OnSaveConfig();
    });

    connect_menu(ui->action_Reset_Window_Size_720, &MainWindow::ResetWindowSize720);
    connect_menu(ui->action_Reset_Window_Size_900, &MainWindow::ResetWindowSize900);
    connect_menu(ui->action_Reset_Window_Size_1080, &MainWindow::ResetWindowSize1080);
    ui->menu_Reset_Window_Size->addActions({ui->action_Reset_Window_Size_720,
                                            ui->action_Reset_Window_Size_900,
                                            ui->action_Reset_Window_Size_1080});

    connect_menu(ui->action_Grid_View, &MainWindow::SetGridView);
    connect_menu(ui->action_Tree_View, &MainWindow::SetTreeView);
    connect_menu(ui->action_Carousel_View, &MainWindow::SetCarouselView);
    connect_menu(ui->action_Switch2_View, &MainWindow::SetSwitch2View);

    game_size_actions = new QActionGroup(this);
    game_size_actions->setExclusive(true);

    for (size_t i = 0; i < default_game_icon_sizes.size(); i++) {
        const auto current_size = UISettings::values.game_icon_size.GetValue();
        const auto size = default_game_icon_sizes[i].first;
        QAction* action = ui->menuGame_Icon_Size->addAction(GetTranslatedGameIconSize(i));
        action->setCheckable(true);

        if (current_size == size)
            action->setChecked(true);

        game_size_actions->addAction(action);

        connect(action, &QAction::triggered, this, [this, size](bool checked) {
            if (checked) {
                UISettings::values.game_icon_size.SetValue(size);
                CheckIconSize();

                game_list->UpdateIconSizes();
                game_list->RefreshGameDirectory();
            }
        });
    }

    CheckIconSize();

    ui->action_Show_Game_Name->setChecked(UISettings::values.show_game_name.GetValue());
    connect(ui->action_Show_Game_Name, &QAction::triggered, this, &MainWindow::ToggleShowGameName);

    // Multiplayer
    connect(ui->action_View_Lobby, &QAction::triggered, multiplayer_state,
            &MultiplayerState::OnViewLobby);
    connect(ui->action_Start_Room, &QAction::triggered, multiplayer_state,
            &MultiplayerState::OnCreateRoom);
    connect(ui->action_Leave_Room, &QAction::triggered, multiplayer_state,
            &MultiplayerState::OnCloseRoom);
    connect(ui->action_Connect_To_Room, &QAction::triggered, multiplayer_state,
            &MultiplayerState::OnDirectConnectToRoom);
    connect(ui->action_Show_Room, &QAction::triggered, multiplayer_state,
            &MultiplayerState::OnOpenNetworkRoom);
    connect(multiplayer_state, &MultiplayerState::SaveConfig, this, &MainWindow::OnSaveConfig);

    // Tools
    connect_menu(ui->action_Launch_PhotoViewer, [this] {
        LaunchFirmwareApplet(u64(Service::AM::AppletProgramId::PhotoViewer), std::nullopt);
    });
    connect_menu(ui->action_Launch_MiiEdit, [this] {
        LaunchFirmwareApplet(u64(Service::AM::AppletProgramId::MiiEdit), std::nullopt);
    });
    connect_menu(ui->action_Launch_Controller, [this] {
        LaunchFirmwareApplet(u64(Service::AM::AppletProgramId::Controller), std::nullopt);
    });
    connect_menu(ui->action_Launch_QLaunch, &MainWindow::LaunchHomeMenu);
    connect_menu(ui->action_Launch_Switch2Home, &MainWindow::LaunchSwitch2HomeMenu);
    // Tools (cabinet)
    connect_menu(ui->action_Launch_Cabinet_Nickname_Owner, [this] {
        LaunchFirmwareApplet(u64(Service::AM::AppletProgramId::Cabinet),
                             {Service::NFP::CabinetMode::StartNicknameAndOwnerSettings});
    });
    connect_menu(ui->action_Launch_Cabinet_Eraser, [this] {
        LaunchFirmwareApplet(u64(Service::AM::AppletProgramId::Cabinet),
                             {Service::NFP::CabinetMode::StartGameDataEraser});
    });
    connect_menu(ui->action_Launch_Cabinet_Restorer, [this] {
        LaunchFirmwareApplet(u64(Service::AM::AppletProgramId::Cabinet),
                             {Service::NFP::CabinetMode::StartRestorer});
    });
    connect_menu(ui->action_Launch_Cabinet_Formatter, [this] {
        LaunchFirmwareApplet(u64(Service::AM::AppletProgramId::Cabinet),
                             {Service::NFP::CabinetMode::StartFormatter});
    });

    connect_menu(ui->action_Desktop, &MainWindow::OnCreateHomeMenuDesktopShortcut);
    connect_menu(ui->action_Application_Menu, &MainWindow::OnCreateHomeMenuApplicationMenuShortcut);
    connect_menu(ui->action_Capture_Screenshot, &MainWindow::OnCaptureScreenshot);

    // TAS
    connect_menu(ui->action_TAS_Start, &MainWindow::OnTasStartStop);
    connect_menu(ui->action_TAS_Record, &MainWindow::OnTasRecord);
    connect_menu(ui->action_TAS_Reset, &MainWindow::OnTasReset);
    connect_menu(ui->action_Configure_Tas, &MainWindow::OnConfigureTas);

    // Tools, kept short: the everyday tools on top, the rest in three submenus (it had grown to
    // nineteen entries, most of them used once).
    {
        QMenu* const tools = ui->menu_Tools;
        for (QAction* action : tools->actions()) {
            tools->removeAction(action);
        }
        tools->addAction(ui->action_Mod_Store);
        tools->addAction(tr("Mods && 60 FPS..."), this, [this] { OnModManagerDialog(0); });
        tools->addAction(tr("Screenshot Album..."), this, &MainWindow::OnAlbumDialog);
        tools->addAction(tr("Save Sync..."), this, &MainWindow::OnSaveSyncDialog);
        tools->addAction(ui->action_Capture_Screenshot);
        tools->addSeparator();

        QMenu* const setup = tools->addMenu(tr("&Setup"));
        setup->addAction(ui->action_Install_Keys);
        setup->addMenu(ui->menuInstall_Firmware);
        setup->addAction(ui->action_Verify_installed_contents);
        setup->addAction(ui->action_Data_Manager);
        setup->addSeparator();
        setup->addAction(tr("Switch 2 Controllers..."), this, [this] {
            Switch2ControllersDialog dialog(input_subsystem.get(), this);
            dialog.exec();
        });

        QMenu* const system_menu = tools->addMenu(tr("S&ystem"));
        system_menu->addMenu(ui->menu_cabinet_applet);
        system_menu->addMenu(ui->menu_Applets);
        system_menu->addMenu(ui->menu_Create_Shortcuts);

        QMenu* const advanced = tools->addMenu(tr("&Advanced"));
        advanced->addAction(tr("Shader Recipes && Precache..."), this,
                            &MainWindow::OnShaderRecipeDialog);
        advanced->addAction(tr("Pipeline Visualizer..."), this, [this] {
            PipelineVisualizerDialog dialog(this);
            dialog.exec();
        });
        // The nx2_switches.txt switches players turn on and off, as checkboxes.
        advanced->addAction(tr("Switch 2 Switches..."), this, [this] {
            Nx2SwitchesDialog dialog(this);
            dialog.exec();
        });
        if (action_capture_glitch != nullptr) {
            advanced->addAction(action_capture_glitch);
        }
        advanced->addMenu(ui->menuTAS);
    }

    // Help
    connect_menu(ui->action_Root_Data_Folder, &MainWindow::OnOpenRootDataFolder);
    connect_menu(ui->action_NAND_Folder, &MainWindow::OnOpenNANDFolder);
    connect_menu(ui->action_SDMC_Folder, &MainWindow::OnOpenSDMCFolder);
    connect_menu(ui->action_Mod_Folder, &MainWindow::OnOpenModFolder);
    connect_menu(ui->action_Log_Folder, &MainWindow::OnOpenLogFolder);

    connect_menu(ui->action_Verify_installed_contents, &MainWindow::OnVerifyInstalledContents);
    connect_menu(ui->action_Firmware_From_Folder, &MainWindow::OnInstallFirmware);
    connect_menu(ui->action_Firmware_From_ZIP, &MainWindow::OnInstallFirmwareFromZIP);
    connect_menu(ui->action_Install_Keys, &MainWindow::OnInstallDecryptionKeys);
    connect_menu(ui->action_About, &MainWindow::OnAbout);
    // Report a Bug (Ctrl+F12) and the reports sent from this PC, in Help above "About".
    {
        auto* const report = new QAction(tr("Report a Bug"), ui->menu_Help);
        report->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_F12));
        ui->menu_Help->insertAction(ui->action_About, report);
        connect(report, &QAction::triggered, this, [this] {
            if (bug_reporter) {
                bug_reporter->Open();
            }
        });
        auto* const sent = new QAction(tr("Sent Reports..."), ui->menu_Help);
        sent->setVisible(bug_reporter && bug_reporter->CanSend());
        ui->menu_Help->insertAction(ui->action_About, sent);
        connect(sent, &QAction::triggered, this, [this] {
            if (bug_reporter && bug_reporter->News()) {
                auto* const dialog = new SentReportsDialog(*bug_reporter->News(), this);
                dialog->show();
                dialog->raise();
                dialog->activateWindow();
            }
        });
    }
    // The PhoenixEmu Architecture & Engine Guide, in Help above "About".
    {
        auto* const guide = new QAction(tr("Architecture & Engine Guide..."), ui->menu_Help);
        ui->menu_Help->insertAction(ui->action_About, guide);
        connect(guide, &QAction::triggered, this, &MainWindow::OnEngineGuide);
    }
    // The PhoenixEmu Discord server, in Help above "About".
    {
        auto* const discord = new QAction(tr("Join the PhoenixEmu Discord..."), ui->menu_Help);
        ui->menu_Help->insertAction(ui->action_About, discord);
        connect(discord, &QAction::triggered, this, [] {
            QDesktopServices::openUrl(QUrl(QStringLiteral("https://discord.gg/mPsZHYeetr")));
        });
    }
    // Check for Updates action
    {
        auto* const check_update = new QAction(tr("Check for Updates..."), ui->menu_Help);
        ui->menu_Help->insertAction(ui->action_About, check_update);
        connect(check_update, &QAction::triggered, this, &MainWindow::OnManualCheckForUpdates);
    }
    connect_menu(ui->action_Eden_Dependencies, &MainWindow::OnEdenDependencies);
    connect_menu(ui->action_Apply_Recommended_Settings, &MainWindow::OnApplyRecommendedSettings);
    connect_menu(ui->action_Restore_Previous_Settings, &MainWindow::OnRestorePreviousSettings);
    connect(ui->menu_Help, &QMenu::aboutToShow, this, [this] {
        ui->action_Apply_Recommended_Settings->setEnabled(!emulation_running);
        ui->action_Restore_Previous_Settings->setEnabled(!emulation_running);
        ui->action_Restore_Previous_Settings->setVisible(
            !Settings::values.recommended_settings_backup.GetValue().empty());
    });
    connect_menu(ui->action_Data_Manager, &MainWindow::OnDataDialog);
    connect_menu(ui->action_Mod_Store, &MainWindow::OnOpenModStore);

#if defined(ENABLE_UPDATE_CHECKER) && (defined(__linux__) || defined(_WIN32))
    auto* restore_action = ui->menu_Help->addAction(tr("Restore Previous Version..."));
    restore_action->setVisible(false);
#ifdef __linux__
    const auto previous_version = [] {
        const std::filesystem::path target{qEnvironmentVariable("APPIMAGE").toStdString()};
        std::error_code ec;
        return !target.empty() && std::filesystem::is_regular_file(
                                      UpdateInstaller::PreviousPath(target), ec)
                   ? target
                   : std::filesystem::path{};
    };
#else
    const auto previous_version = [] {
        const std::filesystem::path backup =
            std::filesystem::path{QCoreApplication::applicationDirPath().toStdWString()} /
            UpdateInstaller::BackupName;
        std::error_code ec;
        return std::filesystem::is_directory(backup, ec) ? backup : std::filesystem::path{};
    };
#endif
    connect(ui->menu_Help, &QMenu::aboutToShow, restore_action,
            [restore_action, previous_version] {
                restore_action->setVisible(!previous_version().empty());
            });
    connect(restore_action, &QAction::triggered, this, [this, previous_version] {
        const auto previous = previous_version();
        if (previous.empty()) {
            return;
        }
        const auto answer = QtCommon::Frontend::Question(
            tr("Restore Previous Version"),
            tr("Go back to the version this one replaced? Your settings and data are not "
               "changed."),
            QtCommon::Frontend::Yes | QtCommon::Frontend::No);
        if (answer != QtCommon::Frontend::Yes) {
            return;
        }
#ifdef __linux__
        const UpdateInstaller::Lock lock{UpdateInstaller::LockPath(previous)};
        std::error_code ec;
        if (!lock.Held()) {
            ec = std::make_error_code(std::errc::device_or_resource_busy);
        }
        if (!lock.Held() || !UpdateInstaller::Rollback(previous, ec)) {
            LOG_ERROR(Frontend, "Could not restore the previous version: {}", ec.message());
            QtCommon::Frontend::Critical(tr("Failed to restore"),
                                         tr("Could not restore the previous version: %1")
                                             .arg(QString::fromStdString(ec.message())));
            return;
        }
        LOG_INFO(Frontend, "Restored the previous version of {}", previous.string());
        UpdateDialog::Restart(this, QString::fromStdString(previous.string()));
#else
        UpdateDialog::LaunchInstaller(this, QString::fromStdWString(previous.wstring()));
#endif
    });
#endif
}

void MainWindow::UpdateMenuState() {
    const bool is_paused = QtCommon::emu_thread == nullptr || !QtCommon::emu_thread->IsRunning();
    const bool is_firmware_available = CheckFirmwarePresence();

    const std::array running_actions{
        ui->action_Stop,
        ui->action_Restart,
        ui->action_Configure_Current_Game,
        ui->action_Pause,
    };

    const std::array applet_actions{
        ui->action_Launch_PhotoViewer,       ui->action_Launch_Cabinet_Nickname_Owner,
        ui->action_Launch_Cabinet_Eraser,    ui->action_Launch_Cabinet_Restorer,
        ui->action_Launch_Cabinet_Formatter, ui->action_Launch_MiiEdit,
        ui->action_Launch_Controller};

    for (QAction* action : running_actions) {
        action->setEnabled(emulation_running);
    }

    ui->action_Firmware_From_Folder->setEnabled(!emulation_running);
    ui->action_Firmware_From_ZIP->setEnabled(!emulation_running);
    ui->action_Install_Keys->setEnabled(!emulation_running);
    ui->action_Mod_Store->setEnabled(!emulation_running);

    for (QAction* action : applet_actions) {
        action->setEnabled(is_firmware_available && !emulation_running);
    }

    const bool custom_home_menu =
        Settings::values.home_menu_applet_mode.GetValue() == Settings::AppletMode::HLE;
    ui->menu_Applets->setEnabled(!emulation_running);
    ui->action_Launch_QLaunch->setEnabled(!emulation_running &&
                                          (is_firmware_available || custom_home_menu));
    ui->action_Launch_QLaunch->setText(custom_home_menu ? tr("&Home Menu (Switch 2-inspired)")
                                                        : tr("&Home Menu (firmware)"));
    ui->action_Launch_Switch2Home->setEnabled(!emulation_running);
    ui->action_Launch_Switch2Home->setVisible(!custom_home_menu);

    ui->action_Capture_Screenshot->setEnabled(emulation_running && !is_paused);

    if (emulation_running && is_paused) {
        ui->action_Pause->setText(tr("&Continue"));
    } else {
        ui->action_Pause->setText(tr("&Pause"));
    }

    multiplayer_state->UpdateNotificationStatus();
}

void MainWindow::SetupPrepareForSleep() {
#ifdef __unix__
    if (auto bus = QDBusConnection::systemBus(); bus.isConnected()) {
        // See https://github.com/ConsoleKit2/ConsoleKit2/issues/150
#ifdef __linux__
        const auto dbus_logind_service = QStringLiteral("org.freedesktop.login1");
        const auto dbus_logind_path = QStringLiteral("/org/freedesktop/login1");
        const auto dbus_logind_manager_if = QStringLiteral("org.freedesktop.login1.Manager");
        // const auto dbus_logind_session_if = QStringLiteral("org.freedesktop.login1.Session");
#else
        const auto dbus_logind_service = QStringLiteral("org.freedesktop.ConsoleKit");
        const auto dbus_logind_path = QStringLiteral("/org/freedesktop/ConsoleKit/Manager");
        const auto dbus_logind_manager_if = QStringLiteral("org.freedesktop.ConsoleKit.Manager");
        // const auto dbus_logind_session_if = QStringLiteral("org.freedesktop.ConsoleKit.Session");
#endif
        const bool success = bus.connect(dbus_logind_service, dbus_logind_path,
                                         dbus_logind_manager_if, QStringLiteral("PrepareForSleep"),
                                         QStringLiteral("b"), this, SLOT(OnPrepareForSleep(bool)));
        if (!success)
            LOG_WARNING(Frontend, "Couldn't register PrepareForSleep signal");
    } else {
        LOG_WARNING(Frontend, "QDBusConnection system bus is not connected");
    }
#endif // __unix__
}

void MainWindow::OnPrepareForSleep(bool prepare_sleep) {
    if (QtCommon::emu_thread == nullptr)
        return;

    if (prepare_sleep) {
        if (QtCommon::emu_thread->IsRunning()) {
            auto_paused = true;
            OnPauseGame();
        }
    } else {
        if (!QtCommon::emu_thread->IsRunning() && auto_paused) {
            auto_paused = false;
            OnStartGame();
        }
    }
}

#ifdef __unix__
std::array<int, 3> MainWindow::sig_interrupt_fds{0, 0, 0};

void MainWindow::SetupSigInterrupts() {
    if (sig_interrupt_fds[2] == 1) {
        return;
    }
    socketpair(AF_UNIX, SOCK_STREAM, 0, sig_interrupt_fds.data());
    sig_interrupt_fds[2] = 1;

    struct sigaction sa;
    sa.sa_sigaction = &MainWindow::HandleSigInterrupt;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESETHAND | SA_SIGINFO;
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);

    sig_interrupt_notifier = new QSocketNotifier(sig_interrupt_fds[1], QSocketNotifier::Read, this);
    connect(sig_interrupt_notifier, &QSocketNotifier::activated, this,
            &MainWindow::OnSigInterruptNotifierActivated);
    connect(this, &MainWindow::SigInterrupt, this, &MainWindow::close);
}

static std::atomic<int> sig_interrupt_sender{};

void MainWindow::HandleSigInterrupt(int sig, siginfo_t* info, void*) {
    if (sig == SIGINT) {
        _exit(1);
    }
    sig_interrupt_sender = info ? static_cast<int>(info->si_pid) : 0;

    // Calling into Qt directly from a signal handler is not safe,
    // so wake up a QSocketNotifier with this hacky write call instead.
    char a = 1;
    int ret = write(sig_interrupt_fds[0], &a, sizeof(a));
    (void)ret;
}

void MainWindow::OnSigInterruptNotifierActivated() {
    sig_interrupt_notifier->setEnabled(false);

    char a;
    int ret = read(sig_interrupt_fds[1], &a, sizeof(a));
    (void)ret;

    sig_interrupt_notifier->setEnabled(true);

    // Who asked: a second SIGTERM ends the process at once, so this may be the last word.
    const int sender = sig_interrupt_sender.load();
    QFile comm{QStringLiteral("/proc/%1/comm").arg(sender)};
    const QString name = comm.open(QFile::ReadOnly) ? QString::fromUtf8(comm.readAll()).trimmed()
                                                    : QStringLiteral("?");
    LOG_WARNING(Frontend, "SIGTERM from process {} ({}): closing", sender, name.toStdString());
    // Memory at that moment: a low-memory daemon is the usual sender.
    for (const char* const path : {"/proc/self/status", "/proc/meminfo"}) {
        QFile status{QString::fromLatin1(path)};
        if (!status.open(QFile::ReadOnly)) {
            continue;
        }
        for (const QByteArray& line : status.readAll().split('\n')) {
            if (line.startsWith("VmRSS") || line.startsWith("VmSwap") ||
                line.startsWith("Rss") || line.startsWith("MemTotal") ||
                line.startsWith("MemAvailable") || line.startsWith("Shmem:") ||
                line.startsWith("SwapTotal") || line.startsWith("SwapFree")) {
                LOG_WARNING(Frontend, "  {}", line.simplified().toStdString());
            }
        }
    }
    Common::Log::Stop(); // flush

    emit SigInterrupt();
}
#endif // __unix__

void MainWindow::PreventOSSleep() {
#ifdef _WIN32
    SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED);
#elif defined(__APPLE__)
    if (sleep_assertion_id == 0) {
        sleep_assertion_id = MacOS::PreventSleep();
    }
#else
    SDL_DisableScreenSaver();
#endif
}

void MainWindow::AllowOSSleep() {
#ifdef _WIN32
    SetThreadExecutionState(ES_CONTINUOUS);
#elif defined(__APPLE__)
    if (sleep_assertion_id != 0) {
        MacOS::AllowSleep(sleep_assertion_id);
        sleep_assertion_id = 0;
    }
#else
    SDL_EnableScreenSaver();
#endif
}

bool MainWindow::LoadROM(const QString& filename, Service::AM::FrontendAppletParameters params) {
    last_launch_failure_reason.clear();
    // Shutdown previous session if the emu thread is still active...
    if (QtCommon::emu_thread != nullptr)
        ShutdownGame();

    if (UISettings::values.has_broken_vulkan &&
        Settings::values.renderer_backend.GetValue() == Settings::RendererBackend::Vulkan) {
        last_launch_failure_reason = "video_core";
        LOG_CRITICAL(Frontend, "Refusing a Vulkan game start: Vulkan failed the startup probe");
        QMessageBox::critical(this, tr("Vulkan is not available"),
                              tr("Vulkan failed to initialize when PhoenixEmu started, so games "
                                 "cannot run with Vulkan. Update or repair the GPU driver and "
                                 "restart PhoenixEmu, or choose another backend under "
                                 "Configure > Graphics."));
        return false;
    }

    if (!render_window->InitRenderTarget()) {
        last_launch_failure_reason = "video_core";
        return false;
    }

    QtCommon::system->SetFilesystem(QtCommon::vfs);

    if (params.launch_type == Service::AM::LaunchType::FrontendInitiated)
        QtCommon::system->GetUserChannel().clear();

    QtCommon::system->SetFrontendAppletSet({
        std::make_unique<QtAmiiboSettings>(*this), // Amiibo Settings
        (Settings::values.controller_applet_mode.GetValue() == Settings::AppletMode::Disabled)
            ? nullptr
            : std::make_unique<QtControllerSelector>(*this), // Controller Selector
        std::make_unique<QtErrorDisplay>(*this),             // Error Display
        nullptr,                                             // Mii Editor
        nullptr,                                             // Parental Controls
        nullptr,                                             // Photo Viewer
        std::make_unique<QtProfileSelector>(*this),          // Profile Selector
        std::make_unique<QtSoftwareKeyboard>(*this),         // Software Keyboard
        std::make_unique<QtWebBrowser>(*this),               // Web Browser
        nullptr,                                             // Net Connect
    });

    /** firmware check */

    if (!QtCommon::Content::CheckGameFirmware(params.program_id)) {
        last_launch_failure_reason = "system_files";
        return false;
    }

    /** Exec */
    const Core::SystemResultStatus result{
        QtCommon::system->TryLoad(*render_window, filename.toStdString(), params)};

    if (result != Core::SystemResultStatus::Success) {
        switch (result) {
        case Core::SystemResultStatus::ErrorMemoryAllocation:
            last_launch_failure_reason = "memory";
            QMessageBox::critical(
                this, tr("Not enough memory to start the game"),
                tr("PhoenixEmu could not allocate the game's memory. Close other applications and "
                   "check that your system has enough available memory and paging-file space, "
                   "then try again."));
            break;
        case Core::SystemResultStatus::ErrorGetLoader:
            last_launch_failure_reason = "unknown";
            LOG_CRITICAL(Frontend, "Failed to obtain loader for {}!", filename.toStdString());
            QMessageBox::critical(this, tr("Error while loading ROM!"),
                                  tr("The ROM format is not supported."));
            break;
        case Core::SystemResultStatus::ErrorVideoCore:
            last_launch_failure_reason = "video_core";
            QMessageBox::critical(
                this, tr("An error occurred initializing the video core."),
                tr("This is usually caused by outdated GPU drivers. "
                   "Please see the log for more details. See: "
                   "<a href='https://git.eden-emu.dev/eden-emu/eden/src/branch/master/docs/user/HowToAccessLogs.md'>"
                   "How to access log files</a>."));
            break;
        default:
            last_launch_failure_reason = "unknown";
            if (result > Core::SystemResultStatus::ErrorLoader) {
                const u16 loader_id = static_cast<u16>(Core::SystemResultStatus::ErrorLoader);
                const u16 error_id = static_cast<u16>(result) - loader_id;
                const std::string error_code = fmt::format("({:04X}-{:04X})", loader_id, error_id);
                LOG_CRITICAL(Frontend, "Failed to load ROM! {}", error_code);

                const auto title =
                    tr("Error while loading ROM! %1", "%1 signifies a numeric error code.")
                        .arg(QString::fromStdString(error_code));
                const auto description =
                    tr("%1<br>Please redump your files or ask on Discord/Stoat for help.",
                       "%1 signifies an error string.")
                        .arg(QString::fromStdString(
                            GetResultStatusString(static_cast<Loader::ResultStatus>(error_id))));

                QMessageBox::critical(this, title, description);
            } else {
                QMessageBox::critical(
                    this, tr("Error while loading ROM!"),
                    tr("An unknown error occurred. Please see the log for more details."));
            }
            break;
        }
        return false;
    }
    current_game_path = filename;

    return true;
}

bool MainWindow::SelectAndSetCurrentUser(
    const Core::Frontend::ProfileSelectParameters& parameters) {
    QtProfileSelectionDialog dialog(*QtCommon::system, this, parameters);
    dialog.setWindowFlags(Qt::Dialog | Qt::CustomizeWindowHint | Qt::WindowTitleHint |
                          Qt::WindowSystemMenuHint | Qt::WindowCloseButtonHint);
    dialog.setWindowModality(Qt::WindowModal);

    if (dialog.exec() == QDialog::Rejected) {
        return false;
    }

    Settings::values.current_user = dialog.GetIndex();
    return true;
}

namespace {

using Service::AM::AppletId;
using Service::AM::AppletProgramId;

constexpr std::array FirmwareApplets{
    std::pair{AppletProgramId::OverlayDisplay, AppletId::OverlayDisplay},
    std::pair{AppletProgramId::QLaunch, AppletId::QLaunch},
    std::pair{AppletProgramId::Starter, AppletId::Starter},
    std::pair{AppletProgramId::Auth, AppletId::Auth},
    std::pair{AppletProgramId::Cabinet, AppletId::Cabinet},
    std::pair{AppletProgramId::Controller, AppletId::Controller},
    std::pair{AppletProgramId::DataErase, AppletId::DataErase},
    std::pair{AppletProgramId::Error, AppletId::Error},
    std::pair{AppletProgramId::NetConnect, AppletId::NetConnect},
    std::pair{AppletProgramId::ProfileSelect, AppletId::ProfileSelect},
    std::pair{AppletProgramId::SoftwareKeyboard, AppletId::SoftwareKeyboard},
    std::pair{AppletProgramId::MiiEdit, AppletId::MiiEdit},
    std::pair{AppletProgramId::Web, AppletId::Web},
    std::pair{AppletProgramId::Shop, AppletId::Shop},
    std::pair{AppletProgramId::PhotoViewer, AppletId::PhotoViewer},
    std::pair{AppletProgramId::Settings, AppletId::Settings},
    std::pair{AppletProgramId::OfflineWeb, AppletId::OfflineWeb},
    std::pair{AppletProgramId::LoginShare, AppletId::LoginShare},
    std::pair{AppletProgramId::WebAuth, AppletId::WebAuth},
    std::pair{AppletProgramId::MyPage, AppletId::MyPage},
};

AppletId AppletIdOf(AppletProgramId program_id) {
    const auto it = std::ranges::find(FirmwareApplets, program_id,
                                      &decltype(FirmwareApplets)::value_type::first);
    return it != FirmwareApplets.end() ? it->second : AppletId::None;
}

/// The program ID of the installed firmware applet whose program is this file, or 0.
u64 FirmwareAppletAt(const QString& filename) {
    const auto* const nand = QtCommon::system->GetFileSystemController().GetSystemNANDContents();
    if (nand == nullptr) {
        return 0;
    }
    const QFileInfo file{filename};
    for (const auto& [program_id, applet_id] : FirmwareApplets) {
        const auto nca = nand->GetEntryRaw(u64(program_id), FileSys::ContentRecordType::Program);
        if (nca && QFileInfo{QString::fromStdString(nca->GetFullPath())} == file) {
            return u64(program_id);
        }
    }
    return 0;
}

} // Anonymous namespace

void MainWindow::BootGame(const QString& filename, Service::AM::FrontendAppletParameters params,
                          StartGameType type) {
#ifdef LICHII_NX_TOOLS
    if (nx_metadata_write_in_progress) {
        QMessageBox::information(this, tr("NX Archive"),
                                 tr("Wait for the NX metadata edit to finish before starting a game."));
        return;
    }
#endif
    if (nup_running && filename.toStdString() == nup_source_path) {
        QMessageBox::information(this, tr("Conversion in Progress"),
                                 tr("This game cannot be started while its dump is being "
                                    "converted."));
        return;
    }
    if (shader_warm_dialog && shader_warm_dialog->IsRunning()) {
        QMessageBox::information(this, tr("Shader Precache in Progress"),
                                 tr("Games cannot be started while the shader precache is being "
                                    "built. Wait for it to finish or cancel it."));
        shader_warm_dialog->raise();
        shader_warm_dialog->activateWindow();
        return;
    }
    if (boot_in_progress || close_pending || mod_store_open || shutdown_game_in_progress) {
        return;
    }
    // Restart, the recent files and the command line know only the file. An applet started as an
    // application doesn't get the arguments it needs.
    if (params.applet_id == Service::AM::AppletId::Application) {
        if (const u64 applet = FirmwareAppletAt(filename); applet != 0) {
            params = LibraryAppletParameters(applet, AppletIdOf(AppletProgramId(applet)));
        }
    }
    boot_in_progress = true;
    game_list->SetScanEnabled(false);
    QElapsedTimer boot_timer;
    boot_timer.start();
    SCOPE_EXIT {
        boot_in_progress = false;
        LOG_INFO(Frontend, "Launch finished: elapsed_ms={} running={}", boot_timer.elapsed(),
                 emulation_running);
        if (!emulation_running && !close_pending) {
            game_list->SetScanEnabled(true);
            game_list->PopulateAsync(UISettings::values.game_dirs);
        }
        if (close_pending) {
            QTimer::singleShot(0, this, &QWidget::close);
        }
    };
    if (emulation_running) {
        ShutdownGame();
    }
    if (close_pending) {
        return;
    }
    LOG_INFO(Frontend, "PhoenixEmu starting...");
    report_session.reset();
    game_list->SetReportableProgramId(0);

    if (params.program_id == 0 ||
        params.program_id > static_cast<u64>(Service::AM::AppletProgramId::MaxProgramId)) {
        StoreRecentFile(filename); // Put the filename on top of the list
    }

    // Save configurations
    UpdateUISettings();
    game_list->SaveInterfaceLayout();
    config->SaveAllValues();

    u64 title_id{0};

    last_filename_booted = filename;

    QtCommon::Content::configureFilesystemProvider(filename.toStdString());
    const auto v_file = Core::GetGameFileFromPath(QtCommon::vfs, filename.toUtf8().constData());
    const auto loader =
        Loader::GetLoader(*QtCommon::system, v_file, params.program_id, params.program_index);

    if (loader != nullptr && loader->ReadProgramId(title_id) == Loader::ResultStatus::Success &&
        type == StartGameType::Normal) {
        // Load per game settings
        const auto file_path =
            std::filesystem::path{Common::U16StringFromBuffer(filename.utf16(), filename.size())};
        const auto config_file_name = title_id == 0
                                          ? Common::FS::PathToUTF8String(file_path.filename())
                                          : fmt::format("{:016X}", title_id);
        QtConfig per_game_config(config_file_name, Config::ConfigType::PerGameConfig);
        QtCommon::system->HIDCore().ReloadInputDevices();
        QtCommon::system->ApplySettings();
    }

    if (title_id == Settings::MarioKartWorldProgramId && !asked_recommended_mkw_settings) {
        asked_recommended_mkw_settings = true;
        use_recommended_mkw_settings =
            QMessageBox::question(
                this, tr("Recommended Mario Kart World settings"),
                tr("Use the recommended settings for Mario Kart World?\n\n"
                   "Vulkan, 1x resolution, GPU Fast, asynchronous shaders, BC3, conservative VRAM, "
                   "reactive flushing off, FIFO Relaxed VSync, handheld mode, ScaleForce, and "
                   "FXAA.\n\n"
                   "They apply to Mario Kart World until PhoenixEmu is closed. Your saved settings "
                   "are not changed."),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes;
        LOG_INFO(Config, "MKW recommended settings accepted: {}", use_recommended_mkw_settings);
    }
    if (Settings::ApplyMarioKartWorldPreset(Settings::values, title_id,
                                          use_recommended_mkw_settings)) {
        QtCommon::system->ApplySettings();
        Settings::UpdateGPUAccuracy();
        LOG_INFO(Config, "Applied recommended MKW settings after per-game configuration");
    }

    if (title_id == Settings::PokokpiaProgramId && !asked_recommended_pokopia_settings) {
        asked_recommended_pokopia_settings = true;
        use_recommended_pokopia_settings =
            QMessageBox::question(
                this, tr("Recommended Pokopia settings"),
                tr("Use the recommended settings for Pokopia?\n\n"
                   "Vulkan, 1x resolution, GPU Fast, asynchronous shaders, precache shaders, "
                   "BC3 ASTC, conservative VRAM, reactive flushing off, FIFO Relaxed VSync, "
                   "async draws (Transient), 4ms pipeline wait, boosted GPU clock, and pinned "
                   "GPU threads.\n\n"
                   "They apply to Pokopia until PhoenixEmu is closed. Your saved settings "
                   "are not changed."),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) == QMessageBox::Yes;
        LOG_INFO(Config, "Pokopia recommended settings accepted: {}",
                 use_recommended_pokopia_settings);
    }
    if (Settings::ApplyPokopiaPreset(Settings::values, title_id,
                                     use_recommended_pokopia_settings)) {
        QtCommon::system->ApplySettings();
        Settings::UpdateGPUAccuracy();
        LOG_INFO(Config, "Applied recommended Pokopia settings after per-game configuration");
    }

    if (title_id == Settings::HyruleWarriorsProgramId &&
        !asked_recommended_hyrule_warriors_settings) {
        asked_recommended_hyrule_warriors_settings = true;
        use_recommended_hyrule_warriors_settings =
            QMessageBox::question(
                this, tr("Recommended Hyrule Warriors settings"),
                tr("Use the recommended settings for Hyrule Warriors: Age of Imprisonment?\n\n"
                   "Vulkan, 1x resolution, GPU Fast, asynchronous shaders, BC3 ASTC, auto VRAM, "
                   "docked mode, ScaleForce, and FXAA.\n\n"
                   "They apply to this title until PhoenixEmu is closed. Your saved settings "
                   "are not changed."),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) == QMessageBox::Yes;
        LOG_INFO(Config, "Hyrule Warriors recommended settings accepted: {}",
                 use_recommended_hyrule_warriors_settings);
    }
    if (Settings::ApplyHyruleWarriorsPreset(Settings::values, title_id,
                                            use_recommended_hyrule_warriors_settings)) {
        QtCommon::system->ApplySettings();
        Settings::UpdateGPUAccuracy();
        LOG_INFO(Config, "Applied recommended Hyrule Warriors settings after per-game configuration");
    }

    if (title_id == Settings::YoshiProgramId && !asked_recommended_yoshi_settings) {
        asked_recommended_yoshi_settings = true;
        use_recommended_yoshi_settings =
            QMessageBox::question(
                this, tr("Recommended Yoshi settings"),
                tr("Use the recommended settings for Yoshi and the Mysterious Book?\n\n"
                   "Vulkan, 1x resolution, GPU Fast, asynchronous shaders, BC3 ASTC, auto VRAM, "
                   "docked mode, ScaleForce, and AA off.\n\n"
                   "They apply to this title until PhoenixEmu is closed. Your saved settings "
                   "are not changed."),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) == QMessageBox::Yes;
        LOG_INFO(Config, "Yoshi recommended settings accepted: {}", use_recommended_yoshi_settings);
    }
    if (Settings::ApplyYoshiPreset(Settings::values, title_id, use_recommended_yoshi_settings)) {
        QtCommon::system->ApplySettings();
        Settings::UpdateGPUAccuracy();
        LOG_INFO(Config, "Applied recommended Yoshi settings after per-game configuration");
    }

    if (title_id == Settings::SplatoonRaidersProgramId &&
        !asked_recommended_splatoon_raiders_settings) {
        asked_recommended_splatoon_raiders_settings = true;
        use_recommended_splatoon_raiders_settings =
            QMessageBox::question(
                this, tr("Recommended Splatoon Raiders settings"),
                tr("Use the recommended settings for Splatoon Raiders?\n\n"
                   "Mailbox VSync.\n\n"
                   "They apply to Splatoon Raiders until PhoenixEmu is closed. Your saved settings "
                   "are not changed."),
                QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) == QMessageBox::Yes;
        LOG_INFO(Config, "Splatoon Raiders recommended settings accepted: {}",
                 use_recommended_splatoon_raiders_settings);
    }
    if (Settings::ApplySplatoonRaidersPreset(Settings::values, title_id,
                                             use_recommended_splatoon_raiders_settings)) {
        QtCommon::system->ApplySettings();
        LOG_INFO(Config, "Applied recommended Splatoon Raiders settings after per-game configuration");
    }
    PrepareShaderPrecache(title_id, std::filesystem::path{filename.toStdU16String()});
    Settings::LogSettings();

    if (UISettings::values.select_user_on_boot && !user_flag_cmd_line) {
        const Core::Frontend::ProfileSelectParameters parameters{
            .mode = Service::AM::Frontend::UiMode::UserSelector,
            .invalid_uid_list = {},
            .display_options = {},
            .purpose = Service::AM::Frontend::UserSelectionPurpose::General,
        };
        if (SelectAndSetCurrentUser(parameters) == false) {
            return;
        }
    }

    // If the user specifies -u (successfully) on the cmd line, don't prompt for a user on first
    // game startup only. If the user stops emulation and starts a new one, go back to the expected
    // behavior of asking.
    user_flag_cmd_line = false;

    FileSys::VirtualFile prepared_romfs;
    if (loader && loader->GetFileType() == Loader::FileType::DeconstructedRomDirectory) {
        QProgressDialog progress(tr("Preparing game files..."), QString{}, 0, 0, this);
        progress.setWindowModality(Qt::ApplicationModal);
        progress.setWindowFlag(Qt::WindowCloseButtonHint, false);
        progress.setCancelButton(nullptr);
        progress.setMinimumDuration(0);
        QFutureWatcher<FileSys::VirtualFile> watcher;
        QEventLoop loop;
        connect(&watcher, &QFutureWatcher<FileSys::VirtualFile>::finished, &loop, &QEventLoop::quit);
        watcher.setFuture(QtConcurrent::run([&loader] {
            FileSys::VirtualFile image;
            loader->ReadRomFS(image);
            return image;
        }));
        progress.show();
        loop.exec();
        try {
            prepared_romfs = watcher.result();
        } catch (const std::exception& error) {
            LOG_ERROR(Frontend, "Loose RomFS preparation failed: {}", error.what());
            QMessageBox::critical(this, tr("Unable to prepare game files"),
                                  tr("Game preparation failed. See the log for details."));
            return;
        }
        if (close_pending) {
            return;
        }
    }

    if (loader && Common::Nextendo::OnlinePlayActive()) {
        QProgressDialog progress(tr("Checking online patches..."), QString{}, 0, 0, this);
        progress.setWindowModality(Qt::ApplicationModal);
        progress.setWindowFlag(Qt::WindowCloseButtonHint, false);
        progress.setCancelButton(nullptr);
        progress.setMinimumDuration(0);
        QFutureWatcher<void> watcher;
        QEventLoop loop;
        connect(&watcher, &QFutureWatcher<void>::finished, &loop, &QEventLoop::quit);
        watcher.setFuture(QtConcurrent::run([&loader, title_id] {
            Common::NplnPatchCatalog::PrepareForGame(
                title_id, [&] { return loader->ReadMainBuildIdHex(*QtCommon::system); });
            Service::BCAT::Nextendo::PrepareForGame(title_id);
        }));
        progress.show();
        loop.exec();
        if (close_pending) {
            return;
        }
    }

#ifdef _WIN32
    // Windows gives a game memory from RAM and the page file. With little RAM and the page file's
    // drive nearly full it can't grow, and the game ended without a word a second into booting
    // (Pokopia on 8 GB with 6 GB free on C:). Say so first, while it can still be fixed.
    {
        const bool switch2 =
            v_file != nullptr &&
            Loader::IsSwitch2Program(v_file, params.program_id, params.program_index);
        constexpr u64 GiB = 1ULL << 30;
        const u64 needed = switch2 ? 15 * GiB : 7 * GiB; // what games have taken here, rounded up
        MEMORYSTATUSEX status{};
        status.dwLength = sizeof(status);
        wchar_t windows_dir[MAX_PATH]{};
        ULARGE_INTEGER disk_free{};
        if (GlobalMemoryStatusEx(&status) && GetSystemWindowsDirectoryW(windows_dir, MAX_PATH) >= 3) {
            const std::wstring drive(windows_dir, 3); // "C:\", where the page file grows
            GetDiskFreeSpaceExW(drive.c_str(), &disk_free, nullptr, nullptr);
            // Windows keeps a little of the drive for itself.
            const u64 growth = disk_free.QuadPart > 2 * GiB ? disk_free.QuadPart - 2 * GiB : 0;
            const u64 room = status.ullAvailPageFile + growth;
            if (room < needed) {
                const auto gb = [](u64 bytes) {
                    return QString::number(static_cast<double>(bytes) / (1ULL << 30), 'f', 1);
                };
                const QString letter = QString::fromWCharArray(windows_dir, 2);
                LOG_WARNING(Frontend, "Low memory before boot: room {} MiB, game needs about {} MiB",
                            room >> 20, needed >> 20);
                QMessageBox box(QMessageBox::Warning, tr("Not Enough Memory"),
                                tr("This game needs about %1 GB of memory, but Windows can only "
                                   "give it about %2 GB right now (%3 GB of RAM and page file "
                                   "free, and %4 GB free on %5 for the page file to grow).\n\n"
                                   "The game will likely close by itself while it loads. To fix "
                                   "it, free up at least %6 GB on %5, or close other programs "
                                   "(browsers, Discord) first.")
                                    .arg(gb(needed), gb(room), gb(status.ullAvailPageFile),
                                         gb(disk_free.QuadPart), letter, gb(needed - room)),
                                QMessageBox::NoButton, this);
                auto* const start = box.addButton(tr("Start Anyway"), QMessageBox::AcceptRole);
                box.addButton(QMessageBox::Cancel);
                box.setDefaultButton(QMessageBox::Cancel);
                box.exec();
                if (box.clickedButton() != start) {
                    return;
                }
            }
        }
    }
#endif

    UpdateBugReportGame(title_id);
    QElapsedTimer load_timer;
    load_timer.start();
    if (!LoadROM(filename, params)) {
        LOG_ERROR(Frontend, "Core load failed: elapsed_ms={}", load_timer.elapsed());
        if (bug_reporter) {
            bug_reporter->ReportLaunchFailure(last_launch_failure_reason.empty()
                                                  ? "unknown"
                                                  : last_launch_failure_reason);
            bug_reporter->ClearGame();
        }
        return;
    }
    LOG_INFO(Frontend, "Core load completed: elapsed_ms={}", load_timer.elapsed());
    UpdateBugReportGame(QtCommon::system->GetApplicationProcessProgramID());

    const auto report_program_id = QtCommon::system->GetApplicationProcessProgramID();
    if (Settings::CurrentProgramIsSwitch2() && report_program_id != 0) {
        auto& session = report_session.emplace();
        session.program_id = report_program_id;
        const FileSys::PatchManager pm(report_program_id,
                                       QtCommon::system->GetFileSystemController(),
                                       QtCommon::system->GetContentProvider());
        if (const auto metadata = pm.GetControlMetadata(); metadata.first) {
            session.title = QString::fromStdString(metadata.first->GetApplicationName());
            session.game_version = QString::fromStdString(metadata.first->GetVersionString());
        }
        if (session.title.trimmed().isEmpty()) {
            std::string title;
            if (QtCommon::system->GetGameName(title) == Loader::ResultStatus::Success) {
                session.title = QString::fromStdString(title);
            }
        }
        FileSys::VirtualFile update_raw;
        auto& report_loader = QtCommon::system->GetAppLoader();
        report_loader.ReadUpdateRaw(update_raw);
        QList<CompatibilityReporting::Addon> mods;
        QList<CompatibilityReporting::Addon> updates;
        for (const auto& patch : pm.GetPatches(update_raw, &report_loader)) {
            auto* entries = patch.type == FileSys::PatchType::Mod      ? &mods
                            : patch.type == FileSys::PatchType::Update ? &updates
                                                                       : nullptr;
            if (entries) {
                entries->push_back({QString::fromStdString(patch.name),
                                    QString::fromStdString(patch.version), patch.enabled});
            }
        }
        if (report_loader.GetFileType() == Loader::FileType::NUP) {
            std::string version;
            if (report_loader.ReadDisplayVersion(version) == Loader::ResultStatus::Success &&
                !version.empty()) {
                session.game_version = QString::fromStdString(version);
            }
            // A base-only NUP has no separate update entry, but its version is still useful.
            if (updates.empty() && !session.game_version.isEmpty()) {
                updates.push_back({QStringLiteral("Loaded NUP package"), session.game_version, true});
            }
        }
        session.mods = CompatibilityReporting::SummarizeEnabledAddons(mods);
        session.updates = CompatibilityReporting::SummarizeEnabledAddons(updates);
        session.build = QStringLiteral("PhoenixEmu %1 (%2)")
                            .arg(QString::fromUtf8(Common::g_build_version),
                                 QString::fromUtf8(Common::g_scm_rev).left(12));
#ifdef ARCHITECTURE_x86_64
        session.cpu = QString::fromLatin1(Common::g_cpu_caps.cpu_string,
                                          sizeof(Common::g_cpu_caps.cpu_string))
                          .section(QChar{}, 0, 0)
                          .trimmed();
#endif
        session.os = QSysInfo::prettyProductName();
        const auto memory = Common::GetMemInfo().TotalPhysicalMemory;
        if (memory != 0) {
            session.ram =
                QStringLiteral("%1 GiB").arg(double(memory) / (1024 * 1024 * 1024), 0, 'f', 1);
        }
        const auto& device_info = QtCommon::system->Renderer().GetDeviceInfo();
        session.gpu = QString::fromStdString(device_info.model);
        session.driver = QString::fromStdString(device_info.driver);
        session.graphics_api = QString::fromStdString(device_info.api);
        session.settings =
            QStringLiteral("Launch settings: %1 mode; resolution scale %2x; "
                           "GPU accuracy %3; asynchronous shaders %4.")
                .arg(Settings::IsDockedMode() ? QStringLiteral("Docked")
                                              : QStringLiteral("Handheld"))
                .arg(Settings::values.resolution_info.up_factor)
                .arg(Settings::values.gpu_accuracy.GetValue() == Settings::GpuAccuracy::High
                         ? QStringLiteral("High")
                         : QStringLiteral("Low"))
                .arg(Settings::values.use_asynchronous_shaders.GetValue() ? QStringLiteral("on")
                                                                          : QStringLiteral("off"));
    }

    QtCommon::system->SetShuttingDown(false);
    game_list->setDisabled(true);

    // Create and start the emulation thread
    QtCommon::emu_thread = std::make_unique<EmuThread>();
    emit EmulationStarting();
    QtCommon::emu_thread->start();

    // Load pkmod native plugins for this game
    if (title_id != 0) {
        pkmod_loader_.LoadAll(title_id);
    }

    // Register an ExecuteProgram callback such that Core can execute a sub-program
    QtCommon::system->RegisterExecuteProgramCallback(
        [this](std::size_t program_index_) { render_window->ExecuteProgram(program_index_); });

    QtCommon::system->RegisterExitCallback([this] {
        QtCommon::emu_thread->ForceStop();
        render_window->Exit();
    });

    QtCommon::system->RegisterApplicationChangedCallback([this](u64 changed_program_id) {
        if (QtCommon::emu_thread)
            QtCommon::emu_thread->RequestDiskShaderCacheReload(changed_program_id);

        QMetaObject::invokeMethod(
            this, [this, changed_program_id] { this->OnApplicationChanged(changed_program_id); },
            Qt::QueuedConnection);
    });

    connect(render_window, &GRenderWindow::Closed, this, &MainWindow::OnStopGame);
    connect(render_window, &GRenderWindow::MouseActivity, this, &MainWindow::OnMouseActivity);

    connect(QtCommon::emu_thread.get(), &EmuThread::LoadProgress, loading_screen,
            &LoadingScreen::OnLoadProgress, Qt::QueuedConnection);

    connect(
        QtCommon::emu_thread.get(), &EmuThread::ShaderCacheReloadStarted, this,
        [this] {
            loading_screen->Prepare(QtCommon::system->GetAppLoader());
            loading_screen->show();
            render_window->hide();
        },
        Qt::QueuedConnection);

    connect(
        QtCommon::emu_thread.get(), &EmuThread::ShaderCacheReloadFinished, this,
        [this] {
            loading_screen->OnLoadComplete();
        },
        Qt::QueuedConnection);

    // Update the GUI
    UpdateStatusButtons();
    if (ui->action_Single_Window_Mode->isChecked()) {
        game_list->hide();
        game_list_placeholder->hide();
    }
    if (customize_panel != nullptr) {
        customize_panel->hide(); // it customizes the home screen
    }
    if (game_details_panel != nullptr) {
        game_details_panel->hide();
    }
    renderer_status_button->setDisabled(true);
    frame_gen_status_button->setDisabled(true);
    upscale_status_button->setDisabled(true);
    upscale_frames = 0;
    upscale_running = false;
    frame_gen_state = VideoCore::FrameGenState::Pending;
    frame_gen_frames = 0;
    frame_gen_generating = false;
    refresh_button->setDisabled(true);
    SetFPSSuffix();

    if (UISettings::values.hide_mouse || Settings::values.mouse_panning) {
        render_window->installEventFilter(render_window);
        render_window->setAttribute(Qt::WA_Hover, true);
    }

    if (UISettings::values.hide_mouse) {
        mouse_hide_timer.start();
    }

    render_window->InitializeCamera();

    std::string title_name;
    std::string title_version;
    const auto res = QtCommon::system->GetGameName(title_name);

    const auto metadata = [title_id] {
        const FileSys::PatchManager pm(title_id, QtCommon::system->GetFileSystemController(),
                                       QtCommon::system->GetContentProvider());
        return pm.GetControlMetadata();
    }();
    if (metadata.first != nullptr) {
        title_version = metadata.first->GetVersionString();
        title_name = metadata.first->GetApplicationName();
    } else if (FileSys::NACP control; QtCommon::system->GetAppLoader().ReadControlData(control) ==
                                      Loader::ResultStatus::Success) {
        title_version = control.GetVersionString();
    }
    if (res != Loader::ResultStatus::Success || title_name.empty()) {
        title_name = Common::FS::PathToUTF8String(
            std::filesystem::path{Common::U16StringFromBuffer(filename.utf16(), filename.size())}
                .filename());
    }
    const bool is_64bit = QtCommon::system->Kernel().ApplicationProcess()->Is64Bit();
    const auto instruction_set_suffix = is_64bit ? tr("(64-bit)") : tr("(32-bit)");
    title_name = tr("%1 %2", "%1 is the title name. %2 indicates if the title is 64-bit or 32-bit")
                     .arg(QString::fromStdString(title_name), instruction_set_suffix)
                     .toStdString();
    LOG_INFO(Frontend, "Booting game: {:016X} | {} | {}", title_id, title_name, title_version);
    const auto gpu_vendor = QtCommon::system->GPU().Renderer().GetDeviceVendor();
    UpdateWindowTitle(title_name, title_version, gpu_vendor);

    loading_screen->Prepare(QtCommon::system->GetAppLoader());
    loading_screen->show();
    // The start chime, over the game's music, which plays on through the loading screen (also
    // when the game was started some other way than from the list).
    MenuSounds::Chime();
    MenuSounds::StartGame(filename.toStdString(), title_id);
    // PHOENIXEMU_GLITCH_TEST=<seconds> (test): Capture Glitch that long after the game starts.
    if (const char* const glitch_test = std::getenv("PHOENIXEMU_GLITCH_TEST"); glitch_test != nullptr) {
        QTimer::singleShot(std::max(1, std::atoi(glitch_test)) * 1000, this,
                           &MainWindow::OnCaptureGlitch);
    }

    emulation_running = true;
    update_input_timer.setInterval(default_input_update_timeout);
    session_timer.start();
    UpdateSessionTimer();
    status_bar_update_timer.start(500);
    if (ui->action_Fullscreen->isChecked()) {
        ShowFullscreen();
    } else if (!UISettings::values.preserve_window_size.GetValue() &&
               !(ui->action_Single_Window_Mode->isChecked() ? isMaximized()
                                                            : render_window->isMaximized())) {
        if (Settings::IsDockedMode()) {
            ResetWindowSize1080();
        } else {
            ResetWindowSize720();
        }
    }
    CheckNextendoOnlineStatus();
    CheckNextendoGameVersion(title_id, title_version);
    nextendo_social_timer.start(Common::Nextendo::FriendsRefreshInterval);
    UpdateNextendoSocial();
    OnStartGame();
}

void MainWindow::BootGameFromList(const QString& filename, StartGameType with_config) {
    BootGame(filename, ApplicationAppletParameters(), with_config);
}

bool MainWindow::OnShutdownBegin() {
    if (!emulation_running) {
        return false;
    }

    // Closing Lichii itself (e.g. Alt+F4) leaves from fullscreen; only Stop returns to the list.
    if (ui->action_Fullscreen->isChecked() && !close_pending) {
        HideFullscreen();
    }

    AllowOSSleep();

    // Disable unlimited frame rate and turbo/slow modes
    Settings::values.use_speed_limit.SetValue(true);
    Settings::values.current_speed_mode = Settings::SpeedMode::Standard;

    if (QtCommon::system->IsShuttingDown()) {
        status_bar_update_timer.stop();
        connect(QtCommon::emu_thread.get(), &QThread::finished, this,
                &MainWindow::OnEmulationStopped, Qt::UniqueConnection);
        return false;
    }

    if (perf_overlay) {
        perf_overlay->hide();
        perf_overlay->deleteLater();
        perf_overlay = nullptr;
    }
    if (quick_menu_overlay) {
        quick_menu_overlay->hide();
        quick_menu_overlay->deleteLater();
        quick_menu_overlay = nullptr;
    }

    QtCommon::system->SetShuttingDown(true);
    ErrorDisplayRequestExit();
    status_bar_update_timer.stop();
    LOG_INFO(Frontend, "Shutdown requested; waiting for emulation thread");
    discord_rpc->Pause();

    RequestGameExit();
    QtCommon::emu_thread->disconnect();
    QtCommon::emu_thread->SetRunning(true);

    connect(QtCommon::emu_thread.get(), &QThread::finished, this, &MainWindow::OnEmulationStopped);
    emit EmulationStopping();

    int shutdown_time = 1000;

    if (QtCommon::system->DebuggerEnabled()) {
        shutdown_time = 0;
    } else if (QtCommon::system->GetExitLocked()) {
        shutdown_time = 5000;
    }

    shutdown_timer.setSingleShot(true);
    shutdown_timer.start(shutdown_time);
    connect(&shutdown_timer, &QTimer::timeout, this, &MainWindow::OnEmulationStopTimeExpired,
            Qt::UniqueConnection);

    // Disable everything to prevent anything from being triggered here
    ui->action_Pause->setEnabled(false);
    ui->action_Restart->setEnabled(false);
    ui->action_Stop->setEnabled(false);

    return true;
}

void MainWindow::OnShutdownBeginDialog() {
    shutdown_dialog =
        new OverlayDialog(this, *QtCommon::system, QString{}, tr("Closing software..."), QString{},
                          QString{}, Qt::AlignHCenter | Qt::AlignVCenter);
    shutdown_dialog->open();
}

void MainWindow::OnEmulationStopTimeExpired() {
    if (QtCommon::emu_thread) {
        LOG_WARNING(Frontend, "The game hasn't stopped after the grace period; forcing it to stop");
        Common::Log::Stop();
        QtCommon::emu_thread->ForceStop();
        emu_terminate_timer.setSingleShot(true);
        emu_terminate_timer.start(EmuThreadStopTimeoutMs);
        connect(&emu_terminate_timer, &QTimer::timeout, this, &MainWindow::OnEmulationStopTimeout,
                Qt::UniqueConnection);
    }
}

void MainWindow::OnEmulationStopTimeout() {
    TerminateEmulationThread();
    pkmod_loader_.UnloadAll();
    OnEmulationStopped();
}

void MainWindow::ShowWhatsNew() {
    const QString build = QString::fromUtf8(Common::g_build_release_tag);
    if (!build.startsWith(QStringLiteral("build-"))) {
        return; // local builds have no release notes
    }
    const QString last = QString::fromStdString(UISettings::values.last_seen_build.GetValue());
    if (last == build) {
        return;
    }
    UISettings::values.last_seen_build = build.toStdString();
    OnSaveConfig();
    if (last.isEmpty()) {
        return; // a first start, not an update
    }
    // PHOENIXEMU.md ships next to the program; its "## New in build N" section is this build's.
    QFile file(QCoreApplication::applicationDirPath() + QStringLiteral("/PHOENIXEMU.md"));
    if (!file.open(QFile::ReadOnly | QFile::Text)) {
        return;
    }
    const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
    const QString number = build.mid(6);
    // This build's section, else the newest one (the first in the file).
    QStringList section;
    QStringList first;
    QStringList* current = nullptr;
    QStringList scratch;
    for (const QString& line : lines) {
        if (line.startsWith(QStringLiteral("## "))) {
            if (!section.isEmpty()) {
                break;
            }
            current = nullptr;
            if (line.startsWith(QStringLiteral("## New in build"))) {
                if (line.trimmed() == QStringLiteral("## New in build ") + number) {
                    current = &section;
                } else if (first.isEmpty()) {
                    current = &first;
                } else {
                    scratch.clear();
                    current = &scratch;
                }
            }
            continue;
        }
        if (current && !line.startsWith(QStringLiteral("How to use all of this"))) {
            current->append(line);
        }
    }
    if (section.isEmpty()) {
        section = first;
    }
    if (section.join(QString{}).trimmed().isEmpty()) {
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(tr("What's new in PhoenixEmu %1").arg(number));
    auto* layout = new QVBoxLayout(&dialog);
    auto* header = new QLabel(tr("<b>PhoenixEmu was updated to build %1.</b> Here's what changed:")
                                  .arg(number),
                              &dialog);
    auto* notes = new QTextBrowser(&dialog);
    notes->setOpenExternalLinks(true);
    notes->setMarkdown(section.join(QLatin1Char('\n')));
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    layout->addWidget(header);
    layout->addWidget(notes);
    layout->addWidget(buttons);
    dialog.resize(640, 520);
    dialog.exec();
}

void MainWindow::TerminateEmulationThread() {
    if (!QtCommon::emu_thread || !QtCommon::emu_thread->isRunning()) {
        return;
    }
    // The thread is not killed. Killing it (TerminateThread) left whatever lock it held locked
    // forever: stuck freeing the game's memory, that was Windows' memory lock, and the next thing
    // the window did froze on "Closing software..." until Task Manager ended it. The stuck thread
    // also still holds the game's memory, so PhoenixEmu restarts (or, when quitting, just exits)
    // and Windows frees everything.
    LOG_ERROR(Frontend, "Emulation thread failed to stop (the last \"Shutdown:\" line above is "
                        "the step it was stuck in); {} PhoenixEmu",
              close_pending ? "exiting" : "restarting");
    Common::Log::Stop();
    UISettings::SaveWindowState();
    if (!close_pending) {
        QMessageBox::warning(this, tr("PhoenixEmu"),
                             tr("The game got stuck while closing, so PhoenixEmu will restart to "
                                "free the memory it was using.\n\nIf this keeps happening, "
                                "please share phoenixemu_log.txt (it says where the game got stuck)."));
        QProcess::startDetached(QCoreApplication::applicationFilePath(), {});
    }
    Common::Log::Stop();
#ifdef _WIN32
    // Not ExitProcess: its DLL cleanup can wait on the stuck thread too.
    TerminateProcess(GetCurrentProcess(), 0);
#endif
    std::_Exit(0);
}

void MainWindow::OnEmulationStopped() {
    if (const QVariant before = qApp->property("phoenix_fsr_filter_before"); before.isValid()) {
        if (Settings::values.scaling_filter.GetValue() == Settings::ScalingFilter::Fsr) {
            Settings::values.scaling_filter.SetValue(
                static_cast<Settings::ScalingFilter>(before.toUInt()));
            UpdateFilterText();
        }
        qApp->setProperty("phoenix_fsr_filter_before", QVariant{});
    }
    // A shader recipe asked for from the game list is for that one launch.
    if (qApp->property("phoenix_recipe_requested").toBool()) {
        qunsetenv("PHOENIXEMU_MAKE_RECIPE");
        qApp->setProperty("phoenix_recipe_requested", false);
    }
    if (amiibo_library != nullptr) {
        amiibo_library->CancelPendingTap();
    }
    if (!emulation_running) {
        return;
    }
    if (QtCommon::emu_thread && QtCommon::emu_thread->isRunning()) {
        return;
    }
    shutdown_timer.stop();
    emu_terminate_timer.stop();
    if (QtCommon::emu_thread) {
        QtCommon::emu_thread->disconnect();
        QtCommon::emu_thread->wait();
        QtCommon::emu_thread.reset();
    }

    if (shutdown_dialog) {
        shutdown_dialog->deleteLater();
        shutdown_dialog = nullptr;
    }

    emulation_running = false;
    if (next_start_fullscreen) {
        ui->action_Fullscreen->setChecked(*next_start_fullscreen);
        next_start_fullscreen.reset();
    }
    if (bug_reporter) {
        bug_reporter->ClearGame();
    }
    update_input_timer.setInterval(idle_input_update_timeout);
    ErrorDisplayRequestExit();
    nextendo_version_check.reset();

    nextendo_social_timer.stop();
    if (Common::Nextendo::OnlinePlayActive()) {
        const auto post_offline =
            [client_id = Settings::values.nextendo_client_id.GetValue(),
             profile = Service::Account::Nextendo::CurrentProfile(*QtCommon::system)] {
                void(QtConcurrent::run([client_id, profile] {
                    void(Common::Nextendo::UpdatePresence(client_id, profile, 0));
                }));
            };
        // A refresh still running would post playing after the offline one.
        if (nextendo_social_watcher.isRunning()) {
            connect(&nextendo_social_watcher, &QFutureWatcher<void>::finished, this, post_offline,
                    Qt::SingleShotConnection);
        } else {
            post_offline();
        }
    }
    SyncNextendoProfile(false);

    game_list->SetReportableProgramId(report_session ? report_session->program_id : 0);

    discord_rpc->Update();
    Common::FeralGamemode::Stop();
    SaveSyncDialog::PerformBackgroundSync();
    is_quick_sleeping = false;

    // The emulation is stopped, so closing the window or not does not matter anymore
    disconnect(render_window, &GRenderWindow::Closed, this, &MainWindow::OnStopGame);

    // Update the GUI
    UpdateMenuState();

    render_window->hide();
    loading_screen->hide();
    loading_screen->Clear();
    if (game_list->IsEmpty()) {
        game_list_placeholder->show();
    } else {
        game_list->show();
    }
    game_list->SetFilterFocus();
    UpdateGameDetailsPanel();
    if (steam_launch) {
        // Back to Steam rather than to the game list: the library entry is the game.
        steam_launch = false;
        LOG_INFO(Frontend, "The game started from Steam stopped: quitting");
        QTimer::singleShot(0, this, [this] { close(); });
    }
    tas_label->clear();
    input_subsystem->GetTas()->Stop();
    OnTasStateChanged();
    render_window->FinalizeCamera();

    QtCommon::system->GetFrontendAppletHolder().SetCurrentAppletId(Service::AM::AppletId::None);

    // Enable all controllers
    QtCommon::system->HIDCore().SetSupportedStyleTag({Core::HID::NpadStyleSet::All});

    render_window->removeEventFilter(render_window);
    render_window->setAttribute(Qt::WA_Hover, false);

    UpdateWindowTitle();

    // Disable status bar updates
    status_bar_update_timer.stop();
    session_timer.invalidate();
    UpdateSessionTimer();
    shader_building_label->setVisible(false);
    res_scale_label->setVisible(false);
    emu_speed_label->setVisible(false);
    game_fps_label->setVisible(false);
    emu_frametime_label->setVisible(false);
    if (in_game_menu_button != nullptr) {
        in_game_menu_button->setVisible(false);
    }
    renderer_status_button->setEnabled(!UISettings::values.has_broken_vulkan);
    frame_gen_status_button->setEnabled(true);
    upscale_status_button->setEnabled(true);
    upscale_running = false;
    UpdateUpscaleButton();
    refresh_button->setEnabled(true);

    if (!firmware_label->text().isEmpty()) {
        firmware_label->setVisible(true);
    }

    current_game_path.clear();

    // When closing the game, destroy the GLWindow to clear the context after the game is closed
    render_window->ReleaseRenderTarget();

    // Enable game list
    game_list->setEnabled(true);

    Settings::RestoreGlobalState(QtCommon::system->IsPoweredOn());
    QtCommon::system->HIDCore().ReloadInputDevices();
    UpdateStatusButtons();
    LOG_INFO(Frontend, "Emulation cleanup completed");
    if (close_pending) {
        QTimer::singleShot(0, this, &QWidget::close);
    } else if (!boot_in_progress) {
        game_list->SetScanEnabled(true);
        game_list->PopulateAsync(UISettings::values.game_dirs);
        QTimer::singleShot(0, this, &MainWindow::OfferRecommendedSettings);
    }
}

void MainWindow::ShutdownGame() {
    if (!emulation_running || shutdown_game_in_progress) {
        return;
    }

    shutdown_game_in_progress = true;
    SCOPE_EXIT {
        shutdown_game_in_progress = false;
    };

    // TODO(crueter): make this common as well (frontend_common?)
    play_time_manager->Stop();
    if (bug_reporter) {
        bug_reporter->StopCapture();
    }
    OnShutdownBegin();
    OnEmulationStopTimeExpired();
    emu_terminate_timer.stop();
    if (QtCommon::emu_thread && QtCommon::emu_thread->isRunning()) {
        QEventLoop loop;
        QTimer timeout;
        timeout.setSingleShot(true);
        connect(QtCommon::emu_thread.get(), &QThread::finished, &loop, &QEventLoop::quit);
        connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
        timeout.start(EmuThreadStopTimeoutMs);
        loop.exec(QEventLoop::ExcludeUserInputEvents);
    }
    TerminateEmulationThread();
    pkmod_loader_.UnloadAll();
    OnEmulationStopped();
}

void MainWindow::StoreRecentFile(const QString& filename) {
    UISettings::values.recent_files.prepend(filename);
    UISettings::values.recent_files.removeDuplicates();
    while (UISettings::values.recent_files.size() > max_recent_files_item) {
        UISettings::values.recent_files.removeLast();
    }

    UpdateRecentFiles();
}

void MainWindow::UpdateRecentFiles() {
    const int num_recent_files =
        (std::min)(static_cast<int>(UISettings::values.recent_files.size()), max_recent_files_item);

    for (int i = 0; i < num_recent_files; i++) {
        const QString text = QStringLiteral("&%1. %2").arg(i + 1).arg(
            QFileInfo(UISettings::values.recent_files[i]).fileName());
        actions_recent_files[i]->setText(text);
        actions_recent_files[i]->setData(UISettings::values.recent_files[i]);
        actions_recent_files[i]->setToolTip(UISettings::values.recent_files[i]);
        actions_recent_files[i]->setVisible(true);
    }

    for (int j = num_recent_files; j < max_recent_files_item; ++j) {
        actions_recent_files[j]->setVisible(false);
    }

    // Enable the recent files menu if the list isn't empty
    ui->menu_recent_files->setEnabled(num_recent_files != 0);
}

void MainWindow::OnGameListLoadFile(QString game_path, u64 program_id) {
    auto params = ApplicationAppletParameters();
    params.program_id = program_id;

    BootGame(game_path, params);
}

// TODO(crueter): Common profile selector
void MainWindow::OnGameListOpenFolder(u64 program_id, GameListOpenTarget target,
                                      const std::string& game_path) {
    std::filesystem::path path;
    QString open_target;

    const auto [user_save_size, device_save_size] = [&game_path, &program_id] {
        const FileSys::PatchManager pm{program_id, QtCommon::system->GetFileSystemController(),
                                       QtCommon::system->GetContentProvider()};
        const auto control = pm.GetControlMetadata().first;
        if (control != nullptr) {
            return std::make_pair(control->GetDefaultNormalSaveSize(),
                                  control->GetDeviceSaveDataSize());
        } else {
            const auto file = Core::GetGameFileFromPath(QtCommon::vfs, game_path);
            const auto loader = Loader::GetLoader(*QtCommon::system, file);

            FileSys::NACP nacp{};
            loader->ReadControlData(nacp);
            return std::make_pair(nacp.GetDefaultNormalSaveSize(), nacp.GetDeviceSaveDataSize());
        }
    }();

    // Some titles (e.g. NX2 games) report no sizes in their NACP yet still create account saves
    // at runtime, so only use the device layout when it is explicitly declared.
    const bool use_device_save{device_save_size > 0 && user_save_size == 0};

    switch (target) {
    case GameListOpenTarget::SaveData: {
        open_target = tr("Save Data");
        const auto save_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::SaveDir);
        auto vfs_save_dir = QtCommon::vfs->OpenDirectory(Common::FS::PathToUTF8String(save_dir),
                                                         FileSys::OpenMode::Read);

        u128 save_user_id{};
        if (!use_device_save) {
            const auto user_id = GetProfileID();
            if (user_id) {
                save_user_id = user_id->AsU128();
            }
        }

        const auto save_data_path = FileSys::SaveDataFactory::GetFullPath(
            {}, vfs_save_dir, FileSys::SaveDataSpaceId::User, FileSys::SaveDataType::Account,
            program_id, save_user_id, 0);

        path = Common::FS::ConcatPathSafe(save_dir, save_data_path);

        // Only create the folder for games that are known to need it; otherwise an empty
        // directory would be left behind in the wrong place.
        if ((user_save_size > 0 || device_save_size > 0) && !Common::FS::CreateDirs(path)) {
            LOG_ERROR(Frontend, "Unable to create the directories for save data");
        }

        break;
    }
    case GameListOpenTarget::ModData: {
        open_target = tr("Mod Data");
        path = Common::FS::GetEdenPath(Common::FS::EdenPath::LoadDir) /
               fmt::format("{:016X}", program_id);
        break;
    }
    default:
        UNIMPLEMENTED();
        break;
    }

    const QString qpath = QString::fromStdString(Common::FS::PathToUTF8String(path));
    const QDir dir(qpath);
    if (!dir.exists()) {
        QMessageBox::warning(this, tr("Error Opening %1 Folder").arg(open_target),
                             tr("Folder does not exist!"));
        return;
    }
    LOG_INFO(Frontend, "Opening {} path for program_id={:016x}", open_target.toStdString(),
             program_id);
    QDesktopServices::openUrl(QUrl::fromLocalFile(qpath));
}

static bool RomFSRawCopy(size_t total_size, size_t& read_size, QProgressDialog& dialog,
                         const FileSys::VirtualDir& src, const FileSys::VirtualDir& dest,
                         bool full) {
    if (src == nullptr || dest == nullptr || !src->IsReadable() || !dest->IsWritable())
        return false;
    if (dialog.wasCanceled())
        return false;

    std::vector<u8> buffer(CopyBufferSize);
    auto last_timestamp = std::chrono::steady_clock::now();

    const auto QtRawCopy = [&](const FileSys::VirtualFile& src_file,
                               const FileSys::VirtualFile& dest_file) {
        if (src_file == nullptr || dest_file == nullptr) {
            return false;
        }
        if (!dest_file->Resize(src_file->GetSize())) {
            return false;
        }

        for (std::size_t i = 0; i < src_file->GetSize(); i += buffer.size()) {
            if (dialog.wasCanceled()) {
                dest_file->Resize(0);
                return false;
            }

            using namespace std::literals::chrono_literals;
            const auto new_timestamp = std::chrono::steady_clock::now();

            if ((new_timestamp - last_timestamp) > 33ms) {
                last_timestamp = new_timestamp;
                dialog.setValue(
                    static_cast<int>((std::min)(read_size, total_size) * 100 / total_size));
                QCoreApplication::processEvents();
            }

            const auto read = src_file->Read(buffer.data(), buffer.size(), i);
            dest_file->Write(buffer.data(), read, i);

            read_size += read;
        }

        return true;
    };

    if (full) {
        for (const auto& file : src->GetFiles()) {
            const auto out = VfsDirectoryCreateFileWrapper(dest, file->GetName());
            if (!QtRawCopy(file, out))
                return false;
        }
    }

    for (const auto& dir : src->GetSubdirectories()) {
        const auto out = dest->CreateSubdirectory(dir->GetName());
        if (!RomFSRawCopy(total_size, read_size, dialog, dir, out, full))
            return false;
    }

    return true;
}

// TODO(crueter): All this can be transfered to qt_common
// Aldoe I need to decide re: message boxes for QML
// translations_common? strings_common? qt_strings? who knows
void MainWindow::OnGameListRemoveInstalledEntry(u64 program_id,
                                                QtCommon::Game::InstalledEntryType type) {
    const QString entry_question = [type] {
        switch (type) {
        case QtCommon::Game::InstalledEntryType::Game:
            return tr("Remove Installed Game Contents?");
        case QtCommon::Game::InstalledEntryType::Update:
            return tr("Remove Installed Game Update?");
        case QtCommon::Game::InstalledEntryType::AddOnContent:
            return tr("Remove Installed Game DLC?");
        default:
            return QStringLiteral("Remove Installed Game <Invalid Type>?");
        }
    }();

    if (!question(this, tr("Remove Entry"), entry_question, QMessageBox::Yes | QMessageBox::No,
                  QMessageBox::No)) {
        return;
    }

    // TODO(crueter): move this to QtCommon (populate async?)
    switch (type) {
    case QtCommon::Game::InstalledEntryType::Game:
        QtCommon::Game::RemoveBaseContent(program_id, type);
        [[fallthrough]];
    case QtCommon::Game::InstalledEntryType::Update:
        QtCommon::Game::RemoveUpdateContent(program_id, type);
        if (type != QtCommon::Game::InstalledEntryType::Game) {
            break;
        }
        [[fallthrough]];
    case QtCommon::Game::InstalledEntryType::AddOnContent:
        QtCommon::Game::RemoveAddOnContent(program_id, type);
        break;
    }
    Common::FS::RemoveDirRecursively(Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) /
                                     "game_list");
    game_list->PopulateAsync(UISettings::values.game_dirs);
}

void MainWindow::OnGameListRemoveFile(u64 program_id, QtCommon::Game::GameListRemoveTarget target,
                                      const std::string& game_path) {
    const QString question = [target] {
        switch (target) {
        case QtCommon::Game::GameListRemoveTarget::GlShaderCache:
            return tr("Delete OpenGL Transferable Shader Cache?");
        case QtCommon::Game::GameListRemoveTarget::VkShaderCache:
            return tr("Delete Vulkan Transferable Shader Cache?");
        case QtCommon::Game::GameListRemoveTarget::AllShaderCache:
            return tr("Delete All Transferable Shader Caches?");
        case QtCommon::Game::GameListRemoveTarget::CustomConfiguration:
            return tr("Remove Custom Game Configuration?");
        case QtCommon::Game::GameListRemoveTarget::CacheStorage:
            return tr("Remove Cache Storage?");
        default:
            return QString{};
        }
    }();

    if (!MainWindow::question(this, tr("Remove File"), question, QMessageBox::Yes | QMessageBox::No,
                              QMessageBox::No)) {
        return;
    }

    switch (target) {
    case QtCommon::Game::GameListRemoveTarget::VkShaderCache:
        QtCommon::Game::RemoveVulkanDriverPipelineCache(program_id);
        [[fallthrough]];
    case QtCommon::Game::GameListRemoveTarget::GlShaderCache:
        QtCommon::Game::RemoveTransferableShaderCache(program_id, target);
        break;
    case QtCommon::Game::GameListRemoveTarget::AllShaderCache:
        QtCommon::Game::RemoveAllTransferableShaderCaches(program_id);
        break;
    case QtCommon::Game::GameListRemoveTarget::CustomConfiguration:
        QtCommon::Game::RemoveCustomConfiguration(program_id, game_path);
        break;
    case QtCommon::Game::GameListRemoveTarget::CacheStorage:
        QtCommon::Game::RemoveCacheStorage(program_id);
        break;
    }
}

void MainWindow::OnGameListSetPlayTime(u64 program_id) {
    const u64 current_play_time = play_time_manager->GetPlayTime(program_id);

    SetPlayTimeDialog dialog(this, current_play_time);

    if (dialog.exec() == QDialog::Accepted) {
        const u64 total_seconds = dialog.GetTotalSeconds();
        play_time_manager->SetPlayTime(program_id, total_seconds);
        game_list->PopulateAsync(UISettings::values.game_dirs);
    }
}

void MainWindow::OnGameListRemovePlayTimeData(u64 program_id) {
    if (QMessageBox::question(this, tr("Remove Play Time Data"), tr("Reset play time?"),
                              QMessageBox::Yes | QMessageBox::No,
                              QMessageBox::No) != QMessageBox::Yes) {
        return;
    }

    play_time_manager->ResetProgramPlayTime(program_id);
    game_list->PopulateAsync(UISettings::values.game_dirs);
}

void MainWindow::OnGameListDumpRomFS(u64 program_id, const std::string& game_path,
                                     DumpRomFSTarget target) {
    const auto failed = [this] {
        QMessageBox::warning(this, tr("RomFS Extraction Failed!"),
                             tr("There was an error copying the RomFS files or the user "
                                "cancelled the operation."));
    };

    const auto loader = Loader::GetLoader(
        *QtCommon::system, QtCommon::vfs->OpenFile(game_path, FileSys::OpenMode::Read));
    if (loader == nullptr) {
        failed();
        return;
    }

    const auto& installed = QtCommon::system->GetContentProvider();

    u64 title_id{};
    FileSys::VirtualFile romfs;
    if (loader->GetFileType() == Loader::FileType::NX) {
        // An NX archive is never installed: it gives its own RomFS, update applied.
        Loader::AppLoader_NX nx_loader{*QtCommon::system,
                                       QtCommon::vfs->OpenFile(game_path, FileSys::OpenMode::Read),
                                       program_id};
        title_id = program_id;
        if (nx_loader.ReadPatchedRomFS(romfs) != Loader::ResultStatus::Success) {
            failed();
            return;
        }
    } else if (loader->GetFileType() == Loader::FileType::NUP) {
        // A NUP is never installed either: its loader gives the RomFS with the newest update
        // already merged over the base.
        title_id = program_id;
        if (loader->ReadRomFS(romfs) != Loader::ResultStatus::Success || romfs == nullptr) {
            failed();
            return;
        }
    } else {
        FileSys::VirtualFile packed_update_raw{};
        loader->ReadUpdateRaw(packed_update_raw);

        u8 raw_type{};
        if (!SelectRomFSDumpTarget(installed, program_id, &title_id, &raw_type)) {
            failed();
            return;
        }

        const auto type = static_cast<FileSys::ContentRecordType>(raw_type);
        const auto base_nca = installed.GetEntry(title_id, type);
        if (!base_nca) {
            failed();
            return;
        }

        const FileSys::NCA update_nca{packed_update_raw, nullptr};
        if (type != FileSys::ContentRecordType::Program ||
            update_nca.GetStatus() != Loader::ResultStatus::ErrorMissingBKTRBaseRomFS ||
            update_nca.GetTitleId() != FileSys::GetUpdateTitleID(title_id)) {
            packed_update_raw = {};
        }

        const FileSys::PatchManager pm{title_id, QtCommon::system->GetFileSystemController(),
                                       installed};
        romfs = pm.PatchRomFS(base_nca.get(), base_nca->GetRomFS(), type, packed_update_raw, false);
    }

    const auto dump_dir =
        target == DumpRomFSTarget::Normal
            ? Common::FS::GetEdenPath(Common::FS::EdenPath::DumpDir)
            : Common::FS::GetEdenPath(Common::FS::EdenPath::SDMCDir) / "atmosphere" / "contents";
    const auto romfs_dir = fmt::format("{:016X}/romfs", title_id);

    const auto path = Common::FS::PathToUTF8String(dump_dir / romfs_dir);

    const auto out = VfsFilesystemCreateDirectoryWrapper(path, FileSys::OpenMode::ReadWrite);

    if (out == nullptr) {
        failed();
        QtCommon::vfs->DeleteDirectory(path);
        return;
    }

    bool ok = false;
    const QStringList selections{tr("Full"), tr("Skeleton")};
    const auto res = QInputDialog::getItem(
        this, tr("Select RomFS Dump Mode"),
        tr("Please select the how you would like the RomFS dumped.<br>Full will copy all of the "
           "files into the new directory while <br>skeleton will only create the directory "
           "structure."),
        selections, 0, false, &ok);
    if (!ok) {
        failed();
        QtCommon::vfs->DeleteDirectory(path);
        return;
    }

    const auto extracted = FileSys::ExtractRomFS(romfs);
    if (extracted == nullptr) {
        failed();
        return;
    }

    const auto full = res == selections.constFirst();

    // The expected required space is the size of the RomFS + 1 GiB
    const auto minimum_free_space = romfs->GetSize() + 0x40000000;

    if (full && Common::FS::GetFreeSpaceSize(path) < minimum_free_space) {
        QMessageBox::warning(this, tr("RomFS Extraction Failed!"),
                             tr("There is not enough free space at %1 to extract the RomFS. Please "
                                "free up space or select a different dump directory at "
                                "Emulation > Configure > System > Filesystem > Dump Root")
                                 .arg(QString::fromStdString(path)));
        return;
    }

    QProgressDialog progress(tr("Extracting RomFS..."), tr("Cancel"), 0, 100, this);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(100);
    progress.setAutoClose(false);
    progress.setAutoReset(false);

    size_t read_size = 0;

    if (RomFSRawCopy(romfs->GetSize(), read_size, progress, extracted, out, full)) {
        progress.close();
        QMessageBox::information(this, tr("RomFS Extraction Succeeded!"),
                                 tr("The operation completed successfully."));
        QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(path)));
    } else {
        progress.close();
        failed();
        QtCommon::vfs->DeleteDirectory(path);
    }
}

// END
void MainWindow::OnGameListVerifyIntegrity(const std::string& game_path) {
    QtCommon::Content::VerifyGameContents(game_path);
}

void MainWindow::OnGameListCopyTID(u64 program_id) {
    QClipboard* clipboard = QGuiApplication::clipboard();
    clipboard->setText(QString::fromStdString(fmt::format("{:016X}", program_id)));
}

void MainWindow::OnGameListCreateShortcut(u64 program_id, const std::string& game_path,
                                          const QtCommon::Game::ShortcutTarget target) {
    // Create shortcu
    std::string arguments = fmt::format("-g \"{:s}\"", game_path);

    QtCommon::Game::CreateShortcut(game_path, program_id, "", target, arguments, true);
}

void MainWindow::OnGameListSteamShortcut(u64 program_id, const std::string& game_path,
                                         bool add) {
    SteamShortcuts::Result result;
    if (add) {
        // The game's name and icon, from its own files (as Create Shortcut takes them).
        const FileSys::PatchManager pm{program_id, QtCommon::system->GetFileSystemController(),
                                       QtCommon::system->GetContentProvider()};
        const auto control = pm.GetControlMetadata();
        const auto loader = Loader::GetLoader(
            *QtCommon::system, QtCommon::vfs->OpenFile(game_path, FileSys::OpenMode::Read));
        std::string title = fmt::format("{:016X}", program_id);
        if (control.first != nullptr) {
            title = control.first->GetApplicationName();
        } else if (loader != nullptr) {
            loader->ReadTitle(title);
        }
        std::vector<u8> icon_bytes;
        if (control.second != nullptr) {
            icon_bytes = control.second->ReadAllBytes();
        } else if (loader != nullptr) {
            loader->ReadIcon(icon_bytes);
        }
        QImage icon = QImage::fromData(icon_bytes.data(), static_cast<int>(icon_bytes.size()));
        // A file without readable metadata (an update alone, a game whose keys are missing): the
        // name and picture the game list shows.
        QString name = QString::fromStdString(title);
        if (title == fmt::format("{:016X}", program_id) || icon.isNull()) {
            const QString wanted = QString::fromStdString(game_path);
            std::function<bool(const QModelIndex&)> find = [&](const QModelIndex& parent) {
                const QAbstractItemModel* const model = game_list->GetModel();
                for (int row = 0; row < model->rowCount(parent); ++row) {
                    const QModelIndex index = model->index(row, 0, parent);
                    if (index.data(GameListItemPath::FullPathRole).toString() == wanted) {
                        if (title == fmt::format("{:016X}", program_id)) {
                            name = index.data(GameListItemPath::TitleRole).toString();
                        }
                        if (icon.isNull()) {
                            QPixmap picture =
                                index.data(GameListItemPath::LargePictureRole).value<QPixmap>();
                            if (picture.isNull()) {
                                picture = index.data(Qt::DecorationRole).value<QPixmap>();
                            }
                            icon = picture.toImage();
                        }
                        return true;
                    }
                    if (model->hasChildren(index) && find(index)) {
                        return true;
                    }
                }
                return false;
            };
            find(QModelIndex{});
        }
        result = SteamShortcuts::Add(game_path, name,
                                     QtCommon::GetEdenCommand(),
                                     fmt::format("--steam -g \"{:s}\"", game_path), icon);
    } else {
        result = SteamShortcuts::Remove(game_path);
    }
    if (result.ok) {
        QMessageBox::information(this, tr("Steam"), result.message);
    } else {
        QMessageBox::warning(this, tr("Steam"), result.message);
    }
}

void MainWindow::OnGameListOpenDirectory(const QString& directory) {
    // TODO(crueter): QtCommon
    std::filesystem::path fs_path;
    if (directory == QStringLiteral("SDMC")) {
        fs_path =
            Common::FS::GetEdenPath(Common::FS::EdenPath::SDMCDir) / "Nintendo/Contents/registered";
    } else if (directory == QStringLiteral("UserNAND")) {
        fs_path =
            Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) / "user/Contents/registered";
    } else if (directory == QStringLiteral("SysNAND")) {
        fs_path =
            Common::FS::GetEdenPath(Common::FS::EdenPath::NANDDir) / "system/Contents/registered";
    } else {
        fs_path = directory.toStdString();
    }

    const auto qt_path = QString::fromStdString(Common::FS::PathToUTF8String(fs_path));

    if (!Common::FS::IsDir(fs_path)) {
        QMessageBox::critical(this, tr("Error Opening %1").arg(qt_path),
                              tr("Folder does not exist!"));
        return;
    }

    QDesktopServices::openUrl(QUrl::fromLocalFile(qt_path));
}

void MainWindow::OnGameListAddDirectory() {
    const QString dir_path = QFileDialog::getExistingDirectory(this, tr("Select Directory"));
    if (dir_path.isEmpty()) {
        return;
    }

    UISettings::GameDir game_dir{dir_path.toStdString(), false, true};
    if (!UISettings::values.game_dirs.contains(game_dir)) {
        UISettings::values.game_dirs.append(game_dir);
        game_list->PopulateAsync(UISettings::values.game_dirs);
    } else {
        LOG_WARNING(Frontend, "Selected directory is already in the game list");
    }

    OnSaveConfig();
}

void MainWindow::OnGameListShowList(bool show) {
    if (emulation_running && ui->action_Single_Window_Mode->isChecked())
        return;
    game_list->setVisible(show);
    game_list_placeholder->setVisible(!show);
    UpdateGameDetailsPanel();
};

void MainWindow::OnGameListOpenPerGameProperties(const std::string& file) {
    u64 title_id{};
    {
        const auto v_file = Core::GetGameFileFromPath(QtCommon::vfs, file);
        const auto loader = Loader::GetLoader(*QtCommon::system, v_file);

        if (loader == nullptr || loader->ReadProgramId(title_id) != Loader::ResultStatus::Success) {
            QMessageBox::information(this, tr("Properties"),
                                     tr("The game properties could not be loaded."));
            return;
        }
    }

    OpenPerGameConfiguration(title_id, file);
}

void MainWindow::OnLinkToRyujinx(const u64& program_id) {
    namespace fs = std::filesystem;

    fs::path ryu_dir;

    // find an existing Ryujinx linked path in config.ini; if it exists, use it as a "hint"
    // If it's not defined in config.ini, use default
    const fs::path existing_path =
        UISettings::values.ryujinx_link_paths
            .value(program_id, QDir(Common::FS::GetLegacyPath(Common::FS::RyujinxDir)))
            .filesystemAbsolutePath();

    // this function also prompts the user to manually specify a portable location
    ryu_dir = QtCommon::FS::GetRyujinxSavePath(existing_path, program_id);

    if (ryu_dir.empty())
        return;

    const std::string user_id = GetProfileIDString();
    if (user_id.empty())
        return;

    const std::string hex_program = fmt::format("{:016X}", program_id);

    const fs::path eden_dir = FrontendCommon::DataManager::GetDataDir(
                                  FrontendCommon::DataManager::DataDir::Saves, user_id) /
                              hex_program;

    // CheckUnlink basically just checks to see if one or both are linked, and prompts the user to
    // unlink if this is the case.
    // If it returns false, neither dir is linked so it's fine to continue
    const std::optional<bool> linked = QtCommon::FS::CheckUnlink(eden_dir, ryu_dir);
    if (!linked) {
        return;
    }
    if (!*linked) {
        RyujinxDialog dialog(eden_dir, ryu_dir, this);
        if (dialog.exec() == QDialog::Accepted) {
            UISettings::values.ryujinx_link_paths.insert(
                program_id,
                QString::fromStdString(Common::FS::GetRyuPathFromSavePath(ryu_dir).string()));
        }
    } else {
        UISettings::values.ryujinx_link_paths.remove(program_id);
    }

    config->SaveAllValues();
}

void MainWindow::OnMenuLoadFile() {
    if (is_load_file_select_active) {
        return;
    }

    is_load_file_select_active = true;
    const QString extensions =
        QStringLiteral("*.")
            .append(QtCommon::supported_file_extensions.join(QStringLiteral(" *.")))
            .append(QStringLiteral(" main"));
    const QString file_filter = tr("Switch Executable (%1);;All Files (*.*)",
                                   "%1 is an identifier for the Switch executable file extensions.")
                                    .arg(extensions);
    const QString filename = QFileDialog::getOpenFileName(
        this, tr("Load File"), QString::fromStdString(UISettings::values.roms_path), file_filter);
    is_load_file_select_active = false;

    if (filename.isEmpty()) {
        return;
    }

    UISettings::values.roms_path = QFileInfo(filename).path().toStdString();
    BootGame(filename, ApplicationAppletParameters());
}

void MainWindow::OnMenuLoadFolder() {
    const QString dir_path =
        QFileDialog::getExistingDirectory(this, tr("Open Extracted ROM Directory"));

    if (dir_path.isNull()) {
        return;
    }

    const QDir dir{dir_path};
    const QStringList matching_main = dir.entryList({QStringLiteral("main")}, QDir::Files);
    if (matching_main.size() == 1) {
        BootGame(dir.path() + QDir::separator() + matching_main[0], ApplicationAppletParameters());
    } else {
        QMessageBox::warning(this, tr("Invalid Directory Selected"),
                             tr("The directory you have selected does not contain a 'main' file."));
    }
}

void MainWindow::IncrementInstallProgress() {
    install_progress->setValue(install_progress->value() + 1);
}

void MainWindow::OnMenuInstallToNAND() {
    const QString file_filter =
        tr("Installable Switch File (*.nca *.nsp *.nsz *.xci *.xcz);;Nintendo Content Archive "
           "(*.nca);;Nintendo Submission Package (*.nsp *.nsz);;NX Cartridge "
           "Image (*.xci *.xcz)");

    QStringList filenames = QFileDialog::getOpenFileNames(
        this, tr("Install Files"), QString::fromStdString(UISettings::values.roms_path),
        file_filter);

    if (filenames.isEmpty()) {
        return;
    }

    InstallDialog installDialog(this, filenames);
    if (installDialog.exec() == QDialog::Rejected) {
        return;
    }

    const QStringList files = installDialog.GetFiles();

    if (files.isEmpty()) {
        return;
    }

    // Save folder location of the first selected file
    UISettings::values.roms_path = QFileInfo(filenames[0]).path().toStdString();

    int remaining = filenames.size();

    // This would only overflow above 2^51 bytes (2.252 PB)
    int total_size = 0;
    for (const QString& file : files) {
        total_size += static_cast<int>(QFile(file).size() / CopyBufferSize);
    }
    if (total_size < 0) {
        LOG_CRITICAL(Frontend, "Attempting to install too many files, aborting.");
        return;
    }

    QStringList new_files{};         // Newly installed files that do not yet exist in the NAND
    QStringList overwritten_files{}; // Files that overwrote those existing in the NAND
    QStringList failed_files{};      // Files that failed to install due to errors
    bool detected_base_install{};    // Whether a base game was attempted to be installed

    ui->action_Install_File_NAND->setEnabled(false);

    install_progress = new QProgressDialog(QString{}, tr("Cancel"), 0, total_size, this);
    install_progress->setWindowFlags(windowFlags() & ~Qt::WindowMaximizeButtonHint);
    install_progress->setFixedWidth(installDialog.GetMinimumWidth() + 40);
    install_progress->show();

    for (const QString& file : files) {
        // An install removes the installed version of its title before it copies anything.
        if (install_progress->wasCanceled()) {
            break;
        }
        install_progress->setWindowTitle(tr("%n file(s) remaining", "", remaining));
        install_progress->setLabelText(
            tr("Installing file \"%1\"...").arg(QFileInfo(file).fileName()));

        QFuture<ContentManager::InstallResult> future;
        ContentManager::InstallResult result;

        if (file.endsWith(QStringLiteral("nsp"), Qt::CaseInsensitive) ||
            file.endsWith(QStringLiteral("nsz"), Qt::CaseInsensitive) ||
            file.endsWith(QStringLiteral("xci"), Qt::CaseInsensitive) ||
            file.endsWith(QStringLiteral("xcz"), Qt::CaseInsensitive)) {
            const auto progress_callback = [this](size_t size, size_t progress) {
                emit UpdateInstallProgress();
                if (install_progress->wasCanceled()) {
                    return true;
                }
                return false;
            };
            future = QtConcurrent::run([&file, progress_callback] {
                return ContentManager::InstallNSP(*QtCommon::system, *QtCommon::vfs,
                                                  file.toStdString(), progress_callback);
            });

            while (!future.isFinished()) {
                QCoreApplication::processEvents();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }

            result = future.result();

        } else {
            result = InstallNCA(file);
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(10));

        switch (result) {
        case ContentManager::InstallResult::Success:
            new_files.append(QFileInfo(file).fileName());
            break;
        case ContentManager::InstallResult::Overwrite:
            overwritten_files.append(QFileInfo(file).fileName());
            break;
        case ContentManager::InstallResult::Failure:
            failed_files.append(QFileInfo(file).fileName());
            break;
        case ContentManager::InstallResult::BaseInstallAttempted:
            failed_files.append(QFileInfo(file).fileName());
            detected_base_install = true;
            break;
        }

        --remaining;
    }

    // Not WA_DeleteOnClose: closing the window cancels the install, which reads it until it ends.
    // Progress still queued from the worker is delivered before the deletion.
    install_progress->close();
    install_progress->deleteLater();

    if (detected_base_install) {
        QMessageBox::warning(
            this, tr("Install Results"),
            tr("To avoid possible conflicts, we discourage users from installing base games to the "
               "NAND.\nPlease, only use this feature to install updates and DLC."));
    }

    const QString install_results =
        (new_files.isEmpty() ? QString{}
                             : tr("%n file(s) were newly installed\n", "", new_files.size())) +
        (overwritten_files.isEmpty()
             ? QString{}
             : tr("%n file(s) were overwritten\n", "", overwritten_files.size())) +
        (failed_files.isEmpty() ? QString{}
                                : tr("%n file(s) failed to install\n", "", failed_files.size()));

    QMessageBox::information(this, tr("Install Results"), install_results);
    Common::FS::RemoveDirRecursively(Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) /
                                     "game_list");
    game_list->PopulateAsync(UISettings::values.game_dirs);
    ui->action_Install_File_NAND->setEnabled(true);
}

ContentManager::InstallResult MainWindow::InstallNCA(const QString& filename) {
    const QStringList tt_options{tr("System Application"),
                                 tr("System Archive"),
                                 tr("System Application Update"),
                                 tr("Firmware Package (Type A)"),
                                 tr("Firmware Package (Type B)"),
                                 tr("Game"),
                                 tr("Game Update"),
                                 tr("Game DLC"),
                                 tr("Delta Title")};
    bool ok;
    const auto item = QInputDialog::getItem(
        this, tr("Select NCA Install Type..."),
        tr("Please select the type of title you would like to install this NCA as:\n(In "
           "most instances, the default 'Game' is fine.)"),
        tt_options, 5, false, &ok);

    auto index = tt_options.indexOf(item);
    if (!ok || index == -1) {
        QMessageBox::warning(this, tr("Failed to Install"),
                             tr("The title type you selected for the NCA is invalid."));
        return ContentManager::InstallResult::Failure;
    }

    // If index is equal to or past Game, add the jump in TitleType.
    if (index >= 5) {
        index += static_cast<size_t>(FileSys::TitleType::Application) -
                 static_cast<size_t>(FileSys::TitleType::FirmwarePackageB);
    }

    const bool is_application = index >= static_cast<s32>(FileSys::TitleType::Application);
    const auto& fs_controller = QtCommon::system->GetFileSystemController();
    auto* registered_cache = is_application ? fs_controller.GetUserNANDContents()
                                            : fs_controller.GetSystemNANDContents();

    const auto progress_callback = [this](size_t size, size_t progress) {
        emit UpdateInstallProgress();
        if (install_progress->wasCanceled()) {
            return true;
        }
        return false;
    };
    return ContentManager::InstallNCA(*QtCommon::vfs, filename.toStdString(), *registered_cache,
                                      static_cast<FileSys::TitleType>(index), progress_callback);
}

void MainWindow::OnMenuRecentFile() {
    QAction* action = qobject_cast<QAction*>(sender());
    assert(action);

    const QString filename = action->data().toString();
    if (QFileInfo::exists(filename)) {
        BootGame(filename, ApplicationAppletParameters());
    } else {
        // Display an error message and remove the file from the list.
        QMessageBox::information(this, tr("File not found"),
                                 tr("File \"%1\" not found").arg(filename));

        UISettings::values.recent_files.removeOne(filename);
        UpdateRecentFiles();
    }
}

void MainWindow::UpdateBugReportGame(u64 program_id) {
    if (!bug_reporter) {
        return;
    }
    std::string title;
    std::string version;
    if (program_id != 0) {
        const FileSys::PatchManager pm(program_id, QtCommon::system->GetFileSystemController(),
                                       QtCommon::system->GetContentProvider());
        if (const auto metadata = pm.GetControlMetadata(); metadata.first) {
            title = metadata.first->GetApplicationName();
            version = metadata.first->GetVersionString();
        }
    }
    if (QtCommon::system->IsPoweredOn()) {
        if (title.empty()) {
            std::string game_name;
            if (QtCommon::system->GetGameName(game_name) == Loader::ResultStatus::Success) {
                title = std::move(game_name);
            }
        }
        if (version.empty()) {
            std::string display;
            if (QtCommon::system->GetAppLoader().ReadDisplayVersion(display) ==
                    Loader::ResultStatus::Success &&
                !display.empty()) {
                version = std::move(display);
            }
        }
    }
    const auto* device = QtCommon::system->GetRendererDeviceInfo();
    bug_reporter->SetGame(program_id, std::move(title), std::move(version),
                          device ? device->model : std::string{});
}

void MainWindow::OnStartupBugReports() {
    if (!bug_reporter) {
        return;
    }
    if (QApplication::activeModalWidget()) {
        QTimer::singleShot(1000, this, &MainWindow::OnStartupBugReports);
        return;
    }
    if (!UISettings::values.automatic_reports_asked.GetValue() &&
        BugReports::CanReportAutomatically()) {
        const bool on = AutomaticReportsQuestion::Ask(this);
        config->SaveAutomaticReports(on);
        bug_reporter->SetAutomatic(AutomaticReportsAnswer());
    }
    if (bug_reporter->CanSend()) {
        bug_reporter->ReportCrashes();
        bug_reporter->ShowFixed();
    }
}

void MainWindow::OnStartGame() {
    PreventOSSleep();

    QtCommon::emu_thread->SetRunning(true);

    UpdateMenuState();
    OnTasStateChanged();

    play_time_manager->SetProgramId(QtCommon::system->GetApplicationProcessProgramID());
    play_time_manager->Start();

    discord_rpc->Update();
    Common::FeralGamemode::Start();
}

void MainWindow::OnRestartGame() {
    if (!QtCommon::system->IsPoweredOn()) {
        return;
    }

    if (ConfirmShutdownGame()) {
        // Make a copy since ShutdownGame edits game_path
        const auto current_game = QString(current_game_path);
        ShutdownGame();
        BootGame(current_game, ApplicationAppletParameters());
    }
}

void MainWindow::OnPauseGame() {
    QtCommon::emu_thread->SetRunning(false);
    play_time_manager->Stop();
    UpdateMenuState();
    AllowOSSleep();
    Common::FeralGamemode::Stop();
}

void MainWindow::OnPauseContinueGame() {
    if (emulation_running) {
        if (QtCommon::emu_thread->IsRunning()) {
            OnPauseGame();
        } else {
            OnStartGame();
        }
    }
}

void MainWindow::OnStopGame() {
    if (!emulation_running || shutdown_game_in_progress || shutdown_dialog) {
        return;
    }

    if (ConfirmShutdownGame()) {
        play_time_manager->Stop();
        if (OnShutdownBegin()) {
            OnShutdownBeginDialog();
        } else {
            OnEmulationStopped();
        }
    }
}

bool MainWindow::ConfirmShutdownGame() {
    if (UISettings::values.confirm_before_stopping.GetValue() == ConfirmStop::Ask_Always) {
        if (QtCommon::system->GetExitLocked()) {
            if (!ConfirmForceLockedExit()) {
                return false;
            }
        } else {
            if (!ConfirmChangeGame()) {
                return false;
            }
        }
    } else {
        if (UISettings::values.confirm_before_stopping.GetValue() ==
                ConfirmStop::Ask_Based_On_Game &&
            QtCommon::system->GetExitLocked()) {
            if (!ConfirmForceLockedExit()) {
                return false;
            }
        }
    }
    return true;
}

void MainWindow::OnLoadComplete() {
    loading_screen->OnLoadComplete();

    perf_overlay = new PerformanceOverlay(this);
    perf_overlay->setVisible(ui->action_Show_Performance_Overlay->isChecked());

    connect(perf_overlay, &PerformanceOverlay::closed, perf_overlay,
            [this]() { ui->action_Show_Performance_Overlay->setChecked(false); });
}

void MainWindow::OnExecuteProgram(std::size_t program_index) {
    if (!emulation_running || shutdown_game_in_progress || shutdown_dialog) {
        LOG_WARNING(Frontend, "Dropping ExecuteProgram of index {}: no active session",
                    program_index);
        return;
    }

    const u64 previous_program_id = QtCommon::system->GetApplicationProcessProgramID();

    const auto current_path =
        QString::fromStdString(QtCommon::system->GetCurrentApplicationFilePath());

    LOG_INFO(Frontend, "ExecuteProgram requested, program_index={} previous_program_id={:016X}",
             program_index, previous_program_id);

    ShutdownGame();

    auto params = ApplicationAppletParameters();
    params.program_index = static_cast<s32>(program_index);
    params.launch_type = Service::AM::LaunchType::ApplicationInitiated;

    if (previous_program_id > static_cast<u64>(Service::AM::AppletProgramId::MaxProgramId)) {
        params.previous_program_index =
            static_cast<s32>(previous_program_id - FileSys::GetBaseTitleID(previous_program_id));
        params.program_id = previous_program_id;
    }

    const auto filename = current_path.isEmpty() ? last_filename_booted : current_path;

    LOG_DEBUG(Frontend, "ExecuteProgram booting from path: {}", filename.toStdString());

    BootGame(filename, params);
}

void MainWindow::OnExit() {
    if (shutdown_dialog) {
        return;
    }
    ShutdownGame();
}

void MainWindow::OnSaveConfig() {
    QtCommon::system->ApplySettings();
    config->SaveAllValues();
}

void MainWindow::ErrorDisplayDisplayError(QString error_code, QString error_text) {
    if (!emulation_running || close_pending || QtCommon::system->IsShuttingDown() || error_applet) {
        return;
    }

    error_applet = new OverlayDialog(render_window, *QtCommon::system, error_code, error_text,
                                     QString{}, tr("OK"), Qt::AlignLeft | Qt::AlignVCenter);
    error_applet->setWindowModality(Qt::NonModal);
    error_applet->installEventFilter(this);
    connect(error_applet, &QDialog::finished, this, [this] {
        auto* dialog = std::exchange(error_applet, nullptr);
        dialog->deleteLater();
        if (emulation_running) {
            emit ErrorDisplayFinished();
        }
    });
    error_applet->show();
}

void MainWindow::ErrorDisplayRequestExit() {
    if (error_applet) {
        error_applet->reject();
    }
}

void MainWindow::OnMenuReportCompatibility() {
    QtCommon::Frontend::Critical(
        tr("Function Disabled"),
        tr("Compatibility list reporting is currently disabled. Check back later!"));

    // #if defined(ARCHITECTURE_x86_64) && !defined(__APPLE__)
    //     const auto& caps = g_cpu_caps;
    //     const bool has_fma = caps.fma;
    //     const auto processor_count = std::thread::hardware_concurrency();
    //     const bool has_4threads = processor_count == 0 || processor_count >= 4;
    //     const bool has_8gb_ram = Common::GetMemInfo().TotalPhysicalMemory >= 8_GiB;
    //     const bool has_broken_vulkan = UISettings::values.has_broken_vulkan;

    //     if (!has_fma || !has_4threads || !has_8gb_ram || has_broken_vulkan) {
    //         QMessageBox::critical(this, tr("Hardware requirements not met"),
    //                               tr("Your system does not meet the recommended hardware
    //                               requirements. "
    //                                  "Compatibility reporting has been disabled."));
    //         return;
    //     }

    //     if (!Settings::values.eden_token.GetValue().empty() &&
    //         !Settings::values.eden_username.GetValue().empty()) {
    //     } else {
    //         QMessageBox::critical(
    //             this, tr("Missing phoenix Account"),
    //             tr("In order to submit a game compatibility test case, you must set up your web
    //             token "
    //                "and "
    //                "username.<br><br/>To link your eden account, go to Emulation &gt;
    //                Configuration "
    //                "&gt; "
    //                "Web."));
    //     }
    // #else
    //     QMessageBox::critical(this, tr("Hardware requirements not met"),
    //                           tr("Your system does not meet the recommended hardware
    //                           requirements. "
    //                              "Compatibility reporting has been disabled."));
    // #endif
}

void MainWindow::OpenURL(const QUrl& url) {
    const bool open = QDesktopServices::openUrl(url);
    if (!open) {
        QMessageBox::warning(this, tr("Error opening URL"),
                             tr("Unable to open the URL \"%1\".").arg(url.toString()));
    }
}

void MainWindow::OnOpenModsPage() {
    OnModManagerDialog(0);
}

void MainWindow::OnOpenUserHandbook() {
    OpenURL(QUrl(QStringLiteral("https://git.eden-emu.dev/eden-emu/eden/src/branch/master/docs/user/README.md")));
}

void MainWindow::ToggleFullscreen() {
    if (!emulation_running) {
        return;
    }
    next_start_fullscreen.reset();
    if (ui->action_Fullscreen->isChecked()) {
        ShowFullscreen();
    } else {
        HideFullscreen();
    }
}

// We're going to return the screen that the given window has the most pixels on
static QScreen* GuessCurrentScreen(QWidget* window) {
    const QList<QScreen*> screens = QGuiApplication::screens();
    if (screens.isEmpty()) {
        return QGuiApplication::primaryScreen();
    }
    return *std::max_element(
        screens.cbegin(), screens.cend(), [window](const QScreen* left, const QScreen* right) {
            const QSize left_size = left->geometry().intersected(window->geometry()).size();
            const QSize right_size = right->geometry().intersected(window->geometry()).size();
            return (left_size.height() * left_size.width()) <
                   (right_size.height() * right_size.width());
        });
}

bool MainWindow::UsingExclusiveFullscreen() {
    const QString platform = QGuiApplication::platformName();
    // On Linux (Wayland and X11), showFullScreen() sets compositor fullscreen without calling
    // setWindowFlags(), which would destroy the native window under a live Vulkan/OpenGL surface.
    return Settings::values.fullscreen_mode.GetValue() == Settings::FullscreenMode::Exclusive ||
           platform == QStringLiteral("wayland") || platform == QStringLiteral("wayland-egl") ||
           platform == QStringLiteral("xcb");
}

void MainWindow::ShowFullscreen() {
    const auto show_fullscreen = [this](QWidget* window) {
        if (UsingExclusiveFullscreen()) {
            window->showFullScreen();
            return;
        }
        window->hide();
        // A maximized window keeps the work area and ignores the new geometry, so the taskbar
        // stays visible; the saved geometry restores the maximized state afterwards.
        window->setWindowState(window->windowState() & ~Qt::WindowMaximized);
        window->setWindowFlags(window->windowFlags() | Qt::FramelessWindowHint);
        QScreen* current_screen = GuessCurrentScreen(window);
        if (current_screen == nullptr) {
            window->showFullScreen();
            return;
        }
        const auto screen_geometry = current_screen->geometry();
        window->setGeometry(screen_geometry.x(), screen_geometry.y(), screen_geometry.width(),
                            screen_geometry.height() + 1);
        window->raise();
        window->showNormal();
    };

    if (ui->action_Single_Window_Mode->isChecked()) {
        UISettings::values.geometry = saveGeometry();

        ui->menubar->hide();
        statusBar()->hide();

        show_fullscreen(this);
    } else {
        UISettings::values.renderwindow_geometry = render_window->saveGeometry();
        show_fullscreen(render_window);
    }
}

void MainWindow::HideFullscreen() {
    if (ui->action_Single_Window_Mode->isChecked()) {
        if (UsingExclusiveFullscreen()) {
            showNormal();
            restoreGeometry(UISettings::values.geometry);
        } else {
            hide();
            setWindowFlags(windowFlags() & ~Qt::FramelessWindowHint);
            restoreGeometry(UISettings::values.geometry);
            raise();
            show();
        }

        statusBar()->setVisible(ui->action_Show_Status_Bar->isChecked());
        ui->menubar->show();
    } else {
        if (UsingExclusiveFullscreen()) {
            render_window->showNormal();
            render_window->restoreGeometry(UISettings::values.renderwindow_geometry);
        } else {
            render_window->hide();
            render_window->setWindowFlags(windowFlags() & ~Qt::FramelessWindowHint);
            render_window->restoreGeometry(UISettings::values.renderwindow_geometry);
            render_window->raise();
            render_window->show();
        }
    }
}

void MainWindow::ToggleWindowMode() {
    if (ui->action_Single_Window_Mode->isChecked()) {
        // Render in the main window...
        render_window->BackupGeometry();
        ui->horizontalLayout->addWidget(render_window);
        render_window->setFocusPolicy(Qt::StrongFocus);
        if (emulation_running) {
            render_window->setVisible(true);
            render_window->setFocus();
            game_list->hide();
        }

    } else {
        // Render in a separate window...
        ui->horizontalLayout->removeWidget(render_window);
        render_window->setParent(nullptr);
        render_window->setFocusPolicy(Qt::NoFocus);
        if (emulation_running) {
            render_window->setVisible(true);
            render_window->RestoreGeometry();
            game_list->show();
        }
    }
}

void MainWindow::ResetWindowSize(u32 width, u32 height) {
    const auto aspect_ratio = Layout::EmulationAspectRatio(Settings::values.aspect_ratio.GetValue(),
                                                           float(height) / width);
    const bool single_window = ui->action_Single_Window_Mode->isChecked();
    QWidget* const target = single_window ? static_cast<QWidget*>(this) : render_window;
    if (target->isFullScreen()) {
        return;
    }
    // Resizing a maximized window leaves it marked as maximized at the new size, stuck in a corner.
    if (single_window && isMaximized()) {
        showNormal();
    } else if (!single_window && render_window->isMaximized()) {
        // A stopped game hides the render window; showNormal() would show it again.
        if (render_window->isHidden()) {
            render_window->setWindowState(render_window->windowState() & ~Qt::WindowMaximized);
        } else {
            render_window->showNormal();
        }
    }
    const bool show_status_bar = ui->action_Show_Status_Bar->isChecked();
    const auto status_bar_height = (single_window && show_status_bar) ? statusBar()->height() : 0;
    const auto menu_bar_height = single_window ? menuBar()->height() : 0;
    const auto extra_height = menu_bar_height + status_bar_height;

    auto* current_screen = this->screen();
    if (!current_screen) {
        current_screen = QGuiApplication::primaryScreen();
    }
    const auto available = current_screen ? current_screen->availableGeometry() : QRect();

    u32 target_h = height;
    u32 target_w = static_cast<u32>(std::round(height / aspect_ratio));

    if (!available.isEmpty()) {
        const int max_w = available.width();
        const int max_h = available.height() - extra_height;
        if (max_w > 0 && max_h > 0 &&
            (target_w > static_cast<u32>(max_w) || target_h > static_cast<u32>(max_h))) {
            const float scale = (std::min)(float(max_w) / target_w, float(max_h) / target_h);
            target_w = (std::max)(1U, static_cast<u32>(std::round(target_w * scale)));
            target_h = (std::max)(1U, static_cast<u32>(std::round(target_h * scale)));
        }
    }

    if (!single_window) {
        render_window->resize(target_w, target_h);
    } else {
        resize(target_w, target_h + extra_height);
    }
}

void MainWindow::ResetWindowSize720() {
    ResetWindowSize(Layout::ScreenUndocked::Width, Layout::ScreenUndocked::Height);
}

void MainWindow::ResetWindowSize900() {
    ResetWindowSize(1600U, 900U);
}

void MainWindow::ResetWindowSize1080() {
    ResetWindowSize(Layout::ScreenDocked::Width, Layout::ScreenDocked::Height);
}

void MainWindow::SetGameListMode(Settings::GameListMode mode) {
    ui->action_Grid_View->setChecked(mode == Settings::GameListMode::GridView);
    ui->action_Tree_View->setChecked(mode == Settings::GameListMode::TreeView);
    ui->action_Carousel_View->setChecked(mode == Settings::GameListMode::CarouselView);
    ui->action_Switch2_View->setChecked(mode == Settings::GameListMode::Switch2View);

    UISettings::values.game_list_mode = mode;
    ui->action_Show_Game_Name->setEnabled(mode != Settings::GameListMode::TreeView);

    CheckIconSize();
    game_list->ResetViewMode();
    UpdateGameDetailsPanel();
}

void MainWindow::SetGridView() {
    SetGameListMode(Settings::GameListMode::GridView);
}

void MainWindow::SetTreeView() {
    SetGameListMode(Settings::GameListMode::TreeView);
}

void MainWindow::SetCarouselView() {
    SetGameListMode(Settings::GameListMode::CarouselView);
}

void MainWindow::SetSwitch2View() {
    SetGameListMode(Settings::GameListMode::Switch2View);
}

void MainWindow::CheckIconSize() {
    // When in grid/carousel view mode, with text off
    // there is no point in having icons turned off
    auto actions = game_size_actions->actions();
    if (UISettings::values.game_list_mode.GetValue() != Settings::GameListMode::TreeView &&
        !UISettings::values.show_game_name.GetValue()) {
        u32 newSize = UISettings::values.game_icon_size.GetValue();
        if (newSize == 0) {
            newSize = 64;
            UISettings::values.game_icon_size.SetValue(newSize);
        }

        // Then disable the "none" action and update that menu.
        for (size_t i = 0; i < default_game_icon_sizes.size(); i++) {
            const auto current_size = newSize;
            const auto size = default_game_icon_sizes[i].first;
            if (current_size == size)
                actions.at(i)->setChecked(true);
        }

        // Update this if you add anything before None.
        actions.at(0)->setEnabled(false);
    } else {
        actions.at(0)->setEnabled(true);
    }
}

void MainWindow::ToggleShowGameName() {
    auto& setting = UISettings::values.show_game_name;
    const bool newValue = !setting.GetValue();
    ui->action_Show_Game_Name->setChecked(newValue);
    setting.SetValue(newValue);

    CheckIconSize();

    game_list->UpdateIconSizes();
}

void MainWindow::OnConfigure() {
    const auto old_theme = UISettings::values.theme;
    const bool old_discord_presence = UISettings::values.enable_discord_presence.GetValue();
    const auto old_language_index = Settings::values.language_index.GetValue();
    const bool old_gamemode = UISettings::values.enable_gamemode.GetValue();
#ifdef __unix__
    const bool old_force_x11 = UISettings::values.gui_force_x11.GetValue();
#endif
    const bool old_nextendo_sync = Settings::values.nextendo_sync_profile.GetValue();
    const auto old_current_user = Settings::values.current_user.GetValue();
    const auto nextendo_pid = [] {
        const auto account = Common::Nextendo::LoadAccount(
            Service::Account::Nextendo::CurrentProfile(*QtCommon::system));
        return account ? account->pid : 0;
    };
    const u64 old_nextendo_pid = nextendo_pid();

    Settings::SetConfiguringGlobal(true);
    UISettings::values.fullscreen =
        next_start_fullscreen.value_or(ui->action_Fullscreen->isChecked());
    ConfigureDialog configure_dialog(this, hotkey_registry, input_subsystem.get(),
                                     vk_device_records, *QtCommon::system,
                                     !multiplayer_state->IsHostingPublicRoom());
    connect(&configure_dialog, &ConfigureDialog::LanguageChanged, this,
            &MainWindow::OnLanguageChanged);
    configure_dialog.OpenPage(std::exchange(configure_start_page, 0));
    connect(&configure_dialog, &ConfigureDialog::ExternalContentDirsChanged, this,
            &MainWindow::OnGameListRefresh);
    connect(&configure_dialog, &ConfigureDialog::AutomaticReportsChanged, this, [this](bool on) {
        config->SaveAutomaticReports(on);
        if (bug_reporter) {
            bug_reporter->SetAutomatic(AutomaticReportsAnswer());
        }
    });

    const auto result = configure_dialog.exec();
    const auto mp_action = configure_dialog.RequestedMultiplayerAction();
    if (configure_dialog.BestSettingsRequested()) {
        // "Find Best Settings for This PC" closed the window without applying what was in it.
        QTimer::singleShot(0, this, &MainWindow::OnApplyRecommendedSettings);
    }
    if (result != QDialog::Accepted && !UISettings::values.configuration_applied &&
        !UISettings::values.reset_to_defaults) {
        // Runs if the user hit Cancel or closed the window, and did not ever press the Apply button
        // or `Reset to Defaults` button
        return;
    } else if (result == QDialog::Accepted) {
        // Only apply new changes if user hit Okay
        // This is here to avoid applying changes if the user hit Apply, made some changes, then hit
        // Cancel
        configure_dialog.ApplyConfiguration();
    } else if (UISettings::values.reset_to_defaults) {
        LOG_INFO(Frontend, "Resetting all settings to defaults");
        if (!Common::FS::RemoveFile(config->GetConfigFilePath())) {
            LOG_WARNING(Frontend, "Failed to remove configuration file");
        }
        if (!Common::FS::RemoveDirContentsRecursively(
                Common::FS::GetEdenPath(Common::FS::EdenPath::ConfigDir) / "custom")) {
            LOG_WARNING(Frontend, "Failed to remove custom configuration files");
        }
        if (!Common::FS::RemoveDirRecursively(
                Common::FS::GetEdenPath(Common::FS::EdenPath::CacheDir) / "game_list")) {
            LOG_WARNING(Frontend, "Failed to remove game metadata cache files");
        }

        // Explicitly save the game directories, since reinitializing config does not explicitly do
        // so.
        QVector<UISettings::GameDir> old_game_dirs = std::move(UISettings::values.game_dirs);
        QVector<u64> old_favorited_ids = std::move(UISettings::values.favorited_ids);

        Settings::values.disabled_addons.clear();

        config = std::make_unique<QtConfig>();
        UISettings::values.reset_to_defaults = false;

        UISettings::values.game_dirs = std::move(old_game_dirs);
        UISettings::values.favorited_ids = std::move(old_favorited_ids);

        InitializeRecentFileMenuActions();

        SetDefaultUIGeometry();
        RestoreUIState();
        if (bug_reporter) {
            bug_reporter->SetAutomatic(AutomaticReportsAnswer());
        }
    }
    {
        // The action follows the window while a game runs; the new start value waits for its end.
        const bool start_fullscreen = UISettings::values.fullscreen.GetValue();
        if (emulation_running) {
            if (start_fullscreen != ui->action_Fullscreen->isChecked()) {
                next_start_fullscreen = start_fullscreen;
            }
        } else {
            ui->action_Fullscreen->setChecked(start_fullscreen);
        }
    }
    InitializeHotkeys();

    if (UISettings::values.theme != old_theme) {
        UpdateUITheme();
    }
    if (UISettings::values.enable_discord_presence.GetValue() != old_discord_presence) {
        SetDiscordEnabled(UISettings::values.enable_discord_presence.GetValue());
    }
    if (UISettings::values.enable_gamemode.GetValue() != old_gamemode) {
        SetGamemodeEnabled(UISettings::values.enable_gamemode.GetValue());
    }
#ifdef __unix__
    if (UISettings::values.gui_force_x11.GetValue() != old_force_x11) {
        GraphicsBackend::SetForceX11(UISettings::values.gui_force_x11.GetValue());
    }
#endif
    // Just ticked, or a sign-in or another user since.
    if (!old_nextendo_sync || nextendo_pid() != old_nextendo_pid ||
        Settings::values.current_user.GetValue() != old_current_user) {
        SyncNextendoProfile(true);
    }

    if (!multiplayer_state->IsHostingPublicRoom()) {
        multiplayer_state->UpdateCredentials();
    }

    emit UpdateThemedIcons();

    const auto reload = UISettings::values.is_game_list_reload_pending.exchange(false);
    if (reload || Settings::values.language_index.GetValue() != old_language_index) {
        game_list->PopulateAsync(UISettings::values.game_dirs);
    }

    UISettings::values.configuration_applied = false;
    UpdateMenuState();

    config->SaveAllValues();

    switch (mp_action) {
    case ConfigureDialog::MultiplayerAction::ViewLobby:
        QTimer::singleShot(0, multiplayer_state, &MultiplayerState::OnViewLobby);
        break;
    case ConfigureDialog::MultiplayerAction::CreateRoom:
        QTimer::singleShot(0, multiplayer_state, &MultiplayerState::OnCreateRoom);
        break;
    case ConfigureDialog::MultiplayerAction::DirectConnect:
        QTimer::singleShot(0, multiplayer_state, &MultiplayerState::OnDirectConnectToRoom);
        break;
    case ConfigureDialog::MultiplayerAction::None:
        break;
    }

    if ((UISettings::values.hide_mouse || Settings::values.mouse_panning) && emulation_running) {
        render_window->installEventFilter(render_window);
        render_window->setAttribute(Qt::WA_Hover, true);
    } else {
        render_window->removeEventFilter(render_window);
        render_window->setAttribute(Qt::WA_Hover, false);
    }

    if (UISettings::values.hide_mouse) {
        mouse_hide_timer.start();
    }

    // Restart camera config
    if (emulation_running) {
        render_window->FinalizeCamera();
        render_window->InitializeCamera();
    }

    if (!UISettings::values.has_broken_vulkan) {
        renderer_status_button->setEnabled(!emulation_running);
    }

    UpdateStatusButtons();
    UpdateSessionTimer();
    controller_dialog->refreshConfiguration();
    QtCommon::system->ApplySettings();
}

void MainWindow::OnConfigureTas() {
    ConfigureTasDialog dialog(this);
    const auto result = dialog.exec();

    if (result != QDialog::Accepted && !UISettings::values.configuration_applied) {
        Settings::RestoreGlobalState(QtCommon::system->IsPoweredOn());
        return;
    } else if (result == QDialog::Accepted) {
        dialog.ApplyConfiguration();
        OnSaveConfig();
    }
}

void MainWindow::OnTasStartStop() {
    if (!emulation_running) {
        return;
    }

    // Disable system buttons to prevent TAS from executing a hotkey
    auto* controller =
        QtCommon::system->HIDCore().GetEmulatedController(Core::HID::NpadIdType::Player1);
    controller->ResetSystemButtons();

    input_subsystem->GetTas()->StartStop();
    OnTasStateChanged();
}

void MainWindow::OnTasRecord() {
    if (!emulation_running) {
        return;
    }
    if (is_tas_recording_dialog_active) {
        return;
    }

    // Disable system buttons to prevent TAS from recording a hotkey
    auto* controller =
        QtCommon::system->HIDCore().GetEmulatedController(Core::HID::NpadIdType::Player1);
    controller->ResetSystemButtons();

    const bool is_recording = input_subsystem->GetTas()->Record();
    if (!is_recording) {
        if (Settings::values.tas_show_recording_dialog.GetValue()) {
            is_tas_recording_dialog_active = true;

            bool answer = question(this, tr("TAS Recording"), tr("Overwrite file of player 1?"),
                                   QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);

            input_subsystem->GetTas()->SaveRecording(answer);
            is_tas_recording_dialog_active = false;
        } else {
            input_subsystem->GetTas()->SaveRecording(true);
        }
    }
    OnTasStateChanged();
}

void MainWindow::OnTasReset() {
    input_subsystem->GetTas()->Reset();
}

void MainWindow::OnToggleDockedMode() {
    const bool is_docked = Settings::IsDockedMode();
    auto* player_1 =
        QtCommon::system->HIDCore().GetEmulatedController(Core::HID::NpadIdType::Player1);
    auto* handheld =
        QtCommon::system->HIDCore().GetEmulatedController(Core::HID::NpadIdType::Handheld);

    if (!is_docked && handheld->IsConnected()) {
        QMessageBox::warning(this, tr("Invalid config detected"),
                             tr("Handheld controller can't be used on docked mode. Pro "
                                "controller will be selected."));
        handheld->Disconnect();
        player_1->SetNpadStyleIndex(Core::HID::NpadStyleIndex::Fullkey);
        player_1->Connect();
        controller_dialog->refreshConfiguration();
    }

    Settings::values.use_docked_mode.SetValue(is_docked ? Settings::ConsoleMode::Handheld
                                                        : Settings::ConsoleMode::Docked);
    UpdateDockedButton();
    OnDockedModeChanged(is_docked, !is_docked, *QtCommon::system);
}

void MainWindow::OnToggleGpuAccuracy() {
    switch (Settings::values.gpu_accuracy.GetValue()) {
    case Settings::GpuAccuracy::Low:
        Settings::values.gpu_accuracy.SetValue(Settings::GpuAccuracy::High);
        break;
    case Settings::GpuAccuracy::High:
        Settings::values.gpu_accuracy.SetValue(Settings::GpuAccuracy::Low);
        break;
    }

    QtCommon::system->ApplySettings();
    UpdateGPUAccuracyButton();
}

void MainWindow::OnMute() {
    Settings::values.audio_muted = !Settings::values.audio_muted;
    UpdateVolumeUI();
}

void MainWindow::OnDecreaseVolume() {
    Settings::values.audio_muted = false;
    const auto current_volume = static_cast<s32>(Settings::values.volume.GetValue());
    int step = 5;
    if (current_volume <= 30) {
        step = 2;
    }
    if (current_volume <= 6) {
        step = 1;
    }
    Settings::values.volume.SetValue((std::max)(current_volume - step, 0));
    UpdateVolumeUI();
}

void MainWindow::OnIncreaseVolume() {
    Settings::values.audio_muted = false;
    const auto current_volume = static_cast<s32>(Settings::values.volume.GetValue());
    int step = 5;
    if (current_volume < 30) {
        step = 2;
    }
    if (current_volume < 6) {
        step = 1;
    }
    Settings::values.volume.SetValue(current_volume + step);
    UpdateVolumeUI();
}

QWidget* MainWindow::GameSurface() const {
    if (render_window != nullptr && render_window->isVisible()) {
        return render_window;
    }
    return centralWidget();
}

void MainWindow::AddQuickGraphicsMenu(QMenu& menu) {
    // One submenu per choice, the current value ticked.
    const auto choices = [&menu](const QString& title, const auto& texts, const auto& current,
                                 auto pick) {
        QMenu* const sub = menu.addMenu(title);
        auto* const group = new QActionGroup(sub);
        for (const auto& [choice, text] : texts) {
            QAction* const action = sub->addAction(text, [pick, value = choice] { pick(value); });
            action->setCheckable(true);
            action->setChecked(choice == current);
            group->addAction(action);
        }
        return sub;
    };
    choices(tr("Upscaling Filter"), ConfigurationShared::scaling_filter_texts_map,
            Settings::values.scaling_filter.GetValue(), [this](Settings::ScalingFilter filter) {
                Settings::values.scaling_filter.SetValue(filter);
                UpdateFilterText();
            });
    choices(tr("Anti-Aliasing"), ConfigurationShared::anti_aliasing_texts_map,
            Settings::values.anti_aliasing.GetValue(), [this](Settings::AntiAliasing mode) {
                Settings::values.anti_aliasing.SetValue(mode);
                UpdateAAText();
            });
    {
        QMenu* const sub = menu.addMenu(tr("Frame Generation"));
        auto* const group = new QActionGroup(sub);
        const bool on = Settings::values.frame_gen.GetValue();
        QAction* const off = sub->addAction(tr("Off"), [this] {
            Settings::values.frame_gen.SetValue(false);
            UpdateFrameGenButton();
        });
        off->setCheckable(true);
        off->setChecked(!on);
        group->addAction(off);
        for (const auto& [choice, text] : ConfigurationShared::frame_gen_type_texts_map) {
            QAction* const action = sub->addAction(text, [this, type = choice] {
                Settings::values.frame_gen_type.SetValue(type);
                Settings::values.frame_gen.SetValue(true);
                UpdateFrameGenButton();
            });
            action->setCheckable(true);
            action->setChecked(on && Settings::FrameGenTypeInUse() == choice);
            group->addAction(action);
        }
    }
    choices(tr("Console Mode"), ConfigurationShared::use_docked_mode_texts_map,
            Settings::values.use_docked_mode.GetValue(), [this](Settings::ConsoleMode mode) {
                if (mode != Settings::values.use_docked_mode.GetValue()) {
                    OnToggleDockedMode();
                }
            });
    menu.addAction(tr("Graphics Settings..."), this, &MainWindow::OnConfigure);
}

void MainWindow::OnToggleAdaptingFilter() {
    auto filter = Settings::values.scaling_filter.GetValue();
    filter = Settings::ScalingFilter(u32(filter) + 1);
    if (u32(filter) > u32(Settings::EnumMetadata<Settings::ScalingFilter>::GetLast()))
        filter = Settings::EnumMetadata<Settings::ScalingFilter>::GetFirst();
    Settings::values.scaling_filter.SetValue(filter);
    filter_status_button->setChecked(true);
    UpdateFilterText();
}

void MainWindow::OnToggleGraphicsAPI() {
    auto api = Settings::values.renderer_backend.GetValue();
    switch (api) {
#ifdef HAS_OPENGL
    case Settings::RendererBackend::Vulkan:
        api = Settings::RendererBackend::OpenGL_GLSL;
        break;
    case Settings::RendererBackend::OpenGL_GLSL:
        api = Settings::RendererBackend::OpenGL_GLASM;
        break;
    case Settings::RendererBackend::OpenGL_GLASM:
        api = Settings::RendererBackend::OpenGL_SPIRV;
        break;
    case Settings::RendererBackend::OpenGL_SPIRV:
        api = Settings::RendererBackend::Null;
        break;
#else
    case Settings::RendererBackend::Vulkan:
        api = Settings::RendererBackend::Null;
        break;
#endif
    case Settings::RendererBackend::Null:
        api = Settings::RendererBackend::Vulkan;
        break;
    default:
        break;
    }
    Settings::values.renderer_backend.SetValue(api);
    renderer_status_button->setChecked(api == Settings::RendererBackend::Vulkan);
    UpdateAPIText();
}

namespace {
u64 ParseModStoreTitleId(const QString& title_id) {
    if (title_id.size() != 16) {
        return 0;
    }
    const auto id = title_id.toULongLong(nullptr, 16);
    return title_id.compare(QString::fromStdString(fmt::format("{:016X}", id)),
                            Qt::CaseInsensitive) == 0
               ? id
               : 0;
}
} // Anonymous namespace

void MainWindow::OnOpenModStore() {
    if (OpenModStore(this, 0, {})) {
        game_list->RefreshGameDirectory(); // the add-ons column shows what changed
    }
}

bool MainWindow::OpenModStore(QWidget* parent, u64 initial_title_id, const std::string& file_name) {
    // Lichii's Mod Store (#2405): browse the catalog, check a mod against the installed game,
    // install it into the mods folder and switch it on or off.
    auto& system = *QtCommon::system;
    if (mod_store_open || close_pending || boot_in_progress || emulation_running ||
        system.IsPoweredOn()) {
        return false;
    }
    if (nx_metadata_write_in_progress) {
        QMessageBox::information(parent, tr("Mod Store"),
                                 tr("Wait for the NX metadata edit to finish before browsing mods."));
        return false;
    }
    if (game_list->IsPopulating()) {
        QMessageBox::information(parent, tr("Mod Store"),
                                 tr("Wait for the game library to finish loading before browsing mods."));
        return false;
    }
    mod_store_open = true;
    game_list->SetScanEnabled(false, false);
    SCOPE_EXIT {
        game_list->SetScanEnabled(true);
        mod_store_open = false;
    };
    // A game's identity (version, build ID) from its file in the library.
    const auto lookup = [&](const QString& title_id) -> ModStore::GameIdentity {
        const auto id = ParseModStoreTitleId(title_id);
        if (id == 0) {
            return {};
        }
        const auto open_game = [&](FileSys::VirtualFile file) -> std::unique_ptr<Loader::AppLoader> {
            auto loader = Loader::GetLoader(system, std::move(file), id);
            u64 actual_id{};
            return loader && loader->ReadProgramId(actual_id) == Loader::ResultStatus::Success &&
                           actual_id == id
                       ? std::move(loader)
                       : nullptr;
        };
        const auto open_path = [&](const std::string& path) {
            return open_game(Core::GetGameFileFromPath(QtCommon::vfs, path));
        };
        std::unique_ptr<Loader::AppLoader> loader;
        if (id == initial_title_id && !file_name.empty()) {
            loader = open_path(file_name);
        } else {
            const auto* const model = game_list->GetModel();
            const auto matches = model->match(model->index(0, 0), GameListItemPath::ProgramIdRole,
                                              QVariant::fromValue(qulonglong{id}), -1,
                                              Qt::MatchExactly | Qt::MatchRecursive);
            for (const auto& match : matches) {
                const auto candidate = match.data(GameListItemPath::FullPathRole).toString().toStdString();
                if (!candidate.empty() && (loader = open_path(candidate))) {
                    break;
                }
            }
            if (!loader) {
                loader = open_game(system.GetContentProvider().GetEntryUnparsed(
                    id, FileSys::ContentRecordType::Program));
            }
        }
        if (!loader) {
            return {};
        }
        ModStore::GameIdentity result{.installed = true};
        if (const auto build = loader->ReadMainBuildIdHex(system);
            build && build->find_first_not_of('0') != std::string::npos) {
            result.build_id = QString::fromStdString(*build);
        }
        const bool updatable = loader->IsRomFSUpdatable();
        const bool native_nx = updatable && loader->GetFileType() == Loader::FileType::NX;
        std::string version;
        if (!native_nx && loader->ReadDisplayVersion(version) == Loader::ResultStatus::Success) {
            result.display_version = QString::fromStdString(version).trimmed();
        }
        if (result.display_version.isEmpty() && updatable) {
            const FileSys::PatchManager patch{id, system.GetFileSystemController(),
                                             system.GetContentProvider()};
            if (const auto control = patch.GetControlMetadata().first) {
                result.display_version = QString::fromStdString(control->GetVersionString()).trimmed();
            }
        }
        return result;
    };
    return ModStore::ShowDialog(
        parent,
        {.base_url = QString::fromStdString(UISettings::values.mod_store_api_url.GetValue()),
         .initial_title_id = initial_title_id == 0
                                 ? QString{}
                                 : QString::fromStdString(fmt::format("{:016X}", initial_title_id)),
         .mods_root = QDir(QString::fromStdString(
                               Common::FS::GetEdenPathString(Common::FS::EdenPath::LoadDir)))
                          .absolutePath(),
         .game_identity = lookup,
         .is_enabled =
             [](const QString& title_id, const QString& addon) {
                 const auto id = ParseModStoreTitleId(title_id);
                 if (id == 0 || addon.isEmpty()) {
                     return false;
                 }
                 const auto& disabled = Settings::values.disabled_addons;
                 const auto it = disabled.find(id);
                 return it == disabled.end() ||
                        std::ranges::find(it->second, addon.toStdString()) == it->second.end();
             },
         .set_enabled =
             [&](const QString& title_id, const QString& addon, bool enabled) {
                 const auto id = ParseModStoreTitleId(title_id);
                 return id != 0 && !addon.isEmpty() && !system.IsPoweredOn() &&
                        config->SetAddonEnabled(id, addon.toStdString(), enabled);
             }});
}

void MainWindow::OnConfigurePerGame() {
    const u64 title_id = QtCommon::system->GetApplicationProcessProgramID();
    OpenPerGameConfiguration(title_id, current_game_path.toStdString());
}

void MainWindow::OpenPerGameConfiguration(u64 title_id, const std::string& file_name) {
    Settings::SetConfiguringGlobal(false);
    ConfigurePerGame dialog(this, title_id, file_name, vk_device_records, *QtCommon::system);
    dialog.LoadFromFile(Core::GetGameFileFromPath(QtCommon::vfs, file_name));
    if (const QModelIndex game = game_list->SelectedGame();
        game.isValid() && game.data(GameListItemPath::ProgramIdRole).toULongLong() == title_id) {
        QPixmap picture = game.data(GameListItemPath::LargePictureRole).value<QPixmap>();
        if (picture.isNull()) {
            picture = game.data(Qt::DecorationRole).value<QPixmap>();
        }
        dialog.SetListInfo(game.data(GameListItemPath::TitleRole).toString(), picture);
    }

    const auto result = dialog.exec();

    if (result != QDialog::Accepted && !UISettings::values.configuration_applied) {
        Settings::RestoreGlobalState(QtCommon::system->IsPoweredOn());
        return;
    } else if (result == QDialog::Accepted) {
        dialog.ApplyConfiguration();
    }

    const auto reload = UISettings::values.is_game_list_reload_pending.exchange(false);
    if (reload) {
        OnGameListRefresh();
    }

    // Do not cause the global config to write local settings into the config file
    const bool is_powered_on = QtCommon::system->IsPoweredOn();
    Settings::RestoreGlobalState(is_powered_on);
    QtCommon::system->HIDCore().ReloadInputDevices();

    UISettings::values.configuration_applied = false;
    UpdateMenuState();

    if (!is_powered_on) {
        config->SaveAllValues();
    }
}

void MainWindow::OnLoadAmiibo() {
    if (amiibo_library == nullptr) {
        amiibo_library =
            new AmiiboLibraryDialog(this, input_subsystem.get(), QtCommon::system->HIDCore());
        connect(amiibo_library, &AmiiboLibraryDialog::LibraryChanged, this,
                &MainWindow::OnSaveConfig);
    }
    // The hotkey toggles the window so it can be dismissed without leaving the game.
    if (amiibo_library->isVisible() && amiibo_library->isActiveWindow()) {
        amiibo_library->hide();
        return;
    }
    amiibo_library->show();
    amiibo_library->raise();
    amiibo_library->activateWindow();
}

// TODO(crueter): does this need to be ported to QML?
bool MainWindow::question(QWidget* parent, const QString& title, const QString& text,
                          QMessageBox::StandardButtons buttons,
                          QMessageBox::StandardButton defaultButton) {
    QMessageBox* box_dialog = new QMessageBox(parent);
    box_dialog->setWindowTitle(title);
    box_dialog->setText(text);
    box_dialog->setStandardButtons(buttons);
    box_dialog->setDefaultButton(defaultButton);

    ControllerNavigation* controller_navigation =
        new ControllerNavigation(QtCommon::system->HIDCore(), box_dialog);
    connect(controller_navigation, &ControllerNavigation::TriggerKeyboardEvent,
            [box_dialog](Qt::Key key) {
                if (!box_dialog->isActiveWindow()) {
                    return;
                }
                MenuSounds::Click();
                QKeyEvent* event = new QKeyEvent(QEvent::KeyPress, key, Qt::NoModifier);
                QCoreApplication::postEvent(box_dialog, event);
            });
    int res = box_dialog->exec();

    controller_navigation->UnloadController();
    return res == QMessageBox::Yes;
}

void MainWindow::LoadAmiibo(const QString& filename) {
    auto* virtual_amiibo = input_subsystem->GetVirtualAmiibo();
    const QString title = tr("Error loading Amiibo data");
    // Remove amiibo if one is connected
    if (virtual_amiibo->GetCurrentState() == InputCommon::VirtualAmiibo::State::TagNearby) {
        virtual_amiibo->CloseAmiibo();
        QMessageBox::warning(this, tr("Amiibo"), tr("The current amiibo has been removed"));
        return;
    }

    switch (virtual_amiibo->LoadAmiibo(filename.toStdString())) {
    case InputCommon::VirtualAmiibo::Info::NotAnAmiibo:
        QMessageBox::warning(this, title, tr("The selected file is not a valid amiibo"));
        break;
    case InputCommon::VirtualAmiibo::Info::UnableToLoad:
        QMessageBox::warning(this, title, tr("The selected file is already on use"));
        break;
    case InputCommon::VirtualAmiibo::Info::WrongDeviceState:
        QMessageBox::warning(this, title, tr("The current game is not looking for amiibos"));
        break;
    case InputCommon::VirtualAmiibo::Info::Unknown:
        QMessageBox::warning(this, title, tr("An unknown error occurred"));
        break;
    default:
        break;
    }
}

void MainWindow::OnOpenRootDataFolder() {
    QtCommon::Game::OpenRootDataFolder();
}

void MainWindow::OnOpenNANDFolder() {
    QtCommon::Game::OpenNANDFolder();
}

void MainWindow::OnOpenSDMCFolder() {
    QtCommon::Game::OpenSDMCFolder();
}

void MainWindow::OnOpenModFolder() {
    QtCommon::Game::OpenModFolder();
}

void MainWindow::OnOpenLogFolder() {
    QtCommon::Game::OpenLogFolder();
}

void MainWindow::OnVerifyInstalledContents() {
    QtCommon::Content::VerifyInstalledContents();
}

void MainWindow::OnInstallFirmware() {
    QtCommon::Content::InstallFirmware();
    OnCheckFirmwareDecryption();
}

void MainWindow::OnInstallFirmwareFromZIP() {
    QtCommon::Content::InstallFirmwareZip();
    OnCheckFirmwareDecryption();
}

// TODO(crueter): QtCommon this: game list populate can be a signal?
void MainWindow::OnInstallDecryptionKeys() {
    // Don't do this while emulation is running.
    if (QtCommon::emu_thread != nullptr && QtCommon::emu_thread->IsRunning())
        return;

    QtCommon::Content::InstallKeys();

    game_list->PopulateAsync(UISettings::values.game_dirs);
    OnCheckFirmwareDecryption();
}

void MainWindow::OnEngineGuide() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("PhoenixEmu Architecture & Engine Guide"));
    dialog.resize(720, 520);

    auto* layout = new QVBoxLayout(&dialog);
    auto* browser = new QTextBrowser(&dialog);
    browser->setOpenExternalLinks(true);
    browser->setHtml(tr(
        "<h2>PhoenixEmu Architecture & Engine Guide</h2>"
        "<p>Welcome to <b>PhoenixEmu</b>. This guide details how the emulator processes guest code, graphics, and performance features.</p>"
        "<hr/>"
        "<h3>1. CPU Emulation & Dynamic Recompiler (JIT)</h3>"
        "<p>PhoenixEmu utilizes the <b>Dynarmic</b> JIT compiler to translate 64-bit ARMv8 guest code into host x86_64 machine code in real-time. "
        "Guest virtual memory is mapped via chunked host page allocations. When a game allocates 2 GiB or more of backing memory, PhoenixEmu uses a staggered commit pipeline with exponential-backoff retries, allowing Windows to safely expand <code>pagefile.sys</code> without memory exhaustion crashes (Error 1455).</p>"
        "<h3>2. GPU Translation & SPIR-V Pipeline</h3>"
        "<p>The guest Tegra/Maxwell GPU command stream and shaders are translated directly into standard Vulkan SPIR-V intermediate representation: "
        "<ul>"
        "<li><b>Asynchronous Shader Compilation</b>: Prevents micro-stuttering by compiling pipelines in background threads while continuing execution.</li>"
        "<li><b>Pipeline Binary Cache</b>: Persists compiled driver pipelines to disk to ensure lightning-fast subsequent boots.</li>"
        "</ul></p>"
        "<h3>3. AMD RDNA Micro-Tuning & Memory Architecture</h3>"
        "<p>Modern AMD RDNA GPUs benefit from specialized architectural alignment: "
        "<ul>"
        "<li><b>Wave32 Subgroups</b>: Compute pipelines enforce 32-lane subgroups (<code>ForceComputeWave32</code>), matching guest GPU warps 1:1 for maximum hardware occupancy.</li>"
        "<li><b>Smart Access Memory (SAM) / ReBAR</b>: Direct PCIe BAR streaming routes host memory buffers straight to high-speed VRAM.</li>"
        "<li><b>ASTC-to-BC3 Recompression</b>: Automatically recompresses Switch ASTC textures to BC3 format on low-VRAM GPUs, reducing texture footprint by up to 75%.</li>"
        "</ul></p>"
        "<h3>4. FSR 3.1 / FSR 4 & Frame Generation</h3>"
        "<p>PhoenixEmu features universal fidelity upscaling and temporal frame generation: "
        "<ul>"
        "<li><b>Optical Camera Motion</b>: Calculates camera motion vectors from projection matrices to guide temporal reconstruction.</li>"
        "<li><b>Reactive HUD Mask</b>: Detects static UI and HUD elements, preserving pin-sharp UI clarity while generating smooth 60–120 FPS scene frames.</li>"
        "</ul></p>"
        "<h3>5. Mesh Shader Fallback & Local Wireless (LDN)</h3>"
        "<p>Older GPUs without native <code>VK_EXT_mesh_shader</code> support automatically execute mesh programs via an optimized compute emulation stage. Meanwhile, LDN local wireless networking uses instant condition-variable event dispatch to eliminate lobby scan delays.</p>"
    ));

    auto* buttonBox = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    layout->addWidget(browser);
    layout->addWidget(buttonBox);
    dialog.exec();
}

void MainWindow::OnAbout() {
    AboutDialog aboutDialog(this);
    aboutDialog.exec();
}

void MainWindow::OnEdenDependencies() {
    DepsDialog depsDialog(this);
    depsDialog.exec();
}

namespace {
/// A Valve Steam Deck: the board vendor (LCD "Jupiter", OLED "Galileo").
bool IsSteamDeck() {
#ifdef __linux__
    QFile vendor{QStringLiteral("/sys/devices/virtual/dmi/id/board_vendor")};
    return vendor.open(QFile::ReadOnly) && vendor.readAll().trimmed() == "Valve";
#else
    return false;
#endif
}
} // Anonymous namespace

void MainWindow::OfferSteamDeckTips() {
    if (emulation_running || boot_in_progress || close_pending || !IsSteamDeck() ||
        Settings::values.steam_deck_tips_shown.GetValue()) {
        return;
    }
    constexpr u64 GiB = u64{1} << 30;
    const auto& memory = Common::GetMemInfo();
    // A 16 GB Deck reports about 14.5 GiB with the default 1 GB UMA frame buffer; under 13 the
    // buffer is set larger and takes RAM the games need. Swap under 8 GiB fills while loading.
    const bool large_uma = memory.TotalPhysicalMemory < 13 * GiB;
    const bool small_swap = memory.TotalSwapMemory < 8 * GiB;
    Settings::values.steam_deck_tips_shown = true;
    OnSaveConfig();
    if (!large_uma && !small_swap) {
        return;
    }
    QString text = tr("Switch 2 games need a lot of memory, and SteamOS closes the emulator "
                      "when it runs out (the log says \"SIGTERM from ... earlyoom\").<br><br>");
    if (large_uma) {
        text += tr("<b>RAM:</b> this Deck reports %1 GB. In the BIOS (hold Volume Up and press "
                   "Power, then Setup Utility > Advanced), set <b>UMA Frame Buffer Size</b> "
                   "to <b>1G</b>: the graphics still borrow more when they need it.<br><br>")
                    .arg(static_cast<double>(memory.TotalPhysicalMemory) / GiB, 0, 'f', 1);
    }
    if (small_swap) {
        text += tr("<b>Swap:</b> %1 GB. A larger swap file (16 GB, for example with "
                   "CryoUtilities) gives games room while they load.")
                    .arg(static_cast<double>(memory.TotalSwapMemory) / GiB, 0, 'f', 1);
    }
    QMessageBox::information(this, tr("Steam Deck memory"), text);
}

Settings::HostProfile MainWindow::RecommendedHost(QString& host_text) {
    // The PC the settings are chosen for: the GPU picked in Graphics (the first one before any
    // was), its video memory, and the RAM.
    Settings::HostProfile host;
    host.ram_bytes = Common::GetMemInfo().TotalPhysicalMemory;
#ifdef _WIN32
    host.windows = true;
#else
    host.windows = false;
#endif
    host.steam_deck = IsSteamDeck();
    QString gpu_name = tr("Unknown graphics card");
    if (vk_device_records.empty()) {
        VkDeviceInfo::PopulateRecords(vk_device_records, this->window()->windowHandle());
    }
    if (!vk_device_records.empty()) {
        const size_t index = (std::min)(
            static_cast<size_t>(Settings::values.vulkan_device.GetValue(true)),
            vk_device_records.size() - 1);
        const auto& record = vk_device_records[index];
        host.amd = record.vendor_id == 0x1002;
        host.integrated = record.integrated;
        host.vram_bytes = record.vram_bytes;
        gpu_name = QString::fromStdString(record.name);
    }
    if (host.steam_deck) {
        gpu_name = tr("Steam Deck (%1)").arg(gpu_name);
    }
    host_text =
        tr("%1, %2 GB of video memory, %3 GB of RAM.")
            .arg(gpu_name)
            .arg(static_cast<double>(host.vram_bytes) / (1024.0 * 1024.0 * 1024.0), 0, 'f', 0)
            .arg(static_cast<double>(host.ram_bytes) / (1024.0 * 1024.0 * 1024.0), 0, 'f', 0);
    LOG_INFO(Config,
             "Recommended settings for: {} (AMD {}, integrated {}), {} MiB of video memory, {} "
             "MiB of RAM",
             gpu_name.toStdString(), host.amd, host.integrated, host.vram_bytes >> 20,
             host.ram_bytes >> 20);
    return host;
}

void MainWindow::OfferRecommendedSettings() {
    // PHOENIXEMU_RECOMMENDED_DRYRUN=1: log what the recommended settings would change on this
    // PC and put everything back (to check the table without clicking through the dialogs).
    if (qEnvironmentVariableIsSet("PHOENIXEMU_RECOMMENDED_DRYRUN")) {
        static bool done = false;
        if (!std::exchange(done, true)) {
            QString text;
            const Settings::HostProfile host = RecommendedHost(text);
            const std::string backup = Settings::values.recommended_settings_backup.GetValue();
            Settings::values.recommended_settings_backup = std::string{};
            const auto changes = Settings::ApplyRecommendedSettings(Settings::values, host);
            for (const auto& change : changes) {
                LOG_INFO(Config, "Recommended (dry run): {} {} -> {}", change.setting->GetLabel(),
                         change.previous, change.current);
            }
            Settings::RestorePreviousSettings(Settings::values);
            Settings::values.recommended_settings_backup = backup;
            LOG_INFO(Config, "Recommended (dry run): {} settings would change", changes.size());
        }
        return;
    }
    if (emulation_running || boot_in_progress || close_pending) {
        return;
    }
    if (!Settings::values.perf_defaults_v2_migrated.GetValue()) {
        Settings::values.perf_defaults_v2_migrated = true;
        Settings::values.use_asynchronous_shaders = true;
        Settings::values.use_reactive_flushing = false;
        Settings::values.native_pipeline_wait_ms = 4;
        Settings::values.vsync_mode = Settings::VSyncMode::FifoRelaxed;
        Settings::values.gpu_accuracy = Settings::GpuAccuracy::Low;
        Settings::values.current_gpu_accuracy = Settings::GpuAccuracy::Low;
#ifdef _WIN32
        {
            QString host_text;
            const Settings::HostProfile host = RecommendedHost(host_text);
            if (Settings::RecommendedAmdFrameGen(host)) {
                Settings::values.frame_gen_type = Settings::FrameGenType::AmdFsr;
            } else if (host.amd && Settings::values.frame_gen_type.GetValue() ==
                                       Settings::FrameGenType::AmdFsr) {
                Settings::values.frame_gen_type = Settings::FrameGenType::Fsr3;
            }
        }
#endif
        Settings::UpdateGPUAccuracy();
        OnSaveConfig();
        LOG_INFO(Config, "Migrated existing config to anti-stutter performance defaults");
    }
    if (!Settings::values.shader_precache_restored.GetValue()) {
        Settings::values.shader_precache_restored = true;
        Settings::values.preload_shaders_on_boot = true;
        if (Settings::values.precache_shaders.GetValue() == Settings::PrecacheShaders::Off) {
            constexpr u64 GiB = u64{1} << 30;
            const bool low_ram = Common::GetMemInfo().TotalPhysicalMemory < 14 * GiB;
            Settings::values.precache_shaders =
                low_ram ? Settings::PrecacheShaders::Ask : Settings::PrecacheShaders::Always;
        }
        OnSaveConfig();
        LOG_INFO(Config, "Restored CheezyEmu shader precompilation and boot preload defaults");
    }
    if (!Settings::values.recommended_settings_prompt_shown.GetValue()) {
        OnApplyRecommendedSettings();
    }
    OfferSteamDeckTips();
}

void MainWindow::OnApplyRecommendedSettings() {
    if (emulation_running) {
        return;
    }
    QString host_text;
    const Settings::HostProfile host = RecommendedHost(host_text);
    const bool accepted = RecommendedSettingsDialog::Ask(this, host_text);
    if (emulation_running) {
        // A game started behind the question; ask again when none runs.
        return;
    }
    Settings::values.recommended_settings_prompt_shown = true;
    if (!accepted) {
        OnSaveConfig();
        return;
    }
    const auto changes = Settings::ApplyRecommendedSettings(Settings::values, host);
    LOG_INFO(Config, "Applied the recommended settings: {} changed", changes.size());
    Settings::UpdateGPUAccuracy();
    OnSaveConfig();
    UpdateStatusButtons();
    RecommendedSettingsDialog::ShowApplied(this, changes);
}

void MainWindow::OnRestorePreviousSettings() {
    if (emulation_running) {
        return;
    }
    const auto changes = Settings::RestorePreviousSettings(Settings::values);
    LOG_INFO(Config, "Restored the settings from before the recommended ones: {} changed",
             changes.size());
    Settings::UpdateGPUAccuracy();
    OnSaveConfig();
    UpdateStatusButtons();
    RecommendedSettingsDialog::ShowRestored(this, changes);
}

void MainWindow::OnDataDialog() {
    DataDialog dataDialog(this);
    dataDialog.exec();

    // refresh stuff in case it was cleared
    OnGameListRefresh();
}

void MainWindow::OnSaveSyncDialog() {
    SaveSyncDialog dialog(this);
    dialog.exec();
}

void MainWindow::OnShaderRecipeDialog() {
    ShaderRecipeDialog dialog(this);
    connect(&dialog, &ShaderRecipeDialog::PrecompileRequested, this, [this](u64 target_id) {
        const std::string path = game_list->GamePathForProgramId(target_id);
        if (!path.empty()) {
            OnGameListPrepareShaderWarm(target_id, path);
        } else {
            QMessageBox::information(this, tr("Precache Shaders"),
                                     tr("Could not locate this game in the current game list."));
        }
    });
    dialog.exec();
}

void MainWindow::OnAlbumDialog() {
    AlbumDialog dialog(this, game_list);
    dialog.exec();
}

void MainWindow::OnModManagerDialog(u64 program_id) {
    if (program_id == 0 && QtCommon::system && emulation_running) {
        program_id = QtCommon::system->GetApplicationProcessProgramID();
    }
    ModManagerDialog dialog(this, program_id);
    dialog.exec();
}

void MainWindow::OnQuickSleepResume() {
    if (!emulation_running) {
        return;
    }

    if (!is_quick_sleeping) {
        is_quick_sleeping = true;
        pre_sleep_volume = Settings::values.volume.GetValue();
        Settings::values.volume.SetValue(0);
        QtCommon::emu_thread->SetRunning(false);
        play_time_manager->Stop();
        AllowOSSleep();
        Common::FeralGamemode::Stop();
        statusBar()->showMessage(tr("[QUICK SLEEP] Emulation suspended • Press F9, Pause, or Guide to resume"), 0);
        setWindowTitle(tr("PhoenixEmu [QUICK SLEEP / SUSPENDED]"));
    } else {
        is_quick_sleeping = false;
        Settings::values.volume.SetValue(pre_sleep_volume);
        PreventOSSleep();
        QtCommon::emu_thread->SetRunning(true);
        play_time_manager->Start();
        Common::FeralGamemode::Start();
        MenuSounds::Click();
        statusBar()->showMessage(tr("Resumed from Quick Sleep"), 3000);
        UpdateWindowTitle();
    }
    UpdateMenuState();
}

void MainWindow::OnManualCheckForUpdates() {
#ifdef ENABLE_UPDATE_CHECKER
    statusBar()->showMessage(tr("Checking for updates from GitHub..."), 5000);
    auto* watcher = new QFutureWatcher<UpdateChecker::CheckResult>(this);
    connect(watcher, &QFutureWatcher<UpdateChecker::CheckResult>::finished, this, [this, watcher] {
        const auto result = watcher->result();
        watcher->deleteLater();
        if (result.failure == UpdateChecker::Failure::RateLimited) {
            QMessageBox::warning(this, tr("PhoenixEmu Update"),
                                 tr("GitHub rate limit reached. Please try again later."));
            return;
        }
        if (result.failure == UpdateChecker::Failure::Http ||
            result.failure == UpdateChecker::Failure::Network) {
            QMessageBox::warning(this, tr("PhoenixEmu Update"),
                                 tr("Could not connect to GitHub to check for updates.\nPlease check your connection."));
            return;
        }
        if (!result.update) {
            QMessageBox::information(this, tr("PhoenixEmu Update"),
                                     tr("You are using the latest version of PhoenixEmu!"));
            return;
        }
        UpdateDialog dialog(*result.update, this);
        dialog.exec();
    });
    watcher->setFuture(QtConcurrent::run([]() { return UpdateChecker::Check(); }));
#else
    QMessageBox::information(this, tr("PhoenixEmu Update"),
                             tr("Update checker is disabled in this build."));
#endif
}

void MainWindow::OnToggleFilterBar() {
    // The home Library has its search at the top: the hotkey goes there.
    if (game_list->FocusLibrarySearch()) {
        const QSignalBlocker blocker{ui->action_Show_Filter_Bar};
        ui->action_Show_Filter_Bar->setChecked(UISettings::values.show_filter_bar.GetValue());
        return;
    }
    game_list->SetFilterVisible(ui->action_Show_Filter_Bar->isChecked());
    if (ui->action_Show_Filter_Bar->isChecked())
        game_list->SetFilterFocus();
    else
        game_list->ClearFilter();
}

void MainWindow::OnToggleStatusBar() {
    statusBar()->setVisible(ui->action_Show_Status_Bar->isChecked());
}

void MainWindow::OnTogglePerfOverlay() {
    if (perf_overlay)
        perf_overlay->setVisible(ui->action_Show_Performance_Overlay->isChecked());
}

void MainWindow::OnToggleQuickMenu() {
    if (!emulation_running) {
        return;
    }
    if (!quick_menu_overlay) {
        quick_menu_overlay = new QuickMenuOverlay(this);
    }
    quick_menu_overlay->Toggle();
}

#ifdef HAS_RESHADE
void MainWindow::OnPostProcessingShaders() {
    if (post_processing_dialog == nullptr) {
        post_processing_dialog = new ConfigurePostProcessing(this);
        connect(post_processing_dialog, &QDialog::finished, post_processing_dialog, [this]() {
            post_processing_dialog->deleteLater();
            post_processing_dialog = nullptr;
            UpdatePostShaderText();
        });
    }

    post_processing_dialog->show();
    post_processing_dialog->raise();
    post_processing_dialog->activateWindow();
}
#endif

void MainWindow::OnGameListRefresh() {
    // Resets metadata cache and reloads
    QtCommon::Game::ResetMetadata(false);
    game_list->RefreshGameDirectory();
    game_list->RefreshExternalContent();
    SetFirmwareVersion();
}

#ifdef LICHII_NX_TOOLS
void MainWindow::OnGameListEditNxMetadata(const std::string& game_path) {
    const auto can_edit = [this] {
        if (boot_in_progress || close_pending || nx_metadata_write_in_progress) {
            return false;
        }
        if (emulation_running || QtCommon::system->IsPoweredOn()) {
            QMessageBox::information(this, tr("NX Archive"),
                                     tr("Stop emulation before editing NX metadata."));
            return false;
        }
        return true;
    };
    if (!can_edit()) {
        return;
    }
    nx_tools->EditNxMetadata(game_path, [this, &can_edit] {
        if (!can_edit()) {
            return false;
        }
        nx_metadata_write_in_progress = true;
        game_list->SetScanEnabled(false);
        // The manual provider keeps NX sessions alive through registered updates and DLC.
        QtCommon::provider->ClearAllEntries();
        return true;
    });
}

void MainWindow::OnGameListNxTool(const std::string& game_path,
                                  void (NxTools::*tool)(const std::string&)) {
    // An archive edited in place must not be read by a running game.
    if (emulation_running && tool != &NxTools::ConvertToNx &&
        current_game_path == QString::fromStdString(game_path)) {
        QMessageBox::information(this, tr("NX Archive"),
                                 tr("Stop the game before changing its NX archive."));
        return;
    }
    (nx_tools->*tool)(game_path);
}
#endif

void MainWindow::OnGameListConvertToNup(const std::string& game_path) {
    if (nup_running)
        return;

    const auto root = FileSys::Nup::DumpRootFromMain(
        std::filesystem::path{Common::FS::ToU8String(game_path)});
    if (!root)
        return;
    const QString convert_title = tr("Convert to NUP");
    const auto archive = FileSys::Nup::DefaultArchivePath(*root);
    if (std::filesystem::exists(archive)) {
        QMessageBox::information(this, convert_title,
                                 tr("The target archive already exists:\n%1")
                                     .arg(QString::fromStdString(Common::FS::PathToUTF8String(archive))));
        return;
    }

    const bool resume = FileSys::Nup::HasResumableJournal(archive);
    bool delete_sources = resume;
    FileSys::Nup::Metadata metadata;
    QString progress_title;
    QPixmap progress_icon;
    if (resume) {
        if (QMessageBox::question(this, tr("Resume Conversion"),
                                  tr("Resume the interrupted conversion?"),
                                  QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes)
            return;
    } else {
        u64 needed{};
        {
            std::error_code ec;
            for (std::filesystem::recursive_directory_iterator it(*root, ec), end;
                 !ec && it != end; it.increment(ec)) {
                if (it->is_regular_file(ec))
                    needed += it->file_size(ec);
            }
        }
        std::error_code space_error;
        const auto space = std::filesystem::space(archive.parent_path(), space_error);
        NupMetadataDialog dialog(*root, archive, needed, space_error ? 0 : space.available, this);
        if (dialog.exec() != QDialog::Accepted)
            return;
        delete_sources = dialog.DeleteSources();
        metadata = dialog.Metadata();
        progress_title = dialog.DisplayName();
        progress_icon = dialog.CurrentIcon();
    }

    nup_running = true;
    nup_source_path = game_path;
    game_list->SetNupConversionRunning(true);
    nup_cancel = std::make_shared<std::atomic_bool>(false);
    nup_progress = new NupProgressDialog(tr("Converting to NUP"), progress_title, progress_icon, this);
    connect(nup_progress, &NupProgressDialog::CancelRequested, this,
            [this, cancel = nup_cancel] {
                cancel->store(true);
                if (nup_progress)
                    nup_progress->SetCancelling();
            });
    nup_progress->show();

    const auto cancel = nup_cancel;
    auto last_update = std::make_shared<std::chrono::steady_clock::time_point>();
    nup_watcher.setFuture(QtConcurrent::run([this, root = *root, archive, delete_sources, metadata,
                                                  cancel, last_update] {
        std::string error;
        const auto on_progress = [this, last_update](
                                     const FileSys::Nup::PackProgress& progress) {
                const auto now = std::chrono::steady_clock::now();
                if (now - *last_update < std::chrono::milliseconds(200))
                    return;
                *last_update = now;
                QMetaObject::invokeMethod(
                    this,
                    [this, progress] {
                        if (!nup_progress)
                            return;
                        nup_progress->SetProgress(progress);
                    },
                    Qt::QueuedConnection);
        };
        const auto result = FileSys::Nup::PackDump(
            root, archive, {.delete_sources = delete_sources, .metadata = metadata}, on_progress,
            cancel.get(), &error);
        QMetaObject::invokeMethod(
            this,
            [this, result, delete_sources, error] {
                nup_running = false;
                nup_source_path.clear();
                game_list->SetNupConversionRunning(false);
                if (nup_progress) {
                    nup_progress->Finish();
                    nup_progress->deleteLater();
                    nup_progress = nullptr;
                }
                nup_cancel.reset();
                switch (result) {
                case FileSys::Nup::PackResult::Success:
                    QMessageBox::information(
                        this, tr("Conversion Complete"),
                        delete_sources ? tr("The NUP was created and the loose folder was "
                                            "removed.")
                                       : tr("The NUP was created. You can delete the loose "
                                            "folder if you no longer need it."));
                    OnGameListRefresh();
                    break;
                case FileSys::Nup::PackResult::Cancelled:
                    if (delete_sources)
                        QMessageBox::information(this, tr("Conversion Cancelled"),
                                                 tr("The conversion can be resumed by choosing "
                                                    "Convert to NUP again."));
                    break;
                case FileSys::Nup::PackResult::InvalidSource:
                case FileSys::Nup::PackResult::IoError:
                    QMessageBox::critical(this, tr("Conversion Failed"),
                                          QString::fromStdString(error));
                    break;
                }
            },
            Qt::QueuedConnection);
        return result;
    }));
}

namespace {
/// The game's title as its loader reports it, else the file name without extension.
QString GameTitleName(const std::string& game_path) {
    if (const auto loader = Loader::GetLoader(
            *QtCommon::system, QtCommon::vfs->OpenFile(game_path, FileSys::OpenMode::Read))) {
        std::string title;
        if (loader->ReadTitle(title) == Loader::ResultStatus::Success) {
            return QString::fromStdString(title);
        }
    }
    return QFileInfo(QString::fromStdString(game_path)).completeBaseName();
}
} // namespace

/// Opens the shader precache dialog for the game and starts the build, or brings a running one to
/// the front. Refused while a game runs or while this game is being converted.
void MainWindow::OnGameListPrepareShaderWarm(u64 program_id, const std::string& game_path) {
    if (shader_warm_dialog) {
        if (shader_warm_dialog->IsRunning()) {
            shader_warm_dialog->raise();
            shader_warm_dialog->activateWindow();
            return;
        }
        shader_warm_dialog->close();
    }
    if (QtCommon::emu_thread != nullptr) {
        QMessageBox::information(this, tr("Precache Shaders"),
                                 tr("Close the running game first."));
        return;
    }
    if (nup_running && game_path == nup_source_path) {
        QMessageBox::information(this, tr("Precache Shaders"),
                                 tr("This game is being converted. Try again when it is done."));
        return;
    }

    const auto path = std::filesystem::path{std::u8string{game_path.begin(), game_path.end()}};
    shader_warm_dialog =
        new ShaderWarmDialog(*QtCommon::system, path, program_id, GameTitleName(game_path), this);
    connect(shader_warm_dialog, &QDialog::finished, shader_warm_dialog, &QObject::deleteLater);
    shader_warm_dialog->show();
    shader_warm_dialog->Start();
}

/// With precache_shaders on: a title precached before is precached again only when the driver or
/// its precache file changed (the renderer checks). For one never precached, Ask asks whether to
/// precache before the game starts, and a title without a precache file gets one built from its
/// game files first. A stopped or failed build starts the game without precaching.
void MainWindow::PrepareShaderPrecache(u64 title_id, const std::filesystem::path& game_path) {
    namespace ShaderWarm = VideoCommon::ShaderWarm;
    ShaderWarm::RequestWarmBeforeStart(false);
    const auto mode = Settings::values.precache_shaders.GetValue();
    // The precache runs where the disk shader cache is enabled.
    if (title_id == 0 || mode == Settings::PrecacheShaders::Off ||
        !Settings::values.use_disk_shader_cache.GetValue()) {
        return;
    }
    const auto shader_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::ShaderDir) /
                            fmt::format("{:016x}", title_id);
    const bool has_recipe =
        VideoCommon::Nx2Precompile::FindRecipe(title_id, shader_dir,
                                               VideoCommon::VulkanPipelineCacheVersion)
            .has_value();
    if (!ShaderWarm::WarmPending(title_id)) {
        // Precached before: the renderer runs it again only when the driver or the file changed.
        ShaderWarm::RequestWarmBeforeStart(true);
        return;
    }
    if (mode == Settings::PrecacheShaders::Ask) {
        QMessageBox box(QMessageBox::Question, tr("Precache Shaders"),
                        tr("The shaders of this game are not precached yet. Precache them now?\n\n"
                           "The game starts when they are done. The first time, the game files "
                           "are read and their shaders are built on every CPU thread, with the "
                           "shaders earlier play sessions saved, which takes a few minutes. Later "
                           "launches only build what is new, until the GPU driver changes. The "
                           "loading screen has a Skip button.\n\n"
                           "You can change this in Configure, Graphics, Advanced."),
                        QMessageBox::NoButton, this);
        QPushButton* const precache = box.addButton(tr("Precache now"), QMessageBox::AcceptRole);
        box.addButton(tr("Start without"), QMessageBox::RejectRole);
        box.setDefaultButton(precache);
        box.exec();
        const bool now = box.clickedButton() == precache;
        LOG_INFO(Frontend, "Shader precache before the game starts: {}", now ? "yes" : "no");
        if (!now) {
            return;
        }
    }
    std::error_code ec;
    if (!std::filesystem::exists(ShaderWarm::ComputeWarmPath(title_id), ec)) {
        ShaderWarmDialog dialog(*QtCommon::system, game_path, title_id,
                                GameTitleName(Common::FS::PathToUTF8String(game_path)), this);
        connect(&dialog, &ShaderWarmDialog::BuildFinished, &dialog, [&dialog](bool ok) {
            if (ok) {
                dialog.accept();
            }
        });
        dialog.Start();
        const int res = dialog.exec();
        if (!std::filesystem::exists(ShaderWarm::ComputeWarmPath(title_id), ec) &&
            (res == QDialog::Rejected || !has_recipe)) {
            return;
        }
    }
    ShaderWarm::RequestWarmBeforeStart(true);
}

/// Deletes the game's precache files after a confirmation, showing the error when it fails.
void MainWindow::OnGameListDeleteShaderWarm(u64 program_id) {
    if (shader_warm_dialog && shader_warm_dialog->IsRunning() &&
        shader_warm_dialog->TitleId() == program_id) {
        // The builder writes this title's files: deleting them under it would lose the result or
        // fail it. Other titles' files are in their own folders.
        QMessageBox::information(this, tr("Delete Shader Precache"),
                                 tr("Shaders are being precached. Try again when it is done."));
        shader_warm_dialog->raise();
        shader_warm_dialog->activateWindow();
        return;
    }
    if (QMessageBox::question(this, tr("Delete Shader Precache"),
                              tr("Delete the shader precache files of this game? They are built "
                                 "again the next time the game is precached."),
                              QMessageBox::Yes | QMessageBox::No) != QMessageBox::Yes) {
        return;
    }
    std::string error;
    if (!DeleteShaderWarmFiles(program_id, error)) {
        QMessageBox::critical(this, tr("Delete Shader Precache"),
                              tr("The files could not be deleted: %1")
                                  .arg(QString::fromStdString(error)));
    }
}

void MainWindow::OnGameListExtractNup(const std::string& game_path) {
    if (nup_running) {
        return;
    }
    const auto to_path = [](const std::string& utf8) {
        return std::filesystem::path{std::u8string{utf8.begin(), utf8.end()}};
    };
    const auto archive = to_path(game_path);
    const auto out_dir = QFileDialog::getSaveFileName(
        this, tr("Extract NUP"),
        QString::fromStdString(Common::FS::PathToUTF8String(
            FileSys::Nup::DefaultExtractPath(archive))));
    if (out_dir.isEmpty()) {
        return;
    }
    const auto out_path = to_path(out_dir.toStdString());
    if (std::filesystem::exists(out_path)) {
        QMessageBox::information(this, tr("Extract NUP"),
                                 tr("The target directory already exists:\n%1").arg(out_dir));
        return;
    }
    const auto probed = FileSys::Nup::ProbeNupMetadata(archive);
    const QString progress_title =
        QString::fromStdString(probed.title_name).trimmed().isEmpty()
            ? tr("Extracting NUP")
            : QString::fromStdString(probed.title_name);
    QPixmap progress_icon;
    if (!probed.icon.empty()) {
        progress_icon.loadFromData(probed.icon.data(),
                                   static_cast<uint>(probed.icon.size()));
    }

    nup_running = true;
    nup_source_path = game_path;
    game_list->SetNupConversionRunning(true);
    nup_cancel = std::make_shared<std::atomic_bool>(false);
    nup_progress = new NupProgressDialog(tr("Extracting NUP"), progress_title, progress_icon, this);
    connect(nup_progress, &NupProgressDialog::CancelRequested, this,
            [this, cancel = nup_cancel] {
                cancel->store(true);
                if (nup_progress) {
                    nup_progress->SetCancelling();
                }
            });
    nup_progress->show();

    const auto cancel = nup_cancel;
    auto last_update = std::make_shared<std::chrono::steady_clock::time_point>();
    nup_watcher.setFuture(QtConcurrent::run([this, archive, out_path, cancel, last_update] {
        std::string error;
        const auto on_progress = [this,
                                  last_update](const FileSys::Nup::PackProgress& progress) {
            const auto now = std::chrono::steady_clock::now();
            if (now - *last_update < std::chrono::milliseconds(200)) {
                return;
            }
            *last_update = now;
            QMetaObject::invokeMethod(
                this,
                [this, progress] {
                    if (!nup_progress) {
                        return;
                    }
                    nup_progress->SetProgress(progress);
                },
                Qt::QueuedConnection);
        };
        const auto result =
            FileSys::Nup::ExtractNup(archive, out_path, on_progress, cancel.get(), &error);
        QMetaObject::invokeMethod(
            this,
            [this, result, error, out_path] {
                nup_running = false;
                nup_source_path.clear();
                game_list->SetNupConversionRunning(false);
                if (nup_progress) {
                    nup_progress->Finish();
                    nup_progress->deleteLater();
                    nup_progress = nullptr;
                }
                nup_cancel.reset();
                switch (result) {
                case FileSys::Nup::ExtractResult::Success:
                    QMessageBox::information(
                        this, tr("Extraction Complete"),
                        tr("The NUP was extracted. You can delete the NUP file if you no longer "
                           "need it."));
                    // Only a new loose dump can appear, so one rescan is enough. The full refresh
                    // also rescans external content and the firmware on the UI thread.
                    game_list->RefreshGameDirectory();
                    break;
                case FileSys::Nup::ExtractResult::Cancelled:
                    break;
                case FileSys::Nup::ExtractResult::InvalidSource:
                case FileSys::Nup::ExtractResult::IoError:
                    QMessageBox::critical(this, tr("Extraction Failed"),
                                          QString::fromStdString(error));
                    break;
                }
            },
            Qt::QueuedConnection);
        return FileSys::Nup::PackResult::Success;
    }));
}

// Eglantine's audio extractor (music_extract, #911 and #918).
void MainWindow::OnGameListExtractMusic(const std::string& game_path) {
    if (nup_running) {
        return;
    }
    FileSys::Music::SourceInfo info;
    if (!FileSys::Music::ScanMusic(game_path, info)) {
        QMessageBox::warning(this, tr("Audio Explorer"),
                             tr("No music could be found in this game. Only NUP archives and "
                                "loose folder dumps are supported."));
        return;
    }
    if (info.stream_count == 0) {
        QMessageBox::information(this, tr("Audio Explorer"),
                                 tr("No music streams were found in this game."));
        return;
    }

    MusicExtractDialog dialog(info, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    FileSys::Music::Options options;
    options.out_dir = dialog.OutDir();
    options.layout = dialog.Layout();
    options.encoding = dialog.Encoding();
    options.kinds = dialog.Kinds();
    options.cover_override = dialog.CoverOverride();
    if (options.out_dir.empty()) {
        return;
    }

    const QString progress_title = QString::fromStdString(info.game_title).trimmed().isEmpty()
                                       ? tr("Extracting Music")
                                       : QString::fromStdString(info.game_title);
    nup_running = true;
    nup_source_path = game_path;
    game_list->SetNupConversionRunning(true);
    nup_cancel = std::make_shared<std::atomic_bool>(false);
    nup_progress = new NupProgressDialog(tr("Extracting Music"), progress_title, {}, this);
    connect(nup_progress, &NupProgressDialog::CancelRequested, this, [this, cancel = nup_cancel] {
        cancel->store(true);
        if (nup_progress) {
            nup_progress->SetCancelling();
        }
    });
    nup_progress->show();

    const auto cancel = nup_cancel;
    auto last_update = std::make_shared<std::chrono::steady_clock::time_point>();
    nup_watcher.setFuture(QtConcurrent::run([this, game_path, options, cancel, last_update] {
        std::string error;
        FileSys::Music::Summary summary;
        const auto on_progress = [this, last_update](const FileSys::Music::Progress& progress) {
            const auto now = std::chrono::steady_clock::now();
            if (now - *last_update < std::chrono::milliseconds(200)) {
                return;
            }
            *last_update = now;
            QMetaObject::invokeMethod(
                this,
                [this, progress] {
                    if (!nup_progress) {
                        return;
                    }
                    nup_progress->SetProgress(
                        FileSys::Nup::PackProgress{progress.bytes_done, progress.bytes_total,
                                                   progress.files_done, progress.files_total});
                },
                Qt::QueuedConnection);
        };
        const auto result = FileSys::Music::ExtractMusic(game_path, options, on_progress,
                                                         cancel.get(), &summary, &error);
        QMetaObject::invokeMethod(
            this,
            [this, result, summary, error, out_dir = options.out_dir] {
                nup_running = false;
                nup_source_path.clear();
                game_list->SetNupConversionRunning(false);
                if (nup_progress) {
                    nup_progress->Finish();
                    nup_progress->deleteLater();
                    nup_progress = nullptr;
                }
                nup_cancel.reset();
                switch (result) {
                case FileSys::Music::Result::Success: {
                    QString text =
                        tr("%1 track(s) extracted to:\n%2")
                            .arg(summary.files_ok)
                            .arg(QString::fromStdString(Common::FS::PathToUTF8String(out_dir)));
                    if (summary.duplicates > 0) {
                        text += tr("\n%1 duplicate track(s) were flagged in manifest.csv.")
                                    .arg(summary.duplicates);
                    }
                    if (summary.files_failed > 0) {
                        text += tr("\n%1 stream(s) could not be decoded - see manifest.csv.")
                                    .arg(summary.files_failed);
                    }
                    QMessageBox::information(this, tr("Extraction Complete"), text);
                    break;
                }
                case FileSys::Music::Result::Cancelled:
                    break;
                case FileSys::Music::Result::InvalidSource:
                case FileSys::Music::Result::NoMusic:
                case FileSys::Music::Result::IoError:
                    QMessageBox::critical(this, tr("Extraction Failed"),
                                          QString::fromStdString(error));
                    break;
                }
            },
            Qt::QueuedConnection);
        return FileSys::Nup::PackResult::Success;
    }));
}

void MainWindow::OnGameListEditNupMetadata(const std::string& game_path) {
    if (nup_running) {
        return;
    }
    const auto to_path = [](const std::string& utf8) {
        return std::filesystem::path{std::u8string{utf8.begin(), utf8.end()}};
    };
    const auto archive = to_path(game_path);
    NupEditDialog dialog(archive, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const auto edit = dialog.Edit();
    if (!edit.title_name && !edit.icon && !edit.display_version && !edit.publisher &&
        !edit.localized_titles) {
        return;
    }
    const QString progress_title = dialog.DisplayName();
    const QPixmap progress_icon = dialog.CurrentIcon();

    nup_running = true;
    nup_source_path = game_path;
    game_list->SetNupConversionRunning(true);
    nup_cancel = std::make_shared<std::atomic_bool>(false);
    nup_progress = new NupProgressDialog(tr("Editing NUP Metadata"), progress_title, progress_icon,
                                         this);
    connect(nup_progress, &NupProgressDialog::CancelRequested, this,
            [this, cancel = nup_cancel] {
                cancel->store(true);
                if (nup_progress) {
                    nup_progress->SetCancelling();
                }
            });
    nup_progress->show();

    const auto cancel = nup_cancel;
    auto last_update = std::make_shared<std::chrono::steady_clock::time_point>();
    nup_watcher.setFuture(QtConcurrent::run([this, archive, edit, cancel, last_update] {
        std::string error;
        const auto on_progress = [this,
                                  last_update](const FileSys::Nup::PackProgress& progress) {
            const auto now = std::chrono::steady_clock::now();
            if (now - *last_update < std::chrono::milliseconds(200)) {
                return;
            }
            *last_update = now;
            QMetaObject::invokeMethod(
                this,
                [this, progress] {
                    if (!nup_progress) {
                        return;
                    }
                    nup_progress->SetProgress(progress);
                },
                Qt::QueuedConnection);
        };
        const auto result =
            FileSys::Nup::EditNupMetadata(archive, edit, &error, cancel.get(), on_progress);
        QMetaObject::invokeMethod(
            this,
            [this, result, error] {
                nup_running = false;
                nup_source_path.clear();
                game_list->SetNupConversionRunning(false);
                if (nup_progress) {
                    nup_progress->Finish();
                    nup_progress->deleteLater();
                    nup_progress = nullptr;
                }
                nup_cancel.reset();
                switch (result) {
                case FileSys::Nup::EditResult::Success:
                    QMessageBox::information(this, tr("Edit Complete"),
                                             tr("The NUP metadata was updated."));
                    // The cached name and icon are keyed by title, so they must go; the rest is
                    // one rescan instead of the full refresh.
                    QtCommon::Game::ResetMetadata(false);
                    game_list->RefreshGameDirectory();
                    break;
                case FileSys::Nup::EditResult::NoChange:
                case FileSys::Nup::EditResult::Cancelled:
                    break;
                case FileSys::Nup::EditResult::InvalidSource:
                case FileSys::Nup::EditResult::IoError:
                    QMessageBox::critical(this, tr("Edit Failed"),
                                          QString::fromStdString(error));
                    break;
                }
            },
            Qt::QueuedConnection);
        return FileSys::Nup::PackResult::Success;
    }));
}

void MainWindow::LaunchHomeMenu() {
    if (Settings::values.home_menu_applet_mode.GetValue() != Settings::AppletMode::HLE) {
        LaunchFirmwareApplet(u64(Service::AM::AppletProgramId::QLaunch), std::nullopt);
        return;
    }
    LaunchCustomHomeMenu();
}

void MainWindow::LaunchSwitch2HomeMenu() {
    LaunchCustomHomeMenu();
}

void MainWindow::LaunchCustomHomeMenu() {
    if (emulation_running) {
        return;
    }

    auto* const model = static_cast<GameListModel*>(game_list->GetModel());
    QtHomeMenuDialog dialog(*QtCommon::system, model, this);

    QString pending_launch_path;
    connect(&dialog, &QtHomeMenuDialog::LaunchGameRequested, this,
            [&pending_launch_path](const QString& file_path, u64) {
                pending_launch_path = file_path;
            });
    connect(&dialog, &QtHomeMenuDialog::ToggleFavoriteRequested, this, [model](u64 program_id) {
        if (model != nullptr) {
            model->ToggleFavorite(program_id);
        }
    });
    connect(&dialog, &QtHomeMenuDialog::OpenFolderRequested, this,
            &MainWindow::OnGameListOpenFolder);
    connect(&dialog, &QtHomeMenuDialog::ConfigureGameRequested, this,
            &MainWindow::OnGameListOpenPerGameProperties);
    connect(&dialog, &QtHomeMenuDialog::ConfigureEmulatorRequested, this,
            &MainWindow::OnConfigure);

    dialog.exec();
    OnSaveConfig();

    if (!pending_launch_path.isEmpty() && ConfirmChangeGame()) {
        BootGame(pending_launch_path, ApplicationAppletParameters());
    }
}

void MainWindow::LaunchFirmwareApplet(u64 raw_program_id,
                                      std::optional<Service::NFP::CabinetMode> cabinet_mode) {
    auto const program_id = Service::AM::AppletProgramId(raw_program_id);
    if (program_id == Service::AM::AppletProgramId::QLaunch) {
        switch (FirmwareManager::FindHomeMenu(*QtCommon::system.get())) {
        case FirmwareManager::HomeMenu::Switch2:
        case FirmwareManager::HomeMenu::Switch1:
            break;
        case FirmwareManager::HomeMenu::Switch2Format:
            QMessageBox::warning(
                this, tr("Switch 2 firmware not supported yet"),
                tr("The installed firmware uses the Switch 2 format (NHR0). PhoenixEmu cannot read "
                   "it yet, with or without decryption keys, so the Switch 2 Home Menu cannot "
                   "start. The Switch 1 Home Menu runs with Switch 1 firmware: install its "
                   "prod.keys with Tools > Install Decryption Keys, then the firmware with "
                   "Tools > Install Firmware."));
            return;
        case FirmwareManager::HomeMenu::Unreadable:
            QMessageBox::warning(
                this, tr("Firmware cannot be read"),
                tr("PhoenixEmu cannot read a Home Menu from the installed firmware files. Either "
                   "the decryption keys are missing or do not match the firmware, or the firmware "
                   "is incomplete. Install the prod.keys from the console the firmware came from "
                   "with Tools > Install Decryption Keys, then install the firmware again with "
                   "Tools > Install Firmware."));
            return;
        case FirmwareManager::HomeMenu::Missing:
            QMessageBox::warning(
                this, tr("No firmware available"),
                tr("No firmware is installed. Switch 2 firmware (NHR0) is not supported yet, with "
                   "or without keys. The Switch 1 Home Menu runs with Switch 1 firmware: install "
                   "its prod.keys with Tools > Install Decryption Keys, then the firmware with "
                   "Tools > Install Firmware."));
            return;
        }
    }
    auto result = FirmwareManager::VerifyFirmware(*QtCommon::system.get());
    using namespace QtCommon::StringLookup;
    switch (result) {
    case FirmwareManager::ErrorFirmwareMissing:
        QMessageBox::warning(this, tr("No firmware available"),
                             Lookup(FwCheckErrorFirmwareMissing));
        return;
    case FirmwareManager::ErrorFirmwareCorrupted:
        QMessageBox::warning(this, tr("Firmware Corrupted"), Lookup(FwCheckErrorFirmwareCorrupted));
        return;
    default:
        break;
    }
    auto bis_system = QtCommon::system->GetFileSystemController().GetSystemNANDContents();
    if (auto applet_nca =
            bis_system->GetEntry(u64(program_id), FileSys::ContentRecordType::Program);
        applet_nca) {
        if (auto const applet_id = AppletIdOf(program_id);
            applet_id != Service::AM::AppletId::None) {
            QtCommon::system->GetFrontendAppletHolder().SetCurrentAppletId(applet_id);
            if (cabinet_mode)
                QtCommon::system->GetFrontendAppletHolder().SetCabinetMode(*cabinet_mode);
            // ?
            auto const filename = QString::fromStdString((applet_nca->GetFullPath()));
            UISettings::values.roms_path = QFileInfo(filename).path().toStdString();
            BootGame(filename, LibraryAppletParameters(u64(program_id), applet_id));
        } else {
            QMessageBox::warning(this, tr("Unknown applet"),
                                 tr("Applet doesn't map to a known value."));
        }
    } else {
        QMessageBox::warning(this, tr("Record not found"),
                             tr("Applet not found. Please reinstall firmware."));
    }
}

void MainWindow::OnCreateHomeMenuDesktopShortcut() {
    QtCommon::Game::CreateHomeMenuShortcut(QtCommon::Game::ShortcutTarget::Desktop);
}

void MainWindow::OnCreateHomeMenuApplicationMenuShortcut() {
    QtCommon::Game::CreateHomeMenuShortcut(QtCommon::Game::ShortcutTarget::Applications);
}

void MainWindow::OnCaptureGlitch() {
    if (QtCommon::emu_thread == nullptr || !QtCommon::emu_thread->IsRunning()) {
        statusBar()->showMessage(tr("Capture Glitch works while a game is running."), 6000);
        return;
    }
    const QString when =
        QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_hh-mm-ss"));
    const std::filesystem::path folder = Common::FS::GetEdenPath(Common::FS::EdenPath::LogDir) /
                                         "glitch" / when.toStdString();
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    if (ec) {
        statusBar()->showMessage(tr("Could not make the glitch folder."), 6000);
        return;
    }
    // A full dump of the next frame (every draw's targets), and with AMD frame generation what
    // it was given and what it made. Ids far above the debug server's own.
    static u64 next_id = u64{1} << 40;
    VideoCore::Nx2Debug::RequestCapture(
        {.id = next_id++, .directory = folder / "frame", .sampled = false, .buffers = false});
    VideoCore::Nx2Debug::RequestFrameGenCapture(folder / "framegen");
    render_window->CaptureScreenshot(
        QString::fromStdString(Common::FS::PathToUTF8String(folder / "screen.png")));
    // What was set and shown at the time.
    {
        std::ofstream info{folder / "info.txt"};
        info << "PhoenixEmu " << Common::g_build_fullname << '\n'
             << "Title " << fmt::format("{:016X}", QtCommon::system->GetApplicationProcessProgramID())
             << '\n'
             << game_fps_label->text().toStdString() << " | "
             << emu_frametime_label->text().toStdString() << '\n'
             << "Upscaling: " << upscale_status_button->text().toStdString() << '\n'
             << "Frame generation: " << frame_gen_status_button->text().toStdString() << '\n'
             << "frame_gen=" << Settings::values.frame_gen.GetValue()
             << " frame_gen_type=" << static_cast<int>(Settings::values.frame_gen_type.GetValue())
             << " frame_pacing_mode="
             << static_cast<int>(Settings::values.frame_pacing_mode.GetValue())
             << " use_vsync=" << static_cast<int>(Settings::values.vsync_mode.GetValue())
             << " resolution_setup="
             << static_cast<int>(Settings::values.resolution_setup.GetValue())
             << " docked=" << Settings::IsDockedMode() << '\n';
    }
    LOG_INFO(Frontend, "Capture Glitch: {}", Common::FS::PathToUTF8String(folder));
    statusBar()->showMessage(
        tr("Glitch captured (takes a few seconds to finish writing): %1")
            .arg(QString::fromStdString(Common::FS::PathToUTF8String(folder))),
        12000);
}

void MainWindow::OnCaptureScreenshot() {
    if (QtCommon::emu_thread == nullptr || !QtCommon::emu_thread->IsRunning())
        return;

    const u64 title_id = QtCommon::system->GetApplicationProcessProgramID();
    const auto screenshot_path =
        QString::fromStdString(Common::FS::GetEdenPathString(Common::FS::EdenPath::ScreenshotsDir));
    const auto date =
        QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_hh-mm-ss-zzz"));
    QString filename = QStringLiteral("%1/%2_%3.png")
                           .arg(screenshot_path)
                           .arg(title_id, 16, 16, QLatin1Char{'0'})
                           .arg(date);

#ifdef _WIN32
    if (UISettings::values.enable_screenshot_save_as) {
        OnPauseGame();
        filename = QFileDialog::getSaveFileName(this, tr("Capture Screenshot"), filename,
                                                tr("PNG Image (*.png)"));
        OnStartGame();
        if (filename.isEmpty()) {
            return;
        }
    }
#endif
    auto* save = new QFutureWatcher<QString>(QtCommon::emu_thread.get());
    connect(save, &QFutureWatcher<QString>::finished, this, [this, save, filename] {
        save->deleteLater();
        if (save->isCanceled() || !emulation_running || shutdown_game_in_progress ||
            QtCommon::system->IsShuttingDown()) {
            return;
        }
        const QString error = save->result();
        QWidget* area = render_window->isVisible() ? render_window : centralWidget();
        if (error.isEmpty()) {
            LOG_INFO(Frontend, "Screenshot saved to \"{}\"", filename.toStdString());
            if (UISettings::values.screenshot_flash) {
                Screenshot::Flash(area);
            }
            if (UISettings::values.screenshot_sound) {
                Screenshot::PlayShutter();
            }
            statusBar()->showMessage(tr("Screenshot saved: %1").arg(filename), 6000);
        } else {
            LOG_ERROR(Frontend, "Failed to save screenshot to \"{}\": {}", filename.toStdString(),
                      error.toStdString());
            statusBar()->showMessage(tr("Screenshot failed: %1").arg(error), 10000);
        }
    });
    save->setFuture(render_window->CaptureScreenshot(filename));
}

void MainWindow::KeepNextendoSessionAlive() {
    if (!Common::Nextendo::OnlinePlayActive() || nextendo_session_watcher.isRunning()) {
        return;
    }
    // Only the profile a game plays with, or the one the next game boots with: a heartbeat for
    // every signed-in profile would spend the request budget.
    nextendo_session_watcher.setFuture(QtConcurrent::run(
        [client_id = Settings::values.nextendo_client_id.GetValue(),
         profile = Service::Account::Nextendo::CurrentProfile(*QtCommon::system)] {
            return Common::Nextendo::KeepSessionAlive(client_id, profile);
        }));
}

void MainWindow::UpdateNextendoSocial() {
    if (!Common::Nextendo::OnlinePlayActive() || nextendo_social_watcher.isRunning()) {
        return;
    }
    nextendo_social_watcher.setFuture(
        QtConcurrent::run([client_id = Settings::values.nextendo_client_id.GetValue(),
                           profile = Service::Account::Nextendo::CurrentProfile(*QtCommon::system),
                           program_id = QtCommon::system->GetApplicationProcessProgramID()] {
            void(Common::Nextendo::RefreshFriends(client_id, profile));
            void(Common::Nextendo::UpdatePresence(client_id, profile, program_id));
        }));
}

void MainWindow::SyncNextendoProfile(bool force) {
    nextendo_profile_force |= force;
    if (!Common::Nextendo::OnlinePlayActive() ||
        !Settings::values.nextendo_sync_profile.GetValue() || QtCommon::system->IsPoweredOn() ||
        nextendo_profile_watcher.isRunning()) {
        return;
    }
    const auto user = QtCommon::system->GetProfileManager().GetUser(
        static_cast<std::size_t>(Settings::values.current_user.GetValue()));
    if (!user) {
        return;
    }
    nextendo_profile_user = *user;
    nextendo_profile_watcher.setFuture(
        QtConcurrent::run([client_id = Settings::values.nextendo_client_id.GetValue(), user = *user,
                           force = std::exchange(nextendo_profile_force, false)] {
            return Common::Nextendo::PullProfile(client_id, user, force);
        }));
}

void MainWindow::CheckNextendoOnlineStatus() {
    if (!Common::Nextendo::OnlinePlayActive() || nextendo_status_watcher.isRunning()) {
        return;
    }
    nextendo_status_profile = Service::Account::Nextendo::CurrentProfile(*QtCommon::system);
    nextendo_status_watcher.setFuture(
        QtConcurrent::run([client_id = Settings::values.nextendo_client_id.GetValue(),
                           profile = nextendo_status_profile] {
            return Common::Nextendo::CheckOnlineStatus(client_id, profile);
        }));
}

void MainWindow::CheckNextendoGameVersion(u64 title_id, std::string version) {
    if (!Common::Nextendo::OnlinePlayActive()) {
        return;
    }
    nextendo_version_check.emplace(title_id, std::move(version));
    if (nextendo_catalog_watcher.isRunning()) {
        return;
    }
    nextendo_catalog_watcher.setFuture(
        QtConcurrent::run([client_id = Settings::values.nextendo_client_id.GetValue()] {
            return Common::Nextendo::LoadGameCatalog(client_id);
        }));
}

#ifdef ENABLE_UPDATE_CHECKER
void MainWindow::OnEmulatorUpdateAvailable() {
    const auto result = update_future.result();
    if (result.failure == UpdateChecker::Failure::RateLimited) {
        statusBar()->showMessage(
            tr("Could not check for updates: GitHub rate limit reached. PhoenixEmu will try again at "
               "the next start."),
            15000);
        return;
    }
    if (result.failure == UpdateChecker::Failure::Http) {
        statusBar()->showMessage(
            tr("Could not check for updates: GitHub answered with HTTP %1.").arg(result.status),
            15000);
        return;
    }
    if (!result.update) {
        return;
    }

    const auto& release = *result.update;
    const auto now = static_cast<unsigned long long>(QDateTime::currentSecsSinceEpoch());
    if (UISettings::values.skipped_update_tag.GetValue() == release.tag ||
        UISettings::values.update_remind_at.GetValue() > now) {
        return;
    }

    UpdateDialog dialog(release, this);
    switch (dialog.exec()) {
    case UpdateDialog::SkipVersion:
        UISettings::values.skipped_update_tag = release.tag;
        break;
    case QDialog::Rejected:
        UISettings::values.update_remind_at = now + 24 * 60 * 60;
        break;
    default:
        return;
    }
    OnSaveConfig();
}
#endif

void MainWindow::OnApplicationChanged(u64 program_id) {
    if (!emulation_running || program_id == 0)
        return;

    if (report_session && report_session->program_id != program_id) {
        report_session.reset();
        game_list->SetReportableProgramId(0);
    }
    UpdateBugReportGame(program_id);

    std::string title_name;
    std::string title_version;

    const FileSys::PatchManager pm(program_id, QtCommon::system->GetFileSystemController(),
                                   QtCommon::system->GetContentProvider());
    if (const auto metadata = pm.GetControlMetadata(); metadata.first != nullptr) {
        title_version = metadata.first->GetVersionString();
        title_name = metadata.first->GetApplicationName();
    }
    if (title_name.empty()) {
        title_name = fmt::format("{:016X}", program_id);
    }

    if (const auto* process = QtCommon::system->Kernel().ApplicationProcess(); process != nullptr) {
        const auto instruction_set_suffix = process->Is64Bit() ? tr("(64-bit)") : tr("(32-bit)");
        title_name =
            tr("%1 %2", "%1 is the title name. %2 indicates if the title is 64-bit or 32-bit")
                .arg(QString::fromStdString(title_name), instruction_set_suffix)
                .toStdString();
    }

    LOG_INFO(Frontend, "Now running: {:016X} | {} | {}", program_id, title_name, title_version);

    UpdateWindowTitle(title_name, title_version,
                      QtCommon::system->GPU().Renderer().GetDeviceVendor());
    CheckNextendoGameVersion(program_id, std::move(title_version));

    // Switch to record playtime for the running program
    if (play_time_manager)
        play_time_manager->SetProgramId(program_id);
}

void MainWindow::UpdateWindowTitle(std::string_view title_name, std::string_view title_version,
                                   std::string_view gpu_vendor) {
    if (title_name.empty()) {
        setWindowTitle(QStringLiteral("PhoenixEmu"));
    } else {
        const auto run_title = [title_name, title_version]() {
            if (title_version.empty()) {
                return fmt::format("PhoenixEmu | {}", title_name);
            }
            return fmt::format("PhoenixEmu | {} | {}", title_name, title_version);
        }();
        setWindowTitle(QString::fromStdString(run_title));
    }
}

std::string MainWindow::CreateTASFramesString(
    std::array<size_t, InputCommon::TasInput::PLAYER_NUMBER> frames) const {
    std::string string = "";
    size_t maxPlayerIndex = 0;
    for (size_t i = 0; i < frames.size(); i++) {
        if (frames[i] != 0) {
            if (maxPlayerIndex != 0)
                string += ", ";
            while (maxPlayerIndex++ != i)
                string += "0, ";
            string += std::to_string(frames[i]);
        }
    }
    return string;
}

QString MainWindow::GetTasStateDescription() const {
    auto [tas_status, current_tas_frame, total_tas_frames] = input_subsystem->GetTas()->GetStatus();
    std::string tas_frames_string = CreateTASFramesString(total_tas_frames);
    switch (tas_status) {
    case InputCommon::TasInput::TasState::Running:
        return tr("TAS state: Running %1/%2")
            .arg(current_tas_frame)
            .arg(QString::fromStdString(tas_frames_string));
    case InputCommon::TasInput::TasState::Recording:
        return tr("TAS state: Recording %1").arg(total_tas_frames[0]);
    case InputCommon::TasInput::TasState::Stopped:
        return tr("TAS state: Idle %1/%2")
            .arg(current_tas_frame)
            .arg(QString::fromStdString(tas_frames_string));
    default:
        return tr("TAS State: Invalid");
    }
}

void MainWindow::OnTasStateChanged() {
    bool is_running = false;
    bool is_recording = false;
    if (emulation_running) {
        const InputCommon::TasInput::TasState tas_status =
            std::get<0>(input_subsystem->GetTas()->GetStatus());
        is_running = tas_status == InputCommon::TasInput::TasState::Running;
        is_recording = tas_status == InputCommon::TasInput::TasState::Recording;
    }

    ui->action_TAS_Start->setText(is_running ? tr("&Stop Running") : tr("&Start"));
    ui->action_TAS_Record->setText(is_recording ? tr("Stop R&ecording") : tr("R&ecord"));

    ui->action_TAS_Start->setEnabled(emulation_running);
    ui->action_TAS_Record->setEnabled(emulation_running);
    ui->action_TAS_Reset->setEnabled(emulation_running);
}

void MainWindow::UpdateStatusBar() {
    if (QtCommon::emu_thread == nullptr || !QtCommon::system->IsPoweredOn()) {
        status_bar_update_timer.stop();
        return;
    }

    if (Settings::values.tas_enable)
        tas_label->setText(GetTasStateDescription());
    else
        tas_label->clear();

    auto results = QtCommon::system->GetAndResetPerfStats();
    auto& shader_notify = QtCommon::system->GPU().ShaderNotify();
    // On Vulkan: only what the driver is really compiling for the game. Pipelines loaded from
    // the saved binaries (about half a millisecond each) counted as "building" too, which read
    // as "the shader prebuild did not work".
    const int shaders_building =
        Settings::values.renderer_backend.GetValue() == Settings::RendererBackend::Vulkan
            ? Vulkan::PipelineBinaryCache::PipelinesCompiling()
            : shader_notify.ShadersBuilding();

    if (shaders_building > 0) {
        shader_building_label->setText(tr("Building: %n shader(s)", "", shaders_building));
        shader_building_label->setVisible(true);
    } else {
        shader_building_label->setVisible(false);
    }
    const auto& lookups = VideoCommon::StutterTrace::g_totals.lookups;
    const u64 misses =
        lookups[static_cast<size_t>(VideoCommon::StutterTrace::Lookup::GraphicsNew)].load(
            std::memory_order_relaxed) +
        lookups[static_cast<size_t>(VideoCommon::StutterTrace::Lookup::ComputeNew)].load(
            std::memory_order_relaxed);
    const u64 hits =
        lookups[static_cast<size_t>(VideoCommon::StutterTrace::Lookup::GraphicsPrebuilt)].load(
            std::memory_order_relaxed) +
        lookups[static_cast<size_t>(VideoCommon::StutterTrace::Lookup::GraphicsBackground)].load(
            std::memory_order_relaxed) +
        lookups[static_cast<size_t>(VideoCommon::StutterTrace::Lookup::ComputePrebuilt)].load(
            std::memory_order_relaxed);
    shader_building_label->setToolTip(
        tr("Shaders currently building: %1\nPipeline cache hits: %2 | New misses: %3")
            .arg(shaders_building)
            .arg(hits)
            .arg(misses));

    const auto res_info = Settings::values.resolution_info;
    const auto res_scale = res_info.up_factor;
    res_scale_label->setText(
        tr("Scale: %1x", "%1 is the resolution scaling factor").arg(res_scale));

    if (Settings::values.use_speed_limit.GetValue()) {
        emu_speed_label->setText(tr("Speed: %1% / %2%")
                                     .arg(results.emulation_speed * 100.0, 0, 'f', 0)
                                     .arg(Settings::SpeedLimit()));
    } else {
        emu_speed_label->setText(tr("Speed: %1%").arg(results.emulation_speed * 100.0, 0, 'f', 0));
    }

    const auto frame_gen = QtCommon::system->GPU().Renderer().GetFrameGenStatus();
    frame_gen_generating = frame_gen.generated_frames > frame_gen_frames;
    // Generated frames per second since the last update (the built-in generators count them).
    const auto frame_gen_now = std::chrono::steady_clock::now();
    const double frame_gen_seconds =
        std::chrono::duration<double>(frame_gen_now - frame_gen_sampled).count();
    const double generated_fps =
        frame_gen_generating && frame_gen_seconds > 0.05 && frame_gen_seconds < 30.0
            ? static_cast<double>(frame_gen.generated_frames - frame_gen_frames) / frame_gen_seconds
            : 0.0;
    frame_gen_sampled = frame_gen_now;
    frame_gen_frames = frame_gen.generated_frames;

    // AMD frame generation adds one frame per game frame after the emulator presents, where the
    // game's frame rate can't see it: show what reaches the screen while it generates.
    const bool amd_frame_gen = frame_gen_generating && Settings::values.frame_gen.GetValue() &&
                               Settings::FrameGenTypeInUse() ==
                                   Settings::FrameGenType::AmdFsr;
    // The built-in generators (Optical Flow, LSFG) present their frames themselves: the bar
    // showed the game's rate alone, which read as "frame generation is not counted" (a SteamOS
    // player's report). Show the game's frames plus the ones generated in the last interval.
    const bool built_in_frame_gen = !amd_frame_gen && frame_gen_generating && generated_fps > 0.0 &&
                                    Settings::values.frame_gen.GetValue();
    frame_gen_added_fps =
        amd_frame_gen ? results.average_game_fps : built_in_frame_gen ? generated_fps : 0.0;
    // One readout: the game's frames, then (with frame generation) what reaches the screen, and
    // the frame time: "59 -> 117 FPS · 16.9 ms".
    const double shown_fps = amd_frame_gen        ? results.average_game_fps * 2.0
                             : built_in_frame_gen ? results.average_game_fps + generated_fps
                                                  : results.average_game_fps;
    QString fpsText =
        amd_frame_gen || built_in_frame_gen
            ? tr("%1 → %2 FPS")
                  .arg(std::round(results.average_game_fps), 0, 'f', 0)
                  .arg(std::round(shown_fps), 0, 'f', 0)
            : tr("%1 FPS").arg(std::round(results.average_game_fps), 0, 'f', 0);
    if (!m_fpsSuffix.isEmpty())
        fpsText = fpsText % QStringLiteral(" (%1)").arg(m_fpsSuffix);
    fpsText = fpsText % QStringLiteral(" · ") %
              tr("%1 ms").arg(results.frametime * 1000.0, 0, 'f', 1);

    game_fps_label->setText(fpsText);
    UpdateSessionTimer();

    emu_frametime_label->setText(tr("Frame: %1 ms").arg(results.frametime * 1000.0, 0, 'f', 2));
    frame_gen_state = frame_gen.state;
    frame_gen_idle_tag = QString::fromStdString(frame_gen.idle_tag);
    frame_gen_idle_reason = QString::fromStdString(frame_gen.idle_reason);
    UpdateFrameGenButton();

    const auto upscaler = QtCommon::system->GPU().Renderer().GetUpscalerStatus();
    upscale_running = upscaler.upscaled_frames > upscale_frames;
    upscale_frames = upscaler.upscaled_frames;
    upscale_name = QString::fromStdString(upscaler.name);
    // "1280x720 > 2560x1440 (2.0)": the render size, the output size and the upscale ratio.
    upscale_sizes = QStringLiteral("%1x%2 > %3x%4 (%5)")
                        .arg(upscaler.render_width)
                        .arg(upscaler.render_height)
                        .arg(upscaler.output_width)
                        .arg(upscaler.output_height)
                        .arg(upscaler.render_width != 0
                                 ? static_cast<double>(upscaler.output_width) /
                                       static_cast<double>(upscaler.render_width)
                                 : 0.0,
                             0, 'f', 1);
    upscale_idle_tag = QString::fromStdString(upscaler.idle_tag);
    upscale_idle_reason = QString::fromStdString(upscaler.idle_reason);
    // FSR on in a game AMD FSR has nothing to replace in: FSR 1 scales it for this session
    // (the filter from before comes back when the game stops). The renderer says "OOT ONLY"
    // before it knows the game too, so Ocarina of Time itself is never switched: it got FSR 1
    // over its own AMD FSR 3.1.
    constexpr u64 ocarina_program = 0x0400486024DEC000ULL;
    const u64 running_program = QtCommon::system->GetApplicationProcessProgramID();
    if (const QVariant before = qApp->property("phoenix_fsr_filter_before");
        before.isValid() && (upscale_running || running_program == ocarina_program)) {
        if (Settings::values.scaling_filter.GetValue() == Settings::ScalingFilter::Fsr) {
            Settings::values.scaling_filter.SetValue(
                static_cast<Settings::ScalingFilter>(before.toUInt()));
            UpdateFilterText();
        }
        qApp->setProperty("phoenix_fsr_filter_before", QVariant{});
    }
    if (Settings::values.amd_fsr4.GetValue() && !upscale_running &&
        upscale_idle_tag == QStringLiteral("OOT ONLY") && running_program != 0 &&
        running_program != ocarina_program &&
        !qApp->property("phoenix_fsr_filter_before").isValid()) {
        const auto filter = Settings::values.scaling_filter.GetValue();
        if (filter != Settings::ScalingFilter::Fsr && filter != Settings::ScalingFilter::Fsr3) {
            qApp->setProperty("phoenix_fsr_filter_before", static_cast<uint>(filter));
            Settings::values.scaling_filter.SetValue(Settings::ScalingFilter::Fsr);
            UpdateFilterText();
        }
    }
    UpdateUpscaleButton();

    // After the texts above are current: the performance bar shows them.
    emit statsUpdated(results, shader_notify);

    // "Scale: 1x" says nothing (and FSR needs 1x): the label shows only for another scale.
    res_scale_label->setVisible(res_scale != 1 || res_info.downscale);
    emu_speed_label->setVisible(!Settings::values.use_multi_core.GetValue());
    game_fps_label->setVisible(true);
    emu_frametime_label->setVisible(false); // the frame time is in the FPS readout
    if (in_game_menu_button != nullptr) {
        in_game_menu_button->setVisible(true);
    }
    firmware_label->setVisible(false);
}

void MainWindow::UpdateSessionTimer() {
    if (!session_timer_label) {
        return;
    }

    if (!session_timer.isValid() || !UISettings::values.show_session_timer.GetValue()) {
        session_timer_label->hide();
        return;
    }

    const auto seconds = session_timer.elapsed() / 1000;
    const auto time = QStringLiteral("%1:%2:%3")
                          .arg(seconds / 3600, 2, 10, QLatin1Char('0'))
                          .arg((seconds / 60) % 60, 2, 10, QLatin1Char('0'))
                          .arg(seconds % 60, 2, 10, QLatin1Char('0'));
    session_timer_label->setText(tr("Run: %1").arg(time));
    session_timer_label->show();
}

void MainWindow::SetStatusDetails(bool shown) {
    UISettings::values.show_status_details = shown;
    if (legacy_status_holder == nullptr) {
        return;
    }
    // After DETAILS, in the order build 11 had them.
    int position = statusBar()->layout() != nullptr ? 3 : 0;
    for (QPushButton* const button : {
             renderer_status_button, gpu_accuracy_button, dock_status_button,
             filter_status_button, aa_status_button,
#ifdef HAS_RESHADE
             post_shader_status_button,
#endif
         }) {
        if (button == nullptr) {
            continue;
        }
        if (shown) {
            statusBar()->insertPermanentWidget(position++, button);
            button->show();
            // Whole words: squeezed, they were cut to "ULKAN" and "ACCURATI".
            button->ensurePolished();
            button->setMinimumWidth(button->sizeHint().width());
        } else {
            statusBar()->removeWidget(button);
            button->setParent(legacy_status_holder);
        }
    }
    UpdateStatusButtons();
}

void MainWindow::UpdateGPUAccuracyButton() {
    const auto gpu_accuracy = Settings::values.gpu_accuracy.GetValue();
    const auto gpu_accuracy_text =
        ConfigurationShared::gpu_accuracy_texts_map.find(gpu_accuracy)->second;
    gpu_accuracy_button->setText(gpu_accuracy_text.toUpper());
    gpu_accuracy_button->setChecked(gpu_accuracy != Settings::GpuAccuracy::Low);
}

void MainWindow::UpdateDockedButton() {
    const auto console_mode = Settings::values.use_docked_mode.GetValue();
    dock_status_button->setChecked(Settings::IsDockedMode());
    dock_status_button->setText(
        ConfigurationShared::use_docked_mode_texts_map.find(console_mode)->second.toUpper());
}

void MainWindow::UpdateAPIText() {
    const auto api = Settings::values.renderer_backend.GetValue();
    const auto renderer_status_text =
        ConfigurationShared::renderer_backend_texts_map.find(api)->second;
    renderer_status_button->setText(renderer_status_text.toUpper());
}

void MainWindow::UpdateFilterText() {
    const auto filter = Settings::values.scaling_filter.GetValue();
    const auto filter_text = ConfigurationShared::scaling_filter_texts_map.find(filter)->second;
    filter_status_button->setText(filter_text.toUpper());
    UpdateUpscaleButton();
}

void MainWindow::UpdateAAText() {
    const auto aa_mode = Settings::values.anti_aliasing.GetValue();
    const auto aa_text = ConfigurationShared::anti_aliasing_texts_map.find(aa_mode)->second;
    aa_status_button->setText(aa_mode == Settings::AntiAliasing::None
                                  ? QStringLiteral(QT_TRANSLATE_NOOP("MainWindow", "NO AA"))
                                  : aa_text.toUpper());
}

#ifdef HAS_RESHADE
void MainWindow::UpdatePostShaderText() {
    const bool enabled = Settings::values.post_shader_enabled.GetValue();
    post_shader_status_button->setChecked(enabled);

    if (!enabled) {
        post_shader_status_button->setText(tr("NO FX"));
        return;
    }

    const std::string preset = VideoCore::GetActiveFxPreset();
    if (preset.empty()) {
        post_shader_status_button->setText(tr("FX"));
        return;
    }

    post_shader_status_button->setText(QString::fromStdString(preset).toUpper());
}
#endif

QString MainWindow::UpscaleStatusText() const {
    if (!upscale_status_button) {
        return QString{};
    }
    // The performance bar has room for the sizes; the status bar keeps them in the tooltip.
    return emulation_running && upscale_running
               ? upscale_name + QLatin1Char(' ') + upscale_sizes
               : upscale_status_button->text();
}

QString MainWindow::FrameGenStatusText() const {
    return frame_gen_status_button ? frame_gen_status_button->text() : QString{};
}

void MainWindow::UpdateUpscaleButton() {
    if (!upscale_status_button) {
        return;
    }
    const auto filter = Settings::values.scaling_filter.GetValue();
    const bool spatial =
        filter == Settings::ScalingFilter::Fsr || filter == Settings::ScalingFilter::Fsr3;
    const bool enabled = Settings::values.amd_fsr4.GetValue() || spatial;
    if (!emulation_running) {
        upscale_status_button->setChecked(enabled);
        upscale_status_button->setText(enabled ? tr("FSR") : tr("NO FSR"));
        upscale_status_button->setToolTip(
            enabled ? tr("FSR is on: AMD FSR replaces the upscaler of games that have one "
                         "(Windows), and every other game is scaled with FSR 1. What runs "
                         "shows here once a game starts. Click to turn it off.")
                    : tr("AMD FSR is off. Click to turn it on."));
        return;
    }
    if (upscale_running) {
        upscale_status_button->setChecked(true);
        upscale_status_button->setText(UISettings::values.show_status_details.GetValue()
                                           ? upscale_name + QLatin1Char(' ') + upscale_sizes
                                           : upscale_name);
        upscale_status_button->setToolTip(
            tr("%1 is upscaling the game: %2 (render size > output size, upscale ratio).")
                .arg(upscale_name, upscale_sizes));
        return;
    }
    // A game without an upscaler of its own still gets FSR 1 from the scaling filter.
    if (spatial) {
        const QString name = filter == Settings::ScalingFilter::Fsr ? tr("FSR 1") : tr("FSR 3");
        upscale_status_button->setChecked(true);
        upscale_status_button->setText(name);
        upscale_status_button->setToolTip(
            tr("%1 is scaling the picture to the window (the filter button's choice). %2")
                .arg(name, upscale_idle_reason));
        return;
    }
    upscale_status_button->setChecked(false);
    upscale_status_button->setText(upscale_idle_tag.isEmpty()
                                       ? tr("FSR (IDLE)")
                                       : tr("FSR (%1)").arg(upscale_idle_tag));
    upscale_status_button->setToolTip(
        tr("AMD FSR is not upscaling. %1 Click to scale this game with FSR 1 instead.")
            .arg(upscale_idle_reason));
}

void MainWindow::UpdateFrameGenButton() {
    const bool enabled = Settings::values.frame_gen.GetValue();
    frame_gen_status_button->setChecked(enabled);
    if (!enabled) {
        frame_gen_status_button->setText(tr("NO FG"));
        frame_gen_status_button->setToolTip(tr("Frame generation is off."));
        return;
    }

    // AMD FSR picked shows as AMD FSR, also where it runs as the built-in FSR 3 passes
    // (FrameGenTypeInUse says Optical Flow there, the path they share).
    const bool amd = Settings::values.frame_gen_type.GetValue() == Settings::FrameGenType::AmdFsr;
    const QString type = ConfigurationShared::frame_gen_type_texts_map
                             .find(amd ? Settings::FrameGenType::AmdFsr
                                       : Settings::FrameGenTypeInUse())
                             ->second.toUpper();
    const u32 target_rate = Settings::values.frame_gen_target_rate.GetValue();
    // AMD's frame generation always adds one frame per game frame.
    const QString mode = amd ? tr("FG %1 2X").arg(type)
                         : target_rate == 0
                             ? tr("FG %1 %2X").arg(type).arg(Settings::FrameGenMultiplier())
                             : tr("FG %1 AUTO").arg(type);
    const QString target = target_rate == 0 || amd
                               ? QString()
                               : tr(" It adds up to %1 frames per game frame to reach %2 FPS.")
                                     .arg(Settings::MAX_FRAME_GEN_MULTIPLIER - 1)
                                     .arg(target_rate);

    if (!emulation_running) {
        frame_gen_status_button->setText(mode);
        frame_gen_status_button->setToolTip(
            tr("Frame generation is on.%1 Whether it runs shows here once a game starts.")
                .arg(target));
        return;
    }

    QString unavailable;
    switch (frame_gen_state) {
    case VideoCore::FrameGenState::Pending:
    case VideoCore::FrameGenState::Running:
        break;
    case VideoCore::FrameGenState::UnsupportedRenderer:
        unavailable = tr("Frame generation needs the Vulkan renderer.");
        break;
    case VideoCore::FrameGenState::UnsupportedBuild:
        unavailable = tr("This build was compiled without frame generation.");
        break;
    case VideoCore::FrameGenState::UnsupportedGpu:
        unavailable = tr("This GPU lacks Vulkan features LSFG needs (Vulkan memory model, null "
                         "descriptors and 16-bit floats). The Optical Flow type may still work.");
        break;
    case VideoCore::FrameGenState::UnsupportedSurface:
        unavailable = tr("This GPU can't write to the window's swapchain format from a shader, so "
                         "generated frames can't be presented.");
        break;
    case VideoCore::FrameGenState::MissingLosslessDll:
        unavailable = tr("LSFG needs Lossless.dll from Lossless Scaling in the \"lossless\" folder "
                         "of the user directory. It is missing or could not be loaded.");
        break;
    }

    if (!unavailable.isEmpty()) {
        frame_gen_status_button->setChecked(false);
        frame_gen_status_button->setText(tr("FG UNAVAILABLE"));
        frame_gen_status_button->setToolTip(
            tr("Frame generation is on but not running. %1").arg(unavailable));
        return;
    }

    if (frame_gen_generating) {
        frame_gen_status_button->setText(mode);
        frame_gen_status_button->setToolTip(tr("Frame generation is running.%1").arg(target));
        return;
    }

    if (amd && !frame_gen_idle_tag.isEmpty()) {
        // Why AMD's frame generation isn't generating (wrong resolution, restart, menus...).
        frame_gen_status_button->setText(tr("%1 (%2)").arg(mode, frame_gen_idle_tag));
        frame_gen_status_button->setToolTip(
            tr("AMD frame generation is on but not generating. %1").arg(frame_gen_idle_reason));
        return;
    }
    const QString target_met =
        target_rate == 0
            ? QString()
            : tr(" It also pauses while the game already reaches %1 FPS.").arg(target_rate);
    frame_gen_status_button->setText(tr("%1 (IDLE)").arg(mode));
    frame_gen_status_button->setToolTip(
        tr("Frame generation is on but generated no frames in the last half second. It pauses "
           "while it warms up, for a second after a frame takes longer than 100 ms, and while "
           "frames arrive in bursts.%1")
            .arg(target_met));
}

void MainWindow::UpdateVolumeUI() {
    const auto volume_value = static_cast<int>(Settings::values.volume.GetValue());
    volume_slider->setValue(volume_value);
    if (Settings::values.audio_muted) {
        volume_button->setChecked(false);
        volume_button->setText(tr("VOLUME: MUTE"));
    } else {
        volume_button->setChecked(true);
        volume_button->setText(tr("VOLUME: %1%", "Volume percentage (e.g. 50%)").arg(volume_value));
    }
}

void MainWindow::UpdateStatusButtons() {
    renderer_status_button->setChecked(Settings::values.renderer_backend.GetValue() ==
                                       Settings::RendererBackend::Vulkan);
    UpdateAPIText();
    UpdateGPUAccuracyButton();
    UpdateDockedButton();
    UpdateFilterText();
    UpdateAAText();
    UpdateFrameGenButton();
    UpdateVolumeUI();
}

// TODO(crueter): Use this for game list stuff
void MainWindow::UpdateUISettings() {
    if (!ui->action_Fullscreen->isChecked()) {
        UISettings::values.geometry = saveGeometry();
        UISettings::values.renderwindow_geometry = render_window->saveGeometry();
    }
    UISettings::values.state = saveState();
    UISettings::values.single_window_mode = ui->action_Single_Window_Mode->isChecked();
    UISettings::values.fullscreen =
        next_start_fullscreen.value_or(ui->action_Fullscreen->isChecked());
    UISettings::values.show_filter_bar = ui->action_Show_Filter_Bar->isChecked();
    UISettings::values.show_status_bar = ui->action_Show_Status_Bar->isChecked();
    UISettings::values.show_perf_overlay = ui->action_Show_Performance_Overlay->isChecked();

    UISettings::values.first_start = false;

    Settings::values.enable_overlay = ui->action_Enable_Overlay_Applet->isChecked();
}

void MainWindow::UpdateInputDrivers() {
    if (!input_subsystem)
        return;
    input_subsystem->PumpEvents();
}

void MainWindow::HideMouseCursor() {
    if (QtCommon::emu_thread == nullptr && UISettings::values.hide_mouse) {
        mouse_hide_timer.stop();
        ShowMouseCursor();
        return;
    }
    render_window->setCursor(QCursor(Qt::BlankCursor));
}

void MainWindow::ShowMouseCursor() {
    render_window->SetCursorHidden(false);
    if (QtCommon::emu_thread != nullptr && UISettings::values.hide_mouse)
        mouse_hide_timer.start();
}

void MainWindow::OnMouseActivity() {
    // A game reading the Switch 2 mouse draws its own pointer: the host one would be a second
    // cursor.
    if (QtCommon::system->HIDCore().IsNmouseInUse()) {
        render_window->SetCursorHidden(true);
        return;
    }
    if (!Settings::values.mouse_panning) {
        ShowMouseCursor();
    }
}

void MainWindow::OnCheckFirmwareDecryption(bool prompt) {
    if (!ContentManager::AreKeysPresent() && !prompt) {
        // At startup only log it: loose ExeFS/RomFS dumps (all Switch 2 games so far) need no
        // keys, and a modal question blocked every unattended launch. Tools > Install Decryption
        // Keys still installs them.
        LOG_WARNING(Frontend, "Decryption keys are missing: NCA, NSP and XCI games need them");
    } else if (!ContentManager::AreKeysPresent()) {
        const auto res = QtCommon::Frontend::Warning(
            tr("Derivation Components Missing"),
            tr("Decryption keys are missing. Install them now?"),
            QtCommon::Frontend::StandardButton::Yes | QtCommon::Frontend::StandardButton::No);

        if (res == QtCommon::Frontend::StandardButton::Yes)
            OnInstallDecryptionKeys();
    }

    SetFirmwareVersion();
    UpdateMenuState();
}

#ifdef __unix__
void MainWindow::OnCheckGraphicsBackend() {
    const QString platformName = QGuiApplication::platformName();
    const QByteArray qtPlatform = qgetenv("QT_QPA_PLATFORM");

    if (platformName == QStringLiteral("xcb") || qtPlatform == "xcb")
        return;

    const bool isWayland =
        platformName.startsWith(QStringLiteral("wayland"), Qt::CaseInsensitive) ||
        qtPlatform.startsWith("wayland");
    if (!isWayland)
        return;

    const bool currently_hidden = UISettings::values.gui_hide_backend_warning.GetValue();
    if (currently_hidden)
        return;

    QMessageBox msgbox(this);
    msgbox.setWindowTitle(tr("Wayland Detected!"));
    msgbox.setText(
        tr("Wayland is known to have significant performance issues and mysterious bugs.\n"
           "It's recommended to use X11 instead.\n\n"
           "Would you like to force it for future launches?"));
    msgbox.setIcon(QMessageBox::Warning);

    QPushButton* okButton = msgbox.addButton(tr("Use X11"), QMessageBox::AcceptRole);
    msgbox.addButton(tr("Continue with Wayland"), QMessageBox::RejectRole);
    msgbox.setDefaultButton(okButton);

    QCheckBox* cb = new QCheckBox(tr("Don't show again"), &msgbox);
    cb->setChecked(currently_hidden);
    msgbox.setCheckBox(cb);

    msgbox.exec();

    const bool hide = cb->isChecked();
    if (hide != currently_hidden) {
        UISettings::values.gui_hide_backend_warning.SetValue(hide);
    }

    if (msgbox.clickedButton() == okButton) {
        UISettings::values.gui_force_x11.SetValue(true);
        GraphicsBackend::SetForceX11(true);
        QMessageBox::information(this, tr("Restart Required"),
                                 tr("Restart PhoenixEmu to apply the X11 backend."));
    }
}
#endif

bool MainWindow::CheckFirmwarePresence() {
    return FirmwareManager::CheckFirmwarePresence(*QtCommon::system.get());
}

void MainWindow::SetFirmwareVersion() {
    const auto pair = FirmwareManager::GetFirmwareVersion(*QtCommon::system.get());
    const auto firmware_data = pair.first;
    const auto result = pair.second;

    if (result.IsError() || !CheckFirmwarePresence()) {
        LOG_INFO(Frontend, "Installed firmware: No firmware available");
        ui->menu_Create_Shortcuts->setEnabled(false);
        firmware_label->setVisible(false);
        UpdateMenuState();
        return;
    }

    firmware_label->setVisible(true);
    ui->menu_Create_Shortcuts->setEnabled(true);
    UpdateMenuState();

    const std::string display_version(firmware_data.display_version.data());
    const std::string display_title(firmware_data.display_title.data());

    LOG_INFO(Frontend, "Installed firmware: {}", display_version);

    firmware_label->setText(QString::fromStdString(display_version));
    firmware_label->setToolTip(QString::fromStdString(display_title));
}

void MainWindow::SetFPSSuffix() {
    switch (Settings::values.current_speed_mode.GetValue()) {
    case Settings::SpeedMode::Slow:
        m_fpsSuffix = tr("Slow");
        break;
    case Settings::SpeedMode::Turbo:
        m_fpsSuffix = tr("Turbo");
        break;
    case Settings::SpeedMode::Standard:
        const bool limited = Settings::values.use_speed_limit.GetValue();
        m_fpsSuffix = limited ? QString{} : tr("Unlocked");
        break;
    }
}

bool MainWindow::SelectRomFSDumpTarget(const FileSys::ContentProvider& installed, u64 program_id,
                                       u64* selected_title_id, u8* selected_content_record_type) {
    using ContentInfo = std::tuple<u64, FileSys::TitleType, FileSys::ContentRecordType>;
    boost::container::flat_set<ContentInfo> available_title_ids;

    const auto RetrieveEntries = [&](FileSys::TitleType title_type,
                                     FileSys::ContentRecordType record_type) {
        const auto entries = installed.ListEntriesFilter(title_type, record_type);
        for (const auto& entry : entries) {
            if (FileSys::GetBaseTitleID(entry.title_id) == program_id &&
                installed.GetEntry(entry)->GetStatus() == Loader::ResultStatus::Success) {
                available_title_ids.insert({entry.title_id, title_type, record_type});
            }
        }
    };

    RetrieveEntries(FileSys::TitleType::Application, FileSys::ContentRecordType::Program);
    RetrieveEntries(FileSys::TitleType::Application, FileSys::ContentRecordType::HtmlDocument);
    RetrieveEntries(FileSys::TitleType::Application, FileSys::ContentRecordType::LegalInformation);
    RetrieveEntries(FileSys::TitleType::AOC, FileSys::ContentRecordType::Data);

    if (available_title_ids.empty()) {
        return false;
    }

    size_t title_index = 0;

    if (available_title_ids.size() > 1) {
        QStringList list;
        for (auto& [title_id, title_type, record_type] : available_title_ids) {
            const auto hex_title_id = QString::fromStdString(fmt::format("{:X}", title_id));
            if (record_type == FileSys::ContentRecordType::Program) {
                list.push_back(QStringLiteral("Program [%1]").arg(hex_title_id));
            } else if (record_type == FileSys::ContentRecordType::HtmlDocument) {
                list.push_back(QStringLiteral("HTML document [%1]").arg(hex_title_id));
            } else if (record_type == FileSys::ContentRecordType::LegalInformation) {
                list.push_back(QStringLiteral("Legal information [%1]").arg(hex_title_id));
            } else {
                list.push_back(
                    QStringLiteral("DLC %1 [%2]").arg(title_id & 0x7FF).arg(hex_title_id));
            }
        }

        bool ok;
        const auto res = QInputDialog::getItem(
            this, tr("Select RomFS Dump Target"),
            tr("Please select which RomFS you would like to dump."), list, 0, false, &ok);
        if (!ok) {
            return false;
        }

        title_index = list.indexOf(res);
    }

    const auto& [title_id, title_type, record_type] = *available_title_ids.nth(title_index);
    *selected_title_id = title_id;
    *selected_content_record_type = static_cast<u8>(record_type);
    return true;
}

bool MainWindow::ConfirmClose() {
    // Steam's own Exit Game is the player's answer already.
    if (steam_launch) {
        return true;
    }
    if (QtCommon::emu_thread == nullptr ||
        UISettings::values.confirm_before_stopping.GetValue() == ConfirmStop::Ask_Never)
        return true;

    if (!QtCommon::system->GetExitLocked() &&
        UISettings::values.confirm_before_stopping.GetValue() == ConfirmStop::Ask_Based_On_Game)
        return true;

    // Over the game when it is fullscreen, so a close the system asks for (Steam's game mode,
    // the window manager) is not answered by a box nobody can see.
    QWidget* const parent =
        render_window != nullptr && render_window->isVisible() && render_window->isFullScreen()
            ? static_cast<QWidget*>(render_window)
            : this;
    QMessageBox box{parent};
    box.setWindowTitle(tr("PhoenixEmu"));
    box.setText(tr("Are you sure you want to close PhoenixEmu?"));
    box.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    box.setDefaultButton(QMessageBox::No);
    box.setWindowFlag(Qt::WindowStaysOnTopHint);
    ControllerNavigation* const controller_navigation =
        new ControllerNavigation(QtCommon::system->HIDCore(), &box);
    connect(controller_navigation, &ControllerNavigation::TriggerKeyboardEvent, &box,
            [&box](Qt::Key key) {
                if (!box.isActiveWindow()) {
                    return;
                }
                MenuSounds::Click();
                QCoreApplication::postEvent(&box,
                                            new QKeyEvent(QEvent::KeyPress, key, Qt::NoModifier));
            });
    close_question = &box;
    const int result = box.exec();
    close_question = nullptr;
    controller_navigation->UnloadController();
    return result == QMessageBox::Yes;
}

void MainWindow::closeEvent(QCloseEvent* event) {
    LOG_INFO(Frontend, "Close requested: game running={} pending={} from the system={}",
             emulation_running, close_pending, event->spontaneous());
    if (!close_pending && !ConfirmClose()) {
        event->ignore();
        return;
    }
    close_pending = true;
    game_list->SetScanEnabled(false);
    if (boot_in_progress) {
        event->ignore();
        return;
    }
    if (QtCommon::emu_thread && emulation_running) {
        event->ignore();
        if (!QtCommon::emu_thread->isRunning()) {
            OnEmulationStopped();
            return;
        }
        if (OnShutdownBegin()) {
            OnShutdownBeginDialog();
        }
        return;
    }
    LOG_INFO(Frontend, "Closing frontend after emulation cleanup");

    UpdateUISettings();
    game_list->SaveInterfaceLayout();
    UISettings::SaveWindowState();
    hotkey_registry.SaveHotkeys();

    // Unload controllers early
    controller_dialog->UnloadController();
    game_list->UnloadController();

    // Shutdown session if the emu thread is active...
    if (QtCommon::emu_thread != nullptr)
        ShutdownGame();

    render_window->close();
    multiplayer_state->Close();
    QtCommon::system->HIDCore().UnloadInputDevices();
    Network::Shutdown();

    QWidget::closeEvent(event);
    // PhoenixEmu quits here, when its own close is done, and not when Qt sees the last window go
    // (that could be a dialog in front of a running game).
    QCoreApplication::quit();
}

void MainWindow::resizeEvent(QResizeEvent* event) {
    emit sizeChanged(event->size());
}

void MainWindow::moveEvent(QMoveEvent* event) {
    auto window_frame_height = frameGeometry().height() - geometry().height();
    emit positionChanged(event->pos() - QPoint{0, window_frame_height});
}

static bool IsSingleFileDropEvent(const QMimeData* mime) {
    return mime->hasUrls() && mime->urls().length() == 1;
}

void MainWindow::AcceptDropEvent(QDropEvent* event) {
    if (IsSingleFileDropEvent(event->mimeData())) {
        event->setDropAction(Qt::DropAction::LinkAction);
        event->accept();
    }
}

bool MainWindow::DropAction(QDropEvent* event) {
    if (!IsSingleFileDropEvent(event->mimeData())) {
        return false;
    }

    OpenFile(event->mimeData()->urls().at(0).toLocalFile());
    return true;
}

bool MainWindow::CanOpenFile() const {
    return isVisible() && !boot_in_progress && !shutdown_game_in_progress && !close_pending &&
           !mod_store_open && QApplication::activeModalWidget() == nullptr;
}

void MainWindow::OpenFile(const QString& filename) {
    if (emulation_running && QFileInfo(filename).suffix() == QStringLiteral("bin")) {
        // Amiibo
        LoadAmiibo(filename);
    } else {
        // Game
        if (ConfirmChangeGame()) {
            BootGame(filename, ApplicationAppletParameters());
        }
    }
}

void MainWindow::dropEvent(QDropEvent* event) {
    DropAction(event);
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    AcceptDropEvent(event);
}

void MainWindow::dragMoveEvent(QDragMoveEvent* event) {
    AcceptDropEvent(event);
}

bool MainWindow::ConfirmChangeGame() {
    if (QtCommon::emu_thread == nullptr)
        return true;

    // Use custom question to link controller navigation
    return question(
        this, tr("PhoenixEmu"),
        tr("Are you sure you want to stop the emulation? Any unsaved progress will be lost."),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
}

bool MainWindow::ConfirmForceLockedExit() {
    if (QtCommon::emu_thread == nullptr)
        return true;

    const auto text = tr("The currently running application has requested PhoenixEmu to not exit.\n\n"
                         "Would you like to bypass this and exit anyway?");

    return question(this, tr("PhoenixEmu"), text);
}

void MainWindow::RequestGameExit() {
    if (!QtCommon::system->IsPoweredOn())
        return;

    QtCommon::system->SetExitRequested(true);
    QtCommon::system->GetAppletManager().RequestExit();
}

void MainWindow::filterBarSetChecked(bool state) {
    ui->action_Show_Filter_Bar->setChecked(state);
    emit(OnToggleFilterBar());
}

static void AdjustLinkColor() {
    QPalette new_pal(qApp->palette());

    if (UISettings::IsDarkTheme())
        new_pal.setColor(QPalette::Link, QColor(0, 190, 255, 255));
    else
        new_pal.setColor(QPalette::Link, QColor(0, 140, 200, 255));

    if (qApp->palette().color(QPalette::Link) != new_pal.color(QPalette::Link))
        qApp->setPalette(new_pal);
}

void MainWindow::UpdateUITheme() {
    const QString default_theme = QString::fromUtf8(UISettings::themes[size_t(UISettings::default_theme)].second);
    QString current_theme = QString::fromStdString(UISettings::values.theme);

    if (current_theme.isEmpty())
        current_theme = default_theme;

#ifdef _WIN32
    QIcon::setThemeName(current_theme);
    AdjustLinkColor();
#else
    if (current_theme == QStringLiteral("default") || current_theme == QStringLiteral("colorful")) {
        QIcon::setThemeName(current_theme == QStringLiteral("colorful") ? current_theme : startup_icon_theme);
        QIcon::setThemeSearchPaths(QStringList(default_theme_paths));
        if (isDarkMode()) {
            current_theme = QStringLiteral("default_dark");
        }
    } else {
        QIcon::setThemeName(current_theme);
        QIcon::setThemeSearchPaths(QStringList(QStringLiteral(":/icons")));
        AdjustLinkColor();
    }
#endif

    if (current_theme != default_theme) {
        QString theme_uri{QStringLiteral(":%1/style.qss").arg(current_theme)};
        QFile f(theme_uri);
        if (!f.open(QFile::ReadOnly | QFile::Text)) {
            LOG_ERROR(Frontend, "Unable to open style \"{}\", fallback to the default theme",
                      UISettings::values.theme);
            current_theme = default_theme;
        }
    }

    // The PhoenixEmu theme's rounded font (Nunito, SIL Open Font License, fonts/ in the theme).
    if (static bool fonts_loaded = false; !fonts_loaded) {
        fonts_loaded = true;
        if (QFontDatabase::addApplicationFont(QStringLiteral(":/phoenix/fonts/Nunito.ttf")) < 0) {
            LOG_WARNING(Frontend, "Could not load the Nunito font");
        }
    }
    QString theme_uri{QStringLiteral(":%1/style.qss").arg(current_theme)};
    QFile f(theme_uri);
    if (f.open(QFile::ReadOnly | QFile::Text)) {
        QTextStream ts(&f);
        // The Customize menu's colours and button shape (PhoenixEmu theme only).
        PhoenixTheme::Configure(
            QColor(QString::fromStdString(UISettings::values.theme_accent.GetValue())),
            QColor(QString::fromStdString(UISettings::values.theme_background.GetValue())),
            static_cast<PhoenixTheme::Shape>(
                (std::min)(UISettings::values.theme_shape.GetValue(), 2U)));
        QString stylesheet = ts.readAll();
        if (current_theme == QStringLiteral("phoenix")) {
            stylesheet = PhoenixTheme::Transform(stylesheet);
        }
        qApp->setStyleSheet(stylesheet);
        setStyleSheet(QString{});
    } else {
        LOG_ERROR(Frontend, "Unable to set style \"{}\", stylesheet file not found",
                  UISettings::values.theme);
        qApp->setStyleSheet({});
        setStyleSheet({});
    }

#ifdef _WIN32
    RemoveTitlebarFilter();
    ApplyGlobalDarkTitlebar(UISettings::IsDarkTheme());
#else
    // Linux and macOS draw with Qt's Fusion style, which shades bevels, frame edges, scroll bar
    // grooves, check marks and focus rings from the palette wherever the style sheet leaves a
    // part to it. Left at the desktop's light palette, dark buttons and fields got grey shading
    // and white edges. A dark theme gets a palette in its own colours.
    if (UISettings::IsDarkTheme()) {
        const bool phoenix = current_theme == QStringLiteral("phoenix");
        const auto tone = [phoenix](const QColor& color) {
            return phoenix ? PhoenixTheme::Recolor(color) : color;
        };
        const QColor window = phoenix ? tone(QColor(0x1F, 0x1C, 0x17)) : QColor(0x23, 0x26, 0x29);
        const QColor base = phoenix ? tone(QColor(0x16, 0x14, 0x0F)) : QColor(0x1B, 0x1E, 0x20);
        const QColor button = phoenix ? tone(QColor(0x2A, 0x26, 0x1E)) : QColor(0x31, 0x36, 0x3B);
        const QColor text = phoenix ? QColor(0xF3, 0xEE, 0xDF) : QColor(0xEF, 0xF0, 0xF1);
        const QColor accent = phoenix ? PhoenixTheme::Recolor(PhoenixTheme::BaseAccent)
                                      : QColor(0x3D, 0xAE, 0xE9);
        QPalette dark;
        dark.setColor(QPalette::Window, window);
        dark.setColor(QPalette::WindowText, text);
        dark.setColor(QPalette::Base, base);
        dark.setColor(QPalette::AlternateBase, window.lighter(110));
        dark.setColor(QPalette::ToolTipBase, button);
        dark.setColor(QPalette::ToolTipText, text);
        dark.setColor(QPalette::PlaceholderText, QColor(text.red(), text.green(), text.blue(), 120));
        dark.setColor(QPalette::Text, text);
        dark.setColor(QPalette::Button, button);
        dark.setColor(QPalette::ButtonText, text);
        dark.setColor(QPalette::BrightText, Qt::white);
        // Fusion's bevels and frame edges come from these: kept close to the button colour so
        // they read as soft edges, not white lines.
        dark.setColor(QPalette::Light, button.lighter(125));
        dark.setColor(QPalette::Midlight, button.lighter(112));
        dark.setColor(QPalette::Mid, button.darker(130));
        dark.setColor(QPalette::Dark, base.darker(130));
        dark.setColor(QPalette::Shadow, QColor(0, 0, 0, 160));
        dark.setColor(QPalette::Highlight, accent);
        dark.setColor(QPalette::HighlightedText, phoenix ? QColor(0x1A, 0x15, 0x12) : Qt::white);
        dark.setColor(QPalette::Link, accent);
        dark.setColor(QPalette::LinkVisited, accent.darker(120));
        const QColor disabled{text.red(), text.green(), text.blue(), 90};
        for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) {
            dark.setColor(QPalette::Disabled, role, disabled);
        }
        dark.setColor(QPalette::Disabled, QPalette::Highlight, button.lighter(130));
        qApp->setPalette(dark);
    }
#endif
}

void MainWindow::LoadTranslation() {
    bool loaded;

    if (UISettings::values.language.GetValue().empty()) {
        // If the selected language is empty, use system locale
        loaded = translator.load(QLocale(), {}, {}, QStringLiteral(":/languages/"));
    } else {
        // Otherwise load from the specified file
        loaded = translator.load(QString::fromStdString(UISettings::values.language.GetValue()),
                                 QStringLiteral(":/languages/"));
    }

    if (loaded)
        qApp->installTranslator(&translator);
    else
        UISettings::values.language = std::string("en");
}

void MainWindow::OnLanguageChanged(const QString& locale) {
    if (UISettings::values.language.GetValue() != std::string("en"))
        qApp->removeTranslator(&translator);

    QList<QAction*> actions = game_size_actions->actions();
    for (size_t i = 0; i < default_game_icon_sizes.size(); i++) {
        actions.at(i)->setText(GetTranslatedGameIconSize(i));
    }

    UISettings::values.language = locale.toStdString();
    LoadTranslation();
    ui->retranslateUi(this);
    multiplayer_state->retranslateUi();
    UpdateWindowTitle();
}

void MainWindow::SetDiscordEnabled([[maybe_unused]] bool state) {
#ifdef USE_DISCORD_PRESENCE
    if (state)
        discord_rpc = std::make_unique<DiscordRPC::DiscordImpl>(*QtCommon::system);
    else
        discord_rpc = std::make_unique<DiscordRPC::NullImpl>();
#else
    discord_rpc = std::make_unique<DiscordRPC::NullImpl>();
#endif
    discord_rpc->Update();
}

void MainWindow::SetGamemodeEnabled(bool state) {
    if (emulation_running) {
        if (state)
            Common::FeralGamemode::Start();
        else
            Common::FeralGamemode::Stop();
    }
}

void MainWindow::changeEvent(QEvent* event) {
#ifdef __unix__
    // PaletteChange event appears to only reach so far into the GUI, explicitly asking to
    // UpdateUITheme is a decent work around
    if (event->type() == QEvent::PaletteChange) {
        const QPalette test_palette(qApp->palette());
        const QString current_theme = QString::fromStdString(UISettings::values.theme);
        // Keeping eye on QPalette::Window to avoid looping. QPalette::Text might be useful too
        static QColor last_window_color;
        const QColor window_color = test_palette.color(QPalette::Active, QPalette::Window);
        if (last_window_color != window_color && (current_theme == QStringLiteral("default") ||
                                                  current_theme == QStringLiteral("colorful"))) {
            UpdateUITheme();
        }
        last_window_color = window_color;
    }
#endif // __unix__
    QWidget::changeEvent(event);
}

Service::AM::FrontendAppletParameters MainWindow::ApplicationAppletParameters() {
    return Service::AM::FrontendAppletParameters{
        .applet_id = Service::AM::AppletId::Application,
        .applet_type = Service::AM::AppletType::Application,
    };
}

Service::AM::FrontendAppletParameters MainWindow::LibraryAppletParameters(
    u64 program_id, Service::AM::AppletId applet_id) {
    return Service::AM::FrontendAppletParameters{
        .program_id = program_id,
        .applet_id = applet_id,
        .applet_type = Service::AM::AppletType::LibraryApplet,
    };
}

void StatusBarPillButton::paintEvent(QPaintEvent* event) {
    if (UISettings::values.theme != "phoenix") {
        QPushButton::paintEvent(event);
        return;
    }
    QStyleOptionButton opt;
    initStyleOption(&opt);

    const bool hovered = (opt.state & QStyle::State_MouseOver) != 0;
    const bool pressed = (opt.state & QStyle::State_Sunken) != 0;
    const bool checked = (opt.state & QStyle::State_On) != 0;
    const bool enabled = (opt.state & QStyle::State_Enabled) != 0;

    QColor fill = PhoenixTheme::Recolor(QColor(0x2D, 0x24, 0x19));
    QColor border = PhoenixTheme::Recolor(QColor(0x3C, 0x32, 0x24));
    qreal border_width = 1.0;

    if (checked) {
        fill = PhoenixTheme::Recolor(QColor(0xFF, 0xC8, 0x3D, 34));
        border = PhoenixTheme::Recolor(QColor(0xFF, 0xC8, 0x3D, 110));
        border_width = 1.5;
    }
    if (hovered && enabled) {
        fill = fill.lighter(120);
        border = PhoenixTheme::Recolor(QColor(0xFF, 0xC8, 0x3D, 180));
    }
    if (pressed && enabled) {
        fill = PhoenixTheme::Recolor(QColor(0xFF, 0xC8, 0x3D, 75));
        border = PhoenixTheme::Recolor(QColor(0xFF, 0xC8, 0x3D, 230));
    }
    if (!enabled) {
        fill.setAlpha(fill.alpha() / 2);
        border.setAlpha(border.alpha() / 2);
    }

    QStylePainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRectF pill = QRectF(rect()).adjusted(2.5, 3.5, -2.5, -3.5);
    const qreal radius = PhoenixTheme::Radius(std::min(pill.height() * 0.5, qreal{11.0}));
    p.setBrush(fill);
    p.setPen(QPen(border, border_width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawRoundedRect(pill, radius, radius);

    p.drawControl(QStyle::CE_PushButtonLabel, opt);
}

void VolumeButton::wheelEvent(QWheelEvent* event) {

    int num_degrees = event->angleDelta().y() / 8;
    int num_steps = (num_degrees / 15) * scroll_multiplier;
    // Stated in QT docs: Most mouse types work in steps of 15 degrees, in which case the delta
    // value is a multiple of 120; i.e., 120 units * 1/8 = 15 degrees.

    if (num_steps > 0) {
        Settings::values.volume.SetValue(
            (std::min)(200, Settings::values.volume.GetValue() + num_steps));
    } else {
        Settings::values.volume.SetValue(
            (std::max)(0, Settings::values.volume.GetValue() + num_steps));
    }

    scroll_multiplier = (std::min)(MaxMultiplier, scroll_multiplier * 2);
    scroll_timer.start(100); // reset the multiplier if no scroll event occurs within 100 ms

    emit VolumeChanged();
    event->accept();
}

void VolumeButton::ResetMultiplier() {
    scroll_multiplier = 1;
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == error_applet && event->type() == QEvent::Close) {
        event->ignore();
        QTimer::singleShot(0, this, &QWidget::close);
        return true;
    }
    return QMainWindow::eventFilter(watched, event);
}

#ifdef main
#undef main
#endif

#if !defined(QT_STATICPLUGIN) || defined(__APPLE__) || defined(_WIN32)
#define VMA_IMPLEMENTATION 1
#include "video_core/vulkan_common/vma.h"
#endif
