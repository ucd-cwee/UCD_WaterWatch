#pragma once
#include <array>
#include <limits>
#include <sstream>
#include "Strings.h"
#include "types.h"
#include "atomic_tree.h"

#define DECL_UNIT_LITERALS

namespace GL {
    template <typename Key, typename Value, int max_length>
    class fixed_map {
    private:
        alignas(64) Key keys[max_length]{};
        Value values[max_length]{};
        int current_length{ 0 };
        Value(*make_value)(Key const&);

        static_assert(std::is_trivial_v<Key> && std::is_standard_layout_v<Key>, "Key type must be POD");
        static_assert(std::is_trivial_v<Value> && std::is_standard_layout_v<Value>, "Value type must be POD");
        static_assert(max_length > 1 && max_length <= 64, "Length must be between 2 and 64");

        // Pass small keys by value so they stay in CPU registers
        using KeyParam = std::conditional_t<(sizeof(Key) <= 8), Key, const Key&>;

        // Primary template: defaults to false
        template <typename T, typename U = T, typename = void>
        struct has_equality : std::false_type {};

        // Specialization: enabled only if (t == u) is a valid expression
        template <typename T, typename U>
        struct has_equality<T, U, std::void_t<decltype(std::declval<const T&>() == std::declval<const U&>())>> : std::true_type {};

        __forceinline static bool are_equal(KeyParam a, KeyParam b) noexcept {
            if constexpr (has_equality<Key, Key>::value) {
                return a == b;
            }
            else if constexpr (sizeof(Key) == 1) {
                uint8_t x, y;
                std::memcpy(&x, &a, 1); std::memcpy(&y, &b, 1);
                return x == y;
            }
            else if constexpr (sizeof(Key) == 2) {
                uint16_t x, y;
                std::memcpy(&x, &a, 2); std::memcpy(&y, &b, 2);
                return x == y;
            }
            else if constexpr (sizeof(Key) == 4) {
                uint32_t x, y;
                std::memcpy(&x, &a, 4); std::memcpy(&y, &b, 4);
                return x == y;
            }
            else if constexpr (sizeof(Key) == 8) {
                uint64_t x, y;
                std::memcpy(&x, &a, 8); std::memcpy(&y, &b, 8);
                return x == y;
            }
            else if constexpr (sizeof(Key) == 16) {
                __m128i x = _mm_loadu_si128(reinterpret_cast<const __m128i*>(&a));
                __m128i y = _mm_loadu_si128(reinterpret_cast<const __m128i*>(&b));
                return _mm_movemask_epi8(_mm_cmpeq_epi8(x, y)) == 0xFFFF;
            }
            else {
                return std::memcmp(&a, &b, sizeof(Key)) == 0;
            }
        };

        __forceinline static uint64_t compute_match_mask(const Key* __restrict keys, KeyParam key) noexcept {
            // 1. Fast SIMD path for trivially copyable 1, 2, 4, or 8-byte keys
            // (Assumes standard value equality matches byte equality; safe for integers/pointers/PODs)
            if constexpr (std::is_trivially_copyable_v<Key> && !std::is_floating_point_v<Key> &&
                (sizeof(Key) == 1 || sizeof(Key) == 2 || sizeof(Key) == 4 || sizeof(Key) == 8)) {
                using IntType = std::conditional_t<sizeof(Key) == 1, uint8_t,
                    std::conditional_t<sizeof(Key) == 2, uint16_t,
                    std::conditional_t<sizeof(Key) == 4, uint32_t, uint64_t>>>;

                IntType target;
                std::memcpy(&target, &key, sizeof(Key));
                const auto* ptr = reinterpret_cast<const IntType*>(keys);

                uint64_t match_mask = 0;
                int i = 0;

#if defined(__AVX2__)
                if constexpr (sizeof(Key) == 1) {
                    const __m256i v_target = _mm256_set1_epi8(target);
                    for (; i + 32 <= max_length; i += 32) {
                        __m256i v_keys = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(ptr + i));
                        uint32_t mask = static_cast<uint32_t>(_mm256_movemask_epi8(_mm256_cmpeq_epi8(v_keys, v_target)));
                        match_mask |= (static_cast<uint64_t>(mask) << i);
                    }
                }
                else if constexpr (sizeof(Key) == 2) {
                    const __m256i v_target = _mm256_set1_epi16(target);
                    for (; i + 16 <= max_length; i += 16) {
                        __m256i v_keys = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(ptr + i));
                        __m256i cmp = _mm256_cmpeq_epi16(v_keys, v_target);
                        // Pack 16-bit lane masks down to 8-bit lanes
                        __m256i packed = _mm256_packs_epi16(cmp, _mm256_setzero_si256());
                        packed = _mm256_permute4x64_epi64(packed, _MM_SHUFFLE(3, 1, 2, 0));
                        uint32_t mask = static_cast<uint16_t>(_mm256_movemask_epi8(packed));
                        match_mask |= (static_cast<uint64_t>(mask) << i);
                    }
                }
                else if constexpr (sizeof(Key) == 4) {
                    const __m256i v_target = _mm256_set1_epi32(target);
                    for (; i + 8 <= max_length; i += 8) {
                        __m256i v_keys = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(ptr + i));
                        __m256i cmp = _mm256_cmpeq_epi32(v_keys, v_target);
                        // Extract the MSB of each 32-bit float/int lane directly via movemask_ps
                        uint32_t mask = static_cast<uint32_t>(_mm256_movemask_ps(_mm256_castsi256_ps(cmp)));
                        match_mask |= (static_cast<uint64_t>(mask) << i);
                    }
                }
                else if constexpr (sizeof(Key) == 8) {
                    const __m256i v_target = _mm256_set1_epi64x(target);
                    for (; i + 4 <= max_length; i += 4) {
                        __m256i v_keys = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(ptr + i));
                        __m256i cmp = _mm256_cmpeq_epi64(v_keys, v_target);
                        // Extract the MSB of each 64-bit lane directly via movemask_pd
                        uint32_t mask = static_cast<uint32_t>(_mm256_movemask_pd(_mm256_castsi256_pd(cmp)));
                        match_mask |= (static_cast<uint64_t>(mask) << i);
                    }
                }
#elif defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
                if constexpr (sizeof(Key) == 1) {
                    const __m128i v_target = _mm_set1_epi8(target);
                    for (; i + 16 <= max_length; i += 16) {
                        __m128i v_keys = _mm_loadu_si128(reinterpret_cast<const __m128i*>(ptr + i));
                        uint32_t mask = static_cast<uint32_t>(_mm_movemask_epi8(_mm_cmpeq_epi8(v_keys, v_target)));
                        match_mask |= (static_cast<uint64_t>(mask) << i);
                    }
                }
                else if constexpr (sizeof(Key) == 2) {
                    const __m128i v_target = _mm_set1_epi16(target);
                    for (; i + 8 <= max_length; i += 8) {
                        __m128i v_keys = _mm_loadu_si128(reinterpret_cast<const __m128i*>(ptr + i));
                        __m128i cmp = _mm_cmpeq_epi16(v_keys, v_target);
                        __m128i packed = _mm_packs_epi16(cmp, _mm_setzero_si128());
                        uint32_t mask = static_cast<uint8_t>(_mm_movemask_epi8(packed));
                        match_mask |= (static_cast<uint64_t>(mask) << i);
                    }
                }
                else if constexpr (sizeof(Key) == 4) {
                    const __m128i v_target = _mm_set1_epi32(target);
                    for (; i + 4 <= max_length; i += 4) {
                        __m128i v_keys = _mm_loadu_si128(reinterpret_cast<const __m128i*>(ptr + i));
                        __m128i cmp = _mm_cmpeq_epi32(v_keys, v_target);
                        uint32_t mask = static_cast<uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(cmp)));
                        match_mask |= (static_cast<uint64_t>(mask) << i);
                    }
                }
                else if constexpr (sizeof(Key) == 8) {
                    // Uses baseline SSE2 32-bit compare + bit-masking (no SSE4.1 _mm_cmpeq_epi64 required)
                    const __m128i v_target = _mm_set1_epi64x(target);
                    for (; i + 2 <= max_length; i += 2) {
                        __m128i v_keys = _mm_loadu_si128(reinterpret_cast<const __m128i*>(ptr + i));
                        __m128i cmp32 = _mm_cmpeq_epi32(v_keys, v_target);
                        // Both 32-bit halves of a 64-bit lane must be equal
                        uint32_t m32 = static_cast<uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(cmp32)));
                        uint64_t mask = ((m32 & 0b0011) == 0b0011 ? 1ULL : 0ULL) |
                            ((m32 & 0b1100) == 0b1100 ? 2ULL : 0ULL);
                        match_mask |= (mask << i);
                    }
                }
#endif
                // Scalar cleanup tail (also acts as portable fallback when AVX2 is disabled)
                for (; i < max_length; ++i) {
                    match_mask |= (static_cast<uint64_t>(ptr[i] == target) << i);
                }
                return match_mask;
            }

            // 2. Optimized 16-byte path: hoist target `key` into a register ONCE outside the loop
            else if constexpr (!has_equality<Key, Key>::value && sizeof(Key) == 16) {
                const __m128i v_target = _mm_loadu_si128(reinterpret_cast<const __m128i*>(&key));
                uint64_t match_mask = 0;
                for (int i = 0; i < max_length; ++i) {
                    __m128i v_key = _mm_loadu_si128(reinterpret_cast<const __m128i*>(&keys[i]));
                    bool eq = (_mm_movemask_epi8(_mm_cmpeq_epi8(v_key, v_target)) == 0xFFFF);
                    match_mask |= (static_cast<uint64_t>(eq) << i);
                }
                return match_mask;
            }

            // 3. Generic fallback for complex types (std::string, custom operator==, >16B structs)
            else {
                uint64_t match_mask = 0;
                for (int i = 0; i < max_length; ++i) {
                    match_mask |= (static_cast<uint64_t>(are_equal(keys[i], key)) << i);
                }
                return match_mask;
            }
        };

    public:
        fixed_map(Value(*make_value_f)(Key const&) = +[](Key const&) -> Value { return {}; }) : make_value{ make_value_f } {};
        fixed_map(fixed_map const&) = delete;
        fixed_map(fixed_map&&) noexcept = delete;
        fixed_map& operator=(fixed_map const&) = delete;
        fixed_map& operator=(fixed_map&&) noexcept = delete;
        ~fixed_map() = default;

        int find(KeyParam key) const noexcept {
            if (current_length == 0) return -1;

            // bitmask of all matching slots
            uint64_t match_mask = compute_match_mask(&keys[0], key);// = 0;
            //for (int i = 0; i < max_length; ++i) {
            //    uint64_t eq = static_cast<uint64_t>(are_equal(keys[i], key));
            //    match_mask |= (eq << i);
            //}

            // mask out uninitialized slots
            uint64_t valid_mask = (current_length == 64) ? ~0ULL : ((1ULL << current_length) - 1);
            match_mask &= valid_mask;

            if (match_mask == 0) return -1;

            // Return the highest matching index
            unsigned long index;
            _BitScanReverse64(&index, match_mask);
            return static_cast<int>(index);
        };
        Value& insert(KeyParam key, Value&& value) noexcept {
            if (current_length >= max_length) {
                for (int i = 0; i < (max_length - 1); ++i) {
                    keys[i] = keys[i + 1];
                    values[i] = values[i + 1];
                }
                keys[max_length - 1] = key;
                return values[max_length - 1] = std::forward<Value>(value);
            }
            else {
                keys[current_length] = key;
                return values[current_length++] = std::forward<Value>(value);
            }
        };
        Value& find_or_insert(KeyParam key) noexcept {
            if (int i = find(key); i >= 0) return values[i];
            else return insert(key, make_value(key));
        };
        Value& operator[](KeyParam key) noexcept {
            return find_or_insert(key);
        };
    };

    namespace cmath {
        static constexpr float constexpr_floor(float x) {
            const auto as_float = static_cast<float>(static_cast<long long>(x));
            if (x < 0.0f && as_float != x) return as_float - 1.0f;
            return as_float;
        };
        static constexpr float constexpr_abs(float x) {
            if (x < 0.0f) return -x;
            return x;
        };
        static constexpr float constexpr_clamp(float x, float min, float max) {
            if (x > max) return max;
            if (x < min) return min;
            return x;
        };
        static constexpr float constexpr_sin(float a) {
            if ((a < 0.0f) || (a >= (2.0f * 3.14159265358979323846f))) {
                a -= GL::cmath::constexpr_floor(a / (2.0f * 3.14159265358979323846f)) * (2.0f * 3.14159265358979323846f);
            }
            if (a < 3.14159265358979323846f) {
                if (a > (0.5f * 3.14159265358979323846f)) {
                    a = 3.14159265358979323846f - a;
                }
            }
            else {
                if (a > 3.14159265358979323846f + (0.5f * 3.14159265358979323846f)) {
                    a = a - (2.0f * 3.14159265358979323846f);
                }
                else {
                    a = 3.14159265358979323846f - a;
                }
            }
            const float s = a * a;
            return a * (((((-2.39e-08f * s + 2.7526e-06f) * s - 1.98409e-04f) * s + 8.3333315e-03f) * s - 1.666666664e-01f) * s + 1.0f);
        };
        static constexpr float constexpr_sqrt(float x) {
            if (x < 0.0f) return std::numeric_limits<float>::quiet_NaN();
            if (x == 0.0f || x == std::numeric_limits<float>::infinity()) return x;

            float curr = x;
            float prev = 0.0f;

            // Iterate until floating-point precision limit is reached
            while (curr != prev) {
                prev = curr;
                curr = 0.5f * (curr + x / curr);
            }
            return curr;
        }
        static constexpr uint64_t constexpr_double_to_uint64(double value) {
            if (value != value) {
                return 0x7FF8000000000000ULL; // NaN
            }

            uint64_t sign = (value < 0.0) ? (1ULL << 63) : 0ULL;
            double abs_val = (value < 0.0) ? -value : value;

            if (abs_val == 0.0) {
                return sign;
            }
            if (abs_val > std::numeric_limits<double>::max()) {
                return sign | 0x7FF0000000000000ULL; // Infinity
            }

            int exp = 1023;
            while (abs_val >= 2.0) {
                abs_val *= 0.5;
                ++exp;
            }
            while (abs_val < 1.0 && exp > 1) {
                abs_val *= 2.0;
                --exp;
            }

            uint64_t mantissa = 0;
            if (abs_val < 1.0) {
                exp = 0; // Subnormal number
                mantissa = static_cast<uint64_t>(abs_val * (1ULL << 52));
            }
            else {
                mantissa = static_cast<uint64_t>((abs_val - 1.0) * (1ULL << 52));
            }

            return sign | (static_cast<uint64_t>(exp) << 52) | mantissa;
        };
        static constexpr double constexpr_uint64_to_double(uint64_t bits) {
            bool is_neg = (bits >> 63) != 0;
            int exp = static_cast<int>((bits >> 52) & 0x7FFULL);
            uint64_t mantissa = bits & 0x000FFFFFFFFFFFFFULL;

            // Handle Infinity and NaN
            if (exp == 0x7FF) {
                if (mantissa != 0) {
                    return std::numeric_limits<double>::quiet_NaN();
                }
                return is_neg ? -std::numeric_limits<double>::infinity()
                    : std::numeric_limits<double>::infinity();
            }

            // Handle Zero and Subnormal numbers
            if (exp == 0) {
                if (mantissa == 0) {
                    return is_neg ? -0.0 : 0.0;
                }
                double val = static_cast<double>(mantissa) / static_cast<double>(1ULL << 52);
                // Subnormals have an effective exponent of -1022
                for (int i = 0; i < 1022; ++i) {
                    val *= 0.5;
                }
                return is_neg ? -val : val;
            }

            // Handle Normal numbers
            double val = 1.0 + (static_cast<double>(mantissa) / static_cast<double>(1ULL << 52));
            int unbiased_exp = exp - 1023;

            while (unbiased_exp > 0) {
                val *= 2.0;
                --unbiased_exp;
            }
            while (unbiased_exp < 0) {
                val *= 0.5;
                ++unbiased_exp;
            }

            return is_neg ? -val : val;
        };
        namespace detail {
            static constexpr double constexpr_exp(double x) noexcept {
                if (x == 0.0) return 1.0;
                if (x < 0.0) return 1.0 / constexpr_exp(-x);

                // Range reduction: e^x = (e^(x / 2^k))^(2^k) so |x| <= 0.5
                int squarings = 0;
                while (x > 0.5) {
                    x *= 0.5;
                    ++squarings;
                }

                // Taylor series for e^x
                double sum = 1.0;
                double term = 1.0;
                for (int i = 1; i <= 25; ++i) {
                    term *= x / i;
                    sum += term;
                }

                // Undo range reduction
                for (int i = 0; i < squarings; ++i) {
                    sum *= sum;
                }
                return sum;
            };
            static constexpr double constexpr_ln(double x) noexcept {
                if (x <= 0.0) return std::numeric_limits<double>::quiet_NaN();
                if (x == 1.0) return 0.0;

                // Range reduction: bring x into [0.75, 1.5] using sqrt(2)
                constexpr double LN2 = 0.693147180559945309417232121458;
                int k = 0;
                while (x > 1.5) { x *= 0.5; ++k; }
                while (x < 0.75) { x *= 2.0; --k; }

                // Artanh series: ln(x) = 2 * sum( y^(2n+1) / (2n+1) ), y = (x-1)/(x+1)
                double y = (x - 1.0) / (x + 1.0);
                double y2 = y * y;
                double term = y;
                double sum = y;
                for (int i = 3; i <= 31; i += 2) {
                    term *= y2;
                    sum += term / i;
                }

                return 2.0 * sum + k * LN2;
            };
        };
        static constexpr double constexpr_pow(double base, double exp) noexcept {
            if (exp == 0.0) return 1.0;
            if (base == 1.0) return 1.0;
            if (base == 0.0) return exp > 0.0 ? 0.0 : std::numeric_limits<double>::infinity();

            // Check if exp is an exact integer (handles negative bases cleanly)
            long long int_exp = static_cast<long long>(exp);
            if (static_cast<double>(int_exp) == exp) {
                // Reuse integer exponentiation by squaring for exactness & negative bases
                unsigned long long uexp = int_exp < 0
                    ? static_cast<unsigned long long>(-int_exp)
                    : static_cast<unsigned long long>(int_exp);
                double res = 1.0;
                double cur = base;
                while (uexp > 0) {
                    if (uexp & 1) res *= cur;
                    cur *= cur;
                    uexp >>= 1;
                }
                return int_exp < 0 ? 1.0 / res : res;
            }

            if (base < 0.0) return std::numeric_limits<double>::quiet_NaN();
            return detail::constexpr_exp(exp * detail::constexpr_ln(base));
        };
    };

    namespace literals {
        /* easier declaration of a constexpr exponent using the literals system. */
        template <uint64_t Bits> using exponent_t = std::integral_constant<uint64_t, Bits>;
        namespace detail {
            constexpr double constexpr_pow10(int exp) {
                if (exp == 0) return 1.0;

                bool neg = exp < 0;
                unsigned int uexp = neg ? static_cast<unsigned int>(-exp) : static_cast<unsigned int>(exp);

                double base = 10.0;
                double result = 1.0;

                // Exponentiation by squaring for precision and O(log N) compile-time steps
                while (uexp > 0) {
                    if (uexp & 1U) {
                        result *= base;
                    }
                    base *= base;
                    uexp >>= 1U;
                }

                return neg ? (1.0 / result) : result;
            };
            template <char... Chars> constexpr double parse_double() {
                constexpr char arr[] = { Chars..., '\0' };

                double integer_part = 0.0;
                double fraction_part = 0.0;
                double divisor = 1.0;

                int exp_part = 0;
                int exp_sign = 1;

                enum class State { Integer, Fraction, ExponentSign, ExponentDigits };
                State state = State::Integer;

                for (size_t i = 0; arr[i] != '\0'; ++i) {
                    char c = arr[i];

                    // Support C++14 digit separators (e.g. 1'000.5e-2_exp)
                    if (c == '\'') {
                        continue;
                    }

                    if (state == State::Integer) {
                        if (c == '.') {
                            state = State::Fraction;
                        }
                        else if (c == 'e' || c == 'E') {
                            state = State::ExponentSign;
                        }
                        else if (c >= '0' && c <= '9') {
                            integer_part = integer_part * 10.0 + (static_cast<double>(c) - static_cast<double>('0'));
                        }
                    }
                    else if (state == State::Fraction) {
                        if (c == 'e' || c == 'E') {
                            state = State::ExponentSign;
                        }
                        else if (c >= '0' && c <= '9') {
                            divisor *= 10.0;
                            fraction_part += (static_cast<double>(c) - static_cast<double>('0')) / divisor;
                        }
                    }
                    else if (state == State::ExponentSign) {
                        if (c == '-') {
                            exp_sign = -1;
                            state = State::ExponentDigits;
                        }
                        else if (c == '+') {
                            exp_sign = 1;
                            state = State::ExponentDigits;
                        }
                        else if (c >= '0' && c <= '9') {
                            exp_part = (c - '0');
                            state = State::ExponentDigits;
                        }
                    }
                    else if (state == State::ExponentDigits) {
                        if (c >= '0' && c <= '9') {
                            exp_part = exp_part * 10 + (c - '0');
                        }
                    }
                }

                double significand = integer_part + fraction_part;
                return significand * constexpr_pow10(exp_sign * exp_part);
            };
        };
        template <char... Chars>
        constexpr auto operator"" _exp() {
            constexpr double val = detail::parse_double<Chars...>();
            constexpr uint64_t bits = GL::cmath::constexpr_double_to_uint64(val);
            return exponent_t<bits>{};
        };
        template <uint64_t Bits> constexpr auto operator-(GL::literals::exponent_t<Bits>) {
            constexpr double val = -GL::cmath::constexpr_uint64_to_double(Bits);
            return exponent_t<GL::cmath::constexpr_double_to_uint64(val)>{};
        };
    };
};

namespace GL{
#ifdef DECL_UNIT_LITERALS 
    class radian;
    class scalar;
#endif
    static constexpr uint64_t double_to_bits_cxx17(double value) {
        if (value != value) {
            return 0x7FF8000000000000ULL; // NaN
        }

        uint64_t sign = (value < 0.0) ? (1ULL << 63) : 0ULL;
        double abs_val = (value < 0.0) ? -value : value;

        if (abs_val == 0.0) {
            return sign;
        }
        if (abs_val > std::numeric_limits<double>::max()) {
            return sign | 0x7FF0000000000000ULL; // Infinity
        }

        int exp = 1023;
        while (abs_val >= 2.0) {
            abs_val *= 0.5;
            ++exp;
        }
        while (abs_val < 1.0 && exp > 1) {
            abs_val *= 2.0;
            --exp;
        }

        uint64_t mantissa = 0;
        if (abs_val < 1.0) {
            exp = 0; // Subnormal number
            mantissa = static_cast<uint64_t>(abs_val * (1ULL << 52));
        }
        else {
            mantissa = static_cast<uint64_t>((abs_val - 1.0) * (1ULL << 52));
        }

        return sign | (static_cast<uint64_t>(exp) << 52) | mantissa;
    };
    static constexpr uint16_t calc_impl_hash_2(double ratio) {
        if ((ratio == 0.0) || (ratio == 1.0)) {
            return 0;
        }
        //return static_cast<uint16_t>(double_to_bits_cxx17(ratio) % std::numeric_limits<uint16_t>::max());
        // return static_cast<uint16_t>(__builtin_bit_cast(uint64_t, ratio) % std::numeric_limits<uint16_t>::max());

        //if (ratio < 0.0)
        //    return static_cast<uint16_t>(__builtin_bit_cast(uint64_t, -ratio + 0x94d049bb1U) % std::numeric_limits<uint16_t>::max());
        //else 
            return static_cast<uint16_t>(__builtin_bit_cast(uint64_t, ratio) % std::numeric_limits<uint16_t>::max());
    };

    /* 
    Atomic floating-point value that keeps track of its own units. 
    Allowed to mix-and-match units dynamically, and will attempt to correctly select the most appropriate new unit type. 
    Supports addition, multiplication, powers, and other mathematical operations on unit types. All of these are performed atomicly on primitives with CAS operations. 
    */
    class value {
    public:
        struct instantiated_unit_type_tag {};
    public:
        class Categories {
        public:
            template<uint64_t length, uint64_t mass, uint64_t time, uint64_t current, uint64_t temperature, uint64_t angle>
            class category_base { public: static constexpr std::array<double, 6> unitType_m{ 
                cmath::constexpr_uint64_to_double(length), 
                cmath::constexpr_uint64_to_double(mass),
                cmath::constexpr_uint64_to_double(time),
                cmath::constexpr_uint64_to_double(current),
                cmath::constexpr_uint64_to_double(temperature),
                cmath::constexpr_uint64_to_double(angle)
            }; };
            
            class dimensionless final : public category_base<cmath::constexpr_double_to_uint64(0), cmath::constexpr_double_to_uint64(0), cmath::constexpr_double_to_uint64(0), cmath::constexpr_double_to_uint64(0), cmath::constexpr_double_to_uint64(0), cmath::constexpr_double_to_uint64(0)> {};
            //class length final : public category_base<cmath::constexpr_double_to_uint64(1), cmath::constexpr_double_to_uint64(0), cmath::constexpr_double_to_uint64(0), cmath::constexpr_double_to_uint64(0), cmath::constexpr_double_to_uint64(0), cmath::constexpr_double_to_uint64(0)> {};
            //class mass final : public category_base<cmath::constexpr_double_to_uint64(0), cmath::constexpr_double_to_uint64(1), cmath::constexpr_double_to_uint64(0), cmath::constexpr_double_to_uint64(0), cmath::constexpr_double_to_uint64(0), cmath::constexpr_double_to_uint64(0)> {};

