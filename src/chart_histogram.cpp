#include "chart_internal.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numeric>

namespace huxerui {
using charts_detail::Require;

HistogramChartData::HistogramChartData(std::vector<HistogramBin> bins) {
  auto data = std::make_shared<charts_detail::Data>();
  auto index = std::make_shared<charts_detail::SampleIndex>();
  double edge = -std::numeric_limits<double>::infinity();
  for (const auto& bin : bins) {
    const auto i = index->samples.size();
    Require(!bin.key.empty() && index->by_key.emplace(bin.key, i).second, "Histogram keys must be unique and nonempty");
    charts_detail::ValidateDomain({bin.lower, bin.upper});
    Require(edge <= bin.lower, "Histogram bins must be ordered and nonoverlapping");
    edge = bin.upper;
    Require(std::isfinite(bin.count) && bin.count >= 0, "Histogram weight must be finite and nonnegative");
    data->total_weight += bin.count;
    Require(std::isfinite(data->total_weight), "Histogram total overflow");
    index->samples.push_back({.x = std::midpoint(bin.lower, bin.upper), .y = bin.count, .original_index = i});
  }
  data->bins = std::move(bins);
  data->entries.push_back({"", {}, true, index});
  data_ = std::move(data);
}

HistogramChartData HistogramChartData::FromSamples(std::span<const double> samples) {
  if (samples.empty()) return HistogramChartData{};
  return FromSamples(samples, 1 + static_cast<std::size_t>(std::ceil(std::log2(static_cast<double>(samples.size())))));
}

HistogramChartData HistogramChartData::FromSamples(std::span<const double> samples, std::size_t bin_count) {
  Require(bin_count > 0 && bin_count < std::vector<double>().max_size(), "Invalid histogram bin count");
  if (samples.empty()) return HistogramChartData{};
  const auto [lo, hi] = std::minmax_element(samples.begin(), samples.end());
  const auto range = charts_detail::AutoDomain(*lo, *hi, false);
  std::vector<double> edges(bin_count + 1);
  for (std::size_t i = 0; i <= bin_count; ++i)
    edges[i] = std::lerp(range.min, range.max, static_cast<double>(i) / static_cast<double>(bin_count));
  return FromSamples(samples, edges);
}

HistogramChartData HistogramChartData::FromSamples(std::span<const double> samples, std::span<const double> boundaries) {
  Require(boundaries.size() >= 2, "A histogram needs at least two edges");
  std::vector<HistogramBin> bins;
  for (std::size_t i = 1; i < boundaries.size(); ++i) {
    const auto a = boundaries[i - 1], b = boundaries[i];
    charts_detail::ValidateDomain({a, b});
    // Edge-based identity remains stable when bins are inserted before an existing interval.
    bins.push_back({std::to_string(std::bit_cast<std::uint64_t>(a)) + "/" +
                    std::to_string(std::bit_cast<std::uint64_t>(b)), a, b});
  }
  for (double sample : samples) {
    Require(sample >= boundaries.front() && sample <= boundaries.back(), "Sample outside histogram boundaries");
    const auto it = std::upper_bound(boundaries.begin(), boundaries.end(), sample);
    const auto index = static_cast<std::size_t>(it - boundaries.begin() - 1);
    ++bins[std::min(index, bins.size() - 1)].count;
  }
  return HistogramChartData(std::move(bins));
}

std::span<const HistogramBin> HistogramChartData::Bins() const noexcept { return data_->bins; }

} // namespace huxerui
