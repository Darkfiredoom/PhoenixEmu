// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QApplication>
#include <QHeaderView>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QScroller>
#include <QScrollerProperties>
#include <QStyledItemDelegate>

#include "qt_common/config/uisettings.h"
#include "qt_common/game_list/game_list_p.h"
#include "qt_common/game_list/model.h"
#include "phoenix/game/common.h"
#include "phoenix/game/game_tree.h"
#include "phoenix/game/paper_chrome.h"
#include "phoenix/game/paper_style.h"
#include "phoenix/util/phoenix_theme.h"

namespace {

class GameTreePaperDelegate final : public QStyledItemDelegate {
public:
    explicit GameTreePaperDelegate(QTreeView* view) : QStyledItemDelegate{view}, m_view{view} {}

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QSize base = QStyledItemDelegate::sizeHint(option, index);
        const bool is_folder = !index.parent().isValid();
        base.setHeight(is_folder ? 40 : 58);
        return base;
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override {
        if (!index.isValid()) {
            return;
        }
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->setRenderHint(QPainter::SmoothPixmapTransform);

        const bool is_folder = !index.parent().isValid();
        const bool selected = (option.state & QStyle::State_Selected) != 0;
        const bool hovered = (option.state & QStyle::State_MouseOver) != 0;
        const int col_count = index.model() ? index.model()->columnCount(index.parent()) : 1;
        const bool first_col = index.column() == 0;
        const bool last_col = index.column() == col_count - 1;
        const qreal radius = PhoenixTheme::Radius(is_folder ? 10.0 : 12.0);

        // One surface across the whole row, whatever the column count.
        const qreal full_left = m_view->columnViewportPosition(0) + 8.0;
        const qreal full_right =
            m_view->columnViewportPosition(col_count - 1) + m_view->columnWidth(col_count - 1) - 8.0;
        const QRectF row_rect{full_left, option.rect.top() + 3.0,
                              std::max(10.0, full_right - full_left), option.rect.height() - 6.0};
        const QRectF cell_rect =
            QRectF(option.rect).adjusted(first_col ? 8 : 0, 3, last_col ? -8 : 0, -3);

        if (is_folder) {
            const auto type = index.data(GameListItem::TypeRole).value<GameListItemType>();
            if (type == GameListItemType::AddDir) {
                if (first_col) {
                    if (hovered) {
                        painter->setPen(QPen(Paper::WithAlpha(Paper::Ember(), 70), 1.0));
                        painter->setBrush(PhoenixTheme::Recolor(QColor(0x22, 0x19, 0x12)));
                        painter->drawRoundedRect(row_rect, radius, radius);
                    }
                    const QPointF c{cell_rect.left() + 18.0, row_rect.center().y()};
                    painter->setPen(QPen(Paper::Accent(), 2.0, Qt::SolidLine, Qt::RoundCap));
                    painter->drawLine(c + QPointF(-4.5, 0.0), c + QPointF(4.5, 0.0));
                    painter->drawLine(c + QPointF(0.0, -4.5), c + QPointF(0.0, 4.5));
                    QFont f = Paper::Font(option.font, 12, QFont::Bold);
                    painter->setFont(f);
                    painter->setPen(Paper::TextMuted());
                    painter->drawText(cell_rect.adjusted(34, 0, -12, 0),
                                      Qt::AlignVCenter | Qt::AlignLeft,
                                      painter->fontMetrics().elidedText(
                                          index.data(Qt::DisplayRole).toString(), Qt::ElideRight,
                                          qRound(cell_rect.width() - 46)));
                }
                painter->restore();
                return;
            }
            if (first_col) {
                const QColor fill = PhoenixTheme::Recolor(hovered ? QColor(0x26, 0x1C, 0x15)
                                                                  : QColor(0x1E, 0x16, 0x10));
                painter->setPen(QPen(
                    hovered ? Paper::WithAlpha(Paper::Ember(), 90) : Paper::BorderSoft(), 1.0));
                painter->setBrush(fill);
                painter->drawRoundedRect(row_rect, radius, radius);

                const bool expanded = m_view->isExpanded(index);
                const QPointF c{cell_rect.left() + 18.0, row_rect.center().y()};
                QPainterPath chev;
                if (expanded) {
                    chev.moveTo(c + QPointF(-4.5, -2.5));
                    chev.lineTo(c + QPointF(0.0, 3.0));
                    chev.lineTo(c + QPointF(4.5, -2.5));
                } else {
                    chev.moveTo(c + QPointF(-2.5, -4.5));
                    chev.lineTo(c + QPointF(3.0, 0.0));
                    chev.lineTo(c + QPointF(-2.5, 4.5));
                }
                painter->setPen(QPen(Paper::Accent(), 2.0, Qt::SolidLine, Qt::RoundCap,
                                     Qt::RoundJoin));
                painter->setBrush(Qt::NoBrush);
                painter->drawPath(chev);

                QFont f = Paper::Font(option.font, 13, QFont::Bold);
                painter->setFont(f);
                painter->setPen(Paper::Text());
                const QString title = index.data(Qt::DisplayRole).toString();
                const int children = index.model() ? index.model()->rowCount(index) : 0;
                const QString count =
                    children > 0 ? QCoreApplication::translate("GameTree", "%n game(s)", nullptr,
                                                               children)
                                 : QString{};
                const QFontMetrics metrics{f};
                const int count_w = count.isEmpty() ? 0 : metrics.horizontalAdvance(count) + 14;
                if (!count.isEmpty()) {
                    QFont cf = Paper::Font(option.font, 11);
                    painter->setFont(cf);
                    painter->setPen(Paper::TextMuted());
                    painter->drawText(row_rect.adjusted(34, 0, -14, 0),
                                      Qt::AlignVCenter | Qt::AlignRight, count);
                    painter->setFont(f);
                    painter->setPen(Paper::Text());
                }
                painter->drawText(cell_rect.adjusted(34, 0, -12 - count_w, 0),
                                  Qt::AlignVCenter | Qt::AlignLeft,
                                  metrics.elidedText(title, Qt::ElideRight,
                                                     qRound(cell_rect.width() - 46 - count_w)));
            }
            painter->restore();
            return;
        }

        // Game row: a quiet Paper surface that lifts on hover and lights its edge when picked.
        const QColor fill = PhoenixTheme::Recolor(selected ? QColor(0x2E, 0x21, 0x18)
                                                           : QColor(0x24, 0x1A, 0x13));
        if (first_col && (selected || hovered)) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(fill);
            painter->drawRoundedRect(row_rect, radius, radius);
            const QColor border = selected ? Paper::Accent()
                                           : Paper::WithAlpha(Paper::Ember(), 70);
            painter->setPen(QPen(border, selected ? 1.5 : 1.0));
            painter->setBrush(Qt::NoBrush);
            painter->drawRoundedRect(row_rect, radius, radius);
        }

