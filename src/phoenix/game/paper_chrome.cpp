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
#include "phoenix/game/paper_style.h"
#include "phoenix/util/phoenix_theme.h"

PaperChrome::PaperChrome(QWidget* host, Mode mode, QObject* parent)
    : QObject{parent}, m_host{host}, m_mode{mode} {
    Build();
    RefreshTheme();
}

void PaperChrome::Build() {
    m_addButton = new QPushButton(m_host);
    m_addButton->setObjectName(QStringLiteral("HomeAddGamesButton"));
    m_addButton->setCursor(Qt::PointingHandCursor);
    m_addButton->setToolTip(tr("Add a folder with games"));
    m_addButton->setIcon(PaperViewIcon(6));
    m_addButton->setIconSize(QSize(20, 20));
    m_addButton->setFixedSize(Paper::RoundButton, Paper::RoundButton);
    connect(m_addButton, &QPushButton::clicked, this, &PaperChrome::AddDirectoryRequested);

    m_userButton = new QPushButton(m_host);
    m_userButton->setObjectName(QStringLiteral("HomeUserButton"));
    m_userButton->setCursor(Qt::PointingHandCursor);
    m_userButton->setToolTip(tr("Switch user"));
    m_userButton->setIcon(PaperViewIcon(8));
    m_userButton->setIconSize(QSize(18, 18));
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

    m_playButton = new QPushButton(tr("Play Game"), m_host);
    m_playButton->setObjectName(QStringLiteral("HomeHeroPlayButton"));
    m_playButton->setCursor(Qt::PointingHandCursor);
    m_playButton->setToolTip(tr("Launch the selected game"));
    m_playButton->setIcon(PaperPlayIcon());
    m_playButton->setIconSize(QSize(18, 18));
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
    m_searchEdit->setFixedSize(300, Paper::BarHeight);
    connect(m_searchEdit, &QLineEdit::textChanged, this, &PaperChrome::SearchTextChanged);
    m_searchKey = new QLabel(tr("Ctrl F"), m_searchEdit);
    m_searchKey->setAttribute(Qt::WA_TransparentForMouseEvents);
    m_searchKey->adjustSize();

    m_gearButton = new QPushButton(m_host);
    m_gearButton->setObjectName(QStringLiteral("HomeRoundButton"));
    m_gearButton->setIcon(PaperViewIcon(4));
    m_gearButton->setIconSize(QSize(20, 20));
    m_gearButton->setFixedSize(Paper::RoundButton, Paper::RoundButton);
    m_gearButton->setCursor(Qt::PointingHandCursor);
    m_gearButton->setToolTip(tr("Settings and the home screen's look"));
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
            button->setFixedSize(Paper::ViewButtonW, Paper::ViewButtonH);
            button->setCheckable(true);
            button->setCursor(Qt::PointingHandCursor);
            button->setToolTip(tips[kind]);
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
    m_systemLabel->setVisible(false);
}

void PaperChrome::RefreshTheme() {
    if (m_themeGeneration == PhoenixTheme::Generation()) {
        return;
    }
    m_themeGeneration = PhoenixTheme::Generation();
    m_addButton->setStyleSheet(Paper::RoundButtonStyle());
    m_gearButton->setStyleSheet(Paper::RoundButtonStyle());
    m_searchEdit->setStyleSheet(Paper::SearchPillStyle());
    m_searchKey->setStyleSheet(Paper::SearchKeyStyle());
    m_searchKey->adjustSize();
    for (QPushButton* const button : m_viewButtons) {
        button->setStyleSheet(Paper::ViewButtonStyle());
    }
    for (int kind = 0; kind < 4; ++kind) {
        m_viewButtons[static_cast<size_t>(kind)]->setIcon(PaperViewIcon(kind));
    }
    m_addButton->setIcon(PaperViewIcon(6));
    m_gearButton->setIcon(PaperViewIcon(4));
    m_userButton->setIcon(PaperViewIcon(8));
    m_playButton->setIcon(PaperPlayIcon());
    m_systemLabel->setStyleSheet(
        QStringLiteral("QLabel { color: %1; font-size: 13px; background: transparent; }")
            .arg(Paper::TextMuted().name(QColor::HexRgb)));
    UpdateMusicButton();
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
    m_userButton->setText(name);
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
    RefreshTheme();
    UpdateStyleChecked();

    const int left = Paper::MarginX(w);
    const int right = w - left;
    const int top_y = m_topY;
    const int bar_mid = top_y + Paper::BarHeight / 2;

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
        left_x += m_playButton->width() + Paper::Gap;
        m_settingsButton->move(left_x, bar_mid - m_settingsButton->height() / 2);
        left_x += m_settingsButton->width() + 8;
        m_moreButton->move(left_x, bar_mid - m_moreButton->height() / 2);
        left_x += m_moreButton->width();
    }

    // Top right, right to left: the user, settings, Add games, Customize and the search.
    int x = right;
    if (m_userButton->isVisible()) {
        m_userButton->adjustSize();
        m_userButton->setMinimumHeight(Paper::BarHeight);
        x -= m_userButton->width();
        m_userButton->move(x, top_y);
        x -= Paper::Gap;
    }
    m_gearButton->setVisible(true);
    x -= m_gearButton->width();
    m_gearButton->move(x, top_y);
    x -= Paper::Gap;
    m_addButton->setVisible(true);
    x -= m_addButton->width();
    m_addButton->move(x, top_y);
    x -= 12;
    m_customizeButton->setVisible(true);
    m_customizeButton->adjustSize();
    m_customizeButton->setMinimumHeight(Paper::BarHeight);
    x -= m_customizeButton->width();
    m_customizeButton->move(x, top_y);
    x -= 12;

    const int desired = Paper::SearchWidth(w);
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
    const int view_y = top_y + Paper::BarHeight + Paper::ViewRowGap;
    int vx = right - static_cast<int>(m_viewButtons.size()) * Paper::ViewButtonW -
             (static_cast<int>(m_viewButtons.size()) - 1) * Paper::ViewGap;
    for (QPushButton* const button : m_viewButtons) {
        button->setVisible(true);
        button->move(vx, view_y);
        vx += Paper::ViewButtonW + Paper::ViewGap;
    }

    // Bottom row, centred on one line: the controller chip and system line at the left, the
    // music button and volume slider at the right.
    const int bottom_mid = Paper::BottomCenterY(h);
    m_controllersButton->setVisible(true);
    m_controllersButton->adjustSize();
    m_controllersButton->move(left, bottom_mid - m_controllersButton->height() / 2);
    const bool has_system = !m_systemLine.isEmpty();
    m_systemLabel->setVisible(has_system);
    if (has_system) {
        m_systemLabel->setText(m_systemLine);
        m_systemLabel->adjustSize();
        const QRect chip = m_controllersButton->geometry();
        m_systemLabel->move(chip.right() + 16, bottom_mid - m_systemLabel->height() / 2);
    }

    m_musicButton->setVisible(true);
    m_volumeSlider->setVisible(true);
    m_musicButton->move(right - m_musicButton->width(),
                        bottom_mid - m_musicButton->height() / 2);
    m_volumeSlider->move(m_musicButton->x() - 8 - m_volumeSlider->width(),
                         bottom_mid - m_volumeSlider->height() / 2);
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
