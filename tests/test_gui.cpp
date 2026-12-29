// ============================================================================
// GUI の配置のテスト: 画面を実際に組み立て、部品が全部見えているか・重なっていないかを調べる。
//   phis_tests_gui [画像の保存先.png]
// コンパイラが違うと結果が変わることがあった（Windows だけ奏法のボタンが消えた）ので、
// GitHub Actions の Windows でも走らせ、画像を成果物に残す。
// ============================================================================
#include "plugin/PluginEditor.h"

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
    check(checkChildren(*editor) == 14, "12 keyswitches + Settings + Key Map");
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
            check(childrenOf<juce::Slider>(*child).size() == 29, "29 knobs on the settings page");
        }
    writeImage(*editor, suffix("_settings.png"));

    // キーマップの表。弦の組（6・4・3 弦）を指定すると、3 本とも光る
    juce::MidiBuffer group;
    for (const int key : { 29, 31, 32 })
        group.addEvent(juce::MidiMessage::noteOn(1, key, 0.8f), 0);
    juce::AudioBuffer<float> more(2, 512);
    processor.processBlock(more, group);
    juce::Thread::sleep(200); // 画面の更新（1 秒に 30 回）の時刻が来るのを待って、その場で実行する
    juce::Timer::callPendingTimersSynchronously();
    int lit = 0;
    for (auto* b : childrenOf<juce::TextButton>(*editor)) {
        if (b->getToggleState() && b->getButtonText() != "Settings")
            ++lit;
        if (b->getButtonText() == "Key Map") {
            b->setToggleState(true, juce::dontSendNotification);
            b->onClick();
        }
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
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const auto path = argc > 1 ? juce::String::fromUTF8(argv[1]).upToLastOccurrenceOf(".png", false, true) : juce::String();
    testModel(0, path);
    testModel(1, path.isEmpty() ? path : path + "_tele");
    std::printf(failures == 0 ? "PASS\n" : "FAIL (%d failures)\n", failures);
    return failures == 0 ? 0 : 1;
}
