#pragma once

#include <QStringList>
#include <QWidget>

class PipelineIndicator : public QWidget
{
    Q_OBJECT

public:
    enum class Direction {
        Forward,
        Reverse
    };

    explicit PipelineIndicator(QWidget *parent = nullptr);

    void setStages(const QStringList &stages);
    void setDirection(Direction direction);
    void setStage(int stageIndex);
    void advanceToStage(int stageIndex);
    void reset();

protected:
    void paintEvent(QPaintEvent *event) override;
    QSize minimumSizeHint() const override;

private:
    void drawStageIcon(QPainter *painter,
                       int iconIndex,
                       const QRectF &rect,
                       const QColor &color) const;

    QStringList stages_;
    Direction direction_ = Direction::Forward;
    int activeStage_ = -1;
};
