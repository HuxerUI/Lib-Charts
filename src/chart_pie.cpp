#include "chart_internal.h"
#include <charts_resources.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <unordered_set>

namespace huxerui::charts_detail {
namespace {

constexpr double full_circle = std::numbers::pi_v<double> * 2.0;
constexpr double top_angle = -std::numbers::pi_v<double> * 0.5;
constexpr TweenSpec hover_tween{.duration = 0.18, .easing = Easing::EaseOut};

void Merge(PieSliceStyle& target, const PieChartStyle& source) {
  if (source.fill) target.fill = *source.fill;
  if (source.stroke) target.stroke = *source.stroke;
  if (source.stroke_style) target.outline = *source.stroke_style;
}

void Validate(const StrokeStyle& stroke) {
  Require(std::isfinite(stroke.width) && stroke.width >= 0.0F &&
              std::isfinite(stroke.miter_limit) && stroke.miter_limit >= 1.0F &&
              std::isfinite(stroke.dash_offset), "Invalid pie chart stroke style");
  for (const auto dash : stroke.dash_pattern) {
    Require(std::isfinite(dash) && dash >= 0.0F, "Invalid pie chart stroke dash pattern");
  }
}

std::shared_ptr<const PiePresentation> UsePiePresentation(std::shared_ptr<const PieConfig> config) {
  const auto& theme = UseTheme();
  const auto charts = UseEnvironment<ChartTheme>();
  TextShapingOptions shaping;
  shaping.locale = std::string(UseEnvironment<Locale>().LanguageTag());
  return ResolvePiePresentation(std::move(config), theme, charts, shaping);
}

Point Polar(Point center, float radius, double angle) {
  return {center.x + radius * static_cast<float>(std::cos(angle)),
          center.y + radius * static_cast<float>(std::sin(angle))};
}

void AppendArc(Path& path, Point center, float radius, double start, double sweep) {
  // Two half arcs also represent a complete circle without coincident arc endpoints.
  const int count = std::max(1, static_cast<int>(std::ceil(std::abs(sweep) / std::numbers::pi_v<double>)));
  for (int step = 1; step <= count; ++step) {
    path.ArcTo({radius, radius}, 0.0F, ArcSize::Small,
               sweep >= 0.0 ? ArcDirection::Clockwise : ArcDirection::CounterClockwise,
               Polar(center, radius, start + sweep * static_cast<double>(step) / count));
  }
}

Path SectorPath(Point center, float radius, float inner, double start, double sweep, bool whole) {
  Path path;
  path.MoveTo(Polar(center, radius, start));
  AppendArc(path, center, radius, start, sweep);
  if (whole) path.Close();
  if (inner > 0.0F) {
    if (whole) path.MoveTo(Polar(center, inner, start + sweep));
    else path.LineTo(Polar(center, inner, start + sweep));
    // Reverse the inner contour so NonZero filling preserves the donut hole.
    AppendArc(path, center, inner, start + sweep, -sweep);
  } else if (!whole) {
    path.LineTo(center);
  }
  if (!whole || inner > 0.0F) path.Close();
  return path;
}

float SliceStrokeWidth(float base_width, float hover_progress) {
  return base_width + 2.0F * std::min(4.0F, base_width * 0.15F) * hover_progress;
}

Color ContrastLabelColor(Color background, Color dark_fallback) {
  const float luminance = 0.299F * background.red + 0.587F * background.green + 0.114F * background.blue;
  return luminance < 0.58F ? Color::White() : dark_fallback;
}

std::optional<std::size_t> DefaultActiveSlice(const PiePresentation& p) {
  std::optional<std::size_t> largest;
  for (std::size_t i = 0; i < p.slices.size(); ++i) {
    if (p.slices[i].area <= 0.0) continue;
    if (!largest || p.slices[i].share > p.slices[*largest].share) largest = i;
  }
  return largest;
}

/// Inputs for the retained pie surface and its hover feedback.
struct PieSurface {
  /// Resolved text and slices in the order used for hover tracking.
  std::shared_ptr<const PiePresentation> presentation;
  class Extension;
};

class PieSurface::Extension final : public NodeExtension {
public:
  Extension(ViewNode&, const PieSurface& spec) : spec_(spec), color_from_(P().text_color), color_to_(P().text_color) {
    SyncMotion();
  }

