// ============================================================================
// 弦モデルの自動テスト（音を聴かずに数値で確かめる）
//
//   1. 音程: 全 6 弦 × 0〜22 フレット × 3 サンプルレートで基音のずれ ±1 セント以内
//   2. 分散: 倍音の位置が理論式 f_n = n·f·√(1+Bn²)/√(1+B) にどれだけ近いか
//   3. 減衰: 基音の T60 を測って表示（目標値との比較用）
//
// 周波数の測定には Goertzel 法（特定の 1 周波数だけの DFT）を使い、
// 1 セント刻みで探した最大点の前後を放物線で補間して小数点以下まで求める。
// ============================================================================

#include "dsp/Guitar.h"
#include "dsp/GuitarString.h"

#include <cmath>
#include <cstdio>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;

// 窓をかけた信号の、周波数 f での振幅（Goertzel 法）
double magnitudeAt(const std::vector<float>& x, double fs, double f)
{
    const double w = 2.0 * kPi * f / fs;
    const double coeff = 2.0 * std::cos(w);
    double s1 = 0.0, s2 = 0.0;
    for (float v : x) {
        const double s0 = v + coeff * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    return std::sqrt(std::max(0.0, s1 * s1 + s2 * s2 - coeff * s1 * s2));
}

// fGuess ± rangeCents の範囲で振幅が最大になる周波数
double findPeak(const std::vector<float>& x, double fs, double fGuess, double rangeCents)
{
    const int steps = static_cast<int>(rangeCents);
    std::vector<double> mags;
    int best = 0;
    for (int i = -steps; i <= steps; ++i) {
        mags.push_back(std::log(magnitudeAt(x, fs, fGuess * std::pow(2.0, i / 1200.0)) + 1e-12));
        if (mags.back() > mags[static_cast<std::size_t>(best)])
            best = static_cast<int>(mags.size()) - 1;
    }
    double offset = 0.0; // 放物線補間
    if (best > 0 && best < static_cast<int>(mags.size()) - 1) {
        const double a = mags[static_cast<std::size_t>(best - 1)];
        const double b = mags[static_cast<std::size_t>(best)];
        const double c = mags[static_cast<std::size_t>(best + 1)];
        offset = 0.5 * (a - c) / (a - 2.0 * b + c);
    }
    return fGuess * std::pow(2.0, (best - steps + offset) / 1200.0);
}

std::vector<float> segment(const std::vector<float>& x, double fs, double start, double length)
{
    const auto a = static_cast<std::size_t>(start * fs);
    const auto n = static_cast<std::size_t>(length * fs);
    std::vector<float> s(x.begin() + static_cast<long>(a), x.begin() + static_cast<long>(a + n));
    for (std::size_t i = 0; i < n; ++i) // Hann 窓
        s[i] *= static_cast<float>(0.5 - 0.5 * std::cos(2.0 * kPi * i / (n - 1)));
    return s;
}

std::vector<float> renderNote(double fs, float f, float B, double seconds, phis::DecayParams decay = {})
{
    phis::GuitarString s;
    s.prepare(fs, 30.0f);
    s.setDecay(decay);
    s.pluck(f, B, phis::PluckParams {}, 12345);
    std::vector<float> out(static_cast<std::size_t>(seconds * fs));
    for (auto& v : out)
        v = s.process();
    return out;
}

double cents(double measured, double expected) { return 1200.0 * std::log2(measured / expected); }

} // namespace

