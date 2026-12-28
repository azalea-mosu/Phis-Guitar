#include "PluginEditor.h"

PhisGuitarEditor::PhisGuitarEditor(PhisGuitarProcessor& p)
    : AudioProcessorEditor(p)
    , processor_(p)
    , keyboard_(p.keyboardState, juce::MidiKeyboardComponent::horizontalKeyboard)
{
    // { パラメータ ID, 表示名 } の組を並べておき、ループでつまみを作る。
    // 先頭 6 個が上段（弦）、次の 5 個が中段（セレクターの右に並ぶ）、残り 7 個が 3 段目（演奏）
    struct Def { const char* id; const char* name; };
    const std::array<Def, 18> defs { {
        { "sustain", "Sustain" },
        { "damping", "Damping" },
        { "stiffness", "Stiffness" },
        { "pluckPos", "Pick Pos" },
        { "brightness", "Brightness" },
        { "pickupHeight", "PU Height" },
        { "volume", "Volume" },
        { "tone1", "Tone 1 (Neck)" },
        { "tone2", "Tone 2 (M/B)" },
        { "cable", "Cable" },
        { "output", "Output" },
        { "palmMute", "Palm Mute" },
        { "pitchGlide", "Pitch Glide" },
        { "vibratoDepth", "Vib Depth" },
        { "vibratoRate", "Vib Rate" },
        { "bendRange", "Bend Range" },
        { "fretBuzz", "Fret Buzz" },
        { "sympathetic", "Sympathetic" },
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

    // 4 段目: 出力のバランス（実機の個体差・ピッキングの癖に合わせる）と、ハム
    const std::array<Def, 10> levelDefs { {
        { "bridgeLevel", "Bridge PU" }, { "middleLevel", "Middle PU" }, { "neckLevel", "Neck PU" },
        { "str6Level", "6th Str" }, { "str5Level", "5th Str" }, { "str4Level", "4th Str" },
        { "str3Level", "3rd Str" }, { "str2Level", "2nd Str" }, { "str1Level", "1st Str" },
        { "hum", "Hum" },
    } };
    for (std::size_t i = 0; i < levelKnobs_.size(); ++i) {
        auto& k = levelKnobs_[i];
        k.slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        k.slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 70, 18);
        addAndMakeVisible(k.slider);
        k.label.setText(levelDefs[i].name, juce::dontSendNotification);
        k.label.setJustificationType(juce::Justification::centred);
        addAndMakeVisible(k.label);
        k.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
            processor_.apvts, levelDefs[i].id, k.slider);
    }

    // ComboBox の項目はパラメータの選択肢から作る（ID は 1 始まり）
    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*>(processor_.apvts.getParameter("selector")))
        selector_.addItemList(choice->choices, 1);
    addAndMakeVisible(selector_);
    selectorLabel_.setText("Pickup", juce::dontSendNotification);
    selectorLabel_.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(selectorLabel_);
    selectorAttachment_ = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        processor_.apvts, "selector", selector_);

    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*>(processor_.apvts.getParameter("humFreq")))
        humFreq_.addItemList(choice->choices, 1);
    addAndMakeVisible(humFreq_);
    humFreqLabel_.setText("Hum Freq", juce::dontSendNotification);
    humFreqLabel_.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(humFreqLabel_);
    humFreqAttachment_ = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        processor_.apvts, "humFreq", humFreq_);

    // 演奏: レガート（トグル）と弦の選び方（ドロップダウン）
    addAndMakeVisible(legatoButton_);
    legatoAttachment_ = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        processor_.apvts, "legato", legatoButton_);
    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*>(processor_.apvts.getParameter("stringMode")))
        stringMode_.addItemList(choice->choices, 1);
    addAndMakeVisible(stringMode_);
    stringModeAttachment_ = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        processor_.apvts, "stringMode", stringMode_);

    articulationLabel_.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(articulationLabel_);
    stringLabel_.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(stringLabel_);

    // キースイッチ C0(24) 〜 ギターの最高音のあたり E5(88) を表示（Cubase の表記）
    keyboard_.setAvailableRange(phis::Guitar::kKeyswitchFirst, 88);
    keyboard_.setOctaveForMiddleC(3); // Cubase の表記に合わせて MIDI 60 = C3
    addAndMakeVisible(keyboard_);

    setSize(840, 720);
    timerCallback(); // 開いた瞬間から表示しておく
    startTimerHz(20);
}

