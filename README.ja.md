# Cardputer Maps

[English](README.md) · [操作方法](docs/USAGE.md) · [ローカルでの準備](docs/modules/maps.md)

CardputerOS の 320 × 170 画面で使うオフライン地図アプリです。
東京駅から皇居外苑方面へ歩く仮想 GNSS を動かしながら別の地域を閲覧できます。
M で地図一覧を開き、広域地図で Enter を押すと現在地に戻ります。

ローカルで生成できる試作版は 8 地方の概略図と 2 駅周辺の詳細図を含みます。
両駅周辺で施設検索、地点保存、徒歩経路探索が使えます。東京では選んだ経路の模擬歩行と PLATEAU の簡易建物表示にも対応しています。
[仕様と対象範囲](docs/modules/maps-regions.md)は地域ごとに異なります。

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

[CMP1 地図パック](docs/modules/maps-cmp1.md)を PC で作成し、SD の /maps/packs/ に配置します。
地図の追加・更新・削除はアプリ終了中に行い、再起動した地図アプリが一覧を読み取ります。
**A** でパックを選び、**G** で EXT 5V 給電と Cap LoRa の GNSS 受信を切り替えます。**H** で両方の状態を確認できます。
徒歩の目的地を選んだら **Enter** で現在地への追従を再開します。経路から30mを超える逸脱を3回連続で確認すると再探索します。
施設と徒歩グラフを収録した地域では検索と経路探索が使えます。現在地からの案内には範囲内の測位が必要です。
GNSS を使う場合は GPIO15 の受信をシェルから分離する CardputerOS が必要です。

道路・建物は GL 描画を優先し、**3** で建物を表示・非表示にします。
地域名と縮尺をOSのステータスバーに表示し、その下の320×158画素を地図に使います。
**I/O** で0.25〜2,000 m/pxまで拡大・縮小できます。8 m/pxを超えるとオフライン広域地図に切り替わります。全国索引があれば地域をまたいで移動し、移動先で詳細地図に戻れます。
**S** で検索して **Enter** で選ぶと右側に名称と距離が出ます。**W** でピンを消します。
**B** でブックマーク一覧を開き、Aで追加、Dで削除、Enterで移動します。全国版では全区画で共通の一覧を使います。以前の区画別ブックマークはその区画で **Y** を押すと開けます。
**Q/E** で15度ずつ回転、**0** で北を上に戻し、**U** で進行方向の追従を切り替えます。
**Tab** でHUDを切り替え、**H** で操作一覧を開き、**H** または **Esc** で閉じます。
ベクトル検索は **V** で切り替え、初期値は NEON です。
[東京の実機計測結果](docs/modules/maps.md#rendering-benchmark)を掲載しています。

## 地図の準備

任意の地域の OSM XML と [PLATEAU の建物](docs/modules/maps-plateau.md)を
[地域別パックに変換](docs/modules/maps-cmp1.md)できます。PLATEAU は省略できます。
**MAP** 表示では **R** で出発地を設定し、**S** で目的地を検索します。
**Y** の保存地点はパック ID ごとに保持します。

従来の地方概略図を使う場合は次を実行します。

```sh
python3 -B tools/maps/fetch.py --japan
```

[SD カードへの配置手順](docs/modules/maps.md#regional-preview)に従ってください。
全国索引を入れたら **A** → **Japan...** で都市を選ぶか、緯度・経度を入力できます。

地図未導入時は **No Data** を表示します。全国の地図形状は [Actions 変換・合成手順](docs/modules/maps-japan.md) を参照してください。
公開成果物は1日間だけ保存し、地図データは Git に含めません。
ソフトウェアは [MIT](LICENSE) です。地図には個別の利用条件があります。

* © [OpenStreetMap contributors](https://www.openstreetmap.org/copyright)、ODbL
* [Natural Earth](https://www.naturalearthdata.com/about/terms-of-use/)、パブリックドメイン
* [Project PLATEAU](https://www.mlit.go.jp/plateau/faq/)、国土交通省の東京・札幌の建築物データを地図向けに加工

### 全国地図での周辺検索
[追加データ](docs/modules/maps-japan.md#nearby-search-and-walking)を入れた地域では、全国地図の隣接区画を含めて **S** から施設検索、**L** から徒歩経路の手順表示ができます。探索範囲は周辺に限られます。

全国地図で区画をまたぐ市街地の徒歩探索に対応しました。**R** で出発地を指定し、**O** で縮小して移動した後、目的地で **W** を押します。[操作方法](docs/USAGE.md#walking-across-map-cells)

## ナビの操作

**K** で地図の診断、全国検索、GPSの記録・再生、表示の保存設定、目的地への復帰を選べます。
音声モデルがある端末では **J** で日本語の徒歩案内を切り替えられます。
終了時に表示位置を保存します。GPSログは記録を開始した場合だけSDに残ります。
[操作と保存内容](docs/USAGE.md#map-tools-and-privacy)・[全国検索](docs/modules/maps-search.md)・[SDへの導入](docs/modules/maps-japan.md)
