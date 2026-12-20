#include "chart_internal.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace huxerui {

/// Immutable snapshot shared by painter copies. Only one chart family is populated.
struct ChartPainter::Impl {
  explicit Impl(charts_detail::Config config)
      : cartesian(std::make_shared<const charts_detail::Config>(std::move(config))),
        model(charts_detail::BuildModel(*cartesian)) {}

  explicit Impl(charts_detail::SectorSpec spec) : pie(std::make_shared<const charts_detail::SectorSpec>(std::move(spec))) {
    charts_detail::ValidatePieConfig(*pie);
  }

  /// Normalized input for line, area, bar and scatter charts.
  std::shared_ptr<const charts_detail::Config> cartesian;
  /// Validated data ranges and stack values reused across Cartesian layouts.
  std::optional<charts_detail::Model> model;
  /// Validated pie specification. Its themed slices are resolved for each paint.
  std::shared_ptr<const charts_detail::SectorSpec> pie;
};

namespace {

using namespace charts_detail;

/// Balances one transform pushed for a scoped drawing operation.
struct TransformGuard {
  /// Borrowed drawing context that owns the transform stack.
  PaintContext& paint;

  explicit TransformGuard(PaintContext& target, Transform2D transform) : paint(target) {
    paint.PushTransform(transform);
  }

  ~TransformGuard() { paint.PopTransform(); }

  TransformGuard(const TransformGuard&) = delete;

