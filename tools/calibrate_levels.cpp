// ============================================================================
// 音量補正の表（src/dsp/LevelTable.h）を作るツール
//
//   phis_calibrate_levels src/dsp/LevelTable.h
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
#include <thread>
#include <vector>

namespace {
constexpr double kRate = 48000.0;
constexpr int kOpen[6] = { 40, 45, 50, 55, 59, 64 };
constexpr int kNumSelectors = 5;           // ピックアップの位置で倍音の拾い方が変わるので、セレクターごとに測る
constexpr int kRepeats = 2;                // 弾くたびのばらつきをならす回数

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

double measure(int string, int fret, float velocity, int selector)
{
    auto g = std::make_unique<phis::Guitar>();
    phis::GuitarParams p;
    p.controls.selector = selector;
    p.evenLevels = false; // 補正前の音量を測る
    g->setParams(p);
    g->prepare(kRate);
    g->noteOn(phis::Guitar::kKeyswitchString6 + string, 1.0f);
    std::vector<float> x(static_cast<std::size_t>(0.4 * kRate)), rest(4800);
    double sum = 0.0;
    for (int r = 0; r < kRepeats; ++r) {
        g->noteOn(kOpen[string] + fret, velocity);
        g->render(x.data(), static_cast<int>(x.size()));
        sum += loudness(x);
        g->noteOff(kOpen[string] + fret);
        g->render(rest.data(), static_cast<int>(rest.size()));
    }
    return sum / kRepeats;
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2) {
        std::fprintf(stderr, "usage: phis_calibrate_levels <LevelTable.h>\n");
        return 1;
    }
    constexpr int numVelocities = static_cast<int>(phis::kLevelVelocities.size());
    static double level[kNumSelectors][numVelocities][6][23];
    // 1 本の弦の 1 つのベロシティを仕事の単位にして、CPU のコア数だけ並行して測る
    std::atomic<int> next { 0 };
    std::vector<std::thread> workers;
    for (unsigned t = 0; t < std::max(1u, std::thread::hardware_concurrency()); ++t)
        workers.emplace_back([&] {
            for (int job = next++; job < kNumSelectors * numVelocities * 6; job = next++)
                for (int f = 0; f <= phis::Guitar::kNumFrets; ++f) {
                    const int s = job % 6, v = job / 6 % numVelocities, sel = job / 6 / numVelocities;
                    level[sel][v][s][f] = measure(s, f, phis::kLevelVelocities[static_cast<std::size_t>(v)], sel + 1);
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
                      "// [セレクター][ベロシティ][弦（0 = 6 弦）][フレット]\n"
                      "#include <array>\n\nnamespace phis {\n\n"
                      "inline constexpr std::array<float, %d> kLevelVelocities {", numVelocities);
    for (int v = 0; v < numVelocities; ++v)
        std::fprintf(out, "%s%.1ff", v ? ", " : " ", static_cast<double>(phis::kLevelVelocities[static_cast<std::size_t>(v)]));
    std::fprintf(out, " };\ninline constexpr short kLevelTable[%d][%d][6][23] {\n", kNumSelectors, numVelocities);
    for (int sel = 0; sel < kNumSelectors; ++sel) {
    std::fprintf(out, "{\n");
    for (int v = 0; v < numVelocities; ++v) {
        // 目標はそのセレクターとベロシティでの全部の音の平均 → 強弱のつき方とピックアップどうしの音量差は今までと変わらない
        double mean = 0.0;
        for (const auto& s : level[sel][v])
            for (const double l : s)
                mean += l / (6.0 * 23.0);
        std::printf("selector %d velocity %.1f: mean %.1f dB\n", sel + 1, static_cast<double>(phis::kLevelVelocities[static_cast<std::size_t>(v)]), mean);
        std::fprintf(out, "    {\n");
        for (const auto& s : level[sel][v]) {
            std::fprintf(out, "        {");
            for (int f = 0; f < 23; ++f)
                std::fprintf(out, "%s%d", f ? ", " : " ", static_cast<int>(std::lround(10.0 * (mean - s[f]))));
            std::fprintf(out, " },\n");
        }
        std::fprintf(out, "    },\n");
    }
    std::fprintf(out, "},\n");
    }
    std::fprintf(out, "};\n\n} // namespace phis\n");
    std::fclose(out);
    return 0;
}
