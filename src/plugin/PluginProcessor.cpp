#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace ids {
// パラメータ ID は保存データのキーになるので、一度決めたら変えない。
constexpr const char* sustain = "sustain";
constexpr const char* damping = "damping";
constexpr const char* stiffness = "stiffness";
constexpr const char* pluckPos = "pluckPos";
constexpr const char* brightness = "brightness";
constexpr const char* output = "output";
constexpr const char* model = "model";
constexpr const char* selector = "selector";
constexpr const char* teleSelector = "teleSelector";
constexpr const char* volume = "volume";
constexpr const char* tone1 = "tone1";
constexpr const char* tone2 = "tone2";
constexpr const char* pickupHeight = "pickupHeight";
constexpr const char* cable = "cable";
constexpr const char* palmMute = "palmMute";
constexpr const char* pitchGlide = "pitchGlide";
constexpr const char* vibratoDepth = "vibratoDepth";
constexpr const char* vibratoRate = "vibratoRate";
constexpr const char* bendRange = "bendRange";
constexpr const char* legato = "legato";
constexpr const char* arm = "arm";
constexpr const char* armRange = "armRange";
constexpr const char* wheelMode = "wheelMode";
constexpr const char* stringMode = "stringMode";
constexpr const char* fretBuzz = "fretBuzz";
constexpr const char* sympathetic = "sympathetic";
constexpr const char* hum = "hum";
constexpr const char* fingerNoise = "fingerNoise";
constexpr const char* deadStrum = "deadStrum";
constexpr const char* take = "take";
constexpr const char* humFreq = "humFreq";
constexpr const char* pickupLevel[3] = { "bridgeLevel", "middleLevel", "neckLevel" };
constexpr const char* stringLevel[6] = { "str6Level", "str5Level", "str4Level", "str3Level", "str2Level", "str1Level" };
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
    modelParam_ = apvts.getRawParameterValue(ids::model);
    selectorParam_ = apvts.getRawParameterValue(ids::selector);
    teleSelectorParam_ = apvts.getRawParameterValue(ids::teleSelector);
    volumeParam_ = apvts.getRawParameterValue(ids::volume);
    tone1Param_ = apvts.getRawParameterValue(ids::tone1);
    tone2Param_ = apvts.getRawParameterValue(ids::tone2);
    pickupHeightParam_ = apvts.getRawParameterValue(ids::pickupHeight);
    cableParam_ = apvts.getRawParameterValue(ids::cable);
    palmMuteParam_ = apvts.getRawParameterValue(ids::palmMute);
    pitchGlideParam_ = apvts.getRawParameterValue(ids::pitchGlide);
    vibratoDepthParam_ = apvts.getRawParameterValue(ids::vibratoDepth);
    vibratoRateParam_ = apvts.getRawParameterValue(ids::vibratoRate);
    bendRangeParam_ = apvts.getRawParameterValue(ids::bendRange);
    legatoParam_ = apvts.getRawParameterValue(ids::legato);
    armParam_ = apvts.getRawParameterValue(ids::arm);
    armRangeParam_ = apvts.getRawParameterValue(ids::armRange);
    wheelModeParam_ = apvts.getRawParameterValue(ids::wheelMode);
    stringModeParam_ = apvts.getRawParameterValue(ids::stringMode);
    fretBuzzParam_ = apvts.getRawParameterValue(ids::fretBuzz);
    sympatheticParam_ = apvts.getRawParameterValue(ids::sympathetic);
    humParam_ = apvts.getRawParameterValue(ids::hum);
    fingerNoiseParam_ = apvts.getRawParameterValue(ids::fingerNoise);
    deadStrumParam_ = apvts.getRawParameterValue(ids::deadStrum);
    takeParam_ = apvts.getRawParameterValue(ids::take);
    humFreqParam_ = apvts.getRawParameterValue(ids::humFreq);
    for (int k = 0; k < 3; ++k)
        pickupLevelParam_[k] = apvts.getRawParameterValue(ids::pickupLevel[k]);
    for (int s = 0; s < 6; ++s)
        stringLevelParam_[s] = apvts.getRawParameterValue(ids::stringLevel[s]);
}

