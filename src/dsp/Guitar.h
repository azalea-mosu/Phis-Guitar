#pragma once
// ============================================================================
// Guitar: 6 本の弦をまとめ、MIDI ノートを「どの弦の何フレットか」に割り当てる
//
// ギターは「弦 1 本につき同時に 1 音」しか出せない。シンセのボイス管理と違い、
// 同じ弦で新しい音を弾けば前の音は止まる。これを最初から構造に入れておく。
// JUCE に依存しない純粋な C++ なので、プラグインからも WAV 書き出しツールからも使える。
// ============================================================================

#include "GuitarString.h"
#include "MagneticPickup.h"
#include "StratCircuit.h"

#include <array>
#include <cstdint>

namespace phis {

struct GuitarParams {
    float sustainT60 = 6.0f;     // 6 弦開放の基音の減衰時間 [秒]
    float damping = 0.5f;        // 0..1 高域の減衰の速さ（古い弦ほど大きい）
    float stiffness = 1.0f;      // 非調和性の倍率（1 = 標準的な弦の計算値）
    float pluckPosition = 0.13f;
    float brightness = 0.5f;

    // ---- ピックアップと回路 ----
    StratControls controls;       // セレクター、ボリューム、トーン、ケーブル
    float pickupHeightMm = 2.5f;  // 弦とポールピースの距離
};

// 弦 1 本の物理的な仕様。非調和性係数 B の計算に使う。
struct StringSpec {
    int openNote;          // 開放弦の MIDI ノート
    double coreDiameterMm; // 芯線の直径（巻弦は芯線、プレーン弦は弦そのもの）
    double tensionN;       // 張力 [N]
};

class Guitar {
public:
    // constexpr: コンパイル時に決まる定数。配列サイズなどに使える。
    static constexpr int kNumStrings = 6;
    static constexpr int kNumFrets = 22;

    void prepare(double sampleRate);
    void setParams(const GuitarParams& params);

    void noteOn(int midiNote, float velocity);
    void noteOff(int midiNote);
    void allNotesOff();

    // numSamples 分のモノラル信号を out に書く（上書き）
    void render(float* out, int numSamples);

    static constexpr int kNumPickups = 3; // ブリッジ, ミドル, ネック

private:
    int chooseString(int midiNote) const;
    float inharmonicityFor(int stringIndex, int fret) const;

    // ストラト標準: スケール 25.5インチ (648mm)、ゲージ .010-.046、レギュラーチューニング。
    // 芯線径・張力は一般的な弦メーカーの公表値に近い概算。6 弦 (低音 E) → 1 弦の順。
    static constexpr double kScaleLengthM = 0.648;
    std::array<StringSpec, kNumStrings> specs_ { {
        { 40, 0.508, 75.0 }, // E2 .046 (巻)
        { 45, 0.457, 84.0 }, // A2 .036 (巻)
        { 50, 0.406, 82.0 }, // D3 .026 (巻)
        { 55, 0.432, 74.5 }, // G3 .017 (プレーン)
        { 59, 0.330, 69.6 }, // B3 .013
        { 64, 0.254, 72.6 }, // E4 .010
    } };
    std::array<double, kNumStrings> openInharmonicity_ {};

    // ピックアップ中心までのブリッジ（サドル）からの距離 [mm]。[弦][ピックアップ]
    // ブリッジ側は斜めに付いていて、高音弦ほどブリッジに近い。概算値。
    static constexpr double kPickupDistanceMm[kNumStrings][kNumPickups] = {
        { 47.0, 99.0, 158.0 }, // 6 弦
        { 45.0, 99.0, 158.0 },
        { 43.0, 99.0, 158.0 },
        { 41.0, 99.0, 158.0 },
        { 39.0, 99.0, 158.0 },
        { 37.0, 99.0, 158.0 }, // 1 弦
    };
    // 各弦・各ピックアップで「何サンプル前の出力を引くか」（櫛形フィルタの遅延）
    std::array<std::array<float, kNumPickups>, kNumStrings> pickupDelay_ {};
    std::array<std::array<MagneticPickup, kNumPickups>, kNumStrings> sensors_ {};
    MagneticParams magnetic_;
    StratCircuit circuit_;
    double sampleRate_ = 48000.0;
    std::array<GuitarString, kNumStrings> strings_;
    // 各弦で今押さえている（鍵盤を押している）ノート。-1 なら押さえていない
    std::array<int, kNumStrings> heldNote_ { -1, -1, -1, -1, -1, -1 };

    GuitarParams params_;
    std::uint32_t pluckCounter_ = 0;
};

} // namespace phis
