#include "Guitar.h"

#include <cmath>

namespace phis {

namespace {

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
    strings_[si].pluck(midiToHz(midiNote), inharmonicityFor(s, fret), p, seed);
    heldNote_[si] = midiNote;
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
        float sum = 0.0f;
        for (auto& s : strings_)
            sum += s.process();
        out[i] = sum;
    }
}

} // namespace phis
