#pragma once

/// @file
/// @brief Chart data, specifications, interactive Views and offscreen painting.
///
/// Link the HuxerUI::Charts target through huxerui_use_library(). No root installation hook is required.
/// Chart data is immutable and shared; selection and series visibility remain application-controlled.
/// Configure chart-specific fluent methods before View::On(), View::With() or View::Key(), which return View.
/// All geometry and style lengths use device-independent pixels (DIPs), except explicitly documented areas.
/// Resource-backed text accepts generated resource identifiers through StringVariant. Include the resource
/// compiler's generated header at the use site instead of constructing StringResource identifiers manually.
/// Examples assume <huxerui/huxerui.h>, <huxerui/charts.h> and using namespace huxerui. Place examples using
/// UseState() inside a composable function defined in a codegen-enabled implementation file.

#include <huxerui/animation.h>
#include <huxerui/paint.h>
#include <huxerui/theme.h>
#include <huxerui/view.h>

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <type_traits>
#include <variant>
#include <vector>

namespace huxerui {

/// Selects how successive nonmissing samples form a line or an area's upper boundary.
/// Missing ordinates and absent categories split contours regardless of interpolation.
enum class ChartInterpolation {
  /// Connects successive samples with straight segments; the default interpolation.
  Linear,
  /// Produces a shape-preserving smooth curve; unavailable for stacked areas.
  Monotone,
  /// Changes to the next ordinate at the previous sample's x, then advances horizontally.
  StepBefore,
  /// Holds the previous ordinate until the next sample's x, then changes vertically.
  StepAfter
};

/// Selects the baseline and accumulation policy for an AreaChart.
enum class AreaMode {
  /// Fills each series independently to the configured baseline; the default mode.
  Unstacked,
  /// Accumulates visible positive and negative values separately from zero.
  Stacked,
  /// Normalizes nonnegative visible values at each x to a total of one; zero totals form gaps.
  PercentStacked
};

/// Selects the arrangement of visible series within each BarChart category.
enum class BarMode {
  /// Places series side by side; a missing datum leaves its series slot empty. This is the default mode.
  Grouped,
  /// Accumulates positive and negative segments separately; missing segments are omitted.
  Stacked,
  /// Normalizes nonnegative visible segments to a total of one; zero totals produce no segments.
  PercentStacked
};

/// Selects the value direction of a BarChart without changing its category/value axis APIs.
enum class ChartOrientation {
  /// Draws columns along a vertical value axis with categories ordered left to right; the default.
  Vertical,
  /// Draws bars along a horizontal value axis with categories ordered top to bottom.
  Horizontal
};

/// Selects a data marker's filled shape. Marker visibility is configured separately.
enum class ChartMarkerShape {
  /// A circle.
  Circle,
  /// An axis-aligned square.
  Square,
  /// A square rotated by 45 degrees.
  Diamond,
  /// An upward-pointing equilateral triangle.
  Triangle,
  /// A filled plus-shaped cross with equal-width arms.
  Cross
};

/// Places the legend outside the plotting surface.
/// Swatches use the resolved series brushes, stroke style and marker shape, including keyed overrides.
enum class ChartLegendPlacement {
  /// Places a wrapping legend above the plotting surface.
  Top,
  /// Places a wrapping legend below the plotting surface; the default.
  Bottom,
  /// Places the legend before the plotting surface in a horizontal row.
  Start,
  /// Places the legend after the plotting surface in a horizontal row.
  End
};

/// Controls presentation-only simplification for numeric lines and areas.
/// Category data is not automatically aggregated or decimated by this setting.
enum class ChartSampling {
  /// Retains all samples in the visible x interval and the required boundary neighbors.
  None,
  /// Preserves bucket endpoints, extrema and gaps at approximately pixel density; the default.
  /// Numeric area stacks share retained x positions. Many explicit gaps can exceed the usual density budget.
  Auto
};

/// Controls presentation-only reduction of scatter data without changing the source snapshot.
enum class ScatterSampling {
  /// Displays every visible scatter datum; the default.
  Exact,
  /// Displays representatives from nearby screen-space cells, retaining selected/cursor data as needed.
  /// Accessibility summaries identify this mode; representative values are not aggregate values.
  Representative
};

/// Defines one category in the authoritative order stored by CategoryChartData.
struct ChartCategory {
  /// Nonempty stable identifier, unique across the snapshot's categories.
  std::string key;
  /// Display text or a generated localized string resource; independent of the category key.
  StringVariant label;
  bool operator==(const ChartCategory&) const = default;
};
/// Stores one numeric sample for an XYSeries.
/// Values must be finite, and x values must be strictly increasing within a series.
struct XYDatum {
  /// Nonempty stable datum identifier, unique within its series.
  std::string key;
  /// Numeric horizontal coordinate; must remain finite even when y is missing.
  double x = 0.0;
  /// Optional finite ordinate. std::nullopt breaks the contour; it does not mean zero.
  std::optional<double> y;
  bool operator==(const XYDatum&) const = default;
};
/// Associates one finite value with a category in a CategoryChartData snapshot.
/// Missing categories are represented by absent data, not an artificial zero-valued datum.
struct CategoryDatum {
  /// Nonempty stable datum identifier, unique within its series.
  std::string key;
  /// Key of an existing ChartCategory; at most one datum per series may reference that category.
  std::string category_key;
  /// Original finite business value. Percent-stacked charts additionally require nonnegative values.
  double value = 0.0;
  bool operator==(const CategoryDatum&) const = default;
};
/// Stores one unordered numeric sample and an optional bubble magnitude for a ScatterSeries.
struct ScatterDatum {
  /// Nonempty stable datum identifier, unique within its series.
  std::string key;
  /// Finite horizontal coordinate; unlike XYDatum, scatter coordinates need not be sorted or unique.
  double x = 0.0;
  /// Finite vertical coordinate. Scatter data does not use missing ordinates to represent gaps.
  double y = 0.0;
  /// Optional finite, nonnegative magnitude mapped to marker area by ScatterSizeScale.
  /// std::nullopt uses ChartMarkerStyle::area instead of magnitude-based sizing.
  std::optional<double> magnitude;
  bool operator==(const ScatterDatum&) const = default;
};

class WaterfallChart;
class HistogramChart;
class HeatmapChart;
class RadarChart;

namespace charts_detail {
/// @cond HUXERUI_CHARTS_INTERNAL
struct Data;
struct ViewConfig;
struct Access;
struct PieConfig;
/// @endcond

/// Owns immutable samples together with a stable series key, display label and visibility value.
///
/// Copies share the sample allocation, while metadata remains a value. Use XYSeries, CategorySeries or
/// ScatterSeries in application code. Data validation occurs when the series is placed in its chart snapshot.
/// @tparam Datum The sample type: XYDatum, CategoryDatum or ScatterDatum.
template <class Datum> class Series {
public:
  Series(std::string key, StringVariant label, std::vector<Datum> samples, bool visible = true)
      : key_(std::move(key)), label_(std::move(label)),
        samples_(std::make_shared<const std::vector<Datum>>(std::move(samples))), visible_(visible) {}

  /// Returns the series identifier used by selection, visibility requests and keyed styles.
  /// @return A borrowed key reference, valid while this series object is unchanged and alive.
  const std::string& Key() const noexcept { return key_; }

  /// Returns the declarative display label without resolving localized resources.
  /// @return A borrowed label reference, valid while this series object is unchanged and alive.
  const StringVariant& Label() const noexcept { return label_; }

  /// Borrows immutable samples in their original input order.
  /// @return A span valid while at least one series or snapshot retains this sample allocation.
  std::span<const Datum> Samples() const noexcept { return *samples_; }

  /// Reports whether the series participates in plotting, domains and stacking.
  /// @return The stored visibility value; false does not remove the series from the legend or snapshot.
  bool Visible() const noexcept { return visible_; }

  /// Returns a series value with updated visibility without modifying this series or copying samples.
  /// @param visible Whether the returned series participates in the chart's visible data.
  /// @return A series sharing the same immutable samples, key and label with the requested visibility.
  Series WithVisible(bool visible) const {
    auto result = *this;
    result.visible_ = visible;
    return result;
  }

  bool operator==(const Series&) const = default;
private:
  std::string key_;
  StringVariant label_;
  std::shared_ptr<const std::vector<Datum>> samples_;
  bool visible_;
};
} // namespace charts_detail

/// A named, ordered numeric series shared by LineChart and AreaChart.
/// @see XYDatum, XYChartData
using XYSeries = charts_detail::Series<XYDatum>;
/// A named category/value series shared by LineChart, AreaChart and BarChart.
/// Sample input order is retained, while CategoryChartData determines plotting order.
/// @see CategoryDatum, CategoryChartData
using CategorySeries = charts_detail::Series<CategoryDatum>;
/// A named unordered numeric series used by ScatterChart for scatter or bubble data.
/// @see ScatterDatum, ScatterChartData
using ScatterSeries = charts_detail::Series<ScatterDatum>;

/// Holds an immutable, indexed snapshot of numeric series for lines and areas.
///
/// Snapshot validation rejects empty/duplicate keys, nonfinite coordinates and non-increasing x values with
/// std::invalid_argument. Initial validation/indexing is linear in the number of samples; subsequent copies share
/// that storage. Retain large snapshots instead of rebuilding their sample vectors on every composition.
/// @code
/// XYChartData data({XYSeries("temperature", "Temperature", {
///   {"morning", 8.0, 12.0},
///   {"noon", 12.0, std::nullopt},
///   {"evening", 18.0, 16.0},
/// })});
/// auto hidden = data.WithSeriesVisible("temperature", false);
/// @endcode
class XYChartData {
public:
  explicit XYChartData(std::vector<XYSeries> series = {});

  /// Borrows the series in their declaration and stacking order, including hidden series.
  /// @return An immutable span valid while this snapshot's shared storage remains alive.
  std::span<const XYSeries> Series() const noexcept;

  /// Changes one series' visibility in a new snapshot, sharing all sample storage and indices.
  /// @param key An existing stable series key, not a display label or vector index.
  /// @param visible Whether the series contributes to plotting, domains and stacking.
  /// @return The unchanged snapshot when visibility already matches, otherwise an updated snapshot value.
  /// @throws std::invalid_argument if key does not identify a series in this snapshot.
  XYChartData WithSeriesVisible(std::string_view key, bool visible) const;

  bool operator==(const XYChartData&) const = default;
private:
  std::shared_ptr<const charts_detail::Data> data_;
  friend struct charts_detail::Access;
};
/// Holds an immutable category table and series for category lines, areas and bars.
///
/// Categories are the single authoritative plotting order. Snapshot validation rejects invalid/duplicate keys,
/// unknown categories, multiple data for one series/category and nonfinite values with std::invalid_argument.
/// Category lookup indices may reorder references for plotting, but never reorder the original sample storage.
/// @code
/// CategoryChartData data({{"jan", "January"}, {"feb", "February"}}, {
///   CategorySeries("revenue", "Revenue", {{"jan-value", "jan", 24.0}, {"feb-value", "feb", 36.0}}),
///   CategorySeries("cost", "Cost", {{"jan-cost", "jan", 18.0}}),
/// });
/// @endcode
class CategoryChartData {
public:
  explicit CategoryChartData(std::vector<ChartCategory> categories = {}, std::vector<CategorySeries> series = {});

  /// Borrows the authoritative category table, including categories with no present data.
  /// @return An immutable span in plotting order, valid while its shared category allocation remains alive.
  std::span<const ChartCategory> Categories() const noexcept;

  /// Borrows series in declaration order without reordering their original sample arrays.
  /// @return An immutable span, including hidden series, valid while the snapshot's shared storage remains alive.
  std::span<const CategorySeries> Series() const noexcept;

  /// Changes one series' visibility without copying samples, rebuilding indices or changing category order.
  /// @param key An existing stable series key.
  /// @param visible Whether the series contributes to plotting, domains and stacking.
  /// @return The unchanged snapshot when visibility already matches, otherwise an updated snapshot value.
  /// @throws std::invalid_argument if key does not identify a series in this snapshot.
  CategoryChartData WithSeriesVisible(std::string_view key, bool visible) const;

  bool operator==(const CategoryChartData&) const = default;
private:
  std::shared_ptr<const charts_detail::Data> data_;
  friend struct charts_detail::Access;
};
/// Holds an immutable, indexed snapshot of scatter or bubble series.
///
/// Sample order is preserved, and duplicate coordinates are allowed. Snapshot validation rejects empty/duplicate
/// keys, nonfinite coordinates and negative/nonfinite magnitudes with std::invalid_argument.
/// @code
/// ScatterChartData data({ScatterSeries("cities", "Cities", {
///   {"alpha", 3.0, 7.0, 120.0},
///   {"beta", 1.0, 5.0, 80.0},
///   {"reference", 2.0, 6.0, std::nullopt},
/// })});
/// @endcode
class ScatterChartData {
public:
  explicit ScatterChartData(std::vector<ScatterSeries> series = {});

  /// Borrows series and their unordered samples without discarding hidden series.
  /// @return An immutable span in declaration order, valid while the snapshot's shared storage remains alive.
  std::span<const ScatterSeries> Series() const noexcept;

