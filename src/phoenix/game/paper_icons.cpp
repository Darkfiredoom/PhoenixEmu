// SPDX-FileCopyrightText: 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cmath>
#include <functional>

#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QSize>

#include "phoenix/game/paper_icons.h"
#include "phoenix/util/phoenix_theme.h"

namespace {

constexpr qreal IconLogical = 20.0;
constexpr qreal IconPixels = 40.0;

QColor Ink() {
    return PhoenixTheme::Recolor(QColor(0xF6, 0xEB, 0xDD));
}

QColor AccentInk() {
    return PhoenixTheme::Recolor(QColor(0xFF, 0xC8, 0x3D));
}

/// Draws one icon at 2x into a 20x20 logical box.
QPixmap DrawIcon(int kind, const QColor& ink, bool filled_star = false) {
    QPixmap pixmap(QSize(IconPixels, IconPixels));
    pixmap.setDevicePixelRatio(2.0);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(ink, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    switch (kind) {
    case 0:
        for (const QPointF at : {QPointF(4, 4), QPointF(11, 4), QPointF(4, 11), QPointF(11, 11)}) {
            p.setBrush(ink);
            p.drawRoundedRect(QRectF(at, QSizeF(5, 5)), 1.2, 1.2);
        }
        break;
    case 1:
        for (const qreal y : {5.0, 10.0, 15.0}) {
            p.drawLine(QPointF(4, y), QPointF(16, y));
        }
        break;
    case 2:
        p.drawRoundedRect(QRectF(6, 3, 8.5, 14), 1.5, 1.5);
        p.drawLine(QPointF(6, 6), QPointF(14.5, 6));
        break;
    case 4: {
        // A gear: a ring with eight teeth.
        const QPointF c{10, 10};
        for (int i = 0; i < 8; ++i) {
            const qreal a = i * 3.14159265358979 / 4;
            p.drawLine(c + QPointF(std::cos(a) * 5.6, std::sin(a) * 5.6),
                       c + QPointF(std::cos(a) * 8.0, std::sin(a) * 8.0));
        }
        p.drawEllipse(c, 5.4, 5.4);
        p.drawEllipse(c, 2.2, 2.2);
        break;
    }
    case 6:
        p.setPen(QPen(ink, 2.0, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(10, 4), QPointF(10, 16));
        p.drawLine(QPointF(4, 10), QPointF(16, 10));
        break;
    case 5:
        p.drawEllipse(QPointF(8.5, 8.5), 5, 5);
        p.drawLine(QPointF(12.2, 12.2), QPointF(16.5, 16.5));
        break;
    case 7: {
        // Play: a solid triangle.
        QPainterPath triangle;
        triangle.moveTo(6.5, 4.5);
        triangle.lineTo(15.5, 10);
        triangle.lineTo(6.5, 15.5);
        triangle.closeSubpath();
        p.setPen(Qt::NoPen);
        p.setBrush(ink);
        p.drawPath(triangle);
        break;
    }
    case 8:
        // User: a head and shoulders.
        p.drawEllipse(QPointF(10, 7), 3.2, 3.2);
        p.drawArc(QRectF(4.5, 11.5, 11, 9), 20 * 16, 140 * 16);
        break;
    case 9:
        p.drawLine(QPointF(5.5, 8), QPointF(10, 12.5));
        p.drawLine(QPointF(10, 12.5), QPointF(14.5, 8));
        break;
    case 10:
        p.setPen(Qt::NoPen);
        p.setBrush(ink);
        for (const qreal x : {5.5, 10.0, 14.5}) {
            p.drawEllipse(QPointF(x, 10), 1.5, 1.5);
        }
        break;
    case 11:
        p.setPen(QPen(ink, 1.8, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(5.5, 5.5), QPointF(14.5, 14.5));
        p.drawLine(QPointF(14.5, 5.5), QPointF(5.5, 14.5));
        break;
    case 12:
    case 13: {
        QPainterPath star;
        for (int i = 0; i < 10; ++i) {
            const qreal r = (i % 2 == 0) ? 7.2 : 3.2;
            const qreal a = -3.14159265358979 / 2 + i * 3.14159265358979 / 5;
            const QPointF at{10 + std::cos(a) * r, 10.4 + std::sin(a) * r};
            if (i == 0) {
                star.moveTo(at);
            } else {
                star.lineTo(at);
            }
        }
        star.closeSubpath();
        if (filled_star || kind == 13) {
            p.setPen(Qt::NoPen);
            p.setBrush(ink);
        }
        p.drawPath(star);
        break;
    }
    case 14:
        p.drawLine(QPointF(4.5, 7), QPointF(15.5, 7));
        p.drawLine(QPointF(12.5, 4), QPointF(15.5, 7));
        p.drawLine(QPointF(15.5, 13), QPointF(4.5, 13));
        p.drawLine(QPointF(7.5, 16), QPointF(4.5, 13));
        break;
    case 15:
        p.drawLine(QPointF(8, 5.5), QPointF(12.5, 10));
        p.drawLine(QPointF(12.5, 10), QPointF(8, 14.5));
        break;
    default:
        p.drawRoundedRect(QRectF(5.5, 3.5, 9, 13), 1.6, 1.6);
        p.drawRoundedRect(QRectF(7.5, 6.5, 5, 6), 0.8, 0.8);
        break;
    }
    p.end();
    return pixmap;
}

QIcon MakeIcon(int kind, bool filled_star = false) {
    const QColor ink = Ink();
    const QColor accent = AccentInk();
    QIcon icon;
    icon.addPixmap(DrawIcon(kind, ink, filled_star), QIcon::Normal, QIcon::Off);
    icon.addPixmap(DrawIcon(kind, accent, filled_star), QIcon::Normal, QIcon::On);
    icon.addPixmap(DrawIcon(kind, ink, filled_star), QIcon::Active, QIcon::Off);
    icon.addPixmap(DrawIcon(kind, accent, filled_star), QIcon::Active, QIcon::On);
    QColor disabled = ink;
    disabled.setAlpha(90);
    icon.addPixmap(DrawIcon(kind, disabled, filled_star), QIcon::Disabled, QIcon::Off);
    icon.addPixmap(DrawIcon(kind, disabled, filled_star), QIcon::Disabled, QIcon::On);
    return icon;
}

} // namespace

QPixmap PaperCardsIcon() {
    QPixmap pixmap(QSize(IconPixels, IconPixels));
    pixmap.setDevicePixelRatio(2.0);
    pixmap.fill(Qt::transparent);
    QPainter painter{&pixmap};
    painter.setRenderHint(QPainter::Antialiasing);
    const QColor colour = PhoenixTheme::Recolor(QColor(0xFF, 0xD9, 0x66));
    painter.setPen(QPen(colour, 1.4));
    painter.setBrush(PhoenixTheme::Recolor(QColor(0xFF, 0xD9, 0x66, 60)));
    painter.drawRoundedRect(QRectF(2.5, 6.5, 9, 11), 2, 2);
    painter.setBrush(colour);
    painter.drawRoundedRect(QRectF(8.5, 2.5, 9, 11), 2, 2);
    return pixmap;
}

QIcon PaperSpeakerIcon(bool playing) {
    QPixmap pixmap(QSize(IconPixels, IconPixels));
    pixmap.setDevicePixelRatio(2.0);
    pixmap.fill(Qt::transparent);
    QPainter painter{&pixmap};
    painter.setRenderHint(QPainter::Antialiasing);
    const QColor colour = PhoenixTheme::Recolor(QColor(0xFF, 0xD9, 0x66));
    QPainterPath speaker;
    speaker.moveTo(2.5, 7.5);
    speaker.lineTo(6, 7.5);
    speaker.lineTo(10, 3.5);
    speaker.lineTo(10, 16.5);
    speaker.lineTo(6, 12.5);
    speaker.lineTo(2.5, 12.5);
    speaker.closeSubpath();
    painter.setPen(Qt::NoPen);
    painter.setBrush(colour);
    painter.drawPath(speaker);
    QPen pen{colour, 1.6};
    pen.setCapStyle(Qt::RoundCap);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    if (playing) {
        painter.drawArc(QRectF(8.5, 6.5, 5, 7), -60 * 16, 120 * 16);
        painter.drawArc(QRectF(8.5, 3.5, 9, 13), -60 * 16, 120 * 16);
    } else {
        painter.drawLine(QPointF(12.5, 7.5), QPointF(17, 12.5));
        painter.drawLine(QPointF(17, 7.5), QPointF(12.5, 12.5));
    }
    return QIcon{pixmap};
}

QIcon PaperViewIcon(int kind) {
    return MakeIcon(kind);
}

QIcon PaperStarIcon(bool filled) {
    return MakeIcon(filled ? 13 : 12, filled);
}

QIcon PaperPlayIcon() {
    QPixmap pixmap(QSize(IconPixels, IconPixels));
    pixmap.setDevicePixelRatio(2.0);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath triangle;
    triangle.moveTo(6.5, 4.5);
    triangle.lineTo(15.5, 10);
    triangle.lineTo(6.5, 15.5);
    triangle.closeSubpath();
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0xFF, 0xF6, 0xE8));
    p.drawPath(triangle);
    return QIcon{pixmap};
}