            // class dimensionless{public: static constexpr std::array<double, 6> unitType_m{ 0, 0, 0, 0, 0, 0 }; }; // dimensionless scalar unit
            class length {      public: static constexpr std::array<double, 6> unitType_m{ 1, 0, 0, 0, 0, 0 }; }; // si unit
            class mass {        public: static constexpr std::array<double, 6> unitType_m{ 0, 1, 0, 0, 0, 0 }; }; // si unit
            class time {        public: static constexpr std::array<double, 6> unitType_m{ 0, 0, 1, 0, 0, 0 }; }; // si unit
            class current {     public: static constexpr std::array<double, 6> unitType_m{ 0, 0, 0, 1, 0, 0 }; }; // si unit
            class temperature { public: static constexpr std::array<double, 6> unitType_m{ 0, 0, 0, 0, 1, 0 }; }; // si unit
            class angle {       public: static constexpr std::array<double, 6> unitType_m{ 0, 0, 0, 0, 0, 1 }; }; // si unit
            class frequency {   public: static constexpr std::array<double, 6> unitType_m{ 0, 0,-1, 0, 0, 0 }; }; // derived unit
            class velocity {    public: static constexpr std::array<double, 6> unitType_m{ 1, 0,-1, 0, 0, 0 }; }; // derived unit
            class acceleration {public: static constexpr std::array<double, 6> unitType_m{ 1, 0,-2, 0, 0, 0 }; }; // derived unit
            class force {       public: static constexpr std::array<double, 6> unitType_m{ 1, 1,-2, 0, 0, 0 }; }; // derived unit
            class pressure {    public: static constexpr std::array<double, 6> unitType_m{-1, 1,-2, 0, 0, 0 }; }; // derived unit
            class charge {      public: static constexpr std::array<double, 6> unitType_m{ 0, 0, 1, 1, 0, 0 }; }; // derived unit
            class power {       public: static constexpr std::array<double, 6> unitType_m{ 2, 1,-3, 0, 0, 0 }; }; // derived unit
            class energy {      public: static constexpr std::array<double, 6> unitType_m{ 2, 1,-2, 0, 0, 0 }; }; // derived unit
            class voltage {     public: static constexpr std::array<double, 6> unitType_m{ 2, 1,-3,-1, 0, 0 }; }; // derived unit
            class impedance {   public: static constexpr std::array<double, 6> unitType_m{ 2, 1,-3,-2, 0, 0 }; }; // derived unit
            class conductance { public: static constexpr std::array<double, 6> unitType_m{-2,-1, 3, 2, 0, 0 }; }; // derived unit
            class area {        public: static constexpr std::array<double, 6> unitType_m{ 2, 0, 0, 0, 0, 0 }; }; // derived unit
            class volume {      public: static constexpr std::array<double, 6> unitType_m{ 3, 0, 0, 0, 0, 0 }; }; // derived unit
            class fillrate {    public: static constexpr std::array<double, 6> unitType_m{ 0, 1,-1, 0, 0, 0 }; }; // derived unit
            class flowrate {    public: static constexpr std::array<double, 6> unitType_m{ 3, 0,-1, 0, 0, 0 }; }; // derived unit
            class density {     public: static constexpr std::array<double, 6> unitType_m{-3, 1, 0, 0, 0, 0 }; }; // derived unit
            class viscosity {   public: static constexpr std::array<double, 6> unitType_m{ 2, 0,-1, 0, 0, 0 }; }; // derived unit
            class specific_heat {
                                public: static constexpr std::array<double, 6> unitType_m{ 2, 0,-2, 0,-1, 0 }; }; // derived unit
            class specific_energy{ 
                                public: static constexpr std::array<double, 6> unitType_m{ 2, 0,-2, 0, 0, 0 }; }; // derived unit
        };
        union package {
        public:
            struct bitset {
                uint16_t si_unit; // hash for unique SI unit combination. (e.g. meter, cubic meter, meter per second)
                uint16_t impl_unit; // hash for unique ratio or unit implimentation within SI unit. (e.g. foot, meter, inch)
                float val; // as float
            };
            struct bitset2 {
                uint32_t unit_hash; // hash for unique unit. 
                float val; // as float
            };

            bitset2
                m_bits2;
            bitset
                m_bits;
            uint64_t
                m_n64; // for CAS

            constexpr package() noexcept : m_n64(0ull) {};
            constexpr package(uint64_t v) noexcept : m_n64{ v } {};
            constexpr package(bitset2 v) noexcept : m_bits2{ v } {};
            constexpr package(bitset v) noexcept : m_bits{ v } {};
        };
        static constexpr uint32_t calculate_unit_hash(uint16_t si_unit, uint16_t impl_unit) noexcept {
            //return package(package::bitset{ si_unit, impl_unit, 0.0f }).m_bits2.unit_hash;
            return (static_cast<uint32_t>(impl_unit) << 16) | static_cast<uint32_t>(si_unit);            
        };

        class impl_unit {
        public:
            GL::string
                name{ "" };
            GL::string
                abbreviation{ "" };
            double
                ratio{ 1 }; // si unit ratio. 1 == si unit. negative or 0 is impossible. 
            double
                inv_ratio{ 1 }; // si unit ratio. 1 == si unit. negative or 0 is impossible. 
            double
                translation{ 0 }; // added BEFORE ratio
            uint16_t
                hash{ std::numeric_limits< uint16_t>::max() };
            package
                default_bits{ package::bitset2{ 0ul, 0.0f } };
        };
        // does not use the 'ratio' values yet. 
        class si_unit {
        public:
            double
                METERS{ 0 }; // si unit for length
            double
                KILOGRAMS{ 0 }; // si unit for mass
            double
                SECONDS{ 0 }; // si unit for time
            double
                AMPERES{ 0 }; // si unit for current
            double
                CELSIUS{ 0 }; // si unit for temperature
            double
                RADIANS{ 0 }; // si unit for angle
            uint16_t
                hash{ std::numeric_limits< uint16_t>::max() };
            //GL::epoch_map< impl_unit, uint16_t>
            concurrency::concurrent_unordered_map<uint16_t, impl_unit>
                implimented_units;
            concurrency::concurrent_unordered_map<double, impl_unit*>
                sorted_units;
            si_unit() = default;
            si_unit(si_unit const&) : si_unit() {};
            si_unit(si_unit &&) noexcept : si_unit() {};
            si_unit& operator=(si_unit const&) { return *this; };
            si_unit& operator=(si_unit&&) noexcept { return *this; };
            ~si_unit() = default;
#if 1
            static constexpr uint64_t scalar_si_hash = ((GL::double_to_bits_cxx17(0) + 0x9e3779b9) * 0xbf58476d1ce4e5b9ULL) ^
                ((GL::double_to_bits_cxx17(0) + 0x9e3779b9) * 0x94d049bb133111ebULL) ^
                ((GL::double_to_bits_cxx17(0) + 0x9e3779b9) * 0xd6e8feb86659fd93ULL) ^
                ((GL::double_to_bits_cxx17(0) + 0x9e3779b9) * 0xa0761d6478bd642fULL) ^
                ((GL::double_to_bits_cxx17(0) + 0x9e3779b9) * 0xe7037ed1a0b428dbULL) ^
                ((GL::double_to_bits_cxx17(0) + 0x9e3779b9) * 0x8ebc6af09c88c6e3ULL) ^
                ((GL::double_to_bits_cxx17(0.0 * (0.0 + (double)0x9e3779b9)) + 0x9e3779b9) * 0xbf58476d1ce4e5b9ULL);
            static constexpr uint16_t calc_si_hash(
                double meters, double kilograms, double seconds,
                double amperes, double celsius, double radians) noexcept
            {
                uint64_t h = ((double_to_bits_cxx17(meters) + 0x9e3779b9) * 0xbf58476d1ce4e5b9ULL) ^
                    ((double_to_bits_cxx17(kilograms) + 0x9e3779b9) * 0x94d049bb133111ebULL) ^
                    ((double_to_bits_cxx17(seconds) + 0x9e3779b9) * 0xd6e8feb86659fd93ULL) ^
                    ((double_to_bits_cxx17(amperes) + 0x9e3779b9) * 0xa0761d6478bd642fULL) ^
                    ((double_to_bits_cxx17(celsius) + 0x9e3779b9) * 0xe7037ed1a0b428dbULL) ^
                    ((double_to_bits_cxx17(radians) + 0x9e3779b9) * 0x8ebc6af09c88c6e3ULL) ^
                    ((double_to_bits_cxx17((radians + celsius + amperes + seconds + kilograms + meters) * ((radians + celsius + amperes + seconds + kilograms + meters) + (double)0x9e3779b9)) + 0x9e3779b9) * 0xbf58476d1ce4e5b9ULL);
                return scalar_si_hash == h ? 0 : static_cast<uint16_t>(h >> 48);
            };

#else
            static constexpr uint16_t calc_si_hash(
                double meters, double kilograms, double seconds,
                double amperes, double celsius, double radians) noexcept
            {
                bool exit_early = (double_to_bits_cxx17(meters) | double_to_bits_cxx17(kilograms) | double_to_bits_cxx17(seconds) | double_to_bits_cxx17(amperes) | double_to_bits_cxx17(celsius) | double_to_bits_cxx17(radians)) == 0;
                size_t h1 = 0 ^ (double_to_bits_cxx17(meters) + 0x9e3779b9);
                size_t h2 = h1 ^ (double_to_bits_cxx17(kilograms) + 0x9e3779b9 + (h1 << 6) + (h1 >> 2));
                size_t h3 = h2 ^ (double_to_bits_cxx17(seconds) + 0x9e3779b9 + (h2 << 6) + (h2 >> 2));
                size_t h4 = h3 ^ (double_to_bits_cxx17(amperes) + 0x9e3779b9 + (h3 << 6) + (h3 >> 2));
                size_t h5 = h4 ^ (double_to_bits_cxx17(celsius) + 0x9e3779b9 + (h4 << 6) + (h4 >> 2));
                size_t h6 = h5 ^ (double_to_bits_cxx17(radians) + 0x9e3779b9 + (h5 << 6) + (h5 >> 2));
                return exit_early ? 0 : static_cast<uint16_t>(h6 >> 48);
            };

            //static uint16_t calc_si_hash(double meters, double kilograms, double seconds, double amperes, double celsius, double radians) {
            //    if ((meters == 0) && (kilograms == 0) && (seconds == 0) && (amperes == 0) && (celsius == 0) && (radians == 0)) {
            //        return 0;
            //    }
            //    else {
            //        size_t out = 0;
            //        out ^= *(uint64_t*)(void*)(&meters) + 0x9e3779b9 + (out << 6) + (out >> 2);
            //        out ^= *(uint64_t*)(void*)(&kilograms) + 0x9e3779b9 + (out << 6) + (out >> 2);
            //        out ^= *(uint64_t*)(void*)(&seconds) + 0x9e3779b9 + (out << 6) + (out >> 2);
            //        out ^= *(uint64_t*)(void*)(&amperes) + 0x9e3779b9 + (out << 6) + (out >> 2);
            //        out ^= *(uint64_t*)(void*)(&celsius) + 0x9e3779b9 + (out << 6) + (out >> 2);
            //        out ^= *(uint64_t*)(void*)(&radians) + 0x9e3779b9 + (out << 6) + (out >> 2);
            //        return static_cast<uint16_t>(out % std::numeric_limits<uint16_t>::max());
            //    }
            //};
#endif
            static uint16_t calc_impl_hash(double ratio) {
                return calc_impl_hash_2(ratio);
            };
            impl_unit* try_get_impl_unit(double ratio) {
                uint16_t impl_hash = (hash == 0) ? 0 : si_unit::calc_impl_hash(ratio);
                if (auto F = implimented_units.find(impl_hash); F != implimented_units.end())                
                // if (auto* F = implimented_units.try_at(impl_hash); F != nullptr) 
                    return &F->second;               
                else 
                    return nullptr;                
            };
            impl_unit* try_get_nearest_impl_unit(double ratio) {
                const auto [equalOrGreater, Greater] = sorted_units.equal_range(ratio);
                auto end = sorted_units.end();
                if (equalOrGreater != end) {
                    return equalOrGreater->second;
                }
                return nullptr;
            };
            impl_unit& get_impl_unit(double ratio, double translation, GL::string const& name, GL::string const& abbreviation) {
                uint16_t impl_hash = (((hash == 0) || ((ratio + translation) == 0)) ? 0 : si_unit::calc_impl_hash(ratio + translation));
                impl_unit& out = implimented_units.operator[](impl_hash);
                if (std::memcmp(&out.hash, &impl_hash, sizeof(uint16_t)) != 0) {
                    //if (abbreviation == "") {
                    //    std::cout << "STOP HERE " << __LINE__ << std::endl;
                    //}
                    if (GL::interlocked::compare_exchange(out.hash, std::numeric_limits< uint16_t>::max(), impl_hash)) {
                        out.ratio = ratio;
                        out.inv_ratio = 1.0 / ratio;
                        out.translation = translation;
                        out.name = name;
                        out.abbreviation = abbreviation;
                        out.default_bits = package{ package::bitset{ this->hash, impl_hash, 0.0f } };
                        sorted_units.insert({ ratio, &out });
                    }
                }
                return out;
            };
            impl_unit& get_impl_unit(double ratio, GL::string const& name, GL::string const& abbreviation) {
                return get_impl_unit(ratio, 0.0, name, abbreviation);
            };
        };
        // get the cached si unit for this type (fast, assuming already have the unique hash value)
        static si_unit& get_si_unit(uint16_t hash);
        // get the cached si unit for this type (slow, assumes the unique hash is not known or needs to be initialized)
        static si_unit& get_si_unit(double meters, double kilograms, double seconds, double amperes, double celsius, double radians) {
            uint16_t base_hash = si_unit::calc_si_hash(meters, kilograms, seconds, amperes, celsius, radians);
            si_unit& out = get_si_unit(base_hash);
            if (std::memcmp(&out.hash, &base_hash, sizeof(uint16_t)) != 0) {
                if (GL::interlocked::compare_exchange(out.hash, std::numeric_limits< uint16_t>::max(), base_hash)) {
                    out.METERS = meters;
                    out.KILOGRAMS = kilograms;
                    out.SECONDS = seconds;
                    out.AMPERES = amperes;
                    out.CELSIUS = celsius;
                    out.RADIANS = radians;
                }
            }
            return out;
        };

    protected:
        static bool IsInteger(double value) {
            double intpart;
            return modf(value, &intpart) == 0.0;
        };
        static GL::string NumStr(double v) {
            GL::string Num;
            Num = std::to_string(v);
            Num = Num.remove_trailing('0');
            Num = Num.remove_trailing('.');            
            return Num;
        }
        static GL::string get_default_abbreviation(double meters, double kilograms, double seconds, double amperes, double celsius, double radians) {
            std::array< GL::string, 6> unitBases{ "m", "kg", "s", "A", "degC", "rad" };
            std::array< double, 6> data{ meters, kilograms, seconds, amperes, celsius, radians };
            GL::string out;
            bool anyNegatives = false;

            for (int i = 0; i < 5; ++i) {
                GL::string& unitBase = unitBases[i];
                double& v = data[i];

                if (v > 0) {
                    if (v == 1)
                        out = out.add_to_delim(unitBase, " ");
                    else {
                        GL::string Num;
                        if (IsInteger(v)) {
                            Num = std::to_string((int)v);
                        }
                        else {
                            Num = std::to_string(v);
                            Num.remove_trailing('0');
                            Num.remove_trailing('.');
                        }
                        out = out.add_to_delim(unitBase + "^" + Num, " ");
                    }
                }
                else if (v < 0) {
                    anyNegatives = true;
                }
            }
            if (anyNegatives) {
                out = out + " /";
                for (int i = 0; i < 5; ++i) {
                    GL::string& unitBase = unitBases[i];
                    double& v = data[i];

                    if (v < 0) {
                        if (v == -1)
                            out = out.add_to_delim(unitBase, " ");
                        else {
                            GL::string Num;
                            if (IsInteger(v)) {
                                Num = std::to_string((int)(-1.0 * v));
                            }
                            else {
                                Num = std::to_string((-1.0 * v));
                                Num.remove_trailing('0');
                                Num.remove_trailing('.');
                            }
                            out = out.add_to_delim(unitBase + "^" + Num, " ");
                        }
                    }
                }
            }
            return out;
        };

    protected:
        package packed;

        // return the SI ratio of the current type. 
        static impl_unit const& impl(package const& pkg) {
            impl_unit& out = get_si_unit(pkg.m_bits.si_unit).implimented_units.operator[](pkg.m_bits.impl_unit);            
//#if 1
//            if (std::memcmp(&out.hash, &pkg.m_bits.impl_unit, sizeof(uint16_t)) != 0) {
//                std::cout << "STOP HERE " << __LINE__ << std::endl;
//            }
//#endif
            return out;
        };
    protected:
        // return the abbreviation for the current type. 
        static GL::string const& abbreviation(package const& pkg) {
            auto& si_u = get_si_unit(pkg.m_bits.si_unit);
            if (auto f = si_u.implimented_units.find(pkg.m_bits.impl_unit); f != si_u.implimented_units.end()) {
                return f->second.abbreviation;
            }
            else {
                static GL::string out;
                return out;
            }
        };
    public:
        // return true if the type is a scalar.
        template <typename T> static constexpr bool is_scalar_constexpr() {
            if constexpr (std::is_base_of_v<GL::value, T> && !std::is_same_v<GL::value, T>) {
                using cat = typename T::_category;
                if constexpr (cat::unitType_m[0] != 0) return false;
                else if constexpr (cat::unitType_m[1] != 0) return false;
                else if constexpr (cat::unitType_m[2] != 0) return false;
                else if constexpr (cat::unitType_m[3] != 0) return false;
                else if constexpr (cat::unitType_m[4] != 0) return false;
                else if constexpr (cat::unitType_m[5] != 0) return false;
                else return true;
            }
            else if constexpr (std::is_same_v<GL::value, T>) {
                return false;
            }
            else {
                return true;
            }
        };
        template <typename LHS, typename RHS> static constexpr bool same_si_units_constexpr() {
            using cat1 = typename LHS::_category;
            using cat2 = typename RHS::_category;

            if constexpr (cat1::unitType_m[0] != cat2::unitType_m[0]) return false;
            if constexpr (cat1::unitType_m[1] != cat2::unitType_m[1]) return false;
            if constexpr (cat1::unitType_m[2] != cat2::unitType_m[2]) return false;
            if constexpr (cat1::unitType_m[3] != cat2::unitType_m[3]) return false;
            if constexpr (cat1::unitType_m[4] != cat2::unitType_m[4]) return false;
            if constexpr (cat1::unitType_m[5] != cat2::unitType_m[5]) return false;
            return true;
        };
        template <typename LHS, typename RHS> static constexpr bool identical_units_constexpr() {
            return std::is_same_v<LHS, RHS>;
        };
        template <typename LHS, typename RHS> static constexpr bool normal_arithmetic_okay_constexpr() {
            if constexpr (is_scalar_constexpr<LHS>() || is_scalar_constexpr<RHS>()) return true;
            if constexpr (same_si_units_constexpr<LHS, RHS>()) return true;
            return false;
        };
        template <typename LHS, typename RHS> static constexpr bool unary_arithmetic_okay_constexpr() {
            if constexpr (is_scalar_constexpr<RHS>()) return true;
            if constexpr (same_si_units_constexpr<LHS, RHS>()) return true;
            return false;
        };
        template <typename LHS, typename RHS> static constexpr bool confirm_normal_arithmetic_constexpr() {
            if constexpr (!normal_arithmetic_okay_constexpr<LHS, RHS>()) {
                static_assert(false, "Normal arithmetic failed due to incompatible non-scalar values");
            }
            return true;
        };
        template <typename LHS, typename RHS> static constexpr bool confirm_unary_arithmetic_constexpr() {
            if constexpr (!unary_arithmetic_okay_constexpr<LHS, RHS>()) {
                static_assert(false, "Unary (in-place or self-modifying) arithmetic failed due to incompatible non-scalar value");
            }
            return true;
        };
        template <typename LHS> static constexpr bool confirm_is_scalar_constexpr() {
            if constexpr (!is_scalar_constexpr<LHS>()) {
                static_assert(false, "Type must be scalar");
            }
            return true;
        };
        // Cast a unit value to a similar type. E.g. foot to meter, gallon to cubic foot, inch to scalar, or scalar to inch. Inch to gallon would throw an exception.
        template <typename From, typename To> static constexpr package cast_partial_constexpr(package from) {
            if constexpr (is_scalar_constexpr<To>()) {
                return package(package::bitset2{ (uint32_t)0, from.m_bits2.val });
            }
            else if constexpr (is_scalar_constexpr<From>()) {
                return package(package::bitset2{ To::unit_hash, from.m_bits2.val });
            }
            else if constexpr (identical_units_constexpr<From, To>()) {
                return package(from);
            }
            else if constexpr (same_si_units_constexpr<From, To>()) {      
                constexpr auto premult = From::conversion_ratio * To::inverted_conversion_ratio;
                constexpr auto premad = (From::conversion_translation * premult) - To::conversion_translation;
                if constexpr (premad == 0) {
                    if constexpr (premult == 1) {
                        return package(package::bitset2{ To::unit_hash, from.m_bits2.val });
                    }
                    else {
                        return package(package::bitset2{ To::unit_hash, static_cast<float>(static_cast<double>((from.m_bits2.val) * premult)) });
                    }
                }
                else {
                    if constexpr (premult == 1) {
                        return package(package::bitset2{ To::unit_hash, static_cast<float>(static_cast<double>(from.m_bits2.val) + premad) });
                    }
                    else {
                        return package(package::bitset2{ To::unit_hash, static_cast<float>(static_cast<double>((from.m_bits2.val) * premult) + premad) });
                    }
                }                
            }
            else {
                static_assert(false, "Normal arithmetic failed due to incompatible non-scalar value");
            }
        };
    protected:
        // return true if the type is a scalar.
        static bool is_scalar(package const& pkg) {
            return pkg.m_bits.si_unit == 0;
        };
        // Cast a unit value to a similar type. E.g. foot to meter, gallon to cubic foot, inch to scalar, or scalar to inch. Inch to gallon would throw an exception.
        static package cast(package from, package const& to) {
            if (is_scalar(to)) {
                from.m_bits2.unit_hash = 0;
            }
            else if (is_scalar(from)) {
                from.m_bits2.unit_hash = to.m_bits2.unit_hash;
            }
            else if (from.m_bits2.unit_hash == to.m_bits2.unit_hash) {
                // do nothing
            }
            else if (from.m_bits.si_unit == to.m_bits.si_unit) {
                auto& from_impl = impl(from);
                auto& to_impl = impl(to);
                from.m_bits.val = static_cast<float>((((static_cast<double>(from.m_bits.val) + from_impl.translation) * from_impl.ratio) * to_impl.inv_ratio) - to_impl.translation);
                from.m_bits.impl_unit = to.m_bits.impl_unit;
            }
            else {
                auto& A1 = abbreviation(from);
                auto& A2 = abbreviation(to);
                throw std::runtime_error(GL::string("Normal arithmetic failed due to incompatible non-scalar value: '" + A1 + "' and '" + A2 + "'").to_string());
            }
            return from;
        };
        static float fwrap(float kX, float min_bound, float max_bound) {
            if (min_bound > max_bound) {
                std::swap(min_bound, max_bound); // Ensure min_bound is always less than or equal to max_bound
            }

            auto range = max_bound - min_bound;
            if (range == 0) { // Handle cases where the range is zero (e.g., min == max)
                return min_bound;
            }

            if (kX == min_bound) return kX;
            if (kX == max_bound) return kX;

            auto wrapped_value = std::fmod(kX - min_bound, range);

            // Adjust for negative results from fmod, ensuring the result is within [min_bound, max_bound)
            if (wrapped_value < 0) {
                wrapped_value += range;
            }

            return wrapped_value + min_bound;
        };
        static bool same_si_units(package const& LHS, package const& RHS) noexcept {
            return LHS.m_bits.si_unit == RHS.m_bits.si_unit;
        };
        static bool identical_units(package const& LHS, package const& RHS) noexcept {
            return LHS.m_bits2.unit_hash == RHS.m_bits2.unit_hash;
        };
        static bool normal_arithmetic_okay(package const& LHS, package const& RHS) noexcept {
            if ((LHS.m_bits.si_unit == 0) || (RHS.m_bits.si_unit == 0)) return true;
            if (same_si_units(LHS, RHS)) return true;
            return false;
        };
        static bool unary_arithmetic_okay(package const& LHS, package const& RHS) noexcept {
            if (RHS.m_bits.si_unit == 0) return true;
            if (same_si_units(LHS, RHS)) return true;
            return false;
        };
        static void confirm_normal_arithmetic(package const& LHS, package const& RHS) {
            if (!normal_arithmetic_okay(LHS, RHS)) {
                auto& A1 = abbreviation(LHS);
                auto& A2 = abbreviation(RHS);
                throw std::runtime_error(GL::string("Normal arithmetic failed due to incompatible non-scalar value: '" + A1 + "' and '" + A2 + "'").to_string());
            }
        };
        static void confirm_unary_arithmetic(package const& LHS, package const& RHS) {
            if (!unary_arithmetic_okay(LHS, RHS)) {
                auto& A1 = abbreviation(LHS);
                auto& A2 = abbreviation(RHS);
                throw std::runtime_error(GL::string("Unary (in-place or self-modifying) arithmetic failed due to incompatible non-scalar value: '" + A1 + "' and '" + A2 + "'").to_string());
            }
        };
        static void confirm_is_scalar(package const& LHS) {
            if (LHS.m_bits.si_unit != 0) {
                auto& A1 = abbreviation(LHS);
                throw std::runtime_error(GL::string("Type must be scalar (was '" + A1 + "'").to_string());
            }
        };

        template <typename F> package Update(F const& update_func) {
            package Old, New;
            int fast_attempt = 0;
            while (true) {
                Old = load();
                New.m_n64 = Old.m_n64;
                New.m_bits.val = update_func(Old.m_bits.val);
                if (compare_exchange_p(Old, New)) {
                    return Old;
                }
                else if (++fast_attempt > 40) {
                    std::this_thread::yield();
                }
            }
        };
        template <typename F> package UpdatePackage(F const& update_func) {
            package Old;
            int fast_attempt = 0;
            while (true) {
                Old = load();
                if (compare_exchange_p(Old, update_func(Old))) {
                    return Old;
                }
                else if (++fast_attempt > 40) {
                    std::this_thread::yield();
                }
            }
        };

        template<typename Func> static bool do_comparison(Func const& toDo, value const& A, value const& V) noexcept {
            auto LHS = A.packed;
            auto RHS = V.packed;

            if (identical_units(LHS, RHS)) {
                return toDo(LHS.m_bits.val, RHS.m_bits.val);
            }
            else if (same_si_units(LHS, RHS)) {
                return toDo(LHS.m_bits.val, cast(RHS, LHS).m_bits.val);
            }
            else {
                return toDo(LHS.m_bits.val, RHS.m_bits.val);
            }
        };
        template<typename Func> static void atomic_add_or_sub(Func const& toDo, value& lhs, value const& rhs) {
            auto RHS = rhs.load();
            lhs.UpdatePackage([&](package Old) -> package {
                confirm_unary_arithmetic(Old, RHS);

                if (Old.m_bits2.unit_hash == RHS.m_bits2.unit_hash) {
                    toDo(Old.m_bits.val, RHS.m_bits.val);
                }
                else if (Old.m_bits.si_unit == RHS.m_bits.si_unit) {
                    auto& rhs_impl = impl(RHS);
                    auto& lhs_impl = impl(Old);
                    toDo(Old.m_bits.val, static_cast<float>((((static_cast<double>(RHS.m_bits.val) + rhs_impl.translation) * rhs_impl.ratio) * lhs_impl.inv_ratio ) - lhs_impl.translation));
                }
                else if (RHS.m_bits.si_unit == 0) {
                    toDo(Old.m_bits.val, RHS.m_bits.val);
                }
                else /*if (LHS.m_bits.si_unit == 0)*/ {
                    Old = cast(Old, RHS);
                    toDo(Old.m_bits.val, RHS.m_bits.val);
                }
                return Old;
            });
        };
        template<typename Func> static void ST_add_or_sub(Func const& toDo, value& lhs, value const& rhs) {
            auto RHS = rhs.load();
            auto& LHS = lhs.packed;

            confirm_unary_arithmetic(LHS, RHS);

            if (LHS.m_bits2.unit_hash == RHS.m_bits2.unit_hash) {
                toDo(LHS.m_bits.val, RHS.m_bits.val);
            }
            else if (LHS.m_bits.si_unit == RHS.m_bits.si_unit) {
                auto& rhs_impl = impl(RHS);
                auto& lhs_impl = impl(LHS);
                toDo(LHS.m_bits.val, static_cast<float>((((static_cast<double>(RHS.m_bits.val) + rhs_impl.translation) * rhs_impl.ratio) * lhs_impl.inv_ratio) - lhs_impl.translation));
            }
            else if (RHS.m_bits.si_unit == 0) {
                toDo(LHS.m_bits.val, RHS.m_bits.val);
            }
            else /*if (LHS.m_bits.si_unit == 0)*/ {
                LHS = cast(LHS, RHS);
                toDo(LHS.m_bits.val, RHS.m_bits.val);
            }
        };

