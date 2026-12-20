#include "chart_internal.h"
#include <charts_resources.h>
#include <huxerui/gesture.h>

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace huxerui::charts_detail {
namespace {

// Absence means inheritance; explicit false, zero and transparent values must still override earlier layers.
template <class T> void Override(std::optional<T>& target, const std::optional<T>& source) {
  if (source) target = source;
}

void Merge(ChartMarkerStyle& a, const ChartMarkerStyle& b) {
  Override(a.shape, b.shape);
  Override(a.visible, b.visible);
  Override(a.area, b.area);
  Override(a.fill, b.fill);
  Override(a.stroke, b.stroke);
  Override(a.stroke_style, b.stroke_style);
}

void Merge(ChartStyle& a, const ChartStyle& b) {
  Override(a.background, b.background);
  Override(a.title, b.title);
  Override(a.axis.line, b.axis.line);
  Override(a.axis.grid, b.axis.grid);
  Override(a.axis.text, b.axis.text);
  Override(a.axis.width, b.axis.width);
  Override(a.legend.text, b.legend.text);
  Override(a.legend.spacing, b.legend.spacing);
  Override(a.interaction.highlight, b.interaction.highlight);
  Override(a.interaction.width, b.interaction.width);
  Override(a.interaction.hit_slop, b.interaction.hit_slop);
}

void Merge(MarkStyle& out, const SeriesStyle& style) {
  std::visit([&](const auto& value) {
    if constexpr (requires { value.fill; }) if (value.fill) out.fill = *value.fill;
    if constexpr (requires { value.stroke; }) if (value.stroke) out.stroke = *value.stroke;
    if constexpr (requires { value.stroke_style; }) if (value.stroke_style) out.stroke_style = *value.stroke_style;
    if constexpr (requires { value.marker; }) Merge(out.marker, value.marker);
    if constexpr (requires { value.corner_radius; }) if (value.corner_radius) out.corner_radius = *value.corner_radius;
  }, style);
}

void Nonnegative(float value) { Require(std::isfinite(value) && value >= 0.0F, "Chart style dimensions must be finite and nonnegative"); }

void ValidateStroke(const StrokeStyle& style) {
  Nonnegative(style.width);
  Require(std::isfinite(style.miter_limit) && style.miter_limit >= 1.0F && std::isfinite(style.dash_offset), "Invalid chart stroke style");
  for (auto value : style.dash_pattern) Nonnegative(value);
}

std::string IdentityKey(const ChartDatumIdentity& identity) {
  // Prefix the first key's length so arbitrary separators inside either key cannot make two pairs ambiguous.
  return std::to_string(identity.series_key.size()) + ":" + identity.series_key + identity.datum_key;
}

Brush WithOpacity(const Brush& brush, float opacity) {
  return std::visit([&](auto source) -> Brush {
    if constexpr (std::is_same_v<decltype(source), Color>) source.alpha *= opacity;
    else for (auto& stop : source.stops) stop.color.alpha *= opacity;
    return source;
  }, brush.Get());
}

bool SameMarkerGeometry(const std::vector<ChartMarkerStyle>& a, const std::vector<ChartMarkerStyle>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (a[i].area != b[i].area || a[i].shape != b[i].shape || a[i].visible != b[i].visible) return false;
  }
  return true;
}

std::shared_ptr<const Presentation> UsePresentation(std::shared_ptr<const Config> config) {
  const auto theme = UseTheme();
  const auto charts = UseEnvironment<ChartTheme>();
  TextShapingOptions shaping;
  shaping.locale = std::string(UseEnvironment<Locale>().LanguageTag());
  auto presentation = ResolvePresentation(
      std::move(config), theme, charts, shaping, UseString(::charts::strings::empty));
  const auto& interaction = presentation->style.interaction;
  Nonnegative(*interaction.width);
  Nonnegative(*interaction.hit_slop);
  Require(*interaction.hit_slop <= 128.0F, "Chart hit slop cannot exceed 128 DIPs");
  return presentation;
}

Size LabelExtent(const TickLayout& tick, float rotation) {
  const float radians = rotation * 0.01745329252F;
  const float c = std::abs(std::cos(radians));
  const float s = std::abs(std::sin(radians));
  const float h = tick.metrics.font_metrics.LineHeight();
  return {c * tick.metrics.advance + s * h, s * tick.metrics.advance + c * h};
}

std::vector<TickLayout> Ticks(const ChartAxis& axis, ChartNumericDomain domain, float length,
                            const Presentation& p, bool x, TextMeasurer* measurer, bool secondary = false) {
  // Tick count is a density hint. LayoutCartesianSurface performs final label collision checks using measured text.
  std::vector<TickLayout> result;
  if (!Access::Visible(axis)) return result;
  const auto& explicit_labels = secondary ? p.secondary_tick_labels : x ? p.x_tick_labels : p.y_tick_labels;
  if (Access::Category(axis)) {
    const auto& categories = !x && p.config->heatmap ? p.rows : p.categories;
    const auto first = static_cast<std::size_t>(std::max(0.0, std::ceil(domain.min)));
    const auto end = std::min(categories.size(), static_cast<std::size_t>(std::floor(domain.max) + 1));
    const auto count = end > first ? end - first : 0;
    const auto budget = std::max<std::size_t>(2, std::min<std::size_t>(Access::Count(axis), static_cast<std::size_t>(std::max(2.0F, length / 32.0F))));
    const auto stride = std::max<std::size_t>(1, (count + budget - 1) / budget);
    for (std::size_t i = first; i < end; i += stride) result.push_back({static_cast<double>(i), categories[i]});
  } else if (!Access::Ticks(axis).empty()) {
    const auto& ticks = Access::Ticks(axis);
    for (std::size_t i = 0; i < ticks.size(); ++i) {
      const double v = ScaleValue(axis, ticks[i].value);
      if (v >= domain.min && v <= domain.max)
        result.push_back({v, explicit_labels[i] ? *explicit_labels[i] : Format(axis, ticks[i].value)});
    }
  } else {
    const auto count = std::max<std::size_t>(2, std::min<std::size_t>(Access::Count(axis),
        static_cast<std::size_t>(std::max(2.0F, length / 64.0F))));
    for (double value : ScaleTicks(axis, domain, count)) {
      const double raw = Access::Base(axis) ? std::pow(Access::Base(axis), value) : value;
      if (std::isfinite(raw) && (!Access::Base(axis) || raw > 0)) result.push_back({value, Format(axis, raw)});
    }
  }
  if (Access::Reversed(axis)) std::reverse(result.begin(), result.end());
  for (auto& tick : result) tick.metrics = MeasureChartTextRun(tick.text, *p.style.axis.text, p.shaping, measurer);
  return result;
}

/// Inputs retained by the interactive plotting surface for one View declaration.
struct ChartSurface {
  /// Updated after layout. Gesture handlers retain only these dimensions, never a ViewNode.
  std::shared_ptr<Rect> gesture_plot;
  /// View options for selection, animation, tooltips and accessibility.
  std::shared_ptr<const ViewConfig> config;
  /// Resolved styles and labels shared by the plot and its legend.
  std::shared_ptr<const Presentation> presentation;
  /// Theme style for the default tooltip content.
  TooltipStyle tooltip;
  /// Localized accessibility override. Empty text selects a generated summary.
  std::string summary;
  /// Localized unit following the visible datum count.
  std::string count_label;
  /// Accessibility notice for representative scatter sampling.
  std::string representative_label;
  /// Popup controller used to show and dismiss datum tooltips.
  PopupHandle popup;
  /// View anchor for positions in plot coordinates.
  ViewHandle popup_target;
  class Extension;
};

// Keep the painted bar and its interaction outline identical, including square internal stack boundaries.
Path BarPath(const Mark& mark, ChartOrientation orientation, float radius) {
  CornerRadii corners;
  if (mark.exposed) {
    if (orientation == ChartOrientation::Horizontal) corners = mark.point.x >= mark.baseline.x ?
        CornerRadii{0.0F, radius, radius, 0.0F} : CornerRadii{radius, 0.0F, 0.0F, radius};
    else corners = mark.point.y <= mark.baseline.y ? CornerRadii{radius, radius, 0.0F, 0.0F} :
                                                   CornerRadii{0.0F, 0.0F, radius, radius};
  }
  return Path::RoundedRect(mark.bounds, corners);
}

enum class Highlight { Hover, Selection, Cursor };

std::string FormatDataLabel(const Config& c, const Mark& mark) {
  const auto& options = *c.data_labels;
  const auto raw = *c.data->entries[mark.series].index->samples[mark.sample].y;
  if (options.formatter) return options.formatter(raw);
  if (mark.normalized && options.value != ChartLabelValue::Raw) return Number(*mark.normalized * 100.0) + "%";
  if (c.histogram) return Format(c.y, mark.source.y);
  return Format(ValueAxis(c, mark.series), raw);
}

void DrawAxisLabel(PaintContext& paint, const Presentation& p, const TickLayout& tick,
                   Point origin, bool exact_metrics, Rect fallback_box, TextAlign fallback_align) {
  if (exact_metrics) {
    paint.DrawTextRun({origin.x, origin.y, tick.metrics.advance, tick.metrics.font_metrics.LineHeight()},
                      {origin.x, origin.y + tick.metrics.font_metrics.ascent}, tick.text, *p.style.axis.text, p.shaping);
  } else {
    paint.DrawText(fallback_box, tick.text, *p.style.axis.text,
                   {.shaping = p.shaping, .align = fallback_align,
                    .vertical_align = TextVerticalAlign::Center, .wrap = TextWrap::NoWrap});
  }
}

void DrawRotatedLabel(PaintContext& paint, const Presentation& p, const TickLayout& tick,
                      Point center, float rotation, bool exact) {
  const float radians = rotation * 0.01745329252F;
  const float c = std::cos(radians);
  const float s = std::sin(radians);
  paint.PushTransform({c, s, -s, c, center.x, center.y});
  struct Restore {
    PaintContext& paint;
    ~Restore() { paint.PopTransform(); }
  } restore{paint};
  const float w = tick.metrics.advance;
  const float h = tick.metrics.font_metrics.LineHeight();
  DrawAxisLabel(paint, p, tick, {-w / 2, -h / 2}, exact, {-w / 2 - 2, -h / 2 - 1, w + 4, h + 2}, TextAlign::Center);
}

void PaintCartesianMarks(PaintContext& paint, const Presentation& p, const Geometry& geometry, float opacity) {
  const auto& c = *p.config;
  if (c.waterfall && c.connectors) {
    for (std::size_t i = 1; i < geometry.marks.size(); ++i) {
      const auto& previous = geometry.marks[i - 1];
      const auto& next = geometry.marks[i];
      if (next.sample != previous.sample + 1) continue;
      auto target = next.point;
      if (c.orientation == ChartOrientation::Horizontal) target.x = previous.point.x;
      else target.y = previous.point.y;
      Path connector;
      connector.MoveTo(previous.point).LineTo(target);
      paint.StrokePath(connector, WithOpacity(p.connector, opacity), geometry.plot, p.connector_style);
    }
  }
  // Explicit plot-wide brush bounds keep gradients continuous across separately clipped contours and bars.
  for (const auto& contour : geometry.contours) {
    const auto& style = p.marks[contour.series];
    if (!contour.area) continue;
    paint.FillPath(contour.fill, WithOpacity(style.fill, opacity), geometry.plot);
    paint.StrokePath(contour.line, WithOpacity(style.stroke, opacity), geometry.plot, style.stroke_style);
  }
  for (const auto& mark : geometry.marks) {
    const auto& style = StyleForMark(p, mark);
    if (mark.kind == Kind::Bar) {
      const auto path = BarPath(mark, c.orientation, style.corner_radius);
      paint.FillPath(path, WithOpacity(style.fill, opacity), geometry.plot);
      paint.StrokePath(path, WithOpacity(style.stroke, opacity), geometry.plot, style.stroke_style);
    }
  }
  for (const auto& contour : geometry.contours) {
    if (contour.area) continue;
    const auto& style = p.marks[contour.series];
    paint.StrokePath(contour.line, WithOpacity(style.stroke, opacity), geometry.plot, style.stroke_style);
  }
  for (const auto& mark : geometry.marks) {
    const auto& style = StyleForMark(p, mark);
    if (mark.kind != Kind::Bar && style.marker.visible.value_or(false) && mark.area > 0.0F) {
      const auto path = MarkerPath(mark.point, mark.area, mark.shape);
      paint.FillPath(path, WithOpacity(*style.marker.fill, opacity));
      paint.StrokePath(path, WithOpacity(*style.marker.stroke, opacity), *style.marker.stroke_style);
    }
  }
}

void MeasureDataLabels(const Presentation& p, CartesianSurfaceLayout& layout, TextMeasurer* measurer) {
  const auto& c = *p.config;
  layout.labels.clear();
  if (!c.data_labels || !c.data_labels->visible) return;
  const auto style = c.data_labels->text.value_or(*p.style.axis.text);
  layout.labels.reserve(layout.geometry.marks.size());
  for (const auto& mark : layout.geometry.marks) {
    auto& label = layout.labels.emplace_back();
    if (mark.kind == Kind::Bar ? !mark.bounds.Intersects(layout.plot) : !layout.plot.Contains(mark.point)) continue;
    label.text = FormatDataLabel(c, mark);
    if (label.text.empty()) continue;
    const auto metrics = MeasureChartTextRun(label.text, style, p.shaping, measurer);
    label.size = {std::max(8.0F, metrics.advance + 4.0F), std::max(8.0F, metrics.font_metrics.LineHeight())};
  }
}

void PaintCartesianDataLabels(PaintContext& paint, const Presentation& p, const CartesianSurfaceLayout& layout,
                              float opacity) {
  const auto& c = *p.config;
  if (layout.labels.empty() || opacity <= 0.0F) return;
  auto label_style = c.data_labels->text.value_or(*p.style.axis.text);
  label_style.foreground.alpha *= opacity;
  const Rect bounds = layout.bounds;
  const Rect plot = layout.plot;
  if (bounds.IsEmpty() || plot.IsEmpty()) return;
  const bool horizontal_bar = c.kind == Kind::Bar && c.orientation == ChartOrientation::Horizontal;
  const bool stacked_bar = c.bar_mode != BarMode::Grouped;
  std::vector<Rect> placed;
  for (std::size_t i = 0; i < layout.labels.size(); ++i) {
    const auto& label = layout.labels[i];
    const auto& text = label.text;
    if (text.empty()) continue;
    const auto& mark = layout.geometry.marks[i];
    const float w = label.size.width;
    const float h = label.size.height;
    Rect box{};
    TextAlign align = TextAlign::Center;
    if (mark.kind == Kind::Bar) {
      if (c.heatmap || (stacked_bar && !mark.exposed && c.data_labels->position == ChartLabelPosition::Auto) ||
          c.data_labels->position == ChartLabelPosition::Center || c.data_labels->position == ChartLabelPosition::Inside) {
        if (mark.bounds.width < w + 2.0F || mark.bounds.height < h + 2.0F) continue;
        box = {mark.bounds.x + (mark.bounds.width - w) * 0.5F,
               mark.bounds.y + (mark.bounds.height - h) * 0.5F, w, h};
      } else if (horizontal_bar) {
        const bool positive = mark.point.x >= mark.baseline.x;
        const float cy = mark.bounds.y + (mark.bounds.height - h) * 0.5F;
        if (positive) {
          box = {mark.bounds.x + mark.bounds.width + 3.0F, cy, w, h};
          align = TextAlign::Leading;
        } else {
          box = {mark.bounds.x - w - 3.0F, cy, w, h};
          align = TextAlign::Trailing;
        }
      } else {
        const bool positive = mark.point.y <= mark.baseline.y;
        const float cx = mark.bounds.x + (mark.bounds.width - w) * 0.5F;
        box = positive ? Rect{cx, mark.bounds.y - h - 2.0F, w, h}
                       : Rect{cx, mark.bounds.y + mark.bounds.height + 2.0F, w, h};
      }
    } else {
      const auto& style = StyleForMark(p, mark);
      const bool marker_visible = style.marker.visible.value_or(false) && mark.area > 0.0F;
      const float top_edge = marker_visible ? mark.bounds.y : mark.point.y;
      const float bottom_edge = marker_visible ? (mark.bounds.y + mark.bounds.height) : mark.point.y;
      float y = top_edge - h - 3.0F;
      if (y < bounds.y) y = bottom_edge + 3.0F;
      box = {mark.point.x - w * 0.5F, y, w, h};
    }
    const auto position = c.data_labels->position;
    if (position == ChartLabelPosition::Above || position == ChartLabelPosition::Below) {
      box = {mark.bounds.x + (mark.bounds.width - w) / 2,
             position == ChartLabelPosition::Above ? mark.bounds.y - h - 3 : mark.bounds.y + mark.bounds.height + 3, w, h};
    } else if (mark.kind != Kind::Bar && (position == ChartLabelPosition::Center || position == ChartLabelPosition::Inside)) {
      box = {mark.point.x - w / 2, mark.point.y - h / 2, w, h};
    }
    if (box.width <= bounds.width) {
      box.x = std::clamp(box.x, bounds.x, bounds.x + bounds.width - box.width);
    }
    if (box.x < bounds.x - 1.0F || box.x + box.width > bounds.x + bounds.width + 1.0F ||
        box.y < bounds.y - 1.0F || box.y + box.height > bounds.y + bounds.height + 1.0F) {
      continue;
    }
    const Rect padded{box.x - 1.5F, box.y - 1.0F, box.width + 3.0F, box.height + 2.0F};
    if (c.data_labels->avoid_overlap && std::any_of(placed.begin(), placed.end(), [&](const Rect& other) { return other.Intersects(padded); })) {
      continue;
    }
    if (c.data_labels->avoid_overlap) placed.push_back(padded);
    if (c.heatmap && position != ChartLabelPosition::Above && position != ChartLabelPosition::Below) {
      label_style.foreground = HeatmapLabelColor(p, mark);
      label_style.foreground.alpha *= opacity;
    }
    paint.DrawText(box, text, label_style,
                   {.shaping = p.shaping, .align = align,
                    .vertical_align = TextVerticalAlign::Center, .wrap = TextWrap::NoWrap});
  }
}

class ChartSurface::Extension final : public NodeExtension {
public:
  Extension(ViewNode&, const ChartSurface& spec) : spec_(spec), model_(BuildModel(*spec.config)) {}

  ~Extension() override { DismissTooltip(); }

  void Update(ViewNode&, const ChartSurface& spec) {
    const auto& previous = *spec_.config;
    const auto& next = *spec.config;
    const bool changed_model = !SameModel(previous, next);
    if (changed_model && next.animation.enabled && !spec.presentation->reduced_motion) {
      // Retain the old data with its geometry until stable keys have matched old and new mark indices.
      animation_from_ = layout_.geometry;
      animation_data_ = previous.data;
    }
    if (changed_model) model_ = BuildModel(next);
    else if (previous.viewport != next.viewport) ApplyViewport(model_, next.viewport);
    // Keep model rebuilding separate from layout and paint invalidation: a visual-only update need not
    // recompute domains or stacks, while a selection-only update can refresh pins without measuring axes.
    const bool changed_geometry = changed_model || previous.viewport != next.viewport ||
        previous.interpolation != next.interpolation ||
        previous.orientation != next.orientation || previous.sampling != next.sampling ||
        previous.scatter_sampling != next.scatter_sampling || previous.size_scale != next.size_scale ||
        !SameMarkerGeometry(spec_.presentation->markers, spec.presentation->markers);
    dirty_layout_ = dirty_layout_ || changed_geometry || !Access::Equal(previous.x, next.x) ||
        !Access::Equal(previous.y, next.y) ||
        (previous.secondary && next.secondary && !Access::Equal(*previous.secondary, *next.secondary)) ||
        spec_.presentation->style.axis != spec.presentation->style.axis ||
        spec_.presentation->categories != spec.presentation->categories ||
        spec_.presentation->rows != spec.presentation->rows ||
        spec_.presentation->x_tick_labels != spec.presentation->x_tick_labels ||
        spec_.presentation->y_tick_labels != spec.presentation->y_tick_labels ||
        spec_.presentation->secondary_tick_labels != spec.presentation->secondary_tick_labels ||
        spec_.presentation->shaping != spec.presentation->shaping ||
        previous.data_labels != next.data_labels || previous.legend != next.legend ||
        spec_.presentation->cells != spec.presentation->cells;
    animate_next_ = animate_next_ || (changed_model && next.animation.enabled && !spec.presentation->reduced_motion);
    spec_ = spec;
    if (spec_.gesture_plot) *spec_.gesture_plot = layout_.plot;
    if (!dirty_layout_) { RefreshPins(); RebuildSemantics(); }
    tooltip_dirty_ = true;
    InvalidatePaint(PaintInvalidation::Both);
    InvalidateSemantics();
  }

  PaintInvalidation PrepareGeometry(ViewNode& node, TextMeasurer& measurer) override {
    // Use final node-local content bounds for painting, hit testing and popup anchors. The supplied measurer
    // is borrowed only for this pass; cached tick metrics let unchanged frames avoid measuring again.
    enabled_ = node.IsEnabled();
    const auto bounds = node.ContentBounds();
    if (bounds != layout_.surface_bounds) dirty_layout_ = true;
    if (!dirty_layout_) {
      if (!animation_dirty_) return PaintInvalidation::None;
      if (animation_from_ && animation_target_) {
        layout_.geometry = InterpolateGeometry(*animation_from_, *animation_target_, motion_.Value(), C().interpolation);
        RebuildSemantics();
      }
      animation_dirty_ = false;
      tooltip_dirty_ = true;
      if (!motion_.IsRunning()) { animation_from_.reset(); animation_target_.reset(); animation_data_.reset(); }
      return PaintInvalidation::Both;
    }
    const auto& p = P();
    const auto& c = C();
    std::vector<ChartDatumIdentity> pins;
    if (c.selection) pins.push_back(*c.selection);
    if (cursor_) pins.push_back(*cursor_);
    layout_ = LayoutCartesianSurface(p, model_, bounds, &measurer, pins);
    if (spec_.gesture_plot) *spec_.gesture_plot = layout_.plot;
    base_mark_count_ = layout_.geometry.marks.size();
    dirty_layout_ = false;
    if (cursor_ && !Find(*cursor_)) cursor_.reset();
    if (hover_ && !Find(*hover_)) { hover_.reset(); hover_notification_pending_ = true; }
    tooltip_dirty_ = true;
    RebuildSemantics();
    if (animate_next_) {
      MatchAnimation();
      motion_.Set(0.0F);
      motion_.AnimateTo(1.0F, c.animation.update);
      if (animation_from_) {
        animation_target_ = layout_.geometry;
        layout_.geometry = InterpolateGeometry(*animation_from_, *animation_target_, 0.0F, c.interpolation);
      }
      animate_next_ = false;
      RebuildSemantics();
    } else if (animation_target_) {
      animation_from_.reset();
      animation_target_.reset();
      animation_data_.reset();
      motion_.Set(1.0F);
    }
    return PaintInvalidation::Both;
  }

  FrameResult OnFrame(ViewNode& node, const FrameInfo& frame) override {
    enabled_ = node.IsEnabled();
    if (!enabled_) { pointer_.reset(); hover_.reset(); cursor_.reset(); keyboard_cursor_ = false; pressed_.reset(); DismissTooltip(); }
    // Geometry preparation only records invalidated hover state; notify the application from the frame callback.
    if (hover_notification_pending_) {
      hover_notification_pending_ = false;
      EmitEvent<ChartEvents::HoverChanged>(std::optional<ChartDatumInfo>{});
    }
    if (tooltip_dirty_ && !dirty_layout_) { UpdateTooltip(); tooltip_dirty_ = false; }
    auto policy = frame;
    policy.reduced_motion = policy.reduced_motion || P().reduced_motion;
    // Frame progression changes retained geometry/paint, not application State or the composition tree.
    const auto advance = motion_.Advance(policy);
    if (advance.changed) { animation_dirty_ = true; InvalidatePaint(PaintInvalidation::Both); }
    return {.needs_frame = advance.needs_frame || dirty_layout_ || tooltip_dirty_, .wake_after = advance.wake_after};
  }

  bool HitTest(ViewNode&, Point point) const override { return layout_.plot.Contains(point); }

  bool HoverHitTest(ViewNode&, Point point) const override { return layout_.plot.Contains(point); }

  void OnHover(ViewNode&, const HoverEvent& event) override {
    pointer_ = event.type == HoverEventType::Leave ? std::nullopt : std::optional(event.position);
    auto hit = pointer_ ? Hit(layout_.geometry, event.position, Slop()) : std::nullopt;
    if (C().crosshair.visible) InvalidatePaint();
    if (pointer_ && !hit && !C().heatmap && (C().tooltip->shared || (C().crosshair.visible && C().crosshair.snap_to_data))) {
      float nearest = std::numeric_limits<float>::infinity();
      for (std::size_t i = 0; i < layout_.geometry.marks.size(); ++i) {
        const auto& point = layout_.geometry.marks[i].point;
        if (!layout_.plot.Contains(point)) continue;
        const float distance = C().crosshair.visible && C().crosshair.mode == ChartCrosshairMode::Both ?
            std::hypot(point.x - pointer_->x, point.y - pointer_->y) :
            C().orientation == ChartOrientation::Horizontal ? std::abs(point.y - pointer_->y) : std::abs(point.x - pointer_->x);
        if (distance < nearest) { nearest = distance; hit = i; }
      }
    }
    std::optional<ChartDatumIdentity> next;
    if (hit) next = Info(*hit).identity;
    // Moving within one datum is not an identity transition and must not repeatedly emit HoverChanged.
    if (next == hover_) return;
    hover_ = next;
    EmitEvent<ChartEvents::HoverChanged>(hit ? std::optional(Info(*hit)) : std::nullopt);
    UpdateTooltip();
    RebuildSemantics();
    InvalidatePaint();
  }

  PointerResult OnPointer(ViewNode& node, const PointerEvent& event) override {
    if (!node.IsEnabled()) { pressed_.reset(); return PointerResult::Ignored; }
    if (event.type == PointerEventType::Cancel) {
      pressed_.reset();
      DismissTooltip();
      return PointerResult::Ignored;
    }
    if (event.type == PointerEventType::Down) {
      // A pointer-acquired focus is not keyboard navigation, even though both retain a tooltip cursor.
      if (keyboard_cursor_) { keyboard_cursor_ = false; InvalidatePaint(); }
      // Observe a primary-only sequence without committing selection; dragging or cancellation can still win.
      if (event.changed_button != PointerButton::Primary || event.pressed_buttons != PointerButton::Primary) {
        pressed_.reset();
        return PointerResult::Ignored;
      }
      auto hit = Hit(layout_.geometry, event.position, Slop());
      if (!hit) return PointerResult::Ignored;
      pressed_ = Info(*hit).identity;
      pointer_id_ = event.pointer_id;
      down_ = event.position;
      return PointerResult::Observe;
    }
    if (!pressed_ || pointer_id_ != event.pointer_id) return PointerResult::Ignored;
    if (event.type == PointerEventType::Move) {
      if (event.pressed_buttons != PointerButton::Primary || std::hypot(event.position.x - down_.x, event.position.y - down_.y) > 8.0F) {
        pressed_.reset();
        return PointerResult::Ignored;
      }
      return PointerResult::Observe;
    }
    if (event.type == PointerEventType::Up) {
      // Re-hit the current geometry and compare stable identities because data may change between Down and Up.
      const auto identity = *pressed_;
      pressed_.reset();
      const auto hit = Hit(layout_.geometry, event.position, Slop());
      if (event.changed_button == PointerButton::Primary && event.pressed_buttons == PointerButton::None &&
          hit && Info(*hit).identity == identity) {
        Activate(*hit);
        return PointerResult::Handled;
      }
    }
    return PointerResult::Ignored;
  }

  void OnFocusChanged(ViewNode&, bool focused, bool) override {
    focused_ = focused;
    if (!focused) { cursor_.reset(); keyboard_cursor_ = false; UpdateTooltip(); }
    RebuildSemantics();
    InvalidatePaint();
  }

  bool OnKey(ViewNode& node, const KeyEvent& event) override {
    if (!node.IsEnabled() || event.type != KeyEventType::Down || event.modifiers.control || event.modifiers.alt || event.modifiers.meta) return false;
    if (event.key == Key::Escape) {
      const bool active = cursor_.has_value() || tooltip_id_.has_value();
      cursor_.reset();
      keyboard_cursor_ = false;
      DismissTooltip();
      InvalidatePaint();
      return active;
    }
    const auto current = cursor_ ? Find(*cursor_) : (C().selection ? Find(*C().selection) : std::nullopt);
    if (event.key == Key::Enter || event.key == Key::Space) {
      if (!current) return false;
      keyboard_cursor_ = true;
      Activate(*current);
      return true;
    }
    if (event.key != Key::ArrowLeft && event.key != Key::ArrowRight && event.key != Key::ArrowUp &&
        event.key != Key::ArrowDown && event.key != Key::Home && event.key != Key::End) return false;
    const auto next = Navigate(current, event.key);
    if (!next) return false;
    keyboard_cursor_ = true;
    cursor_ = DatumInfo(*C().data, *next).identity;
    RefreshPins();
    UpdateTooltip();
    RebuildSemantics();
    InvalidatePaint();
    return true;
  }

  void BuildSemantics(SemanticBuilder& builder) const override {
    std::string summary = spec_.summary;
    if (summary.empty()) summary = model_.count == 0 ? P().empty_label : Number(static_cast<double>(model_.count)) + " " + spec_.count_label;
    if (C().scatter_sampling == ScatterSampling::Representative) summary += "; " + spec_.representative_label;
    builder.SetOwner(Semantics{.role = SemanticRole::Generic, .label = summary,
                               .collection = SemanticCollection{.item_count = model_.count}});
    // Expose bounded virtual data children rather than allocating a View for every sample.
    // Their values and collection indices refer to original input, even when geometry is sampled or stacked.
    for (const auto& [id, index] : semantic_marks_) {
      const auto info = Info(index);
      const auto context = TooltipContext(info);
      const auto& mark = layout_.geometry.marks[index];
      Rect bounds = mark.bounds;
      if (bounds.width < 12.0F) { bounds.x -= (12.0F - bounds.width) / 2; bounds.width = 12.0F; }
      if (bounds.height < 12.0F) { bounds.y -= (12.0F - bounds.height) / 2; bounds.height = 12.0F; }
      builder.AddChild(id, bounds.Intersection(layout_.plot),
                       Semantics{.role = SemanticRole::Generic, .label = context.series_label + ", " + context.position_text,
                                 .value = context.value_text, .selected = C().selection == info.identity,
                                 .collection_item = SemanticCollectionItem{.index = info.datum_index, .row_index = info.series_index}}, enabled_);
      if (enabled_) {
        builder.AddAction(id, SemanticActionKind::Activate);
        builder.AddAction(id, SemanticActionKind::Focus);
      }
    }
  }

  bool OnSemanticAction(std::uint64_t id, const SemanticAction& action) override {
    if (!enabled_) return false;
    auto found = std::find_if(semantic_marks_.begin(), semantic_marks_.end(), [&](const auto& item) { return item.first == id; });
    if (found == semantic_marks_.end()) return false;
    if (action.kind == SemanticActionKind::Activate) {
      keyboard_cursor_ = true;
      Activate(found->second);
      return true;
    }
    if (action.kind == SemanticActionKind::Focus) {
      keyboard_cursor_ = true;
      cursor_ = Info(found->second).identity;
      UpdateTooltip();
      InvalidatePaint();
      return true;
    }
    return false;
  }

  void PaintBehindContent(const ViewNode&, PaintContext& paint) const override {
    if (layout_.bounds.IsEmpty()) return;
    // Matched updates morph at full opacity; unmatched updates reuse motion progress for a fade-in.
    const float opacity = animation_target_ ? 1.0F : motion_.Value();
    PaintCartesianSurface(paint, P(), model_, layout_, opacity);
  }

  void PaintAboveContent(const ViewNode&, PaintContext& paint) const override {
    // Transient highlights live in the foreground so hover can repaint without rerecording axes and data marks.
    ClipGuard clip(paint, layout_.plot);
    const auto keyboard = focused_ && keyboard_cursor_ ? cursor_ : std::nullopt;
    if (enabled_ && C().crosshair.visible) {
      auto anchor = pointer_;
      if (C().crosshair.snap_to_data || !pointer_) {
        anchor.reset();
        if (const auto key = hover_ ? hover_ : keyboard)
          if (auto i = Find(*key)) anchor = layout_.geometry.marks[*i].point;
      }
      if (anchor) PaintCrosshair(paint, C().crosshair, layout_.plot, *anchor, *P().style.axis.line);
    }
    // Resolve overlapping states by identity before painting; alpha must not accumulate on the same datum.
    if (hover_ && hover_ != C().selection && hover_ != keyboard) PaintHighlight(paint, *hover_, Highlight::Hover);
    if (C().selection && C().selection != keyboard) PaintHighlight(paint, *C().selection, Highlight::Selection);
    if (keyboard) PaintHighlight(paint, *keyboard, Highlight::Cursor);
  }

private:
  const Presentation& P() const { return *spec_.presentation; }

  const ViewConfig& C() const { return *spec_.config; }

  float Slop() const { return C().heatmap ? 0.0F : *P().style.interaction.hit_slop; }

  ChartDatumInfo Info(std::size_t i) const { return DatumInfo(*C().data, layout_.geometry.marks[i]); }

  void PaintHighlight(PaintContext& paint, const ChartDatumIdentity& identity, Highlight state) const {
    const auto found = Find(identity);
    const float width = *P().style.interaction.width;
    auto color = *P().style.interaction.highlight;
    if (!found || width == 0.0F || color.alpha == 0.0F) return;
    if (state == Highlight::Hover) color.alpha *= 0.45F;
    const auto& mark = layout_.geometry.marks[*found];
    const auto& style = StyleForMark(P(), mark);
    Path outline;
    if (mark.kind == Kind::Bar) {
      outline = C().heatmap ? Path::RoundedRect(mark.bounds, CornerRadii{*P().cells.corner_radius}) :
                              BarPath(mark, C().orientation, style.corner_radius);
    } else {
      const bool visible = style.marker.visible.value_or(false) && mark.area > 0.0F;
      const float area = visible ? mark.area : 36.0F;
      const auto shape = visible ? mark.shape : ChartMarkerShape::Circle;
      // Unit-area geometry avoids coordinate cancellation and underflow for extremely small markers.
      const auto bounds = MarkerBounds({}, 1.0F, shape);
      const float stroke_width = visible ? style.marker.stroke_style->width : 2.0F;
      const double gap = 2.0 + (stroke_width + static_cast<double>(width)) / 2.0;
      const double extent = std::sqrt(static_cast<double>(area)) + 2.0 * gap / std::min(bounds.width, bounds.height);
      const auto ring_area = static_cast<float>(std::min(extent * extent,
                                                       static_cast<double>(std::numeric_limits<float>::max())));
      outline = MarkerPath(mark.point, ring_area, shape);
      // Lines and areas without visible markers still need a precise, series-colored datum anchor.
      if (!visible) {
        const auto anchor = MarkerPath(mark.point, area, shape);
        paint.FillPath(anchor, P().surface);
        paint.StrokePath(anchor, *style.marker.stroke, StrokeStyle{.width = 2.0F});
      }
    }
    const StrokeStyle stroke{.width = width, .cap = StrokeCap::Round, .join = StrokeJoin::Round};
    if (state == Highlight::Cursor) {
      // A theme-surface underlay separates keyboard focus from both the mark and the plotting background.
      paint.StrokePath(outline, P().surface, StrokeStyle{.width = width + 2.0F, .join = StrokeJoin::Round});
    }
    paint.StrokePath(outline, color, stroke);
  }

  void RefreshPins() {
    // Extra interaction pins form a disposable suffix; contour indices continue to reference the base geometry.
    // Replacing that suffix prevents cursor movement from accumulating marks removed by sampling.
    auto& marks = layout_.geometry.marks;
    if (marks.size() > base_mark_count_) marks.resize(base_mark_count_);
    std::vector<ChartDatumIdentity> pins;
    if (C().selection) pins.push_back(*C().selection);
    if (cursor_) pins.push_back(*cursor_);
    for (const auto& identity : pins) {
      if (Find(identity)) continue;
      for (std::size_t s = 0; s < C().data->entries.size(); ++s) {
        const auto& entry = C().data->entries[s];
        if (!entry.visible || entry.key != identity.series_key) continue;
        auto found = entry.index->by_key.find(identity.datum_key);
        if (found != entry.index->by_key.end()) if (auto mark = Project(s, found->second)) marks.push_back(*mark);
      }
    }
    RefreshHitIndex(layout_.geometry);
  }

  void MatchAnimation() {
    if (C().radar || C().heatmap || !animation_from_ || !animation_data_ || animation_from_->marks.size() != layout_.geometry.marks.size() ||
        animation_from_->contours.size() != layout_.geometry.contours.size()) {
      animation_from_.reset();
      return;
    }
    const auto clipped = [](const Geometry& geometry) {
      return !geometry.contours.empty() && std::any_of(geometry.marks.begin(), geometry.marks.end(), [&](const Mark& mark) {
        return !geometry.plot.Contains(mark.point) ||
               (mark.kind == Kind::Area && !geometry.plot.Contains(mark.baseline));
      });
    };
    // Clipping can change path topology; fade instead of morphing saturated offscreen anchors.
    if (clipped(*animation_from_) || clipped(layout_.geometry)) {
      animation_from_.reset();
      return;
    }
    std::unordered_map<std::string, std::size_t> previous;
    for (std::size_t i = 0; i < animation_from_->marks.size(); ++i) {
      previous.emplace(IdentityKey(DatumInfo(*animation_data_, animation_from_->marks[i]).identity), i);
    }
    // Align old positions with target mark order by identity, not by transient geometry-vector position.
    Geometry matched = layout_.geometry;
    std::vector<std::size_t> mapping;
    for (std::size_t i = 0; i < layout_.geometry.marks.size(); ++i) {
      auto found = previous.find(IdentityKey(Info(i).identity));
      if (found == previous.end()) { animation_from_.reset(); return; }
      matched.marks[i] = animation_from_->marks[found->second];
      mapping.push_back(found->second);
    }
    // Matching keys alone is insufficient: changed contour neighbors could morph across a new gap or reorder.
    std::unordered_map<std::size_t, std::size_t> previous_neighbors;
    for (const auto& contour : animation_from_->contours) {
      for (std::size_t i = 1; i < contour.marks.size(); ++i) previous_neighbors[contour.marks[i]] = contour.marks[i - 1];
    }
    for (const auto& contour : layout_.geometry.contours) {
      for (std::size_t i = 1; i < contour.marks.size(); ++i) {
        const auto found = previous_neighbors.find(mapping[contour.marks[i]]);
        if (found == previous_neighbors.end() || found->second != mapping[contour.marks[i - 1]]) {
          animation_from_.reset();
          return;
        }
      }
    }
    animation_from_ = std::move(matched);
  }

  std::optional<std::size_t> Find(const ChartDatumIdentity& identity) const {
    for (std::size_t i = 0; i < layout_.geometry.marks.size(); ++i) {
      const auto& mark = layout_.geometry.marks[i];
      if (C().data->entries[mark.series].key != identity.series_key) continue;
      auto sample = C().data->entries[mark.series].index->by_key.find(identity.datum_key);
      if (sample != C().data->entries[mark.series].index->by_key.end() && sample->second == mark.sample &&
          (layout_.plot.Contains(mark.point) || (mark.kind == Kind::Bar && mark.bounds.Intersects(layout_.plot)))) return i;
    }
    return {};
  }

  void Activate(std::size_t index) {
    // Only the transient cursor is owned here. The application decides whether to accept the selection request.
    const auto info = Info(index);
    cursor_ = info.identity;
    UpdateTooltip();
    RebuildSemantics();
    InvalidatePaint();
    EmitEvent<ChartEvents::SelectionRequested>(info);
  }

  std::optional<Mark> Project(std::size_t series, std::size_t sample) const {
    if (C().radar || C().heatmap || C().histogram) {
      for (const auto& mark : layout_.geometry.marks)
        if (mark.series == series && mark.sample == sample) return mark;
      return {};
    }
    const auto& p = model_.series[series][sample];
    if (p.gap || p.x < model_.x.min || p.x > model_.x.max) return {};
    const auto options = SeriesAt(C(), series);
    const auto domain = options.secondary ? model_.secondary : model_.y;
    if (options.kind == Kind::Bar) {
      if (std::max(p.lower, p.upper) < domain.min || std::min(p.lower, p.upper) > domain.max) return {};
    } else if (p.upper < domain.min || p.upper > domain.max) return {};
    // Project only the requested mark, preserving group slots without rebuilding paths or the hit index.
    std::size_t slot = 0;
    std::size_t visible_count = 0;
    if (C().kind == Kind::Bar && C().bar_mode == BarMode::Grouped) {
      for (std::size_t s = 0; s < C().data->entries.size(); ++s) {
        if (!C().data->entries[s].visible) continue;
        ++visible_count;
        if (s < series) ++slot;
      }
    }
    return ProjectMark(C(), model_, layout_.plot, series, p, P().markers[series], slot, visible_count);
  }

  // Navigate the unsampled model so display reduction never makes intermediate source data unreachable.
  // Only eligible visible candidates are projected back into retained geometry as interaction pins.
  std::optional<Mark> Navigate(std::optional<std::size_t> current, Key key) const {
    if (key == Key::Home || key == Key::End || !current) {
      const bool reverse = key == Key::End;
      for (std::size_t n = 0; n < model_.series.size(); ++n) {
        const auto s = reverse ? model_.series.size() - n - 1 : n;
        const auto& samples = model_.series[s];
        for (std::size_t j = 0; j < samples.size(); ++j) {
          const auto i = reverse ? samples.size() - j - 1 : j;
          if (auto mark = Project(s, i)) return mark;
        }
      }
      return {};
    }
    const auto& from = layout_.geometry.marks[*current];
    const auto& raw = model_.series[from.series][from.sample];
    const bool horizontal = C().kind == Kind::Bar && C().orientation == ChartOrientation::Horizontal;
    const bool along = horizontal ? (key == Key::ArrowUp || key == Key::ArrowDown) : (key == Key::ArrowLeft || key == Key::ArrowRight);
    if (C().kind != Kind::Scatter && along) {
      const bool forward = (horizontal ? key == Key::ArrowDown : key == Key::ArrowRight) != Access::Reversed(C().x);
      auto i = static_cast<std::ptrdiff_t>(from.sample);
      const auto count = static_cast<std::ptrdiff_t>(model_.series[from.series].size());
      while ((i += forward ? 1 : -1) >= 0 && i < count) {
        if (auto mark = Project(from.series, static_cast<std::size_t>(i))) return mark;
      }
      return {};
    }
    if (C().kind != Kind::Scatter) {
      const bool forward = (horizontal ? key == Key::ArrowRight : key == Key::ArrowDown) !=
                           (C().heatmap && Access::Reversed(C().y));
      auto s = static_cast<std::ptrdiff_t>(from.series);
      while ((s += forward ? 1 : -1) >= 0 && s < static_cast<std::ptrdiff_t>(model_.series.size())) {
        const auto& samples = model_.series[static_cast<std::size_t>(s)];
        auto right = std::lower_bound(samples.begin(), samples.end(), raw.x, [](const auto& p, double x) { return p.x < x; });
        auto left = right;
        while (left != samples.begin() || right != samples.end()) {
          const bool use_left = left != samples.begin() && (right == samples.end() || raw.x - (left - 1)->x <= right->x - raw.x);
          auto candidate = use_left ? --left : right++;
          if (auto mark = Project(static_cast<std::size_t>(s), static_cast<std::size_t>(candidate - samples.begin()))) return mark;
        }
      }
      return {};
    }
    std::optional<Mark> nearest;
    double best = std::numeric_limits<double>::infinity();
    const double fx = AxisFraction(C().x, raw.x, model_.x) * layout_.plot.width;
    const double fy = AxisFraction(C().y, raw.upper, model_.y) * layout_.plot.height;
    for (std::size_t s = 0; s < model_.series.size(); ++s) {
      for (std::size_t i = 0; i < model_.series[s].size(); ++i) {
        const auto& sample = model_.series[s][i];
        if (sample.gap || sample.x < model_.x.min || sample.x > model_.x.max || sample.upper < model_.y.min || sample.upper > model_.y.max) continue;
        const double dx = AxisFraction(C().x, sample.x, model_.x) * layout_.plot.width - fx;
        const double dy = fy - AxisFraction(C().y, sample.upper, model_.y) * layout_.plot.height;
        const double direction = key == Key::ArrowRight ? dx : key == Key::ArrowLeft ? -dx : key == Key::ArrowDown ? dy : -dy;
        if (direction <= 0) continue;
        const double distance = std::hypot(dx, dy);
        if (distance < best) {
          // A zero-area bubble cannot receive focus; keep searching beyond invisible candidates.
          if (auto mark = Project(s, i)) { best = distance; nearest = mark; }
        }
      }
    }
    return nearest;
  }

  ChartTooltipContext TooltipContext(const ChartDatumInfo& info) const {
    ChartTooltipContext context{.datum = info, .series_label = P().series_labels[info.series_index]};
    std::visit([&](const auto& value) {
      if constexpr (std::is_same_v<std::decay_t<decltype(value)>, ChartCategoryValue>) {
        const auto& sample = C().data->entries[info.series_index].index->samples[
            C().data->entries[info.series_index].index->by_key.at(info.identity.datum_key)];
        context.position_text = P().categories[static_cast<std::size_t>(sample.x)];
        context.value_text = Format(ValueAxis(C(), info.series_index), value.value);
      } else if constexpr (std::is_same_v<std::decay_t<decltype(value)>, ChartWaterfallValue>) {
        context.position_text = P().categories[info.datum_index];
        context.value_text = Format(C().y, value.value) + " (" + Format(C().y, value.start) + " to " + Format(C().y, value.end) + ")";
      } else if constexpr (std::is_same_v<std::decay_t<decltype(value)>, ChartHistogramValue>) {
        context.position_text = "[" + Format(C().x, value.lower) + ", " + Format(C().x, value.upper) +
            (info.datum_index + 1 == C().data->bins.size() ? "]" : ")");
        context.value_text = Format(C().y, model_.series[0][info.datum_index].upper);
      } else if constexpr (std::is_same_v<std::decay_t<decltype(value)>, ChartHeatmapValue>) {
        const auto& index = *C().data->entries[info.series_index].index;
        context.position_text = P().categories[static_cast<std::size_t>(index.samples[index.by_key.at(value.column_key)].x)];
        context.value_text = Number(value.value);
      } else if constexpr (requires { value.x; }) {
        context.position_text = Format(C().x, value.x);
        context.value_text = Format(ValueAxis(C(), info.series_index), value.y);
        if constexpr (requires { value.magnitude; }) if (value.magnitude) context.value_text += " · " + Number(*value.magnitude);
      }
    }, info.value);
    if (info.normalized_value) context.value_text += " (" + Number(*info.normalized_value * 100.0) + "%)";
    return context;
  }

  void DismissTooltip() {
    if (tooltip_id_) spec_.popup.Dismiss(*tooltip_id_);
    tooltip_id_.reset();
    tooltip_identity_.reset();
  }

  void UpdateTooltip() {
    const auto identity = hover_ ? hover_ : cursor_;
    const auto mark = identity ? Find(*identity) : std::nullopt;
    if (!enabled_ || !C().tooltip->enabled || !mark) { DismissTooltip(); return; }
    auto context = TooltipContext(Info(*mark));
    if (C().tooltip->shared && !C().heatmap) {
      const auto& target = layout_.geometry.marks[*mark];
      const double x = C().data->entries[target.series].index->samples[target.sample].x;
      for (std::size_t i = 0; i < C().data->entries.size(); ++i) {
        const auto& entry = C().data->entries[i];
        if (!entry.visible) continue;
        const auto& samples = entry.index->samples;
        const bool scatter = C().data->kind == DataKind::Scatter;
        auto it = scatter ? samples.begin() :
            std::lower_bound(samples.begin(), samples.end(), x, [](const Sample& s, double v) { return s.x < v; });
        for (; it != samples.end(); ++it) {
          if (!scatter && it->x != x) break;
          if (it->x != x) continue;
          if (auto m = Project(i, static_cast<std::size_t>(it - samples.begin()))) {
            auto item = TooltipContext(DatumInfo(*C().data, *m));
            context.items.push_back({std::move(item.datum), std::move(item.series_label), std::move(item.value_text)});
          }
        }
      }
    }
    auto custom = C().tooltip->content;
    const auto style = spec_.tooltip;
    // Popup content may be built after this callback returns; capture owned values rather than geometry references.
    ViewFactory factory = [context, custom, style] {
      if (custom) return custom(context);
      std::string text = context.position_text;
      if (context.items.empty()) text = context.series_label + "\n" + text + ": " + context.value_text;
      else for (const auto& item : context.items) text += "\n" + item.series_label + ": " + item.value_text;
      return Text(text)
          .Style(style.text_style)
          .With(Padding(style.padding), Background(style.background), CornerRadius(style.corner_radii),
                style.shadow, Frame{.max_width = style.maximum_width, .min_height = style.minimum_height});
    };
    const auto anchor = layout_.geometry.marks[*mark].bounds;
    // Move the existing anchored popup and replace content only when needed, instead of dismissing on every move.
    if (tooltip_id_) {
      if (!spec_.popup.UpdateAnchor(*tooltip_id_, anchor)) tooltip_id_.reset();
      else if (tooltip_dirty_ || tooltip_identity_ != identity) spec_.popup.Update(*tooltip_id_, factory);
    }
    if (!tooltip_id_) tooltip_id_ = spec_.popup.ShowAtAnchor(spec_.popup_target, anchor, factory,
        PopupOptions{.placement = style.placement, .gap = style.gap, .viewport_margin = style.viewport_margin,
                     .dismiss_on_outside_press = false, .dismiss_on_cancel = false, .retain_anchor_focus = true});
    tooltip_identity_ = identity;
  }

  void RebuildSemantics() {
    semantic_marks_.clear();
    std::unordered_set<std::size_t> selected;
    std::unordered_set<std::uint64_t> ids;
    auto add = [&](std::size_t index) {
      if (semantic_marks_.size() >= C().accessibility.max_data_nodes || !selected.insert(index).second) return;
      const auto& mark = layout_.geometry.marks[index];
      if (!layout_.plot.Contains(mark.point) && !(mark.kind == Kind::Bar && mark.bounds.Intersects(layout_.plot))) return;
      const auto identity = Info(index).identity;
      auto id = StableHash(IdentityKey(identity));
      // Reserve zero and resolve the unlikely hash collision within this chart's exposed semantic children.
      if (id == 0) id = 1;
      while (!ids.insert(id).second) ++id;
      semantic_marks_.emplace_back(id, index);
    };
    // Allocate the bounded semantic budget to selection and cursor first, then sample the remaining marks.
    if (C().selection) if (auto index = Find(*C().selection)) add(*index);
    if (cursor_) if (auto index = Find(*cursor_)) add(*index);
    const auto count = layout_.geometry.marks.size();
    const auto stride = std::max<std::size_t>(1, count / C().accessibility.max_data_nodes);
    for (std::size_t i = 0; i < count; i += stride) add(i);
    InvalidateSemantics();
  }

  ChartSurface spec_;
  Model model_;
  /// Owns the measured ticks and current geometry borrowed by each paint pass.
  CartesianSurfaceLayout layout_;
  std::size_t base_mark_count_ = 0;
  std::optional<Geometry> animation_from_;
  std::optional<Geometry> animation_target_;
  std::shared_ptr<const Data> animation_data_;
  std::vector<std::pair<std::uint64_t, std::size_t>> semantic_marks_;
  std::optional<Point> pointer_;
  std::optional<ChartDatumIdentity> hover_;
  std::optional<ChartDatumIdentity> cursor_;
  std::optional<ChartDatumIdentity> pressed_;
  std::optional<ChartDatumIdentity> tooltip_identity_;
  std::optional<LayerId> tooltip_id_;
  std::int64_t pointer_id_ = 0;
  Point down_;
  MotionController motion_{1.0F};
  bool dirty_layout_ = true;
  bool tooltip_dirty_ = false;
  bool hover_notification_pending_ = false;
  bool animate_next_ = false;
  bool animation_dirty_ = false;
  bool focused_ = false;
  bool keyboard_cursor_ = false;
  bool enabled_ = true;
};

} // namespace

