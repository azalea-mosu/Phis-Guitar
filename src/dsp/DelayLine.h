#pragma once
// ============================================================================
// DelayLine: 小数サンプル遅延が読める「リングバッファ」
//
// 物理モデルでは「弦を伝わる波が端まで行って戻ってくるまでの時間」を
// 遅延線（delay line）で表す。遅延の長さ = 音の周期 なので、
// 遅延を正確に作れるかどうかがそのまま音程の正確さになる。
// ============================================================================

#include <algorithm> // std::fill
#include <cstddef>   // std::size_t
#include <vector>

namespace phis {

class DelayLine {
public:
    // 確保は prepare 時に一度だけ行う。
    // オーディオスレッド（processBlock の中）でメモリ確保をすると
    // 処理時間が読めなくなり音切れの原因になるため、これは鉄則。
    void allocate(std::size_t maxDelaySamples)
    {
        // サイズを 2 のべき乗にしておくと、配列の端で折り返す処理を
        // 「% size」ではなく「& mask」というビット演算1回で済ませられる。
        std::size_t size = 1;
        while (size < maxDelaySamples + 2)
            size <<= 1; // size *= 2 と同じ
        buffer_.assign(size, 0.0f);
        mask_ = size - 1;
        writePos_ = 0;
    }

    void clear() { std::fill(buffer_.begin(), buffer_.end(), 0.0f); }

    void write(float x)
    {
        buffer_[writePos_] = x;
        writePos_ = (writePos_ + 1) & mask_;
    }

    // delay サンプル前に書いた値を読む（delay = 1 なら直前に書いた値）。
    // delay が小数のときは前後 2 点を直線で補間する（線形補間）。
    // 注意: 線形補間は高域を少し削る副作用があり、高音弦ほど響きが短くなる。
    //       ステップ 3 で allpass 補間に置き換える予定。
    float read(float delay) const
    {
        const auto whole = static_cast<std::size_t>(delay); // 整数部
        const float frac = delay - static_cast<float>(whole); // 小数部

        // writePos_ は「次に書く場所」を指すので、i サンプル前は writePos_ - i。
        // size_t は符号なし整数なので 0 から引くと巨大な数に回り込むが、
        // サイズが 2 のべき乗なら & mask_ で正しい位置に戻る。
        const float a = buffer_[(writePos_ - whole) & mask_];
        const float b = buffer_[(writePos_ - whole - 1) & mask_];
        return a + frac * (b - a);
    }

private:
    std::vector<float> buffer_;
    std::size_t mask_ = 0;
    std::size_t writePos_ = 0;
};

} // namespace phis
