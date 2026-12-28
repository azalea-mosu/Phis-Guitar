// ============================================================================
// render_demo: プラグインを通さずに DSP だけで WAV を書き出す確認用ツール
//
//   phis_render [出力ファイル名] [サンプルレート]
//
// DAW を立ち上げずに音を確認・比較できるので、音作りの試行錯誤はこちらが速い。
// ============================================================================

#include "WavWriter.h"
#include "dsp/Guitar.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

// 演奏データ 1 個。type で中身の意味が変わる
enum class Type { Note, Selector, Bend, ModWheel, PalmMute, Sustain };

struct Event {
    double time;          // 秒
    int note;             // Note: MIDI ノート / Selector: 1〜5
    float velocity;       // Note: 0 ならノートオフ / Bend: -1..1 / ModWheel・PalmMute: 0..1 / Sustain: 0 か 1
    Type type = Type::Note;
};

// 同じ時刻のイベントの処理順: 操作系 → ノートオフ → ノートオン
int order(const Event& e)
{
    if (e.type != Type::Note)
        return 0;
    return e.velocity > 0.0f ? 2 : 1;
}

// ピッチベンドを滑らかに動かす（MIDI でも実際は細かい値が連続して届く）
void bendRamp(std::vector<Event>& ev, double t, double duration, float from, float to)
{
    const int steps = std::max(1, static_cast<int>(duration / 0.01));
    for (int i = 0; i <= steps; ++i) {
        const float x = static_cast<float>(i) / static_cast<float>(steps);
        const float shape = 0.5f - 0.5f * std::cos(3.14159265f * x); // ゆっくり始まり、ゆっくり止まる
        ev.push_back({ t + duration * x, 0, from + (to - from) * shape, Type::Bend });
    }
}

std::vector<Event> makeDemoSequence()
{
    std::vector<Event> ev;
    double t = 0.0;

    // 1) 開放弦を 6 弦から順に 1 本ずつ
    for (int note : { 40, 45, 50, 55, 59, 64 }) {
        ev.push_back({ t, note, 0.8f });
        ev.push_back({ t + 1.6, note, 0.0f });
        t += 1.8;
    }

    // 2) E メジャーのストローク（ダウン）: 各弦を 15ms ずつずらして弾く
    t += 0.5;
    const int chordE[] = { 40, 47, 52, 56, 59, 64 };
    for (int i = 0; i < 6; ++i)
        ev.push_back({ t + i * 0.015, chordE[i], 0.85f });
    t += 4.0;
    for (int n : chordE)
        ev.push_back({ t, n, 0.0f });

    // 3) A マイナー・ペンタトニック（5 フレット）をミュート気味に短く
    t += 0.5;
    for (int note : { 57, 60, 62, 64, 67, 69, 72, 74, 76, 79, 81 }) {
        ev.push_back({ t, note, 0.7f });
        ev.push_back({ t + 0.22, note, 0.0f });
        t += 0.25;
    }
    t += 0.5;

    // 4) 強弱の比較: 同じ音を ppp → fff
    for (float v : { 0.2f, 0.4f, 0.6f, 0.8f, 1.0f }) {
        ev.push_back({ t, 52, v });
        ev.push_back({ t + 1.0, 52, 0.0f });
        t += 1.2;
    }

    // 5) ピックアップセレクター 1〜5 で同じ E コードを弾き比べ
    t += 0.5;
    for (int sel = 1; sel <= 5; ++sel) {
        ev.push_back({ t - 0.05, sel, 0.0f, Type::Selector });
        for (int i = 0; i < 6; ++i)
            ev.push_back({ t + i * 0.015, chordE[i], 0.8f });
        t += 2.2;
        for (int n : chordE)
            ev.push_back({ t, n, 0.0f });
        t += 0.3;
    }
    ev.push_back({ t, 5, 0.0f, Type::Selector }); // 既定（ネック）に戻す

    // ---- ここからステップ 5: 演奏表現 ----

    // 6) 張力変化: 6 弦開放を最強 → 中くらい。強く弾くと出だしの音程が少し高く、落ち着いていく
    t += 0.5;
    for (float v : { 1.0f, 0.5f }) {
        ev.push_back({ t, 40, v });
        ev.push_back({ t + 3.0, 40, 0.0f });
        t += 3.3;
    }

    // 7) チョーキング: 1 音（全音）上げて、保って、戻す
    t += 0.3;
    ev.push_back({ t, 62, 0.85f });
    bendRamp(ev, t + 0.35, 0.25, 0.0f, 1.0f);
    bendRamp(ev, t + 1.6, 0.30, 1.0f, 0.0f);
    ev.push_back({ t + 2.4, 62, 0.0f });
    t += 2.7;
    // 半音のチョーキングを 2 回
    for (int i = 0; i < 2; ++i) {
        ev.push_back({ t, 69, 0.8f });
        bendRamp(ev, t + 0.15, 0.15, 0.0f, 0.5f);
        bendRamp(ev, t + 0.65, 0.15, 0.5f, 0.0f);
        ev.push_back({ t + 0.95, 69, 0.0f });
        t += 1.0;
    }

    // 8) ビブラート: 伸ばしている途中でモジュレーションホイールを上げる
    t += 0.3;
    ev.push_back({ t, 71, 0.85f });
    for (int i = 0; i <= 20; ++i)
        ev.push_back({ t + 0.6 + i * 0.03, 0, static_cast<float>(i) / 20.0f, Type::ModWheel });
    ev.push_back({ t + 3.0, 71, 0.0f });
    ev.push_back({ t + 3.0, 0, 0.0f, Type::ModWheel });
    t += 3.3;

    // 9) ハンマリングとプリング: 57 を押さえたまま 59, 60 → 離して 59, 57 に戻る
    t += 0.3;
    for (int rep = 0; rep < 2; ++rep) {
        ev.push_back({ t, 57, 0.8f });
        ev.push_back({ t + 0.25, 59, 0.8f });
        ev.push_back({ t + 0.50, 60, 0.8f });
        ev.push_back({ t + 0.75, 60, 0.0f }); // プリング → 59
        ev.push_back({ t + 1.00, 59, 0.0f }); // プリング → 57
        ev.push_back({ t + 1.60, 57, 0.0f });
        t += 1.8;
    }

    // 10) パームミュートの刻み → ミュートを外してパワーコード
    t += 0.3;
    ev.push_back({ t - 0.05, 0, 0.8f, Type::PalmMute });
    for (int i = 0; i < 8; ++i) {
        ev.push_back({ t, 40, 0.85f });
        ev.push_back({ t + 0.2, 40, 0.0f });
        t += 0.22;
    }
    ev.push_back({ t - 0.01, 0, 0.0f, Type::PalmMute });
    for (int n : { 40, 47, 52 })
        ev.push_back({ t + (n - 40) * 0.001, n, 0.9f });
    t += 2.5;
    for (int n : { 40, 47, 52 })
        ev.push_back({ t, n, 0.0f });

    // 11) レットリング（サステインペダル）: 短く弾いても音が残る
    t += 0.5;
    ev.push_back({ t - 0.05, 0, 1.0f, Type::Sustain });
    for (int note : { 40, 47, 52, 55, 59, 64 }) {
        ev.push_back({ t, note, 0.75f });
        ev.push_back({ t + 0.1, note, 0.0f });
        t += 0.3;
    }
    t += 2.5;
    ev.push_back({ t, 0, 0.0f, Type::Sustain });
    return ev;
}

} // namespace

