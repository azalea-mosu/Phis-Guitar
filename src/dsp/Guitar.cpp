#include "Guitar.h"
#include "LevelTable.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace phis {

namespace {

// 起電力の大きさの換算: 内部の速度の単位 → ボルト。
// 強めのストロークで出力のピークが数百 mV になるよう、実測で合わせた値。
constexpr float kEmfVoltsPerUnit = 0.15f;

// ---- フレットへの当たり（ビビり）----
// 弦が大きく振れると、指板側（ピックアップと同じ下向き）にあるフレットに当たる。
// 当たると振動が押し戻され、その度に細かいパルスが生まれて、倍音の間を埋める「ザラッ」とした音になる。
// 実機の 6 弦開放では、振幅の大きい最初の数秒だけ倍音がぼやけ、うなりで振幅が膨らむたびに強まっていた。
// 当たる点: 振動長のブリッジから 45% のところ（開放なら 14 フレットあたり）。
constexpr float kContactRatio = 0.45f;
// ---- 弦のループの中でのフレットへの当たり（GuitarString::setFretContacts）----
// 弦は「押さえたフレット（開放ならナット）の上」から「ブリッジのサドル」まで、まっすぐ張られている。
// フレットの頭はどれも同じ高さとすると、フレット k での弦との隙間は直線で
//   隙間 = ナット側の高さ × β + サドル側の高さ × (1 - β)     β = フレット k のブリッジからの距離 / 振動する長さ
// 押さえたときのナット側の高さは 0（弦はフレットの頭に乗っている）。押さえたすぐ上のフレットは隙間が小さく、
// 振れ幅も小さい（節に近い）が、比べると隙間の方が速く小さくなるので、一番当たりやすい。
// 押さえたフレットからブリッジ側へ何本まで調べるか
constexpr int kContactFrets = 8;
// サドル側の高さ（フレットの頭の面から）[mm]。12 フレットでの弦高 約 1.8mm（6 弦）〜 1.5mm（1 弦）の 2 倍。
constexpr float kSaddleGapMm[6] = { 3.6f, 3.5f, 3.4f, 3.2f, 3.1f, 3.0f };
constexpr float kNutGapMm = 0.4f; // 開放弦のナット側の高さ（1 フレットの上）
// 弦のループの中でのフレットへの当たり（GuitarString::applyFretContacts）。
// 隙間は実物の 0.4 倍（モデルの変位の単位が実際の mm より小さいため）。
// このとき 5F・ベロシティ 0.8 の 6 弦で、当たりのない振れ幅は隙間の約 1.2〜2 倍（最初の 0.1 秒）、
// 1.0 で約 3 倍になり、強く弾いたときだけ波形がくずれる（6 弦 強: 周期ごとの相関 0.79、実機 0.60〜0.81）。
// 音量は当たりなしと比べてベロシティ 0.8 で 0.5dB、1.0 で 1〜2dB 小さいだけ
// （以前は当たりの直し方の誤りで、巻弦が 4〜10dB 小さくなっていた）。
constexpr bool kFretContactEnabled = true;
constexpr float kFretContactGapScale = 0.4f; // 開放弦
// 押弦の倍率。6 弦 → 1 弦。弾く位置を変えた録音と、押弦の 2 倍音に合わせて狭めた。
// 当たりが増えると、弾く位置で決まる倍音の谷が埋まり、2 倍音の出すぎと 5 倍音の不足が一緒に減る。
constexpr float kFrettedContactGapScale[6] = { 0.4f, 0.25f, 0.33f, 0.35f, 0.35f, 0.35f };
// 当たった瞬間の「カチッ」: ぶつかる速さに比例したノイズを、約 1ms で減衰させながらピックアップの信号に足す。
// 押し戻しだけだと毎周期同じ形のひずみ（倍音）にしかならないが、衝突音は毎回ばらばらなので
// 倍音の間が埋まる（実機の 6 弦で見えた「もや」）。
// 弦のループに戻すと、衝突音で弦がさらに揺れて次の衝突を呼び、暴走したので外に出している。
// （そのため弦の振動そのものは変わらない。フレットで振幅が頭打ちになる効果は入っていない）
// 押弦したときに指とフレットで余分に速く減衰する量（1/T60 に足す値 [1/秒]）。
// 実機の押弦（ネック PU、5・7・12 フレット）の帯域ごとの減衰を、開放弦のカーブと比べて求めた。
// 巻弦 0.03、プレーン弦 0.015（縦と横のうなりの谷を除いて基音を測り直すと、プレーン弦は小さかった）。6 弦 → 1 弦。
// 巻弦は最初 0.05 にしたが、低音の基音を伸ばした（GuitarString の kLowFreqRateScale）後に倍音ごとの T60 で測り直すと、
// 押弦の巻弦の基音が実機 17 秒 / モデル 11 秒と短く、6〜7 秒後の残り方も 10dB ほど速く消えていたので下げた。
// 3 弦だけ 0.007（下の 3 弦の中域の減衰を強めた分、全体を少し弱めた。28 節の後の減衰の合わせ直し）
constexpr float kFrettedLossRate[6] = { 0.03f, 0.03f, 0.03f, 0.007f, 0.015f, 0.015f };
// 押弦したときに高域（2.5kHz）で 1 周ごとに余分に失う量 [dB]。6 弦 → 1 弦。
// 太めの弦（5・4・3 弦）で大きく、細い 2・1 弦はほぼ 0 だった。6 弦は 5・7F がビビりの音で測れず、12F の値。
constexpr float kFrettedHighDb[6] = { 0.05f, 0.06f, 0.08f, 0.055f, 0.005f, 0.0f };
// 押弦したときに縦の振動だけ約 700Hz より上で速く消える量（1/T60 に足す値 [1/秒]）。6 弦 → 1 弦。
// 実機の押弦（ネック・ブリッジ PU）の「弾いた直後は中域が速く落ち、その後ゆっくり残る」減り方に合わせた。
// 巻弦ではっきりしていて、プレーン弦は弱かった。
// 効き始める周波数は kFrettedVerticalCornerHz。5 弦は 350Hz から 0.35、3 弦は 0.1 に（減衰の合わせ直し）:
//   5 弦の 400〜800Hz は実機 −17dB/秒 / モデル −10 と遅かった。ここは縦の振動が主（横は 200Hz のローパスで小さい）だが、
//   縦の中域の減衰は 700Hz より上にしか効いていなかった
constexpr float kFrettedVerticalMidRate[6] = { 0.6f, 0.35f, 0.6f, 0.1f, 0.15f, 0.15f };
constexpr float kFrettedVerticalCornerHz[6] = { 700.0f, 350.0f, 700.0f, 700.0f, 700.0f, 700.0f };
// 押弦したときに横の振動へ入る励振のローパス [Hz]（0 = なし）。遅い成分が高域ほど弱い巻弦だけ。
// 押弦したときの横の振動（遅い成分）に足す中域の減衰の速さ [1/T60 に足す値, 1/秒] と、それが効き始める周波数 [Hz]。
// 巻弦は、横と縦を別々に鳴らして測ると、横が実機の遅い成分より 4〜8dB 強く、400Hz〜1.6kHz で減り方が遅かった
// （400〜800Hz: 毎秒 6dB / 実機 12dB）。ネック・ブリッジどちらの録音でも、0.5〜2kHz が 2〜3 秒で実機より 8〜12dB 大きく残っていた。
// ローパスを 400 → 200Hz、中域の減衰を 0.04 → 0.12（400Hz から）にして、強さは実機どおり
// （横−縦: 400〜800Hz −14.5dB / 実機 −13、800〜1600Hz −19 / −21、1.6〜3.2kHz −26 / −26）、残り方の差は 2〜5dB になった。
// プレーン弦は強めると逆に速く消えすぎたので、以前の値のまま。
// 4 弦だけ、その後に倍音ごとに測り直すと逆に 400Hz〜1.6kHz が実機より速く消えていた
// （dB/秒 実機 / モデル: 400〜800Hz −9 / −15、800〜1600Hz −15 / −24。「4 倍音が実機の方がよく残る」の主な原因）。
// 4 弦はローパス 400Hz・中域の減衰 0.06 にして −10 / −16 になった。
constexpr float kFrettedHorizontalLpHz[6] = { 200.0f, 200.0f, 400.0f, 0.0f, 0.0f, 0.0f };
// 減衰の合わせ直し（0.3〜1.5 秒の dB/秒、実機 / 変更前 → 変更後）:
//   3 弦: 0.2・900Hz から（800〜1600Hz −26 / −11 → −20、1.6〜3.2kHz −31 / −21 → −33）
//   2 弦: 0.055（下の横の高域を弱めた分の 800〜1600Hz をそろえる）
//   4 弦: 0.03（400〜800Hz −9 / −13 → −12）
constexpr float kFrettedHorizontalMidRate[6] = { 0.12f, 0.12f, 0.015f, 0.2f, 0.055f, 0.05f };
constexpr float kFrettedHorizontalCornerHz[6] = { 400.0f, 400.0f, 400.0f, 900.0f, 700.0f, 700.0f };
// 押弦したとき、ピックが離れる瞬間の鋭い山の高さ（押す力の最大値に対する倍率。形は GuitarString.cpp）。
// 実機の押弦の波形を拡大すると、ピックが押している間なだらかに上がったあと、離す瞬間にさらに上へ鋭く跳ね、
// それから大きく下へ振れていた（弦がピックの縁を滑って外れるとき、ピックの先がしなって弾け、力が一瞬強くなる）。
// モデルは「なだらかに上がって、離すとそのまま 0」だったので、エネルギー（RMS）を合わせても
// 弾いた瞬間の波形のピークが実機より 3〜5dB 低く、音圧が小さく聞こえていた（とくにブリッジ PU）。
// 山を足すと、押弦の最初 20ms のピークの差は ±1.5dB ほどになった。
// 開放弦は、もともとモデルの方がピークが 1〜2dB 大きく（実機の録音でも山は目立たなかった）、入れていない。
// 押さえた弦は振動する部分が短く硬いので、ピックの縁で弾けやすいと考えられる。
// 弦ごとの値（6 弦 → 1 弦）。最初は全部 2 だったが、弾いた瞬間 (0〜5ms) を帯域ごとに比べ直すと:
//   巻弦: 2〜8kHz が実機より +3〜6dB 多かった → 半分の 1
//   プレーン弦: ピークが実機より 1.5〜4dB 低く、8〜12kHz も足りなかった → 倍の 4
// （山の幅を変えても合わなかった: 広げると 2kHz より上が減り、狭めると 4〜12kHz が出すぎた）
// ピックの保持（GuitarString.cpp の kPickHoldFretted）を入れると、押す力の変化が小さくなって弾いた瞬間の
// ピークが下がったので、巻弦 2.5・プレーン弦 4.8 に上げた（巻弦はピックのローパスも下げて高域をそろえた）
// 弦ごとに比べ直すと（弾いた直後 20ms の帯域を、3 フレット × 2 ピックアップの 6 音で）、実機の 1 弦は 2 弦より
// ネック PU の 2〜4kHz が 11dB、12〜16kHz が 13dB 明るく、6 音とも同じ傾向だった。モデルは 1・2 弦がほぼ同じ明るさで、
// 1 弦は 2〜16kHz が 3〜20dB 暗く、2 弦は 2〜8kHz が 3〜9dB 明るかった。
//   1 弦: 山を 2 倍（9.6）、幅を 0.4 倍に（kReleaseSnapWidth）。高さだけ、ピックのローパスだけでは 4kHz より上が増えなかった
//         （幅 0.1ms のガウス形は、それ自体が 8kHz で −27dB のローパス）
//   2 弦: 山を 0.3 倍（1.5）。ピックのローパスを下げると、4〜8kHz より先に 12〜16kHz が削れすぎた
// 5 弦は 3.0（減衰の合わせ直しで縦の中域を速くした分、弾いた直後のピークが 1〜2dB 下がったので戻した）
// フレットへの当たりの向きを直すと巻弦の直後のピークが下がったので、上げ直した（2.5・3.0・2.5 → 3.0・5.5・4.5）。
// 高さだけを上げると 8kHz より上が相対的に暗くなったので、5・4 弦は幅（kReleaseSnapWidth）も狭めた
constexpr float kReleaseSnap[6] = { 3.0f, 5.5f, 4.5f, 4.8f, 1.5f, 13.0f };
// 押弦を弾く強さ（振れ幅）の補正 [dB]。6 弦 → 1 弦。
// 1 弦は離す山を細く高くしたので、音量をそろえる計算（buildExcitation の「音量」）が振れ幅を大きくしすぎ、
// 押弦の持続音がほかの弦に対して実機より平均約 10dB 大きかった（5・7・12F、ネック・ブリッジとも。開放弦は合っていた）。
// 音色の比較は 1 音ずつ音量をそろえていたので、気づいていなかった。
constexpr float kFrettedPluckLevelDb[6] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, -11.0f };
constexpr float kReleaseSnapWidth[6] = { 1.0f, 0.5f, 0.7f, 1.0f, 1.0f, 0.3f };
// 強く弾いたとき（ベロシティ 1.0）の変化。6 弦 → 1 弦。0.8 では 0dB・1 倍で、間は直線。
// 録音 C（5F、ブリッジ PU）の中→強で、弾いた直後 3ms のピークの増え方は弦ごとに大きく違った
// （6 弦 +5、5 弦 +11、4 弦 +14、3 弦 +12、2 弦 +11、1 弦 +17dB）。全弦同じ設定だと 1〜4 弦が 5〜9dB 足りず、
// 強く弾いても迫力が出なかった。1 弦ずつ、ピークと低域（60〜500Hz、増えすぎないこと）の両方で選んだ。
//   高域の量を増やすだけだと、1 次のシェルフなので低域まで持ち上がる。
//   境目を高くし、振れ幅を下げると、低域を増やさずにピークを出せる。
//   4・1 弦はピークを完全に合わせると低域が出すぎたので、1〜4dB 手前で止めてある。
constexpr float kHardShelfDb[6] = { 8.0f, 14.0f, 24.0f, 26.0f, 26.0f, 28.0f };
constexpr float kHardShelfHz[6] = { 1500.0f, 1500.0f, 1500.0f, 4000.0f, 4000.0f, 4000.0f };
constexpr float kHardGain[6] = { 0.9f, 0.8f, 0.5f, 0.6f, 0.6f, 0.6f };

