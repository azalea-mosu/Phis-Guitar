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

#include <algorithm> // std::max, std::swap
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
    // 1 次の IIR（極 1 つ + 零点 1 つ）:  H(z) = (b0 + b1·z⁻¹) / (1 + a·z⁻¹)
    // 零点を足したことで「低域・中域・高域」の 3 点の減衰を同時に合わせられる。
    float b0 = 1.0f;
    float b1 = 0.0f;
    float a = 0.0f;
    float x1 = 0.0f;
    float y1 = 0.0f;

    float process(float x)
    {
        const float y = b0 * x + b1 * x1 - a * y1;
        x1 = x;
        y1 = y;
        return y;
    }

    void reset() { x1 = y1 = 0.0f; }

    struct Coefficients {
        double b0;
        double b1;
        double a;
    };

    // 位相遅れ [サンプル]（ループの長さからこの分を差し引いて音程を合わせる）
    static double phaseDelay(const Coefficients& c, double w)
    {
        const double sn = std::sin(w), cs = std::cos(w);
        const double num = std::atan2(-c.b1 * sn, c.b0 + c.b1 * cs);
        const double den = std::atan2(-c.a * sn, 1.0 + c.a * cs);
        return -(num - den) / w;
    }

    static double magnitude(const Coefficients& c, double w)
    {
        const double cs = std::cos(w);
        return std::sqrt((c.b0 * c.b0 + c.b1 * c.b1 + 2.0 * c.b0 * c.b1 * cs) / (1.0 + c.a * c.a + 2.0 * c.a * cs));
    }

    // 3 つの角周波数 w[i] で、1 周あたりの倍率がちょうど g[i] になる係数を求める。
    //
    // x = cos w とおくと  |H|² = (b0² + b1² + 2·b0·b1·x) / (1 + a² + 2a·x)
    // は「x の 1 次式 ÷ x の 1 次式」の形 = (P + Q·x) / (1 + S·x) と書ける。
    // 3 点で |H|² = M とおくと  P + Q·x − S·x·M = M  という P, Q, S の連立 1 次方程式になる。
    // 解いたあと、分母・分子をそれぞれ「(1 + c·z⁻¹) の絶対値の二乗」の形に戻して係数を得る。
    static Coefficients design(const double (&w)[3], const double (&g)[3])
    {
        double A[3][4];
        for (int i = 0; i < 3; ++i) {
            const double x = std::cos(w[i]), M = g[i] * g[i];
            A[i][0] = 1.0; A[i][1] = x; A[i][2] = -x * M; A[i][3] = M;
        }
        // ガウスの消去法（3×3 なので素直に）
        for (int c = 0; c < 3; ++c) {
            int piv = c;
            for (int r = c + 1; r < 3; ++r)
                if (std::fabs(A[r][c]) > std::fabs(A[piv][c])) piv = r;
            for (int k = 0; k < 4; ++k) std::swap(A[c][k], A[piv][k]);
            if (std::fabs(A[c][c]) < 1e-300) return design2(w[0], g[0], w[2], g[2]);
            for (int r = 0; r < 3; ++r) {
                if (r == c) continue;
                const double f = A[r][c] / A[c][c];
                for (int k = c; k < 4; ++k) A[r][k] -= f * A[c][k];
            }
        }
        const double P = A[0][3] / A[0][0], Q = A[1][3] / A[1][1], S = A[2][3] / A[2][2];
        // 実現できない形（分母・分子が負になる）なら、2 点だけ合わせる従来の設計に戻る
        if (!(std::fabs(S) < 0.9999) || !(P > std::fabs(Q)))
            return design2(w[0], g[0], w[2], g[2]);
        // 2c / (1 + c²) = k  →  c = k / (1 + √(1 − k²))   （|c| < 1 の方 = 安定・最小位相）
        auto root = [](double k) { return k / (1.0 + std::sqrt(std::max(0.0, 1.0 - k * k))); };
        const double a = root(S);
        const double bz = root(Q / P);
        const double gain = std::sqrt(P * (1.0 + a * a) / (1.0 + bz * bz));
        return limit({ gain, gain * bz, a });
    }

    // 2 点だけ合わせる（零点なし）。w0 で g0 倍、w1 で g1 倍。
    static Coefficients design2(double w0, double g0, double w1, double g1)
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
        const double b = g0 * std::sqrt(1.0 + 2.0 * a * std::cos(w0) + a * a);
        return limit({ b, 0.0, a });
    }

    // 安定性の保険: どの周波数でも 1 周の利得が 1 未満であること。
    // |H|² は cos w の単調な関数なので、両端（直流とナイキスト）だけ調べればよい。
    static Coefficients limit(Coefficients c)
    {
        const double peak = std::max(magnitude(c, 0.0), magnitude(c, 3.14159265358979));
        if (peak > 0.99999) {
            c.b0 *= 0.99999 / peak;
            c.b1 *= 0.99999 / peak;
        }
        return c;
    }
};

} // namespace phis