TextRunMetrics MeasureChartTextRun(std::string_view text, const TextStyle& style,
                                   const TextShapingOptions& shaping, TextMeasurer* measurer) {
  if (measurer) return measurer->MeasureRun(text, style, shaping);
  const float size = style.font.Size();
  float units = 0.0F;
  for (std::size_t i = 0; i < text.size();) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    if (c < 0x80) {
      units += (c == ' ' || c == '.' || c == ',' || c == ':' || c == 'i' || c == 'l' || c == '1') ? 0.38F : 0.58F;
      ++i;
    } else {
      units += 1.0F;
      if ((c & 0xE0) == 0xC0) i += 2;
      else if ((c & 0xF0) == 0xE0) i += 3;
      else if ((c & 0xF8) == 0xF0) i += 4;
      else ++i;
    }
  }
  TextRunMetrics metrics;
  metrics.advance = units * size;
  metrics.font_metrics.ascent = size * 0.92F;
  metrics.font_metrics.descent = size * 0.28F;
  metrics.font_metrics.leading = size * 0.15F;
  metrics.visual_bounds = {0.0F, -metrics.font_metrics.ascent, metrics.advance, metrics.font_metrics.LineHeight()};
  return metrics;
}

std::shared_ptr<const Presentation> ResolvePresentation(
    std::shared_ptr<const Config> config, const ThemeSpec& theme, const ChartTheme& charts,
    const TextShapingOptions& shaping, std::string empty_label) {
  auto out = std::make_shared<Presentation>();
  out->config = std::move(config);
  const auto& c = *out->config;
  if (c.heatmap) ResolveHeatmap(*out, charts, theme);
  out->surface = theme.colors.surface;
  out->style = ChartStyle{
      .background = Brush(Color::Transparent()),
      .title = TextStyle{Font::System(theme.typography.title_large), theme.colors.on_surface},
      .axis = {.line = theme.colors.outline, .grid = theme.colors.surface_container_highest,
               .text = TextStyle{Font::System(theme.typography.body_small), theme.colors.on_surface_variant}, .width = 1.0F},
      .legend = {.text = TextStyle{Font::System(theme.typography.body_small), theme.colors.on_surface}, .spacing = theme.spacing.small},
      .interaction = {.highlight = theme.colors.primary, .width = 2.0F, .hit_slop = 8.0F},
  };
  Merge(out->style, charts.common);
  Merge(out->style, c.appearance);
  Nonnegative(*out->style.axis.width);
  Nonnegative(*out->style.legend.spacing);
  for (const auto& item : c.overlays) {
    std::visit([&](const auto& overlay) {
      out->overlay_labels.push_back(ChartText(overlay.label));
      if constexpr (requires { overlay.stroke_style; }) {
        if (overlay.stroke_style) ValidateStroke(*overlay.stroke_style);
      }
    }, item);
  }
  out->title = ChartText(c.title);
  out->x_title = ChartText(Access::Title(c.x));
  out->y_title = ChartText(Access::Title(c.y));
  if (c.secondary) {
    out->secondary_title = ChartText(Access::Title(*c.secondary));
    for (const auto& tick : Access::Ticks(*c.secondary))
      out->secondary_tick_labels.push_back(tick.label ? std::optional(ChartText(*tick.label)) : std::nullopt);
  }
  out->shaping = shaping;
  out->reduced_motion = theme.motion.reduced_motion;
  out->empty_label = std::move(empty_label);
  auto palette = charts.palette;
  if (palette.empty()) palette = {theme.colors.primary, theme.colors.secondary, theme.colors.error,
                                 theme.colors.on_surface_variant, theme.colors.outline};
  for (const auto& e : c.data->entries) {
    out->series_labels.push_back(ChartText(e.label));
    const auto color = palette[StableHash(e.key) % palette.size()];
    auto area_color = color;
    area_color.alpha *= 0.28F;
    const auto kind = SeriesAt(c, out->marks.size()).kind;
    MarkStyle style{.fill = kind == Kind::Area || c.radar ? Brush(area_color) : Brush(color), .stroke = color};
    style.marker.shape = static_cast<ChartMarkerShape>((StableHash(e.key) / palette.size()) % 5);
    if (c.histogram) style.corner_radius = 0.0F;
    style.marker.visible = kind == Kind::Scatter || c.radar.has_value();
    style.marker.area = 36.0F;
    style.marker.stroke_style = StrokeStyle{.width = 1.0F};
    // Apply theme, component and keyed overrides in order; the plot and legend consume this same final style.
    switch (kind) {
      case Kind::Line:
        if (c.radar) Merge(style, charts.radar);
        else Merge(style, charts.line);
        break;
      case Kind::Area: Merge(style, charts.area); break;
      case Kind::Bar: Merge(style, charts.bar); break;
      case Kind::Scatter: Merge(style, charts.scatter); break;
    }
    if (c.series.empty()) Merge(style, c.style);
    if (auto found = c.series_styles.find(e.key); found != c.series_styles.end()) Merge(style, found->second);
    // Derive unspecified marker brushes last so they follow any overridden series fill or stroke.
    if (!style.marker.fill) style.marker.fill = kind == Kind::Line ? style.stroke : style.fill;
    if (!style.marker.stroke) style.marker.stroke = style.stroke;
    Nonnegative(*style.marker.area);
    Nonnegative(style.corner_radius);
    ValidateStroke(style.stroke_style);
    ValidateStroke(*style.marker.stroke_style);
    out->markers.push_back(style.marker);
    out->marks.push_back(std::move(style));
  }
  if (c.waterfall) {
    const auto& style = *c.waterfall;
    const auto& defaults = charts.waterfall;
    auto resolve = [&](Color color, const BarChartStyle& base, const BarChartStyle& override_style) {
      MarkStyle mark{.fill = color, .stroke = Color::Transparent()};
      Merge(mark, charts.bar);
      Merge(mark, base);
      Merge(mark, override_style);
      Nonnegative(mark.corner_radius);
      ValidateStroke(mark.stroke_style);
      out->step_styles.push_back(std::move(mark));
    };
    resolve(theme.colors.primary, defaults.increase, style.increase);
    resolve(theme.colors.error, defaults.decrease, style.decrease);
    resolve(theme.colors.secondary, defaults.total, style.total);
    out->connector = style.connector.value_or(defaults.connector.value_or(Brush(*out->style.axis.line)));
    out->connector_style = style.connector_style.value_or(defaults.connector_style.value_or(StrokeStyle{}));
    ValidateStroke(out->connector_style);
  }
  for (const auto& category : *c.data->categories) out->categories.push_back(ChartText(category.label));
  for (const auto& tick : Access::Ticks(c.x)) out->x_tick_labels.push_back(tick.label ? std::optional(ChartText(*tick.label)) : std::nullopt);
  for (const auto& tick : Access::Ticks(c.y)) out->y_tick_labels.push_back(tick.label ? std::optional(ChartText(*tick.label)) : std::nullopt);
  return out;
}