        template<typename LHS, typename RHS, typename Func> static bool do_comparison_partial_constexpr(Func const& toDo, package const& A, package const& V) noexcept {
            if constexpr (identical_units_constexpr<LHS,RHS>()) 
                return toDo(A.m_bits.val, V.m_bits.val);            
            else if constexpr (same_si_units_constexpr<LHS, RHS>()) 
                return toDo(A.m_bits.val, cast_partial_constexpr<RHS, LHS>(V).m_bits.val);            
            else 
                return toDo(A.m_bits.val, V.m_bits.val);            
        };
        template <typename LHS, typename RHS, bool multiplication = true> static constexpr package compound_units_partial_constexpr(package lhs, package rhs);
        template <typename LHS, typename RHS, bool addition = true> static constexpr package add_units_partial_constexpr(package lhs, package rhs) {
            if constexpr (unary_arithmetic_okay_constexpr<LHS, RHS>()) {
                (void)confirm_unary_arithmetic_constexpr<LHS, RHS>();
                if constexpr (identical_units_constexpr<LHS, RHS>()) {
                    if constexpr (addition)
                        return package(package::bitset2{ lhs.m_bits2.unit_hash, lhs.m_bits2.val + rhs.m_bits2.val });
                    else 
                        return package(package::bitset2{ lhs.m_bits2.unit_hash, lhs.m_bits2.val - rhs.m_bits2.val });
                }
                else if constexpr (same_si_units_constexpr<LHS, RHS>()) {
                    if constexpr (addition) {
                        if constexpr (RHS::conversion_translation == 0 && LHS::conversion_translation == 0) {
                            constexpr auto premult = RHS::conversion_ratio * LHS::inverted_conversion_ratio;
                            if constexpr (premult == 1)
                                return package(package::bitset2{ lhs.m_bits2.unit_hash, lhs.m_bits2.val + rhs.m_bits2.val });
                            else 
                                return package(package::bitset2{ lhs.m_bits2.unit_hash, lhs.m_bits2.val + static_cast<float>(static_cast<double>(rhs.m_bits2.val) * premult) });
                        }
                        else {
                            constexpr auto premult = RHS::conversion_ratio * LHS::inverted_conversion_ratio;
                            constexpr auto premad = RHS::conversion_translation * premult - LHS::conversion_translation;
                            if constexpr (premad == 0) {
                                if constexpr (premult == 1) 
                                    return package(package::bitset2{ lhs.m_bits2.unit_hash, lhs.m_bits2.val + rhs.m_bits2.val });
                                else 
                                    return package(package::bitset2{ lhs.m_bits2.unit_hash, lhs.m_bits2.val + static_cast<float>(static_cast<double>(rhs.m_bits2.val) * premult) });
                            }
                            else {
                                if constexpr (premult == 1) 
                                    return package(package::bitset2{ lhs.m_bits2.unit_hash, lhs.m_bits2.val + static_cast<float>(static_cast<double>(rhs.m_bits2.val) + premad) });
                                else 
                                    return package(package::bitset2{ lhs.m_bits2.unit_hash, lhs.m_bits2.val + static_cast<float>((static_cast<double>(rhs.m_bits2.val) * premult) + premad) });
                            }                            
                        }
                    }
                    else {
                        if constexpr (RHS::conversion_translation == 0 && LHS::conversion_translation == 0) {
                            constexpr auto premult = RHS::conversion_ratio * LHS::inverted_conversion_ratio;
                            if constexpr (premult == 1) {
                                return package(package::bitset2{ lhs.m_bits2.unit_hash, lhs.m_bits2.val - rhs.m_bits2.val });
                            }
                            else {
                                return package(package::bitset2{ lhs.m_bits2.unit_hash, lhs.m_bits2.val - static_cast<float>(static_cast<double>(rhs.m_bits2.val) * premult) });
                            }
                        }
                        else {
                            constexpr auto premult = RHS::conversion_ratio * LHS::inverted_conversion_ratio;
                            constexpr auto premad = RHS::conversion_translation * premult - LHS::conversion_translation;
                            if constexpr (premad == 0) {
                                if constexpr (premult == 1)
                                    return package(package::bitset2{ lhs.m_bits2.unit_hash, lhs.m_bits2.val - rhs.m_bits2.val });
                                else
                                    return package(package::bitset2{ lhs.m_bits2.unit_hash, lhs.m_bits2.val - static_cast<float>(static_cast<double>(rhs.m_bits2.val) * premult) });
                            }
                            else {
                                if constexpr (premult == 1)
                                    return package(package::bitset2{ lhs.m_bits2.unit_hash, lhs.m_bits2.val - static_cast<float>(static_cast<double>(rhs.m_bits2.val) + premad) });
                                else
                                    return package(package::bitset2{ lhs.m_bits2.unit_hash, lhs.m_bits2.val - static_cast<float>((static_cast<double>(rhs.m_bits2.val) * premult) + premad) });
                            }
                        }
                    }
                }
                else if constexpr (is_scalar_constexpr<RHS>()) {
                    if constexpr (addition)
                        return package(package::bitset2{ lhs.m_bits2.unit_hash, lhs.m_bits2.val + rhs.m_bits2.val });
                    else
                        return package(package::bitset2{ lhs.m_bits2.unit_hash, lhs.m_bits2.val - rhs.m_bits2.val });
                }
                else {
                    if constexpr (addition)
                        return package(package::bitset2{ lhs.m_bits2.unit_hash, lhs.m_bits2.val + cast_partial_constexpr<RHS, LHS>(rhs, lhs).m_bits2.val });
                    else
                        return package(package::bitset2{ lhs.m_bits2.unit_hash, lhs.m_bits2.val - cast_partial_constexpr<RHS, LHS>(rhs, lhs).m_bits2.val });
                }
            }
            else {
                (void)confirm_unary_arithmetic_constexpr<LHS, RHS>();
                throw std::runtime_error("Critical error");
            }
        };

        template <bool multiplication = true> static package compound_units(package lhs, package rhs) {
            static thread_local fixed_map< uint32_t, impl_unit*, 8> impl_unit_type_cache(+[](uint32_t const& hash) __declspec(noinline) -> impl_unit* {
                GL::value::package pkg{ GL::value::package::bitset2{ hash, 0.0f } };
                auto& out = get_si_unit(pkg.m_bits.si_unit).implimented_units[pkg.m_bits.impl_unit];
                //if (std::memcmp(&out.hash, &pkg.m_bits.impl_unit, sizeof(uint16_t)) != 0) {
                //    std::cout << "STOP HERE " << __LINE__ << std::endl;;
                //}
                return &out;
            });
            struct impl_search_cache_wrap {
                si_unit* si_unit;
                double desired_ratio;
                double if_fail_search_ratio;
                __forceinline bool operator==(impl_search_cache_wrap const& rhs) const noexcept {
                    return (si_unit == rhs.si_unit) &
                        (desired_ratio == rhs.desired_ratio) &
                        (if_fail_search_ratio == rhs.if_fail_search_ratio);
                    // return std::memcmp(this, &rhs, sizeof(*this)) == 0;
                };
            };
            static thread_local fixed_map< impl_search_cache_wrap, impl_unit*, 8> impl_search_cache(+[](impl_search_cache_wrap const& hash) __declspec(noinline) -> impl_unit* {
                auto& new_si_units = *hash.si_unit;
                impl_unit* _impl_unit = new_si_units.try_get_impl_unit(hash.desired_ratio);
                if (!_impl_unit) _impl_unit = new_si_units.try_get_nearest_impl_unit(hash.if_fail_search_ratio);
                return _impl_unit;
            });

            bool rhs_is_scalar = is_scalar(rhs);

            // early-exit if the RHS is a scalar, which will not change the units of the LHS
            if (rhs_is_scalar) {
                if constexpr (multiplication) {
                    lhs.m_bits.val *= rhs.m_bits.val;
                    return std::move(lhs);
                }
                else {
                    lhs.m_bits.val /= rhs.m_bits.val;
                    return std::move(lhs);
                }
            }

            // RHS is not a scalar, so the result could become one.
            struct new_si_wrap {
                uint16_t lhs_unit_hash;
                uint16_t rhs_unit_hash;
                __forceinline bool operator==(new_si_wrap const& rhs) const noexcept {
                    return (lhs_unit_hash == rhs.lhs_unit_hash) && (rhs_unit_hash == rhs.rhs_unit_hash);
                };
            };
            if constexpr (multiplication) {
                static thread_local fixed_map< new_si_wrap, si_unit*, 8> new_si_cache(+[](new_si_wrap const& hash) __declspec(noinline) -> si_unit* {
                    auto& lhs_si_units = get_si_unit(hash.lhs_unit_hash);
                    auto& rhs_si_units = get_si_unit(hash.rhs_unit_hash);
                    si_unit& new_si_units = get_si_unit(
                        lhs_si_units.METERS + rhs_si_units.METERS
                        , lhs_si_units.KILOGRAMS + rhs_si_units.KILOGRAMS
                        , lhs_si_units.SECONDS + rhs_si_units.SECONDS
                        , lhs_si_units.AMPERES + rhs_si_units.AMPERES
                        , lhs_si_units.CELSIUS + rhs_si_units.CELSIUS
                        , lhs_si_units.RADIANS + rhs_si_units.RADIANS
                    );
                    return &new_si_units;
                });
                si_unit& new_si_units = *new_si_cache[new_si_wrap{ lhs.m_bits.si_unit, rhs.m_bits.si_unit }];
                auto& lhs_impl = *impl_unit_type_cache[lhs.m_bits2.unit_hash];
                auto& rhs_impl = *impl_unit_type_cache[rhs.m_bits2.unit_hash];
                double desired_ratio = (lhs_impl.translation + lhs_impl.ratio) * (rhs_impl.translation + rhs_impl.ratio);
                double if_fail_search_ratio = ((static_cast<double>(lhs.m_bits.val) + lhs_impl.translation) * lhs_impl.ratio) * ((static_cast<double>(rhs.m_bits.val) + rhs_impl.translation) * rhs_impl.ratio);
                impl_unit*& _impl_unit = impl_search_cache[impl_search_cache_wrap{ &new_si_units, desired_ratio, if_fail_search_ratio}];
                if (_impl_unit) {
                    // found or found nearby
                    return package{ package::bitset{ 
                        new_si_units.hash,
                        _impl_unit->hash, 
                        static_cast<float>(((((static_cast<double>(lhs.m_bits.val) + lhs_impl.translation) * lhs_impl.ratio) * ((static_cast<double>(rhs.m_bits.val) + rhs_impl.translation) * rhs_impl.ratio)) * _impl_unit->inv_ratio) - _impl_unit->translation) 
                    } };
                }
                else {
                    // create new?
                    GL::string abbrev{
                        "(" + get_default_abbreviation(new_si_units.METERS, new_si_units.KILOGRAMS, new_si_units.SECONDS, new_si_units.AMPERES, new_si_units.CELSIUS, new_si_units.RADIANS) + ")*" + NumStr(desired_ratio)
                    };
                    impl_unit& new_impl_unit =
                        new_si_units.get_impl_unit(desired_ratio, abbrev, abbrev);
                    _impl_unit =
                        &new_impl_unit;
                    return package{ package::bitset{ 
                        new_si_units.hash,
                        new_impl_unit.hash,
                        static_cast<float>(((((static_cast<double>(lhs.m_bits.val) + lhs_impl.translation)* lhs_impl.ratio) * ((static_cast<double>(rhs.m_bits.val) + rhs_impl.translation)* rhs_impl.ratio)) * new_impl_unit.inv_ratio) - new_impl_unit.translation)
                    } };
                }
            }
            else {
                static thread_local fixed_map< new_si_wrap, si_unit*, 8> new_si_cache(+[](new_si_wrap const& hash) -> si_unit* {
                    auto& lhs_si_units = get_si_unit(hash.lhs_unit_hash);
                    auto& rhs_si_units = get_si_unit(hash.rhs_unit_hash);
                    auto& new_si_units = get_si_unit(
                        lhs_si_units.METERS - rhs_si_units.METERS
                        , lhs_si_units.KILOGRAMS - rhs_si_units.KILOGRAMS
                        , lhs_si_units.SECONDS - rhs_si_units.SECONDS
                        , lhs_si_units.AMPERES - rhs_si_units.AMPERES
                        , lhs_si_units.CELSIUS - rhs_si_units.CELSIUS
                        , lhs_si_units.RADIANS - rhs_si_units.RADIANS
                    );
                    return &new_si_units;
                });
                si_unit& new_si_units = *new_si_cache[new_si_wrap{ lhs.m_bits.si_unit, rhs.m_bits.si_unit }];
                auto& lhs_impl = *impl_unit_type_cache[lhs.m_bits2.unit_hash];
                auto& rhs_impl = *impl_unit_type_cache[rhs.m_bits2.unit_hash];
                double desired_ratio = (lhs_impl.translation + lhs_impl.ratio) / (rhs_impl.translation + rhs_impl.ratio);
                double if_fail_search_ratio = ((static_cast<double>(lhs.m_bits.val) + lhs_impl.translation) * lhs_impl.ratio) / ((static_cast<double>(rhs.m_bits.val) + rhs_impl.translation) * rhs_impl.ratio);
                impl_unit*& _impl_unit = impl_search_cache[impl_search_cache_wrap{ &new_si_units, desired_ratio, if_fail_search_ratio }];
                if (_impl_unit) { // found or found nearby                    
                    return package{ package::bitset{
                        new_si_units.hash,
                        _impl_unit->hash,
                        static_cast<float>(((((static_cast<double>(lhs.m_bits.val) + lhs_impl.translation) * lhs_impl.ratio) / ((static_cast<double>(rhs.m_bits.val) + rhs_impl.translation) * rhs_impl.ratio)) * _impl_unit->inv_ratio) - _impl_unit->translation)
                    } };
                }
                else {
                    // create new?
                    GL::string abbrev{
                        "(" + get_default_abbreviation(new_si_units.METERS, new_si_units.KILOGRAMS, new_si_units.SECONDS, new_si_units.AMPERES, new_si_units.CELSIUS, new_si_units.RADIANS) + ")*" + NumStr(desired_ratio)
                    };
                    auto& new_impl_unit = 
                        new_si_units.get_impl_unit(desired_ratio, abbrev, abbrev);
                    _impl_unit =
                        &new_impl_unit;
                    return package{ package::bitset{ 
                        new_si_units.hash,
                        new_impl_unit.hash,
                        static_cast<float>(((((static_cast<double>(lhs.m_bits.val) + lhs_impl.translation)* lhs_impl.ratio) / ((static_cast<double>(rhs.m_bits.val) + rhs_impl.translation)* rhs_impl.ratio)) * new_impl_unit.inv_ratio) - new_impl_unit.translation)
                    } };
                }
            }
        };
        static package multiply_units(package lhs, double rhs) {
            if (rhs == 1.0) return lhs;            
            else {
                bool lhs_is_scalar = is_scalar(lhs);
                // early-exit if the LHS is a scalar
                if (lhs_is_scalar) {
                    lhs.m_bits.val = static_cast<float>(std::pow(static_cast<double>(lhs.m_bits.val), rhs));
                    return lhs;
                }

                // RHS is not a scalar, so the result could become one.
                auto& lhs_si_units = get_si_unit(lhs.m_bits.si_unit);
                auto& new_si_units = get_si_unit(
                    lhs_si_units.METERS * rhs
                    , lhs_si_units.KILOGRAMS * rhs
                    , lhs_si_units.SECONDS * rhs
                    , lhs_si_units.AMPERES * rhs
                    , lhs_si_units.CELSIUS * rhs
                    , lhs_si_units.RADIANS * rhs
                );
                auto& lhs_impl = lhs_si_units.implimented_units.operator[](lhs.m_bits.impl_unit);
                //if (std::memcmp(&lhs_impl.hash, &lhs.m_bits.impl_unit, sizeof(uint16_t)) != 0) {
                //    std::cout << "STOP HERE " << __LINE__ << std::endl;;
                //}
                double desired_ratio = std::pow(lhs_impl.translation + lhs_impl.ratio, rhs);
                if (auto* _impl_unit = new_si_units.try_get_nearest_impl_unit(desired_ratio)) {
                    // found or found nearby
                    return package{ package::bitset{
                        new_si_units.hash,
                        _impl_unit->hash,
                        static_cast<float>((std::pow((static_cast<double>(lhs.m_bits.val) + lhs_impl.translation) * lhs_impl.ratio, rhs) * _impl_unit->inv_ratio) - _impl_unit->translation)
                    } };
                }
                else {
                    // create new?
                    GL::string abbrev{
                        "(" + get_default_abbreviation(new_si_units.METERS, new_si_units.KILOGRAMS, new_si_units.SECONDS, new_si_units.AMPERES, new_si_units.CELSIUS, new_si_units.RADIANS) + ")*" + NumStr(desired_ratio)
                    };
                    auto& new_impl_unit =
                        new_si_units.get_impl_unit(desired_ratio, abbrev, abbrev);
                    return package{ package::bitset{
                        new_si_units.hash,
                        new_impl_unit.hash,
                        static_cast<float>((std::pow((static_cast<double>(lhs.m_bits.val) + lhs_impl.translation) * lhs_impl.ratio, rhs) * new_impl_unit.inv_ratio) - new_impl_unit.translation)
                    } };
                }
            }
        };

    public:
        constexpr package load() const {
            return packed;
        };
    protected:
        __forceinline void store(package const& data) {
            GL::interlocked::exchange(packed.m_n64, data.m_n64);
        };
        __forceinline void store(package&& data) {
            GL::interlocked::exchange(packed.m_n64, std::move(data.m_n64));
        };
        __forceinline package exchange(package const& data) {
            package out;
            out.m_n64 = GL::interlocked::exchange(packed.m_n64, data.m_n64);
            return out;
        };
        __forceinline package exchange(package&& data) {
            package out;
            out.m_n64 = GL::interlocked::exchange(packed.m_n64, std::move(data.m_n64));
            return out;
        };
        __forceinline bool compare_exchange_p(package const& expected, package const& newValue) {
            return GL::interlocked::compare_exchange(packed.m_n64, expected.m_n64, newValue.m_n64);
        };
        __forceinline bool compare_exchange_p(package const& expected, package&& newValue) {
            return GL::interlocked::compare_exchange(packed.m_n64, expected.m_n64, std::move(newValue.m_n64));
        };

    public:
        // explicit value(package const& from) : packed(from) {};
        constexpr explicit value(package from) : packed(from) {};
        constexpr explicit value(uint32_t unit_hash, float v) : packed{ package::bitset2{ unit_hash, v } } {};
    protected:
        void TrySetTo(value const& RHS) {
            if (this == &RHS) return;

            auto rhs = RHS.load();
            UpdatePackage([&](package lhs) -> package {
                if (is_scalar(lhs) || identical_units(lhs, rhs)) {
                    return rhs;
                }
                else if (is_scalar(rhs)) {
                    lhs.m_bits.val = rhs.m_bits.val;
                    return lhs;
                }
                else if (same_si_units(lhs, rhs)) {
                    auto& rhs_impl = impl(rhs);
                    auto& lhs_impl = impl(lhs);
                    lhs.m_bits.val = static_cast<float>((((static_cast<double>(rhs.m_bits.val) + rhs_impl.translation) * rhs_impl.ratio) / lhs_impl.ratio) - lhs_impl.translation);
                    return lhs;
                }
                else { // incoming unit AND this unit are different non-scalars of different categories. No exchange is reasonable. 
                    auto& A1 = abbreviation(lhs);
                    auto& A2 = abbreviation(rhs);
                    throw std::runtime_error(GL::string("Assignment(=) failed due to incompatible non-scalar value: '" + A1 + "' and '" + A2 + "'").to_string());
                }
            });
        };
    public:
        template <typename To, typename From> static void TrySetTo(To& LHS, From const& RHS) {
            if (&LHS == &RHS) return;
            auto rhs = RHS.load();
            if constexpr (std::is_same_v<GL::value, From> || std::is_same_v<GL::value, To>) {                
                LHS.UpdatePackage([&](package lhs) -> package {
                    if (is_scalar(lhs) || identical_units(lhs, rhs)) {
                        return rhs;
                    }
                    else if (is_scalar(rhs)) {
                        lhs.m_bits.val = rhs.m_bits.val;
                        return lhs;
                    }
                    else if (same_si_units(lhs, rhs)) {
                        auto& rhs_impl = impl(rhs);
                        auto& lhs_impl = impl(lhs);
                        lhs.m_bits.val = static_cast<float>((((static_cast<double>(rhs.m_bits.val) + rhs_impl.translation) * rhs_impl.ratio) * lhs_impl.inv_ratio) - lhs_impl.translation);
                        return lhs;
                    }
                    else { // incoming unit AND this unit are different non-scalars of different categories. No exchange is reasonable. 
                        auto& A1 = abbreviation(lhs);
                        auto& A2 = abbreviation(rhs);
                        throw std::runtime_error(GL::string("Assignment(=) failed due to incompatible non-scalar value: '" + A1 + "' and '" + A2 + "'").to_string());
                    }
                });
            }
            else {
                // precompiled derived types, e.g. foot, meter, etc.
                LHS.UpdatePackage([&](package lhs) -> package {
                    if constexpr (is_scalar_constexpr<To>() || identical_units_constexpr<To,From>()) {
                        return rhs;
                    }
                    else if constexpr (is_scalar_constexpr<From>()) {
                        lhs.m_bits.val = rhs.m_bits.val;
                        return lhs;
                    }
                    else if constexpr (same_si_units_constexpr<To, From>()) {
                        static constexpr float mult_factor = (float)(From::conversion_ratio * To::inverted_conversion_ratio);
                        static constexpr float add_factor = (float)(((From::conversion_ratio * To::inverted_conversion_ratio) * From::conversion_translation) - To::conversion_translation);
                        lhs.m_bits.val = rhs.m_bits.val * mult_factor + add_factor;
                        return lhs;
                    }
                    else { // incoming unit AND this unit are different non-scalars of different categories. No exchange is reasonable. 
                        static_assert(false, "Assignment(=) failed due to incompatible non-scalar value");
                    }
                });
            }
        };
        
        template <typename To, typename From> static constexpr GL::value::package ConstructPackage(GL::value::package rhs) {
            if constexpr (std::is_same_v<GL::value, From>) {
                GL::value::package lhs{ GL::value::package::bitset2 { To::unit_hash, 0.0f } };
                if (identical_units(lhs, rhs)) {
                    return rhs;
                }
                else if (is_scalar(lhs) || is_scalar(rhs)) {
                    return GL::value::package(GL::value::package::bitset2{ To::unit_hash, rhs.m_bits.val });
                }
                else if (same_si_units(lhs, rhs)) {
                    auto& rhs_impl = impl(rhs);
                    return GL::value::package(GL::value::package::bitset2{ To::unit_hash, static_cast<float>((((static_cast<double>(rhs.m_bits.val) + rhs_impl.translation) * rhs_impl.ratio) * To::inverted_conversion_ratio) - To::conversion_translation) });
                }
                else { // incoming unit AND this unit are different non-scalars of different categories. No exchange is reasonable. 
                    auto& A1 = abbreviation(lhs);
                    auto& A2 = abbreviation(rhs);
                    auto err_str = GL::string("Construction(...) failed due to incompatible non-scalar value: '" + A1 + "' and '" + A2 + "'").to_string();
                    throw std::runtime_error(err_str);
                }
            }
            else {
                if constexpr (!identical_units_constexpr<To, From>() && is_scalar_constexpr<To>())
                    static_assert(false, "Casting from typed value (e.g. 'foot') to scalar value (e.g. 'unitless'). Cast to 'float' first to be explicit with intent.\n");

                return cast_partial_constexpr<From, To>(rhs);

                //// precompiled derived types, e.g. foot, meter, etc.
                //if constexpr (is_scalar_constexpr<To>() || identical_units_constexpr<To, From>()) {
                //    return GL::value::package(rhs);
                //}
                //else if constexpr (is_scalar_constexpr<From>()) {
                //    return GL::value::package( GL::value::package::bitset2{ To::unit_hash, rhs.m_bits2.val } );
                //}
                //else if constexpr (same_si_units_constexpr<To, From>()) {
                //    return GL::value::package(GL::value::package::bitset2{ To::unit_hash, rhs.m_bits2.val * (float)(From::conversion_ratio * To::inverted_conversion_ratio) + (float)(((From::conversion_ratio * To::inverted_conversion_ratio) * From::conversion_translation) - To::conversion_translation) });
                //}
                //else { // incoming unit AND this unit are different non-scalars of different categories. No exchange is reasonable. 
                //    static_assert(false, "Construction(...) failed due to incompatible non-scalar value");
                //}
            }
        };

        template <typename To, typename From> static void ConstructorSetTo(To& LHS, From const& RHS) {
            if constexpr (std::is_same_v<GL::value, From>) {
                auto rhs = RHS.load();
                auto& lhs = LHS.packed;
                if (is_scalar(lhs) || identical_units(lhs, rhs)) {
                    lhs.m_n64 = rhs.m_n64;
                }
                else if (is_scalar(rhs)) {
                    lhs.m_bits.val = rhs.m_bits.val;
                }
                else if (same_si_units(lhs, rhs)) {
                    auto& rhs_impl = impl(rhs);
                    auto& lhs_impl = impl(lhs);
                    lhs.m_bits.val = static_cast<float>((((static_cast<double>(rhs.m_bits.val) + rhs_impl.translation) * rhs_impl.ratio) * lhs_impl.inv_ratio) - lhs_impl.translation);
                }
                else { // incoming unit AND this unit are different non-scalars of different categories. No exchange is reasonable. 
                    auto& A1 = abbreviation(lhs);
                    auto& A2 = abbreviation(rhs);
                    auto err_str = GL::string("Construction(...) failed due to incompatible non-scalar value: '" + A1 + "' and '" + A2 + "'").to_string();
                    throw std::runtime_error(err_str);
                }
            }
            else {
                // precompiled derived types, e.g. foot, meter, etc.
                auto rhs = RHS.load();
                auto& lhs = LHS.packed;

                if constexpr (is_scalar_constexpr<To>() || identical_units_constexpr<To, From>()) {
                    lhs.m_n64 = rhs.m_n64;
                }
                else if constexpr (is_scalar_constexpr<From>()) {
                    lhs.m_bits.val = rhs.m_bits.val;
                }
                else if constexpr (same_si_units_constexpr<To, From>()) {
                    static constexpr float mult_factor = (float)(From::conversion_ratio * To::inverted_conversion_ratio);
                    static constexpr float add_factor = (float)(((From::conversion_ratio * To::inverted_conversion_ratio) * From::conversion_translation) - To::conversion_translation);
                    lhs.m_bits.val = rhs.m_bits.val * mult_factor + add_factor;
                }
                else { // incoming unit AND this unit are different non-scalars of different categories. No exchange is reasonable. 
                    static_assert(false, "Construction(...) failed due to incompatible non-scalar value");
                }
            }
        };

