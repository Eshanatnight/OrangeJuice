#include "orange/mandarin_deencryptor.hpp"

#include "endian_io.hpp"
#include "orange/base64.hpp"
#include "orange/crypto.hpp"
#include "orange/mandarin_file.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace orange {
namespace {

constexpr std::uint8_t KEY_TYPE = 0x14;
constexpr std::size_t CONTAINER_CAPACITY = 0x20;

constexpr std::size_t HEADER_DATA_KEY_COUNT = 0x4;
constexpr std::size_t HEADER_DATA_KEY_SIZE_IN_ULONGS = 0x8;
constexpr std::size_t HEADER_FOOTER_SIZE_IN_BYTES = 0x10;
constexpr std::size_t HEADER_DATA_SIZE_IN_BYTES =
    2u * HEADER_DATA_KEY_COUNT * HEADER_DATA_KEY_SIZE_IN_ULONGS * sizeof(std::uint64_t) + HEADER_FOOTER_SIZE_IN_BYTES;
constexpr std::size_t CHECKSUM_CONTAINER_CAPACITY_IN_BYTES = HEADER_DATA_KEY_COUNT * sizeof(std::uint64_t);

using Container = std::array<std::uint64_t, CONTAINER_CAPACITY>;

std::vector<std::uint64_t> decode_u64_key(std::string_view b64) {
    const auto bytes = base64_decode(b64);
    if (!bytes.has_value() || (bytes->size() % sizeof(std::uint64_t)) != 0u) {
        throw std::runtime_error("Invalid embedded Mandarin key.");
    }
    std::vector<std::uint64_t> out(bytes->size() / sizeof(std::uint64_t));
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i] = detail::read_le64(*bytes, i * sizeof(std::uint64_t));
    }
    return out;
}

const std::vector<std::uint64_t>& private_key1() {
    static const auto KEY = decode_u64_key("8ztvuXKgtyUV5Fw5GCnhgq2Km9wKZNNETXnIEKuGNxc=");
    return KEY;
}

const std::vector<std::uint64_t>& private_key2() {
    static const auto KEY = decode_u64_key("+Z23XDnQ25IKcq4cjJRwwVbFTW4FsmmipjxkiFXDmws=");
    return KEY;
}

const std::vector<std::uint64_t>& private_key3() {
    static const auto KEY = decode_u64_key("5m9USvzOaMXvB7mgeyd1hTRKHbYTdugx9zufvV9E9xU=");
    return KEY;
}

constexpr void splitmix64(std::uint64_t& state) noexcept {
    state += 0x9E3779B97F4A7C15ull;
    state = (state ^ (state >> 0x1Eu)) * 0xBF58476D1CE4E5B9ull;
    state = (state ^ (state >> 0x1Bu)) * 0x94D049BB133111EBull;
    state ^= state >> 0x1Fu;
}

constexpr void splitmixer64_laps(std::uint64_t& key, std::size_t laps) noexcept {
    for (std::size_t i = 0; i < laps; ++i) {
        splitmix64(key);
    }
}

void splitmixer64_bytes(std::uint64_t& key, std::span<std::uint8_t> results) noexcept {
    for (auto& byte : results) {
        splitmix64(key);
        byte = static_cast<std::uint8_t>(key);
    }
}

constexpr std::uint64_t mul_high(std::uint64_t left, std::uint64_t right) noexcept {
    constexpr unsigned SHIFT = 32u;
    const std::uint64_t l0 = static_cast<std::uint32_t>(left);
    const std::uint64_t l1 = left >> SHIFT;
    const std::uint64_t r0 = static_cast<std::uint32_t>(right);
    const std::uint64_t r1 = right >> SHIFT;

    const std::uint64_t p11 = l1 * r1;
    const std::uint64_t p01 = l0 * r1;
    const std::uint64_t p10 = l1 * r0;
    const std::uint64_t p00 = l0 * r0;

    const std::uint64_t middle = p10 + (p00 >> SHIFT) + static_cast<std::uint32_t>(p01);
    return p11 + (middle >> SHIFT) + (p01 >> SHIFT);
}

constexpr int root_degree(std::uint64_t radicand, int step) noexcept {
    int index = 0;
    do {
        ++index;
        radicand >>= static_cast<unsigned>(step);
    } while (radicand != 0u);
    return index;
}

constexpr bool is_msb_set(std::uint64_t number) noexcept {
    return (number & 0x8000000000000000ull) != 0u;
}

bool is_reverse_ordered_less(std::span<const std::uint64_t> container_a, std::span<const std::uint64_t> container_b) {
    if (container_a.size() != container_b.size()) {
        throw std::invalid_argument("Containers must have the same length.");
    }
    for (std::size_t i = container_a.size(); i > 0; --i) {
        if (container_a[i - 1] < container_b[i - 1]) {
            return true;
        }
        if (container_a[i - 1] > container_b[i - 1]) {
            return false;
        }
    }
    return false;
}

std::size_t last_non_zero_len(std::span<const std::uint64_t> span) noexcept {
    for (std::size_t i = span.size(); i > 0; --i) {
        if (span[i - 1] != 0u) {
            return i;
        }
    }
    return 0;
}

void setup_container_value(std::span<std::uint64_t> container, std::uint64_t value) noexcept {
    container.front() = value;
    std::fill(container.begin() + 1, container.end(), 0ull);
}

