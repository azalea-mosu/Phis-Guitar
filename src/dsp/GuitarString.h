#pragma once
// ============================================================================
// GuitarString: 弦 1 本の物理モデル（現段階は拡張 Karplus-Strong）
//
//   励振(ピッキング) ──►(+)──────────────┬──► 出力
//                        ▲               │
//                        │            [遅延線]  ← 長さ = 1 周期
//                        │               │
//                    [損失 g]◄──[平均化LPF]◄┘
//
// 遅延線を一周するたびに「平均化（高域ほど強く減衰）」と「全体の減衰」を
// 受けるので、実際の弦と同じく高い倍音から先に消えていく。
// ============================================================================

#include "DelayLine.h"

#include <cstdint>
#include <vector>

namespace phis {

// ピッキングの指定。struct はメンバーが全部 public なクラスで、
// こういう「値の束」を渡すのに使う。
struct PluckParams {
    float velocity = 0.8f;      // 0..1 (MIDI ベロシティ / 127)
    float pluckPosition = 0.13f; // ブリッジからの距離 / 弦長 (0..0.5)
    float brightness = 0.5f;     // 0..1 ピックの硬さ・アタックの明るさ
};

class GuitarString {
public:
    void prepare(double sampleRate, float lowestFrequencyHz);
    void reset();

    void pluck(float frequencyHz, const PluckParams& params, std::uint32_t seed);
    void release(); // ノートオフ: 左手を浮かせて弦をミュートする

    void setSustainT60(float seconds); // 弦を押さえたまま 60dB 減衰するまでの時間

    float process(); // 1 サンプル進めて出力を返す

    bool isActive() const { return active_; }

private:
    void updateLoopGain();

    double sampleRate_ = 48000.0;
    DelayLine delay_;

    // 励振信号は pluck() 時に作っておき、process() で 1 サンプルずつ流し込む
    std::vector<float> excitation_;
    std::size_t excitationLength_ = 0;
    std::size_t excitationPos_ = 0;

    float frequency_ = 110.0f;
    float loopDelay_ = 100.0f; // 遅延線で読む遅れ（サンプル, 小数可）
    float loopGain_ = 0.99f;   // 1 周あたりの減衰
    float prevDelayed_ = 0.0f; // 平均化フィルタ用の 1 サンプル前の値

    float sustainT60_ = 6.0f;
    float releaseT60_ = 0.08f;
    bool released_ = false;
    bool active_ = false;

    // 発音が十分小さくなったら計算を止めるための簡易エンベロープ
    float envelope_ = 0.0f;
    float envelopeDecay_ = 0.999f;

    std::uint32_t rng_ = 1;
};

} // namespace phis
