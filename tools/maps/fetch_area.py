"""Verify local station-area PLATEAU building leaves. Pass --fetch for missing files."""
import argparse
from hashlib import sha256
from pathlib import Path
from urllib.request import urlopen

from plateau import BASE, HASHES


# MLIT PLATEAU 01100 Sapporo City 2020 edition 7, bldg LOD1.
# Selected from the catalog /datacatalog/3dtiles/01100-bldg-lod1-latest/tileset.json
# by intersecting leaf regions with 141.340,43.062,141.361,43.075 degrees.
WARD = {
    '13102': ('https://assets.cms.plateau.reearth.io/assets/cf/ccca91-acfc-4e01-b114-a56f63c2cd6b/'
              '13102_chuo-ku_pref_2025_citygml_1_op_bldg_3dtiles_13102_chuo-ku_lod1/data/'),
    '01103': ('https://assets.cms.plateau.reearth.io/assets/98/2f5131-ad3c-4551-943a-3607ed6afa3c/'
              '01100_sapporo-shi_city_2020_citygml_7_op_bldg_3dtiles_01103_higashi-ku_lod1/data/'),
    '01101': ('https://assets.cms.plateau.reearth.io/assets/a6/031403-b4dc-4d5d-8c2f-50361fedc764/'
              '01100_sapporo-shi_city_2020_citygml_7_op_bldg_3dtiles_01101_chuo-ku_lod1/data/'),
    '01102': ('https://assets.cms.plateau.reearth.io/assets/b6/2fe16c-44c8-4a42-8138-82c971cd0e2c/'
              '01100_sapporo-shi_city_2020_citygml_7_op_bldg_3dtiles_01102_kita-ku_lod1/data/'),
}
CHUO = {
    '13102-data21.b3dm': '9bd8eef79026570bd9562d17be9c64dc53855fe5557c0fedd7ac567a5902fb93',
    '13102-data22.b3dm': '6f02899fca7a9686527c201a720d7b202e7b1b5bb1a5deff39208a8fd3e9d181',
    '13102-data24.b3dm': 'a77798f85c0e7bb24fd78c70e1b66ccdda8f3b71a0648944645ead0199827f2b',
    '13102-data25.b3dm': '2526b29335e8f9e8bea211d59bc05a328a099aec6c462c37eb7cf968e753aa90',
    '13102-data26.b3dm': 'bea5766fed98fab8c1a219c63abbb798ff5fb26f43ff1c4ac3174ca15438cc32',
    '13102-data27.b3dm': '57285655d14bc0857c18e3cf9373d5cd44b050949bf5379b239c6a95e026e846',
    '13102-data29.b3dm': '6e75b1e66ce6fd63d9a8a859b6fa631225dbec3a2895662f2d1fe661be1acb76',
    '13102-data30.b3dm': '21b321722d7105c4a624ec976f794df6bdb1adef20a341fb19ae8eaf9e8f61e4',
}
SAPPORO = {
    '01101-data12.b3dm': 'a2b51c9e4651e7dd6931640892f3c1ce7bf1a9b06a6a82ff1dfbf774231d27a2',
    '01101-data13.b3dm': '218c65ba8fdef85e80c3ef21c5a0f0cc354f04d3cd23e97bf76e08f9ec2cb273',
    '01101-data25.b3dm': 'b5f723964287d92fd5affd53c0326fd075ca142da930b6419abdf6df4cd838b7',
    '01101-data27.b3dm': '2fbfaa7355a12a9c263827367223dff5bd0e562d2d9e0ec5511c326d1d503e58',
    '01101-data34.b3dm': '7a4e9a1bd1694b0feb9629dc940f2ce240b0637c01f278b8566ca5e6d40f559a',
    '01101-data35.b3dm': '2d7fa73430d97bd48f9609b63c3b5c626155293ade7f63aa33c9a74ec7239d31',
    '01101-data36.b3dm': '0514363546a66d0d3eb1eefacd412ff8a08e796043123003e1525beee28ce5ab',
    '01101-data37.b3dm': '97dc218c58ec77de3b6b38fb3a4f8318a406abcffe5aaf452d2de044749de21b',
    '01101-data4.b3dm': '7791101d4194cc39b6e3261c813bfa358f5f2a83df8aafb7dcb9fe4648fbdd31',
    '01102-data106.b3dm': 'e98219b0fe3f30167b0356f2832038aa08e5e6d1c25e53f0d7cc520a01829211',
    '01102-data107.b3dm': '2d15c682e8670bfdece511c1b8ea45b45c8d11c8b70438a94bd6ec936a9e31b8',
    '01102-data155.b3dm': '22a5e0db7c6730ae39c08f99a974334a8b7f87cb4a09ae4f3b817bc51f43b6b2',
    '01102-data156.b3dm': '771543c7f2f31d5e211613b82acafd9456de036aae99e4746d92bd09b3009cb1',
    '01102-data157.b3dm': '87a99510991155d0c90062b9afa177a7c6be1b0b47acde3ece5a331ba944cd11',
    '01102-data158.b3dm': '22fd2327229ae0c171c515bf2eaf7b917f7db97bc9eed2d04272333ebac065e9',
    '01103-data234.b3dm': '705485e8b57531805cd3ddb086a4374fcbbd62e32ba738e38d95056e2fb37f5e',
    '01103-data236.b3dm': 'f4ea4515894fbb9d3df7576fea4eb862365ba001597b45fc28c664eb8474cf24',
    '01103-data238.b3dm': '7061891513cb1d42732d7ecec8127f1dd324aa79dfa6b2140eb2ac7f4911c7d0',
    '01103-data239.b3dm': '53d019bb1ec4dabeb47e14beb571f8c6aef53efbbd0520711af2beaf38671126',
}


def leaves(city):
    if city == 'tokyo':
        for name, digest in HASHES.items():
            if name.endswith('.b3dm'):
                yield name, BASE+'data/'+name, digest
    else:
        for name, digest in (CHUO if city == 'chuo' else SAPPORO).items():
            ward, leaf = name.split('-')
            yield name, WARD[ward]+leaf, digest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('city', choices=('tokyo', 'chuo', 'sapporo'))
    parser.add_argument('--fetch', action='store_true', help='download missing B3DM files')
    args = parser.parse_args()
    root = Path('build/maps')/('plateau' if args.city == 'tokyo' else 'plateau-'+args.city)
    root.mkdir(parents=True, exist_ok=True)
    manifest = []
    if args.city == 'tokyo' and (root/'tileset.json').exists():
        digest = HASHES['tileset.json']
        if sha256((root/'tileset.json').read_bytes()).hexdigest() != digest:
            parser.error('unexpected Tokyo tileset metadata')
        manifest.append(f'{digest}  tileset.json\n')
    tiles = list(leaves(args.city))
    for name, url, digest in tiles:
        path = root/name
        if path.exists():
            buf = path.read_bytes()
        elif args.fetch:
            print('Fetching', name)
            with urlopen(url, timeout=60) as response:
                buf = response.read(16*1024*1024)
        else:
            parser.error(f'missing {path}, use --fetch')
        if sha256(buf).hexdigest() != digest:
            parser.error(f'checksum mismatch: {path}')
        if not path.exists():
            path.write_bytes(buf)
        manifest.append(f'{digest}  {name}\n')
    (root/'SHA256SUMS').write_bytes(''.join(manifest).encode('ascii'))
    print(f'Verified {len(tiles)} B3DM tiles in {root}')


if __name__ == '__main__':
    main()
