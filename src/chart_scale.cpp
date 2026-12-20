#include "chart_internal.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>

namespace huxerui::charts_detail {
namespace {

double NiceStep(double span, std::size_t count) {
  const double raw = span / static_cast<double>(count - 1);
  if (!(raw > 0.0) || !std::isfinite(raw)) return 0.0;
  const double unit = std::pow(10.0, std::floor(std::log10(raw)));
  for (double factor : {1.0, 2.0, 2.5, 5.0, 10.0}) {
    if (unit * factor >= raw) return unit * factor;
  }
  return raw;
}

using namespace std::chrono;

// Restrict calendar conversion to the four-digit year range. Extreme values retain numeric labels.
bool CalendarRange(double ms) {
  return ms >= -62135596800000.0 && ms < 253402300800000.0;
}

std::vector<double> TimeTicks(ChartNumericDomain domain, double interval, std::size_t budget) {
  std::vector<double> result;
  if (!CalendarRange(domain.min) || !CalendarRange(domain.max)) return result;
  constexpr double day_ms = 86400000.0;
  for (double step : {1., 2., 5., 10., 20., 50., 100., 200., 500., 1000., 2000., 5000., 10000., 15000., 30000.,
                      60000., 120000., 300000., 600000., 900000., 1800000., 3600000., 7200000., 10800000.,
                      21600000., 43200000., day_ms, 2 * day_ms, 7 * day_ms, 14 * day_ms}) {
    if (step < interval) continue;
    for (double v = std::ceil(domain.min / step) * step; v <= domain.max && result.size() < budget; v += step)
      result.push_back(v);
    return result;
  }
  const auto first = year_month_day{floor<days>(sys_time<milliseconds>{milliseconds{static_cast<long long>(domain.min)}})};
  const auto stride = interval <= 31 * day_ms ? 1 : interval <= 93 * day_ms ? 3 : interval <= 186 * day_ms ? 6 :
      12 * static_cast<int>(std::ceil(interval / (365.2425 * day_ms)));
  int index = static_cast<int>(first.year()) * 12 + static_cast<int>(static_cast<unsigned>(first.month())) - 1;
  for (index -= index % stride; index < 120000 && result.size() < budget; index += stride) {
    const auto date = year{index / 12} / month{static_cast<unsigned>(index % 12 + 1)} / 1;
    const double ms = static_cast<double>(sys_days{date}.time_since_epoch().count()) * day_ms;
    if (ms > domain.max) break;
    if (ms >= domain.min) result.push_back(ms);
  }
  return result;
}

} // namespace

double ScaleValue(const ChartAxis& axis, double value) {
  if (!Access::Base(axis)) return value;
  Require(value > 0.0, "Logarithmic axes require positive data");
  const double base = Access::Base(axis);
  const double exponent = std::log(value) / std::log(base);
  const double power = std::round(exponent);
  // Division of rounded logarithms can put an exact power just outside the tick range.
  if (exponent != power && std::abs(exponent - power) <= 4 * std::numeric_limits<double>::epsilon() * std::abs(power) &&
      std::pow(base, power) == value) return power;
  return exponent;
}

double AxisFraction(const ChartAxis& axis, double scaled, ChartNumericDomain domain) {
  const double f = Fraction(scaled, domain);
  return Access::Reversed(axis) ? 1.0 - f : f;
}

ChartNumericDomain ScaleDomain(const ChartAxis& axis, double min, double max) {
  if (const auto explicit_range = Access::Domain(axis)) {
    ChartNumericDomain range{ScaleValue(axis, explicit_range->min), ScaleValue(axis, explicit_range->max)};
    ValidateDomain(range);
    return range;
  }
  auto range = AutoDomain(min, max, Access::Zero(axis));
  if (Access::Nice(axis) && !Access::Time(axis)) {
    const auto step = Access::Base(axis) ? 1.0 : NiceStep(range.max - range.min, Access::Count(axis));
    if (step > 0.0) {
      const auto lo = std::floor(range.min / step) * step;
      const auto hi = std::ceil(range.max / step) * step;
      if (std::isfinite(lo) && std::isfinite(hi) && lo < hi) return {lo, hi};
    }
  }
  return range;
}

std::vector<double> ScaleTicks(const ChartAxis& axis, ChartNumericDomain domain, std::size_t budget) {
  const double span = domain.max - domain.min;
  const double interval = span / static_cast<double>(budget - 1);
  std::vector<double> ticks;
  if (Access::Time(axis)) ticks = TimeTicks(domain, interval, budget);
  else if (Access::Base(axis) || Access::Nice(axis)) {
    double step = NiceStep(span, budget);
    if (Access::Base(axis)) step = std::max(1.0, std::ceil(interval));
    if (step > 0.0 && std::isfinite(step)) {
      const double start = std::ceil(domain.min / step);
      for (std::size_t i = 0; i < budget; ++i) {
        const double v = (start + static_cast<double>(i)) * step;
        if (v > domain.max) break;
        if (v >= domain.min && (ticks.empty() || ticks.back() < v)) ticks.push_back(v);
      }
    }
  }
  if (ticks.size() < 2) {
    ticks.clear();
    for (std::size_t i = 0; i < budget; ++i)
      ticks.push_back(std::lerp(domain.min, domain.max, static_cast<double>(i) / static_cast<double>(budget - 1)));
  }
  return ticks;
}

std::string Format(const ChartAxis& axis, double value) {
  if (const auto& formatter = Access::Formatter(axis)) return (*formatter)(value);
  if (!Access::Time(axis) || !CalendarRange(value)) return Number(value);
  const sys_time<milliseconds> point{milliseconds{static_cast<long long>(std::floor(value))}};
  const auto day_point = floor<days>(point);
  const year_month_day date{day_point};
  const hh_mm_ss clock{point - day_point};
  char label[40];
  std::snprintf(label, sizeof(label), "%04d-%02u-%02u %02d:%02d:%02d.%03d", static_cast<int>(date.year()),
                static_cast<unsigned>(date.month()), static_cast<unsigned>(date.day()),
                static_cast<int>(clock.hours().count()), static_cast<int>(clock.minutes().count()),
                static_cast<int>(clock.seconds().count()), static_cast<int>(clock.subseconds().count()));
  return std::string(label, point == day_point ? 10 : clock.subseconds().count() ? 23 : 19);
}

} // namespace huxerui::charts_detail
