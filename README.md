# HuxerUI Charts

Charts for HuxerUI applications, with tooltips, interactive legends, selection, keyboard navigation and accessibility support. Customize axes, colors and styles to match your app, with support for localized labels and animated data updates.

## Supported charts

| Component | Features |
| --- | --- |
| `LineChart` | Straight, smooth and step lines, with optional point markers |
| `AreaChart` | Filled areas, stacked areas and percentage stacks |
| `BarChart` | Vertical or horizontal bars, grouped or stacked |
| `ScatterChart` | Scatter plots and bubble charts |
| `ComboChart` | Columns, lines and areas on shared categories with independent left and right value scales |
| `WaterfallChart` | Signed changes, stage subtotals, running totals and connectors |
| `HistogramChart` | Automatic or custom bins, weighted intervals, probability and density |
| `HeatmapChart` | Sparse row and column data, color stops, cell labels and a continuous legend |
| `PieChart` | Solid pies, donuts and rounded donuts with animated hover feedback |
| `PolarAreaChart` | Equal angles with area- or radius-proportional sectors |
| `RadarChart` | Multiple series on shared spokes with circular or polygonal grids |

## Installation

Use an installed HuxerUI SDK and a C++20-capable compiler. In a HuxerUI CLI-created app, add this after your application target in `CMakeLists.txt`:

```cmake
huxerui_use_library(my_app
    TARGET HuxerUI::Charts
    PATH "${CMAKE_CURRENT_SOURCE_DIR}/libraries/Lib-Charts"
)
```

Replace `my_app` with the target in your `huxerui_add_app(...)` call and point `PATH`
at this checkout. For a published revision, replace `PATH` with
`URL "https://github.com/HuxerUI/Lib-Charts.git"` and `COMMIT "<full commit SHA>"`.
Use a revision containing the features you need. The C++ module entry point is
`import huxerui.charts;` for projects configured to use modules.

## Quick start

Add this component to a `.cpp` file in your app's `src` directory:

```cpp
#include <huxerui/huxerui.h>
#include <huxerui/charts.h>

using namespace huxerui;

View SalesChart() {
  static const CategoryChartData data({
    {"jan", "January"},
    {"feb", "February"},
    {"mar", "March"},
  }, {
    CategorySeries("sales", "Sales", {
      {"jan", "jan", 24},
      {"feb", "feb", 36},
      {"mar", "mar", 29},
    }),
  });

  return BarChart(data)
      .Title("Monthly sales")
      .Legend({.visible = false})
      .With(Frame{.height = 280.0F});
}
```

Call `SalesChart()` from your app's UI inside a Flat or Material theme. Set the height with `Frame` and let the parent layout provide the width.

For a rounded donut, supply nonnegative values with stable keys:

```cpp
View TrafficMix() {
  static const PieChartData data({
    {"upload", "Upload", 72.0},
    {"download", "Download", 28.0},
  });
  return PieChart(data)
      .Title("Traffic mix")
      .Style({.inner_radius = 0.62F, .rounded_caps = true})
      .SliceStyle("upload", {.fill = Brush(Color::Rgb(230, 184, 102))})
      .SliceStyle("download", {.fill = Brush(Color::Rgb(72, 118, 232))})
      .With(Frame{.width = 200.0F, .height = 240.0F});
}
```

`PieChart` renders a solid pie by default. Set `inner_radius` for a donut, and
`rounded_caps` for rounded ends, a center percentage and a 180 ms hover transition
that honors reduced motion. Use `SliceStyle` to override the paint for a single slice.
Enable `.Legend({.visible = true, .interactive = false})` for a static legend. For
controlled visibility, handle `ChartEvents::SliceVisibilityRequested` and supply the
snapshot returned by `WithSliceVisible(request.slice_key, request.visible)`. Enable
`.Tooltip({.enabled = true})` for hover and keyboard details. Use
`.DataLabels({.visible = true, .position = ChartLabelPosition::Outside, .leader_lines = true})`
to move percentages outside the slices. Polar area labels default to raw values.

An empty snapshot keeps a neutral shape with the configured hole. All-zero values
use equal placeholder slices while their displayed and accessible percentages remain
zero. With a positive total, zero-valued entries occupy no space. Invalid keys,
negative or nonfinite values, and invalid styles are rejected.

## Mixed series and axes

Use stable series keys to assign a shape and value axis. Unspecified series use
lines on the primary axis. Columns and areas stack separately on each value axis.

```cpp
ComboChartSpec QuarterlyResults() {
  return {
    .data = CategoryChartData({{"q1", "Q1"}, {"q2", "Q2"}}, {
      CategorySeries("revenue", "Revenue", {{"a", "q1", 120}, {"b", "q2", 145}}),
      CategorySeries("margin", "Margin", {{"a", "q1", 19}, {"b", "q2", 24}}),
    }),
    .y_axis = ChartAxis::Linear().Title("Revenue ($k)").Nice(),
    .secondary_y_axis = ChartAxis::Linear().Domain({0, 40}).Grid(false).Title("Margin (%)"),
    .series = {
      {"revenue", BarSeriesOptions{}},
      {"margin", LineSeriesOptions{.axis = ChartAxisBinding::Secondary}},
    },
    .legend = {.interactive = false},
    .overlays = {ChartReferenceLine{.axis = ChartReferenceAxis::SecondaryY, .value = 20, .label = "Target"}},
  };
}
```

