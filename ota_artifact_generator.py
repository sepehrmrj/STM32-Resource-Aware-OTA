
"""Offline generators for the custom STM32 raw-LZ4/BSD1/XDL1 formats.
No network access, no flashing. Always validates reconstruction locally.
For real compression install: py -m pip install lz4
"""
import argparse
import difflib
import struct
from pathlib import Path

U32 = lambda n: struct.pack('<I', n)

def lz4_literals(data):
    # Valid raw LZ4 block, but no compression (fallback only).
    n = len(data)
    out = bytearray([min(n, 15) << 4])
    if n >= 15:
        remaining = n - 15
        while remaining >= 255:
            out.append(255)
            remaining -= 255
        out.append(remaining)
    return bytes(out) + data

def compressed(data):
    try:
        import lz4.block
    except ImportError:
        raise SystemExit('COMPRESSED requires the lz4 module: py -m pip install lz4')
    return lz4.block.compress(data, store_size=False)

def bsd1(old, new):
    # Single control tuple: bytewise difference on shared prefix, literal suffix.
    shared = min(len(old), len(new))
    diff = bytes((new[i] - old[i]) & 255 for i in range(shared))
    return b'BSD1' + U32(len(new)) + U32(0) + U32(shared) + U32(len(new)-shared) + diff + new[shared:]

def xdl1(old, new):
    # Exact old-byte matches using SequenceMatcher; deterministic, not necessarily optimal.
    out = bytearray(b'XDL1' + U32(len(new)))
    matcher = difflib.SequenceMatcher(None, old, new, autojunk=False)
    cursor = 0
    for old_start, new_start, size in matcher.get_matching_blocks():
        if new_start > cursor:
            literal = new[cursor:new_start]
            out += b'\x00' + U32(len(literal)) + literal
        if size:
            out += b'\x01' + U32(old_start) + U32(size)
        cursor = new_start + size
    return bytes(out)

def validate_bsd1(old, patch):
    assert patch[:4] == b'BSD1'
    expected = struct.unpack_from('<I', patch, 4)[0]
    pos, result = 8, bytearray()
    while len(result) < expected:
        offset, diff, extra = struct.unpack_from('<III', patch, pos); pos += 12
        assert diff + extra and offset + diff <= len(old)
        result.extend((old[offset+i] + patch[pos+i]) & 255 for i in range(diff)); pos += diff
        result.extend(patch[pos:pos+extra]); pos += extra
    assert pos == len(patch) and len(result) == expected
    return bytes(result)

def validate_xdl1(old, patch):
    assert patch[:4] == b'XDL1'
    expected = struct.unpack_from('<I', patch, 4)[0]
    pos, result = 8, bytearray()
    while len(result) < expected:
        cmd = patch[pos]; pos += 1
        if cmd == 0:
            n = struct.unpack_from('<I', patch, pos)[0]; pos += 4
            assert n > 0 and pos+n <= len(patch)
            result.extend(patch[pos:pos+n]); pos += n
        elif cmd == 1:
            offset, n = struct.unpack_from('<II', patch, pos); pos += 8
            assert n > 0 and offset+n <= len(old)
            result.extend(old[offset:offset+n])
        else:
            raise ValueError('Bad command')
    assert pos == len(patch) and len(result) == expected
    return bytes(result)

def main():
    p = argparse.ArgumentParser()
    p.add_argument('--old', required=True, type=Path)
    p.add_argument('--new', required=True, type=Path)
    p.add_argument('--outdir', type=Path, default=Path('.'))
    a = p.parse_args()

    old, new = a.old.read_bytes(), a.new.read_bytes()
    if not old or not new or len(new) > 896*1024:
        p.error('Empty input or firmware exceeds 896 KiB')

    a.outdir.mkdir(parents=True, exist_ok=True)

    artifacts = {
        'compressed.bin': compressed(new),
        'bsdiff.bin': bsd1(old, new),
        'xdelta.bin': xdl1(old, new),
    }

    assert validate_bsd1(old, artifacts['bsdiff.bin']) == new
    assert validate_xdl1(old, artifacts['xdelta.bin']) == new

    import lz4.block
    assert lz4.block.decompress(
        artifacts['compressed.bin'],
        uncompressed_size=len(new)
    ) == new

    for name, data in artifacts.items():
        if name != 'compressed.bin' and len(data) > 128*1024:
            p.error(f'{name} exceeds 128 KiB delta patch limit')
        if len(data) > 1024*1024:
            p.error(f'{name} exceeds staging limit')

        (a.outdir / name).write_bytes(data)
        print(f'{name}: {len(data)} bytes (offline reconstruction OK)')

    print('No firmware sent. Check bootloader installation path before hardware testing.')

if __name__ == '__main__':
    main()