// ---- 強く弾いた瞬間だけの大きな振れ（普通に弾いた音だけ） ----
// 実機の強いピッキングは、最初の 20ms ほどだけ全部の帯域が大きく、余韻は中くらいの強さと変わらない。
// 別々の日の 2 つの録音（単音の弱・中・強と、コードを弾いた曲）で同じ形だった。
// 700Hz 以下を余韻と比べると、単音の強で最初の 4ms が +10dB、次の 4ms が +5dB。モデルは +1dB と -1dB しかなかった。
// 大きく引っぱった弦は、最初の数周期で余分なエネルギーを失う（フレットや指に当たる、など）と考え、
// 励振を kBurstDb 大きくして、増やした分を GuitarString の kBurstSec の時定数で失わせる。
constexpr float kBurstDb = 9.61f;
// 高域のシェルフ（上の kHardShelfDb）は、境目を上げ、押す時間を延ばして 0.7〜2.5kHz の出すぎを抑える（1.0 での倍率）
constexpr float kBurstShelfHzScale = 2.65f;
constexpr float kBurstPushScale = 2.94f;
// 0.8 → 1.0 の途中では、振れ幅が先に増え、明るさ（高域）は後から増える。
// コードの録音は「最初の低音は大きいのに、高域は控えめ」という、この途中の状態だった
constexpr float kBurstShelfCurve = 1.45f;

// 弾いた直後の音程の上がり（普通に弾いた、押さえた弦だけ）。6 弦 → 1 弦。
// 開放弦は別の録音（中）で +6〜12 セント上がり、モデルと合っているので変えない。
// 単音の録音（5F・中）で、弾いた直後 60ms は 2 秒後より +0〜6 セントなのに、モデルは +2〜25 セント上がっていた。
// 弦ごとに違うだけ音程がずれるので、和音がにごる。コードの録音でも、実機の音程はほとんど動かなかった。
constexpr float kPluckTensionScale[6] = { 0.165f, 0.083f, 0.055f, 0.11f, 0.165f, 0.55f };
// 強く弾いたときは、実機も最初の 60ms だけ +8〜20 セント上がる。0.8 → 1.0 で係数を大きくする（1.0 での倍率）
constexpr float kPluckTensionHard[6] = { 1.8f, 1.8f, 3.0f, 3.0f, 3.0f, 3.0f };
constexpr float kOpenTensionHard = 0.65f; // 開放弦: 最初の振れが大きくなった分を差し引いて、6 弦の最強の上がりを約 +10 セントに保つ
// 押弦したプレーン弦（3・2・1 弦）の横の振動で、8kHz 付近だけを 1 周ごとに削る量 [dB]。6 弦 → 1 弦。
// 実機のプレーン弦の押弦は、0.25〜1 秒の 4〜8kHz がモデルより小さかった（明るいアタックがすぐ消える）。
// 縦と横を別々に鳴らすと、残っていた 4〜8kHz は横の振動だった
// （縦の高域の損失 kFrettedHighDb を増やしても、残る高域は減らなかった）。
// 弾いた瞬間の明るさは、ピックが離れる瞬間の山（GuitarString.cpp の kReleaseSnap）で作る。
// 減衰の合わせ直しで、4 弦にも 0.27 を入れた（1.6〜3.2kHz −30 / −19 → −21、3.2〜6.4kHz −36 / −22 → −33。
// 4 弦は縦の高域の損失を増やしても変わらず、0.3 秒以降の高域は横の振動だった）。
// 2 弦は 0.05 に（3.2〜6.4kHz −27 / −36 → −29）
constexpr float kFrettedHorizontalHighDb[6] = { 0.0f, 0.0f, 0.27f, 0.1f, 0.05f, 0.1f };

// 普通に弾いた音の、押弦の損失。上の表（1 つずつ手で決めた値）から、3 つの録音（ネック・ブリッジ PU の 5・7・12F と、
// 強さを変えた 5F）の「帯域ごとの音量の減り方」を同時に見て、どの録音も大きく悪くしない範囲で探し直した。
// 1 つの録音だけに合わせると、別の録音で悪くなった（同じ音を弾き直しただけでも、減り方は 3〜10dB 違う）。
// 励振のローパス（horizontalLpHz）は変えていない。変えると減り方ではなく、弾いた瞬間の大きさが変わる。
// 1 弦は、減り方は良くなっても弾いた瞬間が悪くなったので元のまま。
// スライドやハーモニクスは音量の表が上の値で測ってあるので、上の表を使い続ける。
//   順番: どの周波数にも足す量, 縦の高域 [dB/周], 縦の中域, その境目 [Hz], 横のローパス [Hz], 横の中域, その境目 [Hz], 横の高域 [dB/周]
constexpr GuitarString::FrettedLoss kPluckFrettedLoss[6] = {
    { 0.066f, 0.144f, 0.235f, 428.0f, 200.0f, 0.222f, 460.0f, 0.005f },   // 6 弦
    { 0.0296f, 0.0577f, 0.277f, 250.0f, 200.0f, 0.0428f, 467.0f, 0.0056f },
    { 0.0494f, 0.052f, 0.3f, 1100.0f, 400.0f, 0.009f, 250.0f, 0.0433f },
    { 0.0053f, 0.0525f, 0.14f, 1120.0f, 0.0f, 0.205f, 338.0f, 0.0056f },
    { 0.0086f, 0.0105f, 0.321f, 481.0f, 0.0f, 0.296f, 1460.0f, 0.0452f },
    { 0.015f, 0.0f, 0.15f, 700.0f, 0.0f, 0.05f, 700.0f, 0.1f },           // 1 弦（上の表と同じ）
};

// plainPluck: 普通に弾いた音か（スライド・ハーモニクス・ブラッシングは false）
GuitarString::FrettedLoss frettedLossFor(int stringIndex, int fret, bool plainPluck = false)
{
    GuitarString::FrettedLoss loss;
    if (fret > 0 && plainPluck)
        return kPluckFrettedLoss[stringIndex];
    if (fret > 0) {
        loss.extraRate = kFrettedLossRate[stringIndex];
        loss.highDbPerPass = kFrettedHighDb[stringIndex];
        loss.verticalMidRate = kFrettedVerticalMidRate[stringIndex];
        loss.verticalMidCornerHz = kFrettedVerticalCornerHz[stringIndex];
        loss.horizontalLpHz = kFrettedHorizontalLpHz[stringIndex];
        loss.horizontalMidRate = kFrettedHorizontalMidRate[stringIndex];
        loss.horizontalMidCornerHz = kFrettedHorizontalCornerHz[stringIndex];
        loss.horizontalHighDbPerPass = kFrettedHorizontalHighDb[stringIndex];
    }
    return loss;
}

// 巻弦の高域の追加の減衰（8kHz での 1/T60 に足す量）。6 弦 → 4 弦。
// 実機の 5 弦（5.5kHz で T60 約 1.1 秒、7.7kHz で約 0.6 秒）に合わせた。4 弦は巻線が細く、ずっと少なかった。
// 6 弦は録音のビビりの音で測れなかったので 5 弦と同じにしてある。
constexpr float kWoundHighLoss[3] = { 1.2f, 1.2f, 0.5f };
constexpr float kImpactGain = 0.5f; // 衝突音の高域を削った（4kHz 以上）後に、実機の「もや」の濃さに合わせた値
constexpr float kImpactDecaySec = 0.001f;
constexpr float kBuzzReleaseSec = 0.5f; // 当たりが弱まっていく時定数
// 変位の換算: 6 弦開放を最強で弾いたとき、ネック位置での振幅が約 0.8mm になるよう合わせた値
// （48kHz 基準。サンプルレートが違うと積分の足し算の回数が変わるので補正する）
constexpr float kMmPerUnitAt48k = 0.0115f;

// フレットに当たって減った音量を埋め合わせるとき、高域をどれだけ重く数えるか（[0〜4] = ストラト、[5〜7] = テレの 1〜3）
constexpr float kHeardHighBoost[8] = { 1.5f, 1.5f, 1.5f, 1.5f, 1.5f, 1.5f, 0.2f, -0.3f };

// テレを弾くたびのばらつき（ストラト = 1。noteOn の説明）
constexpr float kEvenPluckJitter = 0.1f;
// ストラトの普通の強さ [開放弦, 押さえた弦]。どちらも 1 だと、弱〜中の弾き直しで開放弦の音量が最大 0.46dB 揺れた（上限は 0.3dB）
constexpr float kPluckJitter[2] = { 0.62f, 0.9f };
constexpr float kHardPluckJitter = 0.3f;   // ストラトを一番強く弾いたとき（noteOn の説明）。減らしすぎると Take を変えても同じ音になり、ダブリングにならない
// 強く弾いたときに足す音量 [dB]（1.0 で。0.8 では 0）。4〜6kHz の山を削ると（GuitarString の kPresenceHz）、
// 中→強で増える音量が 5.4 → 3.7dB に縮んだ（実機は 5.4dB）。音色はそのままに、音量だけを戻す
constexpr float kHardLevelDb = 1.7f;
constexpr float kEvenPluckNoise = 0.05f;

// テレのピックアップの出力 [dB]。ストラトの同じ位置のピックアップと比べた値。[ブリッジ, ミドル（無い）, ネック]
// 起電力は巻き数に、インダクタンスは巻き数の 2 乗に比例するので、√(L / ストラトの 2.25H) で見積もると +2.3 / +0.3 dB。
// そのままだと、カバーで高域が減るネックがブリッジより 7.6dB も小さく聞こえた（ストラトは 3dB）。
// 実際はピックアップの高さで釣り合いを取るので、ブリッジを 1.3dB 下げ、ネックを 2.2dB 上げて差を約 4dB にした（推定値）
constexpr float kTelePickupDb[3] = { 1.0f, 0.0f, 2.5f };

// 張力変化の強さ: 6 弦開放を最強で弾いた直後に約 +10 セントになるよう合わせた値
constexpr float kTensionScale = 0.095f;
// 弦ごとの「モデルの振れ幅の単位」の違い（6 弦を 1 とした、同じ単位あたりの実際の振れ幅）。
// 励振の大きさは弦ごとの音量に合わせてあり、実際の振れ幅には合わせていない。
// 5F・ベロシティ 0.8 で弦の中ほどの振れ幅を測ると、モデルでは 6 弦 → 1 弦で 0.31 → 0.12mm と細い弦ほど小さかった。
// 実際はピックが押し下げる深さは弦によってあまり変わらないので、細い弦の張力変化が小さすぎていた
// （録音 C の強−中で、弾いた直後 50ms の音程の上がり: 実機 3〜1 弦 +7〜11 セント、モデル +1〜3 セント）。
// 張力変化は傾きの二乗なので本来は 2 乗だが、2 乗では直後の上がりがまだ半分ほどだったので 3 乗にした。
constexpr float kDisplacementScale[6] = { 1.0f, 1.29f, 1.63f, 1.63f, 2.07f, 2.58f };
constexpr float kTensionDisplacementPower = 3.0f;

// ブラッシングのときの、上の kFrettedPluckLevelDb の代わり [dB]。持続音が無いので、同じ補正では 1 弦が 6dB ほど小さすぎた
constexpr float kDeadPluckLevelDb[6] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, -5.0f };
// ブラッシングで指が触れる位置のずれ [セント]。指はフレットの金属の真上ではなく、押さえるときと同じように手前
// （ナット寄り）に触れるので、指示されたフレットの音より低くなる。これとは別に、指が柔らかい分でも数十セント下がる。
// 録音で触れていた位置（3・5 フレット付近とみている）は確実には分からないので、およその値
constexpr float kDeadPitchCents = -100.0f;

// ブラッシングの和音での、弦どうしの音量差 [dB]（6 弦 → 1 弦）。
// 1 音ずつ弾くときは、どの弦も同じ音量にしている（evenLevel）。実機でまとめて弾くと低音弦のほうが大きく、
// 1 本ずつの録音のエネルギーを比べると、そろえた音量との差は +2.4, +3.3, -1.5, -3.6, -0.9, -2.0dB だった。
// 弦ごとの凸凹は弾き方の偶然も混ざっているので、まっすぐな坂で近似する。平均は scheduleStrum で 0 にそろえる
constexpr float kStrumTiltDbPerString = -1.0f;

// ---- ハーモニクス ----
// 触れている時間は「波が何往復するか」で決める。1 往復ごとに節以外の倍音が吸われるので、
// どの弦でも同じ往復数で同じくらい澄んだ音になる（6 弦開放で 8 往復 = 約 0.1 秒）
constexpr float kHarmonicTouchStrength = 0.9f;
constexpr float kHarmonicTouchPeriods = 8.0f;
// ピッキングハーモニクスは親指が一瞬かすめるだけなので、弱く短い。元の音も少し残る
constexpr float kPinchTouchStrength = 0.8f;
constexpr float kPinchTouchPeriods = 5.0f;
// 親指が触れる位置: ブリッジから約 130mm（ミドルとネックの PU の間）。Pick Pos つまみ（標準 0.13）に比例して動く
constexpr float kPinchTouchMm = 130.0f;
// ピックは親指よりこれだけブリッジ側で弾く
constexpr float kPinchPickOffsetMm = 15.0f;
// 節の近くを弾くと狙った倍音が弱くなるので、奏者はふつう強めに弾く。
// ただし 1.6 倍（+4dB）にすると、最大の強さのピークが普通の音より 5dB も大きくなったので、
// 一番大きい普通の音と同じくらいのピークになるところまで下げた
constexpr float kPinchLevel = 0.85f;

// ---- スライド ----
// かかる時間 [秒] = kSlideSecPerRootFret × √(フレット数)、ベロシティ 0.8 のとき。
// 遠くへ動くときほど手は速く動くので、距離には比例しない（2 フレット 約 80ms、12 フレット 約 190ms）。
constexpr float kSlideSecPerRootFret = 0.055f;
// ベロシティを 0.1 上げるごとに、時間を 2^-0.3 倍（約 0.8 倍）にする。強く弾くほど素早いスライドになる
constexpr float kSlideVelocityOctaves = 3.0f;
// フレットを 1 本越えるたびに残る振動の割合（指が滑る間に少し失われる）
constexpr float kSlideKeep = 0.97f;
// 指は押さえるフレットの少し手前（ナット側）にいる。0.3 = フレット 3 割ぶん手前
constexpr float kSlideFingerBehind = 0.3f;
// 弦をこする音。巻弦は巻線の溝を指が 1 本越えるたびに小さく揺れるので、
//   音の高さ = 指の速さ ÷ 巻線の太さ    （1 m/s、0.25mm なら 4kHz）
// プレーン弦は溝がないので、ずっと小さい。大きさは耳で決めた仮の値（実機の録音はまだ無い）
constexpr float kWrapWireMm[6] = { 0.33f, 0.23f, 0.13f, 0.0f, 0.0f, 0.0f }; // 巻線の太さ（概算）
constexpr float kScrapeGainWound = 0.005f;  // 1 m/s のとき
constexpr float kScrapeGainPlain = 0.0015f;
constexpr float kScrapePlainHz = 3000.0f;

