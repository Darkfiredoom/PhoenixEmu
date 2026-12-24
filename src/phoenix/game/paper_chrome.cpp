// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>

#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>

#include "qt_common/config/uisettings.h"
#include "qt_common/game_list/game_list_p.h"
#include "phoenix/game/game_card.h"
#include "phoenix/game/paper_chrome.h"
#include "phoenix/game/paper_icons.h"

namespace {

constexpr int kTopY = 12;
constexpr int kBarHeight = 38;
constexpr int kViewRowGap = 6;
constexpr int kViewButtonWidth = 34;
constexpr int kViewButtonHeight = 30;
constexpr int kBottomGap = 14;

QString RoundButtonStyle() {
    return QStringLiteral(
        "QPushButton { background: rgba(14,11,9,215); border: 1px solid #3A2E25;"
        " border-radius: 19px; padding: 0px; min-width: 0px; min-height: 0px; }"
        "QPushButton:hover { border: 1px solid #FF5A1F; }"
        "QPushButton::menu-indicator { image: none; width: 0px; }");
}

QString ViewButtonStyle() {
    return QStringLiteral(
        "QPushButton { background: rgba(20,16,13,200); border: 1px solid #3A2E25;"
        " border-radius: 10px; padding: 0px; min-width: 0px; min-height: 0px; }"
        "QPushButton:hover { border: 1px solid #FF5A1F; }"
        "QPushButton:checked { background: #3A2E25; border: 1px solid #FFC23D; }");
}

} // Anonymous namespace

PaperChrome::PaperChrome(QWidget* host, Mode mode, QObject* parent)
    : QObject{parent}, m_host{host}, m_mode{mode} {
    Build();
}

