# Cardputer Maps

[English](README.md) · [操作方法](docs/USAGE.md) · [ローカルでの準備](docs/modules/maps.md)

CardputerOS の 320 × 170 画面で使うオフライン地図アプリです。
東京駅から皇居外苑方面へ歩く仮想 GNSS を動かしながら別の地域を閲覧できます。
K で関東、B で北海道、S で札幌駅周辺、Enter で東京の現在地に戻ります。
J で全国、M で地図一覧を開きます。

ローカルで生成できる試作版は 8 地方の概略図と 2 駅周辺の詳細図を含みます。
東京では歩行経路探索と PLATEAU の簡易建物表示、両駅周辺では施設検索が使えます。
[仕様と対象範囲](docs/modules/maps-regions.md)は試作段階で、実機でも測位は模擬です。

## モジュールのビルド

Linux で Make、GCC、Python 3.10 以降、gcc-aarch64-linux-gnu を用意します。

```sh
make -j4
make test
```

生成物は OS にリンクする AArch64 再配置可能オブジェクトです。
起動用のカーネルを作るには、互換性のある [CardputerOS](https://github.com/dj-oyu/cardputerOS)
のソースツリーへ apps/maps ディレクトリをコピーし、OS 側のヘッダーを使って
通常の strict ビルドを行います。このリポジトリには単体コンパイルとホストテスト用に
MIT ライセンスのヘッダーの一部を収録しています。OS バイナリとファームウェアは含みません。

TinyGL の建物表示は glVertex2f と glColor3ub を使用し、未対応時は CPU 描画に戻ります。
QPU 検索には対応する VC ドライバが必要です。標準は NEON です。
QEMU 統合テストは OS 側の tests/integration に配置します。実機性能は未測定です。

## 地図の準備

```sh
python3 -B tools/maps/fetch.py --japan
```

[SD カードへの配置手順](docs/modules/maps.md#regional-preview)に従ってください。
架空の街はダウンロードなしで動きます。地図変換はローカルでのみ行います。
CI はアプリのコンパイルと合成データのテストに限定し、地図データは Git に含めません。
ソフトウェアは [MIT](LICENSE) です。地図には個別の利用条件があります。

* © [OpenStreetMap contributors](https://www.openstreetmap.org/copyright)、ODbL
* [Natural Earth](https://www.naturalearthdata.com/about/terms-of-use/)、パブリックドメイン
* [Project PLATEAU](https://www.mlit.go.jp/plateau/faq/)、千代田区 2025 年度 LOD1 の属性から建物を直方体に加工
