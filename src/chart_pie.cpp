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

float RadiusFraction(const SectorSpec& config, double value, ChartNumericDomain domain) {
  const auto f = std::clamp(AxisFraction(*config.radius_axis, value, domain), 0.0, 1.0);
  return static_cast<float>(config.scale == PolarAreaScale::Area ? std::sqrt(f) : f);
}

double StartAngle(const SectorSpec& config) {
  return std::remainder(config.start_angle, 360.0) * full_circle / 360.0;
}

std::optional<std::size_t> DefaultActiveSlice(const PiePresentation& p) {
  std::optional<std::size_t> largest;
  for (std::size_t i = 0; i < p.slices.size(); ++i) {
    if (!p.slices[i].HasSector()) continue;
    if (!largest || p.slices[i].share > p.slices[*largest].share) largest = i;
  }
  return largest;
}

/// Inputs for the retained pie surface and its hover feedback.
struct PieSurface {
  /// Resolved text and slices in the order used for hover tracking.
  std::shared_ptr<const PiePresentation> presentation;
  /// Retained View input and the anchored popup services for this chart.
  std::shared_ptr<const PieConfig> config;
  PopupHandle popup;
  ViewHandle target;
  TooltipStyle tooltip;
  std::string summary;
  class Extension;
};

class PieSurface::Extension final : public NodeExtension {
public:
  Extension(ViewNode&, const PieSurface& spec) : spec_(spec), color_from_(P().text_color), color_to_(P().text_color) {
    SyncMotion();
  }

  ~Extension() override { Dismiss(); }

  void Update(ViewNode&, const PieSurface& spec) {
    if (spec.config->animation.enabled && spec.config->data != spec_.config->data && !spec.presentation->reduced_motion) {
      reveal_.Set(0.0F);
      reveal_.AnimateTo(1.0F, spec.config->animation.update);
    }
    spec_ = spec;
    if (cursor_ && !Find(cursor_)) cursor_.reset();
    pending_ = true;
    SyncMotion();
    dirty_ = true;
    InvalidatePaint(PaintInvalidation::Both);
  }

  PaintInvalidation PrepareGeometry(ViewNode& node, TextMeasurer& measurer) override {
    const auto bounds = node.ContentBounds();
    if (bounds == layout_.bounds && !dirty_) return PaintInvalidation::None;
    dirty_ = false;
    layout_ = LayoutPieSurface(P(), bounds, &measurer);
    InvalidateSemantics();
    if (pointer_) SetHover(node.IsEnabled() ? Hit(*pointer_) : std::nullopt);
    return PaintInvalidation::Both;
  }

  FrameResult OnFrame(ViewNode& node, const FrameInfo& frame) override {
    enabled_ = node.IsEnabled();
    if (!enabled_) { pointer_.reset(); cursor_.reset(); pressed_.reset(); SetHover(std::nullopt); Dismiss(); }
    if (pending_ && !dirty_) {
      pending_ = false;
      if (reported_ != hovered_) {
        reported_ = hovered_;
        const auto hit = Find(hovered_);
        EmitEvent<ChartEvents::HoverChanged>(hit ? std::optional(Info(*hit)) : std::nullopt);
      }
      ShowDetails();
    }
    auto policy = frame;
    policy.reduced_motion = policy.reduced_motion || P().reduced_motion;
    auto label = color_progress_.Advance(policy);
    const auto reveal = reveal_.Advance(policy);
    bool changed = label.changed || reveal.changed;
    bool running = label.needs_frame || reveal.needs_frame || pending_;
    for (auto& [key, motion] : motions_) {
      const auto next = motion.Advance(policy);
      changed = changed || next.changed;
      running = running || next.needs_frame;
    }
    if (changed) InvalidatePaint(PaintInvalidation::Both);
    // Geometry is prepared after OnFrame and may retarget hover without a new pointer event.
    const bool rehit = pointer_ && (dirty_ || node.ContentBounds() != layout_.bounds);
    return {.needs_frame = running || rehit};
  }

  bool HoverHitTest(ViewNode&, Point point) const override { return layout_.bounds.Contains(point); }