        if (selected && first_col) {
            const QRectF bar{row_rect.left() + 4.0, row_rect.top() + 10.0, 3.5,
                             row_rect.height() - 20.0};
            painter->setPen(Qt::NoPen);
            painter->setBrush(Paper::Ember());
            painter->drawRoundedRect(bar, 1.75, 1.75);
        }

        if (first_col) {
            const QPixmap icon = index.data(Qt::DecorationRole).value<QPixmap>();
            qreal text_left = cell_rect.left() + 16.0;
            if (!icon.isNull()) {
                const QRectF icon_rect{cell_rect.left() + 14.0, row_rect.center().y() - 20.0,
                                       40.0, 40.0};
                QPainterPath clip;
                clip.addRoundedRect(icon_rect, PhoenixTheme::Radius(8.0),
                                    PhoenixTheme::Radius(8.0));
                painter->save();
                painter->setClipPath(clip);
                painter->drawPixmap(icon_rect.toRect(), icon);
                painter->restore();
                text_left = icon_rect.right() + 12.0;
            }
            const bool is_switch2 = index.data(GameListItemPath::Switch2Role).toBool();
            qreal right_pad = 12.0;
            if (is_switch2 && cell_rect.width() > 160.0) {
                Paper::PaintSwitch2Pill(
                    *painter, QPointF(cell_rect.right() - 10.0, row_rect.center().y() - 8.5));
                right_pad = 50.0;
            }
            const QStringList lines = index.data(Qt::DisplayRole).toString().split(QLatin1Char('\n'));
            const QString title = lines.isEmpty() ? QString{} : lines.first();
            const QString subtitle = lines.size() > 1 ? lines.mid(1).join(QStringLiteral("  ·  "))
                                                      : QString{};
            QFont tf = Paper::Font(option.font, 13, QFont::Bold);
            painter->setFont(tf);
            painter->setPen(selected ? PhoenixTheme::Readable(Paper::Cream(), fill)
                                     : Paper::Text());
            const QRectF text_rect{text_left, row_rect.top() + 6.0,
                                   std::max(10.0, cell_rect.right() - right_pad - text_left),
                                   row_rect.height() - 12.0};
            if (subtitle.isEmpty()) {
                painter->drawText(text_rect, Qt::AlignVCenter | Qt::AlignLeft,
                                  painter->fontMetrics().elidedText(
                                      title, Qt::ElideRight, qRound(text_rect.width())));
            } else {
                const QRectF top_r{text_rect.left(), text_rect.top(), text_rect.width(),
                                   text_rect.height() * 0.54};
                const QRectF bot_r{text_rect.left(), top_r.bottom(), text_rect.width(),
                                   text_rect.height() * 0.46};
                painter->drawText(top_r, Qt::AlignBottom | Qt::AlignLeft,
                                  painter->fontMetrics().elidedText(
                                      title, Qt::ElideRight, qRound(top_r.width())));
                QFont sf = Paper::Font(option.font, 11);
                painter->setFont(sf);
                painter->setPen(Paper::TextMuted());
                painter->drawText(bot_r, Qt::AlignTop | Qt::AlignLeft,
                                  painter->fontMetrics().elidedText(
                                      subtitle, Qt::ElideRight, qRound(bot_r.width())));
            }
        } else {
            QFont mf = Paper::Font(option.font, 12);
            painter->setFont(mf);
            painter->setPen(selected ? Paper::Text() : Paper::TextMuted());
            const QString text = index.data(Qt::DisplayRole).toString();
            painter->drawText(cell_rect.adjusted(10, 0, -10, 0), Qt::AlignVCenter | Qt::AlignLeft,
                              painter->fontMetrics().elidedText(
                                  text, Qt::ElideRight, qRound(cell_rect.width() - 20)));
        }
        painter->restore();
    }

private:
    QTreeView* m_view;
};

} // namespace