CartesianSurfaceLayout LayoutCartesianSurface(
    const Presentation& p, const Model& model, Rect bounds,
    TextMeasurer* measurer, std::span<const ChartDatumIdentity> pinned) {
  CartesianSurfaceLayout out{.surface_bounds = bounds, .bounds = bounds, .exact_metrics = measurer != nullptr};
  if (bounds.IsEmpty()) return out;
  const auto& c = *p.config;
  const bool horizontal = c.kind == Kind::Bar && c.orientation == ChartOrientation::Horizontal;
  if (c.radar) {
    out.y_ticks = Ticks(c.y, model.y, std::min(bounds.width, bounds.height) / 2, p, false, measurer);
    LayoutRadar(p, model, out, measurer);
    MeasureDataLabels(p, out, measurer);
    return out;
  }
  if (c.heatmap && c.legend.visible) LayoutHeatmapLegend(out, bounds, c.legend.placement);
  const auto& horizontal_axis = horizontal ? c.y : c.x;
  const auto& vertical_axis = horizontal ? c.x : c.y;
  out.x_ticks = Ticks(horizontal_axis, horizontal ? model.y : model.x, bounds.width, p, !horizontal, measurer);
  out.y_ticks = Ticks(vertical_axis, horizontal ? model.x : model.y, bounds.height, p, horizontal, measurer);
  float label_width = 0.0F;
  float label_height = 0.0F;
  for (const auto& t : out.y_ticks) label_width = std::max(label_width, LabelExtent(t, Access::Rotation(vertical_axis)).width);
  for (const auto& t : out.x_ticks) label_height = std::max(label_height, LabelExtent(t, Access::Rotation(horizontal_axis)).height);
  const bool vertical_labels = Access::Visible(vertical_axis) && Access::Labels(vertical_axis);
  const bool horizontal_labels = Access::Visible(horizontal_axis) && Access::Labels(horizontal_axis);
  // Cap label gutters relative to the available size so long labels cannot consume the entire plot.
  float left = vertical_labels ? std::min(label_width + 10.0F, bounds.width * 0.3F) : 4.0F;
  float bottom = horizontal_labels ? std::min(label_height + 12.0F, bounds.height * 0.25F) : 4.0F;
  const auto& xtitle = horizontal ? p.y_title : p.x_title;
  const auto& ytitle = horizontal ? p.x_title : p.y_title;
  if (!xtitle.empty() && Access::Visible(horizontal_axis)) bottom += std::min(20.0F, bounds.height * 0.1F);
  float top = !ytitle.empty() && Access::Visible(vertical_axis) ? std::min(24.0F, bounds.height * 0.15F) : 6.0F;
  float right = 8.0F;
  if (c.secondary && Access::Visible(*c.secondary)) {
    out.secondary_ticks = Ticks(*c.secondary, model.secondary, bounds.height, p, false, measurer, true);
    if (!p.secondary_title.empty()) top = std::max(top, std::min(24.0F, bounds.height * 0.15F));
    if (Access::Labels(*c.secondary)) {
      for (const auto& tick : out.secondary_ticks)
        right = std::max(right, LabelExtent(tick, Access::Rotation(*c.secondary)).width + 10.0F);
      right = std::min(right, bounds.width * 0.3F);
    }
  }
  if (c.data_labels && c.data_labels->visible) {
    const auto& label_style = c.data_labels->text.value_or(*p.style.axis.text);
    const float dl_height = MeasureChartTextRun("0", label_style, p.shaping, measurer).font_metrics.LineHeight();
    if (horizontal) {
      right = std::max(right, std::min(dl_height * 3.0F, bounds.width * 0.2F));
    } else {
      top = std::max(top, std::min(dl_height + 6.0F, bounds.height * 0.18F));
    }
  }
  out.plot = {bounds.x + left, bounds.y + top, std::max(0.0F, bounds.width - left - right),
              std::max(0.0F, bounds.height - top - bottom)};
  out.geometry = BuildGeometry(c, model, out.plot, p.markers, pinned, p.cells.spacing.value_or(0.0F));
  MeasureDataLabels(p, out, measurer);
  float last_right = -std::numeric_limits<float>::infinity();
  for (auto& t : out.x_ticks) {
    t.position = out.plot.x + static_cast<float>(AxisFraction(horizontal_axis, t.value, horizontal ? model.y : model.x)) * out.plot.width;
    const auto size = LabelExtent(t, Access::Rotation(horizontal_axis));
    t.show_label = horizontal_labels && size.width <= bounds.width && t.position - size.width / 2 >= last_right;
    if (t.show_label) last_right = t.position + size.width / 2 + 8.0F;
  }
  float last_bottom = -std::numeric_limits<float>::infinity();
  for (auto& t : out.y_ticks) {
    if (c.heatmap) {
      t.position = out.plot.y + static_cast<float>(AxisFraction(c.y, t.value, model.y)) * out.plot.height;
      continue;
    }
    t.position = horizontal ? out.plot.y + static_cast<float>(AxisFraction(vertical_axis, t.value, model.x)) * out.plot.height :
        out.plot.y + (1.0F - static_cast<float>(AxisFraction(vertical_axis, t.value, model.y))) * out.plot.height;
  }
  std::sort(out.y_ticks.begin(), out.y_ticks.end(), [](const auto& a, const auto& b) { return a.position < b.position; });
  for (auto& t : out.y_ticks) {
    const auto [width, height] = LabelExtent(t, Access::Rotation(vertical_axis));
    t.show_label = vertical_labels && width + 8.0F <= left && t.position - height / 2 >= last_bottom;
    if (t.show_label) last_bottom = t.position + height / 2 + 4.0F;
  }
  if (c.secondary) {
    float last_top = std::numeric_limits<float>::infinity();
    for (auto& tick : out.secondary_ticks) {
      const auto extent = LabelExtent(tick, Access::Rotation(*c.secondary));
      tick.position = out.plot.y + (1 - static_cast<float>(AxisFraction(*c.secondary, tick.value, model.secondary))) * out.plot.height;
      tick.show_label = Access::Labels(*c.secondary) && extent.width + 8 <= right &&
                        tick.position + extent.height / 2 <= last_top;
      if (tick.show_label) last_top = tick.position - extent.height / 2 - 4;
    }
  }
  return out;
}