juce::AudioProcessorValueTreeState::ParameterLayout PhisGuitarProcessor::createParameterLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;

    // NormalisableRange(最小, 最大, 刻み, スキュー): スキュー < 1 だと小さい値側が細かく操作できる
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::sustain, 1 }, "Sustain",
        NormalisableRange<float>(0.5f, 60.0f, 0.01f, 0.5f), 40.0f,
        AudioParameterFloatAttributes().withLabel("s")));

    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::damping, 1 }, "Damping",
        NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.28f));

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

    // ---- ピックアップと回路（実機と同じ操作部） ----
    // AudioParameterChoice: 選択肢から 1 つを選ぶパラメータ。値は 0 始まりの番号
    layout.add(std::make_unique<AudioParameterChoice>(
        ParameterID { ids::selector, 1 }, "Pickup",
        StringArray { "1: Bridge", "2: Bridge + Middle", "3: Middle", "4: Middle + Neck", "5: Neck" }, 4));
    // ギターの種類。最初の値はストラトなので、これが無かった頃に保存したプロジェクトの音は変わらない
    layout.add(std::make_unique<AudioParameterChoice>(
        ParameterID { ids::model, 1 }, "Guitar", StringArray { "Stratocaster", "Telecaster" }, 0));
    // テレのセレクターは別のパラメータにする（数が違うので、共用すると切り替えたときに位置がずれる）
    layout.add(std::make_unique<AudioParameterChoice>(
        ParameterID { ids::teleSelector, 1 }, "Pickup (Tele)",
        StringArray { "1: Bridge", "2: Bridge + Neck", "3: Neck" }, 0));

    // ボリュームとトーンは実機のつまみと同じ 0〜10 表記
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::volume, 1 }, "Volume", NormalisableRange<float>(0.0f, 10.0f, 0.01f), 10.0f));
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::tone1, 1 }, "Tone 1 (Neck) / Tele Tone", NormalisableRange<float>(0.0f, 10.0f, 0.01f), 10.0f));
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

    // ---- 演奏 ----
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::palmMute, 1 }, "Palm Mute", NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.0f));
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::pitchGlide, 1 }, "Pitch Glide",
        NormalisableRange<float>(0.0f, 3.0f, 0.01f), 1.0f, AudioParameterFloatAttributes().withLabel("x")));
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::vibratoDepth, 1 }, "Vibrato Depth",
        NormalisableRange<float>(0.0f, 100.0f, 0.1f), 40.0f, AudioParameterFloatAttributes().withLabel("cent")));
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::vibratoRate, 1 }, "Vibrato Rate",
        NormalisableRange<float>(2.0f, 9.0f, 0.01f), 5.5f, AudioParameterFloatAttributes().withLabel("Hz")));
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::bendRange, 1 }, "Bend Range",
        NormalisableRange<float>(1.0f, 12.0f, 1.0f), 2.0f, AudioParameterFloatAttributes().withLabel("st")));
    // アーム: 0 = 触れていない、-1 = いっぱいまで押し下げる、+1 = 引き上げる
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::arm, 1 }, "Arm", NormalisableRange<float>(-1.0f, 1.0f, 0.001f), 0.0f));
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::armRange, 1 }, "Arm Range",
        NormalisableRange<float>(1.0f, 8.0f, 0.1f), 4.0f, AudioParameterFloatAttributes().withLabel("st")));
    layout.add(std::make_unique<AudioParameterChoice>(
        ParameterID { ids::wheelMode, 1 }, "Pitch Wheel", StringArray { "Wheel: Bend", "Wheel: Arm" }, 0));
    // AudioParameterBool: オン / オフのパラメータ
    layout.add(std::make_unique<AudioParameterBool>(ParameterID { ids::legato, 1 }, "Auto Legato", true));
    layout.add(std::make_unique<AudioParameterChoice>(
        ParameterID { ids::stringMode, 1 }, "String Select", StringArray { "Auto", "MIDI Channel" }, 0));

    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::fretBuzz, 1 }, "Fret Buzz",
        NormalisableRange<float>(0.0f, 1.0f, 0.001f), phis::GuitarParams {}.fretBuzz));
    // 共鳴: ブリッジを通した弦どうしのつながりの強さ（弾いていない開放弦が鳴る）。0 で切る
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::sympathetic, 1 }, "Sympathetic",
        NormalisableRange<float>(0.0f, 2.0f, 0.01f), phis::GuitarParams {}.sympathetic));

    // ハム（電源ノイズ）。0 で無し、0.5 で実機の録音と同じくらい
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::hum, 1 }, "Hum", NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.0f));
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::fingerNoise, 1 }, "Finger Noise", NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.0f));
    // ブラッシングの和音で、ピックが次の弦に当たるまでの時間。0 で全部同時
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID { ids::deadStrum, 1 }, "Dead Strum",
        NormalisableRange<float>(0.0f, 15.0f, 0.1f), phis::GuitarParams {}.strumMs, AudioParameterFloatAttributes().withLabel("ms")));
    layout.add(std::make_unique<AudioParameterInt>(ParameterID { ids::take, 1 }, "Take", 1, 8, 1)); // ダブリング用
    layout.add(std::make_unique<AudioParameterChoice>(
        ParameterID { ids::humFreq, 1 }, "Hum Freq", StringArray { "50 Hz", "60 Hz" }, 0));

    // ピックアップごと・弦ごとの出力。初期値は GuitarParams の値（実機の録音から）を使う
    {
        const phis::GuitarParams defaults;
        const char* pickupNames[3] = { "Bridge PU Level", "Middle PU Level", "Neck PU Level" };
        for (int k = 0; k < 3; ++k)
            layout.add(std::make_unique<AudioParameterFloat>(
                ParameterID { ids::pickupLevel[k], 1 }, pickupNames[k],
                NormalisableRange<float>(-6.0f, 12.0f, 0.1f), defaults.pickupLevelDb[static_cast<std::size_t>(k)],
                AudioParameterFloatAttributes().withLabel("dB")));
        for (int s = 0; s < 6; ++s)
            layout.add(std::make_unique<AudioParameterFloat>(
                ParameterID { ids::stringLevel[s], 1 }, "String " + String(6 - s) + " Level",
                NormalisableRange<float>(-6.0f, 6.0f, 0.1f), defaults.stringLevelDb[static_cast<std::size_t>(s)],
                AudioParameterFloatAttributes().withLabel("dB")));
    }

    // 出力は「ケーブルの先の電圧」で 0 dBFS = 2.5V（kOutputTrim の説明）。アンプシミュの入力に合わせて調整する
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
    guitar_->prepare(sampleRate);
    clearPlayingState(sampleRate);
    // 作業領域はここで確保。processBlock では確保しない。
    mono_.assign(static_cast<std::size_t>(std::max(maximumExpectedSamplesPerBlock, 32)), 0.0f);

}

