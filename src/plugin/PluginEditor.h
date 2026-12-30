#pragma once
// ============================================================================
// PluginEditor: プラグインの画面
//   基本画面（GuitarView）: ギター本体の絵。セレクター、ボリューム、トーンと、弾いている弦・フレット
//   詳細設定（Settings ボタンで切り替え）: それ以外のつまみ
//   どちらの画面でも、下に奏法と弦のボタン、画面鍵盤（スタンドアロンでの試奏用）が出る
// ============================================================================

#include "GuitarView.h"
#include "KeyMapPanel.h"
#include "PluginProcessor.h"

#include <array>
#include <memory>

class PhisGuitarEditor final : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit PhisGuitarEditor(PhisGuitarProcessor&);
    ~PhisGuitarEditor() override = default;

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    // つまみ 1 個分の部品をまとめた構造体
    struct Knob {
        juce::Slider slider;
        juce::Label label;
        // Attachment がスライダーとパラメータを双方向に同期してくれる。
        // unique_ptr: 所有者が 1 人だけのポインタ。スコープを抜けると自動で delete される。
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    };

    void pressKeyswitch(int index); // その鍵盤を弾いたのと同じことをする（0 = C0 … 11 = B0）

    // 1 秒に 30 回、いまの奏法と弦を見に行く（オーディオスレッドから GUI を直接さわるのは禁止なので）
    void timerCallback() override;

    void showPage(bool settings);  // true = 詳細設定、false = ギターの画面

    static constexpr std::size_t kKnobsInFirstRow = 8; // 詳細設定の 1 段目。残りの 9 個が 2 段目
    // knobs_ / levelKnobs_ の番号（コンストラクタの defs の並び）。テレでは使えなくなるもの
    static constexpr std::size_t kArmKnob = 13, kArmRangeKnob = 14, kMiddleLevelKnob = 1;

    PhisGuitarProcessor& processor_;

    GuitarView guitarView_;     // 基本画面
    juce::Component settings_;  // 詳細設定の画面。下のつまみ類はこの上に置く（表示の切り替えが 1 回で済む）
    juce::TextButton settingsButton_ { "Settings" };
    juce::TextButton resetButton_ { "Reset" }; // 音源を新品に取り替える

    std::array<Knob, 18> knobs_;
    std::array<Knob, 12> levelKnobs_; // 3 段目: ピックアップごと・弦ごとの出力 + ブラッシングの時間差 + 弦ノイズ + ハム

    // ハムの周波数（50 / 60Hz）
    juce::ComboBox humFreq_;
    juce::Label humFreqLabel_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> humFreqAttachment_;

    // ギターの種類（ストラト / テレ）
    juce::ComboBox model_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> modelAttachment_;
    int shownModel_ = -1;  // いま画面に出しているギター（0 = ストラト、1 = テレ、-1 = まだ）
    void showModel(int model); // そのギターに付いている操作部だけを使えるようにする

    // 演奏: オン / オフはトグルボタン、弦の選び方はドロップダウン
    juce::ToggleButton legatoButton_ { "Auto Legato" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> legatoAttachment_;
    juce::ComboBox wheelMode_; // ピッチベンドホイールの使い道（チョーキング / アーム）
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> wheelModeAttachment_;
    juce::ComboBox stringMode_;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> stringModeAttachment_;

    // キースイッチのボタン 12 個。並びは鍵盤と同じ C0, C#0, … B0（奏法 5 つ + 弦 6 本 + 自動）
    // 選ばれているものが光る。押すと、その鍵盤を弾いたのと同じことになる
    static constexpr int kNumKeyswitches = phis::Guitar::kKeyswitchLast - phis::Guitar::kKeyswitchFirst + 1;
    // 標準のボタンは文字の大きさを高さから決めるので、2 行にするとはみ出す。文字の大きさだけを差し替える
    struct SmallButtonFont : juce::LookAndFeel_V4 {
        juce::Font getTextButtonFont(juce::TextButton&, int) override { return juce::Font(juce::FontOptions(13.0f)); }
    };
    SmallButtonFont smallButtonFont_; // ボタンより先に宣言する（メンバーは逆順に破棄されるので、ボタンより長生きする）
    std::array<juce::TextButton, kNumKeyswitches> keyswitches_;
    juce::Label articulationLabel_, stringLabel_; // ボタンの上の見出し
    juce::MidiKeyboardComponent keyboard_;

    juce::TextButton keyMapButton_ { "Key Map" }; // 押すたびに表を開閉する
    KeyMapPanel keyMap_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PhisGuitarEditor)
};
