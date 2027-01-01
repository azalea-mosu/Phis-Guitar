#pragma once
// ============================================================================
// GuitarString: 弦 1 本のデジタル導波管（digital waveguide）モデル
//
// 1 つの「偏波（振動方向）」のループ:
//
//   励振 ──►(+)──────────────────────────────────┬──► 出力
//            ▲                                    │
//            │                          [遅延線 D]  5 次ラグランジュ補間で読む
//            │                                    │  （D は毎サンプル動かせる）
//         [損失]◄──────[分散 AP×16]◄──────────────┘
//
//   ループ 1 周の遅延 = D + 分散 + 損失フィルタの遅れ = 1 周期
//
// 音程は 16 サンプルごとに計算し直す（コントロールレート）:
//   周波数 = 押さえたフレットの音 × ベンド・ビブラート × (1 + 張力変化)
// その間は D を直線で動かすので、音程は滑らかに変わる。
//
// 弦は縦（指板に垂直）と横（指板に平行）の 2 方向に振動し、両者は周波数・減衰が
// わずかに違う。このループを 2 つ持ち、ピックアップは主に縦方向を拾う。
// ============================================================================

#include "DelayLine.h"
#include "Filters.h"

#include <array>
#include <cstdint>
#include <vector>

namespace phis {

struct PluckParams {
    float velocity = 0.8f;       // 0..1 (MIDI ベロシティ / 127)
    float pluckPosition = 0.13f; // ブリッジからの距離 / 弦長 (0..0.5)
    float brightness = 0.5f;     // 0..1 ピックの硬さ・アタックの明るさ
    float jitter = 1.0f;         // 弾くたびのばらつきの倍率。節の近くを弾くハーモニクスでは、わずかな位置の差で音量が変わるので 0 にする
    float noiseJitter = 1.0f;    // 励振に混ぜる小さな雑音のうち、弾くたびに変わる割合（残りは毎回同じ波形）
    bool presenceCut = false;    // 4〜6kHz の山を削るか（普通に弾いた音だけ。GuitarString.cpp の kPresenceHz の説明）
    float timingJitter = 1.0f;   // 弾く位置と押す時間のばらつきの倍率（jitter に掛ける）。どちらも 1 サンプル単位に丸められる
    float pushSec = 0.0015f;     // ピックが弦を押している時間 [秒]（実機の波形から）。0 = ゆっくり押してから離す
    float releaseSnap = 0.0f;    // 離す瞬間の鋭い山の高さ（押す力の最大値に対する倍率。Guitar.cpp の kReleaseSnap）
    float releaseSnapWidth = 1.0f; // 離す瞬間の山の幅の倍率（1 = kReleaseSnapSec。Guitar.cpp の kReleaseSnapWidth）
    float level = 1.0f;            // 弾く強さ（振れ幅）の倍率（Guitar.cpp の kFrettedPluckLevelDb）
    // ベロシティ 0.8 より強く弾いたときの変化（1.0 での値。Guitar.cpp の kHardShelfDb など）
    float hardShelfDb = 14.0f;     // 高域を持ち上げる量 [dB]
    float hardShelfHz = 1500.0f;   // 持ち上げ始める周波数 [Hz]
    float hardGain = 0.8f;         // 振れ幅（全体の音量）の倍率
    float hardShelfCurve = 1.0f;   // 0.8 → 1.0 の途中での高域の増え方（1 = 直線、2 = 最後のほうで急に増える）
    float burstDb = 0.0f;          // 弾いた瞬間だけ余分に大きく振れる量 [dB]（Guitar.cpp の kBurstDb）
    float tensionScale = 1.0f;     // 張力変化（弾いた直後の音程の上がり）の倍率
};

// ノートオフで指が弦に触れたまま浮くときの情報（ハーモニクスが残る）
struct ReleaseTouch {
    float touchFromBridge = 0.0f; // 指が触れる位置（ブリッジからの距離 / 止めた後に振動する長さ）。0 = 触れない
    float damping = 0.5f;         // 0..1 指が波を吸収する強さ（手のひらは指より強い）
    float openFrequency = 0.0f;   // 指がフレットから離れて鳴る開放弦の周波数。0 = 長さは変わらない
    float openInharmonicity = 0.0f;
};

// 弦の減衰特性
struct DecayParams {
    float sustainT60 = 12.0f;     // 6 弦開放の基音が -60dB になるまでの秒数
    float highFreqRatio = 0.042f; // 4kHz 付近の T60 = sustainT60 × この比
    // 巻弦の高域の追加の減衰（0 = プレーン弦）。巻線どうしの摩擦で高域が速く消える。
    // 8kHz での減衰の速さ 1/T60 [1/秒] に足す量（Damping が標準 0.28 のとき。Damping に比例して変わる）
    float woundHighLoss = 0.0f;
};

class GuitarString {
public:
    // 分散用オールパスの段数。段数が多いほど低い倍音のずれを正確に再現できる。
    // 1 段 ≒ 1 サンプル以上の遅延になるので、最高音 (約 1.5kHz) の周期に収まる数にする。
    // 6kHz までの倍音を合わせるために最大 32 段にした（16 段では 2.5kHz までが限界だった）。
    // 高い音では周期に収まらないので、音の高さに応じて減らす（setFret の dispersionStages_）。
    static constexpr int kDispersionStages = 32;
    // 音程を計算し直す間隔 [サンプル]
    static constexpr int kControlInterval = 16;
    // 横振動のピックアップ感度（縦 = 1）。縦と横のうなりの深さを決める（実機の開放弦の揺れ ±4dB 程度に合わせた）
    static constexpr float kHorizontalPickupWeight = 0.5f;

