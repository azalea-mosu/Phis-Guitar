#pragma once
// ============================================================================
// Guitar: 6 本の弦をまとめ、MIDI の演奏情報を「ギターの動作」に翻訳する
//
//   - ノート → どの弦の何フレットか（自動 / MIDI チャンネルで指定）
//   - 押さえたまま次の音 → ハンマリング / プリング（弾き直さずにフレットだけ変える）
//   - ピッチベンド → チョーキング、モジュレーション → ビブラート
//   - サステインペダル → レットリング（鍵盤を離しても弦をミュートしない）
//
// ギターは「弦 1 本につき同時に 1 音」しか出せない。シンセのボイス管理と違い、
// 同じ弦で新しい音を弾けば前の音は止まる。
// JUCE に依存しない純粋な C++ なので、プラグインからも WAV 書き出しツールからも使える。
// ============================================================================

#include "GuitarString.h"
#include "MagneticPickup.h"
#include "GuitarCircuit.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>

namespace phis {

// 奏法。キースイッチ（音域より下の鍵盤）で切り替え、次に切り替えるまで続く
enum class Articulation {
    normal,   // 通常のピッキング
    deadNote, // ブラッシング: 左手で弦に触れたまま弾く「チャッ」という音
    slide,    // スライド: 押さえたまま次の音を弾くと、指を滑らせてつなぐ
    harmonic, // ナチュラルハーモニクス: 弦の節に触れて弾く（鍵盤 = 聞こえる高さ）
    pinchHarmonic, // ピッキングハーモニクス: 弾いた直後に右手の親指が触れる（鍵盤 = 押さえる音）
};

struct GuitarParams {
    // 減衰の初期値は実機（ストラト開放弦、ネック PU で減衰しきるまで）の測定から。
    float sustainT60 = 40.0f;     // 6 弦開放の基音の減衰時間 [秒]
    float damping = 0.28f;       // 0..1 高域の減衰の速さ（古い弦ほど大きい。0.28 で 4kHz の T60 ≈ 3 秒）
    float stiffness = 1.0f;      // 非調和性の倍率（1 = 標準的な弦の計算値）
    float pluckPosition = 0.13f; // 1 弦を弾く位置（ブリッジからの距離 / スケール長）。低音弦とフレットで自動補正
    float brightness = 0.5f;

    // ---- ピックアップと回路 ----
    CircuitControls controls;       // セレクター、ボリューム、トーン、ケーブル
    float pickupHeightMm = 2.5f;  // 弦とポールピースの距離
    // ピックアップごとの出力 [dB]（巻き数・高さの違い）。[ブリッジ, ミドル, ネック]
    // 実機: 全弦平均の音量はネック基準でミドル -0.8dB、ブリッジ -1.4dB。ブリッジは振幅が小さい場所なので
    // 同じ感度だと -6dB 以上小さくなる → 実機に合わせてブリッジを上げてある。
    // （ピックが押す力から励振を作るようにして高域が増えた分、ブリッジとミドルを 1.5dB ほど下げた）
    std::array<float, 3> pickupLevelDb { 3.3f, -1.0f, 0.0f };
    // 弦ごとの出力 [dB]（ポールピースの高さ、弦の鉄の量）。6 弦 → 1 弦。
    // 実機の録音では 6 弦 +4dB / 2 弦 -2dB くらいだったが、ピッキングの強さの差も混ざっているので
    // 初期値はその半分程度にとどめ、つまみで調整できるようにしてある。
    std::array<float, 6> stringLevelDb { 2.0f, 0.0f, 0.0f, 0.0f, -1.0f, 0.0f };