  void OnHover(ViewNode& node, const HoverEvent& event) override {
    pointer_ = event.type == HoverEventType::Leave ? std::nullopt : std::optional(event.position);
    SetHover(pointer_ && node.IsEnabled() ? Hit(*pointer_) : std::nullopt);
  }

  bool HitTest(ViewNode&, Point point) const override { return Hit(point).has_value(); }

  PointerResult OnPointer(ViewNode& node, const PointerEvent& event) override {
    if (!node.IsEnabled() || event.type == PointerEventType::Cancel) {
      pressed_.reset();
      return PointerResult::Ignored;
    }
    if (event.type == PointerEventType::Down) {
      pressed_.reset();
      const auto hit = Hit(event.position);
      if (!hit || event.changed_button != PointerButton::Primary || event.pressed_buttons != PointerButton::Primary)
        return PointerResult::Ignored;
      down_ = event.position;
      pointer_id_ = event.pointer_id;
      pressed_ = P().slices[*hit].key;
      return PointerResult::Observe;
    }
    if (!pressed_ || pointer_id_ != event.pointer_id) return PointerResult::Ignored;
    if (event.type == PointerEventType::Move && event.pressed_buttons == PointerButton::Primary &&
        std::hypot(event.position.x - down_.x, event.position.y - down_.y) <= 8) return PointerResult::Observe;
    const auto key = std::exchange(pressed_, std::nullopt);
    const auto hit = Hit(event.position);
    if (event.type != PointerEventType::Up || event.changed_button != PointerButton::Primary ||
        event.pressed_buttons != PointerButton::None || !hit || key != P().slices[*hit].key) return PointerResult::Ignored;
    MoveCursor(*hit, true);
    return PointerResult::Handled;
  }

  void OnFocusChanged(ViewNode&, bool focused, bool) override {
    if (focused) return;
    cursor_.reset();
    Dismiss();
    InvalidatePaint(PaintInvalidation::Both);
  }

  bool OnKey(ViewNode& node, const KeyEvent& event) override {
    if (!node.IsEnabled() || event.type != KeyEventType::Down || event.modifiers.control ||
        event.modifiers.alt || event.modifiers.meta) return false;
    if (event.key == Key::Escape) {
      cursor_.reset();
      Dismiss();
      InvalidatePaint(PaintInvalidation::Both);
      return true;
    }
    auto current = Find(cursor_);
    if (!current) for (std::size_t i = 0; i < P().slices.size(); ++i) if (Selected(i)) current = i;
    if (event.key == Key::Enter || event.key == Key::Space) {
      if (!current || !P().slices[*current].HasSector()) return false;
      MoveCursor(*current, true);
      return true;
    }
    const bool back = event.key == Key::ArrowLeft || event.key == Key::ArrowUp || event.key == Key::End;
    if (!back && event.key != Key::Home && event.key != Key::ArrowRight && event.key != Key::ArrowDown) return false;
    const auto count = static_cast<std::ptrdiff_t>(P().slices.size());
    if (event.key == Key::Home || event.key == Key::End) current.reset();
    auto i = current ? static_cast<std::ptrdiff_t>(*current) : back ? count : -1;
    while ((i += back ? -1 : 1) >= 0 && i < count) {
      if (!P().slices[i].HasSector()) continue;
      MoveCursor(static_cast<std::size_t>(i), false);
      return true;
    }
    return false;
  }

  void BuildSemantics(SemanticBuilder& builder) const override {
    builder.SetOwner(Semantics{.role = SemanticRole::Image, .label = spec_.summary});
    std::size_t count = 0;
    for (std::size_t i = 0; i < layout_.slices.size() && count < spec_.config->accessibility.max_data_nodes; ++i) {
      if (layout_.slices[i].path.IsEmpty()) continue;
      const auto& slice = P().slices[i];
      const auto id = StableHash(slice.key) | 1ULL;
      builder.AddChild(id, Anchor(i), Semantics{.role = SemanticRole::Generic, .label = slice.label,
          .value = Number(slice.value), .selected = Selected(i)}, enabled_);
      if (enabled_) {
        builder.AddAction(id, SemanticActionKind::Activate);
        builder.AddAction(id, SemanticActionKind::Focus);
      }
      ++count;
    }
  }