  TransformGuard& operator=(const TransformGuard&) = delete;
};

bool IsFinitePositiveRect(Rect r) {
  return std::isfinite(r.x) && std::isfinite(r.y) && std::isfinite(r.width) && std::isfinite(r.height) &&
         r.width > 0.0F && r.height > 0.0F;
}

void PaintChartTitle(PaintContext& paint, Rect& content, const std::string& title, const TextStyle& style,
                     const TextShapingOptions& shaping, float spacing, TextMeasurer* measurer) {
  if (title.empty() || content.width <= 0.0F || content.height <= 0.0F) return;
  const auto metrics = MeasureChartTextRun(title, style, shaping, measurer);
  const float line_h = std::max(10.0F, metrics.font_metrics.LineHeight());
  if (content.height < line_h * 2.0F) return;
  const float title_h = std::min(line_h + 2.0F, content.height * 0.25F);
  const float gap = std::min(spacing, std::max(0.0F, (content.height - title_h) * 0.08F));
  paint.DrawText({content.x, content.y, content.width, title_h}, title, style,
                 {.shaping = shaping, .align = TextAlign::Leading,
                  .vertical_align = TextVerticalAlign::Center, .wrap = TextWrap::NoWrap});
  content.y += title_h + gap;
  content.height = std::max(0.0F, content.height - title_h - gap);
}

/// One noninteractive legend entry drawn directly into the target context.
struct StaticLegendItem {
  /// Resolved series name or slice name with its percentage.
  std::string label;
  /// Space reserved for the symbol in DIPs.
  Size swatch_size;
  /// Text alpha multiplier for dimming hidden series.
  float opacity = 1.0F;
  /// Draws the symbol relative to its translated top-left origin.
  std::function<void(PaintContext&, Size)> draw_swatch;
};

void PaintStaticLegend(PaintContext& paint, Rect& content, const ChartLegendOptions& options,
                       const std::vector<StaticLegendItem>& items, const TextStyle& text_style,
                       float spacing, const TextShapingOptions& shaping, TextMeasurer* measurer) {
  if (!options.visible || items.empty() || content.width <= 0.0F || content.height <= 0.0F) return;
  const float pad_x = 4.0F;
  const float swatch_gap = 6.0F;
  const float row_gap = std::min(spacing, 6.0F);
  const float line_h = std::max(10.0F, MeasureChartTextRun("Ag", text_style, shaping, measurer).font_metrics.LineHeight());

  std::vector<float> item_widths;
  item_widths.reserve(items.size());
  float max_item_w = 0.0F;
  float item_h = line_h + 4.0F;
  for (const auto& item : items) {
    const auto m = MeasureChartTextRun(item.label, text_style, shaping, measurer);
    const float w = pad_x + item.swatch_size.width + swatch_gap + m.advance + pad_x;
    item_widths.push_back(w);
    max_item_w = std::max(max_item_w, w);
    item_h = std::max(item_h, std::max(item.swatch_size.height, m.font_metrics.LineHeight()) + 4.0F);
  }

  const bool horizontal = options.placement == ChartLegendPlacement::Top ||
                          options.placement == ChartLegendPlacement::Bottom;
  if (horizontal) {
    if (content.height < item_h * 2.5F) return;
    /// Half-open range of legend items that fit on one horizontal row.
    struct RowSlice {
      /// Index of the first item on this row.
      std::size_t begin = 0;
      /// Index immediately after the last item on this row.
      std::size_t end = 0;
    };
    std::vector<RowSlice> rows;
    std::size_t row_start = 0;
    float row_x = 0.0F;
    for (std::size_t i = 0; i < items.size(); ++i) {
      const float w = std::min(item_widths[i], content.width);
      if (i > row_start && row_x + spacing + w > content.width) {
        rows.push_back({row_start, i});
        row_start = i;
        row_x = w;
      } else {
        row_x = (i == row_start) ? w : (row_x + spacing + w);
      }
    }
    rows.push_back({row_start, items.size()});

    const float desired_h = static_cast<float>(rows.size()) * item_h +
                            static_cast<float>(rows.size() - 1) * row_gap;
    const float max_h = content.height * 0.30F;
    const float leg_h = std::min(desired_h, max_h);
    const float gap = std::min(6.0F, std::max(0.0F, (content.height - leg_h) * 0.06F));
    Rect leg_rect{};
    if (options.placement == ChartLegendPlacement::Top) {
      leg_rect = {content.x, content.y, content.width, leg_h};
      content.y += leg_h + gap;
      content.height = std::max(0.0F, content.height - leg_h - gap);
    } else {
      leg_rect = {content.x, content.y + content.height - leg_h, content.width, leg_h};
      content.height = std::max(0.0F, content.height - leg_h - gap);
    }
    ClipGuard clip(paint, leg_rect);
    float y = leg_rect.y;
    for (const auto& row : rows) {
      if (y + item_h * 0.5F > leg_rect.y + leg_rect.height) break;
      float x = leg_rect.x;
      for (std::size_t i = row.begin; i < row.end; ++i) {
        const auto& item = items[i];
        const float slot_w = std::min(item_widths[i], std::max(0.0F, leg_rect.x + leg_rect.width - x));
        if (slot_w <= item.swatch_size.width) break;
        const float swatch_y = y + (item_h - item.swatch_size.height) * 0.5F;
        {
          TransformGuard move(paint, {.translate_x = x + pad_x, .translate_y = swatch_y});
          item.draw_swatch(paint, item.swatch_size);
        }
        auto style = text_style;
        style.foreground.alpha *= item.opacity;
        const float text_x = x + pad_x + item.swatch_size.width + swatch_gap;
        const float text_w = std::max(0.0F, x + slot_w - text_x);
        paint.DrawText({text_x, y, text_w, item_h}, item.label, style,
                       {.shaping = shaping, .align = TextAlign::Leading,
                        .vertical_align = TextVerticalAlign::Center, .wrap = TextWrap::NoWrap});
        x += slot_w + spacing;
      }
      y += item_h + row_gap;
    }
    return;
  }

  // Vertical legend (Start / End)
  const float max_w = content.width * 0.38F;
  if (content.width < 96.0F || max_w < 36.0F) return;
  const float leg_w = std::min(max_item_w + 4.0F, max_w);
  const float gap = std::min(8.0F, std::max(0.0F, (content.width - leg_w) * 0.06F));
  Rect leg_rect{};
  if (options.placement == ChartLegendPlacement::Start) {
    leg_rect = {content.x, content.y, leg_w, content.height};
    content.x += leg_w + gap;
    content.width = std::max(0.0F, content.width - leg_w - gap);
  } else {
    leg_rect = {content.x + content.width - leg_w, content.y, leg_w, content.height};
    content.width = std::max(0.0F, content.width - leg_w - gap);
  }
  ClipGuard clip(paint, leg_rect);
  const float stride = item_h + row_gap;
  const std::size_t visible_rows = std::min<std::size_t>(
      items.size(), std::max<std::size_t>(1, static_cast<std::size_t>((leg_rect.height + row_gap) / stride)));
  const float total_h = static_cast<float>(visible_rows) * item_h +
                        static_cast<float>(visible_rows > 0 ? visible_rows - 1 : 0) * row_gap;
  float y = leg_rect.y + std::max(0.0F, (leg_rect.height - total_h) * 0.5F);
  for (std::size_t i = 0; i < visible_rows; ++i) {
    const auto& item = items[i];
    const float swatch_y = y + (item_h - item.swatch_size.height) * 0.5F;
    {
      TransformGuard move(paint, {.translate_x = leg_rect.x + pad_x, .translate_y = swatch_y});
      item.draw_swatch(paint, item.swatch_size);
    }
    auto style = text_style;
    style.foreground.alpha *= item.opacity;
    const float text_x = leg_rect.x + pad_x + item.swatch_size.width + swatch_gap;
    const float text_w = std::max(0.0F, leg_rect.x + leg_rect.width - text_x - pad_x);
    paint.DrawText({text_x, y, text_w, item_h}, item.label, style,
                   {.shaping = shaping, .align = TextAlign::Leading,
                    .vertical_align = TextVerticalAlign::Center, .wrap = TextWrap::NoWrap});
    y += stride;
  }
}

Brush DimBrush(const Brush& brush, float opacity) {
  if (opacity >= 0.999F) return brush;
  return std::visit([&](auto source) -> Brush {
    if constexpr (std::is_same_v<decltype(source), Color>) source.alpha *= opacity;
    else for (auto& stop : source.stops) stop.color.alpha *= opacity;
    return source;
  }, brush.Get());
}

MarkStyle DimMarkStyle(MarkStyle style, float opacity) {
  if (opacity >= 0.999F) return style;
  style.fill = DimBrush(style.fill, opacity);
  style.stroke = DimBrush(style.stroke, opacity);
  if (style.marker.fill) style.marker.fill = DimBrush(*style.marker.fill, opacity);
  if (style.marker.stroke) style.marker.stroke = DimBrush(*style.marker.stroke, opacity);
  return style;
}

} // namespace

