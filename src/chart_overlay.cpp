#include "chart_internal.h"

#include <algorithm>
#include <cmath>
#include <deque>

namespace huxerui::charts_detail {
namespace {

std::size_t SeriesIndex(const Config& c, std::string_view key) {
  const auto& entries = c.data->entries;
  const auto it = std::find_if(entries.begin(), entries.end(), [&](const Entry& e) { return e.key == key; });
  Require(it != entries.end(), "Unknown overlay series");
  return static_cast<std::size_t>(it - entries.begin());
}

const ChartAxis& ReferenceAxis(const Config& c, ChartReferenceAxis role) {
  Require(role != ChartReferenceAxis::SecondaryY || c.secondary.has_value(), "Missing secondary axis");
  const auto& axis = role == ChartReferenceAxis::X ? c.x : role == ChartReferenceAxis::Y ? c.y : *c.secondary;
  Require(!Access::Category(axis), "Reference annotations require a numeric or time axis");
  return axis;
}

using AnalysisPath = std::vector<std::optional<NumericPoint>>;

void FitLine(AnalysisPath& out, const std::vector<Sample>& samples, const ChartAxis& x, const ChartAxis& y) {
  // Centered incremental covariance avoids subtracting large, nearly equal sums for Unix timestamps.
  double mx = 0, my = 0, xx = 0, xy = 0, count = 0;
  double left = std::numeric_limits<double>::infinity(), right = -left;
  for (const auto& sample : samples) {
    if (!sample.y) continue;
    const double dx = sample.x - mx;
    mx += dx / ++count;
    my += (*sample.y - my) / count;
    xx += dx * (sample.x - mx);
    xy += dx * (*sample.y - my);
    left = std::min(left, sample.x);
    right = std::max(right, sample.x);
  }
  if (!(xx > 0) || !std::isfinite(xx) || !std::isfinite(xy)) return;
  const int segments = Access::Base(x) || Access::Base(y) ? 128 : 1;
  for (int i = 0; i <= segments; ++i) {
    const auto v = std::lerp(left, right, static_cast<double>(i) / segments);
    const double fit = my + (v - mx) * (xy / xx);
    if (std::isfinite(fit) && (!Access::Base(y) || fit > 0))
      out.push_back(NumericPoint{ScaleValue(x, v), ScaleValue(y, fit)});
  }
}

void MovingAverage(AnalysisPath& out, const std::vector<Sample>& samples, const ChartAxis& x, const ChartAxis& y,
                   std::size_t window, DataKind kind) {
  std::vector<const Sample*> ordered;
  for (const auto& sample : samples) ordered.push_back(&sample);
  if (kind == DataKind::Scatter)
    std::stable_sort(ordered.begin(), ordered.end(), [](auto a, auto b) { return a->x < b->x; });
  std::deque<double> values;
  double mean = 0.0, previous = -1.0;
  for (const auto* sample : ordered) {
    if (!sample->y || (kind == DataKind::Category && sample->x != previous + 1)) {
      values.clear();
      mean = 0;
      if (!out.empty() && out.back()) out.push_back(std::nullopt);
    }
    previous = sample->x;
    if (!sample->y) continue;
    if (values.size() == window) {
      mean -= values.front();
      values.pop_front();
    }
    values.push_back(*sample->y / static_cast<double>(window));
    mean += values.back();
    if (values.size() == window && std::isfinite(mean))
      out.push_back(NumericPoint{ScaleValue(x, sample->x), ScaleValue(y, mean)});
  }
}

} // namespace

void BuildOverlays(const Config& c, Model& model) {
  for (const auto& item : c.overlays) {
    auto& path = model.overlay_paths.emplace_back();
    std::visit([&](const auto& overlay) {
      if constexpr (requires { overlay.axis; }) {
        const auto& axis = ReferenceAxis(c, overlay.axis);
        if constexpr (requires { overlay.range; }) {
          ValidateDomain(overlay.range);
          ScaleValue(axis, overlay.range.min);
        } else {
          Require(std::isfinite(overlay.value), "A reference line requires a finite value");
          ScaleValue(axis, overlay.value);
        }
      } else {
        Require(!c.waterfall && !c.histogram, "Waterfalls and histograms support reference lines and bands only");
        const auto i = SeriesIndex(c, overlay.series_key);
        const auto& entry = c.data->entries[i];
        if constexpr (requires { overlay.window; }) {
          Require(overlay.window > 0, "A moving average requires a positive window");
          if (entry.visible) MovingAverage(path, entry.index->samples, c.x, ValueAxis(c, i), overlay.window, c.data->kind);
        } else if (entry.visible) {
          FitLine(path, entry.index->samples, c.x, ValueAxis(c, i));
        }
      }
    }, item);
  }
}

void PaintOverlays(PaintContext& paint, const Presentation& p, const Model& model, Rect plot, bool bands) {
  const auto& c = *p.config;
  const bool horizontal = c.orientation == ChartOrientation::Horizontal;
  const auto project = [&](double x, double y) -> Point {
    // Clip in the plot and bound distant anchors before narrowing to screen coordinates.
    x = std::clamp(x, -10000.0, 10000.0);
    y = std::clamp(y, -10000.0, 10000.0);
    return {plot.x + static_cast<float>(horizontal ? y : x) * plot.width,
            plot.y + static_cast<float>(horizontal ? x : 1 - y) * plot.height};
  };
  for (std::size_t i = 0; i < c.overlays.size(); ++i) {
    if (std::holds_alternative<ChartReferenceBand>(c.overlays[i]) != bands) continue;
    std::visit([&](const auto& overlay) {
      Point label{};
      if constexpr (requires { overlay.axis; }) {
        const auto& axis = ReferenceAxis(c, overlay.axis);
        const bool x = overlay.axis == ChartReferenceAxis::X;
        const auto domain = x ? model.x : overlay.axis == ChartReferenceAxis::Y ? model.y : model.secondary;
        const auto coordinate = [&](double v) { return AxisFraction(axis, ScaleValue(axis, v), domain); };
        const auto point = [&](double a, double b) { return x ? project(a, b) : project(b, a); };
        if constexpr (requires { overlay.range; }) {
          auto a = point(coordinate(overlay.range.min), 0), b = point(coordinate(overlay.range.max), 1);
          Rect rect{std::min(a.x, b.x), std::min(a.y, b.y), std::abs(a.x - b.x), std::abs(a.y - b.y)};
          rect = rect.Intersection(plot);
          if (rect.IsEmpty()) return;
          paint.DrawRect(rect, overlay.fill.value_or(Brush(*p.style.axis.grid)));
          label = {rect.x, rect.y};
        } else {
          const double f = coordinate(overlay.value);
          if (f < 0 || f > 1) return;
          const auto a = point(f, 0), b = point(f, 1);
          Path path;
          path.MoveTo(a).LineTo(b);
          paint.StrokePath(path, overlay.stroke.value_or(Brush(*p.style.axis.line)), plot,
                           overlay.stroke_style.value_or(StrokeStyle{}));
          label = {std::min(a.x, b.x), std::min(a.y, b.y)};
        }
      } else {
        const auto& samples = model.overlay_paths[i];
        if (samples.empty()) return;
        const auto series = SeriesIndex(c, overlay.series_key);
        const auto& axis = ValueAxis(c, series);
        const auto domain = SeriesAt(c, series).secondary ? model.secondary : model.y;
        Path path;
        bool move = true;
        for (const auto& sample : samples) {
          if (!sample) { move = true; continue; }
          label = project(AxisFraction(c.x, sample->x, model.x), AxisFraction(axis, sample->y, domain));
          if (move) path.MoveTo(label);
          else path.LineTo(label);
          move = false;
        }
        StrokeStyle stroke{.width = 1.5F};
        if constexpr (!requires { overlay.window; }) stroke.dash_pattern = {5.0F, 3.0F};
        paint.StrokePath(path, overlay.stroke.value_or(p.marks[series].stroke), plot, overlay.stroke_style.value_or(stroke));
      }
      if (!p.overlay_labels[i].empty()) {
        const float w = std::min(plot.width, 140.0F);
        paint.DrawText({std::clamp(label.x + 3, plot.x, plot.x + plot.width - w),
                        std::clamp(label.y, plot.y, plot.y + std::max(0.0F, plot.height - 20)), w, 20},
                       p.overlay_labels[i], *p.style.axis.text, {.shaping = p.shaping, .wrap = TextWrap::NoWrap});
      }
    }, c.overlays[i]);
  }
}

} // namespace huxerui::charts_detail