    public:      
        static 
            // const concurrency::concurrent_unordered_map<uint16_t, value::si_unit>& 
            const GL::epoch_map< value::si_unit, uint16_t>&
            all_known_unit_types();

        static const 
            // concurrency::concurrent_unordered_map<GL::string, GL::any>&
            GL::epoch_map< GL::any, GL::string>&
            abbreviations_to_type();

        value() : value(package{ package::bitset2{ 0ull, 0.0f } }) {};

        template<typename T, typename = std::enable_if_t<
            std::is_arithmetic_v<std::decay_t<T>> || 
            std::is_same_v<impl_unit, std::decay_t<T>> || 
            std::is_same_v<value, std::decay_t<T>> || 
            std::is_base_of_v<value::instantiated_unit_type_tag, std::decay_t<T>> || 
            std::is_base_of_v<value, std::decay_t<T>>
        >> value(T const& rhs) {
            if constexpr (std::is_arithmetic_v<std::decay_t<T>>) {
                packed = package{ package::bitset2{ 0ull, static_cast<float>(rhs) } }; 
            }
            else if constexpr (std::is_same_v<impl_unit, std::decay_t<T>>) {
                packed = rhs.default_bits;
            }
            else if constexpr (std::is_same_v<value, std::decay_t<T>>) {
                packed.m_n64 = rhs.packed.m_n64;
            }
            else if constexpr (std::is_base_of_v<value::instantiated_unit_type_tag, std::decay_t<T>>) {
                static GL::string name{
                    "(" + get_default_abbreviation(typename T::_category::unitType_m[0], typename T::_category::unitType_m[1], typename T::_category::unitType_m[2], typename T::_category::unitType_m[3], typename T::_category::unitType_m[4], typename T::_category::unitType_m[5]) + ")*" + NumStr(T::conversion_ratio)
                };
                static const auto* _pkg{
                    &GL::value::get_si_unit(T::base_hash).get_impl_unit(
                        T::conversion_ratio,
                        T::conversion_translation,
                        name,
                        name
                    )
                };
                static bool _added_to_base{
                    GL::type_of< T >().add_base(GL::type_of<GL::value>()) && GL::type_of< T >().try_update_name(
                        name // GL::string(std::string_view(typeid(T).name()))
                    )
                };
                packed.m_n64 = rhs.packed.m_n64;
            }
            else if constexpr (std::is_base_of_v<value, std::decay_t<T>>) {
                packed.m_n64 = rhs.packed.m_n64;
            }
            else {
                static_assert(false, "Not handled!");
            }
        };

        value& operator=(value const& RHS){
            TrySetTo(*this, RHS);
            return *this;
        };
        ~value() = default;

        __forceinline bool compare_exchange(value& expected, value&& newValue) {
            return compare_exchange_p(expected.packed, std::move(newValue.packed));
        };
        __forceinline bool compare_exchange(value& expected, value const& newValue) {
            return compare_exchange_p(expected.packed, newValue.packed);
        };

        explicit operator float() const {
            return this->packed.m_bits.val;
        };
        GL::string const& name() const {
            auto pkg = load();
            auto& SI_u = get_si_unit(pkg.m_bits.si_unit);
            if (auto f = SI_u.implimented_units.find(pkg.m_bits.impl_unit); f != SI_u.implimented_units.end()) {
                return f->second.name;
            }
            else {
                static GL::string temp;
                return temp;
            }
        };
        GL::string const& abbreviation() const {
            auto pkg = load();
            auto& SI_u = get_si_unit(pkg.m_bits.si_unit);
            if (auto f = SI_u.implimented_units.find(pkg.m_bits.impl_unit); f != SI_u.implimented_units.end()) {
                return f->second.abbreviation;
            }
            else {
                static GL::string temp;
                return temp;
            }            
        };
        bool is_scalar() const {
            auto pkg = load();
            return pkg.m_bits.si_unit == 0;
        };

        value& operator++() {
            Update([](float init) -> float { return init + 1; }); return *this;
        };
        value& operator--() {
            Update([](float init) -> float { return init - 1; });
            return *this;
        };
        value operator++(int) {
            return value{ Update([](float init) -> float { return init + 1; }) };
        };
        value operator--(int) {
            return value{ Update([](float init) -> float { return init - 1; }) };
        };
        value& operator+=(float rhs) {
            Update([&](float init) -> float { return init + rhs; });
            return *this;
        };
        value& operator-=(float rhs) {
            Update([&](float init) -> float { return init - rhs; });
            return *this;
        };
        value operator-() const {
            auto t = load();
            t.m_bits.val *= -1;
            return value(t);
        };
        value& operator+=(value const& rhs) {
            atomic_add_or_sub([](float& lhs, float const& rhs) {
                lhs += rhs;
            }, *this, rhs);
            return *this;
        };
        value& operator-=(value const& rhs) {
            atomic_add_or_sub([](float& lhs, float const& rhs) {
                lhs -= rhs;
            }, *this, rhs);
            return *this;
        };
        friend value operator+(value const& lhs, value const& rhs) {
            if (value::unary_arithmetic_okay(lhs.packed, rhs.packed)) {
                value LHS(lhs);
                ST_add_or_sub([](float& lhs, float const& rhs) {
                    lhs += rhs;
                }, LHS, rhs);
                return LHS;
            }
            else if (value::unary_arithmetic_okay(rhs.packed, lhs.packed)) {
                value RHS(rhs);
                ST_add_or_sub([](float& lhs, float const& rhs) {
                    lhs += rhs;
                }, RHS, lhs);
                return RHS;
            }
            else {
                value::confirm_unary_arithmetic(lhs.packed, rhs.packed);
                throw std::runtime_error("Critical error");
            }
        };
        friend value operator-(value const& lhs, value const& rhs) {
            if (value::unary_arithmetic_okay(lhs.packed, rhs.packed)) {
                value LHS(lhs);
                ST_add_or_sub([](float& lhs, float const& rhs) {
                    lhs -= rhs;
                }, LHS, rhs);
                return LHS;
            }
            else if (value::unary_arithmetic_okay(rhs.packed, lhs.packed)) {
                value LHS(rhs);
                LHS = lhs;
                ST_add_or_sub([](float& lhs, float const& rhs) {
                    lhs -= rhs;
                }, LHS, rhs);
                return LHS;
            }
            else {
                value::confirm_unary_arithmetic(lhs.packed, rhs.packed);
                throw std::runtime_error("Critical error");
            }
        };
        friend value operator*(value const& lhs, value const& rhs) {
            return value(compound_units< true >(lhs.packed, rhs.packed));
        };
        friend value operator/(value const& lhs, value const& rhs) {
            return value(compound_units< false >(lhs.packed, rhs.packed));
        };
        value& operator*=(value const& RHS) {
            auto rhs = RHS.load();
            this->UpdatePackage([&](package Old) -> package {
                if ((rhs.m_bits.si_unit == 0) || (Old.m_bits.si_unit == 0)) {
                    return compound_units< true >(Old, rhs);
                }
                else {
                    auto& A1 = abbreviation(Old);
                    auto& A2 = abbreviation(rhs);
                    throw std::runtime_error(GL::string("Unary (in-place or self-modifying) arithmetic failed due to incompatible non-scalar value: '" + A1 + "' and '" + A2 + "'").to_string());
                }
            });
            return *this;
        };
        value& operator/=(value const& RHS) {
            auto rhs = RHS.load();
            this->UpdatePackage([&](package Old) -> package {
                if ((rhs.m_bits.si_unit == 0) || (Old.m_bits.si_unit == 0)) {
                    return compound_units< false >(Old, rhs);
                }
                else {
                    auto& A1 = abbreviation(Old);
                    auto& A2 = abbreviation(rhs);
                    throw std::runtime_error(GL::string("Unary (in-place or self-modifying) arithmetic failed due to incompatible non-scalar value: '" + A1 + "' and '" + A2 + "'").to_string());
                }
            });
            return *this;
        };

        friend bool operator==(value const& A, value const& V) noexcept {
            return do_comparison([](float const& lhs, float const& rhs) -> bool { return std::abs(lhs - rhs) < 0.000001; }, A, V);
        };
        friend bool operator<(value const& A, value const& V) {
            return do_comparison([](float const& lhs, float const& rhs) -> bool { return lhs < rhs; }, A, V);
        };
        friend bool operator<=(value const& A, value const& V) {
            return do_comparison([](float const& lhs, float const& rhs) -> bool { return lhs <= rhs; }, A, V);
        };
        friend bool operator>(value const& A, value const& V) {
            return !operator<=(A, V);
        };
        friend bool operator>=(value const& A, value const& V) {
            return !operator<(A, V);
        };
        friend bool operator!=(value const& A, value const& V) noexcept {
            return !operator==(A, V);
        };
        GL::string to_string() const {
            auto pkg = packed;
            auto& abb = abbreviation(pkg);
            if (abb.empty()) {
                if (GL::value::is_scalar(pkg)) {
                    return NumStr(static_cast<double>(pkg.m_bits.val));
                }
                else {
                    throw std::runtime_error("Was unable to determine the appropriate abbreviation for the provided unit value");
                }
            }
            else {
                return (NumStr(static_cast<double>(pkg.m_bits.val)) + " " + abb).remove_leading_and_trailing_whitespace();
            }
        };
        friend std::ostream& operator<<(std::ostream& os, value const& obj) {
            os << obj.to_string();
            return os;
        };

        // Returns a new value multiplied by itself "V" times. (e.g. (3_m).pow(3) => 3_cu_m)
        value pow(value const& V) const {
            auto other = V.load();
            confirm_is_scalar(other);
            return value(multiply_units(this->load(), other.m_bits.val));
        };
        // updates the value by exponentiating the underlying value (e.g. (3_m).pow_value(3) => 9_m)
        value pow_value(value const& V) const {
            auto other = V.load();
            confirm_is_scalar(other);

            auto pkg = this->load();
            pkg.m_bits.val = std::pow(pkg.m_bits.val, other.m_bits.val);

            return value(pkg);
        };
        // pow(0.5)
        value sqrt() const {
            value::package copy = this->packed;
            if (copy.m_bits2.unit_hash == 0) {
                copy.m_bits.val = std::pow(copy.m_bits.val, 0.5f);
                return value(copy);
            }
            else {
                return value(multiply_units(std::move(copy), 0.5f));
            }
        };
        // return 1.0 / pow(0.5)
        value rsqrt() const {
            value::package copy = this->packed;
            if (copy.m_bits2.unit_hash == 0) {
                copy.m_bits.val = 1.0f / std::pow(copy.m_bits.val, 0.5f);
                return value(copy);
            }
            else {
                return 1.0f / value(multiply_units(std::move(copy), 0.5f));
            }
        };
        // return 1.0 / pow(0.5)
        value rsqrt_fast() const {
            value::package copy = this->packed;
            if (copy.m_bits2.unit_hash == 0) {
                if (copy.m_bits.val != 0) {
                    long i;
                    float y, r;
                    y = copy.m_bits.val * 0.5f;
                    i = *reinterpret_cast<long*>(&copy.m_bits.val);
                    i = 0x5f3759df - (i >> 1);
                    r = *reinterpret_cast<float*>(&i);
                    r = r * (1.5f - r * r * y);
                    return value(r);
                }
                else {
                    return value(1e30f);
                }
            }
            else {
                return 1.0 / value(multiply_units(std::move(copy), 0.5f));
            }
        };

        // Creates a copy of the value and floors (rounds to lower whole integer) the underlying value
        value floor() const {
            value out{ *this };
            out.packed.m_bits.val = std::floor(out.packed.m_bits.val);
            return out;
        };
        // Creates a copy of the value and ceilings (rounds to upper whole integer) the underlying value
        value ceiling() const {
            value out{ *this };
            out.packed.m_bits.val = std::ceil(out.packed.m_bits.val);
            return out;
        };
        // Calculates the absolute value
        value abs() const {
            value out{ *this };
            out.packed.m_bits.val = std::fabs(out.packed.m_bits.val);
            return out;
        };
        // clamp number to lower/upper bound
        value clamp(value const& min, value const& max) const {
            value V{ *this };
            auto lhs = min.cast(min.load(), V.packed);
            auto rhs = min.cast(max.load(), V.packed);
            if (V.packed.m_bits.val < lhs.m_bits.val) return value(package(lhs));
            if (V.packed.m_bits.val > rhs.m_bits.val) return value(package(rhs));
            return V;
        };
        // round to nearest number, as denoted by the magnitude. 
        value round(float magnitude = 1.0f) const {
            value V{ *this };
            V.packed.m_bits.val = std::floor((V.packed.m_bits.val / magnitude) + 0.5f) * magnitude;
            return V;
        };
        // return max(this, b);
        value max(const value& b) const {
            value V{ *this };
            auto lhs = b.cast(b.load(), V.packed);
            if (V.packed.m_bits.val < lhs.m_bits.val) return value(package(lhs));
            return V;
        };
        // return min(this, b);
        value min(const value& b) const {
            value V{ *this };
            auto lhs = b.cast(b.load(), V.packed);
            if (V.packed.m_bits.val > lhs.m_bits.val) return value(package(lhs));
            return V;
        };
        // directly access the current floating-point value, stored in the current unit expression. Should only modify in single-threaded fashion using this accessor. 
        float& unsafe_get() {
            return packed.m_bits.val;
        };
        // directly access the current floating-point value, stored in the current unit expression. Should only modify in single-threaded fashion using this accessor. 
        const float& unsafe_get() const {
            return packed.m_bits.val;
        };
        // return the log2 of this value. Returns unitless. 
        float log2() const {
            value out{ *this };
            out.packed.m_bits2.unit_hash = 0;
            out.packed.m_bits2.val = std::log2(out.packed.m_bits2.val);
            return (float)out;
        };
        // return the log10 of this value. Returns unitless. 
        float log10() const {
            value out{ *this };
            out.packed.m_bits2.unit_hash = 0;
            out.packed.m_bits2.val = std::log10(out.packed.m_bits2.val);
            return (float)out;
        };
        // return the log of this value. Returns unitless. 
        float log() const {
            value out{ *this };
            out.packed.m_bits2.unit_hash = 0;
            out.packed.m_bits2.val = std::log(out.packed.m_bits2.val);
            return (float)out;
        };
        // Returns the natural logarithm of one plus x. For small magnitude values of x, logp1 may be more accurate than log(1 + x).
        float log1p() const {
            value out{ *this };
            out.packed.m_bits2.unit_hash = 0;
            out.packed.m_bits2.val = std::log1p(out.packed.m_bits2.val);
            return (float)out;
        };
        // return the exp of this value. Returns unitless. 
        float exp() const {
            value out{ *this };
            out.packed.m_bits2.unit_hash = 0;
            out.packed.m_bits2.val = std::exp(out.packed.m_bits2.val);
            return (float)out;
        };
        // Returns the base-2 exponential function of x, which is 2 raised to the power x: 2^x.
        float exp2() const {
            value out{ *this };
            out.packed.m_bits2.unit_hash = 0;
            out.packed.m_bits2.val = std::exp2(out.packed.m_bits2.val);
            return (float)out;
        };
        // Returns e raised to the power x minus one: e^x-1. For small magnitude values of x, expm1 may be more accurate than exp(x) - 1.
        float expm1() const {
            value out{ *this };
            out.packed.m_bits2.unit_hash = 0;
            out.packed.m_bits2.val = std::expm1(out.packed.m_bits2.val);
            return (float)out;
        };
        // return the scalar sign of this value (e.g. +1 or -1). Returns unitless. 
        float sign() const {
            value out{ *this };
            out.packed.m_bits2.unit_hash = 0;
            out.packed.m_bits2.val = (out.packed.m_bits2.val < 0.0f ? -1.0f : 1.0f);
            return (float)out;
        };
        // return the modulus (or remainder of division) of the current value with the provided divisor. Returns with the same units as originally used.
        value mod(value const& rhs) const {
            if (rhs.is_scalar()) {
                value out{ *this };
                out.packed.m_bits2.val = std::fmod(out.packed.m_bits2.val, (float)rhs);
                return out;
            }
            else {
                value out{ *this };
                out.packed.m_bits2.val = std::fmod(out.packed.m_bits2.val, (float)rhs);
                return out / (value(rhs) = 1.0f);
            }
        };
        value operator%(value const& rhs) const {
            return mod(rhs);
        };
        // wraps the number between [min, max]. Numbers larger than max or smaller than min wrap to the other side, and stay within that range. For example, (2).wrap(0, 1) returns 1, whereas (-1).wrap(-2,0) returns -1. 
        value wrap(value const& min_bound, value const& max_bound) const {
            auto this_copy = this->packed;      
            auto min_bound_copy = value::cast(min_bound.packed, this_copy);
            auto max_bound_copy = value::cast(max_bound.packed, this_copy);
            this_copy.m_bits.val = value::fwrap(this_copy.m_bits.val, min_bound_copy.m_bits.val, max_bound_copy.m_bits.val);
            return value(this_copy);
        };
        // returns the result of a linear transition from this value to the RHS value, based on the provided ratio (0 = 100% start, 1 = 100% end)
        value lerp(value const& to, float zero_to_one_ratio) const {
            auto this_copy = this->packed;
            auto to_copy = value::cast(to.packed, this_copy);
            this_copy.m_bits.val = std::fma(1.0f - zero_to_one_ratio, this_copy.m_bits.val, zero_to_one_ratio * to_copy.m_bits.val);
            return value(this_copy);
        };

#ifdef DECL_UNIT_LITERALS 
        // returns the sin(*this). This must be in radians or degrees. Returns unitless [-1, 1].
        scalar sin() const;
        // returns the sin(*this). This must be in radians or degrees. Returns unitless [-1, 1]. Less accurate than sin(), providing only about 5 decimal points of accuracy. 
        scalar sin_fast() const;
        // returns the cos(*this). This must be in radians or degrees. Returns unitless [-1, 1].
        scalar cos() const;
        // returns the tan(*this). This must be in radians or degrees. Returns unitless [-1, 1].
        scalar tan() const;
        // Returns the arc sine (inverse sine) of this, in radians. Will wrap this to be in the range [-1, 1].
        radian asin() const;
        // Returns the arc cosine (inverse sine) of this, in radians. Will wrap this to be in the range [-1, 1].
        radian acos() const;
        // Returns the arc tangent (inverse tangent) of this, in radians.
        radian atan() const;
#endif
    };
};

// std::to_string and std::hash and std::numeric_limits
namespace std {
    _NODISCARD inline std::string to_string(GL::value const& _Val) { // convert number to string
        return _Val.to_string().to_string();
    };
    template <> struct hash<GL::value> {
        std::size_t operator()(const GL::value& k) const {
            return std::hash<double>{}(static_cast<double>((float)k));
        };
    };    
    template<> class numeric_limits<GL::value> {
    public: 
        static constexpr double min() { return std::numeric_limits<float>::min(); } 
        static constexpr double max() { return std::numeric_limits<float>::max(); } 
        static constexpr double lowest() { return std::numeric_limits<float>::lowest(); } 
        static constexpr bool is_integer = std::numeric_limits<float>::is_integer; 
        static constexpr bool is_signed = std::numeric_limits<float>::is_signed;
    }; 
};

// LITERALS AND CONSTANTS
#ifdef DECL_UNIT_LITERALS 
namespace GL {
    template <typename T> __forceinline static constexpr double Conversion(double ratio_of) { return ratio_of * T::conversion_ratio; };
    __forceinline static constexpr double SQUARED(double X) { return X * X; };
    __forceinline static constexpr double CUBED(double X) { return X * X * X; };

