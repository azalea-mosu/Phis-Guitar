// ============================================================================
// ピックアップと回路のテスト
//
//   1. 回路シミュレータ（LinearCircuit + GuitarCircuit）の周波数特性が、
//      複素インピーダンスで手計算した理論値と一致するか
//   2. トーンを絞ると高域が減るか、ケーブル容量で共振周波数が下がるか
//   3. ピックアップ位置による音色: 低い倍音 (1〜3) の比率が ネック > ミドル > ブリッジ
//   4. ピックアップを近づけるほど歪み成分（線形の出力からのずれ）が増えるか
// ============================================================================

#include "dsp/Guitar.h"
#include "dsp/GuitarCircuit.h"

#include <cmath>
#include <complex>
#include <cstdio>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;
using cd = std::complex<double>;

// ネックピックアップ単独 (セレクター 5) の理論的な伝達関数 = 出力電圧 / 起電力
//   H = 1 / { (1 + R1·Y_B)(1 + Z_p·Y_A) + Z_p·Y_B }
// 導出は docs/learning/03-pickup-and-circuit.md を参照
// 計測器につないだときのピックアップ単体の応答 [dB]（負荷: 470pF と 200kΩ。測定報告と同じ条件）
double loadedCoilDb(const phis::PickupSpec& coil, double f)
{
    const cd s(0.0, 2.0 * kPi * f);
    const cd zL = s * coil.inductance;
    const cd Zp = coil.resistance + zL * coil.eddyResistance / (zL + coil.eddyResistance);
    const cd Y = s * (coil.capacitance + 470e-12) + 1.0 / 200e3;
    const cd cover = coil.coverHz > 0.0 ? 1.0 / cd(1.0, f / coil.coverHz) : cd(1.0);
    return 20.0 * std::log10(std::abs(cover / (1.0 + Zp * Y)));
}

cd analyticNeck(double f, double volume, double tone, double cablePf)
{
    using E = phis::CircuitSpec;
    const auto& coil = phis::kStratSpec.pickups[2];
    const cd s(0.0, 2.0 * kPi * f);
    const double a = E::audioTaper(volume);
    const double R1 = std::max(E::kVolumePot * (1.0 - a), E::kMinResistance);
    const double R2 = std::max(E::kVolumePot * a, E::kMinResistance);
    const double Rt = std::max(E::kTonePot * E::audioTaper(tone), E::kMinResistance);

    const cd zL = s * coil.inductance;
    const cd Zp = coil.resistance + zL * coil.eddyResistance / (zL + coil.eddyResistance);
    const cd YA = s * coil.capacitance + 1.0 / (Rt + 1.0 / (s * phis::kStratSpec.toneCap));
    const cd YB = 1.0 / R2 + s * (cablePf * 1e-12) + 1.0 / E::kLoadResistance;
    return 1.0 / ((1.0 + R1 * YB) * (1.0 + Zp * YA) + Zp * YB);
}

// シミュレータに正弦波の起電力を入れ、定常状態の振幅比を測る
double simulatedNeckDb(double fs, double f, double volume, double tone, double cablePf)
{
    phis::GuitarCircuit c;
    phis::CircuitControls ctl;
    ctl.selector = 5;
    ctl.volume = static_cast<float>(volume);
    ctl.tone1 = static_cast<float>(tone);
    ctl.cablePf = static_cast<float>(cablePf);
    c.setControls(ctl);
    c.prepare(fs);

    const int settle = static_cast<int>(0.2 * fs);
    const int measure = static_cast<int>(0.2 * fs);
    cd acc = 0.0;
    for (int n = 0; n < settle + measure; ++n) {
        const double phase = 2.0 * kPi * f * n / fs;
        const float emf[3] { 0.0f, 0.0f, static_cast<float>(std::sin(phase)) };
        const double y = c.process(emf);
        if (n >= settle)
            acc += y * std::exp(cd(0.0, -phase)); // 入力と同じ周波数の成分を取り出す
    }
    const double amplitude = 2.0 * std::abs(acc) / measure;
    return 20.0 * std::log10(amplitude);
}

double db(cd h) { return 20.0 * std::log10(std::abs(h)); }

double resonanceHz(double volume, double tone, double cablePf, double* peakDb)
{
    double bestF = 0.0, best = -1e9;
    for (double f = 500.0; f < 15000.0; f *= 1.002) {
        const double d = db(analyticNeck(f, volume, tone, cablePf));
        if (d > best) {
            best = d;
            bestF = f;
        }
    }
    if (peakDb)
        *peakDb = best - db(analyticNeck(200.0, volume, tone, cablePf));
    return bestF;
}

