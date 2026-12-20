#pragma once

#include <huxerui/charts.h>
#include <huxerui/presentation.h>
#include <huxerui/theme.h>

#include <limits>
#include <unordered_map>

namespace huxerui::charts_detail {

enum class Kind { Line, Area, Bar, Scatter };
enum class DataKind { XY, Category, Scatter };

struct Sample {
  double x = 0.0;
  std::optional<double> y;
  std::optional<double> magnitude;
  std::size_t original_index = 0;
};
struct SampleIndex {
  std::vector<Sample> samples;
  std::unordered_map<std::string, std::size_t> by_key;
};
struct Entry {
  std::string key;
  StringVariant label;
  bool visible = true;
  std::shared_ptr<const SampleIndex> index;
};
struct Data {
  /// Heatmap row keys. The category table supplies columns.
  std::vector<ChartCategory> rows;
  /// Populated heatmap cells in input order.
  std::vector<HeatmapDatum> cells;
  /// Automatic color range computed once for this snapshot.
  ChartNumericDomain cell_domain;
  /// Original weighted intervals and their total, computed once.
  std::vector<HistogramBin> bins;
  double total_weight = 0.0;
  /// Input steps and their cached geometry endpoints in source order.
  std::vector<WaterfallDatum> steps;
  std::vector<ChartWaterfallValue> balances;
  DataKind kind = DataKind::XY;
  std::vector<XYSeries> xy;
  std::vector<CategorySeries> category;
  std::vector<ScatterSeries> scatter;
  std::shared_ptr<const std::vector<ChartCategory>> categories = std::make_shared<const std::vector<ChartCategory>>();
  std::vector<Entry> entries;
};

struct Access {
  template <class T> static auto DataOf(const T& value) { return value.data_; }

  static bool Category(const ChartAxis& axis) { return axis.category_; }

  static bool Time(const ChartAxis& axis) { return axis.time_; }

  static double Base(const ChartAxis& axis) { return axis.log_base_; }

  static bool Nice(const ChartAxis& axis) { return axis.nice_; }

  static bool Reversed(const ChartAxis& axis) { return axis.reversed_; }

  static float Rotation(const ChartAxis& axis) { return axis.rotation_; }

  static bool SameScale(const ChartAxis& a, const ChartAxis& b) {
    return a.category_ == b.category_ && a.time_ == b.time_ && a.log_base_ == b.log_base_ &&
           a.nice_ == b.nice_ && (!a.nice_ || a.tick_count_ == b.tick_count_) &&
           a.domain_ == b.domain_ && a.include_zero_ == b.include_zero_;
  }

  static bool Visible(const ChartAxis& axis) { return axis.visible_; }

  static bool Labels(const ChartAxis& axis) { return axis.labels_; }

  static bool Grid(const ChartAxis& axis) { return axis.grid_; }

  static bool Zero(const ChartAxis& axis) { return axis.include_zero_; }

  static auto Domain(const ChartAxis& axis) { return axis.domain_; }

  static auto Count(const ChartAxis& axis) { return axis.tick_count_; }

  static const auto& Ticks(const ChartAxis& axis) { return axis.ticks_; }

  static const auto& Formatter(const ChartAxis& axis) { return axis.formatter_; }

  static const auto& Title(const ChartAxis& axis) { return axis.title_; }

  static bool Equal(const ChartAxis& a, const ChartAxis& b) {
    return SameScale(a, b) && a.reversed_ == b.reversed_ && a.rotation_ == b.rotation_ && a.visible_ == b.visible_ && a.labels_ == b.labels_ &&
           a.grid_ == b.grid_ && a.include_zero_ == b.include_zero_ && a.domain_ == b.domain_ &&
           a.tick_count_ == b.tick_count_ && a.ticks_ == b.ticks_ && a.formatter_ == b.formatter_ && a.title_ == b.title_;
  }
};

/// Shared static drawing inputs for proportional and equal-angle sector charts.
struct SectorSpec : PieChartSpec {
  /// Present only for equal-angle sectors.
  std::optional<ChartAxis> radius_axis;
  /// How an equal-angle chart maps the radius.
  PolarAreaScale scale = PolarAreaScale::Area;
};

SectorSpec MakePolarSpec(PolarAreaChartSpec spec);

/// Adds View semantics to the static sector specification.
struct PieConfig : SectorSpec {
  /// Controlled sector selection, scoped to this View.
  std::optional<ChartDatumIdentity> selection;
  /// Popup contents and activation policy.
  ChartTooltipOptions tooltip{.enabled = false};
  /// Animation applied to updated sector data.
  ChartAnimationOptions animation;
  /// Provides a summary for the single image exposed to assistive technology.
  ChartAccessibilityOptions accessibility;
};

using SeriesStyle = std::variant<LineChartStyle, AreaChartStyle, BarChartStyle, ScatterChartStyle, RadarChartStyle>;

/// Per-series geometry options for heterogeneous categorical data.
struct SeriesLayout {
  /// Rendering and stacking group for this input series.
  Kind kind = Kind::Line;
  /// Whether the series uses the right scale.
  bool secondary = false;
  /// Upper boundary interpolation.
  ChartInterpolation interpolation = ChartInterpolation::Linear;
  /// Lower value for independent areas.
  double baseline = 0.0;

