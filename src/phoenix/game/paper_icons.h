// SPDX-FileCopyrightText: 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QIcon>
#include <QPixmap>

/// The Paper UI's drawn icons, shared by the Home view, the Grid/List chrome and the side panels.
/// kind: 0 grid, 1 list, 2 cases, 3 cartridges, 4 gear, 5 search, 6 plus, 7 play, 8 user,
/// 9 chevron down, 10 more (three dots), 11 close, 12 star, 13 star filled, 14 swap,
/// 15 chevron right, default settings.
QIcon PaperViewIcon(int kind);
/// A speaker, with sound waves when the music plays and a cross when it is muted.
QIcon PaperSpeakerIcon(bool playing);
/// Two overlapping cards: the size slider's icon.
QPixmap PaperCardsIcon();
/// A filled or outlined star (the details panel's favorite toggle).
QIcon PaperStarIcon(bool filled);
/// A cream play triangle for the hero Play buttons.
QIcon PaperPlayIcon();
