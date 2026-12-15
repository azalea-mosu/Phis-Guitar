#include "GuitarString.h"

#include <algorithm>
#include <cmath>

namespace phis {

namespace {
// 無名 namespace の中身はこの .cpp ファイル内だけで見える（外部に公開しない関数）。

// xorshift32: 高速で再現性のある疑似乱数。std::rand より軽く、
// 同じ seed なら毎回同じ音になるのでテストしやすい。
float nextNoise(std::uint32_t& state)
{
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    // 0..2^32-1 を -1..+1 に変換
    return static_cast<float>(state) * (2.0f / 4294967295.0f) - 1.0f;
}

constexpr float kPi = 3.14159265358979f;
} // namespace

void GuitarString::prepare(double sampleRate, float lowestFrequencyHz)
{
    sampleRate_ = sampleRate;
    // 最低音の 1 周期分 + 余裕を確保しておけば、どの音程でも足りる
    const auto maxPeriod = static_cast<std::size_t>(sampleRate / lowestFrequencyHz) + 4;
    delay_.allocate(maxPeriod);
    excitation_.assign(maxPeriod, 0.0f);

    // エンベロープの減衰: 時定数 50ms
    envelopeDecay_ = std::exp(-1.0f / (0.05f * static_cast<float>(sampleRate)));
    reset();
}

void GuitarString::reset()
{
    delay_.clear();
    prevDelayed_ = 0.0f;
    excitationPos_ = excitationLength_ = 0;
    envelope_ = 0.0f;
    active_ = false;
}

void GuitarString::pluck(float frequencyHz, const PluckParams& p, std::uint32_t seed)
{
    const auto fs = static_cast<float>(sampleRate_);
    frequency_ = frequencyHz;
    const float period = fs / frequencyHz; // 1 周期のサンプル数（小数）

    // 平均化フィルタ自体が 0.5 サンプル遅れるので、その分を遅延線から引く。
    // ループ全体の遅れ = loopDelay_ + 0.5 = period になり、音程が合う。
    const float maxDelay = static_cast<float>(excitation_.size()) - 2.0f;
    loopDelay_ = std::clamp(period - 0.5f, 1.0f, maxDelay);

    // ---- 励振信号を作る -------------------------------------------------
    // 1) ノイズ 1 周期分（弦を「ばらばらに」揺らした初期状態に相当）
    excitationLength_ = std::min(static_cast<std::size_t>(period + 0.5f), excitation_.size());
    rng_ = seed != 0 ? seed : 1;
    float mean = 0.0f;
    for (std::size_t i = 0; i < excitationLength_; ++i) {
        excitation_[i] = nextNoise(rng_);
        mean += excitation_[i];
    }
    // 直流成分（平均値）を除去。残すと出力が片側に寄ったまま揺れる。
    mean /= static_cast<float>(excitationLength_);
    for (std::size_t i = 0; i < excitationLength_; ++i)
        excitation_[i] -= mean;

    // 2) 1 次ローパス: 強く弾く／硬いピックほど高域が多い
    //    遮断周波数 300Hz〜約19kHz を brightness と velocity で決める
    const float tone = std::clamp(0.6f * p.brightness + 0.4f * p.velocity, 0.0f, 1.0f);
    const float cutoff = std::min(300.0f * std::pow(2.0f, tone * 6.0f), 0.45f * fs);
    const float a = 1.0f - std::exp(-2.0f * kPi * cutoff / fs);
    float lp = 0.0f;
    for (std::size_t i = 0; i < excitationLength_; ++i) {
        lp += a * (excitation_[i] - lp);
        excitation_[i] = lp;
    }

    // 3) ピッキング位置のくし形フィルタ: e[n] - e[n-M]
    //    弦長の 1/k の位置で弾くと k 倍音（とその倍数）が出なくなる現象を再現。
    //    後ろから処理すると、まだ書き換えていない e[i-M] を読めるので
    //    別バッファ無しでその場で計算できる。
    const auto M = static_cast<std::size_t>(std::clamp(p.pluckPosition, 0.02f, 0.5f) * period + 0.5f);
    if (M > 0 && M < excitationLength_) {
        for (std::size_t i = excitationLength_ - 1; i >= M; --i)
            excitation_[i] -= excitation_[i - M];
    }

    // 4) 音量: ピークを 1 に揃えてからベロシティを掛ける
    float peak = 1e-9f;
    for (std::size_t i = 0; i < excitationLength_; ++i)
        peak = std::max(peak, std::abs(excitation_[i]));
    const float amplitude = std::pow(p.velocity, 1.5f) / peak;
    for (std::size_t i = 0; i < excitationLength_; ++i)
        excitation_[i] *= amplitude;

    // ---- 状態の初期化 ---------------------------------------------------
    // TODO(ステップ5): 鳴っている弦を弾き直すとき、今は振動を即座に消している。
    //   本物はピックが触れた瞬間に止まる＋新しい振動、なので後で詰める。
    delay_.clear();
    prevDelayed_ = 0.0f;
    excitationPos_ = 0;
    released_ = false;
    active_ = true;
    envelope_ = 1.0f;
    updateLoopGain();
}

void GuitarString::release()
{
    if (!active_ || released_)
        return;
    released_ = true;
    updateLoopGain();
}

void GuitarString::setSustainT60(float seconds)
{
    if (seconds == sustainT60_)
        return;
    sustainT60_ = seconds;
    updateLoopGain();
}

void GuitarString::updateLoopGain()
{
    // T60 秒で -60dB (= 1/1000) になりたい。1 周は 1/f 秒なので
    // 1 周あたりの倍率 g は  g^(f * T60) = 10^-3  →  g = 10^(-3 / (f * T60))
    const float t60 = released_ ? releaseT60_ : sustainT60_;
    loopGain_ = std::pow(10.0f, -3.0f / (frequency_ * t60));
}

float GuitarString::process()
{
    if (!active_)
        return 0.0f;

    // 1 周期前の値を遅延線から取り出す
    const float delayed = delay_.read(loopDelay_);

    // 平均化フィルタ y = (x[n] + x[n-1]) / 2 : 高域ほど減衰する簡易な弦の損失
    const float filtered = 0.5f * (delayed + prevDelayed_);
    prevDelayed_ = delayed;

    // 励振を流し込む（最初の 1 周期だけ）
    float input = 0.0f;
    if (excitationPos_ < excitationLength_)
        input = excitation_[excitationPos_++];

    const float out = loopGain_ * filtered + input;
    delay_.write(out);

    // 十分小さくなったら停止（無音の弦を計算し続けない）
    envelope_ = std::max(std::abs(out), envelope_ * envelopeDecay_);
    if (excitationPos_ >= excitationLength_ && envelope_ < 1e-5f)
        reset();

    return out;
}

} // namespace phis