void PaintCartesianSurface(PaintContext& paint, const Presentation& p, const Model& model,
                           const CartesianSurfaceLayout& layout, float opacity) {
  const auto& c = *p.config;
  const Rect bounds = layout.bounds;
  const Rect plot = layout.plot;
  if (bounds.IsEmpty()) return;
  if (c.heatmap) PaintHeatmapLegend(paint, p, layout.ramp);
  ClipGuard clip(paint, bounds);
  paint.DrawRect(plot, *p.style.background);
  const bool horizontal = c.kind == Kind::Bar && c.orientation == ChartOrientation::Horizontal;
  if (c.radar) {
    PaintRadarAxes(paint, p, layout);
    PaintCartesianMarks(paint, p, layout.geometry, opacity);
    PaintCartesianDataLabels(paint, p, layout, opacity);
    if (!model.count) paint.DrawText(plot, p.empty_label, *p.style.axis.text,
        {.shaping = p.shaping, .align = TextAlign::Center, .vertical_align = TextVerticalAlign::Center});
    return;
  }
  const auto& xa = horizontal ? c.y : c.x;
  const auto& ya = horizontal ? c.x : c.y;
  const StrokeStyle stroke{.width = *p.style.axis.width};
  for (const auto& t : layout.x_ticks) {
    if (Access::Grid(xa)) paint.DrawLine({t.position, plot.y}, {t.position, plot.y + plot.height}, *p.style.axis.grid, stroke);
    paint.DrawLine({t.position, plot.y + plot.height}, {t.position, plot.y + plot.height + 4.0F}, *p.style.axis.line, stroke);
    if (t.show_label) {
      if (const float angle = Access::Rotation(xa)) {
        const auto size = LabelExtent(t, angle);
        DrawRotatedLabel(paint, p, t, {std::clamp(t.position, bounds.x + size.width / 2,
            bounds.x + bounds.width - size.width / 2), plot.y + plot.height + 7.0F + size.height / 2}, angle, layout.exact_metrics);
        continue;
      }
      const float x = std::clamp(t.position - t.metrics.advance / 2, bounds.x,
                                 std::max(bounds.x, bounds.x + bounds.width - t.metrics.advance));
      const float y = plot.y + plot.height + 7.0F;
      const float box_w = std::min(bounds.width, std::max(t.metrics.advance + 8.0F, 24.0F));
      const float box_x = std::clamp(t.position - box_w * 0.5F, bounds.x, std::max(bounds.x, bounds.x + bounds.width - box_w));
      DrawAxisLabel(paint, p, t, {x, y}, layout.exact_metrics,
                    {box_x, y - 1.0F, box_w, t.metrics.font_metrics.LineHeight() + 2.0F}, TextAlign::Center);
    }
  }
  for (const auto& t : layout.y_ticks) {
    if (Access::Grid(ya)) paint.DrawLine({plot.x, t.position}, {plot.x + plot.width, t.position}, *p.style.axis.grid, stroke);
    paint.DrawLine({plot.x - 4.0F, t.position}, {plot.x, t.position}, *p.style.axis.line, stroke);
    if (t.show_label) {
      if (const float angle = Access::Rotation(ya)) {
        DrawRotatedLabel(paint, p, t, {plot.x - 8.0F - LabelExtent(t, angle).width / 2, t.position}, angle, layout.exact_metrics);
        continue;
      }
      const float line_h = t.metrics.font_metrics.LineHeight();
      DrawAxisLabel(paint, p, t, {plot.x - 8.0F - t.metrics.advance, t.position - line_h / 2},
                    layout.exact_metrics,
                    {bounds.x, t.position - line_h * 0.5F - 1.0F, std::max(0.0F, plot.x - bounds.x - 8.0F), line_h + 2.0F},
                    TextAlign::Trailing);
    }
  }
  if (c.secondary && Access::Visible(*c.secondary)) {
    const float edge = plot.x + plot.width;
    paint.DrawLine({edge, plot.y}, {edge, plot.y + plot.height}, *p.style.axis.line, stroke);
    for (const auto& tick : layout.secondary_ticks) {
      if (Access::Grid(*c.secondary)) paint.DrawLine({plot.x, tick.position}, {edge, tick.position}, *p.style.axis.grid, stroke);
      paint.DrawLine({edge, tick.position}, {edge + 4, tick.position}, *p.style.axis.line, stroke);
      if (tick.show_label) {
        const float angle = Access::Rotation(*c.secondary);
        DrawRotatedLabel(paint, p, tick, {edge + 8 + LabelExtent(tick, angle).width / 2, tick.position}, angle, layout.exact_metrics);
      }
    }
    paint.DrawText({plot.x + plot.width / 2, bounds.y, plot.width / 2, 20}, p.secondary_title,
                   *p.style.axis.text, {.shaping = p.shaping, .align = TextAlign::Trailing, .wrap = TextWrap::NoWrap});
  }
  if (Access::Visible(xa)) paint.DrawLine({plot.x, plot.y + plot.height}, {plot.x + plot.width, plot.y + plot.height}, *p.style.axis.line, stroke);
  if (Access::Visible(ya)) paint.DrawLine({plot.x, plot.y}, {plot.x, plot.y + plot.height}, *p.style.axis.line, stroke);
  if (Access::Visible(xa)) paint.DrawText({plot.x, bounds.y + bounds.height - 19.0F, plot.width, 19.0F},
      horizontal ? p.y_title : p.x_title, *p.style.axis.text, {.shaping = p.shaping, .align = TextAlign::Center, .wrap = TextWrap::NoWrap});
  if (Access::Visible(ya)) paint.DrawText({plot.x, bounds.y, p.secondary_title.empty() ? plot.width : plot.width / 2, 20.0F}, horizontal ? p.x_title : p.y_title,
      *p.style.axis.text, {.shaping = p.shaping, .wrap = TextWrap::NoWrap});
  {
    ClipGuard plot_clip(paint, plot);
    PaintOverlays(paint, p, model, plot, true);
    if (!c.heatmap) PaintCartesianMarks(paint, p, layout.geometry, opacity);
    PaintOverlays(paint, p, model, plot, false);
    if (c.heatmap) PaintHeatmap(paint, p, layout, opacity);
    if (model.count == 0) paint.DrawText(plot, p.empty_label, *p.style.axis.text,
        {.shaping = p.shaping, .align = TextAlign::Center, .vertical_align = TextVerticalAlign::Center});
  }
  if (model.count > 0) PaintCartesianDataLabels(paint, p, layout, opacity);
}

