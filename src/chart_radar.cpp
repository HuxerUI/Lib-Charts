#include "chart_internal.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace huxerui::charts_detail {
namespace {

Point Spoke(Rect plot, double angle, double radius) {
  return {plot.x + plot.width * (0.5F + static_cast<float>(std::cos(angle) * radius * 0.5)),
          plot.y + plot.height * (0.5F + static_cast<float>(std::sin(angle) * radius * 0.5))};
}

double Angle(const Presentation& p, double index) {
  return std::numbers::pi * (std::remainder(p.config->radar->angle, 360.0) / 180.0 +
                            2.0 * index / static_cast<double>(p.categories.size()));
}

} // namespace

void LayoutRadar(const Presentation& p, const Model& model, CartesianSurfaceLayout& layout, TextMeasurer* measurer) {
  const auto& c = *p.config;
  const auto bounds = layout.bounds;
  float margin_x = 12, margin_y = 12;
  for (const auto& text : p.categories) {
    const auto metrics = MeasureChartTextRun(text, *p.style.axis.text, p.shaping, measurer);
    margin_x = std::max(margin_x, metrics.advance + 8);
    margin_y = std::max(margin_y, metrics.font_metrics.LineHeight() + 6);
    layout.x_ticks.push_back({.text = text, .metrics = metrics});
  }
  const float size = std::min(bounds.width - 2 * std::min(margin_x, bounds.width * 0.27F),
                              bounds.height - 2 * std::min(margin_y, bounds.height * 0.2F));
  const Rect plot{bounds.x + (bounds.width - size) / 2, bounds.y + (bounds.height - size) / 2, size, size};
  layout.plot = plot;
  auto& g = layout.geometry;
  g.plot = plot;
  for (auto& tick : layout.y_ticks)
    tick.position = static_cast<float>(AxisFraction(c.y, tick.value, model.y));
  for (std::size_t i = 0; i < model.series.size(); ++i) {
    const auto& samples = model.series[i];
    if (samples.empty()) continue;
    const auto& style = p.markers[i];
    Contour contour{.area = true, .series = i};
    const auto first = g.marks.size();
    double previous = -2;
    for (const auto& sample : samples) {
      const auto f = std::clamp(AxisFraction(c.y, sample.upper, model.y), 0.0, 1.0);
      const auto point = Spoke(plot, Angle(p, sample.x), f);
      const auto index = g.marks.size();
      if (previous + 1 == sample.x) {
        contour.line.LineTo(point);
        contour.segments.push_back({g.marks.back().point, point, index - 1, index});
      } else {
        contour.line.MoveTo(point);
      }
      previous = sample.x;
      contour.marks.push_back(index);
      const auto shape = style.shape.value_or(ChartMarkerShape::Circle);
      const auto area = style.area.value_or(36.0F);
      g.marks.push_back({.series = i, .sample = sample.index, .point = point, .bounds = MarkerBounds(point, area, shape),
                         .area = area, .shape = shape});
    }
    // Join the seam only when both neighboring spokes are populated. Only complete polygons get a fill.
    if (samples.front().x == 0 && samples.back().x + 1 == p.categories.size() && samples.size() >= 2) {
      contour.line.LineTo(g.marks[first].point);
      contour.segments.push_back({g.marks.back().point, g.marks[first].point, g.marks.size() - 1, first});
      if (samples.size() == p.categories.size() && samples.size() >= 3) {
        contour.line.Close();
        contour.fill = contour.line;
      }
    }
    g.contours.push_back(std::move(contour));
  }
  RefreshHitIndex(g);
}

void PaintRadarAxes(PaintContext& paint, const Presentation& p, const CartesianSurfaceLayout& layout) {
  const auto& c = *p.config;
  const auto& axis = c.y;
  const auto plot = layout.plot;
  const auto center = Spoke(plot, 0, 0);
  const auto stroke = StrokeStyle{.width = *p.style.axis.width};
  const auto grid = *p.style.axis.grid;
  const auto count = p.categories.size();
  if (!count) return;
  for (const auto& tick : layout.y_ticks) {
    if (tick.position <= 0) continue;
    if (Access::Grid(axis)) {
      Path ring;
      if (c.radar->grid == RadarGridShape::Circle) {
        const auto r = plot.width * tick.position / 2;
        ring = Path::RoundedRect({center.x - r, center.y - r, 2 * r, 2 * r}, CornerRadii{r});
      } else {
        for (std::size_t i = 0; i < count; ++i) {
          const auto point = Spoke(plot, Angle(p, static_cast<double>(i)), tick.position);
          if (i) ring.LineTo(point);
          else ring.MoveTo(point);
        }
        ring.Close();
      }
      paint.StrokePath(ring, grid, stroke);
    }
    if (Access::Labels(axis)) {
      const auto pt = Spoke(plot, Angle(p, 0), tick.position);
      paint.DrawText({pt.x + 3, pt.y, tick.metrics.advance + 6, tick.metrics.font_metrics.LineHeight() + 2},
                     tick.text, *p.style.axis.text, {.shaping = p.shaping, .wrap = TextWrap::NoWrap});
    }
  }
  std::vector<Rect> placed;
  for (std::size_t i = 0; i < count; ++i) {
    const auto angle = Angle(p, static_cast<double>(i));
    const auto pt = Spoke(plot, angle, 1);
    if (Access::Visible(axis)) paint.DrawLine(center, pt, *p.style.axis.line, stroke);
    const auto& tick = layout.x_ticks[i];
    const auto w = std::min(layout.bounds.width, tick.metrics.advance + 6);
    const auto h = tick.metrics.font_metrics.LineHeight() + 2;
    const float x = pt.x - w / 2 + static_cast<float>(std::cos(angle)) * (w / 2 + 3);
    const float y = pt.y - h / 2 + static_cast<float>(std::sin(angle)) * (h / 2 + 3);
    const Rect box{std::clamp(x, layout.bounds.x, layout.bounds.x + (layout.bounds.width - w)), y, w, h};
    if (std::any_of(placed.begin(), placed.end(), [&](Rect other) { return box.Intersects(other); })) continue;
    placed.push_back(box);
    paint.DrawText(box, tick.text, *p.style.axis.text, {.shaping = p.shaping, .align = TextAlign::Center,
                   .vertical_align = TextVerticalAlign::Center, .wrap = TextWrap::NoWrap});
  }
}

} // namespace huxerui::charts_detail
