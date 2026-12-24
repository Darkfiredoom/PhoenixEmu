// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2015 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <filesystem>
#include <utility>
#include <vector>
#include <QAbstractItemView>
#include <QApplication>
#include <QMouseEvent>
#include <QPersistentModelIndex>
#include <QBuffer>
#include <QDir>
#include <QFileDialog>
#include <QActionGroup>
#include <QFileInfo>
#include <QImage>
#include <QPointer>
#include <QtConcurrent/QtConcurrentRun>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QListView>
#include <QMenu>
#include <QMessageBox>
#include <QScrollBar>
#include <QScroller>
#include <QScrollerProperties>
#include <QToolButton>
#include <QVariantAnimation>
#include <qlayoutitem.h>

#include <fmt/format.h>

#include "common/common_types.h"
#include "common/fs/fs_util.h"
#include "common/fs/path_util.h"
#include "common/logging.h"
#include "core/core.h"
#include "core/file_sys/nup_writer.h"
#ifdef LICHII_NX_TOOLS
#include "phoenix/steam_shortcuts.h"
#include "phoenix/game/cartridge_viewer.h"
#include "phoenix/game/case_viewer.h"
#include "qt_common/game_list/case_art.h"
#include "qt_common/game_list/platform_override.h"
#include "phoenix/nx_tools.h"
#endif
#include "core/file_sys/patch_manager.h"
#include "core/file_sys/registered_cache.h"
#include "qt_common/config/uisettings.h"
#include "qt_common/game_list/game_list_p.h"
#include "qt_common/game_list/game_pictures.h"
#include "qt_common/game_list/model.h"
#include "qt_common/qt_common.h"
#include "qt_common/util/game.h"
#include "phoenix/game/carousel.h"
#include "phoenix/applets/qt_home_menu.h"
#include "phoenix/game/game_grid.h"
#include "phoenix/game/game_list.h"
#include "phoenix/game/game_tree.h"
#include "phoenix/game/paper_chrome.h"
#include "phoenix/game/search_field.h"
#include "phoenix/main_window.h"
#include "phoenix/shader_warm_dialog.h"
#include "phoenix/util/controller_navigation.h"
#include "phoenix/util/icon_search.h"
#include "phoenix/util/menu_sounds.h"
#include <QApplication>

GameList::GameList(FileSys::VirtualFilesystem vfs_, FileSys::ManualContentProvider* provider_,
                   PlayTime::PlayTimeManager& play_time_manager_, Core::System& system_,
                   MainWindow* parent)
    : QWidget{parent}, vfs{std::move(vfs_)}, provider{provider_},
      play_time_manager{play_time_manager_}, system{system_} {

    this->main_window = parent;
    layout = new QVBoxLayout;
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    setLayout(layout);

    item_model = new GameListModel(vfs, provider, play_time_manager, system, this);

    SetupViews();

    // Hovering a game: the click, and its music a moment later. The mouse doesn't change the
    // picked game until a click, so hovering is what pointer users hear (the click below only
    // follows keyboard and controller moves). Per row: moving across a row's columns is one game.
    class HoverSounds final : public QObject {
    public:
        HoverSounds(QAbstractItemView* view_, QObject* parent) : QObject{parent}, view{view_} {}

    protected:
        bool eventFilter(QObject*, QEvent* event) override {
            if (event->type() == QEvent::MouseMove) {
                const QModelIndex index =
                    view->indexAt(static_cast<QMouseEvent*>(event)->position().toPoint())
                        .siblingAtColumn(0);
                const u64 program_id = index.data(GameListItemPath::ProgramIdRole).toULongLong();
                if (!index.isValid() || program_id == 0) {
                    last = QPersistentModelIndex{};
                } else if (index != QModelIndex(last)) {
                    last = index;
                    MenuSounds::Click();
                    MenuSounds::SelectGame(
                        index.data(GameListItemPath::FullPathRole).toString().toStdString(),
                        program_id);
                }
            } else if (event->type() == QEvent::Leave) {
                last = QPersistentModelIndex{};
                // Back to the picked game's music.
                const QModelIndex current = view->currentIndex().siblingAtColumn(0);
                const u64 program_id = current.data(GameListItemPath::ProgramIdRole).toULongLong();
                if (program_id != 0) {
                    MenuSounds::SelectGame(
                        current.data(GameListItemPath::FullPathRole).toString().toStdString(),
                        program_id);
                }
            }
            return false;
        }

    private:
        QAbstractItemView* view;
        QPersistentModelIndex last;
    };
    for (QAbstractItemView* const view :
         {static_cast<QAbstractItemView*>(tree_view), static_cast<QAbstractItemView*>(grid_view),
          static_cast<QAbstractItemView*>(carousel_view)}) {
        view->viewport()->setMouseTracking(true);
        view->viewport()->installEventFilter(new HoverSounds(view, view));
    }

    // A soft click when the picked game changes (not while typing in the search field, nor
    // when a list is first filled).
    for (QAbstractItemView* const view :
         {static_cast<QAbstractItemView*>(tree_view), static_cast<QAbstractItemView*>(grid_view),
          static_cast<QAbstractItemView*>(carousel_view)}) {
        connect(view->selectionModel(), &QItemSelectionModel::currentChanged, this,
                [this, view](const QModelIndex& current, const QModelIndex& previous) {
                    if (view == m_currentView) {
                        emit SelectedGameChanged(current);
                    }
                    // The picked game's own music (from its files) fades in.
                    if (current.isValid() && view->isVisible()) {
                        const u64 program_id =
                            current.data(GameListItemPath::ProgramIdRole).toULongLong();
                        const QString path =
                            current.data(GameListItemPath::FullPathRole).toString();
                        if (program_id != 0 && !path.isEmpty()) {
                            MenuSounds::SelectGame(path.toStdString(), program_id);
                        }
                    }
                    if (!current.isValid() || !previous.isValid() || !view->isVisible()) {
                        return;
                    }
                    const QWidget* const focus = QApplication::focusWidget();
                    if (search_field != nullptr && focus != nullptr &&
                        search_field->isAncestorOf(focus)) {
                        return;
                    }
                    MenuSounds::Click();
                });
    }

    search_field = new GameListSearchField(this);
    layout->addWidget(search_field);
    connect(search_field, &GameListSearchField::FilterTextChanged, this,
            [this](const QString& text) {
                if (grid_view != nullptr && grid_view->Chrome() != nullptr) {
                    grid_view->Chrome()->SetSearchText(text);
                }
                if (tree_view != nullptr && tree_view->Chrome() != nullptr) {
                    tree_view->Chrome()->SetSearchText(text);
                }
            });

    controller_navigation = new ControllerNavigation(system.HIDCore(), this);

    SetupScrollAnimation();

    connect(tree_view, &QTreeView::activated, this, &GameList::ValidateEntry);
    connect(tree_view, &QTreeView::customContextMenuRequested, this, &GameList::PopupContextMenu);

    connect(grid_view, &QListView::activated, this, &GameList::ValidateEntry);
    connect(grid_view, &QListView::customContextMenuRequested, this, &GameList::PopupContextMenu);
    connect(grid_view, &GameGrid::CartridgeOpenRequested, this, &GameList::OpenCartridge);

    connect(carousel_view, &QListView::activated, this, &GameList::ValidateEntry);
    connect(carousel_view, &QListView::customContextMenuRequested, this, &GameList::PopupContextMenu);

    connect(controller_navigation, &ControllerNavigation::TriggerKeyboardEvent, this,
            [this](Qt::Key key) {
                if (system.IsPoweredOn()) {
                    return;
                }
                if (game_list_mode == Settings::GameListMode::Switch2View) {
                    return; // the HOME view reads the controller itself
                }
                if (!this->isActiveWindow()) {
                    return;
                }
                MenuSounds::Click();
                QKeyEvent* event = new QKeyEvent(QEvent::KeyPress, key, Qt::NoModifier);
                QCoreApplication::postEvent(m_currentView, event);
            });

    connect(item_model, &GameListModel::PopulatingCompleted, this,
            &GameList::OnPopulatingCompleted);

    connect(item_model, &GameListModel::ShowList, this, &GameList::ShowList);
    connect(item_model, &GameListModel::SaveConfig, this, &GameList::SaveConfig);
    connect(item_model, &GameListModel::PopulatingStarted, this, &GameList::OnPopulate);

    // The grid and the carousel report theirs from OnTextChanged.
    connect(tree_view, &GameTree::FilterResultReady, search_field,
            [this](int visible, int total) { search_field->setFilterResult(visible, total); });

    qRegisterMetaType<QList<QStandardItem*>>("QList<QStandardItem*>");

    ResetViewMode();
}

void GameList::SetNupConversionRunning(bool running) {
    nup_conversion_running = running;
}

void GameList::SetNxToolRunning(bool running) {
    nx_tool_running = running;
}

GameList::~GameList() {
    picture_cancel->store(true); // the picture search stops at its next game
    UnloadController();
}

void GameList::ForEachGameItem(const std::function<void(GameListItemPath&)>& visit) {
    const std::function<void(QStandardItem*)> walk = [&](QStandardItem* parent) {
        for (int row = 0; row < parent->rowCount(); ++row) {
            QStandardItem* const item = parent->child(row, 0);
            if (item == nullptr) {
                continue;
            }
            if (item->data(GameListItem::TypeRole).value<GameListItemType>() ==
                GameListItemType::Game) {
                visit(*static_cast<GameListItemPath*>(item));
            } else if (item->hasChildren()) {
                walk(item);
            }
        }
    };
    walk(item_model->invisibleRootItem());
}

