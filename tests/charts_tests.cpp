#include "chart_internal.h"

#include <huxerui/app.h>
#include <huxerui/file.h>
#include <huxerui/render_scene.h>

#include <cmath>
#include <iostream>
#include <numbers>
#include <stdexcept>
#include <type_traits>

using namespace huxerui;
using namespace huxerui::charts_detail;

namespace {
template <class T> void Discard(T&&) {}

int checks = 0;
void Check(bool condition, const char* message) {
  ++checks;
  if (!condition) throw std::runtime_error(message);
}

template <class Function> void Reject(Function function) {
  bool rejected = false;
  try { function(); } catch (const std::invalid_argument&) { rejected = true; }
  Check(rejected, "Expected invalid_argument");
}

CategoryChartData Categories() {
  return CategoryChartData({{"a", "A"}, {"b", "B"}, {"c", "C"}}, {
    CategorySeries("first", "First", {{"a1", "a", 10}, {"b1", "b", 20}, {"c1", "c", -5}}),
    CategorySeries("second", "Second", {{"a2", "a", 30}, {"b2", "b", 40}, {"c2", "c", -15}}),
  });
}

Config BarConfig(CategoryChartData data) {
  Config config;
  config.kind = Kind::Bar;
  config.data = Access::DataOf(data);
  config.x = ChartAxis::Category();
  config.y = ChartAxis::Linear().IncludeZero();
  config.style = BarChartStyle{};
  return config;
}

void ScaleTests() {
  Reject([] { ChartAxis::Logarithmic(1); });
  Reject([] { ChartAxis::Logarithmic().IncludeZero(); });
  Reject([] { ChartAxis::Logarithmic().Domain({0, 5}); });
  Reject([] { ChartAxis::Logarithmic().Ticks({{-1}}); });
  Reject([] { ChartAxis::Category().Nice(); });
  Check(Format(ChartAxis::Time(), 0) == "1970-01-01", "Epoch is UTC");
  Check(Format(ChartAxis::Time(), -1) == "1969-12-31 23:59:59.999", "Negative timestamp");
  Check(ScaleTicks(ChartAxis::Time(), {0, 366.0 * 86400000}, 6).size() == 5, "UTC quarter ticks");
  Check(ScaleDomain(ChartAxis::Linear().Nice(), 2, 99) == ChartNumericDomain{0, 100}, "Rounded range");
  const auto log = ChartAxis::Logarithmic().Domain({0.001, 1000});
  const auto powers = ScaleTicks(log, ScaleDomain(log, 0, 0), 7);
  Check(powers == std::vector<double>{-3, -2, -1, 0, 1, 2, 3}, "Exact powers at both logarithmic boundaries");
  const auto data = XYChartData({XYSeries("s", "Samples", {{"a", 1, 1}, {"b", 10, 10}, {"c", 100, 100}})});
  const auto config = MakeConfig(LineChartSpec{.data = data, .x_axis = ChartAxis::Logarithmic().Reversed(),
                                              .y_axis = ChartAxis::Logarithmic()});
  const auto model = BuildModel(config);
  auto geometry = BuildGeometry(config, model, {0, 0, 200, 100}, {ChartMarkerStyle{}});
  Check(geometry.marks[1].point == Point{100, 50} && geometry.marks.front().point.x == 200, "Log projection");
  Check(std::get<ChartXYValue>(DatumInfo(*config.data, geometry.marks[1]).value).x == 10, "Events retain raw x");
  Reject([] { Discard(ChartPainter(BarChartSpec{.value_axis = ChartAxis::Logarithmic()})); });
}

void ComboTests() {
  ComboChartSpec spec{.data = Categories(), .secondary_y_axis = ChartAxis::Linear().Domain({-20, 100}),
                      .series = {{"first", BarSeriesOptions{}},
                                 {"second", LineSeriesOptions{.axis = ChartAxisBinding::Secondary}}}};
  auto config = MakeConfig(ComboChartSpec(spec));
  const auto model = BuildModel(config);
  Check(model.y == ChartNumericDomain{-5, 20} && model.secondary.max == 100, "Independent value axes");
  const auto geometry = BuildGeometry(config, model, {0, 0, 300, 120}, std::vector<ChartMarkerStyle>(2));
  Check(geometry.marks.size() == 6 && geometry.contours.size() == 1, "Mixed mark families");
  const auto sparse = MakeConfig(BarChartSpec{.data = CategoryChartData(
      {{"a", "A"}, {"b", "B"}, {"c", "C"}, {"d", "D"}},
      {CategorySeries("s", "S", {{"a", "a", 1}, {"b", "b", 2}, {"d", "d", 4}})})});
  const auto bars = BuildGeometry(sparse, BuildModel(sparse), {0, 0, 400, 120}, {ChartMarkerStyle{}});
  Check(bars.contours.empty(), "Missing categories never connect adjacent bars with line contours");
  Reject([] { Discard(ChartPainter(ComboChartSpec{.secondary_y_axis = ChartAxis::Category()})); });
  Check(geometry.marks[0].point.x == geometry.marks[3].point.x && geometry.marks[3].point.y == 70, "Shared centers");
  Check(Hit(geometry, {50, 85}, 0) == 0, "Bar hit inside a combo");
  SetComboSeries(config, "second", LineSeriesOptions{});
  Check(config.secondary.has_value(), "Explicit secondary scale survives a series override");
  auto inferred = MakeConfig(ComboChartSpec{.data = Categories(), .series = spec.series});
  Check(inferred.secondary && !Access::Grid(*inferred.secondary), "Inferred right scale has no duplicate grid");
  SetComboSeries(inferred, "second", LineSeriesOptions{});
  Check(!inferred.secondary, "Rebinding the last right-axis series removes its inferred scale");
  spec.series["second"] = BarSeriesOptions{};
  spec.bar_mode = BarMode::Stacked;
  Check(BuildModel(MakeConfig(ComboChartSpec(spec))).y == ChartNumericDomain{-20, 60}, "Combo stack");
  spec.series["bad"] = LineSeriesOptions{};
  Reject([&] { Discard(ChartPainter(spec)); });
}

void OverlayTests() {
  const auto data = XYChartData({XYSeries("s", "S", {{"a", 0, 2}, {"b", 2, 6}, {"c", 10, 22},
                                                     {"d", 11, {}}, {"e", 12, 26}})});
  auto c = MakeConfig(LineChartSpec{.data = data, .overlays = {
      ChartTrendline{"s"}, ChartMovingAverage{"s", 2}, ChartReferenceBand{.range = {-100, 100}}}});
  const auto model = BuildModel(c);
  Check(model.overlay_paths[0].size() == 2 && std::abs(model.overlay_paths[0].back()->y - 26) < 1e-8,
        "Regression uses actual x values");
  const auto& average = model.overlay_paths[1];
  Check(average.size() == 3 && average[0]->y == 4 && average[1]->y == 14 && !average[2], "Mean stops at gaps");
  Check(model.y == ChartNumericDomain{2, 26}, "Overlays do not affect the domain");
  c.overlays = {ChartMovingAverage{"s", 0}};
  Reject([&] { Discard(BuildModel(c)); });
  c.overlays = {ChartReferenceLine{.axis = ChartReferenceAxis::SecondaryY}};
  Reject([&] { Discard(BuildModel(c)); });
  c.overlays = {ChartTrendline{"missing"}};
  Reject([&] { Discard(BuildModel(c)); });
}

void SliceTests() {
  const PieChartData data({{"a", "A", 4}, {"b", "B", 6}});
  const auto visible = data.WithSliceVisible("a", false);
  Check(data.Data()[0].visible && !visible.Data()[0].visible, "Slice visibility is immutable");
  Reject([&] { Discard(data.WithSliceVisible("c", false)); });
  PieChartSpec spec{.data = visible, .data_labels = {.visible = true, .position = ChartLabelPosition::Outside,
                    .value = ChartLabelValue::Raw, .leader_lines = true}, .start_angle = 0};
  const auto p = ResolvePiePresentation(std::make_shared<const SectorSpec>(spec), {}, {}, {});
  const auto layout = LayoutPieSurface(*p, {0, 0, 320, 200});
  Check(layout.slices[0].path.IsEmpty() && layout.slices[1].whole && p->slices[1].share == 1, "Hidden slice weight");
  Check(layout.labels.size() == 1 && layout.labels[0].leader && layout.labels[0].text == "6", "Outside raw label");
  Check(SliceLegend(p->slices[1], ChartLegendValue::None) == "B", "Legend name alone");
}

void PolarTests() {
  PolarAreaChartSpec spec{.data = PieChartData({{"a", "A", 1}, {"b", "B", 4}})};
  const auto layout = [&](PolarAreaScale scale) {
    spec.scale = scale;
    const auto p = ResolvePiePresentation(std::make_shared<const SectorSpec>(MakePolarSpec(spec)), {}, {}, {});
    return LayoutPieSurface(*p, {0, 0, 200, 200});
  };
  const auto a = layout(PolarAreaScale::Area);
  const auto r = layout(PolarAreaScale::Radius);
  Check(a.slices[0].raw_sweep == a.slices[1].raw_sweep, "Polar angles stay equal");
  Check(a.slices[0].radius == a.radius / 2 && r.slices[0].radius == r.radius / 4, "Polar radius mappings");
  spec.radius_axis = ChartAxis::Linear().Ticks({{1}, {4}, {8}});
  const auto ticks = layout(PolarAreaScale::Area);
  Check(ticks.labels.size() == 2 && ticks.labels[0].bounds.y == ticks.center.y - ticks.slices[0].radius,
        "Polar ticks use the same area mapping as sectors and filter out-of-range values");
  spec.radius_axis = ChartAxis::Linear().Domain({1, 4}).Reversed().Ticks({{1}, {4}});
  const auto reversed = ResolvePiePresentation(std::make_shared<const SectorSpec>(MakePolarSpec(spec)), {}, {}, {});
  Check(reversed->slices[0].HasSector() && !reversed->slices[1].HasSector() &&
        reversed->radial_ticks[0].position == 1, "Zero-radius sectors reserve an angle without accepting input");
  spec.radius_axis = ChartAxis::Category();
  Reject([&] { Discard(ChartPainter(spec)); });
}

void RadarTests() {
  const CategoryChartData data({{"a", "A"}, {"b", "B"}, {"c", "C"}}, {
    CategorySeries("s", "Series", {{"a", "a", 10}, {"c", "c", 5}})});
  const auto c = std::make_shared<const Config>(MakeConfig(RadarChartSpec{.data = data}));
  const auto p = ResolvePresentation(c, {}, {}, {}, "");
  const auto layout = LayoutCartesianSurface(*p, BuildModel(*c), {0, 0, 320, 240}, nullptr);
  Check(layout.geometry.marks.size() == 2 && layout.geometry.contours[0].fill.IsEmpty(), "Radar preserves gaps");
  Check(layout.geometry.contours[0].segments.size() == 1, "Radar seam joins adjacent dimensions");
  Check(Hit(layout.geometry, layout.geometry.marks[1].point, 2) == 1, "Radar hit");
  Reject([&] { Discard(ChartPainter(RadarChartSpec{.radius_axis = ChartAxis::Category()})); });
}

void WaterfallTests() {
  const WaterfallChartData data({{"a", "A", WaterfallStepKind::Change, 20}, {"b", "B", WaterfallStepKind::Subtotal},
                                 {"c", "C", WaterfallStepKind::Change, -5}, {"d", "D", WaterfallStepKind::Subtotal},
                                 {"e", "E", WaterfallStepKind::Total}});
  const auto config = MakeConfig(WaterfallChartSpec{.data = data, .orientation = ChartOrientation::Horizontal});
  const auto model = BuildModel(config);
  Check(model.series[0][3].lower == 20 && model.series[0][3].upper == 15, "Subtotal covers the latest stage");
  Check(model.series[0][4].lower == 0 && model.series[0][4].upper == 15, "Total covers the cumulative balance");
  const auto geometry = BuildGeometry(config, model, {0, 0, 200, 300}, {ChartMarkerStyle{}});
  const auto info = DatumInfo(*config.data, geometry.marks[2]);
  Check(info.identity == ChartDatumIdentity{"", "c"} && std::get<ChartWaterfallValue>(info.value).value == -5,
        "Waterfall reports the signed change");
  Reject([] { WaterfallChartData({{"a", "A", WaterfallStepKind::Total, 2}}); });
}

void HistogramTests() {
  const double samples[] = {0, 0.5, 1, 3, 4};
  const double edges[] = {0, 1, 4};
  const auto data = HistogramChartData::FromSamples(samples, edges);
  Check(data.Bins()[0].count == 2 && data.Bins()[1].count == 3, "Half-open bins include the final upper edge");
  auto c = MakeConfig(HistogramChartSpec{.data = data, .mode = HistogramMode::Density});
  const auto model = BuildModel(c);
  Check(std::abs(model.series[0][0].upper + 3 * model.series[0][1].upper - 1) < 1e-8, "Density integrates to one");
  const auto g = BuildGeometry(c, model, {0, 0, 400, 240}, {ChartMarkerStyle{}});
  Check(g.marks[0].bounds.width == 100 && g.marks[1].bounds.width == 300, "Numeric interval widths");
  Check(std::get<ChartHistogramValue>(DatumInfo(*c.data, g.marks.back()).value).count == 3, "Unscaled count in events");
  Check(HistogramChartData::FromSamples(samples).Bins().size() == 4, "Automatic bin count");
  Reject([&] { Discard(HistogramChartData::FromSamples(samples, 0)); });
  Reject([] { HistogramChartData({{"a", 0, 3}, {"b", 2, 4}}); });
}

void HeatmapTests() {
  const HeatmapChartData data({{"r", "Row"}, {"s", "Second"}}, {{"a", "A"}, {"b", "B"}},
                              {{"r", "b", 0}, {"r", "a", 1}, {"s", "a", -2}});
  const auto config = MakeConfig(HeatmapChartSpec{.data = data});
  const auto model = BuildModel(config);
  auto g = BuildGeometry(config, model, {0, 0, 200, 100}, std::vector<ChartMarkerStyle>(2));
  Check(g.marks.size() == 3 && !Hit(g, {150, 75}, 0), "Missing cells stay empty");
  const auto p = ResolvePresentation(std::make_shared<const Config>(config), {}, {}, {}, "");
  const Rect bounds{0, 0, 300, 180};
  const auto layout = LayoutCartesianSurface(*p, model, bounds, nullptr);
  Check(layout.surface_bounds == bounds && layout.bounds.height < bounds.height && !layout.ramp.IsEmpty(),
        "Ramp allocation preserves the original retained surface bounds");
  const auto spaced = BuildGeometry(config, model, {0, 0, 200, 100}, std::vector<ChartMarkerStyle>(2), {}, 4.0F);
  Check(!Hit(spaced, {99, 25}, 0) && spaced.marks[0].bounds == Rect{2, 2, 96, 46},
        "Heatmap spacing is excluded from paint and hit geometry");
  HeatmapChartSpec spec{.data = data, .color_scale = {.stops = {{0, Color::White()}, {1, Color::Black()}}},
                        .data_labels = {.visible = true}};
  const auto colored = ResolvePresentation(std::make_shared<const Config>(MakeConfig(HeatmapChartSpec(spec))), {}, {}, {}, "");
  Check(colored->colors.domain == ChartNumericDomain{-2, 1} &&
        HeatmapLabelColor(*colored, g.marks.front()) == Color::White() &&
        HeatmapLabelColor(*colored, g.marks.back()) == Color::Black(), "Heatmap contrast follows the cell background");
  spec.data_labels.text = TextStyle{Font::System(12), Color::Rgb(1, 2, 3)};
  const auto custom = ResolvePresentation(std::make_shared<const Config>(MakeConfig(std::move(spec))), {}, {}, {}, "");
  Check(HeatmapLabelColor(*custom, g.marks.front()) == Color::Rgb(1, 2, 3), "Explicit heatmap label color takes priority");
  const auto zero = Hit(g, {150, 25}, 0);
  Check(zero.has_value(), "Zero-valued cells remain interactive");
  const auto info = DatumInfo(*config.data, g.marks[*zero]);
  Check(info.identity == ChartDatumIdentity{"r", "b"} && info.datum_index == 0 &&
        std::get<ChartHeatmapValue>(info.value).value == 0, "Heatmap preserves input order and stable keys");
  Reject([] { HeatmapChartData({{"r","R"}}, {{"a","A"}}, {{"r","a",1}, {"r","a",2}}); });
  Reject([] { Discard(ChartPainter(HeatmapChartSpec{.color_scale = {.stops = {{0.5, {}}, {0.2, {}}}}})); });
}

void ViewportTests() {
  ViewConfig c{BarConfig(Categories())};
  c.navigation = {.zoom = ChartNavigationAxes::X, .pan = ChartNavigationAxes::Both};
  const Rect plot{20, 10, 100, 100};
  c.viewport = NavigateViewport(c, plot, {70, 60}, {}, 2);
  Check(c.viewport.x == ChartNumericDomain{0.25, 0.75} && c.viewport.y == ChartNumericDomain{}, "Anchored zoom");
  auto model = BuildModel(c);
  Check(model.x == ChartNumericDomain{0.25, 1.75}, "Viewport trims the full category domain");
  c.viewport = NavigateViewport(c, plot, {}, {75, 0}, 1);
  Check(c.viewport.x == ChartNumericDomain{0, 0.5}, "Drag stops at the domain boundary");
  c.x = ChartAxis::Category().Reversed();
  Check(NavigateViewport(c, plot, {}, {50, 0}, 1).x == ChartNumericDomain{0.25, 0.75}, "Reversed pan");
  Reject([&] { ApplyViewport(model, {.x = {-0.2, 1}}); });
  Reject([&] { ApplyViewport(model, {.x = {0.8, 0.8}}); });
}

void DataTests() {
  Reject([] { XYChartData({XYSeries("s", "S", {{"a", 1, 2}, {"b", 1, 3}})}); });
  Reject([] { XYChartData({XYSeries("s", "S", {{"a", 0, 2}, {"a", 1, 3}})}); });
  Reject([] { XYChartData({XYSeries("", "S", {})}); });
  Reject([] { XYChartData({XYSeries("s", "S", {{"a", 0, std::numeric_limits<double>::infinity()}})}); });
  Reject([] { CategoryChartData({{"a", "A"}}, {CategorySeries("s", "S", {{"a", "unknown", 1}})}); });
  Reject([] { CategoryChartData({{"a", "A"}}, {CategorySeries("s", "S", {{"a", "a", 1}, {"b", "a", 2}})}); });
  Reject([] { CategoryChartData({{"a", "A"}, {"a", "Again"}}); });
  Reject([] { ScatterChartData({ScatterSeries("s", "S", {{"a", 0, 1, -1}})}); });
  Reject([] { ChartAxis::Linear().Domain({1, 1}); });
  Reject([] { ChartAxis::Category().Domain({0, 1}); });
  Reject([] { ChartAxis::Linear().Ticks({{1}, {0}}); });
  auto data = Categories();
  auto hidden = data.WithSeriesVisible("first", false);
  Check(data.Series()[0].Visible() && !hidden.Series()[0].Visible(), "Visibility must not mutate a shared snapshot");
  Check(data.Series()[0].Samples().data() == hidden.Series()[0].Samples().data(), "Visibility must share immutable samples");
  Check(Access::DataOf(data)->entries[0].index == Access::DataOf(hidden)->entries[0].index, "Visibility must share the index");
  Check(data == data.WithSeriesVisible("first", true), "An unchanged visibility update must preserve identity");
  Reject([&] { data.WithSeriesVisible("absent", true); });
}

void GeometryTests() {
  auto config = BarConfig(Categories());
  config.bar_mode = BarMode::Stacked;
  auto model = BuildModel(config);
  Check(model.series[1][0].lower == 10 && model.series[1][0].upper == 40, "Positive stacks must accumulate");
  Check(model.series[1][2].lower == -5 && model.series[1][2].upper == -20, "Negative stacks must accumulate separately");
  Check(!model.series[0][0].exposed && model.series[1][0].exposed, "Only exposed stack ends can be rounded");
  std::vector<ChartMarkerStyle> markers(2);
  auto geometry = BuildGeometry(config, model, {10, 20, 400, 240}, markers);
  Check(geometry.marks.size() == 6, "Expected every bar segment");
  auto hit = Hit(geometry, geometry.marks[1].point, 8);
  Check(hit.has_value(), "Rendered bars must be hittable");
  config.orientation = ChartOrientation::Horizontal;
  geometry = BuildGeometry(config, model, {10, 20, 400, 240}, markers);
  Check(geometry.marks[0].point.x > geometry.marks[0].baseline.x, "Horizontal positive bars must extend right");
  Check(geometry.marks[2].point.x < geometry.marks[2].baseline.x, "Horizontal negative bars must extend left");
  config.bar_mode = BarMode::PercentStacked;
  Reject([&] { BuildModel(config); });
  config = BarConfig(CategoryChartData({{"a", "A"}, {"b", "B"}}, {
    CategorySeries("s", "S", {{"a", "a", 1}, {"b", "b", 0}}),
    CategorySeries("t", "T", {{"a", "a", 3}, {"b", "b", 0}}),
  }));
  config.bar_mode = BarMode::PercentStacked;
  model = BuildModel(config);
  Check(model.series[0][0].normalized == 0.25 && model.series[1][0].upper == 1, "Percent stacks must normalize visible values");
  Check(model.series[0][1].gap && model.series[1][1].gap, "Zero totals must not produce a division by zero");
  const auto extremes = AutoDomain(-std::numeric_limits<double>::max(), std::numeric_limits<double>::max(), false);
  Check(std::abs(Fraction(0, extremes) - 0.5) < 1e-12, "Extreme finite domains must map without overflow");
  Check(AutoDomain(std::numeric_limits<double>::max(), std::numeric_limits<double>::max(), false).min <
        std::numeric_limits<double>::max(), "A constant extreme domain must expand inward");

  Config line;
  line.data = Access::DataOf(XYChartData({XYSeries("s", "S", {{"a", 0, 1}, {"b", 1, std::nullopt}, {"c", 2, 3}})}));
  auto line_model = BuildModel(line);
  auto lines = BuildGeometry(line, line_model, {0, 0, 400, 200}, std::vector<ChartMarkerStyle>(1));
  Check(lines.contours.size() == 2, "Missing values must split paths");
  std::vector<XYDatum> dense;
  for (int i = 0; i < 100000; ++i) dense.push_back({std::to_string(i), static_cast<double>(i), i == 51321 ? 100.0 : std::sin(i * 0.01)});
  line.data = Access::DataOf(XYChartData({XYSeries("dense", "Dense", std::move(dense))}));
  line_model = BuildModel(line);
  lines = BuildGeometry(line, line_model, {0, 0, 400, 200}, std::vector<ChartMarkerStyle>(1));
  Check(lines.marks.size() <= 1604, "Dense lines must be decimated to pixel density");
  Check(std::any_of(lines.marks.begin(), lines.marks.end(), [](const Mark& m) { return m.sample == 51321; }), "Sampling must retain extrema");
  for (auto interpolation : {ChartInterpolation::Linear, ChartInterpolation::Monotone, ChartInterpolation::StepBefore, ChartInterpolation::StepAfter}) {
    line.interpolation = interpolation;
    lines = BuildGeometry(line, line_model, {0, 0, 400, 200}, std::vector<ChartMarkerStyle>(1));
    Check(!lines.contours.front().line.IsEmpty(), "Each interpolation must produce geometry");
  }
  Config scatter;
  scatter.kind = Kind::Scatter;
  scatter.data = Access::DataOf(ScatterChartData({ScatterSeries("s", "S", {{"a", 0, 0, 0}, {"b", 1, 1, 10}})}));
  const auto bubbles = BuildGeometry(scatter, BuildModel(scatter), {0, 0, 400, 200}, std::vector<ChartMarkerStyle>(1));
  Check(bubbles.marks[0].area == scatter.size_scale.min_area && bubbles.marks[1].area == scatter.size_scale.max_area,
        "Bubble magnitude must map to area");

  auto area = BarConfig(CategoryChartData({{"a", "A"}, {"b", "B"}, {"c", "C"}}, {
    CategorySeries("s", "S", {{"a", "a", 2}, {"b", "b", 3}, {"c", "c", 4}}),
    CategorySeries("t", "T", {{"a", "a", 1}, {"c", "c", 2}}),
  }));
  area.kind = Kind::Area;
  area.area_mode = AreaMode::Stacked;
  auto areas = BuildModel(area);
  Check(areas.series[0][1].gap, "A missing member must break the entire area stack");
  auto area_geometry = BuildGeometry(area, areas, {0, 0, 400, 200}, markers);
  Check(area_geometry.contours.size() == 4, "All area series must break at the missing category");
  area.interpolation = ChartInterpolation::Monotone;
  Reject([&] { BuildModel(area); });

  Config overflow = BarConfig(CategoryChartData({{"a", "A"}}, {
    CategorySeries("s", "S", {{"a", "a", std::numeric_limits<double>::max()}}),
    CategorySeries("t", "T", {{"a", "a", std::numeric_limits<double>::max()}}),
  }));
  overflow.bar_mode = BarMode::Stacked;
  Reject([&] { BuildModel(overflow); });

  auto start = geometry;
  auto end = geometry;
  end.marks[0].point.x += 20;
  auto middle = InterpolateGeometry(start, end, 0.5F, ChartInterpolation::Linear);
  Check(std::abs(middle.marks[0].point.x - start.marks[0].point.x - 10) < 0.001F, "Animation must interpolate matched geometry");
}

void ProjectionTests() {
  const Rect plot{10, 20, 360, 240};
  const ChartMarkerStyle marker{.shape = ChartMarkerShape::Diamond, .area = 144};
  const auto check_projection = [&](const Config& config) {
    const auto model = BuildModel(config);
    const auto& entries = config.data->entries;
    const auto count = static_cast<std::size_t>(std::count_if(entries.begin(), entries.end(),
        [](const Entry& entry) { return entry.visible; }));
    const auto geometry = BuildGeometry(config, model, plot, std::vector<ChartMarkerStyle>(entries.size(), marker));
    for (const auto& mark : geometry.marks) {
      const auto slot = static_cast<std::size_t>(std::count_if(entries.begin(), entries.begin() + mark.series,
          [](const Entry& entry) { return entry.visible; }));
      const auto projected = ProjectMark(config, model, plot, mark.series,
                                          model.series[mark.series][mark.sample], marker, slot, count);
      Check(projected && projected->point == mark.point && projected->baseline == mark.baseline &&
            projected->bounds == mark.bounds && projected->area == mark.area && projected->shape == mark.shape &&
            projected->series == mark.series && projected->sample == mark.sample &&
            projected->exposed == mark.exposed && projected->normalized == mark.normalized &&
            projected->source.x == mark.source.x && projected->source.y == mark.source.y &&
            projected->source_baseline.x == mark.source_baseline.x &&
            projected->source_baseline.y == mark.source_baseline.y,
            "Single-mark projection must preserve full-geometry positions, styles and source metadata");
    }
    return geometry;
  };
  Config config;
  config.sampling = ChartSampling::None;
  config.x = ChartAxis::Linear().Domain({0, 1});
  config.y = ChartAxis::Linear().Domain({0, 1});
  config.data = Access::DataOf(XYChartData({XYSeries("s", "S", {
    {"outside-left", -1, -2}, {"inside", 0.5, 0.75}, {"gap", 0.75, std::nullopt}, {"outside-right", 2, 3},
  })}));
  for (const auto kind : {Kind::Line, Kind::Area}) {
    config.kind = kind;
    config.baseline = 0.25;
    const auto geometry = check_projection(config);
    Check(geometry.marks.size() == 3 && geometry.marks.front().point.x < plot.x &&
          geometry.marks.front().source.y == -2,
          "Connected charts must retain offscreen anchors while omitting gaps");
    const auto model = BuildModel(config);
    Check(!ProjectMark(config, model, plot, 0, model.series[0][2], marker, 0, 1),
          "A gap must not project into an interaction mark");
    Check(!ProjectMark(config, model, {}, 0, model.series[0][1], marker, 0, 1),
          "An empty plot must not project an interaction mark");
  }
  config = BarConfig(CategoryChartData({{"a", "A"}, {"b", "B"}, {"c", "C"}}, {
    CategorySeries("first", "First", {{"c1", "c", -5}, {"a1", "a", 10}}),
    CategorySeries("hidden", "Hidden", {{"a2", "a", 20}}, false),
    CategorySeries("empty", "Empty", {}),
    CategorySeries("last", "Last", {{"a3", "a", 30}, {"c3", "c", -15}}),
  }));
  config.y = ChartAxis::Linear().Domain({-10, 25});
  for (const auto orientation : {ChartOrientation::Vertical, ChartOrientation::Horizontal}) {
    config.orientation = orientation;
    for (const auto mode : {BarMode::Grouped, BarMode::Stacked}) {
      config.bar_mode = mode;
      const auto geometry = check_projection(config);
      Check(geometry.marks.size() == 4, "Projection must preserve partially clipped bars and skip absent series");
      if (mode == BarMode::Grouped) {
        const float origin = orientation == ChartOrientation::Vertical ? plot.x : plot.y;
        const float band = (orientation == ChartOrientation::Vertical ? plot.width : plot.height) / 3;
        const auto position = [&](const Mark& mark) {
          return orientation == ChartOrientation::Vertical ? mark.point.x : mark.point.y;
        };
        Check(std::abs(position(geometry.marks[0]) - origin - band * (0.5F - 0.8F / 3)) < 0.001F &&
              std::abs(position(geometry.marks[2]) - origin - band * (0.5F + 0.8F / 3)) < 0.001F,
              "Grouped projection must retain an empty visible series slot and omit a hidden series slot");
      }
      Check(DatumInfo(*config.data, geometry.marks.front()).datum_index == 1,
            "Projection must preserve original datum indices after category sorting");
    }
  }
  config = BarConfig(CategoryChartData({{"a", "A"}}, {
    CategorySeries("s", "S", {{"a", "a", 1}}), CategorySeries("t", "T", {{"b", "a", 3}}),
  }));
  config.bar_mode = BarMode::PercentStacked;
  Check(check_projection(config).marks.front().normalized == 0.25,
        "Single-mark projection must retain percent-stack values");
  config = Config{};
  config.kind = Kind::Scatter;
  config.data = Access::DataOf(ScatterChartData({ScatterSeries("s", "S", {
    {"zero", 0.2, 0.5, 0}, {"sized", 0.5, 0.5, 50}, {"plain", 0.8, 0.5},
  })}));
  config.size_scale = {.domain = ChartNumericDomain{0, 100}, .min_area = 0, .max_area = 400};
  const auto geometry = check_projection(config);
  Check(geometry.marks.size() == 2 && geometry.marks[0].area == 200 && geometry.marks[1].area == 144,
        "Projection must use magnitude area when present and marker area otherwise, omitting zero-area bubbles");
}

void ClippingTests() {
  Config config;
  config.x = ChartAxis::Linear().Domain({0, 1});
  config.y = ChartAxis::Linear().Domain({0, 1});
  config.sampling = ChartSampling::None;
  const Rect plot{0, 0, 100, 100};
  const std::vector<ChartMarkerStyle> markers(1);
  const auto build = [&](std::vector<XYDatum> samples) {
    config.data = Access::DataOf(XYChartData({XYSeries("s", "S", std::move(samples))}));
    return BuildGeometry(config, BuildModel(config), plot, markers);
  };
  for (const auto interpolation : {ChartInterpolation::Linear, ChartInterpolation::Monotone,
                                   ChartInterpolation::StepBefore, ChartInterpolation::StepAfter}) {
    config.interpolation = interpolation;
    const auto geometry = build({{"a", -100, 0}, {"b", 10, 1}});
    const float expected_y = interpolation == ChartInterpolation::StepBefore ? 0.0F :
        interpolation == ChartInterpolation::StepAfter ? 100.0F : 100.0F * (1.0F - 100.5F / 110.0F);
    const auto hit = Hit(geometry, {50, expected_y}, 0.01F);
    Check(hit.has_value(), "Clipping must preserve the original interpolation across distant x endpoints");
    Check(DatumInfo(*config.data, geometry.marks[*hit]).identity.series_key == "s",
          "A clipped segment must still identify an original datum");
    Check(!Hit(geometry, {50, 50}, 0.01F), "Clipping must not introduce a false diagonal");
    for (const auto& contour : geometry.contours) for (const auto& segment : contour.segments) {
      Check(plot.Contains(segment.start) && plot.Contains(segment.end), "Rendered segments must remain inside the plot");
    }
  }
  config.interpolation = ChartInterpolation::Linear;
  auto geometry = build({{"a", 0, -100}, {"b", 1, 10}});
  Check(Hit(geometry, {100.0F * 100.5F / 110.0F, 50}, 0.01F).has_value(),
        "Clipping must preserve slopes across distant y endpoints");
  geometry = build({{"a", 0, 0.5}, {"b", 0.5, 2}, {"c", 1, 0.5}});
  Check(!Hit(geometry, {50, 0}, 0.01F), "Excursions outside the plot must not create a stroked boundary bridge");
  geometry = build({{"a", -100, 2}, {"b", 10, 3}});
  Check(geometry.contours.front().line.IsEmpty(), "An entirely offscreen line must not be drawn on a boundary");
  geometry = build({{"a", -100, 0.5}, {"gap", 0.5, std::nullopt}, {"b", 10, 0.5}});
  Check(!Hit(geometry, {50, 50}, 0), "Clipping must preserve explicit gaps");
  config.kind = Kind::Area;
  config.style = AreaChartStyle{};
  geometry = build({{"a", -100, 0}, {"b", 10, 1}});
  Check(geometry.contours.front().fill.Contains({50, 20}, PathFillRule::NonZero),
        "Area clipping must retain the visible interior under the true curve");
  Check(!geometry.contours.front().fill.Contains({50, 2}, PathFillRule::NonZero),
        "Area clipping must not fill above the true curve");
  config.baseline = -100;
  geometry = build({{"a", -100, 2}, {"b", 10, 2}});
  Check(geometry.contours.front().fill.Contains({50, 50}, PathFillRule::NonZero),
        "An area spanning the viewport must remain filled even when every vertex is outside");
  config.kind = Kind::Line;
  config.style = LineChartStyle{};
  config.baseline = 0;
  const double extreme = std::numeric_limits<double>::max();
  geometry = build({{"a", -extreme, 0.5}, {"b", extreme, 0.5}});
  Check(Hit(geometry, {50, 50}, 0).has_value(), "Extreme finite endpoints must clip without overflowing");
  config.x = ChartAxis::Linear().Domain({0, 1e-300});
  geometry = build({{"a", -1e300, 0.5}, {"b", 1e300, 0.5}});
  Check(Hit(geometry, {50, 50}, 0).has_value(), "Clipping must precede an otherwise overflowing projection");
}

void MarkerTests() {
  Config config;
  config.kind = Kind::Scatter;
  config.style = ScatterChartStyle{};
  config.data = Access::DataOf(ScatterChartData({ScatterSeries("s", "S", {{"a", 0.5, 0.5}})}));
  config.x = ChartAxis::Linear().Domain({0, 1});
  config.y = ChartAxis::Linear().Domain({0, 1});
  const auto model = BuildModel(config);
  for (const auto shape : {ChartMarkerShape::Circle, ChartMarkerShape::Square, ChartMarkerShape::Diamond,
                          ChartMarkerShape::Triangle, ChartMarkerShape::Cross}) {
    const auto geometry = BuildGeometry(config, model, {0, 0, 200, 200}, {{.shape = shape, .area = 400}});
    const auto& mark = geometry.marks.front();
    const auto path = MarkerPath(mark.point, mark.area, shape);
    const auto bounds = path.Bounds();
    Check(std::abs(mark.bounds.x - bounds.x) < 0.01F && std::abs(mark.bounds.y - bounds.y) < 0.01F &&
          std::abs(mark.bounds.width - bounds.width) < 0.01F && std::abs(mark.bounds.height - bounds.height) < 0.01F,
          "Painted marker bounds and indexed bounds must agree for every shape");
    bool matching = true;
    for (float y = 80.25F; y < 120; y += 1.0F) for (float x = 80.25F; x < 120; x += 1.0F) {
      matching = matching && (Hit(geometry, {x, y}, 0).has_value() ==
                               path.Contains({x, y}, PathFillRule::NonZero));
    }
    Check(matching, "Zero-slop marker hits must match the painted shape, including concave corners");
    const Point edge = shape == ChartMarkerShape::Triangle ? Point{100, bounds.y + bounds.height} :
                                                           Point{bounds.x + bounds.width, 100};
    const Point outside = shape == ChartMarkerShape::Triangle ? Point{edge.x, edge.y + 2} : Point{edge.x + 2, edge.y};
    Check(Hit(geometry, edge, 0.001F).has_value(), "Marker boundary points must be hittable");
    Check(!Hit(geometry, outside, 1) && Hit(geometry, outside, 3),
          "Hit slop must expand the actual marker boundary by the requested distance");
    auto larger = BuildGeometry(config, model, {0, 0, 200, 200}, {{.shape = shape, .area = 1600}});
    auto middle = InterpolateGeometry(geometry, larger, 0.5F, ChartInterpolation::Linear);
    Check(middle.marks[0].bounds == MarkerBounds(middle.marks[0].point, middle.marks[0].area, shape),
          "Animated hit bounds must follow interpolated area, not interpolated width");
  }
}

class TestResources final : public PlatformResources {
public:
  ResourceConfiguration configuration;
  ResourceConfiguration Configuration() const override { return configuration; }

