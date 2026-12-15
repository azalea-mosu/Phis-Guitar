#include "LinearCircuit.h"

#include <cmath>
#include <utility>

namespace phis {

void LinearCircuit::clear()
{
    numElements_ = numNodes_ = numInputs_ = 0;
    v_.fill(0.0);
}

int LinearCircuit::addNode()
{
    return numNodes_ < kMaxNodes ? numNodes_++ : kGround;
}

int LinearCircuit::addElement(Kind kind, int a, int b, double value)
{
    if (numElements_ >= kMaxElements)
        return -1;
    Element& e = elements_[static_cast<std::size_t>(numElements_)];
    e = Element {};
    e.kind = kind;
    e.a = a;
    e.b = b;
    e.value = value;
    return numElements_++;
}

int LinearCircuit::addResistor(int a, int b, double ohms) { return addElement(Kind::Resistor, a, b, ohms); }
int LinearCircuit::addCapacitor(int a, int b, double farads) { return addElement(Kind::Capacitor, a, b, farads); }
int LinearCircuit::addInductor(int a, int b, double henries) { return addElement(Kind::Inductor, a, b, henries); }

int LinearCircuit::addCurrentInput(int node)
{
    if (numInputs_ >= kMaxInputs)
        return -1;
    inputNode_[static_cast<std::size_t>(numInputs_)] = node;
    return numInputs_++;
}

void LinearCircuit::prepare(double sampleRate, double warpHz)
{
    // 双一次変換（台形則）は周波数軸がゆがむ（高い周波数ほど低めにずれる）。
    // 2/T の代わりに  ω0 / tan(ω0·T/2)  を使うと、周波数 ω0 で厳密に一致する。
    const double T = 1.0 / sampleRate;
    const double w0 = 2.0 * 3.14159265358979323846 * warpHz;
    k_ = (warpHz > 0.0 && warpHz < 0.45 * sampleRate) ? w0 / std::tan(w0 * T / 2.0) : 2.0 / T;
    update();
}

void LinearCircuit::setValue(int element, double value)
{
    if (element >= 0 && element < numElements_)
        elements_[static_cast<std::size_t>(element)].value = value;
}

void LinearCircuit::clearState()
{
    for (int i = 0; i < numElements_; ++i) {
        elements_[static_cast<std::size_t>(i)].vPrev = 0.0;
        elements_[static_cast<std::size_t>(i)].iPrev = 0.0;
    }
    v_.fill(0.0);
}

void LinearCircuit::update()
{
    // ---- コンダクタンス行列 G を組み立てる ----
    // 素子 (a, b, g) は「スタンプ」と呼ばれる決まった形で行列に足し込む:
    //   G[a][a] += g,  G[b][b] += g,  G[a][b] -= g,  G[b][a] -= g
    // （グラウンド側の行・列は方程式に含めないので書き込まない）
    const int n = numNodes_;
    std::array<double, kMaxNodes * kMaxNodes> G {};
    for (int i = 0; i < numElements_; ++i) {
        Element& e = elements_[static_cast<std::size_t>(i)];
        switch (e.kind) {
        case Kind::Resistor: e.g = 1.0 / e.value; break;
        case Kind::Capacitor: e.g = e.value * k_; break;
        case Kind::Inductor: e.g = 1.0 / (e.value * k_); break;
        }
        auto at = [&](int r, int c) -> double& { return G[static_cast<std::size_t>(r * kMaxNodes + c)]; };
        if (e.a != kGround) at(e.a, e.a) += e.g;
        if (e.b != kGround) at(e.b, e.b) += e.g;
        if (e.a != kGround && e.b != kGround) {
            at(e.a, e.b) -= e.g;
            at(e.b, e.a) -= e.g;
        }
    }
    inv_ = G;
    (void)n;
    invert();
}

bool LinearCircuit::invert()
{
    // ガウス・ジョルダン法: [G | I] を行基本変形して [I | G⁻¹] にする。
    // 部分ピボット選択（各列で絶対値最大の行を使う）で数値誤差を抑える。
    const int n = numNodes_;
    std::array<double, kMaxNodes * kMaxNodes> a = inv_;
    std::array<double, kMaxNodes * kMaxNodes> b {};
    auto A = [&](int r, int c) -> double& { return a[static_cast<std::size_t>(r * kMaxNodes + c)]; };
    auto B = [&](int r, int c) -> double& { return b[static_cast<std::size_t>(r * kMaxNodes + c)]; };
    for (int i = 0; i < n; ++i)
        B(i, i) = 1.0;

    for (int col = 0; col < n; ++col) {
        int pivot = col;
        for (int r = col + 1; r < n; ++r)
            if (std::abs(A(r, col)) > std::abs(A(pivot, col)))
                pivot = r;
        if (std::abs(A(pivot, col)) < 1e-300)
            return false; // 解けない回路（どこにもつながっていないノードがある等）
        if (pivot != col)
            for (int c = 0; c < n; ++c) {
                std::swap(A(col, c), A(pivot, c));
                std::swap(B(col, c), B(pivot, c));
            }
        const double d = 1.0 / A(col, col);
        for (int c = 0; c < n; ++c) {
            A(col, c) *= d;
            B(col, c) *= d;
        }
        for (int r = 0; r < n; ++r) {
            if (r == col || A(r, col) == 0.0)
                continue;
            const double f = A(r, col);
            for (int c = 0; c < n; ++c) {
                A(r, c) -= f * A(col, c);
                B(r, c) -= f * B(col, c);
            }
        }
    }
    inv_ = b;
    return true;
}

double LinearCircuit::process(const double* inputs, int outputNode)
{
    const int n = numNodes_;
    std::array<double, kMaxNodes> rhs {};

    // 外部からの注入電流
    for (int k = 0; k < numInputs_; ++k)
        rhs[static_cast<std::size_t>(inputNode_[static_cast<std::size_t>(k)])] += inputs[k];

    // コンデンサ・コイルの「履歴電流源」J を右辺へ。
    // 素子電流 i = g·v + J のうち J の分は「a から出ていく既知の電流」なので、
    // a の右辺から引き、b の右辺に足す。
    std::array<double, kMaxElements> J {};
    for (int i = 0; i < numElements_; ++i) {
        const Element& e = elements_[static_cast<std::size_t>(i)];
        double j = 0.0;
        if (e.kind == Kind::Capacitor)
            j = -(e.g * e.vPrev + e.iPrev);
        else if (e.kind == Kind::Inductor)
            j = e.iPrev + e.g * e.vPrev;
        else
            continue;
        J[static_cast<std::size_t>(i)] = j;
        if (e.a != kGround) rhs[static_cast<std::size_t>(e.a)] -= j;
        if (e.b != kGround) rhs[static_cast<std::size_t>(e.b)] += j;
    }

    // v = G⁻¹ · rhs
    for (int r = 0; r < n; ++r) {
        double sum = 0.0;
        for (int c = 0; c < n; ++c)
            sum += inv_[static_cast<std::size_t>(r * kMaxNodes + c)] * rhs[static_cast<std::size_t>(c)];
        v_[static_cast<std::size_t>(r)] = sum;
    }

    // 素子の状態を更新（次のサンプルの J に使う）
    auto nodeV = [&](int node) { return node == kGround ? 0.0 : v_[static_cast<std::size_t>(node)]; };
    for (int i = 0; i < numElements_; ++i) {
        Element& e = elements_[static_cast<std::size_t>(i)];
        if (e.kind == Kind::Resistor)
            continue;
        const double vab = nodeV(e.a) - nodeV(e.b);
        e.iPrev = e.g * vab + J[static_cast<std::size_t>(i)];
        e.vPrev = vab;
    }
    return nodeV(outputNode);
}

} // namespace phis