void PhisGuitarProcessor::clearPlayingState(double sampleRate)
{
    takeTiming_.prepare(sampleRate);
    pendingFirst_ = pendingCount_ = 0;
    clock_ = liveEvents_ = 0;
    outputGain_.reset(sampleRate, 0.05);
    outputGain_.setCurrentAndTargetValue(juce::Decibels::decibelsToGain(outputParam_->load()));
    keyboardState.reset();
}

void PhisGuitarProcessor::restartEngine()
{
    const double sampleRate = getSampleRate();
    if (sampleRate <= 0.0)
        return; // まだ一度も準備されていない
    // 変数を 1 つずつ初期値に戻すと、戻し忘れがあったときに直らない。新しい音源を作って、丸ごと取り替える。
    // 作るのには時間がかかるので、今の音源を鳴らしたまま先に用意しておく
    auto fresh = std::make_unique<phis::Guitar>();
    fresh->prepare(sampleRate);

    // 音を作るスレッドが使っている最中に取り替えると壊れる。
    // suspendProcessing(true) から戻ったときには、処理中のブロックは終わっていて、次のブロックは始まらない
    const bool wasSuspended = isSuspended();
    suspendProcessing(true);
    std::swap(guitar_, fresh);
    keyboardState.allNotesOff(0); // 画面の鍵盤の、押したままの表示も戻す
    clearPlayingState(sampleRate);
    currentArticulation.store(0);
    currentStrings.store(0);
    for (auto& d : fretDisplay)
        d.store(0);
    suspendProcessing(wasSuspended);
} // 古い音源は、ここで fresh と一緒に片付けられる（音を作るスレッドの外なので、時間がかかってもよい）

