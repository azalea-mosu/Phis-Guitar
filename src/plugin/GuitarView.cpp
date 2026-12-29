#include "GuitarView.h"

#include <algorithm>
#include <cmath>

namespace {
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

// 立体に見せるための、上が明るく下が暗い金属
void fillMetal(juce::Graphics& g, const juce::Path& path)
{
    const auto b = path.getBounds();
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xfff1f3f5), b.getBottomLeft(), juce::Colour(0xff8d949c), b.getTopLeft(), false));
    g.fillPath(path);
    g.setColour(juce::Colour(0x90303336));
    g.strokePath(path, juce::PathStrokeType(0.6f));
}

juce::Path roundedBar(float centreX, float centreY, float width, float height, float corner, float slantPerMm = 0.0f)
{
    juce::Path p;
    p.addRoundedRectangle(centreX - width / 2, centreY - height / 2, width, height, corner);
    // 斜めのピックアップ: y が大きい（1 弦側）ほど x をずらす
    p.applyTransform(juce::AffineTransform(1.0f, slantPerMm, -slantPerMm * centreY, 0.0f, 1.0f, 0.0f));
    return p;
}

// ピックアップ 1 個。使っていないものは暗く描く
void drawPickup(juce::Graphics& g, float x, float slant, bool active, bool metalCover, juce::Colour cover)
{
    const auto shape = roundedBar(x, 0.0f, metalCover ? 19.0f : 21.0f, 78.0f, metalCover ? 6.0f : 9.0f, slant);
    if (active) { // 使っているピックアップのまわりを光らせる
        g.setColour(juce::Colour(0xffffb347).withAlpha(0.75f));
        g.strokePath(shape, juce::PathStrokeType(5.0f));
    }
    if (metalCover)
        fillMetal(g, shape);
    else {
        g.setColour(cover);
        g.fillPath(shape);
        g.setColour(juce::Colour(0x80202020));
        g.strokePath(shape, juce::PathStrokeType(0.6f));
        for (int s = 0; s < phis::Guitar::kNumStrings; ++s) {
            const float y = stringY(s, x);
            g.setColour(juce::Colour(0xff8f969d));
            g.fillEllipse(juce::Rectangle<float>(5.4f, 5.4f).withCentre({ x + slant * y, y }));
        }
    }
    if (!active) {
        g.setColour(juce::Colours::black.withAlpha(0.22f));
        g.fillPath(shape);
    }
}

void drawNeck(juce::Graphics& g, bool maple)
{
    // 指板（22 フレットの少し先まで）とヘッドの付け根
    const float end = 178.0f;
    juce::Path head;
    head.startNewSubPath(kScaleMm, -21.0f);
    head.cubicTo(kScaleMm + 14, -22, kScaleMm + 24, -32, kScaleMm + 48, -38);
    head.lineTo(kScaleMm + 48, 34);
    head.cubicTo(kScaleMm + 26, 30, kScaleMm + 14, 22, kScaleMm, 21);
    head.closeSubPath();
    g.setColour(juce::Colour(0xffd9a75f));
    g.fillPath(head);

    juce::Path board;
    board.startNewSubPath(end, -boardHalfWidth(end));
    board.lineTo(kScaleMm, -boardHalfWidth(kScaleMm));
    board.lineTo(kScaleMm, boardHalfWidth(kScaleMm));
    board.lineTo(end, boardHalfWidth(end));
    board.closeSubPath();
    g.setColour(juce::Colours::black.withAlpha(0.35f)); // 影
    g.fillPath(board, juce::AffineTransform::translation(0.0f, -3.0f));
    const auto wood = maple ? juce::Colour(0xffe2b46c) : juce::Colour(0xff4b2e20);
    g.setGradientFill(juce::ColourGradient(wood.brighter(0.12f), 0, 28, wood.darker(0.18f), 0, -28, false));
    g.fillPath(board);

    // ポジションマーク
    g.setColour(maple ? juce::Colour(0xff2b2420) : juce::Colour(0xffe9e4d4));
    const auto dot = [&](int fret, float y) {
        const float x = 0.5f * (fretX(fret) + fretX(fret - 1));
        g.fillEllipse(juce::Rectangle<float>(6.0f, 6.0f).withCentre({ x, y }));
    };
    for (const int fret : { 3, 5, 7, 9, 15, 17, 19, 21 })
        dot(fret, 0.0f);
    dot(12, -10.0f);
    dot(12, 10.0f);

    // フレットとナット
    for (int fret = 1; fret <= phis::Guitar::kNumFrets; ++fret) {
        const float x = fretX(fret), half = boardHalfWidth(x);
        g.setColour(juce::Colour(0xffc9ced3));
        g.fillRect(juce::Rectangle<float>(1.7f, 2 * half).withCentre({ x, 0.0f }));
    }
    g.setColour(juce::Colour(0xfff4efe0));
    g.fillRect(juce::Rectangle<float>(4.0f, 42.0f).withCentre({ kScaleMm + 2.0f, 0.0f }));
}

