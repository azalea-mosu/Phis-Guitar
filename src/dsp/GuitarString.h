#pragma once
// ============================================================================
// GuitarString: 弦 1 本のデジタル導波管（digital waveguide）モデル
//
// 1 つの「偏波（振動方向）」のループ:
//
//   励振 ──►(+)───────────────────────────────────────┬──► 出力
//            ▲                                         │
//            │                                    [遅延線 N]   整数サンプル
//            │                                         │
//         [損失]◄──[分散 AP×16]◄──[小数遅延 AP]◄────────┘
//
//   ループ 1 周の遅延 = N + 小数遅延 + 分散 + 損失フィルタの遅れ = 1 周期
//
// 弦は縦（指板に垂直）と横（指板に平行）の 2 方向に振動し、両者は周波数・減衰が
// わずかに違う。このループを 2 つ持ち、ピックアップは主に縦方向を拾う。
// ============================================================================

#include "DelayLine.h"
#include "Filters.h"

#include <array>
#include <cstdint>
#include <vector>

namespace phis {

struct PluckParams {
    float velocity = 0.8f;       // 0..1 (MIDI ベロシティ / 127)
    float pluckPosition = 0.13f; // ブリッジからの距離 / 弦長 (0..0.5)
    float brightness = 0.5f;     // 0..1 ピックの硬さ・アタックの明るさ
};

// 弦の減衰特性
struct DecayParams {
    float sustainT60 = 6.0f;  // 6 弦開放の基音が -60dB になるまでの秒数
    float highFreqRatio = 0.15f; // 4kHz 付近の T60 = sustainT60 × この比
};

class GuitarString {
public:
    // 分散用オールパスの段数。段数が多いほど低い倍音のずれを正確に再現できる。
    // 1 段 ≒ 1 サンプル以上の遅延になるので、最高音 (約 1.5kHz) の周期に収まる数にする。
    static constexpr int kDispersionStages = 16;

    void prepare(double sampleRate, float lowestFrequencyHz);
    void reset();

    // inharmonicity: 非調和性係数 B。n 倍音の周波数 = n·f·√(1+B·n²)
    void pluck(float frequencyHz, float inharmonicity, const PluckParams& params, std::uint32_t seed);
    void release(); // ノートオフ: 左手を浮かせて弦をミュートする

    void setDecay(const DecayParams& decay);

    float process(); // 1 サンプル進めて出力を返す（ブリッジ側から見た弦の波）

    // delay サンプル前の出力（ピックアップ位置の計算用, delay >= 2）
    float tap(float delay) const { return history_.readCubic(delay); }

    bool isActive() const { return active_; }

    // テスト・解析用: 設計された分散オールパスの係数
    float dispersionCoefficient() const { return pol_[0].dispersion[0].a; }

private:
    // 1 つの振動方向ぶんのループ
    struct Polarization {
        DelayLine delay;
        std::size_t intDelay = 1;
        FirstOrderAllpass fractional;
        std::array<FirstOrderAllpass, kDispersionStages> dispersion;
        LossFilter loss;

        float frequency = 110.0f; // この偏波の周波数
        float t60Scale = 1.0f;    // この偏波の減衰時間の倍率

        void resetState();
        float process(float input)
        {
            float x = delay.readInt(intDelay);
            x = fractional.process(x);
            for (auto& ap : dispersion)
                x = ap.process(x);
            x = loss.process(x);
            const float out = x + input;
            delay.write(out);
            return out;
        }
    };

    void buildExcitation(float period, const PluckParams& p);
    void configureLoop(Polarization& pol); // 損失と音程を (再) 計算

    double sampleRate_ = 48000.0;
    std::array<Polarization, 2> pol_; // [0] = 縦, [1] = 横
    float polGain_[2] { 1.0f, 0.0f }; // 励振の振り分け
    float pickupWeight_[2] { 1.0f, 0.3f }; // ピックアップの感度

    DelayLine history_; // 出力の履歴（ピックアップが弦の別の場所を見るため）

    std::vector<float> excitation_;
    std::size_t excitationLength_ = 0;
    std::size_t excitationPos_ = 0;

    float frequency_ = 110.0f;
    float inharmonicity_ = 0.0f;
    float dispersionA_ = 0.0f;
    DecayParams decay_;
    bool released_ = false;
    bool active_ = false;

    float envelope_ = 0.0f;
    float envelopeDecay_ = 0.999f;
    std::uint32_t rng_ = 1;
};

// 分散オールパスの係数を決める（GuitarString の外でも試せるよう公開）。
//   maxDelayAtF0: 基音での分散部の遅延の上限（ループ長に収まるように）
double designDispersion(double f0, double inharmonicity, double sampleRate, int stages, double maxDelayAtF0);

} // namespace phis
