#include "GuitarCircuit.h"

#include <algorithm>
#include <cmath>

namespace phis {

double CircuitSpec::audioTaper(double x)
{
    // (b^x - 1) / (b - 1) で b = 81 のとき x = 0.5 → 0.1 (10%)
    x = std::clamp(x, 0.0, 1.0);
    return (std::pow(81.0, x) - 1.0) / 80.0;
}

const CircuitSpec& CircuitSpec::of(GuitarModel model)
{
    return model == GuitarModel::tele ? kTeleSpec : kStratSpec;
}

bool GuitarCircuit::usesPickup(GuitarModel model, int selector, int pickup)
{
    if (model == GuitarModel::tele) // 1 = ブリッジ、2 = 両方、3 = ネック
        return (pickup == kBridge && selector <= 2) || (pickup == kNeck && selector >= 2);
    switch (selector) {
    case 1: return pickup == kBridge;
    case 2: return pickup == kBridge || pickup == kMiddle;
    case 3: return pickup == kMiddle;
    case 4: return pickup == kMiddle || pickup == kNeck;
    default: return pickup == kNeck;
    }
}

void GuitarCircuit::prepare(double sampleRate)
{
    sampleRate_ = sampleRate;
    fadeLength_ = std::max(1, static_cast<int>(0.010 * sampleRate));
    fadeRemaining_ = 0;
    current_ = 0;
    build(instances_[0]);
    coverX_ = coverY_ = 0.0f;
    updateCover();
}

void GuitarCircuit::updateCover()
{
    // 双一次変換した 1 次のローパス:  y[n] = b·(x[n] + x[n-1]) + a·y[n-1]
    const double hz = CircuitSpec::of(controls_.model).pickups[kNeck].coverHz;
    if (hz <= 0.0) {
        coverB_ = 0.0f; // 使わない
        return;
    }
    const double t = std::tan(3.14159265358979 * hz / sampleRate_);
    coverB_ = static_cast<float>(t / (1.0 + t));
    coverA_ = static_cast<float>((1.0 - t) / (1.0 + t));
}

void GuitarCircuit::build(Instance& inst)
{
    using E = CircuitSpec;
    const CircuitSpec& spec = CircuitSpec::of(controls_.model);
    const auto uses = [this](int pickup) { return usesPickup(controls_.model, controls_.selector, pickup); };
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
        if (!uses(p))
            continue;
        const PickupSpec& coil = spec.pickups[p];
        const int X = c.addNode();
        c.addResistor(X, gnd, coil.resistance);
        c.addInductor(X, A, coil.inductance);
        c.addResistor(X, A, coil.eddyResistance);
        c.addCapacitor(A, gnd, coil.capacitance);
        c.addCurrentInput(X);
        inst.coilResistance[inst.numInputs] = coil.resistance;
        inst.pickupOfInput[inst.numInputs++] = p;
    }

    // ---- トーン回路: A — 可変抵抗 — コンデンサ — GND ----
    // モダン配線: Tone 1 はネック、Tone 2 はミドルとブリッジにつながる
    // テレは 1 つのトーンがいつも効く
    const bool tele = controls_.model == GuitarModel::tele;
    const bool tone1 = tele || uses(kNeck);
    const bool tone2 = !tele && (uses(kMiddle) || uses(kBridge));
    for (int t = 0; t < 2; ++t) {
        inst.toneResistor[t] = -1;
        if ((t == 0 && !tone1) || (t == 1 && !tone2))
            continue;
        const int T = c.addNode();
        inst.toneResistor[t] = c.addResistor(A, T, E::kTonePot);
        c.addCapacitor(T, gnd, spec.toneCap);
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

void GuitarCircuit::applyControls(Instance& inst)
{
    using E = CircuitSpec;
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

void GuitarCircuit::setControls(const CircuitControls& controls)
{
    const bool selectorChanged = controls.selector != controls_.selector || controls.model != controls_.model;
    const bool valuesChanged = controls.volume != controls_.volume || controls.tone1 != controls_.tone1
                            || controls.tone2 != controls_.tone2 || controls.cablePf != controls_.cablePf;
    controls_ = controls;

    if (selectorChanged) {
        // 使っていない方の枠に新しい回路を作り、そこへクロスフェードする
        current_ = 1 - current_;
        build(instances_[current_]);
        updateCover();
        fadeRemaining_ = fadeLength_;
    } else if (valuesChanged) {
        applyControls(instances_[current_]);
        if (fadeRemaining_ > 0)
            applyControls(instances_[1 - current_]);
    }
}

double GuitarCircuit::runInstance(Instance& inst, const float* emf)
{
    double inputs[2];
    for (int k = 0; k < inst.numInputs; ++k)
        inputs[k] = emf[inst.pickupOfInput[k]] / inst.coilResistance[k]; // ノートン電流
    return inst.circuit.process(inputs, inst.outputNode);
}

float GuitarCircuit::process(const float* input)
{
    float covered[3] { input[kBridge], input[kMiddle], input[kNeck] };
    if (coverB_ > 0.0f) {
        coverY_ = coverB_ * (input[kNeck] + coverX_) + coverA_ * coverY_;
        coverX_ = input[kNeck];
        covered[kNeck] = coverY_;
    }
    const float* emf = covered;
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
