// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "game/game_list.h"
#include "game/search_field.h"
#include "phoenix/util/phoenix_theme.h"

#include <QIcon>
#include <QKeyEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QToolButton>

// TODO: Remove GameList dependence?
GameListSearchField::KeyReleaseEater::KeyReleaseEater(GameList* gamelist_, QObject* parent)
    : QObject(parent), gamelist{gamelist_} {}

// EventFilter in order to process systemkeys while editing the searchfield
bool GameListSearchField::KeyReleaseEater::eventFilter(QObject* obj, QEvent* event) {
    // If it isn't a KeyRelease event then continue with standard event processing
    if (event->type() != QEvent::KeyRelease)
        return QObject::eventFilter(obj, event);

    QKeyEvent* keyEvent = static_cast<QKeyEvent*>(event);
    QString edit_filter_text = gamelist->search_field->edit_filter->text().toLower();

    // If the searchfield's text hasn't changed special function keys get checked
    // If no function key changes the searchfield's text the filter doesn't need to get reloaded
    if (edit_filter_text == edit_filter_text_old) {
        switch (keyEvent->key()) {
        // Escape: Resets the searchfield
        case Qt::Key_Escape: {
            if (edit_filter_text_old.isEmpty()) {
                return QObject::eventFilter(obj, event);
            } else {
                gamelist->search_field->edit_filter->clear();
                edit_filter_text.clear();
            }
            break;
        }
        // Return and Enter
        // If the enter key gets pressed first checks how many and which entry is visible
        // If there is only one result launch this game
        case Qt::Key_Return:
        case Qt::Key_Enter: {
            // While a scan runs, rows change without the search being applied to them.
            const QPersistentModelIndex result =
                gamelist->search_field->visible == 1 && !gamelist->IsPopulating()
                    ? gamelist->GetFilterResult()
                    : QModelIndex{};
            if (result.isValid()) {
                // To avoid loading error dialog loops while confirming them using enter
                // Also users usually want to run a different game after closing one
                gamelist->search_field->edit_filter->clear();
                edit_filter_text.clear();
                // Launch it as a click would, with its program id: an archive can hold several.
                gamelist->ValidateEntry(result);
            } else {
                return QObject::eventFilter(obj, event);
            }
            break;
        }
        default:
            return QObject::eventFilter(obj, event);
        }
    }
    edit_filter_text_old = edit_filter_text;
    return QObject::eventFilter(obj, event);
}

void GameListSearchField::setFilterResult(int visible_, int total_) {
    visible = visible_;
    total = total_;

    label_filter_result->setText(tr("%1 of %n result(s)", "", total).arg(visible));
}

QString GameListSearchField::filterText() const {
    return edit_filter->text();
}

void GameListSearchField::setFilterText(const QString& text) {
    if (edit_filter->text() != text) {
        edit_filter->setText(text);
    }
}

void GameListSearchField::clear() {
    edit_filter->clear();
}

void GameListSearchField::setFocus() {
    if (edit_filter->isVisible()) {
        edit_filter->setFocus();
    }
}

GameListSearchField::GameListSearchField(GameList* parent) : QWidget{parent} {
    auto* const key_release_eater = new KeyReleaseEater(parent, this);
    layout_filter = new QHBoxLayout;
    layout_filter->setContentsMargins(8, 8, 8, 8);
    label_filter = new QLabel;
    edit_filter = new QLineEdit;
    edit_filter->clear();
    edit_filter->installEventFilter(key_release_eater);
    edit_filter->setClearButtonEnabled(true);
    edit_filter->setObjectName(QStringLiteral("GameSearchField"));
    {
        // A magnifier at the front of the field, drawn so it follows no icon theme.
        QPixmap glass(32, 32);
        glass.fill(Qt::transparent);
        QPainter p(&glass);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor(255, 214, 120, 210), 3.2, Qt::SolidLine, Qt::RoundCap));
        p.drawEllipse(QRectF(5, 5, 16, 16));
        p.drawLine(QPointF(19, 19), QPointF(27, 27));
        p.end();
        edit_filter->addAction(QIcon(glass), QLineEdit::LeadingPosition);
    }
    connect(edit_filter, &QLineEdit::textChanged, parent, &GameList::OnTextChanged);
    connect(edit_filter, &QLineEdit::textChanged, this, &GameListSearchField::FilterTextChanged);
    label_filter_result = new QLabel;
    button_filter_close = new QToolButton(this);
    button_filter_close->setText(QString(QChar(0x2715)));
    button_filter_close->setObjectName(QStringLiteral("GameSearchClose"));
    button_filter_close->setCursor(Qt::ArrowCursor);
    button_filter_close->setFixedSize(26, 26);
    setAttribute(Qt::WA_StyledBackground, true);
    setObjectName(QStringLiteral("GameSearchBar"));
    setStyleSheet(PhoenixTheme::Transform(QStringLiteral(
        "QWidget#GameSearchBar { background: #1C140F; border-top: 1px solid #3A2E25; "
        "border-bottom: 1px solid #3A2E25; }"
        "QLineEdit#GameSearchField { background: #120D0A; color: #F6EBDD; "
        "border: 1px solid #3A2E25; border-radius: 14px; padding: 6px 12px; }"
        "QLineEdit#GameSearchField:focus { border: 1px solid #FF5A1F; }"
        "QLabel { color: #C9B9A8; font-weight: 600; padding: 0 6px; }"
        "QToolButton#GameSearchClose { border: none; border-radius: 13px; padding: 0px; "
        "color: #F6EBDD; background: rgba(255, 244, 218, 28); }"
        "QToolButton#GameSearchClose:hover { color: #FFFFFF; background: #E0452B; }")));
    connect(button_filter_close, &QToolButton::clicked, parent, &GameList::OnFilterCloseClicked);
    layout_filter->setSpacing(10);
    layout_filter->addWidget(label_filter);
    label_filter->hide(); // the magnifier says it
    layout_filter->addWidget(edit_filter);
    layout_filter->addWidget(label_filter_result);
    layout_filter->addWidget(button_filter_close);
    setLayout(layout_filter);
    RetranslateUI();
}

void GameListSearchField::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        RetranslateUI();
    }

    QWidget::changeEvent(event);
}

void GameListSearchField::RetranslateUI() {
    label_filter->setText(tr("Filter:"));
    edit_filter->setPlaceholderText(tr("Search your games"));
}
