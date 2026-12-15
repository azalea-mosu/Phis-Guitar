#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>

namespace ids {
// パラメータ ID は保存データのキーになるので、一度決めたら変えない。
constexpr const char* sustain = "sustain";
constexpr const char* damping = "damping";
constexpr const char* stiffness = "stiffness";
constexpr const char* pluckPos = "pluckPos";
constexpr const char* brightness = "brightness";
constexpr const char* output = "output";
constexpr const char* selector = "selector";
constexpr const char* volume = "volume";
constexpr const char* tone1 = "tone1";
constexpr const char* tone2 = "tone2";
constexpr const char* pickupHeight = "pickupHeight";
constexpr const char* cable = "cable";
} // namespace ids

PhisGuitarProcessor::PhisGuitarProcessor()
    // コンストラクタの「初期化リスト」: 基底クラスとメンバーをここで初期化する。
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true))
    , apvts(*this, nullptr, "PARAMS", createParameterLayout())
{
    sustainParam_ = apvts.getRawParameterValue(ids::sustain);
    dampingParam_ = apvts.getRawParameterValue(ids::damping);
    stiffnessParam_ = apvts.getRawParameterValue(ids::stiffness);
    pluckPosParam_ = apvts.getRawParameterValue(ids::pluckPos);
    brightnessParam_ = apvts.getRawParameterValue(ids::brightness);
    outputParam_ = apvts.getRawParameterValue(ids::output);
    selectorParam_ = apvts.getRawParameterValue(ids::selector);
    volumeParam_ = apvts.getRawParameterValue(ids::volume);
    tone1Param_ = apvts.getRawParameterValue(ids::tone1);
    tone2Param_ = apvts.getRawParameterValue(ids::tone2);
    pickupHeightParam_ = apvts.getRawParameterValue(ids::pickupHeight);
    cableParam_ = apvts.getRawParameterValue(ids::cable);
}

juce::AudioProcessorValueTreeState::ParameterLayout PhisGuitarProcessor::createParameterLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;

    // NormalisableRange(最小, 最大, 刻み, スキュー): スキュー < 1 だと小さい値側が細かく操作できる
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::sustain, 1 }, "Sustain",
        NormalisableRange<float>(0.5f, 20.0f, 0.01f, 0.5f), 6.0f,
        AudioParameterFloatAttributes().withLabel("s")));

    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::damping, 1 }, "Damping",
        NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.5f));

    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::stiffness, 1 }, "Stiffness",
        NormalisableRange<float>(0.0f, 3.0f, 0.01f), 1.0f,
        AudioParameterFloatAttributes().withLabel("x")));

    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::pluckPos, 1 }, "Pick Position",
        NormalisableRange<float>(0.03f, 0.5f, 0.001f), 0.13f));

    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::brightness, 1 }, "Pick Brightness",
        NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.5f));

    // ---- ピックアップと回路（実機のストラトと同じ操作部） ----
    // AudioParameterChoice: 選択肢から 1 つを選ぶパラメータ。値は 0 始まりの番号
    layout.add(std::make_unique<AudioParameterChoice>(
        ParameterID { ids::selector, 1 }, "Pickup",
        StringArray { "1: Bridge", "2: Bridge + Middle", "3: Middle", "4: Middle + Neck", "5: Neck" }, 4));

    // ボリュームとトーンは実機のつまみと同じ 0〜10 表記
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::volume, 1 }, "Volume", NormalisableRange<float>(0.0f, 10.0f, 0.01f), 10.0f));
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::tone1, 1 }, "Tone 1 (Neck)", NormalisableRange<float>(0.0f, 10.0f, 0.01f), 10.0f));
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::tone2, 1 }, "Tone 2 (Mid/Bridge)", NormalisableRange<float>(0.0f, 10.0f, 0.01f), 10.0f));

    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::pickupHeight, 1 }, "Pickup Height",
        NormalisableRange<float>(1.5f, 5.0f, 0.01f), 2.5f,
        AudioParameterFloatAttributes().withLabel("mm")));

    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::cable, 1 }, "Cable",
        NormalisableRange<float>(50.0f, 2000.0f, 1.0f, 0.5f), 400.0f,
        AudioParameterFloatAttributes().withLabel("pF")));

    // 出力は「ケーブルの先の電圧」で 0 dBFS = 1V。アンプシミュの入力に合わせて調整する
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::output, 1 }, "Output",
        NormalisableRange<float>(-24.0f, 12.0f, 0.1f), 0.0f,
        AudioParameterFloatAttributes().withLabel("dB")));

    return layout;
}

