#include "GuitarString.h"

#include <algorithm>
#include <cmath>
#include <complex>

namespace phis {

namespace {

constexpr double kPi = 3.14159265358979323846;

// 横方向の振動は縦方向とわずかに周波数が違い、長く響く。
// ブリッジやナットの支え方が方向によって違うために起きる現象で、
// 2 つが重なることで、うなりや「二段階の減衰」が生まれる。
//
// 自分のストラトの開放弦を、倍音ごとに「減衰する正弦波 2〜3 個」に分けて測ると（matrix pencil 法）:
//   - 縦と横の周波数差は、周波数とともに増える: 中央値 0.27Hz（150Hz 付近）→ 0.49Hz（1kHz）→ 0.67Hz（1.6kHz）
//   - 倍音ごとのばらつきが大きい（300〜500Hz で 10%〜90% が 0.18〜0.59Hz）が、同じ倍音なら毎回ほぼ同じ（±0.1Hz）
//   - そのくせは同じ弦の隣の倍音とは少し似ているが、別の弦の同じ周波数の倍音とは似ていない
//     → ボディではなく、弦ごとの支え方（サドル・ナットの溝）の性質と考える
// そこで、横の振動のループに「倍音ごとに音程を少しずらすオールパス」を入れ、
// 実機で測った「弦ごと・周波数ごとの差」（下の表）に合わせる（designSupport）。
// 最初は「周波数とともに増えるなめらかなカーブ + 乱数のくせ」で作ったが、ばらつきの量は合っても
// どの倍音で大きいかが実機と違ったので、測った値そのものを使うことにした。
struct SupportPoint { float hz; float splitHz; };
constexpr int kSupportPoints = 12;
// 開放弦の n 倍音（n = 1〜12）の周波数と、縦横 2 成分の周波数差（5 つのピックアップ位置で測った値の中央値）。
// 0 = 6 弦 … 5 = 1 弦。周波数が 0 の所は測れなかった倍音（表の終わり）。
constexpr SupportPoint kSupportProfile[6][kSupportPoints] {
    { { 82, 0.30f }, { 165, 0.56f }, { 247, 0.25f }, { 330, 0.32f }, { 413, 0.56f }, { 496, 0.69f },
      { 579, 0.59f }, { 662, 0.57f }, { 745, 1.42f }, { 829, 0.87f }, { 913, 2.28f }, { 997, 1.46f } },
    { { 110, 0.10f }, { 220, 0.42f }, { 330, 0.27f }, { 440, 0.29f }, { 551, 0.33f }, { 661, 0.33f },
      { 772, 0.47f }, { 883, 0.49f }, { 994, 0.79f }, { 1105, 0.58f }, { 1217, 0.49f }, { 1329, 0.69f } },
    { { 147, 0.27f }, { 294, 0.13f }, { 441, 0.31f }, { 588, 0.28f }, { 735, 0.19f }, { 882, 0.36f },
      { 1030, 0.36f }, { 1178, 0.45f }, { 1326, 0.23f }, { 1474, 1.21f }, { 1623, 3.25f }, { 1772, 4.65f } },
    { { 196, 0.49f }, { 392, 0.18f }, { 588, 0.61f }, { 785, 0.43f }, { 981, 0.43f }, { 1178, 0.40f },
      { 1375, 0.35f }, { 1573, 0.60f }, { 1771, 0.34f }, { 1970, 1.64f }, { 0, 0 }, { 0, 0 } },
    { { 247, 0.19f }, { 494, 0.16f }, { 741, 0.29f }, { 988, 1.72f }, { 1236, 0.43f }, { 1484, 0.69f },
      { 1732, 0.67f }, { 1981, 1.77f }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 } },
    { { 330, 0.34f }, { 659, 0.69f }, { 989, 0.31f }, { 1319, 0.52f }, { 1649, 0.29f }, { 1980, 0.50f },
      { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 } },
};
// 1.5Hz を超える値は、2 番目の成分がとても弱いときの測り損ないの可能性があるので、ここで頭打ちにする
constexpr double kSupportMaxSplitHz = 1.5;
// 表より高い周波数（と表のない弦）では、測った全体の傾向 √(床² + (k·√(f/1kHz))²) を使う
constexpr double kSupportFloorHz = 0.27;
constexpr double kSupportHzAt1k = 0.45;
constexpr int kMaxSupportFitTaps = 40;
// ---- 弾くたびのばらつき ----
// 音量はベロシティだけで決まるべきなので、同じ音を同じベロシティで弾いたときの音量の揺れが 0.3dB を
// 超えない範囲にとどめる（以前は角度 ±0.25、押す時間 ±25%、位置 ±4%、擦れは毎回別の波形で、最大 6dB 揺れていた）。
// 揺れの大半は、プレーン弦では角度、巻弦では擦れのノイズが作っていた。
constexpr float kAngleJitter = 0.01f;    // 弾く角度 [rad]
constexpr float kPushJitter = 0.025f;    // ピックが弦を押す時間（割合）
constexpr float kPositionJitter = 0.003f; // 弾く位置（割合）
constexpr float kScrapeJitter = 0.02f;   // 擦れのノイズのうち、毎回変わる分（残りは毎回同じ波形）
constexpr float kSupportPluckJitter = 0.2f;     // 弾くたびの大きさのばらつき（±）
constexpr double kSupportFitMaxHz = 3000.0;     // 合わせる倍音の上限
constexpr float kHorizontalT60Scale = 1.3f;
// ブリッジからの波がこれより小さくなったら、ほかの弦に揺すられていても止める（計算を省く）
constexpr float kBridgeQuiet = 1e-6f;

// 低音弦の基音の減衰を遅くする（減衰の速さ 1/T60 に掛ける倍率。82Hz でこの値、kLowFreqKneeHz で 1）。
// 1/T60 ∝ f^0.7 のカーブだけだと、実機の 6・5 弦の基音が短すぎた
// （開放弦の基音の T60: 実機 6 弦 59 秒・5 弦 47 秒 / モデル 34・34 秒。押弦の巻弦の基音も実機 17 秒 / モデル 11 秒）。
// 低い周波数ほどボディやブリッジに逃げるエネルギーが少ない、と考えられる。
// 損失フィルタは 1 次なので、基音だけを伸ばすと 2・3 倍音も少し伸びる（6 弦の 3 倍音は実機 20 秒 / モデル 37 秒）。
constexpr double kLowFreqRateScale = 0.6;
// 開放弦の減衰の速さに、弦ごとにかける倍率 { 基音, 中域（√(基音 × 4kHz)、6 弦で 570Hz・1 弦で 1.1kHz）}。0 = 6 弦。
// 実機の開放弦（5 ポジション）と、倍音ごとの音量の減り方（1〜7 秒）で比べて決めた。
// 周波数だけで決まるカーブでは、6 弦の中高域が実機より 1.7 倍速く消え、ほかの弦の低域は 1.2〜1.4 倍長く残っていた。
constexpr double kOpenRateScale[6][2] = {
    { 1.90, 0.60 }, { 1.14, 0.90 }, { 1.22, 0.93 }, { 1.05, 1.20 }, { 1.41, 1.15 }, { 1.29, 1.05 },
};
constexpr double kLowFreqKneeHz = 200.0;

// 開放弦のデッドスポット: 220Hz 付近だけ余分に速く消える。
// 実機の開放弦では、5 弦の 2 倍音（220Hz）がピックアップ 5 つのどの録音でも 6 秒で −35〜−44dB まで落ち（T60 約 9 秒）、
// 近くの 3 弦の基音（196Hz）15 秒、6 弦の 3 倍音（247Hz）20 秒も、周りの周波数のカーブより短かった。
// 一方 4 弦の 2 倍音（294Hz）はカーブどおりだった。押弦した 220Hz の音（5 弦 12F、4 弦 7F）には見られないので、
// 開放弦だけにかける（ナットを通してネックの共振に吸われる、と考える）。
// 1 次の損失フィルタでは狭い帯域だけを削れないので、ループにピーキングフィルタを足す。
constexpr double kDeadSpotHz = 220.0;
constexpr double kDeadSpotQ = 6.0;
constexpr double kDeadSpotRate = 0.07;

// 押弦の中域の二段階の減衰（configureLoss の説明）
// 押弦したときの縦と横の周波数の差の倍率。開放弦の 0.1 倍にする。
// 開放弦と同じ差だと、基音のうなりの谷が 1〜2 秒で -10dB 以上沈んでから戻ったが、
// 実機の押弦の基音はほぼまっすぐ減っていた（指が弦をフレットに押し付けると、縦と横で長さの差がなくなるため、と考える）。
constexpr float kFrettedSplitScale = 0.1f;
constexpr double kFrettedMidFitHz = 1200.0;        // 損失フィルタを合わせる中間点の下限

// ミュート（ノートオフ）時の減衰時間
constexpr float kReleaseT60 = 0.10f;
constexpr float kReleaseT60High = 0.03f;

// パームミュート（右手の側面をブリッジ付近に当てた状態）の減衰時間
constexpr float kPalmMuteT60 = 0.35f;
constexpr float kPalmMuteT60High = 0.04f;

// ---- ブラッシング（左手で弦に触れたまま弾く）----
// 開放弦の 2 か所に指が触れている、とみなす: 指示されたフレットと、そこから 3 半音ナット寄り（指には幅がある）。
// 指は柔らかいので、波の一部は跳ね返り、一部は吸われ、残りは通り抜ける（GuitarString.h の Finger の説明）。
// 値は、自分のストラトのブラッシングの録音（3・5 フレット付近、各弦 5 回）と、帯域 × 時間で比べて決めた
constexpr double kFingerSpreadSemitones = 3.0;
// 指の強さは、弦のインピーダンス（動かしにくさ）の 2 倍を 1 として表す。指そのものは同じでも、軽い弦から見るほど
// 固い: 1 弦のインピーダンスは 6 弦の約 1/4 なので、値は 4 倍になる（placeFingers で割る）。下は 6 弦での値
constexpr double kFingerResistance = 0.97; // 振動を吸う強さ
constexpr double kFingerSpringHz = 360.0;  // ばねの強さ。これ ÷ (1 + 抵抗) ≈ 180Hz（1 弦では 300Hz）より低い音は、よく跳ね返る
// 指以外（寝かせた指の腹や手のひら）が全体を消す分。高い音ほど速い:
//   速さ [dB/ミリ秒] = kDeadRate × (周波数 / kDeadRateHz) ^ kDeadRatePower
constexpr double kDeadRate = 0.38;
constexpr double kDeadRateHz = 900.0;
constexpr double kDeadRatePower = 0.6;  // 周波数が 2 倍になると約 1.5 倍速く消える
constexpr double kDeadHighHz = 4000.0;  // 損失フィルタを合わせる 3 点のうち一番上（下は基音、真ん中は kDeadRateHz）

// フレットに当たったときの音量の埋め合わせで、音量を測る時定数 [秒]
constexpr double kMakeupSec = 0.015;
constexpr double kHeardHz = 1500.0;       // これより上を重めに数える（放送の音量規格の K 特性と同じ考え方。強さは測って決めた）
// どれだけ重くするかはピックアップによるので、ギター側から渡す（GuitarString.h の setHeardHighBoost）

// 弾き直したとき、前の振動をどれだけ残すか
constexpr float kRepluckRemain = 0.25f;

// ベンドでどこまで音程を上げられるか（分散フィルタの遅延の予算を決める）
constexpr float kMaxBendUpRatio = 1.19f; // 3 半音
// ミュートのノイズ（実機の録音で、止める直前の音の大きさに対して測った値に合わせた）
constexpr float kMuteTickSec = 0.004f;   // 接触音の長さ
constexpr float kMuteThumpSec = 0.035f;  // 「トン」の長さ（約 30Hz の 1 周期）
constexpr float kMuteTickGain = 0.03f;   // 弦の振幅（RMS）に対する倍率
constexpr float kMuteThumpGain = 0.5f;

// 指が触れたまま浮くとき（ハーモニクスが残る）
constexpr float kTouchSec = 0.25f;        // 指が触れている時間。その後は完全に止める
constexpr float kTouchReleaseT60 = 0.5f;  // 触れている間のループ全体の減衰（主な減衰は指が担う）
constexpr float kTouchReleaseT60High = 0.15f;

// フレットの硬さ（44.1kHz で 1 サンプルにめり込みを何割もどすか）。0.1 で約 0.2ms かけて押し戻す。
// 弦は指板の上のフレットの山（幅 約 2.4mm）に巻きつくように当たるので、点の硬い壁より柔らかい。
constexpr double kContactStiffness = 0.1;

// ピックが離れる瞬間の鋭い山の幅 [秒]（高さは PluckParams::releaseSnap。Guitar.cpp の kReleaseSnap の説明）
constexpr float kReleaseSnapSec = 0.0001f;

// 巻弦でピックが離れた直後の「擦れ」。巻線の凸凹をピックの縁がこすって出る、
// 短いノイズの力。実機の巻弦はブリッジ側で 2〜8kHz が離した後 5〜30ms にわたって
// 続くが、モデルは離す瞬間 (0〜5ms) に集中していた。その間を埋める。
// 高さは押す力の最大値に対する倍率。プレーン弦は表面が滑らかなので入れない。
// （下のローパスで弱まる分を見込んで 1.0。ローパスなしの 0.5 とほぼ同じ 2〜8kHz の量）
constexpr float kWoundScrapeAmp = 1.0f;
constexpr float kWoundScrapeTau = 0.003f;    // 減衰の時定数 [秒]。4τ で打ち切る
constexpr float kWoundScrapeLpHz = 4000.0f;  // 擦れのノイズのローパス（2 回かける）

// ピックの励振ローパスの最低遮断周波数（Brightness 0、ベロシティ 0 のとき）
constexpr float kPickCutoffBaseHz = 1500.0f;
// 押弦した巻弦だけ、上の遮断周波数を何倍にするか。保持（kPickHoldFretted）を入れると
// 巻弦の弾いた瞬間の 4〜12kHz が実機より出すぎたので下げた（離す山を大きくした分の高域を丸める）
constexpr float kWoundFrettedPickCutoffScale = 0.4f;

// ---- 4〜6kHz の出すぎ ----
// 押さえた弦は、単音の録音 3 つ（ネック・ブリッジ・強弱）でも、コードを弾いた録音（センター）でも、4〜6kHz だけが
// 実機より大きかった（中で平均 +3dB、強で +6〜9dB。1〜2kHz や 8kHz より上はそれほどでもない）。
// 弾いた瞬間も余韻も同じだけ大きいので、減り方ではなく、弦に入れる励振の側を削る
// （弦のループは線形なので、入口で削ると、立ち上がりと余韻の比も、減り方も変わらない）。
// 弱い音（0.55 以下）は合っているので変えない。開放弦は中では合っているので、0.8 より強い分だけ削る
constexpr float kPresenceHz = 5000.0f;
constexpr float kPresenceQ = 1.0f;
constexpr float kPresenceMidDb = 4.0f;  // ベロシティ 0.8 で削る量（押さえた弦）
constexpr float kPresenceHardDb = 3.0f; // 1.0 でさらに削る量

// ---- 強く弾いた瞬間だけの大きな振れ（Guitar.cpp の kBurstDb の説明） ----
// 録音 C（単音の強）では、低い成分は大きく増えて 20ms ほどで元に戻り、高い成分は控えめに増えて 3 倍ほど長く残っていた
constexpr float kBurstSplitHz = 1300.0f;          // 低い成分と高い成分の境目
constexpr float kBurstHighShare = 0.44f;           // 高い成分の増える量（低い成分に対する dB の比）
constexpr float kBurstSec[2] = { 0.025f, 0.059f }; // 失う時定数 [低い成分, 高い成分]

// ---- ピックが弦を押さえたまま止まっていた分（保持） ----
// 押す力の最大値に対する、押し始める前から弦をすでに押していた力の割合。押弦と開放弦で別。
// 弦を「押して変位させてから離す」と各倍音は 1/n²（三角形）、「叩く」と 1/n で、
// それまでの励振は「0 から押し始めてすぐ離す」ので叩く寄りだった。そのため実機より
// 2・3 倍音が強かった（基音に対して押弦 +6dB / +3dB、開放 +4dB / +8dB）。
// 実際にはピックが弦に当たってからしばらく押さえたまま、弦は三角形に引っぱられて止まっている。
// その分を「押し始める前から一定の力」として入れると 2・3 倍音が下がった（押弦 +4 / +3dB、開放 +2 / +5dB）。
constexpr float kPickHoldFretted = 0.7f;
constexpr float kPickHoldOpen = 0.5f;

// ---- 弾く強さ（ベロシティ）による違い ----
// 自分のストラトで同じ音を弱・中・強で弾いた録音（5 フレット、ブリッジ PU）では、
// 強く弾いても持続する音量はあまり増えず（弱→強で 6〜13dB）、弾いた直後のピークと高域が大きく増えた
// （ピーク 約 20dB、弾いた直後 40ms の 4kHz 付近は持続音量 1dB あたり +4.5dB）。
// 基準は ベロシティ 0.8（これまで実機に合わせてきた強さ）。この強さでは以前と同じ音になる。
constexpr float kVelocityRef = 0.8f;
// 音量は ベロシティ^1（以前は ^1.5。持続する音量の幅が実機より広かった）
constexpr float kVelocityGainExponent = 1.0f;
// ピックのローパスを、ベロシティ 1 あたり何オクターブ動かすか（以前の Brightness との合計とは別に足す）
constexpr float kVelocityToneOctaves = 6.0f;
// ピックのローパスだけでは、強く弾いたときの明るさが足りなかった。
// 標準で遮断周波数が 12kHz を超えていて、強く弾いて上げても 1〜8kHz はほとんど変わらないため。
// 録音 C（5F、ブリッジ PU）の弾いた直後 50ms では、中→強で 1〜16kHz が 10〜13dB、
// 中→弱で 1〜2kHz が −6dB、4〜8kHz が −18dB 変わっていた（ノイズではなく倍音として）。
// そこで励振に 1.5kHz より上を持ち上げる（下げる）シェルフをかけ、量をベロシティで変える。
// ベロシティ 0.8 では 0dB（以前と同じ音）。0.55 で −10dB（0.8 から 0.2 あたり −8dB）。
constexpr float kVelocityShelfHz = 1500.0f;
constexpr float kVelocityShelfSoftDb = 8.0f;  // ベロシティ 0.8 → 0.6 で
// 0.8 より強いときの量・境目・振れ幅は弦ごとに違うので、Guitar.cpp の kHardShelfDb などで決める。
// 強く弾いて増えた高域を、張力（音程の上がり）にどれだけ数えないか。1 でまったく数えない、0 で全部数える。
// 実機も強く弾くと中より音程が少しだけ余分に上がる（6 弦 +3 → +9 セント）ので、1 より少し小さくする。
constexpr float kHardTensionExponent = 0.7f;
// ピックの角度を、ベロシティ 1 あたり何ラジアン変えるか。弱く弾くほど横（指板と平行）に寄せる。
// 縦の振れ幅が大きいほどフレットに当たるので、弱い音はきれいなまま残る（実機の録音 C と同じ傾向）。
// ベロシティ 0.8 より強いときは角度を変えない。以前は強いほど縦に寄せていたが、ピックアップは縦の振動を
// 横の 2 倍拾うので低域が増えすぎ、しかもフレットに当たりすぎて 1 弦の持続音の低域が消えていた。
constexpr float kVelocityAngle = 2.0f;

float nextNoise(std::uint32_t& state)
{
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return static_cast<float>(state) * (2.0f / 4294967295.0f) - 1.0f;
}

} // namespace