// ---- 弦ノイズ ----
// 大きさ（つまみ 1、指の速さ 1 m/s のとき。速さの平方根に比例させる）[V]。
// 速さに比例させると、大きな移動だけが演奏と同じくらいうるさくなり、小さな音は聞こえなかった。
// 耳で決めた仮の値（実機の録音はまだ無い）
constexpr float kSqueakVolts = 0.018f;
constexpr float kSqueakMaxHz = 5000.0f;     // 指先は柔らかいので、溝を速く越えても高い音はあまり出ない
constexpr int kHandSpan = 3;                // 手を動かさずに届く幅（人差し指 〜 小指）[フレット]
constexpr int kSqueakMinShift = 2;          // これより小さい移動は、指を浮かせて済ませるとみなす
constexpr float kSqueakMemorySec = 0.5f;    // 指を離してからこれより長く空いたら、移動の音は出さない（もう動き終わっている）
constexpr float kLiftDistanceM = 0.006f;    // 指を離すとき、弦の上をわずかに滑る距離と時間
constexpr float kLiftSec = 0.035f;

// ---- トレモロアーム ----
// 引き上げられる量（3 弦で何半音か）。ブリッジ後ろのすき間で決まるので、押し下げる側よりずっと狭い
constexpr float kArmUpSemitones = 1.5f;
// 弦がゆるみきる手前で止める（張力の下限、標準の何倍か）。音程では約 18 半音下
constexpr float kArmMinTension = 0.12f;
// ブリッジの動き: 手で持っている間は素早くついていき、離すとバネと弦の張力でふらふら揺れながら戻る（フラッター）。
// 揺れの速さと収まり方は仮の値（実機の録音はまだ無い）
constexpr float kArmHeldHz = 25.0f;
constexpr float kArmFreeHz = 12.0f;
constexpr float kArmFreeDamping = 0.45f; // 1 = 揺れずに戻る、小さいほど長く揺れる

// 和音とみなす時間差。これより短い間隔のノートはハンマリング/プリングにしない
constexpr double kChordWindowSec = 0.040;
// ハンマリング/プリングにする最大の音程差（半音）。指が届く範囲
constexpr int kLegatoMaxInterval = 5;

// 右手の角度: 6 弦は 1 弦より何倍ブリッジから遠くを弾くか。
// 実機の録音（低音弦の倍音の凹み方）から、1 弦 約 85mm / 6 弦 約 130mm と見積もった値。
constexpr double kPickAngleRatio = 1.5;

constexpr double kPi = 3.14159265358979323846;

// ハム（電源ノイズ）の倍音: 実機の録音の無音部分（ミュート後）から測った、1〜8 倍音の振幅比 [dB]。
// 第 5 倍音（50Hz なら 250Hz）が一番大きく、奇数倍音が強い。電源の波形がひずんでいるため。
// 位相は適当な固定値（毎回同じ音色になるように）。
constexpr int kHumHarmonics = 8;
constexpr float kHumHarmonicDb[kHumHarmonics] = { -12.0f, -15.0f, -17.0f, -21.0f, 0.0f, -25.0f, -27.0f, -30.0f };
constexpr float kHumHarmonicPhase[kHumHarmonics] = { 0.0f, 1.3f, 2.9f, 0.7f, 4.1f, 5.2f, 2.2f, 3.6f };
// つまみ 1 のときの起電力の振幅（第 5 倍音）[V]。0.5 で実機の「音の約 -44dB」になるよう合わせた値
constexpr float kHumVolts = 1.0e-3f;
constexpr double kSteelYoungModulus = 2.0e11; // 鋼のヤング率 [Pa]

// ---- ブリッジを通した弦どうしのつながり（共鳴）----
// 弾いた弦がブリッジを揺らし、その揺れがほかの弦を動かす。ほかの弦の倍音と周波数が重なると、その倍音が鳴り出す。
// ブリッジは「質量（とわずかな損失）」として動く。質量は力を受けても位相が 90° 遅れて動くだけでエネルギーを吸わないので、
// 弦の減衰はほとんど変わらない（減衰はブリッジでの損失も含めて実測に合わせてあるので、ここで損失を足すと二重になる）。
//
// 強さの見積もり: 弦のインピーダンス Z = √(張力 × 線密度) は 6 弦で約 0.69 kg/s。
// ブリッジの実効質量 M を 1kg とすると、6 弦の基音（82Hz）で 1 往復ごとにブリッジから戻ってくる割合は 2Z/(ωM) ≈ 0.27%。
// 実機の開放弦の録音と比べると、これでは周波数が重なる倍音（6 弦の 4 倍音と 1 弦の基音、330Hz）が
// 速く消えすぎた（実機 9 秒 / 結合なし 18 秒 / 1kg で 4 秒）。半分（M ≈ 2kg）では行き過ぎない（16 秒）ので、こちらにした。
// （録音では、ほかの弦が弾いた弦の基音より 25〜55dB 小さく鳴っていたが、弾く前から鳴っていた止め残りや、
//   ピックが隣の弦に触れた分がほとんどで、強さを合わせるのには使えなかった）
constexpr double kBridgeCouplingAt82Hz = 0.00135;
// ブリッジの損失の時定数 [秒]。直流分（ゆっくりしたずれ）が残らないように少しだけ
constexpr double kBridgeDampingSec = 0.2;
constexpr float kBridgeWake = 1.0e-5f;

float midiToHz(int note)
{
    return 440.0f * std::pow(2.0f, (static_cast<float>(note) - 69.0f) / 12.0f);
}

DecayParams decayFrom(const GuitarParams& p)
{
    DecayParams d;
    d.sustainT60 = p.sustainT60;
    // Sustain（低音の響き）と Damping（高域の消え方）を独立させる。
    // 4kHz 付近の T60 [秒] = 8 × 10^(-1.5 × damping)  → damping 0.8 で約 0.5 秒、1 で約 0.25 秒。
    // 比率で決めると、Sustain を伸ばしたとき高域まで長く残ってしまう。
    const double highT60 = 8.0 * std::pow(10.0, -1.5 * p.damping);
    d.highFreqRatio = static_cast<float>(highT60 / std::max(0.1f, p.sustainT60));
    return d;
}

} // namespace

void Guitar::prepare(double sampleRate)
{
    sampleRate_ = sampleRate;
    contactLeak_ = static_cast<float>(std::exp(-2.0 * kPi * 5.0 / sampleRate)); // 5Hz 以下を逃がす積分
    impactDecay_ = static_cast<float>(std::exp(-1.0 / (kImpactDecaySec * sampleRate)));
    contactSmooth_ = static_cast<float>(1.0 - std::exp(-2.0 * kPi * 1000.0 / sampleRate));
    contactEnvRelease_ = static_cast<float>(std::exp(-1.0 / (0.030 * sampleRate)));
    buzzRelease_ = static_cast<float>(std::exp(-1.0 / (kBuzzReleaseSec * sampleRate)));
    impactHpCoef_ = static_cast<float>(1.0 - std::exp(-2.0 * kPi * 500.0 / sampleRate));
    impactLpCoef_ = static_cast<float>(1.0 - std::exp(-2.0 * kPi * 4000.0 / sampleRate));
    for (int n = 0; n < kHumHarmonics; ++n) {
        humHarmonicGain_[n] = std::pow(10.0f, kHumHarmonicDb[n] / 20.0f);
        humHarmonicCos_[n] = std::cos(kHumHarmonicPhase[n]);
        humHarmonicSin_[n] = std::sin(kHumHarmonicPhase[n]);
    }
    for (auto& row : sensors_)
        for (auto& s : row)
            s.prepare(sampleRate);
    circuit_.prepare(sampleRate);
    magnetic_.mmPerUnit = static_cast<float>(kMmPerUnitAt48k * 48000.0 / sampleRate);

    for (int s = 0; s < kNumStrings; ++s) {
        const auto si = static_cast<std::size_t>(s);
        const auto& spec = specs_[si];
        const double d = spec.coreDiameterMm * 1e-3;

        // 硬い棒（弦）の非調和性係数:  B = π³ E d⁴ / (64 T L²)
        // 太い・張力が弱い・短い弦ほど B が大きい（倍音が高くずれる）。
        openInharmonicity_[si] = kPi * kPi * kPi * kSteelYoungModulus * d * d * d * d
                               / (64.0 * spec.tensionN * kScaleLengthM * kScaleLengthM);

        // 張力変化:  Δf/f ≈ (E·A / 2T) × (弦の傾きの二乗平均) / 2
        // 傾き = 速度 / 波の速さ c で、c = 2·L·f（開放弦）は押さえるフレットによらない。
        // よって弦ごとの係数は  E·A / (T·c²)。6 弦で 1 になるよう正規化する。
        const double area = kPi * d * d / 4.0;
        const double c = 2.0 * kScaleLengthM * midiToHz(spec.openNote);
        // アームで弦の長さが変わったときの張力の変わりやすさ:  ΔT/T = (E·A/T) × 伸び
        armStiffness_[si] = static_cast<float>(d * d / spec.tensionN);
        tensionFactor_[si] = kSteelYoungModulus * area / (spec.tensionN * c * c)
                           * std::pow(static_cast<double>(kDisplacementScale[si]), static_cast<double>(kTensionDisplacementPower));
    }
    const float third = armStiffness_[3];
    for (auto& a : armStiffness_)
        a /= third;
    const double lowE = tensionFactor_[0];
    for (auto& f : tensionFactor_)
        f /= lowE;

    // 弦のインピーダンス Z = 張力 / 波の速さ（重く張った弦ほどブリッジを強く押し、ブリッジに動かされにくい）
    for (int s = 0; s < kNumStrings; ++s) {
        const auto& spec = specs_[static_cast<std::size_t>(s)];
        const auto& low = specs_[0];
        bridgeImpedance_[static_cast<std::size_t>(s)] = static_cast<float>(
            (spec.tensionN / midiToHz(spec.openNote)) / (low.tensionN / midiToHz(low.openNote)));
    }
    levelSmooth_ = static_cast<float>(1.0 - std::exp(-1.0 / (0.001 * sampleRate)));
    bridgeForce_.fill(0.0f);
    bridgeImpedanceSum_ = 0.0f;
    for (const float z : bridgeImpedance_)
        bridgeImpedanceSum_ += z;
    bridgeVelocity_ = 0.0f;

    for (std::size_t i = 0; i < strings_.size(); ++i) {
        strings_[i].prepare(sampleRate, 25.0f); // アームで 6 弦開放をいっぱいまで下げても（約 29Hz）収まるように
        strings_[i].setSupportProfile(static_cast<int>(i)); // 弦ごとの支え方（実測）
    }
    for (auto& st : state_)
        st = StringState {};
    channelBend_.fill(0.0f);
    squeak_ = Squeak {};
    handLow_ = handChordStart_ = 5;
    woundString_ = -1;
    armWheel_ = armPosition_ = armVelocity_ = 0.0f;
    // 時計 clock_ は 0 に戻さない。Cubase は書き出しや設定の変更などで、同じ音源を何度も prepare し直すことがある。
    // 以前は時計だけを 0 に戻し、strumFree_（ピックが空く時刻）を戻し忘れていたので、
    // 「ピックが空くのは、これまで使った時間ぶん先」となり、長く使った後ほどブラッシングが長く鳴らなくなった。
    // 時計が戻らなければ、覚えてある時刻はどれも必ず「過去」のままで、同じ種類の間違いが起きない。
    strumFree_ = 0;
    numWaiting_ = 0;
    numEvents_ = 0;
    lastNoteOnClock_ = 0;
    controlCounter_ = 0;
    setParams(params_);
}

void Guitar::setParams(const GuitarParams& params)
{
    flushNotes();
    const bool tele = params.controls.model == GuitarModel::tele;
    const bool modelChanged = params.controls.model != params_.controls.model;
    const bool wheelIsArm = params.wheelIsArm && !tele; // テレのブリッジは固定なので、アームは無い
    if (wheelIsArm != params_.wheelIsArm) { // 使い道を切り替えたら、前の使い道に残った分は戻す
        channelBend_.fill(0.0f);
        armWheel_ = 0.0f;
    }
    params_ = params;
    params_.wheelIsArm = wheelIsArm;
    if (tele)
        params_.arm = 0.0f;
    if (modelChanged) // 鳴っている弦も、新しいギターのピックアップの位置で聞く
        for (int s = 0; s < kNumStrings; ++s)
            setPickupGeometry(s, state_[static_cast<std::size_t>(s)].fret);
    magnetic_.heightMm = params_.pickupHeightMm;
    circuit_.setControls(params_.controls);
    // フレットとの隙間（Fret Buzz 0 は当たらない、0→1 で 0.65mm → 0.065mm）。
    // 弦高は高音弦ほど少し低くしてあるのが普通なので、1 弦側を 15% 狭くする。
    // 参考: ベロシティ 0.8 の 6 弦開放で、当たる点の振れ幅は 弾いた直後 0.67mm、0.5 秒 0.45mm、
    // 1〜3 秒 0.3〜0.37mm（うなりで上下）、4 秒以降 0.15〜0.22mm。
    // 実機の「もや」は 0.5〜2.5 秒で強く 4.5 秒で弱まっていたので、隙間 0.3mm 前後が実機に近い（Fret Buzz 0.65）。
    for (std::size_t s = 0; s < strings_.size(); ++s) {
        const float action = 1.0f - 0.03f * static_cast<float>(s);
        contactClearanceMm_[s] = params_.fretBuzz <= 0.0f
            ? 1.0e6f // 当たらない
            : 0.65f * (1.0f - 0.9f * std::clamp(params_.fretBuzz, 0.0f, 1.0f)) * action;
    }
    for (std::size_t s = 0; s < strings_.size(); ++s)
        for (std::size_t k = 0; k < kNumPickups; ++k) // dB → 倍率: 10^(dB/20)
            sensorGain_[s][k] = std::pow(10.0f, (params_.stringLevelDb[s] + params_.pickupLevelDb[k] + (tele ? kTelePickupDb[k] : 0.0f)) / 20.0f);
    // 1 サンプルあたりの式  v_b += (1/m)·力  の 1/m。2·(1/m)/ω = 82Hz での割合 になるように決める（ω はサンプルあたり）
    bridgeInvMass_ = static_cast<float>(kBridgeCouplingAt82Hz * kPi * midiToHz(specs_[0].openNote) / sampleRate_)
                   * std::clamp(params_.sympathetic, 0.0f, 2.0f);
    bridgeDamping_ = static_cast<float>(1.0 - std::exp(-1.0 / (kBridgeDampingSec * sampleRate_)));
    auto decay = decayFrom(params_);
    for (std::size_t s = 0; s < strings_.size(); ++s) {
        // 6〜4 弦は巻弦（.046 / .036 / .026）、3〜1 弦はプレーン弦
        decay.woundHighLoss = s < 3 ? kWoundHighLoss[s] : 0.0f;
        strings_[s].setDecay(decay);
        strings_[s].setPalmMute(palmMute());
        strings_[s].setTensionModulation(
            static_cast<float>(kTensionScale * params_.pitchGlide * tensionFactor_[s]));
    }
}

