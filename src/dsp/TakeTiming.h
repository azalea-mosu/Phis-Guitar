// ダブリング用の「テイク」: 弾く時刻を、人が弾き直したときのように少しずらす。
//
// 同じ MIDI を 2 つの音源で鳴らすと、まったく同じ音になり、左右に振っても広がらない。
// 測ると、弾き方の細かなばらつきを変えるだけでは足りず（左右の相関 0.97）、時刻を数 ms ずらすとほぼ 0 になった。
//
// 守ること:
//   - 和音の中の音は同じだけ遅らせる。ばらばらにずらすと、弦の割り当て（同時に届いた音で決める）が崩れる
//   - 届いた順番は変えない。キースイッチ → 音、前の音を離す → 次の音、の関係が崩れないように
//   - ずれは「曲の中の位置」と「テイクの番号」だけから計算する。どこから再生しても、同じ所は同じようにずれる
#pragma once

#include <algorithm>
#include <cstdint>

namespace phis {
class TakeTiming {
public:
    enum class Kind { noteOn, noteOff, control }; // キースイッチは noteOn として渡す

    static constexpr double kMaxDelaySec = 0.012;
    static constexpr double kGroupSec = 0.040; // これより近い音は、同じ和音（やストローク）とみなす

    void prepare(double sampleRate)
    {
        sampleRate_ = sampleRate;
        delay_ = 0;
        last_ = kLongAgo;
        lastNoteOn_ = kLongAgo;
        groupStart_ = kLongAgo;
        groupHasNote_ = true;
    }

    // time: 届いた時刻 [サンプル]。position: 曲の中の位置を表す整数。戻り値: 鳴らす時刻（time 以降で、前の戻り値以降）
    std::int64_t schedule(std::int64_t time, Kind kind, std::int64_t position, int take)
    {
        if (kind != Kind::control) {
            const auto window = static_cast<std::int64_t>(kGroupSec * sampleRate_);
            // 直前に弾いた音の仲間か、「離しただけ」で始まった組の続き（前の和音を離した直後の和音）なら、同じずれを使う
            const bool sameGroup = time - lastNoteOn_ < window || (!groupHasNote_ && time - groupStart_ < window);
            if (!sameGroup) {
                delay_ = delayFor(position, take);
                groupStart_ = time;
                groupHasNote_ = false;
            }
            if (kind == Kind::noteOn) {
                groupHasNote_ = true;
                lastNoteOn_ = time;
            }
        }
        last_ = std::max(last_, time + (take > 1 ? delay_ : 0));
        return last_;
    }

private:
    std::int64_t delayFor(std::int64_t position, int take) const
    {
        if (take <= 1)
            return 0; // テイク 1 は、打ち込んだとおりの時刻
        // ハッシュ関数（splitmix64）: 似た数を入れても、ばらばらの数が出てくる計算。
        // 乱数を順番に引くのと違い、前に何回引いたかに左右されない
        auto x = static_cast<std::uint64_t>(position) * 64u + static_cast<std::uint64_t>(take);
        x += 0x9E3779B97F4A7C15u;
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9u;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBu;
        x ^= x >> 31;
        const double unit = static_cast<double>(x >> 11) / 9007199254740992.0; // 0〜1（2^53 で割る）
        return static_cast<std::int64_t>(unit * kMaxDelaySec * sampleRate_);
    }

    static constexpr std::int64_t kLongAgo = -(std::int64_t { 1 } << 60);
    double sampleRate_ = 48000.0;
    std::int64_t delay_ = 0, last_ = kLongAgo, lastNoteOn_ = kLongAgo, groupStart_ = kLongAgo;
    bool groupHasNote_ = true;
};
} // namespace phis