void PhisGuitarProcessor::handleMidi(const juce::MidiMessage& m)
{
    // MIDI の割り当て:
    //   ノート         → 弦とフレット（チャンネルはベンドの適用先 / 弦指定モードで使う）
    //   ピッチベンド   → チョーキング（チャンネルごと）。Pitch Wheel を Arm にするとアーム（全弦）
    //   CC1  (モジュレーション) → ビブラートの深さ
    //   CC2  (ブレス) → パームミュートの深さ（つまみと比べて大きいほうが効く）
    //   CC64 (サステインペダル) → レットリング
    //   C0〜B0 のノート → キースイッチ（奏法と弦の切り替え。phis::Guitar::noteOn の中で判断する）
    const int ch = m.getChannel();
    if (m.isNoteOn())
        guitar_->noteOn(m.getNoteNumber(), m.getFloatVelocity(), ch);
    else if (m.isNoteOff())
        guitar_->noteOff(m.getNoteNumber(), ch);
    else if (m.isPitchWheel())
        guitar_->pitchBend(ch, static_cast<float>(m.getPitchWheelValue() - 8192) / 8192.0f);
    else if (m.isControllerOfType(1))
        guitar_->modWheel(static_cast<float>(m.getControllerValue()) / 127.0f);
    else if (m.isControllerOfType(2))
        guitar_->palmMuteControl(static_cast<float>(m.getControllerValue()) / 127.0f);
    else if (m.isSustainPedalOn())
        guitar_->sustainPedal(true);
    else if (m.isSustainPedalOff())
        guitar_->sustainPedal(false);
    else if (m.isAllNotesOff() || m.isAllSoundOff())
        guitar_->allNotesOff();
}

std::int64_t PhisGuitarProcessor::songPosition(int samplePosition)
{
    // 四分音符の 1/96（120BPM で約 5ms）刻みの番号にする。再生を始める位置によって 1 サンプルほど前後しても、同じ番号になる
    if (auto* head = getPlayHead())
        if (const auto position = head->getPosition(); position && position->getIsPlaying())
            if (const auto ppq = position->getPpqPosition(), bpm = position->getBpm(); ppq && bpm)
                return std::llround((*ppq + samplePosition * *bpm / (60.0 * getSampleRate())) * 96.0);
    return ++liveEvents_;
}

void PhisGuitarProcessor::enqueueMidi(const juce::MidiMessage& m, int samplePosition, int take)
{
    using Kind = phis::TakeTiming::Kind;
    if (m.getRawDataSize() > 3)
        return; // システムエクスクルーシブなど、長いメッセージは使わない
    const auto kind = m.isNoteOn() ? Kind::noteOn : m.isNoteOff() ? Kind::noteOff : Kind::control;
    if (pendingCount_ == kMaxPending)
        playFirstPending(); // あふれそうなときは、早めに処理して捨てない
    auto& slot = pending_[(pendingFirst_ + pendingCount_) % kMaxPending];
    slot.time = takeTiming_.schedule(clock_ + samplePosition, kind, take > 1 && kind != Kind::control ? songPosition(samplePosition) : 0, take);
    slot.message = m;
    ++pendingCount_;
}

void PhisGuitarProcessor::playFirstPending()
{
    const auto& first = pending_[pendingFirst_];
    pendingFirst_ = (pendingFirst_ + 1) % kMaxPending;
    --pendingCount_;
    handleMidi(first.message);
}

