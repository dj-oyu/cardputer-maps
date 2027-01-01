"""Build optional JSI1 prefix pages from a JWA3 or JWA2 directory and/or public address rows."""
import argparse
import csv
import math
import os
from pathlib import Path
import sqlite3
import struct
import tempfile
import xml.etree.ElementTree as ET
import zlib

from japan_walk import LIMIT, NOTICE, allowed
from walk_layout import read_index

PAGE = 4096
ROW = struct.Struct('<iiBBB')
HEADER = struct.Struct('<4sIII8sI')
LAT = (190000000, 470000000)
LON = (1200000000, 1550000000)


def normalize(name):
    out = []
    for c in name:
        if '！' <= c <= '～':
            c = chr(ord(c)-0xfee0)
        if 'ァ' <= c <= 'ヶ':
            c = chr(ord(c)-96)
        if 'A' <= c <= 'Z':
            c = c.lower()
        if c in 'ōŌūŪ':
            c = 'oouu'['ōŌūŪ'.index(c)]
        if c not in ' \t　・':
            out.append(c)
    return ''.join(out).replace('丁目', '-').replace('番地', '-').replace('番', '-').removesuffix('号')


def clean(s):
    return ''.join(c if ord(c) >= 32 else ' ' for c in s).strip()


def read_walk(root, stations):
    paged = (root/'walk3.idx').exists()
    rows, tag = read_index((root/('walk3.idx' if paged else 'walk2.idx')).read_bytes(), paged)

    def places():
        current, f = -1, None
        try:
            for key, (off, packed, length, crc, *_) in sorted(rows.items(), key=lambda p: (p[1][1] >> 22, p[1][0])):
                if not packed:
                    continue
                shard, size = divmod(packed, LIMIT)
                if not 0 < size < LIMIT or not 8 <= length <= LIMIT or off < 16 or shard >= 1000:
                    raise ValueError('invalid POI span')
                if shard != current:
                    if f:
                        f.close()
                    current = shard
                    f = (root / f'{"u" if paged else "v"}{shard:03d}.bin').open('rb')
                    if f.read(16) != struct.pack('<4sIII', b'JWS3' if paged else b'JWS2', shard, *tag):
                        raise ValueError('mixed walking releases')
                f.seek(off)
                stream = zlib.decompressobj(-15)
                data = stream.decompress(f.read(size), length+1)
                if (len(data) != length or not stream.eof or stream.unused_data or data[:4] != b'POI2'
                        or zlib.crc32(data) != crc):
                    raise ValueError('damaged POI block')
                lat, lon = (key >> 16)*250000+125000, (key & 65535)*250000+125000
                dx = 111320 * math.cos(math.radians(lat / 1e7))
                pos = 8
                for _ in range(struct.unpack_from('<I', data, 4)[0]):
                    x, y, kind, n = struct.unpack_from('<hhBB', data, pos)
                    pos += 6
                    if not n or pos+n > length or kind > 11:
                        raise ValueError('invalid POI record')
                    label = data[pos:pos+n]
                    pos += n
                    if stations and kind != 1:
                        continue
                    name, _, aliases = label.decode().partition('\t')
                    # POI2 aliases also include category words. Never index generic
                    # ASCII category tokens as if they were unique destinations.
                    keys = [a for a in aliases.split() if not a.isascii()]
                    yield lat+round(y*1e7/110940), lon+round(x*1e7/dx), kind, name, keys
                if pos != length:
                    raise ValueError('trailing POI bytes')
        finally:
            if f:
                f.close()

    return places(), struct.pack('<II', *tag), 3 if paged else 2