    void prepare(double sampleRate, float lowestFrequencyHz);
    void reset();

    // ピッキング。鳴っている弦を弾き直すときは、前の振動を 1/4 に弱めてから新しい振動を足す
    // （ピックが当たると前の振動はほぼ止まる）。
    // inharmonicity: 非調和性係数 B。n 倍音の周波数 = n·f·√(1+B·n²)
    void pluck(float frequencyHz, float inharmonicity, const PluckParams& params, std::uint32_t seed);

    // ハンマリング / プリング: 弾き直さずに押さえるフレットだけ変える。
    // strength: 指が弦を叩く・はじく強さ（小さな励振として足す）
    void legato(float frequencyHz, float inharmonicity, float strength, std::uint32_t seed);

    // スライド中に 1 フレット進む: 振動を続けたまま長さだけ変える。keep = 残す振動の割合（1 = 全部）
    void slideTo(float frequencyHz, float inharmonicity, float keep);
    // ハーモニクス: 弾いた直後の弦の 1 点に軽く触れる（pluck の直後に呼ぶ）。
    //   fromBridge: ブリッジからの距離 / 振動する長さ、strength: 0..1 吸収の強さ、seconds: 触れている時間
    void touchNode(float fromBridge, float strength, float seconds);
    // 指が弦の上をこする音。amp = 大きさ（弦の波と同じ単位）、centerHz = 音の中心の高さ。amp = 0 で止める
    void setScrape(float amp, float centerHz);

    // ノートオフ: 左手を浮かせて弦をミュートする。
    // 指が振動中の弦に触れる接触音と、手が弦を押さえる「トン」も出す（muteNoise = 0 で無効）
    void release(float muteNoise = 1.0f, const ReleaseTouch& touch = {});
    bool isReleased() const { return released_; }

