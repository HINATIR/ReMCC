#include "world_converter/core/compression.hpp"
#include "world_converter/core/binary_io.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>

namespace world_converter::core {

namespace {

class BitReader {
public:
    explicit BitReader(std::span<const uint8_t> data) : data_(data) {}

    uint32_t read_bits(int count) {
        while (bit_count_ < count) {
            if (byte_pos_ >= data_.size()) {
                throw std::runtime_error("inflate: unexpected end of bitstream");
            }
            bit_buf_ |= static_cast<uint32_t>(data_[byte_pos_++]) << bit_count_;
            bit_count_ += 8;
        }
        const uint32_t val = bit_buf_ & ((1u << count) - 1u);
        bit_buf_ >>= count;
        bit_count_ -= count;
        return val;
    }

    void align_to_byte() noexcept {
        bit_buf_ = 0;
        bit_count_ = 0;
    }

    uint16_t read_u16_le_aligned() {
        align_to_byte();
        if (byte_pos_ + 2 > data_.size()) {
            throw std::runtime_error("inflate: unexpected end of aligned stream");
        }
        const uint16_t lo = data_[byte_pos_++];
        const uint16_t hi = data_[byte_pos_++];
        return static_cast<uint16_t>(lo | (hi << 8));
    }

    void read_bytes_aligned(uint8_t* dst, size_t len) {
        align_to_byte();
        if (byte_pos_ + len > data_.size()) {
            throw std::runtime_error("inflate: stored block exceeds input");
        }
        std::memcpy(dst, data_.data() + byte_pos_, len);
        byte_pos_ += len;
    }

    [[nodiscard]] size_t byte_pos() const noexcept { return byte_pos_; }

private:
    std::span<const uint8_t> data_;
    size_t byte_pos_ = 0;
    uint32_t bit_buf_ = 0;
    int bit_count_ = 0;
};

struct HuffmanTree {
    static constexpr int kMaxBits = 15;
    std::array<int, kMaxBits + 1> counts{};
    std::vector<int> symbols;

    void build(std::span<const int> lengths) {
        counts.fill(0);
        for (int len : lengths) {
            if (len < 0 || len > kMaxBits) {
                throw std::runtime_error("inflate: invalid Huffman code length");
            }
            if (len > 0) {
                ++counts[static_cast<size_t>(len)];
            }
        }

        std::array<int, kMaxBits + 1> offsets{};
        int total = 0;
        for (int bits = 1; bits <= kMaxBits; ++bits) {
            offsets[static_cast<size_t>(bits)] = total;
            total += counts[static_cast<size_t>(bits)];
        }
        symbols.assign(static_cast<size_t>(total), 0);
        for (size_t sym = 0; sym < lengths.size(); ++sym) {
            const int len = lengths[sym];
            if (len > 0) {
                symbols[static_cast<size_t>(offsets[static_cast<size_t>(len)]++)] = static_cast<int>(sym);
            }
        }
    }

    int decode(BitReader& br) const {
        int code = 0;
        int first = 0;
        int index = 0;
        for (int len = 1; len <= kMaxBits; ++len) {
            code |= static_cast<int>(br.read_bits(1));
            const int count = counts[static_cast<size_t>(len)];
            if (code - count < first) {
                return symbols[static_cast<size_t>(index + (code - first))];
            }
            index += count;
            first += count;
            first <<= 1;
            code <<= 1;
        }
        throw std::runtime_error("inflate: invalid Huffman symbol");
    }
};

void decode_huffman_block(BitReader& br, const HuffmanTree& lit_tree,
                          const HuffmanTree& dist_tree, std::vector<uint8_t>& out) {
    static constexpr std::array<int, 29> kLenBase = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
    };
    static constexpr std::array<int, 29> kLenExtra = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
    };
    static constexpr std::array<int, 30> kDistBase = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
    };
    static constexpr std::array<int, 30> kDistExtra = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
    };

    while (true) {
        const int sym = lit_tree.decode(br);
        if (sym < 256) {
            out.push_back(static_cast<uint8_t>(sym));
        } else if (sym == 256) {
            break;
        } else {
            const int len_idx = sym - 257;
            if (len_idx < 0 || len_idx >= 29) {
                throw std::runtime_error("inflate: invalid length symbol");
            }
            const size_t length = static_cast<size_t>(
                kLenBase[static_cast<size_t>(len_idx)] +
                static_cast<int>(br.read_bits(kLenExtra[static_cast<size_t>(len_idx)])));

            const int dist_sym = dist_tree.decode(br);
            if (dist_sym < 0 || dist_sym >= 30) {
                throw std::runtime_error("inflate: invalid distance symbol");
            }
            const size_t distance = static_cast<size_t>(
                kDistBase[static_cast<size_t>(dist_sym)] +
                static_cast<int>(br.read_bits(kDistExtra[static_cast<size_t>(dist_sym)])));

            if (distance == 0 || distance > out.size()) {
                throw std::runtime_error("inflate: invalid back-reference distance");
            }
            for (size_t i = 0; i < length; ++i) {
                out.push_back(out[out.size() - distance]);
            }
        }
    }
}

