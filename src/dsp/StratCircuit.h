#pragma once
// ============================================================================
// StratCircuit: ストラトキャスターの電気回路（ピックアップ → ポット → ケーブル）
//
//          ┌──── ピックアップ (選択されたもの。2 つなら並列) ────┐
//   EMF ─ R_p ─┬─ L ─┬─ A ──┬── ボリューム上側 R1 ── B ──┬── 出力 (ケーブルの先)
//              └ R_e ┘      ├─ C_p                       ├─ R2（ボリューム下側）
//                           ├─ トーン R_t ─ C_t          ├─ C_cable
//                           └─ (2 つ目のトーン)          └─ R_in (1MΩ)
//
// - EMF : ピックアップが弦の動きから作る起電力
// - R_p : コイルの巻線抵抗,  L: インダクタンス,  R_e: 渦電流損（磁石・ポールの損失）
// - C_p : 巻線間の浮遊容量
// - ケーブル容量と L が共振し、3〜5kHz 付近にピーク（ストラトらしいきらびやかさ）ができる
//
// 配線はモダン仕様: Tone 1 = ネック, Tone 2 = ミドルとブリッジ
// ============================================================================

#include "LinearCircuit.h"

namespace phis {

// 回路定数。テストからも同じ値を参照できるよう公開している。
struct StratElectrical {
    // ヴィンテージ系シングルコイル（3 つとも同じ仕様と仮定）
    static constexpr double kCoilResistance = 5800.0;     // Ω
    static constexpr double kCoilInductance = 2.25;       // H
    static constexpr double kEddyResistance = 400e3;      // Ω (L と並列)
    static constexpr double kCoilCapacitance = 110e-12;   // F
    static constexpr double kVolumePot = 250e3;           // Ω (A カーブ)
    static constexpr double kTonePot = 250e3;             // Ω (A カーブ)
    static constexpr double kToneCap = 0.022e-6;          // F
    static constexpr double kLoadResistance = 1e6;        // Ω (アンプ / DI の入力)
    static constexpr double kMinResistance = 1.0;         // ポットを端まで回したときの残り
    static constexpr double kWarpHz = 4000.0;             // 共振付近で応答を一致させる

    // A カーブ（オーディオテーパー）: 半分回すと抵抗値が 10%。
    // 耳は音量を対数的に感じるので、ボリュームはこのカーブが自然に聞こえる。
    static double audioTaper(double x);
};

struct StratControls {
    int selector = 5;        // 1 = ブリッジ, 2 = ブリッジ+ミドル, 3 = ミドル, 4 = ミドル+ネック, 5 = ネック
    float volume = 1.0f;     // 0..1
    float tone1 = 1.0f;      // 0..1 (ネック)
    float tone2 = 1.0f;      // 0..1 (ミドル, ブリッジ)
    float cablePf = 400.0f;  // ケーブル + 入力側の容量 [pF]
};

class StratCircuit {
public:
    static constexpr int kBridge = 0;
    static constexpr int kMiddle = 1;
    static constexpr int kNeck = 2;

    void prepare(double sampleRate);
    void setControls(const StratControls& controls);

    // emf[3] = 各ピックアップの起電力 [V]（ブリッジ, ミドル, ネックの順）
    float process(const float* emf);

    // ある切り替え位置で使われるピックアップか
    static bool usesPickup(int selector, int pickup);

private:
    // 1 つの切り替え位置ぶんの回路と、値を変えるための素子番号
    struct Instance {
        LinearCircuit circuit;
        int pickupOfInput[2] { 0, 0 };
        int numInputs = 0;
        int outputNode = 0;
        int volumeTop = -1;
        int volumeBottom = -1;
        int toneResistor[2] { -1, -1 }; // [0] = Tone 1, [1] = Tone 2
        int cable = -1;
    };

    void build(Instance& inst, int selector);
    void applyControls(Instance& inst);
    static double runInstance(Instance& inst, const float* emf);

    double sampleRate_ = 48000.0;
    StratControls controls_;
    Instance instances_[2];
    int current_ = 0;
    // 切り替え時は新旧の回路を 10ms かけてクロスフェード（プツッというノイズを防ぐ）
    int fadeLength_ = 480;
    int fadeRemaining_ = 0;
};

} // namespace phis
