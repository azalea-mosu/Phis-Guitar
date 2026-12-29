#include "KeyMapPanel.h"

namespace {
// 日本語の文字列は UTF-8 だと明示して渡す（"..." をそのまま juce::String にすると文字化けする）
juce::String ja(const char* text) { return juce::String::fromUTF8(text); }

// 鍵盤の名前（Cubase の表記: MIDI 60 = C3）
juce::String keyName(int note) { return juce::MidiMessage::getMidiNoteName(note, true, true, 3); }

juce::Font tableFont(float height, bool bold = false)
{
    auto options = juce::FontOptions(height, bold ? juce::Font::bold : juce::Font::plain);
#if JUCE_WINDOWS
    options = options.withName("Yu Gothic UI"); // Windows に最初から入っている日本語フォント
#endif
    return juce::Font(options);
}

constexpr int kColumns[] = { 14, 88, 140, 344 }; // 各列の左端 [px]: 鍵盤、MIDI、奏法、弾き方
} // namespace

KeyMapPanel::KeyMapPanel()
{
    using phis::Guitar;
    const auto heading = [this](const char* key, const char* midi, const char* name, const char* how) {
        rows_.push_back({ ja(key), ja(midi), ja(name), ja(how), -1, true });
    };
    const auto keyswitch = [this](int index, const juce::String& name, const juce::String& how) {
        const int note = Guitar::kKeyswitchFirst + index;
        rows_.push_back({ keyName(note), juce::String(note), name, how, index, false });
    };
    const auto control = [this](const char* what, const char* name, const char* how) {
        rows_.push_back({ ja(what), {}, ja(name), ja(how), -1, false });
    };

    heading("鍵盤", "MIDI", "奏法", "弾き方（一度押すと、次に切り替えるまで続く）");
    keyswitch(0, ja("通常"), ja("押さえたまま近くの音を重ねると、ハンマリング / プリング"));
    keyswitch(1, ja("ブラッシング（ミュート）"), ja("左手で弦に触れたまま弾く「チャッ」という音"));
    keyswitch(2, ja("スライド"), ja("音を伸ばしたまま、行き先の音を重ねる。強いほど速く滑る"));
    keyswitch(3, ja("ナチュラルハーモニクス"), ja("鍵盤 = 聞こえる高さ"));
    keyswitch(4, ja("ピッキングハーモニクス"), ja("鍵盤 = 押さえる音。Pick Pos で出る倍音が変わる"));

    heading("鍵盤", "MIDI", "弾く弦", "弾ける範囲（開放弦〜22 フレット）");
    constexpr int openNotes[] = { 40, 45, 50, 55, 59, 64 }; // 6 弦 → 1 弦
    for (int s = 0; s < Guitar::kNumStrings; ++s)
        keyswitch(Guitar::kKeyswitchString6 - Guitar::kKeyswitchFirst + s, juce::String(Guitar::kNumStrings - s) + ja(" 弦"),
                  keyName(openNotes[s]) + ja(" 〜 ") + keyName(openNotes[s] + Guitar::kNumFrets));
    keyswitch(Guitar::kKeyswitchStringAuto - Guitar::kKeyswitchFirst, ja("自動"), ja("空いている弦のうち、一番低いフレットで弾ける弦。和音はこれで弾く"));

    heading("操作", "", "奏法", "鍵盤以外で操作するもの");
    control("CC2 / Palm Mute つまみ", "パームミュート", "0 = なし、127 = 最大。つまみと CC2 の大きいほうが効く");
    control("モジュレーション CC1", "ビブラート", "深さと速さは Vib Depth / Vib Rate");
    control("ピッチベンド", "チョーキング / アーム", "Wheel: Bend / Wheel: Arm で切り替える（アームはストラトのみ）");
    control("Arm つまみ", "トレモロアーム", "ストラトのみ。-1 = 押し下げる、+1 = 引き上げる。オートメーション可");
    control("ペダル CC64", "レットリング", "踏んでいる間、鍵盤を離しても音が残る");
}

void KeyMapPanel::setActive(int articulationIndex, int stringIndex)
{
    if (articulationIndex == activeArticulation_ && stringIndex == activeString_)
        return;
    activeArticulation_ = articulationIndex;
    activeString_ = stringIndex;
    repaint();
}

int KeyMapPanel::rowAt(juce::Point<int> position) const
{
    if (!getLocalBounds().contains(position))
        return -1;
    const int row = position.y * static_cast<int>(rows_.size()) / getHeight();
    return juce::jlimit(0, static_cast<int>(rows_.size()) - 1, row);
}

void KeyMapPanel::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff1e1f22));
    const int count = static_cast<int>(rows_.size());
    for (int i = 0; i < count; ++i) {
        const auto& row = rows_[static_cast<std::size_t>(i)];
        // 割り切れない高さの余りがたまらないよう、上端と下端を毎回計算する
        const int top = i * getHeight() / count, bottom = (i + 1) * getHeight() / count;
        const juce::Rectangle<int> area(0, top, getWidth(), bottom - top);
        const bool active = row.keyswitch >= 0 && (row.keyswitch == activeArticulation_ || row.keyswitch == activeString_);

        // 色はキースイッチのボタンと同じ: 標準（通常・自動）は青、それ以外は橙
        if (row.heading)
            g.setColour(juce::Colour(0xff3a3d44));
        else if (active)
            g.setColour(row.keyswitch == 0 || row.keyswitch == phis::Guitar::kKeyswitchStringAuto - phis::Guitar::kKeyswitchFirst
                            ? juce::Colour(0xff2f7fa8) : juce::Colour(0xffb5651d));
        else
            g.setColour(juce::Colour(i == hovered_ && row.keyswitch >= 0 ? 0xff34363c : 0xff26282c));
        g.fillRect(area.withTrimmedBottom(1));

        g.setColour(row.heading ? juce::Colour(0xffb8bcc6) : juce::Colours::white);
        const auto cell = [&](const juce::String& text, int left, int right, bool bold) {
            g.setFont(tableFont(15.0f, bold));
            g.drawText(text, left, top, right - left - 8, bottom - top, juce::Justification::centredLeft, true);
        };
        const bool isKey = row.heading ? row.midi.isNotEmpty() : row.keyswitch >= 0;
        const int nameLeft = isKey ? kColumns[2] : kColumns[2] + 40; // 鍵盤以外の操作は、名前が長いので 2 列ぶん使う
        cell(row.key, kColumns[0], isKey ? kColumns[1] : nameLeft, row.keyswitch >= 0);
        if (isKey)
            cell(row.midi, kColumns[1], kColumns[2], false);
        cell(row.name, nameLeft, kColumns[3], !row.heading);
        cell(row.how, kColumns[3], getWidth(), false);
    }
}

void KeyMapPanel::mouseMove(const juce::MouseEvent& e)
{
    const int row = rowAt(e.getPosition());
    if (row == hovered_)
        return;
    hovered_ = row;
    const bool clickable = row >= 0 && rows_[static_cast<std::size_t>(row)].keyswitch >= 0;
    setMouseCursor(clickable ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    repaint();
}

void KeyMapPanel::mouseExit(const juce::MouseEvent&)
{
    hovered_ = -1;
    repaint();
}

void KeyMapPanel::mouseUp(const juce::MouseEvent& e)
{
    const int row = rowAt(e.getPosition());
    if (row >= 0 && rows_[static_cast<std::size_t>(row)].keyswitch >= 0 && onSelect)
        onSelect(rows_[static_cast<std::size_t>(row)].keyswitch);
}