// Use compact representative geometry without reducing resolved brushes to a single palette color.
void PaintLegendSwatch(PaintContext& paint, Size size, Kind kind, const MarkStyle& style) {
  const Rect bounds{2.0F, 2.0F, std::max(0.0F, size.width - 4.0F), std::max(0.0F, size.height - 4.0F)};
  const Point center{size.width / 2.0F, size.height / 2.0F};
  ClipGuard clip(paint, {0.0F, 0.0F, size.width, size.height});
  if (kind == Kind::Line) {
    Path line;
    line.MoveTo({bounds.x, center.y}).LineTo({bounds.x + bounds.width, center.y});
    paint.StrokePath(line, style.stroke, bounds, style.stroke_style);
  } else if (kind == Kind::Area || kind == Kind::Bar) {
    const auto path = Path::RoundedRect(bounds, CornerRadii{kind == Kind::Bar ? style.corner_radius : 0.0F});
    paint.FillPath(path, style.fill, bounds);
    if (kind == Kind::Area) {
      Path line;
      line.MoveTo({bounds.x, bounds.y}).LineTo({bounds.x + bounds.width, bounds.y});
      paint.StrokePath(line, style.stroke, bounds, style.stroke_style);
    } else {
      paint.StrokePath(path, style.stroke, bounds, style.stroke_style);
    }
  }
  if (kind != Kind::Bar && style.marker.visible.value_or(false) && style.marker.area.value_or(0.0F) > 0.0F) {
    const auto path = MarkerPath(center, 48.0F, *style.marker.shape);
    paint.FillPath(path, *style.marker.fill);
    paint.StrokePath(path, *style.marker.stroke, *style.marker.stroke_style);
  }
}

