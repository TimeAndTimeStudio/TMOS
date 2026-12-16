#include "../../../TMA/tma/browser/tma_overlay_geometry.h"
#include <cassert>
#include <iostream>

int main() {
  using namespace tma;
  OverlayRectangle source{}, destination{};
  assert(CropOverlayGeometry({10, 5, 320, 180}, {-100, 20, 400, 200},
      {2500, 0, 1000, 0}, &source, &destination));
  assert(source.x == 90 && source.y == 5 && source.width == 208 && source.height == 180);
  assert(destination.x == 0 && destination.y == 20 && destination.width == 260 && destination.height == 200);
  assert(CropOverlayGeometry({0, 0, 1920, 1080}, {20, 30, 640, 360}, {}, &source, &destination));
  assert(source.width == 1920 && destination.width == 640 && destination.x == 20);
  assert(!CropOverlayGeometry({0, 0, 640, 360}, {0, 0, 640, 360},
      {5000, 0, 5000, 0}, &source, &destination));
  assert(!CropOverlayGeometry({0, 0, 16, 16}, {0, 0, 16, 16},
      {9999, 0, 0, 0}, &source, &destination));
  assert(!CropOverlayGeometry({0, 0, 640, 360}, {-30, 0, 640, 360}, {}, &source, &destination));
  assert(!CropOverlayGeometry({0, 0, 640, 360}, {0, 0, 640, 360}, {-1, 0, 0, 0}, &source, &destination));
  std::cout << "Native overlay crop/placement geometry fixtures passed\n";
}