void build_fixed_trees(HuffmanTree& lit_tree, HuffmanTree& dist_tree) {
    std::array<int, 288> lit_lens{};
    for (int i = 0; i <= 143; ++i) lit_lens[static_cast<size_t>(i)] = 8;
    for (int i = 144; i <= 255; ++i) lit_lens[static_cast<size_t>(i)] = 9;
    for (int i = 256; i <= 279; ++i) lit_lens[static_cast<size_t>(i)] = 7;
    for (int i = 280; i <= 287; ++i) lit_lens[static_cast<size_t>(i)] = 8;
    lit_tree.build(lit_lens);

    std::array<int, 32> dist_lens{};
    dist_lens.fill(5);
    dist_tree.build(dist_lens);
}

void build_dynamic_trees(BitReader& br, HuffmanTree& lit_tree, HuffmanTree& dist_tree) {
    static constexpr std::array<int, 19> kCodeOrder = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };

    const int hlit = static_cast<int>(br.read_bits(5)) + 257;
    const int hdist = static_cast<int>(br.read_bits(5)) + 1;
    const int hclen = static_cast<int>(br.read_bits(4)) + 4;

    std::array<int, 19> cl_lens{};
    for (int i = 0; i < hclen; ++i) {
        cl_lens[static_cast<size_t>(kCodeOrder[static_cast<size_t>(i)])] = static_cast<int>(br.read_bits(3));
    }
    HuffmanTree cl_tree;
    cl_tree.build(cl_lens);

    std::vector<int> lengths(static_cast<size_t>(hlit + hdist), 0);
    size_t idx = 0;
    while (idx < lengths.size()) {
        const int sym = cl_tree.decode(br);
        if (sym < 16) {
            lengths[idx++] = sym;
        } else {
            int rep = 0;
            int val = 0;
            if (sym == 16) {
                if (idx == 0) {
                    throw std::runtime_error("inflate: repeat with no previous length");
                }
                val = lengths[idx - 1];
                rep = 3 + static_cast<int>(br.read_bits(2));
            } else if (sym == 17) {
                rep = 3 + static_cast<int>(br.read_bits(3));
            } else {
                rep = 11 + static_cast<int>(br.read_bits(7));
            }
            if (idx + static_cast<size_t>(rep) > lengths.size()) {
                throw std::runtime_error("inflate: code length repeat overflow");
            }
            for (int r = 0; r < rep; ++r) {
                lengths[idx++] = val;
            }
        }
    }

    lit_tree.build(std::span<const int>(lengths.data(), static_cast<size_t>(hlit)));
    dist_tree.build(std::span<const int>(lengths.data() + hlit, static_cast<size_t>(hdist)));
}

} // namespace

uint32_t adler32(std::span<const uint8_t> data) noexcept {
    constexpr uint32_t kModAdler = 65521;
    uint32_t a = 1;
    uint32_t b = 0;
    for (uint8_t byte : data) {
        a = (a + byte) % kModAdler;
        b = (b + a) % kModAdler;
    }
    return (b << 16) | a;
}