void Guitar::muteString(int stringIndex, int fret)
{
    const auto si = static_cast<std::size_t>(stringIndex);
    ReleaseTouch touch;
    const double jitterUnit = static_cast<double>(nextSeed(stringIndex) % 1000) / 500.0 - 1.0; // -1..1

    if (params_.muteHand == 1) {
        // 右手の手のひらの側面がブリッジ近く（約 25mm ± 8mm）に触れる。左手は押さえたままなので長さは変わらない。
        // 触れた点が節になる高い倍音（ブリッジから 25mm なら弦長の約 1/26 → 26 倍音あたり）が残る。
        const double vibratingMm = kScaleLengthM * 1000.0 * std::pow(2.0, -fret / 12.0);
        touch.touchFromBridge = static_cast<float>((25.0 + 8.0 * jitterUnit) / vibratingMm);
        touch.damping = 0.9f; // 手のひらは指先より広く、強く吸収する
        strings_[si].release(1.0f, touch);
        return;
    }

    // 指が触れる位置: 押さえていたフレットのすぐ手前（ナット側に約 8mm）。
    // 開放弦を止めるときは、左手のいるフレットあたりの指が触れる。
    // フレット k はブリッジから L·2^(-k/12) の位置にある。
    const int touchFret = fret > 0 ? fret : handFret_;
    const double jitter = 0.003 * jitterUnit; // ±2mm
    touch.touchFromBridge = static_cast<float>(std::pow(2.0, -touchFret / 12.0) + 8.0 / (kScaleLengthM * 1000.0) + jitter);
    touch.damping = params_.muteTouch; // 標準 0.6。弱いほど節以外の倍音もゆっくり消える
    if (fret > 0) {
        // 指がフレットから離れると、弦はナットまでの開放弦の長さに戻る
        touch.openFrequency = midiToHz(specs_[si].openNote);
        touch.openInharmonicity = inharmonicityFor(stringIndex, 0);
        setFretGeometry(stringIndex, 0);
    }
    strings_[si].release(1.0f, touch);
}

// 弾く位置の弦ごとの補正（上の式に掛ける）。6 弦 → 1 弦。
// 録音の 5 弦だけ、押弦でも開放でも 500Hz〜2kHz の倍音が弱く、押弦の弾いた直後のピークも 2〜5dB 小さかった。
// 倍音の減り方（dB/秒）は実機と同じで、弾いた瞬間から足りなかった。巻弦の損失・離す山・押す時間を変えても
// ほとんど直らず、弾く位置をブリッジに近づけると倍音もピークもそろった
// （押弦 5F で 118mm → 59mm）。ほかの弦は近づけるとかえってずれた。
// 5 弦だけ手首の角度が変わる弾き方の癖と考えられる（測り直すときは録音した人の弾き方しだいで変わる）。
// 4 弦の押弦も、弾く位置の櫛形の谷（5F で 5 倍音、7F で 4 倍音）がモデルだけ深く、4〜7 倍音が
// 弾いた直後から 6〜8dB 足りなかった。0.7 倍にすると谷が 6〜7 倍音より上に動き、差は半分ほどになった。
// 0.5〜0.6 倍でも倍音はほぼ同じだけ合うが、ネック PU の弾いた瞬間の 2〜4kHz が実機より 5dB ほど明るくなった。
constexpr double kFrettedPickScale[6] = { 1.0, 0.5, 0.7, 1.0, 1.0, 1.0 };
constexpr double kOpenPickScale[6]    = { 1.0, 0.7, 1.0, 1.0, 1.0, 1.0 }; // 開放は 0.5 だと少し明るすぎた

// 音量をそろえる倍率。表（LevelTable.h）をベロシティの方向に直線でつないで読む。
// 弾く強さを変えると振動の大きさで音色（張力、フレットへの当たり、磁気のひずみ）まで変わるので、
// 弦の振動には手を付けず、ピックアップから出た後の大きさだけを変える。
int Guitar::levelTableSelector() const
{
    const auto& c = params_.controls;
    return (c.model == GuitarModel::tele ? 5 : 0) + std::clamp(c.selector, 1, c.numSelectorPositions()) - 1;
}

float Guitar::evenLevel(int kind, int stringIndex, int column, float velocity) const
{
    if (!params_.evenLevels)
        return 1.0f;
    const auto& table = kLevelTable[kind][levelTableSelector()];
    const auto at = [&](std::size_t v) { return 0.1f * static_cast<float>(table[v][stringIndex][std::clamp(column, 0, kNumFrets)]); };
    std::size_t hi = 1;
    while (hi + 1 < kLevelVelocities.size() && kLevelVelocities[hi] < velocity)
        ++hi;
    const float x = std::clamp((velocity - kLevelVelocities[hi - 1]) / (kLevelVelocities[hi] - kLevelVelocities[hi - 1]), 0.0f, 1.0f);
    return std::pow(10.0f, (at(hi - 1) + x * (at(hi) - at(hi - 1))) / 20.0f);
}

float Guitar::pickPositionFor(int stringIndex, int fret) const
{
    // Pick Position つまみ = 1 弦を弾く位置（ブリッジからの距離 / スケール長）。
    // ピックは「ブリッジから何 mm」の場所に当たるので、フレットを押さえて弦が短くなると、
    // 振動する長さに対する割合は 2^(fret/12) 倍に大きくなる（12 フレットで 2 倍）。
    // 右手は斜めに構えるので、低音弦ほどブリッジから遠くを弾く。
    const double angle = 1.0 + (kPickAngleRatio - 1.0) * (kNumStrings - 1 - stringIndex) / (kNumStrings - 1.0);
    const auto si = static_cast<std::size_t>(stringIndex);
    const double scale = fret > 0 ? kFrettedPickScale[si] : kOpenPickScale[si];
    const double fraction = params_.pluckPosition * angle * scale * std::pow(2.0, fret / 12.0);
    return static_cast<float>(std::min(fraction, 0.5));
}

// 弦の硬さ（非調和性 B）の、計算値に対する実測の補正。6 弦 → 1 弦。
// 計算値は弦の太さとヤング率から求めている（巻弦は芯線だけが曲がりにくさに効くとして）。
// 実機の押弦（5・7・12F、ネック・ブリッジ）の 6kHz までの倍音の周波数から B を求めると、
// 巻弦は計算値の 0.7〜0.8 倍、3・2 弦は計算値どおり、1 弦は 1.3 倍ほどだった。
// （分散フィルタを 6kHz まで合わせるようにしてから測った。それまでは 2.5kHz までしか合わせておらず、高い倍音は測れなかった）
constexpr double kInharmonicityScale[6] = { 0.8, 0.7, 0.75, 1.0, 1.0, 1.3 };

float Guitar::inharmonicityFor(int stringIndex, int fret) const
{
    // フレットを押さえると振動する長さが L·2^(-fret/12) になり、
    // B は 1/L² に比例するので 2^(fret/6) 倍になる（12 フレットで 4 倍）。
    const double b = openInharmonicity_[static_cast<std::size_t>(stringIndex)]
                   * kInharmonicityScale[static_cast<std::size_t>(stringIndex)]
                   * std::pow(2.0, fret / 6.0) * params_.stiffness;
    return static_cast<float>(b);
}

void Guitar::setPickupGeometry(int stringIndex, int fret)
{
    // ---- ピックアップが弦のどこを見ているか ----
    // 位置 x の速度 = (ブリッジへ向かう波) + (ブリッジで反転して戻ってきた波)。
    // 戻ってくる波は 2x/c 秒遅れるので、出力 y と、その (x/L)·周期 サンプル前を引けばよい:
    //     v(x) = y[n] - y[n - (x/L)·P]        （L はフレットで短くなった振動長）
    //     （実際には全ピックアップの時刻をそろえるため、両方を同じだけ遅らせて読む。render 参照）
    // これは櫛形フィルタで、x/L の整数倍に当たる倍音が打ち消される。
    // 周期 P はベンドで変わるので、比 x/L だけを覚えておき、毎サンプル掛け算する。
    const auto si = static_cast<std::size_t>(stringIndex);
    const double vibratingLength = kScaleLengthM * 1000.0 * std::pow(2.0, -fret / 12.0); // mm
    state_[si].maxPickupRatio = 0.0f;
    const auto& distance = params_.controls.model == GuitarModel::tele ? kTelePickupMm[si] : kStratPickupMm[si];
    for (std::size_t k = 0; k < kNumPickups; ++k) {
        state_[si].pickupRatio[k] = static_cast<float>(distance[k] / vibratingLength);
        state_[si].maxPickupRatio = std::max(state_[si].maxPickupRatio, state_[si].pickupRatio[k]);
    }

    // 音量の埋め合わせは、いま鳴らしているピックアップで聞こえる音量で比べる
    static constexpr std::size_t kListen[8][2] = { { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 2 }, { 2, 2 }, // ストラト
                                                   { 0, 0 }, { 0, 2 }, { 2, 2 } };                   // テレ
    const auto& listen = kListen[levelTableSelector()];
    strings_[si].setListenRatio(state_[si].pickupRatio[listen[0]], state_[si].pickupRatio[listen[1]]);
    strings_[si].setHeardHighBoost(kHeardHighBoost[levelTableSelector()]);
}

void Guitar::setFretGeometry(int stringIndex, int fret)
{
    const auto si = static_cast<std::size_t>(stringIndex);
    setPickupGeometry(stringIndex, fret);

    // ---- フレットへの当たり ----
    // Fret Buzz つまみ（0 = 当たらない、標準 0.65）で隙間を狭める（弦高を下げたのと同じ）
    float beta[GuitarString::kMaxFretContacts] {};
    float gap[GuitarString::kMaxFretContacts] {};
    int n = 0;
    if (kFretContactEnabled && params_.fretBuzz > 0.0f) {
        const float scale = (1.0f - 0.9f * std::clamp(params_.fretBuzz, 0.0f, 1.0f)) / (1.0f - 0.9f * 0.65f)
                          * (fret > 0 ? kFrettedContactGapScale[si] : kFretContactGapScale);
        const float nutGap = fret > 0 ? 0.0f : kNutGapMm;
        for (int k = fret + 1; k <= fret + kContactFrets && n < GuitarString::kMaxFretContacts; ++k) {
            const float b = static_cast<float>(std::pow(2.0, -(k - fret) / 12.0));
            // フレットの高さは少しずつ違う（±10%）。弦とフレットごとに決まった値にする
            const std::uint32_t h = 0x9E3779B9u * static_cast<std::uint32_t>(k * 7 + stringIndex + 1);
            const float jitter = 1.0f + 0.1f * (static_cast<float>((h >> 8) & 0xFFFF) / 32767.5f - 1.0f);
            const float mm = (nutGap * b + kSaddleGapMm[si] * (1.0f - b)) * scale * jitter;
            beta[n] = b;
            gap[n] = std::max(mm, 0.01f) / magnetic_.mmPerUnit;
            ++n;
        }
    }
    strings_[si].setFretContacts(beta, gap, n);
}

std::uint32_t Guitar::nextSeed(int stringIndex)
{
    // ノイズの種を毎回変える → 同じ音でも弾くたびに微妙に違う（人間らしさ）
    // 掛け算の結果に、テイクごとの数を混ぜる（^ = 排他的論理和）。テイク 1 では 0 なので変わらない
    const auto take = static_cast<std::uint32_t>(std::max(params_.take, 1) - 1) * 0x6C8E9CF5u;
    return (0x9E3779B9u * ++pluckCounter_ + static_cast<std::uint32_t>(stringIndex)) ^ take;
}

int Guitar::chooseString(int midiNote, int nearFret) const
{
    // 鍵盤を押していない弦のうち、nearFret に一番近いフレットで弾ける弦（標準の 0 なら一番低いフレット）。
    // 全部ふさがっていたら、一番低いフレットの弦を奪う（その弦の前の音は止まる）。
    int best = -1;
    int bestScore = 1 << 30;
    for (int s = 0; s < kNumStrings; ++s) {
        const int fret = midiNote - specs_[static_cast<std::size_t>(s)].openNote;
        if (fret < 0 || fret > kNumFrets)
            continue; // この弦では出せない音
        const bool busy = state_[static_cast<std::size_t>(s)].numHeld > 0;
        const int score = std::abs(fret - nearFret) + (busy ? 1000 : 0) + (inSelection(s) ? 0 : 500);
        if (score < bestScore) {
            bestScore = score;
            best = s;
        }
    }
    return best;
}