ChartPainter::ChartPainter(LineChartSpec spec)
    : impl_(std::make_shared<const Impl>(charts_detail::MakeConfig(std::move(spec)))) {}

ChartPainter::ChartPainter(AreaChartSpec spec)
    : impl_(std::make_shared<const Impl>(charts_detail::MakeConfig(std::move(spec)))) {}

ChartPainter::ChartPainter(BarChartSpec spec)
    : impl_(std::make_shared<const Impl>(charts_detail::MakeConfig(std::move(spec)))) {}

ChartPainter::ChartPainter(ScatterChartSpec spec)
    : impl_(std::make_shared<const Impl>(charts_detail::MakeConfig(std::move(spec)))) {}

ChartPainter::ChartPainter(ComboChartSpec spec)
    : impl_(std::make_shared<const Impl>(charts_detail::MakeConfig(std::move(spec)))) {}

ChartPainter::ChartPainter(PolarAreaChartSpec spec)
    : impl_(std::make_shared<const Impl>(charts_detail::MakePolarSpec(std::move(spec)))) {}

ChartPainter::ChartPainter(RadarChartSpec spec)
    : impl_(std::make_shared<const Impl>(charts_detail::MakeConfig(std::move(spec)))) {}

ChartPainter::ChartPainter(WaterfallChartSpec spec)
    : impl_(std::make_shared<const Impl>(charts_detail::MakeConfig(std::move(spec)))) {}

ChartPainter::ChartPainter(HistogramChartSpec spec)
    : impl_(std::make_shared<const Impl>(charts_detail::MakeConfig(std::move(spec)))) {}

ChartPainter::ChartPainter(HeatmapChartSpec spec)
    : impl_(std::make_shared<const Impl>(charts_detail::MakeConfig(std::move(spec)))) {}

ChartPainter::ChartPainter(PieChartSpec spec)
    : impl_(std::make_shared<const Impl>(charts_detail::SectorSpec{std::move(spec)})) {}

