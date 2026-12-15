#include "StratCircuit.h"

#include <algorithm>
#include <cmath>

namespace phis {

double StratElectrical::audioTaper(double x)
{
    // (b^x - 1) / (b - 1) で b = 81 のとき x = 0.5 → 0.1 (10%)
    x = std::clamp(x, 0.0, 1.0);
    return (std::pow(81.0, x) - 1.0) / 80.0;
}

bool StratCircuit::usesPickup(int selector, int pickup)
{
    switch (selector) {
    case 1: return pickup == kBridge;
    case 2: return pickup == kBridge || pickup == kMiddle;
    case 3: return pickup == kMiddle;
    case 4: return pickup == kMiddle || pickup == kNeck;
    default: return pickup == kNeck;
    }
}

void StratCircuit::prepare(double sampleRate)
{
    sampleRate_ = sampleRate;
    fadeLength_ = std::max(1, static_cast<int>(0.010 * sampleRate));
    fadeRemaining_ = 0;
    current_ = 0;
    build(instances_[0], controls_.selector);
}

void StratCircuit::build(Instance& inst, int selector)
{
    using E = StratElectrical;
    constexpr int gnd = LinearCircuit::kGround;
    LinearCircuit& c = inst.circuit;
    c.clear();

    const int A = c.addNode(); // ピックアップの出力が集まる点（ボリューム上側）
    const int B = c.addNode(); // 出力（ボリュームのワイパー = ジャック）

    // ---- ピックアップ ----
    // 「起電力 EMF と直列抵抗 R_p」は「電流源 EMF/R_p と並列の R_p」に等価変換できる
    // （ノートンの定理）。電流源の方が節点解析に入れやすい。
    inst.numInputs = 0;
    for (int p = 0; p < 3; ++p) {
        if (!usesPickup(selector, p))
            continue;
        const int X = c.addNode();
        c.addResistor(X, gnd, E::kCoilResistance);
        c.addInductor(X, A, E::kCoilInductance);
        c.addResistor(X, A, E::kEddyResistance);
        c.addCapacitor(A, gnd, E::kCoilCapacitance);
        c.addCurrentInput(X);
        inst.pickupOfInput[inst.numInputs++] = p;
    }

    // ---- トーン回路: A — 可変抵抗 — コンデンサ — GND ----
    // モダン配線: Tone 1 はネック、Tone 2 はミドルとブリッジにつながる
    const bool tone1 = usesPickup(selector, kNeck);
    const bool tone2 = usesPickup(selector, kMiddle) || usesPickup(selector, kBridge);
    for (int t = 0; t < 2; ++t) {
        inst.toneResistor[t] = -1;
        if ((t == 0 && !tone1) || (t == 1 && !tone2))
            continue;
        const int T = c.addNode();
        inst.toneResistor[t] = c.addResistor(A, T, E::kTonePot);
        c.addCapacitor(T, gnd, E::kToneCap);
    }

    // ---- ボリューム（分圧器）とケーブル、受け側 ----
    inst.volumeTop = c.addResistor(A, B, E::kMinResistance);
    inst.volumeBottom = c.addResistor(B, gnd, E::kVolumePot);
    inst.cable = c.addCapacitor(B, gnd, controls_.cablePf * 1e-12);
    c.addResistor(B, gnd, E::kLoadResistance);
    inst.outputNode = B;

    c.prepare(sampleRate_, E::kWarpHz);
    applyControls(inst);
    c.clearState();
}

void StratCircuit::applyControls(Instance& inst)
{
    using E = StratElectrical;
    LinearCircuit& c = inst.circuit;

    // ボリューム: ワイパー〜GND が R·α、上側が R·(1-α)
    const double a = E::audioTaper(controls_.volume);
    c.setValue(inst.volumeTop, std::max(E::kVolumePot * (1.0 - a), E::kMinResistance));
    c.setValue(inst.volumeBottom, std::max(E::kVolumePot * a, E::kMinResistance));

    // トーン: 可変抵抗として使う。0 まで絞るとコンデンサが直接つながり高域が大きく削れる
    const float tones[2] { controls_.tone1, controls_.tone2 };
    for (int t = 0; t < 2; ++t)
        if (inst.toneResistor[t] >= 0)
            c.setValue(inst.toneResistor[t],
                       std::max(E::kTonePot * E::audioTaper(tones[t]), E::kMinResistance));

    c.setValue(inst.cable, std::max(1.0f, controls_.cablePf) * 1e-12);
    c.update();
}

void StratCircuit::setControls(const StratControls& controls)
{
    const bool selectorChanged = controls.selector != controls_.selector;
    const bool valuesChanged = controls.volume != controls_.volume || controls.tone1 != controls_.tone1
                            || controls.tone2 != controls_.tone2 || controls.cablePf != controls_.cablePf;
    controls_ = controls;

    if (selectorChanged) {
        // 使っていない方の枠に新しい回路を作り、そこへクロスフェードする
        current_ = 1 - current_;
        build(instances_[current_], controls_.selector);
        fadeRemaining_ = fadeLength_;
    } else if (valuesChanged) {
        applyControls(instances_[current_]);
        if (fadeRemaining_ > 0)
            applyControls(instances_[1 - current_]);
    }
}

double StratCircuit::runInstance(Instance& inst, const float* emf)
{
    double inputs[2];
    for (int k = 0; k < inst.numInputs; ++k)
        inputs[k] = emf[inst.pickupOfInput[k]] / StratElectrical::kCoilResistance; // ノートン電流
    return inst.circuit.process(inputs, inst.outputNode);
}

float StratCircuit::process(const float* emf)
{
    double out = runInstance(instances_[current_], emf);
    if (fadeRemaining_ > 0) {
        const double old = runInstance(instances_[1 - current_], emf);
        const double t = static_cast<double>(fadeRemaining_) / fadeLength_; // 1 → 0
        out = out * (1.0 - t) + old * t;
        --fadeRemaining_;
    }
    return static_cast<float>(out);
}

} // namespace phis
