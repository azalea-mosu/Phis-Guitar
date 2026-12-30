// ============================================================================
// GUI の配置のテスト: 画面を実際に組み立て、部品が全部見えているか・重なっていないかを調べる。
//   phis_tests_gui [画像の保存先.png]
// コンパイラが違うと結果が変わることがあった（Windows だけ奏法のボタンが消えた）ので、
// GitHub Actions の Windows でも走らせ、画像を成果物に残す。
// ============================================================================
#include "plugin/PluginEditor.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

namespace {
juce::String describe(const juce::Component& c)
{
    juce::String text;
    if (auto* button = dynamic_cast<const juce::Button*>(&c))
        text = button->getButtonText().replaceCharacter('\n', ' ');
    else if (auto* label = dynamic_cast<const juce::Label*>(&c))
        text = "label " + label->getText();
    return text + " [" + c.getBounds().toString() + "]";
}

int failures = 0;

// parent に直接のっている部品が、全部見えていて重なっていないか。TextButton の数を返す
// 絵のような、マウスで操作できない部品との重なりは数えない（操作部をその上にのせるため）
int checkChildren(const juce::Component& parent)
{
    int buttons = 0;
    std::vector<const juce::Component*> visible;
    for (const auto* child : parent.getChildren()) {
        bool clicks = false, childClicks = false;
        child->getInterceptsMouseClicks(clicks, childClicks);
        if (child->isVisible() && (clicks || childClicks || dynamic_cast<const juce::Label*>(child) != nullptr))
            visible.push_back(child);
    }
    for (std::size_t i = 0; i < visible.size(); ++i) {
        const auto& c = *visible[i];
        if (dynamic_cast<const juce::TextButton*>(&c) != nullptr) {
            ++buttons;
            std::printf("  %s\n", describe(c).toRawUTF8());
        }
        if (c.getWidth() < 10 || c.getHeight() < 10 || !parent.getLocalBounds().contains(c.getBounds())) {
            std::printf("  [FAIL] not visible: %s\n", describe(c).toRawUTF8());
            ++failures;
        }
        for (std::size_t j = i + 1; j < visible.size(); ++j)
            if (c.getBounds().intersects(visible[j]->getBounds())) {
                std::printf("  [FAIL] overlap: %s and %s\n", describe(c).toRawUTF8(), describe(*visible[j]).toRawUTF8());
                ++failures;
            }
    }
    return buttons;
}

void check(bool ok, const char* what)
{
    if (!ok) {
        std::printf("  [FAIL] %s\n", what);
        ++failures;
    }
}

void writeImage(juce::Component& c, const juce::String& path)
{
    if (path.isEmpty())
        return;
    const auto image = c.createComponentSnapshot(c.getLocalBounds());
    const auto file = juce::File::getCurrentWorkingDirectory().getChildFile(path);
    file.deleteFile();
    juce::FileOutputStream out(file);
    check(out.openedOk() && juce::PNGImageFormat().writeImageToStream(image, out), "could not write the image");
}

template <typename T>
std::vector<T*> childrenOf(juce::Component& parent)
{
    std::vector<T*> found;
    for (auto* child : parent.getChildren())
        if (auto* t = dynamic_cast<T*>(child))
            found.push_back(t);
    return found;
}

// 1 つのギターの、基本画面と詳細設定を調べる。imagePath（.png を除いた名前）が空でなければ画像も書き出す
void testModel(int model, const juce::String& imagePath)
{
    std::printf("%s\n", model == 0 ? "Stratocaster" : "Telecaster");
    PhisGuitarProcessor processor;
    auto* parameter = processor.apvts.getParameter("model");
    parameter->setValueNotifyingHost(parameter->convertTo0to1(static_cast<float>(model)));

    // 和音を弾いておく: 開放、3F、2F、開放（弦は自動）
    processor.setRateAndBufferSizeDetails(48000.0, 512);
    processor.prepareToPlay(48000.0, 512);
    juce::AudioBuffer<float> audio(2, 512);
    juce::MidiBuffer midi;
    std::unique_ptr<juce::AudioProcessorEditor> editor(processor.createEditor());
    for (const int note : { 40, 48, 52, 55 })
        midi.addEvent(juce::MidiMessage::noteOn(1, note, 0.8f), 0);
    processor.processBlock(audio, midi);
    const auto fretOf = [&](int string) {
        const auto d = phis::FretDisplay::unpack(processor.fretDisplay[static_cast<std::size_t>(string)].load());
        return d.held ? d.fret : -1;
    };
    check(fretOf(0) == 0 && fretOf(1) == 3 && fretOf(2) == 2 && fretOf(3) == 0 && fretOf(4) == -1 && fretOf(5) == -1,
          "the strings and frets of an open C/E chord are reported");

    const auto views = childrenOf<GuitarView>(*editor);
    check(views.size() == 1 && views[0]->isVisible(), "the guitar is shown first");
    if (views.empty())
        return;
    views[0]->refresh();
    const auto suffix = [&](const char* s) { return imagePath.isEmpty() ? imagePath : imagePath + s; };
    check(checkChildren(*editor) == 15, "12 keyswitches + Settings + Key Map + Reset");
    checkChildren(*views[0]);
    int controls = 0;
    for (auto* s : childrenOf<juce::Slider>(*views[0]))
        controls += s->isVisible() ? 1 : 0;
    check(controls == (model == 0 ? 4 : 3), "only the controls of the real guitar are on the main page");
    writeImage(*editor, suffix(".png"));

    // 詳細設定に切り替える
    for (auto* b : childrenOf<juce::TextButton>(*editor))
        if (b->getButtonText() == "Settings") {
            b->setToggleState(true, juce::dontSendNotification);
            b->onClick();
        }
    check(!views[0]->isVisible(), "the settings page replaces the guitar");
    checkChildren(*editor);
    for (auto* child : editor->getChildren())
        if (child->isVisible() && childrenOf<juce::Slider>(*child).size() > 5) {
            checkChildren(*child);
            check(childrenOf<juce::Slider>(*child).size() == 30, "30 knobs on the settings page");
        }
    writeImage(*editor, suffix("_settings.png"));

    // キーマップの表。弦の組（6・4・3 弦）を指定すると、3 本とも光る
    juce::MidiBuffer group;
    for (const int key : { 29, 31, 32 })
        group.addEvent(juce::MidiMessage::noteOn(1, key, 0.8f), 0);
    juce::AudioBuffer<float> more(2, 512);
    processor.processBlock(more, group);
    // 画面の更新（1 秒に 30 回）が来るまで待つ。かかる時間は環境で変わるので、最大 3 秒くり返し見る
    int lit = 0;
    for (int tries = 0; tries < 60 && lit != 4; ++tries) {
        juce::Thread::sleep(50);
        juce::Timer::callPendingTimersSynchronously();
        lit = 0;
        for (auto* b : childrenOf<juce::TextButton>(*editor))
            if (b->getToggleState() && b->getButtonText() != "Settings")
                ++lit;
    }
    for (auto* b : childrenOf<juce::TextButton>(*editor))
        if (b->getButtonText() == "Key Map") {
            b->setToggleState(true, juce::dontSendNotification);
            b->onClick();
        }
    check(processor.currentStrings.load() == 0b001101u && lit == 4, "the articulation and three strings are lit");
    writeImage(*editor, suffix("_keymap.png"));

    // 離すと消える
    midi.clear();
    for (const int note : { 40, 48, 52, 55 })
        midi.addEvent(juce::MidiMessage::noteOff(1, note), 0);
    processor.processBlock(audio, midi);
    check(fretOf(0) == -1 && fretOf(1) == -1 && fretOf(2) == -1 && fretOf(3) == -1, "released strings are cleared");
}

// ホスト（Cubase）の再生位置のふり。120BPM
struct FakePlayHead final : juce::AudioPlayHead {
    double seconds = 0.0;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p;
        p.setIsPlaying(true);
        p.setBpm(120.0);
        p.setPpqPosition(seconds * 2.0);
        return p;
    }
};