    // 	DerivedUnitType(metric_ton, mass, mT, Conversion<megagram>(1.0), 0)

#define CalculateMetricPrefixV(metric) ((long double)std::metric::num / (long double)std::metric::den)
#define DerivedUnitList \
    DerivedUnitType(scalar, dimensionless, n, 1.0, 0) \
    DerivedUnitTypeWithMetricPrefixes(meter, length, m, 1.0, 0) \
    DerivedUnitTypeWithMetricPrefixes(second, time, s, 1.0, 0) \
	DerivedUnitTypeWithMetricPrefixes(gram, mass, g, 1.0 / 1000.0, 0) \
	DerivedUnitTypeWithMetricPrefixes(ampere, current, A, 1.0, 0) \
	DerivedUnitType(celsius, temperature, degC, 1.0, 0) \
    DerivedUnitType(radian, angle, rad, 1.0, 0) \
    DerivedUnitType(kelvin, temperature, degK, 1.0, -273.15) \
    DerivedUnitType(fahrenheit, temperature, degF, 5.0 / 9.0, -32.0) \
	DerivedUnitTypeWithMetricPrefixes(hertz, frequency, Hz, 1.0 / Conversion<second>(1.0), 0) \
	DerivedUnitType(meters_per_second, velocity, mps, Conversion<meter>(1.0) / Conversion<second>(1.0), 0) \
	DerivedUnitType(meters_per_second_squared, acceleration, mps_sq, Conversion<meter>(1.0) / (Conversion<second>(1.0) * Conversion<second>(1.0)), 0) \
	DerivedUnitTypeWithMetricPrefixes(newton, force, N, Conversion<kilogram>(1.0)* Conversion<meters_per_second_squared>(1.0), 0) \
	DerivedUnitTypeWithMetricPrefixes(pascals, pressure, Pa, 1.0, 0) \
	DerivedUnitType(coulomb, charge, C, 1.0, 0) \
	DerivedUnitTypeWithMetricPrefixes(watt, power, W, 1.0, 0) \
	DerivedUnitType(joule, energy, J, 1.0, 0) \
	DerivedUnitTypeWithMetricPrefixes(volt, voltage, V, 1.0, 0) \
	DerivedUnitTypeWithMetricPrefixes(ohm, impedance, Ohm, 1.0, 0) \
	DerivedUnitType(siemens, conductance, S, 1.0, 0) \
    DerivedUnitType(square_meter, area, sq_m, 1.0, 0) \
	DerivedUnitType(cubic_meter, volume, cu_m, 1.0, 0) \
	DerivedUnitType(gram_per_second, fillrate, gs, 1.0 / 1000.0, 0) \
	DerivedUnitType(cubic_meter_per_second, flowrate, cms, 1.0, 0) \
	DerivedUnitType(kilograms_per_cubic_meter, density, kg_per_cu_m, 1.0, 0) \
    DerivedUnitType(degree, angle, deg, Conversion<radian>(3.141592653589793238462643383279502884197169399375105820974944 / 180.0), 0) \
    DerivedUnitType(foot, length, ft, Conversion<meter>(381.0 / 1250.0), 0) \
	DerivedUnitType(inch, length, in, Conversion<foot>(1.0 / 12.0), 0) \
	DerivedUnitType(furlong, length, fur, Conversion<foot>(660), 0) \
	DerivedUnitType(mile, length, mi, Conversion<foot>(5280), 0) \
	DerivedUnitType(nautical_mile, length, nmi, Conversion<meter>(1852.0), 0) \
	DerivedUnitType(astronical_unit, length, au, Conversion<meter>(149597870700.0), 0) \
	DerivedUnitType(yard, length, yd, Conversion<foot>(3.0), 0) \
	DerivedUnitType(metric_ton, mass, t, Conversion<kilogram>(1000.0), 0) \
	DerivedUnitType(pound, mass, lb, Conversion<kilogram>(45359237.0 / 100000000.0), 0) \
	DerivedUnitType(long_ton, mass, ln_t, Conversion<pound>(2240.0), 0) \
	DerivedUnitType(short_ton, mass, sh_t, Conversion<pound>(2000.0), 0) \
	DerivedUnitType(stone, mass, st, Conversion<pound>(14.0), 0) \
	DerivedUnitType(ounce, mass, oz, Conversion<pound>(1.0 / 16.0), 0) \
	DerivedUnitType(carat, mass, ct, Conversion<milligram>(200.0), 0) \
	DerivedUnitType(slug, mass, slug, Conversion<kilogram>(145939029.0 / 10000000.0), 0) \
	DerivedUnitType(minute, time, min, Conversion<second>(60.0), 0) \
	DerivedUnitType(hour, time, hr, Conversion<minute>(60.0), 0) \
	DerivedUnitType(day, time, d, Conversion<hour>(24.0), 0) \
	DerivedUnitType(week, time, wk, Conversion<day>(7.0), 0) \
	DerivedUnitType(year, time, yr, Conversion<day>(365.2425), 0) /* includes additional day for every 4 years */ \
	DerivedUnitType(month, time, mnth, Conversion<year>(1.0 / 12.0), 0) \
	DerivedUnitType(julian_year, time, a_j, Conversion<second>(31557600.0), 0) \
	DerivedUnitType(gregorian_year, time, a_g, Conversion<second>(31556952.0), 0) \
	DerivedUnitType(feet_per_second, velocity, fps, Conversion<foot>(1.0) / Conversion<second>(1.0), 0) \
	DerivedUnitType(feet_per_minute, velocity, fpm, Conversion<foot>(1.0) / Conversion<minute>(1.0), 0) \
    DerivedUnitType(inches_per_day, velocity, ipd, Conversion<inch>(1.0) / Conversion<day>(1.0), 0) \
	DerivedUnitType(feet_per_hour, velocity, fph, Conversion<foot>(1.0) / Conversion<hour>(1.0), 0) \
	DerivedUnitType(miles_per_hour, velocity, mph, Conversion<mile>(1.0) / Conversion<hour>(1.0), 0) \
	DerivedUnitType(kilometers_per_hour, velocity, kph, Conversion<kilometer>(1.0) / Conversion<hour>(1.0), 0) \
	DerivedUnitType(knot, velocity, kts, Conversion<nautical_mile>(1.0) / Conversion<hour>(1.0), 0) \
	DerivedUnitType(feet_per_second_squared, acceleration, fps_sq, Conversion<foot>(1.0) / (Conversion<second>(1.0) * Conversion<second>(1.0)), 0) \
	DerivedUnitType(standard_gravity, acceleration, SG, Conversion<meters_per_second_squared>(980665.0 / 100000.0), 0) \
	DerivedUnitType(pound_f, force, lbf, Conversion<slug>(1.0)* Conversion<feet_per_second_squared>(1.0), 0) \
	DerivedUnitType(dyne, force, dyn, Conversion<newton>(1.0 / 100000.0), 0) \
	DerivedUnitType(kilopond, force, kp, Conversion<standard_gravity>(1.0)* Conversion<kilogram>(1.0), 0) \
	DerivedUnitType(poundal, force, pdl, Conversion<pound>(1.0)* Conversion<foot>(1.0) / (Conversion<second>(1.0) * Conversion<second>(1.0)), 0) \
	DerivedUnitType(bar, pressure, bar, Conversion<kilopascals>(100.0), 0) \
	DerivedUnitType(atmosphere, pressure, atm, Conversion<pascals>(101325.0), 0) \
	DerivedUnitType(pounds_per_square_inch, pressure, psi, Conversion<pound_f>(1.0) / (Conversion<inch>(1.0) * Conversion<inch>(1.0)), 0) \
	DerivedUnitType(head, pressure, ft_water, Conversion<pound_f>(62.43) / (Conversion<foot>(1.0) * Conversion<foot>(1.0)), 0) \
	DerivedUnitType(torr, pressure, torr, Conversion<atmosphere>(1.0 / 760.0), 0) \
	DerivedUnitTypeWithMetricPrefixes(ampere_hour, charge, Ah, Conversion< ampere>(1.0)* Conversion<hour>(1.0), 0) \
	DerivedUnitType(horsepower, power, hp, Conversion<watt>(7457.0 / 10.0), 0) \
	DerivedUnitType(calorie, energy, cal, Conversion<joule>(4184.0 / 1000.0), 0) \
	DerivedUnitType(watt_minute, energy, Wm, Conversion<watt>(1.0)* Conversion<minute>(1.0), 0) \
	DerivedUnitTypeWithMetricPrefixes(watt_hour, energy, Wh, Conversion<watt>(1.0)* Conversion<hour>(1.0), 0) \
	DerivedUnitType(watt_day, energy, Wd, Conversion<watt>(1.0)* Conversion<day>(1.0), 0) \
	DerivedUnitType(british_thermal_unit, energy, BTU, Conversion<joule>(105505585262.0 / 100000000.0), 0) \
	DerivedUnitType(british_thermal_unit_iso, energy, BTU_iso, Conversion<joule>(1055056.0 / 1000.0), 0) \
	DerivedUnitType(british_thermal_unit_59, energy, BTU59, Conversion<joule>(1054804.0 / 1000.0), 0) \
	DerivedUnitType(therm, energy, thm, Conversion<british_thermal_unit_59>(100000.0), 0) \
	DerivedUnitType(foot_pound, energy, ftlbf, Conversion<joule>(13558179483314004.0 / 10000000000000000.0), 0) \
	DerivedUnitType(square_foot, area, sq_ft, Conversion<foot>(1.0)* Conversion<foot>(1.0), 0) \
	DerivedUnitType(square_inch, area, sq_in, Conversion<inch>(1.0)* Conversion<inch>(1.0), 0) \
	DerivedUnitType(square_mile, area, sq_mi, Conversion<mile>(1.0)* Conversion<mile>(1.0), 0) \
	DerivedUnitType(square_kilometer, area, sq_km, Conversion<kilometer>(1.0)* Conversion<kilometer>(1.0), 0) \
	DerivedUnitType(hectare, area, ha, Conversion<square_meter>(1000.0), 0) \
	DerivedUnitType(acre, area, ac, Conversion<square_foot>(43560.0), 0) \
	DerivedUnitType(cubic_millimeter, volume, cu_mm, CUBED(Conversion<millimeter>(1.0)), 0) \
	DerivedUnitType(cubic_kilometer, volume, cu_km, CUBED(Conversion<kilometer>(1.0)), 0) \
	DerivedUnitTypeWithMetricPrefixes(liter, volume, L, CUBED(Conversion<decimeter>(1.0)), 0) \
	DerivedUnitType(cubic_inch, volume, cu_in, CUBED(Conversion<inch>(1.0)), 0) \
	DerivedUnitType(cubic_foot, volume, cu_ft, CUBED(Conversion<foot>(1.0)), 0) \
	DerivedUnitType(cubic_yard, volume, cu_yd, CUBED(Conversion<yard>(1.0)), 0) \
	DerivedUnitType(cubic_mile, volume, cu_mi, CUBED(Conversion<mile>(1.0)), 0) \
	DerivedUnitTypeWithMetricPrefixes(gallon, volume, gal, Conversion<cubic_inch>(231.0), 0) \
	DerivedUnitType(imperial_gallon, volume, igal, Conversion<gallon>(10.0 / 12.0), 0) \
	DerivedUnitType(million_gallon, volume, MG, Conversion<gallon>(1.0) * CalculateMetricPrefixV(mega), 0) \
	DerivedUnitType(imperial_million_gallon, volume, IMG, Conversion<imperial_gallon>(1.0) * CalculateMetricPrefixV(mega), 0) \
	DerivedUnitType(acre_foot, volume, ac_ft, Conversion<acre>(1.0)* Conversion<foot>(1.0), 0) \
	DerivedUnitType(quart, volume, qt, Conversion<gallon>(0.25), 0) \
	DerivedUnitType(pint, volume, pt, Conversion<quart>(0.5), 0) \
	DerivedUnitType(cup, volume, c, Conversion<pint>(0.5), 0) \
	DerivedUnitType(fluid_ounce, volume, fl_oz, Conversion<cup>(0.125), 0) \
	DerivedUnitType(barrel, volume, bl, Conversion<gallon>(42.0), 0) \
	DerivedUnitType(bushel, volume, bu, Conversion<cubic_inch>(215042.0 / 100.0), 0) \
	DerivedUnitType(cord, volume, cord, Conversion<cubic_foot>(128.0), 0) \
	DerivedUnitType(tablespoon, volume, tbsp, Conversion<fluid_ounce>(0.5), 0) \
	DerivedUnitType(teaspoon, volume, tsp, Conversion<fluid_ounce>(1.0 / 6.0), 0) \
	DerivedUnitType(pinch, volume, pinch, Conversion<teaspoon>(1.0 / 8.0), 0) \
	DerivedUnitType(dash, volume, dash, Conversion<pinch>(1.0 / 2.0), 0) \
	DerivedUnitType(drop, volume, drop, Conversion<fluid_ounce>(1.0 / 360.0), 0) \
	DerivedUnitType(fifth, volume, fifth, Conversion<gallon>(0.2), 0) \
	DerivedUnitType(dram, volume, dr, Conversion<fluid_ounce>(0.125), 0) \
	DerivedUnitType(gill, volume, gi, Conversion<fluid_ounce>(4.0), 0) \
	DerivedUnitType(peck, volume, pk, Conversion<bushel>(0.25), 0) \
	DerivedUnitType(sack, volume, sacks, Conversion<bushel>(3.0), 0) \
	DerivedUnitType(shot, volume, shots, Conversion<fluid_ounce>(3.0 / 2.0), 0) \
	DerivedUnitType(strike, volume, strikes, Conversion<bushel>(2.0), 0) \
	DerivedUnitType(metric_ton_per_second, fillrate, mTs, Conversion<megagram>(1.0) / Conversion<second>(1.0), 0) \
	DerivedUnitType(metric_ton_per_minute, fillrate, mTm, Conversion<megagram>(1.0) / Conversion<minute>(1.0), 0) \
	DerivedUnitType(metric_ton_per_hour, fillrate, mTh, Conversion<megagram>(1.0) / Conversion<hour>(1.0), 0) \
	DerivedUnitType(metric_ton_per_day, fillrate, mTd, Conversion<megagram>(1.0) / Conversion<day>(1.0), 0) \
	DerivedUnitType(metric_ton_per_year, fillrate, mTy, Conversion<megagram>(1.0) / Conversion<year>(1.0), 0) \
	DerivedUnitType(cubic_meter_per_hour, flowrate, cmh, Conversion<cubic_meter>(1.0) / Conversion<hour>(1.0), 0) \
	DerivedUnitType(cubic_meter_per_day, flowrate, cmd, Conversion<cubic_meter>(1.0) / Conversion<day>(1.0), 0) \
	DerivedUnitType(cubic_millimeter_per_second, flowrate, cmms, Conversion<cubic_millimeter>(1.0) / Conversion<second>(1.0), 0) \
	DerivedUnitTypeWithMetricPrefixes(liter_per_second, flowrate, lps, Conversion<liter>(1.0) / Conversion<second>(1.0), 0) \
	DerivedUnitType(liter_per_minute, flowrate, lpm, Conversion<liter>(1.0) / Conversion<minute>(1.0), 0) \
	DerivedUnitType(liter_per_day, flowrate, lpd, Conversion<liter>(1.0) / Conversion<day>(1.0), 0) \
	DerivedUnitType(megaliter_per_day, flowrate, Mlpd, Conversion<megaliter>(1.0) / Conversion<day>(1.0), 0) \
	DerivedUnitType(cubic_inch_per_second, flowrate, cis, Conversion<cubic_inch>(1.0) / Conversion<second>(1.0), 0) \
	DerivedUnitType(cubic_inch_per_hour, flowrate, cih, Conversion<cubic_inch>(1.0) / Conversion<hour>(1.0), 0) \
	DerivedUnitType(cubic_foot_per_second, flowrate, cfs, Conversion<cubic_foot>(1.0) / Conversion<second>(1.0), 0) \
	DerivedUnitType(cubic_foot_per_hour, flowrate, cfh, Conversion<cubic_foot>(1.0) / Conversion<hour>(1.0), 0) \
	DerivedUnitType(gallon_per_second, flowrate, gps, Conversion<gallon>(1.0) / Conversion<second>(1.0), 0) \
	DerivedUnitType(gallon_per_minute, flowrate, gpm, Conversion<gallon>(1.0) / Conversion<minute>(1.0), 0) \
	DerivedUnitType(gallon_per_hour, flowrate, gph, Conversion<gallon>(1.0) / Conversion<hour>(1.0), 0) \
	DerivedUnitType(gallon_per_day, flowrate, gpd, Conversion<gallon>(1.0) / Conversion<day>(1.0), 0) \
	DerivedUnitType(gallon_per_year, flowrate, gpy, Conversion<gallon>(1.0) / Conversion<year>(1.0), 0) \
	DerivedUnitType(million_gallon_per_second, flowrate, MGS, Conversion<megagallon>(1.0) / Conversion<second>(1.0), 0) \
	DerivedUnitType(million_gallon_per_minute, flowrate, MGM, Conversion<megagallon>(1.0) / Conversion<minute>(1.0), 0) \
	DerivedUnitType(million_gallon_per_hour, flowrate, MGH, Conversion<megagallon>(1.0) / Conversion<hour>(1.0), 0) \
	DerivedUnitType(million_gallon_per_day, flowrate, MGD, Conversion<megagallon>(1.0) / Conversion<day>(1.0), 0) \
	DerivedUnitType(million_gallon_per_year, flowrate, MGY, Conversion<megagallon>(1.0) / Conversion<year>(1.0), 0) \
	DerivedUnitType(imperial_million_gallon_per_second, flowrate, IMGS, Conversion<imperial_million_gallon>(1.0) / Conversion<second>(1.0), 0) \
	DerivedUnitType(imperial_million_gallon_per_minute, flowrate, IMGM, Conversion<imperial_million_gallon>(1.0) / Conversion<minute>(1.0), 0) \
	DerivedUnitType(imperial_million_gallon_per_hour, flowrate, IMGH, Conversion<imperial_million_gallon>(1.0) / Conversion<hour>(1.0), 0) \
	DerivedUnitType(imperial_million_gallon_per_day, flowrate, IMGD, Conversion<imperial_million_gallon>(1.0) / Conversion<day>(1.0), 0) \
	DerivedUnitType(imperial_million_gallon_per_year, flowrate, IMGY, Conversion<imperial_million_gallon>(1.0) / Conversion<year>(1.0), 0) \
	DerivedUnitType(acre_foot_per_second, flowrate, ac_ft_s, Conversion<acre_foot>(1.0) / Conversion<second>(1.0), 0) \
	DerivedUnitType(acre_foot_per_minute, flowrate, ac_ft_m, Conversion<acre_foot>(1.0) / Conversion<minute>(1.0), 0) \
	DerivedUnitType(acre_foot_per_hour, flowrate, ac_ft_h, Conversion<acre_foot>(1.0) / Conversion<hour>(1.0), 0) \
	DerivedUnitType(acre_foot_per_day, flowrate, ac_ft_d, Conversion<acre_foot>(1.0) / Conversion<day>(1.0), 0) \
	DerivedUnitType(acre_foot_per_year, flowrate, ac_ft_y, Conversion<acre_foot>(1.0) / Conversion<year>(1.0), 0) \
	DerivedUnitType(grams_per_milliliter, density, g_per_mL, Conversion<gram>(1.0) / Conversion<milliliter>(1.0), 0) \
	DerivedUnitType(kilograms_per_liter, density, kg_per_L, Conversion<kilogram>(1.0) / Conversion<liter>(1.0), 0) \
	DerivedUnitType(ounces_per_cubic_foot, density, oz_per_cu_ft, Conversion<ounce>(1.0) / Conversion<cubic_foot>(1.0), 0) \
	DerivedUnitType(ounces_per_cubic_inch, density, oz_per_cu_in, Conversion<ounce>(1.0) / Conversion<cubic_inch>(1.0), 0) \
	DerivedUnitType(ounces_per_gallon, density, oz_per_gal, Conversion<ounce>(1.0) / Conversion<gallon>(1.0), 0) \
	DerivedUnitType(pounds_per_cubic_foot, density, lb_per_cu_ft, Conversion<pound>(1.0) / Conversion<cubic_foot>(1.0), 0) \
	DerivedUnitType(pounds_per_cubic_inch, density, lb_per_cu_in, Conversion<pound>(1.0) / Conversion<cubic_inch>(1.0), 0) \
	DerivedUnitType(pounds_per_gallon, density, lb_per_gal, Conversion<pound>(1.0) / Conversion<gallon>(1.0), 0) \
	DerivedUnitType(slugs_per_cubic_foot, density, slug_per_cu_ft, Conversion<slug>(1.0) / Conversion<cubic_foot>(1.0), 0) \
    DerivedUnitType(square_meter_per_second, viscosity, sq_m_per_s, SQUARED(Conversion<meter>(1.0)) / Conversion<second>(1.0), 0) \
    DerivedUnitType(joule_per_kilogram_celsius, specific_heat, JpkgC, Conversion<joule>(1.0) / (Conversion<kilogram>(1.0)*Conversion<celsius>(1.0)), 0) \
    DerivedUnitType(joule_per_kilogram, specific_energy, Jpkg, Conversion<joule>(1.0) / (Conversion<kilogram>(1.0)), 0)

#define CuratedUnitList \
    DerivedUnitType(scalar, dimensionless, n, 1.0, 0) \
    DerivedUnitType(meter, length, m, 1.0, 0) \
    DerivedUnitType(second, time, s, 1.0, 0) \
	DerivedUnitType(gram, mass, g, 1.0 / 1000.0, 0) \
	DerivedUnitType(ampere, current, A, 1.0, 0) \
	DerivedUnitType(celsius, temperature, degC, 1.0, 0) \
    DerivedUnitType(radian, angle, rad, 1.0, 0) \
    DerivedUnitType(kelvin, temperature, degK, 1.0, -273.15) \
    DerivedUnitType(fahrenheit, temperature, degF, 5.0 / 9.0, -32.0) \
	DerivedUnitType(hertz, frequency, Hz, 1.0 / Conversion<second>(1.0), 0) \
	DerivedUnitType(meters_per_second, velocity, mps, Conversion<meter>(1.0) / Conversion<second>(1.0), 0) \
	DerivedUnitType(meters_per_second_squared, acceleration, mps_sq, Conversion<meter>(1.0) / (Conversion<second>(1.0) * Conversion<second>(1.0)), 0) \
	DerivedUnitType(newton, force, N, Conversion<kilogram>(1.0)* Conversion<meters_per_second_squared>(1.0), 0) \
	DerivedUnitType(pascals, pressure, Pa, 1.0, 0) \
	DerivedUnitType(coulomb, charge, C, 1.0, 0) \
	DerivedUnitType(watt, power, W, 1.0, 0) \
	DerivedUnitType(joule, energy, J, 1.0, 0) \
	DerivedUnitType(volt, voltage, V, 1.0, 0) \
	DerivedUnitType(ohm, impedance, Ohm, 1.0, 0) \
	DerivedUnitType(siemens, conductance, S, 1.0, 0) \
    DerivedUnitType(square_meter, area, sq_m, 1.0, 0) \
	DerivedUnitType(cubic_meter, volume, cu_m, 1.0, 0) \
	DerivedUnitType(gram_per_second, fillrate, gs, 1.0 / 1000.0, 0) \
	DerivedUnitType(cubic_meter_per_second, flowrate, cms, 1.0, 0) \
	DerivedUnitType(kilograms_per_cubic_meter, density, kg_per_cu_m, 1.0, 0) \
    DerivedUnitType(degree, angle, deg, Conversion<radian>(3.141592653589793238462643383279502884197169399375105820974944 / 180.0), 0) \
    DerivedUnitType(foot, length, ft, Conversion<meter>(381.0 / 1250.0), 0) \
	DerivedUnitType(inch, length, in, Conversion<foot>(1.0 / 12.0), 0) \
	DerivedUnitType(mile, length, mi, Conversion<foot>(5280), 0) \
	DerivedUnitType(yard, length, yd, Conversion<foot>(3.0), 0) \
	DerivedUnitType(pound, mass, lb, Conversion<kilogram>(45359237.0 / 100000000.0), 0) \
	DerivedUnitType(ounce, mass, oz, Conversion<pound>(1.0 / 16.0), 0) \
	DerivedUnitType(minute, time, min, Conversion<second>(60.0), 0) \
	DerivedUnitType(hour, time, hr, Conversion<minute>(60.0), 0) \
	DerivedUnitType(day, time, d, Conversion<hour>(24.0), 0) \
	DerivedUnitType(year, time, yr, Conversion<day>(365.2425), 0) /* includes additional day for every 4 years */ \
	DerivedUnitType(feet_per_second, velocity, fps, Conversion<foot>(1.0) / Conversion<second>(1.0), 0) \
	DerivedUnitType(feet_per_hour, velocity, fph, Conversion<foot>(1.0) / Conversion<hour>(1.0), 0) \
	DerivedUnitType(miles_per_hour, velocity, mph, Conversion<mile>(1.0) / Conversion<hour>(1.0), 0) \
	DerivedUnitType(feet_per_second_squared, acceleration, fps_sq, Conversion<foot>(1.0) / (Conversion<second>(1.0) * Conversion<second>(1.0)), 0) \
	DerivedUnitType(standard_gravity, acceleration, SG, Conversion<meters_per_second_squared>(980665.0 / 100000.0), 0) \
	DerivedUnitType(pound_f, force, lbf, Conversion<slug>(1.0)* Conversion<feet_per_second_squared>(1.0), 0) \
	DerivedUnitType(atmosphere, pressure, atm, Conversion<pascals>(101325.0), 0) \
	DerivedUnitType(pounds_per_square_inch, pressure, psi, Conversion<pound_f>(1.0) / (Conversion<inch>(1.0) * Conversion<inch>(1.0)), 0) \
	DerivedUnitType(head, pressure, ft_water, Conversion<pound_f>(62.43) / (Conversion<foot>(1.0) * Conversion<foot>(1.0)), 0) \
	DerivedUnitType(ampere_hour, charge, Ah, Conversion< ampere>(1.0)* Conversion<hour>(1.0), 0) \
	DerivedUnitType(horsepower, power, hp, Conversion<watt>(7457.0 / 10.0), 0) \
	DerivedUnitType(watt_hour, energy, Wh, Conversion<watt>(1.0)* Conversion<hour>(1.0), 0) \
	DerivedUnitType(watt_day, energy, Wd, Conversion<watt>(1.0)* Conversion<day>(1.0), 0) \
	DerivedUnitType(british_thermal_unit, energy, BTU, Conversion<joule>(105505585262.0 / 100000000.0), 0) \
	DerivedUnitType(therm, energy, thm, Conversion<british_thermal_unit_59>(100000.0), 0) \
	DerivedUnitType(foot_pound, energy, ftlbf, Conversion<joule>(13558179483314004.0 / 10000000000000000.0), 0) \
	DerivedUnitType(square_foot, area, sq_ft, Conversion<foot>(1.0)* Conversion<foot>(1.0), 0) \
	DerivedUnitType(square_inch, area, sq_in, Conversion<inch>(1.0)* Conversion<inch>(1.0), 0) \
	DerivedUnitType(square_mile, area, sq_mi, Conversion<mile>(1.0)* Conversion<mile>(1.0), 0) \
	DerivedUnitType(acre, area, ac, Conversion<square_foot>(43560.0), 0) \
	DerivedUnitType(liter, volume, L, CUBED(Conversion<decimeter>(1.0)), 0) \
	DerivedUnitType(cubic_inch, volume, cu_in, CUBED(Conversion<inch>(1.0)), 0) \
	DerivedUnitType(cubic_foot, volume, cu_ft, CUBED(Conversion<foot>(1.0)), 0) \
	DerivedUnitType(gallon, volume, gal, Conversion<cubic_inch>(231.0), 0) \
	DerivedUnitType(imperial_gallon, volume, igal, Conversion<gallon>(10.0 / 12.0), 0) \
	DerivedUnitType(acre_foot, volume, ac_ft, Conversion<acre>(1.0)* Conversion<foot>(1.0), 0) \
	DerivedUnitType(metric_ton_per_second, fillrate, mTs, Conversion<megagram>(1.0) / Conversion<second>(1.0), 0) \
	DerivedUnitType(metric_ton_per_hour, fillrate, mTh, Conversion<megagram>(1.0) / Conversion<hour>(1.0), 0) \
	DerivedUnitType(metric_ton_per_day, fillrate, mTd, Conversion<megagram>(1.0) / Conversion<day>(1.0), 0) \
	DerivedUnitType(cubic_meter_per_hour, flowrate, cmh, Conversion<cubic_meter>(1.0) / Conversion<hour>(1.0), 0) \
	DerivedUnitType(liter_per_second, flowrate, lps, Conversion<liter>(1.0) / Conversion<second>(1.0), 0) \
	DerivedUnitType(cubic_foot_per_second, flowrate, cfs, Conversion<cubic_foot>(1.0) / Conversion<second>(1.0), 0) \
	DerivedUnitType(gallon_per_minute, flowrate, gpm, Conversion<gallon>(1.0) / Conversion<minute>(1.0), 0) \
	DerivedUnitType(acre_foot_per_year, flowrate, ac_ft_y, Conversion<acre_foot>(1.0) / Conversion<year>(1.0), 0) \
	DerivedUnitType(grams_per_milliliter, density, g_per_mL, Conversion<gram>(1.0) / Conversion<milliliter>(1.0), 0) \
	DerivedUnitType(kilograms_per_liter, density, kg_per_L, Conversion<kilogram>(1.0) / Conversion<liter>(1.0), 0) \
    DerivedUnitType(square_meter_per_second, viscosity, sq_m_per_s, SQUARED(Conversion<meter>(1.0)) / Conversion<second>(1.0), 0) \
    DerivedUnitType(joule_per_kilogram_celsius, specific_heat, JpkgC, Conversion<joule>(1.0) / (Conversion<kilogram>(1.0)*Conversion<celsius>(1.0)), 0) \
    DerivedUnitType(joule_per_kilogram, specific_energy, Jpkg, Conversion<joule>(1.0) / (Conversion<kilogram>(1.0)), 0)

#define DerivedUnitTypeWithMetricPrefixes(type, category, abbreviation, ratio, Translation) \
    DerivedUnitType(type, category, abbreviation, ratio, Translation) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, femto, f) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, pico, p) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, nano, n) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, micro, u) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, milli, m) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, centi, c) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, deci, d) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, deca, da) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, hecto, h) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, kilo, k) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, mega, M) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, giga, G) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, tera, T) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, peta, P)

#define DerivedUnitType(type, category, abbreviation, Ratio, Translation) class type; namespace cached { class type { public: \
        typedef GL::value::Categories::category _category; \
        typedef GL::type _paired_type; \
		constexpr static double conversion_ratio{ Ratio }; \
        constexpr static double inverted_conversion_ratio{ 1.0 / conversion_ratio }; \
        constexpr static double conversion_translation{ Translation }; \
        constexpr static std::string_view _abbrev{ #abbreviation }; \
        constexpr static std::string_view _name{ #type }; \
        constexpr static uint16_t base_hash{ value::si_unit::calc_si_hash(_category::unitType_m[0], _category::unitType_m[1], _category::unitType_m[2], _category::unitType_m[3], _category::unitType_m[4], _category::unitType_m[5]) }; \
        constexpr static uint16_t impl_hash{ GL::calc_impl_hash_2(conversion_ratio) }; \
        constexpr static uint32_t unit_hash{ value::calculate_unit_hash(base_hash, impl_hash) }; \
    }; };
#define DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, prefix, p_abbreviation) class prefix ## type; namespace cached { class prefix ## type { public: \
        typedef GL::value::Categories::category _category; \
		typedef GL:: ## prefix ## type _paired_type; \
        constexpr static double conversion_ratio{ type::conversion_ratio * ((double)std::prefix::num / (double)std::prefix::den) }; \
        constexpr static double inverted_conversion_ratio{ 1.0 / conversion_ratio }; \
        constexpr static double conversion_translation{ Translation }; \
        constexpr static std::string_view _abbrev{ #p_abbreviation #abbreviation }; \
        constexpr static std::string_view _name{ #prefix #type }; \
        constexpr static uint16_t base_hash{ value::si_unit::calc_si_hash(_category::unitType_m[0], _category::unitType_m[1], _category::unitType_m[2], _category::unitType_m[3], _category::unitType_m[4], _category::unitType_m[5]) }; \
        constexpr static uint16_t impl_hash{ GL::calc_impl_hash_2(conversion_ratio) }; \
        constexpr static uint32_t unit_hash{ value::calculate_unit_hash(base_hash, impl_hash) }; \
	}; };
DerivedUnitList; // this loops through the definitions for DerivedUnitTypeWithMetricPrefixes() and DerivedUnitType() for all units. Change those macro definitions to change the implimentations. 
#undef DerivedUnitTypeWithMetricPrefix
#undef DerivedUnitType
#undef DerivedUnitTypeWithMetricPrefixes
#define DerivedUnitTypeWithMetricPrefixes(type, category, abbreviation, ratio, Translation) \
        DerivedUnitType(type, category, abbreviation, ratio, Translation) \
        DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, femto, f) \
        DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, pico, p) \
        DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, nano, n) \
        DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, micro, u) \
        DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, milli, m) \
        DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, centi, c) \
        DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, deci, d) \
        DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, deca, da) \
        DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, hecto, h) \
        DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, kilo, k) \
        DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, mega, M) \
        DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, giga, G) \
        DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, tera, T) \
        DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, peta, P)

    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash>
    class instantiated_unit_type;

