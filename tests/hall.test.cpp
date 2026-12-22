#include <doctest/doctest.h>

#include <cmath>
#include "../engine/hall/hall.h"

TEST_CASE("Hall: Pre-Delay сдвигает импульс ровно на заданное время") {
  for (int rate : {44100, 48000, 96000}) {
    Hall immediate(rate, {.preDelayMs = 0, .modDepthMs = 0});
    Hall delayed(rate, {.preDelayMs = 10, .modDepthMs = 0});
    for (int i = 0; i < rate / 100; ++i) {
      const auto [l, r] = delayed.process(i == 0, 0);
      REQUIRE(l == 0);
      REQUIRE(r == 0);
    }
    bool audible = false;
    for (int i = 0; i < rate / 4; ++i) {
      const auto frame = immediate.process(i == 0, 0);
      audible |= frame[0] != 0;
      REQUIRE(frame == delayed.process(0, 0));
    }
    CHECK(audible);
  }
}

TEST_CASE("Hall: стереохвост моноимпульса нарастает и затихает") {
  constexpr int rate = 48000;
  Hall hall(rate, {});
  double left = 0, right = 0, product = 0;
  double start = 0, early = 0, middle = 0, late = 0;
  for (int i = 0; i < rate * 6; ++i) {
    const auto [l, r] = hall.process(i == 0, i == 0);
    left += l*l;
    right += r*r;
    product += l*r;
    const double energy = l*l + r*r;
    if (i < rate / 16) start += energy;
    if (i < rate / 2) early += energy;
    if (i >= rate && i < rate * 1.5) middle += energy;
    if (i >= rate * 5 && i < rate * 5.5) late += energy;
  }
  CHECK(std::abs(product) < .5 * std::sqrt(left * right));
  CHECK(start < early * .05);
  CHECK(middle > early * .001);
  CHECK(late < middle * .001);
  CHECK(late > middle * 1e-7);
}
