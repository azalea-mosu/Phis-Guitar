// ============================================================================
// 演奏機能のテスト（ステップ 5）
//   1. 張力変化: 強く弾いた直後は音程が高く、だんだん落ち着く。pitchGlide = 0 なら動かない
//   2. ピッチベンド: ベンド最大・幅 2 半音で +200 セント
//   3. レガート: 押さえたまま弾いた音は同じ弦で鳴り、離すと前の音へ戻る
//   4. パームミュート: 減衰がはっきり速くなる
//   5. 弦指定モード: MIDI チャンネルで弦が決まる
//   7. ブラッシング: キースイッチで切り替わり、音はすぐ消え、ほかの弦も鳴らない
//   8. スライド: 弾き直さず同じ弦で、半音ずつ動いて目的の音に着く。離すと戻る。2 本まとめても動く
//   9. ハーモニクス: 狙った倍音だけが残り、指定した高さで鳴る。無い音は人工ハーモニクス。ピッキングは高い倍音が勝つ
//  10. 弦のキースイッチ: 指定した弦で鳴る。22F より上は鳴らず、和音の残りは別の弦
//  11. アーム: 弦ごとに違う量だけ下がり、離すと少し揺れて正確に元へ戻る
//  12. 弦ノイズ: 手が大きく動いたときだけ鳴る。0 なら何も変わらない
//  13. 出力の大きさ: 最大の強さで弾いても、単音のピークが -0.1 dBFS を超えない
//  14. 音量: 同じベロシティならどの音も同じ音量。同じ音を弾き直しても 0.3dB 以上は揺れない
//   6. ハム: 0 なら完全に無音、50/60Hz を選ぶとその倍音（一番強い第 5 倍音）が出る
// 失敗した項目があれば終了コード 1（ctest が失敗として扱う）
// ============================================================================

#include "dsp/Guitar.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <vector>

