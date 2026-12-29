#include "GuitarView.h"

#include <algorithm>
#include <cmath>

namespace {
// ---- 色 ----
// 輪郭線だけの平らな絵。影・グラデーション・柄は使わない。オレンジは「いま使っている・鳴っている」ものだけ
const juce::Colour kInk(0xffd5d9df);        // 主な輪郭
const juce::Colour kFaint(0xff7f868f);      // 細かい部分の線
const juce::Colour kBackground(0xff1e1f22);
const juce::Colour kBodyFill(0xff2a2d32);
const juce::Colour kGuardFill(0xff33373d);
const juce::Colour kLit(0xffffa033);

// ---- 座標 ----
// ミリ単位。原点 = ブリッジ（サドル）の真ん中、x = ナットの方向、y = 1 弦の方向。
// 画面では 180 度回して、ネックを左、1 弦を上にする（TAB 譜と同じ並び。左右だけを反転すると左利き用のギターになってしまう）
constexpr float kScaleMm = 648.0f;
constexpr float kBodyEndMm = -128.0f; // 画面の右端
constexpr float kHeadEndMm = 690.0f;  // 画面の左端（ナットの少し先でヘッドを切る）
constexpr float kFooterHeight = 38.0f; // 下の欄（弦ごとのフレット）

float pixelsPerMm(float width) { return width / (kHeadEndMm - kBodyEndMm); }

// ミリの座標を画面の座標に変える
juce::AffineTransform toScreen(juce::Rectangle<int> bounds)
{
    const float scale = pixelsPerMm(static_cast<float>(bounds.getWidth()));
    const float centre = 0.5f * (static_cast<float>(bounds.getHeight()) - kFooterHeight);
    return juce::AffineTransform::scale(-scale).translated(kHeadEndMm * scale, centre);
}

float fretX(int fret) { return kScaleMm * std::exp2(-static_cast<float>(fret) / 12.0f); }
float boardHalfWidth(float x) { return juce::jmap(x, 182.0f, kScaleMm, 28.0f, 21.0f); }

// 間隔はブリッジで 10.4mm、ナットで 7mm
float stringY(int string, float x)
{
    const float spacing = juce::jmap(x, 0.0f, kScaleMm, 10.4f, 7.0f);
    return (static_cast<float>(string) - 2.5f) * spacing;
}

// 点を通るなめらかな閉じた曲線（Catmull-Rom スプラインを 3 次ベジェに直したもの）
juce::Path smoothOutline(std::initializer_list<juce::Point<float>> points)
{
    const std::vector<juce::Point<float>> p(points);
    const auto n = p.size();
    juce::Path path;
    path.startNewSubPath(p[0]);
    for (std::size_t i = 0; i < n; ++i) {
        const auto a = p[(i + n - 1) % n], b = p[i], c = p[(i + 1) % n], d = p[(i + 2) % n];
        path.cubicTo(b + (c - a) / 6.0f, c - (d - b) / 6.0f, c);
    }
    path.closeSubPath();
    return path;
}

juce::Path stratBody()
{
    return smoothOutline({ { -116, -8 }, { -109, -70 }, { -82, -122 }, { -36, -152 }, { 20, -158 }, { 78, -142 }, { 130, -120 },
                           { 182, -118 }, { 238, -134 }, { 290, -150 }, { 324, -146 }, { 322, -124 }, { 290, -98 }, { 266, -66 }, { 256, -34 },
                           { 252, 0 }, { 254, 34 }, { 260, 66 }, { 278, 92 }, { 298, 112 }, { 294, 132 }, { 262, 138 }, { 220, 126 },
                           { 176, 108 }, { 128, 106 }, { 78, 126 }, { 28, 150 }, { -24, 160 }, { -70, 148 }, { -102, 110 }, { -115, 54 } });
}

juce::Path teleBody()
{
    return smoothOutline({ { -116, 0 }, { -110, -72 }, { -80, -126 }, { -30, -152 }, { 30, -150 }, { 84, -128 }, { 134, -114 },
                           { 184, -120 }, { 230, -127 }, { 264, -108 }, { 276, -70 }, { 274, -34 }, { 262, 0 }, { 246, 34 }, { 240, 62 },
                           { 254, 86 }, { 280, 102 }, { 288, 122 }, { 266, 136 }, { 222, 130 }, { 178, 110 }, { 130, 106 }, { 80, 124 },
                           { 30, 150 }, { -26, 160 }, { -76, 145 }, { -107, 98 } });
}

juce::Path stratPickguard()
{
    return smoothOutline({ { 22, -52 }, { 70, -66 }, { 130, -78 }, { 190, -84 }, { 246, -100 }, { 262, -90 }, { 250, -62 }, { 238, -30 },
                           { 238, 30 }, { 246, 62 }, { 260, 86 }, { 262, 104 }, { 226, 104 }, { 178, 92 }, { 130, 92 }, { 84, 108 },
                           { 30, 134 }, { -24, 146 }, { -62, 138 }, { -70, 118 }, { -44, 96 }, { 0, 66 }, { 20, 42 }, { 26, 0 } });
}

juce::Path telePickguard()
{
    return smoothOutline({ { 78, -50 }, { 84, -88 }, { 128, -96 }, { 182, -102 }, { 228, -106 }, { 250, -86 }, { 256, -50 }, { 252, -30 },
                           { 234, 0 }, { 232, 30 }, { 226, 62 }, { 214, 92 }, { 172, 90 }, { 126, 84 }, { 92, 78 }, { 80, 52 } });
}

// 平らに塗って、輪郭線を引く
void drawShape(juce::Graphics& g, const juce::Path& path, juce::Colour fill, juce::Colour line, float thickness)
{
    g.setColour(fill);
    g.fillPath(path);
    g.setColour(line);
    g.strokePath(path, juce::PathStrokeType(thickness, juce::PathStrokeType::curved));
}

juce::Path roundedBar(float centreX, float centreY, float width, float height, float corner, float slantPerMm = 0.0f)
{
    juce::Path p;
    p.addRoundedRectangle(centreX - width / 2, centreY - height / 2, width, height, corner);
    // 斜めのピックアップ: y が大きい（1 弦側）ほど x をずらす
    p.applyTransform(juce::AffineTransform(1.0f, slantPerMm, -slantPerMm * centreY, 0.0f, 1.0f, 0.0f));
    return p;
}

// ピックアップ 1 個。使っているものはオレンジ
void drawPickup(juce::Graphics& g, float x, float slant, bool active, bool metalCover)
{
    const auto line = active ? kLit : kFaint;
    drawShape(g, roundedBar(x, 0.0f, metalCover ? 19.0f : 21.0f, 78.0f, metalCover ? 6.0f : 9.0f, slant), kBackground, line, active ? 2.0f : 1.2f);
    if (metalCover) // テレのネックは、カバーでポールピースが見えない
        return;
    g.setColour(line);
    for (int s = 0; s < phis::Guitar::kNumStrings; ++s) {
        const float y = stringY(s, x);
        g.fillEllipse(juce::Rectangle<float>(4.6f, 4.6f).withCentre({ x + slant * y, y }));
    }
}

void drawNeck(juce::Graphics& g)
{
    // 指板（22 フレットの少し先まで）とヘッドの付け根
    const float end = 178.0f;
    juce::Path head;
    head.startNewSubPath(kScaleMm, -21.0f);
    head.cubicTo(kScaleMm + 14, -22, kScaleMm + 24, -32, kScaleMm + 48, -38);
    head.lineTo(kScaleMm + 48, 34);
    head.cubicTo(kScaleMm + 26, 30, kScaleMm + 14, 22, kScaleMm, 21);
    head.closeSubPath();
    drawShape(g, head, kBodyFill, kInk, 1.6f);

    juce::Path board;
    board.startNewSubPath(end, -boardHalfWidth(end));
    board.lineTo(kScaleMm, -boardHalfWidth(kScaleMm));
    board.lineTo(kScaleMm, boardHalfWidth(kScaleMm));
    board.lineTo(end, boardHalfWidth(end));
    board.closeSubPath();
    drawShape(g, board, kBackground, kInk, 1.6f);

    // ポジションマーク
    g.setColour(kFaint);
    const auto dot = [&](int fret, float y) {
        const float x = 0.5f * (fretX(fret) + fretX(fret - 1));
        g.fillEllipse(juce::Rectangle<float>(5.0f, 5.0f).withCentre({ x, y }));
    };
    for (const int fret : { 3, 5, 7, 9, 15, 17, 19, 21 })
        dot(fret, 0.0f);
    dot(12, -10.0f);
    dot(12, 10.0f);

    // フレットとナット
    for (int fret = 1; fret <= phis::Guitar::kNumFrets; ++fret) {
        const float x = fretX(fret), half = boardHalfWidth(x);
        g.fillRect(juce::Rectangle<float>(0.9f, 2 * half).withCentre({ x, 0.0f }));
    }
    g.setColour(kInk);
    g.fillRect(juce::Rectangle<float>(3.4f, 42.0f).withCentre({ kScaleMm + 1.7f, 0.0f }));
}

// 指板の下にフレットの番号。文字まで逆さにならないよう、位置だけを画面の座標に直して描く
void drawFretNumbers(juce::Graphics& g, const juce::AffineTransform& transform)
{
    g.setFont(juce::Font(juce::FontOptions(11.0f)));
    g.setColour(kInk);
    for (const int fret : { 1, 3, 5, 7, 9, 12, 15 }) {
        const auto centre = juce::Point<float>(0.5f * (fretX(fret) + fretX(fret - 1)), -34.0f).transformedBy(transform);
        g.drawText(juce::String(fret), juce::Rectangle<float>(26.0f, 14.0f).withCentre(centre), juce::Justification::centred, false);
    }
}

void drawStrat(juce::Graphics& g, int selector)
{
    drawShape(g, stratBody(), kBodyFill, kInk, 2.0f);
    drawShape(g, stratPickguard(), kGuardFill, kFaint, 1.2f);

    // selector: 0 = ブリッジ … 4 = ネック
    drawPickup(g, 42.0f, -10.0f / 52.0f, selector <= 1, false);
    drawPickup(g, 99.0f, 0.0f, selector >= 1 && selector <= 3, false);
    drawPickup(g, 158.0f, 0.0f, selector >= 3, false);

    // トレモロのブリッジとサドル
    drawShape(g, roundedBar(-6.0f, 0.0f, 36.0f, 74.0f, 3.0f), kBackground, kInk, 1.4f);
    for (int s = 0; s < phis::Guitar::kNumStrings; ++s)
        drawShape(g, roundedBar(-6.0f, stringY(s, 0.0f), 22.0f, 8.4f, 1.5f), kGuardFill, kFaint, 0.8f);
    // ジャック
    drawShape(g, roundedBar(-80.0f, 88.0f, 20.0f, 38.0f, 11.0f, -0.35f), kBackground, kFaint, 1.2f);
    g.fillEllipse(juce::Rectangle<float>(8.0f, 8.0f).withCentre({ -80.0f, 88.0f }));
}

void drawTele(juce::Graphics& g, int selector)
{
    drawShape(g, teleBody(), kBodyFill, kInk, 2.0f);
    drawShape(g, telePickguard(), kGuardFill, kFaint, 1.2f);

    // ブリッジの鉄板に、斜めのピックアップが付いている
    drawShape(g, roundedBar(23.0f, 0.0f, 92.0f, 86.0f, 3.0f), kBackground, kInk, 1.4f);
    drawPickup(g, 44.5f, -13.0f / 52.0f, selector <= 1, false); // 音の計算（弦の位置で 54〜35mm）より傾きを控えめに描く
    drawPickup(g, 163.0f, 0.0f, selector >= 1, true);
    for (const int pair : { 0, 1, 2 }) // サドルは 2 本の弦で 1 個
        drawShape(g, roundedBar(0.0f, (stringY(2 * pair, 0.0f) + stringY(2 * pair + 1, 0.0f)) / 2, 9.0f, 18.0f, 4.0f), kGuardFill, kFaint, 0.8f);

    drawShape(g, roundedBar(8.0f, 107.0f, 168.0f, 42.0f, 21.0f), kBackground, kInk, 1.4f); // コントロールプレート
}
} // namespace