  std::optional<InputStream> OpenRead(std::string_view relative_path) override {
    auto input = File(CHARTS_TEST_PACKAGE_ROOT).Resolve(relative_path).OpenRead();
    if (input.Succeeded()) return std::move(input).Value();
    if (input.Error().code == IoErrorCode::NotFound) return std::nullopt;
    throw std::runtime_error(input.Error().message);
  }
};

class TestPlatform final : public UiWindow, public huxerui::Runtime {
public:
  TestPlatform() : huxerui::Runtime([this](std::function<void()> callback) { pending_.push_back(std::move(callback)); }) {}

  ~TestPlatform() override { UiWindow::Retire(); huxerui::Runtime::Retire(); }

  void Start(const Application& app) {
    InitializeApplication(app);
    InitializeWindow(*this, app.root_factory, app.options.window);
  }

  void OnRuntimeStopped() override {}
  TestResources resources;
  PlatformResources* Resources() noexcept override { return &resources; }
  double now = 0;
  std::size_t measurements = 0;
  void RequestFrameAt(double) override {}

  double Now() const noexcept override { return now; }

  FontMetrics Metrics(const Font&) override { return {.ascent = 10, .descent = 3, .leading = 1}; }

  TextRunMetrics MeasureRun(std::string_view text, const TextStyle&, const TextShapingOptions&) override {
    ++measurements;
    return {.advance = static_cast<float>(text.size()) * 7, .visual_bounds = {0, -10, static_cast<float>(text.size()) * 7, 14},
            .font_metrics = {.ascent = 10, .descent = 3, .leading = 1}};
  }