namespace {

constexpr double kFs = 48000.0;
int failures = 0;

void check(bool ok, const char* what)
{
    std::printf("  [%s] %s\n", ok ? " OK " : "FAIL", what);
    if (!ok)
        ++failures;
}

double cents(float ratio)
{
    return 1200.0 * std::log2(static_cast<double>(ratio));
}

// seconds 秒ぶん鳴らす（出力は捨てるか、out に足す）
void run(phis::Guitar& g, double seconds, std::vector<float>* out = nullptr)
{
    std::vector<float> buf(static_cast<std::size_t>(seconds * kFs));
    g.render(buf.data(), static_cast<int>(buf.size()));
    if (out)
        out->insert(out->end(), buf.begin(), buf.end());
}

double rmsDb(const std::vector<float>& x, double from, double to)
{
    const auto a = static_cast<std::size_t>(from * kFs);
    const auto b = static_cast<std::size_t>(to * kFs);
    double acc = 0.0;
    for (std::size_t i = a; i < b; ++i)
        acc += static_cast<double>(x[i]) * x[i];
    return 10.0 * std::log10(acc / static_cast<double>(b - a) + 1e-30);
}

phis::Guitar makeGuitar(const phis::GuitarParams& p)
{
    phis::Guitar g;
    g.setParams(p);
    g.prepare(kFs);
    return g;
}

void testTensionGlide()
{
    std::printf("tension modulation\n");
    phis::GuitarParams p;
    auto g = makeGuitar(p);
    g.noteOn(40, 1.0f);
    const int s = g.stringOfLastNote();
    run(g, 0.1);
    const double early = cents(g.stringPitchRatio(s));
    run(g, 1.9);
    const double late = cents(g.stringPitchRatio(s));
    std::printf("    low E vel 1: +%.2f cent @0.1s, +%.2f cent @2s\n", early, late);
    check(early - late > 5.0 && early - late < 20.0, "low E: early pitch is 5..20 cent sharp");

    // 弱く弾くと張力変化は小さい（振幅の二乗に比例）
    auto soft = makeGuitar(p);
    soft.noteOn(40, 0.4f);
    run(soft, 0.1);
    const double softEarly = cents(soft.stringPitchRatio(soft.stringOfLastNote()));
    std::printf("    low E vel 0.4: +%.2f cent @0.1s\n", softEarly);
    check(softEarly < 0.4 * early, "soft pluck glides much less");

    // 1 弦は 6 弦より動きが小さい。ただし「ほとんど動かない」わけではない
    // （自分のストラトの録音では、5F の 1 弦を強く弾くと直後に中より +7 セントほど上がっていた）
    auto high = makeGuitar(p);
    high.noteOn(64, 1.0f);
    run(high, 0.1);
    const double highEarly = cents(high.stringPitchRatio(high.stringOfLastNote()));
    std::printf("    high E vel 1: +%.2f cent @0.1s\n", highEarly);
    check(highEarly < 0.8 * early, "high E glides less than low E");

    p.pitchGlide = 0.0f;
    auto off = makeGuitar(p);
    off.noteOn(40, 1.0f);
    run(off, 0.1);
    check(std::abs(cents(off.stringPitchRatio(off.stringOfLastNote()))) < 0.5, "pitchGlide 0 -> no glide");
}

void testBend()
{
    std::printf("pitch bend\n");
    phis::GuitarParams p;
    p.pitchGlide = 0.0f;
    auto g = makeGuitar(p);
    g.noteOn(55, 0.8f);
    const int s = g.stringOfLastNote();
    run(g, 0.05);
    g.pitchBend(1, 1.0f);
    run(g, 0.2);
    const double up = cents(g.stringPitchRatio(s));
    std::printf("    bend +1 (range 2): %.2f cent\n", up);
    check(std::abs(up - 200.0) < 1.0, "full bend = +200 cent");

    // 別のチャンネルのベンドはこの弦に効かない
    g.pitchBend(1, 0.0f);
    g.pitchBend(2, 1.0f);
    run(g, 0.2);
    check(std::abs(cents(g.stringPitchRatio(s))) < 1.0, "bend on another channel is ignored");
}

void testLegato()
{
    std::printf("legato\n");
    phis::GuitarParams p;
    p.sympathetic = 0.0f; // 弦の割り当てを数えるので、共鳴（弾いていない弦が鳴り出す）は切る
    auto g = makeGuitar(p);
    g.noteOn(45, 0.8f); // A2: 6 弦 5 フレット or 5 弦開放 → 5 弦開放
    const int s = g.stringOfLastNote();
    run(g, 0.2);
    g.noteOn(47, 0.8f); // 押さえたまま 2 半音上 → ハンマリング
    check(g.stringOfLastNote() == s, "hammer-on stays on the same string");
    run(g, 0.05);
    check(g.activeStringCount() == 1, "only one string sounds");
    g.noteOff(47);      // 離す → 45 へプリング
    check(g.activeStringCount() == 1, "pull-off keeps the string sounding");
    g.noteOff(45);
    run(g, 1.5);
    check(g.activeStringCount() == 0, "release stops the string");

    // 和音（同時に押した音）はレガートにならず、別々の弦に割り当てられる
    auto chord = makeGuitar(p);
    chord.noteOn(45, 0.8f);
    chord.noteOn(48, 0.8f);
    run(chord, 0.05);
    check(chord.activeStringCount() == 2, "chord notes go to separate strings");

    p.autoLegato = false;
    auto off = makeGuitar(p);
    off.noteOn(45, 0.8f);
    run(off, 0.2);
    off.noteOn(47, 0.8f);
    run(off, 0.05);
    check(off.activeStringCount() == 2, "autoLegato off -> picked on another string");
}

void testPalmMute()
{
    std::printf("palm mute\n");
    auto decay = [](float mute) {
        phis::GuitarParams p;
        p.palmMute = mute;
        auto g = makeGuitar(p);
        g.noteOn(40, 0.8f);
        std::vector<float> x;
        run(g, 0.8, &x);
        return rmsDb(x, 0.05, 0.15) - rmsDb(x, 0.65, 0.75);
    };
    const double open = decay(0.0f);
    const double muted = decay(1.0f);
    std::printf("    drop 0.1s -> 0.7s: open %.1f dB, muted %.1f dB\n", open, muted);
    check(muted - open > 20.0, "palm mute decays at least 20 dB faster");

    // 浅いミュートから順に、深くするほど早く消える（以前は、ごく浅いミュートのほうがミュートなしより長く残った）
    double previous = 1e9;
    bool monotonic = true;
    for (const float mute : { 0.0f, 0.02f, 0.1f, 0.25f, 0.5f, 1.0f }) {
        phis::GuitarParams p;
        p.palmMute = mute;
        auto g = makeGuitar(p);
        g.noteOn(52, 0.8f); // 4 弦 2F
        std::vector<float> x;
        run(g, 0.6, &x);
        const double level = rmsDb(x, 0.5, 0.6);
        monotonic = monotonic && level < previous + 0.2;
        previous = level;
    }
    check(monotonic, "deeper palm mute always decays faster");

    // CC2 はつまみと同じ効き方をする。つまみと CC2 の大きいほうが効き、0 に戻せば元に戻る
    const auto play = [](float knob, float control, bool thenZero) {
        phis::GuitarParams p;
        p.palmMute = knob;
        auto g = makeGuitar(p);
        g.palmMuteControl(control);
        if (thenZero)
            g.palmMuteControl(0.0f);
        g.setParams(p); // プラグインはブロックごとに呼ぶ。CC2 の値が消えないこと
        g.noteOn(40, 0.8f);
        std::vector<float> x;
        run(g, 0.3, &x);
        return x;
    };
    check(play(0.0f, 0.7f, false) == play(0.7f, 0.0f, false), "CC2 works like the knob");
    check(play(0.7f, 0.3f, false) == play(0.7f, 0.0f, false), "the larger of knob and CC2 wins");
    check(play(0.0f, 1.0f, true) == play(0.0f, 0.0f, false), "CC2 = 0 releases the mute");
}

void testChannelMode()
{
    std::printf("string select by MIDI channel\n");
    phis::GuitarParams p;
    p.stringMode = 1;
    auto g = makeGuitar(p);
    g.noteOn(64, 0.8f, 1); // ch1 = 1 弦（配列の最後）
    check(g.stringOfLastNote() == 5, "ch1 -> 1st string");
    g.noteOn(64, 0.8f, 2); // ch2 = 2 弦の 5 フレット
    check(g.stringOfLastNote() == 4, "ch2 -> 2nd string");
    {
        auto high = makeGuitar(p);
        high.noteOn(64, 0.8f, 6); // ch6 = 6 弦の 24 フレット → 鳴らさない
        run(high, 0.05);
        check(high.activeStringCount() == 0, "above the 22nd fret of the channel's string is silent");
    }
    g.noteOn(45, 0.8f, 6); // 6 弦 5 フレット
    check(g.stringOfLastNote() == 0, "ch6 -> 6th string");
}

// 指を触れたまま離すと、触れた点が節になる倍音だけが残る
//   5 弦 5 フレット → 開放 A (110Hz) の 4 倍音 (440Hz)、7 フレット → 3 倍音 (330Hz)
void testTouchHarmonics()
{
    std::printf("touch harmonics on release\n");
    for (int fret : { 5, 7 }) {
        phis::GuitarParams p;
        p.stringMode = 1;
        p.muteTouch = 1.0f; // 強く触れて、節の倍音だけが残ることをはっきり確かめる（標準 0.6 だと基音も少し残る）
        auto g = makeGuitar(p);
        g.noteOn(45 + fret, 0.8f, 5); // ch5 = 5 弦
        std::vector<float> x;
        run(g, 0.6, &x);
        g.noteOff(45 + fret, 5);
        run(g, 0.2, &x);
        auto amp = [&](double f) {
            const auto a = static_cast<std::size_t>(0.62 * kFs), b = static_cast<std::size_t>(0.75 * kFs);
            double best = 0.0;
            for (double d = -3.0; d <= 3.0; d += 0.5) {
                std::complex<double> acc = 0.0;
                for (std::size_t i = a; i < b; ++i) {
                    const double w = 0.5 - 0.5 * std::cos(2.0 * 3.14159265358979 * static_cast<double>(i - a) / static_cast<double>(b - a));
                    acc += static_cast<double>(x[i]) * w * std::polar(1.0, -2.0 * 3.14159265358979 * (f + d) * static_cast<double>(i) / kFs);
                }
                best = std::max(best, std::abs(acc));
            }
            return 20.0 * std::log10(best + 1e-12);
        };
        const int node = fret == 5 ? 4 : 3;
        double strongest = -1e9;
        int strongestN = 0;
        for (int n = 1; n <= 6; ++n) {
            const double a = amp(110.0 * n);
            if (a > strongest) {
                strongest = a;
                strongestN = n;
            }
        }
        std::printf("    fret %d: strongest harmonic of open A after release = %d\n", fret, strongestN);
        check(strongestN == node, fret == 5 ? "fret 5 -> 4th harmonic remains" : "fret 7 -> 3rd harmonic remains");
    }
}

} // namespace

// x の周波数 f の成分の振幅（1 点だけの DFT）
double toneAmp(const std::vector<float>& x, double from, double to, double f)
{
    std::complex<double> acc {};
    const auto a = static_cast<std::size_t>(from * kFs);
    const auto b = static_cast<std::size_t>(to * kFs);
    for (std::size_t i = a; i < b; ++i)
        acc += static_cast<double>(x[i]) * std::polar(1.0, -2.0 * 3.14159265358979 * f * static_cast<double>(i) / kFs);
    return 2.0 * std::abs(acc) / static_cast<double>(b - a);
}

void testHum()
{
    std::printf("hum\n");
    phis::GuitarParams p;
    std::vector<float> quiet;
    auto off = makeGuitar(p);
    run(off, 0.5, &quiet);
    check(*std::max_element(quiet.begin(), quiet.end()) == 0.0f
          && *std::min_element(quiet.begin(), quiet.end()) == 0.0f, "hum 0 -> silent");

    for (const int hz : { 50, 60 }) {
        p.humLevel = 0.5f;
        p.humFreqHz = hz;
        auto g = makeGuitar(p);
        std::vector<float> x;
        run(g, 1.5, &x);
        const double fifth = toneAmp(x, 0.5, 1.5, 5.0 * hz);
        // 比べる相手はもう一方の第 5 倍音（300Hz は 50Hz の第 6 倍音でもあるので、差は -25dB ほど）
        const double other = toneAmp(x, 0.5, 1.5, 5.0 * (hz == 50 ? 60 : 50));
        check(fifth > 1e-5 && fifth > 10.0 * other, hz == 50 ? "50Hz -> 250Hz harmonic" : "60Hz -> 300Hz harmonic");
    }
}

