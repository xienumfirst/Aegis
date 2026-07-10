#include "gui/PipelineIndicator.h"

#include "gui/Theme.h"

#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QSizePolicy>
#include <QVector>

namespace {

QColor colorFromToken(const char *token)
{
    return QColor(QString::fromLatin1(token));
}

QColor withAlpha(const QColor &color, int alpha)
{
    QColor result = color;
    result.setAlpha(alpha);
    return result;
}

} // namespace

PipelineIndicator::PipelineIndicator(QWidget *parent)
    : QWidget(parent),
      stages_({
          QStringLiteral("源文件"),
          QStringLiteral("筛选"),
          QStringLiteral("压缩"),
          QStringLiteral("加密"),
          QStringLiteral("写入备份集")
      })
{
    setMinimumHeight(110);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void PipelineIndicator::setStages(const QStringList &stages)
{
    if (stages.isEmpty()) {
        return;
    }
    stages_ = stages;
    if (activeStage_ >= stages_.size()) {
        activeStage_ = stages_.size() - 1;
    }
    update();
}

void PipelineIndicator::setDirection(Direction direction)
{
    direction_ = direction;
    update();
}

void PipelineIndicator::setStage(int stageIndex)
{
    activeStage_ = qBound(-1, stageIndex, stages_.size() - 1);
    update();
}

void PipelineIndicator::advanceToStage(int stageIndex)
{
    const int boundedStage = qBound(-1, stageIndex, stages_.size() - 1);
    if (boundedStage <= activeStage_) {
        return;
    }
    activeStage_ = boundedStage;
    update();
}

void PipelineIndicator::reset()
{
    setStage(-1);
}

QSize PipelineIndicator::minimumSizeHint() const
{
    return QSize(520, 108);
}

void PipelineIndicator::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event)

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);

    const int count = stages_.size();
    if (count <= 0) {
        return;
    }

    const QColor teal = colorFromToken(backup::gui::ThemeColors::AccentTeal);
    const QColor bgField = colorFromToken(backup::gui::ThemeColors::BgField);
    const QColor borderField = colorFromToken(backup::gui::ThemeColors::BorderField);
    const QColor muted = colorFromToken(backup::gui::ThemeColors::TextMuted);
    const QColor secondary = colorFromToken(backup::gui::ThemeColors::TextSecondary);

    const qreal circleSize = 34.0;
    const qreal radius = circleSize / 2.0;
    const qreal top = 28.0;
    const qreal labelTop = top + circleSize + 14.0;
    const qreal left = 26.0;
    const qreal right = width() - 26.0;
    const qreal usableWidth = qMax<qreal>(1.0, right - left);

    QVector<QPointF> centers;
    centers.reserve(count);
    for (int i = 0; i < count; ++i) {
        const qreal ratio = count == 1 ? 0.0 : static_cast<qreal>(i) / (count - 1);
        centers.append(QPointF(left + usableWidth * ratio, top + radius));
    }

    for (int i = 0; i < count - 1; ++i) {
        const bool completed = i < activeStage_;
        painter.setPen(QPen(completed ? teal : borderField, 2));
        const QPointF start(centers.at(i).x() + radius + 12.0, centers.at(i).y());
        const QPointF end(centers.at(i + 1).x() - radius - 12.0, centers.at(i + 1).y());
        painter.drawLine(start, end);
    }

    for (int visualIndex = 0; visualIndex < count; ++visualIndex) {
        const int logicalIndex = direction_ == Direction::Forward
                                     ? visualIndex
                                     : count - visualIndex - 1;
        const bool active = logicalIndex <= activeStage_;
        const QPointF center = centers.at(visualIndex);
        const QRectF circle(center.x() - radius, center.y() - radius, circleSize, circleSize);

        painter.setPen(QPen(active ? teal : borderField, 1.4));
        painter.setBrush(active ? withAlpha(teal, 32) : bgField);
        painter.drawEllipse(circle);

        drawStageIcon(&painter, logicalIndex, circle.adjusted(9, 9, -9, -9), active ? teal : muted);

        QRectF labelRect(center.x() - 56.0, labelTop, 112.0, 22.0);
        painter.setPen(active ? secondary : muted);
        QFont labelFont = font();
        labelFont.setPointSize(9);
        painter.setFont(labelFont);
        painter.drawText(labelRect, Qt::AlignHCenter | Qt::AlignTop, stages_.at(logicalIndex));
    }
}

void PipelineIndicator::drawStageIcon(QPainter *painter,
                                      int iconIndex,
                                      const QRectF &rect,
                                      const QColor &color) const
{
    QPen pen(color, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    painter->setPen(pen);
    painter->setBrush(Qt::NoBrush);

    switch (iconIndex) {
    case 0: {
        QRectF body(rect.left() + 2.0, rect.top() + 1.0, rect.width() - 5.0, rect.height() - 2.0);
        painter->drawRoundedRect(body, 2.0, 2.0);
        painter->drawLine(QPointF(body.right() - 5.0, body.top()),
                          QPointF(body.right(), body.top() + 5.0));
        break;
    }
    case 1: {
        QPainterPath path;
        path.moveTo(rect.left(), rect.top() + 1.0);
        path.lineTo(rect.right(), rect.top() + 1.0);
        path.lineTo(rect.center().x() + 2.0, rect.center().y());
        path.lineTo(rect.center().x() + 2.0, rect.bottom());
        path.lineTo(rect.center().x() - 2.0, rect.bottom() - 2.0);
        path.lineTo(rect.center().x() - 2.0, rect.center().y());
        path.closeSubpath();
        painter->drawPath(path);
        break;
    }
    case 2: {
        QRectF box(rect.left() + 1.0, rect.top() + 4.0, rect.width() - 2.0, rect.height() - 5.0);
        painter->drawRoundedRect(box, 2.0, 2.0);
        painter->drawLine(QPointF(box.left() + 3.0, box.top() + 4.0),
                          QPointF(box.right() - 3.0, box.top() + 4.0));
        painter->drawLine(QPointF(box.left() + 5.0, rect.top() + 1.0),
                          QPointF(box.right() - 5.0, rect.top() + 1.0));
        break;
    }
    case 3: {
        QRectF lock(rect.left() + 2.0, rect.center().y() - 1.0, rect.width() - 4.0, rect.height() / 2.0);
        painter->drawRoundedRect(lock, 2.0, 2.0);
        QRectF arc(rect.left() + 4.0, rect.top() + 1.0, rect.width() - 8.0, rect.height() - 4.0);
        painter->drawArc(arc, 0, 180 * 16);
        break;
    }
    default: {
        QRectF ellipse(rect.left() + 1.0, rect.top() + 2.0, rect.width() - 2.0, 6.0);
        painter->drawEllipse(ellipse);
        painter->drawLine(QPointF(ellipse.left(), ellipse.center().y()),
                          QPointF(ellipse.left(), rect.bottom() - 4.0));
        painter->drawLine(QPointF(ellipse.right(), ellipse.center().y()),
                          QPointF(ellipse.right(), rect.bottom() - 4.0));
        painter->drawEllipse(QRectF(ellipse.left(), rect.bottom() - 8.0, ellipse.width(), 6.0));
        break;
    }
    }
}