    void setDecay(const DecayParams& decay);
    void setPalmMute(float amount);             // 0..1
    // 押弦したときの指とフレットでの損失（開放弦はすべて 0）。pluck / legato の前に呼ぶ
    struct FrettedLoss {
        float extraRate = 0.0f;      // どの周波数にも足す減衰の速さ [1/T60 に足す値, 1/秒]（縦・横とも）
        float highDbPerPass = 0.0f;  // 縦の振動が高域（2.5kHz）で 1 周ごとに余分に失う量 [dB]
        float verticalMidRate = 0.0f; // 縦の振動だけ、中域より上に足す減衰の速さ [1/秒]
        float verticalMidCornerHz = 700.0f; // それが効き始める周波数 [Hz]
        float horizontalLpHz = 0.0f; // 横の振動に入る励振のローパス [Hz]（0 = なし）
        float horizontalMidRate = 0.0f;       // 横の振動だけ、中域より上に足す減衰の速さ [1/秒]
        float horizontalMidCornerHz = 700.0f; // それが効き始める周波数 [Hz]
        float horizontalHighDbPerPass = 0.0f; // 横の振動が 8kHz で 1 周ごとに余分に失う量 [dB]（プレーン弦）
    };
    void setFrettedLoss(const FrettedLoss& loss) { fretted_ = loss; }
    // ブラッシング: 左手の指が弦に軽く触れたまま（フレットには押し付けない）弾く。pluck の前に呼ぶ。
    // openHz: 開放弦の高さ。指の先（ナット側）の弦の長さを知るのに使う
    // impedance: 弦の動かしにくさ（6 弦 = 1）。同じ指でも、軽い弦から見るほど固い
    void setDead(bool dead, float openHz = 0.0f, float impedance = 1.0f)
    {
        dead_ = dead;
        openHz_ = openHz;
        impedance_ = impedance;
    }
    bool isDead() const { return dead_; }
    // フレットへの当たり（縦の振動だけ）。押さえたフレットよりブリッジ側のフレットの位置と、そこでの隙間。
    //   beta: ブリッジからの距離 / 振動する長さ（0..1）、gap: 隙間 [ループの波を積分した単位]
    // 弦がフレットより下へ沈もうとしたら、その点で弦を止める（跳ね返らない衝突なので必ずエネルギーが減る）。
    void setListenRatio(float a, float b) { listenRatio_[0] = a; listenRatio_[1] = b; } // 鳴らしているピックアップの位置（音量の埋め合わせに使う）
    void setHeardHighBoost(float boost) { heardHighBoost_ = boost; } // その音量を比べるとき、1.5kHz より上をどれだけ重く数えるか
    static constexpr int kMaxFretContacts = 8;
    void setFretContacts(const float* beta, const float* gap, int count);
    void setTensionModulation(float coefficient); // 張力変化: Δf/f = 係数 × (波の二乗平均)
    void setPitchOffsetCents(float cents) { pitchOffsetCents_ = cents; } // ベンド + ビブラート
    // 支え方フィルタで使う実測の表（0 = 6 弦 … 5 = 1 弦。範囲外なら全体の傾向だけ）
    void setSupportProfile(int stringIndex) { profile_ = stringIndex; }

    float process(); // 1 サンプル進めて出力を返す（ブリッジ側から見た弦の波）

    // ---- ブリッジを通した弦どうしのつながり（Guitar が使う）----
    // 縦の振動がブリッジに来た波（直前の process の値）。ブリッジを押す力はこれ × 弦のインピーダンス
    float bridgeWave() const { return lastVertical_; }
    // ブリッジが動いた分、弦に送り出される波。次の process で縦のループに足す
    void addBridgeInput(float u) { bridgeIn_ += u; }
    // 止まっている弦を、何も弾かずに「自由に振動できる開放弦」として動かし始める（共鳴用）
    void wakeFree(float frequencyHz, float inharmonicity);

    // 弦の波とは別に、ピックアップの位置で弦が動く速度（ミュートの「トン」）。process() の後に読む
    float directVelocity() const { return thump_; }

    // delay サンプル前の出力（ピックアップ位置の計算用, delay >= 2）
    float tap(float delay) const { return history_.readCubic(delay); }

    bool isActive() const { return active_; }
    float baseFrequency() const { return frequency_; }
    // ベンドや張力変化を含めた、いまの周期 [サンプル]
    float currentPeriod() const { return currentPeriod_; }