uint32_t crc32(std::span<const uint8_t> data) noexcept {
    uint32_t crc = 0xFFFFFFFFu;
    for (uint8_t byte : data) {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit) {
            const uint32_t mask = static_cast<uint32_t>(-static_cast<int32_t>(crc & 1u));
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

std::vector<uint8_t> inflate_deflate(std::span<const uint8_t> compressed) {
    BitReader br(compressed);
    std::vector<uint8_t> out;

    uint32_t bfinal = 0;
    do {
        bfinal = br.read_bits(1);
        const uint32_t btype = br.read_bits(2);
        if (btype == 0) {
            const uint16_t len = br.read_u16_le_aligned();
            const uint16_t nlen = br.read_u16_le_aligned();
            if (static_cast<uint16_t>(len ^ 0xFFFFu) != nlen) {
                throw std::runtime_error("inflate: invalid stored block length");
            }
            const size_t old_size = out.size();
            out.resize(old_size + len);
            br.read_bytes_aligned(out.data() + old_size, len);
        } else if (btype == 1) {
            HuffmanTree lit_tree;
            HuffmanTree dist_tree;
            build_fixed_trees(lit_tree, dist_tree);
            decode_huffman_block(br, lit_tree, dist_tree, out);
        } else if (btype == 2) {
            HuffmanTree lit_tree;
            HuffmanTree dist_tree;
            build_dynamic_trees(br, lit_tree, dist_tree);
            decode_huffman_block(br, lit_tree, dist_tree, out);
        } else {
            throw std::runtime_error("inflate: reserved block type 3");
        }
    } while (bfinal == 0);

    return out;
}

std::vector<uint8_t> decompress_zlib(std::span<const uint8_t> compressed) {
    if (compressed.size() < 6) {
        throw std::runtime_error("decompress_zlib: input too short");
    }
    const uint8_t cmf = compressed[0];
    const uint8_t flg = compressed[1];
    if ((cmf & 0x0F) != 8) {
        throw std::runtime_error("decompress_zlib: unsupported compression method");
    }
    if (((static_cast<uint16_t>(cmf) << 8) | flg) % 31 != 0) {
        throw std::runtime_error("decompress_zlib: invalid header checksum");
    }
    if ((flg & 0x20) != 0) {
        throw std::runtime_error("decompress_zlib: preset dictionary not supported");
    }

    const auto deflate_span = compressed.subspan(2, compressed.size() - 6);
    std::vector<uint8_t> out = inflate_deflate(deflate_span);

    const uint32_t expected_adler = read_u32_be(compressed, compressed.size() - 4);
    const uint32_t actual_adler = adler32(out);
    if (expected_adler != actual_adler) {
        throw std::runtime_error("decompress_zlib: Adler-32 mismatch");
    }
    return out;
}

std::vector<uint8_t> decompress_gzip(std::span<const uint8_t> compressed) {
    if (compressed.size() < 18 || compressed[0] != 0x1F || compressed[1] != 0x8B || compressed[2] != 8) {
        throw std::runtime_error("decompress_gzip: invalid gzip header");
    }
    const uint8_t flg = compressed[3];
    size_t pos = 10;

    if ((flg & 0x04) != 0) { // FEXTRA
        if (pos + 2 > compressed.size()) throw std::runtime_error("decompress_gzip: truncated FEXTRA");
        const uint16_t xlen = static_cast<uint16_t>(compressed[pos] | (compressed[pos + 1] << 8));
        pos += 2 + xlen;
    }
    if ((flg & 0x08) != 0) { // FNAME
        while (pos < compressed.size() && compressed[pos] != 0) ++pos;
        ++pos;
    }
    if ((flg & 0x10) != 0) { // FCOMMENT
        while (pos < compressed.size() && compressed[pos] != 0) ++pos;
        ++pos;
    }
    if ((flg & 0x02) != 0) { // FHCRC
        pos += 2;
    }
    if (pos + 8 > compressed.size()) {
        throw std::runtime_error("decompress_gzip: truncated gzip stream");
    }

    const auto deflate_span = compressed.subspan(pos, compressed.size() - pos - 8);
    std::vector<uint8_t> out = inflate_deflate(deflate_span);

    const size_t t = compressed.size() - 8;
    const uint32_t expected_crc = static_cast<uint32_t>(compressed[t]) |
                                  (static_cast<uint32_t>(compressed[t + 1]) << 8) |
                                  (static_cast<uint32_t>(compressed[t + 2]) << 16) |
                                  (static_cast<uint32_t>(compressed[t + 3]) << 24);
    if (expected_crc != crc32(out)) {
        throw std::runtime_error("decompress_gzip: CRC-32 mismatch");
    }
    return out;
}

namespace {

class BitWriter {
public:
    void write_bits_lsb(uint32_t value, int count) {
        bit_buf_ |= (value << bit_count_);
        bit_count_ += count;
        while (bit_count_ >= 8) {
            out_.push_back(static_cast<uint8_t>(bit_buf_ & 0xFFu));
            bit_buf_ >>= 8;
            bit_count_ -= 8;
        }
    }

    void write_bits_msb(uint32_t value, int count) {
        for (int i = count - 1; i >= 0; --i) {
            write_bits_lsb((value >> i) & 1u, 1);
        }
    }

    void flush() {
        if (bit_count_ > 0) {
            out_.push_back(static_cast<uint8_t>(bit_buf_ & 0xFFu));
            bit_buf_ = 0;
            bit_count_ = 0;
        }
    }

    std::vector<uint8_t> take() {
        flush();
        return std::move(out_);
    }

private:
    std::vector<uint8_t> out_;
    uint64_t bit_buf_ = 0;
    int bit_count_ = 0;
};

void write_fixed_lit(BitWriter& bw, int sym) {
    if (sym <= 143) {
        bw.write_bits_msb(static_cast<uint32_t>(0x30 + sym), 8);
    } else if (sym <= 255) {
        bw.write_bits_msb(static_cast<uint32_t>(0x190 + (sym - 144)), 9);
    } else if (sym <= 279) {
        bw.write_bits_msb(static_cast<uint32_t>(sym - 256), 7);
    } else {
        bw.write_bits_msb(static_cast<uint32_t>(0xC0 + (sym - 280)), 8);
    }
}

static constexpr std::array<int, 29> kLenBase = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
    35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
};
static constexpr std::array<int, 29> kLenExtra = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
    3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
};
static constexpr std::array<int, 30> kDistBase = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
    257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
};
static constexpr std::array<int, 30> kDistExtra = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
    7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
};