// ---- つまみ ----

void GuitarView::Look::drawRotarySlider(juce::Graphics& g, int x, int y, int width, int height, float position, float startAngle, float endAngle, juce::Slider& slider)
{
    const auto area = juce::Rectangle<int>(x, y, width, height).toFloat();
    const float size = std::min(area.getWidth(), area.getHeight()) - 3.0f;
    const auto circle = juce::Rectangle<float>(size, size).withCentre(area.getCentre());
    const auto centre = circle.getCentre();
    const auto line = slider.isMouseOverOrDragging() ? kLit : kInk;
    g.setColour(kBackground);
    g.fillEllipse(circle);
    g.setColour(line);
    g.drawEllipse(circle.reduced(1.0f), 1.8f);

    // いまの位置を指す線と、真ん中に名前
    const float angle = startAngle + position * (endAngle - startAngle);
    juce::Path pointer;
    pointer.addRoundedRectangle(-1.5f, -size * 0.5f, 3.0f, size * 0.22f, 1.5f);
    g.fillPath(pointer, juce::AffineTransform::rotation(angle).translated(centre));
    g.setColour(kInk);
    g.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)));
    g.drawText(slider.getName(), circle, juce::Justification::centred, false);
}

void GuitarView::Look::drawLinearSlider(juce::Graphics& g, int x, int y, int width, int height, float position, float, float, juce::Slider::SliderStyle, juce::Slider& slider)
{
    const float centreY = static_cast<float>(y) + 0.5f * static_cast<float>(height);
    const auto slot = juce::Rectangle<float>(static_cast<float>(width) + 10.0f, 5.0f).withCentre({ static_cast<float>(x) + 0.5f * static_cast<float>(width), centreY });
    g.setColour(kFaint);
    g.drawRoundedRectangle(slot, 2.5f, 1.2f);
    const int positions = juce::roundToInt(slider.getMaximum()) + 1;
    for (int i = 0; i < positions; ++i) {
        const float px = static_cast<float>(x) + static_cast<float>(width) * static_cast<float>(i) / static_cast<float>(positions - 1);
        g.fillEllipse(juce::Rectangle<float>(4.0f, 4.0f).withCentre({ px, centreY + 10.0f }));
    }
    const auto tip = juce::Rectangle<float>(12.0f, 20.0f).withCentre({ position, centreY - 1.0f });
    g.setColour(kBackground);
    g.fillRoundedRectangle(tip, 4.0f);
    g.setColour(slider.isMouseOverOrDragging() ? kLit : kInk);
    g.drawRoundedRectangle(tip, 4.0f, 1.8f);
}

