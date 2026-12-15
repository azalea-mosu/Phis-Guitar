#pragma once
// ============================================================================
// MagneticPickup: 弦 1 本 × ピックアップ 1 つぶんの「磁気 → 起電力」変換
//
// ファラデーの法則: 起電力 = -N dΦ/dt。磁束 Φ は弦とポールピースの距離 d で決まるので
//
//     EMF ∝ dΦ/dt = Φ'(d) · (dd/dt) = Φ'(d) · (弦の速度)
//
// つまり「速度 × 距離で決まる感度」。弦がポールに近づくほど感度が上がるので、
// 近づく側と遠ざかる側で出力が非対称になり、偶数次の倍音（歪みの元）が生まれる。
// ピックアップを弦に近づけすぎると濁る（いわゆる "Stratitis"）のはこのため。
//
// 感度の距離依存はここでは  S(d) = ((d₀ + c) / (d + c))²  という簡単な形を使う。
//   - d が小さいほど単調に大きくなる（近いほど敏感）
//   - c はポールピースや磁場の広がりの大きさ（距離が c より十分小さいと頭打ち）
// 最初は点磁極の式 d/(d²+w²)^(5/2) を使ったが、d ≈ w/2 で最大になる山形のため
// 「近づけると逆に歪みが減る」という不自然な結果になった（docs/learning/03 参照）。
// ============================================================================

#include <algorithm>
#include <cmath>

namespace phis {

struct MagneticParams {
    float heightMm = 2.5f;      // 弦が静止しているときのポールピースまでの距離
    float fieldSizeMm = 2.0f;   // 磁場の広がり c（ポールピースの大きさ程度）
    float mmPerUnit = 0.01f;    // 内部の変位の単位 → mm の換算（サンプルレートで補正済み）
};

class MagneticPickup {
public:
    void prepare(double sampleRate)
    {
        // 変位は速度の積分。積分は直流（ゆっくりしたずれ）が溜まり続けるので、
        // 5Hz 以下を少しずつ逃がす「漏れのある積分器」にする。
        leak_ = static_cast<float>(std::exp(-2.0 * 3.14159265358979 * 5.0 / sampleRate));
        displacement_ = 0.0f;
    }

    void reset() { displacement_ = 0.0f; }
    void scale(float k) { displacement_ *= k; } // 弾き直しで前の振動が弱まったとき

    // velocity: ピックアップ位置での弦の速度（任意単位）。戻り値: 相対的な起電力
    float process(float velocity, const MagneticParams& p)
    {
        displacement_ = leak_ * displacement_ + velocity;
        const float y = displacement_ * p.mmPerUnit;            // ポールに近づく向きが正 [mm]
        const float d = std::max(p.heightMm - y, 0.3f); // ポールまでの距離（ぶつからない）
        return velocity * sensitivity(d, p.fieldSizeMm);
    }

    // 基準距離 2.5mm での感度を 1 とした相対感度
    static float sensitivity(float d, float c)
    {
        constexpr float ref = 2.5f;
        const float r = (ref + c) / (d + c);
        return r * r; // pow(r, 2) より速い
    }

    float displacementUnits() const { return displacement_; }

private:
    float leak_ = 0.9995f;
    float displacement_ = 0.0f;
};

} // namespace phis