namespace {

/// A game or file name reduced to its letters and digits, without the edition suffix, so
/// "The Legend of Zelda꞉ Ocarina of Time - Nintendo Switch 2 Edition" and the game's own title
/// compare equal.
QString PictureKey(QString name) {
    name = name.toLower();
    for (const char* const suffix : {"nintendo switch 2 edition", "switch 2 edition"}) {
        name.remove(QLatin1String(suffix));
    }
    QString key;
    for (const QChar ch : name) {
        if (ch.isLetterOrNumber()) {
            key.append(ch);
        }
    }
    return key;
}

/// The player's own icon pack: pictures named after their games, in <user dir>/icon_pack or in
/// icon_pack next to the program. Key to file.
std::vector<std::pair<QString, QString>> ListIconPack() {
    std::vector<std::pair<QString, QString>> pack;
    const QString user_dir = QString::fromStdString(Common::FS::PathToUTF8String(
        Common::FS::GetEdenPath(Common::FS::EdenPath::EdenDir) / "icon_pack"));
    QStringList folders{
        user_dir, QString{QCoreApplication::applicationDirPath() + QStringLiteral("/icon_pack")}};
    // An AppImage runs from a read-only mount: the folder next to the .AppImage file counts.
    if (const QString appimage = qEnvironmentVariable("APPIMAGE"); !appimage.isEmpty()) {
        folders.append(QFileInfo(appimage).absolutePath() + QStringLiteral("/icon_pack"));
    }
    // The pack built into the program comes last: the player's own pictures win.
    folders.append(QStringLiteral(":/icon_pack"));
    for (const QString& folder : folders) {
        const QDir dir{folder};
        for (const QFileInfo& file :
             dir.entryInfoList({QStringLiteral("*.png"), QStringLiteral("*.jpg"),
                                QStringLiteral("*.jpeg"), QStringLiteral("*.webp")},
                               QDir::Files)) {
            const QString key = PictureKey(file.completeBaseName());
            if (!key.isEmpty()) {
                pack.emplace_back(key, file.absoluteFilePath());
            }
        }
    }
    return pack;
}

/// The pack's picture for a game as a PNG, or nothing. An exact name wins; otherwise the
/// closest name that contains the game's or is contained in it ("Splatoon Raiders", "Raiders").
/// A Switch 1 game never takes a "Switch 2 Edition" picture; a Switch 2 game prefers one.
std::vector<u8> IconPackPicture(const std::vector<std::pair<QString, QString>>& pack,
                                const std::string& name, bool switch2) {
    const QString key = PictureKey(QString::fromStdString(name));
    if (key.isEmpty()) {
        return {};
    }
    const QString* file = nullptr;
    qsizetype best = 0;
    bool exact_edition = false;
    for (const auto& [pack_key, path] : pack) {
        const bool edition = CaseArt::IsSwitch2EditionName(QFileInfo(path).completeBaseName());
        if (edition && !switch2) {
            continue;
        }
        if (pack_key == key) {
            // An exact name: the Switch 2 Edition's for a Switch 2 game, else the first.
            if (file == nullptr || best != -1 || (switch2 && edition && !exact_edition)) {
                file = &path;
                best = -1;
                exact_edition = edition;
            }
            continue;
        }
        if (best == -1) {
            continue;
        }
        const qsizetype shorter = (std::min)(pack_key.size(), key.size());
        const qsizetype distance = (std::max)(pack_key.size(), key.size()) - shorter;
        if (shorter >= 5 && (pack_key.contains(key) || key.contains(pack_key)) &&
            (file == nullptr || distance < best)) {
            file = &path;
            best = distance;
        }
    }
    if (file == nullptr) {
        return {};
    }
    QImage image{*file};
    if (image.isNull()) {
        return {};
    }
    if (image.width() > 512 || image.height() > 512) {
        image = image.scaled(512, 512, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    QByteArray bytes;
    QBuffer buffer{&bytes};
    buffer.open(QIODevice::WriteOnly);
    if (!image.save(&buffer, "PNG")) {
        return {};
    }
    return std::vector<u8>(bytes.begin(), bytes.end());
}

} // Anonymous namespace

void GameList::StartPictureSearch() {
    if (picture_search_running) {
        return;
    }
    // The icon pack is the player's own files, so it is used even with the online search off.
    auto pack = ListIconPack();
    const bool online = UISettings::values.auto_game_pictures.GetValue();
    if (pack.empty() && !online) {
        return;
    }
    struct Wanted {
        u64 program_id;
        std::string name;
        bool online;  ///< The picture is looked up online
        bool picture; ///< It has no picture
        bool banner;  ///< It has no banner, and the list may have one
        bool case_art; ///< It has no case art, and PhoenixEmu's pack may have it
        bool switch2;  ///< Shown as a Switch 2 game, its Switch 2 Edition included (Switch
                       ///< Cabinet has only Switch 1 cases)
    };
    std::vector<Wanted> wanted;
    ForEachGameItem([&](GameListItemPath& item) {
        const u64 program_id = item.data(GameListItemPath::ProgramIdRole).toULongLong();
        const QString name = item.data(GameListItemPath::TitleRole).toString().trimmed();
        if (program_id == 0 || name.isEmpty() ||
            std::ranges::any_of(wanted, [&](const Wanted& w) { return w.program_id == program_id; })) {
            return;
        }
        const bool needs_picture = !item.data(GameListItemPath::HasPictureRole).toBool();
        const bool search =
            needs_picture && online && !QtCommon::GamePictures::RecentlyMissing(program_id);
        const bool banner = online &&
                            item.data(GameListItemPath::BannerRole).value<QPixmap>().isNull() &&
                            !QtCommon::GamePictures::BannerRecentlyMissing(program_id);
        const bool picture = needs_picture && (search || !pack.empty());
        const bool switch2 = item.data(GameListItemPath::Switch2Role).toBool();
        const bool case_art = online &&
                              item.data(GameListItemPath::CaseFrontRole).value<QPixmap>().isNull() &&
                              !CaseArt::PackRecentlyMissing(program_id, switch2);
        if (picture || banner || case_art) {
            wanted.push_back({program_id, name.toStdString(), search, picture, banner, case_art,
                              switch2});
        }
    });
    if (wanted.empty()) {
        return;
    }
    picture_search_running = true;
    LOG_INFO(Frontend, "Game pictures: looking up {} game(s) without one", wanted.size());
    // The worker holds no pointer to the list: results come back through a guarded call on the
    // UI thread, and the cancel flag stops it when the list goes away.
    QPointer<GameList> self{this};
    (void)QtConcurrent::run([self, wanted = std::move(wanted), pack = std::move(pack),
                             api_key = UISettings::values.steamgriddb_api_key.GetValue(),
                             cancel = picture_cancel] {
        const auto apply = [&self](u64 program_id, const std::vector<u8>& png) {
            QtCommon::GamePictures::Save(program_id, png);
            QMetaObject::invokeMethod(
                qApp,
                [self, program_id, png] {
                    if (self) {
                        self->ApplyPicture(program_id, png);
                    }
                },
                Qt::QueuedConnection);
        };
        // The icon pack first: it is local and quick.
        std::vector<Wanted> remaining;
        for (const Wanted& game : wanted) {
            if (cancel->load()) {
                break;
            }
            if (!game.picture) {
                continue;
            }
            const auto png = IconPackPicture(pack, game.name, game.switch2);
            if (!png.empty()) {
                LOG_INFO(Frontend, "Game pictures: icon pack has one for {:016X} ({})",
                         game.program_id, game.name);
                apply(game.program_id, png);
                QtCommon::GamePictures::MarkEdition(game.program_id, game.switch2);
            } else if (game.online) {
                remaining.push_back(game);
            }
        }
        // PhoenixEmu's list matches by title ID and needs no key; a player's own SteamGridDB key
        // also searches by name for games the list doesn't have.
        const bool want_banners =
            std::ranges::any_of(wanted, [](const Wanted& w) { return w.banner; });
        const auto list = (remaining.empty() && !want_banners) || cancel->load()
                              ? decltype(LoadGamePictureList(*cancel)){}
                              : LoadGamePictureList(*cancel);
        for (const auto& [program_id, name, search, picture, banner, case_art, switch2] : remaining) {
            if (cancel->load()) {
                break;
            }
            GamePictureLookup found;
            auto entry = list.find(program_id);
            if (entry == list.end()) {
                entry = list.find(program_id & ~u64{0xFFF}); // the base game of an update or DLC
            }
            if (entry != list.end()) {
                found.png = DownloadGamePicture(entry->second.url, *cancel);
            } else if (!api_key.empty()) {
                found = FindGamePictureAutomatically(name, program_id, api_key, *cancel);
            } else {
                found.nothing_found = !list.empty();
            }
            if (!found.png.empty()) {
                LOG_INFO(Frontend, "Game pictures: found one for {:016X} ({})", program_id, name);
                apply(program_id, found.png);
            } else if (found.nothing_found) {
                QtCommon::GamePictures::MarkMissing(program_id);
                LOG_INFO(Frontend, "Game pictures: none found for {:016X} ({})", program_id,
                         name);
            }
        }
        // Banners (wide pictures for the home background and the details panel), from the list.
        for (const Wanted& game : wanted) {
            if (cancel->load() || list.empty()) {
                break;
            }
            if (!game.banner) {
                continue;
            }
            auto entry = list.find(game.program_id);
            if (entry == list.end() || entry->second.hero.empty()) {
                entry = list.find(game.program_id & ~u64{0xFFF});
            }
            std::vector<u8> banner;
            if (entry != list.end() && !entry->second.hero.empty()) {
                banner = DownloadGameBanner(entry->second.hero, *cancel);
            }
            if (banner.empty()) {
                QtCommon::GamePictures::MarkBannerMissing(game.program_id);
                continue;
            }
            QtCommon::GamePictures::SaveBanner(game.program_id, banner);
            LOG_INFO(Frontend, "Game pictures: banner for {:016X} ({})", game.program_id,
                     game.name);
            QMetaObject::invokeMethod(
                qApp,
                [self, program_id = game.program_id, banner] {
                    if (self) {
                        self->ApplyBanner(program_id, banner);
                    }
                },
                Qt::QueuedConnection);
        }
        // Case art (covers, insides, spines, backs, banners) from PhoenixEmu's pack, a game at a
        // time; the list reads it once something new came.
        bool new_case_art = false;
        for (const Wanted& game : wanted) {
            if (cancel->load()) {
                break;
            }
            if (!game.case_art) {
                continue;
            }
            auto fetched = DownloadCaseArt(game.program_id, game.name, game.switch2, *cancel);
            if (fetched == CaseArtFetch::NotInPack && !game.switch2) {
                // Switch 1 cases PhoenixEmu's pack lacks: Switch Cabinet's scans.
                fetched = DownloadSwitchCabinetArt(game.program_id, game.name, *cancel);
            }
            switch (fetched) {
            case CaseArtFetch::Downloaded:
                new_case_art = true;
                break;
            case CaseArtFetch::NotInPack:
                CaseArt::MarkPackMissing(game.program_id, game.switch2);
                break;
            default:
                break;
            }
        }
        QMetaObject::invokeMethod(
            qApp,
            [self, new_case_art] {
                if (self) {
                    self->picture_search_running = false;
                    if (new_case_art) {
                        CaseArt::Reset();
                        self->RefreshGameDirectory();
                    }
                }
            },
            Qt::QueuedConnection);
    });
}

void GameList::OpenCase(const QModelIndex& game) {
    if (case_viewer == nullptr) {
        case_viewer = new CaseViewer(this);
        connect(case_viewer, &CaseViewer::PlayRequested, this, &GameList::ValidateEntry);
    }
    case_viewer->Open(game);
}

void GameList::OpenCartridge(const QModelIndex& game) {
    if (cartridge_viewer == nullptr) {
        cartridge_viewer = new CartridgeViewer(this);
        connect(cartridge_viewer, &CartridgeViewer::PlayRequested, this, &GameList::ValidateEntry);
    }
    cartridge_viewer->Open(game);
}

void GameList::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (case_viewer != nullptr && case_viewer->isVisible()) {
        case_viewer->setGeometry(rect());
    }
    if (cartridge_viewer != nullptr && cartridge_viewer->isVisible()) {
        cartridge_viewer->setGeometry(rect());
    }
}

void GameList::ApplyBanner(u64 program_id, const std::vector<u8>& banner) {
    ForEachGameItem([&](GameListItemPath& item) {
        if (item.data(GameListItemPath::ProgramIdRole).toULongLong() == program_id) {
            item.SetBanner(banner);
        }
    });
}

void GameList::ChooseBannerFile(u64 program_id) {
    const QString file = QFileDialog::getOpenFileName(
        this, tr("Choose a Banner"), {}, tr("Images (*.png *.jpg *.jpeg *.webp *.bmp)"));
    if (file.isEmpty()) {
        return;
    }
    SetBannerImage(program_id, QImage(file));
}

std::pair<QString, QPixmap> GameList::GameNameAndPicture(u64 program_id) {
    std::pair<QString, QPixmap> found;
    ForEachGameItem([&](GameListItemPath& item) {
        if (!found.first.isEmpty() ||
            item.data(GameListItemPath::ProgramIdRole).toULongLong() != program_id) {
            return;
        }
        found.first = item.data(GameListItemPath::TitleRole).toString();
        found.second = item.data(Qt::DecorationRole).value<QPixmap>();
    });
    return found;
}

bool GameList::SetBannerImage(u64 program_id, QImage image) {
    if (image.isNull()) {
        return false;
    }
    if (image.width() > 1920) {
        image = image.scaledToWidth(1920, Qt::SmoothTransformation);
    }
    QByteArray jpg;
    QBuffer buffer(&jpg);
    buffer.open(QIODevice::WriteOnly);
    image.convertToFormat(QImage::Format_RGB32).save(&buffer, "JPG", 90);
    const std::vector<u8> bytes(jpg.begin(), jpg.end());
    if (!QtCommon::GamePictures::SaveBanner(program_id, bytes)) {
        return false;
    }
    ApplyBanner(program_id, bytes);
    return true;
}

void GameList::ResetBanner(u64 program_id) {
    QtCommon::GamePictures::RemoveBanner(program_id);
    ApplyBanner(program_id, {});
    StartPictureSearch(); // the list's banner, if it has one
}

void GameList::ApplyPicture(u64 program_id, const std::vector<u8>& png) {
    ForEachGameItem([&](GameListItemPath& item) {
        if (item.data(GameListItemPath::ProgramIdRole).toULongLong() == program_id) {
            item.SetPicture(png);
        }
    });
    UpdateIconSizes();
}

std::string GameList::GamePathForProgramId(u64 program_id) {
    std::string found;
    if (program_id == 0) {
        return found;
    }
    ForEachGameItem([&](GameListItemPath& item) {
        if (found.empty() &&
            item.data(GameListItemPath::ProgramIdRole).toULongLong() == program_id) {
            found = item.data(GameListItemPath::FullPathRole).toString().toStdString();
        }
    });
    return found;
}

void GameList::FindPictureOnline(u64 program_id) {
    QString name;
    ForEachGameItem([&](GameListItemPath& item) {
        if (name.isEmpty() &&
            item.data(GameListItemPath::ProgramIdRole).toULongLong() == program_id) {
            name = item.data(GameListItemPath::TitleRole).toString();
        }
    });
    if (picture_search == nullptr) {
        picture_search = new IconSearch(this);
        connect(picture_search, &IconSearch::IconSelected, this,
                [this](const QByteArray& png, const QString&) {
                    const std::vector<u8> bytes(png.begin(), png.end());
                    if (picture_search_target != 0 &&
                        QtCommon::GamePictures::Save(picture_search_target, bytes)) {
                        ApplyPicture(picture_search_target, bytes);
                    }
                    // A key may have just been entered: look up the other games too.
                    StartPictureSearch();
                });
    }
    if (picture_search->IsRunning()) {
        return;
    }
    picture_search_target = program_id;
    picture_search->Start(name, program_id);
}

void GameList::ChoosePictureFile(u64 program_id) {
    const QString file = QFileDialog::getOpenFileName(
        this, tr("Choose a Picture"), {}, tr("Images (*.png *.jpg *.jpeg *.webp *.bmp)"));
    if (file.isEmpty()) {
        return;
    }
    QImage image(file);
    if (image.isNull()) {
        return;
    }
    image = image.scaled(256, 256, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    image = image.copy((image.width() - 256) / 2, (image.height() - 256) / 2, 256, 256);
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    const std::vector<u8> bytes(png.begin(), png.end());
    if (QtCommon::GamePictures::Save(program_id, bytes)) {
        ApplyPicture(program_id, bytes);
    }
}

void GameList::ResetPicture(u64 program_id) {
    QtCommon::GamePictures::Remove(program_id);
    // Reloading the list shows the game's own picture again, or looks one up.
    PopulateAsync(UISettings::values.game_dirs);
}

void GameList::SetupViews() {
    tree_view = new GameTree(this);
    grid_view = new GameGrid(this);
    carousel_view = new GameCarousel(this);

    tree_view->SetModel(item_model);
    grid_view->SetModel(item_model);
    carousel_view->SetModel(item_model);
    const auto open_game_settings = [this](const QModelIndex& game) {
        emit OpenPerGameGeneralRequested(
            game.data(GameListItemPath::FullPathRole).toString().toStdString());
    };
    const auto open_game_menu = [this](const QModelIndex& game, const QPoint& global_pos) {
        QMenu menu;
        AddGamePopup(menu, game.data(GameListItemPath::ProgramIdRole).toULongLong(),
                     game.data(GameListItemPath::FullPathRole).toString().toStdString());
        menu.exec(global_pos);
    };
    connect(carousel_view, &GameCarousel::AddDirectoryRequested, this, &GameList::AddDirectory);
    connect(carousel_view, &GameCarousel::UserMenuRequested, this, &GameList::UserMenuRequested);
    connect(carousel_view, &GameCarousel::CustomizeRequested, this, &GameList::CustomizeRequested);
    connect(carousel_view, &GameCarousel::CaseOpenRequested, this, &GameList::OpenCase);
    connect(carousel_view, &GameCarousel::CartridgeOpenRequested, this, &GameList::OpenCartridge);
    connect(carousel_view, &GameCarousel::GameSettingsRequested, this, open_game_settings);
    connect(carousel_view, &GameCarousel::GameMenuRequested, this, open_game_menu);
    connect(carousel_view, &GameCarousel::ListViewRequested, this, &GameList::ListViewRequested);
    connect(carousel_view, &GameCarousel::SettingsRequested, this, &GameList::SettingsRequested);
    // The Library has its search at the top: the bar under the games hides while it shows.
    connect(carousel_view, &GameCarousel::SearchTextChanged, this,
            [this](const QString& text) { search_field->setFilterText(text); });
    connect(carousel_view, &GameCarousel::LibraryShown, this, [this](bool shown) {
        search_field->setVisible(!shown && UISettings::values.show_filter_bar.GetValue());
    });
    connect(carousel_view, &GameCarousel::ControllersRequested, this,
            &GameList::ControllersRequested);

    // The Grid and List views carry the same Paper chrome as the Home Library: wire its
    // requests to the same actions.
    const auto wire_chrome = [this, &open_game_settings, &open_game_menu](
                                 PaperChrome* chrome, QAbstractItemView* view) {
        connect(chrome, &PaperChrome::AddDirectoryRequested, this, &GameList::AddDirectory);
        connect(chrome, &PaperChrome::UserMenuRequested, this, &GameList::UserMenuRequested);
        connect(chrome, &PaperChrome::CustomizeRequested, this, &GameList::CustomizeRequested);
        connect(chrome, &PaperChrome::ControllersRequested, this, &GameList::ControllersRequested);
        connect(chrome, &PaperChrome::GameSettingsRequested, this, open_game_settings);
        connect(chrome, &PaperChrome::GameMenuRequested, this, open_game_menu);
        connect(chrome, &PaperChrome::ListViewRequested, this, &GameList::ListViewRequested);
        connect(chrome, &PaperChrome::GridViewRequested, this, &GameList::GridViewRequested);
        connect(chrome, &PaperChrome::SettingsRequested, this, &GameList::SettingsRequested);
        connect(chrome, &PaperChrome::SearchTextChanged, this,
                [this](const QString& text) { search_field->setFilterText(text); });
        connect(chrome, &PaperChrome::PlayRequested, this,
                [this](const QModelIndex& game) { ValidateEntry(game); });
        connect(chrome, &PaperChrome::CardStyleChanged, view,
                [view] { view->viewport()->update(); });
    };
    wire_chrome(grid_view->Chrome(), grid_view);
    wire_chrome(tree_view->Chrome(), tree_view);

    // Switch 2 HOME View: the custom HOME Menu applet embedded as the game view.
    switch2_view = new QtHomeMenuDialog(system, item_model, this);
    switch2_view->SetEmbedded(true);
    switch2_view->setVisible(false);
    connect(switch2_view, &QtHomeMenuDialog::LaunchGameRequested, this,
            [this](const QString& file_path, u64 program_id) {
                emit GameChosen(file_path, program_id);
            });
    connect(switch2_view, &QtHomeMenuDialog::ToggleFavoriteRequested, this,
            [this](u64 program_id) { ToggleFavorite(program_id); });
    connect(switch2_view, &QtHomeMenuDialog::OpenFolderRequested, this,
            &GameList::OpenFolderRequested);
    connect(switch2_view, &QtHomeMenuDialog::ConfigureGameRequested, this,
            &GameList::OpenPerGameGeneralRequested);
    connect(switch2_view, &QtHomeMenuDialog::ConfigureEmulatorRequested, this,
            &GameList::SettingsRequested);
    connect(switch2_view, &QtHomeMenuDialog::ExitRequested, this,
            &GameList::HomeViewRequested);
}

void GameList::SetControllerCount(int count) {
    if (carousel_view != nullptr) {
        carousel_view->SetControllerCount(count);
    }
    if (grid_view != nullptr && grid_view->Chrome() != nullptr) {
        grid_view->Chrome()->SetControllerCount(count);
    }
    if (tree_view != nullptr && tree_view->Chrome() != nullptr) {
        tree_view->Chrome()->SetControllerCount(count);
    }
}

void GameList::SetControllerSummary(const QString& summary) {
    if (carousel_view != nullptr) {
        carousel_view->SetControllerSummary(summary);
    }
    if (grid_view != nullptr && grid_view->Chrome() != nullptr) {
        grid_view->Chrome()->SetControllerSummary(summary);
    }
    if (tree_view != nullptr && tree_view->Chrome() != nullptr) {
        tree_view->Chrome()->SetControllerSummary(summary);
    }
}

void GameList::SetSystemLine(const QString& line) {
    if (carousel_view != nullptr) {
        carousel_view->SetSystemLine(line);
    }
    if (grid_view != nullptr && grid_view->Chrome() != nullptr) {
        grid_view->Chrome()->SetSystemLine(line);
    }
    if (tree_view != nullptr && tree_view->Chrome() != nullptr) {
        tree_view->Chrome()->SetSystemLine(line);
    }
}

bool GameList::FocusLibrarySearch() {
    if (m_currentView == carousel_view) {
        return carousel_view != nullptr && carousel_view->FocusSearch();
    }
    if (m_currentView == grid_view) {
        return grid_view != nullptr && grid_view->Chrome() != nullptr &&
               grid_view->Chrome()->FocusSearch();
    }
    if (m_currentView == tree_view) {
        return tree_view != nullptr && tree_view->Chrome() != nullptr &&
               tree_view->Chrome()->FocusSearch();
    }
    return false;
}

void GameList::SetUserName(const QString& name) {
    if (carousel_view != nullptr) {
        carousel_view->SetUserName(name);
    }
    if (grid_view != nullptr && grid_view->Chrome() != nullptr) {
        grid_view->Chrome()->SetUserName(name);
    }
    if (tree_view != nullptr && tree_view->Chrome() != nullptr) {
        tree_view->Chrome()->SetUserName(name);
    }
}

QModelIndex GameList::GetFilterResult() const {
    if (m_isTreeMode) {
        return tree_view->GetFilterResult();
    }
    // The grid and the carousel show the games without folders, and filter alike. Only a sole
    // shown game is a result.
    QModelIndex result;
    for (int row = 0; row < item_model->rowCount(); ++row) {
        if (!grid_view->isRowHidden(row)) {
            if (result.isValid()) {
                return {};
            }
            result = item_model->index(row, 0);
        }
    }
    return result;
}

int GameList::GameCount() const {
    if (!m_isTreeMode) {
        return item_model->rowCount();
    }
    int games = 0;
    // The first row is Favorites and the last adds a directory; the rest are folders.
    for (int i = 1; i < item_model->rowCount() - 1; ++i) {
        games += item_model->item(i, 0)->rowCount();
    }
    return games;
}

void GameList::ClearFilter() {
    search_field->clear();
}

void GameList::SetFilterFocus() {
    if (m_currentView == grid_view && grid_view->Chrome() != nullptr) {
        grid_view->Chrome()->FocusSearch();
        return;
    }
    if (m_currentView == tree_view && tree_view->Chrome() != nullptr) {
        tree_view->Chrome()->FocusSearch();
        return;
    }
    if (item_model->rowCount() > 0) {
        search_field->setFocus();
    }
}

void GameList::SetFilterVisible(bool visibility) {
    const bool chrome_search = game_list_mode == Settings::GameListMode::GridView ||
                               game_list_mode == Settings::GameListMode::TreeView;
    search_field->setVisible(visibility && !chrome_search &&
                             game_list_mode != Settings::GameListMode::Switch2View);
}

bool GameList::IsEmpty() const {
    return item_model->IsEmpty();
}

void GameList::OnPopulate() {
    m_populating = true;
    m_currentView->setEnabled(false);

    switch (game_list_mode) {
    case Settings::GameListMode::TreeView:
        tree_view->UpdateColumnVisibility(item_model);
        break;
    case Settings::GameListMode::GridView:
        grid_view->UpdateIconSize();
        break;
    case Settings::GameListMode::CarouselView:
    case Settings::GameListMode::Switch2View:
        carousel_view->UpdateIconSize();
        break;
    }
}

void GameList::PopulateAsync(QVector<UISettings::GameDir>& game_dirs) {
    item_model->PopulateAsync(game_dirs);
}

void GameList::SetScanEnabled(bool enabled, bool stop_worker) {
    item_model->SetScanEnabled(enabled, stop_worker);
}

void GameList::SaveInterfaceLayout() {
    tree_view->SaveInterfaceLayout();
}

void GameList::LoadInterfaceLayout() {
    tree_view->LoadInterfaceLayout();
}

QStandardItemModel* GameList::GetModel() const {
    return item_model;
}

void GameList::UnloadController() {
    controller_navigation->UnloadController();
}

void GameList::ResetViewMode() {
    const auto mode = UISettings::values.game_list_mode.GetValue();
    game_list_mode = mode;

    if (m_currentView)
        layout->removeWidget(m_currentView);
    if (switch2_view != nullptr) {
        layout->removeWidget(switch2_view);
        switch2_view->setVisible(false);
    }
    const bool switch2_mode = mode == Settings::GameListMode::Switch2View;

    bool newTreeMode = false;

    switch (mode) {
    case Settings::GameListMode::TreeView:
        m_currentView = tree_view;
        newTreeMode = true;

        break;
    case Settings::GameListMode::GridView:
        m_currentView = grid_view;
        newTreeMode = false;

        break;
    case Settings::GameListMode::CarouselView:
    case Settings::GameListMode::Switch2View:
        // The HOME view draws itself; the carousel stays behind it (hidden) as the selection
        // and flat model holder.
        m_currentView = carousel_view;
        newTreeMode = false;

        break;
    default:
        UNREACHABLE();
    }

    tree_view->setVisible(false);
    grid_view->setVisible(false);
    carousel_view->setVisible(false);

    tree_view->setEnabled(false);
    grid_view->setEnabled(false);
    carousel_view->setEnabled(false);

    m_currentView->setVisible(!switch2_mode);
    // MainWindow switches the view right after starting the first populate; keep it disabled
    // until that finishes, as OnPopulate does for every other populate.
    m_currentView->setEnabled(!m_populating);
    if (switch2_mode) {
        layout->insertWidget(0, switch2_view);
        search_field->setVisible(false);
        switch2_view->setVisible(true);
        switch2_view->setFocus();
    } else {
        layout->insertWidget(0, m_currentView);
        // The Grid and List views have the Paper chrome's search pill at the top, as the
        // Home Library does: the bar under the games hides there.
        const bool chrome_search = mode == Settings::GameListMode::GridView ||
                                   mode == Settings::GameListMode::TreeView;
        search_field->setVisible(!chrome_search &&
                                 UISettings::values.show_filter_bar.GetValue());
    }
    if (mode == Settings::GameListMode::GridView && grid_view->Chrome() != nullptr) {
        grid_view->UpdateIconSize();
        grid_view->Chrome()->SetSearchText(search_field->filterText());
        grid_view->Chrome()->SetSelectedGame(grid_view->currentIndex());
    } else if (mode == Settings::GameListMode::TreeView && tree_view->Chrome() != nullptr) {
        tree_view->Chrome()->SetSearchText(search_field->filterText());
        tree_view->Chrome()->SetSelectedGame(tree_view->currentIndex());
    }
    emit SelectedGameChanged(m_currentView->selectionModel() != nullptr
                                 ? m_currentView->selectionModel()->currentIndex()
                                 : QModelIndex{});

    auto view = m_currentView->viewport();
    view->installEventFilter(this);

    view->grabGesture(Qt::SwipeGesture);
    view->grabGesture(Qt::PanGesture);

    QScroller::grabGesture(view, QScroller::LeftMouseButtonGesture);

    auto scroller = QScroller::scroller(view);
    QScrollerProperties props;
    props.setScrollMetric(QScrollerProperties::HorizontalOvershootPolicy,
                          QScrollerProperties::OvershootAlwaysOff);
    props.setScrollMetric(QScrollerProperties::VerticalOvershootPolicy,
                          QScrollerProperties::OvershootAlwaysOff);
    scroller->setScrollerProperties(props);

    if (m_isTreeMode != newTreeMode) {
        m_isTreeMode = newTreeMode;
        item_model->SetFlat(!m_isTreeMode);
        if (!UISettings::values.game_dirs.empty()) {
            item_model->PopulateAsync(UISettings::values.game_dirs);
        }
    }
}

void GameList::OnTextChanged(const QString& new_text) {
    const QString edit_filter_text = new_text.toLower();

    if (m_isTreeMode) {
        tree_view->ApplyFilter(edit_filter_text, item_model);
    } else {
        // Both views show the same flat list, and either can be switched to.
        const int shown = grid_view->ApplyFilter(edit_filter_text, item_model);
        carousel_view->ApplyFilter(edit_filter_text, item_model);
        search_field->setFilterResult(shown, GameCount());
    }
}

void GameList::SetPlatformFilter(u32 platform) {
    UISettings::values.library_platform = platform;
    OnTextChanged(search_field->filterText());
    // The picked game may be one the tab hides: pick the first one still shown.
    if (m_currentView == carousel_view) {
        carousel_view->EnsureVisiblePick();
    }
}

void GameList::OnFilterCloseClicked() {
    main_window->filterBarSetChecked(false);
}

void GameList::OnPopulatingCompleted(const QStringList& watch_list) {
    emit ShowList(!item_model->IsEmpty());
    StartPictureSearch();

    // favorites row
    if (m_isTreeMode) {
        tree_view->setRowHidden(0, item_model->invisibleRootItem()->index(),
                                UISettings::values.favorited_ids.size() == 0);
        tree_view->setExpanded(item_model->invisibleRootItem()->child(0)->index(),
                               UISettings::values.favorites_expanded.GetValue());
    }

    // restore collapsed/expanded flags
    if (m_isTreeMode) {
        const auto* root = item_model->invisibleRootItem();
        for (int i = 1; i < root->rowCount() - 1; ++i) {
            const auto* dir_item = root->child(i);
            const auto type = dir_item->data(GameListItem::TypeRole).value<GameListItemType>();
            if (type == GameListItemType::CustomDir || type == GameListItemType::SdmcDir ||
                type == GameListItemType::UserNandDir || type == GameListItemType::SysNandDir) {
                const int dir_index = dir_item->data(GameListDir::GameDirRole).toInt();
                if (dir_index >= 0 && dir_index < UISettings::values.game_dirs.size()) {
                    tree_view->setExpanded(dir_item->index(),
                                           UISettings::values.game_dirs[dir_index].expanded);
                }
            }
        }
    }

    // Watcher updates
    auto* watcher = item_model->GetWatcher();
    auto current_watch_list = watcher->directories();

    constexpr qsizetype LIMIT_WATCH_DIRECTORIES = 5000;
    constexpr int SLICE_SIZE = 25;

    QStringList to_remove, to_add;

    const auto slice = [&](const QStringList& list, std::function<void(const QStringList&)> callback) {
        const int len = (std::min)(list.size(), LIMIT_WATCH_DIRECTORIES);
        for (int i = 0; i < len; i += SLICE_SIZE) {
            auto chunk = list.mid(i, SLICE_SIZE);
            if (!chunk.isEmpty()) {
                callback(chunk);
            }
        }
    };

    // remove any paths not in the new watch list
    for (const auto& path : std::as_const(current_watch_list)) {
        if (!watch_list.contains(path)) {
            to_remove.emplaceBack(path);
        }
    }

    slice(to_remove, [watcher](const QStringList& chunk) { watcher->removePaths(chunk); });

    // add any paths not in the old watch list
    for (const auto& path : std::as_const(watch_list)) {
        if (!current_watch_list.contains(path)) {
            to_add.emplaceBack(path);
        }
    }

    slice(to_add, [watcher](const QStringList& chunk) { watcher->addPaths(chunk); });

    m_populating = false;
    m_currentView->setEnabled(true);

    const int children_total = GameCount();

    search_field->setFilterResult(children_total, children_total);
    if (children_total > 0 && game_list_mode != Settings::GameListMode::Switch2View) {
        search_field->setFocus();
    }

    // TODO: carousel/grid impl.
    item_model->sort(tree_view->header()->sortIndicatorSection(),
                     tree_view->header()->sortIndicatorOrder());

    // A repopulate (a directory removed, deep scan toggled) replaces the rows: apply the search
    // text the user still has typed to them.
    if (!search_field->filterText().isEmpty() || UISettings::values.library_platform.GetValue() != 0) {
        OnTextChanged(search_field->filterText());
    }

    emit PopulatingCompleted();
}

void GameList::RefreshGameDirectory() {
    item_model->RefreshGameDirectory();
}

void GameList::RefreshExternalContent() {
    item_model->RefreshExternalContent();
}

void GameList::UpdateIconSizes() {
    switch (game_list_mode) {
    case Settings::GameListMode::GridView:
        grid_view->UpdateIconSize();
        break;
    case Settings::GameListMode::CarouselView:
    case Settings::GameListMode::Switch2View:
        carousel_view->UpdateIconSize();
        break;
    case Settings::GameListMode::TreeView:
        break;
    }
}

void GameList::ValidateEntry(const QModelIndex& item) {
    // Qt can activate a current row the search has hidden.
    const bool hidden = m_isTreeMode ? tree_view->isRowHidden(item.row(), item.parent())
                                     : grid_view->isRowHidden(item.row());
    if (hidden) {
        return;
    }
    const auto selected = item.sibling(item.row(), 0);

    switch (selected.data(GameListItem::TypeRole).value<GameListItemType>()) {
    case GameListItemType::Game: {
        const QString file_path = selected.data(GameListItemPath::FullPathRole).toString();
        if (file_path.isEmpty())
            return;
        const QFileInfo file_info(file_path);
        if (!file_info.exists())
            return;

        if (file_info.isDir()) {
            const QDir dir{file_path};
            const QStringList matching_main = dir.entryList({QStringLiteral("main")}, QDir::Files);
            if (matching_main.size() == 1) {
                emit GameChosen(dir.path() + QDir::separator() + matching_main[0]);
            }
            return;
        }

        const auto title_id = selected.data(GameListItemPath::ProgramIdRole).toULongLong();

        search_field->clear();
        emit GameChosen(file_path, title_id);
        break;
    }
    case GameListItemType::AddDir:
        emit AddDirectory();
        break;
    default:
        break;
    }
}

void GameList::ToggleFavorite(u64 program_id) {
    item_model->ToggleFavorite(program_id);

    if (UISettings::values.favorited_ids.contains(program_id)) {
        tree_view->setRowHidden(0, item_model->invisibleRootItem()->index(),
                                !search_field->filterText().isEmpty());
        item_model->sort(tree_view->header()->sortIndicatorSection(),
                         tree_view->header()->sortIndicatorOrder());
    } else {
        if (UISettings::values.favorited_ids.size() == 0) {
            tree_view->setRowHidden(0, item_model->invisibleRootItem()->index(), true);
        }
    }
}

void GameList::PopupContextMenu(const QPoint& menu_location) {
    QModelIndex item = m_currentView->indexAt(menu_location);
    if (!item.isValid()) {
        if (m_isTreeMode)
            return;

        QMenu blank_menu;
        QAction* addGameDirAction = blank_menu.addAction(tr("&Add New Game Directory"));

        connect(addGameDirAction, &QAction::triggered, this, &GameList::AddDirectory);
        blank_menu.exec(m_currentView->viewport()->mapToGlobal(menu_location));
        return;
    }

    const auto selected = item.sibling(item.row(), 0);
    QMenu context_menu;
    switch (selected.data(GameListItem::TypeRole).value<GameListItemType>()) {
    case GameListItemType::Game:
        AddGamePopup(context_menu, selected.data(GameListItemPath::ProgramIdRole).toULongLong(),
                     selected.data(GameListItemPath::FullPathRole).toString().toStdString());
        break;
    case GameListItemType::CustomDir:
        AddPermDirPopup(context_menu, selected);
        AddCustomDirPopup(context_menu, selected);
        break;
    case GameListItemType::SdmcDir:
    case GameListItemType::UserNandDir:
    case GameListItemType::SysNandDir:
        AddPermDirPopup(context_menu, selected);
        break;
    case GameListItemType::Favorites:
        AddFavoritesPopup(context_menu);
        break;
    default:
        break;
    }
    context_menu.exec(m_currentView->viewport()->mapToGlobal(menu_location));
}

QModelIndex GameList::SelectedGame() const {
    if (m_currentView == nullptr || m_currentView->selectionModel() == nullptr) {
        return {};
    }
    return m_currentView->selectionModel()->currentIndex();
}

void GameList::ShowGameMenu(const QModelIndex& game, const QPoint& global_pos) {
    if (!game.isValid()) {
        return;
    }
    const auto selected = game.sibling(game.row(), 0);
    if (selected.data(GameListItem::TypeRole).value<GameListItemType>() != GameListItemType::Game) {
        return;
    }
    QMenu context_menu;
    AddGamePopup(context_menu, selected.data(GameListItemPath::ProgramIdRole).toULongLong(),
                 selected.data(GameListItemPath::FullPathRole).toString().toStdString());
    context_menu.exec(global_pos);
}

void GameList::SetReportableProgramId(u64 program_id) {
    reportable_program_id = program_id;
}

void GameList::AddGamePopup(QMenu& context_menu, u64 program_id, const std::string& path) {
    // TODO(crueter): Refactor this and make it less bad
    QAction* favorite = context_menu.addAction(tr("Favorite"));
    context_menu.addSeparator();
    QAction* start_game = context_menu.addAction(tr("Start Game"));
    QAction* start_game_global =
        context_menu.addAction(tr("Start Game without Custom Configuration"));
    // The game's case and cartridge up close (CaseViewer, CartridgeViewer), from any view.
    QAction* open_case = context_menu.addAction(tr("Open Case"));
    QAction* look_at_cartridge = context_menu.addAction(tr("Turn Over Cartridge"));
    context_menu.addSeparator();
    QAction* open_save_location = context_menu.addAction(tr("Open Save Data Location"));
    QAction* open_mod_location = context_menu.addAction(tr("Open Mod Data Location"));
    QAction* open_transferable_shader_cache =
        context_menu.addAction(tr("Open Transferable Pipeline Cache"));
    const bool has_shader_warm = ShaderWarmFilesExist(program_id);
    QAction* prepare_shaders = context_menu.addAction(
        has_shader_warm ? tr("Rebuild Shader Precache") : tr("Build Shader Precache"));
    QAction* delete_shader_warm = nullptr;
    if (has_shader_warm) {
        delete_shader_warm = context_menu.addAction(tr("Delete Shader Precache"));
    }
    // A shader recipe is what Ocarina of Time ships with: a list of pipelines to build before
    // play. One is recorded from this player's own pipeline cache, or added from a file.
    QMenu* const recipe_menu = context_menu.addMenu(tr("Shader Recipe"));
    recipe_menu->menuAction()->setVisible(program_id != 0);
    connect(recipe_menu->addAction(tr("Manage Shaders & Recipes...")), &QAction::triggered, this,
            [this, program_id] { emit ManageShaderRecipesRequested(program_id); });
    recipe_menu->addSeparator();
    connect(recipe_menu->addAction(tr("Record from My Play and Start Game...")), &QAction::triggered,
            this, [this, program_id, path] {
                const QString file = QFileDialog::getSaveFileName(
                    this, tr("Save Shader Recipe"),
                    QStringLiteral("%1.nx2recipe").arg(program_id, 16, 16, QLatin1Char('0')).toUpper(),
                    tr("Shader recipes (*.nx2recipe)"));
                if (file.isEmpty()) {
                    return;
                }
                QMessageBox::information(
                    this, tr("Shader Recipe"),
                    tr("The game starts now and the recipe is written while it loads, from the "
                       "shaders PhoenixEmu saved while you played it before. The more of the game "
                       "you have played, the more the recipe covers.\n\nShare the file: anyone "
                       "with the same game can add it with Shader Recipe > Add a Recipe File."));
                // Read by the pipeline cache as the game loads; cleared when the game stops.
                qputenv("PHOENIXEMU_MAKE_RECIPE", QDir::toNativeSeparators(file).toUtf8());
                qApp->setProperty("phoenix_recipe_requested", true);
                emit BootGame(QString::fromStdString(path), StartGameType::Normal);
            });
    connect(recipe_menu->addAction(tr("Add a Recipe File...")), &QAction::triggered, this,
            [this, program_id] {
                const QString file = QFileDialog::getOpenFileName(
                    this, tr("Add a Shader Recipe"), {}, tr("Shader recipes (*.nx2recipe)"));
                if (file.isEmpty()) {
                    return;
                }
                const auto folder = Common::FS::GetEdenPath(Common::FS::EdenPath::ShaderDir) /
                                    fmt::format("{:016x}", program_id);
                std::error_code ec;
                std::filesystem::create_directories(folder, ec);
                const QString target =
                    QDir(QString::fromStdString(Common::FS::PathToUTF8String(folder)))
                        .filePath(QFileInfo(file).fileName());
                QFile::remove(target);
                if (QFile::copy(file, target)) {
                    QMessageBox::information(
                        this, tr("Shader Recipe"),
                        tr("Added. Its shaders are built the next time the game loads (with "
                           "the shader precache on)."));
                } else {
                    QMessageBox::warning(this, tr("Shader Recipe"),
                                         tr("The file could not be copied."));
                }
            });
    QAction* ryujinx = context_menu.addAction(tr("Link to Ryujinx"));
    context_menu.addSeparator();
    QMenu* remove_menu = context_menu.addMenu(tr("Remove"));
    QAction* remove_update = remove_menu->addAction(tr("Remove Installed Update"));
    QAction* remove_dlc = remove_menu->addAction(tr("Remove All Installed DLC"));
    QAction* remove_custom_config = remove_menu->addAction(tr("Remove Custom Configuration"));
    QAction* remove_cache_storage = remove_menu->addAction(tr("Remove Cache Storage"));
    QAction* remove_gl_shader_cache = remove_menu->addAction(tr("Remove OpenGL Pipeline Cache"));
    QAction* remove_vk_shader_cache = remove_menu->addAction(tr("Remove Vulkan Pipeline Cache"));
    remove_menu->addSeparator();
    QAction* remove_shader_cache = remove_menu->addAction(tr("Remove All Pipeline Caches"));
    QAction* remove_all_content = remove_menu->addAction(tr("Remove All Installed Contents"));
    QMenu* play_time_menu = context_menu.addMenu(tr("Manage Play Time"));
    QAction* set_play_time = play_time_menu->addAction(tr("Edit Play Time Data"));
    QAction* remove_play_time_data = play_time_menu->addAction(tr("Remove Play Time Data"));
    const bool is_nup_archive =
        !FileSys::Nup::DumpRootFromMain(path) &&
        QString::fromStdString(path).endsWith(QStringLiteral(".nup"), Qt::CaseInsensitive);
    // Music extraction reads the Alto-family Sound tree straight out of a NUP archive or a
    // loose dump; other content types (installed NSPs, XCI) are not supported.
    QAction* extract_music = nullptr;
    if (is_nup_archive || FileSys::Nup::DumpRootFromMain(path)) {
        extract_music = context_menu.addAction(tr("Dump Audio..."));
        extract_music->setEnabled(!nup_conversion_running);
        connect(extract_music, &QAction::triggered, this,
                [this, path]() { emit ExtractMusicRequested(path); });
    }
    QAction* extract_nup = nullptr;
    if (is_nup_archive) {
        extract_nup = context_menu.addAction(tr("Dump NUP..."));
        extract_nup->setEnabled(!nup_conversion_running);
    }
    QMenu* dump_romfs_menu = context_menu.addMenu(tr("Dump RomFS"));
    QAction* dump_romfs = dump_romfs_menu->addAction(tr("Dump RomFS"));
    QAction* dump_romfs_sdmc = dump_romfs_menu->addAction(tr("Dump RomFS to SDMC"));
    QAction* verify_integrity = context_menu.addAction(tr("Verify Integrity"));
    QAction* copy_tid = context_menu.addAction(tr("Copy Title ID to Clipboard"));
    QAction* convert_nup = nullptr;
    if (FileSys::Nup::DumpRootFromMain(
            std::filesystem::path{Common::FS::ToU8String(path)})) {
        convert_nup = context_menu.addAction(tr("Convert to NUP..."));
        convert_nup->setEnabled(!nup_conversion_running);
    }
    QAction* convert_nx = nullptr;
    QAction* add_to_nx = nullptr;
    QAction* remove_from_nx = nullptr;
    QAction* edit_nx_metadata = nullptr;
#ifdef LICHII_NX_TOOLS
    if (NxTools::CanConvert(path)) {
        convert_nx = context_menu.addAction(tr("Convert to NX..."));
        convert_nx->setEnabled(!nx_tool_running);
    }
    if (NxTools::IsNxArchive(path)) {
        QMenu* nx_menu = context_menu.addMenu(tr("Manage NX Archive"));
        add_to_nx = nx_menu->addAction(tr("Add Update or DLC..."));
        remove_from_nx = nx_menu->addAction(tr("Remove Update or DLC..."));
        nx_menu->addSeparator();
        edit_nx_metadata = nx_menu->addAction(tr("Edit Title and Icon..."));
        nx_menu->setEnabled(!nx_tool_running);
    }
#endif
#if !defined(__APPLE__)
    QMenu* shortcut_menu = context_menu.addMenu(tr("Create Shortcut"));
    QAction* create_desktop_shortcut = shortcut_menu->addAction(tr("Add to Desktop"));
    QAction* create_applications_menu_shortcut =
        shortcut_menu->addAction(tr("Add to Applications Menu"));
    // As a non-Steam game, after Triforce Setup's Add to Steam.
    const bool in_steam = SteamShortcuts::IsAdded(path);
    QAction* const steam_shortcut =
        shortcut_menu->addAction(in_steam ? tr("Remove from Steam") : tr("Add to Steam"));
    steam_shortcut->setEnabled(in_steam || !SteamShortcuts::FindSteam().empty());
    if (!steam_shortcut->isEnabled()) {
        steam_shortcut->setToolTip(tr("Steam was not found on this PC"));
    }
#endif
    context_menu.addSeparator();
    QAction* edit_nup = nullptr;
    if (is_nup_archive) {
        edit_nup = context_menu.addAction(tr("Edit NUP Metadata..."));
        edit_nup->setEnabled(!nup_conversion_running);
    }
    QAction* properties = context_menu.addAction(tr("Configure Game"));
    if (program_id != 0) {
        connect(context_menu.addAction(tr("Find Mods...")), &QAction::triggered, this,
                [this, program_id, path] { emit ModStoreRequested(program_id, path); });
    }
    if (program_id != 0) {
        QMenu* picture_menu = context_menu.addMenu(tr("Game Picture"));
        connect(picture_menu->addAction(tr("Find Picture Online...")), &QAction::triggered, this,
                [this, program_id] { FindPictureOnline(program_id); });
        connect(picture_menu->addAction(tr("Choose Picture File...")), &QAction::triggered, this,
                [this, program_id] { ChoosePictureFile(program_id); });
        QAction* reset_picture = picture_menu->addAction(tr("Reset Picture"));
        reset_picture->setEnabled(
            std::filesystem::exists(QtCommon::GamePictures::PicturePath(program_id)));
        connect(reset_picture, &QAction::triggered, this,
                [this, program_id] { ResetPicture(program_id); });
        picture_menu->addSeparator();
        connect(picture_menu->addAction(tr("Choose Banner File...")), &QAction::triggered, this,
                [this, program_id] { ChooseBannerFile(program_id); });
        QAction* reset_banner = picture_menu->addAction(tr("Reset Banner"));
        reset_banner->setEnabled(
            std::filesystem::exists(QtCommon::GamePictures::BannerPath(program_id)));
        connect(reset_banner, &QAction::triggered, this,
                [this, program_id] { ResetBanner(program_id); });
        // Switch 1 or Switch 2: PhoenixEmu tells by the game, its update, its upgrade pack and
        // its mods; this is for an edition it can't tell apart.
        picture_menu->addSeparator();
        QMenu* const platform_menu = picture_menu->addMenu(tr("Show As"));
        auto* const platform_group = new QActionGroup(platform_menu);
        const auto current = PlatformOverride::Get(program_id);
        const QString why = [&] {
            QString found;
            ForEachGameItem([&](GameListItemPath& item) {
                if (item.data(GameListItemPath::ProgramIdRole).toULongLong() == program_id) {
                    found = item.data(GameListItemPath::Switch2EditionRole).toString();
                }
            });
            return found;
        }();
        for (const auto& [choice, label] :
             {std::pair{PlatformOverride::Choice::Automatic,
                        why.isEmpty() ? tr("Automatic")
                                      : tr("Automatic (Switch 2 Edition: %1)").arg(why)},
              std::pair{PlatformOverride::Choice::Switch1, tr("Switch 1 Game")},
              std::pair{PlatformOverride::Choice::Switch2, tr("Switch 2 Game")}}) {
            QAction* const action = platform_menu->addAction(label);
            action->setCheckable(true);
            action->setChecked(choice == current);
            platform_group->addAction(action);
            connect(action, &QAction::triggered, this, [this, program_id, choice] {
                PlatformOverride::Set(program_id, choice);
                CaseArt::Reset();
                RefreshGameDirectory();
            });
        }
    }
    // Compatibility reports go to the upstream project's website, which doesn't take PhoenixEmu
    // builds: the entry is hidden.
    constexpr bool compatibility_reports = false;
    if (compatibility_reports && program_id != 0 && program_id == reportable_program_id) {
        auto* report = context_menu.addAction(tr("Submit compatibility report…"));
        connect(report, &QAction::triggered, this,
                [this, program_id] { emit ReportCompatibilityRequested(program_id); });
    }

    favorite->setVisible(program_id != 0);
    favorite->setCheckable(true);
    favorite->setChecked(UISettings::values.favorited_ids.contains(program_id));
    open_save_location->setVisible(program_id != 0);
    open_mod_location->setVisible(program_id != 0);
    open_transferable_shader_cache->setVisible(program_id != 0);
    prepare_shaders->setVisible(program_id != 0);
    remove_update->setVisible(program_id != 0);
    remove_dlc->setVisible(program_id != 0);
    remove_gl_shader_cache->setVisible(program_id != 0);
    remove_vk_shader_cache->setVisible(program_id != 0);
    remove_shader_cache->setVisible(program_id != 0);
    remove_all_content->setVisible(program_id != 0);

    connect(favorite, &QAction::triggered, this,
            [this, program_id]() { ToggleFavorite(program_id); });
    connect(open_save_location, &QAction::triggered, this, [this, program_id, path]() {
        emit OpenFolderRequested(program_id, GameListOpenTarget::SaveData, path);
    });
    connect(start_game, &QAction::triggered, this,
            [this, path]() { emit BootGame(QString::fromStdString(path), StartGameType::Normal); });
    connect(start_game_global, &QAction::triggered, this,
            [this, path]() { emit BootGame(QString::fromStdString(path), StartGameType::Global); });
    const auto game_index = [this, path]() {
        QModelIndex found;
        const QString full_path = QString::fromStdString(path);
        ForEachGameItem([&](GameListItemPath& item) {
            if (!found.isValid() &&
                item.data(GameListItemPath::FullPathRole).toString() == full_path) {
                found = item.index();
            }
        });
        return found;
    };
    connect(open_case, &QAction::triggered, this, [this, game_index]() {
        if (const QModelIndex index = game_index(); index.isValid()) {
            OpenCase(index);
        }
    });
    connect(look_at_cartridge, &QAction::triggered, this, [this, game_index]() {
        if (const QModelIndex index = game_index(); index.isValid()) {
            OpenCartridge(index);
        }
    });
    connect(open_mod_location, &QAction::triggered, this, [this, program_id, path]() {
        emit OpenFolderRequested(program_id, GameListOpenTarget::ModData, path);
    });
    connect(open_transferable_shader_cache, &QAction::triggered, this,
            [this, program_id]() { emit OpenTransferableShaderCacheRequested(program_id); });
    connect(prepare_shaders, &QAction::triggered, this,
            [this, program_id, path]() { emit PrepareShaderWarmRequested(program_id, path); });
    if (delete_shader_warm) {
        connect(delete_shader_warm, &QAction::triggered, this,
                [this, program_id]() { emit DeleteShaderWarmRequested(program_id); });
    }
    connect(remove_all_content, &QAction::triggered, this, [this, program_id]() {
        emit RemoveInstalledEntryRequested(program_id, QtCommon::Game::InstalledEntryType::Game);
    });
    connect(remove_update, &QAction::triggered, this, [this, program_id]() {
        emit RemoveInstalledEntryRequested(program_id, QtCommon::Game::InstalledEntryType::Update);
    });
    connect(remove_dlc, &QAction::triggered, this, [this, program_id]() {
        emit RemoveInstalledEntryRequested(program_id,
                                           QtCommon::Game::InstalledEntryType::AddOnContent);
    });
    connect(remove_gl_shader_cache, &QAction::triggered, this, [this, program_id, path]() {
        emit RemoveFileRequested(program_id, QtCommon::Game::GameListRemoveTarget::GlShaderCache,
                                 path);
    });
    connect(remove_vk_shader_cache, &QAction::triggered, this, [this, program_id, path]() {
        emit RemoveFileRequested(program_id, QtCommon::Game::GameListRemoveTarget::VkShaderCache,
                                 path);
    });
    connect(remove_shader_cache, &QAction::triggered, this, [this, program_id, path]() {
        emit RemoveFileRequested(program_id, QtCommon::Game::GameListRemoveTarget::AllShaderCache,
                                 path);
    });
    connect(remove_custom_config, &QAction::triggered, this, [this, program_id, path]() {
        emit RemoveFileRequested(program_id,
                                 QtCommon::Game::GameListRemoveTarget::CustomConfiguration, path);
    });
    connect(set_play_time, &QAction::triggered, this,
            [this, program_id]() { emit SetPlayTimeRequested(program_id); });
    connect(remove_play_time_data, &QAction::triggered, this,
            [this, program_id]() { emit RemovePlayTimeRequested(program_id); });
    connect(remove_cache_storage, &QAction::triggered, this, [this, program_id, path] {
        emit RemoveFileRequested(program_id, QtCommon::Game::GameListRemoveTarget::CacheStorage,
                                 path);
    });
    connect(dump_romfs, &QAction::triggered, this, [this, program_id, path]() {
        emit DumpRomFSRequested(program_id, path, DumpRomFSTarget::Normal);
    });
    connect(dump_romfs_sdmc, &QAction::triggered, this, [this, program_id, path]() {
        emit DumpRomFSRequested(program_id, path, DumpRomFSTarget::SDMC);
    });
    connect(verify_integrity, &QAction::triggered, this,
            [this, path]() { emit VerifyIntegrityRequested(path); });
    connect(copy_tid, &QAction::triggered, this,
            [this, program_id]() { emit CopyTIDRequested(program_id); });
    if (convert_nup) {
        connect(convert_nup, &QAction::triggered, this,
                [this, path]() { emit ConvertToNupRequested(path); });
    }
    if (convert_nx) {
        connect(convert_nx, &QAction::triggered, this,
                [this, path]() { emit ConvertToNxRequested(path); });
    }
    if (add_to_nx) {
        connect(add_to_nx, &QAction::triggered, this,
                [this, path]() { emit AddToNxRequested(path); });
        connect(remove_from_nx, &QAction::triggered, this,
                [this, path]() { emit RemoveFromNxRequested(path); });
        connect(edit_nx_metadata, &QAction::triggered, this,
                [this, path]() { emit EditNxMetadataRequested(path); });
    }
    if (extract_nup) {
        connect(extract_nup, &QAction::triggered, this,
                [this, path]() { emit ExtractNupRequested(path); });
    }
    if (edit_nup) {
        connect(edit_nup, &QAction::triggered, this,
                [this, path]() { emit EditNupMetadataRequested(path); });
    }
#if !defined(__APPLE__)
    connect(create_desktop_shortcut, &QAction::triggered, this, [this, program_id, path]() {
        emit CreateShortcut(program_id, path, QtCommon::Game::ShortcutTarget::Desktop);
    });
    connect(create_applications_menu_shortcut, &QAction::triggered, this,
            [this, program_id, path]() {
                emit CreateShortcut(program_id, path, QtCommon::Game::ShortcutTarget::Applications);
            });
    connect(steam_shortcut, &QAction::triggered, this, [this, program_id, path, in_steam]() {
        emit SteamShortcutRequested(program_id, path, !in_steam);
    });
#endif
    connect(properties, &QAction::triggered, this,
            [this, path]() { emit OpenPerGameGeneralRequested(path); });

    connect(ryujinx, &QAction::triggered, this,
            [this, program_id]() { emit LinkToRyujinxRequested(program_id); });
};

void GameList::AddCustomDirPopup(QMenu& context_menu, QModelIndex selected) {
    UISettings::GameDir& game_dir =
        UISettings::values.game_dirs[selected.data(GameListDir::GameDirRole).toInt()];

    QAction* deep_scan = context_menu.addAction(tr("Scan Subfolders"));
    QAction* delete_dir = context_menu.addAction(tr("Remove Game Directory"));

    deep_scan->setCheckable(true);
    deep_scan->setChecked(game_dir.deep_scan);

    connect(deep_scan, &QAction::triggered, this, [this, &game_dir] {
        game_dir.deep_scan = !game_dir.deep_scan;
        PopulateAsync(UISettings::values.game_dirs);
    });
    connect(delete_dir, &QAction::triggered, this, [this, &game_dir] {
        UISettings::values.game_dirs.removeOne(game_dir);
        // Repopulate instead of removing the row: a running worker adds games under the
        // directory rows it created, and the other rows' GameDirRole indices would shift.
        PopulateAsync(UISettings::values.game_dirs);
    });
}

void GameList::AddPermDirPopup(QMenu& context_menu, QModelIndex selected) {
    const int game_dir_index = selected.data(GameListDir::GameDirRole).toInt();

    QAction* move_up = context_menu.addAction(tr("\u25B2 Move Up"));
    QAction* move_down = context_menu.addAction(tr("\u25bc Move Down"));
    QAction* open_directory_location = context_menu.addAction(tr("Open Directory Location"));

    const int row = selected.row();

    move_up->setEnabled(row > 1);
    move_down->setEnabled(row < item_model->rowCount() - 2);

    connect(move_up, &QAction::triggered, this, [this, selected, row, game_dir_index] {
        const int other_index = selected.sibling(row - 1, 0).data(GameListDir::GameDirRole).toInt();
        std::swap(UISettings::values.game_dirs[game_dir_index],
                  UISettings::values.game_dirs[other_index]);
        item_model->setData(selected, QVariant(other_index), GameListDir::GameDirRole);
        item_model->setData(selected.sibling(row - 1, 0), QVariant(game_dir_index),
                            GameListDir::GameDirRole);
        QList<QStandardItem*> items = item_model->takeRow(row);
        item_model->invisibleRootItem()->insertRow(row - 1, items);
        tree_view->setExpanded(selected.sibling(row - 1, 0),
                               UISettings::values.game_dirs[other_index].expanded);
    });

    connect(move_down, &QAction::triggered, this, [this, selected, row, game_dir_index] {
        const int other_index = selected.sibling(row + 1, 0).data(GameListDir::GameDirRole).toInt();
        std::swap(UISettings::values.game_dirs[game_dir_index],
                  UISettings::values.game_dirs[other_index]);
        item_model->setData(selected, QVariant(other_index), GameListDir::GameDirRole);
        item_model->setData(selected.sibling(row + 1, 0), QVariant(game_dir_index),
                            GameListDir::GameDirRole);
        const QList<QStandardItem*> items = item_model->takeRow(row);
        item_model->invisibleRootItem()->insertRow(row + 1, items);
        tree_view->setExpanded(selected.sibling(row + 1, 0),
                               UISettings::values.game_dirs[other_index].expanded);
    });

    connect(open_directory_location, &QAction::triggered, this, [this, game_dir_index] {
        emit OpenDirectory(
            QString::fromStdString(UISettings::values.game_dirs[game_dir_index].path));
    });
}

void GameList::AddFavoritesPopup(QMenu& context_menu) {
    QAction* clear = context_menu.addAction(tr("Clear"));

    connect(clear, &QAction::triggered, this, [this] {
        UISettings::values.favorited_ids.clear();
        item_model->invisibleRootItem()->child(0)->removeRows(
            0, item_model->invisibleRootItem()->child(0)->rowCount());
        tree_view->setRowHidden(0, item_model->invisibleRootItem()->index(), true);
    });
}

void GameList::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        RetranslateUI();
    }