    // ---- 演奏 ----
    float palmMute = 0.0f;           // 0..1
    float pitchGlide = 1.0f;         // 張力変化の強さ（1 = 標準）
    float vibratoDepthCents = 40.0f; // モジュレーションホイール最大時の揺れ幅
    float vibratoRateHz = 5.5f;
    float bendRangeSemitones = 2.0f; // ピッチベンド最大時
    float arm = 0.0f;                // -1..1 トレモロアームの位置（-1 = いっぱいまで押し下げる、+1 = 引き上げる）
    float armRangeSemitones = 4.0f;  // いっぱいまで押し下げたとき、3 弦が何半音下がるか（ほかの弦は物理で決まる）
    bool wheelIsArm = false;         // ピッチベンドホイールをチョーキングではなくアームに使う
    bool autoLegato = true;          // 押さえたまま弾いた音をハンマリング/プリングにする
    int muteHand = 0;                // 鍵盤を離したとき: 0 = 左手の指（フレット側）, 1 = 右手の手のひら（ブリッジ側）
    float fretBuzz = 0.65f;          // 0..1 フレットへの当たりやすさ（弦高の低さ）。0 で当たらない。0.65 で実機の 6 弦に近い
    float muteTouch = 0.6f;          // 0..1 左手の指が弦に触れる強さ（小さいほど節以外の倍音も残る。参照音源と聴き比べて 0.6）
    int take = 1;                    // ダブリング用。2 以上で、弾くたびの細かなばらつきが別のものになる（時刻のずれは TakeTiming）
    int stringMode = 0;              // 0 = 自動, 1 = MIDI チャンネルで弦を指定 (ch1 = 1 弦 … ch6 = 6 弦)

    // ブラッシングの和音で、ピックが次の弦に当たるまでの時間 [ミリ秒]。6 弦から順に弾く。0 で全部の弦が同時に鳴る。
    // 自分の演奏の録音では 5〜10ms だった
    float strumMs = 7.0f;            // 0..15

    bool evenLevels = true;          // 同じベロシティならどの弦・フレットも同じ音量にする（false は測定用: モデルそのままの音量）

    // ---- ノイズ ----
    // ハム: 電源（蛍光灯・アンプ・PC など）の磁界をコイルが拾う音。0 で無し、0.5 で実機の録音と同じくらい。
    float humLevel = 0.0f;           // 0..1
    // 弦ノイズ: 左手の移動や指を離すときに、巻弦の溝をこする音。0 で無し
    float fingerNoise = 0.0f;        // 0..1
    int humFreqHz = 50;              // 電源周波数: 東日本 50Hz / 西日本 60Hz

    // ---- 共鳴 ----
    // ブリッジを通した弦どうしのつながりの強さ（弾いていない開放弦が共鳴して鳴る）。
    // 1 = ブリッジの実効質量 2kg 相当、0 = つながりなし（弾いた弦だけが鳴る）。
    float sympathetic = 1.0f;        // 0..2
};

// 弦 1 本の物理的な仕様。非調和性係数 B と張力変化の計算に使う。
struct StringSpec {
    int openNote;          // 開放弦の MIDI ノート
    double coreDiameterMm; // 芯線の直径（巻弦は芯線、プレーン弦は弦そのもの）
    double tensionN;       // 張力 [N]
};

// 画面に「どの弦のどこを押さえているか」を出すための情報（弦 1 本ぶん）
struct FretDisplay {
    bool held = false;       // 押さえている（ペダルで伸ばしている間も含む）
    bool dead = false;       // ブラッシング
    int fret = 0;            // 0 = 開放
    int partial = 0;         // ナチュラルハーモニクスの倍音の番号。0 = ハーモニクスではない
    std::uint32_t count = 0; // 弾いた回数。画面の更新より短い音も、これが変わったことで分かる

    // 32 ビットにまとめる。std::atomic で 1 回に受け渡せるので、弦の途中の状態が見えることがない
    std::uint32_t pack() const
    {
        return (held ? 1u : 0u) | (dead ? 2u : 0u) | static_cast<std::uint32_t>(fret) << 2 | static_cast<std::uint32_t>(partial) << 8 | (count & 0xffffu) << 16;
    }
    static FretDisplay unpack(std::uint32_t v)
    {
        return { (v & 1u) != 0, (v & 2u) != 0, static_cast<int>(v >> 2 & 63u), static_cast<int>(v >> 8 & 255u), v >> 16 };
    }
};

class Guitar {
public:
    // constexpr: コンパイル時に決まる定数。配列サイズなどに使える。
    static constexpr int kNumStrings = 6;
    static constexpr int kNumFrets = 22;
    static constexpr int kNumPickups = 3; // ブリッジ, ミドル, ネック
    static constexpr int kMaxHeldPerString = 4;
    // キースイッチに使う 1 オクターブ（Cubase の表記で C0〜B0）。C0 から順に Articulation の並びと対応する。
    // 続く F0〜A#0 は弦の指定（6 弦 → 1 弦）、B0 は自動に戻す
    static constexpr int kKeyswitchFirst = 24;
    static constexpr int kKeyswitchLast = 35;
    static constexpr int kNumArticulations = 5;
    // render() の出力 [V] を 0 dBFS = 2.5V の信号にする倍率（-10.5 dB）。プラグインの出口で掛ける。
    // 最大の強さで弾いた単音のピークは、標準の設定で最大 +10.1 dBV
    // （全ピックアップ・全弦・全フレット・全奏法、44.1〜96kHz で測定）→ どの音も -0.1 dBFS を超えない。
    // リミッターで抑えると弾いた瞬間の迫力がつぶれるので、波形の形を変えずに全体を下げている。
    static constexpr float kOutputTrim = 0.3f;
    static constexpr int kKeyswitchString6 = 29;    // F0
    static constexpr int kKeyswitchStringAuto = 35; // B0

