#include "chart_internal.h"

#include <algorithm>
#include <cmath>

namespace huxerui {

HeatmapChartData::HeatmapChartData(std::vector<ChartCategory> rows, std::vector<ChartCategory> columns,
                                   std::vector<HeatmapDatum> cells) {
  using namespace charts_detail;
  auto data = std::make_shared<Data>();
  data->kind = DataKind::Category;
  std::unordered_map<std::string, std::size_t> row_index, column_index;
  std::vector<std::shared_ptr<SampleIndex>> indices;
  for (const auto& row : rows) {
    Require(!row.key.empty() && row_index.emplace(row.key, indices.size()).second, "Invalid heatmap row key");
    indices.push_back(std::make_shared<SampleIndex>());
    data->entries.push_back({row.key, row.label, true, indices.back()});
  }
  for (std::size_t i = 0; i < columns.size(); ++i) {
    Require(!columns[i].key.empty() && column_index.emplace(columns[i].key, i).second, "Invalid heatmap column key");
  }
  double lo = std::numeric_limits<double>::infinity(), hi = -lo;
  for (std::size_t i = 0; i < cells.size(); ++i) {
    const auto& cell = cells[i];
    Require(std::isfinite(cell.value), "Heatmap values must be finite");
    lo = std::min(lo, cell.value);
    hi = std::max(hi, cell.value);
    const auto row = row_index.find(cell.row_key), column = column_index.find(cell.column_key);
    Require(row != row_index.end() && column != column_index.end(), "Heatmap cell references an unknown category");
    auto& index = *indices[row->second];
    Require(index.by_key.emplace(cell.column_key, i).second, "Duplicate heatmap cell");
    index.samples.push_back({.x = static_cast<double>(column->second), .y = cell.value, .original_index = i});
  }
  for (auto& index : indices) {
    auto& samples = index->samples;
    std::sort(samples.begin(), samples.end(), [](const Sample& a, const Sample& b) { return a.x < b.x; });
    for (std::size_t i = 0; i < samples.size(); ++i)
      index->by_key[cells[samples[i].original_index].column_key] = i;
  }
  data->rows = std::move(rows);
  data->categories = std::make_shared<const std::vector<ChartCategory>>(std::move(columns));
  data->cell_domain = AutoDomain(lo, hi, false);
  data->cells = std::move(cells);
  data_ = std::move(data);
}

std::span<const ChartCategory> HeatmapChartData::Rows() const noexcept { return data_->rows; }

std::span<const ChartCategory> HeatmapChartData::Columns() const noexcept { return *data_->categories; }

std::span<const HeatmapDatum> HeatmapChartData::Cells() const noexcept { return data_->cells; }

namespace charts_detail {

void ResolveHeatmap(Presentation& p, const ChartTheme& charts, const ThemeSpec& theme) {
  const auto& c = *p.config;
  for (const auto& row : c.data->rows) p.rows.push_back(ChartText(row.label));
  p.cells = *c.heatmap;
  if (!p.cells.spacing) p.cells.spacing = charts.heatmap.spacing.value_or(1.0F);
  if (!p.cells.corner_radius) p.cells.corner_radius = charts.heatmap.corner_radius.value_or(0.0F);
  if (!p.cells.missing_fill) p.cells.missing_fill = charts.heatmap.missing_fill;
  for (const float value : {*p.cells.spacing, *p.cells.corner_radius})
    Require(std::isfinite(value) && value >= 0, "Invalid cell spacing or radius");
  p.colors = c.color_scale;
  if (p.colors.stops.empty()) p.colors.stops = {{0, theme.colors.surface_container_highest}, {1, theme.colors.primary}};
  if (!p.colors.domain) p.colors.domain = c.data->cell_domain;
}

Rect HeatmapCellBounds(Rect slot, float spacing) {
  if (slot.width <= spacing || slot.height <= spacing) return {};
  return {slot.x + spacing / 2, slot.y + spacing / 2, slot.width - spacing, slot.height - spacing};
}

void LayoutHeatmapLegend(CartesianSurfaceLayout& layout, Rect& bounds, ChartLegendPlacement placement) {
  if (placement == ChartLegendPlacement::Top || placement == ChartLegendPlacement::Bottom) {
    const auto h = std::min(bounds.height / 4, 26.0F);
    bounds.height -= h;
    layout.ramp = {bounds.x, bounds.y + (placement == ChartLegendPlacement::Top ? 0 : bounds.height), bounds.width, h};
    if (placement == ChartLegendPlacement::Top) bounds.y += h;
  } else {
    const auto w = std::min(bounds.width / 4, 58.0F);
    bounds.width -= w;
    layout.ramp = {bounds.x + (placement == ChartLegendPlacement::Start ? 0 : bounds.width), bounds.y, w, bounds.height};
    if (placement == ChartLegendPlacement::Start) bounds.x += w;
  }
  layout.bounds = bounds;
}

static Color CellColor(const ChartColorScale& scale, double value) {
  const auto f = Fraction(value, *scale.domain);
  const auto& stops = scale.stops;
  const auto it = std::lower_bound(stops.begin(), stops.end(), f,
      [](const auto& stop, double t) { return stop.position < t; });
  if (it == stops.begin()) return it->color;
  if (it == stops.end()) return stops.back().color;
  const auto& a = *(it - 1);
  const float t = static_cast<float>((f - a.position) / (it->position - a.position));
  return {std::lerp(a.color.red, it->color.red, t), std::lerp(a.color.green, it->color.green, t),
          std::lerp(a.color.blue, it->color.blue, t), std::lerp(a.color.alpha, it->color.alpha, t)};
}

Color HeatmapLabelColor(const Presentation& p, const Mark& mark) {
  if (p.config->data_labels->text) return p.config->data_labels->text->foreground;
  const auto color = CellColor(p.colors, mark.source.y);
  const auto channel = [&](float foreground, float background) {
    const float c = std::lerp(background, foreground, color.alpha);
    return c <= 0.04045F ? c / 12.92F : std::pow((c + 0.055F) / 1.055F, 2.4F);
  };
  const float luminance = 0.2126F * channel(color.red, p.surface.red) +
                          0.7152F * channel(color.green, p.surface.green) +
                          0.0722F * channel(color.blue, p.surface.blue);
  // Choose the higher contrast against the composited cell in linear light.
  return luminance < 0.179F ? Color::White() : Color::Black();
}

void PaintHeatmap(PaintContext& paint, const Presentation& p, const CartesianSurfaceLayout& layout, float opacity) {
  const auto& g = layout.geometry;
  const auto& c = *p.config;
  const auto plot = layout.plot;
  const auto corners = CornerRadii{*p.cells.corner_radius};
  ClipGuard clip(paint, plot);
  if (p.cells.missing_fill) {
    const float w = plot.width / static_cast<float>(g.x_domain.max - g.x_domain.min);
    const float h = plot.height / static_cast<float>(g.y_domain.max - g.y_domain.min);
    for (std::size_t i = 0; i < c.data->rows.size(); ++i) {
      const float y = plot.y + plot.height * static_cast<float>(AxisFraction(c.y, static_cast<double>(i), g.y_domain)) - h / 2;
      if (y + h < plot.y || y >= plot.y + plot.height) continue;
      const auto& index = c.data->entries[i].index->by_key;
      for (std::size_t j = 0; j < c.data->categories->size(); ++j) {
        if (index.contains((*c.data->categories)[j].key)) continue;
        const float x = plot.x + plot.width * static_cast<float>(AxisFraction(c.x, static_cast<double>(j), g.x_domain)) - w / 2;
        const auto rect = HeatmapCellBounds({x, y, w, h}, *p.cells.spacing);
        if (rect.Intersects(plot)) paint.DrawRect(rect, *p.cells.missing_fill, corners);
      }
    }
  }
  for (const auto& mark : g.marks) {
    auto color = CellColor(p.colors, mark.source.y);
    color.alpha *= opacity;
    paint.DrawRect(mark.bounds, color, corners);
  }
}

void PaintHeatmapLegend(PaintContext& paint, const Presentation& p, Rect box) {
  if (box.IsEmpty()) return;
  const auto placement = p.config->legend.placement;
  const bool vertical = placement == ChartLegendPlacement::Start || placement == ChartLegendPlacement::End;
  LinearGradient gradient;
  if (vertical) { gradient.start = {0.5F, 1}; gradient.end = {0.5F, 0}; }
  for (const auto& stop : p.colors.stops) gradient.stops.push_back({static_cast<float>(stop.position), stop.color});
  const auto w = std::min(60.0F, box.width / 3);
  const auto h = std::min(20.0F, box.height / 3);
  const Rect ramp = vertical ? Rect{box.x + box.width / 2 - 5, box.y + h, 10, box.height - 2 * h} :
                               Rect{box.x + w, box.y + box.height / 2 - 5, box.width - 2 * w, 10};
  paint.DrawRect(ramp, gradient);
  const TextLayoutOptions options{.shaping = p.shaping, .align = TextAlign::Center,
                                  .vertical_align = TextVerticalAlign::Center, .wrap = TextWrap::NoWrap};
  paint.DrawText(vertical ? Rect{box.x, box.y + box.height - h, box.width, h} : Rect{box.x, box.y, w, box.height},
                 Number(p.colors.domain->min), *p.style.legend.text, options);
  paint.DrawText(vertical ? Rect{box.x, box.y, box.width, h} : Rect{box.x + box.width - w, box.y, w, box.height},
                 Number(p.colors.domain->max), *p.style.legend.text, options);
}

} // namespace charts_detail
} // namespace huxerui
