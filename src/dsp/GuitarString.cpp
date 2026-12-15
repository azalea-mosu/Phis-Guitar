#include "GuitarString.h"

#include <algorithm>
#include <cmath>

namespace phis {

namespace {

constexpr double kPi = 3.14159265358979323846;

// 横方向の振動は縦方向よりわずかに高く（約 1.4 セント）、長く響く。
// ブリッジやナットの支え方が方向によって違うために起きる現象で、
// 2 つが重なることで、ゆっくりしたうなりや「二段階の減衰」が生まれる。
constexpr float kHorizontalDetune = 1.0008f;
constexpr float kHorizontalT60Scale = 1.3f;

// ミュート（ノートオフ）時の減衰時間
constexpr float kReleaseT60 = 0.10f;
constexpr float kReleaseT60High = 0.03f;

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
    fractional.reset();
    for (auto& ap : dispersion)
        ap.reset();
    loss.reset();
}

void GuitarString::prepare(double sampleRate, float lowestFrequencyHz)
{
    sampleRate_ = sampleRate;
    const auto maxPeriod = static_cast<std::size_t>(sampleRate / lowestFrequencyHz) + 8;
    for (auto& pol : pol_)
        pol.delay.allocate(maxPeriod);
    history_.allocate(maxPeriod + 4);
    excitation_.assign(maxPeriod, 0.0f);
    envelopeDecay_ = std::exp(-1.0f / (0.05f * static_cast<float>(sampleRate)));
    reset();
}

void GuitarString::reset()
{
    for (auto& pol : pol_)
        pol.resetState();
    history_.clear();
    excitationPos_ = excitationLength_ = 0;
    envelope_ = 0.0f;
    active_ = false;
}

void GuitarString::configureLoop(Polarization& pol)
{
    const double fs = sampleRate_;
    const double f = pol.frequency;
    const double period = fs / f;
    const double w0 = 2.0 * kPi * f / fs;

    // ---- 減衰時間（T60）を決める ----
    // 高い音ほど短く響く傾向を、6 弦開放 (82.41Hz) を基準にした緩いべき乗で表す
    double t60Low, t60High;
    if (released_) {
        t60Low = kReleaseT60;
        t60High = kReleaseT60High;
    } else {
        t60Low = decay_.sustainT60 * std::pow(82.41 / f, 0.4) * pol.t60Scale;
        t60High = std::min(static_cast<double>(decay_.sustainT60 * decay_.highFreqRatio) * pol.t60Scale, t60Low);
    }

    // 高域側の基準周波数（4kHz、ただし基音より十分上かつナイキスト未満）
    double w1 = 2.0 * kPi * std::min(4000.0, 0.4 * fs) / fs;
    if (w1 < 1.5 * w0)
        w1 = std::min(2.0 * w0, 0.9 * kPi);

    // T60 秒で -60dB → 1 周 (1/f 秒) あたりの倍率は 10^(-3 / (f·T60))
    const double g0 = std::pow(10.0, -3.0 / (f * t60Low));
    const double g1 = std::pow(10.0, -3.0 / (f * t60High));
    const auto c = LossFilter::design(w0, g0, w1, g1);
    pol.loss.b = static_cast<float>(c.b);
    pol.loss.a = static_cast<float>(c.a);

    // ---- 音程を合わせる ----
    // フィルタ類が基音で生む遅延を差し引いた残りを、遅延線(整数) + Thiran(小数) で作る
    const double filterDelay = kDispersionStages * FirstOrderAllpass::phaseDelay(dispersionA_, w0)
                             + LossFilter::phaseDelay(c.a, w0);
    const double remaining = period - filterDelay;
    // Thiran の小数部 d を 0.5〜1.5 に収めるため、整数部は floor(remaining - 0.5)
    auto n = static_cast<std::size_t>(std::max(1.0, std::floor(remaining - 0.5)));
    const double d = std::clamp(remaining - static_cast<double>(n), 0.0, 2.0);
    pol.intDelay = n;
    pol.fractional.a = static_cast<float>(FirstOrderAllpass::thiranCoefficient(d));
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
    const auto M = std::clamp(static_cast<std::size_t>(std::clamp(p.pluckPosition, 0.02f, 0.5f) * period + 0.5f),
                              std::size_t { 1 }, len - 1);
    const float mean = static_cast<float>(M) / static_cast<float>(len);
    for (std::size_t i = 0; i < len; ++i)
        excitation_[i] = (i < M ? 1.0f : 0.0f) - mean + 0.02f * nextNoise(rng_); // ごくわずかな擦れ

    // ---- ピックの硬さ: 1 次ローパスを 2 回（-12dB/oct） ----
    const float tone = std::clamp(0.6f * p.brightness + 0.4f * p.velocity, 0.0f, 1.0f);
    const float cutoff = std::min(500.0f * std::pow(2.0f, tone * 5.0f), 0.45f * fs);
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
    frequency_ = frequencyHz;
    inharmonicity_ = inharmonicity;
    released_ = false;

    const float period = static_cast<float>(sampleRate_) / frequencyHz;
    // 分散部に使ってよい遅延: 周期から Thiran(最大1.5) + 遅延線(最低1) + 余裕を引いた分
    dispersionA_ = static_cast<float>(
        designDispersion(frequencyHz, inharmonicity, sampleRate_, kDispersionStages, period - 4.0));

    for (int i = 0; i < 2; ++i) {
        auto& pol = pol_[static_cast<std::size_t>(i)];
        pol.frequency = frequencyHz * (i == 0 ? 1.0f : kHorizontalDetune);
        pol.t60Scale = (i == 0 ? 1.0f : kHorizontalT60Scale);
        for (auto& ap : pol.dispersion)
            ap.a = dispersionA_;
        // TODO(ステップ5): 鳴っている弦を弾き直すとき、今は振動を即座に消している。
        pol.resetState();
        configureLoop(pol);
    }

    // ピックが弦を押す角度で、縦と横への振り分けが決まる（毎回少しばらつく）
    const float angle = 0.6f + 0.25f * nextNoise(rng_); // 約 35° ± 14°
    polGain_[0] = std::cos(angle);
    polGain_[1] = std::sin(angle);

    history_.clear();
    buildExcitation(period, p);
    excitationPos_ = 0;
    active_ = true;
    envelope_ = 1.0f;
}

void GuitarString::release()
{
    if (!active_ || released_)
        return;
    released_ = true;
    for (auto& pol : pol_)
        configureLoop(pol);
}

void GuitarString::setDecay(const DecayParams& decay)
{
    if (decay.sustainT60 == decay_.sustainT60 && decay.highFreqRatio == decay_.highFreqRatio)
        return;
    decay_ = decay;
    if (active_)
        for (auto& pol : pol_)
            configureLoop(pol);
}

float GuitarString::process()
{
    if (!active_)
        return 0.0f;

    float input = 0.0f;
    if (excitationPos_ < excitationLength_)
        input = excitation_[excitationPos_++];

    const float v = pol_[0].process(input * polGain_[0]);
    const float h = pol_[1].process(input * polGain_[1]);
    const float out = pickupWeight_[0] * v + pickupWeight_[1] * h;
    history_.write(out);

    envelope_ = std::max(std::abs(out), envelope_ * envelopeDecay_);
    if (excitationPos_ >= excitationLength_ && envelope_ < 1e-5f)
        reset();

    return out;
}

} // namespace phis