void setup_container_copy(std::span<std::uint64_t> container, std::span<const std::uint64_t> cargo) {
    if (cargo.size() > container.size()) {
        throw std::invalid_argument("Container cargo exceeds capacity.");
    }
    std::copy(cargo.begin(), cargo.end(), container.begin());
    std::fill(container.begin() + static_cast<std::ptrdiff_t>(cargo.size()), container.end(), 0ull);
}

void subtract_containers(std::span<std::uint64_t> container_a, std::span<const std::uint64_t> container_b) noexcept {
    std::uint8_t test_a = 0;
    std::uint8_t test_b = 0;
    for (std::size_t i = 0; i < container_a.size(); ++i) {
        const auto test0 = static_cast<std::uint8_t>(test_a | test_b);
        const std::uint64_t new_value = container_a[i] - container_b[i] - test0;
        test_a = container_a[i] == new_value ? test0 : static_cast<std::uint8_t>(0);
        test_b = container_a[i] < new_value ? static_cast<std::uint8_t>(1) : static_cast<std::uint8_t>(0);
        container_a[i] = new_value;
    }
}

void add_containers(std::span<std::uint64_t> container_a, std::span<const std::uint64_t> container_b) noexcept {
    std::uint8_t test_a = 0;
    std::uint8_t test_b = 0;
    for (std::size_t i = 0; i < container_a.size(); ++i) {
        const auto test0 = static_cast<std::uint8_t>(test_a | test_b);
        const std::uint64_t new_value = container_a[i] + container_b[i] + test0;
        test_a = container_b[i] == new_value ? test0 : static_cast<std::uint8_t>(0);
        test_b = new_value < container_b[i] ? static_cast<std::uint8_t>(1) : static_cast<std::uint8_t>(0);
        container_a[i] = new_value;
    }
}

void handle_overflow(std::span<std::uint64_t> container_a, std::span<std::uint64_t> scratch) noexcept {
    setup_container_value(scratch, 1ull);
    subtract_containers(container_a, scratch);
    for (auto& word : container_a) {
        word = ~word;
    }
}

void encryption_second(std::span<std::uint64_t> data, int bits) noexcept {
    if (bits <= 0) {
        return;
    }
    const auto division = static_cast<std::size_t>(bits >> 6);
    const auto reminder = static_cast<unsigned>(bits & 0x3F);
    if (division >= CONTAINER_CAPACITY) {
        std::fill(data.begin(), data.end(), 0ull);
        return;
    }

    if (reminder != 0u) {
        if (division < CONTAINER_CAPACITY - 1u) {
            std::size_t cur = CONTAINER_CAPACITY;
            for (std::size_t i = CONTAINER_CAPACITY - division; i > 1u; --i, --cur) {
                data[cur - 1u] = (data[i - 1u] << reminder) | (data[i - 2u] >> (64u - reminder));
            }
        }
        data[division] = data[0] << reminder;
    } else if (division != 0u) {
        std::size_t cur = CONTAINER_CAPACITY - division;
        for (std::size_t i = CONTAINER_CAPACITY; cur > 0u; --i, --cur) {
            data[i - 1u] = data[cur - 1u];
        }
    }

    for (std::size_t i = 0; i < division; ++i) {
        data[i] = 0ull;
    }
}

void encryption_first(std::span<std::uint64_t> container_a, std::span<const std::uint64_t> container_b) {
    std::size_t len_a = last_non_zero_len(container_a);
    if (len_a == 0u) {
        return;
    }
    std::size_t len_b = last_non_zero_len(container_b);
    if (len_b == 0u) {
        std::fill(container_a.begin(), container_a.end(), 0ull);
        return;
    }

    Container result{};
    Container local_b{};
    std::copy(container_b.begin(), container_b.end(), local_b.begin());

    while (true) {
        bool overflow_switch = false;
        if (is_msb_set(container_a.back())) {
            overflow_switch = !overflow_switch;
            handle_overflow(container_a, result);
            len_a = last_non_zero_len(container_a);
        }

        if (is_msb_set(local_b.back())) {
            overflow_switch = !overflow_switch;
            handle_overflow(local_b, result);
            len_b = last_non_zero_len(local_b);
            if (len_b == 0u) {
                break;
            }
        }

        result.fill(0ull);
        for (std::size_t y = 0; y < len_a; ++y) {
            std::uint64_t carry = 0;
            const std::uint64_t first = container_a[y];
            for (std::size_t i = 0; i < len_b; ++i) {
                if (y + i >= CONTAINER_CAPACITY) {
                    throw std::out_of_range("Mandarin multiplication overflow.");
                }
                const std::uint64_t low = first * local_b[i];
                std::uint64_t high = mul_high(first, local_b[i]);
                const std::uint64_t basis = low + carry;
                if (basis < carry) {
                    ++high;
                }
                const std::uint64_t sum = basis + result[y + i];
                if (sum < basis) {
                    ++high;
                }
                result[y + i] = sum;
                carry = high;
            }
            if (len_b + y < CONTAINER_CAPACITY) {
                result[len_b + y] = carry;
            } else if (carry != 0u) {
                throw std::out_of_range("Mandarin multiplication carry overflow.");
            }
        }

        if (overflow_switch) {
            break;
        }
        std::copy(result.begin(), result.end(), container_a.begin());
        return;
    }

    std::fill(container_a.begin(), container_a.end(), 0ull);
    subtract_containers(container_a, result);
}

