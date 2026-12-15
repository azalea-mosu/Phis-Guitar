#pragma once
// 最小限の WAV 書き出し（16bit PCM, モノラル）。外部ライブラリを使わない。
// WAV は「RIFF ヘッダ + fmt チャンク + data チャンク」という単純な形式。
// 数値はリトルエンディアンで書く（Windows / x86 / ARM のネイティブ順と同じ）。

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace phis {

inline bool writeWav16(const std::string& path, const std::vector<float>& samples, int sampleRate)
{
    std::ofstream f(path, std::ios::binary);
    if (!f)
        return false;

    // ラムダ式: その場で定義する小さな関数。[&] は外側の変数（f）を参照で使う宣言。
    auto put32 = [&](std::uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto put16 = [&](std::uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };

    const auto dataBytes = static_cast<std::uint32_t>(samples.size() * 2);
    f.write("RIFF", 4);
    put32(36 + dataBytes);
    f.write("WAVE", 4);
    f.write("fmt ", 4);
    put32(16);                                     // fmt チャンクのサイズ
    put16(1);                                      // 1 = PCM
    put16(1);                                      // チャンネル数
    put32(static_cast<std::uint32_t>(sampleRate));
    put32(static_cast<std::uint32_t>(sampleRate * 2)); // 1 秒あたりのバイト数
    put16(2);                                      // 1 サンプルあたりのバイト数
    put16(16);                                     // ビット深度
    f.write("data", 4);
    put32(dataBytes);

    for (float x : samples) {
        const float clipped = std::clamp(x, -1.0f, 1.0f);
        put16(static_cast<std::uint16_t>(static_cast<std::int16_t>(std::lround(clipped * 32767.0f))));
    }
    return static_cast<bool>(f);
}

} // namespace phis