std::vector<float> renderChord(int selector, float heightMm, int note = -1, double seconds = 2.0)
{
    const double fs = 48000.0;
    phis::Guitar g;
    phis::GuitarParams p;
    p.controls.selector = selector;
    p.pickupHeightMm = heightMm;
    p.stiffness = 0.0f; // 倍音をちょうど整数倍にして測りやすくする
    p.pitchGlide = 0.0f; // 張力のうねりで倍音の周波数が動かないようにする
    p.fretBuzz = 0.0f;   // フレットへの当たりで波形がくずれると、倍音をきれいに測れない
    g.setParams(p);
    g.prepare(fs);
    if (note >= 0)
        g.noteOn(note, 1.0f);
    else
        for (int n : { 40, 47, 52, 56, 59, 64 })
            g.noteOn(n, 0.8f);
    std::vector<float> x(static_cast<std::size_t>(seconds * fs));
    g.render(x.data(), static_cast<int>(x.size()));
    return x;
}

double harmonicDb(const std::vector<float>& x, double fs, double f, std::size_t start, std::size_t len)
{
    cd acc = 0.0;
    for (std::size_t n = 0; n < len; ++n) {
        const double w = 0.5 - 0.5 * std::cos(2.0 * kPi * n / (len - 1));
        acc += static_cast<double>(x[start + n]) * w * std::exp(cd(0.0, -2.0 * kPi * f * n / fs));
    }
    return 20.0 * std::log10(std::abs(acc) + 1e-12);
}

} // namespace