void local_subtraction_process(std::uint64_t& last_queue_elem_div,
    std::span<const std::uint64_t> local_b,
    std::span<std::uint64_t> local_c,
    std::span<std::uint64_t> local_d,
    int hashes_gap) noexcept {
    std::copy(local_b.begin(), local_b.end(), local_d.begin());
    encryption_second(local_d, 32 * hashes_gap);
    subtract_containers(local_c, local_d);
    --last_queue_elem_div;
}

void local_addition_process(std::span<const std::uint64_t> container_a,
    std::span<const std::uint64_t> local_b,
    std::span<std::uint64_t> local_e,
    std::span<std::uint64_t> result) {
    if (local_b[0] == 0u) {
        throw std::domain_error("Mandarin division by zero.");
    }
    setup_container_value(local_e, container_a[0] / local_b[0]);
    add_containers(result, local_e);
}

void limeghetti(std::span<std::uint64_t> container_a, std::span<const std::uint64_t> container_b) {
    if (last_non_zero_len(container_a) == 0u) {
        return;
    }
    if (last_non_zero_len(container_b) == 0u) {
        std::fill(container_a.begin(), container_a.end(), 0ull);
        return;
    }

    Container local_b{};
    std::copy(container_b.begin(), container_b.end(), local_b.begin());
    Container local_c{};
    Container local_d{};
    Container local_e{};
    Container result{};

    while (true) {
        if (is_msb_set(container_a.back())) {
            handle_overflow(container_a, local_c);
        }
        if (is_msb_set(local_b.back())) {
            handle_overflow(local_b, local_c);
        }

        if (is_msb_set(container_a.back())) {
            if (!is_msb_set(local_b.back()) || is_reverse_ordered_less(container_a, local_b)) {
                break;
            }
        } else if (!is_msb_set(local_b.back()) && is_reverse_ordered_less(container_a, local_b)) {
            break;
        }

        std::size_t local_b_len = last_non_zero_len(local_b);
        const int deg = local_b_len == 0u ? 0 : root_degree(local_b[local_b_len - 1u], 1);
        const int bits = 32 - (deg & 0x1F);

        encryption_second(container_a, bits);
        encryption_second(local_b, bits);

        local_b_len = last_non_zero_len(local_b);
        std::uint64_t last_elem_a = container_a.back();
        std::uint64_t last_elem_b = container_a.back();

        if (local_b_len > 0u) {
            int tiny_hashes_b = static_cast<int>(2u * local_b_len) - 1;
            std::uint64_t last_queue_elem_b = local_b[local_b_len - 1u] >> 32u;
            if (last_queue_elem_b == 0u) {
                --tiny_hashes_b;
                last_queue_elem_b = local_b[local_b_len - 1u];
            }

            while (true) {
                last_elem_a = container_a.back();
                if (is_msb_set(container_a.back())) {
                    if (!is_msb_set(last_elem_b) || is_reverse_ordered_less(container_a, local_b)) {
                        break;
                    }
                } else if (!is_msb_set(last_elem_b) && is_reverse_ordered_less(container_a, local_b)) {
                    break;
                }

                const std::size_t local_a_len = last_non_zero_len(container_a);
                if (local_a_len == 0u) {
                    break;
                }
                if (local_a_len < 2u) {
                    continue;
                }

                int tiny_hashes_a = static_cast<int>(2u * local_a_len) - 2;
                std::uint64_t last_queue_elem_a = container_a[local_a_len - 1u];
                if ((last_queue_elem_a >> 32u) == 0u) {
                    --tiny_hashes_a;
                    last_queue_elem_a = (container_a[local_a_len - 2u] >> 32u) + (last_queue_elem_a << 32u);
                }

                int hashes_gap = tiny_hashes_a - tiny_hashes_b;
                std::uint64_t last_queue_elem_div = last_queue_elem_a / last_queue_elem_b;
                local_c = local_b;

                if (tiny_hashes_a >= tiny_hashes_b) {
                    if ((last_queue_elem_div >> 32u) != 0u) {
                        last_queue_elem_div = 0xFFFFFFFFull;
                    }
                    encryption_second(local_c, 32 * hashes_gap);
                    setup_container_value(local_d, last_queue_elem_div);
                    encryption_first(local_c, local_d);
                } else {
                    hashes_gap = 0;
                    last_queue_elem_div = 1;
                }

                while (true) {
                    if (!is_msb_set(last_elem_a)) {
                        if (is_msb_set(local_c.back())) {
                            break;
                        }
                    } else if (!is_msb_set(local_c.back())) {
                        local_subtraction_process(last_queue_elem_div, local_b, local_c, local_d, hashes_gap);
                        continue;
                    }

                    if (!is_reverse_ordered_less(container_a, local_c)) {
                        break;
                    }
                    local_subtraction_process(last_queue_elem_div, local_b, local_c, local_d, hashes_gap);
                }

                local_d.fill(0ull);
                setup_container_value(local_e, last_queue_elem_div);
                add_containers(local_d, local_e);
                encryption_second(local_d, 32 * hashes_gap);
                last_elem_b = local_b.back();

                add_containers(result, local_d);
                local_d = local_c;
                subtract_containers(container_a, local_d);
            }
        }

        const std::size_t local_a_len = last_non_zero_len(container_a);
        local_b_len = last_non_zero_len(local_b);

        if ((local_b_len > 0u && local_a_len == 0u) ||
            std::equal(local_b.begin(), local_b.end(), container_a.begin())) {
            local_addition_process(container_a, local_b, local_e, result);
        } else if (((is_msb_set(last_elem_b) && is_msb_set(last_elem_a)) || !is_msb_set(last_elem_a)) &&
            is_reverse_ordered_less(local_b, container_a)) {
            local_addition_process(container_a, local_b, local_e, result);
        }

        std::copy(result.begin(), result.end(), container_a.begin());
        return;
    }

    std::fill(container_a.begin(), container_a.end(), 0ull);
}