    // テスト・解析用
    float dispersionCoefficient() const { return pol_[0].dispersion[0].a; }
    float currentPitchRatio() const { return currentRatio_; }
    float loopDelaySamples() const { return pol_[0].loopDelay; } // 遅延線の部分の長さ（残りはフィルタの遅れ）

private:
    // 1 つの振動方向ぶんのループ
    struct Polarization {
        DelayLine delay;
        float loopDelay = 100.0f; // 遅延線を読む位置 [サンプル, 小数]
        float loopDelayStep = 0.0f; // 1 サンプルごとの変化量（直線補間）
        std::array<FirstOrderAllpass, kDispersionStages> dispersion;
        int dispersionStages = kDispersionStages; // そのうち実際に通す段数
        LossFilter loss;
        // 損失フィルタの係数は目標値へ約 2ms かけて近づける。
        // 1 サンプルで切り替えると弦の振幅が段差状に変わり、「プチッ」というクリックになる。
        LossFilter::Coefficients lossTarget { 1.0, 0.0, 0.0 };
        float coefSmooth = 0.01f;
        // 弦に軽く触れた指・手のひら（櫛形フィルタで表す。touchM = 0 なら触れていない）
        std::size_t touchM = 0;
        bool bursting = false;
        float burstLoss[2] { 0.0f, 0.0f }; // 1 周ごとに余分に失う割合 [低い成分, 高い成分]
        float burstLow = 0.0f, burstCoef = 0.0f;
        float touchG = 0.0f;

        // 弦の支え方フィルタ（横だけで使う）。倍音ごとに音程を少しずつずらすオールパス
        //   H(z) = (z^-K + Σ c_j z^-(K - k_j)) / (1 + Σ c_j z^-k_j)
        // 分母を D(z) とすると、分子は z^-K D(1/z) なので |H| = 1（音量は変えない）。
        // 係数がとても小さいので、位相は「K サンプルの遅れ + 2 Σ c_j sin(k_j ω)」になる。設計は GuitarString.cpp の designSupport
        static constexpr int kMaxSupportTaps = 48;
        int supportCount = 0;
        int supportOrder = 0; // K
        int supportTap[kMaxSupportTaps] {};
        float supportCoef[kMaxSupportTaps] {};
        DelayLine supportX, supportY; // 入力と出力の履歴
        float processSupport(float x)
        {
            const auto K = static_cast<std::size_t>(supportOrder);
            float y = K > 0 ? supportX.readInt(K) : x;
            for (int j = 0; j < supportCount; ++j) {
                const auto k = static_cast<std::size_t>(supportTap[j]);
                const float xk = (k == K) ? x : supportX.readInt(K - k);
                y += supportCoef[j] * (xk - supportY.readInt(k));
            }
            supportX.write(x);
            supportY.write(y);
            return y;
        }

        // 巻弦の高域だけを削る 3 タップの FIR  y = h·x[n] + (1-2h)·x[n-1] + h·x[n-2]。
        // 左右対称なので位相が直線（どの周波数も 1 サンプル遅れ）で、音程の計算が簡単。
        // 削る量は 2h(1 - cos ω) で、周波数の 2 乗くらいで増える（4kHz 以下ではほとんど効かない）。
        float hfH = 0.0f, hfX1 = 0.0f, hfX2 = 0.0f;

        // 開放弦のとき、ネックの共振（デッドスポット）で 220Hz 付近だけ余分に失う分（ピーキングフィルタ、ゲインは 1 よりわずかに小さい）
        // 設計は GuitarString.cpp の kDeadSpotHz の説明
        bool useDeadSpot = false;
        float dsB0 = 1.0f, dsB1 = 0.0f, dsB2 = 0.0f, dsA1 = 0.0f, dsA2 = 0.0f;
        float dsX1 = 0.0f, dsX2 = 0.0f, dsY1 = 0.0f, dsY2 = 0.0f;