void PhisGuitarEditor::timerCallback()
{
    const int s = processor_.currentString.load();
    if (s != shownString_) {
        shownString_ = s;
        static constexpr std::array<const char*, 6> strings {
            "6th String (F0)", "5th String (F#0)", "4th String (G0)", "3rd String (G#0)", "2nd String (A0)", "1st String (A#0)"
        };
        stringLabel_.setText(s < 0 ? "Auto String (B0)" : strings[static_cast<std::size_t>(s)], juce::dontSendNotification);
        stringLabel_.setColour(juce::Label::textColourId, s < 0 ? juce::Colours::lightgrey : juce::Colours::orange);
    }

    const int a = processor_.currentArticulation.load();
    if (a == shownArticulation_)
        return;
    shownArticulation_ = a;
    // Articulation の並びと同じ順
    static constexpr std::array<const char*, phis::Guitar::kNumArticulations> names {
        "Normal (C0)", "Dead Note (C#0)", "Slide (D0)", "Harmonic (D#0)", "Pinch Harmonic (E0)"
    };
    articulationLabel_.setText(names[static_cast<std::size_t>(a)], juce::dontSendNotification);
    articulationLabel_.setColour(juce::Label::textColourId, a == 0 ? juce::Colours::lightgrey : juce::Colours::orange);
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
    auto title = area.removeFromTop(32);
    articulationLabel_.setBounds(title.removeFromRight(200).reduced(8, 0)); // タイトルの行の右端に奏法、左端に弦
    stringLabel_.setBounds(title.removeFromLeft(200).reduced(8, 0));
    keyboard_.setBounds(area.removeFromBottom(80)); // 鍵盤
    keyboard_.setKeyWidth(static_cast<float>(getWidth()) / 38.0f); // 白鍵 38 個（C0〜E5）で幅いっぱい

    const int rowHeight = area.getHeight() / 4;
    const int w = area.getWidth() / kKnobsPerRow;
    auto placeKnob = [](Knob& k, juce::Rectangle<int> cell) {
        cell = cell.reduced(6);
        k.label.setBounds(cell.removeFromTop(20));
        k.slider.setBounds(cell);
    };

    // 上段: 弦とピッキング
    auto top = area.removeFromTop(rowHeight);
    for (std::size_t i = 0; i < kKnobsPerRow; ++i)
        placeKnob(knobs_[i], top.removeFromLeft(w));

    // 中段: セレクター + ボリューム、トーン、ケーブル、出力
    auto middle = area.removeFromTop(rowHeight);
    auto selectorCell = middle.removeFromLeft(w).reduced(6);
    selectorLabel_.setBounds(selectorCell.removeFromTop(20));
    selector_.setBounds(selectorCell.withSizeKeepingCentre(selectorCell.getWidth(), 26));
    for (std::size_t i = kKnobsPerRow; i < 2 * kKnobsPerRow - 1; ++i)
        placeKnob(knobs_[i], middle.removeFromLeft(w));

    // 4 段目（一番下）: 出力のバランス 9 個 + ハム + ハムの周波数 = 11 列
    auto levels = area.removeFromBottom(rowHeight);
    const int lw = levels.getWidth() / (static_cast<int>(levelKnobs_.size()) + 1);
    for (auto& k : levelKnobs_)
        placeKnob(k, levels.removeFromLeft(lw));
    auto humCell = levels.reduced(6);
    humFreqLabel_.setBounds(humCell.removeFromTop(20));
    humFreq_.setBounds(humCell.withSizeKeepingCentre(humCell.getWidth(), 26));

    // 3 段目: 演奏。7 つのつまみ + 右端にトグルとドロップダウンを縦に並べる
    auto bottom = area;
    // 7 つのつまみ + 右端のオプション欄 = 8 列
    const int w3 = bottom.getWidth() / 8;
    for (std::size_t i = 2 * kKnobsPerRow - 1; i < knobs_.size(); ++i)
        placeKnob(knobs_[i], bottom.removeFromLeft(w3));
    auto optionCell = bottom.reduced(6);
    legatoButton_.setBounds(optionCell.removeFromTop(optionCell.getHeight() / 2).withSizeKeepingCentre(optionCell.getWidth(), 26));
    stringMode_.setBounds(optionCell.withSizeKeepingCentre(optionCell.getWidth(), 26));
}