    void prepare(double sampleRate);
    void setParams(const GuitarParams& params);

    // channel は MIDI チャンネル 1〜16（ベンドの適用先と、弦指定モードで使う）。
    // 音はすぐには鳴らさず、次の render の始めに処理する。同時に打ち込まれた和音は 1 音ずつ続けて届くので、
    // 全部そろってから弦を決めるため（同じ時刻の音として鳴るので、遅れは無い）
    void noteOn(int midiNote, float velocity, int channel = 1);
    void noteOff(int midiNote, int channel = 1);
    Articulation articulation() const { return articulation_; }
    // キースイッチで指定した弦。1 本 = 1 ビット（ビット 0 = 6 弦 … ビット 5 = 1 弦）。0 = 自動
    unsigned selectedStrings() const { return selectedStrings_; }
    FretDisplay fretDisplay(int stringIndex) const; // 画面用: その弦のいまの押さえ方
    void pitchBend(int channel, float value); // value: -1..+1
    void modWheel(float value);               // 0..1
    void palmMuteControl(float value);        // 0..1。CC2 から。つまみ（params.palmMute）と比べて大きいほうが効く
    void sustainPedal(bool down);
    void allNotesOff();

    // numSamples 分のモノラル信号を out に書く（上書き）
    void render(float* out, int numSamples);

    // テスト用: いま音が出ている弦の数 / ある弦のいまの音程比
    int activeStringCount();
    float stringPitchRatio(int stringIndex) const { return strings_[static_cast<std::size_t>(stringIndex)].currentPitchRatio(); }
    int stringOfLastNote()
    {
        flushNotes();
        return lastString_;
    }
    // テスト用: フレットに当たる点の最大変位 [mm]（noteOn でリセット）
    float contactPeakMm(int stringIndex) const { return state_[static_cast<std::size_t>(stringIndex)].contactPeakMm; }
    void resetContactPeaks() { for (auto& st : state_) st.contactPeakMm = 0.0f; }

private:
    // ハーモニクスの弾き方: どの弦の何フレットを押さえ（0 = 開放）、何番目の倍音を鳴らすか
    struct HarmonicChoice {
        int string = -1;
        int fret = 0;
        int partial = 2;
    };
    // 「この弦をこう弾く」という 1 回ぶんの注文
    struct PluckRequest {
        enum class State { none, arrived, scheduled }; // 無し / 届いたばかり（時刻は未定） / at に弾く
        State state = State::none;
        std::uint64_t at = 0;        // 弾く時刻（clock_ の値）
        int fret = 0;
        int midiNote = 0;
        float velocity = 0.8f;
        float gain = 1.0f;           // 和音の中での弦どうしの音量差
        bool inChord = false;        // 直前の音と同じ和音
        Articulation articulation = Articulation::normal;
        HarmonicChoice harmonic;
    };
    // 弦ごとの演奏状態
    struct StringState {
        std::array<int, kMaxHeldPerString> held {}; // 押さえている鍵盤（最後が今鳴っている音）
        int numHeld = 0;
        int channel = 1;
        float velocity = 0.8f;
        bool pendingRelease = false; // サステインペダルで止めるのを保留中
        std::uint64_t lastNoteOn = 0;
        // スライド（指を滑らせている間だけ slideDuration > 0）。位置の単位はフレット
        int fret = 0;                // いま鳴っているフレット
        int harmonicPartial = 0;     // その倍音の番号（画面の表示用）
        std::uint32_t pluckCount = 0; // 弾いた回数（画面の表示用）
        bool harmonic = false;       // ナチュラルハーモニクス（鍵盤の音とフレットが対応しない）
        float slideFrom = 0.0f, slideTo = 0.0f;
        float slideTime = 0.0f, slideDuration = 0.0f; // 経過 / 全体 [秒]
        PluckRequest waiting;        // ブラッシングの和音で、ピックが来るのを待っている（いつ・何を弾くか）
        float level = 1.0f, levelTarget = 1.0f; // 音量をそろえる倍率（弾いたときに決まる）
        float bendSemitones = 0.0f;  // 滑らかにしたベンド量
        std::array<float, kNumPickups> pickupRatio {}; // ピックアップ位置 / 振動長
        float maxPickupRatio = 0.0f;                   // その中で一番ナット寄り（ネック）の値
        float contactDisp = 0.0f;                      // フレットに当たる点の変位（速度を積分）
        float contactPeakMm = 0.0f;                    // 確認用: その点の最大変位 [mm]
        float contactSmoothMm = 0.0f;                  // 変位を 1kHz で滑らかにしたもの（衝突音で暴走しないよう判定に使う）
        int impactHold = 0;                            // 次の衝突音まで待つサンプル数（1 周期に 1 回まで）
        float contactEnvMm = 0.0f;                     // フレットに当たる点の振れ幅（ピーク）
        float buzzLevelMm = 0.0f;                      // 当たりの強さ（ゆっくり下がる）
        float impactAmp = 0.0f;                        // 衝突音（減衰するノイズ）の今の大きさ
        std::uint32_t impactRng = 1;
        float impactHp = 0.0f;                         // 衝突音の低域を削るハイパスの状態
        float impactLp1 = 0.0f, impactLp2 = 0.0f;      // 衝突音の高域を削るローパス（2 段）の状態
    };