int main()
{
    int failures = 0;
    auto check = [&](bool ok, const char* what) {
        if (!ok) {
            std::printf("  FAIL: %s\n", what);
            ++failures;
        }
    };

    // ---- 1. 回路シミュレータ vs 理論値 ----------------------------------
    std::printf("circuit response (neck, vol 10, tone 10, cable 400pF): simulated - analytic [dB]\n");
    for (double fs : { 48000.0, 96000.0 }) {
        std::printf("  fs=%6.0f:", fs);
        for (double f : { 100.0, 1000.0, 3000.0, 4000.0, 6000.0, 10000.0 }) {
            const double err = simulatedNeckDb(fs, f, 1.0, 1.0, 400.0) - db(analyticNeck(f, 1.0, 1.0, 400.0));
            std::printf("  %5.0fHz %+5.2f", f, err);
            // 48kHz の 10kHz 付近は双一次変換の周波数圧縮で数 dB 低くなる（既知の制限）
            const double tol = f <= 4000.0 ? 0.3 : (fs >= 96000.0 ? 1.0 : 3.0);
            check(std::abs(err) < tol, "circuit response mismatch");
        }
        std::printf("\n");
    }
    // ボリュームとトーンを絞った状態でも一致するか
    for (double f : { 300.0, 2000.0, 5000.0 }) {
        const double err = simulatedNeckDb(96000.0, f, 0.6, 0.3, 700.0) - db(analyticNeck(f, 0.6, 0.3, 700.0));
        check(std::abs(err) < 0.3, "circuit response mismatch (vol 6, tone 3)");
    }

    // ---- 2. 共振の位置と高さ（表示用 + 傾向のテスト） ---------------------
    std::printf("\nresonance (analytic, neck pickup):\n");
    double peak;
    struct Setting { const char* name; double vol, tone, cable; };
    double prevF = 1e9;
    for (const Setting s : { Setting { "cable  100pF", 1.0, 1.0, 100.0 }, Setting { "cable  400pF", 1.0, 1.0, 400.0 },
                             Setting { "cable 1000pF", 1.0, 1.0, 1000.0 } }) {
        const double f = resonanceHz(s.vol, s.tone, s.cable, &peak);
        (void)s.vol;
        std::printf("  %s: %5.0f Hz, %+4.1f dB\n", s.name, f, peak);
        check(f < prevF, "more cable capacitance should lower the resonance");
        prevF = f;
    }
    for (double tone : { 1.0, 0.7, 0.5, 0.0 }) {
        const double f = resonanceHz(1.0, tone, 400.0, &peak);
        std::printf("  tone %4.1f  : %5.0f Hz, %+4.1f dB   (5kHz: %+5.1f dB)\n", tone * 10, f, peak,
                    db(analyticNeck(5000.0, 1.0, tone, 400.0)) - db(analyticNeck(200.0, 1.0, tone, 400.0)));
    }
    check(db(analyticNeck(5000.0, 1.0, 0.0, 400.0)) < db(analyticNeck(5000.0, 1.0, 1.0, 400.0)) - 10.0,
          "tone at 0 should cut 5kHz by more than 10 dB");

    // ---- 2b. テレキャスターのピックアップが、公開されている測定の報告と合うか ----
    std::printf("\nTelecaster pickups, loaded with 470pF / 200k:\n");
    {
        double bridgeHz = 0.0, bridgeTop = -1e9, neckTop = -1e9, neckCutoff = 0.0;
        const auto& bridge = phis::kTeleSpec.pickups[0];
        const auto& neck = phis::kTeleSpec.pickups[2];
        for (double f = 100.0; f < 15000.0; f *= 1.002) {
            const double b = loadedCoilDb(bridge, f) - loadedCoilDb(bridge, 100.0);
            const double n = loadedCoilDb(neck, f) - loadedCoilDb(neck, 100.0);
            if (b > bridgeTop) {
                bridgeTop = b;
                bridgeHz = f;
            }
            neckTop = std::max(neckTop, n);
            if (n > -3.0)
                neckCutoff = f;
        }
        std::printf("  bridge: peak %.0f Hz %+.1f dB   neck: peak %+.1f dB, -3 dB at %.0f Hz\n", bridgeHz, bridgeTop, neckTop, neckCutoff);
        check(bridgeHz > 2600.0 && bridgeHz < 3100.0 && bridgeTop > 1.0, "Tele bridge should peak near 2.8 kHz");
        check(neckTop < 0.3 && neckCutoff > 2900.0 && neckCutoff < 3500.0, "covered Tele neck should have no peak and roll off near 3.2 kHz");
    }

    // ---- 3. ピックアップ位置と音色 -----------------------------------------
    // 位置による櫛形フィルタは、高域では平均するとどの位置もほぼ同じエネルギーになる。
    // 差が出るのは低い倍音で、ネックほど 1〜3 倍音が強い（太く暖かい音）。
    std::printf("\nlow harmonics (1-3) vs upper harmonics (4-16) energy [dB], by selector:\n");
    for (int note : { 40, 45 }) {
        const double f0 = 440.0 * std::pow(2.0, (note - 69) / 12.0);
        double ratio[6];
        std::printf("  note %d:", note);
        for (int sel = 1; sel <= 5; ++sel) {
            const auto x = renderChord(sel, 2.5f, note, 1.0);
            double low = 0.0, high = 0.0;
            for (int n = 1; n <= 16; ++n) {
                const double e = std::pow(10.0, harmonicDb(x, 48000.0, n * f0, 2400, 24000) / 10.0);
                (n <= 3 ? low : high) += e;
            }
            ratio[sel] = 10.0 * std::log10(low / high);
            std::printf("  %d:%+5.1f", sel, ratio[sel]);
        }
        std::printf("\n");
        check(ratio[5] > ratio[3] && ratio[3] > ratio[1], "low-harmonic ratio should be neck > middle > bridge");
    }

    // ---- 4. 非線形（ピックアップの高さと歪み） -----------------------------
    // 十分遠い (50mm) ときはほぼ線形。それを最小二乗で音量合わせした信号との差を「歪み」とみなす。
    std::printf("\ndistortion vs pickup height (open low E, velocity 1, neck pickup):\n");
    const auto linear = renderChord(5, 50.0f, 40, 1.0);
    double prev = -1e9;
    for (float h : { 4.5f, 3.0f, 2.0f, 1.5f }) {
        const auto x = renderChord(5, h, 40, 1.0);
        double xy = 0.0, yy = 0.0;
        for (std::size_t n = 0; n < x.size(); ++n) {
            xy += static_cast<double>(x[n]) * linear[n];
            yy += static_cast<double>(linear[n]) * linear[n];
        }
        const double a = xy / yy;
        double res = 0.0, sig = 0.0;
        for (std::size_t n = 0; n < x.size(); ++n) {
            const double r = x[n] - a * linear[n];
            res += r * r;
            sig += a * a * linear[n] * linear[n];
        }
        const double distortion = 10.0 * std::log10(res / sig);
        std::printf("  height %.1f mm: distortion %+6.1f dB\n", h, distortion);
        check(distortion > prev, "closer pickup should give more distortion");
        prev = distortion;
    }

    std::printf("\n%s (%d failures)\n", failures == 0 ? "ALL PASSED" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