struct Lz77Token {
    uint16_t litlen = 0; // 0..255 literal, 257..285 length code
    uint16_t len_extra_val = 0;
    uint8_t len_extra_bits = 0;
    uint8_t dist_sym = 0;
    uint8_t dist_extra_bits = 0;
    uint16_t dist_extra_val = 0;
    bool is_match = false;
};

Lz77Token make_match_token(size_t len, size_t dist) {
    int l_idx = 28;
    for (int i = 0; i < 28; ++i) {
        if (static_cast<int>(len) < kLenBase[static_cast<size_t>(i + 1)]) {
            l_idx = i;
            break;
        }
    }
    int d_idx = 29;
    for (int i = 0; i < 29; ++i) {
        if (static_cast<int>(dist) < kDistBase[static_cast<size_t>(i + 1)]) {
            d_idx = i;
            break;
        }
    }
    Lz77Token tok;
    tok.is_match = true;
    tok.litlen = static_cast<uint16_t>(257 + l_idx);
    tok.len_extra_bits = static_cast<uint8_t>(kLenExtra[static_cast<size_t>(l_idx)]);
    tok.len_extra_val = static_cast<uint16_t>(static_cast<int>(len) - kLenBase[static_cast<size_t>(l_idx)]);
    tok.dist_sym = static_cast<uint8_t>(d_idx);
    tok.dist_extra_bits = static_cast<uint8_t>(kDistExtra[static_cast<size_t>(d_idx)]);
    tok.dist_extra_val = static_cast<uint16_t>(static_cast<int>(dist) - kDistBase[static_cast<size_t>(d_idx)]);
    return tok;
}

