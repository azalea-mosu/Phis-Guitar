#include "Guitar.h"

#include <cmath>

namespace phis {

namespace {
float midiToHz(int note)
{
    return 440.0f * std::pow(2.0f, (static_cast<float>(note) - 69.0f) / 12.0f);
}
} // namespace

void Guitar::prepare(double sampleRate)
{
    // 範囲 for 文: strings_ の要素を 1 つずつ参照(&)で取り出す。
    // & を付けないとコピーが作られ、コピーの方を prepare してしまうので注意。
    for (auto& s : strings_) {
        s.prepare(sampleRate, 30.0f); // ドロップチューニングも見越して余裕を持たせる
        s.setSustainT60(params_.sustainT60);
    }
    heldNote_.fill(-1);
}

void Guitar::setParams(const GuitarParams& params)
{
    params_ = params;
    for (auto& s : strings_)
        s.setSustainT60(params_.sustainT60);
}

int Guitar::chooseString(int midiNote) const
{
    // 方針（暫定）: 鍵盤を押していない弦のうち、一番低いフレットで弾ける弦。
    // 全部ふさがっていたら、一番低いフレットの弦を奪う（その弦の前の音は止まる）。
    int best = -1;
    int bestScore = 1 << 30;
    for (int s = 0; s < kNumStrings; ++s) {
        const int fret = midiNote - openNotes_[s];
        if (fret < 0 || fret > kNumFrets)
            continue; // この弦では出せない音
        const bool busy = heldNote_[s] >= 0;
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

    PluckParams p;
    p.velocity = velocity;
    p.pluckPosition = params_.pluckPosition;
    p.brightness = params_.brightness;

    // ノイズの種を毎回変える → 同じ音でも弾くたびに微妙に違う（人間らしさ）
    const std::uint32_t seed = 0x9E3779B9u * ++pluckCounter_ + static_cast<std::uint32_t>(s);
    strings_[s].pluck(midiToHz(midiNote), p, seed);
    heldNote_[s] = midiNote;
}

void Guitar::noteOff(int midiNote)
{
    for (int s = 0; s < kNumStrings; ++s) {
        if (heldNote_[s] == midiNote) {
            strings_[s].release();
            heldNote_[s] = -1;
            return;
        }
    }
}

void Guitar::allNotesOff()
{
    for (int s = 0; s < kNumStrings; ++s) {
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
