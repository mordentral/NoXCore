#include "inventory_slider.hpp"

#include <algorithm>
#include <cmath>

namespace noxsdl {

namespace {

constexpr float kKnobLowest = static_cast<float>(InventorySlider::kLength - InventorySlider::kKnob); // 75

int floorInt(float v)
{
    return static_cast<int>(std::floor(v));
}

} // namespace

float InventorySlider::scale() const
{
    // The track less a 10-pixel thumb over the range, kept as a float (whatever the knob's own size).
    return static_cast<float>(kLength - kScaleThumb) / static_cast<float>(most_);
}

void InventorySlider::set(int scroll, int most)
{
    most_ = std::max(1, most);
    // Truncated, as the game's float to int conversion does (the product worked out in double).
    knob_ = static_cast<float>(static_cast<int>(static_cast<double>(std::clamp(scroll, 0, most_)) *
                                                static_cast<double>(scale())));
}

bool InventorySlider::onTrack(float x, float y)
{
    return x >= kX && x < kX + kWidth && y >= kTop && y < kTop + kLength;
}

bool InventorySlider::onKnob(float x, float y) const
{
    const float top = static_cast<float>(kTop) + knob_;
    return onTrack(x, y) && y >= top && y < top + kKnob;
}

int InventorySlider::grab(float y)
{
    held_ = true;
    lastY_ = y;
    // Held, the box is kept on the track at once (one put lower by the scale comes up to its end).
    knob_ = std::clamp(knob_, 0.0f, kKnobLowest);
    return fromMouse(y);
}

int InventorySlider::drag(float y)
{
    knob_ = std::clamp(knob_ + (y - lastY_), 0.0f, kKnobLowest);
    lastY_ = y;
    return fromMouse(y);
}

int InventorySlider::click(float y)
{
    const int my = floorInt(y);
    knob_ = static_cast<float>(std::min(my, kTop + kLength - kScaleThumb) - kTop - 5);
    return fromMouse(y);
}

int InventorySlider::fromMouse(float y)
{
    const int my = floorInt(y);
    if (my < kTop) {
        knob_ = 0;
        return 0;
    }
    if (my >= kTop + kLength) {
        knob_ = kKnobLowest;
        return most_;
    }
    // The height down the track over the scale, truncated (the box stays where the mouse moved it).
    const int down = static_cast<int>(static_cast<double>(my - kTop) / static_cast<double>(scale()));
    return std::min(down, most_);
}

} // namespace noxsdl
