#include "../../../TMA/tma/browser/tma_preview_timing.h"
#include <cassert>
#include <iostream>
int main() {
  using namespace tma;
  const uint64_t now = 10000000000u;
  assert(PreviewFrameIsFresh(now, now));
  assert(PreviewFrameIsFresh(now - kPreviewStaleAfterNs, now));
  assert(!PreviewFrameIsFresh(now - kPreviewStaleAfterNs - 1, now));
  assert(!PreviewFrameIsFresh(now + 1, now));
  assert(!PreviewFrameIsFresh(0, now));
  assert(!PreviewFrameMustClear(0, now));
  assert(!PreviewFrameMustClear(now - kPreviewStaleAfterNs, now));
  assert(PreviewFrameMustClear(now - kPreviewStaleAfterNs - 1, now));
  assert(PreviewFrameMustClear(now + 1, now));
  std::cout << "Preview privacy timing: stale, missing and future frame rejection passed\n";
}
