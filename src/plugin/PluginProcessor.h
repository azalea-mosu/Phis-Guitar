#pragma once
// ============================================================================
// PluginProcessor: DAW (Cubase) と DSP をつなぐ「アダプタ」
//
// ここには音作りのロジックを置かない。やることは
//   - パラメータの定義と保存/復元
//   - MIDI を受け取って phis::Guitar に渡す
//   - phis::Guitar の出力をホストのバッファにコピー
// だけ。音のロジックは src/dsp/ に閉じ込めておく。
// ============================================================================

#include "dsp/Guitar.h"
#include "dsp/TakeTiming.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>

#include <array>
#include <atomic>
#include <memory>
#include <vector>

// juce::AudioProcessor を「継承」して、決められた関数を override（上書き）する。
// ホストはこれらの関数を呼んでプラグインを動かす。
class PhisGuitarProcessor final : public juce::AudioProcessor {
public:
    PhisGuitarProcessor();
    ~PhisGuitarProcessor() override = default;

    // ---- 再生前の準備 / 後始末 ----
    void prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void releaseResources() override { }
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;

    // ---- オーディオ処理の本体（オーディオスレッドから呼ばれる） ----
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock; // double 版はそのまま使う宣言（警告除け）

    // ---- エディタ（GUI） ----
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    // ---- プラグインの基本情報 ----
    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    // ---- プリセット（今は使わないので最小限） ----
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override { }
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override { }

    // ---- プロジェクト保存時の状態保存 / 復元 ----
    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // パラメータ一式。GUI からも参照するので public に置く。
    juce::AudioProcessorValueTreeState apvts;

    // 画面上の鍵盤の状態。GUI スレッドで押された鍵を processBlock で MIDI に変換する。
    juce::MidiKeyboardState keyboardState;

    // いまの奏法（phis::Articulation の番号）。オーディオスレッドが書き、GUI が表示のために読む
    std::atomic<int> currentArticulation { 0 };
    std::atomic<unsigned> currentStrings { 0 }; // キースイッチで指定した弦（ビット 0 = 6 弦 … ビット 5 = 1 弦、0 = 自動）
    std::array<std::atomic<std::uint32_t>, phis::Guitar::kNumStrings> fretDisplay {}; // 弦ごとの押さえ方（phis::FretDisplay をまとめた値）

    // 音が出なくなったときなどに、音源を新品に取り替える。つまみの設定はそのまま。GUI のスレッドから呼ぶ
    void restartEngine();

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    void handleMidi(const juce::MidiMessage& m);
    void renderRange(juce::AudioBuffer<float>& buffer, int start, int end);

    std::unique_ptr<phis::Guitar> guitar_ = std::make_unique<phis::Guitar>(); // restartEngine で丸ごと取り替えられるように、ポインタで持つ
    void clearPlayingState(double sampleRate); // 音源の外側にある、演奏の途中の状態を消す

    // 届いた MIDI は、鳴らす時刻（Take 2 以上では少し遅らせる）をつけてここに並べ、その時刻に handleMidi へ渡す。
    // 音を作るスレッドでメモリを確保しないよう、大きさは固定。先頭と個数だけを動かして、輪のように使い回す（リングバッファ）
    struct PendingMidi {
        std::int64_t time = 0;
        juce::MidiMessage message;
    };
    static constexpr std::size_t kMaxPending = 1024;
    std::array<PendingMidi, kMaxPending> pending_;
    std::size_t pendingFirst_ = 0, pendingCount_ = 0;
    phis::TakeTiming takeTiming_;
    std::int64_t clock_ = 0;       // 鳴らし始めてからのサンプル数
    std::int64_t liveEvents_ = 0;  // ホストが止まっているとき（手弾き）に、位置の代わりに使う通し番号
    void enqueueMidi(const juce::MidiMessage& m, int samplePosition, int take);
    void playFirstPending();
    std::int64_t songPosition(int samplePosition); // 曲の中の位置を表す整数
    std::vector<float> mono_; // phis::Guitar の出力を一旦受ける作業領域

    // パラメータの現在値へのポインタ。std::atomic は複数スレッドから
    // 安全に読み書きできる変数（GUI スレッドが書き、オーディオスレッドが読む）。
    std::atomic<float>* sustainParam_ = nullptr;
    std::atomic<float>* dampingParam_ = nullptr;
    std::atomic<float>* stiffnessParam_ = nullptr;
    std::atomic<float>* pluckPosParam_ = nullptr;
    std::atomic<float>* brightnessParam_ = nullptr;
    std::atomic<float>* outputParam_ = nullptr;
    std::atomic<float>* modelParam_ = nullptr;
    std::atomic<float>* selectorParam_ = nullptr;
    std::atomic<float>* teleSelectorParam_ = nullptr;
    std::atomic<float>* volumeParam_ = nullptr;
    std::atomic<float>* tone1Param_ = nullptr;
    std::atomic<float>* tone2Param_ = nullptr;
    std::atomic<float>* pickupHeightParam_ = nullptr;
    std::atomic<float>* cableParam_ = nullptr;
    std::atomic<float>* palmMuteParam_ = nullptr;
    std::atomic<float>* pitchGlideParam_ = nullptr;
    std::atomic<float>* vibratoDepthParam_ = nullptr;
    std::atomic<float>* vibratoRateParam_ = nullptr;
    std::atomic<float>* bendRangeParam_ = nullptr;
    std::atomic<float>* legatoParam_ = nullptr;
    std::atomic<float>* armParam_ = nullptr;
    std::atomic<float>* armRangeParam_ = nullptr;
    std::atomic<float>* wheelModeParam_ = nullptr;
    std::atomic<float>* stringModeParam_ = nullptr;
    std::atomic<float>* fretBuzzParam_ = nullptr;
    std::atomic<float>* sympatheticParam_ = nullptr;
    std::atomic<float>* humParam_ = nullptr;
    std::atomic<float>* fingerNoiseParam_ = nullptr;
    std::atomic<float>* deadStrumParam_ = nullptr;
    std::atomic<float>* takeParam_ = nullptr;
    std::atomic<float>* humFreqParam_ = nullptr;
    std::atomic<float>* pickupLevelParam_[3] {};  // ブリッジ, ミドル, ネック
    std::atomic<float>* stringLevelParam_[6] {};  // 6 弦 → 1 弦

    // 音量を急に変えるとプチッと鳴るので、数十 ms かけて滑らかに変える
    juce::SmoothedValue<float> outputGain_;

    // JUCE のマクロ: このクラスのコピーを禁止し、メモリリーク検出を有効にする
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PhisGuitarProcessor)
};