struct TakeResult {
    std::vector<float> audio;
    std::vector<int> frets; // 弦ごとのフレットを、和音の途中で読んだもの
};

// 1 秒に 2 つの和音を 8 つ（4 秒）弾く。start 秒から再生する
TakeResult playTake(int take, double start)
{
    PhisGuitarProcessor processor;
    auto* parameter = processor.apvts.getParameter("take");
    parameter->setValueNotifyingHost(parameter->convertTo0to1(static_cast<float>(take)));
    FakePlayHead head;
    processor.setPlayHead(&head);
    constexpr int block = 480; // 10ms
    processor.setRateAndBufferSizeDetails(48000.0, block);
    processor.prepareToPlay(48000.0, block);
    juce::AudioBuffer<float> audio(2, block);
    TakeResult result;
    for (int b = static_cast<int>(std::lround(start * 100.0)); b < 400; ++b) {
        juce::MidiBuffer midi;
        const int chord = b / 50;
        const int up = 2 * (chord % 3);
        const auto add = [&](int note, bool on) {
            midi.addEvent(on ? juce::MidiMessage::noteOn(1, note, 0.8f) : juce::MidiMessage::noteOff(1, note), 0);
        };
        if (b % 50 == 0) {
            for (const int key : { 29, 31, 32 }) // 6・4・3 弦の組
                add(key, true);
            for (const int note : { 45, 55, 61 })
                add(note + up, true);
        }
        if (b % 50 == 45)
            for (const int note : { 45, 55, 61 })
                add(note + up, false);
        head.seconds = b / 100.0;
        processor.processBlock(audio, midi);
        result.audio.insert(result.audio.end(), audio.getReadPointer(0), audio.getReadPointer(0) + block);
        if (b % 50 == 20)
            for (const auto& packed : processor.fretDisplay) {
                const auto d = phis::FretDisplay::unpack(packed.load());
                result.frets.push_back(d.held ? d.fret : -1);
            }
    }
    return result;
}