void PaperChrome::Build() {
    m_addButton = new QPushButton(m_host);
    m_addButton->setObjectName(QStringLiteral("HomeAddGamesButton"));
    m_addButton->setCursor(Qt::PointingHandCursor);
    m_addButton->setToolTip(tr("Add a folder with games"));
    m_addButton->setIcon(PaperViewIcon(6));
    m_addButton->setIconSize(QSize(20, 20));
    m_addButton->setFixedSize(38, 38);
    m_addButton->setStyleSheet(RoundButtonStyle());
    connect(m_addButton, &QPushButton::clicked, this, &PaperChrome::AddDirectoryRequested);

    m_userButton = new QPushButton(m_host);
    m_userButton->setObjectName(QStringLiteral("HomeUserButton"));
    m_userButton->setCursor(Qt::PointingHandCursor);
    m_userButton->setToolTip(tr("Switch user"));
    m_userButton->setVisible(false);
    connect(m_userButton, &QPushButton::clicked, this, [this] {
        emit UserMenuRequested(m_userButton->mapToGlobal(QPoint(0, m_userButton->height())));
    });

    m_customizeButton = new QPushButton(tr("Customize"), m_host);
    m_customizeButton->setObjectName(QStringLiteral("HomeUserButton"));
    m_customizeButton->setCursor(Qt::PointingHandCursor);
    m_customizeButton->setToolTip(tr("Customize the home screen"));
    connect(m_customizeButton, &QPushButton::clicked, this, &PaperChrome::CustomizeRequested);

    m_controllersButton = new QPushButton(m_host);
    m_controllersButton->setObjectName(QStringLiteral("HomeUserButton"));
    m_controllersButton->setCursor(Qt::PointingHandCursor);
    m_controllersButton->setToolTip(tr("Connected controllers and their buttons"));
    connect(m_controllersButton, &QPushButton::clicked, this, &PaperChrome::ControllersRequested);
    UpdateControllersText();

    m_playButton = new QPushButton(tr("▶  Play Game"), m_host);
    m_playButton->setObjectName(QStringLiteral("HomeHeroPlayButton"));
    m_playButton->setCursor(Qt::PointingHandCursor);
    m_playButton->setToolTip(tr("Launch the selected game"));
    m_playButton->setVisible(false);
    connect(m_playButton, &QPushButton::clicked, this, [this] {
        if (m_selectedGame.isValid()) {
            emit PlayRequested(m_selectedGame);
        }
    });

    m_settingsButton = new QPushButton(tr("Game settings"), m_host);
    m_settingsButton->setObjectName(QStringLiteral("HomeUserButton"));
    m_settingsButton->setCursor(Qt::PointingHandCursor);
    m_settingsButton->setToolTip(tr("This game's own settings"));
    m_settingsButton->setVisible(false);
    connect(m_settingsButton, &QPushButton::clicked, this, [this] {
        if (m_selectedGame.isValid()) {
            emit GameSettingsRequested(m_selectedGame);
        }
    });

    m_moreButton = new QPushButton(QStringLiteral("\u2022\u2022\u2022"), m_host);
    m_moreButton->setObjectName(QStringLiteral("HomeUserButton"));
    m_moreButton->setCursor(Qt::PointingHandCursor);
    m_moreButton->setToolTip(tr("Everything else for this game"));
    m_moreButton->setVisible(false);
    connect(m_moreButton, &QPushButton::clicked, this, [this] {
        if (m_selectedGame.isValid()) {
            emit GameMenuRequested(m_selectedGame,
                                   m_moreButton->mapToGlobal(QPoint(0, m_moreButton->height())));
        }
    });

    m_searchEdit = new QLineEdit(m_host);
    m_searchEdit->setObjectName(QStringLiteral("HomeSearchPill"));
    m_searchEdit->setPlaceholderText(tr("Search your games"));
    m_searchEdit->setClearButtonEnabled(true);
    m_searchEdit->addAction(PaperViewIcon(5), QLineEdit::LeadingPosition);
    m_searchEdit->setFixedSize(300, 38);
    m_searchEdit->setStyleSheet(QStringLiteral(
        "QLineEdit { background: rgba(14,11,9,215); border: 1px solid #3A2E25;"
        " border-radius: 19px; padding: 0px 58px 0px 6px; color: #F6EBDD; font-size: 14px; }"
        "QLineEdit:focus { border: 1px solid #FF5A1F; }"));
    connect(m_searchEdit, &QLineEdit::textChanged, this, &PaperChrome::SearchTextChanged);
    m_searchKey = new QLabel(tr("Ctrl F"), m_searchEdit);
    m_searchKey->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_searchKey->setStyleSheet(QStringLiteral(
        "QLabel { color: #A8998A; background: rgba(58,46,37,170); border-radius: 6px;"
        " padding: 1px 6px; font-size: 11px; font-weight: 700; }"));
    m_searchKey->adjustSize();

    m_gearButton = new QPushButton(m_host);
    m_gearButton->setObjectName(QStringLiteral("HomeRoundButton"));
    m_gearButton->setIcon(PaperViewIcon(4));
    m_gearButton->setIconSize(QSize(20, 20));
    m_gearButton->setFixedSize(38, 38);
    m_gearButton->setCursor(Qt::PointingHandCursor);
    m_gearButton->setToolTip(tr("Settings and the home screen's look"));
    m_gearButton->setStyleSheet(RoundButtonStyle());
    {
        auto* const gear_menu = new QMenu(m_gearButton);
        gear_menu->addAction(tr("Settings..."), this, &PaperChrome::SettingsRequested);
        gear_menu->addAction(tr("Customize the home screen..."), this,
                             &PaperChrome::CustomizeRequested);
        m_gearButton->setMenu(gear_menu);
    }

    {
        const QStringList tips{tr("Covers"), tr("List"), tr("Cases"), tr("Cartridges")};
        for (int kind = 0; kind < 4; ++kind) {
            auto* const button = new QPushButton(m_host);
            button->setObjectName(QStringLiteral("HomeViewButton"));
            button->setIcon(PaperViewIcon(kind));
            button->setIconSize(QSize(20, 20));
            button->setFixedSize(kViewButtonWidth, kViewButtonHeight);
            button->setCheckable(true);
            button->setCursor(Qt::PointingHandCursor);
            button->setToolTip(tips[kind]);
            button->setStyleSheet(ViewButtonStyle());
            connect(button, &QPushButton::clicked, this, [this, kind] {
                switch (kind) {
                case 0: {
                    // Covers: the Badge look keeps the Switch 2 mark, the plain one stays plain.
                    const u32 style = UISettings::values.game_card_style.GetValue();
                    UISettings::values.game_card_style = style <= 1 ? style : 1U;
                    break;
                }
                case 1:
                    if (m_mode != Mode::List) {
                        emit ListViewRequested();
                    }
                    UpdateStyleChecked();
                    return;
                case 2:
                    UISettings::values.game_card_style =
                        static_cast<u32>(GameCard::Style::Case);
                    break;
                default:
                    UISettings::values.game_card_style =
                        static_cast<u32>(GameCard::Style::Cartridge);
                    break;
                }
                UpdateStyleChecked();
                emit CardStyleChanged();
                if (m_mode == Mode::List) {
                    emit GridViewRequested();
                }
            });
            m_viewButtons.push_back(button);
        }
    }

    m_musicButton = new QPushButton(m_host);
    m_musicButton->setObjectName(QStringLiteral("HomeMusicButton"));
    m_musicButton->setCursor(Qt::PointingHandCursor);
    m_musicButton->setFixedSize(32, 32);
    m_musicButton->setIconSize(QSize(20, 20));
    connect(m_musicButton, &QPushButton::clicked, this, [this] {
        const bool silent = UISettings::values.menu_muted.GetValue() ||
                            UISettings::values.menu_sound_volume.GetValue() == 0;
        if (silent && UISettings::values.menu_sound_volume.GetValue() == 0) {
            // Unmuting at volume 0 would still be silent: back to the default level.
            UISettings::values.menu_sound_volume = 60;
            m_volumeSlider->setValue(60);
        }
        UISettings::values.menu_muted = !silent;
        UpdateMusicButton();
    });
    m_volumeSlider = new QSlider(Qt::Horizontal, m_host);
    m_volumeSlider->setObjectName(QStringLiteral("HomeVolumeSlider"));
    m_volumeSlider->setRange(0, 100);
    m_volumeSlider->setValue(static_cast<int>(UISettings::values.menu_sound_volume.GetValue()));
    m_volumeSlider->setFixedWidth(110);
    m_volumeSlider->setCursor(Qt::PointingHandCursor);
    m_volumeSlider->setToolTip(tr("Music and sound volume"));
    connect(m_volumeSlider, &QSlider::valueChanged, this, [this](int value) {
        UISettings::values.menu_sound_volume = static_cast<u32>(value);
        // Moving the slider up unmutes.
        if (value > 0) {
            UISettings::values.menu_muted = false;
        }
        UpdateMusicButton();
    });
    UpdateMusicButton();

    m_systemLabel = new QLabel(m_host);
    m_systemLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_systemLabel->setStyleSheet(QStringLiteral(
        "QLabel { color: #C9B9A8; font-size: 13px; background: transparent; }"));
    m_systemLabel->setVisible(false);
}