GameTree::GameTree(QWidget* parent) : QTreeView{parent} {
    setAlternatingRowColors(false);
    setRootIsDecorated(false);
    setUniformRowHeights(false);
    setIndentation(16);
    setSelectionMode(QHeaderView::SingleSelection);
    setSelectionBehavior(QHeaderView::SelectRows);
    setVerticalScrollMode(QHeaderView::ScrollPerPixel);
    setHorizontalScrollMode(QHeaderView::ScrollPerPixel);
    setSortingEnabled(true);
    setEditTriggers(QHeaderView::NoEditTriggers);
    setContextMenuPolicy(Qt::CustomContextMenu);
    setAttribute(Qt::WA_AcceptTouchEvents, true);
    setFrameShape(QFrame::NoFrame);
    viewport()->setAutoFillBackground(false);
    setItemDelegate(new GameTreePaperDelegate(this));
    ApplyPaperTheme();

    m_chrome = new PaperChrome(this, PaperChrome::Mode::List, this);
    connect(this, &QTreeView::expanded, this, &GameTree::OnItemExpanded);
    connect(this, &QTreeView::collapsed, this, &GameTree::OnItemExpanded);
}

void GameTree::updateGeometries() {
    if (m_updating_geometries) {
        return;
    }
    m_updating_geometries = true;
    QTreeView::updateGeometries();
    const int header_height = header() != nullptr ? header()->height() : 0;
    setViewportMargins(0, header_height + PaperChrome::TopInset, 0, PaperChrome::BottomInset);
    m_updating_geometries = false;
    if (m_chrome != nullptr) {
        m_chrome->SetTopY(header_height + Paper::TopY);
        m_chrome->Relayout();
    }
}