  bool OnSemanticAction(std::uint64_t id, const SemanticAction& action) override {
    if (!enabled_ || (action.kind != SemanticActionKind::Activate && action.kind != SemanticActionKind::Focus)) return false;
    for (std::size_t i = 0; i < P().slices.size(); ++i) {
      if (P().slices[i].HasSector() && id == (StableHash(P().slices[i].key) | 1ULL)) {
        MoveCursor(i, action.kind == SemanticActionKind::Activate);
        return true;
      }
    }
    return false;
  }

  void PaintBehindContent(const ViewNode&, PaintContext& paint) const override {
    std::vector<float> progress;
    progress.reserve(P().slices.size());
    for (const auto& slice : P().slices) {
      progress.push_back(motions_.at(slice.key).Value());
    }
    const float scale = reveal_.Value();
    if (scale <= 0) return;
    struct Restore {
      PaintContext& paint;
      bool active;
      ~Restore() { if (active) paint.PopTransform(); }
    };
    if (scale < 1) paint.PushTransform({scale, 0, 0, scale, layout_.center.x * (1 - scale), layout_.center.y * (1 - scale)});
    Restore restore{paint, scale < 1};
    PaintPieSurface(paint, P(), layout_, progress, ActiveSlice(), LabelColor());
    for (std::size_t i = 0; i < layout_.slices.size(); ++i) {
      if (!Selected(i) && cursor_ != P().slices[i].key && (P().rounded || hovered_ != P().slices[i].key)) continue;
      const auto& arc = layout_.slices[i];
      if (arc.path.IsEmpty()) continue;
      if (P().rounded) {
        paint.StrokePath(arc.path, P().text_color, {.width = 2.0F, .cap = StrokeCap::Round});
      } else paint.StrokePath(arc.path, P().text_color, {.width = 2.0F});
    }
  }

private:
  const PiePresentation& P() const { return *spec_.presentation; }

  bool Selected(std::size_t i) const {
    const auto& selection = spec_.config->selection;
    return selection && selection->series_key.empty() && selection->datum_key == P().slices[i].key;
  }

  std::optional<std::size_t> Find(const std::optional<std::string>& key) const {
    if (key) for (std::size_t i = 0; i < P().slices.size(); ++i)
      if (key == P().slices[i].key && P().slices[i].HasSector()) return i;
    return {};
  }

  ChartDatumInfo Info(std::size_t i) const {
    const auto& slice = P().slices[i];
    return {.identity = {"", slice.key}, .datum_index = i, .value = ChartSliceValue{slice.value, slice.share}};
  }

  Rect Anchor(std::size_t i) const {
    const auto& arc = layout_.slices[i];
    const auto pt = Polar(layout_.center, (arc.radius + layout_.inner) / 2, arc.raw_start + arc.raw_sweep / 2);
    return Rect{pt.x - 6, pt.y - 6, 12, 12}.Intersection(layout_.bounds);
  }

  void MoveCursor(std::size_t i, bool activate) {
    cursor_ = P().slices[i].key;
    ShowDetails();
    InvalidatePaint(PaintInvalidation::Both);
    if (activate) EmitEvent<ChartEvents::SelectionRequested>(Info(i));
  }

  void Dismiss() {
    if (popup_) spec_.popup.Dismiss(*popup_);
    popup_.reset();
  }

  void ShowDetails() {
    const auto hit = Find(hovered_ ? hovered_ : cursor_);
    if (!enabled_ || !spec_.config->tooltip.enabled || !hit || *hit >= layout_.slices.size()) { Dismiss(); return; }
    const auto& slice = P().slices[*hit];
    const auto style = spec_.tooltip;
    const ChartTooltipContext context{Info(*hit), {}, slice.label, Number(slice.value) + " (" + Number(slice.share * 100) + "%)"};
    ViewFactory factory = [context, style, custom = spec_.config->tooltip.content] {
      if (custom) return custom(context);
      return Text(context.position_text + ": " + context.value_text).Style(style.text_style)
          .With(Padding(style.padding), Background(style.background), CornerRadius(style.corner_radii));
    };
    if (popup_ && spec_.popup.UpdateAnchor(*popup_, Anchor(*hit))) spec_.popup.Update(*popup_, factory);
    else popup_ = spec_.popup.ShowAtAnchor(spec_.target, Anchor(*hit), factory,
        {.placement = style.placement, .gap = style.gap, .viewport_margin = style.viewport_margin,
         .dismiss_on_outside_press = false, .dismiss_on_cancel = false, .retain_anchor_focus = true});
  }