    // 届いたばかりの音（鍵盤を押す・離す）。flushNotes でまとめて処理する
    struct NoteEvent {
        bool on = false;
        int midiNote = 0;
        float velocity = 0.0f;
        int channel = 1;
    };
    static constexpr int kMaxNoteEvents = 32;
    std::array<NoteEvent, kMaxNoteEvents> events_ {};
    int numEvents_ = 0;
    void addEvent(const NoteEvent& event);
    void flushNotes();
    void playNote(int midiNote, float velocity, int channel, int chordString = -1); // chordString: 和音としてまとめて決めた弦
    void stopNote(int midiNote);
    static constexpr int kMaxChordNotes = 8;
    std::array<int, kMaxChordNotes> chooseChordStrings(const std::array<int, kMaxChordNotes>& notes, int count) const;
    int chooseString(int midiNote, int nearFret = 0) const;
    int findLegatoString(int midiNote) const;
    float inharmonicityFor(int stringIndex, int fret) const;
    float pickPositionFor(int stringIndex, int fret) const;
    void muteString(int stringIndex, int fret); // ノートオフ: 指を触れたまま浮かせて止める
    void setFretGeometry(int stringIndex, int fret);
    void setPickupGeometry(int stringIndex, int fret); // そのうち、ピックアップが見ている位置だけ
    HarmonicChoice chooseHarmonic(int midiNote, int onlyString) const; // onlyString: 弦の指定（-1 = 自動）
    void pluckNow(int stringIndex, const PluckRequest& request); // ピックで弾く
    void scheduleStrum();                                       // 届いたブラッシングの音に、弾く時刻を割り当てる
    void playScheduled();                                       // 時刻の来た弦を弾く
    int findSlideString(int midiNote) const;
    void startSlide(int stringIndex, int midiNote, float velocity); // 指を滑らせ始める
    void stopSlide(int stringIndex);
    void updateSlide(int stringIndex, float dt);                    // コントロールレート: 指を進める
    void playLegato(int stringIndex, int midiNote, float strength);
    void updateControls(); // コントロールレート: ベンドとビブラートを各弦に渡す
    void wakeOpenString(int stringIndex); // 止まっている弦を、共鳴できる開放弦として動かし始める
    std::uint32_t nextSeed(int stringIndex);

