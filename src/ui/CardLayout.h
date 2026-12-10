#pragma once
#include <algorithm>

namespace wbb {
// All values are DIPs. The complete number box is reserved, including ≈100%.
struct CardLayout {
    float tagWidth, progressLeft, progressRight, numberLeft, numberRight;
};
inline CardLayout cardLayout(float width, float measuredTag, bool chargingVoltageOnly = false) {
    // A charging explanation owns its own line; the bar shares the lower line with the label.
    if (chargingVoltageOnly) return {width - 144, 62, width - 154, width - 142, width - 82};
    const float tag = std::clamp(measuredTag, 36.f, 94.f);
    const float numberLeft = width - 134;
    return {tag, 62 + tag + 8, std::min(width - 144, numberLeft - 12), numberLeft, width - 82};
}
}
