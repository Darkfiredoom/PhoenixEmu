// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <cmath>

#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QSize>

#include "phoenix/game/paper_icons.h"
#include "phoenix/util/phoenix_theme.h"

QPixmap PaperCardsIcon() {
    QPixmap pixmap(40, 40);
    pixmap.fill(Qt::transparent);
    QPainter painter{&pixmap};
    painter.setRenderHint(QPainter::Antialiasing);
    painter.scale(2.0, 2.0);
    const QColor colour = PhoenixTheme::Recolor(QColor(0xFF, 0xD9, 0x66));
    painter.setPen(QPen(colour, 1.4));
    painter.setBrush(PhoenixTheme::Recolor(QColor(0xFF, 0xD9, 0x66, 60)));
    painter.drawRoundedRect(QRectF(2.5, 6.5, 9, 11), 2, 2);
    painter.setBrush(colour);
    painter.drawRoundedRect(QRectF(8.5, 2.5, 9, 11), 2, 2);
    return pixmap;
}

QIcon PaperSpeakerIcon(bool playing) {
    QPixmap pixmap(48, 48);
    pixmap.fill(Qt::transparent);
    QPainter painter{&pixmap};
    painter.setRenderHint(QPainter::Antialiasing);
    painter.scale(48.0 / 20.0, 48.0 / 20.0);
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
    QPixmap pixmap(QSize(40, 40));
    pixmap.setDevicePixelRatio(2.0);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor ink{0xF6, 0xEB, 0xDD};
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
    default:
        p.drawRoundedRect(QRectF(5.5, 3.5, 9, 13), 1.6, 1.6);
        p.drawRoundedRect(QRectF(7.5, 6.5, 5, 6), 0.8, 0.8);
        break;
    }
    p.end();
    return QIcon(pixmap);
}