  /// Changes one series' visibility while sharing its immutable samples and lookup index.
  /// @param key An existing stable series key.
  /// @param visible Whether the series contributes to plotting and automatic coordinate/magnitude domains.
  /// @return The unchanged snapshot when visibility already matches, otherwise an updated snapshot value.
  /// @throws std::invalid_argument if key does not identify a series in this snapshot.
  ScatterChartData WithSeriesVisible(std::string_view key, bool visible) const;

  bool operator==(const ScatterChartData&) const = default;
private:
  std::shared_ptr<const charts_detail::Data> data_;
  friend struct charts_detail::Access;
};

/// Stores one finite, nonnegative value displayed as a PieChart slice.
struct PieDatum {
  /// Nonempty stable identifier, unique within the chart snapshot.
  std::string key;
  /// Display text or a generated localized string resource.
  StringVariant label;
  /// Finite, nonnegative value that determines this datum's share of the pie.
  double value = 0.0;
  /// Hidden entries remain in the legend and do not contribute to the total.
  bool visible = true;
  bool operator==(const PieDatum&) const = default;
};

/// Owns an immutable snapshot of values displayed by PieChart.
///
/// Datum keys must be nonempty and unique. Values must be finite and nonnegative. An empty snapshot renders
/// the chart's neutral empty state. An all-zero snapshot paints equally sized slices for the declared entries,
/// while percentages remain zero. Positive values are normalized without overflowing their sum.
/// @code
/// PieChartData data({{"upload", "Upload", 72.0}, {"download", "Download", 28.0}});
/// @endcode
class PieChartData {
public:
  explicit PieChartData(std::vector<PieDatum> data = {});

  /// Borrows data in the declared slice order.
  /// @return An immutable span valid while this snapshot's shared storage remains alive.
  std::span<const PieDatum> Data() const noexcept;

  /// Returns a new visibility snapshot for an existing slice key.
  /// @throws std::invalid_argument if the supplied key is unknown.
  PieChartData WithSliceVisible(std::string_view key, bool visible) const;

  bool operator==(const PieChartData&) const = default;
private:
  std::shared_ptr<const std::vector<PieDatum>> data_;
};

/// Meaning of a waterfall step relative to the preceding observations.
enum class WaterfallStepKind {
  /// Add the signed amount to the running balance.
  Change,
  /// Show the change since the previous subtotal or total and start a new stage.
  Subtotal,
  /// Show the entire balance from zero, keeping the cumulative amount for later changes.
  Total
};

/// One ordered step in a waterfall.
struct WaterfallDatum {
  /// Stable unique step key.
  std::string key;
  /// Category label.
  StringVariant label;
  /// Determines whether to apply a change or compute a summary.
  WaterfallStepKind kind = WaterfallStepKind::Change;
  /// Signed finite amount. Computed summaries require zero.
  double value = 0.0;

  bool operator==(const WaterfallDatum&) const = default;
};

/// Immutable ordered changes with precomputed cumulative and stage balances.
class WaterfallChartData {
public:
  /// Validates the supplied keys and values and indexes them once for rendering.
  explicit WaterfallChartData(std::vector<WaterfallDatum> data = {});

  /// Borrows the immutable inputs for the lifetime of this snapshot.
  std::span<const WaterfallDatum> Data() const noexcept;

  bool operator==(const WaterfallChartData&) const = default;

private:
  std::shared_ptr<const charts_detail::Data> data_;
  friend struct charts_detail::Access;
};

/// An ordered numeric interval and nonnegative weight.
struct HistogramBin {
  /// Stable key for selection across snapshots.
  std::string key;
  /// Inclusive lower edge.
  double lower = 0.0;
  /// Exclusive upper edge, inclusive for the final bin.
  double upper = 0.0;
  /// Finite nonnegative sample weight.
  double count = 0.0;

  bool operator==(const HistogramBin&) const = default;
};

/// Vertical value represented by each histogram bar.
enum class HistogramMode {
  /// Original bin weight.
  Count,
  /// Weight divided by total weight.
  Probability,
  /// Probability divided by interval width.
  Density
};

/// Immutable, ordered and nonoverlapping histogram intervals.
class HistogramChartData {
public:
  /// Validates the supplied keys and values and indexes them once for rendering.
  explicit HistogramChartData(std::vector<HistogramBin> data = {});

  /// Chooses a bin count using Sturges' rule and counts finite observations once.
  static HistogramChartData FromSamples(std::span<const double> samples);

  /// Creates equal-width bins spanning the observations. The requested count must be positive.
  static HistogramChartData FromSamples(std::span<const double> samples, std::size_t bin_count);

  /// Uses strictly increasing finite boundaries covering all supplied observations.
  static HistogramChartData FromSamples(std::span<const double> samples, std::span<const double> boundaries);

  /// Borrows the immutable inputs for the lifetime of this snapshot.
  std::span<const HistogramBin> Bins() const noexcept;

  bool operator==(const HistogramChartData&) const = default;

private:
  std::shared_ptr<const charts_detail::Data> data_;
  friend struct charts_detail::Access;
};

/// A populated heatmap cell. Omitted pairs remain missing.
struct HeatmapDatum {
  /// Stable row key.
  std::string row_key;
  /// Stable column key.
  std::string column_key;
  /// Original finite measurement, including zero.
  double value = 0;

  bool operator==(const HeatmapDatum&) const = default;
};

/// Indexed sparse cells with independent row and column ordering.
class HeatmapChartData {
public:
  /// Validates unique axis keys, known coordinates and at most one value per cell.
  explicit HeatmapChartData(std::vector<ChartCategory> rows = {}, std::vector<ChartCategory> columns = {},
                            std::vector<HeatmapDatum> cells = {});

  /// Borrows the row table in display order.
  std::span<const ChartCategory> Rows() const noexcept;

  /// Borrows the column table in display order.
  std::span<const ChartCategory> Columns() const noexcept;

  /// Borrows populated cells in original input order.
  std::span<const HeatmapDatum> Cells() const noexcept;

  bool operator==(const HeatmapChartData&) const = default;

private:
  std::shared_ptr<const charts_detail::Data> data_;
  friend struct charts_detail::Access;
};

/// Describes a finite numeric interval. Explicit axis/size domains require min < max.
struct ChartNumericDomain {
  /// Inclusive lower endpoint; defaults to zero.
  double min = 0.0;
  /// Inclusive upper endpoint; defaults to one.
  double max = 1.0;
  bool operator==(const ChartNumericDomain&) const = default;
};
/// Defines an explicit numeric axis tick and an optional label override.
struct ChartTick {
  /// Finite position in data coordinates, not normalized or screen coordinates.
  double value = 0.0;
  /// Literal or resource-backed text; std::nullopt uses the axis formatter.
  /// An explicitly empty string suppresses this tick's text without removing the tick.
  std::optional<StringVariant> label;
  bool operator==(const ChartTick&) const = default;
};
/// Formats a numeric tick or the corresponding numeric value in tooltip/semantic content.
///
/// The callback takes one finite double in data units and returns owned UTF-8 text. It runs synchronously on the
/// UI thread and should be deterministic, side-effect-free and inexpensive. It must not call composition hooks.
/// Supply locale-aware formatting here when the default locale-independent general notation is insufficient.
/// An empty function restores the default formatter when passed to ChartAxis::Formatter().
using ChartTickFormatter = std::function<std::string(double)>;

/// Configures a linear or categorical axis independently of its screen orientation.
///
/// The default axis is linear with automatic range, suggested tick count six, and visible line, labels and grid.
/// Empty numeric data uses [0, 1]; constant numeric domains expand deterministically. Hidden series do not affect
/// automatic ranges. A category axis uses the snapshot's category table, never a second label/order collection.
/// @code
/// auto axis = ChartAxis::Linear()
///     .Domain({0.0, 100.0})
///     .Ticks({{0.0, "Empty"}, {50.0, "Half"}, {100.0, "Full"}})
///     .Title("Capacity")
///     .Grid(false);
/// @endcode
class ChartAxis {
public:
  /// Creates the default linear axis configuration.
  /// @return A linear axis with automatic range and no forced zero inclusion.
  static ChartAxis Linear();

  /// Creates an axis whose categories and labels come from CategoryChartData.
  /// @return A categorical axis with visible line, labels and grid.
  static ChartAxis Category();

  /// Creates a UTC time axis. Values and custom formatter inputs are Unix milliseconds.
  static ChartAxis Time();

  /// Creates a positive logarithmic scale. The finite base must exceed one.
  static ChartAxis Logarithmic(double base = 10.0);

  /// Rounds automatic numeric ranges and chooses readable intervals. Explicit bounds stay exact.
  ChartAxis Nice(bool value = true) &&;

  /// Reverses the displayed scale while preserving data order and identity.
  ChartAxis Reversed(bool value = true) &&;

  /// Rotates tick labels clockwise in degrees about their centers.
  ChartAxis LabelRotation(float degrees) &&;

  /// Replaces automatic range calculation with an explicit numeric interval.
  /// @param value Finite, strictly increasing endpoints in data units.
  /// @return The updated axis value for further fluent configuration.
  /// @throws std::invalid_argument if this is a category axis or value has invalid endpoints.
  ChartAxis Domain(ChartNumericDomain value) &&;

  /// Requests zero inclusion when deriving an automatic linear range; explicit domains take precedence.
  /// @param value True to include zero, false to remove this additional range request.
  /// @return The updated axis. A bar/area baseline can still contribute zero independently of this flag.
  /// @throws std::invalid_argument if this is a category axis.
  ChartAxis IncludeZero(bool value = true) &&;

  /// Sets a suggested upper budget for automatic ticks or category labels.
  /// @param value A count in [2, 1000]. Layout can display fewer labels to avoid collisions.
  /// @return The updated axis. A nonempty explicit tick list takes precedence over this suggestion.
  /// @throws std::invalid_argument if value is outside [2, 1000].
  ChartAxis TickCount(std::size_t value) &&;

  /// Supplies explicit ticks for a numeric or time axis without changing its domain.
  /// @param value At most 1000 ticks with finite, strictly increasing positions; empty restores automatic ticks.
  /// @return The updated axis. Out-of-domain ticks are omitted, and overlapping labels may be hidden.
  /// @throws std::invalid_argument if this is a category axis or the tick list is invalid.
  ChartAxis Ticks(std::vector<ChartTick> value) &&;

  /// Sets the callback used for numeric labels not overridden by an explicit tick label.
  /// @param value A ChartTickFormatter, or an empty function to restore default numeric formatting.
  /// @return The updated axis. Tooltip and semantic values also use this formatter for the corresponding axis.
  /// @throws std::invalid_argument if this is a category axis.
  ChartAxis Formatter(ChartTickFormatter value) &&;

  /// Sets the axis title, resolved through the current SDK resource environment.
  /// @param value Literal text or a generated localized resource; empty text hides the title.
  /// @return The updated axis value.
  ChartAxis Title(StringVariant value) &&;

  /// Controls the entire axis decoration without removing its scale or changing the data domain.
  /// @param value Whether the axis line, ticks, labels, title and grid may be drawn.
  /// @return The updated axis value.
  ChartAxis Visible(bool value = true) &&;

  /// Controls tick/category labels while retaining the axis line, title and configured grid.
  /// @param value Whether labels may be drawn; layout can still hide overlapping labels.
  /// @return The updated axis value.
  ChartAxis Labels(bool value = true) &&;

