#!/usr/bin/env python3
"""Make the Pebble 2 Duo's sound bank: the Time 2's, at 8 kHz instead of 16.

usage: python3 tools/bank_8k.py resources/voices.bin resources/voices~flint.bin

At 16 kHz every clip (778 KB) is more than the 2 Duo takes in one app: the
install fails. At 8 kHz the bank is half that, and its little speaker loses
nothing to hear. Each clip is decoded, resampled by ffmpeg, and encoded again
(the same layout as tools/convert_audio.py writes, with the rate in kHz in
the header's spare u16: 0 means 16).
"""
import struct
import subprocess
import sys

import ima_adpcm

RATE = 8000


def main():
    src, dst = sys.argv[1:3]
    bank = open(src, 'rb').read()
    count, rate_khz = struct.unpack_from('<HH', bank, 0)
    assert rate_khz in (0, 16), 'already resampled'
    entries = [struct.unpack_from('<II', bank, 4 + 8 * i) for i in range(count)]
    data = b''
    out = []
    for off, n in entries:
        pcm = ima_adpcm.decode(bank[off:off + (n + 1) // 2], n)
        raw = subprocess.run(['ffmpeg', '-v', 'error', '-f', 's16le', '-ar', '16000', '-ac', '1', '-i', '-',
                              '-af', 'aresample=8000:resampler=soxr', '-f', 's16le', '-'],
                             input=struct.pack('<%dh' % len(pcm), *pcm),
                             check=True, capture_output=True).stdout
        s = struct.unpack('<%dh' % (len(raw) // 2), raw)
        out.append((len(data), len(s)))
        data += ima_adpcm.encode(s)
    head = struct.pack('<HH', count, RATE // 1000)
    base = 4 + 8 * count
    for off, n in out:
        head += struct.pack('<II', base + off, n)
    open(dst, 'wb').write(head + data)
    print(f'{dst}: {count} clips, {len(head) + len(data)} bytes')


if __name__ == '__main__':
    main()