        // ---- ブラッシング: 開放弦に軽く触れている 2 本の指 ----
        // ブリッジ側から来た波は、指で一部が跳ね返り、一部は吸われ、残りは通り抜けてナット側へ行く。
        // 通り抜けた波は 2 本目の指やナットで跳ね返って戻ってくる。その行き来を遅延線で計算する。
        //
        // 指 = 柔らかいばね（抵抗 + ばね）。触れた点の速度 v は、両側から来る波の和 a から
        //     v = W(s)·a,   W(s) = s / ((1 + R)·s + K)
        // で決まり（R, K は弦のインピーダンスの 2 倍を 1 とした値）、来た波 a に対して v - a が跳ね返る。
        // ゆっくりした振動ではばねが勝って v ≈ 0（固い端のように跳ね返る）、速い振動ほど通り抜けて吸われる。
        struct Finger {
            float b = 0.0f, a = 0.0f; // W(s) を双一次変換した 1 次フィルタの係数
            float x1 = 0.0f, y1 = 0.0f;
            float velocity(float in)
            {
                const float y = b * (in - x1) - a * y1;
                x1 = in;
                y1 = y;
                return y;
            }
        };
        bool fingersOn = false;
        std::size_t fingerGap = 0;  // 2 本の指の間を波が渡る時間 [サンプル]。0 = 指は 1 本
        std::size_t nutTrip = 2;    // ナット側の指からナットまでの往復 [サンプル]
        Finger finger1, finger2;    // 1 = ブリッジ側（指示されたフレット）、2 = ナット側
        DelayLine toNut, toBridge, beyond; // 指と指の間（それぞれの向き）、指とナットの間
        float reflectFromFingers(float fromBridge)
        {
            constexpr float kNut = -0.98f; // ナットは固い端: 反転して、ほとんどそのまま戻る
            const float fromNut = kNut * beyond.readInt(nutTrip);
            if (fingerGap == 0) {
                const float v = finger1.velocity(fromBridge + fromNut);
                beyond.write(v - fromNut);
                return fromBridge - v;
            }
            const float back = toBridge.readInt(fingerGap);
            const float across = toNut.readInt(fingerGap);
            const float v1 = finger1.velocity(fromBridge + back);
            const float v2 = finger2.velocity(across + fromNut);
            toNut.write(v1 - back);
            toBridge.write(v2 - across);
            beyond.write(v2 - fromNut);
            // ループの遅延線は「固い端で反転して戻った波」を正とするので、跳ね返る波 v1 - fromBridge の符号を変えて返す
            return fromBridge - v1;
        }

        float detuneHz = 0.0f; // 押さえた音からのずれ（縦と横の違い）
        float t60Scale = 1.0f; // この偏波の減衰時間の倍率

        void resetState();
        void scaleState(float k);
        float process(float input)
        {
            float x = delay.readLagrange9(loopDelay);
            loopDelay += loopDelayStep;
            for (int i = 0; i < dispersionStages; ++i)
                x = dispersion[static_cast<std::size_t>(i)].process(x);
            loss.b0 += coefSmooth * (static_cast<float>(lossTarget.b0) - loss.b0);
            loss.b1 += coefSmooth * (static_cast<float>(lossTarget.b1) - loss.b1);
            loss.a += coefSmooth * (static_cast<float>(lossTarget.a) - loss.a);
            x = loss.process(x);
            {
                const float y = hfH * (x + hfX2) + (1.0f - 2.0f * hfH) * hfX1;
                hfX2 = hfX1;
                hfX1 = x;
                x = y;
            }
            if (useDeadSpot) {
                const float y = dsB0 * x + dsB1 * dsX1 + dsB2 * dsX2 - dsA1 * dsY1 - dsA2 * dsY2;
                dsX2 = dsX1; dsX1 = x; dsY2 = dsY1; dsY1 = y;
                x = y;
            }
            if (supportCount > 0)
                x = processSupport(x);
            if (fingersOn)
                x = reflectFromFingers(x);
            if (touchM > 0) // M サンプル前（触れた点から近い端までの往復ぶん）の波と混ぜる
                x = (1.0f - 0.5f * touchG) * x + 0.5f * touchG * delay.readInt(touchM);
            if (bursting) { // 強く弾いた直後の余分な振れを失う（GuitarString::burst_ の説明）
                burstLow += burstCoef * (x - burstLow); // 1 次ローパスで低い成分を取り出し、残りを高い成分とする
                x = burstLow / (1.0f + burstLoss[0]) + (x - burstLow) / (1.0f + burstLoss[1]);
            }
            const float out = x + input;
            delay.write(out);
            return out;
        }
    };

