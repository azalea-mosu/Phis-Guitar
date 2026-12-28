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

キースイッチは、切り替えたい音より少し前に置く。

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