// ============================================================================
// 分散オールパスの設計
//
// 硬さのある弦では n 倍音が n·f より少し高くなる:  f_n = n·f_ideal·√(1+B·n²)
// ループの条件「ω_n × (ループの位相遅延) = 2πn」から、
// n 倍音でのループ遅延は  τ(ω_n) = fs·n / f_n  [サンプル] であってほしい。
// 遅延線の長さ N は基音に合わせて後で決めるので、ここでは
// 「基音との遅延の差」の形が合うように係数 a を探す（最小二乗）。
// 探し方は黄金分割探索: 区間を黄金比で縮めていく、微分不要の 1 変数最小化。
// ============================================================================
double designDispersion(double f0, double B, double fs, int stages, double maxDelayAtF0)
{
    if (B <= 0.0 || stages <= 0)
        return 0.0;

    const double fIdeal = f0 / std::sqrt(1.0 + B);
    // 合わせ込む帯域。1 次オールパスの縦続では広い帯域を同時には合わせられないので、
    // 以前は 2.5kHz までだったが、それだと高い倍音の伸びが足りず、弾いた直後の
    // 「山と山のあいだの細かい振動」が出なかった。段数を 32 に増やして 6kHz まで合わせる。
    // （高音は最低でも 4.5 倍音までは含める）
    const double fLimit = std::min(0.4 * fs, std::max(6000.0, 4.5 * f0));

    // 合わせ込みに使う倍音を列挙
    constexpr int kMaxPartials = 120; // 低音弦 (82Hz) で 6kHz までなら約 73 倍音
    double w[kMaxPartials];
    double desired[kMaxPartials];
    int K = 0;
    for (int n = 1; n <= kMaxPartials; ++n) {
        const double fn = n * fIdeal * std::sqrt(1.0 + B * n * n);
        if (fn >= fLimit)
            break;
        w[K] = 2.0 * kPi * fn / fs;
        desired[K] = fs * n / fn;
        ++K;
    }
    if (K < 3)
        return 0.0;

    const double M = static_cast<double>(stages);
    auto delayAt = [&](double a, double omega) { return M * FirstOrderAllpass::phaseDelay(a, omega); };

    // 誤差関数: 各倍音について「基音との遅延差」の (実際 - 目標)² の合計
    auto error = [&](double a) {
        const double base = delayAt(a, w[0]);
        double e = 0.0;
        for (int k = 1; k < K; ++k) {
            const double diff = (delayAt(a, w[k]) - base) - (desired[k] - desired[0]);
            // ループ遅延の誤差 diff [サンプル] は、どの倍音でも「diff / 周期」の割合で
            // 周波数の誤差になる。低い倍音ほど聴感上重要なので 1/n で重みを付ける。
            const double n = static_cast<double>(k + 1);
            e += diff * diff / n;
        }
        return e;
    };

    // a を負に大きくするほど基音での遅延が増える。ループ長に収まる範囲に制限する。
    double lo = -0.95;
    double hi = 0.0;
    if (delayAt(0.0, w[0]) > maxDelayAtF0)
        return 0.0;
    if (delayAt(lo, w[0]) > maxDelayAtF0) {
        double tooMuch = lo, ok = 0.0;
        for (int i = 0; i < 40; ++i) { // 二分探索で境界を求める
            const double mid = 0.5 * (tooMuch + ok);
            (delayAt(mid, w[0]) > maxDelayAtF0 ? tooMuch : ok) = mid;
        }
        lo = ok;
    }

    // 黄金分割探索
    const double invPhi = (std::sqrt(5.0) - 1.0) / 2.0; // 0.618...
    double x1 = hi - invPhi * (hi - lo);
    double x2 = lo + invPhi * (hi - lo);
    double e1 = error(x1), e2 = error(x2);
    for (int i = 0; i < 40; ++i) {
        if (e1 < e2) { // 最小値は [lo, x2] にある
            hi = x2;
            x2 = x1;
            e2 = e1;
            x1 = hi - invPhi * (hi - lo);
            e1 = error(x1);
        } else { // 最小値は [x1, hi] にある
            lo = x1;
            x1 = x2;
            e1 = e2;
            x2 = lo + invPhi * (hi - lo);
            e2 = error(x2);
        }
    }
    return 0.5 * (lo + hi);
}

// ============================================================================