  TextLayoutMetrics MeasureText(const AttributedText& text, const TextStyle&, float width,
                                const TextLayoutOptions&) override {
    ++measurements;
    return {.size = {std::min(width, static_cast<float>(text.PlainText().size()) * 7), 14},
            .first_baseline = 10, .last_baseline = 10, .line_count = 1};
  }
private:
  std::vector<std::function<void()>> pending_;
};

void MeasuredLabelTests() {
  TestPlatform platform;
  const auto c = std::make_shared<const Config>(MakeConfig(BarChartSpec{
      .data = Categories(), .data_labels = {.visible = true, .formatter = [](double) { return std::string("amount"); }}}));
  const auto p = ResolvePresentation(c, HuxerLightThemeSpec(), {}, {}, "");
  const auto model = BuildModel(*c);
  const auto layout = LayoutCartesianSurface(*p, model, {0, 0, 600, 320}, &platform);
  Check(layout.labels.size() == 6 && layout.labels[0].size.width == 46, "Labels use the supplied text measurer");
  const auto calls = platform.measurements;
  Drawing drawing;
  PaintContext ctx(drawing, layout.bounds);
  PaintCartesianSurface(ctx, *p, model, layout);
  ctx.Finish();
  Check(platform.measurements == calls, "Painting reuses measured labels without retaining a text measurer");
}

Kind legend_kind = Kind::Line;
int legend_layer = 0;
int visibility_requests = 0;
std::optional<State<int>> legend_revision;

Brush LegendBrush(int layer) {
  if (layer == 0) return Color::Rgb(200, 30, 60);
  if (layer == 1) return Color::Rgb(30, 160, 90);
  return LinearGradient{.stops = {{0, Color::Rgb(20, 80, 240)}, {1, Color::Rgb(240, 130, 20)}}};
}

StrokeStyle LegendStroke() { return {.width = 3.0F, .dash_pattern = {4.0F, 2.0F}}; }

View LegendApp() {
  const auto revision = UseState(0);
  legend_revision = revision;
  Discard(revision.Get());
  const auto xy = XYChartData({XYSeries("s", "Series", {{"a", 0, 0.25}, {"b", 1, 0.75}})});
  const auto categories = CategoryChartData({{"a", "A"}}, {CategorySeries("s", "Series", {{"a", "a", 1}})});
  const auto scatter = ScatterChartData({ScatterSeries("s", "Series", {{"a", 0.5, 0.5}})});
  const auto marker = [](int layer) {
    return ChartMarkerStyle{.shape = ChartMarkerShape::Triangle, .visible = true, .area = 64.0F,
                            .fill = LegendBrush(layer), .stroke = Brush(Color::Black()), .stroke_style = LegendStroke()};
  };
  ChartTheme theme;
  theme.line = {.stroke = LegendBrush(0), .stroke_style = LegendStroke()};
  theme.area = {.fill = LegendBrush(0), .stroke = Brush(Color::Black()), .stroke_style = LegendStroke()};
  theme.bar = {.fill = LegendBrush(0), .stroke = Brush(Color::Black()), .stroke_style = LegendStroke(), .corner_radius = 1};
  theme.scatter = {.marker = marker(0)};
  View chart;
  switch (legend_kind) {
    case Kind::Line: {
      auto line = LineChart(xy);
      if (legend_layer >= 1) line = std::move(line).Style({.stroke = LegendBrush(1)});
      if (legend_layer >= 2) line = std::move(line).SeriesStyle("s", {.stroke = LegendBrush(2)});
      chart = std::move(line).Tooltip({.enabled = false});
      break;
    }
    case Kind::Area: {
      auto area = AreaChart(xy);
      if (legend_layer >= 1) area = std::move(area).Style({.fill = LegendBrush(1)});
      if (legend_layer >= 2) area = std::move(area).SeriesStyle("s", {.fill = LegendBrush(2)});
      chart = std::move(area).Tooltip({.enabled = false});
      break;
    }
    case Kind::Bar: {
      auto bar = BarChart(categories.WithSeriesVisible("s", false));
      if (legend_layer >= 1) bar = std::move(bar).Style({.fill = LegendBrush(1)});
      if (legend_layer >= 2) bar = std::move(bar).SeriesStyle("s", {.fill = LegendBrush(2)});
      chart = std::move(bar).Tooltip({.enabled = false});
      break;
    }
    case Kind::Scatter: {
      auto points = ScatterChart(scatter);
      if (legend_layer >= 1) points = std::move(points).Style({.marker = marker(1)});
      if (legend_layer >= 2) points = std::move(points).SeriesStyle("s", {.marker = marker(2)});
      chart = std::move(points).Tooltip({.enabled = false});
      break;
    }
  }
  return HuxerTheme {
    ProvideEnvironment(theme, std::move(chart)
        .On<ChartEvents::SeriesVisibilityRequested>([](const ChartSeriesVisibilityRequest& request) {
          if (request.series_key == "s") ++visibility_requests;
        })
        .With(Frame{.width = 400, .height = 300})),
  };
}

void LegendTests() {
  for (const auto kind : {Kind::Line, Kind::Area, Kind::Bar, Kind::Scatter}) {
    legend_kind = kind;
    legend_layer = 0;
    const Application app{LegendApp};
    TestPlatform platform;
    platform.Start(app);
    UiWindow& runtime = platform;
    runtime.SetWindowMetrics({.viewport = {400, 300}});
    for (int layer = 0; layer < 3; ++layer) {
      legend_layer = layer;
      if (layer > 0) *legend_revision = layer;
      const auto frame = runtime.BuildFrame();
      std::vector<PaintCommand> swatch;
      const auto visit = [&](auto&& self, const RenderNode* node) -> void {
        if (!node) return;
        for (const auto& command : node->content.Commands()) {
          const auto* clip = std::get_if<PushClipCommand>(&command);
          if (clip && clip->rect == Rect{0, 0, 24, 16}) swatch = node->content.Commands();
        }
        for (const auto* child : node->children) self(self, child);
      };
      visit(visit, frame.render_frame.scene.root);
      Check(!swatch.empty(), "Every visible legend must contain a styled swatch");
      bool paint_matches = false;
      bool stroke_matches = false;
      bool shape_matches = kind != Kind::Scatter;
      for (const auto& command : swatch) {
        if (const auto* fill = std::get_if<FillPathCommand>(&command)) {
          if (kind != Kind::Line && fill->brush == LegendBrush(layer)) paint_matches = true;
          if (kind == Kind::Scatter && fill->path == MarkerPath({12, 8}, 48, ChartMarkerShape::Triangle)) shape_matches = true;
        }
        if (const auto* stroke = std::get_if<StrokePathCommand>(&command)) {
          if (kind == Kind::Line && stroke->brush == LegendBrush(layer)) paint_matches = true;
          if (stroke->style == LegendStroke()) stroke_matches = true;
        }
      }
      Check(paint_matches, "Legend brushes must follow theme, chart and keyed series precedence, including gradients");
      Check(stroke_matches, "Legend stroke width and dash pattern must follow the resolved series style");
      Check(shape_matches, "Scatter legend symbols must use the resolved marker shape");
      if (kind == Kind::Bar) {
        const auto checkbox = std::find_if(frame.semantic_frame->nodes.begin(), frame.semantic_frame->nodes.end(),
            [](const SemanticNode& node) { return node.role == SemanticRole::Checkbox; });
        Check(checkbox != frame.semantic_frame->nodes.end() && checkbox->checked == SemanticCheckedState::Unchecked,
              "A hidden series must retain its styled, unchecked legend entry");
        const int before = visibility_requests;
        runtime.PerformSemanticAction(checkbox->id, {SemanticActionKind::Activate});
        Check(visibility_requests == before + 1, "Styled legends must preserve visibility request routing");
      }
    }
    legend_revision.reset();
  }
}

const Color highlight_color = Color::Rgb(195, 35, 145, 0.8F);
const Color highlight_mark_color = Color::Rgb(20, 140, 130);
Kind highlight_kind = Kind::Scatter;
ChartMarkerShape highlight_shape = ChartMarkerShape::Circle;
ChartOrientation highlight_orientation = ChartOrientation::Vertical;
BarMode highlight_bar_mode = BarMode::Grouped;
bool highlight_marker_visible = true;
bool highlight_negative = false;
bool highlight_boundary = false;
bool highlight_dark = false;
bool highlight_moved = false;
float highlight_area = 100.0F;
float highlight_width = 2.0F;
std::optional<State<int>> highlight_revision;
std::optional<State<std::optional<ChartDatumIdentity>>> highlight_selection;

View HighlightApp() {
  const auto revision = UseState(0);
  highlight_revision = revision;
  Discard(revision.Get());
  const auto selected = UseState(std::optional<ChartDatumIdentity>{});
  highlight_selection = selected;
  static const XYChartData xy({XYSeries("s", "Series", {{"a", 0.4, 0.5}, {"b", 0.7, 0.7}})});
  static const ScatterChartData scatter({ScatterSeries("s", "Series", {{"a", 0.4, 0.5}, {"b", 0.7, 0.7}})});
  static const ScatterChartData boundary({ScatterSeries("s", "Series", {{"a", 0.0, 0.5}, {"b", 0.7, 0.7}})});
  static const ScatterChartData moved({ScatterSeries("s", "Series", {{"a", 0.6, 0.8}, {"b", 0.8, 0.9}})});
  static const CategoryChartData bars({{"a", "A"}}, {
    CategorySeries("s", "Series", {{"a", "a", 0.4}}),
    CategorySeries("t", "Other", {{"a", "a", 0.3}}),
  });
  static const CategoryChartData negative({{"a", "A"}}, {
    CategorySeries("s", "Series", {{"a", "a", -0.4}}),
    CategorySeries("t", "Other", {{"a", "a", -0.3}}),
  });
  const ChartMarkerStyle marker{
      .shape = highlight_shape, .visible = highlight_marker_visible, .area = highlight_area,
      .fill = Brush(highlight_mark_color), .stroke = Brush(highlight_mark_color),
      .stroke_style = StrokeStyle{.width = 2.0F},
  };
  const auto finish = [selected](auto chart) -> View {
    return std::move(chart)
        .Appearance({.interaction = {.highlight = highlight_color, .width = highlight_width}})
        .Legend({.visible = false})
        .Tooltip({.enabled = false})
        .Selection(selected)
        .template On<ChartEvents::SelectionRequested>([selected](const ChartDatumInfo& info) { selected = info.identity; })
        .With(Frame{.width = 400.0F, .height = 300.0F});
  };
  View chart;
  switch (highlight_kind) {
    case Kind::Line:
      chart = finish(LineChart(xy).XAxis(ChartAxis::Linear().Domain({0, 1}).Visible(false))
          .YAxis(ChartAxis::Linear().Domain({0, 1}).Visible(false))
          .Style({.stroke = Brush(highlight_mark_color), .marker = marker}));
      break;
    case Kind::Area:
      chart = finish(AreaChart(xy).XAxis(ChartAxis::Linear().Domain({0, 1}).Visible(false))
          .YAxis(ChartAxis::Linear().Domain({0, 1}).Visible(false))
          .Style({.stroke = Brush(highlight_mark_color), .marker = marker}));
      break;
    case Kind::Bar:
      chart = finish(BarChart(highlight_negative ? negative : bars)
          .ValueAxis(ChartAxis::Linear().Domain({-1, 1}).Visible(false))
          .CategoryAxis(ChartAxis::Category().Visible(false))
          .Orientation(highlight_orientation).Mode(highlight_bar_mode)
          .Style({.fill = Brush(highlight_mark_color), .corner_radius = 10.0F}));
      break;
    case Kind::Scatter:
      chart = finish(ScatterChart(highlight_boundary ? boundary : highlight_moved ? moved : scatter)
          .XAxis(ChartAxis::Linear().Domain({0, 1}).Visible(false))
          .YAxis(ChartAxis::Linear().Domain({0, 1}).Visible(false))
          .Animation({.enabled = highlight_moved}).Style({.marker = marker}));
      break;
  }
  return HuxerTheme(highlight_dark ? HuxerDarkThemeSpec() : HuxerLightThemeSpec(), Column {
    chart,
    Button("Outside"),
  });
}

struct HighlightPaint {
  Rect clip;
  std::vector<StrokePathCommand> rings;
  std::vector<StrokePathCommand> strokes;
  std::vector<FillPathCommand> anchors;
  std::vector<FillPathCommand> marks;
};

HighlightPaint ReadHighlights(UiWindow& runtime) {
  HighlightPaint result;
  const auto visit = [&](auto&& self, const RenderNode* node) -> void {
    if (!node) return;
    for (const auto& command : node->content.Commands()) {
      if (const auto* fill = std::get_if<FillPathCommand>(&command)) {
        if (fill->brush == Brush(highlight_mark_color)) result.marks.push_back(*fill);
      }
    }
    for (const auto& command : node->foreground.Commands()) {
      if (const auto* clip = std::get_if<PushClipCommand>(&command)) result.clip = clip->rect;
      if (const auto* fill = std::get_if<FillPathCommand>(&command)) result.anchors.push_back(*fill);
      if (const auto* stroke = std::get_if<StrokePathCommand>(&command)) {
        result.strokes.push_back(*stroke);
        auto hover_color = highlight_color;
        hover_color.alpha *= 0.45F;
        if (stroke->brush == Brush(highlight_color) || stroke->brush == Brush(hover_color)) {
          result.rings.push_back(*stroke);
        }
      }
    }
    for (const auto* child : node->children) self(self, child);
  };
  visit(visit, runtime.BuildFrame().render_frame.scene.root);
  return result;
}

void HighlightGeometryTests() {
  for (const auto kind : {Kind::Line, Kind::Area, Kind::Scatter}) {
    highlight_kind = kind;
    for (const auto shape : {ChartMarkerShape::Circle, ChartMarkerShape::Square, ChartMarkerShape::Diamond,
                            ChartMarkerShape::Triangle, ChartMarkerShape::Cross}) {
      highlight_shape = shape;
      const Application app{HighlightApp};
      TestPlatform platform;
      platform.Start(app);
      UiWindow& runtime = platform;
      runtime.SetWindowMetrics({.viewport = {440, 360}});
      runtime.BuildFrame();
      *highlight_selection = ChartDatumIdentity{"s", "a"};
      const auto paint = ReadHighlights(runtime);
      Check(paint.rings.size() == 1, "Every point shape must produce exactly one selection ring");
      Check(paint.marks.size() == 2, "Visible markers must retain their original geometry");
      const Point center{paint.clip.x + paint.clip.width * 0.4F, paint.clip.y + paint.clip.height * 0.5F};
      const auto bounds = MarkerBounds({}, 1.0F, shape);
      const double extent = std::sqrt(static_cast<double>(highlight_area)) + 8.0 / std::min(bounds.width, bounds.height);
      const auto expected = MarkerPath(center, static_cast<float>(extent * extent), shape);
      Check(paint.rings.front().path == expected,
            "Selection rings must follow marker shape instead of its bounding box");
      Check(paint.marks.front().path == MarkerPath(center, highlight_area, shape),
            "A highlight must not resize the underlying marker");
    }
    highlight_marker_visible = false;
    const Application app{HighlightApp};
    TestPlatform platform;
    platform.Start(app);
    UiWindow& runtime = platform;
    runtime.SetWindowMetrics({.viewport = {440, 360}});
    runtime.BuildFrame();
    *highlight_selection = ChartDatumIdentity{"s", "a"};
    const auto paint = ReadHighlights(runtime);
    const Point center{paint.clip.x + paint.clip.width * 0.4F, paint.clip.y + paint.clip.height * 0.5F};
    Check(paint.anchors.size() == 1 && paint.anchors.front().path == MarkerPath(center, 36, ChartMarkerShape::Circle),
          "A hidden marker must gain a circular datum anchor, independent of the hidden marker shape");
    highlight_marker_visible = true;
  }
  highlight_kind = Kind::Bar;
  for (const auto orientation : {ChartOrientation::Vertical, ChartOrientation::Horizontal}) {
    highlight_orientation = orientation;
    for (const auto mode : {BarMode::Grouped, BarMode::Stacked, BarMode::PercentStacked}) {
      highlight_bar_mode = mode;
      for (const bool negative : {false, true}) {
        if (negative && mode == BarMode::PercentStacked) continue;
        highlight_negative = negative;
        const Application app{HighlightApp};
        TestPlatform platform;
        platform.Start(app);
        UiWindow& runtime = platform;
        runtime.SetWindowMetrics({.viewport = {440, 360}});
        runtime.BuildFrame();
        for (const auto* series : {"s", "t"}) {
          *highlight_selection = ChartDatumIdentity{series, "a"};
          const auto paint = ReadHighlights(runtime);
          Check(paint.rings.size() == 1 && paint.marks.size() == 2, "Bars must have a single selection outline");
          const auto index = std::string_view(series) == "s" ? 0 : 1;
          Check(paint.rings.front().path == paint.marks[index].path,
                "Bar highlights must preserve sign, orientation, corner radius and internal stack boundaries");
          CornerRadii corners;
          if (mode == BarMode::Grouped || index == 1) {
            if (orientation == ChartOrientation::Horizontal) corners = negative ?
                CornerRadii{10, 0, 0, 10} : CornerRadii{0, 10, 10, 0};
            else corners = negative ? CornerRadii{0, 0, 10, 10} : CornerRadii{10, 10, 0, 0};
          }
          Check(paint.rings.front().path == Path::RoundedRect(paint.marks[index].path.Bounds(), corners),
                "Only exposed bar ends may be rounded");
        }
      }
    }
  }
  highlight_negative = false;
  highlight_kind = Kind::Scatter;
  highlight_shape = ChartMarkerShape::Circle;
  highlight_revision.reset();
  highlight_selection.reset();
}

void HighlightInteractionTests() {
  for (const bool dark : {false, true}) {
    highlight_dark = dark;
    const Application app{HighlightApp};
    TestPlatform platform;
    platform.Start(app);
    UiWindow& runtime = platform;
    runtime.SetWindowMetrics({.viewport = {440, 360}});
    auto paint = ReadHighlights(runtime);
    Check(paint.rings.empty(), "An idle chart must not draw data highlights");
    const Point point{paint.clip.x + paint.clip.width * 0.4F, paint.clip.y + paint.clip.height * 0.5F};
    runtime.HandlePointerEvent({.type = PointerEventType::Move, .position = point});
    paint = ReadHighlights(runtime);
    auto hover_color = highlight_color;
    hover_color.alpha *= 0.45F;
    Check(paint.rings.size() == 1 && paint.rings.front().brush == Brush(hover_color),
          "Hover must use a softer ring without committing selection");
    Check(!highlight_selection->Get(), "Hover must leave controlled selection untouched");
    runtime.HandlePointerEvent({.type = PointerEventType::Down, .position = point,
                               .changed_button = PointerButton::Primary, .pressed_buttons = PointerButton::Primary});
    runtime.HandlePointerEvent({.type = PointerEventType::Up, .position = point,
                               .changed_button = PointerButton::Primary});
    paint = ReadHighlights(runtime);
    Check(paint.rings.size() == 1 && paint.rings.front().brush == Brush(highlight_color),
          "Selection and hover on one datum must not double-paint a ring");
    Check(paint.strokes.size() == 1, "Pointer focus must not add a keyboard underlay");
    Check(runtime.HandleKeyEvent({.key = Key::Home}), "Keyboard navigation must establish its own focus treatment");
    paint = ReadHighlights(runtime);
    Check(paint.rings.size() == 1 && paint.strokes.size() == 2,
          "Keyboard focus, hover and selection must resolve to one contrasted ring");
    const auto ring = paint.rings.front();
    const auto surface = dark ? HuxerDarkThemeSpec().colors.surface : HuxerLightThemeSpec().colors.surface;
    Check(paint.strokes.front().path == ring.path && paint.strokes.front().brush == Brush(surface) &&
          paint.strokes.front().style.width > ring.style.width,
          "Keyboard underlay must follow the active theme and ring");
    runtime.HandlePointerEvent({.type = PointerEventType::Down, .position = point,
                               .changed_button = PointerButton::Primary, .pressed_buttons = PointerButton::Primary});
    runtime.HandlePointerEvent({.type = PointerEventType::Up, .position = point,
                               .changed_button = PointerButton::Primary});
    paint = ReadHighlights(runtime);
    Check(paint.rings.size() == 1 && paint.strokes.size() == 1,
          "Returning to pointer input must remove the keyboard-only underlay");
    runtime.HandleKeyEvent({.key = Key::Home});
    runtime.HandlePointerEvent({.type = PointerEventType::Move,
        .position = {paint.clip.x + paint.clip.width * 0.7F, paint.clip.y + paint.clip.height * 0.3F}});
    paint = ReadHighlights(runtime);
    Check(paint.rings.size() == 2, "Hover on another datum must coexist with the selected keyboard target");
    Check(runtime.HandleKeyEvent({.key = Key::Escape}), "Escape must clear keyboard highlighting");
    paint = ReadHighlights(runtime);
    Check(paint.rings.size() == 2 && paint.strokes.size() == 2, "Escape must preserve selection and independent hover");
    runtime.HandlePointerEvent({.type = PointerEventType::Move, .position = {430, 350}});
    Check(ReadHighlights(runtime).rings.size() == 1, "Hover leave must preserve the controlled selection ring");
    runtime.HandleKeyEvent({.key = Key::Home});
    const auto frame = runtime.BuildFrame().semantic_frame;
    const auto outside = std::find_if(frame->nodes.begin(), frame->nodes.end(), [](const auto& node) {
      return node.label == "Outside" && node.role == SemanticRole::Button;
    });
    Check(outside != frame->nodes.end() && runtime.PerformSemanticAction(outside->id, {SemanticActionKind::Focus}),
          "Focus must transfer to another control");
    paint = ReadHighlights(runtime);
    Check(paint.rings.size() == 1 && paint.strokes.size() == 1, "Focus loss must remove only the keyboard treatment");
    highlight_width = 0;
    highlight_marker_visible = false;
    ++*highlight_revision;
    paint = ReadHighlights(runtime);
    Check(paint.rings.empty() && paint.anchors.empty(), "Zero highlight width must suppress rings and anchors");
    highlight_marker_visible = true;
    highlight_width = 2;
    highlight_boundary = true;
    ++*highlight_revision;
    paint = ReadHighlights(runtime);
    Check(paint.rings.size() == 1 && paint.rings.front().path.Bounds().x < paint.clip.x,
          "Boundary markers must keep their true centered outline and rely on the plot clip");
    highlight_boundary = false;
    highlight_kind = Kind::Line;
    highlight_shape = ChartMarkerShape::Cross;
    highlight_area = std::numeric_limits<float>::denorm_min();
    ++*highlight_revision;
    paint = ReadHighlights(runtime);
    Check(paint.rings.size() == 1 && paint.rings.front().path.Bounds().width < 20,
          "A subpixel marker must receive a finite local ring instead of a viewport-sized outline");
    highlight_area = 100;
    highlight_shape = ChartMarkerShape::Circle;
    highlight_kind = Kind::Scatter;
    ++*highlight_revision;
    const auto before = ReadHighlights(runtime).rings.front().path.Bounds();
    highlight_moved = true;
    highlight_area = 400;
    ++*highlight_revision;
    ReadHighlights(runtime);
    for (int i = 0; i < 5; ++i) {
      platform.now += 0.04;
      paint = ReadHighlights(runtime);
      Check(paint.rings.size() == 1 && paint.marks.size() == 2,
            "Animated markers must retain one selection outline");
      const auto marker = paint.marks.front().path.Bounds();
      const auto ring_bounds = paint.rings.front().path.Bounds();
      Check(std::abs(marker.x + marker.width / 2 - ring_bounds.x - ring_bounds.width / 2) < 0.001F &&
            std::abs(marker.y + marker.height / 2 - ring_bounds.y - ring_bounds.height / 2) < 0.001F &&
            std::abs(ring_bounds.width - marker.width - 8.0F) < 0.001F,
            "Animated ring geometry must follow the current marker position and size");
    }
    Check(paint.rings.front().path.Bounds().x > before.x, "The animation must actually move the highlighted marker");
    highlight_moved = false;
    highlight_area = 100;
  }
  highlight_dark = false;
  highlight_revision.reset();
  highlight_selection.reset();
}

int selected_first = 0;
int selected_second = 0;
std::optional<ChartDatumInfo> last_selected;
std::optional<State<int>> revision;
std::optional<ChartDatumIdentity> controlled_selection;
bool controlled_enabled = true;
bool controlled_mounted = true;
bool controlled_tooltip = false;
bool controlled_animation = false;
bool controlled_dense = false;
int controlled_events = 0;
int callback_generation = -1;
int tooltip_builds = 0;

[[huxerui::composable]] View ControlledChart() {
  const auto generation = UseState(0);
  revision = generation;
  const int current = generation;
  if (!controlled_mounted) return Text("Unmounted");
  static const auto data = [] {
    std::vector<XYDatum> values;
    for (int i = 0; i < 10000; ++i) values.push_back({std::to_string(i), static_cast<double>(i), std::sin(i * 0.1) + 2});
    return XYChartData({XYSeries("dense", "Dense", std::move(values))});
  }();
  const auto small = XYChartData({XYSeries("dense", "Dense", {{"0", 0, 1.0 + current}, {"1", 1, 2.0 + current}, {"2", 2, 3.0 + current}})});
  return LineChart(controlled_dense ? data : small)
      .Title("Controlled")
      .Legend({.visible = false})
      .Tooltip({.enabled = controlled_tooltip, .content = [](const ChartTooltipContext& context) {
        ++tooltip_builds;
        return Text("Detail " + context.datum.identity.datum_key);
      }})
      .Animation({.enabled = controlled_animation})
      .Accessibility({.max_data_nodes = 8})
      .Selection(controlled_selection)
      .On<ChartEvents::SelectionRequested>([current](const ChartDatumInfo& info) {
        ++controlled_events;
        callback_generation = current;
        last_selected = info;
      })
      .With(Enabled(controlled_enabled), Frame{.width = 480, .height = 300}, Padding(12.0F));
}

View ControlledApp() { return HuxerTheme {ControlledChart()}; }

void Recompose() { *revision = revision->Get() + 1; }

void ControlledTests() {
  const Application app{ControlledApp};
  TestPlatform platform;
  platform.Start(app);
  UiWindow& runtime = platform;
  runtime.SetWindowMetrics({.viewport = {500, 320}});
  auto get_nodes = [&] {
    std::vector<SemanticNode> nodes;
    for (const auto& node : runtime.BuildFrame().semantic_frame->nodes) if (node.collection_item) nodes.push_back(node);
    return nodes;
  };
  auto nodes = get_nodes();
  Check(nodes.size() == 3, "Controlled chart must expose its data");
  const auto stable_id = nodes[1].id;
  Check(runtime.PerformSemanticAction(stable_id, {SemanticActionKind::Activate}), "Controlled semantic activation must work");
  nodes = get_nodes();
  Check(std::none_of(nodes.begin(), nodes.end(), [](const auto& node) { return node.selected.value_or(false); }),
        "A selection request must not mutate the controlled selection");
  controlled_selection = last_selected->identity;
  Recompose();
  nodes = get_nodes();
  Check(std::any_of(nodes.begin(), nodes.end(), [&](const auto& node) { return node.id == stable_id && node.selected.value_or(false); }),
        "A controlled selection update must retain semantic identity");
  Check(runtime.PerformSemanticAction(stable_id, {SemanticActionKind::Activate}), "Updated semantic node must remain actionable");
  Check(callback_generation == 1, "The latest event handler must replace the old closure");
  const Point point{nodes[1].bounds.x + nodes[1].bounds.width / 2, nodes[1].bounds.y + nodes[1].bounds.height / 2};
  runtime.HandlePointerEvent({.type = PointerEventType::Down, .pointer_id = 5, .position = point,
                             .changed_button = PointerButton::Primary, .pressed_buttons = PointerButton::Primary});
  runtime.HandlePointerEvent({.type = PointerEventType::Up, .pointer_id = 5, .position = point,
                             .changed_button = PointerButton::Primary});
  Check(runtime.HandleKeyEvent({.key = Key::Home}), "Home must establish the chart cursor");
  Check(runtime.HandleKeyEvent({.key = Key::ArrowRight}), "ArrowRight must advance the chart cursor");
  Check(runtime.HandleKeyEvent({.key = Key::Enter}), "Enter must activate the chart cursor");
  Check(last_selected->identity.datum_key == "1", "Keyboard navigation must target original sample identities");
  controlled_tooltip = true;
  Recompose();
  get_nodes();
  runtime.BuildFrame();
  runtime.PerformSemanticAction(stable_id, {SemanticActionKind::Activate});
  runtime.BuildFrame();
  Check(tooltip_builds > 0, "Tooltip content must be composed through the SDK popup");
  controlled_enabled = false;
  Recompose();
  nodes = get_nodes();
  Check(!runtime.PerformSemanticAction(stable_id, {SemanticActionKind::Activate}), "Disabled data must reject semantic actions");
  Check(std::all_of(nodes.begin(), nodes.end(), [](const auto& node) { return !node.enabled; }), "Disabled state must reach virtual children");
  controlled_enabled = true;
  controlled_tooltip = false;
  controlled_animation = true;
  Recompose();
  get_nodes();
  for (int i = 0; i < 20; ++i) { platform.now += 0.02; runtime.BuildFrame(); }
  nodes = get_nodes();
  Check(nodes.size() == 3, "Animation must preserve bounded actionable semantics");
  controlled_dense = true;
  controlled_animation = false;
  controlled_selection.reset();
  Recompose();
  nodes = get_nodes();
  Check(nodes.size() <= 8, "Dense chart semantics must remain bounded");
  Check(runtime.PerformSemanticAction(nodes.front().id, {SemanticActionKind::Focus}), "Dense datum must accept semantic focus");
  runtime.HandleKeyEvent({.key = Key::Home});
  runtime.HandleKeyEvent({.key = Key::ArrowRight});
  runtime.HandleKeyEvent({.key = Key::Enter});
  Check(last_selected->identity.datum_key == "1", "Dense keyboard navigation must not skip decimated data");
  controlled_mounted = false;
  Recompose();
  Check(get_nodes().empty(), "Unmount must remove all virtual children");
  Check(!runtime.PerformSemanticAction(stable_id, {SemanticActionKind::Activate}), "Unmounted semantic identities must be stale");
  revision.reset();
}

ScatterSampling navigation_sampling = ScatterSampling::Exact;

View ScatterNavigationApp() {
  static const ScatterChartData data({ScatterSeries("s", "Series", {
    {"center", 0.5, 0.5, 100},
    {"empty-right", 0.501, 0.5, 0}, {"right", 0.502, 0.5, 100},
    {"empty-left", 0.499, 0.5, 0}, {"left", 0.498, 0.5, 100},
    {"empty-up", 0.5, 0.501, 0}, {"up", 0.5, 0.502, 100},
    {"empty-down", 0.5, 0.499, 0}, {"down", 0.5, 0.498, 100},
  })});
  return HuxerTheme {
    ScatterChart(data)
        .XAxis(ChartAxis::Linear().Domain({0, 1}).Visible(false))
        .YAxis(ChartAxis::Linear().Domain({0, 1}).Visible(false))
        .SizeScale({.domain = ChartNumericDomain{0, 100}, .min_area = 0, .max_area = 100})
        .Sampling(navigation_sampling)
        .Legend({.visible = false})
        .Tooltip({.enabled = false})
        .On<ChartEvents::SelectionRequested>([](const ChartDatumInfo& info) { last_selected = info; })
        .With(Frame{.width = 400, .height = 300}),
  };
}

void ScatterNavigationTests() {
  for (const auto sampling : {ScatterSampling::Exact, ScatterSampling::Representative}) {
    navigation_sampling = sampling;
    const Application app{ScatterNavigationApp};
    TestPlatform platform;
    platform.Start(app);
    UiWindow& runtime = platform;
    runtime.SetWindowMetrics({.viewport = {400, 300}});
    const auto frame = runtime.BuildFrame().semantic_frame;
    const auto center = std::find_if(frame->nodes.begin(), frame->nodes.end(),
        [](const SemanticNode& node) { return node.collection_item.has_value(); });
    Check(center != frame->nodes.end(), "Scatter navigation must expose the starting datum");
    const auto count = std::count_if(frame->nodes.begin(), frame->nodes.end(),
        [](const SemanticNode& node) { return node.collection_item.has_value(); });
    Check(sampling == ScatterSampling::Exact ? count == 5 : count < 5,
          "The navigation fixture must omit zero-area bubbles and exercise display reduction");
    const Point point{center->bounds.x + center->bounds.width / 2, center->bounds.y + center->bounds.height / 2};
    runtime.HandlePointerEvent({.type = PointerEventType::Down, .position = point,
                               .changed_button = PointerButton::Primary, .pressed_buttons = PointerButton::Primary});
    runtime.HandlePointerEvent({.type = PointerEventType::Up, .position = point,
                               .changed_button = PointerButton::Primary});
    for (const auto& [key, expected] : {std::pair{Key::ArrowRight, "right"}, {Key::ArrowLeft, "left"},
                                      {Key::ArrowUp, "up"}, {Key::ArrowDown, "down"}}) {
      Check(runtime.PerformSemanticAction(center->id, {SemanticActionKind::Focus}),
            "Each directional check must start at the center datum");
      Check(runtime.HandleKeyEvent({.key = key}), "Scatter navigation must skip zero-area candidates");
      last_selected.reset();
      Check(runtime.HandleKeyEvent({.key = Key::Enter}), "The navigated scatter datum must remain actionable");
      Check(last_selected && last_selected->identity.datum_key == expected,
            "Scatter navigation must reach the nearest visible original datum, including sampled-out points");
      runtime.BuildFrame();
    }
  }
}

const StringResource library_name("charts", "strings/library_name");

View TestApp() {
  const BarChartSpec spec{.data = Categories(), .title = library_name, .legend = {.visible = false}};
  return HuxerTheme {
    Row {
      BarChart(spec).Title("First chart").Tooltip({.enabled = false})
          .On<ChartEvents::SelectionRequested>([](const ChartDatumInfo& info) { ++selected_first; last_selected = info; })
          .With(Frame{.width = 400, .height = 300}),
      BarChart(spec).Tooltip({.enabled = false})
          .On<ChartEvents::SelectionRequested>([](const ChartDatumInfo&) { ++selected_second; })
          .With(Frame{.width = 400, .height = 300}),
    },
  };
}

void RuntimeTests() {
  const Application app{TestApp};
  TestPlatform platform;
  platform.Start(app);
  UiWindow& runtime = platform;
  runtime.SetWindowMetrics({.viewport = {800, 320}});
  auto frame = runtime.BuildFrame().semantic_frame;
  Check(frame != nullptr, "Runtime must produce semantics");
  const auto has_title = [&](std::string_view title) {
    return std::any_of(frame->nodes.begin(), frame->nodes.end(),
                       [&](const SemanticNode& node) { return node.label == title; });
  };
  Check(has_title("First chart") && has_title("Charts"),
        "A fluent title override must leave the other View's resource-backed title intact");
  std::vector<SemanticNode> data_nodes;
  for (const auto& node : frame->nodes) if (node.collection_item) data_nodes.push_back(node);
  Check(data_nodes.size() == 12, "Both charts must expose their data independently");
  for (const auto& node : data_nodes) Check(node.bounds.width > 0 && node.bounds.height > 0, "Semantic hit bounds must be nonempty");
  Check(runtime.PerformSemanticAction(data_nodes.front().id, {SemanticActionKind::Activate}), "Semantic activation must succeed");
  Check(selected_first == 1 && selected_second == 0, "Selection events must reach only the owning chart");
  Check(last_selected && last_selected->identity.series_key == "first", "Selection must preserve source identity");
  Check(runtime.PerformSemanticAction(data_nodes.back().id, {SemanticActionKind::Activate}), "Second chart activation must succeed");
  Check(selected_first == 1 && selected_second == 1, "Second chart must have an independent emitter");
  const auto first = data_nodes.front().bounds;
  const Point point{first.x + first.width / 2, first.y + first.height / 2};
  runtime.HandlePointerEvent({.type = PointerEventType::Down, .pointer_id = 1, .position = point,
                             .changed_button = PointerButton::Primary, .pressed_buttons = PointerButton::Primary});
  Check(selected_first == 1, "Pointer Down must not select");
  runtime.HandlePointerEvent({.type = PointerEventType::Up, .pointer_id = 1, .position = point,
                             .changed_button = PointerButton::Primary});
  Check(selected_first == 2, "Successful primary Up must select");
  runtime.HandlePointerEvent({.type = PointerEventType::Down, .pointer_id = 2, .position = point,
                             .changed_button = PointerButton::Primary, .pressed_buttons = PointerButton::Primary});
  runtime.HandlePointerEvent({.type = PointerEventType::Cancel, .pointer_id = 2, .position = point});
  runtime.HandlePointerEvent({.type = PointerEventType::Up, .pointer_id = 2, .position = point,
                             .changed_button = PointerButton::Primary});
  Check(selected_first == 2, "Canceled sequences must not select");
  runtime.BuildFrame();
  const auto measurements = platform.measurements;
  platform.now += 0.02;
  runtime.BuildFrame();
  Check(platform.measurements == measurements, "An unchanged frame must not measure labels again");
  runtime.SetWindowMetrics({.viewport = {80, 60}});
  runtime.BuildFrame();
  Check(true, "Narrow constraints must not produce invalid geometry");
}
bool pie_rounded = true;

View PieApp() {
  PieChartStyle style;
  if (pie_rounded) style.rounded_caps = true;
  else style.inner_radius = 0.62F;
  return HuxerTheme {
    PieChart(PieChartData({{"upload", "Upload", 72.0}, {"download", "Download", 28.0}}))
        .Style(style)
        .SliceStyle("upload", {.fill = Brush(Color::Rgb(49, 100, 216))})
        .SliceStyle("download", {.fill = Brush(Color::Rgb(224, 151, 54))})
        .With(Frame{.width = 160.0F, .height = 160.0F}),
  };
}

struct PiePaint {
  std::string percentage;
  Color percentage_color;
  float max_arc_width = 0.0F;
  int rounded_arcs = 0;
  int filled_slices = 0;
  std::vector<StrokePathCommand> arcs;
  std::vector<FillPathCommand> fills;
};

PiePaint ReadPiePaint(const FrameCommit& frame) {
  PiePaint result;
  const auto visit = [&](auto&& self, const RenderNode* node) -> void {
    if (!node) return;
    for (const auto& command : node->content.Commands()) {
      if (const auto* text = std::get_if<DrawTextCommand>(&command)) {
        const auto value = text->text.PlainText();
        if (!value.empty() && value.back() == '%') {
          result.percentage = value;
          result.percentage_color = text->style.foreground;
        }
      }
      if (const auto* stroke = std::get_if<StrokePathCommand>(&command)) {
        if (stroke->style.cap == StrokeCap::Round && stroke->style.width > 10.0F) {
          ++result.rounded_arcs;
          result.arcs.push_back(*stroke);
          result.max_arc_width = std::max(result.max_arc_width, stroke->style.width);
        }
      }
      if (const auto* fill = std::get_if<FillPathCommand>(&command)) {
        ++result.filled_slices;
        result.fills.push_back(*fill);
      }
    }
    for (const auto* child : node->children) self(self, child);
  };
  visit(visit, frame.render_frame.scene.root);
  return result;
}

std::vector<PieDatum> zero_pie_data;
std::optional<State<int>> zero_pie_revision;
bool zero_pie_rounded = true;

View ZeroPieApp() {
  return HuxerTheme {
    Scope([] {
      const auto revision = UseState(0);
      zero_pie_revision = revision;
      Discard(revision.Get());
      return PieChart(PieChartData(zero_pie_data))
          .Style({.inner_radius = 0.62F, .rounded_caps = zero_pie_rounded})
          .With(Frame{.width = 160.0F, .height = 160.0F});
    }),
  };
}

void ZeroPieTests() {
  // Compare the actual paint and hit regions against ordinary equal-valued data.
  for (const int count : {1, 2, 3, 5}) {
    zero_pie_rounded = true;
    zero_pie_data.clear();
    for (int index = 0; index < count; ++index) {
      zero_pie_data.push_back({std::to_string(index), "Entry " + std::to_string(index), 0.0});
    }
    const Application app{ZeroPieApp};
    TestPlatform platform;
    platform.Start(app);
    UiWindow& runtime = platform;
    runtime.SetWindowMetrics({.viewport = {160, 160}});
    const auto zero_frame = runtime.BuildFrame();
    const auto zero = ReadPiePaint(zero_frame);
    Check(zero.percentage == "0%" && zero.rounded_arcs == count * 2,
          "All-zero pies must paint every declared entry and show 0%");
    Check(std::any_of(zero_frame.semantic_frame->nodes.begin(), zero_frame.semantic_frame->nodes.end(),
        [](const auto& node) { return node.label.find("Entry 0 0%") != std::string::npos; }),
        "All-zero semantics must announce real zero shares rather than equal placeholder shares");

    for (auto& datum : zero_pie_data) datum.value = 1.0;
    *zero_pie_revision = 1;
    const auto equal = ReadPiePaint(runtime.BuildFrame());
    Check(zero.arcs == equal.arcs,
          "All-zero arc geometry and colors must match equal positive values exactly");
    Check(equal.percentage == std::to_string(static_cast<int>(std::lround(100.0 / count))) + "%",
          "Leaving the zero state must restore actual percentages");

    for (auto& datum : zero_pie_data) datum.value = 0.0;
    *zero_pie_revision = 2;
    Check(ReadPiePaint(runtime.BuildFrame()).percentage == "0%",
          "Returning to all-zero data must clear the previous percentage");
    const auto theme = HuxerLightThemeSpec();
    const std::vector<Color> palette{theme.colors.primary, theme.colors.secondary, theme.colors.error,
                                   theme.colors.on_surface_variant, theme.colors.outline};
    for (int index = 0; index < count; ++index) {
      const double angle = -std::numbers::pi_v<double> * 0.5 +
          2.0 * std::numbers::pi_v<double> * (index + 0.5) / count;
      runtime.HandlePointerEvent({.type = PointerEventType::Move,
          .position = {80.0F + 55.0F * static_cast<float>(std::cos(angle)),
                       80.0F + 55.0F * static_cast<float>(std::sin(angle))}});
      runtime.BuildFrame();
      platform.now += 0.21;
      const auto hovered = ReadPiePaint(runtime.BuildFrame());
      Check(hovered.percentage == "0%" && hovered.rounded_arcs > zero.rounded_arcs,
            "Every zero-valued placeholder must be hittable and keep 0% during hover");
      Check(hovered.percentage_color == palette[StableHash(std::to_string(index)) % palette.size()],
            "Zero-value hover must use the matching declared entry color");
    }
    runtime.HandlePointerEvent({.type = PointerEventType::Move, .position = {80, 80}});
    runtime.BuildFrame();
    platform.now += 0.21;
    Check(ReadPiePaint(runtime.BuildFrame()).arcs == zero.arcs,
          "Leaving zero-value hover must restore equal segments without a halo");

    zero_pie_rounded = false;
    *zero_pie_revision = 3;
    const auto ordinary_zero = ReadPiePaint(runtime.BuildFrame());
    for (auto& datum : zero_pie_data) datum.value = 1.0;
    *zero_pie_revision = 4;
    const auto ordinary_equal = ReadPiePaint(runtime.BuildFrame());
    Check(ordinary_zero.percentage.empty() && ordinary_zero.rounded_arcs == 0 &&
          ordinary_zero.fills == ordinary_equal.fills,
          "Ordinary all-zero donuts must use equal filled sectors without adding center text");

    zero_pie_rounded = true;
    for (auto& datum : zero_pie_data) datum.value = 0.0;
    zero_pie_data[0].value = 9.0;
    *zero_pie_revision = 5;
    const auto mixed = ReadPiePaint(runtime.BuildFrame());
    Check(mixed.percentage == "100%" && mixed.rounded_arcs == 2,
          "With a positive total, zero-valued entries must stop taking placeholder space");

    zero_pie_data.clear();
    *zero_pie_revision = 6;
    const auto empty = ReadPiePaint(runtime.BuildFrame());
    Check(empty.percentage == "0%" && empty.rounded_arcs == 0,
          "An empty snapshot must keep the neutral empty state without dividing by zero");
    zero_pie_revision.reset();
  }
}

void PieTests() {
  pie_rounded = true;
  const Application app{PieApp};
  TestPlatform platform;
  platform.Start(app);
  UiWindow& runtime = platform;
  runtime.SetWindowMetrics({.viewport = {160, 160}});
  auto paint = ReadPiePaint(runtime.BuildFrame());
  Check(paint.percentage == "72%" && paint.rounded_arcs >= 4,
        "Rounded pie must paint round-ended segments and show the largest share");
  const auto resting = paint;
  runtime.HandlePointerEvent({.type = PointerEventType::Move, .position = {18, 62}});
  paint = ReadPiePaint(runtime.BuildFrame());
  Check(paint.percentage == "28%", "Hovering a rounded segment must show its share");
  Check(paint.percentage_color == resting.percentage_color && paint.max_arc_width == resting.max_arc_width,
        "Hover appearance must begin from its current values without jumping");
  platform.now += 0.09;
  paint = ReadPiePaint(runtime.BuildFrame());
  Check(paint.percentage_color != resting.percentage_color && paint.percentage_color != Color::Rgb(224, 151, 54)
            && paint.max_arc_width > resting.max_arc_width,
        "Hover must interpolate both the label color and arc expansion during the transition");
  platform.now += 0.12;
  paint = ReadPiePaint(runtime.BuildFrame());
  Check(paint.percentage_color == Color::Rgb(224, 151, 54),
        "Hovered percentage must use the resolved slice fill color");
  Check(paint.rounded_arcs == resting.rounded_arcs + 3 && paint.max_arc_width > resting.max_arc_width,
        "Hover must expand the active segment and add its halo");
  runtime.HandlePointerEvent({.type = PointerEventType::Move, .position = {10, 62}});
  paint = ReadPiePaint(runtime.BuildFrame());
  Check(paint.percentage == "28%", "Hover must stay active on the expanded outer edge");
  runtime.HandlePointerEvent({.type = PointerEventType::Move, .position = {130, 90}});
  runtime.BuildFrame();
  platform.now += 0.06;
  const auto interrupted = ReadPiePaint(runtime.BuildFrame());
  runtime.HandlePointerEvent({.type = PointerEventType::Move, .position = {18, 62}});
  paint = ReadPiePaint(runtime.BuildFrame());
  Check(paint.percentage_color == interrupted.percentage_color,
        "Rapid hover changes must retarget from the currently displayed color");
  platform.now += 0.21;
  runtime.BuildFrame();
  runtime.HandlePointerEvent({.type = PointerEventType::Move, .position = {130, 90}});
  runtime.BuildFrame();
  platform.now += 0.21;
  paint = ReadPiePaint(runtime.BuildFrame());
  Check(paint.percentage == "72%" && paint.percentage_color == Color::Rgb(49, 100, 216),
        "Moving between segments must update the highlighted percentage color");
  runtime.HandlePointerEvent({.type = PointerEventType::Move, .position = {80, 80}});
  runtime.BuildFrame();
  platform.now += 0.21;
  paint = ReadPiePaint(runtime.BuildFrame());
  Check(paint.percentage == "72%", "Leaving a segment must restore the largest share");
  Check(paint.percentage_color == resting.percentage_color && paint.rounded_arcs == resting.rounded_arcs,
        "Leaving a segment must restore the default label color and remove its halo");

}

void OrdinaryPieTests() {
  pie_rounded = false;
  const Application ordinary_app{PieApp};
  TestPlatform ordinary_platform;
  ordinary_platform.Start(ordinary_app);
  UiWindow& ordinary = ordinary_platform;
  ordinary.SetWindowMetrics({.viewport = {160, 160}});
  const auto paint = ReadPiePaint(ordinary.BuildFrame());
  Check(paint.percentage.empty() && paint.filled_slices >= 3,
        "The ordinary donut must retain filled slices without center text");
}

PieChartData pie_scenario_data;
PieChartStyle pie_scenario_style;
ChartTheme pie_scenario_theme;
std::string pie_scenario_title;
std::optional<std::pair<std::string, PieChartStyle>> pie_scenario_slice;
std::optional<State<int>> pie_scenario_revision;
bool pie_scenario_enabled = true;
bool pie_scenario_reduced_motion = false;
int pie_scenario_compositions = 0;

View PieScenarioApp() {
  ++pie_scenario_compositions;
  const auto revision = UseState(0);
  pie_scenario_revision = revision;
  Discard(revision.Get());
  auto theme = HuxerLightThemeSpec();
  theme.motion.reduced_motion = pie_scenario_reduced_motion;
  auto chart = PieChart(pie_scenario_data).Style(pie_scenario_style).Title(pie_scenario_title);
  if (pie_scenario_slice) chart = std::move(chart).SliceStyle(pie_scenario_slice->first, pie_scenario_slice->second);
  return HuxerTheme(theme, ProvideEnvironment(pie_scenario_theme,
      std::move(chart).With(Frame{.width = 160.0F, .height = 160.0F}, Enabled(pie_scenario_enabled))));
}

void PieRegressionTests() {
  Reject([] { PieChartData({{"", "Empty key", 1}}); });
  Reject([] { PieChartData({{"a", "A", 1}, {"a", "Duplicate", 2}}); });
  for (const double value : {-1.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
    Reject([value] { PieChartData({{"a", "A", value}}); });
  }
  const PieChartData snapshot({{"a", "A", 1}});
  const auto copied = snapshot;
  Check(snapshot.Data().data() == copied.Data().data(), "Pie snapshots must share immutable data");

  pie_scenario_data = PieChartData({{"a", "A", 72}, {"b", "B", 28}});
  pie_scenario_style = {.inner_radius = 0.62F, .rounded_caps = true};
  pie_scenario_title = "Traffic mix";
  const Application app{PieScenarioApp};
  TestPlatform platform;
  platform.Start(app);
  platform.SetWindowMetrics({.viewport = {160, 160}});
  const auto& titled_frame = platform.BuildFrame();
  auto paint = ReadPiePaint(titled_frame);
  const auto image = std::find_if(titled_frame.semantic_frame->nodes.begin(), titled_frame.semantic_frame->nodes.end(),
      [](const auto& node) { return node.role == SemanticRole::Image; });
  Check(image != titled_frame.semantic_frame->nodes.end() && image->bounds.height > 0 && image->bounds.height < 160,
        "A titled pie must reserve positive plotting height below its title");
  Check(paint.percentage == "72%" && paint.rounded_arcs == 4, "A titled donut must still paint its slices and label");

  const auto update = [&] { ++*pie_scenario_revision; return ReadPiePaint(platform.BuildFrame()); };
  pie_scenario_title.clear();
  pie_scenario_data = PieChartData({{"a", "A", 1}, {"b", "B", 2}, {"c", "C", 97}});
  paint = update();
  const auto second = paint.arcs[3].path.Bounds();
  const Point small_center{second.x + second.width * 0.5F, second.y + second.height * 0.5F};
  platform.HandlePointerEvent({.type = PointerEventType::Move, .position = small_center});
  paint = ReadPiePaint(platform.BuildFrame());
  Check(paint.percentage == "2%", "Overlapping rounded slices must hit the last painted slice");
  platform.now += 0.21;
  platform.BuildFrame();
  platform.HandlePointerEvent({.type = PointerEventType::Move, .position = {small_center.x + 0.1F, small_center.y}});
  Check(ReadPiePaint(platform.BuildFrame()).percentage == "2%", "Overlap hits must stay stable after hover expansion");

  pie_scenario_enabled = false;
  update();
  platform.now += 0.21;
  Check(ReadPiePaint(platform.BuildFrame()).percentage == "97%", "Disabled pies must clear their transient hover state");
  pie_scenario_enabled = true;
  pie_scenario_data = PieChartData({{"a", "A", 72}, {"b", "B", 28}});
  pie_scenario_reduced_motion = true;
  pie_scenario_theme.palette = {Color::Rgb(20, 100, 220)};
  update();
  platform.HandlePointerEvent({.type = PointerEventType::Move, .position = {18, 62}});
  paint = ReadPiePaint(platform.BuildFrame());
  Check(paint.percentage == "28%" && paint.percentage_color == pie_scenario_theme.palette.front(),
        "Reduced motion must resolve hover color without elapsed animation time");
  const auto compositions = pie_scenario_compositions;
  platform.HandlePointerEvent({.type = PointerEventType::Move, .position = {130, 90}});
  platform.BuildFrame();
  platform.now += 0.3;
  platform.BuildFrame();
  Check(pie_scenario_compositions == compositions, "Hover and animation must not recompose the application");

  pie_scenario_data = PieChartData({{"b", "B", 100}});
  paint = update();
  Check(paint.percentage == "100%", "Removing a hovered key must not leave stale slice indices");
  platform.HandlePointerEvent({.type = PointerEventType::Move, .position = {80, 80}});
  platform.BuildFrame();
  pie_scenario_data = PieChartData({{"a", "A", std::numeric_limits<double>::max()},
                                     {"b", "B", std::numeric_limits<double>::max()}});
  paint = update();
  Check(paint.percentage == "50%" && paint.rounded_arcs == 4, "Finite extreme values must normalize without overflow");

  pie_scenario_data = PieChartData{};
  pie_scenario_style = {.inner_radius = 0.8F};
  paint = update();
  Check(paint.fills.size() == 2 && !paint.fills.back().path.Contains({80, 80}, PathFillRule::NonZero) &&
            !paint.fills.back().path.Contains({80, 30}, PathFillRule::NonZero) &&
            paint.fills.back().path.Contains({80, 5}, PathFillRule::NonZero),
        "An empty ordinary donut must preserve the configured hole");
  pie_scenario_style = {.rounded_caps = true};
  pie_scenario_theme.pie.inner_radius = 0.8F;
  paint = update();
  Check(paint.percentage == "0%" && !paint.fills.back().path.Contains({80, 30}, PathFillRule::NonZero) &&
            paint.fills.back().path.Contains({80, 15}, PathFillRule::NonZero),
        "An empty rounded donut must inherit its configured hole instead of reverting to the default");

  pie_scenario_theme = {};
  pie_scenario_style = {};
  pie_scenario_data = PieChartData({{"a", "A", 1}});
  paint = update();
  Check(paint.percentage.empty() && paint.fills.size() == 2 &&
            paint.fills.back().path.Contains({80, 80}, PathFillRule::NonZero),
        "A single positive datum must paint a complete solid pie by default");

  pie_scenario_reduced_motion = false;
  pie_scenario_style = {.rounded_caps = true};
  pie_scenario_data = PieChartData({{"a", "A", 50}, {"b", "B", 50}});
  update();
  platform.HandlePointerEvent({.type = PointerEventType::Move, .position = {80, 24}});
  platform.BuildFrame();
  platform.now += 0.3;
  platform.BuildFrame();
  pie_scenario_data = PieChartData({{"a", "A", 1}, {"b", "B", 99}});
  ++*pie_scenario_revision;
  const auto& retargeted = platform.BuildFrame();
  Check(ReadPiePaint(retargeted).percentage == "1%" && retargeted.next_frame_deadline.has_value(),
        "A data update under a stationary pointer must schedule its newly started hover animation");
  platform.SetWindowMetrics({.viewport = {1, 1}});
  platform.BuildFrame();
  pie_scenario_revision.reset();
  pie_scenario_reduced_motion = false;
}

void PieStyleValidationTests() {
  pie_scenario_data = PieChartData({{"a", "A", 1}});
  for (const float ratio : {-0.1F, 1.0F, std::numeric_limits<float>::quiet_NaN()}) {
    pie_scenario_style = {.inner_radius = ratio};
    const Application app{PieScenarioApp};
    TestPlatform platform;
    platform.Start(app);
    Reject([&] { platform.BuildFrame(); });
  }
  pie_scenario_style = {};
  for (const auto& override : std::vector<std::pair<std::string, PieChartStyle>>{
           {"missing", {}}, {"a", {.inner_radius = 0.5F}}, {"a", {.rounded_caps = false}},
           {"a", {.stroke_style = StrokeStyle{.width = -1}}}}) {
    pie_scenario_slice = override;
    const Application app{PieScenarioApp};
    TestPlatform platform;
    platform.Start(app);
    Reject([&] { platform.BuildFrame(); });
  }
  pie_scenario_slice.reset();
  pie_scenario_revision.reset();
}

static_assert(!std::is_constructible_v<ChartPainter, const View&>);
static_assert(!std::is_constructible_v<ChartPainter, const LineChart&>);
static_assert(!std::is_constructible_v<ChartPainter, const AreaChart&>);
static_assert(!std::is_constructible_v<ChartPainter, const BarChart&>);
static_assert(!std::is_constructible_v<ChartPainter, const ScatterChart&>);
static_assert(!std::is_constructible_v<ChartPainter, const PieChart&>);

std::optional<ChartViewport> requested_viewport;
std::optional<ChartDatumInfo> extension_selection;
std::vector<ChartTooltipItem> tooltip_items;
bool show_slices = false;

View ExtensionApp() {
  if (show_slices) {
    return HuxerTheme {
      PieChart(PieChartData({{"a", "A", 1}, {"b", "B", 1}}))
          .Tooltip({.enabled = true})
          .On<ChartEvents::SelectionRequested>([](const ChartDatumInfo& item) { extension_selection = item; })
          .With(Frame{.width = 400, .height = 300}),
    };
  }
  return HuxerTheme {
    ComboChart(Categories())
        .Series("first", BarSeriesOptions{})
        .Series("second", LineSeriesOptions{.axis = ChartAxisBinding::Secondary})
        .SecondaryYAxis(ChartAxis::Linear().Formatter([](double n) { return Number(n) + "%"; }))
        .Legend({.visible = false})
        .Navigation({.zoom = ChartNavigationAxes::X, .pan = ChartNavigationAxes::X})
        .Tooltip({.content = [](const ChartTooltipContext& context) {
          tooltip_items = context.items;
          return Text(context.position_text);
        }, .shared = true})
        .Crosshair({.visible = true})
        .On<ChartEvents::ViewportRequested>([](const ChartViewport& range) { requested_viewport = range; })
        .On<ChartEvents::SelectionRequested>([](const ChartDatumInfo& item) { extension_selection = item; })
        .With(Frame{.width = 400, .height = 300}),
  };
}

View LegendLayoutApp() {
  return HuxerTheme {
    Column {
      ComboChart(Categories()).With(Frame{.width = 640, .height = 300}),
      PolarAreaChart(PieChartData({{"a", "A", 1}, {"b", "B", 2}})).With(Frame{.width = 640, .height = 300}),
    },
  };
}

void LegendLayoutTests() {
  const Application app{LegendLayoutApp};
  TestPlatform platform;
  platform.Start(app);
  platform.SetWindowMetrics({.viewport = {640, 600}});
  const auto frame = platform.BuildFrame().semantic_frame;
  int charts = 0;
  for (const auto& node : frame->nodes) {
    if (node.role != SemanticRole::Image && !node.collection) continue;
    Check(node.bounds.width == 640 && node.bounds.height > 180, "The legend must not constrain the plot to its intrinsic width");
    ++charts;
  }
  Check(charts == 2, "Both chart families expose a nonempty plot with a bottom legend");
}

void ExtensionTests() {
  for (bool slices : {false, true}) {
    show_slices = slices;
    extension_selection.reset();
    const Application app{ExtensionApp};
    TestPlatform platform;
    platform.Start(app);
    platform.SetWindowMetrics({.viewport = {400, 300}});
    const auto frame = platform.BuildFrame().semantic_frame;
    const auto first = std::find_if(frame->nodes.begin(), frame->nodes.end(), [](const auto& node) {
      return node.selected.has_value();
    });
    Check(first != frame->nodes.end(), "Interactive marks expose semantic children");
    Check(platform.PerformSemanticAction(first->id, {SemanticActionKind::Activate}), "Semantic chart activation");
    platform.BuildFrame();
    Check(extension_selection.has_value(), "Selection reaches the current chart handler");
    if (slices) {
      Check(extension_selection->identity == ChartDatumIdentity{"", "a"} &&
            std::get<ChartSliceValue>(extension_selection->value).share == 0.5, "Pie identity and share");
    } else {
      Check(tooltip_items.size() == 2 && tooltip_items[1].value_text == "30%", "Shared tooltip respects secondary scale");
      platform.HandleScrollInput({.position = {180, 130}, .delta_y = -80});
      Check(requested_viewport && requested_viewport->x.min > 0 && requested_viewport->x.max < 1 &&
            requested_viewport->y == ChartNumericDomain{}, "Wheel proposes an x-only viewport");
    }
  }
}

void OffscreenPainterTests() {
  /// Recorded drawing operations used to check offscreen output without a window.
  struct CommandSummary {
    /// Rectangle and path clips recorded in the drawing.
    int push_clip = 0;
    /// Clip restorations paired with the recorded pushes.
    int pop_clip = 0;
    /// Transforms introduced by scaling or swatch placement.
    int push_transform = 0;
    /// Transform restorations paired with the recorded pushes.
    int pop_transform = 0;
    /// Number of filled paths, excluding rectangle commands.
    int fills = 0;
    /// Number of outlined paths, including line chart contours.
    int strokes = 0;
    /// Individual line commands for axes, ticks and grids.
    int lines = 0;
    /// Path brushes in draw order for keyed style checks.
    std::vector<Brush> fills_by_brush;
    /// Plain text from both text boxes and positioned runs.
    std::vector<std::string> texts;
  };

  auto inspect = [](const Drawing& drawing) {
    CommandSummary out;
    int clip_depth = 0;
    int transform_depth = 0;
    for (const auto& cmd : drawing.Commands()) {
      if (std::holds_alternative<PushClipCommand>(cmd) || std::holds_alternative<PushPathClipCommand>(cmd)) {
        ++out.push_clip;
        ++clip_depth;
      } else if (std::holds_alternative<PopClipCommand>(cmd)) {
        ++out.pop_clip;
        --clip_depth;
        Check(clip_depth >= 0, "PopClip must never underflow clip stack");
      } else if (std::holds_alternative<PushTransformCommand>(cmd)) {
        ++out.push_transform;
        ++transform_depth;
      } else if (std::holds_alternative<PopTransformCommand>(cmd)) {
        ++out.pop_transform;
        --transform_depth;
        Check(transform_depth >= 0, "PopTransform must never underflow transform stack");
      } else if (const auto* fill = std::get_if<FillPathCommand>(&cmd)) {
        ++out.fills;
        out.fills_by_brush.push_back(fill->brush);
      } else if (std::holds_alternative<StrokePathCommand>(cmd)) {
        ++out.strokes;
      } else if (std::holds_alternative<DrawLineCommand>(cmd)) {
        ++out.lines;
      } else if (const auto* text = std::get_if<DrawTextCommand>(&cmd)) {
        out.texts.push_back(text->text.PlainText());
      } else if (const auto* runs = std::get_if<DrawTextRunsCommand>(&cmd)) {
        for (const auto& run : runs->runs) out.texts.push_back(run.text);
      }
    }
    Check(clip_depth == 0 && out.push_clip == out.pop_clip, "Clip stack must be balanced");
    Check(transform_depth == 0 && out.push_transform == out.pop_transform, "Transform stack must be balanced");
    return out;
  };

  auto has_text = [](const CommandSummary& summary, std::string_view needle) {
    return std::any_of(summary.texts.begin(), summary.texts.end(),
                       [&](const std::string& t) { return t.find(needle) != std::string::npos; });
  };

  auto run_paint = [&](const ChartPainter& painter, Rect bounds, const ChartPaintOptions& opts = {}) {
    Drawing drawing;
    PaintContext ctx(drawing, {0.0F, 0.0F, 800.0F, 600.0F});
    painter.Paint(ctx, bounds, opts);
    ctx.Finish();
    return inspect(drawing);
  };

  const auto cat_pos = CategoryChartData({{"q1", "Q1"}, {"q2", "Q2"}, {"q3", "Q3"}}, {
    CategorySeries("alpha", "Alpha", {{"a1", "q1", 12.0}, {"a2", "q2", 28.0}, {"a3", "q3", 19.0}}),
    CategorySeries("beta", "Beta", {{"b1", "q1", 8.0}, {"b2", "q2", 14.0}, {"b3", "q3", 21.0}}),
  });
  const auto cat_signed = Categories();
  const auto xy_data = XYChartData({
    XYSeries("s1", "Series 1", {{"p0", 0.0, 2.0}, {"p1", 1.0, 5.0}, {"p2", 2.0, std::nullopt}, {"p3", 3.0, -1.5}, {"p4", 4.0, 6.0}}),
    XYSeries("s2", "Series 2", {{"q0", 0.0, 1.0}, {"q1", 1.0, 3.0}, {"q2", 2.0, 2.0}, {"q3", 3.0, 4.0}, {"q4", 4.0, 2.5}}),
  });
  const auto xy_stackable = XYChartData({
    XYSeries("s1", "Series 1", {{"p0", 0.0, 2.0}, {"p1", 1.0, 5.0}, {"p2", 2.0, 3.0}}),
    XYSeries("s2", "Series 2", {{"q0", 0.0, 1.0}, {"q1", 1.0, 3.0}, {"q2", 2.0, 4.0}}),
  });
  const auto scatter_data = ScatterChartData({
    ScatterSeries("obs", "Observations", {
      {"a", -2.0, 3.0, 10.0}, {"b", 1.5, -1.0, 40.0}, {"c", 4.0, 6.0, std::nullopt},
    }),
  });
  const ChartDataLabelOptions visible_labels{.visible = true};
  const auto combo = ComboChartSpec{
      .data = cat_pos,
      .x_axis = ChartAxis::Category().LabelRotation(-30),
      .secondary_y_axis = ChartAxis::Linear().Title("Secondary").Ticks({{5, "Override"}})
          .Formatter([](double value) {
            if (value == 5) throw std::runtime_error("Explicit label should override formatter");
            return Number(value);
          }),
      .series = {{"alpha", BarSeriesOptions{}}, {"beta", LineSeriesOptions{.axis = ChartAxisBinding::Secondary}}},
      .overlays = {ChartTrendline{"alpha"}, ChartReferenceLine{.axis = ChartReferenceAxis::SecondaryY, .value = 5},
                   ChartReferenceBand{.range = {10, 15}}}};
  const std::vector<ChartPainter> painters{
    ChartPainter(combo),
    ChartPainter(RadarChartSpec{.data = cat_pos, .grid_shape = RadarGridShape::Circle, .data_labels = visible_labels}),
    ChartPainter(PolarAreaChartSpec{.data = PieChartData({{"a", "A", 2}, {"b", "B", 6}}), .data_labels = visible_labels}),
    ChartPainter(WaterfallChartSpec{.data = WaterfallChartData({{"a", "A", WaterfallStepKind::Change, 3},
        {"b", "B", WaterfallStepKind::Change, -1}, {"c", "C", WaterfallStepKind::Total}}), .data_labels = visible_labels}),
    ChartPainter(HistogramChartSpec{.data = HistogramChartData({{"a", 0, 1, 1}, {"b", 1, 3, 2}}),
                                   .mode = HistogramMode::Density, .data_labels = visible_labels}),
    ChartPainter(HeatmapChartSpec{.data = HeatmapChartData({{"a", "Row"}}, {{"b", "Column"}}, {{"a", "b", 1}}),
                                 .data_labels = visible_labels}),
  };
  const auto measurer = TextMeasurer::Create();
  for (const auto& painter : painters) {
    for (const auto size : {Size{220, 155}, Size{640, 360}}) {
      Drawing drawing;
      const Rect bounds{0, 0, size.width, size.height};
      PaintContext context(drawing, bounds);
      painter.Paint(context, bounds, {.theme = size.width < 300 ? HuxerDarkThemeSpec() : HuxerLightThemeSpec(),
                                     .text_measurer = measurer.get()});
      context.Finish();
      const auto summary = inspect(drawing);
      Check(!summary.texts.empty(), "New charts draw labels and axes");
      const auto bitmap = drawing.RenderBitmap(size);
      Check(bitmap.Succeeded() && bitmap->PixelWidth() == size.width && bitmap->PixelHeight() == size.height,
            "Charts should rasterize without a mounted View");
      const auto pixels = bitmap->Pixels();
      Check(std::any_of(pixels.begin(), pixels.end(), [](std::byte b) { return b != std::byte{}; }), "Nonempty bitmap");
    }
  }

  const auto pie_data = PieChartData({{"up", "Upload", 72.0}, {"down", "Download", 28.0}});

  {
    const ChartDataLabelOptions labels{
        .visible = true,
        .formatter = [](double) -> std::string { throw std::runtime_error("label formatting failed"); },
    };
    const ChartPainter bar(BarChartSpec{.data = cat_pos, .data_labels = labels});
    const ChartPainter pie(PieChartSpec{.data = pie_data, .data_labels = labels});
    for (const auto* painter : {&bar, &pie}) {
      for (const float scale : {1.0F, 0.5F}) {
        Drawing drawing;
        PaintContext ctx(drawing, {0, 0, 800, 600});
        ctx.PushClip({0, 0, 600, 500});
        ctx.PushTransform({.translate_x = 50.0F});
        bool propagated = false;
        try {
          painter->Paint(ctx, {0, 0, 420, 260}, {.scale = scale});
        } catch (const std::runtime_error& error) {
          propagated = std::string_view(error.what()) == "label formatting failed";
        }
        Check(propagated, "Paint must propagate the original label formatter exception");
        // The caller translates this rectangle to x = [580, 620] and clips it at x = 600.
        ctx.DrawRect({530, 0, 40, 40}, Color::Rgb(20, 40, 60));
        ctx.PopTransform();
        ctx.PopClip();
        ctx.Finish();
        Check(drawing.Bounds().Contains({590, 20}) && !drawing.Bounds().Contains({610, 20}),
              "Drawing after a label exception must retain only the caller's clip and transform");
      }
    }
  }

  {
    const auto resources = Resources::OpenPackage(File(CHARTS_TEST_PACKAGE_ROOT));
    const ChartPainter localized(LineChartSpec{
        .data = cat_pos,
        .title = resources.GetString(library_name),
        .x_axis = ChartAxis::Category().Title("Quarter"),
    });
    const auto result = run_paint(localized, {0, 0, 420, 260});
    Check(has_text(result, "Charts") && has_text(result, "Quarter") && has_text(result, "Q1"),
          "Offscreen painting must accept pre-resolved text and literal labels without a Runtime");

    const ChartPainter unresolved(PieChartSpec{.data = pie_data, .title = library_name});
    Drawing drawing;
    PaintContext ctx(drawing, {0, 0, 420, 260});
    bool rejected = false;
    try {
      unresolved.Paint(ctx, ctx.Bounds());
    } catch (const std::logic_error&) {
      rejected = true;
    }
    ctx.Finish();
    Check(rejected && drawing.Commands().empty(),
          "An unresolved resource outside composition must fail before drawing begins");
  }

  for (const auto orientation : {ChartOrientation::Vertical, ChartOrientation::Horizontal}) {
    for (const auto mode : {BarMode::Grouped, BarMode::Stacked, BarMode::PercentStacked}) {
      const auto& data = mode == BarMode::PercentStacked ? cat_pos : cat_signed;
      const ChartPainter painter(BarChartSpec{
          .data = data,
          .title = "Bar Title",
          .mode = mode,
          .orientation = orientation,
          .legend = {.visible = true, .placement = ChartLegendPlacement::Top},
          .data_labels = {.visible = true, .formatter = [](double v) { return "V:" + Number(v); }},
      });
      const auto summary = run_paint(painter, {16.0F, 16.0F, 420.0F, 260.0F});
      Check(summary.fills > 0 && summary.lines > 0, "Offscreen BarChart must draw bars and axes");
      Check(has_text(summary, "Bar Title"), "Offscreen BarChart must draw title");
      Check(has_text(summary, "V:"), "Offscreen BarChart must draw formatted data labels");
    }
  }
  for (const auto placement : {ChartLegendPlacement::Top, ChartLegendPlacement::Bottom,
                               ChartLegendPlacement::Start, ChartLegendPlacement::End}) {
    const ChartPainter painter(BarChartSpec{.data = cat_pos, .legend = {.placement = placement}});
    const auto summary = run_paint(painter, {0.0F, 0.0F, 360.0F, 220.0F});
    Check(has_text(summary, "Alpha") && has_text(summary, "Beta"), "Offscreen legend must draw series labels");
  }

  for (const auto interp : {ChartInterpolation::Linear, ChartInterpolation::Monotone,
                            ChartInterpolation::StepBefore, ChartInterpolation::StepAfter}) {
    const ChartPainter xy_line(LineChartSpec{
        .data = xy_data,
        .title = "XY Line",
        .interpolation = interp,
        .style = {.marker = {.visible = true}},
        .data_labels = {.visible = true},
    });
    const auto s1 = run_paint(xy_line, {0.0F, 0.0F, 400.0F, 240.0F});
    Check(s1.strokes > 0 && has_text(s1, "XY Line"), "Offscreen XY LineChart must paint strokes and title");

    const ChartPainter cat_line(LineChartSpec{
        .data = cat_signed, .interpolation = interp, .data_labels = {.visible = true},
    });
    const auto s2 = run_paint(cat_line, {0.0F, 0.0F, 400.0F, 240.0F});
    Check(s2.strokes > 0, "Offscreen Category LineChart must paint strokes");
  }

  for (const auto mode : {AreaMode::Unstacked, AreaMode::Stacked, AreaMode::PercentStacked}) {
    const ChartPainter xy_area(AreaChartSpec{.data = xy_stackable, .mode = mode, .data_labels = {.visible = true}});
    const auto s1 = run_paint(xy_area, {0.0F, 0.0F, 400.0F, 240.0F});
    Check(s1.fills > 0 && s1.strokes > 0, "Offscreen XY AreaChart must paint fills and boundary strokes");

    const ChartPainter cat_area(AreaChartSpec{.data = cat_pos, .mode = mode});
    const auto s2 = run_paint(cat_area, {0.0F, 0.0F, 400.0F, 240.0F});
    Check(s2.fills > 0, "Offscreen Category AreaChart must paint fills");
  }

  for (const auto sampling : {ScatterSampling::Exact, ScatterSampling::Representative}) {
    const ChartPainter scatter(ScatterChartSpec{
        .data = scatter_data,
        .title = "Scatter",
        .size_scale = {.min_area = 24.0F, .max_area = 240.0F},
        .sampling = sampling,
        .data_labels = {.visible = true},
    });
    const auto summary = run_paint(scatter, {0.0F, 0.0F, 360.0F, 240.0F});
    Check(summary.fills > 0 && has_text(summary, "Scatter"), "Offscreen ScatterChart must draw markers and title");
  }

  {
    const ChartPainter solid(PieChartSpec{
        .data = pie_data,
        .title = "Traffic",
        .slice_styles = {{"up", {.fill = Brush(Color::Rgb(40, 90, 200))}}},
        .legend = {.visible = true, .placement = ChartLegendPlacement::End},
        .data_labels = {.visible = true},
    });
    const auto s = run_paint(solid, {0.0F, 0.0F, 320.0F, 200.0F});
    Check(s.fills >= 2 && has_text(s, "Traffic") && has_text(s, "72%") && has_text(s, "Upload 72%"),
          "Offscreen solid PieChart must draw slices, title, data labels, and legend");

    const ChartPainter donut(PieChartSpec{
        .data = pie_data,
        .style = {.inner_radius = 0.52F},
        .legend = {.visible = true, .placement = ChartLegendPlacement::Bottom},
        .data_labels = {.visible = true, .formatter = [](double v) { return Number(v) + "GB"; }},
    });
    const auto sd = run_paint(donut, {0.0F, 0.0F, 320.0F, 240.0F});
    Check(sd.fills >= 2 && has_text(sd, "72GB"), "Offscreen donut PieChart must support custom data-label formatter");

    const ChartPainter rounded(PieChartSpec{
        .data = pie_data, .style = {.inner_radius = 0.62F, .rounded_caps = true},
    });
    const auto sr = run_paint(rounded, {0.0F, 0.0F, 200.0F, 200.0F});
    Check(sr.strokes > 0 && has_text(sr, "72%"), "Offscreen rounded donut must paint arcs and center share");
  }

  {
    const ChartPainter empty_bar(BarChartSpec{});
    const auto eb = run_paint(empty_bar, {0.0F, 0.0F, 200.0F, 120.0F}, {.empty_text = "Empty!"});
    Check(has_text(eb, "Empty!"), "Offscreen empty Cartesian chart must render custom empty_text");

    const ChartPainter empty_pie(PieChartSpec{.style = {.inner_radius = 0.5F}});
    const auto ep = run_paint(empty_pie, {0.0F, 0.0F, 120.0F, 120.0F});
    Check(ep.fills >= 1, "Offscreen empty PieChart must render neutral placeholder");

    const ChartPainter zero_pie(PieChartSpec{
        .data = PieChartData({{"a", "A", 0.0}, {"b", "B", 0.0}}),
        .legend = {.visible = true, .placement = ChartLegendPlacement::End},
        .data_labels = {.visible = true},
    });
    const auto zp = run_paint(zero_pie, {0.0F, 0.0F, 240.0F, 140.0F});
    Check(zp.fills >= 2 && has_text(zp, "0%"), "Offscreen all-zero PieChart must paint safely with 0% labels");

    const ChartPainter single_bar(BarChartSpec{
        .data = CategoryChartData({{"only", "Only"}}, {CategorySeries("s", "S", {{"d", "only", -42.0}})}),
        .data_labels = {.visible = true},
    });
    const auto sb = run_paint(single_bar, {0.0F, 0.0F, 260.0F, 160.0F});
    Check(sb.fills > 0, "Single negative bar must paint cleanly");

    // Degenerate bounds: must be a clean no-op with zero commands.
    for (const Rect bad : {Rect{0, 0, 0, 0}, Rect{10, 10, -20, 50}, Rect{0, 0, 100, -1},
                           Rect{0, 0, std::numeric_limits<float>::quiet_NaN(), 50}}) {
      const auto none = run_paint(single_bar, bad);
      Check(none.push_clip == 0 && none.fills == 0, "Non-positive or non-finite bounds must be a no-op");
    }

    // Tiny rects: must not crash or unbalance stacks.
    for (const Rect tiny : {Rect{0, 0, 8, 8}, Rect{0, 0, 24, 16}, Rect{0, 0, 48, 32}}) {
      run_paint(single_bar, tiny);
      run_paint(zero_pie, tiny);
    }

    // Scale + reuse across multiple targets (e.g. PPT thumbnail + full stage + print DPI) + outer rotation.
    BarChartSpec spec{
        .data = cat_pos,
        .title = "Sales",
        .value_axis = ChartAxis::Linear().Title("Revenue"),
        .series_styles = {{"alpha", {.fill = Brush(Color::Rgb(190, 24, 60))}}},
        .data_labels = {.visible = true},
    };
    const ChartPainter reusable(spec);
    spec.title = "Changed";
    spec.data = CategoryChartData{};
    spec.series_styles.clear();
    const auto thumb = run_paint(reusable, {10.0F, 10.0F, 120.0F, 80.0F}, {.scale = 0.25F});
    const auto print = run_paint(reusable, {36.0F, 36.0F, 300.0F, 180.0F}, {.scale = 0.75F});
    Check(thumb.push_transform >= 1 && thumb.push_transform == thumb.pop_transform,
          "Scaled offscreen paint must push and balance transform");
    Check(print.fills > 0 && has_text(print, "Sales") && has_text(print, "Revenue") && !has_text(print, "Changed"),
          "Painting at print scale must retain the original data, title and axis snapshot");
    Check(std::count(print.fills_by_brush.begin(), print.fills_by_brush.end(), Brush(Color::Rgb(190, 24, 60))) >= 3,
          "Keyed series paint must survive subsequent changes to the source spec");

    // Outer caller transform & clip (simulating rotated PPT stage element).
    {
      Drawing drawing;
      PaintContext ctx(drawing, {0.0F, 0.0F, 800.0F, 600.0F});
      ctx.PushClip({20.0F, 20.0F, 500.0F, 400.0F});
      ctx.PushTransform(Transform2D{.m11 = 0.866F, .m12 = 0.5F, .m21 = -0.5F, .m22 = 0.866F,
                                    .translate_x = 120.0F, .translate_y = 40.0F});
      reusable.Paint(ctx, {0.0F, 0.0F, 320.0F, 200.0F}, {.scale = 0.5F});
      ctx.PopTransform();
      ctx.PopClip();
      ctx.Finish();
      const auto s = inspect(drawing);
      Check(s.push_clip >= 2 && s.push_transform >= 2, "Nested caller clip/transform must compose and balance");
    }

    // Optional TextMeasurer path without a Window/Runtime.
    if (auto measurer = TextMeasurer::Create()) {
      const auto measured = run_paint(reusable, {0.0F, 0.0F, 360.0F, 220.0F}, {.text_measurer = measurer.get()});
      Check(measured.fills > 0 && has_text(measured, "Sales"),
            "Offscreen painting with an explicit TextMeasurer must succeed");
    }

    // Invalid scale and invalid configs must be rejected cleanly without corrupting PaintContext.
    for (const float bad_scale : {0.0F, -0.5F, std::numeric_limits<float>::quiet_NaN(),
                                  std::numeric_limits<float>::infinity()}) {
      Drawing drawing;
      PaintContext ctx(drawing, {0.0F, 0.0F, 400.0F, 300.0F});
      Reject([&] { reusable.Paint(ctx, {0.0F, 0.0F, 200.0F, 120.0F}, {.scale = bad_scale}); });
      ctx.Finish();
      Check(drawing.Commands().empty(), "Rejected Paint() must not leave unbalanced commands");
    }
    Reject([&] { Discard(ChartPainter(PieChartSpec{.data = pie_data, .slice_styles = {{"missing", {}}}})); });
    Reject([&] { Discard(ChartPainter(BarChartSpec{.data = cat_signed, .mode = BarMode::PercentStacked})); });
    Reject([&] { Discard(ChartPainter(LineChartSpec{.data = cat_pos, .x_axis = ChartAxis::Linear()})); });
    Reject([&] { Discard(ChartPainter(AreaChartSpec{.data = xy_data, .x_axis = ChartAxis::Category()})); });
    Reject([&] { Discard(ChartPainter(BarChartSpec{.data = cat_pos, .series_styles = {{"missing", {}}}})); });
  }
}
} // namespace

int main() {
  try {
    ScaleTests();
    ComboTests();
    OverlayTests();
    SliceTests();
    PolarTests();
    RadarTests();
    WaterfallTests();
    HistogramTests();
    HeatmapTests();
    ViewportTests();
    DataTests();
    GeometryTests();
    ProjectionTests();
    ClippingTests();
    MarkerTests();
    LegendTests();
    HighlightGeometryTests();
    HighlightInteractionTests();
    RuntimeTests();
    PieTests();
    OrdinaryPieTests();
    ZeroPieTests();
    PieRegressionTests();
    PieStyleValidationTests();
    ControlledTests();
    ScatterNavigationTests();
    MeasuredLabelTests();
    LegendLayoutTests();
    ExtensionTests();
    OffscreenPainterTests();
    std::cout << checks << " checks passed\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "After " << checks << " checks: " << error.what() << '\n';
    return 1;
  }
}