  /// Controls grid lines at the axis's generated or explicit tick positions.
  /// @param value Whether the grid is drawn when the axis itself is visible.
  /// @return The updated axis value.
  ChartAxis Grid(bool value = true) &&;
private:
  bool category_ = false;
  bool time_ = false;
  double log_base_ = 0.0;
  bool nice_ = false;
  bool reversed_ = false;
  float rotation_ = 0.0F;
  bool visible_ = true;
  bool labels_ = true;
  bool grid_ = true;
  bool include_zero_ = false;
  std::optional<ChartNumericDomain> domain_;
  std::size_t tick_count_ = 6;
  std::vector<ChartTick> ticks_;
  std::shared_ptr<const ChartTickFormatter> formatter_;
  StringVariant title_;
  friend struct charts_detail::Access;
};

/// Maps a ScatterDatum magnitude linearly to filled marker area, rather than to radius.
///
/// Missing magnitudes use ChartMarkerStyle::area. The configured area range must be finite, nonnegative and
/// nondecreasing. Invalid configuration is rejected with std::invalid_argument when the chart is composed.
/// @code
/// ScatterSizeScale scale{.domain = ChartNumericDomain{0.0, 100.0}, .min_area = 16.0F, .max_area = 400.0F};
/// @endcode
struct ScatterSizeScale {
  /// Optional explicit magnitude range with finite endpoints satisfying 0 <= min < max.
  /// Without it, visible magnitudes determine the range; equal observed magnitudes use the area-range midpoint.
  /// Magnitudes outside an explicit range clamp to the corresponding minimum or maximum area.
  std::optional<ChartNumericDomain> domain;
  /// Smallest mapped area in DIP squared; zero permits an invisible zero-area marker.
  float min_area = 24.0F;
  /// Largest mapped area in DIP squared; must be at least min_area.
  float max_area = 600.0F;
  bool operator==(const ScatterSizeScale&) const = default;
};
/// Overrides the optional point markers on lines/areas or the primary marks of a scatter chart.
/// Unset fields inherit from the chart/theme policy. An explicit transparent Brush is different from an unset field.
struct ChartMarkerStyle {
  /// Filled geometry; when unresolved, the default is chosen deterministically from the series key.
  std::optional<ChartMarkerShape> shape;
  /// Whether to draw markers. The resolved default is false for lines/areas and true for scatter.
  /// Hiding markers does not remove the underlying series from domains, interaction or accessibility.
  std::optional<bool> visible;
  /// Finite, nonnegative fixed marker area in DIP squared; the resolved default is 36.
  /// A present ScatterDatum::magnitude uses ScatterSizeScale instead.
  std::optional<float> area;
  /// Marker fill Brush; unresolved fills inherit the series line/fill policy.
  std::optional<Brush> fill;
  /// Marker outline Brush; unresolved outlines inherit the series stroke Brush.
  std::optional<Brush> stroke;
  /// Outline width, caps, joins and dashes; unresolved marker strokes have width 1 DIP.
  /// Values must satisfy the SDK StrokeStyle contract.
  std::optional<StrokeStyle> stroke_style;
  bool operator==(const ChartMarkerStyle&) const = default;
};
/// Optional shared appearance overrides for the chart's two axes.
struct ChartAxisStyle {
  /// Axis and tick-line color; inherits the SDK theme's outline color when unresolved.
  std::optional<Color> line;
  /// Grid-line color; inherits the SDK theme's high-surface-container color when unresolved.
  std::optional<Color> grid;
  /// Typography and foreground for tick/category labels, axis titles and the empty-data message.
  std::optional<TextStyle> text;
  /// Finite, nonnegative axis/tick/grid stroke width in DIPs; the resolved default is 1.
  std::optional<float> width;
  bool operator==(const ChartAxisStyle&) const = default;
};
/// Optional appearance overrides for both interactive and informational legends.
struct ChartLegendStyle {
  /// Typography and foreground of each series label; otherwise derived from SDK body-small tokens.
  std::optional<TextStyle> text;
  /// Finite, nonnegative spacing between legend entries and wrapping lines, in DIPs.
  /// The unresolved value uses the SDK theme's small spacing token.
  std::optional<float> spacing;
  bool operator==(const ChartLegendStyle&) const = default;
};
/// Optional appearance and hit-tolerance overrides for chart-owned datum interaction.
struct ChartInteractionStyle {
  /// Highlight color shared by controlled selection, hover and the focused keyboard cursor.
  /// Hover uses reduced opacity; keyboard navigation adds a theme-surface contrast underlay.
  /// Outlines follow the datum geometry, and overlapping states on one datum use the strongest state only.
  std::optional<Color> highlight;
  /// Finite, nonnegative highlight stroke width in DIPs; the resolved default is 2.
  /// Zero suppresses datum highlights, including transient anchors and keyboard underlays, without disabling input.
  std::optional<float> width;
  /// Additional hit tolerance in DIPs, in [0, 128]; the resolved default is 8.
  /// This is independent of the SDK's pointer recognition and cancellation thresholds.
  std::optional<float> hit_slop;
  bool operator==(const ChartInteractionStyle&) const = default;
};
/// Groups chart-wide decoration overrides, separate from per-series data mark styles.
///
/// Unset optional fields inherit through ChartTheme to SDK ThemeSpec tokens. Use a chart's Appearance() method
/// to override these fields for one component; use its Style() or SeriesStyle() methods for data marks.
struct ChartStyle {
  /// Plotting-rectangle fill; does not cover the title or legend. The resolved default is transparent.
  std::optional<Brush> background;
  /// Typography and foreground of the chart title, independent of axis title styling.
  std::optional<TextStyle> title;
  /// Shared axis, tick, grid and label appearance.
  ChartAxisStyle axis;
  /// Legend label appearance and wrapping-entry spacing.
  ChartLegendStyle legend;
  /// Selection, hover and keyboard-cursor appearance and hit tolerance.
  ChartInteractionStyle interaction;
  bool operator==(const ChartStyle&) const = default;
};
/// Describes line-series visuals without changing interpolation or sampling behavior.
/// Apply as the chart-wide default with LineChart::Style() or to one keyed series with LineChart::SeriesStyle().
struct LineChartStyle {
  /// Line Brush; the unresolved value is the series' stable palette color.
  std::optional<Brush> stroke;
  /// SDK stroke configuration; the resolved default is 2 DIPs with round caps and joins.
  std::optional<StrokeStyle> stroke_style;
  /// Optional point markers; their default visibility is false.
  ChartMarkerStyle marker;
  bool operator==(const LineChartStyle&) const = default;
};
/// Describes area-series visuals independently of baseline, stacking and interpolation.
struct AreaChartStyle {
  /// Area fill Brush; the unresolved value is the series palette color with reduced alpha.
  std::optional<Brush> fill;
  /// Upper-boundary Brush; use an explicit transparent Brush to suppress its visible color.
  std::optional<Brush> stroke;
  /// SDK stroke configuration for the upper boundary; the resolved default width is 2 DIPs.
  std::optional<StrokeStyle> stroke_style;
  /// Optional markers at the displayed upper boundary; their default visibility is false.
  ChartMarkerStyle marker;
  bool operator==(const AreaChartStyle&) const = default;
};
/// Describes column/bar segment visuals independently of grouping, stacking and orientation.
struct BarChartStyle {
  /// Segment fill Brush; the unresolved value is the series' stable palette color.
  std::optional<Brush> fill;
  /// Segment outline Brush; the unresolved value is the series' stable palette color.
  std::optional<Brush> stroke;
  /// SDK stroke configuration for segment outlines; the resolved default width is 2 DIPs.
  std::optional<StrokeStyle> stroke_style;
  /// Finite, nonnegative end-corner radius in DIPs; the resolved default is 3.
  /// Only exposed positive/negative stack ends are rounded, not internal joins or the baseline end.
  std::optional<float> corner_radius;
  bool operator==(const BarChartStyle&) const = default;
};
/// Describes scatter/bubble marks without changing magnitude mapping or representative sampling.
struct ScatterChartStyle {
  /// Marker geometry and paint overrides; markers are visible by default on scatter charts.
  ChartMarkerStyle marker;
  bool operator==(const ScatterChartStyle&) const = default;
};
/// Describes pie-slice paint independently of data values and slice order.
/// Apply as the chart-wide default with PieChart::Style() or to one datum with PieChart::SliceStyle().
struct PieChartStyle {
  /// Slice fill Brush; the unresolved value is selected from ChartTheme::palette using the datum's stable key.
  std::optional<Brush> fill;
  /// Slice outline Brush; the unresolved value is the surrounding SDK surface color.
  std::optional<Brush> stroke;
  /// SDK stroke configuration for slice outlines; the resolved default width is 1 DIP.
  /// Rounded donuts use its width; their continuous outlines always use round caps and joins.
  std::optional<StrokeStyle> stroke_style;
  /// Donut hole radius as a fraction of the outer radius; the default 0 renders a solid pie.
  /// Must be finite and within [0.0, 0.9]. Applies chart-wide through Style() or ChartTheme::pie,
  /// including the empty state. SliceStyle() cannot override the hole radius.
  std::optional<float> inner_radius;
  /// Draw donut segments with round ends and show the largest share in the center. Hovering a
  /// segment smoothly expands it with a halo and shows its share in the matching color. Hover transitions
  /// take 180 ms and honor reduced-motion settings. Applies chart-wide through Style() or ChartTheme::pie;
  /// SliceStyle() cannot change the geometry of an individual segment. An unset/zero inner_radius
  /// uses 0.62 when enabled. The default false preserves the ordinary pie/donut appearance.
  /// All-zero data uses equal segments with 0% in the center, including during hover. Very small slices
  /// remain rounded dots; overlapping slices paint in data order and the last visible slice receives hover.
  std::optional<bool> rounded_caps;
  bool operator==(const PieChartStyle&) const = default;
};

/// Shape of concentric grid lines in a radar plot.
enum class RadarGridShape {
  /// Join points on neighboring spokes.
  Polygon,
  /// Draw circles about the common center.
  Circle
};

/// Paint overrides for one radar polygon and its vertices.
struct RadarChartStyle {
  /// Interior of a complete polygon.
  std::optional<Brush> fill;
  /// Polyline along the observations.
  std::optional<Brush> stroke;
  /// Outline width and join settings.
  std::optional<StrokeStyle> stroke_style;
  /// Point shape and paint.
  ChartMarkerStyle marker;

  bool operator==(const RadarChartStyle&) const = default;
};

/// Equal-angle sectors can encode values by area or by radius.
enum class PolarAreaScale {
  /// Square-root radius so the area is proportional to the value.
  Area,
  /// Linear radius proportional to the value.
  Radius
};

/// Sector paint for polar charts. Geometry is controlled by the radius axis.
struct PolarAreaChartStyle {
  /// Sector interior.
  std::optional<Brush> fill;
  /// Outline brush.
  std::optional<Brush> stroke;
  /// Outline width and line pattern.
  std::optional<StrokeStyle> stroke_style;

  bool operator==(const PolarAreaChartStyle&) const = default;
};

/// Paint applied by waterfall step type.
struct WaterfallChartStyle {
  /// Positive and zero changes.
  BarChartStyle increase;
  /// Negative changes.
  BarChartStyle decrease;
  /// Computed stage and overall totals.
  BarChartStyle total;
  /// Connector brush between neighboring balances.
  std::optional<Brush> connector;
  /// Connector width and dash pattern.
  std::optional<StrokeStyle> connector_style;

  bool operator==(const WaterfallChartStyle&) const = default;
};

/// One stop on a normalized continuous color scale.
struct ChartColorStop {
  /// Strictly increasing position in [0, 1].
  double position = 0;
  /// Color at this stop.
  Color color;

  bool operator==(const ChartColorStop&) const = default;
};

/// Linear interpolation of colors with clamping beyond the endpoints.
struct ChartColorScale {
  /// Explicit value range, or automatic bounds from all populated cells.
  std::optional<ChartNumericDomain> domain;
  /// At least two ordered stops or an empty list for theme defaults.
  std::vector<ChartColorStop> stops;

  bool operator==(const ChartColorScale&) const = default;
};

/// Heatmap cell geometry in logical pixels.
struct HeatmapChartStyle {
  /// Gap between adjacent cells.
  std::optional<float> spacing;
  /// Uniform cell corner radius.
  std::optional<float> corner_radius;
  /// Paint for missing cells. Absent by default.
  std::optional<Brush> missing_fill;

  bool operator==(const HeatmapChartStyle&) const = default;
};

/// Supplies optional chart-specific overrides through the SDK's typed Environment.
///
/// This value does not establish a new complete visual theme. Within an existing SDK theme, resolution follows
/// ThemeSpec, ChartTheme, per-chart configuration, then keyed series overrides. Empty fields inherit; installing
/// another ChartTheme replaces that Environment value as a whole rather than merging fields across ancestors.
/// @code
/// ChartTheme overrides;
/// overrides.common.axis.width = 1.5F;
/// overrides.line.stroke_style = StrokeStyle{.width = 3.0F};
/// overrides.palette = {Color::Rgb(35, 105, 210), Color::Rgb(185, 75, 120)};
/// return MaterialTheme {
///   ProvideEnvironment(overrides, LineChart(XYChartData{}).With(Frame{.height = 280.0F})),
/// };
/// @endcode
struct ChartTheme {
  /// Shared chart, axis, legend and interaction decoration overrides.
  ChartStyle common;
  /// Default data-mark overrides for LineChart instances in this environment.
  LineChartStyle line;
  /// Default data-mark overrides for AreaChart instances in this environment.
  AreaChartStyle area;
  /// Default data-mark overrides for BarChart instances in this environment.
  BarChartStyle bar;
  /// Default data-mark overrides for ScatterChart instances in this environment.
  ScatterChartStyle scatter;
  /// Default slice paint overrides for PieChart instances in this environment.
  PieChartStyle pie;
  /// Optional series-color palette. Empty derives colors from SDK theme tokens.
  /// Selection is deterministic by stable series key, but a finite palette cannot guarantee unique colors.
  std::vector<Color> palette;
  /// Theme defaults for radar series.
  RadarChartStyle radar;
  /// Theme defaults for equal-angle sectors.
  PolarAreaChartStyle polar_area;
  /// Default paint for cumulative changes and connectors.
  WaterfallChartStyle waterfall;
  /// Default heatmap cell geometry and missing-value paint.
  HeatmapChartStyle heatmap;
  /// Supplies the fallback value required by the SDK typed Environment contract.
  /// @return An empty override set that leaves chart defaults derived from the surrounding SDK theme.
  static ChartTheme Default() { return {}; }