void PhisGuitarProcessor::renderRange(juce::AudioBuffer<float>& buffer, int start, int end)
{
    // ホストが prepareToPlay で予告したより大きいブロックを渡してきても
    // 壊れないよう、作業領域のサイズずつ区切って処理する。
    const int chunkMax = static_cast<int>(mono_.size());
    while (start < end) {
        const int n = std::min(end - start, chunkMax);
        guitar_->render(mono_.data(), n);

        for (int i = 0; i < n; ++i)
            mono_[static_cast<std::size_t>(i)] *= phis::Guitar::kOutputTrim * outputGain_.getNextValue();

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
    const bool tele = modelParam_->load() > 0.5f;
    params.controls.model = tele ? phis::GuitarModel::tele : phis::GuitarModel::strat;
    params.controls.selector = static_cast<int>((tele ? teleSelectorParam_ : selectorParam_)->load()) + 1; // 0 始まり → 1〜5（テレは 1〜3）
    params.controls.volume = volumeParam_->load() / 10.0f;
    params.controls.tone1 = tone1Param_->load() / 10.0f;
    params.controls.tone2 = tone2Param_->load() / 10.0f;
    params.controls.cablePf = cableParam_->load();
    params.palmMute = palmMuteParam_->load();
    params.pitchGlide = pitchGlideParam_->load();
    params.vibratoDepthCents = vibratoDepthParam_->load();
    params.vibratoRateHz = vibratoRateParam_->load();
    params.bendRangeSemitones = bendRangeParam_->load();
    params.arm = armParam_->load();
    params.armRangeSemitones = armRangeParam_->load();
    params.wheelIsArm = wheelModeParam_->load() > 0.5f;
    params.autoLegato = legatoParam_->load() > 0.5f;
    params.stringMode = static_cast<int>(stringModeParam_->load());
    params.fretBuzz = fretBuzzParam_->load();
    params.sympathetic = sympatheticParam_->load();
    params.humLevel = humParam_->load();
    params.fingerNoise = fingerNoiseParam_->load();
    params.strumMs = deadStrumParam_->load();
    params.take = juce::roundToInt(takeParam_->load());
    params.humFreqHz = humFreqParam_->load() > 0.5f ? 60 : 50;
    for (std::size_t k = 0; k < 3; ++k)
        params.pickupLevelDb[k] = pickupLevelParam_[k]->load();
    for (std::size_t s = 0; s < 6; ++s)
        params.stringLevelDb[s] = stringLevelParam_[s]->load();
    guitar_->setParams(params);
    outputGain_.setTargetValue(juce::Decibels::decibelsToGain(outputParam_->load()));

    buffer.clear();

    // MIDI イベントの位置（ブロック内のサンプル位置）で正確に発音させる。
    // イベントとイベントの間を区切ってレンダリングし、境目で MIDI を処理する。
    const int numSamples = buffer.getNumSamples();
    const int keyswitchWindow = static_cast<int>(0.005 * getSampleRate()); // 5ms
    const auto isSwitch = [](const juce::MidiMessage& m) { // 奏法を変えるもの: キースイッチとパームミュート
        return m.isControllerOfType(2) || (m.isNoteOn() && m.getNoteNumber() >= phis::Guitar::kKeyswitchFirst && m.getNoteNumber() <= phis::Guitar::kKeyswitchLast);
    };
    for (const auto metadata : midi) {
        const int eventPos = std::clamp(metadata.samplePosition, 0, numSamples);
        // キースイッチ（とパームミュートの CC2）を音と同じ位置に置くと、ホストがどちらを先に渡すかは決まっていない。
        // 音が先に来ると指定がまったく効かなかったので、すぐ後（5ms 以内）に届くキースイッチは先に反映する。
        // （あとで同じキースイッチをもう一度処理しても、結果は変わらない）
        if (metadata.getMessage().isNoteOn() && !isSwitch(metadata.getMessage()))
            for (auto it = midi.findNextSamplePosition(metadata.samplePosition); it != midi.cend(); ++it) {
                const auto next = *it;
                if (next.samplePosition > metadata.samplePosition + keyswitchWindow)
                    break;
                if (isSwitch(next.getMessage()))
                    enqueueMidi(next.getMessage(), eventPos, params.take);
            }
        enqueueMidi(metadata.getMessage(), eventPos, params.take);
    }
    // 並べた MIDI のうち、このブロックの中で鳴らすものを、時刻どおりに処理する（残りは次のブロックで）
    int pos = 0;
    while (pendingCount_ > 0 && pending_[pendingFirst_].time < clock_ + numSamples) {
        const int eventPos = std::clamp(static_cast<int>(pending_[pendingFirst_].time - clock_), pos, numSamples);
        renderRange(buffer, pos, eventPos);
        pos = eventPos;
        playFirstPending();
    }
    renderRange(buffer, pos, numSamples);
    clock_ += numSamples;
    currentArticulation.store(static_cast<int>(guitar_->articulation()));
    currentStrings.store(guitar_->selectedStrings());
    for (int s = 0; s < phis::Guitar::kNumStrings; ++s)
        fretDisplay[static_cast<std::size_t>(s)].store(guitar_->fretDisplay(s).pack());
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
