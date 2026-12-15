#include "PluginEditor.h"

PhisGuitarEditor::PhisGuitarEditor(PhisGuitarProcessor& p)
    : AudioProcessorEditor(p)
    , processor_(p)
    , keyboard_(p.keyboardState, juce::MidiKeyboardComponent::horizontalKeyboard)
{
    // { パラメータ ID, 表示名 } の組を並べておき、ループでつまみを作る
    struct Def { const char* id; const char* name; };
    const std::array<Def, 6> defs { {
        { "sustain", "Sustain" },
        { "damping", "Damping" },
        { "stiffness", "Stiffness" },
        { "pluckPos", "Pick Pos" },
        { "brightness", "Brightness" },
        { "output", "Output" },
    } };

    for (std::size_t i = 0; i < knobs_.size(); ++i) {
        auto& k = knobs_[i];
        k.slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        k.slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 80, 18);
        addAndMakeVisible(k.slider);

        k.label.setText(defs[i].name, juce::dontSendNotification);
        k.label.setJustificationType(juce::Justification::centred);
        addAndMakeVisible(k.label);

        k.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
            processor_.apvts, defs[i].id, k.slider);
    }

    // ギターの音域 E2(40) 〜 E6(88) あたりを表示
    keyboard_.setAvailableRange(40, 88);
    keyboard_.setKeyWidth(16.0f);
    keyboard_.setOctaveForMiddleC(3); // Cubase の表記に合わせて MIDI 60 = C3
    addAndMakeVisible(keyboard_);

    setSize(760, 270);
}

void PhisGuitarEditor::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff1e1f22));
    g.setColour(juce::Colours::white);
    g.setFont(18.0f);
    g.drawText("Phis Guitar  -  Strat (prototype)", getLocalBounds().removeFromTop(32),
               juce::Justification::centred);
}

void PhisGuitarEditor::resized()
{
    auto area = getLocalBounds();
    area.removeFromTop(32);                         // タイトル
    keyboard_.setBounds(area.removeFromBottom(80)); // 下段: 鍵盤

    // 残りを横に等分してつまみを置く
    const int w = area.getWidth() / static_cast<int>(knobs_.size());
    for (auto& k : knobs_) {
        auto cell = area.removeFromLeft(w).reduced(8);
        k.label.setBounds(cell.removeFromTop(20));
        k.slider.setBounds(cell);
    }
}
