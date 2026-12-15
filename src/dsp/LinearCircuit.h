#pragma once
// ============================================================================
// LinearCircuit: 抵抗・コンデンサ・コイルだけからなる回路の、小さなシミュレータ
//
// 手法: 修正節点解析 (MNA) + 台形則による「コンパニオンモデル」
//
//   回路を「各ノードの電圧」についての連立一次方程式  G·v = i  にして毎サンプル解く。
//   コンデンサとコイルは微分方程式の素子だが、台形則で離散化すると
//   「抵抗 (コンダクタンス g) と電流源 (前のサンプルの状態から決まる J)」の並列に
//   置き換えられる。だから回路全体が毎サンプル「抵抗と電流源だけの回路」になる。
//
//     コンデンサ C : i[n] = g·v[n] + J,  g = C·k,      J = -(g·v[n-1] + i[n-1])
//     コイル     L : i[n] = g·v[n] + J,  g = 1/(L·k),  J =  i[n-1] + g·v[n-1]
//     （k = 2/T。T はサンプル間隔。プリワープ時は少し補正した値）
//
//   G は素子の値が変わらない限り一定なので、逆行列を前もって計算しておけば、
//   毎サンプルの計算は「右辺ベクトルを作って行列を掛けるだけ」になる。
//
// SPICE などの回路シミュレータも、基本はこれと同じ考え方で動いている。
// ============================================================================

#include <array>

namespace phis {

class LinearCircuit {
public:
    static constexpr int kMaxNodes = 8;
    static constexpr int kMaxElements = 24;
    static constexpr int kMaxInputs = 4;
    static constexpr int kGround = -1; // グラウンド（電圧 0 の基準）はノード番号 -1

    // ---- 回路の組み立て（オーディオスレッドで呼んでもメモリ確保は起きない） ----
    void clear();
    int addNode();
    int addResistor(int a, int b, double ohms);
    int addCapacitor(int a, int b, double farads);
    int addInductor(int a, int b, double henries);
    int addCurrentInput(int node); // 外部から電流を注入するノード。戻り値は入力番号

    // sampleRate: サンプルレート / warpHz: この周波数で応答が正確に一致するよう補正
    void prepare(double sampleRate, double warpHz);

    // 素子の値を変える（ポットを回したときなど）。変えたら update() を呼ぶ
    void setValue(int element, double value);
    void update(); // 行列を作り直す。素子の状態（電圧・電流）は保持する
    void clearState();

    // inputs[k] = 入力 k に注入する電流 [A]。outputNode の電圧 [V] を返す
    double process(const double* inputs, int outputNode);

private:
    enum class Kind { Resistor, Capacitor, Inductor };
    struct Element {
        Kind kind = Kind::Resistor;
        int a = kGround;
        int b = kGround;
        double value = 0.0;
        double g = 0.0;     // コンダクタンス（台形則の等価値を含む）
        double vPrev = 0.0; // 1 サンプル前の素子電圧 v_a - v_b
        double iPrev = 0.0; // 1 サンプル前の素子電流 (a → b)
    };

    int addElement(Kind kind, int a, int b, double value);
    bool invert(); // G の逆行列を inv_ に求める（ガウス・ジョルダン法）

    std::array<Element, kMaxElements> elements_ {};
    std::array<int, kMaxInputs> inputNode_ {};
    int numElements_ = 0;
    int numNodes_ = 0;
    int numInputs_ = 0;

    double k_ = 96000.0; // 2/T（プリワープ済み）
    std::array<double, kMaxNodes * kMaxNodes> inv_ {};
    std::array<double, kMaxNodes> v_ {};
};

} // namespace phis