void GuitarString::Polarization::resetState()
{
    delay.clear();
    for (auto& ap : dispersion)
        ap.reset();
    loss.reset();
    supportX.clear();
    supportY.clear();
    for (auto* line : { &toNut, &toBridge, &beyond })
        line->clear();
    for (auto* f : { &finger1, &finger2 })
        f->x1 = f->y1 = 0.0f;
    hfX1 = hfX2 = 0.0f;
    dsX1 = dsX2 = dsY1 = dsY2 = 0.0f;
}

void GuitarString::Polarization::scaleState(float k)
{
    // 線形なシステムなので、状態（遅延線とフィルタの内部値）を全部 k 倍すれば、
    // この先の振動もそのまま k 倍になる
    delay.scale(k);
    for (auto& ap : dispersion) {
        ap.x1 *= k;
        ap.y1 *= k;
    }
    loss.x1 *= k;
    loss.y1 *= k;
    supportX.scale(k);
    supportY.scale(k);
    if (fingersOn) {
        for (auto* line : { &toNut, &toBridge, &beyond })
            line->scale(k);
        for (auto* f : { &finger1, &finger2 }) {
            f->x1 *= k;
            f->y1 *= k;
        }
    }
    hfX1 *= k;
    dsX1 *= k; dsX2 *= k; dsY1 *= k; dsY2 *= k;
    hfX2 *= k;
}

void GuitarString::prepare(double sampleRate, float lowestFrequencyHz)
{
    sampleRate_ = sampleRate;
    // 最低音をさらに少し下げても（将来のアーム・ダウンチューニング）収まるよう余裕を持たせる
    const auto maxPeriod = static_cast<std::size_t>(sampleRate / lowestFrequencyHz) + 16;
    for (auto& pol : pol_) {
        pol.delay.allocate(maxPeriod);
        pol.supportX.allocate(maxPeriod);
        pol.supportY.allocate(maxPeriod);
        for (auto* line : { &pol.toNut, &pol.toBridge, &pol.beyond })
            line->allocate(maxPeriod);
        pol.coefSmooth = static_cast<float>(1.0 - std::exp(-1.0 / (0.002 * sampleRate))); // 時定数 2ms
    }
    heard_.allocate(maxPeriod);
    shadowHeard_.allocate(maxPeriod);
    shadow_ = pol_[0]; // 複製先も同じ大きさで確保しておく（鳴っている最中に確保しないように）
    maxLoopDelay_ = static_cast<float>(maxPeriod) - 8.0f;
    // めり込みは 1 サンプルごとに (1 - 硬さ) 倍になるので、サンプルレートが違っても同じ速さで戻るように換算する
    contactStiffness_ = static_cast<float>(1.0 - std::pow(1.0 - kContactStiffness, 44100.0 / sampleRate));
    powerSmooth_ = static_cast<float>(1.0 - std::exp(-1.0 / (kMakeupSec * sampleRate)));
    heardCoef_ = static_cast<float>(1.0 - std::exp(-2.0 * kPi * kHeardHz / sampleRate));
    contactLeak_ = static_cast<float>(std::exp(-2.0 * kPi * 5.0 / sampleRate)); // 5Hz 以下を逃がす積分
    history_.allocate(maxPeriod + 4);
    // 押す時間（最大 10ms）と擦れ（4τ = 12ms）の分も
    excitation_.assign(maxPeriod + static_cast<std::size_t>((0.01 + 4.0 * kWoundScrapeTau) * sampleRate), 0.0f);
    holdPart_.assign(excitation_.size(), 0.0f);
    scrape_.assign(static_cast<std::size_t>(4.0 * kWoundScrapeTau * sampleRate) + 1, 0.0f);
    // 実時間処理中に確保しないよう、ここで最大の長さを取っておく
    muteTick_.assign(static_cast<std::size_t>(kMuteTickSec * sampleRate) + 1, 0.0f);
    muteThump_.assign(static_cast<std::size_t>(kMuteThumpSec * sampleRate) + 1, 0.0f);
    envelopeDecay_ = std::exp(-1.0f / (0.05f * static_cast<float>(sampleRate)));
    reset();
}

void GuitarString::reset()
{
    for (auto& pol : pol_)
        pol.resetState();
    history_.clear();
    heard_.clear();
    excitationPos_ = excitationLength_ = 0;
    muteTickPos_ = muteTickLength_ = 0;
    muteThumpPos_ = muteThumpLength_ = 0;
    thump_ = 0.0f;
    scrapeAmp_ = scrapeAmpTarget_ = scrapeLow_ = scrapeBand_ = 0.0f;
    shadowOn_ = false;
    contactMakeup_ = makeupBase_ = 1.0f;
    power_ = shadowPower_ = heardLp_ = shadowLp_ = 0.0f;
    touchActive_ = false;
    for (auto& pol : pol_)
        pol.touchM = 0;
    envelope_ = 0.0f;
    meanSquare_ = 0.0f;
    lastVertical_ = 0.0f;
    bridgeIn_ = 0.0f;
    bridgeEnv_ = 0.0f;
    active_ = false;
}

void GuitarString::wakeFree(float frequencyHz, float inharmonicity)
{
    if (active_)
        return;
    // reset() 済みなので、遅延線やフィルタの中身は 0。音程と損失だけ開放弦に合わせる
    released_ = false;
    touchActive_ = false;
    for (auto& pol : pol_)
        pol.touchM = 0;
    supportScale_ = 1.0f;
    pol_[0].t60Scale = 1.0f;
    pol_[1].t60Scale = kHorizontalT60Scale;
    setFret(frequencyHz, inharmonicity);
    updatePitch(true);
    controlCounter_ = kControlInterval;
    active_ = true;
    envelope_ = 0.0f;
    bridgeEnv_ = std::abs(bridgeIn_);
}

