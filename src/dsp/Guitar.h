#pragma once
// ============================================================================
// Guitar: 6 本の弦をまとめ、MIDI ノートを「どの弦の何フレットか」に割り当てる
//
// ギターは「弦 1 本につき同時に 1 音」しか出せない。シンセのボイス管理と違い、
// 同じ弦で新しい音を弾けば前の音は止まる。これを最初から構造に入れておく。
// JUCE に依存しない純粋な C++ なので、プラグインからも WAV 書き出しツールからも使える。
// ============================================================================

#include "GuitarString.h"

#include <array>
#include <cstdint>

namespace phis {

struct GuitarParams {
    float sustainT60 = 6.0f;
    float pluckPosition = 0.13f;
    float brightness = 0.5f;
};

class Guitar {
public:
    // constexpr: コンパイル時に決まる定数。配列サイズなどに使える。
    static constexpr int kNumStrings = 6;
    static constexpr int kNumFrets = 22;

    void prepare(double sampleRate);
    void setParams(const GuitarParams& params);

    void noteOn(int midiNote, float velocity);
    void noteOff(int midiNote);
    void allNotesOff();

    // numSamples 分のモノラル信号を out に書く（上書き）
    void render(float* out, int numSamples);

private:
    int chooseString(int midiNote) const;

    // 6 弦 (低音 E) → 1 弦 (高音 E) の開放弦の MIDI ノート番号
    std::array<int, kNumStrings> openNotes_ { 40, 45, 50, 55, 59, 64 };
    std::array<GuitarString, kNumStrings> strings_;
    // 各弦で今押さえている（鍵盤を押している）ノート。-1 なら押さえていない
    std::array<int, kNumStrings> heldNote_ { -1, -1, -1, -1, -1, -1 };

    GuitarParams params_;
    std::uint32_t pluckCounter_ = 0;
};

} // namespace phis
