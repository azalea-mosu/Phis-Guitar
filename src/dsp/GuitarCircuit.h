#pragma once
// ============================================================================
// GuitarCircuit: ギターの電気回路（ピックアップ → ポット → ケーブル）。ストラトとテレキャスターの 2 種類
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
// 配線:
//   ストラト   モダン仕様: Tone 1 = ネック, Tone 2 = ミドルとブリッジ
//   テレキャス 1967 年以降の標準: トーンは 1 つで、3 点セレクターのどこでも効く
// ============================================================================

#include "LinearCircuit.h"

namespace phis {

enum class GuitarModel { strat, tele };

// コイル 1 個ぶんの電気的な値
struct PickupSpec {
    double resistance;     // Ω   巻線抵抗
    double inductance;     // H
    double eddyResistance; // Ω   渦電流損（L と並列）。小さいほど共振の山がなだらかになる
    double capacitance;    // F   巻線間の浮遊容量
    double coverHz = 0.0;  // 金属カバーが磁束の速い変化をさえぎり始める周波数（0 = カバーなし）
};

// 回路定数。テストからも同じ値を参照できるよう公開している。
struct CircuitSpec {
    PickupSpec pickups[3]; // ブリッジ, ミドル, ネック
    double toneCap;        // F

    // どちらのギターも同じ
    static constexpr double kVolumePot = 250e3;           // Ω (A カーブ)
    static constexpr double kTonePot = 250e3;             // Ω (A カーブ)
    static constexpr double kLoadResistance = 1e6;        // Ω (アンプ / DI の入力)
    static constexpr double kMinResistance = 1.0;         // ポットを端まで回したときの残り
    static constexpr double kWarpHz = 4000.0;             // 共振付近で応答を一致させる

    // A カーブ（オーディオテーパー）: 半分回すと抵抗値が 10%。
    // 耳は音量を対数的に感じるので、ボリュームはこのカーブが自然に聞こえる。
    static double audioTaper(double x);

    static const CircuitSpec& of(GuitarModel model);
};

// ストラト: ヴィンテージ系シングルコイル（3 つとも同じ仕様と仮定）
inline constexpr CircuitSpec kStratSpec {
    { { 5800.0, 2.25, 400e3, 110e-12 }, { 5800.0, 2.25, 400e3, 110e-12 }, { 5800.0, 2.25, 400e3, 110e-12 } },
    0.022e-6,
};

// テレキャスター: 抵抗とインダクタンスは Fender Pure Vintage '52 の公表値
//   （ブリッジ 6.6kΩ・3.8H、ネック 7.2kΩ・2.4H）。
// 浮遊容量は、コイル単体の測定報告（136pF 前後）から。
// 渦電流損は公表値が無いので推定:
//   ブリッジ … 裏に鉄板が付いているぶん、ストラトより少し多い
//   ネック   … 金属（真ちゅう）のカバーの効果が大きい。2 つに分けて表す
//              ・コイルのエネルギーを吸う   → 渦電流損 80kΩ（共振の山が消える）
//              ・弦からの磁束の速い変化を、カバーを輪になって流れる電流が打ち消す → 2.4kHz の 1 次のローパス
//              「470pF・200kΩ の負荷で山が無く、3.2kHz あたりから落ちる」という測定報告に合わせた
//              （抵抗だけだと、山は消えても 6kHz まで平らに残った。tests/test_pickup.cpp で確かめている）
// トーンのコンデンサーは 1983 年以降の 0.022µF（それより前は 0.05µF）。
inline constexpr CircuitSpec kTeleSpec {
    { { 6600.0, 3.8, 300e3, 140e-12 }, {}, { 7200.0, 2.4, 80e3, 140e-12, 2400.0 } },
    0.022e-6,
};

struct CircuitControls {
    GuitarModel model = GuitarModel::strat;
    // ストラト: 1 = ブリッジ, 2 = ブリッジ+ミドル, 3 = ミドル, 4 = ミドル+ネック, 5 = ネック
    // テレ:     1 = ブリッジ, 2 = ブリッジ+ネック, 3 = ネック
    int selector = 5;
    float volume = 1.0f;     // 0..1
    float tone1 = 1.0f;      // 0..1 (ストラトはネック。テレはこれ 1 つ)
    float tone2 = 1.0f;      // 0..1 (ストラトのミドル, ブリッジ)
    float cablePf = 400.0f;  // ケーブル + 入力側の容量 [pF]

    int numSelectorPositions() const { return model == GuitarModel::tele ? 3 : 5; }
};

class GuitarCircuit {
public:
    static constexpr int kBridge = 0;
    static constexpr int kMiddle = 1;
    static constexpr int kNeck = 2;

    void prepare(double sampleRate);
    void setControls(const CircuitControls& controls);

    // emf[3] = 各ピックアップの起電力 [V]（ブリッジ, ミドル, ネックの順）
    float process(const float* emf);

    // ある切り替え位置で使われるピックアップか
    static bool usesPickup(GuitarModel model, int selector, int pickup);

private:
    // 1 つの切り替え位置ぶんの回路と、値を変えるための素子番号
    struct Instance {
        LinearCircuit circuit;
        int pickupOfInput[2] { 0, 0 };
        double coilResistance[2] { 1.0, 1.0 };
        int numInputs = 0;
        int outputNode = 0;
        int volumeTop = -1;
        int volumeBottom = -1;
        int toneResistor[2] { -1, -1 }; // [0] = Tone 1, [1] = Tone 2
        int cable = -1;
    };

    void build(Instance& inst);
    void applyControls(Instance& inst);
    // 金属カバーのローパス（ネックだけ）。係数は prepare と切り替えのときに決める
    void updateCover();
    float coverB_ = 0.0f, coverA_ = 0.0f, coverX_ = 0.0f, coverY_ = 0.0f;

    static double runInstance(Instance& inst, const float* emf);

    double sampleRate_ = 48000.0;
    CircuitControls controls_;
    Instance instances_[2];
    int current_ = 0;
    // 切り替え時は新旧の回路を 10ms かけてクロスフェード（プツッというノイズを防ぐ）
    int fadeLength_ = 480;
    int fadeRemaining_ = 0;
};

} // namespace phis