void GuitarString::configureLoss(Polarization& pol, bool immediate)
{
    const double fs = sampleRate_;
    const double f = frequency_ + pol.detuneHz;
    const double w0 = 2.0 * kPi * f / fs;

    // ---- 減衰時間（T60）を決める ----
    // 実機（ストラト開放弦、ネック PU で減衰しきるまで）の測定では、減衰の速さ 1/T60 は
    // 弦の太さによらず、ほぼ周波数だけで決まっていた:
    //     1/T60(f) ≈ 1/T_sus + k · f^0.7
    // そこで「低域の T60（Sustain）」と「4kHz の T60（Damping）」の 2 つからこのカーブを決め、
    // 基音・中域・4kHz の 3 点でループの減衰フィルタを合わせる。
    // Sustain = 6 弦開放の基音 (82.41Hz) の T60、Damping から決まる値 = 4kHz の T60。
    const double fs4k = std::min(4000.0, 0.4 * fs);
    const double r82 = 1.0 / (decay_.sustainT60 * pol.t60Scale);
    const double r4k = std::max(r82, 1.0 / (decay_.sustainT60 * decay_.highFreqRatio * pol.t60Scale));
    const double p82 = std::pow(82.41, 0.7);
    auto rate = [&](double hz) { // 減衰の速さ 1/T60 [1/秒]
        const double curve = std::max(0.5 * r82, r82 + (r4k - r82) * (std::pow(hz, 0.7) - p82) / (std::pow(fs4k, 0.7) - p82));
        // 低音の基音だけはさらにゆっくり減る（下の kLowFreqRateScale の説明）。82Hz で ×0.6、200Hz より上は ×1
        const double t = std::clamp((hz - 82.41) / (kLowFreqKneeHz - 82.41), 0.0, 1.0);
        return curve * (kLowFreqRateScale + (1.0 - kLowFreqRateScale) * t);
    };

    // ---- 巻弦の高域: 3 タップ FIR で上乗せ ----
    // 巻弦（6〜4 弦）は、弾いた直後に測ると 5kHz より上がずっと速く消えていた
    // （5・4 弦の T60: 5.5kHz 約 1.1 秒、7.7kHz 約 0.6 秒。上のカーブだけだと 2〜3 秒残っていた）。
    // 以前ネック 6 弦の長い減衰から「2.4kHz より上は 2.5〜3.5 秒」としていたのは、ノイズの床に埋もれた後の値だった。
    // 1 次の損失フィルタでは 5kHz から急に曲がる形を作れない（無理に合わせると中域まで速く消えた）ので、
    // 高域だけを削る FIR を別に入れる。1 周あたりの削る量 = 足したい減衰の速さ / 1 秒あたりの周回数。
    pol.hfH = 0.0f;
    const bool vertical = (&pol == &pol_[0]);
    const bool fretted = fretted_.extraRate > 0.0f;
    // 押弦したときは、代わりに「指とフレットでの 1 周あたりの高域の損失」を使う（下）。
    if (fretted) {
        // 実機の押弦の 1.5〜4kHz の倍音は、弾いた直後 1 秒で測ると、太めの弦（5・4・3 弦、12F の 6 弦）で
        // モデルより 1 周あたり 0.03〜0.1dB 余分に失われていた（細い 2・1 弦はほぼ 0）。
        // 1 周ごとに失う量なので、周回の多い高いフレットほど 1 秒あたりは速く消える
        // （12F の 4 弦では 1kHz より上の倍音が 0.3 秒ほどで消えた）。
        // 太く硬い弦が押さえた指のそばで曲げられるときに、高域が吸われると考えられる。
        // この損失は縦の振動（指板へ向かう向き = 指で押さえている向き）だけにかける。
        // 横の振動にもかけると、弾いてから 2〜3 秒後の 2〜4kHz が実機より 10〜20dB 早く消えた。
        if (vertical) {
            const double w = 2.0 * kPi * 2500.0 / fs;
            const double h = (1.0 - std::pow(10.0, -fretted_.highDbPerPass / 20.0)) / (2.0 * (1.0 - std::cos(w)));
            pol.hfH = static_cast<float>(std::clamp(h, 0.0, 0.2));
        } else if (fretted_.horizontalHighDbPerPass > 0.0f) {
            // プレーン弦の横の振動は、8kHz 付近だけを 1 周ごとに少し削る（Guitar.cpp の kFrettedHorizontalHighDb の説明）。
            // 同じ 3 タップ FIR なので、削る量は周波数の 2 乗くらいで増え、2kHz では 8kHz の 1/15 ほどしか効かない。
            const double w8 = 2.0 * kPi * std::min(8000.0, 0.4 * fs) / fs;
            const double h = (1.0 - std::pow(10.0, -fretted_.horizontalHighDbPerPass / 20.0)) / (2.0 * (1.0 - std::cos(w8)));
            pol.hfH = static_cast<float>(std::clamp(h, 0.0, 0.2));
        }
    } else if (decay_.woundHighLoss > 0.0f) {
        const double extra = decay_.woundHighLoss * r4k * 3.0; // Damping 標準（4kHz の T60 ≈ 3 秒）で 1 倍
        const double lossDb = 60.0 * extra / f;                 // 8kHz での 1 周あたりの減衰 [dB]
        const double w8 = 2.0 * kPi * std::min(8000.0, 0.4 * fs) / fs;
        const double h = (1.0 - std::pow(10.0, -lossDb / 20.0)) / (2.0 * (1.0 - std::cos(w8)));
        pol.hfH = static_cast<float>(std::clamp(h, 0.0, 0.2));
    }
    // ---- 押弦: 指とフレットでの損失 ----
    // 実機の押弦（5・7・12 フレット）は、同じ周波数の開放弦より速く消えていた。
    // 帯域ごとに比べると、減衰の速さ 1/T60 に「どの周波数でもほぼ同じ量（約 0.05/秒）」を足した形だった
    //   例: 120Hz  開放のカーブ 31 秒 → 押弦 13 秒、480Hz  12.8 → 8.5 秒、3.8kHz  3.1 → 2.4〜3.4 秒
    // どの倍音にも同じ量を足すのは、ループの音量を 1 周ごとに一定の割合で下げるのと同じなので、
    // 損失フィルタの形はくずれない（一部の帯域だけに足すと、フィルタの形に引っ張られて他の帯域までずれた）。
    //
    // さらに中域より上は「二段階」で減っていた（倍音ごとに、速く消える成分 + ゆっくり残る成分 に分けて測った。
    // ブリッジ PU の巻弦の例）:
    //   帯域          速い成分   遅い成分   遅い成分の強さ（速い成分に対して）
    //   400-800Hz     28dB/秒    12dB/秒    -13dB
    //   800-1600Hz    47dB/秒    15dB/秒    -21dB
    //   1.6-3.2kHz    63dB/秒    15dB/秒    -26dB
    // 弾いた直後は速い成分が聞こえ、0.3〜0.5 秒たつとゆっくりの成分に入れ替わる。
    // 速い方を縦（指で押さえている向きなので、指とフレットに強く吸われる）、遅い方を横の振動とした。
    // 遅い成分が高域ほど弱いのは、横に入る励振をローパスに通して作る（pluck の中）。
    const double midRate = fretted ? (vertical ? fretted_.verticalMidRate : fretted_.horizontalMidRate) : 0.0;
    const double midCorner = vertical ? fretted_.verticalMidCornerHz : fretted_.horizontalMidCornerHz;
    auto rateFretted = [&](double hz) {
        // 700Hz より下ではほとんど 0、上ではほぼ一定になる急な肩の形（x^6 / (1 + x^6)）
        const double x = std::pow(hz / midCorner, 6.0);
        return rate(hz) + fretted_.extraRate + midRate * x / (1.0 + x);
    };
    double t60Low = 1.0 / rateFretted(f);   // この弦の基音の T60
    double t60High = 1.0 / rate(fs4k);
    bool fixedCurve = false; // 鍵盤を離した後は 2 点（低域・高域）だけで決める

    // パームミュート: 通常の値とミュート時の値を「対数的に」混ぜる（効き方が自然になる）
    if (palmMute_ > 0.0f) {
        const double m = palmMute_;
        t60Low = std::pow(t60Low, 1.0 - m) * std::pow(static_cast<double>(kPalmMuteT60), m);
        t60High = std::pow(t60High, 1.0 - m) * std::pow(static_cast<double>(kPalmMuteT60High), m);
        t60High = std::min(t60High, t60Low);
    }
    if (released_ && touchActive_) {
        t60Low = std::min(t60Low, static_cast<double>(kTouchReleaseT60));
        t60High = std::min(t60High, static_cast<double>(kTouchReleaseT60High));
        fixedCurve = true;
    } else if (released_) {
        t60Low = std::min(t60Low, static_cast<double>(kReleaseT60));
        t60High = std::min(t60High, static_cast<double>(kReleaseT60High));
        fixedCurve = true;
    }

    // 高域側の基準周波数（4kHz、ただし基音より十分上かつナイキスト未満）
    double w1 = 2.0 * kPi * fs4k / fs;
    if (w1 < 1.5 * w0)
        w1 = std::min(2.0 * w0, 0.9 * kPi);

    // T60 秒で -60dB → 1 周 (1/f 秒) あたりの倍率は 10^(-3 / (f·T60))
    auto perPeriod = [&](double t60) { return std::pow(10.0, -3.0 / (f * t60)); };
    LossFilter::Coefficients c;
    const double fw1 = w1 * fs / (2.0 * kPi);
    if (dead_) {
        // 鍵盤を離しても指はもう触れているので、released_ かどうかでは変わらない。
        // 速さ [dB/ms] × 1 周の時間 [ms] = 1 周で失う量 [dB]。基音・中域・高域の 3 点でこの量に合わせる。
        // 高いフレットでは基音が中域の点に近づくので、上の 2 点を基音の 2 倍・4 倍までずらす
        const double fMid = std::max(kDeadRateHz, 2.0 * f);
        const double fHigh = std::max(kDeadHighHz, 2.0 * fMid);
        auto deadGain = [&](double hz) {
            const double lossDb = kDeadRate * std::pow(hz / kDeadRateHz, kDeadRatePower) * 1000.0 / f;
            return std::pow(10.0, -lossDb / 20.0);
        };
        const double w[3] { w0, 2.0 * kPi * fMid / fs, 2.0 * kPi * fHigh / fs };
        const double g[3] { deadGain(f), deadGain(fMid), deadGain(fHigh) };
        c = LossFilter::design(w, g);
    } else if (fixedCurve || fw1 <= 2.0 * f) {
        c = LossFilter::design2(w0, perPeriod(t60Low), w1, perPeriod(t60High));
    } else {
        // 基音・中間（対数で真ん中）・4kHz の 3 点で、上の rate() のカーブに合わせる。
        // 巻弦の FIR の分は差し引かず、上乗せする（差し引こうとすると、このフィルタが高域を持ち上げる形になり、
        // かえって 1〜2kHz が長く残った）。FIR は 4kHz 以下ではほとんど効かないので、ずれは小さい。
        // 押弦の中域の肩を合わせるときは、中間点を 1.2kHz 以上にする（低い倍音まで速く消えるのを抑える）
        const double fMid = std::max(std::sqrt(f * fw1), fretted ? kFrettedMidFitHz : 0.0);
        const double w[3] { w0, 2.0 * kPi * fMid / fs, w1 };
        // 開放弦は、弦ごとの実測の補正をかける（kOpenRateScale の説明）
        const bool openCorr = !fretted && profile_ >= 0 && profile_ < 6;
        const double kLow = openCorr ? kOpenRateScale[profile_][0] : 1.0;
        const double kMid = openCorr ? kOpenRateScale[profile_][1] : 1.0;
        double t60[3] { 1.0 / (kLow * rateFretted(f)), 1.0 / (kMid * rateFretted(fMid)), 1.0 / rateFretted(fw1) };
        if (palmMute_ > 0.0f) {
            // パームミュートは 3 点それぞれに混ぜる。以前は少しでもミュートすると 2 点だけの形に切り替えていたので、
            // 押弦の中域の速い減衰が消えて、浅いミュートのほうがミュートなしより長く（0.5 秒後で、4 弦 2F は 5dB 大きく）残った。
            // いっぱいにミュートしたときの中間点は、2 点で決めたフィルタがそこで持つ値 → 最大の効き方は以前と同じ
            const auto full = LossFilter::design2(w0, perPeriod(kPalmMuteT60), w1, perPeriod(kPalmMuteT60High));
            const double mute[3] { kPalmMuteT60, -3.0 / (f * std::log10(LossFilter::magnitude(full, w[1]))), kPalmMuteT60High };
            for (int i = 0; i < 3; ++i)
                t60[i] = std::pow(t60[i], 1.0 - palmMute_) * std::pow(mute[i], static_cast<double>(palmMute_));
        }
        const double g[3] { perPeriod(t60[0]), perPeriod(t60[1]), perPeriod(t60[2]) };
        c = LossFilter::design(w, g);
    }
    // ---- 開放弦のデッドスポット（GuitarString.h の kDeadSpot の説明）----
    // 減衰の速さを中心で kDeadSpotRate [1/秒] 増やす = 1 周あたり 60·rate/f [dB] だけ下げるピーキングフィルタ。
    // ゲインが 1 にとても近いので、位相のずれ（音程への影響）は無視できる。
    pol.useDeadSpot = !fretted && !fixedCurve && !dead_;
    if (pol.useDeadSpot) {
        const double dB = -60.0 * kDeadSpotRate * (1.0 - palmMute_) / f; // ミュートするほど目立たなくなる
        const double A = std::pow(10.0, dB / 40.0);
        const double wc = 2.0 * kPi * kDeadSpotHz / fs;
        const double alpha = std::sin(wc) / (2.0 * kDeadSpotQ);
        const double cs = std::cos(wc);
        const double a0 = 1.0 + alpha / A;
        pol.dsB0 = static_cast<float>((1.0 + alpha * A) / a0);
        pol.dsB1 = static_cast<float>(-2.0 * cs / a0);
        pol.dsB2 = static_cast<float>((1.0 - alpha * A) / a0);
        pol.dsA1 = static_cast<float>(-2.0 * cs / a0);
        pol.dsA2 = static_cast<float>((1.0 - alpha / A) / a0);
    }
    pol.lossTarget = c;
    if (immediate) { // 新しい音を弾いたとき（フレットが変わったとき）は、すぐに切り替える
        pol.loss.b0 = static_cast<float>(c.b0);
        pol.loss.b1 = static_cast<float>(c.b1);
        pol.loss.a = static_cast<float>(c.a);
    }
}

void GuitarString::designSupport()
{
    // ---- 縦と横の音程の差を、倍音ごとに決める ----
    // ループに位相 φ(ω) を足すと、その周波数の振動は Δf = f0·φ/(2π) だけ上がる
    // （1 周の位相が 2π の整数倍になる周波数が鳴るので）。
    // 支え方フィルタの位相は K サンプルの遅れ + 2 Σ c_j sin(k_j ω)。K の分は updatePitch で遅延線から差し引くので、
    // 残りの 2 Σ c_j sin(k_j ω_n) が n 倍音を Δf_n = (f0/π) Σ c_j sin(k_j ω_n) だけずらす。
    auto& h = pol_[1]; // 横の振動だけに入れる
    const double fs = sampleRate_;
    const double f0 = frequency_;
    const double B = inharmonicity_;
    const double w0 = 2.0 * kPi * f0 / fs;
    const bool fretted = fretted_.extraRate > 0.0f;
    const double scale = (fretted ? kFrettedSplitScale : 1.0) * supportScale_;

    // 使える遅れ: ベンドで最大 3 半音上げても遅延線が残る範囲（分散フィルタと損失フィルタの分を除く）
    const double period = fs / f0;
    const double dispersionDelay = dispersionStages_ * FirstOrderAllpass::phaseDelay(dispersionA_, w0);
    const int budget = std::clamp(static_cast<int>(period / kMaxBendUpRatio - dispersionDelay - 10.0), 0,
                                  static_cast<int>(h.supportX.capacity()) - 1);

    h.supportCount = pol_[0].supportCount = 0;
    h.supportOrder = pol_[0].supportOrder = 0;
    if (budget < 2) {
        pol_[0].detuneHz = pol_[1].detuneHz = 0.0f;
        return;
    }

    // 目標: 周波数 f での差 [Hz]。表の点の間は対数周波数で直線補間、表より下は最初の値、表より上は全体の傾向
    auto trend = [](double f) {
        return std::sqrt(kSupportFloorHz * kSupportFloorHz + kSupportHzAt1k * kSupportHzAt1k * f / 1000.0);
    };
    auto targetHz = [&](double f) {
        if (profile_ < 0 || profile_ >= 6)
            return trend(f);
        const auto& p = kSupportProfile[profile_];
        int last = 0;
        while (last + 1 < kSupportPoints && p[last + 1].hz > 0.0f)
            ++last;
        auto at = [&](int i) { return std::min(static_cast<double>(p[i].splitHz), kSupportMaxSplitHz); };
        if (f <= p[0].hz)
            return at(0);
        if (f >= p[last].hz) {
            // 表の最後の点から全体の傾向へ、1 オクターブかけて移る
            const double t = std::min(1.0, std::log2(f / p[last].hz));
            return (1.0 - t) * at(last) + t * trend(f);
        }
        int i = 0;
        while (p[i + 1].hz < f)
            ++i;
        const double t = std::log(f / p[i].hz) / std::log(static_cast<double>(p[i + 1].hz) / p[i].hz);
        return (1.0 - t) * at(i) + t * at(i + 1);
    };

    // タップは k₁ の倍数 k = m·k₁（m = 1, 2, …）。sin(m·k₁·ω) の並びは 0 < ω < π/k₁ の範囲のフーリエ正弦級数なので、
    // その範囲（k₁ を fs / (2·3.3kHz) にすると 0〜3.3kHz）の好きな形を作れる。
    // 細かさは 3.3kHz / タップ数 くらい。遅延線（budget）が長い低音弦ほど細かく合わせられる。
    // 係数は、いま鳴らす音の倍音での Σ c_m sin(m·k₁·ω_n) = π·Δf_n / f0 を最小二乗で解いて決める。
    const int k1 = std::max(1, static_cast<int>(std::lround(fs / (2.0 * kSupportFitMaxHz * 1.1))));
    const int T = std::min(kMaxSupportFitTaps, budget / k1);
    if (T < 1) {
        pol_[0].detuneHz = pol_[1].detuneHz = 0.0f;
        return;
    }
    double d[kMaxSupportFitTaps] {};
    {
        double ata[kMaxSupportFitTaps][kMaxSupportFitTaps + 1] {}; // 正規方程式（右端の列が右辺）
        for (int n = 1; n <= 64; ++n) {
            const double fn = n * f0 * std::sqrt(1.0 + B * n * n);
            if (fn > std::min(kSupportFitMaxHz, 0.4 * fs) && n > 1)
                break;
            const double target = kPi * scale * targetHz(fn) / f0;
            const double wn = 2.0 * kPi * fn / fs;
            for (int a = 0; a < T; ++a) {
                const double sa = std::sin((a + 1) * k1 * wn);
                for (int b = 0; b < T; ++b)
                    ata[a][b] += sa * std::sin((b + 1) * k1 * wn);
                ata[a][T] += sa * target;
            }
        }
        double trace = 0.0;
        for (int a = 0; a < T; ++a)
            trace += ata[a][a];
        for (int a = 0; a < T; ++a)
            ata[a][a] += 1e-3 * trace / T; // 倍音よりタップが多いとき（高い音）でも解が暴れないように
        // ガウスの消去法（行列は対称・正定値なので、ピボット選択なしで解ける）
        for (int a = 0; a < T; ++a) {
            for (int b = a + 1; b < T; ++b) {
                const double m = ata[b][a] / ata[a][a];
                for (int k = a; k <= T; ++k)
                    ata[b][k] -= m * ata[a][k];
            }
        }
        for (int a = T - 1; a >= 0; --a) {
            double v = ata[a][T];
            for (int b = a + 1; b < T; ++b)
                v -= ata[a][b] * d[b];
            d[a] = v / ata[a][a];
        }
    }

    // タップをまとめる。分母 D(z) が安定（最小位相）であるよう、係数の絶対値の和を 0.5 未満にする
    double sumAbs = 0.0;
    for (int a = 0; a < T; ++a)
        sumAbs += std::abs(d[a]);
    const double limit = sumAbs > 0.5 ? 0.5 / sumAbs : 1.0;
    for (int a = 0; a < T; ++a) {
        h.supportTap[h.supportCount] = (a + 1) * k1;
        h.supportCoef[h.supportCount] = static_cast<float>(d[a] * limit);
        ++h.supportCount;
    }
    for (int j = 0; j < h.supportCount; ++j)
        h.supportOrder = std::max(h.supportOrder, h.supportTap[j]);

    // 縦には入れない。縦のループにはフレットへの当たり（applyFretContacts）があり、遅延線の長さが要るため
    // （縦にも入れると遅延線が短くなり、当たりの位置がフィルタの中に入って働かなくなった）。

    // 基音での横のずれ Δf_1（正確な位相から求める）
    std::complex<double> num = std::polar(1.0, -h.supportOrder * w0), den = 1.0;
    for (int j = 0; j < h.supportCount; ++j) {
        num += static_cast<double>(h.supportCoef[j]) * std::polar(1.0, -(h.supportOrder - h.supportTap[j]) * w0);
        den += static_cast<double>(h.supportCoef[j]) * std::polar(1.0, -h.supportTap[j] * w0);
    }
    const double phase = std::remainder(std::arg(num / den) + h.supportOrder * w0, 2.0 * kPi);
    const double shift1 = f0 * phase / (2.0 * kPi);
    // ピックアップに入る重み（縦 cos35° × 1、横 sin35° × 0.5）で平均した基音の音程が目標に来るよう、
    // 縦と横の両方を 0.26·Δf_1 だけ下げる（n 倍音では n 倍下がる）。横はさらにフィルタの分だけ上にずれる。
    pol_[0].detuneHz = pol_[1].detuneHz = static_cast<float>(-0.26 * shift1);
}

