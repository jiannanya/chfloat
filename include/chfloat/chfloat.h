#pragma once

// Header-only, locale-independent C++17 numeric parsing.
#include <chfloat/detail/float_parse.h>
#include <limits>
#include <type_traits>

namespace chfloat {
enum class errc : int { ok = 0, invalid_argument = 1, result_out_of_range = 2 };
struct from_chars_result { const char* ptr; errc ec; };
// These are chfloat API values, not std::chars_format values.
enum class chars_format : unsigned { general = 0, scientific = 1, fixed = 2, hex = 3 };

namespace detail {
template <class T>
using enable_integer = std::enable_if_t<std::is_integral<T>::value && !std::is_same<T, bool>::value, int>;

template <class T, class U>
inline from_chars_result store_integer(const char* p, U value, bool neg, T& out) noexcept {
  if constexpr (std::is_signed<T>::value) {
    // Subtract before conversion to represent the signed minimum portably.
    out = neg ? T(-static_cast<T>(value - U(value != 0)) - T(value != 0)) : static_cast<T>(value);
  } else {
    out = value;
  }
  return {p, errc::ok};
}
// Leading zeroes have been consumed. For power-of-two bases the digit count
// bounds the value, so overflow can be checked once after scanning the run.
template <int Shift, class T, class U>
inline from_chars_result parse_bit_integer(const char* first, const char* digits, const char* p,
                                           const char* last, U limit, bool neg, T& out) noexcept {
  const char* significant = p;
  constexpr unsigned radix = 1u << Shift;
  constexpr u64 low = 0x0101010101010101ULL * (radix - 1);
  using Acc = std::conditional_t<(sizeof(U) > sizeof(u64)), U, u64>;
  Acc value = 0;
  if constexpr (Shift == 4 && sizeof(U) >= 8) {
    // Two bounded overlapping loads cover every length from eight to sixteen.
    const auto n = last - p;
    if (n >= 8 && n <= 16) {
      const u64 head = load_u64_unaligned(p);
      const u64 tail = load_u64_unaligned(last - 8);
      if ((hex_errors(head) | hex_errors(tail)) == 0) {
        value = (u64(parse_8_hex(head)) << (4 * (n - 8))) | parse_8_hex(tail);
        if (value > limit) return {last, errc::result_out_of_range};
        return store_integer(last, U(value), neg, out);
      }
    }
  }
  while (last - p >= 8) {
    const u64 word = load_u64_unaligned(p);
    u32 block;
    if constexpr (Shift == 4) {
      if (!all_8_hex(word)) break;
      block = parse_8_hex(word);
    } else {
      if ((word & ~low) != 0x3030303030303030ULL) break;
      u64 packed = word & low;
      if constexpr (Shift == 1) {
        block = u32((packed * 0x8040201008040201ULL) >> 56);
      } else {
        packed = ((packed << 3) | (packed >> 8)) & 0x003f003f003f003fULL;
        packed = ((packed << 6) | (packed >> 16)) & 0x00000fff00000fffULL;
        block = u32((packed << 12) | (packed >> 32));
      }
    }
    value = (value << (8 * Shift)) | block;
    p += 8;
  }
  while (p != last) {
    const unsigned d = Shift == 4 ? hex_digit(*p) : digit(*p);
    if (d >= radix) break;
    value = (value << Shift) | d;
    ++p;
  }
  if (p == digits) return {first, errc::invalid_argument};
  constexpr int width = std::numeric_limits<U>::digits;
  constexpr int max_digits = (width + Shift - 1) / Shift;
  if (p - significant > max_digits || value > limit) return {p, errc::result_out_of_range};
  if constexpr (width % Shift != 0) {
    if (p - significant == max_digits && digit(*significant) >= (1u << (width % Shift)))
      return {p, errc::result_out_of_range};
  }
  return store_integer(p, U(value), neg, out);
}
template <class T, bool Decimal>
inline from_chars_result parse_integer(const char* first, const char* last, T& out, int base) noexcept {
  using U = std::make_unsigned_t<T>;
  const char* p = first;
  bool neg = false;
  if constexpr (std::is_signed<T>::value) {
    neg = *p == '-';
    p += neg || *p == '+';
    if (p == last) return {first, errc::invalid_argument};
  }
  const char* digits = p;
  const U radix = U(Decimal ? 10 : base);
  const U limit = std::is_signed<T>::value
                      ? U(U((std::numeric_limits<T>::max)()) + U(neg))
                      : (std::numeric_limits<U>::max)();
  if constexpr (sizeof(U) <= 4) {
    const auto n = last - p;
    if (n <= 7) {
      auto decode = [](char c) {
        return Decimal ? digit(c) : unsigned(integer_digits.values[static_cast<unsigned char>(c)]);
      };
      const char* q = p;
      u64 magnitude = 0;
      bool valid = true;
      if (n <= 2) {
        const unsigned a = decode(*q++);
        if (a >= radix) return {first, errc::invalid_argument};
        magnitude = a;
        if (q != last) {
          const unsigned b = decode(*q);
          if (b >= radix) return store_integer(q, U(a), neg, out);
          magnitude = a * unsigned(radix) + b;
        }
      } else {
        // The final pair can be decoded independently of the leading digits.
        const unsigned a = decode(last[-2]), b = decode(last[-1]);
        valid = (a < radix) & (b < radix);
        while (q != last - 2) {
          const unsigned d = decode(*q++);
          valid &= d < radix;
          magnitude = magnitude * radix + d;
        }
        magnitude = magnitude * (unsigned(radix) * unsigned(radix)) + a * radix + b;
      }
      if (valid) {
        if (magnitude > limit) return {last, errc::result_out_of_range};
        return store_integer(last, U(magnitude), neg, out);
      }
    }
  }
  if constexpr (!Decimal && (sizeof(U) == 4 || sizeof(U) == 8)) {
    if (base == 16 && last - p == int(sizeof(U) * 2)) {
      const u64 head = load_u64_unaligned(p);
      u64 errors = hex_errors(head);
      U magnitude = U(parse_8_hex(head));
      if constexpr (sizeof(U) == 8) {
        const u64 tail = load_u64_unaligned(p + 8);
        errors |= hex_errors(tail);
        magnitude = (magnitude << 32) | parse_8_hex(tail);
      }
      if (!errors) {
        if (magnitude > limit) return {last, errc::result_out_of_range};
        return store_integer(last, magnitude, neg, out);
      }
    }
  }
  using Acc = std::conditional_t<(sizeof(U) <= 4), u64, U>;
  Acc value = 0;
  constexpr int safe_digits = std::numeric_limits<T>::digits / (Decimal ? 4 : 6);
  if (sizeof(U) >= 4 && last - p < 8 && (last - p <= safe_digits || base <= 16)) {
    do {
      const unsigned d = Decimal ? digit(*p) : integer_digits.values[static_cast<unsigned char>(*p)];
      if (d >= static_cast<unsigned>(radix)) break;
      value = U(value * radix + U(d));
    } while (++p != last);
    if (p == digits) return {first, errc::invalid_argument};
    return store_integer(p, value, neg, out);
  }
  if (*p == '0') p = skip_zeroes(p, last);
  // Eight decimal digits fit every 32-bit destination; sixteen fit every
  // 64-bit destination. Only subsequent digits need per-digit range checks.
  if constexpr (Decimal && sizeof(U) >= 4) {
    if constexpr (sizeof(U) >= 8) {
      const auto n = last - p;
      if (n >= 16 && n <= 20) {
        const char* suffix = last - 16;
        const u64 high = load_u64_unaligned(suffix);
        const u64 low = load_u64_unaligned(suffix + 8);
        if (all_8_digits(high) && all_8_digits(low)) {
          while (p != suffix && is_digit(*p)) value = value * 10 + digit(*p++);
          if (p == suffix) {
            const Acc prefix = value * 100000000 + parse_8_digits(high);
            const u32 suffix_value = parse_8_digits(low);
            if (n == 20 && (prefix > limit / 100000000 ||
                            (prefix == limit / 100000000 && suffix_value > limit % 100000000)))
              return {last, errc::result_out_of_range};
            value = prefix * 100000000 + suffix_value;
            if (value > limit) return {last, errc::result_out_of_range};
            return store_integer(last, value, neg, out);
          }
          if (p == digits) return {first, errc::invalid_argument};
          return store_integer(p, value, neg, out);
        }
      }
    }
    if (last - p >= 8) {
      const u64 word = load_u64_unaligned(p);
      if (all_8_digits(word)) {
        value = U(parse_8_digits(word));
        p += 8;
        if constexpr (sizeof(U) >= 8) {
          if (last - p >= 8) {
            const u64 next = load_u64_unaligned(p);
            if (all_8_digits(next)) {
              value = U(value * U(100000000) + U(parse_8_digits(next)));
              p += 8;
            }
          }
        }
      }
    }
  } else if constexpr (!Decimal) {
    if constexpr (sizeof(U) >= 4) {
      if (base == 16) return parse_bit_integer<4>(first, digits, p, last, limit, neg, out);
      if (base == 8) return parse_bit_integer<3>(first, digits, p, last, limit, neg, out);
    }
    if (base == 2 && last - p >= 8) return parse_bit_integer<1>(first, digits, p, last, limit, neg, out);
    // Four base-36 digits fit in 32 bits, eight fit in 64 bits. Independent
    // pairs keep the runtime radix off the per-digit dependency chain.
    constexpr int groups = sizeof(U) >= 8 ? 2 : 1;
    if (last - p >= 4 * groups) {
      const Acc square = Acc(radix) * radix;
      for (int group = 0; group < groups; ++group) {
        const unsigned a = integer_digits.values[static_cast<unsigned char>(p[0])];
        const unsigned b = integer_digits.values[static_cast<unsigned char>(p[1])];
        const unsigned c = integer_digits.values[static_cast<unsigned char>(p[2])];
        const unsigned d = integer_digits.values[static_cast<unsigned char>(p[3])];
        if (a >= radix || b >= radix || c >= radix || d >= radix) break;
        value = (value * square + a * radix + b) * square + c * radix + d;
        p += 4;
      }
    }
  }
  const U cutoff = sizeof(U) > 4 ? U(limit / radix) : 0;
  const unsigned cutlim = sizeof(U) > 4 ? static_cast<unsigned>(limit % radix) : 0;
  while (p != last) {
    const unsigned d = Decimal ? digit(*p) : integer_digits.values[static_cast<unsigned char>(*p)];
    if (d >= static_cast<unsigned>(radix)) break;
    bool overflow;
    if constexpr (sizeof(U) <= 4) {
      // The wider accumulator can hold limit * radix + d before the check.
      value = value * radix + d;
      overflow = value > limit;
    } else {
      overflow = value > cutoff || (value == cutoff && d > cutlim);
      value = value * radix + U(d);
    }
    if (overflow) {
      if constexpr (Decimal) {
        p = skip_decimal_digits(p + 1, last);
      } else {
        do {
          ++p;
          if (p == last) break;
          if (integer_digits.values[static_cast<unsigned char>(*p)] >= static_cast<unsigned>(radix)) break;
        } while (true);
      }
      return {p, errc::result_out_of_range};
    }
    ++p;
  }
  if constexpr (!Decimal && sizeof(U) <= 2) {
    if (value > limit) return {p, errc::result_out_of_range};
  }
  if (p == digits) return {first, errc::invalid_argument};
  return store_integer(p, value, neg, out);
}
} // namespace detail

inline from_chars_result from_chars(const char* first, const char* last, double& value,
                                    chars_format fmt = chars_format::general) noexcept {
  const auto r = detail::dispatch_fp(first, last, value, static_cast<unsigned>(fmt));
  return {r.ptr, static_cast<errc>(r.ec)};
}
inline from_chars_result from_chars(const char* first, const char* last, float& value,
                                    chars_format fmt = chars_format::general) noexcept {
  const auto r = detail::dispatch_fp(first, last, value, static_cast<unsigned>(fmt));
  return {r.ptr, static_cast<errc>(r.ec)};
}
template <class T, detail::enable_integer<T> = 0>
inline from_chars_result from_chars(const char* first, const char* last, T& value, int base = 10) noexcept {
  if (first == last || base < 2 || base > 36) return {first, errc::invalid_argument};
  return base == 10 ? detail::parse_integer<T, true>(first, last, value, 10)
                    : detail::parse_integer<T, false>(first, last, value, base);
}
template <class T, std::enable_if_t<std::is_same<T, float>::value || std::is_same<T, double>::value, int> = 0>
inline from_chars_result from_chars_ws(const char* first, const char* last, T& value,
                                       chars_format fmt = chars_format::general) noexcept {
  return from_chars(detail::skip_leading_ascii_spaces(first, last), last, value, fmt);
}
template <class T, detail::enable_integer<T> = 0>
inline from_chars_result from_chars_ws(const char* first, const char* last, T& value, int base = 10) noexcept {
  return from_chars(detail::skip_leading_ascii_spaces(first, last), last, value, base);
}
inline bool parse_digit(char c, unsigned& out) noexcept {
  const unsigned d = unsigned(static_cast<unsigned char>(c)) - '0';
  if (d > 9) return false;
  out = d;
  return true;
}
} // namespace chfloat