// Package-Merge algorithm for optimal length-limited Huffman code lengths.
std::vector<int> build_huffman_lengths(std::span<const uint32_t> freqs, int max_bits) {
    std::vector<int> lengths(freqs.size(), 0);
    std::vector<std::pair<uint64_t, int>> active;
    for (size_t i = 0; i < freqs.size(); ++i) {
        if (freqs[i] > 0) {
            active.emplace_back(freqs[i], static_cast<int>(i));
        }
    }
    if (active.empty()) {
        return lengths;
    }
    if (active.size() == 1) {
        lengths[static_cast<size_t>(active[0].second)] = 1;
        return lengths;
    }
    std::sort(active.begin(), active.end());

    struct Node {
        uint64_t weight = 0;
        std::vector<int> syms;
    };

    std::vector<Node> prev_level;
    for (int bit = 0; bit < max_bits; ++bit) {
        std::vector<Node> cur_level;
        cur_level.reserve(active.size() + prev_level.size() / 2);

        size_t i_act = 0;
        size_t i_pkg = 0;
        const size_t pkg_count = prev_level.size() / 2;

        while (i_act < active.size() || i_pkg < pkg_count) {
            const bool take_act = (i_pkg >= pkg_count) ||
                (i_act < active.size() &&
                 active[i_act].first <= prev_level[i_pkg * 2].weight + prev_level[i_pkg * 2 + 1].weight);
            if (take_act) {
                Node n;
                n.weight = active[i_act].first;
                n.syms.push_back(active[i_act].second);
                cur_level.push_back(std::move(n));
                ++i_act;
            } else {
                Node n;
                const auto& a = prev_level[i_pkg * 2];
                const auto& b = prev_level[i_pkg * 2 + 1];
                n.weight = a.weight + b.weight;
                n.syms.reserve(a.syms.size() + b.syms.size());
                n.syms.insert(n.syms.end(), a.syms.begin(), a.syms.end());
                n.syms.insert(n.syms.end(), b.syms.begin(), b.syms.end());
                cur_level.push_back(std::move(n));
                ++i_pkg;
            }
        }
        prev_level = std::move(cur_level);
    }

    const size_t take = 2 * (active.size() - 1);
    for (size_t i = 0; i < take && i < prev_level.size(); ++i) {
        for (int sym : prev_level[i].syms) {
            ++lengths[static_cast<size_t>(sym)];
        }
    }
    return lengths;
}

std::vector<uint32_t> build_canonical_codes(std::span<const int> lengths, int max_bits) {
    std::vector<int> bl_count(static_cast<size_t>(max_bits + 1), 0);
    for (int len : lengths) {
        if (len > 0) {
            ++bl_count[static_cast<size_t>(len)];
        }
    }
    std::vector<uint32_t> next_code(static_cast<size_t>(max_bits + 1), 0);
    uint32_t code = 0;
    for (int bits = 1; bits <= max_bits; ++bits) {
        code = (code + static_cast<uint32_t>(bl_count[static_cast<size_t>(bits - 1)])) << 1;
        next_code[static_cast<size_t>(bits)] = code;
    }
    std::vector<uint32_t> codes(lengths.size(), 0);
    for (size_t n = 0; n < lengths.size(); ++n) {
        const int len = lengths[n];
        if (len > 0) {
            codes[n] = next_code[static_cast<size_t>(len)]++;
        }
    }
    return codes;
}

void write_fixed_block(BitWriter& bw, std::span<const Lz77Token> tokens, bool is_final) {
    bw.write_bits_lsb(is_final ? 1u : 0u, 1);
    bw.write_bits_lsb(1u, 2); // BTYPE = 01 (Fixed Huffman)
    for (const auto& tok : tokens) {
        write_fixed_lit(bw, tok.litlen);
        if (tok.is_match) {
            if (tok.len_extra_bits > 0) {
                bw.write_bits_lsb(tok.len_extra_val, tok.len_extra_bits);
            }
            bw.write_bits_msb(tok.dist_sym, 5);
            if (tok.dist_extra_bits > 0) {
                bw.write_bits_lsb(tok.dist_extra_val, tok.dist_extra_bits);
            }
        }
    }
    write_fixed_lit(bw, 256);
}