def extra_rows(path):
    if path.suffix.lower() == '.csv':
        with path.open(encoding='utf-8-sig', newline='') as f:
            for row in csv.DictReader(f):
                name = row.get('name') or row['address']
                keys = [row.get('address', '')] + (row.get('aliases') or '').split('|')
                yield round(float(row['lat'])*1e7), round(float(row['lon'])*1e7), 0, name, keys
        return
    # Only actual point addresses. Do not invent entrances from bounding boxes.
    for event, elem in ET.iterparse(path):
        if elem.tag == 'node':
            tags = {t.get('k'): t.get('v', '') for t in elem.findall('tag')}
            if allowed(tags):
                names = [tags.get(k, '') for k in ('name', 'name:ja', 'name:en', 'name:ja-Hira', 'name:ja_kana',
                                                    'alt_name', 'short_name', 'official_name')]
                parts = [tags.get('addr:'+k, '') for k in ('province','city','ward','suburb','quarter','neighbourhood',
                                                           'street','housenumber')]
                addr = tags.get('addr:full') or ''.join(parts)
                name = next(filter(None, names), addr)
                if name:
                    keys = [n for x in names for n in x.split(';')] + [addr]
                    keys += [''.join(parts[i:]) for i in range(1,7) if parts[i]]
                    yield round(float(elem.get('lat'))*1e7), round(float(elem.get('lon'))*1e7), 0, name, keys
        if elem.tag in ('node','way','relation'):
            elem.clear()


def records(rows):
    for lat, lon, kind, name, aliases in rows:
        if not (LAT[0] <= lat <= LAT[1] and LON[0] <= lon <= LON[1]):
            raise ValueError('outside Japan coordinates')
        label = clean(name).encode()[:95].decode(errors='ignore').encode()
        if not label:
            continue
        for key in sorted({normalize(clean(x)) for x in [name, *aliases]}):
            raw = key.encode()[:95].decode(errors='ignore').encode()
            if raw:
                yield raw, label, lat, lon, kind


def write_pages(f, rows, tag, version):
    def page(payload):
        body = payload.ljust(PAGE-4, b'\0')
        f.write(body+struct.pack('<I', zlib.crc32(body)))

    f.seek(PAGE)
    pages = count = n = 0
    buf = bytearray()
    for key, label, lat, lon, kind in rows:
        entry = ROW.pack(lat, lon, len(key), len(label), kind)+key+label
        if 8+len(buf)+len(entry) > PAGE-4:
            page(struct.pack('<II', pages, n)+buf)
            pages += 1
            buf.clear()
            n = 0
        buf.extend(entry)
        count += 1
        n += 1
    if not n:
        raise ValueError('no names or addresses')
    page(struct.pack('<II', pages, n)+buf)
    pages += 1
    if pages > 524286:
        raise ValueError('index exceeds 2 GiB')
    f.seek(0)
    page(HEADER.pack(b'JSI1', PAGE, pages, count, tag, version))
    return count, (pages+1)*PAGE


def build(out, root=None, extras=(), stations=False):
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out) as td:
        tmp = Path(td)
        db = sqlite3.connect(tmp/'rows.db')
        try:
            db.execute('pragma journal_mode=off')
            db.execute('pragma temp_store=file')
            db.execute('pragma cache_size=-65536')
            db.execute('create table entries (key blob,label blob,lat integer,lon integer,kind integer)')
            tag, version = bytes(8), 0
            if root:
                rows, tag, version = read_walk(root, stations)
                db.executemany('insert into entries values(?,?,?,?,?)', records(rows))
            for extra in extras:
                db.executemany('insert into entries values(?,?,?,?,?)', records(extra_rows(extra)))
            query = 'select distinct key,label,lat,lon,kind from entries order by key,label,lat,lon,kind'
            with (tmp/'search.idx').open('wb') as f:
                result = write_pages(f, db.execute(query), tag, version)
            (tmp/'search-license.txt').write_text(NOTICE+'Name and address prefix index. Keep extra data licences separately.\n',encoding='utf-8')
            for name in ('search-license.txt','search.idx'):
                os.replace(tmp/name, out/name)
            return result
        finally:
            db.close()


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--walk', type=Path)
    ap.add_argument('--out', required=True, type=Path)
    ap.add_argument('--extra', action='append', default=[], type=Path, help='UTF-8 address CSV or OSM node XML')
    ap.add_argument('--stations', action='store_true', help='only station-category entries from walking data')
    args = ap.parse_args()
    print('records=%d bytes=%d' % build(args.out,args.walk,args.extra,args.stations))