    QWidget::changeEvent(event);
}

void GameList::RetranslateUI() {
    item_model->RetranslateUI();
}

void GameList::SetupScrollAnimation() {
    auto setup = [this](QVariantAnimation* anim, QScrollBar* bar) {
        anim->setEasingCurve(QEasingCurve::OutCubic);
        anim->setDuration(200);
        connect(anim, &QVariantAnimation::valueChanged, this,
                [bar](const QVariant& value) { bar->setValue(value.toInt()); });
    };

    vertical_scroll = new QVariantAnimation(this);
    horizontal_scroll = new QVariantAnimation(this);

    setup(vertical_scroll, tree_view->verticalScrollBar());
    setup(horizontal_scroll, tree_view->horizontalScrollBar());

    setup(vertical_scroll, grid_view->verticalScrollBar());
    setup(horizontal_scroll, grid_view->horizontalScrollBar());
}

bool GameList::eventFilter(QObject* obj, QEvent* event) {
    if (obj == m_currentView->viewport() && event->type() == QEvent::Wheel) {
        QWheelEvent* wheelEvent = static_cast<QWheelEvent*>(event);

        bool horizontal = wheelEvent->modifiers() & Qt::ShiftModifier;

        int deltaX = wheelEvent->angleDelta().x();
        int deltaY = wheelEvent->angleDelta().y();

        if (horizontal && deltaY != 0 && deltaX == 0) {
            deltaX = deltaY;
            deltaY = 0;
        }

        if (deltaY != 0) {
            if (vertical_scroll->state() == QAbstractAnimation::Stopped)
                vertical_scroll_target = m_currentView->verticalScrollBar()->value();

            vertical_scroll_target -= deltaY;
            vertical_scroll_target =
                qBound(0, vertical_scroll_target, m_currentView->verticalScrollBar()->maximum());

            vertical_scroll->stop();
            vertical_scroll->setStartValue(m_currentView->verticalScrollBar()->value());
            vertical_scroll->setEndValue(vertical_scroll_target);
            vertical_scroll->start();
        }

        if (deltaX != 0) {
            if (horizontal_scroll->state() == QAbstractAnimation::Stopped)
                horizontal_scroll_target = m_currentView->horizontalScrollBar()->value();

            horizontal_scroll_target -= deltaX;
            horizontal_scroll_target = qBound(0, horizontal_scroll_target,
                                              m_currentView->horizontalScrollBar()->maximum());

            horizontal_scroll->stop();
            horizontal_scroll->setStartValue(m_currentView->horizontalScrollBar()->value());
            horizontal_scroll->setEndValue(horizontal_scroll_target);
            horizontal_scroll->start();
        }

        return true;
    }

    if (obj == m_currentView->viewport() && event->type() == QEvent::MouseButtonPress) {
        QMouseEvent* mouseEvent = static_cast<QMouseEvent*>(event);

        QModelIndex index = m_currentView->indexAt(mouseEvent->pos());
        // A click on empty space unpicks the game, except on the home screen while the details
        // panel is up: unpicking it there hid the panel, the view grew, the first game was picked
        // again, and the background flashed to the plain one and back.
        const bool keep_pick =
            m_currentView == carousel_view && UISettings::values.show_game_details.GetValue();
        if (!index.isValid() && !keep_pick) {
            m_currentView->selectionModel()->clearSelection();
            m_currentView->setCurrentIndex(QModelIndex());
        }
    }

    if (obj == grid_view->viewport() && event->type() == QEvent::Resize) {
        grid_view->UpdateIconSize();
        return true;
    }

    if (obj == carousel_view->viewport() && event->type() == QEvent::Resize) {
        carousel_view->UpdateIconSize();
        return true;
    }

    return QWidget::eventFilter(obj, event);
}

GameListPlaceholder::GameListPlaceholder(MainWindow* parent) : QWidget{parent} {
    layout = new QVBoxLayout;
    image = new QLabel;
    text = new QLabel;
    layout->setAlignment(Qt::AlignCenter);
    image->setPixmap(QPixmap(QStringLiteral(":/img/phoenixemu.png"))
                         .scaled(200, 200, Qt::KeepAspectRatio, Qt::SmoothTransformation));

    RetranslateUI();
    QFont font = text->font();
    font.setPointSize(20);
    text->setFont(font);
    text->setAlignment(Qt::AlignHCenter);
    image->setAlignment(Qt::AlignHCenter);

    layout->addWidget(image);
    layout->addWidget(text);
    setLayout(layout);
}

GameListPlaceholder::~GameListPlaceholder() = default;

void GameListPlaceholder::mouseDoubleClickEvent(QMouseEvent* event) {
    emit GameListPlaceholder::AddDirectory();
}

void GameListPlaceholder::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        RetranslateUI();
    }

    QWidget::changeEvent(event);
}

void GameListPlaceholder::RetranslateUI() {
    text->setText(tr("Welcome to PhoenixEmu!\nDouble-click to add a folder with your games"));
}