  bool operator==(const SeriesLayout&) const = default;
};

/// Radial projection settings for categorized radar series.
struct RadarOptions {
  /// Ring shape.
  RadarGridShape grid;
  /// First spoke rotation in degrees.
  float angle;

  bool operator==(const RadarOptions&) const = default;
};

/// Common Cartesian drawing inputs after axis inference and chart-specific defaults.
struct Config {
  /// Visible scale fractions applied after computing full data domains.
  ChartViewport viewport;
  /// Cell style and continuous scale for matrix data.
  std::optional<HeatmapChartStyle> heatmap;
  ChartColorScale color_scale;
  /// Present for bars spanning numeric intervals.
  std::optional<HistogramMode> histogram;
  /// Waterfall overrides and connection policy, present only for cumulative plots.
  std::optional<WaterfallChartStyle> waterfall;
  bool connectors = true;
  /// Present for series projected onto spokes.
  std::optional<RadarOptions> radar;
  /// Analysis and reference annotations in input order.
  std::vector<ChartOverlay> overlays;
  /// Optional second value axis shared by all right-bound series.
  std::optional<ChartAxis> secondary;
  /// Only an inferred axis disappears when its last series returns to the primary axis.
  bool inferred_secondary = false;
  /// Combo options indexed in snapshot order. Empty for homogeneous plots.
  std::vector<SeriesLayout> series;