void set_of_encryption_methods(std::span<std::uint64_t> container_a,
    std::span<const std::uint64_t> container_b,
    std::span<std::uint64_t> scratch) {
    std::copy(container_a.begin(), container_a.end(), scratch.begin());
    limeghetti(scratch, container_b);
    encryption_first(scratch, container_b);
    subtract_containers(container_a, scratch);
}

void limegator(std::span<std::uint64_t> container_a,
    std::span<const std::uint64_t> container_b,
    std::span<const std::uint64_t> container_c) {
    Container result{};
    setup_container_value(result, 1ull);

    Container local_b{};
    std::copy(container_b.begin(), container_b.end(), local_b.begin());
    Container local_a{};
    Container local_c{};

    while (true) {
        local_a.fill(0ull);
        if (last_non_zero_len(local_b) == 0u || is_reverse_ordered_less(local_b, local_a)) {
            break;
        }

        if ((local_b[0] & 1ull) != 0u) {
            local_a = result;
            encryption_first(local_a, container_a);
            set_of_encryption_methods(local_a, container_c, local_c);
            result = local_a;
        }

        std::copy(container_a.begin(), container_a.end(), local_a.begin());
        std::copy(container_a.begin(), container_a.end(), local_c.begin());
        encryption_first(local_a, local_c);
        set_of_encryption_methods(local_a, container_c, local_c);
        std::copy(local_a.begin(), local_a.end(), container_a.begin());

        for (std::size_t i = 0; i < CONTAINER_CAPACITY - 1u; ++i) {
            local_b[i] >>= 1u;
            local_b[i] |= local_b[i + 1u] << 63u;
        }
        local_b.back() >>= 1u;
    }

    std::copy(result.begin(), result.end(), container_a.begin());
}

std::vector<std::uint64_t> create_key(std::uint64_t seed) {
    Container local_a{};
    setup_container_value(local_a, seed);
    Container result{};
    setup_container_copy(result, private_key2());
    Container local_b{};

    set_of_encryption_methods(local_a, result, local_b);
    setup_container_copy(result, private_key3());
    setup_container_copy(local_b, private_key1());
    limegator(result, local_a, local_b);

    const std::size_t len = last_non_zero_len(result);
    return {result.begin(), result.begin() + static_cast<std::ptrdiff_t>(len)};
}

const std::vector<std::uint64_t>& header_key() {
    static const auto KEY = create_key(KEY_TYPE);
    return KEY;
}

MandarinSlicesQueue calculate_slices_queue(std::uint64_t& state, std::uint32_t data_length) {
    constexpr std::uint8_t SHIFT = 0xE;
    MandarinSlicesQueue queue(SHIFT);
    const std::uint32_t laps = (data_length >> SHIFT) + 1u;

    for (std::uint32_t i = 0; i < laps; ++i) {
        if (data_length > 0u) {
            const auto capacity = static_cast<std::uint8_t>((static_cast<std::uint8_t>(state) & 7u) + 1u);
            queue.enqueue(capacity);
            const std::uint32_t slice_length = static_cast<std::uint32_t>(capacity) << SHIFT;
            data_length = data_length >= slice_length ? data_length - slice_length : 0u;
        }
        splitmix64(state);
    }

    return queue;
}

void deencrypt_data_aes(
    std::span<std::uint8_t> data, std::span<std::uint8_t, CHECKSUM_CONTAINER_CAPACITY_IN_BYTES> key_and_state) {
    if ((data.size() % AES_BLOCK_SIZE) != 0u) {
        throw std::runtime_error("Mandarin encrypted slice size is not a multiple of AES block size.");
    }

    std::array<std::uint8_t, AES_BLOCK_SIZE> key{};
    std::array<std::uint8_t, AES_BLOCK_SIZE> state{};
    std::copy_n(key_and_state.data(), AES_BLOCK_SIZE, key.data());
    std::copy_n(key_and_state.data() + AES_BLOCK_SIZE, AES_BLOCK_SIZE, state.data());

    const Aes128BlockEncryptor encryptor(key);
    std::array<std::uint8_t, AES_BLOCK_SIZE> next_state{};

    for (std::size_t i = 0; i < data.size(); i += AES_BLOCK_SIZE) {
        encryptor.encrypt_block(state, next_state);
        state = next_state;
        for (std::size_t j = 0; j < AES_BLOCK_SIZE; ++j) {
            data[i + j] ^= state[j];
        }
    }
}

void split_slice_data_encryption_key(std::span<std::uint64_t> header_data,
    std::span<const std::uint64_t> encryption_key,
    std::span<const std::uint64_t> personal_key) {
    Container local_a{};
    setup_container_copy(local_a, personal_key);
    Container local_b{};
    setup_container_value(local_b, KEY_TYPE);
    Container local_c{};
    setup_container_copy(local_c, private_key1());
    limegator(local_a, local_b, local_c);

    const auto& hdr_key = header_key();
    for (std::size_t i = 0; i < encryption_key.size(); ++i) {
        const std::size_t pos = i * 2u * HEADER_DATA_KEY_SIZE_IN_ULONGS;
        setup_container_copy(header_data.subspan(pos, HEADER_DATA_KEY_SIZE_IN_ULONGS), hdr_key);
        setup_container_value(local_b, encryption_key[i]);
        local_c = local_a;
        encryption_first(local_c, local_b);
        std::copy_n(local_c.begin(), HEADER_DATA_KEY_SIZE_IN_ULONGS,
            header_data.begin() + static_cast<std::ptrdiff_t>(pos + HEADER_DATA_KEY_SIZE_IN_ULONGS));
    }
}

