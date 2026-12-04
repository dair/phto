"""Source images of the transcode soak (plan 0027 TC-R02, plan 0023 step 11).

Every call to `build_items(..., phase)` returns items whose bytes differ from all other items and from every other
phase, so each one has its own content id and therefore its own cache keys: every cold request decodes for real.
Distinctness comes from a nonce that does not change the pixels: a JPEG COM segment, a PNG tEXt chunk, or trailing
bytes after a HEIC/NEF container. The pixel content comes from soak_make (photo-like noise, one seed per base) and
from the committed iPhone HEIC and Nikon NEF fixtures.

Independence: nothing here imports or links production code; expected sizes are computed from the generator
parameters, not from the daemon.
"""

import struct
import subprocess
import zlib
from pathlib import Path

THUMB_EDGE = 512
PREVIEW_EDGE = 2048
HEIC_FIXTURE_LONG_EDGE = 4032  # valid.heic: 3024x4032 after its irot (plan 0023 §8.1 table)
NEF_PREVIEW_LONG_EDGE = 3008  # valid.nef embedded preview (D40)
NEF_RAW_LONG_EDGE = 3039  # LibRaw full demosaic of the damaged-preview NEF


class Item:
    """One uploaded source. `long_edge` is the expected long edge of the full-size output (None = not asserted)."""

    def __init__(self, name, kind, data, long_edge, pixels, damaged=False):
        self.name = name
        self.kind = kind
        self.data = data
        self.long_edge = long_edge
        self.pixels = pixels
        self.damaged = damaged  # a 500 is an accepted answer (never set by the default catalog)
        self.id = None

    @property
    def is_png(self):
        return self.kind in ('png', 'adam7')

    def expected_edge(self, size):
        if self.long_edge is None:
            return None
        cap = {'thumb': THUMB_EDGE, 'preview': PREVIEW_EDGE}.get(size)
        return self.long_edge if cap is None else min(self.long_edge, cap)

    def specs(self):
        """(size, format-query, effective output type) variants worth requesting for this source."""
        native = 'png' if self.is_png else 'jpeg'
        other = 'jpeg' if self.is_png else 'png'
        out = [('thumb', 'auto', native), ('preview', 'auto', native), ('thumb', other, other), ('preview', other, other)]
        if self.pixels <= 6_000_000:
            out.append(('full', other, other))  # a cross-format full always decodes; only where it is cheap
        if self.kind in ('heic', 'heicgen', 'nef', 'nefdmg') or (self.is_png and self.pixels <= 12_000_000):
            out.append(('full', 'jpeg', 'jpeg'))  # HEIC/NEF are never served as originals; PNG→JPEG decodes
        seen = []
        for spec in out:
            if spec not in seen:
                seen.append(spec)
        return seen


def run(cmd):
    subprocess.run([str(c) for c in cmd], check=True, capture_output=True, timeout=300)


def com_variant(jpeg, nonce):
    text = nonce.encode()
    return jpeg[:2] + b'\xff\xfe' + struct.pack('>H', len(text) + 2) + text + jpeg[2:]


def text_variant(png, nonce):
    body = b'Comment\0' + nonce.encode()
    chunk = b'tEXt' + body
    ihdr_end = 8 + 8 + 13 + 4  # signature + IHDR chunk
    return png[:ihdr_end] + struct.pack('>I', len(body)) + chunk + struct.pack('>I', zlib.crc32(chunk)) + png[ihdr_end:]


def tail_variant(data, nonce):
    return data + b'phto-soak-' + nonce.encode()


def jpeg_extent(data, start):
    """End offset of the JPEG stream starting at `start` (walks the markers; entropy data cannot contain FFD9), or None."""
    i = start + 2
    n = len(data)
    while i + 4 <= n:
        if data[i] != 0xFF:
            return None
        marker = data[i + 1]
        if marker == 0xD9:
            return i + 2
        if marker == 0xFF:
            i += 1
            continue
        length = struct.unpack('>H', data[i + 2:i + 4])[0]
        i += 2 + length
        if marker == 0xDA:  # entropy-coded segment: skip stuffed FF00 and restart markers up to the next real marker
            while i + 1 < n:
                j = data.find(b'\xff', i)
                if j == -1 or j + 1 >= n:
                    return None
                if data[j + 1] == 0 or 0xD0 <= data[j + 1] <= 0xD7:
                    i = j + 2
                else:
                    i = j
                    break
    return None


def find_jpeg_runs(data):
    """(start, end) of every embedded JPEG stream of at least 10 KB (the D40 carries a 3008x2000 and a 570x375 one)."""
    runs = []
    i = data.find(b'\xff\xd8\xff')
    while i != -1:
        if data[i + 3] in (0xE0, 0xE1, 0xDB):
            end = jpeg_extent(data, i)
            if end is not None and end - i >= 10_000:
                runs.append((i, end))
        i = data.find(b'\xff\xd8\xff', i + 1)
    return runs