void testDeadNote()
{
    std::printf("dead note (keyswitch)\n");
    phis::GuitarParams p;
    auto g = makeGuitar(p);
    std::vector<float> ks;
    g.noteOn(25, 0.8f); // C#0 = ブラッシング
    run(g, 0.1, &ks);
    check(g.articulation() == phis::Articulation::deadNote && g.activeStringCount() == 0, "keyswitch selects dead note, makes no sound");
    g.noteOff(25);
    check(g.articulation() == phis::Articulation::deadNote, "stays selected after key release");
    g.noteOn(30, 0.8f); // 弦の指定は奏法を変えない
    check(g.articulation() == phis::Articulation::deadNote, "string keyswitch keeps the articulation");
    g.noteOn(35, 0.8f);

    // 押さえた弦も開放弦の音も、すぐ消える（共鳴した弦も残らない）
    for (const int note : { 40, 45, 52, 64, 76, 86 }) {
        auto d = makeGuitar(p);
        std::vector<float> x;
        d.noteOn(25, 0.8f);
        d.noteOn(note, 0.8f);
        run(d, 0.6, &x);
        const double drop = rmsDb(x, 0.0, 0.03) - rmsDb(x, 0.25, 0.4);
        std::printf("    note %d: 0-30ms %.1f dB, falls %.1f dB by 0.25s\n", note, rmsDb(x, 0.0, 0.03), drop);
        check(drop > 35.0, "dies away quickly");
    }

    // 鍵盤を離しても、止める音は出ない
    auto a = makeGuitar(p);
    std::vector<float> x;
    a.noteOn(25, 0.8f);
    a.noteOn(45, 0.8f);
    run(a, 0.2, &x);
    a.noteOff(45);
    run(a, 0.3, &x);
    check(rmsDb(x, 0.2, 0.5) < rmsDb(x, 0.0, 0.03) - 35.0, "note off adds no noise");

    // C0 で通常に戻ると、押さえたままの音に続けて弾いても普通にピッキングされて伸びる
    std::vector<float> y;
    g.noteOn(57, 0.8f);
    run(g, 0.2);
    g.noteOn(24, 0.8f);
    g.noteOn(59, 0.8f);
    run(g, 1.0, &y);
    check(g.articulation() == phis::Articulation::normal && rmsDb(y, 0.7, 1.0) > rmsDb(y, 0.0, 0.05) - 25.0, "back to normal: note sustains");
}

// 同時に届いた和音の弦の選び方: 全部の音が鳴り、押さえられる形になる
void testChordStrings()
{
    std::printf("chord string assignment\n");
    struct Case {
        const char* name;
        std::vector<int> notes;
        std::array<int, 6> frets; // 6 弦 → 1 弦。-1 = 弾かない
    };
    const Case cases[] = {
        { "open E", { 40, 47, 52, 56, 59, 64 }, { 0, 2, 2, 1, 0, 0 } },
        { "open C", { 48, 52, 55, 60, 64 }, { -1, 3, 2, 0, 1, 0 } },
        { "open D", { 50, 57, 62, 66 }, { -1, -1, 0, 2, 3, 2 } },
        { "barre F", { 41, 48, 53, 57, 60, 65 }, { 1, 3, 3, 2, 1, 1 } },
        { "barre A at 5F", { 45, 52, 57, 61, 64, 69 }, { 5, 7, 7, 6, 5, 5 } },
        { "all strings 5F", { 45, 50, 55, 60, 64, 69 }, { 5, 5, 5, 5, 5, 5 } },
        { "all strings 12F", { 52, 57, 62, 67, 71, 76 }, { 12, 12, 12, 12, 12, 12 } },
    };
    phis::GuitarParams p;
    for (const auto& c : cases) {
        bool ok = true;
        for (const bool highFirst : { false, true }) { // 届く順番が違っても同じ形になる
            auto notes = c.notes;
            if (highFirst)
                std::reverse(notes.begin(), notes.end());
            auto g = makeGuitar(p);
            for (const int n : notes)
                g.noteOn(n, 0.8f);
            run(g, 0.01);
            for (int s = 0; s < 6; ++s) {
                const auto d = g.fretDisplay(s);
                const int want = c.frets[static_cast<std::size_t>(s)];
                ok = ok && d.held == (want >= 0) && (want < 0 || d.fret == want);
            }
        }
        check(ok, c.name);
    }

    // 前の和音を離すのと次の和音を弾くのが同時でも（届く順番が混ざっていても）、弦は足りる
    auto g = makeGuitar(p);
    const auto& a = cases[4].notes;
    for (const int n : a)
        g.noteOn(n, 0.8f);
    run(g, 0.3);
    for (const int n : a) {
        g.noteOn(n + 2, 0.8f); // 1 音上のコード
        g.noteOff(n);
    }
    run(g, 0.05);
    bool moved = true;
    for (int s = 0; s < 6; ++s)
        moved = moved && g.fretDisplay(s).held && g.fretDisplay(s).fret == cases[4].frets[static_cast<std::size_t>(s)] + 2;
    check(moved, "chord change at the same time keeps the shape");
}

// 強く弾いた瞬間だけ大きく振れて、余韻は変わらない（録音 C で合わせた形）
void testHardAttack()
{
    std::printf("hard attack\n");
    phis::GuitarParams p;
    p.controls.selector = 1; // 録音と同じブリッジ
    // 700Hz 以下の音量 [dB]: 弾いた直後 12ms − 余韻（0.15〜0.4 秒）
    const auto attack = [&](int note, int string, float velocity) {
        auto g = makeGuitar(p);
        g.noteOn(phis::Guitar::kKeyswitchString6 + string, 1.0f);
        g.noteOn(note, velocity);
        std::vector<float> x;
        run(g, 0.4, &x);
        double low = 0.0, early = 0.0, late = 0.0;
        for (std::size_t i = 0; i < x.size(); ++i) {
            low += 0.088 * (static_cast<double>(x[i]) - low); // 700Hz の 1 次ローパス
            const double t = static_cast<double>(i) / kFs;
            if (t < 0.012)
                early += low * low / 0.012;
            else if (t > 0.15)
                late += low * low / 0.25;
        }
        return 10.0 * std::log10(early / late);
    };
    double difference = 0.0;
    const int notes[6] = { 45, 50, 55, 60, 64, 69 }; // 5F
    for (int s = 0; s < 6; ++s)
        difference += (attack(notes[s], s, 1.0f) - attack(notes[s], s, 0.8f)) / 6.0;
    std::printf("    low band, attack - sustain: hard is %+.1f dB vs medium\n", difference);
    check(difference > 2.0 && difference < 8.0, "a hard pluck starts with an extra swing");

    // 押さえた弦の弾いた直後の音程の上がり: 中では小さく、弦どうしでもそろっている（和音がにごらない）
    double highest = 0.0;
    for (int s = 0; s < 6; ++s) {
        auto g = makeGuitar(p);
        g.noteOn(phis::Guitar::kKeyswitchString6 + s, 1.0f);
        g.noteOn(notes[s], 0.8f);
        run(g, 0.05);
        highest = std::max(highest, cents(g.stringPitchRatio(s)));
    }
    std::printf("    fretted, medium: at most %+.1f cent @50ms\n", highest);
    check(highest < 8.0, "fretted strings stay in tune at medium strength");
}