std::array<int, Guitar::kMaxChordNotes> Guitar::chooseChordStrings(const std::array<int, kMaxChordNotes>& notes, int count) const
{
    // 和音の音を、まとめて弦に割り当てる。1 音ずつ「一番低いフレットの弦」を選ぶと、全弦 5F のような和音では
    // 6 弦の音が 5 弦の開放へ、5 弦の音が 4 弦の開放へ…とずれていき、最後の音の弦が無くなっていた。
    // そこで、割り当て方を全部試して、下の「悪さ」の合計が一番小さいものを選ぶ。
    constexpr int kSkipped = 1000000; // 鳴らせない音がある
    constexpr int kBusy = 10000;      // 鍵盤を押したままの音の弦を奪う
    constexpr int kOutside = 5000;    // 指定された組に入っていない弦を使う
    constexpr int kCrossed = 500;     // 高い音のほうが太い弦になる
    constexpr int kStretch = 100;     // 指の届く幅（4 フレット）を超えた 1 フレットごと
    constexpr int kFingerReach = 3;      // 4 フレット = 一番低い指と高い指の差が 3

    // 低い音から順に決めていく
    std::array<int, kMaxChordNotes> order {};
    for (int i = 0; i < count; ++i)
        order[static_cast<std::size_t>(i)] = i;
    std::sort(order.begin(), order.begin() + count, [&](int a, int b) {
        return notes[static_cast<std::size_t>(a)] < notes[static_cast<std::size_t>(b)];
    });

    std::array<int, kMaxChordNotes> current {}, best {};
    current.fill(-1);
    best.fill(-1);

    // 音と同じ数の弦を指定されているとき: 低い音から順に、太い弦から 1 本ずつ。何も推測しない
    if (count == numSelected()) {
        bool possible = true;
        int s = 0;
        for (int i = 0; i < count; ++i, ++s) {
            while ((selectedStrings_ >> s & 1u) == 0)
                ++s;
            const auto index = static_cast<std::size_t>(order[static_cast<std::size_t>(i)]);
            const int fret = notes[index] - specs_[static_cast<std::size_t>(s)].openNote;
            possible = possible && fret >= 0;
            // 22F より上は、別の弦に回さず鳴らさない（弦を 1 本だけ指定したときと同じ）。ハーモニクスは押さえないので出せる
            current[index] = fret <= kNumFrets || articulation_ == Articulation::harmonic ? s : -1;
        }
        if (possible)
            return current;
        current.fill(-1); // 開放弦より低い音があって弾けない。下の方法で、指定された弦をなるべく使う
    }
    int bestCost = std::numeric_limits<int>::max();
    // 再帰: i 番目の音の弦を決めて、残りを自分自身に任せる。used は使った弦（1 ビット = 1 本）
    const auto search = [&](const auto& self, int i, unsigned used, int highest, int low, int high, int cost) -> void {
        const int stretch = high > 0 ? std::max(0, high - low - kFingerReach) * kStretch : 0;
        if (cost + stretch >= bestCost)
            return; // もう負けているので、この先は調べない（悪さは増えるだけ）
        if (i >= std::min(count, kMaxChordNotes)) {
            bestCost = cost + stretch;
            best = current;
            return;
        }
        const auto index = static_cast<std::size_t>(order[static_cast<std::size_t>(i)]);
        for (int s = 0; s < kNumStrings; ++s) {
            const int fret = notes[index] - specs_[static_cast<std::size_t>(s)].openNote;
            if (fret < 0 || fret > kNumFrets || (used >> s & 1u) != 0)
                continue;
            const int add = fret + (state_[static_cast<std::size_t>(s)].numHeld > 0 ? kBusy : 0) + (s < highest ? kCrossed : 0) + (inSelection(s) ? 0 : kOutside);
            current[index] = s;
            self(self, i + 1, used | 1u << s, std::max(highest, s), fret > 0 ? std::min(low, fret) : low, std::max(high, fret), cost + add);
        }
        current[index] = -1;
        self(self, i + 1, used, highest, low, high, cost + kSkipped);
    };
    search(search, 0, 0u, -1, kNumFrets, 0, 0);
    return best;
}

int Guitar::findLegatoString(int midiNote) const
{
    // 押さえている弦のうち、その弦で出せて、指が届く音程差のもの。
    // 複数あれば一番最近弾いた弦（いま動かしている指に近い）を選ぶ。
    int best = -1;
    std::uint64_t latest = 0;
    for (int s = 0; s < kNumStrings; ++s) {
        const auto& st = state_[static_cast<std::size_t>(s)];
        if (st.numHeld == 0 || st.harmonic || !inSelection(s))
            continue;
        const int fret = midiNote - specs_[static_cast<std::size_t>(s)].openNote;
        const int current = st.held[static_cast<std::size_t>(st.numHeld - 1)];
        if (fret < 0 || fret > kNumFrets || std::abs(midiNote - current) > kLegatoMaxInterval || midiNote == current)
            continue;
        if (best < 0 || st.lastNoteOn >= latest) {
            best = s;
            latest = st.lastNoteOn;
        }
    }
    return best;
}

Guitar::HarmonicChoice Guitar::chooseHarmonic(int midiNote, int onlyString) const
{
    // 開放弦の n 倍音は、開放弦より 12·log2(n) 半音高い: 2 倍音 = +12.0（12F に触れる）、
    // 3 倍音 = +19.02（7F）、4 倍音 = +24.0（5F）、5 倍音 = +27.86（4F の少し手前）、6 倍音 = +31.02（3F の少し先）
    // 5 倍音は鍵盤の音より 14 セント低いが、実際のギターでもそう鳴る。
    HarmonicChoice best;
    int bestScore = 1 << 30;
    for (int s = 0; s < kNumStrings; ++s) {
        if (onlyString >= 0 && s != onlyString)
            continue;
        const auto si = static_cast<std::size_t>(s);
        const int busy = state_[si].numHeld > 0 ? 1000 : 0;
        const int above = midiNote - specs_[si].openNote;
        for (int n = 2; n <= 6; ++n) {
            if (static_cast<int>(std::lround(12.0 * std::log2(n))) == above && busy + n < bestScore) {
                bestScore = busy + n; // 低い倍音ほど鳴らしやすい
                best = { s, 0, n };
            }
        }
        // 節が無い音は人工ハーモニクス: 1 オクターブ下を押さえ、その 12 フレット先に右手の指で触れて弾く
        const int fret = above - 12;
        if (fret >= 1 && fret <= kNumFrets && busy + 100 + fret < bestScore) {
            bestScore = busy + 100 + fret;
            best = { s, fret, 2 };
        }
    }
    return best;
}

int Guitar::findSlideString(int midiNote) const
{
    // 押さえている弦のうち、いちばん近くから滑らせられるもの。
    // ついさっき（同じ和音の中で）動かし始めた弦は除く → 2 本以上をまとめてスライドできる
    int best = -1;
    int bestDistance = 1 << 30;
    for (int s = 0; s < kNumStrings; ++s) {
        const auto& st = state_[static_cast<std::size_t>(s)];
        if (st.numHeld == 0 || st.harmonic || !inSelection(s) || static_cast<double>(clock_ - st.lastNoteOn) < kChordWindowSec * sampleRate_)
            continue;
        const int fret = midiNote - specs_[static_cast<std::size_t>(s)].openNote;
        const int distance = std::abs(midiNote - st.held[static_cast<std::size_t>(st.numHeld - 1)]);
        // 開放弦は指で押さえていないので、滑らせられない
        if (fret < 1 || fret > kNumFrets || st.fret < 1 || distance == 0 || distance >= bestDistance)
            continue;
        if (!strings_[static_cast<std::size_t>(s)].isActive() || strings_[static_cast<std::size_t>(s)].isDead())
            continue;
        best = s;
        bestDistance = distance;
    }
    return best;
}

void Guitar::startSlide(int stringIndex, int midiNote, float velocity)
{
    auto& st = state_[static_cast<std::size_t>(stringIndex)];
    const int target = midiNote - specs_[static_cast<std::size_t>(stringIndex)].openNote;
    // 滑っている途中で行き先が変わったら、いまの指の位置から続ける
    float from = static_cast<float>(st.fret) - kSlideFingerBehind;
    if (st.slideDuration > 0.0f) {
        const float x = st.slideTime / st.slideDuration;
        from = st.slideFrom + (st.slideTo - st.slideFrom) * x * x * (3.0f - 2.0f * x);
    }
    st.slideFrom = from;
    st.slideTo = static_cast<float>(target) - kSlideFingerBehind;
    st.slideTime = 0.0f;
    st.slideDuration = std::max(0.015f, kSlideSecPerRootFret * std::sqrt(std::abs(st.slideTo - from))
                                            * std::exp2(kSlideVelocityOctaves * (0.8f - velocity)));
    handFret_ = target;
    moveHand(target, false, false); // こする音はスライドの側で出す
}

void Guitar::stopSlide(int stringIndex)
{
    const auto si = static_cast<std::size_t>(stringIndex);
    if (state_[si].slideDuration <= 0.0f)
        return;
    state_[si].slideDuration = 0.0f;
    strings_[si].setScrape(0.0f, 0.0f);
}

void Guitar::updateSlide(int stringIndex, float dt)
{
    const auto si = static_cast<std::size_t>(stringIndex);
    auto& st = state_[si];
    if (st.slideDuration <= 0.0f)
        return;
    st.slideTime = std::min(st.slideTime + dt, st.slideDuration);
    // 指の位置: ゆっくり動き出し、途中が一番速く、ゆっくり止まる（smoothstep 3x² - 2x³）
    const float x = st.slideTime / st.slideDuration;
    const float position = st.slideFrom + (st.slideTo - st.slideFrom) * x * x * (3.0f - 2.0f * x);
    // フレットがあるので音程は滑らかには動かず、半音ずつの階段になる。
    // 指は「すぐ先のフレット」に弦を押し付けているので、鳴るのは位置を切り上げたフレット。
    const int fret = std::clamp(static_cast<int>(std::ceil(position)), 1, kNumFrets);
    if (fret != st.fret) {
        st.fret = fret;
        strings_[si].setFrettedLoss(frettedLossFor(stringIndex, fret));
        strings_[si].slideTo(midiToHz(specs_[si].openNote + fret), inharmonicityFor(stringIndex, fret), kSlideKeep);
        setFretGeometry(stringIndex, fret);
    }
    if (st.slideTime >= st.slideDuration) {
        stopSlide(stringIndex);
        return;
    }
    // 指の速さ [m/s] = フレット/秒 × そのあたりのフレット 1 つぶんの長さ
    const float fretsPerSec = std::abs(st.slideTo - st.slideFrom) * 6.0f * x * (1.0f - x) / st.slideDuration;
    const float metersPerFret = static_cast<float>(kScaleLengthM * (1.0 - std::pow(2.0, -1.0 / 12.0))) * std::exp2(-position / 12.0f);
    const float speed = fretsPerSec * metersPerFret;
    if (kWrapWireMm[si] > 0.0f)
        strings_[si].setScrape(kScrapeGainWound * speed, speed * 1000.0f / kWrapWireMm[si]);
    else
        strings_[si].setScrape(kScrapeGainPlain * speed, kScrapePlainHz);
}

void Guitar::playLegato(int stringIndex, int midiNote, float strength)
{
    const auto si = static_cast<std::size_t>(stringIndex);
    const int fret = midiNote - specs_[si].openNote;
    if (fret > 0) {
        handFret_ = fret;
        moveHand(fret, false, false); // 指を足す・離すだけなので、こすれない
    }
    stopSlide(stringIndex);
    state_[si].fret = fret;
    strings_[si].setFrettedLoss(frettedLossFor(static_cast<int>(si), fret, articulation_ == Articulation::normal));
    strings_[si].legato(midiToHz(midiNote), inharmonicityFor(stringIndex, fret), strength, nextSeed(stringIndex));
    setFretGeometry(stringIndex, fret);
}

void Guitar::noteOn(int midiNote, float velocity, int channel)
{
    // キースイッチ: 音は出さず、これから弾く音の奏法だけを変える（鳴っている音はそのまま）
    if (midiNote >= kKeyswitchFirst && midiNote <= kKeyswitchLast) {
        flushNotes(); // 先に届いた音は、切り替える前の奏法で弾く
        const int index = midiNote - kKeyswitchFirst;
        if (index < kNumArticulations)
            articulation_ = static_cast<Articulation>(index);
        else if (midiNote == kKeyswitchStringAuto)
            selectedStrings_ = 0;
        else {
            // ほぼ同時に押された弦は、まとめて 1 つの組にする。間が空いていれば新しく指定し直す
            const unsigned bit = 1u << (midiNote - kKeyswitchString6);
            const std::uint64_t now = clock_ + 1;
            if (selectedStrings_ != 0 && static_cast<double>(now - selectedAt_) < kChordWindowSec * sampleRate_)
                selectedStrings_ |= bit;
            else {
                selectedStrings_ = bit;
                selectedAt_ = now;
            }
        }
        return;
    }
    addEvent({ true, midiNote, velocity, channel });
}

void Guitar::noteOff(int midiNote, int channel)
{
    addEvent({ false, midiNote, 0.0f, channel });
}

void Guitar::addEvent(const NoteEvent& event)
{
    // たまっている中で押した鍵盤を、もう離した（とても短い音）→ 押した分を先に鳴らす
    const bool releasesNew = !event.on && std::any_of(events_.begin(), events_.begin() + numEvents_, [&](const NoteEvent& e) {
        return e.on && e.midiNote == event.midiNote;
    });
    if (releasesNew || numEvents_ == kMaxNoteEvents)
        flushNotes();
    events_[static_cast<std::size_t>(numEvents_++)] = event;
}

void Guitar::flushNotes()
{
    if (numEvents_ == 0)
        return;
    const int numEvents = numEvents_;
    numEvents_ = 0;
    std::array<int, kMaxChordNotes> notes {};
    int numNotes = 0;
    for (int i = 0; i < numEvents; ++i)
        if (const auto& e = events_[static_cast<std::size_t>(i)]; e.on) {
            if (numNotes < kMaxChordNotes)
                notes[static_cast<std::size_t>(numNotes)] = e.midiNote;
            ++numNotes;
        }
    // 次のときは、届いた順に 1 音ずつ決める:
    // 単音、弦を 1 本だけ指定しているとき、弦の決め方が特別な奏法（スライド・ナチュラルハーモニクス）の自動のとき
    const bool group = numSelected() >= 2; // 弦の組を指定している
    const bool chord = numNotes >= 2 && numNotes <= kMaxChordNotes
                    && (group || (params_.stringMode == 0 && selectedStrings_ == 0
                                  && articulation_ != Articulation::slide && articulation_ != Articulation::harmonic));
    if (!chord) {
        for (int i = 0; i < numEvents; ++i) {
            const auto& e = events_[static_cast<std::size_t>(i)];
            if (e.on)
                playNote(e.midiNote, e.velocity, e.channel);
            else
                stopNote(e.midiNote);
        }
        return;
    }
    // 和音: 同じ時刻に離した鍵盤を先に処理する（前の和音の弦が空いてから、次の和音の弦を選ぶ）
    // ただしスライドは、前の音が鳴っている間に滑らせ始めるので、離すのは後
    const bool stopFirst = articulation_ != Articulation::slide;
    const auto stopAll = [&] {
        for (int i = 0; i < numEvents; ++i)
            if (const auto& e = events_[static_cast<std::size_t>(i)]; !e.on)
                stopNote(e.midiNote);
    };
    if (stopFirst)
        stopAll();
    const auto strings = chooseChordStrings(notes, numNotes);
    int n = 0;
    for (int i = 0; i < numEvents; ++i)
        if (const auto& e = events_[static_cast<std::size_t>(i)]; e.on)
            if (const int s = strings[static_cast<std::size_t>(n++)]; s >= 0)
                playNote(e.midiNote, e.velocity, e.channel, s);
    if (!stopFirst)
        stopAll();
}