- `ChartAxis::Time()` takes Unix milliseconds and generates UTC labels. Custom formatters receive data values.
- `ChartAxis::Logarithmic(base)` requires a base greater than one and positive values, ticks and bounds. A log value axis requires a positive baseline for areas and cannot represent zero-based bars or stacks.
- `.Nice()` rounds automatic linear or logarithmic bounds. Explicit domains stay exact. Use `.Reversed()` to reverse display order and `.LabelRotation(-45)` to rotate Cartesian labels.
- `ChartTrendline` fits original samples and `ChartMovingAverage` restarts at gaps. Both take a series key. Reference lines and bands use numeric or time coordinates. Overlays leave the domain unchanged. Waterfalls and histograms accept only reference overlays.

## Controlled interaction

Configure gestures on the View and keep the accepted range in application state.
A viewport contains fractions of the full projected axes in `[0, 1]`, before display
reversal. Its y interval applies to both value axes. Share one viewport across
charts with matching domains to link them.

```cpp
[[huxerui::composable]] View ExploreResults() {
  const auto range = UseState(ChartViewport{});
  return ComboChart(QuarterlyResults())
      .Viewport(range)
      .Navigation({.zoom = ChartNavigationAxes::X, .pan = ChartNavigationAxes::X})
      .Tooltip({.shared = true})
      .Crosshair({.visible = true, .mode = ChartCrosshairMode::X})
      .On<ChartEvents::ViewportRequested>([range](const ChartViewport& next) { range = next; })
      .With(Frame{.height = 300.0F});
}
```

A shared tooltip lists visible observations at the same category or exact x.
Selection and visibility requests follow the same controlled pattern. Use
`ChartDatumInfo::identity` to track a selection across updates. Sectors, waterfall
steps and bins have an empty series key. Heatmap identity uses row and column keys.
Exhaustive visitors of `ChartDatumValue` also need cases for `ChartSliceValue`,
`ChartWaterfallValue`, `ChartHistogramValue` and `ChartHeatmapValue`.

## Choosing a data snapshot

- `RadarChart` uses `CategoryChartData`. A missing dimension breaks the outline and leaves the polygon unfilled.
- `PolarAreaChart` shares `PieChartData`. The default square-root radius makes sector area proportional to the normalized value. Choose `PolarAreaScale::Radius` for linear radii.
- `WaterfallChartData` takes signed `Change` steps. Supply zero for computed steps. `Subtotal` measures the change since the previous subtotal or total. `Total` displays the current balance from zero.
- `HistogramChartData::FromSamples` accepts observations alone, a bin count or explicit edges. The last bin includes its upper edge. Supply ordered `HistogramBin` values directly for weighted data. Event payloads retain the original weights in all display modes.
- `HeatmapChartData` takes row categories, column categories and populated cells. Omitted pairs remain missing and cannot be selected. A zero is a real observation. Use `ChartColorScale` to share bounds and stops across charts.

## Offscreen rendering

Each chart has a corresponding specification, such as `ComboChartSpec` or
`BarChartSpec`. Use it to share data, styling, overlays and the visible range
between a View and a `ChartPainter`. Line and area charts infer the horizontal
axis from the data when `x_axis` is unset.

```cpp
BarChartSpec SalesSpec(const CategoryChartData& data) {
  return {
    .data = data,
    .title = "Monthly sales",
    .legend = {.visible = false},
    .data_labels = {.visible = true},
  };
}

View SalesPreview(const BarChartSpec& spec) {
  return BarChart(spec).Title("Sales preview").With(Frame{.height = 280.0F});
}

void PaintSales(PaintContext& paint, Rect bounds, const BarChartSpec& spec, float zoom) {
  const ChartPainter painter(spec);
  painter.Paint(paint, bounds, {.scale = zoom});
}
```

Pass the same result of `SalesSpec(data)` to both functions. The View overrides its own
title. The painter captures the original specification by value and can be reused for
different bounds, themes and scales. Configure selection, tooltips, animation and
accessibility on the View.

For offscreen drawing, pass literal text or resolve resource keys with
`resources.GetString(key)` before constructing the painter. Views can resolve keys
during composition. To measure text with a platform font backend, pass a borrowed
`TextMeasurer` through `ChartPaintOptions::text_measurer`. Omitting it uses estimated metrics.

## Examples and documentation

The [example gallery](examples/preview/src/app.cpp) groups the charts by purpose.
Choose an example in the sidebar or the compact selector. Linked charts appear
side by side on wide screens and in tabs in smaller windows. Zoom, selection and
legend choices are preserved across pages.

From the library root, run `huxerui build windows -e preview --config debug` or
`huxerui build android -e preview --config debug`. See the
[public header](include/huxerui/charts.h) for data requirements, defaults and
event contracts.

## License

[MIT](LICENSE).