bool PhisGuitarProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    // 中身はモノラル（ギターの DI）。Cubase のインストゥルメントトラックで
    // 扱いやすいようステレオも許し、その場合は両チャンネルに同じ信号を出す。
    const auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo();
}

void PhisGuitarProcessor::prepareToPlay(double sampleRate, int maximumExpectedSamplesPerBlock)
{
    guitar_.prepare(sampleRate);
    // 作業領域はここで確保。processBlock では確保しない。
    mono_.assign(static_cast<std::size_t>(std::max(maximumExpectedSamplesPerBlock, 32)), 0.0f);

    outputGain_.reset(sampleRate, 0.05);
    outputGain_.setCurrentAndTargetValue(juce::Decibels::decibelsToGain(outputParam_->load()));
    keyboardState.reset();
}

void PhisGuitarProcessor::handleMidi(const juce::MidiMessage& m)
{
    if (m.isNoteOn())
        guitar_.noteOn(m.getNoteNumber(), m.getFloatVelocity());
    else if (m.isNoteOff())
        guitar_.noteOff(m.getNoteNumber());
    else if (m.isAllNotesOff() || m.isAllSoundOff())
        guitar_.allNotesOff();
}

void PhisGuitarProcessor::renderRange(juce::AudioBuffer<float>& buffer, int start, int end)
{
    // ホストが prepareToPlay で予告したより大きいブロックを渡してきても
    // 壊れないよう、作業領域のサイズずつ区切って処理する。
    const int chunkMax = static_cast<int>(mono_.size());
    while (start < end) {
        const int n = std::min(end - start, chunkMax);
        guitar_.render(mono_.data(), n);

        for (int i = 0; i < n; ++i)
            mono_[static_cast<std::size_t>(i)] *= outputGain_.getNextValue();

        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            buffer.copyFrom(ch, start, mono_.data(), n);

        start += n;
    }
}

void PhisGuitarProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    // 極小の浮動小数(デノーマル)は CPU 負荷が跳ね上がるので 0 扱いにする。
    // 減衰し続ける弦モデルでは特に重要。
    juce::ScopedNoDenormals noDenormals;

    // 画面鍵盤の操作を MIDI バッファに混ぜる
    keyboardState.processNextMidiBuffer(midi, 0, buffer.getNumSamples(), true);

    // パラメータをブロック先頭で反映
    phis::GuitarParams params;
    params.sustainT60 = sustainParam_->load();
    params.damping = dampingParam_->load();
    params.stiffness = stiffnessParam_->load();
    params.pluckPosition = pluckPosParam_->load();
    params.brightness = brightnessParam_->load();
    params.pickupHeightMm = pickupHeightParam_->load();
    params.controls.selector = static_cast<int>(selectorParam_->load()) + 1; // 0 始まり → 1〜5
    params.controls.volume = volumeParam_->load() / 10.0f;
    params.controls.tone1 = tone1Param_->load() / 10.0f;
    params.controls.tone2 = tone2Param_->load() / 10.0f;
    params.controls.cablePf = cableParam_->load();
    guitar_.setParams(params);
    outputGain_.setTargetValue(juce::Decibels::decibelsToGain(outputParam_->load()));

    buffer.clear();

    // MIDI イベントの位置（ブロック内のサンプル位置）で正確に発音させる。
    // イベントとイベントの間を区切ってレンダリングし、境目で MIDI を処理する。
    const int numSamples = buffer.getNumSamples();
    int pos = 0;
    for (const auto metadata : midi) {
        const int eventPos = std::clamp(metadata.samplePosition, 0, numSamples);
        renderRange(buffer, pos, eventPos);
        pos = eventPos;
        handleMidi(metadata.getMessage());
    }
    renderRange(buffer, pos, numSamples);
}

juce::AudioProcessorEditor* PhisGuitarProcessor::createEditor()
{
    return new PhisGuitarEditor(*this);
}

void PhisGuitarProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    // パラメータを XML にして Cubase のプロジェクトファイルに埋め込んでもらう
    if (auto xml = apvts.copyState().createXml())
        copyXmlToBinary(*xml, destData);
}

void PhisGuitarProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary(data, sizeInBytes))
        if (xml->hasTagName(apvts.state.getType()))
            apvts.replaceState(juce::ValueTree::fromXml(*xml));
}

// JUCE が「このプラグインのインスタンスを作る関数」として呼ぶ入口
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new PhisGuitarProcessor();
}