// The enclosing public Scope owns these hooks and the externally bound typed events.
[[huxerui::composable]] View BuildChart(std::shared_ptr<const ViewConfig> config) {
  ValidateConfig(*config);
  Require(config->accessibility.max_data_nodes >= 1 && config->accessibility.max_data_nodes <= 512,
          "Chart accessibility node limit must be between 1 and 512");
  Require(std::isfinite(config->animation.update.duration) && config->animation.update.duration >= 0.0,
          "Chart animation duration must be finite and nonnegative");
  const auto presentation = UsePresentation(config);
  const auto events = UseEvents();
  const auto popup_target = UseViewHandle();
  if (config->crosshair.stroke_style) ValidateStroke(*config->crosshair.stroke_style);
  const bool zoom = config->navigation.zoom != ChartNavigationAxes::None;
  const bool pan = config->navigation.pan != ChartNavigationAxes::None;
  const auto gesture_plot = zoom || pan ? std::make_shared<Rect>() : nullptr;
  ChartSurface chart_surface{
      .gesture_plot = gesture_plot,
      .config = config,
      .presentation = presentation,
      .tooltip = UseEnvironment<TooltipStyle>(),
      .summary = UseString(config->accessibility.summary),
      .count_label = UseString(::charts::strings::count),
      .representative_label = UseString(::charts::strings::representative),
      .popup = UsePopup(),
      .popup_target = popup_target,
  };
  // The extension emits on its mounted Canvas. Forward those bindings to the enclosing component emitter
  // so each chart's externally attached handlers receive only that chart's events.
  View surface = Canvas([](PaintContext&, Size) {})
      .With(std::move(chart_surface), popup_target, Focusable(), Grow(),
            Frame{.min_width = 240.0F, .min_height = 180.0F})
      .On<ChartEvents::SelectionRequested>([events](const ChartDatumInfo& info) { events.Emit<ChartEvents::SelectionRequested>(info); })
      .On<ChartEvents::HoverChanged>([events](const std::optional<ChartDatumInfo>& info) { events.Emit<ChartEvents::HoverChanged>(info); });
  if (gesture_plot) {
    const auto request = [events, config, gesture_plot](Point anchor, Point delta, float scale) {
      const auto next = NavigateViewport(*config, *gesture_plot, anchor, delta, scale);
      if (next == config->viewport) return false;
      events.Emit<ChartEvents::ViewportRequested>(next);
      return true;
    };
    surface = std::move(surface).With(TransformGesture{})
        .On<TransformEvents::Changed>([request](const TransformEvent& gesture) {
          request(gesture.centroid, gesture.pan, gesture.scale);
        });
    if (pan) {
      const bool horizontal = config->orientation == ChartOrientation::Horizontal;
      const auto axes = config->navigation.pan;
      DragGesture drag;
      if (axes != ChartNavigationAxes::Both)
        drag.axis = (axes == ChartNavigationAxes::X) != horizontal ? Axis::Horizontal : Axis::Vertical;
      surface = std::move(surface).With(drag)
          .On<DragEvents::Changed>([request](const DragEvent& gesture) { request(gesture.position, gesture.delta, 1); });
    }
    if (zoom) {
      surface = std::move(surface).On<ViewEvents::ScrollInput>([request, gesture_plot](const ScrollInputEvent& event) {
        const auto plot = *gesture_plot;
        return request({plot.x + plot.width / 2, plot.y + plot.height / 2}, {},
                       std::exp(std::clamp(-event.delta_y * 0.004F, -3.0F, 3.0F)));
      });
    }
  }
  Views legend_items;
  if (config->legend.visible && !config->heatmap) {
    for (std::size_t i = 0; i < config->data->entries.size(); ++i) {
      const auto& entry = config->data->entries[i];
      View label = Row {
        Canvas([style = presentation->marks[i], kind = SeriesAt(*config, i).kind](PaintContext& paint, Size size) {
          PaintLegendSwatch(paint, size, kind, style);
        }).With(Frame{.width = 24.0F, .height = 16.0F}),
        Text(presentation->series_labels[i]).Style(*presentation->style.legend.text),
      }.With(Spacing(6.0F), CrossAlign(CrossAxisAlignment::Center), Padding(4.0F),
             Opacity(entry.visible ? 1.0F : 0.45F));
      if (config->legend.interactive) {
        // Visibility remains controlled by the input snapshot; the entry requests its next value without mutating it.
        legend_items.Add(std::move(label)
            .OnClick([events, key = entry.key, visible = entry.visible] {
              events.Emit<ChartEvents::SeriesVisibilityRequested>(ChartSeriesVisibilityRequest{key, !visible});
            })
            .With(Semantics{.role = SemanticRole::Checkbox, .label = presentation->series_labels[i],
                            .checked = entry.visible ? SemanticCheckedState::Checked : SemanticCheckedState::Unchecked,
                            .descendants = SemanticDescendantPolicy::Exclude})
            .Key(entry.key));
      } else {
        legend_items.Add(std::move(label).Key(entry.key));
      }
    }
  }
  View legend = Flow {legend_items}.With(Spacing(*presentation->style.legend.spacing));
  View content = surface;
  if (config->legend.visible && !config->heatmap) {
    switch (config->legend.placement) {
      case ChartLegendPlacement::Top: content = Column {legend, surface}.With(Grow(), CrossAlign(CrossAxisAlignment::Stretch)); break;
      case ChartLegendPlacement::Bottom: content = Column {surface, legend}.With(Grow(), CrossAlign(CrossAxisAlignment::Stretch)); break;
      case ChartLegendPlacement::Start: content = Row {legend, surface}.With(Grow(), CrossAlign(CrossAxisAlignment::Stretch)); break;
      case ChartLegendPlacement::End: content = Row {surface, legend}.With(Grow(), CrossAlign(CrossAxisAlignment::Stretch)); break;
    }
  }
  if (presentation->title.empty()) return content;
  return Column {
    Text(presentation->title, TextRole::Title).Style(*presentation->style.title),
    content,
  }.With(Spacing(8.0F), CrossAlign(CrossAxisAlignment::Stretch));
}

} // namespace huxerui::charts_detail