    void buildExcitation(float period, const PluckParams& p);
    void setFret(float frequencyHz, float inharmonicity, bool immediateLoss = true); // 分散と損失を設計し直す
    void configureLoss(Polarization& pol, bool immediate = false);
    void placeFingers(); // ブラッシングの 2 本の指の位置と硬さを、ループに反映する
    void placeTouch(); // touchFromBridge_ と touchStrength_ を、ループの中の櫛形フィルタに反映する
    void updatePitch(bool immediate); // コントロールレートの音程計算
    void designSupport(); // 縦と横の音程の差（支え方フィルタと音程のずらし）を設計する

    double sampleRate_ = 48000.0;
    std::array<Polarization, 2> pol_; // [0] = 縦, [1] = 横
    // ---- フレットに当たったときの音量の埋め合わせ ----
    // 当たると音色が変わるだけでなく、音量まで最大 8dB 下がる音があり、しかもどの音で起きるかがまだらだった
    // （ベロシティを 0.02 上げると 5dB 小さくなる、など）。音量はベロシティで決めたいので、
    // 最初に当たった瞬間に縦のループを複製して「当たらなかった弦」も計算し、音量だけをそれに合わせる。
    Polarization shadow_;
    DelayLine heard_, shadowHeard_; // 埋め合わせる前の出力の履歴（ピックアップの位置で拾う音を作るため）
    float listenRatio_[2] { 0.25f, 0.25f }; // 音量を比べる位置（ブリッジからの距離 / 振動する長さ）。2 つ使うセレクターもある
    bool shadowOn_ = false;
    float heardHighBoost_ = 1.5f;
    float heardLp_ = 0.0f, shadowLp_ = 0.0f, heardCoef_ = 0.3f; // 高域を重めに数える（耳の感度に近づける）
    float powerSmooth_ = 0.001f;
    float power_ = 0.0f, shadowPower_ = 0.0f; // 音量（2 乗平均）
    float contactMakeup_ = 1.0f, makeupBase_ = 1.0f;
    void startShadow();
    void followShadow(); // 複製したループに、音程と損失の変化を写す
    // ---- 強く弾いた直後だけの大きな振れ ----
    // 励振を burstDb だけ大きくし、増やした分を、ループの損失で少しずつ失わせる。
    // burst_ は「1 サンプルあたりに失う量（自然対数）」で、指数関数で減っていく。全部足すとちょうど増やした量になるので、
    // 余韻の大きさは変わらない。1 周に 1 回かかる損失なので、使うときは周期（サンプル数）を掛ける。
    // [0] = 低い成分（大きく増えて速く減る）、[1] = 高い成分（少し増えてゆっくり減る）
    float burst_[2] { 0.0f, 0.0f }, burstDecay_[2] { 0.0f, 0.0f };
    void startBurst(float db);
    void updateBurst();
    float tensionScale_ = 1.0f; // 弾いたときの PluckParams::tensionScale（ハンマリングでも引き継ぐ）
    float polGain_[2] { 1.0f, 0.0f }; // 励振の振り分け
    float pickupWeight_[2] { 1.0f, kHorizontalPickupWeight }; // ピックアップの感度（磁石へ向かう縦方向が主）

    DelayLine history_; // 出力の履歴（ピックアップが弦の別の場所を見るため）

    std::vector<float> excitation_;
    std::vector<float> scrape_; // 巻弦の擦れノイズ（prepare で確保）
    std::vector<float> holdPart_; // 励振のうちピックの保持が作る分（prepare で確保）
    std::size_t excitationLength_ = 0;
    std::size_t excitationPos_ = 0;