  Kind kind = Kind::Line;
  std::shared_ptr<const Data> data;
  ChartAxis x = ChartAxis::Linear();
  ChartAxis y = ChartAxis::Linear();
  ChartInterpolation interpolation = ChartInterpolation::Linear;
  AreaMode area_mode = AreaMode::Unstacked;
  BarMode bar_mode = BarMode::Grouped;
  ChartOrientation orientation = ChartOrientation::Vertical;
  double baseline = 0.0;
  ChartSampling sampling = ChartSampling::Auto;
  ScatterSampling scatter_sampling = ScatterSampling::Exact;
  ScatterSizeScale size_scale;
  StringVariant title;
  ChartStyle appearance;
  SeriesStyle style = LineChartStyle{};
  std::unordered_map<std::string, SeriesStyle> series_styles;
  ChartLegendOptions legend;
  /// Shared by fluent copies. An absent value skips label measurement and drawing.
  std::shared_ptr<const ChartDataLabelOptions> data_labels;
};

inline SeriesLayout SeriesAt(const Config& c, std::size_t series) {
  if (!c.series.empty()) return c.series[series];
  return {c.kind, false, c.interpolation, c.baseline};
}

inline const ChartAxis& ValueAxis(const Config& c, std::size_t series) {
  return SeriesAt(c, series).secondary ? *c.secondary : c.y;
}

/// Adds interaction and composition options to the Cartesian drawing inputs.
struct ViewConfig : Config {
  /// Optional guides and controlled gesture policies.
  ChartCrosshairOptions crosshair;
  ChartNavigationOptions navigation;
  /// Application-controlled selection, independent of hover and keyboard focus.
  std::optional<ChartDatumIdentity> selection;
  /// Popup options and optional content factory retained by the View.
  std::shared_ptr<const ChartTooltipOptions> tooltip = std::make_shared<const ChartTooltipOptions>();
  /// Transition policy for changes to the data model.
  ChartAnimationOptions animation;
  /// Summary override and virtual datum budget for the plotting surface.
  ChartAccessibilityOptions accessibility;
};

void SetComboSeries(Config& config, const std::string& key, ComboSeriesOptions value);

Config MakeConfig(ComboChartSpec&& spec);

Config MakeConfig(RadarChartSpec&& spec);

Config MakeConfig(WaterfallChartSpec&& spec);

Config MakeConfig(HistogramChartSpec&& spec);

Config MakeConfig(HeatmapChartSpec&& spec);

Config MakeConfig(LineChartSpec&& spec);

Config MakeConfig(AreaChartSpec&& spec);

Config MakeConfig(BarChartSpec&& spec);

Config MakeConfig(ScatterChartSpec&& spec);

struct ModelSample {
  double x = 0.0;
  double lower = 0.0;
  double upper = 0.0;
  std::size_t index = 0;
  bool gap = false;
  bool exposed = true;
  std::optional<double> normalized;
};
struct NumericPoint {
  double x = 0.0;
  double y = 0.0;
};

struct Model {
  /// Uncropped domains allow navigation without recomputing stacks or analytical paths.
  ChartNumericDomain full_x;
  ChartNumericDomain full_y;
  ChartNumericDomain full_secondary;
  /// Unreduced analytical paths in scale space. Null points separate discontinuous runs.
  std::vector<std::vector<std::optional<NumericPoint>>> overlay_paths;
  std::vector<std::vector<ModelSample>> series;
  ChartNumericDomain x;
  ChartNumericDomain y;
  ChartNumericDomain magnitude;
  /// Independent right scale in projection space.
  ChartNumericDomain secondary;
  /// Column slot per series and total width in slots across both axes.
  std::vector<std::size_t> slots;
  std::size_t slot_count = 0;
  std::size_t count = 0;
};

struct Mark {
  /// Resolved shape family used by hit testing and highlighting.
  Kind kind = Kind::Line;
  std::size_t series = 0;
  std::size_t sample = 0;
  Point point;
  Point baseline;
  NumericPoint source;
  NumericPoint source_baseline;
  Rect bounds;
  float area = 0.0F;
  ChartMarkerShape shape = ChartMarkerShape::Circle;
  bool exposed = true;
  std::optional<double> normalized;
};
struct CurveSegment {
  Point start;
  Point end;
  std::size_t start_mark = 0;
  std::size_t end_mark = 0;
};
struct Contour {
  /// Whether to close the lower boundary for this series.
  bool area = false;
  /// Per-series shape retained across animation frames.
  ChartInterpolation interpolation = ChartInterpolation::Linear;
  std::size_t series = 0;
  std::vector<std::size_t> marks;
  Path line;
  Path fill;
  /// Clipped rendered segments are also the hit-test curve; no synthetic datum identities are introduced.
  std::vector<CurveSegment> segments;
};
struct Geometry {
  Kind kind = Kind::Line;
  Rect plot;
  ChartNumericDomain x_domain;
  ChartNumericDomain y_domain;
  /// Direction flags used when projecting clipped paths.
  bool reverse_x = false;
  bool reverse_y = false;
  std::vector<Mark> marks;
  std::vector<Contour> contours;
  std::unordered_map<std::uint64_t, std::vector<std::size_t>> cells;
};

/// Balances one clip pushed for a scoped drawing operation.
struct ClipGuard {
  /// Borrowed drawing context that owns the clip stack.
  PaintContext& paint;

  explicit ClipGuard(PaintContext& target, Rect rect) : paint(target) { paint.PushClip(rect); }

  ~ClipGuard() { paint.PopClip(); }

  ClipGuard(const ClipGuard&) = delete;

  ClipGuard& operator=(const ClipGuard&) = delete;
};

/// Resolved paint shared by a series and its legend swatch.
struct MarkStyle {
  /// Interior of bars and areas and the default scatter marker fill.
  Brush fill = Color::Transparent();
  /// Series line, bar border or area boundary.
  Brush stroke = Color::Transparent();
  /// Width, joins and caps for the series stroke.
  StrokeStyle stroke_style{.width = 2.0F, .cap = StrokeCap::Round, .join = StrokeJoin::Round};
  /// Point shape, area and brushes after applying series overrides.
  ChartMarkerStyle marker;
  /// Radius in DIPs on exposed bar ends.
  float corner_radius = 3.0F;

