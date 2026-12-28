# Phis Guitar

物理モデリングによるエレキギター音源（VST3 / Windows / Cubase 向け、個人用）。
まずストラトキャスターを作り、次にテレキャスターを作る。

- 設計要綱: [docs/spec.md](docs/spec.md)
- コード解説: [docs/learning/](docs/learning/)

## Windows で使う

1. GitHub の **Actions** タブ → 最新の「Build (Windows)」→ **Artifacts** の `PhisGuitar-windows` をダウンロードして展開する。
2. 中身:
   - `Phis Guitar.vst3`: フォルダごと `C:\Program Files\Common Files\VST3\` にコピーする。
   - `Phis Guitar.exe`: スタンドアロン版。初回起動時に左上の **Options → Audio/MIDI Settings** で出力デバイスを選ぶ。画面の鍵盤で試奏できる。
   - `demo.wav`: DSP だけで書き出したデモ音源。
3. Cubase: **スタジオ → VST プラグインマネージャー** で再スキャンし、インストゥルメントトラックに「Phis Guitar」を挿す。

## 奏法の切り替え（キースイッチ）

ギターの音域より下の鍵盤（Cubase の表記で C0〜B0、MIDI 24〜35）で奏法を切り替える。
一度押すと、次に別のキースイッチを押すまでその奏法が続く。いまの奏法は画面の右上に出る。

| 鍵盤 | 奏法 |
|---|---|
| C0 | 通常 |
| C#0 | ブラッシング（左手で弦に触れたまま弾く「チャッ」という音） |
| D0 | スライド（音を重ねて弾くと、弾き直さずに指を滑らせてつなぐ） |

キースイッチは、切り替えたい音より少し前に置く。

スライドの打ち込み方:

- 出発点の音を伸ばしたまま、行き先の音を重ねる。重ねた時点で滑り始める。重ねなければ普通に弾く。
- 行き先の音のベロシティが高いほど速く滑る（0.8 = MIDI 102 で、2 フレット 約 0.08 秒、12 フレット 約 0.19 秒）。
- 行き先の音だけを先に離すと、元の音へ滑って戻る。
- 和音もまとめて動かせる。近い弦から順に割り当てるので、大きく動かすときは MIDI チャンネルで弦を指定すると確実。
- 開放弦からは滑らせられない（普通に弾く）。

## ビルド（ローカル）

```
cmake -S . -B build
cmake --build build --config Release
```

DSP だけを確かめたいとき（JUCE を取得しない）:

```
cmake -S . -B build-dsp -DPHIS_BUILD_PLUGIN=OFF
cmake --build build-dsp
build-dsp/phis_render demo.wav
```

テスト（音程、倍音の位置、減衰を数値で確認する）:

```
ctest --test-dir build-dsp --output-on-failure
```