#define DerivedUnitType(type, category, abbreviation, Ratio, translation) \
        else if constexpr ((cached:: ## type ## ::conversion_ratio == desired_ratio) && (translation == 0.0) && (cached:: ## type ## ::base_hash == base_hash)) { return static_cast<typename cached:: ## type ## ::_paired_type*>(nullptr); }
#define DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, translation, prefix, p_abbreviation) \
        DerivedUnitType(prefix ## type, category, p_abbreviation ## abbreviation, ratio, translation)
    template<typename LHS, typename RHS, bool multiplication = true> static constexpr decltype(auto) PredictType_CompoundUnits_Exact() {
        if constexpr (std::is_same_v<RHS, GL::value> || std::is_same_v<LHS, GL::value>) return;
        else if constexpr (GL::value::is_scalar_constexpr<RHS>()) {
            return static_cast<LHS*>(nullptr);
        }
        else {
            using rhs_cat = typename RHS::_category;
            using lhs_cat = typename LHS::_category;
            if constexpr (multiplication) {
                constexpr std::array<double, 6> new_si_unit_m{
                    lhs_cat::unitType_m[0] + rhs_cat::unitType_m[0],
                    lhs_cat::unitType_m[1] + rhs_cat::unitType_m[1],
                    lhs_cat::unitType_m[2] + rhs_cat::unitType_m[2],
                    lhs_cat::unitType_m[3] + rhs_cat::unitType_m[3],
                    lhs_cat::unitType_m[4] + rhs_cat::unitType_m[4],
                    lhs_cat::unitType_m[5] + rhs_cat::unitType_m[5],
                };
                constexpr uint16_t base_hash{ value::si_unit::calc_si_hash(new_si_unit_m[0], new_si_unit_m[1], new_si_unit_m[2], new_si_unit_m[3], new_si_unit_m[4], new_si_unit_m[5]) };
                constexpr double desired_ratio{ (LHS::conversion_translation + LHS::conversion_ratio) * (RHS::conversion_translation + RHS::conversion_ratio) };
            
                if constexpr (false) {}
                CuratedUnitList
                else if (LHS::conversion_translation == 0 && RHS::conversion_translation == 0) {
                    class category final : public GL::value::Categories::category_base<
                        cmath::constexpr_double_to_uint64(new_si_unit_m[0]),
                        cmath::constexpr_double_to_uint64(new_si_unit_m[1]),
                        cmath::constexpr_double_to_uint64(new_si_unit_m[2]),
                        cmath::constexpr_double_to_uint64(new_si_unit_m[3]),
                        cmath::constexpr_double_to_uint64(new_si_unit_m[4]),
                        cmath::constexpr_double_to_uint64(new_si_unit_m[5])
                    > {};
                    return static_cast<GL::instantiated_unit_type< category, cmath::constexpr_double_to_uint64(desired_ratio), base_hash>*>(nullptr);
                }
            }
            else {
                constexpr std::array<double, 6> new_si_unit_m{
                    lhs_cat::unitType_m[0] - rhs_cat::unitType_m[0],
                    lhs_cat::unitType_m[1] - rhs_cat::unitType_m[1],
                    lhs_cat::unitType_m[2] - rhs_cat::unitType_m[2],
                    lhs_cat::unitType_m[3] - rhs_cat::unitType_m[3],
                    lhs_cat::unitType_m[4] - rhs_cat::unitType_m[4],
                    lhs_cat::unitType_m[5] - rhs_cat::unitType_m[5],
                };
                constexpr uint16_t base_hash = value::si_unit::calc_si_hash(new_si_unit_m[0], new_si_unit_m[1], new_si_unit_m[2], new_si_unit_m[3], new_si_unit_m[4], new_si_unit_m[5]);
                constexpr double desired_ratio{ (LHS::conversion_translation + LHS::conversion_ratio) / (RHS::conversion_translation + RHS::conversion_ratio) };
            
                if constexpr (false) {}
                CuratedUnitList
                else if (LHS::conversion_translation == 0 && RHS::conversion_translation == 0) {
                    class category final : public GL::value::Categories::category_base<
                        cmath::constexpr_double_to_uint64(new_si_unit_m[0]),
                        cmath::constexpr_double_to_uint64(new_si_unit_m[1]),
                        cmath::constexpr_double_to_uint64(new_si_unit_m[2]),
                        cmath::constexpr_double_to_uint64(new_si_unit_m[3]),
                        cmath::constexpr_double_to_uint64(new_si_unit_m[4]),
                        cmath::constexpr_double_to_uint64(new_si_unit_m[5])
                    > {};
                    return static_cast<GL::instantiated_unit_type< category, cmath::constexpr_double_to_uint64(desired_ratio), base_hash>*>(nullptr);
                }
            }
        }
    };
#undef DerivedUnitTypeWithMetricPrefixes
#define DerivedUnitTypeWithMetricPrefixes(type, category, abbreviation, ratio, Translation) \
        DerivedUnitType(type, category, abbreviation, ratio, Translation)
#undef DerivedUnitType
#define DerivedUnitType(type, category, abbreviation, Ratio, translation) \
        else if constexpr (((cached:: ## type ## ::conversion_ratio == 1.0)||(cached:: ## type ## ::conversion_ratio == (1.0 / 1000.0))) && (translation == 0.0) && (cached:: ## type ## ::base_hash == base_hash)) { return static_cast<typename cached:: ## type ## ::_paired_type*>(nullptr); } 
#define DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, translation, prefix, p_abbreviation) \
        DerivedUnitType(prefix ## type, category, p_abbreviation ## abbreviation, ratio, translation)

    template<typename LHS, typename RHS, bool multiplication = true> static constexpr decltype(auto) PredictType_CompoundUnits_SI() {
        if constexpr (std::is_same_v<RHS, GL::value> || std::is_same_v<LHS, GL::value>) return;
        else if constexpr (GL::value::is_scalar_constexpr<RHS>()) {
            return static_cast<LHS*>(nullptr);
        }
        else {
            using rhs_cat = typename RHS::_category;
            using lhs_cat = typename LHS::_category;
            if constexpr (multiplication) {
                constexpr std::array<double, 6> new_si_unit_m{
                    lhs_cat::unitType_m[0] + rhs_cat::unitType_m[0],
                    lhs_cat::unitType_m[1] + rhs_cat::unitType_m[1],
                    lhs_cat::unitType_m[2] + rhs_cat::unitType_m[2],
                    lhs_cat::unitType_m[3] + rhs_cat::unitType_m[3],
                    lhs_cat::unitType_m[4] + rhs_cat::unitType_m[4],
                    lhs_cat::unitType_m[5] + rhs_cat::unitType_m[5],
                };
                constexpr uint16_t base_hash{ value::si_unit::calc_si_hash(new_si_unit_m[0], new_si_unit_m[1], new_si_unit_m[2], new_si_unit_m[3], new_si_unit_m[4], new_si_unit_m[5]) };
                constexpr double desired_ratio{ (LHS::conversion_translation + LHS::conversion_ratio) * (RHS::conversion_translation + RHS::conversion_ratio) };            
                if constexpr (false) {}
                CuratedUnitList
                else if (LHS::conversion_translation == 0 && RHS::conversion_translation == 0) {
                    class category final : public GL::value::Categories::category_base<
                        cmath::constexpr_double_to_uint64(new_si_unit_m[0]),
                        cmath::constexpr_double_to_uint64(new_si_unit_m[1]),
                        cmath::constexpr_double_to_uint64(new_si_unit_m[2]),
                        cmath::constexpr_double_to_uint64(new_si_unit_m[3]),
                        cmath::constexpr_double_to_uint64(new_si_unit_m[4]),
                        cmath::constexpr_double_to_uint64(new_si_unit_m[5])
                    > {};
                    return static_cast<GL::instantiated_unit_type< category, cmath::constexpr_double_to_uint64(desired_ratio), base_hash>*>(nullptr);
                }
            }
            else {
                constexpr std::array<double, 6> new_si_unit_m{
                    lhs_cat::unitType_m[0] - rhs_cat::unitType_m[0],
                    lhs_cat::unitType_m[1] - rhs_cat::unitType_m[1],
                    lhs_cat::unitType_m[2] - rhs_cat::unitType_m[2],
                    lhs_cat::unitType_m[3] - rhs_cat::unitType_m[3],
                    lhs_cat::unitType_m[4] - rhs_cat::unitType_m[4],
                    lhs_cat::unitType_m[5] - rhs_cat::unitType_m[5],
                };
                constexpr uint16_t base_hash = value::si_unit::calc_si_hash(new_si_unit_m[0], new_si_unit_m[1], new_si_unit_m[2], new_si_unit_m[3], new_si_unit_m[4], new_si_unit_m[5]);
                constexpr double desired_ratio{ (LHS::conversion_translation + LHS::conversion_ratio) / (RHS::conversion_translation + RHS::conversion_ratio) };            
                if constexpr (false) {}
                CuratedUnitList
                else if (LHS::conversion_translation == 0 && RHS::conversion_translation == 0) {
                    class category final : public GL::value::Categories::category_base<
                        cmath::constexpr_double_to_uint64(new_si_unit_m[0]),
                        cmath::constexpr_double_to_uint64(new_si_unit_m[1]),
                        cmath::constexpr_double_to_uint64(new_si_unit_m[2]),
                        cmath::constexpr_double_to_uint64(new_si_unit_m[3]),
                        cmath::constexpr_double_to_uint64(new_si_unit_m[4]),
                        cmath::constexpr_double_to_uint64(new_si_unit_m[5])
                    > {};
                    return static_cast<GL::instantiated_unit_type< category, cmath::constexpr_double_to_uint64(desired_ratio), base_hash>*>(nullptr);
                }
            }
        }
    };
    template<typename LHS, typename RHS, bool multiplication = true> struct PredictType_CompoundUnit {
        using exact_t = typename GL::parallel::impl::function_traits<decltype(std::function(&PredictType_CompoundUnits_Exact<LHS, RHS, multiplication>))>::result_type;
        //using si_t = typename GL::parallel::impl::function_traits<decltype(std::function(&PredictType_CompoundUnits_SI<LHS, RHS, multiplication>))>::result_type;
        //using type = std::conditional_t<std::is_void_v< exact_t >, std::conditional_t<std::is_void_v< si_t >, GL::value, std::remove_pointer_t< si_t >>, std::remove_pointer_t< exact_t >>;
        using type = std::conditional_t<std::is_void_v< exact_t >, GL::value, std::remove_pointer_t< exact_t >>;
    };
    template<typename LHS, typename RHS, bool multiplication = true> using PredictType_CompoundUnit_t = typename PredictType_CompoundUnit<LHS, RHS, multiplication>::type;

    template<typename LHS, typename RHS> static constexpr decltype(auto) PredictType_AdditiveUnits() {
        if constexpr (GL::value::is_scalar_constexpr< LHS>()) {
            if constexpr (GL::value::is_scalar_constexpr<RHS>()) return static_cast<GL::scalar*>(nullptr);
            else return static_cast<RHS*>(nullptr);
        }
        else if constexpr (GL::value::is_scalar_constexpr<RHS>()) {
            if constexpr (GL::value::is_scalar_constexpr<LHS>()) return static_cast<GL::scalar*>(nullptr);
            else return static_cast<LHS*>(nullptr);
        }
        else {
            if constexpr (GL::value::normal_arithmetic_okay_constexpr<LHS, RHS>()) {
                return static_cast<LHS*>(nullptr);
            }
            else {
                return;
            }
        }
    };
    template<typename LHS, typename RHS> struct PredictType_AdditiveUnit {
        using exact_t = typename GL::parallel::impl::function_traits<decltype(std::function(&PredictType_AdditiveUnits<LHS, RHS>))>::result_type;
        using type = std::conditional_t<std::is_void_v< exact_t >, GL::value, std::remove_pointer_t< exact_t >>;
    };
    template<typename LHS, typename RHS> using PredictType_AdditiveUnit_t = typename PredictType_AdditiveUnit<LHS, RHS>::type;

#undef  DerivedUnitType
#define DerivedUnitType(type, category, abbreviation, Ratio, translation) \
        else if constexpr ((cached:: ## type ## ::conversion_ratio == desired_ratio) && (translation == 0.0) && (cached:: ## type ## ::base_hash == base_hash)) { return static_cast<typename cached:: ## type ## ::_paired_type*>(nullptr); }
#undef  DerivedUnitTypeWithMetricPrefixes
#define DerivedUnitTypeWithMetricPrefixes(type, category, abbreviation, ratio, Translation) \
        DerivedUnitType(type, category, abbreviation, ratio, Translation)
#undef  DerivedUnitTypeWithMetricPrefix
#define DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, translation, prefix, p_abbreviation) \
        DerivedUnitType(prefix ## type, category, p_abbreviation ## abbreviation, ratio, translation)

    template<typename LHS, uint64_t power> static constexpr decltype(auto) PredictType_Power() {
        constexpr double rhs = GL::cmath::constexpr_uint64_to_double(power);
        if constexpr (rhs == 1.0) {
            return static_cast<LHS*>(nullptr);
        }
        else if constexpr (GL::value::is_scalar_constexpr<LHS>()) {
            // early-exit if the LHS is a scalar
            return static_cast<LHS*>(nullptr);
        }
        else {
            using lhs_cat = typename LHS::_category;
            constexpr std::array<double, 6> new_si_unit_m{
                lhs_cat::unitType_m[0] * rhs,
                lhs_cat::unitType_m[1] * rhs,
                lhs_cat::unitType_m[2] * rhs,
                lhs_cat::unitType_m[3] * rhs,
                lhs_cat::unitType_m[4] * rhs,
                lhs_cat::unitType_m[5] * rhs,
            };
            constexpr uint16_t base_hash = value::si_unit::calc_si_hash(new_si_unit_m[0], new_si_unit_m[1], new_si_unit_m[2], new_si_unit_m[3], new_si_unit_m[4], new_si_unit_m[5]);            
            constexpr double desired_ratio = cmath::constexpr_pow(LHS::conversion_translation + LHS::conversion_ratio, rhs);

            if constexpr (false) {}
            CuratedUnitList
            else if (LHS::conversion_translation == 0) {
                class category final : public GL::value::Categories::category_base<
                    cmath::constexpr_double_to_uint64(new_si_unit_m[0]),
                    cmath::constexpr_double_to_uint64(new_si_unit_m[1]),
                    cmath::constexpr_double_to_uint64(new_si_unit_m[2]),
                    cmath::constexpr_double_to_uint64(new_si_unit_m[3]),
                    cmath::constexpr_double_to_uint64(new_si_unit_m[4]),
                    cmath::constexpr_double_to_uint64(new_si_unit_m[5])
                > {};
                return static_cast<GL::instantiated_unit_type< category, cmath::constexpr_double_to_uint64(desired_ratio), base_hash>*>(nullptr);
            }
        }        
    };
    template<typename LHS, uint64_t power> struct PredictType_PowerUnit {
        using exact_t = typename GL::parallel::impl::function_traits<decltype(std::function(&PredictType_Power<LHS, power>))>::result_type;
        using type = std::conditional_t<std::is_void_v< exact_t >, GL::value, std::remove_pointer_t< exact_t >>;
    };
    template<typename LHS, uint64_t power> using PredictType_Power_t = typename PredictType_PowerUnit<LHS, power>::type;

    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash>
    class instantiated_unit_type final : public value, public value::instantiated_unit_type_tag {
        friend class value;

    public:
        typedef Category _category;
        constexpr static double conversion_ratio{ cmath::constexpr_uint64_to_double(DesiredRatio) };
        constexpr static double inverted_conversion_ratio{ 1.0 / conversion_ratio };
        constexpr static double conversion_translation{ 0.0 };
        constexpr static uint16_t base_hash{ value::si_unit::calc_si_hash(_category::unitType_m[0], _category::unitType_m[1], _category::unitType_m[2], _category::unitType_m[3], _category::unitType_m[4], _category::unitType_m[5]) };
        constexpr static uint16_t impl_hash{ GL::calc_impl_hash_2(cmath::constexpr_uint64_to_double(DesiredRatio)) };
        constexpr static uint32_t unit_hash{ value::calculate_unit_hash(base_hash, impl_hash) };
        constexpr instantiated_unit_type(long double const& V) noexcept : value(unit_hash, (float)V) {};
        constexpr instantiated_unit_type() noexcept : value(unit_hash, 0.0f) {};
        constexpr explicit instantiated_unit_type(package from) noexcept : value(from.m_bits2.unit_hash, from.m_bits2.val) {};
        constexpr instantiated_unit_type(instantiated_unit_type const& rhs) noexcept : value(rhs.load()) {};
        instantiated_unit_type& operator=(const instantiated_unit_type& rhs) noexcept { GL::value::TrySetTo<instantiated_unit_type, instantiated_unit_type>(*this, rhs); return *this; };
        instantiated_unit_type& operator=(instantiated_unit_type&& rhs) noexcept { GL::value::TrySetTo<instantiated_unit_type, instantiated_unit_type>(*this, std::forward<instantiated_unit_type>(rhs)); return *this; };
        ~instantiated_unit_type() noexcept = default;

    public:
        constexpr explicit operator float() const { return load().m_bits2.val; };
        GL::string name() const { return GL::value(*this).name(); };
        GL::string abbreviation() const { return GL::value(*this).abbreviation(); };
        GL::string to_string() const {
            auto pkg = packed;
            auto abb = abbreviation();
            if (abb.empty()) {
                if (GL::value::is_scalar(pkg)) {
                    return NumStr(static_cast<double>(pkg.m_bits.val));
                }
                else {
                    // non-scalar without an abbreviation. Something is wrong. 
                    std::cout << "Error " << __LINE__ << std::endl;
                    return NumStr(static_cast<double>(pkg.m_bits.val));
                }
            }
            else {
                return (NumStr(static_cast<double>(pkg.m_bits.val)) + " " + abb).remove_leading_and_trailing_whitespace();
            }
        };
        friend std::ostream& operator<<(std::ostream& os, instantiated_unit_type const& obj) {
            os << obj.to_string();
            return os;
        };
        template<typename T, typename = std::enable_if_t<!std::is_same_v<instantiated_unit_type, std::decay_t<T>> && !std::is_arithmetic_v<std::decay_t<T>>>> constexpr instantiated_unit_type(const T& rhs) noexcept : value(GL::value::ConstructPackage<instantiated_unit_type, T>(rhs.load())) {};
        template<uint64_t exponent> constexpr GL::PredictType_Power_t<instantiated_unit_type, exponent> constexpr_pow(GL::literals::exponent_t<exponent>) const;
        template<typename T> constexpr GL::PredictType_CompoundUnit_t<instantiated_unit_type, T, true> operator*(T const& rhs) const;
        template<typename T> constexpr GL::PredictType_CompoundUnit_t<instantiated_unit_type, T, false> operator/(T const& rhs) const;
        template<typename T> constexpr GL::PredictType_AdditiveUnit_t<instantiated_unit_type, T> operator+(T const& rhs) const;
        template<typename T> constexpr GL::PredictType_AdditiveUnit_t<instantiated_unit_type, T> operator-(T const& rhs) const;
        constexpr instantiated_unit_type operator-() const;
        instantiated_unit_type& operator++();
        instantiated_unit_type& operator--();
        instantiated_unit_type operator++(int);
        instantiated_unit_type operator--(int);
        instantiated_unit_type& operator+=(instantiated_unit_type const& rhs);
        instantiated_unit_type& operator-=(instantiated_unit_type const& rhs);
        instantiated_unit_type& operator*=(GL::scalar const& RHS);
        instantiated_unit_type& operator/=(GL::scalar const& RHS);
        template<typename T> constexpr bool operator==(T const& V) const;
        template<typename T> constexpr bool operator<(T const& V) const;
        template<typename T> constexpr bool operator<=(T const& V) const;
        template<typename T> constexpr bool operator>(T const& V) const;
        template<typename T> constexpr bool operator>=(T const& V) const;
        template<typename T> constexpr bool operator!=(T const& V) const;
        constexpr instantiated_unit_type floor() const;
        constexpr instantiated_unit_type ceiling() const;
        constexpr instantiated_unit_type abs() const;
        constexpr instantiated_unit_type clamp(instantiated_unit_type min, instantiated_unit_type max) const;
        constexpr instantiated_unit_type round(GL::scalar magnitude = 1.0f) const;
        constexpr instantiated_unit_type max(instantiated_unit_type rhs) const;
        constexpr instantiated_unit_type min(instantiated_unit_type rhs) const;
        constexpr instantiated_unit_type mod(instantiated_unit_type rhs) const;
        constexpr instantiated_unit_type operator%(instantiated_unit_type const& rhs) const;
        template<typename T = instantiated_unit_type> constexpr scalar sin_fast() const;
        template<typename T = instantiated_unit_type> constexpr scalar cos_fast() const;
        template<typename T = instantiated_unit_type> constexpr scalar tan_fast() const;
    };

#undef DerivedUnitTypeWithMetricPrefix
#undef DerivedUnitType
#undef DerivedUnitTypeWithMetricPrefixes
#define DerivedUnitTypeWithMetricPrefixes(type, category, abbreviation, ratio, Translation) \
    DerivedUnitType(type, category, abbreviation, ratio, Translation) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, femto, f) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, pico, p) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, nano, n) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, micro, u) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, milli, m) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, centi, c) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, deci, d) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, deca, da) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, hecto, h) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, kilo, k) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, mega, M) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, giga, G) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, tera, T) \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, Translation, peta, P)