  bool operator==(const MarkStyle&) const = default;
};

/// Cartesian styles and text resolved for one theme and locale before layout.
struct Presentation {
  /// Localized row labels.
  std::vector<std::string> rows;
  /// Resolved spacing, corner radius and missing cell fill.
  HeatmapChartStyle cells;
  /// Effective heatmap range and color stops.
  ChartColorScale colors;
  /// Resolved increase, decrease and total styles for cumulative bars.
  std::vector<MarkStyle> step_styles;
  /// Resolved connector brush and stroke.
  Brush connector = Color::Transparent();
  StrokeStyle connector_style;
  /// Resolved labels, including empty entries, indexed by overlay.
  std::vector<std::string> overlay_labels;
  /// Source snapshot retained for axis options and datum lookup.
  std::shared_ptr<const Config> config;
  /// Chart-wide styling after theme and specification overrides.
  ChartStyle style;
  /// Resolved styles in data series order, including hidden series.
  std::vector<MarkStyle> marks;
  /// Marker settings in the same order for geometry projection.
  std::vector<ChartMarkerStyle> markers;
  /// Resolved chart heading. Empty text omits the heading.
  std::string title;
  /// Logical x-axis title, vertical for horizontal bars.
  std::string x_title;
  /// Logical y-axis title, horizontal for horizontal bars.
  std::string y_title;
  /// Resolved right-axis title and explicit label overrides.
  std::string secondary_title;
  std::vector<std::optional<std::string>> secondary_tick_labels;
  /// Message displayed when the model contains no visible data.
  std::string empty_label;
  /// Localized names in legend order.
  std::vector<std::string> series_labels;
  /// Category labels indexed by the original category position.
  std::vector<std::string> categories;
  /// Explicit x tick labels. Missing entries use the axis formatter.
  std::vector<std::optional<std::string>> x_tick_labels;
  /// Explicit y tick labels. Missing entries use the axis formatter.
  std::vector<std::optional<std::string>> y_tick_labels;
  /// Text shaping settings shared by measurement and painting.
  TextShapingOptions shaping;
  /// Theme surface color used to separate highlights from marks.
  Color surface;
  /// Theme preference applied to View transitions.
  bool reduced_motion = false;
};

inline const MarkStyle& StyleForMark(const Presentation& p, const Mark& mark) {
  if (p.step_styles.empty()) return p.marks[mark.series];
  const auto& step = p.config->data->balances[mark.sample];
  return p.step_styles[step.kind != WaterfallStepKind::Change ? 2 : step.value < 0 ? 1 : 0];
}

/// One tick projected onto a physical axis.
struct TickLayout {
  /// Numeric coordinate or zero-based category position.
  double value = 0.0;
  /// Final tick label after localization or formatting.
  std::string text;
  /// Measured or estimated label dimensions in DIPs.
  TextRunMetrics metrics;
  /// Horizontal or vertical coordinate in surface space.
  float position = 0.0F;
  /// Whether the label fits after collision checks. Grid lines remain independent.
  bool show_label = true;
};

/// Measured label at the corresponding retained mark index.
struct MarkLabel {
  /// Formatter output retained through animations.
  std::string text;
  /// Text extent including label padding.
  Size size;
};

/// Cartesian layout in local DIPs after title and legend placement.
struct CartesianSurfaceLayout {
  /// Original labels and exact or estimated measurements, independent of animation progress.
  std::vector<MarkLabel> labels;
  /// Local space reserved for an informational color ramp.
  Rect ramp;
  /// Full input size, including any heatmap ramp reserved outside the axes.
  Rect surface_bounds;
  /// Clip rectangle for axes, marks and labels.
  Rect bounds;
  /// Inner rectangle used for data projection and clipping marks.
  Rect plot;
  /// Ticks on the horizontal screen axis.
  std::vector<TickLayout> x_ticks;
  /// Ticks on the vertical screen axis in top-to-bottom order.
  std::vector<TickLayout> y_ticks;
  /// Measured right-axis ticks in screen order.
  std::vector<TickLayout> secondary_ticks;
  /// Projected marks, contours and hit-test index for the plot.
  Geometry geometry;
  /// True when text was measured for positioned glyph runs.
  bool exact_metrics = false;
};

/// Final slice paint after chart-wide and keyed overrides.
struct PieSliceStyle {
  /// Sector interior or the body of a rounded arc.
  Brush fill;
  /// Brush for the slice outline.
  Brush stroke;
  /// Stroke settings. Zero width suppresses the outline.
  StrokeStyle outline{.width = 1.0F, .join = StrokeJoin::Round};
};

/// A resolved datum with separate display and layout proportions.
struct PieSlice {
  /// Stable datum identity for style lookup and hover tracking.
  std::string key;
  /// Localized datum name used by the legend and accessibility summary.
  std::string label;
  /// Original value passed to custom label formatters.
  double value = 0.0;
  /// Fraction of the total displayed as a percentage. Zero for an all-zero dataset.
  double share = 0.0;
  /// Fraction of a turn allocated to the slice. All-zero data uses equal arcs.
  double area = 0.0;
  /// Resolved paint for the slice and its swatch.
  PieSliceStyle style;
  /// Legend-only slices have no hit region.
  bool visible = true;
  /// Fraction of the plot radius after clipping and applying the polar scale.
  float radius_fraction = 1.0F;