// ---- 絵 ----

void GuitarView::Body::paint(juce::Graphics& g)
{
    g.fillAll(kBackground);
    const auto transform = toScreen(getLocalBounds());
    drawFretNumbers(g, transform);
    juce::Graphics::ScopedSaveState saved(g); // この関数を抜けると、座標の変換が元に戻る
    g.addTransform(transform);
    if (tele)
        drawTele(g, selector);
    else
        drawStrat(g, selector);
    drawNeck(g);
}

void GuitarView::Strings::paint(juce::Graphics& g)
{
    static constexpr std::array<float, 6> gauge { 1.6f, 1.35f, 1.1f, 0.85f, 0.7f, 0.6f }; // 見やすいように実物より太い [mm]
    static constexpr std::array<const char*, 6> names { "6th", "5th", "4th", "3rd", "2nd", "1st" };
    {
        juce::Graphics::ScopedSaveState saved(g);
        g.addTransform(toScreen(getLocalBounds()));
        for (int s = 0; s < phis::Guitar::kNumStrings; ++s) {
            const auto& st = state[static_cast<std::size_t>(s)];
            const float width = gauge[static_cast<std::size_t>(s)];
            const auto line = [&](float from, float to, juce::Colour colour, float thickness) {
                g.setColour(colour);
                g.drawLine(from, stringY(s, from), to, stringY(s, to), thickness);
            };
            const float stopped = fretX(st.fret), end = kScaleMm + 42.0f;
            // 6〜4 弦（巻弦）は太く黄みのある色、3〜1 弦（プレーン弦）は細い銀色。振動している部分はオレンジ
            line(0.0f, end, s < 3 ? juce::Colour(0xffc2ad84) : juce::Colour(0xffe8ebef), width);
            if (st.held)
                line(0.0f, stopped, kLit, width + 0.6f);
            if (!st.held)
                continue;

            // 押さえる位置。フレットのすぐ手前（ナット側）。ハーモニクスは、触れる節の真上
            float x = st.fret > 0 ? stopped + 0.4f * (fretX(st.fret - 1) - stopped) : kScaleMm + 9.0f;
            if (st.partial > 1)
                x = stopped * (1.0f - 1.0f / static_cast<float>(st.partial));
            const auto spot = juce::Rectangle<float>(9.5f, 9.5f).withCentre({ x, stringY(s, x) });
            if (st.partial > 1) { // ハーモニクスは TAB 譜と同じひし形
                juce::Path diamond;
                diamond.addQuadrilateral(spot.getCentreX(), spot.getY(), spot.getRight(), spot.getCentreY(), spot.getCentreX(), spot.getBottom(), spot.getX(), spot.getCentreY());
                g.setColour(juce::Colour(0xff7fe3ff));
                g.fillPath(diamond);
            } else if (st.dead) { // ブラッシングは ×
                g.setColour(juce::Colours::white);
                const auto c = spot.reduced(1.5f);
                g.drawLine({ c.getTopLeft(), c.getBottomRight() }, 1.8f);
                g.drawLine({ c.getBottomLeft(), c.getTopRight() }, 1.8f);
            } else if (st.fret == 0) { // 開放は白抜きの丸
                g.setColour(juce::Colour(0xff1e1f22));
                g.fillEllipse(spot);
                g.setColour(kLit);
                g.drawEllipse(spot.reduced(1.2f), 1.8f);
            } else {
                g.setColour(kLit);
                g.fillEllipse(spot);
                g.setColour(juce::Colour(0xff1e1f22));
                g.drawEllipse(spot, 0.7f);
            }
        }
    }

    // 下の欄: 弦ごとのフレット
    auto footer = getLocalBounds().toFloat().removeFromBottom(kFooterHeight).reduced(6.0f, 4.0f);
    const float cellWidth = footer.getWidth() / static_cast<float>(phis::Guitar::kNumStrings);
    for (int s = 0; s < phis::Guitar::kNumStrings; ++s) {
        const auto& st = state[static_cast<std::size_t>(s)];
        const auto cell = footer.removeFromLeft(cellWidth).reduced(3.0f, 0.0f);
        g.setColour(st.held ? juce::Colour(0xff5b3a12) : juce::Colour(0xff282a2f));
        g.fillRoundedRectangle(cell, 5.0f);
        g.setFont(juce::Font(juce::FontOptions(14.0f)));
        g.setColour(juce::Colour(0xffa9aeb6));
        g.drawText(names[static_cast<std::size_t>(s)], cell.withTrimmedLeft(12.0f), juce::Justification::centredLeft, false);
        juce::String text = "-";
        if (st.held) {
            text = st.fret == 0 ? juce::String("Open") : "Fret " + juce::String(st.fret);
            if (st.partial > 1) // 触れる位置をフレットで表す（12F, 7F, 5F …）
                text = "Harm. " + juce::String(juce::roundToInt(static_cast<float>(st.fret) - 12.0f * std::log2(1.0f - 1.0f / static_cast<float>(st.partial))));
            else if (st.dead)
                text = "Mute " + juce::String(st.fret);
        }
        g.setFont(juce::Font(juce::FontOptions(17.0f, juce::Font::bold)));
        g.setColour(st.held ? juce::Colours::white : juce::Colour(0xff6b7078));
        g.drawText(text, cell.withTrimmedRight(12.0f), juce::Justification::centredRight, false);
    }
}