// ホストが途中で prepare し直しても（書き出し、設定の変更など）、どの奏法も最初と同じように鳴る
void testPrepareAgain()
{
    std::printf("prepare again after playing\n");
    phis::GuitarParams p;
    for (int art = 0; art < phis::Guitar::kNumArticulations; ++art) {
        auto g = makeGuitar(p);
        const auto play = [&] {
            std::vector<float> x;
            g.noteOn(phis::Guitar::kKeyswitchFirst + art, 0.8f);
            for (const int n : { 52, 57, 62 })
                g.noteOn(n, 0.8f);
            run(g, 0.3, &x);
            for (const int n : { 52, 57, 62 })
                g.noteOff(n);
            run(g, 0.3);
            return rmsDb(x, 0.0, 0.3);
        };
        const double before = play();
        run(g, 1.0);
        g.noteOn(52, 0.8f); // 弾くのを待っている音が残ったまま、準備し直す
        g.prepare(kFs);
        const double after = play();
        std::printf("    articulation %d: %.1f dB -> %.1f dB\n", art, before, after);
        check(std::abs(after - before) < 0.5, "sounds the same after prepare");
    }
}

// 弦の組: 同時に押したキースイッチの弦に、和音を低い音から順に割り当てる
void testStringGroup()
{
    std::printf("string group (keyswitches pressed together)\n");
    phis::GuitarParams p;
    // 弦ごとのフレットを調べる（-1 = 弾かない）
    auto frets = [](phis::Guitar& g) {
        std::array<int, 6> f {};
        for (int s = 0; s < 6; ++s)
            f[static_cast<std::size_t>(s)] = g.fretDisplay(s).held ? g.fretDisplay(s).fret : -1;
        return f;
    };
    using Frets = std::array<int, 6>;
    const Frets shell { 5, -1, 5, 6, -1, -1 }; // A7 の 6・4・3 弦の形

    for (const int articulation : { 24, 25, 28 }) { // 通常、ブラッシング、ピッキングハーモニクス
        bool ok = true;
        for (const bool reversed : { false, true }) {
            auto g = makeGuitar(p);
            g.noteOn(articulation, 0.8f);
            for (const int k : { 32, 29, 31 }) { // 3・6・4 弦。押す順番は関係ない
                g.noteOn(k, 0.8f);
                g.noteOff(k);
            }
            for (int i = 0; i < 3; ++i)
                g.noteOn(std::array { 45, 55, 61 }[static_cast<std::size_t>(reversed ? 2 - i : i)], 0.8f);
            run(g, 0.03);
            ok = ok && g.selectedStrings() == 0b001101u && frets(g) == shell;
        }
        check(ok, "strings 6, 4, 3: lowest note on the lowest string");
    }

    // 組は、次に指定し直すまで続く。間を空けて押すと、足すのではなく指定し直す
    auto g = makeGuitar(p);
    for (const int k : { 29, 31, 32 })
        g.noteOn(k, 0.8f);
    for (const int up : { 0, 2 }) {
        for (const int n : { 45, 55, 61 })
            g.noteOn(n + up, 0.8f);
        run(g, 0.2);
        check(frets(g) == Frets { 5 + up, -1, 5 + up, 6 + up, -1, -1 }, "group stays for the next chord");
        for (const int n : { 45, 55, 61 })
            g.noteOff(n + up);
        run(g, 0.2);
    }
    g.noteOn(33, 0.8f);
    check(g.selectedStrings() == 0b010000u, "a later keyswitch replaces the group");

    // 単音は組の中の弦で鳴る（自動なら 1 弦開放の E4 が、3 弦で鳴る）
    auto single = makeGuitar(p);
    for (const int k : { 29, 31, 32 })
        single.noteOn(k, 0.8f);
    single.noteOn(64, 0.8f);
    check(single.stringOfLastNote() == 3, "single note stays inside the group");

    // スライド: 和音の形のまま、それぞれの弦の上で滑る
    auto slide = makeGuitar(p);
    slide.noteOn(26, 0.8f);
    for (const int k : { 29, 31, 32 })
        slide.noteOn(k, 0.8f);
    for (const int n : { 45, 55, 61 })
        slide.noteOn(n, 0.8f);
    run(slide, 0.3);
    for (const int n : { 45, 55, 61 }) { // 前の音を離すのと、次の音が同時
        slide.noteOff(n);
        slide.noteOn(n + 2, 0.8f);
    }
    run(slide, 0.5);
    check(frets(slide) == Frets { 7, -1, 7, 8, -1, -1 }, "chord slides on the same strings");
}

// ブラッシングの和音: 6 弦から順に少しずつ遅れて鳴り、低音弦のほうが大きい
void testDeadStrum()
{
    std::printf("dead note chord (strum)\n");
    const int chord[6] = { 66, 61, 57, 52, 47, 42 }; // 2F。わざと高い音から届ける
    phis::GuitarParams p;

    // 弾いた順番と間隔: 各弦が鳴り始めた時刻 = 鳴っている弦の数が増えた時刻
    auto onsets = [&](float strumMs, bool releaseAtOnce) {
        p.strumMs = strumMs;
        auto g = makeGuitar(p);
        g.noteOn(25, 0.8f);
        for (const int n : chord)
            g.noteOn(n, 0.8f);
        if (releaseAtOnce)
            for (const int n : chord)
                g.noteOff(n);
        std::vector<int> at;
        float v = 0.0f;
        for (int i = 0; i < 4800; ++i) {
            g.render(&v, 1);
            while (static_cast<int>(at.size()) < g.activeStringCount())
                at.push_back(i);
        }
        return at;
    };
    const auto spread = onsets(7.0f, false);
    bool even = spread.size() == 6 && spread[0] == 0;
    for (std::size_t i = 1; even && i < spread.size(); ++i)
        even = spread[i] - spread[i - 1] == static_cast<int>(std::lround(0.007 * kFs));
    check(even, "first string at once, then one string every 7 ms");
    check(onsets(7.0f, true) == spread, "very short notes still play all strings");
    const auto together = onsets(0.0f, false);
    check(together.size() == 6 && together.back() == 0, "0 ms: all strings together");

    // 最初に鳴るのは 6 弦（音が届いた順ではない）
    p.strumMs = 15.0f;
    auto g = makeGuitar(p);
    g.noteOn(25, 0.8f);
    for (const int n : chord)
        g.noteOn(n, 0.8f);
    float v = 0.0f;
    g.render(&v, 1);
    check(g.stringPitchRatio(0) > 0.0f && g.fretDisplay(0).dead && g.fretDisplay(5).dead && g.activeStringCount() == 1, "all strings are shown as dead while waiting");

    // 単音は遅れず、音も和音の設定に左右されない
    std::vector<float> a, b;
    for (auto* out : { &a, &b }) {
        p.strumMs = out == &a ? 0.0f : 7.0f;
        auto one = makeGuitar(p);
        one.noteOn(25, 0.8f);
        one.noteOn(47, 0.8f);
        run(one, 0.2, out);
    }
    check(a == b, "single dead note is not changed");

    // 同じ強さなら、弾くたびの音量は揺れない（弾く位置の丸めで 0.8dB 揺れていた音）
    p.controls.selector = 2;
    auto same = makeGuitar(p);
    same.noteOn(25, 0.8f);
    same.noteOn(31, 0.8f); // 4 弦
    double lo = 1e9, hi = -1e9;
    for (int i = 0; i < 6; ++i) {
        std::vector<float> hit;
        same.noteOn(68, 1.0f);
        run(same, 0.2, &hit);
        same.noteOff(68);
        lo = std::min(lo, rmsDb(hit, 0.0, 0.2));
        hi = std::max(hi, rmsDb(hit, 0.0, 0.2));
    }
    std::printf("    repeated 4th string 18F: %.2f dB\n", hi - lo);
    check(hi - lo < 0.3, "repeated dead notes keep the same level");
    p.controls.selector = phis::GuitarParams {}.controls.selector;

    // 待っている間に止める・通常の奏法に変えても、変な音が残らない
    p.strumMs = 15.0f;
    auto stop = makeGuitar(p);
    stop.noteOn(25, 0.8f);
    for (const int n : chord)
        stop.noteOn(n, 0.8f);
    run(stop, 0.02);
    const int started = stop.activeStringCount(); // 20ms の時点で弾いたのは 2 本だけ
    stop.allNotesOff();
    std::vector<float> x;
    run(stop, 0.5, &x);
    check(started == 2 && stop.activeStringCount() <= started && rmsDb(x, 0.3, 0.5) < rmsDb(x, 0.0, 0.02) - 40.0, "all notes off cancels waiting strings");
}

