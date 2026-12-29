#pragma once
// ============================================================================
// GuitarView: 基本画面。ギター本体の絵の上で、実物と同じ操作部だけを動かす
//   ストラト: 5 点セレクター、ボリューム、トーン 2 つ
//   テレ:     3 点セレクター、ボリューム、トーン 1 つ
// 弾いている弦とフレットは、指板の上の丸と、下の欄に出る。
//
// 絵は画像ファイルではなく、ミリ単位の座標から描いている。フレットとピックアップの位置は、音の計算に使っている値に合わせてある。
// ============================================================================

#include "PluginProcessor.h"

#include <array>
#include <memory>

class GuitarView final : public juce::Component {
public:
    explicit GuitarView(PhisGuitarProcessor&);
    ~GuitarView() override;

    void resized() override;

    void setModel(phis::GuitarModel model); // 絵と操作部を切り替える
    void refresh();                         // 1 秒に何回か呼ぶ: 弦とフレットの表示を新しくする

private:
    using Attachment = juce::AudioProcessorValueTreeState::SliderAttachment;

    // 実物のつまみとセレクターに似せて描く
    struct Look final : juce::LookAndFeel_V4 {
        bool tele = false;
        void drawRotarySlider(juce::Graphics&, int x, int y, int width, int height, float position, float startAngle, float endAngle, juce::Slider&) override;
        void drawLinearSlider(juce::Graphics&, int x, int y, int width, int height, float position, float, float, juce::Slider::SliderStyle, juce::Slider&) override;
        int getSliderThumbRadius(juce::Slider&) override { return 9; }
    };

    // 動かない部分（ボディ、指板、金具）。描くのに時間がかかるので、一度描いた画像を使い回す
    struct Body final : juce::Component {
        bool tele = false;
        int selector = 0; // いま使っているピックアップを明るく描くため（0 始まり）
        void paint(juce::Graphics&) override;
    };

    // 動く部分（弦と、押さえている位置の丸）
    struct Strings final : juce::Component {
        std::array<phis::FretDisplay, phis::Guitar::kNumStrings> state {};
        void paint(juce::Graphics&) override;
    };

    PhisGuitarProcessor& processor_;
    Look look_; // 使う部品より先に宣言する（後に破棄される）
    Body body_;
    Strings strings_;
    juce::Slider volume_, tone1_, tone2_, stratSelector_, teleSelector_;
    std::unique_ptr<Attachment> volumeAttachment_, tone1Attachment_, tone2Attachment_, stratSelectorAttachment_, teleSelectorAttachment_;

    std::array<std::uint32_t, phis::Guitar::kNumStrings> lastCount_ {}; // 前に見たときの、弾いた回数
    std::array<juce::uint32, phis::Guitar::kNumStrings> showUntil_ {};  // 短い音も、この時刻までは表示する [ミリ秒]

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(GuitarView)
};