int main(int argc, char** argv)
{
    const std::string path = argc > 1 ? argv[1] : "demo.wav";
    const int sampleRate = argc > 2 ? std::atoi(argv[2]) : 48000;

    phis::Guitar guitar;
    phis::GuitarParams params;
    params.controls.selector = 5;
    guitar.setParams(params);
    guitar.prepare(sampleRate);

    auto events = makeDemoSequence();
    // 時刻順に並べ替える。同時刻なら order() の順
    std::stable_sort(events.begin(), events.end(), [](const Event& a, const Event& b) {
        return a.time != b.time ? a.time < b.time : order(a) < order(b);
    });

    const double endTime = events.back().time + 3.0;
    const auto totalSamples = static_cast<std::size_t>(endTime * sampleRate);
    std::vector<float> out(totalSamples, 0.0f);

    std::size_t pos = 0;
    for (const auto& e : events) {
        const auto eventPos = std::min(static_cast<std::size_t>(e.time * sampleRate), totalSamples);
        guitar.render(out.data() + pos, static_cast<int>(eventPos - pos));
        pos = eventPos;
        switch (e.type) {
        case Type::Note:
            if (e.velocity > 0.0f)
                guitar.noteOn(e.note, e.velocity);
            else
                guitar.noteOff(e.note);
            break;
        case Type::Selector:
            params.controls.selector = e.note;
            guitar.setParams(params);
            break;
        case Type::Bend:
            guitar.pitchBend(1, e.velocity);
            break;
        case Type::ModWheel:
            guitar.modWheel(e.velocity);
            break;
        case Type::PalmMute:
            params.palmMute = e.velocity;
            guitar.setParams(params);
            break;
        case Type::Sustain:
            guitar.sustainPedal(e.velocity > 0.5f);
            break;
        }
    }
    guitar.render(out.data() + pos, static_cast<int>(totalSamples - pos));

    // プラグインと同じ大きさにする（0 dBFS = 2.5V）
    for (float& x : out)
        x *= phis::Guitar::kOutputTrim;
    float peak = 0.0f;
    for (auto& x : out)
        peak = std::max(peak, std::abs(x));

    if (!phis::writeWav16(path, out, sampleRate)) {
        std::fprintf(stderr, "failed to write %s\n", path.c_str());
        return 1;
    }
    std::printf("wrote %s (%.1f s, peak %.1f dBFS)\n", path.c_str(), endTime,
                20.0 * std::log10(std::max(peak, 1e-9f)));
    return 0;
}