// from〜to 秒で一番強い成分の周波数を、f のまわり ±1 半音から探す
double peakNear(const std::vector<float>& x, double from, double to, double f)
{
    double best = 0.0, bestHz = 0.0;
    for (double c = -100.0; c <= 100.0; c += 2.0) {
        const double hz = f * std::pow(2.0, c / 1200.0);
        const double a = toneAmp(x, from, to, hz);
        if (a > best) {
            best = a;
            bestHz = hz;
        }
    }
    return bestHz;
}

void testSlide()
{
    std::printf("slide (keyswitch)\n");
    phis::GuitarParams p;
    const auto hz = [](int note) { return 440.0 * std::pow(2.0, (note - 69) / 12.0); };
    auto g = makeGuitar(p);
    g.noteOn(26, 0.8f); // D0 = スライド
    check(g.articulation() == phis::Articulation::slide, "keyswitch selects slide");
    g.noteOn(48, 0.8f); // 5 弦 3F
    run(g, 0.4);
    const int s = g.stringOfLastNote();
    std::vector<float> up;
    g.noteOn(57, 0.8f); // → 12F。ハンマリングの届く範囲より遠い
    run(g, 1.0, &up);
    check(g.stringOfLastNote() == s && g.activeStringCount() >= 1, "slides on the same string");
    const double got = 1200.0 * std::log2(peakNear(up, 0.4, 1.0, hz(57)) / hz(57));
    std::printf("    3F -> 12F lands at %+.0f cent\n", got);
    check(std::abs(got) < 6.0, "arrives in tune");
    check(rmsDb(up, 0.4, 0.8) > rmsDb(up, 0.0, 0.05) - 12.0, "keeps ringing");
    // 途中の音（7F = 52）を通る
    double mid = 0.0;
    for (double t = 0.05; t < 0.15; t += 0.01)
        mid = std::max(mid, toneAmp(up, t, t + 0.03, hz(52)));
    check(mid > 5.0 * toneAmp(up, 0.5, 0.8, hz(52)), "passes through the frets between");

    g.noteOff(57);
    std::vector<float> back;
    run(g, 1.0, &back);
    check(std::abs(1200.0 * std::log2(peakNear(back, 0.4, 1.0, hz(48)) / hz(48))) < 6.0, "releasing slides back");

    // 滑っている途中で離しても、きちんと止まる
    auto c = makeGuitar(p);
    c.noteOn(26, 0.8f);
    c.noteOn(48, 0.8f);
    run(c, 0.3);
    c.noteOn(57, 0.3f);
    run(c, 0.1);
    c.noteOff(48);
    c.noteOff(57);
    std::vector<float> tail;
    run(c, 1.5, &tail);
    check(rmsDb(tail, 1.2, 1.5) < rmsDb(tail, 0.0, 0.05) - 30.0, "note off during a slide stops the string");

    // パワーコード（2 本）をまとめてスライド: 新しい弦を弾かずに、2 本とも動く
    // 自動だと D3 (50) が 4 弦の開放になり、開放弦は滑らせられないので、弦を指定する（ch6 = 6 弦、ch5 = 5 弦）
    p.stringMode = 1;
    auto d = makeGuitar(p);
    d.noteOn(26, 0.8f);
    d.noteOn(43, 0.8f, 6);
    d.noteOn(50, 0.8f, 5);
    run(d, 0.4);
    std::vector<float> chord;
    d.noteOn(45, 0.8f, 6);
    d.noteOn(52, 0.8f, 5);
    run(d, 1.0, &chord);
    check(toneAmp(chord, 0.5, 1.0, hz(45)) > 5.0 * toneAmp(chord, 0.5, 1.0, hz(43))
          && toneAmp(chord, 0.5, 1.0, hz(52)) > 5.0 * toneAmp(chord, 0.5, 1.0, hz(50)), "two strings slide together");
}

void testHarmonics()
{
    std::printf("harmonics (keyswitch)\n");
    phis::GuitarParams p;
    p.controls.selector = 1; // ブリッジ（ネックは 4 倍音の節の真上にあるため）
    const auto hz = [](int note) { return 440.0 * std::pow(2.0, (note - 69) / 12.0); };
    // { 鍵盤, 元になる弦の音, 倍音の番号 }。61 は節に無いので、5 弦 4F + 12 の人工ハーモニクス
    const int cases[][3] = { { 52, 40, 2 }, { 76, 64, 2 }, { 83, 64, 3 }, { 88, 64, 4 }, { 92, 64, 5 }, { 61, 49, 2 } };
    for (const auto& c : cases) {
        auto g = makeGuitar(p);
        g.noteOn(27, 0.8f); // D#0 = ナチュラル
        g.noteOn(c[0], 0.8f);
        std::vector<float> x;
        run(g, 1.0, &x);
        const double target = toneAmp(x, 0.2, 0.7, peakNear(x, 0.2, 0.7, hz(c[0])));
        double others = 0.0;
        for (int n = 1; n < c[2]; ++n)
            others = std::max(others, toneAmp(x, 0.2, 0.7, hz(c[1]) * n));
        std::printf("    note %d: harmonic %d is %.0f dB above the lower ones\n", c[0], c[2], 20.0 * std::log10(target / others));
        check(target > 5.0 * others, "only the chosen harmonic remains");
        g.noteOff(c[0]);
        std::vector<float> tail;
        run(g, 0.6, &tail);
        check(rmsDb(tail, 0.4, 0.6) < rmsDb(x, 0.8, 1.0) - 25.0, "stops on note off");
    }
    // 出せない低い音は普通に弾く
    auto low = makeGuitar(p);
    low.noteOn(27, 0.8f);
    low.noteOn(43, 0.8f);
    std::vector<float> x;
    run(low, 0.5, &x);
    check(toneAmp(x, 0.2, 0.5, hz(43)) > 1e-3, "too low for a harmonic -> normal pluck");

    // ピッキング: 基音より高い倍音が勝つ（普通に弾くと基音のほうが大きいか同じくらい）
    for (const int note : { 52, 57, 62 }) {
        double ratio[2] {};
        for (const int pinch : { 0, 1 }) {
            auto g = makeGuitar(p);
            g.noteOn(pinch ? 28 : 24, 0.9f); // E0 = ピッキングハーモニクス
            g.noteOn(note, 0.9f);
            std::vector<float> y;
            run(g, 0.5, &y);
            double high = 0.0;
            for (int n = 3; n <= 6; ++n)
                high = std::max(high, toneAmp(y, 0.05, 0.25, peakNear(y, 0.05, 0.25, hz(note) * n)));
            ratio[pinch] = 20.0 * std::log10(high / toneAmp(y, 0.05, 0.25, peakNear(y, 0.05, 0.25, hz(note))));
        }
        std::printf("    pinch %d: high harmonic vs fundamental %+.0f dB (normal %+.0f)\n", note, ratio[1], ratio[0]);
        check(ratio[1] > 6.0 && ratio[1] > ratio[0] + 6.0, "pinch brings out a high harmonic");
    }
}

