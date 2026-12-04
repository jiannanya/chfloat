#pragma once

#include <chfloat/detail/pow5_table.h>
#include <cstdint>
#include <cstring>
#include <limits>
#include <type_traits>
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_ARM64)) && !defined(CHFLOAT_FORCE_PORTABLE)
#include <intrin.h>
#endif

namespace chfloat { namespace detail {
#if defined(_MSC_VER)
#define CHFLOAT_FORCEINLINE __forceinline
#elif defined(__GNUC__) || defined(__clang__)
#define CHFLOAT_FORCEINLINE inline __attribute__((always_inline))
#else
#define CHFLOAT_FORCEINLINE inline
#endif
#if defined(_MSC_VER)
#define CHFLOAT_NOINLINE __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
#define CHFLOAT_NOINLINE __attribute__((noinline))
#else
#define CHFLOAT_NOINLINE
#endif
using u64 = std::uint64_t;
using u32 = std::uint32_t;
using i64 = std::int64_t;
struct fp_chars_result { const char* ptr; int ec; };
struct u128 { u64 hi, lo; };

inline int lz64(u64 x) noexcept {
#if defined(_MSC_VER) && defined(_M_X64) && !defined(CHFLOAT_FORCE_PORTABLE)
  unsigned long index;
  if (!_BitScanReverse64(&index, x)) return 64;
  return 63 - static_cast<int>(index);
#elif defined(_MSC_VER) && defined(_M_ARM64) && !defined(CHFLOAT_FORCE_PORTABLE)
  if (!x) return 64;
  return static_cast<int>(_CountLeadingZeros64(x));
#elif (defined(__GNUC__) || defined(__clang__)) && !defined(CHFLOAT_FORCE_PORTABLE)
  return x ? __builtin_clzll(x) : 64;
#else
  if (!x) return 64;
  int n = 0;
  if (!(x >> 32)) { n += 32; x <<= 32; }
  if (!(x >> 48)) { n += 16; x <<= 16; }
  if (!(x >> 56)) { n += 8; x <<= 8; }
  if (!(x >> 60)) { n += 4; x <<= 4; }
  if (!(x >> 62)) { n += 2; x <<= 2; }
  n += int(!(x >> 63));
  return n;
#endif
}
inline u128 mul_64x64_to_128(u64 a, u64 b) noexcept {
#if defined(_MSC_VER) && defined(_M_X64) && !defined(CHFLOAT_FORCE_PORTABLE)
  u64 hi;
  const auto lo = _umul128(a, b, &hi);
  return {hi, lo};
#elif defined(__SIZEOF_INT128__) && !defined(CHFLOAT_FORCE_PORTABLE)
  const __uint128_t p = static_cast<__uint128_t>(a) * b;
  return {static_cast<u64>(p >> 64), static_cast<u64>(p)};
#else
  const u64 p0 = u64(u32(a)) * u32(b), p1 = u64(u32(a)) * (b >> 32);
  const u64 p2 = (a >> 32) * u32(b), p3 = (a >> 32) * (b >> 32);
  const u64 mid = (p0 >> 32) + u32(p1) + u32(p2);
  return {p3 + (p1 >> 32) + (p2 >> 32) + (mid >> 32), (mid << 32) | u32(p0)};
#endif
}
inline u64 load_u64_unaligned(const char* p) noexcept {
#if defined(CHFLOAT_FORCE_PORTABLE)
  u64 v = 0;
  for (int i = 0; i < 8; ++i) v |= u64(static_cast<unsigned char>(p[i])) << (i * 8);
  return v;
#else
  u64 v;
  std::memcpy(&v, p, sizeof(v));
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
  v = __builtin_bswap64(v);
#endif
  return v;
#endif
}
inline u64 digit_errors(u64 v) noexcept {
  return ((v + 0x4646464646464646ULL) | (v - 0x3030303030303030ULL)) & 0x8080808080808080ULL;
}
inline bool all_8_digits(u64 v) noexcept { return digit_errors(v) == 0; }
inline int decimal_prefix_length(u64 errors) noexcept {
  // Lower valid lanes cannot carry or borrow into the first invalid byte.
  return (63 - lz64(errors & (0 - errors))) / 8;
}
inline u32 parse_8_digits(u64 v) noexcept {
  v -= 0x3030303030303030ULL;
  v = (v * 10 + (v >> 8)) & 0x00ff00ff00ff00ffULL;
  // Sum the even and odd digit pairs with two independent products.
  constexpr u64 pairs = 0x000000ff000000ffULL;
  const u64 even = (v & pairs) * ((u64(1000000) << 32) + 100);
  const u64 odd = ((v >> 16) & pairs) * ((u64(10000) << 32) + 1);
  return u32((even + odd) >> 32);
}
inline constexpr u64 byte_ones = 0x0101010101010101ULL;
inline constexpr u64 byte_highs = 0x8080808080808080ULL;
// On ASCII input the additions do not carry between lanes. Only the high
// bit of each result byte is meaningful.
inline u64 ascii_range_lanes(u64 word, unsigned low, unsigned high) noexcept {
  return (word + byte_ones * (128 - low)) & ~(word + byte_ones * (127 - high));
}
inline bool is_space_ascii(unsigned char c) noexcept {
  return c == ' ' || (c >= '\t' && c <= '\r');
}
CHFLOAT_NOINLINE inline const char* skip_space_run(const char* first, const char* last) noexcept {
  while (last - first >= 8) {
    const u64 word = load_u64_unaligned(first);
    if (word & byte_highs) break;
    const u64 valid = ascii_range_lanes(word, ' ', ' ') | ascii_range_lanes(word, '\t', '\r');
    if ((valid & byte_highs) != byte_highs) break;
    first += 8;
  }
  while (first != last && is_space_ascii(static_cast<unsigned char>(*first))) ++first;
  return first;
}
inline const char* skip_leading_ascii_spaces(const char* first, const char* last) noexcept {
  if (first == last || static_cast<unsigned char>(*first) > ' ') return first;
  if (is_space_ascii(static_cast<unsigned char>(*first))) {
    ++first;
    if (first != last && is_space_ascii(static_cast<unsigned char>(*first))) return skip_space_run(first, last);
  }
  return first;
}
inline u64 hex_errors(u64 word) noexcept {
  const u64 upper = word & 0xdfdfdfdfdfdfdfdfULL;
  const u64 valid = ascii_range_lanes(word, '0', '9') | ascii_range_lanes(upper, 'A', 'F');
  return (word | ~valid) & byte_highs;
}
inline bool all_8_hex(u64 word) noexcept { return hex_errors(word) == 0; }
inline u32 parse_8_hex(u64 v) noexcept {
  u64 t = v | 0x2020202020202020ULL; // letters become 'a'-'f', digits unchanged
  t = (t & 0x0f0f0f0f0f0f0f0fULL) + 9 * ((t >> 6) & 0x0101010101010101ULL);
  t = (t * 16 + (t >> 8)) & 0x00ff00ff00ff00ffULL;
  t = (t * 256 + (t >> 16)) & 0x0000ffff0000ffffULL;
  return u32(t * 65536 + (t >> 32));
}
inline unsigned digit(char c) noexcept { return unsigned(static_cast<unsigned char>(c)) - '0'; }
inline bool is_digit(char c) noexcept { return digit(c) < 10; }
CHFLOAT_NOINLINE inline const char* skip_zeroes(const char* p, const char* last) noexcept {
  constexpr u64 zeroes = 0x3030303030303030ULL;
  while (last - p >= 32) {
    const u64 changed = (load_u64_unaligned(p) ^ zeroes) | (load_u64_unaligned(p + 8) ^ zeroes) |
                        (load_u64_unaligned(p + 16) ^ zeroes) | (load_u64_unaligned(p + 24) ^ zeroes);
    if (changed) break;
    p += 32;
  }
  while (last - p >= 8 && load_u64_unaligned(p) == 0x3030303030303030ULL) p += 8;
  while (p != last && *p == '0') ++p;
  return p;
}
inline unsigned max_digit_32(const char* p) noexcept {
  unsigned char maximum = 0;
  for (int i = 0; i < 32; ++i) {
    const auto v = static_cast<unsigned char>(p[i] - '0');
    if (v > maximum) maximum = v;
  }
  return maximum;
}
inline const char* skip_decimal_digits(const char* p, const char* last) noexcept {
  while (last - p >= 32) {
    const unsigned maximum = max_digit_32(p);
    if (maximum > 9) break;
    p += 32;
  }
  while (last - p >= 8) {
    const u64 errors = digit_errors(load_u64_unaligned(p));
    if (errors) return p + decimal_prefix_length(errors);
    p += 8;
  }
  while (p != last && is_digit(*p)) ++p;
  return p;
}
// Append up to nineteen significant decimal digits, eight at a time while the
// significand still has room for a full block. `digits` counts the significant
// digits accumulated so far and is updated in place, so the fixed-width block
// and the per-digit tail share one budget and the significand cannot wrap.
inline u64 append_decimal_digits(u64 mant, const char*& p, const char* last, int& digits) noexcept {
  while (digits <= 11 && last - p >= 8) {
    const u64 word = load_u64_unaligned(p);
    if (!all_8_digits(word)) break;
    mant = mant * 100000000 + parse_8_digits(word);
    digits += 8;
    p += 8;
  }
  while (digits < 19 && p != last && is_digit(*p)) {
    mant = mant * 10 + digit(*p++);
    ++digits;
  }
  return mant;
}
// Consume decimal digits that no longer fit the significand, recording whether
// any of them was nonzero. Every eight-digit block is tested with one load, and
// the sticky bit is folded into a register instead of a field of `decimal`.
CHFLOAT_NOINLINE inline const char* drop_decimal_digits(const char* p, const char* last, u64& sticky) noexcept {
  while (last - p >= 32) {
    const unsigned maximum = max_digit_32(p);
    if (maximum > 9) break;
    sticky |= maximum;
    p += 32;
  }
  while (last - p >= 8) {
    const u64 word = load_u64_unaligned(p);
    if (!all_8_digits(word)) break;
    sticky |= word ^ 0x3030303030303030ULL;
    p += 8;
  }
  while (p != last && is_digit(*p)) sticky |= u64(static_cast<unsigned char>(*p++)) ^ u64('0');
  return p;
}
inline i64 saturated_add(i64 a, i64 b) noexcept {
  constexpr i64 hi = (std::numeric_limits<i64>::max)(), lo = (std::numeric_limits<i64>::min)();
#if (defined(__GNUC__) || defined(__clang__)) && !defined(CHFLOAT_FORCE_PORTABLE)
  i64 result;
  return __builtin_add_overflow(a, b, &result) ? (b < 0 ? lo : hi) : result;
#else
  if (b > 0 && a > hi - b) return hi;
  if (b < 0 && a < lo - b) return lo;
  return a + b;
#endif
}
CHFLOAT_NOINLINE inline const char* read_long_exponent(const char* p, const char* last,
                                                     i64 value, bool neg, i64& exponent) noexcept {
  constexpr i64 cap = (std::numeric_limits<i64>::max)();
  if (value == 0) p = skip_zeroes(p, last);
  const char* end = skip_decimal_digits(p, last);
  if (end - p > 19) {
    value = cap;
  } else {
    while (p != end) {
      const unsigned d = digit(*p++);
      if (value > cap / 10 || (value == cap / 10 && d > unsigned(cap % 10))) {
        value = cap;
        break;
      }
      value = value * 10 + d;
    }
  }
  exponent = saturated_add(exponent, neg ? -value : value);
  return end;
}
inline const char* read_exponent(const char* first, const char* last, i64& exponent) noexcept {
  if (first == last) return nullptr;
  const bool neg = *first == '-';
  const char* p = first + (neg || *first == '+');
  if (p == last || !is_digit(*p)) return nullptr;
  int magnitude = int(digit(*p++));
  if (p != last && is_digit(*p)) {
    magnitude = magnitude * 10 + int(digit(*p++));
    if (p != last && is_digit(*p)) {
      magnitude = magnitude * 10 + int(digit(*p++));
      if (p != last && is_digit(*p)) return read_long_exponent(p, last, magnitude, neg, exponent);
    }
  }
  exponent = saturated_add(exponent, neg ? -magnitude : magnitude);
  return p;
}

struct decimal {
  u64 mant = 0;
  i64 exp10 = 0;
  const char* ptr;
  int digits = 0;
  bool truncated = false;
  bool valid = false;
};
CHFLOAT_FORCEINLINE void finish_decimal(decimal& d, const char* last, unsigned fmt) noexcept {
  const char* p = d.ptr;
  bool has_exponent = false;
  if (d.valid && fmt != 2 && p != last && (*p == 'e' || *p == 'E')) {
    if (const char* end = read_exponent(p + 1, last, d.exp10)) {
      p = end;
      has_exponent = true;
    }
  }
  if (fmt == 1 && !has_exponent) d.valid = false;
  d.ptr = p;
}
// The caller checked all sixteen bytes for digits or periods. Among those
// characters only the period has bit 4 clear. Shift the preceding digits
// left by one byte and fill the lowest lane with ASCII zero.
inline bool decimal_head(const char* p, decimal& d, bool& fraction) noexcept {
  u64 head = load_u64_unaligned(p), tail = load_u64_unaligned(p + 8);
  const u64 first = (~head >> 4) & byte_ones, second = (~tail >> 4) & byte_ones;
  const u64 mark = first | second;
  if (mark) {
    if ((first && second) || (mark & (mark - 1))) return false;
    const u64 below = mark - 1;
    u64& word = first ? head : tail;
    word = (word & ~(below | (mark * 255))) | ((word & below) << 8);
    if (first) {
      head |= '0';
    } else {
      tail |= head >> 56;
      head = (head << 8) | '0';
    }
    fraction = true;
    d.exp10 = -(lz64(mark) / 8 + (first ? 8 : 0));
  }
  d.mant = u64(parse_8_digits(head)) * 100000000 + parse_8_digits(tail);
  d.digits = 16 - int(fraction);
  d.valid = true;
  return true;
}
CHFLOAT_NOINLINE inline decimal scan_long_decimal(const char* integer, const char* p, const char* last) noexcept {
  decimal d{};
  bool fraction = false;
  if (is_digit(*p) && decimal_head(p, d, fraction)) p += 16;
  u64 sticky = 0;
  if (!fraction) {
    d.mant = append_decimal_digits(d.mant, p, last, d.digits);
    const char* dropped = p;
    if (d.digits == 19) p = drop_decimal_digits(p, last, sticky);
    d.exp10 = p - dropped;
    d.valid = p != integer;
    fraction = p != last && *p == '.';
    if (fraction) ++p;
  }
  if (fraction) {
    const char* start = p;
    if (!d.mant && p != last && *p == '0') p = skip_zeroes(p, last);
    d.mant = append_decimal_digits(d.mant, p, last, d.digits);
    d.exp10 -= p - start;
    if (d.digits == 19) p = drop_decimal_digits(p, last, sticky);
    d.valid |= p != start;
  }
  d.truncated = sticky != 0;
  d.ptr = p;
  return d;
}

CHFLOAT_FORCEINLINE decimal scan_decimal(const char* p, const char* last) noexcept {
  const char* start = p;
  if (last - p > 19 && *p == '0') p = skip_zeroes(p, last);
  if (last - p > 19) {
    // A delimiter in the first block bounds the significand even when the
    // caller supplies the entire remaining document. Exponents are read later.
    bool short_prefix = false;
    for (int i = 0; i < 16; ++i) short_prefix |= !is_digit(p[i]) && p[i] != '.';
    if (!short_prefix) return scan_long_decimal(start, p, last);
  }
  // Even counting leading zeroes, nineteen decimal digits fit in uint64_t.
  u64 mant = 0;
  if (last - p >= 8) {
    u32 word = u32(load_u64_unaligned(p));
    if ((((word + 0x46464646u) | (word - 0x30303030u)) & 0x80808080u) == 0) {
      word -= 0x30303030u;
      word = (word * 10 + (word >> 8)) & 0x00ff00ffu;
      mant = (word & 255) * 100 + (word >> 16);
      p += 4;
    }
  }
  while (p != last && is_digit(*p)) mant = mant * 10 + digit(*p++);
  bool valid = p != start;
  i64 exponent = 0;
  if (p != last && *p == '.') {
    const char* fraction = ++p;
    while (p != last && is_digit(*p)) mant = mant * 10 + digit(*p++);
    exponent = fraction - p;
    valid |= p != fraction;
  }
  return {mant, exponent, p, 0, false, valid};
}

template <class T> struct binary_traits {
  static_assert(std::numeric_limits<T>::is_iec559 && std::numeric_limits<T>::radix == 2,
                "chfloat requires IEEE-754 binary32/binary64");
  static_assert((sizeof(T) == 4 && std::numeric_limits<T>::digits == 24) ||
                (sizeof(T) == 8 && std::numeric_limits<T>::digits == 53),
                "chfloat supports only binary32 and binary64 storage");
  using uint = std::conditional_t<std::is_same<T, double>::value, u64, u32>;
  static constexpr int precision = std::numeric_limits<T>::digits;
  static constexpr int fraction = precision - 1;
  static constexpr int bias = std::numeric_limits<T>::max_exponent - 1;
  static constexpr u64 hidden = u64(1) << fraction;
  static constexpr u64 infinity = u64(2 * bias + 1) << fraction;
  static constexpr u64 sign = u64(1) << (sizeof(T) * 8 - 1);
  static constexpr int min_q = std::is_same<T, double>::value ? -342 : -64;
  static constexpr int max_q = std::is_same<T, double>::value ? 308 : 38;
};
template <class T> inline T from_bits(u64 bits) noexcept {
  const typename binary_traits<T>::uint u = static_cast<typename binary_traits<T>::uint>(bits);
  T value;
  std::memcpy(&value, &u, sizeof(value));
  return value;
}
struct binary { u64 bits; bool uncertain; bool tail_ambiguous = false; };
template <class T>
CHFLOAT_NOINLINE inline binary compute_binary(int q, u64 w, bool truncated = false) noexcept {
  using B = binary_traits<T>;
  const int z = lz64(w);
  if (q == 0) {
    const int top = 63 - z;
    const int shift = top - B::fraction;
    u64 m = shift <= 0 ? w << -shift : w >> shift;
    if (shift > 0) {
      const u64 remainder = w & ((u64(1) << shift) - 1);
      const u64 halfway = u64(1) << (shift - 1);
      m += remainder > halfway || (remainder == halfway && (truncated || (m & 1)));
    }
    return {(u64(top + B::bias) << B::fraction) + m - B::hidden, false};
  }
  const u64 normalized = w << z;
  const auto& c = pow5_table[q - pow5_smallest_q];
  auto p = mul_64x64_to_128(normalized, c.hi);
  constexpr u64 mask = ~u64(0) >> (B::fraction + 3);
  bool uncertain = false;
  if ((p.hi & mask) == mask) {
#if defined(CHFLOAT_COMPACT)
    uncertain = true;
#else
    const auto tail = mul_64x64_to_128(normalized, c.lo);
    const u64 low = p.lo + tail.hi;
    p.hi += low < p.lo;
    p.lo = low;
    uncertain = low == ~u64(0);
#endif
  }
  const int upper = int(p.hi >> 63);
  const int shift = upper + 64 - B::fraction - 3;
  u64 m = p.hi >> shift;
  // Bias the bounded product into the unsigned range before shifting. The
  // bias is an exact multiple of 65536, so this is floor division for both
  // signs without a signed right shift or a sign-dependent branch.
  static_assert(217706LL * pow5_smallest_q >= -(1LL << 27) &&
                217706LL * pow5_largest_q < (1LL << 27), "cached exponent exceeds floor-division bounds");
  const int product = 217706 * q;
  const int e = int(u32(product + (1 << 27)) >> 16) - 2048 + 63 + upper - z + B::bias;
  // A discarded decimal tail is strictly between 0 and 1 mantissa unit.
  // In this normalized product it can advance the high word by at most 2^z;
  // one extra unit covers the cached-product approximation. A 19-digit
  // prefix has z <= 4, much smaller than a binary32/64 rounding interval.
  const u64 tail_margin = truncated ? (u64(1) << z) + 1 : 0;
  if (e <= 0) {
    const int total_shift = shift - e + 2;
    if (total_shift > 64) return {0, false, total_shift == 65 && truncated && ~p.hi < tail_margin};
    const u64 remainder = total_shift == 64 ? p.hi : p.hi & ((u64(1) << total_shift) - 1);
    const u64 halfway = u64(1) << (total_shift - 1);
    m = total_shift == 64 ? 0 : p.hi >> total_shift;
    m += remainder >= halfway;
    // Only a product close to a midpoint needs the full decimal comparison.
    return {m, uncertain || remainder == halfway,
        (truncated && remainder < halfway && halfway - remainder <= tail_margin)};
  }
  // A prefix already at or above 2^max_exponent cannot return to the finite
  // range when its positive decimal tail is restored.
  if (e >= 2 * B::bias + 1) return {B::infinity, false};
  bool tail_ambiguous = false;
  if (truncated) {
    const u64 remainder = p.hi & ((u64(1) << (shift + 1)) - 1);
    const u64 halfway = u64(1) << shift;
    tail_ambiguous = remainder <= halfway && halfway - remainder <= tail_margin;
  }
  constexpr int min_tie = B::fraction == 52 ? -4 : -17;
  constexpr int max_tie = B::fraction == 52 ? 23 : 10;
  if (p.lo <= 1 && (m & 3) == 1 && q >= min_tie && q <= max_tie && (m << shift) == p.hi) m &= ~u64(1);
  m = (m + 1) >> 1;
  // The hidden bit supplies one exponent unit; a rounding carry supplies two.
  return {(u64(e - 1) << B::fraction) + m, uncertain, tail_ambiguous};
}

// Read a group of significand digits, crossing a decimal point or padding
// with zeroes at the exponent/end. Both exact midpoint comparisons use this.
CHFLOAT_NOINLINE inline u32 midpoint_digits(const char*& p, const char* end, int count) noexcept {
  u32 input = 0;
  while (count) {
    if (p != end && *p == '.') ++p;
    if (count >= 8 && end - p >= 8) {
      const u64 word = load_u64_unaligned(p);
      if (all_8_digits(word)) {
        input = input * 100000000 + parse_8_digits(word);
        p += 8;
        count -= 8;
        continue;
      }
    }
    input = input * 10 + (p != end && is_digit(*p) ? digit(*p++) : 0);
    --count;
  }
  return input;
}
inline const char* skip_significand_zeroes(const char* p, const char* end) noexcept {
  p = skip_zeroes(p, end);
  return p != end && *p == '.' ? skip_zeroes(p + 1, end) : p;
}
// Compare the entire decimal input with the exact midpoint above `lower`.
// Binary64 midpoints fit 768 decimal digits; binary32 fits 113. Scratch storage
// is 86 base-1e9 limbs (344 bytes) or 13 limbs (52 bytes), independent of input.
CHFLOAT_NOINLINE inline int compare_decimal_midpoint(const decimal& d, const char* first,
    const char* end, u64 coefficient, int power, u32* limbs) noexcept {
  if (d.truncated && d.exp10 <= 0 && d.exp10 >= -27) {
    const int k = -int(d.exp10);
    const int shift = 63 - ((217706 * k) >> 16) - power;
    if (shift > 0 && shift < 64) {
      // The cached high word is exactly 5^k shifted left for k <= 27.
      // Scaling the midpoint by 10^k aligns its integer part with d.mant.
      const auto product = mul_64x64_to_128(coefficient, pow5_table[k - pow5_smallest_q].hi);
      if ((product.hi >> shift) != 0) return -1;
      const u64 whole = (product.hi << (64 - shift)) | (product.lo >> shift);
      if (whole != d.mant) return d.mant < whole ? -1 : 1;
      const u64 mask = (u64(1) << shift) - 1;
      u64 remainder = product.lo & mask;
      if (!remainder) return 1;
      const char* p = skip_significand_zeroes(first, end);
      // Truncation guarantees nineteen digits, optionally crossing one point.
      const char* after = p + 19;
      p = after + (skip_decimal_digits(p, after) != after);
      while (remainder) {
        const auto next = mul_64x64_to_128(remainder, 100000000);
        const u64 expected = (next.hi << (64 - shift)) | (next.lo >> shift);
        remainder = next.lo & mask;
        const u32 input = midpoint_digits(p, end, 8);
        if (input != expected) return input < expected ? -1 : 1;
      }
      p = skip_significand_zeroes(p, end);
      return p != end && is_digit(*p) ? 1 : 0;
    }
  }
  const int scale = power < 0 ? power : 0;
  int used = 0;
  for (u64 n = coefficient; n; n /= 1000000000) limbs[used++] = u32(n % 1000000000);
  auto multiply = [&](u32 factor) {
    u64 carry = 0;
    for (int i = 0; i < used; ++i) {
      const u64 n = u64(limbs[i]) * factor + carry;
      limbs[i] = u32(n % 1000000000);
      carry = n / 1000000000;
    }
    if (carry) limbs[used++] = u32(carry);
  };
  if (power < 0) {
    power = -power;
    while (power >= 12) { multiply(244140625); power -= 12; }
    u32 factor = 1;
    while (power--) factor *= 5;
    if (factor != 1) multiply(factor);
  } else {
    while (power >= 29) { multiply(u32(1) << 29); power -= 29; }
    if (power) multiply(u32(1) << power);
  }
  int top_digits = 1;
  for (u32 top = limbs[used - 1]; top >= 10; top /= 10) ++top_digits;
  const i64 order = (used - 1) * 9 + top_digits + scale;
  int digits = d.digits;
  if (!digits) {
    for (u64 n = d.mant; n; n /= 10) ++digits;
  }
  const i64 input_order = d.exp10 + digits; // Called only for bounded exp10.
  if (input_order != order) return input_order < order ? -1 : 1;
  const char* p = skip_significand_zeroes(first, end);
  for (int i = used - 1; i >= 0; --i) {
    const u32 input = midpoint_digits(p, end, top_digits);
    if (input != limbs[i]) return input < limbs[i] ? -1 : 1;
    top_digits = 9;
  }
  p = skip_significand_zeroes(p, end);
  return p != end && is_digit(*p) ? 1 : 0;
}
template <class T> inline int compare_midpoint(const decimal& d, const char* first, const char* end, u64 lower) noexcept {
  using B = binary_traits<T>;
  const int field = int(lower >> B::fraction);
  const u64 significand = (lower & (B::hidden - 1)) | (field ? B::hidden : 0);
  const u64 coefficient = 2 * significand + 1;
  int power = (field ? field : 1) - B::bias - B::fraction - 1;
  u32 limbs[B::precision == 24 ? 13 : 86];
  return compare_decimal_midpoint(d, first, end, coefficient, power, limbs);
}

// Keep the bounded scratch buffer out of the common path's stack frame.
template <class T> CHFLOAT_NOINLINE inline u64 correct_rounding(const decimal& d, const char* first, u64 bits,
                                                              bool check_lower) noexcept {
  using B = binary_traits<T>;
  const char* end = d.ptr;
  if (check_lower && bits != 0) {
    const int below = compare_midpoint<T>(d, first, end, bits - 1);
    if (below < 0) return bits - 1;
    if (below == 0) return bits - (bits & 1);
  }
  if (bits != B::infinity) {
    const int above = compare_midpoint<T>(d, first, end, bits);
    if (above > 0 || (above == 0 && (bits & 1))) return bits + 1;
  }
  return bits;
}
template <class T> CHFLOAT_NOINLINE inline bool tail_changes_rounding(int q, u64 w, u64 bits) noexcept {
  // q == 0 is handled exactly using the decimal sticky bit in the caller.
  const auto upper = compute_binary<T>(q, w + 1);
  return upper.uncertain || upper.bits != bits;
}

struct digit_lookup {
  unsigned char values[256]{};
  constexpr digit_lookup() noexcept {
    for (unsigned c = 0; c < 256; ++c) {
      const unsigned d = c - '0', a = (c | 0x20u) - 'a';
      values[c] = static_cast<unsigned char>(d < 10 ? d : a < 26 ? a + 10 : 255);
    }
  }
};
inline constexpr digit_lookup integer_digits{};
inline unsigned hex_digit(char c) noexcept {
  return integer_digits.values[static_cast<unsigned char>(c)];
}
// Keep sixteen significant nibbles and collect a sticky bit from the rest.
// A block may start with zero only after a nonzero nibble was accumulated.
inline const char* scan_hex_digits(const char* p, const char* last, u64& mant, int& digits,
                                   i64& exponent, bool& sticky, bool fraction) noexcept {
  const char* start = p;
  if (!mant && p != last && *p == '0') p = skip_zeroes(p, last);
  while (digits <= 8 && last - p >= 8) {
    const u64 word = load_u64_unaligned(p);
    if (!all_8_hex(word)) break;
    mant = (mant << 32) | parse_8_hex(word);
    digits += 8;
    p += 8;
  }
  while (digits < 16 && p != last) {
    const unsigned d = hex_digit(*p);
    if (d >= 16) break;
    mant = (mant << 4) | d;
    ++digits;
    ++p;
  }
  const char* kept = p;
  if (digits == 16) {
    while (last - p >= 8) {
      const u64 word = load_u64_unaligned(p);
      if (!all_8_hex(word)) break;
      sticky |= word != 0x3030303030303030ULL;
      p += 8;
    }
    while (p != last && hex_digit(*p) < 16) sticky |= *p++ != '0';
  }
  // Discarded integer digits and retained fraction digits are mutually exclusive.
  const i64 places = fraction ? start - kept : p - kept;
  constexpr i64 hi = (std::numeric_limits<i64>::max)(), lo = (std::numeric_limits<i64>::min)();
  if (places) exponent = places > hi / 4 ? hi : places < lo / 4 ? lo : places * 4;
  return p;
}
template <class T> inline fp_chars_result parse_hex(const char* first, const char* p, const char* last,
                                                   bool neg, T& value) noexcept {
  using B = binary_traits<T>;
  u64 mant = 0;
  i64 exponent = 0;
  int digits = 0;
  bool sticky = false;
  const char* start = p;
  p = scan_hex_digits(p, last, mant, digits, exponent, sticky, false);
  bool any = p != start;
  if (p != last && *p == '.') {
    start = ++p;
    p = scan_hex_digits(p, last, mant, digits, exponent, sticky, true);
    any |= p != start;
  }
  if (!any) return {first, 1};
  if (p != last && (*p == 'p' || *p == 'P')) {
    if (const char* end = read_exponent(p + 1, last, exponent)) p = end;
  }
  u64 bits = 0;
  if (mant) {
    const int length = 64 - lz64(mant);
    const i64 top = saturated_add(exponent, length - 1);
    if (top > B::bias) return {p, 2};
    if (top < 1 - B::bias - B::precision) return {p, 2};
    const bool subnormal = top < 1 - B::bias;
    const int shift = subnormal ? int((1 - B::bias - B::fraction) - exponent) : length - B::precision;
    u64 rounded;
    if (shift <= 0) {
      rounded = mant << -shift;
    } else {
      rounded = shift == 64 ? 0 : mant >> shift;
      const u64 remainder = shift == 64 ? mant : mant & ((u64(1) << shift) - 1);
      const u64 half = u64(1) << (shift - 1);
      rounded += remainder > half || (remainder == half && (sticky || (rounded & 1)));
    }
    bits = subnormal ? rounded : (u64(top + B::bias) << B::fraction) + rounded - B::hidden;
    if (!bits || bits >= B::infinity) return {p, 2};
  }
  value = from_bits<T>(bits | (neg ? B::sign : 0));
  return {p, 0};
}
inline bool all_8_payload(u64 word) noexcept {
  if (word & byte_highs) return false;
  const u64 upper = word & 0xdfdfdfdfdfdfdfdfULL;
  const u64 valid = ascii_range_lanes(word, '0', '9') | ascii_range_lanes(upper, 'A', 'Z') |
                    ascii_range_lanes(word, '_', '_');
  return (valid & byte_highs) == byte_highs;
}
inline bool iequal(const char* p, const char* literal, int n) noexcept {
  for (int i = 0; i < n; ++i) if ((static_cast<unsigned char>(p[i]) | 0x20) != literal[i]) return false;
  return true;
}
template <class T> CHFLOAT_NOINLINE inline fp_chars_result parse_special(const char* first, const char* p,
    const char* last, bool neg, T& value) noexcept {
  using B = binary_traits<T>;
  if (last - p >= 3) {
    u64 special = 0;
    if ((static_cast<unsigned char>(*p) | 0x20u) == 'i') {
      if (!iequal(p + 1, "nf", 2)) return {first, 1};
      special = B::infinity;
      p += last - p >= 8 && iequal(p + 3, "inity", 5) ? 8 : 3;
    } else if (iequal(p + 1, "an", 2)) {
      special = B::infinity | (B::hidden >> 1);
      p += 3;
      if (p != last && *p == '(') {
        const char* tail = p + 1;
        if (last - tail >= 16) {
          while (last - tail >= 8 && all_8_payload(load_u64_unaligned(tail))) tail += 8;
        }
        while (tail != last && (is_digit(*tail) | (*tail == '_') |
               ((unsigned(static_cast<unsigned char>(*tail) | 0x20u) - 'a') < 26))) ++tail;
        if (tail != last && *tail == ')') p = tail + 1;
      }
    }
    if (special) {
      value = from_bits<T>(special | (neg ? B::sign : 0));
      return {p, 0};
    }
  }
  return {first, 1};
}
template <class T, unsigned Fmt> inline fp_chars_result parse_fp(const char* first, const char* last, T& value) noexcept {
  using B = binary_traits<T>;
  if (first == last) return {first, 1};
  const bool neg = *first == '-';
  const char* p = first + (neg || *first == '+');
  if (p == last) return {first, 1};
  if ((Fmt == 3 || !is_digit(*p)) && *p != '.') {
    const unsigned initial = static_cast<unsigned char>(*p) | 0x20u;
    if (initial == 'i' || initial == 'n') return parse_special(first, p, last, neg, value);
    if constexpr (Fmt != 3) return {first, 1};
  }
  if constexpr (Fmt == 3) {
    return parse_hex(first, p, last, neg, value);
  } else {
    decimal d = scan_decimal(p, last);
    finish_decimal(d, last, Fmt);
    if (!d.valid) return {first, 1};
    if (d.mant <= (u64(1) << B::precision) && u64(d.exp10) + 3 <= 3) {
      u64 bits = 0;
      if (d.mant) {
        // A non-dyadic w / 10^k, k <= 3, is at least 1/(2*125) ulp from
        // a midpoint. The high product has at least ten guard bits. A dyadic
        // result is exact because the significant integer fits in T.
        const int q = int(d.exp10);
        const int z = lz64(d.mant);
        const u64 hi = mul_64x64_to_128(d.mant << z, pow5_table[q - pow5_smallest_q].hi).hi;
        const int upper = int(hi >> 63);
        const int shift = upper + 64 - B::fraction - 3;
        const u64 rounded = ((hi >> shift) + 1) >> 1;
        // floor(log2(10^q)) is 0, -4, -7 or -10 in this window.
        const int exponent = 62 + B::bias - z + upper + 3 * q - int(q < 0);
        bits = (u64(exponent) << B::fraction) + rounded;
      }
      value = from_bits<T>(bits | (neg ? B::sign : 0));
      return {d.ptr, 0};
    }
    u64 bits = 0;
    if (d.mant) {
      if (d.exp10 < B::min_q || d.exp10 > B::max_q) return {d.ptr, 2};
      const auto b = compute_binary<T>(int(d.exp10), d.mant, d.truncated);
      bits = b.bits;
      if (b.uncertain || (b.tail_ambiguous && tail_changes_rounding<T>(int(d.exp10), d.mant, bits)))
        bits = correct_rounding<T>(d, p, bits, b.uncertain);
      if (bits == 0 || bits == B::infinity) return {d.ptr, 2};
    }
    value = from_bits<T>(bits | (neg ? B::sign : 0));
    return {d.ptr, 0};
  }
}
template <class T> CHFLOAT_FORCEINLINE fp_chars_result dispatch_fp(const char* first, const char* last, T& value, unsigned fmt) noexcept {
  switch (fmt) {
    case 0: return parse_fp<T, 0>(first, last, value);
    case 1: return parse_fp<T, 1>(first, last, value);
    case 2: return parse_fp<T, 2>(first, last, value);
    case 3: return parse_fp<T, 3>(first, last, value);
    default: return {first, 1};
  }
}
#undef CHFLOAT_FORCEINLINE
#undef CHFLOAT_NOINLINE
} } // namespace chfloat::detail
