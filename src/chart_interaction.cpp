#include "chart_internal.h"

#include <algorithm>
#include <cmath>

namespace huxerui::charts_detail {

void ApplyViewport(Model& model, ChartViewport viewport) {
  const auto crop = [](ChartNumericDomain full, ChartNumericDomain view) {
    ValidateDomain(view);
    Require(view.min >= 0 && view.max <= 1, "Viewport must be within [0, 1]");
    ChartNumericDomain result{std::lerp(full.min, full.max, view.min), std::lerp(full.min, full.max, view.max)};
    ValidateDomain(result);
    return result;
  };
  model.x = crop(model.full_x, viewport.x);
  model.y = crop(model.full_y, viewport.y);
  model.secondary = crop(model.full_secondary, viewport.y);
}

ChartViewport NavigateViewport(const ViewConfig& c, Rect plot, Point anchor, Point delta, float scale) {
  if (plot.IsEmpty() || !std::isfinite(scale) || scale <= 0) return c.viewport;
  const auto& options = c.navigation;
  const auto adjust = [&](ChartNumericDomain range, ChartNavigationAxes role, double focus, double pan, bool reverse) {
    if (reverse) { focus = 1 - focus; pan = -pan; }
    const auto enabled = [&](ChartNavigationAxes axes) { return axes == ChartNavigationAxes::Both || axes == role; };
    const double span = range.max - range.min;
    const auto size = enabled(options.zoom) ? std::clamp(span / scale, 1.e-6, 1.0) : span;
    const auto shift = enabled(options.pan) ? pan * span : 0.0;
    if (size == span && shift == 0) return range;
    const auto a = std::clamp(range.min + (span - size) * std::clamp(focus, 0.0, 1.0) - shift, 0.0, 1.0 - size);
    return ChartNumericDomain{a, a + size};
  };
  const bool horizontal = c.orientation == ChartOrientation::Horizontal;
  const double x = (anchor.x - plot.x) / plot.width, y = (anchor.y - plot.y) / plot.height;
  const double dx = delta.x / plot.width, dy = delta.y / plot.height;
  return {adjust(c.viewport.x, ChartNavigationAxes::X, horizontal ? y : x, horizontal ? dy : dx, Access::Reversed(c.x)),
          adjust(c.viewport.y, ChartNavigationAxes::Y, horizontal ? x : y, horizontal ? dx : dy,
                 Access::Reversed(c.y) != (!horizontal && !c.heatmap))};
}

void PaintCrosshair(PaintContext& paint, const ChartCrosshairOptions& options, Rect plot, Point point, Color color) {
  Path path;
  if (options.mode != ChartCrosshairMode::Y)
    path.MoveTo({point.x, plot.y}).LineTo({point.x, plot.y + plot.height});
  if (options.mode != ChartCrosshairMode::X)
    path.MoveTo({plot.x, point.y}).LineTo({plot.x + plot.width, point.y});
  paint.StrokePath(path, options.stroke.value_or(Brush(color)), plot,
                   options.stroke_style.value_or(StrokeStyle{.dash_pattern = {4, 3}}));
}

} // namespace huxerui::charts_detail