def damage_nef_previews(nef):
    """Zero 64 bytes in the middle of every large embedded JPEG: libjpeg then fails, LibRaw has to fall back."""
    out = bytearray(nef)
    runs = find_jpeg_runs(nef)
    assert runs, 'no embedded JPEG preview found in the NEF fixture'
    for s, e in runs:
        mid = s + (e - s) // 2
        out[mid:mid + 64] = bytes(64)
    return bytes(out)


class Bases:
    """Generated and committed base files, read once; the per-phase items are variants of these."""

    def __init__(self, work, soak_make, heic_fixture, nef_fixture):
        self.jpeg = []  # (data, w, h)
        self.jpegp = []
        self.png = []
        self.adam7 = []
        self.heicgen = []
        d = Path(work) / 'bases'
        d.mkdir()
        n = 0

        def make(kind, w, h, *flags):
            nonlocal n
            n += 1
            path = d / f'b{n}.{ "heic" if kind == "heic" else kind }'
            run([soak_make, kind, path, w, h, 100 + n, *flags])
            data = path.read_bytes()
            path.unlink()
            return data, w, h

        for w, h in ((800, 600), (1600, 1200), (2048, 1536), (3000, 2000), (3000, 4000), (4000, 3000), (6000, 4000)):
            self.jpeg.append(make('jpeg', w, h))
        self.jpeg.append(make('jpeg', 6000, 4000))
        self.jpegp.append(make('jpeg', 4000, 3000, '--progressive'))
        self.jpegp.append(make('jpeg', 6000, 4000, '--progressive'))
        self.png.append(make('png', 3000, 2000))
        self.png.append(make('png', 2000, 1500))
        self.png.append(make('png', 6000, 4000))
        self.adam7.append(make('png', 2000, 1500, '--alpha', '--adam7'))
        self.adam7.append(make('png', 4000, 3000, '--alpha', '--adam7'))
        self.heicgen.append(make('heic', 4000, 3000))
        self.heicgen.append(make('heic', 3000, 2000))
        self.heic = Path(heic_fixture).read_bytes()
        self.nef = Path(nef_fixture).read_bytes()
        self.nef_damaged = damage_nef_previews(self.nef)


def build_items(bases, phase, jpeg_n=26, extra=0):
    """The catalogue of one phase (about 75 items, deterministic order). `extra` adds cold HEIC/NEF items."""
    items = []
    nonce = lambda kind, i: f'{kind}-p{phase}-{i}'  # noqa: E731

    for i in range(jpeg_n):
        data, w, h = bases.jpeg[7 if i == jpeg_n - 1 else i % 7]  # a second 24 MP seed ends the cycle
        items.append(Item(f'j{phase}-{i}.jpg', 'jpeg', com_variant(data, nonce('j', i)), max(w, h), w * h))
    for i in range(5):
        data, w, h = bases.jpegp[i % len(bases.jpegp)]
        items.append(Item(f'jp{phase}-{i}.jpg', 'jpegp', com_variant(data, nonce('jp', i)), max(w, h), w * h))
    for i in range(7):
        data, w, h = bases.png[i % 2] if i < 6 else bases.png[2]
        items.append(Item(f'p{phase}-{i}.png', 'png', text_variant(data, nonce('p', i)), max(w, h), w * h))
    for i in range(6):
        data, w, h = bases.adam7[0] if i < 4 else bases.adam7[1]
        items.append(Item(f'a{phase}-{i}.png', 'adam7', text_variant(data, nonce('a', i)), max(w, h), w * h))
    for i in range(10 + extra):
        items.append(Item(f'h{phase}-{i}.heic', 'heic', tail_variant(bases.heic, nonce('h', i)),
                          HEIC_FIXTURE_LONG_EDGE, 3024 * 4032))
    for i in range(4):
        data, w, h = bases.heicgen[i % 2]
        items.append(Item(f'hg{phase}-{i}.heic', 'heicgen', tail_variant(data, nonce('hg', i)), max(w, h), w * h))
    for i in range(8 + extra):
        items.append(Item(f'n{phase}-{i}.nef', 'nef', tail_variant(bases.nef, nonce('n', i)),
                          NEF_PREVIEW_LONG_EDGE, 3039 * 2014))
    for i in range(6):
        items.append(Item(f'nd{phase}-{i}.nef', 'nefdmg', tail_variant(bases.nef_damaged, nonce('nd', i)),
                          NEF_RAW_LONG_EDGE, 3039 * 2014))
    return items
