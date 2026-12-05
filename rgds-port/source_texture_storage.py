"""Native u32/u64 array byte order, shared by public texture recipes.

Zelda donor texture readers recover wire order with address ^3/^7. This is
storage conversion, not texel decoding, for every supported pixel format.
"""
from array import array


def native_texture_words(raw, word_bytes):
    if word_bytes not in (4, 8) or not raw or len(raw) % word_bytes:
        raise ValueError("invalid native texture word span")
    words = array("I" if word_bytes == 4 else "Q")
    if words.itemsize != word_bytes:
        raise ValueError("unsupported host word width")
    words.frombytes(raw)
    words.byteswap()
    return words.tobytes()