    // ストラト標準: スケール 25.5インチ (648mm)、ゲージ .010-.046、レギュラーチューニング。
    // 芯線径・張力は一般的な弦メーカーの公表値に近い概算。6 弦 (低音 E) → 1 弦の順。
    static constexpr double kScaleLengthM = 0.648;
    std::array<StringSpec, kNumStrings> specs_ { {
        { 40, 0.508, 75.0 }, // E2 .046 (巻)
        { 45, 0.457, 84.0 }, // A2 .036 (巻)
        { 50, 0.406, 82.0 }, // D3 .026 (巻)
        { 55, 0.432, 74.5 }, // G3 .017 (プレーン)
        { 59, 0.330, 69.6 }, // B3 .013
        { 64, 0.254, 72.6 }, // E4 .010
    } };
    std::array<double, kNumStrings> openInharmonicity_ {};
    std::array<double, kNumStrings> tensionFactor_ {}; // 張力変化の弦ごとの係数（6 弦 = 1）

    // ピックアップ中心までのブリッジ（サドル）からの距離 [mm]。[弦][ピックアップ]
    // ブリッジ側は斜めに付いていて、高音弦ほどブリッジに近い。概算値。
    static constexpr double kStratPickupMm[kNumStrings][kNumPickups] = {
        { 47.0, 99.0, 158.0 }, // 6 弦
        { 45.0, 99.0, 158.0 },
        { 43.0, 99.0, 158.0 },
        { 41.0, 99.0, 158.0 },
        { 39.0, 99.0, 158.0 },
        { 37.0, 99.0, 158.0 }, // 1 弦
    };
    // テレキャスター。ブリッジ側はストラトよりさらに斜めで、実物を測った報告の 6 弦 54mm・1 弦 35mm の間を直線でつないだ。
    // ネック側は公表値が無いので、指板の端（22F の少し先、ブリッジから約 185mm）から 1/2 インチあけて
    // 幅 19mm のピックアップが付くとして計算した。ミドルは無い（値は使わない）
    static constexpr double kTelePickupMm[kNumStrings][kNumPickups] = {
        { 54.0, 99.0, 163.0 }, // 6 弦
        { 50.2, 99.0, 163.0 },
        { 46.4, 99.0, 163.0 },
        { 42.6, 99.0, 163.0 },
        { 38.8, 99.0, 163.0 },
        { 35.0, 99.0, 163.0 }, // 1 弦
    };

    std::array<GuitarString, kNumStrings> strings_;
    std::array<StringState, kNumStrings> state_ {};
    std::array<std::array<MagneticPickup, kNumPickups>, kNumStrings> sensors_ {};
    MagneticParams magnetic_;
    GuitarCircuit circuit_;

    GuitarParams params_;
    std::array<std::array<float, kNumPickups>, kNumStrings> sensorGain_ {};
    std::array<float, kNumStrings> contactClearanceMm_ {}; // フレットに当たる点での弦とフレットの隙間 [mm]
    float contactLeak_ = 0.9995f;
    float impactDecay_ = 0.98f;
    float contactSmooth_ = 0.1f;
    float contactEnvRelease_ = 0.999f;
    float buzzRelease_ = 0.9999f;
    float impactHpCoef_ = 0.07f;
    float impactLpCoef_ = 0.4f;
    double sampleRate_ = 48000.0;

