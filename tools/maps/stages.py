"""Summarize mapbench LCD captures. Input names are MODE-API-RUN.txt."""
import csv
import sys
from pathlib import Path
from statistics import mean, median

FIELDS = ("sweep view draw city roads buildings submit blit yields labels bin render "
          "batches stage wait busy pixels dma rects flushes skipped copy").split()
METRICS = ("cpu roads buildings labels yields bin render overhead blit ui draw stage "
           "wait lcd end busy pixels dma rects skipped batches copy").split()


def read(path):
    mode, api, run = path.stem.split('-')
    records = []
    for line in path.read_text().splitlines():
        line = line.removeprefix('  | ').strip()
        if not line.startswith('stage '):
            continue
        parts = line.split()
        r = dict(zip(FIELDS, map(int, parts[1:-1]), strict=True))
        r.update(mode=mode, api=api, run=run, digest=parts[-1])
        r['lcd'] = r['stage'] + r['wait']
        r['end'] = r['draw'] + r['lcd']
        r['overhead'] = r['submit'] - r['bin'] - r['render']
        r['cpu'] = r['city'] - sum(r[f] for f in ('roads','buildings','submit','blit','yields','labels'))
        r['ui'] = r['draw'] - r['city']
        if mode == 'plain':
            for key in ('cpu','roads','buildings','submit','blit','yields','labels','bin','render',
                        'overhead','ui','city','batches'):
                r[key] = None
        if mode != 'plain' and (r['cpu'] < 0 or r['overhead'] < 0):
            raise ValueError(f'{path}: timing overlap {line}')
        records.append(r)
    if [(r['sweep'], r['view']) for r in records] != [(j,i) for j in range(6) for i in range(6)]:
        raise ValueError(f'{path}: incomplete sweep')
    return records


def write(path, rows):
    with path.open('w',newline='') as fp:
        w = csv.DictWriter(fp,fieldnames=rows[0])
        w.writeheader()
        w.writerows(rows)


def main(root):
    # Burst captures contain only six warm-up stages and an aggregate.
    raw = [r for p in sorted(root.glob('*-*-*.txt'))
           if not p.name.startswith(('stream-', 'serial-')) for r in read(p)]
    if not raw:
        raise ValueError('No MODE-API-RUN.txt captures found')
    write(root/'samples.csv',raw)
    results = []
    for mode, api in sorted(set((r['mode'],r['api']) for r in raw)):
        data = [r for r in raw if r['sweep'] and r['mode']==mode and r['api']==api]
        for layer in ('all','roads','city'):
            if mode == 'still' and layer != 'all':
                continue
            subset = [r for r in data if layer=='all' or r['view']%2==(layer=='city')]
            rows = [r for r in subset if r['flushes']==1 and
                    (r['pixels']==0 and r['skipped']==1 if mode=='still'
                     else r['pixels']>0 and r['skipped']==0 and r['dma']>0)]
            if not rows:
                raise ValueError(f'No isolated LCD samples: {mode} {api} {layer}')
            entry = dict(mode=mode, api=api, layer=layer, n=len(rows), excluded=len(subset)-len(rows))
            for field in METRICS:
                entry[field] = None if rows[0][field] is None else round(mean(r[field] for r in rows),2)
            entry['median_end'] = median(r['end'] for r in rows)
            results.append(entry)
            if layer=='all':
                print(mode,api,len(rows),*[entry[f] for f in ('draw','blit','copy','lcd','end','pixels')])
    write(root/'summary.csv',results)


if __name__ == '__main__':
    main(Path(sys.argv[1]))
