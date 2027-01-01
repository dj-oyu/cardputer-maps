"""End-to-end synthetic JSI1 format and parser checks."""
from pathlib import Path
import subprocess
import sys
import tempfile

from search_index import build, normalize, PAGE


def test(exe):
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        addr = root/'addresses.csv'
        addr.write_text('name,lat,lon,address,aliases\n'
                        '東京駅,35.6812,139.764,東京都千代田区丸の内1-9-1,Tōkyō Station|とうきょうえき\n'
                        '札幌,43.068,141.35,,サッポロエキ|Sapporo\n'+
                        ''.join(f'duplicate,35.68{i:05},139.76,,\n' for i in range(300)),
                        encoding='utf-8')
        n, size = build(root, extras=[addr])
        assert n >= 306 and size > 3*PAGE
        idx = root/'search.idx'
        subprocess.run([exe, idx, 'fixture'], check=True)
        original = idx.read_bytes()
        for off in [0, PAGE+20]:
            b=bytearray(original)
            b[off] ^= 1
            idx.write_bytes(b)
            subprocess.run([exe, idx, 'corrupt'], check=True)
        assert normalize('サッポロ　Ｓｔａｔｉｏｎ') == 'さっぽろstation'
        assert normalize('Tōkyō') == 'tokyo'
    print('JSI1 page crossing, duplicates, aliases, Japanese addresses and CRC passed')


if __name__ == '__main__':
    test(sys.argv[1])
