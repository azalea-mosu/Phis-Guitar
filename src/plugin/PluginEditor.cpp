#include "PluginEditor.h"

PhisGuitarEditor::PhisGuitarEditor(PhisGuitarProcessor& p)
    : AudioProcessorEditor(p)
    , processor_(p)
    , keyboard_(p.keyboardState, juce::MidiKeyboardComponent::horizontalKeyboard)
{
    // { パラメータ ID, 表示名 } の組を並べておき、ループでつまみを作る。
    // 先頭 6 個が上段（弦）、次の 5 個が中段（セレクターの右に並ぶ）、残り 9 個が 3 段目（演奏）
    struct Def { const char* id; const char* name; };
    const std::array<Def, 20> defs { {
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
        { "arm", "Arm" },
        { "armRange", "Arm Range" },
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
    const std::array<Def, 11> levelDefs { {
        { "bridgeLevel", "Bridge PU" }, { "middleLevel", "Middle PU" }, { "neckLevel", "Neck PU" },
        { "str6Level", "6th Str" }, { "str5Level", "5th Str" }, { "str4Level", "4th Str" },
        { "str3Level", "3rd Str" }, { "str2Level", "2nd Str" }, { "str1Level", "1st Str" },
        { "fingerNoise", "Finger" }, { "hum", "Hum" },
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

    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*>(processor_.apvts.getParameter("model")))
        model_.addItemList(choice->choices, 1);
    addAndMakeVisible(model_);
    modelAttachment_ = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(processor_.apvts, "model", model_);
    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*>(processor_.apvts.getParameter("teleSelector")))
        teleSelector_.addItemList(choice->choices, 1);
    addChildComponent(teleSelector_);
    teleSelectorAttachment_ = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        processor_.apvts, "teleSelector", teleSelector_);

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
    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*>(processor_.apvts.getParameter("wheelMode")))
        wheelMode_.addItemList(choice->choices, 1);
    addAndMakeVisible(wheelMode_);
    wheelModeAttachment_ = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        processor_.apvts, "wheelMode", wheelMode_);
    if (auto* choice = dynamic_cast<juce::AudioParameterChoice*>(processor_.apvts.getParameter("stringMode")))
        stringMode_.addItemList(choice->choices, 1);
    addAndMakeVisible(stringMode_);
    stringModeAttachment_ = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        processor_.apvts, "stringMode", stringMode_);

    // キースイッチのボタン。2 行目は対応する鍵盤（Cubase の表記）
    static constexpr std::array<const char*, kNumKeyswitches> keyswitchNames {
        "Normal\nC0", "Dead Note\nC#0", "Slide\nD0", "Harmonic\nD#0", "Pinch\nE0",
        "6th\nF0", "5th\nF#0", "4th\nG0", "3rd\nG#0", "2nd\nA0", "1st\nA#0", "Auto\nB0"
    };
    for (std::size_t i = 0; i < keyswitches_.size(); ++i) {
        auto& b = keyswitches_[i];
        b.setLookAndFeel(&smallButtonFont_);
        b.setButtonText(keyswitchNames[i]);
        // 標準の状態（Normal / Auto）は青、それ以外は橙で光らせる → 戻し忘れに気づきやすい
        const bool isDefault = i == 0 || i == keyswitches_.size() - 1;
        b.setColour(juce::TextButton::buttonOnColourId, isDefault ? juce::Colour(0xff2f7fa8) : juce::Colour(0xffd9822b));
        // onClick に入れるのはラムダ式（その場で書く小さな関数）。[this, i] は中で使う変数を写し取る指定。
        b.onClick = [this, i] { pressKeyswitch(static_cast<int>(i)); };
        addAndMakeVisible(b);
    }
    articulationLabel_.setText("Articulation", juce::dontSendNotification);
    stringLabel_.setText("String", juce::dontSendNotification);
    for (auto* label : { &articulationLabel_, &stringLabel_ }) {
        label->setFont(juce::Font(juce::FontOptions(13.0f)));
        addAndMakeVisible(*label);
    }

    // キースイッチ C0(24) 〜 ギターの最高音のあたり E5(88) を表示（Cubase の表記）
    keyboard_.setAvailableRange(phis::Guitar::kKeyswitchFirst, 88);
    keyboard_.setOctaveForMiddleC(3); // Cubase の表記に合わせて MIDI 60 = C3
    addAndMakeVisible(keyboard_);

    // キーマップの表。最後に足した部品が一番手前になるので、開くとつまみの上に重なる
    keyMapButton_.setClickingTogglesState(true);
    keyMapButton_.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff2f7fa8)); // 開いている間は光る
    keyMapButton_.onClick = [this] { keyMap_.setVisible(keyMapButton_.getToggleState()); };
    addAndMakeVisible(keyMapButton_);
    keyMap_.onSelect = [this](int index) { pressKeyswitch(index); };
    addChildComponent(keyMap_); // 最初は閉じておく

    setSize(840, 782);
    timerCallback(); // 開いた瞬間から表示しておく
    startTimerHz(20);
}

void PhisGuitarEditor::pressKeyswitch(int index)
{
    // 音の処理を直接呼ばず、画面の鍵盤を弾いたことにする → 音を作るスレッドへ安全に届く
    const int note = phis::Guitar::kKeyswitchFirst + index;
    processor_.keyboardState.noteOn(1, note, 0.8f);
    processor_.keyboardState.noteOff(1, note, 0.0f);
}

