#include "GuitarString.h"

#include <algorithm>
#include <cmath>

namespace phis {

namespace {

constexpr double kPi = 3.14159265358979323846;

// 横方向の振動は縦方向とわずかに周波数が違い、長く響く。
// ブリッジやナットの支え方が方向によって違うために起きる現象で、
// 2 つが重なることで、うなりや「二段階の減衰」が生まれる。
//
// 自分のストラトの開放弦を測ると、うなりの速さは弦にも倍音の番号にもほとんどよらず 0.15〜0.4Hz だった。
// 音程の比率でずらすだけ（n 倍音のずれ = n × 差）だと、高い倍音ほどうなりが速くなりすぎる。
// そこで 2 つを組み合わせる:
//   1) 音程の比率のずれ（小さめ）           : n 倍音で  n × split
//   2) 横のループに入れる「低域ほどずらす」フィルタ: n 倍音で  kModeShiftHz / n
// 合計  n·split + K/n  は n = 1〜12 でほぼ 0.15〜0.35Hz に収まる。
constexpr float kPolarizationSplitHz = 0.02f;
constexpr float kPolarizationSplitRatio = 0.00006f;
constexpr float kModeShiftHz = 0.3f;
constexpr float kHorizontalT60Scale = 1.3f;

// ミュート（ノートオフ）時の減衰時間
constexpr float kReleaseT60 = 0.10f;
constexpr float kReleaseT60High = 0.03f;

// パームミュート（右手の側面をブリッジ付近に当てた状態）の減衰時間
constexpr float kPalmMuteT60 = 0.35f;
constexpr float kPalmMuteT60High = 0.04f;

// 弾き直したとき、前の振動をどれだけ残すか
constexpr float kRepluckRemain = 0.25f;

// ベンドでどこまで音程を上げられるか（分散フィルタの遅延の予算を決める）
constexpr float kMaxBendUpRatio = 1.19f; // 3 半音
// ミュートのノイズ（実機の録音で、止める直前の音の大きさに対して測った値に合わせた）
constexpr float kMuteTickSec = 0.004f;   // 接触音の長さ
constexpr float kMuteThumpSec = 0.035f;  // 「トン」の長さ（約 30Hz の 1 周期）
constexpr float kMuteTickGain = 0.03f;   // 弦の振幅（RMS）に対する倍率
constexpr float kMuteThumpGain = 0.5f;

// 指が触れたまま浮くとき（ハーモニクスが残る）
constexpr float kTouchSec = 0.25f;        // 指が触れている時間。その後は完全に止める
constexpr float kTouchReleaseT60 = 0.5f;  // 触れている間のループ全体の減衰（主な減衰は指が担う）
constexpr float kTouchReleaseT60High = 0.15f;

// ピックの励振ローパスの最低遮断周波数（Brightness 0、ベロシティ 0 のとき）
constexpr float kPickCutoffBaseHz = 330.0f;
constexpr float kPickSnapHz = 1000.0f; // ピックの「はじき」で倍音が平らになり始める周波数（実機の開放弦から）

float nextNoise(std::uint32_t& state)
{
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return static_cast<float>(state) * (2.0f / 4294967295.0f) - 1.0f;
}

} // namespace

// ============================================================================
// 分散オールパスの設計
//
// 硬さのある弦では n 倍音が n·f より少し高くなる:  f_n = n·f_ideal·√(1+B·n²)
// ループの条件「ω_n × (ループの位相遅延) = 2πn」から、
// n 倍音でのループ遅延は  τ(ω_n) = fs·n / f_n  [サンプル] であってほしい。
// 遅延線の長さ N は基音に合わせて後で決めるので、ここでは
// 「基音との遅延の差」の形が合うように係数 a を探す（最小二乗）。
// 探し方は黄金分割探索: 区間を黄金比で縮めていく、微分不要の 1 変数最小化。
// ============================================================================
double designDispersion(double f0, double B, double fs, int stages, double maxDelayAtF0)
{
    if (B <= 0.0 || stages <= 0)
        return 0.0;

    const double fIdeal = f0 / std::sqrt(1.0 + B);
    // 合わせ込む帯域。1 次オールパスの縦続では広い帯域を同時には合わせられないので、
    // 音程感に効く低〜中域の倍音を優先する（高音は最低でも 4.5 倍音までは含める）。
    const double fLimit = std::min(0.4 * fs, std::max(2500.0, 4.5 * f0));

    // 合わせ込みに使う倍音を列挙
    constexpr int kMaxPartials = 40;
    double w[kMaxPartials];
    double desired[kMaxPartials];
    int K = 0;
    for (int n = 1; n <= kMaxPartials; ++n) {
        const double fn = n * fIdeal * std::sqrt(1.0 + B * n * n);
        if (fn >= fLimit)
            break;
        w[K] = 2.0 * kPi * fn / fs;
        desired[K] = fs * n / fn;
        ++K;
    }
    if (K < 3)
        return 0.0;

    const double M = static_cast<double>(stages);
    auto delayAt = [&](double a, double omega) { return M * FirstOrderAllpass::phaseDelay(a, omega); };

    // 誤差関数: 各倍音について「基音との遅延差」の (実際 - 目標)² の合計
    auto error = [&](double a) {
        const double base = delayAt(a, w[0]);
        double e = 0.0;
        for (int k = 1; k < K; ++k) {
            const double diff = (delayAt(a, w[k]) - base) - (desired[k] - desired[0]);
            // ループ遅延の誤差 diff [サンプル] は、どの倍音でも「diff / 周期」の割合で
            // 周波数の誤差になる。低い倍音ほど聴感上重要なので 1/n で重みを付ける。
            const double n = static_cast<double>(k + 1);
            e += diff * diff / n;
        }
        return e;
    };

    // a を負に大きくするほど基音での遅延が増える。ループ長に収まる範囲に制限する。
    double lo = -0.95;
    double hi = 0.0;
    if (delayAt(0.0, w[0]) > maxDelayAtF0)
        return 0.0;
    if (delayAt(lo, w[0]) > maxDelayAtF0) {
        double tooMuch = lo, ok = 0.0;
        for (int i = 0; i < 40; ++i) { // 二分探索で境界を求める
            const double mid = 0.5 * (tooMuch + ok);
            (delayAt(mid, w[0]) > maxDelayAtF0 ? tooMuch : ok) = mid;
        }
        lo = ok;
    }

    // 黄金分割探索
    const double invPhi = (std::sqrt(5.0) - 1.0) / 2.0; // 0.618...
    double x1 = hi - invPhi * (hi - lo);
    double x2 = lo + invPhi * (hi - lo);
    double e1 = error(x1), e2 = error(x2);
    for (int i = 0; i < 40; ++i) {
        if (e1 < e2) { // 最小値は [lo, x2] にある
            hi = x2;
            x2 = x1;
            e2 = e1;
            x1 = hi - invPhi * (hi - lo);
            e1 = error(x1);
        } else { // 最小値は [x1, hi] にある
            lo = x1;
            x1 = x2;
            e1 = e2;
            x2 = lo + invPhi * (hi - lo);
            e2 = error(x2);
        }
    }
    return 0.5 * (lo + hi);
}

// ============================================================================

void GuitarString::Polarization::resetState()
{
    delay.clear();
    for (auto& ap : dispersion)
        ap.reset();
    loss.reset();
    modeShift.reset();
}

void GuitarString::Polarization::scaleState(float k)
{
    // 線形なシステムなので、状態（遅延線とフィルタの内部値）を全部 k 倍すれば、
    // この先の振動もそのまま k 倍になる
    delay.scale(k);
    for (auto& ap : dispersion) {
        ap.x1 *= k;
        ap.y1 *= k;
    }
    loss.x1 *= k;
    loss.y1 *= k;
    modeShift.x1 *= k;
    modeShift.y1 *= k;
}

void GuitarString::prepare(double sampleRate, float lowestFrequencyHz)
{
    sampleRate_ = sampleRate;
    // 最低音をさらに少し下げても（将来のアーム・ダウンチューニング）収まるよう余裕を持たせる
    const auto maxPeriod = static_cast<std::size_t>(sampleRate / lowestFrequencyHz) + 16;
    for (auto& pol : pol_) {
        pol.delay.allocate(maxPeriod);
        pol.coefSmooth = static_cast<float>(1.0 - std::exp(-1.0 / (0.002 * sampleRate))); // 時定数 2ms
    }
    maxLoopDelay_ = static_cast<float>(maxPeriod) - 8.0f;
    history_.allocate(maxPeriod + 4);
    excitation_.assign(maxPeriod, 0.0f);
    // 実時間処理中に確保しないよう、ここで最大の長さを取っておく
    muteTick_.assign(static_cast<std::size_t>(kMuteTickSec * sampleRate) + 1, 0.0f);
    muteThump_.assign(static_cast<std::size_t>(kMuteThumpSec * sampleRate) + 1, 0.0f);
    envelopeDecay_ = std::exp(-1.0f / (0.05f * static_cast<float>(sampleRate)));
    reset();
}

void GuitarString::reset()
{
    for (auto& pol : pol_)
        pol.resetState();
    history_.clear();
    excitationPos_ = excitationLength_ = 0;
    muteTickPos_ = muteTickLength_ = 0;
    muteThumpPos_ = muteThumpLength_ = 0;
    thump_ = 0.0f;
    touchActive_ = false;
    for (auto& pol : pol_)
        pol.touchM = 0;
    envelope_ = 0.0f;
    meanSquare_ = 0.0f;
    active_ = false;
}

void GuitarString::configureLoss(Polarization& pol, bool immediate)
{
    const double fs = sampleRate_;
    const double f = frequency_ + pol.detuneHz;
    const double w0 = 2.0 * kPi * f / fs;

    // ---- 減衰時間（T60）を決める ----
    // 実機（ストラト開放弦、ネック PU で減衰しきるまで）の測定では、減衰の速さ 1/T60 は
    // 弦の太さによらず、ほぼ周波数だけで決まっていた:
    //     1/T60(f) ≈ 1/T_sus + k · f^0.7
    // そこで「低域の T60（Sustain）」と「4kHz の T60（Damping）」の 2 つからこのカーブを決め、
    // 基音・中域・4kHz の 3 点でループの減衰フィルタを合わせる。
    // Sustain = 6 弦開放の基音 (82.41Hz) の T60、Damping から決まる値 = 4kHz の T60。
    const double fs4k = std::min(4000.0, 0.4 * fs);
    const double r82 = 1.0 / (decay_.sustainT60 * pol.t60Scale);
    const double r4k = std::max(r82, 1.0 / (decay_.sustainT60 * decay_.highFreqRatio * pol.t60Scale));
    const double p82 = std::pow(82.41, 0.7);
    auto rate = [&](double hz) { // 減衰の速さ 1/T60 [1/秒]
        return std::max(0.5 * r82, r82 + (r4k - r82) * (std::pow(hz, 0.7) - p82) / (std::pow(fs4k, 0.7) - p82));
    };
    double t60Low = 1.0 / rate(f);   // この弦の基音の T60
    double t60High = 1.0 / rate(fs4k);
    bool fixedCurve = false; // ミュート中などは 2 点（低域・高域）だけで決める

    // パームミュート: 通常の値とミュート時の値を「対数的に」混ぜる（効き方が自然になる）
    if (palmMute_ > 0.0f) {
        const double m = palmMute_;
        t60Low = std::pow(t60Low, 1.0 - m) * std::pow(static_cast<double>(kPalmMuteT60), m);
        t60High = std::pow(t60High, 1.0 - m) * std::pow(static_cast<double>(kPalmMuteT60High), m);
        t60High = std::min(t60High, t60Low);
        fixedCurve = true;
    }
    if (released_ && touchActive_) {
        t60Low = std::min(t60Low, static_cast<double>(kTouchReleaseT60));
        t60High = std::min(t60High, static_cast<double>(kTouchReleaseT60High));
        fixedCurve = true;
    } else if (released_) {
        t60Low = std::min(t60Low, static_cast<double>(kReleaseT60));
        t60High = std::min(t60High, static_cast<double>(kReleaseT60High));
        fixedCurve = true;
    }

    // 高域側の基準周波数（4kHz、ただし基音より十分上かつナイキスト未満）
    double w1 = 2.0 * kPi * fs4k / fs;
    if (w1 < 1.5 * w0)
        w1 = std::min(2.0 * w0, 0.9 * kPi);

    // T60 秒で -60dB → 1 周 (1/f 秒) あたりの倍率は 10^(-3 / (f·T60))
    auto perPeriod = [&](double t60) { return std::pow(10.0, -3.0 / (f * t60)); };
    LossFilter::Coefficients c;
    const double fw1 = w1 * fs / (2.0 * kPi);
    if (fixedCurve || fw1 <= 2.0 * f) {
        c = LossFilter::design2(w0, perPeriod(t60Low), w1, perPeriod(t60High));
    } else {
        // 基音・中間（対数で真ん中）・4kHz の 3 点で、上の rate() のカーブに合わせる
        const double fMid = std::sqrt(f * fw1);
        const double w[3] { w0, 2.0 * kPi * fMid / fs, w1 };
        const double g[3] { perPeriod(1.0 / rate(f)), perPeriod(1.0 / rate(fMid)), perPeriod(1.0 / rate(fw1)) };
        c = LossFilter::design(w, g);
    }
    pol.lossTarget = c;
    if (immediate) { // 新しい音を弾いたとき（フレットが変わったとき）は、すぐに切り替える
        pol.loss.b0 = static_cast<float>(c.b0);
        pol.loss.b1 = static_cast<float>(c.b1);
        pol.loss.a = static_cast<float>(c.a);
    }
}

void GuitarString::updatePitch(bool immediate)
{
    // ---- 張力変化（tension modulation）----
    // 弦が大きく振れると弦が伸びて張力が上がり、音程が上がる。
    // 伸びは弦の傾きの二乗平均に比例し、傾き = 速度 / 波の速さ なので、
    // ループを回っている波の二乗平均で表せる（弦ごとの物理定数は係数に含めてある）。
    const float tension = tensionCoefficient_ * meanSquare_;
    currentRatio_ = std::exp2(pitchOffsetCents_ / 1200.0f) * (1.0f + tension);

    const double fs = sampleRate_;
    for (auto& pol : pol_) {
        const double f = (frequency_ + pol.detuneHz) * currentRatio_;
        const double w = 2.0 * kPi * f / fs;
        // ループ 1 周 = 周期。フィルタの遅れ（現在の周波数での値）を引いた残りを遅延線で作る
        const double filterDelay = kDispersionStages * FirstOrderAllpass::phaseDelay(dispersionA_, w)
                                 + LossFilter::phaseDelay(pol.lossTarget, w);
        const auto target = static_cast<float>(std::clamp(fs / f - filterDelay, 3.0, static_cast<double>(maxLoopDelay_)));
        if (immediate) {
            pol.loopDelay = target;
            pol.loopDelayStep = 0.0f;
        } else {
            pol.loopDelayStep = (target - pol.loopDelay) / static_cast<float>(kControlInterval);
        }
    }
    currentPeriod_ = static_cast<float>(fs / (frequency_ * currentRatio_));
}

void GuitarString::setFret(float frequencyHz, float inharmonicity, bool immediateLoss)
{
    frequency_ = frequencyHz;
    inharmonicity_ = inharmonicity;
    const double period = sampleRate_ / frequencyHz;
    // 分散部に使ってよい遅延: ベンドで最大 3 半音上げても、遅延線（最低 3 サンプル）が残る範囲
    dispersionA_ = static_cast<float>(designDispersion(frequencyHz, inharmonicity, sampleRate_, kDispersionStages,
                                                       period / kMaxBendUpRatio - 6.0));
    for (auto& pol : pol_) {
        for (auto& ap : pol.dispersion)
            ap.a = dispersionA_;
        configureLoss(pol, immediateLoss);
    }
    meanSquareCoeff_ = static_cast<float>(1.0 / std::max(period, 1.0)); // 約 1 周期で平均
}

void GuitarString::buildExcitation(float period, const PluckParams& p)
{
    const auto fs = static_cast<float>(sampleRate_);
    excitationLength_ = std::min(static_cast<std::size_t>(period + 0.5f), excitation_.size());
    const std::size_t len = excitationLength_;

    // ---- 理想的なピッキング = 長さ M の矩形パルス ----
    // 弦を三角形に引っ張って離すと、弦の「速度」の波は幅 M (= 位置 × 周期) の
    // 矩形になる。その n 倍音の大きさは sin(nπβ)/n で、
    //   - 1/n   : 高い倍音ほど弱い（自然なはじき音）
    //   - sin項 : 弾いた位置を節にもつ倍音が消える（ブリッジ寄りほど硬い音）
    // が同時に表現される。平均を引いて直流をなくす（実際の弦の速度の平均は 0）。
    // 人間は毎回同じ場所を弾けない: ピックの当たる位置を ±4% ほどばらつかせる。
    // 位置で決まる倍音の谷（櫛形）が毎回少しずれて、機械的な音色の繰り返しが減る。
    const float position = std::clamp(p.pluckPosition * (1.0f + 0.04f * nextNoise(rng_)), 0.02f, 0.5f);
    const auto M = std::clamp(static_cast<std::size_t>(position * period + 0.5f),
                              std::size_t { 1 }, len - 1);
    for (std::size_t i = 0; i < len; ++i)
        excitation_[i] = (i < M ? 1.0f : 0.0f) + 0.02f * nextNoise(rng_); // ごくわずかな擦れ

    // ---- ピックが弦から外れる瞬間の「はじき」 ----
    // 矩形だけだと倍音は 1/n で減り続けるが、実機の開放弦（弾いた直後 0〜0.3 秒）は
    // 1kHz より上が 5〜15dB 強かった。弦がピックの縁から外れる瞬間は一気に速度が変わるので、
    // 速度の波に細いインパルスが加わる。インパルスの倍音は平らなので、
    // ある周波数（kPickSnapHz）から上は 1/n で減らずに平らになる。
    // 面積 A のインパルスと高さ 1 の矩形の n 倍音が等しくなる周波数が f_c のとき  A = fs / (π f_c)。
    const float snapArea = fs / (static_cast<float>(kPi) * kPickSnapHz);
    excitation_[0] += snapArea;

    float mean = 0.0f; // 直流をなくす（実際の弦の速度の平均は 0）
    for (std::size_t i = 0; i < len; ++i)
        mean += excitation_[i];
    mean /= static_cast<float>(len);
    for (std::size_t i = 0; i < len; ++i)
        excitation_[i] -= mean;

    // ---- ピックの硬さ: 1 次ローパスを 2 回（-12dB/oct） ----
    // 遮断周波数は 330Hz 〜 10.6kHz（5 オクターブ）。標準（Brightness 0.5、ベロシティ 0.75）で約 2.6kHz。
    // 実機の DI 録音と比べて合わせた値（docs/learning/05-matching-reference.md）。
    // 弦がピックの縁を滑って離れるまでの時間が、理想的な「瞬間に離す」より高域を丸める。
    const float tone = std::clamp(0.6f * p.brightness + 0.4f * p.velocity, 0.0f, 1.0f);
    const float cutoff = std::min(kPickCutoffBaseHz * std::pow(2.0f, tone * 5.0f), 0.45f * fs);
    const float a = 1.0f - std::exp(-2.0f * static_cast<float>(kPi) * cutoff / fs);
    float lp1 = 0.0f, lp2 = 0.0f;
    for (std::size_t i = 0; i < len; ++i) {
        lp1 += a * (excitation_[i] - lp1);
        lp2 += a * (lp1 - lp2);
        excitation_[i] = lp2;
    }

    // ---- 音量: 実効値 (RMS) を揃えてからベロシティを掛ける ----
    float sumSq = 1e-12f;
    for (std::size_t i = 0; i < len; ++i)
        sumSq += excitation_[i] * excitation_[i];
    const float rms = std::sqrt(sumSq / static_cast<float>(len));
    const float gain = 0.35f * std::pow(p.velocity, 1.5f) / rms;
    for (std::size_t i = 0; i < len; ++i)
        excitation_[i] *= gain;
}

void GuitarString::pluck(float frequencyHz, float inharmonicity, const PluckParams& p, std::uint32_t seed)
{
    rng_ = seed != 0 ? seed : 1;
    released_ = false;
    touchActive_ = false;
    for (auto& pol : pol_)
        pol.touchM = 0;

    // 縦と横の周波数の差（毎回少しばらつく）。2 つの重み付き平均が目標の音程になるよう、
    // 主に聞こえる縦を少し下、横を上に置く
    const float split = (kPolarizationSplitHz + kPolarizationSplitRatio * frequencyHz) * (1.0f + 0.3f * nextNoise(rng_));
    // 横のループに入れる「符号を反転した 1 次オールパス」。係数 a を -1 にごく近くすると、
    // 位相は基音のずっと下で -π まで回りきり、その残り（≈ 2ωc/ω）が n 倍音を K/n [Hz] だけ上へずらす。
    // K = fs·(1 + a) / (2π²)  → a = -1 + 2π²K / fs
    const float shiftHz = kModeShiftHz * (1.0f + 0.3f * nextNoise(rng_));
    // 基音での縦と横の差は split + K。ピックアップに入る重み（縦 cos35° × 1、横 sin35° × 0.5）で
    // 平均した音程が目標に来るよう、縦を 26% 下、横を 74% 上に置く（横は K の分をオールパスが担う）。
    const float total = split + shiftHz;
    pol_[0].detuneHz = -0.26f * total;
    pol_[1].detuneHz = 0.74f * total - shiftHz;
    pol_[0].t60Scale = 1.0f;
    pol_[1].t60Scale = kHorizontalT60Scale;

    pol_[1].modeShift.a = static_cast<float>(-1.0 + 2.0 * kPi * kPi * shiftHz / sampleRate_);
    pol_[1].useModeShift = true;

    if (active_) {
        // 鳴っている弦を弾き直す: ピックが当たった瞬間に前の振動はほぼ止まる
        for (auto& pol : pol_)
            pol.scaleState(kRepluckRemain);
        history_.scale(kRepluckRemain);
        meanSquare_ *= kRepluckRemain * kRepluckRemain;
    } else {
        for (auto& pol : pol_)
            pol.resetState();
        history_.clear();
        meanSquare_ = 0.0f;
    }
    setFret(frequencyHz, inharmonicity);
    updatePitch(true);
    controlCounter_ = kControlInterval;

    // ピックが弦を押す角度で、縦と横への振り分けが決まる（毎回少しばらつく）
    const float angle = 0.6f + 0.25f * nextNoise(rng_); // 約 35° ± 14°
    polGain_[0] = std::cos(angle);
    polGain_[1] = std::sin(angle);

    buildExcitation(static_cast<float>(sampleRate_) / frequencyHz, p);
    excitationPos_ = 0;
    active_ = true;
    envelope_ = 1.0f;
}

void GuitarString::legato(float frequencyHz, float inharmonicity, float strength, std::uint32_t seed)
{
    if (!active_)
        return;
    rng_ = seed != 0 ? seed : 1;
    released_ = false;
    touchActive_ = false;
    for (auto& pol : pol_)
        pol.touchM = 0;

    // フレットが変わる = 振動する長さが一瞬で変わる。遅延も一気に切り替える。
    setFret(frequencyHz, inharmonicity);
    updatePitch(true);
    controlCounter_ = kControlInterval;

    // 指がフレットを叩く（ハンマリング）/ はじく（プリング）小さな励振。
    // 指は柔らかく、弦のフレット寄りの位置に当たるので、暗めで短いパルスにする。
    PluckParams p;
    p.velocity = std::clamp(strength, 0.0f, 1.0f);
    p.pluckPosition = 0.06f;
    p.brightness = 0.35f;
    buildExcitation(static_cast<float>(sampleRate_) / frequencyHz, p);
    excitationPos_ = 0;
    envelope_ = std::max(envelope_, 0.5f);
}

void GuitarString::release(float muteNoise, const ReleaseTouch& touch)
{
    if (!active_ || released_)
        return;
    released_ = true;

    // ---- 指が触れたまま浮く ----
    // 押さえる力を抜くと、弦はフレットから離れて開放弦の長さに戻る。指はフレットの手前に軽く触れたまま。
    // 触れた点が節になる倍音（5 フレットなら開放弦の 4 倍音）だけが吸収されずに残り、「ピン」と鳴る。
    if (touch.touchFromBridge > 0.0f) {
        touchActive_ = true;
        touchFromBridge_ = std::clamp(touch.touchFromBridge, 0.02f, 0.98f);
        touchStrength_ = std::clamp(touch.damping, 0.0f, 1.0f);
        touchRemaining_ = static_cast<int>(kTouchSec * sampleRate_);
    }
    if (touch.openFrequency > 0.0f && touch.openFrequency < frequency_) {
        setFret(touch.openFrequency, touch.openInharmonicity, false); // 損失は急に変えない（クリック防止）
        updatePitch(false);
    }
    if (touchActive_) {
        // ---- 触れた点 = ループの中の櫛形フィルタ ----
        // 位置 d に触れると、n 倍音は sin²(π n d / L) に比例して吸収される（d が節なら 0）。
        // これは  x' = (1 - g/2)·x[t] + (g/2)·x[t - M]  （M = 触れた点から近い端までの往復の時間）
        // と同じ形になる: 節の倍音では x[t - M] が x[t] と同じ位相なので、まったく減らない。
        // 遅延線の中の 1 点を書き換える方法と違い、フィルタの遅れがどこにあっても、
        // ブリッジ近く（手のひら）にもナット近く（フレットの指）にも触れられる。
        const double nearEnd = std::min(touchFromBridge_, 1.0f - touchFromBridge_);
        const auto M = static_cast<std::size_t>(nearEnd * sampleRate_ / frequency_ + 0.5);
        for (auto& pol : pol_) {
            // loopDelay はまだ押さえていた短い長さから開放弦へ伸びている途中なので、バッファの大きさで制限する
            pol.touchM = std::clamp<std::size_t>(M, 1, pol.delay.capacity() - 1);
            pol.touchG = touchStrength_;
        }
    }

    // ---- ミュートのノイズ ----
    // 大きさは、止める瞬間に弦がどれだけ振れているか（ループの波の実効値）で決まる。
    // 毎回の指の当たり方の違いとして ±30% ばらつかせる。
    const float amp = std::sqrt(meanSquare_) * std::clamp(muteNoise, 0.0f, 2.0f);
    if (amp > 1e-6f) {
        // 接触音: 指が弦に当たった衝撃。ほぼ白色のノイズを差分で高域寄りにし、窓をかける。
        // 弦に入れるので、弦の倍音として鳴り、ミュートの減衰ですぐ消える。
        muteTickLength_ = muteTick_.size();
        const float tickGain = kMuteTickGain * amp * (1.0f + 0.3f * nextNoise(rng_));
        float prev = 0.0f;
        for (std::size_t i = 0; i < muteTickLength_; ++i) {
            const float w = std::sin(static_cast<float>(kPi) * static_cast<float>(i) / static_cast<float>(muteTickLength_));
            const float n = nextNoise(rng_);
            muteTick_[i] = tickGain * w * (n - prev);
            prev = n;
        }
        muteTickPos_ = 0;

        // 「トン」: 手が弦全体をゆっくり押す。変位が山なり (1 - cos) に動くので、速度は sin の 1 周期。
        // 押す向き（磁石へ近づくか離れるか）は毎回違う。
        muteThumpLength_ = muteThump_.size();
        const float sign = nextNoise(rng_) < 0.0f ? -1.0f : 1.0f;
        const float thumpGain = sign * kMuteThumpGain * amp * (1.0f + 0.3f * nextNoise(rng_));
        for (std::size_t i = 0; i < muteThumpLength_; ++i)
            muteThump_[i] = thumpGain * std::sin(2.0f * static_cast<float>(kPi) * static_cast<float>(i) / static_cast<float>(muteThumpLength_));
        muteThumpPos_ = 0;
    }

    for (auto& pol : pol_)
        configureLoss(pol);
}

void GuitarString::setDecay(const DecayParams& decay)
{
    if (decay.sustainT60 == decay_.sustainT60 && decay.highFreqRatio == decay_.highFreqRatio)
        return;
    decay_ = decay;
    if (active_)
        for (auto& pol : pol_)
            configureLoss(pol);
}

void GuitarString::setPalmMute(float amount)
{
    amount = std::clamp(amount, 0.0f, 1.0f);
    if (amount == palmMute_)
        return;
    palmMute_ = amount;
    if (active_)
        for (auto& pol : pol_)
            configureLoss(pol);
}

void GuitarString::setTensionModulation(float coefficient)
{
    tensionCoefficient_ = coefficient;
}

float GuitarString::process()
{
    if (!active_)
        return 0.0f;

    if (--controlCounter_ <= 0) {
        updatePitch(false);
        controlCounter_ = kControlInterval;
    }

    float input = 0.0f;
    if (excitationPos_ < excitationLength_)
        input = excitation_[excitationPos_++];

    // 接触音は指が弦を指板へ押す向き（縦）に入る
    float tick = 0.0f;
    if (muteTickPos_ < muteTickLength_)
        tick = muteTick_[muteTickPos_++];
    thump_ = muteThumpPos_ < muteThumpLength_ ? muteThump_[muteThumpPos_++] : 0.0f;

    const float v = pol_[0].process(input * polGain_[0] + tick);
    const float h = pol_[1].process(input * polGain_[1]);
    const float out = pickupWeight_[0] * v + pickupWeight_[1] * h;
    history_.write(out);

    if (touchActive_ && --touchRemaining_ <= 0) {
        touchActive_ = false; // 指を完全に押し当てて止める
        for (auto& pol : pol_) {
            pol.touchM = 0;
            configureLoss(pol);
        }
    }

    // 張力は縦と横、両方の振動で伸びた分の合計で決まる
    meanSquare_ += meanSquareCoeff_ * (v * v + h * h - meanSquare_);

    envelope_ = std::max(std::abs(out), envelope_ * envelopeDecay_);
    if (excitationPos_ >= excitationLength_ && muteThumpPos_ >= muteThumpLength_ && envelope_ < 1e-5f)
        reset();

    return out;
}

} // namespace phis