  bool operator==(const ChartTheme&) const = default;
};

/// Identifies a datum independently of current vector positions, rendered samples or translated labels.
/// Keep this value in application State when controlling selection across snapshot updates.
struct ChartDatumIdentity {
  /// Stable key of the owning series.
  std::string series_key;
  /// Stable datum key within that series; not necessarily equal to its category key.
  std::string datum_key;
  bool operator==(const ChartDatumIdentity&) const = default;
};
/// Carries an actionable numeric datum's original values, before stacking or presentation sampling.
/// Missing XY ordinates do not produce actionable ChartDatumInfo values.
struct ChartXYValue {
  /// Original finite numeric horizontal coordinate.
  double x = 0.0;
  /// Original finite ordinate, not the displayed stacked upper boundary.
  double y = 0.0;
  bool operator==(const ChartXYValue&) const = default;
};
/// Carries a categorical datum's original business value without inventing a numeric x coordinate.
struct ChartCategoryValue {
  /// Original ChartCategory key; use the snapshot's category table for its localized label.
  std::string category_key;
  /// Original finite value, not a stack total or normalized fraction.
  double value = 0.0;
  bool operator==(const ChartCategoryValue&) const = default;
};
/// Carries a scatter datum's original coordinates and optional business magnitude.
struct ChartScatterValue {
  /// Original finite horizontal coordinate.
  double x = 0.0;
  /// Original finite vertical coordinate.
  double y = 0.0;
  /// Original optional magnitude, not the mapped marker area or radius.
  std::optional<double> magnitude;
  bool operator==(const ChartScatterValue&) const = default;
};
/// Original sector value with its share of the visible total.
struct ChartSliceValue {
  /// Raw nonnegative input.
  double value = 0.0;
  /// Fraction in [0, 1], zero for all-zero data.
  double share = 0.0;

  bool operator==(const ChartSliceValue&) const = default;
};

/// Original waterfall data associated with an actionable mark.
struct ChartWaterfallValue {
  /// Original step kind.
  WaterfallStepKind kind = WaterfallStepKind::Change;
  /// Applied change or computed summary amount.
  double value = 0;
  /// First endpoint of the displayed bar.
  double start = 0;
  /// Running balance at the second endpoint.
  double end = 0;

  bool operator==(const ChartWaterfallValue&) const = default;
};

/// Original histogram data associated with an actionable mark.
struct ChartHistogramValue {
  /// Inclusive lower edge.
  double lower = 0;
  /// Upper edge, inclusive only for the last bin.
  double upper = 0;
  /// Original count before normalization.
  double count = 0;

  bool operator==(const ChartHistogramValue&) const = default;
};

/// Original heatmap data associated with an actionable mark.
struct ChartHeatmapValue {
  /// Original row identifier.
  std::string row_key;
  /// Original column identifier.
  std::string column_key;
  /// Finite cell value before color mapping.
  double value = 0;

  bool operator==(const ChartHeatmapValue&) const = default;
};

/// Discriminated original value payload shared by selection, hover, tooltips and accessibility.
/// Its alternative follows the source snapshot type, not the chart component displaying that snapshot.
using ChartDatumValue = std::variant<ChartXYValue, ChartCategoryValue, ChartScatterValue, ChartSliceValue, ChartWaterfallValue, ChartHistogramValue, ChartHeatmapValue>;

/// Owns the stable identity and original data of one currently actionable chart datum.
///
/// Event arguments borrow this value for the synchronous callback; copy it to retain information afterward.
/// Indices describe only the snapshot that produced the value and must not replace stable identity.
struct ChartDatumInfo {
  /// Stable (series, datum) key pair used by controlled selection.
  ChartDatumIdentity identity;
  /// Zero-based series position in the original snapshot, including hidden series in the indexing scheme.
  std::size_t series_index = 0;
  /// Zero-based position in the series' original input array, before category ordering or display sampling.
  std::size_t datum_index = 0;
  /// Original typed business values; no display-coordinate or stacked-boundary substitution is performed.
  ChartDatumValue value;
  /// Additional per-datum fraction in [0, 1] for percent-stacked displays; absent in other modes.
  std::optional<double> normalized_value;
  bool operator==(const ChartDatumInfo&) const = default;
};
/// Describes a proposed visibility change from an interactive legend.
/// The chart does not mutate its snapshot; the application may accept or ignore the request.
struct ChartSeriesVisibilityRequest {
  /// Stable key of the series to update.
  std::string series_key;
  /// Proposed visibility, rather than a command to invert whatever state the application currently holds.
  bool visible = true;
  bool operator==(const ChartSeriesVisibilityRequest&) const = default;
};
/// Proposed visibility for a pie or polar sector.
struct ChartSliceVisibilityRequest {
  /// Stable slice key.
  std::string slice_key;
  /// Desired visibility after activation.
  bool visible = true;

  bool operator==(const ChartSliceVisibilityRequest&) const = default;
};

/// Controlled visible subranges of the full projected axes. Both intervals lie in [0, 1].
struct ChartViewport {
  /// Position or category axis before display reversal.
  ChartNumericDomain x;
  /// Value axis, including the corresponding fraction of any secondary scale.
  ChartNumericDomain y;

  bool operator==(const ChartViewport&) const = default;
};

/// Logical axis selection for a navigation gesture.
enum class ChartNavigationAxes {
  /// Disable this gesture.
  None,
  /// Position or category axis only.
  X,
  /// Value axis only.
  Y,
  /// Both axes.
  Both
};

/// Opt-in desktop wheel, drag, touch and trackpad gestures. The application accepts viewport requests.
struct ChartNavigationOptions {
  /// Axes scaled around the plot center for wheel input or the pinch centroid for touch and trackpads.
  ChartNavigationAxes zoom = ChartNavigationAxes::None;
  /// Axes translated by a drag or two-finger pan.
  ChartNavigationAxes pan = ChartNavigationAxes::None;

  bool operator==(const ChartNavigationOptions&) const = default;
};

/// Screen coordinates indicated by the cursor guides.
enum class ChartCrosshairMode {
  /// Vertical guide.
  X,
  /// Horizontal guide.
  Y,
  /// Both guides.
  Both
};

/// Noninteractive guides painted above the plot.
struct ChartCrosshairOptions {
  /// Show guides for the hover position or keyboard cursor.
  bool visible = false;
  /// Direction of visible guides.
  ChartCrosshairMode mode = ChartCrosshairMode::Both;
  /// Anchor to the closest visible observation instead of following the pointer.
  bool snap_to_data = true;
  /// Defaults to the axis line color.
  std::optional<Brush> stroke;
  /// Optional line width and dash pattern.
  std::optional<StrokeStyle> stroke_style;

  bool operator==(const ChartCrosshairOptions&) const = default;
};

/// Contains typed event keys registered through the chart's inherited View::On() API.
///
/// Events target the owning chart's current handler and do not bubble between chart instances.
/// Handlers run synchronously on the UI thread. Copy borrowed payloads if retaining them after the callback.
/// @code
/// XYChartData data({XYSeries("samples", "Samples", {{"a", 0.0, 1.0}, {"b", 1.0, 2.0}})});
/// const auto selected = UseState(std::optional<ChartDatumIdentity>{});
/// const auto hovered = UseState(std::optional<ChartDatumIdentity>{});
/// return LineChart(data)
///     .Selection(selected)
///     .On<ChartEvents::SelectionRequested>([selected](const ChartDatumInfo& info) {
///       selected = info.identity;
///     })
///     .On<ChartEvents::HoverChanged>([hovered](const std::optional<ChartDatumInfo>& info) {
///       hovered = info ? std::optional(info->identity) : std::nullopt;
///     });
/// @endcode
struct ChartEvents {
  /// Proposes a normalized viewport without mutating application state.
  struct ViewportRequested : Event<void(const ChartViewport&)> {};


  /// Requests a new snapshot through PieChartData::WithSliceVisible().
  struct SliceVisibilityRequested : Event<void(const ChartSliceVisibilityRequest&)> {};


  /// Requests selection after a successful primary activation, Enter/Space or semantic activation.
  /// The callback receives const ChartDatumInfo& and returns void; application State remains authoritative.
  /// Blank clicks and canceled/secondary/chorded pointer sequences do not emit a selection request.
  struct SelectionRequested : Event<void(const ChartDatumInfo&)> {};
  /// Reports a hover identity transition, not every pointer move over the same datum.
  /// The callback receives const std::optional<ChartDatumInfo>&; std::nullopt means no hovered datum.
  /// Touch interaction does not require or synthesize hover to select data.
  struct HoverChanged : Event<void(const std::optional<ChartDatumInfo>&)> {};
  /// Proposes an interactive legend's next visibility value.
  /// The callback receives const ChartSeriesVisibilityRequest& and returns void. Apply WithSeriesVisible()
  /// to application-owned data and supply the resulting snapshot to accept the request.
  struct SeriesVisibilityRequested : Event<void(const ChartSeriesVisibilityRequest&)> {};
};

/// Optional number alongside a slice legend entry.
enum class ChartLegendValue {
  /// Preserve the chart's default (percentage for pies, names for series).
  Auto,
  /// Show names alone.
  None,
  /// Append the original value.
  Raw,
  /// Append the share of visible slices.
  Percentage
};

/// Configures whether the series legend is shown, where it is placed and whether entries are actionable.
struct ChartLegendOptions {
  /// Whether to include the legend in layout; defaults to true, including for a single series.
  bool visible = true;
  /// Whether activating an entry emits ChartEvents::SeriesVisibilityRequested; defaults to true.
  /// Visibility still changes only when the application supplies an updated snapshot.
  bool interactive = true;
  /// Position outside the plotting surface; defaults to Bottom.
  ChartLegendPlacement placement = ChartLegendPlacement::Bottom;
  /// Value presentation for entries representing individual data.
  ChartLegendValue value = ChartLegendValue::Auto;
  bool operator==(const ChartLegendOptions&) const = default;
};
/// One resolved row of a shared tooltip.
struct ChartTooltipItem {
  /// Original observation.
  ChartDatumInfo datum;
  /// Localized series name.
  std::string series_label;
  /// Value formatted with this series' axis.
  std::string value_text;
};

/// Owns the datum and resolved display strings passed to a custom tooltip content factory.
/// No mounted node, geometry-cache reference or platform object is exposed to the factory.
struct ChartTooltipContext {
  /// Original actionable datum, including stable identity and any additional normalized fraction.
  ChartDatumInfo datum;
  /// Owning series label resolved in the chart's current resource environment.
  std::string series_label;
  /// Resolved category label or formatted numeric x value.
  std::string position_text;
  /// Formatted original y/value, with optional scatter magnitude and percent-stack percentage appended.
  /// Inspect datum.value when custom content needs independently formatted numeric fields.
  std::string value_text;
  /// Visible observations at the same category or exact x. Empty for individual popups.
  std::vector<ChartTooltipItem> items;
};

/// Produces informational popup content from const ChartTooltipContext& and returns a normal SDK View.
///
/// The context is borrowed during the factory call but owns its fields and may be copied into child factories.
/// Factories may run again as content or environment changes; do not depend on a particular invocation count.
/// Return informational content without nested interactive controls. Popup placement/lifetime belongs to the chart.
using ChartTooltipFactory = std::function<View(const ChartTooltipContext&)>;
/// Configures chart-owned anchored informational popups.
/// @code
/// ChartTooltipOptions tooltip{
///   .content = [](const ChartTooltipContext& context) {
///     return Column {
///       Text(context.series_label),
///       Text(context.position_text + ": " + context.value_text),
///     }.With(Padding(8.0F));
///   },
/// };
/// @endcode
struct ChartTooltipOptions {
  /// Whether hover or cursor interaction can display a tooltip; defaults to true.
  bool enabled = true;
  /// Optional custom content factory. Empty uses the chart's standard content and the SDK TooltipStyle.
  ChartTooltipFactory content;
  /// Include all visible series at the hovered x coordinate or category in the popup.
  bool shared = false;
};
/// Configures retained data-update animation without per-frame composition or State writes.
/// Stable keys match old/new data. Compatible mark topology interpolates; incompatible or clipped contours fade in.
/// SDK reduced-motion policy resolves animation immediately even when enabled is true.
struct ChartAnimationOptions {
  /// Whether eligible updates animate; disabled by default.
  bool enabled = false;
  /// SDK duration/easing specification; duration must be finite and nonnegative.
  /// The default is TweenSpec's 0.2-second EaseOut transition. A zero duration resolves immediately.
  TweenSpec update;
  bool operator==(const ChartAnimationOptions&) const = default;
};
/// Configures the chart surface's accessible summary and bounded virtual data children.
/// Detailed, exhaustive data-table access remains an application responsibility for large datasets.
struct ChartAccessibilityOptions {
  /// Literal or generated localized summary. Empty uses the visible actionable datum count or empty-data message.
  /// Representative scatter mode additionally identifies its display reduction in the generated semantic summary.
  StringVariant summary;
  /// Maximum virtual datum children in [1, 512], default 64; excludes ordinary title/legend Views.
  /// Controlled selection and keyboard cursor have priority within this budget. Invalid limits are rejected
  /// with std::invalid_argument when the chart is composed.
  std::size_t max_data_nodes = 64;
  bool operator==(const ChartAccessibilityOptions&) const = default;
};

/// Placement relative to a data mark or sector.
enum class ChartLabelPosition {
  /// Choose a position appropriate for the mark.
  Auto,
  /// Center the text on the mark.
  Center,
  /// Place the label inside a bar or sector.
  Inside,
  /// Place the label beyond the end or outer radius.
  Outside,
  /// Place the label above the mark.
  Above,
  /// Place the label below the mark.
  Below
};

/// Source of the default label text. A custom formatter always receives the original value.
enum class ChartLabelValue {
  /// Use percentages for pies and percentage stacks, original values elsewhere.
  Auto,
  /// Display the original number.
  Raw,
  /// Use a share where defined, otherwise retain the original number.
  Percentage
};

/// Controls value labels on Cartesian marks and pie slices. Both Views and ChartPainter use these options.
struct ChartDataLabelOptions {
  /// Enables labels where the available space permits. Hidden by default.
  bool visible = false;
  /// Formats the original numeric value, including for percentage stacks and pie slices.
  /// Returning an empty string hides that label. Without a formatter, percentage stacks and pies
  /// show percentages. Other charts use the value axis formatter or the default number format.
  ChartTickFormatter formatter;
  /// Overrides the entire label style. By default Cartesian labels inherit the axis text style,
  /// and pie labels use a size and contrast color derived from the slice.
  std::optional<TextStyle> text;
  /// Preferred mark-relative placement.
  ChartLabelPosition position = ChartLabelPosition::Auto;
  /// Text source when formatter is empty.
  ChartLabelValue value = ChartLabelValue::Auto;
  /// Suppress labels that collide with an earlier label.
  bool avoid_overlap = true;
  /// Connect outside sector labels to their source.
  bool leader_lines = false;
};

/// A least-squares line fitted to all nonmissing original values of one visible series.
struct ChartTrendline {
  /// Stable source series key.
  std::string series_key;
  /// Defaults to the source series stroke.
  std::optional<Brush> stroke;
  /// Defaults to a dashed line.
  std::optional<StrokeStyle> stroke_style;
  /// Optional annotation at the last fitted point.
  StringVariant label;

