// SPDX-FileCopyrightText: 2026 PhoenixEmu contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <cmath>

#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPointF>
#include <QRadialGradient>
#include <QRectF>
#include <QString>

#include "phoenix/util/phoenix_theme.h"

/// The Paper UI's shared design tokens and painters: the warm charcoal surfaces, ember/gold
/// accents, spacing, type scale and the small pieces (ground, rack, Switch 2 pill, empty state)
/// that Home, Grid and List draw alike. Every colour goes through PhoenixTheme::Recolor and every
/// corner through PhoenixTheme::Radius, so Customize's accent, background and shape reach all
/// three views.
namespace Paper {

// --- Palette (base colours; Recolor maps them to the chosen accent and background) ---
inline QColor Ground() {
    return PhoenixTheme::Recolor(QColor(0x11, 0x0D, 0x0A));
}
inline QColor Surface() {
    return PhoenixTheme::Recolor(QColor(0x1A, 0x13, 0x0E));
}
inline QColor SurfaceRaised() {
    return PhoenixTheme::Recolor(QColor(0x24, 0x1A, 0x13));
}
inline QColor SurfaceHover() {
    return PhoenixTheme::Recolor(QColor(0x2B, 0x1F, 0x17));
}
inline QColor SurfaceSelected() {
    return PhoenixTheme::Recolor(QColor(0x32, 0x24, 0x1A));
}
inline QColor Border() {
    return PhoenixTheme::Recolor(QColor(0x3A, 0x2E, 0x25));
}
inline QColor BorderSoft() {
    return PhoenixTheme::Recolor(QColor(0x2E, 0x24, 0x1C));
}
inline QColor Text() {
    return PhoenixTheme::Recolor(QColor(0xF6, 0xEB, 0xDD));
}
inline QColor TextStrong() {
    return PhoenixTheme::Recolor(QColor(0xFF, 0xF4, 0xDA));
}
inline QColor TextMuted() {
    return PhoenixTheme::Recolor(QColor(0xC9, 0xB9, 0xA8));
}
inline QColor TextFaint() {
    return PhoenixTheme::Recolor(QColor(0xA8, 0x99, 0x8A));
}
inline QColor Accent() {
    return PhoenixTheme::Recolor(QColor(0xFF, 0xC8, 0x3D));
}
inline QColor AccentSoft() {
    return PhoenixTheme::Recolor(QColor(0xFF, 0xD9, 0x66));
}
inline QColor Ember() {
    return PhoenixTheme::Recolor(QColor(0xFF, 0x5A, 0x1F));
}
inline QColor EmberLight() {
    return PhoenixTheme::Recolor(QColor(0xFF, 0x8A, 0x3D));
}
inline QColor EmberDeep() {
    return PhoenixTheme::Recolor(QColor(0xE8, 0x9E, 0x10));
}
inline QColor Cream() {
    return PhoenixTheme::Recolor(QColor(0xFF, 0xF4, 0xDA));
}
inline QColor OnAccent() {
    return PhoenixTheme::Recolor(QColor(0x2A, 0x1C, 0x00));
}
inline QColor Switch2Red() {
    return QColor(0xE6, 0x00, 0x12);
}

inline QColor WithAlpha(const QColor& color, int alpha) {
    return QColor(color.red(), color.green(), color.blue(), alpha);
}

// --- Metrics (shared by the Home Library, Grid and List chrome) ---
inline constexpr int TopY = 18;
inline constexpr int BarHeight = 38;
inline constexpr int RoundButton = 38;
inline constexpr int ViewButtonW = 34;
inline constexpr int ViewButtonH = 30;
inline constexpr int ViewGap = 4;
inline constexpr int ViewRowGap = 8;
inline constexpr int TopInset = TopY + BarHeight + ViewRowGap + ViewButtonH;
inline constexpr int BottomInset = 52;
inline constexpr int Gap = 10;

inline int MarginX(int width) {
    return std::clamp(width / 28, 28, 64);
}
inline int SearchWidth(int width) {
    return std::clamp(width / 4, 200, 340);
}
inline int BottomCenterY(int height) {
    return height - 30;
}

// --- Type scale ---
inline QFont Font(const QFont& base, int px, QFont::Weight weight = QFont::Normal) {
    QFont font = base;
    font.setPixelSize(px);
    font.setWeight(weight);
    return font;
}
inline int HeroTitlePx(int height) {
    return std::clamp(height / 12, 26, 60);
}
inline int CardTitlePx(int icon_size) {
    return std::clamp(qRound(std::sqrt(static_cast<double>(std::max(1, icon_size)))), 12, 16);
}

// --- Shared styles (transformed so Customize's accent, background and shape apply) ---
inline QString RoundButtonStyle() {
    return PhoenixTheme::Transform(QStringLiteral(
        "QPushButton { background: rgba(14,11,9,215); border: 1px solid #3A2E25;"
        " border-radius: 19px; padding: 0px; min-width: 0px; min-height: 0px; }"
        "QPushButton:hover { background: rgba(30,22,17,235); border: 1px solid #FF5A1F; }"
        "QPushButton:pressed { background: #3A2E25; border: 1px solid #FFC83D; }"
        "QPushButton:focus { border: 1px solid #FFC83D; }"
        "QPushButton::menu-indicator { image: none; width: 0px; }"));
}

inline QString ViewButtonStyle() {
    return PhoenixTheme::Transform(QStringLiteral(
        "QPushButton { background: rgba(20,16,13,200); border: 1px solid #3A2E25;"
        " border-radius: 10px; padding: 0px; min-width: 0px; min-height: 0px; }"
        "QPushButton:hover { background: rgba(36,26,19,235); border: 1px solid #FF5A1F; }"
        "QPushButton:checked { background: #3A2E25; border: 1px solid #FFC83D; }"
        "QPushButton:focus { border: 1px solid #FFC83D; }"));
}

inline QString SearchPillStyle() {
    return PhoenixTheme::Transform(QStringLiteral(
        "QLineEdit { background: rgba(14,11,9,215); border: 1px solid #3A2E25;"
        " border-radius: 19px; padding: 0px 58px 0px 6px; color: #F6EBDD; font-size: 14px;"
        " selection-background-color: #FFC83D; selection-color: #2A1C00; }"
        "QLineEdit:hover { border: 1px solid rgba(255,90,31,140); }"
        "QLineEdit:focus { background: rgba(20,15,11,235); border: 1px solid #FF5A1F; }"
        "QLineEdit QToolButton { background: transparent; border: none; margin: 0px; padding: 0px; }"));
}

inline QString SearchKeyStyle() {
    return PhoenixTheme::Transform(QStringLiteral(
        "QLabel { color: #A8998A; background: rgba(58,46,37,150);"
        " border: 1px solid rgba(255,220,150,22); border-radius: 6px; padding: 1px 6px;"
        " font-size: 11px; font-weight: 700; }"));
}

// --- Shared painters ---
/// The warm charcoal ground with a faint ember glow at the top left.
inline void PaintGround(QPainter& painter, const QRect& area, int glow_alpha = 22) {
    painter.fillRect(area, Ground());
    QRadialGradient glow{QPointF(area.left() + area.width() * 0.12, area.top()),
                         std::max(area.width(), area.height()) * 0.55};
    const QColor ember = WithAlpha(Ember(), glow_alpha);
    glow.setColorAt(0.0, ember);
    glow.setColorAt(1.0, WithAlpha(ember, 0));
    painter.fillRect(area, glow);
}

/// The cartridge rack: a dark panel with two brass screws at its top corners.
inline void PaintRack(QPainter& painter, const QRectF& panel) {
    QLinearGradient fill{panel.topLeft(), panel.bottomLeft()};
    fill.setColorAt(0.0, PhoenixTheme::Recolor(QColor(0x2A, 0x20, 0x19)));
    fill.setColorAt(1.0, PhoenixTheme::Recolor(QColor(0x17, 0x11, 0x0D)));
    painter.setPen(QPen(Border(), 1.2));
    painter.setBrush(fill);
    painter.drawRoundedRect(panel, PhoenixTheme::Radius(20), PhoenixTheme::Radius(20));
    painter.setPen(Qt::NoPen);
    painter.setBrush(WithAlpha(Accent(), 190));
    painter.drawEllipse(QPointF(panel.left() + 16, panel.top() + 16), 3.5, 3.5);
    painter.drawEllipse(QPointF(panel.right() - 16, panel.top() + 16), 3.5, 3.5);
}

/// The red "NS2" pill at the top right of a cover or frame.
inline void PaintSwitch2Pill(QPainter& painter, const QPointF& top_right, qreal scale = 1.0) {
    const qreal w = 30.0 * scale;
    const qreal h = 17.0 * scale;
    const QRectF pill{top_right.x() - w, top_right.y(), w, h};
    painter.save();
    painter.setPen(Qt::NoPen);
    painter.setBrush(Switch2Red());
    painter.drawRoundedRect(pill, 4.0 * scale, 4.0 * scale);
    QFont font = painter.font();
    font.setPixelSize(std::max(8, qRound(9.0 * scale)));
    font.setWeight(QFont::Black);
    painter.setFont(font);
    painter.setPen(Qt::white);
    painter.drawText(pill, Qt::AlignCenter, QStringLiteral("NS2"));
    painter.restore();
}

/// The ember Play pill under a picked cartridge.
inline void PaintPlayPill(QPainter& painter, const QRectF& play, const QString& label) {
    QLinearGradient fill{play.topLeft(), play.topRight()};
    fill.setColorAt(0, Ember());
    fill.setColorAt(1, EmberLight());
    painter.setPen(Qt::NoPen);
    painter.setBrush(fill);
    painter.drawRoundedRect(play, play.height() / 2, play.height() / 2);
    QPainterPath triangle;
    const QPointF at{play.left() + 14, play.center().y()};
    triangle.moveTo(at + QPointF(-3.5, -5));
    triangle.lineTo(at + QPointF(5, 0));
    triangle.lineTo(at + QPointF(-3.5, 5));
    triangle.closeSubpath();
    painter.setBrush(Qt::white);
    painter.drawPath(triangle);
    QFont font = painter.font();
    font.setPixelSize(12);
    font.setWeight(QFont::Black);
    painter.setFont(font);
    painter.setPen(Qt::white);
    painter.drawText(play.adjusted(14, 0, 0, 0), Qt::AlignCenter, label);
}

/// A quiet empty state: an ember disc with a grid mark, a title and a hint, centred in `area`.
inline void PaintEmptyState(QPainter& painter, const QRect& area, const QString& title,
                            const QString& hint) {
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    const QFont base = painter.font();
    const QFont title_font = Font(base, 18, QFont::Bold);
    const QFont hint_font = Font(base, 13);
    const QFontMetrics title_metrics{title_font};
    const QFontMetrics hint_metrics{hint_font};
    const int icon = 56;
    const int gap = 14;
    const int title_h = title_metrics.height();
    const int hint_h = hint.isEmpty() ? 0 : hint_metrics.height();
    const int total = icon + gap + title_h + (hint_h ? 6 + hint_h : 0);
    const qreal top = area.top() + std::max(24.0, (area.height() - total) / 2.0);
    const qreal cx = area.left() + area.width() / 2.0;

    const QRectF disc{cx - icon / 2.0, top, static_cast<qreal>(icon), static_cast<qreal>(icon)};
    const QColor accent = Accent();
    painter.setPen(QPen(WithAlpha(accent, 70), 1.0));
    painter.setBrush(WithAlpha(accent, 22));
    painter.drawEllipse(disc);
    painter.setPen(QPen(accent, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(accent);
    const QPointF c = disc.center();
    for (const QPointF& at : {QPointF(-8, -8), QPointF(3, -8), QPointF(-8, 3), QPointF(3, 3)}) {
        painter.drawRoundedRect(QRectF(c + at, QSizeF(5, 5)), 1.4, 1.4);
    }

    qreal y = top + icon + gap;
    painter.setFont(title_font);
    painter.setPen(TextStrong());
    painter.drawText(QRectF(area.left(), y, area.width(), title_h),
                     Qt::AlignHCenter | Qt::AlignTop, title);
    y += title_h;
    if (!hint.isEmpty()) {
        y += 6;
        painter.setFont(hint_font);
        painter.setPen(TextMuted());
        const QString shown =
            hint_metrics.elidedText(hint, Qt::ElideRight, std::max(80, area.width() - 48));
        painter.drawText(QRectF(area.left() + 24, y, area.width() - 48, hint_h),
                         Qt::AlignHCenter | Qt::AlignTop, shown);
    }
    painter.restore();
}

} // namespace Paper
