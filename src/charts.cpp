#include "chart_internal.h"

#include <algorithm>

namespace huxerui::charts_detail {

namespace {

template <class Spec> Config SeriesConfig(Kind kind, Spec& spec, std::shared_ptr<const Data> data) {
  Config config;
  config.kind = kind;
  config.data = std::move(data);
  config.title = std::move(spec.title);
  config.appearance = std::move(spec.appearance);
  config.style = std::move(spec.style);
  for (auto& [key, style] : spec.series_styles) config.series_styles.emplace(key, std::move(style));
  if constexpr (requires { spec.overlays; }) config.overlays = std::move(spec.overlays);
  if constexpr (requires { spec.viewport; }) config.viewport = spec.viewport;
  config.legend = spec.legend;
  if (spec.data_labels.visible) {
    config.data_labels = std::make_shared<const ChartDataLabelOptions>(std::move(spec.data_labels));
  }
  return config;
}

template <class Spec> Config CurveConfig(Kind kind, Spec& spec) {
  auto data = std::visit([](const auto& snapshot) { return Access::DataOf(snapshot); }, spec.data);
  auto config = SeriesConfig(kind, spec, std::move(data));
  config.x = spec.x_axis ? std::move(*spec.x_axis) :
      (config.data->kind == DataKind::Category ? ChartAxis::Category() : ChartAxis::Linear());
  config.y = std::move(spec.y_axis);
  config.interpolation = spec.interpolation;
  config.sampling = spec.sampling;
  return config;
}

} // namespace

void SetComboSeries(Config& c, const std::string& key, ComboSeriesOptions value) {
  const auto& entries = c.data->entries;
  auto it = std::find_if(entries.begin(), entries.end(), [&](const Entry& entry) { return entry.key == key; });
  Require(it != entries.end(), "ComboChart references an unknown series");
  auto& series = c.series[static_cast<std::size_t>(it - entries.begin())];
  series = {};
  std::visit([&](auto& option) {
    series.secondary = option.axis == ChartAxisBinding::Secondary;
    if constexpr (requires { option.interpolation; }) series.interpolation = option.interpolation;
    else series.kind = Kind::Bar;
    if constexpr (requires { option.baseline; }) {
      series.kind = Kind::Area;
      series.baseline = option.baseline;
    }
    c.series_styles[key] = std::move(option.style);
  }, value);
  if (series.secondary && !c.secondary) {
    c.secondary = ChartAxis::Linear().Grid(false);
    c.inferred_secondary = true;
  } else if (c.inferred_secondary && !series.secondary &&
             std::none_of(c.series.begin(), c.series.end(), [](const SeriesLayout& item) { return item.secondary; })) {
    c.secondary.reset();
    c.inferred_secondary = false;
  }
}

Config MakeConfig(ComboChartSpec&& spec) {
  Config c;
  c.data = Access::DataOf(spec.data);
  c.title = std::move(spec.title);
  c.appearance = std::move(spec.appearance);
  c.x = std::move(spec.x_axis);
  c.y = std::move(spec.y_axis);
  c.secondary = std::move(spec.secondary_y_axis);
  c.bar_mode = spec.bar_mode;
  c.area_mode = spec.area_mode;
  c.series.resize(c.data->entries.size());
  for (auto& [key, options] : spec.series) SetComboSeries(c, key, std::move(options));
  c.viewport = spec.viewport;
  c.overlays = std::move(spec.overlays);
  c.legend = spec.legend;
  if (spec.data_labels.visible) c.data_labels = std::make_shared<const ChartDataLabelOptions>(std::move(spec.data_labels));
  return c;
}

PieChartStyle SectorStyle(const PolarAreaChartStyle& style) {
  return {.fill = style.fill, .stroke = style.stroke, .stroke_style = style.stroke_style};
}

SectorSpec MakePolarSpec(PolarAreaChartSpec spec) {
  SectorSpec result;
  result.data = std::move(spec.data);
  result.title = std::move(spec.title);
  result.radius_axis = std::move(spec.radius_axis);
  result.start_angle = spec.start_angle;
  result.scale = spec.scale;
  result.style = SectorStyle(spec.style);
  result.appearance = std::move(spec.appearance);
  for (const auto& [key, style] : spec.slice_styles) result.slice_styles.emplace(key, SectorStyle(style));
  result.legend = spec.legend;
  result.data_labels = std::move(spec.data_labels);
  return result;
}

Config MakeConfig(RadarChartSpec&& spec) {
  auto c = SeriesConfig(Kind::Line, spec, Access::DataOf(spec.data));
  c.x = ChartAxis::Category();
  c.y = std::move(spec.radius_axis);
  c.radar = RadarOptions{spec.grid_shape, spec.start_angle};
  return c;
}

Config MakeConfig(WaterfallChartSpec&& spec) {
  Config c;
  c.kind = Kind::Bar;
  c.data = Access::DataOf(spec.data);
  c.x = std::move(spec.category_axis);
  c.y = std::move(spec.value_axis);
  c.title = std::move(spec.title);
  c.orientation = spec.orientation;
  c.appearance = std::move(spec.appearance);
  c.waterfall = std::move(spec.style);
  c.connectors = spec.connectors;
  c.legend.visible = false;
  c.viewport = spec.viewport;
  c.overlays = std::move(spec.overlays);
  if (spec.data_labels.visible) c.data_labels = std::make_shared<const ChartDataLabelOptions>(std::move(spec.data_labels));
  return c;
}

Config MakeConfig(HistogramChartSpec&& spec) {
  Config c;
  c.kind = Kind::Bar;
  c.data = Access::DataOf(spec.data);
  c.x = std::move(spec.x_axis);
  c.y = std::move(spec.y_axis);
  c.title = std::move(spec.title);
  c.appearance = std::move(spec.appearance);
  c.histogram = spec.mode;
  c.style = std::move(spec.style);
  c.legend.visible = false;
  c.viewport = spec.viewport;
  c.overlays = std::move(spec.overlays);
  if (spec.data_labels.visible) c.data_labels = std::make_shared<const ChartDataLabelOptions>(std::move(spec.data_labels));
  return c;
}

Config MakeConfig(HeatmapChartSpec&& spec) {
  Config c;
  c.kind = Kind::Bar;
  c.data = Access::DataOf(spec.data);
  c.x = std::move(spec.column_axis);
  c.y = std::move(spec.row_axis);
  c.title = std::move(spec.title);
  c.appearance = std::move(spec.appearance);
  c.heatmap = std::move(spec.style);
  c.color_scale = std::move(spec.color_scale);
  c.viewport = spec.viewport;
  c.legend = spec.legend;
  if (spec.data_labels.visible) c.data_labels = std::make_shared<const ChartDataLabelOptions>(std::move(spec.data_labels));
  return c;
}

Config MakeConfig(LineChartSpec&& spec) {
  return CurveConfig(Kind::Line, spec);
}

Config MakeConfig(AreaChartSpec&& spec) {
  auto config = CurveConfig(Kind::Area, spec);
  config.area_mode = spec.mode;
  config.baseline = spec.baseline;
  return config;
}

Config MakeConfig(BarChartSpec&& spec) {
  auto config = SeriesConfig(Kind::Bar, spec, Access::DataOf(spec.data));
  config.x = std::move(spec.category_axis);
  config.y = std::move(spec.value_axis);
  config.bar_mode = spec.mode;
  config.orientation = spec.orientation;
  return config;
}

Config MakeConfig(ScatterChartSpec&& spec) {
  auto config = SeriesConfig(Kind::Scatter, spec, Access::DataOf(spec.data));
  config.x = std::move(spec.x_axis);
  config.y = std::move(spec.y_axis);
  config.size_scale = spec.size_scale;
  config.scatter_sampling = spec.sampling;
  return config;
}

template <class D> ChartComponent<D>::ChartComponent(std::shared_ptr<const ViewConfig> config)
    : View(BuildChart(config)), config_(std::move(config)) {}

template <class D> template <class F> D ChartComponent<D>::Change(F&& function) {
  // Fluent declarations may share their configuration with earlier View copies; never mutate that snapshot.
  auto config = std::make_shared<ViewConfig>(*config_);
  function(*config);
  config_ = config;
  // Codegen makes BuildChart a deferred Scope. Replacing the declaration does not eagerly run composition hooks.
  View::operator=(BuildChart(config));
  return std::move(static_cast<D&>(*this));
}

template <class D> D ChartComponent<D>::Title(StringVariant value) && {
  return Change([&](Config& c) { c.title = std::move(value); });
}

template <class D> D ChartComponent<D>::Selection(std::optional<ChartDatumIdentity> value) && {
  return Change([&](ViewConfig& c) { c.selection = std::move(value); });
}

template <class D> D ChartComponent<D>::Appearance(ChartStyle value) && {
  return Change([&](Config& c) { c.appearance = std::move(value); });
}

template <class D> D ChartComponent<D>::Legend(ChartLegendOptions value) && requires (!std::is_same_v<D, WaterfallChart> && !std::is_same_v<D, HistogramChart>) {
  return Change([&](Config& c) { c.legend = value; });
}

template <class D> D ChartComponent<D>::Tooltip(ChartTooltipOptions value) && {
  return Change([&](ViewConfig& c) { c.tooltip = std::make_shared<const ChartTooltipOptions>(std::move(value)); });
}

template <class D> D ChartComponent<D>::Animation(ChartAnimationOptions value) && {
  return Change([&](ViewConfig& c) { c.animation = value; });
}

template <class D> D ChartComponent<D>::Accessibility(ChartAccessibilityOptions value) && {
  return Change([&](ViewConfig& c) { c.accessibility = std::move(value); });
}

template <class D> D ChartComponent<D>::DataLabels(ChartDataLabelOptions value) && {
  return Change([&](Config& c) { c.data_labels = std::make_shared<const ChartDataLabelOptions>(std::move(value)); });
}

template <class D> D ChartComponent<D>::Viewport(ChartViewport value) && requires (!std::is_same_v<D, RadarChart>) {
  return Change([&](ViewConfig& c) { c.viewport = std::move(value); });
}

template <class D> D ChartComponent<D>::Navigation(ChartNavigationOptions value) && requires (!std::is_same_v<D, RadarChart>) {
  return Change([&](ViewConfig& c) { c.navigation = std::move(value); });
}

template <class D> D ChartComponent<D>::Crosshair(ChartCrosshairOptions value) && requires (!std::is_same_v<D, RadarChart>) {
  return Change([&](ViewConfig& c) { c.crosshair = std::move(value); });
}

template <class D> D ChartComponent<D>::Overlay(ChartOverlay value) && requires (!std::is_same_v<D, RadarChart> && !std::is_same_v<D, HeatmapChart>) {
  return Change([&](Config& c) { c.overlays.push_back(std::move(value)); });
}

template class ChartComponent<ComboChart>;
template class ChartComponent<RadarChart>;
template class ChartComponent<WaterfallChart>;
template class ChartComponent<HistogramChart>;
template class ChartComponent<HeatmapChart>;
template class ChartComponent<LineChart>;
template class ChartComponent<AreaChart>;
template class ChartComponent<BarChart>;
template class ChartComponent<ScatterChart>;

} // namespace huxerui::charts_detail