  void Update(ViewNode&, const PieSurface& spec) {
    spec_ = spec;
    SyncMotion();
    dirty_ = true;
    InvalidatePaint(PaintInvalidation::Both);
  }

  PaintInvalidation PrepareGeometry(ViewNode& node, TextMeasurer&) override {
    const auto bounds = node.ContentBounds();
    if (bounds == layout_.bounds && !dirty_) return PaintInvalidation::None;
    dirty_ = false;
    layout_ = LayoutPieSurface(P(), bounds);
    if (pointer_) SetHover(node.IsEnabled() ? Hit(*pointer_) : std::nullopt);
    return PaintInvalidation::Both;
  }

  FrameResult OnFrame(ViewNode& node, const FrameInfo& frame) override {
    if (!node.IsEnabled()) { pointer_.reset(); SetHover(std::nullopt); }
    auto policy = frame;
    policy.reduced_motion = policy.reduced_motion || P().reduced_motion;
    auto label = color_progress_.Advance(policy);
    bool changed = label.changed;
    bool running = label.needs_frame;
    for (auto& [key, motion] : motions_) {
      const auto next = motion.Advance(policy);
      changed = changed || next.changed;
      running = running || next.needs_frame;
    }
    if (changed) InvalidatePaint(PaintInvalidation::Both);
    // Geometry is prepared after OnFrame and may retarget hover without a new pointer event.
    const bool rehit = P().rounded && pointer_ && (dirty_ || node.ContentBounds() != layout_.bounds);
    return {.needs_frame = running || rehit};
  }

  bool HoverHitTest(ViewNode&, Point point) const override { return P().rounded && layout_.bounds.Contains(point); }

  void OnHover(ViewNode& node, const HoverEvent& event) override {
    pointer_ = event.type == HoverEventType::Leave ? std::nullopt : std::optional(event.position);
    SetHover(pointer_ && node.IsEnabled() ? Hit(*pointer_) : std::nullopt);
  }

  void PaintBehindContent(const ViewNode&, PaintContext& paint) const override {
    std::vector<float> progress;
    progress.reserve(P().slices.size());
    for (const auto& slice : P().slices) {
      progress.push_back(motions_.at(slice.key).Value());
    }
    PaintPieSurface(paint, P(), layout_, progress, ActiveSlice(), LabelColor());
  }

private:
  const PiePresentation& P() const { return *spec_.presentation; }

  float StrokeWidth(std::size_t i) const {
    return SliceStrokeWidth(layout_.width, motions_.at(P().slices[i].key).Value());
  }

  std::optional<std::size_t> Hit(Point point) const {
    if (!P().rounded || layout_.radius <= 0.0F) return std::nullopt;
    const double distance = std::hypot(point.x - layout_.center.x, point.y - layout_.center.y);
    double angle = std::atan2(point.y - layout_.center.y, point.x - layout_.center.x);
    if (angle < top_angle) angle += full_circle;
    for (std::size_t i = layout_.slices.size(); i-- > 0;) {
      const auto& arc = layout_.slices[i];
      if (arc.path.IsEmpty()) continue;
      double nearest = std::numeric_limits<double>::infinity();
      // Consider both sides of the seam when a rounded endpoint crosses twelve o'clock.
      for (const double turn : {-full_circle, 0.0, full_circle}) {
        const double clamped = std::clamp(angle + turn, arc.start, arc.end);
        nearest = std::min(nearest, std::hypot(distance * std::cos(angle) - layout_.mid * std::cos(clamped),
                                              distance * std::sin(angle) - layout_.mid * std::sin(clamped)));
      }
      if (nearest <= StrokeWidth(i) * 0.5F) return i;
    }
    return std::nullopt;
  }

  std::optional<std::size_t> ActiveSlice() const {
    std::optional<std::size_t> largest;
    for (std::size_t i = 0; i < P().slices.size(); ++i) {
      if (P().slices[i].area <= 0.0) continue;
      if (hovered_ == P().slices[i].key) return i;
      if (!largest || P().slices[i].share > P().slices[*largest].share) largest = i;
    }
    return largest;
  }

  Color LabelColor() const {
    const float t = color_progress_.Value();
    return {std::lerp(color_from_.red, color_to_.red, t), std::lerp(color_from_.green, color_to_.green, t),
            std::lerp(color_from_.blue, color_to_.blue, t), std::lerp(color_from_.alpha, color_to_.alpha, t)};
  }