void GuitarString::updatePitch(bool immediate)
{
    // ---- 張力変化（tension modulation）----
    // 弦が大きく振れると弦が伸びて張力が上がり、音程が上がる。
    // 伸びは弦の傾きの二乗平均に比例し、傾き = 速度 / 波の速さ なので、
    // ループを回っている波の二乗平均で表せる（弦ごとの物理定数は係数に含めてある）。
    const float tension = tensionCoefficient_ * tensionShare_ * meanSquare_;
    currentRatio_ = std::exp2(pitchOffsetCents_ / 1200.0f) * (1.0f + tension);

    const double fs = sampleRate_;
    for (auto& pol : pol_) {
        const double f = (frequency_ + pol.detuneHz) * currentRatio_;
        const double w = 2.0 * kPi * f / fs;
        // ループ 1 周 = 周期。フィルタの遅れ（現在の周波数での値）を引いた残りを遅延線で作る
        const double filterDelay = dispersionStages_ * FirstOrderAllpass::phaseDelay(dispersionA_, w)
                                 + LossFilter::phaseDelay(pol.lossTarget, w)
                                 + 1.0  // 巻弦の高域 FIR（左右対称の 3 タップ = ちょうど 1 サンプル）
                                 + pol.supportOrder; // 支え方フィルタは K サンプルぶんだけ差し引く（残りの位相が音程のずれになる）
        const auto target = static_cast<float>(std::clamp(fs / f - filterDelay, 5.0, static_cast<double>(maxLoopDelay_)));
        if (immediate) {
            pol.loopDelay = target;
            pol.loopDelayStep = 0.0f;
        } else {
            pol.loopDelayStep = (target - pol.loopDelay) / static_cast<float>(kControlInterval);
        }
    }
    currentPeriod_ = static_cast<float>(fs / (frequency_ * currentRatio_));
    if (touchActive_ && pitchOffsetCents_ != 0.0f)
        placeTouch(); // 触れている間に音程が動いたら、節に合わせ直す
}

void GuitarString::placeFingers()
{
    const double period = sampleRate_ / frequency_;
    // 指示された位置からナットまでの往復。開放弦の周期との差がちょうどそれになる
    const double beyond = dead_ && openHz_ > 0.0f ? sampleRate_ / openHz_ - period : 0.0;
    const bool on = beyond >= 2.0;
    const double between = period * (std::exp2(kFingerSpreadSemitones / 12.0) - 1.0); // 2 本の指の間の往復
    const bool two = beyond - between >= 2.0; // 3F より下では、2 本目の指はナットの外に出る

    // W(s) = s / ((1 + R)s + K) を双一次変換（s → c·(1 - z^-1)/(1 + z^-1)）
    const double c = 2.0 * sampleRate_;
    const double top = (1.0 + kFingerResistance / impedance_) * c;
    const double k = 2.0 * kPi * kFingerSpringHz / impedance_;
    for (auto& pol : pol_) {
        if (on && !pol.fingersOn) { // 前に使ったときの波が残っていると雑音になる
            for (auto* line : { &pol.toNut, &pol.toBridge, &pol.beyond })
                line->clear();
            for (auto* f : { &pol.finger1, &pol.finger2 })
                f->x1 = f->y1 = 0.0f;
        }
        pol.fingersOn = on;
        if (!on)
            continue;
        pol.fingerGap = two ? std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(0.5 * between))) : 0;
        pol.nutTrip = static_cast<std::size_t>(std::max(1L, std::lround(beyond - 2.0 * static_cast<double>(pol.fingerGap))));
        for (auto* f : { &pol.finger1, &pol.finger2 }) {
            f->b = static_cast<float>(c / (top + k));
            f->a = static_cast<float>((k - top) / (top + k));
        }
    }
}

void GuitarString::setFret(float frequencyHz, float inharmonicity, bool immediateLoss)
{
    shadowOn_ = false; // ループを設計し直すので、複製は次に当たったときに取り直す（音量の埋め合わせは保つ）
    frequency_ = frequencyHz;
    inharmonicity_ = inharmonicity;
    const double period = sampleRate_ / frequencyHz;
    // 分散部に使ってよい遅延: ベンドで最大 3 半音上げても、遅延線（最低 5 サンプル）が残る範囲
    // 残りの 9 = 遅延線の最低 5（9 次補間）+ 補間の余裕 + 高域 FIR の 1
    const double maxDispersionDelay = period / kMaxBendUpRatio - 9.0;
    // オールパス 1 段は必ず 1 サンプル以上遅れるので、段数そのものも周期に収まる数に減らす。
    // 1.5 で割るのは、1 段あたり 0.5 サンプルぶん、分散を作る（a を負にする）余地を残すため。
    // 6 弦〜1 弦の 12F (659Hz) までは 32 段のまま、22F の 1 弦 (1175Hz) で 15 段ほど。
    const int stages = std::clamp(static_cast<int>(maxDispersionDelay / 1.5), 0, kDispersionStages);
    dispersionA_ = static_cast<float>(designDispersion(frequencyHz, inharmonicity, sampleRate_, stages, maxDispersionDelay));
    for (auto& pol : pol_) {
        // 新しく使い始める段は、前に使っていたときの値が残っていると雑音になるので 0 にする
        for (int i = pol.dispersionStages; i < stages; ++i)
            pol.dispersion[static_cast<std::size_t>(i)].reset();
        pol.dispersionStages = stages;
        for (auto& ap : pol.dispersion)
            ap.a = dispersionA_;
    }
    dispersionStages_ = stages;
    placeFingers();
    designSupport(); // 縦と横の音程（detuneHz）も決まるので、損失の設計より先に
    for (auto& pol : pol_)
        configureLoss(pol, immediateLoss);
    meanSquareCoeff_ = static_cast<float>(1.0 / std::max(period, 1.0)); // 約 1 周期で平均
}