void PaperChrome::UpdateControllersText() {
    if (m_controllersButton == nullptr) {
        return;
    }
    if (!m_controllerSummary.isEmpty()) {
        m_controllersButton->setText(m_controllerSummary);
    } else if (m_controllerCount <= 0) {
        m_controllersButton->setText(tr("No controllers"));
    } else if (m_controllerCount == 1) {
        m_controllersButton->setText(tr("1 controller"));
    } else {
        m_controllersButton->setText(tr("%1 controllers").arg(m_controllerCount));
    }
}

void PaperChrome::SetUserName(const QString& name) {
    if (m_userButton == nullptr) {
        return;
    }
    m_userButton->setText(QStringLiteral("☺  %1  ▾").arg(name));
    m_userButton->setVisible(!name.isEmpty());
    Relayout();
}

void PaperChrome::SetControllerCount(int count) {
    if (count == m_controllerCount) {
        return;
    }
    m_controllerCount = count;
    UpdateControllersText();
    Relayout();
}

void PaperChrome::SetControllerSummary(const QString& summary) {
    if (summary == m_controllerSummary) {
        return;
    }
    m_controllerSummary = summary;
    UpdateControllersText();
    Relayout();
}

void PaperChrome::SetSystemLine(const QString& line) {
    if (line == m_systemLine) {
        return;
    }
    m_systemLine = line;
    Relayout();
}

