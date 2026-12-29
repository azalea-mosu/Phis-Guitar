// ============================================================================
// GUI の配置のテスト: 画面を実際に組み立て、部品が全部見えているか・重なっていないかを調べる。
//   phis_tests_gui [画像の保存先.png]
// コンパイラが違うと結果が変わることがあった（Windows だけ奏法のボタンが消えた）ので、
// GitHub Actions の Windows でも走らせ、画像を成果物に残す。
// ============================================================================
#include "plugin/PluginEditor.h"

#include <cstdio>
#include <memory>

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
// 1 つのギターの画面を調べて、失敗の数を返す。imagePath が空でなければ画像も書き出す
int testModel(int model, const juce::String& imagePath)
{
    std::printf("%s\n", model == 0 ? "Stratocaster" : "Telecaster");
    PhisGuitarProcessor processor;
    auto* parameter = processor.apvts.getParameter("model");
    parameter->setValueNotifyingHost(parameter->convertTo0to1(static_cast<float>(model)));
    std::unique_ptr<juce::AudioProcessorEditor> editor(processor.createEditor());

    int failures = 0, buttons = 0;
    std::vector<juce::Component*> visible;
    for (auto* child : editor->getChildren())
        if (child->isVisible())
            visible.push_back(child);
    for (std::size_t i = 0; i < visible.size(); ++i) {
        const auto& c = *visible[i];
        if (dynamic_cast<const juce::TextButton*>(&c) != nullptr) {
            ++buttons;
            std::printf("  %s\n", describe(c).toRawUTF8());
        }
        if (c.getWidth() < 10 || c.getHeight() < 10 || !editor->getLocalBounds().contains(c.getBounds())) {
            std::printf("  [FAIL] not visible: %s\n", describe(c).toRawUTF8());
            ++failures;
        }
        for (std::size_t j = i + 1; j < visible.size(); ++j)
            if (c.getBounds().intersects(visible[j]->getBounds())) {
                std::printf("  [FAIL] overlap: %s and %s\n", describe(c).toRawUTF8(), describe(*visible[j]).toRawUTF8());
                ++failures;
            }
    }
    if (buttons != 13) { // キースイッチ 12 個 + Key Map
        std::printf("  [FAIL] %d buttons\n", buttons);
        ++failures;
    }

    if (imagePath.isNotEmpty()) {
        const auto image = editor->createComponentSnapshot(editor->getLocalBounds());
        const auto file = juce::File::getCurrentWorkingDirectory().getChildFile(imagePath);
        file.deleteFile();
        juce::FileOutputStream out(file);
        if (!out.openedOk() || !juce::PNGImageFormat().writeImageToStream(image, out)) {
            std::printf("  [FAIL] could not write the image\n");
            ++failures;
        }
    }
    return failures;
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const auto path = argc > 1 ? juce::String::fromUTF8(argv[1]) : juce::String();
    const int failures = testModel(0, path) + testModel(1, path.isEmpty() ? path : path.replace(".png", "_tele.png"));
    std::printf(failures == 0 ? "PASS\n" : "FAIL (%d failures)\n", failures);
    return failures == 0 ? 0 : 1;
}
