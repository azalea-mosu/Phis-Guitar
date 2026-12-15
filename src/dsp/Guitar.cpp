#include "Guitar.h"

#include <cmath>

namespace phis {

namespace {

// 起電力の大きさの換算: 内部の速度の単位 → ボルト。
// 強めのストロークで出力のピークが数百 mV になるよう、実測で合わせた値。
constexpr float kEmfVoltsPerUnit = 0.15f;
// 変位の換算: 6 弦開放を最強で弾いたとき、ネック位置での振幅が約 0.8mm になるよう合わせた値
// （48kHz 基準。サンプルレートが違うと積分の足し算の回数が変わるので補正する）
constexpr float kMmPerUnitAt48k = 0.0115f;

constexpr double kPi = 3.14159265358979323846;
constexpr double kSteelYoungModulus = 2.0e11; // 鋼のヤング率 [Pa]

float midiToHz(int note)
{
    return 440.0f * std::pow(2.0f, (static_cast<float>(note) - 69.0f) / 12.0f);
}

DecayParams decayFrom(const GuitarParams& p)
{
    DecayParams d;
    d.sustainT60 = p.sustainT60;
    // damping 0 → 高域も基音と同じだけ響く / 1 → 高域は基音の約 3% の時間で消える
    d.highFreqRatio = static_cast<float>(std::pow(10.0, -1.5 * p.damping));
    return d;
}

} // namespace

void Guitar::prepare(double sampleRate)
{
    sampleRate_ = sampleRate;
    for (auto& row : sensors_)
        for (auto& s : row)
            s.prepare(sampleRate);
    circuit_.prepare(sampleRate);
    magnetic_.mmPerUnit = static_cast<float>(kMmPerUnitAt48k * 48000.0 / sampleRate);

    // 硬い棒（弦）の非調和性係数:  B = π³ E d⁴ / (64 T L²)
    // 太い・張力が弱い・短い弦ほど B が大きい（倍音が高くずれる）。
    for (int s = 0; s < kNumStrings; ++s) {
        const auto& spec = specs_[static_cast<std::size_t>(s)];
        const double d = spec.coreDiameterMm * 1e-3;
        openInharmonicity_[static_cast<std::size_t>(s)] =
            kPi * kPi * kPi * kSteelYoungModulus * d * d * d * d
            / (64.0 * spec.tensionN * kScaleLengthM * kScaleLengthM);
    }

    // 範囲 for 文: strings_ の要素を 1 つずつ参照(&)で取り出す。
    // & を付けないとコピーが作られ、コピーの方を prepare してしまうので注意。
    for (auto& s : strings_) {
        s.prepare(sampleRate, 30.0f); // ドロップチューニングも見越して余裕を持たせる
        s.setDecay(decayFrom(params_));
    }
    heldNote_.fill(-1);
}

void Guitar::setParams(const GuitarParams& params)
{
    params_ = params;
    magnetic_.heightMm = params_.pickupHeightMm;
    circuit_.setControls(params_.controls);
    const auto decay = decayFrom(params_);
    for (auto& s : strings_)
        s.setDecay(decay);
}

float Guitar::inharmonicityFor(int stringIndex, int fret) const
{
    // フレットを押さえると振動する長さが L·2^(-fret/12) になり、
    // B は 1/L² に比例するので 2^(fret/6) 倍になる（12 フレットで 4 倍）。
    const double b = openInharmonicity_[static_cast<std::size_t>(stringIndex)]
                   * std::pow(2.0, fret / 6.0) * params_.stiffness;
    return static_cast<float>(b);
}

int Guitar::chooseString(int midiNote) const
{
    // 方針（暫定）: 鍵盤を押していない弦のうち、一番低いフレットで弾ける弦。
    // 全部ふさがっていたら、一番低いフレットの弦を奪う（その弦の前の音は止まる）。
    int best = -1;
    int bestScore = 1 << 30;
    for (int s = 0; s < kNumStrings; ++s) {
        const int fret = midiNote - specs_[static_cast<std::size_t>(s)].openNote;
        if (fret < 0 || fret > kNumFrets)
            continue; // この弦では出せない音
        const bool busy = heldNote_[static_cast<std::size_t>(s)] >= 0;
        const int score = fret + (busy ? 1000 : 0);
        if (score < bestScore) {
            bestScore = score;
            best = s;
        }
    }
    return best;
}

void Guitar::noteOn(int midiNote, float velocity)
{
    const int s = chooseString(midiNote);
    if (s < 0)
        return; // ギターの音域外は無視
    const auto si = static_cast<std::size_t>(s);

    PluckParams p;
    p.velocity = velocity;
    p.pluckPosition = params_.pluckPosition;
    p.brightness = params_.brightness;

    const int fret = midiNote - specs_[si].openNote;
    // ノイズの種を毎回変える → 同じ音でも弾くたびに微妙に違う（人間らしさ）
    const std::uint32_t seed = 0x9E3779B9u * ++pluckCounter_ + static_cast<std::uint32_t>(s);
    const float freq = midiToHz(midiNote);
    strings_[si].pluck(freq, inharmonicityFor(s, fret), p, seed);
    heldNote_[si] = midiNote;

    // ---- ピックアップが弦のどこを見ているか ----
    // 位置 x の速度 = (ブリッジへ向かう波) + (ブリッジで反転して戻ってきた波)。
    // 戻ってくる波は 2x/c 秒遅れるので、出力 y と、その (x/L)·周期 サンプル前を引けばよい:
    //     v(x) = y[n] - y[n - (x/L)·P]        （L はフレットで短くなった振動長）
    // これは櫛形フィルタで、x/L の整数倍に当たる倍音が打ち消される。
    const double vibratingLength = kScaleLengthM * 1000.0 * std::pow(2.0, -fret / 12.0); // mm
    const double period = sampleRate_ / freq;
    for (int k = 0; k < kNumPickups; ++k) {
        const double ratio = kPickupDistanceMm[si][k] / vibratingLength;
        pickupDelay_[si][static_cast<std::size_t>(k)] = static_cast<float>(std::max(2.0, ratio * period));
        sensors_[si][static_cast<std::size_t>(k)].reset();
    }
}

void Guitar::noteOff(int midiNote)
{
    for (std::size_t s = 0; s < strings_.size(); ++s) {
        if (heldNote_[s] == midiNote) {
            strings_[s].release();
            heldNote_[s] = -1;
            return;
        }
    }
}

void Guitar::allNotesOff()
{
    for (std::size_t s = 0; s < strings_.size(); ++s) {
        strings_[s].release();
        heldNote_[s] = -1;
    }
}

void Guitar::render(float* out, int numSamples)
{
    for (int i = 0; i < numSamples; ++i) {
        // 各ピックアップの起電力 = 全弦の寄与の合計（磁気的にはほぼ独立に足し合わさる）
        float emf[kNumPickups] { 0.0f, 0.0f, 0.0f };
        for (std::size_t s = 0; s < strings_.size(); ++s) {
            auto& str = strings_[s];
            if (!str.isActive())
                continue;
            const float y = str.process();
            for (std::size_t k = 0; k < kNumPickups; ++k) {
                const float velocity = y - str.tap(pickupDelay_[s][k]);
                emf[k] += sensors_[s][k].process(velocity, magnetic_);
            }
        }
        for (float& e : emf)
            e *= kEmfVoltsPerUnit;

        // 回路を通して、ケーブルの先の電圧 [V] を出力（0 dBFS = 1V）
        out[i] = circuit_.process(emf);
    }
}

} // namespace phis