void ChartPainter::Paint(PaintContext& paint, Rect bounds, const ChartPaintOptions& options) const {
  Require(std::isfinite(options.scale) && options.scale > 0.0F,
          "ChartPaintOptions::scale must be finite and positive");
  if (!impl_ || !IsFinitePositiveRect(bounds)) return;

  const ThemeSpec theme = options.theme.value_or(ThemeSpec{});

  if (impl_->cartesian) {
    const auto presentation = ResolvePresentation(
        impl_->cartesian, theme, options.chart_theme, options.shaping,
        options.empty_text.empty() ? "No data" : options.empty_text);
    ClipGuard clip(paint, bounds);
    std::optional<TransformGuard> scale_guard;
    Rect content = bounds;
    if (options.scale != 1.0F) {
      scale_guard.emplace(paint, Transform2D{
          .m11 = options.scale, .m22 = options.scale,
          .translate_x = bounds.x, .translate_y = bounds.y,
      });
      content = {0.0F, 0.0F, bounds.width / options.scale, bounds.height / options.scale};
    }
    PaintChartTitle(paint, content, presentation->title, *presentation->style.title,
                    presentation->shaping, 8.0F, options.text_measurer);
    if (!impl_->cartesian->heatmap && impl_->cartesian->legend.visible && !impl_->cartesian->data->entries.empty()) {
      std::vector<StaticLegendItem> items;
      items.reserve(impl_->cartesian->data->entries.size());
      for (std::size_t i = 0; i < impl_->cartesian->data->entries.size(); ++i) {
        const auto& entry = impl_->cartesian->data->entries[i];
        const float item_opacity = entry.visible ? 1.0F : 0.45F;
        auto swatch_style = DimMarkStyle(presentation->marks[i], item_opacity);
        const Kind kind = SeriesAt(*impl_->cartesian, i).kind;
        items.push_back({
            .label = presentation->series_labels[i],
            .swatch_size = {24.0F, 16.0F},
            .opacity = item_opacity,
            .draw_swatch = [swatch_style, kind](PaintContext& p, Size sz) {
              PaintLegendSwatch(p, sz, kind, swatch_style);
            },
        });
      }
      PaintStaticLegend(paint, content, impl_->cartesian->legend, items,
                        *presentation->style.legend.text, *presentation->style.legend.spacing,
                        presentation->shaping, options.text_measurer);
    }
    if (!content.IsEmpty()) {
      const auto layout = LayoutCartesianSurface(*presentation, *impl_->model, content, options.text_measurer);
      PaintCartesianSurface(paint, *presentation, *impl_->model, layout, 1.0F, options.text_measurer);
    }
    return;
  }

  if (impl_->pie) {
    const auto presentation = ResolvePiePresentation(impl_->pie, theme, options.chart_theme, options.shaping);
    ClipGuard clip(paint, bounds);
    std::optional<TransformGuard> scale_guard;
    Rect content = bounds;
    if (options.scale != 1.0F) {
      scale_guard.emplace(paint, Transform2D{
          .m11 = options.scale, .m22 = options.scale,
          .translate_x = bounds.x, .translate_y = bounds.y,
      });
      content = {0.0F, 0.0F, bounds.width / options.scale, bounds.height / options.scale};
    }
    PaintChartTitle(paint, content, presentation->title, presentation->title_style,
                    presentation->shaping, presentation->spacing, options.text_measurer);
    if (impl_->pie->legend.visible && !presentation->slices.empty()) {
      std::vector<StaticLegendItem> items;
      items.reserve(presentation->slices.size());
      for (const auto& slice : presentation->slices) {
        items.push_back({
            .label = SliceLegend(slice, impl_->pie->legend.value),
            .swatch_size = {10.0F, 10.0F},
            .opacity = slice.visible ? 1.0F : 0.45F,
            .draw_swatch = [fill = slice.style.fill](PaintContext& p, Size sz) {
              p.DrawRect({0.0F, 0.0F, sz.width, sz.height}, fill, CornerRadii{2.0F});
            },
        });
      }
      PaintStaticLegend(paint, content, impl_->pie->legend, items,
                        presentation->legend_text, presentation->legend_spacing,
                        presentation->shaping, options.text_measurer);
    }
    if (!content.IsEmpty()) {
      const auto layout = LayoutPieSurface(*presentation, content, options.text_measurer);
      PaintPieSurface(paint, *presentation, layout);
    }
  }
}

} // namespace huxerui