void PhisGuitarEditor::showModel(int model)
{
    if (model == shownModel_)
        return;
    shownModel_ = model;
    const bool tele = model == 1;
    selector_.setVisible(!tele);
    teleSelector_.setVisible(tele);
    const auto enable = [](Knob& k, bool on) {
        k.slider.setEnabled(on);
        k.slider.setAlpha(on ? 1.0f : 0.3f);
        k.label.setAlpha(on ? 1.0f : 0.3f);
    };
    knobs_[kTone1Knob].label.setText(tele ? "Tone" : "Tone 1 (Neck)", juce::dontSendNotification);
    enable(knobs_[kTone2Knob], !tele);          // テレのトーンは 1 つ
    enable(knobs_[kArmKnob], !tele);            // テレのブリッジは固定なので、アームは無い
    enable(knobs_[kArmRangeKnob], !tele);
    enable(levelKnobs_[kMiddleLevelKnob], !tele); // ミドルピックアップも無い
    wheelMode_.setEnabled(!tele);
}

void PhisGuitarEditor::timerCallback()
{
    showModel(model_.getSelectedItemIndex());
    const int articulation = processor_.currentArticulation.load();
    const int string = processor_.currentString.load(); // -1 = 自動（最後のボタン）
    const int stringButton = string < 0 ? kNumKeyswitches - 1 : phis::Guitar::kNumArticulations + string;
    for (int i = 0; i < kNumKeyswitches; ++i)
        keyswitches_[static_cast<std::size_t>(i)].setToggleState(i == articulation || i == stringButton, juce::dontSendNotification);
    keyMap_.setActive(articulation, stringButton);
}

void PhisGuitarEditor::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff1e1f22));
    g.setColour(juce::Colours::white);
    g.setFont(18.0f);
    g.drawText("Phis Guitar", getLocalBounds().removeFromTop(32),
               juce::Justification::centred);
}

void PhisGuitarEditor::resized()
{
    auto area = getLocalBounds();
    auto title = area.removeFromTop(32);
    keyMapButton_.setBounds(title.removeFromRight(110).reduced(8, 4)); // タイトルの右端
    model_.setBounds(title.removeFromLeft(160).reduced(6, 4));         // 左端: ギターの種類
    keyboard_.setBounds(area.removeFromBottom(80)); // 鍵盤
    keyboard_.setKeyWidth(static_cast<float>(getWidth()) / 38.0f); // 白鍵 38 個（C0〜E5）で幅いっぱい

    // 鍵盤のすぐ上: キースイッチのボタン。奏法 5 つと弦 7 つの間を少し空ける
    auto switches = area.removeFromBottom(62).reduced(6, 0);
    auto headings = switches.removeFromTop(18);
    switches.removeFromBottom(6);
    constexpr int gap = 16;
    constexpr int articulationWidth = 88; // 奏法は名前が長いので広め、残りを弦の 7 つで分ける
    constexpr int numArticulations = phis::Guitar::kNumArticulations;
    const int stringWidth = (switches.getWidth() - gap - articulationWidth * numArticulations) / (kNumKeyswitches - numArticulations);
    articulationLabel_.setBounds(headings.removeFromLeft(articulationWidth * numArticulations));
    headings.removeFromLeft(gap);
    stringLabel_.setBounds(headings);
    // 奏法と弦でループを分ける。1 つのループの途中で「弦の先頭なら見出しを置いて間を空ける」と分岐していたら、
    // Windows 版だけ奏法の 5 個が置かれなかった（MSVC の最適化の誤りと見られる）。tests/test_gui.cpp が見張っている
    const auto placeButton = [&](int index, int width) {
        keyswitches_[static_cast<std::size_t>(index)].setBounds(switches.removeFromLeft(width).reduced(2, 0));
    };
    for (int i = 0; i < numArticulations; ++i)
        placeButton(i, articulationWidth);
    switches.removeFromLeft(gap);
    for (int i = numArticulations; i < kNumKeyswitches; ++i)
        placeButton(i, stringWidth);

    keyMap_.setBounds(area); // つまみ 4 段ぶんの場所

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
    teleSelector_.setBounds(selector_.getBounds());
    for (std::size_t i = kKnobsPerRow; i < 2 * kKnobsPerRow - 1; ++i)
        placeKnob(knobs_[i], middle.removeFromLeft(w));

    // 4 段目（一番下）: 出力のバランス 9 個 + 弦ノイズ + ハム + ハムの周波数 = 12 列
    auto levels = area.removeFromBottom(rowHeight);
    constexpr int humFreqWidth = 88; // 「50 Hz」が切れない幅
    const int lw = (levels.getWidth() - humFreqWidth) / static_cast<int>(levelKnobs_.size());
    for (auto& k : levelKnobs_)
        placeKnob(k, levels.removeFromLeft(lw));
    auto humCell = levels.reduced(6);
    humFreqLabel_.setBounds(humCell.removeFromTop(20));
    humFreq_.setBounds(humCell.withSizeKeepingCentre(humCell.getWidth(), 26));

    // 3 段目: 演奏。9 つのつまみ + 右端にトグルとドロップダウン 2 つを縦に並べる
    auto bottom = area;
    constexpr int optionWidth = 122;
    const int w3 = (bottom.getWidth() - optionWidth) / 9;
    for (std::size_t i = 2 * kKnobsPerRow - 1; i < knobs_.size(); ++i)
        placeKnob(knobs_[i], bottom.removeFromLeft(w3));
    auto optionCell = bottom.reduced(6);
    const int optionHeight = optionCell.getHeight() / 3;
    for (juce::Component* c : { static_cast<juce::Component*>(&legatoButton_), static_cast<juce::Component*>(&wheelMode_),
                                static_cast<juce::Component*>(&stringMode_) })
        c->setBounds(optionCell.removeFromTop(optionHeight).withSizeKeepingCentre(optionCell.getWidth(), 26));
}