  float StrokeWidth(std::size_t i) const {
    return SliceStrokeWidth(layout_.width, motions_.at(P().slices[i].key).Value());
  }

  std::optional<std::size_t> Hit(Point point) const {
    if (layout_.radius <= 0.0F) return std::nullopt;
    const double distance = std::hypot(point.x - layout_.center.x, point.y - layout_.center.y);
    double angle = std::atan2(point.y - layout_.center.y, point.x - layout_.center.x);
    angle += std::round((StartAngle(*P().config) - angle) / full_circle) * full_circle;
    for (std::size_t i = layout_.slices.size(); i-- > 0;) {
      const auto& arc = layout_.slices[i];
      if (arc.path.IsEmpty()) continue;
      if (!P().rounded) {
        if (arc.path.Contains(point, PathFillRule::NonZero)) return i;
        continue;
      }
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
      if (!P().slices[i].HasSector()) continue;
      if (hovered_ == P().slices[i].key) return i;
      if (!hovered_ && (cursor_ == P().slices[i].key || (!cursor_ && Selected(i)))) return i;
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
      found_hover = found_hover || (slice.HasSector() && hovered_ == slice.key);
    }
    std::erase_if(motions_, [&](const auto& item) { return !keys.contains(item.first); });
    if (!found_hover) hovered_.reset();
    TargetMotion();
  }