void testStringKeyswitch()
{
    std::printf("string keyswitch\n");
    phis::GuitarParams p;
    // E4 (64) は 5 本の弦で出せる。F0 = 6 弦 … A#0 = 1 弦
    for (int k = 0; k < 6; ++k) {
        auto g = makeGuitar(p);
        g.noteOn(29 + k, 0.8f);
        g.noteOff(29 + k);
        const int note = k == 0 ? 60 : 64;
        g.noteOn(note, 0.8f);
        run(g, 0.05);
        check(g.selectedStrings() == 1u << k && g.stringOfLastNote() == k, "note plays on the selected string");
    }
    auto g = makeGuitar(p);
    g.noteOn(29, 0.8f); // 6 弦
    // 和音: 6 弦 8F の C のパワーコード。最初の音は 6 弦、残りは 8〜10F に近い弦（5・4 弦）
    g.noteOn(48, 0.8f);
    check(g.stringOfLastNote() == 0, "chord: first note on the selected string");
    g.noteOn(55, 0.8f);
    check(g.stringOfLastNote() == 1, "chord: second note goes to the next string near the hand");
    g.noteOn(60, 0.8f);
    check(g.stringOfLastNote() == 2, "chord: third note too");
    run(g, 0.3);
    check(g.activeStringCount() >= 3, "chord: all notes sound");
    for (const int n : { 48, 55, 60 })
        g.noteOff(n);
    // 指定した弦の上でハンマリングする
    run(g, 0.3);
    g.noteOn(30, 0.8f); // 5 弦
    g.noteOn(57, 0.8f);
    run(g, 0.2);
    g.noteOn(59, 0.8f);
    check(g.stringOfLastNote() == 1, "legato stays on the selected string");
    g.noteOff(59);
    g.noteOff(57);
    // どの弦・どの奏法でも、22F は指定した弦で鳴り、23F は別の弦に回らず鳴らない（ナチュラルハーモニクス以外）
    const int open[6] = { 40, 45, 50, 55, 59, 64 };
    bool top = true, above = true;
    for (const int articulation : { 0, 1, 2, 4 })
        for (int s = 0; s < 6; ++s)
            for (const int fret : { 22, 23 }) {
                auto a = makeGuitar(p);
                a.noteOn(24 + articulation, 1.0f);
                a.noteOn(29 + s, 1.0f);
                a.noteOn(open[s] + fret, 0.8f);
                run(a, 0.02);
                if (fret == 22)
                    top = top && a.activeStringCount() > 0 && a.stringOfLastNote() == s;
                else
                    above = above && a.activeStringCount() == 0;
            }
    check(top, "the 22nd fret plays on the selected string");
    check(above, "above the 22nd fret is silent");
    const auto hz = [](int note) { return 440.0 * std::pow(2.0, (note - 69) / 12.0); };
    // 押さえた 22F からつなげても、23F へは行かない
    for (const int articulation : { 0, 2 }) {
        auto a = makeGuitar(p);
        a.noteOn(24 + articulation, 1.0f);
        a.noteOn(29, 1.0f);
        a.noteOn(62, 0.8f);
        run(a, 0.2);
        a.noteOn(63, 0.8f);
        std::vector<float> x;
        run(a, 0.5, &x);
        check(toneAmp(x, 0.2, 0.5, hz(62)) > 5.0 * toneAmp(x, 0.2, 0.5, hz(63)), "legato and slide stop at the 22nd fret");
    }
    // B0 で自動に戻る: A3 (57) は 3 弦 2F
    g.noteOn(35, 0.8f);
    run(g, 0.3);
    g.noteOn(57, 0.8f);
    check(g.selectedStrings() == 0 && g.stringOfLastNote() == 3, "B0 -> automatic again");

    // ナチュラルハーモニクスの位置も選べる: E4 は自動だと 5 弦 7F、6 弦を指定すると 6 弦 5F
    auto h = makeGuitar(p);
    h.noteOn(27, 0.8f);
    h.noteOn(29, 0.8f);
    h.noteOn(64, 0.8f);
    check(h.stringOfLastNote() == 0, "harmonic on the selected string");
}

