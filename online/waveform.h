#pragma once
#include "../design.h"

// Keep keyboard control and slider accessibility when drawing a waveform.
class PreviewTimeline final : public QSlider {
  QByteArray peaks;
  void scrub(int x) {
    setSliderPosition(QStyle::sliderValueFromPosition(
        minimum(), maximum(), x, qMax(1, width() - 1), isRightToLeft()));
  }
  void mousePressEvent(QMouseEvent *e) override {
    if (e->button() != Qt::LeftButton)
      return;
    setSliderDown(true);
    scrub(e->position().x());
  }
  void mouseMoveEvent(QMouseEvent *e) override {
    if (isSliderDown())
      scrub(e->position().x());
  }
  void mouseReleaseEvent(QMouseEvent *e) override {
    if (e->button() == Qt::LeftButton)
      setSliderDown(false);
  }
  void paintEvent(QPaintEvent *e) override {
    if (peaks.isEmpty())
      return QSlider::paintEvent(e);
    QPainter p(this);
    if (isRightToLeft()) {
      p.translate(width(), 0);
      p.scale(-1, 1);
    }
    QColor idle = Design::ink;
    idle.setAlpha(110);
    int cursor = QStyle::sliderPositionFromValue(minimum(), maximum(),
                                                 sliderPosition(), width() - 1);
    int count = qBound(1, width() / 3, int(peaks.size()));
    for (int i = 0; i < count; ++i) {
      int a = i * peaks.size() / count, b = (i + 1) * peaks.size() / count;
      int peak = *std::max_element(peaks.begin() + a, peaks.begin() + b);
      int x = i * width() / count, h = 2 + peak * (height() - 4) / 127;
      p.fillRect(x, (height() - h) / 2, qMax(1, width() / count - 1), h,
                 x <= cursor ? Design::primary : idle);
    }
    p.fillRect(cursor, 0, 1, height(), Design::primary);
    if (hasFocus()) {
      p.setPen(Design::primary);
      p.drawRect(rect().adjusted(0, 0, -1, -1));
    }
  }

public:
  PreviewTimeline() : QSlider(Qt::Horizontal) { setMinimumHeight(28); }
  void setPeaks(QByteArray data) {
    if (peaks != data) {
      peaks = data;
      update();
    }
  }
};