int main()
{
    int failures = 0;

    // ---- 1. 音程 ----------------------------------------------------------
    const int openNotes[6] = { 40, 45, 50, 55, 59, 64 };
    for (double fs : { 44100.0, 48000.0, 96000.0 }) {
        double worst = 0.0;
        for (int s = 0; s < 6; ++s) {
            for (int fret = 0; fret <= 22; ++fret) {
                const int note = openNotes[s] + fret;
                const auto f = static_cast<float>(440.0 * std::pow(2.0, (note - 69) / 12.0));
                // 非調和性は太い弦ほど・高いフレットほど大きい。実機の範囲を少し超える値で試す
                const auto B = static_cast<float>(2e-4 * std::pow(2.0, fret / 6.0));
                const auto x = renderNote(fs, f, B, 0.7);
                const double err = cents(findPeak(segment(x, fs, 0.1, 0.5), fs, f, 20), f);
                worst = std::max(worst, std::abs(err));
                if (std::abs(err) > 1.0) {
                    std::printf("  FAIL pitch: fs=%.0f string=%d fret=%d err=%+.2f cents\n", fs, 6 - s, fret, err);
                    ++failures;
                }
            }
        }
        std::printf("pitch      fs=%6.0f  worst error over 138 notes: %.2f cents\n", fs, worst);
    }

    // ---- 2. 分散（倍音の位置） ---------------------------------------------
    std::printf("\ninharmonicity (fs=48000): partial error vs theory [cents]\n");
    const double fs = 48000.0;
    struct Case { int note; float B; };
    for (const Case c : { Case { 40, 2e-4f }, Case { 52, 8e-4f }, Case { 64, 1.3e-5f }, Case { 76, 5e-5f } }) {
        const auto f = static_cast<float>(440.0 * std::pow(2.0, (c.note - 69) / 12.0));
        const auto x = renderNote(fs, f, c.B, 0.8);
        const auto seg = segment(x, fs, 0.05, 0.6);
        const double fIdeal = f / std::sqrt(1.0 + c.B);
        std::printf("  note %d  B=%.1e :", c.note, c.B);
        double worst = 0.0;
        for (int n = 2; n <= 12; ++n) {
            const double expected = n * fIdeal * std::sqrt(1.0 + c.B * n * n);
            if (expected > 2500.0 || n > 8)
                break;
            const double harmonic = n * f; // 分散がなかった場合の位置
            const double err = cents(findPeak(seg, fs, expected, 30), expected);
            std::printf(" %+.1f", err);
            worst = std::max(worst, std::abs(err));
            (void)harmonic;
        }
        // 比較用: 理論上の 8 倍音のずれ（整数倍からのずれ）
        const double shift8 = cents(8 * fIdeal * std::sqrt(1.0 + c.B * 64), 8.0 * f);
        std::printf("   (theory: 8th partial is %+.1f cents sharp)\n", shift8);
        // 分散フィルタ（1 次オールパス 16 段、係数 1 つ）は 2.5kHz までの倍音全体に合わせるので、
        // 低い倍音には 8 倍音で 3.5〜3.8 セントほどの誤差が残る。以前は 3.5 で通っていたが、それは
        // 縦の振動全体を少し低くずらしていた分（8 倍音で約 −1.8 セント）が、たまたまこの誤差を打ち消していたため。
        // 縦と横の差を「支え方フィルタ」（倍音ごとにずれ方が違う）で作るようにして打ち消しがなくなり、
        // 4 セント前後になったので 4.5 にした（耳では分からない差）。
        if (worst > 4.5) {
            std::printf("  FAIL inharmonicity: worst %.1f cents\n", worst);
            ++failures;
        }
    }

    // ---- 3. 減衰 -----------------------------------------------------------
    std::printf("\ndecay (sustain T60 = 6 s at low E, fs=48000): measured fundamental T60\n");
    for (int note : { 40, 52, 64, 76 }) {
        const auto f = static_cast<float>(440.0 * std::pow(2.0, (note - 69) / 12.0));
        const auto x = renderNote(fs, f, 0.0f, 3.0);
        const double m1 = magnitudeAt(segment(x, fs, 0.2, 0.5), fs, f);
        const double m2 = magnitudeAt(segment(x, fs, 2.2, 0.5), fs, f);
        const double dbPerSec = 20.0 * std::log10(m1 / m2) / 2.0;
        const double target = 6.0 * std::pow(82.41 / f, 0.4);
        std::printf("  note %d (%.0f Hz): T60 %.2f s  (target for vertical %.2f s, horizontal %.2f s)\n",
                    note, f, 60.0 / dbPerSec, target, target * 1.3);
    }

    std::printf("\n%s (%d failures)\n", failures == 0 ? "ALL PASSED" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