// 指板の下にフレットの番号。文字まで逆さにならないよう、位置だけを画面の座標に直して描く
void drawFretNumbers(juce::Graphics& g, const juce::AffineTransform& transform)
{
    g.setFont(juce::Font(juce::FontOptions(11.0f)));
    g.setColour(juce::Colour(0xffe3e6ea));
    for (const int fret : { 1, 3, 5, 7, 9, 12, 15 }) {
        const auto centre = juce::Point<float>(0.5f * (fretX(fret) + fretX(fret - 1)), -34.0f).transformedBy(transform);
        g.drawText(juce::String(fret), juce::Rectangle<float>(26.0f, 14.0f).withCentre(centre), juce::Justification::centred, false);
    }
}

void drawStrat(juce::Graphics& g, int selector)
{
    const auto body = stratBody();
    // 3 色のサンバースト: 中央が黄色、外へ向かって赤、黒
    juce::ColourGradient burst(juce::Colour(0xfff0b04a), 85, 0, juce::Colour(0xff17100d), 85, 215, true);
    burst.addColour(0.45, juce::Colour(0xffe08a30));
    burst.addColour(0.66, juce::Colour(0xff9c2a18));
    burst.addColour(0.84, juce::Colour(0xff2a1310));
    g.setGradientFill(burst);
    g.fillPath(body);
    g.setColour(juce::Colour(0xff0c0908));
    g.strokePath(body, juce::PathStrokeType(2.0f));

    const auto guard = stratPickguard();
    g.setColour(juce::Colours::black.withAlpha(0.35f));
    g.fillPath(guard, juce::AffineTransform::translation(0.0f, -2.0f));
    g.setColour(juce::Colour(0xfff1eee2));
    g.fillPath(guard);
    g.setColour(juce::Colour(0xff77756c));
    g.strokePath(guard, juce::PathStrokeType(0.8f));

    // selector: 0 = ブリッジ … 4 = ネック
    const juce::Colour cover(0xffdedacb);
    drawPickup(g, 42.0f, -10.0f / 52.0f, selector <= 1, false, cover);
    drawPickup(g, 99.0f, 0.0f, selector >= 1 && selector <= 3, false, cover);
    drawPickup(g, 158.0f, 0.0f, selector >= 3, false, cover);

    // トレモロのブリッジとサドル
    fillMetal(g, roundedBar(-6.0f, 0.0f, 36.0f, 74.0f, 3.0f));
    for (int s = 0; s < phis::Guitar::kNumStrings; ++s)
        fillMetal(g, roundedBar(-6.0f, stringY(s, 0.0f), 22.0f, 9.2f, 1.5f));
    // ジャック
    fillMetal(g, roundedBar(-84.0f, 104.0f, 22.0f, 42.0f, 11.0f, -0.35f));
    g.setColour(juce::Colour(0xff26282b));
    g.fillEllipse(juce::Rectangle<float>(10.0f, 10.0f).withCentre({ -84.0f, 104.0f }));
}