#define DerivedUnitType(type, category, Abbreviation, Ratio, Translation) \
    class type final : public value { \
    friend class value; \
	public: \
        typedef GL::value::Categories:: ## category _category; \
		constexpr static double conversion_ratio{ Ratio }; \
        constexpr static double inverted_conversion_ratio{ 1.0 / conversion_ratio }; \
        constexpr static double conversion_translation{ Translation }; \
        constexpr static std::string_view _abbrev{ #Abbreviation }; \
        constexpr static std::string_view _name{ #type }; \
        constexpr static uint16_t base_hash{ value::si_unit::calc_si_hash(_category::unitType_m[0], _category::unitType_m[1], _category::unitType_m[2], _category::unitType_m[3], _category::unitType_m[4], _category::unitType_m[5]) }; \
        constexpr static uint16_t impl_hash{ GL::calc_impl_hash_2(conversion_ratio + conversion_translation) }; \
        constexpr static uint32_t unit_hash{ value::calculate_unit_hash(base_hash, impl_hash) }; \
        constexpr type(long double const& V) noexcept : value(unit_hash, (float)V) {}; \
        constexpr type() noexcept : value(unit_hash, 0.0f) {}; \
        constexpr explicit type(package from) noexcept : value(from.m_bits2.unit_hash, from.m_bits2.val) {}; \
        constexpr type(type const& rhs) noexcept : value(rhs.load()) {}; \
        type& operator=(const type& rhs) noexcept { GL::value::TrySetTo<type, type>(*this, rhs); return *this; }; \
        type& operator=(type&& rhs) noexcept { GL::value::TrySetTo<type, type>(*this, std::forward<type>(rhs)); return *this; }; \
        ~type() noexcept = default; \
        constexpr explicit operator float() const{ return load().m_bits2.val; }; \
        GL::string name() const { return std::string_view(_name); }; \
        GL::string abbreviation() const { return std::string_view(_abbrev); }; \
        GL::string to_string() const { \
            auto pkg = this->packed; auto abb = abbreviation(); \
            if (abb.empty()) { \
                if (GL::value::is_scalar(pkg)) return NumStr(static_cast<double>(pkg.m_bits.val)); \
                else { \
                    std::cout << "Error " << __LINE__ << std::endl; \
                    return NumStr(static_cast<double>(pkg.m_bits.val)); \
                } \
            } \
            else return (NumStr(static_cast<double>(pkg.m_bits.val)) + " " + abb).remove_leading_and_trailing_whitespace(); \
        }; \
        friend std::ostream& operator<<(std::ostream& os, type const& obj) { os << obj.to_string(); return os; }; \
        template<typename T, typename = std::enable_if_t<!std::is_same_v<type, std::decay_t<T>> && !std::is_arithmetic_v<std::decay_t<T>>>> constexpr type(const T& rhs) noexcept : value(GL::value::ConstructPackage<type, T>(rhs.load())) {}; \
        template<uint64_t exponent> constexpr auto constexpr_pow(GL::literals::exponent_t<exponent>) const { \
            constexpr double exp = GL::cmath::constexpr_uint64_to_double(exponent); \
            return GL::PredictType_Power_t<type, exponent>(GL::cmath::constexpr_pow(load().m_bits2.val, exp)); \
        }; \
        template<typename T> constexpr GL::PredictType_CompoundUnit_t<type, T, true> operator*(T const& rhs) const; \
        template<typename T> constexpr GL::PredictType_CompoundUnit_t<type, T, false> operator/(T const& rhs) const; \
        template<typename T> constexpr GL::PredictType_AdditiveUnit_t<type, T> operator+(T const& rhs) const; \
        template<typename T> constexpr GL::PredictType_AdditiveUnit_t<type, T> operator-(T const& rhs) const; \
        constexpr type operator-() const; \
        type& operator++(); \
        type& operator--(); \
        type operator++(int); \
        type operator--(int); \
        type& operator+=(type const& rhs); \
        type& operator-=(type const& rhs); \
        type& operator*=(GL::scalar const& RHS); \
        type& operator/=(GL::scalar const& RHS); \
        template<typename T> constexpr bool operator==(T const& V) const; \
        template<typename T> constexpr bool operator<(T const& V) const; \
        template<typename T> constexpr bool operator<=(T const& V) const; \
        template<typename T> constexpr bool operator>(T const& V) const; \
        template<typename T> constexpr bool operator>=(T const& V) const; \
        template<typename T> constexpr bool operator!=(T const& V) const; \
        constexpr type floor() const; \
        constexpr type ceiling() const; \
        constexpr type abs() const; \
        constexpr type clamp(type min, type max) const; \
        constexpr type round(GL::scalar magnitude = 1.0f) const; \
        constexpr type max(type rhs) const; \
        constexpr type min(type rhs) const; \
        constexpr type mod(type rhs) const; \
        constexpr type operator%(type const& rhs) const; \
        template<typename T = type> constexpr scalar sin_fast() const; \
        template<typename T = type> constexpr scalar cos_fast() const; \
        template<typename T = type> constexpr scalar tan_fast() const; \
	};

#define DerivedUnitTypeWithMetricPrefix(type, category, Abbreviation, ratio, Translation, prefix, p_abbreviation) \
    class prefix ## type final : public value { \
    friend class value; \
	public: \
        typedef GL::value::Categories:: ## category _category; \
		constexpr static double conversion_ratio{ type::conversion_ratio * ((double)std::prefix::num / (double)std::prefix::den) }; \
        constexpr static double inverted_conversion_ratio{ 1.0 / conversion_ratio }; \
        constexpr static double conversion_translation{ Translation }; \
        constexpr static std::string_view _abbrev{ #p_abbreviation #Abbreviation }; \
        constexpr static std::string_view _name{ #prefix #type }; \
        constexpr static uint16_t base_hash{ value::si_unit::calc_si_hash(_category::unitType_m[0], _category::unitType_m[1], _category::unitType_m[2], _category::unitType_m[3], _category::unitType_m[4], _category::unitType_m[5]) }; \
        constexpr static uint16_t impl_hash{ GL::calc_impl_hash_2(conversion_ratio + conversion_translation) }; \
        constexpr static uint32_t unit_hash{ value::calculate_unit_hash(base_hash, impl_hash) }; \
        constexpr prefix ## type(long double V) noexcept : value(unit_hash, (float)V) {}; \
        constexpr prefix ## type() noexcept : value(unit_hash, 0.0f) {}; \
        constexpr explicit prefix ## type(package from) noexcept : value(from.m_bits2.unit_hash, from.m_bits2.val) {}; \
        constexpr prefix ## type(prefix ## type const& rhs) noexcept : value(rhs.load()) {}; \
        prefix ## type& operator=(const prefix ## type& rhs) noexcept { GL::value::TrySetTo<prefix ## type, prefix ## type>(*this, rhs); return *this; }; \
        prefix ## type& operator=(prefix ## type&& rhs) noexcept { GL::value::TrySetTo<prefix ## type, prefix ## type>(*this, std::forward<prefix ## type>(rhs)); return *this; }; \
        ~prefix ## type() noexcept = default; \
        constexpr explicit operator float() const{ return load().m_bits2.val; }; \
        GL::string name() const { return std::string_view(_name); }; \
        GL::string abbreviation() const { return std::string_view(_abbrev); }; \
        GL::string to_string() const { \
            auto pkg = this->packed; auto abb = abbreviation(); \
            if (abb.empty()) { \
                if (GL::value::is_scalar(pkg)) return NumStr(static_cast<double>(pkg.m_bits.val)); \
                else { \
                    std::cout << "Error " << __LINE__ << std::endl; \
                    return NumStr(static_cast<double>(pkg.m_bits.val)); \
                } \
            } \
            else return (NumStr(static_cast<double>(pkg.m_bits.val)) + " " + abb).remove_leading_and_trailing_whitespace(); \
        }; \
        friend std::ostream& operator<<(std::ostream& os, prefix ## type const& obj) { os << obj.to_string(); return os; }; \
        template<typename T, typename = std::enable_if_t<!std::is_same_v<prefix ## type, std::decay_t<T>> && !std::is_arithmetic_v<std::decay_t<T>>>> constexpr prefix ## type(const T& rhs) noexcept : value(GL::value::ConstructPackage<prefix ## type, T>(rhs.load())) {}; \
        template<uint64_t exponent> constexpr auto constexpr_pow(GL::literals::exponent_t<exponent>) const { \
            constexpr double exp = GL::cmath::constexpr_uint64_to_double(exponent); \
            return GL::PredictType_Power_t<prefix ## type, exponent>(GL::cmath::constexpr_pow(load().m_bits2.val, exp)); \
        }; \
        template<typename T> constexpr GL::PredictType_CompoundUnit_t<prefix ## type, T, true> operator*(T const& rhs) const; \
        template<typename T> constexpr GL::PredictType_CompoundUnit_t<prefix ## type, T, false> operator/(T const& rhs) const; \
        template<typename T> constexpr GL::PredictType_AdditiveUnit_t<prefix ## type, T> operator+(T const& rhs) const; \
        template<typename T> constexpr GL::PredictType_AdditiveUnit_t<prefix ## type, T> operator-(T const& rhs) const; \
        constexpr prefix ## type operator-() const; \
        prefix ## type& operator++(); \
        prefix ## type& operator--(); \
        prefix ## type operator++(int); \
        prefix ## type operator--(int); \
        prefix ## type& operator+=(prefix ## type const& rhs); \
        prefix ## type& operator-=(prefix ## type const& rhs); \
        prefix ## type& operator*=(GL::scalar const& RHS); \
        prefix ## type& operator/=(GL::scalar const& RHS); \
        template<typename T> constexpr bool operator==(T const& V) const; \
        template<typename T> constexpr bool operator<(T const& V) const; \
        template<typename T> constexpr bool operator<=(T const& V) const; \
        template<typename T> constexpr bool operator>(T const& V) const; \
        template<typename T> constexpr bool operator>=(T const& V) const; \
        template<typename T> constexpr bool operator!=(T const& V) const; \
        constexpr prefix ## type floor() const; \
        constexpr prefix ## type ceiling() const; \
        constexpr prefix ## type abs() const; \
        constexpr prefix ## type clamp(prefix ## type min, prefix ## type max) const; \
        constexpr prefix ## type round(GL::scalar magnitude = 1.0f) const; \
        constexpr prefix ## type max(prefix ## type rhs) const; \
        constexpr prefix ## type min(prefix ## type rhs) const; \
        constexpr prefix ## type mod(prefix ## type rhs) const; \
        constexpr prefix ## type operator%(prefix ## type const& rhs) const; \
        template<typename T = type> constexpr scalar sin_fast() const; \
        template<typename T = type> constexpr scalar cos_fast() const; \
        template<typename T = type> constexpr scalar tan_fast() const; \
	};
DerivedUnitList; // this loops through the definitions for DerivedUnitTypeWithMetricPrefixes() and DerivedUnitType() for all units. Change those macro definitions to change the implimentations. 
#undef DerivedUnitTypeWithMetricPrefix
#undef DerivedUnitType

    template <typename LHS, typename RHS, bool multiplication> 
    static __forceinline constexpr value::package value::compound_units_partial_constexpr(value::package lhs, value::package rhs) {
        if constexpr (is_scalar_constexpr<RHS>()) {
            if constexpr (multiplication) return value::package(value::package::bitset2{ lhs.m_bits2.unit_hash, lhs.m_bits2.val * rhs.m_bits2.val });            
            else return value::package(value::package::bitset2{ lhs.m_bits2.unit_hash, lhs.m_bits2.val / rhs.m_bits2.val });            
        }
        else {
            using rhs_cat = typename RHS::_category;
            using lhs_cat = typename LHS::_category;
            if constexpr (multiplication) {
                if constexpr (std::is_same_v<GL::value, GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>>) {
                    static impl_unit* _impl_unit = nullptr;
                    if (_impl_unit == nullptr) {
                        _impl_unit = (+[]() -> impl_unit* {
                            constexpr std::array<double, 6> new_si_unit_m{
                                lhs_cat::unitType_m[0] + rhs_cat::unitType_m[0],
                                lhs_cat::unitType_m[1] + rhs_cat::unitType_m[1],
                                lhs_cat::unitType_m[2] + rhs_cat::unitType_m[2],
                                lhs_cat::unitType_m[3] + rhs_cat::unitType_m[3],
                                lhs_cat::unitType_m[4] + rhs_cat::unitType_m[4],
                                lhs_cat::unitType_m[5] + rhs_cat::unitType_m[5],
                            };
                            constexpr uint16_t base_hash{ si_unit::calc_si_hash(new_si_unit_m[0], new_si_unit_m[1], new_si_unit_m[2], new_si_unit_m[3], new_si_unit_m[4], new_si_unit_m[5]) };
                            constexpr double desired_ratio{ (LHS::conversion_translation + LHS::conversion_ratio) * (RHS::conversion_translation + RHS::conversion_ratio) };
                            si_unit* new_si_units = &get_si_unit(new_si_unit_m[0], new_si_unit_m[1], new_si_unit_m[2], new_si_unit_m[3], new_si_unit_m[4], new_si_unit_m[5]);
                            impl_unit* _impl_unit = new_si_units->try_get_impl_unit(desired_ratio);
                            if (!_impl_unit) _impl_unit = new_si_units->try_get_nearest_impl_unit(desired_ratio);
                            if (!_impl_unit) {
                                // create new?
                                GL::string abbrev{
                                    "(" + get_default_abbreviation(new_si_unit_m[0], new_si_unit_m[1], new_si_unit_m[2], new_si_unit_m[3], new_si_unit_m[4], new_si_unit_m[5]) + ")*" + NumStr(desired_ratio)
                                };
                                impl_unit& new_impl_unit =
                                    new_si_units->get_impl_unit(desired_ratio, abbrev, abbrev);
                                _impl_unit =
                                    &new_impl_unit;
                            }
                            return _impl_unit;
                        })();
                    }

                    package out;
                    out.m_bits2.unit_hash = _impl_unit->default_bits.m_bits2.unit_hash;
                    if constexpr (RHS::conversion_translation == 0 && LHS::conversion_translation == 0)
                        out.m_bits2.val = static_cast<float>(((((static_cast<double>(lhs.m_bits2.val)) * LHS::conversion_ratio) * ((static_cast<double>(rhs.m_bits2.val)) * RHS::conversion_ratio)) / _impl_unit->ratio) - _impl_unit->translation);
                    else 
                        out.m_bits2.val = static_cast<float>(((((static_cast<double>(lhs.m_bits2.val) + LHS::conversion_translation) * LHS::conversion_ratio) * ((static_cast<double>(rhs.m_bits2.val) + RHS::conversion_translation) * RHS::conversion_ratio)) / _impl_unit->ratio) - _impl_unit->translation);
                    return out;
                } 
                else {
                    if constexpr ((RHS::conversion_translation == 0) && (LHS::conversion_translation == 0) && (GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::conversion_translation == 0)) {
                        if constexpr (GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::conversion_ratio == 1.0) {
                            if constexpr (LHS::conversion_ratio == 1.0) {
                                if constexpr (RHS::conversion_ratio == 1.0) 
                                    return value::package(value::package::bitset2{ 
                                        GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash, 
                                        lhs.m_bits2.val * rhs.m_bits2.val 
                                    });
                                else if constexpr ((RHS::conversion_ratio > 1e15) || (RHS::conversion_ratio < 1e-15))
                                    return value::package(value::package::bitset2{
                                        GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash,
                                        static_cast<float>(static_cast<double>(lhs.m_bits2.val) * static_cast<double>(rhs.m_bits2.val) * RHS::conversion_ratio)
                                    });
                                else 
                                    return value::package(value::package::bitset2{ 
                                        GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash, 
                                        lhs.m_bits2.val * rhs.m_bits2.val * (float)RHS::conversion_ratio
                                    });
                            }
                            else if constexpr (RHS::conversion_ratio == 1.0) 
                                return value::package(value::package::bitset2{ 
                                    GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash, 
                                    static_cast<float>(static_cast<double>(lhs.m_bits2.val) * LHS::conversion_ratio * static_cast<double>(rhs.m_bits2.val)) 
                                });                        
                            else {
                                constexpr double premult = LHS::conversion_ratio * RHS::conversion_ratio;
                                if constexpr (premult == 1.0) 
                                    return value::package(value::package::bitset2{
                                        GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash,
                                        lhs.m_bits2.val * rhs.m_bits2.val
                                    });  
                                else if constexpr ((premult > 1e15) || (premult < 1e-15))
                                    return value::package(value::package::bitset2{
                                        GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash,
                                        static_cast<float>(static_cast<double>(lhs.m_bits2.val) * static_cast<double>(rhs.m_bits2.val) * premult)
                                    });
                                else 
                                    return value::package(value::package::bitset2{
                                        GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash,
                                        lhs.m_bits2.val * rhs.m_bits2.val * (float)premult
                                    });                                
                            }
                        }
                        else if constexpr (LHS::conversion_ratio == 1.0) {
                            if constexpr (RHS::conversion_ratio == 1.0) 
                                return value::package(value::package::bitset2{ 
                                    GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash, 
                                    static_cast<float>(static_cast<double>(lhs.m_bits2.val) * static_cast<double>(rhs.m_bits2.val) * GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::inverted_conversion_ratio) 
                                });
                            else {
                                constexpr double premult = RHS::conversion_ratio * GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::inverted_conversion_ratio;
                                if constexpr (premult == 1.0) 
                                    return value::package(value::package::bitset2{
                                        GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash,
                                        lhs.m_bits2.val * rhs.m_bits2.val
                                    });   
                                else if constexpr ((premult > 1e15) || (premult < 1e-15))
                                    return value::package(value::package::bitset2{
                                        GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash,
                                        static_cast<float>(static_cast<double>(lhs.m_bits2.val) * static_cast<double>(rhs.m_bits2.val) * premult)
                                    }); 
                                else 
                                    return value::package(value::package::bitset2{
                                        GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash,
                                        lhs.m_bits2.val * rhs.m_bits2.val * (float)premult
                                    });                                
                            }
                        }
                        else if constexpr (RHS::conversion_ratio == 1.0) {
                            constexpr double premult = LHS::conversion_ratio * GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::inverted_conversion_ratio;
                            if constexpr (premult == 1.0) 
                                return value::package(value::package::bitset2{
                                    GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash,
                                    lhs.m_bits2.val * rhs.m_bits2.val
                                });                            
                            else if constexpr ((premult > 1e15) || (premult < 1e-15))
                                return value::package(value::package::bitset2{
                                     GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash,
                                     static_cast<float>(static_cast<double>(lhs.m_bits2.val) * static_cast<double>(rhs.m_bits2.val) * premult)
                                });
                            else
                               return value::package(value::package::bitset2{
                                    GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash,
                                    lhs.m_bits2.val * rhs.m_bits2.val * (float)premult
                                });                            
                        }
                        else {
                            constexpr double premult = LHS::conversion_ratio * RHS::conversion_ratio * GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::inverted_conversion_ratio;
                            if constexpr (premult == 1.0) 
                                return value::package(value::package::bitset2{
                                    GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash,
                                    lhs.m_bits2.val * rhs.m_bits2.val
                                });                            
                            else if constexpr ((premult > 1e15) || (premult < 1e-15))
                                return value::package(value::package::bitset2{
                                    GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash,
                                    static_cast<float>(static_cast<double>(lhs.m_bits2.val) * static_cast<double>(rhs.m_bits2.val) * premult)
                                });       
                            else 
                                return value::package(value::package::bitset2{
                                    GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash,
                                    lhs.m_bits2.val * rhs.m_bits2.val * (float)premult
                                });     
                        }
                    }
                    else 
                        return value::package(value::package::bitset2{ 
                            GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash, 
                            static_cast<float>(((((static_cast<double>(lhs.m_bits2.val) + LHS::conversion_translation) * LHS::conversion_ratio) * ((static_cast<double>(rhs.m_bits2.val) + RHS::conversion_translation) * RHS::conversion_ratio)) * GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::inverted_conversion_ratio) - GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::conversion_translation) 
                        });                    
                }
            }
            else {
                if constexpr (std::is_same_v<GL::value, GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>>) {
                    static impl_unit* _impl_unit = nullptr;
                    if (_impl_unit == nullptr) {
                        _impl_unit = (+[]() -> impl_unit* {
                            constexpr std::array<double, 6> new_si_unit_m{
                                lhs_cat::unitType_m[0] - rhs_cat::unitType_m[0],
                                lhs_cat::unitType_m[1] - rhs_cat::unitType_m[1],
                                lhs_cat::unitType_m[2] - rhs_cat::unitType_m[2],
                                lhs_cat::unitType_m[3] - rhs_cat::unitType_m[3],
                                lhs_cat::unitType_m[4] - rhs_cat::unitType_m[4],
                                lhs_cat::unitType_m[5] - rhs_cat::unitType_m[5],
                            };
                            constexpr uint16_t base_hash = si_unit::calc_si_hash(new_si_unit_m[0], new_si_unit_m[1], new_si_unit_m[2], new_si_unit_m[3], new_si_unit_m[4], new_si_unit_m[5]);
                            constexpr double desired_ratio = (LHS::conversion_translation + LHS::conversion_ratio) / (RHS::conversion_translation + RHS::conversion_ratio);
                            si_unit* new_si_units = &get_si_unit(new_si_unit_m[0], new_si_unit_m[1], new_si_unit_m[2], new_si_unit_m[3], new_si_unit_m[4], new_si_unit_m[5]);
                            impl_unit* _impl_unit = new_si_units->try_get_impl_unit(desired_ratio);
                            if (!_impl_unit) _impl_unit = new_si_units->try_get_nearest_impl_unit(desired_ratio);
                            if (!_impl_unit) {
                                GL::string abbrev{
                                    "(" + get_default_abbreviation(new_si_unit_m[0], new_si_unit_m[1], new_si_unit_m[2], new_si_unit_m[3], new_si_unit_m[4], new_si_unit_m[5]) + ")*" + NumStr(desired_ratio)
                                };
                                impl_unit& new_impl_unit =
                                    new_si_units->get_impl_unit(desired_ratio, abbrev, abbrev);
                                _impl_unit =
                                    &new_impl_unit;
                            }
                            return _impl_unit;
                        })();
                    }

                    package out;
                    out.m_bits2.unit_hash = _impl_unit->default_bits.m_bits2.unit_hash;
                    if constexpr (RHS::conversion_translation == 0 && LHS::conversion_translation == 0)
                        out.m_bits.val = static_cast<float>(((((static_cast<double>(lhs.m_bits.val)) * LHS::conversion_ratio) / ((static_cast<double>(rhs.m_bits.val)) * RHS::conversion_ratio)) / _impl_unit->ratio) - _impl_unit->translation);
                    else 
                        out.m_bits.val = static_cast<float>(((((static_cast<double>(lhs.m_bits.val) + LHS::conversion_translation) * LHS::conversion_ratio) / ((static_cast<double>(rhs.m_bits.val) + RHS::conversion_translation) * RHS::conversion_ratio)) / _impl_unit->ratio) - _impl_unit->translation);
                    return out;
                }
                else {
                    if constexpr ((RHS::conversion_translation == 0) && (LHS::conversion_translation == 0) && (GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::conversion_translation == 0)) {
                        if constexpr (GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::conversion_ratio == 1.0) {
                            if constexpr (LHS::conversion_ratio == 1.0) {
                                if constexpr (RHS::conversion_ratio == 1.0)
                                    return value::package(value::package::bitset2{ 
                                        GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash,
                                        lhs.m_bits2.val / rhs.m_bits2.val
                                    });
                                else
                                    return value::package(value::package::bitset2{ 
                                        GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash,
                                        static_cast<float>(static_cast<double>(lhs.m_bits2.val) / (static_cast<double>(rhs.m_bits2.val) * RHS::conversion_ratio))
                                    });
                            }
                            else if constexpr (RHS::conversion_ratio == 1.0)
                                return value::package(value::package::bitset2{ 
                                    GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash, 
                                    static_cast<float>(static_cast<double>(lhs.m_bits2.val) * LHS::conversion_ratio / static_cast<double>(rhs.m_bits2.val)) 
                                });
                            else {
                                constexpr double premult = LHS::conversion_ratio * RHS::inverted_conversion_ratio;
                                return value::package(value::package::bitset2{ 
                                    GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash,
                                    static_cast<float>(static_cast<double>(lhs.m_bits2.val) * premult / static_cast<double>(rhs.m_bits2.val))
                                });
                            }
                        }
                        else if constexpr (LHS::conversion_ratio == 1.0) {
                            if constexpr (RHS::conversion_ratio == 1.0)
                                return value::package(value::package::bitset2{ 
                                    GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash,
                                    static_cast<float>(static_cast<double>(lhs.m_bits2.val) / static_cast<double>(rhs.m_bits2.val) * GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::inverted_conversion_ratio)
                                });
                            else {
                                constexpr double premult = RHS::inverted_conversion_ratio * GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::inverted_conversion_ratio;
                                return value::package(value::package::bitset2{ 
                                    GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash,
                                    static_cast<float>(static_cast<double>(lhs.m_bits2.val) * premult / static_cast<double>(rhs.m_bits2.val))
                                });
                            }
                        }
                        else if constexpr (RHS::conversion_ratio == 1.0){
                            constexpr double premult = LHS::conversion_ratio * GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::inverted_conversion_ratio;
                            return value::package(value::package::bitset2{ 
                                GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash,
                                static_cast<float>(static_cast<double>(lhs.m_bits2.val) * premult / static_cast<double>(rhs.m_bits2.val))
                            });
                        }
                        else {
                            constexpr double premult = LHS::conversion_ratio * RHS::inverted_conversion_ratio * GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::inverted_conversion_ratio;
                            return value::package(value::package::bitset2{ 
                                GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash,
                                static_cast<float>(static_cast<double>(lhs.m_bits2.val) * premult / static_cast<double>(rhs.m_bits2.val))
                            });
                        }
                    }
                    else
                        return value::package(value::package::bitset2{ 
                            GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::unit_hash,
                            static_cast<float>(((((static_cast<double>(lhs.m_bits2.val) + LHS::conversion_translation) * LHS::conversion_ratio) / ((static_cast<double>(rhs.m_bits2.val) + RHS::conversion_translation) * RHS::conversion_ratio)) * GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::inverted_conversion_ratio) - GL::PredictType_CompoundUnit_t<LHS, RHS, multiplication>::conversion_translation)
                        });
                }
            }
        }
    };

#define DerivedUnitType(type, category, abbreviation, Ratio, Translation) \
    template<typename T> __forceinline constexpr GL::PredictType_CompoundUnit_t<type, T, true> type::operator*(T const& rhs) const { \
        if constexpr (std::is_base_of_v<GL::value, T> && !std::is_same_v<GL::value, T>){ \
            if constexpr (std::is_same_v<GL::value, GL::PredictType_CompoundUnit_t<type, T, true>>) { \
                 return value(compound_units_partial_constexpr< type, T, true >(this->load(), rhs.load())); \
            } else { \
                 return GL::PredictType_CompoundUnit_t<type, T, true>(compound_units_partial_constexpr< type, T, true >(this->load(), rhs.load())); \
            } \
        } \
        else if constexpr (std::is_same_v<GL::value, T>){ \
            return value(compound_units< true >(this->load(), rhs.load())); \
        } \
        else { \
            if constexpr (std::is_same_v<GL::value, GL::PredictType_CompoundUnit_t<type, GL::scalar, true>>) { \
                 return value(compound_units_partial_constexpr< type, GL::scalar, true >(this->load(), GL::scalar((long double)(float)rhs).load())); \
            } else { \
                 return GL::PredictType_CompoundUnit_t<type, GL::scalar, true>(compound_units_partial_constexpr< type, GL::scalar, true >(this->load(), GL::scalar((long double)(float)rhs).load())); \
            } \
        } \
    }; \
    template<typename T> __forceinline constexpr GL::PredictType_CompoundUnit_t<type, T, false> type::operator/(T const& rhs) const { \
        if constexpr (std::is_base_of_v<GL::value, T> && !std::is_same_v<GL::value, T>){ \
            if constexpr (std::is_same_v<GL::value, GL::PredictType_CompoundUnit_t<type, T, false>>) { \
                 return value(compound_units_partial_constexpr< type, T, false >(this->load(), rhs.load())); \
            } else { \
                 return GL::PredictType_CompoundUnit_t<type, T, false>(compound_units_partial_constexpr< type, T, false >(this->load(), rhs.load())); \
            } \
        } \
        else if constexpr (std::is_same_v<GL::value, T>){ \
            return value(compound_units< false >(this->load(), rhs.load())); \
        } \
        else { \
            if constexpr (std::is_same_v<GL::value, GL::PredictType_CompoundUnit_t<type, GL::scalar, false>>) { \
                 return value(compound_units_partial_constexpr< type, GL::scalar, false >(this->load(), GL::scalar((long double)(float)rhs).load())); \
            } else { \
                 return GL::PredictType_CompoundUnit_t<type, GL::scalar, false>(compound_units_partial_constexpr< type, GL::scalar, false >(this->load(), GL::scalar((long double)(float)rhs).load())); \
            } \
        } \
    }; \
    template<typename T> __forceinline constexpr GL::PredictType_AdditiveUnit_t<type, T> type::operator+(T const& rhs) const { \
        if constexpr (std::is_base_of_v<GL::value, T> && !std::is_same_v<GL::value, T>){ \
            if constexpr (std::is_same_v<GL::value, GL::PredictType_AdditiveUnit_t<type, T>>) { \
                 return value(add_units_partial_constexpr< type, T, true >(this->load(), rhs.load())); \
            } else { \
                 return GL::PredictType_AdditiveUnit_t<type, T>(add_units_partial_constexpr< type, T, true >(this->load(), rhs.load())); \
            } \
        } \
        else if constexpr (std::is_same_v<GL::value, T>){ \
            return type(value(*this) + value(rhs)); \
        } \
        else { \
            if constexpr (std::is_same_v<GL::value, GL::PredictType_AdditiveUnit_t<type, GL::scalar>>) { \
                 return value(add_units_partial_constexpr< type, GL::scalar, true >(this->load(), GL::scalar((long double)(float)rhs).load())); \
            } else { \
                 return GL::PredictType_AdditiveUnit_t<type, GL::scalar>(add_units_partial_constexpr< type, GL::scalar, true >(this->load(), GL::scalar((long double)(float)rhs).load())); \
            } \
        } \
    }; \
    template<typename T> __forceinline constexpr GL::PredictType_AdditiveUnit_t<type, T> type::operator-(T const& rhs) const { \
        if constexpr (std::is_base_of_v<GL::value, T> && !std::is_same_v<GL::value, T>){ \
            if constexpr (std::is_same_v<GL::value, GL::PredictType_AdditiveUnit_t<type, T>>) { \
                 return value(add_units_partial_constexpr< type, T, false >(this->load(), rhs.load())); \
            } else { \
                 return GL::PredictType_AdditiveUnit_t<type, T>(add_units_partial_constexpr< type, T, false >(this->load(), rhs.load())); \
            } \
        } \
        else if constexpr (std::is_same_v<GL::value, T>){ \
            return type(value(*this) - value(rhs)); \
        } \
        else { \
            if constexpr (std::is_same_v<GL::value, GL::PredictType_AdditiveUnit_t<type, GL::scalar>>) { \
                 return value(add_units_partial_constexpr< type, GL::scalar, false >(this->load(), GL::scalar((long double)(float)rhs).load())); \
            } else { \
                 return GL::PredictType_AdditiveUnit_t<type, GL::scalar>(add_units_partial_constexpr< type, GL::scalar, false >(this->load(), GL::scalar((long double)(float)rhs).load())); \
            } \
        } \
    }; \
    __forceinline constexpr type type::operator-() const { return type(GL::value::package(GL::value::package::bitset2{ unit_hash, -load().m_bits2.val })); }; \
    __forceinline type& type::operator++(){ (void)Update([](float init) -> float { return init + 1; }); return *this; }; \
    __forceinline type& type::operator--(){ (void)Update([](float init) -> float { return init - 1; }); return *this; }; \
    __forceinline type& type::operator+=(type const& rhs){ (void)Update([v = (float)rhs](float init) -> float { return init + v; }); return *this; }; \
    __forceinline type& type::operator-=(type const& rhs){ (void)Update([v = (float)rhs](float init) -> float { return init -+ v; }); return *this; }; \
    __forceinline type type::operator++(int){ return type(Update([](float init) -> float { return init + 1; })); }; \
    __forceinline type type::operator--(int){ return type(Update([](float init) -> float { return init - 1; })); }; \
    __forceinline type& type::operator*=(GL::scalar const& RHS) { \
        (void)UpdatePackage([rhs = RHS.load()](package Old) -> package { \
            return compound_units_partial_constexpr< type, GL::scalar, true >(Old, rhs); \
        }); return *this; \
    }; \
    __forceinline type& type::operator/=(GL::scalar const& RHS) { \
        (void)UpdatePackage([rhs = RHS.load()](package Old)->package { \
            return compound_units_partial_constexpr< type, GL::scalar, false >(Old, rhs); \
        }); return *this; \
    }; \
    template<typename T> __forceinline constexpr bool type::operator==(T const& V) const { \
        if constexpr (std::is_base_of_v<GL::value, T> && !std::is_same_v<GL::value, T>){ \
            return GL::cmath::constexpr_abs(load().m_bits2.val - cast_partial_constexpr<T, type>(V.load()).m_bits2.val) < 0.000001f; \
        } \
        else { \
            return do_comparison([](float const& lhs, float const& rhs) -> bool { return std::abs(lhs - rhs) < 0.000001; }, *this, V); \
        } \
    }; \
    template<typename T> __forceinline constexpr bool type::operator<(T const& V) const { \
        if constexpr (std::is_base_of_v<GL::value, T> && !std::is_same_v<GL::value, T>){ \
            return load().m_bits2.val < cast_partial_constexpr<T, type>(V.load()).m_bits2.val; \
        } \
        else { \
            return do_comparison(+[](float const& lhs, float const& rhs) -> bool { return lhs < rhs; }, *this, V); \
        } \
    }; \
    template<typename T> __forceinline constexpr bool type::operator<=(T const& V) const { \
        if constexpr (std::is_base_of_v<GL::value, T> && !std::is_same_v<GL::value, T>){ \
            return load().m_bits2.val <= cast_partial_constexpr<T, type>(V.load()).m_bits2.val; \
        } \
        else { \
            return do_comparison(+[](float const& lhs, float const& rhs) -> bool { return lhs <= rhs; }, *this, V); \
        } \
    }; \
    template<typename T> __forceinline constexpr bool type::operator>(T const& V) const { \
        return !operator<=(V); \
    }; \
    template<typename T> __forceinline constexpr bool type::operator>=(T const& V) const { \
        return !operator<(V); \
    }; \
    template<typename T> __forceinline constexpr bool type::operator!=(T const& V) const { \
        return !operator==(V); \
    }; \
    __forceinline constexpr type type::floor() const { return type(GL::value::package(GL::value::package::bitset2{ unit_hash, GL::cmath::constexpr_floor(load().m_bits2.val) })); }; \
    __forceinline constexpr type type::ceiling() const { return type(GL::value::package(GL::value::package::bitset2{ unit_hash, GL::cmath::constexpr_floor(load().m_bits2.val + 1.0f) })); }; \
    __forceinline constexpr type type::abs() const { return type(GL::value::package(GL::value::package::bitset2{ unit_hash, GL::cmath::constexpr_abs(load().m_bits2.val) })); }; \
    __forceinline constexpr type type::clamp(type min, type max) const { return type(GL::value::package(GL::value::package::bitset2{ unit_hash, GL::cmath::constexpr_clamp(load().m_bits2.val, min.load().m_bits2.val, max.load().m_bits2.val) })); }; \
    __forceinline constexpr type type::round(GL::scalar magnitude) const { return type(GL::value::package(GL::value::package::bitset2{ unit_hash, GL::cmath::constexpr_floor((load().m_bits2.val / magnitude.load().m_bits2.val)+0.5f)*magnitude.load().m_bits2.val })); }; \
    __forceinline constexpr type type::max(type rhs) const { return type(GL::value::package(GL::value::package::bitset2{ unit_hash, (load().m_bits2.val > rhs.load().m_bits2.val) ? load().m_bits2.val : rhs.load().m_bits2.val })); }; \
    __forceinline constexpr type type::min(type rhs) const { return type(GL::value::package(GL::value::package::bitset2{ unit_hash, (load().m_bits2.val < rhs.load().m_bits2.val) ? load().m_bits2.val : rhs.load().m_bits2.val })); }; \
    __forceinline constexpr type type::mod(type rhs) const{ return *this - (*this / rhs).floor() * rhs; }; \
    __forceinline constexpr type type::operator%(type const& rhs) const{ return mod(rhs); }; \
    template<typename T> __forceinline constexpr scalar type::sin_fast() const { \
        if constexpr (type::unit_hash == GL::radian::unit_hash) return GL::cmath::constexpr_sin(load().m_bits2.val); \
        else if constexpr (type::unit_hash == GL::degree::unit_hash) return GL::cmath::constexpr_sin(load().m_bits2.val * (float)GL::degree::conversion_ratio); \
        else static_assert(false, "Provided type must be convertable to radians for trig functions, and may not be scalar due to ambiguity of the type"); \
    }; \
    template<typename T> __forceinline constexpr scalar type::cos_fast() const { \
        if constexpr (type::unit_hash == GL::radian::unit_hash) return GL::cmath::constexpr_sin(load().m_bits2.val + 3.141592653589793238462643383279502884197169399375105820974944f / 2.0f); \
        else if constexpr (type::unit_hash == GL::degree::unit_hash) return GL::cmath::constexpr_sin((load().m_bits2.val * (float)GL::degree::conversion_ratio) + 3.141592653589793238462643383279502884197169399375105820974944f / 2.0f); \
        else static_assert(false, "Provided type must be convertable to radians for trig functions, and may not be scalar due to ambiguity of the type"); \
    }; \
    template<typename T> __forceinline constexpr scalar type::tan_fast() const { const scalar s = sin_fast(); const scalar c = GL::cmath::constexpr_sqrt(1.0f - ((float)s * (float)s)); return s / c; };


    // template definitions for dynamicly-typed constexpr units
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> template<uint64_t exponent> 
    __forceinline constexpr GL::PredictType_Power_t<instantiated_unit_type<Category, DesiredRatio, BaseHash>, exponent> instantiated_unit_type<Category, DesiredRatio, BaseHash>::constexpr_pow(GL::literals::exponent_t<exponent>) const {
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        constexpr double exp = GL::cmath::constexpr_uint64_to_double(exponent);
        return GL::PredictType_Power_t<type, exponent>(GL::cmath::constexpr_pow(load().m_bits2.val, exp));
    };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> template<typename T>
    __forceinline constexpr GL::PredictType_CompoundUnit_t<instantiated_unit_type<Category, DesiredRatio, BaseHash>, T, true> instantiated_unit_type<Category, DesiredRatio, BaseHash>::operator*(T const& rhs) const { 
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type;
        if constexpr (std::is_base_of_v<GL::value, T> && !std::is_same_v<GL::value, T>){ 
            if constexpr (std::is_same_v<GL::value, GL::PredictType_CompoundUnit_t<type, T, true>>) { 
                 return value(compound_units_partial_constexpr< type, T, true >(this->load(), rhs.load())); 
            } else { 
                 return GL::PredictType_CompoundUnit_t<type, T, true>(compound_units_partial_constexpr< type, T, true >(this->load(), rhs.load()));
            } 
        } 
        else if constexpr (std::is_same_v<GL::value, T>){ 
            return value(compound_units< true >(this->load(), rhs.load())); 
        } 
        else { 
            if constexpr (std::is_same_v<GL::value, GL::PredictType_CompoundUnit_t<type, GL::scalar, true>>) { 
                 return value(compound_units_partial_constexpr< type, GL::scalar, true >(this->load(), GL::scalar((long double)(float)rhs).load())); 
            } else { 
                 return GL::PredictType_CompoundUnit_t<type, GL::scalar, true>(compound_units_partial_constexpr< type, GL::scalar, true >(this->load(), GL::scalar((long double)(float)rhs).load())); 
            } 
        } 
    }; 
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> template<typename T>
    __forceinline constexpr GL::PredictType_CompoundUnit_t<instantiated_unit_type<Category, DesiredRatio, BaseHash>, T, false> instantiated_unit_type<Category, DesiredRatio, BaseHash>::operator/(T const& rhs) const {
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type;
        if constexpr (std::is_base_of_v<GL::value, T> && !std::is_same_v<GL::value, T>) {
            if constexpr (std::is_same_v<GL::value, GL::PredictType_CompoundUnit_t<type, T, false>>) {
                return value(compound_units_partial_constexpr< type, T, false >(this->load(), rhs.load()));
            }
            else {
                return GL::PredictType_CompoundUnit_t<type, T, false>(compound_units_partial_constexpr< type, T, false >(this->load(), rhs.load()));
            }
        }
        else if constexpr (std::is_same_v<GL::value, T>) {
            return value(compound_units< false >(this->load(), rhs.load()));
        }
        else {
            if constexpr (std::is_same_v<GL::value, GL::PredictType_CompoundUnit_t<type, GL::scalar, false>>) {
                return value(compound_units_partial_constexpr< type, GL::scalar, false >(this->load(), GL::scalar((long double)(float)rhs).load()));
            }
            else {
                return GL::PredictType_CompoundUnit_t<type, GL::scalar, false>(compound_units_partial_constexpr< type, GL::scalar, false >(this->load(), GL::scalar((long double)(float)rhs).load()));
            }
        }
    };    
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> template<typename T> 
    __forceinline constexpr GL::PredictType_AdditiveUnit_t<instantiated_unit_type<Category, DesiredRatio, BaseHash>, T> instantiated_unit_type<Category, DesiredRatio, BaseHash>::operator+(T const& rhs) const {
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        if constexpr (std::is_base_of_v<GL::value, T> && !std::is_same_v<GL::value, T>){
            if constexpr (std::is_same_v<GL::value, GL::PredictType_AdditiveUnit_t<type, T>>) {
                 return value(add_units_partial_constexpr< type, T, true >(this->load(), rhs.load()));
            } else {
                 return GL::PredictType_AdditiveUnit_t<type, T>(add_units_partial_constexpr< type, T, true >(this->load(), rhs.load()));
            }
        }
        else if constexpr (std::is_same_v<GL::value, T>){
            return type(value(*this) + value(rhs));
        }
        else {
            if constexpr (std::is_same_v<GL::value, GL::PredictType_AdditiveUnit_t<type, GL::scalar>>) {
                 return value(add_units_partial_constexpr< type, GL::scalar, true >(this->load(), GL::scalar((long double)(float)rhs).load()));
            } else {
                 return GL::PredictType_AdditiveUnit_t<type, GL::scalar>(add_units_partial_constexpr< type, GL::scalar, true >(this->load(), GL::scalar((long double)(float)rhs).load()));
            }
        }
    };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> template<typename T> 
    __forceinline constexpr GL::PredictType_AdditiveUnit_t<instantiated_unit_type<Category, DesiredRatio, BaseHash>, T> instantiated_unit_type<Category, DesiredRatio, BaseHash>::operator-(T const& rhs) const {
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        if constexpr (std::is_base_of_v<GL::value, T> && !std::is_same_v<GL::value, T>){
            if constexpr (std::is_same_v<GL::value, GL::PredictType_AdditiveUnit_t<type, T>>) {
                 return value(add_units_partial_constexpr< type, T, false >(this->load(), rhs.load()));
            } else {
                 return GL::PredictType_AdditiveUnit_t<type, T>(add_units_partial_constexpr< type, T, false >(this->load(), rhs.load()));
            }
        }
        else if constexpr (std::is_same_v<GL::value, T>){
            return type(value(*this) - value(rhs));
        }
        else {
            if constexpr (std::is_same_v<GL::value, GL::PredictType_AdditiveUnit_t<type, GL::scalar>>) {
                 return value(add_units_partial_constexpr< type, GL::scalar, false >(this->load(), GL::scalar((long double)(float)rhs).load()));
            } else {
                 return GL::PredictType_AdditiveUnit_t<type, GL::scalar>(add_units_partial_constexpr< type, GL::scalar, false >(this->load(), GL::scalar((long double)(float)rhs).load()));
            }
        }
    };    
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash>     
    __forceinline constexpr instantiated_unit_type<Category, DesiredRatio, BaseHash> instantiated_unit_type<Category, DesiredRatio, BaseHash>::operator-() const { 
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type;
        return type(GL::value::package(GL::value::package::bitset2{ unit_hash, -load().m_bits2.val })); 
    };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> 
    __forceinline instantiated_unit_type<Category, DesiredRatio, BaseHash>& instantiated_unit_type<Category, DesiredRatio, BaseHash>::operator++(){ 
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type;
        (void)Update([](float init) -> float { return init + 1; }); return *this; 
    };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> 
    __forceinline instantiated_unit_type<Category, DesiredRatio, BaseHash>& instantiated_unit_type<Category, DesiredRatio, BaseHash>::operator--(){ 
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        (void)Update([](float init) -> float { return init - 1; }); return *this; };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> 
    __forceinline instantiated_unit_type<Category, DesiredRatio, BaseHash>& instantiated_unit_type<Category, DesiredRatio, BaseHash>::operator+=(instantiated_unit_type<Category, DesiredRatio, BaseHash> const& rhs){ 
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        (void)Update([v = (float)rhs](float init) -> float { return init + v; }); return *this; };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> 
    __forceinline instantiated_unit_type<Category, DesiredRatio, BaseHash>& instantiated_unit_type<Category, DesiredRatio, BaseHash>::operator-=(instantiated_unit_type<Category, DesiredRatio, BaseHash> const& rhs){ 
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        (void)Update([v = (float)rhs](float init) -> float { return init -+ v; }); return *this; };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> 
    __forceinline instantiated_unit_type<Category, DesiredRatio, BaseHash> instantiated_unit_type<Category, DesiredRatio, BaseHash>::operator++(int){ 
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        return type(Update([](float init) -> float { return init + 1; })); };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> 
    __forceinline instantiated_unit_type<Category, DesiredRatio, BaseHash> instantiated_unit_type<Category, DesiredRatio, BaseHash>::operator--(int){ 
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        return type(Update([](float init) -> float { return init - 1; })); };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> 
    __forceinline instantiated_unit_type<Category, DesiredRatio, BaseHash>& instantiated_unit_type<Category, DesiredRatio, BaseHash>::operator*=(GL::scalar const& RHS) {
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        (void)UpdatePackage([rhs = RHS.load()](package Old) -> package {
            return compound_units_partial_constexpr< type, GL::scalar, true >(Old, rhs);
        }); return *this;
    };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> 
    __forceinline instantiated_unit_type<Category, DesiredRatio, BaseHash>& instantiated_unit_type<Category, DesiredRatio, BaseHash>::operator/=(GL::scalar const& RHS) {
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        (void)UpdatePackage([rhs = RHS.load()](package Old)->package {
            return compound_units_partial_constexpr< type, GL::scalar, false >(Old, rhs);
        }); return *this;
    };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> template<typename T> 
    __forceinline constexpr bool instantiated_unit_type<Category, DesiredRatio, BaseHash>::operator==(T const& V) const {
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        if constexpr (std::is_base_of_v<GL::value, T> && !std::is_same_v<GL::value, T>){
            return GL::cmath::constexpr_abs(load().m_bits2.val - cast_partial_constexpr<T, type>(V.load()).m_bits2.val) < 0.000001f;
        }
        else {
            return do_comparison([](float const& lhs, float const& rhs) -> bool { return std::abs(lhs - rhs) < 0.000001; }, *this, V);
        }
    };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> template<typename T> 
    __forceinline constexpr bool instantiated_unit_type<Category, DesiredRatio, BaseHash>::operator<(T const& V) const {
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        if constexpr (std::is_base_of_v<GL::value, T> && !std::is_same_v<GL::value, T>){
            return load().m_bits2.val < cast_partial_constexpr<T, type>(V.load()).m_bits2.val;
        }
        else {
            return do_comparison(+[](float const& lhs, float const& rhs) -> bool { return lhs < rhs; }, *this, V);
        }
    };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> template<typename T> 
    __forceinline constexpr bool instantiated_unit_type<Category, DesiredRatio, BaseHash>::operator<=(T const& V) const {
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        if constexpr (std::is_base_of_v<GL::value, T> && !std::is_same_v<GL::value, T>){
            return load().m_bits2.val <= cast_partial_constexpr<T, type>(V.load()).m_bits2.val;
        }
        else {
            return do_comparison(+[](float const& lhs, float const& rhs) -> bool { return lhs <= rhs; }, *this, V);
        }
    };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> template<typename T> 
    __forceinline constexpr bool instantiated_unit_type<Category, DesiredRatio, BaseHash>::operator>(T const& V) const {
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        return !operator<=(V);
    };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> template<typename T> 
    __forceinline constexpr bool instantiated_unit_type<Category, DesiredRatio, BaseHash>::operator>=(T const& V) const {
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        return !operator<(V);
    };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> template<typename T> 
    __forceinline constexpr bool instantiated_unit_type<Category, DesiredRatio, BaseHash>::operator!=(T const& V) const {
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        return !operator==(V);
    };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> 
    __forceinline constexpr instantiated_unit_type<Category, DesiredRatio, BaseHash> instantiated_unit_type<Category, DesiredRatio, BaseHash>::floor() const { 
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        return type(GL::value::package(GL::value::package::bitset2{ unit_hash, GL::cmath::constexpr_floor(load().m_bits2.val) })); };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> 
    __forceinline constexpr instantiated_unit_type<Category, DesiredRatio, BaseHash> instantiated_unit_type<Category, DesiredRatio, BaseHash>::ceiling() const { 
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        return type(GL::value::package(GL::value::package::bitset2{ unit_hash, GL::cmath::constexpr_floor(load().m_bits2.val + 1.0f) })); };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> 
    __forceinline constexpr instantiated_unit_type<Category, DesiredRatio, BaseHash> instantiated_unit_type<Category, DesiredRatio, BaseHash>::abs() const { 
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        return type(GL::value::package(GL::value::package::bitset2{ unit_hash, GL::cmath::constexpr_abs(load().m_bits2.val) })); };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> 
    __forceinline constexpr instantiated_unit_type<Category, DesiredRatio, BaseHash> instantiated_unit_type<Category, DesiredRatio, BaseHash>::clamp(instantiated_unit_type<Category, DesiredRatio, BaseHash> min, instantiated_unit_type<Category, DesiredRatio, BaseHash> max) const { 
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        return type(GL::value::package(GL::value::package::bitset2{ unit_hash, GL::cmath::constexpr_clamp(load().m_bits2.val, min.load().m_bits2.val, max.load().m_bits2.val) })); };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> 
    __forceinline constexpr instantiated_unit_type<Category, DesiredRatio, BaseHash> instantiated_unit_type<Category, DesiredRatio, BaseHash>::round(GL::scalar magnitude) const { 
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        return type(GL::value::package(GL::value::package::bitset2{ unit_hash, GL::cmath::constexpr_floor((load().m_bits2.val / magnitude.load().m_bits2.val)+0.5f)*magnitude.load().m_bits2.val })); };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> 
    __forceinline constexpr instantiated_unit_type<Category, DesiredRatio, BaseHash> instantiated_unit_type<Category, DesiredRatio, BaseHash>::max(instantiated_unit_type<Category, DesiredRatio, BaseHash> rhs) const { 
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        return type(GL::value::package(GL::value::package::bitset2{unit_hash, (load().m_bits2.val > rhs.load().m_bits2.val) ? load().m_bits2.val : rhs.load().m_bits2.val})); };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> 
    __forceinline constexpr instantiated_unit_type<Category, DesiredRatio, BaseHash> instantiated_unit_type<Category, DesiredRatio, BaseHash>::min(instantiated_unit_type<Category, DesiredRatio, BaseHash> rhs) const { 
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        return type(GL::value::package(GL::value::package::bitset2{ unit_hash, (load().m_bits2.val < rhs.load().m_bits2.val) ? load().m_bits2.val : rhs.load().m_bits2.val })); };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> 
    __forceinline constexpr instantiated_unit_type<Category, DesiredRatio, BaseHash> instantiated_unit_type<Category, DesiredRatio, BaseHash>::mod(instantiated_unit_type<Category, DesiredRatio, BaseHash> rhs) const{ 
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        return *this - (*this / rhs).floor() * rhs; };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> 
    __forceinline constexpr instantiated_unit_type<Category, DesiredRatio, BaseHash> instantiated_unit_type<Category, DesiredRatio, BaseHash>::operator%(instantiated_unit_type<Category, DesiredRatio, BaseHash> const& rhs) const{ 
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        return mod(rhs); };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> template<typename T> 
    __forceinline constexpr scalar instantiated_unit_type<Category, DesiredRatio, BaseHash>::sin_fast() const {
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        if constexpr (type::unit_hash == GL::radian::unit_hash) return GL::cmath::constexpr_sin(load().m_bits2.val);
        else if constexpr (type::unit_hash == GL::degree::unit_hash) return GL::cmath::constexpr_sin(load().m_bits2.val * (float)GL::degree::conversion_ratio);
        else static_assert(false, "Provided type must be convertable to radians for trig functions, and may not be scalar due to ambiguity of the type");
    };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> template<typename T> 
    __forceinline constexpr scalar instantiated_unit_type<Category, DesiredRatio, BaseHash>::cos_fast() const {
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        if constexpr (type::unit_hash == GL::radian::unit_hash) return GL::cmath::constexpr_sin(load().m_bits2.val + 3.141592653589793238462643383279502884197169399375105820974944f / 2.0f);
        else if constexpr (type::unit_hash == GL::degree::unit_hash) return GL::cmath::constexpr_sin((load().m_bits2.val * (float)GL::degree::conversion_ratio) + 3.141592653589793238462643383279502884197169399375105820974944f / 2.0f);
        else static_assert(false, "Provided type must be convertable to radians for trig functions, and may not be scalar due to ambiguity of the type");
    };
    template <typename Category, uint64_t DesiredRatio, uint16_t BaseHash> template<typename T> 
    __forceinline constexpr scalar instantiated_unit_type<Category, DesiredRatio, BaseHash>::tan_fast() const { 
        typedef instantiated_unit_type<Category, DesiredRatio, BaseHash> type; 
        const scalar s = sin_fast(); const scalar c = GL::cmath::constexpr_sqrt(1.0f - ((float)s * (float)s)); return s / c;
    };





#define DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, translation, prefix, p_abbreviation) \
    DerivedUnitType(prefix ## type, category, p_abbreviation ## abbreviation, ratio, translation);
DerivedUnitList; // this loops through the definitions for DerivedUnitTypeWithMetricPrefixes() and DerivedUnitType() for all units. Change thosse macro definitions to change the implimentations. 
#undef DerivedUnitTypeWithMetricPrefix
#undef DerivedUnitType

#undef DerivedUnitTypeWithMetricPrefixes
#undef CalculateMetricPrefixV
};

#define DerivedUnitType(type, category, abbreviation, ratio, translation) \
    namespace std { template<> class numeric_limits<GL::type> { public: \
	    static constexpr double min() { return std::numeric_limits<float>::min(); } \
	    static constexpr double max() { return std::numeric_limits<float>::max(); } \
	    static constexpr double lowest() { return std::numeric_limits<float>::lowest(); } \
	    static constexpr bool is_integer = std::numeric_limits<float>::is_integer; \
	    static constexpr bool is_signed = std::numeric_limits<float>::is_signed; }; \
    }; namespace GL{ namespace literals { \
	        __forceinline static constexpr auto operator""_ ## abbreviation (long double d) { return GL::type(d); } \
	        __forceinline static constexpr auto operator""_ ## abbreviation (unsigned long long d) { return GL::type((long double)d); } \
    } };

#define DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, translation, prefix, p_abbreviation) \
    DerivedUnitType(prefix ## type, category, p_abbreviation ## abbreviation, ratio, translation);

#define DerivedUnitTypeWithMetricPrefixes(type, category, abbreviation, ratio, translation) \
	DerivedUnitType(type, category, abbreviation, ratio, translation); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, translation, femto, f); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, translation, pico, p); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, translation, nano, n); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, translation, micro, u); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, translation, milli, m); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, translation, centi, c); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, translation, deci, d); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, translation, deca, da); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, translation, hecto, h); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, translation, kilo, k); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, translation, mega, M); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, translation, giga, G); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, translation, tera, T); \
	DerivedUnitTypeWithMetricPrefix(type, category, abbreviation, ratio, translation, peta, P)

    DerivedUnitList;

