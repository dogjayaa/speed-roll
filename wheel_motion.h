#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace wheel {
constexpr int deltaPerNotch = 120;

struct Distance {
    double remainder = 0;

    int take(double delta) {
        const double total = remainder + delta;
        const int whole = static_cast<int>(total / deltaPerNotch);
        remainder = total - whole * deltaPerNotch;
        return whole;
    }
};

struct Vertical {
    int direction = 0;
    double lastMs = 0;
    int fastDistance = 0;
    Distance extra;

    struct Result { int notches; bool newStream; };

    Result advance(int delta, double now, double threshold, int minTicks,
                   double maximum, double power) {
        if (!delta) return {0, false};
        const int sign = delta > 0 ? 1 : -1;
        const int distance = std::abs(delta);
        const double interval = (now - lastMs) * deltaPerNotch / distance;
        const bool restart = direction != sign || interval >= threshold;
        lastMs = now;
        direction = sign;
        if (restart) {
            fastDistance = 0;
            extra = {};
            return {0, true};
        }
        fastDistance = std::min(minTicks * deltaPerNotch, fastDistance + distance);
        if (fastDistance < minTicks * deltaPerNotch) return {0, false};
        const double ratio = std::clamp(1.0 - interval / threshold, 0.0, 1.0);
        return {extra.take(delta * (maximum - 1.0) * std::pow(ratio, power)), false};
    }
};

inline unsigned waitMs(std::uint64_t now, std::uint64_t due) {
    return due <= now ? 0u : static_cast<unsigned>(due - now);
}
}  // namespace wheel