  void SyncMotion() {
    std::unordered_set<std::string> keys;
    bool found_hover = false;
    for (const auto& slice : P().slices) {
      keys.insert(slice.key);
      motions_.try_emplace(slice.key, 0.0F);
      found_hover = found_hover || (slice.area > 0.0 && hovered_ == slice.key);
    }
    std::erase_if(motions_, [&](const auto& item) { return !keys.contains(item.first); });
    if (!P().rounded || !found_hover) hovered_.reset();
    TargetMotion();
  }

  void SetHover(std::optional<std::size_t> index) {
    const auto key = index ? std::optional(P().slices[*index].key) : std::nullopt;
    if (hovered_ == key) return;
    hovered_ = key;
    TargetMotion();
    InvalidatePaint(PaintInvalidation::Both);
  }

  void TargetMotion() {
    Color target = P().text_color;
    for (const auto& slice : P().slices) {
      auto& motion = motions_.at(slice.key);
      const bool active = hovered_ == slice.key;
      if (!P().rounded) motion.Set(0.0F);
      else if (motion.Target() != (active ? 1.0F : 0.0F)) motion.AnimateTo(active ? 1.0F : 0.0F, hover_tween);
      if (active) target = ResolvePieSliceColor(slice.style.fill, target);
    }
    if (target != color_to_) {
      color_from_ = LabelColor();
      color_to_ = target;
      color_progress_.Set(0.0F);
      color_progress_.AnimateTo(1.0F, hover_tween);
    }
  }