void merge_slice_data_encryption_key(
    std::span<std::uint64_t> encryption_key, std::span<const std::uint64_t> header_data, std::uint64_t user_id) {
    Container local_a{};
    Container local_b{};
    setup_container_value(local_b, user_id);
    Container local_c{};
    setup_container_copy(local_c, private_key1());
    Container local_d{};

    for (std::size_t i = 0; i < encryption_key.size(); ++i) {
        const std::size_t pos = i * 2u * HEADER_DATA_KEY_SIZE_IN_ULONGS;
        local_a.fill(0ull);
        std::copy_n(
            header_data.begin() + static_cast<std::ptrdiff_t>(pos), HEADER_DATA_KEY_SIZE_IN_ULONGS, local_a.begin());
        limegator(local_a, local_b, local_c);

        local_d.fill(0ull);
        std::copy_n(header_data.begin() + static_cast<std::ptrdiff_t>(pos + HEADER_DATA_KEY_SIZE_IN_ULONGS),
            HEADER_DATA_KEY_SIZE_IN_ULONGS, local_d.begin());
        limeghetti(local_d, local_a);
        encryption_key[i] = local_d[0];
    }
}

void deencrypt_slice_header(std::uint64_t& state, std::span<std::uint8_t> data) noexcept {
    for (auto& byte : data) {
        splitmix64(state);
        byte ^= static_cast<std::uint8_t>(state);
    }
}

void calculate_header_checksum(std::uint64_t& state, std::span<std::uint8_t> checksum) noexcept {
    const std::size_t slots_in_row = checksum.size() / 2u;
    for (std::size_t i = 0; i < slots_in_row; ++i) {
        splitmix64(state);
        checksum[i] = static_cast<std::uint8_t>(state);
        checksum[slots_in_row + i] = static_cast<std::uint8_t>(state >> 8u);
    }
}

} // namespace

void MandarinDeencryptor::decrypt_data(
    std::span<std::uint8_t> decrypted_data, std::span<std::uint8_t> encrypted_data, std::uint64_t user_id) const {
    if (decrypted_data.size() > std::numeric_limits<std::uint32_t>::max()) {
        throw std::runtime_error("Decrypted data size exceeds uint32 range.");
    }

    std::uint64_t state = mandarin_seed_;
    auto slices_queue = calculate_slices_queue(state, static_cast<std::uint32_t>(decrypted_data.size()));
    state += user_id;

    std::array<std::uint8_t, CHECKSUM_CONTAINER_CAPACITY_IN_BYTES> header_checksum_a{};
    std::array<std::uint8_t, CHECKSUM_CONTAINER_CAPACITY_IN_BYTES> header_checksum_b{};
    std::array<std::uint64_t, HEADER_DATA_KEY_COUNT> header_key_u64{};
    std::array<std::uint64_t, HEADER_DATA_SIZE_IN_BYTES / sizeof(std::uint64_t)> header_u64{};

    std::size_t remaining = decrypted_data.size();
    std::size_t pos_e = 0;
    std::size_t pos_d = 0;

    while (remaining > 0u) {
        if (slices_queue.empty()) {
            throw std::runtime_error("Mandarin slice queue exhausted unexpectedly.");
        }
        std::size_t slice_data_len = slices_queue.dequeue_shifted();
        const std::size_t slice_len = slice_data_len + HEADER_DATA_SIZE_IN_BYTES;
        if (pos_e > encrypted_data.size() || slice_len > encrypted_data.size() - pos_e) {
            throw std::runtime_error("Mandarin encrypted data is truncated.");
        }

        auto slice = encrypted_data.subspan(pos_e, slice_len);
        calculate_header_checksum(state, header_checksum_a);

        auto slice_header = slice.first(HEADER_DATA_SIZE_IN_BYTES);
        deencrypt_slice_header(state, slice_header);

        for (std::size_t i = 0; i < header_u64.size(); ++i) {
            header_u64[i] = detail::read_le64(slice_header, i * sizeof(std::uint64_t));
        }

        const auto header_key_words = std::span<const std::uint64_t>(header_u64)
                                          .first(2u * HEADER_DATA_KEY_COUNT * HEADER_DATA_KEY_SIZE_IN_ULONGS);
        merge_slice_data_encryption_key(header_key_u64, header_key_words, user_id);
        for (std::size_t i = 0; i < header_key_u64.size(); ++i) {
            detail::write_le64(header_checksum_b, i * sizeof(std::uint64_t), header_key_u64[i]);
        }

        auto slice_data = slice.subspan(HEADER_DATA_SIZE_IN_BYTES);
        deencrypt_data_aes(slice_data, header_checksum_b);

        if (slice_data_len > remaining) {
            slice_data_len = remaining;
        }

        if (pos_e == 0u) {
            const std::uint64_t computed = calculate_slice_data_checksum(slice_data.first(slice_data_len));
            const std::uint64_t expected = header_u64[header_u64.size() - 2u];
            if (computed != expected) {
                throw std::runtime_error("Mandarin Data Segment checksum validation failed.");
            }
        }

        std::copy_n(slice_data.data(), slice_data_len, decrypted_data.data() + pos_d);
        pos_e += slice_len;
        pos_d += slice_data_len;
        remaining -= slice_data_len;
    }
}