#undef DerivedUnitTypeWithMetricPrefixes
#undef DerivedUnitTypeWithMetricPrefix
#undef DerivedUnitType

    namespace GL {
        class constants {
        private:
            static constexpr long double _pi = 3.141592653589793238462643383279502884197169399375105820974944l;
            static constexpr long double _pi_over_2 = _pi / 2.0l;
            //static constexpr inline double pow(double x, unsigned long long y) noexcept {
            //    return y == 0 ? 1.0 : x * pow(x, y - 1);
            //};

            //template<int power> 
            //static inline constexpr double cpow(double V) noexcept {
            //    static_assert(power >= 0, "cpow cannot accept negative numbers. Try pow instead.");
            //    return pow(V, power);
            //};

        public:
#pragma push_macro("pi")
#undef pi
            /* PI (equal to 180 degrees) */
            static constexpr GL::radian
                pi() {
                return _pi;
            };
            /* PI (equal to 3.14159...) */
            static constexpr GL::scalar
                pi_n() {
                return _pi;
            };
#pragma pop_macro("pi")

            /* equal to 90 degrees */
            static constexpr GL::radian
                half_pi() {
                return _pi_over_2;
            };

            /* speed of light in a vacuum (m/s) */
            static constexpr GL::meters_per_second
                c() {
                return 299792458.0l;
            };

            /* ( m^3 / (kg * s^2) ) */
            static auto
                G() {
                using namespace literals;
                return 6.67408e-11_cu_m / (1_kg * 1_s * 1_s);
            };

            /* acceleration due to gravity ( m/s^2 ) */
            static constexpr GL::meters_per_second_squared
                g() {
                return 9.8067l;
            };

            /* density of water ( kg/m^3 ) */
            static constexpr GL::kilograms_per_cubic_meter
                d() {
                return 998.57l;
            };

            /* Kinematic viscosity of water @ 20 deg C(sq ft / sec) */
            static constexpr GL::square_meter_per_second
                kv() {
                using namespace literals;
                return 1.1E-5_sq_ft / 1_s;
            };
        };

        __forceinline GL::scalar value::sin() const {
            value::package copied = this->packed;
            if (copied.m_bits.si_unit == 0) {
                throw std::runtime_error(GL::string("Provided type ('" + abbreviation(copied) + "') must be convertable to radians for trig functions, and may not be scalar due to ambiguity of the type").to_string());
            }
            return std::sin(GL::radian(GL::value(copied)).operator float());
        };
        __forceinline GL::scalar value::cos() const {
            value::package copied = this->packed;
            if (copied.m_bits.si_unit == 0) {
                throw std::runtime_error(GL::string("Provided type ('" + abbreviation(copied) + "') must be convertable to radians for trig functions, and may not be scalar due to ambiguity of the type").to_string());
            }
            return std::cos(GL::radian(GL::value(copied)).operator float());
        };
        __forceinline GL::scalar value::tan() const {
            value::package copied = this->packed;
            if (copied.m_bits.si_unit == 0) {
                throw std::runtime_error(GL::string("Provided type ('" + abbreviation(copied) + "') must be convertable to radians for trig functions, and may not be scalar due to ambiguity of the type").to_string());
            }
            return std::tan(GL::radian(GL::value(copied)).operator float());
        };
        __forceinline GL::radian value::asin() const {
            package copied = this->packed;
            value::confirm_is_scalar(copied);
            return GL::radian(std::asin(fwrap(copied.m_bits.val, -1.0f, 1.0f)));
        };
        __forceinline GL::radian value::acos() const {
            value::package copied = this->packed;
            value::confirm_is_scalar(copied);
            return GL::radian(std::acos(fwrap(copied.m_bits.val, -1.0f, 1.0f)));
        };
        __forceinline GL::radian value::atan() const {
            package copied = this->packed;
            value::confirm_is_scalar(copied);
            return GL::radian(std::atan(copied.m_bits.val));
        };
        __forceinline scalar value::sin_fast() const {
            value::package copied = load();
            if (copied.m_bits2.unit_hash == GL::radian::unit_hash) {
                return GL::cmath::constexpr_sin(copied.m_bits2.val);
            }
            else if (copied.m_bits2.unit_hash == GL::degree::unit_hash) {
                return GL::cmath::constexpr_sin(copied.m_bits2.val * (float)GL::degree::conversion_ratio);
            }
            else {
                if (copied.m_bits.si_unit == 0) {
                    throw std::runtime_error(GL::string("Provided type ('" + abbreviation(copied) + "') must be convertable to radians for trig functions, and may not be scalar due to ambiguity of the type").to_string());
                }
                return std::sin(GL::radian(GL::value(std::move(copied))).operator float());
            }
        };

    };


#endif