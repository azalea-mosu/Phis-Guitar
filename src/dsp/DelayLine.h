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

    // delay サンプル前に書いた値を読む（整数遅延, delay >= 1）
    std::size_t capacity() const { return mask_; } // 読める最大の遅れ（サンプル）

    float readInt(std::size_t delay) const { return buffer_[(writePos_ - delay) & mask_]; }

    // 小数遅延を 5 次ラグランジュ補間で読む（delay >= 3）。
    // 周りの 6 点を通る 5 次式で補間する。弦ループの中で使い、遅延を毎サンプル動かせる
    // （ベンド、ビブラート、張力変化）。オールパス補間と違って内部状態を持たないので、
    // 遅延をいつ・どれだけ動かしてもノイズが出ない。
    // 代わりに高域がわずかに減衰する: 48kHz・8kHz で 1 周あたり最大 0.05dB。
    float readLagrange5(float delay) const
    {
        // 補間点が 6 点の真ん中の区間に来るように、遅延 whole-2 〜 whole+3 の点を使う
        const auto whole = static_cast<std::size_t>(delay);
        const float D = 2.0f + (delay - static_cast<float>(whole)); // 6 点の中での位置 (2〜3)
        float x[6];
        for (std::size_t k = 0; k < 6; ++k)
            x[k] = readInt(whole - 2 + k);

        // ラグランジュ係数 h_k = Π_{m≠k} (D - m) / (k - m)
        // 分子は「全部の (D - m) の積から (D - k) を抜いたもの」なので、
        // 左からの累積積と右からの累積積を使うと割り算なしで求まる。
        float t[6];
        for (int m = 0; m < 6; ++m)
            t[m] = D - static_cast<float>(m);
        float left[6], right[6];
        left[0] = 1.0f;
        for (int m = 1; m < 6; ++m)
            left[m] = left[m - 1] * t[m - 1];
        right[5] = 1.0f;
        for (int m = 4; m >= 0; --m)
            right[m] = right[m + 1] * t[m + 1];
        // 分母 Π_{m≠k} (k - m) は定数: k = 0..5 で -120, 24, -12, 12, -24, 120
        constexpr float invDen[6] = { -1.0f / 120.0f, 1.0f / 24.0f, -1.0f / 12.0f,
                                      1.0f / 12.0f, -1.0f / 24.0f, 1.0f / 120.0f };
        float y = 0.0f;
        for (int k = 0; k < 6; ++k)
            y += left[k] * right[k] * invDen[k] * x[k];
        return y;
    }

    // delay サンプル前の位置（小数）に値を足す。両隣の 2 点に距離で振り分ける。
    // 弦のループの途中の点を直接動かす（フレットへの当たり）のに使う
    void addAt(float delay, float value)
    {
        const auto whole = static_cast<std::size_t>(delay);
        const float f = delay - static_cast<float>(whole);
        buffer_[(writePos_ - whole) & mask_] += (1.0f - f) * value;
        buffer_[(writePos_ - whole - 1) & mask_] += f * value;
    }

    // バッファ全体を k 倍する（鳴っている弦を弾き直すとき、前の振動を弱めるのに使う）
    void scale(float k)
    {
        for (auto& v : buffer_)
            v *= k;
    }

    // 小数遅延を 3 次ラグランジュ補間で読む（delay >= 2）。
    // 周りの 4 点を通る 3 次式で補間するので、線形補間より高域の誤差がずっと小さい。
    // ループの外（1 回しか通らない処理）で小数遅延が欲しいときに使う。
    float readCubic(float delay) const
    {
        const auto whole = static_cast<std::size_t>(delay);
        const float f = delay - static_cast<float>(whole);
        const float xm1 = readInt(whole - 1);
        const float x0 = readInt(whole);
        const float x1 = readInt(whole + 1);
        const float x2 = readInt(whole + 2);
        const float cm1 = -f * (f - 1.0f) * (f - 2.0f) / 6.0f;
        const float c0 = (f + 1.0f) * (f - 1.0f) * (f - 2.0f) / 2.0f;
        const float c1 = -(f + 1.0f) * f * (f - 2.0f) / 2.0f;
        const float c2 = (f + 1.0f) * f * (f - 1.0f) / 6.0f;
        return cm1 * xm1 + c0 * x0 + c1 * x1 + c2 * x2;
    }

    // 小数遅延を線形補間で読む。
    // 注意: 線形補間は高域を削る副作用があるので、弦ループの中では使わない
    //       （弦ループでは readInt + Thiran オールパスを使う）。
    //       ビブラートなど遅延を動かす用途のために残してある。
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