  bool operator==(const ChartTrendline&) const = default;
};

/// A trailing arithmetic mean. Missing observations restart the window.
struct ChartMovingAverage {
  /// Stable source series key. Scatter samples are ordered by x.
  std::string series_key;
  /// Number of consecutive samples required for each mean. Must be positive.
  std::size_t window = 3;
  /// Defaults to the source series stroke.
  std::optional<Brush> stroke;
  /// Optional line width, joins and dash pattern.
  std::optional<StrokeStyle> stroke_style;
  /// Optional annotation at the last complete window.
  StringVariant label;

  bool operator==(const ChartMovingAverage&) const = default;
};

/// Logical axis roles, independent of horizontal bar orientation.
enum class ChartReferenceAxis {
  /// Numeric position axis.
  X,
  /// Primary value axis.
  Y,
  /// Secondary value axis of a ComboChart.
  SecondaryY
};

/// A constant threshold on a numeric or time scale.
struct ChartReferenceLine {
  /// Axis providing the coordinate.
  ChartReferenceAxis axis = ChartReferenceAxis::Y;
  /// Finite position in data units.
  double value = 0.0;
  /// Optional annotation along the line.
  StringVariant label;
  /// Defaults to the axis line color.
  std::optional<Brush> stroke;
  /// Optional line width and dash pattern.
  std::optional<StrokeStyle> stroke_style;

  bool operator==(const ChartReferenceLine&) const = default;
};

/// A shaded interval behind the data, clipped to the current plot.
struct ChartReferenceBand {
  /// Axis providing the interval.
  ChartReferenceAxis axis = ChartReferenceAxis::Y;
  /// Strictly increasing endpoints in data units.
  ChartNumericDomain range;
  /// Optional annotation inside the band.
  StringVariant label;
  /// Defaults to the theme grid color.
  std::optional<Brush> fill;