void GuitarString::buildExcitation(float period, const PluckParams& p)
{
    const auto fs = static_cast<float>(sampleRate_);

    // ---- ピックが弦を押す力 F(t) から、弦に入る速度の波を作る ----
    // 弦の 1 点を力 F で押すと、その点から両側へ速度 F/(2Z) の波が出る（Z は弦のインピーダンス）。
    // ブリッジ側へ出た波は反転して戻り、M = 位置 × 周期 だけ遅れてもう一方の波を追いかける。
    // ループ 1 本のモデルでは、この 2 つをまとめて  e(t) = F(t) - F(t - M)  として入れる。
    //
    // 実機の波形を拡大すると、音が出る直前の約 1.5ms、ピックが弦を押してじわっと立ち上がり、
    // ピックの縁から外れた瞬間に鋭く折り返していた。
    //   - 力はだんだん強くなり（押すほど弦が反発する）、外れた瞬間に一気に 0 になる
    //   - 押している時間は 6 弦の 1 周期（12ms）よりずっと短い。そのため離した瞬間の弦は
    //     きれいな三角形になっておらず、最初の 10ms ほどはまだ音が育ちきっていない（実機もそうだった）
    //   - 「一気に 0」の角が高域を作る。以前は「三角形から一瞬で離す」矩形に、別にインパルスを足して
    //     高域を補っていたが、それが鋭すぎる針（と、その反射）になっていた
    // pushSec = 0 は「ゆっくり押してから離す」（= きれいな三角形から離す、矩形の励振）。
    const float position = std::clamp(p.pluckPosition * (1.0f + p.jitter * p.timingJitter * kPositionJitter * nextNoise(rng_)), 0.02f, 0.5f);
    const auto M = std::max<std::size_t>(1, static_cast<std::size_t>(position * period + 0.5f));
    const float pushSec = p.pushSec * (1.0f + p.jitter * p.timingJitter * kPushJitter * nextNoise(rng_)); // 毎回少しばらつく
    const auto push = static_cast<std::size_t>(std::max(0.0f, pushSec * fs));
    const std::size_t tail = static_cast<std::size_t>(0.001f * fs); // ローパスの余韻
    const std::size_t pre = push; // 押し始めから離すまで
    // 押し始める前から押さえていた力（kPickHoldFretted の説明）。離す山がある＝押弦
    const bool fretted = p.releaseSnap > 0.0f;
    const float hold = push > 0 ? (fretted ? kPickHoldFretted : kPickHoldOpen) : 0.0f;
    // ゆっくり押した場合は以前と同じく 1 周期分（その中で平均を引く）
    // 擦れ（kWoundScrapeAmp の説明）。離す山がある（＝押弦の）巻弦だけ
    const bool scrape = p.releaseSnap > 0.0f && decay_.woundHighLoss > 0.0f;
    const std::size_t scrapeLen = scrape ? std::min(static_cast<std::size_t>(4.0f * kWoundScrapeTau * fs), scrape_.size()) : 0;
    {
        // 白色ノイズのままだと 8〜12kHz が出すぎた（弾いた瞬間のネック PU で実機より +5dB）。
        // 実機の擦れは 2〜8kHz なので、1 次ローパスを 2 回かけてから使う
        const float a = 1.0f - std::exp(-2.0f * static_cast<float>(kPi) * kWoundScrapeLpHz / fs);
        float lp1 = 0.0f, lp2 = 0.0f;
        std::uint32_t fixed = 0x2545F491u; // 毎回同じ波形になる種
        for (std::size_t k = 0; k < scrapeLen; ++k) {
            const float noise = nextNoise(fixed) + p.jitter * kScrapeJitter * nextNoise(rng_);
            lp1 += a * (noise - lp1);
            lp2 += a * (lp1 - lp2);
            scrape_[k] = kWoundScrapeAmp * std::exp(-static_cast<float>(k) / (kWoundScrapeTau * fs)) * lp2;
        }
    }
    excitationLength_ = std::min(push > 0 ? pre + scrapeLen + M + tail : static_cast<std::size_t>(period + 0.5f), excitation_.size());
    // 保持があるときは、離してから少なくとも 1 周期分を取る。平均を引く範囲が 1 周期より短いと、
    // 保持の分（離した後 M サンプルだけ続く一定の段差）がほとんど打ち消され、効かなかった
    if (hold > 0.0f)
        excitationLength_ = std::min(std::max(excitationLength_, pre + static_cast<std::size_t>(period + 0.5f)), excitation_.size());
    const std::size_t len = excitationLength_;

    // 力の形: 押し始め 0 → 離す直前 1（加速しながら強くなる）→ 離すと 0
    auto force = [&](std::ptrdiff_t n) -> float {
        // 離した後は擦れのノイズだけ
        if (n >= static_cast<std::ptrdiff_t>(pre) && n < static_cast<std::ptrdiff_t>(pre + scrapeLen))
            return scrape_[static_cast<std::size_t>(n) - pre];
        if (n < 0)
            return hold; // 押し始める前から押さえていた
        if (n >= static_cast<std::ptrdiff_t>(pre))
            return 0.0f;
        const float u = static_cast<float>(n + 1) / static_cast<float>(push);
        // 離す直前の鋭い山（kReleaseSnap の説明）。離す瞬間を中心にした、幅 kReleaseSnapSec のガウス形
        const float d = static_cast<float>(static_cast<std::ptrdiff_t>(pre) - 1 - n) / (kReleaseSnapSec * p.releaseSnapWidth * fs);
        // 保持の分から最大値 1 まで、加速しながら強くなる
        return hold + (1.0f - hold) * u * u + p.releaseSnap * std::exp(-d * d);
    };
    const float fixedShare = std::sqrt(std::max(0.0f, 1.0f - p.noiseJitter * p.noiseJitter)); // 混ぜても雑音の大きさは同じ
    std::uint32_t fixedNoise = 0x2545F491u;
    for (std::size_t i = 0; i < len; ++i) {
        const auto n = static_cast<std::ptrdiff_t>(i);
        // 符号: 実機の録音（ダウンピッキング）と波形の向きがそろうように、押す向きを決めてある
        excitation_[i] = force(n) - force(n - static_cast<std::ptrdiff_t>(M));
        if (push == 0) // 三角形で静止していた弦を離す: 離す前の分は無く、離した後の矩形だけ
            excitation_[i] = i < M ? -1.0f : 0.0f;
        excitation_[i] += 0.02f * (p.noiseJitter * nextNoise(rng_) + fixedShare * nextNoise(fixedNoise)); // ごくわずかな擦れ
    }
    // 保持の分だけを別に取っておく（下の強さのシェルフを通さないため）。
    // force(n) - force(n-M) のうち保持が作るのは、離した後 M サンプルの -hold の段差。これも平均を引いておく
    {
        float holdMean = 0.0f;
        for (std::size_t i = 0; i < len; ++i) {
            holdPart_[i] = (i >= pre && i < pre + M) ? -hold : 0.0f;
            holdMean += holdPart_[i];
        }
        holdMean /= static_cast<float>(len);
        for (std::size_t i = 0; i < len; ++i)
            holdPart_[i] -= holdMean;
    }
    float mean = 0.0f; // 直流をなくす（実際の弦の速度の平均は 0）
    for (std::size_t i = 0; i < len; ++i)
        mean += excitation_[i];
    mean /= static_cast<float>(len);
    for (std::size_t i = 0; i < len; ++i)
        excitation_[i] -= mean;

    // ---- ピックの硬さ: 1 次ローパスを 2 回（-12dB/oct） ----
    // 遮断周波数は 1.5kHz から 5 オクターブ（ナイキストの手前で頭打ち）。標準（Brightness 0.5、ベロシティ 0.75）で約 12kHz。
    // 以前は 330Hz 始まり（標準 2.6kHz）だったが、それは「三角形から一瞬で離す」励振の高域が強すぎたのを
    // 丸めていたため。ピックが押す力から作るようにした後、実機の弾いた直後 40ms の高域に合わせて上げた。
    // 弦がピックの縁を滑って離れるまでの時間が、理想的な「瞬間に離す」より高域を丸める。
    // 強く弾くほど明るく、弱く弾くほど暗くする（kVelocityToneOctaves の説明）
    const float tone = std::clamp(0.6f * p.brightness + 0.4f * p.velocity, 0.0f, 1.0f);
    const float octaves = tone * 5.0f + kVelocityToneOctaves * (p.velocity - kVelocityRef);
    const float cutoffScale = (fretted && decay_.woundHighLoss > 0.0f) ? kWoundFrettedPickCutoffScale : 1.0f;
    const float cutoff = std::min(kPickCutoffBaseHz * std::exp2(octaves) * cutoffScale, 0.45f * fs);
    const float a = 1.0f - std::exp(-2.0f * static_cast<float>(kPi) * cutoff / fs);
    float lp1 = 0.0f, lp2 = 0.0f;
    for (std::size_t i = 0; i < len; ++i) {
        lp1 += a * (excitation_[i] - lp1);
        lp2 += a * (lp1 - lp2);
        excitation_[i] = lp2;
    }
    lp1 = lp2 = 0.0f; // 保持の分にも同じローパスをかけて、励振の中の保持の分とそろえる
    for (std::size_t i = 0; i < len; ++i) {
        lp1 += a * (holdPart_[i] - lp1);
        lp2 += a * (lp1 - lp2);
        holdPart_[i] = lp2;
    }

    tensionShare_ = p.tensionScale;
    // ---- 強さによる明るさ: 1.5kHz より上を持ち上げる/下げるシェルフ（kVelocityShelfHz の説明） ----
    // 1 次ローパスで低い成分 low を取り出し、残り（高い成分）だけを g 倍する:  out = low + g·(x − low)
    {
        const float x = (p.velocity - kVelocityRef) / (1.0f - kVelocityRef); // 0.8 で 0、1.0 で 1
        const float db = x > 0.0f ? p.hardShelfDb * std::pow(x, p.hardShelfCurve) : kVelocityShelfSoftDb * x;
        if (db != 0.0f) {
            const float g = std::pow(10.0f, db / 20.0f);
            const float b = std::exp(-2.0f * static_cast<float>(kPi) * (x > 0.0f ? p.hardShelfHz : kVelocityShelfHz) / fs);
            float low = 0.0f;
            float before = 0.0f, after = 0.0f; // シェルフの前と後のエネルギー
            for (std::size_t i = 0; i < len; ++i) {
                before += excitation_[i] * excitation_[i];
                // 保持の分はシェルフを通さない。通すと、1.5kHz より上を持ち上げたときに
                // 保持の段差（低域が多い）の角まで持ち上がり、強く弾いたとき 60〜500Hz が +2.5〜3.4dB 増えた（実機は ±2dB）
                const float xr = excitation_[i] - holdPart_[i];
                low = (1.0f - b) * xr + b * low;
                excitation_[i] = holdPart_[i] + low + g * (xr - low);
                after += excitation_[i] * excitation_[i];
            }
            // 強く弾いたときに足した高域は、張力の計算にほとんど入れない（kHardTensionExponent の乗数ぶんだけ残す）。
            // 高域の鋭いパルスはエネルギーが大きく（ベロシティ 0.8 の 4〜11 倍）、そのまま数えると弾いた直後の音程が
            // 5 弦で +170 セント、1 弦では +180 → +460 セントまで上がった（録音 C の実機は、強く弾いても +3〜9 セント）。
            // 1 弦で上がり続けたのは、張力が揺れるとループの長さが揺れて振動が増え、張力がさらに上がる循環のため。
            // 張力をローパスや長い平均で求める案は、0.8 の倍音・減衰まで変わってしまった（要件 56 → 52）ので使わなかった。
            if (x > 0.0f && after > 0.0f)
                tensionShare_ *= std::pow(std::min(before / after, 1.0f), kHardTensionExponent);
        }
    }

    // ---- 4〜6kHz の山を削る（kPresenceHz の説明） ----
    if (p.presenceCut) {
        const float mid = std::clamp((p.velocity - 0.55f) / 0.25f, 0.0f, 1.0f); // 0.55 で 0、0.8 で 1
        const float hard = std::clamp((p.velocity - kVelocityRef) / (1.0f - kVelocityRef), 0.0f, 1.0f); // 0.8 で 0、1.0 で 1
        const float cutDb = (fretted ? kPresenceMidDb * mid : 0.0f) + kPresenceHardDb * hard;
        if (cutDb > 0.0f) {
            // ピーキング EQ（2 次のフィルタ。RBJ の式）。山の中心だけを cutDb 下げ、離れた帯域は変えない
            const float A = std::pow(10.0f, -cutDb / 40.0f);
            const float w = 2.0f * static_cast<float>(kPi) * kPresenceHz / fs;
            const float alpha = std::sin(w) / (2.0f * kPresenceQ);
            const float a0 = 1.0f + alpha / A;
            const float b0 = (1.0f + alpha * A) / a0, b2 = (1.0f - alpha * A) / a0;
            const float c1 = -2.0f * std::cos(w) / a0, a2 = (1.0f - alpha / A) / a0; // この形の EQ では b1 = a1
            float z1 = 0.0f, z2 = 0.0f;
            float before = 0.0f, after = 0.0f;
            for (std::size_t i = 0; i < len; ++i) {
                const float in = excitation_[i];
                const float out = b0 * in + z1;
                z1 = c1 * in - c1 * out + z2;
                z2 = b2 * in - a2 * out;
                excitation_[i] = out;
                before += in * in;
                after += out * out;
            }
            // 張力（弾いた直後の音程の上がり）は振動のエネルギーから計算している。削った分だけ上がりが減る
            // （強で +10 → +5.5 セント。実機は +10.3）ので、削る前のエネルギーで計算したのと同じになるよう戻す
            if (after > 0.0f)
                tensionShare_ *= before / after;
        }
    }

    // ---- 音量 ----
    // 基音の成分を「ゆっくり押して離す（矩形）」に近づける。
    // 力の大きさのままだと、押す時間が周期より短い低音弦ほど基音が弱くなり、弦ごとの音量
    // （実機に合わせてあった）が 6 弦 -2.5dB、1 弦 +2.4dB とずれた。変わるのは高域とアタックの形だけにする。
    {
        std::complex<double> x1 {};
        for (std::size_t i = 0; i < len; ++i)
            x1 += static_cast<double>(excitation_[i]) * std::polar(1.0, -2.0 * kPi * static_cast<double>(i) / period);
        const double rect = std::abs(std::sin(kPi * static_cast<double>(M) / period) / std::sin(kPi / period));
        // ただし完全にそろえると、短く押した低音弦（基音が 1/10 ほどしかない）を 10 倍にすることになり、
        // 高域まで大きくなりすぎた（張力変化も +50 セント）。そこで「力の大きさのまま」と「基音をそろえる」の
        // 中間（比の 0.45 乗）にした。弦ごとの音量は以前とほぼ同じになる。
        const auto norm = static_cast<float>(std::pow(rect / std::max(std::abs(x1), 1e-9), 0.45));
        // 0.35 / √(β(1-β)) は、以前の「実効値をそろえる」方式での矩形の音量に合わせる係数
        // ベロシティ 0.8 のときの音量は以前（^1.5）と同じにしてある
        // 基準（0.8）より強く弾いても、振れ幅（全体の音量）はもう増やさない。増えるのは高域だけ（上のシェルフ）。
        // 録音 C の 中 → 強 では、60〜500Hz はまったく増えず（+0dB）、1〜8kHz だけが弾いた瞬間に +10〜12dB 増えていた。
        // 強く弾くと弦を遠くまで引っぱるのではなく、ピックが速く離れて角が鋭くなる（高域が増える）と考えられる。
        // （以前は全体も増やしていたので、強く弾くと持続音まで大きくなり、弾いた瞬間が相対的に目立たなかった）
        const float gainVelocity = std::min(p.velocity, kVelocityRef);
        const float hard = std::max(p.velocity - kVelocityRef, 0.0f) / (1.0f - kVelocityRef); // 0.8 で 0、1.0 で 1
        const float hardGain = 1.0f + (p.hardGain - 1.0f) * hard; // Guitar.cpp の kHardGain の説明
        const float velocityGain = std::pow(gainVelocity, kVelocityGainExponent) * std::pow(kVelocityRef, 1.5f - kVelocityGainExponent);
        const float gain = p.level * hardGain * norm * 0.35f * velocityGain / std::sqrt(position * (1.0f - position));
        for (std::size_t i = 0; i < len; ++i)
            excitation_[i] *= gain;
    }
}