namespace huxerui {
using charts_detail::Config;
using charts_detail::MakeConfig;
using charts_detail::ViewConfig;

LineChart::LineChart(XYChartData data) : LineChart(LineChartSpec{.data = std::move(data)}) {}

LineChart::LineChart(CategoryChartData data) : LineChart(LineChartSpec{.data = std::move(data)}) {}

LineChart::LineChart(LineChartSpec spec) : ChartComponent(std::make_shared<ViewConfig>(MakeConfig(std::move(spec)))) {}

AreaChart::AreaChart(XYChartData data) : AreaChart(AreaChartSpec{.data = std::move(data)}) {}

AreaChart::AreaChart(CategoryChartData data) : AreaChart(AreaChartSpec{.data = std::move(data)}) {}

AreaChart::AreaChart(AreaChartSpec spec) : ChartComponent(std::make_shared<ViewConfig>(MakeConfig(std::move(spec)))) {}

BarChart::BarChart(CategoryChartData data) : BarChart(BarChartSpec{.data = std::move(data)}) {}

BarChart::BarChart(BarChartSpec spec) : ChartComponent(std::make_shared<ViewConfig>(MakeConfig(std::move(spec)))) {}

ScatterChart::ScatterChart(ScatterChartData data) : ScatterChart(ScatterChartSpec{.data = std::move(data)}) {}

ScatterChart::ScatterChart(ScatterChartSpec spec)
    : ChartComponent(std::make_shared<ViewConfig>(MakeConfig(std::move(spec)))) {}

LineChart LineChart::XAxis(ChartAxis value) && { return Change([&](Config& c) { c.x = std::move(value); }); }

LineChart LineChart::YAxis(ChartAxis value) && { return Change([&](Config& c) { c.y = std::move(value); }); }

LineChart LineChart::Interpolation(ChartInterpolation value) && { return Change([&](Config& c) { c.interpolation = value; }); }

LineChart LineChart::Sampling(ChartSampling value) && { return Change([&](Config& c) { c.sampling = value; }); }

LineChart LineChart::Style(LineChartStyle value) && { return Change([&](Config& c) { c.style = std::move(value); }); }

LineChart LineChart::SeriesStyle(std::string key, LineChartStyle value) && {
  return Change([&](Config& c) { c.series_styles[std::move(key)] = std::move(value); });
}

AreaChart AreaChart::XAxis(ChartAxis value) && { return Change([&](Config& c) { c.x = std::move(value); }); }

AreaChart AreaChart::YAxis(ChartAxis value) && { return Change([&](Config& c) { c.y = std::move(value); }); }

AreaChart AreaChart::Mode(AreaMode value) && { return Change([&](Config& c) { c.area_mode = value; }); }

AreaChart AreaChart::Baseline(double value) && { return Change([&](Config& c) { c.baseline = value; }); }

AreaChart AreaChart::Interpolation(ChartInterpolation value) && { return Change([&](Config& c) { c.interpolation = value; }); }

AreaChart AreaChart::Sampling(ChartSampling value) && { return Change([&](Config& c) { c.sampling = value; }); }

AreaChart AreaChart::Style(AreaChartStyle value) && { return Change([&](Config& c) { c.style = std::move(value); }); }

AreaChart AreaChart::SeriesStyle(std::string key, AreaChartStyle value) && {
  return Change([&](Config& c) { c.series_styles[std::move(key)] = std::move(value); });
}

BarChart BarChart::CategoryAxis(ChartAxis value) && { return Change([&](Config& c) { c.x = std::move(value); }); }

BarChart BarChart::ValueAxis(ChartAxis value) && { return Change([&](Config& c) { c.y = std::move(value); }); }

BarChart BarChart::Mode(BarMode value) && { return Change([&](Config& c) { c.bar_mode = value; }); }

BarChart BarChart::Orientation(ChartOrientation value) && { return Change([&](Config& c) { c.orientation = value; }); }

BarChart BarChart::Style(BarChartStyle value) && { return Change([&](Config& c) { c.style = std::move(value); }); }

BarChart BarChart::SeriesStyle(std::string key, BarChartStyle value) && {
  return Change([&](Config& c) { c.series_styles[std::move(key)] = std::move(value); });
}

ScatterChart ScatterChart::XAxis(ChartAxis value) && { return Change([&](Config& c) { c.x = std::move(value); }); }

ScatterChart ScatterChart::YAxis(ChartAxis value) && { return Change([&](Config& c) { c.y = std::move(value); }); }

ScatterChart ScatterChart::SizeScale(ScatterSizeScale value) && { return Change([&](Config& c) { c.size_scale = value; }); }

ScatterChart ScatterChart::Sampling(ScatterSampling value) && { return Change([&](Config& c) { c.scatter_sampling = value; }); }

ScatterChart ScatterChart::Style(ScatterChartStyle value) && { return Change([&](Config& c) { c.style = std::move(value); }); }

ScatterChart ScatterChart::SeriesStyle(std::string key, ScatterChartStyle value) && {
  return Change([&](Config& c) { c.series_styles[std::move(key)] = std::move(value); });
}

ComboChart::ComboChart(CategoryChartData data) : ComboChart(ComboChartSpec{.data = std::move(data)}) {}

ComboChart::ComboChart(ComboChartSpec spec)
    : ChartComponent(std::make_shared<ViewConfig>(MakeConfig(std::move(spec)))) {}

ComboChart ComboChart::XAxis(ChartAxis value) && {
  return Change([&](Config& c) { c.x = std::move(value); });
}

ComboChart ComboChart::YAxis(ChartAxis value) && {
  return Change([&](Config& c) { c.y = std::move(value); });
}

ComboChart ComboChart::SecondaryYAxis(ChartAxis value) && {
  return Change([&](Config& c) {
    c.secondary = std::move(value);
    c.inferred_secondary = false;
  });
}

ComboChart ComboChart::Series(std::string key, ComboSeriesOptions value) && {
  return Change([&](Config& c) { charts_detail::SetComboSeries(c, key, std::move(value)); });
}

ComboChart ComboChart::BarMode(huxerui::BarMode value) && {
  return Change([&](Config& c) { c.bar_mode = value; });
}

ComboChart ComboChart::AreaMode(huxerui::AreaMode value) && {
  return Change([&](Config& c) { c.area_mode = value; });
}

PolarAreaChart::PolarAreaChart(PieChartData data) : PolarAreaChart(PolarAreaChartSpec{.data = std::move(data)}) {}

PolarAreaChart::PolarAreaChart(PolarAreaChartSpec spec)
    : config_(std::make_shared<charts_detail::PieConfig>(charts_detail::MakePolarSpec(std::move(spec)))) {
  View::operator=(charts_detail::BuildPieChart(config_));
}

template <class F> PolarAreaChart PolarAreaChart::Change(F&& update) {
  auto config = std::make_shared<charts_detail::PieConfig>(*config_);
  update(*config);
  config_ = config;
  View::operator=(charts_detail::BuildPieChart(config));
  return std::move(*this);
}

PolarAreaChart PolarAreaChart::Title(StringVariant value) && {
  return Change([&](auto& c) { c.title = std::move(value); });
}

PolarAreaChart PolarAreaChart::RadiusAxis(ChartAxis value) && {
  return Change([&](auto& c) { c.radius_axis = std::move(value); });
}

PolarAreaChart PolarAreaChart::Scale(PolarAreaScale value) && {
  return Change([&](auto& c) { c.scale = std::move(value); });
}

PolarAreaChart PolarAreaChart::StartAngle(float value) && {
  return Change([&](auto& c) { c.start_angle = std::move(value); });
}

PolarAreaChart PolarAreaChart::Style(PolarAreaChartStyle value) && {
  return Change([&](auto& c) { c.style = charts_detail::SectorStyle(value); });
}

PolarAreaChart PolarAreaChart::SliceStyle(std::string key, PolarAreaChartStyle value) && {
  return Change([&](auto& c) { c.slice_styles[std::move(key)] = charts_detail::SectorStyle(value); });
}

PolarAreaChart PolarAreaChart::Appearance(ChartStyle value) && {
  return Change([&](auto& c) { c.appearance = std::move(value); });
}

PolarAreaChart PolarAreaChart::Legend(ChartLegendOptions value) && {
  return Change([&](auto& c) { c.legend = std::move(value); });
}

PolarAreaChart PolarAreaChart::DataLabels(ChartDataLabelOptions value) && {
  return Change([&](auto& c) { c.data_labels = std::move(value); });
}

PolarAreaChart PolarAreaChart::Selection(std::optional<ChartDatumIdentity> value) && {
  return Change([&](auto& c) { c.selection = std::move(value); });
}

PolarAreaChart PolarAreaChart::Tooltip(ChartTooltipOptions value) && {
  return Change([&](auto& c) { c.tooltip = std::move(value); });
}

PolarAreaChart PolarAreaChart::Animation(ChartAnimationOptions value) && {
  return Change([&](auto& c) { c.animation = std::move(value); });
}

PolarAreaChart PolarAreaChart::Accessibility(ChartAccessibilityOptions value) && {
  return Change([&](auto& c) { c.accessibility = std::move(value); });
}

RadarChart::RadarChart(CategoryChartData data) : RadarChart(RadarChartSpec{.data = std::move(data)}) {}

RadarChart::RadarChart(RadarChartSpec spec)
    : ChartComponent(std::make_shared<ViewConfig>(MakeConfig(std::move(spec)))) {}

RadarChart RadarChart::RadiusAxis(ChartAxis value) && {
  return Change([&](Config& c) { c.y = std::move(value); });
}

RadarChart RadarChart::GridShape(RadarGridShape value) && {
  return Change([&](Config& c) { c.radar->grid = value; });
}

RadarChart RadarChart::StartAngle(float value) && {
  return Change([&](Config& c) { c.radar->angle = value; });
}

RadarChart RadarChart::Style(RadarChartStyle value) && {
  return Change([&](Config& c) { c.style = std::move(value); });
}

RadarChart RadarChart::SeriesStyle(std::string key, RadarChartStyle value) && {
  return Change([&](Config& c) { c.series_styles[std::move(key)] = std::move(value); });
}

WaterfallChart::WaterfallChart(WaterfallChartData data) : WaterfallChart(WaterfallChartSpec{.data = std::move(data)}) {}

WaterfallChart::WaterfallChart(WaterfallChartSpec spec)
    : ChartComponent(std::make_shared<ViewConfig>(MakeConfig(std::move(spec)))) {}

WaterfallChart WaterfallChart::CategoryAxis(ChartAxis value) && {
  return Change([&](Config& c) { c.x = std::move(value); });
}

WaterfallChart WaterfallChart::ValueAxis(ChartAxis value) && {
  return Change([&](Config& c) { c.y = std::move(value); });
}

WaterfallChart WaterfallChart::Orientation(ChartOrientation value) && {
  return Change([&](Config& c) { c.orientation = value; });
}

WaterfallChart WaterfallChart::Connectors(bool value) && {
  return Change([&](Config& c) { c.connectors = value; });
}

WaterfallChart WaterfallChart::Style(WaterfallChartStyle value) && {
  return Change([&](Config& c) { c.waterfall = std::move(value); });
}

HistogramChart::HistogramChart(HistogramChartData data) : HistogramChart(HistogramChartSpec{.data = std::move(data)}) {}

HistogramChart::HistogramChart(HistogramChartSpec spec)
    : ChartComponent(std::make_shared<ViewConfig>(MakeConfig(std::move(spec)))) {}

HistogramChart HistogramChart::XAxis(ChartAxis value) && {
  return Change([&](Config& c) { c.x = std::move(value); });
}

HistogramChart HistogramChart::YAxis(ChartAxis value) && {
  return Change([&](Config& c) { c.y = std::move(value); });
}

HistogramChart HistogramChart::Mode(HistogramMode value) && {
  return Change([&](Config& c) { c.histogram = value; });
}

HistogramChart HistogramChart::Style(BarChartStyle value) && {
  return Change([&](Config& c) { c.style = std::move(value); });
}

HeatmapChart::HeatmapChart(HeatmapChartData data) : HeatmapChart(HeatmapChartSpec{.data = std::move(data)}) {}

HeatmapChart::HeatmapChart(HeatmapChartSpec spec)
    : ChartComponent(std::make_shared<ViewConfig>(MakeConfig(std::move(spec)))) {}

HeatmapChart HeatmapChart::RowAxis(ChartAxis value) && {
  return Change([&](Config& c) { c.y = std::move(value); });
}

HeatmapChart HeatmapChart::ColumnAxis(ChartAxis value) && {
  return Change([&](Config& c) { c.x = std::move(value); });
}

HeatmapChart HeatmapChart::ColorScale(ChartColorScale value) && {
  return Change([&](Config& c) { c.color_scale = std::move(value); });
}

HeatmapChart HeatmapChart::Style(HeatmapChartStyle value) && {
  return Change([&](Config& c) { c.heatmap = std::move(value); });
}

PieChart::PieChart(PieChartData data) : PieChart(PieChartSpec{.data = std::move(data)}) {}

PieChart::PieChart(PieChartSpec spec) : config_(std::make_shared<charts_detail::PieConfig>(charts_detail::SectorSpec{std::move(spec)})) {
  View::operator=(charts_detail::BuildPieChart(config_));
}

template <class F> PieChart PieChart::Change(F&& update) {
  // Preserve earlier declarations that still share the immutable configuration.
  auto config = std::make_shared<charts_detail::PieConfig>(*config_);
  update(*config);
  config_ = config;
  View::operator=(charts_detail::BuildPieChart(config));
  return std::move(*this);
}

PieChart PieChart::Selection(std::optional<ChartDatumIdentity> value) && {
  return Change([&](auto& c) { c.selection = std::move(value); });
}

PieChart PieChart::Tooltip(ChartTooltipOptions value) && {
  return Change([&](auto& c) { c.tooltip = std::move(value); });
}

PieChart PieChart::Animation(ChartAnimationOptions value) && {
  return Change([&](auto& c) { c.animation = value; });
}

PieChart PieChart::StartAngle(float degrees) && {
  return Change([&](auto& c) { c.start_angle = degrees; });
}

PieChart PieChart::Title(StringVariant value) && {
  return Change([&](charts_detail::PieConfig& config) { config.title = std::move(value); });
}

PieChart PieChart::Appearance(ChartStyle value) && {
  return Change([&](charts_detail::PieConfig& config) { config.appearance = std::move(value); });
}

PieChart PieChart::Accessibility(ChartAccessibilityOptions value) && {
  return Change([&](charts_detail::PieConfig& config) { config.accessibility = std::move(value); });
}

PieChart PieChart::Style(PieChartStyle value) && {
  return Change([&](charts_detail::PieConfig& config) { config.style = std::move(value); });
}

PieChart PieChart::SliceStyle(std::string key, PieChartStyle value) && {
  return Change([&](charts_detail::PieConfig& config) {
    config.slice_styles[std::move(key)] = std::move(value);
  });
}

PieChart PieChart::Legend(ChartLegendOptions value) && {
  return Change([&](charts_detail::PieConfig& config) { config.legend = value; });
}

PieChart PieChart::DataLabels(ChartDataLabelOptions value) && {
  return Change([&](charts_detail::PieConfig& config) { config.data_labels = std::move(value); });
}

} // namespace huxerui