void drawTele(juce::Graphics& g, int selector)
{
    const auto body = teleBody();
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xffecc47c), 85, 0, juce::Colour(0xffb9823a), 85, 215, true));
    g.fillPath(body);
    g.setColour(juce::Colour(0xff7a5524));
    g.strokePath(body, juce::PathStrokeType(2.0f));

    const auto guard = telePickguard();
    g.setColour(juce::Colours::black.withAlpha(0.35f));
    g.fillPath(guard, juce::AffineTransform::translation(0.0f, -2.0f));
    g.setColour(juce::Colour(0xff1b1b1d));
    g.fillPath(guard);
    g.setColour(juce::Colour(0xff55565a));
    g.strokePath(guard, juce::PathStrokeType(0.8f));

    // ブリッジの鉄板に、斜めのピックアップが付いている
    fillMetal(g, roundedBar(23.0f, 0.0f, 92.0f, 86.0f, 3.0f));
    drawPickup(g, 44.5f, -13.0f / 52.0f, // 音の計算（弦の位置で 54〜35mm）より傾きを控えめに描く
               selector <= 1, false, juce::Colour(0xff222326));
    drawPickup(g, 163.0f, 0.0f, selector >= 1, true, {});
    for (const int pair : { 0, 1, 2 }) // サドルは 2 本の弦で 1 個
        fillMetal(g, roundedBar(0.0f, (stringY(2 * pair, 0.0f) + stringY(2 * pair + 1, 0.0f)) / 2, 9.0f, 19.0f, 4.0f));

    fillMetal(g, roundedBar(8.0f, 107.0f, 168.0f, 42.0f, 21.0f)); // コントロールプレート
}
} // namespace

// ---- つまみ ----

void GuitarView::Look::drawRotarySlider(juce::Graphics& g, int x, int y, int width, int height, float position, float startAngle, float endAngle, juce::Slider& slider)
{
    const auto area = juce::Rectangle<int>(x, y, width, height).toFloat();
    const float size = std::min(area.getWidth(), area.getHeight()) - 3.0f;
    const auto circle = juce::Rectangle<float>(size, size).withCentre(area.getCentre());
    const auto centre = circle.getCentre();
    const bool hot = slider.isMouseOverOrDragging();
    g.setColour(juce::Colours::black.withAlpha(0.35f));
    g.fillEllipse(circle.translated(0.0f, 2.0f));

    const auto top = tele ? juce::Colour(0xfff4f6f8) : juce::Colour(0xfffdfbf2);
    const auto bottom = tele ? juce::Colour(0xff868d95) : juce::Colour(0xffcfcab8);
    g.setGradientFill(juce::ColourGradient(top, circle.getTopLeft(), bottom, circle.getBottomRight(), false));
    g.fillEllipse(circle);
    g.setColour(hot ? juce::Colour(0xffff9a2e) : juce::Colour(0xff55534c));
    g.drawEllipse(circle, hot ? 2.0f : 1.0f);

    // 目盛りの線（いまの位置）と、真ん中に名前
    const float angle = startAngle + position * (endAngle - startAngle);
    juce::Path pointer;
    pointer.addRoundedRectangle(-1.6f, -size * 0.49f, 3.2f, size * 0.2f, 1.5f);
    g.setColour(juce::Colour(0xffc2410c));
    g.fillPath(pointer, juce::AffineTransform::rotation(angle).translated(centre));
    g.setColour(juce::Colour(0xff2b2b2b));
    g.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)));
    g.drawText(slider.getName(), circle, juce::Justification::centred, false);
}