// 強く弾いた瞬間だけの大きな振れを始める（ヘッダーの burst_ の説明）。励振を作った後に呼ぶ
void GuitarString::startBurst(float db)
{
    for (auto* pol : { &pol_[0], &pol_[1], &shadow_ }) {
        pol->bursting = db > 0.0f;
        pol->burstLoss[0] = pol->burstLoss[1] = pol->burstLow = 0.0f;
        pol->burstCoef = 1.0f - std::exp(-2.0f * static_cast<float>(kPi) * kBurstSplitHz / static_cast<float>(sampleRate_));
    }
    if (db <= 0.0f)
        return;
    const float logGain[2] { db * std::log(10.0f) / 20.0f, db * kBurstHighShare * std::log(10.0f) / 20.0f };
    const float gain[2] { std::exp(logGain[0]), std::exp(logGain[1]) };
    float low = 0.0f;
    for (std::size_t i = 0; i < excitationLength_; ++i) {
        low += pol_[0].burstCoef * (excitation_[i] - low);
        excitation_[i] = gain[0] * low + gain[1] * (excitation_[i] - low);
    }
    for (int k = 0; k < 2; ++k) {
        const float samples = kBurstSec[k] * static_cast<float>(sampleRate_);
        burst_[k] = logGain[k] / samples; // exp(-t / samples) を全部足すと samples なので、合計は logGain になる
        burstDecay_[k] = std::exp(-1.0f / samples);
    }
}

void GuitarString::updateBurst()
{
    for (int k = 0; k < 2; ++k)
        burst_[k] *= burstDecay_[k];
    const bool on = burst_[1] > 1e-8f; // 高い成分のほうが後まで残る
    for (auto* pol : { &pol_[0], &pol_[1], &shadow_ }) {
        pol->bursting = on;
        for (int k = 0; k < 2; ++k)
            pol->burstLoss[k] = burst_[k] * currentPeriod_;
    }
}

void GuitarString::pluck(float frequencyHz, float inharmonicity, const PluckParams& p, std::uint32_t seed)
{
    rng_ = seed != 0 && p.jitter > 0.0f ? seed : 0x2545F491u; // ばらつき 0 なら、毎回まったく同じ励振にする
    released_ = false;
    touchActive_ = false;
    for (auto& pol : pol_)
        pol.touchM = 0;

    // 縦と横の音程の差の大きさ（弾くたびに少しばらつく）。設計は setFret の中の designSupport
    contactMakeup_ = makeupBase_ = 1.0f;
    supportScale_ = 1.0f + p.jitter * kSupportPluckJitter * nextNoise(rng_);
    pol_[0].t60Scale = 1.0f;
    pol_[1].t60Scale = kHorizontalT60Scale;


    if (active_) {
        // 鳴っている弦を弾き直す: ピックが当たった瞬間に前の振動はほぼ止まる
        for (auto& pol : pol_)
            pol.scaleState(kRepluckRemain);
        history_.scale(kRepluckRemain);
        meanSquare_ *= kRepluckRemain * kRepluckRemain;
    } else {
        for (auto& pol : pol_)
            pol.resetState();
        history_.clear();
        meanSquare_ = 0.0f;
    }
    setFret(frequencyHz, inharmonicity);
    updatePitch(true);
    controlCounter_ = kControlInterval;

    // ピックが弦を押す角度で、縦と横への振り分けが決まる（毎回少しばらつく）
    // 約 35° ± 0.6°（ベロシティ 0.8 のとき）。範囲は 3°〜83° に収める
    const float centerAngle = std::clamp(0.6f + kVelocityAngle * std::max(kVelocityRef - p.velocity, 0.0f), 0.05f, 1.45f);
    // 弱く弾くほど角度が寝て縦がわずかになり、同じ揺れでも割合が大きく変わるので、その分だけ揺れを小さくする
    const float angle = centerAngle + p.jitter * kAngleJitter * std::cos(centerAngle) / std::cos(0.6f) * nextNoise(rng_);
    // ピックアップは縦の振動をよく拾うので、角度がばらつくと音量まで変わる。
    // ばらつかせたいのは縦と横の割合（= 減衰のしかた）なので、ピックアップに届く大きさは中心の角度のときにそろえる
    // （巻弦の押弦は横の高域を削ってあるので、横は耳に届きにくい）
    const float side = pickupWeight_[1] * (fretted_.horizontalLpHz > 0.0f ? 0.7f : 1.0f);
    const auto heard = [this, side](float a) { return std::hypot(pickupWeight_[0] * std::cos(a), side * std::sin(a)); };
    const float even = heard(centerAngle) / heard(angle);
    polGain_[0] = even * std::cos(angle);
    polGain_[1] = even * std::sin(angle);
    horizontalLpCoef_ = fretted_.horizontalLpHz > 0.0f
        ? 1.0f - std::exp(-2.0f * static_cast<float>(kPi) * fretted_.horizontalLpHz / static_cast<float>(sampleRate_))
        : 1.0f;
    horizontalLpState_ = 0.0f;

    buildExcitation(static_cast<float>(sampleRate_) / frequencyHz, p);

    tensionScale_ = p.tensionScale;
    startBurst(p.burstDb);

    excitationPos_ = 0;
    active_ = true;
    envelope_ = 1.0f;
}

void GuitarString::legato(float frequencyHz, float inharmonicity, float strength, std::uint32_t seed)
{
    if (!active_)
        return;
    rng_ = seed != 0 ? seed : 1;
    released_ = false;
    touchActive_ = false;
    for (auto& pol : pol_)
        pol.touchM = 0;

    // フレットが変わる = 振動する長さが一瞬で変わる。遅延も一気に切り替える。
    setFret(frequencyHz, inharmonicity);
    updatePitch(true);
    controlCounter_ = kControlInterval;

    // 指がフレットを叩く（ハンマリング）/ はじく（プリング）小さな励振。
    // 指は柔らかく、弦のフレット寄りの位置に当たるので、暗めで短いパルスにする。
    PluckParams p;
    p.tensionScale = tensionScale_;
    p.velocity = std::clamp(strength, 0.0f, 1.0f);
    p.pluckPosition = 0.06f;
    p.brightness = 0.35f;
    p.pushSec = 0.0f; // 指はピックのように弾かず、押さえたまま弦を動かす
    buildExcitation(static_cast<float>(sampleRate_) / frequencyHz, p);

    excitationPos_ = 0;
    envelope_ = std::max(envelope_, 0.5f);
}

void GuitarString::slideTo(float frequencyHz, float inharmonicity, float keep)
{
    if (!active_)
        return;
    released_ = false;
    touchActive_ = false;
    for (auto& pol : pol_) {
        pol.touchM = 0;
        pol.scaleState(keep);
    }
    history_.scale(keep);
    meanSquare_ *= keep * keep;
    // ハンマリング（legato）と違い、叩く励振は入れない。遅延も一気には変えず、
    // 次の kControlInterval（約 0.3ms）をかけて動かす。フレットの山を指が乗り越える短い間に当たる。
    setFret(frequencyHz, inharmonicity, false);
    updatePitch(false);
    controlCounter_ = kControlInterval;
    envelope_ = std::max(envelope_, 1e-3f);
}

void GuitarString::setScrape(float amp, float centerHz)
{
    scrapeAmpTarget_ = amp;
    if (amp > 0.0f)
        scrapeF_ = 2.0f * std::sin(static_cast<float>(kPi) * std::clamp(centerHz, 100.0f, 0.15f * static_cast<float>(sampleRate_))
                                   / static_cast<float>(sampleRate_));
}

void GuitarString::placeTouch()
{
    // ---- 触れた点 = ループの中の櫛形フィルタ ----
    // 位置 d に触れると、n 倍音は sin²(π n d / L) に比例して吸収される（d が節なら 0）。
    // これは  x' = (1 - g/2)·x[t] + (g/2)·x[t - M]  （M = 触れた点から近い端までの往復の時間）
    // と同じ形になる: 節の倍音では x[t - M] が x[t] と同じ位相なので、まったく減らない。
    // 遅延線の中の 1 点を書き換える方法と違い、フィルタの遅れがどこにあっても、
    // ブリッジ近く（手のひら）にもナット近く（フレットの指）にも触れられる。
    const double nearEnd = std::min(touchFromBridge_, 1.0f - touchFromBridge_);
    // 節は「弦の長さの何割」で決まるので、アームやベンドで周期が変われば、往復の時間も同じ割合で変わる
    const double ratio = pitchOffsetCents_ == 0.0f ? 1.0 : std::exp2(pitchOffsetCents_ / 1200.0);
    const auto M = static_cast<std::size_t>(nearEnd * sampleRate_ / (frequency_ * ratio) + 0.5);
    for (auto& pol : pol_) {
        // loopDelay はまだ押さえていた短い長さから開放弦へ伸びている途中なので、バッファの大きさで制限する
        pol.touchM = std::clamp<std::size_t>(M, 1, pol.delay.capacity() - 1);
        pol.touchG = touchStrength_;
    }
}

void GuitarString::touchNode(float fromBridge, float strength, float seconds)
{
    if (!active_)
        return;
    touchActive_ = true;
    touchFromBridge_ = std::clamp(fromBridge, 0.02f, 0.98f);
    touchStrength_ = std::clamp(strength, 0.0f, 1.0f);
    touchRemaining_ = static_cast<int>(seconds * static_cast<float>(sampleRate_)); // 過ぎたら process が指を離す
    placeTouch();
}