// ---- 部品の組み立て ----

GuitarView::GuitarView(PhisGuitarProcessor& p)
    : processor_(p)
{
    body_.setBufferedToImage(true); // 一度描いたら、変わるまで画像を使い回す
    body_.setInterceptsMouseClicks(false, false);
    strings_.setInterceptsMouseClicks(false, false);
    addAndMakeVisible(body_);
    addAndMakeVisible(strings_);

    const auto addKnob = [&](juce::Slider& s, const char* id, std::unique_ptr<Attachment>& attachment) {
        s.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        s.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
        s.setLookAndFeel(&look_);
        s.setPopupDisplayEnabled(true, true, this); // 触れると値が出る
        addAndMakeVisible(s);
        attachment = std::make_unique<Attachment>(processor_.apvts, id, s);
        s.setDoubleClickReturnValue(true, 10.0); // ダブルクリックで全開に戻す
    };
    addKnob(volume_, "volume", volumeAttachment_);
    addKnob(tone1_, "tone1", tone1Attachment_);
    addKnob(tone2_, "tone2", tone2Attachment_);
    volume_.setName("VOL");
    tone2_.setName("T2");

    // セレクターは横に動くスライダー。値は左 = ブリッジだが、絵ではブリッジが右なので、部品ごと 180 度回す（resized）
    const auto addSelector = [&](juce::Slider& s, const char* id, std::unique_ptr<Attachment>& attachment) {
        s.setSliderStyle(juce::Slider::LinearHorizontal);
        s.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
        s.setLookAndFeel(&look_);
        s.setPopupDisplayEnabled(true, true, this);
        addChildComponent(s);
        attachment = std::make_unique<Attachment>(processor_.apvts, id, s);
        s.onValueChange = [this, &s] {
            if (!s.isVisible())
                return;
            body_.selector = juce::roundToInt(s.getValue());
            body_.repaint();
        };
    };
    addSelector(stratSelector_, "selector", stratSelectorAttachment_);
    addSelector(teleSelector_, "teleSelector", teleSelectorAttachment_);

    for (std::size_t s = 0; s < lastCount_.size(); ++s) // 画面を開く前に弾いた音は光らせない
        lastCount_[s] = phis::FretDisplay::unpack(processor_.fretDisplay[s].load()).count;
}

