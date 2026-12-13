#pragma once

#include "cosmic_model.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace cosmic {

// A sight segment must be covered continuously by the map's walkable union.
// This uses rectangle clipping, so a thin wall cannot be skipped by sampling.
inline bool visible_between(const Map &map, Point from, Point to, float range) {
	if (!std::isfinite(from.x) || !std::isfinite(from.y) || !std::isfinite(to.x) || !std::isfinite(to.y) ||
			!std::isfinite(range) || range < 0) {
		return false;
	}
	const double dx = double(to.x) - from.x, dy = double(to.y) - from.y;
	if (std::hypot(dx, dy) > double(range)) {
		return false;
	}
	std::vector<std::pair<double, double>> intervals;
	intervals.reserve(map.walkable.size());
	for (const Rect &rect : map.walkable) {
		if (!std::isfinite(rect.x) || !std::isfinite(rect.y) || !std::isfinite(rect.w) || !std::isfinite(rect.h) ||
				rect.w <= 0 || rect.h <= 0) {
			continue;
		}
		double enter = 0, exit = 1;
		bool intersects = true;
		for (int axis = 0; axis < 2; ++axis) {
			const double origin = axis == 0 ? from.x : from.y, delta = axis == 0 ? dx : dy;
			const double minimum = axis == 0 ? rect.x : rect.y;
			const double maximum = minimum + (axis == 0 ? double(rect.w) : double(rect.h));
			if (delta == 0) {
				if (origin < minimum || origin > maximum) {
					intersects = false;
				}
			} else {
				double low = (minimum - origin) / delta, high = (maximum - origin) / delta;
				if (low > high) {
					std::swap(low, high);
				}
				enter = std::max(enter, low);
				exit = std::min(exit, high);
				if (enter > exit) {
					intersects = false;
				}
			}
		}
		if (intersects) {
			intervals.push_back({ enter, exit });
		}
	}
	std::sort(intervals.begin(), intervals.end());
	double covered = 0;
	for (const auto &interval : intervals) {
		if (interval.first > covered + 1e-12) {
			return false;
		}
		covered = std::max(covered, interval.second);
		if (covered >= 1) {
			return true;
		}
	}
	return false;
}

} // namespace cosmic