  void SetHover(std::optional<std::size_t> index) {
    const auto key = index ? std::optional(P().slices[*index].key) : std::nullopt;
    if (hovered_ == key) return;
    hovered_ = key;
    pending_ = true;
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

  /// Transient keys survive snapshot reordering. Popup and motion state belong to the mounted node.
  std::optional<std::string> cursor_;
  std::optional<std::string> pressed_;
  std::optional<std::string> reported_;
  std::optional<LayerId> popup_;
  MotionController reveal_{1.0F};
  Point down_;
  std::int64_t pointer_id_ = 0;
  bool enabled_ = true;
  bool pending_ = false;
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

void ValidatePieConfig(const SectorSpec& config) {
  if (config.radius_axis) {
    const auto& axis = *config.radius_axis;
    Require(!Access::Category(axis) && !Access::Base(axis) && !Access::Time(axis),
            "Polar area charts require a linear radius axis");
  }
  Require(std::isfinite(config.start_angle), "Slice start angle must be finite");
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
    std::shared_ptr<const SectorSpec> config, const ThemeSpec& theme, const ChartTheme& charts,
    const TextShapingOptions& shaping) {
  auto out = std::make_shared<PiePresentation>();
  out->config = std::move(config);
  const auto& cfg = *out->config;
  auto theme_style = charts.pie;
  if (cfg.radius_axis) {
    theme_style = {.fill = charts.polar_area.fill, .stroke = charts.polar_area.stroke,
                   .stroke_style = charts.polar_area.stroke_style};
  }
  out->rounded = cfg.style.rounded_caps.value_or(theme_style.rounded_caps.value_or(false));
  out->inner_ratio = cfg.style.inner_radius.value_or(theme_style.inner_radius.value_or(0.0F));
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
  Merge(defaults, theme_style);
  Merge(defaults, cfg.style);
  Validate(defaults.outline);
  const auto data = cfg.data.Data();
  double maximum = 0.0;
  const auto visible = std::count_if(data.begin(), data.end(), [](const auto& item) { return item.visible; });
  for (const auto& datum : data) if (datum.visible) maximum = std::max(maximum, datum.value);
  double total = 0.0;
  // Scaling before summation keeps finite input near DBL_MAX from overflowing.
  if (maximum > 0.0) for (const auto& datum : data) if (datum.visible) total += datum.value / maximum;
  ChartNumericDomain radius_domain;
  if (cfg.radius_axis) {
    const auto& axis = *cfg.radius_axis;
    out->grid_color = cfg.appearance.axis.grid.value_or(charts.common.axis.grid.value_or(theme.colors.outline));
    out->radial_text = cfg.appearance.axis.text.value_or(charts.common.axis.text.value_or(
        TextStyle{Font::System(theme.typography.body_small), theme.colors.on_surface_variant}));
    radius_domain = ScaleDomain(axis, 0.0, maximum > 0 ? maximum : 1.0);
    if (Access::Visible(axis)) {
      if (Access::Ticks(axis).empty()) {
        for (double value : ScaleTicks(axis, radius_domain, Access::Count(axis)))
          out->radial_ticks.push_back({value, Format(axis, value)});
      } else {
        for (const auto& tick : Access::Ticks(axis)) {
          if (tick.value < radius_domain.min || tick.value > radius_domain.max) continue;
          out->radial_ticks.push_back({tick.value, tick.label ? ChartText(*tick.label) : Format(axis, tick.value)});
        }
      }
      for (auto& tick : out->radial_ticks) tick.position = RadiusFraction(cfg, tick.value, radius_domain);
    }
  }
  out->slices.reserve(data.size());
  for (const auto& datum : data) {
    PieSliceStyle style{.fill = Brush(palette[StableHash(datum.key) % palette.size()]),
                        .stroke = Brush(theme.colors.surface)};
    Merge(style, theme_style);
    Merge(style, cfg.style);
    if (const auto found = cfg.slice_styles.find(datum.key); found != cfg.slice_styles.end()) {
      Merge(style, found->second);
    }
    Validate(style.outline);
    const double share = datum.visible && maximum > 0.0 ? (datum.value / maximum) / total : 0.0;
    const double area = !datum.visible ? 0.0 : !cfg.radius_axis && maximum > 0.0 ? share : 1.0 / static_cast<double>(visible);
    const auto radius = cfg.radius_axis ? RadiusFraction(cfg, datum.value, radius_domain) : 1.0F;
    out->slices.push_back({datum.key, ChartText(datum.label), datum.value, share, area, std::move(style), datum.visible, radius});
  }
  return out;
}

std::string SliceLegend(const PieSlice& slice, ChartLegendValue value) {
  if (value == ChartLegendValue::None) return slice.label;
  if (value == ChartLegendValue::Raw) return slice.label + " " + Number(slice.value);
  return slice.label + " " + std::to_string(static_cast<int>(std::lround(slice.share * 100.0))) + "%";
}

PieSurfaceLayout LayoutPieSurface(const PiePresentation& p, Rect bounds, TextMeasurer* measurer) {
  PieSurfaceLayout layout{.bounds = bounds};
  if (bounds.IsEmpty()) return layout;
  layout.center = {bounds.x + bounds.width * 0.5F, bounds.y + bounds.height * 0.5F};
  const float extent = std::min(bounds.width, bounds.height);
  float outline = 0.0F;
  for (const auto& slice : p.slices) outline = std::max(outline, slice.style.outline.width);
  const float margin = p.rounded ? std::min(10.0F, extent * 0.125F) + outline : outline * 0.5F;
  layout.radius = std::max(0.0F, extent * 0.5F - margin);
  const auto& dl = p.config->data_labels;
  const bool outside = dl.visible && dl.position == ChartLabelPosition::Outside;
  if (outside) layout.radius = std::min(layout.radius, std::min(bounds.width * 0.31F, bounds.height * 0.38F));
  layout.inner = layout.radius * p.inner_ratio;
  layout.width = layout.radius - layout.inner;
  layout.mid = (layout.radius + layout.inner) * 0.5F;
  layout.slices.resize(p.slices.size());
  const auto positive = std::count_if(p.slices.begin(), p.slices.end(), [](const PieSlice& s) { return s.area > 0.0; });
  double start = StartAngle(*p.config);
  for (std::size_t i = 0; layout.radius > 0.0F && i < p.slices.size(); ++i) {
    const double sweep = p.slices[i].area * full_circle;
    if (sweep <= 0.0) continue;
    auto& arc = layout.slices[i];
    arc.radius = layout.radius * p.slices[i].radius_fraction;
    if (arc.radius <= 0) { start += sweep; continue; }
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
      arc.path = SectorPath(layout.center, arc.radius, layout.inner, start, sweep, arc.whole);
    }
    start += sweep;
  }
  if (layout.radius <= 0) return layout;
  if (p.config->radius_axis && Access::Labels(*p.config->radius_axis)) {
    for (const auto& tick : p.radial_ticks) {
      if (tick.position <= 0 || tick.text.empty()) continue;
      const auto metrics = MeasureChartTextRun(tick.text, p.radial_text, p.shaping, measurer);
      const Rect box{layout.center.x + 2, layout.center.y - layout.radius * tick.position,
                     metrics.advance + 4, metrics.font_metrics.LineHeight() + 1};
      if (box.x + box.width > bounds.x + bounds.width || box.y + box.height > layout.center.y) continue;
      if (!layout.labels.empty() && layout.labels.back().bounds.Intersects(box)) continue;
      layout.labels.push_back({box, tick.text, p.radial_text, std::nullopt});
    }
  }
  if (!dl.visible) return layout;
  const float auto_size = std::clamp(layout.width * 0.24F, 7.5F, 12.0F);
  for (std::size_t i = 0; i < layout.slices.size(); ++i) {
    const auto& arc = layout.slices[i];
    if (arc.path.IsEmpty() || (!outside && arc.raw_sweep < 0.30)) continue;
    const auto& slice = p.slices[i];
    const auto text = dl.formatter ? dl.formatter(slice.value) : (dl.value == ChartLabelValue::Raw || (p.config->radius_axis && dl.value == ChartLabelValue::Auto)) ? Number(slice.value) :
        std::to_string(static_cast<int>(std::lround(slice.share * 100.0))) + "%";
    if (text.empty()) continue;
    const auto color = ResolvePieSliceColor(slice.style.fill, p.text_color);
    const auto style = dl.text.value_or(TextStyle{Font::System(auto_size).WithWeight(FontWeight::SemiBold),
        outside ? p.text_color : ContrastLabelColor(color, p.text_color)});
    const auto metrics = MeasureChartTextRun(text, style, p.shaping, measurer);
    const auto w = std::max(24.0F, metrics.advance + 8), h = std::max(12.0F, metrics.font_metrics.LineHeight() + 2);
    const auto angle = arc.raw_start + arc.raw_sweep / 2;
    const auto r = layout.inner ? layout.mid : arc.radius * 0.64F;
    if (!outside && (layout.width < h || (!arc.whole && 2 * r * std::sin(std::min(arc.raw_sweep, full_circle / 2) / 2) < w - 4)))
      continue;
    auto point = arc.whole && !layout.inner && !outside ? layout.center : Polar(layout.center, outside ? layout.radius + 10 : r, angle);
    if (outside) point.x += std::cos(angle) < 0 ? -w / 2 : w / 2;
    if (dl.position == ChartLabelPosition::Above) point.y -= h;
    if (dl.position == ChartLabelPosition::Below) point.y += h;
    if (w > bounds.width || h > bounds.height) continue;
    Rect box{std::clamp(point.x - w / 2, bounds.x, bounds.x + (bounds.width - w)),
             std::clamp(point.y - h / 2, bounds.y, bounds.y + (bounds.height - h)), w, h};
    if (dl.avoid_overlap && std::any_of(layout.labels.begin(), layout.labels.end(),
        [&](const auto& label) { return label.bounds.Intersects(box); })) continue;
    layout.labels.push_back({box, text, style, outside && dl.leader_lines ?
        std::optional(Polar(layout.center, arc.radius, angle)) : std::nullopt});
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
    if (p.config->radius_axis) {
      const auto& axis = *p.config->radius_axis;
      for (const auto& tick : p.radial_ticks) {
        if (tick.position <= 0) continue;
        const auto r = layout.radius * tick.position;
        if (Access::Grid(axis)) {
          const auto ring = SectorPath(layout.center, r, 0, 0, full_circle, true);
          paint.StrokePath(ring, p.grid_color, {.width = 1.0F});
        }
      }
    }
    if (!p.config->radius_axis && !DefaultActiveSlice(p)) {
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
    for (const auto& label : layout.labels) {
      const auto box = label.bounds;
      if (label.leader) {
        const bool right = box.x >= layout.center.x;
        const Point end{right ? box.x : box.x + box.width, box.y + box.height / 2};
        paint.DrawLine(*label.leader, end, p.text_color, {.width = 1.0F});
      }
      paint.DrawText(box, label.text, label.style, {.shaping = p.shaping, .align = TextAlign::Center,
                     .vertical_align = TextVerticalAlign::Center, .wrap = TextWrap::NoWrap});
    }
  }
}

[[huxerui::composable]] View BuildPieChart(std::shared_ptr<const PieConfig> config) {
  ValidatePieConfig(*config);
  Require(config->accessibility.max_data_nodes >= 1 && config->accessibility.max_data_nodes <= 512,
          "Slice accessibility budget must be between 1 and 512");
  Require(std::isfinite(config->animation.update.duration) && config->animation.update.duration >= 0,
          "Invalid pie animation duration");
  const auto presentation = UsePiePresentation(config);
  auto summary = UseString(config->accessibility.summary);
  if (summary.empty()) {
    for (const auto& slice : presentation->slices) {
      if (!slice.visible) continue;
      if (!summary.empty()) summary += ", ";
      summary += SliceLegend(slice, config->radius_axis ? ChartLegendValue::Raw : ChartLegendValue::Percentage);
    }
    if (summary.empty()) summary = UseString(::charts::strings::empty);
  }
  const auto events = UseEvents();
  const auto target = UseViewHandle();
  View plot = Canvas([](PaintContext&, Size) {})
      .With(PieSurface{presentation, config, UsePopup(), target, UseEnvironment<TooltipStyle>(), summary},
            target, Grow(), Focusable())
      .On<ChartEvents::SelectionRequested>([events](const ChartDatumInfo& info) { events.Emit<ChartEvents::SelectionRequested>(info); })
      .On<ChartEvents::HoverChanged>([events](const std::optional<ChartDatumInfo>& info) { events.Emit<ChartEvents::HoverChanged>(info); });
  View content = plot;
  if (config->legend.visible && !presentation->slices.empty()) {
    Views items;
    for (const auto& slice : presentation->slices) {
      View item = Row {
        Canvas([fill = slice.style.fill](PaintContext& paint, Size size) {
          paint.DrawRect({1.0F, 1.0F, std::max(0.0F, size.width - 2.0F), std::max(0.0F, size.height - 2.0F)},
                         fill, CornerRadii{2.0F});
        }).With(Frame{.width = 12.0F, .height = 12.0F}),
        Text(SliceLegend(slice, config->legend.value)).Style(presentation->legend_text),
      }.With(Spacing(6.0F), CrossAlign(CrossAxisAlignment::Center), Padding(2.0F), Opacity(slice.visible ? 1.0F : 0.45F));
      if (config->legend.interactive) {
        item = std::move(item)
            .OnClick([events, key = slice.key, visible = slice.visible] {
              events.Emit<ChartEvents::SliceVisibilityRequested>(ChartSliceVisibilityRequest{key, !visible});
            })
            .With(Semantics{.role = SemanticRole::Checkbox, .label = slice.label,
                .checked = slice.visible ? SemanticCheckedState::Checked : SemanticCheckedState::Unchecked,
                .descendants = SemanticDescendantPolicy::Exclude});
      }
      items.Add(std::move(item).Key(slice.key));
    }
    View legend = Flow {items}.With(Spacing(presentation->legend_spacing));
    switch (config->legend.placement) {
      case ChartLegendPlacement::Top: content = Column {legend, plot}.With(Grow(), Spacing(presentation->spacing), CrossAlign(CrossAxisAlignment::Stretch)); break;
      case ChartLegendPlacement::Bottom: content = Column {plot, legend}.With(Grow(), Spacing(presentation->spacing), CrossAlign(CrossAxisAlignment::Stretch)); break;
      case ChartLegendPlacement::Start: content = Row {legend, plot}.With(Grow(), Spacing(presentation->spacing), CrossAlign(CrossAxisAlignment::Stretch)); break;
      case ChartLegendPlacement::End: content = Row {plot, legend}.With(Grow(), Spacing(presentation->spacing), CrossAlign(CrossAxisAlignment::Stretch)); break;
    }
  }
  if (presentation->title.empty()) return content;
  return Column {
    Text(presentation->title, TextRole::Title).Style(presentation->title_style),
    content,
  }.With(Spacing(presentation->spacing), CrossAlign(CrossAxisAlignment::Stretch));
}

} // namespace huxerui::charts_detail
