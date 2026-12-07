#pragma once
// Geometria da cidade simulada e ladrilhamento hierárquico (Tabela 2 do TR-05).
//
// IDEIA CENTRAL: o mapa tem uma única grade "base" de quarteirões (200 x 150).
// Trafo, alimentador e subestação NÃO são grades independentes: são ladrilhos
// (blocos de NxN quarteirões) sobre essa mesma grade.  Por isso o painel de
// seleção pode trocar de nível sem trocar de dados: só muda o tamanho do ladrilho.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>

namespace m5b {

// ---- Geometria da planta -------------------------------------------------
constexpr int kLarguraM = 20000;                 // 20 km
constexpr int kAlturaM = 15000;                  // 15 km
constexpr int kQuartM = 100;                     // lado do quarteirão (m)
constexpr int kQCols = kLarguraM / kQuartM;      // 200
constexpr int kQRows = kAlturaM / kQuartM;       // 150
constexpr int kNumQuart = kQCols * kQRows;       // 30.000

// ---- Ladrilhamento --------------------------------------------------------
constexpr int kQuartPorTrafo = 3;    // trafo = 3x3 quarteirões
constexpr int kTrafoPorAlim = 4;     // alimentador = 4x4 trafos
constexpr int kAlimPorSubest = 4;    // subestação = 4x4 alimentadores

// ---- Densidade de UCs (Tabela 2) -----------------------------------------
constexpr int kUCsAlvo = 300000;
constexpr int kMaxUCPorQuart = 100;
constexpr double kLambdaPeriferia = 3.0;
constexpr double kSigmaM = 4000.0;
constexpr double kCentroXM = kLarguraM / 2.0;
constexpr double kCentroYM = kAlturaM / 2.0;

enum class Nivel : int { Quarteirao = 0, Trafo = 1, Alimentador = 2, Subestacao = 3 };
constexpr int kNumNiveis = 4;

struct EspecNivel {
    int base;            // lado do ladrilho, em quarteirões
    int cols, rows;      // dimensões da grade DESTE nível
    const char* nome;
    char prefixo;
    int largId;          // dígitos do id textual (ex.: "Q-004512")
};

constexpr int tetoDiv(int a, int b) { return (a + b - 1) / b; }

constexpr EspecNivel especNivel(Nivel n) {
    switch (n) {
        case Nivel::Quarteirao:
            return {1, tetoDiv(kQCols, 1), tetoDiv(kQRows, 1), "Quarteirão", 'Q', 6};
        case Nivel::Trafo:
            return {kQuartPorTrafo, tetoDiv(kQCols, kQuartPorTrafo),
                    tetoDiv(kQRows, kQuartPorTrafo), "Trafo", 'T', 4};
        case Nivel::Alimentador:
            return {kQuartPorTrafo * kTrafoPorAlim,
                    tetoDiv(kQCols, kQuartPorTrafo * kTrafoPorAlim),
                    tetoDiv(kQRows, kQuartPorTrafo * kTrafoPorAlim), "Alimentador", 'F', 3};
        case Nivel::Subestacao:
        default:
            return {kQuartPorTrafo * kTrafoPorAlim * kAlimPorSubest,
                    tetoDiv(kQCols, kQuartPorTrafo * kTrafoPorAlim * kAlimPorSubest),
                    tetoDiv(kQRows, kQuartPorTrafo * kTrafoPorAlim * kAlimPorSubest),
                    "Subestação", 'S', 2};
    }
}

// Conferência em tempo de compilação com os números da especificação.
static_assert(especNivel(Nivel::Quarteirao).cols * especNivel(Nivel::Quarteirao).rows == 30000, "Q");
static_assert(especNivel(Nivel::Trafo).cols == 67 && especNivel(Nivel::Trafo).rows == 50, "T");
static_assert(especNivel(Nivel::Alimentador).cols == 17 && especNivel(Nivel::Alimentador).rows == 13, "F");
static_assert(especNivel(Nivel::Subestacao).cols == 5 && especNivel(Nivel::Subestacao).rows == 4, "S");

constexpr int numLadrilhos(Nivel n) { return especNivel(n).cols * especNivel(n).rows; }

// Retângulo na grade base, em quarteirões: colunas [c0,c1) e linhas [r0,r1).
struct RetBase {
    int c0, r0, c1, r1;
    int area() const { return (c1 - c0) * (r1 - r0); }
};

// Ladrilhos de borda são parciais (200 não é múltiplo de 3, 12 ou 48):
// o retângulo é cortado no limite da cidade.
inline RetBase retBase(Nivel n, int tc, int tr) {
    const int b = especNivel(n).base;
    return {tc * b, tr * b, std::min((tc + 1) * b, kQCols), std::min((tr + 1) * b, kQRows)};
}

inline int idQuart(int qc, int qr) { return qr * kQCols + qc; }
inline int idLadrilho(Nivel n, int tc, int tr) { return tr * especNivel(n).cols + tc; }

// Ladrilho (nível n) que contém o quarteirão de id q.
inline int ladrilhoDeQuart(Nivel n, int q) {
    const EspecNivel e = especNivel(n);
    const int qc = q % kQCols, qr = q / kQCols;
    return (qr / e.base) * e.cols + (qc / e.base);
}

// Nome textual do nó, ex.: "Q-004512", "F-017".
inline std::string nomeNo(Nivel n, int id) {
    const EspecNivel e = especNivel(n);
    char buf[32];
    std::snprintf(buf, sizeof buf, "%c-%0*d", e.prefixo, e.largId, id);
    return buf;
}

}  // namespace m5b
