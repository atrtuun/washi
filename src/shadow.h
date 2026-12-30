#pragma once

#include <QPainter>
#include <QPixmap>
#include <QRect>

namespace washi::shadow {

struct RoundedShadowPatch {
    QPixmap pixmap;
    int marginLeft = 0;
    int marginTop = 0;
    int marginRight = 0;
    int marginBottom = 0;
};

RoundedShadowPatch roundedShadowPatch(
    double dpr,
    int blur,
    int offsetY,
    int alpha,
    int gutter,
    int radius);

void paintRoundedShadow(
    QPainter &painter,
    const QRect &targetRect,
    double dpr,
    int blur,
    int offsetY,
    int alpha,
    int gutter,
    int radius);

QPixmap circleShadowPixmap(
    double dpr,
    int diameter,
    int gutter,
    int blur,
    int offsetY,
    int alpha);

void paintCircleShadow(
    QPainter &painter,
    const QRect &targetRect,
    double dpr,
    int diameter,
    int gutter,
    int blur,
    int offsetY,
    int alpha,
    double scale = 1.0,
    double opacity = 1.0);

}  // namespace washi::shadow