void GuitarString::release(float muteNoise, const ReleaseTouch& touch)
{
    if (!active_ || released_)
        return;
    released_ = true;

    // ---- 指が触れたまま浮く ----
    // 押さえる力を抜くと、弦はフレットから離れて開放弦の長さに戻る。指はフレットの手前に軽く触れたまま。
    // 触れた点が節になる倍音（5 フレットなら開放弦の 4 倍音）だけが吸収されずに残り、「ピン」と鳴る。
    if (touch.touchFromBridge > 0.0f) {
        touchActive_ = true;
        touchFromBridge_ = std::clamp(touch.touchFromBridge, 0.02f, 0.98f);
        touchStrength_ = std::clamp(touch.damping, 0.0f, 1.0f);
        touchRemaining_ = static_cast<int>(kTouchSec * sampleRate_);
    }
    if (touch.openFrequency > 0.0f && touch.openFrequency < frequency_) {
        setFret(touch.openFrequency, touch.openInharmonicity, false); // 損失は急に変えない（クリック防止）
        updatePitch(false);
    }
    if (touchActive_) {
        placeTouch();
    }

    // ---- ミュートのノイズ ----
    // 大きさは、止める瞬間に弦がどれだけ振れているか（ループの波の実効値）で決まる。
    // 毎回の指の当たり方の違いとして ±30% ばらつかせる。
    const float amp = std::sqrt(meanSquare_) * std::clamp(muteNoise, 0.0f, 2.0f);
    if (amp > 1e-6f) {
        // 接触音: 指が弦に当たった衝撃。ほぼ白色のノイズを差分で高域寄りにし、窓をかける。
        // 弦に入れるので、弦の倍音として鳴り、ミュートの減衰ですぐ消える。
        muteTickLength_ = muteTick_.size();
        const float tickGain = kMuteTickGain * amp * (1.0f + 0.3f * nextNoise(rng_));
        float prev = 0.0f;
        for (std::size_t i = 0; i < muteTickLength_; ++i) {
            const float w = std::sin(static_cast<float>(kPi) * static_cast<float>(i) / static_cast<float>(muteTickLength_));
            const float n = nextNoise(rng_);
            muteTick_[i] = tickGain * w * (n - prev);
            prev = n;
        }
        muteTickPos_ = 0;

        // 「トン」: 手が弦全体をゆっくり押す。変位が山なり (1 - cos) に動くので、速度は sin の 1 周期。
        // 押す向き（磁石へ近づくか離れるか）は毎回違う。
        muteThumpLength_ = muteThump_.size();
        const float sign = nextNoise(rng_) < 0.0f ? -1.0f : 1.0f;
        const float thumpGain = sign * kMuteThumpGain * amp * (1.0f + 0.3f * nextNoise(rng_));
        for (std::size_t i = 0; i < muteThumpLength_; ++i)
            muteThump_[i] = thumpGain * std::sin(2.0f * static_cast<float>(kPi) * static_cast<float>(i) / static_cast<float>(muteThumpLength_));
        muteThumpPos_ = 0;
    }

    for (auto& pol : pol_)
        configureLoss(pol);
}

void GuitarString::setDecay(const DecayParams& decay)
{
    if (decay.sustainT60 == decay_.sustainT60 && decay.highFreqRatio == decay_.highFreqRatio)
        return;
    decay_ = decay;
    if (active_)
        for (auto& pol : pol_)
            configureLoss(pol);
}

void GuitarString::setPalmMute(float amount)
{
    amount = std::clamp(amount, 0.0f, 1.0f);
    if (amount == palmMute_)
        return;
    palmMute_ = amount;
    if (active_)
        for (auto& pol : pol_)
            configureLoss(pol);
}

void GuitarString::setFretContacts(const float* beta, const float* gap, int count)
{
    numContacts_ = std::clamp(count, 0, kMaxFretContacts);
    for (int i = 0; i < numContacts_; ++i) {
        auto& c = contacts_[static_cast<std::size_t>(i)];
        c.beta = beta[i];
        c.gap = gap[i];
        c.y = 0.0f;
    }
}

void GuitarString::applyFretContacts()
{
    // ---- フレットへの当たり ----
    // 縦のループの遅延線には、弦 1 往復ぶんの波が入っている。ブリッジから x の点では:
    //   ブリッジから離れていく波 = d サンプル前に出ていった波    （遅延線の d 前、d = x/c = β·P/2）
    //   ブリッジへ向かってくる波 = あと d サンプルでブリッジに着く波（遅延線の P - d 前。損失・分散フィルタの遅れも含めて P）
    // その点の速度は 2 つの差（ブリッジで反転するため）。積分すると変位になる。
    // 変位がフレットの高さ（gap）を超えたら、その点に力を加えて押し戻す。
    //
    // 当たる向き: フレットは変位がマイナスの側にある。
    // 励振の符号は録音の波形と向きがそろうように決めてあるが、録音の極性はピックアップの配線しだいなので、
    // そこから弦が実際に動く向きは分からない。弾く位置を変えた録音で両方の向きを比べて決めた。
    //   プラス側:   弾いた瞬間に当たり、ブリッジ寄りで直後のピークが実機より 5〜10dB 大きくなる
    //   マイナス側: 弾いた瞬間は当たらず、少し遅れて当たる。直後のピークも、位置による差の消え方も実機に近い
    // （ピックは弦をボディ側へ押し込むので、外れた弦はまずフレットから離れる向きに動く、と考えると合う）
    //
    // 点に力を加えると、同じ大きさ u の波が両方向へ出ていく。その点の速度は u だけ変わる
    // （右へ出る波 + まだ来ていない左からの波、で数えると u は 1 回ぶん）。
    // だから 2 つの波を「それぞれ」delta 直す。
    // 半分ずつ直すと、下の vx の式では 2 回数えて止まったように見えるが、実際の速度は半分しか変わらず、
    // その点がダンパーのようにエネルギーを吸ってしまう（巻弦が 4〜10dB 小さくなっていた原因）。
    //
    // delta は「めり込んだ量 × 硬さ」（ばね）。硬さ 1 なら 1 サンプルでぴたりと止まる硬い壁になる。
    // 硬い壁だと当たった瞬間の角が鋭すぎ、巻弦の 10〜20ms が小さくなった（kContactStiffness の説明）。
    auto& dl = pol_[0].delay;
    const float P = currentPeriod_;
    const float far0 = pol_[0].loopDelay - 5.0f; // これより先は補間（遅延線の読み出し）やフィルタの中にあって直せない
    for (int i = 0; i < numContacts_; ++i) {
        auto& c = contacts_[static_cast<std::size_t>(i)];
        const float d = 1.0f + 0.5f * c.beta * P;
        const float far = P + 1.0f - 0.5f * c.beta * P;
        if (far > far0 || d < 2.0f)
            continue;
        const float vx = dl.readCubic(far) - dl.readCubic(d);
        float y = contactLeak_ * c.y + vx;
        if (y < -c.gap) {
            if (!shadowOn_)
                startShadow();
            const float delta = contactStiffness_ * (-c.gap - y);
            dl.addAt(far, delta);
            dl.addAt(d, -delta);
            y += delta;
        }
        c.y = y;
    }
}

void GuitarString::startShadow()
{
    shadow_ = pol_[0]; // 遅延線は同じ大きさで確保済みなので、ここでメモリ確保は起きない
    shadowHeard_ = heard_;
    shadowPower_ = power_;
    shadowLp_ = heardLp_;
    makeupBase_ = contactMakeup_;
    shadowOn_ = true;
}

void GuitarString::followShadow()
{
    const auto& p = pol_[0];
    shadow_.loopDelay = p.loopDelay;
    shadow_.loopDelayStep = p.loopDelayStep;
    shadow_.lossTarget = p.lossTarget;
    shadow_.coefSmooth = p.coefSmooth;
    shadow_.touchM = p.touchM;
    shadow_.touchG = p.touchG;
}

void GuitarString::setTensionModulation(float coefficient)
{
    tensionCoefficient_ = coefficient;
}

float GuitarString::process()
{
    if (!active_) {
        bridgeIn_ = 0.0f;
        return 0.0f;
    }

    if (--controlCounter_ <= 0) {
        updatePitch(false);
        controlCounter_ = kControlInterval;
        if (shadowOn_)
            followShadow();
    }

    float input = 0.0f;
    if (excitationPos_ < excitationLength_)
        input = excitation_[excitationPos_++];

    // 接触音は指が弦を指板へ押す向き（縦）に入る
    float tick = 0.0f;
    if (muteTickPos_ < muteTickLength_)
        tick = muteTick_[muteTickPos_++];
    if (scrapeAmpTarget_ > 0.0f || scrapeAmp_ > 1e-7f) {
        // 状態変数フィルタ（Chamberlin 型）のバンドパス。Q ≈ 1.4 のゆるい山
        scrapeAmp_ += 0.005f * (scrapeAmpTarget_ - scrapeAmp_); // 約 5ms で滑らかに
        scrapeLow_ += scrapeF_ * scrapeBand_;
        const float high = scrapeAmp_ * nextNoise(rng_) - scrapeLow_ - 0.7f * scrapeBand_;
        scrapeBand_ += scrapeF_ * high;
        tick += scrapeBand_;
    }
    thump_ = muteThumpPos_ < muteThumpLength_ ? muteThump_[muteThumpPos_++] : 0.0f;

    // ブリッジから来た波（ほかの弦の振動でブリッジが動いた分）。ブリッジは主に表板に垂直に動くので縦に入れる
    const float bridge = bridgeIn_;
    bridgeIn_ = 0.0f;
    bridgeEnv_ = std::max(std::abs(bridge), bridgeEnv_ * envelopeDecay_);

    if (pol_[0].bursting)
        updateBurst();

    const float v = pol_[0].process(input * polGain_[0] + tick + bridge);
    lastVertical_ = v;
    const float quiet = shadowOn_ ? shadow_.process(input * polGain_[0] + tick + bridge) : v; // 当たらなかった場合の縦
    if (numContacts_ > 0)
        applyFretContacts();
    // 横に入る励振は、押弦のときローパスに通す（上の configureLoss の「遅い成分」の説明）
    horizontalLpState_ += horizontalLpCoef_ * (input * polGain_[1] - horizontalLpState_);
    const float h = pol_[1].process(horizontalLpState_);
    float out = pickupWeight_[0] * v + pickupWeight_[1] * h;
    // ピックアップの位置で拾う音 = 2 つの時刻の差（Guitar::setFretGeometry の櫛形フィルタと同じ）
    // 2 つのピックアップは真ん中の時刻をそろえて足す（Guitar::render と同じ）
    const float half0 = 0.5f * listenRatio_[0] * currentPeriod_, half1 = 0.5f * listenRatio_[1] * currentPeriod_;
    const float middle = std::max(half0, half1) + 1.0f;
    const auto pick = [&](const DelayLine& line) {
        const auto at = [&](float delay) { return line.readInt(static_cast<std::size_t>(delay + 0.5f)); };
        return at(middle - half0) - at(middle + half0) + at(middle - half1) - at(middle + half1);
    };
    heard_.write(out);
    const float heard = pick(heard_);
    heardLp_ += heardCoef_ * (heard - heardLp_);
    const float weighted = heard + heardHighBoost_ * (heard - heardLp_);
    power_ += powerSmooth_ * (weighted * weighted - power_);
    if (shadowOn_) {
        const float s = pickupWeight_[0] * quiet + pickupWeight_[1] * h;
        shadowHeard_.write(s);
        const float e = pick(shadowHeard_);
        shadowLp_ += heardCoef_ * (e - shadowLp_);
        const float w = e + heardHighBoost_ * (e - shadowLp_);
        shadowPower_ += powerSmooth_ * (w * w - shadowPower_);
        constexpr float floor = 1.0e-9f; // 消えかけの小さな値どうしの比で暴れないように
        contactMakeup_ = std::clamp(makeupBase_ * std::sqrt((shadowPower_ + floor) / (power_ + floor)), 0.5f, 4.0f);
    }
    out *= contactMakeup_;
    history_.write(out);

    if (touchActive_ && --touchRemaining_ <= 0) {
        touchActive_ = false; // ノートオフ中なら完全に押し当てて止める。ハーモニクスなら指を離す（configureLoss が見分ける）
        for (auto& pol : pol_) {
            pol.touchM = 0;
            configureLoss(pol);
        }
    }

    // 張力は縦と横、両方の振動で伸びた分の合計で決まる
    meanSquare_ += meanSquareCoeff_ * (v * v + h * h - meanSquare_);

    envelope_ = std::max(std::abs(out), envelope_ * envelopeDecay_);
    if (excitationPos_ >= excitationLength_ && muteThumpPos_ >= muteThumpLength_ && envelope_ < 1e-5f
        && bridgeEnv_ < kBridgeQuiet)
        reset();

    return out;
}

} // namespace phis
