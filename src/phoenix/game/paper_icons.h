// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QIcon>
#include <QPixmap>

/// The Paper UI's drawn icons, shared by the Home view and the Grid/List chrome.
/// kind: 0 grid, 1 list, 2 cases, 3 cartridges, 4 gear, 5 search, 6 plus, default settings.
QIcon PaperViewIcon(int kind);
/// A speaker, with sound waves when the music plays and a cross when it is muted.
QIcon PaperSpeakerIcon(bool playing);
/// Two overlapping cards: the size slider's icon.
QPixmap PaperCardsIcon();