void write_dynamic_block(BitWriter& bw, std::span<const Lz77Token> tokens, bool is_final) {
    std::array<uint32_t, 286> litlen_freq{};
    std::array<uint32_t, 30> dist_freq{};
    for (const auto& tok : tokens) {
        ++litlen_freq[tok.litlen];
        if (tok.is_match) {
            ++dist_freq[tok.dist_sym];
        }
    }
    ++litlen_freq[256]; // EOB

    std::vector<int> litlen_lens = build_huffman_lengths(litlen_freq, 15);
    std::vector<int> dist_lens = build_huffman_lengths(dist_freq, 15);

    size_t hlit_count = 286;
    while (hlit_count > 257 && litlen_lens[hlit_count - 1] == 0) {
        --hlit_count;
    }
    size_t hdist_count = 30;
    while (hdist_count > 1 && dist_lens[hdist_count - 1] == 0) {
        --hdist_count;
    }

    std::vector<int> combined;
    combined.reserve(hlit_count + hdist_count);
    combined.insert(combined.end(), litlen_lens.begin(), litlen_lens.begin() + static_cast<ptrdiff_t>(hlit_count));
    combined.insert(combined.end(), dist_lens.begin(), dist_lens.begin() + static_cast<ptrdiff_t>(hdist_count));

    struct RleSym {
        uint8_t sym = 0;
        uint8_t extra_bits = 0;
        uint8_t extra_val = 0;
    };
    std::vector<RleSym> rle;
    std::array<uint32_t, 19> cl_freq{};
    for (size_t i = 0; i < combined.size();) {
        const int val = combined[i];
        size_t run = 1;
        while (i + run < combined.size() && combined[i + run] == val) {
            ++run;
        }
        if (val == 0) {
            size_t rem = run;
            while (rem > 0) {
                if (rem >= 11) {
                    const size_t chunk = std::min<size_t>(rem, 138);
                    rle.push_back({18, 7, static_cast<uint8_t>(chunk - 11)});
                    ++cl_freq[18];
                    rem -= chunk;
                } else if (rem >= 3) {
                    const size_t chunk = std::min<size_t>(rem, 10);
                    rle.push_back({17, 3, static_cast<uint8_t>(chunk - 3)});
                    ++cl_freq[17];
                    rem -= chunk;
                } else {
                    rle.push_back({0, 0, 0});
                    ++cl_freq[0];
                    --rem;
                }
            }
        } else {
            rle.push_back({static_cast<uint8_t>(val), 0, 0});
            ++cl_freq[static_cast<size_t>(val)];
            size_t rem = run - 1;
            while (rem > 0) {
                if (rem >= 3) {
                    const size_t chunk = std::min<size_t>(rem, 6);
                    rle.push_back({16, 2, static_cast<uint8_t>(chunk - 3)});
                    ++cl_freq[16];
                    rem -= chunk;
                } else {
                    rle.push_back({static_cast<uint8_t>(val), 0, 0});
                    ++cl_freq[static_cast<size_t>(val)];
                    --rem;
                }
            }
        }
        i += run;
    }

    static constexpr std::array<int, 19> kClOrder = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };
    const std::vector<int> cl_lens = build_huffman_lengths(cl_freq, 7);
    const std::vector<uint32_t> cl_codes = build_canonical_codes(cl_lens, 7);

    size_t hclen_count = 19;
    while (hclen_count > 4 && cl_lens[static_cast<size_t>(kClOrder[hclen_count - 1])] == 0) {
        --hclen_count;
    }

    const std::vector<uint32_t> litlen_codes = build_canonical_codes(litlen_lens, 15);
    const std::vector<uint32_t> dist_codes = build_canonical_codes(dist_lens, 15);

    bw.write_bits_lsb(is_final ? 1u : 0u, 1);
    bw.write_bits_lsb(2u, 2); // BTYPE = 10 (Dynamic Huffman)
    bw.write_bits_lsb(static_cast<uint32_t>(hlit_count - 257), 5);
    bw.write_bits_lsb(static_cast<uint32_t>(hdist_count - 1), 5);
    bw.write_bits_lsb(static_cast<uint32_t>(hclen_count - 4), 4);
    for (size_t i = 0; i < hclen_count; ++i) {
        bw.write_bits_lsb(static_cast<uint32_t>(cl_lens[static_cast<size_t>(kClOrder[i])]), 3);
    }
    for (const auto& r : rle) {
        bw.write_bits_msb(cl_codes[r.sym], cl_lens[r.sym]);
        if (r.extra_bits > 0) {
            bw.write_bits_lsb(r.extra_val, r.extra_bits);
        }
    }

    for (const auto& tok : tokens) {
        bw.write_bits_msb(litlen_codes[tok.litlen], litlen_lens[tok.litlen]);
        if (tok.is_match) {
            if (tok.len_extra_bits > 0) {
                bw.write_bits_lsb(tok.len_extra_val, tok.len_extra_bits);
            }
            bw.write_bits_msb(dist_codes[tok.dist_sym], dist_lens[tok.dist_sym]);
            if (tok.dist_extra_bits > 0) {
                bw.write_bits_lsb(tok.dist_extra_val, tok.dist_extra_bits);
            }
        }
    }
    bw.write_bits_msb(litlen_codes[256], litlen_lens[256]);
}

} // namespace