std::vector<std::uint8_t> MandarinDeencryptor::encrypt_data(
    std::span<const std::uint8_t> decrypted_data, std::uint64_t user_id) const {
    if (decrypted_data.size() > std::numeric_limits<std::uint32_t>::max()) {
        throw std::runtime_error("Input data size exceeds uint32 range.");
    }

    std::uint64_t state = mandarin_seed_;
    auto slices_queue = calculate_slices_queue(state, static_cast<std::uint32_t>(decrypted_data.size()));
    const std::size_t total_size =
        slices_queue.total_length_shifted() + slices_queue.size() * HEADER_DATA_SIZE_IN_BYTES;
    std::vector<std::uint8_t> encrypted(total_size);

    state += user_id;
    const auto personal_key = create_key(user_id);

    std::array<std::uint8_t, CHECKSUM_CONTAINER_CAPACITY_IN_BYTES> header_checksum{};
    std::array<std::uint64_t, HEADER_DATA_KEY_COUNT> header_key_u64{};
    std::array<std::uint64_t, HEADER_DATA_SIZE_IN_BYTES / sizeof(std::uint64_t)> header_u64{};

    std::size_t remaining = decrypted_data.size();
    std::size_t pos_e = 0;
    std::size_t pos_d = 0;

    while (remaining > 0u) {
        std::size_t slice_data_len = slices_queue.dequeue_shifted();
        const std::size_t slice_len = slice_data_len + HEADER_DATA_SIZE_IN_BYTES;
        auto slice = std::span<std::uint8_t>(encrypted).subspan(pos_e, slice_len);
        auto slice_header = slice.first(HEADER_DATA_SIZE_IN_BYTES);
        auto slice_data = slice.subspan(HEADER_DATA_SIZE_IN_BYTES);

        calculate_header_checksum(state, header_checksum);
        for (std::size_t i = 0; i < header_key_u64.size(); ++i) {
            header_key_u64[i] = detail::read_le64(header_checksum, i * sizeof(std::uint64_t));
        }

        header_u64.fill(0ull);
        split_slice_data_encryption_key(header_u64, header_key_u64, personal_key);

        if (slice_data_len > remaining) {
            slice_data_len = remaining;
        }
        std::copy_n(decrypted_data.data() + pos_d, slice_data_len, slice_data.data());

        header_u64[header_u64.size() - 2u] = calculate_slice_data_checksum(slice_data.first(slice_data_len));
        std::uint64_t rem_mixed = remaining;
        splitmix64(rem_mixed);
        header_u64.back() = rem_mixed;

        for (std::size_t i = 0; i < header_u64.size(); ++i) {
            detail::write_le64(slice_header, i * sizeof(std::uint64_t), header_u64[i]);
        }

        deencrypt_slice_header(state, slice_header);
        deencrypt_data_aes(slice_data, header_checksum);

        pos_e += slice_len;
        pos_d += slice_data_len;
        remaining -= slice_data_len;
    }

    return encrypted;
}