void GuitarView::Look::drawLinearSlider(juce::Graphics& g, int x, int y, int width, int height, float position, float, float, juce::Slider::SliderStyle, juce::Slider& slider)
{
    const float centreY = static_cast<float>(y) + 0.5f * static_cast<float>(height);
    const auto slot = juce::Rectangle<float>(static_cast<float>(width) + 10.0f, 5.0f).withCentre({ static_cast<float>(x) + 0.5f * static_cast<float>(width), centreY });
    g.setColour(juce::Colour(0xff17181a));
    g.fillRoundedRectangle(slot, 2.5f);
    const int positions = juce::roundToInt(slider.getMaximum()) + 1;
    for (int i = 0; i < positions; ++i) {
        const float px = static_cast<float>(x) + static_cast<float>(width) * static_cast<float>(i) / static_cast<float>(positions - 1);
        g.fillEllipse(juce::Rectangle<float>(4.0f, 4.0f).withCentre({ px, centreY + 10.0f }));
    }
    const auto tip = juce::Rectangle<float>(12.0f, 20.0f).withCentre({ position, centreY - 1.0f });
    g.setColour(tele ? juce::Colour(0xff1d1d20) : juce::Colour(0xfffbf8ec));
    g.fillRoundedRectangle(tip, 4.0f);
    g.setColour(slider.isMouseOverOrDragging() ? juce::Colour(0xffff9a2e) : juce::Colour(0xff55534c));
    g.drawRoundedRectangle(tip, 4.0f, slider.isMouseOverOrDragging() ? 2.0f : 1.0f);
}

// ---- 絵 ----

void GuitarView::Body::paint(juce::Graphics& g)
{
    // 黒いボディの縁が沈まないよう、ギターの後ろを少し明るくする
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xff69707b), 0.65f * static_cast<float>(getWidth()), 0.45f * static_cast<float>(getHeight()),
                                           juce::Colour(0xff24262a), 0.65f * static_cast<float>(getWidth()), 1.3f * static_cast<float>(getHeight()), true));
    g.fillAll();
    const auto transform = toScreen(getLocalBounds());
    drawFretNumbers(g, transform);
    juce::Graphics::ScopedSaveState saved(g); // この関数を抜けると、座標の変換が元に戻る
    g.addTransform(transform);
    if (tele)
        drawTele(g, selector);
    else
        drawStrat(g, selector);
    drawNeck(g, tele);
}

void GuitarView::Strings::paint(juce::Graphics& g)
{
    static constexpr std::array<float, 6> gauge { 1.6f, 1.35f, 1.1f, 0.85f, 0.7f, 0.6f }; // 見やすいように実物より太い [mm]
    static constexpr std::array<const char*, 6> names { "6th", "5th", "4th", "3rd", "2nd", "1st" };
    const juce::Colour lit(0xffffa033);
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
            const float stopped = fretX(st.fret);
            // 振動している部分は、弦の後ろを光らせる。弦そのものを塗ると、プレーン弦まで巻弦のような色に見えた
            if (st.held)
                line(0.0f, stopped, lit.withAlpha(0.75f), width + 3.0f);
            const float end = kScaleMm + 42.0f;
            if (!st.held)
                line(0.0f, end, juce::Colours::black.withAlpha(0.45f), width + 0.7f); // 白いピックガードの上でも見えるように
            if (s < 3) { // 6〜4 弦は巻弦: 暗い地に、巻線の縞を重ねる
                line(0.0f, end, juce::Colour(0xff6f5a3a), width);
                g.setColour(juce::Colour(0xffe0c795));
                const float dashes[] { 0.9f, 0.9f };
                g.drawDashedLine({ 0.0f, stringY(s, 0.0f), end, stringY(s, end) }, dashes, 2, width);
            } else { // 3〜1 弦は巻いていないプレーン弦: なめらかな銀色
                line(0.0f, end, juce::Colour(0xfff0f3f6), width);
            }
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
                g.setColour(juce::Colour(0xff3a2204));
                g.fillEllipse(spot);
                g.setColour(lit);
                g.drawEllipse(spot.reduced(1.2f), 1.8f);
            } else {
                g.setColour(lit);
                g.fillEllipse(spot);
                g.setColour(juce::Colour(0xff3a2204));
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
    look_.tele = body_.tele = tele;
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