  bool operator==(const ChartReferenceBand&) const = default;
};

/// Static analytical or reference decoration. Overlays never expand the data domain.
using ChartOverlay = std::variant<ChartTrendline, ChartMovingAverage, ChartReferenceLine, ChartReferenceBand>;

/// Describes a line chart for LineChart or ChartPainter. Keyed styles override the chart-wide style.
/// An unset x_axis follows the data type, including when the snapshot is replaced.
struct LineChartSpec {
  /// Numeric samples or categories in display order. Defaults to an empty numeric snapshot.
  std::variant<XYChartData, CategoryChartData> data;
  /// Title above the chart. Empty text reserves no title space.
  StringVariant title;
  /// Horizontal scale. Unset selects a linear axis for XYChartData or a category axis for CategoryChartData.
  std::optional<ChartAxis> x_axis;
  /// Linear value axis. Its automatic domain follows the visible samples.
  ChartAxis y_axis = ChartAxis::Linear();
  /// How adjacent samples are connected. Missing values break the contour.
  ChartInterpolation interpolation = ChartInterpolation::Linear;
  /// Display reduction for numeric samples. Category data keeps its declared positions.
  ChartSampling sampling = ChartSampling::Auto;
  /// Chart-wide overrides applied over ChartTheme::common. Interaction styling affects only the View.
  ChartStyle appearance;
  /// Stroke and marker overrides applied to all series over ChartTheme::line.
  LineChartStyle style;
  /// Overrides by stable series key, applied after style. Every key must exist in data.
  std::unordered_map<std::string, LineChartStyle> series_styles;
  /// Series legend visibility and placement. Only the View handles interactive legend entries.
  ChartLegendOptions legend;
  /// Optional labels for the plotted ordinates, hidden by default.
  ChartDataLabelOptions data_labels;
  /// Decorations in declaration order, using the same scale and clip as the data.
  std::vector<ChartOverlay> overlays;
  /// Normalized portion of the full axes visible on screen and in offscreen output.
  ChartViewport viewport;
};

/// Describes an area chart for AreaChart or ChartPainter. An unset x_axis follows the data type.
/// Stacked areas require a zero baseline and linear or step interpolation.
struct AreaChartSpec {
  /// Numeric samples or categories in display order. Defaults to an empty numeric snapshot.
  std::variant<XYChartData, CategoryChartData> data;
  /// Title above the chart. Empty text reserves no title space.
  StringVariant title;
  /// Horizontal scale. Unset selects a linear axis for XYChartData or a category axis for CategoryChartData.
  std::optional<ChartAxis> x_axis;
  /// Linear value axis. Automatic bounds include zero by default.
  ChartAxis y_axis = ChartAxis::Linear().IncludeZero();
  /// Stacked numeric series require a shared x grid. Percentage stacks require nonnegative values.
  AreaMode mode = AreaMode::Unstacked;
  /// Finite lower boundary for unstacked areas. Stacked areas require zero.
  double baseline = 0.0;
  /// Boundary interpolation. Stacks support linear and step interpolation.
  ChartInterpolation interpolation = ChartInterpolation::Linear;
  /// Display reduction for numeric samples. Category data keeps its declared positions.
  ChartSampling sampling = ChartSampling::Auto;
  /// Chart-wide overrides applied over ChartTheme::common. Interaction styling affects only the View.
  ChartStyle appearance;
  /// Fill, boundary and marker overrides applied to all series over ChartTheme::area.
  AreaChartStyle style;
  /// Overrides by stable series key, applied after style. Every key must exist in data.
  std::unordered_map<std::string, AreaChartStyle> series_styles;
  /// Series legend visibility and placement. Only the View handles interactive legend entries.
  ChartLegendOptions legend;
  /// Optional labels at the upper edge of each area, hidden by default.
  ChartDataLabelOptions data_labels;
  /// Decorations in declaration order, using the same scale and clip as the data.
  std::vector<ChartOverlay> overlays;
  /// Normalized portion of the full axes visible on screen and in offscreen output.
  ChartViewport viewport;
};

/// Describes a bar chart for BarChart or ChartPainter. Axis roles stay the same in either orientation.
struct BarChartSpec {
  /// Ordered categories and the series that contribute bars or stack segments.
  CategoryChartData data{};
  /// Title above the chart. Empty text reserves no title space.
  StringVariant title;
  /// Category scale using the order and labels in data.
  ChartAxis category_axis = ChartAxis::Category();
  /// Linear scale for bar lengths. Automatic bounds include zero by default.
  ChartAxis value_axis = ChartAxis::Linear().IncludeZero();
  /// Grouping or stacking policy. Percentage stacks require nonnegative values.
  BarMode mode = BarMode::Grouped;
  /// Direction of bar growth. Horizontal bars place the category axis on the left.
  ChartOrientation orientation = ChartOrientation::Vertical;
  /// Chart-wide overrides applied over ChartTheme::common. Interaction styling affects only the View.
  ChartStyle appearance;
  /// Fill, outline and corner overrides applied to all series over ChartTheme::bar.
  BarChartStyle style;
  /// Overrides by stable series key, applied after style. Every key must exist in data.
  std::unordered_map<std::string, BarChartStyle> series_styles;
  /// Series legend visibility and placement. Only the View handles interactive legend entries.
  ChartLegendOptions legend;
  /// Optional labels for individual bars or stack segments, hidden by default.
  ChartDataLabelOptions data_labels;
  /// Decorations in declaration order, using the same scale and clip as the data.
  std::vector<ChartOverlay> overlays;
  /// Normalized portion of the full axes visible on screen and in offscreen output.
  ChartViewport viewport;
};

/// Describes a scatter or bubble chart for ScatterChart or ChartPainter.
struct ScatterChartSpec {
  /// Unordered numeric points with optional magnitudes for bubble sizing.
  ScatterChartData data{};
  /// Title above the chart. Empty text reserves no title space.
  StringVariant title;
  /// Linear scale for horizontal coordinates.
  ChartAxis x_axis = ChartAxis::Linear();
  /// Linear scale for vertical coordinates.
  ChartAxis y_axis = ChartAxis::Linear();
  /// Maps magnitudes to marker areas in square DIPs. Points without a magnitude use the marker style.
  ScatterSizeScale size_scale;
  /// Draws every visible point by default. Representative sampling reduces dense groups on screen.
  ScatterSampling sampling = ScatterSampling::Exact;
  /// Chart-wide overrides applied over ChartTheme::common. Interaction styling affects only the View.
  ChartStyle appearance;
  /// Marker overrides applied to all series over ChartTheme::scatter.
  ScatterChartStyle style;
  /// Overrides by stable series key, applied after style. Every key must exist in data.
  std::unordered_map<std::string, ScatterChartStyle> series_styles;
  /// Series legend visibility and placement. Only the View handles interactive legend entries.
  ChartLegendOptions legend;
  /// Optional labels for the y values of displayed points, hidden by default.
  ChartDataLabelOptions data_labels;
  /// Decorations in declaration order, using the same scale and clip as the data.
  std::vector<ChartOverlay> overlays;
  /// Normalized portion of the full axes visible on screen and in offscreen output.
  ChartViewport viewport;
};

/// Selects the independently scaled value axis of a combination series.
enum class ChartAxisBinding {
  /// Left value axis.
  Primary,
  /// Right value axis, created automatically when needed.
  Secondary
};

/// Per-series line configuration in a ComboChart.
struct LineSeriesOptions {
  /// Value axis used for projection and formatting.
  ChartAxisBinding axis = ChartAxisBinding::Primary;
  /// Path between adjacent nonmissing values.
  ChartInterpolation interpolation = ChartInterpolation::Linear;
  /// Overrides the line theme.
  LineChartStyle style;
};

/// Per-series column configuration in a ComboChart.
struct BarSeriesOptions {
  /// Columns stack only with columns bound to this axis.
  ChartAxisBinding axis = ChartAxisBinding::Primary;
  /// Overrides the bar theme.
  BarChartStyle style;
};

/// Per-series filled area configuration in a ComboChart.
struct AreaSeriesOptions {
  /// Areas stack only with areas bound to this axis.
  ChartAxisBinding axis = ChartAxisBinding::Primary;
  /// Stacked areas support linear and step interpolation.
  ChartInterpolation interpolation = ChartInterpolation::Linear;
  /// Lower boundary of independent areas. Stacks require zero.
  double baseline = 0.0;
  /// Overrides the area theme.
  AreaChartStyle style;
};

/// Selects a series representation and its matching style.
using ComboSeriesOptions = std::variant<LineSeriesOptions, BarSeriesOptions, AreaSeriesOptions>;

/// Shares category centers across columns, lines and areas, with an optional second value scale.
struct ComboChartSpec {
  /// Series in legend order.
  CategoryChartData data{};
  /// Optional chart heading.
  StringVariant title;
  /// Category labels follow the snapshot.
  ChartAxis x_axis = ChartAxis::Category();
  /// Left value scale.
  ChartAxis y_axis = ChartAxis::Linear();
  /// Right value scale. Unset uses a linear axis without duplicate grid lines when needed.
  std::optional<ChartAxis> secondary_y_axis;
  /// Grouping applied independently on each value axis.
  BarMode bar_mode = BarMode::Grouped;
  /// Stacking applied independently on each value axis.
  AreaMode area_mode = AreaMode::Unstacked;
  /// Stable series keys mapped to overrides. Unspecified series use primary-axis lines.
  std::unordered_map<std::string, ComboSeriesOptions> series;
  /// Shared axis, title and background overrides.
  ChartStyle appearance;
  /// Series legend placement and interaction.
  ChartLegendOptions legend;
  /// Labels for all visible series.
  ChartDataLabelOptions data_labels;
  /// Decorations in declaration order, using the same scale and clip as the data.
  std::vector<ChartOverlay> overlays;
  /// Normalized portion of the full axes visible on screen and in offscreen output.
  ChartViewport viewport;
};

/// Describes a pie or donut for PieChart or ChartPainter. Only the chart-wide style controls geometry.
/// Slice overrides are keyed by PieDatum::key. The optional legend is informational.
struct PieChartSpec {
  /// Nonnegative values in slice order. An all-zero snapshot uses equal slices with zero shares.
  PieChartData data{};
  /// Title above the chart. Empty text reserves no title space.
  StringVariant title;
  /// Title, legend and plot background overrides applied over ChartTheme::common.
  ChartStyle appearance;
  /// Chart-wide geometry, fill and outline overrides applied over ChartTheme::pie.
  PieChartStyle style;
  /// Fill and outline overrides by existing datum key. Per-slice geometry overrides are invalid.
  std::unordered_map<std::string, PieChartStyle> slice_styles;
  /// Informational slice legend, hidden by default. The interactive flag has no effect.
  ChartLegendOptions legend{.visible = false, .interactive = false, .placement = ChartLegendPlacement::End};
  /// Optional labels inside slices with enough room. The default format shows rounded percentages.
  ChartDataLabelOptions data_labels;
  /// Initial angle measured clockwise from the positive x direction, in degrees.
  float start_angle = -90.0F;
};

/// Multiple series on shared radial spokes. An absent sample leaves a gap in the outline.
struct RadarChartSpec {
  /// Ordered categories define the dimensions around the circle.
  CategoryChartData data{};
  /// Optional heading.
  StringVariant title;
  /// Shared numeric scale from center to edge.
  ChartAxis radius_axis = ChartAxis::Linear().IncludeZero();
  /// Shape of concentric grid rings.
  RadarGridShape grid_shape = RadarGridShape::Polygon;
  /// Clockwise angle of the first spoke from positive x, in degrees.
  float start_angle = -90.0F;
  /// Shared background, grid and typography.
  ChartStyle appearance;
  /// Common polygon appearance.
  RadarChartStyle style;
  /// Overrides by stable series key.
  std::unordered_map<std::string, RadarChartStyle> series_styles;
  /// Series visibility and placement.
  ChartLegendOptions legend;
  /// Optional labels next to vertices.
  ChartDataLabelOptions data_labels;
};

/// Equal-angle sectors scaled by a nonnegative numeric value.
struct PolarAreaChartSpec {
  /// Stable slice keys, labels and nonnegative values.
  PieChartData data{};
  /// Optional chart heading.
  StringVariant title;
  /// Linear radius scale. Values are clipped to its domain.
  ChartAxis radius_axis = ChartAxis::Linear().IncludeZero();
  /// Mapping of a normalized value to sector radius.
  PolarAreaScale scale = PolarAreaScale::Area;
  /// Clockwise angle from the positive x direction, in degrees.
  float start_angle = -90.0F;
  /// Background, grid, legend and heading overrides.
  ChartStyle appearance;
  /// Common sector paint.
  PolarAreaChartStyle style;
  /// Overrides by stable slice key.
  std::unordered_map<std::string, PolarAreaChartStyle> slice_styles;
  /// Slice legend options.
  ChartLegendOptions legend;
  /// Per-sector labels. Defaults to raw values when enabled.
  ChartDataLabelOptions data_labels;
};

/// Signed floating bars with computed subtotals and optional balance connectors.
struct WaterfallChartSpec {
  /// Ordered steps and precomputed balances.
  WaterfallChartData data{};
  /// Optional heading.
  StringVariant title;
  /// Step label axis.
  ChartAxis category_axis = ChartAxis::Category();
  /// Running balance scale.
  ChartAxis value_axis = ChartAxis::Linear().IncludeZero();
  /// Direction in which amounts extend.
  ChartOrientation orientation = ChartOrientation::Vertical;
  /// Connect the end of each bar to the next step.
  bool connectors = true;
  /// Common chart appearance.
  ChartStyle appearance;
  /// Independent paint for changes and totals.
  WaterfallChartStyle style;
  /// Change or summary amounts shown on each step.
  ChartDataLabelOptions data_labels;
  /// Reference lines and ranges on the value scale.
  std::vector<ChartOverlay> overlays;
  /// Normalized portion of the full axes visible on screen and in offscreen output.
  ChartViewport viewport;
};

/// Variable-width bars with either absolute or normalized heights.
struct HistogramChartSpec {
  /// Precomputed bins.
  HistogramChartData data{};
  /// Optional heading.
  StringVariant title;
  /// Horizontal axis in sample units.
  ChartAxis x_axis = ChartAxis::Linear();
  /// Vertical amount scale.
  ChartAxis y_axis = ChartAxis::Linear().IncludeZero();
  /// Interpretation of displayed heights.
  HistogramMode mode = HistogramMode::Count;
  /// Common background and axes.
  ChartStyle appearance;
  /// Adjacent bars use square corners by default.
  BarChartStyle style;
  /// Labels for bin amounts.
  ChartDataLabelOptions data_labels;
  /// Reference lines or bands on the sample and amount axes.
  std::vector<ChartOverlay> overlays;
  /// Normalized portion of the full axes visible on screen and in offscreen output.
  ChartViewport viewport;
};

/// Two category axes and a continuous color scale over sparse measurements.
struct HeatmapChartSpec {
  /// Row and column keys plus populated cells.
  HeatmapChartData data{};
  /// Optional chart heading.
  StringVariant title;
  /// Vertical categories. The first row is at the top by default.
  ChartAxis row_axis = ChartAxis::Category();
  /// Horizontal categories.
  ChartAxis column_axis = ChartAxis::Category();
  /// Color mapping independent of viewport.
  ChartColorScale color_scale;
  /// Shared axis and text styling.
  ChartStyle appearance;
  /// Per-cell spacing and rounding.
  HeatmapChartStyle style;
  /// Continuous, informational color ramp.
  ChartLegendOptions legend{.interactive = false};
  /// Labels centered on the cells.
  ChartDataLabelOptions data_labels;
  /// Normalized portion of the full axes visible on screen and in offscreen output.
  ChartViewport viewport;
};

/// Supplies the drawing environment for one ChartPainter::Paint() call.
/// The painter borrows the optional text measurer only for the duration of the call.
struct ChartPaintOptions {
  /// Optional base SDK theme; unset uses the default light ThemeSpec.
  std::optional<ThemeSpec> theme;
  /// Optional chart-wide visual overrides and palette, matching Environment<ChartTheme>.
  ChartTheme chart_theme;
  /// Logical layout scale factor; must be finite and positive (defaults to 1.0).
  /// Values other than 1.0 lay out the chart in (bounds.width / scale, bounds.height / scale)
  /// and scale into bounds via PaintContext::PushTransform(), preserving proportions across
  /// thumbnails, zoomed document canvases, and print DPIs.
  float scale = 1.0F;
  /// Borrowed measurer for title, legend and Cartesian text layout. A null pointer selects
  /// deterministic estimates. Pie slice labels always use estimated metrics.
  TextMeasurer* text_measurer = nullptr;
  /// Text shaping hints (locale and base direction).
  TextShapingOptions shaping;
  /// Text for an empty Cartesian plot. An empty string selects "No data". Pies use a neutral shape.
  std::string empty_text;
};

namespace charts_detail {
/// Supplies the common fluent API inherited by Cartesian chart components.
///
/// Construct LineChart, AreaChart, BarChart or ScatterChart rather than this implementation base. Fluent methods
/// return the concrete component and preserve independent declaration values; they do not mutate mounted state.
/// @tparam Derived The concrete chart View type whose fluent return type is preserved.
template <class Derived> class ChartComponent : public View {
public:
  /// Sets a chart title rendered as an ordinary SDK Text View outside the plotting surface.
  /// @param value Literal text or a generated localized resource; empty hides the title and its layout space.
  /// @return The concrete chart declaration with the new title.
  Derived Title(StringVariant value) &&;

  /// Supplies the authoritative selected datum identity without changing data or emitting an event.
  /// @param value Stable identity to highlight, or std::nullopt for no controlled selection.
  /// @return The updated chart declaration. Missing, hidden or out-of-domain identities are not highlighted.
  /// @note SelectionRequested only proposes a change. The application must supply a new value to accept it.
  /// The transient keyboard cursor and hover remain separate from this controlled value.
  Derived Selection(std::optional<ChartDatumIdentity> value) &&;

  /// Overrides shared decoration for this chart without changing its data-mark styles.
  /// @param value Chart-wide overrides; unset fields inherit from ChartTheme and SDK ThemeSpec.
  /// @return The updated chart declaration with the supplied appearance override set.
  /// @throws std::invalid_argument during composition if a resolved style dimension is invalid.
  /// @see ChartStyle
  Derived Appearance(ChartStyle value) &&;

  /// Configures the ordinary View-based series legend.
  /// @param value Visibility, interaction and placement policy; replaces the previous legend options.
  /// @return The updated chart declaration.
  /// @see ChartLegendOptions, ChartEvents::SeriesVisibilityRequested
  Derived Legend(ChartLegendOptions value) && requires (!std::is_same_v<Derived, WaterfallChart> && !std::is_same_v<Derived, HistogramChart>);

  /// Configures anchored informational content for hover and cursor interaction.
  /// @param value Enablement and optional custom factory; an empty factory uses the standard tooltip.
  /// @return The updated chart declaration, retaining the options for the chart's composition lifetime.
  /// @see ChartTooltipOptions, ChartTooltipContext
  Derived Tooltip(ChartTooltipOptions value) &&;

  /// Configures optional keyed data-update animation driven by retained frame callbacks.
  /// @param value Enablement and SDK TweenSpec; reduced-motion policy remains authoritative.
  /// @return The updated chart declaration.
  /// @throws std::invalid_argument during composition if the duration is negative or nonfinite.
  /// @see ChartAnimationOptions
  Derived Animation(ChartAnimationOptions value) &&;

  /// Configures the chart surface's summary and bounded virtual datum semantics.
  /// @param value Summary text and virtual-child budget, independent of ordinary title/legend semantics.
  /// @return The updated chart declaration.
  /// @throws std::invalid_argument during composition if max_data_nodes is outside [1, 512].
  /// @see ChartAccessibilityOptions
  Derived Accessibility(ChartAccessibilityOptions value) &&;

  /// Configures optional value labels drawn near plotted bars, points, or bubbles.
  /// @param value Visibility, optional value formatter, and optional text style.
  /// @return The updated chart declaration.
  /// @see ChartDataLabelOptions
  Derived DataLabels(ChartDataLabelOptions value) &&;

  /// Selects the normalized visible range.
  Derived Viewport(ChartViewport value) && requires (!std::is_same_v<Derived, RadarChart>);

  /// Enables gestures that emit ChartEvents::ViewportRequested.
  Derived Navigation(ChartNavigationOptions value) && requires (!std::is_same_v<Derived, RadarChart>);

  /// Sets the foreground cursor guides.
  Derived Crosshair(ChartCrosshairOptions value) && requires (!std::is_same_v<Derived, RadarChart>);

  /// Adds one static decoration without changing the data snapshot or axis domain.
  Derived Overlay(ChartOverlay value) && requires (!std::is_same_v<Derived, RadarChart> && !std::is_same_v<Derived, HeatmapChart>);
protected:
  explicit ChartComponent(std::shared_ptr<const ViewConfig> config);

  /// Applies a library-internal edit to a copied configuration and rebuilds the deferred declaration.
  /// @tparam Function A callable accepting the library's mutable ViewConfig reference.
  /// @param function Synchronous edit applied only to this declaration's new configuration value.
  /// @return The updated concrete chart declaration, consuming the current fluent value.
  template <class Function> Derived Change(Function&& function);
private:
  /// Immutable configuration captured by this deferred View declaration.
  std::shared_ptr<const ViewConfig> config_;
};
} // namespace charts_detail

/// Displays numeric or categorical line series on one retained Cartesian plotting surface.
///
/// XYChartData uses strictly increasing numeric x values; CategoryChartData uses declared category order.
/// Missing ordinates/categories split contours. Defaults are linear interpolation, automatic numeric sampling
/// and hidden point markers. Data, selection and visibility remain application-controlled.
/// @code
/// XYChartData data({XYSeries("load", "Load", {{"a", 0.0, 2.0}, {"b", 1.0, 4.0}, {"c", 2.0, 3.0}})});
/// return LineChart(data)
///     .Title("Load over time")
///     .Interpolation(ChartInterpolation::Monotone)
///     .XAxis(ChartAxis::Linear().Title("Time"))
///     .YAxis(ChartAxis::Linear().IncludeZero())
///     .Style({.marker = {.visible = true}})
///     .With(Frame{.height = 300.0F});
/// @endcode
class LineChart final : public charts_detail::ChartComponent<LineChart> {
public:
  explicit LineChart(XYChartData data);

  explicit LineChart(CategoryChartData data);

  /// Creates a line chart View from a snapshot of the supplied specification.
  /// @param spec Initial data and styling. Subsequent fluent calls override only this declaration.
  explicit LineChart(LineChartSpec spec);