std::uint64_t MandarinDeencryptor::calculate_slice_data_checksum(std::span<const std::uint8_t> slice_data) {
    constexpr int SHIFT = 0x2F;
    constexpr int ROT_0 = 0x12;
    constexpr int ROT_1 = 0x14;
    constexpr int ROT_2 = 0x15;
    constexpr int ROT_3 = 0x16;
    constexpr int ROT_4 = 0x19;
    constexpr int ROT_5 = 0x1B;
    constexpr int ROT_6 = 0x1E;
    constexpr int ROT_7 = 0x1F;
    constexpr std::uint64_t SALT_0 = 0xB492B66FBE98F273ull;
    constexpr std::uint64_t SALT_1 = 0x9AE16A3B2F90404Full;

    const std::size_t len = slice_data.size();
    const auto u64_at = [slice_data](std::size_t index) noexcept {
        return detail::read_le64(slice_data, index * sizeof(std::uint64_t));
    };

    if (len > 64u) {
        constexpr std::size_t BATCH_BYTES = 64u;
        constexpr std::uint64_t MUL = 0x9DDFEA08EB382D69ull;
        const auto last = slice_data.subspan(len - BATCH_BYTES, BATCH_BYTES);
        const auto last_u64 = [last](std::size_t from_end) noexcept {
            return detail::read_le64(last, BATCH_BYTES - from_end * sizeof(std::uint64_t));
        };

        const std::uint64_t xor0 = (last_u64(6) + len) ^ last_u64(3);
        const std::uint64_t x = ((xor0 * MUL) >> SHIFT) ^ (xor0 * MUL) ^ last_u64(3);
        std::uint64_t combo_a = (((x * MUL) >> SHIFT) ^ (x * MUL)) * MUL;

        std::uint64_t sum0 = len + last_u64(8);
        std::uint64_t sum = sum0 + last_u64(7) + last_u64(6);
        std::uint64_t rot_l = std::rotl(sum, ROT_1);
        sum = sum0 + last_u64(5) + combo_a;
        std::uint64_t rot_r = std::rotr(sum, ROT_2);
        std::uint64_t combo_b = sum0 + rot_l + rot_r;

        sum0 = SALT_0 + last_u64(7) + last_u64(4) + last_u64(2);
        sum = sum0 + last_u64(3) + last_u64(2);
        rot_l = std::rotl(sum, ROT_1);
        sum = sum0 + last_u64(5) + last_u64(1);
        rot_r = std::rotr(sum, ROT_2);
        std::uint64_t combo_c = sum0 + rot_l + rot_r;

        std::uint64_t combo_d = sum0 + last_u64(3) + last_u64(2) + last_u64(1);
        std::uint64_t combo_e = len + last_u64(8) + last_u64(7) + last_u64(6) + last_u64(5);
        std::uint64_t combo_f = SALT_0 * last_u64(5) + u64_at(0);
        std::uint64_t combo_g = last_u64(7) + last_u64(2);
        std::uint64_t combo_h = 0;

        constexpr std::size_t BATCH_U64 = 8u;
        const std::size_t laps = (len - 1u) / BATCH_BYTES;
        for (std::size_t i = 0; i < laps; ++i) {
            const std::size_t pos = i * BATCH_U64;

            sum = combo_e + combo_f + combo_g + u64_at(pos + 1u);
            rot_l = std::rotl(sum, ROT_5);
            combo_h = (SALT_0 * rot_l) ^ combo_c;

            sum = combo_b + combo_g + u64_at(pos + 6u);
            rot_l = std::rotl(sum, ROT_3);
            combo_g = SALT_0 * rot_l + u64_at(pos + 5u) + combo_e;

            sum = combo_a + combo_d;
            rot_l = std::rotl(sum, ROT_7);
            combo_f = SALT_0 * rot_l;

            const std::uint64_t mul = SALT_0 * combo_b;
            sum = u64_at(pos + 2u) + u64_at(pos + 1u) + u64_at(pos);
            combo_e = mul + u64_at(pos + 3u) + sum;

            rot_l = std::rotl(mul + sum, ROT_1);
            rot_r = std::rotr(mul + u64_at(pos + 3u) + u64_at(pos) + combo_d + combo_h, ROT_2);
            combo_b = mul + rot_l + rot_r + u64_at(pos);

            combo_c += u64_at(pos + 4u);
            sum0 = combo_c + combo_f;
            combo_d = u64_at(pos + 7u) + u64_at(pos + 6u) + u64_at(pos + 5u) + sum0;

            sum = u64_at(pos + 6u) + u64_at(pos + 5u) + sum0;
            rot_l = std::rotl(sum, ROT_1);
            sum = u64_at(pos + 7u) + u64_at(pos + 2u) + sum0 + combo_g;
            rot_r = std::rotr(sum, ROT_2);
            combo_c = rot_l + rot_r + sum0;

            combo_a = combo_h;
        }

        combo_a = (combo_b ^ combo_c) * MUL;
        combo_b = ((combo_a >> SHIFT) ^ combo_a ^ combo_c) * MUL;

        combo_a = (combo_d ^ combo_e) * MUL;
        combo_c = ((combo_a >> SHIFT) ^ combo_a ^ combo_d) * MUL;

        combo_a = ((combo_g >> SHIFT) ^ combo_g) * SALT_0 + combo_h;
        combo_d = ((combo_b >> SHIFT) ^ combo_b) * MUL + combo_f;

        combo_b = ((((combo_c >> SHIFT) ^ combo_c) * MUL + combo_a) ^ combo_d) * MUL;
        combo_a = ((combo_b >> SHIFT) ^ combo_b ^ combo_d) * MUL;
        return ((combo_a >> SHIFT) ^ combo_a) * MUL;
    }

    if (len > 32u) {
        constexpr std::size_t BATCH_BYTES = 32u;
        constexpr std::uint64_t MUL_0 = 9ull;
        const std::uint64_t mul = len * 2u + SALT_1;
        const auto last = slice_data.subspan(len - BATCH_BYTES, BATCH_BYTES);
        const auto last_u64 = [last](std::size_t from_end) noexcept {
            return detail::read_le64(last, BATCH_BYTES - from_end * sizeof(std::uint64_t));
        };

        const std::uint64_t combo_a = u64_at(3) * MUL_0 + SALT_1 * u64_at(2);
        const std::uint64_t combo_b = std::rotl(combo_a, ROT_3) + last_u64(3);
        const std::uint64_t combo_c = combo_a + last_u64(3);
        const std::uint64_t combo_d = SALT_1 * u64_at(0) + last_u64(1);
        const std::uint64_t combo_e = u64_at(3) * MUL_0 + (combo_d ^ last_u64(4)) + 1ull;

        std::uint64_t swapped = detail::byte_swap64(
            mul * (std::rotl(combo_d, ROT_2) + (std::rotr(u64_at(1), ROT_6) + last_u64(3)) * MUL_0 + combo_e));
        swapped = detail::byte_swap64(mul * (swapped + combo_e + mul * last_u64(2)));
        swapped = detail::byte_swap64(mul * (swapped + combo_b + combo_c + last_u64(1)));
        swapped = mul * (swapped + combo_c + u64_at(1)) + mul * last_u64(2) + last_u64(4);
        return mul * ((swapped >> SHIFT) ^ swapped) + combo_b;
    }

    if (len > 16u) {
        constexpr std::size_t BATCH_BYTES = 16u;
        constexpr std::uint64_t MUL_0 = 0xB492B66FBE98F273ull;
        const std::uint64_t mul = len * 2u + SALT_1;
        const auto last = slice_data.subspan(len - BATCH_BYTES, BATCH_BYTES);
        const auto last_u64 = [last](std::size_t from_end) noexcept {
            return detail::read_le64(last, BATCH_BYTES - from_end * sizeof(std::uint64_t));
        };

        const std::uint64_t combo_a = std::rotr(u64_at(1) + SALT_1, ROT_0) + mul * last_u64(1) + u64_at(0) * MUL_0;
        const std::uint64_t combo_b = mul *
            ((std::rotl(u64_at(1) + u64_at(0) * MUL_0, ROT_2) + std::rotr(mul * last_u64(1), ROT_6) +
                 SALT_1 * last_u64(2)) ^
                combo_a);
        const std::uint64_t combo_c = mul * ((combo_b >> SHIFT) ^ combo_a ^ combo_b);
        return ((combo_c >> SHIFT) ^ combo_c) * mul;
    }

    if (len >= 8u) {
        const std::uint64_t mul = len * 2u + SALT_1;
        const std::uint64_t last1 = detail::read_le64(slice_data, len - 8u);
        const std::uint64_t combo_a = u64_at(0) - 0x651E95C4D06FBFB1ull;
        const std::uint64_t combo_b = mul * (std::rotr(combo_a, ROT_4) + last1);
        const std::uint64_t combo_c = mul * ((mul * std::rotl(last1, ROT_5) + combo_a) ^ combo_b);
        const std::uint64_t combo_d = mul * ((combo_c >> SHIFT) ^ combo_c ^ combo_b);
        return ((combo_d >> SHIFT) ^ combo_d) * mul;
    }

    if (len >= 4u) {
        const std::uint64_t mul = len * 2u + SALT_1;
        const std::uint32_t first = detail::read_le32(slice_data, 0);
        const std::uint32_t last1 = detail::read_le32(slice_data, len - 4u);
        const std::uint64_t combo_a = mul * ((static_cast<std::uint64_t>(first) * 8u + len) ^ last1);
        const std::uint64_t combo_b = mul * ((combo_a >> SHIFT) ^ combo_a ^ last1);
        return mul * ((combo_b >> SHIFT) ^ combo_b);
    }

    if (len > 0u) {
        constexpr std::uint64_t MUL_0 = 0xC3A5C85C97CB3127ull;
        constexpr std::uint64_t MUL = 0xE16A3B2F90404F00ull;
        const std::uint64_t combo_a = (MUL * slice_data[len >> 1u] + SALT_1 * slice_data[0]) ^
            (MUL_0 * (len + static_cast<std::uint64_t>(slice_data[len - 1u]) * 4u));
        return ((combo_a >> SHIFT) ^ combo_a) * SALT_1;
    }

    return SALT_1;
}