    // ブリッジを通した弦どうしのつながり（render の説明）
    std::array<float, kNumStrings> bridgeImpedance_ {}; // 弦のインピーダンス（6 弦 = 1）
    std::array<float, kNumStrings> bridgeForce_ {};     // 各弦がブリッジを押す力（v_b の分を除く）
    float bridgeImpedanceSum_ = 0.0f;
    float bridgeVelocity_ = 0.0f; // ブリッジの速度
    float bridgeInvMass_ = 0.0f;  // 1 / ブリッジの質量（0 = つながりなし）
    float bridgeDamping_ = 0.0f;
    Articulation articulation_ = Articulation::normal;
    // キースイッチで指定した弦。ほぼ同時（kChordWindowSec 以内）に押したキースイッチは 1 つの組になる
    unsigned selectedStrings_ = 0;
    std::uint64_t selectedAt_ = 0;     // 組の最初の 1 つを押した時刻（1 始まり、0 = まだ無い）
    int numSelected() const { return std::popcount(selectedStrings_); }
    // 弦を自動で選ぶ処理が使ってよい弦か（組を指定しているときは、その中だけ）
    bool inSelection(int stringIndex) const { return numSelected() < 2 || (selectedStrings_ >> stringIndex & 1u) != 0; }
    bool handMuting_ = false;          // ブラッシング中で、左手が弾いていない弦にも触れている
    // ---- 弦ノイズ（左手の指が巻弦をこする音）----
    // 左手は handLow_ 〜 handLow_+3 フレットを押さえられる「窓」とみなし、届かない音が来たら必要なだけ動かす
    int handLow_ = 5;
    int handChordStart_ = 5;             // いまの和音（または単音）を弾く前の handLow_
    int handChordMin_ = 0;               // いまの和音で押さえた一番低いフレット（0 = まだ押さえていない）
    int woundString_ = -1;               // 最後に押さえた巻弦（-1 = まだ無い）
    std::uint64_t woundReleased_ = 0;    // その弦から指を離した時刻
    struct Squeak {                      // 鳴っているこすれ音（一度に 1 つ）
        float time = 0.0f, duration = 0.0f; // 経過 / 全体 [秒]。duration 0 = 鳴っていない
        float distance = 0.0f;              // 指が動く距離 [m]
        float wireMm = 0.3f;                // 巻線の太さ
        float amp = 0.0f, ampTarget = 0.0f;
        float f = 0.1f;                     // フィルタの係数（中心の高さ）
        float low = 0.0f, band = 0.0f;      // フィルタの状態
        std::uint32_t rng = 1;
    } squeak_;
    // kind: 0 = 通常、1 = ブラッシング、2 = ナチュラルハーモニクス、3 = ピッキングハーモニクス
    // column: フレット（ナチュラルハーモニクスだけは「開放弦より何半音高いか - 12」）
    int levelTableSelector() const; // 音量補正の表の、セレクターの列（0〜4 = ストラト、5〜7 = テレ）
    float evenLevel(int kind, int stringIndex, int column, float velocity) const;
    void moveHand(int fret, bool partOfChord, bool audible);
    void startSqueak(int stringIndex, float distanceM, float durationSec);
    void updateSqueak(float dt);
    float renderSqueak();
    float levelSmooth_ = 0.02f;
    int handFret_ = 5;                 // 左手のいる位置（最後に押さえたフレット）
    std::uint64_t clock_ = 0;          // 経過サンプル数（作られてからずっと増え続ける。prepare でも戻さない）
    std::uint64_t lastNoteOnClock_ = 0;
    int numWaiting_ = 0;               // 弾くのを待っている弦の数（0 なら render は何もしなくてよい）
    std::uint64_t strumFree_ = 0;      // ピックが次の弦に届く時刻
    void cancelWaiting(int stringIndex);
    int controlCounter_ = 0;
    std::array<float, 17> channelBend_ {}; // [1..16] 半音
    // トレモロアーム。ブリッジはバネで支えられた重りとして動く
    std::array<float, kNumStrings> armStiffness_ {}; // 弦の伸びやすさの比（3 弦 = 1）
    float armWheel_ = 0.0f;    // ホイールで動かしている分 -1..1
    float armPosition_ = 0.0f; // いまのブリッジの傾き
    float armVelocity_ = 0.0f; // [1/秒]
    void updateArm(float dt);
    float armCents(int stringIndex) const; // いまの傾きで、その弦の音程が何セント動くか
    float modWheel_ = 0.0f;
    float palmMuteControl_ = 0.0f;
    float palmMute() const { return std::max(params_.palmMute, palmMuteControl_); } // 実際に効くミュートの強さ
    float vibratoPhase_ = 0.0f;
    bool sustain_ = false;
    int lastString_ = -1;
    std::uint32_t pluckCounter_ = 0;

    // ハム（電源ノイズ）の状態
    double humPhase_ = 0.0;      // 基本波の位相 [ラジアン]
    float humDriftHz_ = 0.0f;    // 電源周波数のゆらぎ（ゆっくり動く）
    float humDriftTarget_ = 0.0f;
    float humGain_ = 0.0f;       // 今の大きさ（つまみを急に回してもプチッとしないよう滑らかに）
    std::uint32_t humRng_ = 12345u;
    std::array<float, 8> humHarmonicGain_ {}; // 倍音ごとの振幅（dB を倍率にしたもの）と位相の cos / sin
    std::array<float, 8> humHarmonicCos_ {};
    std::array<float, 8> humHarmonicSin_ {};
    float renderHumSample(); // ハム 1 サンプル分（倍音を足したもの、第 5 倍音の振幅 = 1）
};

} // namespace phis