void PaperChrome::SetSelectedGame(const QModelIndex& game) {
    const bool has_game =
        game.isValid() &&
        game.data(GameListItem::TypeRole).value<GameListItemType>() == GameListItemType::Game;
    if (has_game == m_hasSelection && game == m_selectedGame) {
        return;
    }
    m_selectedGame = game;
    m_hasSelection = has_game;
    Relayout();
}

void PaperChrome::SetSearchText(const QString& text) {
    if (m_searchEdit == nullptr || m_searchEdit->text() == text) {
        return;
    }
    const QSignalBlocker blocker{m_searchEdit};
    m_searchEdit->setText(text);
}

QString PaperChrome::SearchText() const {
    return m_searchEdit != nullptr ? m_searchEdit->text() : QString{};
}

bool PaperChrome::FocusSearch() {
    if (m_searchEdit == nullptr || !m_searchEdit->isVisible()) {
        return false;
    }
    m_searchEdit->setFocus(Qt::ShortcutFocusReason);
    m_searchEdit->selectAll();
    return true;
}

void PaperChrome::SetTopY(int y) {
    if (y == m_topY) {
        return;
    }
    m_topY = y;
    Relayout();
}

void PaperChrome::UpdateMusicButton() {
    if (m_musicButton == nullptr) {
        return;
    }
    const bool playing = !UISettings::values.menu_muted.GetValue() &&
                         UISettings::values.menu_sound_volume.GetValue() > 0;
    m_musicButton->setProperty("playing", playing);
    m_musicButton->setIcon(PaperSpeakerIcon(playing));
    m_musicButton->setToolTip(playing ? tr("Mute the music and sounds")
                                      : tr("Turn the music and sounds back on"));
}

void PaperChrome::UpdateStyleChecked() {
    const GameCard::Style style = GameCard::CurrentStyle();
    const int checked = m_mode == Mode::List                 ? 1
                        : style == GameCard::Style::Case     ? 2
                        : style == GameCard::Style::Cartridge ? 3
                                                              : 0;
    for (size_t i = 0; i < m_viewButtons.size(); ++i) {
        const bool on = static_cast<int>(i) == checked;
        if (m_viewButtons[i]->isChecked() != on) {
            const QSignalBlocker blocker{m_viewButtons[i]};
            m_viewButtons[i]->setChecked(on);
        }
    }
}