  /// Configures the horizontal axis without replacing the source snapshot.
  /// @param value A numeric or time axis for XYChartData or a category axis for CategoryChartData.
  /// @return The updated line-chart declaration.
  /// @throws std::invalid_argument during composition if the scale does not match the snapshot type.
  LineChart XAxis(ChartAxis value) &&;

  /// Configures the numeric value axis.
  /// @param value A linear axis, including optional range, ticks, formatter and title.
  /// @return The updated line-chart declaration.
  /// @throws std::invalid_argument during composition if value is categorical.
  LineChart YAxis(ChartAxis value) &&;

  /// Selects how consecutive nonmissing points are connected.
  /// @param value Linear, monotone, step-before or step-after interpolation; defaults to Linear.
  /// @return The updated line-chart declaration.
  LineChart Interpolation(ChartInterpolation value) &&;

  /// Selects presentation sampling without aggregating or changing original values.
  /// @param value None or Auto; applies to numeric data, while category samples remain unaggregated.
  /// @return The updated line-chart declaration. Selected and cursor data retain their original identity.
  LineChart Sampling(ChartSampling value) &&;

  /// Overrides the default stroke and marker appearance for all series in this chart.
  /// @param value Override fields layered over ChartTheme::line; unset fields inherit.
  /// @return The updated line-chart declaration; keyed SeriesStyle() overrides still take precedence.
  LineChart Style(LineChartStyle value) &&;

  /// Overrides the appearance of one series, without copying that series' samples.
  /// @param key Stable key of a series present in the snapshot, including a currently hidden series.
  /// @param value Override fields layered over this chart's default line style; replaces a prior override for key.
  /// @return The updated line-chart declaration.
  /// @throws std::invalid_argument during composition if key is unknown or a resolved style is invalid.
  LineChart SeriesStyle(std::string key, LineChartStyle value) &&;
};

/// Displays baseline-filled, stacked or percent-stacked areas from numeric or categorical series.
///
/// Defaults are an independent zero baseline, linear interpolation and automatic numeric sampling. Numeric
/// stacks require identical x grids across visible series; category stacks align to the common category table.
/// Missing members break the entire stack at that position. Positive and negative stacks accumulate separately.
/// @code
/// CategoryChartData data({{"q1", "Q1"}, {"q2", "Q2"}}, {
///   CategorySeries("direct", "Direct", {{"q1", "q1", 20.0}, {"q2", "q2", 30.0}}),
///   CategorySeries("partner", "Partner", {{"q1", "q1", 10.0}, {"q2", "q2", 25.0}}),
/// });
/// return AreaChart(data)
///     .Title("Revenue mix")
///     .Mode(AreaMode::PercentStacked)
///     .Interpolation(ChartInterpolation::StepAfter)
///     .With(Frame{.height = 300.0F});
/// @endcode
class AreaChart final : public charts_detail::ChartComponent<AreaChart> {
public:
  explicit AreaChart(XYChartData data);

  explicit AreaChart(CategoryChartData data);

  /// Creates an area chart View from a snapshot of the supplied specification.
  /// @param spec Initial data and styling. Subsequent fluent calls override only this declaration.
  explicit AreaChart(AreaChartSpec spec);

  /// Configures the horizontal coordinate or category axis.
  /// @param value A numeric or time axis for XYChartData or a category axis for CategoryChartData.
  /// @return The updated area-chart declaration.
  /// @throws std::invalid_argument during composition if the scale does not match the snapshot type.
  AreaChart XAxis(ChartAxis value) &&;

  /// Configures the numeric value axis used by the displayed area boundaries.
  /// @param value A linear axis. Without an explicit domain, percent stacks use [0, 1].
  /// @return The updated area-chart declaration.
  /// @throws std::invalid_argument during composition if value is categorical.
  AreaChart YAxis(ChartAxis value) &&;

  /// Selects independent baseline fills, signed stacking or percentage stacking.
  /// @param value Area mode; defaults to Unstacked. PercentStacked requires nonnegative visible values.
  /// @return The updated area-chart declaration. Original event values are never replaced by stack totals.
  /// @throws std::invalid_argument during composition for incompatible grids, baseline/interpolation settings,
  /// negative percentage values or nonfinite stack accumulation.
  AreaChart Mode(AreaMode value) &&;

  /// Sets the reference value to which each unstacked area is filled.
  /// @param value Finite baseline in data units; defaults to zero. Stacked modes require zero.
  /// @return The updated area-chart declaration.
  /// @throws std::invalid_argument during composition if value is nonfinite or nonzero in a stacked mode.
  AreaChart Baseline(double value) &&;

  /// Selects interpolation for the area's upper boundary and step-compatible stack boundaries.
  /// @param value Linear, monotone or a step mode. Monotone is supported only for Unstacked areas.
  /// @return The updated area-chart declaration.
  /// @throws std::invalid_argument during composition if Monotone is combined with a stacked mode.
  AreaChart Interpolation(ChartInterpolation value) &&;

  /// Selects numeric area sampling while retaining shared x positions across stacks.
  /// @param value None or Auto; category data is not automatically decimated.
  /// @return The updated area-chart declaration. Sampling affects presentation, not original values or keys.
  AreaChart Sampling(ChartSampling value) &&;

  /// Overrides default fill, boundary stroke and marker appearance for every series.
  /// @param value Override fields layered over ChartTheme::area; unset fields inherit.
  /// @return The updated area-chart declaration; keyed SeriesStyle() overrides take precedence.
  AreaChart Style(AreaChartStyle value) &&;

  /// Overrides one series' fill, boundary stroke and markers.
  /// @param key Stable key of a series present in the snapshot, including a currently hidden series.
  /// @param value Override fields layered over the default area style; replaces a prior override for key.
  /// @return The updated area-chart declaration.
  /// @throws std::invalid_argument during composition if key is unknown or a resolved style is invalid.
  AreaChart SeriesStyle(std::string key, AreaChartStyle value) &&;
};

/// Displays vertical columns or horizontal bars from category/value series.
///
/// The default is vertical grouping with a zero baseline. Hidden series reflow grouped slots; missing data
/// leaves its visible series' slot empty. Stacks accumulate positive and negative values independently.
/// CategoryAxis() and ValueAxis() keep their meaning when Orientation() changes.
/// @code
/// static const CategoryChartData initial({{"a", "Product A"}, {"b", "Product B"}}, {
///   CategorySeries("sales", "Sales", {{"a-sales", "a", 24.0}, {"b-sales", "b", 36.0}}),
///   CategorySeries("returns", "Returns", {{"a-returns", "a", -3.0}, {"b-returns", "b", -4.0}}),
/// });
/// const auto data = UseState(initial);
/// return BarChart(data)
///     .Orientation(ChartOrientation::Horizontal)
///     .Mode(BarMode::Stacked)
///     .ValueAxis(ChartAxis::Linear().IncludeZero().Title("Units"))
///     .On<ChartEvents::SeriesVisibilityRequested>([data](const ChartSeriesVisibilityRequest& request) {
///       data = data->WithSeriesVisible(request.series_key, request.visible);
///     })
///     .With(Frame{.height = 300.0F});
/// @endcode
class BarChart final : public charts_detail::ChartComponent<BarChart> {
public:
  explicit BarChart(CategoryChartData data);

  /// Creates a bar chart View from a snapshot of the supplied specification.
  /// @param spec Initial data and styling. Subsequent fluent calls override only this declaration.
  explicit BarChart(BarChartSpec spec);

  /// Configures the axis that locates categories, regardless of screen orientation.
  /// @param value A category axis using the snapshot's category table and labels.
  /// @return The updated bar-chart declaration.
  /// @throws std::invalid_argument during composition if value is linear.
  BarChart CategoryAxis(ChartAxis value) &&;

  /// Configures the numeric axis along which columns/bars extend.
  /// @param value A linear axis. An explicit domain limits display without relocating the original zero baseline.
  /// @return The updated bar-chart declaration.
  /// @throws std::invalid_argument during composition if value is categorical.
  BarChart ValueAxis(ChartAxis value) &&;

  /// Selects side-by-side grouping, signed stacking or percentage stacking.
  /// @param value Bar mode; defaults to Grouped. PercentStacked requires nonnegative visible values.
  /// @return The updated bar-chart declaration; percentage event payloads retain original business values.
  /// @throws std::invalid_argument during composition for negative percentage values or stack overflow.
  BarChart Mode(BarMode value) &&;

  /// Changes the screen direction of the value axis without changing category order or data identity.
  /// @param value Vertical columns or Horizontal bars; defaults to Vertical.
  /// @return The updated bar-chart declaration.
  BarChart Orientation(ChartOrientation value) &&;

  /// Overrides default segment fill, outline and exposed-end rounding for all series.
  /// @param value Override fields layered over ChartTheme::bar; unset fields inherit.
  /// @return The updated bar-chart declaration; keyed SeriesStyle() overrides take precedence.
  BarChart Style(BarChartStyle value) &&;

  /// Overrides segment appearance for a single series without changing its data.
  /// @param key Stable key of a series present in the snapshot, including a currently hidden series.
  /// @param value Override fields layered over the default bar style; replaces a prior override for key.
  /// @return The updated bar-chart declaration.
  /// @throws std::invalid_argument during composition if key is unknown or a resolved style is invalid.
  BarChart SeriesStyle(std::string key, BarChartStyle value) &&;
};

/// Displays unordered numeric data as fixed-area scatter markers or magnitude-scaled bubbles.
///
/// Both axes default to linear scales. Exact presentation is the default; representative reduction is opt-in and never
/// aggregates the original values. Magnitudes are mapped to area using SizeScale(), not to marker radius.
/// @code
/// ScatterChartData data({ScatterSeries("cities", "Cities", {
///   {"alpha", 3.0, 7.0, 120.0}, {"beta", 1.0, 5.0, 80.0}, {"gamma", 6.0, 2.0, 40.0},
/// })});
/// return ScatterChart(data)
///     .Title("Cities")
///     .XAxis(ChartAxis::Linear().Title("Growth"))
///     .YAxis(ChartAxis::Linear().Title("Revenue"))
///     .SizeScale({.min_area = 24.0F, .max_area = 600.0F})
///     .Style({.marker = {.shape = ChartMarkerShape::Circle}})
///     .With(Frame{.height = 320.0F});
/// @endcode
class ScatterChart final : public charts_detail::ChartComponent<ScatterChart> {
public:
  explicit ScatterChart(ScatterChartData data);

  /// Creates a scatter or bubble chart View from a snapshot of the supplied specification.
  /// @param spec Initial data and styling. Subsequent fluent calls override only this declaration.
  explicit ScatterChart(ScatterChartSpec spec);

  /// Configures the numeric horizontal axis.
  /// @param value A numeric or time axis with optional domain, ticks, formatter and title.
  /// @return The updated scatter-chart declaration.
  /// @throws std::invalid_argument during composition if value is categorical.
  ScatterChart XAxis(ChartAxis value) &&;

  /// Configures the numeric vertical axis.
  /// @param value A numeric or time axis with optional domain, ticks, formatter and title.
  /// @return The updated scatter-chart declaration.
  /// @throws std::invalid_argument during composition if value is categorical.
  ScatterChart YAxis(ChartAxis value) &&;

  /// Configures the shared magnitude-to-area mapping for bubble data across visible series.
  /// @param value Optional magnitude domain and finite, nonnegative, nondecreasing area bounds in DIP squared.
  /// @return The updated scatter-chart declaration; data without magnitude keeps its fixed marker area.
  /// @throws std::invalid_argument during composition if the explicit domain or area range is invalid.
  ScatterChart SizeScale(ScatterSizeScale value) &&;

  /// Selects exact markers or representative screen-space sampling.
  /// @param value Exact or Representative; defaults to Exact.
  /// @return The updated scatter-chart declaration. Original identity/values and keyboard data remain available.
  ScatterChart Sampling(ScatterSampling value) &&;

  /// Overrides the default marker appearance for all scatter series.
  /// @param value Marker overrides layered over ChartTheme::scatter; unset fields inherit.
  /// @return The updated scatter-chart declaration; keyed SeriesStyle() overrides take precedence.
  ScatterChart Style(ScatterChartStyle value) &&;

  /// Overrides the marker appearance of one scatter series.
  /// @param key Stable key of a series present in the snapshot, including a currently hidden series.
  /// @param value Override fields layered over the default scatter style; replaces a prior override for key.
  /// @return The updated scatter-chart declaration.
  /// @throws std::invalid_argument during composition if key is unknown or a resolved style is invalid.
  ScatterChart SeriesStyle(std::string key, ScatterChartStyle value) &&;
};

/// Combines categorical series on one or two value axes.
class ComboChart final : public charts_detail::ChartComponent<ComboChart> {
public:
  /// Creates a View with default options for this immutable snapshot.
  explicit ComboChart(CategoryChartData data);

  /// Shares the static drawing configuration used by ChartPainter.
  explicit ComboChart(ComboChartSpec spec);

  /// Sets the shared category axis.
  ComboChart XAxis(ChartAxis value) &&;

  /// Sets the primary value axis.
  ComboChart YAxis(ChartAxis value) &&;

  /// Sets the right value axis.
  ComboChart SecondaryYAxis(ChartAxis value) &&;

  /// Replaces the rendering options for an existing series key.
  ComboChart Series(std::string key, ComboSeriesOptions value) &&;

