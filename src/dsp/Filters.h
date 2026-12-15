#pragma once
// ============================================================================
// 弦ループの中で使う小さなフィルタ群と、その「設計」関数。
//
// 弦モデルでは各フィルタの
//   - 振幅特性 |H(ω)| … 1 周あたりどれだけ減衰するか（音の減衰時間）
//   - 位相遅延 τ(ω)   … 1 周に何サンプルかかるか（音程・倍音の位置）
// の両方が音に効く。なので各フィルタに位相遅延を計算する関数を持たせ、
// ループ全体の遅延を正確に合計できるようにしている。
//
// ω (オメガ) は角周波数 = 2π f / fs [rad/サンプル]。0 〜 π (ナイキスト) の範囲。
// ============================================================================

#include <cmath>

namespace phis {

// ----------------------------------------------------------------------------
// 1 次オールパスフィルタ  H(z) = (a + z^-1) / (1 + a z^-1)
//
// 「全部の周波数を同じ大きさで通す（|H| = 1）が、遅れ方が周波数で違う」フィルタ。
// 減衰させずに遅延だけを操作できるので、
//   (1) 小数サンプル遅延（Thiran 補間）
//   (2) 分散（高い周波数ほど速く伝わる）
// の 2 つの用途に使う。
// ----------------------------------------------------------------------------
struct FirstOrderAllpass {
    float a = 0.0f;
    float x1 = 0.0f; // 1 サンプル前の入力
    float y1 = 0.0f; // 1 サンプル前の出力

    // 差分方程式: y[n] = a·x[n] + x[n-1] - a·y[n-1]
    float process(float x)
    {
        const float y = a * x + x1 - a * y1;
        x1 = x;
        y1 = y;
        return y;
    }

    void reset() { x1 = y1 = 0.0f; }

    // 位相遅延 [サンプル]。ω→0 で (1-a)/(1+a)、ω=π で 1。
    // a < 0 なら低い周波数ほど遅い → 「高い倍音ほど速く伝わる」硬い弦と同じ向き。
    static double phaseDelay(double a, double w)
    {
        return (w - 2.0 * std::atan2(a * std::sin(w), 1.0 + a * std::cos(w))) / w;
    }

    // Thiran 補間: 低域での遅延がちょうど d サンプルになる係数。
    // d は 0.5〜1.5 の範囲で使うと安定かつ誤差が小さい。
    static double thiranCoefficient(double d) { return (1.0 - d) / (1.0 + d); }
};

// ----------------------------------------------------------------------------
// 損失フィルタ（1 次ローパス） H(z) = b / (1 + a z^-1),  -1 < a <= 0
//
// 1 周ごとに掛かる減衰。a で「高域ほどよけいに減る度合い」、b で全体量を決める。
// ----------------------------------------------------------------------------
struct LossFilter {
    float b = 1.0f;
    float a = 0.0f;
    float y1 = 0.0f;

    float process(float x)
    {
        const float y = b * x - a * y1;
        y1 = y;
        return y;
    }

    void reset() { y1 = 0.0f; }

    static double phaseDelay(double a, double w)
    {
        return -std::atan2(a * std::sin(w), 1.0 + a * std::cos(w)) / w;
    }

    static double magnitude(double b, double a, double w)
    {
        return b / std::sqrt(1.0 + 2.0 * a * std::cos(w) + a * a);
    }

    struct Coefficients {
        double b;
        double a;
    };

    // 「角周波数 w0 で 1 周あたり g0 倍、w1 で g1 倍」になる係数を求める。
    //
    // |H(w)|² = b² / (1 + 2a·cos w + a²) なので、比 r = g1/g0 について
    //   (1 + 2a·c0 + a²) = r² (1 + 2a·c1 + a²)     (c0 = cos w0, c1 = cos w1)
    // → (1-r²)a² + 2(c0 - r²c1)a + (1-r²) = 0  という a の 2 次方程式になる。
    // 2 つの解の積は 1 なので、片方は (-1, 0) に入る。それを採用する。
    static Coefficients design(double w0, double g0, double w1, double g1)
    {
        double a = 0.0;
        const double r = g1 / g0;
        if (r < 1.0 && w1 > w0) {
            const double r2 = r * r;
            const double A = 1.0 - r2;
            const double B = 2.0 * (std::cos(w0) - r2 * std::cos(w1));
            const double disc = B * B - 4.0 * A * A;
            if (disc >= 0.0)
                a = (-B + std::sqrt(disc)) / (2.0 * A);
            a = std::fmax(a, -0.999);
        }
        double b = g0 * std::sqrt(1.0 + 2.0 * a * std::cos(w0) + a * a);

        // 安定性の保険: どの周波数でも 1 周の利得が 1 未満であること。
        // a <= 0 のとき |H| は直流 (w=0) で最大で、その値は b / (1 + a)。
        const double dcGain = b / (1.0 + a);
        if (dcGain > 0.99999)
            b *= 0.99999 / dcGain;
        return { b, a };
    }
};

} // namespace phis