void Guitar::playNote(int midiNote, float velocity, int channel, int chordString)
{
    const bool dead = articulation_ == Articulation::deadNote;

    // 時刻は「1 始まり」で覚える（0 = まだ一度も弾いていない）。
    // 符号なし整数の引き算は、小さい方から大きい方を引くと巨大な数に化けるので、
    // 必ず now >= lastNoteOnClock_ になるようにしてから引く。
    const std::uint64_t now = clock_ + 1;
    const bool partOfChord = lastNoteOnClock_ != 0
                          && static_cast<double>(now - lastNoteOnClock_) < kChordWindowSec * sampleRate_;
    lastNoteOnClock_ = now;

    // ---- どの弦で弾くか ----
    int s = chordString;
    if (params_.stringMode == 1 && numSelected() < 2 && channel >= 1 && channel <= kNumStrings) {
        // MIDI チャンネルで指定: ch1 = 1 弦（配列の最後）… ch6 = 6 弦（配列の先頭）
        const int candidate = kNumStrings - channel;
        const int fret = midiNote - specs_[static_cast<std::size_t>(candidate)].openNote;
        // ハーモニクスは最高フレットより上の音も出せるので、弦だけ先に決める
        if (fret >= 0 && (fret <= kNumFrets || articulation_ == Articulation::harmonic))
            s = candidate;
        else if (fret > kNumFrets && selectedStrings_ == 0)
            return; // 指定された弦の最高フレットより上は、別の弦に回さず、鳴らさない
    }

    // キースイッチで弦を指定しているとき（MIDI チャンネルの指定より優先する）
    int chordFret = 0; // 弦を自動で選ぶとき、どのフレットの近くから探すか
    bool bySwitch = numSelected() >= 2 && s >= 0;
    if (numSelected() >= 2 && partOfChord)
        chordFret = handFret_; // 弦の組を指定して、和音を手弾きしているとき
    if (numSelected() == 1) {
        s = -1;
        const int selected = std::countr_zero(selectedStrings_); // 立っているビットの位置 = 弦の番号
        const auto& st = state_[static_cast<std::size_t>(selected)];
        const int fret = midiNote - specs_[static_cast<std::size_t>(selected)].openNote;
        // 指定した弦の最高フレットより上は、別の弦に回さず、鳴らさない（和音の中でも同じ。届く順番で結果が変わらないように）
        if (fret > kNumFrets && articulation_ != Articulation::harmonic)
            return;
        // 1 本の弦は 1 音しか出せない。和音の 2 音目からは、左手の位置に近い別の弦に割り振る
        const bool usedInThisChord = partOfChord && st.numHeld > 0
                                  && static_cast<double>(clock_ - st.lastNoteOn) < kChordWindowSec * sampleRate_;
        if (usedInThisChord)
            chordFret = handFret_;
        else if (fret >= 0 && (fret <= kNumFrets || articulation_ == Articulation::harmonic)) {
            s = selected;
            bySwitch = true;
        } // 開放弦より低い音は、自動で選ぶ
    }

    // ---- スライド ----
    // 押さえている音があれば、弾き直さずにそこから滑らせる。無ければ下へ進んで普通に弾く（= スライドの出発点）
    if (articulation_ == Articulation::slide) {
        int from = findSlideString(midiNote);
        if (s >= 0) { // 弦を指定されているとき
            const auto& st = state_[static_cast<std::size_t>(s)];
            const auto& str = strings_[static_cast<std::size_t>(s)];
            const bool can = st.numHeld > 0 && !st.harmonic && st.fret > 0 && midiNote > specs_[static_cast<std::size_t>(s)].openNote
                          && st.held[static_cast<std::size_t>(st.numHeld - 1)] != midiNote && str.isActive() && !str.isDead();
            from = can ? s : -1;
        }
        if (from >= 0) {
            auto& st = state_[static_cast<std::size_t>(from)];
            cancelWaiting(from);
            startSlide(from, midiNote, velocity);
            if (st.numHeld < kMaxHeldPerString)
                ++st.numHeld;
            st.held[static_cast<std::size_t>(st.numHeld - 1)] = midiNote;
            st.velocity = velocity;
            st.lastNoteOn = clock_;
            ++st.pluckCount;
            st.pendingRelease = false;
            lastString_ = from;
            return;
        }
    }

    // ---- ハンマリング / プリング ----
    // 指定された弦（なければ自動で探した弦）を押さえたまま、届く範囲の別の音を弾いたとき
    // ブラッシングは 1 音ずつ弾く奏法なので、つなげない
    if (params_.autoLegato && !partOfChord && chordString < 0 && articulation_ == Articulation::normal) {
        int legatoString = -1;
        if (s >= 0) {
            const auto& st = state_[static_cast<std::size_t>(s)];
            const int current = st.numHeld > 0 && !st.harmonic ? st.held[static_cast<std::size_t>(st.numHeld - 1)] : -1;
            if (current >= 0 && current != midiNote && std::abs(midiNote - current) <= kLegatoMaxInterval)
                legatoString = s;
        } else {
            legatoString = findLegatoString(midiNote);
        }
        // ブラッシングした弦はもう止まっているので、叩いてもつながらない。普通に弾く
        if (legatoString >= 0 && strings_[static_cast<std::size_t>(legatoString)].isActive()
            && !strings_[static_cast<std::size_t>(legatoString)].isDead()) {
            auto& st = state_[static_cast<std::size_t>(legatoString)];
            const int current = st.held[static_cast<std::size_t>(st.numHeld - 1)];
            // 上がる = ハンマリング（指で叩く）、下がる = プリング（指ではじく）
            const float strength = (midiNote > current ? 0.35f : 0.5f) * velocity;
            cancelWaiting(legatoString);
            playLegato(legatoString, midiNote, strength);
            if (st.numHeld < kMaxHeldPerString)
                st.held[static_cast<std::size_t>(st.numHeld++)] = midiNote;
            else
                st.held[kMaxHeldPerString - 1] = midiNote;
            st.lastNoteOn = clock_;
            ++st.pluckCount;
            st.pendingRelease = false;
            lastString_ = legatoString;
            return;
        }
    }

    // ---- 普通にピッキング ----
    HarmonicChoice harmonic;
    if (articulation_ == Articulation::harmonic)
        harmonic = chooseHarmonic(midiNote, s);
    if (articulation_ == Articulation::harmonic && harmonic.string < 0 && bySwitch) {
        if (midiNote - specs_[static_cast<std::size_t>(s)].openNote > kNumFrets)
            return; // 22F を押さえた人工ハーモニクス（34F ぶんの高さ）より上
        harmonic = chooseHarmonic(midiNote, -1); // 指定の弦では出せない低いハーモニクスは、出せる弦で鳴らす
    }
    const bool natural = harmonic.string >= 0; // 出せない低い音（6 弦 12F より下）は普通に弾く
    if (natural)
        s = harmonic.string;
    if (s < 0)
        s = chooseString(midiNote, chordFret);
    if (s < 0)
        return; // ギターの音域外は無視
    const auto si = static_cast<std::size_t>(s);
    int fret = natural ? harmonic.fret : midiNote - specs_[si].openNote;
    if (fret > kNumFrets)
        return;
    if (fret > 0)
        handFret_ = fret;
    moveHand(fret, partOfChord, !dead && !natural); // ブラッシングとハーモニクスは弦を押さえないので、こすれない
    if (fret > 0 && !dead && !natural && kWrapWireMm[si] > 0.0f)
        woundString_ = s;
    if (dead) {
        // 開放弦の音を指定されても、指は弦に触れている。いま左手がある位置に触れているとみなす
        if (fret == 0)
            fret = handFret_;
        // 寝かせた指はほかの弦にも触れるので、押さえていない弦の余韻や共鳴も止まる
        for (std::size_t i = 0; i < strings_.size(); ++i)
            if (i != si && state_[i].numHeld == 0 && !state_[i].pendingRelease)
                strings_[i].release(0.0f);
    }
    handMuting_ = dead;
    stopSlide(s);
    state_[si].fret = fret;
    state_[si].harmonic = natural;
    state_[si].harmonicPartial = natural ? harmonic.partial : 0;


    PluckRequest request;
    request.fret = fret;
    request.midiNote = midiNote;
    request.velocity = velocity;
    request.articulation = articulation_;
    request.harmonic = harmonic;

    auto& st = state_[si];
    st.held[0] = midiNote; // 弾き直したら、それまで押さえていた音はこの弦から外れる
    st.numHeld = 1;
    st.channel = std::clamp(channel, 1, 16);
    st.velocity = velocity;
    st.pendingRelease = false;
    st.lastNoteOn = clock_;
    ++st.pluckCount;
    lastString_ = s;


    cancelWaiting(s);
    if (dead && params_.strumMs > 0.0f) {
        // ブラッシングはすぐには弾かない。同時に打ち込まれた和音は 1 音ずつ続けて届くので、
        // 全部そろってから（次の render の始めに）低音弦から順に弾く。1 音だけなら遅れは無い
        request.state = PluckRequest::State::arrived;
        request.inChord = partOfChord;
        st.waiting = request;
        ++numWaiting_;
        if (strings_[si].isActive() && !strings_[si].isDead())
            strings_[si].release(0.0f); // ピックより先に左手が触れるので、鳴っていた音はここで止まる
    } else {
        pluckNow(s, request);
    }
}

void Guitar::pluckNow(int s, const PluckRequest& request)
{
    const auto si = static_cast<std::size_t>(s);
    const int fret = request.fret;
    const int midiNote = request.midiNote;
    const float velocity = request.velocity;
    const HarmonicChoice& harmonic = request.harmonic;
    const bool natural = harmonic.string >= 0;
    const bool dead = request.articulation == Articulation::deadNote;
    const bool pinch = request.articulation == Articulation::pinchHarmonic;

    PluckParams p;
    p.velocity = velocity;
    p.pluckPosition = pickPositionFor(s, fret);
    // パームミュート中は手の側面が弦に触れているので、アタックも少し丸くなる
    p.brightness = params_.brightness * (1.0f - 0.6f * palmMute());
    // ピックが弦を押している時間（高域を丸める）は、振動する長さに比例させる（12 フレットで半分）。
    // 実機の押弦は、弾いた直後 50ms の 1〜8kHz が持続音に対して開放弦より 6〜7dB 大きく（ほとんどが弦の倍音）、
    // 最初の 0.25 秒で速く下がっていた。押す時間が同じままだと、押弦の弾いた瞬間が 2〜4dB 小さく暗かった。
    // （押さえた弦は短いぶん横に硬く、ピックが早く外れる、と考えたが、硬さの違いだけでは説明しきれない。
    //   弾き方の違いも混ざっているかもしれない）
    p.pushSec *= std::pow(2.0f, -static_cast<float>(fret) / 12.0f);
    p.releaseSnap = fret > 0 ? kReleaseSnap[si] : 0.0f;
    p.releaseSnapWidth = kReleaseSnapWidth[si];
    p.hardShelfDb = kHardShelfDb[si];
    p.hardShelfHz = kHardShelfHz[si];
    p.hardGain = kHardGain[si];
    // スライドは除く: 着いた後の余韻が 5 弦で 8〜12dB 小さくなった。弾き方が違うので、音量の表も別に持つ
    const bool slide = request.articulation == Articulation::slide;
    const bool plainPluck = !dead && !pinch && !natural && !slide;
    if (plainPluck) {
        p.presenceCut = true;
        const float hard = std::clamp((velocity - 0.8f) / 0.2f, 0.0f, 1.0f); // 0.8 で 0、1.0 で 1
        p.burstDb = kBurstDb * hard * (2.0f - hard); // 先に大きく増えて、最後はゆるやか
        p.hardShelfHz *= std::pow(kBurstShelfHzScale, hard);
        p.hardShelfCurve = kBurstShelfCurve;
        p.pushSec *= std::pow(kBurstPushScale, hard);
        p.tensionScale = fret > 0 ? kPluckTensionScale[si] * std::pow(kPluckTensionHard[si], hard)
                                  : std::pow(kOpenTensionHard, hard);
    }
    if (natural || pinch || request.articulation == Articulation::slide)
        p.jitter = 0.0f; // 音量まで揺れてしまう奏法（スライドは、出発点の揺れが着いた後まで残る）
    else if (dead) {
        p.jitter = 0.3f;
        // ごくわずかなばらつきでも、丸めの境目にある音では毎回 1 サンプルぶん飛び、短い音なので音量が最大 0.8dB 揺れた
        p.timingJitter = 0.0f;
    }
    else if (params_.controls.model == GuitarModel::tele) {
        // 強く弾くと弦がフレットに当たる。当たり方はわずかな違いで大きく変わるので、いつものばらつきのままだと
        // 同じ強さで弾いても音量が最大 1dB 揺れた（弱く弾いても 0.4dB）。0.3dB 以下にするための値
        p.jitter = kEvenPluckJitter;
        p.noiseJitter = kEvenPluckNoise;
    } else if (plainPluck) {
        // ストラトも、強く弾くほど（0.8 → 1.0）ばらつきを減らす。減らさないと、同じ強さの弾き直しで音量が最大 0.7dB 揺れた。
        // 減らした後も、強い音は当たり方が毎回少し変わるので、連打はまったく同じ音にはならない
        const float hard = std::clamp((velocity - 0.8f) / 0.2f, 0.0f, 1.0f);
        const float soft = kPluckJitter[fret > 0 ? 1 : 0];
        p.jitter = p.noiseJitter = soft * std::pow(kHardPluckJitter / soft, hard);
    }
    if (fret > 0)
        p.level = std::pow(10.0f, (dead ? kDeadPluckLevelDb[si] : kFrettedPluckLevelDb[si]) / 20.0f);

    const bool wasActive = strings_[si].isActive();
    strings_[si].setFrettedLoss(frettedLossFor(static_cast<int>(si), fret, plainPluck));
    strings_[si].setDead(dead, midiToHz(specs_[si].openNote), bridgeImpedance_[si]);
    // ---- ハーモニクス: 触れる位置（ブリッジからの割合）----
    float touch = 0.0f;
    if (natural) {
        // n 倍音の節のうち、ナットに一番近いもの（12F・7F・5F・4F・3F のあたり）
        touch = 1.0f - 1.0f / static_cast<float>(harmonic.partial);
        // 高い倍音ほどブリッジ寄りを弾く。n 倍音が一番大きく振れるのは、ブリッジから 1/(2n) の点。
        // いつもの位置のままだと、5 倍音の節（1/5）の近くを弾いてしまい、ほとんど鳴らなかった
        p.pluckPosition = std::min(p.pluckPosition, 0.5f / static_cast<float>(harmonic.partial));
    } else if (pinch) {
        // 親指のあたりにある節のうち、一番近いもの。奏者は「よく鳴る点」を探して弾くので、ぴったり節に触れるとする。
        // 押さえるフレットで弦の長さが変わるので、同じ手の位置でも出る倍音は変わる（実際のギターと同じ）
        const float lengthMm = static_cast<float>(kScaleLengthM) * 1000.0f * std::exp2(-static_cast<float>(fret) / 12.0f);
        const float thumb = kPinchTouchMm * params_.pluckPosition / 0.13f / lengthMm;
        for (const float node : { 1.0f / 8.0f, 1.0f / 7.0f, 1.0f / 6.0f, 1.0f / 5.0f, 1.0f / 4.0f, 1.0f / 3.0f, 2.0f / 5.0f, 1.0f / 2.0f })
            if (touch == 0.0f || std::abs(node - thumb) < std::abs(touch - thumb))
                touch = node;
        p.level *= kPinchLevel;
        p.pluckPosition = std::max(touch - kPinchPickOffsetMm / lengthMm, 0.03f);
    }

    const float hz = midiToHz(specs_[si].openNote + fret)
                   * (dead ? std::pow(2.0f, kDeadPitchCents / 1200.0f) : 1.0f);
    strings_[si].pluck(hz, inharmonicityFor(s, fret), p, nextSeed(s));
    if (touch > 0.0f)
        strings_[si].touchNode(touch, natural ? kHarmonicTouchStrength : kPinchTouchStrength,
                               (natural ? kHarmonicTouchPeriods : kPinchTouchPeriods) / hz);
    setFretGeometry(s, fret);
    for (auto& sensor : sensors_[si]) {
        if (wasActive)
            sensor.scale(0.25f); // 弦の振動と一緒に、変位の積分も弱める
        else
            sensor.reset();
    }

    auto& st = state_[si];
    st.levelTarget = dead    ? evenLevel(1, s, fret, velocity) * request.gain
                   : natural ? evenLevel(2, s, midiNote - specs_[si].openNote - 12, velocity)
                             : evenLevel(pinch ? 3 : slide ? 4 : 0, s, fret, velocity);
    if (plainPluck)
        st.levelTarget *= std::pow(10.0f, kHardLevelDb * std::clamp((velocity - 0.8f) / 0.2f, 0.0f, 1.0f) / 20.0f);
    if (!wasActive)
        st.level = st.levelTarget; // 鳴っていた弦なら、render の中で約 1ms かけて移る
    st.contactPeakMm = 0.0f;
}