GuitarView::~GuitarView()
{
    for (auto* s : { &volume_, &tone1_, &tone2_, &stratSelector_, &teleSelector_ })
        s->setLookAndFeel(nullptr);
}

void GuitarView::setModel(phis::GuitarModel model)
{
    const bool tele = model == phis::GuitarModel::tele;
    body_.tele = tele;
    tone1_.setName(tele ? "TONE" : "T1");
    tone2_.setVisible(!tele);
    stratSelector_.setVisible(!tele);
    teleSelector_.setVisible(tele);
    body_.selector = juce::roundToInt((tele ? teleSelector_ : stratSelector_).getValue());
    resized();
    body_.repaint();
    repaint();
}

void GuitarView::resized()
{
    body_.setBounds(getLocalBounds());
    strings_.setBounds(getLocalBounds());
    const auto transform = toScreen(getLocalBounds());
    const auto place = [&](juce::Component& c, float xMm, float yMm, int width, int height) {
        const auto centre = juce::Point<float>(xMm, yMm).transformedBy(transform).roundToInt();
        c.setBounds(juce::Rectangle<int>(width, height).withCentre(centre));
    };
    constexpr int knob = 46;
    if (body_.tele) {
        place(teleSelector_, 62.0f, 107.0f, 64, 40);
        place(volume_, 8.0f, 107.0f, knob, knob);
        place(tone1_, -42.0f, 107.0f, knob, knob);
    } else {
        place(stratSelector_, 102.0f, 70.0f, 84, 40);
        place(volume_, 44.0f, 76.0f, knob, knob);
        place(tone1_, 6.0f, 98.0f, knob, knob);
        place(tone2_, -33.0f, 118.0f, knob, knob);
    }
    for (auto* s : { &stratSelector_, &teleSelector_ }) { // 描画もマウスの位置も一緒に回る
        const auto centre = s->getBounds().toFloat().getCentre();
        s->setTransform(juce::AffineTransform::rotation(juce::MathConstants<float>::pi, centre.x, centre.y));
    }
}

void GuitarView::refresh()
{
    const auto now = juce::Time::getMillisecondCounter();
    bool changed = false;
    for (std::size_t s = 0; s < strings_.state.size(); ++s) {
        auto next = phis::FretDisplay::unpack(processor_.fretDisplay[s].load());
        // 画面の更新（1/30 秒）より短い音は、見に来たときにはもう離されている。弾いた回数が増えていたら、しばらく光らせる
        if (next.count != lastCount_[s]) {
            lastCount_[s] = next.count;
            showUntil_[s] = now + 150;
        }
        if (!next.held && next.count != 0 && now < showUntil_[s])
            next.held = true;
        if (next.pack() != strings_.state[s].pack()) {
            strings_.state[s] = next;
            changed = true;
        }
    }
    if (changed)
        strings_.repaint();
}