double correlation(const std::vector<float>& a, const std::vector<float>& b, std::size_t offsetA = 0)
{
    double ab = 0.0, aa = 0.0, bb = 0.0;
    for (std::size_t i = 0; i < b.size() && i + offsetA < a.size(); ++i) {
        const double x = a[i + offsetA], y = b[i];
        ab += x * y;
        aa += x * x;
        bb += y * y;
    }
    return ab / std::sqrt(aa * bb);
}

void testTake()
{
    std::printf("Take (doubling)\n");
    const auto first = playTake(1, 0.0);
    check(first.audio == playTake(1, 0.0).audio, "the same take is exactly the same");
    const std::vector<int> shape { 5, -1, 5, 6, -1, -1 };
    check(std::equal(shape.begin(), shape.end(), first.frets.begin()), "the chord shape is as specified");
    const auto loudness = [](const std::vector<float>& x) {
        double sum = 0.0;
        for (const float v : x)
            sum += static_cast<double>(v) * v;
        return 10.0 * std::log10(sum / static_cast<double>(x.size()));
    };
    std::vector<TakeResult> takes { first };
    for (const int take : { 2, 3 }) {
        takes.push_back(playTake(take, 0.0));
        const auto& t = takes.back();
        std::printf("    take %d: correlation %.2f, level %+.2f dB\n", take, correlation(first.audio, t.audio), loudness(t.audio) - loudness(first.audio));
        check(std::abs(correlation(first.audio, t.audio)) < 0.4, "another take is a different performance");
        check(t.frets == first.frets, "with the same strings and frets");
        check(std::abs(loudness(t.audio) - loudness(first.audio)) < 0.3, "and the same loudness");
    }
    check(std::abs(correlation(takes[1].audio, takes[2].audio)) < 0.4, "take 2 and take 3 differ");
    // 途中（2 秒）から再生しても、同じ所は同じようにずれる
    const double same = correlation(takes[1].audio, playTake(2, 2.0).audio, 2 * 48000);
    std::printf("    started in the middle: correlation %.3f\n", same);
    check(same > 0.9, "the timing does not depend on where playback starts");
}

// Reset ボタン: どんな状態からでも、作ったばかりの音源とまったく同じ音に戻る。つまみの設定は残る
void testReset()
{
    std::printf("Reset button\n");
    constexpr int block = 480;
    const auto set = [](PhisGuitarProcessor& p, const char* id, float value) {
        auto* parameter = p.apvts.getParameter(id);
        parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
    };
    const auto start = [&](PhisGuitarProcessor& p) {
        set(p, "take", 2.0f);
        set(p, "brightness", 0.8f);
        p.setRateAndBufferSizeDetails(48000.0, block);
        p.prepareToPlay(48000.0, block);
    };
    const auto play = [&](PhisGuitarProcessor& p, std::vector<int> notes, int blocks) {
        juce::AudioBuffer<float> audio(2, block);
        std::vector<float> out;
        for (int b = 0; b < blocks; ++b) {
            juce::MidiBuffer midi;
            if (b == 0)
                for (const int n : notes)
                    midi.addEvent(juce::MidiMessage::noteOn(1, n, 0.8f), 0);
            p.processBlock(audio, midi);
            out.insert(out.end(), audio.getReadPointer(0), audio.getReadPointer(0) + block);
        }
        return out;
    };
    const auto peak = [](const std::vector<float>& x) {
        float m = 0.0f;
        for (const float v : x)
            m = std::max(m, std::abs(v));
        return m;
    };
    PhisGuitarProcessor used, fresh;
    start(used);
    start(fresh);
    // 散らかす: ブラッシング、6 弦を指定、和音を押したまま、ペダルとパームミュートとベンドも効かせたまま
    play(used, { 25, 29 }, 1);
    play(used, { 45, 52, 57 }, 60);
    juce::AudioBuffer<float> audio(2, block);
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::controllerEvent(1, 64, 127), 0);
    midi.addEvent(juce::MidiMessage::controllerEvent(1, 2, 127), 0);
    midi.addEvent(juce::MidiMessage::pitchWheel(1, 12000), 0);
    used.processBlock(audio, midi);
    check(peak(play(used, { 76 }, 30)) < 0.01f, "(6th string selected: a high note is silent)");

    std::unique_ptr<juce::AudioProcessorEditor> editor(used.createEditor());
    for (auto* b : childrenOf<juce::TextButton>(*editor))
        if (b->getButtonText() == "Reset")
            b->onClick();
    check(!used.isSuspended(), "running again");
    const auto after = play(used, { 45, 52, 57, 76 }, 100);
    check(peak(after) > 0.05f, "sounds after reset");
    check(after == play(fresh, { 45, 52, 57, 76 }, 100), "exactly like a new instance with the same knobs");
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const auto path = argc > 1 ? juce::String::fromUTF8(argv[1]).upToLastOccurrenceOf(".png", false, true) : juce::String();
    testTake();
    testReset();
    testModel(0, path);
    testModel(1, path.isEmpty() ? path : path + "_tele");
    std::printf(failures == 0 ? "PASS\n" : "FAIL (%d failures)\n", failures);
    return failures == 0 ? 0 : 1;
}