    float frequency_ = 110.0f; // 押さえたフレットの音
    float inharmonicity_ = 0.0f;
    int profile_ = -1; // 支え方の実測の表の番号
    float supportScale_ = 1.0f;     // 弾くたびのばらつき
    float dispersionA_ = 0.0f;
    int dispersionStages_ = kDispersionStages; // 使う分散オールパスの段数（高い音ほど少ない）
    float maxLoopDelay_ = 1000.0f;

    // 音程の動き
    float pitchOffsetCents_ = 0.0f;
    float tensionCoefficient_ = 0.0f;
    float meanSquare_ = 0.0f;     // 波の二乗平均（張力変化の元）
    float meanSquareCoeff_ = 0.01f;
    float tensionShare_ = 1.0f; // 振動のエネルギーのうち、弦を伸ばす分として数える割合（強く弾いたときだけ 1 より小さい）
    float currentRatio_ = 1.0f;
    float currentPeriod_ = 100.0f;
    int controlCounter_ = 0;

    DecayParams decay_;
    float palmMute_ = 0.0f;
    float impedance_ = 1.0f;      // 弦のインピーダンス（6 弦 = 1。ブラッシングのときだけ使う）
    float openHz_ = 0.0f;         // 開放弦の高さ（ブラッシングのときだけ使う）
    bool dead_ = false; // 左手の指が弦に触れている（ブラッシング）
    FrettedLoss fretted_;
    struct FretContact {
        float beta = 0.0f;
        float gap = 0.0f;
        float y = 0.0f; // その点の変位（フレットへ近づく向きが正）
    };
    std::array<FretContact, kMaxFretContacts> contacts_ {};
    int numContacts_ = 0;
    float contactStiffness_ = 0.1f; // めり込んだ量のうち、1 サンプルで押し戻す割合
    float contactLeak_ = 0.9993f; // 変位を求める積分のもれ（ゆっくりしたずれを逃がす）
    void applyFretContacts();
    float horizontalLpCoef_ = 1.0f; // 横の励振のローパス（1 = 素通し）
    float horizontalLpState_ = 0.0f;
    bool released_ = false;
    bool active_ = false;

    // ミュートのノイズ（release で作り、process で少しずつ使う）
    std::vector<float> muteTick_;   // 接触音: 弦に入れる短いノイズ
    std::vector<float> muteThump_;  // 「トン」: ピックアップでの速度に直接足す
    std::size_t muteTickLength_ = 0, muteTickPos_ = 0;
    std::size_t muteThumpLength_ = 0, muteThumpPos_ = 0;
    float thump_ = 0.0f;

    // 指が軽く触れている点（ダンパー）。触れた点が節になる倍音だけが残る
    bool touchActive_ = false;
    float touchFromBridge_ = 0.0f;
    float touchStrength_ = 0.0f;  // 0..1 指が波を吸収する強さ
    int touchRemaining_ = 0;      // 指が完全に弦を止めるまでのサンプル数

    // 指が弦をこする音（ノイズをバンドパスに通して縦の振動に入れる）
    float scrapeAmp_ = 0.0f, scrapeAmpTarget_ = 0.0f;
    float scrapeF_ = 0.1f;                    // 中心の高さ（状態変数フィルタの係数）
    float scrapeLow_ = 0.0f, scrapeBand_ = 0.0f; // フィルタの状態

    float envelope_ = 0.0f;
    float envelopeDecay_ = 0.999f;
    float lastVertical_ = 0.0f; // 縦のループの直前の出力（ブリッジに来た波）
    float bridgeIn_ = 0.0f;     // 次のサンプルで足すブリッジからの波
    float bridgeEnv_ = 0.0f;    // ブリッジからの波の大きさ（これがあるうちは止めない）
    std::uint32_t rng_ = 1;
};

// 分散オールパスの係数を決める（GuitarString の外でも試せるよう公開）。
//   maxDelayAtF0: 基音での分散部の遅延の上限（ループ長に収まるように）
double designDispersion(double f0, double inharmonicity, double sampleRate, int stages, double maxDelayAtF0);

} // namespace phis