void PaperChrome::Relayout() {
    if (m_host == nullptr || m_addButton == nullptr || m_playButton == nullptr ||
        m_settingsButton == nullptr || m_moreButton == nullptr || m_searchEdit == nullptr ||
        m_gearButton == nullptr || m_viewButtons.size() < 4) {
        return;
    }
    const int w = m_host->width();
    const int h = m_host->height();
    if (w <= 0 || h <= 0) {
        return;
    }
    UpdateStyleChecked();

    const int left = std::clamp(w / 28, 28, 64);
    const int right = w - left;
    const int top_y = m_topY;
    const int bar_mid = top_y + kBarHeight / 2;

    // Top left: the picked game's Play, Game settings and its menu.
    int left_x = left;
    m_playButton->setVisible(m_hasSelection);
    m_settingsButton->setVisible(m_hasSelection);
    m_moreButton->setVisible(m_hasSelection);
    if (m_hasSelection) {
        m_playButton->adjustSize();
        m_settingsButton->adjustSize();
        m_moreButton->setFixedHeight(m_settingsButton->height());
        m_moreButton->setMinimumWidth(m_settingsButton->height() + 12);
        m_playButton->move(left_x, bar_mid - m_playButton->height() / 2);
        left_x += m_playButton->width() + 10;
        m_settingsButton->move(left_x, bar_mid - m_settingsButton->height() / 2);
        left_x += m_settingsButton->width() + 8;
        m_moreButton->move(left_x, bar_mid - m_moreButton->height() / 2);
        left_x += m_moreButton->width();
    }

    // Top right, right to left: the user, settings, Add games, Customize and the search.
    int x = right;
    if (m_userButton->isVisible()) {
        m_userButton->adjustSize();
        m_userButton->setMinimumHeight(kBarHeight);
        x -= m_userButton->width();
        m_userButton->move(x, top_y);
        x -= 10;
    }
    m_gearButton->setVisible(true);
    x -= m_gearButton->width();
    m_gearButton->move(x, top_y);
    x -= 10;
    m_addButton->setVisible(true);
    x -= m_addButton->width();
    m_addButton->move(x, top_y);
    x -= 12;
    m_customizeButton->setVisible(true);
    m_customizeButton->adjustSize();
    m_customizeButton->setMinimumHeight(kBarHeight);
    x -= m_customizeButton->width();
    m_customizeButton->move(x, top_y);
    x -= 12;

    const int desired = std::clamp(w / 4, 200, 340);
    const int room = x - left_x - (m_hasSelection ? 16 : 0);
    const int search_w = std::clamp(room, 140, desired);
    m_searchEdit->setVisible(true);
    m_searchEdit->setFixedWidth(search_w);
    x -= search_w;
    m_searchEdit->move(x, top_y);
    m_searchKey->move(m_searchEdit->width() - m_searchKey->width() - 30,
                      (m_searchEdit->height() - m_searchKey->height()) / 2);
    m_searchKey->setVisible(search_w >= 220);

    // The view buttons, right-aligned under the top bar.
    const int view_y = top_y + kBarHeight + kViewRowGap;
    int vx = right - static_cast<int>(m_viewButtons.size()) * kViewButtonWidth -
             (static_cast<int>(m_viewButtons.size()) - 1) * 4;
    for (QPushButton* const button : m_viewButtons) {
        button->setVisible(true);
        button->move(vx, view_y);
        vx += kViewButtonWidth + 4;
    }

    // Bottom left: the controller chip and the system line beside it.
    const int bottom_y = h - kBottomGap;
    m_controllersButton->setVisible(true);
    m_controllersButton->adjustSize();
    m_controllersButton->move(left, bottom_y - m_controllersButton->height());
    const bool has_system = !m_systemLine.isEmpty();
    m_systemLabel->setVisible(has_system);
    if (has_system) {
        m_systemLabel->setText(m_systemLine);
        m_systemLabel->adjustSize();
        const QRect chip = m_controllersButton->geometry();
        m_systemLabel->move(chip.right() + 16, chip.center().y() - m_systemLabel->height() / 2);
    }

    // Bottom right: the music button and its volume slider.
    const int music_y = bottom_y - m_musicButton->height();
    m_musicButton->setVisible(true);
    m_volumeSlider->setVisible(true);
    m_musicButton->move(right - m_musicButton->width(), music_y);
    m_volumeSlider->move(m_musicButton->x() - 8 - m_volumeSlider->width(),
                         music_y + (m_musicButton->height() - m_volumeSlider->height()) / 2);
    const int volume = static_cast<int>(UISettings::values.menu_sound_volume.GetValue());
    if (m_volumeSlider->value() != volume && !m_volumeSlider->isSliderDown()) {
        const QSignalBlocker blocker{m_volumeSlider};
        m_volumeSlider->setValue(volume);
    }
    const bool playing = !UISettings::values.menu_muted.GetValue() && volume > 0;
    if (m_musicButton->property("playing").toBool() != playing) {
        UpdateMusicButton();
    }
}