std::uint32_t MandarinDeencryptor::murmur3_32(std::span<const std::uint32_t> data, std::uint32_t seed) noexcept {
    constexpr std::uint32_t HASH_0 = 0x1B873593u;
    constexpr std::uint32_t HASH_1 = 0xCC9E2D51u;
    constexpr std::uint32_t HASH_2 = 0x052250ECu;
    constexpr std::uint32_t HASH_3 = 0xC2B2AE35u;
    constexpr std::uint32_t HASH_4 = 0x85EBCA6Bu;
    constexpr int ROT_1 = 0xD;
    constexpr int ROT_2 = 0xF;
    constexpr unsigned SHIFT_1 = 0x10u;

    for (const std::uint32_t e : data) {
        seed = 5u * (std::rotl((HASH_0 * std::rotl(HASH_1 * e, ROT_2)) ^ seed, ROT_1) - HASH_2);
    }

    const auto length_in_bytes = static_cast<std::uint32_t>(data.size() * sizeof(std::uint32_t));
    const std::uint32_t basis = length_in_bytes ^ seed;
    const std::uint32_t hi = (basis >> SHIFT_1) & 0xFFFFu;
    const std::uint32_t t0 = HASH_4 * (basis ^ hi);
    const std::uint32_t t1 = HASH_3 * (t0 ^ (t0 >> ROT_1));
    return t1 ^ (t1 >> SHIFT_1);
}

std::uint64_t MandarinDeencryptor::calculate_target_mask(std::span<const std::uint8_t> encrypted_data) {
    if (encrypted_data.size() < sizeof(std::uint64_t)) {
        throw std::invalid_argument("Encrypted data must contain at least 8 bytes.");
    }
    static const std::uint64_t EXPECTED_X0 = [] {
        Container base{};
        Container exp{};
        Container mod{};
        setup_container_copy(base, private_key3());
        setup_container_value(exp, KEY_TYPE);
        setup_container_copy(mod, private_key1());
        limegator(base, exp, mod);
        return base[0];
    }();
    return detail::read_le64(encrypted_data, 0) ^ EXPECTED_X0;
}

std::uint64_t MandarinDeencryptor::calculate_state_for_user_id(std::uint32_t decrypted_data_length) const {
    std::uint64_t state = mandarin_seed_;
    (void)calculate_slices_queue(state, decrypted_data_length);
    return state;
}

bool MandarinDeencryptor::try_parsed_user_id(std::uint64_t parsed_user_id, std::uint64_t target_mask) noexcept {
    std::array<std::uint8_t, sizeof(std::uint64_t)> mask{};
    splitmixer64_laps(parsed_user_id, 16u);
    splitmixer64_bytes(parsed_user_id, mask);
    return detail::read_le64(mask, 0) == target_mask;
}

} // namespace orange