  bool HasSector() const { return area > 0.0 && radius_fraction > 0.0F; }
};

/// Pie chart colors, text and geometry options resolved for the current theme.
struct PiePresentation {
  /// Polar ticks with their normalized radii in position.
  std::vector<TickLayout> radial_ticks;
  /// Resolved color of concentric grid rings.
  Color grid_color;
  /// Font and color of radial tick labels.
  TextStyle radial_text;

  /// Source specification retained for legend and data label options.
  std::shared_ptr<const SectorSpec> config;
  /// Resolved slices in source order, including zero values.
  std::vector<PieSlice> slices;
  /// Hole radius as a fraction of the outer radius.
  float inner_ratio = 0.0F;
  /// Draw thick arcs with round caps instead of filled sectors.
  bool rounded = false;
  /// Theme preference applied to View hover transitions.
  bool reduced_motion = false;
  /// Fill behind the pie within the surface bounds.
  Brush background{Color::Transparent()};
  /// Typography and color for the chart heading.
  TextStyle title_style;
  /// Typography and color for slice names and shares.
  TextStyle legend_text;
  /// Gap between legend entries in DIPs.
  float legend_spacing = 8.0F;
  /// Default center text color and fallback for label contrast.
  Color text_color;
  /// Neutral shape color when the data snapshot is empty.
  Color empty_color;
  /// Resolved heading, empty when the chart has no title.
  std::string title;
  /// Text shaping settings for the heading, legend and labels.
  TextShapingOptions shaping;
  /// Gap in DIPs between the title and chart content.
  float spacing = 0.0F;
};

/// Slice path and clockwise angles in radians, with zero on the positive x-axis.
struct PieSliceGeometry {
  /// Filled sector or centerline of a rounded arc. Empty for a zero sweep.
  Path path;
  /// Start angle after allowing space for the leading cap.
  double start = 0.0;
  /// End angle after allowing space for the trailing cap.
  double end = 0.0;
  /// Untrimmed start angle used to position the label.
  double raw_start = 0.0;
  /// Angular extent allocated by the slice before trimming.
  double raw_sweep = 0.0;
  /// Actual sector extent after radial projection.
  float radius = 0.0F;
  /// True when this slice occupies the full circle without a seam.
  bool whole = false;
};

/// Measured label and optional sector leader, retained without borrowing a font backend.
struct SliceLabel {
  /// Local text bounds.
  Rect bounds;
  /// Resolved content and appearance.
  std::string text;
  TextStyle style;
  /// Source point of the outside leader.
  std::optional<Point> leader;
};

std::string SliceLegend(const PieSlice& slice, ChartLegendValue value);

/// Pie dimensions and paths in the local coordinate space of the plot.
struct PieSurfaceLayout {
  /// Surface clip rectangle after title and legend placement.
  Rect bounds;
  /// Common center of all slice arcs.
  Point center;
  /// Outer radius in DIPs after allowing for outlines and hover growth.
  float radius = 0.0F;
  /// Hole radius in DIPs, zero for a solid pie.
  float inner = 0.0F;
  /// Radius of the centerline used for rounded arcs.
  float mid = 0.0F;
  /// Thickness of the ring before hover expansion.
  float width = 0.0F;
  /// Paths in presentation order so datum indices remain stable.
  std::vector<PieSliceGeometry> slices;
  /// Labels placed during layout with the caller's text metrics.
  std::vector<SliceLabel> labels;
};

/// The SDK permits literal StringVariant reads outside composition. Select the const overload
/// for shared layout code so resource keys still require an active composition context.
inline constexpr std::string (*ChartText)(const StringVariant&) = &UseString;

void Require(bool condition, const char* message);

void ValidateDomain(ChartNumericDomain domain);

void ValidateConfig(const Config& config);

void ValidatePieConfig(const SectorSpec& config);

bool SameModel(const Config& a, const Config& b);

void BuildOverlays(const Config& config, Model& model);

void PaintOverlays(PaintContext& paint, const Presentation& presentation, const Model& model, Rect plot, bool bands);

void ApplyViewport(Model& model, ChartViewport viewport);

ChartViewport NavigateViewport(const ViewConfig& config, Rect plot, Point anchor, Point delta, float scale);

void PaintCrosshair(PaintContext& paint, const ChartCrosshairOptions& options, Rect plot, Point point, Color color);

Model BuildModel(const Config& config);

// Visible series own group slots even when they have no samples in the current category.
std::optional<Mark> ProjectMark(const Config& config, const Model& model, Rect plot, std::size_t series,
                                const ModelSample& sample, const ChartMarkerStyle& marker,
                                std::size_t slot, std::size_t visible_count);

Geometry BuildGeometry(const Config& config, const Model& model, Rect plot,
                       const std::vector<ChartMarkerStyle>& markers,
                       std::span<const ChartDatumIdentity> pinned = {}, float cell_spacing = 0.0F);

Geometry InterpolateGeometry(const Geometry& from, const Geometry& to, float progress, ChartInterpolation interpolation);

void RefreshHitIndex(Geometry& geometry);

Path MarkerPath(Point center, float area, ChartMarkerShape shape);

Rect MarkerBounds(Point center, float area, ChartMarkerShape shape);

std::optional<std::size_t> Hit(const Geometry& geometry, Point point, float slop);

ChartDatumInfo DatumInfo(const Data& data, const Mark& mark);

std::string Number(double value);

ChartNumericDomain AutoDomain(double min, double max, bool zero);

/// Maps raw positive logarithmic values to the linear space used for clipping and sampling.
double ScaleValue(const ChartAxis& axis, double value);

ChartNumericDomain ScaleDomain(const ChartAxis& axis, double min, double max);

std::vector<double> ScaleTicks(const ChartAxis& axis, ChartNumericDomain domain, std::size_t budget);

std::string Format(const ChartAxis& axis, double value);

double AxisFraction(const ChartAxis& axis, double scaled, ChartNumericDomain domain);

double Fraction(double value, ChartNumericDomain domain);

std::uint64_t StableHash(std::string_view value);

TextRunMetrics MeasureChartTextRun(std::string_view text, const TextStyle& style,
                                   const TextShapingOptions& shaping, TextMeasurer* measurer);

std::shared_ptr<const Presentation> ResolvePresentation(
    std::shared_ptr<const Config> config, const ThemeSpec& theme, const ChartTheme& charts,
    const TextShapingOptions& shaping, std::string empty_label);

CartesianSurfaceLayout LayoutCartesianSurface(
    const Presentation& presentation, const Model& model, Rect bounds,
    TextMeasurer* measurer, std::span<const ChartDatumIdentity> pinned = {});

void ResolveHeatmap(Presentation& p, const ChartTheme& charts, const ThemeSpec& theme);

Rect HeatmapCellBounds(Rect slot, float spacing);

Color HeatmapLabelColor(const Presentation& presentation, const Mark& mark);

void LayoutHeatmapLegend(CartesianSurfaceLayout& layout, Rect& bounds, ChartLegendPlacement placement);

void PaintHeatmapLegend(PaintContext& paint, const Presentation& p, Rect box);

void PaintHeatmap(PaintContext& paint, const Presentation& p, const CartesianSurfaceLayout& layout, float opacity);

void LayoutRadar(const Presentation& presentation, const Model& model, CartesianSurfaceLayout& layout,
                 TextMeasurer* measurer);

void PaintRadarAxes(PaintContext& paint, const Presentation& presentation, const CartesianSurfaceLayout& layout);

void PaintCartesianSurface(
    PaintContext& paint, const Presentation& presentation, const Model& model,
    const CartesianSurfaceLayout& layout, float opacity = 1.0F);

void PaintLegendSwatch(PaintContext& paint, Size size, Kind kind, const MarkStyle& style);

std::shared_ptr<const PiePresentation> ResolvePiePresentation(
    std::shared_ptr<const SectorSpec> config, const ThemeSpec& theme, const ChartTheme& charts,
    const TextShapingOptions& shaping);

PieSurfaceLayout LayoutPieSurface(const PiePresentation& presentation, Rect bounds, TextMeasurer* measurer = nullptr);

void PaintPieSurface(
    PaintContext& paint, const PiePresentation& presentation, const PieSurfaceLayout& layout,
    std::span<const float> hover_progress = {}, std::optional<std::size_t> active_slice = std::nullopt,
    std::optional<Color> center_label_color = std::nullopt);

Color ResolvePieSliceColor(const Brush& brush, Color fallback);

View BuildChart(std::shared_ptr<const ViewConfig> config);

View BuildPieChart(std::shared_ptr<const PieConfig> config);

} // namespace huxerui::charts_detail
