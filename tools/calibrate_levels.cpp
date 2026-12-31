// ============================================================================
// 音量補正の表（src/dsp/LevelTable.h）を作るツール
//
//   phis_calibrate_levels src/dsp/LevelTable.h          全部測り直す
//   phis_calibrate_levels src/dsp/LevelTable.h tele     テレだけ測り直す（ストラトは今の表のまま）
//   phis_calibrate_levels src/dsp/LevelTable.h dead     ブラッシングだけ測り直す（ほかの奏法は今の表のまま）
//   phis_calibrate_levels src/dsp/LevelTable.h normal   通常の奏法だけ測り直す
//
// 全部の弦・フレット・ベロシティを弾いてラウドネス（耳の感じる音量）を測り、
// 「同じベロシティならどの音も同じ音量」になるように足し引きする量 [dB] を表にする。
// 弦・ピックアップ・ピッキングのモデルを変えたら作り直すこと。
// ============================================================================
#include "dsp/Guitar.h"
#include "dsp/LevelTable.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string_view>
#include <thread>
#include <vector>

namespace {
constexpr double kRate = 48000.0;
constexpr int kOpen[6] = { 40, 45, 50, 55, 59, 64 };
constexpr int kNumSelectors = 8;           // ストラト 5 + テレ 3。 ピックアップの位置で倍音の拾い方が変わるので、セレクターごとに測る

// 2 次フィルタ
struct Biquad {
    double b0, b1, b2, a1, a2, z1 = 0.0, z2 = 0.0;
    double process(double x)
    {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

// ラウドネス [dB]。K 特性（放送の音量規格 ITU-R BS.1770、48kHz の係数）をかけた 0.4 秒の平均
double loudness(const std::vector<float>& x)
{
    Biquad shelf { 1.53512485958697, -2.69169618940638, 1.19839281085285, -1.69065929318241, 0.73248077421585 };
    Biquad highpass { 1.0, -2.0, 1.0, -1.99004745483398, 0.99007225036621 };
    double sum = 0.0;
    for (const float v : x) {
        const double y = highpass.process(shelf.process(v));
        sum += y * y;
    }
    return 10.0 * std::log10(sum / static_cast<double>(x.size()) + 1e-20);
}

constexpr int kNumKinds = 5; // 通常、ブラッシング、ナチュラルハーモニクス、ピッキングハーモニクス、スライドの弾き始め（Guitar::evenLevel と同じ順）
constexpr int kKeyswitch[kNumKinds] = { 0, 1, 3, 4, 2 };

double measure(int kind, int string, int column, float velocity, int selector)
{
    auto g = std::make_unique<phis::Guitar>();
    phis::GuitarParams p;
    p.controls.model = selector > 5 ? phis::GuitarModel::tele : phis::GuitarModel::strat;
    p.controls.selector = selector > 5 ? selector - 5 : selector;
    p.evenLevels = false; // 補正前の音量を測る
    g->setParams(p);
    g->prepare(kRate);
    g->noteOn(phis::Guitar::kKeyswitchFirst + kKeyswitch[kind], 1.0f);
    g->noteOn(phis::Guitar::kKeyswitchString6 + string, 1.0f);
    const int note = kOpen[string] + column + (kind == 2 ? 12 : 0);
    std::vector<float> x(static_cast<std::size_t>(0.4 * kRate)), rest(4800);
    const int repeats = kind == 0 ? 2 : 1; // 弾くたびのばらつきをならす（通常以外はほとんどばらつかない）
    double sum = 0.0;
    for (int r = 0; r < repeats; ++r) {
        g->noteOn(note, velocity);
        g->render(x.data(), static_cast<int>(x.size()));
        sum += loudness(x);
        g->noteOff(note);
        g->render(rest.data(), static_cast<int>(rest.size()));
    }
    return sum / repeats;
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2) {
        std::fprintf(stderr, "usage: phis_calibrate_levels <LevelTable.h>\n");
        return 1;
    }
    constexpr int numVelocities = static_cast<int>(phis::kLevelVelocities.size());
    static double level[kNumKinds][kNumSelectors][numVelocities][6][23];
    const std::string_view only = argc > 2 ? argv[2] : "";
    // 測り直す組か。そうでない組は今の表を写す
    auto measured = [&](int kind, int selector) { return (only != "tele" || selector >= 5) && (only != "dead" || kind == 1) && (only != "normal" || kind == 0); };
    // 1 本の弦の 1 つのベロシティを仕事の単位にして、CPU のコア数だけ並行して測る
    std::atomic<int> next { 0 };
    std::vector<std::thread> workers;
    for (unsigned t = 0; t < std::max(1u, std::thread::hardware_concurrency()); ++t)
        workers.emplace_back([&] {
            for (int job = next++; job < kNumKinds * kNumSelectors * numVelocities * 6; job = next++)
                for (int f = 0; f <= phis::Guitar::kNumFrets; ++f) {
                    const int s = job % 6, v = job / 6 % numVelocities, sel = job / 6 / numVelocities % kNumSelectors,
                              kind = job / 6 / numVelocities / kNumSelectors;
                    if (measured(kind, sel))
                        level[kind][sel][v][s][f] = measure(kind, s, f, phis::kLevelVelocities[static_cast<std::size_t>(v)], sel + 1);
                }
        });
    for (auto& w : workers)
        w.join();

    std::FILE* out = std::fopen(argv[1], "w");
    if (out == nullptr)
        return 1;
    std::fprintf(out, "#pragma once\n"
                      "// tools/calibrate_levels.cpp が作る表（手で書き換えない）。\n"
                      "// 同じベロシティならどの音も同じ音量に聞こえるように、弾いた音に足す量 [0.1 dB 単位]。\n"
                      "// [奏法][セレクター（0〜4 = ストラト、5〜7 = テレ）][ベロシティ][弦（0 = 6 弦）][フレット]\n"
                      "#include <array>\n\nnamespace phis {\n\n"
                      "inline constexpr std::array<float, %d> kLevelVelocities {", numVelocities);
    for (int v = 0; v < numVelocities; ++v)
        std::fprintf(out, "%s%.2ff", v ? ", " : " ", static_cast<double>(phis::kLevelVelocities[static_cast<std::size_t>(v)]));
    std::fprintf(out, " };\ninline constexpr short kLevelTable[%d][%d][%d][6][23] {\n", kNumKinds, kNumSelectors, numVelocities);
    for (int kind = 0; kind < kNumKinds; ++kind) {
        std::fprintf(out, "{\n");
        for (int sel = 0; sel < kNumSelectors; ++sel) {
            std::fprintf(out, "{\n");
            for (int v = 0; v < numVelocities; ++v) {
                // 目標はそのセレクターとベロシティでの全部の音の平均 → 強弱のつき方とピックアップどうしの音量差は今までと変わらない
                // ナチュラルハーモニクスだけは「通常の音より 4 dB 小さい」にする。もとの音量差が 20 dB 以上あり、
                // 平均に合わせると、鳴りにくい倍音の弾いた瞬間の音が大きくなりすぎる
                double mean = kind == 2 ? -4.0 : 0.0;
                for (const auto& s : level[kind == 2 ? 0 : kind][sel][v])
                    for (const double l : s)
                        mean += l / (6.0 * 23.0);
                std::printf("kind %d selector %d velocity %.1f: mean %.1f dB\n", kind, sel + 1, static_cast<double>(phis::kLevelVelocities[static_cast<std::size_t>(v)]), mean);
                std::fprintf(out, "    {\n");
                int string = 0;
                for (const auto& s : level[kind][sel][v]) {
                    std::fprintf(out, "        {");
                    for (int f = 0; f < 23; ++f)
                        std::fprintf(out, "%s%d", f ? ", " : " ", !measured(kind, sel) ? phis::kLevelTable[kind][sel][v][string][f] : static_cast<int>(std::lround(10.0 * (mean - s[f]))));
                    std::fprintf(out, " },\n");
                    ++string;
                }
                std::fprintf(out, "    },\n");
            }
            std::fprintf(out, "},\n");
        }
        std::fprintf(out, "},\n");
    }
    std::fprintf(out, "};\n\n} // namespace phis\n");
    std::fclose(out);
    return 0;
}