void testArm()
{
    std::printf("tremolo arm\n");
    phis::GuitarParams p;
    p.pitchGlide = 0.0f;
    p.wheelIsArm = true;
    auto g = makeGuitar(p);
    for (const int n : { 40, 45, 50, 55, 59, 64 })
        g.noteOn(n, 0.7f);
    run(g, 0.2);
    g.pitchBend(1, -1.0f); // いっぱいまで押し下げる
    run(g, 0.3);
    double c[6];
    for (int s = 0; s < 6; ++s)
        c[s] = cents(g.stringPitchRatio(s));
    std::printf("    full dive: %.0f %.0f %.0f %.0f %.0f %.0f cent (6th..1st)\n", c[0], c[1], c[2], c[3], c[4], c[5]);
    check(std::abs(c[3] + 400.0) < 5.0, "3rd string drops by Arm Range");
    check(c[0] < c[3] && c[3] < c[4] && c[4] < c[5] && c[5] < -50.0, "stiffer strings drop more, all go down");

    // 離すと行き過ぎてから戻り（フラッター）、最後はぴったり元の音程になる
    g.pitchBend(1, 0.0f);
    double highest = -1e9;
    for (int i = 0; i < 100; ++i) {
        run(g, 0.002);
        highest = std::max(highest, cents(g.stringPitchRatio(3)));
    }
    std::printf("    released: overshoots to %+.0f cent\n", highest);
    check(highest > 10.0 && highest < 150.0, "bridge flutters when released");
    run(g, 1.0);
    check(std::abs(cents(g.stringPitchRatio(3))) < 0.5 && std::abs(cents(g.stringPitchRatio(0))) < 0.5, "returns exactly in tune");

    g.pitchBend(1, 1.0f);
    run(g, 0.3);
    check(std::abs(cents(g.stringPitchRatio(3)) - 150.0) < 5.0, "pulling up raises the pitch");

    // 一番深い設定で上下させても、音が壊れない
    p.armRangeSemitones = 8.0f;
    auto d = makeGuitar(p);
    std::vector<float> x;
    d.noteOn(40, 1.0f);
    d.noteOn(86, 1.0f);
    for (int i = 0; i < 12; ++i) {
        d.pitchBend(1, i % 2 == 0 ? -1.0f : 1.0f);
        run(d, 0.15, &x);
    }
    float peak = 0.0f;
    bool finite = true;
    for (const float v : x) {
        finite = finite && std::isfinite(v);
        peak = std::max(peak, std::abs(v));
    }
    check(finite && peak < 4.0f, "deepest dives stay stable");

    // アームを下げたまま弾いたハーモニクスも鳴る（節の位置が音程と一緒に動く）
    p.armRangeSemitones = 4.0f;
    p.controls.selector = 1;
    double level[2] {};
    for (const int dipped : { 0, 1 }) {
        auto h = makeGuitar(p);
        h.pitchBend(1, dipped ? -0.6f : 0.0f);
        run(h, 0.3);
        h.noteOn(27, 0.8f); // ナチュラル
        h.noteOn(32, 0.8f); // 3 弦
        h.noteOn(79, 0.8f); // 5F
        std::vector<float> y;
        run(h, 0.8, &y);
        level[dipped] = rmsDb(y, 0.2, 0.7);
    }
    std::printf("    harmonic: %.1f dB, with the arm down %.1f dB\n", level[0], level[1]);
    check(level[1] > level[0] - 6.0, "harmonics ring with the arm down");

    // 標準の設定では、ホイールはこれまでどおりチョーキング（弾いた弦だけ）
    p.wheelIsArm = false;
    p.armRangeSemitones = 8.0f;
    p.arm = -0.5f; // つまみでも動く（半分で 3 弦が約 3.3 半音下がる）
    auto k = makeGuitar(p);
    k.noteOn(55, 0.8f);
    run(k, 0.3);
    check(cents(k.stringPitchRatio(3)) < -300.0, "Arm knob works without the wheel");
}

void testFingerNoise()
{
    std::printf("finger noise\n");
    // 同じ演奏を弦ノイズあり・なしで鳴らし、差 = 弦ノイズだけを取り出す
    const auto noiseOf = [](int first, int second, double gap, double from, double to) {
        std::vector<float> x[2];
        for (const int on : { 0, 1 }) {
            phis::GuitarParams p;
            p.fingerNoise = on ? 0.5f : 0.0f;
            auto g = makeGuitar(p);
            g.noteOn(first, 0.8f);
            run(g, 0.4, &x[on]);
            g.noteOff(first);
            run(g, gap, &x[on]);
            g.noteOn(second, 0.8f);
            run(g, 0.5, &x[on]);
        }
        for (std::size_t i = 0; i < x[0].size(); ++i)
            x[1][i] -= x[0][i];
        return rmsDb(x[1], from, to);
    };
    const double shift = noiseOf(43, 50 + 5, 0.05, 0.45, 0.60); // 6 弦 3F → 3 弦の開放（手は動かない）
    const double big = noiseOf(43, 73, 0.05, 0.45, 0.60);       // 6 弦 3F → 1 弦 9F
    const double late = noiseOf(43, 73, 0.8, 1.25, 1.40);       // 長く空いたら鳴らない
    const double lift = noiseOf(43, 73, 0.05, 0.40, 0.44);      // 指を離すときの小さな音
    std::printf("    shift %.0f dB, no shift %.0f dB, after a rest %.0f dB, lift %.0f dB\n", big, shift, late, lift);
    check(big > -70.0 && big < -30.0, "a position shift squeaks, quietly");
    check(shift < big - 20.0, "no squeak without a shift");
    check(late < big - 30.0, "no squeak after a rest");
    // バレーコードを 5F から 3F へ 2 フレットずらす（どちらの和音も人差し指が一番低いフレット）
    {
        std::vector<float> x[2];
        for (const int on : { 0, 1 }) {
            phis::GuitarParams p;
            p.fingerNoise = on ? 0.5f : 0.0f;
            auto g = makeGuitar(p);
            g.noteOn(29, 0.8f); // 根音は 6 弦
            for (const int root : { 45, 43 }) {
                for (const int n : { 0, 7, 12 })
                    g.noteOn(root + n, 0.7f);
                run(g, 0.4, &x[on]);
                for (const int n : { 0, 7, 12 })
                    g.noteOff(root + n);
                run(g, 0.05, &x[on]);
            }
        }
        for (std::size_t i = 0; i < x[0].size(); ++i)
            x[1][i] -= x[0][i];
        const double chord = rmsDb(x[1], 0.45, 0.55);
        std::printf("    chord moved by 2 frets: %.0f dB\n", chord);
        check(chord > lift, "barre chord moved by 2 frets squeaks");
    }
    check(lift < big && lift > -100.0, "lifting a finger is quieter");
}

// ラウドネス [dB]（K 特性をかけた 0.4 秒の平均。48kHz）
double loudness(const std::vector<float>& x, std::size_t from)
{
    double z[4] {}, sum = 0.0;
    const auto n = static_cast<std::size_t>(0.4 * 48000.0);
    for (std::size_t i = from; i < from + n; ++i) {
        const double in = x[i];
        const double a = 1.53512485958697 * in + z[0];
        z[0] = -2.69169618940638 * in + 1.69065929318241 * a + z[1];
        z[1] = 1.19839281085285 * in - 0.73248077421585 * a;
        const double b = a + z[2];
        z[2] = -2.0 * a + 1.99004745483398 * b + z[3];
        z[3] = a - 0.99007225036621 * b;
        sum += b * b;
    }
    return 10.0 * std::log10(sum / static_cast<double>(n) + 1e-20);
}

