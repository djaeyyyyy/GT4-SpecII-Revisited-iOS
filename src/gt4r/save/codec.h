#pragma once

// How Gran Turismo 4 scrambles its saved game's files on a memory card (docs/formats/save.md
// "Scrambling"): the game data file (an 8-byte head, a body enciphered with a Mersenne Twister
// and a small generator, two 4-byte swaps), the garage file's header (byte masks and a bit
// shuffle) and its car slots. No compression, no library cipher.

#include "gt4r/base/types.h"

#include <array>
#include <optional>

namespace gt4r::save {

// The standard reflected CRC-32 (polynomial 0xEDB88320, start and end inverted).
u32 crc32(ByteSpan data);

// How the program's float products (the shuffles' draws times a count, a file's head swaps) are made: on the console's EE
// multiplier (what is written), or as the exact product chopped, as an emulator without the EE's multiplier makes them
// (tried when reading, after the console's way fails a file's check).
enum class Product : u8 { Console, Exact };

// MT19937, 32 bit, seeded as the standard init_genrand.
class Mt19937 {
public:
    explicit Mt19937(u32 seed);
    u32 next();
    // The draw as the program's float in [0, 1) times n, whole: the top 24 significant bits
    // of the draw over 2^32 (single precision, toward zero), times n on the EE's multiplier (the
    // chopped product or, now and then, one below it), then truncated.
    u32 below(u32 n, Product how = Product::Console);

private:
    std::array<u32, 624> mt_{};
    u32 at_ = 624;
};

// Whose small generator a file is enciphered with: Gran Turismo 4's, or GT4 Online's (SCUS-97436, and Spec II, which is
// built on it), whose output goes through one step more. Everything else of the coding is the same.
enum class Cipher : u8 { Gt4, Online };

// The program's small generator: s = s * 17 + 17; it gives s with its halves swapped, XORed
// with s. GT4 Online's (0x52E318 in SCUS-97436) first turns the bits of each of s's bytes round (its table at 0x731C98), v, and
// gives v XORed with v * 257 + 257, the halves of that swapped.
struct Lcg {
    u32 s;
    Cipher cipher;
    explicit Lcg(u32 seed, Cipher c = Cipher::Gt4) : s(seed), cipher(c) {}
    u32 next() {
        s = s * 17 + 17;
        if (cipher == Cipher::Gt4) return s ^ ((s << 16) | (s >> 16));
        u32 v = s;
        v = (v >> 1 & 0x55555555u) | (v & 0x55555555u) << 1;
        v = (v >> 2 & 0x33333333u) | (v & 0x33333333u) << 2;
        v = (v >> 4 & 0x0F0F0F0Fu) | (v & 0x0F0F0F0Fu) << 4;
        const u32 w = v * 257 + 257;
        return v ^ ((w << 16) | (w >> 16));
    }
};

// A data file's size for a payload of n bytes: 8 bytes of head, rounded up to 64.
constexpr size_t scrambled_size(size_t n) { return (n + 0x47) & ~size_t(0x3F); }
// The file of a payload (the game data: key 0). `random`: the head's first word (any value).
// (Which the two 4-byte swaps' places follow; a film's and a record's bytes past the first four are shuffled too.)
enum class FileKind { GameData, Replay, Photo, Film, Info };
Bytes scramble(ByteSpan payload, u32 key, u32 random, FileKind kind = FileKind::GameData, Cipher cipher = Cipher::Gt4);
// The payload back (with the zero padding up to the file's end); none when the CRC fails.
std::optional<Bytes> unscramble(ByteSpan file, u32 key, FileKind kind = FileKind::GameData, Cipher cipher = Cipher::Gt4);

// The bits of `data` shuffled / put back by a generator seeded with `seed` (the garage file's
// header and slots).
void shuffle_bits(u8* data, size_t bytes, u32 seed, Product how = Product::Console);
void unshuffle_bits(u8* data, size_t bytes, u32 seed, Product how = Product::Console);

// The garage file's 64-byte header, in place.
void encode_header(u8* h, u32 key, Cipher cipher = Cipher::Gt4);
// (The exact product's shuffle when the console's leaves another key at +0x38.)
void decode_header(u8* h, u32 key, Cipher cipher = Cipher::Gt4);

// A garage file slot (0x500 bytes) holding a car's record (0x4B8 bytes; 0x4C0 are checked). GT4 Online's: 0x540, a record
// of 0x500, all of it checked.
constexpr size_t kSlotSize = 0x500, kSlotChecked = 0x4C0;
struct SlotFormat {
    size_t size = kSlotSize, checked = kSlotChecked;
    Cipher cipher = Cipher::Gt4;
};
constexpr SlotFormat kOnlineSlot{0x540, 0x500, Cipher::Online};
Bytes encode_slot(ByteSpan record, u32 key, u32 index, u32 stamp, const SlotFormat& format = {});
std::optional<Bytes> decode_slot(ByteSpan slot, u32 key, u32 index, const SlotFormat& format = {}); // `checked` bytes

// A new garage file's bytes after the header: noise from the key (no slot holds a car).
void fill_new_garage(u8* body, size_t bytes, u32 key, Cipher cipher = Cipher::Gt4);

} // namespace gt4r::save