void GameTree::resizeEvent(QResizeEvent* event) {
    QTreeView::resizeEvent(event);
    if (m_chrome != nullptr) {
        const int header_height = header() != nullptr ? header()->height() : 0;
        m_chrome->SetTopY(header_height + Paper::TopY);
        m_chrome->Relayout();
    }
}

void GameTree::ApplyPaperTheme() {
    m_theme_generation = PhoenixTheme::Generation();
    setStyleSheet(PhoenixTheme::Transform(QStringLiteral(
        "QTreeView { background: #110D0A; border: none; outline: 0; padding: 6px 4px; }"
        "QTreeView::item { border: none; background: transparent; }"
        "QHeaderView { background: transparent; }"
        "QHeaderView::section { background: #17110D; color: #A8998A; font-weight: 700; "
        "font-size: 11px; padding: 8px 14px; border: none; border-bottom: 1px solid #2E241C; }"
        "QHeaderView::section:hover { color: #FFF4DA; background: #1E1610; }"
        "QScrollBar:vertical { background: transparent; width: 10px; margin: 4px 2px; }"
        "QScrollBar::handle:vertical { background: rgba(255, 200, 61, 80); border-radius: 4px; min-height: 28px; }"
        "QScrollBar::handle:vertical:hover { background: rgba(255, 90, 31, 180); }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; }")));
}

void GameTree::paintEvent(QPaintEvent* event) {
    if (m_theme_generation != PhoenixTheme::Generation()) {
        ApplyPaperTheme();
    }
    if (m_chrome != nullptr) {
        m_chrome->SetSelectedGame(currentIndex());
        m_chrome->Relayout();
    }
    QPainter painter{viewport()};
    const QRect area = viewport()->rect();
    Paper::PaintGround(painter, area, 20);
    painter.end();

    // Count the games the filter leaves: an empty library or a search with no hits gets a quiet
    // empty state instead of a blank list.
    int total = 0;
    int visible = 0;
    if (model() != nullptr) {
        const int rows = model()->rowCount();
        const QModelIndex root;
        for (int i = 0; i < rows; ++i) {
            const QModelIndex top = model()->index(i, 0);
            if (isRowHidden(i, root)) {
                continue;
            }
            const auto type = top.data(GameListItem::TypeRole).value<GameListItemType>();
            if (type == GameListItemType::AddDir || type == GameListItemType::Favorites) {
                continue;
            }
            if (model()->hasChildren(top)) {
                const int children = model()->rowCount(top);
                for (int j = 0; j < children; ++j) {
                    ++total;
                    if (!isRowHidden(j, top)) {
                        ++visible;
                    }
                }
            } else {
                ++total;
                ++visible;
            }
        }
    }
    if (visible == 0) {
        QPainter empty{viewport()};
        empty.setRenderHint(QPainter::Antialiasing);
        Paper::PaintEmptyState(empty, area,
                               total == 0 ? tr("Your library is empty")
                                          : tr("No games match your search"),
                               total == 0
                                   ? tr("Add a folder with games with the + button at the top right.")
                                   : tr("Try a different name, or clear the search with Esc."));
        return;
    }
    QTreeView::paintEvent(event);
}

void GameTree::SetModel(GameListModel* model) {
    QTreeView::setModel(model);
    LoadInterfaceLayout();
    UpdateColumnVisibility(model);
    connect(selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this](const QModelIndex& current) {
                if (m_chrome != nullptr) {
                    m_chrome->SetSelectedGame(current);
                }
            });
    if (m_chrome != nullptr) {
        m_chrome->SetSelectedGame(currentIndex());
    }
}

void GameTree::OnItemExpanded(const QModelIndex& item) {
    const auto type = item.data(GameListItem::TypeRole).value<GameListItemType>();
    const bool is_dir = type == GameListItemType::CustomDir || type == GameListItemType::SdmcDir ||
                        type == GameListItemType::UserNandDir ||
                        type == GameListItemType::SysNandDir;
    const bool is_fave = type == GameListItemType::Favorites;
    if (!is_dir && !is_fave) {
        return;
    }
    const bool is_expanded = isExpanded(item);
    if (is_fave) {
        UISettings::values.favorites_expanded = is_expanded;
        return;
    }
    const int item_dir_index = item.data(GameListDir::GameDirRole).toInt();
    UISettings::values.game_dirs[item_dir_index].expanded = is_expanded;
}