void testEvenLevel()
{
    std::printf("even level\n");
    const int open[6] = { 40, 45, 50, 55, 59, 64 };
    for (const float velocity : { 0.5f, 0.75f, 1.0f }) {
        double low = 1e9, high = -1e9, wobble = 0.0;
        for (int s = 0; s < 6; ++s) {
            for (const int fret : { 0, 3, 10 }) {
                phis::GuitarParams p;
                auto g = makeGuitar(p);
                g.noteOn(29 + s, 1.0f);
                double first = 1e9, last = -1e9;
                for (int i = 0; i < 3; ++i) { // 同じ音を同じ強さで弾き直す
                    std::vector<float> x;
                    g.noteOn(open[s] + fret, velocity);
                    run(g, 0.41, &x);
                    g.noteOff(open[s] + fret);
                    run(g, 0.5);
                    const double l = loudness(x, 0);
                    first = std::min(first, l);
                    last = std::max(last, l);
                }
                wobble = std::max(wobble, last - first);
                low = std::min(low, first);
                high = std::max(high, last);
            }
        }
        std::printf("    velocity %.2f: %.2f dB between notes, %.2f dB between repeats\n", static_cast<double>(velocity), high - low, wobble);
        check(high - low < 1.5, "all notes are equally loud");
        check(wobble <= 0.3, "repeating a note does not change its loudness");
    }

    // 奏法を変えても、音ごとの音量はそろう（1 = ブラッシング、3 = ナチュラルハーモニクス、4 = ピッキングハーモニクス）
    for (const int articulation : { 1, 3, 4 }) {
        double low = 1e9, high = -1e9, wobble = 0.0;
        for (int s = 0; s < 6; ++s) {
            for (const int fret : { 0, 7, 12 }) {
                phis::GuitarParams p;
                auto g = makeGuitar(p);
                g.noteOn(24 + articulation, 1.0f);
                g.noteOn(29 + s, 1.0f);
                const int note = open[s] + fret + (articulation == 3 ? 12 : 0); // 0・7・12 → 2・3・4 倍音
                double l[2];
                for (double& value : l) {
                    std::vector<float> x;
                    g.noteOn(note, 0.8f);
                    run(g, 0.41, &x);
                    g.noteOff(note);
                    run(g, 0.5);
                    value = loudness(x, 0);
                }
                wobble = std::max(wobble, std::abs(l[0] - l[1]));
                low = std::min({ low, l[0], l[1] });
                high = std::max({ high, l[0], l[1] });
            }
        }
        std::printf("    articulation %d: %.2f dB between notes, %.2f dB between repeats\n", articulation, high - low, wobble);
        check(high - low < 1.5, "all notes of the articulation are equally loud");
        check(wobble <= 0.3, "repeating it does not change its loudness");
    }
}

void testPeakLevel()
{
    std::printf("peak level at full velocity\n");
    // 測定で一番大きかった条件（ブリッジ PU、低いフレット）を、弦と奏法を変えて確かめる
    const int open[6] = { 40, 45, 50, 55, 59, 64 };
    for (const auto model : { phis::GuitarModel::strat, phis::GuitarModel::tele }) {
    phis::GuitarParams p;
    p.controls.model = model;
    p.controls.selector = 1;
    double worst = -200.0;
    for (const int articulation : { 0, 1, 4 }) { // 通常、ブラッシング、ピッキングハーモニクス
        for (int s = 0; s < 6; ++s) {
            for (const int fret : { 0, 1, 2 }) {
                auto g = makeGuitar(p);
                g.noteOn(24 + articulation, 1.0f);
                g.noteOn(29 + s, 1.0f);
                std::vector<float> x;
                for (int i = 0; i < 4; ++i) { // 連打（前の余韻に重なる）
                    g.noteOn(open[s] + fret, 1.0f);
                    run(g, 0.1, &x);
                }
                for (const float v : x)
                    worst = std::max(worst, 20.0 * std::log10(std::abs(v) * phis::Guitar::kOutputTrim + 1e-12));
            }
        }
    }
    std::printf("    loudest single note: %.1f dBFS\n", worst);
    check(worst < -0.1, "no single note exceeds -0.1 dBFS");
    check(worst > -6.0, "and the headroom is not wasted");
    }
}

// テレキャスター: ストラトと違う音で、音量はそろい、アームは効かない
void testTelecaster()
{
    std::printf("Telecaster\n");
    const int open[6] = { 40, 45, 50, 55, 59, 64 };
    phis::GuitarParams tele;
    tele.controls.model = phis::GuitarModel::tele;
    for (int selector = 1; selector <= 3; ++selector) {
        tele.controls.selector = selector;
        double low = 1e9, high = -1e9;
        for (int s = 0; s < 6; ++s)
            for (const int fret : { 0, 5, 12 }) {
                auto g = makeGuitar(tele);
                g.noteOn(29 + s, 1.0f);
                g.noteOn(open[s] + fret, 0.8f);
                std::vector<float> x;
                run(g, 0.41, &x);
                low = std::min(low, loudness(x, 0));
                high = std::max(high, loudness(x, 0));
            }
        std::printf("    selector %d: %.2f dB between notes\n", selector, high - low);
        check(high - low < 1.5, "all notes are equally loud");
    }

    // 最大の強さで連打しても、音量の揺れは 0.3dB 以下（フレットへの当たり方で一番揺れやすかった音）
    tele.controls.selector = 3;
    for (const auto& [string, fret] : { std::pair { 1, 6 }, std::pair { 3, 1 }, std::pair { 3, 8 }, std::pair { 4, 0 } }) {
        auto g = makeGuitar(tele);
        g.noteOn(29 + string, 1.0f);
        double low = 1e9, high = -1e9;
        for (int i = 0; i < 6; ++i) {
            std::vector<float> x;
            g.noteOn(open[string] + fret, 1.0f);
            run(g, 0.41, &x);
            low = std::min(low, loudness(x, 0));
            high = std::max(high, loudness(x, 0));
            g.noteOff(open[string] + fret);
            run(g, 0.2, nullptr);
        }
        std::printf("    string %d fret %d: %.2f dB between repeats\n", 6 - string, fret, high - low);
        check(high - low < 0.3, "repeats at full velocity are equally loud");
    }

    const auto play = [](const phis::GuitarParams& p, float wheel) {
        auto g = makeGuitar(p);
        g.pitchBend(1, wheel);
        g.noteOn(57, 0.8f);
        std::vector<float> x;
        run(g, 0.5, &x);
        return x;
    };
    tele.controls.selector = 1;
    const auto plain = play(tele, 0.0f);
    auto withArm = tele;
    withArm.arm = -1.0f;
    check(play(withArm, 0.0f) == plain, "the arm does nothing (fixed bridge)");
    withArm = tele;
    withArm.wheelIsArm = true;
    check(play(withArm, 1.0f) == play(tele, 1.0f), "the pitch wheel always bends");

    // 弾いている途中でギターを切り替えても、音が途切れたり跳ねたりしない
    phis::GuitarParams strat;
    strat.controls.selector = 1;
    auto g = makeGuitar(strat);
    g.noteOn(45, 0.8f);
    std::vector<float> x;
    run(g, 0.5, &x);
    g.setParams(tele);
    run(g, 0.5, &x);
    const auto peak = [&](double from, double to) {
        float m = 0.0f;
        for (auto i = static_cast<std::size_t>(from * kFs); i < static_cast<std::size_t>(to * kFs); ++i)
            m = std::max(m, std::abs(x[i]));
        return m;
    };
    check(peak(0.5, 0.52) < 1.5f * peak(0.4, 0.5) && peak(0.6, 0.7) > 0.3f * peak(0.4, 0.5), "switching guitars while playing is smooth");
}

int main()
{
    testTensionGlide();
    testBend();
    testLegato();
    testPalmMute();
    testChannelMode();
    testTouchHarmonics();
    testHum();
    testDeadNote();
    testDeadStrum();
    testChordStrings();
    testStringGroup();
    testPrepareAgain();
    testHardAttack();
    testSlide();
    testHarmonics();
    testStringKeyswitch();
    testArm();
    testEvenLevel();
    testPeakLevel();
    testTelecaster();
    testFingerNoise();
    std::printf("%s (%d failure%s)\n", failures == 0 ? "PASS" : "FAIL", failures, failures == 1 ? "" : "s");
    return failures == 0 ? 0 : 1;
}