std::vector<uint8_t> compress_zlib(std::span<const uint8_t> uncompressed) {
    // Emit standard RFC 1950 Zlib stream (0x78 0x9C) using LZ77 (lazy matching) +
    // Dynamic Huffman DEFLATE (BTYPE=10), matching standard zlib level 6 behavior.
    constexpr size_t kHashSize = 1u << 15;
    constexpr size_t kMaxWindow = 32768;
    constexpr size_t kMaxChain = 128;
    std::vector<int32_t> head(kHashSize, -1);
    std::vector<int32_t> prev(uncompressed.size(), -1);

    auto hash3 = [&](size_t idx) -> size_t {
        return ((static_cast<size_t>(uncompressed[idx]) << 10) ^
                (static_cast<size_t>(uncompressed[idx + 1]) << 5) ^
                static_cast<size_t>(uncompressed[idx + 2])) &
               (kHashSize - 1u);
    };

    const size_t n = uncompressed.size();
    auto find_best_match = [&](size_t pos, bool insert_hash) -> std::pair<size_t, size_t> {
        if (pos + 3 > n) {
            return {0, 0};
        }
        const size_t h = hash3(pos);
        int32_t cand = head[h];
        if (insert_hash) {
            prev[pos] = cand;
            head[h] = static_cast<int32_t>(pos);
        }
        size_t best_len = 0;
        size_t best_dist = 0;
        size_t steps = 0;
        const size_t max_len = std::min<size_t>(258, n - pos);
        while (cand >= 0 && steps < kMaxChain) {
            const size_t cpos = static_cast<size_t>(cand);
            const size_t dist = pos - cpos;
            if (dist > kMaxWindow) {
                break;
            }
            if (uncompressed[cpos + best_len] == uncompressed[pos + best_len]) {
                size_t len = 0;
                while (len < max_len && uncompressed[cpos + len] == uncompressed[pos + len]) {
                    ++len;
                }
                if (len >= 3 && len > best_len) {
                    best_len = len;
                    best_dist = dist;
                    if (len == max_len) {
                        break;
                    }
                }
            }
            cand = prev[cpos];
            ++steps;
        }
        return {best_len, best_dist};
    };

    std::vector<Lz77Token> tokens;
    tokens.reserve(n / 2 + 16);

    size_t pos = 0;
    while (pos < n) {
        auto [best_len, best_dist] = find_best_match(pos, true);
        if (best_len >= 3 && best_len < 32 && pos + 1 < n) {
            // Lazy matching: check if pos+1 yields a strictly longer match.
            auto [next_len, next_dist] = find_best_match(pos + 1, false);
            if (next_len > best_len + 1) {
                Lz77Token lit;
                lit.litlen = uncompressed[pos];
                tokens.push_back(lit);
                ++pos;
                continue;
            }
        }

        if (best_len >= 3) {
            tokens.push_back(make_match_token(best_len, best_dist));
            const size_t end_ins = std::min(pos + best_len, n >= 3 ? n - 2 : 0);
            for (size_t k = pos + 1; k < end_ins; ++k) {
                const size_t h = hash3(k);
                prev[k] = head[h];
                head[h] = static_cast<int32_t>(k);
            }
            pos += best_len;
        } else {
            Lz77Token lit;
            lit.litlen = uncompressed[pos];
            tokens.push_back(lit);
            ++pos;
        }
    }

    constexpr size_t kBlockTokens = 16384;
    BitWriter bw;
    if (tokens.empty()) {
        write_fixed_block(bw, {}, true);
    } else {
        for (size_t off = 0; off < tokens.size(); off += kBlockTokens) {
            const size_t count = std::min(kBlockTokens, tokens.size() - off);
            const bool is_final = (off + count >= tokens.size());
            const std::span<const Lz77Token> block(tokens.data() + off, count);
            if (count < 64) {
                write_fixed_block(bw, block, is_final);
            } else {
                write_dynamic_block(bw, block, is_final);
            }
        }
    }

    std::vector<uint8_t> deflate_bytes = bw.take();

    std::vector<uint8_t> out;
    out.reserve(2 + deflate_bytes.size() + 4);
    out.push_back(0x78);
    out.push_back(0x9C);
    out.insert(out.end(), deflate_bytes.begin(), deflate_bytes.end());
    write_u32_be(out, adler32(uncompressed));
    return out;
}

} // namespace world_converter::core