void GameTree::SaveInterfaceLayout() {
    UISettings::values.gamelist_header_state = header()->saveState();
}

void GameTree::LoadInterfaceLayout() {
    auto* hdr = header();

    if (hdr->restoreState(UISettings::values.gamelist_header_state))
        return;

    hdr->resizeSection(GameListModel::COLUMN_NAME, 840);
}

void GameTree::UpdateColumnVisibility(GameListModel* model) {
    Q_UNUSED(model)
    setColumnHidden(GameListModel::COLUMN_ADD_ONS, !UISettings::values.show_add_ons);
    setColumnHidden(GameListModel::COLUMN_FILE_TYPE, !UISettings::values.show_types);
    setColumnHidden(GameListModel::COLUMN_SIZE, !UISettings::values.show_size);
    setColumnHidden(GameListModel::COLUMN_PLAY_TIME, !UISettings::values.show_play_time);
}

QModelIndex GameTree::GetFilterResult() const {
    QModelIndex result;

    auto* model = qobject_cast<GameListModel*>(QTreeView::model());
    if (!model)
        return {};

    for (int i = 1; i < model->rowCount() - 1; ++i) {
        const QStandardItem* folder = model->item(i, 0);
        const QModelIndex folder_index = folder->index();
        const int children_count = folder->rowCount();

        for (int j = 0; j < children_count; ++j) {
            if (isRowHidden(j, folder_index)) {
                continue;
            }
            if (result.isValid()) {
                return {};
            }
            result = folder->child(j, 0)->index();
        }
    }

    return result;
}

int GameTree::FilterClosedResultCount(GameListModel* model) {
    int children_total = 0;

    auto hide_favorites_row = UISettings::values.favorited_ids.size() == 0;
    setRowHidden(0, model->invisibleRootItem()->index(), hide_favorites_row);

    for (int i = 1; i < model->rowCount() - 1; ++i) {
        auto* folder = model->item(i, 0);
        const QModelIndex folder_index = folder->index();
        const int children_count = folder->rowCount();
        for (int j = 0; j < children_count; ++j) {
            ++children_total;
            setRowHidden(j, folder_index, false);
        }
    }

    return children_total;
}

void GameTree::ApplyFilter(const QString& edit_filter_text, GameListModel* model) {
    int children_total = 0;
    int result_count = 0;

    if (edit_filter_text.isEmpty() && UISettings::values.library_platform.GetValue() == 0) {
        children_total = FilterClosedResultCount(model);
        emit FilterResultReady(children_total, children_total);
        return;
    }

    setRowHidden(0, model->invisibleRootItem()->index(), true);

    for (int i = 1; i < model->rowCount() - 1; ++i) {
        auto* folder = model->item(i, 0);
        const QModelIndex folder_index = folder->index();
        const int children_count = folder->rowCount();

        for (int j = 0; j < children_count; ++j) {
            ++children_total;

            const QStandardItem* child = folder->child(j, 0);

            if (Phoenix::FilterMatches(edit_filter_text, child)) {
                setRowHidden(j, folder_index, false);
                ++result_count;
            } else {
                setRowHidden(j, folder_index, true);
            }
        }
    }

    // Return activates the current game, so don't leave it on one the search hid.
    const QModelIndex current = currentIndex();
    if (current.isValid() && isRowHidden(current.row(), current.parent())) {
        QModelIndex first_shown;
        for (int i = 1; i < model->rowCount() - 1 && !first_shown.isValid(); ++i) {
            auto* folder = model->item(i, 0);
            const QModelIndex folder_index = folder->index();
            for (int j = 0; j < folder->rowCount(); ++j) {
                if (!isRowHidden(j, folder_index)) {
                    first_shown = folder->child(j, 0)->index();
                    break;
                }
            }
        }
        setCurrentIndex(first_shown);
    }

    emit FilterResultReady(result_count, children_total);
}
