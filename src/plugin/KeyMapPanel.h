#pragma once
// ============================================================================
// KeyMapPanel: キーマップの表（どの鍵盤でどの奏法・弦になるか、ほかの操作は何でするか）
//   「Key Map」ボタンで、つまみの上に重ねて開く。いま選ばれている行が光り、行を押すと切り替わる。
// ============================================================================

#include "dsp/Guitar.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <functional>
#include <vector>

class KeyMapPanel final : public juce::Component {
public:
    KeyMapPanel();

    void paint(juce::Graphics&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;

    // いまの奏法と弦（キースイッチの番号 0〜11）。変わったときだけ描き直す
    void setActive(int articulationIndex, int stringIndex);

    // 行が押されたときに呼ぶ関数。何をするかは、この表を持つ側（エディター）が決める
    std::function<void(int keyswitchIndex)> onSelect;

private:
    struct Row {
        juce::String key, midi, name, how;
        int keyswitch = -1; // キースイッチの番号。-1 = 見出しや、鍵盤以外の操作
        bool heading = false;
    };

    int rowAt(juce::Point<int> position) const; // その位置の行の番号。無ければ -1

    std::vector<Row> rows_;
    int activeArticulation_ = 0, activeString_ = 0, hovered_ = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(KeyMapPanel)
};