void Guitar::cancelWaiting(int stringIndex)
{
    auto& w = state_[static_cast<std::size_t>(stringIndex)].waiting;
    if (w.state != PluckRequest::State::none)
        --numWaiting_;
    w.state = PluckRequest::State::none;
}

void Guitar::scheduleStrum()
{
    // いっしょに届いた音の数と、坂をつけたときのエネルギーの平均
    int count = 0;
    float power = 0.0f;
    const auto tilt = [](std::size_t s) { return std::pow(10.0f, kStrumTiltDbPerString * (static_cast<float>(s) - 2.5f) / 20.0f); };
    for (std::size_t s = 0; s < state_.size(); ++s)
        if (state_[s].waiting.state == PluckRequest::State::arrived) {
            ++count;
            power += tilt(s) * tilt(s);
        }
    if (count == 0)
        return;
    const auto step = static_cast<std::uint64_t>(std::lround(params_.strumMs * 0.001 * sampleRate_));
    for (std::size_t s = 0; s < state_.size(); ++s) { // 配列は 6 弦 → 1 弦の順
        auto& w = state_[s].waiting;
        if (w.state != PluckRequest::State::arrived)
            continue;
        // 弦どうしの差だけをつけて、和音全体の音量は変えない。
        // 手弾きの和音はばらばらに届き、何本になるか分からないので、6 本そろうとみなす（坂の真ん中がほぼ 0dB）
        if (count > 1)
            w.gain = tilt(s) / std::sqrt(power / static_cast<float>(count));
        else if (w.inChord)
            w.gain = tilt(s);
        // ピックが前の弦から移ってくるまで待つ。間が空いていれば（ふつうの単音なら）すぐ弾く
        w.at = std::max(clock_, strumFree_);
        strumFree_ = w.at + step;
        w.state = PluckRequest::State::scheduled;
    }
}

void Guitar::playScheduled()
{
    for (std::size_t s = 0; s < state_.size(); ++s) {
        auto& st = state_[s];
        if (st.waiting.state != PluckRequest::State::scheduled || clock_ < st.waiting.at)
            continue;
        const PluckRequest request = st.waiting;
        cancelWaiting(static_cast<int>(s));
        pluckNow(static_cast<int>(s), request);
        if (st.numHeld == 0 && !st.pendingRelease)
            strings_[s].release(0.0f); // 待っている間に鍵盤が離されていた。ブラッシングなので音の長さは変わらない
    }
}

void Guitar::stopNote(int midiNote)
{
    for (std::size_t s = 0; s < strings_.size(); ++s) {
        auto& st = state_[s];
        // その弦で押さえている音の中から探す
        int idx = -1;
        for (int i = 0; i < st.numHeld; ++i)
            if (st.held[static_cast<std::size_t>(i)] == midiNote)
                idx = i;
        if (idx < 0)
            continue;

        const bool wasSounding = idx == st.numHeld - 1;
        for (int i = idx; i < st.numHeld - 1; ++i)
            st.held[static_cast<std::size_t>(i)] = st.held[static_cast<std::size_t>(i + 1)];
        --st.numHeld;

        if (st.numHeld > 0) {
            // まだ押さえている音がある: 鳴っていた音を離したならプリングでそこへ戻る
            // （スライドの奏法なら、滑らせて戻る）
            if (wasSounding && strings_[s].isActive() && articulation_ == Articulation::slide && st.fret > 0
                && st.held[static_cast<std::size_t>(st.numHeld - 1)] > specs_[s].openNote)
                startSlide(static_cast<int>(s), st.held[static_cast<std::size_t>(st.numHeld - 1)], st.velocity);
            else if (wasSounding && strings_[s].isActive())
                playLegato(static_cast<int>(s), st.held[static_cast<std::size_t>(st.numHeld - 1)], 0.5f * st.velocity);
        } else if (sustain_) {
            st.pendingRelease = true; // ペダルを離すまで鳴らし続ける
        } else if (st.waiting.state == PluckRequest::State::none) { // まだ弾いていない弦は、弾いてから playScheduled で止める
            stopSlide(static_cast<int>(s));
            if (st.harmonic)
                strings_[s].release(); // 節に触れて止めるとまた鳴ってしまうので、手のひらで止める
            else if (strings_[s].isDead())
                strings_[s].release(0.0f); // 指は最初から触れているので、止めるときの音は出ない
            else
                muteString(static_cast<int>(s), midiNote - specs_[s].openNote);
            if (static_cast<int>(s) == woundString_) {
                woundReleased_ = clock_;
                if (st.fret > 0 && !st.harmonic && !strings_[s].isDead() && squeak_.duration <= 0.0f)
                    startSqueak(woundString_, kLiftDistanceM, kLiftSec);
            }
        }
        return;
    }
}

FretDisplay Guitar::fretDisplay(int stringIndex) const
{
    const auto si = static_cast<std::size_t>(stringIndex);
    const auto& st = state_[si];
    const bool dead = strings_[si].isDead() || st.waiting.state != PluckRequest::State::none;
    return { st.numHeld > 0 || st.pendingRelease, dead, st.fret, st.harmonic ? st.harmonicPartial : 0, st.pluckCount };
}

void Guitar::pitchBend(int channel, float value)
{
    flushNotes();
    if (params_.wheelIsArm) // アームは全弦に効くので、チャンネルは区別しない
        armWheel_ = std::clamp(value, -1.0f, 1.0f);
    else if (channel >= 1 && channel <= 16)
        channelBend_[static_cast<std::size_t>(channel)] = std::clamp(value, -1.0f, 1.0f);
}

void Guitar::modWheel(float value)
{
    modWheel_ = std::clamp(value, 0.0f, 1.0f);
}

void Guitar::palmMuteControl(float value)
{
    flushNotes();
    palmMuteControl_ = std::clamp(value, 0.0f, 1.0f);
    for (auto& string : strings_) // 鳴っている音にもすぐ効かせる
        string.setPalmMute(palmMute());
}

void Guitar::sustainPedal(bool down)
{
    flushNotes();
    sustain_ = down;
    if (down)
        return;
    for (std::size_t s = 0; s < strings_.size(); ++s) {
        if (state_[s].pendingRelease && state_[s].numHeld == 0) {
            if (state_[s].waiting.state == PluckRequest::State::none)
                strings_[s].release(); // ペダル（レットリング）の後は手のひらでまとめて止める想定
            state_[s].pendingRelease = false;
        }
    }
}

void Guitar::allNotesOff()
{
    flushNotes();
    for (std::size_t s = 0; s < strings_.size(); ++s) {
        stopSlide(static_cast<int>(s));
        cancelWaiting(static_cast<int>(s));
        strings_[s].release();
        state_[s].numHeld = 0;
        state_[s].pendingRelease = false;
    }
}

void Guitar::wakeOpenString(int stringIndex)
{
    const auto si = static_cast<std::size_t>(stringIndex);
    strings_[si].setFrettedLoss(frettedLossFor(stringIndex, 0));
    strings_[si].setDead(false);
    strings_[si].wakeFree(midiToHz(specs_[si].openNote), inharmonicityFor(stringIndex, 0));
    setFretGeometry(stringIndex, 0);
    state_[si].level = state_[si].levelTarget = 1.0f; // 共鳴はモデルそのままの大きさ
    for (auto& sensor : sensors_[si])
        sensor.reset();
}

int Guitar::activeStringCount()
{
    flushNotes();
    int n = 0;
    for (const auto& s : strings_)
        n += s.isActive() ? 1 : 0;
    return n;
}

void Guitar::moveHand(int fret, bool partOfChord, bool audible)
{
    if (!partOfChord) {
        handChordStart_ = handLow_;
        handChordMin_ = 0;
    }
    if (fret <= 0)
        return; // 開放弦は左手を使わない
    const int before = std::abs(handLow_ - handChordStart_);
    // 窓に入っていれば動かない。はみ出したら、届くところまでだけ動かす
    handLow_ = std::clamp(handLow_, fret - kHandSpan, fret);
    // 和音では、一番低いフレットに人差し指がいるとみなす
    const bool second = handChordMin_ > 0;
    handChordMin_ = second ? std::min(handChordMin_, fret) : fret;
    if (second)
        handLow_ = std::max(handChordMin_, fret - kHandSpan);
    // 和音は 1 音ずつ届くので、弾く前からの合計で判断する（1 つの和音で鳴らすのは 1 回だけ）
    const int shift = std::abs(handLow_ - handChordStart_);
    if (!audible || params_.fingerNoise <= 0.0f || shift < kSqueakMinShift || before >= kSqueakMinShift || woundString_ < 0)
        return;
    const auto& st = state_[static_cast<std::size_t>(woundString_)];
    const bool touching = st.numHeld > 0 || static_cast<double>(clock_ - woundReleased_) < kSqueakMemorySec * sampleRate_;
    if (!touching)
        return;
    // フレット k はブリッジから L·2^(-k/12) の位置 → 2 つの位置の差が指の動く距離
    const double distance = kScaleLengthM * std::abs(std::pow(2.0, -handLow_ / 12.0) - std::pow(2.0, -handChordStart_ / 12.0));
    startSqueak(woundString_, static_cast<float>(distance), kSlideSecPerRootFret * std::sqrt(static_cast<float>(shift)));
}

void Guitar::startSqueak(int stringIndex, float distanceM, float durationSec)
{
    if (params_.fingerNoise <= 0.0f)
        return;
    // 毎回少しずつ違う速さで動かす（±20%）
    squeak_.rng = squeak_.rng * 1664525u + 1013904223u;
    const float jitter = static_cast<float>(static_cast<std::int32_t>(squeak_.rng)) * (0.2f / 2147483648.0f);
    squeak_.time = 0.0f;
    squeak_.duration = durationSec * (1.0f + jitter);
    squeak_.distance = distanceM;
    squeak_.wireMm = kWrapWireMm[static_cast<std::size_t>(stringIndex)];
}

void Guitar::updateSqueak(float dt)
{
    auto& q = squeak_;
    q.ampTarget = 0.0f;
    if (q.duration <= 0.0f)
        return;
    q.time += dt;
    if (q.time >= q.duration) {
        q.duration = 0.0f;
        return;
    }
    // 指の速さは中ほどで一番速い（スライドと同じ動き方）。溝を越える回数/秒 = 速さ ÷ 巻線の太さ が音の高さになり、
    // 動き出しと止まり際で高さが上下する → 「キュッ」と聞こえる
    const float x = q.time / q.duration;
    const float speed = q.distance * 6.0f * x * (1.0f - x) / q.duration;
    const float hz = std::clamp(speed * 1000.0f / q.wireMm, 200.0f, kSqueakMaxHz);
    q.ampTarget = params_.fingerNoise * kSqueakVolts * std::sqrt(speed);
    q.f = 2.0f * std::sin(static_cast<float>(kPi) * hz / static_cast<float>(sampleRate_));
}

float Guitar::renderSqueak()
{
    // ノイズを状態変数フィルタのバンドパスに通す。Q ≈ 4 で、うっすら音程が感じられる
    auto& q = squeak_;
    q.rng = q.rng * 1664525u + 1013904223u;
    const float noise = static_cast<float>(static_cast<std::int32_t>(q.rng)) * (1.0f / 2147483648.0f);
    q.amp += 0.02f * (q.ampTarget - q.amp); // 約 1ms で滑らかに
    q.low += q.f * q.band;
    q.band += q.f * (q.amp * noise - q.low - 0.25f * q.band);
    return q.band;
}