  /// Sets grouping or stacking for column series.
  ComboChart BarMode(huxerui::BarMode value) &&;

  /// Sets stacking for area series.
  ComboChart AreaMode(huxerui::AreaMode value) &&;
};

/// Plots categories as equally spaced spokes with a shared numeric scale.
class RadarChart final : public charts_detail::ChartComponent<RadarChart> {
public:
  /// Creates a View with default options for this immutable snapshot.
  explicit RadarChart(CategoryChartData data);

  /// Shares the static drawing configuration used by ChartPainter.
  explicit RadarChart(RadarChartSpec spec);

  /// Sets the numeric scale shared by all dimensions.
  RadarChart RadiusAxis(ChartAxis value) &&;

  /// Selects circular or polygonal rings.
  RadarChart GridShape(RadarGridShape value) &&;

  /// Sets the clockwise angle of the first spoke in degrees.
  RadarChart StartAngle(float value) &&;

  /// Sets default paint for all radar series.
  RadarChart Style(RadarChartStyle value) &&;

  /// Overrides one named series.
  RadarChart SeriesStyle(std::string key, RadarChartStyle value) &&;
};

/// Displays changes in a running balance with optional connectors.
class WaterfallChart final : public charts_detail::ChartComponent<WaterfallChart> {
public:
  /// Creates a View with default options for this immutable snapshot.
  explicit WaterfallChart(WaterfallChartData data);

  /// Shares the static drawing configuration used by ChartPainter.
  explicit WaterfallChart(WaterfallChartSpec spec);

  /// Configures the ordered steps.
  WaterfallChart CategoryAxis(ChartAxis value) &&;

  /// Configures the running balance scale.
  WaterfallChart ValueAxis(ChartAxis value) &&;

  /// Sets the direction of the amount axis.
  WaterfallChart Orientation(ChartOrientation value) &&;

  /// Shows or hides the balance connectors.
  WaterfallChart Connectors(bool value) &&;

  /// Overrides change, total and connector paint.
  WaterfallChart Style(WaterfallChartStyle value) &&;
};

/// Displays numeric bins with their actual interval widths.
class HistogramChart final : public charts_detail::ChartComponent<HistogramChart> {
public:
  /// Creates a View with default options for this immutable snapshot.
  explicit HistogramChart(HistogramChartData data);

  /// Shares the static drawing configuration used by ChartPainter.
  explicit HistogramChart(HistogramChartSpec spec);

  /// Sets the sample axis.
  HistogramChart XAxis(ChartAxis value) &&;

  /// Sets the amount axis.
  HistogramChart YAxis(ChartAxis value) &&;

  /// Selects count, probability or density.
  HistogramChart Mode(HistogramMode value) &&;

  /// Overrides bar appearance.
  HistogramChart Style(BarChartStyle value) &&;
};

/// Colors row and column intersections by their numeric values.
class HeatmapChart final : public charts_detail::ChartComponent<HeatmapChart> {
public:
  /// Creates a View with default options for this immutable snapshot.
  explicit HeatmapChart(HeatmapChartData data);

  /// Shares the static drawing configuration used by ChartPainter.
  explicit HeatmapChart(HeatmapChartSpec spec);

  /// Sets the category axis for rows.
  HeatmapChart RowAxis(ChartAxis value) &&;

  /// Sets the category axis for columns.
  HeatmapChart ColumnAxis(ChartAxis value) &&;

  /// Sets the continuous scale and stops.
  HeatmapChart ColorScale(ChartColorScale value) &&;

  /// Configures cell geometry and missing cells.
  HeatmapChart Style(HeatmapChartStyle value) &&;
};

/// Displays nonnegative values as proportional circular slices.
///
/// Slice colors use the chart palette selected by stable datum key. SliceStyle() overrides the paint for
/// individual keys. DataLabels() enables value or percentage labels inside slices with enough room.
/// Set the component's height with Frame, including space for an optional title. A slice is identified by
/// its datum key with an empty series key. Rounded donuts additionally animate the active slice.
/// @code
/// PieChartData data({{"upload", "Upload", 72.0}, {"download", "Download", 28.0}});
/// return PieChart(data)
///     .SliceStyle("upload", {.fill = Brush(Color::Rgb(230, 184, 102))})
///     .SliceStyle("download", {.fill = Brush(Color::Rgb(72, 118, 232))})
///     .With(Frame{.width = 96.0F, .height = 96.0F});
/// @endcode
class PieChart final : public View {
public:
  /// Creates a proportional pie from an immutable data snapshot.
  explicit PieChart(PieChartData data);

  /// Creates a pie or donut chart View from a snapshot of the supplied specification.
  /// @param spec Initial data and styling. Subsequent fluent calls override only this declaration.
  explicit PieChart(PieChartSpec spec);

  /// Sets a title rendered as an ordinary SDK Text View above the plotting surface.
  /// @param value Literal text or a generated localized resource; empty hides the title.
  /// @return The updated pie-chart declaration.
  PieChart Title(StringVariant value) &&;

  /// Overrides shared chart decoration without changing pie-slice styles.
  /// @param value Title, legend and plotting background overrides. Axis and interaction fields have no effect.
  /// @return The updated pie-chart declaration.
  PieChart Appearance(ChartStyle value) &&;

  /// Overrides the generated semantic summary for assistive technology.
  /// @param value ChartAccessibilityOptions::summary; an empty value uses the generated datum labels and shares.
  /// max_data_nodes does not apply because the pie is exposed as one summarized image.
  /// @return The updated pie-chart declaration.
  PieChart Accessibility(ChartAccessibilityOptions value) &&;

  /// Controls the active slice with an empty series key and the stable datum key.
  PieChart Selection(std::optional<ChartDatumIdentity> value) &&;

  /// Enables anchored details on hover or keyboard focus. Disabled by default on pies.
  PieChart Tooltip(ChartTooltipOptions value) &&;

  /// Configures data update transitions independently of rounded hover feedback.
  PieChart Animation(ChartAnimationOptions value) &&;

  /// Rotates the first slice clockwise from the positive x direction in degrees.
  PieChart StartAngle(float degrees) &&;

  /// Overrides slice fill and outline for every datum in the chart.
  /// @param value Override fields layered over ChartTheme::pie and the resolved palette; unset fields inherit.
  /// @return The updated pie-chart declaration. Keyed SliceStyle() overrides still take precedence.
  /// @throws std::invalid_argument during composition if the resolved style is invalid.
  PieChart Style(PieChartStyle value) &&;

  /// Overrides the fill and outline of one datum without copying the immutable data snapshot.
  /// @param key Stable key of a datum present in the snapshot.
  /// @param value Override fields layered over this chart's default pie style.
  /// @return The updated pie-chart declaration.
  /// @throws std::invalid_argument during composition if key is unknown, geometry fields are set, or a style is invalid.
  PieChart SliceStyle(std::string key, PieChartStyle value) &&;

  /// Configures an optional slice legend alongside the pie.
  /// Defaults to hidden (visible = false) so callers can continue placing custom legends as ordinary Views.
  /// @param value Visibility, placement and controlled slice interaction options.
  /// @return The updated pie-chart declaration.
  PieChart Legend(ChartLegendOptions value) &&;

  /// Configures optional per-slice value or percentage labels drawn inside sufficiently large slices.
  /// @param value Visibility, optional value formatter, and optional text style.
  /// @return The updated pie-chart declaration.
  PieChart DataLabels(ChartDataLabelOptions value) &&;
private:
  /// Pie specification and accessibility options captured by this declaration.
  std::shared_ptr<const charts_detail::PieConfig> config_;

  template <class F> PieChart Change(F&& update);
};

/// Displays a PieChartData snapshot with equal angles and independently scaled radii.
class PolarAreaChart final : public View {
public:
  /// Uses area-proportional sectors with a linear scale starting at zero.
  explicit PolarAreaChart(PieChartData data);

  /// Constructs the View from the same inputs as the offscreen painter.
  explicit PolarAreaChart(PolarAreaChartSpec spec);

  /// Sets the heading.
  PolarAreaChart Title(StringVariant value) &&;

  /// Sets the radial scale and grid.
  PolarAreaChart RadiusAxis(ChartAxis value) &&;

  /// Chooses proportional area or radius.
  PolarAreaChart Scale(PolarAreaScale value) &&;

  /// Sets the clockwise start angle in degrees.
  PolarAreaChart StartAngle(float value) &&;

  /// Replaces the sector style.
  PolarAreaChart Style(PolarAreaChartStyle value) &&;

  /// Overrides the style for one stable key.
  PolarAreaChart SliceStyle(std::string key, PolarAreaChartStyle value) &&;

  /// Sets the common chart appearance.
  PolarAreaChart Appearance(ChartStyle value) &&;

  /// Configures the controlled slice legend.
  PolarAreaChart Legend(ChartLegendOptions value) &&;

  /// Configures sector label content and placement.
  PolarAreaChart DataLabels(ChartDataLabelOptions value) &&;

  /// Controls selection by slice key.
  PolarAreaChart Selection(std::optional<ChartDatumIdentity> value) &&;

  /// Configures hover and keyboard details.
  PolarAreaChart Tooltip(ChartTooltipOptions value) &&;

  /// Controls transitions between data snapshots.
  PolarAreaChart Animation(ChartAnimationOptions value) &&;

  /// Sets the summary and virtual child budget.
  PolarAreaChart Accessibility(ChartAccessibilityOptions value) &&;

private:
  std::shared_ptr<const charts_detail::PieConfig> config_;

  template <class F> PolarAreaChart Change(F&& update);
};

/// Paints a snapshot of a chart specification directly into a PaintContext without creating a View.
/// The same painter can be reused for different bounds, themes and scales. Legend interaction and
/// highlight styles apply only to Views. Construction rejects invalid data/axis combinations and keyed
/// overrides with std::invalid_argument. Theme-dependent styles are resolved at paint time.
/// For offscreen drawing, use literal text or resolve resource keys with Resources::GetString()
/// before constructing the painter. A chart View can resolve keys during composition.
/// @code
/// const BarChartSpec spec{
///   .data = sales_data,
///   .title = "Quarterly sales",
///   .data_labels = {.visible = true},
/// };
/// ChartPainter painter(spec);
/// painter.Paint(paint, target_rect, {.scale = zoom});
/// @endcode
class ChartPainter {
public:
  /// Creates a reusable line chart painter.
  /// @param spec Data and visual options captured by value for subsequent Paint() calls.
  /// @throws std::invalid_argument if the axis scales or series keys do not match the data.
  explicit ChartPainter(LineChartSpec spec);

  /// Creates a reusable area chart painter.
  /// @param spec Data and visual options captured by value for subsequent Paint() calls.
  /// @throws std::invalid_argument if the axes, stack, baseline, interpolation or series keys are invalid.
  explicit ChartPainter(AreaChartSpec spec);

  /// Creates a reusable bar chart painter.
  /// @param spec Data and visual options captured by value for subsequent Paint() calls.
  /// @throws std::invalid_argument if the axes, stack values or series keys are invalid.
  explicit ChartPainter(BarChartSpec spec);

  /// Creates a reusable scatter or bubble chart painter.
  /// @param spec Data and visual options captured by value for subsequent Paint() calls.
  /// @throws std::invalid_argument if the axes, magnitude scale or series keys are invalid.
  explicit ChartPainter(ScatterChartSpec spec);

  /// Captures a validated snapshot for offscreen combo drawing.
  explicit ChartPainter(ComboChartSpec spec);

  /// Captures an equal-angle sector configuration for repeated painting.
  explicit ChartPainter(PolarAreaChartSpec spec);

  /// Captures a validated snapshot for offscreen radar drawing.
  explicit ChartPainter(RadarChartSpec spec);

  /// Captures a validated snapshot for offscreen waterfall drawing.
  explicit ChartPainter(WaterfallChartSpec spec);

  /// Captures a validated snapshot for offscreen histogram drawing.
  explicit ChartPainter(HistogramChartSpec spec);

  /// Captures a validated snapshot for offscreen heatmap drawing.
  explicit ChartPainter(HeatmapChartSpec spec);

  /// Creates a reusable pie or donut chart painter.
  /// @param spec Data and visual options captured by value for subsequent Paint() calls.
  /// @throws std::invalid_argument if the slice keys, geometry or outlines are invalid.
  explicit ChartPainter(PieChartSpec spec);

  /// Paints the title, legend, axes, marks and labels within bounds, preserving the caller's clip and transform.
  /// Nonpositive or nonfinite bounds skip drawing. Exceptions from label and tick formatters propagate.
  /// @param paint Target PaintContext active in the caller's coordinate space.
  /// @param bounds Target destination rectangle in paint's current coordinate space.
  /// @param options Drawing scale, themes, text measurement, shaping and empty label.
  /// @throws std::invalid_argument if resolved chart styles or options.scale are invalid.
  /// @throws std::logic_error if the specification contains an unresolved resource key outside composition.
  void Paint(PaintContext& paint, Rect bounds, const ChartPaintOptions& options = {}) const;

private:
  /// Immutable snapshot shared by copies of the painter.
  struct Impl;

  /// Keeps the validated specification and any precomputed Cartesian model alive across paints.
  std::shared_ptr<const Impl> impl_;
};

} // namespace huxerui
