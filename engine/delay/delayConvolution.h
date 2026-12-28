#pragma once

#include "./delayResampler.h"

#if defined(__SSE2__)
#include <cstring>
#include <emmintrin.h>
#endif

namespace delay_detail {
  // Четыре независимые стереосуммы. Остаток прибавляем после их объединения.
  template<bool vectorize = true>
  inline DelayFrame convolve(const DelayFrame* samples, const float* weights, size_t count) {
    const auto accumulate = [](DelayFrame& pair, DelayFrame sample, float weight) {
      pair.left += sample.left * weight;
      pair.right += sample.right * weight;
    };
    size_t i = 0;
    DelayFrame sum;
#if defined(__SSE2__)
    if constexpr (vectorize) {
      // В регистрах пары L0 R0 L1 R1 и L2 R2 L3 R3. Копируем без
      // требований к выравниванию и без обращения к кадрам через float*.
      static_assert(sizeof(DelayFrame) == 2 * sizeof(float));
      const auto zero = _mm_setzero_ps();
      auto first = zero;
      auto second = zero;
      for (; i + 4 <= count; i += 4) {
        __m128 lo, hi;
        std::memcpy(&lo, samples + i, sizeof(lo));
        std::memcpy(&hi, samples + i + 2, sizeof(hi));
        const auto w = _mm_loadu_ps(weights + i);
        first = _mm_add_ps(first, _mm_mul_ps(lo, _mm_unpacklo_ps(w, w)));
        second = _mm_add_ps(second, _mm_mul_ps(hi, _mm_unpackhi_ps(w, w)));
      }
      // Складываем пары строго в порядке 0, 1, 2, 3, как в переносимом цикле.
      auto total = _mm_add_ps(zero, first);
      total = _mm_add_ps(total, _mm_movehl_ps(zero, first));
      total = _mm_add_ps(total, second);
      total = _mm_add_ps(total, _mm_movehl_ps(zero, second));
      sum.left = _mm_cvtss_f32(total);
      sum.right = _mm_cvtss_f32(_mm_shuffle_ps(total, total, _MM_SHUFFLE(0, 0, 0, 1)));
    } else
#endif
    {
      DelayFrame partial[4]{};
      for (; i + 4 <= count; i += 4) {
        accumulate(partial[0], samples[i], weights[i]);
        accumulate(partial[1], samples[i + 1], weights[i + 1]);
        accumulate(partial[2], samples[i + 2], weights[i + 2]);
        accumulate(partial[3], samples[i + 3], weights[i + 3]);
      }
      for (const auto& pair : partial) {
        sum.left += pair.left;
        sum.right += pair.right;
      }
    }
    for (; i < count; ++i) {
      accumulate(sum, samples[i], weights[i]);
    }
    return sum;
  }
}