void Guitar::updateArm(float dt)
{
    const float target = std::clamp(params_.arm + armWheel_, -1.0f, 1.0f);
    if (target == 0.0f && std::abs(armPosition_) < 1e-4f && std::abs(armVelocity_) < 1e-3f) {
        armPosition_ = armVelocity_ = 0.0f; // 止まったら正確に 0（使っていないときは何もしないのと同じ）
        return;
    }
    // 重り + バネ + 摩擦:  加速度 = ω²·(目標 - 位置) - 2ζω·速度
    // 目標が 0 = 手を離した、とみなす
    const bool held = target != 0.0f;
    const float w = 2.0f * static_cast<float>(kPi) * (held ? kArmHeldHz : kArmFreeHz);
    const float zeta = held ? 1.0f : kArmFreeDamping;
    // 速度を先に更新し、新しい速度で位置を動かす（この順番だと揺れが勝手に大きくならない）
    armVelocity_ += dt * (w * w * (target - armPosition_) - 2.0f * zeta * w * armVelocity_);
    armPosition_ += dt * armVelocity_;
    if (armPosition_ > 1.0f) { // ボディに当たって止まる
        armPosition_ = 1.0f;
        armVelocity_ = std::min(armVelocity_, 0.0f);
    }
}

float Guitar::armCents(int stringIndex) const
{
    if (armPosition_ == 0.0f)
        return 0.0f;
    // 音程は張力の平方根に比例する:  f ∝ √T  →  半音数 = 6·log2(T/T0)
    // ブリッジの傾きはどの弦にも同じ長さの伸び縮みを与え、張力の変わり方は弦の太さと張力で違う（armStiffness_）。
    // 3 弦の張力の変化を基準にして、ほかの弦はその比で動かす
    const float thirdChange = armPosition_ < 0.0f
        ? armPosition_ * (1.0f - std::exp2(-params_.armRangeSemitones / 6.0f))
        : armPosition_ * (std::exp2(kArmUpSemitones / 6.0f) - 1.0f);
    const float tension = std::max(1.0f + thirdChange * armStiffness_[static_cast<std::size_t>(stringIndex)], kArmMinTension);
    return 600.0f * std::log2(tension);
}

void Guitar::updateControls()
{
    const double interval = GuitarString::kControlInterval;

    // ビブラート: 指で弦を押し上げて戻す動きなので、上方向にだけ揺れる
    vibratoPhase_ += static_cast<float>(2.0 * kPi * params_.vibratoRateHz * interval / sampleRate_);
    if (vibratoPhase_ > static_cast<float>(2.0 * kPi))
        vibratoPhase_ -= static_cast<float>(2.0 * kPi);
    const float vibrato = modWheel_ * params_.vibratoDepthCents * 0.5f * (1.0f - std::cos(vibratoPhase_));

    updateArm(static_cast<float>(interval / sampleRate_));
    updateSqueak(static_cast<float>(interval / sampleRate_));

    // ベンドは 10ms で滑らかに追従させる（MIDI の値は階段状なので）
    const auto smooth = static_cast<float>(1.0 - std::exp(-interval / (0.010 * sampleRate_)));
    for (std::size_t s = 0; s < strings_.size(); ++s) {
        auto& st = state_[s];
        const float target = channelBend_[static_cast<std::size_t>(st.channel)] * params_.bendRangeSemitones;
        st.bendSemitones += smooth * (target - st.bendSemitones);
        updateSlide(static_cast<int>(s), static_cast<float>(interval / sampleRate_));
        strings_[s].setPitchOffsetCents(st.bendSemitones * 100.0f + vibrato + armCents(static_cast<int>(s)));
    }
}

float Guitar::renderHumSample()
{
    // 電源周波数は ±0.05Hz 程度ゆっくりふらつく。たまに目標を変えて、そこへゆっくり近づける。
    if ((clock_ & 0x3fffu) == 0) { // 約 0.3 秒ごと
        humRng_ = humRng_ * 1664525u + 1013904223u;
        humDriftTarget_ = 0.05f * (static_cast<float>(humRng_ >> 8) * (2.0f / 16777216.0f) - 1.0f);
    }
    humDriftHz_ += 1.0e-5f * (humDriftTarget_ - humDriftHz_);
    humPhase_ += 2.0 * kPi * (params_.humFreqHz + humDriftHz_) / sampleRate_;
    if (humPhase_ > 2.0 * kPi)
        humPhase_ -= 2.0 * kPi;

    // n 倍音 = (cos φ + i sin φ)^n。sin/cos を 8 回呼ぶ代わりに、複素数の掛け算を繰り返して作る。
    const float c1 = static_cast<float>(std::cos(humPhase_));
    const float s1 = static_cast<float>(std::sin(humPhase_));
    float c = 1.0f, s = 0.0f, sum = 0.0f;
    for (int n = 0; n < kHumHarmonics; ++n) {
        const float cn = c * c1 - s * s1; // 1 つ上の倍音へ回す
        s = c * s1 + s * c1;
        c = cn;
        // sin(nφ + θ) = sin(nφ)cosθ + cos(nφ)sinθ
        sum += humHarmonicGain_[n] * (s * humHarmonicCos_[n] + c * humHarmonicSin_[n]);
    }
    return sum;
}

void Guitar::render(float* out, int numSamples)
{
    flushNotes();
    if (numWaiting_ > 0)
        scheduleStrum();
    for (int i = 0; i < numSamples; ++i) {
        if (numWaiting_ > 0)
            playScheduled();
        if (--controlCounter_ <= 0) {
            updateControls();
            controlCounter_ = GuitarString::kControlInterval;
        }
        ++clock_;

        // ---- ブリッジを通した弦どうしのつながり ----
        // ブリッジの速度 v_b は、すべての弦に同じ波として送り出される（弦の端が v_b で動く）。
        // 鍵盤を押していない止まった弦も、ブリッジが揺れれば開放弦として鳴り出す。
        const float vb = bridgeVelocity_;
        if (bridgeInvMass_ > 0.0f) {
            for (std::size_t s = 0; s < strings_.size(); ++s) {
                if (!strings_[s].isActive()) {
                    if (std::abs(vb) < kBridgeWake || state_[s].numHeld > 0 || handMuting_)
                        continue;
                    wakeOpenString(static_cast<int>(s));
                }
                strings_[s].addBridgeInput(vb);
            }
        }

        // 各ピックアップの起電力 = 全弦の寄与の合計（磁気的にはほぼ独立に足し合わさる）
        float emf[kNumPickups] { 0.0f, 0.0f, 0.0f };
        for (std::size_t s = 0; s < strings_.size(); ++s) {
            auto& str = strings_[s];
            if (!str.isActive()) {
                bridgeForce_[s] = 0.0f;
                continue;
            }
            str.process();
            // ブリッジに来た波 v_in = -(反転して出ていく波 - ブリッジが足した分)。
            // 弦がブリッジを押す力 = Z·(2·v_in - v_b)（v_b の分は下でまとめて引く）
            bridgeForce_[s] = -2.0f * bridgeImpedance_[s] * (str.bridgeWave() - (bridgeInvMass_ > 0.0f ? vb : 0.0f));
            state_[s].level += levelSmooth_ * (state_[s].levelTarget - state_[s].level);
            const float period = str.currentPeriod();
            // ブリッジから x の点の振動 = 「x まで往復する時間 τ」だけ離れた 2 つの波の差。
            // 単純に y[n] - y[n-τ] とすると、ピックアップごとに τ/2 ずつ時間がずれてしまう。
            // 1 つだけなら聞こえないが、2 つを足すポジション（2 と 4）では打ち消し合うはずの
            // 倍音が消えなくなる（実機の録音では -25〜-40dB の深い谷になる）。
            // そこで全ピックアップの「真ん中」を同じ時刻 center にそろえて読む:
            //   y[n - (center - τ/2)] - y[n - (center + τ/2)]
            const float center = 2.0f + 0.5f * state_[s].maxPickupRatio * period;
            // フレットに当たる点の変位（その点の速度を積分）。隙間を超えたら衝突音を出す。
            // 弦を押し戻す力も入れてみたが、遅れて効くため逆に振動を大きくして暴走したので、
            // 弦の動きには手を加えず、衝突音だけをピックアップの信号に足している。
            float buzz = 0.0f;
            {
                auto& st = state_[s];
                const float vc = str.tap(2.0f) - str.tap(2.0f + kContactRatio * period);
                st.contactDisp = contactLeak_ * st.contactDisp + vc;
                const float mm = st.contactDisp * magnetic_.mmPerUnit; // 正 = 指板（フレット）へ近づく向き
                st.contactPeakMm = std::max(st.contactPeakMm, mm);
                // 衝突の判定とぶつかる速さは、滑らかにした変位で測る（細かい揺れで何度も判定しないように）
                st.contactSmoothMm += contactSmooth_ * (mm - st.contactSmoothMm);
                if (st.impactHold > 0)
                    --st.impactHold;
                // 当たり方は「振れ幅が隙間をどれだけ超えたか」でなめらかに決める。
                // 隙間ちょうどで出る・出ないを切り替えると、うなりで振幅が少し上下するだけで
                // 衝突音が急に現れたり消えたりした（実機では振幅に応じてじわじわ変わる）。
                // 振れ幅 A は変位のピーク（30ms でゆっくり下がる）。
                st.contactEnvMm = std::max(st.contactSmoothMm, st.contactEnvMm * contactEnvRelease_);
                const float c = contactClearanceMm_[s];
                // 振れ幅 A の正弦波が高さ c のフレットに当たる速さは  ω·√(A² − c²)（A ≤ c なら当たらない）。
                // ちょうど超えたところでは 0 から始まるので、急に現れない。
                // 実際には高さの少しずつ違う何本かのフレットに当たるので、隙間を 0.8〜1.2 倍の 4 通りにして平均する。
                // 1 通りだと、振幅が隙間を下回った瞬間にぷつっと消えてしまった（実機は 1 秒ほどかけて消える）。
                const float A = st.contactEnvMm;
                float level = 0.0f;
                for (const float k : { 0.8f, 0.93f, 1.07f, 1.2f })
                    level += 0.25f * std::sqrt(std::max(0.0f, A * A - k * k * c * c));
                // 当たりの強さは上がるときはすぐ、下がるときは約 0.5 秒かけてゆっくり。
                // うなりで振れ幅が一瞬下がるたびに止まると、実機よりずっと急に消えてしまう。
                st.buzzLevelMm = std::max(level, st.buzzLevelMm * buzzRelease_);
                level = st.buzzLevelMm;
                // 1 周期に 1 回、振れきったところ（フレットに一番近づいたところ）で衝突音を出す
                // ただし弦がフレットの近くまで振れていないとき（止めた後など）は当たらない。
                // この判定をきつく（0.6c）すると、うなりの谷で 1 秒近く衝突音が完全に途切れてしまった。
                if (st.impactHold == 0 && st.contactSmoothMm > 0.9f * st.contactEnvMm && level > 0.0f && A > 0.3f * c) {
                    const float speed = level * 2.0f * static_cast<float>(kPi) / period; // ω·√(A² − c²) [mm/サンプル]
                    st.impactAmp += kImpactGain * speed / magnetic_.mmPerUnit;
                    st.impactHold = static_cast<int>(0.8f * period);
                }
                buzz = 0.0f;
                if (st.impactAmp > 1e-7f) {
                    st.impactRng = st.impactRng * 1664525u + 1013904223u; // 簡単な乱数
                    const float noise = st.impactAmp * static_cast<float>(static_cast<std::int32_t>(st.impactRng)) * (1.0f / 2147483648.0f);
                    st.impactHp += impactHpCoef_ * (noise - st.impactHp); // 低域（500Hz 以下）を取り除く
                    // 高域（約 4kHz 以上）も削る。実機の「もや」は 1〜5kHz にあり、6kHz より上には無かった
                    // （白色ノイズのままだと 16kHz まで縦じまが出て、シャリシャリした音になった）
                    st.impactLp1 += impactLpCoef_ * ((noise - st.impactHp) - st.impactLp1);
                    st.impactLp2 += impactLpCoef_ * (st.impactLp1 - st.impactLp2);
                    buzz = st.impactLp2;
                    st.impactAmp *= impactDecay_;
                }
            }
            for (std::size_t k = 0; k < kNumPickups; ++k) {
                const float half = 0.5f * state_[s].pickupRatio[k] * period;
                const float velocity = str.tap(center - half) - str.tap(center + half) + str.directVelocity() + buzz;
                emf[k] += state_[s].level * sensorGain_[s][k] * sensors_[s][k].process(velocity, magnetic_);
            }
        }
        for (float& e : emf)
            e *= kEmfVoltsPerUnit;

        // ブリッジの運動:  m·dv_b/dt = Σ Z_k (2 v_in,k - v_b) - 損失
        // （-ΣZ·v_b は、ブリッジが動くと全部の弦に波を送り出して押し返される分）
        if (bridgeInvMass_ > 0.0f) {
            float force = 0.0f;
            for (const float f : bridgeForce_)
                force += f;
            force -= bridgeImpedanceSum_ * vb;
            bridgeVelocity_ = vb + bridgeInvMass_ * force - bridgeDamping_ * vb;
        } else {
            bridgeVelocity_ = 0.0f;
        }

        // ハム: 電源の磁界は 3 つのピックアップに同じように届くので、同じ信号を足して回路に通す。
        // （実機のミドルは逆巻き逆磁極ではなかったようで、2・4 番でも打ち消されていなかった）
        const float humTarget = params_.humLevel > 0.0f ? params_.humLevel * kHumVolts : 0.0f;
        humGain_ += 0.001f * (humTarget - humGain_);
        if (humGain_ > 1.0e-9f) {
            const float hum = humGain_ * renderHumSample();
            for (float& e : emf)
                e += hum;
        }

        // 弦ノイズ: こすれは弦全体を細かく揺らすので、3 つのピックアップに同じように入るとみなす
        if (squeak_.duration > 0.0f || std::abs(squeak_.amp) + std::abs(squeak_.band) + std::abs(squeak_.low) > 1.0e-8f) {
            const float noise = renderSqueak();
            for (float& e : emf)
                e += noise;
        }

        // 回路を通して、ケーブルの先の電圧 [V] を出力
        out[i] = circuit_.process(emf);
    }
}

} // namespace phis