  PieSurface spec_;
  PieSurfaceLayout layout_;
  bool dirty_ = true;
  std::optional<Point> pointer_;
  std::optional<std::string> hovered_;
  std::unordered_map<std::string, MotionController> motions_;
  MotionController color_progress_{1.0F};
  Color color_from_;
  Color color_to_;
};

} // namespace

Color ResolvePieSliceColor(const Brush& brush, Color fallback) {
  return std::visit([&](const auto& source) -> Color {
    if constexpr (std::is_same_v<std::decay_t<decltype(source)>, Color>) return source;
    else {
      if (source.stops.empty()) return fallback;
      // A representative gradient stop keeps the label and halo solid and legible.
      return std::min_element(source.stops.begin(), source.stops.end(), [](const auto& a, const auto& b) {
        return std::abs(a.offset - 0.5F) < std::abs(b.offset - 0.5F);
      })->color;
    }
  }, brush.Get());
}

void ValidatePieConfig(const PieChartSpec& config) {
  if (config.style.inner_radius) {
    const float r = *config.style.inner_radius;
    Require(std::isfinite(r) && r >= 0.0F && r <= 0.9F,
            "Pie inner_radius must be finite and within [0, 0.9]");
  }
  if (config.style.stroke_style) Validate(*config.style.stroke_style);
  std::unordered_set<std::string> keys;
  for (const auto& datum : config.data.Data()) keys.insert(datum.key);
  for (const auto& [key, style] : config.slice_styles) {
    Require(keys.contains(key), "Unknown pie datum key in SliceStyle");
    Require(!style.inner_radius && !style.rounded_caps, "Pie geometry applies chart-wide, not in SliceStyle");
    if (style.stroke_style) Validate(*style.stroke_style);
  }
}

std::shared_ptr<const PiePresentation> ResolvePiePresentation(
    std::shared_ptr<const PieChartSpec> config, const ThemeSpec& theme, const ChartTheme& charts,
    const TextShapingOptions& shaping) {
  auto out = std::make_shared<PiePresentation>();
  out->config = std::move(config);
  const auto& cfg = *out->config;
  out->rounded = cfg.style.rounded_caps.value_or(charts.pie.rounded_caps.value_or(false));
  out->inner_ratio = cfg.style.inner_radius.value_or(charts.pie.inner_radius.value_or(0.0F));
  Require(std::isfinite(out->inner_ratio) && out->inner_ratio >= 0.0F && out->inner_ratio <= 0.9F,
          "Pie inner_radius must be finite and within [0, 0.9]");
  if (out->rounded && out->inner_ratio == 0.0F) out->inner_ratio = 0.62F;
  out->reduced_motion = theme.motion.reduced_motion;
  out->background = cfg.appearance.background.value_or(charts.common.background.value_or(Brush(Color::Transparent())));
  out->title_style = cfg.appearance.title.value_or(charts.common.title.value_or(
      TextStyle{Font::System(theme.typography.title_large), theme.colors.on_surface}));
  out->legend_text = cfg.appearance.legend.text.value_or(charts.common.legend.text.value_or(
      TextStyle{Font::System(theme.typography.body_small), theme.colors.on_surface}));
  out->legend_spacing = cfg.appearance.legend.spacing.value_or(charts.common.legend.spacing.value_or(theme.spacing.small));
  Require(std::isfinite(out->legend_spacing) && out->legend_spacing >= 0.0F,
          "Pie legend spacing must be finite and nonnegative");
  out->text_color = theme.colors.on_surface;
  out->empty_color = theme.colors.surface_container_high;
  out->empty_color.alpha *= 0.8F;
  out->title = ChartText(cfg.title);
  out->shaping = shaping;
  out->spacing = theme.spacing.small;
  auto palette = charts.palette;
  if (palette.empty()) palette = {theme.colors.primary, theme.colors.secondary, theme.colors.error,
                                 theme.colors.on_surface_variant, theme.colors.outline};

  PieSliceStyle defaults{.fill = Brush(Color::Transparent()), .stroke = Brush(theme.colors.surface)};
  Merge(defaults, charts.pie);
  Merge(defaults, cfg.style);
  Validate(defaults.outline);
  const auto data = cfg.data.Data();
  double maximum = 0.0;
  for (const auto& datum : data) maximum = std::max(maximum, datum.value);
  double total = 0.0;
  // Scaling before summation keeps finite input near DBL_MAX from overflowing.
  if (maximum > 0.0) for (const auto& datum : data) total += datum.value / maximum;
  out->slices.reserve(data.size());
  for (const auto& datum : data) {
    PieSliceStyle style{.fill = Brush(palette[StableHash(datum.key) % palette.size()]),
                        .stroke = Brush(theme.colors.surface)};
    Merge(style, charts.pie);
    Merge(style, cfg.style);
    if (const auto found = cfg.slice_styles.find(datum.key); found != cfg.slice_styles.end()) {
      Merge(style, found->second);
    }
    Validate(style.outline);
    const double share = maximum > 0.0 ? (datum.value / maximum) / total : 0.0;
    const double area = maximum > 0.0 ? share : 1.0 / static_cast<double>(data.size());
    out->slices.push_back({datum.key, ChartText(datum.label), datum.value, share, area, std::move(style)});
  }
  return out;
}

PieSurfaceLayout LayoutPieSurface(const PiePresentation& p, Rect bounds) {
  PieSurfaceLayout layout{.bounds = bounds};
  if (bounds.IsEmpty()) return layout;
  layout.center = {bounds.x + bounds.width * 0.5F, bounds.y + bounds.height * 0.5F};
  const float extent = std::min(bounds.width, bounds.height);
  float outline = 0.0F;
  for (const auto& slice : p.slices) outline = std::max(outline, slice.style.outline.width);
  const float margin = p.rounded ? std::min(10.0F, extent * 0.125F) + outline : outline * 0.5F;
  layout.radius = std::max(0.0F, extent * 0.5F - margin);
  layout.inner = layout.radius * p.inner_ratio;
  layout.width = layout.radius - layout.inner;
  layout.mid = (layout.radius + layout.inner) * 0.5F;
  layout.slices.resize(p.slices.size());
  const auto positive = std::count_if(p.slices.begin(), p.slices.end(), [](const PieSlice& s) { return s.area > 0.0; });
  double start = top_angle;
  for (std::size_t i = 0; layout.radius > 0.0F && i < p.slices.size(); ++i) {
    const double sweep = p.slices[i].area * full_circle;
    if (sweep <= 0.0) continue;
    auto& arc = layout.slices[i];
    arc.whole = positive == 1;
    arc.raw_start = start;
    arc.raw_sweep = sweep;
    arc.start = start;
    arc.end = start + sweep;
    if (p.rounded) {
      const double trim = (layout.width * 0.5F + 2.0F) / layout.mid;
      const double inset = arc.whole ? 0.0 : std::min(trim, std::max(0.0, sweep * 0.5 - 0.00005));
      arc.start += inset;
      arc.end -= inset;
      arc.path.MoveTo(Polar(layout.center, layout.mid, arc.start));
      AppendArc(arc.path, layout.center, layout.mid, arc.start, arc.end - arc.start);
      if (arc.whole) arc.path.Close();
    } else {
      arc.path = SectorPath(layout.center, layout.radius, layout.inner, start, sweep, arc.whole);
    }
    start += sweep;
  }
  return layout;
}

void PaintPieSurface(PaintContext& paint, const PiePresentation& p, const PieSurfaceLayout& layout,
                     std::span<const float> hover_progress, std::optional<std::size_t> active_slice,
                     std::optional<Color> center_label_color) {
  if (layout.bounds.IsEmpty()) return;
  const auto progress_of = [&](std::size_t i) -> float {
    return i < hover_progress.size() ? hover_progress[i] : 0.0F;
  };
  ClipGuard clip(paint, layout.bounds);
  paint.FillPath(Path::RoundedRect(layout.bounds, {}), p.background);
  if (layout.radius > 0.0F) {
    if (p.slices.empty()) {
      paint.FillPath(SectorPath(layout.center, layout.radius, layout.inner, top_angle, full_circle, true), p.empty_color);
    }
    if (p.rounded) {
      // Halos sit behind every slice; stable data order also defines the topmost hit target.
      for (std::size_t i = 0; i < layout.slices.size(); ++i) {
        const float progress = progress_of(i);
        if (progress <= 0.0F || layout.slices[i].path.IsEmpty()) continue;
        for (int layer = 3; layer > 0; --layer) {
          auto color = ResolvePieSliceColor(p.slices[i].style.fill, p.text_color);
          color.alpha *= progress * 0.12F / layer;
          paint.StrokePath(layout.slices[i].path, color,
              {.width = SliceStrokeWidth(layout.width, progress) + layer * std::min(4.0F, layout.radius * 0.1F),
               .cap = StrokeCap::Round, .join = StrokeJoin::Round});
        }
      }
    }
    for (std::size_t i = 0; i < layout.slices.size(); ++i) {
      const auto& path = layout.slices[i].path;
      if (path.IsEmpty()) continue;
      const auto& style = p.slices[i].style;
      if (p.rounded) {
        const float width = SliceStrokeWidth(layout.width, progress_of(i));
        if (style.outline.width > 0.0F) paint.StrokePath(path, style.stroke,
            {.width = width + style.outline.width * 2.0F, .cap = StrokeCap::Round, .join = StrokeJoin::Round});
        paint.StrokePath(path, style.fill, {.width = width, .cap = StrokeCap::Round, .join = StrokeJoin::Round});
      } else {
        paint.FillPath(path, style.fill);
        if (style.outline.width > 0.0F) paint.StrokePath(path, style.stroke, style.outline);
      }
    }
    if (p.rounded) {
      const auto active = active_slice ? active_slice : DefaultActiveSlice(p);
      const int percent = active ? static_cast<int>(std::lround(p.slices[*active].share * 100.0)) : 0;
      const float font_size = std::min(30.0F, std::min(layout.radius * 0.3F, layout.inner * 0.65F));
      if (font_size > 0.0F && layout.inner > 0.0F) {
        paint.DrawText({layout.center.x - layout.inner, layout.center.y - font_size, layout.inner * 2.0F, font_size * 2.0F},
            std::to_string(percent) + "%",
            {Font::System(font_size).WithWeight(FontWeight::SemiBold), center_label_color.value_or(p.text_color)},
            {.shaping = p.shaping, .align = TextAlign::Center, .vertical_align = TextVerticalAlign::Center, .wrap = TextWrap::NoWrap});
      }
    }
    if (p.config->data_labels.visible && !p.slices.empty()) {
      const auto& dl = p.config->data_labels;
      const bool donut = p.inner_ratio > 0.0F;
      const float radial_room = donut ? layout.width : layout.radius;
      const float min_room = donut ? 16.0F : 24.0F;
      if (radial_room >= min_room) {
        const float label_r = donut ? layout.mid : (layout.radius * 0.64F);
        const float auto_size = std::clamp(radial_room * 0.24F, 7.5F, 12.0F);
        for (std::size_t i = 0; i < layout.slices.size(); ++i) {
          const auto& geom = layout.slices[i];
          if (geom.path.IsEmpty() || geom.raw_sweep < 0.30) continue;
          const auto& slice = p.slices[i];
          const std::string text = dl.formatter
              ? dl.formatter(slice.value)
              : (std::to_string(static_cast<int>(std::lround(slice.share * 100.0))) + "%");
          if (text.empty()) continue;
          const Color slice_color = ResolvePieSliceColor(slice.style.fill, p.text_color);
          const TextStyle style = dl.text.value_or(
              TextStyle{Font::System(auto_size).WithWeight(FontWeight::SemiBold),
                        ContrastLabelColor(slice_color, p.text_color)});
          const auto metrics = MeasureChartTextRun(text, style, p.shaping, nullptr);
          const float arc_chord = geom.whole ? (layout.radius * 1.4F)
                                             : (2.0F * label_r * static_cast<float>(std::sin(std::min(geom.raw_sweep, std::numbers::pi_v<double>) * 0.5)));
          if (!geom.whole && arc_chord < metrics.advance + 4.0F) continue;
          const double mid_angle = geom.raw_start + geom.raw_sweep * 0.5;
          const Point pt = geom.whole && !donut ? layout.center : Polar(layout.center, label_r, mid_angle);
          const float w = std::max(metrics.advance + 8.0F, 24.0F);
          const float h = std::max(metrics.font_metrics.LineHeight() + 2.0F, 12.0F);
          paint.DrawText({pt.x - w * 0.5F, pt.y - h * 0.5F, w, h}, text, style,
                         {.shaping = p.shaping, .align = TextAlign::Center,
                          .vertical_align = TextVerticalAlign::Center, .wrap = TextWrap::NoWrap});
        }
      }
    }
  }
}

[[huxerui::composable]] View BuildPieChart(std::shared_ptr<const PieConfig> config) {
  ValidatePieConfig(*config);
  const auto presentation = UsePiePresentation(config);
  auto summary = UseString(config->accessibility.summary);
  if (summary.empty()) {
    if (presentation->slices.empty()) summary = UseString(::charts::strings::empty);
    for (const auto& slice : presentation->slices) {
      if (!summary.empty()) summary += ", ";
      summary += slice.label + " " + std::to_string(static_cast<int>(std::lround(slice.share * 100.0))) + "%";
    }
  }
  View plot = Canvas([](PaintContext&, Size) {})
      .With(PieSurface{presentation}, Grow(), Semantics{.role = SemanticRole::Image, .label = summary});
  View content = plot;
  if (config->legend.visible && !presentation->slices.empty()) {
    Views items;
    for (const auto& slice : presentation->slices) {
      const int pct = static_cast<int>(std::lround(slice.share * 100.0));
      items.Add(Row {
        Canvas([fill = slice.style.fill](PaintContext& paint, Size size) {
          paint.DrawRect({1.0F, 1.0F, std::max(0.0F, size.width - 2.0F), std::max(0.0F, size.height - 2.0F)},
                         fill, CornerRadii{2.0F});
        }).With(Frame{.width = 12.0F, .height = 12.0F}),
        Text(slice.label + " " + std::to_string(pct) + "%").Style(presentation->legend_text),
      }.With(Spacing(6.0F), CrossAlign(CrossAxisAlignment::Center), Padding(2.0F)).Key(slice.key));
    }
    View legend = Flow {items}.With(Spacing(presentation->legend_spacing));
    switch (config->legend.placement) {
      case ChartLegendPlacement::Top: content = Column {legend, plot}.With(Grow(), Spacing(presentation->spacing)); break;
      case ChartLegendPlacement::Bottom: content = Column {plot, legend}.With(Grow(), Spacing(presentation->spacing)); break;
      case ChartLegendPlacement::Start: content = Row {legend, plot}.With(Grow(), Spacing(presentation->spacing)); break;
      case ChartLegendPlacement::End: content = Row {plot, legend}.With(Grow(), Spacing(presentation->spacing)); break;
    }
  }
  if (presentation->title.empty()) return content;
  return Column {
    Text(presentation->title, TextRole::Title).Style(presentation->title_style),
    content,
  }.With(Spacing(presentation->spacing), CrossAlign(CrossAxisAlignment::Stretch));
}

} // namespace huxerui::charts_detail
