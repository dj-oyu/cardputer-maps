# Cardputer Maps

[English](README.md) · [操作方法](docs/USAGE.md) · [ローカルでの準備](docs/modules/maps.md)

CardputerOS の 320 × 170 画面で使うオフライン地図アプリです。
東京駅から皇居外苑方面へ歩く仮想 GNSS を動かしながら別の地域を閲覧できます。
K で関東、B で北海道、S で札幌駅周辺、Enter で東京の現在地に戻ります。
J で全国、M で地図一覧を開きます。

ローカルで生成できる試作版は 8 地方の概略図と 2 駅周辺の詳細図を含みます。
両駅周辺で施設検索、地点保存、徒歩経路探索が使えます。東京では選んだ経路の模擬歩行と PLATEAU の簡易建物表示にも対応しています。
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

地方版では **3** キーで建物表示を GL 描画、CPU 描画、非表示の順に切り替えます。**4** キーで道路の GL 描画を切り替えます。道路の初期設定は CPU 描画です。東京の SD 試験版は道路と建物を同じ GL レイヤーに描きます。GL 描画には `cz_gl_create_layer` と `cz_gl_present_layer` を備えた CardputerOS が必要です。
**Q** キーで CPU による座標変換と GL 描画の説明を表示します。CPU、NEON、QPU の座標変換の比較は独立した `mapgeom` コマンドで行います。ベクトル検索は従来どおり **V** キーで切り替え、初期値は NEON です。
QEMU 統合テストは OS 側の tests/integration に配置します。[東京の実機計測結果](docs/modules/maps.md#rendering-benchmark)を掲載しています。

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
