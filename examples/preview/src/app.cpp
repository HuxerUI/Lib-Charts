#include <huxerui/huxerui.h>
#include <huxerui/charts.h>

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

using namespace huxerui;

namespace {

XYChartData TrendData() {
  std::vector<XYDatum> first;
  std::vector<XYDatum> second;
  for (int i = 0; i < 2000; ++i) {
    const double x = i / 100.0;
    first.push_back({std::to_string(i), x, 5.0 + std::sin(x) * 2.0});
    second.push_back({std::to_string(i), x, 3.0 + std::cos(x * 0.7)});
  }
  return XYChartData({XYSeries("north", "North", std::move(first)), XYSeries("south", "South", std::move(second))});
}

CategoryChartData SalesData() {
  return CategoryChartData({{"jan", "January"}, {"feb", "February"}, {"mar", "March"}, {"apr", "April"}}, {
    CategorySeries("north", "North", {{"jan", "jan", 24}, {"feb", "feb", 36}, {"mar", "mar", 29}, {"apr", "apr", 45}}),
    CategorySeries("south", "South", {{"jan", "jan", 18}, {"feb", "feb", 21}, {"mar", "mar", 34}, {"apr", "apr", 27}}),
  });
}

ScatterChartData ScatterData() {
  std::vector<ScatterDatum> samples;
  for (int i = 0; i < 80; ++i) {
    samples.push_back({std::to_string(i), std::sin(i * 2.4) * 7 + i * 0.2,
                       std::cos(i * 1.8) * 5 + i * 0.1, static_cast<double>(i % 12)});
  }
  return ScatterChartData({ScatterSeries("observations", "Observations", std::move(samples))});
}

PieChartData TrafficMixData() {
  return PieChartData({
      {"upload", "Upload", 72.0},
      {"download", "Download", 28.0},
  });
}

ThemeSpec GalleryTheme() {
  auto theme = MaterialLightThemeSpec();
  theme.colors.primary = Color::Rgb(55, 103, 218);
  theme.colors.secondary = Color::Rgb(30, 147, 138);
  theme.colors.secondary_container = Color::Rgb(232, 239, 255);
  theme.colors.on_secondary_container = Color::Rgb(40, 76, 160);
  theme.colors.background = Color::Rgb(245, 247, 250);
  theme.colors.surface = Color::White();
  theme.colors.surface_container_low = Color::White();
  theme.colors.surface_container = Color::Rgb(245, 247, 250);
  theme.colors.surface_container_high = Color::Rgb(238, 242, 247);
  theme.colors.surface_container_highest = Color::Rgb(232, 237, 244);
  theme.colors.on_surface = Color::Rgb(29, 42, 62);
  theme.colors.on_surface_variant = Color::Rgb(101, 116, 137);
  theme.colors.outline = Color::Rgb(210, 219, 231);
  return theme;
}

ChartTheme GalleryCharts(const ThemeSpec& theme) {
  ChartTheme charts;
  charts.palette = {
      theme.colors.primary, Color::Rgb(101, 87, 208), Color::Rgb(246, 164, 62), Color::Rgb(80, 152, 224),
      Color::Rgb(81, 129, 215), Color::Rgb(225, 102, 106), theme.colors.secondary, Color::Rgb(45, 125, 196),
      Color::Rgb(60, 175, 194), Color::Rgb(202, 131, 58), Color::Rgb(13, 157, 145), Color::Rgb(176, 114, 209),
  };
  charts.common.axis = {
      .line = theme.colors.outline,
      .grid = theme.colors.surface_container_highest,
      .text = TextStyle{Font::System(12.0F), theme.colors.on_surface_variant},
  };
  charts.common.legend.spacing = 20.0F;
  charts.line.stroke_style = StrokeStyle{.width = 2.5F, .cap = StrokeCap::Round, .join = StrokeJoin::Round};
  charts.line.marker.shape = ChartMarkerShape::Circle;
  charts.bar = {.stroke = Brush(Color::Transparent()), .corner_radius = 5.0F};
  charts.scatter.marker = {
      .shape = ChartMarkerShape::Circle,
      .fill = Brush(Color::Rgb(30, 147, 138, 0.55F)),
      .stroke = Brush(Color::White()),
      .stroke_style = StrokeStyle{.width = 1.5F},
  };
  return charts;
}

[[huxerui::composable]] View Caption(StringVariant text) {
  return Text(text).Style({Font::System(12.0F), UseTheme().colors.on_surface_variant});
}

/// Stable example identifiers shared by the navigation list and the active page.
enum class Page { Trends, Sales, Combo, Waterfall, Scatter, Histogram, Heatmap, Pie, Radar, PolarArea };

/// A gallery destination with a matching navigation glyph and short interaction hint.
struct Example {
  /// Chart or linked chart pair to display.
  Page page;
  /// Title used by the navigation pane and compact selector.
  const char* name;
  /// Navigation group, shown above the first destination in each section.
  const char* group;
  /// What to explore in the current example.
  const char* hint;
};

constexpr Example examples[] = {
    {Page::Trends, "Line & area", "Trends & comparisons", "Zoom or pan the line chart to explore the same time range in both charts."},
    {Page::Sales, "Bar & line", "Trends & comparisons", "Toggle a region in either legend to update both views of monthly sales."},
    {Page::Combo, "Combo", "Trends & comparisons", "Compare revenue on the left axis with profit margin on the right."},
    {Page::Waterfall, "Waterfall", "Trends & comparisons", "Follow each change from the opening balance to the closing total."},
    {Page::Scatter, "Scatter", "Distributions", "Each bubble represents one observation. Larger bubbles have higher magnitudes."},
    {Page::Histogram, "Histogram", "Distributions", "Compare the frequency of 18 response times across seven intervals."},
    {Page::Heatmap, "Heatmap", "Distributions", "Compare incoming tickets across shifts and weekdays."},
    {Page::Pie, "Pie & donut", "Radial charts", "Switch between slice styles to compare upload and download traffic."},
    {Page::Radar, "Radar", "Radial charts", "Compare current and previous service scores across five dimensions."},
    {Page::PolarArea, "Polar area", "Radial charts", "Toggle channels in the legend to compare new customer counts."},
};

View GalleryIcon(Page page, Color color) {
  return Canvas([page, color](PaintContext& paint, Size) {
    const StrokeStyle stroke{.width = 1.7F, .cap = StrokeCap::Round, .join = StrokeJoin::Round};
    Path path;
    switch (page) {
      case Page::Trends:
        path.MoveTo({2, 15}).LineTo({7, 7}).LineTo({12, 11}).LineTo({18, 3});
        break;
      case Page::Sales:
      case Page::Combo:
      case Page::Histogram:
        for (int i = 0; i < 3; ++i) {
          const float h = i == 1 ? 13.0F : i == 0 ? 6.0F : 9.0F;
          paint.DrawRect({2.0F + i * 6, 18 - h, page == Page::Histogram ? 5.0F : 3.5F, h}, color, CornerRadii{1});
        }
        if (page == Page::Combo) path.MoveTo({2, 8}).LineTo({9, 2}).LineTo({17, 5});
        break;
      case Page::Waterfall:
        paint.DrawRect({1, 11, 4, 7}, color);
        paint.DrawRect({8, 5, 4, 6}, color);
        paint.DrawRect({15, 2, 4, 3}, color);
        path.MoveTo({5, 11}).LineTo({8, 11}).MoveTo({12, 5}).LineTo({15, 5});
        break;
      case Page::Scatter:
        paint.DrawCircle({4, 14}, 2, color);
        paint.DrawCircle({6, 6}, 1.5F, color);
        paint.DrawCircle({12, 10}, 3, color);
        paint.DrawCircle({17, 4}, 1.5F, color);
        return;
      case Page::Heatmap:
        for (int i = 0; i < 9; ++i) {
          auto shade = color;
          shade.alpha = 0.35F + (i * 3 % 5) * 0.16F;
          paint.DrawRect({2.0F + (i % 3) * 6, 2.0F + (i / 3) * 6, 4, 4}, shade, CornerRadii{1});
        }
        return;
      case Page::Pie:
        path = Path::RoundedRect({2, 2, 16, 16}, CornerRadii{8});
        path.MoveTo({10, 2}).LineTo({10, 10}).LineTo({18, 10});
        break;
      case Page::Radar:
        path.MoveTo({10, 1}).LineTo({19, 8}).LineTo({16, 18}).LineTo({4, 18}).LineTo({1, 8}).Close();
        path.MoveTo({10, 1}).LineTo({10, 10}).LineTo({4, 18}).MoveTo({10, 10}).LineTo({19, 8});
        break;
      case Page::PolarArea:
        path.MoveTo({10, 10}).LineTo({10, 1}).ArcTo({9, 9}, 0, ArcSize::Small, ArcDirection::Clockwise, {19, 10}).Close();
        path.MoveTo({7, 5}).ArcTo({6, 6}, 0, ArcSize::Large, ArcDirection::CounterClockwise, {13, 12})
            .LineTo({7, 12}).Close();
        break;
    }
    paint.StrokePath(std::move(path), color, stroke);
  }).With(Frame{.width = 20.0F, .height = 20.0F});
}

[[huxerui::composable]] View GalleryNavigation(State<std::size_t> page, bool compact) {
  const auto& c = UseTheme().colors;
  View brand = Row {
    Canvas([](PaintContext& paint, Size) {
      paint.DrawRect({7, 16, 4, 9}, Color::White(), CornerRadii{2});
      paint.DrawRect({14, 7, 4, 18}, Color::White(), CornerRadii{2});
      paint.DrawRect({21, 11, 4, 14}, Color::White(), CornerRadii{2});
    }).With(Frame{.width = 32.0F, .height = 32.0F}, Background(c.primary), CornerRadius(9.0F)),
    Text(compact ? "Charts" : "HuxerUI Charts").Style({Font::System(18).WithWeight(FontWeight::SemiBold), c.on_surface}),
  }.With(Spacing(10.0F), CrossAlign(CrossAxisAlignment::Center));
  if (compact) {
    return Row {
      brand,
      Spacer(),
      Select(examples, page, [](const Example& item) { return Text(item.name); })
          .OnChanged([page](std::size_t next) { page = next; })
          .With(Frame{.width = 172.0F}, Semantics{.label = "Chart example"}),
    }.With(Padding(EdgeInsets::Symmetric(16, 12)), CrossAlign(CrossAxisAlignment::Center), Background(c.surface));
  }
  Views items;
  for (std::size_t i = 0; i < std::size(examples); ++i) {
    const auto& example = examples[i];
    if (i == 0 || std::string_view(example.group) != examples[i - 1].group) {
      items.Add(Text(example.group).Style({Font::System(12).WithWeight(FontWeight::SemiBold), c.on_surface_variant})
          .With(Padding({20, 12, 8, 12})));
    }
    const bool active = i == page;
    const Color color = active ? c.primary : c.on_surface;
    items.Add(Row {
      GalleryIcon(example.page, active ? c.primary : c.on_surface_variant),
      Text(example.name).Style({Font::System(14).WithWeight(active ? FontWeight::SemiBold : FontWeight::Medium), color}),
    }.With(Padding(EdgeInsets::Symmetric(12, 0)), Spacing(12.0F), CrossAlign(CrossAxisAlignment::Center),
           Frame{.height = 44.0F}, CornerRadius(10.0F), Background(active ? c.secondary_container : Color::Transparent()),
           Indication{.hover = IndicationLayer{.fill = Color::Rgb(30, 64, 130, 0.05F)},
                      .press = IndicationLayer{.fill = Color::Rgb(30, 64, 130, 0.10F)}},
           PointerCursor(PointerCursorKind::Hand), Focusable(),
           Semantics{.role = SemanticRole::Button, .label = example.name, .selected = active,
                     .descendants = SemanticDescendantPolicy::Exclude})
        .OnClick([page, i] { page = i; })
        .Key(example.name));
  }
  return Column {
    std::move(brand).With(Padding({24, 20, 12, 24})),
    ScrollView(Column {std::move(items)}.With(Spacing(3.0F), Padding({0, 12, 16, 12}),
                                              CrossAlign(CrossAxisAlignment::Stretch))).With(Grow(), ScrollBar()),
  }.With(Frame{.width = 222.0F}, CrossAlign(CrossAxisAlignment::Stretch), Background(c.surface));
}

[[huxerui::composable]] View ChartCard(StringVariant title, View chart, std::optional<View> controls = {}, View footnote = {}) {
  const auto& theme = UseTheme();
  const bool compact = UseViewportClass() == ViewportClass::Compact;
  return Column {
    Text(title, TextRole::Title).Style({Font::System(19).WithWeight(FontWeight::SemiBold), theme.colors.on_surface}),
    controls ? Row {View(*controls).With(Frame{.max_width = 420.0F})} : View{},
    std::move(chart),
    std::move(footnote),
  }.With(Padding(compact ? 16.0F : 24.0F), Spacing(18.0F), CrossAlign(CrossAxisAlignment::Stretch),
         Background(theme.colors.surface), Border{.color = theme.colors.surface_container_highest}, CornerRadius(16.0F));
}

View ChartPair(bool expanded, State<std::size_t> tab, const char* first, const char* second, View a, View b) {
  if (expanded) {
    return Row {
      std::move(a).With(Grow()),
      std::move(b).With(Grow()),
    }.With(Spacing(20.0F), CrossAlign(CrossAxisAlignment::Stretch));
  }
  return Column {
    Tabs({first, second}, tab).OnChanged([tab](std::size_t next) { tab = next; }),
    tab == 0 ? std::move(a) : std::move(b),
  }.With(Spacing(14.0F), CrossAlign(CrossAxisAlignment::Stretch));
}

std::optional<ChartDatumIdentity> SelectedIdentity(const std::optional<ChartDatumInfo>& selection) {
  return selection ? std::optional(selection->identity) : std::nullopt;
}

View SelectionNote(const std::optional<ChartDatumInfo>& selection) {
  std::ostringstream text;
  text << std::fixed << std::setprecision(2);
  if (selection) {
    text << selection->identity.series_key << "  /  ";
    if (const auto* xy = std::get_if<ChartXYValue>(&selection->value)) {
      text << "x " << xy->x << "  ·  y " << xy->y;
    } else if (const auto* category = std::get_if<ChartCategoryValue>(&selection->value)) {
      text << category->category_key << "  ·  " << category->value;
    } else if (const auto* scatter = std::get_if<ChartScatterValue>(&selection->value)) {
      text << "x " << scatter->x << "  ·  y " << scatter->y;
      if (scatter->magnitude) text << "  ·  size " << std::setprecision(0) << *scatter->magnitude;
    }
  } else {
    text << "Select a point or bar to see its value.";
  }
  return Caption(text.str());
}

[[huxerui::composable]] View Gallery() {
  static const auto initial_trend = TrendData();
  static const auto initial_sales = SalesData();
  static const auto initial_scatter = ScatterData();
  static const auto initial_traffic_mix = TrafficMixData();
  const auto trend = UseState(initial_trend);
  const auto viewport = UseState(ChartViewport{});
  const auto sales = UseState(initial_sales);
  const auto scatter = UseState(initial_scatter);
  const auto interpolation = UseState(std::size_t{0});
  const auto bar_mode = UseState(std::size_t{0});
  const auto area_mode = UseState(std::size_t{1});
  const auto horizontal = UseState(false);
  // Keep input and selection above the page switch so they survive navigation and resizing.
  const auto line_selection = UseState(std::optional<ChartDatumInfo>{});
  const auto area_selection = UseState(std::optional<ChartDatumInfo>{});
  const auto bar_selection = UseState(std::optional<ChartDatumInfo>{});
  const auto category_selection = UseState(std::optional<ChartDatumInfo>{});
  const auto scatter_selection = UseState(std::optional<ChartDatumInfo>{});
  static const CategoryChartData revenue({{"q1", "Q1"}, {"q2", "Q2"}, {"q3", "Q3"}, {"q4", "Q4"}}, {
    CategorySeries("sales", "Revenue", {{"a", "q1", 120}, {"b", "q2", 145}, {"c", "q3", 132}, {"d", "q4", 185}}),
    CategorySeries("profit", "Margin", {{"a", "q1", 19}, {"b", "q2", 24}, {"c", "q3", 21}, {"d", "q4", 31}}),
  });
  static const WaterfallChartData balance({
    {"start", "Start", WaterfallStepKind::Change, 84},
    {"sales", "Sales", WaterfallStepKind::Change, 55},
    {"cost", "Costs", WaterfallStepKind::Change, -23},
    {"tax", "Tax", WaterfallStepKind::Change, -12},
    {"end", "End", WaterfallStepKind::Total},
  });
  static const auto distribution = [] {
    constexpr double times[] = {5, 8, 8, 9, 12, 13, 13, 14, 16, 17, 17, 18, 21, 21, 24, 26, 33, 38};
    return HistogramChartData::FromSamples(times, 7);
  }();
  static const HeatmapChartData volume(
      {{"am", "Morning"}, {"pm", "Afternoon"}, {"eve", "Evening"}},
      {{"mon", "Mon"}, {"tue", "Tue"}, {"wed", "Wed"}, {"thu", "Thu"}, {"fri", "Fri"}},
      {{"am", "mon", 34}, {"am", "tue", 10}, {"am", "wed", 7}, {"am", "thu", 18}, {"am", "fri", 23},
       {"pm", "mon", 15}, {"pm", "tue", 28}, {"pm", "wed", 42}, {"pm", "thu", 24}, {"pm", "fri", 30},
       {"eve", "mon", 12}, {"eve", "tue", 20}, {"eve", "wed", 10}, {"eve", "thu", 5}, {"eve", "fri", 0}});
  static const CategoryChartData quality(
      {{"a", "Speed"}, {"b", "Cost"}, {"c", "Support"}, {"d", "Quality"}, {"e", "Reach"}},
      {CategorySeries("current", "Current", {{"a", "a", 89}, {"b", "b", 46}, {"c", "c", 92}, {"d", "d", 77}, {"e", "e", 60}}),
       CategorySeries("previous", "Previous", {{"a", "a", 63}, {"b", "b", 79}, {"c", "c", 49}, {"d", "d", 69}, {"e", "e", 80}})});
  static const PieChartData channels({
    {"web", "Website", 80}, {"store", "Retail", 56}, {"ads", "Search", 33}, {"social", "Social", 45},
    {"app", "Mobile", 69}, {"email", "Email", 26},
  });
  const auto slices = UseState(channels);
  const auto selection = UseState(std::optional<ChartDatumIdentity>{});
  const auto page = UseState(std::size_t{0});
  const auto trend_tab = UseState(std::size_t{0});
  const auto sales_tab = UseState(std::size_t{0});
  const auto pie_style = UseState(std::size_t{2});
  const auto histogram_mode = UseState(std::size_t{0});
  const auto radar_grid = UseState(std::size_t{0});
  const auto polar_scale = UseState(std::size_t{0});
  const auto connectors = UseState(true);
  const bool expanded = UseViewportClass() == ViewportClass::Expanded;
  const bool compact = UseViewportClass() == ViewportClass::Compact;
  const auto& theme = UseTheme();
  const auto& example = examples[page];
  // Paired pages reserve room for controls and a selection summary, plus tabs below the wide breakpoint.
  const bool paired = example.page == Page::Trends || example.page == Page::Sales;
  const float paired_height = expanded ? 370.0F : compact ? 466.0F : 448.0F;
  const float reserved = paired ? paired_height : compact ? 364.0F : 348.0F;
  const float height = std::clamp(UseWindow().ClientSize().height - reserved, 220.0F, paired ? 500.0F : 580.0F);
  const auto change = [](State<std::size_t> state) {
    return [state](std::size_t next) { state = next; };
  };
  View content;
  switch (example.page) {
    case Page::Trends: {
      constexpr ChartInterpolation interpolations[] = {
          ChartInterpolation::Linear, ChartInterpolation::Monotone,
          ChartInterpolation::StepBefore, ChartInterpolation::StepAfter,
      };
      constexpr AreaMode modes[] = {AreaMode::Unstacked, AreaMode::Stacked, AreaMode::PercentStacked};
      auto visibility = [trend](const ChartSeriesVisibilityRequest& request) {
        trend = trend->WithSeriesVisible(request.series_key, request.visible);
      };
      View interpolation_picker = Select(interpolations, interpolation, [](ChartInterpolation mode) {
        switch (mode) {
          case ChartInterpolation::Monotone: return Text("Monotone");
          case ChartInterpolation::StepBefore: return Text("Step before");
          case ChartInterpolation::StepAfter: return Text("Step after");
          default: return Text("Linear");
        }
      }).OnChanged(change(interpolation)).With(Semantics{.label = "Line interpolation"});
      View line = ChartCard("Regional trends",
        LineChart(trend)
            .Viewport(viewport)
            .Navigation({.zoom = ChartNavigationAxes::X, .pan = ChartNavigationAxes::X})
            .Crosshair({.visible = true, .mode = ChartCrosshairMode::X})
            .Tooltip({.shared = true})
            .Overlay(ChartTrendline{.series_key = "north"})
            .Overlay(ChartReferenceLine{.value = 7.5, .label = compact ? "" : "Target"})
            .Interpolation(interpolations[interpolation])
            .XAxis(ChartAxis::Linear().Title("Time").Nice().TickCount(5).Grid(false))
            .YAxis(ChartAxis::Linear().Title("Value").Domain({0, 8}).Ticks({{0}, {2}, {4}, {6}, {8}}))
            .Accessibility({.summary = "Numeric line chart with 4,000 samples"})
            .Selection(SelectedIdentity(line_selection))
            .On<ChartEvents::SelectionRequested>([line_selection](const ChartDatumInfo& info) { line_selection = info; })
            .On<ChartEvents::SeriesVisibilityRequested>(visibility)
            .On<ChartEvents::ViewportRequested>([viewport](const ChartViewport& next) { viewport = next; })
            .With(Frame{.height = height}),
        Row {
          std::move(interpolation_picker).With(Frame{.width = compact ? 132.0F : 148.0F}),
          Spacer(),
          Button("Reset zoom").OnClick([viewport] { viewport = ChartViewport{}; })
              .With(Enabled(viewport != ChartViewport{})),
        }.With(CrossAlign(CrossAxisAlignment::Center)),
        SelectionNote(line_selection));
      View area = ChartCard("Regional composition",
        AreaChart(trend)
            .Viewport(viewport)
            .Mode(modes[area_mode])
            .XAxis(ChartAxis::Linear().Title("Time").Nice().TickCount(5).Grid(false))
            .YAxis(ChartAxis::Linear().Title(area_mode == 2 ? "Share" : "Value").IncludeZero().Nice().TickCount(5))
            .SeriesStyle("north", {.fill = Brush(Color::Rgb(55, 103, 218, 0.16F))})
            .SeriesStyle("south", {.fill = Brush(Color::Rgb(30, 147, 138, 0.22F))})
            .Animation({.enabled = true})
            .Accessibility({.summary = "Area chart sharing the numeric line data"})
            .Selection(SelectedIdentity(area_selection))
            .On<ChartEvents::SelectionRequested>([area_selection](const ChartDatumInfo& info) { area_selection = info; })
            .On<ChartEvents::SeriesVisibilityRequested>(visibility)
            .With(Frame{.height = height}),
        SegmentedButton({"Overlay", "Stacked", "100%"}, area_mode).OnChanged(change(area_mode))
            .With(Frame{.height = 48.0F}, Semantics{.label = "Area mode"}),
        SelectionNote(area_selection));
      content = ChartPair(expanded, trend_tab, "Line", "Area", line, area);
      break;
    }
    case Page::Sales: {
      constexpr BarMode modes[] = {BarMode::Grouped, BarMode::Stacked, BarMode::PercentStacked};
      auto visibility = [sales](const ChartSeriesVisibilityRequest& request) {
        sales = sales->WithSeriesVisible(request.series_key, request.visible);
      };
      View bars = ChartCard("Monthly sales",
        BarChart(sales)
            .Mode(modes[bar_mode])
            .Orientation(horizontal ? ChartOrientation::Horizontal : ChartOrientation::Vertical)
            .CategoryAxis(ChartAxis::Category().Grid(false))
            .ValueAxis(ChartAxis::Linear().Title(bar_mode == 2 ? "Share" : "Sales").IncludeZero().Nice())
            .Animation({.enabled = true})
            .Accessibility({.summary = "Monthly sales bar chart"})
            .Selection(SelectedIdentity(bar_selection))
            .On<ChartEvents::SelectionRequested>([bar_selection](const ChartDatumInfo& info) { bar_selection = info; })
            .On<ChartEvents::SeriesVisibilityRequested>(visibility)
            .With(Frame{.height = height}),
        Row {
          Select(modes, bar_mode, [](BarMode mode) {
            return Text(mode == BarMode::Grouped ? "Grouped" : mode == BarMode::Stacked ? "Stacked" : "100%");
          }).OnChanged(change(bar_mode)).With(Frame{.width = compact ? 132.0F : 148.0F}, Semantics{.label = "Bar mode"}),
          Spacer(),
          Switch("Horizontal", horizontal).OnChanged([horizontal](bool value) { horizontal = value; }),
        }.With(CrossAlign(CrossAxisAlignment::Center)),
        SelectionNote(bar_selection));
      View categories = ChartCard("Sales by region",
        LineChart(sales)
            .XAxis(ChartAxis::Category().Grid(false))
            .YAxis(ChartAxis::Linear().Title("Sales").IncludeZero().Nice())
            .Style({.marker = {.visible = true, .area = 48.0F, .fill = Brush(Color::White()),
                               .stroke_style = StrokeStyle{.width = 2.0F}}})
            .Accessibility({.summary = "Monthly sales category line chart"})
            .Selection(SelectedIdentity(category_selection))
            .On<ChartEvents::SelectionRequested>([category_selection](const ChartDatumInfo& info) { category_selection = info; })
            .On<ChartEvents::SeriesVisibilityRequested>(visibility)
            .With(Frame{.height = height}),
        Caption("Each marker shows one month of sales.").With(Frame{.height = 48.0F}),
        SelectionNote(category_selection));
      content = ChartPair(expanded, sales_tab, "Bar", "Line", bars, categories);
      break;
    }
    case Page::Combo:
      content = ChartCard("Quarterly results",
        ComboChart(revenue)
            .Series("sales", BarSeriesOptions{.style = {.fill = theme.colors.primary}})
            .Series("profit", LineSeriesOptions{.axis = ChartAxisBinding::Secondary,
                .style = {.stroke = Color::Rgb(226, 136, 37), .marker = {.visible = true, .area = 64.0F}}})
            .XAxis(ChartAxis::Category().Grid(false))
            .YAxis(ChartAxis::Linear().Title("Revenue ($k)").Nice())
            .SecondaryYAxis(ChartAxis::Linear().Domain({0, 40}).Grid(false).Title("Margin")
                .Formatter([](double value) { return std::to_string(static_cast<int>(std::round(value))) + "%"; }))
            .Legend({.interactive = false})
            .Tooltip({.shared = true})
            .Crosshair({.visible = true, .mode = ChartCrosshairMode::X})
            .With(Frame{.height = height}));
      break;
    case Page::Waterfall:
      content = ChartCard("Net change",
        WaterfallChart(balance)
            .CategoryAxis(ChartAxis::Category().Grid(false))
            .ValueAxis(ChartAxis::Linear().Nice())
            .Connectors(connectors)
            .DataLabels({.visible = true})
            .With(Frame{.height = height}),
        Switch("Balance connectors", connectors).OnChanged([connectors](bool value) { connectors = value; }));
      break;
    case Page::Scatter:
      content = ChartCard("Observation size",
        ScatterChart(scatter)
            .XAxis(ChartAxis::Linear().Title("X").TickCount(5))
            .YAxis(ChartAxis::Linear().Title("Y").TickCount(5))
            .SizeScale({.min_area = 28.0F, .max_area = 280.0F})
            .Accessibility({.summary = "Bubble scatter chart with 80 observations"})
            .Selection(SelectedIdentity(scatter_selection))
            .On<ChartEvents::SelectionRequested>([scatter_selection](const ChartDatumInfo& info) { scatter_selection = info; })
            .On<ChartEvents::SeriesVisibilityRequested>([scatter](const ChartSeriesVisibilityRequest& request) {
              scatter = scatter->WithSeriesVisible(request.series_key, request.visible);
            })
            .With(Frame{.height = height}), {}, SelectionNote(scatter_selection));
      break;
    case Page::Histogram: {
      constexpr HistogramMode modes[] = {HistogramMode::Count, HistogramMode::Probability, HistogramMode::Density};
      content = ChartCard("Response time",
        HistogramChart(distribution)
            .Mode(modes[histogram_mode])
            .XAxis(ChartAxis::Linear().Title("Milliseconds").Grid(false))
            .YAxis(ChartAxis::Linear().Nice().Formatter([mode = modes[histogram_mode]](double value) {
              std::ostringstream text;
              if (mode == HistogramMode::Probability) text << std::round(value * 100) << '%';
              else text << std::setprecision(2) << value;
              return text.str();
            }))
            .Style({.fill = theme.colors.primary, .stroke = Color::White(), .stroke_style = StrokeStyle{.width = 1.0F},
                    .corner_radius = 0.0F})
            .DataLabels({.visible = true})
            .With(Frame{.height = height}),
        SegmentedButton({"Count", "Probability", "Density"}, histogram_mode).OnChanged(change(histogram_mode))
            .With(Semantics{.label = "Histogram mode"}));
      break;
    }
    case Page::Heatmap:
      content = ChartCard("Support volume",
        HeatmapChart(volume)
            .RowAxis(ChartAxis::Category().Grid(false))
            .ColumnAxis(ChartAxis::Category().Grid(false))
            .Style({.spacing = 5.0F, .corner_radius = 6.0F})
            .DataLabels({.visible = true})
            .With(Frame{.height = height}));
      break;
    case Page::Pie:
      content = ChartCard("Traffic mix",
        PieChart(initial_traffic_mix)
            .Style({.inner_radius = pie_style == 0 ? 0.0F : 0.62F, .rounded_caps = pie_style == 2})
            .SliceStyle("upload", {.fill = Brush(theme.colors.primary)})
            .SliceStyle("download", {.fill = Brush(theme.colors.secondary)})
            .Legend({.interactive = false})
            .Tooltip({.enabled = true})
            .DataLabels({.visible = pie_style != 2})
            .With(Frame{.height = height}),
        SegmentedButton({"Pie", "Donut", "Rounded"}, pie_style).OnChanged(change(pie_style))
            .With(Semantics{.label = "Pie style"}));
      break;
    case Page::Radar:
      content = ChartCard("Service scores",
        RadarChart(quality)
            .RadiusAxis(ChartAxis::Linear().Domain({0, 100}).TickCount(5))
            .GridShape(radar_grid == 0 ? RadarGridShape::Polygon : RadarGridShape::Circle)
            .Legend({.interactive = false})
            .With(Frame{.height = height}),
        SegmentedButton({"Polygon", "Circle"}, radar_grid).OnChanged(change(radar_grid))
            .With(Semantics{.label = "Radar grid"}));
      break;
    case Page::PolarArea:
      content = ChartCard("New customers",
        PolarAreaChart(slices)
            .RadiusAxis(ChartAxis::Linear().Domain({0, 100}).Labels(false))
            .Scale(polar_scale == 0 ? PolarAreaScale::Area : PolarAreaScale::Radius)
            .Legend({.value = ChartLegendValue::None})
            .Tooltip({.enabled = true})
            .DataLabels({.visible = true, .position = ChartLabelPosition::Outside, .leader_lines = true})
            .Selection(selection)
            .On<ChartEvents::SelectionRequested>([selection](const ChartDatumInfo& info) { selection = info.identity; })
            .On<ChartEvents::SliceVisibilityRequested>([slices](const ChartSliceVisibilityRequest& request) {
              slices = slices->WithSliceVisible(request.slice_key, request.visible);
            })
            .With(Frame{.height = height}),
        SegmentedButton({"Area", "Radius"}, polar_scale).OnChanged(change(polar_scale))
            .With(Semantics{.label = "Polar scale"}));
      break;
  }

  View navigation = GalleryNavigation(page, compact);
  View body = ScrollView(Column {
    Column {
      compact ? View{} : Text(example.group).Style({Font::System(13).WithWeight(FontWeight::SemiBold), theme.colors.primary}),
      Text(example.name, TextRole::Title).Style({Font::System(compact ? 26.0F : 32.0F).WithWeight(FontWeight::SemiBold),
                                                theme.colors.on_surface}),
      Text(example.hint).Style({Font::System(14), theme.colors.on_surface_variant}),
    }.With(Spacing(6.0F), CrossAlign(CrossAxisAlignment::Stretch)),
    std::move(content),
  }.With(Padding(compact ? 16.0F : 32.0F), Spacing(compact ? 16.0F : 24.0F), CrossAlign(CrossAxisAlignment::Stretch)))
      .With(Grow(), ScrollBar()).Key(example.name);
  if (compact) return Column {navigation, body}.With(CrossAlign(CrossAxisAlignment::Stretch), Background(theme.colors.background));
  return Row {navigation, body}.With(CrossAlign(CrossAxisAlignment::Stretch), Background(theme.colors.background));
}

} // namespace

View App() {
  static const auto theme = GalleryTheme();
  static const auto charts = GalleryCharts(theme);
  return MaterialTheme(theme, ProvideEnvironment(charts, Gallery()));
}

const Application application{
    App,
    {
        .window = {
            .title = "Charts Preview",
            .initial_size = {1360.0F, 900.0F},
            .minimum_size = Size{360.0F, 520.0F},
        },
        .viewport_breakpoints = {.medium_width = 768.0F, .expanded_width = 1140.0F},
        .show_debug_overlay = false,
    }
};
